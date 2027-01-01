<#
.SYNOPSIS
    Wildfire Build & Environment Script
.DESCRIPTION
    Sets up the build environment for Wildfire (native Direct3D 12 viewer forked from Firestorm)
    and allows building or opening the Visual Studio 2022 solution.
#>
# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param (
    [Parameter(Position=0)]
    [ValidateSet('build', 'fastbuild', 'rebuild', 'sync', 'run', 'configure', 'open', 'clean', 'test')]
    [string]$Action = 'fastbuild',
    [string]$Config = 'Release',
    [ValidateRange(1,32)]
    [int]$CompileJobs = 4,
    [ValidatePattern('^[A-Za-z0-9_-]+$')]
    [string]$Channel = 'Beta'
)

$ErrorActionPreference = 'Stop'
$rootDir = $PSScriptRoot

# Set required environment variables
$env:AUTOBUILD_VSVER = "170"
if (-not $env:AUTOBUILD_VARIABLES_FILE) {
    $defaultVars = Join-Path (Split-Path $rootDir -Parent) "fs-build-variables\variables"
    if (Test-Path -LiteralPath $defaultVars) {
        $env:AUTOBUILD_VARIABLES_FILE = $defaultVars
    }
    else {
        Write-Warning "AUTOBUILD_VARIABLES_FILE is not set. Set `$env:AUTOBUILD_VARIABLES_FILE to your local fs-build-variables\variables file before running configure/build."
    }
}
$env:PATH = "C:\Program Files\Git\usr\bin;C:\Program Files\CMake\bin;" + $env:PATH

$buildDir = Join-Path $rootDir "build-vc170-64"
$solutionFile = Join-Path $buildDir "Firestorm.sln"
$releaseDir = Join-Path $buildDir "newview\Release"
$exeFile = Join-Path $releaseDir "wildfire-bin.exe"

