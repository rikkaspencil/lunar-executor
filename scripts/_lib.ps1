# Shared helpers for the executor-rebuild pipeline scripts.
# Compatible with Windows PowerShell 5.1 and PowerShell 7.
# No network access, no GUI apps, no external modules.
#
# Style note for this repository: build command lines as List[string] entries or as
# variables, never as a binary expression inside a multi-line @() array literal.
# Windows PowerShell 5.1 on this host splits such an element into several array
# elements, which silently corrupts generated .cmd files.

$script:PipelineLogPath = $null
$script:PipelineLogBuffer = New-Object System.Collections.Generic.List[string]
$script:LastCommandLines = New-Object System.Collections.Generic.List[string]

function Get-RepoRoot {
    param([string]$ScriptRoot)
    if (-not $ScriptRoot) { $ScriptRoot = $PSScriptRoot }
    return (Resolve-Path -LiteralPath (Join-Path $ScriptRoot '..')).Path
}

function Ensure-Directory {
    param([Parameter(Mandatory=$true)][string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) {
        New-Item -ItemType Directory -Force -Path $Path | Out-Null
    }
    return (Resolve-Path -LiteralPath $Path).Path
}

function Get-Timestamp {
    return (Get-Date).ToString('yyyyMMdd-HHmmss')
}

function Get-IsoTimestamp {
    return (Get-Date).ToString('o')
}

function Write-Utf8NoBom {
    param(
        [Parameter(Mandatory=$true)][string]$Path,
        [Parameter(Mandatory=$true)][string]$Text
    )
    $enc = New-Object System.Text.UTF8Encoding($false)
    $dir = Split-Path -Parent $Path
    if ($dir -and -not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }
    [System.IO.File]::WriteAllText($Path, $Text, $enc)
}

function Start-PipelineLog {
    param([Parameter(Mandatory=$true)][string]$Path)
    $full = [System.IO.Path]::GetFullPath($Path)
    Ensure-Directory (Split-Path -Parent $full) | Out-Null
    $script:PipelineLogPath = $full
    $script:PipelineLogBuffer = New-Object System.Collections.Generic.List[string]
    Add-LogLine ('# log: ' + $full)
    Add-LogLine ('# started: ' + (Get-IsoTimestamp))
    Add-LogLine ('# host: ' + [System.Environment]::MachineName + ' | ' + [System.Environment]::OSVersion.VersionString + ' | PowerShell ' + $PSVersionTable.PSVersion.ToString())
    Add-LogLine ''
}

function Add-LogLine {
    param([string]$Text)
    Write-Host ([string]$Text)
    if ($null -ne $script:PipelineLogBuffer) {
        [void]$script:PipelineLogBuffer.Add([string]$Text)
    }
}

function Save-PipelineLog {
    if (-not $script:PipelineLogPath) { return }
    $text = ($script:PipelineLogBuffer -join [System.Environment]::NewLine) + [System.Environment]::NewLine
    Write-Utf8NoBom -Path $script:PipelineLogPath -Text $text
}

function Write-Step {
    param([Parameter(Mandatory=$true)][string]$Text)
    Add-LogLine ''
    Add-LogLine ('== ' + $Text)
}

function Get-ShellPath {
    if ($env:ComSpec) { return $env:ComSpec }
    return (Join-Path $env:SystemRoot 'System32\cmd.exe')
}

# Runs a generated .cmd file with stdout captured and streamed into the active log.
# The batch file is responsible for merging stderr into stdout (append 2>&1 to commands).
# Returns the process exit code.
function Invoke-BatchLogged {
    param(
        [Parameter(Mandatory=$true)][string[]]$Lines,
        [string]$Label = 'batch',
        [string]$WorkDir,
        [int]$TimeoutMs = 0
    )
    $script:LastCommandLines = New-Object System.Collections.Generic.List[string]
    $repo = Get-RepoRoot
    $tmpDir = Ensure-Directory (Join-Path $repo 'out\.tmp')
    $bat = Join-Path $tmpDir ('run-' + [Guid]::NewGuid().ToString('N') + '.cmd')
    $content = '@echo off' + [Environment]::NewLine + ($Lines -join [Environment]::NewLine) + [Environment]::NewLine
    Write-Utf8NoBom -Path $bat -Text $content

    Add-LogLine ''
    Add-LogLine ('>>> [' + $Label + '] ' + $bat)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = Get-ShellPath
    $psi.Arguments = '/c "' + $bat + '"'
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $false
    $psi.WorkingDirectory = $repo
    if ($WorkDir) { $psi.WorkingDirectory = $WorkDir }

    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    [void]$proc.Start()
    $deadline = [datetime]::MaxValue
    if ($TimeoutMs -gt 0) { $deadline = (Get-Date).AddMilliseconds($TimeoutMs) }
    $timedOut = $false
    $readTask = $proc.StandardOutput.ReadLineAsync()
    while ($true) {
        if ($readTask.Wait(250)) {
            $line = $readTask.Result
            if ($null -eq $line) { break }
            [void]$script:LastCommandLines.Add([string]$line)
            Add-LogLine ([string]$line)
            $readTask = $proc.StandardOutput.ReadLineAsync()
        } elseif ((Get-Date) -gt $deadline) {
            $timedOut = $true
            try { $proc.Kill() } catch { }
            break
        }
    }
    if ($timedOut) {
        Add-LogLine ('    TIMEOUT: killed after ' + $TimeoutMs + ' ms')
        $proc.WaitForExit(5000) | Out-Null
        $code = 124
    } else {
        $proc.WaitForExit()
        $code = $proc.ExitCode
    }
    $proc.Dispose()

    if ($code -eq 0) {
        Remove-Item -LiteralPath $bat -Force -ErrorAction SilentlyContinue
    } else {
        Add-LogLine ('    (batch kept for inspection: ' + $bat + ')')
    }
    Add-LogLine ('<<< [' + $Label + '] exit ' + $code)
    return $code
}

# Runs an external program with stdout and stderr merged into the active log.
# Returns the exit code. Throws if the program cannot be started.
function Invoke-NativeLogged {
    param(
        [Parameter(Mandatory=$true)][string]$Exe,
        [string[]]$Arguments = @(),
        [string]$WorkDir
    )
    $script:LastCommandLines = New-Object System.Collections.Generic.List[string]
    $display = $Exe
    if ($Arguments) { $display = $Exe + ' ' + ($Arguments -join ' ') }
    Add-LogLine ''
    Add-LogLine ('>>> ' + $display)
    $prev = $null
    if ($WorkDir) { $prev = (Get-Location).Path; Set-Location -LiteralPath $WorkDir }
    $code = 0
    try {
        $lines = & $Exe @Arguments 2>&1
        $code = $LASTEXITCODE
        foreach ($line in $lines) {
            $s = [string]$line
            [void]$script:LastCommandLines.Add($s)
            Add-LogLine $s
        }
        if ($null -eq $code) { $code = 0 }
    } finally {
        if ($prev) { Set-Location -LiteralPath $prev }
    }
    Add-LogLine ('<<< exit ' + $code)
    return $code
}

# Imports the environment that vcvars64.bat would set into the current process.
# Returns the number of environment variables imported.
# One cmd.exe invocation: call vcvars64, then dump the environment with set.
# The command line is passed raw through ProcessStartInfo.Arguments, so no generated
# batch file is involved and quoting is under our control.
function Import-MsvcEnvironment {
    param([Parameter(Mandatory=$true)][string]$VcVarsPath)
    $repo = Get-RepoRoot
    $argLine = '/c call "' + $VcVarsPath + '" >nul 2>&1 && set'
    Add-LogLine ('>>> env import (child cmd): ' + $VcVarsPath)

    $captured = New-Object System.Collections.Generic.List[string]
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = Get-ShellPath
    $psi.Arguments = $argLine
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $false
    $psi.WorkingDirectory = $repo

    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    [void]$proc.Start()
    while (-not $proc.StandardOutput.EndOfStream) {
        [void]$captured.Add([string]$proc.StandardOutput.ReadLine())
    }
    $proc.WaitForExit()
    $code = $proc.ExitCode
    $proc.Dispose()

    if ($code -ne 0) {
        throw ('vcvars64 environment import failed with exit code ' + $code + ': ' + $VcVarsPath)
    }

    $count = 0
    foreach ($line in $captured) {
        if ($line -match '^([A-Za-z_][A-Za-z0-9_]*)=(.*)$') {
            $name = $Matches[1]
            $value = $Matches[2]
            Set-Item -Path ('Env:' + $name) -Value $value
            $count++
        }
    }
    if ($count -lt 20) {
        throw ('vcvars64 environment import returned only ' + $count + ' variables; vcvars did not run')
    }
    return $count
}

# Returns the first non-empty line of captured command output.
function Get-FirstLine {
    param([string]$Text)
    if (-not $Text) { return '' }
    $trimmed = $Text.Trim()
    if ($trimmed.Length -eq 0) { return '' }
    if ($trimmed -match '^[^\r\n]+') { return $Matches[0].Trim() }
    return $trimmed
}
