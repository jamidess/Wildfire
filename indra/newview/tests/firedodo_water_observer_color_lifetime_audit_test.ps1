# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Directory = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-diagnostics/water-observer-export-mask-audit'),
    [switch]$SelfTest
)
$ErrorActionPreference='Stop'
# Reuse the independent numbered-stream/ABI/store validator. No shader executes.
. (Join-Path $PSScriptRoot 'firedodo_water_observer_export_mask_audit_test.ps1') -Directory $Directory -SelfTest:$SelfTest

function Check-ColorLifetime($Shader,[int]$Height,[string]$Mode) {
    $ops=$Shader.Ops
    $color=if($Mode -ceq 'original') {'r5'} elseif($Mode -ceq 'row') {'r6'} else {throw 'Unknown family'}
    $normal=if($Mode -ceq 'original') {'div r0.xy, r8.xyxx, r1.wwww'} else {'div r0.xy, r9.xyxx, r2.wwww'}
    $tail=@($normal,
        'add o2.xy, r0.xyxx, l(0.500000, 0.500000, 0.000000, 0.000000)',
        "mov o0.xyz, $color.xyzx", 'mov o0.w, l(1.000000)',
        'mov o2.zw, l(0,0,0,0.340000)', 'ret')
    if($ops.Count -lt 1700 -or ($ops[($ops.Count-6)..($ops.Count-1)] -join "`n") -cne ($tail -join "`n")) {throw 'Exact output tail changed'}
    $entry=if($Mode -ceq 'original') {'ftou r0.xy, v0.xyxx'} else {"iadd r0.x, -r3.y, l($($Height-1))"}
    $begin=@(for($i=0;$i -lt $ops.Count;++$i) {if($ops[$i] -ceq $entry) {if($Mode -ceq 'row') {$i-1} else {$i}}})
    if($begin.Count -ne 1) {throw 'Missing/duplicate export-block entry'}
    $first=$begin[0];$end=$ops.Count-6
    if($Mode -ceq 'original') {
        if($ops[$first+1] -cne "ult r0.zw, r0.xxxy, l(0, 0, 2042, $Height)" -or
            $ops[$first+4] -cne "iadd r0.y, -r0.y, l($($Height-1))") {throw 'Export extent/origin changed'}
    } else {
        if($ops[$first] -cne 'if_nz r0.w' -or
            $ops[18] -cne 'ftou r3.xy, v0.xyxx' -or
            $ops[19] -cne "ult r3.zw, r3.xxxy, l(0, 0, 2042, $Height)") {throw 'ROW export extent/origin changed'}
    }
    # Verify structured lexical boundaries; do not interpret branch predicates.
    $stack=[System.Collections.Generic.List[string]]::new()
    for($i=0;$i -lt $ops.Count;++$i) {
        if(($i -eq $first -or $i -eq $end) -and $stack.Count -ne 0) {throw 'Export/tail crosses a control boundary'}
        $op=($ops[$i] -split '\s+')[0]
        if($op -cin @('if_nz','if_z','loop')) {$stack.Add($op)}
        elseif($op -ceq 'else') {
            if(!$stack.Count -or $stack[-1] -cnotin @('if_nz','if_z')) {throw 'Unmatched else'}
        } elseif($op -cin @('endif','endloop')) {
            if(!$stack.Count -or (($op -ceq 'endloop') -ne ($stack[$stack.Count-1] -ceq 'loop'))) {throw "Unmatched control end at $i : $op stack=$($stack -join ',')"}
            $stack.RemoveAt($stack.Count-1)
        }
    }
    if($stack.Count) {throw 'Unclosed control block'}
    $definitions=0;$lastDefinition=-1
    for($i=0;$i -lt $first;++$i) {
        if($ops[$i] -match '^\S+ o0\.') {throw 'Premature color output'}
        if($ops[$i] -match ('^\S+ '+$color+'\.([xyzw]+),') -and $Matches[1] -match '[xyz]') {
            ++$definitions;$lastDefinition=$i
        }
    }
    if(!$definitions) {throw 'No pre-export color definition'}
    for($i=$first;$i -lt $end;++$i) {
        $instruction=$ops[$i];$op=($instruction -split '\s+')[0]
        if($op -cin @('if_nz','if_z','endif','loop','endloop','breakc_nz','store_structured')) {continue}
        # This block must contain only known single-destination instructions.
        # Reject unfamiliar/multi-destination ops rather than miss a clobber.
        if($op -cnotin @('ftou','ult','and','iadd','mov','uge','ieq','imm_atomic_iadd',
            'ld_structured_indexable(structured_buffer,')) {throw 'Unknown export-block opcode'}
        $pattern=if($op -ceq 'ld_structured_indexable(structured_buffer,') {
            '^ld_structured_indexable\(structured_buffer, stride=16\)\(mixed,mixed,mixed,mixed\) (r\d+)\.([xyzw]+),'
        } else {'^\S+ (r\d+)\.([xyzw]+),'}
        if($instruction -notmatch $pattern) {throw 'Unknown export-block destination'}
        if($Matches[1] -ceq $color -and $Matches[2] -match '[xyz]') {throw 'Live color overwritten across export'}
    }
    $prefix=@($ops[0..($first-1)])
    # Counts preserve opcodes/modifiers, but NOT operand/dataflow equivalence.
    $arithmetic=@($prefix | ForEach-Object {($_ -split '\s+')[0]} |
        Where-Object {$_ -cnotin @('mov','movc')} | Group-Object |
        Sort-Object Name | ForEach-Object {"$($_.Name):$($_.Count)"}) -join '|'
    return @{Prefix=$prefix;Start=$first;End=$end;LastDefinition=$lastDefinition;
        Color=$color;Definitions=$definitions;Arithmetic=$arithmetic}
}

