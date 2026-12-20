# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$GpuArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_raster14333_gpu_20261008.log'),
    [string]$InputsArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_raster14333_inputs_20261008.log'))
$ErrorActionPreference='Stop'
# Import numeric helpers only after validating the actual same-frame raw,
# stored-color/ownership and tolerance-gated reference evidence independently.
$rasterGpuArchive=$GpuArchive;$rasterInputsArchive=$InputsArchive
$null=. (Join-Path $PSScriptRoot 'firedodo_water_staged_reference_log_test.ps1')
$sourceRows=@(Get-Content -LiteralPath $rasterInputsArchive)
$sourceRaw=One $rows 'NativeWaterRawRaster' '\bregion=14 '
$originalUV=@();$inputClips=@();$referenceInput=@();$vertexUV=@()
foreach($a in 0..1){$prefix=if($a){'native'}else{'gl'};$original=@();$clip=@();$ref=@()
    foreach($v in 0..2){$r=One $sourceRows 'NativeWaterD3D12VertexPair' "\bvertex=$v ";Gate $r 'frame' '14333';Gate $r 'region' '14';Gate $r 'pixel' '1542,1727';Gate $r 'primitive' '5550'
        foreach($g in 'fragmentOwnershipValid','sameFragmentPrimitive','GLCloneColorAndReferenceGated','originalGLVertexValuesUnobserved','originalNativeRasterPSOUnobserved'){Gate $r $g}
        $clip+=,(SingleVector $r["${prefix}Clip"] 4);$ref+=,(SingleVector $r["${prefix}Reference"] 3)
    }
    foreach($wave in 0..2){$r=One $sourceRows 'NativeWaterVertexWavePair' "\bvertex=0 .*\bwave=$wave ";$original+=SingleVector $r["${prefix}FragmentUV"] 2}
    $waveVertices=@();foreach($v in 0..2){$values=@();foreach($wave in 0..2){
        $r=One $sourceRows 'NativeWaterVertexWavePair' "\bvertex=$v .*\bwave=$wave ";foreach($g in 'originalRawAndFreshCoordinateColorGated','sameNativePrivatePrimitiveAsGLModel','indexedCountAndOrderChecked','originalGLVertexValuesUnobserved','originalNativeRasterPSOUnobserved'){Gate $r $g}
        Gate $r 'frame' '14333';Gate $r 'primitive' '5550';Gate $r 'region' '14';Gate $r 'pixel' '1542,1727';$values+=SingleVector $r["${prefix}VertexUV"] 2
    };$waveVertices+=,$values}
    $originalUV+=,$original;$inputClips+=,$clip;$referenceInput+=,$ref;$vertexUV+=,$waveVertices
}
function GOne($Rows,[string]$Pattern){$r=@($Rows|Where-Object{$_ -match $Pattern});Require ($r.Count -eq 1) "Unique GPU $Pattern";return Fields $r[0]}
function CheckRaster($GpuRows){
    Require (-not ($GpuRows -match 'FAIL:|truncated|fatal error')) 'Complete successful GPU transcript'
    $id=GOne $GpuRows '^Raster14333Input ';foreach($f in @(@('frame','14333'),@('region','14'),@('pixel','1542,1727'),@('extent','2341,1852'),@('primitive','5550'),@('draw','1'),@('local','2478'),@('loggedVertices','3'),@('originalShadersUnobserved','1'),@('geometryOnly','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $id $f[0] $f[1]}
    foreach($f in @(@('Vertex',48),@('Point',16),@('Quad',64),@('Reference',8),@('ReferenceVertex',6))){Require (@($GpuRows|Where-Object{$_ -match "^Raster14333$($f[0]) "}).Count -eq $f[1]) "Complete $($f[0])"}
    $covered=0;$own=0;$ownRef=0
    foreach($variant in 0,1,2,3,24,25,26,27){foreach($a in 0..1){
        $api=if($a){'D3D12'}else{'GL'};$clipSource=$variant -band 1
        foreach($v in 0..2){$r=GOne $GpuRows "^Raster14333Vertex variant=$variant api=$api vertex=$v "
            $input=SingleVector $r.inputClip 4;$expected=$inputClips[$clipSource][$v].Clone()
            if($a -and -not $clipSource){$expected[2]=[double][single](($expected[2]+$expected[3])*.5)}
            elseif(-not $a -and $clipSource){$expected[2]=[double][single](2*$expected[2]-$expected[3])}
            Same $input $expected
            $uvSource=$variant -band 1;if($variant -band 2){$uvSource=1-$uvSource};Same (SingleVector $r.inputUV 6) $vertexUV[$uvSource][$v]
            if($variant -lt 4){Gate $r 'unchangedRequired';Same (SingleVector $r.emittedClip 4) $expected}else{Gate $r 'unchangedRequired' '0'}
        }
        $r=GOne $GpuRows "^Raster14333Point variant=$variant api=$api ";$uv=SingleVector $r.uv 6;Same (SingleVector $r.observedUV 6) $originalUV[$a]
        $matched=0;for($c=0;$c -lt 6;++$c){$matched += [int]($uv[$c] -eq $originalUV[$a][$c])};Gate $r 'originalComponents' ([string]$matched);Gate $r 'of' '6'
        foreach($g in 'rasterEquivalenceUnproven','geometryOnly'){Gate $r $g};Gate $r 'productionAccepted' '0';Gate $r 'parityCertified' '0'
        $isOwn=$variant -eq $a;Gate $r 'ownBaseline' ([string][int]$isOwn)
        if($isOwn){Require ($matched -eq 6) 'All six own observed UV bits reproduced';$own+=$matched
            $rw=if($a){(Vector $sourceRaw.nativeReciprocalWDouble 1)[0]}else{(Vector $sourceRaw.glFragCoord 4)[3]}
            Require ((Vector $r.reciprocalW 1)[0] -eq $rw -and (Vector $r.observedReciprocalW 1)[0] -eq $rw) 'Own independently observed reciprocal W reproduced'
        }
        foreach($corner in 0..3){$q=GOne $GpuRows "^Raster14333Quad variant=$variant api=$api corner=$corner "
            Gate $q 'originalNeighborUnobserved';Gate $q 'unavailableNotAgreement';$pos=SingleVector $q.position 4
            if($q.covered -ceq '1'){Require ($pos[3] -gt 0) 'Covered W';++$covered
                $x=1542+($corner -band 1);$y=1726+[int][Math]::Floor($corner/2);if($a){$y=1851-$y};Same $pos[0..1] @(($x+.5),($y+.5))
                if($corner -eq 2){$quad=SingleVector $q.uv0 4;$tail=SingleVector $q.uv1 4;Same @($quad+$tail[0..1]) $uv}
            }else{Gate $q 'covered' '0';Same $pos @(0,0,0,0)}
        }
    }}
    foreach($a in 0..1){$api=if($a){'D3D12'}else{'GL'};foreach($v in 0..2){$r=GOne $GpuRows "^Raster14333ReferenceVertex api=$api vertex=$v ";Same (SingleVector $r.input 3) $referenceInput[$a][$v];Gate $r 'loggedPayload';Gate $r 'originalVertexExecutionUnobserved'}}
    foreach($variant in 0..3){foreach($a in 0..1){$api=if($a){'D3D12'}else{'GL'};$r=GOne $GpuRows "^Raster14333Reference variant=$variant api=$api "
        $expected=Vector $sourceRaw[$(if($a){'nativeReference'}else{'glReference'})] 3
        Same (Vector $r.observed 3) $expected;$v=SingleVector $r.value 3;$matched=0;for($c=0;$c -lt 3;++$c){$matched+=[int]($v[$c] -eq $expected[$c])}
        Gate $r 'originalComponents' ([string]$matched);Gate $r 'originalDivisionNotExecuted';Gate $r 'productionAccepted' '0';Gate $r 'parityCertified' '0'
        Gate $r 'ownBaseline' ([string][int]($variant -eq $a));if($variant -eq $a){Require ($matched -eq 3) 'All own raw XYZ bits reproduced before division';$ownRef+=$matched}
    }}
    $summary=GOne $GpuRows '^PASS Raster14333 '
    foreach($f in @(@('emittedVertices','48'),@('attemptedQuadPixels','64'),@('coveredQuadPixels',[string]$covered),@('unavailableQuadPixels',[string](64-$covered)),
        @('ownOriginalUVComponents',[string]$own),@('of','12'),@('referenceOriginalComponents',[string]$ownRef),@('referenceOf','6'),@('repeatExact','2'),@('debugLayerErrors','0'),
        @('normalTexturesNotReplayed','1'),@('productionShaderNotExecuted','1'),@('originalRasterEquivalenceUnproven','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
    Require ($covered -eq 32 -and $own -eq 12 -and $ownRef -eq 6) 'Own anchors; half the fresh quad pixels unavailable, not agreement'
}
$gpuRows=@(Get-Content -LiteralPath $rasterGpuArchive);CheckRaster $gpuRows;$gpuText=$gpuRows -join [char]10;$negatives=0
foreach($m in @(@('frame=14333','frame=14334'),@('geometryOnly=1','geometryOnly=0'),@('ownBaseline=1','ownBaseline=0'),@('originalComponents=6','originalComponents=5'),
    @('originalDivisionNotExecuted=1','originalDivisionNotExecuted=0'),@('reciprocalW=0.0012503948528319597','reciprocalW=0.00125'),@('unchangedRequired=1','unchangedRequired=0'),
    @('uv=12.24808406829834','uv=NaN'),@('value=254.1688232421875','value=254.2'),@('unavailableNotAgreement=1','unavailableNotAgreement=0'),
    @('debugLayerErrors=0','debugLayerErrors=1'),@('repeatExact=2','repeatExact=0'),@('parityCertified=0','parityCertified=1'),@('productionAccepted=0','productionAccepted=1'))){
    Require ($gpuText.Contains($m[0])) 'Nonvacuous GPU mutation';$rejected=$false;try{CheckRaster $gpuText.Replace($m[0],$m[1]).Split([char]10)}catch{$rejected=$true};Require $rejected "Mutation rejected: $($m[0])";++$negatives
}
foreach($pattern in '^Raster14333Point variant=0 api=GL ','^Raster14333Quad variant=0 api=GL corner=2 ','^Raster14333Reference variant=1 api=D3D12 '){
    $rejected=$false;try{CheckRaster @($gpuRows|Where-Object{$_ -notmatch $pattern})}catch{$rejected=$true};Require $rejected 'Missing row rejected';++$negatives
}
$extra=@($gpuRows|Where-Object{$_ -match '^Raster14333Point variant=0 api=GL '});$rejected=$false;try{CheckRaster @($gpuRows+$extra)}catch{$rejected=$true};Require $rejected 'Duplicate point rejected';++$negatives
Write-Output "[PASS] Raster14333 sourceClipBitsExact=24 ownWaveUVBitsExact=12 ownRawReferenceBitsExact=6 coveredQuadPixels=32 unavailableQuadPixels=32 negativeCases=$negatives originalProductionShaderNotExecuted=1 productionAccepted=0 parityCertified=0"
