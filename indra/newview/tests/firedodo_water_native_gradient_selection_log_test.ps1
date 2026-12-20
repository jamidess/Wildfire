# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_native_gradient_selection_frame29958.log'))
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
function Require([bool]$Ok, [string]$Message) { if (-not $Ok) { throw $Message } }
function Check-SelectionEvidence([string[]]$Lines) {
    $report = Get-WaterNormalLodReport -Lines $Lines -Frame 29958
    Require ($report.Expected -eq 17 -and $report.Accepted -eq 11 -and $report.Skipped -eq 6 -and $report.Samples -eq 33) 'Complete bounded normal controls'
    $errors = @{}
    foreach ($line in $Lines) {
        if ($line -notmatch ' : NativeWaterErrorTerms v1 frame=29958 region=(?<region>-?\d+) pixel=(?<pixel>\d+,\d+) .* measuredError=(?<error>\S+) ') { continue }
        $key = "$($Matches.region):$($Matches.pixel)"
        Require (-not $errors.ContainsKey($key)) 'Unique original point error'
        $value = [double]::Parse($Matches.error, [Globalization.CultureInfo]::InvariantCulture)
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value) -and $value -ge 0) 'Finite nonnegative point error'
        $errors[$key] = $value
    }
    Require ($errors.Count -eq 17) 'Original point error observations complete'
    $lodPoints = @($report.Points | Where-Object { $_.Class -in @('LOD-only','UV+LOD') })
    Require ($lodPoints.Count -eq 6) 'Six nonzero weighted LOD sample contributions'
    foreach ($point in $lodPoints) {
        $key = "$($point.Region):$($point.Pixel)"
        Require ($errors.ContainsKey($key) -and $errors[$key] -lt .002) 'LOD-active points are below the unchanged RGB selection threshold'
    }
    Require (@($Lines | Where-Object { $_ -match ' : NativeWaterNormal(Literal|Gradient)Control v1 frame=29958\b' }).Count -eq 0) 'No one-pixel literal or fine-gradient result was measured'
    Require ($report.PositiveLodDeltas -eq 4 -and $report.NegativeLodDeltas -eq 4 -and $report.ZeroLodDeltas -eq 25) 'Signed LOD observations'
    return $report
}
$lines = @(Get-Content -LiteralPath $Archive)
$report = Check-SelectionEvidence $lines
$source = @($lines | Where-Object { $_ -match ' : NativeWaterErrorTerms v1 frame=29958 region=1 ' })
Require ($source.Count -eq 1) 'Threshold-negative source exists'
$mutations = @(
    @($lines | Where-Object { $_ -cne $source[0] }),
    @($lines | ForEach-Object { if ($_ -ceq $source[0]) { $_ -replace 'measuredError=\S+', 'measuredError=0.003' } else { $_ } }),
    @($lines + '0: test : NativeWaterNormalGradientControl v1 frame=29958 fineMeasured=1')
)
foreach ($mutation in $mutations) {
    $failed = $false
    try { $null = Check-SelectionEvidence $mutation } catch { $failed = $true }
    Require $failed 'Incomplete, changed-threshold or falsely measured fine evidence rejected'
}
Write-Output '[PASS] frame29958 normal controls=11/17 samples=33 API/implicit exact; six skipped are not agreement'
Write-Output '[PASS] six LOD-active points below .002 RGB threshold: no selected literal/fine-gradient measurement, not a fine-gradient pass'
Write-Output '[PASS] LOD signs +4/-4/zero25; 3 negative evidence cases reject; production defaults unchanged'
$report.Points | Select-Object Region,Pixel,Class | Format-Table -AutoSize
