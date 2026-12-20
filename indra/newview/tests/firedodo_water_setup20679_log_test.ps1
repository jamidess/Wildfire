# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$SetupArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_setup20679_reference_20261005.log'))
$ErrorActionPreference='Stop'
# Existing source-bit, observed-quad and ideal-reference controls remain mandatory.
. (Join-Path $PSScriptRoot 'firedodo_water_perspective20679_log_test.ps1')
$perspectiveRows=$rows
function SourcePolygon([int]$Combination){
    $co=0;if($Combination -band 1){$co=4};$uo=8;if($Combination -in 1,2){$uo=14};$p=@()
    for($v=0;$v -lt 3;++$v){$x=DFloat $values[20*$v+$co];$y=DFloat $values[20*$v+$co+1];$w=DFloat $values[20*$v+$co+3]
        $u=@();for($c=0;$c -lt 6;++$c){$u+=DFloat $values[20*$v+$uo+$c]}
        $p+=@{Screen=@((($x/$w+1)*3841/2),(($y/$w+1)*1978/2));W=$w;UV=$u}}
    return ,$p
}
function ProjectedAt($Triangle,$Pixel){
    $a=Area $Triangle[0].Screen $Triangle[1].Screen $Triangle[2].Screen;Require ($a -ne 0) 'Independent nondegenerate triangle'
    $lambda=@(((Area $Pixel $Triangle[1].Screen $Triangle[2].Screen)/$a),((Area $Triangle[0].Screen $Pixel $Triangle[2].Screen)/$a),((Area $Triangle[0].Screen $Triangle[1].Screen $Pixel)/$a))
    $t=@(($lambda[0]/$Triangle[0].W),($lambda[1]/$Triangle[1].W),($lambda[2]/$Triangle[2].W));$den=$t[0]+$t[1]+$t[2];Require ($den -gt 0) 'Independent positive reciprocal W'
    $uv=@();for($c=0;$c -lt 6;++$c){$uv+=($t[0]*$Triangle[0].UV[$c]+$t[1]*$Triangle[1].UV[$c]+$t[2]*$Triangle[2].UV[$c])/$den}
    return @{UV=$uv;W=([decimal]1/$den);Inside=($lambda[0] -ge 0 -and $lambda[1] -ge 0 -and $lambda[2] -ge 0);Screen=$Pixel}
}
function ClipDistance($Vertex,[int]$Plane){
    switch($Plane){0{return $Vertex.Screen[0]} 1{return [decimal]3841-$Vertex.Screen[0]} 2{return $Vertex.Screen[1]} 3{return [decimal]1978-$Vertex.Screen[1]}}
}
function ScreenClip($Source){
    # Independent projected-screen clipping, reconstruct attributes from original
    # perspective plane, rather than repeating C++ homogeneous edge interpolation.
    $p=$Source
    for($plane=0;$plane -lt 4;++$plane){$next=@()
        for($v=0;$v -lt $p.Count;++$v){$a=$p[$v];$b=$p[($v+1)%$p.Count];$da=ClipDistance $a $plane;$db=ClipDistance $b $plane
            if($da -ge 0){$next+=$a}
            if(($da -lt 0 -and $db -gt 0) -or ($da -gt 0 -and $db -lt 0)){$s=$da/($da-$db)
                $xy=@(($a.Screen[0]+$s*($b.Screen[0]-$a.Screen[0])),($a.Screen[1]+$s*($b.Screen[1]-$a.Screen[1])))
                if($plane -eq 0){$xy[0]=[decimal]0};if($plane -eq 1){$xy[0]=[decimal]3841};if($plane -eq 2){$xy[1]=[decimal]0};if($plane -eq 3){$xy[1]=[decimal]1978}
                $next+=ProjectedAt $Source $xy}
        };$p=$next
    };Require ($p.Count -eq 5) 'Independent clipped pentagon';return ,$p
}
function SnapPolygon($Source){$p=@();foreach($v in $Source){$p+=@{Screen=@(([decimal]::Round($v.Screen[0]*256,0,[MidpointRounding]::ToEven)/256),([decimal]::Round($v.Screen[1]*256,0,[MidpointRounding]::ToEven)/256));W=$v.W;UV=$v.UV}};return ,$p}
function FanAt($Polygon,[int]$Root,[int]$Corner){$pixel=@(([decimal](2178+($Corner -band 1))+[decimal]0.5),([decimal](130+[int][math]::Floor($Corner/2))+[decimal]0.5));$found=@()
    for($i=1;$i+1 -lt $Polygon.Count;++$i){$triangle=@($Polygon[$Root],$Polygon[($Root+$i)%$Polygon.Count],$Polygon[($Root+$i+1)%$Polygon.Count]);$point=ProjectedAt $triangle $pixel
        if($point.Inside){$found+=$point}}
    Require ($found.Count -eq 1) 'Independent fixed centers strictly inside exactly one fan triangle';return $found[0]
}
function CloseVector($Actual,$Expected,[double]$Tolerance=1e-12){Require ($Actual.Count -eq $Expected.Count) 'Independent vector size'
    for($c=0;$c -lt $Actual.Count;++$c){Require ([math]::Abs($Actual[$c]-[double]$Expected[$c]) -lt $Tolerance) 'Independent model vector'}}
