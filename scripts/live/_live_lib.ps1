#requires -Version 5.1
# Shared helpers for the W8 live test rig (scripts/live/*.ps1).
# Loopback only, no GUI apps, no network, no Roblox launch. Dot-source after
# scripts/_lib.ps1 so Get-RepoRoot / Ensure-Directory / Write-Utf8NoBom exist.
#
# Wire format helpers mirror the workbench (which mirrors the module):
#   script channel 1212: u32 big-endian length | script bytes
#   console channel 1213: u32 big-endian payload_len | u8 level | payload
# where payload_len counts the level byte.

$script:LiveLog = New-Object System.Collections.Generic.List[string]

function Add-LiveLog {
    param([string]$Text)
    [void]$script:LiveLog.Add([string]$Text)
}

function Get-LiveLog {
    return ,$script:LiveLog
}

function Save-LiveLog {
    param([Parameter(Mandatory=$true)][string]$Path)
    $dir = Ensure-Directory (Split-Path -Parent $Path)
    Write-Utf8NoBom -Path $Path -Text (($script:LiveLog -join [Environment]::NewLine) + [Environment]::NewLine)
    return $Path
}

function Get-LiveOutDir {
    $repo = Get-RepoRoot
    return (Ensure-Directory (Join-Path $repo 'out\live'))
}

function Get-LiveReportPath {
    param([Parameter(Mandatory=$true)][string]$Name)
    return (Join-Path (Get-LiveOutDir) $Name)
}

function Save-LiveReport {
    param(
        [Parameter(Mandatory=$true)]$Report,
        [Parameter(Mandatory=$true)][string]$Path
    )
    $jsonText = $Report | ConvertTo-Json -Depth 12
    Write-Utf8NoBom -Path $Path -Text ($jsonText + [Environment]::NewLine)
    return $Path
}

# One compressed JSON line on stdout, used by -Json mode.
function Write-LiveReportStdout {
    param([Parameter(Mandatory=$true)]$Report)
    Write-Output ($Report | ConvertTo-Json -Depth 12 -Compress)
}

# ------------------------------------------------------------------ loopback

function New-LoopbackListener {
    param([int]$Port = 0)
    $listener = New-Object -TypeName System.Net.Sockets.TcpListener -ArgumentList @([System.Net.IPAddress]::Loopback, $Port)
    $listener.Start()
    return $listener
}

function Get-ListenerPort {
    param([Parameter(Mandatory=$true)]$Listener)
    return ([System.Net.IPEndPoint]$Listener.LocalEndpoint).Port
}

function Get-FreeLoopbackPort {
    $listener = New-LoopbackListener -Port 0
    try {
        return (Get-ListenerPort $listener)
    } finally {
        $listener.Stop()
    }
}

function Wait-TcpOpen {
    param([int]$Port, [int]$TimeoutMs = 10000)
    $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
    while ((Get-Date) -lt $deadline) {
        $client = New-Object System.Net.Sockets.TcpClient
        try {
            $ar = $client.BeginConnect('127.0.0.1', $Port, $null, $null)
            if ($ar.AsyncWaitHandle.WaitOne(200)) {
                $client.EndConnect($ar)
                return $true
            }
        } catch {
        } finally {
            $client.Close()
        }
        Start-Sleep -Milliseconds 100
    }
    return $false
}

