# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[long]$Frame=-1,[switch]$SelfTest,[switch]$Gpu)
$ErrorActionPreference='Stop'
function NormalFields([string]$Line) {
    $r=@{};foreach($word in ($Line -split ' ')){if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($r.ContainsKey($Matches[1])){throw 'Duplicate field.'};$r[$Matches[1]]=$Matches[2]
    }};return $r
}
function NormalRequire([hashtable]$Fields,[string[]]$Names,[string]$Value) {
    foreach($name in $Names){if($Fields[$name] -cne $Value){throw "Missing/rejected normal field: $name"}}
}
function NormalRows([string[]]$Lines,[string]$Tag,[long]$Selected) {
    return @($Lines | Where-Object {$_.Contains("NativeWaterNormalFrame$Tag v1 ")} | ForEach-Object {NormalFields $_} | Where-Object {$_.frame -ceq "$Selected"})
}
function NormalNumbers([string]$Value,[switch]$Float32) {
    $parts=@($Value -split ',');if($parts.Count -ne 4){throw 'XYZW tuple required.'};$values=@()
    foreach($part in $parts) {
        $n=0.0;if(-not [double]::TryParse($part,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n) -or
            [double]::IsNaN($n) -or [double]::IsInfinity($n) -or ($Float32 -and [single]::IsInfinity([single]$n))){throw 'Nonfinite normal number.'}
        $values+=$n
    };return $values
}
function NormalUnsigned([string]$Value,[long]$Bound) {
    $parts=@($Value -split ',');if($parts.Count -ne 4){throw 'Four unsigned components required.'}
    return @($parts | ForEach-Object {if($_ -notmatch '^\d+$' -or [decimal]$_ -gt $Bound){throw 'Unsigned normal bound.'};[long]$_})
}
function Check-NormalObservation([string[]]$Lines,[long]$Selected) {
    $summaries=@(NormalRows $Lines 'ObserverNormalSummary' $Selected)
    $color=@(NormalRows $Lines 'ObserverDriftSummary' $Selected);$ref=@(NormalRows $Lines 'RefractionSummary' $Selected)
    if($summaries.Count -ne 2 -or $color.Count -ne 2 -or $ref.Count -ne 1){throw 'Missing/duplicate normal/color/refraction summaries.'}
    if($ref[0].refractionAccepted -notin @('0','1')){throw 'Missing refraction decision.'};$seen=@{};$completeBits=0
    foreach($s in $summaries) {
        if($s.phase -notin @('0','1') -or $seen.ContainsKey($s.phase)){throw 'Invalid/duplicate normal phase.'};$seen[$s.phase]=1
        NormalRequire $s @('plane') '2';NormalRequire $s @('semantic') 'packed-normal-xyzw';NormalRequire $s @('valueEncoding') 'decoded-float32'
        NormalRequire $s @('observerModel') 'bounded-stage-buffer';NormalRequire $s @('origin') 'bottom-row-first'
        NormalRequire $s @('pointBound') '8';NormalRequire $s @('fixedSameCaptureColorMask','admissionUnchanged','finalRestoreNineExact','diagnosticOnly') '1'
        NormalRequire $s @('additionalGpuPasses','admissionTolerance','submitted','uncertain','productionAccepted','parityCertified') '0'
        NormalRequire $s @('refractionAccepted') $ref[0].refractionAccepted
        NormalRequire $s @('source') $(if($s.phase -eq '0'){'retired-baseline'}else{'retired-color19'})
        $c=@($color | Where-Object {$_.phase -ceq $s.phase});if($c.Count -ne 1){throw 'Normal phase not independently linked to color.'}
        foreach($name in @('extent','attempted','mainReadPlaneBits','mainExactPlaneBits')){NormalRequire $s @($name) $c[0][$name]}
        $field=if($s.phase -eq '0'){'originalMainPlaneBits'}else{'rowMainPlaneBits'};NormalRequire $s @('mainExactPlaneBits') $ref[0][$field]
        if($s.extent -cne $ref[0].extent -or $s.extent -notmatch '^(\d+),(\d+)$'){throw 'Normal extent mismatch.'}
        $width=[long]$Matches[1];$height=[long]$Matches[2];$pixels=$width*$height
        if($width -le 0 -or $height -le 0 -or $width -gt 4096 -or $height -gt 4096 -or $pixels -gt 4194304){throw 'Normal extent bound.'}
        $counts=@('pixels','xyzwBitChangedPixels','xyzBitChangedPixels','wBitChangedPixels','maskChangedPixels','outsideMaskChangedPixels','pointCount','mainReadPlaneBits','mainExactPlaneBits')
        foreach($name in $counts) {
            $bound=if($name -in @('mainReadPlaneBits','mainExactPlaneBits')){15}elseif($name -eq 'pointCount'){8}else{$pixels}
            if($s[$name] -notmatch '^\d+$' -or [decimal]$s[$name] -gt $bound){throw 'Normal count bound.'}
        }
        $components=NormalUnsigned $s.changedComponents $pixels;$maxima=NormalNumbers $s.maximumComponentDelta
        foreach($value in $maxima){if($value -lt 0){throw 'Negative normal delta.'}}
        $points=@(NormalRows $Lines 'ObserverNormalPoint' $Selected | Where-Object {$_.phase -ceq $s.phase})
        if($s.complete -eq '0') {
            if($s.attempted -notin @('0','1') -or ($s.attempted -eq '0' -and $s.phase -ne '1') -or
                $s.refractionAccepted -ne '0' -or $points.Count){throw 'Unavailable normal fabricated as agreement.'}
            foreach($name in $counts | Where-Object {$_ -notin @('mainReadPlaneBits','mainExactPlaneBits')}){NormalRequire $s @($name) '0'}
            if(@($components | Where-Object {$_ -ne 0}).Count -or @($maxima | Where-Object {$_ -ne 0}).Count){throw 'Unavailable normal has observations.'}
            continue
        }
        NormalRequire $s @('attempted','complete') '1';NormalRequire $s @('mainReadPlaneBits') '15';NormalRequire $s @('pixels') "$pixels"
        $completeBits=$completeBits -bor (1 -shl [int]$s.phase)
        $changed=[long]$s.xyzwBitChangedPixels;$xyz=[long]$s.xyzBitChangedPixels;$w=[long]$s.wBitChangedPixels
        $sumXYZ=$components[0]+$components[1]+$components[2]
        if($changed -lt [Math]::Max($xyz,$w) -or $changed -gt $xyz+$w -or $w -ne $components[3] -or
            $xyz -gt $sumXYZ -or $sumXYZ -gt 3*$xyz -or @($components[0..2] | Where-Object {$_ -gt $xyz}).Count -or
            [long]$s.maskChangedPixels+[long]$s.outsideMaskChangedPixels -ne $changed -or
            [long]$s.pointCount -ne [Math]::Min($changed,8) -or $points.Count -ne [int]$s.pointCount){throw 'Inconsistent normal counts.'}
        $exact=([int]$s.mainExactPlaneBits -band 4) -ne 0
        if($exact -ne ($changed -eq 0) -or ($s.refractionAccepted -eq '1' -and (-not $exact -or $s.mainExactPlaneBits -ne '15'))){throw 'Normal drift admitted or false raw identity.'}
        for($component=0;$component -lt 4;$component++){if(-not $components[$component] -and $maxima[$component] -ne 0){throw 'Unchanged normal component has delta.'}}
        $index=0;$pointSeen=@{};$lastScore=[double]::PositiveInfinity;$inside=0;$outside=0
        foreach($p in $points) {
            NormalRequire $p @('plane') '2';NormalRequire $p @('sameCapture','readOnly','admissionUnchanged','diagnosticOnly') '1';NormalRequire $p @('productionAccepted') '0'
            if($p.point -cne "$index" -or $p.rank -cne "$index" -or $pointSeen.ContainsKey($p.pixel) -or
                $p.pixel -notmatch '^(\d+),(\d+)$' -or [long]$Matches[1] -ge $width -or [long]$Matches[2] -ge $height){throw 'Bad normal rank/pixel.'}
            $pointSeen[$p.pixel]=1
            $a=NormalNumbers $p.originalXYZW -Float32;$b=NormalNumbers $p.observerXYZW -Float32
            $ab=NormalUnsigned $p.originalBits 4294967295;$bb=NormalUnsigned $p.observerBits 4294967295;$xor=NormalUnsigned $p.xorBits 4294967295
            $deltas=@();$bitChanged=$false
            for($component=0;$component -lt 4;$component++) {
                if($a[$component] -ne [double][single]$a[$component] -or $b[$component] -ne [double][single]$b[$component] -or
                    [BitConverter]::SingleToUInt32Bits([single]$a[$component]) -ne $ab[$component] -or
                    [BitConverter]::SingleToUInt32Bits([single]$b[$component]) -ne $bb[$component] -or
                    ($ab[$component] -bxor $bb[$component]) -ne $xor[$component]){throw 'Normal decoded bits/XOR mismatch.'}
                $bitChanged=$bitChanged -or ($ab[$component] -ne $bb[$component]);$delta=[Math]::Abs($b[$component]-$a[$component]);$deltas+=$delta
                if($delta -gt $maxima[$component] -or ($ab[$component] -ne $bb[$component] -and -not $components[$component])){throw 'Point exceeds whole normal component evidence.'}
            }
            $xyzDelta=($deltas[0..2] | Measure-Object -Maximum).Maximum;$score=($deltas | Measure-Object -Maximum).Maximum
            if(-not $bitChanged -or (NormalNumbers "$($p.maximumXYZDelta),0,0,0")[0] -ne $xyzDelta -or
                (NormalNumbers "$($p.wDelta),0,0,0")[0] -ne $deltas[3] -or $score -gt $lastScore -or
                ($index -eq 0 -and $score -ne ($maxima | Measure-Object -Maximum).Maximum)){throw 'Normal point magnitude/ranking mismatch.'}
            if($p.inGLColorMask -notin @('0','1')){throw 'Invalid color mask flag.'}
            if($p.inGLColorMask -eq '1'){$inside++}else{$outside++};$lastScore=$score;$index++
        }
        if($inside -gt [long]$s.maskChangedPixels -or $outside -gt [long]$s.outsideMaskChangedPixels){throw 'Normal point mask contradiction.'}
    }
    if($ref[0].refractionAccepted -eq '1' -and $completeBits -ne 3){throw 'Missing whole normal observations admitted.'}
    return $completeBits
}
if($SelfTest) {
    $common='plane=2 semantic=packed-normal-xyzw valueEncoding=decoded-float32 extent=3,3 pointBound=8 observerModel=bounded-stage-buffer origin=bottom-row-first fixedSameCaptureColorMask=1 additionalGpuPasses=0 admissionTolerance=0 admissionUnchanged=1 refractionAccepted=0 finalRestoreNineExact=1 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
    $fixture=@("NativeWaterNormalFrameObserverNormalSummary v1 frame=7 phase=0 attempted=1 complete=1 mainReadPlaneBits=15 mainExactPlaneBits=11 pixels=9 xyzwBitChangedPixels=1 xyzBitChangedPixels=1 wBitChangedPixels=0 changedComponents=1,0,1,0 maximumComponentDelta=5.9604644775390625e-08,0,0,0 maskChangedPixels=1 outsideMaskChangedPixels=0 pointCount=1 source=retired-baseline $common",
        "NativeWaterNormalFrameObserverNormalSummary v1 frame=7 phase=1 attempted=0 complete=0 mainReadPlaneBits=0 mainExactPlaneBits=0 pixels=0 xyzwBitChangedPixels=0 xyzBitChangedPixels=0 wBitChangedPixels=0 changedComponents=0,0,0,0 maximumComponentDelta=0,0,0,0 maskChangedPixels=0 outsideMaskChangedPixels=0 pointCount=0 source=retired-color19 $common",
        'NativeWaterNormalFrameObserverDriftSummary v1 frame=7 phase=0 extent=3,3 attempted=1 complete=1 mainReadPlaneBits=15 mainExactPlaneBits=11 rgbaBitChangedPixels=0',
        'NativeWaterNormalFrameObserverDriftSummary v1 frame=7 phase=1 extent=3,3 attempted=0 complete=0 mainReadPlaneBits=0 mainExactPlaneBits=0 rgbaBitChangedPixels=0',
        'NativeWaterNormalFrameRefractionSummary v1 frame=7 extent=3,3 originalMainPlaneBits=11 rowMainPlaneBits=0 refractionAccepted=0',
        'NativeWaterNormalFrameObserverNormalPoint v1 frame=7 phase=0 plane=2 point=0 rank=0 pixel=0,0 originalXYZW=0.5,0.5,0,0 observerXYZW=0.500000059604644775390625,0.5,-0,0 originalBits=1056964608,1056964608,0,0 observerBits=1056964609,1056964608,2147483648,0 xorBits=1,0,2147483648,0 maximumXYZDelta=5.9604644775390625e-08 wDelta=0 inGLColorMask=1 sameCapture=1 readOnly=1 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0')
    if((Check-NormalObservation $fixture 7) -ne 1){throw 'Original normal-only rejection fixture failed.'};$negative=0
    $signedOnly=$fixture.Clone();$signedOnly[0]=$signedOnly[0].Replace('changedComponents=1,0,1,0','changedComponents=0,0,1,0').Replace('maximumComponentDelta=5.9604644775390625e-08,0,0,0','maximumComponentDelta=0,0,0,0')
    $signedOnly[5]=$signedOnly[5].Replace('observerXYZW=0.500000059604644775390625,0.5,-0,0','observerXYZW=0.5,0.5,-0,0').Replace('observerBits=1056964609','observerBits=1056964608').Replace('xorBits=1,0,2147483648,0','xorBits=0,0,2147483648,0').Replace('maximumXYZDelta=5.9604644775390625e-08','maximumXYZDelta=0')
    if((Check-NormalObservation $signedOnly 7) -ne 1){throw 'Bit-only zero numeric normal drift lost.'}
    $signedOnly=$fixture.Clone();$signedOnly[0]=$signedOnly[0].Replace('changedComponents=1,0,1,0','changedComponents=0,0,1,0').Replace('maximumComponentDelta=5.9604644775390625e-08,0,0,0','maximumComponentDelta=0,0,0,0')
    $signedOnly[5]=$signedOnly[5].Replace('observerXYZW=0.500000059604644775390625,0.5,-0,0','observerXYZW=0.5,0.5,-0,0').Replace('observerBits=1056964609','observerBits=1056964608').Replace('xorBits=1,0,2147483648,0','xorBits=0,0,2147483648,0').Replace('maximumXYZDelta=5.9604644775390625e-08','maximumXYZDelta=0')
    if((Check-NormalObservation $signedOnly 7) -ne 1){throw 'Bit-only zero numeric normal drift lost.'}
    foreach($change in @(@(0,'plane=2','plane=0'),@(0,'semantic=packed-normal-xyzw','semantic=color'),@(0,'valueEncoding=decoded-float32','valueEncoding=raw-half'),
        @(0,'complete=1','complete=0'),@(0,'pixels=9','pixels=8'),@(0,'xyzwBitChangedPixels=1','xyzwBitChangedPixels=0'),
        @(0,'changedComponents=1,0,1,0','changedComponents=0,0,1,0'),@(0,'wBitChangedPixels=0','wBitChangedPixels=1'),
        @(0,'maximumComponentDelta=5.9604644775390625e-08,0,0,0','maximumComponentDelta=NaN,0,0,0'),
        @(0,'maximumComponentDelta=5.9604644775390625e-08,0,0,0','maximumComponentDelta=0,0,0,0'),
        @(0,'pointCount=1','pointCount=2'),@(0,'maskChangedPixels=1','maskChangedPixels=0'),@(0,'admissionTolerance=0','admissionTolerance=.002'),
        @(0,'source=retired-baseline','source=retired-color19'),@(0,'finalRestoreNineExact=1','finalRestoreNineExact=0'),
        @(0,'submitted=0','submitted=1'),@(0,'observerModel=bounded-stage-buffer','observerModel=detached-clamp-export'),
        @(1,'attempted=0','attempted=1'),@(1,'complete=0','complete=1'),@(2,'mainExactPlaneBits=11','mainExactPlaneBits=15'),
        @(4,'originalMainPlaneBits=11','originalMainPlaneBits=15'),@(5,'pixel=0,0','pixel=3,0'),@(5,'rank=0','rank=1'),
        @(5,'xorBits=1,0,2147483648,0','xorBits=0,0,2147483648,0'),@(5,'observerBits=1056964609','observerBits=1056964608'),
        @(5,'observerXYZW=0.500000059604644775390625,0.5,-0,0','observerXYZW=0.500000059604644775390625,0.5,0,0'),
        @(5,'maximumXYZDelta=5.9604644775390625e-08','maximumXYZDelta=0'),@(5,'readOnly=1','readOnly=0'))) {
        $bad=$fixture.Clone();$bad[[int]$change[0]]=$bad[[int]$change[0]].Replace($change[1],$change[2]);$rejected=$false
        try{$null=Check-NormalObservation $bad 7}catch{$rejected=$true};if(-not $rejected){throw "Malformed normal observation accepted: $($change[1])"};$negative++
    }
    foreach($bad in @(@($fixture[1..5]),@($fixture+$fixture[0]),@($fixture+$fixture[5]))) {
        $rejected=$false;try{$null=Check-NormalObservation $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Missing/duplicate normal evidence accepted.'};$negative++
    }
    $exact=@($fixture[0..4] | ForEach-Object {$_.Replace('refractionAccepted=0','refractionAccepted=1').Replace('mainExactPlaneBits=11','mainExactPlaneBits=15').Replace('originalMainPlaneBits=11','originalMainPlaneBits=15').Replace('rowMainPlaneBits=0','rowMainPlaneBits=15')})
    $exact[0]=$exact[0].Replace('xyzwBitChangedPixels=1','xyzwBitChangedPixels=0').Replace('xyzBitChangedPixels=1','xyzBitChangedPixels=0').Replace('changedComponents=1,0,1,0','changedComponents=0,0,0,0').Replace('maximumComponentDelta=5.9604644775390625e-08,0,0,0','maximumComponentDelta=0,0,0,0').Replace('maskChangedPixels=1','maskChangedPixels=0').Replace('pointCount=1','pointCount=0')
    $exact[1]=$exact[1].Replace('attempted=0','attempted=1').Replace('complete=0','complete=1').Replace('mainReadPlaneBits=0','mainReadPlaneBits=15').Replace('mainExactPlaneBits=0','mainExactPlaneBits=15').Replace('pixels=0','pixels=9')
    $exact[3]=$exact[3].Replace('attempted=0','attempted=1').Replace('complete=0','complete=1').Replace('mainReadPlaneBits=0','mainReadPlaneBits=15').Replace('mainExactPlaneBits=0','mainExactPlaneBits=15')
    if((Check-NormalObservation $exact 7) -ne 3){throw 'Exact normal phases fixture failed.'}
    $unavailable=@($fixture[0..4]);$unavailable[0]=$unavailable[0].Replace('complete=1','complete=0').Replace('pixels=9','pixels=0').Replace('xyzwBitChangedPixels=1','xyzwBitChangedPixels=0').Replace('xyzBitChangedPixels=1','xyzBitChangedPixels=0').Replace('changedComponents=1,0,1,0','changedComponents=0,0,0,0').Replace('maximumComponentDelta=5.9604644775390625e-08,0,0,0','maximumComponentDelta=0,0,0,0').Replace('maskChangedPixels=1','maskChangedPixels=0').Replace('pointCount=1','pointCount=0')
    if((Check-NormalObservation $unavailable 7) -ne 0){throw 'Unavailable normal incorrectly claimed observed.'}
    $bad=@($unavailable | ForEach-Object {$_.Replace('refractionAccepted=0','refractionAccepted=1')});$rejected=$false
    try{$null=Check-NormalObservation $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Unavailable normal accepted as measurement.'};$negative++
    Write-Output "PASS observerNormalParserSelfTest=1 rejectedMutations=$negative normalNotColor=1 signedZeroBits=1 syntheticOnly=1 productionAccepted=0"
}
if($LogPath) {
    $lines=Get-Content -LiteralPath $LogPath
    if($Gpu) {
        $rows=@($lines | Where-Object {$_.StartsWith('[INFO] Native observer normal drift fixture=')} | ForEach-Object {NormalFields $_})
        if($rows.Count -ne 4){throw 'Four normal GPU fixtures required.'};$seen=@{}
        foreach($s in $rows) {
            if($s.fixture -notin @('4','8','9','10') -or $seen.ContainsKey($s.fixture)){throw 'Bad/duplicate normal GPU fixture.'};$seen[$s.fixture]=1
            NormalRequire $s @('phases') '2';NormalRequire $s @('rejectedReadsAndDrift') '4'
            NormalRequire $s @('wholeImageExact','componentCountersExact','independentNormalOnlyMutation','restoreNineExact') '1'
            NormalRequire $s @('additionalGpuPasses','admissionTolerance','productionAccepted') '0'
            $height=if($s.fixture -in @('4','8')){16}else{17};NormalRequire $s @('extent') "16x$height"
        }
        & "$PSScriptRoot/firedodo_water_observer_drift_log_test.ps1" -Gpu -Buffered -LogPath $LogPath
        Write-Output 'PASS observerNormalGpuLog=1 fixtures=4 normalNotColor=1 originalAdmissionUnchanged=1 productionAccepted=0'
    }else {
        if($Frame -lt 0){$s=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameObserverNormalSummary v1 ')} | ForEach-Object {NormalFields $_});if(-not $s.Count){throw 'Missing normal observation; not zero agreement.'};$Frame=[long]$s[-1].frame}
        $bits=Check-NormalObservation $lines $Frame
        & "$PSScriptRoot/firedodo_water_observer_drift_log_test.ps1" -Buffered -LogPath $LogPath -Frame $Frame
        Write-Output "PASS observerNormalLiveLog=1 frame=$Frame completePhaseBits=$bits observationOnly=1 admissionTolerance=0 productionAccepted=0"
    }
}elseif(-not $SelfTest){throw 'Provide LogPath or SelfTest.'}
