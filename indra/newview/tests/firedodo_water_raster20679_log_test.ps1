# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Archive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_raster20679_gpu_20261005.log'),
    [string]$InputArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_raster20679_inputs_20261005.log'))
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
function Require([bool]$Ok,[string]$Message) { if(-not $Ok){throw $Message} }
function Fields([string]$Line) {
    $row=@{}
    foreach($field in [regex]::Matches($Line,'(?:^|\s)(\w+)=(\S+)')) {
        $key=$field.Groups[1].Value
        Require (-not $row.ContainsKey($key)) "Duplicate $key"
        $row[$key]=$field.Groups[2].Value
    }
    return $row
}
function Unique([string[]]$Lines,[string]$Pattern) {
    $rows=@($Lines | Where-Object {$_ -match $Pattern})
    Require ($rows.Count -eq 1) "Unique $Pattern"
    return Fields $rows[0]
}
function Gate($Row,[string]$Name,[string]$Value='1') {
    Require ($Row.ContainsKey($Name) -and $Row[$Name] -ceq $Value) "Gate $Name=$Value"
}
function Vector($Row,[string]$Name,[int]$Size) {
    Require ($Row.ContainsKey($Name)) "Missing $Name"
    $parts=$Row[$Name].Split(','); Require ($parts.Count -eq $Size) "Size $Name"; $result=@()
    foreach($part in $parts) {
        $v=0.0
        Require ([double]::TryParse($part,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$v)) "Number $Name"
        Require (-not [double]::IsNaN($v) -and -not [double]::IsInfinity($v)) "Finite $Name"
        $result+=$v
    }
    return ,$result
}
function Same($A,$B) {
    Require ($A.Count -eq $B.Count) 'Same vector size'
    for($c=0;$c -lt $A.Count;++$c){Require ($A[$c] -eq $B[$c]) 'Exact independently compared vector'}
}
$inputs=@(Get-Content -LiteralPath $InputArchive)
$literal=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot 'firedodo_water_raster20679_gpu_test.cpp') -Raw)
$fixture=[regex]::Match($literal[0],'(?s)fixtures\[0\]=\{2,2178,131,\{\{(?<v>.*?)\}\},4,1,true\};')
Require $fixture.Success 'Explicit original clipped fixture'
$values=@([regex]::Matches($fixture.Groups['v'].Value,'(-?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)f') |
    ForEach-Object {[single]::Parse($_.Groups[1].Value,[Globalization.CultureInfo]::InvariantCulture)})
