<#
    f9-capture.ps1

    Toggles the Roblox developer console with F9, captures the window region to a PNG
    under executor-rebuild\out, then toggles the console closed again.

    The last line written to stdout is:
        F9_SHOT=<full path to png>
#>
[CmdletBinding()]
param(
    [string]$ProcessName = 'RobloxPlayerBeta',
    [string]$OutDir = '',
    [int]$WaitSeconds = 3
)

$ErrorActionPreference = 'Stop'

$scriptRoot = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($scriptRoot)) {
    $scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
}
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path (Split-Path -Parent $scriptRoot) 'out'
}

function Fail([string]$Message) {
    [Console]::Error.WriteLine('ERROR: ' + $Message)
    exit 1
}

Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms

$nativeSource = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

public static class F9Win
{
    public const int SW_RESTORE = 9;
    public const int SW_SHOW = 5;

    const uint INPUT_KEYBOARD = 1;
    const uint KEYEVENTF_KEYUP = 0x0002;
    const uint KEYEVENTF_SCANCODE = 0x0008;
    const ushort SCANCODE_F9 = 0x43;
    const byte VK_F9 = 0x78;

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }

    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);

    [StructLayout(LayoutKind.Sequential)]
    public struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }

    [StructLayout(LayoutKind.Sequential)]
    public struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }

    [StructLayout(LayoutKind.Sequential)]
    public struct HARDWAREINPUT { public uint uMsg; public ushort wParamL; public ushort wParamH; }

    [StructLayout(LayoutKind.Explicit)]
    public struct INPUTUNION
    {
        [FieldOffset(0)] public MOUSEINPUT mi;
        [FieldOffset(0)] public KEYBDINPUT ki;
        [FieldOffset(0)] public HARDWAREINPUT hi;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct INPUT { public uint type; public INPUTUNION u; }

    [DllImport("user32.dll")]
    static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool IsIconic(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT lpRect);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
    [DllImport("user32.dll")]
    public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool BringWindowToTop(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")]
    public static extern IntPtr SetFocus(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool fAttach);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassName(IntPtr hWnd, StringBuilder lpClassName, int nMaxCount);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowText(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
    [DllImport("kernel32.dll")]
    public static extern uint GetCurrentThreadId();
    [DllImport("user32.dll")]
    static extern bool SetProcessDPIAware();
    [DllImport("shcore.dll")]
    static extern int SetProcessDpiAwareness(int value);
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll", SetLastError = true)]
    static extern uint SendInput(uint nInputs, INPUT[] pInputs, int cbSize);
    [DllImport("user32.dll")]
    static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);

    public static void EnableDpiAwareness()
    {
        // -4 is DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2, available on Windows 10 1703 and later.
        try { if (SetProcessDpiAwarenessContext(new IntPtr(-4))) { return; } }
        catch (Exception) { }
        try { if (SetProcessDpiAwareness(2) == 0) { return; } }
        catch (Exception) { }
        try { SetProcessDPIAware(); }
        catch (Exception) { }
    }

    public static string ClassName(IntPtr hWnd)
    {
        StringBuilder sb = new StringBuilder(256);
        GetClassName(hWnd, sb, sb.Capacity);
        return sb.ToString();
    }

    public static string Title(IntPtr hWnd)
    {
        StringBuilder sb = new StringBuilder(512);
        GetWindowText(hWnd, sb, sb.Capacity);
        return sb.ToString();
    }

    public static RECT Rect(IntPtr hWnd)
    {
        RECT r = new RECT();
        GetWindowRect(hWnd, out r);
        return r;
    }

    public static int Area(RECT r)
    {
        int w = r.Right - r.Left;
        int h = r.Bottom - r.Top;
        if (w < 0) { w = 0; }
        if (h < 0) { h = 0; }
        return w * h;
    }

    public static List<IntPtr> TopLevel(uint pid)
    {
        List<IntPtr> found = new List<IntPtr>();
        EnumWindowsProc callback = delegate(IntPtr hWnd, IntPtr lParam)
        {
            uint windowPid;
            GetWindowThreadProcessId(hWnd, out windowPid);
            if (windowPid == pid) { found.Add(hWnd); }
            return true;
        };
        EnumWindows(callback, IntPtr.Zero);
        return found;
    }

    public static bool ForceForeground(IntPtr hWnd)
    {
        if (IsIconic(hWnd)) { ShowWindow(hWnd, SW_RESTORE); }
        else { ShowWindow(hWnd, SW_SHOW); }

        if (GetForegroundWindow() == hWnd) { return true; }

        SetForegroundWindow(hWnd);
        if (GetForegroundWindow() == hWnd) { return true; }

        uint foregroundPid;
        IntPtr foreground = GetForegroundWindow();
        uint foregroundThread = GetWindowThreadProcessId(foreground, out foregroundPid);

        uint targetPid;
        uint targetThread = GetWindowThreadProcessId(hWnd, out targetPid);
        uint currentThread = GetCurrentThreadId();

        bool attachedForeground = false;
        bool attachedTarget = false;
        try
        {
            attachedForeground = AttachThreadInput(currentThread, foregroundThread, true);
            attachedTarget = AttachThreadInput(currentThread, targetThread, true);
            BringWindowToTop(hWnd);
            SetForegroundWindow(hWnd);
            SetFocus(hWnd);
        }
        finally
        {
            if (attachedForeground) { AttachThreadInput(currentThread, foregroundThread, false); }
            if (attachedTarget) { AttachThreadInput(currentThread, targetThread, false); }
        }

        return GetForegroundWindow() == hWnd;
    }

    public static string SendF9()
    {
        INPUT[] down = new INPUT[1];
        INPUT[] up = new INPUT[1];

        down[0].type = INPUT_KEYBOARD;
        down[0].u.ki.wVk = 0;
        down[0].u.ki.wScan = SCANCODE_F9;
        down[0].u.ki.dwFlags = KEYEVENTF_SCANCODE;
        down[0].u.ki.time = 0;
        down[0].u.ki.dwExtraInfo = IntPtr.Zero;

        up[0].type = INPUT_KEYBOARD;
        up[0].u.ki.wVk = 0;
        up[0].u.ki.wScan = SCANCODE_F9;
        up[0].u.ki.dwFlags = KEYEVENTF_SCANCODE | KEYEVENTF_KEYUP;
        up[0].u.ki.time = 0;
        up[0].u.ki.dwExtraInfo = IntPtr.Zero;

        int size = Marshal.SizeOf(typeof(INPUT));
        uint sent = SendInput(1, down, size);
        Thread.Sleep(30);
        sent += SendInput(1, up, size);
        if (sent == 2) { return "SendInput"; }

        keybd_event(VK_F9, (byte)SCANCODE_F9, 0, UIntPtr.Zero);
        Thread.Sleep(30);
        keybd_event(VK_F9, (byte)SCANCODE_F9, KEYEVENTF_KEYUP, UIntPtr.Zero);
        return "keybd_event";
    }
}
'@

if (-not ('F9Win' -as [type])) {
    Add-Type -TypeDefinition $nativeSource -Language CSharp
}

[void][F9Win]::EnableDpiAwareness()

$processes = @(Get-Process -Name $ProcessName -ErrorAction SilentlyContinue)
if ($processes.Count -eq 0) {
    Fail ("process '{0}' is not running" -f $ProcessName)
}

$mainCandidates = @()
foreach ($proc in $processes) {
    foreach ($handle in [F9Win]::TopLevel([uint32]$proc.Id)) {
        if (-not [F9Win]::IsWindowVisible($handle)) { continue }
        $rect = [F9Win]::Rect($handle)
        $area = [F9Win]::Area($rect)
        if ($area -lt 50000) { continue }
        $mainCandidates += [pscustomobject]@{
            Handle = $handle
            ProcessId = $proc.Id
            Rect = $rect
            Area = $area
            Title = [F9Win]::Title($handle)
            Class = [F9Win]::ClassName($handle)
        }
    }
}

if ($mainCandidates.Count -eq 0) {
    Fail ("process '{0}' has no visible window" -f $ProcessName)
}

$titled = @($mainCandidates | Where-Object { -not [string]::IsNullOrWhiteSpace($_.Title) })
if ($titled.Count -gt 0) {
    $main = $titled | Sort-Object -Property Area -Descending | Select-Object -First 1
}
else {
    $main = $mainCandidates | Sort-Object -Property Area -Descending | Select-Object -First 1
}

$mainHandle = [IntPtr]$main.Handle
$mainProcessId = [int]$main.ProcessId
$mainArea = [int]$main.Area

$focused = [F9Win]::ForceForeground($mainHandle)
if (-not $focused) {
    # One retry after a short settle, the foreground lock sometimes releases late.
    Start-Sleep -Milliseconds 250
    $focused = [F9Win]::ForceForeground($mainHandle)
}
if (-not $focused) {
    Fail 'could not bring the Roblox window to the foreground'
}

function Find-ConsoleWindow {
    param(
        [int]$TargetProcessId,
        [IntPtr]$MainHandle,
        [int]$MainArea
    )
    $minArea = [Math]::Max(50000, [int]($MainArea * 0.10))
    $result = @()
    # EnumWindows walks top level windows in z-order, so the first match is the front most.
    foreach ($handle in [F9Win]::TopLevel([uint32]$TargetProcessId)) {
        if ($handle -eq $MainHandle) { continue }
        if (-not [F9Win]::IsWindowVisible($handle)) { continue }
        $class = [F9Win]::ClassName($handle)
        if ($class -match '^(tooltips_class32|IME|MSCTFIME UI|Ghost|TaskListThumbnailWnd|ApplicationFrameInputSinkWindow)$') { continue }
        $rect = [F9Win]::Rect($handle)
        $area = [F9Win]::Area($rect)
        if ($area -lt $minArea) { continue }
        $result += [pscustomobject]@{
            Handle = $handle
            Rect = $rect
            Area = $area
            Class = $class
            Title = [F9Win]::Title($handle)
        }
    }
    if ($result.Count -eq 0) { return $null }
    $named = @($result | Where-Object { $_.Title -match '(?i)console' -or $_.Class -match '(?i)console' })
    if ($named.Count -gt 0) { return $named[0] }
    return $result[0]
}

function Get-ClipRect {
    param([object]$Rect)
    $virtual = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $clipLeft = [Math]::Max([int]$Rect.Left, $virtual.Left)
    $clipTop = [Math]::Max([int]$Rect.Top, $virtual.Top)
    $clipRight = [Math]::Min([int]$Rect.Right, $virtual.Right)
    $clipBottom = [Math]::Min([int]$Rect.Bottom, $virtual.Bottom)
    return [pscustomobject]@{
        Left = $clipLeft
        Top = $clipTop
        Width = $clipRight - $clipLeft
        Height = $clipBottom - $clipTop
    }
}

function Capture-Region {
    param([object]$Clip)
    $bitmap = New-Object System.Drawing.Bitmap([int]$Clip.Width, [int]$Clip.Height, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.CopyFromScreen([int]$Clip.Left, [int]$Clip.Top, 0, 0, (New-Object System.Drawing.Size([int]$Clip.Width, [int]$Clip.Height)))
    }
    finally {
        $graphics.Dispose()
    }
    return $bitmap
}

# The developer console paints a flat dark wash over the whole game window, so an
# open console is a large, dark and low variance region. Anything else is game content.
function Test-ConsoleLooks {
    param([System.Drawing.Bitmap]$Bitmap)
    if ($null -eq $Bitmap) { return $false }
    if ($Bitmap.Width -lt 200 -or $Bitmap.Height -lt 200) { return $false }
    $stepX = [Math]::Max(1, [int]($Bitmap.Width / 36))
    $stepY = [Math]::Max(1, [int]($Bitmap.Height / 36))
    $x0 = [int]($Bitmap.Width * 0.05)
    $x1 = [int]($Bitmap.Width * 0.90)
    $y0 = [int]($Bitmap.Height * 0.20)
    $y1 = [int]($Bitmap.Height * 0.90)

    $count = 0
    $sum = 0.0
    $dark = 0
    for ($y = $y0; $y -lt $y1; $y += $stepY) {
        for ($x = $x0; $x -lt $x1; $x += $stepX) {
            $pixel = $Bitmap.GetPixel($x, $y)
            $luma = 0.299 * $pixel.R + 0.587 * $pixel.G + 0.114 * $pixel.B
            $sum += $luma
            if ($luma -lt 75) { $dark++ }
            $count++
        }
    }
    if ($count -eq 0) { return $false }

    $mean = $sum / $count
    $variance = 0.0
    for ($y = $y0; $y -lt $y1; $y += $stepY) {
        for ($x = $x0; $x -lt $x1; $x += $stepX) {
            $pixel = $Bitmap.GetPixel($x, $y)
            $luma = 0.299 * $pixel.R + 0.587 * $pixel.G + 0.114 * $pixel.B
            $variance += ($luma - $mean) * ($luma - $mean)
        }
    }
    $std = [Math]::Sqrt($variance / $count)
    $darkFraction = $dark / $count

    return (($mean -lt 75) -and ($std -lt 34) -and ($darkFraction -gt 0.70))
}

$pressed = $false
$exitCode = 0
$shot = $null
$preShot = $null
$outPath = $null
$method = ''
$consoleLabel = 'none'
$width = 0
$height = 0

try {
    $mainClip = Get-ClipRect ([F9Win]::Rect($mainHandle))
    if ($mainClip.Width -lt 100 -or $mainClip.Height -lt 100) {
        throw ("main window is not on screen ({0}x{1})" -f $mainClip.Width, $mainClip.Height)
    }

    # Foreground first, so the reference shot shows the game and not this console window.
    if (-not [F9Win]::ForceForeground($mainHandle)) {
        Start-Sleep -Milliseconds 250
        if (-not [F9Win]::ForceForeground($mainHandle)) {
            throw 'could not bring the Roblox window to the foreground'
        }
    }
    Start-Sleep -Milliseconds 250

    $preShot = Capture-Region $mainClip

    if (Test-ConsoleLooks $preShot) {
        # Already open, take it as is instead of toggling it shut.
        $consoleLabel = 'preopened'
        $shot = $preShot
        $preShot = $null
    }
    else {
        for ($attempt = 1; $attempt -le 2; $attempt++) {
            if (-not [F9Win]::ForceForeground($mainHandle)) {
                Start-Sleep -Milliseconds 250
            }

            $method = [F9Win]::SendF9()
            if ([string]::IsNullOrEmpty($method)) {
                throw 'failed to send F9'
            }
            $pressed = $true

            # Give the client time to build and show the console, then poll for a separate window.
            Start-Sleep -Milliseconds 2000
            $pollDeadline = (Get-Date).AddSeconds([Math]::Max(1, $WaitSeconds - 2))

            $consoleWindow = $null
            while ((Get-Date) -lt $pollDeadline) {
                $consoleWindow = Find-ConsoleWindow -TargetProcessId $mainProcessId -MainHandle $mainHandle -MainArea $mainArea
                if ($null -ne $consoleWindow) { break }
                Start-Sleep -Milliseconds 150
            }
            Start-Sleep -Milliseconds 350

            if ($null -ne $consoleWindow) {
                $consoleLabel = [string]$consoleWindow.Class
                $shot = Capture-Region (Get-ClipRect $consoleWindow.Rect)
                break
            }

            $shot = Capture-Region $mainClip
            if (Test-ConsoleLooks $shot) {
                $consoleLabel = 'main'
                break
            }

            # The toggle did not register, most often because the client was still loading.
            if ($attempt -lt 2) {
                $shot.Dispose()
                $shot = $null
                $consoleLabel = 'none'
            }
        }
    }

    if ($null -eq $shot) {
        throw 'no screenshot was captured'
    }

    $width = [int]$shot.Width
    $height = [int]$shot.Height

    if (-not (Test-Path $OutDir)) {
        [void](New-Item -ItemType Directory -Path $OutDir -Force)
    }

    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $outPath = Join-Path $OutDir ('f9-console-{0}.png' -f $stamp)
    $shot.Save($outPath, [System.Drawing.Imaging.ImageFormat]::Png)

    Write-Output ('CONSOLE=' + $consoleLabel)
    Write-Output ('METHOD=' + $method)
    Write-Output ('SIZE={0}x{1}' -f $width, $height)
    Write-Output ('F9_SHOT=' + $outPath)
}
catch {
    [Console]::Error.WriteLine('ERROR: ' + $_.Exception.Message)
    $exitCode = 1
}
finally {
    # Leave the console closed. The check shot tells us whether the toggle landed.
    if ($null -ne $shot -and (Test-ConsoleLooks $shot)) {
        for ($closeTry = 1; $closeTry -le 2; $closeTry++) {
            if (-not [F9Win]::ForceForeground($mainHandle)) {
                Start-Sleep -Milliseconds 250
            }
            [void][F9Win]::SendF9()
            Start-Sleep -Milliseconds 1200
            $checkShot = Capture-Region $mainClip
            $stillOpen = Test-ConsoleLooks $checkShot
            $checkShot.Dispose()
            if (-not $stillOpen) { break }
        }
    }
    if ($null -ne $shot) { $shot.Dispose() }
    if ($null -ne $preShot) { $preShot.Dispose() }
}

exit $exitCode
