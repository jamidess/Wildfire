# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[switch]$SelfTest,[switch]$LibraryOnly)
$ErrorActionPreference='Stop'
function Need([bool]$Value,[string]$Message) {if(!$Value){throw $Message}}
function Fields([string]$Line) {
    $f=@{}
    foreach($m in [regex]::Matches($Line,'\b([A-Za-z][A-Za-z0-9]*)=(\S+)')) {
        $k=$m.Groups[1].Value; Need (!$f.ContainsKey($k)) "Duplicate $k"; $f[$k]=$m.Groups[2].Value
    }
    return $f
}
function Vector([string]$Value) {
    $parts=$Value.Split(','); Need ($parts.Count -eq 3) 'RGB/normal vector size'
    $result=@()
    foreach($part in $parts) {
        $v=[double]::Parse($part,[Globalization.CultureInfo]::InvariantCulture)
        Need (![double]::IsNaN($v) -and ![double]::IsInfinity($v)) 'Finite vector'
        $result+=$v
    }
    return ,$result
}
function Check([string[]]$lines,[string]$Pixel='', [switch]$Survey) {
$candidates=@($lines | Where-Object {$_ -match '\bNativeWaterNormalPairedControl v1 '})
if($Pixel){$candidates=@($candidates | Where-Object {(Fields $_).pixel -ceq $Pixel})}
Need ($candidates.Count -gt 0) 'No actual paired measurement'
# Latest capture only; earlier attempts must not be merged into its gates.
$f=Fields $candidates[-1]; $frame=$f.frame
Need ($frame -match '^\d+$' -and $f.pixel -match '^\d+,\d+$') 'Capture identity'
$current=@($lines | Where-Object {$_ -match "\bframe=$frame(?:\s|$)"})
Need (@($current | Where-Object {$_ -match '\bNativeWaterNormalPairedControl v1 ' -and (Fields $_).pixel -ceq $f.pixel}).Count -eq 1) 'Unique paired control at this pixel'
foreach($k in @('nativeInputsValid','sampleOriginalNineRestoreExact','nativeLiteralNineExact','wrongOwnerNineExact',
    'candidateMeasured','alphaFadeD32Exact','originalNineRestoreExact','cachedVSRootRasterTargets','interpretable',
    'nativeUVGradientOnly','combinedQuadRejectionNotWaived','samplingColorNotCertified','twoStageLiteralColorMeasured','diagnosticOnly')) {
    Need ($f[$k] -ceq '1') "Failed/unavailable $k"
}
foreach($k in @('literalGLNormalUsed','productionAccepted','parityCertified')) {Need ($f[$k] -ceq '0') "Unsupported $k"}
Need ($f.hr -ceq '0x0' -and $f.acceptedWaves -ceq '3' -and $f.extraPassBound -ceq '14') 'Completed bounded pass gates'
Need ($f.completedPasses -ceq '14') 'All nine sampling passes plus five full-color passes'
Need ($f.width -match '^\d+$' -and $f.height -match '^\d+$') 'Extent fields'
Need ([int]$f.width -gt 0 -and [int]$f.width -le 4096 -and [int]$f.height -gt 0 -and [int]$f.height -le 4096) 'Bounded extent'
if($Survey) {
    Need ($f.survey -ceq '1' -and [int]$f.oddHeight -eq ([int]$f.height%2)) 'Survey parity is measured extent'
    if([int]$f.height%2 -eq 0) {Need ($f.evenTransportNoEffect -ceq '1' -and $f.transportChangedFromFine -ceq '0') 'Even row transport preserves fine samples'}
} else {Need ([int]$f.height%2 -eq 1) 'Legacy odd extent'}
foreach($k in @('sampleChangedComponents','transportChangedFromFine')) {
    Need ($f[$k] -match '^\d+$' -and [int]$f[$k] -le 9) "Bounded $k"
}
$rows=@($current | Where-Object {$_ -match '\bNativeWaterNormalPairedSample v1 ' -and (Fields $_).pixel -ceq $f.pixel}); Need ($rows.Count -eq 3) 'Three wave rows at this pixel'
$seen=@{}; $sampleChanges=0; $transportChanges=0
foreach($row in $rows) {
    $s=Fields $row; Need (@('0','1','2') -ccontains $s.wave) 'Wave identity'
    Need (!$seen.ContainsKey($s.wave)) 'Duplicate wave'; $seen[$s.wave]=$true
    foreach($k in @('pixel','width','height','nativeDraw','nativePrimitive')) {Need ($s[$k] -ceq $f[$k]) "Wave/control $k differs"}
    foreach($k in @('fineExact','wrongWUnavailableFineFallbackExact','transportAnchorsValid','accepted','samplingColorNotCertified','diagnosticOnly')) {
        Need ($s[$k] -ceq '1') "Unavailable wave $k"
    }
    Need ($s.productionAccepted -ceq '0' -and $s.parityCertified -ceq '0') 'Sampling is not production parity'
    $uv=$s.nativeUV.Split(','); Need ($uv.Count -eq 2) 'Native UV size'
    foreach($part in $uv) {
        $v=[double]::Parse($part,[Globalization.CultureInfo]::InvariantCulture)
        Need (![double]::IsNaN($v) -and ![double]::IsInfinity($v)) 'Finite native UV'
    }
    $a=Vector $s.implicitNormal; $b=Vector $s.fineNormal; $c=Vector $s.transportedNormal
    for($i=0;$i -lt 3;++$i) {$sampleChanges+= [int]($a[$i] -ne $c[$i]); $transportChanges+= [int]($b[$i] -ne $c[$i])}
}
Need ($sampleChanges -eq [int]$f.sampleChangedComponents -and $transportChanges -eq [int]$f.transportChangedFromFine) 'Measured component counts'
$original=Vector $f.originalRGB; $candidate=Vector $f.candidateRGB; $gl=Vector $f.glRGB
$originalError=0.0; $candidateError=0.0
for($i=0;$i -lt 3;++$i) {
    # Runtime subtracts floats before taking the maximum.
    $originalError=[Math]::Max($originalError,[Math]::Abs([double]([single]([single]$original[$i]-[single]$gl[$i]))))
    $candidateError=[Math]::Max($candidateError,[Math]::Abs([double]([single]([single]$candidate[$i]-[single]$gl[$i]))))
}
Need ($originalError -eq [double]$f.originalError -and $candidateError -eq [double]$f.candidateError) 'RGB errors recomputed'
$tolerance=[double]([single]0.002); Need ([double]$f.tolerance -eq $tolerance) 'Original production tolerance'
Need ([int]$f.recoveredPoint -eq [int]($originalError -gt $tolerance -and $candidateError -le $tolerance)) 'Recovery requires bounded actual color evidence'
if($Survey) {
    Need ([int]$f.newMismatch -eq [int]($originalError -le $tolerance -and $candidateError -gt $tolerance)) 'New mismatch recomputed'
    Need ([int]$f.rgbWorse -eq [int]($candidateError -gt $originalError)) 'Worsening recomputed'
}
# Keep the old result separate. Its rejection is legal; it cannot certify this result.
$old=@($current | Where-Object {$_ -match '\bNativeWaterNormalQuadControl v1 ' -and (Fields $_).pixel -ceq $f.pixel}); Need ($old.Count -eq 1) 'Original combined control retained at this pixel'
$o=Fields $old[0]
Need ($o.pixel -ceq $f.pixel -and $o.width -ceq $f.width -and $o.height -ceq $f.height -and
    $o.nativeDraw -ceq $f.nativeDraw -and $o.nativePrimitive -ceq $f.nativePrimitive -and
    $o.cachedOriginalNinePointRestoreExact -ceq '1' -and $o.productionAccepted -ceq '0' -and $o.parityCertified -ceq '0') 'Original combined restoration and identity'
$done=@($current | Where-Object {$_ -match '\bNativeWaterNormalQuadOnlySummary v1 '}); Need ($done.Count -eq 1) 'Dedicated completion'
$d=Fields $done[0]
Need ($d.width -ceq $f.width -and $d.height -ceq $f.height -and $d.ownerSubmitted -ceq '0' -and $d.ownerUncertain -ceq '0' -and $d.laterFactorPrimitiveMatrixSkipped -ceq '1') 'Retired original dedicated completion'
return $f
}
if($LibraryOnly) {return}
if($SelfTest) {
    # Parser fixtures exist only in memory. They are not live measurement evidence.
    $control='NativeWaterNormalPairedControl v1 frame=123 pixel=6,7 width=16 height=17 nativeDraw=0 nativePrimitive=0 completedPasses=14 extraPassBound=14 hr=0x0 nativeInputsValid=1 acceptedWaves=3 sampleOriginalNineRestoreExact=1 nativeLiteralNineExact=1 wrongOwnerNineExact=1 candidateMeasured=1 alphaFadeD32Exact=1 originalNineRestoreExact=1 cachedVSRootRasterTargets=1 interpretable=1 sampleChangedComponents=0 transportChangedFromFine=0 originalError=0.0625 candidateError=0 tolerance=0.0020000000949949026 recoveredPoint=1 originalRGB=0.0625,0,0 candidateRGB=0,0,0 glRGB=0,0,0 nativeUVGradientOnly=1 literalGLNormalUsed=0 combinedQuadRejectionNotWaived=1 samplingColorNotCertified=1 twoStageLiteralColorMeasured=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
    $fixture=@($control)
    foreach($wave in 0..2) {
        $fixture+="NativeWaterNormalPairedSample v1 frame=123 pixel=6,7 wave=$wave width=16 height=17 nativeDraw=0 nativePrimitive=0 fineExact=1 wrongWUnavailableFineFallbackExact=1 transportAnchorsValid=1 accepted=1 nativeUV=0,0 implicitNormal=0,0,1 fineNormal=0,0,1 transportedNormal=0,0,1 samplingColorNotCertified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
    }
    $fixture+='NativeWaterNormalQuadControl v1 frame=123 pixel=6,7 width=16 height=17 nativeDraw=0 nativePrimitive=0 wrongOwnerNinePlaneExact=0 interpretable=0 cachedOriginalNinePointRestoreExact=1 productionAccepted=0 parityCertified=0'
    $fixture+='NativeWaterNormalQuadOnlySummary v1 frame=123 width=16 height=17 ownerSubmitted=0 ownerUncertain=0 laterFactorPrimitiveMatrixSkipped=1'
    $null=Check $fixture; $negatives=0
    foreach($mutation in @('nativeLiteralNineExact=1','wrongOwnerNineExact=1','alphaFadeD32Exact=1',
        'originalNineRestoreExact=1','sampleOriginalNineRestoreExact=1','combinedQuadRejectionNotWaived=1',
        'fineExact=1','wrongWUnavailableFineFallbackExact=1','transportAnchorsValid=1','accepted=1',
        'candidateError=0','sampleChangedComponents=0','ownerSubmitted=0','ownerUncertain=0',
        'literalGLNormalUsed=0','completedPasses=14','tolerance=0.0020000000949949026')) {
        $changed=@($fixture | ForEach-Object {$_ -replace [regex]::Escape($mutation),($mutation.Split('=')[0]+'=99')})
        $rejected=$false; try{$null=Check $changed}catch{$rejected=$true}
        Need $rejected "Parser fixture admitted $mutation"; ++$negatives
    }
    foreach($kind in @('missing-wave','duplicate-wave','duplicate-field','nonfinite','stale-pixel','even-height')) {
        $changed=@($fixture)
        switch($kind) {
            'missing-wave' {$changed=@($changed | Where-Object {$_ -notmatch ' wave=2 '})}
            'duplicate-wave' {$changed+=$fixture[1]}
            'duplicate-field' {$changed[0]+=' nativeDraw=0'}
            'nonfinite' {$changed[1]=$changed[1].Replace('nativeUV=0,0','nativeUV=NaN,0')}
            'stale-pixel' {$changed[1]=$changed[1].Replace('pixel=6,7','pixel=7,7')}
            'even-height' {$changed=@($changed | ForEach-Object {$_.Replace('height=17','height=18')})}
        }
        $rejected=$false; try{$null=Check $changed}catch{$rejected=$true}
        Need $rejected "Parser fixture admitted $kind"; ++$negatives
    }
    Write-Output "[PASS] Paired live-log parser: bounded in-memory fixture, $negatives rejection tests; live measurement not claimed"
} else {
    Need (![string]::IsNullOrWhiteSpace($LogPath)) 'Supply actual -LogPath or parser -SelfTest'
    $f=Check (Get-Content -LiteralPath $LogPath)
    Write-Output "[PASS] Actual paired frame=$($f.frame) pixel=$($f.pixel) controls/anchors/restoration exact; originalError=$($f.originalError) candidateError=$($f.candidateError) recovered=$($f.recoveredPoint); diagnosticOnly=1 productionAccepted=0 parityCertified=0"
}
