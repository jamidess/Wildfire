# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Directory = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-diagnostics/water-observer-export-mask-audit'),
    [switch]$SelfTest
)
$ErrorActionPreference='Stop'
# An offline compiler audit, NOT a GPU pixel interpreter or parity certificate.
function Read-Shader([string]$Name) {
    $lines=@(Get-Content -LiteralPath (Join-Path $Directory "$Name.asm"))
    $ops=@();$numbers=@();$declarations=@();$inShader=$false
    foreach($line in $lines) {
        if($line.Trim() -ceq 'ps_5_0') {$inShader=$true;continue}
        if(!$inShader) {continue}
        if($line -match '^//') {break}
        if($line -match '^\s*(\d+):\s*(.*?)\s*$') {
            $numbers+=[int]$Matches[1];$ops+=$Matches[2]
        } elseif($line.Trim()) {$declarations+=$line.Trim()}
    }
    if($ops.Count -lt 1700 -or $ops[-1] -cne 'ret') {throw "Incomplete shader: $Name"}
    for($i=0;$i -lt $numbers.Count;++$i) {if($numbers[$i] -ne $i) {throw "Missing/duplicate numbered instruction: $Name"}}
    return @{Ops=$ops;Declarations=$declarations}
}
function Check-Exports($Shader,[int]$Mask) {
    if($Mask -lt 0 -or $Mask -gt 31) {throw 'Unknown mask'}
    $declarations=$Shader.Declarations
    if(@($declarations | Where-Object {$_ -ceq 'dcl_resource_structured t14, 16'}).Count -ne 1 -or
       @($declarations | Where-Object {$_ -ceq 'dcl_uav_structured u8, 96'}).Count -ne 1 -or
       @($declarations | Where-Object {$_ -ceq 'dcl_globalFlags refactoringAllowed | forceEarlyDepthStencil'}).Count -ne 1) {throw 'Request/record ABI or early-depth changed'}
    for($i=0;$i -lt 8;++$i) {
        if(@($declarations | Where-Object {$_ -ceq "dcl_output o$i.xyzw"}).Count -ne 1) {throw 'Original output signature changed'}
    }
    $stores=@($Shader.Ops | Where-Object {$_ -match '^store_structured '})
    if($stores.Count -ne 6 -or @($Shader.Ops | Where-Object {$_ -match '^imm_atomic_iadd \S+, u8,'}).Count -ne 1) {throw 'Store/ownership atomic count changed'}
    for($i=0;$i -lt 6;++$i) {
        $offset=if($i -lt 5) {$i*16} else {84}
        $width=if($i -lt 5) {'xyzw'} else {'xyz'}
        $matchesAt=@($stores | Where-Object {$_ -match "^store_structured u8\.$width, [^,]+, l\($offset\), "})
        if($matchesAt.Count -ne 1) {throw 'Store width/offset changed'}
        if($i -lt 5 -and !(($Mask -band (1 -shl $i)))) {
            if($matchesAt[0] -notmatch ', l\(0,0,0,0\)$') {throw 'Inactive field is not constant zero'}
        }
    }
}
$cases=0;$rows=@()
foreach($height in @(1748,1749)) {foreach($mode in @('original','row')) {foreach($count in @(1,7)) {
    $name="$height-$mode-buffer$count"
    $full=Read-Shader $name;$zero=Read-Shader "$name-mask0"
    for($mask=0;$mask -lt 32;++$mask) {
        $shader=Read-Shader "$name-mask$mask";Check-Exports $shader $mask
        if($mask -eq 31 -and (($shader.Ops -join "`n") -cne ($full.Ops -join "`n") -or
            ($shader.Declarations -join "`n") -cne ($full.Declarations -join "`n"))) {throw 'Full mask does not retain exact stream'}
        $prefix=0
        while($prefix -lt $shader.Ops.Count -and $prefix -lt $zero.Ops.Count -and $shader.Ops[$prefix] -ceq $zero.Ops[$prefix]) {++$prefix}
        $temp=@($shader.Declarations | Where-Object {$_ -match '^dcl_temps \d+$'})
        if($temp.Count -ne 1) {throw 'Missing temporary register declaration'}
        $rows+=@{Name=$name;Mask=$mask;Instructions=$shader.Ops.Count;Prefix=$prefix;Temps=[int]($temp[0] -replace '^dcl_temps ','');
            Sqrt=@($shader.Ops | Where-Object {$_ -match '^sqrt '}).Count;
            Div=@($shader.Ops | Where-Object {$_ -match '^div '}).Count;
            Mad=@($shader.Ops | Where-Object {$_ -match '^mad(_sat)? '}).Count}
        ++$cases
    }
}}}
$rejected=0
if($SelfTest) {
    $good=Read-Shader '1749-original-buffer7-mask0'
    for($kind=0;$kind -lt 10;++$kind) {
        $bad=@{Ops=@($good.Ops);Declarations=@($good.Declarations)};$mask=0
        if($kind -eq 0) {$bad.Declarations=@($bad.Declarations | Where-Object {$_ -cne 'dcl_resource_structured t14, 16'})}
        if($kind -eq 1) {$bad.Declarations=@($bad.Declarations | ForEach-Object {$_ -replace 'u8, 96','u8, 80'})}
        if($kind -eq 2) {$bad.Declarations=@($bad.Declarations | Where-Object {$_ -cne 'dcl_output o0.xyzw'})}
        if($kind -eq 3) {$bad.Declarations=@($bad.Declarations | Where-Object {$_ -notmatch '^dcl_globalFlags '})}
        if($kind -eq 4) {$bad.Ops=@($bad.Ops | Where-Object {$_ -notmatch '^imm_atomic_iadd '})}
        if($kind -eq 5) {$bad.Ops+=@($bad.Ops | Where-Object {$_ -match '^store_structured .*l\(84\),'})}
        if($kind -eq 6) {$bad.Ops=@($bad.Ops | ForEach-Object {if($_ -match '^store_structured .*l\(16\),') {$_ -replace 'l\(16\)','l(20)'} else {$_}})}
        if($kind -eq 7) {$bad.Ops=@($bad.Ops | ForEach-Object {if($_ -match '^store_structured .*l\(32\),') {$_ -replace 'u8.xyzw','u8.xyz'} else {$_}})}
        if($kind -eq 8) {$bad.Ops=@($bad.Ops | ForEach-Object {if($_ -match '^store_structured .*l\(0\),') {$_ -replace 'l\(0,0,0,0\)$','l(1,0,0,0)'} else {$_}})}
        if($kind -eq 9) {$mask=32}
        $failed=$false;try {Check-Exports $bad $mask} catch {$failed=$true}
        if(!$failed) {throw "Malformed compile control admitted: $kind"};++$rejected
    }
}
foreach($mask in @(0,1,2,4,8,16,31)) {
    $row=@($rows | Where-Object {$_.Name -ceq '1749-original-buffer7' -and $_.Mask -eq $mask})[0]
    Write-Output "INFO observerExportMaskIndependent mask=$mask instructionCount=$($row.Instructions) temporaryRegisters=$($row.Temps) sqrtCount=$($row.Sqrt) divCount=$($row.Div) madCount=$($row.Mad) exactOperandPrefixToZero=$($row.Prefix) gpuSubmitted=0 liveCauseProven=0"
}
$sqrtRange=@($rows.Sqrt | Measure-Object -Minimum -Maximum);$divRange=@($rows.Div | Measure-Object -Minimum -Maximum);$madRange=@($rows.Mad | Measure-Object -Minimum -Maximum)
Write-Output "INFO observerExportMaskArithmeticRanges variants=$cases sqrtMin=$($sqrtRange[0].Minimum) sqrtMax=$($sqrtRange[0].Maximum) divMin=$($divRange[0].Minimum) divMax=$($divRange[0].Maximum) madMin=$($madRange[0].Minimum) madMax=$($madRange[0].Maximum) operandEquivalenceProven=0 liveCauseProven=0"
Write-Output "PASS observerExportMaskIndependentAudit=1 variants=$cases masks=32 preservedOutputSignatures=8 preservedRecordStores=6 preservedOwnershipAtomics=1 rejectedMutations=$rejected fullMaskStreamExact=1 instructionNumbersContiguous=1 registersNotNormalized=1 gpuSubmitted=0 actualFrameReplay=0 stageAdmissionAttempted=0 productionAccepted=0"
