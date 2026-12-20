# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$RetainedArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_preclip20679_retainedW_gpu_20261006.log'),
      [string]$UnitArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_preclip20679_unitW_gpu_20261006.log'))
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_setup20679_log_test.ps1')
. (Join-Path $PSScriptRoot 'firedodo_water_vertexplanes20679_log_test.ps1')
function PWeights($Source,$Pixel){$a=Area $Source[0].Screen $Source[1].Screen $Source[2].Screen
    $r=@(((Area $Pixel $Source[1].Screen $Source[2].Screen)/$a),((Area $Source[0].Screen $Pixel $Source[2].Screen)/$a),((Area $Source[0].Screen $Source[1].Screen $Pixel)/$a))
    # Original-edge intersections have an exact zero opposite weight. Decimal
    # projected division can leave a <1e-24 cancellation residue; canonicalize
    # only that analytic zero, not a measured GPU value or nonzero float field.
    for($c=0;$c -lt 3;++$c){if([math]::Abs([double]$r[$c]) -lt 1e-24){$r[$c]=[decimal]0}}
    return $r}
function PFloat($Value){return [single][double]$Value}
function PBits($Actual,$Expected){Require ($Actual.Count -eq $Expected.Count) 'Private input vector size'
    for($c=0;$c -lt $Actual.Count;++$c){$a=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$Actual[$c]),0);$e=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$Expected[$c]),0)
        Require ($a -eq $e) ("Independent preclip input float bits component=$c actual=$($Actual[$c]) expected=$($Expected[$c])")}}
