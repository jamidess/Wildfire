# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_literal_frame15463.log'))
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
$lines = @(Get-Content -LiteralPath $Archive)
function Require([bool]$Ok, [string]$Message) { if (-not $Ok) { throw $Message } }
$report = Get-WaterNormalLodReport -Lines $lines -Frame 15463
Require ($report.Accepted -eq 10 -and $report.Expected -eq 16 -and $report.Skipped -eq 6 -and $report.Samples -eq 30) 'Capture counts'
$point = @($report.Points | Where-Object Pixel -CEQ '1713,1477')
Require ($point.Count -eq 1 -and $point[0].Class -ceq 'LOD-only') 'Selected counterfactual has only a LOD sample contribution'
$sample = @($lines | Where-Object { $_ -match ' : NativeWaterNativeLodNormalSample v1 frame=15463 region=9 pixel=1713,1477 wave=2 ' })
Require ($sample.Count -eq 1 -and $sample[0] -match 'previousSharedGlLod=3.44140625 sharedNativeUnclampedLod=3.4453125 lodDelta=0.00390625 ') 'Third normal wave query difference'
$control = @($lines | Where-Object { $_ -match ' : NativeWaterNormalLiteralControl v1 frame=15463 ' })
Require ($control.Count -eq 1) 'Unique bounded literal control'
$row = @{}
foreach ($match in [regex]::Matches($control[0], '(?:^|\s)(?<key>\w+)=(?<value>\S+)')) {
    Require (-not $row.ContainsKey($match.Groups['key'].Value)) 'Duplicate control field'
    $row[$match.Groups['key'].Value] = $match.Groups['value'].Value
}
foreach ($gate in @('inactiveOriginalRGBAExact','nativeLiteralNinePlaneExact','candidateMeasured','alphaFadeD32Exact',
    'cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','interpretable','recoveredPoint',
    'onePixelScissor','sourcePrimitiveDrawRestricted','allImplicitSamplesBeforeInjection',
    'noUvDepthThresholdInjection','fullObserverGateNotWaived','failedControlIsNotAgreement','diagnosticOnly')) {
    Require ($row[$gate] -ceq '1') "Counterfactual gate $gate"
}
Require ($row.pixel -ceq '1713,1477' -and $row.completedPasses -ceq '4' -and $row.hr -ceq '0x0' -and
    $row.originalError -ceq '0.03076171875' -and $row.candidateError -ceq '0' -and
    $row.candidateRGB -ceq $row.glRGB -and $row.parityCertified -ceq '0') 'Exact point recovery, not global admission'
Require ($report.PositiveLodDeltas -gt 0 -and $report.NegativeLodDeltas -gt 0) 'Signed LOD deltas do not justify a fixed bias'
$mixed = @($lines | Where-Object { $_ -match ' : NativeWaterWavePath v1 frame=15463 region=1 ' })
Require ($mixed.Count -eq 1 -and $mixed[0] -match 'weightedClosureResidual=5.4210108624275222e-20,0,0 ') 'Observed double cancellation tail'
$rejected = 0
foreach ($mutation in @(
    @('weightedClosureResidual=5.4210108624275222e-20,0,0','weightedClosureResidual=1e-10,0,0'),
    @('weightedApi=0,0,0','weightedApi=1e-20,0,0'),
    @('weightedGlResidual=0,0,0','weightedGlResidual=1e-20,0,0')
)) {
    $replacement = $mixed[0].Replace($mutation[0],$mutation[1])
    Require ($replacement -cne $mixed[0]) 'Effective negative mutation'
    $failed = $false
    try { $null = Get-WaterNormalLodReport -Lines @($lines | ForEach-Object { if ($_ -ceq $mixed[0]) { $replacement } else { $_ } }) -Frame 15463 }
    catch { $failed = $true }
    Require $failed "Rejected unexplained residual: $($mutation[0])"
    ++$rejected
}
Write-Output "[PASS] frame15463 accepted=$($report.Accepted)/$($report.Expected) skipped=$($report.Skipped) samples=$($report.Samples)"
Write-Output '[PASS] pixel1713,1477 normal-only control: all negative/independent/restore gates exact, RGB error .03076171875 -> 0'
Write-Output "[PASS] query LOD signs positive=$($report.PositiveLodDeltas) negative=$($report.NegativeLodDeltas) zero=$($report.ZeroLodDeltas); no fixed bias"
Write-Output "[PASS] double-sum cancellation tail only; $rejected negative closure/API/implicit residual cases reject"
$report.Points | Select-Object Region,Pixel,Class | Format-Table -AutoSize
