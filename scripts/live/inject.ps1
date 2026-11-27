#requires -Version 5.1
<#
.SYNOPSIS
W8 injection: runs executor-inject.exe against the live client with bounded
retries, then optionally waits for the module's 1212 listener to appear.

.DESCRIPTION
Never launches Roblox, never opens a window. The injector is invoked hidden with
captured output. Retries happen for transient failures; exit code 2 (usage) is
not retried because the arguments cannot improve. Nothing is retried after the
attempt budget or the per-attempt timeout.

Exit codes: 0 injected, 1 gave up, 2 setup error.
Writes out/live/inject-report.json and prints the report with -Json.

.PARAMETER ModuleDll
DLL to inject. Defaults to the first existing module build output.

.PARAMETER ClientName
Process name for the injector. Default RobloxPlayerBeta.exe.

.PARAMETER ClientPid
Numeric pid instead of a process name (0 keeps the name lookup).

.PARAMETER InjectorPath
Default out/cmake-injector/executor-inject.exe.

.PARAMETER Retries
Attempt budget. Default 3.

.PARAMETER RetryDelayMs
Delay between attempts. Default 1000.

.PARAMETER TimeoutSeconds
Per-attempt timeout. Default 30.

.PARAMETER VerifyExecPort
Wait this long for the module's 1212 listener after a successful inject.
0 disables the wait.

.PARAMETER Json
Also print the report as one compressed JSON line on stdout.
#>
[CmdletBinding()]
param(
    [string]$ModuleDll,
    [string]$ClientName = 'RobloxPlayerBeta.exe',
    [int]$ClientPid = 0,
    [string]$InjectorPath,
    [int]$Retries = 3,
    [int]$RetryDelayMs = 1000,
    [int]$TimeoutSeconds = 30,
    [int]$VerifyExecPort = 1212,
    [int]$VerifyTimeoutSeconds = 10,
    [switch]$Force,
    [string]$ReportFile,
    [string]$LogFile,
    [switch]$Json
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\_lib.ps1')
. (Join-Path $PSScriptRoot '_live_lib.ps1')

$repo = Get-RepoRoot
$outDir = Get-LiveOutDir
if (-not $ReportFile) { $ReportFile = Get-LiveReportPath 'inject-report.json' }
if (-not $LogFile) { $LogFile = Join-Path $outDir ('inject-' + (Get-Timestamp) + '.log') }

$report = New-LiveReport -Kind 'inject' -Mode 'Live'
$report['client'] = [ordered]@{ pid = $ClientPid; name = $ClientName }

if (-not $ModuleDll) {
    $candidates = @(
        (Join-Path $repo 'module\build\Lunar-Module.dll'),
        (Join-Path $repo 'module\x64\Release\Lunar-Module.dll'),
        (Join-Path $repo 'module\Release\Lunar-Module.dll')
    )
    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate) { $ModuleDll = $candidate; break }
    }
}
if (-not $InjectorPath) {
    $InjectorPath = Join-Path $repo 'out\cmake-injector\executor-inject.exe'
}

if (-not $ModuleDll -or -not (Test-Path -LiteralPath $ModuleDll)) {
    $report['ok'] = $false
    $report['error'] = 'module DLL not found; build the module first'
    Save-LiveLog -Path $LogFile | Out-Null
    Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }
    if (-not $Json) { Write-Output ('inject: setup error: ' + $report.error) }
    exit 2
}
if (-not (Test-Path -LiteralPath $InjectorPath)) {
    $report['ok'] = $false
    $report['error'] = ('injector not found: ' + $InjectorPath + '; run scripts\build.ps1')
    Save-LiveLog -Path $LogFile | Out-Null
    Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }
    if (-not $Json) { Write-Output ('inject: setup error: ' + $report.error) }
    exit 2
}

