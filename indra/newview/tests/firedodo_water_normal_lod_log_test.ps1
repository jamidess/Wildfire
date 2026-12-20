# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_lod_frame32748.log'))
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
$lines = @(Get-Content -LiteralPath $Archive)
$report = Get-WaterNormalLodReport -Lines $lines -Frame 32748
function Require([bool]$Ok, [string]$Message) { if (-not $Ok) { throw $Message } }
Require ($report.Expected -eq 16 -and $report.Accepted -eq 11 -and $report.Skipped -eq 5 -and $report.Samples -eq 33) 'Capture control counts'
foreach ($entry in @(@('LOD-only',2),@('UV-only',6),@('UV+LOD',1),@('Neither',2))) {
    Require (@($report.Points | Where-Object Class -CEQ $entry[0]).Count -eq $entry[1]) "Unexpected class count: $($entry[0])"
}
$worst = @($report.Points | Where-Object Pixel -CEQ '497,402')
Require ($worst.Count -eq 1 -and $worst[0].Class -ceq 'LOD-only' -and
    $worst[0].WeightedLOD[0] -eq .00018310546875 -and
    $worst[0].WeightedLOD[1] -eq .0000244140625 -and
    $worst[0].WeightedLOD[2] -eq .0000244140625) 'Recorded worst-point LOD closure'
Require ($report.PositiveLodDeltas -gt 0 -and $report.NegativeLodDeltas -gt 0) 'LOD direction is not a global bias'
$target = @($lines | Where-Object { $_ -match 'NativeWaterNativeLodNormalSample v1.*pixel=497,402 wave=1 ' })
Require ($target.Count -eq 1) 'Unique complete target sample'
$rejections = 0
function Expect-Rejection([string[]]$Changed, [string]$Reason) {
    $rejected = $false
    try { $null = Get-WaterNormalLodReport -Lines $Changed -Frame 32748 } catch { $rejected = $true }
    Require $rejected "Invalid evidence admitted: $Reason"
    $script:rejections++
}
Expect-Rejection @($lines | Where-Object { $_ -cne $target[0] }) 'missing wave'
Expect-Rejection @($lines + $target[0]) 'duplicate wave'
foreach ($mutation in @(
    @('frame=32748','frame=32749'),
    @('apiExact=1','apiExact=0'),
    @('nativeLiteralMatchesImplicit=1','nativeLiteralMatchesImplicit=0'),
    @('exactUVAndMarkerRetained=1','exactUVAndMarkerRetained=0'),
    @('rawRasterAndFreshCoordinateColorGated=1','rawRasterAndFreshCoordinateColorGated=0'),
    @('blendFactorZeroRequired=1','blendFactorZeroRequired=0'),
    @('lodDelta=0.00390625','lodDelta=NaN'),
    @('lodDelta=0.00390625','lodDelta=0.0078125'),
    @('ownedRevision=9865571360290721318','ownedRevision=1'),
    @('lodContribution=0.00091552734375,','lodContribution=0.00091562734375,'),
    @('remainingImplicitResidual=0,0,0','remainingImplicitResidual=0.0001,0,0'),
    @('parityCertified=0','parityCertified=1')
)) {
    $changed = $target[0].Replace($mutation[0],$mutation[1])
    Require ($changed -cne $target[0]) "Ineffective negative fixture: $($mutation[0])"
    Expect-Rejection @($lines | ForEach-Object { if ($_ -ceq $target[0]) { $changed } else { $_ } }) $mutation[0]
}
Expect-Rejection @($lines | Where-Object { $_ -notmatch 'NativeWaterNativeLodNormalSummary v1' }) 'missing summary'
Expect-Rejection @($lines | ForEach-Object { $_.Replace('points=11 rejected=5 bound=17','points=11 rejected=0 bound=17') }) 'skipped points silently admitted'
Expect-Rejection @($lines | ForEach-Object { $_.Replace('weightedUv=0,0,0 weightedApi=0,0,0 weightedGlResidual=0,0,0 weightedNativeResidual=0.00018310546875', 'weightedUv=0,0,0 weightedApi=0.0001,0,0 weightedGlResidual=0,0,0 weightedNativeResidual=0.00018310546875') }) 'API contribution mislabelled LOD'
Write-Output "[PASS] frame=$($report.Frame) accepted=$($report.Accepted)/$($report.Expected) skipped=$($report.Skipped) samples=$($report.Samples): UV-only=6 LOD-only=2 UV+LOD=1 Neither=2"
Write-Output "[PASS] worst497,402: shared native UV, weighted LOD=(.00018310546875,.0000244140625,.0000244140625), API/remaining residual zero"
Write-Output "[PASS] signed query LOD deltas: positive=$($report.PositiveLodDeltas) negative=$($report.NegativeLodDeltas) zero=$($report.ZeroLodDeltas); no fixed bias justified"
Write-Output "[PASS] $rejections fail-closed negative evidence cases; diagnostic only, no sampling/footprint/guard/color parity certification"
$report.Points | Select-Object Region,Pixel,Class | Format-Table -AutoSize
