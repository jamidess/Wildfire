# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$RephaseLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase46591_gpu_20261008.log'),
      [string]$RendererLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase_renderer_20261008.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$rephasePath=$RephaseLog;$rendererPath=$RendererLog
# Preserves original capture/LOD/gradient admission and previous negative suites.
$null=. (Join-Path $PSScriptRoot 'firedodo_water_footprint46591_log_test.ps1')
function CheckRephase46591([string[]]$Lines) {
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Successful explicit rephase measurement archive'
    $source=Unique $Lines '^Rephase46591Source '
    foreach($key in 'originalVSExact','inactivePSExact','activePSChanged','originalSourceUnchanged','sixSamplesSameOriginalUV','sceneExtentFromOriginalConstants','privateCopyOnly'){Gate $source $key}
    Gate $source 'negativeCases' '15';Gate $source 'productionAccepted' '0'
    $metadata=Unique $Lines '^Rephase46591Input '
    foreach($pair in @(@('frame','46591'),@('pixel','628,1030'),@('extent','1544,1335'),@('primitive','14894'),@('targetPadding','0'),@('viewportShift','0'),@('capturedGradientUsed','0'),@('capturedLodUsed','0'),@('lodBias','0'),@('originalNormalsNotReplayed','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $metadata $pair[0] $pair[1]}
    foreach($api in 'GL','D3D12') {
        $anchor=Unique $Lines "^Rephase46591Anchor api=$api "
        $old=Unique $footprintRows "^Footprint46591Anchor api=$api "
        ExactVector $anchor.uv $old.uv 6;ExactVector $anchor.position $old.position 4;Gate $anchor 'originalUVDepthNotInjected'
    }
    foreach($wave in 0..2) {
        $row=Unique $Lines "^Rephase46591Wave wave=$wave "
        $g=Unique $footprintRows "^Footprint46591Borrow source=GL wave=$wave "
        $n=Unique $footprintRows "^Footprint46591Borrow source=D3D12 wave=$wave "
        ExactVector $row.glGradient $g.fine 4;ExactVector $row.nativeGradient $n.fine 4
        $glQuery=Unique $footprintRows "^Footprint46591Query api=GL wave=$wave "
        $nativeQuery=Unique $footprintRows "^Footprint46591Query api=D3D12 wave=$wave "
        ExactVector $row.glQuery $glQuery.clampedUnclampedImplicitFine 4
        ExactVector $row.nativeQuery $nativeQuery.clampedUnclampedImplicitFine 4
        $candidate=SingleVector $row.candidateGradient 4;$ng=SingleVector $n.fine 4
        # Candidate retains native X difference; corrected Y is NOT claimed exact GL.
        Same @($candidate[0],$candidate[1]) @($ng[0],$ng[1])
        Require (($candidate[2] -ne $ng[2]) -and ($candidate[3] -ne $ng[3])) 'Nonvacuous transported Y differences'
        Require ($row.candidateGradient -cne $row.glGradient) 'Exact-gradient failure retained'
        $lod=(Vector $glQuery.clampedUnclampedImplicitFine 4)[0]
        Same (Vector $row.candidateLodValid 4) @($lod,1,0,1)
        Gate $row 'lodMatchesGL';Gate $row 'gradientMatchesGL' '0';Gate $row 'originalUVUsed'
    }
    foreach($variant in 0..3){foreach($wave in 0..2){$row=Unique $Lines "^Rephase46591Matrix variant=$variant wave=$wave "
        $own=Unique $Lines "^Rephase46591Wave wave=$wave "
        ExactVector $row.nativeCandidate $own.candidateLodValid 4;ExactVector $row.glQuery $own.glQuery 4
        Gate $row 'lodMatches';Gate $row 'measuredNotAssumed'
    }}
    $negative=Unique $Lines '^Rephase46591Negative '
    Gate $negative 'kind' 'clipWInsteadOfReciprocal';Gate $negative 'glLodMatches' '0'
    Gate $negative 'originalPacketExact';Gate $negative 'negativeNonvacuous'
    foreach($case in 0..5){$row=Unique $Lines "^Rephase46591Invalid case=$case "
        Gate $row 'extent' @('0','16385','1335.5','1335','1335','1335')[$case]
        Gate $row 'wControl' @('0','0','0','2','3','4')[$case]
        Gate $row 'originalPacketExact';Gate $row 'nativeFineGradientExact';Gate $row 'valid' '0'
    }
    $even=Unique $Lines '^Rephase46591Even '
    foreach($pair in @(@('targetExtent','1544,1336'),@('viewportOrigin','0,1'),@('logicalPixel','628,1030'),@('nativeFineGradientExact','1'),@('mipExact','1'),@('valid','1'),@('capturedGeometryOnly','1'),@('originalRGBNotReplayed','1'))){Gate $even $pair[0] $pair[1]}
    foreach($pair in @(@('Anchor',2),@('Wave',3),@('Matrix',12),@('Invalid',6))){Require (@($Lines|Where-Object{$_ -match "^Rephase46591$($pair[0]) "}).Count -eq $pair[1]) 'Bounded unique rows'}
    $pass=Unique $Lines '^PASS Rephase46591 '
    foreach($pair in @(@('waves','3'),@('alignedLod','3'),@('exactGlGradients','0'),@('variantWaveLodMatches','12'),@('matrixSamples','12'),@('invalidCases','6'),@('debugLayerErrors','0'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $pass $pair[0] $pair[1]}
    foreach($key in 'originalPacketRepeatExact','emittedClipSOExact','hardwareQuadUnchanged','invalidExtentFallbackExact','invalidValidityWithheld','wrongWNegative','evenFineGradientExact','evenMipExact','oddRestoreAfterEvenExact','syntheticOnly','originalWaterRGBNotReplayed'){Gate $pass $key}
}
function CheckRephaseRenderer([string[]]$Lines) {
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Complete renderer measurement, not the aborted failed assumption run'
    Require (@($Lines|Where-Object{$_ -match '^RephaseRendererCase '}).Count -eq 36) 'Complete six-case six-pass matrix'
    $changed=0;$fineChanges=0;$evenRejects=0
    foreach($fixture in 0..5){foreach($pass in 0..5){$row=Unique $Lines "^RephaseRendererCase fixture=$fixture .*\bpass=$pass\b"
        Gate $row 'extent' $(if($fixture%2){'64,64'}else{'64,63'})
        Gate $row 'perspective' $(if($fixture -ge 2){'1'}else{'0'});Gate $row 'clipped' $(if($fixture -ge 4){'1'}else{'0'})
        Gate $row 'candidate' $(if($pass -eq 3){'1'}else{'0'});Gate $row 'nativeFine' $(if($pass -eq 2){'1'}else{'0'})
        Gate $row 'inactive' $(if($pass -eq 1){'1'}else{'0'})
        foreach($key in 'alphaCoverageExact','d32Exact','originalNotRebased','syntheticMaps','basicOpticsOnly'){Gate $row $key};Gate $row 'productionAccepted' '0'
        if($pass -eq 0){Gate $row 'exactPlanes' '0'}elseif($pass -eq 1 -or $pass -ge 4){Gate $row 'exactPlanes' '4';Gate $row 'normalChanged' '0'}
        if($pass -eq 3){
            $changed+=[int]$row.normalChanged;$fineChanges+=[int]([int]$row.fineExactPlanes -lt 4)
            $isRejected=$fixture%2 -eq 1 -and [int]$row.fineExactPlanes -ne 4
            Gate $row 'evenFineRejected' ([int]$isRejected).ToString();$evenRejects+=[int]$isRejected
        }else{Gate $row 'evenFineRejected' '0'}
    }}
    $failed=Unique $Lines '^RephaseRendererCase fixture=5 .*\bpass=3\b'
    Gate $failed 'evenFineRejected';Require ([int]$failed.fineExactPlanes -lt 4) 'Failed even candidate gate is rejected, not waived'
    $summary=Unique $Lines '^PASS RephaseRenderer '
    foreach($pair in @(@('cases','6'),@('passes','36'),@('changedNormalCases',"$changed"),@('changedVersusFine',"$fineChanges"),@('evenFineMismatchCases',"$evenRejects"),@('debugErrors','0'),@('originalCaptureTextureReplayed','0'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $pair[0] $pair[1]}
    Require ($changed -gt 0 -and $fineChanges -gt 0 -and $evenRejects -eq 1) 'Nonvacuous measured effects and exact rejected count'
    foreach($key in 'candidateRejected','inactiveOriginalExact','originalRestoresExact','retainedVSRoot','alphaCoverageD32Exact','immutableOriginalsExact','viewerOpticsNotReplayed'){Gate $summary $key}
}
$rephaseRows=@(Get-Content -LiteralPath $rephasePath);$rendererRows=@(Get-Content -LiteralPath $rendererPath)
CheckRephase46591 $rephaseRows;CheckRephaseRenderer $rendererRows
$negativeCount=0
foreach($suite in 0..1){$lines=if($suite){$rendererRows}else{$rephaseRows};$text=$lines -join [char]10
    $mutations=if($suite){@(@('evenFineRejected=1','evenFineRejected=0'),@('evenFineMismatchCases=1','evenFineMismatchCases=0'),@('candidateRejected=1','candidateRejected=0'),@('originalRestoresExact=1','originalRestoresExact=0'),@('d32Exact=1','d32Exact=0'),@('viewerOpticsNotReplayed=1','viewerOpticsNotReplayed=0'),@('productionAccepted=0','productionAccepted=1'))}else{@(@('frame=46591','frame=14333'),@('targetPadding=0','targetPadding=1'),@('capturedGradientUsed=0','capturedGradientUsed=1'),@('inactivePSExact=1','inactivePSExact=0'),@('candidateLodValid=3.671875','candidateLodValid=3.640625'),@('gradientMatchesGL=0','gradientMatchesGL=1'),@('invalidValidityWithheld=1','invalidValidityWithheld=0'),@('glLodMatches=0','glLodMatches=3'),@('productionAccepted=0','productionAccepted=1'))}
    foreach($m in $mutations){$new=$text.Replace($m[0],$m[1]);Require ($new -cne $text) 'Nonvacuous mutation';$rejected=$false
        try{if($suite){CheckRephaseRenderer $new.Split([char]10)}else{CheckRephase46591 $new.Split([char]10)}}catch{$rejected=$true}
        Require $rejected "Reject $($m[0])";++$negativeCount
    }
    $pattern=if($suite){'^RephaseRendererCase fixture=5 .*\bpass=3\b'}else{'^Rephase46591Wave wave=1 '}
    $selected=@($lines|Where-Object{$_ -match $pattern});Require ($selected.Count -eq 1) 'Unique nonvacuous negative row'
    foreach($kind in 'missing','duplicate'){$bad=if($kind -ceq 'missing'){@($lines|Where-Object{$_ -notmatch $pattern})}else{@($lines)+$selected};$rejected=$false
        try{if($suite){CheckRephaseRenderer $bad}else{CheckRephase46591 $bad}}catch{$rejected=$true};Require $rejected 'Missing/duplicate matrix row rejected';++$negativeCount
    }
}
Write-Output "[PASS] Rephase46591 capture-bound anchors/gradients/LOD controls and36 actual basic-renderer passes; negativeCases=$negativeCount"
Write-Output '[PASS] Three matching synthetic LODs are NOT exact-gradient/real-RGB parity; failed clipped-even fine comparison retained; candidateRejected=1 productionAccepted=0'