# Send one script-channel request: u32 BE length, then the script bytes.
function Send-ScriptFrame {
    param(
        [Parameter(Mandatory=$true)][int]$Port,
        [Parameter(Mandatory=$true)][byte[]]$Bytes,
        [int]$TimeoutMs = 5000
    )
    if ($Bytes.Length -lt 1) { throw 'script is empty' }
    if ($Bytes.Length -gt 8388608) { throw ('script is ' + $Bytes.Length + ' bytes, cap is 8388608') }
    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $ar = $client.BeginConnect('127.0.0.1', $Port, $null, $null)
        if (-not $ar.AsyncWaitHandle.WaitOne($TimeoutMs)) {
            throw ('connect 127.0.0.1:' + $Port + ' timed out')
        }
        $client.EndConnect($ar)
        $client.NoDelay = $true
        $stream = $client.GetStream()
        $length = [uint32]$Bytes.Length
        $header = New-Object byte[] 4
        $header[0] = [byte](($length -shr 24) -band 0xFF)
        $header[1] = [byte](($length -shr 16) -band 0xFF)
        $header[2] = [byte](($length -shr 8) -band 0xFF)
        $header[3] = [byte]($length -band 0xFF)
        $stream.Write($header, 0, 4)
        $stream.Write($Bytes, 0, $Bytes.Length)
        $stream.Flush()
    } finally {
        $client.Close()
    }
}

function Send-ScriptText {
    param(
        [Parameter(Mandatory=$true)][int]$Port,
        [Parameter(Mandatory=$true)][string]$Text,
        [int]$TimeoutMs = 5000
    )
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($Text)
    Send-ScriptFrame -Port $Port -Bytes $bytes -TimeoutMs $TimeoutMs
}

# ------------------------------------------------------------ console capture

function New-ConsoleCapture {
    param([int]$Port = 0)
    $listener = New-LoopbackListener -Port $Port
    return [pscustomobject]@{
        Listener = $listener
        Port = (Get-ListenerPort $listener)
        Client = $null
        Stream = $null
    }
}

function Connect-ConsoleCapture {
    param(
        [Parameter(Mandatory=$true)]$Capture,
        [int]$TimeoutMs = 5000
    )
    if ($null -ne $Capture.Stream) { return $true }
    $ar = $Capture.Listener.BeginAcceptTcpClient($null, $null)
    if (-not $ar.AsyncWaitHandle.WaitOne([Math]::Max(1, $TimeoutMs))) {
        return $false
    }
    $client = $Capture.Listener.EndAcceptTcpClient($ar)
    $client.NoDelay = $true
    $Capture.Client = $client
    $Capture.Stream = $client.GetStream()
    return $true
}

