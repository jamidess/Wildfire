# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Capture=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_viewport_captures_20261006.log'),
      [string]$Guards=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_viewport_guards_20261006.log'))
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
function Require([bool]$Ok,[string]$Message) { if(-not $Ok){throw $Message} }
function Number([string]$Text) {
    $value=0.0
    Require ([double]::TryParse($Text,[Globalization.NumberStyles]::Float,
        [Globalization.CultureInfo]::InvariantCulture,[ref]$value)) 'Numeric field'
    Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) 'Finite field'
    return $value
}
function Fields([string]$Line) {
    $row=@{}
    foreach($m in [regex]::Matches($Line,'(?:^|\s)(\w+)=(\S+)')) {
        $key=$m.Groups[1].Value
        Require (-not $row.ContainsKey($key)) "Duplicate field $key"
        $row[$key]=$m.Groups[2].Value
    }
    return $row
}
function Need($Row,[string]$Key,[string]$Value) {
    Require ($Row.ContainsKey($Key) -and $Row[$Key] -ceq $Value) "Required $Key=$Value"
}
function One([string[]]$Lines,[string]$Kind,[string]$Suffix='') {
    $rows=@($Lines | Where-Object {$_ -match (' : '+$Kind+' (?:v\d+ |MEASURED )') -and
        ($_ -match $Suffix)})
    Require ($rows.Count -eq 1) "Exactly one $Kind $Suffix"
    return Fields $rows[0]
}
function Vector([string]$Text) {
    $parts=$Text.Split(','); Require ($parts.Count -eq 3) 'Complete finite three-vector'
    return ,@($parts | ForEach-Object {Number $_})
}
function CheckSamples([string[]]$SampleLines,[string[]]$Live,[int]$Frame) {
    $identity=@($SampleLines | Where-Object {$_ -match '^Original normal sampling '})
    Require ($identity.Count -eq 1) 'Unique sampling identity'
    $id=Fields $identity[0]; Need $id 'frame' "$Frame"; Need $id 'pointSets' '12'
    Need $id 'mipBytesRevision' '9865571360290721318'
    $packet=One $Live 'NativeWaterNormalReplay'; Need $id 'pixel' $packet.pixel
    $headers=@($SampleLines | Where-Object {$_ -match '^WNRP v1 '})
    Require ($headers.Count -eq 1) 'Canonical packet validation retained'
    $h=Fields $headers[0]; Need $h 'frame' "$Frame"; Need $h 'pixel' $packet.pixel
    foreach($key in @('canonicalDecode','streamDecode','exactRoundtrip')) {Need $h $key '1'}
    Need $h 'rejectionControls' '5'
    $sets=@{}
    foreach($line in @($SampleLines | Where-Object {$_ -match '^set='})) {
        Require ($line -match '^set=(\d+) APIBitExact=1 ') 'Sampling API gate'
        $set=[int]$Matches[1]; Require ($set -lt 12 -and -not $sets.ContainsKey($set)) 'Unique bounded set'
        $waves=[regex]::Matches($line,'wave=(\d) UVLOD=(\S+) GL=(\S+) native=(\S+)')
        Require ($waves.Count -eq 3) 'Three waves in every GPU set'
        $parsed=@{}
        foreach($wave in $waves) {
            $w=[int]$wave.Groups[1].Value; Require ($w -lt 3 -and -not $parsed.ContainsKey($w)) 'Unique wave'
            Require ($wave.Groups[3].Value -ceq $wave.Groups[4].Value) 'Actual independent API vectors exact'
            $parsed[$w]=@{Input=Vector $wave.Groups[2].Value;Normal=Vector $wave.Groups[3].Value;
                InputText=$wave.Groups[2].Value;NormalText=$wave.Groups[3].Value}
        }
        $sets[$set]=$parsed
    }
    Require ($sets.Count -eq 12) 'All twelve sampling sets required'
    $changed=0
    for($w=0;$w -lt 3;++$w) {
        $liveSample=One $Live 'NativeWaterNativeLodNormalSample' ('pixel='+[regex]::Escape($packet.pixel)+' wave='+$w+' ')
        $native=Vector $liveSample.nativeAtNativeLod; $delta=Vector $liveSample.lodContribution
        for($c=0;$c -lt 3;++$c) {
            Require ($sets[3][$w].Normal[$c] -eq $native[$c]) 'GPU native own-LOD anchor equals independent live sample'
            Require ($sets[0][$w].Normal[$c] -eq ($native[$c]-$delta[$c])) 'GPU GL own-LOD anchor equals live counterfactual normal'
            if($sets[1][$w].Normal[$c] -ne $sets[3][$w].Normal[$c]) {++$changed}
        }
        $nativeUV=$liveSample.sharedNativeUV.Split(','); Require ($nativeUV.Count -eq 2) 'Complete native UV anchor'
        for($axis=0;$axis -lt 2;++$axis) {Require ($sets[3][$w].Input[$axis] -eq (Number $nativeUV[$axis])) 'Original native UV anchor'}
        for($s=0;$s -lt 12;++$s) {
            $uv=if($s -in @(1,3)){$sets[1][$w].Input[0..1]}else{$sets[0][$w].Input[0..1]}
            for($axis=0;$axis -lt 2;++$axis) {Require ($sets[$s][$w].Input[$axis] -eq $uv[$axis]) 'UV controls retained, not fitted'}
            $lod=Number $liveSample.previousSharedGlLod
            if($s -in @(2,3)){$lod=Number $liveSample.sharedNativeUnclampedLod}
            if($s -eq 4){$lod=0}; if($s -eq 5){$lod=5}
            if($s -ge 6 -and $s -le 10 -and $w -eq 1){$lod+=($s-8)/256.0}
            Require ($sets[$s][$w].Input[2] -eq $lod) 'Every literal/control LOD tied to original observation'
        }
        Require ($sets[0][$w].NormalText -ceq $sets[11][$w].NormalText -and
            $sets[0][$w].NormalText -ceq $sets[1][$w].NormalText -and
            $sets[2][$w].NormalText -ceq $sets[3][$w].NormalText) 'Restored anchors and inactive captured UV deltas'
    }
    Require ($changed -eq $(if($Frame -eq 87852){1}else{3})) 'Recounted LOD-active components'
    Require (@(0..2 | Where-Object {$sets[4][$_].NormalText -cne $sets[0][$_].NormalText}).Count -gt 0 -and
        @(0..2 | Where-Object {$sets[5][$_].NormalText -cne $sets[0][$_].NormalText}).Count -gt 0) 'Nonvacuous first/last-mip controls'
    $summaries=@($SampleLines | Where-Object {$_ -match '^PASS '}); Require ($summaries.Count -eq 1) 'Unique sample summary'
    $summary=Fields $summaries[0]
    foreach($key in @('exactAPIPairs','sharedStoredObservations','ownLODImplicitComponents','glOwnLODImplicitComponents')) {
        Need $summary $key $(@{exactAPIPairs='36';sharedStoredObservations='12';ownLODImplicitComponents='9';glOwnLODImplicitComponents='9'}[$key])
    }
    Need $summary 'changedLODComponents' "$changed"; Need $summary 'capturedUVEffectComponents' '0'
    foreach($key in @('uploadMipBytesExactBothAPIs','originalAnchorRestoreExact')){Need $summary $key '1'}
    foreach($key in @('originalImplicitFootprintReplayed','fullRasterReplayed','physicalAdapterIdentityCertified','productionAccepted','parityCertified')) {Need $summary $key '0'}
}
function Check([string[]]$Lines,[string[]]$GuardLines) {
    $measurements=@($Lines | Where-Object {$_ -match ' : NativeWaterCompareOnce MEASURED '})
    Require ($measurements.Count -eq 2) 'Both viewport measurements retained'
    $allResults=@(); $directions=@{}
    foreach($frame in @(87852,89035)) {
        $rows=@($Lines | Where-Object {$_ -match ('frame='+$frame+'(?: |$)')})
        $guardRows=@($GuardLines | Where-Object {$_ -match ('frame='+$frame+'(?: |$)')})
        $extent=if($frame -eq 87852){'3841x1978'}else{'2341x1852'}
        $count=if($frame -eq 87852){'192'}else{'67'}
        $m=One $rows 'NativeWaterCompareOnce'
        foreach($gate in @('precisionMatched','sceneSamplersCaptured')) {Need $m $gate '1'}
        Need $m 'extent' $extent; Need $m 'nativeMissing' '0'; Need $m 'tolerance' '0.002'
        Need $m 'sceneFiltersColorDepthExclusion' '1,0,1'; Need $m 'parityCertified' '0'
        Need $m 'productionInternalFormat' '0x881a'; Need $m 'nativeColorFormat' '10'
        $line=@($rows | Where-Object {$_ -match ' : NativeWaterCompareOnce MEASURED '})[0]
        Require ($line -match 'raw=\{mismatched=(\d+),mean=(\S+),max=([^}]+)\}') 'Complete raw metrics'
        Require ($Matches[1] -ceq $count) 'Original unmodified mismatch count'
        $mean=Number $Matches[2]; $maximum=Number $Matches[3]
        Require ($mean -gt 0 -and $maximum -gt .002) 'Persistent nonzero frame error'
        $capture=One $rows 'NativeWaterSceneCapture'; Need $capture 'extent' $extent
        Need $capture 'complete' '1'; Need $capture 'check' '0'
        $water=One $rows 'NativeWaterCapture'; Need $water 'complete' '1'; Need $water 'blend' '0'
        Need $water 'textureHash' '0x30d7f69a9c1b3b3e'; Need $water 'underwater' '0'
        Need $water 'draws' $(if($frame -eq 87852){'10'}else{'9'})
        Need $water 'geometryHash' $(if($frame -eq 87852){'0x6d6ba3192e001c0f'}else{'0xe5822c178b7ed4e7'})
        $restore=One $rows 'NativeWaterOriginalRestoreSummary'
        foreach($key in @('accepted','preControlsAccepted','observerAvailable','observerExactOriginalDepth')) {Need $restore $key '1'}
        foreach($key in @('observerExactOriginalRGBA','originalBaselineAccepted','productionAccepted','parityCertified')) {Need $restore $key '0'}
        $observer=One $rows 'NativeWaterObserverFactorSummary'
        foreach($key in @('expected','completed','restored')) {Need $observer $key '46'}
        Need $observer 'fullObserverExactOriginalRGBA' '0'; Need $observer 'originalBaselineAccepted' '0'
        $normal=One $rows 'NativeWaterNormalDiagnosticSummary'
        Need $normal 'aboveToleranceObservations' '0'; Need $normal 'lodEffectFallback' '1'
        foreach($key in @('literalAccepted','gradientInterpretable','fineMeasured')) {Need $normal $key '1'}
        $literal=One $rows 'NativeWaterNormalLiteralControl'; Need $literal 'interpretable' '1'
        Need $literal 'candidateError' '0'; Need $literal 'baselineAboveTolerance' '0'
        Require ((Number $literal.originalError) -lt .002) 'Selected normal point is not the large frame outlier'
        $fine=One $rows 'NativeWaterNormalGradientControl'; Need $fine 'interpretable' '1'
        Require ($fine.originalError -ceq $fine.fineError) 'Fine gradient does not improve selected RGB'
        Need $fine 'noGLUVLodOrGradientInjection' '1'
        $lod=Get-WaterNormalLodReport -Lines $rows -Frame $frame
        Require ($lod.OwnedSource -ceq '1344/9865571360290721318' -and
            $lod.Accepted -eq $(if($frame -eq 87852){9}else{10})) 'Bounded, source-owned LOD controls'
        $active=One $rows 'NativeWaterGuardCandidateFrame' 'candidate=rounded-f32-via-double '
        Require (@($rows | Where-Object {$_ -match ' : NativeWaterGuardCandidateFrame v4 '}).Count -eq 4) 'All candidate phases retained'
        foreach($mode in @('inactive','raster-reference-raw-w-reciprocal','original-restore')) {
            $phase=One $rows 'NativeWaterGuardCandidateFrame' ('candidate='+$mode+' ')
            Need $phase 'retired' '1'; Need $phase 'readable' '1'
            if($mode -ne 'raster-reference-raw-w-reciprocal') {
                Need $phase 'exactPlaneBits' '511'; Need $phase 'controlsExact' '1'
                Need $phase 'changedRGB' '0'; Need $phase 'changedDepth' '0'
            }
        }
        foreach($key in @('retired','readable','controlsExact','measured','retainedOriginalVSRootRasterTargets')) {Need $active $key '1'}
        foreach($key in @('alphaChanges','fadeChanges','coverageAdded','coverageLost','changedDepth','productionAccepted','parityCertified')) {Need $active $key '0'}
        Need $active 'exactPlaneBits' '494'; Need $active 'requiredInvariantBits' '494'
        Need $active 'baselineMismatches' $count
        $new=[int]$active.newMismatches; $recovered=[int]$active.recoveredMismatches
        Require ([int]$active.candidateMismatches -eq ([int]$count+$new-$recovered)) 'Candidate count accounting'
        Need $active 'newMismatches' $(if($frame -eq 87852){'0'}else{'33'})
        Need $active 'recoveredMismatches' $(if($frame -eq 87852){'48'}else{'9'})
        Need $active 'candidateMismatches' $(if($frame -eq 87852){'144'}else{'91'})
        $points=@($guardRows | Where-Object {$_ -match ' : NativeWaterWarpGuardControlPoint v1 '})
        Require ($points.Count -eq 4) 'All four equal-depth guard points retained'
        $locations=@{}
        foreach($point in $points) {
            $p=Fields $point
            foreach($key in @('measured','exactBaselinePacketAndRGB','unchangedNonTargetPreGuardInputs',
                'accepted','candidateAlphaExact','literalZOnlyAtGuard','shorelineFadeUnchanged','baselineVSBytecodeExact')) {Need $p $key '1'}
            Need $p 'sampledDepthDisagreementControl' '0'; Need $p 'diagnosticOnly' '1'; Need $p 'parityCertified' '0'
            Require (-not $locations.ContainsKey($p.pixel)) 'Unique guard point'
            $locations[$p.pixel]=$true
            $depth=$p.sampledWarpDepthGlNative.Split(',')
            Require ($depth.Count -eq 2 -and [float](Number $depth[0]) -eq [float](Number $depth[1])) 'Identical original fetched depth'
            $guard=$p.guardGlNativeControl.Split(',')
            Require ($guard.Count -eq 3 -and $guard[0] -in @('1','2') -and $guard[1] -in @('1','2') -and
                $guard[0] -cne $guard[1] -and $guard[0] -ceq $guard[2]) 'Opposite original guards and literal recovery'
            $waterZ=$p.waterZGlNative.Split(','); $warpZ=$p.warpZGlNative.Split(',')
            Require ($waterZ.Count -eq 2 -and $warpZ.Count -eq 2) 'Complete depth operands'
            for($api=0;$api -lt 2;++$api) {
                $w=[float](Number $waterZ[$api]); $z=[float](Number $warpZ[$api])
                $decision=if($w -lt [float]([double]$z-[double][float]0.05)){'2'}else{'1'}
                Require ($decision -ceq $guard[$api]) 'Unchanged float32 strict .05 comparison'
            }
            Require ((Number $p.baselineColorError) -gt .002 -and (Number $p.candidateColorError) -lt .002) 'Large outlier responds to guarded-Z intervention'
            $directions[$guard[0]+'->'+$guard[1]]=$true
        }
        $boundary=One $guardRows 'NativeWaterDepthBoundaryGuardControlPoint'
        Need $boundary 'accepted' '1'; Need $boundary 'sampledDepthDisagreementControl' '1'
        Need $boundary 'negativePacketAndOriginalRGBAExactRequired' '1'
        $depth=$boundary.sampledWarpDepthGlNative.Split(',')
        Require ($depth.Count -eq 2 -and [float](Number $depth[0]) -ne [float](Number $depth[1])) 'Different-texel-depth branch remains separate'
        $allResults += [pscustomobject]@{Frame=$frame;Extent=$extent;Mean=$mean;Maximum=$maximum;
            Mismatches=[int]$count;RoundedCandidate=[int]$active.candidateMismatches;OwnedNormalPoints=$lod.Accepted}
    }
    Require ($directions.Count -eq 2) 'Both guard-flip directions; one-sided bias is not a fix'
    return $allResults
}

