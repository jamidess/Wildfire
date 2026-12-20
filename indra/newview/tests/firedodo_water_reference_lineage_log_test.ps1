# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LivePath='')
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
# Offline decomposition only. Parent validators retain every original nine-plane,
# stored-color, same-frame/native-packet and restoration gate. No GPU/viewer work.
$lineageLivePath=$LivePath
. (Join-Path $PSScriptRoot 'firedodo_water_refraction_gl_paired_log_test.ps1')

function ReferenceLineage($glReferenceWarp,$nativeReferenceWarp,$glFadeFinal,$nativeFadeFinal,[int]$width,[int]$height){
    Require ($width -gt 0 -and $height -gt 0 -and $width -le 4096 -and $height -le 4096) 'Lineage extent'
    foreach($row in @($glReferenceWarp,$nativeReferenceWarp,$glFadeFinal,$nativeFadeFinal)){
        Require ($row.Count -eq 4) 'Lineage four lanes'
        foreach($v in $row){Require (-not [single]::IsNaN([single]$v) -and -not [single]::IsInfinity([single]$v)) 'Lineage finite lanes'}
    }
    $axes=@()
    for($axis=0;$axis -lt 2;++$axis){
        $g=[double][single]$glReferenceWarp[$axis];$n=[double][single]$nativeReferenceWarp[$axis]
        $gc=[double][single]$glReferenceWarp[$axis+2];$nc=[double][single]$nativeReferenceWarp[$axis+2]
        $gf=[double][single]$glFadeFinal[$axis];$nf=[double][single]$nativeFadeFinal[$axis]
        $gg=[double][single]$glFadeFinal[$axis+2];$ng=[double][single]$nativeFadeFinal[$axis+2]
        $extent=if($axis){$height}else{$width}
        $reference=$n-$g;$clamped=$nc-$gc;$fade=$nf-$gf
        # Difference of EXPORTED coordinates, not shader rounded offset exports.
        $clampedOffset=($nc-$n)-($gc-$g);$fadeOffset=($nf-$n)-($gf-$g)
        $referenceBits=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$g),0)
        $nativeBits=[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$n),0)
        $oneUlp=$g -gt 0 -and $n -gt 0 -and [Math]::Abs([long]$referenceBits-$nativeBits) -eq 1
        $axes+= [pscustomobject]@{axis=$axis;referenceDelta=$reference;clampedDelta=$clamped;fadeDelta=$fade
            clampedOffsetDelta=$clampedOffset;fadeOffsetDelta=$fadeOffset;finalDelta=$ng-$gg
            referenceDeltaTexels=$reference*$extent;clampedOffsetDeltaTexels=$clampedOffset*$extent
            fadeOffsetDeltaTexels=$fadeOffset*$extent;oneUlpReference=$oneUlp
            equalExportedOffset=($clampedOffset -eq 0 -and $fadeOffset -eq 0)
            displacementAlreadyInReference=($reference -ne 0 -and $reference -eq $clamped -and $reference -eq $fade -and $clampedOffset -eq 0 -and $fadeOffset -eq 0)}
    }
    return ,$axes
}
function ReferenceLineageRows($rows){
    $summary=Check $rows
    $nativeSummary=One $rows 'NativeWaterOriginalWaveRefractionSummary v1 '
    Require ($nativeSummary.extent -cmatch '^(\d+),(\d+)$') 'Lineage extent metadata'
    $width=[int]$Matches[1];$height=[int]$Matches[2]
    $result=@()
    for($location=0;$location -lt [int]$summary.expected;++$location){
        $pp=@($rows|Where-Object{$_ -match "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$location "})
        if(-not $pp.Count){continue} # Rejected points are unsupported, never zero delta/agreement.
        $before=One $pp ' plane=0 ';$after=One $pp ' plane=1 '
        foreach($axis in (ReferenceLineage (Values $before.gl) (Values $before.original) (Values $after.gl) (Values $after.original) $width $height)){
            $result+=[pscustomobject]@{frame=$summary.frame;location=$location;pixel=$before.pixel;axis=$axis}
        }
    }
    Require ($result.Count -eq 2*[int]$summary.accepted) 'Lineage accepted points only, two axes each'
    return ,$result
}
# Pure synthetic decomposition controls, not original arithmetic measurements.
$g=[single[]]@(.5,.5,.625,.375);$f=[single[]]@(.625,.375,.625,.375)
$step=[single][Math]::Pow(2,-23);$positives=0;$negatives=0
$a=ReferenceLineage $g $g $f $f 2341 1852
Require (-not $a[0].displacementAlreadyInReference -and $a[1].referenceDelta -eq 0) 'Identical packets not a reference mismatch';++$positives
$n=$g.Clone();$nf=$f.Clone();$n[1]+=$step;$n[3]+=$step;$nf[1]+=$step;$nf[3]+=$step
$a=ReferenceLineage $g $n $f $nf 2341 1852
Require ($a[1].displacementAlreadyInReference -and $a[1].equalExportedOffset -and $a[1].referenceDelta -eq [double]$step) 'Reference displacement retained';++$positives
$n=$g.Clone();$nf=$f.Clone();$oneStep=[single][Math]::Pow(2,-24)
$n[1]+=$oneStep;$n[3]+=$oneStep;$nf[1]+=$oneStep;$nf[3]+=$oneStep
$a=ReferenceLineage $g $n $f $nf 2341 1852
Require ($a[1].oneUlpReference -and $a[1].displacementAlreadyInReference) 'Adjacent reference bit patterns identified';++$positives
$n=$g.Clone();$nf=$f.Clone();$n[3]+=$step;$nf[1]+=$step;$nf[3]+=$step
$a=ReferenceLineage $g $n $f $nf 2341 1852
Require (-not $a[1].displacementAlreadyInReference -and $a[1].clampedOffsetDelta -eq [double]$step) 'Offset-only not reference-origin proof';++$positives
$n=$g.Clone();$nf=$f.Clone();$n[1]+=$step # Opposite offset change cancels warp displacement.
$a=ReferenceLineage $g $n $f $nf 2341 1852
Require (-not $a[1].displacementAlreadyInReference -and $a[1].clampedDelta -eq 0 -and $a[1].clampedOffsetDelta -eq -[double]$step) 'Cancellation not pure reference displacement';++$positives
$n=$g.Clone();$nf=$f.Clone();$n[1]+=$step;$n[3]+=$step;$nf[1]+=$step;$nf[3]=$n[1]
$a=ReferenceLineage $g $n $f $nf 2341 1852
Require ($a[1].displacementAlreadyInReference -and $a[1].finalDelta -ne $a[1].fadeDelta) 'Post-guard fallback kept separate';++$positives
foreach($bad in @([single]::NaN,[single]::PositiveInfinity,[single]::NegativeInfinity)){
    foreach($lane in 0..3){$n=$g.Clone();$n[$lane]=$bad;$failed=$false
        try{$null=ReferenceLineage $g $n $f $f 2341 1852}catch{$failed=$true};Require $failed 'Reject nonfinite lane';++$negatives}
}
foreach($extent in @(@(0,1852),@(2341,0),@(4097,1852),@(2341,4097))){$failed=$false
    try{$null=ReferenceLineage $g $g $f $f $extent[0] $extent[1]}catch{$failed=$true};Require $failed 'Reject invalid extent';++$negatives}
