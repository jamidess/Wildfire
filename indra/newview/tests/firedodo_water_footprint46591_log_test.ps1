# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Footprint=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_footprint46591_gpu_20261008.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$footprintPath=$Footprint
# Parent preserves original capture admission and all25 historical negatives.
$null=. (Join-Path $PSScriptRoot 'firedodo_water_raster46591_log_test.ps1')
function CheckFootprint46591([string[]]$Lines){
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Successful explicit GPU archive'
    $input=Unique $Lines '^Footprint46591Input '
    foreach($kv in @(@('frame','46591'),@('region','-1'),@('pixel','628,1030'),@('extent','1544,1335'),@('primitive','14894'),@('textureExtent','256,256'),@('levels','9'),@('format','RGBA32F'),@('linearMips','1'),@('originalNormalsNotReplayed','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $input $kv[0] $kv[1]}
    $point=@($normalRows|Where-Object{$_ -match '\bregion=-1(?:\s|$)'})
    foreach($api in 'GL','D3D12'){
        $variant=if($api -ceq 'GL'){0}else{1}
        $original=Unique $gpuRows "^Raster46591Point variant=$variant api=$api "
        $anchor=Unique $Lines "^Footprint46591Anchor api=$api "
        ExactVector $original.uv $anchor.uv 6;Gate $anchor 'baselineRestoredExact'
        $selected=Unique $gpuRows "^Raster46591Quad variant=$variant api=$api corner=$(if($api -ceq 'GL'){0}else{2}) "
        ExactVector $selected.position $anchor.position 4
        foreach($wave in 0..2){
            $borrow=Unique $Lines "^Footprint46591Borrow source=$api wave=$wave "
            $saved=Unique $gpuRows "^Raster46591Gradient variant=$variant api=$api wave=$wave "
            $g=SingleVector $saved.value 4;if($api -ceq 'D3D12'){$g[2]=-$g[2];$g[3]=-$g[3]}
            Same $g (SingleVector $borrow.fine 4);ExactVector $borrow.fine $borrow.default 4
            foreach($key in 'defaultEqualsFine','freshGeometryOnly','originalGLGradientUnobserved'){Gate $borrow $key}
            $q=Unique $Lines "^Footprint46591Query api=$api wave=$wave "
            Gate $q 'syntheticMipLevelsNotOriginalSamples'
            $saved=One $point 'NativeWaterNativeLodNormalSample' "\bwave=$wave\b"
            $lod=(Vector $(if($api -ceq 'GL'){$saved.previousSharedGlLod}else{$saved.sharedNativeUnclampedLod}) 1)[0]
            Same (Vector $q.clampedUnclampedImplicitFine 4) @($lod,$lod,$lod,$lod)
            $shared=Unique $Lines "^Footprint46591Shared source=$api wave=$wave "
            ExactVector $borrow.fine $shared.gradient 4;ExactVector $shared.glRGBA $shared.nativeRGBA 4
            foreach($key in 'exact','uniformBothAPIs','nativeDySignRemapped','originalSampleNotReplayed'){Gate $shared $key}
            Gate $shared 'constantSharedUV' '.375,.625';Same (Vector $shared.glRGBA 4) @(($lod/8),0,0,1)
        }
    }
    $phase=Unique $Lines '^Footprint46591Phase '
    foreach($kv in @(@('phase','1'),@('targetExtent','1544,1336'),@('viewportOrigin','0,1'),@('viewportExtent','1544,1335'),@('logicalPixel','628,1030'),@('ownUVExact','0'),@('exactUVComponents','5'),@('ownRawDepthExact','1'),@('originalEmittedClipAndSOExact','1'),@('originalColorNotReplayed','1'),@('UVChangedCandidateNotProductionAdmitted','1'))){Gate $phase $kv[0] $kv[1]}
    $base=Unique $Lines '^Footprint46591Anchor api=D3D12 '
    $oldUV=SingleVector $base.uv 6;$newUV=SingleVector $phase.uv 6;$equal=0;$max=0.0
    foreach($c in 0..5){$equal+=[int]($oldUV[$c] -eq $newUV[$c]);$max=[Math]::Max($max,[Math]::Abs($oldUV[$c]-$newUV[$c]))}
    Require ($equal -eq 5 -and $max -eq (Vector $phase.maximumUVError 1)[0] -and $max -eq [Math]::Pow(2,-22)) 'UV change independently counted; not waived'
    $pos=SingleVector $phase.position 4;$oldPos=SingleVector $base.position 4
    Same @($pos[0],$pos[2],$pos[3]) @($oldPos[0],$oldPos[2],$oldPos[3]);Require ($pos[1] -eq $oldPos[1]+1) 'Actual physical row phase'
    foreach($wave in 0..2){$p=Unique $Lines "^Footprint46591PhaseQuery wave=$wave "
        $g=Unique $Lines "^Footprint46591Query api=GL wave=$wave ";$n=Unique $Lines "^Footprint46591Query api=D3D12 wave=$wave "
        ExactVector $p.nativePhase0 $n.clampedUnclampedImplicitFine 4
        ExactVector $p.glPhase0 $g.clampedUnclampedImplicitFine 4;ExactVector $p.nativePhase1 $g.clampedUnclampedImplicitFine 4
        foreach($key in 'exactGlMip','noLodBias','originalNormalSamplesUnobserved'){Gate $p $key}
    }
    foreach($corner in 0..3){$q=Unique $Lines "^Footprint46591PhaseQuad corner=$corner "
        $x=628+($corner%2);$y=1030+[int][Math]::Floor($corner/2)
        Gate $q 'logicalPixel' "$x,$y";Gate $q 'covered';Gate $q 'originalNeighborUnobserved'
        $p=Vector $q.position 4;Require ($p[0] -eq $x+.5 -and $p[1] -eq 1336-$y-.5 -and $p[3] -gt 0) 'Actual padded-target hardware quad'
    }
    foreach($kv in @(@('Borrow',6),@('Anchor',2),@('Query',6),@('Shared',6),@('Phase',1),@('PhaseQuery',3),@('PhaseQuad',4))){Require (@($Lines|Where-Object{$_ -match "^Footprint46591$($kv[0]) "}).Count -eq $kv[1]) 'Unique bounded footprint records'}
    $pass=Unique $Lines '^PASS Footprint46591 '
    foreach($kv in @(@('exactShared','6'),@('alignedPhaseQueries','3'),@('repeatExact','2'),@('phaseRestoreExact','1'),@('originalNormalTextureNotReplayed','1'),@('originalWaterRGBNotReplayed','1'),@('noLodBias','1'),@('debugLayerErrors','0'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $pass $kv[0] $kv[1]}
}
$footprintRows=@(Get-Content -LiteralPath $footprintPath);CheckFootprint46591 $footprintRows;$text=$footprintRows -join [char]10;$rejected=0
foreach($m in @(@('frame=46591','frame=14333'),@('extent=1544,1335','extent=1544,1334'),
    @('levels=9','levels=6'),@('originalNormalsNotReplayed=1','originalNormalsNotReplayed=0'),
    @('baselineRestoredExact=1','baselineRestoredExact=0'),@('fine=-0.0036804676055908203','fine=NaN'),
    @('glRGBA=0.458984375','glRGBA=0.455078125'),@('uniformBothAPIs=1','uniformBothAPIs=0'),
    @('targetExtent=1544,1336','targetExtent=1544,1335'),@('viewportOrigin=0,1','viewportOrigin=0,0'),
    @('ownUVExact=0','ownUVExact=1'),@('exactUVComponents=5','exactUVComponents=6'),
    @('maximumUVError=2.384185791015625e-07','maximumUVError=0'),@('originalEmittedClipAndSOExact=1','originalEmittedClipAndSOExact=0'),
    @('UVChangedCandidateNotProductionAdmitted=1','UVChangedCandidateNotProductionAdmitted=0'),
    @('nativePhase1=3.671875','nativePhase1=3.640625'),@('logicalPixel=628,1031','logicalPixel=628,1030'),
    @('phaseRestoreExact=1','phaseRestoreExact=0'),@('noLodBias=1','noLodBias=0'),@('productionAccepted=0','productionAccepted=1'))){
    $new=$text.Replace($m[0],$m[1]);Require ($new -cne $text) 'Nonvacuous mutation';$failed=$false
    try{CheckFootprint46591 $new.Split([char]10)}catch{$failed=$true};Require $failed "Reject $($m[0])";++$rejected
}
foreach($pattern in '^Footprint46591Borrow source=GL wave=0 ','^Footprint46591PhaseQuad corner=2 ','^PASS Footprint46591 '){
    foreach($kind in 'missing','duplicate'){$selected=@($footprintRows|Where-Object{$_ -match $pattern});Require ($selected.Count -eq 1) 'Nonvacuous unique row'
        $bad=if($kind -ceq 'missing'){@($footprintRows|Where-Object{$_ -notmatch $pattern})}else{@($footprintRows)+$selected}
        $failed=$false;try{CheckFootprint46591 $bad}catch{$failed=$true};Require $failed 'Missing/duplicate evidence rejected';++$rejected
    }
}
Write-Output "[PASS] Footprint46591 exact capture-bound own UV/query LOD, six same-gradient API controls, three phase-aligned synthetic mip queries; negativeCases=$rejected"
Write-Output '[PASS] One-row phase changes one UV component by2^-22; candidate NOT production-admitted; original normal texture/water RGB not replayed, phase0 restore exact'
