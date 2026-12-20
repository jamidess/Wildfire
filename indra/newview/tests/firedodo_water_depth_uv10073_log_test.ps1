# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_depth_uv10073_live_20261006.log'),
      [string]$GpuPath=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_depth_uv10073_gpu_20261006.log'))
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
# Capture-specific causal controls. This does not certify production parity.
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
    Require ($lines.Count -ge 250) 'Filtered current evidence; each required row is checked independently'
    foreach($line in $lines){Require ($line -match '\sframe=10073(?:\s|$)') 'Current frame only'}
    $r=One $lines ' : NativeWaterCompareOnce MEASURED '
    Need $r 'extent' '2341x1852'; Need $r 'precisionMatched' '1'; Need $r 'nativeMissing' '0'; Need $r 'tolerance' '0.002'
    # The UV intervention's region15 is NOT the independently selected residual.
    $r=One $lines ' : NativeWaterGuardResidualSelection v1 '
    Need $r 'pixel' '749,1656'; Need $r 'candidateSuppliesLocationOnly' '1'; Need $r 'originalNativeRGBRebound' '1'
    $point=@($lines|Where-Object{$_ -match '\bpixel=1913,1645(?:\s|$)'})
    $r=One $point ' : NativeWaterRawRasterGate v1 '
    Need $r 'accepted' '1'; Need $r 'exactGLRGBAError' '0'; Need $r 'exactNativeRGBError' '0'
    $r=One $point ' : NativeWaterFragmentOwnershipPair v1 '
    foreach($k in @('accepted','same','exactOriginalStoredRGBAMatches')){Need $r $k '1'}
    Need $r 'glPrimitive' '5777'; Need $r 'nativePrimitive' '5777'
    $r=One $point ' : NativeWaterVertexCloneGate v1 '; Need $r 'accepted' '1'; Need $r 'colorError' '0'; Need $r 'referenceError' '0'
    Need $r 'originalProgramVertexValuesUnobserved' '1'
    $r=One $point ' : NativeWaterCoordinateColorGate v1 '
    Need $r 'accepted' '1'; Need $r 'nativeColorError' '0'
    Require ((Numbers $r.glColorError)[0] -le .0005) 'Independent fresh GL color gate'
    $r=One $point ' : NativeWaterInterpolationGate v1 '
    foreach($k in @('accepted','exactGLColor','exactGLUV','exactFreshColorReferenceAndAllSixUVsRequired')){Need $r $k '1'}
    Need $r 'nativeRGBError' '0'; Need $r 'nativeUVError' '0'; Need $r 'nativeReferenceError' '0'
    $r=One $point ' : NativeWaterNativeLodNormalPoint v1 '
    Need $r 'apiExact' '1'; Need $r 'nativeLiteralMatchesImplicit' '1'; Need $r 'weightedLodContribution' '0,0,0'
    $r=One $point ' : NativeWaterWavePath v1 '
    foreach($k in @('apiAtGlExact','apiAtNativeExact','glLiteralMatchesImplicit','nativeLiteralMatchesImplicit','rawRasterAndFreshCoordinateColorGated','roundingAndCompilerPerturbationNotExcluded')){Need $r $k '1'}
    foreach($k in @('weightedApi','weightedGlResidual','weightedNativeResidual','weightedClosureResidual')){Need $r $k '0,0,0'}
    $reference=Numbers $r.referenceTexels; $wave=Numbers $r.waveOffsetTexels
    Require ([Math]::Abs($wave[0]) -gt .07 -and [Math]::Abs($reference[0]) -lt .001) 'Observed UV offset is primarily wave sampling, not reference term'
    Need $r 'extraGpuPasses' '0'; Need $r 'parityCertified' '0'
    for($sample=0;$sample -lt 3;++$sample){
        $r=One $point " : NativeWaterReverseDepthControl v1 .* sample=$sample "
        foreach($k in @('apiSampleMismatch','exactFetchMismatch','nativeLiteralExpressionMismatch','glLiteralExpressionMismatch')){Need $r $k '0'}
        Need $r 'nearestBoundaryNotCertified' '1'; Need $r 'fullExpressionAvailable' ([string][int]($sample -ne 1))
        if($sample -eq 2){Need $r 'glFullNativeFullDepth' '0.998751283,1'}
    }
    $r=One $point ' : NativeWaterDepthUvGuardControlPoint v1 '
    Need $r 'region' '15'
    foreach($k in @('measured','exactBaselinePacketAndRGB','unchangedNonTargetPreGuardInputs','accepted','sampledDepthDisagreementControl','negativePacketAndOriginalRGBAExactRequired','candidateAlphaExact','shorelineFadeUnchanged','literalUvOnlyAtGuard','originalRgbUvInputsRetained','nativeTextureSamplerAndMatrixOnly','controlSampledDepthMatchesGL','baselineVSBytecodeExact','singlePixelScissor','privateCompilerPerturbationNotExcluded')){Need $r $k '1'}
    foreach($k in @('literalZOnlyAtGuard','literalWarpZ','literalWaterZ','extraGLPasses','productionAccepted','parityCertified')){Need $r $k '0'}
    Need $r 'guardGlNativeControl' '2,1,2'; Need $r 'sampledWarpDepthGlNative' '0.998751283,1'
    Need $r 'nativeUv' '0.817195654,0.88848412'; Need $r 'glUv' '0.817164361,0.888475358'
    Need $r 'controlSampledDepth' '0.998751283'; Need $r 'controlReconstructedZ' '-74.2827988'
    $base=(Numbers $r.baselineColorError)[0]; $candidate=(Numbers $r.candidateColorError)[0]
    Require ($base -gt .011 -and $candidate -ge 0 -and $candidate -lt .00002 -and $candidate -lt .002) 'Local native-UV intervention recovers original color within unchanged threshold'
    # Native matrix reconstruction is close to, but NOT an injected copy of GL Z.
    $z=Numbers $r.warpZGlNative; Require ([Math]::Abs($z[0]-(Numbers $r.controlReconstructedZ)[0]) -gt .001) 'No GL Z injection'
    $r=One $lines ' : NativeWaterDepthUvGuardControlSummary v1 '
    foreach($k in @('eligible','measured','accepted','rawRasterColorGated','productionDefaultUnchanged','unequalSampledWarpDepthRequired')){Need $r $k '1'}
    Need $r 'passes' '2'; Need $r 'pixel' '1913,1645'; Need $r 'epsilonUnchanged' '.05'
    Need $r 'bound' 'one-pixel-two-retired-passes'; Need $r 'nativeFoldedMeasured' '0'; Need $r 'nativeFoldedAccepted' '0'
    $r=One $lines ' : NativeWaterDepthUvGuardControlBatchSummary v1 '
    foreach($k in @('selectedUnique','measured','accepted','pointBound','duplicatesExcluded','unavailableIsNotAgreement')){Need $r $k '1'}
    Need $r 'retiredInjectionPasses' '2'; Need $r 'perPointInjectionPassBound' '2'; Need $r 'perPointCalculationPassBound' '0'
    $r=One $lines ' : NativeWaterGuardCandidateFrame v6 .* phase=4 '
    Need $r 'exactPlaneBits' '494'; Need $r 'baselineMismatches' '210'; Need $r 'candidateMismatches' '201'
    Need $r 'recoveredMismatches' '10'; Need $r 'newMismatches' '1'; Need $r 'changedDepth' '0'; Need $r 'productionAccepted' '0'
    $r=One $lines ' : NativeWaterOriginalViewportSummary v1 '
    Need $r 'geometryAdmitted' '0'; Need $r 'changedDepth' '1322'; Need $r 'outsideMaskChangedRGB' '1418'
    Need $r 'baselineMismatches' '210'; Need $r 'candidateMismatches' '125'; Need $r 'recoveredMismatches' '133'; Need $r 'newMismatches' '48'
    Need $r 'productionAccepted' '0'; Require (210-133+48 -eq 125) 'Net reduction cannot waive new errors'
    $r=One $lines ' : NativeWaterReflectionStagesSummary v2 '
    Need $r 'eligible' '2'; Need $r 'accepted' '2'; Need $r 'completedPasses' '6'; Need $r 'retiredReadbacksReused' '1'
    $r=One $lines ' : NativeWaterOriginalRestoreSummary v1 '
    Need $r 'accepted' '1'; Need $r 'originalBaselineAccepted' '0'; Need $r 'restorationCannotWaiveObserverMismatch' '1'
    $r=One $lines ' : NativeWaterObserverFactorSummary v18 '
    Need $r 'completed' '46'; Need $r 'restored' '46'; Need $r 'fullObserverExactOriginalRGBA' '0'; Need $r 'fullObserverExactOriginalDepth' '1'
}
$lines=@(Get-Content -LiteralPath $Path)
& (Join-Path $PSScriptRoot 'firedodo_water_original_viewport_log_test.ps1') -Path $Path
Check $lines
$text=$lines -join "`n"; $rejected=0
foreach($p in @(@('frame=10073','frame=41534'),@('extent=2341x1852','extent=3841x1978'),
    @('pixel=1913,1645','pixel=749,1656'),@('exactBaselinePacketAndRGB=1','exactBaselinePacketAndRGB=0'),
    @('unchangedNonTargetPreGuardInputs=1','unchangedNonTargetPreGuardInputs=0'),@('candidateAlphaExact=1','candidateAlphaExact=0'),
    @('literalUvOnlyAtGuard=1','literalUvOnlyAtGuard=0'),@('literalWarpZ=0','literalWarpZ=1'),@('literalWaterZ=0','literalWaterZ=1'),
    @('originalRgbUvInputsRetained=1','originalRgbUvInputsRetained=0'),@('nativeTextureSamplerAndMatrixOnly=1','nativeTextureSamplerAndMatrixOnly=0'),
    @('controlSampledDepth=0.998751283','controlSampledDepth=1'),@('controlReconstructedZ=-74.2827988','controlReconstructedZ=NaN'),
    @('guardGlNativeControl=2,1,2','guardGlNativeControl=2,1,1'),@('candidateColorError=1.52587891e-05','candidateColorError=.003'),
    @('baselineVSBytecodeExact=1','baselineVSBytecodeExact=0'),@('singlePixelScissor=1','singlePixelScissor=0'),
    @('epsilonUnchanged=.05','epsilonUnchanged=.1'),@('retiredInjectionPasses=2','retiredInjectionPasses=3'),
    @('originalNativeRGBRebound=1','originalNativeRGBRebound=0'),@('fullExpressionAvailable=0','fullExpressionAvailable=1'),
    @('apiSampleMismatch=0','apiSampleMismatch=1'),@('apiAtGlExact=1','apiAtGlExact=0'),
    @('weightedLodContribution=0,0,0','weightedLodContribution=1,0,0'),@('newMismatches=48','newMismatches=0'),
    @('newMismatches=1 ','newMismatches=0 '),@('geometryAdmitted=0','geometryAdmitted=1'),
    @('productionAccepted=0','productionAccepted=1'),@('fullObserverExactOriginalRGBA=0','fullObserverExactOriginalRGBA=1'))){
    $bad=$text.Replace($p[0],$p[1]); Require ($bad -cne $text) 'Mutation changed evidence'
    $failed=$false; try{Check ($bad -split "`n")}catch{$failed=$true}; Require $failed "Reject altered evidence $($p[0])"; ++$rejected
}
foreach($kind in @('missing','duplicate')){
    $row=@($lines|Where-Object{$_ -match ' : NativeWaterDepthUvGuardControlPoint v1 '})
    $bad=if($kind -eq 'missing'){@($lines|Where-Object{$_ -notmatch ' : NativeWaterDepthUvGuardControlPoint v1 '})}else{$lines+$row}
    $failed=$false; try{Check $bad}catch{$failed=$true}; Require $failed 'Unique intervention point'; ++$rejected
}
function SameFloatVector([string]$a,[string]$b,[int]$count){
    $x=Numbers $a; $y=Numbers $b; Require ($x.Count -eq $count -and $y.Count -eq $count) 'Exact bounded vector'
    for($c=0;$c -lt $count;++$c){
        $xb=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$x[$c]),0)
        $yb=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$y[$c]),0)
        Require ($xb -eq $yb) 'Captured float32 bits retained'
    }
}
function CheckGpu($capture,$gpu){
    Require (@($gpu|Where-Object{$_ -match 'FAIL|error C[0-9]|Warning: truncated'}).Count -eq 0) 'Complete successful GPU stdout'
    $r=One $gpu '^Residual10073Input '
    Need $r 'frame' '10073'; Need $r 'extent' '2341,1852'; Need $r 'pixel' '1913,1645'; Need $r 'primitive' '5777'
    Need $r 'draw' '1'; Need $r 'local' '2705'; Need $r 'vertices' '3'; Need $r 'originalShadersUnobserved' '1'
    $point=@($capture|Where-Object{$_ -match '\bpixel=1913,1645(?:\s|$)'})
    for($v=0;$v -lt 3;++$v){
        $saved=One $point " : NativeWaterD3D12VertexPair v1 .* vertex=$v "
        $actual=One $gpu "^Residual10073Vertex vertex=$v "
        foreach($api in @('gl','native')){SameFloatVector $saved["${api}Clip"] $actual["${api}Clip"] 4}
        foreach($api in @('gl','native')){
            $uv=@(); for($wave=0;$wave -lt 3;++$wave){
                $saved=One $point " : NativeWaterVertexWavePair v1 .* vertex=$v wave=$wave "
                $uv+=$saved["${api}VertexUV"]
            }; SameFloatVector ($uv -join ',') $actual["${api}UV"] 6
        }
    }
    for($a=0;$a -lt 2;++$a){
        $api=if($a -eq 0){'GL'}else{'D3D12'}; $name=if($a -eq 0){'gl'}else{'native'}
        $uv=@(); for($wave=0;$wave -lt 3;++$wave){
            $saved=One $point " : NativeWaterVertexWavePair v1 .* vertex=0 wave=$wave "
            $uv+=$saved["${name}FragmentUV"]
        }
        $anchor=One $gpu "^Residual10073Anchor api=$api "
        Need $anchor 'allSixUVExact' '1'; Need $anchor 'originalCompilerEquivalenceUnproven' '1'
        SameFloatVector ($uv -join ',') $anchor.originalUV 6
        SameFloatVector $anchor.originalUV $anchor.freshUV 6
        for($combination=0;$combination -lt 4;++$combination){
            $control=One $gpu "^Residual10073ViewportControl combination=$combination api=$api "
            foreach($k in @('WPreserving','fixedWholeTriangleTransform','inputUVNotChanged','actualExtentUsed','originalDepthAndSceneRGBNotCertified','originalShadersUnobserved')){Need $control $k '1'}
            Need $control 'productionAccepted' '0'; Need $control 'localRasterDepthDelta' '0'
            $before=(Numbers $control.originalUVError)[0]; $after=(Numbers $control.candidateUVError)[0]
            if($a -eq 0){Need $control 'originalPacketExact' '1'; Require ($before -eq 0 -and $after -eq 0) 'GL packet-exact idempotence'}
            else{Need $control 'originalPacketExact' '0'; Require ($before -gt .02 -and $after -ge 0 -and $after -lt .000005) 'Independent UV control recovery, not scene RGB proof'}
        }
    }
    Require (@($gpu|Where-Object{$_ -match '^WaterLiteral v1 frame=10073 .* setup=(0|6) .* plane=[0-4] '}).Count -eq 80) 'Both APIs/eight variants/five complete packets'
    Require (@($gpu|Where-Object{$_ -match '^Residual10073Quad .* covered=0 skippedIsNotAgreement=1 '}).Count -eq 16) 'Uncovered neighbors unavailable, not agreement'
    $r=One $gpu '^PASS '
    Need $r 'emittedClipsExact' '24'; Need $r 'selectedScissorExact' '8'; Need $r 'originalUVAnchorsExact' '2'
    Need $r 'coveredQuadPixels' '16'; Need $r 'uncoveredQuadPixels' '16'; Need $r 'textureNotReplayed' '1'
    Need $r 'debugLayerErrors' '0'; Need $r 'productionAccepted' '0'; Need $r 'parityCertified' '0'
}
$gpu=@(Get-Content -LiteralPath $GpuPath); CheckGpu $lines $gpu
$gpuText=$gpu -join "`n"; $gpuRejected=0
foreach($p in @(@('frame=10073','frame=22605'),@('extent=2341,1852','extent=3841,1978'),
    @('pixel=1913,1645','pixel=749,1656'),@('primitive=5777','primitive=5778'),
    @('glClip=413.664306640625','glClip=413.664337158203125'),
    @('allSixUVExact=1','allSixUVExact=0'),@('originalUVAnchorsExact=2','originalUVAnchorsExact=1'),
    @('candidateUVError=3.814697265625e-06','candidateUVError=NaN'),@('localRasterDepthDelta=0','localRasterDepthDelta=.000001'),
    @('originalPacketExact=1','originalPacketExact=0'),@('inputUVNotChanged=1','inputUVNotChanged=0'),
    @('originalDepthAndSceneRGBNotCertified=1','originalDepthAndSceneRGBNotCertified=0'),
    @('textureNotReplayed=1','textureNotReplayed=0'),@('debugLayerErrors=0','debugLayerErrors=1'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'))){
    $bad=$gpuText.Replace($p[0],$p[1]); Require ($bad -cne $gpuText) 'GPU mutation changed evidence'
    $failed=$false; try{CheckGpu $lines ($bad -split "`n")}catch{$failed=$true}; Require $failed "Reject changed GPU evidence $($p[0])"; ++$gpuRejected
}
foreach($kind in @('missing','duplicate')){
    $row=@($gpu|Where-Object{$_ -match '^Residual10073Anchor api=GL '})
    $bad=if($kind -eq 'missing'){@($gpu|Where-Object{$_ -notmatch '^Residual10073Anchor api=GL '})}else{$gpu+$row}
    $failed=$false; try{CheckGpu $lines $bad}catch{$failed=$true}; Require $failed 'Unique GPU anchor'; ++$gpuRejected
}
Write-Output "[PASS] Frame10073: native depth-UV intervention exact negative/non-target inputs/alpha; local RGB recovery; $rejected changed/missing/duplicate controls rejected"
Write-Output "[PASS] Isolated GL/D3D12 replay: exact captured clip/varying bits, both six-UV anchors, fixed viewport controls, $gpuRejected invalid/missing/duplicate cases rejected"
Write-Output '[PASS] Guard point1913,1645 is not residual749,1656; admitted wave-UV trace, no literal depth/Z injection; global observer/viewport/new-error gates remain rejected; production unchanged'
