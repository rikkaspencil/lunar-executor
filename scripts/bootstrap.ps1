#requires -Version 5.1
<#
.SYNOPSIS
Verifies the Windows toolchain required by executor-rebuild and writes out/toolchain.json.

.DESCRIPTION
Checks, in order:
  - MSVC v143 (14.3x/14.4x) x64 toolset and vcvars64.bat
  - MSBuild (VS 2022 Build Tools)
  - Windows SDK 10.0.26100
  - cargo / rustc
  - git
Optional tools are recorded but do not fail the check: cmake, ninja, dumpbin.

Exits 0 when every required component is present, 1 otherwise, with a readable
message naming what is missing. Read-only: it starts no GUI and touches no network.

.PARAMETER OutFile
Path of the JSON report. Default: <repo>/out/toolchain.json

.PARAMETER Quiet
Only print the final status line.
#>
[CmdletBinding()]
param(
    [string]$OutFile,
    [switch]$Quiet
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '_lib.ps1')

$repo = Get-RepoRoot
if (-not $OutFile) { $OutFile = Join-Path (Join-Path $repo 'out') 'toolchain.json' }
Ensure-Directory (Split-Path -Parent $OutFile) | Out-Null

$pf86 = [System.Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
$pf = [System.Environment]::GetEnvironmentVariable('ProgramFiles')
$checks = New-Object System.Collections.ArrayList
$missing = New-Object System.Collections.ArrayList

function Add-Check {
    param(
        [string]$Name,
        [bool]$Ok,
        [string]$Detail,
        [string]$Path,
        [string]$Version,
        [bool]$Required = $true
    )
    $entry = [ordered]@{
        name = $Name
        required = $Required
        ok = $Ok
        version = $Version
        path = $Path
        detail = $Detail
    }
    [void]$checks.Add($entry)
    if ($Required -and -not $Ok) { [void]$missing.Add($Name) }
}

function Get-ExeVersion {
    param([string]$Exe)
    if (-not $Exe) { return '' }
    if (-not (Test-Path -LiteralPath $Exe)) { return '' }
    return [string](Get-Item -LiteralPath $Exe).VersionInfo.FileVersion
}

function Get-ToolVersionLine {
    param([string]$Exe)
    if (-not $Exe) { return '' }
    $text = ''
    try {
        $text = (& $Exe --version 2>&1 | Out-String)
    } catch {
        return ''
    }
    return (Get-FirstLine $text)
}

# ---------------------------------------------------------------- Visual Studio
$vswhere = $null
if ($pf86) {
    $candidate = Join-Path $pf86 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $candidate) { $vswhere = $candidate }
}

$vsPath = ''
$vcvars = ''
$msbuild = ''

if ($vswhere) {
    $vsText = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Out-String)
    $vsPath = (Get-FirstLine $vsText)
    if ($vsPath -and (Test-Path -LiteralPath $vsPath)) {
        $candidate = Join-Path $vsPath 'VC\Auxiliary\Build\vcvars64.bat'
        if (Test-Path -LiteralPath $candidate) { $vcvars = $candidate }
    }
    $msText = (& $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' 2>$null | Out-String)
    $msbuild = (Get-FirstLine $msText)
    if ($msbuild -and -not (Test-Path -LiteralPath $msbuild)) { $msbuild = '' }
}

$vcvarsFallbacks = @()
if ($pf86) {
    $vcvarsFallbacks += (Join-Path $pf86 'Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat')
    $vcvarsFallbacks += (Join-Path $pf86 'Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat')
    $vcvarsFallbacks += (Join-Path $pf86 'Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat')
    $vcvarsFallbacks += (Join-Path $pf86 'Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat')
}
if (-not $vcvars) {
    foreach ($candidate in $vcvarsFallbacks) {
        if (Test-Path -LiteralPath $candidate) { $vcvars = $candidate; break }
    }
}

if (-not $msbuild -and $pf86) {
    $msFallback = Join-Path $pf86 'Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe'
    if (Test-Path -LiteralPath $msFallback) { $msbuild = $msFallback }
}

# ------------------------------------------------------------- MSVC v143 x64
$msvcRoot = ''
$msvcVersion = ''
$clPath = ''
$clVersion = ''
$toolsetOk = $false
if ($vcvars) {
    $vcRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $vcvars))
    $msvcRoot = Join-Path $vcRoot 'Tools\MSVC'
    if (Test-Path -LiteralPath $msvcRoot) {
        $verDirs = @(Get-ChildItem -LiteralPath $msvcRoot -Directory | Sort-Object -Property Name -Descending)
        if ($verDirs.Count -gt 0) {
            $msvcVersion = $verDirs[0].Name
            $clPath = Join-Path $msvcRoot ($msvcVersion + '\bin\Hostx64\x64\cl.exe')
            if (Test-Path -LiteralPath $clPath) {
                $clVersion = Get-ExeVersion $clPath
                $parsed = $null
                if ([version]::TryParse($msvcVersion, [ref]$parsed)) {
                    $toolsetOk = ($parsed.Major -eq 14 -and $parsed.Minor -ge 30 -and $parsed.Minor -lt 50)
                }
            }
        }
    }
}

