# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[switch]$SelfTest)
$ErrorActionPreference='Stop'
function MaskFields([string]$Line) {
    $r=@{};foreach($word in ($Line -split ' ')) {if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($r.ContainsKey($Matches[1])) {throw 'Duplicate mask field'};$r[$Matches[1]]=$Matches[2]
    }};return $r
}
function MaskRequire($Row,[string[]]$Fields,[string]$Value) {
    foreach($field in $Fields) {if($Row[$field] -cne $Value) {throw "Missing/rejected $field"}}
}
function MaskNumber($Row,[string]$Field,[long]$Maximum) {
    if($Row[$Field] -notmatch '^\d+$' -or [long]$Row[$Field] -gt $Maximum) {throw "Invalid $Field"}
    return [long]$Row[$Field]
}
function MaskFloat($Row,[string]$Field) {
    $v=0.0
    if(![double]::TryParse($Row[$Field],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$v) -or
        [double]::IsNaN($v) -or [double]::IsInfinity($v) -or $v -lt 0) {throw "Invalid $Field"}
    return $v
}
function Check-ValueMasks([string[]]$Lines) {
    $final='[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'
    if(@($Lines | Where-Object {$_ -ceq $final}).Count -ne 1 -or
        @($Lines | Where-Object {$_ -match '^(FAIL|\[FAIL\])'}).Count) {throw 'GPU incomplete/failed'}
    $finalIndex=[Array]::IndexOf($Lines,$final)
    $observations=@();$restores=@();$summaries=@();$points=@()
    for($i=0;$i -lt $Lines.Count;++$i) {
        $line=$Lines[$i]
        if($line -match '^\[INFO\] Native observer value mask (fixture|restore|summary|point)') {
            if($i -ge $finalIndex) {throw 'Mask receipt after final completion'}
            $r=MaskFields $line;$r['lineIndex']=$i
            if($line -match '^\[INFO\] Native observer value mask fixture=') {$observations+=,$r}
            elseif($line -match '^\[INFO\] Native observer value mask restore ') {$restores+=,$r}
            elseif($line -match '^\[INFO\] Native observer value mask summary ') {$summaries+=,$r}
            else {$points+=,$r}
        }
    }
    if($observations.Count -ne 64 -or $restores.Count -ne 64 -or $summaries.Count -ne 4) {throw 'Missing/duplicate mask receipt'}
    $masks=@(0,1,2,4,8,16,31,31);$expectedPoints=0
    foreach($fixture in @(4,8,9,10)) {
        $extent=if($fixture -lt 9) {'16x16'} else {'16x17'};$height=if($fixture -lt 9) {16} else {17};$pixels=16*$height
        $summary=@($summaries | Where-Object {$_.fixture -ceq "$fixture"})
        if($summary.Count -ne 1) {throw 'Fixture summary missing/duplicate'};$summary=$summary[0]
        MaskRequire $summary @('extent') $extent
        MaskRequire $summary @('observations') '16';MaskRequire $summary @('families') '2';MaskRequire $summary @('singletonFields') '5'
        MaskRequire $summary @('fullRepeatExact','sourceAnchorsIndependent','restoreNineExact') '1'
        MaskRequire $summary @('stageBufferReads','refractionAccepted','productionAccepted','parityCertified') '0'
        foreach($family in @('original','row')) {
            $source=if($family -ceq 'row') {'retired-color19'} else {'retired-original'};$lastRestore=-1;$full=$null
            for($ordinal=0;$ordinal -lt 8;++$ordinal) {
                $r=@($observations | Where-Object {$_.fixture -ceq "$fixture" -and $_.family -ceq $family -and $_.ordinal -ceq "$ordinal"})
                $restore=@($restores | Where-Object {$_.fixture -ceq "$fixture" -and $_.family -ceq $family -and $_.ordinal -ceq "$ordinal"})
                if($r.Count -ne 1 -or $restore.Count -ne 1) {throw 'Mask ordinal missing/duplicate'};$r=$r[0];$restore=$restore[0]
                MaskRequire $r @('mask') "$($masks[$ordinal])";MaskRequire $restore @('mask') "$($masks[$ordinal])"
                MaskRequire $r @('extent') $extent;MaskRequire $r @('source') $source
                MaskRequire $r @('retired','retainedResources','readable','publishDeniedBefore','publishDeniedAfter','diagnosticOnly') '1'
                MaskRequire $r @('stageBufferReads','refractionAccepted','admissionTolerance','productionAccepted','parityCertified') '0'
                MaskRequire $restore @('restoreNineExact') '1';MaskRequire $restore @('stageBufferReads','productionAccepted') '0'
                MaskRequire $r @('repeatExact') $(if($ordinal -eq 7) {'1'} else {'0'})
                if($r.lineIndex -le $lastRestore -or $restore.lineIndex -le $r.lineIndex -or $summary.lineIndex -le $restore.lineIndex) {throw 'Observation/restore order changed'}
                $lastRestore=$restore.lineIndex
                $main=MaskNumber $r 'mainExactBits' 15;$nine=MaskNumber $r 'nineExactBits' 511
                if($main -ne ($nine -band 15)) {throw 'Main/nine mask disagree'}
                $rgba=MaskNumber $r 'rgbaChanged' $pixels;$rgb=MaskNumber $r 'rgbChanged' $pixels;$alpha=MaskNumber $r 'alphaChanged' $pixels
                if($rgb -gt $rgba -or $alpha -gt $rgba -or $rgba -gt $rgb+$alpha -or (($main -band 1) -eq 1) -ne ($rgba -eq 0)) {throw 'Contradictory color drift'}
                $maximum=MaskFloat $r 'maximumRGBDelta';$maximumAlpha=MaskFloat $r 'maximumAlphaDelta'
                if((!$rgb -and $maximum -ne 0) -or (!$alpha -and $maximumAlpha -ne 0)) {throw 'Unchanged channel has delta'}
                $count=MaskNumber $r 'pointCount' 8;MaskRequire $r @('pointBound') '8'
                if($count -ne [Math]::Min(8,$rgba)) {throw 'Drift points missing/extra'};$expectedPoints+=$count
                $ps=@($points | Where-Object {$_.fixture -ceq "$fixture" -and $_.family -ceq $family -and $_.ordinal -ceq "$ordinal"})
                if($ps.Count -ne $count) {throw 'Drift witnesses missing/duplicate'}
                $seenPixels=@{}
                for($point=0;$point -lt $count;++$point) {
                    $p=@($ps | Where-Object {$_.point -ceq "$point"});if($p.Count -ne 1) {throw 'Witness ordinal missing/duplicate'};$p=$p[0]
                    MaskRequire $p @('mask') "$($masks[$ordinal])";MaskRequire $p @('stageBufferReads','productionAccepted') '0'
                    if($p.lineIndex -le $r.lineIndex -or $p.lineIndex -ge $restore.lineIndex -or $p.pixel -notmatch '^(\d+),(\d+)$' -or
                        [long]$Matches[1] -ge 16 -or [long]$Matches[2] -ge $height) {throw 'Invalid witness location/order'}
                    if($seenPixels.ContainsKey($p.pixel)) {throw 'Duplicate witness pixel'};$seenPixels[$p.pixel]=$true
                    foreach($field in @('anchorBits','observerBits')) {
                        $bits=@($p[$field] -split ',');if($bits.Count -ne 4) {throw 'Incomplete RGBA bits'}
                        foreach($bit in $bits) {
                            if($bit -notmatch '^\d+$' -or [decimal]$bit -gt [uint32]::MaxValue) {throw 'Invalid float32 bits'}
                            $v=[BitConverter]::ToSingle([BitConverter]::GetBytes([uint32]$bit),0)
                            if([single]::IsNaN($v) -or [single]::IsInfinity($v)) {throw 'Nonfinite witness'}
                        }
                    }
                    if($p.anchorBits -ceq $p.observerBits) {throw 'Unchanged witness'}
                }
                if($ordinal -eq 0 -and ($nine -ne 511 -or $rgba)) {throw 'Zero export drift'}
                $pointSignature=@($ps | Sort-Object {[int]$_.point} | ForEach-Object {"$($_.pixel)|$($_.anchorBits)|$($_.observerBits)"}) -join ';'
                if($ordinal -eq 6) {$full=$r;$fullPointSignature=$pointSignature}
                if($ordinal -eq 7) {foreach($field in @('mainExactBits','nineExactBits','rgbaChanged','rgbChanged','alphaChanged','maximumRGBDelta','maximumAlphaDelta','pointCount')) {
                    if($r[$field] -cne $full[$field]) {throw 'Full repeat disagrees'}
                };if($pointSignature -cne $fullPointSignature) {throw 'Full repeat witnesses disagree'}}
            }
        }
    }
    if($points.Count -ne $expectedPoints) {throw 'Unknown extra witnesses'}
}
if($SelfTest) {
    $good=@()
    foreach($fixture in @(4,8,9,10)) {
        $extent=if($fixture -lt 9) {'16x16'} else {'16x17'}
        foreach($family in @('original','row')) {for($i=0;$i -lt 8;++$i) {
            $mask=@(0,1,2,4,8,16,31,31)[$i];$source=if($family -ceq 'row') {'retired-color19'} else {'retired-original'};$repeat=[int]($i -eq 7)
            $good+="[INFO] Native observer value mask fixture=$fixture extent=$extent family=$family ordinal=$i mask=$mask mainExactBits=15 nineExactBits=511 rgbaChanged=0 rgbChanged=0 alphaChanged=0 maximumRGBDelta=0 maximumAlphaDelta=0 pointCount=0 pointBound=8 retired=1 retainedResources=1 readable=1 source=$source repeatExact=$repeat publishDeniedBefore=1 publishDeniedAfter=1 stageBufferReads=0 refractionAccepted=0 admissionTolerance=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
            $good+="[INFO] Native observer value mask restore fixture=$fixture family=$family ordinal=$i mask=$mask restoreNineExact=1 stageBufferReads=0 productionAccepted=0"
        }}
        $good+="[INFO] Native observer value mask summary fixture=$fixture extent=$extent observations=16 families=2 singletonFields=5 fullRepeatExact=1 sourceAnchorsIndependent=1 restoreNineExact=1 stageBufferReads=0 refractionAccepted=0 productionAccepted=0 parityCertified=0"
    }
    $good+='[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'
    Check-ValueMasks $good;$rejected=0
    $mutations=@(@('mask=1','mask=3'),@('mainExactBits=15','mainExactBits=14'),@('source=retired-original','source=retired-color19'),
        @('retired=1','retired=0'),@('retainedResources=1','retainedResources=0'),@('readable=1','readable=0'),
        @('publishDeniedBefore=1','publishDeniedBefore=0'),@('publishDeniedAfter=1','publishDeniedAfter=0'),@('stageBufferReads=0','stageBufferReads=1'),
        @('refractionAccepted=0','refractionAccepted=1'),@('admissionTolerance=0','admissionTolerance=.002'),@('productionAccepted=0','productionAccepted=1'),
        @('parityCertified=0','parityCertified=1'),@('pointBound=8','pointBound=9'),@('maximumRGBDelta=0','maximumRGBDelta=NaN'),
        @('maximumAlphaDelta=0','maximumAlphaDelta=Infinity'),@('pointCount=0','pointCount=1'),@('rgbaChanged=0','rgbaChanged=99999'))
    foreach($change in $mutations) {
        $bad=@($good);$bad[2]=$bad[2].Replace($change[0],$change[1]);$failed=$false
        try {Check-ValueMasks $bad} catch {$failed=$true};if(!$failed) {throw "Malformed mask admitted: $($change[0])"};++$rejected
    }
    for($kind=0;$kind -lt 8;++$kind) {
        $bad=@($good)
        if($kind -eq 0) {$bad=$bad[0..($bad.Count-2)]}
        if($kind -eq 1) {$bad[3]=$bad[3].Replace('restoreNineExact=1','restoreNineExact=0')}
        if($kind -eq 2) {$bad+=$bad[2]}
        if($kind -eq 3) {$bad[2]+=' mask=1'}
        if($kind -eq 4) {$tmp=$bad[2];$bad[2]=$bad[3];$bad[3]=$tmp}
        if($kind -eq 5) {$bad[32]=$bad[32].Replace('observations=16','observations=15')}
        if($kind -eq 6) {$bad[14]=$bad[14].Replace('repeatExact=1','repeatExact=0')}
        if($kind -eq 7) {$bad=@($bad[-1]) + @($bad[0..($bad.Count-2)])}
        $failed=$false;try {Check-ValueMasks $bad} catch {$failed=$true};if(!$failed) {throw "Malformed mask set admitted: $kind"};++$rejected
    }
    # Nonzero observations are allowed, but never admit refraction stages.
    $drifting=@($good)
    $drifting[2]=$drifting[2].Replace('mainExactBits=15','mainExactBits=14').Replace('nineExactBits=511','nineExactBits=350').Replace('rgbaChanged=0','rgbaChanged=1').Replace('rgbChanged=0','rgbChanged=1').Replace('maximumRGBDelta=0','maximumRGBDelta=.00048828125').Replace('pointCount=0','pointCount=1')
    $witness='[INFO] Native observer value mask point fixture=4 family=original ordinal=1 mask=1 point=0 pixel=2,3 anchorBits=1056964608,0,0,1065353216 observerBits=1056972800,0,0,1065353216 stageBufferReads=0 productionAccepted=0'
    $drifting=@($drifting[0..2]) + @($witness) + @($drifting[3..($drifting.Count-1)])
    Check-ValueMasks $drifting
    $duplicatePixels=@($drifting)
    $duplicatePixels[2]=$duplicatePixels[2].Replace('rgbaChanged=1','rgbaChanged=2').Replace('rgbChanged=1','rgbChanged=2').Replace('pointCount=1','pointCount=2')
    $duplicatePixels=@($duplicatePixels[0..3]) + @($witness.Replace('point=0','point=1')) + @($duplicatePixels[4..($duplicatePixels.Count-1)])
    $failed=$false;try {Check-ValueMasks $duplicatePixels} catch {$failed=$true};if(!$failed) {throw 'Duplicate witness pixel admitted'};++$rejected
    foreach($change in @(@('pixel=2,3','pixel=16,3'),@('anchorBits=1056964608,0,0,1065353216','anchorBits=1056964608,0,0'),
        @('observerBits=1056972800','observerBits=2143289344'),@('observerBits=1056972800','observerBits=-1'),
        @('observerBits=1056972800','observerBits=4294967296'),@('observerBits=1056972800','observerBits=1056964608'),
        @('stageBufferReads=0','stageBufferReads=1'),@('mask=1','mask=2'),@('point=0','point=1'),@('fixture=4','fixture=99'))) {
        $bad=@($drifting);$bad[3]=$bad[3].Replace($change[0],$change[1]);$failed=$false
        try {Check-ValueMasks $bad} catch {$failed=$true};if(!$failed) {throw "Malformed witness admitted: $($change[0])"};++$rejected
    }
    Write-Output "PASS observerValueMaskParserSelfTest=1 rejectedMutations=$rejected nonzeroObservationAllowed=1 syntheticOnly=1 productionAccepted=0"
}
if($LogPath) {
    Check-ValueMasks @(Get-Content -LiteralPath $LogPath)
    Write-Output 'PASS observerValueMaskGpuLog=1 fixtures=4 observations=64 restores=64 singletons=40 publicationDenied=1 stageBufferReads=0 liveCauseProven=0 productionAccepted=0 parityCertified=0'
} elseif(!$SelfTest) {throw 'Provide LogPath or SelfTest'}
