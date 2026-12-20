# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_viewport36357_live_20261006.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){$r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value};return $r}
function One($lines,[string]$pattern){$a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Numbers([string]$s){return @($s.Split(',')|ForEach-Object{
    $n=0.0;Require ([double]::TryParse($_,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Number'
    Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n)) 'Finite';$n})}
function Check($lines){
    Require ($lines.Count -gt 200) 'Complete curated capture'
    foreach($line in $lines){Require ($line -match '\sframe=36357(?:\s|$)') 'Current frame only'}
    $r=One $lines ' : NativeWaterCompareOnce MEASURED ';Need $r 'extent' '2341x1852';Need $r 'precisionMatched' '1';Need $r 'nativeMissing' '0'
    $r=One $lines ' : NativeWaterOriginalViewportSummary v1 '
    foreach($k in @('negativeNinePlanesExact','originalNinePlanesRestoreExact','immutableOriginalBaseline','sameCaptureFixedMask','fullObserverGateNotWaived')){Need $r $k '1'}
    foreach($k in @('geometryAdmitted','exactDepth','newMismatches','coverageAdded','coverageLost','productionAccepted','parityCertified')){Need $r $k '0'}
    Need $r 'changedDepth' '1187';Need $r 'outsideMaskChangedRGB' '1273';Need $r 'baselineMismatches' '101';Need $r 'candidateMismatches' '47'
    Need $r 'recoveredMismatches' '54';Need $r 'maximumNativeDepthDelta' '5.9604644775390625e-08';Need $r 'thresholdUnchanged' '.002'
    Need $r 'baselineMaximum' '0.05889892578125';Need $r 'candidateMaximum' $r.baselineMaximum
    Require (101-54 -eq 47) 'Independent mismatch count balance; recovery is not admission'
    $r=One $lines ' : NativeWaterGuardCandidateFrame v6 .*candidate=product-first-rgb-only '
    Need $r 'baselineMismatches' '101';Need $r 'candidateMismatches' '89';Need $r 'recoveredMismatches' '12';Need $r 'newMismatches' '0'
    Need $r 'exactPlaneBits' '494';Need $r 'productFirstRGBACounterpartExact' '1';Need $r 'candidateMaximum' '0.0093231201171875'
    $r=One $lines ' : NativeWaterGuardResidualSelection v1 '
    Need $r 'pixel' '1473,878';foreach($k in @('selected','candidateAccepted','candidateSuppliesLocationOnly','originalRGBABitsRequired','originalNativeRGBRebound','originalTermGatesUnchanged','fullObserverGateNotWaived')){Need $r $k '1'}
    $r=One $lines ' : NativeWaterOriginalViewportResidual v1 '
    Need $r 'pixel' '1473,878';Need $r 'candidateRGB' $r.originalRGB;Need $r 'candidateError' $r.originalBaselineError
    Need $r 'originalBaselineError' '0.0093231201171875';Need $r 'originalNotRebased' '1'
    $r=One $lines ' : NativeWaterOriginalRestoreSummary v1 '
    Need $r 'accepted' '1';Need $r 'originalBaselineAccepted' '0';Need $r 'restorationCannotWaiveObserverMismatch' '1'
    $r=One $lines ' : NativeWaterObserverFactorSummary v18 ';Need $r 'completed' '46';Need $r 'restored' '46'
    Need $r 'fullObserverExactOriginalRGBA' '0';Need $r 'fullObserverExactOriginalDepth' '1';Need $r 'originalBaselineAccepted' '0'
    $point=@($lines|Where-Object{$_ -match '\bpixel=1473,878(?:\s|$)'})
    $r=One $point ' : NativeWaterRawRasterGate v1 ';Need $r 'accepted' '1';Need $r 'exactGLRGBAError' '0';Need $r 'exactNativeRGBError' '0'
    $r=One $point ' : NativeWaterInterpolationGate v1 ';Need $r 'accepted' '1';Need $r 'exactGLUV' '1';Need $r 'nativeUVError' '0'
    $r=One $point ' : NativeWaterFragmentOwnershipPair v1 ';Need $r 'same' '1';Need $r 'accepted' '1';Need $r 'glPrimitive' '14922';Need $r 'nativePrimitive' '14922'
    $r=One $point ' : NativeWaterD3D12VertexPair v1 .*\svertex=0 '
    Require ((Numbers $r.nativeClip)[3] -lt 0) 'Near clipped primitive; cannot apply strict all-inside viewport gate'
    Need $r 'originalNativeRasterPSOUnobserved' '1';Need $r 'originalGLVertexValuesUnobserved' '1'
    for($v=0;$v -lt 3;++$v){for($wave=0;$wave -lt 3;++$wave){
        $r=One $point " : NativeWaterVertexWavePair v1 .*\svertex=$v wave=$wave "
        Need $r 'vertexUVExact' '1';Need $r 'nativeVertexUV' $r.glVertexUV
    }}
    $r=One $point ' : NativeWaterNativeLodNormalPoint v1 ';Need $r 'apiExact' '1';Need $r 'nativeLiteralMatchesImplicit' '1'
    foreach($k in @('weightedLodContribution','weightedRemainingResidual','weightedPriorResidual','closureResidual')){Need $r $k '0,0,0'}
    $r=One $point ' : NativeWaterWavePath v1 '
    foreach($k in @('apiAtGlExact','apiAtNativeExact','glLiteralMatchesImplicit','nativeLiteralMatchesImplicit')){Need $r $k '1'}
    foreach($k in @('weightedUv','weightedApi','weightedGlResidual','weightedNativeResidual','weightedClosureResidual','observedRawWaveDelta','waveArithmeticResidual')){Need $r $k '0,0,0'}
    $r=One $point ' : NativeWaterProductionTerms v1 '
    Require ([Math]::Abs((Numbers $r.nativeMinusGLReflection)[0]) -gt .009) 'Measured reflected RGB residual'
    foreach($k in @('nativeMinusGLRefraction','nativeMinusGLDirect')){foreach($n in (Numbers $r[$k])){Require ([Math]::Abs($n) -lt .000001) 'Observed nonreflection term much smaller'}}
    Need $r 'nativeMinusGLFade' '0';Need $r 'nativeMinusGLRadianceFactor' '0'
    Require ([Math]::Abs((Numbers $r.nativeMinusGLFresnel)[0]) -lt .000001) 'Fresnel effectively agrees at captured precision'
    Need $r 'attribution' 'unclassified';Need $r 'parityCertified' '0'
    Require (@($point|Where-Object{$_ -match ' : NativeWaterReflectionStages v1 '}).Count -eq 0) 'Residual provider stages not measured; no inferred probe agreement'
    $r=One $lines ' : NativeWaterReflectionStages v1 ';Need $r 'pixel' '811,1415';Need $r 'accepted' '1'
    $r=One $lines ' : NativeWaterReflectionStagesSummary v1 ';Need $r 'pointBound' '1';Need $r 'completedPasses' '3'
}
$lines=Get-Content -LiteralPath $Path
& (Join-Path $PSScriptRoot 'firedodo_water_original_viewport_log_test.ps1') -Path $Path
Check $lines
$text=$lines -join "`n";$rejected=0
foreach($p in @(@('frame=36357','frame=22605'),@('geometryAdmitted=0','geometryAdmitted=1'),@('changedDepth=1187','changedDepth=0'),
    @('outsideMaskChangedRGB=1273','outsideMaskChangedRGB=0'),@('candidateMismatches=47','candidateMismatches=48'),
    @('originalBaselineAccepted=0','originalBaselineAccepted=1'),@('originalNativeRGBRebound=1','originalNativeRGBRebound=0'),
    @('vertexUVExact=1','vertexUVExact=0'),@('weightedUv=0,0,0','weightedUv=.01,0,0'),@('apiAtGlExact=1','apiAtGlExact=0'),
    @('exactGLRGBAError=0','exactGLRGBAError=.01'),@('nativeMinusGLRadianceFactor=0','nativeMinusGLRadianceFactor=.01'),
    @('nativeMinusGLReflection=0.00934322','nativeMinusGLReflection=0'),@('pixel=811,1415','pixel=1473,878'))){
    $bad=$text.Replace($p[0],$p[1]);Require ($bad -cne $text) 'Mutation changed evidence';$failed=$false
    try{Check ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject altered evidence';++$rejected
}
foreach($kind in @('missing','duplicate')){
    $row=@($lines|Where-Object{$_ -match ' : NativeWaterOriginalViewportSummary v1 '})
    $bad=if($kind -eq 'missing'){@($lines|Where-Object{$_ -notmatch ' : NativeWaterOriginalViewportSummary v1 '})}else{$lines+$row}
    $failed=$false;try{Check $bad}catch{$failed=$true};Require $failed 'Unique summary';++$rejected
}
Write-Output "[PASS] Frame36357: viewport101->47 recovered54/new0 but rejected D32/outside-mask; original9-plane controls exact; $rejected altered/missing/duplicate cases rejected"
Write-Output '[PASS] Near clipped residual1473,878 unchanged; captured normal/LOD controls exact, reflected term differs; its probe-provider stages unmeasured; full observer RGBA still rejected'