# Reads console frames until StopPatterns match, the stream idles, or the
# overall deadline passes. Frame text lines are appended to Sink.
function Read-ConsoleFrames {
    param(
        [Parameter(Mandatory=$true)]$Capture,
        [Parameter(Mandatory=$true)][AllowEmptyCollection()][System.Collections.Generic.List[string]]$Sink,
        [string[]]$StopPatterns = @(),
        [int]$TimeoutSeconds = 60,
        [int]$IdleSeconds = 10,
        [int]$AcceptTimeoutSeconds = 10
    )
    $started = Get-Date
    $deadline = $started.AddSeconds($TimeoutSeconds)
    $idleDeadline = $started.AddSeconds($IdleSeconds)
    $frames = 0
    $matched = $false
    $disconnected = $false
    $timedOut = $false

    if ($null -eq $Capture.Stream) {
        $remainingMs = [int][Math]::Max(1, ($deadline - $started).TotalMilliseconds)
        $acceptMs = [Math]::Min($AcceptTimeoutSeconds * 1000, $remainingMs)
        if (-not (Connect-ConsoleCapture -Capture $Capture -TimeoutMs $acceptMs)) {
            return [pscustomobject]@{ frames = 0; matched = $false; disconnected = $false; timedOut = $true }
        }
        $idleDeadline = (Get-Date).AddSeconds($IdleSeconds)
    }

    $buffer = New-Object System.Collections.Generic.List[byte]
    $temp = New-Object byte[] 16384
    while ($true) {
        $stream = $Capture.Stream
        if ($null -eq $stream) { $disconnected = $true; break }
        $progress = $false
        try {
            if ($stream.DataAvailable) {
                $want = [Math]::Min($temp.Length, [Math]::Max(1, $stream.Available))
                $read = $stream.Read($temp, 0, $want)
                if ($read -le 0) { $disconnected = $true; break }
                for ($i = 0; $i -lt $read; $i++) { [void]$buffer.Add($temp[$i]) }
                $progress = $true
            }
        } catch {
            $disconnected = $true
            break
        }

        while ($buffer.Count -ge 4) {
            $length = ([uint32]$buffer[0] -shl 24) -bor ([uint32]$buffer[1] -shl 16) -bor ([uint32]$buffer[2] -shl 8) -bor [uint32]$buffer[3]
            $length = [int64]$length
            if ($length -le 0) { throw 'console frame with length 0' }
            if ($length -gt 8388608) { throw ('console frame of ' + $length + ' bytes exceeds the 8 MiB cap') }
            if ($buffer.Count -lt (4 + $length)) { break }
            $payload = New-Object byte[] $length
            for ($i = 0; $i -lt $length; $i++) { $payload[$i] = $buffer[4 + $i] }
            $buffer.RemoveRange(0, [int](4 + $length))
            $frames++
            $text = [System.Text.Encoding]::UTF8.GetString($payload, 1, [int]($length - 1))
            foreach ($line in ($text -split "\r?\n")) {
                if ($line.Length -eq 0) { continue }
                [void]$Sink.Add($line)
                foreach ($pattern in $StopPatterns) {
                    if ($line -match $pattern) { $matched = $true; break }
                }
                if ($matched) { break }
            }
            if ($matched) { break }
        }
        if ($matched) { break }

        if ($progress) {
            $idleDeadline = (Get-Date).AddSeconds($IdleSeconds)
            continue
        }

        Start-Sleep -Milliseconds 20
        $now = Get-Date
        if ($now -ge $deadline) { $timedOut = $true; break }
        if ($now -ge $idleDeadline) { $timedOut = $true; break }
    }

    return [pscustomobject]@{ frames = $frames; matched = $matched; disconnected = $disconnected; timedOut = $timedOut }
}

function Close-ConsoleCapture {
    param($Capture)
    try { if ($null -ne $Capture.Stream) { $Capture.Stream.Close() } } catch { }
    try { if ($null -ne $Capture.Client) { $Capture.Client.Close() } } catch { }
    try { $Capture.Listener.Stop() } catch { }
}

# ------------------------------------------------------------- loopback HTTP

# Minimal one-shot HTTP/1.1 server on 127.0.0.1, for the localhost HttpGet probe.
function New-LoopbackHttp {
    param([string]$Body = 'w8-ok')
    $listener = New-LoopbackListener -Port 0
    $pending = $listener.BeginAcceptTcpClient($null, $null)
    return [pscustomobject]@{
        Listener = $listener
        Port = (Get-ListenerPort $listener)
        Body = $Body
        Pending = $pending
        Served = $false
    }
}

function Complete-LoopbackHttp {
    param($Http, [int]$TimeoutMs = 5000)
    if ($Http.Served) { return $true }
    if (-not $Http.Pending.AsyncWaitHandle.WaitOne([Math]::Max(1, $TimeoutMs))) { return $false }
    $client = $Http.Listener.EndAcceptTcpClient($Http.Pending)
    try {
        $client.NoDelay = $true
        $stream = $client.GetStream()
        $stream.ReadTimeout = 2000
        $request = New-Object System.Text.StringBuilder
        $buffer = New-Object byte[] 2048
        while ($true) {
            try { $read = $stream.Read($buffer, 0, $buffer.Length) } catch { break }
            if ($read -le 0) { break }
            [void]$request.Append([System.Text.Encoding]::ASCII.GetString($buffer, 0, $read))
            if ($request.ToString().Contains("`r`n`r`n")) { break }
            if ($request.Length -gt 16384) { break }
        }
        $bodyBytes = [System.Text.Encoding]::UTF8.GetBytes($Http.Body)
        $head = "HTTP/1.1 200 OK`r`nContent-Type: text/plain`r`nContent-Length: " + $bodyBytes.Length + "`r`nConnection: close`r`n`r`n"
        $headBytes = [System.Text.Encoding]::ASCII.GetBytes($head)
        $stream.Write($headBytes, 0, $headBytes.Length)
        $stream.Write($bodyBytes, 0, $bodyBytes.Length)
        $stream.Flush()
    } finally {
        $client.Close()
    }
    $Http.Served = $true
    return $true
}

