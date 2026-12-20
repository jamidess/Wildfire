# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$RejectedPath=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_original_wave_uv_gpu_20261006.log'),
    [string]$CompactPath=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_original_wave_uv_compact_gpu_20261006.log')
)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
# Strict synthetic original-color admission, not live GL/D3D12 color parity.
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
function Check($lines,[bool]$compact){
    Require (@($lines|Where-Object{$_ -match 'FAIL|error C[0-9]|Warning: truncated'}).Count -eq 0) 'Complete successful diagnostic stdout'
    Require (@($lines|Where-Object{$_ -match '^OriginalWaveUvColor '}).Count -eq 50) 'Ten fixtures times five phases'
    Require (@($lines|Where-Object{$_ -match '^\[PASS\] OriginalWaveUvAdmission '}).Count -eq 10) 'Ten admission decisions'
    for($f=0;$f -lt 10;++$f){
        $clipped=[string][int]($f -eq 8)
        $covered=if($f -eq 7){'69'}elseif($f -eq 8){'32'}elseif($f -eq 9){'42'}else{'64'}
        $inactive=if($compact){'511'}elseif($f -eq 8){'95'}else{'31'}
        $active=if($compact){if($f -eq 7){'27'}elseif($f -eq 9){'8'}else{'511'}}elseif($f -eq 8){'95'}elseif($f -eq 9){'8'}else{'31'}
        for($p=0;$p -lt 5;++$p){
            $r=One $lines "^OriginalWaveUvColor fixture=$f phase=$p "
            foreach($k in @('originalVSRootTargetsRetained','samePixelBytecodeForInactiveAndActive','actualOriginalRGBShader')){Need $r $k '1'}
            foreach($k in @('literalGLUVBound','productionAccepted','parityCertified')){Need $r $k '0'}
            Need $r 'covered' $covered;Need $r 'clipped' $clipped
            $mask=if($p -eq 0){'0'}elseif($p -eq 2){$inactive}elseif($p -eq 3){$active}else{'511'}
            Need $r 'exactNinePlaneMask' $mask
            if($p -eq 3){Require (([int]$mask -band 8) -eq 8) 'Whole actual D32 retained'}
        }
        $r=One $lines "^\[PASS\] OriginalWaveUvAdmission fixture=$f "
        Need $r 'retainedNegativeAndRestoreMask' '511';Need $r 'compiledInactiveMask' $inactive;Need $r 'candidateExactMask' $active
        Need $r 'originalColorBaselineAdmitted' ([string][int]$compact);Need $r 'covered' $covered;Need $r 'clipped' $clipped
        foreach($k in @('syntheticOnly','sceneRGBParityUnproven')){Need $r $k '1'};Need $r 'productionAccepted' '0'
    }
    $r=One $lines '^\[PASS\] OriginalWaveUvColor sourceNegatives='
    Need $r 'sourceNegatives' '11';Need $r 'GPUFixtures' '10';Need $r 'rejectedColorBaselines' ([string](10*[int](-not $compact)))
    Need $r 'debugLayerErrors' '0';Need $r 'testOnly' '1';Need $r 'viewerUnchanged' '1'
    Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
}
$negativeCount=0
foreach($case in @(@($RejectedPath,$false),@($CompactPath,$true))){
    $lines=@(Get-Content -LiteralPath $case[0]);$compact=[bool]$case[1];Check $lines $compact;$text=$lines -join "`n"
    $admission=[string][int]$compact;$rejected=[string](10*[int](-not $compact))
    foreach($pair in @(
        @('originalVSRootTargetsRetained=1','originalVSRootTargetsRetained=0'),
        @('samePixelBytecodeForInactiveAndActive=1','samePixelBytecodeForInactiveAndActive=0'),
        @('actualOriginalRGBShader=1','actualOriginalRGBShader=0'),@('literalGLUVBound=0','literalGLUVBound=1'),
        @('exactNinePlaneMask=511','exactNinePlaneMask=510'),@('covered=64','covered=0'),@('clipped=1','clipped=0'),
        @("originalColorBaselineAdmitted=$admission","originalColorBaselineAdmitted=$([int](-not $compact))"),
        @('retainedNegativeAndRestoreMask=511','retainedNegativeAndRestoreMask=510'),
        @('syntheticOnly=1','syntheticOnly=0'),@('sceneRGBParityUnproven=1','sceneRGBParityUnproven=0'),
        @('sourceNegatives=11','sourceNegatives=10'),@('GPUFixtures=10','GPUFixtures=9'),
        @("rejectedColorBaselines=$rejected","rejectedColorBaselines=9"),@('debugLayerErrors=0','debugLayerErrors=1'),
        @('testOnly=1','testOnly=0'),@('viewerUnchanged=1','viewerUnchanged=0'),
        @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'))){
        $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Mutation changed evidence'
        $failed=$false;try{Check ($bad -split "`n") $compact}catch{$failed=$true};Require $failed "Reject $($pair[0])";++$negativeCount
    }
    foreach($pattern in @('^OriginalWaveUvColor fixture=0 phase=1 ','^OriginalWaveUvColor fixture=7 phase=2 ',
        '^OriginalWaveUvColor fixture=8 phase=3 ','^\[PASS\] OriginalWaveUvAdmission fixture=9 ',
        '^\[PASS\] OriginalWaveUvColor sourceNegatives=')){
        foreach($kind in @('missing','duplicate')){
            $row=@($lines|Where-Object{$_ -match $pattern})
            $bad=if($kind -eq 'missing'){@($lines|Where-Object{$_ -notmatch $pattern})}else{$lines+$row}
            $failed=$false;try{Check $bad $compact}catch{$failed=$true};Require $failed "Required unique $pattern";++$negativeCount
        }
    }
}
Write-Output "[PASS] Original-color wave UV: ten rejected large candidates, ten admitted compact synthetic baselines; 100 complete nine-plane phase rows; $negativeCount mutated/missing/duplicate controls rejected"
Write-Output '[PASS] Same compiled PS inactive/active, exact retained negatives/restoration and compact clipped fallback; whole D32 preserved; live RGB/new errors/alpha/fade/performance still unproven; production not accepted'
