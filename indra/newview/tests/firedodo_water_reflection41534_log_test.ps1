# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_reflection41534_live_20261006.log'))
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
# Capture-specific evidence regression, not a general parity certificate.
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){
    $r=@{}; foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
        $k=$m.Groups[1].Value; Require (-not $r.ContainsKey($k)) "Duplicate $k"; $r[$k]=$m.Groups[2].Value
    }; return $r
}
function One($lines,[string]$pattern){
    $a=@($lines|Where-Object{$_ -match $pattern}); Require ($a.Count -eq 1) "Unique $pattern"; return (Fields $a[0])
}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Numbers([string]$s){return @($s.Split(',')|ForEach-Object{
    $n=0.0; Require ([double]::TryParse($_,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Number'
    Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n)) 'Finite'; $n
})}
function Check($lines){
    Require ($lines.Count -ge 150) 'Curated capture; required rows checked individually below'
    foreach($line in $lines){Require ($line -match '\sframe=41534(?:\s|$)') 'Current frame only'}
    $r=One $lines ' : NativeWaterCompareOnce MEASURED '; Need $r 'extent' '2341x1852'; Need $r 'precisionMatched' '1'; Need $r 'nativeMissing' '0'
    $pixels=@('1270,1481','1613,1469'); $volumes=@('16','22','27','26','0','0')
    for($role=0;$role -lt 2;++$role){
        $region=-1-$role; $point=@($lines|Where-Object{$_ -match "\bregion=$region(?:\s|$)"})
        $r=One $point ' : NativeWaterReflectionGLSchedule v2 '
        Need $r 'pixel' $pixels[$role]; Need $r 'attempts' ([string]($role+1))
        foreach($k in @('scheduled','baseObserved','providerComplete','fixedWorstResidualRoles','failedSlotNotReplaced')){Need $r $k '1'}
        Need $r 'pointBound' '2'; Need $r 'glPassesPerPoint' '15'; Need $r 'nativePassesPerPoint' '3'; Need $r 'productionAccepted' '0'
        $r=One $point ' : NativeWaterReflectionGLAdmission v2 '
        foreach($k in @('complete','exactColor','exactTerm','unavailableIsNotAgreement')){Need $r $k '1'}
        $r=One $point ' : NativeWaterReflectionAdmission v2 '
        foreach($k in @('nativePacketValid','exactNativeColor','exactNativeTerm','accepted','failedProbeIsNotAgreement')){Need $r $k '1'}
        Need $r 'completedPasses' '3'
        $r=One $point ' : NativeWaterReflectionPointSummary v2 '
        Need $r 'eligible' '1'; Need $r 'accepted' '1'; Need $r 'aborted' '0'; Need $r 'completedPasses' '3'
        $r=One $point ' : NativeWaterReflectionStages v2 '
        Need $r 'pixel' $pixels[$role]; Need $r 'accepted' '1'; Need $r 'glCount' '6'; Need $r 'nativeCount' '6'
        foreach($k in @('orderedSelectionEqual','originalRawColorGated','globalObserverGateNotWaived','originalNotRebased','perCubeSamplingUnobserved','postProbeEffectsUnobserved')){Need $r $k '1'}
        Need $r 'attribution' 'unclassified'; Need $r 'parityCertified' '0'
        $gl=Numbers $r.glRadiance; $native=Numbers $r.nativeRadiance
        Require ($gl.Count -eq 3 -and $native.Count -eq 3) 'Radiance RGB'
        for($c=0;$c -lt 3;++$c){Require ([Math]::Abs($native[$c]-$gl[$c]) -lt .00004) 'Small measured aggregate radiance difference; not cube parity'}
        Require (@($point|Where-Object{$_ -match ' : NativeWaterReflectionSelection v2 '}).Count -eq 6) 'All ordered selection rows'
        for($slot=0;$slot -lt 6;++$slot){
            $r=One $point " : NativeWaterReflectionSelection v2 .* slot=$slot "
            Need $r 'glVolumeIndex' $volumes[$slot]; Need $r 'nativeVolumeIndex' $volumes[$slot]
            Need $r 'orderedDuplicatePreserved' '1'; Need $r 'cubeLayerUnobserved' '1'
        }
    }
    $r=One $lines ' : NativeWaterReflectionStagesSummary v2 '
    Need $r 'eligible' '2'; Need $r 'accepted' '2'; Need $r 'completedPasses' '6'; Need $r 'pointBound' '2'; Need $r 'passBound' '6'
    foreach($k in @('retiredReadbacksReused','unavailableIsNotAgreement','globalObserverGateNotWaived')){Need $r $k '1'}
    Need $r 'productionAccepted' '0'
    $r=One $lines ' : NativeWaterGuardResidualSelection v1 '; Need $r 'pixel' '1613,1469'
    foreach($k in @('selected','candidateAccepted','candidateSuppliesLocationOnly','originalRGBABitsRequired','originalNativeRGBRebound','originalTermGatesUnchanged','fullObserverGateNotWaived')){Need $r $k '1'}
    Need $r 'originalBaselineError' '0.0103759765625'; Need $r 'pointBoundUnchanged' '17'
    $point=@($lines|Where-Object{$_ -match '\bpixel=1613,1469(?:\s|$)'})
    $r=One $point ' : NativeWaterRawRasterGate v1 '; Need $r 'accepted' '1'; Need $r 'exactGLRGBAError' '0'; Need $r 'exactNativeRGBError' '0'
    $r=One $point ' : NativeWaterFragmentOwnershipPair v1 '; Need $r 'accepted' '1'; Need $r 'same' '1'; Need $r 'exactOriginalStoredRGBAMatches' '1'
    Need $r 'glPrimitive' '14907'; Need $r 'nativePrimitive' '14907'
    # Failed fresh-coordinate probes must remain failures, not zero-delta evidence.
    $r=One $point ' : NativeWaterVertexCloneGate v1 '; Need $r 'accepted' '0'; Require ((Numbers $r.colorError)[0] -gt .01) 'Clone color gate rejected'
    $r=One $point ' : NativeWaterCoordinateColorGate v1 '; Need $r 'accepted' '0'; Need $r 'nativeColorError' '0'; Require ((Numbers $r.glColorError)[0] -gt .01) 'GL coordinate color gate rejected'
    Require (@($point|Where-Object{$_ -match ' : NativeWater(NativeLodNormalPoint|WavePath) v1 '}).Count -eq 0) 'Unavailable coordinate controls are not agreement'
    $r=One $point ' : NativeWaterProductionTerms v1 '
    Require ((Numbers $r.replayColorError)[0] -le .0005 -and (Numbers $r.compositionError)[0] -le .0005) 'Local term replay admitted'
    Require ((Numbers $r.nativeMinusGLRefraction)[0] -gt .026) 'Observed refraction term dominates current residual'
    foreach($k in @('nativeMinusGLReflection','nativeMinusGLDirect')){foreach($v in (Numbers $r[$k])){Require ([Math]::Abs($v) -lt .000003) 'Small nonrefraction terms'}}
    Need $r 'nativeMinusGLFade' '0'; Need $r 'attribution' 'unclassified'; Need $r 'parityCertified' '0'
    for($sample=0;$sample -lt 3;++$sample){
        $r=One $point " : NativeWaterReverseDepthControl v1 .* sample=$sample "
        foreach($k in @('apiSampleMismatch','exactFetchMismatch','nativeLiteralExpressionMismatch','glLiteralExpressionMismatch')){Need $r $k '0'}
        Need $r 'nearestBoundaryNotCertified' '1'; Need $r 'fullExpressionAvailable' ([string][int]($sample -ne 1))
        if($sample -eq 2){Need $r 'sharedTexel' '1607,1468'; Need $r 'glFullNativeFullDepth' '0.998152316,0.998152137'}
    }
    $r=One $point ' : NativeWaterDepthBoundaryGuardControlPoint v1 '
    foreach($k in @('measured','exactBaselinePacketAndRGB','unchangedNonTargetPreGuardInputs','accepted','sampledDepthDisagreementControl','candidateAlphaExact','literalZOnlyAtGuard','shorelineFadeUnchanged','literalWarpZ','baselineVSBytecodeExact','singlePixelScissor','privateCompilerPerturbationNotExcluded')){Need $r $k '1'}
    Need $r 'literalWaterZ' '0'; Need $r 'guardGlNativeControl' '1,2,1'; Need $r 'candidateColorError' '0'; Need $r 'baselineColorError' '0.0103759766'
    $margin=Numbers $r.guardMarginGlNative; Require ($margin.Count -eq 2 -and $margin[0] -gt 0 -and $margin[1] -lt 0) 'Guard boundary crossed'
    Need $r 'parityCertified' '0'
    $r=One $lines ' : NativeWaterDepthBoundaryGuardControlSummary v1 '
    Need $r 'accepted' '1'; Need $r 'passes' '2'; Need $r 'epsilonUnchanged' '.05'; Need $r 'productionDefaultUnchanged' '1'
    Need $r 'unequalSampledWarpDepthRequired' '1'; Need $r 'nativeFoldedMeasured' '0'
    $r=One $lines ' : NativeWaterOriginalViewportSummary v1 '
    Need $r 'geometryAdmitted' '0'; Need $r 'changedDepth' '709'; Need $r 'outsideMaskChangedRGB' '1374'
    Need $r 'baselineMismatches' '46'; Need $r 'candidateMismatches' '45'; Need $r 'newMismatches' '37'; Need $r 'recoveredMismatches' '38'; Need $r 'productionAccepted' '0'
    Require (46-38+37 -eq 45) 'Independent mismatch count balance; net reduction is not admission'
    $r=One $lines ' : NativeWaterOriginalRestoreSummary v1 '; Need $r 'accepted' '1'; Need $r 'originalBaselineAccepted' '0'; Need $r 'restorationCannotWaiveObserverMismatch' '1'
    $r=One $lines ' : NativeWaterObserverFactorSummary v18 '; Need $r 'completed' '46'; Need $r 'restored' '46'; Need $r 'fullObserverExactOriginalRGBA' '0'; Need $r 'fullObserverExactOriginalDepth' '1'
}
$lines=Get-Content -LiteralPath $Path
& (Join-Path $PSScriptRoot 'firedodo_water_original_viewport_log_test.ps1') -Path $Path
Check $lines
$text=$lines -join "`n"; $rejected=0
foreach($p in @(@('frame=41534','frame=36357'),@('providerComplete=1','providerComplete=0'),@('exactTerm=1','exactTerm=0'),
    @('exactNativeColor=1','exactNativeColor=0'),@('orderedSelectionEqual=1','orderedSelectionEqual=0'),@('nativeVolumeIndex=0','nativeVolumeIndex=1'),
    @('perCubeSamplingUnobserved=1','perCubeSamplingUnobserved=0'),@('completedPasses=6','completedPasses=3'),@('pointBound=2','pointBound=3'),
    @('originalNativeRGBRebound=1','originalNativeRGBRebound=0'),@('exactGLRGBAError=0','exactGLRGBAError=.01'),@('colorError=0.010416','colorError=0'),
    @('glColorError=0.0104212','glColorError=0'),@('nativeMinusGLRefraction=0.0264606','nativeMinusGLRefraction=0'),
    @('fullExpressionAvailable=0','fullExpressionAvailable=1'),@('apiSampleMismatch=0','apiSampleMismatch=1'),
    @('exactBaselinePacketAndRGB=1','exactBaselinePacketAndRGB=0'),@('unchangedNonTargetPreGuardInputs=1','unchangedNonTargetPreGuardInputs=0'),
    @('candidateColorError=0 ','candidateColorError=.01 '),@('literalWaterZ=0','literalWaterZ=1'),@('guardGlNativeControl=1,2,1','guardGlNativeControl=1,2,2'),
    @('epsilonUnchanged=.05','epsilonUnchanged=.1'),@('geometryAdmitted=0','geometryAdmitted=1'),@('newMismatches=37','newMismatches=0'),
    @('productionAccepted=0','productionAccepted=1'),@('fullObserverExactOriginalRGBA=0','fullObserverExactOriginalRGBA=1'))){
    $bad=$text.Replace($p[0],$p[1]); Require ($bad -cne $text) 'Mutation changed evidence'
    $failed=$false; try{Check ($bad -split "`n")}catch{$failed=$true}; Require $failed "Reject altered evidence $($p[0])"; ++$rejected
}
foreach($kind in @('missing','duplicate')){
    $row=@($lines|Where-Object{$_ -match ' : NativeWaterReflectionStagesSummary v2 '})
    $bad=if($kind -eq 'missing'){@($lines|Where-Object{$_ -notmatch ' : NativeWaterReflectionStagesSummary v2 '})}else{$lines+$row}
    $failed=$false; try{Check $bad}catch{$failed=$true}; Require $failed 'Unique summary'; ++$rejected
}
Write-Output "[PASS] Frame41534: both fixed reflection roles exact-color/term gated; ordered duplicate selections retained; $rejected altered/missing/duplicate cases rejected"
Write-Output '[PASS] Residual1613,1469: refraction guard boundary counterfactual error0; literal depth sampling agrees at shared UV; fresh-coordinate/full-observer gates rejected; viewport new37/D32/outside-mask rejected; no production parity claim'
