# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$RasterArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_recenter20679_raster_20261005.log'),
    [string]$SampleArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_recenter20679_samples_20261005.log'))
$ErrorActionPreference='Stop'
# Reuse strict field/vector helpers only after the original raster's independent
# input/quad/gradient/mutation suite has passed. It leaves original fixture bits.
. (Join-Path $PSScriptRoot 'firedodo_water_raster20679_log_test.ps1')
function CheckRecenter([string[]]$Raster,[string[]]$Samples) {
    Require (-not ($Raster -match 'FAIL:|truncated|fatal error') -and -not ($Samples -match 'FAIL:|truncated|fatal error')) 'Complete successful recenter outputs'
    $identity=Unique $Raster '^Recenter20679Input '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('primitive','23114'),@('draw','8'),@('local','74'),
        @('wholePrimitiveIntegerOrigin','1'),@('sourceSelectedPixelUsed','0'),@('CPUVertexTranslationLossless','1'),@('productionAccepted','0'))) {Gate $identity $f[0] $f[1]}
    $originRow=Unique $Raster '^ origin='
    $origin=Vector $originRow 'origin' 6; $admitted=0
    for($c=0;$c -lt 6;++$c) {
        $v=@($values[8+$c],$values[28+$c],$values[48+$c])
        $low=($v|Measure-Object -Minimum).Minimum; $high=($v|Measure-Object -Maximum).Maximum
        $proposed=[single][math]::Floor(($low+$high)*.5); $lossless=$true
        foreach($source in $v) {if([single]([single]($source-$proposed)+$proposed) -ne $source){$lossless=$false}}
        $expected=0; if($lossless){$expected=$proposed}
        Require ($origin[$c] -eq $expected) 'Primitive-range-only lossless integer origin'
        if($expected -ne 0){++$admitted}
    }
    Gate $originRow 'admittedComponents' ([string]$admitted)
    Require (@($Raster | Where-Object {$_ -match '^Recenter20679Vertex '}).Count -eq 3) 'Three shifted vertices'
    for($v=0;$v -lt 3;++$v) {
        $row=Unique $Raster "^Recenter20679Vertex vertex=$v "
        foreach($g in 'bothAPIInputUVExact','CPUExactRestore','clipUnchanged'){Gate $row $g}
        $before=Vector $row 'original' 6; $local=Vector $row 'local' 6
        for($c=0;$c -lt 6;++$c) {
            Require ($before[$c] -eq $values[20*$v+8+$c] -and $local[$c] -eq [single]($before[$c]-$origin[$c]) -and
                [single]($local[$c]+$origin[$c]) -eq $before[$c]) 'Independent lossless original/local vertex bits'
        }
    }
    $packets=@($Raster|Where-Object {$_ -match '^WaterLiteral v1 frame=20679 '})
    Require ($packets.Count -eq 120) 'Three complete independent original/candidate/restore packet matrices'
    for($p=0;$p -lt 40;++$p){Require ($packets[$p] -ceq $packets[80+$p]) 'Original selected packet restore text exact'}
    Require (@($Raster|Where-Object {$_ -match '^Recenter20679Candidate '}).Count -eq 24) 'Twenty-four candidate waves'
    Require (@($Raster|Where-Object {$_ -match '^Recenter20679Delta '}).Count -eq 4) 'Four delta controls'
    $candidates=@{}; $originalGradients=@{}; $originalUVs=@{}; $normals=@{}
    foreach($api in 'GL','D3D12') {
        $normals[$api]=@()
        $set=0; if($api -ceq 'D3D12'){$set=3}
        $prior=@($normalArchive|Where-Object {$_ -match "^gradientSet=$set "}); Require ($prior.Count -eq 1) 'Independent original normal archive'
        for($w=0;$w -lt 3;++$w) {
            $anchor=Unique $lines "^Raster20679OriginalAnchor api=$api wave=$w "
            $originalGradients["$api/$w"]=Vector $anchor 'originalDefault' 4
            $originalUVs["$api/$w"]=Vector $anchor 'originalUV' 2
            $match=[regex]::Match($prior[0],"wave=$w UV=\S+ DXDY=\S+ GL=(\S+) native=")
            Require $match.Success 'Original implicit normal present'
            $normal=Fields ('normal='+$match.Groups[1].Value); $normals[$api]+=,(Vector $normal 'normal' 3)
        }
    }
    for($combination=0;$combination -lt 4;++$combination) {
        $originalMaximum=0.0; $candidateMaximum=0.0
        for($w=0;$w -lt 3;++$w) {
            foreach($api in 'GL','D3D12') {
                $row=Unique $Raster "^Recenter20679Candidate combination=$combination api=$api wave=$w "
                foreach($g in @(@('covered','1'),@('originalShaderUnobserved','1'),@('productionAccepted','0'),@('originalGradientExact','0'))){Gate $row $g[0] $g[1]}
                $uv=Vector $row 'localUV' 2; $g=Vector $row 'default' 4
                Same $g (Vector $row 'fine' 4); Same (Vector $row 'originalDefault' 4) $originalGradients["$api/$w"]
                Same (Vector $row 'origin' 2) @($origin[2*$w],$origin[2*$w+1])
                $candidates["$combination/$api/$w"]=@{UV=$uv;Gradient=$g}
                if($combination){Same $g $candidates["0/$api/$w"].Gradient; Same $uv $candidates["0/$api/$w"].UV}
            }
            for($c=0;$c -lt 4;++$c) {
                $originalMaximum=[math]::Max($originalMaximum,[math]::Abs($originalGradients["GL/$w"][$c]-$originalGradients["D3D12/$w"][$c]))
                $candidateMaximum=[math]::Max($candidateMaximum,[math]::Abs($candidates["$combination/GL/$w"].Gradient[$c]-$candidates["$combination/D3D12/$w"].Gradient[$c]))
            }
        }
        $delta=Unique $Raster "^Recenter20679Delta combination=$combination "
        Require ([double]$delta.originalMaximum -eq $originalMaximum -and [double]$delta.candidateMaximum -eq $candidateMaximum -and
            $originalMaximum/$candidateMaximum -eq 128) 'Independent 128-fold gradient delta reduction, not exact'
        Gate $delta 'candidateGradientExact' '0'; Gate $delta 'originalSampleMatchNotImplied'
    }
    $summary=Unique $Raster '^PASS recenterOriginalAnchorWaves='
    foreach($f in @(@('recenterOriginalAnchorWaves','6'),@('candidateQuadPixels','32'),@('unchangedClipPackets','24'),
        @('originalGradientPairsExact','0'),@('candidateGradientPairsExact','0'),@('candidateFinePairsExact','0'),@('originalRestoreExact','1'),
        @('debugLayerErrors','0'),@('textureNotReplayed','1'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))) {Gate $summary $f[0] $f[1]}
    $sampleIdentity=Unique $Samples '^Recenter20679Samples '
    foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('revision','9865571360290721318'),@('sets','14'),@('independentRasterInputs','24'),@('originalSixMips','1'))){Gate $sampleIdentity $f[0] $f[1]}
    Require (@($Samples|Where-Object {$_ -match '^Recenter20679Sample '}).Count -eq 42) 'Forty-two complete sample pairs'
    Require (@($Samples|Where-Object {$_ -match '^Recenter20679Match '}).Count -eq 14) 'Fourteen complete result controls'
    $all=@{}
    for($set=0;$set -lt 14;++$set) {
        $glMatch=0; $nativeMatch=0
        for($w=0;$w -lt 3;++$w) {
            $row=Unique $Samples "^Recenter20679Sample set=$set wave=$w "
            $uv=Vector $row 'UV' 2; $gradient=Vector $row 'gradient' 4; $normal=Vector $row 'GL' 3
            Same $normal (Vector $row 'native' 3); Gate $row 'APIExact'
            $expectedUV=$null; $expectedGradient=$null
            if($set -lt 2 -or $set -ge 12) {
                $api='GL'; if($set%2){$api='D3D12'}
                $expectedUV=$originalUVs["$api/$w"]; $expectedGradient=$originalGradients["$api/$w"]
                Same $normal $normals[$api][$w]
            } elseif($set -lt 10) {
                $id=$set-2; $combination=[int][math]::Floor($id/2); $api='GL'; if($id%2){$api='D3D12'}
                $expectedUV=$candidates["$combination/$api/$w"].UV; $expectedGradient=$candidates["$combination/$api/$w"].Gradient
            } else {
                $api='GL';$combination=0; if($set -eq 11){$api='D3D12';$combination=1}
                $expectedUV=$originalUVs["$api/$w"]; $expectedGradient=$candidates["$combination/$api/$w"].Gradient
            }
            Same $uv $expectedUV; Same $gradient $expectedGradient
            for($c=0;$c -lt 3;++$c){if($normal[$c] -eq $normals.GL[$w][$c]){++$glMatch};if($normal[$c] -eq $normals.D3D12[$w][$c]){++$nativeMatch}}
            if($set -ge 2 -and $set -le 11){Same $normal $normals.D3D12[$w]}
            $all["$set/$w"]=$normal
        }
        $matchRow=Unique $Samples "^Recenter20679Match set=$set "
        Gate $matchRow 'originalGLComponents' ([string]$glMatch); Gate $matchRow 'originalNativeComponents' ([string]$nativeMatch)
        Gate $matchRow 'of' '9'; Gate $matchRow 'originalRGBAUnobserved'
        if($set -ge 2 -and $set -le 11){Require ($glMatch -eq 6 -and $nativeMatch -eq 9) 'Candidate still native sample, not original GL recovery'}
    }
    for($w=0;$w -lt 3;++$w){Same $all["0/$w"] $all["12/$w"]; Same $all["1/$w"] $all["13/$w"]; Same $all["2/$w"] $all["10/$w"]; Same $all["5/$w"] $all["11/$w"]}
    $summary=Unique $Samples '^PASS recenterSamplePairs='
    foreach($f in @(@('recenterSamplePairs','42'),@('originalImplicitComponentsMatched','18'),@('originalRestoreExact','1'),@('uploadMipBytesExactBothAPIs','1'),
        @('fullWaterRGBReplayed','0'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))) {Gate $summary $f[0] $f[1]}
}
$rasterLines=@(Get-Content -LiteralPath $RasterArchive); $sampleLines=@(Get-Content -LiteralPath $SampleArchive)
CheckRecenter $rasterLines $sampleLines
$rasterText=$rasterLines -join [char]10; $sampleText=$sampleLines -join [char]10
$mutations=@(
    @('r','origin=0,4,-28,121,-2,26','origin=0,4,-28,128,-2,26'),
    @('r','sourceSelectedPixelUsed=0','sourceSelectedPixelUsed=1'),
    @('r','CPUExactRestore=1','CPUExactRestore=0'),
    @('r','candidateGradientExact=0','candidateGradientExact=1'),
    @('r','originalRestoreExact=1','originalRestoreExact=0'),
    @('r','candidateMaximum=1.1920928955078125e-07','candidateMaximum=0'),
    @('r','originalGradientExact=0','originalGradientExact=1'),
    @('s','APIExact=1','APIExact=0'),
    @('s','originalGLComponents=6','originalGLComponents=9'),
    @('s','UV=-1.6562615633010864,7.0305132865905762','UV=-1.6562615633010864,7.0'),
    @('s','GL=-0.031723499298095703','GL=NaN'),
    @('s','fullWaterRGBReplayed=0','fullWaterRGBReplayed=1'),
    @('s','productionAccepted=0','productionAccepted=1'))
