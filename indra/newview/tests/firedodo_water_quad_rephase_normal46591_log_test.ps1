# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$NormalLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase_normal46591_gpu_20261008.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$normalPath=$NormalLog
$null=. (Join-Path $PSScriptRoot 'firedodo_water_quad_rephase46591_log_test.ps1')
$originalNormalRows=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal46591_live_20261008.log'))
function CheckNormal46591([string[]]$Lines){
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Successful complete two-stage measurement'
    $input=Unique $Lines '^RephaseNormal46591Input '
    foreach($p in @(@('frame','46591'),@('pixel','628,1030'),@('extent','1544,1335'),@('primitive','14894'),@('draw','7'),@('local','46'),@('texture','3947'),@('revision','9865571360290721318'),@('mips','6'),@('sets','17'),@('neighborPoints','3'))){Gate $input $p[0] $p[1]}
    foreach($key in 'canonicalPacket','freshGradientGPUComputed','originalTextureBytes'){Gate $input $key}
    foreach($key in 'originalRasterReplayed','fullWaterRGBReplayed','productionAccepted','parityCertified'){Gate $input $key '0'}
    Require (@($Lines|Where-Object{$_ -match '^RephaseNormal46591Sample '}).Count -eq 51) 'Bounded complete51 sample matrix'
    foreach($set in 0..16){foreach($wave in 0..2){$row=Unique $Lines "^RephaseNormal46591Sample set=$set wave=$wave "
        foreach($key in 'apiExact','originalUVUsed','originalTextureUsed','literalGradientControl'){Gate $row $key};Gate $row 'productionAccepted' '0'
        ExactVector $row.gl $row.native 4;Gate @{alpha=(Vector $row.gl 4)[3].ToString()} 'alpha' '1'
        $null=Vector $row.gradient 4;$null=Vector $row.uv 2
        if($set -lt 8){$anchor=Unique $footprintRows "^Footprint46591Anchor api=$(if($set -eq 0){'GL'}else{'D3D12'}) "
            $uv=Vector $anchor.uv 6;Same (Vector $row.uv 2) @($uv[2*$wave],$uv[2*$wave+1])
            if($set -in 0,1,2,3,7){$grad=Unique $footprintRows "^Footprint46591Borrow source=$(if($set -in 0,2){'GL'}else{'D3D12'}) wave=$wave ";ExactVector $row.gradient $grad.fine 4}
            elseif($set -eq 4){$candidate=Unique $rephaseRows "^Rephase46591Wave wave=$wave ";ExactVector $row.gradient $candidate.candidateGradient 4}
            elseif($set -eq 6){Same (Vector $row.gradient 4) @(0,0,0,0)}
        }
        if($set -in 0,1){$packet=Unique $originalNormalRows "NativeWaterWavePacket v1 frame=46591 region=-1 pixel=628,1030 plane=$($wave+2) "
            # Original viewer log uses nine decimal digits; compare its float32
            # values, not the different decimal spellings as double values.
            $stored=SingleVector $packet.$(if($set -eq 0){'gl'}else{'native'}) 4;$value=SingleVector $row.native 4;Same @($value[0],$value[1],$value[2]) @($stored[0],$stored[1],$stored[2])
        }
        if($set -in 2,4){$g=Unique $Lines "^RephaseNormal46591Sample set=0 wave=$wave ";ExactVector $row.native $g.native 4}
        if($set -in 3,7){$n=Unique $Lines "^RephaseNormal46591Sample set=1 wave=$wave ";ExactVector $row.native $n.native 4}
    }}
    $candidateChanges=0;$wrongChanges=0
    foreach($wave in 0..2){$c=Unique $Lines "^RephaseNormal46591Sample set=4 wave=$wave ";$n=Unique $Lines "^RephaseNormal46591Sample set=1 wave=$wave ";$w=Unique $Lines "^RephaseNormal46591Sample set=5 wave=$wave "
        $cv=Vector $c.native 4;$nv=Vector $n.native 4;$wv=Vector $w.native 4;foreach($component in 0..2){$candidateChanges+=[int]($cv[$component] -ne $nv[$component]);$wrongChanges+=[int]($cv[$component] -ne $wv[$component])}
    }
    Require ($candidateChanges -eq 2 -and $wrongChanges -eq 3) 'Nonvacuous correct/W-negative texture effect'
    Require (@($Lines|Where-Object{$_ -match '^RephaseNormal46591Neighbor '}).Count -eq 3) 'Exactly three covered fresh neighbor controls'
    foreach($point in 0..2){$row=Unique $Lines "^RephaseNormal46591Neighbor point=$point "
        Gate $row 'pixel' @('629,1030','628,1031','629,1031')[$point];Gate $row 'candidateGLComponents' '9';Gate $row 'nativeGLComponents' '6';Gate $row 'of' '9'
        Gate $row 'bothCovered';Gate $row 'originalNeighborNotObserved';Gate $row 'productionAccepted' '0'
        foreach($wave in 0..2){$g=Unique $Lines "^RephaseNormal46591Sample set=$((8+3*$point)) wave=$wave ";$c=Unique $Lines "^RephaseNormal46591Sample set=$((10+3*$point)) wave=$wave ";ExactVector $g.native $c.native 4}
    }
    $pass=Unique $Lines '^PASS RephaseNormal46591 '
    foreach($p in @(@('APIWavePairs','51'),@('originalGLComponents','9'),@('originalNativeComponents','9'),@('candidateGLComponents','9'),@('candidateChangedComponents','2'),@('wrongWChangedComponents','3'),@('neighborCandidateGLComponents','27'),@('neighborNativeGLComponents','18'),@('neighborOf','27'),@('nativeLiteralDebugErrors','0'))){Gate $pass $p[0] $p[1]}
    foreach($key in 'sourceIdentityValidated','allOriginalUVAnchorsExact','originalNativeGradientExact','originalNativeRestoreExact','uploadMipBytesExactBothAPIs','canonicalPacketImmutable','zeroGradientNegative','candidateGradientNotCaptured','twoStageLiteralReplay'){Gate $pass $key}
    foreach($key in 'originalRasterReplayed','fullWaterRGBReplayed','productionAccepted','parityCertified'){Gate $pass $key '0'}
}
$rows=@(Get-Content -LiteralPath $normalPath);CheckNormal46591 $rows;$text=$rows -join [char]10;$negativeCount=0
foreach($m in @(@('frame=46591','frame=14333'),@('revision=9865571360290721318','revision=9865571360290721319'),@('sets=17','sets=16'),@('canonicalPacket=1','canonicalPacket=0'),@('apiExact=1','apiExact=0'),@('originalNativeGradientExact=1','originalNativeGradientExact=0'),@('candidateGradientNotCaptured=1','candidateGradientNotCaptured=0'),@('originalNativeRestoreExact=1','originalNativeRestoreExact=0'),@('originalNeighborNotObserved=1','originalNeighborNotObserved=0'),@('candidateChangedComponents=2','candidateChangedComponents=0'),@('wrongWChangedComponents=3','wrongWChangedComponents=0'),@('fullWaterRGBReplayed=0','fullWaterRGBReplayed=1'),@('productionAccepted=0','productionAccepted=1'))){
    $bad=$text.Replace($m[0],$m[1]);Require ($bad -cne $text) 'Nonvacuous negative';$rejected=$false;try{CheckNormal46591 $bad.Split([char]10)}catch{$rejected=$true};Require $rejected "Reject $($m[0])";++$negativeCount
}
$pattern='^RephaseNormal46591Sample set=4 wave=0 ';$selected=@($rows|Where-Object{$_ -match $pattern})
foreach($kind in 'missing','duplicate'){$bad=if($kind -ceq 'missing'){@($rows|Where-Object{$_ -notmatch $pattern})}else{@($rows)+$selected};$rejected=$false
    try{CheckNormal46591 $bad}catch{$rejected=$true};Require $rejected 'Missing/duplicate candidate sample rejected';++$negativeCount
}
Write-Output "[PASS] Original-texture two-stage rephase46591:51 API-wave pairs,9 original GL/native anchor components,27 fresh neighbor candidate components; negativeCases=$negativeCount"
Write-Output '[PASS] Real original mip bytes and local samples validated; original implicit raster/full water RGB/production parity NOT certified'
