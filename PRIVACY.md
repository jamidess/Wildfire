# Wildfire Privacy Policy

*Last updated: December 2026*

**Wildfire** is an independent, non-commercial, open-source Third-Party Viewer for Second Life and OpenSimulator. This policy explains what information Wildfire stores locally, what it transmits, and what it does **not** collect, in accordance with Linden Lab's [Third-Party Viewer Policy](https://secondlife.com/corporate/third-party-viewers).

## 1. Information Wildfire Does NOT Collect

Wildfire does **not** collect, aggregate, sell, or transmit any personal data, usage analytics, hardware surveys, or automated crash reports to Wildfire developers, The Phoenix Firestorm Project, or any third-party analytics service.

Specifically:
- **No Wildfire telemetry servers:** Wildfire makes zero automatic background connections to Firestorm (`firestormviewer.org`, `phoenixviewer.com`) or Wildfire developer servers.
- **No automated crash uploads:** BugSplat and Windows Error Reporting (WER) uploads are disabled.
- **Third-party social integrations disabled:** Legacy Flickr, Primfeed, and Discord Rich Presence integrations are disabled and contain no embedded API keys.

## 2. Information Transmitted to Virtual World Grids

When you log in to Second Life or an OpenSimulator grid, Wildfire communicates directly with the grid servers you select using standard viewer protocols. This includes:
- Login credentials (sent only to the login endpoint of your selected grid).
- Viewer identification required by Linden Lab's TPV Policy: channel name (`Wildfire Beta`), version string, build identifier, and standard OS/GPU capability metadata.
- Normal in-world activity (chat, IMs, inventory, region movement, asset downloads/uploads, and voice communications via WebRTC or Vivox when you enable voice).
- Optional viewer statistics (`ViewerStats`) sent directly to the grid if enabled in grid/viewer preferences.

Data transmitted to Second Life is governed by [Linden Lab's Privacy Policy](https://www.lindenlab.com/privacy). Data transmitted to OpenSimulator grids is governed by the privacy policy of the respective grid operator.

## 3. Information Stored Locally on Your Computer

Wildfire stores configuration and operational files strictly on your local machine in isolated directories (separate from Firestorm and the official Second Life Viewer):
- **Settings, logs, and chat transcripts (if enabled):** `%APPDATA%\WildfireOS_x64\` (or `%APPDATA%\Wildfire_x64\` for non-OpenSim builds), including `logs\Wildfire.log`.
- **Saved login credentials:** Only stored if you explicitly opt in to remembering your password on the login screen.
- **Texture, mesh, and shader caches:** `%LOCALAPPDATA%\WildfireOS_x64\` (or `%LOCALAPPDATA%\Wildfire_x64\`).
- **Local crash minidumps:** If Wildfire crashes unexpectedly on Windows, it writes a local minidump file (`Wildfire_crash_*.dmp`) into your `logs\` folder. Minidumps contain process stack traces, register state, and loaded module metadata to help diagnose crashes. They are **never uploaded automatically**; they are only shared if you manually attach them to a GitHub issue.

You may delete these local folders at any time to remove all locally stored Wildfire data.

## 4. Optional User-Supplied Graphics Plugins (BYO DLL)

Wildfire does not bundle or download proprietary NVIDIA DLSS or Streamline libraries. If you optionally place NVIDIA-signed Streamline/DLSS DLLs into `%LOCALAPPDATA%\WildfireOS_x64\plugins\streamline\`, Wildfire verifies each DLL's Microsoft Windows Authenticode digital signature locally before loading it. Wildfire does not transmit plugin usage data or contact external servers to fetch plugins.

## 5. Contact

If you have questions or concerns about this Privacy Policy, please open an issue at:
https://github.com/jamidess/Wildfire/issues
