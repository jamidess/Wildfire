# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Path='')
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why) { if(-not $ok) { throw $why } }
function Fields([string]$line) {
    $result=@{}
    foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')) {
        $key=$m.Groups[1].Value; Require (-not $result.ContainsKey($key)) "Duplicate $key"
        $result[$key]=$m.Groups[2].Value
    }
    return $result
}
function Need($r,[string]$key,[string]$value) {
    Require ($r.ContainsKey($key) -and $r[$key] -ceq $value) "Required $key=$value"
}
function One($lines,[string]$pattern) {
    $matches=@($lines | Where-Object { $_ -match $pattern })
    Require ($matches.Count -eq 1) "Unique $pattern"
    return (Fields $matches[0])
}
function Number($r,[string]$key) {
    Require ($r.ContainsKey($key)) "Missing $key"
    $n=0.0
    Require ([double]::TryParse($r[$key],[Globalization.NumberStyles]::Float,
        [Globalization.CultureInfo]::InvariantCulture,[ref]$n)) "Number $key"
    Require (-not [double]::IsNaN($n) -and -not [double]::IsInfinity($n) -and $n -ge 0) "Finite nonnegative $key"
    return $n
}
function Verify($lines) {
    Require (@($lines | Where-Object { $_ -match 'NativeWaterOriginalViewportSkipped' }).Count -eq 0) 'Skipped is not agreement'
    $summary=One $lines 'NativeWaterOriginalViewportSummary v1 '
    Need $summary 'negativeNinePlanesExact' '1'; Need $summary 'originalNinePlanesRestoreExact' '1'
    Need $summary 'measured' '1'; Need $summary 'immutableOriginalBaseline' '1'; Need $summary 'sameCaptureFixedMask' '1'
    Need $summary 'fullObserverGateNotWaived' '1'; Need $summary 'guardInvariantMaskNotChanged' '1'
    Need $summary 'thresholdUnchanged' '.002'; Need $summary 'productionAccepted' '0'; Need $summary 'parityCertified' '0'
    Need $summary 'exactDepthRequiredForGeometryAdmission' '1'
    $frame=$summary.frame; $extent=''; $activeBits=0
    for($phase=0;$phase -lt 3;++$phase) {
        $r=One $lines "NativeWaterOriginalViewportFrame v1 .* phase=$phase "
        Need $r 'frame' $frame; Need $r 'retired' '1'; Need $r 'readable' '1'; Need $r 'hr' '0x0'
        Need $r 'retainedOriginalVSPSRootRasterTargets' '1'; Need $r 'sceneExtentFromOriginalB0' '1'
        Need $r 'originalConstantsUnchanged' '1'; Need $r 'noObserverShader' '1'; Need $r 'noNewRootParameters' '1'
        Need $r 'productionAccepted' '0'; Need $r 'rasterDepthNotAssumed' '1'
        Require ($r.ContainsKey('extent') -and $r.extent -match '^([1-9][0-9]*),([1-9][0-9]*)$') 'Extent'
        Require ([int]$Matches[1] -le 4096 -and [int]$Matches[2] -le 4096) 'Bounded extent'
        if($phase -eq 0) { $extent=$r.extent } else { Need $r 'extent' $extent }
        if($phase -ne 1) { Need $r 'exactControl' '1'; Need $r 'exactPlaneBits' '511' }
        $bits=0
        for($plane=0;$plane -lt 9;++$plane) {
            $p=One $lines "NativeWaterOriginalViewportPlane v1 .* phase=$phase plane=$plane "
            Need $p 'frame' $frame; Need $p 'readable' '1'; Need $p 'productionAccepted' '0'
            Require ($p.bitExact -in @('0','1')) 'Bounded exact selector'
            if($p.bitExact -eq '1') { $bits=$bits -bor (1 -shl $plane) }
            if($phase -ne 1) { Need $p 'bitExact' '1' }
            if($phase -eq 1) {
                Need $p 'componentDeltasMeasured' '1'
                $changed=Number $p 'changedComponents'; $maximum=Number $p 'maximumDelta'
                if($p.bitExact -eq '1') { Require ($changed -eq 0 -and $maximum -eq 0) 'Exact plane has no changes' }
            }
        }
        Need $r 'exactPlaneBits' ([string]$bits)
        if($phase -eq 1) { $activeBits=$bits }
    }
    foreach($key in @('changedDepth','maximumNativeDepthDelta','changedRGB','outsideMaskChangedRGB','newMismatches',
        'recoveredMismatches','coverageAdded','coverageLost','baselineMaximum','candidateMaximum','baselineMismatches','candidateMismatches')) {
        $null=Number $summary $key
    }
    Need $summary 'exactDepth' ([string][int](($activeBits -band 8) -ne 0))
    $admitted=$summary.exactDepth -eq '1' -and (Number $summary 'coverageAdded') -eq 0 -and
        (Number $summary 'coverageLost') -eq 0 -and (Number $summary 'outsideMaskChangedRGB') -eq 0
    Need $summary 'geometryAdmitted' ([string][int]$admitted)
    if($summary.exactDepth -eq '1') { Require ((Number $summary 'changedDepth') -eq 0) 'Exact depth count' }
}
# Synthetic protocol controls prove rejection behavior, not live/GPU evidence.
$sample=@()
for($phase=0;$phase -lt 3;++$phase) {
    for($plane=0;$plane -lt 9;++$plane) {
        $sample+="NativeWaterOriginalViewportPlane v1 frame=7 phase=$phase plane=$plane readable=1 bitExact=1 changedComponents=0 maximumDelta=0 componentDeltasMeasured=$([int]($phase -eq 1)) productionAccepted=0"
    }
    $sample+="NativeWaterOriginalViewportFrame v1 frame=7 extent=17,16 phase=$phase retired=1 readable=1 hr=0x0 retainedOriginalVSPSRootRasterTargets=1 sceneExtentFromOriginalB0=1 originalConstantsUnchanged=1 noObserverShader=1 noNewRootParameters=1 rasterDepthNotAssumed=1 productionAccepted=0 exactControl=1 exactPlaneBits=511"
}
$sample+='NativeWaterOriginalViewportSummary v1 frame=7 negativeNinePlanesExact=1 originalNinePlanesRestoreExact=1 measured=1 immutableOriginalBaseline=1 sameCaptureFixedMask=1 fullObserverGateNotWaived=1 guardInvariantMaskNotChanged=1 thresholdUnchanged=.002 productionAccepted=0 parityCertified=0 exactDepthRequiredForGeometryAdmission=1 geometryAdmitted=1 exactDepth=1 changedDepth=0 maximumNativeDepthDelta=0 changedRGB=0 outsideMaskChangedRGB=0 newMismatches=0 recoveredMismatches=0 coverageAdded=0 coverageLost=0 baselineMaximum=0 candidateMaximum=0 baselineMismatches=0 candidateMismatches=0'
Verify $sample
$depthChanged=@($sample)
for($i=0;$i -lt $depthChanged.Count;++$i) {
    if($depthChanged[$i] -match 'Plane v1 .* phase=1 plane=3 ') {
        $depthChanged[$i]=$depthChanged[$i].Replace('bitExact=1','bitExact=0').Replace('changedComponents=0','changedComponents=1').Replace('maximumDelta=0','maximumDelta=.00001')
    } elseif($depthChanged[$i] -match 'Frame v1 .* phase=1 ') {
        $depthChanged[$i]=$depthChanged[$i].Replace('exactPlaneBits=511','exactPlaneBits=503').Replace('exactControl=1','exactControl=0')
    } elseif($depthChanged[$i] -match 'Summary v1 ') {
        $depthChanged[$i]=$depthChanged[$i].Replace('geometryAdmitted=1','geometryAdmitted=0').Replace('exactDepth=1','exactDepth=0').Replace('changedDepth=0','changedDepth=1').Replace('maximumNativeDepthDelta=0','maximumNativeDepthDelta=.00001')
    }
}
Verify $depthChanged # Measured != admitted: no depth waiver from preserved vertex Z/W.
$negatives=0
foreach($pair in @(@('negativeNinePlanesExact=1','negativeNinePlanesExact=0'),@('originalNinePlanesRestoreExact=1','originalNinePlanesRestoreExact=0'),
    @('measured=1','measured=0'),@('fullObserverGateNotWaived=1','fullObserverGateNotWaived=0'),
    @('guardInvariantMaskNotChanged=1','guardInvariantMaskNotChanged=0'),@('thresholdUnchanged=.002','thresholdUnchanged=.01'),
    @('retired=1','retired=0'),@('retainedOriginalVSPSRootRasterTargets=1','retainedOriginalVSPSRootRasterTargets=0'),
    @('sceneExtentFromOriginalB0=1','sceneExtentFromOriginalB0=0'),@('noNewRootParameters=1','noNewRootParameters=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),
    @('coverageLost=0','coverageLost=1'),@('outsideMaskChangedRGB=0','outsideMaskChangedRGB=1'),
    @('changedDepth=0','changedDepth=1'),@('maximumDelta=0','maximumDelta=NaN'),@('bitExact=1','bitExact=0'),
    @('exactDepth=1','exactDepth=0'),@('extent=17,16','extent=4097,16'))) {
    $bad=@($sample | ForEach-Object { $_.Replace($pair[0],$pair[1]) })
    $failed=$false; try { Verify $bad } catch { $failed=$true }
    Require $failed "Mutation rejected: $($pair[0])"; ++$negatives
}
$cases=@()
$cases+=,@($sample | Select-Object -Skip 1)
$cases+=,@($sample + $sample[0])
$cases+=,@($sample + 'NativeWaterOriginalViewportSkipped v1 frame=7')
foreach($bad in $cases) {
    $failed=$false; try { Verify $bad } catch { $failed=$true }
    Require $failed 'Missing/duplicate/skipped rejected'; ++$negatives
}
Write-Output "PASS original viewport protocol: two synthetic positives (including measured/rejected depth); $negatives negative controls; no live evidence implied"
if($Path) {
    $all=@(Get-Content -LiteralPath $Path | Where-Object { $_ -match 'NativeWaterOriginalViewport\w+ v1 ' })
    Require ($all.Count -gt 0) 'No original viewport rows'
    $last=Fields $all[-1]; Require ($last.ContainsKey('frame')) 'Newest attempt frame'
    $rows=@($all | Where-Object { (Fields $_).frame -ceq $last.frame })
    Verify $rows
    Write-Output "PASS latest original viewport measurement frame=$($last.frame); original controls admitted, candidate not promoted"
}
