# Security Policy

## Reporting a Vulnerability

If you discover a security vulnerability in Wildfire (for example, in SLURL handling, plugin DLL loading, shader/asset parsing, or local file isolation):

1. Please **do not** disclose exploits publicly before a fix is available.
2. Report the issue via GitHub's private vulnerability reporting on the [Wildfire repository](https://github.com/jamidess/Wildfire/security/advisories) (or open a non-sensitive notice at https://github.com/jamidess/Wildfire/issues requesting a private contact channel).
3. Include steps to reproduce, the Wildfire version/commit (from **Help → About Wildfire**), and any relevant logs.

## Security Model Notes

- Wildfire does not bundle or auto-download third-party graphics plugins.
- Optional user-supplied DLLs placed in the local `plugins\streamline\` directory are verified before loading via Windows Authenticode (`WinVerifyTrust`) against a valid NVIDIA Corporation leaf certificate, with reparse points and `.json` config overrides rejected.
- Issues that belong to upstream Firestorm or Linden Lab Second Life Viewer should also be reported to the respective upstream security channels.
