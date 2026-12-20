# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[long]$Frame=-1,[switch]$Gpu,[switch]$SelfTest)
$ErrorActionPreference='Stop'
function Fields([string]$Line) {
    $result=@{}
    foreach($word in ($Line -split ' ')){if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
        if($result.ContainsKey($Matches[1])){throw 'Duplicate field.'};$result[$Matches[1]]=$Matches[2]
    }}
    return $result
}
function Require([hashtable]$Fields,[string[]]$Names,[string]$Value) {
    foreach($name in $Names){if($Fields[$name] -cne $Value){throw "Missing/rejected: $name"}}
}
function Tuple([string]$Value,[int]$Count) {
    $parts=@($Value -split ',');if($parts.Count -ne $Count){throw 'Invalid tuple.'};$numbers=@()
    foreach($part in $parts) {
        $n=0.0
        if(-not [double]::TryParse($part,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$n) -or
            [double]::IsNaN($n) -or [double]::IsInfinity($n) -or [single]::IsInfinity([single]$n)){throw 'Nonfinite tuple.'}
        $numbers+=$n
    }
    return $numbers
}
function BitsEqual([double[]]$A,[double[]]$B) {
    if($A.Count -ne $B.Count){throw 'Tuple size mismatch.'}
    for($c=0;$c -lt $A.Count;$c++) {
        if([BitConverter]::SingleToInt32Bits([single]$A[$c]) -ne [BitConverter]::SingleToInt32Bits([single]$B[$c])){return $false}
    }
    return $true
}
function Rows([string[]]$Lines,[string]$Tag,[long]$Selected) {
    return @($Lines | Where-Object {$_.Contains("NativeWaterNormalFrame$Tag v1 ")} |
        ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
}
function Check-Refraction([string[]]$Lines,[long]$Selected) {
    $summaries=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameRefractionSummary v1 ')} | ForEach-Object {Fields $_})
    if(-not $summaries.Count){throw 'Missing summary.'}
    if($Selected -lt 0){$Selected=[long]$summaries[-1].frame}
    $summaries=@($summaries | Where-Object {$_.frame -ceq "$Selected"})
    if($summaries.Count -ne 1){throw 'Missing/duplicate selected summary.'};$s=$summaries[0]
    Require $s @('requested','refractionAccepted','opticsAccepted','finalRestoreNineExact','sameCapture','originalNotRebased','fixedSameCaptureMask','diagnosticOnly') '1'
    Require $s @('submitted','uncertain','productionAccepted','parityCertified') '0'
    Require $s @('originalMainPlaneBits','rowMainPlaneBits') '15'
    Require $s @('pointBound') '7';Require $s @('planeBound') '5'
    Require $s @('phaseBound','additionalGpuPasses') '3'
    Require $s @('originalSource') 'retired-baseline';Require $s @('rowSource') 'retired-color19'
    Require $s @('threshold') '.002';Require $s @('guardThreshold') '.05'
    if($s.extent -notmatch '^(\d+),(\d+)$'){throw 'Invalid extent.'}
    $width=[long]$Matches[1];$height=[long]$Matches[2]
    if($width -le 0 -or $height -le 0 -or $width -gt 4096 -or $height -gt 4096 -or $width*$height -gt 4194304){throw 'Extent bound.'}
    if($s.count -notmatch '^\d+$' -or [int]$s.count -lt 2 -or [int]$s.count -gt 7){throw 'Point bound.'}
    $phases=@(Rows $Lines 'RefractionPhase' $Selected);$seen=@{}
    if($phases.Count -ne 3){throw 'Three phases required.'}
    foreach($p in $phases) {
        if($p.phase -notmatch '^[0-2]$' -or $seen.ContainsKey($p.phase)){throw 'Invalid/duplicate phase.'};$seen[$p.phase]=1
        Require $p @('attempted','retired','retainedResources','readable','diagnosticOnly') '1'
        Require $p @('hr') '0x0';Require $p @('productionAccepted') '0'
        if($p.exactPlaneBits -notmatch '^\d+$' -or [int]$p.exactPlaneBits -gt 511 -or -not ([int]$p.exactPlaneBits -band 8)){throw 'Depth/read phase rejected.'}
        if($p.phase -eq '2'){Require $p @('exactPlaneBits') '511';Require $p @('exactControl') '1'}
    }
    $points=@(Rows $Lines 'RefractionPoint' $Selected);$planes=@(Rows $Lines 'RefractionPlane' $Selected)
    $owners=@(Rows $Lines 'WitnessOwner' $Selected);$seen=@{}
    if($points.Count -ne [int]$s.count -or $planes.Count -ne [int]$s.count*5 -or $owners.Count -ne [int]$s.count){throw 'Incomplete/duplicate stages.'}
    $names=@('reference-clamped-warp','pre-post-guard-uv','reference-warp-depth-z','water-z-fade-mask-guard','red-blue-dispersion-uv')
    foreach($p in $points) {
        if($p.point -notmatch '^\d+$' -or [int]$p.point -ge [int]$s.count -or $seen.ContainsKey($p.point)){throw 'Invalid/duplicate point.'};$seen[$p.point]=1
        Require $p @('accepted','colorsAnchored','diagnosticOnly') '1';Require $p @('readPlaneBits') '31';Require $p @('productionAccepted') '0'
        $owner=@($owners | Where-Object {$_.point -ceq $p.point})
        if($owner.Count -ne 1 -or $p.pixel -cne $owner[0].pixel -or $p.role -cne $owner[0].role -or $p.rank -cne $owner[0].rank){throw 'Owner/role/point mismatch.'}
        if($p.pixel -notmatch '^(\d+),(\d+)$' -or [long]$Matches[1] -ge $width -or [long]$Matches[2] -ge $height){throw 'Pixel outside extent.'}
        $selectedPlanes=@($planes | Where-Object {$_.point -ceq $p.point});$planeSeen=@{};$allExact=$true;$a=@{};$b=@{}
        foreach($t in $selectedPlanes) {
            if($t.plane -notmatch '^[0-4]$' -or $planeSeen.ContainsKey($t.plane)){throw 'Invalid/duplicate plane.'};$planeSeen[$t.plane]=1
            Require $t @('sameCapture','readOnly','diagnosticOnly') '1';Require $t @('productionAccepted') '0'
            Require $t @('semantic') $names[[int]$t.plane]
            $a[[int]$t.plane]=@(Tuple $t.original 4);$b[[int]$t.plane]=@(Tuple $t.candidate 4)
            $exact=BitsEqual $a[[int]$t.plane] $b[[int]$t.plane];$allExact=$allExact -and $exact
            if($t.exact -cne "$([int]$exact)"){throw 'False stage identity.'}
            if($height%2 -eq 0 -and -not $exact){throw 'Even stage changed.'}
        }
        if($planeSeen.Count -ne 5 -or $p.stagesExact -cne "$([int]$allExact)"){throw 'Missing stage/false aggregate identity.'}
        if(-not (BitsEqual $a[0][0..1] $b[0][0..1]) -or -not (BitsEqual $a[2][0..1] $b[2][0..1]) -or
            -not (BitsEqual $a[3][0..2] $b[3][0..2])){throw 'Reference/waterZ/fade/mask changed.'}
        foreach($stages in @($a,$b)) {
            $d=$stages[2];$g=$stages[3]
            if($d[0] -lt 0 -or $d[0] -gt 1 -or $d[2] -lt 0 -or $d[2] -gt 1 -or
                $g[1] -lt 0 -or $g[1] -gt 1 -or $g[2] -lt 0 -or $g[2] -gt 1 -or $g[3] -notin @(1,2)){throw 'Invalid depth/fade/mask/guard.'}
            $selectedUv=if($g[3] -eq 2){$stages[0][0..1]}else{$stages[1][0..1]}
            if(-not (BitsEqual $selectedUv $stages[1][2..3])){throw 'Post-guard UV does not match selected branch.'}
        }
    }
    return $Selected
}
if($SelfTest) {
    $fixture=@('NativeWaterNormalFrameRefractionSummary v1 frame=7 extent=3,3 requested=1 refractionAccepted=1 opticsAccepted=1 count=2 pointBound=7 planeBound=5 phaseBound=3 additionalGpuPasses=3 originalMainPlaneBits=15 rowMainPlaneBits=15 finalRestoreNineExact=1 originalSource=retired-baseline rowSource=retired-color19 sameCapture=1 originalNotRebased=1 fixedSameCaptureMask=1 threshold=.002 guardThreshold=.05 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0')
    for($p=0;$p -lt 3;$p++) {
        $bits=if($p -eq 2){511}else{8};$exact=if($p -eq 2){1}else{0}
        $fixture+="NativeWaterNormalFrameRefractionPhase v1 frame=7 phase=$p attempted=1 operation=retire hr=0x0 retired=1 retainedResources=1 readable=1 exactPlaneBits=$bits exactControl=$exact diagnosticOnly=1 productionAccepted=0"
    }
    $names=@('reference-clamped-warp','pre-post-guard-uv','reference-warp-depth-z','water-z-fade-mask-guard','red-blue-dispersion-uv')
    $values=@('0.2,0.3,0.21,0.31','0.21,0.31,0.21,0.31','0.5,3,0.55,1','1,1,1,1','0.2108,0.3108,0.2092,0.3092')
    for($p=0;$p -lt 2;$p++) {
        $role=if($p -eq 0){'residual-maximum'}else{'original-maximum'}
        $fixture+="NativeWaterNormalFrameWitnessOwner v1 frame=7 point=$p role=$role rank=0 pixel=0,0"
        $fixture+="NativeWaterNormalFrameRefractionPoint v1 frame=7 point=$p role=$role rank=0 pixel=0,0 accepted=1 colorsAnchored=1 readPlaneBits=31 stagesExact=1 diagnosticOnly=1 productionAccepted=0"
        for($t=0;$t -lt 5;$t++){$fixture+="NativeWaterNormalFrameRefractionPlane v1 frame=7 point=$p plane=$t semantic=$($names[$t]) original=$($values[$t]) candidate=$($values[$t]) exact=1 sameCapture=1 readOnly=1 diagnosticOnly=1 productionAccepted=0"}
    }
    $null=Check-Refraction $fixture 7;$negative=0
    $switched=$fixture.Clone();$switched[5]=$switched[5].Replace('stagesExact=1','stagesExact=0')
    $switched[7]=$switched[7].Replace('candidate=0.21,0.31,0.21,0.31','candidate=0.21,0.31,0.2,0.3').Replace('exact=1','exact=0')
    $switched[8]=$switched[8].Replace('candidate=0.5,3,0.55,1','candidate=0.5,3,0.55,2').Replace('exact=1','exact=0')
    $switched[9]=$switched[9].Replace('candidate=1,1,1,1','candidate=1,1,1,2').Replace('exact=1','exact=0')
    $switched[10]=$switched[10].Replace('candidate=0.2108,0.3108,0.2092,0.3092','candidate=0.2,0.3,0.2,0.3').Replace('exact=1','exact=0')
    $null=Check-Refraction $switched 7 # Legal odd branch switch is observation, not automatically a rejected read.
    $switched=$fixture.Clone();$switched[5]=$switched[5].Replace('stagesExact=1','stagesExact=0')
    $switched[7]=$switched[7].Replace('candidate=0.21,0.31,0.21,0.31','candidate=0.21,0.31,0.2,0.3').Replace('exact=1','exact=0')
    $switched[8]=$switched[8].Replace('candidate=0.5,3,0.55,1','candidate=0.5,3,0.55,2').Replace('exact=1','exact=0')
    $switched[9]=$switched[9].Replace('candidate=1,1,1,1','candidate=1,1,1,2').Replace('exact=1','exact=0')
    $switched[10]=$switched[10].Replace('candidate=0.2108,0.3108,0.2092,0.3092','candidate=0.2,0.3,0.2,0.3').Replace('exact=1','exact=0')
    $null=Check-Refraction $switched 7 # Legal odd branch switch is observation, not automatically a rejected read.
    foreach($change in @(@(0,'refractionAccepted=1','refractionAccepted=0'),@(0,'rowSource=retired-color19','rowSource=sampler24'),
        @(0,'additionalGpuPasses=3','additionalGpuPasses=0'),@(0,'count=2','count=8'),@(0,'originalMainPlaneBits=15','originalMainPlaneBits=14'),
        @(0,'rowMainPlaneBits=15','rowMainPlaneBits=8'),@(0,'guardThreshold=.05','guardThreshold=.1'),@(0,'finalRestoreNineExact=1','finalRestoreNineExact=0'),
        @(5,'readPlaneBits=31','readPlaneBits=30'),@(5,'colorsAnchored=1','colorsAnchored=0'),@(5,'pixel=0,0','pixel=1,0'),
        @(6,'candidate=0.2,0.3,0.21,0.31','candidate=NaN,0.3,0.21,0.31'),@(6,'plane=0','plane=1'),
        @(6,'semantic=reference-clamped-warp','semantic=wave'),@(6,'exact=1','exact=0'),@(6,'readOnly=1','readOnly=0'),
        @(8,'candidate=0.5,3,0.55,1','candidate=0.5,3,2,1'),@(8,'candidate=0.5,3,0.55,1','candidate=0.6,3,0.55,1'),
        @(9,'candidate=1,1,1,1','candidate=1,1,1,0'),@(9,'candidate=1,1,1,1','candidate=1,0.5,1,1'),
        @(7,'candidate=0.21,0.31,0.21,0.31','candidate=0.21,0.31,0.7,0.31'))) {
        $bad=$fixture.Clone();$at=[int]$change[0];$bad[$at]=$bad[$at].Replace($change[1],$change[2]);$rejected=$false
        try{$null=Check-Refraction $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Broken refraction evidence accepted.'};$negative++
    }
    for($p=0;$p -lt 3;$p++) {foreach($field in @('retired','retainedResources','readable')) {
        $bad=$fixture.Clone();$bad[$p+1]=$bad[$p+1].Replace("$field=1","$field=0");$rejected=$false
        try{$null=Check-Refraction $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Failed phase accepted.'};$negative++
    }}
    for($plane=0;$plane -lt 5;$plane++) {
        $bad=@($fixture | Where-Object {$_ -notmatch "RefractionPlane v1 frame=7 point=0 plane=$plane "});$rejected=$false
        try{$null=Check-Refraction $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Missing stage accepted.'};$negative++
    }
    $even=@($fixture | ForEach-Object {$_.Replace('extent=3,3','extent=3,2')});$null=Check-Refraction $even 7
    $even[10]=$even[10].Replace('candidate=0.2108,0.3108,0.2092,0.3092','candidate=0.211,0.3108,0.2092,0.3092').Replace('exact=1','exact=0')
    $even[5]=$even[5].Replace('stagesExact=1','stagesExact=0');$rejected=$false
    try{$null=Check-Refraction $even 7}catch{$rejected=$true};if(-not $rejected){throw 'Even change accepted.'};$negative++
    Write-Output "PASS refractionParserSelfTest=1 rejectedMutations=$negative syntheticOnly=1 productionAccepted=0"
}
if($LogPath) {
    $lines=Get-Content -LiteralPath $LogPath
    if($Gpu) {
        $rows=@($lines | Where-Object {$_ -match '^\[INFO\] Native normal frame refraction fixture='} | ForEach-Object {Fields $_})
        if($rows.Count -ne 4){throw 'Four independent GPU fixtures required.'};$seen=@{}
        foreach($s in $rows) {
            if($s.fixture -notin @('4','8','9','10') -or $seen.ContainsKey($s.fixture)){throw 'Invalid/duplicate GPU fixture.'};$seen[$s.fixture]=1
            Require $s @('originalMainPlaneBits','rowMainPlaneBits') '15'
            Require $s @('independentStageOracleExact','refractionAccepted','restoreNineExact') '1'
            Require $s @('phases','additionalGpuPasses') '3';Require $s @('planes') '5';Require $s @('guardThreshold') '.05'
            Require $s @('submitted','uncertain','productionAccepted') '0'
            $even=if($s.fixture -in @('4','8')){'1'}else{'0'};Require $s @('evenHeight','evenStageIdentity') $even
            if($s.count -notmatch '^\d+$' -or [int]$s.count -lt 2 -or [int]$s.count -gt 7){throw 'GPU point bound.'}
        }
        & "$PSScriptRoot/firedodo_water_normal_frame_optics_log_test.ps1" -Gpu -LogPath $LogPath
        Write-Output 'PASS refractionGpuLog=1 independentFixtures=4 additionalGpuPasses=3 productionAccepted=0'
    }else {
        $selected=Check-Refraction $lines $Frame
        & "$PSScriptRoot/firedodo_water_normal_frame_optics_log_test.ps1" -LogPath $LogPath -Frame $selected
        $request=@(Rows $lines 'Request' $selected)
        if($request.Count -ne 1){throw 'Missing/duplicate request.'};Require $request[0] @('refractionPhaseBound','refractionAdditionalGpuPasses') '3'
        $r=@(Rows $lines 'RefractionSummary' $selected);$o=@(Rows $lines 'OpticsSummary' $selected)
        if($o.Count -ne 1 -or $r[0].extent -cne $o[0].extent -or $r[0].count -cne $o[0].count){throw 'Refraction/optics capture mismatch.'}
        Write-Output "PASS refractionLiveLog=1 frame=$selected additionalGpuPasses=3 productionAccepted=0"
    }
}elseif(-not $SelfTest){throw 'Provide LogPath or SelfTest.'}
