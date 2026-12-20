# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Executable = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-water-observer-disassembly.exe'))
$ErrorActionPreference = 'Stop'
$guard = @(& $Executable gradient-source-test)
if ($LASTEXITCODE -ne 0 -or $guard.Count -ne 1 -or
    $guard[0] -cne 'OfflineWaterGradientSourceTest exactSixCalls=1 defaultImmutable=1 missingDuplicateNullReapplicationRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0') { throw 'Gradient atomic-source guards failed' }
Write-Output $guard[0]
# Independent literal prefix. Explicit derivatives change register allocation
# in sample/remap/blend only. Do not normalize any registers/operands downstream.
$prefix = @(
    'deriv_rtx_coarse r0.xy, v2.xyxx',
    'deriv_rty_coarse r0.zw, v2.xxxy',
    'sample_d_indexable(texture2d)(float,float,float,float) r1.xyz, v2.xyxx, t0.xyzw, s0, r0.xyxx, r0.zwzz',
    'mad r1.xyz, r1.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)',
    'deriv_rtx_coarse r2.xyzw, v3.xyzw',
    'deriv_rty_coarse r3.xyzw, v3.xyzw',
    'sample_d_indexable(texture2d)(float,float,float,float) r4.xyz, v3.xyxx, t0.xyzw, s0, r2.xyxx, r3.xyxx',
    'mad r4.xyz, r4.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)',
    'sample_d_indexable(texture2d)(float,float,float,float) r5.xyz, v3.zwzz, t0.xyzw, s0, r2.zwzz, r3.zwzz',
    'mad r5.xyz, r5.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)',
    'sample_d_indexable(texture2d)(float,float,float,float) r0.xyz, v2.xyxx, t1.xyzw, s1, r0.xyxx, r0.zwzz',
    'mad r0.xyz, r0.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)',
    'sample_d_indexable(texture2d)(float,float,float,float) r6.xyz, v3.xyxx, t1.xyzw, s1, r2.xyxx, r3.xyxx',
    'mad r6.xyz, r6.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)',
    'sample_d_indexable(texture2d)(float,float,float,float) r2.xyz, v3.zwzz, t1.xyzw, s1, r2.zwzz, r3.zwzz',
    'mad r2.xyz, r2.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)',
    'add r0.xyz, -r1.xyzx, r0.xyzx',
    'mad r0.xyz, cb0[12].yyyy, r0.xyzx, r1.xyzx',
    'add r1.xyz, -r4.xyzx, r6.xyzx',
    'mad r1.xyz, cb0[12].yyyy, r1.xyzx, r4.xyzx',
    'add r2.xyz, -r5.xyzx, r2.xyzx',
    'mad r2.xyz, cb0[12].yyyy, r2.xyzx, r5.xyzx'
)
$modes = @('original','noexports','bit4','zero','full')
for ($index=0; $index -lt $modes.Count; ++$index) {
    $mode=$modes[$index]
    $baseline=@(& $Executable $mode)
    if ($LASTEXITCODE -ne 0 -or $baseline[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Incomplete baseline stream' }
    $candidate=@(& $Executable $mode normal-explicit-gradients)
    $source=if ($mode -in @('original','full')) { 'native-water' } else { 'native-water-export-group' }
    $expected="OfflineWaterPS mode=$mode sourceName=$source exportMask=$(@(0,0,4,6,31)[$index]) wave1ComponentMask=$(@(0,0,0,0,3)[$index]) bytes=$(@(55504,55648,55536,55456,55568)[$index]) instructions=$(@(1772,1772,1768,1766,1759)[$index]) temporaryRegisters=$(@(25,25,25,23,23)[$index]) inputs=$(if ($mode -eq 'original') { 9 } else { 12 }) outputs=8 floatInstructions=$(if ($mode -eq 'full') { 836 } else { 835 }) macroDefaultsPreserved=$([int]($mode -eq 'full')) preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=none samplingPolicy=normal-explicit-gradients baselineBytecodeExact=0 strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0"
    if ($LASTEXITCODE -ne 0 -or $candidate[0] -cne $expected -or $candidate[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Gradient compiler policy/completeness changed' }
    $baseStream=@($baseline | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*','' })
    $stream=@($candidate | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*','' })
    if ($stream.Count -ne $baseStream.Count+4 -or ($stream[0..21] -join "`n") -cne ($prefix -join "`n")) { throw 'Gradient literal prefix changed' }
    for ($instruction=18; $instruction -lt $baseStream.Count; ++$instruction) {
        if ($stream[$instruction+4] -cne $baseStream[$instruction]) { throw "Gradient downstream operand/order change at $instruction : $mode" }
    }
    foreach ($pattern in @('^\s+dcl_','^// SV_Target')) {
        if ((@($baseline | Where-Object { $_ -match $pattern }) -join "`n") -cne
            (@($candidate | Where-Object { $_ -match $pattern }) -join "`n")) { throw 'Gradient input/output/resource declarations changed' }
    }
    if (@($stream | Where-Object { $_ -match '\[precise' }).Count -ne 0 -or
        @($stream | Where-Object { $_ -match '^sample_d_' }).Count -ne 6 -or
        @($stream | Where-Object { $_ -match '^deriv_' }).Count -ne 4) { throw 'Gradient sampling/precision footprint changed' }
    Write-Output $candidate[0]
    Write-Output "OfflineWaterGradient mode=$mode literalPrefix=22 replacedBaselinePrefix=18 downstreamInstructionsExact=$($baseStream.Count-18) addedInstructions=4 declarationsExact=1 targetSignatureExact=1 registersNotNormalized=1 gpuEquivalenceProven=0"
}
foreach ($negative in @(@('original','normal-explicit-gradients','extra'),@('precision-base','normal-explicit-gradients'),@('world-view-precision-zero','normal-explicit-gradients'))) {
    $ErrorActionPreference='Continue'
    $ignored=@(& $Executable @negative 2>&1)
    $code=$LASTEXITCODE
    $ErrorActionPreference='Stop'
    if ($code -ne 2) { throw 'Invalid gradient-policy combination accepted' }
}
Write-Output 'OfflineWaterGradient modes=5 atomicSourceGuards=1 complete=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'
