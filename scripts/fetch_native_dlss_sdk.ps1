# Optional standalone test dependency, not installed into the viewer.
# NVIDIA DLSS v310.9.1, dereferenced tag commit and verified SHA-256.
$ErrorActionPreference = 'Stop'
$sdkRoot = Join-Path (Split-Path $PSScriptRoot -Parent) 'third_party\NVIDIA-DLSS\v310.9.1'
$sdkFile = Join-Path $sdkRoot 'nvsdk_ngx_s.lib'
$expected = '4E5D355086D2BC11E1A0842457D2519EA528EE1F3E112C45679A84960C07DFF3'
if (-not (Test-Path -LiteralPath (Join-Path $sdkRoot 'NVIDIA_DLSS_LICENSE.txt'))) {
    throw 'The existing v310.9.1 DLSS runtime and NVIDIA license must be installed first.'
}
if (-not (Test-Path -LiteralPath $sdkFile)) {
    Invoke-WebRequest 'https://raw.githubusercontent.com/NVIDIA/DLSS/374959484e79a640feaba44c93ac8cfb0a03f5b5/lib/Windows_x86_64/x64/nvsdk_ngx_s.lib' -OutFile $sdkFile
}
if ((Get-FileHash -LiteralPath $sdkFile -Algorithm SHA256).Hash -ne $expected) {
    throw "SDK hash mismatch: $sdkFile. File has not been overwritten or executed."
}
Write-Host 'Verified official NGX SDK static library v310.9.1.'
