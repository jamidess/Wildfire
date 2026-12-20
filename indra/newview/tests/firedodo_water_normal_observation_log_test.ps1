# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_observation_frame37938.log'))
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
function Require([bool]$Ok, [string]$Message) { if (-not $Ok) { throw $Message } }
function Fields([string]$Line) {
    $result = @{}
    foreach ($field in [regex]::Matches($Line, '(?:^|\s)(?<key>\w+)=(?<value>\S+)')) {
        $key = $field.Groups['key'].Value
        Require (-not $result.ContainsKey($key)) "Duplicate field $key"
        $result[$key] = $field.Groups['value'].Value
    }
    return $result
}
function Rows([string[]]$Lines, [string]$Kind) {
    return @($Lines | Where-Object { $_ -match " : $Kind v\d+ frame=37938\b" })
}
function Row([string[]]$Lines, [string]$Kind) {
    $found = @(Rows $Lines $Kind); Require ($found.Count -eq 1) "Unique complete $Kind"
    return Fields $found[0]
}
function Gate($Row, [string]$Name, [string]$Value = '1') {
    Require ($Row.ContainsKey($Name) -and $Row[$Name] -ceq $Value) "Rejected $Name=$Value"
}
function Finite($Row, [string]$Name, [int]$Count) {
    Require ($Row.ContainsKey($Name)) "Missing $Name"
    $parts = $Row[$Name].Split(','); Require ($parts.Count -eq $Count) "Vector size $Name"
    foreach ($part in $parts) {
        $value = 0.0
        Require ([double]::TryParse($part, [Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture, [ref]$value)) "Number $Name"
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) "Finite $Name"
    }
}
function Check([string[]]$Lines) {
    $report = Get-WaterNormalLodReport -Lines $Lines -Frame 37938
    Require ($report.Expected -eq 17 -and $report.Accepted -eq 11 -and $report.Skipped -eq 6 -and $report.Samples -eq 33) 'Complete cohort'
    Require ($report.PositiveLodDeltas -eq 3 -and $report.NegativeLodDeltas -eq 9 -and $report.ZeroLodDeltas -eq 21) 'Signed LOD observations, no universal bias'
    $selected = @($report.Points | Where-Object Pixel -CEQ '708,1629')
    Require ($selected.Count -eq 1 -and $selected[0].Class -ceq 'UV+LOD') 'Mixed selected point, not pure LOD or whole-frame cause'
    $literal = Row $Lines 'NativeWaterNormalLiteralControl'
    $gradient = Row $Lines 'NativeWaterNormalGradientControl'
    foreach ($control in @($literal,$gradient)) {
        foreach ($name in @('alphaFadeD32Exact','cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','interpretable',
            'onePixelScissor','sourcePrimitiveDrawRestricted','fullObserverGateNotWaived','diagnosticOnly','baselineAboveTolerance')) { Gate $control $name }
        Gate $control 'completedPasses' '4'; Gate $control 'hr' '0x0'
        Gate $control 'pixel' '708,1629'; Gate $control 'region' '12'; Gate $control 'nativeDraw' '4'; Gate $control 'nativePrimitive' '22580'
        Gate $control 'selection' 'large-rgb-error'; Gate $control 'selectionSampleMaximum' '0.044800519943237305'
        Gate $control 'parityCertified' '0'; Gate $control 'epsilonUnchanged' '.05'
        Gate $control 'originalError' '0.03680419921875'; Gate $control 'tolerance' '0.0020000000949949026'
    }
    foreach ($name in @('inactiveOriginalRGBAExact','nativeLiteralNinePlaneExact','candidateMeasured','allImplicitSamplesBeforeInjection','noUvDepthThresholdInjection','failedControlIsNotAgreement','recoveredPoint')) { Gate $literal $name }
    Gate $literal 'candidateError' '0.0001220703125'
    foreach ($name in @('inactiveOriginalNinePlaneExact','defaultNativeGradientNinePlaneExact','fineMeasured',
        'allSixSamplesUnconditionalBeforeSelection','noGLUVLodOrGradientInjection','failedControlIsNotAgreement')) { Gate $gradient $name }
    foreach ($name in @('literalRecoveryRequired','rgbImproved','rgbWorse','newMismatch','recoveredPoint','productionAccepted')) { Gate $gradient $name '0' }
    Gate $gradient 'fineError' $gradient.originalError
    foreach ($suffix in @('RGB','RefractionRGB','Fresnel','FinalGuardedDepth')) {
        Require ($gradient.ContainsKey("original$suffix") -and $gradient.ContainsKey("fine$suffix") -and
            $gradient["original$suffix"] -ceq $gradient["fine$suffix"]) "Unchanged fine $suffix"
    }
    Require ($literal.originalRGB -ceq $gradient.originalRGB -and $literal.glRGB -ceq $gradient.glRGB) 'Same original and GL point'
    $observations = @(Rows $Lines 'NativeWaterNormalGradientObservation')
    Require ($observations.Count -eq 3) 'Three complete wave observations'
    $ids = @{}; $nativeQueries = @('3.265625','6.90625','4.734375')
    $glQueries = @('3.5859375','7.1953125','5.0234375'); $deltas = @('-0.3203125','-0.2890625','-0.2890625')
    foreach ($line in $observations) {
        $row = Fields $line; Require ($row.wave -match '^[0-2]$') 'Bounded wave'
        $wave = [int]$row.wave; Require (-not $ids.ContainsKey($wave)) 'Unique wave'; $ids[$wave] = $true
        foreach ($name in @('measured','accepted','inactiveOriginalNinePlaneExact','originalColorSpecNormalD32FadeExact',
            'defaultNormalSampleExact','originalUVGradientQueryLODExact','cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets',
            'changedCountsOnlyWhenAccepted','nativeTopLeftDy','calculatedFineLodNotHardwareOracle','samplesAndDerivativesBeforeSelection',
            'noNormalUVLodInjection','fullObserverGateNotWaived','unavailableIsNotAgreement','diagnosticOnly')) { Gate $row $name }
        foreach ($name in @('derivativesChanged','normalComponentsChanged','productionAccepted','parityCertified')) { Gate $row $name '0' }
        Gate $row 'pixel' '708,1629'; Gate $row 'region' '12'; Gate $row 'nativeDraw' '4'; Gate $row 'nativePrimitive' '22580'
        Finite $row 'nativeUV' 2; Finite $row 'defaultDXDY' 4; Finite $row 'fineDXDY' 4
        Finite $row 'defaultNormal' 3; Finite $row 'fineNormal' 3; Finite $row 'fineCalculatedLOD' 1
        Require ($row.defaultDXDY -ceq $row.fineDXDY -and $row.defaultNormal -ceq $row.fineNormal) 'Observed fine/default equality'
        Gate $row 'nativeImplicitQueryLOD' $nativeQueries[$wave]
        # Analytic fineCalculatedLOD is finite only: not equated to hardware queryLOD.
        $samples = @(Rows $Lines 'NativeWaterNativeLodNormalSample' | Where-Object { $_ -match " region=12 pixel=708,1629 wave=$wave " })
        Require ($samples.Count -eq 1) 'Paired prior native sample'; $sample = Fields $samples[0]
        Gate $sample 'sharedNativeUnclampedLod' $nativeQueries[$wave]; Gate $sample 'previousSharedGlLod' $glQueries[$wave]
        Gate $sample 'lodDelta' $deltas[$wave]; Gate $sample 'sharedNativeUV' $row.nativeUV
        Gate $sample 'nativeAtNativeLod' $row.defaultNormal
    }
    $observation = Row $Lines 'NativeWaterNormalGradientObservationSummary'
    foreach ($name in @('restored','sameSelectedPoint','fullObserverGateNotWaived','diagnosticOnly')) { Gate $observation $name }
    Gate $observation 'expectedWaves' '3'; Gate $observation 'measured' '3'; Gate $observation 'accepted' '3'; Gate $observation 'unavailable' '0'
    Gate $observation 'completedPasses' '5'; Gate $observation 'extraPassBound' '5'; Gate $observation 'hr' '0x0'
    Gate $observation 'productionAccepted' '0'; Gate $observation 'parityCertified' '0'
    $summary = Row $Lines 'NativeWaterNormalDiagnosticSummary'
    foreach ($name in @('selectorValid','selected','literalAttempted','literalAccepted','gradientAttempted','fineMeasured',
        'gradientInterpretable','observationAttempted','failedOrUnavailableIsNotAgreement')) { Gate $summary $name }
    foreach ($name in @('ownerSubmitted','ownerUncertain','lodEffectFallback','literalRecoveryRequired','productionAccepted','parityCertified')) { Gate $summary $name '0' }
    Gate $summary 'expectedObservations' '17'; Gate $summary 'eligibleObservations' '4'; Gate $summary 'unavailableObservations' '13'
    Gate $summary 'aboveToleranceObservations' '1'; Gate $summary 'pointBound' '1'; Gate $summary 'perPointPassBound' '13'
    Gate $summary 'derivativeObservationExtraPassBound' '5'; Gate $summary 'observationWavesMeasured' '3'; Gate $summary 'observationWavesAccepted' '3'
    Gate $summary 'productionToleranceUnchanged' '.002'
    $replays = @(Rows $Lines 'NativeWaterOriginalReplay'); Require ($replays.Count -eq 2) 'Two original replays'
    $phases = @{}
    foreach ($line in $replays) {
        $row = Fields $line; Require ($row.phase -match '^[01]$' -and -not $phases.ContainsKey($row.phase)) 'Unique original phase'; $phases[$row.phase] = $true
        foreach ($name in @('accepted','retired','exactOriginalRGBA','exactOriginalDepth','retainedOriginalPipeline')) { Gate $row $name }
    }
    $restore = Row $Lines 'NativeWaterOriginalRestore'
    foreach ($name in @('accepted','retired','exactOriginalRGBA','exactOriginalDepth','retainedOriginalPipeline')) { Gate $restore $name }
    $observer = Row $Lines 'NativeWaterObserverFactorSummary'
    Gate $observer 'expected' '46'; Gate $observer 'completed' '46'; Gate $observer 'restored' '46'
    Gate $observer 'fullObserverExactOriginalRGBA' '0'; Gate $observer 'fullObserverExactOriginalDepth' '1'
    Gate $observer 'originalBaselineAccepted' '0'; Gate $observer 'productionAccepted' '0'
    return $report
}
$lines = @(Get-Content -LiteralPath $Archive); $report = Check $lines
$source = @(Rows $lines 'NativeWaterNormalGradientObservation' | Where-Object { $_ -match ' wave=0 ' })[0]
$rejected = 0
foreach ($mutation in @(
    @('originalColorSpecNormalD32FadeExact=1','originalColorSpecNormalD32FadeExact=0'),
    @('defaultNormalSampleExact=1','defaultNormalSampleExact=0'),
    @('originalUVGradientQueryLODExact=1','originalUVGradientQueryLODExact=0'),
    @('cachedOriginalNinePointRestoreExact=1','cachedOriginalNinePointRestoreExact=0'),
    @('calculatedFineLodNotHardwareOracle=1','calculatedFineLodNotHardwareOracle=0'),
    @('fineDXDY=-0.002132415771484375','fineDXDY=NaN'),
    @('normalComponentsChanged=0','normalComponentsChanged=1'),
    @('nativeImplicitQueryLOD=3.265625','nativeImplicitQueryLOD=3.5859375'),
    @('productionAccepted=0','productionAccepted=1')
)) {
    $changed = $source.Replace($mutation[0],$mutation[1]); Require ($changed -cne $source) 'Effective negative mutation'
    $failed = $false
    try { $null = Check @($lines | ForEach-Object { if ($_ -ceq $source) { $changed } else { $_ } }) } catch { $failed = $true }
    Require $failed "Rejected false observation $($mutation[0])"; ++$rejected
}
$failed = $false
try { $null = Check @($lines | Where-Object { $_ -cne $source }) } catch { $failed = $true }
Require $failed 'Missing wave is unavailable, not agreement'
foreach ($case in @(
    @('NativeWaterNormalLiteralControl','candidateError=0.0001220703125','candidateError=0.03680419921875'),
    @('NativeWaterNormalGradientControl','fineError=0.03680419921875','fineError=0'),
    @('NativeWaterNormalGradientControl','recoveredPoint=0','recoveredPoint=1'),
    @('NativeWaterNormalGradientObservationSummary','restored=1','restored=0'),
    @('NativeWaterNormalDiagnosticSummary','perPointPassBound=13','perPointPassBound=14'),
    @('NativeWaterOriginalRestore','exactOriginalRGBA=1','exactOriginalRGBA=0'),
    @('NativeWaterObserverFactorSummary','originalBaselineAccepted=0','originalBaselineAccepted=1')
)) {
    $target = @(Rows $lines $case[0])[0]; $changed = $target.Replace($case[1],$case[2])
    Require ($changed -cne $target) 'Effective control mutation'; $failed = $false
    try { $null = Check @($lines | ForEach-Object { if ($_ -ceq $target) { $changed } else { $_ } }) } catch { $failed = $true }
    Require $failed "Rejected false control $($case[0])"; ++$rejected
}
Write-Output '[PASS] frame37938: 11/17 normal controls, 33 API/implicit exact samples, six skipped are not agreement; selected pixel708,1629 is UV+LOD'
Write-Output '[PASS] 3/3 accepted native observations: default/fine derivatives and normal samples identical; all independent/inactive/default/reference/restore gates exact'
Write-Output '[PASS] Same-point literal error .03680419921875 -> .0001220703125; fine error unchanged; 13 bounded passes, no production acceptance or full-observer waiver'
Write-Output "[PASS] $rejected false gate/nonfinite/result/production mutations plus missing-wave negative rejected; analytic LOD not a hardware oracle"
