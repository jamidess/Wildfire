# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_rgb_only_live_20261006.log'),
      [string]$Residuals=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_rgb_only_residuals_20261006.log'))
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$message){if(-not $ok){throw $message}}
function Fields([string]$line){$r=@{}; foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value; Require (-not $r.ContainsKey($k)) 'Duplicate field'; $r[$k]=$m.Groups[2].Value};return $r}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function One($lines,[string]$pattern){$rows=@($lines | Where-Object {$_ -match $pattern});Require ($rows.Count -eq 1) "Unique $pattern";return (Fields $rows[0])}
function Number([string]$s){$n=0.0;Require ([double]::TryParse($s,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Numeric';Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n)) 'Finite';return $n}
function Check($lines,$details){
    Require (@($lines | Where-Object {$_ -match ' : NativeWaterGuardCandidateFrame v6 '}).Count -eq 12) 'All twelve phases'
    Require (@($lines | Where-Object {$_ -match ' : NativeWaterGuardCandidateSummary v6 '}).Count -eq 8) 'All eight summaries'
    Require (@($lines | Where-Object {$_ -match ' : NativeWaterGuardCandidatePlane v6 '}).Count -eq 48) 'All forty-eight planes'
    foreach($frame in @(26284,27158)){
        $large=$frame -eq 26284
        $r=One $lines " : NativeWaterCompareOnce MEASURED frame=$frame "
        Need $r 'extent' $(if($large){'3841x1978'}else{'2341x1852'})
        Need $r 'precisionMatched' '1';Need $r 'productionInternalFormat' '0x881a';Need $r 'nativeColorFormat' '10'
        Need $r 'sceneFiltersColorDepthExclusion' '1,0,1';Need $r 'nativeMissing' '0';Need $r 'parityCertified' '0'
        $r=One $lines " : NativeWaterOriginalReplaySummary v1 frame=$frame "
        Need $r 'expected' '2';Need $r 'completed' '2';Need $r 'accepted' '1';Need $r 'noObserverShader' '1';Need $r 'immutableOriginalBaseline' '1'
        $names=@('inactive','rounded-f32-via-double','raster-reference-raw-w-reciprocal','product-first-f32','product-first-rgb-only','original-restore')
        $rows=@()
        for($phase=0;$phase -lt 6;++$phase){
            $r=One $lines " : NativeWaterGuardCandidateFrame v6 frame=$frame candidate=$($names[$phase]) "
            $rows+=,$r;Need $r 'phase' "$phase";Need $r 'requiredInvariantBits' '494'
            foreach($k in @('retired','readable','retainedOriginalVSRootRasterTargets','originalNotRebased','sameCaptureFixedMask','originalPreGuardRefractionUvUnchanged')){Need $r $k '1'}
            foreach($k in @('alphaChanges','fadeChanges','coverageAdded','coverageLost','changedDepth','productionAccepted','parityCertified')){Need $r $k '0'}
            Need $r 'epsilonUnchanged' '.05'
            if($phase -eq 0 -or $phase -eq 5){Need $r 'exactPlaneBits' '511';Need $r 'controlsExact' '1';Need $r 'measured' '0';continue}
            Need $r 'measured' '1'
            $bits=if($large -and $phase -lt 4){'492'}else{'494'};Need $r 'exactPlaneBits' $bits
            $accepted=if($bits -eq '494'){'1'}else{'0'};Need $r 'controlsExact' $accepted
            $before=if($large){138}else{81};$after=if($large){@(95,108,95,95)[$phase-1]}else{@(104,110,66,66)[$phase-1]}
            $recovered=if($large){@(43,45,43,43)[$phase-1]}else{@(6,7,15,15)[$phase-1]}
            $new=if($large){@(0,15,0,0)[$phase-1]}else{@(29,36,0,0)[$phase-1]}
            Need $r 'baselineMismatches' "$before";Need $r 'candidateMismatches' "$after";Need $r 'newMismatches' "$new";Need $r 'recoveredMismatches' "$recovered"
            Require ($before-$recovered+$new -eq $after) 'Independent count balance'
            foreach($k in @('baselineMaximum','candidateMaximum')){Require ((Number $r[$k]) -gt 0) 'Nonvacuous finite maximum'}
            $s=One $lines " : NativeWaterGuardCandidateSummary v6 frame=$frame candidate=$($names[$phase]) "
            Need $s 'accepted' $accepted;Need $s 'activeInvariantsAccepted' $accepted
            Need $s 'negativeAccepted' '1';Need $s 'originalNinePlaneRestoreAccepted' '1';Need $s 'sameCaptureIndependentCandidates' '4'
            Need $s 'invariantMaskUnchanged' '494';Need $s 'fixedScheduleNoViewportSelection' '1';Need $s 'thresholdUnchanged' '.002';Need $s 'productionAccepted' '0';Need $s 'parityCertified' '0'
            foreach($plane in @(1,2,5,6,7,8)){
                $p=One $lines " : NativeWaterGuardCandidatePlane v6 frame=$frame candidate=$($names[$phase]) phase=$phase plane=$plane "
                Need $p 'readable' '1';Need $p 'noEpsilonWaiver' '1';Need $p 'productionAccepted' '0'
                if($plane -ne 1 -or $bits -eq '494'){
                    Need $p 'bitExact' '1';Need $p 'changedComponents' '0';Need $p 'changedRGBA' '0,0,0,0';Need $p 'maximumDelta' '0'
                }else{Need $p 'bitExact' '0';Require (([int]$p.changedComponents) -gt 0) 'Original depth changes retained';Need $p 'changedRGBA' "$($p.changedComponents),0,0,0"}
            }
        }
        $product=$rows[3];$rgb=$rows[4]
        foreach($k in @('productFirstFixedSchedule','originalGuardedDepthExportRetained','productFirstRGBACounterpartRequired','productFirstRGBACounterpartExact','controlsExact')){Need $rgb $k '1'}
        foreach($k in @('changedRGB','outsideMaskChangedRGB','baselineMismatches','candidateMismatches','newMismatches','recoveredMismatches','baselineMaximum','candidateMaximum')){Need $rgb $k $product[$k]}
        Need $rgb 'changedRGB' $(if($large){'104'}else{'37'});Need $rgb 'outsideMaskChangedRGB' $(if($large){'54'}else{'11'})
        Need $rgb 'candidateMaximum' $(if($large){'0.0482177734375'}else{'0.0108642578125'})
        $p=One $lines " : NativeWaterGuardCandidatePoint v6 frame=$frame candidate=product-first-rgb-only selection=candidate-maximum "
        Need $p 'pixel' $(if($large){'3713,1754'}else{'1495,1428'});Need $p 'candidateError' $rgb.candidateMaximum
        Need $p 'baselineError' $p.candidateError;Need $p 'activeInvariantsAccepted' '1';Need $p 'restoreAccepted' '1'
        $r=One $lines " : NativeWaterOriginalRestoreSummary v1 frame=$frame "
        Need $r 'accepted' '1';Need $r 'originalBaselineAccepted' '0';Need $r 'observerExactOriginalRGBA' '0';Need $r 'restorationCannotWaiveObserverMismatch' '1'
        $r=One $lines " : NativeWaterObserverFactorSummary v18 frame=$frame "
        foreach($k in @('expected','completed','restored')){Need $r $k '46'}
        foreach($k in @('controlsExact','fullObserverExactOriginalRGBA','originalBaselineAccepted','productionAccepted','parityCertified')){Need $r $k '0'}
        Need $r 'fullObserverExactOriginalDepth' '1';Need $r 'noMismatchWaiver' '1'
    }
    $r=One $details ' : NativeWaterFragmentOwnershipPair v1 frame=26284 '
    Need $r 'same' '1';Need $r 'accepted' '1';Need $r 'globalObserverRGBAGateUnchanged' '1'
    $r=One $lines ' : NativeWaterDepthBoundaryGuardControlPoint v1 frame=26284 '
    Need $r 'pixel' '3713,1754';Need $r 'accepted' '1';Need $r 'sampledDepthDisagreementControl' '1';Need $r 'guardGlNativeControl' '1,2,1';Need $r 'candidateColorError' '0'
    $r=One $details ' : NativeWaterDepthSelection v1 frame=26284 .*api=gl sample=1 '
    Need $r 'cpuFloorTexel' '3713,1754';Need $r 'actualDepth' '1';Need $r 'floorMatches' '1';Need $r 'samplerRoundingNotCertified' '1'
    $r=One $details ' : NativeWaterDepthSelection v1 frame=26284 .*api=native sample=1 '
    Need $r 'cpuFloorTexel' '3713,1753';Need $r 'actualDepth' '0.998079836';Need $r 'floorMatches' '1';Need $r 'samplerRoundingNotCertified' '1'
    foreach($sample in @(0,1,2)){
        $r=One $details " : NativeWaterReverseDepthControl v1 frame=26284 .*\ssample=$sample "
        Need $r 'apiSampleMismatch' '0';Need $r 'exactFetchMismatch' '0';Need $r 'nativeLiteralExpressionMismatch' '0'
    }
    foreach($name in @('Literal','Gradient')){
        $r=One $details " : NativeWaterNormal${name}Control v1 frame=26284 "
        Need $r 'interpretable' '1';Need $r 'pixel' '3713,1754';Need $r 'originalError' '0.0482177734375';Need $r 'recoveredPoint' '0';Need $r 'fullObserverGateNotWaived' '1'
        Need $r $(if($name -eq 'Literal'){'candidateError'}else{'fineError'}) $r.originalError
    }
    $r=One $details ' : NativeWaterNormalLiteralControl v1 frame=27158 '
    Need $r 'pixel' '1218,1321';Need $r 'baselineAboveTolerance' '0';Need $r 'recoveredPoint' '0';Need $r 'selection' 'lod-effect-fallback'
    # Current small residual has a color report, not a private normal/depth cause measurement.
    Require (@($details | Where-Object {$_ -match ' : NativeWaterRawRaster v1 frame=27158 .*pixel=1495,1428 '}).Count -eq 0) 'Small remaining maximum still unclassified'
}
$lines=Get-Content -LiteralPath $Path;$details=Get-Content -LiteralPath $Residuals;Check $lines $details
$text=$lines -join "`n";$detailText=$details -join "`n";$rejected=0
foreach($pair in @(@('productFirstRGBACounterpartExact=1','productFirstRGBACounterpartExact=0'),@('invariantMaskUnchanged=494','invariantMaskUnchanged=492'),
    @('originalGuardedDepthExportRetained=1','originalGuardedDepthExportRetained=0'),@('candidateMismatches=95','candidateMismatches=96'),
    @('newMismatches=0','newMismatches=1'),@('candidateMaximum=0.0482177734375','candidateMaximum=NaN'),
    @('originalBaselineAccepted=0','originalBaselineAccepted=1'),@('productionAccepted=0','productionAccepted=1'),
    @('phase=5','phase=4'),@('sameCaptureIndependentCandidates=4','sameCaptureIndependentCandidates=3'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Mutation changed evidence';$failed=$false
    try{Check ($bad -split "`n") $details}catch{$failed=$true};Require $failed 'False live evidence rejected';++$rejected
}
foreach($pair in @(@('apiSampleMismatch=0','apiSampleMismatch=1'),@('recoveredPoint=0','recoveredPoint=1'),
    @('cpuFloorTexel=3713,1753','cpuFloorTexel=3713,1754'),@('globalObserverRGBAGateUnchanged=1','globalObserverRGBAGateUnchanged=0'))){
    $bad=$detailText.Replace($pair[0],$pair[1]);Require ($bad -cne $detailText) 'Residual mutation changed evidence';$failed=$false
    try{Check $lines ($bad -split "`n")}catch{$failed=$true};Require $failed 'False residual attribution rejected';++$rejected
}
foreach($bad in @(@{Rows=@($lines | Where-Object {$_ -notmatch 'GuardCandidateFrame v6 frame=26284 candidate=inactive '})},
    @{Rows=@($lines)+@($lines | Where-Object {$_ -match 'GuardCandidateSummary v6 frame=27158 candidate=product-first-rgb-only '})})){
    $failed=$false;try{Check $bad.Rows $details}catch{$failed=$true};Require $failed 'Missing/duplicate controls rejected';++$rejected
}
Write-Output "PASS liveRGBOnly=2 originalCounterpartRGBAExact=2 unchangedMask494=2 RGB138to95=1 RGB81to66=1 newMismatches=0 negativeControls=$rejected originalObserverGateUnwaived=1 remainingSmallCauseUnmeasured=1 productionAccepted=0"
