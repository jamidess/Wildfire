# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$BasisArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_basismodel20679_reference_20261005.log'))
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_setup20679_log_test.ps1')
$basisSourceRows=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_vertexplanes20679_gpu_20261005.log'))
function BClose($Actual,$Expected,[double]$Tolerance=1e-9){Require ($Actual.Count -eq $Expected.Count) 'Basis vector size'
    for($c=0;$c -lt $Actual.Count;++$c){Require ([math]::Abs($Actual[$c]-[double]$Expected[$c]) -lt $Tolerance) ("Independent basis-model arithmetic component=$c actual=$($Actual[$c]) expected=$($Expected[$c]) tolerance=$Tolerance")}}
function BPrevious($Value){$bits=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$Value),0);if($Value -gt 0){--$bits}else{++$bits}
    return [BitConverter]::ToSingle([BitConverter]::GetBytes([int]$bits),0)}
function BAt($Triangle,$Pixel){$a=Area $Triangle[0].Screen $Triangle[1].Screen $Triangle[2].Screen
    Require ($a -ne 0) 'Nondegenerate affine basis model'
    $lambda=@(((Area $Pixel $Triangle[1].Screen $Triangle[2].Screen)/$a),((Area $Triangle[0].Screen $Pixel $Triangle[2].Screen)/$a),((Area $Triangle[0].Screen $Triangle[1].Screen $Pixel)/$a))
    $basis=@();for($c=0;$c -lt 3;++$c){$basis+=($lambda[0]*$Triangle[0].Basis[$c]+$lambda[1]*$Triangle[1].Basis[$c]+$lambda[2]*$Triangle[2].Basis[$c])}
    return @{Basis=$basis;Inside=($lambda[0] -ge 0 -and $lambda[1] -ge 0 -and $lambda[2] -ge 0)}
}
function BClip($Source){$polygon=$Source
    # Independently clip in projected screen space, carrying affine attributes
    # by linear screen-edge interpolation (NOT homogeneous t or UV/W).
    for($plane=0;$plane -lt 4;++$plane){$next=@()
        for($v=0;$v -lt $polygon.Count;++$v){$a=$polygon[$v];$b=$polygon[($v+1)%$polygon.Count];$da=ClipDistance $a $plane;$db=ClipDistance $b $plane
            if($da -ge 0){$next+=$a}
            if(($da -lt 0 -and $db -gt 0) -or ($da -gt 0 -and $db -lt 0)){$s=$da/($da-$db)
                $screen=@(($a.Screen[0]+$s*($b.Screen[0]-$a.Screen[0])),($a.Screen[1]+$s*($b.Screen[1]-$a.Screen[1])))
                switch($plane){0{$screen[0]=[decimal]0}1{$screen[0]=[decimal]3841}2{$screen[1]=[decimal]0}3{$screen[1]=[decimal]1978}}
                $basis=@();for($c=0;$c -lt 3;++$c){$basis+=($a.Basis[$c]+$s*($b.Basis[$c]-$a.Basis[$c]))}
                $p=ProjectedAt $Source $screen;$next+=@{Screen=$screen;W=$p.W;UV=$p.UV;Basis=$basis}
            }
        };$polygon=$next
    };Require ($polygon.Count -eq 5) 'Independent affine clipped pentagon';return ,$polygon
}
function BSnap($Source){$polygon=@();foreach($v in $Source){$polygon+=@{Screen=@(([decimal]::Round($v.Screen[0]*256,0,[MidpointRounding]::ToEven)/256),([decimal]::Round($v.Screen[1]*256,0,[MidpointRounding]::ToEven)/256));W=$v.W;Basis=$v.Basis}}
    return ,$polygon
}
function BFan($Polygon,$Root,$Corner){$p=@(([decimal](2178+($Corner -band 1))+[decimal]0.5),([decimal](130+[int][math]::Floor($Corner/2))+[decimal]0.5));$found=@()
    for($i=1;$i+1 -lt $Polygon.Count;++$i){$t=@($Polygon[$Root],$Polygon[($Root+$i)%$Polygon.Count],$Polygon[($Root+$i+1)%$Polygon.Count]);$point=BAt $t $p
        if($point.Inside){$found+=$point}}
    Require ($found.Count -eq 1) 'Fixed center strictly inside one affine fan';return ,$found[0].Basis
}
$basisNames=@('originalExact','clipExact','snapOriginal8','snapClipped8');$basisModels=@{};$basisPoints=@{};$basisMetrics=@{};$basisRaw=@{};$basisBounds=@{};$basisExcluded=@{GL=0;D3D12=0};$basisFanChanged=0
for($comb=0;$comb -lt 4;++$comb){$source=SourcePolygon $comb
    for($v=0;$v -lt 3;++$v){$basis=@([decimal]0,[decimal]0,[decimal]0);$basis[$v]=[decimal]1;$source[$v].Basis=$basis}
    $clip=BClip $source;$models=@($source,$clip,(BSnap $source),(BSnap $clip))
    foreach($api in 'GL','D3D12'){for($corner=0;$corner -lt 4;++$corner){$r=Unique $basisSourceRows "^VertexPlanes20679Quad combination=$comb api=$api corner=$corner "
        Gate $r 'baselineExact';Gate $r 'originalNeighborObservation' '0';$raw=Vector $r 'rawBasis' 4;Require ($raw[3] -eq 1) 'Covered original raw basis';$basisRaw["$comb/$api/$corner"]=$raw
        $sum=[decimal]0;$lower=[decimal]0;$upper=[decimal]0
        for($c=0;$c -lt 3;++$c){Require ($raw[$c] -gt 0 -and $raw[$c] -lt 1) 'Positive bounded original raw basis';$f=DFloat $raw[$c];$sum+=$f
            $lower+=((DFloat (BPrevious $raw[$c]))+$f)/2;$upper+=((DFloat (NextFloat $raw[$c]))+$f)/2}
        $possible=[int]($lower -le 1 -and $upper -ge 1);$basisExcluded[$api]+=[int](-not $possible);$basisBounds["$comb/$api/$corner"]=@{Sum=$sum;Lower=$lower;Upper=$upper;Possible=$possible}
    }}
    for($m=0;$m -lt 4;++$m){$polygon=$models[$m];$name=$basisNames[$m];$basisModels["$comb/$name"]=$polygon
        for($root=0;$root -lt $polygon.Count;++$root){foreach($api in 'GL','D3D12'){if(-not $basisMetrics.ContainsKey("$name/$root/$api")){$basisMetrics["$name/$root/$api"]=@{Nearest=0;Whole=0;Max=0.0}}}
            for($corner=0;$corner -lt 4;++$corner){$b=BFan $polygon $root $corner;$base=BFan $polygon 0 $corner;$rounded=@();$changed=0
                for($c=0;$c -lt 3;++$c){$rounded+=[single][double]$b[$c];if([math]::Abs([double]($b[$c]-$base[$c])) -gt 1e-20){++$changed}}
                if($root){$basisFanChanged+=$changed};Require ([math]::Abs([double]($b[0]+$b[1]+$b[2]-1)) -lt 1e-20) 'Independent affine unity'
                if($m -lt 2){BClose $b (BFan $source 0 $corner) 1e-14}
                $expected=@{Basis=$b;Rounded=$rounded;Changed=$changed}
                foreach($api in 'GL','D3D12'){$raw=$basisRaw["$comb/$api/$corner"];$errors=@();$nearest=0
                    for($c=0;$c -lt 3;++$c){$gap=(DFloat (NextFloat $rounded[$c]))-(DFloat $rounded[$c]);$errors+=((DFloat $raw[$c])-$b[$c])/$gap
                        if($raw[$c] -eq $rounded[$c]){++$nearest}}
                    $expected[$api]=@{Error=$errors;Nearest=$nearest};$metric=$basisMetrics["$name/$root/$api"];$metric.Nearest+=$nearest;$metric.Whole+=[int]($nearest -eq 3)
                    foreach($e in $errors){$metric.Max=[math]::Max($metric.Max,[math]::Abs([double]$e))}
                };$basisPoints["$comb/$name/$root/$corner"]=$expected
            }
        }
    }
}
Same @($basisExcluded.GL,$basisExcluded.D3D12) @(16,12);Require ($basisFanChanged -eq 192) 'All snapped fan alternatives retained'
function CheckBasisModels([string[]]$Rows){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete basis-model output'
    foreach($f in @(@('Observed',32),@('Vertex',64),@('Point',256),@('Summary',32))){Require (@($Rows|Where-Object {$_ -match "^BasisModel20679$($f[0]) "}).Count -eq $f[1]) "Complete basis $($f[0])"}
    $identity=Unique $Rows '^BasisModel20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),@('models','4'),
        @('subpixelBits','8'),@('rounding','nearestEven'),@('clipping','exactXY'),@('affineNoperspective','1'),@('sourceVSOneHot','24'),@('observedQuads','32'),
        @('allFanRoots','1'),@('rawBasisNotRenormalized','1'),@('chosenBeforeComparison','1'),@('fittedPixelOffset','0'),@('closedRoundingIntervals','1'),
        @('GPUNotExecuted','1'),@('hiddenWeightsObserved','0'),@('productionAccepted','0'))){Gate $identity $f[0] $f[1]}
    for($comb=0;$comb -lt 4;++$comb){foreach($api in 'GL','D3D12'){for($corner=0;$corner -lt 4;++$corner){$row=Unique $Rows "^BasisModel20679Observed combination=$comb api=$api corner=$corner "
        Same (Vector $row 'rawBasis' 4) $basisRaw["$comb/$api/$corner"];$bounds=$basisBounds["$comb/$api/$corner"]
        foreach($f in @(@('sum','Sum'),@('roundSumMin','Lower'),@('roundSumMax','Upper'))){
            $actualDecimal=[decimal]::Parse($row[$f[0]],[Globalization.CultureInfo]::InvariantCulture)
            Require ($actualDecimal -eq $bounds[$f[1]]) ("Exact closed rounding sum $($f[0]): actual=$actualDecimal expected=$($bounds[$f[1]])")}
        Gate $row 'normalizedNearestNotExcluded' ([string]$bounds.Possible);Gate $row 'closedBoundsOnly';Gate $row 'originalNeighborObservation' '0';Gate $row 'sourceBitsUnchanged'
    }}
        foreach($name in $basisNames){$polygon=$basisModels["$comb/$name"]
            for($v=0;$v -lt $polygon.Count;++$v){$row=Unique $Rows "^BasisModel20679Vertex combination=$comb model=$name vertex=$v ";$pv=$polygon[$v]
                Gate $row 'of' ([string]$polygon.Count);Gate $row 'modeledNotObserved';BClose (Vector $row 'screen' 3) @($pv.Screen[0],$pv.Screen[1],1) 1e-10
                BClose (Vector $row 'xyw' 3) @(((2*$pv.Screen[0]/3841-1)*$pv.W),((2*$pv.Screen[1]/1978-1)*$pv.W),$pv.W) 1e-12
                BClose (Vector $row 'basis' 3) $pv.Basis 1e-12
            }
            for($root=0;$root -lt $polygon.Count;++$root){for($corner=0;$corner -lt 4;++$corner){$row=Unique $Rows "^BasisModel20679Point combination=$comb model=$name root=$root corner=$corner "
                $expected=$basisPoints["$comb/$name/$root/$corner"];BClose (Vector $row 'referenceBasis' 3) $expected.Basis 1e-12;Same (Vector $row 'roundedBasis' 3) $expected.Rounded
                foreach($api in 'GL','D3D12'){$prefix='GL';if($api -ceq 'D3D12'){$prefix='native'};BClose (Vector $row ($prefix+'ErrorULP') 3) $expected[$api].Error;Gate $row ($prefix+'Nearest') ([string]$expected[$api].Nearest)}
                Gate $row 'changedFromRoot0' ([string]$expected.Changed);Gate $row 'rootNotFitted';Gate $row 'covered';Gate $row 'modelNotParity'
            }}
        }
    }
    foreach($key in $basisMetrics.Keys){$part=$key.Split('/');$row=Unique $Rows "^BasisModel20679Summary model=$($part[0]) root=$($part[1]) api=$($part[2]) ";$metric=$basisMetrics[$key]
        foreach($f in @(@('of','48'),@('nearest',[string]$metric.Nearest),@('wholeBasisExact',[string]$metric.Whole),@('points','16'),@('noModelSelected','1'),@('parityCertified','0'))){Gate $row $f[0] $f[1]}
        BClose (Vector $row 'maxErrorULP' 1) @($metric.Max);Require ($metric.Nearest -eq 0 -and $metric.Whole -eq 0) 'No fixed model/root reproduces observed nearest-rounded basis'
    }
    $summary=Unique $Rows '^PASS basisModelVertices='
    foreach($f in @(@('basisModelVertices','64'),@('basisModelPoints','256'),@('basisComparisonComponents','1536'),@('exactUnsnappedComponents','384'),@('clipOrderBasisComponents','5760'),
        @('changedFanComponents',[string]$basisFanChanged),@('GLNormalizedNearestExcluded',[string]$basisExcluded.GL),@('nativeNormalizedNearestExcluded',[string]$basisExcluded.D3D12),
        @('textureNotReplayed','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
}
$basisRows=@(Get-Content -LiteralPath $BasisArchive);CheckBasisModels $basisRows;$basisText=$basisRows -join [char]10
$mutations=@(@('affineNoperspective=1','affineNoperspective=0'),@('subpixelBits=8','subpixelBits=7'),@('rounding=nearestEven','rounding=truncate'),
    @('clipping=exactXY','clipping=none'),@('allFanRoots=1','allFanRoots=0'),@('rawBasisNotRenormalized=1','rawBasisNotRenormalized=0'),@('chosenBeforeComparison=1','chosenBeforeComparison=0'),
    @('fittedPixelOffset=0','fittedPixelOffset=1'),@('closedRoundingIntervals=1','closedRoundingIntervals=0'),@('GPUNotExecuted=1','GPUNotExecuted=0'),
    @('hiddenWeightsObserved=0','hiddenWeightsObserved=1'),@('sourceBitsUnchanged=1','sourceBitsUnchanged=0'),@('normalizedNearestNotExcluded=0','normalizedNearestNotExcluded=1'),
    @('modeledNotObserved=1','modeledNotObserved=0'),@('rootNotFitted=1','rootNotFitted=0'),@('noModelSelected=1','noModelSelected=0'),@('nearest=0','nearest=48'),
    @('GLNormalizedNearestExcluded=16','GLNormalizedNearestExcluded=0'),@('parityCertified=0','parityCertified=1'),@('rawBasis=0.074676446616649628','rawBasis=NaN'),
    @('GLErrorULP=-10.221482619457339','GLErrorULP=0'),@('roundSumMin=0.9999998845160007476806640625','roundSumMin=1'))
foreach($m in $mutations){Require ($basisText.Contains($m[0])) 'Nonvacuous basis-model mutation';$rejected=$false
    try{CheckBasisModels $basisText.Replace($m[0],$m[1]).Split([char]10)}catch{$rejected=$true};Require $rejected "Rejected basis-model $($m[0])"}
foreach($pattern in '^BasisModel20679Observed combination=0 api=GL corner=0 ','^BasisModel20679Vertex combination=1 model=clipExact vertex=0 ',
    '^BasisModel20679Point combination=2 model=snapClipped8 root=4 corner=3 ','^BasisModel20679Summary model=originalExact root=1 api=D3D12 '){$rejected=$false
    try{CheckBasisModels @($basisRows|Where-Object {$_ -notmatch $pattern})}catch{$rejected=$true};Require $rejected 'Missing basis-model evidence rejected'}
$rejected=$false;try{CheckBasisModels @($basisRows+@($basisRows|Where-Object {$_ -match '^BasisModel20679Point combination=0 model=originalExact root=0 corner=0 '}))}catch{$rejected=$true};Require $rejected 'Duplicate basis-model evidence rejected'
Write-Output '[PASS] Independent screen-linear noperspective clipping and all 16 fixed model/fan combinations: 64 vertices, 256 points, 1536 component comparisons; 32 raw GPU basis packets unchanged'
Write-Output '[PASS] No model/root reproduces nearest-rounded raw basis; exact clipping preserves ideal basis; all 192 snapped fan changes retained, no best-fit selection'
Write-Output '[PASS] Closed exact float-rounding sum intervals exclude any normalized nearest-rounded basis at 16/16 GL and 12/16 native points; not a hidden driver-weight or operation certificate'
Write-Output '[PASS] 22 false model/rounding/observation/parity mutations plus five missing/duplicate negatives rejected'