function PEqual($A,$B){if($A.Count -ne $B.Count){return $false};for($c=0;$c -lt $A.Count;++$c){if($A[$c] -ne $B[$c]){return $false}};return $true}
# Independent projected clipping and attribute reconstruction, not the runner's
# homogeneous edge routine. Both W policies, every fan root; no root selected.
$pcInputs=@{}
foreach($policy in 'retainedW','unitW'){for($comb=0;$comb -lt 4;++$comb){$source=SourcePolygon $comb;$clipped=ScreenClip $source
    foreach($api in 'GL','D3D12'){$original=@();for($v=0;$v -lt 3;++$v){$e=$vertexExpected["VS/$comb/$api/$v"]
        $original+=@{clip=$e.Clip;uv=$e.UV[0..3];tail=$e.UV[4..5];N0=$e.N[0..3];N1=@($e.N[4],$e.N[5],$e.D,0);basis=$e.Basis}}
        $pcInputs["$policy/$comb/$api/-1"]=$original;$points=@()
        foreach($p in $clipped){$lambda=PWeights $source $p.Screen;$z=[decimal]0;$n0=@();$n1=@();$basis=@();$uv=@();$tail=@()
            for($v=0;$v -lt 3;++$v){$z+=$lambda[$v]*(DFloat $original[$v].clip[2])/(DFloat $original[$v].clip[3]);$basis+=PFloat $lambda[$v]}
            for($c=0;$c -lt 4;++$c){$a=[decimal]0;$b=[decimal]0;for($v=0;$v -lt 3;++$v){$a+=$lambda[$v]*(DFloat $original[$v].N0[$c]);$b+=$lambda[$v]*(DFloat $original[$v].N1[$c])};$n0+=PFloat $a;$n1+=PFloat $b}
            for($c=0;$c -lt 6;++$c){if($c -lt 4){$uv+=PFloat $p.UV[$c]}else{$tail+=PFloat $p.UV[$c]}}
            $clip=@((PFloat ((2*$p.Screen[0]/3841-1)*$p.W)),(PFloat ((2*$p.Screen[1]/1978-1)*$p.W)),(PFloat ($z*$p.W)),(PFloat $p.W))
            if($policy -ceq 'unitW'){for($c=0;$c -lt 3;++$c){$clip[$c]=PFloat ((DFloat $clip[$c])/(DFloat $clip[3]))};$clip[3]=[single]1}
            $points+=@{clip=$clip;uv=$uv;tail=$tail;N0=$n0;N1=$n1;basis=$basis}
        }
        for($root=0;$root -lt 5;++$root){$fan=@();for($i=1;$i -lt 4;++$i){$fan+=@($points[$root],$points[($root+$i)%5],$points[($root+$i+1)%5])};$pcInputs["$policy/$comb/$api/$root"]=$fan}
    }
}}
function CheckPreclip([string[]]$Rows,[string]$Policy){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete private preclip output'
    foreach($f in @(@('Vertex',96),@('Quad',192),@('Derivative',432),@('Summary',20))){Require (@($Rows|Where-Object {$_ -match "^Preclip20679$($f[0]) "}).Count -eq $f[1]) "Complete preclip $($f[0])"}
    $id=Unique $Rows '^Preclip20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),
        @('exactXY','1'),@('childRounding','nearestEven'),@('WPolicy',$Policy),@('measuredVSProducts','1'),@('commonPassThroughVS','1'),@('allFanRoots','1'),
        @('perPixelFit','0'),@('originalNeighborObservation','0'),@('productionAccepted','0'))){Gate $id $f[0] $f[1]}
    $quads=@{};$derivatives=@{};$changedB=0;$changedU=0;$apiB=0;$apiU=0;$apiG=0
    for($comb=0;$comb -lt 4;++$comb){foreach($api in 'GL','D3D12'){
        foreach($root in -1,0){$input=$pcInputs["$Policy/$comb/$api/$root"];for($v=0;$v -lt $input.Count;++$v){$r=Unique $Rows "^Preclip20679Vertex combination=$comb api=$api root=$root vertex=$v "
            Gate $r 'count' ([string]$input.Count);Gate $r 'emittedExact';foreach($field in @(@('clip',4),@('uv',4),@('tail',2),@('N0',4),@('N1',4),@('basis',3))){PBits (Vector $r $field[0] $field[1]) $input[$v][$field[0]]}
            $clip=Vector $r 'clip' 4;Require ($clip[3] -gt 0) 'Positive private W';if($root -ge 0){Require ([math]::Abs($clip[0]) -le $clip[3] -and [math]::Abs($clip[1]) -le $clip[3]) 'No further XY clip required'}
        }}
        for($root=-1;$root -lt 5;++$root){$points=@();for($corner=0;$corner -lt 4;++$corner){$r=Unique $Rows "^Preclip20679Quad combination=$comb api=$api root=$root corner=$corner "
            $b=Vector $r 'rawBasis' 4;$u=Vector $r 'implicitUV' 6;$n=Vector $r 'numerator' 6;$d=(Vector $r 'denominator' 1)[0];Require ($b[3] -eq 1 -and $d -gt 0) 'Covered finite private output';Gate $r 'covered'
            $e=$vertexExpected["Quad/$comb/$api/$corner"];$sameB=[int](PEqual $b $e.Basis);$sameU=[int](PEqual $u $e.UV)
            Gate $r 'basisSameBaseline' ([string]$sameB);Gate $r 'UVSameBaseline' ([string]$sameU);Gate $r 'perspectiveUVMeaningPreserved' ([string][int]($Policy -ceq 'retainedW' -or $root -lt 0))
            if($root -eq -1){PBits $b $e.Basis;PBits $u $e.UV;PBits $n $e.N;PBits @($d) @($e.D)}else{$changedB+=1-$sameB;$changedU+=1-$sameU}
            $points+=,@{Basis=$b;UV=$u;N=$n;D=$d};$quads["$comb/$api/$root/$corner"]=$points[$corner]
        }
            for($p=0;$p -lt 9;++$p){$r=Unique $Rows "^Preclip20679Derivative combination=$comb api=$api root=$root selector=$p ";$g=Vector $r 'value' 4
                $old=Unique $Rows "^Preclip20679Derivative combination=$comb api=$api root=-1 selector=$p ";Gate $r 'sameBaseline' ([string][int](PEqual $g (Vector $old 'value' 4)))
                # Hardware top row is bottom-left row0 for GL, row1 for native.
                # Retain the original admitted API coarse-row policy, not a fit.
                if($p -ge 3){$x=3;$y=2;if($p -ge 6 -and $api -ceq 'GL'){$x=1;$y=0};$slot=$p%3;$expected=@()
                    if($slot -lt 2){$from=$x;$to=$y;if($slot -eq 1){$from=2;$to=0};for($c=0;$c -lt 4;++$c){$expected+=PFloat ($points[$from].UV[$c]-$points[$to].UV[$c])}}
                    else{foreach($pair in @(@($x,$y),@(2,0))){for($c=4;$c -lt 6;++$c){$expected+=PFloat ($points[$pair[0]].UV[$c]-$points[$pair[1]].UV[$c])}}}
                    Require (PEqual $g $expected) "Own quad derivatives policy=$Policy combination=$comb api=$api root=$root selector=$p actual=$g expected=$expected"
                }
                $derivatives["$comb/$api/$root/$p"]=$g
            }
        }
    }}
    for($comb=0;$comb -lt 4;++$comb){for($root=0;$root -lt 5;++$root){$b=0;$u=0;$g=0
        for($c=0;$c -lt 4;++$c){$gl=$quads["$comb/GL/$root/$c"];$nv=$quads["$comb/D3D12/$root/$c"];$b+=[int](PEqual $gl.Basis $nv.Basis);$u+=[int](PEqual $gl.UV $nv.UV)}
        for($p=0;$p -lt 9;++$p){$g+=[int](PEqual $derivatives["$comb/GL/$root/$p"] $derivatives["$comb/D3D12/$root/$p"])};$apiB+=$b;$apiU+=$u;$apiG+=$g
        $r=Unique $Rows "^Preclip20679Summary combination=$comb root=$root ";foreach($f in @(@('APIBasisExact',[string]$b),@('APIUVExact',[string]$u),@('APIGradientExact',[string]$g),@('corners','4'),@('selectors','9'),@('noRootSelected','1'))){Gate $r $f[0] $f[1]}
    }}
    $end=Unique $Rows '^PASS preclipDrawCases='
    foreach($f in @(@('preclipDrawCases','48'),@('restoredBaselines','8'),@('originalAnchorWaves','6'),@('passThroughBaselineExact','1'),@('emittedVertexBitsExact','1'),@('debugLayerErrors','0'),
        @('APIBasisExact',[string]$apiB),@('APIUVExact',[string]$apiU),@('APIGradientExact',[string]$apiG),@('changedBasisQuads',[string]$changedB),@('changedUVQuads',[string]$changedU),
        @('textureNotReplayed','1'),@('hiddenWeightsUnobserved','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $end $f[0] $f[1]}
    Require ($apiU -eq 0 -and $changedB -eq 160 -and $changedU -eq 160) 'Interventions nonvacuous, no implicit UV parity'
    return @{Basis=$apiB;UV=$apiU;Gradient=$apiG;Quads=$quads;Derivatives=$derivatives}
}
$pcRetained=@(Get-Content -LiteralPath $RetainedArchive);$pcUnit=@(Get-Content -LiteralPath $UnitArchive)
$pcRetainedResult=CheckPreclip $pcRetained 'retainedW';$pcUnitResult=CheckPreclip $pcUnit 'unitW'
Same @($pcRetainedResult.Basis,$pcRetainedResult.UV,$pcRetainedResult.Gradient) @(4,0,10)
Same @($pcUnitResult.Basis,$pcUnitResult.UV,$pcUnitResult.Gradient) @(10,0,46)
foreach($policy in 'retainedW','unitW'){$result=$pcRetainedResult;if($policy -ceq 'unitW'){$result=$pcUnitResult}
    foreach($api in 'GL','D3D12'){$maxB=0.0;$maxP=0.0;$nearestB=0;$nearestP=0
        for($comb=0;$comb -lt 4;++$comb){$source=SourcePolygon $comb;for($root=0;$root -lt 5;++$root){for($corner=0;$corner -lt 4;++$corner){
            $pixel=@(([decimal](2178+($corner -band 1))+[decimal]0.5),([decimal](130+[int][math]::Floor($corner/2))+[decimal]0.5));$lambda=PWeights $source $pixel;$q=$result.Quads["$comb/$api/$root/$corner"]
            for($c=0;$c -lt 3;++$c){$round=PFloat $lambda[$c];$gap=(DFloat (NextFloat $round))-(DFloat $round);$err=((DFloat $q.Basis[$c])-$lambda[$c])/$gap
                $maxB=[math]::Max($maxB,[math]::Abs([double]$err));$nearestB+=[int]($q.Basis[$c] -eq $round)}
            for($c=0;$c -lt 7;++$c){$ref=[decimal]0;for($v=0;$v -lt 3;++$v){$vs=$vertexExpected["VS/$comb/$api/$v"];$value=$vs.D;if($c -lt 6){$value=$vs.N[$c]};$ref+=$lambda[$v]*(DFloat $value)}
                $round=PFloat $ref;$gap=(DFloat (NextFloat $round))-(DFloat $round);$actual=$q.D;if($c -lt 6){$actual=$q.N[$c]};$err=((DFloat $actual)-$ref)/$gap
                $maxP=[math]::Max($maxP,[math]::Abs([double]$err));$nearestP+=[int]($actual -eq $round)}
        }}}
        Write-Output "Preclip independent metric policy=$policy api=$api basisMaxOwnULP=$maxB basisNearest=$nearestB/240 measuredVSPlaneMaxOwnULP=$maxP measuredVSPlaneNearest=$nearestP/560 hiddenStageAttribution=0"
    }
}
$pcText=$pcRetained -join [char]10
$mutations=@(@('exactXY=1','exactXY=0'),@('childRounding=nearestEven','childRounding=fitted'),@('WPolicy=retainedW','WPolicy=unitW'),
    @('measuredVSProducts=1','measuredVSProducts=0'),@('commonPassThroughVS=1','commonPassThroughVS=0'),@('allFanRoots=1','allFanRoots=0'),
    @('perPixelFit=0','perPixelFit=1'),@('emittedExact=1','emittedExact=0'),@('covered=1','covered=0'),@('perspectiveUVMeaningPreserved=1','perspectiveUVMeaningPreserved=0'),
    @('basisSameBaseline=0','basisSameBaseline=1'),@('UVSameBaseline=0','UVSameBaseline=1'),@('noRootSelected=1','noRootSelected=0'),
    @('passThroughBaselineExact=1','passThroughBaselineExact=0'),@('restoredBaselines=8','restoredBaselines=7'),@('emittedVertexBitsExact=1','emittedVertexBitsExact=0'),
    @('debugLayerErrors=0','debugLayerErrors=1'),@('APIBasisExact=4 APIUVExact=0 APIGradientExact=10','APIBasisExact=80 APIUVExact=80 APIGradientExact=180'),
    @('textureNotReplayed=1','textureNotReplayed=0'),@('hiddenWeightsUnobserved=1','hiddenWeightsUnobserved=0'),@('originalObserverNotCertified=1','originalObserverNotCertified=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),@('N0=-0.23069345951080322','N0=NaN'),@('basis=1,0,0','basis=0,1,0'))
foreach($m in $mutations){Require ($pcText.Contains($m[0])) 'Nonvacuous preclip mutation';$rejected=$false;try{$null=CheckPreclip ($pcText.Replace($m[0],$m[1]).Split([char]10)) 'retainedW'}catch{$rejected=$true};Require $rejected 'False preclip claim rejected'}
foreach($pattern in '^Preclip20679Input ','^Preclip20679Vertex combination=0 api=GL root=0 vertex=0 ','^Preclip20679Quad combination=0 api=GL root=0 corner=0 ',
    '^Preclip20679Derivative combination=0 api=GL root=0 selector=0 ','^Preclip20679Summary combination=0 root=0 ','^PASS preclipDrawCases='){
    $picked=@($pcRetained|Where-Object {$_ -match $pattern});Require ($picked.Count -eq 1) 'Nonvacuous missing/duplicate case'
    foreach($candidate in @(@($pcRetained|Where-Object {$_ -notmatch $pattern}),@($pcRetained+$picked))){$rejected=$false;try{$null=CheckPreclip $candidate 'retainedW'}catch{$rejected=$true};Require $rejected 'Incomplete/duplicate output rejected'}
}
Write-Output 'PASS independent preclip geometry bits, measured VS products, 96 GPU cases, 16 baseline restores, 384 covered quad outputs, 864 derivative outputs, all roots/W policies; 25 mutations and 12 missing/duplicate negatives rejected; production/parity not accepted.'
