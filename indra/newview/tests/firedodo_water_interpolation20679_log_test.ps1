# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$OrderArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_order20679_gpu_20261005.log'),
    [string]$QuotientArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quotient20679_gpu_20261005.log'),
    [string]$SampleArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quotient20679_samples_20261005.log'))
$ErrorActionPreference='Stop'
# Independently checked original vertex inputs, UVs, gradients and normals.
. (Join-Path $PSScriptRoot 'firedodo_water_raster20679_log_test.ps1')
function CountRows($Rows,[string]$Pattern,[int]$Count){Require (@($Rows|Where-Object {$_ -match $Pattern}).Count -eq $Count) "Complete $Pattern"}
function FBits($Value){return [BitConverter]::ToInt32([BitConverter]::GetBytes([single]$Value),0)}
function CheckInterpolation([string[]]$Order,[string[]]$Quotient,[string[]]$Samples){
    foreach($rows in @($Order,$Quotient,$Samples)){Require (-not ($rows -match 'FAIL:|truncated|fatal error')) 'Complete successful interpolation output'}
    $o=Unique $Order '^Order20679Input ';$q=Unique $Quotient '^Quotient20679Input '
    foreach($r in $o,$q){foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),@('productionAccepted','0'))){Gate $r $f[0] $f[1]}}
    foreach($f in @(@('permutations','6'),@('vertexValuesUnchanged','1'),@('cullingDisabled','1'),@('originalNeighborUnobserved','1'))){Gate $o $f[0] $f[1]}
    foreach($f in @(@('fragmentPaths','2'),@('originalVertexOrder','1'),@('clipsUnchanged','1'),@('originalMipSamplesNotYetReplayed','1'))){Gate $q $f[0] $f[1]}
    foreach($f in @(@('Permutation',6),@('Clip',144),@('Quad',192),@('Gradient',144),@('Agreement',48))){CountRows $Order "^Order20679$($f[0]) " $f[1]}
    foreach($f in @(@('Clip',48),@('Quad',64),@('Wave',48))){CountRows $Quotient "^Quotient20679$($f[0]) " $f[1]}
    $orders=@(@(0,1,2),@(1,2,0),@(2,0,1),@(0,2,1),@(2,1,0),@(1,0,2))
    $originalUV=@{};$originalGradient=@{};$normal=@{}
    foreach($api in 'GL','D3D12'){
        $set=0;if($api -ceq 'D3D12'){$set=3}
        $prior=@($normalArchive|Where-Object {$_ -match "^gradientSet=$set "});Require ($prior.Count -eq 1) 'Independent original normal row'
        for($w=0;$w -lt 3;++$w){
            $anchor=Unique $lines "^Raster20679OriginalAnchor api=$api wave=$w "
            $originalUV["$api/$w"]=Vector $anchor 'originalUV' 2;$originalGradient["$api/$w"]=Vector $anchor 'originalDefault' 4
            $m=[regex]::Match($prior[0],"wave=$w UV=\S+ DXDY=\S+ GL=(\S+) native=");Require $m.Success 'Original normal vector'
            $normal["$api/$w"]=Vector (Fields ('normal='+$m.Groups[1].Value)) 'normal' 3
        }
    }
    for($p=0;$p -lt 6;++$p){
        $perm=Unique $Order "^Order20679Permutation permutation=$p "
        Same (Vector $perm 'order' 3) $orders[$p];Gate $perm 'windingReversed' ([string][int]($p -ge 3));Gate $perm 'textureNotReplayed';Gate $perm 'productionAccepted' '0'
        for($comb=0;$comb -lt 4;++$comb){foreach($api in 'GL','D3D12'){
            for($v=0;$v -lt 3;++$v){
                $clip=Unique $Order "^Order20679Clip permutation=$p combination=$comb api=$api vertex=$v "
                Gate $clip 'sourceVertex' ([string]$orders[$p][$v]);Gate $clip 'inputExact'
                $base=Unique $lines "^WaterLiteralVertex region=2 variant=$comb setup=0 api=$api vertex=$($orders[$p][$v]) "
                Same (Vector $clip 'clip' 4) (Vector $base 'observedClip' 4)
            }
            $glQuad=0;$glGrad=0
            for($corner=0;$corner -lt 4;++$corner){
                $row=Unique $Order "^Order20679Quad permutation=$p combination=$comb api=$api corner=$corner "
                Gate $row 'covered';Gate $row 'pixel' ("{0},{1}" -f (2178+($corner -band 1)),(130+[int][math]::Floor($corner/2)))
                $u=Vector $row 'uv' 6;$b=Vector (Unique $lines "^Raster20679Quad combination=$comb api=$api corner=$corner ") 'uv' 6;Same $u $b
                $g=Vector (Unique $lines "^Raster20679Quad combination=0 api=GL corner=$corner ") 'uv' 6
                for($c=0;$c -lt 6;++$c){if($u[$c] -eq $g[$c]){++$glQuad}}
            }
            for($w=0;$w -lt 3;++$w){
                $row=Unique $Order "^Order20679Gradient permutation=$p combination=$comb api=$api wave=$w "
                $base=Unique $lines "^Raster20679Gradient combination=$comb api=$api wave=$w "
                foreach($field in 'default','fine','coarse'){Same (Vector $row $field 4) (Vector $base $field 4)}
                foreach($g in 'fineQuadExact','coarseQuadExact','defaultFineExact','bottomLeftDy'){Gate $row $g}
                $d=Vector $row 'default' 4;for($c=0;$c -lt 4;++$c){if($d[$c] -eq $originalGradient["GL/$w"][$c]){++$glGrad}}
            }
            $row=Unique $Order "^Order20679Agreement permutation=$p combination=$comb api=$api "
            foreach($f in @(@('ownBaseQuadComponents','24'),@('ofQuad','24'),@('ownBaseGradientComponents','12'),@('ofGradient','12'),
                @('originalGLQuadComponents',[string]$glQuad),@('originalGLGradientComponents',[string]$glGrad),@('selectedScissorExact','1'),@('sampleAgreementNotImplied','1'),@('productionAccepted','0'))){Gate $row $f[0] $f[1]}
        }}
    }
    $summary=Unique $Order '^PASS orderOriginalAnchorWaves='
    foreach($f in @(@('orderOriginalAnchorWaves','6'),@('emittedClips','144'),@('coveredQuadPixels','192'),@('gradientWaves','144'),
        @('fineQuadReconstructions','144'),@('coarseQuadReconstructions','144'),@('originalRestoreExact','1'),@('debugLayerErrors','0'),
        @('textureNotReplayed','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
    $candidate=@{};$ratioExact=0;$ratioTotal=0;$changedUV=0;$changedGradient=0
    for($path=0;$path -lt 2;++$path){for($comb=0;$comb -lt 4;++$comb){foreach($api in 'GL','D3D12'){
        for($v=0;$v -lt 3;++$v){$clip=Unique $Quotient "^Quotient20679Clip path=$path combination=$comb api=$api vertex=$v "
            Gate $clip 'originalClipExact';Same (Vector $clip 'clip' 4) (Vector (Unique $lines "^WaterLiteralVertex region=2 variant=$comb setup=0 api=$api vertex=$v ") 'observedClip' 4)}
        $quad=@()
        for($corner=0;$corner -lt 4;++$corner){
            $row=Unique $Quotient "^Quotient20679Quad path=$path combination=$comb api=$api corner=$corner "
            Gate $row 'covered';Gate $row 'originalNeighborObservation' '0';$u=Vector $row 'uv' 6;$quad+=,$u
            $base=Unique $Quotient "^Quotient20679Quad path=0 combination=$comb api=$api corner=$corner "
            $den=(Vector $row 'denominator' 1)[0];Require ($den -gt 0) 'Positive quotient denominator'
            foreach($field in @(@('numerator0',4),@('numerator1',4),@('denominator',1))){Same (Vector $row $field[0] $field[1]) (Vector $base $field[0] $field[1])}
            if(-not $path){Same $u (Vector (Unique $lines "^Raster20679Quad combination=$comb api=$api corner=$corner ") 'uv' 6)}
            else{
                $num=(Vector $row 'numerator0' 4)+(Vector $row 'numerator1' 4);$before=Vector $base 'uv' 6
                for($c=0;$c -lt 6;++$c){$cpu=[single]($num[$c]/$den);$ulp=[math]::Abs([long](FBits $u[$c])-[long](FBits $cpu))
                    Require ($ulp -le 1) 'Explicit quotient within one float ULP of independent numerator/denominator division'
                    if($ulp -eq 0){++$ratioExact};++$ratioTotal;if($u[$c] -ne $before[$c]){++$changedUV}}
            }
        }
        for($w=0;$w -lt 3;++$w){
            $row=Unique $Quotient "^Quotient20679Wave path=$path combination=$comb api=$api wave=$w "
            foreach($g in 'fineQuadExact','coarseQuadExact','defaultFineExact','originalShaderUnobserved'){Gate $row $g};Gate $row 'literalSourcePath' ([string]$path);Gate $row 'productionAccepted' '0'
            $u=Vector $row 'UV' 2;Same $u $quad[2][(2*$w)..(2*$w+1)];$d=Vector $row 'default' 4
            $fine=@();$coarse=@();$r=0;if($api -ceq 'D3D12'){$r=1}
            for($c=0;$c -lt 2;++$c){$fine+=[single]($quad[3][2*$w+$c]-$quad[2][2*$w+$c]);$coarse+=[single]($quad[2*$r+1][2*$w+$c]-$quad[2*$r][2*$w+$c])}
            for($c=0;$c -lt 2;++$c){$dy=[single]($quad[2][2*$w+$c]-$quad[0][2*$w+$c]);$fine+=$dy;$coarse+=$dy}
            Same $d $fine;Same (Vector $row 'fine' 4) $fine;Same (Vector $row 'coarse' 4) $coarse;Same (Vector $row 'originalDefault' 4) $originalGradient["$api/$w"]
            if(-not $path){Same $u $originalUV["$api/$w"];Same $d $originalGradient["$api/$w"]}
            else{$candidate["$comb/$api/$w"]=@{UV=$u;Gradient=$d};for($c=0;$c -lt 4;++$c){if($d[$c] -ne $originalGradient["$api/$w"][$c]){++$changedGradient}}}
        }
    }}}
    Require ($ratioTotal -eq 192 -and $ratioExact -eq 140 -and $changedUV -gt 0 -and $changedGradient -gt 0) 'Nonvacuous quotient reconstruction and changed varying/gradient observations'
    $summary=Unique $Quotient '^PASS quotientOriginalAnchorWaves='
    foreach($f in @(@('quotientOriginalAnchorWaves','6'),@('emittedClips','48'),@('coveredQuadPixels','64'),@('gradientWaves','48'),@('originalRestoreExact','1'),
        @('debugLayerErrors','0'),@('textureNotReplayed','1'),@('compiledInstructionEquivalenceUnproven','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
    $identity=Unique $Samples '^Quotient20679Samples '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('revision','9865571360290721318'),@('sets','14'),@('independentRasterInputs','48'),@('originalSixMips','1'))){Gate $identity $f[0] $f[1]}
    CountRows $Samples '^Quotient20679Sample ' 42;CountRows $Samples '^Quotient20679Match ' 14;$all=@{}
    for($set=0;$set -lt 14;++$set){$gm=0;$nm=0
        for($w=0;$w -lt 3;++$w){$row=Unique $Samples "^Quotient20679Sample set=$set wave=$w ";Gate $row 'APIExact'
            $u=Vector $row 'UV' 2;$d=Vector $row 'gradient' 4;$n=Vector $row 'GL' 3;Same $n (Vector $row 'native' 3)
            $api='GL';if($set%2){$api='D3D12'}
            if($set -lt 2 -or $set -ge 12){Same $u $originalUV["$api/$w"];Same $d $originalGradient["$api/$w"];Same $n $normal["$api/$w"]}
            elseif($set -lt 10){$comb=[int][math]::Floor(($set-2)/2);Same $u $candidate["$comb/$api/$w"].UV;Same $d $candidate["$comb/$api/$w"].Gradient}
            else{$comb=0;if($set -eq 11){$comb=1};Same $u $originalUV["$api/$w"];Same $d $candidate["$comb/$api/$w"].Gradient}
            for($c=0;$c -lt 3;++$c){if($n[$c] -eq $normal["GL/$w"][$c]){++$gm};if($n[$c] -eq $normal["D3D12/$w"][$c]){++$nm}}
            if($set -ge 2 -and $set -le 11){Same $n $normal["D3D12/$w"]};$all["$set/$w"]=$n
        }
        $row=Unique $Samples "^Quotient20679Match set=$set ";Gate $row 'originalGLComponents' ([string]$gm);Gate $row 'originalNativeComponents' ([string]$nm);Gate $row 'of' '9';Gate $row 'originalRGBAUnobserved'
        if($set -ge 2 -and $set -le 11){Require ($gm -eq 6 -and $nm -eq 9) 'Candidate remains native normal, not GL recovery'}
    }
    for($w=0;$w -lt 3;++$w){Same $all["0/$w"] $all["12/$w"];Same $all["1/$w"] $all["13/$w"];Same $all["2/$w"] $all["10/$w"];Same $all["5/$w"] $all["11/$w"]}
    $summary=Unique $Samples '^PASS quotientSamplePairs='
    foreach($f in @(@('quotientSamplePairs','42'),@('originalImplicitComponentsMatched','18'),@('originalRestoreExact','1'),@('uploadMipBytesExactBothAPIs','1'),
        @('fullWaterRGBReplayed','0'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
}
$orderRows=@(Get-Content -LiteralPath $OrderArchive);$quotientRows=@(Get-Content -LiteralPath $QuotientArchive);$sampleRows=@(Get-Content -LiteralPath $SampleArchive)
CheckInterpolation $orderRows $quotientRows $sampleRows
$text=@(($orderRows -join [char]10),($quotientRows -join [char]10),($sampleRows -join [char]10))
$mutations=@(@(0,'order=1,2,0','order=0,1,2'),@(0,'sourceVertex=2','sourceVertex=1'),@(0,'ownBaseQuadComponents=24','ownBaseQuadComponents=23'),
    @(0,'originalRestoreExact=1','originalRestoreExact=0'),@(0,'parityCertified=0','parityCertified=1'),@(1,'originalClipExact=1','originalClipExact=0'),
    @(1,'compiledInstructionEquivalenceUnproven=1','compiledInstructionEquivalenceUnproven=0'),@(1,'fineQuadExact=1','fineQuadExact=0'),
    @(1,'denominator=','denominator=NaN'),@(2,'APIExact=1','APIExact=0'),@(2,'originalGLComponents=6','originalGLComponents=9'),
    @(2,'GL=-0.031723499298095703','GL=NaN'),@(2,'fullWaterRGBReplayed=0','fullWaterRGBReplayed=1'),@(2,'productionAccepted=0','productionAccepted=1'))
foreach($m in $mutations){$t=@($text[0],$text[1],$text[2]);Require ($t[$m[0]].Contains($m[1])) 'Nonvacuous mutation';$t[$m[0]]=$t[$m[0]].Replace($m[1],$m[2])
    $rejected=$false;try{CheckInterpolation $t[0].Split([char]10) $t[1].Split([char]10) $t[2].Split([char]10)}catch{$rejected=$true};Require $rejected "Rejected $($m[1])"}
foreach($case in 0,1,2,3){$o=$orderRows;$q=$quotientRows;$s=$sampleRows
    if($case -eq 0){$o=@($o|Where-Object {$_ -notmatch '^Order20679Quad permutation=4 combination=1 api=GL corner=2 '})}
    if($case -eq 1){$q=@($q|Where-Object {$_ -notmatch '^Quotient20679Wave path=1 combination=3 api=D3D12 wave=2 '})}
    if($case -eq 2){$s=@($s|Where-Object {$_ -notmatch '^Quotient20679Sample set=3 wave=1 '})}
    if($case -eq 3){$s=@($s+@($s|Where-Object {$_ -match '^Quotient20679Sample set=3 wave=1 '}))}
    $rejected=$false;try{CheckInterpolation $o $q $s}catch{$rejected=$true};Require $rejected 'Missing/duplicate negative rejected'
}
Write-Output '[PASS] All six vertex orders: 144 exact reordered clips, 192 unchanged covered quad UVs and 144 unchanged original gradient waves; original restore exact'
Write-Output '[PASS] Explicit fragment quotient: 48 unchanged clips, 64 covered quad pixels, unchanged numerator/denominator planes; 192 independently divided UV components (140 float-exact, all within one ULP); fine/coarse quad differences exact'
Write-Output '[PASS] 42 original-texture API sample pairs and both implicit anchors restored; quotient remains original native normal, not GL recovery; 14 false mutations and four missing/duplicate negatives rejected'
