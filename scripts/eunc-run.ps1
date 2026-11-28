param([int]$Attempts = 3)
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$lab = Join-Path $repo 'scripts\lab.ps1'
$wb = Join-Path $repo 'workbench\target\release\executor-workbench.exe'
$logs = Join-Path $env:LOCALAPPDATA 'Roblox\logs'

function Latest-RunId {
  $line = Get-ChildItem $logs -Filter '*.log' | ForEach-Object { Get-Content $_.FullName -Encoding utf8 } | Select-String -Pattern 'EUNC\|SUM\|' | Select-Object -Last 1
  if (-not $line) { return $null }
  if ($line.Line -match 'EUNC\|SUM\|([^|]+)\|') { return $matches[1] }
  return $null
}

$before = Latest-RunId
for ($attempt = 1; $attempt -le $Attempts; $attempt++) {
  Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Seconds 3
  & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $lab -Action probe -Build module\build125 -Flags minimode,thread,engineenv -Pattern 'MINI_BOOT_OK' -Tail 1 | Out-Null
  Start-Sleep -Seconds 4
  & $wb exec (Join-Path $repo 'out\globals-prelude12.lua') | Out-Null
  Start-Sleep -Seconds 2
  & $wb exec (Join-Path $repo 'out\eunc-prelude-g.lua') | Out-Null
  Start-Sleep -Seconds 2
  & $wb exec (Join-Path $repo 'out\eunc-bundle-defer.lua') | Out-Null
  for ($wait = 0; $wait -lt 20; $wait += 2) {
    Start-Sleep -Seconds 2
    $now = Latest-RunId
    if ($now -and $now -ne $before) {
      $sum = Get-ChildItem $logs -Filter '*.log' | ForEach-Object { Get-Content $_.FullName -Encoding utf8 } | Select-String -Pattern ('EUNC\|SUM\|' + $now) | Select-Object -Last 1
      "ATTEMPT=$attempt RESULT=" + $sum.Line.Trim()
      exit 0
    }
  }
  "ATTEMPT=$attempt STALLED"
}
'FAILED'
exit 1
