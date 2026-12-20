# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$GpuPath=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_original_wave_uv_live_gpu_20261006.log'),[string]$LivePath='')
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){$r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value};return $r}
function One($lines,[string]$pattern){$a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Number($r,[string]$key){
    Require ($r.ContainsKey($key)) "Missing $key";$n=0.0
    Require ([double]::TryParse($r[$key],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) "Number $key"
    Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n) -and $n -ge 0) "Finite nonnegative $key";return $n
}
function CheckGpu($lines){
    $models=@($lines|Where-Object{$_ -match '^OriginalWaveUvModel '});Require ($models.Count -le 1) 'Unique GPU model'
    $identity=$models.Count -eq 1
    if($identity){$model=Fields $models[0];Require ($model.model -cin @('compact-snap-identity-v2','compact-anchored-delta-v3')) 'Known GPU model'
        if($model.model -ceq 'compact-anchored-delta-v3'){Need $model 'anchoredDeltaAdditive' '1'}else{Require (-not $model.ContainsKey('anchoredDeltaAdditive')) 'No mislabeled GPU delta'}
        foreach($k in @('originalHardwareUVPreservedWhenSnapIdentical','sameCandidatePS','testOnly')){Need $model $k '1'};Need $model 'productionAccepted' '0'}
    Require (@($lines|Where-Object{$_ -match 'FAIL|error C[0-9]|Warning: truncated'}).Count -eq 0) 'Complete strict GPU stdout'
    $r=One $lines '^\[PASS\] OriginalWaveUvLiveAdmission '
    Need $r 'positive' '1';Need $r 'rejected' '75';Need $r 'strictNinePlaneNegative' '1';Need $r 'exactD32AlphaFadeCoverage' '1'
    Need $r 'newErrorGate' '1';Need $r 'toleranceUnchanged' '.002';Need $r 'liveRGBUnproven' '1';Need $r 'productionAccepted' '0'
    Require (@($lines|Where-Object{$_ -match '^OriginalWaveUvLiveFixture '}).Count -eq 20) 'Four actual-runner fixtures times five phases'
    Require (@($lines|Where-Object{$_ -match '^\[PASS\] OriginalWaveUvLiveFixture '}).Count -eq 4) 'Four actual-runner summaries'
    foreach($f in @(0,7,8,9)){
        for($p=0;$p -lt 5;++$p){$r=One $lines "^OriginalWaveUvLiveFixture fixture=$f phase=$p "
            foreach($k in @('retired','retained','readable','syntheticBeforeAfter')){Need $r $k '1'};Need $r 'productionAccepted' '0'
            $mask=if($p -eq 3 -and $f -eq 7 -and -not $identity){'27'}elseif($p -eq 3 -and $f -eq 9){'8'}else{'511'};Need $r 'exactPlanes' $mask
        }
        $r=One $lines "^\[PASS\] OriginalWaveUvLiveFixture fixture=$f "
        foreach($k in @('negativesExact','restoreExact','exactD32','measured','invariants','syntheticBeforeAfter','liveGLRGBUnproven')){Need $r $k '1'}
        Need $r 'productionAccepted' '0'
        if($identity){Need $r 'pointPlanesComplete' '1';$n=Number $r 'pointPlanes';Require ($n -ge 1 -and $n -le 12 -and $n -eq [Math]::Floor($n)) 'Bounded complete point readbacks'}
    }
    $r=One $lines '^\[PASS\] OriginalWaveUvColor sourceNegatives='
    Need $r 'GPUFixtures' '10';Need $r 'rejectedColorBaselines' '0';Need $r 'debugLayerErrors' '0';Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
}
function CheckLive($lines){
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveUvSkipped'}).Count -eq 0) 'Skipped is not a completed measurement'
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveUvFrame v1 '}).Count -eq 5) 'Exactly five unique phases'
    $s=One $lines 'NativeWaterOriginalWaveUvSummary v1 '
    $identity=$s.ContainsKey('model')
    if($identity){Require ($s.model -cin @('compact-snap-identity-v2','compact-anchored-delta-v3')) 'Known live model';Need $s 'snapIdentityBypass' '1';Need $s 'pointPlanesComplete' '1'
        if($s.model -ceq 'compact-anchored-delta-v3'){Need $s 'anchoredDeltaAdditive' '1'}else{Require (-not $s.ContainsKey('anchoredDeltaAdditive')) 'No mislabeled live delta'}}
    $requests=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveUvRequest v1 '})
    if($requests.Count){Require ($requests.Count -eq 1) 'Unique one-off request';$request=Fields $requests[0];Need $request 'frame' $s.frame
        Need $request 'model' $s.model;Need $request 'diagnosticOnly' '1';Need $request 'productionAccepted' '0'}
    Need $s 'hr' '0x0'
    foreach($k in @('complete','originalNinePlanesExact','retainedNegativeNinePlanesExact','compiledInactiveNinePlanesExact',
        'originalNinePlanesRestoreExact','measured','compactPlanesOnly','sameCaptureFixedMask','originalNotRebased',
        'ninePlaneNegativeRequired','wholeFrameCompared','olderDiagnosticMatrixSkipped','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('submitted','uncertain','productionAccepted','parityCertified')){Need $s $k '0'};Need $s 'thresholdUnchanged' '.002'
    $extent='';$pixels=0;$active=0
    for($p=0;$p -lt 5;++$p){$r=One $lines "NativeWaterOriginalWaveUvFrame v1 .* phase=$p "
        Need $r 'frame' $s.frame;Need $r 'hr' '0x0';Need $r 'operation' 'retire'
        if($identity){Need $r 'model' $s.model}else{Require (-not $r.ContainsKey('model')) 'Consistent legacy model'}
        foreach($k in @('attempted','retired','retainedOriginalVSRootRasterTargets','readable','samePixelBytecodeForInactiveAndActive',
            'sceneExtentFromOriginalB0','clipPositionNotEdited','immutableOriginalBaseline','diagnosticOnly')){Need $r $k '1'}
        foreach($k in @('literalGLUVBound','productionAccepted','parityCertified')){Need $r $k '0'}
        Need $r 'originalPixelBodyRecompiled' ([string][int]($p -eq 2 -or $p -eq 3))
        Require ($r.extent -match '^([1-9][0-9]*),([1-9][0-9]*)$') 'Extent'
        Require ([int]$Matches[1] -le 4096 -and [int]$Matches[2] -le 4096) 'Bounded extent'
        if(!$p){$extent=$r.extent;$pixels=[int]$Matches[1]*[int]$Matches[2]}else{Need $r 'extent' $extent}
        $mask=Number $r 'exactPlaneBits';Require ($mask -eq [Math]::Floor($mask) -and $mask -le 511) 'Bounded plane mask'
        Need $r 'exactControl' ([string][int]($mask -eq 511))
        if($p -ne 3){Need $r 'exactPlaneBits' '511'}else{$active=[int]$mask}
    }
    foreach($k in @('changedDepth','alphaChanges','fadeChanges','changedRGB','outsideMaskChangedRGB','newMismatches','recoveredMismatches',
        'coverageAdded','coverageLost','baselineMismatches','candidateMismatches','baselineMissing','candidateMissing','maskPixels')){
        $n=Number $s $k;Require ($n -eq [Math]::Floor($n) -and $n -le $pixels) "Whole-image bounded count $k"
    }
    Require ((Number $s 'maskPixels') -gt 0) 'Nonvacuous immutable production change mask'
    foreach($k in @('maximumNativeDepthDelta','baselineMaximum','candidateMaximum')){$null=Number $s $k}
    Need $s 'exactDepth' ([string][int](($active -band 8) -ne 0))
    if($s.exactDepth -eq '1'){Need $s 'changedDepth' '0';Need $s 'maximumNativeDepthDelta' '0'}
    Require ((Number $s 'candidateMismatches') -eq (Number $s 'baselineMismatches')-(Number $s 'recoveredMismatches')+(Number $s 'newMismatches')) 'Paired mismatch accounting'
    $invariants=$s.exactDepth -eq '1'
    foreach($k in @('alphaChanges','fadeChanges','coverageAdded','coverageLost','outsideMaskChangedRGB')){$invariants=$invariants -and (Number $s $k) -eq 0}
    Need $s 'invariantsAccepted' ([string][int]$invariants)
    $improved=$invariants -and (Number $s 'newMismatches') -eq 0 -and (Number $s 'recoveredMismatches') -gt 0 -and
        (Number $s 'candidateMismatches') -lt (Number $s 'baselineMismatches') -and (Number $s 'candidateMaximum') -le (Number $s 'baselineMaximum')
    Need $s 'rgbImprovementAccepted' ([string][int]$improved)
    if($identity){
        $count=Number $s 'pointPlaneCount';Require ($count -ge 1 -and $count -le 12 -and $count -eq [Math]::Floor($count)) 'Bounded point-plane count'
        $outside=Number $s 'outsideMaskMaximumRGBDelta';if((Number $s 'outsideMaskChangedRGB') -eq 0){Require ($outside -eq 0) 'No invented outside delta'}
        $terms=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveUvTerms v1 '});Require ($terms.Count -eq $count*8) 'Complete eight-plane point packets'
        $seen=@{}
        for($location=0;$location -lt $count;++$location){$pixel=''
            foreach($plane in @('diffuse','specular','normal','refraction','direct','reflection','direct-factors','highlight')){
                $r=One $terms "NativeWaterOriginalWaveUvTerms v1 .* location=$location .* plane=$plane "
                Need $r 'frame' $s.frame;Need $r 'model' $s.model
                foreach($k in @('originalNinePlaneCopies','retired','controlsAccepted','restoreAccepted','bottomRowFirst','diagnosticOnly')){Need $r $k '1'}
                Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
                Require ($r.pixel -match '^([0-9]+),([0-9]+)$') 'Point coordinates';$xy=$r.pixel.Split(',');$wh=$extent.Split(',')
                Require ([int]$xy[0] -lt [int]$wh[0] -and [int]$xy[1] -lt [int]$wh[1]) 'Point inside extent'
                if(!$pixel){$pixel=$r.pixel;Require (-not $seen.ContainsKey($pixel)) 'Deduplicated points';$seen[$pixel]=$true}else{Need $r 'pixel' $pixel}
                $bits=@();foreach($key in @('baseline','candidate')){$values=$r[$key].Split(',');Require ($values.Count -eq 4) 'Four literal components'
                    $row=@();foreach($v in $values){$n=0.0;Require ([double]::TryParse($v,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Numeric literal term'
                        $f=[single]$n;Require (-not [single]::IsNaN($f) -and -not [single]::IsInfinity($f)) 'Finite float32 term'
                        $row+=[BitConverter]::ToInt32([BitConverter]::GetBytes($f),0)};$bits+=($row -join ',')}
                Need $r 'exactBits' ([string][int]($bits[0] -ceq $bits[1]))
            }
        }
    }
}
$gpu=@(Get-Content -LiteralPath $GpuPath);CheckGpu $gpu;$negatives=0;$text=$gpu -join "`n"
foreach($pair in @(@('rejected=75','rejected=74'),@('exactPlanes=511','exactPlanes=510'),@('retired=1','retired=0'),
    @('retained=1','retained=0'),@('readable=1','readable=0'),@('restoreExact=1','restoreExact=0'),@('negativesExact=1','negativesExact=0'),
    @('exactD32=1','exactD32=0'),@('syntheticBeforeAfter=1','syntheticBeforeAfter=0'),@('liveGLRGBUnproven=1','liveGLRGBUnproven=0'),
    @('toleranceUnchanged=.002','toleranceUnchanged=.003'),@('debugLayerErrors=0','debugLayerErrors=1'),@('productionAccepted=0','productionAccepted=1'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'GPU mutation changed evidence'
    $failed=$false;try{CheckGpu ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject mutated GPU evidence';++$negatives
}
foreach($pattern in @('^OriginalWaveUvLiveFixture fixture=7 phase=2 ','^\[PASS\] OriginalWaveUvLiveFixture fixture=8 ')){
    foreach($kind in @('missing','duplicate')){
        $bad=if($kind -eq 'missing'){@($gpu|Where-Object{$_ -notmatch $pattern})}else{$gpu+@($gpu|Where-Object{$_ -match $pattern})}
        $failed=$false;try{CheckGpu $bad}catch{$failed=$true};Require $failed 'Unique required GPU row';++$negatives
    }
}
# Synthetic protocol records are ONLY a parser/admission test, not live evidence.
$sample=@();for($p=0;$p -lt 5;++$p){$mask=if($p -eq 3){8}else{511}
    $sample+="NativeWaterOriginalWaveUvFrame v1 frame=7 extent=17,16 phase=$p attempted=1 operation=retire hr=0x0 retired=1 retainedOriginalVSRootRasterTargets=1 readable=1 exactPlaneBits=$mask exactControl=$([int]($mask -eq 511)) samePixelBytecodeForInactiveAndActive=1 originalPixelBodyRecompiled=$([int]($p -eq 2 -or $p -eq 3)) sceneExtentFromOriginalB0=1 clipPositionNotEdited=1 literalGLUVBound=0 immutableOriginalBaseline=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
}
$sample+='NativeWaterOriginalWaveUvSummary v1 frame=7 hr=0x0 complete=1 originalNinePlanesExact=1 retainedNegativeNinePlanesExact=1 compiledInactiveNinePlanesExact=1 originalNinePlanesRestoreExact=1 measured=1 invariantsAccepted=1 rgbImprovementAccepted=1 exactDepth=1 changedDepth=0 maximumNativeDepthDelta=0 alphaChanges=0 fadeChanges=0 changedRGB=1 outsideMaskChangedRGB=0 newMismatches=0 recoveredMismatches=1 coverageAdded=0 coverageLost=0 baselineMaximum=.01 candidateMaximum=.005 baselineMismatches=2 candidateMismatches=1 baselineMissing=0 candidateMissing=0 maskPixels=4 submitted=0 uncertain=0 compactPlanesOnly=1 sameCaptureFixedMask=1 originalNotRebased=1 ninePlaneNegativeRequired=1 thresholdUnchanged=.002 wholeFrameCompared=1 olderDiagnosticMatrixSkipped=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
CheckLive $sample
$rejected=@($sample|ForEach-Object{$_.Replace('invariantsAccepted=1','invariantsAccepted=0').Replace('rgbImprovementAccepted=1','rgbImprovementAccepted=0').Replace('alphaChanges=0','alphaChanges=1')});CheckLive $rejected
$text=$sample -join "`n"
foreach($pair in @(@('retired=1','retired=0'),@('readable=1','readable=0'),@('retainedOriginalVSRootRasterTargets=1','retainedOriginalVSRootRasterTargets=0'),
    @('exactPlaneBits=511','exactPlaneBits=510'),@('samePixelBytecodeForInactiveAndActive=1','samePixelBytecodeForInactiveAndActive=0'),
    @('originalPixelBodyRecompiled=1','originalPixelBodyRecompiled=0'),@('extent=17,16','extent=4097,16'),@('literalGLUVBound=0','literalGLUVBound=1'),
    @('compiledInactiveNinePlanesExact=1','compiledInactiveNinePlanesExact=0'),@('originalNinePlanesRestoreExact=1','originalNinePlanesRestoreExact=0'),
    @('immutableOriginalBaseline=1','immutableOriginalBaseline=0'),@('originalNotRebased=1','originalNotRebased=0'),@('submitted=0','submitted=1'),
    @('uncertain=0','uncertain=1'),@('maskPixels=4','maskPixels=0'),@('candidateMaximum=.005','candidateMaximum=NaN'),
    @('candidateMismatches=1','candidateMismatches=2'),@('alphaChanges=0','alphaChanges=1'),@('fadeChanges=0','fadeChanges=1'),
    @('outsideMaskChangedRGB=0','outsideMaskChangedRGB=1'),@('coverageAdded=0','coverageAdded=1'),@('changedDepth=0','changedDepth=1'),
    @('thresholdUnchanged=.002','thresholdUnchanged=.003'),@('wholeFrameCompared=1','wholeFrameCompared=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Protocol mutation changed evidence'
    $failed=$false;try{CheckLive ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject mutated protocol';++$negatives
}
foreach($pattern in @('NativeWaterOriginalWaveUvFrame v1 .* phase=2 ','NativeWaterOriginalWaveUvSummary v1 ')){
    foreach($kind in @('missing','duplicate')){
        $bad=if($kind -eq 'missing'){@($sample|Where-Object{$_ -notmatch $pattern})}else{$sample+@($sample|Where-Object{$_ -match $pattern})}
        $failed=$false;try{CheckLive $bad}catch{$failed=$true};Require $failed 'Unique required protocol row';++$negatives
    }
}
# v2 point records are parser tests, not an invented live capture.
$v2=@($sample|ForEach-Object{$_.Replace('v1 frame=7 ','v1 frame=7 model=compact-snap-identity-v2 ')})
$v2=@($v2|ForEach-Object{if($_ -match 'Summary v1 '){$_+' snapIdentityBypass=1 pointPlaneCount=1 pointPlanesComplete=1 outsideMaskMaximumRGBDelta=0'}else{$_}})
$v2+='NativeWaterOriginalWaveUvRequest v1 frame=7 model=compact-snap-identity-v2 diagnosticOnly=1 productionAccepted=0'
foreach($plane in @('diffuse','specular','normal','refraction','direct','reflection','direct-factors','highlight')){
    $v2+="NativeWaterOriginalWaveUvTerms v1 frame=7 model=compact-snap-identity-v2 location=0 pixel=1,2 plane=$plane baseline=.5,0,-.125,1 candidate=.5,0,-.125,1 exactBits=1 originalNinePlaneCopies=1 retired=1 controlsAccepted=1 restoreAccepted=1 bottomRowFirst=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
}
CheckLive $v2;$v2text=$v2 -join "`n"
foreach($pair in @(@('compact-snap-identity-v2','unknown-model'),@('snapIdentityBypass=1','snapIdentityBypass=0'),
    @('pointPlanesComplete=1','pointPlanesComplete=0'),@('pointPlaneCount=1','pointPlaneCount=2'),
    @('outsideMaskMaximumRGBDelta=0','outsideMaskMaximumRGBDelta=.001'),@('pixel=1,2','pixel=17,2'),
    @('exactBits=1','exactBits=0'),@('originalNinePlaneCopies=1','originalNinePlaneCopies=0'),
    @('candidate=.5,0,-.125,1','candidate=.51,0,-.125,1'),@('candidate=.5,0,-.125,1','candidate=.5,0,NaN,1'),
    @('location=0','location=1'),@('restoreAccepted=1','restoreAccepted=0'))){
    $bad=$v2text.Replace($pair[0],$pair[1]);Require ($bad -cne $v2text) 'v2 mutation changed evidence'
    $failed=$false;try{CheckLive ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject v2 mutation';++$negatives
}
$terms=@($v2|Where-Object{$_ -match 'Terms v1 .* plane=highlight '})
foreach($bad in @(@($v2|Where-Object{$_ -notmatch 'Terms v1 .* plane=highlight '}),@($v2+$terms))){
    $failed=$false;try{CheckLive $bad}catch{$failed=$true};Require $failed 'Unique complete eight-plane record';++$negatives
}
# A newer request with no results must not select an older successful frame.
$v3=@($v2|ForEach-Object{$_.Replace('compact-snap-identity-v2','compact-anchored-delta-v3')})
$v3=@($v3|ForEach-Object{if($_ -match 'Summary v1 '){$_+' anchoredDeltaAdditive=1'}else{$_}})
CheckLive $v3;$v3text=$v3 -join "`n"
foreach($pair in @(@('anchoredDeltaAdditive=1','anchoredDeltaAdditive=0'),@(' anchoredDeltaAdditive=1',''),
    @('compact-anchored-delta-v3','unknown-delta-model'),@('compact-anchored-delta-v3','compact-snap-identity-v2'),
    @('pointPlanesComplete=1','pointPlanesComplete=0'))){
    $bad=$v3text.Replace($pair[0],$pair[1]);Require ($bad -cne $v3text) 'v3 mutation changed evidence'
    $failed=$false;try{CheckLive ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject v3 mutation';++$negatives
}
$mixed=@($v3|ForEach-Object{if($_ -match 'Frame v1 .* phase=2 '){$_.Replace('compact-anchored-delta-v3','compact-snap-identity-v2')}else{$_}})
Require (($mixed -join "`n") -cne $v3text) 'Mixed v3 model changed evidence'
$failed=$false;try{CheckLive $mixed}catch{$failed=$true};Require $failed 'Reject mixed v3 phase model';++$negatives
$interrupted=$v2+'NativeWaterOriginalWaveUvRequest v1 frame=8 model=compact-snap-identity-v2 diagnosticOnly=1 productionAccepted=0'
$last=Fields $interrupted[-1];$latestRows=@($interrupted|Where-Object{(Fields $_).frame -ceq $last.frame})
$failed=$false;try{CheckLive $latestRows}catch{$failed=$true};Require $failed 'Latest incomplete request is not older agreement';++$negatives
Write-Output "[PASS] Actual private frame runner: four GPU fixtures, five phases, exact negative/restoration/D32; 75 C++ gate negatives; $negatives GPU/protocol mutation controls; synthetic evidence only"
if($LivePath){
    $all=@(Get-Content -LiteralPath $LivePath|Where-Object{$_ -match 'NativeWaterOriginalWaveUv(?:Frame|Summary|Skipped|Request|Terms) v1 '})
    Require ($all.Count -gt 0) 'No private wave-UV measurement rows';$latest=Fields $all[-1]
    $rows=@($all|Where-Object{(Fields $_).frame -ceq $latest.frame});CheckLive $rows
    $s=One $rows 'NativeWaterOriginalWaveUvSummary v1 '
    Write-Output "[PASS] Latest live frame=$($s.frame) controls/restore admitted; measured invariants=$($s.invariantsAccepted) RGB-improvement=$($s.rgbImprovementAccepted); production/parity not accepted"
}
