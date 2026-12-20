# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$ReferenceArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_perspective20679_reference_20261005.log'))
$ErrorActionPreference='Stop'
# Validate original source float bits and independent raster packets first.
. (Join-Path $PSScriptRoot 'firedodo_water_raster20679_log_test.ps1')
function DFloat($Value){
    $bits=[BitConverter]::ToUInt32([BitConverter]::GetBytes([single]$Value),0)
    $exponent=($bits -shr 23) -band 255;$mantissa=$bits -band 0x7fffff
    if($exponent){$mantissa+=0x800000;$shift=[int]$exponent-150}else{$shift=-149}
    $v=[decimal]$mantissa;if($bits -band 0x80000000L){$v=-$v}
    if($shift -ge 0){for($i=0;$i -lt $shift;++$i){$v*=2}}else{for($i=0;$i -lt -$shift;++$i){$v/=2}}
    return $v
}
function NextFloat($Value){
    $f=[single]$Value;$bits=[BitConverter]::ToInt32([BitConverter]::GetBytes($f),0)
    if($f -gt 0){++$bits}else{--$bits}
    return [BitConverter]::ToSingle([BitConverter]::GetBytes([int]$bits),0)
}
function Area($A,$B,$C){return ($B[0]-$A[0])*($C[1]-$A[1])-($B[1]-$A[1])*($C[0]-$A[0])}
function DecimalPoint([int]$Combination,[int]$X,[int]$Y){
    $clipOffset=0;if($Combination -band 1){$clipOffset=4};$uvOffset=8;if($Combination -in 1,2){$uvOffset=14}
    $screen=@();$w=@();$source=@()
    for($v=0;$v -lt 3;++$v){$xv=DFloat $values[20*$v+$clipOffset];$yv=DFloat $values[20*$v+$clipOffset+1];$wv=DFloat $values[20*$v+$clipOffset+3]
        Require ($wv -gt 0) 'Positive original W';$w+=$wv;$screen+=,@((($xv/$wv+1)*3841/2),(($yv/$wv+1)*1978/2))
        $u=@();for($c=0;$c -lt 6;++$c){$u+=DFloat $values[20*$v+$uvOffset+$c]};$source+=,$u
    }
    $pixel=@(([decimal]$X+[decimal]0.5),([decimal]$Y+[decimal]0.5));$area=Area $screen[0] $screen[1] $screen[2]
    Require ($area -ne 0) 'Nondegenerate whole primitive'
    $t=@(((Area $pixel $screen[1] $screen[2])/$area/$w[0]),((Area $screen[0] $pixel $screen[2])/$area/$w[1]),((Area $screen[0] $screen[1] $pixel)/$area/$w[2]))
    $den=$t[0]+$t[1]+$t[2];Require ($den -gt 0) 'Positive reference denominator';$num=@();$uv=@()
    for($c=0;$c -lt 6;++$c){$n=$t[0]*$source[0][$c]+$t[1]*$source[1][$c]+$t[2]*$source[2][$c];$num+=$n;$uv+=$n/$den}
    return @{UV=$uv;Numerator=$num;Denominator=$den}
}
function CheckPerspective([string[]]$Rows){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete reference output'
    foreach($f in @(@('Point',16),@('Compare',32),@('Wave',12))){Require (@($Rows|Where-Object {$_ -match "^Perspective20679$($f[0]) "}).Count -eq $f[1]) "Complete $($f[0])"}
    $identity=Unique $Rows '^Perspective20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),
        @('exactBinary32Sources','1'),@('rationalArithmetic','1'),@('independentModels','2'),@('observedQuads','32'),@('roundingSelfChecks','24'),
        @('hardwareClippingUnmodeled','1'),@('GPUNotExecuted','1'),@('productionAccepted','0'))){Gate $identity $f[0] $f[1]}
    $gc=0;$nc=0;$ties=0;$gr=0;$nr=0;$beyondHalf=0
    for($comb=0;$comb -lt 4;++$comb){$points=@();$rounded=@()
        for($corner=0;$corner -lt 4;++$corner){$x=2178+($corner -band 1);$y=130+[int][math]::Floor($corner/2)
            $point=DecimalPoint $comb $x $y;$points+=,$point;$expected=@();foreach($v in $point.UV){$expected+=[single][double]$v};$rounded+=,$expected
            $row=Unique $Rows "^Perspective20679Point combination=$comb corner=$corner "
            Gate $row 'pixel' ("$x,$y");Gate $row 'modelsExact';Gate $row 'permutationsExact';Same (Vector $row 'roundedUV' 6) $expected
            $high=Vector $row 'referenceUV' 6;for($c=0;$c -lt 6;++$c){Require ([math]::Abs($high[$c]-[double]$point.UV[$c]) -lt 1e-12) 'Independent decimal perspective evaluation'}
            $observed=@();foreach($api in 'GL','D3D12'){
                $compare=Unique $Rows "^Perspective20679Compare combination=$comb api=$api corner=$corner "
                Gate $compare 'of' '6';Gate $compare 'mathematicalReferenceOnly'
                $u=Vector $compare 'observedUV' 6;$original=Unique $lines "^Raster20679Quad combination=$comb api=$api corner=$corner "
                Same $u (Vector $original 'uv' 6);$observed+=,$u;$error=Vector $compare 'errorULP' 6;$matched=0
                for($c=0;$c -lt 6;++$c){$gap=(DFloat (NextFloat $expected[$c]))-(DFloat $expected[$c]);Require ($gap -gt 0) 'Positive float spacing'
                    $ulp=((DFloat $u[$c])-$point.UV[$c])/$gap
                    Require ([math]::Abs($error[$c]-[double]$ulp) -lt 1e-9) 'Independent signed ULP distance'
                    if($u[$c] -eq $expected[$c]){++$matched};if([math]::Abs($error[$c]) -gt 0.5){++$beyondHalf}
                }
                Gate $compare 'nearestRoundedComponents' ([string]$matched);if($api -ceq 'GL'){$gr+=$matched}else{$nr+=$matched}
            }
            for($c=0;$c -lt 6;++$c){$ge=[math]::Abs((DFloat $observed[0][$c])-$point.UV[$c]);$ne=[math]::Abs((DFloat $observed[1][$c])-$point.UV[$c])
                if($ge -lt $ne){++$gc}elseif($ne -lt $ge){++$nc}else{++$ties}}
        }
        for($w=0;$w -lt 3;++$w){$row=Unique $Rows "^Perspective20679Wave combination=$comb wave=$w "
            Gate $row 'bottomLeftDy';Gate $row 'implicitGPUFootprintNotCertified';Same (Vector $row 'UV' 2) $rounded[2][(2*$w)..(2*$w+1)]
            $quantized=@();$fine=@();$analytic=@()
            for($axis=0;$axis -lt 2;++$axis){for($c=0;$c -lt 2;++$c){$component=2*$w+$c;$upper=2;$lower=0;if(-not $axis){$upper=3;$lower=2}
                $quantized+=[single]([double]$rounded[$upper][$component]-[double]$rounded[$lower][$component])
                $fine+=[single][double]($points[$upper].UV[$component]-$points[$lower].UV[$component])
                $den=$points[2].Denominator;$num=$points[2].Numerator[$component];$dn=$points[$upper].Numerator[$component]-$points[$lower].Numerator[$component]
                $dd=$points[$upper].Denominator-$points[$lower].Denominator;$analytic+=[single][double](($dn*$den-$num*$dd)/($den*$den))
            }}
            Same (Vector $row 'quantizedFine' 4) $quantized;Same (Vector $row 'exactFine' 4) $fine;Same (Vector $row 'analytic' 4) $analytic
        }
    }
    Require ($gc -eq 44 -and $nc -eq 32 -and $ties -eq 20 -and $gr -eq 24 -and $nr -eq 4 -and $beyondHalf -gt 0) 'Mixed mathematical accuracy, not final-rounding-only or an API parity certificate'
    $summary=Unique $Rows '^PASS perspectiveModelComponents='
    foreach($f in @(@('perspectiveModelComponents','96'),@('permutationComponents','576'),@('originalGLCloser',[string]$gc),@('nativeCloser',[string]$nc),
        @('equalDistance',[string]$ties),@('originalGLNearestRounded',[string]$gr),@('nativeNearestRounded',[string]$nr),@('of','96'),
        @('floatRoundingIntervalsExact','1'),@('textureNotReplayed','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
}
$rows=@(Get-Content -LiteralPath $ReferenceArchive);CheckPerspective $rows;$text=$rows -join [char]10
$mutations=@(@('exactBinary32Sources=1','exactBinary32Sources=0'),@('rationalArithmetic=1','rationalArithmetic=0'),@('modelsExact=1','modelsExact=0'),
    @('permutationsExact=1','permutationsExact=0'),@('GPUNotExecuted=1','GPUNotExecuted=0'),@('hardwareClippingUnmodeled=1','hardwareClippingUnmodeled=0'),
    @('roundedUV=-0.077038496732711792','roundedUV=-0.077'),@('errorULP=66.871396841791764','errorULP=0'),
    @('nativeCloser=32','nativeCloser=96'),@('originalGLNearestRounded=24','originalGLNearestRounded=96'),
    @('floatRoundingIntervalsExact=1','floatRoundingIntervalsExact=0'),@('textureNotReplayed=1','textureNotReplayed=0'),@('parityCertified=0','parityCertified=1'))
foreach($m in $mutations){Require ($text.Contains($m[0])) 'Nonvacuous reference mutation';$rejected=$false
    try{CheckPerspective $text.Replace($m[0],$m[1]).Split([char]10)}catch{$rejected=$true};Require $rejected "Rejected $($m[0])"}
foreach($pattern in '^Perspective20679Point combination=1 corner=2 ','^Perspective20679Compare combination=0 api=GL corner=2 ','^Perspective20679Wave combination=3 wave=2 '){
    $rejected=$false;try{CheckPerspective @($rows|Where-Object {$_ -notmatch $pattern})}catch{$rejected=$true};Require $rejected 'Missing reference evidence rejected'}
$duplicate=@($rows+@($rows|Where-Object {$_ -match '^Perspective20679Compare combination=0 api=GL corner=2 '}))
$rejected=$false;try{CheckPerspective $duplicate}catch{$rejected=$true};Require $rejected 'Duplicate reference evidence rejected'
Write-Output '[PASS] Exact rational homogeneous/projected models: 96 components, 576 permutation comparisons, 24 binary32 round-trip/tie controls; independent decimal evaluation and finite/analytic gradient reconstruction agree'
Write-Output '[PASS] All 32 original quad packets unchanged; closer-to-mathematical-reference GL44/native32/tie20, nearest-rounded GL24/native4; clipping remains unmodeled, no original sample/observer/parity certificate'
Write-Output '[PASS] 13 false accuracy/rounding/clipping/parity mutations plus four missing/duplicate evidence negatives rejected'
