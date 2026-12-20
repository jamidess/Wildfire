# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Executable = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-water-observer-disassembly.exe')
)

# Offline DXBC evidence only. No device, window, capture or GPU submission.
# These exact-stream checks describe the current compiler output; they are
# intentionally not a shader interpreter or a proof of GPU equivalence.
$ErrorActionPreference = 'Stop'
$sourceTest = @(& $Executable source-policy-test)
if ($LASTEXITCODE -ne 0 -or $sourceTest.Count -ne 1 -or
    $sourceTest[0] -ne 'OfflineWaterPrecisionSourceTest exactCopies=1 defaultImmutable=1 missingDuplicateNullRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0') {
    throw 'Narrow source-copy guard tests failed'
}
Write-Output $sourceTest[0]
$shapeSourceTest = @(& $Executable output-shape-test)
if ($LASTEXITCODE -ne 0 -or $shapeSourceTest.Count -ne 1 -or
    $shapeSourceTest[0] -ne 'OfflineWaterOutputShapeSourceTest exactCopies=1 defaultImmutable=1 missingDuplicateNullReapplicationRejected=1 partialPublication=0 policies=2 deviceCreated=0 gpuSubmitted=0') {
    throw 'Output-shape source-copy guard tests failed'
}
Write-Output $shapeSourceTest[0]
$modeNames = @('original', 'full', 'noexports', 'bit4', 'minimal', 'uv', 'ids', 'zero', 'precision-base', 'precision-zero', 'wave-precision-base', 'wave-precision-zero', 'normalized-wave-precision-base', 'normalized-wave-precision-zero', 'surface-normal-precision-base', 'surface-normal-precision-zero', 'view-vector-precision-base', 'view-vector-precision-zero', 'world-view-precision-base', 'world-view-precision-zero')
$modeMasks = @(0, 31, 0, 4, 6, 6, 6, 6, 0, 6, 0, 6, 0, 6, 0, 6, 0, 6, 0, 6)
$componentMasks = @(0, 3, 0, 0, 3, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
$instructions = @{}
$declarations = @{}
for ($modeIndex = 0; $modeIndex -lt $modeNames.Count; ++$modeIndex) {
    $modeName = $modeNames[$modeIndex]
    $resultLines = @(& $Executable $modeName)
    if ($LASTEXITCODE -ne 0) { throw "Compiler/disassembly failed for $modeName" }
    if ($resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1") {
        throw "Incomplete disassembly for $modeName"
    }
    if ($resultLines[0] -notmatch "exportMask=$($modeMasks[$modeIndex]) wave1ComponentMask=$($componentMasks[$modeIndex]) " -or
        $resultLines[0] -notmatch "preciseDiffuse=$([int]($modeIndex -in @(8, 9))) preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=$([int]($modeIndex -in @(10, 11))) " -or
        $resultLines[0] -notmatch "preciseDependency=$(if ($modeIndex -in @(12, 13)) { 'precise-wave-normalized' } elseif ($modeIndex -in @(14, 15)) { 'precise-surface-normal' } elseif ($modeIndex -in @(16, 17)) { 'precise-view-vector' } elseif ($modeIndex -in @(18, 19)) { 'precise-world-view' } else { 'none' }) " -or
        $resultLines[0] -notmatch 'strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$') {
        throw "Unexpected compilation configuration for $modeName"
    }
    $instructions[$modeName] = @($resultLines | Where-Object { $_ -match '^\s*\d+:' } |
        ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    $declarations[$modeName] = @($resultLines | Where-Object { $_ -match '^\s+dcl_' })
    if ($instructions[$modeName].Count -lt 1700) { throw "Missing instructions for $modeName" }
    if ($resultLines -notcontains '      dcl_globalFlags refactoringAllowed') {
        throw "Unexpected refactoring declaration for $modeName"
    }
    Write-Output $resultLines[0]
}

# Independent literal movement oracles. No opcode/register/annotation
# normalization: every instruction outside these disjoint swaps stays exact.
$shapeModes = @('original', 'noexports', 'bit4', 'zero', 'full')
$targetSignature = @(0..7 | ForEach-Object { "// SV_Target                $_   xyzw        $_   TARGET   float   xyzw" })
foreach ($shapePolicy in @('observer-field-order', 'observer-export-order')) {
    $shapeStreams = @{}
    for ($modeIndex = 0; $modeIndex -lt $shapeModes.Count; ++$modeIndex) {
        $modeName = $shapeModes[$modeIndex]
        $shapeLines = @(& $Executable $modeName $shapePolicy)
        $expectedSource = if ($modeName -in @('original', 'full')) { 'native-water' } else { 'native-water-export-group' }
        $expectedBytes = @(55328, 55472, 55360, 55280, 55392)[$modeIndex]
        $expectedCount = @(1768, 1768, 1764, 1762, 1755)[$modeIndex]
        $expectedTemps = @(25, 25, 25, 23, 23)[$modeIndex]
        $expectedInputs = if ($modeName -eq 'original') { 9 } else { 12 }
        $expectedFloat = if ($modeName -eq 'full') { 832 } else { 831 }
        $expectedBytecodeExact = [int]($shapePolicy -eq 'observer-export-order' -or $modeName -eq 'bit4')
        if ($LASTEXITCODE -ne 0 -or $shapeLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
            $shapeLines[0] -cne "OfflineWaterPS mode=$modeName sourceName=$expectedSource exportMask=$(@(0,0,4,6,31)[$modeIndex]) wave1ComponentMask=$(@(0,0,0,0,3)[$modeIndex]) bytes=$expectedBytes instructions=$expectedCount temporaryRegisters=$expectedTemps inputs=$expectedInputs outputs=8 floatInstructions=$expectedFloat macroDefaultsPreserved=$([int]($modeName -eq 'full')) preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=none sourceShape=$shapePolicy baselineBytecodeExact=$expectedBytecodeExact strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0") {
            throw 'Output-shape compiler configuration/completeness changed'
        }
        $signature = @($shapeLines | Where-Object { $_ -match '^// SV_Target' })
        $shapeDeclarations = @($shapeLines | Where-Object { $_ -match '^\s+dcl_' })
        if (($signature -join "`n") -cne ($targetSignature -join "`n") -or
            ($shapeDeclarations -join "`n") -cne ($declarations[$modeName] -join "`n")) {
            throw 'Output-shape target/input/resource declarations changed'
        }
        $stream = @($shapeLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
        $expected = @($instructions[$modeName])
        $swapStarts = @()
        if ($shapePolicy -eq 'observer-field-order') {
            $swapStarts = switch ($modeName) {
                'original' { @(1719, 1727, 1747, 1757) }
                'noexports' { @(1719, 1727, 1747, 1757) }
                'zero' { @(1759) }
                'full' { @(1749) }
                default { @() }
            }
        }
        foreach ($swapStart in $swapStarts) {
            if ($expected[$swapStart] -notmatch '^mov ' -or $expected[$swapStart + 1] -notmatch '^mov ') {
                throw 'Output-shape swap oracle is not two adjacent mov instructions'
            }
            $saved = $expected[$swapStart]
            $expected[$swapStart] = $expected[$swapStart + 1]
            $expected[$swapStart + 1] = $saved
        }
        if ($stream.Count -ne $expectedCount -or ($stream -join "`n") -cne ($expected -join "`n") -or
            @($stream | Where-Object { $_ -match '\[precise' }).Count -ne 0) {
            throw "Unrecorded whole-stream output-shape change: $modeName/$shapePolicy"
        }
        $shapeStreams[$modeName] = $stream
        Write-Output $shapeLines[0]
        Write-Output "OfflineWaterOutputShape mode=$modeName policy=$shapePolicy swappedMovPairs=$($swapStarts.Count) changedInstructions=$($swapStarts.Count * 2) allInstructionsChecked=1 declarationsExact=1 targetSignatureExact=1 arithmeticOperandStreamExact=1 gpuEquivalenceProven=0"
    }
    if (($shapeStreams.original -join "`n") -cne ($shapeStreams.noexports -join "`n")) {
        throw 'Output-shape original/noexports streams differ'
    }
}

# Independent literal sample/remap and wave-blend instruction oracles.
# Full operand strings are compared, not just opcode histograms/register counts.
$normalPrefix = @()
$sampleCoordinates = @('v2.xyxx', 'v3.xyxx', 'v3.zwzz', 'v2.xyxx', 'v3.xyxx', 'v3.zwzz')
for ($sampleIndex = 0; $sampleIndex -lt 6; ++$sampleIndex) {
    $mapIndex = [int][Math]::Floor($sampleIndex / 3)
    $normalPrefix += "sample_indexable [precise(xyz)](texture2d)(float,float,float,float) r$sampleIndex.xyz, $($sampleCoordinates[$sampleIndex]), t$mapIndex.xyzw, s$mapIndex"
    $normalPrefix += "mul [precise(xyz)] r$sampleIndex.xyz, r$sampleIndex.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000)"
    $normalPrefix += "add [precise(xyz)] r$sampleIndex.xyz, r$sampleIndex.xyzx, l(-1.000000, -1.000000, -1.000000, 0.000000)"
}
$wavePrefix = $normalPrefix + @(
    'add [precise(xyz)] r3.xyz, -r0.xyzx, r3.xyzx',
    'mul [precise(xyz)] r3.xyz, r3.xyzx, cb0[12].yyyy',
    'add [precise(xyz)] r0.xyz, r0.xyzx, r3.xyzx',
    'add [precise(xyz)] r3.xyz, -r1.xyzx, r4.xyzx',
    'mul [precise(xyz)] r3.xyz, r3.xyzx, cb0[12].yyyy',
    'add [precise(xyz)] r1.xyz, r1.xyzx, r3.xyzx',
    'add [precise(xyz)] r3.xyz, -r2.xyzx, r5.xyzx',
    'mul [precise(xyz)] r3.xyz, r3.xyzx, cb0[12].yyyy',
    'add [precise(xyz)] r2.xyz, r2.xyzx, r3.xyzx',
    'mul [precise(xyz)] r3.xyz, r1.xyzx, l(0.400000, 0.400000, 0.400000, 0.000000)',
    'add [precise(xyz)] r3.xyz, r0.xyzx, r3.xyzx',
    'mul [precise(xyz)] r4.xyz, r2.xyzx, l(0.600000, 0.600000, 0.600000, 0.000000)',
    'add [precise(xyz)] r3.xyz, r3.xyzx, r4.xyzx',
    'mul [precise(xyz)] r4.xyz, r3.xyzx, l(0.500000, 0.500000, 0.500000, 0.000000)'
)
foreach ($narrowPolicy in @('precise-normal-samples', 'precise-wave-sum')) {
    $prefix = if ($narrowPolicy -eq 'precise-normal-samples') { $normalPrefix } else { $wavePrefix }
    $offset = if ($narrowPolicy -eq 'precise-normal-samples') { 6 } else { 11 }
    $basePrefixLength = $prefix.Count - $offset
    $narrowStreams = @{}
    foreach ($modeName in @('original', 'noexports', 'bit4', 'zero', 'full')) {
        $narrowResult = @(& $Executable $modeName $narrowPolicy)
        if ($LASTEXITCODE -ne 0 -or $narrowResult[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1") {
            throw "Incomplete narrow policy: $modeName/$narrowPolicy"
        }
        $expectedPolicyFlags = if ($offset -eq 6) { 'preciseNormalSamples=1 preciseWaveSum=0' } else { 'preciseNormalSamples=0 preciseWaveSum=1' }
        if ($narrowResult[0] -notmatch "preciseDiffuse=0 preciseFade=0 preciseReflection=0 $expectedPolicyFlags " -or
            $narrowResult[0] -notmatch 'strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$') {
            throw "Unexpected narrow compile configuration: $modeName/$narrowPolicy"
        }
        $narrow = @($narrowResult | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
        $narrowStreams[$modeName] = $narrow
        if ($narrow.Count -ne $instructions[$modeName].Count + $offset -or
            (@($narrow | Where-Object { $_ -match '\[precise' }).Count) -ne $prefix.Count -or
            (($narrow[0..($prefix.Count - 1)] -join "`n") -cne ($prefix -join "`n"))) {
            throw "Unexpected precise prefix/propagation: $modeName/$narrowPolicy"
        }
        # Do not silently normalize compiler side effects away. Exactly four
        # collateral operand/opcode rewrites, plus a two-multiply order swap
        # for wave-sum, are explicitly recorded and checked in this compiler.
        $indices = switch ($modeName) {
            'full' { @(230, 277, 284, 745) }
            'bit4' { @(232, 279, 286, 751) }
            'zero' { @(232, 279, 286, 751) }
            default { @(232, 279, 286, 750) }
        }
        $sideChanges = 0
        for ($instructionIndex = $basePrefixLength; $instructionIndex -lt $instructions[$modeName].Count; ++$instructionIndex) {
            $base = $instructions[$modeName][$instructionIndex]
            $expected = $base
            if ($offset -eq 11 -and $instructionIndex -in @(65, 66)) {
                $expected = $instructions[$modeName][131 - $instructionIndex]
            } elseif ($instructionIndex -eq $indices[0]) {
                if ($base -notmatch '^mul_sat (r\d+\.[xyzw]), (r\d+\.[xyzw]), l\(-2\.000000\)$') { throw 'Unexpected sign rewrite source' }
                $expected = "mul_sat $($Matches[1]), -$($Matches[2]), l(2.000000)"
            } elseif ($instructionIndex -in @($indices[1], $indices[2])) {
                if ($base -notmatch '^add (r\d+\.[xyzw]), (r\d+\.[xyzw]), \2$') { throw 'Unexpected doubling rewrite source' }
                $expected = "mul $($Matches[1]), $($Matches[2]), l(2.000000)"
            } elseif ($instructionIndex -eq $indices[3]) {
                if ($base -notmatch '^mad (r\d+\.[xyzw]), (r\d+\.[xyzw]), l\(2\.000000\), l\(-1\.000000\)$') { throw 'Unexpected mad operand swap source' }
                $expected = "mad $($Matches[1]), l(2.000000), $($Matches[2]), l(-1.000000)"
            }
            if ($narrow[$instructionIndex + $offset] -cne $expected) {
                throw "Unexpected downstream change at $instructionIndex : $modeName/$narrowPolicy"
            }
            if ($base -cne $expected) { ++$sideChanges }
        }
        if ($sideChanges -ne $(if ($offset -eq 6) { 4 } else { 6 })) { throw 'Unexpected collateral change count' }
        Write-Output "OfflineWaterNarrowPrecision mode=$modeName policy=$narrowPolicy preciseInstructions=$($prefix.Count) addedInstructions=$offset collateralInstructions=$sideChanges remainingOperandStreamExact=1 deviceCreated=0 gpuSubmitted=0 causeProven=0"
    }
    if (($narrowStreams.original -join "`n") -cne ($narrowStreams.noexports -join "`n")) {
        throw "Narrow original/noexports numbered streams differ: $narrowPolicy"
    }
    if ($narrowPolicy -eq 'precise-wave-sum') { $waveStreams = $narrowStreams }
}
# Normalization adds only three precise annotations to the measured wave-sum
# stream. Full operands/order/registers MUST match everywhere else, not merely
# an opcode histogram. This bounds DXBC differences, not native GPU behavior.
$normalizedStreams = @{}
$normalizationInstructions = @(
    'dp3 [precise(w)] r0.w, r4.xyzx, r4.xyzx',
    'rsq [precise(w)] r0.w, r0.w',
    'mul [precise(xyz)] r5.xyz, r0.wwww, r4.xyzx'
)
foreach ($modeName in @('original', 'noexports', 'bit4', 'zero', 'full')) {
    $resultLines = @(& $Executable $modeName precise-wave-normalized)
    if ($LASTEXITCODE -ne 0 -or $resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
        $resultLines[0] -notmatch 'preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=precise-wave-normalized strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$') {
        throw "Incomplete/unexpected normalization configuration: $modeName"
    }
    $normalized = @($resultLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    $normalizedStreams[$modeName] = $normalized
    if ($normalized.Count -ne $waveStreams[$modeName].Count -or
        @($normalized | Where-Object { $_ -match '\[precise' }).Count -ne 35) { throw 'Normalization footprint changed' }
    for ($instructionIndex = 0; $instructionIndex -lt $normalized.Count; ++$instructionIndex) {
        $expected = if ($instructionIndex -in @(32, 33, 34)) { $normalizationInstructions[$instructionIndex - 32] } else { $waveStreams[$modeName][$instructionIndex] }
        if ($normalized[$instructionIndex] -cne $expected) { throw "Unexpected normalization delta at $instructionIndex : $modeName" }
    }
    Write-Output $resultLines[0]
    Write-Output "OfflineWaterNormalizedWave mode=$modeName preciseInstructions=35 additionalPreciseAnnotations=3 waveSumOtherInstructionsExact=1 addedInstructionsVsWaveSum=0 deviceCreated=0 gpuSubmitted=0 causeProven=0"
}
if (($normalizedStreams.original -join "`n") -cne ($normalizedStreams.noexports -join "`n")) { throw 'Normalized original/noexports differ' }
# Surface-normal precision has an exact53-instruction prefix but also changes
# allocation/operands downstream. Check EVERY literal suffix delta against the
# reviewed snapshot. Never rename registers or commute operands to hide them.
$surfaceDeltaData = Get-Content -Raw -LiteralPath (Join-Path $PSScriptRoot 'firedodo_water_surface_normal_dxbc_delta.json') | ConvertFrom-Json
if ($surfaceDeltaData.schema -ne 1 -or @($surfaceDeltaData.modes.PSObject.Properties).Count -ne 5) { throw 'Invalid surface delta snapshot' }
$surfaceAdditionalPrefix = @(
    'mul [precise(xyz)] r6.xyz, r5.xyzx, l(0.350000, 0.350000, 0.150000, 0.000000)',
    'add [precise(xyz)] r6.xyz, r6.xyzx, v1.xyzx',
    'dp3 [precise(w)] r0.w, r6.xyzx, r6.xyzx',
    'rsq [precise(w)] r0.w, r0.w',
    'mul [precise(xyz)] r6.xyz, r0.wwww, r6.xyzx',
    'lt [precise(w)] r0.w, l(0.500000), cb1[39].w',
    'mul [precise(xyz)] r7.xyz, r5.xxxx, v6.xyzx',
    'mul [precise(xyz)] r8.xyz, v1.yzxy, v6.zxyz',
    'mul [precise(xyz)] r9.xyz, v1.zxyz, v6.yzxy',
    'add [precise(xyz)] r8.xyz, r8.xyzx, -r9.xyzx',
    'mul [precise(xyz)] r9.xyz, r5.yyyy, r8.xyzx',
    'add [precise(xyz)] r7.xyz, r7.xyzx, r9.xyzx',
    'mul [precise(xyz)] r9.xyz, r5.zzzz, v1.xyzx',
    'add [precise(xyz)] r7.xyz, r7.xyzx, r9.xyzx',
    'dp3 [precise(w)] r1.w, r7.xyzx, r7.xyzx',
    'rsq [precise(w)] r1.w, r1.w',
    'mul [precise(xyz)] r7.xyz, r1.wwww, r7.xyzx',
    'movc [precise(xyz)] r7.xyz, r0.wwww, r7.xyzx, r6.xyzx'
)
$surfaceChangeCounts = @{ original = 160; noexports = 160; bit4 = 279; zero = 68; full = 60 }
$surfaceStreams = @{}
foreach ($modeName in @('original', 'noexports', 'bit4', 'zero', 'full')) {
    $resultLines = @(& $Executable $modeName precise-surface-normal)
    if ($LASTEXITCODE -ne 0 -or $resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
        $resultLines[0] -notmatch 'preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=precise-surface-normal strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$') {
        throw "Incomplete/unexpected surface normal configuration: $modeName"
    }
    $surface = @($resultLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    $surfaceStreams[$modeName] = $surface
    $normal = $normalizedStreams[$modeName]
    $expectedPrefix = @($normal[0..34]) + $surfaceAdditionalPrefix
    if ($surface.Count -ne $normal.Count + 4 -or
        @($surface | Where-Object { $_ -match '\[precise' }).Count -ne 53 -or
        ($surface[0..52] -join "`n") -cne ($expectedPrefix -join "`n")) { throw 'Surface precise prefix/propagation changed' }
    $changes = @($surfaceDeltaData.modes.$modeName)
    if ($changes.Count -ne $surfaceChangeCounts[$modeName]) { throw 'Surface snapshot change count mismatch' }
    $byIndex = @{}
    foreach ($change in $changes) {
        $index = [int]$change.baseline
        if ($index -lt 49 -or $index -ge $normal.Count -or $byIndex.ContainsKey($index) -or
            [int]$change.surface -ne $index + 4 -or $normal[$index] -cne $change.normalized -or
            $change.normalized -ceq $change.surfaceInstruction -or
            ($change.normalized -split ' ')[0] -cne ($change.surfaceInstruction -split ' ')[0]) {
            throw 'Invalid literal surface suffix delta'
        }
        $byIndex[$index] = $change.surfaceInstruction
    }
    for ($instructionIndex = 49; $instructionIndex -lt $normal.Count; ++$instructionIndex) {
        $expected = if ($byIndex.ContainsKey($instructionIndex)) { $byIndex[$instructionIndex] } else { $normal[$instructionIndex] }
        if ($surface[$instructionIndex + 4] -cne $expected) { throw "Unrecorded surface suffix change at $instructionIndex : $modeName" }
    }
    Write-Output $resultLines[0]
    Write-Output "OfflineWaterSurfaceNormal mode=$modeName preciseInstructions=53 addedInstructionsVsNormalized=4 literalSuffixOperandChanges=$($changes.Count) suffixOpcodeSequenceExact=1 allSuffixChangesChecked=1 registersNotNormalized=1 deviceCreated=0 gpuSubmitted=0 causeProven=0"
}
if (($surfaceStreams.original -join "`n") -cne ($surfaceStreams.noexports -join "`n")) { throw 'Surface original/noexports differ' }

# View-vector: independent literal precise footprint plus complete textual
# edit script against the unchanged default stream. No register normalization,
# instruction interpretation, native GPU equivalence or cause claim.
$viewDelta = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'firedodo_water_view_vector_dxbc_delta.json') -Raw | ConvertFrom-Json
if ($viewDelta.schema -ne 1) { throw 'Invalid view-vector snapshot schema' }
$viewModes = @('original', 'noexports', 'bit4', 'zero', 'full')
$viewCounts = @(1772, 1772, 1768, 1766, 1759)
$viewHunkCounts = @(108, 108, 105, 98, 91)
$viewRemovedCounts = @(545, 545, 491, 596, 615)
$viewAddedCounts = @(549, 549, 495, 600, 619)
$viewBytes = @(55460, 55604, 55492, 55412, 55524)
$viewTemps = @(26, 26, 26, 24, 23)
$viewStreams = @{}
for ($modeIndex = 0; $modeIndex -lt $viewModes.Count; ++$modeIndex) {
    $modeName = $viewModes[$modeIndex]
    $resultLines = @(& $Executable $modeName precise-view-vector)
    if ($LASTEXITCODE -ne 0 -or $resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
        $resultLines[0] -notmatch "bytes=$($viewBytes[$modeIndex]) instructions=$($viewCounts[$modeIndex]) temporaryRegisters=$($viewTemps[$modeIndex]) " -or
        $resultLines[0] -notmatch 'preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=precise-view-vector strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$') {
        throw 'View-vector compile policy, metadata or completeness changed'
    }
    $view = @($resultLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    $viewStreams[$modeName] = $view
    $baseline = $instructions[$modeName]
    $preciseIndices = @(42, 44, 63, 115, 116, $(if ($modeName -eq 'full') { 166 } else { 168 }), $(if ($modeName -eq 'full') { 173 } else { 175 }))
    $preciseLiteral = @(
        'lt [precise(w)] r2.w, l(0.500000), cb0[13].x',
        'lt [precise(w)] r2.w, l(1.500000), cb0[13].x',
        'dp3 [precise(w)] r2.w, v4.xyzx, v4.xyzx',
        'rsq [precise(w)] r2.w, r2.w',
        'mul [precise(xyz)] r12.xyz, r2.wwww, v4.xyzx',
        $(if ($modeName -in @('original', 'noexports')) { 'lt [precise(y)] r0.y, l(2.500000), cb0[13].x' } else { 'lt [precise(z)] r0.z, l(2.500000), cb0[13].x' }),
        $(if ($modeName -eq 'bit4') { 'lt [precise(y)] r3.y, l(0.500000), cb1[40].y' } else { 'lt [precise(x)] r3.x, l(0.500000), cb1[40].y' })
    )
    if ($view.Count -ne $viewCounts[$modeIndex] -or @($view | Where-Object { $_ -match '\[precise' }).Count -ne 7) { throw 'View-vector propagation changed' }
    for ($p = 0; $p -lt 7; ++$p) { if ($view[$preciseIndices[$p]] -cne $preciseLiteral[$p]) { throw 'View-vector literal precise footprint changed' } }
    $entry = $viewDelta.modes.$modeName
    $hunks = @($entry.hunks)
    if ($entry.baselineCount -ne $baseline.Count -or $entry.viewCount -ne $view.Count -or $hunks.Count -ne $viewHunkCounts[$modeIndex]) { throw 'View-vector delta metadata changed' }
    $expected = [System.Collections.Generic.List[string]]::new()
    $cursor = 0; $removed = 0; $added = 0
    foreach ($hunk in $hunks) {
        $start = [int]$hunk.beforeStart
        $old = @($hunk.before); $new = @($hunk.after)
        if ($start -lt $cursor -or $start + $old.Count -gt $baseline.Count -or ($old.Count + $new.Count) -eq 0) { throw 'Invalid overlapping/out-of-bounds view-vector delta' }
        for (; $cursor -lt $start; ++$cursor) { $expected.Add($baseline[$cursor]) }
        if ([int]$hunk.afterStart -ne $expected.Count) { throw 'View-vector delta alignment changed' }
        foreach ($instruction in $old) {
            if ($baseline[$cursor] -cne $instruction) { throw 'View-vector delta old literal changed' }
            ++$cursor
        }
        foreach ($instruction in $new) { $expected.Add($instruction) }
        $removed += $old.Count; $added += $new.Count
    }
    for (; $cursor -lt $baseline.Count; ++$cursor) { $expected.Add($baseline[$cursor]) }
    if ($removed -ne $viewRemovedCounts[$modeIndex] -or $added -ne $viewAddedCounts[$modeIndex] -or
        ($expected -join "`n") -cne ($view -join "`n")) { throw 'Unrecorded view-vector full-stream change' }
    Write-Output $resultLines[0]
    Write-Output "OfflineWaterViewVector mode=$modeName preciseInstructions=7 addedInstructions=4 literalHunks=$($hunks.Count) removedInstructions=$removed addedLiteralInstructions=$added allInstructionsChecked=1 registersNotNormalized=1 deviceCreated=0 gpuSubmitted=0 causeProven=0"
}
if (($viewStreams.original -join "`n") -cne ($viewStreams.noexports -join "`n")) { throw 'View-vector original/noexports streams differ' }
# Fresnel remains offline only; its wide propagation is not GPU proof.
# Matched source-shape control must reproduce the unchanged instruction stream.
# World-view precise differs from the already literal-validated view-vector
# stream ONLY at eight explicitly listed annotation edits. No opcode/register/
# operand normalization is permitted; all inherited collateral changes remain.
$worldStreams = @{}
for ($modeIndex = 0; $modeIndex -lt $viewModes.Count; ++$modeIndex) {
    $modeName = $viewModes[$modeIndex]
    $expectedSource = if ($modeName -in @('original', 'full')) { 'native-water' } else { 'native-water-export-group' }
    $expectedMask = @(0, 0, 4, 6, 31)[$modeIndex]
    $expectedComponents = @(0, 0, 0, 0, 3)[$modeIndex]
    $shapeLines = @(& $Executable $modeName world-view-shape)
    if ($LASTEXITCODE -ne 0 -or $shapeLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
        $shapeLines[0] -notmatch "mode=$modeName sourceName=$expectedSource exportMask=$expectedMask wave1ComponentMask=$expectedComponents " -or
        $shapeLines[0] -notmatch 'preciseDependency=world-view-shape strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$') { throw 'World-view shape configuration/completeness failed' }
    $shape = @($shapeLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    if (($shape -join "`n") -cne ($instructions[$modeName] -join "`n")) { throw 'World-view shape is not exact original instruction stream' }
    $resultLines = @(& $Executable $modeName precise-world-view)
    if ($LASTEXITCODE -ne 0 -or $resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
        $resultLines[0] -notmatch "mode=$modeName sourceName=$expectedSource exportMask=$expectedMask wave1ComponentMask=$expectedComponents bytes=$($viewBytes[$modeIndex]) instructions=$($viewCounts[$modeIndex]) temporaryRegisters=$($viewTemps[$modeIndex]) " -or
        $resultLines[0] -notmatch "floatInstructions=$(@(834, 834, 834, 834, 835)[$modeIndex]) macroDefaultsPreserved=$([int]($modeName -eq 'full')) preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=precise-world-view strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$" -or
        $resultLines -notcontains '      dcl_globalFlags refactoringAllowed') { throw 'World-view precision configuration changed' }
    $world = @($resultLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    $expected = @($viewStreams[$modeName].Clone())
    $expected[63] = 'dp3 r2.w, v4.xyzx, v4.xyzx'
    $expected[115] = 'rsq r2.w, r2.w'
    $expected[116] = 'mul r12.xyz, r2.wwww, v4.xyzx'
    $expected[128] = 'dp3 [precise(w)] r2.w, v5.xyzx, v5.xyzx'
    $expected[129] = 'rsq [precise(w)] r2.w, r2.w'
    $expected[130] = 'mul [precise(xyz)] r13.xyz, r2.wwww, v5.xyzx'
    $expected[$(if ($modeName -eq 'full') { 166 } else { 168 })] =
        if ($modeName -in @('original', 'noexports')) { 'lt r0.y, l(2.500000), cb0[13].x' } else { 'lt r0.z, l(2.500000), cb0[13].x' }
    $expected[$(if ($modeName -eq 'full') { 173 } else { 175 })] =
        if ($modeName -eq 'bit4') { 'lt r3.y, l(0.500000), cb1[40].y' } else { 'lt r3.x, l(0.500000), cb1[40].y' }
    if (($expected -join "`n") -cne ($world -join "`n") -or @($world | Where-Object { $_ -match '\[precise' }).Count -ne 5) { throw 'Unrecorded world-view full-stream change' }
    $worldStreams[$modeName] = $world
    Write-Output $shapeLines[0]
    Write-Output $resultLines[0]
    Write-Output "OfflineWaterWorldView mode=$modeName shapeOriginalStreamExact=1 preciseInstructions=5 annotationChangesVsViewVector=8 allOtherInstructionsLiteralExact=1 inheritedCollateralChangesRequired=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0"
}
if (($worldStreams.original -join "`n") -cne ($worldStreams.noexports -join "`n")) { throw 'World-view original/noexports streams differ' }
$dependencyModes = @('original', 'noexports', 'bit4', 'zero', 'full')
foreach ($alternative in @(
    @{ Policy = 'precise-fresnel'; Counts = @(1869, 1869, 1865, 1862, 1856); Precise = @(1407, 1407, 1408, 1406, 1406) }
)) {
    for ($modeIndex = 0; $modeIndex -lt $dependencyModes.Count; ++$modeIndex) {
        $modeName = $dependencyModes[$modeIndex]
        $resultLines = @(& $Executable $modeName $alternative.Policy)
        if ($LASTEXITCODE -ne 0 -or $resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
            $resultLines[0] -notmatch "preciseDependency=$($alternative.Policy) strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$") {
            throw 'Offline alternative configuration/completeness failed'
        }
        $stream = @($resultLines | Where-Object { $_ -match '^\s*\d+:' })
        $preciseCount = @($stream | Where-Object { $_ -match '\[precise' }).Count
        if ($stream.Count -ne $alternative.Counts[$modeIndex] -or $preciseCount -ne $alternative.Precise[$modeIndex]) {
            throw 'Offline alternative propagation changed'
        }
        Write-Output $resultLines[0]
        Write-Output "OfflineWaterDependencyAlternative mode=$modeName policy=$($alternative.Policy) preciseInstructions=$preciseCount liveSelectorAdded=0 gpuEquivalenceProven=0"
    }
}
# These branch-source copies still propagate widely in FXC. Keep them offline.
# Hash the entire numbered-instruction-stripped stream with LF separators and
# no trailing LF. Operand strings, order, precise masks and registers are NOT
# normalized. This is an exact compiler regression, not an equivalence proof.
$fresnelBranchOracles = @(
    @{ Policy = 'precise-fresnel-fallback-factors'; Counts = @(1867, 1867, 1863, 1860, 1854); Precise = @(1369, 1369, 1370, 1369, 1369); Bytes = @(57216, 57360, 57248, 57148, 57280); Float = @(929, 929, 929, 928, 930); Hashes = @(
        '0C7C073333D325767FBFE3C91520B02251B6319C5D56042E341ED9B9A2104D78',
        '0C7C073333D325767FBFE3C91520B02251B6319C5D56042E341ED9B9A2104D78',
        '5089C6FF47CDFD79897CB9F968C104FD4E9589ACF23CDAB9D8152236C564944F',
        '4AB9FE45DD74C7637202A48F0D24E451A1E80E8EF8A18D83AD0E7CC7E463BF87',
        '24AA2046EA2A11164F54AF4C90DFD13EB83E84BE9C1316EC05CFFFF3CF91770C'
    ) }
    @{ Policy = 'precise-fresnel-production-factors'; Counts = @(1867, 1867, 1863, 1860, 1854); Precise = @(1372, 1372, 1373, 1372, 1372); Bytes = @(57216, 57360, 57248, 57148, 57280); Float = @(929, 929, 929, 928, 930); Hashes = @(
        '987DDCA2C6421BDFDDD85BF892D28B784C051B4B3A6DD2AD4B7797396EB80B3C',
        '987DDCA2C6421BDFDDD85BF892D28B784C051B4B3A6DD2AD4B7797396EB80B3C',
        '23DAD5EE2D592F4E7A776E31418FF92E9FCCDD81A398F8B2050409A93FAFDDE6',
        '072BA39A54F28CEB47F60883C581AF86591490BD2F5169B53AC235E87E6890C7',
        '791714DC21A3326B8E868757EACBD1F1C792230763758CE0CCFA1F8AA864B196'
    ) }
    @{ Policy = 'precise-radiance-factor'; Counts = @(1867, 1867, 1863, 1860, 1854); Precise = @(1369, 1369, 1370, 1369, 1369); Bytes = @(57216, 57360, 57248, 57148, 57280); Float = @(929, 929, 929, 928, 930); Hashes = @(
        '5AFF6C7E505C3248CC8A3D7389CDC330E9217257BE04C8EAB60A95EDE1D97306',
        '5AFF6C7E505C3248CC8A3D7389CDC330E9217257BE04C8EAB60A95EDE1D97306',
        '4D469E83ACAB5016D94237ABC8D393DA2BD20166C0BE531DAC6736F5FB919575',
        'F93E1E97223CBEFB8CC79AB4C4967C7C90EB22E76E600312D66224BFC274522E',
        'B94A0A4F0EB421BC1EBA10BF580C50833010815D127B34F818991006501FF192'
    ) }
    @{ Policy = 'precise-fresnel-schlick-cosine'; Counts = @(1866, 1866, 1862, 1859, 1853); Precise = @(1362, 1362, 1363, 1362, 1362); Bytes = @(57188, 57332, 57220, 57120, 57252); Float = @(927, 927, 927, 926, 928); Hashes = @(
        'FE5509029DA65387F8F2447C37142386E0227161FD66B8FED504BA0EA166173F',
        'FE5509029DA65387F8F2447C37142386E0227161FD66B8FED504BA0EA166173F',
        'B492486A6D3FF7E4EE3DEF66604818F2EE575932B911DFACB8284133A96888E0',
        '4B9219EC59D8387AAAD05ED9E084D567252027BC4128ACA211850C22FD8B636F',
        '8C2D48DFB5C4840A448091AB7434895335D20C9078B6C19E9FEDDA4E950CF525'
    ) }
)
$fresnelBranchStreams = @{}
foreach ($branch in $fresnelBranchOracles) {
    $branchStreams = @{}
    for ($modeIndex = 0; $modeIndex -lt $dependencyModes.Count; ++$modeIndex) {
        $modeName = $dependencyModes[$modeIndex]
        $resultLines = @(& $Executable $modeName $branch.Policy)
        $expectedSource = if ($modeName -in @('original', 'full')) { 'native-water' } else { 'native-water-export-group' }
        $expectedMask = @(0, 0, 4, 6, 31)[$modeIndex]
        $expectedComponents = @(0, 0, 0, 0, 3)[$modeIndex]
        if ($LASTEXITCODE -ne 0 -or $resultLines[-1] -ne "OfflineWaterPSEnd mode=$modeName complete=1" -or
            $resultLines[0] -notmatch "mode=$modeName sourceName=$expectedSource exportMask=$expectedMask wave1ComponentMask=$expectedComponents bytes=$($branch.Bytes[$modeIndex]) instructions=$($branch.Counts[$modeIndex]) temporaryRegisters=$(@(26, 26, 26, 25, 24)[$modeIndex]) " -or
            $resultLines[0] -notmatch "floatInstructions=$($branch.Float[$modeIndex]) macroDefaultsPreserved=$([int]($modeName -eq 'full')) preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=$($branch.Policy) strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$" -or
            $resultLines -notcontains '      dcl_globalFlags refactoringAllowed') {
            throw 'Fresnel branch compiler configuration/completeness changed'
        }
        $stream = @($resultLines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
        $branchStreams[$modeName] = $stream
        $preciseCount = @($stream | Where-Object { $_ -match '\[precise' }).Count
        $sha = [System.Security.Cryptography.SHA256]::Create()
        try { $streamHash = [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes(($stream -join "`n")))).Replace('-', '') }
        finally { $sha.Dispose() }
        if ($stream.Count -ne $branch.Counts[$modeIndex] -or $preciseCount -ne $branch.Precise[$modeIndex] -or $streamHash -cne $branch.Hashes[$modeIndex]) {
            throw "Unrecorded full-stream Fresnel branch change: $modeName/$($branch.Policy)"
        }
        Write-Output $resultLines[0]
        Write-Output "OfflineWaterFresnelBranch mode=$modeName policy=$($branch.Policy) preciseInstructions=$preciseCount allInstructionsChecked=1 streamSHA256=$streamHash registersNotNormalized=1 liveSelectorAdded=0 gpuEquivalenceProven=0"
    }
    if (($branchStreams.original -join "`n") -cne ($branchStreams.noexports -join "`n")) { throw 'Fresnel branch original/noexports streams differ' }
    $fresnelBranchStreams[$branch.Policy] = $branchStreams
}
# The two factor declarations differ only within this 21-instruction interval,
# despite both having a wide common precise footprint. No default/policy
# equivalence or runtime locality follows from that cross-policy comparison.
foreach ($modeName in $dependencyModes) {
    $fallback = $fresnelBranchStreams['precise-fresnel-fallback-factors'][$modeName]
    $production = $fresnelBranchStreams['precise-fresnel-production-factors'][$modeName]
    if ($fallback.Count -ne $production.Count) { throw 'Factor branch comparison lengths differ' }
    $changes = 0
    for ($instructionIndex = 0; $instructionIndex -lt $fallback.Count; ++$instructionIndex) {
        if ($fallback[$instructionIndex] -cne $production[$instructionIndex]) {
            if ($instructionIndex -lt 135 -or $instructionIndex -gt 155) { throw 'Unrecorded factor-branch comparison change' }
            ++$changes
        }
    }
    if ($changes -ne 19) { throw 'Factor branch interval changed' }
    Write-Output "OfflineWaterFresnelFactorComparison mode=$modeName changedInstructions=19 firstDifference=135 lastDifference=155 outsideIntervalExact=1 defaultEquivalenceProven=0"
}
# The radiance declaration is also broad versus default. Only its comparison
# with the separately frozen fallback-factors policy is interval-bounded.
# Keep literal operands/registers and precision annotations in this comparison.
foreach ($modeName in $dependencyModes) {
    $fallback = $fresnelBranchStreams['precise-fresnel-fallback-factors'][$modeName]
    $radiance = $fresnelBranchStreams['precise-radiance-factor'][$modeName]
    if ($fallback.Count -ne $radiance.Count) { throw 'Radiance branch comparison lengths differ' }
    $changes = 0
    for ($instructionIndex = 0; $instructionIndex -lt $fallback.Count; ++$instructionIndex) {
        if ($fallback[$instructionIndex] -cne $radiance[$instructionIndex]) {
            if ($instructionIndex -lt 135 -or $instructionIndex -gt 163) { throw 'Unrecorded radiance branch comparison change' }
            ++$changes
        }
    }
    if ($changes -ne 28 -or $fallback[135] -ceq $radiance[135] -or $fallback[163] -ceq $radiance[163]) {
        throw 'Radiance branch interval changed'
    }
    Write-Output "OfflineWaterRadianceFactorComparison mode=$modeName changedInstructions=28 firstDifference=135 lastDifference=163 outsideIntervalExact=1 defaultEquivalenceProven=0 liveSelectorAdded=0"
}
foreach ($negative in @(
    @('original', 'invalid-policy'),
    @('world-view-precision-base', 'observer-field-order'),
    @('precision-zero', 'observer-export-order'),
    @('original', 'observer-field-order', 'extra-argument'),
    @('original', 'observer-export-order', 'precise-radiance-factor'),
    @('world-view-precision-base', 'precise-radiance-factor'),
    @('precision-zero', 'precise-radiance-factor'),
    @('original', 'precise-radiance-factor', 'extra-argument'),
    @('world-view-precision-base', 'precise-world-view'),
    @('world-view-precision-zero', 'world-view-shape'),
    @('view-vector-precision-base', 'world-view-shape'),
    @('original', 'precise-world-view', 'extra-argument'),
    @('original', 'world-view-shape', 'extra-argument'),
    @('view-vector-precision-base', 'precise-fresnel-fallback-factors'),
    @('view-vector-precision-zero', 'precise-fresnel-production-factors'),
    @('precision-base', 'precise-fresnel-schlick-cosine'),
    @('original', 'precise-fresnel-fallback-factors', 'extra-argument'),
    @('original', 'precise-fresnel-production-factors', 'extra-argument'),
    @('original', 'precise-fresnel-schlick-cosine', 'extra-argument'),
    @('precision-base', 'precise-normal-samples'),
    @('precision-zero', 'precise-wave-sum'),
    @('wave-precision-base', 'precise-wave-sum'),
    @('wave-precision-zero', 'precise-diffuse'),
    @('normalized-wave-precision-base', 'precise-wave-normalized'),
    @('normalized-wave-precision-zero', 'precise-fresnel'),
    @('surface-normal-precision-base', 'precise-surface-normal'),
    @('surface-normal-precision-zero', 'precise-wave-normalized'),
    @('view-vector-precision-base', 'precise-view-vector'),
    @('view-vector-precision-zero', 'precise-fresnel'),
    @('original', 'precise-view-vector', 'extra-argument'),
    @('original', 'precise-surface-normal', 'extra-argument'),
    @('original', 'precise-wave-normalized', 'extra-argument'),
    @('original', 'precise-wave-sum', 'extra-argument')
)) {
    $ErrorActionPreference = 'Continue'
    $negativeOutput = @(& $Executable @negative 2>&1)
    $negativeExit = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($negativeExit -ne 2) { throw "Invalid precision arguments were accepted: $negative" }
}
Write-Output 'OfflineWaterNarrowPrecision policies=2 modesPerPolicy=5 sourceGuards=1 invalidArgumentsRejected=1 complete=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'

if (($instructions.original -join "`n") -cne ($instructions.noexports -join "`n")) {
    throw 'Original/noexports numbered instruction streams differ'
}
foreach ($comparison in @(
    @{ Mode = 'minimal'; Prefix = 1756 },
    @{ Mode = 'ids'; Prefix = 1756 },
    @{ Mode = 'uv'; Prefix = 1759 },
    @{ Mode = 'bit4'; Prefix = 162 }
)) {
    for ($instructionIndex = 0; $instructionIndex -lt $comparison.Prefix; ++$instructionIndex) {
        if ($instructions.zero[$instructionIndex] -cne $instructions[$comparison.Mode][$instructionIndex]) {
            throw "Unexpected prefix difference: $($comparison.Mode) at $instructionIndex"
        }
    }
    if ($instructions.zero[$comparison.Prefix] -ceq $instructions[$comparison.Mode][$comparison.Prefix]) {
        throw "Expected first difference absent: $($comparison.Mode)"
    }
    Write-Output "OfflineWaterStreamComparison mode=$($comparison.Mode) zeroCommonPrefix=$($comparison.Prefix) firstDifference=$($comparison.Prefix) gpuEquivalenceProven=0"
}
foreach ($precisionComparison in @(
    @{ Mode = 'noexports'; NamedMode = 'precision-base'; Policy = 'precise-diffuse' },
    @{ Mode = 'zero'; NamedMode = 'precision-zero'; Policy = 'precise-diffuse' },
    @{ Mode = 'noexports'; NamedMode = 'wave-precision-base'; Policy = 'precise-wave-sum' },
    @{ Mode = 'zero'; NamedMode = 'wave-precision-zero'; Policy = 'precise-wave-sum' }
    @{ Mode = 'noexports'; NamedMode = 'normalized-wave-precision-base'; Policy = 'precise-wave-normalized' },
    @{ Mode = 'zero'; NamedMode = 'normalized-wave-precision-zero'; Policy = 'precise-wave-normalized' },
    @{ Mode = 'noexports'; NamedMode = 'surface-normal-precision-base'; Policy = 'precise-surface-normal' },
    @{ Mode = 'zero'; NamedMode = 'surface-normal-precision-zero'; Policy = 'precise-surface-normal' },
    @{ Mode = 'noexports'; NamedMode = 'view-vector-precision-base'; Policy = 'precise-view-vector' },
    @{ Mode = 'zero'; NamedMode = 'view-vector-precision-zero'; Policy = 'precise-view-vector' }
    @{ Mode = 'noexports'; NamedMode = 'world-view-precision-base'; Policy = 'precise-world-view' },
    @{ Mode = 'zero'; NamedMode = 'world-view-precision-zero'; Policy = 'precise-world-view' }
)) {
    $preciseResult = @(& $Executable $precisionComparison.Mode $precisionComparison.Policy)
    if ($LASTEXITCODE -ne 0 -or $preciseResult[-1] -ne "OfflineWaterPSEnd mode=$($precisionComparison.Mode) complete=1") {
        throw 'Explicit precision compilation incomplete'
    }
    $preciseInstructions = @($preciseResult | Where-Object { $_ -match '^\s*\d+:' } |
        ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    if (($preciseInstructions -join "`n") -cne ($instructions[$precisionComparison.NamedMode] -join "`n") -or
        -not ($preciseInstructions | Where-Object { $_ -match '\[precise' })) {
        throw "Named precision control does not match the exact source policy: $($precisionComparison.NamedMode)"
    }
    Write-Output "OfflineWaterPrecisionControl mode=$($precisionComparison.NamedMode) exactExplicitPrecisePolicy=1 sourceCopyOnly=1 gpuCauseProven=0"
}
Write-Output 'OfflineWaterStreamComparison originalNoexportsExact=1 modes=20 complete=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'