# This checker is intentionally evidence-only. A passing checker does not
# promote any candidate, select one viewport, or waive the original RGBA gate.
$lines=@(Get-Content -LiteralPath $Capture); $guardLines=@(Get-Content -LiteralPath $Guards)
$result=Check $lines $guardLines
foreach($r in $result) {
    Write-Output ('Viewport frame='+$r.Frame+' extent='+$r.Extent+' mismatches='+$r.Mismatches+
        ' roundedCandidate='+$r.RoundedCandidate+' mean='+$r.Mean.ToString('R',[Globalization.CultureInfo]::InvariantCulture)+
        ' maximum='+$r.Maximum.ToString('R',[Globalization.CultureInfo]::InvariantCulture)+' ownedNormalPoints='+$r.OwnedNormalPoints)
}
foreach($frame in @(87852,89035)) {
    $sampleLines=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot "../../../doc/firedodo_water_viewport_samples${frame}_20261006.log"))
    $live=@($lines | Where-Object {$_ -match ('frame='+$frame+'(?: |$)')})
    CheckSamples $sampleLines $live $frame
    $sampleText=$sampleLines -join "`n"
    foreach($badText in @($sampleText.Replace('APIBitExact=1','APIBitExact=0'),
        $sampleText.Replace('canonicalDecode=1','canonicalDecode=0'),
        $sampleText.Replace('pointSets=12','pointSets=11'),
        $sampleText.Replace('parityCertified=0','parityCertified=1'),
        $sampleText.Replace('exactAPIPairs=36','exactAPIPairs=35'))) {
        Require ($badText -cne $sampleText) 'Sampling mutation changes evidence'
        $rejected=$false; try{CheckSamples ($badText -split "`n") $live $frame}catch{$rejected=$true}
        Require $rejected 'False sampling evidence rejected'
    }
    $missing=@($sampleLines | Where-Object {$_ -notmatch '^set=11 '})
    foreach($bad in @(@{Rows=$missing},@{Rows=@($sampleLines)+@($sampleLines | Where-Object {$_ -match '^set=0 '})})) {
        $rejected=$false; try{CheckSamples $bad.Rows $live $frame}catch{$rejected=$true}
        Require $rejected 'Missing/duplicate sampling set rejected'
    }
}
$text=$lines -join "`n"; $guardText=$guardLines -join "`n"
$mutations=@(
    $text.Replace('extent=2341x1852','extent=3841x1978'),
    $text.Replace('frame=89035','frame=87852'),
    $text.Replace('candidateMismatches=91','candidateMismatches=9'),
    $text.Replace('newMismatches=33','newMismatches=0'),
    $text.Replace('recoveredMismatches=48','recoveredMismatches=49'),
    $text.Replace('textureHash=0x30d7f69a9c1b3b3e','textureHash=0x1'),
    $text.Replace('aboveToleranceObservations=0','aboveToleranceObservations=1'),
    $text.Replace('lodEffectFallback=1','lodEffectFallback=0'),
    $text.Replace('observerExactOriginalRGBA=0','observerExactOriginalRGBA=1'),
    $text.Replace('fullObserverExactOriginalRGBA=0','fullObserverExactOriginalRGBA=1'),
    $text.Replace('noGLUVLodOrGradientInjection=1','noGLUVLodOrGradientInjection=0'),
    $text.Replace('weightedRemainingResidual=0,0,0','weightedRemainingResidual=NaN,0,0'),
    $text.Replace('ownedRevision=9865571360290721318','ownedRevision=1'),
    $text.Replace('productionAccepted=0','productionAccepted=1'),
    $text.Replace('parityCertified=0','parityCertified=1')
)
foreach($mutation in $mutations) {
    Require ($mutation -cne $text) 'Capture mutation changes evidence'
    $rejected=$false; try{$null=Check ($mutation -split "`n") $guardLines}catch{$rejected=$true}
    Require $rejected 'False capture evidence rejected'
}
foreach($mutation in @(
    $guardText.Replace('sampledDepthDisagreementControl=0','sampledDepthDisagreementControl=1'),
    $guardText.Replace('guardGlNativeControl=1,2,1','guardGlNativeControl=2,1,2'),
    $guardText.Replace('literalZOnlyAtGuard=1','literalZOnlyAtGuard=0'),
    $guardText.Replace('sampledWarpDepthGlNative=0.998920977,0.998920977','sampledWarpDepthGlNative=NaN,0.998920977'),
    $guardText.Replace('candidateColorError=0.000122070312','candidateColorError=0.1')
)) {
    Require ($mutation -cne $guardText) 'Guard mutation changes evidence'
    $rejected=$false; try{$null=Check $lines ($mutation -split "`n")}catch{$rejected=$true}
    Require $rejected 'False guard evidence rejected'
}
foreach($kind in @('NativeWaterCompareOnce','NativeWaterGuardCandidateFrame','NativeWaterNormalDiagnosticSummary','NativeWaterOriginalRestoreSummary')) {
    $selected=@($lines | Where-Object {$_ -match (' : '+$kind+' ') -and $_ -match 'frame=89035(?: |$)'})
    Require ($selected.Count -ge 1) 'Missing/duplicate negative source exists'
    $missing=@($lines | Where-Object {$_ -cne $selected[0]})
    foreach($bad in @(@{Rows=$missing},@{Rows=@($lines)+@($selected[0])})) {
        $rejected=$false; try{$null=Check $bad.Rows $guardLines}catch{$rejected=$true}
        Require $rejected 'Incomplete or duplicate capture rejected'
    }
}
Write-Output '[PASS] Both viewports retain original errors, exact source-owned LOD controls, sparse literal recovery, failed full-observer RGBA gate and rounded-candidate regressions; no viewport-only causal claim or production promotion'
Write-Output '[PASS] Equal-depth guard flips in both directions remain distinct from different fetched depths; false evidence plus missing/duplicate captures rejected'
Write-Output '[PASS] 72 original six-mip shared-input GPU sample pairs exact; both live LOD anchors and restores exact, selected normal discrepancy changes wave0 then wave2, not a universal wave1 or negative-LOD policy'
