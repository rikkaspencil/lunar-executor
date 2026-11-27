#requires -Version 5.1
<#
.SYNOPSIS
Builds executor-rebuild: the MSVC module, the Rust workbench, and the CMake injector.

.DESCRIPTION
Steps:
  1. run scripts/bootstrap.ps1 to verify the toolchain and refresh out/toolchain.json
  2. import the vcvars64 x64 environment from a child cmd
  3. MSBuild module/Module.vcxproj with /p:PlatformToolset=v143
  4. cargo build --release --offline in workbench/ when workbench/Cargo.toml exists
  5. cmake configure + build of injector/ into out/cmake-injector (Ninja)
The full log is streamed to the console and written to out/build-<timestamp>-<config>.log.
Module and workbench failures make the run non-zero. The injector is a non-gating
component: it is built and its failure is logged, but it does not flip the exit code
while the module is the gate.

.PARAMETER Config
Release (default) or Debug.

.PARAMETER Platform
x64 (default) or Win32.

.PARAMETER Toolset
PlatformToolset passed to MSBuild. Default v143.

.PARAMETER SdkVersion
WindowsTargetPlatformVersion passed to MSBuild. Default 10.0.26100.0.

.PARAMETER SkipModule
Do not build the MSVC module.

.PARAMETER SkipWorkbench
Do not build the Rust workbench.

.PARAMETER SkipInjector
Do not build the CMake injector.

.PARAMETER LogFile
Override the log path.
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Config = 'Release',
    [ValidateSet('x64', 'Win32')][string]$Platform = 'x64',
    [string]$Toolset = 'v143',
    [string]$SdkVersion = '10.0.26100.0',
    [switch]$SkipModule,
    [switch]$SkipWorkbench,
    [switch]$SkipInjector,
    [string]$LogFile
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '_lib.ps1')

$repo = Get-RepoRoot
$outDir = Ensure-Directory (Join-Path $repo 'out')
if (-not $LogFile) {
    $LogFile = Join-Path $outDir ('build-' + (Get-Timestamp) + '-' + $Config.ToLower() + '.log')
}

$results = New-Object System.Collections.ArrayList
$exitCode = 0

function Add-Result {
    param(
        [string]$Name,
        [string]$Status,
        [int]$Code,
        [string]$Detail,
        [bool]$Gating = $true
    )
    $entry = [ordered]@{ name = $Name; status = $Status; exitCode = $Code; detail = $Detail; gating = $Gating }
    [void]$results.Add($entry)
}

function New-BatchList {
    $list = New-Object System.Collections.Generic.List[string]
    [void]$list.Add('@echo off')
    # comma prevents PowerShell from unrolling the List into separate strings
    return ,$list
}

