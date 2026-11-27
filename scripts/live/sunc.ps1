#requires -Version 5.1
<#
.SYNOPSIS
W8 sUNC runner: streams tests/sunc/sunc.lua to the module, rewrites only the
final bootstrap call so the suite's result table is captured, and parses
passed/failed/skipped into out/live/sunc-report.json.

.DESCRIPTION
The suite ends with one exact line:

    bootstrap_sunc((getgenv and getgenv()) or _G)

That line is replaced (nothing else in the file changes) with a pcall plus a
small postlude that prints structured markers:

    __W8_SUNC_TEST:{"test":"...","status":"passed|failed|skipped"}
    __W8_SUNC_SUMMARY:{"passed":N,"failed":N,"skipped":N,"total":N}
    __W8_SUNC_ERROR:<message>          (bootstrap raised)

The runner refuses to build a payload when that line is missing or duplicated,
which is validated by tests/live/run-live-tests.ps1 against fixtures.

Never launches Roblox, never opens a window. Exit codes: 0 suite passed,
1 suite failed or no summary, 124 timeout, 2 setup error.

.PARAMETER Mode
Live (default) or Mock (canned console frames from tests/live/mock-module.ps1).

.PARAMETER ScriptPath
Suite path. Default tests/sunc/sunc.lua.

.PARAMETER ExecPort
Script channel port. Default 1212.

.PARAMETER ConsolePort
Console capture port. Default 1213.

.PARAMETER TimeoutSeconds
Overall wait for the summary. Default 900.

.PARAMETER IdleSeconds
Abort after this much console silence once frames start. Default 30.

