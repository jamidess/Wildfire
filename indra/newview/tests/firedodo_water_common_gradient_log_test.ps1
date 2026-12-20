# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_common_gradient_tests_20261005.log'),
    [string]$Baseline = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_lod_triangle34667_tests_20261005.log'))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
function Require([bool]$Ok,[string]$Message) { if(-not $Ok) { throw $Message } }
function Fields([string]$Line) {
    $r=@{}
    foreach($m in [regex]::Matches($Line,'(?:^|\s)(?<k>\w+)=(?<v>\S+)')) {
        $k=$m.Groups['k'].Value; Require (-not $r.ContainsKey($k)) "Duplicate $k"; $r[$k]=$m.Groups['v'].Value
    }
    return $r
}
function Gate($Row,[string]$Key,[string]$Value='1') {
    Require ($Row.ContainsKey($Key) -and $Row[$Key] -ceq $Value) "Gate $Key=$Value"
}
function Vector($Row,[string]$Key,[int]$Size) {
    Require $Row.ContainsKey($Key) "Missing $Key"
    $parts=$Row[$Key].Split(','); Require ($parts.Count -eq $Size) "Size $Key"
    $v=@()
    foreach($part in $parts) {
        $d=0.0; Require ([double]::TryParse($part,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$d)) "Number $Key"
        Require (-not [double]::IsNaN($d) -and -not [double]::IsInfinity($d)) "Finite $Key"; $v+=$d
    }
    return ,$v
}
function Same($A,$B,[string]$Name) {
    Require ($A.Count -eq $B.Count) "Size $Name"
    for($i=0;$i -lt $A.Count;++$i) { Require ($A[$i] -eq $B[$i]) "Exact $Name[$i]" }
}
function SourceVertices([string]$Text,[int]$Count) {
    $rows=@($Text.Split("`n") | Where-Object { $_ -match '^\s*\{\{\{' })
    Require ($rows.Count -eq $Count) 'Complete source fixture vertices'
    $result=@()
    foreach($row in $rows) {
        $v=@([regex]::Matches($row,'[-+]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?f\b') | ForEach-Object {
            [double][float]::Parse($_.Value.TrimEnd('f'),[Globalization.CultureInfo]::InvariantCulture)
        })
        Require ($v.Count -eq 20) 'Source vertex 4+4+6+6 float fields'; $result+=,$v
    }
    return ,$result
}
$source=Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'firedodo_water_literal_interpolation_test.h')
$start=$source.IndexOf('fixtures{{'); $end=$source.IndexOf('struct Vertex',$start)
Require ($start -ge 0 -and $end -gt $start) 'Historical source block'
$historical=SourceVertices $source.Substring($start,$end-$start) 21
$start=$source.IndexOf('fixtures[0]={-2,3526,1255'); $end=$source.IndexOf('}},4,1,true};',$start)
Require ($start -ge 0 -and $end -gt $start) 'Selected source block'
$selected=SourceVertices $source.Substring($start,$end-$start) 3
$baselineLines=@(Get-Content -LiteralPath $Baseline)
function Check([string[]]$Lines) {
    Require (-not ($Lines -match 'FAIL:|truncated|fatal error')) 'Complete successful GPU run'
    $index=@{}
    foreach($line in $Lines | Where-Object { $_ -match '^WaterCommon' }) {
        $row=Fields $line; $kind=$line.Split(' ')[0]; $key=$kind
        foreach($field in 'fixture','combination','corner','wave','vertex','api','plane') {
            if($row.ContainsKey($field)) { $key+="/$field=$($row[$field])" }
        }
        Require (-not $index.ContainsKey($key)) "Duplicate $key"; $index[$key]=$row
    }
    Require ($index.Count -eq 765) 'Complete unique common evidence rows, no unaccounted records'
    function Row([string]$Key) { Require $index.ContainsKey($Key) "Missing $Key"; return $index[$Key] }
    $summary=Row 'WaterCommonSummary'
    foreach($pair in @(@('fixtures','8'),@('unclipped','5'),@('clipped','3'),@('combinations','4'),@('points','116'),
        @('exactGradients','348'),@('exactSamples','348'),@('negativeControls','64'),@('uncoveredCorners','12'),@('coverageDifferent','0'),
        @('clearedAgreementCredited','0'),@('candidateAccuracyWithin1e4','1'),@('originalNormalTextureReplayed','0'),
        @('originalGLExecutionUnobserved','1'),@('fullObserverGateUnwaived','1'),@('productionAccepted','0'))) { Gate $summary $pair[0] $pair[1] }
    $maxRelative=(Vector $summary 'maxReferenceRelativeError' 1)[0]
    Require ($maxRelative -gt 0 -and $maxRelative -lt 1e-4) 'Independent gradient accuracy bound'
    $points=0; $gradients=0; $missing=0; $observedMax=0.0; $observedUV=0.0
    for($f=0;$f -lt 8;++$f) { for($combination=0;$combination -lt 4;++$combination) {
        $base="fixture=$f/combination=$combination"; $primitive=Row "WaterCommonPrimitive/$base"
        Gate $primitive 'frame' $(if($f -eq 0){'34667'}else{'17224'})
        Gate $primitive 'clipped' $(if($f -in 0,5,6){'1'}else{'0'})
        foreach($field in 'coefficientsSame','vertexReconstruction','centroidOrigin','emittedClipsExact','baselineSelectedUnchanged') { Gate $primitive $field }
        foreach($field in 'capturedGradientUsed','pixelSpecificFit','lodBias','productionAccepted') { Gate $primitive $field '0' }
        Gate $primitive 'sourceVertices' '3'; $coeff=Vector $primitive 'coefficients' 32
        $vertices=@(); $window=@()
        for($v=0;$v -lt 3;++$v) {
            $r=Row "WaterCommonVertex/$base/vertex=$v"; $clip=Vector $r 'clipXYW' 3; $uv=Vector $r 'uv' 6
            $expected=if($f -eq 0){$selected[$v]}else{$historical[3*$(if($f -eq 7){0}else{$f})+$v]}
            $clipOffset=if($combination -in 1,3){4}else{0}; $uvOffset=if($combination -in 1,2){14}else{8}
            Same $clip @($expected[$clipOffset],$expected[$clipOffset+1],$expected[$clipOffset+3]) 'captured clip XYW'
            Same $uv $expected[$uvOffset..($uvOffset+5)] 'captured UV'
            $vertices+=,@($clip,$uv); $window+=,@((($clip[0]/$clip[2]+1)*1920.5),(($clip[1]/$clip[2]+1)*989))
        }
        # Recompute coefficients independently in PowerShell double, rounded once to float.
        $origin=@(([double][float](($window[0][0]+$window[1][0]+$window[2][0])/3)),
            ([double][float](($window[0][1]+$window[1][1]+$window[2][1])/3)))
        # CPU summation order differs slightly, but both centroid paths round to these bits.
        Same $origin $coeff[28..29] 'primitive centroid'; Require ($coeff[30] -eq 0 -and $coeff[31] -eq 0) 'Origin padding'
        $dx1=$window[1][0]-$window[0][0]; $dy1=$window[1][1]-$window[0][1]
        $dx2=$window[2][0]-$window[0][0]; $dy2=$window[2][1]-$window[0][1]; $det=$dx1*$dy2-$dx2*$dy1
        $doublePlanes=@()
        for($c=0;$c -lt 7;++$c) {
            $a=@(); for($v=0;$v -lt 3;++$v) { $a+= $(if($c -eq 6){1.0}else{$vertices[$v][1][$c]})/$vertices[$v][0][2] }
            $px=(($a[1]-$a[0])*$dy2-($a[2]-$a[0])*$dy1)/$det
            $py=($dx1*($a[2]-$a[0])-$dx2*($a[1]-$a[0]))/$det
            $pc=$a[0]+$px*($origin[0]-$window[0][0])+$py*($origin[1]-$window[0][1])
            $doublePlanes+=,@($px,$py,$pc)
            Same @([double][float]$px,[double][float]$py,[double][float]$pc,0.0) $coeff[(4*$c)..(4*$c+3)] 'unfitted plane coefficients'
        }
        for($corner=0;$corner -lt 4;++$corner) {
            $key="$base/corner=$corner"
            if($f -eq 1 -and $corner -lt 3) {
                $r=Row "WaterCommonCoverage/$key"
                foreach($field in 'glCovered','nativeCovered','gradientAccepted','clearedAgreementCredited','productionAccepted') { Gate $r $field '0' }
                Require (-not $index.ContainsKey("WaterCommonUV/$key")) 'Uncovered UV not credited'; ++$missing; continue
            }
            $r=Row "WaterCommonUV/$key"; Gate $r 'bothCovered'; Gate $r 'exactUV'; Gate $r 'productionAccepted' '0'
            $pixel=Vector $r 'pixel' 2
            $null=Vector $r 'common0' 4; $uv1=Vector $r 'common1' 4; Require ($uv1[2] -gt 0 -and $uv1[3] -eq 1) 'Nonvacuous quotient'
            $observedUV=[Math]::Max($observedUV,(Vector $r 'maxBaselineUVChange' 1)[0]); ++$points
            for($wave=0;$wave -lt 3;++$wave) {
                $g=Row "WaterCommonGradient/$key/wave=$wave"
                Gate $g 'exactGradient'; Gate $g 'exactSample'; Gate $g 'accuracyWithin1e4'; Gate $g 'fullWaterParityCertified' '0'
                Same (Vector $g 'gl' 4) (Vector $g 'native' 4) 'GPU gradient'; $ref=Vector $g 'doubleReference' 4
                for($axis=0;$axis -lt 2;++$axis) {
                    $x=$(if($axis -eq 0){2*[Math]::Floor($pixel[0]/2)}else{$pixel[0]})+0.5
                    $y=$(if($axis -eq 1){2*[Math]::Floor($pixel[1]/2)}else{$pixel[1]})+0.5
                    $d=$doublePlanes[6][2]+$doublePlanes[6][0]*($x-$origin[0])+$doublePlanes[6][1]*($y-$origin[1])
                    $next=$d+$doublePlanes[6][$axis]; Require ($d -gt 0 -and $next -gt 0) 'Reference denominators positive'
                    for($component=0;$component -lt 2;++$component) {
                        $p=$doublePlanes[2*$wave+$component]
                        $n=$p[2]+$p[0]*($x-$origin[0])+$p[1]*($y-$origin[1])
                        $expected=($p[$axis]*$d-$n*$doublePlanes[6][$axis])/($d*$next)
                        Require ([Math]::Abs($ref[2*$axis+$component]-$expected) -lt 1e-12*(1+[Math]::Abs($expected))) 'Independent rational quad gradient'
                    }
                }
                $error=0.0; $scale=0.0; $gpu=Vector $g 'gl' 4
                for($c=0;$c -lt 4;++$c) { $error=[Math]::Max($error,[Math]::Abs($gpu[$c]-$ref[$c])); $scale=[Math]::Max($scale,[Math]::Abs($ref[$c])) }
                Require ($scale -gt 1e-8) 'Nonzero gradient'; $relative=$error/$scale
                Require ($relative -eq (Vector $g 'referenceRelativeError' 1)[0] -and $relative -lt 1e-4) 'Reported independent error'
                $observedMax=[Math]::Max($observedMax,$relative); $sample=Vector $g 'sample' 4
                Require ($sample[0] -ge 0 -and $sample[0] -le 1 -and $sample[1] -eq 0 -and $sample[2] -eq 0 -and $sample[3] -eq 1) 'Dyadic mip bounds'
                ++$gradients
            }
        }
        for($wave=0;$wave -lt 3;++$wave) {
            $r=Row "WaterCommonSelectedMip/$base/wave=$wave"; $null=Vector $r 'baselineGL' 4; $null=Vector $r 'baselineNative' 4
            $level=(Vector $r 'commonLevel' 1)[0]; Require ($level -ge 0 -and $level -le 8) 'Clamped common mip'
            if($f -eq 0 -and $wave -eq 2) {
                Gate $r 'commonLevel' '2.07421875'; Gate $r 'baselineGL' '2.078125,2.078125,2.078125,2.078125'
                Gate $r 'baselineNative' '2.07421875,2.07421875,2.07421875,2.07421875'
            }
        }
    } }
    Require ($points -eq 116 -and $gradients -eq 348 -and $missing -eq 12) 'Complete accepted/nonaccepted matrix'
    Require ($observedMax -eq $maxRelative -and $observedUV -eq (Vector $summary 'maxBaselineUVChange' 1)[0]) 'Summary arithmetic'
    for($c=0;$c -lt 4;++$c) { foreach($api in 'GL','D3D12') {
        for($p=0;$p -lt 5;++$p) {
            $r=Row "WaterCommonBaseline/combination=$c/api=$api/plane=$p"
            $old=@($baselineLines | Where-Object { $_ -match "^WaterLiteral v1 frame=34667 region=-2 variant=$c .* api=$api plane=$p " })
            Require ($old.Count -eq 1) 'Independent original packet'; Gate $r 'value' (Fields $old[0])['value']
        }
        for($wave=0;$wave -lt 3;++$wave) {
            $r=Row "WaterCommonBaselineGradient/combination=$c/wave=$wave/api=$api"
            $old=@($baselineLines | Where-Object { $_ -match "^WaterLodTriangleDerivative frame=34667 combination=$c wave=$wave " })
            Require ($old.Count -eq 1) 'Independent original gradient'; Gate $r 'value' (Fields $old[0])[$(if($api -eq 'GL'){'glDefault'}else{'nativeDefault'})]
        }
    } }
    Require (@($Lines | Where-Object { $_ -ceq '[PASS] Common vertex-derived GPU gradients: eight primitives, all quad corners accounted for, exact covered dual-API gradients and synthetic mip samples; production parity NOT certified' }).Count -eq 1) 'Completed debug-layer/retirement gate'
}
$lines=@(Get-Content -LiteralPath $Archive); Check $lines
$rejected=0
foreach($case in @(
    @('WaterCommonPrimitive','capturedGradientUsed=0','capturedGradientUsed=1'),
    @('WaterCommonPrimitive','pixelSpecificFit=0','pixelSpecificFit=1'),
    @('WaterCommonPrimitive','lodBias=0','lodBias=1'),
    @('WaterCommonPrimitive','coefficients=','coefficients=NaN,'),
    @('WaterCommonVertex','clipXYW=22.280658721923828','clipXYW=22'),
    @('WaterCommonUV','bothCovered=1','bothCovered=0'),
    @('WaterCommonGradient','exactGradient=1','exactGradient=0'),
    @('WaterCommonGradient','referenceRelativeError=','referenceRelativeError=NaN'),
    @('WaterCommonCoverage','clearedAgreementCredited=0','clearedAgreementCredited=1'),
    @('WaterCommonSummary','fullObserverGateUnwaived=1','fullObserverGateUnwaived=0'),
    @('WaterCommonSummary','productionAccepted=0','productionAccepted=1'),
    @('WaterCommonSelectedMip','commonLevel=0','commonLevel=9'))) {
    $target=@($lines | Where-Object { $_ -match "^$($case[0]) " })[0]
    $changed=$target.Replace($case[1],$case[2]); Require ($changed -cne $target) 'Effective mutation'; $failed=$false
    try { Check @($lines | ForEach-Object { if($_ -ceq $target){$changed}else{$_} }) } catch { $failed=$true }
    Require $failed "Rejected false $($case[0])"; ++$rejected
}
foreach($kind in 'WaterCommonVertex','WaterCommonGradient','WaterCommonCoverage','WaterCommonBaseline') {
    $target=@($lines | Where-Object { $_ -match "^$kind " })[0]; $failed=$false
    try { Check @($lines | Where-Object { $_ -cne $target }) } catch { $failed=$true }
    Require $failed "Missing $kind rejected"
}
foreach($field in 'coefficients','doubleReference') {
    $kind=if($field -eq 'coefficients'){'WaterCommonPrimitive'}else{'WaterCommonGradient'}
    $target=@($lines | Where-Object { $_ -match "^$kind " })[0]; $r=Fields $target
    $parts=$r[$field].Split(','); $parts[0]=(([double]$parts[0])+0.001).ToString('R',[Globalization.CultureInfo]::InvariantCulture)
    $changed=$target.Replace("$field=$($r[$field])","$field=$($parts -join ',')"); $failed=$false
    try { Check @($lines | ForEach-Object { if($_ -ceq $target){$changed}else{$_} }) } catch { $failed=$true }
    Require $failed "Finite but false $field rejects"; ++$rejected
}
Write-Output '[PASS] Common gradients: source vertex bits and independently recomputed primitive coefficients, eight clipped/unclipped fixtures, 116 covered points and 12 explicitly uncredited corners'
Write-Output '[PASS] 348 exact dual-API gradient/sample pairs; independent accuracy and summary arithmetic; selected GL/native original packets and gradients unchanged'
Write-Output "[PASS] $rejected false evidence mutations and four missing-row negatives rejected; selected common mip still differs from original GL, no production/color parity waiver"
