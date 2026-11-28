param([int]$Runs = 3)
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$lab = Join-Path $repo 'scripts\lab.ps1'
$wb = Join-Path $repo 'workbench\target\release\executor-workbench.exe'
$logs = Join-Path $env:LOCALAPPDATA 'Roblox\logs'

function Latest-Summary {
  $line = Get-ChildItem $logs -Filter '*.log' | ForEach-Object { Get-Content $_.FullName -Encoding utf8 } | Select-String -Pattern 'success rate.*out of 83' | Select-Object -Last 1
  if (-not $line) { return $null }
  return $line.Line.Trim()
}

$results = @()
for ($run = 1; $run -le $Runs; $run++) {
  $before = Latest-Summary
  Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Seconds 3
  & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $lab -Action probe -Build module\build125 -Flags minimode,thread,engineenv -Pattern 'MINI_BOOT_OK' -Tail 1 | Out-Null
  Start-Sleep -Seconds 4
  & $wb exec (Join-Path $repo 'out\globals-prelude50.lua') | Out-Null
  Start-Sleep -Seconds 2
  & $wb exec (Join-Path $repo 'out\unc-defer.lua') | Out-Null
  $found = $null
  for ($i = 0; $i -lt 40; $i++) {
    Start-Sleep -Seconds 3
    $now = Latest-Summary
    if ($now -and $now -ne $before) { $found = $now; break }
  }
  if ($found -match '(\d+) out of 83') {
    $pass = [int]$matches[1]
    $results += $pass
    "RUN=$run PASS=$pass"
  } else {
    "RUN=$run STALLED"
  }
}
if ($results.Count -gt 0) {
  $sorted = $results | Sort-Object
  $median = $sorted[[int][math]::Floor(($sorted.Count - 1) / 2)]
  $min = $sorted[0]
  $max = $sorted[-1]
  $json = '{"passes": [' + ($sorted -join ', ') + '], "median": ' + $median + ', "min": ' + $min + ', "max": ' + $max + ', "runs": ' + $results.Count + '}'
  $json | Set-Content (Join-Path $repo 'out\unc-stats.json') -Encoding utf8
  "STATS $json"
} else {
  'NO_RESULTS'
  exit 1
}

