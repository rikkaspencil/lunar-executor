#requires -Version 5.1
<#
.SYNOPSIS
W8 smoke test: sends one small script per feature to the module and checks the
console marker that comes back.

.DESCRIPTION
Probes: print, game:GetService, hookfunction, Drawing, file (writefile/readfile/
delfile) and a localhost HttpGet against a one-shot 127.0.0.1 HTTP server this
script starts. Console frames are read from 127.0.0.1:<ConsolePort>; scripts are
sent to 127.0.0.1:<ExecPort> with the module framing. Never launches Roblox and
never opens a window.

Mock mode hits tests/live/mock-module.ps1 instead: the mock answers each probe
marker directly, so the framing and marker parser are validated offline.

Exit codes: 0 every probe ok, 1 a probe failed or timed out, 2 setup error.
Writes out/live/smoke-report.json and prints the report with -Json.

.PARAMETER Mode
Live (default) or Mock.

.PARAMETER ExecPort
Script channel port. Default 1212.

.PARAMETER ConsolePort
Console capture port. Default 1213.

.PARAMETER ProbeTimeoutSeconds
Per-probe console wait. Default 10.

.PARAMETER Json
Also print the report as one compressed JSON line on stdout.
#>
[CmdletBinding()]
param(
    [ValidateSet('Live', 'Mock')][string]$Mode = 'Live',
    [int]$ExecPort = 1212,
    [int]$ConsolePort = 1213,
    [int]$ProbeTimeoutSeconds = 10,
    [string]$ReportFile,
    [string]$LogFile,
    [switch]$Json
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\_lib.ps1')
. (Join-Path $PSScriptRoot '_live_lib.ps1')

$repo = Get-RepoRoot
$outDir = Get-LiveOutDir
if (-not $ReportFile) { $ReportFile = Get-LiveReportPath 'smoke-report.json' }
if (-not $LogFile) { $LogFile = Join-Path $outDir ('smoke-' + (Get-Timestamp) + '.log') }

$report = New-LiveReport -Kind 'smoke' -Mode $Mode
$report['execPort'] = $ExecPort
$report['consolePort'] = $ConsolePort

$capture = $null
$http = $null
$results = New-Object System.Collections.Generic.List[object]
$exitCode = 0

try {
    try {
        $capture = New-ConsoleCapture -Port $ConsolePort
    } catch {
        $report['ok'] = $false
        $report['error'] = ('cannot listen on 127.0.0.1:' + $ConsolePort + ': ' + $_.Exception.Message)
        Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }
        if (-not $Json) { Write-Output ('smoke: setup error: ' + $report.error) }
        exit 2
    }
    $http = New-LoopbackHttp -Body 'w8-ok'
    $report['httpPort'] = $http.Port
    Add-LiveLog ('console capture: 127.0.0.1:' + $capture.Port + ' | localhost http probe: 127.0.0.1:' + $http.Port)

    $probes = @(
        @{ name = 'print'; script = 'local ok = pcall(function() print("__W8_SMOKE:print:ok") end) if not ok then print("__W8_SMOKE:print:fail") end' },
        @{ name = 'getservice'; script = 'local ok, service = pcall(function() return game:GetService("RunService") end) if ok and service ~= nil then print("__W8_SMOKE:getservice:ok") else print("__W8_SMOKE:getservice:fail") end' },
        @{ name = 'hookfunction'; script = 'local ok = pcall(function() local original = function() return 1 end local hooked = hookfunction(original, function() return 2 end) assert(original() == 2, "hook did not apply") end) print("__W8_SMOKE:hookfunction:" .. (ok and "ok" or "fail"))' },
        @{ name = 'drawing'; script = 'local ok = pcall(function() local drawing = Drawing.new("Text") assert(drawing ~= nil, "Drawing.new returned nil") drawing:Destroy() end) print("__W8_SMOKE:drawing:" .. (ok and "ok" or "fail"))' },
        @{ name = 'file'; script = 'local name = "w8-smoke.txt" local ok = pcall(function() writefile(name, "w8") assert(isfile(name), "isfile false after writefile") assert(readfile(name) == "w8", "readfile mismatch") delfile(name) end) print("__W8_SMOKE:file:" .. (ok and "ok" or "fail"))' },
        @{ name = 'httpget'; script = 'local ok, body = pcall(function() return game:HttpGet("http://127.0.0.1:`__W8_HTTP_PORT__`/w8") end) if ok and type(body) == "string" and body:find("w8-ok", 1, true) then print("__W8_SMOKE:httpget:ok") else print("__W8_SMOKE:httpget:fail") end' }
    )

    foreach ($probe in $probes) {
        $probeName = [string]$probe.name
        $script = ([string]$probe.script).Replace('`__W8_HTTP_PORT__`', [string]$http.Port)
        $sink = New-Object System.Collections.Generic.List[string]
        $started = Get-Date
        $sendError = ''
        $marker = ''
        $status = 'timeout'

        try {
            Send-ScriptText -Port $ExecPort -Text $script -TimeoutMs 5000
        } catch {
            $sendError = $_.Exception.Message
            $status = 'send-failed'
        }

        if (-not $sendError) {
            if ($probeName -eq 'httpget' -and $Mode -eq 'Live') {
                $served = Complete-LoopbackHttp -Http $http -TimeoutMs ([Math]::Max(1000, $ProbeTimeoutSeconds * 1000))
                Add-LiveLog ('  http probe served locally: ' + [string]$served)
            }
            $read = Read-ConsoleFrames -Capture $capture -Sink $sink -StopPatterns @(('^__W8_SMOKE:' + $probeName + ':')) -TimeoutSeconds $ProbeTimeoutSeconds -IdleSeconds ([Math]::Max(2, $ProbeTimeoutSeconds))
            $pattern = '^__W8_SMOKE:' + $probeName + ':(ok|fail)$'
            foreach ($line in $sink) {
                if ($line -match $pattern) {
                    $marker = $line
                    if ($Matches[1] -eq 'ok') { $status = 'ok' } else { $status = 'fail' }
                    break
                }
            }
            if ($status -eq 'timeout' -and $read.disconnected) { $status = 'disconnected' }
        }

        $elapsedMs = [int]((Get-Date) - $started).TotalMilliseconds
        [void]$results.Add([ordered]@{
            name = $probeName
            status = $status
            marker = $marker
            detail = $sendError
            elapsedMs = $elapsedMs
        })
        Add-LiveLog ('probe ' + $probeName + ': ' + $status + ' in ' + $elapsedMs + ' ms ' + $marker + ' ' + $sendError)
        if ($status -ne 'ok') { $exitCode = 1 }
    }
} finally {
    if ($null -ne $http) { Close-LoopbackHttp -Http $http }
    if ($null -ne $capture) { Close-ConsoleCapture -Capture $capture }
}

$report['ok'] = ($exitCode -eq 0)
$report['probes'] = $results.ToArray()
$report['durationSeconds'] = [Math]::Round(((Get-Date) - [datetime]$report.generatedAt).TotalSeconds, 3)
$report['consoleTail'] = @($results | ForEach-Object { $_.name + '=' + $_.status })

Save-LiveLog -Path $LogFile | Out-Null
Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }

if (-not $Json) {
    Write-Output ('smoke: mode=' + $Mode + ' ok=' + [string]$report.ok)
    foreach ($result in $results) {
        Write-Output ('  [' + $result.status + '] ' + $result.name + ' ' + $result.elapsedMs + ' ms ' + $result.marker)
    }
    Write-Output ('report: ' + $ReportFile)
}

if ($exitCode -eq 0) { exit 0 }
exit 1
