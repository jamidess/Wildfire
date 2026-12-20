# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogPath,[switch]$SelfTest)
$ErrorActionPreference='Stop'
$surveySelfTest=$SelfTest; $surveyLogPath=$LogPath
. "$PSScriptRoot/firedodo_water_normal_paired_live_log_test.ps1" -LibraryOnly
$SelfTest=$surveySelfTest; $LogPath=$surveyLogPath
function CheckSurvey([string[]]$lines) {
    $summaries=@($lines | Where-Object {$_ -match '\bNativeWaterNormalSurveySummary v1 '})
    Need ($summaries.Count -ge 2) 'Two completed actual survey captures required'
    $results=@(); $previousFrame=-1
    foreach($offset in 0..1) {
        $summary=Fields $summaries[$summaries.Count-2+$offset]; $frame=$summary.frame
        Need ($frame -match '^\d+$' -and [long]$frame -gt $previousFrame) 'Independent chronological frames'
        $previousFrame=[long]$frame
        $current=@($lines | Where-Object {$_ -match "\bframe=$frame(?:\s|$)"})
        Need (@($current | Where-Object {$_ -match '\bNativeWaterNormalSurveySummary v1 '}).Count -eq 1) 'Unique survey completion'
        Need ($summary.pointBound -ceq '3' -and $summary.selected -match '^[23]$' -and
            $summary.pairedAccepted -ceq $summary.selected -and $summary.pairedAttempted -ceq $summary.selected -and
            $summary.lowErrorControls -ceq '1') 'Distinct points and low-error control must actually be measured'
        foreach($key in @('originalStateRestored','laterFactorPrimitiveMatrixSkipped','diagnosticOnly')) {Need ($summary[$key] -ceq '1') "Survey $key"}
        foreach($key in @('ownerSubmitted','ownerUncertain','productionAccepted','parityCertified')) {Need ($summary[$key] -ceq '0') "Survey $key"}
        $requests=@($current | Where-Object {$_ -match '\bNativeWaterNormalSurveyRequest v1 '}); Need ($requests.Count -eq 1) 'Unique actual parity request'
        $request=Fields $requests[0]; $required=1-$offset
        Need ($request.requiredOddHeight -ceq [string]$required -and $request.oddHeight -ceq [string]$required -and
            $summary.oddHeight -ceq [string]$required -and [int]$summary.height%2 -eq $required -and
            $request.width -ceq $summary.width -and $request.height -ceq $summary.height) 'Actual odd then even extents, not guessed window dimensions'
        $controls=@($current | Where-Object {$_ -match '\bNativeWaterNormalPairedControl v1 '})
        Need ($controls.Count -eq [int]$summary.selected) 'Every selected point has its own paired result'
        $seen=@{}; $low=0; $recovered=0; $newMismatch=0; $worse=0
        foreach($line in $controls) {
            $point=Fields $line; Need (!$seen.ContainsKey($point.pixel)) 'Duplicate pixel is not independent evidence'; $seen[$point.pixel]=$true
            $point=Check $current -Pixel $point.pixel -Survey
            Need ($point.width -ceq $summary.width -and $point.height -ceq $summary.height) 'Same owned capture extent'
            Need (@('large-rgb-error','lod-effect','low-error-control') -ccontains $point.selection) 'Explicit selection role'
            if($point.selection -ceq 'low-error-control') {
                ++$low; Need ([double]$point.originalError -le [double]([single]0.002)) 'Control was originally below tolerance'
            }
            $recovered+=[int]$point.recoveredPoint; $newMismatch+=[int]$point.newMismatch; $worse+=[int]$point.rgbWorse
        }
        Need ($low -eq 1) 'Low-error selected role actually admitted'
        $results+="frame=$frame extent=$($summary.width)x$($summary.height) points=$($summary.selected) recovered=$recovered newMismatch=$newMismatch worsened=$worse"
    }
    return ,$results
}
if($SelfTest) {
    # Entirely synthetic parser fixtures, never saved or called live evidence.
    $fixture=@()
    foreach($capture in 0..1) {
        $frame=123+$capture; $height=17-$capture; $odd=1-$capture
        $fixture+="NativeWaterNormalSurveyRequest v1 frame=$frame width=16 height=$height oddHeight=$odd requiredOddHeight=$odd"
        foreach($pointIndex in 0..2) {
            $pixel="$($pointIndex+4),7"; $role=if($pointIndex -eq 2){'low-error-control'}else{'large-rgb-error'}
            $error=if($pointIndex -eq 2){'0'}else{'0.0625'}; $recovered=if($pointIndex -eq 2){0}else{1}
            $fixture+="NativeWaterNormalPairedControl v1 frame=$frame pixel=$pixel width=16 height=$height nativeDraw=0 nativePrimitive=0 selection=$role survey=1 oddHeight=$odd completedPasses=14 extraPassBound=14 hr=0x0 nativeInputsValid=1 acceptedWaves=3 sampleOriginalNineRestoreExact=1 nativeLiteralNineExact=1 wrongOwnerNineExact=1 candidateMeasured=1 alphaFadeD32Exact=1 originalNineRestoreExact=1 cachedVSRootRasterTargets=1 interpretable=1 sampleChangedComponents=0 transportChangedFromFine=0 evenTransportNoEffect=$capture originalError=$error candidateError=0 tolerance=0.0020000000949949026 recoveredPoint=$recovered newMismatch=0 rgbWorse=0 originalRGB=$error,0,0 candidateRGB=0,0,0 glRGB=0,0,0 nativeUVGradientOnly=1 literalGLNormalUsed=0 combinedQuadRejectionNotWaived=1 samplingColorNotCertified=1 twoStageLiteralColorMeasured=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
            foreach($wave in 0..2) {
                $fixture+="NativeWaterNormalPairedSample v1 frame=$frame pixel=$pixel wave=$wave width=16 height=$height nativeDraw=0 nativePrimitive=0 fineExact=1 wrongWUnavailableFineFallbackExact=1 transportAnchorsValid=1 accepted=1 nativeUV=0,0 implicitNormal=0,0,1 fineNormal=0,0,1 transportedNormal=0,0,1 samplingColorNotCertified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
            }
            $fixture+="NativeWaterNormalQuadControl v1 frame=$frame pixel=$pixel width=16 height=$height nativeDraw=0 nativePrimitive=0 cachedOriginalNinePointRestoreExact=1 productionAccepted=0 parityCertified=0 interpretable=0"
        }
        $fixture+="NativeWaterNormalQuadOnlySummary v1 frame=$frame width=16 height=$height ownerSubmitted=0 ownerUncertain=0 laterFactorPrimitiveMatrixSkipped=1"
        $fixture+="NativeWaterNormalSurveySummary v1 frame=$frame width=16 height=$height oddHeight=$odd selected=3 pointBound=3 pairedAttempted=3 pairedAccepted=3 lowErrorControls=1 originalStateRestored=1 ownerSubmitted=0 ownerUncertain=0 laterFactorPrimitiveMatrixSkipped=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0"
    }
    $null=CheckSurvey $fixture; $negative=0
    foreach($field in @('pairedAccepted=3','lowErrorControls=1','originalStateRestored=1','requiredOddHeight=0',
        'evenTransportNoEffect=1','nativeLiteralNineExact=1','wrongOwnerNineExact=1','interpretable=1','accepted=1',
        'newMismatch=0','rgbWorse=0','candidateError=0','ownerUncertain=0','productionAccepted=0')) {
        $changed=@($fixture | ForEach-Object {$_ -replace [regex]::Escape($field),($field.Split('=')[0]+'=99')})
        $rejected=$false; try{$null=CheckSurvey $changed}catch{$rejected=$true}
        Need $rejected "Survey parser admitted $field"; ++$negative
    }
    foreach($kind in @('missing-wave','duplicate-point','missing-request','missing-capture','stale-owner','wrong-control-role')) {
        $changed=@($fixture)
        switch($kind) {
            'missing-wave' {$changed=@($changed | Where-Object {$_ -notmatch ' pixel=4,7 wave=2 '})}
            'duplicate-point' {$changed=@($changed | ForEach-Object {$_.Replace('pixel=5,7','pixel=4,7')})}
            'missing-request' {$changed=@($changed | Where-Object {$_ -notmatch 'NativeWaterNormalSurveyRequest'})}
            'missing-capture' {$changed=@($changed | Where-Object {$_ -notmatch 'frame=123 '})}
            'stale-owner' {$changed=@($changed | ForEach-Object {if($_ -match 'PairedSample.* pixel=4,7 wave=0 '){$_.Replace('nativeDraw=0','nativeDraw=1')}else{$_}})}
            'wrong-control-role' {$changed=@($changed | ForEach-Object {$_.Replace('selection=low-error-control','selection=lod-effect')})}
        }
        $rejected=$false; try{$null=CheckSurvey $changed}catch{$rejected=$true}
        Need $rejected "Survey parser admitted $kind"; ++$negative
    }
    Write-Output "[PASS] Odd/even three-point survey parser, $negative rejection tests; synthetic parser fixtures only, live recovery unclaimed"
} else {
    Need (![string]::IsNullOrWhiteSpace($LogPath)) 'Supply actual -LogPath or parser -SelfTest'
    $result=CheckSurvey (Get-Content -LiteralPath $LogPath)
    foreach($row in $result){Write-Output "[PASS] Actual survey $row; controls/restoration exact; diagnosticOnly=1 productionAccepted=0 parityCertified=0"}
}
