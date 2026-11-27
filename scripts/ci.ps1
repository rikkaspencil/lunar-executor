#requires -Version 5.1
<#
.SYNOPSIS
Offline CI for executor-rebuild: bootstrap, build, test, audit, JSON report.

.DESCRIPTION
Runs the sibling scripts in order as separate PowerShell processes and records each
exit code:
  scripts/bootstrap.ps1
  scripts/build.ps1 -Config <Config>
  scripts/test.ps1
  scripts/audit.ps1
Every step is attempted (a failing build still gets tested and audited). Per-step output
is captured to out/ci-<step>.log and summarised into out/ci-<timestamp>.log. The machine
readable report is out/ci-report.json. Exits non-zero when any step failed.

No network, no GUI, no Roblox process. Offline cargo (CARGO_NET_OFFLINE=true).

.PARAMETER Config
Build configuration. Default Release.

.PARAMETER ReportFile
Report path. Default out/ci-report.json

.PARAMETER LogFile
Master log path. Default out/ci-<timestamp>.log

.PARAMETER KeepStepLogs
Keep per-step logs (they are kept by default; the switch exists for clarity).

.PARAMETER GateAudit
Fail CI when the audit reports a DENY. By default the audit runs with -ReportOnly: the
report and summary are produced and recorded in ci-report.json, but known findings in the
leaked module source do not block the build gate.
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Config = 'Release',
    [string]$ReportFile,
    [string]$LogFile,
    [switch]$KeepStepLogs,
    [switch]$GateAudit
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '_lib.ps1')

$repo = Get-RepoRoot
$outDir = Ensure-Directory (Join-Path $repo 'out')
if (-not $ReportFile) { $ReportFile = Join-Path $outDir 'ci-report.json' }
if (-not $LogFile) { $LogFile = Join-Path $outDir ('ci-' + (Get-Timestamp) + '.log') }

$stamp = Get-Timestamp
$psExe = (Get-Process -Id $PID).Path
$env:CARGO_NET_OFFLINE = 'true'
$env:CARGO_TERM_COLOR = 'never'

$steps = New-Object System.Collections.Generic.List[object]
$failedSteps = 0
$exitCode = 0
$startedAt = Get-Date

function Invoke-Step {
    param(
        [string]$Name,
        [string]$Script,
        [string[]]$Arguments = @()
    )
    $stepStart = Get-Date
    $stepLog = Join-Path $outDir ('ci-' + $stamp + '-' + $Name + '.log')
    $display = 'scripts\' + $Script
    if ($Arguments.Count -gt 0) { $display = $display + ' ' + ($Arguments -join ' ') }
    Write-Step ($Name + ': ' + $display)

    $code = 127
    $startError = ''
    try {
        & $psExe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot $Script) @Arguments *> $stepLog
        $code = $LASTEXITCODE
        if ($null -eq $code) { $code = 0 }
    } catch {
        $startError = $_.Exception.Message
    }
    $duration = [int]((Get-Date) - $stepStart).TotalMilliseconds

    $lines = @()
    if (Test-Path -LiteralPath $stepLog) {
        $lines = @(Get-Content -LiteralPath $stepLog -Encoding UTF8 -ErrorAction SilentlyContinue)
    }
    $tail = $lines
    if ($lines.Count -gt 60) {
        $head = $lines | Select-Object -First 12
        $tail = @($head) + @('    ... ' + ($lines.Count - 72) + ' log lines omitted, see ' + $stepLog) + @($lines | Select-Object -Last 60)
    }
    foreach ($l in $tail) { Add-LogLine ([string]$l) }

    $status = 'fail'
    if ($code -eq 0) { $status = 'pass' }
    Add-LogLine ('    [' + $Name + '] exit ' + $code + ' in ' + $duration + ' ms')
    if ($status -eq 'fail') { $failedSteps++ }

    $entry = [ordered]@{
        name = $Name
        command = $display
        status = $status
        exitCode = $code
        durationMs = $duration
        log = $stepLog
        startedAt = $stepStart.ToString('o')
    }
    if ($startError) { $entry['error'] = $startError }
    [void]$steps.Add($entry)
    return $code
}

