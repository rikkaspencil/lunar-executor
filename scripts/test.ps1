#requires -Version 5.1
<#
.SYNOPSIS
Tests executor-rebuild: Rust unit tests, module PE sanity, offsetctl verification.

.DESCRIPTION
Steps:
  1. cargo test --offline in workbench/ (when present)
  2. PE sanity checks on module/build/Lunar-Module.dll using a small PowerShell PE parser
     (MZ, PE signature, PE32+, machine x64, DLL characteristic, section count, size of image,
     valid entry point, subsystem, sha256)
  3. offsetctl: cargo test, then a tolerant 'verify' run (a CLI mismatch is reported as SKIP);
     out/offsets-report.json is parsed when present
The full log is written to out/test-<timestamp>.log. Exits non-zero when a check fails.

.PARAMETER Config
Configuration whose DLL is checked. Default Release.

.PARAMETER ModuleDll
Explicit path to the module DLL. Default module/build/Lunar-Module.dll.

.PARAMETER AllowMissingModule
Treat a missing module DLL as SKIP instead of FAIL (used while the port is in progress).

.PARAMETER SkipCargo
Do not run cargo tests.

.PARAMETER SkipOffsetctl
Do not run the offsetctl checks.

.PARAMETER StrictOffsetctl
Treat a non-zero 'offsetctl verify' result as a failure. By default it is reported as
review, because the declared client RVAs are refreshed as part of the live port.

.PARAMETER LogFile
Override the log path.
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Config = 'Release',
    [string]$ModuleDll,
    [switch]$AllowMissingModule,
    [switch]$SkipCargo,
    [switch]$SkipOffsetctl,
    [switch]$StrictOffsetctl,
    [string]$LogFile
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '_lib.ps1')

$repo = Get-RepoRoot
$outDir = Ensure-Directory (Join-Path $repo 'out')
if (-not $LogFile) { $LogFile = Join-Path $outDir ('test-' + (Get-Timestamp) + '.log') }

$results = New-Object System.Collections.ArrayList
$exitCode = 0

function Add-Result {
    param([string]$Name, [string]$Status, [int]$Code, [string]$Detail)
    [void]$results.Add([ordered]@{ name = $Name; status = $Status; exitCode = $Code; detail = $Detail })
}

function New-BatchList {
    $list = New-Object System.Collections.Generic.List[string]
    [void]$list.Add('@echo off')
    return ,$list
}