$vcvarsDetail = 'vcvars64.bat not found; install VS 2022 Build Tools with the Desktop development with C++ workload'
if ($vcvars) {
    $vcvarsDetail = 'Visual Studio x64 build environment'
    if ($vsPath) { $vcvarsDetail = 'VS at ' + $vsPath }
}
Add-Check -Name 'vcvars64' -Ok ([bool]$vcvars) -Detail $vcvarsDetail -Path $vcvars -Version ''
Add-Check -Name 'msvc_v143_x64' -Ok $toolsetOk -Detail ('toolset dir ' + $msvcVersion + ' (need 14.3x/14.4x = v143), cl ' + $clVersion) -Path $clPath -Version $msvcVersion

$msbuildVersion = Get-ExeVersion $msbuild
Add-Check -Name 'msbuild' -Ok ([bool]$msbuild) -Detail 'MSBuild from VS 2022 Build Tools' -Path $msbuild -Version $msbuildVersion

# ------------------------------------------------------------- Windows SDK
$sdkRoot = ''
$sdkVersion = ''
$sdkInstalled = @()
if ($pf86) {
    $sdkRoot = Join-Path $pf86 'Windows Kits\10'
    $includeRoot = Join-Path $sdkRoot 'Include'
    if (Test-Path -LiteralPath $includeRoot) {
        $sdkInstalled = @(Get-ChildItem -LiteralPath $includeRoot -Directory | Select-Object -ExpandProperty Name | Sort-Object)
    }
}
if ($sdkInstalled.Count -gt 0) {
    $sdkMatch = @($sdkInstalled | Where-Object { $_ -eq '10.0.26100' -or $_ -like '10.0.26100.*' } | Sort-Object -Descending)
    if ($sdkMatch.Count -gt 0) { $sdkVersion = $sdkMatch[0] }
}
$sdkOk = $false
$sdkDetail = 'Windows SDK 10.0.26100 not installed; installed: ' + ($sdkInstalled -join ', ')
if ($sdkVersion) {
    $umHeader = Join-Path $sdkRoot ('Include\' + $sdkVersion + '\um\windows.h')
    $kernelLib = Join-Path $sdkRoot ('Lib\' + $sdkVersion + '\um\x64\kernel32.lib')
    $rcExe = Join-Path $sdkRoot ('bin\' + $sdkVersion + '\x64\rc.exe')
    $sdkOk = ((Test-Path -LiteralPath $umHeader) -and (Test-Path -LiteralPath $kernelLib))
    $sdkDetail = 'um headers + x64 libs'
    if (-not (Test-Path -LiteralPath $rcExe)) { $sdkOk = $false; $sdkDetail = 'missing rc.exe for ' + $sdkVersion }
}
Add-Check -Name 'windows_sdk_26100' -Ok $sdkOk -Detail $sdkDetail -Path $sdkRoot -Version $sdkVersion

# ------------------------------------------------------------------ Rust / Git
$cargoCmd = Get-Command cargo -ErrorAction SilentlyContinue
$cargoPath = ''
if ($cargoCmd) { $cargoPath = $cargoCmd.Source }
$cargoVersion = Get-ToolVersionLine $cargoPath
Add-Check -Name 'cargo' -Ok ([bool]$cargoPath) -Detail 'Rust package manager (offline builds)' -Path $cargoPath -Version $cargoVersion

$rustcCmd = Get-Command rustc -ErrorAction SilentlyContinue
$rustcPath = ''
if ($rustcCmd) { $rustcPath = $rustcCmd.Source }
$rustcVersion = Get-ToolVersionLine $rustcPath
Add-Check -Name 'rustc' -Ok ([bool]$rustcPath) -Detail 'Rust compiler for the workbench and offsetctl' -Path $rustcPath -Version $rustcVersion

$gitCmd = Get-Command git -ErrorAction SilentlyContinue
$gitPath = ''
if ($gitCmd) { $gitPath = $gitCmd.Source }
$gitVersion = ''
if ($gitPath) { $gitVersion = Get-FirstLine ((& $gitPath --version 2>&1 | Out-String)) }
Add-Check -Name 'git' -Ok ([bool]$gitPath) -Detail 'git client (repository hashing, CI reports)' -Path $gitPath -Version $gitVersion

# ------------------------------------------------------------------- optional
$cmakePath = ''
$cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
if ($cmakeCmd) { $cmakePath = $cmakeCmd.Source }
if (-not $cmakePath -and $vsPath) {
    $candidate = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    if (Test-Path -LiteralPath $candidate) { $cmakePath = $candidate }
}
$cmakeVersion = ''
if ($cmakePath) { $cmakeVersion = Get-FirstLine ((& $cmakePath --version 2>&1 | Out-String)) }
Add-Check -Name 'cmake' -Ok ([bool]$cmakePath) -Detail 'optional, used by the CMake/Ninja path' -Path $cmakePath -Version $cmakeVersion -Required $false

$ninjaPath = ''
$ninjaCmd = Get-Command ninja -ErrorAction SilentlyContinue
if ($ninjaCmd) { $ninjaPath = $ninjaCmd.Source }
if (-not $ninjaPath -and $vsPath) {
    $candidate = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    if (Test-Path -LiteralPath $candidate) { $ninjaPath = $candidate }
}
$ninjaVersion = ''
if ($ninjaPath) { $ninjaVersion = Get-FirstLine ((& $ninjaPath --version 2>&1 | Out-String)) }
Add-Check -Name 'ninja' -Ok ([bool]$ninjaPath) -Detail 'optional, used by the CMake/Ninja path' -Path $ninjaPath -Version $ninjaVersion -Required $false

$dumpbinPath = ''
if ($msvcRoot -and $msvcVersion) {
    $candidate = Join-Path $msvcRoot ($msvcVersion + '\bin\Hostx64\x64\dumpbin.exe')
    if (Test-Path -LiteralPath $candidate) { $dumpbinPath = $candidate }
}
Add-Check -Name 'dumpbin' -Ok ([bool]$dumpbinPath) -Detail 'optional, PE cross-check in test.ps1' -Path $dumpbinPath -Version '' -Required $false

# --------------------------------------------------------------------- output
$requiredOk = @($checks | Where-Object { $_.required -and $_.ok }).Count
$requiredTotal = @($checks | Where-Object { $_.required }).Count
$ok = ($missing.Count -eq 0)

$report = [ordered]@{
    schema = 1
    generatedAt = (Get-Date).ToString('o')
    repoRoot = $repo
    ok = $ok
    missing = @($missing)
    host = [ordered]@{
        machine = [System.Environment]::MachineName
        os = [System.Environment]::OSVersion.VersionString
        arch = $env:PROCESSOR_ARCHITECTURE
        powershell = $PSVersionTable.PSVersion.ToString()
        is64BitProcess = [System.Environment]::Is64BitProcess
    }
    required = [ordered]@{
        vswhere = $vswhere
        vsInstall = $vsPath
        vcvars = [ordered]@{ ok = ([bool]$vcvars); path = $vcvars }
        msvc = [ordered]@{ ok = $toolsetOk; toolset = 'v143'; version = $msvcVersion; cl = $clPath; clVersion = $clVersion }
        msbuild = [ordered]@{ ok = ([bool]$msbuild); path = $msbuild; version = $msbuildVersion }
        windowsSdk = [ordered]@{ ok = $sdkOk; version = $sdkVersion; root = $sdkRoot; installed = @($sdkInstalled) }
        cargo = [ordered]@{ ok = ([bool]$cargoPath); path = $cargoPath; version = $cargoVersion }
        rustc = [ordered]@{ ok = ([bool]$rustcPath); path = $rustcPath; version = $rustcVersion }
        git = [ordered]@{ ok = ([bool]$gitPath); path = $gitPath; version = $gitVersion }
    }
    optional = [ordered]@{
        cmake = [ordered]@{ path = $cmakePath; version = $cmakeVersion }
        ninja = [ordered]@{ path = $ninjaPath; version = $ninjaVersion }
        dumpbin = [ordered]@{ path = $dumpbinPath }
    }
    checks = @($checks)
}

Write-Utf8NoBom -Path $OutFile -Text (($report | ConvertTo-Json -Depth 10) + [Environment]::NewLine)

if (-not $Quiet) {
    Write-Host ''
    Write-Host 'executor-rebuild toolchain'
    Write-Host ('repo: ' + $repo)
    Write-Host ''
    $rows = @()
    foreach ($c in $checks) {
        $okText = 'NO'
        if ($c.ok) { $okText = 'yes' }
        $reqText = 'optional'
        if ($c.required) { $reqText = 'required' }
        $rows += New-Object psobject -Property ([ordered]@{
            Component = $c.name
            Status = $okText
            Kind = $reqText
            Version = $c.version
            Detail = $c.detail
        })
    }
    $table = ($rows | Format-Table -AutoSize | Out-String -Width 240)
    Write-Host $table
}

if ($ok) {
    Write-Host ('BOOTSTRAP OK: ' + $requiredOk + '/' + $requiredTotal + ' required components present')
    Write-Host ('toolchain report: ' + $OutFile)
    exit 0
}

Write-Host ''
Write-Host ('BOOTSTRAP FAILED: missing required components: ' + ($missing -join ', '))
Write-Host 'Install Visual Studio 2022 Build Tools with the "Desktop development with C++" workload'
Write-Host '(MSVC v143 x64 toolset + Windows SDK 10.0.26100), plus rustup stable and Git for Windows.'
Write-Host 'Then re-run: powershell -NoProfile -ExecutionPolicy Bypass -File scripts\bootstrap.ps1'
Write-Host ('toolchain report: ' + $OutFile)
exit 1