$failed=$false;try{$null=ReferenceLineage ([single[]]@(.5,.5,.625)) $g $f $f 2341 1852}catch{$failed=$true};Require $failed 'Reject incomplete lanes';++$negatives
$good=Fixture
$checked=ReferenceLineageRows $good;Require ($checked.Count -eq 4) 'Complete synthetic rows';++$positives
$partial=ReferenceLineageRows (Fixture 0);Require ($partial.Count -eq 2 -and $partial[0].location -eq 1) 'Rejected point omitted rather than agreement';++$positives
foreach($pattern in @('NativeWaterOriginalWaveRefractionGLSummary v1 ','GLPoint v1 .* location=0 .* plane=0 ','GLPoint v1 .* location=0 .* plane=1 ')){
    foreach($duplicate in @($false,$true)){$bad=if($duplicate){@($good)+@($good|Where-Object{$_ -match $pattern})}else{@($good|Where-Object{$_ -notmatch $pattern})}
        $failed=$false;try{$null=ReferenceLineageRows $bad}catch{$failed=$true};Require $failed 'Absent/duplicate row rejected before decomposition';++$negatives}
}
foreach($pair in @(@('sameCapture=1','sameCapture=0'),@('mainAndD32Exact=1','mainAndD32Exact=0'),@('frame=42','frame=43 frame=42'),
    @('productionAccepted=0','productionAccepted=1'),@('exactStoredRGBA=1','exactStoredRGBA=0'))){
    $bad=@($good|ForEach-Object{$_.Replace($pair[0],$pair[1])});$failed=$false
    try{$null=ReferenceLineageRows $bad}catch{$failed=$true};Require $failed 'Original gate/provenance not relaxed';++$negatives
}
Write-Output "[PASS] ReferenceLineage syntheticOnly=1 positives=$positives rejected=$negatives exportedOffsetOnly=1 instructionOriginCertified=0 productionAccepted=0 parityCertified=0"
if($lineageLivePath){
    & (Join-Path $PSScriptRoot 'firedodo_water_refraction_gl_paired_log_test.ps1') -LivePath $lineageLivePath
    $all=@(Get-Content -LiteralPath $lineageLivePath|Where-Object{$_ -match 'NativeWaterOriginalWave(?:Uv|Refraction)\w* v1 '})
    Require ($all.Count -gt 0) 'No lineage evidence';$last=Fields $all[-1]
    $rows=@($all|Where-Object{(Fields $_).frame -ceq $last.frame})
    $result=ReferenceLineageRows $rows
    $invariant=[Globalization.CultureInfo]::InvariantCulture
    foreach($p in $result){$a=$p.axis
        Write-Output ("[OBSERVE] ReferenceLineage frame=$($p.frame) location=$($p.location) pixel=$($p.pixel) axis=$($a.axis) referenceDelta="+$a.referenceDelta.ToString('G17',$invariant)+
            ' clampedOffsetDelta='+$a.clampedOffsetDelta.ToString('G17',$invariant)+' fadeOffsetDelta='+$a.fadeOffsetDelta.ToString('G17',$invariant)+
            ' referenceDeltaTexels='+$a.referenceDeltaTexels.ToString('G17',$invariant)+' finalDelta='+$a.finalDelta.ToString('G17',$invariant)+
            " referenceOneUlp=$([int]$a.oneUlpReference) displacementAlreadyInReference=$([int]$a.displacementAlreadyInReference) exportedOffsetOnly=1 roundedShaderOffsetUnobserved=1 instructionOriginCertified=0 productionAccepted=0 parityCertified=0")
    }
    Write-Output "[PASS] ReferenceLineageLive frame=$($last.frame) acceptedAxes=$($result.Count) additionalGPUCalls=0 instructionOriginCertified=0 productionAccepted=0 parityCertified=0"
}
