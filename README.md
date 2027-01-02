# Wildfire (Beta)

**Wildfire** is an experimental, non-commercial, independent Third-Party Viewer for Second Life and OpenSimulator forked from [Firestorm Viewer](https://www.firestormviewer.org), featuring a native Direct3D 12 rendering engine, experimental hardware DirectX Raytracing (DXR) & Path Tracing, a local Personal Weather & Enhanced EEP Water system, and crowd/VRAM optimizations for Windows x64.

*Source revision: `957730e109`*

> [!IMPORTANT]
> **Third-Party Viewer & Support Notice:** This software is not provided, endorsed, or supported by Linden Lab (makers of Second Life) or The Phoenix Firestorm Project, Inc. Wildfire is provided free of charge as an experimental beta. All bug reports and support questions are handled on a best-effort community basis via [GitHub Issues](https://github.com/jamidess/Wildfire/issues). Please do **not** report Wildfire issues to Linden Lab or Firestorm.

## Privacy Policy

Wildfire collects **zero telemetry** and never sends automatic crash reports or analytics to Wildfire or Firestorm servers. Read the complete [Privacy Policy](PRIVACY.md) before installing.

## System Requirements

- **Operating System:** 64-bit Windows 10 (version 1909 / build 18363 or newer) or Windows 11.
- **Graphics Card:** Direct3D 12 capable GPU (Feature Level 12_0+; hardware DXR Tier 1.1+ optional for ray tracing).
- **Runtime Libraries:** Required Microsoft Visual C++ Runtime, DirectX 12 Agility SDK, and DirectX Shader Compiler DLLs are bundled with both the installer and the portable ZIP.

## Known Limitations & Build Variant

- **OpenSim variant without Havok:** Beta builds are compiled with OpenSimulator support (`WildfireOSBeta.exe`) and **without** proprietary Havok physics libraries. Havok-specific features (such as mesh convex decomposition and pathfinding navmesh visualization) are unavailable.
- **Direct3D 12 only (no OpenGL fallback):** Wildfire renders exclusively via Direct3D 12. Environments without hardware Direct3D 12 acceleration (such as virtual machines or Remote Desktop sessions without GPU passthrough) are not supported.
- **Third-party social integrations disabled:** Legacy Flickr, Primfeed, and Discord Rich Presence integrations are disabled.
- **Unsigned beta builds:** Windows SmartScreen may display a warning on first run.
- **Experimental DXR & Path Tracing:** Hardware ray tracing and adaptive path tracing are experimental and require an RTX/DXR GPU with sufficient VRAM.

## Key Features

### Native Direct3D 12 Renderer & Modern Post-Processing
- **Native DirectX 12 Pipeline:** Native D3D12 swapchain and rendering backend with bindless descriptor management, GPU-driven culling and skinning, 3D clustered forward local lighting, and native UI compositing.
- **One-Click Graphics Presets:** Curated profiles under **Preferences → Graphics → Enhanced Graphics** (*Stock Parity*, *Club / High FPS*, *Balanced D3D12*, *Cinematic*, and *Ray Tracing Ultra*), plus a collapsible Advanced panel and optional real-time **Performance Overlay (OSD)**.
- **Vendor-Agnostic Anti-Aliasing, Upscaling & Frame Generation:** Built-in **SMAA** (default), **TAA**, **TAAU** (50–100% internal render scale with Halton jitter and YCoCg variance clamping), and **AMD FSR Upscaling & Frame Generation** for all DirectX 12 GPUs (NVIDIA, AMD, and Intel), plus **Variable Rate Shading (VRS Tier 2)**.
- **HDR10 Output (ST.2084 PQ):** Native 10-bit HDR10 display output with Auto (follow Windows HDR) or manual modes, plus Paper White and Peak Nits calibration.
- **Camera Look, 3D LUTs & Film Grading:** *SL-Faithful*, *AgX Filmic*, *Cinematic Club / Moody*, and *Vivid Daylight* profiles, built-in 3D `.cube` color grading LUTs, optional **Lens Vignette** and **Film Grain**, plus **Soft Particles** and **Smooth LOD Crossfades**.
- **Optional Native Wildfire Login Screen & Faster Startup/Exit:** Opt-in Wildfire login screen with animated looping fire film (with preserved C2PA provenance metadata and pause/play toggle), multi-grid SLURL support, background shader warmup behind the login screen, ~10× faster pipeline key generation, and non-blocking exit.

### Lighting, Shadows, Reflections & Atmosphere
- **Filmic Soft Shadows & Contact Shadows:** Full-resolution screen-space sun shadow mask with 16-tap variable-penumbra **PCSS** and depth-buffer **Screen-Space Contact Shadows**.
- **Global Illumination & Ambient Occlusion (All D3D12 GPUs):** **Intel XeGTAO** with bent normals, **Physically-Based Specular Occlusion**, **Specular Anti-Aliasing**, and **Screen-Space Global Illumination (SSGI)**.
- **Reflections & True 2D Planar Mirrors:** Hi-Z **Screen-Space Reflections (SSR)** with temporal stabilization and single-pass **True 2D Planar Mirrors**.
- **Volumetrics & Subsurface Scattering:** True 3D froxel **Volumetric Fog & Light Cones**, **Volumetric Light Shafts**, **Dynamic Cloud Shadows**, **Lit Smoke & Dust Particles**, **Cinematic Eye Adaptation**, and **Subsurface Scattering (SSS)**.

### Experimental DirectX Raytracing (DXR) & Adaptive Path Tracing
- **DXR Ray-Traced Reflections, Water, Sky & Sun Shadows:** Hardware ray-traced glossy PBR reflections (including real sky and flexi prims), half-res hardware DXR water reflections with exact delta composite, and stabilized moving-avatar & sun shadow rays fused with 16-tap PCSS.
- **DXR Ray-Traced Local Lights (ReSTIR DI):** Spatiotemporal ReSTIR Direct Illumination with 512 clustered 16×9×24 lights, emissive area-light proxies (glTF + legacy SL glow), and dark-club / room-light contrast calibration, tracing shadows and lighting from local point lights, spotlights, and projectors.
- **DXR Indirect GI, ReSTIR GI, Neural Radiance Cache & Rigged OIT:** Multi-bounce ray-traced indirect diffuse lighting backed by a real-time SM 6.6 FP16 **Neural Radiance Cache (NRC)**, **ReSTIR GI** with spatial caching, spherical-cap VNDF, multi-scatter GGX, and exact SM 6.6 rigged **Per-Pixel Linked-List (PPLL) OIT** (for rigged alpha layers, make-up, hair, flexi prims, and refractive glass), plus realistic wet-eye cornea, separated SSSS specular/fuzz, wave-uniform Blinn hair luster, and GPU-instanced stacked **alpha-shell fur/fluff enhancement**.
- **Wildfire ReBLUR Vendor-Agnostic DXR Denoiser:** Accelerated LDS/ExecuteIndirect split demodulated Specular & Diffuse GI + temporal 2-pass ReSTIR DI and 4-pass SVGF GI denoising with dual Fast+Main anti-lag history, broad firefly clamping, virtual-hit parallax, and hit-distance/lobe-anisotropic variance-guided À-Trous filtering across NVIDIA, AMD, and Intel GPUs.
- **Simplified Ray Tracing Controls & Path Traced Snapshots:** Streamlined 3-control Ray Tracing preferences with opt-in Auto-reduce (stepping down smoothly in busy clubs, during teleport warmup, or under VRAM pressure), live tier status (*Hybrid RT*, *PT Direct*, *PT Full*), and **multi-SPP Path Traced high-resolution snapshots**.
- **DXR 1.2 Opacity Micromaps (OMM) & Shader Execution Reordering (SER):** Adaptive GPU-baked OMM for static alpha-cutout meshes and skinned avatar hair plus hardware `lib_6_9` `DispatchRays` SER (`dx::HitObject` + `dx::MaybeReorderThread`) on supported GPUs with automatic Inline RayQuery fallback.

### Optional User-Supplied DLSS / Streamline Plugins (Bring Your Own DLL)
Wildfire does **not** bundle, host, or redistribute proprietary NVIDIA DLSS or Streamline runtime binaries. Built-in **SMAA**, **TAA**, **TAAU**, and **AMD FSR Upscaling & Frame Generation** work out of the box on all GPUs. Users with compatible RTX GPUs who choose to supply their own official NVIDIA-signed DLLs can place them manually into their local `%LOCALAPPDATA%\WildfireOS_x64\plugins\streamline\` folder (opened via **Preferences → Graphics → Enhanced Graphics → DLSS Plugins...**). Wildfire verifies Windows Authenticode signatures locally before loading any plugin DLL. See [doc/DLSS_BYO_GUIDE.md](doc/DLSS_BYO_GUIDE.md) for manual setup instructions.

As an optional alternative to manual file copying, a separate MIT-licensed utility, [ByoStreamlineManager](https://github.com/jamidess/ByoStreamlineManager), can verify and place user-obtained DLLs from local files or directly from NVIDIA's official GitHub releases after explicit user consent. It is not part of or bundled with Wildfire and distributes no NVIDIA binaries. Any NVIDIA-signed DLLs you obtain remain governed solely by NVIDIA's own license terms; neither Wildfire nor ByoStreamlineManager is affiliated with or endorsed by NVIDIA Corporation.

### Personal Weather System & Enhanced EEP Water *(Local Client Only)*
Accessible from **World → Environment → Personal Weather...**:
- **Three Environment Modes:** *Shared Environment (EEP Default)*, *Enhanced EEP*, or *Personal Weather* with 12 presets and 3 climate profiles.
- **Volumetric 3D Clouds, Temperature, Snow Trails & Bundled Weather Audio:** Quarter-res volumetric 3D clouds synced with ground shadows, GPU rain/snow with procedural snowflake atlas, physical temperature & indoor fog/dust motes, PCF **Roof Shelter Map** with wind-slanted eaves, dynamic **PBR Surface Wetness**, compute-baked **3D Snow Blanket & Avatar/Vehicle/Animesh Snow Trails**, **Avatar Wetness & Snow Dusting**, 34 bundled Ogg Vorbis weather audio assets with procedural C++ DSP fallback (and local user overrides in `<user_settings>/weather_sounds/`), 3D lightning & distance-delayed stereo thunder, schedules, local fog banks, squall fronts, and Photo Preview Timeline.
- **Decoupled Enhanced Region Water & Optics:** **3D Gerstner Ocean Waves** with decoupled Enhanced Water UI, propagating **3D Boat & Swimmer Wakes** with bow/slam spray and swimmer droplets, depth-tinted sea coloration, calibrated **Shoreline, Whitecap & Breaker Foam** along mesh and sheer beaches, **PBR Dielectric Water Surface**, and **Underwater & Shoreline Caustics**.

### Crowd Performance, Caching, Diagnostics, Migration & TPV Isolation
- **Avatar LOD, Animated 3D Proxy & Crowd/VRAM Optimization:** Overhauled Avatar LOD & Animated 3D Proxy system (with DXR proxy reflections and GI), Split Crowd Regulator, seamless region crossings, async DXR BLAS slabs & reserved-arena heaps, demand-driven texture mip streaming, GPU BCn compression, and unified VRAM margin management.
- **Dedicated Texture Disk Cache (up to 200 GB):** Configurable disk cache for ready-made GPU textures with smart recency/decay management so busy club visits do not evict your home textures.
- **Read-Only Import from Firestorm & Restore Backup UI:** Safely import built-in AO sets (`#Firestorm/#AO` → `#Wildfire/#AO`), Favorite Wearables, and selected local settings from Firestorm Viewer—Firestorm's files and inventory folders remain strictly read-only and untouched—plus a built-in **Restore Backup** UI.
- **Local Crash Minidumps:** Unexpected crashes write a local `Wildfire_crash_*.dmp` file in `%APPDATA%\WildfireOS_x64\logs\` (never uploaded automatically) so you can attach it when reporting a bug.
- **Complete TPV Isolation:** Dedicated `Wildfire` window class, channel (`Wildfire Beta`), mutex (`WildfireAppMutex`), LSL Bridge (`#Wildfire`), and isolated user/cache directories (`%APPDATA%\WildfireOS_x64`, `%LOCALAPPDATA%\WildfireOS_x64`)—Firestorm and official Second Life Viewer installations are never modified.

## Download & Installation (Beta)

Pre-built Windows x64 beta packages are published under **GitHub Releases** (marked as *Pre-release*):

### Option A: Windows Installer (Recommended)
1. Download `Wildfire-*-win64-Setup.exe` from the Releases page.
2. Run the installer and follow the setup wizard (installs into its own `Wildfire` folder with a standard Windows uninstaller; never closes or modifies Firestorm or official Second Life Viewer).
   *(Because beta builds are unsigned, Windows SmartScreen may show a warning—click **More info → Run anyway**.)*

### Option B: Portable Archive
1. Download `Wildfire-*-win64.zip` from the Releases page.
2. Extract the archive to a folder of your choice (e.g., `C:\Wildfire`).
3. Run `WildfireOSBeta.exe` from the extracted folder.

### Uninstallation
- **Installer version:** Uninstall via Windows *Settings → Apps → Installed apps* (Wildfire), or run `uninst.exe` inside the installation directory.
- **Portable version:** Delete the extracted Wildfire folder.
- To also remove user settings, logs, and caches, delete `%APPDATA%\WildfireOS_x64` and `%LOCALAPPDATA%\WildfireOS_x64`.

## Build from Source (Windows x64)

### Prerequisites
- Windows 10 (1909+) / Windows 11 (64-bit)
- Visual Studio 2022 (Desktop development with C++)
- CMake, Git, Python 3, and Linden Lab / Firestorm `autobuild` + `fs-build-variables`

### Configure & Build
```powershell
$env:AUTOBUILD_VARIABLES_FILE = "C:\path\to\fs-build-variables\variables"
.\build_firedodo.ps1 configure
.\build_firedodo.ps1 fastbuild
```

The viewer compiles cleanly with zero proprietary NVIDIA SDKs (MIT-licensed NVIDIA Streamline v2.14.16 host interface headers are vendored in `indra/newview/third_party/streamline/`, excluding `sl_nvperf.h` and all binaries, and MIT-licensed AMD FidelityFX v2.4.0 API headers are vendored in `indra/newview/third_party/fidelityfx/`). Optional Microsoft DirectX 12 Agility SDK (`third_party\DirectX-Agility-SDK\1.621.0\`), DirectX Shader Compiler (`third_party\DirectX-Shader-Compiler\v1.10.2611\`), and signed AMD FidelityFX v2.4.0 DX12 runtime DLLs (`third_party\AMD-FidelityFX\v2.4.0\`) unlock DXR 1.2 / Shader Model 6.9 / OMM and AMD FSR Upscaling & Frame Generation support when present; otherwise the build falls back cleanly to system DirectX headers and built-in SMAA/TAA/TAAU.

Additional upstream build notes:
- [Windows](doc/building_windows.md)
- [macOS](doc/building_macos.md)
- [Linux](doc/building_linux.md)

## Credits, Licensing & Attributions

- **Wildfire creators:** Created by **Jamidess** and **Jasmine Ocean** (Copyright (C) 2025-2026 Wildfire contributors).
- **Wildfire / Firestorm / Second Life Viewer source code:** Licensed under **GNU Lesser General Public License v2.1 (LGPL-2.1)**. See [LICENSE](LICENSE), [NOTICE](NOTICE), [EULA.txt](EULA.txt), [WILDFIRE-SOURCE_LICENSE_HEADER.txt](WILDFIRE-SOURCE_LICENSE_HEADER.txt), and [doc/LICENSE-source.txt](doc/LICENSE-source.txt).
- **Wildfire branding & trademarks:** The **Wildfire** name, logos, and application/installer icons are reserved branding of the Wildfire creators (All rights reserved; see [NOTICE](NOTICE) and [EULA.txt](EULA.txt)). Third-party forks or modified builds must replace Wildfire branding so as not to imply official affiliation or endorsement, without restricting GNU LGPL v2.1 rights to the source code.
- **Login picture:** The background picture on the login screen may have been generated with an AI image tool (possibly Google's Nano Banana); there is no record of how it was made. The Wildfire project claims no copyright in it, and it is not part of the reserved branding (see [NOTICE](NOTICE)).
- **Pictures and film on the new login and loading screens:** Generated with Google's AI models (Nano Banana and Gemini Omni 1.2 Flash). The pictures were then edited for Wildfire, and the film is as Google delivered it. The project claims no copyright in them either, and they are not part of the reserved branding (see [NOTICE](NOTICE)).
- **Personal Weather audio assets (`app_settings/sounds/weather/`):** Standalone non-code Ogg Vorbis media files (7 locally synthesized CC0 wind layers + 27 AI-generated weather sound effects created via Google AI Studio / Gemini API Paid Services tier; no human copyright claimed). See [indra/newview/app_settings/sounds/weather/LICENSE.txt](indra/newview/app_settings/sounds/weather/LICENSE.txt) and [NOTICE](NOTICE).
- **Upstream Viewer UI artwork & functional assets:** Upstream Second Life Viewer UI artwork & skins are licensed under **Creative Commons Attribution-ShareAlike 3.0 (CC BY-SA 3.0)** (see [doc/LICENSE-logos.txt](doc/LICENSE-logos.txt)); Wildfire procedural weather and water assets remain open under CC BY-SA 3.0 / LGPL-2.1-compatible terms; upstream Firestorm, Starlight, and Linden Lab credits are retained in **Help → About Wildfire**.
- **Vendored NVIDIA Streamline host interface headers:** Licensed under the **MIT License** (see `indra/newview/third_party/streamline/LICENSE`). No proprietary NVIDIA binaries are included.
- **Vendored AMD FidelityFX SDK v2.4.0 API headers & optional runtime binaries:** Both the API headers (see `indra/newview/third_party/fidelityfx/LICENSE`) and the three signed prebuilt DX12 runtime DLLs bundled in binary releases (`amd_fidelityfx_loader_dx12.dll`, `amd_fidelityfx_upscaler_dx12.dll`, `amd_fidelityfx_framegeneration_dx12.dll`) are licensed under the **MIT License** per upstream AMD FidelityFX SDK v2.4.0 (`AMD_FIDELITYFX_BINARY_LICENSE.txt`). AMD, Radeon, FidelityFX, and AMD FSR are trademarks of Advanced Micro Devices, Inc.
- **Bundled Microsoft DirectX 12 Agility SDK & DXC binaries (in binary releases):** Subject to Microsoft DirectX / DXC software license terms, LLVM Release License, and MIT License (license files included in releases).

## Channel, Policy & Security

- [Privacy Policy](PRIVACY.md)
- [Contributing & Bug Reports](CONTRIBUTING.md)
- [Security Policy](SECURITY.md)
- [Linden Lab Third-Party Viewer Policy](https://secondlife.com/corporate/third-party-viewers)