param([int]$Attempts = 3, [long]$Place = 79035306837882)
$ErrorActionPreference = 'Continue'
$repo = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$lab = Join-Path $repo 'scripts\lab.ps1'
$wb = Join-Path $repo 'workbench\target\release\executor-workbench.exe'
$logs = Join-Path $env:LOCALAPPDATA 'Roblox\logs'

function Read-Log([string]$pattern) {
  Get-ChildItem $logs -Filter '*.log' | ForEach-Object { Get-Content $_.FullName -Encoding utf8 } | Select-String -Pattern $pattern
}

for ($attempt = 1; $attempt -le $Attempts; $attempt++) {
  "ATTEMPT=$attempt"
  Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Seconds 3
  & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $lab -Action probe -Build module\build125 -Flags minimode,thread,engineenv -PlaceId $Place -Pattern 'MINI_BOOT_OK' -Tail 1 | Out-Null
  Start-Sleep -Seconds 40
  & $wb exec (Join-Path $repo 'out\placeprobe.lua') | Out-Null
  Start-Sleep -Seconds 5
  $placeLine = Read-Log 'PLACE '
  if (-not ($placeLine.Line -match '79035306837882')) { "no place join"; continue }
  "joined"
  & $wb exec (Join-Path $repo 'out\globals-prelude34.lua') | Out-Null
  Start-Sleep -Seconds 2
  & $wb exec (Join-Path $repo 'out\myriad-defer.lua') | Out-Null
  for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Seconds 4
    $labels = Read-Log 'MYRIAD_LABELS'
    if ($labels) { $labels | Select-Object -Last 3 | ForEach-Object { $_.Line.Trim() } }
    $done = Read-Log 'MYDO'
    if ($done) { "RESULT=" + (($done | Select-Object -Last 1).Line.Trim()); exit 0 }
  }
  "no result this attempt"
}
'FAILED'
exit 1
