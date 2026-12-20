# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$SamePassLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_same_pass_normal46591_gpu_20261008.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$samePassPath=$SamePassLog
# Keep the previous source, capture, synthetic, renderer and literal controls.
$null=. (Join-Path $PSScriptRoot 'firedodo_water_quad_rephase_normal46591_log_test.ps1')
function CheckSamePass46591([string[]]$Lines){
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Complete successful same-pass archive'
    $metadata=Unique $Lines '^SamePassNormal46591Input '
    foreach($p in @(@('frame','46591'),@('pixel','628,1030'),@('extent','1544,1335'),@('primitive','14894'),@('draw','7'),@('local','46'),@('texture','3947'),@('revision','9865571360290721318'),@('mips','6'))){Gate $metadata $p[0] $p[1]}
    foreach($key in 'originalTextureBytes','ownRasterUV','shaderComputedGradient'){Gate $metadata $key}
    foreach($key in 'literalGradientUsed','productionVSReplayed','fullWaterRGBReplayed','productionAccepted','parityCertified'){Gate $metadata $key '0'}
    Require (@($Lines|Where-Object{$_ -match '^SamePassNormal46591Sample '}).Count -eq 12) 'Twelve unique three-wave/four-point samples'
    $samePassChanges=0;$samePassFineMatches=0
    foreach($point in 0..3){foreach($wave in 0..2){
        $row=Unique $Lines "^SamePassNormal46591Sample point=$point .* wave=$wave "
        Gate $row 'pixel' @('628,1030','629,1030','628,1031','629,1031')[$point]
        Gate $row 'candidateGLComponents' '3'
        foreach($key in 'candidateValid','ownRasterUV','originalTextureBytes'){Gate $row $key}
        Gate $row 'literalGradientUsed' '0';Gate $row 'productionAccepted' '0'
        ExactVector $row.candidate $row.glImplicit 4;ExactVector $row.nativeImplicit $row.nativeFine 4
        foreach($name in 'glImplicit','nativeImplicit','nativeFine','candidate'){Require ((Vector $row.$name 4)[3] -eq 1) 'Covered sample alpha exact'}
        $g=Vector $row.glImplicit 4;$n=Vector $row.nativeImplicit 4;$c=Vector $row.candidate 4
        foreach($component in 0..2){$samePassChanges+=[int]($n[$component] -ne $c[$component]);$samePassFineMatches+=[int]($n[$component] -eq $g[$component])}
        $old=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase_normal46591_gpu_20261008.log'))
        $candidate=Unique $old "^RephaseNormal46591Sample set=$(if($point -eq 0){4}else{7+3*$point}) wave=$wave "
        ExactVector $row.candidate $candidate.native 4;ExactVector $row.gradient $candidate.gradient 4
        if($point -eq 0){foreach($api in 'GL','Native'){
            $packet=Unique $originalNormalRows "NativeWaterWavePacket v1 frame=46591 region=-1 pixel=628,1030 plane=$($wave+2) "
            $stored=SingleVector $packet.$(if($api -ceq 'GL'){'gl'}else{'native'}) 4
            $observed=SingleVector $row.$(if($api -ceq 'GL'){'glImplicit'}else{'nativeImplicit'}) 4
            Same @($observed[0],$observed[1],$observed[2]) @($stored[0],$stored[1],$stored[2])
        }}
    }}
    Require ($samePassChanges -eq 11 -and $samePassFineMatches -eq 25) 'Nonvacuous same-pass effect recomputed'
    Require (@($Lines|Where-Object{$_ -match '^SamePassNormal46591Fallback '}).Count -eq 6) 'Six unique invalid-input controls'
    foreach($control in 0..5){$row=Unique $Lines "^SamePassNormal46591Fallback control=$control "
        Gate $row 'wControl' @('2','3','4','0','0','0')[$control];Gate $row 'extent' @('1335','1335','1335','0','1335.5','16385')[$control]
        Gate $row 'waves' '3';Gate $row 'candidateValid' '0';Gate $row 'productionAccepted' '0'
        foreach($key in 'fineSampleExact','implicitUnchanged','geometryUnchanged'){Gate $row $key}
    }
    $summary=Unique $Lines '^SamePassNormal46591Summary '
    foreach($p in @(@('glAnchorComponents','9'),@('nativeAnchorComponents','9'),@('candidateGLComponents','36'),@('nativeFineGLComponents','25'),@('candidateChangedComponents','11'),@('wrongWChangedComponents','3'),@('coveredAPIPoints','8'),@('fallbackControls','6'),@('points','4'),@('debugErrors','0'))){Gate $summary $p[0] $p[1]}
    foreach($key in 'implicitFineExact','glMipBytesExact','nativeMipBytesExact','originalRestored','inputImmutable'){Gate $summary $key}
    foreach($key in 'productionVSReplayed','fullWaterRGBReplayed','productionAccepted','parityCertified'){Gate $summary $key '0'}
    Require (@($Lines|Where-Object{$_ -ceq 'PASS: private same-pass original normal texture sampling, captured geometry, GPU gradient, active wrong-W negative and exact restoration; full color unproven'}).Count -eq 1) 'One scoped completion statement'
}
$samePassRows=@(Get-Content -LiteralPath $samePassPath);CheckSamePass46591 $samePassRows
$samePassText=$samePassRows -join [char]10;$samePassNegativeCount=0
foreach($m in @(@('frame=46591','frame=14333'),@('mips=6','mips=9'),@('revision=9865571360290721318','revision=9865571360290721319'),@('shaderComputedGradient=1','shaderComputedGradient=0'),@('literalGradientUsed=0','literalGradientUsed=1'),@('candidateGLComponents=36','candidateGLComponents=35'),@('candidateChangedComponents=11','candidateChangedComponents=0'),@('wrongWChangedComponents=3','wrongWChangedComponents=0'),@('fineSampleExact=1','fineSampleExact=0'),@('originalRestored=1','originalRestored=0'),@('nativeMipBytesExact=1','nativeMipBytesExact=0'),@('debugErrors=0','debugErrors=1'),@('fullWaterRGBReplayed=0','fullWaterRGBReplayed=1'),@('productionVSReplayed=0','productionVSReplayed=1'),@('productionAccepted=0','productionAccepted=1'))){
    $bad=$samePassText.Replace($m[0],$m[1]);Require ($bad -cne $samePassText) 'Nonvacuous archive mutation'
    $rejected=$false;try{CheckSamePass46591 $bad.Split([char]10)}catch{$rejected=$true};Require $rejected "Reject $($m[0])";++$samePassNegativeCount
}
foreach($pattern in '^SamePassNormal46591Sample point=0 .* wave=0 ','^SamePassNormal46591Fallback control=0 '){
    foreach($kind in 'missing','duplicate'){$bad=if($kind -ceq 'missing'){@($samePassRows|Where-Object{$_ -notmatch $pattern})}else{@($samePassRows)+@($samePassRows|Where-Object{$_ -match $pattern})}
        $rejected=$false;try{CheckSamePass46591 $bad}catch{$rejected=$true};Require $rejected 'Missing/duplicate normal or fallback rejected';++$samePassNegativeCount}
}
Write-Output "[PASS] Same-pass original texture normals:36 candidate GL components,25 native fine GL components,11 changed components; six fallback controls; negativeCases=$samePassNegativeCount"
Write-Output '[PASS] Original capture, original-color admission and earlier renderer controls retained; production/full-color parity NOT certified'