$ModuleDll = (Resolve-Path -LiteralPath $ModuleDll).Path
$InjectorPath = (Resolve-Path -LiteralPath $InjectorPath).Path
$report['moduleDll'] = [ordered]@{ path = $ModuleDll; sha256 = (Get-FileSha256 -Path $ModuleDll) }
$report['injector'] = [ordered]@{ path = $InjectorPath; sha256 = (Get-FileSha256 -Path $InjectorPath) }

$target = $ClientName
if ($ClientPid -gt 0) { $target = [string]$ClientPid }
$report['target'] = $target
$report['forced'] = [bool]$Force

if ($VerifyExecPort -gt 0 -and -not $Force) {
    if (Wait-TcpOpen -Port $VerifyExecPort -TimeoutMs 300) {
        $report['ok'] = $false
        $report['error'] = ('127.0.0.1:' + $VerifyExecPort + ' is already accepting scripts; the module looks loaded. Pass -Force to re-inject.')
        Save-LiveLog -Path $LogFile | Out-Null
        Save-LiveReport -Report $report -Path $ReportFile | Out-Null
        if ($Json) { Write-LiveReportStdout -Report $report }
        if (-not $Json) { Write-Output ('inject: ' + $report.error) }
        exit 1
    }
    Add-LiveLog ('127.0.0.1:' + $VerifyExecPort + ' is free before injection')
}

$attempts = New-Object System.Collections.Generic.List[object]
$ok = $false
$finalCode = -1
$started = Get-Date

for ($attempt = 1; $attempt -le [Math]::Max(1, $Retries); $attempt++) {
    Add-LiveLog ('attempt ' + $attempt + ': ' + $InjectorPath + ' "' + $ModuleDll + '" "' + $target + '"')
    $attemptStarted = Get-Date
    $run = Invoke-LiveProcess -FilePath $InjectorPath -Arguments @($ModuleDll, $target) -TimeoutMs ([Math]::Max(1000, $TimeoutSeconds * 1000))
    $elapsedMs = [int]((Get-Date) - $attemptStarted).TotalMilliseconds
    $finalCode = $run.exitCode
    $entry = [ordered]@{
        attempt = $attempt
        exitCode = $run.exitCode
        timedOut = $run.timedOut
        durationMs = $elapsedMs
        stdout = $run.stdout.Trim()
        stderr = $run.stderr.Trim()
    }
    [void]$attempts.Add($entry)
    Add-LiveLog ('  exit ' + $run.exitCode + ' in ' + $elapsedMs + ' ms, stderr: ' + $entry.stderr)

    if ($run.exitCode -eq 0 -and -not $run.timedOut) {
        $ok = $true
        break
    }
    if ($run.exitCode -eq 2) {
        Add-LiveLog '  exit 2 is a usage error; not retrying'
        break
    }
    if ($attempt -lt $Retries) { Start-Sleep -Milliseconds ([Math]::Max(0, $RetryDelayMs)) }
}

$report['ok'] = $ok
$report['attempts'] = $attempts.ToArray()
$report['attemptCount'] = $attempts.Count
$report['exitCode'] = $finalCode
$report['durationSeconds'] = [Math]::Round(((Get-Date) - $started).TotalSeconds, 3)

$execReachable = $null
if ($ok -and $VerifyExecPort -gt 0) {
    Add-LiveLog ('waiting for 127.0.0.1:' + $VerifyExecPort + ' up to ' + $VerifyTimeoutSeconds + ' s')
    $execReachable = Wait-TcpOpen -Port $VerifyExecPort -TimeoutMs ([Math]::Max(1000, $VerifyTimeoutSeconds * 1000))
    Add-LiveLog ('  exec port reachable: ' + [string]$execReachable)
}
$report['execReachable'] = $execReachable

Save-LiveLog -Path $LogFile | Out-Null
Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }

if (-not $Json) {
    Write-Output ('inject: ok=' + [string]$ok + ' attempts=' + $attempts.Count + ' exit=' + $finalCode + ' execReachable=' + [string]$execReachable)
    Write-Output ('report: ' + $ReportFile)
}

if ($ok) { exit 0 }
exit 1
