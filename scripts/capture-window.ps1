param([string]$Out = "capture.png", [string]$ProcessName = "RobloxPlayerBeta", [int]$ProcessId = 0)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class WinCap2 {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lParam);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hWnd);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint pid);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
  public static IntPtr Largest(uint targetPid, out RECT best) {
    IntPtr result = IntPtr.Zero; RECT bestRect = new RECT(); long bestArea = 0;
    EnumWindows((h, l) => {
      uint pid; GetWindowThreadProcessId(h, out pid);
      if (pid != targetPid || !IsWindowVisible(h)) return true;
      RECT r; if (!GetWindowRect(h, out r)) return true;
      long area = (long)(r.Right - r.Left) * (r.Bottom - r.Top);
      if (area > bestArea) { bestArea = area; result = h; bestRect = r; }
      return true;
    }, IntPtr.Zero);
    best = bestRect; return result;
  }
}
"@
if ($ProcessId -gt 0) { $proc = Get-Process -Id $ProcessId -ErrorAction Stop } else { $proc = Get-Process -Name $ProcessName -ErrorAction Stop | Select-Object -First 1 }
$rect = New-Object WinCap2+RECT
$hwnd = [WinCap2]::Largest([uint32]$proc.Id, [ref]$rect)
if ($hwnd -eq [IntPtr]::Zero) { throw "no visible window" }
$width = $rect.Right - $rect.Left
$height = $rect.Bottom - $rect.Top
if ($width -le 0 -or $height -le 0) { throw "bad rect" }
$bmp = New-Object System.Drawing.Bitmap($width, $height)
$gfx = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $gfx.GetHdc()
$ok = [WinCap2]::PrintWindow($hwnd, $hdc, 2)
$gfx.ReleaseHdc($hdc); $gfx.Dispose()
if (-not $ok) { throw "PrintWindow failed" }
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
Write-Output ("saved {0} {1}x{2} hwnd={3}" -f $Out, $width, $height, $hwnd)
