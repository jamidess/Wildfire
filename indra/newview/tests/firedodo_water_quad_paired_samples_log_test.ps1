# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$GpuLogPath="$PSScriptRoot/../../../doc/firedodo_water_quad_paired_samples_r32_20261008.log")
$ErrorActionPreference='Stop'
function Need([bool]$Value,[string]$Message) {if(!$Value){throw $Message}}
function Check([string[]]$Lines) {
    Need (@($Lines | Where-Object {$_ -ceq '[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'}).Count -eq 1) 'Dedicated completed GPU/debug gate'
    $rows=@($Lines | Where-Object {$_ -match '^\[INFO\] Quad paired sample/color fixture='})
    Need ($rows.Count -eq 3) 'Three actual paired sampling/color GPU fixtures required'
    $seen=@{}
    foreach($line in $rows) {
        $f=@{}
        foreach($m in [regex]::Matches($line,'\b([A-Za-z][A-Za-z0-9]*)=(\S+)')) {
            Need (!$f.ContainsKey($m.Groups[1].Value)) 'Duplicate field'
            $f[$m.Groups[1].Value]=$m.Groups[2].Value
        }
        Need (@('4','8','9') -ccontains $f.fixture) 'Fixture identity'
        Need (!$seen.ContainsKey($f.fixture)) 'Duplicate fixture'; $seen[$f.fixture]=$true
        foreach($key in @('nativeImplicitAnchorsExact','implicitFineEqualityNotAssumed','wrongWUnavailable',
            'invalidFineFallbackExact','nativeLiteralNineExact','wrongOwnerNineExact','alphaFadeD32Exact',
            'originalRestoreNineExact','nativeUVGradientOnly','combinedQuadRejectionNotWaived',
            'syntheticFixtureOnly','diagnosticOnly')) {Need ($f[$key] -ceq '1') "Missing/failed $key"}
        foreach($key in @('literalGLNormalUsed','liveColorReplayed','productionAccepted','parityCertified')) {
            Need ($f[$key] -ceq '0') "Unsupported claim $key"
        }
        foreach($key in @('width','height','sampleChangedComponents','transportChangedFromFine','changedRGBChannels')) {
            Need ($f[$key] -match '^\d+$') "Missing/invalid integer $key"
        }
        Need ([int]$f.width -eq 16 -and [int]$f.height -eq $(if($f.fixture -ceq '9'){17}else{16})) 'Actual synthetic extent'
        Need ([int]$f.sampleChangedComponents -le 9 -and [int]$f.transportChangedFromFine -le 9 -and [int]$f.changedRGBChannels -le 3) 'Component bounds'
        if($f.fixture -ceq '9') {
            Need ([int]$f.transportChangedFromFine -gt 0 -and [int]$f.changedRGBChannels -gt 0) 'Odd transport and full-color effects must be nonvacuous'
        } else {Need ($f.transportChangedFromFine -ceq '0') 'Even height is a fine-gradient no-transport control'}
        if($f.fixture -ceq '4'){Need ($f.changedRGBChannels -ceq '0') 'Constant-W even no-effect control'}
    }
    # The old combined shader's rejection is still present, not promoted.
    $combined=@($Lines | Where-Object {$_ -match '^\[INFO\] Native normal quad fixture=8 '})
    Need ($combined.Count -eq 1 -and $combined[0] -match '\bwrongOwnerNineExact=0 candidateMeasured=0 gradientValid=0 ') 'Combined shader rejection retained'
}
$lines=Get-Content -LiteralPath $GpuLogPath
Check $lines
$negatives=0
foreach($key in @('nativeImplicitAnchorsExact','wrongWUnavailable','invalidFineFallbackExact','nativeLiteralNineExact',
    'wrongOwnerNineExact','alphaFadeD32Exact','originalRestoreNineExact','combinedQuadRejectionNotWaived',
    'syntheticFixtureOnly','literalGLNormalUsed','liveColorReplayed','productionAccepted','parityCertified',
    'transportChangedFromFine','changedRGBChannels')) {
    $changed=@($lines)
    for($i=0;$i -lt $changed.Count;++$i) {
        if($changed[$i] -match '^\[INFO\] Quad paired sample/color fixture=9 ') {
            $changed[$i]=[regex]::Replace($changed[$i],"\b$key=\d+", "$key=99");break
        }
    }
    $rejected=$false;try{Check $changed}catch{$rejected=$true}
    Need $rejected "Archive mutation admitted: $key"; ++$negatives
}
foreach($kind in @('missing','duplicate','no-completion')) {
    $row=@($lines | Where-Object {$_ -match '^\[INFO\] Quad paired sample/color fixture=9 '})[0]
    $changed=switch($kind) {
        'missing' {@($lines | Where-Object {$_ -cne $row})}
        'duplicate' {@($lines)+$row}
        'no-completion' {@($lines | Where-Object {$_ -notmatch '^\[PASS\] Normal quad smoke controls:'})}
    }
    $rejected=$false;try{Check $changed}catch{$rejected=$true}
    Need $rejected "Archive mutation admitted: $kind"; ++$negatives
}
Write-Output "[PASS] Three paired native-sampling/literal-color synthetic GPU controls; odd RGB effect, strict negatives/restores, old combined rejection retained; $negatives archive mutations; live color unproven"
