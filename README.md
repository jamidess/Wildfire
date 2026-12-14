# Wildfire (Beta)

**Wildfire** is an experimental, non-commercial, independent Third-Party Viewer forked from [Firestorm Viewer](https://www.firestormviewer.org), featuring a native Direct3D 12 rendering backend and optional NVIDIA DLSS / Streamline extensions for Windows x64.

> [!IMPORTANT]
> **Third-Party Viewer Notice:** This software is not provided or supported by Linden Lab, the makers of Second Life, nor by the Phoenix Firestorm Project. Wildfire is provided free of charge as an experimental beta. Firestorm and Linden Lab credits and license notices are retained for all upstream code.

## Download & Installation (Beta)

Pre-built Windows x64 beta packages are published under **GitHub Releases** (marked as *Pre-release*).

1. Download the latest `Wildfire-*-win64.zip` from the Releases page.
2. Extract the archive to a folder of your choice (e.g., `C:\Wildfire`).
3. Run `wildfire-bin.exe` from the extracted folder.

### Uninstallation & Profile Isolation
Wildfire uses completely isolated application directories, mutexes, logs, and LSL Bridge folders (`#Wildfire`), and never modifies Firestorm or official Second Life Viewer settings or installations.

Because beta builds are distributed as a portable archive without touching the Windows Registry or Program Files:
- Delete the extracted Wildfire folder to remove the application binaries.
- To remove all user settings, logs, and caches as well, delete Wildfire's isolated folders under `%APPDATA%\Wildfire_x64` / `%LOCALAPPDATA%\Wildfire_x64` (or `WildfireOS_x64` for OpenSim builds).

## Build from Source (Windows x64)

### Prerequisites
- Windows 10/11 (64-bit)
- Visual Studio 2022 (Desktop development with C++)
- CMake, Git, Python 3, and Linden Lab / Firestorm `autobuild` + `fs-build-variables`

### Configure & Build
```powershell
$env:AUTOBUILD_VARIABLES_FILE = "C:\path\to\fs-build-variables\variables"
.\build_firedodo.ps1 configure
.\build_firedodo.ps1 fastbuild
```

The viewer builds cleanly **without** proprietary NVIDIA SDKs (falling back to non-DLSS upscaling/CAS).

### Optional NVIDIA DLSS / Streamline & DirectX 12 Agility / DXC SDKs
Proprietary third-party SDK files (headers, static libraries, and runtime DLLs) are intentionally excluded from this source repository in compliance with their respective licenses. The viewer builds cleanly without them. If you want to build with native DLSS / Streamline or DXR 1.2 / Shader Model 6.9 / OMM support, download the official SDKs directly from NVIDIA and Microsoft and place them in:
- `third_party\NVIDIA-DLSS\v310.9.16\include\` (`nvsdk_ngx.h`, `nvsdk_ngx_defs.h`, `nvsdk_ngx_helpers.h`, `nvsdk_ngx_params.h`)
- `third_party\NVIDIA-DLSS\v310.9.16\` (`nvsdk_ngx_s.lib`, `nvngx_dlss.dll`, `nvngx_dlssd.dll`, `NVIDIA_DLSS_LICENSE.txt`)
- `third_party\NVIDIA-Streamline\v2.14.16\` (`include\`, `bin\x64\`)
- `third_party\DirectX-Agility-SDK\1.621.0\` (`build\native\include\`, `build\native\bin\x64\D3D12Core.dll`)
- `third_party\DirectX-Shader-Compiler\v1.10.2611\` (`bin\x64\dxcompiler.dll`, `dxil.dll`)

Then re-run `.\build_firedodo.ps1 configure` and `.\build_firedodo.ps1 fastbuild`.

Additional upstream Firestorm build notes are available in:
- [Windows](doc/building_windows.md)
- [macOS](doc/building_macos.md)
- [Linux](doc/building_linux.md)

## Licensing

- **Wildfire / Firestorm / Second Life Viewer source code:** Licensed under the **GNU Lesser General Public License v2.1 (LGPL-2.1)**. See [LICENSE](LICENSE) and [FIRESTORM-SOURCE_LICENSE_HEADER.txt](FIRESTORM-SOURCE_LICENSE_HEADER.txt).
- **Optional NVIDIA DLSS / NGX runtime binaries (in binary releases only):** Subject to the **NVIDIA RTX SDKs License** (`NVIDIA_DLSS_LICENSE.txt` included in binary releases). Not licensed under LGPL; isolated dynamically via `firedodo_ngx_d3d12_shim.dll`.
- **Optional NVIDIA Streamline runtime binaries (in binary releases only):** Subject to the NVIDIA Streamline **MIT License** (`NVIDIA_STREAMLINE_LICENSE.txt` included in binary releases).
- **Optional Microsoft DirectX 12 Agility SDK & DirectX Shader Compiler binaries (in binary releases only):** Subject to the Microsoft DirectX / DXC software license terms, LLVM Release License, and MIT License (license files included in binary releases).

## Channel & Policy Compliance

Wildfire follows Linden Lab's [Third-Party Viewer Policy](https://secondlife.com/corporate/third-party-viewers) and [Channel and Version Requirements](https://wiki.secondlife.com/wiki/Channel_and_Version_Requirements). Builds use a dedicated `Wildfire` channel and derive their build number automatically from source contents via `scripts/firedodo_source_id.py`.