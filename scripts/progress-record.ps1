param([string]$History = "docs/eunc/history.jsonl", [string]$Out = "docs/PROGRESS.md")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root
$entries = Get-Content $History -Encoding utf8 | Where-Object { $_.Trim() } | ForEach-Object { $_ | ConvertFrom-Json }
$rows = $entries | ForEach-Object { "| " + $_.ts.Substring(0,10) + " | " + $_.runid + " | " + $_.pass + " | " + $_.not_passed + " | " + $_.unknown + " | " + ([math]::Round($_.score,2)) + "% | " + $_.note + " |" }
$start = (Get-Content $Out -Encoding utf8 | Select-String -Pattern '^\| Date \| Run id' | Select-Object -First 1).LineNumber
if (-not $start) { throw "table header not found in $Out" }
$lines = Get-Content $Out -Encoding utf8
$before = $lines[0..($start)] # header + separator
$afterIndex = $lines.Length - 1
$tailStart = ($lines | Select-String -Pattern '^Unknown means the API' | Select-Object -First 1).LineNumber - 2
$after = $lines[$tailStart..$afterIndex]
$result = @()
$result += $before
$result += $rows
$result += ""
$result += $after
Set-Content -Path $Out -Value $result -Encoding utf8
"progress table updated from $($entries.Count) runs"