function Close-LoopbackHttp {
    param($Http)
    try { $Http.Listener.Stop() } catch { }
}

# --------------------------------------------------------------- processes

function Get-PowerShellHostPath {
    return (Get-Process -Id $PID).Path
}

# Runs one process with captured stdout/stderr and a hard timeout. Batch files
# are routed through cmd.exe so no visible window appears.
function Invoke-LiveProcess {
    param(
        [Parameter(Mandatory=$true)][string]$FilePath,
        [string[]]$Arguments = @(),
        [int]$TimeoutMs = 60000
    )
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = (Get-RepoRoot)

    if ($FilePath -match '\.(cmd|bat)$') {
        $psi.FileName = $env:ComSpec
        $quoted = @('"' + $FilePath + '"')
        foreach ($argument in $Arguments) { $quoted += ('"' + $argument + '"') }
        $psi.Arguments = '/c "' + ($quoted -join ' ') + '"'
    } else {
        $psi.FileName = $FilePath
        $parts = @()
        foreach ($argument in $Arguments) {
            if ($argument -match '\s') { $parts += ('"' + $argument + '"') } else { $parts += $argument }
        }
        $psi.Arguments = ($parts -join ' ')
    }

    $proc = New-Object System.Diagnostics.Process
    $proc.StartInfo = $psi
    try {
        if (-not $proc.Start()) { throw 'Start returned false' }
    } catch {
        return [pscustomobject]@{ started = $false; exitCode = -1; stdout = ''; stderr = $_.Exception.Message; timedOut = $false }
    }

    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()
    $finished = $proc.WaitForExit([Math]::Max(1000, $TimeoutMs))
    $timedOut = $false
    if (-not $finished) {
        $timedOut = $true
        try { $proc.Kill() } catch { }
        $proc.WaitForExit(5000) | Out-Null
    }
    $stdout = ''
    $stderr = ''
    try { $stdout = $outTask.Result } catch { }
    try { $stderr = $errTask.Result } catch { }
    $code = -1
    if (-not $timedOut) {
        try { $code = $proc.ExitCode } catch { }
    }
    $proc.Dispose()
    return [pscustomobject]@{ started = $true; exitCode = $code; stdout = $stdout; stderr = $stderr; timedOut = $timedOut }
}

function Invoke-LiveChildScript {
    param(
        [Parameter(Mandatory=$true)][string]$ScriptPath,
        [string[]]$Arguments = @(),
        [int]$TimeoutMs = 300000
    )
    $hostPath = Get-PowerShellHostPath
    $all = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $ScriptPath) + $Arguments
    return (Invoke-LiveProcess -FilePath $hostPath -Arguments $all -TimeoutMs $TimeoutMs)
}

# ------------------------------------------------------------------- misc

function Get-FileSha256 {
    param([Parameter(Mandatory=$true)][string]$Path)
    try {
        return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
    } catch {
        return ''
    }
}

function Write-JsonLine {
    param($Object)
    Write-Output ($Object | ConvertTo-Json -Depth 12 -Compress)
}

function New-LiveReport {
    param([string]$Kind, [string]$Mode)
    $repo = Get-RepoRoot
    return [ordered]@{
        schema = 1
        kind = $Kind
        mode = $Mode
        generatedAt = (Get-Date).ToString('o')
        host = [System.Environment]::MachineName
        repo = $repo
    }
}
