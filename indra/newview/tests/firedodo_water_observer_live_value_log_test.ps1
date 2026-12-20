# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[string]$Frame,[switch]$Gpu,[switch]$SelfTest)
$ErrorActionPreference='Stop'
function ValueFields([string]$Line) {
    $r=@{};foreach($word in ($Line -split ' ')) {if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($r.ContainsKey($Matches[1])) {throw 'Duplicate value field'};$r[$Matches[1]]=$Matches[2]
    }};return $r
}
function ValueRequire($Row,[string[]]$Fields,[string]$Value) {
    foreach($field in $Fields) {if($Row[$field] -cne $Value) {throw "Rejected value field $field"}}
}
function ValueNumber($Row,[string]$Field,[long]$Maximum) {
    if($Row[$Field] -notmatch '^\d+$' -or [decimal]$Row[$Field] -gt $Maximum) {throw "Invalid value count $Field"}
    return [long]$Row[$Field]
}
function ValueFloat($Row,[string]$Field) {
    $v=0.0
    if(![double]::TryParse($Row[$Field],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$v) -or
        [double]::IsNaN($v) -or [double]::IsInfinity($v) -or $v -lt 0) {throw "Invalid value delta $Field"};return $v
}
function Check-LiveValues([string[]]$Lines,[string]$Capture) {
    $rows=@();$position=0
    foreach($line in $Lines) {
        if($line -match 'NativeWaterObserverValueMask(Summary|Observation|Restore|Point) v1 ') {
            $kind=$Matches[1];$r=ValueFields $line
            if($r.frame -ceq $Capture) {$r['kind']=$kind;$r['position']=$position;$rows+=,$r}
        };++$position
    }
    $s=@($rows | Where-Object {$_.kind -ceq 'Summary'});if($s.Count -ne 1) {throw 'Missing/duplicate value summary'};$s=$s[0]
    ValueRequire $s @('requested','complete','restoreNineExact','admissionUnchanged') '1'
    ValueRequire $s @('observations','completed','restores') '16';ValueRequire $s @('families','repeatPairs') '2'
    ValueRequire $s @('singletons') '10';ValueRequire $s @('submitted','uncertain','stageBufferReads','admissionTolerance','productionAccepted','parityCertified') '0'
    if($s.extent -notmatch '^(\d+)x(\d+)$') {throw 'Invalid value extent'};$width=[long]$Matches[1];$height=[long]$Matches[2];$pixels=$width*$height
    if(!$width -or !$height -or $width -gt 4096 -or $height -gt 4096 -or $pixels -gt 4194304) {throw 'Unbounded value extent'}
    $obs=@($rows | Where-Object {$_.kind -ceq 'Observation'});$restores=@($rows | Where-Object {$_.kind -ceq 'Restore'});$points=@($rows | Where-Object {$_.kind -ceq 'Point'})
    if($obs.Count -ne 16 -or $restores.Count -ne 16) {throw 'Missing/duplicate observations/restores'}
    $last=$s.position;$pointTotal=0
    foreach($family in @('original','row')) {
        $source=if($family -ceq 'original') {'retired-baseline'} else {'retired-color19'};$full=$null
        for($ordinal=0;$ordinal -lt 8;++$ordinal) {
            $mask=@(0,1,2,4,8,16,31,31)[$ordinal]
            $o=@($obs | Where-Object {$_.family -ceq $family -and $_.ordinal -ceq "$ordinal"})
            $restore=@($restores | Where-Object {$_.family -ceq $family -and $_.ordinal -ceq "$ordinal"})
            if($o.Count -ne 1 -or $restore.Count -ne 1) {throw 'Wrong value family/ordinal'};$o=$o[0];$restore=$restore[0]
            ValueRequire $o @('mask') "$mask";ValueRequire $restore @('mask') "$mask"
            ValueRequire $o @('extent') $s.extent;ValueRequire $o @('source','mainComparison') $source
            ValueRequire $o @('nineComparison') 'retired-baseline'
            ValueRequire $o @('attempted','retired','retainedResources','readable','publishDeniedBefore','publishDeniedAfter','driftComplete','sameCapture','diagnosticOnly') '1'
            ValueRequire $o @('hr') '0x0';ValueRequire $o @('operation') 'retire';ValueRequire $o @('mainReadBits') '15'
            ValueRequire $o @('stageBufferReads','admissionTolerance','productionAccepted','parityCertified') '0'
            ValueRequire $restore @('attempted','retired','retainedResources','readable','restoreNineExact','sameCapture') '1'
            ValueRequire $restore @('originalNineBits') '511';ValueRequire $restore @('source') 'retired-baseline'
            ValueRequire $restore @('operation') 'retire';ValueRequire $restore @('hr') '0x0';ValueRequire $restore @('stageBufferReads','productionAccepted') '0'
            if($o.position -le $last -or $restore.position -le $o.position) {throw 'Value observation/restore order invalid'};$last=$restore.position
            $main=ValueNumber $o 'mainExactBits' 15;$nine=ValueNumber $o 'originalNineBits' 511
            if($family -ceq 'original' -and $main -ne ($nine -band 15)) {throw 'Original masks disagree'}
            # ROW originalNineBits is intentionally NOT compared with COLOR19 main bits.
            ValueRequire $o @('pixels') "$pixels"
            $rgba=ValueNumber $o 'rgbaChanged' $pixels;$rgb=ValueNumber $o 'rgbChanged' $pixels;$alpha=ValueNumber $o 'alphaChanged' $pixels
            $inside=ValueNumber $o 'maskChanged' $pixels;$outside=ValueNumber $o 'outsideMaskChanged' $pixels
            if($rgba -ne $inside+$outside -or $rgb -gt $rgba -or $alpha -gt $rgba -or $rgba -gt $rgb+$alpha -or
                ((($main -band 1) -eq 1) -ne ($rgba -eq 0))) {throw 'Contradictory value color counters'}
            $maxRgb=ValueFloat $o 'maximumRGBDelta';$maxAlpha=ValueFloat $o 'maximumAlphaDelta'
            if((!$rgb -and $maxRgb -ne 0) -or (!$alpha -and $maxAlpha -ne 0)) {throw 'Contradictory value delta'}
            ValueRequire $o @('pointBound') '8';$count=ValueNumber $o 'pointCount' 8
            if($count -ne [Math]::Min(8,$rgba)) {throw 'Missing value witnesses'};$pointTotal+=$count
            $ps=@($points | Where-Object {$_.family -ceq $family -and $_.ordinal -ceq "$ordinal"})
            if($ps.Count -ne $count) {throw 'Wrong value point count'};$seen=@{}
            for($index=0;$index -lt $count;++$index) {
                $p=@($ps | Where-Object {$_.point -ceq "$index"});if($p.Count -ne 1) {throw 'Wrong point ordinal'};$p=$p[0]
                ValueRequire $p @('mask') "$mask";ValueRequire $p @('source') $source;ValueRequire $p @('sameCapture') '1'
                ValueRequire $p @('stageBufferReads','productionAccepted') '0';[void](ValueNumber $p 'inGLMask' 1)
                if($p.position -le $o.position -or $p.position -ge $restore.position -or $p.pixel -notmatch '^(\d+),(\d+)$' -or
                    [decimal]$Matches[1] -ge $width -or [decimal]$Matches[2] -ge $height -or $seen.ContainsKey($p.pixel)) {throw 'Invalid value pixel/order'};$seen[$p.pixel]=$true
                $decoded=@{};$integerBits=@{}
                foreach($field in @('anchorBits','observerBits')) {
                    $bits=@($p[$field] -split ',');if($bits.Count -ne 4) {throw 'Incomplete bit witness'}
                    $decoded[$field]=@();$integerBits[$field]=@()
                    foreach($bit in $bits) {
                        if($bit -notmatch '^\d+$' -or [decimal]$bit -gt [uint32]::MaxValue) {throw 'Invalid float bits'}
                        $v=[BitConverter]::ToSingle([BitConverter]::GetBytes([uint32]$bit),0)
                        if([single]::IsNaN($v) -or [single]::IsInfinity($v)) {throw 'Nonfinite bit witness'}
                        $decoded[$field]+=[double]$v;$integerBits[$field]+=[uint32]$bit
                    }
                }
                $pointRgb=$false;$pointAlpha=$false
                for($channel=0;$channel -lt 4;++$channel) {
                    $changed=$integerBits.anchorBits[$channel] -ne $integerBits.observerBits[$channel]
                    $delta=[Math]::Abs($decoded.anchorBits[$channel]-$decoded.observerBits[$channel])
                    if($channel -lt 3) {$pointRgb=$pointRgb -or $changed;if($delta -gt $maxRgb) {throw 'Point exceeds RGB maximum'}}
                    else {$pointAlpha=$changed;if($delta -gt $maxAlpha) {throw 'Point exceeds alpha maximum'}}
                }
                if((!$pointRgb -and !$pointAlpha) -or ($pointRgb -and !$rgb) -or ($pointAlpha -and !$alpha) -or
                    ($p.inGLMask -ceq '1' -and !$inside) -or ($p.inGLMask -ceq '0' -and !$outside)) {throw 'Witness contradicts counters'}
            }
            $signature=@($ps | Sort-Object {[int]$_.point} | ForEach-Object {"$($_.pixel)|$($_.anchorBits)|$($_.observerBits)|$($_.inGLMask)"}) -join ';'
            if($ordinal -ne 7) {ValueRequire $o @('repeatNineBits') '0';ValueRequire $o @('repeatComparison') 'not-applicable'}
            else {
                ValueRequire $o @('repeatNineBits') '511';ValueRequire $o @('repeatComparison') 'retired-first-full'
                foreach($field in @('mainExactBits','originalNineBits','rgbaChanged','rgbChanged','alphaChanged','maskChanged','outsideMaskChanged','maximumRGBDelta','maximumAlphaDelta','pointCount')) {
                    if($o[$field] -cne $full[$field]) {throw 'Full value repeat mismatch'}
                };if($signature -cne $fullSignature) {throw 'Full point repeat mismatch'}
            }
            if($ordinal -eq 6) {$full=$o;$fullSignature=$signature}
        }
    }
    if($points.Count -ne $pointTotal) {throw 'Unknown extra value point'}
}
if($SelfTest) {
    $good=@('NativeWaterObserverValueMaskSummary v1 frame=1 extent=16x17 requested=1 complete=1 observations=16 completed=16 families=2 singletons=10 restores=16 repeatPairs=2 restoreNineExact=1 submitted=0 uncertain=0 stageBufferReads=0 admissionTolerance=0 admissionUnchanged=1 productionAccepted=0 parityCertified=0')
    foreach($family in @('original','row')) {for($i=0;$i -lt 8;++$i) {
        $mask=@(0,1,2,4,8,16,31,31)[$i];$source=if($family -ceq 'original') {'retired-baseline'}else{'retired-color19'}
        $nine=if($family -ceq 'original') {511}else{8};$repeat=if($i -eq 7){511}else{0};$repeatSource=if($i -eq 7){'retired-first-full'}else{'not-applicable'}
        $good+="NativeWaterObserverValueMaskObservation v1 frame=1 extent=16x17 family=$family ordinal=$i mask=$mask attempted=1 operation=retire hr=0x0 retired=1 retainedResources=1 readable=1 originalNineBits=$nine nineComparison=retired-baseline mainComparison=$source mainReadBits=15 mainExactBits=15 repeatNineBits=$repeat repeatComparison=$repeatSource publishDeniedBefore=1 publishDeniedAfter=1 driftComplete=1 pixels=272 rgbaChanged=0 rgbChanged=0 alphaChanged=0 maskChanged=0 outsideMaskChanged=0 maximumRGBDelta=0 maximumAlphaDelta=0 pointCount=0 pointBound=8 source=$source sameCapture=1 stageBufferReads=0 admissionTolerance=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
        $good+="NativeWaterObserverValueMaskRestore v1 frame=1 family=$family ordinal=$i mask=$mask attempted=1 operation=retire hr=0x0 retired=1 retainedResources=1 readable=1 originalNineBits=511 restoreNineExact=1 source=retired-baseline sameCapture=1 stageBufferReads=0 productionAccepted=0"
    }}
    Check-LiveValues $good '1';$rejected=0
    foreach($pair in @(@('mask=1','mask=3'),@('retired=1','retired=0'),@('readable=1','readable=0'),@('retainedResources=1','retainedResources=0'),
        @('mainComparison=retired-baseline','mainComparison=retired-color19'),@('mainReadBits=15','mainReadBits=14'),
        @('publishDeniedBefore=1','publishDeniedBefore=0'),@('publishDeniedAfter=1','publishDeniedAfter=0'),@('stageBufferReads=0','stageBufferReads=1'),
        @('admissionTolerance=0','admissionTolerance=.002'),@('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),
        @('maximumRGBDelta=0','maximumRGBDelta=NaN'),@('maximumAlphaDelta=0','maximumAlphaDelta=Infinity'),@('pointCount=0','pointCount=1'),@('frame=1','frame=2'))) {
        $bad=@($good);$bad[3]=$bad[3].Replace($pair[0],$pair[1]);$failed=$false
        try {Check-LiveValues $bad '1'} catch {$failed=$true};if(!$failed) {throw "Bad receipt admitted: $($pair[0])"};++$rejected
    }
    for($kind=0;$kind -lt 8;++$kind) {
        $bad=@($good)
        if($kind -eq 0) {$bad=$bad[1..($bad.Count-1)]}
        if($kind -eq 1) {$bad+=$bad[3]}
        if($kind -eq 2) {$bad[3]+=' mask=1'}
        if($kind -eq 3) {$tmp=$bad[3];$bad[3]=$bad[4];$bad[4]=$tmp}
        if($kind -eq 4) {$bad[4]=$bad[4].Replace('originalNineBits=511','originalNineBits=510')}
        if($kind -eq 5) {$bad[15]=$bad[15].Replace('repeatNineBits=511','repeatNineBits=0')}
        if($kind -eq 6) {$bad[0]=$bad[0].Replace('completed=16','completed=15')}
        if($kind -eq 7) {$bad[0]=$bad[0].Replace('uncertain=0','uncertain=1')}
        $failed=$false;try {Check-LiveValues $bad '1'} catch {$failed=$true};if(!$failed){throw "Bad receipt set admitted: $kind"};++$rejected
    }
    $drift=@($good);$drift[3]=$drift[3].Replace('mainExactBits=15','mainExactBits=14').Replace('originalNineBits=511','originalNineBits=510').Replace('rgbaChanged=0','rgbaChanged=1').Replace('rgbChanged=0','rgbChanged=1').Replace('maskChanged=0','maskChanged=1').Replace('maximumRGBDelta=0','maximumRGBDelta=.00048828125').Replace('pointCount=0','pointCount=1')
    $point='NativeWaterObserverValueMaskPoint v1 frame=1 family=original ordinal=1 mask=1 point=0 pixel=2,3 anchorBits=1056964608,0,0,1065353216 observerBits=1056972800,0,0,1065353216 inGLMask=1 source=retired-baseline sameCapture=1 stageBufferReads=0 productionAccepted=0'
    $drift=@($drift[0..3])+@($point)+@($drift[4..($drift.Count-1)])
    Check-LiveValues $drift '1'
    foreach($pair in @(@('pixel=2,3','pixel=16,3'),@('observerBits=1056972800','observerBits=2143289344'),
        @('observerBits=1056972800','observerBits=4294967296'),@('observerBits=1056972800','observerBits=1056964608'),
        @('source=retired-baseline','source=retired-color19'),@('point=0','point=1'),@('stageBufferReads=0','stageBufferReads=1'),
        @('observerBits=1056972800','observerBits=1065353216'),@('inGLMask=1','inGLMask=0'))) {
        $bad=@($drift);$bad[4]=$bad[4].Replace($pair[0],$pair[1]);$failed=$false
        try {Check-LiveValues $bad '1'} catch {$failed=$true};if(!$failed){throw 'Bad value point admitted'};++$rejected
    }
    Write-Output "PASS observerLiveValueParserSelfTest=1 rejectedMutations=$rejected nonzeroDriftAllowed=1 rowAnchorIndependent=1 productionAccepted=0"
}
if($LogPath) {
    $lines=@(Get-Content -LiteralPath $LogPath)
    if($Gpu) {
        if(@($lines | Where-Object {$_ -match '^(FAIL|\[FAIL\])'}).Count -or
            @($lines | Where-Object {$_ -ceq '[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'}).Count -ne 1) {throw 'GPU incomplete/failed'}
        $frames=@(4,8,9,10)
    } else {
        if(!$Frame) {throw 'Explicit live Frame required'};$frames=@($Frame)
        # Check the independently retired COLOR19 and all prior ORIGINAL restores.
        foreach($tag in @('NativeWaterNormalFrameObserverControlSummary','NativeWaterNormalFrameRowObserverControlSummary')) {
            $s=@($lines | Where-Object {$_ -match "$tag v1 "} | ForEach-Object {ValueFields $_} | Where-Object {$_.frame -ceq $Frame})
            if($s.Count -ne 1) {throw 'Missing independent value prerequisite'}
            ValueRequire $s[0] @('requested','complete','finalRestoreNineExact','admissionUnchanged') '1'
            ValueRequire $s[0] @('submitted','uncertain','stageBufferReads','admissionTolerance','productionAccepted','parityCertified') '0'
        }
        foreach($phase in @(19,20)) {
            $p=@($lines | Where-Object {$_ -match 'NativeWaterNormalFrameSplitPhase v1 '} | ForEach-Object {ValueFields $_} | Where-Object {$_.frame -ceq $Frame -and $_.phase -ceq "$phase"})
            if($p.Count -ne 1) {throw 'Missing COLOR19/ORIGINAL prerequisite phase'}
            ValueRequire $p[0] @('attempted','retired','retainedResources','readable') '1';ValueRequire $p[0] @('hr') '0x0'
            if($phase -eq 20) {ValueRequire $p[0] @('exactPlaneBits') '511';ValueRequire $p[0] @('exactControl') '1'}
        }
        foreach($phase in @(0,2)) {
            $p=@($lines | Where-Object {$_ -match 'NativeWaterNormalFrameRefractionPhase v1 '} | ForEach-Object {ValueFields $_} | Where-Object {$_.frame -ceq $Frame -and $_.phase -ceq "$phase"})
            if($p.Count -ne 1) {throw 'Missing safe ORIGINAL observer/refraction restore'}
            ValueRequire $p[0] @('attempted','retired','retainedResources','readable') '1';ValueRequire $p[0] @('hr') '0x0'
            if($phase -eq 2) {ValueRequire $p[0] @('exactPlaneBits') '511';ValueRequire $p[0] @('exactControl') '1'}
        }
    }
    foreach($capture in $frames) {Check-LiveValues $lines "$capture"}
    Write-Output "PASS observerLiveValueLog=1 captures=$($frames.Count) observations=$($frames.Count*16) stageBufferReads=0 productionAccepted=0 parityCertified=0"
} elseif(!$SelfTest) {throw 'Provide LogPath or SelfTest'}
