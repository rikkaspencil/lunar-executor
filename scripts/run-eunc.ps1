param(
    [string]$ModuleDir = "<home>\\Documents\\<harness>\\<workspace>\\executor-rebuild\module\build111",
    [int]$TimeoutSeconds = 180,
    [switch]$NoLaunch,
    [switch]$KeepOpen
)
$ErrorActionPreference = "Stop"
$Repo = "<home>\\Documents\\<harness>\\<workspace>\\executor-rebuild"

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class LunarInject {
  [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr OpenProcess(uint a, bool i, uint p);
  [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr VirtualAllocEx(IntPtr h, IntPtr a, UIntPtr s, uint t, uint p);
  [DllImport("kernel32.dll", SetLastError=true)] static extern bool WriteProcessMemory(IntPtr h, IntPtr a, byte[] b, UIntPtr s, out UIntPtr w);
  [DllImport("kernel32.dll")] static extern IntPtr GetModuleHandle(string n);
  [DllImport("kernel32.dll")] static extern IntPtr GetProcAddress(IntPtr m, string n);
  [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr CreateRemoteThread(IntPtr h, IntPtr a, UIntPtr s, IntPtr f, IntPtr p, uint f2, IntPtr id);
  [DllImport("kernel32.dll")] static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
  public static string Go(uint pid, string dll) {
    IntPtr h = OpenProcess(0x1F0FFF, false, pid);
    if (h == IntPtr.Zero) return "open " + Marshal.GetLastWin32Error();
    byte[] b = System.Text.Encoding.Unicode.GetBytes(dll + "\0");
    IntPtr m = VirtualAllocEx(h, IntPtr.Zero, (UIntPtr)b.Length, 0x3000, 4);
    if (m == IntPtr.Zero) return "alloc";
    UIntPtr w;
    if (!WriteProcessMemory(h, m, b, (UIntPtr)b.Length, out w)) return "write";
    IntPtr t = CreateRemoteThread(h, IntPtr.Zero, UIntPtr.Zero, GetProcAddress(GetModuleHandle("kernel32.dll"), "LoadLibraryW"), m, 0, IntPtr.Zero);
    if (t == IntPtr.Zero) return "thread";
    WaitForSingleObject(t, 25000);
    CloseHandle(t); CloseHandle(h);
    return "ok";
  }
}
"@

if (-not $NoLaunch) {
    Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 3
}

Set-Content -Path (Join-Path $ModuleDir "isovm.txt") -Value "on" -Encoding ascii
Copy-Item (Join-Path $Repo "iso\IsoVM.dll") -Destination $ModuleDir -Force
Copy-Item (Join-Path $Repo "iso\prelude.lua") -Destination $ModuleDir -Force
$preludeDst = Join-Path $ModuleDir "prelude.d"
if (Test-Path $preludeDst) { Remove-Item -Recurse -Force $preludeDst }
New-Item -ItemType Directory -Force -Path $preludeDst | Out-Null
$preludeSrc = Join-Path $Repo "iso\prelude.d"
if (Test-Path $preludeSrc) {
    Get-ChildItem $preludeSrc -Filter *.lua | ForEach-Object { Copy-Item $_.FullName -Destination $preludeDst -Force }
}

if (-not $NoLaunch) {
    Start-Process "roblox://experiences/start?placeId=<place-id>"
    Start-Sleep -Seconds 26
}
$p = Get-CimInstance Win32_Process -Filter "Name='RobloxPlayerBeta.exe'" | Select-Object -First 1
if (-not $p) { Write-Error "no Roblox client"; exit 1 }
$pid32 = [uint32]$p.ProcessId
"pid=$pid32"

$log = Join-Path $ModuleDir "Logs.log"
Remove-Item $log -Force -ErrorAction SilentlyContinue
$inject = [LunarInject]::Go($pid32, (Join-Path $ModuleDir "Lunar-Module.dll"))
"inject=$inject"
if ($inject -ne "ok") { Write-Error "injection failed: $inject"; exit 1 }
Start-Sleep -Seconds 4

$wb = Join-Path $Repo "workbench\target\release\executor-workbench.exe"
$bench = Join-Path $Repo "out\eUNC-main.lua"
& $wb exec $bench | Out-Host

$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
$done = $false
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Seconds 3
    if (Test-Path $log) {
        $tail = Get-Content $log -Tail 40 -Encoding utf8 -ErrorAction SilentlyContinue
        if ($tail -match "Total startup") { $done = $true; break }
    }
}
"benchmark_done=$done"
if (Test-Path $log) {
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Repo "scripts\eunc-report.ps1") -LogPath $log
}
if (-not $KeepOpen) {
    Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Stop-Process -Force
}
