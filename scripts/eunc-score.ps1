<#
.SYNOPSIS
Scores an eUNC run from an engine log.

.DESCRIPTION
Reads the client log (module\buildNNN\Logs.log), takes every line that contains
the EUNC| protocol marker, and scores the newest run for which test rows exist.
The scorer validates the run instead of trusting it:

  - EUNC|HDR must exist, with total=195 by default.
  - the number of unique category/name rows must equal that total,
  - EUNC|DONE must exist for the scored run id,
  - duplicate category/name rows with conflicting statuses invalidate the run,
  - a EUNC|SUM line must agree with the recomputed counts.

Any of those failing throws and produces no score. Output is ASCII only.

.PARAMETER LogPath
Full path to Logs.log. Defaults to the newest module\build*\Logs.log.

.PARAMETER Build
Build name or directory, for example build111. Used when LogPath is omitted.

.PARAMETER ExpectedTotal
Manifest size the header and the row count must match. Default 195.

.PARAMETER Json
Emit a single JSON object instead of the text report.

.PARAMETER OutFile
With -Json, write the JSON to this file as UTF-8 without a BOM.

.EXAMPLE
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\eunc-score.ps1 -Build build111

.EXAMPLE
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\eunc-score.ps1 -LogPath out\run.log -Json
#>

[CmdletBinding()]
param(
    [string]$LogPath,
    [string]$Build,
    [int]$ExpectedTotal = 195,
    [switch]$Json,
    [string]$OutFile
)

$ErrorActionPreference = "Stop"

$Repo = Split-Path -Parent $PSScriptRoot
if (-not $Repo) {
    $Repo = (Get-Location).Path
}

function Resolve-LogPath {
    param([string]$Path, [string]$BuildName, [string]$Root)

    if ($Path) {
        return (Resolve-Path -LiteralPath $Path -ErrorAction Stop).Path
    }

    if ($BuildName) {
        if (Test-Path -LiteralPath $BuildName -PathType Leaf) {
            return (Resolve-Path -LiteralPath $BuildName).Path
        }

        if (Test-Path -LiteralPath $BuildName -PathType Container) {
            $candidate = Join-Path $BuildName "Logs.log"
            if (Test-Path -LiteralPath $candidate) {
                return (Resolve-Path -LiteralPath $candidate).Path
            }

            throw "no Logs.log in $BuildName"
        }

        $candidate = Join-Path (Join-Path $Root "module") (Join-Path $BuildName "Logs.log")
        if (Test-Path -LiteralPath $candidate) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }

        throw "build directory not found: $BuildName"
    }

    $moduleRoot = Join-Path $Root "module"
    if (-not (Test-Path -LiteralPath $moduleRoot)) {
        throw "no LogPath given and $moduleRoot does not exist"
    }

    $builds = Get-ChildItem -LiteralPath $moduleRoot -Directory -Filter "build*" -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending

    foreach ($build in $builds) {
        $candidate = Join-Path $build.FullName "Logs.log"
        if (Test-Path -LiteralPath $candidate) {
            return $candidate
        }
    }

    throw "no LogPath given and no module\build*\Logs.log found"
}

function Parse-KeyValues {
    param([string[]]$Fields, [int]$Start)

    $values = @{}

    for ($i = $Start; $i -lt $Fields.Count; $i++) {
        if ($Fields[$i] -match "^([a-z_]+)=(-?[0-9]+(?:\.[0-9]+)?)$") {
            $values[$Matches[1]] = $Matches[2]
        }
    }

    return $values
}

$resolvedLog = Resolve-LogPath -Path $LogPath -BuildName $Build -Root $Repo
$lines = Get-Content -LiteralPath $resolvedLog -Encoding utf8 -ErrorAction Stop

$records = New-Object System.Collections.Generic.List[string]

foreach ($line in $lines) {
    $index = $line.IndexOf("EUNC|")
    if ($index -ge 0) {
        $record = $line.Substring($index).TrimEnd()
        if ($record.Length -gt 0) {
            $records.Add($record)
        }
    }
}

if ($records.Count -eq 0) {
    throw "no EUNC| record in $resolvedLog; the prelude and the bundle never ran"
}

$headers = New-Object System.Collections.Generic.List[object]
$rows = New-Object System.Collections.Generic.List[object]
$sums = New-Object System.Collections.Generic.List[object]
$doneRunIds = New-Object System.Collections.Generic.List[string]

$capCount = 0
$shimCount = 0
$nopeCount = 0
$preludeDone = $false