function CheckSetup([string[]]$Rows){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete setup output'
    foreach($f in @(@('Vertex',64),@('Point',64),@('Compare',128),@('Wave',48),@('Fan',64),@('Summary',4))){Require (@($Rows|Where-Object {$_ -match "^Setup20679$($f[0]) "}).Count -eq $f[1]) "Complete setup $($f[0])"}
    $identity=Unique $Rows '^Setup20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),@('models','4'),
        @('subpixelBits','8'),@('rounding','nearestEven'),@('clipping','exactXY'),@('observedQuads','32'),@('snapSelfChecks','18'),@('chosenBeforeComparison','1'),
        @('fittedPixelOffset','0'),@('GPUNotExecuted','1'),@('hiddenDriverVerticesObserved','0'),@('productionAccepted','0'))){Gate $identity $f[0] $f[1]}
    $names=@('originalExact','clipExact','snapOriginal8','snapClipped8');$gm=@(0,0,0,0);$nm=@(0,0,0,0);$changed=@(0,0,0,0);$gmax=@(0.0,0.0,0.0,0.0);$nmax=@(0.0,0.0,0.0,0.0);$fanChanged=0
    for($comb=0;$comb -lt 4;++$comb){$source=SourcePolygon $comb;$clip=ScreenClip $source;$models=@($source,$clip,(SnapPolygon $source),(SnapPolygon $clip))
        for($m=0;$m -lt 4;++$m){$name=$names[$m];$polygon=$models[$m];$points=@();$rounded=@()
            for($v=0;$v -lt $polygon.Count;++$v){$row=Unique $Rows "^Setup20679Vertex combination=$comb model=$name vertex=$v "
                Gate $row 'of' ([string]$polygon.Count);Gate $row 'modeledNotObserved';$pv=$polygon[$v]
                CloseVector (Vector $row 'screen' 2) $pv.Screen 1e-10;CloseVector (Vector $row 'uv' 6) $pv.UV
                $xyw=@(((2*$pv.Screen[0]/3841-1)*$pv.W),((2*$pv.Screen[1]/1978-1)*$pv.W),$pv.W);CloseVector (Vector $row 'xyw' 3) $xyw
            }
            for($corner=0;$corner -lt 4;++$corner){$point=FanAt $polygon 0 $corner;$points+=,$point;$quantized=@();foreach($u in $point.UV){$quantized+=[single][double]$u};$rounded+=,$quantized
                $row=Unique $Rows "^Setup20679Point combination=$comb model=$name corner=$corner "
                foreach($f in @(@('root','0'),@('covered','1'),@('independentModelsExact','1'),@('modelNotParity','1'))){Gate $row $f[0] $f[1]}
                CloseVector (Vector $row 'referenceUV' 6) $point.UV;Same (Vector $row 'roundedUV' 6) $quantized
                $ideal=DecimalPoint $comb (2178+($corner -band 1)) (130+[int][math]::Floor($corner/2))
                if($m -lt 2){$baseline=Unique $perspectiveRows "^Perspective20679Point combination=$comb corner=$corner ";Same $quantized (Vector $baseline 'roundedUV' 6)}
                for($c=0;$c -lt 6;++$c){if([math]::Abs([double]($point.UV[$c]-$ideal.UV[$c])) -gt 1e-18){++$changed[$m]}}
                foreach($api in 'GL','D3D12'){$compare=Unique $Rows "^Setup20679Compare combination=$comb model=$name api=$api corner=$corner "
                    Gate $compare 'of' '6';Gate $compare 'originalObservationUnchanged';$u=Vector $compare 'observedUV' 6;$original=Unique $lines "^Raster20679Quad combination=$comb api=$api corner=$corner "
                    Same $u (Vector $original 'uv' 6);$error=Vector $compare 'errorULP' 6;$matched=0
                    for($c=0;$c -lt 6;++$c){$gap=(DFloat (NextFloat $quantized[$c]))-(DFloat $quantized[$c]);$ulp=((DFloat $u[$c])-$point.UV[$c])/$gap
                        Require ([math]::Abs($error[$c]-[double]$ulp) -lt 1e-9) 'Independent model ULP distance';if($u[$c] -eq $quantized[$c]){++$matched}
                        if($api -ceq 'GL'){$gmax[$m]=[math]::Max($gmax[$m],[math]::Abs([double]$ulp))}else{$nmax[$m]=[math]::Max($nmax[$m],[math]::Abs([double]$ulp))}}
                    Gate $compare 'nearestRoundedComponents' ([string]$matched);if($api -ceq 'GL'){$gm[$m]+=$matched}else{$nm[$m]+=$matched}
                }
                if($m -eq 3){for($root=1;$root -lt $polygon.Count;++$root){$alternative=FanAt $polygon $root $corner;$q=@();$difference=0
                    for($c=0;$c -lt 6;++$c){$q+=[single][double]$alternative.UV[$c];if([math]::Abs([double]($alternative.UV[$c]-$point.UV[$c])) -gt 1e-18){++$difference}}
                    $row=Unique $Rows "^Setup20679Fan combination=$comb corner=$corner root=$root "
                    Same (Vector $row 'roundedUV' 6) $q;CloseVector (Vector $row 'referenceUV' 6) $alternative.UV;Gate $row 'changedFromRoot0' ([string]$difference);Gate $row 'rootNotFitted';$fanChanged+=$difference
                }}
            }
            for($wave=0;$wave -lt 3;++$wave){$row=Unique $Rows "^Setup20679Wave combination=$comb model=$name wave=$wave ";Gate $row 'bottomLeftDy';Gate $row 'implicitFootprintNotCertified';$fine=@()
                foreach($pair in @(@(3,2),@(2,0))){for($c=0;$c -lt 2;++$c){$fine+=[single]([double]$rounded[$pair[0]][2*$wave+$c]-[double]$rounded[$pair[1]][2*$wave+$c])}};Same (Vector $row 'quantizedFine' 4) $fine}
        }
    }
    for($m=0;$m -lt 4;++$m){$row=Unique $Rows "^Setup20679Summary model=$($names[$m]) "
        foreach($f in @(@('of','96'),@('GLNearest',[string]$gm[$m]),@('nativeNearest',[string]$nm[$m]),@('changedFromIdeal',[string]$changed[$m]),@('noModelSelected','1'),@('parityCertified','0'))){Gate $row $f[0] $f[1]}
        CloseVector (Vector $row 'maxGLErrorULP' 1) @($gmax[$m]) 1e-9;CloseVector (Vector $row 'maxNativeErrorULP' 1) @($nmax[$m]) 1e-9
    }
    Same $gm @(24,24,24,24);Same $nm @(4,4,28,4);Same $changed @(0,0,96,96);Require ($fanChanged -eq 384) 'Snapped triangulation ambiguity retained'
    $summary=Unique $Rows '^PASS setupModelComponents='
    foreach($f in @(@('setupModelComponents','384'),@('clipOrderComponents','2304'),@('fanRootClosureComponents','11520'),@('snappedFanChangedComponents',[string]$fanChanged),
        @('textureNotReplayed','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
}
$setupRows=@(Get-Content -LiteralPath $SetupArchive);CheckSetup $setupRows;$setupText=$setupRows -join [char]10
$mutations=@(@('subpixelBits=8','subpixelBits=7'),@('rounding=nearestEven','rounding=truncate'),@('clipping=exactXY','clipping=none'),@('snapSelfChecks=18','snapSelfChecks=0'),
    @('chosenBeforeComparison=1','chosenBeforeComparison=0'),@('fittedPixelOffset=0','fittedPixelOffset=1'),@('hiddenDriverVerticesObserved=0','hiddenDriverVerticesObserved=1'),
    @('GPUNotExecuted=1','GPUNotExecuted=0'),@('modeledNotObserved=1','modeledNotObserved=0'),@('screen=6567.765912679973','screen=6568.765912679973'),
    @('independentModelsExact=1','independentModelsExact=0'),@('GLNearest=24','GLNearest=96'),@('rootNotFitted=1','rootNotFitted=0'),
    @('noModelSelected=1','noModelSelected=0'),@('parityCertified=0','parityCertified=1'))
foreach($m in $mutations){Require ($setupText.Contains($m[0])) 'Nonvacuous setup mutation';$rejected=$false
    try{CheckSetup $setupText.Replace($m[0],$m[1]).Split([char]10)}catch{$rejected=$true};Require $rejected "Rejected setup $($m[0])"}
foreach($pattern in '^Setup20679Vertex combination=0 model=clipExact vertex=0 ','^Setup20679Point combination=0 model=snapClipped8 corner=2 ',
    '^Setup20679Compare combination=1 model=originalExact api=GL corner=2 ','^Setup20679Fan combination=3 corner=3 root=4 '){$rejected=$false
    try{CheckSetup @($setupRows|Where-Object {$_ -notmatch $pattern})}catch{$rejected=$true};Require $rejected 'Missing setup evidence rejected'}
$rejected=$false;try{CheckSetup @($setupRows+@($setupRows|Where-Object {$_ -match '^Setup20679Summary model=snapOriginal8 '}))}catch{$rejected=$true};Require $rejected 'Duplicate setup evidence rejected'
Write-Output '[PASS] Independent projected-screen decimal clipping and perspective reconstruction verify exact homogeneous polygon, 384 model components, all 32 original measured packets unchanged'
Write-Output '[PASS] Exact clipping preserves ideal plane; fixed nearest-even 8-bit snap (unclipped/clipped) does not reproduce original API quads; all 64 alternate snapped fan points retained, no model fitted or selected'
Write-Output '[PASS] 15 false setup/observation/parity mutations plus five missing/duplicate evidence negatives rejected'