try {
    Start-PipelineLog -Path $LogFile
    Add-LogLine ('repo: ' + $repo)
    Add-LogLine ('config: ' + $Config)
    Add-LogLine ('powershell: ' + $PSVersionTable.PSVersion.ToString() + ' (' + $psExe + ')')

    [void](Invoke-Step -Name 'bootstrap' -Script 'bootstrap.ps1' -Arguments @('-Quiet'))
    [void](Invoke-Step -Name 'build' -Script 'build.ps1' -Arguments @('-Config', $Config))
    [void](Invoke-Step -Name 'test' -Script 'test.ps1')
    $auditArgs = @('-ReportOnly')
    if ($GateAudit) { $auditArgs = @() }
    [void](Invoke-Step -Name 'audit' -Script 'audit.ps1' -Arguments $auditArgs)

    # ------------------------------------------------------ collect artifacts
    $artifacts = [ordered]@{}
    $dll = Join-Path $repo 'module\build\Lunar-Module.dll'
    $artifacts['moduleDll'] = [ordered]@{ path = $dll; exists = (Test-Path -LiteralPath $dll) }
    if (Test-Path -LiteralPath $dll) {
        $artifacts['moduleDll']['bytes'] = (Get-Item -LiteralPath $dll).Length
        $artifacts['moduleDll']['sha256'] = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
    }
    $workbenchExe = Join-Path $repo 'workbench\target\release\executor-workbench.exe'
    $artifacts['workbenchExe'] = [ordered]@{ path = $workbenchExe; exists = (Test-Path -LiteralPath $workbenchExe) }
    $injectorExe = Join-Path $outDir 'cmake-injector\executor-inject.exe'
    $probeDll = Join-Path $outDir 'cmake-injector\probe.dll'
    $artifacts['injectorExe'] = [ordered]@{ path = $injectorExe; exists = (Test-Path -LiteralPath $injectorExe) }
    $artifacts['probeDll'] = [ordered]@{ path = $probeDll; exists = (Test-Path -LiteralPath $probeDll) }
    $auditReport = Join-Path $outDir 'audit-report.txt'
    $artifacts['auditReport'] = [ordered]@{ path = $auditReport; exists = (Test-Path -LiteralPath $auditReport) }

    # ---------------------------------------------------------- toolchain info
    $toolchain = [ordered]@{}
    $toolchainPath = Join-Path $outDir 'toolchain.json'
    if (Test-Path -LiteralPath $toolchainPath) {
        try {
            $tc = Get-Content -Raw -LiteralPath $toolchainPath | ConvertFrom-Json
            $toolchain['ok'] = [bool]$tc.ok
            $toolchain['msvc'] = [string]$tc.required.msvc.version
            $toolchain['cl'] = [string]$tc.required.msvc.clVersion
            $toolchain['msbuild'] = [string]$tc.required.msbuild.version
            $toolchain['windowsSdk'] = [string]$tc.required.windowsSdk.version
            $toolchain['cargo'] = [string]$tc.required.cargo.version
            $toolchain['rustc'] = [string]$tc.required.rustc.version
            $toolchain['git'] = [string]$tc.required.git.version
        } catch {
            $toolchain['error'] = $_.Exception.Message
        }
    }

    # ------------------------------------------------------------- audit body
    $auditSummary = $null
    $auditSummaryPath = Join-Path $outDir 'audit-summary.json'
    if (Test-Path -LiteralPath $auditSummaryPath) {
        try { $auditSummary = Get-Content -Raw -LiteralPath $auditSummaryPath | ConvertFrom-Json } catch { $auditSummary = $null }
    }

    $gitCommit = ''
    $gitCmd = Get-Command git -ErrorAction SilentlyContinue
    if ($gitCmd) {
        $gitCommit = (Get-FirstLine ((& $gitCmd.Source -C $repo rev-parse --short HEAD 2>&1 | Out-String)))
    }

    if ($failedSteps -gt 0) { $exitCode = 1 }
    $overall = 'pass'
    if ($exitCode -ne 0) { $overall = 'fail' }

    $buildLog = $LogFile
    $testLog = $LogFile
    foreach ($s in $steps) {
        if ($s.name -eq 'build') { $buildLog = $s.log }
        if ($s.name -eq 'test') { $testLog = $s.log }
    }
    # plain hashtable: Windows PowerShell 5.1 throws "Argument types do not match" when a
    # nested [ordered] dictionary receives an array of ordered dictionaries
    $report = @{}
    $report['schema'] = 1
    $report['generatedAt'] = (Get-Date).ToString('o')
    $report['repoRoot'] = $repo
    $report['gitCommit'] = $gitCommit
    $report['config'] = $Config
    $report['overall'] = $overall
    $report['durationMs'] = [int]((Get-Date) - $startedAt).TotalMilliseconds
    $report['toolchain'] = $toolchain
    # @() on a List[object] of ordered dictionaries throws in Windows PowerShell 5.1; ToArray works
    $report['steps'] = $steps.ToArray()
    $report['audit'] = $auditSummary
    $report['artifacts'] = $artifacts
    $report['logs'] = [ordered]@{ ci = $LogFile; auditReport = $auditReport; build = $buildLog; test = $testLog }

    Write-Utf8NoBom -Path $ReportFile -Text (($report | ConvertTo-Json -Depth 12) + [Environment]::NewLine)

    Write-Step 'summary'
    foreach ($s in $steps) {
        Add-LogLine ('    {0,-10} {1,-6} exit {2,-4} {3} ms' -f $s.name, $s.status, $s.exitCode, $s.durationMs)
    }
    Add-LogLine ''
    Add-LogLine ('CI ' + $overall.ToUpperInvariant())
    Add-LogLine ('report: ' + $ReportFile)
    Add-LogLine ('log:    ' + $LogFile)
} catch {
    Add-LogLine ('FATAL: ' + $_.Exception.Message)
    Add-LogLine ('    at: ' + $_.InvocationInfo.PositionMessage)
    Add-LogLine ('    stack: ' + $_.ScriptStackTrace)
    $exitCode = 1
} finally {
    Save-PipelineLog
}

Write-Host ''
if ($exitCode -eq 0) {
    Write-Host ('CI PASS  report: ' + $ReportFile)
} else {
    Write-Host ('CI FAIL  report: ' + $ReportFile)
}
exit $exitCode