function Sync-DirectXAgilityAndDxcRuntime {
    $agilityBin = Join-Path $rootDir "third_party\DirectX-Agility-SDK\1.621.0\build\native\bin\x64"
    if (Test-Path (Join-Path $agilityBin "D3D12Core.dll")) {
        $d3d12Out = Join-Path $releaseDir "D3D12"
        New-Item -ItemType Directory -Force -Path $d3d12Out | Out-Null
        Copy-Item -LiteralPath (Join-Path $agilityBin "D3D12Core.dll") -Destination (Join-Path $d3d12Out "D3D12Core.dll") -Force
        Write-Host "Staged DirectX 12 Agility SDK 1.621.0 runtime (D3D12\D3D12Core.dll)." -ForegroundColor Green
    }
    $dxcBin = Join-Path $rootDir "third_party\DirectX-Shader-Compiler\v1.10.2611\bin\x64"
    if ((Test-Path (Join-Path $dxcBin "dxcompiler.dll")) -and (Test-Path (Join-Path $dxcBin "dxil.dll"))) {
        Copy-Item -LiteralPath (Join-Path $dxcBin "dxcompiler.dll") -Destination (Join-Path $releaseDir "dxcompiler.dll") -Force
        Copy-Item -LiteralPath (Join-Path $dxcBin "dxil.dll") -Destination (Join-Path $releaseDir "dxil.dll") -Force
        Write-Host "Staged retail DXC v1.10.2611 (dxcompiler.dll + dxil.dll) for SM 6.9/6.10." -ForegroundColor Green
    }
    $ffxRoot = Join-Path $rootDir "third_party\AMD-FidelityFX\v2.4.0"
    $ffxBin = Join-Path $ffxRoot "bin\x64"
    if (Test-Path (Join-Path $ffxBin "amd_fidelityfx_loader_dx12.dll")) {
        foreach ($dll in @("amd_fidelityfx_loader_dx12.dll", "amd_fidelityfx_upscaler_dx12.dll", "amd_fidelityfx_framegeneration_dx12.dll")) {
            $srcDll = Join-Path $ffxBin $dll
            if (Test-Path $srcDll) {
                Copy-Item -LiteralPath $srcDll -Destination (Join-Path $releaseDir $dll) -Force
            }
        }
        $ffxLic = Join-Path $ffxRoot "AMD_FIDELITYFX_BINARY_LICENSE.txt"
        if (Test-Path $ffxLic) {
            Copy-Item -LiteralPath $ffxLic -Destination (Join-Path $releaseDir "AMD_FIDELITYFX_BINARY_LICENSE.txt") -Force
        }
        Write-Host "Staged AMD FidelityFX v2.4.0 (AMD FSR) DX12 runtime DLLs and MIT license." -ForegroundColor Green
    }

    # Sync About Wildfire credits & license files into Release so fastbuild matches packaged builds.
    $appSettingsDst = Join-Path $releaseDir "app_settings"
    if (Test-Path $appSettingsDst) {
        $pkgInfoSrc = Join-Path $rootDir "build-vc170-64\newview\packages-info.txt"
        if (Test-Path $pkgInfoSrc) {
            Copy-Item -LiteralPath $pkgInfoSrc -Destination (Join-Path $appSettingsDst "packages-info.txt") -Force
        }
        $contribSrc = Join-Path $rootDir "doc\contributions.txt"
        if (Test-Path $contribSrc) {
            $rawLines = Get-Content -LiteralPath $contribSrc -Encoding UTF8
            $pastHeader = $false
            $names = New-Object System.Collections.Generic.List[string]
            foreach ($line in $rawLines) {
                if (-not $pastHeader) {
                    if ($line -match '^\s*$') { $pastHeader = $true }
                    continue
                }
                if ($line -match '^\S') {
                    $names.Add($line.TrimEnd())
                }
            }
            if ($names.Count -gt 0) {
                $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
                [System.IO.File]::WriteAllText((Join-Path $appSettingsDst "contributors.txt"), ($names -join ", "), $utf8NoBom)
            }
        }
    }
    $licWinSrc = Join-Path $rootDir "indra\newview\licenses-win32.txt"
    if (Test-Path $licWinSrc) {
        Copy-Item -LiteralPath $licWinSrc -Destination (Join-Path $releaseDir "licenses.txt") -Force
    }
}

# Keep MSBuild and the compiler toolset from the same Visual Studio instance
# that generated CMakeCache.txt; otherwise Community and Build Tools headers mix.
$msbuild = $null
$vsInstall = $null
$cmakeCache = Join-Path $buildDir "CMakeCache.txt"
if (Test-Path -LiteralPath $cmakeCache) {
    $genLine = Select-String -LiteralPath $cmakeCache -Pattern '^CMAKE_GENERATOR_INSTANCE:INTERNAL=(.+)$' | Select-Object -First 1
    if ($genLine) {
        $genPath = $genLine.Matches[0].Groups[1].Value.Trim() -replace '/', '\'
        $genMsbuild = Join-Path $genPath "MSBuild\Current\Bin\amd64\MSBuild.exe"
        if (Test-Path -LiteralPath $genMsbuild) {
            $msbuild = $genMsbuild
            $vsInstall = $genPath
        }
    }
}
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not $msbuild -and (Test-Path $vswhere)) {
    $community = & $vswhere -latest -products Microsoft.VisualStudio.Product.Community -requires Microsoft.Component.MSBuild -property installationPath
    if ($community) {
        $candidate = Join-Path $community "MSBuild\Current\Bin\amd64\MSBuild.exe"
        if (Test-Path $candidate) {
            $msbuild = $candidate
            $vsInstall = $community
        }
    }
}
if (-not $msbuild) {
    $msbuild = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe"
    $vsInstall = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
}
if (-not (Test-Path $msbuild)) {
    throw "Could not find a Visual Studio 2022 MSBuild installation."
}
$vsDevCmd = Join-Path $vsInstall "Common7\Tools\VsDevCmd.bat"

