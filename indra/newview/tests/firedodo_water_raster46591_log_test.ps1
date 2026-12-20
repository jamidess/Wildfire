# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Reference=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_reference46591_live_20261008.log'),
      [string]$Normals=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal46591_live_20261008.log'),
      [string]$Gpu=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_raster46591_gpu_20261008.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
# Retain the historical auditor's negative tests; audit this new frame separately.
$null=. (Join-Path $PSScriptRoot 'firedodo_water_staged_reference_log_test.ps1')
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
function Unique($Lines,[string]$Pattern){
    $r=@($Lines|Where-Object{$_ -match $Pattern});Require ($r.Count -eq 1) "Unique $Pattern";return Fields $r[0]
}
function ExactVector([string]$A,[string]$B,[int]$N){
    $a=SingleVector $A $N;$b=SingleVector $B $N
    for($i=0;$i -lt $N;++$i){Require ([BitConverter]::ToInt32([BitConverter]::GetBytes([single]$a[$i]),0) -eq [BitConverter]::ToInt32([BitConverter]::GetBytes([single]$b[$i]),0)) 'Exact binary32 source binding'}
}
function Check46591($ReferenceRows,$NormalRows,$GpuRows){
    foreach($line in @($ReferenceRows)+@($NormalRows)){Require ($line -match '\bframe=46591\b') 'New frame only'}
    $a=Audit $ReferenceRows;Require ($a.raw -eq 16 -and $a.coordinates -eq 15 -and $a.rejected -eq 1) 'New capture admission'
    $scene=One $ReferenceRows 'NativeWaterSceneCapture';Gate $scene 'extent' '1544x1335'
    $lod=Get-WaterNormalLodReport -Lines $NormalRows -Frame 46591
    Require ($lod.Accepted -eq 15 -and $lod.Skipped -eq 1 -and $lod.Samples -eq 45) 'Complete bounded LOD report'
    $worst=@($lod.Points|Where-Object{$_.Region -eq -1});Require ($worst.Count -eq 1 -and $worst[0].Class -ceq 'LOD-only') 'Same observed worst-point decomposition'
    $point=@($NormalRows|Where-Object{$_ -match '\bregion=-1(?:\s|$)'})
    foreach($line in $point){Gate (Fields $line) 'pixel' '628,1030'}
    $owner=One $ReferenceRows 'NativeWaterFragmentOwnershipPair' '\bregion=-1(?:\s|$)'
    Gate $owner 'glPrimitive' '14894';Gate $owner 'glDraw' '7';Gate $owner 'glLocal' '46'
    $inter=One $point 'NativeWaterInterpolationGate'
    foreach($k in 'accepted','exactGLColor','exactGLUV','originalRawFreshCoordinateVertexAndPrivateOwnershipGated','exactFreshColorReferenceAndAllSixUVsRequired','privateCompilerPerturbationNotExcluded'){Gate $inter $k}
    foreach($k in 'nativeRGBError','nativeUVError','nativeReferenceError'){Gate $inter $k '0'}
    Gate $inter 'nativePrimitivePlusOne' '14895';Gate $inter 'nativeDrawPlusOne' '8'
    $literal=One $point 'NativeWaterNormalLiteralControl'
    foreach($k in 'inactiveOriginalRGBAExact','nativeLiteralNinePlaneExact','candidateMeasured','alphaFadeD32Exact','cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','interpretable','recoveredPoint','onePixelScissor','sourcePrimitiveDrawRestricted','allImplicitSamplesBeforeInjection','noUvDepthThresholdInjection','fullObserverGateNotWaived'){Gate $literal $k}
    Gate $literal 'completedPasses' '4';Gate $literal 'candidateError' '0';Gate $literal 'nativePrimitive' '14894';Gate $literal 'nativeDraw' '7'
    Gate $literal 'epsilonUnchanged' '.05';Gate $literal 'parityCertified' '0'
    ExactVector $literal.candidateRGB $literal.glRGB 3
    $original=Vector $literal.originalRGB 3;$target=Vector $literal.glRGB 3;$err=0.0
    foreach($c in 0..2){$err=[Math]::Max($err,[Math]::Abs($original[$c]-$target[$c]))}
    Require ($err -eq (Vector $literal.originalError 1)[0] -and $err -gt .1) 'Independent full RGB error'
    $fine=One $point 'NativeWaterNormalGradientControl'
    foreach($k in 'inactiveOriginalNinePlaneExact','defaultNativeGradientNinePlaneExact','fineMeasured','alphaFadeD32Exact','cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','interpretable','noGLUVLodOrGradientInjection','fullObserverGateNotWaived'){Gate $fine $k}
    Gate $fine 'fineError' $literal.originalError;Gate $fine 'recoveredPoint' '0';Gate $fine 'epsilonUnchanged' '.05'
    foreach($k in 'productionAccepted','parityCertified'){Gate $fine $k '0'}
    ExactVector $fine.fineRGB $fine.originalRGB 3
    Require (-not ($GpuRows -match 'FAIL|fatal error|truncated')) 'Complete successful GPU archive'
    $input=Unique $GpuRows '^Raster46591Input '
    foreach($kv in @(@('frame','46591'),@('region','-1'),@('pixel','628,1030'),@('extent','1544,1335'),@('primitive','14894'),@('draw','7'),@('local','46'),@('oddHeight','1'),@('originalShadersUnobserved','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $input $kv[0] $kv[1]}
    foreach($v in 0..3){foreach($api in 'GL','D3D12'){
        $ownVariant=if($api -ceq 'GL'){0}else{1};$source=if($v -eq 1 -or $v -eq 3){'native'}else{'gl'};$uvSource=if($v -eq 1 -or $v -eq 2){'native'}else{'gl'}
        foreach($vertex in 0..2){
            $saved=One $point 'NativeWaterD3D12VertexPair' "\bvertex=$vertex\b"
            foreach($k in 'fragmentOwnershipValid','sameFragmentPrimitive','indexedOrderAndCountChecked','GLCloneColorAndReferenceGated','originalGLVertexValuesUnobserved','originalNativeRasterPSOUnobserved'){Gate $saved $k}
            Gate $saved 'primitive' '14894'
            $actual=Unique $GpuRows "^Raster46591Vertex variant=$v api=$api vertex=$vertex "
            $clip=SingleVector $saved["${source}Clip"] 4
            if($api -ceq 'D3D12' -and $source -ceq 'gl'){$clip[2]=[double][single]([single]([single]$clip[2]+[single]$clip[3])*.5)}
            if($api -ceq 'GL' -and $source -ceq 'native'){$clip[2]=[double][single]([single](2*[single]$clip[2])-[single]$clip[3])}
            Same $clip (SingleVector $actual.inputClip 4);ExactVector $actual.inputClip $actual.emittedClip 4
            $uv=@();foreach($wave in 0..2){$savedUV=One $point 'NativeWaterVertexWavePair' "\bvertex=$vertex\s+wave=$wave\b"
                Gate $savedUV 'originalRawAndFreshCoordinateColorGated';Gate $savedUV 'indexedCountAndOrderChecked'
                $uv+=SingleVector $savedUV["${uvSource}VertexUV"] 2
            };Same $uv (SingleVector $actual.inputUV 6)
        }
        $actual=Unique $GpuRows "^Raster46591Point variant=$v api=$api "
        $source=if($api -ceq 'GL'){'gl'}else{'native'};$uv=@()
        foreach($wave in 0..2){$s=One $point 'NativeWaterVertexWavePair' "\bvertex=0\s+wave=$wave\b";$uv+=SingleVector $s["${source}FragmentUV"] 2}
        Same $uv (SingleVector $actual.observedUV 6)
        Gate $actual 'ownBaseline' ([string][int]($v -eq $ownVariant))
        if($v -eq $ownVariant){Gate $actual 'originalComponents' '6';ExactVector $actual.uv $actual.observedUV 6}
        foreach($wave in 0..2){$g=Unique $GpuRows "^Raster46591Gradient variant=$v api=$api wave=$wave "
            $saved=One $point 'NativeWaterNormalGradientObservation' "\bwave=$wave\b"
            foreach($k in 'accepted','measured','inactiveOriginalNinePlaneExact','originalColorSpecNormalD32FadeExact','originalUVGradientQueryLODExact','cachedOriginalNinePointRestoreExact','fullObserverGateNotWaived','calculatedFineLodNotHardwareOracle'){Gate $saved $k}
            ExactVector $g.nativeObserved $saved.defaultDXDY 4
            if($api -ceq 'D3D12' -and $v -eq 1){ExactVector $g.value $saved.defaultDXDY 4;Gate $g 'nativeObservedComponents' '4'}
        }
        $start=if($api -ceq 'GL'){1030}else{1029}
        foreach($corner in 0..3){$q=Unique $GpuRows "^Raster46591Quad variant=$v api=$api corner=$corner "
            $x=628+($corner%2);$y=$start+[int][Math]::Floor($corner/2)
            Gate $q 'logicalPixel' "$x,$y";Gate $q 'hardwareQuadRows' "$start,$($start+1)";Gate $q 'covered';Gate $q 'originalNeighborUnobserved';Gate $q 'unavailableNotAgreement'
            $p=Vector $q.position 4;$expectedY=if($api -ceq 'GL'){$y+.5}else{1335-$y-.5}
            Require ($p[0] -eq $x+.5 -and $p[1] -eq $expectedY -and $p[3] -gt 0) 'Actual API-specific hardware quad coordinates'
        }
    }}
    foreach($kv in @(@('Vertex',24),@('Point',8),@('Gradient',24),@('Quad',32))){Require (@($GpuRows|Where-Object{$_ -match "^Raster46591$($kv[0]) "}).Count -eq $kv[1]) 'Exact bounded GPU row accounting'}
    $pass=Unique $GpuRows '^PASS Raster46591 '
    foreach($kv in @(@('ownOriginalUVComponents','12'),@('nativeOriginalGradientComponents','12'),@('coveredQuadPixels','32'),@('repeatExact','2'),@('oddHeightHardwareQuadRecorded','1'),@('originalGLGradientUnobserved','1'),@('normalTexturesNotReplayed','1'),@('productionShaderNotExecuted','1'),@('debugLayerErrors','0'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $pass $kv[0] $kv[1]}
    return $lod
}
$referenceRows=@(Get-Content -LiteralPath $Reference);$normalRows=@(Get-Content -LiteralPath $Normals);$gpuRows=@(Get-Content -LiteralPath $Gpu)
$report=Check46591 $referenceRows $normalRows $gpuRows;$negative=0
foreach($set in @(@(0,'frame=46591','frame=14333'),@(1,'frame=46591','frame=14333'),@(2,'frame=46591','frame=14333'),
    @(0,'extent=1544x1335','extent=1544x1334'),@(0,'exactGLRGBAError=0','exactGLRGBAError=.001'),
    @(0,'exactOriginalStoredRGBAMatches=1','exactOriginalStoredRGBAMatches=0'),@(0,'nativeOriginalAvailable=1','nativeOriginalAvailable=0'),
    @(1,'apiExact=1','apiExact=0'),@(1,'weightedRemainingResidual=0,0,0','weightedRemainingResidual=1,0,0'),
    @(1,'candidateError=0 ','candidateError=.01 '),@(1,'alphaFadeD32Exact=1','alphaFadeD32Exact=0'),
    @(1,'inactiveOriginalRGBAExact=1','inactiveOriginalRGBAExact=0'),@(1,'cachedOriginalNinePointRestoreExact=1','cachedOriginalNinePointRestoreExact=0'),
    @(1,'noUvDepthThresholdInjection=1','noUvDepthThresholdInjection=0'),@(1,'epsilonUnchanged=.05','epsilonUnchanged=.1'),
    @(1,'exactFreshColorReferenceAndAllSixUVsRequired=1','exactFreshColorReferenceAndAllSixUVsRequired=0'),
    @(1,'glFragmentUV=3.3937819004058838','glFragmentUV=3.393782138824463'),
    @(2,'extent=1544,1335','extent=1544,1334'),@(2,'logicalPixel=628,1029','logicalPixel=628,1030'),
    @(2,'ownOriginalUVComponents=12','ownOriginalUVComponents=11'),@(2,'nativeOriginalGradientComponents=12','nativeOriginalGradientComponents=11'),
    @(2,'normalTexturesNotReplayed=1','normalTexturesNotReplayed=0'),@(2,'productionAccepted=0','productionAccepted=1'))){
    $groups=@($referenceRows,$normalRows,$gpuRows);$index=[int]$set[0];$old=$groups[$index] -join [char]10;$new=$old.Replace($set[1],$set[2]);Require ($old -cne $new) 'Nonvacuous mutation'
    $groups[$index]=$new.Split([char]10);$failed=$false;try{$null=Check46591 $groups[0] $groups[1] $groups[2]}catch{$failed=$true};Require $failed "Reject mutation $($set[1])";++$negative
}
foreach($kind in 'missing','duplicate'){
    $selected=@($gpuRows|Where-Object{$_ -match '^Raster46591Gradient variant=1 api=D3D12 wave=0 '})
    $bad=if($kind -ceq 'missing'){@($gpuRows|Where-Object{$_ -notmatch '^Raster46591Gradient variant=1 api=D3D12 wave=0 '})}else{@($gpuRows)+$selected}
    $failed=$false;try{$null=Check46591 $referenceRows $normalRows $bad}catch{$failed=$true};Require $failed 'Unique required GPU anchor';++$negative
}
Write-Output "[PASS] Frame46591 referenceRaw=16 staged=15 rejectedNotAgreement=1 LODPoints=$($report.Accepted) samples=$($report.Samples) negativeCases=$negative"
Write-Output '[PASS] Worst628,1030 own12UV/native12gradient anchors exact; independent GL rows1030,1031/native rows1029,1030; 32 covered quad pixels; literal normal control recovers one RGB point, fine-gradient control does not'
Write-Output '[PASS] GPU texture/production shaders not replayed; original GL gradients unobserved; no blanket odd-height cause, LOD bias or production parity certificate'
