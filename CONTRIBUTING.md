# Contributing to Wildfire

Thank you for your interest in **Wildfire** — an experimental, non-commercial, independent Third-Party Viewer for Second Life and OpenSim forked from [Firestorm Viewer](https://www.firestormviewer.org), featuring a native Direct3D 12 rendering engine for Windows x64.

> [!IMPORTANT]
> **Do not report Wildfire bugs to Firestorm or Linden Lab.** Wildfire is an independent project and is not provided or supported by The Phoenix Firestorm Project, Inc. or Linden Lab. Please direct all Wildfire bug reports and feedback to the [Wildfire GitHub Issues](https://github.com/jamidess/Wildfire/issues) page.

## Reporting Bugs & Feedback

Before opening a new issue, please check [existing issues](https://github.com/jamidess/Wildfire/issues) to avoid duplicates. When filing a bug report, please include:

1. **Wildfire version & build number** (from **Help → About Wildfire**).
2. **System specs:** Windows version, GPU model, and GPU driver version.
3. **Graphics configuration:** Active preset/settings (D3D12, TAA/TAAU, DLSS, DXR / Path Tracing, HDR10, Personal Weather, etc.).
4. **Steps to reproduce** and what you expected vs. what happened.
5. **Logs or screenshots** if applicable (from `%APPDATA%\WildfireOS_x64\logs`, including `Wildfire.log` and any matching `Wildfire_crash_*.dmp` minidump; strip any private information).

## Pull Requests & Code Contributions

Wildfire is developed in a private working repository and exported as clean snapshots to this public repository, so PRs may be reviewed and integrated manually. If you would like to submit a fix or improvement:

1. **Clear scope & description:** Explain what problem the change solves and how it was tested.
2. **Licensing:**
   - Source code contributions must be compatible with **GNU LGPL v2.1** (see [LICENSE](LICENSE), [NOTICE](NOTICE), and [WILDFIRE-SOURCE_LICENSE_HEADER.txt](WILDFIRE-SOURCE_LICENSE_HEADER.txt)).
   - UI artwork or skin modifications derived from upstream Second Life Viewer artwork must respect **CC BY-SA 3.0** (see [doc/LICENSE-logos.txt](doc/LICENSE-logos.txt)); new original functional artwork should clearly state its open license.
   - The **Wildfire** name, logos, application/installer icons, and login hero artwork are reserved branding of the Wildfire project (see [NOTICE](NOTICE) and [EULA.txt](EULA.txt)); modified forks must use distinct branding.
   - **Never commit proprietary third-party SDK files** (such as NVIDIA DLSS/NGX headers or binaries, DirectX Agility/DXC binaries, or API keys) or personal/machine-specific paths.
3. **TPV isolation:** Changes must preserve Wildfire's strict isolation from Firestorm and Second Life Viewer (separate profiles, caches, logs, mutexes, channel, LSL Bridge `#Wildfire`, and no network calls to Firestorm endpoints). Run `python -m unittest scripts/tests/test_wildfire_tpv_isolation.py` to verify.

## Contributing to Upstream Firestorm

If your bug fix or feature applies to upstream Firestorm rather than Wildfire's Direct3D 12 renderer or Wildfire-specific features, please consider contributing directly to [FirestormViewer/phoenix-firestorm](https://github.com/FirestormViewer/phoenix-firestorm).
