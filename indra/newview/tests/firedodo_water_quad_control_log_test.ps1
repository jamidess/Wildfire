# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$GpuLogPath = "$PSScriptRoot/../../../doc/firedodo_water_quad_control_gpu_20261008.log",
    [string]$LiveLogPath = '',
    [switch]$ParserOnly
)
$ErrorActionPreference = 'Stop'
function Need([bool]$Condition,[string]$Message) { if(!$Condition){throw $Message} }
function Fields([string]$Line) {
    $result=@{}
    foreach($m in [regex]::Matches($Line,'\b([A-Za-z][A-Za-z0-9]*)=([^\s]+)')) {
        Need (!$result.ContainsKey($m.Groups[1].Value)) "Duplicate field $($m.Groups[1].Value)"
        $result[$m.Groups[1].Value]=$m.Groups[2].Value
    }
    return $result
}
function Value($Row,[string]$Key) { Need ($Row.ContainsKey($Key)) "Missing $Key"; return $Row[$Key] }
function Is($Row,[string]$Key,[string]$Expected) { Need ((Value $Row $Key) -ceq $Expected) "Incorrect $Key" }
function Number($Row,[string]$Key) {
    $parsed=0.0
    Need ([double]::TryParse((Value $Row $Key),[System.Globalization.NumberStyles]::Float,
        [System.Globalization.CultureInfo]::InvariantCulture,[ref]$parsed)) "Invalid number $Key"
    Need (![double]::IsNaN($parsed) -and ![double]::IsInfinity($parsed)) "Nonfinite $Key"
    return $parsed
}
function GpuGate([string[]]$Lines) {
    Need (@($Lines | Where-Object {$_ -match '^\[PASS\] Focused guard candidate suite:.*no D3D12 debug-layer errors$'}).Count -eq 1) 'Completed GPU/debug gate'
    $rows=@($Lines | Where-Object {$_ -match '^\[INFO\] Native normal quad fixture='})
    Need ($rows.Count -eq 10) 'All ten GPU normal fixtures required'
    $seen=@{}; $accepted=0
    foreach($line in $rows) {
        $row=Fields $line; $fixture=Number $row 'fixture'
        Need ($fixture -eq [math]::Floor($fixture) -and $fixture -ge 0 -and $fixture -le 9 -and !$seen.ContainsKey($fixture)) 'Fixture identity/duplicate'
        $seen[$fixture]=$true
        Is $row 'matchedGraphFineNineExact' '1'; Is $row 'inactiveRestoreNineExact' '1'
        Is $row 'failedNegativeIsNotAgreement' '1'; Is $row 'productionAccepted' '0'
        $owner=Number $row 'wrongOwnerNineExact'; Need ($owner -eq 0 -or $owner -eq 1) 'Owner boolean'
        Is $row 'candidateMeasured' ([string][int]$owner); Is $row 'gradientValid' ([string][int]$owner)
        $channels=Number $row 'changedRGBChannels'; Need ($channels -ge 0 -and $channels -le 3 -and $channels -eq [math]::Floor($channels)) 'RGB channel count'
        if(!$owner){Need ($channels -eq 0) 'Rejected negative cannot report a measured candidate'} else {++$accepted}
        if($fixture -eq 9){Need ($owner -eq 1 -and $channels -gt 0) 'Odd-height actual RGB control must be nonvacuous'}
    }
    Need ($accepted -eq 2) 'Current archived compiler controls: two admitted measurements, eight rejected'
    return $accepted
}
function LiveGate([string[]]$Lines) {
    $rows=@($Lines | Where-Object {$_ -match ' : NativeWaterNormalQuadControl v1 frame='})
    Need ($rows.Count -eq 1) 'Exactly one bounded live quad point required; unavailable is not agreement'
    $row=Fields $rows[0]
    foreach($key in @('nativeUVAndReciprocalWOnly','allSixSamplesUnconditionalBeforeSelection',
        'invalidGradientLeavesImplicitNormals','termHighlightAlphaValidityWitness','separateFineAndWrongOwnerControls',
        'sameOwnedSceneLightProbeInputs','onePixelScissor','sourcePrimitiveDrawRestricted','bound',
        'noGLUVLodOrGradientInjection','fullObserverGateNotWaived','failedControlIsNotAgreement','diagnosticOnly')){Is $row $key '1'}
    foreach($key in @('sameCompiledCandidateNegative','productionAccepted','parityCertified')){Is $row $key '0'}
    Is $row 'epsilonUnchanged' '.05'
    $width=Number $row 'width'; $height=Number $row 'height'
    Need ($width -ge 1 -and $width -le 4096 -and $height -ge 1 -and $height -le 4096 -and
        $width -eq [math]::Floor($width) -and $height -eq [math]::Floor($height)) 'Extent bound'
    Need ((Value $row 'pixel') -match '^\d+,\d+$') 'Integer pixel pair'
    $xy=(Value $row 'pixel').Split(','); Need ($xy.Count -eq 2) 'Pixel pair'
    Need ([int]$xy[0] -ge 0 -and [int]$xy[0] -lt $width -and [int]$xy[1] -ge 0 -and [int]$xy[1] -lt $height) 'Point in extent'
    $gates=@('inactiveOriginalNinePlaneExact','matchedGraphFineNinePlaneExact','wrongOwnerAvailable',
        'wrongOwnerNinePlaneExact','candidateMeasured','candidateGradientValid','alphaFadeD32Exact',
        'cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets')
    $all=$true
    foreach($key in $gates){$v=Number $row $key; Need ($v -eq 0 -or $v -eq 1) "Boolean $key"; $all=$all -and ($v -eq 1)}
    Is $row 'interpretable' ([string][int]$all)
    $measured=Number $row 'wrongOwnerMeasured'; $mask=Number $row 'wrongOwnerExactPlaneMask'
    Need (($measured -eq 0 -or $measured -eq 1) -and $mask -ge 0 -and $mask -le 511 -and $mask -eq [math]::Floor($mask)) 'Negative plane mask'
    Is $row 'wrongOwnerNinePlaneExact' ([string][int]($measured -eq 1 -and $mask -eq 511))
    if(!$measured){Need ($mask -eq 0) 'Unmeasured mask withheld'}
    if($all){Is $row 'completedPasses' '5'; Is $row 'hr' '0x0'}
    $original=Number $row 'originalError'; $candidate=Number $row 'candidateError'; $tolerance=Number $row 'tolerance'
    # The viewer logs a C++ float promoted to double at precision17. Require
    # that exact binary32 value, not the distinct decimal/double literal .002.
    Need ($original -ge 0 -and $tolerance -eq [double]([single]0.002)) 'Original RGB/tolerance gate'
    $fine=Number $row 'fineError'; Need ($fine -ge 0) 'Fine measurement prerequisite'
    $prior=@($Lines | Where-Object {$_ -match ' : NativeWaterNormalGradientControl v1 frame='} |
        ForEach-Object {Fields $_} | Where-Object {$_['frame'] -ceq $row['frame'] -and $_['pixel'] -ceq $row['pixel']})
    Need ($prior.Count -eq 1) 'Unique admitted original/fine prerequisite at the same actual fragment'
    Is $prior[0] 'interpretable' '1'
    foreach($key in @('nativeDraw','nativePrimitive','originalError','fineError','originalRGB','glRGB','tolerance')) {
        Is $prior[0] $key (Value $row $key)
    }
    $candidateMeasured=Number $row 'candidateMeasured'
    if(!$candidateMeasured){Need ($candidate -eq -1) 'Unavailable candidate error withheld'} else {Need ($candidate -ge 0) 'Candidate RGB error'}
    foreach($name in @('originalRGB','candidateRGB','glRGB')) {
        $parts=(Value $row $name).Split(','); Need ($parts.Count -eq 3) "RGB triplet $name"
        $values=@(); foreach($part in $parts){$values+=Number @{component=$part} 'component'}
        Set-Variable -Name "quad_$name" -Value $values -Scope Local
    }
    $computedOriginal=0.0; $computedCandidate=0.0
    for($channel=0;$channel -lt 3;++$channel) {
        $computedOriginal=[math]::Max($computedOriginal,[math]::Abs($quad_originalRGB[$channel]-$quad_glRGB[$channel]))
        $computedCandidate=[math]::Max($computedCandidate,[math]::Abs($quad_candidateRGB[$channel]-$quad_glRGB[$channel]))
    }
    Need ([math]::Abs($computedOriginal-$original) -lt 1e-12) 'Recomputed original RGB error'
    if($candidateMeasured){Need ([math]::Abs($computedCandidate-$candidate) -lt 1e-12) 'Recomputed candidate RGB error'}
    Is $row 'rgbImproved' ([string][int]($all -and $candidate -lt $original))
    Is $row 'rgbWorse' ([string][int]($all -and $candidate -gt $original))
    Is $row 'newMismatch' ([string][int]($all -and $original -le $tolerance -and $candidate -gt $tolerance))
    Is $row 'recoveredPoint' ([string][int]($all -and $original -gt $tolerance -and $candidate -le $tolerance))
    return [pscustomobject]@{Frame=(Value $row 'frame');Pixel=(Value $row 'pixel');Interpretable=$all;OriginalError=$original;CandidateError=$candidate}
}
if(!$ParserOnly) {
$gpuLines=Get-Content -LiteralPath $GpuLogPath
$accepted=GpuGate $gpuLines
$negativeCases=0
foreach($field in @('matchedGraphFineNineExact','inactiveRestoreNineExact','failedNegativeIsNotAgreement','productionAccepted',
    'wrongOwnerNineExact','candidateMeasured','gradientValid','changedRGBChannels')) {
    $mutated=@($gpuLines); $at=-1
    for($index=0;$index -lt $mutated.Count;++$index){if($mutated[$index] -match '^\[INFO\] Native normal quad fixture=9\b'){$at=$index;break}}
    Need ($at -ge 0) 'Nonvacuous archive negative target'
    $mutated[$at]=[regex]::Replace($mutated[$at],"\b$field=\d+", "$field=9")
    $rejected=$false;try{$null=GpuGate $mutated}catch{$rejected=$true}
    Need $rejected "Archive mutation accepted: $field"; ++$negativeCases
}
foreach($kind in @('missing','duplicate')) {
    $rows=@($gpuLines | Where-Object {$_ -match '^\[INFO\] Native normal quad fixture='})
    $mutated=if($kind -eq 'missing'){@($gpuLines | Where-Object {$_ -cne $rows[0]})}else{@($gpuLines)+$rows[0]}
    $rejected=$false;try{$null=GpuGate $mutated}catch{$rejected=$true}
    Need $rejected "Archive $kind accepted"; ++$negativeCases
}
Write-Output "[PASS] Quad full-optics GPU controls: $accepted/10 admitted, eight rejected, exact inactive/restore and odd-height RGB effect; $negativeCases archive negatives"
}
# Parser-only fixtures below are invented unit data, NOT viewer evidence.
$fakePrior='0: parser-test : NativeWaterNormalGradientControl v1 frame=7 pixel=7,7 nativeDraw=0 nativePrimitive=0 interpretable=1 originalError=0.45 fineError=0.15 originalRGB=0.25,0.5,0.75 glRGB=0.1,0.2,0.3'
$fakeQuad='0: parser-test : NativeWaterNormalQuadControl v1 frame=7 pixel=7,7 width=16 height=17 nativeDraw=0 nativePrimitive=0 completedPasses=5 hr=0x0 inactiveOriginalNinePlaneExact=1 matchedGraphFineNinePlaneExact=1 wrongOwnerAvailable=1 wrongOwnerNinePlaneExact=1 wrongOwnerMeasured=1 wrongOwnerExactPlaneMask=511 candidateMeasured=1 candidateGradientValid=1 alphaFadeD32Exact=1 cachedOriginalNinePointRestoreExact=1 cachedVSRootRasterTargets=1 interpretable=1 originalError=0.45 fineError=0.15 candidateError=0.03 tolerance=0.002 rgbImproved=1 rgbWorse=0 newMismatch=0 recoveredPoint=0 originalRGB=0.25,0.5,0.75 candidateRGB=0.11,0.22,0.33 glRGB=0.1,0.2,0.3 nativeUVAndReciprocalWOnly=1 allSixSamplesUnconditionalBeforeSelection=1 invalidGradientLeavesImplicitNormals=1 termHighlightAlphaValidityWitness=1 sameCompiledCandidateNegative=0 separateFineAndWrongOwnerControls=1 sameOwnedSceneLightProbeInputs=1 onePixelScissor=1 sourcePrimitiveDrawRestricted=1 bound=1 noGLUVLodOrGradientInjection=1 epsilonUnchanged=.05 fullObserverGateNotWaived=1 failedControlIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 no-replacement no-present'
$floatTolerance=([double]([single]0.002)).ToString('G17',[System.Globalization.CultureInfo]::InvariantCulture)
$fakeQuad=$fakeQuad.Replace('tolerance=0.002 ',"tolerance=$floatTolerance ")
$fakePrior+=" tolerance=$floatTolerance"
Need ((LiveGate @($fakePrior,$fakeQuad)).Interpretable) 'Positive parser-only fixture'
$noEffectQuad=$fakeQuad.Replace('height=17','height=16').Replace('candidateError=0.03','candidateError=0.45').Replace('candidateRGB=0.11,0.22,0.33','candidateRGB=0.25,0.5,0.75').Replace('rgbImproved=1','rgbImproved=0')
$noEffect=LiveGate @($fakePrior,$noEffectQuad)
Need ($noEffect.Interpretable -and $noEffect.CandidateError -eq $noEffect.OriginalError) 'Admitted even-height no-effect fixture is not RGB recovery'
$liveNegatives=0
foreach($key in @('inactiveOriginalNinePlaneExact','matchedGraphFineNinePlaneExact','wrongOwnerAvailable',
    'wrongOwnerNinePlaneExact','candidateMeasured','candidateGradientValid','alphaFadeD32Exact',
    'cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','onePixelScissor','fullObserverGateNotWaived')) {
    $mutation=[regex]::Replace($fakeQuad,"\b$key=1\b","$key=0")
    $rejected=$false;try{$null=LiveGate @($fakePrior,$mutation)}catch{$rejected=$true}
    Need $rejected "Live parser gate mutation accepted: $key"; ++$liveNegatives
}
foreach($pair in @(@('wrongOwnerExactPlaneMask=511','wrongOwnerExactPlaneMask=255'),
    @('candidateError=0.03','candidateError=0'),@('rgbImproved=1','rgbImproved=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),
    @('pixel=7,7','pixel=16,7'),@('candidateRGB=0.11,0.22,0.33','candidateRGB=NaN,0.22,0.33'))) {
    $mutation=$fakeQuad.Replace($pair[0],$pair[1])
    $rejected=$false;try{$null=LiveGate @($fakePrior,$mutation)}catch{$rejected=$true}
    Need $rejected 'Live parser arithmetic/identity mutation accepted'; ++$liveNegatives
}
foreach($mutation in @(@($fakePrior),@($fakePrior,$fakeQuad,$fakeQuad),@($fakeQuad))) {
    $rejected=$false;try{$null=LiveGate $mutation}catch{$rejected=$true}
    Need $rejected 'Live parser missing/duplicate/prerequisite mutation accepted'; ++$liveNegatives
}
$rejectedQuad=$fakeQuad.Replace('wrongOwnerNinePlaneExact=1','wrongOwnerNinePlaneExact=0').Replace('wrongOwnerExactPlaneMask=511','wrongOwnerExactPlaneMask=255').Replace('candidateMeasured=1','candidateMeasured=0').Replace('candidateGradientValid=1','candidateGradientValid=0').Replace('alphaFadeD32Exact=1','alphaFadeD32Exact=0').Replace('interpretable=1','interpretable=0').Replace('candidateError=0.03','candidateError=-1').Replace('rgbImproved=1','rgbImproved=0').Replace('completedPasses=5','completedPasses=4')
Need (!(LiveGate @($fakePrior,$rejectedQuad)).Interpretable) 'Rejected parser-only fixture must not become agreement'
foreach($changedTolerance in @('0.002','0.0020000000949949027','0.0020000001','0.003','NaN')) {
    $mutation=$fakeQuad.Replace("tolerance=$floatTolerance ","tolerance=$changedTolerance ")
    $rejected=$false;try{$null=LiveGate @($fakePrior,$mutation)}catch{$rejected=$true}
    Need $rejected "Changed binary32 tolerance accepted: $changedTolerance"; ++$liveNegatives
}
$wrongPrior=$fakePrior.Replace("tolerance=$floatTolerance","tolerance=0.003")
$rejected=$false;try{$null=LiveGate @($wrongPrior,$fakeQuad)}catch{$rejected=$true}
Need $rejected 'Different prerequisite tolerance accepted'; ++$liveNegatives
Write-Output "[PASS] Live quad parser-only fixtures: positive/rejected classification, recomputed RGB errors, $liveNegatives negative mutations; no actual live result inferred"
if($LiveLogPath){$live=LiveGate (Get-Content -LiteralPath $LiveLogPath); Write-Output $live}
