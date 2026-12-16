# Optional NVIDIA DLSS / Streamline Setup Guide (Bring Your Own DLL)

Wildfire ships with built-in Direct3D 12 anti-aliasing, upscaling, and frame generation (**SMAA**, **TAA**, **TAAU**, **AMD FSR Upscaling**, and **AMD FSR Frame Generation**) that work out of the box on NVIDIA, AMD, and Intel GPUs.

Wildfire does **not** bundle proprietary NVIDIA DLSS or Streamline runtime DLLs. If you have an NVIDIA GeForce RTX GPU and want to enable **DLSS Super Resolution / DLAA**, **DLSS Ray Reconstruction (DLSS-RR)**, **DLSS Frame Generation**, or **NVIDIA Reflex**, you can supply the official NVIDIA-signed DLLs locally.

## Quick Setup

1. Launch Wildfire and open **Preferences → Graphics → Enhanced Graphics**.
2. Click the **DLSS Plugins...** button. This creates and opens your local plugin folder:
   - `%LOCALAPPDATA%\WildfireOS_x64\plugins\streamline\`
   *(You can also override this location with the `WILDFIRE_STREAMLINE_PLUGIN_DIR` environment variable.)*
3. Download the official NVIDIA-signed Windows x64 DLLs directly from NVIDIA's public GitHub repositories:
   - **Streamline runtime (`sl.*.dll`):** https://github.com/NVIDIA-RTX/Streamline/releases (use release `v2.14.x` or compatible Streamline v2 `bin/x64/` DLLs)
   - **DLSS Super Resolution (`nvngx_dlss.dll`) & Ray Reconstruction (`nvngx_dlssd.dll`):** https://github.com/NVIDIA/DLSS/releases (`lib/Windows_x86_64/rel/`)
   - **DLSS Frame Generation (`nvngx_dlssg.dll`):** included in the NVIDIA Streamline release archive (`bin/x64/`)
4. Copy the DLLs for the features you want into `%LOCALAPPDATA%\WildfireOS_x64\plugins\streamline\` (see the table below).
5. Restart Wildfire. Verified features will automatically unlock in **Preferences → Graphics → Enhanced Graphics**.

## Optional Separate Utility (Not Bundled With Wildfire)

If you prefer not to copy and verify the DLLs manually, you can optionally use the separate, MIT-licensed desktop utility [ByoStreamlineManager](https://github.com/jamidess/ByoStreamlineManager).

- **Independent & zero redistribution:** `ByoStreamlineManager` is a separate project, is not bundled with Wildfire, and never hosts or redistributes NVIDIA binaries.
- **User-initiated only:** It imports verified NVIDIA-signed DLLs from a local folder/ZIP, locally installed games, or directly from NVIDIA's official GitHub release URLs only after you review the URLs and explicitly accept NVIDIA's license terms.
- **License & trademarks:** Close Wildfire before updating or uninstalling DLLs (Wildfire locks loaded plugin DLLs while running). Any NVIDIA-signed DLLs you obtain remain governed solely by NVIDIA's own license terms; neither Wildfire nor `ByoStreamlineManager` is affiliated with or endorsed by NVIDIA Corporation.

## Required DLLs per Feature

| Feature | Required DLLs in `plugins\streamline\` | GPU Requirement |
| :--- | :--- | :--- |
| **Base loader (required for all features)** | `sl.interposer.dll`, `sl.common.dll` | NVIDIA GeForce RTX |
| **DLSS Super Resolution & DLAA** | Base + `sl.dlss.dll`, `nvngx_dlss.dll` | RTX 20 / 30 / 40 / 50 series |
| **DLSS Ray Reconstruction (DLSS-RR)** | Base + `sl.dlss_d.dll`, `nvngx_dlssd.dll` | RTX 20 / 30 / 40 / 50 series |
| **NVIDIA Reflex Low Latency** | Base + `sl.reflex.dll`, `sl.pcl.dll` | NVIDIA GeForce GTX 900+ / RTX |
| **DLSS Frame Generation** | Base + `sl.dlss_g.dll`, `nvngx_dlssg.dll`, `sl.reflex.dll`, `sl.pcl.dll` | RTX 40 / 50 series (Hardware-Accelerated GPU Scheduling enabled in Windows) |

You only need the DLLs for the features you want to use. For example, RTX 20/30 users can install just the Base + Super Resolution + Ray Reconstruction + Reflex DLLs.

## Security & Signature Verification

Before loading any DLL from the `plugins\streamline\` directory, Wildfire performs strict local verification:
- Every DLL is opened with a write-locked file handle (no symlinks or reparse points).
- Windows Authenticode (`WinVerifyTrust`) must succeed with a trusted signature chain whose leaf signer is **NVIDIA Corporation**.
- Unsigned, tampered, non-NVIDIA DLLs, and `.json` override files are rejected and never loaded.

## Troubleshooting

- Hover over the **DLSS / RTX Status** indicator in **Preferences → Graphics → Enhanced Graphics** to see which plugin folder Wildfire checked and which features are active or missing.
- Check `%APPDATA%\WildfireOS_x64\logs\Wildfire.log` and search for `Streamline` to see detailed verification and feature-discovery messages.
- Make sure your NVIDIA graphics driver is up to date; newer DLSS versions require recent Game Ready or Studio drivers.
- To revert to built-in SMAA / TAA / TAAU, simply select another anti-aliasing mode or delete the files in `plugins\streamline\`.
