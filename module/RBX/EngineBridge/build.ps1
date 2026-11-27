# Builds the EngineBridge static library with its own OutDir/IntDir.
# Usage: powershell -File module\RBX\EngineBridge\build.ps1 [-Configuration Release|Debug]
param(
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"

$ProjectDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$Project = Join-Path $ProjectDir "EngineBridge.vcxproj"
$ModuleDir = Resolve-Path (Join-Path $ProjectDir "..\..")
$OutDir = Join-Path $ModuleDir "build_agentC"
$IntDir = Join-Path $OutDir "obj"

$MsBuild = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"
if (-not (Test-Path $MsBuild))
{
    $VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $VsWhere)
    {
        $Found = & $VsWhere -latest -products * -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe"
        if ($Found) { $MsBuild = $Found[0] }
    }
}
if (-not (Test-Path $MsBuild))
{
    throw "MSBuild.exe was not found"
}

& $MsBuild $Project "/p:Configuration=$Configuration" "/p:Platform=x64" "/p:OutDir=$OutDir\" "/p:IntDir=$IntDir\" /m /nologo /v:m
exit $LASTEXITCODE
