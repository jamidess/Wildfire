<#
.SYNOPSIS
    Firedodo Build & Environment Script
.DESCRIPTION
    Sets up the build environment for Firedodo (Firestorm Beta 7.2.5 with DLSS/TensorRT extensions)
    and allows building or opening the Visual Studio 2022 solution.
#>
param (
    [Parameter(Position=0)]
    [ValidateSet('build', 'fastbuild', 'rebuild', 'sync', 'run', 'configure', 'open', 'clean', 'test', 'test-native-dlss', 'test-native-scene-queue', 'test-native-ngx-shim')]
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
$dlssRuntimeDir = Join-Path $rootDir "third_party\NVIDIA-DLSS\v310.9.1"
$dlssRuntimeDll = Join-Path $dlssRuntimeDir "nvngx_dlss.dll"
$dlssRuntimeLicense = Join-Path $dlssRuntimeDir "NVIDIA_DLSS_LICENSE.txt"

function Sync-NvidiaDLSSRuntime {
    if ((Test-Path $dlssRuntimeDll) -and (Test-Path $dlssRuntimeLicense)) {
        Copy-Item -LiteralPath $dlssRuntimeDll -Destination (Join-Path $releaseDir "nvngx_dlss.dll") -Force
        Copy-Item -LiteralPath $dlssRuntimeLicense -Destination (Join-Path $releaseDir "NVIDIA_DLSS_LICENSE.txt") -Force
        Write-Host "Staged NVIDIA DLSS Super Resolution runtime (v310.9.1)." -ForegroundColor Green
    }
    else {
        Write-Warning "NVIDIA DLSS runtime is not installed at $dlssRuntimeDir; public DLSS will use CAS fallback."
    }
}

function Sync-DirectXAgilityAndDxcRuntime {
    $agilityBin = Join-Path $rootDir "third_party\DirectX-Agility-SDK\1.621.0\build\native\bin\x64"
    if (Test-Path (Join-Path $agilityBin "D3D12Core.dll")) {
        $d3d12Out = Join-Path $releaseDir "D3D12"
        New-Item -ItemType Directory -Force -Path $d3d12Out | Out-Null
        Copy-Item -LiteralPath (Join-Path $agilityBin "D3D12Core.dll") -Destination (Join-Path $d3d12Out "D3D12Core.dll") -Force
        if (Test-Path (Join-Path $agilityBin "d3d12SDKLayers.dll")) {
            Copy-Item -LiteralPath (Join-Path $agilityBin "d3d12SDKLayers.dll") -Destination (Join-Path $d3d12Out "d3d12SDKLayers.dll") -Force
        }
        Write-Host "Staged DirectX 12 Agility SDK 1.621.0 runtime (D3D12\D3D12Core.dll)." -ForegroundColor Green
    }
    $dxcBin = Join-Path $rootDir "third_party\DirectX-Shader-Compiler\v1.10.2611\bin\x64"
    if ((Test-Path (Join-Path $dxcBin "dxcompiler.dll")) -and (Test-Path (Join-Path $dxcBin "dxil.dll"))) {
        Copy-Item -LiteralPath (Join-Path $dxcBin "dxcompiler.dll") -Destination (Join-Path $releaseDir "dxcompiler.dll") -Force
        Copy-Item -LiteralPath (Join-Path $dxcBin "dxil.dll") -Destination (Join-Path $releaseDir "dxil.dll") -Force
        Write-Host "Staged retail DXC v1.10.2611 (dxcompiler.dll + dxil.dll) for SM 6.9/6.10." -ForegroundColor Green
    }
}

# Keep MSBuild and the compiler toolset from the same Visual Studio instance.
# The generated solution may contain paths from the Community installation; using
# Build Tools MSBuild against it mixes CRT headers from two installations.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = $null
$vsInstall = $null
if (Test-Path $vswhere) {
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
        Sync-NvidiaDLSSRuntime
        Sync-DirectXAgilityAndDxcRuntime
        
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
    'test-native-dlss' {
        # Opt-in: requires NVIDIA hardware and the staged public DLSS runtime.
        Set-Location $rootDir
        $nativeSdk = Join-Path $dlssRuntimeDir 'nvsdk_ngx_s.lib'
        if (-not (Test-Path -LiteralPath $nativeSdk)) { throw 'Run scripts\fetch_native_dlss_sdk.ps1 first.' }
        if ((Get-FileHash -LiteralPath $nativeSdk -Algorithm SHA256).Hash -ne '4E5D355086D2BC11E1A0842457D2519EA528EE1F3E112C45679A84960C07DFF3') {
            throw 'Native DLSS SDK hash mismatch; refusing to link.'
        }
        $nativeCmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /MT /std:c++17 /W4 /WX /I third_party\NVIDIA-DLSS\v310.9.1\include indra\newview\tests\firedodo_native_dlss_test.cpp /Fo:build-vc170-64\native-dlss-test.obj /Fe:build-vc170-64\native-dlss-test.exe /link third_party\NVIDIA-DLSS\v310.9.1\nvsdk_ngx_s.lib d3d12.lib dxgi.lib d3dcompiler.lib advapi32.lib && build-vc170-64\native-dlss-test.exe' -f $vsDevCmd
        cmd /c $nativeCmd
        if ($LASTEXITCODE -ne 0) { throw "Native public DLSS test failed with exit code $LASTEXITCODE" }
    }
    'test-native-scene-queue' {
        # Focused public-D3D12 test: warm one NGX owner, then reuse it for the
        # Submission-backed whole-scene queue. Destructive session/fault tests
        # remain in test-native-dlss and are intentionally not repeated here.
        Set-Location $rootDir
        $nativeSdk = Join-Path $dlssRuntimeDir 'nvsdk_ngx_s.lib'
        if (-not (Test-Path -LiteralPath $nativeSdk)) { throw 'Run scripts\fetch_native_dlss_sdk.ps1 first.' }
        if ((Get-FileHash -LiteralPath $nativeSdk -Algorithm SHA256).Hash -ne '4E5D355086D2BC11E1A0842457D2519EA528EE1F3E112C45679A84960C07DFF3') {
            throw 'Native DLSS SDK hash mismatch; refusing to link.'
        }
        $nativeCmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /MT /std:c++17 /W4 /WX /I third_party\NVIDIA-DLSS\v310.9.1\include indra\newview\tests\firedodo_native_dlss_test.cpp /Fo:build-vc170-64\native-dlss-test.obj /Fe:build-vc170-64\native-dlss-test.exe /link third_party\NVIDIA-DLSS\v310.9.1\nvsdk_ngx_s.lib d3d12.lib dxgi.lib d3dcompiler.lib advapi32.lib && build-vc170-64\native-dlss-test.exe --test-queue' -f $vsDevCmd
        cmd /c $nativeCmd
        if ($LASTEXITCODE -ne 0) { throw "Native scene queue test failed with exit code $LASTEXITCODE" }
    }
    'test-native-ngx-shim' {
        # Certify the real /MD viewer ABI across the isolated /MT SDK wrapper.
        Set-Location $rootDir
        $nativeSdk = Join-Path $dlssRuntimeDir 'nvsdk_ngx_s.lib'
        if (-not (Test-Path -LiteralPath $nativeSdk)) { throw 'Run scripts\fetch_native_dlss_sdk.ps1 first.' }
        if ((Get-FileHash -LiteralPath $nativeSdk -Algorithm SHA256).Hash -ne '4E5D355086D2BC11E1A0842457D2519EA528EE1F3E112C45679A84960C07DFF3') {
            throw 'Native DLSS SDK hash mismatch; refusing to link.'
        }
        Invoke-FiredodoMSBuild /t:firedodo_ngx_d3d12_shim "/m:1 /v:minimal"
        if ($LASTEXITCODE -ne 0) { throw "Native NGX shim build failed with exit code $LASTEXITCODE" }
        $shimCmd = 'call "{0}" -arch=x64 -host_arch=x64 >nul && cl /nologo /EHsc /MD /std:c++17 /W4 /WX /I third_party\NVIDIA-DLSS\v310.9.1\include indra\newview\tests\firedodo_ngx_dynamic_test.cpp /Fo:build-vc170-64\ngx-dynamic-test.obj /Fe:build-vc170-64\ngx-dynamic-test.exe /link d3d12.lib dxgi.lib && build-vc170-64\ngx-dynamic-test.exe' -f $vsDevCmd
        & cmd.exe /d /s /c $shimCmd
        if ($LASTEXITCODE -ne 0) { throw "Native NGX shim certificate failed with exit code $LASTEXITCODE" }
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
