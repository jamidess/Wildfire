# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Executable = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-water-observer-disassembly.exe'))
$ErrorActionPreference = 'Stop'
$guard = @(& $Executable normal-sample-source-test)
if ($LASTEXITCODE -ne 0 -or $guard.Count -ne 1 -or
    $guard[0] -cne 'OfflineWaterNormalSampleSourceTest exactSixDeclarations=1 defaultImmutable=1 missingDuplicateNullQualifiedReapplicationRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0') { throw 'Normal-sample atomic-source guards failed' }
Write-Output $guard[0]
# Freeze literal operands and register allocation, including compiler collateral
# changes. This is compiler evidence, not physical GPU ISA or live equivalence.
$prefix = @()
$coordinates = @('v2.xyxx','v3.xyxx','v3.zwzz','v2.xyxx','v3.xyxx','v3.zwzz')
for ($sample=0; $sample -lt 6; ++$sample) {
    $map=[int][Math]::Floor($sample/3)
    $prefix += "sample_indexable [precise(xyz)](texture2d)(float,float,float,float) r$sample.xyz, $($coordinates[$sample]), t$map.xyzw, s$map"
    $prefix += "mul [precise(xyz)] r$sample.xyz, r$sample.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000)"
    $prefix += "add [precise(xyz)] r$sample.xyz, r$sample.xyzx, l(-1.000000, -1.000000, -1.000000, 0.000000)"
}
$modes=@('original','noexports','bit4','zero','full')
for ($index=0; $index -lt $modes.Count; ++$index) {
    $mode=$modes[$index]
    $baseline=@(& $Executable $mode)
    if ($LASTEXITCODE -ne 0 -or $baseline[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Incomplete baseline stream' }
    $candidate=@(& $Executable $mode precise-normal-samples)
    $source=if ($mode -in @('original','full')) { 'native-water' } else { 'native-water-export-group' }
    $expected="OfflineWaterPS mode=$mode sourceName=$source exportMask=$(@(0,0,4,6,31)[$index]) wave1ComponentMask=$(@(0,0,0,0,3)[$index]) bytes=$(@(55452,55596,55484,55404,55516)[$index]) instructions=$(@(1774,1774,1770,1768,1761)[$index]) temporaryRegisters=$(@(25,25,25,23,23)[$index]) inputs=$(if ($mode -eq 'original') { 9 } else { 12 }) outputs=8 floatInstructions=$(if ($mode -eq 'full') { 838 } else { 837 }) macroDefaultsPreserved=$([int]($mode -eq 'full')) preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=1 preciseWaveSum=0 preciseDependency=none strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0"
    if ($LASTEXITCODE -ne 0 -or $candidate[0] -cne $expected -or $candidate[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Normal-sample compiler policy/completeness changed' }
    $baseStream=@($baseline | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*','' })
    $stream=@($candidate | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*','' })
    if ($stream.Count -ne $baseStream.Count+6 -or
        ($stream[0..17] -join "`n") -cne ($prefix -join "`n") -or
        @($stream | Where-Object { $_ -match '\[precise' }).Count -ne 18) { throw 'Normal-sample literal precise prefix changed' }
    $side=if ($mode -eq 'full') { @(230,277,284,745) } elseif ($mode -in @('bit4','zero')) { @(232,279,286,751) } else { @(232,279,286,750) }
    $changed=0
    for ($instruction=12; $instruction -lt $baseStream.Count; ++$instruction) {
        $base=$baseStream[$instruction]; $expectedInstruction=$base
        if ($instruction -eq $side[0]) {
            if ($base -notmatch '^mul_sat (r\d+\.[xyzw]), (r\d+\.[xyzw]), l\(-2\.000000\)$') { throw 'Sign-rewrite source changed' }
            $expectedInstruction="mul_sat $($Matches[1]), -$($Matches[2]), l(2.000000)"
        } elseif ($instruction -in @($side[1],$side[2])) {
            if ($base -notmatch '^add (r\d+\.[xyzw]), (r\d+\.[xyzw]), \2$') { throw 'Doubling-rewrite source changed' }
            $expectedInstruction="mul $($Matches[1]), $($Matches[2]), l(2.000000)"
        } elseif ($instruction -eq $side[3]) {
            if ($base -notmatch '^mad (r\d+\.[xyzw]), (r\d+\.[xyzw]), l\(2\.000000\), l\(-1\.000000\)$') { throw 'MAD-swap source changed' }
            $expectedInstruction="mad $($Matches[1]), l(2.000000), $($Matches[2]), l(-1.000000)"
        }
        if ($stream[$instruction+6] -cne $expectedInstruction) { throw "Unexpected operand/register/order change at $instruction : $mode" }
        $changed += [int]($base -cne $expectedInstruction)
    }
    if ($changed -ne 4) { throw 'Collateral instruction count changed' }
    foreach ($pattern in @('^\s+dcl_','^// SV_Target')) {
        if ((@($baseline | Where-Object { $_ -match $pattern }) -join "`n") -cne
            (@($candidate | Where-Object { $_ -match $pattern }) -join "`n")) { throw 'Normal-sample input/output/resource declarations changed' }
    }
    Write-Output $candidate[0]
    Write-Output "OfflineWaterNormalSample mode=$mode preciseInstructions=18 addedInstructions=6 collateralInstructions=4 downstreamInstructionsChecked=$($baseStream.Count-12) declarationsExact=1 targetSignatureExact=1 registersNotNormalized=1 gpuEquivalenceProven=0"
}
foreach ($negative in @(@('original','precise-normal-samples','extra'),@('precision-base','precise-normal-samples'),@('original','precise-normal-samples+normal-explicit-gradients'))) {
    $ErrorActionPreference='Continue'
    $ignored=@(& $Executable @negative 2>&1)
    $code=$LASTEXITCODE
    $ErrorActionPreference='Stop'
    if ($code -ne 2) { throw 'Invalid normal-sample-policy combination accepted' }
}
Write-Output 'OfflineWaterNormalSample modes=5 atomicSourceGuards=1 complete=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'
