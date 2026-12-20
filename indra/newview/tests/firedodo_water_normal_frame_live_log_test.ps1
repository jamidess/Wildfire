# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath, [long]$Frame = -1, [switch]$SelfTest, [switch]$Split)
$ErrorActionPreference = 'Stop'
function Fields([string]$Line) {
    $result = @{}
    foreach ($word in ($Line -split ' ')) {
        if ($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
            if ($result.ContainsKey($Matches[1])) { throw 'Duplicate field.' }
            $result[$Matches[1]] = $Matches[2]
        }
    }
    return $result
}
function Require([hashtable]$Fields, [string[]]$Names, [string]$Value) {
    foreach ($name in $Names) {
        if ($Fields[$name] -cne $Value) { throw "Missing/rejected field: $name" }
    }
}
function Check-LiveFrame([string[]]$Lines, [long]$Selected, [bool]$SplitCapture = $false) {
    $summaryTag = if($SplitCapture){'NativeWaterNormalFrameSplitSummary v1 '}else{'NativeWaterNormalFrameSummary v1 '}
    $phaseTag = if($SplitCapture){'NativeWaterNormalFrameSplitPhase v1 '}else{'NativeWaterNormalFramePhase v1 '}
    $phaseCount = if($SplitCapture){21}else{17}
    $summaries = @($Lines | Where-Object { $_.Contains($summaryTag) } | ForEach-Object { Fields $_ })
    if (-not $summaries.Count) { throw 'No full-frame summary.' }
    if ($Selected -lt 0) { $Selected = [long]$summaries[-1].frame }
    $summary = @($summaries | Where-Object { $_.frame -ceq "$Selected" })
    if ($summary.Count -ne 1) { throw 'Missing/duplicate selected summary.' }
    $s = $summary[0]
    Require $s @('hr') '0x0'
    Require $s @('complete','originalNineExact','samplerRestoreNineExact','inactiveNineExact',
        'nativeLiteralNineExact','wrongOwnerNineExact','finalRestoreNineExact','samplerAnchorsExact',
        'controlsAccepted','candidateMeasured','invariantsAccepted','exactDepth','wholeFrameCompared',
        'fixedSameCaptureMask','nativeNormalsOnly','privateExtendedRoot','originalNotRebased',
        'oldCombinedRejectionNotWaived','laterMatrixSkipped','diagnosticOnly') '1'
    Require $s @('samplerUnavailable','alphaChanges','fadeChanges','outsidePacketPlaneChanges',
        'coverageAdded','coverageLost','submitted','uncertain','literalGLNormalUsed','originalRootReplaced',
        'productionAccepted','parityCertified') '0'
    Require $s @('threshold') '.002'
    Require $s @('pixelBound') '4194304'
    Require $s @('drawBound') '32'
    if ($s.extent -notmatch '^(\d+),(\d+)$') { throw 'Invalid extent.' }
    $width = [long]$Matches[1]; $height = [long]$Matches[2]; $pixels = $width*$height
    if ($width -le 0 -or $height -le 0 -or $pixels -gt 4194304 -or
        $s.oddHeight -cne "$($height%2)") { throw 'Invalid extent/parity/bound.' }
    foreach ($name in @('samplerCovered','changedSamples','transportChangedFromFine','newMismatches',
        'recoveredMismatches','worsened','baselineMismatches','candidateMismatches','baselineMissing',
        'candidateMissing','interiorBaselineMismatches','interiorCandidateMismatches','changedRGB',
        'outsideGLChangeMaskChangedRGB')) {
        if ($s[$name] -notmatch '^\d+$') { throw "Invalid count: $name" }
    }
    if ([long]$s.samplerCovered -le 0 -or [long]$s.samplerCovered -gt $pixels -or
        [long]$s.changedSamples -gt $pixels*9 -or [long]$s.transportChangedFromFine -gt $pixels*9 -or
        ($height%2 -eq 0 -and [long]$s.transportChangedFromFine -ne 0)) { throw 'Vacuous/excess coverage or invalid even transport.' }
    foreach ($name in @('newMismatches','recoveredMismatches','worsened','baselineMismatches','candidateMismatches',
        'baselineMissing','candidateMissing','interiorBaselineMismatches','interiorCandidateMismatches',
        'changedRGB','outsideGLChangeMaskChangedRGB')) {
        if ([long]$s[$name] -gt $pixels) { throw "Count exceeds image: $name" }
    }
    foreach ($name in @('baselineMaximum','candidateMaximum')) {
        $number = 0.0
        if (-not [double]::TryParse($s[$name], [Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture, [ref]$number) -or
            [double]::IsNaN($number) -or [double]::IsInfinity($number) -or $number -lt 0) { throw 'Nonfinite/invalid error.' }
    }
    if ($SplitCapture) {
        Require $s @('rowModel') 'implicit-plus-transport-minus-fine'
        Require $s @('fineRestoreNineExact','rowInactiveNineExact','rowWrongOwnerNineExact',
            'fineCandidateMeasured','fineInvariantsAccepted','fineExactDepth') '1'
        Require $s @('fineAlphaChanges','fineFadeChanges','fineOutsidePacketPlaneChanges',
            'fineCoverageAdded','fineCoverageLost') '0'
        foreach($name in @('fineChangedSamples','rowChangedSamples','fineBaselineMismatches','fineCandidateMismatches',
            'fineInteriorCandidateMismatches','fineCandidateMissing','fineNewMismatches','fineRecoveredMismatches',
            'fineWorsened','fineChangedRGB','fineOutsideGLChangeMaskChangedRGB')) {
            $bound=if($name -in @('fineChangedSamples','rowChangedSamples')){$pixels*9}else{$pixels}
            if($s[$name] -notmatch '^\d+$' -or [long]$s[$name] -gt $bound){throw "Invalid fine/row count: $name"}
        }
        if($s.fineBaselineMismatches -cne $s.baselineMismatches){throw 'Fine and row must use the SAME original.'}
        $fineMaximum=0.0
        if(-not [double]::TryParse($s.fineCandidateMaximum,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$fineMaximum) -or
            [double]::IsNaN($fineMaximum) -or [double]::IsInfinity($fineMaximum) -or $fineMaximum -lt 0){throw 'Invalid fine error.'}
        if($height%2 -eq 0) {
            Require $s @('evenPacketExact','evenRowNineExact') '1'
            Require $s @('rowChangedSamples','changedRGB','outsideGLChangeMaskChangedRGB','newMismatches',
                'recoveredMismatches','worsened') '0'
            if($s.candidateMismatches -cne $s.baselineMismatches -or
                $s.candidateMaximum -cne $s.baselineMaximum -or
                $s.interiorCandidateMismatches -cne $s.interiorBaselineMismatches -or
                $s.candidateMissing -cne $s.baselineMissing){throw 'Even row result differs from original.'}
        }
    }
    $requests = @($Lines | Where-Object { $_ -match 'NativeWaterNormalFrameRequest v1 ' } |
        ForEach-Object { Fields $_ } | Where-Object { $_.frame -ceq "$Selected" })
    if ($requests.Count -ne 1) { throw 'Missing/duplicate capture request.' }
    $r = $requests[0]
    Require $r @('phaseBound') "$phaseCount"
    if($SplitCapture){Require $r @('splitNormalSampling') '1'}
    Require $r @('noExtraWindow','diagnosticOnly') '1'
    Require $r @('productionAccepted') '0'
    if ($r.width -cne "$width" -or $r.height -cne "$height" -or
        $r.oddHeight -cne $s.oddHeight -or $r.requiredOddHeight -cne $s.oddHeight) { throw 'Request extent/parity differs.' }
    $phases = @($Lines | Where-Object { $_.Contains($phaseTag) } |
        ForEach-Object { Fields $_ } | Where-Object { $_.frame -ceq "$Selected" })
    if ($phases.Count -ne $phaseCount) { throw "Expected all $phaseCount phases." }
    $seen = @{}
    foreach ($p in $phases) {
        if ($p.phase -notmatch '^\d+$') { throw 'Invalid phase.' }
        $index = [int]$p.phase
        if ($index -ge $phaseCount -or $seen.ContainsKey($index)) { throw 'Duplicate/invalid phase.' }
        $seen[$index] = $true
        Require $p @('attempted','retired','retainedResources','readable','diagnosticOnly') '1'
        Require $p @('hr') '0x0'
        Require $p @('originalRootReplaced','productionAccepted') '0'
        if ($p.exactPlaneBits -notmatch '^\d+$' -or [int]$p.exactPlaneBits -gt 511 -or
            -not ([int]$p.exactPlaneBits -band 8)) { throw 'Missing full D32 equality.' }
        if ($index -in @(0,11,12,13,14,16) -or ($SplitCapture -and
            ($index -in @(17,18,20) -or ($height%2 -eq 0 -and $index -eq 19)))) {
            Require $p @('exactPlaneBits') '511'
            Require $p @('exactControl') '1'
        }
    }
    return "[PASS] Live normal frame=$Selected extent=$($s.extent) all $phaseCount retired/readable phases and safety gates; baseline=$($s.baselineMismatches) candidate=$($s.candidateMismatches) recovered=$($s.recoveredMismatches) new=$($s.newMismatches). Measurement only, no production certification."
}
if ($LogPath) { Check-LiveFrame @(Get-Content -LiteralPath $LogPath) $Frame $Split.IsPresent }
elseif (-not $SelfTest) { throw 'Pass a live log path or -SelfTest.' }
if ($SelfTest) {
    $fixture = @('NativeWaterNormalFrameRequest v1 frame=42 width=16 height=17 oddHeight=1 requiredOddHeight=1 phaseBound=17 noExtraWindow=1 diagnosticOnly=1 productionAccepted=0')
    0..16 | ForEach-Object {
        $fixture += "NativeWaterNormalFramePhase v1 frame=42 phase=$_ attempted=1 hr=0x0 retired=1 retainedResources=1 readable=1 exactPlaneBits=511 exactControl=1 originalRootReplaced=0 diagnosticOnly=1 productionAccepted=0"
    }
    $fixture += 'NativeWaterNormalFrameSummary v1 frame=42 extent=16,17 oddHeight=1 hr=0x0 complete=1 originalNineExact=1 samplerRestoreNineExact=1 inactiveNineExact=1 nativeLiteralNineExact=1 wrongOwnerNineExact=1 finalRestoreNineExact=1 samplerAnchorsExact=1 samplerCovered=73 samplerUnavailable=0 changedSamples=438 transportChangedFromFine=438 controlsAccepted=1 candidateMeasured=1 invariantsAccepted=1 exactDepth=1 alphaChanges=0 fadeChanges=0 outsidePacketPlaneChanges=0 coverageAdded=0 coverageLost=0 newMismatches=2 recoveredMismatches=10 worsened=3 baselineMismatches=20 candidateMismatches=12 baselineMaximum=.05 candidateMaximum=.03 baselineMissing=0 candidateMissing=0 interiorBaselineMismatches=15 interiorCandidateMismatches=9 changedRGB=50 outsideGLChangeMaskChangedRGB=0 wholeFrameCompared=1 threshold=.002 fixedSameCaptureMask=1 pixelBound=4194304 drawBound=32 submitted=0 uncertain=0 nativeNormalsOnly=1 literalGLNormalUsed=0 privateExtendedRoot=1 originalRootReplaced=0 originalNotRebased=1 oldCombinedRejectionNotWaived=1 laterMatrixSkipped=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
    $null = Check-LiveFrame $fixture 42 # Synthetic parser fixture, NOT actual GL evidence.
    $rejected = 0
    foreach ($index in 1..17) {
        foreach ($token in @('retired=1','readable=1')) {
            $bad = $fixture.Clone(); $bad[$index] = $bad[$index].Replace($token,$token.Replace('=1','=0'))
            $failed = $false; try { $null = Check-LiveFrame $bad 42 } catch { $failed = $true }
            if (-not $failed) { throw 'Accepted failed phase.' }; ++$rejected
        }
    }
    foreach ($token in @('samplerAnchorsExact=1','controlsAccepted=1','candidateMeasured=1','invariantsAccepted=1',
        'finalRestoreNineExact=1','fixedSameCaptureMask=1','nativeNormalsOnly=1','originalNotRebased=1')) {
        $bad=$fixture.Clone();$bad[-1]=$bad[-1].Replace($token,$token.Replace('=1','=0'))
        $failed=$false;try{$null=Check-LiveFrame $bad 42}catch{$failed=$true}
        if(-not $failed){throw 'Accepted failed summary.'};++$rejected
    }
    foreach ($token in @('samplerUnavailable=0','submitted=0','uncertain=0','alphaChanges=0','fadeChanges=0',
        'outsidePacketPlaneChanges=0','coverageAdded=0','coverageLost=0','productionAccepted=0')) {
        $bad=$fixture.Clone();$bad[-1]=$bad[-1].Replace($token,$token.Replace('=0','=1'))
        $failed=$false;try{$null=Check-LiveFrame $bad 42}catch{$failed=$true}
        if(-not $failed){throw 'Accepted invalid safety state.'};++$rejected
    }
    '[PASS] Live log parser rejected {0} failed lifecycle/safety mutations; synthetic parser evidence only.' -f $rejected
    $splitFixture=@($fixture[0].Replace('phaseBound=17','phaseBound=21 splitNormalSampling=1'))
    0..20 | ForEach-Object {
        $splitFixture += "NativeWaterNormalFrameSplitPhase v1 frame=42 phase=$_ attempted=1 hr=0x0 retired=1 retainedResources=1 readable=1 exactPlaneBits=511 exactControl=1 originalRootReplaced=0 diagnosticOnly=1 productionAccepted=0"
    }
    $splitFixture += $fixture[-1].Replace('NativeWaterNormalFrameSummary','NativeWaterNormalFrameSplitSummary')+
        ' rowModel=implicit-plus-transport-minus-fine fineRestoreNineExact=1 rowInactiveNineExact=1 rowWrongOwnerNineExact=1 fineCandidateMeasured=1 fineInvariantsAccepted=1 fineExactDepth=1 fineAlphaChanges=0 fineFadeChanges=0 fineOutsidePacketPlaneChanges=0 fineCoverageAdded=0 fineCoverageLost=0 fineChangedSamples=12 rowChangedSamples=438 fineBaselineMismatches=20 fineCandidateMismatches=22 fineInteriorCandidateMismatches=17 fineCandidateMissing=0 fineNewMismatches=2 fineRecoveredMismatches=0 fineWorsened=30 fineChangedRGB=50 fineOutsideGLChangeMaskChangedRGB=0 fineCandidateMaximum=.05 evenPacketExact=0 evenRowNineExact=0'
    $null=Check-LiveFrame $splitFixture 42 $true
    $splitRejected=0
    foreach($index in 1..21) {
        foreach($token in @('retired=1','readable=1')) {
            $bad=$splitFixture.Clone();$bad[$index]=$bad[$index].Replace($token,$token.Replace('=1','=0'))
            $failed=$false;try{$null=Check-LiveFrame $bad 42 $true}catch{$failed=$true}
            if(-not $failed){throw 'Accepted split phase failure.'};++$splitRejected
        }
    }
    $even=@($splitFixture | ForEach-Object { $_.Replace('height=17','height=16').Replace('extent=16,17','extent=16,16').Replace('oddHeight=1','oddHeight=0').Replace('requiredOddHeight=1','requiredOddHeight=0') })
    $even[-1]=$even[-1].Replace('transportChangedFromFine=438','transportChangedFromFine=0').Replace('rowChangedSamples=438','rowChangedSamples=0').Replace('evenPacketExact=0','evenPacketExact=1').Replace('evenRowNineExact=0','evenRowNineExact=1').Replace('candidateMismatches=12','candidateMismatches=20').Replace('candidateMaximum=.03','candidateMaximum=.05').Replace('interiorCandidateMismatches=9','interiorCandidateMismatches=15').Replace('newMismatches=2','newMismatches=0').Replace('recoveredMismatches=10','recoveredMismatches=0').Replace('worsened=3','worsened=0').Replace('changedRGB=50','changedRGB=0')
    $null=Check-LiveFrame $even 42 $true # Fine-only can regress; even ROW must be identity.
    foreach($token in @('evenPacketExact=1','evenRowNineExact=1','fineInvariantsAccepted=1','rowWrongOwnerNineExact=1','fineRestoreNineExact=1')) {
        $bad=$even.Clone();$bad[-1]=$bad[-1].Replace($token,$token.Replace('=1','=0'))
        $failed=$false;try{$null=Check-LiveFrame $bad 42 $true}catch{$failed=$true}
        if(-not $failed){throw 'Accepted split identity/negative failure.'};++$splitRejected
    }
    foreach($token in @('rowChangedSamples=0','changedRGB=0','outsideGLChangeMaskChangedRGB=0','newMismatches=0')) {
        $bad=$even.Clone();$bad[-1]=$bad[-1].Replace($token,$token.Replace('=0','=1'))
        $failed=$false;try{$null=Check-LiveFrame $bad 42 $true}catch{$failed=$true}
        if(-not $failed){throw 'Accepted even row change.'};++$splitRejected
    }
    '[PASS] Split live parser rejected {0} failed lifecycle/identity mutations; odd and even parser fixtures only.' -f $splitRejected
}