foreach ($record in $records) {
    $fields = $record -split "\|"

    if ($fields.Count -lt 2 -or $fields[0] -ne "EUNC") {
        throw "malformed EUNC record: $record"
    }

    switch ($fields[1]) {
        "HDR" {
            if ($fields.Count -lt 4) {
                throw "malformed HDR record: $record"
            }

            $hdrTotal = -1
            $hdrValues = Parse-KeyValues -Fields $fields -Start 3
            if ($hdrValues.ContainsKey("total")) {
                $hdrTotal = [int]$hdrValues["total"]
            }

            $headers.Add([pscustomobject]@{
                RunId = $fields[2]
                Total = $hdrTotal
                Record = $record
            })
        }

        "T" {
            if ($fields.Count -lt 7) {
                throw "malformed T record: $record"
            }

            $status = $fields[5]
            if (@("pass", "not_passed", "unknown", "skipped") -notcontains $status) {
                throw "invalid test status '$status' in: $record"
            }

            $seconds = 0.0
            $okSeconds = [double]::TryParse(
                $fields[6],
                [System.Globalization.NumberStyles]::Float,
                [System.Globalization.CultureInfo]::InvariantCulture,
                [ref]$seconds
            )

            if (-not $okSeconds) {
                throw "invalid seconds field '$($fields[6])' in: $record"
            }

            $detail = ""
            if ($fields.Count -gt 7) {
                $detail = ($fields[7..($fields.Count - 1)] -join "|")
            }

            $rows.Add([pscustomobject]@{
                RunId = $fields[2]
                Category = $fields[3]
                Name = $fields[4]
                Status = $status
                Seconds = $seconds
                Detail = $detail
            })
        }

        "SUM" {
            if ($fields.Count -lt 3) {
                throw "malformed SUM record: $record"
            }

            $sums.Add([pscustomobject]@{
                RunId = $fields[2]
                Values = Parse-KeyValues -Fields $fields -Start 3
                Record = $record
            })
        }

        "DONE" {
            if ($fields.Count -lt 3) {
                throw "malformed DONE record: $record"
            }

            $doneRunIds.Add($fields[2])
        }

        "CAP" { $capCount += 1 }
        "SHIM" { $shimCount += 1 }
        "NOPE" { $nopeCount += 1 }

        "PRELUDE" {
            if ($fields.Count -ge 3 -and $fields[2] -eq "DONE") {
                $preludeDone = $true
            }
        }

        default {
            throw "unknown EUNC record type '$($fields[1])' in: $record"
        }
    }
}

if ($headers.Count -eq 0) {
    throw "no EUNC|HDR record in $resolvedLog; run invalid"
}

$headerRunIds = New-Object System.Collections.Generic.List[string]
foreach ($header in $headers) {
    if (-not $headerRunIds.Contains($header.RunId)) {
        $headerRunIds.Add($header.RunId)
    }
}

$candidates = New-Object System.Collections.Generic.List[string]
foreach ($runId in $headerRunIds) {
    $count = @($rows | Where-Object { $_.RunId -eq $runId }).Count
    if ($count -gt 0) {
        $candidates.Add($runId)
    }
}

if ($candidates.Count -eq 0) {
    throw "no test rows match any EUNC|HDR run id; run invalid"
}

$runId = $candidates[$candidates.Count - 1]
if ($candidates.Count -gt 1 -and -not $Json) {
    Write-Output ("note: " + $candidates.Count + " runs have test rows, scoring the newest (" + $runId + ")")
}

$header = @($headers | Where-Object { $_.RunId -eq $runId })[0]
if ($header.Total -lt 0) {
    throw "HDR for run $runId has no total field"
}

if ($header.Total -ne $ExpectedTotal) {
    throw "unexpected manifest size: header says $($header.Total), expected $ExpectedTotal"
}

$selected = @($rows | Where-Object { $_.RunId -eq $runId })

$byKey = @{}
foreach ($row in $selected) {
    $key = $row.Category + "/" + $row.Name

    if ($byKey.ContainsKey($key)) {
        $previous = $byKey[$key]
        if ($previous.Status -ne $row.Status) {
            throw "conflicting duplicate rows for $key ($($previous.Status) then $($row.Status))"
        }
    }

    $byKey[$key] = $row
}

$unique = @($byKey.Values)

if ($unique.Count -ne $header.Total) {
    throw "incomplete run: $($unique.Count) unique test rows, header says $($header.Total)"
}