function Invoke-FiredodoMSBuild {
    param([string]$Target, [string]$Options)

    # A developer shell from another Visual Studio instance can leak its CRT
    # include paths into the child process. Clear all toolchain-specific state
    # before initializing the selected instance, or MSVC mixes headers from
    # Community and Build Tools and redefines setjmp/exception structures.
    if (Test-Path $vsDevCmd) {
        $command = 'set "INCLUDE=" && set "LIB=" && set "LIBPATH=" && set "VCINSTALLDIR=" && set "VCToolsInstallDir=" && set "VSINSTALLDIR=" && set "DevEnvDir=" && call "{0}" -arch=x64 -host_arch=x64 >nul && "{1}" "{2}" {3} {4} /p:Configuration={5} /p:Platform=x64' -f $vsDevCmd, $msbuild, $solutionFile, $Target, $Options, $Config
        & cmd.exe /d /s /c $command
    }
    else {
        & $msbuild $solutionFile $Target "/p:Configuration=$Config" /p:Platform=x64 $Options
    }
}

switch ($Action) {
    'configure' {
        Write-Host "Configuring Wildfire (CMake & Autobuild, channel: Wildfire $Channel)..." -ForegroundColor Cyan
        cmd.exe /c "set ""PATH=C:\Program Files\Git\usr\bin;C:\Program Files\CMake\bin;%PATH%"" && set ""AUTOBUILD_VSVER=170"" && autobuild configure -A 64 -c ReleaseFS_open -- -DLL_TESTS:BOOL=FALSE --chan $Channel"
        if ($LASTEXITCODE -ne 0) { throw "Wildfire configure failed with exit code $LASTEXITCODE" }
    }
    'open' {
        if (-not (Test-Path $solutionFile)) {
            Write-Warning "Solution file not found. Running configure first..."
            & $PSCommandPath -Action configure
        }
        Write-Host "Opening Firestorm.sln in Visual Studio 2022..." -ForegroundColor Green
        Start-Process $solutionFile
    }
    'fastbuild' {
        if (-not (Test-Path $solutionFile)) {
            Write-Warning "Solution file not found. Running configure first..."
            & $PSCommandPath -Action configure
        }
        Write-Host "Fast-building wildfire-bin target ($Config | x64)..." -ForegroundColor Green
        Invoke-FiredodoMSBuild /t:wildfire-bin "/m:1 /p:CL_MPCount=$CompileJobs /v:minimal"
        if ($LASTEXITCODE -eq 0) {
            Write-Host "Build succeeded! Syncing app_settings and skins..." -ForegroundColor Green
            & $PSCommandPath -Action sync
        }
        else {
            throw "Wildfire build failed with exit code $LASTEXITCODE"
        }
    }
    'rebuild' {
        if (-not (Test-Path $solutionFile)) {
            Write-Warning "Solution file not found. Running configure first..."
            & $PSCommandPath -Action configure
        }
        Write-Host "Rebuilding Firestorm from generated artifacts ($Config | x64)..." -ForegroundColor Green
        # Rebuilds are used to eliminate stale PCH/toolset artifacts; keep the
        # output focused on errors so the actual first compiler failure remains visible.
        Invoke-FiredodoMSBuild /t:Rebuild "/m:1 /v:minimal /clp:ErrorsOnly"
        if ($LASTEXITCODE -eq 0) {
            Write-Host "Rebuild succeeded! Syncing app_settings and skins..." -ForegroundColor Green
            & $PSCommandPath -Action sync
        }
    }
    'sync' {
        Write-Host "Syncing app_settings, skins, fonts, character, fs_resources, res to Release folder..." -ForegroundColor Cyan
        robocopy (Join-Path $rootDir "indra\newview\app_settings") (Join-Path $releaseDir "app_settings") /E /NP /NFL /NDL | Out-Null
        robocopy (Join-Path $rootDir "indra\newview\skins") (Join-Path $releaseDir "skins") /E /NP /NFL /NDL | Out-Null
        robocopy (Join-Path $rootDir "indra\newview\fonts") (Join-Path $releaseDir "fonts") /E /XO /NP /NFL /NDL | Out-Null
        robocopy (Join-Path $rootDir "indra\newview\character") (Join-Path $releaseDir "character") /E /XO /NP /NFL /NDL | Out-Null
        robocopy (Join-Path $rootDir "indra\newview\fs_resources") (Join-Path $releaseDir "fs_resources") /E /XO /NP /NFL /NDL | Out-Null
        robocopy (Join-Path $rootDir "indra\newview\res") (Join-Path $releaseDir "res") /E /XO /NP /NFL /NDL | Out-Null
        Sync-DirectXAgilityAndDxcRuntime
        # Clean out any legacy NVIDIA DLLs or D3D12 debug layer left from earlier builds (BYO-DLL architecture).
        foreach ($stale in @(
            'nvngx_dlss.dll', 'nvngx_dlssd.dll', 'nvngx_dlssg.dll',
            'firedodo_ngx_d3d12_shim.dll', 'firedodo_ngx_d3d12_shim.pdb',
            'sl.interposer.dll', 'sl.common.dll', 'sl.dlss.dll', 'sl.dlss_d.dll',
            'sl.dlss_g.dll', 'sl.reflex.dll', 'sl.pcl.dll',
            'NVIDIA_DLSS_LICENSE.txt', 'NVIDIA_STREAMLINE_LICENSE.txt',
            'D3D12\d3d12SDKLayers.dll'
        )) {
            $stalePath = Join-Path $releaseDir $stale
            if (Test-Path -LiteralPath $stalePath) {
                Remove-Item -LiteralPath $stalePath -Force -ErrorAction SilentlyContinue
            }
        }
        
        # Clear cached shader binaries to ensure new GLSL shaders compile live
        $cachePath = "$env:LOCALAPPDATA\WildfireOS_x64\shader_cache"
        if (Test-Path $cachePath) {
            Remove-Item (Join-Path $cachePath "*.shaderbin") -Force -ErrorAction SilentlyContinue
            Write-Host "Cleared OpenGL shader binary cache ($cachePath)" -ForegroundColor Yellow
        }
        Write-Host "Sync complete!" -ForegroundColor Green
    }
    'run' {
        if (-not (Test-Path $exeFile)) {
            Write-Error "Executable not found at $exeFile. Run build first."
        }
        Write-Host "Starting Wildfire ($exeFile) with --multiple..." -ForegroundColor Magenta
        Start-Process -FilePath $exeFile -WorkingDirectory $releaseDir -ArgumentList "--multiple"
    }
    'build' {
        if (-not (Test-Path $solutionFile)) {
            Write-Warning "Solution file not found. Running configure first..."
            & $PSCommandPath -Action configure
        }
        Write-Host "Building Wildfire ($Config | x64)..." -ForegroundColor Green
        cmd.exe /c "set ""PATH=C:\Program Files\Git\usr\bin;C:\Program Files\CMake\bin;%PATH%"" && set ""AUTOBUILD_VSVER=170"" && autobuild build -A 64 -c ReleaseFS_open --no-configure"
        if ($LASTEXITCODE -eq 0) {
            & $PSCommandPath -Action sync
        }
    }
    'clean' {
        Write-Host "Cleaning build directory..." -ForegroundColor Yellow
        if (Test-Path $buildDir) {
            Remove-Item -Recurse -Force $buildDir
            Write-Host "Cleaned $buildDir" -ForegroundColor Green
        }
    }
    'test' {
        Write-Host "Running Firedodo Offline Test Harness..." -ForegroundColor Cyan
        if (-not (Test-Path $buildDir)) {
            New-Item -ItemType Directory -Path $buildDir | Out-Null
        }

        # Build and run Layer 1: Logic Tests
        Write-Host ">>> Compiling and running Layer 1: Logic Tests..." -ForegroundColor Yellow
        $l1Cmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /std:c++17 /W4 /WX /I indra\newview /I build-vc170-64\packages\include indra\newview\tests\firedodo_bridge_logic_test.cpp /Fo:build-vc170-64\bridge-logic-test.obj /Fe:build-vc170-64\bridge-logic-test.exe && build-vc170-64\bridge-logic-test.exe' -f $vsDevCmd
        & cmd.exe /d /s /c $l1Cmd
        if ($LASTEXITCODE -ne 0) {
            throw "Layer 1 Logic Tests failed with exit code $LASTEXITCODE"
        }

        # Build and run Layer 1b: G-Buffer Reference Test
        Write-Host ">>> Compiling and running Layer 1b: G-Buffer Reference Test..." -ForegroundColor Yellow
        $l1bCmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /std:c++17 /W4 /WX indra\newview\tests\firedodo_gbuffer_reference_test.cpp /Fo:build-vc170-64\gbuffer-reference-test.obj /Fe:build-vc170-64\gbuffer-reference-test.exe && build-vc170-64\gbuffer-reference-test.exe' -f $vsDevCmd
        & cmd.exe /d /s /c $l1bCmd
        if ($LASTEXITCODE -ne 0) {
            throw "Layer 1b G-Buffer Reference Test failed with exit code $LASTEXITCODE"
        }

        # Build and run Layer 2: Headless D3D12 GPU Integration Tests
        Write-Host ">>> Compiling and running Layer 2: Headless D3D12 GPU Tests..." -ForegroundColor Yellow
        $l2Cmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /std:c++17 /W4 /WX /I build-vc170-64\packages\include indra\newview\tests\firedodo_d3d12_harness_test.cpp /Fo:build-vc170-64\d3d12-harness-test.obj /Fe:build-vc170-64\d3d12-harness-test.exe /link d3d12.lib dxgi.lib d3d11.lib d3dcompiler.lib && build-vc170-64\d3d12-harness-test.exe' -f $vsDevCmd
        & cmd.exe /d /s /c $l2Cmd
        if ($LASTEXITCODE -ne 0) {
            throw "Layer 2 Headless D3D12 Tests failed with exit code $LASTEXITCODE"
        }

        Write-Host ">>> Compiling and running Layer 3: Hidden OpenGL Viewport Regression..." -ForegroundColor Yellow
        $l3Cmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /std:c++17 /W4 /WX indra\newview\tests\firedodo_gl_viewport_test.cpp /Fo:build-vc170-64\gl-viewport-test.obj /Fe:build-vc170-64\gl-viewport-test.exe /link opengl32.lib gdi32.lib user32.lib && build-vc170-64\gl-viewport-test.exe' -f $vsDevCmd
        & cmd.exe /d /s /c $l3Cmd
        if ($LASTEXITCODE -ne 0) {
            throw "Layer 3 OpenGL Viewport Regression failed with exit code $LASTEXITCODE"
        }

        Write-Host ">>> Compiling and running Layer 4: Mixed D3D12/OpenGL Image Regression..." -ForegroundColor Yellow
        $l4Cmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /std:c++17 /W4 /WX /DFIREDODO_MIXED_IMAGE_TEST /I build-vc170-64\packages\include indra\newview\tests\firedodo_d3d12_harness_test.cpp /Fo:build-vc170-64\mixed-image-test.obj /Fe:build-vc170-64\mixed-image-test.exe /link d3d12.lib dxgi.lib d3d11.lib d3dcompiler.lib opengl32.lib gdi32.lib user32.lib && build-vc170-64\mixed-image-test.exe' -f $vsDevCmd
        & cmd.exe /d /s /c $l4Cmd
        if ($LASTEXITCODE -ne 0) {
            throw "Layer 4 Mixed Image Regression failed with exit code $LASTEXITCODE"
        }

        Write-Host "`nAll offline tests PASSED successfully!" -ForegroundColor Green
    }
}
