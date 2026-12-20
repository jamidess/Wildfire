# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_depth_uv10073_plane_gpu_20261006.log'))
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
# Isolated coordinate hypothesis only. No original scene RGB/performance claim.
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){
    $r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
        $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value
    };return $r
}
function One($lines,[string]$pattern){
    $a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])
}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Numbers([string]$s){return @($s.Split(',')|ForEach-Object{
    $n=0.0;Require ([double]::TryParse($_,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Number'
    Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n)) 'Finite';$n
})}
function Check($lines){
    Require (@($lines|Where-Object{$_ -match 'FAIL|error C[0-9]|Warning: truncated'}).Count -eq 0) 'Complete successful isolated GPU stdout'
    $r=One $lines '^Residual10073Input '
    Need $r 'frame' '10073';Need $r 'extent' '2341,1852';Need $r 'pixel' '1913,1645';Need $r 'primitive' '5777'
    $r=One $lines '^PASS emittedClipsExact='
    Need $r 'originalUVAnchorsExact' '2';Need $r 'debugLayerErrors' '0';Need $r 'textureNotReplayed' '1'
    Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
    Require (@($lines|Where-Object{$_ -match '^UvPlane10073Invariant '}).Count -eq 28) 'Seven cases times four stages'
    for($c=0;$c -lt 7;++$c){for($s=0;$s -lt 4;++$s){
        $r=One $lines "^UvPlane10073Invariant case=$c stage=$s "
        foreach($k in @('fullRasterBitsExact','fullD32BitsExact','SOClipBitsExact','cachedVSRootRetained','actualUVBranchDepthCopied')){Need $r $k '1'}
        foreach($k in @('PSWritesDepth','positionEdited','perPixelCoefficientsBound','productionAccepted')){Need $r $k '0'}
        Need $r 'pixels' '4335532';$fallback=[string][int]($s -eq 1 -or $c -eq 4 -or $c -eq 5)
        Need $r 'negativeOrFallback' $fallback;Need $r 'fullNegativeOrFallbackUVBitsExact' $fallback
    }}
    Require (@($lines|Where-Object{$_ -match '^UvPlane10073Result '}).Count -eq 8) 'All independent clip/UV combinations and arithmetic variants'
    Require (@($lines|Where-Object{$_ -match '^UvPlane10073Model '}).Count -eq 16) 'Separate snapped-vertex and quotient diagnostics'
    Require (@($lines|Where-Object{$_ -match '^UvPlane10073Neighbor '}).Count -eq 8) 'Eight covered neighbors only'
    for($c=0;$c -lt 4;++$c){
        $gp=One $lines "^WaterLiteral v1 frame=10073 region=15 variant=$c setup=0 .*api=GL plane=0 "
        $gt=One $lines "^WaterLiteral v1 frame=10073 region=15 variant=$c setup=0 .*api=GL plane=1 "
        $np=One $lines "^WaterLiteral v1 frame=10073 region=15 variant=$c setup=0 .*api=D3D12 plane=0 "
        $nt=One $lines "^WaterLiteral v1 frame=10073 region=15 variant=$c setup=0 .*api=D3D12 plane=1 "
        $target=(Numbers $gp.value)+@((Numbers $gt.value)[0..1]);$baseline=(Numbers $np.value)+@((Numbers $nt.value)[0..1])
        foreach($arithmetic in @('float','double')){
            $r=One $lines "^UvPlane10073Result combination=$c arithmetic=$arithmetic "
            Need $r 'fullRasterAndD32Exact' '1';Need $r 'originalSceneRGBUnproven' '1';Need $r 'productionAccepted' '0'
            $fresh=Numbers $r.correctedUV;Require ($fresh.Count -eq 6) 'Six corrected wave coordinates'
            $before=0.0;$after=0.0;for($k=0;$k -lt 6;++$k){
                $before=[Math]::Max($before,[Math]::Abs($baseline[$k]-$target[$k]))
                $after=[Math]::Max($after,[Math]::Abs($fresh[$k]-$target[$k]))
            }
            Require ([Math]::Abs($before-(Numbers $r.originalSixUVError)[0]) -lt 1e-12 -and
                [Math]::Abs($after-(Numbers $r.correctedSixUVError)[0]) -lt 1e-12) 'Errors independently recomputed from retained GPU packets'
            Require ((Numbers $r.originalHardwareReciprocal)[0] -eq (Numbers $nt.value)[3] -and
                (Numbers $r.correctedHardwareReciprocal)[0] -eq (Numbers $nt.value)[3]) 'Hardware reciprocal is original, not model denominator'
            $m=One $lines "^UvPlane10073Model combination=$c arithmetic=$arithmetic plane=0 "
            Need $m 'value' '1992.01953125,1645.890625,1880.7890625,1645.328125'
            $m=One $lines "^UvPlane10073Model combination=$c arithmetic=$arithmetic plane=1 ";$model=Numbers $m.value
            Require ($model.Count -eq 4 -and $model[0] -gt 128 -and $model[1] -gt 0 -and $model[2] -gt 0) 'Nondegenerate admitted model'
            if($arithmetic -eq 'float'){
                Need $r 'numericalModelAccepted' '1';Require ($before -gt .02 -and $after -lt .0001) 'Fixed float UV bound, not a scene-RGB tolerance'
                Require ((Numbers $r.quotientDenominator)[0] -eq $model[3] -and $model[3] -gt 0) 'Positive float quotient, distinct from hardware raster reciprocal'
            }else{
                Need $r 'numericalModelAccepted' '0';Require ($model[3] -lt 0 -and $after -eq $before) 'Observed double shader quotient invalid; fallback cannot be credited'
                for($k=0;$k -lt 6;++$k){Require ($fresh[$k] -eq $baseline[$k]) 'Double selected fallback retains original coordinates'}
            }
        }
        foreach($corner in @(2,3)){
            $r=One $lines "^UvPlane10073Neighbor combination=$c corner=$corner "
            foreach($k in @('privateGLCounterpartCovered','originalRasterBitsExact','originalNeighborColorUnobserved')){Need $r $k '1'}
            Need $r 'productionAccepted' '0';$e=(Numbers $r.sixUVError)[0];Require ($e -ge 0 -and $e -lt .0001) 'Covered quad numerical bound only'
        }
    }
    $r=One $lines '^PASS UvPlane10073 '
    Need $r 'cases' '7';Need $r 'variants' '4';Need $r 'fullImageInvariantComparisons' '21';Need $r 'pixelsPerImage' '4335532'
    Need $r 'coveredNeighbors' '8';Need $r 'uncoveredNeighbors' '8'
    foreach($k in @('negativeAndFallbackExact','floatModelAdmittedOnly','doubleModelNotCredited','clippedOrEmptyNotCredited','testOnly')){Need $r $k '1'}
    Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
}
$lines=@(Get-Content -LiteralPath $Path);Check $lines;$text=$lines -join "`n";$rejected=0
$neighbor=One $lines '^UvPlane10073Neighbor combination=0 corner=2 '
foreach($p in @(@('extent=2341,1852','extent=3841,1978'),@('pixel=1913,1645','pixel=749,1656'),
    @('fullRasterBitsExact=1','fullRasterBitsExact=0'),@('fullD32BitsExact=1','fullD32BitsExact=0'),
    @('SOClipBitsExact=1','SOClipBitsExact=0'),@('cachedVSRootRetained=1','cachedVSRootRetained=0'),
    @('actualUVBranchDepthCopied=1','actualUVBranchDepthCopied=0'),@('fullNegativeOrFallbackUVBitsExact=1','fullNegativeOrFallbackUVBitsExact=0'),
    @('PSWritesDepth=0','PSWritesDepth=1'),@('positionEdited=0','positionEdited=1'),
    @('perPixelCoefficientsBound=0','perPixelCoefficientsBound=1'),@('pixels=4335532','pixels=1'),
    @('originalSixUVError=0.026092529296875','originalSixUVError=0'),@('correctedSixUVError=3.0517578125e-05','correctedSixUVError=.003'),
    @('correctedUV=4.1991081237792969','correctedUV=NaN'),@('numericalModelAccepted=1','numericalModelAccepted=0'),
    @('numericalModelAccepted=0','numericalModelAccepted=1'),@('correctedHardwareReciprocal=0.0017215715488418937','correctedHardwareReciprocal=0.0017214987892657518'),
    @('quotientDenominator=0.0017214987892657518','quotientDenominator=0'),@('fullRasterAndD32Exact=1','fullRasterAndD32Exact=0'),
    @('originalSceneRGBUnproven=1','originalSceneRGBUnproven=0'),@('originalNeighborColorUnobserved=1','originalNeighborColorUnobserved=0'),
    @('privateGLCounterpartCovered=1','privateGLCounterpartCovered=0'),@("sixUVError=$($neighbor.sixUVError)",'sixUVError=NaN'),
    @('fullImageInvariantComparisons=21','fullImageInvariantComparisons=20'),@('uncoveredNeighbors=8','uncoveredNeighbors=0'),
    @('negativeAndFallbackExact=1','negativeAndFallbackExact=0'),@('doubleModelNotCredited=1','doubleModelNotCredited=0'),
    @('clippedOrEmptyNotCredited=1','clippedOrEmptyNotCredited=0'),@('textureNotReplayed=1','textureNotReplayed=0'),
    @('debugLayerErrors=0','debugLayerErrors=1'),@('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'))){
    $bad=$text.Replace($p[0],$p[1]);Require ($bad -cne $text) 'Mutation changed evidence'
    $failed=$false;try{Check ($bad -split "`n")}catch{$failed=$true};Require $failed "Reject changed evidence $($p[0])";++$rejected
}
foreach($pattern in @('^UvPlane10073Invariant case=1 stage=2 ','^UvPlane10073Result combination=1 arithmetic=float ',
    '^UvPlane10073Model combination=0 arithmetic=double plane=1 ','^UvPlane10073Neighbor combination=2 corner=2 ','^PASS UvPlane10073 ')){
    foreach($kind in @('missing','duplicate')){
        $row=@($lines|Where-Object{$_ -match $pattern});$bad=if($kind -eq 'missing'){@($lines|Where-Object{$_ -notmatch $pattern})}else{$lines+$row}
        $failed=$false;try{Check $bad}catch{$failed=$true};Require $failed "Unique required row $pattern";++$rejected
    }
}
Write-Output "[PASS] UV-plane10073: 21 whole-image raster/D32 controls at 4335532 pixels, actual UV branch; negative/fallback controls; $rejected changed/missing/duplicate controls rejected"
Write-Output '[PASS] Float-only six-UV bound in four independent combinations and eight covered neighbors; unchanged hardware reciprocal; double shader quotient rejected; scene RGB/parity/performance unproven; viewer unchanged'
