# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[string]$Frame,[switch]$SelfTest,[switch]$Gpu,[switch]$Row,[switch]$IndependentRow)
$ErrorActionPreference='Stop'
function ObserverControlFields([string]$Line) {
    $r=@{};foreach($word in ($Line -split ' ')) {if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($r.ContainsKey($Matches[1])) {throw 'Duplicate control field'};$r[$Matches[1]]=$Matches[2]
    }};return $r
}
function ObserverControlRequire($Row,[string[]]$Fields,[string]$Value) {
    foreach($field in $Fields) {if($Row[$field] -cne $Value) {throw "Missing/rejected control field $field"}}
}
function ObserverControlNumber($Row,[string]$Field,[long]$Maximum) {
    if($Row[$Field] -notmatch '^\d+$' -or [long]$Row[$Field] -gt $Maximum) {throw "Invalid control count $Field"}
    return [long]$Row[$Field]
}
function Check-ObserverControlGpu([string[]]$Lines,[bool]$RowRequired=$false,[bool]$IndependentRequired=$false) {
    if(@($Lines | Where-Object {$_ -match '^(FAIL|\[FAIL\])'}).Count -or
        @($Lines | Where-Object {$_ -ceq '[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'}).Count -ne 1) {throw 'GPU execution failed/incomplete'}
    $controls=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer compile controls '} | ForEach-Object {ObserverControlFields $_})
    $rejections=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer compile rejection '} | ForEach-Object {ObserverControlFields $_})
    if($controls.Count -ne 4 -or $rejections.Count -ne 4) {throw 'Four positive and rejected synthetic fixtures required'}
    foreach($fixture in @(4,8,9,10)) {
        foreach($rows in @($controls,$rejections)) {
            $r=@($rows | Where-Object {$_.fixture -ceq "$fixture"});if($r.Count -ne 1) {throw 'Missing/duplicate GPU fixture'};$r=$r[0]
            ObserverControlRequire $r @('extent') $(if($fixture -lt 9) {'16x16'}else {'16x17'})
            ObserverControlRequire $r @('complete','restoreNineExact','admissionUnchanged') '1'
            ObserverControlRequire $r @('stageBufferReads','productionAccepted') '0'
        }
        $c=@($controls | Where-Object {$_.fixture -ceq "$fixture"})[0]
        ObserverControlRequire $c @('controls') '3';ObserverControlRequire $c @('mainFourExact') '1'
        $r=@($rejections | Where-Object {$_.fixture -ceq "$fixture"})[0]
        ObserverControlRequire $r @('artificialDrift') '1';ObserverControlRequire $r @('originalMainBits','repeatMainBits') '14'
        ObserverControlRequire $r @('deadEarlyMainBits','deadNoEarlyMainBits') '15'
        ObserverControlRequire $r @('rowAttempted','refractionAccepted') '0'
    }
    $literal=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer literal controls '} | ForEach-Object {ObserverControlFields $_})
    $literalRejected=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer literal rejection '} | ForEach-Object {ObserverControlFields $_})
    if($literal.Count -or $literalRejected.Count) {
        if($literal.Count -ne 4 -or $literalRejected.Count -ne 4) {throw 'Four literal positive and rejected fixtures required'}
        foreach($fixture in @(4,8,9,10)) {
            foreach($rows in @($literal,$literalRejected)) {
                $r=@($rows | Where-Object {$_.fixture -ceq "$fixture"});if($r.Count -ne 1) {throw 'Missing/duplicate literal fixture'};$r=$r[0]
                ObserverControlRequire $r @('extent') $(if($fixture -lt 9) {'16x16'}else {'16x17'})
                ObserverControlRequire $r @('complete','restoreNineExact','admissionUnchanged') '1'
                ObserverControlRequire $r @('stageBufferReads','productionAccepted') '0'
            }
            $c=@($literal | Where-Object {$_.fixture -ceq "$fixture"})[0]
            ObserverControlRequire $c @('controls') '3'
            ObserverControlRequire $c @('mainFourExact','literalPublishRejectedBeforeAndAfter','stageOracleUnchanged') '1'
            $r=@($literalRejected | Where-Object {$_.fixture -ceq "$fixture"})[0]
            ObserverControlRequire $r @('artificialDrift') '1'
            ObserverControlRequire $r @('originalMainBits','repeatMainBits') '14'
            ObserverControlRequire $r @('control0MainBits','control1MainBits','zeroExportMainBits','deadEarlyMainBits') '15'
            ObserverControlRequire $r @('rowAttempted','refractionAccepted') '0'
        }
    }
    $rowControls=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer row controls '} | ForEach-Object {ObserverControlFields $_})
    $rowRejected=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer row rejection '} | ForEach-Object {ObserverControlFields $_})
    if($RowRequired -and ($rowControls.Count -ne 4 -or $rowRejected.Count -ne 4)) {throw 'Required ROW GPU evidence missing'}
    if($rowControls.Count -or $rowRejected.Count) {
        if($rowControls.Count -ne 4 -or $rowRejected.Count -ne 4) {throw 'Four ROW positive and rejected fixtures required'}
        foreach($fixture in @(4,8,9,10)) {
            foreach($rows in @($rowControls,$rowRejected)) {
                $r=@($rows | Where-Object {$_.fixture -ceq "$fixture"});if($r.Count -ne 1) {throw 'Missing/duplicate ROW fixture'};$r=$r[0]
                ObserverControlRequire $r @('extent') $(if($fixture -lt 9) {'16x16'}else {'16x17'})
                ObserverControlRequire $r @('source') 'retired-color19'
                ObserverControlRequire $r @('complete','restoreNineExact','admissionUnchanged') '1'
                ObserverControlRequire $r @('stageBufferReads','productionAccepted') '0'
            }
            $c=@($rowControls | Where-Object {$_.fixture -ceq "$fixture"})[0]
            ObserverControlRequire $c @('controls') '3'
            ObserverControlRequire $c @('mainFourExact','publishRejectedBeforeAndAfter','stageOracleUnchanged') '1'
            $r=@($rowRejected | Where-Object {$_.fixture -ceq "$fixture"})[0]
            ObserverControlRequire $r @('artificialDrift','regularBufferReadPhaseBits','rowAttempted') '1'
            ObserverControlRequire $r @('originalMainBits','zeroExportMainBits','deadEarlyMainBits') '15'
            ObserverControlRequire $r @('rowMainBits','repeatMainBits') '14'
            ObserverControlRequire $r @('refractionAccepted') '0'
        }
    }
    $independent=@($Lines | Where-Object {$_ -match '^\[INFO\] Native observer independent row rejection '} | ForEach-Object {ObserverControlFields $_})
    if($IndependentRequired -and $independent.Count -ne 4) {throw 'Required independent ROW GPU evidence missing'}
    if($independent.Count) {
        if($independent.Count -ne 4) {throw 'Four independent ROW rejection fixtures required'}
        foreach($fixture in @(4,8,9,10)) {
            $r=@($independent | Where-Object {$_.fixture -ceq "$fixture"});if($r.Count -ne 1) {throw 'Missing/duplicate independent ROW fixture'};$r=$r[0]
            ObserverControlRequire $r @('extent') $(if($fixture -lt 9) {'16x16'}else {'16x17'})
            ObserverControlRequire $r @('source') 'retired-color19';ObserverControlRequire $r @('controls') '3'
            ObserverControlRequire $r @('originalMainBits','repeatMainBits') '14'
            ObserverControlRequire $r @('zeroExportMainBits','deadEarlyMainBits') '15'
            ObserverControlRequire $r @('supplementalRowRequested','complete','restoreNineExact','admissionUnchanged') '1'
            ObserverControlRequire $r @('regularRowAttempted','regularBufferReadPhaseBits','stageBufferReads','refractionAccepted','productionAccepted') '0'
        }
    }
}
function Check-IndependentRowPrerequisites([string[]]$Lines,[string]$Capture,$Summary) {
    ObserverControlRequire $Summary @('executionGate') 'retired-color19-restored-original'
    $selected=@($Lines | Where-Object {$_ -match "frame=$Capture( |$)"})
    foreach($prerequisite in @(@('NativeWaterNormalFrameSplitPhase','19'),@('NativeWaterNormalFrameRefractionPhase','0'),
        @('NativeWaterNormalFrameRefractionPhase','2'),@('NativeWaterNormalFrameObserverControlPhase','3'))) {
        $p=@($selected | Where-Object {$_ -match "$($prerequisite[0]) v1 "} | ForEach-Object {ObserverControlFields $_} | Where-Object {$_.phase -ceq $prerequisite[1]})
        if($p.Count -ne 1) {throw 'Missing/duplicate independent ROW prerequisite'};$p=$p[0]
        ObserverControlRequire $p @('attempted','retired','retainedResources','readable') '1';ObserverControlRequire $p @('hr') '0x0'
        if($prerequisite[1] -in @('2','3')) {ObserverControlRequire $p @('exactPlaneBits') '511'}
    }
    $r=@($selected | Where-Object {$_ -match 'NativeWaterNormalFrameRefractionSummary v1 '} | ForEach-Object {ObserverControlFields $_})
    if($r.Count -ne 1) {throw 'Missing refraction admission receipt'};$r=$r[0]
    $original=ObserverControlNumber $r 'originalMainPlaneBits' 15
    $phase=@($selected | Where-Object {$_ -match 'NativeWaterNormalFrameRefractionPhase v1 '} | ForEach-Object {ObserverControlFields $_} | Where-Object {$_.phase -ceq '1'})
    if($phase.Count -ne 1) {throw 'Missing regular ROW phase'};$phase=$phase[0]
    $null=ObserverControlNumber $Summary 'regularRowAttempted' 1
    ObserverControlRequire $Summary @('regularRowAttempted') $phase.attempted
    if($original -ne 15) {
        ObserverControlRequire $r @('bufferReadPhaseBits','rowMainPlaneBits','refractionAccepted') '0'
        ObserverControlRequire $phase @('attempted','retired','retainedResources','readable','exactPlaneBits') '0'
        ObserverControlRequire $phase @('operation') 'not-attempted';ObserverControlRequire $phase @('hr') '0x8000ffff'
        if(@($selected | Where-Object {$_ -match 'NativeWaterNormalFrameRefractionPlane v1 '}).Count) {throw 'Skipped refraction stage values published'}
    }
}
function Check-ObserverControls([string[]]$Lines,[string]$Capture,[bool]$RowSource=$false,[bool]$IndependentRequired=$false) {
    $fullLines=$Lines
    $anchor=if($RowSource) {'retired-color19'}else {'retired-baseline'}
    if($RowSource) {$Lines=@($Lines | Where-Object {$_ -match 'NativeWaterNormalFrameRowObserverControl'} |
        ForEach-Object {$_.Replace('NativeWaterNormalFrameRowObserverControl','NativeWaterNormalFrameObserverControl')})}
    $all=@($Lines | Where-Object {$_ -match 'NativeWaterNormalFrameObserverControl(Summary|Phase|Drift|Point) v1 '} | ForEach-Object {ObserverControlFields $_})
    $summaries=@($Lines | Where-Object {$_ -match 'NativeWaterNormalFrameObserverControlSummary v1 '} | ForEach-Object {ObserverControlFields $_})
    if(-not $Capture) {$Capture=($summaries | Where-Object {$_.requested -eq '1'} | Select-Object -Last 1).frame}
    if($Capture -notmatch '^\d+$') {throw 'No requested observer control capture'}
    $selected=@($all | Where-Object {$_.frame -ceq $Capture})
    foreach($row in $selected) {
        ObserverControlRequire $row @('sameCapture','admissionUnchanged','diagnosticOnly') '1'
        ObserverControlRequire $row @('stageBufferReads','productionAccepted') '0'
    }
    $s=@($summaries | Where-Object {$_.frame -ceq $Capture});if($s.Count -ne 1) {throw 'Missing/duplicate summary'};$s=$s[0]
    ObserverControlRequire $s @('requested','complete','finalRestoreNineExact','originalNotRebased') '1'
    ObserverControlRequire $s @('controls') '3';ObserverControlRequire $s @('phaseBound') '4'
    ObserverControlRequire $s @('submitted','uncertain','admissionTolerance','parityCertified') '0'
    ObserverControlRequire $s @('source') $anchor
    if($IndependentRequired) {
        if(!$RowSource) {throw 'Independent validation requires ROW source'}
        Check-IndependentRowPrerequisites $fullLines $Capture $s
    }
    $extent=$s.extent -split ',';if($extent.Count -ne 2) {throw 'Invalid extent'}
    foreach($d in $extent) {if($d -notmatch '^\d+$' -or [long]$d -lt 1 -or [long]$d -gt 4096) {throw 'Unbounded extent'}}
    $pixels=[long]$extent[0]*[long]$extent[1];if($pixels -gt 4194304) {throw 'Unbounded pixel count'}
    $modes=@('dead-export-early','dead-export-noearly','export-repeat','original-restore')
    if($s.ContainsKey('controlFamily')) {
        if($s.controlFamily -ceq 'literal-export') {$modes=@('zero-export-early','dead-export-early','export-repeat','original-restore')}
        elseif($s.controlFamily -cne 'dead-export') {throw 'Unknown observer control family'}
    }
    $phases=@($Lines | Where-Object {$_ -match 'NativeWaterNormalFrameObserverControlPhase v1 '} | ForEach-Object {ObserverControlFields $_} | Where-Object {$_.frame -ceq $Capture})
    if($phases.Count -ne 4) {throw 'Four retired phases required'}
    for($i=0;$i -lt 4;$i++) {
        $p=@($phases | Where-Object {$_.phase -ceq "$i"});if($p.Count -ne 1) {throw 'Missing/duplicate phase'};$p=$p[0]
        ObserverControlRequire $p @('attempted','retired','retainedResources','readable') '1'
        ObserverControlRequire $p @('hr') '0x0';ObserverControlRequire $p @('mode') $modes[$i]
        if($RowSource) {
            ObserverControlRequire $p @('nineComparison') 'retired-baseline'
            ObserverControlRequire $p @('mainComparison') $(if($i -eq 3) {'retired-baseline'}else {'retired-color19'})
        }
        $bits=ObserverControlNumber $p 'exactPlaneBits' 511
        ObserverControlRequire $p @('exactControl') "$([int]($bits -eq 511))"
        if($i -eq 3 -and $bits -ne 511) {throw 'Original nine-plane restoration not exact'}
    }
    $drifts=@($Lines | Where-Object {$_ -match 'NativeWaterNormalFrameObserverControlDrift v1 '} | ForEach-Object {ObserverControlFields $_} | Where-Object {$_.frame -ceq $Capture})
    $points=@($Lines | Where-Object {$_ -match 'NativeWaterNormalFrameObserverControlPoint v1 '} | ForEach-Object {ObserverControlFields $_} | Where-Object {$_.frame -ceq $Capture})
    if($drifts.Count -ne 3) {throw 'Three complete drift observations required'}
    $totalPoints=0;$originalWitnesses=@{}
    for($i=0;$i -lt 3;$i++) {
        $d=@($drifts | Where-Object {$_.control -ceq "$i"});if($d.Count -ne 1) {throw 'Missing/duplicate drift'};$d=$d[0]
        ObserverControlRequire $d @('complete') '1';ObserverControlRequire $d @('mainReadPlaneBits') '15'
        ObserverControlRequire $d @('mode') $modes[$i];ObserverControlRequire $d @('source') $anchor
        ObserverControlRequire $d @('pixels') "$pixels";ObserverControlRequire $d @('admissionTolerance') '0'
        ObserverControlRequire $d @('pointBound') '8'
        $main=ObserverControlNumber $d 'mainExactPlaneBits' 15
        $p=@($phases | Where-Object {$_.phase -ceq "$i"})[0]
        if(-not $RowSource -and ([long]$p.exactPlaneBits -band 15) -ne $main) {throw 'Full-plane and main masks disagree'}
        $rgba=ObserverControlNumber $d 'rgbaBitChangedPixels' $pixels
        $rgb=ObserverControlNumber $d 'rgbBitChangedPixels' $rgba
        $alpha=ObserverControlNumber $d 'alphaBitChangedPixels' $rgba
        if($rgb+$alpha -lt $rgba -or [bool]($main -band 1) -ne ($rgba -eq 0)) {throw 'RT0 counts contradict raw exact mask'}
        $mask=ObserverControlNumber $d 'maskChangedPixels' $rgba
        $outside=ObserverControlNumber $d 'outsideMaskChangedPixels' $rgba
        if($mask+$outside -ne $rgba) {throw 'Fixed-mask counts do not partition changed pixels'}
        foreach($field in @('maximumRGBDelta','maximumAlphaDelta')) {
            $v=0.0;if(-not [double]::TryParse($d[$field],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$v) -or
                [double]::IsNaN($v) -or [double]::IsInfinity($v) -or $v -lt 0 -or ($rgba -eq 0 -and $v -ne 0)) {throw 'Nonfinite/contradictory maximum'}
        }
        $count=ObserverControlNumber $d 'pointCount' 8
        if($count -ne [Math]::Min(8,$rgba)) {throw 'Incomplete bounded point witnesses'}
        $subset=@($points | Where-Object {$_.control -ceq "$i"});if($subset.Count -ne $count) {throw 'Missing/extra point records'}
        $seen=@{};$physical=@{}
        foreach($point in $subset) {
            $index=ObserverControlNumber $point 'point' ($count-1)
            if($seen.ContainsKey($index)) {throw 'Duplicate point'};$seen[$index]=1
            $xy=$point.pixel -split ',';if($xy.Count -ne 2) {throw 'Invalid point coordinate'}
            for($c=0;$c -lt 2;$c++) {if($xy[$c] -notmatch '^\d+$' -or [long]$xy[$c] -ge [long]$extent[$c]) {throw 'Out of bounds point'}}
            if($physical.ContainsKey($point.pixel)) {throw 'Duplicate physical drift point'};$physical[$point.pixel]=1
            $decoded=@{}
            foreach($field in @('originalRGBA','observerRGBA')) {
                $values=$point[$field] -split ',';if($values.Count -ne 4) {throw 'Missing RGBA witness'}
                $decoded[$field]=@();foreach($value in $values) {$v=0.0;if(-not [double]::TryParse($value,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$v) -or
                    [double]::IsNaN($v) -or [double]::IsInfinity($v) -or [single]::IsInfinity([single]$v)) {throw 'Nonfinite RGBA witness'}
                    $decoded[$field]+=[single]$v
                }
            }
            $changed=$false;$rgbDelta=0.0;$alphaDelta=0.0;$originalBits=@()
            for($c=0;$c -lt 4;$c++) {
                $a=$decoded.originalRGBA[$c];$b=$decoded.observerRGBA[$c]
                $bitsA=[BitConverter]::SingleToInt32Bits($a);$bitsB=[BitConverter]::SingleToInt32Bits($b)
                $originalBits+=$bitsA;$changed=$changed -or ($bitsA -ne $bitsB)
                $delta=[Math]::Abs([double]$b-[double]$a)
                if($c -lt 3) {$rgbDelta=[Math]::Max($rgbDelta,$delta)}else {$alphaDelta=$delta}
            }
            if(-not $changed) {throw 'Unchanged drift point'}
            if($originalWitnesses.ContainsKey($point.pixel) -and $originalWitnesses[$point.pixel] -cne ($originalBits -join ',')) {throw 'Original witness rebased between controls'}
            $originalWitnesses[$point.pixel]=$originalBits -join ','
            foreach($field in @('rgbDelta','alphaDelta')) {
                $v=0.0;if(-not [double]::TryParse($point[$field],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$v) -or
                    $v -ne $(if($field -eq 'rgbDelta') {$rgbDelta}else {$alphaDelta})) {throw 'Witness delta not derived from immutable RGBA'}
            }
            if($rgbDelta -gt [double]$d.maximumRGBDelta -or $alphaDelta -gt [double]$d.maximumAlphaDelta -or $point.inGLMask -notin @('0','1')) {throw 'Witness exceeds maxima or has invalid mask'}
            ObserverControlRequire $point @('source') $anchor
        }
        $totalPoints+=$count
    }
    if($points.Count -ne $totalPoints) {throw 'Unknown control point selector'}
    return $Capture
}
if($SelfTest) {
    $fixture=@('NativeWaterNormalFrameObserverControlSummary v1 frame=99 extent=3,5 requested=1 complete=1 controls=3 phaseBound=4 finalRestoreNineExact=1 source=retired-baseline sameCapture=1 originalNotRebased=1 stageBufferReads=0 admissionTolerance=0 admissionUnchanged=1 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0')
    $modes=@('dead-export-early','dead-export-noearly','export-repeat','original-restore')
    for($i=0;$i -lt 4;$i++) {$fixture+="NativeWaterNormalFrameObserverControlPhase v1 frame=99 phase=$i mode=$($modes[$i]) attempted=1 operation=retire hr=0x0 retired=1 retainedResources=1 readable=1 exactPlaneBits=511 exactControl=1 sameCapture=1 stageBufferReads=0 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0"}
    for($i=0;$i -lt 3;$i++) {$fixture+="NativeWaterNormalFrameObserverControlDrift v1 frame=99 control=$i mode=$($modes[$i]) complete=1 mainReadPlaneBits=15 mainExactPlaneBits=15 pixels=15 rgbaBitChangedPixels=0 rgbBitChangedPixels=0 alphaBitChangedPixels=0 maskChangedPixels=0 outsideMaskChangedPixels=0 maximumRGBDelta=0 maximumAlphaDelta=0 pointCount=0 pointBound=8 source=retired-baseline sameCapture=1 stageBufferReads=0 admissionTolerance=0 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0"}
    $null=Check-ObserverControls $fixture '99';$negatives=0
    $literalFixture=@($fixture | ForEach-Object {$_ -replace 'mode=dead-export-early','mode=zero-export-early' -replace 'mode=dead-export-noearly','mode=dead-export-early'})
    $literalFixture[0]+=' controlFamily=literal-export'
    $null=Check-ObserverControls $literalFixture '99'
    $rowFixture=@($literalFixture | ForEach-Object {$_.Replace('NativeWaterNormalFrameObserverControl','NativeWaterNormalFrameRowObserverControl').Replace('source=retired-baseline','source=retired-color19')})
    for($i=1;$i -le 4;$i++) {$rowFixture[$i]+=' nineComparison=retired-baseline mainComparison=retired-color19'}
    $rowFixture[4]=$rowFixture[4].Replace('mainComparison=retired-color19','mainComparison=retired-baseline')
    # Ordinary nine-plane comparison remains ORIGINAL; ROW main4 may be exact
    # without matching ORIGINAL. Never manufacture low-bit equality here.
    $rowFixture[1]=$rowFixture[1].Replace('exactPlaneBits=511','exactPlaneBits=8').Replace('exactControl=1','exactControl=0')
    $null=Check-ObserverControls $rowFixture '99' $true
    $independentFixture=$rowFixture.Clone()
    $independentFixture[0]+=' executionGate=retired-color19-restored-original regularRowAttempted=0'
    $safe='attempted=1 hr=0x0 retired=1 retainedResources=1 readable=1'
    $independentFixture+="NativeWaterNormalFrameSplitPhase v1 frame=99 phase=19 $safe exactPlaneBits=8"
    $independentFixture+="NativeWaterNormalFrameRefractionPhase v1 frame=99 phase=0 $safe exactPlaneBits=350"
    $independentFixture+="NativeWaterNormalFrameRefractionPhase v1 frame=99 phase=2 $safe exactPlaneBits=511"
    $independentFixture+="NativeWaterNormalFrameObserverControlPhase v1 frame=99 phase=3 $safe exactPlaneBits=511"
    $independentFixture+='NativeWaterNormalFrameRefractionSummary v1 frame=99 originalMainPlaneBits=14 rowMainPlaneBits=0 bufferReadPhaseBits=0 refractionAccepted=0'
    $independentFixture+='NativeWaterNormalFrameRefractionPhase v1 frame=99 phase=1 attempted=0 operation=not-attempted hr=0x8000ffff retired=0 retainedResources=0 readable=0 exactPlaneBits=0'
    $null=Check-ObserverControls $independentFixture '99' $true $true
    foreach($edit in @(@(0,'executionGate=retired-color19-restored-original','executionGate=regular-row-retired'),
        @(0,'regularRowAttempted=0','regularRowAttempted=1'),@(8,'retired=1','retired=0'),@(9,'readable=1','readable=0'),
        @(10,'exactPlaneBits=511','exactPlaneBits=510'),@(11,'exactPlaneBits=511','exactPlaneBits=510'),
        @(12,'bufferReadPhaseBits=0','bufferReadPhaseBits=1'),@(12,'refractionAccepted=0','refractionAccepted=1'),
        @(12,'rowMainPlaneBits=0','rowMainPlaneBits=15'),@(13,'attempted=0','attempted=1'))) {
        $bad=$independentFixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {$null=Check-ObserverControls $bad '99' $true $true}catch {$failed=$true};if(!$failed) {throw 'Malformed independent ROW prerequisites accepted'};++$negatives
    }
    foreach($bad in @(@($independentFixture+$independentFixture[8]),@($independentFixture[0..12]),
        @($independentFixture+'NativeWaterNormalFrameRefractionPlane v1 frame=99 plane=0'))) {
        $failed=$false;try {$null=Check-ObserverControls $bad '99' $true $true}catch {$failed=$true}
        if(!$failed) {throw 'Missing/duplicate/leaking independent ROW prerequisites accepted'};++$negatives
    }
    foreach($edit in @(@(0,'source=retired-color19','source=retired-baseline'),@(1,'mainComparison=retired-color19','mainComparison=retired-baseline'),
        @(1,'nineComparison=retired-baseline','nineComparison=retired-color19'),@(0,'stageBufferReads=0','stageBufferReads=1'),
        @(4,'exactPlaneBits=511','exactPlaneBits=8'),@(5,'mainReadPlaneBits=15','mainReadPlaneBits=14'),
        @(5,'source=retired-color19','source=retired-baseline'),@(0,'originalNotRebased=1','originalNotRebased=0'))) {
        $bad=$rowFixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {$null=Check-ObserverControls $bad '99' $true}catch {$failed=$true};if(!$failed) {throw 'Malformed ROW controls accepted'};++$negatives
    }
    foreach($edit in @(@(0,'controlFamily=literal-export','controlFamily=unknown'),@(1,'mode=zero-export-early','mode=export-repeat'),
        @(2,'mode=dead-export-early','mode=zero-export-early'),@(0,'stageBufferReads=0','stageBufferReads=1'))) {
        $bad=$literalFixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {$null=Check-ObserverControls $bad '99'}catch {$failed=$true};if(!$failed) {throw 'Malformed literal controls accepted'};++$negatives
    }
    foreach($edit in @(@(0,'complete=1','complete=0'),@(0,'stageBufferReads=0','stageBufferReads=1'),@(0,'originalNotRebased=1','originalNotRebased=0'),
        @(0,'submitted=0','submitted=1'),@(0,'uncertain=0','uncertain=1'),@(0,'admissionTolerance=0','admissionTolerance=.002'),
        @(0,'productionAccepted=0','productionAccepted=1'),@(0,'parityCertified=0','parityCertified=1'),@(0,'extent=3,5','extent=4097,5'),
        @(1,'retired=1','retired=0'),@(1,'readable=1','readable=0'),@(1,'retainedResources=1','retainedResources=0'),@(1,'hr=0x0','hr=0x80004005'),
        @(4,'exactPlaneBits=511','exactPlaneBits=510'),@(5,'mainReadPlaneBits=15','mainReadPlaneBits=14'),@(5,'mainExactPlaneBits=15','mainExactPlaneBits=14'),
        @(5,'pixels=15','pixels=14'),@(5,'rgbaBitChangedPixels=0','rgbaBitChangedPixels=1'),@(5,'maximumRGBDelta=0','maximumRGBDelta=NaN'),
        @(5,'pointCount=0','pointCount=1'))) {
        $bad=$fixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {$null=Check-ObserverControls $bad '99'}catch {$failed=$true};if(-not $failed) {throw 'Malformed control receipt accepted'};$negatives++
    }
    foreach($bad in @(@($fixture[0..6]),@($fixture+$fixture[1]),@($fixture+$fixture[0]))) {
        $failed=$false;try {$null=Check-ObserverControls $bad '99'}catch {$failed=$true};if(-not $failed) {throw 'Incomplete/duplicate controls accepted'};$negatives++
    }
    $rejected=$fixture.Clone();$rejected[3]=$rejected[3].Replace('exactPlaneBits=511','exactPlaneBits=510').Replace('exactControl=1','exactControl=0')
    $rejected[7]=$rejected[7].Replace('mainExactPlaneBits=15','mainExactPlaneBits=14').Replace('rgbaBitChangedPixels=0','rgbaBitChangedPixels=1').Replace('rgbBitChangedPixels=0','rgbBitChangedPixels=1').Replace('maskChangedPixels=0','maskChangedPixels=1').Replace('maximumRGBDelta=0','maximumRGBDelta=1').Replace('pointCount=0','pointCount=1')
    $rejected+='NativeWaterNormalFrameObserverControlPoint v1 frame=99 control=2 point=0 pixel=1,2 originalRGBA=0,0,0,1 observerRGBA=1,0,0,1 rgbDelta=1 alphaDelta=0 inGLMask=1 source=retired-baseline sameCapture=1 stageBufferReads=0 admissionUnchanged=1 diagnosticOnly=1 productionAccepted=0'
    $null=Check-ObserverControls $rejected '99'
    foreach($edit in @(@(8,'pixel=1,2','pixel=3,2'),@(8,'point=0','point=1'),@(8,'originalRGBA=0,0,0,1','originalRGBA=NaN,0,0,1'),@(3,'stageBufferReads=0','stageBufferReads=1'),
        @(8,'rgbDelta=1','rgbDelta=.5'),@(8,'observerRGBA=1,0,0,1','observerRGBA=0,0,0,1'),@(8,'inGLMask=1','inGLMask=2'))) {
        $bad=$rejected.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {$null=Check-ObserverControls $bad '99'}catch {$failed=$true};if(-not $failed) {throw 'Malformed rejected-control witness accepted'};$negatives++
    }
    $gpuFixture=@()
    foreach($f in @(4,8,9,10)) {
        $size=if($f -lt 9) {'16x16'}else {'16x17'}
        $gpuFixture+="[INFO] Native observer compile controls fixture=$f extent=$size controls=3 mainFourExact=1 complete=1 stageBufferReads=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
        $gpuFixture+="[INFO] Native observer compile rejection fixture=$f extent=$size artificialDrift=1 originalMainBits=14 deadEarlyMainBits=15 deadNoEarlyMainBits=15 repeatMainBits=14 complete=1 stageBufferReads=0 rowAttempted=0 refractionAccepted=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
        $gpuFixture+="[INFO] Native observer literal controls fixture=$f extent=$size controls=3 mainFourExact=1 complete=1 stageBufferReads=0 literalPublishRejectedBeforeAndAfter=1 stageOracleUnchanged=1 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
        $gpuFixture+="[INFO] Native observer literal rejection fixture=$f extent=$size artificialDrift=1 originalMainBits=14 control0MainBits=15 control1MainBits=15 zeroExportMainBits=15 deadEarlyMainBits=15 repeatMainBits=14 complete=1 stageBufferReads=0 rowAttempted=0 refractionAccepted=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
    }
    $gpuFixture+='[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors'
    Check-ObserverControlGpu $gpuFixture
    $rowGpuFixture=$gpuFixture.Clone()
    foreach($f in @(4,8,9,10)) {
        $size=if($f -lt 9) {'16x16'}else {'16x17'}
        $rowGpuFixture+="[INFO] Native observer row controls fixture=$f extent=$size controls=3 mainFourExact=1 complete=1 source=retired-color19 stageBufferReads=0 publishRejectedBeforeAndAfter=1 stageOracleUnchanged=1 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
        $rowGpuFixture+="[INFO] Native observer row rejection fixture=$f extent=$size artificialDrift=1 originalMainBits=15 rowMainBits=14 zeroExportMainBits=15 deadEarlyMainBits=15 repeatMainBits=14 complete=1 source=retired-color19 stageBufferReads=0 regularBufferReadPhaseBits=1 rowAttempted=1 refractionAccepted=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
    }
    Check-ObserverControlGpu $rowGpuFixture $true
    $independentGpuFixture=$rowGpuFixture.Clone()
    foreach($f in @(4,8,9,10)) {
        $size=if($f -lt 9) {'16x16'}else {'16x17'}
        $independentGpuFixture+="[INFO] Native observer independent row rejection fixture=$f extent=$size originalMainBits=14 regularRowAttempted=0 regularBufferReadPhaseBits=0 supplementalRowRequested=1 controls=3 complete=1 zeroExportMainBits=15 deadEarlyMainBits=15 repeatMainBits=14 source=retired-color19 stageBufferReads=0 refractionAccepted=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0"
    }
    Check-ObserverControlGpu $independentGpuFixture $true $true
    foreach($replacement in @('source=retired-baseline','regularRowAttempted=1','regularBufferReadPhaseBits=1','stageBufferReads=1','refractionAccepted=1',
        'restoreNineExact=0','complete=0','zeroExportMainBits=14','repeatMainBits=15','fixture=8')) {
        $bad=$independentGpuFixture.Clone();$at=$rowGpuFixture.Count
        $key=$replacement.Split('=')[0];$bad[$at]=$bad[$at] -replace "$key=\S+",$replacement;$failed=$false
        try {Check-ObserverControlGpu $bad $true $true}catch {$failed=$true};if(!$failed) {throw 'Malformed independent ROW GPU receipt accepted'};++$negatives
    }
    $failed=$false;try {Check-ObserverControlGpu $rowGpuFixture $true $true}catch {$failed=$true}
    if(!$failed) {throw 'Missing required independent ROW suite accepted'};++$negatives
    $failed=$false;try {Check-ObserverControlGpu $gpuFixture $true}catch {$failed=$true}
    if(!$failed) {throw 'Missing required ROW suite accepted'};++$negatives
    foreach($replacement in @('source=retired-baseline','originalMainBits=14','regularBufferReadPhaseBits=3','repeatMainBits=15','refractionAccepted=1','restoreNineExact=0','stageBufferReads=1')) {
        $bad=$rowGpuFixture.Clone();$at=$gpuFixture.Count+1
        $key=$replacement.Split('=')[0];$bad[$at]=$bad[$at] -replace "$key=\S+",$replacement;$failed=$false
        try {Check-ObserverControlGpu $bad}catch {$failed=$true};if(!$failed) {throw 'Malformed ROW rejection receipt accepted'};++$negatives
    }
    foreach($edit in @(@(0,'fixture=4','fixture=8'),@(0,'mainFourExact=1','mainFourExact=0'),@(1,'originalMainBits=14','originalMainBits=15'),
        @(1,'repeatMainBits=14','repeatMainBits=15'),@(1,'deadEarlyMainBits=15','deadEarlyMainBits=14'),@(1,'stageBufferReads=0','stageBufferReads=1'),
        @(1,'rowAttempted=0','rowAttempted=1'),@(1,'refractionAccepted=0','refractionAccepted=1'),@(1,'restoreNineExact=1','restoreNineExact=0'))) {
        $bad=$gpuFixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {Check-ObserverControlGpu $bad}catch {$failed=$true};if(-not $failed) {throw 'Malformed GPU control receipt accepted'};$negatives++
    }
    foreach($edit in @(@(2,'literalPublishRejectedBeforeAndAfter=1','literalPublishRejectedBeforeAndAfter=0'),@(2,'stageOracleUnchanged=1','stageOracleUnchanged=0'),
        @(2,'fixture=4','fixture=8'),@(3,'zeroExportMainBits=15','zeroExportMainBits=14'),@(3,'control1MainBits=15','control1MainBits=14'),
        @(3,'rowAttempted=0','rowAttempted=1'),@(3,'stageBufferReads=0','stageBufferReads=1'),@(3,'repeatMainBits=14','repeatMainBits=15'))) {
        $bad=$gpuFixture.Clone();$bad[$edit[0]]=$bad[$edit[0]].Replace($edit[1],$edit[2]);$failed=$false
        try {Check-ObserverControlGpu $bad}catch {$failed=$true};if(!$failed) {throw 'Malformed literal GPU control receipt accepted'};++$negatives
    }
    Write-Output "PASS observerCompileControlParserSelfTest=1 rejectedMutations=$negatives rejectedDriftObservationAllowed=1 productionAccepted=0"
}
if($LogPath) {
    $lines=@(Get-Content -LiteralPath $LogPath)
    if($Gpu) {
        Check-ObserverControlGpu $lines ([bool]$Row) ([bool]$IndependentRow)
        $literalFixtures=@($lines | Where-Object {$_ -match '^\[INFO\] Native observer literal controls '}).Count
        $rowFixtures=@($lines | Where-Object {$_ -match '^\[INFO\] Native observer row controls '}).Count
        $independentFixtures=@($lines | Where-Object {$_ -match '^\[INFO\] Native observer independent row rejection '}).Count
        Write-Output "PASS observerCompileControlsGpuLog=1 fixtures=4 positiveControls=12 rejectedControls=12 literalFixtures=$literalFixtures rowFixtures=$rowFixtures independentRowFixtures=$independentFixtures supplementalStageBufferReads=0 originalRejectionSkipsRegularRow=1 restoreNineExact=1 actualFrameReplay=0 productionAccepted=0"
    }else {
        $capture=Check-ObserverControls $lines $Frame ([bool]$Row) ([bool]$IndependentRow)
        Write-Output "PASS observerCompileControlsLog=1 frame=$capture rowSource=$([int][bool]$Row) controls=3 finalRestoreNineExact=1 admissionUnchanged=1 causeProven=0 productionAccepted=0"
    }
}elseif(-not $SelfTest) {throw 'Provide LogPath or SelfTest'}
