#requires -Version 5.1
<#
.SYNOPSIS
W8 preflight: checks the live client process, the injector artifacts and the
workbench status before anything is injected.

.DESCRIPTION
Never launches Roblox, never opens a window, never touches the network beyond
127.0.0.1. In Live mode it looks for a running RobloxPlayerBeta process, resolves
the module DLL and executor-inject.exe, and asks the workbench for status JSON.
In Mock mode the same checks run against overridden paths/pid so the parser can
be validated without a client.

Exit codes: 0 all gating checks pass, 1 a gating check failed, 2 setup error.
Writes out/live/preflight-report.json and prints the report with -Json.

.PARAMETER Mode
Live (default) or Mock (test validation; Roblox is not required).

.PARAMETER ClientPid
Use this pid instead of looking up RobloxPlayerBeta.exe.

.PARAMETER ClientPath
Use this client path instead of reading it from the running process.

.PARAMETER InjectorPath
Override out/cmake-injector/executor-inject.exe.

.PARAMETER ModuleDll
Override the module DLL path.

.PARAMETER WorkbenchExe
Override workbench/target/release/executor-workbench.exe.

.PARAMETER ReportFile
Override out/live/preflight-report.json.

.PARAMETER Json
Also print the report as one compressed JSON line on stdout.
#>
[CmdletBinding()]
param(
    [ValidateSet('Live', 'Mock')][string]$Mode = 'Live',
    [int]$ClientPid = 0,
    [string]$ClientPath,
    [string]$InjectorPath,
    [string]$ModuleDll,
    [string]$WorkbenchExe,
    [int]$ExecPort = 1212,
    [int]$ConsolePort = 1213,
    [string]$ReportFile,
    [string]$LogFile,
    [switch]$Json
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\_lib.ps1')
. (Join-Path $PSScriptRoot '_live_lib.ps1')

$repo = Get-RepoRoot
$outDir = Get-LiveOutDir
if (-not $ReportFile) { $ReportFile = Get-LiveReportPath 'preflight-report.json' }
if (-not $LogFile) { $LogFile = Join-Path $outDir ('preflight-' + (Get-Timestamp) + '.log') }

$checks = New-Object System.Collections.Generic.List[object]

function Add-Check {
    param([string]$Name, [string]$Status, [string]$Detail, [bool]$Gating = $false)
    [void]$checks.Add([ordered]@{ name = $Name; status = $Status; detail = $Detail; gating = $Gating })
    Add-LiveLog ('[' + $Status + '] ' + $Name + ': ' + $Detail)
}

function Resolve-Candidate {
    param([string[]]$Candidates)
    foreach ($candidate in $Candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) { return $candidate }
    }
    return $null
}

function Get-ArtifactInfo {
    param([string]$Path)
    if (-not $Path) { return $null }
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    $item = Get-Item -LiteralPath $Path
    return [ordered]@{
        path = $item.FullName
        bytes = $item.Length
        sha256 = (Get-FileSha256 -Path $item.FullName)
    }
}

$report = New-LiveReport -Kind 'preflight' -Mode $Mode
$report['execPort'] = $ExecPort
$report['consolePort'] = $ConsolePort

# ------------------------------------------------------------------ client
$client = [ordered]@{ pid = 0; path = ''; name = ''; found = $false }
if ($Mode -eq 'Live') {
    if ($ClientPid -gt 0) {
        $proc = Get-Process -Id $ClientPid -ErrorAction SilentlyContinue
        if ($proc) {
            $client.pid = $proc.Id
            $client.name = $proc.ProcessName
            try { $client.path = $proc.Path } catch { }
            $client.found = $true
        }
    } else {
        $proc = Get-Process -Name 'RobloxPlayerBeta' -ErrorAction SilentlyContinue | Sort-Object StartTime -Descending | Select-Object -First 1
        if ($proc) {
            $client.pid = $proc.Id
            $client.name = $proc.ProcessName
            try { $client.path = $proc.Path } catch { }
            $client.found = $true
        }
    }
    if ($client.found) {
        Add-Check -Name 'client_process' -Status 'pass' -Detail ('pid ' + $client.pid + ' ' + $client.path) -Gating $true
    } else {
        Add-Check -Name 'client_process' -Status 'fail' -Detail 'RobloxPlayerBeta.exe is not running; start the client first' -Gating $true
    }
} else {
    $mockPid = $PID
    $mockPath = Get-PowerShellHostPath
    if ($ClientPid -gt 0) { $mockPid = $ClientPid }
    if ($ClientPath) { $mockPath = $ClientPath }
    $client.pid = $mockPid
    $client.path = $mockPath
    $client.name = 'mock-client'
    $client.found = $true
    Add-Check -Name 'client_process' -Status 'skip' -Detail ('mock mode: client is pid ' + $mockPid) -Gating $false
}
$report['client'] = $client

if ($Mode -eq 'Live' -and $client.path) {
    $expected = [System.IO.Path]::Combine($env:LOCALAPPDATA, 'Roblox')
    if ($client.path.StartsWith($expected, [System.StringComparison]::OrdinalIgnoreCase)) {
        Add-Check -Name 'client_path' -Status 'pass' -Detail ('under LOCALAPPDATA\Roblox') -Gating $false
    } else {
        Add-Check -Name 'client_path' -Status 'warn' -Detail ('client path is outside LOCALAPPDATA\Roblox: ' + $client.path) -Gating $false
    }
}