$variants=0;$sameCounts=0;$rows=@()
foreach($height in @(1748,1749)) {foreach($mode in @('original','row')) {foreach($count in @(1,7)) {
    $name="$height-$mode-buffer$count"
    $zero=Read-Shader "$name-mask0";Check-Exports $zero 0
    $zeroColor=Check-ColorLifetime $zero $height $mode
    for($mask=0;$mask -lt 32;++$mask) {
        $shader=Read-Shader "$name-mask$mask";Check-Exports $shader $mask
        $color=Check-ColorLifetime $shader $height $mode
        $same=$color.Arithmetic -ceq $zeroColor.Arithmetic
        if($same) {++$sameCounts}
        $prefix=0
        while($prefix -lt $color.Prefix.Count -and $prefix -lt $zeroColor.Prefix.Count -and
            $color.Prefix[$prefix] -ceq $zeroColor.Prefix[$prefix]) {++$prefix}
        $rows+=@{Name=$name;Mask=$mask;Color=$color;SameCounts=$same;Prefix=$prefix;
            ZeroOperand=if($prefix -lt $zeroColor.Prefix.Count) {$zeroColor.Prefix[$prefix]} else {'<end>'};
            Operand=if($prefix -lt $color.Prefix.Count) {$color.Prefix[$prefix]} else {'<end>'}}
        ++$variants
    }
}}}
$rejected=0
if($SelfTest) {
    foreach($mode in @('original','row')) {
        $good=Read-Shader "1749-$mode-buffer7-mask31"
        $color=Check-ColorLifetime $good 1749 $mode
        $scratch=$color.Start+$(if($mode -ceq 'original') {6} else {3})
        for($kind=0;$kind -lt 12;++$kind) {
            $bad=@{Ops=@($good.Ops);Declarations=@($good.Declarations)}
            if($kind -lt 3) {$lane='xyz'[$kind];$bad.Ops[$scratch]="mov $($color.Color).$lane, l(0)"}
            if($kind -eq 3) {$bad.Ops[$scratch]="sincos r0.x, $($color.Color).x, r0.y"}
            if($kind -eq 4) {$bad.Ops[$scratch]='mov o0.x, l(0)'}
            if($kind -eq 5) {$bad.Ops[$color.End+2]="mov o0.xyz, $($color.Color).zyxx"}
            if($kind -eq 6) {$bad.Ops[$color.End+3]='mov o0.w, l(0)'}
            if($kind -eq 7) {$at=if($mode -ceq 'original') {$color.Start+1} else {19};$bad.Ops[$at]=$bad.Ops[$at] -replace '1749','1750'}
            if($kind -eq 8) {$at=if($mode -ceq 'original') {$color.Start+4} else {$color.Start+1};$bad.Ops[$at]=$bad.Ops[$at] -replace '1748','1749'}
            if($kind -eq 9) {$bad.Ops[$color.Start-1]='if_nz r0.x'}
            if($kind -eq 10) {$bad.Ops[$scratch]=if($mode -ceq 'original') {'ftou r0.xy, v0.xyxx'} else {'iadd r0.x, -r3.y, l(1748)'}}
            if($kind -eq 11) {$bad.Ops[$color.End-1]='endloop'}
            $failed=$false;try {$null=Check-ColorLifetime $bad 1749 $mode} catch {$failed=$true}
            if(!$failed) {throw "Malformed lifetime admitted: $mode/$kind"};++$rejected
        }
        # An unused w-lane write is not an xyz clobber.
        $legal=@{Ops=@($good.Ops);Declarations=@($good.Declarations)}
        $legal.Ops[$scratch]="mov $($color.Color).w, l(0)"
        $null=Check-ColorLifetime $legal 1749 $mode
    }
}
$fields=@('zero','reference','warp','depth','guard','dispersion','full')
$masks=@(0,1,2,4,8,16,31)
foreach($mode in @('original','row')) {for($i=0;$i -lt $masks.Count;++$i) {
    $row=@($rows | Where-Object {$_.Name -ceq "1749-$mode-buffer7" -and $_.Mask -eq $masks[$i]})[0]
    Write-Output "INFO observerColorLifetime family=$mode mask=$($row.Mask) field=$($fields[$i]) colorRegister=$($row.Color.Color) exportStart=$($row.Color.Start) lastColorDefinition=$($row.Color.LastDefinition) exportInstructions=$($row.Color.End-$row.Color.Start) nonMoveOpcodeCountsSameToZero=$([int]$row.SameCounts) exactOperandPrefixToZero=$($row.Prefix) liveColorClobbers=0 outputTailExact=1 operandEquivalenceProven=0 gpuSubmitted=0"
    if($row.Mask) {Write-Output "INFO observerColorLifetimeFirstDifference family=$mode mask=$($row.Mask) zero={$($row.ZeroOperand)} candidate={$($row.Operand)} registerNormalization=0 liveCauseProven=0"}
}}
Write-Output "PASS observerColorLifetimeAudit=1 variants=$variants masks=32 families=2 heightParities=2 requestCounts=2 nonMoveOpcodeCountsSameToZero=$sameCounts liveColorClobbers=0 exactOutputTailCases=$variants rejectedMutations=$rejected operandEquivalenceProven=0 driverCodeInspected=0 gpuSubmitted=0 stageAdmissionAttempted=0 productionAccepted=0 parityCertified=0"
