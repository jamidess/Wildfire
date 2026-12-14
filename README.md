# Wildfire (Beta)

**Wildfire** is an experimental, non-commercial, independent Third-Party Viewer for Second Life and OpenSim forked from [Firestorm Viewer](https://www.firestormviewer.org), featuring a native Direct3D 12 rendering engine, optional hardware DirectX Raytracing (DXR) & Path Tracing, optional NVIDIA DLSS 4 / Streamline support, a local Personal Weather & Enhanced EEP Water system, and crowd/VRAM optimizations for Windows x64.

> [!IMPORTANT]
> **Third-Party Viewer Notice:** This software is not provided or supported by Linden Lab, the makers of Second Life, nor by the Phoenix Firestorm Project. Wildfire is provided free of charge as an experimental beta. Firestorm and Linden Lab credits and license notices are retained for all upstream code.

## Key Features

### Native Direct3D 12 Renderer & Modern Post-Processing
- **Native DirectX 12 Pipeline:** Native D3D12 swapchain and rendering backend with bindless descriptor management, GPU-driven culling and skinning, 3D clustered forward local lighting, and native UI compositing.
- **One-Click Graphics Presets:** Curated profiles under **Preferences → Graphics → Enhanced Graphics** (*Stock Parity*, *Club / High FPS*, *Balanced D3D12*, *Cinematic*, and *RTX Ultra*), with a clean user-friendly layout, a collapsible Advanced tuning panel, and an optional real-time **Performance Overlay (OSD)** (D3D12, DLSS, DXR, and VRAM telemetry).
- **Vendor-Agnostic Upscaling & AA:** Native D3D12 **TAA** and **TAAU** (50–100% internal render scale with Halton jitter and YCoCg variance clamping) for all DirectX 12 GPUs (NVIDIA, AMD, and Intel), plus **Variable Rate Shading (VRS Tier 2)** for extra headroom in dense scenes.
- **HDR10 Output (ST.2084 PQ):** Native 10-bit HDR10 display output with Auto (follow Windows HDR) or manual modes, plus configurable Paper White and Peak Nits calibration.
- **Camera Look & Film Grading:** Zero-overhead color and tone profiles (*SL-Faithful*, *AgX Filmic*, *Cinematic Club / Moody*, *Vivid Daylight*) with optional **Lens Vignette** and **Film Grain**.

### Lighting, Shadows, Reflections & Atmosphere
- **Filmic Soft Shadows & Contact Shadows:** Full-resolution screen-space sun shadow mask with 16-tap variable-penumbra **PCSS**, adjustable penumbra softness and cascade clarity, and depth-buffer **Screen-Space Contact Shadows** for fine detail (hair, clothing, furniture).
- **Global Illumination & Ambient Occlusion (All D3D12 GPUs):** **Intel XeGTAO** with bent normals, **Physically-Based Specular Occlusion**, **Specular Anti-Aliasing (Roughness AA)**, and **Screen-Space Global Illumination (SSGI)** with indirect diffuse and emissive/neon glow bounce.
- **Reflections & True 2D Planar Mirrors:** Hi-Z **Screen-Space Reflections (SSR)** with temporal stabilization and PBR metallic tinting, plus a single-pass **True 2D Planar Mirrors** pipeline replacing legacy 6-pass cubemap mirrors with full PBR patina and roughness support.
- **Volumetrics & Subsurface Scattering:** True 3D froxel **Volumetric Fog & Light Cones** (temporally reprojected with sun shafts and projector/spotlight shadow & gobo cones), **Volumetric Light Shafts (God Rays)**, **Dynamic Cloud Shadows**, **Lit Smoke & Dust Particles**, **Cinematic Eye Adaptation**, and **Subsurface Scattering (SSS)** for avatar skin and foliage.

### DirectX Raytracing (DXR) & Adaptive Path Tracing *(Experimental)*
- **DXR Ray-Traced Reflections & Sun Shadows:** Hardware ray-traced glossy PBR reflections and hardware sun shadow rays fused with 16-tap PCSS.
- **DXR Ray-Traced Local Lights (ReSTIR DI):** Spatiotemporal ReSTIR Direct Illumination tracing shadows and lighting from up to 128 local point lights, spotlights, and projectors—eliminating indoor light bleed through walls and floors.
- **DXR Indirect & Multi-Bounce GI:** 1-bounce and 2-bounce ray-traced indirect diffuse color bleeding backed by a world-space hash radiance cache.
- **Adaptive Path Tracing Tiers:** Choose between *Auto (Adaptive PT/RT)*—which runs Full Path Tracing where possible and cleanly transitions to Hybrid RT in crowded venues, during teleport warmup, or under VRAM pressure—or manually select *Hybrid (RT Only)*, *PT Direct*, or *PT Full*.
- **DXR 1.2 Opacity Micromaps (OMM):** Hardware-accelerated alpha-cutout ray tracing for foliage, trees, and fences on supported GPUs (safe automatic fallback on older hardware).

### Optional NVIDIA DLSS 4, Ray Reconstruction, Frame Generation & Reflex
- **NVIDIA DLSS 4 Super Resolution & DLAA:** Selectable *Quality*, *Balanced*, *Performance*, *Ultra Performance*, and *DLAA (100% Native)* modes with DLSS 4 Transformer neural model preset selection (*Auto K/M/L*, *J*, *K*, *L*, *M*).
- **NVIDIA DLSS 3.5 Ray Reconstruction (DLSS-RR):** AI denoising for ray-traced reflections and indirect lighting.
- **NVIDIA DLSS Frame Generation & Reflex:** Optical-flow frame generation on RTX 40/50-series GPUs via Streamline, plus **NVIDIA Reflex Low Latency** (*Enabled* and *Enabled + Boost*).

### Personal Weather System & Enhanced EEP Water *(Local Client Only)*
Accessible from **World → Environment → Personal Weather...**:
- **Three Environment Modes:** Keep standard *Shared Environment (EEP Default)*, enable *Enhanced EEP* (cloud shadows, atmospheric haze, and enhanced ocean waves on top of parcel/region EEP), or switch to *Personal Weather*.
- **12 Presets & Climate Profiles:** *Clear*, *Partly Cloudy*, *Overcast*, *Morning Fog*, *Drizzle*, *Rain*, *Storm*, *Thunderstorm*, *Sleet*, *Light Snow*, *Heavy Snow*, and *Blizzard*, plus *Nordic Coast*, *Temperate*, and *Alpine Winter* climate profiles.
- **Volumetric 3D Clouds & Height Fog:** Quarter-res volumetric 3D clouds synced with ground cloud shadows, volumetric sunbeams, and water reflections, paired with customizable height fog (including quick water-level and skybox camera-altitude presets).
- **GPU Rain, Snow, Roof Shelter & Surface Effects:** GPU-accelerated rain and a procedural LGPL 256×256 mipmapped snowflake atlas with rotation and bokeh, a smooth PCF **Roof Shelter Map** that blocks rain and snow indoors, dynamic **PBR Surface Wetness** (darkening, puddles, raindrop ripples), **Snow Cover** with micro-sparkle, and optional **Avatar Wetness & Snow Dusting** (own and other avatars outdoors).
- **3D Lightning, Thunder DSP & Weather Schedules:** 3D animated lightning bolts with Poisson cluster timing, directional sky flash, and 4-layer distance-delayed stereo thunder DSP, plus a local **Personal Weather Schedule Editor** supporting PC 24h Clock, Compressed Local Cycle, or Active EEP Day Cycle clocks with saveable schedules and built-in or Custom Random Pools.
- **Local Zones & Photo Timeline:** Placeable **Local Fog Banks**, approaching **Coastal Squall Fronts**, and a lockable **Photo Preview Timeline** to scrub deterministically across *Gathering → Precipitation → Drying* for photography.
- **Hybrid Procedural Weather Audio:** Built-in LGPL weather soundscape (rain, roof patter, wind, snow, and distance-delayed stereo thunder with indoor occlusion; supports custom local `.ogg`/`.wav` drop-ins).
- **Enhanced Region Water & Optics:** **3D Gerstner Ocean Waves** and geometric wave displacement with terrain damping, depth-driven **Shoreline & Breaker Foam** against terrain/docks/boats, **PBR Dielectric Water Surface** (Schlick Fresnel IOR 1.333), and **Underwater & Shoreline Caustics**.

### Crowd Performance, VRAM Budgeting & TPV Isolation
- **Crowd & Avatar Optimization:** Animated Proxy system and Split Crowd Regulator with 13-view hemisphere impostors and automatic near-avatar protection for smoother frame rates in busy clubs and events, while preserving full-rate Animesh animation.
- **VRAM & Streaming Efficiency:** Demand-driven bidirectional texture mip streaming, GPU BCn compression (BC1 opaque / BC7 ORM), unified VRAM margin management, and chunked static geometry compaction.
- **Region & Mainloop Stability:** O(1) region teardown, budgeted dead-object cleanup, mainloop/coroutine stall guards, and self-avatar animation safeguards.
- **Complete TPV Profile Isolation:** Dedicated `Wildfire` branding, channel (`Wildfire Beta`), login artwork, mutexes, LSL Bridge (`#Wildfire`), and isolated user/cache directories (`%APPDATA%\Wildfire_x64`, `%LOCALAPPDATA%\Wildfire_x64`)—Firestorm and official Second Life Viewer installations are never modified.

## Download & Installation (Beta)

Pre-built Windows x64 beta packages are published under **GitHub Releases** (marked as *Pre-release*), available as either a standard **Windows Installer** or a **Portable ZIP**:

### Option A: Windows Installer (Recommended)
1. Download `Wildfire-*-win64-Setup.exe` from the Releases page.
2. Run the installer and follow the setup wizard (installs cleanly into its own `Wildfire` folder with a standard Windows uninstaller under *Apps & Features*; never modifies Firestorm or official Second Life Viewer).
   *(Because beta builds are unsigned, Windows SmartScreen may show a warning—click **More info → Run anyway**.)*

### Option B: Portable Archive
1. Download `Wildfire-*-win64.zip` from the Releases page.
2. Extract the archive to a folder of your choice (e.g., `C:\Wildfire`).
3. Run `wildfire-bin.exe` from the extracted folder.

*(Both options require Windows 10/11 64-bit, a DirectX 12 capable GPU, and the standard Microsoft Visual C++ 2015–2022 x64 Redistributable.)*

### Uninstallation & Profile Isolation
- **Installer version:** Uninstall via Windows *Settings → Apps → Installed apps* (Wildfire), or run `uninst.exe` inside the installation directory.
- **Portable version:** Delete the extracted Wildfire folder.
- To also remove user settings, logs, and caches, delete Wildfire's isolated folders under `%APPDATA%\Wildfire_x64` / `%LOCALAPPDATA%\Wildfire_x64` (or `WildfireOS_x64` for OpenSim builds).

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

The viewer builds cleanly **without** proprietary NVIDIA or optional DirectX SDKs (falling back to native D3D12 TAA/TAAU and standard system DirectX 12 headers).

### Optional NVIDIA DLSS / Streamline & DirectX 12 Agility / DXC SDKs
Proprietary third-party SDK files (headers, static libraries, and runtime DLLs) are intentionally excluded from this source repository in compliance with their respective licenses. If you want to build with native DLSS / Streamline or DXR 1.2 / Shader Model 6.9 / OMM support, download the official SDKs directly from NVIDIA and Microsoft and place them in:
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
- **Upstream Viewer UI artwork & skins:** Second Life Viewer UI artwork is licensed under **Creative Commons Attribution-ShareAlike 3.0 (CC BY-SA 3.0)** (see [doc/LICENSE-logos.txt](doc/LICENSE-logos.txt)); bundled community skin, UI artist, and Glyphish icon attributions are retained in **Help → About Wildfire**. Second Life and Firestorm trademarks/logos are replaced with independent Wildfire branding.
- **Optional NVIDIA DLSS / NGX runtime binaries (in binary releases only):** Subject to the **NVIDIA RTX SDKs License** (`NVIDIA_DLSS_LICENSE.txt` included in binary releases). Not licensed under LGPL; isolated dynamically via `firedodo_ngx_d3d12_shim.dll`.
- **Optional NVIDIA Streamline runtime binaries (in binary releases only):** Subject to the NVIDIA Streamline **MIT License** (`NVIDIA_STREAMLINE_LICENSE.txt` included in binary releases).
- **Optional Microsoft DirectX 12 Agility SDK & DirectX Shader Compiler binaries (in binary releases only):** Subject to the Microsoft DirectX / DXC software license terms, LLVM Release License, and MIT License (license files included in binary releases).

## Channel & Policy Compliance

Wildfire follows Linden Lab's [Third-Party Viewer Policy](https://secondlife.com/corporate/third-party-viewers) and [Channel and Version Requirements](https://wiki.secondlife.com/wiki/Channel_and_Version_Requirements). Builds use a dedicated `Wildfire` channel and derive their build number automatically from source contents via `scripts/firedodo_source_id.py`.