Require ($values.Count -eq 60) 'Three complete float32 vertex packets'
$normalArchive=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_gradient_replay_gpu20679_20261005.log'))
function Check([string[]]$Lines) {
    Require (-not ($Lines -match 'FAIL:|truncated|fatal error')) 'Complete successful GPU output'
    foreach($entry in @(@('Coverage',8),@('Quad',32),@('Gradient',24),@('OriginalAnchor',6),@('SameInput',8),@('Wave1Dy',4))) {
        Require (@($Lines | Where-Object {$_ -match "^Raster20679$($entry[0]) "}).Count -eq $entry[1]) "Complete $($entry[0])"
    }
    $identity=Unique $Lines '^Raster20679Input '
    foreach($field in @(@('frame','20679'),@('pixel','2178,131'),@('extent','3841,1978'),@('primitive','23114'),
        @('draw','8'),@('local','74'),@('originalNeighborQuadAvailable','0'),@('loggedVertexPackets','3'),
        @('vertexUVExact','1'),@('hardwareXYClipping','1'),@('originalShadersUnobserved','1'))) { Gate $identity $field[0] $field[1] }
    $owner=Unique $inputs ' : NativeWaterGLFragmentOwnership v1 frame=20679 pixel=2178,131 '
    foreach($field in 'accepted','mappingValid','exactOriginalStoredRGBAGated','originalGLExecutionUnobserved'){Gate $owner $field}
    Gate $owner 'globalPrimitive' '23114'; Gate $owner 'draw' '8'; Gate $owner 'localPrimitive' '74'
    $pair=Unique $inputs ' : NativeWaterFragmentOwnershipPair v1 frame=20679 region=2 pixel=2178,131 '
    Gate $pair 'accepted'; Gate $pair 'same'; Gate $pair 'cpuCoverageNotUsed'
    for($vertex=0;$vertex -lt 3;++$vertex) {
        $clip=Unique $inputs " : NativeWaterD3D12VertexPair v1 frame=20679 region=2 pixel=2178,131 primitive=23114 vertex=$vertex "
        Gate $clip 'GLCloneColorAndReferenceGated'; Gate $clip 'originalGLVertexValuesUnobserved'
        for($a=0;$a -lt 2;++$a) {
            $p=Vector $clip $(if($a){'nativeClip'}else{'glClip'}) 4
            for($c=0;$c -lt 4;++$c){Require ([single]$p[$c] -eq $values[20*$vertex+4*$a+$c]) 'Original clip input bits'}
            for($wave=0;$wave -lt 3;++$wave) {
                $uv=Unique $inputs " : NativeWaterVertexWavePair v1 frame=20679 region=2 pixel=2178,131 primitive=23114 vertex=$vertex wave=$wave "
                Gate $uv 'vertexUVExact'; Gate $uv 'originalRawAndFreshCoordinateColorGated'
                $v=Vector $uv $(if($a){'nativeVertexUV'}else{'glVertexUV'}) 2
                for($c=0;$c -lt 2;++$c){Require ([single]$v[$c] -eq $values[20*$vertex+8+6*$a+2*$wave+$c]) 'Original UV input bits'}
            }
        }
    }
    for($combination=0;$combination -lt 4;++$combination) {
        foreach($api in 'GL','D3D12') {
            $coverage=Unique $Lines "^Raster20679Coverage combination=$combination api=$api "
            foreach($gate in 'selectedCovered','selectedScissorExact','emittedClipsExact'){Gate $coverage $gate}
            Gate $coverage 'productionAccepted' '0'
            $same=Unique $Lines "^Raster20679SameInput combination=$combination api=$api "
            foreach($gate in 'ownQuadUVExact','ownGradientsExact','depthAgreementNotImplied','originalRasterEquivalenceUnproven'){Gate $same $gate}
            for($vertex=0;$vertex -lt 3;++$vertex) {
                $a=[int]($combination -in 1,3); $offset=20*$vertex+4*$a
                $expected=[single[]]@($values[$offset..($offset+3)])
                if($api -ceq 'GL' -and $a){$expected[2]=[single](2*$expected[2]-$expected[3])}
                if($api -ceq 'D3D12' -and -not $a){$expected[2]=[single]([single]($expected[2]+$expected[3])*.5)}
                $emitted=Unique $Lines "^WaterLiteralVertex region=2 variant=$combination setup=0 api=$api vertex=$vertex "
                Same (Vector $emitted 'observedClip' 4) $expected
                Gate $emitted 'geometryStage' '0'; Gate $emitted 'hiddenRasterVertexUnobserved'
            }
            $quad=@()
            for($corner=0;$corner -lt 4;++$corner) {
                $row=Unique $Lines "^Raster20679Quad combination=$combination api=$api corner=$corner "
                Gate $row 'covered'; Gate $row 'originalNeighborObservation' '0'
                Gate $row 'pixel' ("{0},{1}" -f (2178+($corner -band 1)),(130+[int][math]::Floor($corner/2)))
                $quad+=,(Vector $row 'uv' 6)
                $baseline=Unique $Lines "^Raster20679Quad combination=$(if($api -ceq 'GL'){0}else{1}) api=$api corner=$corner "
                Same $quad[$corner] (Vector $baseline 'uv' 6)
            }
            for($wave=0;$wave -lt 3;++$wave) {
                $row=Unique $Lines "^Raster20679Gradient combination=$combination api=$api wave=$wave "
                foreach($gate in 'fineQuadExact','coarseQuadExact','defaultFineExact','bottomLeftDy','originalShaderUnobserved'){Gate $row $gate}
                Gate $row 'defaultCoarseExact' $(if($api -ceq 'GL'){'0'}else{'1'})
                $fine=@(); $coarse=@(); $coarseRow=0; if($api -ceq 'D3D12'){$coarseRow=1}
                for($c=0;$c -lt 2;++$c) {
                    $fine+=([single]($quad[3][2*$wave+$c]-$quad[2][2*$wave+$c]))
                    $coarse+=([single]($quad[2*$coarseRow+1][2*$wave+$c]-$quad[2*$coarseRow][2*$wave+$c]))
                }
                for($c=0;$c -lt 2;++$c) {
                    $dy=[single]($quad[2][2*$wave+$c]-$quad[0][2*$wave+$c]); $fine+=$dy; $coarse+=$dy
                }
                Same (Vector $row 'fine' 4) $fine; Same (Vector $row 'coarse' 4) $coarse
                Same (Vector $row 'quadFine' 4) $fine; Same (Vector $row 'quadCoarse' 4) $coarse
                Same (Vector $row 'default' 4) $fine
                $anchor=Unique $Lines "^Raster20679OriginalAnchor api=$api wave=$wave "
                foreach($gate in 'UVExact','gradientExact','originalCompilerEquivalenceUnproven'){Gate $anchor $gate}
                Gate $anchor 'changedGradientComponents' '0'
                Same (Vector $anchor 'freshDefault' 4) $fine; Same (Vector $anchor 'originalDefault' 4) $fine
                Same (Vector $anchor 'freshUV' 2) @($quad[2][2*$wave],$quad[2][2*$wave+1])
                Same (Vector $anchor 'originalUV' 2) (Vector $anchor 'freshUV' 2)
                $set=0; if($api -ceq 'D3D12'){$set=3}
                $literalRows=@($normalArchive | Where-Object {$_ -match "^gradientSet=$set "}); Require ($literalRows.Count -eq 1) 'Previous independent original packet anchor'
                $match=[regex]::Match($literalRows[0],"wave=$wave UV=(\S+) DXDY=(\S+) GL=")
                Require $match.Success 'Previous complete original input'
                Gate $anchor 'originalUV' $match.Groups[1].Value; Gate $anchor 'originalDefault' $match.Groups[2].Value
            }
        }
        $dy=Unique $Lines "^Raster20679Wave1Dy combination=$combination "
        Gate $dy 'selectedVExact'; Gate $dy 'originalLowerNeighborUnobserved'; Gate $dy 'diagnosticOnly'
        $g0=Unique $Lines "^Raster20679Quad combination=$combination api=GL corner=0 "
        $n0=Unique $Lines "^Raster20679Quad combination=$combination api=D3D12 corner=0 "
        $g2=Unique $Lines "^Raster20679Quad combination=$combination api=GL corner=2 "
        $gv=(Vector $g0 'uv' 6)[3]; $nv=(Vector $n0 'uv' 6)[3]; $tv=(Vector $g2 'uv' 6)[3]
        Require ([double]$dy.selectedV -eq $tv -and [double]$dy.glLowerV -eq $gv -and [double]$dy.nativeLowerV -eq $nv) 'Independent selected/lower V'
        Require ([double]$dy.nativeMinusGLLowerV -eq $nv-$gv -and $nv-$gv -eq -1.0/65536) 'One-ULP lower V delta'
        Require ([double]$dy.glDyV -eq $tv-$gv -and [double]$dy.nativeDyV -eq $tv-$nv) 'Independent dy reconstruction'
    }
    $summary=Unique $Lines '^PASS rasterQuads='
    foreach($field in @(@('rasterQuads','32'),@('unchangedEmittedClipPackets','24'),@('ownUVWaveAnchorsExact','6'),
        @('ownGradientWaveAnchorsExact','6'),@('quadFineWavePairsExact','24'),@('quadCoarseWavePairsExact','24'),@('sameInputControls','8'),
        @('debugLayerErrors','0'),@('textureNotReplayed','1'),@('originalHiddenInterpolationUnobserved','1'),
        @('originalNeighborQuadReplayed','0'),@('productionAccepted','0'),@('parityCertified','0'))) {Gate $summary $field[0] $field[1]}
}
$lines=@(Get-Content -LiteralPath $Archive); Check $lines
$text=$lines -join [char]10
$mutations=@(
    @('selectedCovered=1','selectedCovered=0'),@('originalNeighborObservation=0','originalNeighborObservation=1'),
    @('ownQuadUVExact=1','ownQuadUVExact=0'),@('bottomLeftDy=1','bottomLeftDy=0'),
    @('UVExact=1','UVExact=0'),@('gradientExact=1','gradientExact=0'),
    @('originalNeighborQuadReplayed=0','originalNeighborQuadReplayed=1'),@('productionAccepted=0','productionAccepted=1'),
    @('observedClip=5.4829235076904297','observedClip=5.5'),
    @('128.03797912597656','128.03799438476562'),@('default=-0.002910614013671875','default=NaN'),
    @('debugLayerErrors=0','debugLayerErrors=1'))
foreach($mutation in $mutations) {
    Require ($text.Contains($mutation[0])) 'Nonvacuous mutation'
    $rejected=$false
    try { Check ($text.Replace($mutation[0],$mutation[1]).Split([char]10)) } catch { $rejected=$true }
    Require $rejected "Mutation rejected: $($mutation[0])"
}
foreach($pattern in '^Raster20679Quad combination=0 api=GL corner=0 ','^Raster20679OriginalAnchor api=GL wave=1 ','^Raster20679Wave1Dy combination=3 ') {
    $rejected=$false
    try {Check @($lines | Where-Object {$_ -notmatch $pattern})} catch {$rejected=$true}
    Require $rejected "Missing row rejected: $pattern"
}
$rejected=$false
try {Check @($lines + @($lines | Where-Object {$_ -match '^Raster20679Quad combination=0 api=GL corner=0 '}))} catch {$rejected=$true}
Require $rejected 'Duplicate quad rejected'
Write-Output '[PASS] Frame20679: original fixture/emitted clip bits, 32 covered quad UVs, 24 independent fine/coarse reconstructions, six original anchors, four one-ULP dy controls; 12 false mutations and four missing/duplicate negatives rejected'
