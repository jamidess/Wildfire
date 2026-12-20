# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath, [switch]$SelfTest, [switch]$Shared, [switch]$Split)
$ErrorActionPreference = 'Stop'
function Check-FrameLog([string[]]$Lines) {
    $rows = @($Lines | Where-Object { $_ -match '^\[INFO\] Native normal frame fixture=' })
    if ($rows.Count -ne 4) { throw 'Expected exactly four independent full-frame fixtures.' }
    $seen = @{}
    foreach ($line in $rows) {
        $fields = @{}
        foreach ($word in ($line -split ' ')) {
            if ($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
                if ($fields.ContainsKey($Matches[1])) { throw 'Duplicate frame field.' }
                $fields[$Matches[1]] = $Matches[2]
            }
        }
        $id = [int]$fields.fixture
        if ($id -notin @(4,8,9,10) -or $seen.ContainsKey($id)) { throw 'Unknown/duplicate frame fixture.' }
        $seen[$id] = $fields
        foreach ($name in @('nativeImplicitUVAnchorsExact','fullD32Exact','inactiveNineExact','nativeLiteralNineExact',
            'wrongOwnerNineExact','candidateMeasured','originalRestoreNineExact','privateExtendedRoot','retainedVS',
            'failedNegativeIsNotAgreement','syntheticFixtureOnly')) {
            if ($fields[$name] -cne '1') { throw "Missing/rejected gate: $name" }
        }
        foreach ($name in @('unavailable','productionAccepted','parityCertified')) {
            if ($fields[$name] -cne '0') { throw "Unexpected availability/production assertion: $name" }
        }
        $extent = if ($id -in @(4,8)) { '16x16' } else { '16x17' }
        if ($fields.extent -cne $extent -or $fields.covered -notmatch '^\d+$' -or
            [int]$fields.covered -le 1 -or [int]$fields.covered -gt (16 * $(if ($id -in @(4,8)) {16} else {17}))) {
            throw 'Wrong extent or vacuous/excess coverage.'
        }
        foreach ($name in @('transportChanges','changedRGBChannels')) {
            if ($fields[$name] -notmatch '^\d+$') { throw "Invalid count: $name" }
        }
        if ($id -in @(4,8) -and [int]$fields.transportChanges -ne 0) { throw 'Even transport must equal fine everywhere.' }
        if ($id -eq 4 -and [int]$fields.changedRGBChannels -ne 0) { throw 'Constant-W even control changed.' }
        if ($id -in @(8,9,10) -and [int]$fields.changedRGBChannels -le 0) { throw 'Expected nonvacuous RGB effect.' }
        if ($id -in @(9,10) -and [int]$fields.transportChanges -le 0) { throw 'Expected odd row-transport effect.' }
    }
    $owners = @($Lines | Where-Object { $_ -match '^\[INFO\] Native normal frame owners fixture=10 first=\d+ second=\d+$' })
    if ($owners.Count -ne 1 -or $owners[0] -notmatch 'first=(\d+) second=(\d+)$') { throw 'Missing multi-draw ownership oracle.' }
    $first = [int]$Matches[1]; $second = [int]$Matches[2]
    if ($first -le 0 -or $second -le 0 -or ($first+$second) -ne [int]$seen[10].covered) { throw 'Multi-draw ownership is vacuous/incomplete.' }
    if (@($Lines | Where-Object { $_ -ceq '[PASS] Normal quad smoke controls: three owned fixtures, no D3D12 debug-layer errors' }).Count -ne 1) {
        throw 'Missing final clean debug-layer completion.'
    }
    if ($Shared) {
        $sharedRows = @($Lines | Where-Object { $_ -match '^\[INFO\] Native normal frame shared fixture=' })
        if ($sharedRows.Count -ne 4) { throw 'Missing shared live/offline measurement fixtures.' }
        foreach ($id in @(4,8,9,10)) {
            $expected = "[INFO] Native normal frame shared fixture=$id phases=17 controlsExact=1 anchorsExact=1 restoreExact=1 invariantsExact=1 submitted=0 uncertain=0 productionAccepted=0"
            if (@($sharedRows | Where-Object { $_ -ceq $expected }).Count -ne 1) { throw "Shared controls missing/rejected: $id" }
        }
    }
    if($Split) {
        $splitRows=@($Lines | Where-Object { $_ -match '^\[INFO\] Native normal frame split fixture=' })
        if($splitRows.Count -ne 4){throw 'Missing split GPU fixtures.'}
        foreach($id in @(4,8,9,10)) {
            $selectedSplitRows=@($splitRows | Where-Object { $_ -match "^\[INFO\] Native normal frame split fixture=$id " })
            if($selectedSplitRows.Count -ne 1){throw 'Duplicate/missing split fixture.'}
            $fields=@{}
            foreach($word in ($selectedSplitRows[0] -split ' ')) {
                if($word -match '^([A-Za-z][A-Za-z0-9]*)=(\S+)$') {
                    if($fields.ContainsKey($Matches[1])){throw 'Duplicate split field.'}
                    $fields[$Matches[1]]=$Matches[2]
                }
            }
            foreach($name in @('controlsExact','anchorsExact','fineInvariantsExact','rowInvariantsExact','restoreExact')) {
                if($fields[$name] -cne '1'){throw "Missing split gate: $name"}
            }
            foreach($name in @('submitted','uncertain','productionAccepted')) {
                if($fields[$name] -cne '0'){throw "Invalid split lifecycle/activation: $name"}
            }
            if($fields.phases -cne '21'){throw 'Wrong split phase count.'}
            foreach($name in @('fineChangedSamples','rowChangedSamples','rowRGBChannels')) {
                if($fields[$name] -notmatch '^\d+$'){throw "Invalid split count: $name"}
            }
            if($id -in @(4,8)) {
                if($fields.evenHeight -cne '1' -or $fields.evenNineExact -cne '1' -or
                    $fields.rowChangedSamples -cne '0' -or $fields.rowRGBChannels -cne '0'){throw 'Even row identity failed.'}
            } elseif($fields.evenHeight -cne '0' -or [int]$fields.rowChangedSamples -le 0 -or
                [int]$fields.rowRGBChannels -le 0){throw 'Odd row effect vacuous.'}
            if($id -eq 8 -and [int]$fields.fineChangedSamples -le 0){throw 'Missing independent even fine-versus-implicit effect.'}
        }
    }
}
if (-not $LogPath) { throw 'Pass the archived full-frame GPU log.' }
$lines = @(Get-Content -LiteralPath $LogPath)
Check-FrameLog $lines
if ($SelfTest) {
    $rejected = 0
    foreach ($token in @('nativeImplicitUVAnchorsExact=1','fullD32Exact=1','inactiveNineExact=1','nativeLiteralNineExact=1',
        'wrongOwnerNineExact=1','candidateMeasured=1','originalRestoreNineExact=1','privateExtendedRoot=1','retainedVS=1',
        'failedNegativeIsNotAgreement=1','syntheticFixtureOnly=1','unavailable=0','productionAccepted=0','parityCertified=0',
        'extent=16x17','transportChanges=0')) {
        $changed = $false
        $bad = foreach ($line in $lines) {
            if (-not $changed -and $line -match '^\[INFO\] Native normal frame fixture=' -and $line.Contains($token)) {
                $changed = $true; $line.Replace($token, ($token.Split('=')[0]+'=invalid'))
            } else { $line }
        }
        if (-not $changed) { throw "Mutation token absent: $token" }
        $failed = $false
        try { Check-FrameLog $bad } catch { $failed = $true }
        if (-not $failed) { throw "Bad frame evidence accepted: $token" }; ++$rejected
    }
    foreach ($remove in @('Native normal frame fixture=9','Native normal frame owners fixture=10','no D3D12 debug-layer errors')) {
        $bad = @($lines | Where-Object { -not $_.Contains($remove) }); $failed = $false
        try { Check-FrameLog $bad } catch { $failed = $true }
        if (-not $failed) { throw "Incomplete evidence accepted: $remove" }; ++$rejected
    }
    if($Split) {
        foreach($token in @('fineInvariantsExact=1','rowInvariantsExact=1','evenNineExact=1','phases=21','rowChangedSamples=0')) {
            $changed=$false
            $bad=foreach($line in $lines) {
                if(-not $changed -and $line -match '^\[INFO\] Native normal frame split fixture=' -and $line.Contains($token)) {
                    $changed=$true;$line.Replace($token,($token.Split('=')[0]+'=invalid'))
                }else{$line}
            }
            if(-not $changed){throw "Missing split mutation token: $token"}
            $failed=$false;try{Check-FrameLog $bad}catch{$failed=$true}
            if(-not $failed){throw "Accepted bad split evidence: $token"};++$rejected
        }
    }
    Write-Output "[PASS] Full-frame log validator: $rejected malformed/missing gate mutations rejected."
}
Write-Output '[PASS] Four synthetic full-frame packet controls, both parity extents, multi-draw ownership, exact restoration and clean debug-layer completion. Not live GL parity.'
