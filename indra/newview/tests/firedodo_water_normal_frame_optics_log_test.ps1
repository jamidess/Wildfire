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
    $parts=@($Value -split ',');if($parts.Count -ne $Count){throw 'Invalid tuple.'}
    $numbers=@()
    foreach($part in $parts) {
        $n=0.0
        if(-not [double]::TryParse($part,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$n) -or
            [double]::IsNaN($n) -or [double]::IsInfinity($n)){throw 'Nonfinite tuple.'}
        $numbers+=$n
    }
    return $numbers
}
function FloatBitsEqual([double[]]$A,[double[]]$B) {
    for($c=0;$c -lt $A.Count;$c++) {
        if([single]::IsInfinity([single]$A[$c]) -or [single]::IsInfinity([single]$B[$c])){throw 'Not finite float32.'}
        if([BitConverter]::SingleToInt32Bits([single]$A[$c]) -ne [BitConverter]::SingleToInt32Bits([single]$B[$c])){return $false}
    }
    return $true
}
function Check-Optics([string[]]$Lines,[long]$Selected) {
    $summaries=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameOpticsSummary v1 ')} | ForEach-Object {Fields $_})
    if(-not $summaries.Count){throw 'Missing optics summary.'}
    if($Selected -lt 0){$Selected=[long]$summaries[-1].frame}
    $summaries=@($summaries | Where-Object {$_.frame -ceq "$Selected"})
    if($summaries.Count -ne 1){throw 'Missing/duplicate selected summary.'};$s=$summaries[0]
    Require $s @('requested','opticsAccepted','witnessesAccepted','finalRestoreNineExact','sameCapture',
        'originalNotRebased','fixedSameCaptureMask','diagnosticOnly') '1'
    Require $s @('additionalGpuPasses','submitted','uncertain','productionAccepted','parityCertified') '0'
    Require $s @('pointBound') '7';Require $s @('planeBound') '5';Require $s @('candidatePhase') '19'
    Require $s @('originalSource') 'retired-baseline';Require $s @('threshold') '.002'
    if($s.extent -notmatch '^(\d+),(\d+)$'){throw 'Invalid extent.'}
    $width=[long]$Matches[1];$height=[long]$Matches[2]
    if($width -le 0 -or $height -le 0 -or $width -gt 4096 -or $height -gt 4096 -or $width*$height -gt 4194304){throw 'Extent bound.'}
    if($s.count -notmatch '^\d+$' -or [int]$s.count -lt 2 -or [int]$s.count -gt 7){throw 'Point bound.'}
    $points=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameOpticsPoint v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    $planes=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameOpticsPlane v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    $compositions=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameOpticsComposition v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    $owners=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameWitnessOwner v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    $splitPoints=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameSplitPoint v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected" -and $_.policy -ceq 'row'})
    if($points.Count -ne [int]$s.count -or $planes.Count -ne [int]$s.count*5 -or $compositions.Count -ne [int]$s.count -or $owners.Count -ne [int]$s.count){throw 'Incomplete/duplicate optics evidence.'}
    $semantics=@('refraction-fade','direct-fresnel','reflection-radiance','unshadowed-direct-shadow','direct-normal-highlight')
    $seen=@{}
    foreach($p in $points) {
        if($p.point -notmatch '^\d+$' -or [int]$p.point -ge [int]$s.count -or $seen.ContainsKey($p.point)){throw 'Invalid point.'};$seen[$p.point]=1
        Require $p @('accepted','colorsAnchored','diagnosticOnly') '1';Require $p @('readPlaneBits') '31';Require $p @('productionAccepted') '0'
        $owner=@($owners | Where-Object {$_.point -ceq $p.point})
        if($owner.Count -ne 1 -or $p.pixel -cne $owner[0].pixel -or $p.role -cne $owner[0].role -or $p.rank -cne $owner[0].rank){throw 'Witness owner/point mismatch.'}
        if($height%2 -eq 0){Require $p @('termsExact') '1'}
        elseif($p.termsExact -notin @('0','1')){throw 'Missing term identity.'}
        $selectedPlanes=@($planes | Where-Object {$_.point -ceq $p.point});$planeSeen=@{};$allExact=$true
        if($selectedPlanes.Count -ne 5){throw 'Five planes per point required.'}
        foreach($t in $selectedPlanes) {
            if($t.plane -notmatch '^[0-4]$' -or $planeSeen.ContainsKey($t.plane)){throw 'Invalid/duplicate plane.'};$planeSeen[$t.plane]=1
            Require $t @('sameCapture','readOnly','diagnosticOnly') '1';Require $t @('productionAccepted') '0'
            Require $t @('semantic') $semantics[[int]$t.plane]
            $a=Tuple $t.original 4;$b=Tuple $t.candidate 4;$equal=FloatBitsEqual $a $b
            if($t.exact -cne "$([int]$equal)"){throw 'False plane identity.'};$allExact=$allExact -and $equal
            if($height%2 -eq 0 -and -not $equal){throw 'Even optics term changed.'}
            if($t.plane -in @('0','1','3')) {
                if($a[3] -lt 0 -or $a[3] -gt 1 -or $b[3] -lt 0 -or $b[3] -gt 1){throw 'Fade/Fresnel/shadow outside range.'}
            }
            if($t.plane -ceq '0' -and -not (FloatBitsEqual @($a[3]) @($b[3]))){throw 'Shoreline fade changed.'}
            if($t.plane -ceq '2' -and ($a[3] -lt 0 -or $b[3] -lt 0)){throw 'Invalid radiance factor.'}
        }
        if($p.termsExact -cne "$([int]$allExact)"){throw 'False five-plane identity.'}
        $composition=@($compositions | Where-Object {$_.point -ceq $p.point})
        if($composition.Count -ne 1){throw 'Missing composition observation.'};$c=$composition[0]
        Require $c @('cpuTermOracle','reconstructionObservedOnly','storedOutputNotReplaced','diagnosticOnly') '1';Require $c @('productionAccepted') '0'
        foreach($policy in @('original','candidate')) {
            $observed=Tuple $c["${policy}RGB"] 3;$composed=Tuple $c["${policy}Composed"] 3
            $anchors=@($splitPoints | Where-Object {$_.pixel -ceq $p.pixel -and $_.role -ceq $p.role -and $_.rank -ceq $p.rank})
            if(-not $anchors.Count){throw 'Missing SAME-capture original/row RGB anchor.'}
            $anchorField=if($policy -ceq 'original'){'baselineRGB'}else{'candidateRGB'}
            foreach($anchor in $anchors){if(-not (FloatBitsEqual $observed (Tuple $anchor[$anchorField] 3))){throw 'Optics color differs from original/row trace.'}}
            $error=Tuple $c["${policy}CompositionError"] 1;$maximum=0.0
            for($ch=0;$ch -lt 3;$ch++) {
                if($composed[$ch] -lt 0 -or $composed[$ch] -gt 1){throw 'CPU composition not clamped.'}
                $maximum=[Math]::Max($maximum,[Math]::Abs($observed[$ch]-$composed[$ch]))
            }
            if($error[0] -lt 0 -or $error[0] -ne $maximum){throw 'Composition error observation inconsistent.'}
        }
    }
    return $Selected
}
function Check-Gpu([string[]]$Lines) {
    $rows=@($Lines | Where-Object {$_ -match '^\[INFO\] Native normal frame optics fixture='})
    if($rows.Count -ne 4){throw 'Four independent optics fixtures required.'};$seen=@{}
    foreach($line in $rows) {
        $s=Fields $line
        if($s.fixture -notin @('4','8','9','10') -or $seen.ContainsKey($s.fixture)){throw 'Invalid/duplicate fixture.'};$seen[$s.fixture]=1
        Require $s @('planes') '5';Require $s @('sourcePhase') '19'
        Require $s @('independentPlaneOracleExact','colorsAnchored','opticsAccepted','restoreNineExact') '1'
        Require $s @('additionalGpuPasses','submitted','uncertain','productionAccepted') '0'
        $even=if($s.fixture -in @('4','8')){'1'}else{'0'}
        Require $s @('evenHeight','evenTermIdentity') $even
        if($s.count -notmatch '^\d+$' -or [int]$s.count -lt 2 -or [int]$s.count -gt 7){throw 'Bounded nonvacuous points required.'}
    }
}
if($SelfTest) {
    $fixture=@('NativeWaterNormalFrameOpticsSummary v1 frame=7 extent=3,3 requested=1 opticsAccepted=1 witnessesAccepted=1 count=2 pointBound=7 planeBound=5 candidatePhase=19 originalSource=retired-baseline additionalGpuPasses=0 finalRestoreNineExact=1 sameCapture=1 originalNotRebased=1 fixedSameCaptureMask=1 threshold=.002 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0')
    $names=@('refraction-fade','direct-fresnel','reflection-radiance','unshadowed-direct-shadow','direct-normal-highlight')
    for($p=0;$p -lt 2;$p++) {
        $role=if($p -eq 0){'residual-maximum'}else{'original-maximum'}
        $fixture+="NativeWaterNormalFrameWitnessOwner v1 frame=7 point=$p role=$role rank=0 pixel=0,0"
        $fixture+="NativeWaterNormalFrameOpticsPoint v1 frame=7 point=$p role=$role rank=0 pixel=0,0 accepted=1 colorsAnchored=1 readPlaneBits=31 termsExact=1 diagnosticOnly=1 productionAccepted=0"
        $fixture+="NativeWaterNormalFrameOpticsComposition v1 frame=7 point=$p originalRGB=0,0,0 candidateRGB=0,0,0 originalComposed=0,0,0 candidateComposed=0,0,0 originalCompositionError=0 candidateCompositionError=0 cpuTermOracle=1 reconstructionObservedOnly=1 storedOutputNotReplaced=1 diagnosticOnly=1 productionAccepted=0"
        for($t=0;$t -lt 5;$t++){$fixture+="NativeWaterNormalFrameOpticsPlane v1 frame=7 point=$p plane=$t semantic=$($names[$t]) original=0,0,0,1 candidate=0,0,0,1 exact=1 sameCapture=1 readOnly=1 diagnosticOnly=1 productionAccepted=0"}
    }
    foreach($role in @('residual-maximum','original-maximum')) {
        $fixture+="NativeWaterNormalFrameSplitPoint v1 frame=7 policy=row role=$role rank=0 pixel=0,0 baselineRGB=0,0,0 candidateRGB=0,0,0"
    }
    $null=Check-Optics $fixture 7;$negative=0
    foreach($change in @(@(0,'opticsAccepted=1','opticsAccepted=0'),@(0,'candidatePhase=19','candidatePhase=24'),
        @(0,'additionalGpuPasses=0','additionalGpuPasses=1'),@(0,'count=2','count=8'),@(0,'finalRestoreNineExact=1','finalRestoreNineExact=0'),
        @(2,'readPlaneBits=31','readPlaneBits=30'),@(2,'colorsAnchored=1','colorsAnchored=0'),@(2,'pixel=0,0','pixel=1,0'),
        @(3,'originalCompositionError=0','originalCompositionError=NaN'),@(3,'originalCompositionError=0','originalCompositionError=1'),
        @(3,'reconstructionObservedOnly=1','reconstructionObservedOnly=0'),@(3,'originalRGB=0,0,0','originalRGB=1,0,0'),
        @(4,'candidate=0,0,0,1','candidate=NaN,0,0,1'),
        @(4,'plane=0','plane=1'),@(4,'semantic=refraction-fade','semantic=wave'),@(4,'candidate=0,0,0,1','candidate=0,0,0,0'),
        @(4,'readOnly=1','readOnly=0'),@(4,'exact=1','exact=0'),@(5,'candidate=0,0,0,1','candidate=0,0,0,2'))) {
        $bad=$fixture.Clone();$at=[int]$change[0];$bad[$at]=$bad[$at].Replace($change[1],$change[2]);$rejected=$false
        try{$null=Check-Optics $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Broken optics evidence accepted.'};$negative++
    }
    for($plane=0;$plane -lt 5;$plane++) {
        $bad=@($fixture | Where-Object {$_ -notmatch "OpticsPlane v1 frame=7 point=0 plane=$plane "});$rejected=$false
        try{$null=Check-Optics $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Missing term accepted.'};$negative++
    }
    Write-Output "PASS opticsParserSelfTest=1 rejectedMutations=$negative syntheticOnly=1 productionAccepted=0"
}
if($LogPath) {
    $lines=Get-Content -LiteralPath $LogPath
    if($Gpu){
        Check-Gpu $lines
        & "$PSScriptRoot/firedodo_water_normal_frame_witness_log_test.ps1" -Gpu -LogPath $LogPath
        Write-Output 'PASS opticsGpuLog=1 independentFixtures=4 additionalGpuPasses=0 productionAccepted=0'
    }else{
        $selected=Check-Optics $lines $Frame
        & "$PSScriptRoot/firedodo_water_normal_frame_witness_log_test.ps1" -LogPath $LogPath -Frame $selected
        $request=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameRequest v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$selected"})
        if($request.Count -ne 1){throw 'Missing/duplicate request.'};Require $request[0] @('opticsWitnessPlanes') '5';Require $request[0] @('additionalGpuPasses') '0'
        $witness=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameWitnessSummary v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$selected"})
        $optics=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameOpticsSummary v1 ')} | ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$selected"})
        if($witness.Count -ne 1 -or $witness[0].extent -cne $optics[0].extent -or $witness[0].count -cne $optics[0].count){throw 'Optics/witness capture disagreement.'}
        Write-Output "PASS opticsLiveLog=1 frame=$selected additionalGpuPasses=0 productionAccepted=0"
    }
}elseif(-not $SelfTest){throw 'Provide LogPath or SelfTest.'}