if ($unique.Count -ne $ExpectedTotal) {
    throw "unexpected row count: $($unique.Count), expected $ExpectedTotal"
}

if (-not $doneRunIds.Contains($runId)) {
    throw "run $runId did not finish: no EUNC|DONE record"
}

$pass = @($unique | Where-Object { $_.Status -eq "pass" }).Count
$fail = @($unique | Where-Object { $_.Status -eq "not_passed" }).Count
$unknown = @($unique | Where-Object { $_.Status -eq "unknown" }).Count
$skipped = @($unique | Where-Object { $_.Status -eq "skipped" }).Count
$score = [math]::Round((100.0 * $pass) / $unique.Count, 2)

$runSums = @($sums | Where-Object { $_.RunId -eq $runId })
foreach ($sum in $runSums) {
    $expected = @{
        total = $unique.Count
        pass = $pass
        not_passed = $fail
        unknown = $unknown
        skipped = $skipped
    }

    foreach ($key in $expected.Keys) {
        if ($sum.Values.ContainsKey($key)) {
            $reported = [int]$sum.Values[$key]
            if ($reported -ne $expected[$key]) {
                throw "SUM disagrees with rows: $key=$reported, recomputed $($expected[$key])"
            }
        }
    }

    if ($sum.Values.ContainsKey("score")) {
        $reportedScore = [double]::Parse(
            $sum.Values["score"],
            [System.Globalization.CultureInfo]::InvariantCulture
        )

        if ([math]::Abs($reportedScore - $score) -gt 0.01) {
            throw "SUM score $reportedScore disagrees with recomputed $score"
        }
    }
}

$categories = @()

foreach ($group in ($unique | Group-Object Category | Sort-Object Name)) {
    $categoryPass = @($group.Group | Where-Object { $_.Status -eq "pass" }).Count
    $categories += [pscustomobject]@{
        Category = $group.Name
        Total = $group.Count
        Pass = $categoryPass
        NotPassed = @($group.Group | Where-Object { $_.Status -eq "not_passed" }).Count
        Unknown = @($group.Group | Where-Object { $_.Status -eq "unknown" }).Count
        Skipped = @($group.Group | Where-Object { $_.Status -eq "skipped" }).Count
        Percent = [math]::Round((100.0 * $categoryPass) / $group.Count, 1)
    }
}

$info = [pscustomobject]@{
    RunId = $runId
    LogPath = $resolvedLog
    Total = $unique.Count
    Pass = $pass
    NotPassed = $fail
    Unknown = $unknown
    Skipped = $skipped
    Score = $score
    PreludeDone = $preludeDone
    HeaderCount = $headers.Count
    RecordCount = $records.Count
    CapCount = $capCount
    ShimCount = $shimCount
    NopeCount = $nopeCount
    SumCount = $sums.Count
    Categories = $categories
    Passed = @($unique | Where-Object { $_.Status -eq "pass" } |
        Sort-Object Category, Name |
        ForEach-Object { $_.Category + "/" + $_.Name })
}

if ($Json) {
    $text = $info | ConvertTo-Json -Depth 6

    if ($OutFile) {
        $encoding = New-Object System.Text.UTF8Encoding($false)
        [System.IO.File]::WriteAllText($OutFile, $text, $encoding)
    }

    Write-Output $text
    return
}

Write-Output ("log=" + $resolvedLog)
Write-Output ("run=" + $runId + " total=" + $unique.Count + " pass=" + $pass +
    " not_passed=" + $fail + " unknown=" + $unknown + " skipped=" + $skipped +
    " score=" + $score)
Write-Output ("records=" + $records.Count + " hdr=" + $headers.Count +
    " sum=" + $sums.Count + " cap=" + $capCount + " shim=" + $shimCount +
    " nope=" + $nopeCount + " prelude_done=" + $preludeDone)
Write-Output ""

$format = "{0,-16} {1,5} {2,5} {3,5} {4,7} {5,6} {6,7}"
Write-Output ($format -f "category", "total", "pass", "fail", "unknown", "skip", "pct")

foreach ($category in $categories) {
    Write-Output ($format -f $category.Category, $category.Total, $category.Pass,
        $category.NotPassed, $category.Unknown, $category.Skipped, $category.Percent)
}

Write-Output ""

if ($pass -gt 0) {
    Write-Output ("passed: " + ($info.Passed -join ", "))
}

Write-Output "note: honest prelude baseline is 15 of 195 (7.69%); a score above 104 without a new C++ bridge means a fake slipped in"
