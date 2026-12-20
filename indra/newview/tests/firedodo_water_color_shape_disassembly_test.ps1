# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Executable = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-water-observer-disassembly.exe'))
$ErrorActionPreference = 'Stop'
$guard = @(& $Executable color-shape-source-test)
if ($LASTEXITCODE -ne 0 -or $guard.Count -ne 1 -or
    $guard[0] -cne 'OfflineWaterColorShapeSourceTest policies=4 exactOneExpression=1 defaultImmutable=1 missingDuplicateNullReplacementReapplicationRejected=1 partialPublication=0 deviceCreated=0 gpuSubmitted=0') { throw 'Atomic color-source guards failed' }
Write-Output $guard[0]
$modes=@('original','noexports','bit4','zero','full')
for ($index=0; $index -lt $modes.Count; ++$index) {
    $mode=$modes[$index]; $baseline=@(& $Executable $mode)
    if ($LASTEXITCODE -ne 0 -or $baseline[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Incomplete baseline' }
    foreach ($policy in @('color-direct-add-reverse','color-reflection-add-reverse','color-shoreline-mad')) {
        $candidate=@(& $Executable $mode $policy)
        $name=if ($mode -in @('original','full')) { 'native-water' } else { 'native-water-export-group' }
        $exact=[int]($policy -ne 'color-shoreline-mad')
        $expected="OfflineWaterPS mode=$mode sourceName=$name exportMask=$(@(0,0,4,6,31)[$index]) wave1ComponentMask=$(@(0,0,0,0,3)[$index]) bytes=$(@(55328,55472,55360,55280,55392)[$index]) instructions=$(@(1768,1768,1764,1762,1755)[$index]) temporaryRegisters=$(@(25,25,25,23,23)[$index]) inputs=$(if ($mode -eq 'original') { 9 } else { 12 }) outputs=8 floatInstructions=$(if ($mode -eq 'full') { 832 } else { 831 }) macroDefaultsPreserved=$([int]($mode -eq 'full')) preciseDiffuse=0 preciseFade=0 preciseReflection=0 preciseNormalSamples=0 preciseWaveSum=0 preciseDependency=none colorPolicy=$policy baselineBytecodeExact=$exact strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0"
        if ($LASTEXITCODE -ne 0 -or $candidate[0] -cne $expected -or $candidate[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Compiler policy or completeness changed' }
        $baseStream=@($baseline | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*','' })
        $stream=@($candidate | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*','' })
        if ($stream.Count -ne $baseStream.Count) { throw 'Instruction count changed' }
        $changes=0
        for ($instruction=0; $instruction -lt $stream.Count; ++$instruction) {
            $expectedInstruction=$baseStream[$instruction]
            if ($policy -eq 'color-shoreline-mad') {
                if ($mode -eq 'full' -and $instruction -ge 1708 -and $instruction -le 1711) {
                    $before=@('mul r0.x, r5.w, l(60.000000)','min r0.x, r0.x, l(1.000000)','add r2.xyz, -r11.xyzx, r1.xyzx','mad_sat r0.xyz, r0.xxxx, r2.xyzx, r11.xyzx')
                    $after=@('add r0.xyz, -r11.xyzx, r1.xyzx','mul r2.x, r5.w, l(60.000000)','min r2.x, r2.x, l(1.000000)','mad_sat r0.xyz, r0.xyzx, r2.xxxx, r11.xyzx')
                    if ($expectedInstruction -cne $before[$instruction-1708]) { throw 'FULL original terminal interval changed' }
                    $expectedInstruction=$after[$instruction-1708]
                } elseif ($mode -ne 'full' -and $instruction -eq @(1724,1724,1722,1722,0)[$index]) {
                    if ($expectedInstruction -cne 'mad_sat r0.xyz, r11.wwww, r0.xyzx, r11.xyzx') { throw 'Original terminal MAD changed' }
                    $expectedInstruction='mad_sat r0.xyz, r0.xyzx, r11.wwww, r11.xyzx'
                }
            }
            if ($stream[$instruction] -cne $expectedInstruction) { throw "Unexpected literal operand/register/order delta at $instruction : $mode $policy" }
            if ($stream[$instruction] -cne $baseStream[$instruction]) { ++$changes }
        }
        $baseDeclarations=@($baseline | Where-Object { $_ -match '^\s*dcl_|^\s*ps_5_0' })
        $declarations=@($candidate | Where-Object { $_ -match '^\s*dcl_|^\s*ps_5_0' })
        if (($declarations -join "`n") -cne ($baseDeclarations -join "`n") -or
            @($stream | Where-Object { $_ -match '\[precise' }).Count -ne 0) { throw 'Declarations/signatures/precision changed' }
        if ($exact -eq 1 -and ($candidate[1..($candidate.Count-1)] -join "`n") -cne ($baseline[1..($baseline.Count-1)] -join "`n")) { throw 'Vacuous source control assembly not exact' }
        if ($changes -ne $(if ($exact) { 0 } elseif ($mode -eq 'full') { 4 } else { 1 })) { throw 'Delta bounds changed' }
        Write-Output $candidate[0]
        Write-Output "OfflineWaterColorShape mode=$mode policy=$policy literalInstructionChanges=$changes wholeStreamChecked=1 declarationsExact=1 registersNotNormalized=1 gpuCauseProven=0"
    }
}
foreach ($arguments in @(
    @('original','color-shoreline-mad','precise-diffuse'),
    @('precision-base','color-shoreline-mad'),
    @('wave-precision-base','color-shoreline-mad'),
    @('original','color-invalid'))) {
    $ErrorActionPreference='Continue'
    $ignored=@(& $Executable @arguments 2>&1)
    $code=$LASTEXITCODE
    $ErrorActionPreference='Stop'
    if ($code -ne 2) { throw 'Invalid/combined color policy was accepted' }
}
Write-Output 'OfflineWaterColorShape modes=5 policies=3 atomicSourceGuards=1 complete=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'
