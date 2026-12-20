# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$VertexArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_vertexplanes20679_gpu_20261005.log'))
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_perspective20679_log_test.ps1')
$vertexRows=@(Get-Content -LiteralPath $VertexArchive)
$quotientRows=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_quotient20679_gpu_20261005.log'))
function VClose($Actual,$Expected,[double]$Tolerance=1e-9){Require ($Actual.Count -eq $Expected.Count) 'Vertex partition vector size'
    for($c=0;$c -lt $Actual.Count;++$c){Require ([math]::Abs($Actual[$c]-[double]$Expected[$c]) -lt $Tolerance) 'Independent vertex-plane calculation'}}
function VSpacing($Value){return (DFloat (NextFloat ([single][double]$Value)))-(DFloat ([single][double]$Value))}
function VLambda($Comb,$Corner){$offset=0;if($Comb -band 1){$offset=4};$screen=@()
    for($v=0;$v -lt 3;++$v){$w=DFloat $values[20*$v+$offset+3];$screen+=,@((((DFloat $values[20*$v+$offset])/$w+1)*3841/2),(((DFloat $values[20*$v+$offset+1])/$w+1)*1978/2))}
    $p=@(([decimal](2178+($Corner -band 1))+[decimal]0.5),([decimal](130+[int][math]::Floor($Corner/2))+[decimal]0.5));$area=Area $screen[0] $screen[1] $screen[2]
    return @(((Area $p $screen[1] $screen[2])/$area),((Area $screen[0] $p $screen[2])/$area),((Area $screen[0] $screen[1] $p)/$area))
}
# Expected terms use validated source float bits and raw TF/SO/basis packets,
# never the C++ partition output. Decimal projected barycentrics independently
# replace the C++ homogeneous rational solve. Raw basis is NOT normalized.
$vertexExpected=@{};$vertexMax=@{GL=@(0.0,0.0,0.0,0.0);D3D12=@(0.0,0.0,0.0,0.0)};$vertexNearest=0
for($comb=0;$comb -lt 4;++$comb){foreach($api in 'GL','D3D12'){
    $vs=@();for($v=0;$v -lt 3;++$v){$row=Unique $vertexRows "^VertexPlanes20679VS combination=$comb api=$api vertex=$v "
        $rawN=Vector $row 'actualN' 6;$rawD=(Vector $row 'actualD' 1)[0];Require ($rawD -gt 0) 'Positive actual VS D';$uv=Vector $row 'uploadedUV' 6
        $clip=Vector $row 'clip' 4;$basis=Vector $row 'actualBasis' 3;$w=(Vector $row 'sourceW' 1)[0];$ideal=@()
        for($c=0;$c -lt 7;++$c){$n=[decimal]1;if($c -lt 6){$n=DFloat $uv[$c]};$ideal+=($n/(DFloat $w))
            $actual=$rawD;if($c -lt 6){$actual=$rawN[$c]};if($actual -eq [single][double]$ideal[$c]){++$vertexNearest}}
        $vs+=,@{N=$rawN;D=$rawD;UV=$uv;W=$w;Clip=$clip;Basis=$basis;Ideal=$ideal};$vertexExpected["VS/$comb/$api/$v"]=$vs[$v]
    }
    for($corner=0;$corner -lt 4;++$corner){$raw=Unique $vertexRows "^VertexPlanes20679Quad combination=$comb api=$api corner=$corner "
        $basis=Vector $raw 'rawBasis' 4;$num=Vector $raw 'numerator' 6;$den=(Vector $raw 'denominator' 1)[0];Require ($den -gt 0) 'Positive exported fragment D'
        $lambda=VLambda $comb $corner;$ideal=DecimalPoint $comb (2178+($corner -band 1)) (130+[int][math]::Floor($corner/2))
        Require ([math]::Abs([double]($lambda[0]+$lambda[1]+$lambda[2]-1)) -lt 1e-20) 'Independent ideal partition of unity'
        $vertexExpected["Quad/$comb/$api/$corner"]=@{Basis=$basis;N=$num;D=$den;UV=(Vector $raw 'implicitUV' 6)}
        for($c=0;$c -lt 7;++$c){$n=[decimal]0;$m=[decimal]0;$b=[decimal]0
            for($v=0;$v -lt 3;++$v){$n+=$lambda[$v]*$vs[$v].Ideal[$c];$value=$vs[$v].D;if($c -lt 6){$value=$vs[$v].N[$c]};$value=DFloat $value
                $m+=$lambda[$v]*$value;$b+=(DFloat $basis[$v])*$value}
            $expected=$ideal.Denominator;$observed=$den;if($c -lt 6){$expected=$ideal.Numerator[$c];$observed=$num[$c]}
            Require ([math]::Abs([double]($n-$expected)) -lt 1e-20) 'Independent ideal planes close'
            $gap=VSpacing $expected;$terms=@((($m-$n)/$gap),(($b-$m)/$gap),(((DFloat $observed)-$b)/$gap),(((DFloat $observed)-$n)/$gap))
            Require ([math]::Abs([double]($terms[0]+$terms[1]+$terms[2]-$terms[3])) -lt 1e-12) 'Independent three-term plane closure'
            $vertexExpected["Terms/$comb/$api/$corner/$c"]=$terms
            for($k=0;$k -lt 4;++$k){$vertexMax[$api][$k]=[math]::Max($vertexMax[$api][$k],[math]::Abs([double]$terms[$k]))}
        }
    }
}}
Require ($vertexNearest -eq 144) 'Observed VS nearest-rounded products 144/168, not assumed exact'
function CheckVertexPlanes([string[]]$Rows){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete vertex-plane GPU output'
    foreach($f in @(@('VS',24),@('Quad',32),@('Partition',224),@('Maximum',2))){Require (@($Rows|Where-Object {$_ -match "^VertexPlanes20679$($f[0]) "}).Count -eq $f[1]) "Complete vertex-plane $($f[0])"}
    $identity=Unique $Rows '^VertexPlanes20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),
        @('sameVSBinaryCompanions','1'),@('originalImplicitInternalsUnobserved','1'),@('rawBasisNotRenormalized','1'),@('perPixelFit','0'),@('productionAccepted','0'))){Gate $identity $f[0] $f[1]}
    for($comb=0;$comb -lt 4;++$comb){foreach($api in 'GL','D3D12'){
        for($v=0;$v -lt 3;++$v){$row=Unique $Rows "^VertexPlanes20679VS combination=$comb api=$api vertex=$v ";$e=$vertexExpected["VS/$comb/$api/$v"]
            $offset=8;if($comb -in 1,2){$offset=14};Same (Vector $row 'uploadedUV' 6) $values[(20*$v+$offset)..(20*$v+$offset+5)]
            Same (Vector $row 'clip' 4) (Vector (Unique $lines "^WaterLiteralVertex region=2 variant=$comb setup=0 api=$api vertex=$v ") 'observedClip' 4)
            Same (Vector $row 'sourceW' 1) @($values[20*$v+3]);Same (Vector $row 'actualN' 6) $e.N;Same (Vector $row 'actualD' 1) @($e.D)
            $oneHot=@(0,0,0);$oneHot[$v]=1;Same (Vector $row 'actualBasis' 3) $oneHot
            Gate $row 'originalUVObserved' ([string][int]($api -ceq 'D3D12'));foreach($f in 'emittedClipExact','oneHotExact','originalImplicitInternalsUnobserved'){Gate $row $f}
            # Cross-API raw vertex products are observed identical here, not
            # presumed nearest-rounded nor evidence of compiler equivalence.
            $other='GL';if($api -ceq 'GL'){$other='D3D12'};$o=$vertexExpected["VS/$comb/$other/$v"];Same $e.N $o.N;Same @($e.D) @($o.D)
        }
        for($corner=0;$corner -lt 4;++$corner){$row=Unique $Rows "^VertexPlanes20679Quad combination=$comb api=$api corner=$corner ";$e=$vertexExpected["Quad/$comb/$api/$corner"]
            Gate $row 'pixel' ("$(2178+($corner -band 1)),$(130+[int][math]::Floor($corner/2))");Gate $row 'baselineExact';Gate $row 'originalNeighborObservation' '0'
            Same (Vector $row 'rawBasis' 4) $e.Basis;Require ($e.Basis[3] -eq 1) 'Covered raw basis, no cleared agreement'
            $base=Unique $quotientRows "^Quotient20679Quad path=0 combination=$comb api=$api corner=$corner "
            $num=(Vector $base 'numerator0' 4)+(Vector $base 'numerator1' 4)
            Same (Vector $row 'numerator' 6) $num[0..5];Same (Vector $row 'denominator' 1) (Vector $base 'denominator' 1)
            Same (Vector $row 'implicitUV' 6) (Vector (Unique $lines "^Raster20679Quad combination=$comb api=$api corner=$corner ") 'uv' 6)
            for($c=0;$c -lt 7;++$c){$row=Unique $Rows "^VertexPlanes20679Partition combination=$comb api=$api corner=$corner component=$c "
                $kind='N';if($c -eq 6){$kind='D'};Gate $row 'plane' $kind;Gate $row 'exactClosure';Gate $row 'hiddenWeightsUnobserved'
                $actual=@();foreach($f in 'vertexULP','basisULP','remainingULP','totalULP'){$actual+=(Vector $row $f 1)[0]};VClose $actual $vertexExpected["Terms/$comb/$api/$corner/$c"]
            }
        }
        $max=Unique $Rows "^VertexPlanes20679Maximum api=$api ";$actual=@();foreach($f in 'vertexULP','basisULP','remainingULP','totalULP'){$actual+=(Vector $max $f 1)[0]};VClose $actual $vertexMax[$api]
        Gate $max 'planeOwnUpwardSpacing';Gate $max 'hiddenStageAttribution' '0'
    }}
    $summary=Unique $Rows '^PASS vertexPlanePackets='
    foreach($f in @(@('vertexPlanePackets','24'),@('coveredBasisQuads','32'),@('exactPartitions','224'),@('originalAnchorWaves','6'),@('nearestVSProducts',[string]$vertexNearest),@('of','168'),
        @('baselineExact','1'),@('restoreExact','1'),@('debugLayerErrors','0'),@('vertexOpcodeUnobserved','1'),@('hiddenInterpolationWeightsUnobserved','1'),
        @('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
    foreach($api in 'GL','D3D12'){Require ($vertexMax[$api][0] -lt 1 -and $vertexMax[$api][1] -gt 1 -and $vertexMax[$api][2] -gt 1) 'Small observed VS error, large basis difference and nonzero unassigned residual'}
}
CheckVertexPlanes $vertexRows;$vertexText=$vertexRows -join [char]10
$mutations=@(@('sameVSBinaryCompanions=1','sameVSBinaryCompanions=0'),@('originalImplicitInternalsUnobserved=1','originalImplicitInternalsUnobserved=0'),
    @('rawBasisNotRenormalized=1','rawBasisNotRenormalized=0'),@('perPixelFit=0','perPixelFit=1'),@('emittedClipExact=1','emittedClipExact=0'),
    @('oneHotExact=1','oneHotExact=0'),@('originalUVObserved=0','originalUVObserved=1'),@('baselineExact=1','baselineExact=0'),
    @('exactClosure=1','exactClosure=0'),@('hiddenWeightsUnobserved=1','hiddenWeightsUnobserved=0'),@('hiddenStageAttribution=0','hiddenStageAttribution=1'),
    @('nearestVSProducts=144','nearestVSProducts=168'),@('restoreExact=1','restoreExact=0'),@('parityCertified=0','parityCertified=1'),
    @('vertexULP=0.283974197552710','vertexULP=100.283974197552710'),@('actualN=-0.23069345951080322','actualN=NaN'),
    @('rawBasis=0.074676446616649628','rawBasis=0.0746'))
foreach($m in $mutations){Require ($vertexText.Contains($m[0])) 'Nonvacuous vertex-plane mutation';$rejected=$false
    try{CheckVertexPlanes $vertexText.Replace($m[0],$m[1]).Split([char]10)}catch{$rejected=$true};Require $rejected "Rejected vertex-plane $($m[0])"}
foreach($pattern in '^VertexPlanes20679VS combination=0 api=GL vertex=0 ','^VertexPlanes20679Quad combination=1 api=D3D12 corner=2 ','^VertexPlanes20679Partition combination=2 api=GL corner=3 component=6 '){
    $rejected=$false;try{CheckVertexPlanes @($vertexRows|Where-Object {$_ -notmatch $pattern})}catch{$rejected=$true};Require $rejected 'Missing vertex-plane evidence rejected'}
$rejected=$false;try{CheckVertexPlanes @($vertexRows+@($vertexRows|Where-Object {$_ -match '^VertexPlanes20679VS combination=0 api=GL vertex=0 '}))}catch{$rejected=$true};Require $rejected 'Duplicate vertex-plane evidence rejected'
Write-Output '[PASS] Independent projected decimal barycentrics and 224 predivision partitions; 24 raw VS packets, 32 covered raw basis quads; unchanged original clip/UV/plane anchors'
Write-Output '[PASS] Actual VS products identical across APIs, nearest-rounded 144/168; weighted VS error <= .31975 plane spacings versus basis difference up to 73.47852 and unassigned residual up to 14.96428; no hidden-stage attribution'
Write-Output '[PASS] 17 false vertex/basis/causality/parity mutations and four missing/duplicate negatives rejected; no per-pixel fit or basis renormalization'
