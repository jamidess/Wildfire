# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[long]$Frame=-1,[switch]$Gpu,[switch]$SelfTest)
$ErrorActionPreference='Stop'
function Fields([string]$Line) {
    $fields=@{}
    foreach($word in ($Line -split ' ')) {
        if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
            if($fields.ContainsKey($Matches[1])){throw 'Duplicate field.'}
            $fields[$Matches[1]]=$Matches[2]
        }
    }
    return $fields
}
function Require([hashtable]$Fields,[string[]]$Names,[string]$Value) {
    foreach($name in $Names){if($Fields[$name] -cne $Value){throw "Missing/rejected: $name"}}
}
function Tuple([string]$Value,[int]$Count) {
    $parts=@($Value -split ',')
    if($parts.Count -ne $Count){throw 'Invalid tuple size.'}
    foreach($part in $parts) {
        $number=0.0
        if(-not [double]::TryParse($part,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$number) -or
            [double]::IsNaN($number) -or [double]::IsInfinity($number)){throw 'Nonfinite tuple.'}
    }
    return $parts
}
function Check-Witness([string[]]$Lines,[long]$Selected) {
    $rows=@($Lines | Where-Object { $_.Contains('NativeWaterNormalFrameWitnessSummary v1 ') } | ForEach-Object {Fields $_})
    if(-not $rows.Count){throw 'Missing witness summary.'}
    if($Selected -lt 0){$Selected=[long]$rows[-1].frame}
    $rows=@($rows | Where-Object {$_.frame -ceq "$Selected"})
    if($rows.Count -ne 1){throw 'Missing/duplicate selected summary.'}
    $s=$rows[0]
    Require $s @('requested','coreInvariantsAccepted','witnessesAccepted','samplesExact','finalRestoreNineExact',
        'fixedSameCaptureMask','diagnosticOnly') '1'
    Require $s @('submitted','uncertain','productionAccepted','parityCertified') '0'
    Require $s @('pointBound') '7';Require $s @('waveBound') '3';Require $s @('threshold') '.002'
    if($s.extent -notmatch '^(\d+),(\d+)$'){throw 'Invalid extent.'}
    $width=[long]$Matches[1];$height=[long]$Matches[2]
    if($width -le 0 -or $height -le 0 -or $width -gt 4096 -or $height -gt 4096 -or $width*$height -gt 4194304){throw 'Extent bound.'}
    if($s.count -notmatch '^\d+$' -or [int]$s.count -lt 1 -or [int]$s.count -gt 7){throw 'Point bound.'}
    if($s.newMismatches -notmatch '^\d+$' -or [long]$s.newMismatches -gt $width*$height -or
        $s.newMismatchLocations -cne "$([Math]::Min(3,[long]$s.newMismatches))"){throw 'New-mismatch bound.'}
    $phases=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameWitnessPhase v1 ')} |
        ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    if($phases.Count -ne 5){throw 'Five supplemental phases required.'}
    $seen=@{}
    foreach($p in $phases) {
        if($p.phase -notmatch '^[0-4]$' -or $seen.ContainsKey($p.phase)){throw 'Duplicate/invalid phase.'}
        $seen[$p.phase]=1
        Require $p @('attempted','retired','retainedResources','readable','diagnosticOnly') '1'
        Require $p @('hr') '0x0';Require $p @('productionAccepted') '0'
        if($p.exactPlaneBits -notmatch '^\d+$' -or [int]$p.exactPlaneBits -gt 511 -or
            -not ([int]$p.exactPlaneBits -band 8)){throw 'Whole D32 not exact.'}
        if($p.phase -ceq '4'){Require $p @('exactPlaneBits') '511';Require $p @('exactControl') '1'}
        if($p.operation -match 'rejected|not-attempted'){throw 'Rejected supplemental phase.'}
    }
    $owners=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameWitnessOwner v1 ')} |
        ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    $waves=@($Lines | Where-Object {$_.Contains('NativeWaterNormalFrameWitnessWave v1 ')} |
        ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$Selected"})
    if($owners.Count -ne [int]$s.count -or $waves.Count -ne [int]$s.count*3){throw 'Missing/duplicate point or wave.'}
    $seen=@{};$roles=@{}
    foreach($o in $owners) {
        if($o.point -notmatch '^\d+$' -or [int]$o.point -ge [int]$s.count -or $seen.ContainsKey($o.point)){throw 'Invalid owner index.'}
        $seen[$o.point]=1
        Require $o @('available','diagnosticOnly') '1';Require $o @('productionAccepted') '0'
        Require $o @('origin') 'bottom-row-first';Require $o @('quadOrigin') 'd3d12-screen'
        if($o.primitive -notmatch '^\d+$' -or $o.draw -notmatch '^\d+$' -or [long]$o.draw -ge 32){throw 'Invalid primitive/draw.'}
        if($o.pixel -notmatch '^(\d+),(\d+)$' -or [long]$Matches[1] -ge $width -or [long]$Matches[2] -ge $height){throw 'Invalid pixel.'}
        if($o.role -notin @('new-mismatch','residual-maximum','original-maximum','largest-regression','outside-gl-mask') -or
            $o.rank -notmatch '^[0-2]$' -or ($o.role -cne 'new-mismatch' -and $o.rank -cne '0')){throw 'Invalid role/rank.'}
        $key="$($o.role)/$($o.rank)";if($roles.ContainsKey($key)){throw 'Duplicate role.'};$roles[$key]=1
        if($o.quadInBounds -notmatch '^\d+$' -or [int]$o.quadInBounds -gt 15 -or [int]$o.quadInBounds -lt 1){throw 'Invalid quad.'}
        foreach($name in @('quadTL','quadTR','quadBL','quadBR')) {
            if($o[$name] -notmatch '^\d+,\d+,[01]$'){throw 'Invalid quad owner.'}
        }
        $selectedWaves=@($waves | Where-Object {$_.point -ceq $o.point});$waveSeen=@{}
        if($selectedWaves.Count -ne 3){throw 'Three waves per point required.'}
        foreach($w in $selectedWaves) {
            if($w.wave -notmatch '^[0-2]$' -or $waveSeen.ContainsKey($w.wave)){throw 'Invalid/duplicate wave.'};$waveSeen[$w.wave]=1
            Require $w @('accepted','sameCapture','bitAnchored','diagnosticOnly') '1';Require $w @('productionAccepted') '0'
            $null=Tuple $w.uv 2
            foreach($name in @('implicit','fine','transport','row')) {
                $sample=Tuple $w[$name] 4;if($sample[3] -cne '1'){throw 'Unavailable sample.'}
            }
        }
    }
    for($rank=0;$rank -lt [int]$s.newMismatchLocations;$rank++) {
        if(-not $roles.ContainsKey("new-mismatch/$rank")){throw 'Missing new-mismatch witness.'}
    }
    if(-not $roles.ContainsKey('residual-maximum/0') -or -not $roles.ContainsKey('original-maximum/0')){throw 'Missing residual/original witness.'}
    return $Selected
}
function Check-Gpu([string[]]$Lines) {
    $rows=@($Lines | Where-Object {$_ -match '^\[INFO\] Native normal frame witnesses fixture='})
    if($rows.Count -ne 4){throw 'Four witness GPU fixtures required.'};$seen=@{}
    foreach($row in $rows) {
        $s=Fields $row
        if($s.fixture -notin @('4','8','9','10') -or $seen.ContainsKey($s.fixture)){throw 'Invalid/duplicate fixture.'}
        $seen[$s.fixture]=1
        Require $s @('phases') '5'
        Require $s @('samplesExact','ownerOracleExact','sampleOracleExact','restoreNineExact','invariantsExact') '1'
        Require $s @('submitted','uncertain','productionAccepted') '0'
        if($s.count -notmatch '^\d+$' -or [int]$s.count -lt 2 -or [int]$s.count -gt 7){throw 'Nonvacuous bounded GPU witnesses required.'}
    }
    if(-not ($Lines -match '^\[PASS\] Normal quad smoke controls:.*no D3D12 debug-layer errors')){throw 'Debug layer not clean.'}
}
if($SelfTest) {
    $fixture=@('NativeWaterNormalFrameWitnessSummary v1 frame=7 extent=3,3 requested=1 coreInvariantsAccepted=1 witnessesAccepted=1 samplesExact=1 count=2 pointBound=7 waveBound=3 newMismatchLocations=0 newMismatches=0 finalRestoreNineExact=1 fixedSameCaptureMask=1 threshold=.002 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0')
    for($p=0;$p -lt 5;$p++){$fixture+="NativeWaterNormalFrameWitnessPhase v1 frame=7 phase=$p attempted=1 operation=retire hr=0x0 retired=1 retainedResources=1 readable=1 exactPlaneBits=511 exactControl=1 diagnosticOnly=1 productionAccepted=0"}
    for($p=0;$p -lt 2;$p++) {
        $role=if($p -eq 0){'residual-maximum'}else{'original-maximum'}
        $fixture+="NativeWaterNormalFrameWitnessOwner v1 frame=7 point=$p role=$role rank=0 pixel=0,0 primitive=0 draw=0 available=1 quadInBounds=3 quadTL=0,0,1 quadTR=0,0,1 quadBL=0,0,0 quadBR=0,0,0 origin=bottom-row-first quadOrigin=d3d12-screen diagnosticOnly=1 productionAccepted=0"
        for($w=0;$w -lt 3;$w++){$fixture+="NativeWaterNormalFrameWitnessWave v1 frame=7 point=$p wave=$w accepted=1 uv=0,0 implicit=0,0,0,1 fine=0,0,0,1 transport=0,0,0,1 row=0,0,0,1 sameCapture=1 bitAnchored=1 diagnosticOnly=1 productionAccepted=0"}
    }
    $null=Check-Witness $fixture 7
    $negative=0
    for($p=1;$p -le 5;$p++){foreach($field in @('retired','readable','retainedResources','attempted')) {
        $bad=$fixture.Clone();$bad[$p]=$bad[$p].Replace("$field=1","$field=0")
        $rejected=$false;try{$null=Check-Witness $bad 7}catch{$rejected=$true}
        if(-not $rejected){throw 'Broken lifecycle accepted.'};$negative++
    }}
    foreach($change in @(@('count=2','count=8'),@('samplesExact=1','samplesExact=0'),@('extent=3,3','extent=4097,3'),
        @('newMismatchLocations=0 newMismatches=0','newMismatchLocations=1 newMismatches=1'))) {
        $bad=$fixture.Clone();$bad[0]=$bad[0].Replace($change[0],$change[1]);$rejected=$false
        try{$null=Check-Witness $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Broken bound/anchor accepted.'};$negative++
    }
    foreach($change in @(@('accepted=1','accepted=0'),@('uv=0,0','uv=NaN,0'),@('row=0,0,0,1','row=0,0,0,0'),@('wave=0','wave=1'))) {
        $bad=$fixture.Clone();$bad[7]=$bad[7].Replace($change[0],$change[1]);$rejected=$false
        try{$null=Check-Witness $bad 7}catch{$rejected=$true};if(-not $rejected){throw 'Broken sample accepted.'};$negative++
    }
    Write-Output "PASS witnessParserSelfTest=1 rejectedMutations=$negative syntheticOnly=1 productionAccepted=0"
}
if($LogPath) {
    $lines=Get-Content -LiteralPath $LogPath
    if($Gpu){
        Check-Gpu $lines
        & "$PSScriptRoot/firedodo_water_normal_frame_log_test.ps1" -LogPath $LogPath -Shared -Split
        Write-Output 'PASS witnessGpuLog=1 fixtures=4 productionAccepted=0'
    }else{
        $selected=Check-Witness $lines $Frame
        & "$PSScriptRoot/firedodo_water_normal_frame_live_log_test.ps1" -LogPath $LogPath -Frame $selected -Split
        $requests=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameRequest v1 ')} |
            ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$selected"})
        if($requests.Count -ne 1){throw 'Missing/duplicate witness request.'}
        Require $requests[0] @('witnessPhaseBound') '5'
        $core=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameSplitSummary v1 ')} |
            ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$selected"})
        $summary=@($lines | Where-Object {$_.Contains('NativeWaterNormalFrameWitnessSummary v1 ')} |
            ForEach-Object {Fields $_} | Where-Object {$_.frame -ceq "$selected"})
        if($core.Count -ne 1 -or $core[0].extent -cne $summary[0].extent -or
            $core[0].newMismatches -cne $summary[0].newMismatches){throw 'Core/witness capture disagreement.'}
        Write-Output "PASS witnessLiveLog=1 frame=$selected productionAccepted=0"
    }
}elseif(-not $SelfTest){throw 'Provide LogPath or SelfTest.'}
