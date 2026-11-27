#requires -Version 5.1
<#
.SYNOPSIS
W8 live run: preflight, inject, smoke, sUNC, one summary report.

.DESCRIPTION
Stages run as child PowerShell processes. Preflight gates everything: nothing is
injected and no script is sent when it fails. Injection gates the script stages:
when injection fails or is skipped without a reachable module, smoke and sUNC do
not run. In Mock mode (offline validation) injection is skipped automatically and
the stages talk to tests/live/mock-module.ps1 on -ExecPort/-ConsolePort.

Nothing here launches Roblox; the operator starts the client and this script
checks, injects and probes it. Loopback only, no windows.

Writes out/live/live-report.json and exits 0 only when every executed stage
passed.

.PARAMETER Mode
Live (default) or Mock. Mock requires -SkipInject (implied) and mock ports.

.PARAMETER ExecPort
Script channel port for the stages. Default 1212.

.PARAMETER ConsolePort
Console channel port for the stages. Default 1213.

.PARAMETER SkipInject
Do not inject (use when the module is already loaded; preflight may confirm it).

.PARAMETER SkipSmoke
Do not run the smoke probes.

.PARAMETER SkipSunc
Do not run the sUNC suite.

.PARAMETER Json
Also print the summary as one compressed JSON line on stdout.
#>
[CmdletBinding()]
param(
    [ValidateSet('Live', 'Mock')][string]$Mode = 'Live',
    [int]$ExecPort = 1212,
    [int]$ConsolePort = 1213,
    [string]$ModuleDll,
    [string]$InjectorPath,
    [switch]$SkipInject,
    [switch]$SkipSmoke,
    [switch]$SkipSunc,
    [string]$ReportFile,
    [switch]$Json
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\_lib.ps1')
. (Join-Path $PSScriptRoot '_live_lib.ps1')

$repo = Get-RepoRoot
$outDir = Get-LiveOutDir
if (-not $ReportFile) { $ReportFile = Get-LiveReportPath 'live-report.json' }

$steps = New-Object System.Collections.Generic.List[object]
$overallOk = $true

function Invoke-Stage {
    param([string]$Name, [string]$ScriptName, [string[]]$Arguments, [int]$TimeoutMs)
    $scriptPath = Join-Path $PSScriptRoot $ScriptName
    $result = Invoke-LiveChildScript -ScriptPath $scriptPath -Arguments $Arguments -TimeoutMs $TimeoutMs
    [void]$steps.Add([ordered]@{
        name = $Name
        script = $scriptPath
        exitCode = $result.exitCode
        timedOut = $result.timedOut
        ok = ($result.exitCode -eq 0)
        stdout = $result.stdout.Trim()
        stderr = $result.stderr.Trim()
    })
    return $result.exitCode
}

function Add-Skipped {
    param([string]$Name, [string]$Reason)
    [void]$steps.Add([ordered]@{
        name = $Name
        script = ''
        exitCode = 0
        timedOut = $false
        ok = $true
        skipped = $true
        stdout = ''
        stderr = $Reason
    })
    Add-LiveLog ('skipped ' + $Name + ': ' + $Reason)
}

$report = New-LiveReport -Kind 'live-run' -Mode $Mode
$report['execPort'] = $ExecPort
$report['consolePort'] = $ConsolePort

$preflightArgs = @('-Mode', $Mode, '-ExecPort', [string]$ExecPort, '-ConsolePort', [string]$ConsolePort, '-Json')
if ($ModuleDll) { $preflightArgs += @('-ModuleDll', $ModuleDll) }
if ($InjectorPath) { $preflightArgs += @('-InjectorPath', $InjectorPath) }
$preflightCode = Invoke-Stage -Name 'preflight' -ScriptName 'preflight.ps1' -Arguments $preflightArgs -TimeoutMs 120000

$moduleAvailable = $false
if ($preflightCode -ne 0) {
    $overallOk = $false
    Add-Skipped -Name 'inject' -Reason 'preflight failed'
    Add-Skipped -Name 'smoke' -Reason 'preflight failed'
    Add-Skipped -Name 'sunc' -Reason 'preflight failed'
} else {
    if ($Mode -eq 'Mock' -or $SkipInject) {
        Add-Skipped -Name 'inject' -Reason ('mode=' + $Mode + ' or -SkipInject')
        $moduleAvailable = $true
    } else {
        $injectCode = Invoke-Stage -Name 'inject' -ScriptName 'inject.ps1' -Arguments @('-Json', '-VerifyExecPort', [string]$ExecPort) -TimeoutMs 180000
        if ($injectCode -eq 0) {
            $moduleAvailable = $true
        } else {
            $overallOk = $false
        }
    }

    if (-not $moduleAvailable) {
        Add-Skipped -Name 'smoke' -Reason 'module is not available (injection failed)'
        Add-Skipped -Name 'sunc' -Reason 'module is not available (injection failed)'
    } else {
        if ($SkipSmoke) {
            Add-Skipped -Name 'smoke' -Reason '-SkipSmoke'
        } else {
            $smokeCode = Invoke-Stage -Name 'smoke' -ScriptName 'smoke.ps1' -Arguments @('-Mode', $Mode, '-ExecPort', [string]$ExecPort, '-ConsolePort', [string]$ConsolePort, '-Json') -TimeoutMs 300000
            if ($smokeCode -ne 0) { $overallOk = $false }
        }
        if ($SkipSunc) {
            Add-Skipped -Name 'sunc' -Reason '-SkipSunc'
        } else {
            $suncCode = Invoke-Stage -Name 'sunc' -ScriptName 'sunc.ps1' -Arguments @('-Mode', $Mode, '-ExecPort', [string]$ExecPort, '-ConsolePort', [string]$ConsolePort, '-Json') -TimeoutMs 1200000
            if ($suncCode -ne 0) { $overallOk = $false }
        }
    }
}

$report['ok'] = $overallOk
$report['steps'] = $steps.ToArray()
$report['reports'] = [ordered]@{
    preflight = (Join-Path $outDir 'preflight-report.json')
    inject = (Join-Path $outDir 'inject-report.json')
    smoke = (Join-Path $outDir 'smoke-report.json')
    sunc = (Join-Path $outDir 'sunc-report.json')
}

Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }

if (-not $Json) {
    Write-Output ('live: mode=' + $Mode + ' ok=' + [string]$overallOk)
    foreach ($step in $steps) {
        $state = '[' + $step.exitCode + ']'
        if ($step.ContainsKey('skipped') -and $step.skipped) { $state = '[skip]' }
        Write-Output ('  ' + $state + ' ' + $step.name + ' ' + $step.stderr)
    }
    Write-Output ('report: ' + $ReportFile)
}

if ($overallOk) { exit 0 }
exit 1