# --------------------------------------------------------------- artifacts
if ($InjectorPath) {
    $injectorResolved = $InjectorPath
    $injectorGating = $true
} else {
    $injectorResolved = Join-Path $repo 'out\cmake-injector\executor-inject.exe'
    $injectorGating = $true
}
if (-not (Test-Path -LiteralPath $injectorResolved)) {
    Add-Check -Name 'injector' -Status 'fail' -Detail ('missing: ' + $injectorResolved + ' (run scripts\build.ps1)') -Gating $injectorGating
} else {
    $injectorInfo = Get-ArtifactInfo -Path $injectorResolved
    Add-Check -Name 'injector' -Status 'pass' -Detail ($injectorInfo.path + ' (' + $injectorInfo.bytes + ' bytes)') -Gating $injectorGating
    $report['injector'] = $injectorInfo
}

if ($ModuleDll) {
    $moduleResolved = $ModuleDll
} else {
    $moduleResolved = Resolve-Candidate -Candidates @(
        (Join-Path $repo 'module\build\Lunar-Module.dll'),
        (Join-Path $repo 'module\x64\Release\Lunar-Module.dll'),
        (Join-Path $repo 'module\Release\Lunar-Module.dll')
    )
}
if (-not $moduleResolved -or -not (Test-Path -LiteralPath $moduleResolved)) {
    Add-Check -Name 'module_dll' -Status 'fail' -Detail 'Lunar-Module.dll not found; build the module first' -Gating $true
} else {
    $moduleInfo = Get-ArtifactInfo -Path $moduleResolved
    Add-Check -Name 'module_dll' -Status 'pass' -Detail ($moduleInfo.path + ' (' + $moduleInfo.bytes + ' bytes)') -Gating $true
    $report['module'] = $moduleInfo
}

if ($WorkbenchExe) {
    $workbenchResolved = $WorkbenchExe
} else {
    $workbenchResolved = Resolve-Candidate -Candidates @(
        (Join-Path $repo 'workbench\target\release\executor-workbench.exe'),
        (Join-Path $repo 'workbench\target\debug\executor-workbench.exe')
    )
}
$workbench = [ordered]@{ path = ''; found = $false; status = $null; exitCode = -1 }
if ($workbenchResolved -and (Test-Path -LiteralPath $workbenchResolved)) {
    $workbench.path = (Resolve-Path -LiteralPath $workbenchResolved).Path
    $workbench.found = $true
    $statusRun = Invoke-LiveProcess -FilePath $workbench.path -Arguments @('status', '--json', '--exec-port', [string]$ExecPort, '--console-port', [string]$ConsolePort) -TimeoutMs 15000
    $workbench.exitCode = $statusRun.exitCode
    $text = $statusRun.stdout.Trim()
    if ($text) {
        try {
            $workbench.status = ($text | ConvertFrom-Json)
            Add-Check -Name 'workbench_status' -Status 'pass' -Detail ('exit ' + $statusRun.exitCode + ', exec reachable=' + [string]$workbench.status.exec.reachable) -Gating $false
        } catch {
            Add-Check -Name 'workbench_status' -Status 'warn' -Detail ('status output was not JSON: ' + $text.Substring(0, [Math]::Min(120, $text.Length))) -Gating $false
        }
    } else {
        Add-Check -Name 'workbench_status' -Status 'warn' -Detail ('status produced no output (exit ' + $statusRun.exitCode + ')') -Gating $false
    }
} else {
    Add-Check -Name 'workbench_status' -Status 'warn' -Detail 'executor-workbench.exe not found; workbench status unavailable' -Gating $false
}
$report['workbench'] = $workbench

$suncPath = Join-Path $repo 'tests\sunc\sunc.lua'
if (Test-Path -LiteralPath $suncPath) {
    $suncItem = Get-Item -LiteralPath $suncPath
    Add-Check -Name 'sunc_suite' -Status 'pass' -Detail ('tests\sunc\sunc.lua (' + $suncItem.Length + ' bytes)') -Gating $false
    $report['sunc'] = [ordered]@{ path = $suncItem.FullName; bytes = $suncItem.Length }
} else {
    Add-Check -Name 'sunc_suite' -Status 'warn' -Detail 'tests\sunc\sunc.lua is missing; the sUNC runner cannot run' -Gating $false
}

# ------------------------------------------------------------------ verdict
$failed = @($checks | Where-Object { $_.gating -and $_.status -eq 'fail' })
$report['ok'] = ($failed.Count -eq 0)
$report['failedGatingChecks'] = @($failed | ForEach-Object { $_.name })
$report['checks'] = $checks.ToArray()

Save-LiveLog -Path $LogFile | Out-Null
Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }

if (-not $Json) {
    Write-Output ('preflight: mode=' + $Mode + ' ok=' + [string]$report.ok)
    foreach ($check in $checks) {
        Write-Output ('  [' + $check.status + '] ' + $check.name + ': ' + $check.detail)
    }
    Write-Output ('report: ' + $ReportFile)
}

if ($report.ok) { exit 0 }
exit 1