try {
    Start-PipelineLog -Path $LogFile
    Add-LogLine ('repo: ' + $repo)
    Add-LogLine ('config: ' + $Config + ' | platform: ' + $Platform + ' | toolset: ' + $Toolset + ' | sdk: ' + $SdkVersion)

    # ---------------------------------------------------------------- bootstrap
    Write-Step 'bootstrap (toolchain verification)'
    $toolchainPath = Join-Path $outDir 'toolchain.json'
    $bootstrapScript = Join-Path $PSScriptRoot 'bootstrap.ps1'
    & $bootstrapScript -Quiet
    $bootCode = $LASTEXITCODE
    Add-LogLine ('    bootstrap exit: ' + $bootCode)
    if (($null -eq $bootCode) -or ($bootCode -ne 0)) {
        Add-LogLine 'FATAL: toolchain bootstrap failed. Run scripts\bootstrap.ps1 without -Quiet for details.'
        Add-Result -Name 'bootstrap' -Status 'fail' -Code 1 -Detail 'toolchain missing or incomplete'
        throw 'bootstrap failed'
    }
    if (-not (Test-Path -LiteralPath $toolchainPath)) {
        Add-LogLine 'FATAL: out\toolchain.json was not written'
        Add-Result -Name 'bootstrap' -Status 'fail' -Code 1 -Detail 'toolchain.json missing'
        throw 'toolchain.json missing'
    }
    $tc = Get-Content -Raw -LiteralPath $toolchainPath | ConvertFrom-Json
    $vcvars = [string]$tc.required.vcvars.path
    $msbuild = [string]$tc.required.msbuild.path
    Add-LogLine ('    vcvars:  ' + $vcvars)
    Add-LogLine ('    msbuild: ' + $msbuild + ' (' + [string]$tc.required.msbuild.version + ')')
    Add-LogLine ('    msvc:    ' + [string]$tc.required.msvc.version + ' (cl ' + [string]$tc.required.msvc.clVersion + ')')
    Add-LogLine ('    sdk:     ' + [string]$tc.required.windowsSdk.version)
    Add-LogLine ('    cargo:   ' + [string]$tc.required.cargo.version)
    Add-Result -Name 'bootstrap' -Status 'pass' -Code 0 -Detail ([string]$tc.required.msvc.version + ' / SDK ' + [string]$tc.required.windowsSdk.version)

    # ------------------------------------------------------- vcvars environment
    Write-Step 'import vcvars64 environment (child cmd)'
    $envCount = Import-MsvcEnvironment -VcVarsPath $vcvars
    Add-LogLine ('    imported ' + $envCount + ' environment variables')
    Add-LogLine ('    cl on PATH: ' + ([string](Get-Command cl.exe -ErrorAction SilentlyContinue).Source))
    $env:MSBUILDDISABLENODEREUSE = '1'
    $env:CARGO_TERM_COLOR = 'never'
    $env:CARGO_NET_OFFLINE = 'true'

    # ------------------------------------------------------------ module build
    Write-Step ('module build (' + $Config + '|' + $Platform + ', ' + $Toolset + ')')
    if ($SkipModule) {
        Add-LogLine '    skipped by -SkipModule'
        Add-Result -Name 'module' -Status 'skipped' -Code 0 -Detail 'skipped by -SkipModule'
    } else {
        $proj = Join-Path $repo 'module\Module.vcxproj'
        if (-not (Test-Path -LiteralPath $proj)) {
            Add-LogLine ('FATAL: project not found: ' + $proj)
            Add-Result -Name 'module' -Status 'fail' -Code 127 -Detail 'module\Module.vcxproj missing'
            $exitCode = 1
        } else {
            $batch = New-BatchList
            [void]$batch.Add('call "' + $vcvars + '" >nul 2>&1')
            [void]$batch.Add('if errorlevel 1 (')
            [void]$batch.Add('  echo vcvars64 failed')
            [void]$batch.Add('  exit /b 4')
            [void]$batch.Add(')')
            [void]$batch.Add('set MSBUILDDISABLENODEREUSE=1')
            $msbuildArgs = ' /nologo /m /p:Configuration=' + $Config + ' /p:Platform=' + $Platform + ' /p:PlatformToolset=' + $Toolset + ' /p:WindowsTargetPlatformVersion=' + $SdkVersion + ' /v:minimal'
            [void]$batch.Add('"' + $msbuild + '" "' + $proj + '"' + $msbuildArgs + ' 2>&1')
            [void]$batch.Add('exit /b %ERRORLEVEL%')
            $code = Invoke-BatchLogged -Lines $batch.ToArray() -Label ('msbuild module ' + $Config + '|' + $Platform)

            $errorLines = @($script:LastCommandLines | Where-Object { $_ -match ':\s*(fatal )?error\s+[A-Z]+[0-9]+' })
            $warningCount = @($script:LastCommandLines | Where-Object { $_ -match ':\s*warning\s+[A-Z]+[0-9]+' }).Count
            Add-LogLine ''
            Add-LogLine ('    msbuild exit: ' + $code + ' | errors: ' + $errorLines.Count + ' | warnings: ' + $warningCount)
            if ($errorLines.Count -gt 0) {
                Add-LogLine '    first errors:'
                $shown = 0
                foreach ($e in $errorLines) {
                    if ($shown -ge 20) {
                        Add-LogLine ('      ... ' + ($errorLines.Count - $shown) + ' more')
                        break
                    }
                    Add-LogLine ('      ' + $e.Trim())
                    $shown++
                }
            }

            $dllCandidates = New-Object System.Collections.Generic.List[string]
            [void]$dllCandidates.Add((Join-Path $repo 'module\build\Lunar-Module.dll'))
            [void]$dllCandidates.Add((Join-Path $repo ('module\x64\' + $Config + '\Lunar-Module.dll')))
            [void]$dllCandidates.Add((Join-Path $repo ('module\' + $Platform + '\' + $Config + '\Lunar-Module.dll')))
            $dll = ''
            foreach ($candidate in $dllCandidates) {
                if (Test-Path -LiteralPath $candidate) { $dll = $candidate; break }
            }
            if ($code -eq 0) {
                if ($dll) {
                    $size = (Get-Item -LiteralPath $dll).Length
                    Add-Result -Name 'module' -Status 'pass' -Code 0 -Detail ('built ' + $dll + ' (' + $size + ' bytes)')
                    Add-LogLine ('    artifact: ' + $dll + ' (' + $size + ' bytes)')
                } else {
                    Add-Result -Name 'module' -Status 'pass' -Code 0 -Detail 'msbuild succeeded, artifact not found at expected paths'
                    Add-LogLine '    note: msbuild succeeded but no Lunar-Module.dll at the expected output paths'
                }
            } else {
                $detail = 'msbuild exit ' + $code + ', ' + $errorLines.Count + ' error line(s)'
                if ($errorLines.Count -gt 0) { $detail = $detail + '; first: ' + $errorLines[0].Trim() }
                Add-Result -Name 'module' -Status 'fail' -Code $code -Detail $detail
                $exitCode = 1
            }
        }
    }

    # --------------------------------------------------------- workbench build
    Write-Step 'workbench build (cargo --release --offline)'
    $workbenchCargo = Join-Path $repo 'workbench\Cargo.toml'
    if ($SkipWorkbench) {
        Add-LogLine '    skipped by -SkipWorkbench'
        Add-Result -Name 'workbench' -Status 'skipped' -Code 0 -Detail 'skipped by -SkipWorkbench'
    } elseif (-not (Test-Path -LiteralPath $workbenchCargo)) {
        Add-LogLine ('    skipped: ' + $workbenchCargo + ' does not exist yet (W4 workstream)')
        Add-Result -Name 'workbench' -Status 'skipped' -Code 0 -Detail 'workbench/Cargo.toml not present'
    } else {
        $batch = New-BatchList
        [void]$batch.Add('set CARGO_TERM_COLOR=never')
        [void]$batch.Add('set CARGO_NET_OFFLINE=true')
        [void]$batch.Add('cargo build --release --offline --manifest-path "' + $workbenchCargo + '" 2>&1')
        [void]$batch.Add('exit /b %ERRORLEVEL%')
        $code = Invoke-BatchLogged -Lines $batch.ToArray() -Label 'cargo build workbench'
        $errorLines = @($script:LastCommandLines | Where-Object { $_ -match '^error(\[|:)' })
        Add-LogLine ''
        Add-LogLine ('    cargo exit: ' + $code + ' | error lines: ' + $errorLines.Count)
        if ($code -eq 0) {
            $exeCandidates = New-Object System.Collections.Generic.List[string]
            [void]$exeCandidates.Add((Join-Path $repo 'workbench\target\release\executor-workbench.exe'))
            [void]$exeCandidates.Add((Join-Path $repo 'workbench\target\release\workbench.exe'))
            $exe = ''
            foreach ($candidate in $exeCandidates) {
                if (Test-Path -LiteralPath $candidate) { $exe = $candidate; break }
            }
            if ($exe) {
                Add-Result -Name 'workbench' -Status 'pass' -Code 0 -Detail ('built ' + $exe)
                Add-LogLine ('    artifact: ' + $exe)
            } else {
                Add-Result -Name 'workbench' -Status 'pass' -Code 0 -Detail 'cargo succeeded, binary name not recognised'
                Add-LogLine '    note: cargo succeeded, expected workbench binary not found under target\release'
            }
        } else {
            $detail = 'cargo exit ' + $code
            if ($errorLines.Count -gt 0) { $detail = $detail + '; ' + $errorLines[0].Trim() }
            Add-Result -Name 'workbench' -Status 'fail' -Code $code -Detail $detail
            $exitCode = 1
        }
    }

    # ----------------------------------------------------------- injector build
    # Non-gating: the module is the build gate while the port is in progress.
    Write-Step 'injector build (cmake + ninja, out\cmake-injector)'
    $injectorDir = Join-Path $repo 'injector'
    $injectorLists = Join-Path $injectorDir 'CMakeLists.txt'
    $cmake = [string]$tc.optional.cmake.path
    $ninja = [string]$tc.optional.ninja.path
    $injectorBuildDir = Join-Path $outDir 'cmake-injector'
    if ($SkipInjector) {
        Add-LogLine '    skipped by -SkipInjector'
        Add-Result -Name 'injector' -Status 'skipped' -Code 0 -Detail 'skipped by -SkipInjector' -Gating $false
    } elseif (-not (Test-Path -LiteralPath $injectorLists)) {
        Add-LogLine ('    skipped: ' + $injectorLists + ' missing')
        Add-Result -Name 'injector' -Status 'skipped' -Code 0 -Detail 'injector/CMakeLists.txt not present' -Gating $false
    } elseif (-not $cmake) {
        Add-LogLine '    FAILED: cmake not found (see out\toolchain.json optional.cmake)'
        Add-Result -Name 'injector' -Status 'fail' -Code 127 -Detail 'cmake not found' -Gating $false
    } else {
        [void](Ensure-Directory $injectorBuildDir)
        $configure = '"' + $cmake + '" -S "' + $injectorDir + '" -B "' + $injectorBuildDir + '" -G Ninja -DCMAKE_BUILD_TYPE=' + $Config + ' -DCMAKE_CXX_COMPILER=cl'
        if ($ninja) { $configure = $configure + ' -DCMAKE_MAKE_PROGRAM="' + $ninja + '"' }
        $batch = New-BatchList
        [void]$batch.Add('call "' + $vcvars + '" >nul 2>&1')
        [void]$batch.Add($configure + ' 2>&1')
        [void]$batch.Add('exit /b %ERRORLEVEL%')
        $configureCode = Invoke-BatchLogged -Lines $batch.ToArray() -Label 'cmake configure injector'
        if ($configureCode -ne 0) {
            Add-LogLine ('    cmake configure exit: ' + $configureCode)
            Add-Result -Name 'injector' -Status 'fail' -Code $configureCode -Detail 'cmake configure failed' -Gating $false
            Add-LogLine '    note: injector is non-gating; see log above'
        } else {
            $batch = New-BatchList
            [void]$batch.Add('call "' + $vcvars + '" >nul 2>&1')
            [void]$batch.Add('"' + $cmake + '" --build "' + $injectorBuildDir + '" --config ' + $Config + ' 2>&1')
            [void]$batch.Add('exit /b %ERRORLEVEL%')
            $buildCode = Invoke-BatchLogged -Lines $batch.ToArray() -Label 'cmake build injector'
            $wanted = New-Object System.Collections.Generic.List[string]
            [void]$wanted.Add('executor-inject.exe')
            [void]$wanted.Add('probe.dll')
            [void]$wanted.Add('dump.dll')
            $found = New-Object System.Collections.Generic.List[string]
            foreach ($name in $wanted) {
                $hit = @(Get-ChildItem -LiteralPath $injectorBuildDir -Recurse -File -Filter $name -ErrorAction SilentlyContinue | Select-Object -First 1)
                if ($hit.Count -gt 0) { [void]$found.Add($hit[0].FullName) }
            }
            Add-LogLine ('    cmake build exit: ' + $buildCode + ' | artifacts: ' + $found.Count + '/' + $wanted.Count)
            foreach ($f in $found) { Add-LogLine ('    artifact: ' + $f) }
            if ($buildCode -eq 0 -and $found.Count -eq $wanted.Count) {
                Add-Result -Name 'injector' -Status 'pass' -Code 0 -Detail ('built ' + ($found -join ', ')) -Gating $false
            } else {
                Add-Result -Name 'injector' -Status 'fail' -Code $buildCode -Detail ('cmake build exit ' + $buildCode + ', artifacts ' + $found.Count + '/' + $wanted.Count) -Gating $false
                Add-LogLine '    note: injector is non-gating, module remains the build gate'
            }
        }
    }

    # ------------------------------------------------------------------ summary
    Write-Step 'summary'
    foreach ($r in $results) {
        $kind = 'gate'
        if (-not $r.gating) { $kind = 'info' }
        Add-LogLine ('    {0,-10} {1,-8} {2,-5} {3}' -f $r.name, $r.status, $kind, $r.detail)
    }
    $gatingFailures = @($results | Where-Object { $_.gating -and $_.status -eq 'fail' })
    Add-LogLine ''
    if ($gatingFailures.Count -eq 0) {
        Add-LogLine 'BUILD OK'
        $nonGating = @($results | Where-Object { (-not $_.gating) -and $_.status -eq 'fail' })
        if ($nonGating.Count -gt 0) {
            Add-LogLine ('    warning: non-gating component failed: ' + (($nonGating | ForEach-Object { $_.name }) -join ', '))
        }
    } else {
        Add-LogLine 'BUILD FAILED'
    }
    Add-LogLine ('log: ' + $LogFile)
} catch {
    Add-LogLine ('FATAL: ' + $_.Exception.Message)
    $exitCode = 1
    if (-not ($results | Where-Object { $_.name -eq 'bootstrap' })) {
        Add-Result -Name 'bootstrap' -Status 'fail' -Code 1 -Detail $_.Exception.Message
    }
} finally {
    Save-PipelineLog
}

Write-Host ''
if ($exitCode -eq 0) {
    Write-Host ('BUILD OK  log: ' + $LogFile)
} else {
    Write-Host ('BUILD FAILED  log: ' + $LogFile)
}
exit $exitCode
