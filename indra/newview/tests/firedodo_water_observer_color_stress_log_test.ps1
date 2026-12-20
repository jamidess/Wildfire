# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[switch]$SelfTest)
$ErrorActionPreference='Stop'
function ColorFields([string]$Line) {
    $fields=@{}
    foreach($word in ($Line -split ' ')) {if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($fields.ContainsKey($Matches[1])) {throw 'Duplicate field'};$fields[$Matches[1]]=$Matches[2]
    }};return $fields
}
function ColorRequire($Fields,[string[]]$Names,[string]$Value) {
    foreach($name in $Names) {if($Fields[$name] -cne $Value) {throw "Missing/rejected color stress field: $name"}}
}
function Check-ColorStress([string[]]$Lines) {
    $rows=@($Lines | Where-Object {$_ -match '^INFO observerColorStress '} | ForEach-Object {ColorFields $_})
    $summaries=@($Lines | Where-Object {$_ -match '^PASS observerColorStressExecution='} | ForEach-Object {ColorFields $_})
    if($rows.Count -ne 54 -or $summaries.Count -ne 1 -or @($Lines | Where-Object {$_ -match '^(FAIL|\[FAIL\])'}).Count -or
        @($Lines | Where-Object {$_ -ceq '[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'}).Count -ne 1) {throw 'Missing complete color stress execution'}
    $seen=@{};$cases=@{};$rejected=0;$controlDrift=0
    foreach($s in $rows) {
        if($s.extent -notin @('512,512','512,513','2042,1749') -or $s.seed -notin @('0','1') -or
            $s.profile -notin @('0','1','2') -or $s.policy -notin @('0','1','2')) {throw 'Invalid case selector'}
        $key="$($s.extent)/$($s.seed)/$($s.profile)/$($s.policy)"
        if($seen.ContainsKey($key) -or $s.case -notmatch '^\d+$' -or [int]$s.case -ge 54 -or $cases.ContainsKey($s.case)) {throw 'Duplicate/unbounded case'}
        $seen[$key]=1;$cases[$s.case]=1
        ColorRequire $s @('requestCount','distinctPhysicalPixels') '4'
        ColorRequire $s @('restoreNineExact') '1';ColorRequire $s @('actualFrameReplay','productionAccepted') '0'
        $extent=$s.extent -split ',';$pixels=[long]$extent[0]*[long]$extent[1]
        foreach($name in @('coveredPixels','partialFadePixels','colorChangedPixels')) {
            if($s[$name] -notmatch '^\d+$' -or [long]$s[$name] -gt $pixels) {throw 'Invalid full-image count'}
        }
        if([long]$s.coveredPixels -lt 4 -or [long]$s.partialFadePixels -gt [long]$s.coveredPixels -or
            ($s.profile -ne '0' -and [long]$s.partialFadePixels -eq 0)) {throw 'Vacuous fractional fade/coverage'}
        $components=@($s.colorChangedComponents -split ',')
        if($components.Count -ne 4) {throw 'Four component counts required'}
        foreach($value in $components) {if($value -notmatch '^\d+$' -or [long]$value -gt [long]$s.colorChangedPixels) {throw 'Component count exceeds changed pixels'}}
        if(($components | ForEach-Object {[long]$_} | Measure-Object -Sum).Sum -lt [long]$s.colorChangedPixels) {throw 'Changed pixels without components'}
        $maximum=0.0
        if(-not [double]::TryParse($s.maximumColorDelta,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$maximum) -or
            [double]::IsNaN($maximum) -or [double]::IsInfinity($maximum) -or $maximum -lt 0 -or
            ([long]$s.colorChangedPixels -eq 0 -and $maximum -ne 0)) {throw 'Invalid color magnitude'}
        foreach($name in @('mainExactBits','ordinaryNineExactBits')) {if($s[$name] -notmatch '^\d+$') {throw 'Invalid exact mask'}}
        $main=[int]$s.mainExactBits;$nine=[int]$s.ordinaryNineExactBits
        if($main -gt 15 -or $nine -gt 511 -or ($nine -band 15) -ne $main -or
            [bool]($main -band 1) -ne ([long]$s.colorChangedPixels -eq 0)) {throw 'Raw mask/color count contradiction'}
        if($main -eq 15) {
            ColorRequire $s @('bufferRead') '1'
            if($s.independentStageOracleExact -notin @('0','1')) {throw 'Missing stage observation'}
        }else {
            ColorRequire $s @('bufferRead','independentStageOracleExact') '0';$rejected++
        }
        if($s.policy -eq '0' -and [long]$s.colorChangedPixels -gt 0) {$controlDrift++}
    }
    $summary=$summaries[0];ColorRequire $summary @('cases') '54';ColorRequire $summary @('heights','profiles','policies') '3'
    ColorRequire $summary @('seeds') '2';ColorRequire $summary @('requestCount','distinctPhysicalPixels') '4'
    ColorRequire $summary @('failedMainGateNotWaived','restoreNineExact','observerColorStressExecution') '1'
    ColorRequire $summary @('actualFrameReplay','productionAccepted') '0'
    ColorRequire $summary @('rejectedObservers') "$rejected";ColorRequire $summary @('controlColorDriftScenes') "$controlDrift"
    return @{Rejections=$rejected;ControlDrift=$controlDrift}
}
if($SelfTest) {
    # A receipt with no control drift is an observation, never a fix claim.
    $fixture=@();$index=0
    foreach($extent in @('512,512','512,513','2042,1749')) {foreach($seed in 0..1) {foreach($profile in 0..2) {foreach($policy in 0..2) {
        $fixture+="INFO observerColorStress case=$index extent=$extent seed=$seed profile=$profile policy=$policy mainExactBits=15 ordinaryNineExactBits=511 colorChangedPixels=0 coveredPixels=4 partialFadePixels=1 requestCount=4 distinctPhysicalPixels=4 colorChangedComponents=0,0,0,0 maximumColorDelta=0 bufferRead=1 independentStageOracleExact=1 restoreNineExact=1 actualFrameReplay=0 productionAccepted=0";$index++
    }}}}
    $fixture+='PASS observerColorStressExecution=1 cases=54 controlColorDriftScenes=0 rejectedObservers=0 heights=3 seeds=2 profiles=3 policies=3 requestCount=4 distinctPhysicalPixels=4 failedMainGateNotWaived=1 restoreNineExact=1 actualFrameReplay=0 productionAccepted=0'
    $fixture+='[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'
    $null=Check-ColorStress $fixture;$negatives=0
    foreach($edit in @(@(0,'restoreNineExact=1','restoreNineExact=0'),@(0,'bufferRead=1','bufferRead=0'),
        @(0,'productionAccepted=0','productionAccepted=1'),@(0,'actualFrameReplay=0','actualFrameReplay=1'),
        @(0,'coveredPixels=4','coveredPixels=0'),@(0,'partialFadePixels=1','partialFadePixels=5'),
        @(3,'partialFadePixels=1','partialFadePixels=0'),@(0,'colorChangedPixels=0','colorChangedPixels=1'),
        @(0,'colorChangedComponents=0,0,0,0','colorChangedComponents=1,0,0,0'),@(0,'maximumColorDelta=0','maximumColorDelta=NaN'),
        @(0,'ordinaryNineExactBits=511','ordinaryNineExactBits=510'),@(0,'mainExactBits=15','mainExactBits=14'),
        @(0,'requestCount=4','requestCount=7'),@(0,'case=0','case=1'),@(0,'profile=0','profile=3'),
        @(54,'controlColorDriftScenes=0','controlColorDriftScenes=1'),@(54,'rejectedObservers=0','rejectedObservers=1'))) {
        $bad=$fixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {$null=Check-ColorStress $bad}catch {$failed=$true};if(-not $failed) {throw 'Malformed color stress evidence accepted'};$negatives++
    }
    foreach($bad in @(@($fixture[1..55]),@($fixture+$fixture[0]),@($fixture[0..54]))) {
        $failed=$false;try {$null=Check-ColorStress $bad}catch {$failed=$true};if(-not $failed) {throw 'Incomplete/duplicate receipt accepted'};$negatives++
    }
    $colorRejected=$fixture.Clone()
    $colorRejected[0]=$colorRejected[0].Replace('mainExactBits=15','mainExactBits=14').Replace('ordinaryNineExactBits=511','ordinaryNineExactBits=510').Replace('colorChangedPixels=0','colorChangedPixels=1').Replace('colorChangedComponents=0,0,0,0','colorChangedComponents=1,0,0,0').Replace('maximumColorDelta=0','maximumColorDelta=.000030517578125').Replace('bufferRead=1','bufferRead=0').Replace('independentStageOracleExact=1','independentStageOracleExact=0')
    $colorRejected[54]=$colorRejected[54].Replace('controlColorDriftScenes=0','controlColorDriftScenes=1').Replace('rejectedObservers=0','rejectedObservers=1')
    $result=Check-ColorStress $colorRejected
    if($result.Rejections -ne 1 -or $result.ControlDrift -ne 1) {throw 'Actual-like color-only rejection lost'}
    foreach($field in @('bufferRead','independentStageOracleExact')) {
        $bad=$colorRejected.Clone();$bad[0]=$bad[0].Replace("$field=0","$field=1");$failed=$false
        try {$null=Check-ColorStress $bad}catch {$failed=$true};if(-not $failed) {throw 'Failed main gate allowed buffer/stage claim'};$negatives++
    }
    $duplicateField=$fixture.Clone();$duplicateField[0]+=' bufferRead=1'
    foreach($bad in @($duplicateField,@($fixture+'FAIL synthetic failure'),@($fixture+'[FAIL] synthetic failure'))) {
        $failed=$false;try {$null=Check-ColorStress $bad}catch {$failed=$true}
        if(-not $failed) {throw 'Duplicate field or explicit failure accepted'};$negatives++
    }
    Write-Output "PASS observerColorStressParserSelfTest=1 rejectedMutations=$negatives syntheticOnly=1 productionAccepted=0"
}
if($LogPath) {
    $result=Check-ColorStress @(Get-Content -LiteralPath $LogPath)
    Write-Output "PASS observerColorStressLog=1 cases=54 controlColorDriftScenes=$($result.ControlDrift) rejectedObservers=$($result.Rejections) actualFrameReplay=0 fixProven=0 productionAccepted=0"
}elseif(-not $SelfTest) {throw 'Provide LogPath or SelfTest'}
