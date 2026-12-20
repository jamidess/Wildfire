# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_guard_residual22605_20261006.log'),
      [string]$Gpu=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_residual22605_gpu_20261006.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){$r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value};return $r}
function One($lines,[string]$pattern){$a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Numbers([string]$s){return @($s.Split(',')|ForEach-Object{
    $n=0.0;Require ([double]::TryParse($_,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Number'
    Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n)) 'Finite';$n})}
function ExactFloatArrays([string]$a,[string]$b){$aa=Numbers $a;$bb=Numbers $b;Require ($aa.Count -eq $bb.Count) 'Vector length'
    for($c=0;$c -lt $aa.Count;++$c){Require ([BitConverter]::ToInt32([BitConverter]::GetBytes([single]$aa[$c]),0) -eq
        [BitConverter]::ToInt32([BitConverter]::GetBytes([single]$bb[$c]),0)) 'Exact captured float32 input'} }
function WavePair([string]$value,[int]$wave){return (($value.Split(','))[(2*$wave)..(2*$wave+1)] -join ',')}
function SingleBits([double]$n){return [BitConverter]::ToInt32([BitConverter]::GetBytes([single]$n),0)}
function ViewportModel($gpuLines,[int]$combination,[bool]$native){
    $x=@();$y=@();$w=@();$uv=@()
    for($v=0;$v -lt 3;++$v){$r=One $gpuLines "^Residual22605Vertex vertex=$v "
        $clip=Numbers $r.glClip;$w+=,$clip[3]
        $nx=[single]($clip[0]/$clip[3]);$ny=[single]($clip[1]/$clip[3])
        $px=[single]($nx*1170.5);$wx=[single]($px+1170.5)
        $py=[single]($(if($native){-$ny}else{$ny})*926);$wy=[single]($py+926)
        $x+=,([Math]::Round([double]$wx*256,[MidpointRounding]::ToEven)/256)
        $ys=[Math]::Round([double]$wy*256,[MidpointRounding]::ToEven)/256
        $y+=,$(if($native){1852-$ys}else{$ys})
        $uv+=,@(Numbers $(if($combination -eq 1 -or $combination -eq 2){$r.nativeUV}else{$r.glUV}))
    }
    $area=($y[1]-$y[2])*($x[0]-$x[2])+($x[2]-$x[1])*($y[0]-$y[2]);Require ([Math]::Abs($area) -gt 1e-12) 'Fixed nondegenerate setup'
    $l0=(($y[1]-$y[2])*(454.5-$x[2])+($x[2]-$x[1])*(1569.5-$y[2]))/$area
    $l1=(($y[2]-$y[0])*(454.5-$x[2])+($x[0]-$x[2])*(1569.5-$y[2]))/$area
    $lambda=@($l0,$l1)
    $lambda+=1-$lambda[0]-$lambda[1];$den=0.0;$sum=@(0.0,0.0,0.0,0.0,0.0,0.0)
    for($v=0;$v -lt 3;++$v){Require ($lambda[$v] -gt 0) 'Selected location retained';$q=$lambda[$v]/$w[$v];$den+=$q
        for($c=0;$c -lt 6;++$c){$sum[$c]+=$q*$uv[$v][$c]}}
    for($c=0;$c -lt 6;++$c){$sum[$c]/=$den};return @{x=$x;y=$y;uv=$sum;den=$den}
}
function Check($lines,$gpuLines){
    Require ($lines.Count -gt 50) 'Nonempty original capture'
    foreach($line in $lines){Require ($line -match '\sframe=22605(?:\s|$)') 'Second capture only; no accidental maximized capture'}
    $r=One $lines ' : NativeWaterCompareOnce MEASURED ';Need $r 'extent' '2341x1852';Need $r 'precisionMatched' '1'
    Need $r 'nativeMissing' '0';Need $r 'sceneFiltersColorDepthExclusion' '1,0,1';Need $r 'parityCertified' '0'
    Require (@($lines|Where-Object{$_ -match ' : NativeWaterGuardCandidateFrame v6 '}).Count -eq 6) 'Six original guard phases'
    $names=@('inactive','rounded-f32-via-double','raster-reference-raw-w-reciprocal','product-first-f32','product-first-rgb-only','original-restore')
    $rows=@();for($phase=0;$phase -lt 6;++$phase){
        $r=One $lines " : NativeWaterGuardCandidateFrame v6 .*candidate=$($names[$phase]) ";$rows+=,$r
        Need $r 'phase' "$phase";Need $r 'requiredInvariantBits' '494';Need $r 'epsilonUnchanged' '.05';Need $r 'controlsExact' '1'
        foreach($k in @('retired','readable','sameCaptureFixedMask','originalNotRebased','originalPreGuardRefractionUvUnchanged')){Need $r $k '1'}
        foreach($k in @('alphaChanges','fadeChanges','coverageAdded','coverageLost','changedDepth','productionAccepted','parityCertified')){Need $r $k '0'}
        if($phase -eq 0 -or $phase -eq 5){Need $r 'exactPlaneBits' '511';Need $r 'measured' '0';continue}
        Need $r 'exactPlaneBits' '494';Need $r 'measured' '1';Need $r 'baselineMismatches' '51';Need $r 'baselineMaximum' '0.028076171875'
        Need $r 'candidateMismatches' (@('49','54','44','44')[$phase-1]);Need $r 'recoveredMismatches' (@('4','4','7','7')[$phase-1])
        Need $r 'newMismatches' (@('2','7','0','0')[$phase-1])
        Require (51-[int]$r.recoveredMismatches+[int]$r.newMismatches -eq [int]$r.candidateMismatches) 'Independent count balance'
        $s=One $lines " : NativeWaterGuardCandidateSummary v6 .*candidate=$($names[$phase]) "
        foreach($k in @('negativeAccepted','activeInvariantsAccepted','originalNinePlaneRestoreAccepted','accepted','fixedScheduleNoViewportSelection')){Need $s $k '1'}
        Need $s 'invariantMaskUnchanged' '494';Need $s 'thresholdUnchanged' '.002';Need $s 'sameCaptureIndependentCandidates' '4'
        foreach($plane in @(1,2,5,6,7,8)){
            $p=One $lines " : NativeWaterGuardCandidatePlane v6 .*candidate=$($names[$phase]) phase=$phase plane=$plane "
            Need $p 'bitExact' '1';Need $p 'changedComponents' '0';Need $p 'changedRGBA' '0,0,0,0';Need $p 'maximumDelta' '0';Need $p 'noEpsilonWaiver' '1'
        }
    }
    $product=$rows[3];$rgb=$rows[4]
    foreach($k in @('changedRGB','outsideMaskChangedRGB','candidateMaximum','candidateMismatches','newMismatches','recoveredMismatches')){Need $rgb $k $product[$k]}
    foreach($k in @('productFirstFixedSchedule','originalGuardedDepthExportRetained','productFirstRGBACounterpartRequired','productFirstRGBACounterpartExact')){Need $rgb $k '1'}
    Need $rgb 'changedRGB' '14';Need $rgb 'outsideMaskChangedRGB' '6';Need $rgb 'candidateMaximum' '0.00537109375'
    $r=One $lines ' : NativeWaterGuardCandidatePoint v6 .*candidate=product-first-rgb-only selection=candidate-maximum '
    Need $r 'pixel' '454,1569';Need $r 'baselineError' $rgb.candidateMaximum;Need $r 'candidateError' $rgb.candidateMaximum;Need $r 'interior' '1'
    $r=One $lines ' : NativeWaterGuardResidualSelection v1 '
    foreach($k in @('selected','candidateAccepted','candidateSuppliesLocationOnly','originalRGBABitsRequired','originalNativeRGBRebound','originalTermGatesUnchanged','fullObserverGateNotWaived')){Need $r $k '1'}
    Need $r 'pixel' '454,1569';Need $r 'originalBaselineError' $rgb.candidateMaximum;Need $r 'pointBoundUnchanged' '17'
    $r=One $lines ' : NativeWaterUvProbeAdmissionSummary v1 ';foreach($k in @('expected','queued','bound')){Need $r $k '17'}
    Need $r 'rejected' '0';Need $r 'admittedGuardResidualPrioritySecond' '1';Need $r 'foldedWorstPrioritySecond' '0'
    $r=One $lines ' : NativeWaterOriginalReplaySummary v1 ';Need $r 'expected' '2';Need $r 'completed' '2';Need $r 'accepted' '1';Need $r 'immutableOriginalBaseline' '1'
    $r=One $lines ' : NativeWaterOriginalRestoreSummary v1 ';Need $r 'accepted' '1';Need $r 'originalBaselineAccepted' '0';Need $r 'restorationCannotWaiveObserverMismatch' '1'
    $r=One $lines ' : NativeWaterObserverFactorSummary v18 ';foreach($k in @('expected','completed','restored')){Need $r $k '46'}
    foreach($k in @('controlsExact','fullObserverExactOriginalRGBA','originalBaselineAccepted','productionAccepted','parityCertified')){Need $r $k '0'}
    Need $r 'fullObserverExactOriginalDepth' '1';Need $r 'noMismatchWaiver' '1'
    $r=One $lines ' : NativeWaterPrimitiveFrameBaseline v1 ';Need $r 'exactOriginalRGBAAndDepth' '0';Need $r 'exactOriginalRGBA' '0';Need $r 'exactOriginalDepth' '1'
    Need $r 'originalRawBaselineRequired' '1'
    $r=One $lines ' : NativeWaterPrimitiveStageSummary v1 ';Need $r 'stage' '0';Need $r 'controlAccepted' '1';Need $r 'exactFullColor' '1';Need $r 'changed' '0'
    $r=One $lines ' : NativeWaterFragmentOwnershipPair v1 ';Need $r 'same' '1';Need $r 'accepted' '1';Need $r 'glPrimitive' '14733';Need $r 'nativePrimitive' '14733'
    Need $r 'globalObserverRGBAGateUnchanged' '1';Need $r 'compilerPerturbationNotExcluded' '1'
    $r=One $lines ' : NativeWaterInterpolationGate v1 ';Need $r 'accepted' '1';Need $r 'exactGLUV' '1';Need $r 'nativeUVError' '0';Need $r 'privateCompilerPerturbationNotExcluded' '1'
    $r=One $lines ' : NativeWaterRefractionInputs v1 .*\splane=2 ';Need $r 'gl' '1,-1024.50024,1,-1024.50024';Need $r 'native' $r.gl;Need $r 'guardMismatch' '0'
    for($sample=0;$sample -lt 3;++$sample){$r=One $lines " : NativeWaterDepthControl v1 .*\ssample=$sample "
        Need $r 'glSampleFetch' '1,1';Need $r 'nativeSampleLoad' '1,1';Need $r 'nativeMinusGLSampleFetch' '0,0'}
    $r=One $lines ' : NativeWaterNativeLodNormalPoint v1 ';Need $r 'weightedLodContribution' '0,0,0';Need $r 'weightedRemainingResidual' '0,0,0'
    $r=One $lines ' : NativeWaterWavePath v1 ';foreach($k in @('apiAtGlExact','apiAtNativeExact','glLiteralMatchesImplicit','nativeLiteralMatchesImplicit')){Need $r $k '1'}
    foreach($k in @('weightedApi','weightedGlResidual','weightedNativeResidual','weightedClosureResidual')){Need $r $k '0,0,0'}
    Require ([Math]::Abs((Numbers $r.weightedUv)[0]) -gt .009) 'Nonvacuous UV normal contribution'
    $r=One $lines ' : NativeWaterProductionTerms v1 ';Need $r 'nativeMinusGLRefraction' '0,0,0'
    Require ([Math]::Abs((Numbers $r.nativeMinusGLReflection)[2]) -gt .005) 'Nonvacuous reflected RGB contribution; not original shader causality proof'
    $r=One $gpuLines '^Residual22605Input ';Need $r 'frame' '22605';Need $r 'extent' '2341,1852';Need $r 'pixel' '454,1569';Need $r 'accidentalFirstCaptureExcluded' '1'
    for($v=0;$v -lt 3;++$v){
        $src=One $lines " : NativeWaterD3D12VertexPair v1 .*\svertex=$v ";$gpuRow=One $gpuLines "^Residual22605Vertex vertex=$v "
        foreach($k in @('glClip','nativeClip')){ExactFloatArrays $src[$k] $gpuRow[$k]}
        for($wave=0;$wave -lt 3;++$wave){$srcWave=One $lines " : NativeWaterVertexWavePair v1 .*\svertex=$v wave=$wave "
            foreach($a in @('gl','native')){ExactFloatArrays $srcWave["${a}VertexUV"] (WavePair $gpuRow["${a}UV"] $wave)}
        }
    }
    foreach($a in @('GL','D3D12')){$r=One $gpuLines "^Residual22605Anchor api=$a "
        Need $r 'allSixUVExact' '1';Need $r 'originalCompilerEquivalenceUnproven' '1';ExactFloatArrays $r.freshUV $r.originalUV
        $key=if($a -eq 'GL'){'glFragmentUV'}else{'nativeFragmentUV'}
        for($wave=0;$wave -lt 3;++$wave){$srcWave=One $lines " : NativeWaterVertexWavePair v1 .*vertex=0 wave=$wave "
            ExactFloatArrays $srcWave[$key] (WavePair $r.originalUV $wave)}
    }
    Require (@($gpuLines|Where-Object{$_ -match '^Residual22605Coverage '}).Count -eq 8) 'Eight GPU clip/UV cross-input controls'
    for($combination=0;$combination -lt 4;++$combination){foreach($a in @('GL','D3D12')){
        $r=One $gpuLines "^Residual22605Coverage combination=$combination api=$a ";Need $r 'unchangedClips' '3';Need $r 'selectedCovered' '1';Need $r 'selectedScissorExact' '1'
        for($corner=0;$corner -lt 4;++$corner){$r=One $gpuLines "^Residual22605Quad combination=$combination api=$a corner=$corner "
            Need $r 'originalNeighborUnobserved' '1';Need $r 'covered' $(if($corner -lt 2){'0'}else{'1'})
            Need $r 'skippedIsNotAgreement' $(if($corner -lt 2){'1'}else{'0'});if($corner -lt 2){Need $r 'uv' '0,0,0,0,0,0'}
        }
        $model=ViewportModel $gpuLines $combination ($a -eq 'D3D12')
        $r=One $gpuLines "^Residual22605ViewportModel combination=$combination api=$a "
        Need $r 'fixedF32SeparateEven8OriginModel' '1';Need $r 'perPixelFit' '0';Need $r 'driverViewportInstructionsUnobserved' '1'
        foreach($key in @('x','y','uv')){$actual=Numbers $r[$(@{x='windowX';y='windowY';uv='uv'}[$key])]
            Require ($actual.Count -eq $model[$key].Count) 'Complete model vector'
            for($c=0;$c -lt $actual.Count;++$c){Require ([Math]::Abs($actual[$c]-$model[$key][$c]) -lt 1e-10) 'Independently recomputed fixed model'}
        }
        Require ([Math]::Abs((Numbers $r.reciprocal)[0]-$model.den) -lt 1e-14) 'Independent reciprocal plane'
        $p0=One $gpuLines "^WaterLiteral v1 frame=22605 .*variant=$combination .*api=$a plane=0 "
        $p1=One $gpuLines "^WaterLiteral v1 frame=22605 .*variant=$combination .*api=$a plane=1 "
        $fresh=@(Numbers $p0.value)+@((Numbers $p1.value)[0..1]);$maximum=0.0
        for($c=0;$c -lt 6;++$c){$maximum=[Math]::Max($maximum,[Math]::Abs($fresh[$c]-$model.uv[$c]))}
        Require ([Math]::Abs($maximum-(Numbers $r.maximumFreshUVResidual)[0]) -lt 1e-10 -and $maximum -lt .00002) 'Model residual honest; not a shader parity tolerance'
        $control=One $gpuLines "^Residual22605ViewportControl combination=$combination api=$a "
        foreach($k in @('WPreserving','fixedWholeTriangleTransform','inputUVNotChanged','actualExtentUsed','originalDepthAndSceneRGBNotCertified','originalShadersUnobserved')){Need $control $k '1'}
        Need $control 'productionAccepted' '0';$candidate=Numbers $control.freshUV
        $g0=One $gpuLines "^WaterLiteral v1 frame=22605 .*variant=$combination .*api=GL plane=0 "
        $g1=One $gpuLines "^WaterLiteral v1 frame=22605 .*variant=$combination .*api=GL plane=1 "
        $target=@(Numbers $g0.value)+@((Numbers $g1.value)[0..1]);$before=0.0;$after=0.0
        for($c=0;$c -lt 6;++$c){$before=[Math]::Max($before,[Math]::Abs($fresh[$c]-$target[$c]));$after=[Math]::Max($after,[Math]::Abs($candidate[$c]-$target[$c]))}
        Require ($before -eq (Numbers $control.originalUVError)[0] -and $after -eq (Numbers $control.candidateUVError)[0]) 'Independent UV control error'
        if($a -eq 'GL'){Need $control 'originalPacketExact' '1';Require ($after -eq 0) 'Original GL unchanged'}
        else{Need $control 'originalPacketExact' '0';Require ($before -gt .054 -and $after -le .000031) 'Fixed control improves thin-triangle UV; not RGB proof'}
        $variant=24+$combination
        for($v=0;$v -lt 3;++$v){$old=One $gpuLines "^WaterLiteralVertex .*variant=$combination .*api=$a vertex=$v "
            $new=One $gpuLines "^WaterLiteralVertex .*variant=$variant .*api=$a vertex=$v "
            $oc=Numbers $old.observedClip;$nc=Numbers $new.observedClip
            foreach($c in @(2,3)){Require ((SingleBits $oc[$c]) -eq (SingleBits $nc[$c])) 'Every emitted original vertex Z/W bit retained'}
        }
    }}
    $r=One $gpuLines '^PASS ';Need $r 'emittedClipsExact' '24';Need $r 'coveredQuadPixels' '16';Need $r 'uncoveredQuadPixels' '16';Need $r 'selectedScissorExact' '8'
    Need $r 'originalUVAnchorsExact' '2';Need $r 'textureNotReplayed' '1';Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0';Need $r 'debugLayerErrors' '0'
}
$lines=Get-Content -LiteralPath $Path;$gpuLines=Get-Content -LiteralPath $Gpu;Check $lines $gpuLines
$rejected=0;$text=$lines -join "`n";$gpuText=$gpuLines -join "`n"
foreach($pair in @(@('frame=22605','frame=21123'),@('productFirstRGBACounterpartExact=1','productFirstRGBACounterpartExact=0'),
    @('candidateMismatches=44','candidateMismatches=45'),@('newMismatches=0','newMismatches=1'),@('originalNativeRGBRebound=1','originalNativeRGBRebound=0'),
    @('admittedGuardResidualPrioritySecond=1','admittedGuardResidualPrioritySecond=0'),@('fullObserverExactOriginalRGBA=0','fullObserverExactOriginalRGBA=1'),
    @('weightedLodContribution=0,0,0','weightedLodContribution=0,0,.01'),@('apiAtGlExact=1','apiAtGlExact=0'),@('glSampleFetch=1,1','glSampleFetch=1,.5'),
    @('exactOriginalRGBAAndDepth=0','exactOriginalRGBAAndDepth=1'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Changed source mutation';$failed=$false
    try{Check ($bad -split "`n") $gpuLines}catch{$failed=$true};Require $failed 'Rejected altered source evidence';++$rejected
}
foreach($pair in @(@('allSixUVExact=1','allSixUVExact=0'),@('covered=0','covered=1'),@('skippedIsNotAgreement=1','skippedIsNotAgreement=0'),
    @('emittedClipsExact=24','emittedClipsExact=23'),@('textureNotReplayed=1','textureNotReplayed=0'),@('glUV=25.106758117675781','glUV=25.2'),
    @('windowY=1569.140625,1569.67578125','windowY=1569.140625,1569.6796875'),@('candidateUVError=3.814697265625e-06','candidateUVError=0'),
    @('WPreserving=1','WPreserving=0'),@('actualExtentUsed=1','actualExtentUsed=0'))){
    $bad=$gpuText.Replace($pair[0],$pair[1]);Require ($bad -cne $gpuText) 'Changed GPU mutation';$failed=$false
    try{Check $lines ($bad -split "`n")}catch{$failed=$true};Require $failed 'Rejected altered GPU evidence';++$rejected
}
foreach($which in @('missing','duplicate')){$bad=@($gpuLines|Where-Object{$_ -notmatch '^Residual22605Anchor api=GL '})
    if($which -eq 'duplicate'){$bad=$gpuLines+@($gpuLines|Where-Object{$_ -match '^Residual22605Anchor api=GL '})}
    $failed=$false;try{Check $lines $bad}catch{$failed=$true};Require $failed 'Unique original GPU anchor';++$rejected
}
Write-Output "[PASS] Second small-window frame22605 only: six guard phases, 24 invariant planes, 51->44 recovered7/new0; original nine-plane restore and RGBA counterpart exact"
Write-Output '[PASS] Residual454,1569 original location-only rebind/17-point queue; depth/guard identical, UV-only sampled-normal difference, independent full-observer RGBA still rejected'
Write-Output '[PASS] Captured three clip/UV vertex packets bit-exact; both original six-UV GPU anchors reproduced, eight cross-input/scissor controls, 16 covered/16 explicitly uncredited corners'
Write-Output '[PASS] Eight fixed f32/origin/even8 setup models independently recomputed; one vertex differs by 1/256 pixel, UV residuals below .00002; fixed viewport control improves native UV .05444->.000003815, original GL packets unchanged'
Write-Output "[PASS] $rejected false/missing/duplicate evidence cases rejected; no original hidden raster, complete scene RGB, texture, or production parity claim"
