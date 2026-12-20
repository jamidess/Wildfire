# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$PlanesArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_planes20679_reference_20261005.log'))
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_perspective20679_log_test.ps1')
$planeSourceRows=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_quotient20679_gpu_20261005.log'))
function PlaneSpacing($Value){$f=[single][double]$Value;return (DFloat (NextFloat $f))-(DFloat $f)}
function PlaneClose($Actual,$Expected,[double]$Tolerance=1e-9){Require ($Actual.Count -eq $Expected.Count) 'Plane vector size'
    for($c=0;$c -lt $Actual.Count;++$c){Require ([math]::Abs($Actual[$c]-[double]$Expected[$c]) -lt $Tolerance) 'Independent plane calculation'}}
function PlaneBits($Value){return [BitConverter]::ToInt32([BitConverter]::GetBytes([single]$Value),0)}
# Expected arithmetic is derived only from validated source float bits and the
# independently exported raw packets, not from the new reference output.
$planeExpected=@{};$planeMetrics=@{Nearest=@(0,0);Beyond=@(0,0);Total=@(0.0,0.0);Plane=@(0.0,0.0);Residual=@(0.0,0.0);Numerator=0.0;Denominator=0.0}
for($comb=0;$comb -lt 4;++$comb){for($corner=0;$corner -lt 4;++$corner){
    $ideal=DecimalPoint $comb (2178+($corner -band 1)) (130+[int][math]::Floor($corner/2));$planeExpected["ideal/$comb/$corner"]=$ideal
    foreach($api in 'GL','D3D12'){$base=Unique $planeSourceRows "^Quotient20679Quad path=0 combination=$comb api=$api corner=$corner "
        $num=(Vector $base 'numerator0' 4)+(Vector $base 'numerator1' 4);Require ($num[6] -eq 0 -and $num[7] -eq 0) 'Unused source numerator components'
        $num=$num[0..5];$den=(Vector $base 'denominator' 1)[0];Require ($den -gt 0) 'Positive source plane denominator'
        $ne=@();$nn=0;for($c=0;$c -lt 6;++$c){$ne+=((DFloat $num[$c])-$ideal.Numerator[$c])/(PlaneSpacing $ideal.Numerator[$c]);if($num[$c] -eq [single][double]$ideal.Numerator[$c]){++$nn}}
        $de=((DFloat $den)-$ideal.Denominator)/(PlaneSpacing $ideal.Denominator)
        $planeExpected["observed/$comb/$api/$corner"]=@{Num=$num;Den=$den;NError=$ne;DError=@($de);NNearest=$nn;DNearest=[int]($den -eq [single][double]$ideal.Denominator)}
        for($path=0;$path -lt 2;++$path){$raw=Unique $planeSourceRows "^Quotient20679Quad path=$path combination=$comb api=$api corner=$corner "
            foreach($f in @(@('numerator0',4),@('numerator1',4),@('denominator',1))){Same (Vector $raw $f[0] $f[1]) (Vector $base $f[0] $f[1])}
            Gate $raw 'covered';Gate $raw 'originalNeighborObservation' '0';$uv=Vector $raw 'uv' 6
            if(-not $path){Same $uv (Vector (Unique $lines "^Raster20679Quad combination=$comb api=$api corner=$corner ") 'uv' 6)}
            $ratio=@();$nt=@();$dt=@();$pt=@();$rt=@();$tt=@();$distance=@();$denExact=DFloat $den
            for($c=0;$c -lt 6;++$c){$numExact=DFloat $num[$c];$uvExact=DFloat $uv[$c];$gap=PlaneSpacing $ideal.UV[$c];$exactRatio=$numExact/$denExact
                $nTerm=($numExact-$ideal.Numerator[$c])/$denExact;$dTerm=$ideal.Numerator[$c]*($ideal.Denominator-$denExact)/($denExact*$ideal.Denominator)
                $residual=$uvExact-$exactRatio;$total=$uvExact-$ideal.UV[$c]
                Require ([math]::Abs([double]($nTerm+$dTerm+$residual-$total)) -lt 1e-20) 'Independent decimal three-term closure'
                $rounded=[single][double]$exactRatio;$ratio+=$rounded;$nt+=$nTerm/$gap;$dt+=$dTerm/$gap;$pt+=($nTerm+$dTerm)/$gap;$rt+=$residual/$gap;$tt+=$total/$gap
                $steps=[math]::Abs([long](PlaneBits $uv[$c])-[long](PlaneBits $rounded));$distance+=$steps
                if(-not $steps){++$planeMetrics.Nearest[$path]};if($steps -gt 1){++$planeMetrics.Beyond[$path]}
                $planeMetrics.Total[$path]=[math]::Max($planeMetrics.Total[$path],[math]::Abs([double]$tt[$c]));$planeMetrics.Plane[$path]=[math]::Max($planeMetrics.Plane[$path],[math]::Abs([double]$pt[$c]))
                $planeMetrics.Residual[$path]=[math]::Max($planeMetrics.Residual[$path],[math]::Abs([double]$rt[$c]));$planeMetrics.Numerator=[math]::Max($planeMetrics.Numerator,[math]::Abs([double]$nt[$c]));$planeMetrics.Denominator=[math]::Max($planeMetrics.Denominator,[math]::Abs([double]$dt[$c]))
            }
            $planeExpected["decompose/$comb/$api/$corner/$path"]=@{UV=$uv;Ratio=$ratio;NT=$nt;DT=$dt;PT=$pt;RT=$rt;TT=$tt;Distance=$distance}
        }
    }
}}
Same $planeMetrics.Nearest @(96,140);Same $planeMetrics.Beyond @(0,0)
Require ($planeMetrics.Numerator -gt 1 -and $planeMetrics.Plane[1] -gt 1 -and $planeMetrics.Residual[1] -lt 1) 'Nonvacuous predivision error, no sole final-division explanation'
function CheckPlanes([string[]]$Rows){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete planes output'
    foreach($f in @(@('Ideal',16),@('Observed',32),@('Decompose',64),@('Summary',2))){Require (@($Rows|Where-Object {$_ -match "^Planes20679$($f[0]) "}).Count -eq $f[1]) "Complete plane $($f[0])"}
    $identity=Unique $Rows '^Planes20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),@('draw','8'),@('local','74'),@('observedQuads','64'),
        @('independentExactModels','2'),@('exportedPlanesNotImplicitInternals','1'),@('VSPredivisionIncludedInPlaneError','1'),@('implicitResidualNotDivisionError','1'),
        @('GPUNotExecuted','1'),@('fittedCorrection','0'),@('productionAccepted','0'))){Gate $identity $f[0] $f[1]}
    for($comb=0;$comb -lt 4;++$comb){for($corner=0;$corner -lt 4;++$corner){$ideal=$planeExpected["ideal/$comb/$corner"]
        $row=Unique $Rows "^Planes20679Ideal combination=$comb corner=$corner ";Gate $row 'mathematicalReferenceOnly'
        PlaneClose (Vector $row 'numerator' 6) $ideal.Numerator 1e-12;PlaneClose (Vector $row 'denominator' 1) @($ideal.Denominator) 1e-12;PlaneClose (Vector $row 'UV' 6) $ideal.UV 1e-12
        foreach($api in 'GL','D3D12'){$o=$planeExpected["observed/$comb/$api/$corner"];$row=Unique $Rows "^Planes20679Observed combination=$comb api=$api corner=$corner "
            Same (Vector $row 'numerator' 6) $o.Num;Same (Vector $row 'denominator' 1) @($o.Den);PlaneClose (Vector $row 'numeratorErrorULP' 6) $o.NError;PlaneClose (Vector $row 'denominatorErrorULP' 1) $o.DError
            Gate $row 'numeratorNearest' ([string]$o.NNearest);Gate $row 'denominatorNearest' ([string]$o.DNearest);Gate $row 'planesPathInvariant';Gate $row 'originalNeighborUnobserved'
            for($path=0;$path -lt 2;++$path){$expected=$planeExpected["decompose/$comb/$api/$corner/$path"];$row=Unique $Rows "^Planes20679Decompose combination=$comb api=$api corner=$corner path=$path "
                Same (Vector $row 'observedUV' 6) $expected.UV;Same (Vector $row 'ratioRounded' 6) $expected.Ratio;Same (Vector $row 'roundedRatioDistance' 6) $expected.Distance
                foreach($f in @(@('numeratorTermULP','NT'),@('denominatorTermULP','DT'),@('planeTermULP','PT'),@('residualULP','RT'),@('totalULP','TT'))){PlaneClose (Vector $row $f[0] 6) $expected[$f[1]]}
                Gate $row 'closureExact';Gate $row 'hiddenInstructionAttribution' '0';$kind='implicitPathDifference';if($path){$kind='explicitQuotient'};Gate $row 'residualKind' $kind
            }
        }
    }}
    for($path=0;$path -lt 2;++$path){$row=Unique $Rows "^Planes20679Summary path=$path "
        foreach($f in @(@('of','192'),@('roundedRatioExact',[string]$planeMetrics.Nearest[$path]),@('beyondOneFloatStep',[string]$planeMetrics.Beyond[$path]),@('denominatorNotSoleCause','1'),@('productionAccepted','0'))){Gate $row $f[0] $f[1]}
        foreach($f in @(@('maxTotalULP','Total'),@('maxPlaneULP','Plane'),@('maxResidualULP','Residual'))){PlaneClose (Vector $row $f[0] 1) @($planeMetrics[$f[1]][$path])}
    }
    $summary=Unique $Rows '^PASS planesClosureComponents='
    foreach($f in @(@('planesClosureComponents','384'),@('observedNumeratorComponents','192'),@('observedDenominators','32'),@('textureNotReplayed','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
    PlaneClose (Vector $summary 'maxNumeratorTermULP' 1) @($planeMetrics.Numerator);PlaneClose (Vector $summary 'maxDenominatorTermULP' 1) @($planeMetrics.Denominator)
}
$planeRows=@(Get-Content -LiteralPath $PlanesArchive);CheckPlanes $planeRows;$planeText=$planeRows -join [char]10
$mutations=@(@('exportedPlanesNotImplicitInternals=1','exportedPlanesNotImplicitInternals=0'),@('VSPredivisionIncludedInPlaneError=1','VSPredivisionIncludedInPlaneError=0'),
    @('implicitResidualNotDivisionError=1','implicitResidualNotDivisionError=0'),@('GPUNotExecuted=1','GPUNotExecuted=0'),@('fittedCorrection=0','fittedCorrection=1'),
    @('planesPathInvariant=1','planesPathInvariant=0'),@('numeratorTermULP=70.448187953040346','numeratorTermULP=0'),@('closureExact=1','closureExact=0'),
    @('residualKind=implicitPathDifference','residualKind=explicitQuotient'),@('hiddenInstructionAttribution=0','hiddenInstructionAttribution=1'),
    @('roundedRatioExact=140','roundedRatioExact=192'),@('denominatorNotSoleCause=1','denominatorNotSoleCause=0'),@('originalObserverNotCertified=1','originalObserverNotCertified=0'),@('parityCertified=0','parityCertified=1'))
foreach($m in $mutations){Require ($planeText.Contains($m[0])) 'Nonvacuous plane mutation';$rejected=$false;try{CheckPlanes $planeText.Replace($m[0],$m[1]).Split([char]10)}catch{$rejected=$true};Require $rejected "Rejected plane $($m[0])"}
foreach($pattern in '^Planes20679Ideal combination=1 corner=2 ','^Planes20679Observed combination=0 api=GL corner=2 ','^Planes20679Decompose combination=3 api=D3D12 corner=1 path=1 '){
    $rejected=$false;try{CheckPlanes @($planeRows|Where-Object {$_ -notmatch $pattern})}catch{$rejected=$true};Require $rejected 'Missing plane evidence rejected'}
$rejected=$false;try{CheckPlanes @($planeRows+@($planeRows|Where-Object {$_ -match '^Planes20679Decompose combination=0 api=GL corner=2 path=1 '}))}catch{$rejected=$true};Require $rejected 'Duplicate plane evidence rejected'
Write-Output '[PASS] Independent decimal ideal planes and 384 three-term decompositions; 64 source UV packets and 32 invariant exported planes unchanged; original implicit internal varyings unobserved'
Write-Output '[PASS] Explicit division nearest-rounded 140/192, all within one float step; maximum explicit residual .76512 versus predivision plane error 66.37321 upward float spacings; no fitted correction or hidden-instruction attribution'
Write-Output '[PASS] 14 false plane/causality/parity mutations plus four missing/duplicate evidence negatives rejected'
