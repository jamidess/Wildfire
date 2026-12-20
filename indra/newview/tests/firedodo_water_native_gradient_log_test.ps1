# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_native_gradient_frame33494.log'))
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
function Require([bool]$Ok, [string]$Message) { if (-not $Ok) { throw $Message } }
function Row([string[]]$Lines, [string]$Kind) {
    $matches = @($Lines | Where-Object { $_ -match " : $Kind v\d+ frame=33494\b" })
    Require ($matches.Count -eq 1) "Unique complete $Kind"
    $result = @{}
    foreach ($field in [regex]::Matches($matches[0], '(?:^|\s)(?<key>\w+)=(?<value>\S+)')) {
        $key = $field.Groups['key'].Value
        Require (-not $result.ContainsKey($key)) "Duplicate $Kind field"
        $result[$key] = $field.Groups['value'].Value
    }
    return $result
}
function Gate($Row, [string]$Name, [string]$Value = '1') {
    Require ($Row.ContainsKey($Name) -and $Row[$Name] -ceq $Value) "Rejected $Name=$Value"
}
function Check([string[]]$Lines) {
    $report = Get-WaterNormalLodReport -Lines $Lines -Frame 33494
    Require ($report.Expected -eq 17 -and $report.Accepted -eq 12 -and $report.Skipped -eq 5 -and $report.Samples -eq 36) 'Complete normal cohort'
    Require ($report.PositiveLodDeltas -eq 4 -and $report.NegativeLodDeltas -eq 4 -and $report.ZeroLodDeltas -eq 28) 'Signed LOD observations'
    $selected = @($report.Points | Where-Object Pixel -CEQ '3493,12')
    Require ($selected.Count -eq 1 -and $selected[0].Class -ceq 'LOD-only') 'Selected pixel LOD-only, not whole-frame cause'
    $literal = Row $Lines 'NativeWaterNormalLiteralControl'
    $gradient = Row $Lines 'NativeWaterNormalGradientControl'
    foreach ($control in @($literal,$gradient)) {
        foreach ($name in @('alphaFadeD32Exact','cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','interpretable',
            'onePixelScissor','sourcePrimitiveDrawRestricted','fullObserverGateNotWaived','diagnosticOnly')) { Gate $control $name }
        Gate $control 'completedPasses' '4'; Gate $control 'hr' '0x0'
        Gate $control 'pixel' '3493,12'; Gate $control 'region' '3'
        Gate $control 'nativeDraw' '7'; Gate $control 'nativePrimitive' '14922'
        Gate $control 'selection' 'lod-effect-fallback'; Gate $control 'selectionSampleMaximum' '0.001373291015625'
        Gate $control 'baselineAboveTolerance' '0'; Gate $control 'recoveredPoint' '0'
        Gate $control 'parityCertified' '0'; Gate $control 'epsilonUnchanged' '.05'
        Gate $control 'originalError' '0.0009765625'; Gate $control 'tolerance' '0.0020000000949949026'
    }
    foreach ($name in @('inactiveOriginalRGBAExact','nativeLiteralNinePlaneExact','candidateMeasured','allImplicitSamplesBeforeInjection','noUvDepthThresholdInjection','failedControlIsNotAgreement')) { Gate $literal $name }
    Gate $literal 'candidateError' '0.000244140625'
    foreach ($name in @('inactiveOriginalNinePlaneExact','defaultNativeGradientNinePlaneExact','fineMeasured',
        'allSixSamplesUnconditionalBeforeSelection','noGLUVLodOrGradientInjection','failedControlIsNotAgreement')) { Gate $gradient $name }
    foreach ($name in @('literalRecoveryRequired','rgbImproved','rgbWorse','newMismatch','productionAccepted')) { Gate $gradient $name '0' }
    Gate $gradient 'fineError' $gradient.originalError
    foreach ($suffix in @('RGB','RefractionRGB','Fresnel','FinalGuardedDepth')) {
        Require ($gradient.ContainsKey("original$suffix") -and $gradient.ContainsKey("fine$suffix") -and
            $gradient["original$suffix"] -ceq $gradient["fine$suffix"]) "Logged fine $suffix unchanged"
    }
    Require ($literal.originalRGB -ceq $gradient.originalRGB -and $literal.glRGB -ceq $gradient.glRGB) 'Same original and GL point'
    $summary = Row $Lines 'NativeWaterNormalDiagnosticSummary'
    foreach ($name in @('selectorValid','selected','lodEffectFallback','literalAttempted','literalAccepted','gradientAttempted','fineMeasured','gradientInterpretable','failedOrUnavailableIsNotAgreement')) { Gate $summary $name }
    foreach ($name in @('ownerSubmitted','ownerUncertain','aboveToleranceObservations','literalRecoveryRequired','productionAccepted','parityCertified')) { Gate $summary $name '0' }
    Gate $summary 'expectedObservations' '17'; Gate $summary 'eligibleObservations' '3'; Gate $summary 'unavailableObservations' '14'
    Gate $summary 'pointBound' '1'; Gate $summary 'perPointPassBound' '8'; Gate $summary 'productionToleranceUnchanged' '.002'
    $restore = Row $Lines 'NativeWaterOriginalRestore'
    foreach ($name in @('accepted','retired','exactOriginalRGBA','exactOriginalDepth','retainedOriginalPipeline')) { Gate $restore $name }
    $observer = Row $Lines 'NativeWaterObserverFactorSummary'
    Gate $observer 'expected' '46'; Gate $observer 'completed' '46'; Gate $observer 'restored' '46'
    Gate $observer 'fullObserverExactOriginalRGBA' '0'; Gate $observer 'fullObserverExactOriginalDepth' '1'
    Gate $observer 'originalBaselineAccepted' '0'; Gate $observer 'productionAccepted' '0'
    return $report
}
$lines = @(Get-Content -LiteralPath $Archive)
$report = Check $lines
$gradientLine = @($lines | Where-Object { $_ -match ' : NativeWaterNormalGradientControl v1 frame=33494\b' })[0]
$rejected = 0
foreach ($mutation in @(
    @('defaultNativeGradientNinePlaneExact=1','defaultNativeGradientNinePlaneExact=0'),
    @('alphaFadeD32Exact=1','alphaFadeD32Exact=0'),
    @('cachedOriginalNinePointRestoreExact=1','cachedOriginalNinePointRestoreExact=0'),
    @('fineMeasured=1','fineMeasured=0'),
    @('interpretable=1','interpretable=0'),
    @('recoveredPoint=0','recoveredPoint=1'),
    @('fineError=0.0009765625','fineError=0'),
    @('productionAccepted=0','productionAccepted=1')
)) {
    $replacement = $gradientLine.Replace($mutation[0],$mutation[1])
    Require ($replacement -cne $gradientLine) 'Effective negative mutation'
    $failed = $false
    try { $null = Check @($lines | ForEach-Object { if ($_ -ceq $gradientLine) { $replacement } else { $_ } }) } catch { $failed = $true }
    Require $failed "Rejected false evidence $($mutation[0])"
    ++$rejected
}
$failed = $false
try { $null = Check @($lines | Where-Object { $_ -cne $gradientLine }) } catch { $failed = $true }
Require $failed 'Missing gradient is unmeasured, not agreement'
Write-Output "[PASS] frame33494 normal controls=$($report.Accepted)/$($report.Expected), samples=$($report.Samples), five skipped are not agreement"
Write-Output '[PASS] pixel3493,12: bounded fallback/literal/fine controls and restore exact; literal error .0009765625 -> .000244140625, fine error unchanged'
Write-Output '[PASS] Below-tolerance original is not recovered; unchanged fine point is not whole-frame parity; full observer RGBA still fails'
Write-Output "[PASS] $rejected false gate/result mutations plus missing-gradient negative rejected; production defaults unchanged"
