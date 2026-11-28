param(
    [long]$PlaceId = <place-id>,
    [Parameter(Mandatory=$true)][ValidateSet('probe','launch','inject','exec','tail','flags','kill')][string]$Action,
    [string]$Build = "module\build115",
    [string]$Flags = "",
    [string]$Lua = "",
    [int]$Wait = 28,
    [int]$After = 8,
    [string]$Pattern = "minimal:|wrapper status|realtree|marker",
    [int]$Tail = 14
)
$ErrorActionPreference = "Stop"
$Repo = "<home>\\Documents\\<harness>\\<workspace>\\executor-rebuild"
$ModuleDir = Join-Path $Repo $Build
$Workbench = Join-Path $Repo "workbench\target\release\executor-workbench.exe"
$InjectorType = @"
using System;
using System.Runtime.InteropServices;
public static class LunarLabInject {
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

function Write-Note([string]$Text) { Write-Host $Text }

function Invoke-Kill {
    Get-Process RobloxPlayerBeta -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Seconds 3
}

function Set-Flags([string]$Spec) {
    if (-not (Test-Path $ModuleDir)) { throw "build dir missing: $ModuleDir" }
    foreach ($Name in @("isovm.txt","minimode.txt","rawdir.txt","noencode.txt","ourvm.txt","callop.txt","callopdirect.txt","noexec.txt","capsproto.txt","nouserdata.txt","boot.txt","mainonly.txt","enginevm.txt","defer.txt","nostamp.txt","enginev2.txt","thread.txt","scriptthread.txt","resume.txt","gamethead.txt","alpen.txt")) {
        Remove-Item (Join-Path $ModuleDir $Name) -Force -ErrorAction SilentlyContinue
    }
    if ($Spec) {
        foreach ($F in ($Spec -split ",")) {
            $Name = $F.Trim()
            if (-not $Name) { continue }
            if (-not $Name.EndsWith(".txt")) { $Name = $Name + ".txt" }
            Set-Content -Path (Join-Path $ModuleDir $Name) -Value "on" -Encoding ascii
        }
    }
    Write-Note ("flags: " + ((Get-ChildItem $ModuleDir -Filter *.txt -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }) -join ", "))
}

function Invoke-Launch([int]$Seconds) {
    Start-Process ("roblox://experiences/start?placeId=" + $PlaceId)
    Start-Sleep -Seconds $Seconds
    $P = Get-CimInstance Win32_Process -Filter "Name='RobloxPlayerBeta.exe'" | Select-Object -First 1
    if (-not $P) { throw "no Roblox client after launch" }
    Write-Note ("pid=" + $P.ProcessId)
    return [uint32]$P.ProcessId
}

function Invoke-Inject([uint32]$ProcessId) {
    Add-Type -TypeDefinition $InjectorType -ErrorAction SilentlyContinue
    $Dll = Join-Path $ModuleDir "Lunar-Module.dll"
    $Result = [LunarLabInject]::Go($ProcessId, $Dll)
    Write-Note ("inject=" + $Result)
    return $Result
}

function Show-Log([string]$Filter, [int]$Count) {
    $Log = Join-Path $ModuleDir "Logs.log"
    if (-not (Test-Path $Log)) { Write-Note "no Logs.log at $Log"; return }
    $Lines = Get-Content $Log -Encoding utf8
    if ($Filter) {
        $Lines = $Lines | Select-String -Pattern $Filter | ForEach-Object { $_.Line }
    }
    $Lines | Select-Object -Last $Count
}

function Show-Marker {
    $Hit = Get-ChildItem (Join-Path $env:LOCALAPPDATA "Roblox\logs") -Filter "*.log" | Select-String -Pattern "MINI_BOOT_OK|ENGINE_PRINT|DIR_A|DIR_B" | Select-Object -Last 1
    if ($Hit) { Write-Note ("marker: " + $Hit.Line.Trim()) } else { Write-Note "marker: none" }
}

switch ($Action) {
    "kill" { Invoke-Kill; Write-Note "killed" }
    "flags" { Set-Flags $Flags }
    "launch" { $ProcId = Invoke-Launch $Wait; $null = Invoke-Inject $ProcId; Start-Sleep -Seconds $After }
    "inject" {
        $P = Get-CimInstance Win32_Process -Filter "Name='RobloxPlayerBeta.exe'" | Select-Object -First 1
        if (-not $P) { throw "no client" }
        $null = Invoke-Inject ([uint32]$P.ProcessId)
    }
    "tail" { Show-Log $Pattern $Tail }
    "exec" {
        if (-not (Test-Path $Lua)) { throw "lua file missing: $Lua" }
        & $Workbench exec $Lua
        Start-Sleep -Seconds $After
        Show-Log $Pattern $Tail
    }
    "probe" {
        Invoke-Kill
        Set-Flags $Flags
        $ProcId = Invoke-Launch $Wait
        Remove-Item (Join-Path $ModuleDir "Logs.log") -Force -ErrorAction SilentlyContinue
        $Result = Invoke-Inject $ProcId
        Start-Sleep -Seconds $After
        Write-Note "--- log ---"
        Show-Log $Pattern $Tail
        Write-Note "--- marker ---"
        Show-Marker
        Write-Note "--- alive ---"
        if (Get-Process -Id $ProcId -ErrorAction SilentlyContinue) { Write-Note ("alive pid=" + $ProcId) } else { Write-Note "dead" }
    }
}