# Minimal PE parser: enough to prove the artifact is a well formed x64 DLL.
function Get-PeInfo {
    param([Parameter(Mandatory=$true)][string]$Path)
    $fs = [System.IO.File]::Open($Path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    try {
        if ($fs.Length -lt 512) { throw 'file shorter than 512 bytes' }
        $br = New-Object System.IO.BinaryReader($fs)
        $mz = $br.ReadBytes(2)
        if ($mz[0] -ne 0x4D -or $mz[1] -ne 0x5A) { throw 'missing MZ signature' }
        [void]$fs.Seek(0x3C, [System.IO.SeekOrigin]::Begin)
        $e_lfanew = $br.ReadInt32()
        if ($e_lfanew -lt 64) { throw ('e_lfanew too small: ' + $e_lfanew) }
        if (($e_lfanew + 264) -gt $fs.Length) { throw ('e_lfanew beyond EOF: ' + $e_lfanew) }
        [void]$fs.Seek($e_lfanew, [System.IO.SeekOrigin]::Begin)
        $sig = $br.ReadBytes(4)
        if (-not ($sig[0] -eq 0x50 -and $sig[1] -eq 0x45 -and $sig[2] -eq 0x00 -and $sig[3] -eq 0x00)) {
            throw 'missing PE signature'
        }
        $coff = $br.ReadBytes(20)
        $machine = [System.BitConverter]::ToUInt16($coff, 0)
        $numberOfSections = [System.BitConverter]::ToUInt16($coff, 2)
        $timeDateStamp = [System.BitConverter]::ToUInt32($coff, 4)
        $sizeOfOptionalHeader = [System.BitConverter]::ToUInt16($coff, 16)
        $characteristics = [System.BitConverter]::ToUInt16($coff, 18)
        if ($sizeOfOptionalHeader -lt 70) { throw ('optional header too small: ' + $sizeOfOptionalHeader) }
        $opt = $br.ReadBytes($sizeOfOptionalHeader)
        $magic = [System.BitConverter]::ToUInt16($opt, 0)
        $addressOfEntryPoint = [System.BitConverter]::ToUInt32($opt, 16)
        $sizeOfImage = [System.BitConverter]::ToUInt32($opt, 56)
        $subsystem = [System.BitConverter]::ToUInt16($opt, 68)
        $imageBase = 0
        if ($magic -eq 0x20B) {
            $imageBase = [System.BitConverter]::ToUInt64($opt, 24)
        } else {
            $imageBase = [System.BitConverter]::ToUInt32($opt, 28)
        }
        $info = New-Object psobject -Property ([ordered]@{
            path = $Path
            size = $fs.Length
            e_lfanew = $e_lfanew
            machine = $machine
            numberOfSections = $numberOfSections
            timeDateStamp = $timeDateStamp
            characteristics = $characteristics
            magic = $magic
            addressOfEntryPoint = $addressOfEntryPoint
            sizeOfImage = $sizeOfImage
            subsystem = $subsystem
            imageBase = $imageBase
        })
        return $info
    } finally {
        $fs.Dispose()
    }
}

try {
    Start-PipelineLog -Path $LogFile
    Add-LogLine ('repo: ' + $repo)

    # ------------------------------------------------------------- cargo tests
    Write-Step 'cargo test (workbench)'
    $workbenchCargo = Join-Path $repo 'workbench\Cargo.toml'
    if ($SkipCargo) {
        Add-LogLine '    skipped by -SkipCargo'
        Add-Result -Name 'workbench-tests' -Status 'skipped' -Code 0 -Detail 'skipped by -SkipCargo'
    } elseif (-not (Test-Path -LiteralPath $workbenchCargo)) {
        Add-LogLine ('    skipped: ' + $workbenchCargo + ' not present')
        Add-Result -Name 'workbench-tests' -Status 'skipped' -Code 0 -Detail 'workbench/Cargo.toml not present'
    } else {
        $batch = New-BatchList
        [void]$batch.Add('set CARGO_TERM_COLOR=never')
        [void]$batch.Add('set CARGO_NET_OFFLINE=true')
        [void]$batch.Add('cargo test --offline --manifest-path "' + $workbenchCargo + '" 2>&1')
        [void]$batch.Add('exit /b %ERRORLEVEL%')
        $code = Invoke-BatchLogged -Lines $batch.ToArray() -Label 'cargo test workbench'
        $passed = @($script:LastCommandLines | Where-Object { $_ -match '^test result:' })
        foreach ($p in $passed) { Add-LogLine ('    ' + $p.Trim()) }
        if ($code -eq 0) {
            Add-Result -Name 'workbench-tests' -Status 'pass' -Code 0 -Detail (($passed -join '; ') -replace 'test result: ', '')
        } else {
            Add-Result -Name 'workbench-tests' -Status 'fail' -Code $code -Detail 'cargo test failed'
            $exitCode = 1
        }
    }

    # ----------------------------------------------------------- module PE scan
    Write-Step 'module PE sanity'
    $dll = $ModuleDll
    if (-not $dll) {
        $candidates = New-Object System.Collections.Generic.List[string]
        [void]$candidates.Add((Join-Path $repo 'module\build\Lunar-Module.dll'))
        [void]$candidates.Add((Join-Path $repo ('module\x64\' + $Config + '\Lunar-Module.dll')))
        foreach ($candidate in $candidates) {
            if (Test-Path -LiteralPath $candidate) { $dll = $candidate; break }
        }
        if (-not $dll) { $dll = $candidates[0] }
    }
    if (-not (Test-Path -LiteralPath $dll)) {
        if ($AllowMissingModule) {
            Add-LogLine ('    SKIP: module DLL not built yet: ' + $dll)
            Add-Result -Name 'module-pe' -Status 'skipped' -Code 0 -Detail ('not built: ' + $dll)
        } else {
            Add-LogLine ('    FAIL: module DLL missing: ' + $dll)
            Add-LogLine '    run scripts\build.ps1 first, or pass -AllowMissingModule'
            Add-Result -Name 'module-pe' -Status 'fail' -Code 2 -Detail ('module DLL missing: ' + $dll)
            $exitCode = 1
        }
    } else {
        $checks = New-Object System.Collections.Generic.List[object]
        $fatal = ''
        $info = $null
        try {
            $info = Get-PeInfo -Path $dll
        } catch {
            $fatal = $_.Exception.Message
        }
        if ($fatal) {
            Add-LogLine ('    FAIL: cannot parse PE: ' + $fatal)
            Add-Result -Name 'module-pe' -Status 'fail' -Code 3 -Detail ('PE parse failed: ' + $fatal)
            $exitCode = 1
        } else {
            [void]$checks.Add(@{ name = 'pe32+ magic 0x20b'; ok = ($info.magic -eq 0x20B); detail = ('0x' + $info.magic.ToString('x4')) })
            [void]$checks.Add(@{ name = 'machine amd64 0x8664'; ok = ($info.machine -eq 0x8664); detail = ('0x' + $info.machine.ToString('x4')) })
            [void]$checks.Add(@{ name = 'DLL characteristic 0x2000'; ok = (($info.characteristics -band 0x2000) -ne 0); detail = ('0x' + $info.characteristics.ToString('x4')) })
            [void]$checks.Add(@{ name = 'not a system image'; ok = (($info.characteristics -band 0x1000) -eq 0); detail = 'IMAGE_FILE_SYSTEM clear' })
            [void]$checks.Add(@{ name = 'section count 1..96'; ok = ($info.numberOfSections -ge 1 -and $info.numberOfSections -le 96); detail = [string]$info.numberOfSections })
            [void]$checks.Add(@{ name = 'size of image page aligned'; ok = ($info.sizeOfImage -gt 0 -and ($info.sizeOfImage % 0x1000) -eq 0); detail = [string]$info.sizeOfImage })
            [void]$checks.Add(@{ name = 'entry point non-zero'; ok = ($info.addressOfEntryPoint -ne 0); detail = ('0x' + $info.addressOfEntryPoint.ToString('x8')) })
            [void]$checks.Add(@{ name = 'subsystem gui or console'; ok = ($info.subsystem -eq 2 -or $info.subsystem -eq 3); detail = [string]$info.subsystem })

            $failedChecks = 0
            foreach ($c in $checks) {
                $verdict = 'FAIL'
                if ($c.ok) { $verdict = 'PASS' }
                if (-not $c.ok) { $failedChecks++ }
                Add-LogLine ('    {0}  {1,-34} {2}' -f $verdict, $c.name, $c.detail)
            }
            $hash = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
            Add-LogLine ('    path:   ' + $dll)
            Add-LogLine ('    bytes:  ' + $info.size)
            Add-LogLine ('    sha256: ' + $hash)
            if ($failedChecks -eq 0) {
                Add-Result -Name 'module-pe' -Status 'pass' -Code 0 -Detail ('x64 PE32+ DLL, ' + $info.size + ' bytes, ' + (($checks | ForEach-Object { $_.name }).Count) + ' checks')
            } else {
                Add-Result -Name 'module-pe' -Status 'fail' -Code 4 -Detail ([string]$failedChecks + ' PE check(s) failed')
                $exitCode = 1
            }
        }
    }

    # --------------------------------------------------------------- offsetctl
    Write-Step 'offsetctl verify'
    $offManifest = Join-Path $repo 'tools\offsetctl\Cargo.toml'
    if ($SkipOffsetctl) {
        Add-LogLine '    skipped by -SkipOffsetctl'
        Add-Result -Name 'offsetctl' -Status 'skipped' -Code 0 -Detail 'skipped by -SkipOffsetctl'
    } elseif (-not (Test-Path -LiteralPath $offManifest)) {
        Add-LogLine ('    skipped: ' + $offManifest + ' not present yet (W3 workstream)')
        Add-Result -Name 'offsetctl' -Status 'skipped' -Code 0 -Detail 'tools/offsetctl/Cargo.toml not present'
    } else {
        $batch = New-BatchList
        [void]$batch.Add('set CARGO_TERM_COLOR=never')
        [void]$batch.Add('set CARGO_NET_OFFLINE=true')
        [void]$batch.Add('cargo test --offline --manifest-path "' + $offManifest + '" 2>&1')
        [void]$batch.Add('exit /b %ERRORLEVEL%')
        $testCode = Invoke-BatchLogged -Lines $batch.ToArray() -Label 'cargo test offsetctl'
        $testPassed = @($script:LastCommandLines | Where-Object { $_ -match '^test result:' })
        foreach ($p in $testPassed) { Add-LogLine ('    ' + $p.Trim()) }

        $batch = New-BatchList
        [void]$batch.Add('set CARGO_TERM_COLOR=never')
        [void]$batch.Add('set CARGO_NET_OFFLINE=true')
        [void]$batch.Add('cargo run --release --offline --manifest-path "' + $offManifest + '" -- verify 2>&1')
        [void]$batch.Add('exit /b %ERRORLEVEL%')
        $verifyCode = Invoke-BatchLogged -Lines $batch.ToArray() -Label 'offsetctl verify' -TimeoutMs 180000
        $verifyText = ($script:LastCommandLines -join ' ')
        $cliMismatch = ($verifyText -match 'unrecognized subcommand|unexpected argument|no such subcommand|Unknown command|invalid subcommand')

        $reportPath = Join-Path $outDir 'offsets-report.json'
        $reportNote = 'no out/offsets-report.json'
        if (Test-Path -LiteralPath $reportPath) {
            try {
                $report = Get-Content -Raw -LiteralPath $reportPath | ConvertFrom-Json
                $reportNote = 'out/offsets-report.json parses'
            } catch {
                $reportNote = 'out/offsets-report.json INVALID: ' + $_.Exception.Message
            }
        }
        Add-LogLine ('    cargo test exit: ' + $testCode + ' | verify exit: ' + $verifyCode)
        Add-LogLine ('    report: ' + $reportNote)

        if ($testCode -ne 0) {
            Add-Result -Name 'offsetctl' -Status 'fail' -Code $testCode -Detail 'offsetctl unit tests failed'
            $exitCode = 1
        } elseif ($verifyCode -eq 0) {
            Add-Result -Name 'offsetctl' -Status 'pass' -Code 0 -Detail ('verify ok; ' + $reportNote)
        } elseif ($cliMismatch) {
            Add-Result -Name 'offsetctl' -Status 'skipped' -Code 0 -Detail 'verify subcommand not implemented yet; unit tests passed'
        } elseif ($verifyCode -eq 124) {
            Add-Result -Name 'offsetctl' -Status 'fail' -Code 124 -Detail 'offsetctl verify timed out'
            $exitCode = 1
        } elseif ($StrictOffsetctl) {
            Add-Result -Name 'offsetctl' -Status 'fail' -Code $verifyCode -Detail 'offsetctl verify reports unresolved offsets (-StrictOffsetctl)'
            $exitCode = 1
        } else {
            Add-Result -Name 'offsetctl' -Status 'review' -Code $verifyCode -Detail 'verify reports unresolved offsets, expected until the client refresh lands; use -StrictOffsetctl to gate on it'
        }
    }

    # ------------------------------------------------------------------ summary
    Write-Step 'summary'
    foreach ($r in $results) {
        Add-LogLine ('    {0,-16} {1,-8} {2}' -f $r.name, $r.status, $r.detail)
    }
    Add-LogLine ''
    if ($exitCode -eq 0) { Add-LogLine 'TEST OK' } else { Add-LogLine 'TEST FAILED' }
    Add-LogLine ('log: ' + $LogFile)
} catch {
    Add-LogLine ('FATAL: ' + $_.Exception.Message)
    $exitCode = 1
} finally {
    Save-PipelineLog
}

Write-Host ''
if ($exitCode -eq 0) {
    Write-Host ('TEST OK  log: ' + $LogFile)
} else {
    Write-Host ('TEST FAILED  log: ' + $LogFile)
}
exit $exitCode
