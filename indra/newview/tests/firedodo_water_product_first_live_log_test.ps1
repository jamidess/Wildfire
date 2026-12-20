# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_product_first_live_20261006.log'),
      [string]$Raster=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_rgb_only_raster_20261006.log'))
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
function Require([bool]$Ok,[string]$Message){if(-not $Ok){throw $Message}}
function Fields([string]$Line){
    $r=@{}; foreach($m in [regex]::Matches($Line,'(?:^|\s)(\w+)=(\S+)')){
        $k=$m.Groups[1].Value; Require (-not $r.ContainsKey($k)) 'Duplicate field'; $r[$k]=$m.Groups[2].Value
    }; return $r
}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function One($lines,[string]$pattern){
    $rows=@($lines | Where-Object {$_ -match $pattern}); Require ($rows.Count -eq 1) "Unique row: $pattern"
    return (Fields $rows[0])
}
function Finite([string]$s){
    $d=0.0; Require ([double]::TryParse($s,[Globalization.NumberStyles]::Float,
        [Globalization.CultureInfo]::InvariantCulture,[ref]$d)) 'Numeric component'
    Require (-not [double]::IsNaN($d) -and -not [double]::IsInfinity($d)) 'Finite component'; return $d
}
function Check($lines,$raster){
    Require (@($lines | Where-Object {$_ -match ' : NativeWaterGuardCandidateFrame v5 '}).Count -eq 10) 'Both complete five-phase sequences'
    Require (@($lines | Where-Object {$_ -match ' : NativeWaterGuardCandidateSummary v5 '}).Count -eq 6) 'All six candidate summaries'
    Require (@($lines | Where-Object {$_ -match ' : NativeWaterGuardCandidatePlane v5 '}).Count -eq 36) 'All six invariant planes for three candidates and two captures'
    foreach($frame in @(31525,33159)){
        $large=$frame -eq 31525; $extent=if($large){'3841x1978'}else{'2341x1852'}
        $capture=One $lines " : NativeWaterSceneCapture v1 complete=1 frame=$frame "
        Need $capture 'extent' $extent; Need $capture 'nativeSubmission' '1'
        $compare=One $lines " : NativeWaterCompareOnce MEASURED frame=$frame "
        Need $compare 'extent' $extent; Need $compare 'precisionMatched' '1'; Need $compare 'nativeMissing' '0'
        Need $compare 'productionInternalFormat' '0x881a'; Need $compare 'nativeColorFormat' '10'
        Need $compare 'sceneFiltersColorDepthExclusion' '1,0,1'; Need $compare 'parityCertified' '0'
        $replay=One $lines " : NativeWaterOriginalReplaySummary v1 frame=$frame "
        foreach($k in @('accepted','immutableOriginalBaseline','noObserverShader','downstreamRequiresExact')){Need $replay $k '1'}
        Need $replay 'expected' '2'; Need $replay 'completed' '2'; Need $replay 'productionAccepted' '0'
        foreach($name in @('inactive','original-restore')){
            $r=One $lines " : NativeWaterGuardCandidateFrame v5 frame=$frame candidate=$name "
            Need $r 'phase' $(if($name -eq 'inactive'){'0'}else{'4'})
            Need $r 'exactPlaneBits' '511'; Need $r 'controlsExact' '1'; Need $r 'measured' '0'
            Need $r 'retired' '1'; Need $r 'readable' '1'; Need $r 'productionAccepted' '0'
        }
        $index=0
        foreach($name in @('rounded-f32-via-double','raster-reference-raw-w-reciprocal','product-first-f32')){
            ++$index
            $r=One $lines " : NativeWaterGuardCandidateFrame v5 frame=$frame candidate=$name "
            Need $r 'phase' "$index"; Need $r 'requiredInvariantBits' '494'
            foreach($k in @('retired','readable','measured','retainedOriginalVSRootRasterTargets','originalNotRebased','sameCaptureFixedMask','nativeSampleLevelAndOwnedMatrixOnly','shorelineReferenceUnchanged','originalPreGuardRefractionUvUnchanged')){Need $r $k '1'}
            foreach($k in @('alphaChanges','fadeChanges','coverageAdded','coverageLost','changedDepth','productionAccepted','parityCertified')){Need $r $k '0'}
            Need $r 'epsilonUnchanged' '.05'; Need $r 'productFirstFixedSchedule' $(if($index -eq 3){'1'}else{'0'})
            Need $r 'baselineMismatches' $(if($large){'201'}else{'79'})
            $after=if($large){@(159,169,159)[$index-1]}else{@(103,110,66)[$index-1]}
            $recovered=if($large){@(42,46,42)[$index-1]}else{@(3,3,13)[$index-1]}
            $new=if($large){@(0,14,0)[$index-1]}else{@(27,34,0)[$index-1]}
            Need $r 'candidateMismatches' "$after"; Need $r 'recoveredMismatches' "$recovered"; Need $r 'newMismatches' "$new"
            Require (([int]$r.baselineMismatches-$recovered+$new) -eq $after) 'Independent count balance'
            $mask=if($large){'492'}else{'494'}; $admitted=if($large){'0'}else{'1'}
            Need $r 'exactPlaneBits' $mask; Need $r 'controlsExact' $admitted
            foreach($k in @('baselineMaximum','candidateMaximum')){Require ((Finite $r[$k]) -gt 0) 'Nonvacuous finite errors'}
            if($index -eq 3){
                Need $r 'changedRGB' $(if($large){'94'}else{'23'})
                Need $r 'outsideMaskChangedRGB' $(if($large){'44'}else{'9'})
                Need $r 'candidateMaximum' $(if($large){'0.01929473876953125'}else{'0.087371826171875'})
            }
            $summary=One $lines " : NativeWaterGuardCandidateSummary v5 frame=$frame candidate=$name "
            Need $summary 'accepted' $admitted; Need $summary 'activeInvariantsAccepted' $admitted
            foreach($k in @('negativeAccepted','originalNinePlaneRestoreAccepted','fixedScheduleNoViewportSelection','diagnosticOnly')){Need $summary $k '1'}
            Need $summary 'sameCaptureIndependentCandidates' '3'; Need $summary 'thresholdUnchanged' '.002'
            Need $summary 'productionAccepted' '0'; Need $summary 'parityCertified' '0'
            foreach($plane in @(1,2,5,6,7,8)){
                $p=One $lines " : NativeWaterGuardCandidatePlane v5 frame=$frame candidate=$name phase=$index plane=$plane "
                Need $p 'readable' '1'; Need $p 'noEpsilonWaiver' '1'; Need $p 'productionAccepted' '0'
                $changes=if($large -and $plane -eq 1){if($index -eq 2){3}else{2}}else{0}
                Need $p 'changedComponents' "$changes"; Need $p 'changedRGBA' "$changes,0,0,0"
                Need $p 'bitExact' $(if($changes){'0'}else{'1'})
                Need $p 'specularRedIsFinalGuardedDepth' $(if($plane -eq 1){'1'}else{'0'})
                $maximum=Finite $p.maximumDelta; Require (($changes -eq 0 -and $maximum -eq 0) -or ($changes -gt 0 -and $maximum -gt 0)) 'Depth-channel delta agrees with exactness'
            }
        }
        # Original full-observer failure stays independent; restores cannot waive it.
        $restore=One $lines " : NativeWaterOriginalRestoreSummary v1 frame=$frame "
        Need $restore 'accepted' '1'; Need $restore 'restorationCannotWaiveObserverMismatch' '1'
        Need $restore 'observerExactOriginalRGBA' '0'; Need $restore 'originalBaselineAccepted' '0'
        $observer=One $lines " : NativeWaterObserverFactorSummary v18 frame=$frame "
        foreach($k in @('expected','completed','restored')){Need $observer $k '46'}
        foreach($k in @('controlsExact','fullObserverExactOriginalRGBA','originalBaselineAccepted','productionAccepted','parityCertified')){Need $observer $k '0'}
        Need $observer 'fullObserverExactOriginalDepth' '1'; Need $observer 'noMismatchWaiver' '1'
        $depth=One $lines " : NativeWaterDepthBoundaryGuardControlPoint v1 frame=$frame "
        Need $depth 'accepted' '1'; Need $depth 'sampledDepthDisagreementControl' '1'
        Need $depth 'guardGlNativeControl' '2,1,2'; Need $depth 'pixel' $(if($large){'2431,1663'}else{'686,1417'})
        $depths=$depth.sampledWarpDepthGlNative.Split(','); Require ($depths.Count -eq 2 -and (Finite $depths[0]) -ne (Finite $depths[1])) 'Remaining fetched-depth mismatch is separate from arithmetic'
    }
    $fixtures=@($raster | Where-Object {$_ -match '^\[PASS\] Guard-only raster fixture='})
    Require ($fixtures.Count -eq 8) 'Eight owned RGB-only raster fixtures'
    $seen=@{}
    foreach($line in $fixtures){
        $r=Fields $line; $id=[int]$r.fixture
        Require ($id -ge 0 -and $id -le 7 -and -not $seen.ContainsKey($id)) 'Unique bounded fixture'; $seen[$id]=$true
        Need $r 'mode' '6'; Need $r 'covered' '64'; Need $r 'activeInvariantBits' '494'; Need $r 'productionAccepted' '0'
        Require ($line.Contains('negative/restoreNinePlanesExact=1')) 'Original nine-plane negative and restore'
        foreach($k in @('alphaExact','fadeExact','activeAdmitted','originalProductFirstRGBAExact','unchangedInvariantMask','diagnosticOnly')){Need $r $k '1'}
        Need $r 'changedRGBPixels' $(if($id -eq 7){'49'}else{'0'})
    }
    Require (@($raster | Where-Object {$_ -ceq '[PASS] Focused guard candidate suite: eight owned raster fixtures, no D3D12 debug-layer errors'}).Count -eq 1) 'Completed debug-clean GPU suite'
    Require (@($raster | Where-Object {$_ -match '^\[PASS\] RGB-only source: three atomic markers, eight rejection controls, four inactive VS/PS byte-exact,'}).Count -eq 1) 'Atomic source controls and inactive bytecode identity'
}
$lines=Get-Content -LiteralPath $Path; $rasterLines=Get-Content -LiteralPath $Raster; Check $lines $rasterLines
$text=$lines -join "`n"; $gpu=$rasterLines -join "`n"; $rejected=0
foreach($pair in @(
    @('exactPlaneBits=492','exactPlaneBits=494'),@('requiredInvariantBits=494','requiredInvariantBits=492'),
    @('candidateMismatches=159','candidateMismatches=160'),@('newMismatches=0','newMismatches=1'),
    @('changedRGBA=2,0,0,0','changedRGBA=0,2,0,0'),@('candidateMaximum=0.01929473876953125','candidateMaximum=NaN'),
    @('sameCaptureIndependentCandidates=3','sameCaptureIndependentCandidates=2'),@('originalNotRebased=1','originalNotRebased=0'),
    @('originalBaselineAccepted=0','originalBaselineAccepted=1'),@('productionAccepted=0','productionAccepted=1'),
    @('parityCertified=0','parityCertified=1'),@('completed=46','completed=45'),@('extent=2341x1852','extent=3841x1978'),
    @('sampledDepthDisagreementControl=1','sampledDepthDisagreementControl=0'))){
    $bad=$text.Replace($pair[0],$pair[1]); Require ($bad -cne $text) 'Mutation changes evidence'
    $failed=$false; try{Check ($bad -split "`n") $rasterLines}catch{$failed=$true}; Require $failed 'False live evidence rejected'; ++$rejected
}
foreach($pair in @(@('originalProductFirstRGBAExact=1','originalProductFirstRGBAExact=0'),
    @('activeInvariantBits=494','activeInvariantBits=492'),@('changedRGBPixels=49','changedRGBPixels=0'),
    @('fixture=7 ','fixture=6 '),@('mode=6','mode=5'))){
    $bad=$gpu.Replace($pair[0],$pair[1]); Require ($bad -cne $gpu) 'GPU mutation changes evidence'
    $failed=$false; try{Check $lines ($bad -split "`n")}catch{$failed=$true}; Require $failed 'False raster evidence rejected'; ++$rejected
}
foreach($bad in @(@{Rows=@($lines | Where-Object {$_ -notmatch 'GuardCandidateFrame v5 frame=31525 candidate=inactive '})},
    @{Rows=@($lines)+@($lines | Where-Object {$_ -match 'GuardCandidateSummary v5 frame=33159 candidate=product-first-f32 '})})){
    $failed=$false; try{Check $bad.Rows $rasterLines}catch{$failed=$true}; Require $failed 'Missing/duplicate live evidence rejected'; ++$rejected
}
Write-Output "[PASS] Two live viewports: product-first RGB improves 201->159 and 79->66 with no new mismatches; large mask492 remains rejected, small mask494 admitted; original observer gate not waived. Eight RGB-only raster controls retain counterpart RGBA and mask494; $rejected false-evidence controls rejected. No live RGB-only or production claim."
