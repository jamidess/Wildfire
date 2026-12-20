# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_gl_ownership_frame34667.log'))
# Retired observations only. Private clones are not original shader execution.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_normal_lod_report.ps1')
function Require([bool]$Ok, [string]$Message) { if (-not $Ok) { throw $Message } }
function Fields([string]$Line) {
    $result = @{}
    foreach ($field in [regex]::Matches($Line, '(?:^|\s)(?<key>\w+)=(?<value>\S+)')) {
        $key = $field.Groups['key'].Value
        Require (-not $result.ContainsKey($key)) "Duplicate $key"
        $result[$key] = $field.Groups['value'].Value
    }
    return $result
}
function Rows([string[]]$Lines, [string]$Kind) {
    return @($Lines | Where-Object { $_ -match " : $Kind v\d+ frame=34667\b" })
}
function Row([string[]]$Lines, [string]$Kind) {
    $found = @(Rows $Lines $Kind); Require ($found.Count -eq 1) "Unique $Kind"
    return Fields $found[0]
}
function Gate($Row, [string]$Name, [string]$Value = '1') {
    Require ($Row.ContainsKey($Name) -and $Row[$Name] -ceq $Value) "Rejected $Name=$Value"
}
function Finite($Row, [string]$Name, [int]$Count) {
    Require ($Row.ContainsKey($Name)) "Missing $Name"
    $parts = $Row[$Name].Split(','); Require ($parts.Count -eq $Count) "Vector size $Name"
    foreach ($part in $parts) {
        $value = 0.0
        Require ([double]::TryParse($part, [Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture, [ref]$value)) "Number $Name"
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) "Finite $Name"
    }
}
function Diagnostic($Row) { Gate $Row 'diagnosticOnly'; Gate $Row 'parityCertified' '0' }
function Check([string[]]$Lines) {
    Require (-not ($Lines -match 'truncated')) 'Complete archive'
    $owners = @(Rows $Lines 'NativeWaterGLFragmentOwnership')
    $pairs = @(Rows $Lines 'NativeWaterFragmentOwnershipPair')
    Require ($owners.Count -eq 16 -and $pairs.Count -eq 16) 'Sixteen actual private fragment pairs'
    # The older same-name summary is a CPU hypothesis; never use it as actual ID evidence.
    $summaries = @(Rows $Lines 'NativeWaterFragmentOwnershipSummary')
    $actual = @($summaries | Where-Object { $_ -match ' attempted=' })
    $model = @($summaries | Where-Object { $_ -match ' GLPrimitiveIsCPUHypothesis=' })
    Require ($summaries.Count -eq 2 -and $actual.Count -eq 1 -and $model.Count -eq 1) 'Distinct actual and CPU-hypothesis summaries'
    $summary = Fields $actual[0]; Diagnostic $summary
    foreach ($field in 'expected','attempted','accepted','same') { Gate $summary $field '16' }
    foreach ($field in 'rejected','unavailable','different','extraNativeGpuPasses') { Gate $summary $field '0' }
    Gate $summary 'bound' '17'; Gate $summary 'extraGLPixelPassesPerPoint' '4'
    foreach ($field in 'exactOriginalStoredRGBAGated','globalObserverRGBAGateUnchanged','unavailableIsNotAgreement') { Gate $summary $field }
    Gate (Fields $model[0]) 'GLPrimitiveIsCPUHypothesis'
    $byPixel = @{}; $seen = @{}
    foreach ($line in $owners) {
        $owner = Fields $line; Diagnostic $owner
        Require ($owner.pixel -match '^\d+,\d+$' -and -not $byPixel.ContainsKey($owner.pixel)) 'Unique original pixel'
        foreach ($field in 'mappingValid','complete','accepted','exactCloneRGBAReferencePositionGated',
            'exactOriginalStoredRGBAGated','originalGLExecutionUnobserved','compilerPerturbationNotExcluded') { Gate $owner $field }
        Gate $owner 'source' 'private-fragment-gl_PrimitiveID'; Gate $owner 'passes' '4'
        Gate $owner 'storageFormat' '34842'; Gate $owner 'storageConversion' 'private-one-pixel-GPU-blit'
        Gate $owner 'drawMapping' 'original-indexed-triangle-order'
        Finite $owner 'storedCloneRGBA' 4; Finite $owner 'originalRGBA' 4
        Gate $owner 'storedCloneRGBA' $owner.originalRGBA
        foreach ($field in 'globalPrimitive','draw','localPrimitive') { Require ($owner[$field] -match '^\d+$') 'Integral owner' }
        Require ($owner.packet -match '^\d+,\d+,\d+,\d+$') 'Integral source packet'
        $packet = @($owner.packet.Split(',') | ForEach-Object { [int]$_ })
        Require ($packet[0] -eq ([int]$owner.globalPrimitive + 1) -and $packet[1] -eq ([int]$owner.draw + 1) -and
            $packet[2] -eq ([int]$owner.localPrimitive + 1) -and $packet[2] -le $packet[3]) 'Restart-local ID and draw range'
        $byPixel[$owner.pixel] = $owner
    }
    foreach ($line in $pairs) {
        $pair = Fields $line; Diagnostic $pair
        Require ($byPixel.ContainsKey($pair.pixel) -and -not $seen.ContainsKey($pair.pixel)) 'Complete unique pair mapping'
        $seen[$pair.pixel] = $true; $owner = $byPixel[$pair.pixel]
        foreach ($field in 'glAccepted','nativeRawAccepted','drawMappingMatches','accepted','exactOriginalStoredRGBAMatches',
            'same','cpuCoverageNotUsed','originalGLProductionColorGated','exactOriginalStoredRGBAGated',
            'globalObserverRGBAGateUnchanged','failedProbeIsNotAgreement','compilerPerturbationNotExcluded') { Gate $pair $field }
        Gate $pair 'glSource' 'private-fragment-gl_PrimitiveID'
        foreach ($api in 'gl','native') {
            Gate $pair "${api}Primitive" $owner.globalPrimitive
            Gate $pair "${api}Draw" $owner.draw; Gate $pair "${api}Local" $owner.localPrimitive
        }
    }
    $selected = $byPixel['3526,1255']; Require ($null -ne $selected) 'Selected original point'
    Gate $selected 'globalPrimitive' '23098'; Gate $selected 'draw' '8'; Gate $selected 'localPrimitive' '58'
    Gate $selected 'originalRGBA' '0.12841796875,0.11767578125,0.1085205078125,0'
    $report = Get-WaterNormalLodReport -Lines $Lines -Frame 34667
    Require ($report.Expected -eq 16 -and $report.Accepted -eq 11 -and $report.Skipped -eq 5 -and $report.Samples -eq 33) 'Independent normal cohort'
    Require ($report.PositiveLodDeltas -eq 6 -and $report.NegativeLodDeltas -eq 5 -and $report.ZeroLodDeltas -eq 22) 'Signed LOD differences, no global offset'
    $point = @($report.Points | Where-Object Pixel -CEQ '3526,1255')
    Require ($point.Count -eq 1 -and $point[0].Class -ceq 'LOD-only') 'Selected LOD closure, not whole-frame attribution'
    $literal = Row $Lines 'NativeWaterNormalLiteralControl'; Diagnostic $literal
    foreach ($field in 'inactiveOriginalRGBAExact','nativeLiteralNinePlaneExact','candidateMeasured','alphaFadeD32Exact',
        'cachedOriginalNinePointRestoreExact','cachedVSRootRasterTargets','interpretable','recoveredPoint','fullObserverGateNotWaived') { Gate $literal $field }
    Gate $literal 'pixel' '3526,1255'; Gate $literal 'nativeDraw' '8'; Gate $literal 'nativePrimitive' '23098'
    Gate $literal 'completedPasses' '4'; Gate $literal 'originalError' '0.03668212890625'; Gate $literal 'candidateError' '0.0001220703125'
    Gate $literal 'epsilonUnchanged' '.05'; Gate $literal 'tolerance' '0.0020000000949949026'
    $fine = Row $Lines 'NativeWaterNormalGradientControl'; Diagnostic $fine
    foreach ($field in 'inactiveOriginalNinePlaneExact','defaultNativeGradientNinePlaneExact','fineMeasured','alphaFadeD32Exact',
        'cachedOriginalNinePointRestoreExact','interpretable','fullObserverGateNotWaived') { Gate $fine $field }
    Gate $fine 'fineError' $literal.originalError; Gate $fine 'rgbImproved' '0'; Gate $fine 'productionAccepted' '0'
    $waves = @(Rows $Lines 'NativeWaterNormalGradientObservation'); Require ($waves.Count -eq 3) 'Three derivative observations'
    foreach ($wave in 0,1,2) {
        $found = @($waves | Where-Object { $_ -match " wave=$wave " }); Require ($found.Count -eq 1) 'Unique wave'
        $row = Fields $found[0]; Diagnostic $row
        foreach ($field in 'accepted','originalColorSpecNormalD32FadeExact','defaultNormalSampleExact','originalUVGradientQueryLODExact',
            'cachedOriginalNinePointRestoreExact','calculatedFineLodNotHardwareOracle','fullObserverGateNotWaived') { Gate $row $field }
        Gate $row 'pixel' '3526,1255'; Gate $row 'derivativesChanged' '0'; Gate $row 'normalComponentsChanged' '0'
        Finite $row 'defaultDXDY' 4; Finite $row 'fineDXDY' 4; Finite $row 'defaultNormal' 3; Finite $row 'fineNormal' 3
        Gate $row 'fineDXDY' $row.defaultDXDY; Gate $row 'fineNormal' $row.defaultNormal
        $samples = @(Rows $Lines 'NativeWaterNativeLodNormalSample' | Where-Object { $_ -match " pixel=3526,1255 wave=$wave " })
        Require ($samples.Count -eq 1) 'Paired explicit control'; $sample = Fields $samples[0]
        Gate $sample 'nativeAtNativeLod' $row.defaultNormal; Gate $sample 'sharedNativeUnclampedLod' $row.nativeImplicitQueryLOD
        Gate $sample 'lodDelta' $(if ($wave -eq 2) { '-0.00390625' } else { '0' })
    }
    foreach ($kind in 'NativeWaterDepthControl','NativeWaterReverseDepthControl','NativeWaterProjectionControl') {
        $rows = @(Rows $Lines $kind); Require ($rows.Count -eq 3) 'Complete selected depth/projection controls'
        foreach ($sample in 0,1,2) {
            $found = @($rows | Where-Object { $_ -match " sample=$sample " }); Require ($found.Count -eq 1) 'Unique depth sample'
            $row = Fields $found[0]; Gate $row 'pixel' '3526,1255'; Gate $row 'parityCertified' '0'
            if ($kind -eq 'NativeWaterProjectionControl') {
                Gate $row 'matrixBitEqual'; Gate $row 'nativeMinusGL' '0,0,0,0'
                Finite $row 'glNdcHomZWFinalZ' 4; Finite $row 'nativeNdcHomZWFinalZ' 4
                Gate $row 'nativeNdcHomZWFinalZ' $row.glNdcHomZWFinalZ
            }
            elseif ($kind -eq 'NativeWaterDepthControl') {
                Gate $row 'nativeMinusGLSampleFetch' '0,0'
                Gate $row 'sharedTexel' $(if ($sample -eq 0) { '3526,1255' } else { '3543,1255' })
                $depth = if ($sample -eq 0) { '0.997050345' } else { '0.997039616' }
                Gate $row 'glSampleFetch' "$depth,$depth"; Gate $row 'nativeSampleLoad' "$depth,$depth"
                Gate $row 'uploadedCpuTexel' $depth
            } else {
                Gate $row 'apiSampleMismatch' '0'; Gate $row 'exactFetchMismatch' '0'
                Gate $row 'sharedTexel' $(if ($sample -eq 0) { '3526,1255' } else { '3543,1254' })
                $depth = if ($sample -eq 0) { '0.997050345' } else { '0.997036099' }
                Gate $row 'glLiteralAtNativeUV' $depth; Gate $row 'nativeLiteralAtNativeUV' $depth
                Gate $row 'glFetchNativeLoadCpu' "$depth,$depth,$depth"
            }
        }
    }
    $guard = Row $Lines 'NativeWaterDepthBoundaryGuardControlPoint'; Diagnostic $guard
    foreach ($field in 'measured','exactBaselinePacketAndRGB','unchangedNonTargetPreGuardInputs','accepted',
        'negativePacketAndOriginalRGBAExactRequired','candidateAlphaExact','sampledDepthDisagreementControl',
        'literalZOnlyAtGuard','shorelineFadeUnchanged','baselineVSBytecodeExact') { Gate $guard $field }
    Gate $guard 'pixel' '3526,1255'; Gate $guard 'guardGlNativeControl' '1,2,1'
    Gate $guard 'sampledWarpDepthGlNative' '0.997039616,0.997036099'
    Gate $guard 'guardMarginGlNative' '0.00183105469,-0.0353546143'
    Gate $guard 'baselineColorError' '0.0366821289'; Gate $guard 'candidateColorError' '0.000183105469'
    $observer = Row $Lines 'NativeWaterObserverFactorSummary'; Diagnostic $observer
    foreach ($field in 'expected','completed','restored') { Gate $observer $field '46' }
    foreach ($field in 'fullObserverExactOriginalRGBA','originalBaselineAccepted','productionAccepted') { Gate $observer $field '0' }
    Gate $observer 'fullObserverExactOriginalDepth'; Gate $observer 'originalFullObserverGateStillRequired'; Gate $observer 'noMismatchWaiver'
    return $report
}
$lines = @(Get-Content -LiteralPath $Archive); $null = Check $lines
$rejected = 0
foreach ($case in @(
    @('NativeWaterGLFragmentOwnership','source=private-fragment-gl_PrimitiveID','source=CPU-hypothesis'),
    @('NativeWaterGLFragmentOwnership','mappingValid=1','mappingValid=0'),
    @('NativeWaterGLFragmentOwnership','complete=1','complete=0'),
    @('NativeWaterGLFragmentOwnership','exactOriginalStoredRGBAGated=1','exactOriginalStoredRGBAGated=0'),
    @('NativeWaterGLFragmentOwnership','storedCloneRGBA=0.1876220703125','storedCloneRGBA=NaN'),
    @('NativeWaterGLFragmentOwnership','storedCloneRGBA=0.1876220703125','storedCloneRGBA=0.1875'),
    @('NativeWaterGLFragmentOwnership','packet=23115,9,75,128','packet=23115,9,74,128'),
    @('NativeWaterGLFragmentOwnership','originalGLExecutionUnobserved=1','originalGLExecutionUnobserved=0'),
    @('NativeWaterFragmentOwnershipPair','nativePrimitive=23114','nativePrimitive=23115'),
    @('NativeWaterFragmentOwnershipPair','drawMappingMatches=1','drawMappingMatches=0'),
    @('NativeWaterFragmentOwnershipPair','cpuCoverageNotUsed=1','cpuCoverageNotUsed=0'),
    @('NativeWaterFragmentOwnershipPair','compilerPerturbationNotExcluded=1','compilerPerturbationNotExcluded=0'),
    @('NativeWaterNormalLiteralControl','candidateError=0.0001220703125','candidateError=0.03668212890625'),
    @('NativeWaterNormalGradientControl','fineError=0.03668212890625','fineError=0'),
    @('NativeWaterNormalGradientObservation','defaultNormalSampleExact=1','defaultNormalSampleExact=0'),
    @('NativeWaterReverseDepthControl','apiSampleMismatch=0','apiSampleMismatch=1'),
    @('NativeWaterDepthControl','glSampleFetch=0.997050345','glSampleFetch=0.9'),
    @('NativeWaterProjectionControl','matrixBitEqual=1','matrixBitEqual=0'),
    @('NativeWaterDepthBoundaryGuardControlPoint','guardGlNativeControl=1,2,1','guardGlNativeControl=1,1,1'),
    @('NativeWaterObserverFactorSummary','originalBaselineAccepted=0','originalBaselineAccepted=1')
)) {
    $target = @(Rows $lines $case[0])[0]; $changed = $target.Replace($case[1],$case[2])
    Require ($changed -cne $target) 'Effective mutation'; $failed = $false
    try { $null = Check @($lines | ForEach-Object { if ($_ -ceq $target) { $changed } else { $_ } }) } catch { $failed = $true }
    Require $failed "Rejected false evidence $($case[0])/$($case[1])"; ++$rejected
}
foreach ($kind in 'NativeWaterGLFragmentOwnership','NativeWaterFragmentOwnershipPair','NativeWaterNormalGradientObservation','NativeWaterDepthControl') {
    $target = @(Rows $lines $kind)[0]; $failed = $false
    try { $null = Check @($lines | Where-Object { $_ -cne $target }) } catch { $failed = $true }
    Require $failed "Missing $kind is unavailable, not agreement"
}
Write-Output '[PASS] frame34667: 16/16 actual private fragment pairs agree; exact stored original RGBA, ordered draw/local ID gates; CPU-hypothesis summary kept separate'
Write-Output '[PASS] Normal cohort 11/16 accepted, 33 exact controls; LOD signs +6/-5/zero22; selected 3526,1255 LOD-only, fine/default unchanged'
Write-Output '[PASS] Shared-coordinate depth/projection exact; GL warp texel3543,1255 versus native3543,1254; guard1/2, literal controls recover selected RGB below tolerance'
Write-Output "[PASS] $rejected false evidence mutations and four missing-row negatives rejected; original observer RGBA remains rejected, no production/parity waiver"