foreach($m in $mutations) {
    $r=$rasterText; $s=$sampleText
    if($m[0] -ceq 'r'){Require ($r.Contains($m[1])) 'Nonvacuous raster mutation';$r=$r.Replace($m[1],$m[2])}
    else {Require ($s.Contains($m[1])) 'Nonvacuous sample mutation';$s=$s.Replace($m[1],$m[2])}
    $rejected=$false; try {CheckRecenter $r.Split([char]10) $s.Split([char]10)} catch {$rejected=$true}
    Require $rejected "Mutation rejected: $($m[1])"
}
$rejected=$false
try {CheckRecenter @($rasterLines|Where-Object {$_ -notmatch '^Recenter20679Candidate combination=3 api=GL wave=1 '}) $sampleLines} catch {$rejected=$true}
Require $rejected 'Missing raster input rejected'
$rejected=$false
try {CheckRecenter $rasterLines @($sampleLines|Where-Object {$_ -notmatch '^Recenter20679Sample set=5 wave=1 '})} catch {$rejected=$true}
Require $rejected 'Missing sample rejected'
$rejected=$false
try {CheckRecenter $rasterLines @($sampleLines + @($sampleLines|Where-Object {$_ -match '^Recenter20679Sample set=5 wave=1 '}))} catch {$rejected=$true}
Require $rejected 'Duplicate sample rejected'
Write-Output '[PASS] Recenter20679: independently derived whole-primitive integer origins and exact vertex restore; six original anchors restored; 24 candidate waves and 128-fold nonzero gradient delta reduction'
Write-Output '[PASS] 42 original-texture API pairs, 18 original implicit components and 14 result controls; candidate remains native normal rather than GL recovery; 13 false mutations plus three missing/duplicate negatives rejected'
