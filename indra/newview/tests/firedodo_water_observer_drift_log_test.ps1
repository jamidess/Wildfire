# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[long]$Frame=-1,[switch]$Gpu,[switch]$SelfTest,[switch]$Detached,[switch]$Buffered)
$ErrorActionPreference='Stop'
if($Detached -and $Buffered){throw 'Choose exactly one observer model.'}
function Fields([string]$Line) {
    $r=@{};foreach($word in ($Line -split ' ')){if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($r.ContainsKey($Matches[1])){throw 'Duplicate field.'};$r[$Matches[1]]=$Matches[2]
    }};return $r
}
function Require([hashtable]$Fields,[string[]]$Names,[string]$Value) {
    foreach($name in $Names){if($Fields[$name] -cne $Value){throw "Missing/rejected: $name"}}
}
function Number([string]$Value) {
    $n=0.0;if(-not [double]::TryParse($Value,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n) -or
        [double]::IsNaN($n) -or [double]::IsInfinity($n)){throw 'Nonfinite number.'};return $n
}
function Tuple([string]$Value) {
    $parts=@($Value -split ',');if($parts.Count -ne 4){throw 'RGBA tuple required.'}
    return @($parts | ForEach-Object {$n=Number $_;if([single]::IsInfinity([single]$n)){throw 'Nonfinite float32.'};$n})
}
function Rows([string[]]$Lines,[string]$Tag,[long]$Selected) {
    return @($Lines | Where-Object {$_.Contains("NativeWaterNormalFrame$Tag v1 ")} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
}
function Check-BufferMetadata([hashtable]$Fields) {
    Require $Fields @('observerModel') 'bounded-stage-buffer'
    Require $Fields @('bufferedRefraction') '1';Require $Fields @('bufferCapacity') '7'
    Require $Fields @('bufferStages') '5';Require $Fields @('bufferBytes') '672'
    if($Fields.bufferReadPhaseBits -notin @('0','1','3')){throw 'Missing/invalid bounded read mask.'}
    if($Fields.refractionAccepted -eq '1'){Require $Fields @('bufferReadPhaseBits') '3'}
}
function Check-Drift([string[]]$Lines,[long]$Selected) {
    $sums=@(Rows $Lines 'ObserverDriftSummary' $Selected);if($sums.Count -ne 2){throw 'Two drift summaries required.'}
    $ref=@(Rows $Lines 'RefractionSummary' $Selected);$owners=@(Rows $Lines 'WitnessOwner' $Selected)
    if($ref.Count -ne 1){throw 'One refraction summary required.'}
    Require $ref[0] @('finalRestoreNineExact','requested') '1';Require $ref[0] @('submitted','uncertain','productionAccepted','parityCertified') '0'
    if($ref[0].refractionAccepted -notin @('0','1')){throw 'Missing acceptance flag.'}
    if($Buffered){Check-BufferMetadata $ref[0]}
    $seen=@{}
    foreach($s in $sums) {
        if($s.phase -notin @('0','1') -or $seen.ContainsKey($s.phase)){throw 'Invalid/duplicate phase.'};$seen[$s.phase]=1
        Require $s @('fixedSameCaptureMask','admissionUnchanged','finalRestoreNineExact','diagnosticOnly') '1'
        Require $s @('additionalGpuPasses','submitted','uncertain','productionAccepted','parityCertified') '0'
        Require $s @('pointBound') '8';Require $s @('witnessBound') '7';Require $s @('threshold') '.002'
        Require $s @('origin') 'bottom-row-first';Require $s @('observer') 'private-refraction'
        if($Detached){Require $s @('observerModel') 'detached-clamp-export'}
        if($Buffered) {
            Check-BufferMetadata $s;Require $s @('bufferReadPhaseBits') $ref[0].bufferReadPhaseBits
            if(([int]$s.bufferReadPhaseBits -band (1 -shl [int]$s.phase)) -ne 0) {
                Require $s @('attempted','complete') '1';Require $s @('mainReadPlaneBits','mainExactPlaneBits') '15'
            }
        }
        Require $s @('source') $(if($s.phase -eq '0'){'retired-baseline'}else{'retired-color19'})
        Require $s @('refractionAccepted') $ref[0].refractionAccepted
        if($s.extent -cne $ref[0].extent -or $s.extent -notmatch '^(\d+),(\d+)$'){throw 'Extent disagreement.'}
        $width=[long]$Matches[1];$height=[long]$Matches[2];$pixels=$width*$height
        if($width -le 0 -or $height -le 0 -or $width -gt 4096 -or $height -gt 4096 -or $pixels -gt 4194304){throw 'Extent bound.'}
        $countNames=@('pixels','rgbaBitChangedPixels','rgbBitChangedPixels','alphaBitChangedPixels','maskChangedPixels','outsideMaskChangedPixels','aboveThreshold','pointCount','witnessCount','mainReadPlaneBits','mainExactPlaneBits')
        foreach($name in $countNames){
            $bound=if($name -in @('mainReadPlaneBits','mainExactPlaneBits')){15}elseif($name -eq 'witnessCount'){7}else{$pixels}
            if($s[$name] -notmatch '^\d+$' -or (Number $s[$name]) -gt $bound){throw 'Count bound.'}
        }
        $largest=@(Rows $Lines 'ObserverDriftPoint' $Selected | Where-Object {$_.phase -ceq $s.phase})
        $witnesses=@(Rows $Lines 'ObserverDriftWitness' $Selected | Where-Object {$_.phase -ceq $s.phase})
        $maxRGB=Number $s.maximumRGBDelta;$maxAlpha=Number $s.maximumAlphaDelta
        if($s.attempted -eq '0') {
            if($s.phase -ne '1' -or $s.complete -ne '0' -or $s.refractionAccepted -ne '0' -or $largest.Count -or $witnesses.Count){throw 'Invalid skipped row phase.'}
            foreach($name in $countNames){Require $s @($name) '0'}
            if($maxRGB -ne 0 -or $maxAlpha -ne 0){throw 'Skipped phase has observations.'};continue
        }
        Require $s @('attempted','complete') '1';Require $s @('mainReadPlaneBits') '15'
        if([long]$s.pixels -ne $pixels -or [long]$s.mainExactPlaneBits -gt 15 -or $maxRGB -lt 0 -or $maxAlpha -lt 0){throw 'Invalid full-image read.'}
        $changed=[long]$s.rgbaBitChangedPixels;$rgb=[long]$s.rgbBitChangedPixels;$alpha=[long]$s.alphaBitChangedPixels
        if($changed -lt [Math]::Max($rgb,$alpha) -or $changed -gt $rgb+$alpha -or
            [long]$s.maskChangedPixels+[long]$s.outsideMaskChangedPixels -ne $changed -or [long]$s.aboveThreshold -gt $rgb -or
            [long]$s.pointCount -ne [Math]::Min($changed,8) -or [long]$s.witnessCount -ne $owners.Count -or $owners.Count -lt 2 -or $owners.Count -gt 7){throw 'Inconsistent counts.'}
        $rawExact=([int]$s.mainExactPlaneBits -band 1) -ne 0
        if($rawExact -ne ($changed -eq 0) -or ($s.refractionAccepted -eq '1' -and ($changed -ne 0 -or $s.mainExactPlaneBits -ne '15'))){throw 'Drift admitted or contradictory bit identity.'}
        if($largest.Count -ne [int]$s.pointCount -or $witnesses.Count -ne [int]$s.witnessCount){throw 'Missing/duplicate points.'}
        $lastScore=[double]::PositiveInfinity;$index=0;$pointSeen=@{}
        foreach($p in @($largest)+@($witnesses)) {
            Require $p @('sameCapture','readOnly','admissionUnchanged','diagnosticOnly') '1';Require $p @('productionAccepted') '0'
            if($p.pixel -notmatch '^(\d+),(\d+)$' -or [long]$Matches[1] -ge $width -or [long]$Matches[2] -ge $height){throw 'Point out of bounds.'}
            $a=Tuple $p.originalRGBA;$b=Tuple $p.observerRGBA;$dr=0.0
            for($c=0;$c -lt 3;$c++){$dr=[Math]::Max($dr,[Math]::Abs($b[$c]-$a[$c]))};$da=[Math]::Abs($b[3]-$a[3])
            if((Number $p.rgbDelta) -ne $dr -or (Number $p.alphaDelta) -ne $da -or $dr -gt $maxRGB -or $da -gt $maxAlpha -or $p.inGLMask -notin @('0','1')){throw 'Incorrect point deltas.'}
            if($index -lt $largest.Count) {
                if($p.point -cne "$index" -or $p.rank -cne "$index" -or $p.role -cne 'largest-rgba-drift' -or $pointSeen.ContainsKey($p.pixel)){throw 'Bad rank/duplicate largest pixel.'}
                $pointSeen[$p.pixel]=1;$score=[Math]::Max($dr,$da)
                if($score -gt $lastScore -or ($index -eq 0 -and $score -ne [Math]::Max($maxRGB,$maxAlpha))){throw 'Bad top ranking.'};$lastScore=$score
            }else {
                $point=$index-$largest.Count;$owner=@($owners | Where-Object {$_.point -ceq "$point"})
                if($owner.Count -ne 1 -or $p.point -cne "$point" -or $p.pixel -cne $owner[0].pixel -or $p.role -cne $owner[0].role -or $p.rank -cne $owner[0].rank){throw 'Witness role/owner disagreement.'}
            }
            $index++
        }
        if(-not $changed -and ($maxRGB -ne 0 -or $maxAlpha -ne 0)){throw 'Exact image has nonzero delta.'}
    }
    return $ref[0].refractionAccepted
}
if($SelfTest) {
    $fixture=@('NativeWaterNormalFrameRefractionSummary v1 frame=7 extent=3,3 requested=1 finalRestoreNineExact=1 submitted=0 uncertain=0 productionAccepted=0 parityCertified=0 refractionAccepted=0')
    $common='extent=3,3 pointBound=8 witnessBound=7 observer=private-refraction observerModel=detached-clamp-export origin=bottom-row-first threshold=.002 fixedSameCaptureMask=1 additionalGpuPasses=0 admissionUnchanged=1 refractionAccepted=0 finalRestoreNineExact=1 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
    $fixture+="NativeWaterNormalFrameObserverDriftSummary v1 frame=7 phase=0 attempted=1 complete=1 mainReadPlaneBits=15 mainExactPlaneBits=14 pixels=9 rgbaBitChangedPixels=1 rgbBitChangedPixels=1 alphaBitChangedPixels=0 maskChangedPixels=1 outsideMaskChangedPixels=0 aboveThreshold=1 maximumRGBDelta=0.125 maximumAlphaDelta=0 pointCount=1 witnessCount=2 source=retired-baseline $common"
    $fixture+="NativeWaterNormalFrameObserverDriftSummary v1 frame=7 phase=1 attempted=0 complete=0 mainReadPlaneBits=0 mainExactPlaneBits=0 pixels=0 rgbaBitChangedPixels=0 rgbBitChangedPixels=0 alphaBitChangedPixels=0 maskChangedPixels=0 outsideMaskChangedPixels=0 aboveThreshold=0 maximumRGBDelta=0 maximumAlphaDelta=0 pointCount=0 witnessCount=0 source=retired-color19 $common"
    $point='pixel=0,0 originalRGBA=0,0,0,1 observerRGBA=0.125,0,0,1 rgbDelta=0.125 alphaDelta=0 inGLMask=1 sameCapture=1 readOnly=1 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0'
    $fixture+="NativeWaterNormalFrameObserverDriftPoint v1 frame=7 phase=0 point=0 role=largest-rgba-drift rank=0 $point"
    for($p=0;$p -lt 2;$p++) {
        $role=if($p -eq 0){'residual-maximum'}else{'original-maximum'}
        $fixture+="NativeWaterNormalFrameWitnessOwner v1 frame=7 point=$p role=$role rank=0 pixel=0,0"
        $fixture+="NativeWaterNormalFrameObserverDriftWitness v1 frame=7 phase=0 point=$p role=$role rank=0 $point"
    }
    if($Buffered) {
        $fixture=@($fixture | ForEach-Object {$_.Replace('observerModel=detached-clamp-export','observerModel=bounded-stage-buffer')})
        $buffer='bufferedRefraction=1 bufferReadPhaseBits=0 bufferCapacity=7 bufferStages=5 bufferBytes=672'
        $fixture[0]+=" observerModel=bounded-stage-buffer $buffer"
        $fixture[1]+=" $buffer";$fixture[2]+=" $buffer"
    }
    $null=Check-Drift $fixture 7;$negative=0
    foreach($change in @(@(1,'complete=1','complete=0'),@(1,'mainReadPlaneBits=15','mainReadPlaneBits=14'),
        @(1,'mainExactPlaneBits=14','mainExactPlaneBits=15'),@(1,'source=retired-baseline','source=retired-color19'),
        @(1,'admissionUnchanged=1','admissionUnchanged=0'),@(1,'pixels=9','pixels=8'),@(1,'rgbaBitChangedPixels=1','rgbaBitChangedPixels=0'),
        @(1,'outsideMaskChangedPixels=0','outsideMaskChangedPixels=1'),@(1,'aboveThreshold=1','aboveThreshold=2'),
        @(1,'maximumRGBDelta=0.125','maximumRGBDelta=NaN'),@(1,'maximumRGBDelta=0.125','maximumRGBDelta=0.1'),
        @(1,'pointCount=1','pointCount=2'),@(1,'witnessCount=2','witnessCount=3'),@(1,'threshold=.002','threshold=.02'),
        @(1,'finalRestoreNineExact=1','finalRestoreNineExact=0'),@(1,'submitted=0','submitted=1'),
        @(2,'attempted=0','attempted=1'),@(2,'complete=0','complete=1'),@(2,'pointCount=0','pointCount=1'),
        @(3,'pixel=0,0','pixel=3,0'),@(3,'rgbDelta=0.125','rgbDelta=0'),@(3,'observerRGBA=0.125,0,0,1','observerRGBA=NaN,0,0,1'),
        @(3,'rank=0','rank=1'),@(3,'readOnly=1','readOnly=0'),@(5,'role=residual-maximum','role=new-mismatch'))) {
        $bad=$fixture.Clone();$bad[[int]$change[0]]=$bad[[int]$change[0]].Replace($change[1],$change[2]);$rejected=$false
        try{$null=Check-Drift $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Broken observer evidence accepted.'};$negative++
    }
    if($Detached) {
        $bad=$fixture.Clone();$bad[1]=$bad[1].Replace('observerModel=detached-clamp-export','observerModel=legacy');$rejected=$false
        try{$null=Check-Drift $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Stale observer model accepted.'};$negative++
    }
    if($Buffered) {
        foreach($change in @(@(0,'observerModel=bounded-stage-buffer','observerModel=detached-clamp-export'),
            @(1,'observerModel=bounded-stage-buffer','observerModel=legacy'),@(2,'observerModel=bounded-stage-buffer',''),
            @(0,'bufferedRefraction=1','bufferedRefraction=0'),@(1,'bufferReadPhaseBits=0',''),
            @(0,'bufferReadPhaseBits=0','bufferReadPhaseBits=2'),@(0,'bufferReadPhaseBits=0','bufferReadPhaseBits=7'),
            @(1,'bufferCapacity=7','bufferCapacity=8'),@(2,'bufferStages=5','bufferStages=4'),@(0,'bufferBytes=672','bufferBytes=0'))) {
            $bad=$fixture.Clone();$bad[[int]$change[0]]=$bad[[int]$change[0]].Replace($change[1],$change[2]);$rejected=$false
            try{$null=Check-Drift $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Malformed buffer metadata accepted.'};$negative++
        }
        $bad=@($fixture | ForEach-Object {$_.Replace('bufferReadPhaseBits=0','bufferReadPhaseBits=1')});$rejected=$false
        try{$null=Check-Drift $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Buffer admitted before exact whole-main control.'};$negative++
        $accepted=Fields 'observerModel=bounded-stage-buffer bufferedRefraction=1 bufferCapacity=7 bufferStages=5 bufferBytes=672 bufferReadPhaseBits=3 refractionAccepted=1'
        Check-BufferMetadata $accepted
        foreach($mask in @('','0','1','2','4','7')) {
            $bad=$accepted.Clone();$bad.bufferReadPhaseBits=$mask;$rejected=$false
            try{Check-BufferMetadata $bad}catch{$rejected=$true};if(-not $rejected){throw 'Incomplete buffered admission accepted.'};$negative++
        }
    }
    Write-Output "PASS observerDriftParserSelfTest=1 rejectedMutations=$negative rejectedObserverNotAdmission=1"
}
if($LogPath) {
    $lines=Get-Content -LiteralPath $LogPath
    if($Gpu) {
        $rows=@($lines | Where-Object {$_ -match '^\[INFO\] Native normal frame observer drift fixture='} | ForEach-Object {Fields $_})
        if($rows.Count -ne 4){throw 'Four independent fixtures required.'};$seen=@{}
        foreach($s in $rows) {
            if($s.fixture -notin @('4','8','9','10') -or $seen.ContainsKey($s.fixture)){throw 'Invalid/duplicate fixture.'};$seen[$s.fixture]=1
            Require $s @('wholeImageExact','selectedAnchorExact','admissionUnchanged','restoreNineExact') '1'
            Require $s @('phases') '2';Require $s @('mainReadPlaneBits') '15';Require $s @('additionalGpuPasses','productionAccepted') '0'
            if($Detached){Require $s @('observerModel') 'detached-clamp-export'}
        }
        if($Buffered) {
            foreach($tag in @('fixture=','shared fixture=')) {
                $bufferRows=@($lines | Where-Object {$_.StartsWith("[INFO] Native buffered refraction $tag")} | ForEach-Object {Fields $_})
                if($bufferRows.Count -ne 4){throw 'Four independent bounded GPU fixtures required.'};$seen=@{}
                foreach($s in $bufferRows) {
                    if($s.fixture -notin @('4','8','9','10') -or $seen.ContainsKey($s.fixture)){throw 'Invalid/duplicate bounded fixture.'};$seen[$s.fixture]=1
                    Require $s @('mainFourExact','independentStageOracleExact','restoreNineExact') '1';Require $s @('productionAccepted') '0'
                    $height=if($s.fixture -in @('4','8')){16}else{17};Require $s @('extent') "16x$height"
                    if($tag -eq 'fixture=') {
                        Require $s @('capacity') '7';Require $s @('stages') '5';Require $s @('phases') '4'
                        Require $s @('duplicatePixelRoles','ordinaryOpticsObservedOnly','wrongOwnerInactiveMainExact','invalidOwnerPreRecordRejected','pendingUnpublished','boundedWriteCountExact') '1'
                    }else {
                        Require $s @('bufferReadPhaseBits') '3';Require $s @('opticsBaselineUntouched','core21Unchanged') '1'
                        Require $s @('submitted','uncertain') '0'
                        $count=if($s.fixture -in @('4','8')){2}else{6};Require $s @('witnessCount') "$count"
                    }
                }
            }
            Write-Output 'PASS boundedObserverGpuLog=1 directFixtures=4 sharedFixtures=4 mainFourExact=1 independentStagesExact=1 opticsBaselineUntouched=1 restoreNineExact=1 productionAccepted=0'
        }
        & "$PSScriptRoot/firedodo_water_normal_frame_refraction_log_test.ps1" -Gpu -LogPath $LogPath
        Write-Output 'PASS observerDriftGpuLog=1 fixtures=4 admissionUnchanged=1'
    }else {
        if($Frame -lt 0){$Frame=[long](@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameObserverDriftSummary v1 ')} | ForEach-Object {Fields $_})[-1].frame)}
        $accepted=Check-Drift $lines $Frame
        if($accepted -eq '1') { & "$PSScriptRoot/firedodo_water_normal_frame_refraction_log_test.ps1" -LogPath $LogPath -Frame $Frame }
        else {
            # Rejected observer may be MEASURED, but is never stage/admission evidence.
            $core=@(Rows $lines 'SplitSummary' $Frame);$w=@(Rows $lines 'WitnessSummary' $Frame)
            if($core.Count -ne 1 -or $w.Count -ne 1){throw 'Missing core/witness summary.'}
            Require $core[0] @('complete','controlsAccepted','candidateMeasured','exactDepth','originalNotRebased','fixedSameCaptureMask') '1'
            Require $core[0] @('invariantsAccepted','submitted','uncertain','productionAccepted','parityCertified','alphaChanges','fadeChanges','outsidePacketPlaneChanges','coverageAdded','coverageLost') '0'
            Require $w[0] @('coreInvariantsAccepted','witnessesAccepted','samplesExact','finalRestoreNineExact') '1'
            $phases=@(Rows $lines 'SplitPhase' $Frame);$normal=@(Rows $lines 'WitnessPhase' $Frame)
            if($phases.Count -ne 21 -or $normal.Count -ne 5){throw 'Missing prior phases.'}
            foreach($group in @(@{rows=$phases;bound=21;exact=@(0,11,12,13,14,16,17,18,20)},@{rows=$normal;bound=5;exact=@(4)})) {
                $seen=@{};foreach($s in $group.rows) {
                    if($s.phase -notmatch '^\d+$' -or [int]$s.phase -ge $group.bound -or $seen.ContainsKey($s.phase)){throw 'Bad prior phase.'};$seen[$s.phase]=1
                    Require $s @('attempted','retired','retainedResources','readable','diagnosticOnly') '1';Require $s @('hr') '0x0';Require $s @('productionAccepted') '0'
                    if($s.exactPlaneBits -notmatch '^\d+$' -or [int]$s.exactPlaneBits -gt 511 -or -not ([int]$s.exactPlaneBits -band 8)){throw 'Prior D32 control failed.'}
                    if([int]$s.phase -in $group.exact){Require $s @('exactPlaneBits') '511'}
                }
            }
            $refPhases=@(Rows $lines 'RefractionPhase' $Frame);if($refPhases.Count -ne 3){throw 'Missing refraction phases.'}
            $seen=@{};foreach($s in $refPhases) {
                if($s.phase -notin @('0','1','2') -or $seen.ContainsKey($s.phase)){throw 'Bad refraction phase.'};$seen[$s.phase]=1
                if($s.phase -eq '2') {
                    Require $s @('attempted','retired','retainedResources','readable','exactControl') '1';Require $s @('hr') '0x0';Require $s @('exactPlaneBits') '511'
                }else {
                    $drift=@(Rows $lines 'ObserverDriftSummary' $Frame | Where-Object {$_.phase -ceq $s.phase})[0]
                    Require $s @('attempted') $drift.attempted
                    if($s.attempted -eq '1') {Require $s @('retired','retainedResources','readable') '1';Require $s @('hr') '0x0'}
                    else {Require $s @('retired','retainedResources','readable') '0'}
                }
            }
            if(@(Rows $lines 'RefractionPlane' $Frame).Count){throw 'Rejected observer has admitted stages.'}
            & {param($inputLines,$selectedFrame)
                . "$PSScriptRoot/firedodo_water_normal_frame_optics_log_test.ps1" -SelfTest
                $null=Check-Optics $inputLines $selectedFrame
            } $lines $Frame
        }
        $request=@(Rows $lines 'Request' $Frame);if($request.Count -ne 1){throw 'Missing request.'}
        Require $request[0] @('observerDriftPointBound') '8';Require $request[0] @('observerDriftAdditionalGpuPasses') '0'
        Write-Output "PASS observerDriftLiveLog=1 frame=$Frame refractionAccepted=$accepted observationOnly=1 admissionUnchanged=1"
    }
}elseif(-not $SelfTest){throw 'Provide LogPath or SelfTest.'}
