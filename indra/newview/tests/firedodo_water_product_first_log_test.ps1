# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_product_first_gpu_20261006.log'),
      [string]$Guards=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_viewport_guards_20261006.log'))
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
function Require([bool]$Ok,[string]$Message){if(-not $Ok){throw $Message}}
function Fields([string]$Line){
    $r=@{}; foreach($m in [regex]::Matches($Line,'(?:^|\s)(\w+)=(\S+)')){
        $k=$m.Groups[1].Value; Require (-not $r.ContainsKey($k)) 'Duplicate field'; $r[$k]=$m.Groups[2].Value
    }; return $r
}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function V([string]$s,[int]$n){
    $p=$s.Split(','); Require ($p.Count -eq $n) 'Complete vector'
    $a=@(); foreach($x in $p){
        $d=0.0; Require ([double]::TryParse($x,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$d)) 'Numeric component'
        Require (-not [double]::IsNaN($d) -and -not [double]::IsInfinity($d)) 'Finite component'; $a+=[float]$d
    }; return ,$a
}
function Add([float]$a,[float]$b){return [float]([double]$a+[double]$b)}
function Mul([float]$a,[float]$b){return [float]([double]$a*[double]$b)}
function Row($m,$v){
    $s=$m[3]; for($axis=2;$axis -ge 0;--$axis){
        $product=Mul $m[$axis] $v[$axis]
        $term=Add (Mul $product 2) (-$m[$axis]); $s=Add $term $s
    }; return $s
}
function Guard([float]$w,[float]$z){if($w -lt (Add $z (-[float]0.05))){return '2'}else{return '1'}}
function Check([string[]]$Lines,[string[]]$Live){
    $points=@($Lines | Where-Object {$_ -match '^point='}); Require ($points.Count -eq 16) 'All sixteen observed controls'
    $summary=@($Lines | Where-Object {$_ -match '^PASS '}); Require ($summary.Count -eq 1) 'Unique completed summary'
    $r=Fields $summary[0]
    foreach($key in @('fixedProductFirst','cpuGpuRowsExact','divideWithinOneULP')){Need $r $key '1'}
    foreach($key in @('debugErrors','observedDriverInstructions','wholeFrameMeasured','productionAccepted','parityCertified')){Need $r $key '0'}
    Need $r 'capturedGuards' '16'; Need $r 'exactGLZ' '16'; Need $r 'fixtures' '52'
    $owned=@{}; $exact=0; $guardCount=0
    foreach($line in $points){
        $p=Fields $line; $id=[int]$p.point; Require ($id -ge 0 -and $id -lt 16 -and -not $owned.ContainsKey($id)) 'Unique bounded point'
        $owned[$id]=$true; Need $p 'matrix' $(if($id -ge 4 -and $id -lt 8){'small'}else{'large'})
        $uv=V $p.uvDepth 3; $zw=V $p.roundedZW 2; $gpu=(V $p.gpuZ 1)[0]
        $gl=(V $p.observedGLZ 1)[0]; $water=(V $p.nativeWaterZ 1)[0]
        if($id -lt 8){
            $frame=if($id -lt 4){87852}else{89035}; $index=$id%4
            $controls=@($Live | Where-Object {$_ -match " : NativeWaterWarpGuardControlPoint v1 frame=$frame "})
            $calc=@($Live | Where-Object {$_ -match " : NativeWaterWarpFoldedCalculation v1 frame=$frame "})
            Require ($controls.Count -eq 4 -and $calc.Count -eq 4) 'All source controls and coordinates'
            $control=Fields $controls[$index]; $c=Fields $calc[$index]; Need $c 'pixel' $control.pixel
            foreach($k in @('measured','exactBaselinePacketAndRGB','unchangedNonTargetPreGuardInputs','accepted','literalZOnlyAtGuard')){Need $control $k '1'}
            Need $control 'sampledDepthDisagreementControl' '0'; Need $control 'parityCertified' '0'
            $cu=V $c.nativeUvDepth 3; $cd=V $control.sampledWarpDepthGlNative 2
            $cw=V $control.waterZGlNative 2; $cz=V $control.warpZGlNative 2
            for($a=0;$a -lt 3;++$a){Require ($uv[$a] -eq $cu[$a]) 'Unmodified original native coordinates/depth'}
            Require ($cd[0] -eq $cd[1] -and $cd[1] -eq $uv[2] -and $cw[1] -eq $water -and $cz[0] -eq $gl) 'Original equal-depth operands'
            $gs=$control.guardGlNativeControl.Split(','); Require ($gs.Count -eq 3) 'Complete original guards'
            Need $p 'observedGLGuard' $gs[0]
            $rows=@($Live | Where-Object {$_ -match " : NativeWaterArithmeticMatrix v1 frame=$frame row=[23] "})
            Require ($rows.Count -eq 2) 'Complete original Z/W rows'
            $mz=Fields $rows[0]; $mw=Fields $rows[1]
            foreach($m in @($mz,$mw)){Need $m 'matrixBitEqual' '1'; Need $m 'source' 'active-gl-inverse-projection'}
            $rowZ=V $mz.values 4; $rowW=V $mw.values 4
        }else{
            $historical=@(
                @('0.756375849,0.457073927,0.995758653','-23.0989399','-23.0491733551','1'),
                @('0.716982305,0.549057305,0.996592343','-28.5807552','-28.5311279297','1'),
                @('0.793611407,0.548378885,0.996587753','-28.5433388','-28.4931392670','2'),
                @('0.292462349,0.832144737,0.999158144','-106.495789','-106.443611145','2'),
                @('0.525123835,0.837168396,0.999204040','-111.966339','-111.919738770','1'),
                @('0.806245744,0.856422603,0.999378562','-139.121124','-139.068435669','2'),
                @('0.860074759,0.455211997,0.994536579','-18.0337524','-17.9837074','2'),
                @('0.0905250013,0.250704169,0.990975022','-11.0128498','-10.9628639','1'))
            $h=$historical[$id-8]; $hu=V $h[0] 3
            for($a=0;$a -lt 3;++$a){Require ($uv[$a] -eq $hu[$a]) 'Historical literal coordinates/depth retained'}
            Require ($water -eq (V $h[1] 1)[0] -and $gl -eq (V $h[2] 1)[0]) 'Historical literal depth operands retained'
            Need $p 'observedGLGuard' $h[3]
            $rowZ=@([float]0,[float]0,[float]0,[float]-1)
            $rowW=@([float]0,[float]0,[float]-4.99951124,[float]5.0004878)
        }
        Require ((Row $rowZ $uv) -eq $zw[0] -and (Row $rowW $uv) -eq $zw[1]) 'Independent fixed schedule reproduces both GPU rounded rows'
        $division=[float]([double]$zw[0]/[double]$zw[1])
        # Native float division may differ from host division by one ULP. Do
        # not use that allowance for GL agreement or guard classification.
        $bits=[BitConverter]::ToInt32([BitConverter]::GetBytes($gpu),0)
        $other=[BitConverter]::ToInt32([BitConverter]::GetBytes($division),0)
        Require ([Math]::Abs([long]$bits-[long]$other) -le 1) 'Native division bounded to one float32 ULP'
        Require ($gpu -eq $gl) 'Recounted GPU Z is exact to observed GL'
        Need $p 'exactGL' '1'; Need $p 'guard' (Guard $water $gpu)
        Need $p 'guard' $p.observedGLGuard
        ++$exact; ++$guardCount
    }
    Require ($exact -eq 16 -and $guardCount -eq 16) 'All current/historical controls recounted'
}
$lines=Get-Content -LiteralPath $Path; $live=Get-Content -LiteralPath $Guards; Check $lines $live
$text=$lines -join "`n"; $source=$live -join "`n"
foreach($bad in @(
    $text.Replace('capturedGuards=16','capturedGuards=15'),$text.Replace('exactGLZ=16','exactGLZ=15'),
    $text.Replace('fixtures=52','fixtures=16'),$text.Replace('wholeFrameMeasured=0','wholeFrameMeasured=1'),
    $text.Replace('productionAccepted=0','productionAccepted=1'),$text.Replace('observedDriverInstructions=0','observedDriverInstructions=1'),
    $text.Replace('parityCertified=0','parityCertified=1'),$text.Replace('debugErrors=0','debugErrors=1'),
    $text.Replace('exactGL=1','exactGL=0'),$text.Replace('matrix=small','matrix=large'),
    $text.Replace('roundedZW=-1,','roundedZW=NaN,'),$text.Replace('guard=1 observedGLGuard=1','guard=2 observedGLGuard=1'),
    $text.Replace('point=0 ','point=1 '))) {
    Require ($bad -cne $text) 'Mutation changes evidence'; $rejected=$false
    try{Check ($bad -split "`n") $live}catch{$rejected=$true}; Require $rejected 'False GPU evidence rejected'
}
foreach($bad in @(
    $source.Replace('matrixBitEqual=1','matrixBitEqual=0'),
    $source.Replace('0,-0,-4.99951172,5.0004878','0,-0,-4.99951124,5.0004878'),
    $source.Replace('sampledDepthDisagreementControl=0','sampledDepthDisagreementControl=1'),
    $source.Replace('nativeUvDepth=0.382000655,0.781300068,0.998920977','nativeUvDepth=0.382000655,0.781300068,0.5'))) {
    Require ($bad -cne $source) 'Source mutation changes evidence'; $rejected=$false
    try{Check $lines ($bad -split "`n")}catch{$rejected=$true}; Require $rejected 'Altered original input rejected'
}
foreach($bad in @(@{Rows=@($lines | Where-Object {$_ -notmatch '^point=15 '})},
    @{Rows=@($lines)+@($lines | Where-Object {$_ -match '^point=0 '})})) {
    $rejected=$false; try{Check $bad.Rows $live}catch{$rejected=$true}; Require $rejected 'Missing/duplicate GPU point rejected'
}
Write-Output '[PASS] Fixed product-first: 16 exact GPU GL depths/guards, eight controls tied to original equal-depth inputs and both active matrices, independent CPU rows; 19 malformed/missing/duplicate controls rejected. No full-frame or production claim.'