.PARAMETER Json
Also print the report as one compressed JSON line on stdout.
#>
[CmdletBinding()]
param(
    [ValidateSet('Live', 'Mock')][string]$Mode = 'Live',
    [string]$ScriptPath,
    [int]$ExecPort = 1212,
    [int]$ConsolePort = 1213,
    [int]$TimeoutSeconds = 900,
    [int]$IdleSeconds = 30,
    [string]$ReportFile,
    [string]$LogFile,
    [switch]$Json
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\_lib.ps1')
. (Join-Path $PSScriptRoot '_live_lib.ps1')

$repo = Get-RepoRoot
$outDir = Get-LiveOutDir
if (-not $ScriptPath) { $ScriptPath = Join-Path $repo 'tests\sunc\sunc.lua' }
if (-not $ReportFile) { $ReportFile = Get-LiveReportPath 'sunc-report.json' }
if (-not $LogFile) { $LogFile = Join-Path $outDir ('sunc-' + (Get-Timestamp) + '.log') }

$report = New-LiveReport -Kind 'sunc' -Mode $Mode
$report['scriptPath'] = $ScriptPath
$report['execPort'] = $ExecPort
$report['consolePort'] = $ConsolePort
$report['timeoutSeconds'] = $TimeoutSeconds
$report['version'] = '2.1.5'

$postlude = @'
local __w8_sunc_ok, __w8_sunc_results, __w8_sunc_passed, __w8_sunc_counts = pcall(bootstrap_sunc, (getgenv and getgenv()) or _G)
do
    local function __w8_escape(value)
        local text = tostring(value)
        if #text > 400 then
            text = string.sub(text, 1, 400)
        end
        text = string.gsub(text, "\\", "\\\\")
        text = string.gsub(text, '"', '\\"')
        text = string.gsub(text, "\n", "\\n")
        text = string.gsub(text, "\r", "\\r")
        text = string.gsub(text, "\t", "\\t")
        return text
    end
    if not __w8_sunc_ok then
        print("__W8_SUNC_ERROR:" .. __w8_escape(__w8_sunc_results))
    else
        if type(__w8_sunc_results) == "table" then
            for _, __w8_entry in ipairs(__w8_sunc_results) do
                local __w8_status = "failed"
                if __w8_entry.skipped then
                    __w8_status = "skipped"
                elseif __w8_entry.passed then
                    __w8_status = "passed"
                end
                print("__W8_SUNC_TEST:{\"test\":\"" .. __w8_escape(__w8_entry.test or "unknown") .. "\",\"status\":\"" .. __w8_status .. "\"}")
            end
        end
        if type(__w8_sunc_counts) == "table" then
            print("__W8_SUNC_SUMMARY:{\"passed\":" .. tostring(__w8_sunc_counts.passed or 0) .. ",\"failed\":" .. tostring(__w8_sunc_counts.failed or 0) .. ",\"skipped\":" .. tostring(__w8_sunc_counts.skipped or 0) .. ",\"total\":" .. tostring(__w8_sunc_counts.total or 0) .. "}")
        else
            print("__W8_SUNC_SUMMARY:{\"passed\":0,\"failed\":0,\"skipped\":0,\"total\":0,\"missing\":true}")
        end
    end
end
'@

function New-SuncPayload {
    param([Parameter(Mandatory=$true)][string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        throw ('suite not found: ' + $Path)
    }
    $source = [System.IO.File]::ReadAllText($Path, [System.Text.Encoding]::UTF8)
    if ($source.Contains('__W8_SUNC_SUMMARY:')) {
        throw 'suite already contains W8 markers; refusing to wrap it twice'
    }
    $entryPattern = '(?m)^[ \t]*bootstrap_sunc\(\(getgenv and getgenv\(\)\) or _G\)[ \t]*\r?$'
    $entry = [regex]::Match($source, $entryPattern)
    if (-not $entry.Success) {
        throw 'suite does not end with the expected bootstrap_sunc entry line; refusing to wrap'
    }
    $all = [regex]::Matches($source, $entryPattern)
    if ($all.Count -ne 1) {
        throw ('expected exactly one bootstrap_sunc entry line, found ' + $all.Count)
    }
    return ($source.Substring(0, $entry.Index) + $postlude + $source.Substring($entry.Index + $entry.Length))
}

$capture = $null
$exitCode = 2
try {
    $payload = New-SuncPayload -Path $ScriptPath
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($payload)
    $report['wrappedBytes'] = $bytes.Length
    $report['sourceBytes'] = (Get-Item -LiteralPath $ScriptPath).Length
    Add-LiveLog ('suite: ' + $ScriptPath + ' (' + $report.sourceBytes + ' bytes) -> payload ' + $bytes.Length + ' bytes')
    if ($bytes.Length -gt 8388608) {
        throw ('wrapped payload is ' + $bytes.Length + ' bytes, above the 8 MiB cap')
    }

    try {
        $capture = New-ConsoleCapture -Port $ConsolePort
    } catch {
        throw ('cannot listen on 127.0.0.1:' + $ConsolePort + ': ' + $_.Exception.Message)
    }
    Add-LiveLog ('console capture: 127.0.0.1:' + $capture.Port)

    $sink = New-Object System.Collections.Generic.List[string]
    $started = Get-Date
    Send-ScriptFrame -Port $ExecPort -Bytes $bytes -TimeoutMs 10000
    Add-LiveLog ('payload sent to 127.0.0.1:' + $ExecPort)

    $read = Read-ConsoleFrames -Capture $capture -Sink $sink -StopPatterns @('^__W8_SUNC_SUMMARY:', '^__W8_SUNC_ERROR:') -TimeoutSeconds $TimeoutSeconds -IdleSeconds $IdleSeconds
    $report['durationSeconds'] = [Math]::Round(((Get-Date) - $started).TotalSeconds, 3)
    $report['timedOut'] = $read.timedOut
    $report['disconnected'] = $read.disconnected
    $report['consoleFrames'] = $read.frames

    $summary = $null
    $errorMarker = ''
    $versionLine = ''
    $perTest = New-Object System.Collections.Generic.List[object]
    foreach ($line in $sink) {
        if ($line -match '^__W8_SUNC_SUMMARY:(.+)$') {
            try { $summary = ($Matches[1] | ConvertFrom-Json) } catch { $report['summaryParseError'] = $_.Exception.Message }
        } elseif ($line -match '^__W8_SUNC_ERROR:(.+)$') {
            $errorMarker = $Matches[1]
        } elseif ($line -match '^__W8_SUNC_TEST:(.+)$') {
            try {
                $entry = ($Matches[1] | ConvertFrom-Json)
                [void]$perTest.Add([ordered]@{ test = [string]$entry.test; status = [string]$entry.status })
            } catch { }
        } elseif ($line -match 'sUNC, VERSION') {
            $versionLine = $line
        }
    }

    $report['versionLine'] = $versionLine
    $report['error'] = $errorMarker
    $report['counts'] = $null
    $report['perTest'] = $perTest.ToArray()
    $report['perTestCount'] = $perTest.Count
    $report['consoleTail'] = @($sink | Select-Object -Last 80)

    if ($read.timedOut -and -not $summary -and -not $errorMarker) {
        $report['ok'] = $false
        $exitCode = 124
        Add-LiveLog 'TIMEOUT waiting for the sUNC summary marker'
    } elseif ($errorMarker) {
        $report['ok'] = $false
        $exitCode = 1
        Add-LiveLog ('suite bootstrap error: ' + $errorMarker)
    } elseif (-not $summary) {
        $report['ok'] = $false
        $exitCode = 1
        Add-LiveLog 'no summary marker and no error marker were seen'
    } else {
        $report['counts'] = [ordered]@{
            passed = [int]$summary.passed
            failed = [int]$summary.failed
            skipped = [int]$summary.skipped
            total = [int]$summary.total
        }
        $report['ok'] = ([int]$summary.failed -eq 0)
        $exitCode = 1
        if ($report['ok']) { $exitCode = 0 }
        Add-LiveLog ('summary: passed=' + $summary.passed + ' failed=' + $summary.failed + ' skipped=' + $summary.skipped + ' total=' + $summary.total)
    }
} catch {
    $report['ok'] = $false
    $report['error'] = $_.Exception.Message
    $exitCode = 2
    Add-LiveLog ('setup error: ' + $_.Exception.Message)
} finally {
    if ($null -ne $capture) { Close-ConsoleCapture -Capture $capture }
}

Save-LiveLog -Path $LogFile | Out-Null
Save-LiveReport -Report $report -Path $ReportFile | Out-Null
if ($Json) { Write-LiveReportStdout -Report $report }

if (-not $Json) {
    Write-Output ('sunc: mode=' + $Mode + ' ok=' + [string]$report.ok + ' exit=' + $exitCode + ' timedOut=' + [string]$report.timedOut)
    if ($report.counts) {
        Write-Output ('  passed=' + $report.counts.passed + ' failed=' + $report.counts.failed + ' skipped=' + $report.counts.skipped + ' total=' + $report.counts.total)
    }
    if ($report.error) { Write-Output ('  error: ' + $report.error) }
    Write-Output ('report: ' + $ReportFile)
}

exit $exitCode
