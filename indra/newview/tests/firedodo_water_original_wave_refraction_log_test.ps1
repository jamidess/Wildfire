# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$GpuPath=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_original_wave_refraction_gpu_20261006.log'),[string]$LivePath='',[switch]$Packed,[switch]$NormalTail)
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){$r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value};return $r}
function One($lines,[string]$pattern){$a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function CheckModel($s){
    Require ($s.model -cin @('controlled-refraction-v1','controlled-refraction-v2','controlled-refraction-v3')) 'Known observer model'
    if($s.model -cin @('controlled-refraction-v2','controlled-refraction-v3')){
        Need $s 'observerTransport' 'packed-eligible-v2';Need $s 'exportOffGsBytecodeExact' '2'
    }
    if($s.model -ceq 'controlled-refraction-v3'){Need $s 'normalOutputSchedule' 'tail-v3'}
}
function CheckGpu($lines){
    Require (@($lines|Where-Object{$_ -match 'FAIL|error C\d|Warning: truncated'}).Count -eq 0) 'Complete GPU evidence'
    $r=One $lines '^\[PASS\] OriginalWaveRefractionAdmission ';Need $r 'rejected' '92'
    foreach($k in @('ninePlaneNegative','threeMRTAndD32','bothRestores')){Need $r $k '1'};Need $r 'productionAccepted' '0'
    $r=One $lines '^\[PASS\] OriginalWaveRefractionSource ';Need $r 'rejected' $(if($NormalTail){'10'}else{'6'});Need $r 'privateOnly' '1';Need $r 'productionAccepted' '0'
    if($NormalTail){
        $r=One $lines '^\[PASS\] OriginalWaveRefractionNormalTail '
        foreach($k in @('assignmentMoves','equationUnchanged','geometrySourceExact','normalWrites')){Need $r $k '1'}
        Need $r 'preciseAdded' '0';Need $r 'productionAccepted' '0'
    }
    Require (@($lines|Where-Object{$_ -match '^OriginalWaveRefractionLiveFixture '}).Count -eq 28) 'Four seven-phase GPU measurements'
    Require (@($lines|Where-Object{$_ -match '^\[PASS\] OriginalWaveRefractionLiveFixture '}).Count -eq 4) 'Four complete GPU summaries'
    foreach($fixture in @(0,7,8,9)){
        for($phase=0;$phase -lt 7;++$phase){$r=One $lines "^OriginalWaveRefractionLiveFixture fixture=$fixture phase=$phase "
            Need $r 'exactPlanes' $(if($phase -in @(3,4)){'15'}else{'511'})
            foreach($k in @('retired','retained','readable','syntheticOnly')){Need $r $k '1'};Need $r 'productionAccepted' '0'
        }
        $r=One $lines "^\[PASS\] OriginalWaveRefractionLiveFixture fixture=$fixture "
        Need $r 'points' $(if($fixture -eq 9){'9'}else{'1'})
        foreach($k in @('interpretable','sameCandidateCopies','liveLookupUnproven')){Need $r $k '1'};Need $r 'productionAccepted' '0'
    }
    $r=One $lines '^\[PASS\] OriginalWaveUvColor sourceNegatives='
    Need $r 'debugLayerErrors' '0';Need $r 'GPUFixtures' '10';Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
    if($Packed){
        $r=One $lines '^\[PASS\] OriginalWaveRefractionSignature '
        Need $r 'parameters' '28';Need $r 'gsOutputAndPsInputExact' '1';Need $r 'extraVaryings' '0'
        Need $r 'packedEligibility' '1';Need $r 'exportOffGsBytecodeExact' '2';Need $r 'arithmeticAgreementUnproven' '1';Need $r 'productionAccepted' '0'
        Require (@($lines|Where-Object{$_ -match '^OriginalWaveRefractionStress '}).Count -eq 12) 'Twelve unique rotated-basis stress fixtures'
        for($fixture=0;$fixture -lt 12;++$fixture){$r=One $lines "^OriginalWaveRefractionStress fixture=$fixture "
            foreach($k in @('deltaInactiveExact','observerOriginalExact','observerDeltaExact','originalRestoreExact')){Need $r $k '511'}
            Need $r 'variedBasis' '1';Need $r 'fractionalPerspective' '1';Need $r 'lookupPublished' '0';Need $r 'productionAccepted' '0'
        }
        $r=One $lines '^\[PASS\] OriginalWaveRefractionStress '
        Need $r 'fixtures' '12';Need $r 'observerRejected' '0';Need $r 'originalNegativesAndRestoresExact' '511'
        Need $r 'lookupPublished' '0';Need $r 'syntheticOnly' '1';Need $r 'productionAccepted' '0'
    }
}
function Values([string]$text){$values=$text.Split(',');Require ($values.Count -eq 4) 'Four observer components';$bits=@()
    foreach($v in $values){$n=0.0;Require ([double]::TryParse($v,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$n)) 'Numeric observer value'
        $f=[single]$n;Require (-not [single]::IsNaN($f) -and -not [single]::IsInfinity($f)) 'Finite float32 observer value'
        $bits+=[BitConverter]::ToInt32([BitConverter]::GetBytes($f),0)};return ($bits -join ',')
}
function CheckLive($lines){
    $s=One $lines 'NativeWaterOriginalWaveRefractionSummary v1 '
    CheckModel $s;Need $s 'parentModel' 'compact-anchored-delta-v3';Need $s 'hr' '0x0'
    foreach($k in @('complete','negativesAccepted','originalRestoreExact','deltaRestoreExact','mainAndD32Exact','pointsComplete','interpretable',
        'sameObserverPS','candidateCopiesFromOriginalPhase3','originalNotRebased','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('submitted','uncertain','literalGLUVBound','productionAccepted','parityCertified')){Need $s $k '0'}
    Require ($s.extent -cmatch '^(\d+),(\d+)$') 'Extent';$width=[int]$Matches[1];$height=[int]$Matches[2]
    Require ($width -gt 0 -and $height -gt 0 -and $width -le 4096 -and $height -le 4096) 'Bounded extent'
    Require ($s.pointCount -cmatch '^\d+$') 'Integer point count';$count=[int]$s.pointCount;Require ($count -ge 1 -and $count -le 12) 'Bounded point count'
    $parent=One $lines 'NativeWaterOriginalWaveUvSummary v1 ';Need $parent 'frame' $s.frame;Need $parent 'model' $s.parentModel
    foreach($k in @('complete','originalNinePlanesExact','retainedNegativeNinePlanesExact','compiledInactiveNinePlanesExact',
        'originalNinePlanesRestoreExact','measured','pointPlanesComplete','originalNotRebased')){Need $parent $k '1'}
    Need $parent 'pointPlaneCount' $s.pointCount;Need $parent 'productionAccepted' '0';Need $parent 'parityCertified' '0'
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionPhase v1 '}).Count -eq 7) 'Seven unique phases'
    for($phase=0;$phase -lt 7;++$phase){$r=One $lines "NativeWaterOriginalWaveRefractionPhase v1 .* phase=$phase "
        Need $r 'frame' $s.frame;Need $r 'operation' 'retire';Need $r 'hr' '0x0'
        foreach($k in @('attempted','retired','retainedOriginalVSRootRasterTargets','readable','sameObserverPS','diagnosticOnly')){Need $r $k '1'}
        foreach($k in @('productionAccepted','parityCertified')){Need $r $k '0'}
        $delta=$phase -in @(2,4,5);$export=$phase -in @(3,4);$bits=if($export){15}else{511}
        Need $r 'reference' $(if($delta){'retired-original-body-delta'}else{'immutable-original'})
        Need $r 'waveDeltaEnabled' ([string][int]$delta);Need $r 'exportEnabled' ([string][int]$export);Need $r 'requiredPlaneBits' ([string]$bits)
        Require ($r.exactPlaneBits -cmatch '^\d+$') 'Integer plane bits';$actual=[int]$r.exactPlaneBits
        Require ($actual -le 511 -and ($actual -band $bits) -eq $bits) 'Required exact planes, no fabricated extra bits'
    }
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionPoint v1 '}).Count -eq $count*5) 'Complete paired observer packets'
    $seen=@{};for($location=0;$location -lt $count;++$location){
        $origin=One $lines "NativeWaterOriginalWaveUvTerms v1 .* location=$location .* plane=diffuse "
        Require ($origin.pixel -cmatch '^(\d+),(\d+)$') 'Original location';$x=[int]$Matches[1];$y=[int]$Matches[2]
        Require ($x -lt $width -and $y -lt $height -and -not $seen.ContainsKey($origin.pixel)) 'Bounded deduplicated paired locations';$seen[$origin.pixel]=$true
        foreach($plane in @('reference-prewarp','pre-post-guard','depth-z','fade-guard','chromatic-uv')){
            $r=One $lines "NativeWaterOriginalWaveRefractionPoint v1 .* location=$location .* plane=$plane "
            Need $r 'frame' $s.frame;Need $r 'pixel' $origin.pixel
            foreach($k in @('sameCapture','retired','controlsAccepted','restoreAccepted','mainAndD32Exact','bottomRowFirst','observerOnly','diagnosticOnly')){Need $r $k '1'}
            foreach($k in @('literalGLUVBound','productionAccepted','parityCertified')){Need $r $k '0'}
            Need $r 'exactBits' ([string][int]((Values $r.baseline) -ceq (Values $r.candidate)))
        }
    }
}
function CheckRejected($lines){
    # A completed negative-control rejection is evidence of observer collateral,
    # NOT accepted lookup data. Require skipped exports, no packets and exact
    # restoration of BOTH immutable references; never lower the positive gate.
    $s=One $lines 'NativeWaterOriginalWaveRefractionSummary v1 '
    CheckModel $s;Need $s 'parentModel' 'compact-anchored-delta-v3';Need $s 'hr' '0x0'
    foreach($k in @('complete','originalRestoreExact','deltaRestoreExact','sameObserverPS','candidateCopiesFromOriginalPhase3','originalNotRebased','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('negativesAccepted','mainAndD32Exact','pointsComplete','pointCount','interpretable','submitted','uncertain','literalGLUVBound','productionAccepted','parityCertified')){Need $s $k '0'}
    $parent=One $lines 'NativeWaterOriginalWaveUvSummary v1 ';Need $parent 'frame' $s.frame;Need $parent 'model' $s.parentModel
    foreach($k in @('complete','originalNinePlanesExact','retainedNegativeNinePlanesExact','compiledInactiveNinePlanesExact','originalNinePlanesRestoreExact','measured','pointPlanesComplete','originalNotRebased')){Need $parent $k '1'}
    Need $parent 'productionAccepted' '0';Need $parent 'parityCertified' '0'
    Require ($s.extent -cmatch '^(\d+),(\d+)$') 'Rejected extent'
    Require ([int]$Matches[1] -gt 0 -and [int]$Matches[2] -gt 0 -and [int]$Matches[1] -le 4096 -and [int]$Matches[2] -le 4096) 'Bounded rejected extent'
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionPoint v1 '}).Count -eq 0) 'No interpreted observer packets after failed negative'
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionPhase v1 '}).Count -eq 7) 'Seven rejected-measurement phase rows'
    $failedNegatives=0
    for($phase=0;$phase -lt 7;++$phase){$r=One $lines "NativeWaterOriginalWaveRefractionPhase v1 .* phase=$phase "
        Need $r 'frame' $s.frame;Need $r 'sameObserverPS' '1';Need $r 'diagnosticOnly' '1'
        Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
        $delta=$phase -in @(2,4,5);$export=$phase -in @(3,4)
        Need $r 'reference' $(if($delta){'retired-original-body-delta'}else{'immutable-original'})
        Need $r 'waveDeltaEnabled' ([string][int]$delta);Need $r 'exportEnabled' ([string][int]$export)
        Need $r 'requiredPlaneBits' $(if($export){'15'}else{'511'})
        if($export){
            Need $r 'operation' 'negative-control-rejected';Need $r 'hr' '0x8000ffff'
            foreach($k in @('attempted','retired','retainedOriginalVSRootRasterTargets','readable','exactPlaneBits')){Need $r $k '0'}
        }else{
            Need $r 'operation' 'retire';Need $r 'hr' '0x0'
            foreach($k in @('attempted','retired','retainedOriginalVSRootRasterTargets','readable')){Need $r $k '1'}
            Require ($r.exactPlaneBits -cmatch '^\d+$') 'Rejected integer plane bits';$bits=[int]$r.exactPlaneBits
            Require ($bits -le 511) 'No fabricated rejected plane bits'
            if($phase -in @(1,2)){if($bits -ne 511){++$failedNegatives}}else{Need $r 'exactPlaneBits' '511'}
        }
    }
    Require ($failedNegatives -gt 0) 'At least one actual nine-plane observer negative failed'
}
function LatestRows($lines){
    $all=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWave(?:Uv|Refraction)\w* v1 '});Require ($all.Count -gt 0) 'No measurement'
    $last=Fields $all[-1];return @($all|Where-Object{(Fields $_).frame -ceq $last.frame})
}
Require (-not $NormalTail -or $Packed) 'Normal-tail requires packed transport proof'
$gpu=@(Get-Content -LiteralPath $GpuPath);CheckGpu $gpu;$negatives=0;$gpuText=$gpu -join "`n"
$sourceMutation=if($NormalTail){@('rejected=10','rejected=9')}else{@('rejected=6','rejected=5')}
foreach($pair in @(@('rejected=92','rejected=91'),$sourceMutation,@('exactPlanes=511','exactPlanes=510'),
    @('exactPlanes=15','exactPlanes=7'),@('retired=1','retired=0'),@('retained=1','retained=0'),@('readable=1','readable=0'),
    @('points=9','points=1'),@('sameCandidateCopies=1','sameCandidateCopies=0'),@('liveLookupUnproven=1','liveLookupUnproven=0'),
    @('debugLayerErrors=0','debugLayerErrors=1'),@('productionAccepted=0','productionAccepted=1'))){
    $bad=$gpuText.Replace($pair[0],$pair[1]);Require ($bad -cne $gpuText) 'GPU mutation changed evidence';$failed=$false
    try{CheckGpu ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject corrupted GPU evidence';++$negatives
}
if($NormalTail){
    foreach($pair in @(@('assignmentMoves=1','assignmentMoves=0'),@('equationUnchanged=1','equationUnchanged=0'),
        @('geometrySourceExact=1','geometrySourceExact=0'),@('normalWrites=1','normalWrites=2'),@('preciseAdded=0','preciseAdded=1'))){
        $bad=$gpuText.Replace($pair[0],$pair[1]);Require ($bad -cne $gpuText) 'Normal-tail GPU mutation changed evidence';$failed=$false
        try{CheckGpu ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject changed normal equation/schedule evidence';++$negatives
    }
    foreach($mode in @('missing','duplicate')){
        $pattern='^\[PASS\] OriginalWaveRefractionNormalTail '
        $bad=if($mode -eq 'missing'){@($gpu|Where-Object{$_ -notmatch $pattern})}else{@($gpu)+@($gpu|Where-Object{$_ -match $pattern})}
        $failed=$false;try{CheckGpu $bad}catch{$failed=$true};Require $failed 'Reject absent/duplicate normal-tail source proof';++$negatives
    }
}
if($Packed){
    foreach($pair in @(@('exportOffGsBytecodeExact=2','exportOffGsBytecodeExact=1'),@('extraVaryings=0','extraVaryings=1'),
        @('gsOutputAndPsInputExact=1','gsOutputAndPsInputExact=0'),@('observerOriginalExact=511','observerOriginalExact=346'),
        @('observerDeltaExact=511','observerDeltaExact=346'),@('deltaInactiveExact=511','deltaInactiveExact=510'),
        @('originalRestoreExact=511','originalRestoreExact=510'),@('lookupPublished=0','lookupPublished=1'))){
        $bad=$gpuText.Replace($pair[0],$pair[1]);Require ($bad -cne $gpuText) 'Packed GPU mutation changed evidence';$failed=$false
        try{CheckGpu ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject packed GPU corruption';++$negatives
    }
    foreach($pattern in @('^\[PASS\] OriginalWaveRefractionSignature ','^OriginalWaveRefractionStress fixture=11 ')){
        foreach($mode in @('missing','duplicate')){$bad=if($mode -eq 'missing'){@($gpu|Where-Object{$_ -notmatch $pattern})}else{@($gpu)+@($gpu|Where-Object{$_ -match $pattern})}
            $failed=$false;try{CheckGpu $bad}catch{$failed=$true};Require $failed 'Reject missing/duplicate packed evidence';++$negatives
        }
    }
}
# Synthetic protocol is a parser test ONLY, not a fabricated live capture.
$sample=@('NativeWaterOriginalWaveUvSummary v1 frame=7 model=compact-anchored-delta-v3 complete=1 originalNinePlanesExact=1 retainedNegativeNinePlanesExact=1 compiledInactiveNinePlanesExact=1 originalNinePlanesRestoreExact=1 measured=1 pointPlanesComplete=1 originalNotRebased=1 pointPlaneCount=1 productionAccepted=0 parityCertified=0',
    'NativeWaterOriginalWaveUvTerms v1 frame=7 location=0 pixel=1,2 plane=diffuse baseline=0,0,0,1 candidate=0,0,0,1')
for($phase=0;$phase -lt 7;++$phase){$delta=$phase -in @(2,4,5);$export=$phase -in @(3,4);$bits=if($export){15}else{511}
    $ref=if($delta){'retired-original-body-delta'}else{'immutable-original'}
    $sample+="NativeWaterOriginalWaveRefractionPhase v1 frame=7 phase=$phase reference=$ref exportEnabled=$([int]$export) waveDeltaEnabled=$([int]$delta) attempted=1 operation=retire hr=0x0 retired=1 retainedOriginalVSRootRasterTargets=1 readable=1 exactPlaneBits=$bits requiredPlaneBits=$bits sameObserverPS=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
}
$sample+='NativeWaterOriginalWaveRefractionSummary v1 frame=7 model=controlled-refraction-v1 parentModel=compact-anchored-delta-v3 extent=17,16 hr=0x0 complete=1 negativesAccepted=1 originalRestoreExact=1 deltaRestoreExact=1 mainAndD32Exact=1 pointsComplete=1 pointCount=1 interpretable=1 submitted=0 uncertain=0 sameObserverPS=1 candidateCopiesFromOriginalPhase3=1 originalNotRebased=1 literalGLUVBound=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
foreach($plane in @('reference-prewarp','pre-post-guard','depth-z','fade-guard','chromatic-uv')){
    $sample+="NativeWaterOriginalWaveRefractionPoint v1 frame=7 location=0 pixel=1,2 plane=$plane baseline=.5,0,-.125,1 candidate=.5,0,-.125,1 exactBits=1 sameCapture=1 retired=1 controlsAccepted=1 restoreAccepted=1 mainAndD32Exact=1 bottomRowFirst=1 observerOnly=1 literalGLUVBound=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
};CheckLive $sample;$text=$sample -join "`n"
foreach($pair in @(@('sameObserverPS=1','sameObserverPS=0'),@('candidateCopiesFromOriginalPhase3=1','candidateCopiesFromOriginalPhase3=0'),
    @('originalNotRebased=1','originalNotRebased=0'),@('exactPlaneBits=511','exactPlaneBits=510'),@('exactPlaneBits=15','exactPlaneBits=7'),
    @('requiredPlaneBits=15','requiredPlaneBits=7'),@('reference=immutable-original','reference=retired-original-body-delta'),
    @('retired=1','retired=0'),@('readable=1','readable=0'),@('hr=0x0','hr=0x1'),@('deltaRestoreExact=1','deltaRestoreExact=0'),
    @('interpretable=1','interpretable=0'),@('pointCount=1','pointCount=2'),@('extent=17,16','extent=4097,16'),
    @('pixel=1,2','pixel=17,2'),@('exactBits=1','exactBits=0'),@('candidate=.5,0,-.125,1','candidate=.5,NaN,-.125,1'),
    @('candidate=.5,0,-.125,1','candidate=.51,0,-.125,1'),@('submitted=0','submitted=1'),@('uncertain=0','uncertain=1'),
    @('productionAccepted=0','productionAccepted=1'),@('literalGLUVBound=0','literalGLUVBound=1'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Protocol mutation changed evidence';$failed=$false
    try{CheckLive ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject corrupted protocol';++$negatives
}
foreach($pattern in @('RefractionPhase v1 .* phase=2 ','RefractionPoint v1 .* plane=depth-z ','RefractionSummary v1 ')){
    foreach($mode in @('missing','duplicate')){$bad=if($mode -eq 'missing'){@($sample|Where-Object{$_ -notmatch $pattern})}else{@($sample)+@($sample|Where-Object{$_ -match $pattern})}
        $failed=$false;try{CheckLive $bad}catch{$failed=$true};Require $failed 'Reject missing/duplicate protocol row';++$negatives}
}
$incomplete=@($sample)+@('NativeWaterOriginalWaveUvRequest v1 frame=8 model=compact-anchored-delta-v3 diagnosticOnly=1 productionAccepted=0')
$failed=$false;try{CheckLive (LatestRows $incomplete)}catch{$failed=$true};Require $failed 'Latest incomplete request cannot reuse older observer data';++$negatives
# Synthetic fail-closed observer protocol, not an invented successful capture.
$rejected=@($sample|Where-Object{$_ -notmatch 'NativeWaterOriginalWaveRefractionPoint v1 '}|ForEach-Object{
    if($_ -match 'RefractionSummary v1 '){$_.Replace('negativesAccepted=1','negativesAccepted=0').Replace('mainAndD32Exact=1','mainAndD32Exact=0').Replace('pointsComplete=1','pointsComplete=0').Replace('pointCount=1','pointCount=0').Replace('interpretable=1','interpretable=0')}
    elseif($_ -match 'RefractionPhase v1 .* phase=[12] '){$_.Replace('exactPlaneBits=511','exactPlaneBits=346')}
    elseif($_ -match 'RefractionPhase v1 .* phase=[34] '){$_.Replace('operation=retire','operation=negative-control-rejected').Replace('hr=0x0','hr=0x8000ffff').Replace('attempted=1','attempted=0').Replace('retired=1','retired=0').Replace('retainedOriginalVSRootRasterTargets=1','retainedOriginalVSRootRasterTargets=0').Replace('readable=1','readable=0').Replace('exactPlaneBits=15','exactPlaneBits=0')}
    else{$_}
});CheckRejected $rejected;$rejectedText=$rejected -join "`n"
foreach($pair in @(@('exactPlaneBits=346','exactPlaneBits=511'),@('exactPlaneBits=511','exactPlaneBits=510'),
    @('pointCount=0','pointCount=1'),@('interpretable=0','interpretable=1'),@('originalRestoreExact=1','originalRestoreExact=0'),
    @('deltaRestoreExact=1','deltaRestoreExact=0'),@('operation=negative-control-rejected','operation=retire'),
    @('hr=0x8000ffff','hr=0x0'),@('submitted=0','submitted=1'),@('uncertain=0','uncertain=1'))){
    $bad=$rejectedText.Replace($pair[0],$pair[1]);Require ($bad -cne $rejectedText) 'Rejected protocol mutation changed evidence';$failed=$false
    try{CheckRejected ($bad -split "`n")}catch{$failed=$true};Require $failed 'Reject malformed fail-closed measurement';++$negatives
}
$bad=@($rejected)+@($sample|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionPoint v1 .* plane=depth-z '})
$failed=$false;try{CheckRejected $bad}catch{$failed=$true};Require $failed 'Failed negative cannot publish observer evidence';++$negatives
# v2 changes ONLY transport/provenance, never the nine-plane or publication gate.
foreach($kind in @('positive','rejected')){
    $v2=if($kind -eq 'positive'){$text}else{$rejectedText}
    $v2=$v2.Replace('model=controlled-refraction-v1','model=controlled-refraction-v2 observerTransport=packed-eligible-v2 exportOffGsBytecodeExact=2')
    if($kind -eq 'positive'){CheckLive ($v2 -split "`n")}else{CheckRejected ($v2 -split "`n")}
    foreach($pair in @(@('exportOffGsBytecodeExact=2','exportOffGsBytecodeExact=0'),
        @('observerTransport=packed-eligible-v2','observerTransport=extended-v1'),
        @('observerTransport=packed-eligible-v2 ',' '),@('exportOffGsBytecodeExact=2 ',' '),
        @('model=controlled-refraction-v2','model=unknown'))){
        $bad=$v2.Replace($pair[0],$pair[1]);Require ($bad -cne $v2) 'Packed observer mutation changed evidence';$failed=$false
        try{if($kind -eq 'positive'){CheckLive ($bad -split "`n")}else{CheckRejected ($bad -split "`n")}}catch{$failed=$true}
        Require $failed 'Reject absent/false packed-GS provenance';++$negatives
    }
}
# v3 changes only the private normal-output schedule; every original gate remains mandatory.
foreach($kind in @('positive','rejected')){
    $v3=if($kind -eq 'positive'){$text}else{$rejectedText}
    $v3=$v3.Replace('model=controlled-refraction-v1','model=controlled-refraction-v3 observerTransport=packed-eligible-v2 exportOffGsBytecodeExact=2 normalOutputSchedule=tail-v3')
    if($kind -eq 'positive'){CheckLive ($v3 -split "`n")}else{CheckRejected ($v3 -split "`n")}
    foreach($pair in @(@('normalOutputSchedule=tail-v3','normalOutputSchedule=unknown'),@('normalOutputSchedule=tail-v3 ',' '),
        @('exportOffGsBytecodeExact=2','exportOffGsBytecodeExact=0'),@('observerTransport=packed-eligible-v2','observerTransport=extended-v1'))){
        $bad=$v3.Replace($pair[0],$pair[1]);Require ($bad -cne $v3) 'Tail observer mutation changed evidence';$failed=$false
        try{if($kind -eq 'positive'){CheckLive ($bad -split "`n")}else{CheckRejected ($bad -split "`n")}}catch{$failed=$true}
        Require $failed 'Reject absent/false normal-tail provenance';++$negatives
    }
}
Write-Output "[PASS] Controlled refraction: four GPU fixtures, seven phases, 92 C++ policy negatives, $negatives GPU/protocol mutations; synthetic evidence only"
if($LivePath){
    $latest=LatestRows @(Get-Content -LiteralPath $LivePath)
    $s=One $latest 'NativeWaterOriginalWaveRefractionSummary v1 '
    if($s.interpretable -ceq '1'){CheckLive $latest
        Write-Output "[PASS] Latest controlled refraction frame=$($s.frame): observer provenance accepted, RGB parity/production not accepted"
    }else{CheckRejected $latest
        Write-Output "[PASS] Latest controlled refraction frame=$($s.frame): completed NEGATIVE-CONTROL REJECTION, exports skipped, both references restored; observer interpretation/production NOT accepted"
    }
}
