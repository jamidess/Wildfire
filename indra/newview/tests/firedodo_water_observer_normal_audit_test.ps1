# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Directory = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-diagnostics/water-observer-normal-audit'))
$ErrorActionPreference = 'Stop'
# Exact operand strings, no register/opcode reassociation. Instruction numbers
# are removed only to compare relocated tails; this is NOT a GPU interpreter.
function Read-Assembly([string]$Name) {
    $lines = @(Get-Content -LiteralPath (Join-Path $Directory "$Name.asm"))
    $instructions = @($lines | Where-Object { $_ -match '^\s*\d+:' } | ForEach-Object { $_ -replace '^\s*\d+:\s*', '' })
    $declarations = @(); $inShader=$false
    foreach($line in $lines) {
        if($line.Trim() -ceq 'ps_5_0') { $inShader=$true; continue }
        if($inShader -and $line -match '^//') { break }
        if($inShader -and $line.Trim() -and $line -notmatch '^\s*\d+:') { $declarations += $line.Trim() }
    }
    if($instructions.Count -lt 1700 -or $instructions[-1] -cne 'ret ') { throw "Incomplete assembly: $Name" }
    return @{Instructions=$instructions; Declarations=$declarations}
}
$prefix = @()
$coordinates = @('v2.xyxx','v3.xyxx','v3.zwzz','v2.xyxx','v3.xyxx','v3.zwzz')
for($i=0;$i -lt 6;++$i) {
    $map=[int][Math]::Floor($i/3)
    $prefix += "sample_indexable(texture2d)(float,float,float,float) r$i.xyz, $($coordinates[$i]), t$map.xyzw, s$map"
    $prefix += "mad r$i.xyz, r$i.xyzx, l(2.000000, 2.000000, 2.000000, 0.000000), l(-1.000000, -1.000000, -1.000000, 0.000000)"
}
$prefix += @(
 'add r3.xyz, -r0.xyzx, r3.xyzx', 'mad r0.xyz, cb0[12].yyyy, r3.xyzx, r0.xyzx',
 'add r3.xyz, -r1.xyzx, r4.xyzx', 'mad r1.xyz, cb0[12].yyyy, r3.xyzx, r1.xyzx',
 'add r3.xyz, -r2.xyzx, r5.xyzx', 'mad r2.xyz, cb0[12].yyyy, r3.xyzx, r2.xyzx',
 'mad r3.xyz, r1.xyzx, l(0.400000, 0.400000, 0.400000, 0.000000), r0.xyzx',
 'mad r3.xyz, r2.xyzx, l(0.600000, 0.600000, 0.600000, 0.000000), r3.xyzx',
 'mul r4.xyz, r3.xyzx, l(0.500000, 0.500000, 0.500000, 0.000000)',
 'dp3 r0.w, r4.xyzx, r4.xyzx','rsq r0.w, r0.w','mul r5.xyz, r0.wwww, r4.xyzx',
 'mad r6.xyz, r5.xyzx, l(0.350000, 0.350000, 0.150000, 0.000000), v1.xyzx',
 'dp3 r0.w, r6.xyzx, r6.xyzx','rsq r0.w, r0.w','mul r6.xyz, r0.wwww, r6.xyzx',
 'lt r0.w, l(0.500000), cb1[39].w','mul r7.xyz, v1.zxyz, v6.yzxy',
 'mad r7.xyz, v1.yzxy, v6.zxyz, -r7.xyzx','mul r8.xyz, r5.yyyy, r7.xyzx',
 'mad r8.xyz, r5.xxxx, v6.xyzx, r8.xyzx','mad r8.xyz, r5.zzzz, v1.xyzx, r8.xyzx',
 'dp3 r1.w, r8.xyzx, r8.xyzx','rsq r1.w, r1.w','mul r8.xyz, r1.wwww, r8.xyzx',
 'movc r8.xyz, r0.wwww, r8.xyzx, r6.xyzx','mad r1.w, r8.z, l(8.000000), l(8.000000)',
 'max r1.w, r1.w, l(0.001000)','sqrt r1.w, r1.w'
)
function Check-OriginalNormal([string[]]$Instructions) {
    if($Instructions.Count -lt 1700 -or ($Instructions[0..40] -join "`n") -cne ($prefix -join "`n")) { throw 'Normal prefix changed' }
    $tail = @(); for($i=41;$i -lt $Instructions.Count;++$i) {
        if($Instructions[$i] -ceq 'div r0.xy, r8.xyxx, r1.wwww') { $tail += $i }
    }
    if($tail.Count -ne 1 -or $Instructions[$tail[0]+1] -cne 'add o2.xy, r0.xyxx, l(0.500000, 0.500000, 0.000000, 0.000000)') { throw 'Normal packing tail changed' }
    for($i=41;$i -lt $tail[0];++$i) {
        if($Instructions[$i] -match '^\S+ (r8\.[xyzw]*[xy][xyzw]*|r1\.[xyzw]*w[xyzw]*),') { throw 'Normal live registers overwritten' }
    }
    if(@($Instructions | Where-Object { $_ -match '^\S+ o2\.[xyzw]*[xy]' }).Count -ne 1 -or
        @($Instructions | Where-Object { $_ -ceq 'mov o2.zw, l(0,0,0,0.340000)' }).Count -ne 1) { throw 'Normal target writes changed' }
    return $tail[0]
}
$original = Read-Assembly 'original'
$null = Check-OriginalNormal $original.Instructions
$cases=0
foreach($height in @(1748,1749)) { foreach($mode in @('original','row')) {
    $anchor=Read-Assembly "$height-$mode-anchor"
    foreach($count in @(1,7)) {
        $name="$height-$mode-buffer$count"
        $buffer=Read-Assembly $name; $dead=Read-Assembly "$name-dead-export"; $noearly=Read-Assembly "$name-dead-export-noearly"
        if(($noearly.Instructions -join "`n") -cne ($anchor.Instructions -join "`n") -or
           ($noearly.Declarations -join "`n") -cne ($anchor.Declarations -join "`n")) { throw 'Dead observer stream differs from anchor' }
        $expectedDeclarations=@($anchor.Declarations | ForEach-Object {
            if($_ -ceq 'dcl_globalFlags refactoringAllowed') { 'dcl_globalFlags refactoringAllowed | forceEarlyDepthStencil' } else { $_ }
        })
        if(($dead.Instructions -join "`n") -cne ($anchor.Instructions -join "`n") -or
           ($dead.Declarations -join "`n") -cne ($expectedDeclarations -join "`n")) { throw 'Early-only control changes more than early-depth flag' }
        if($mode -eq 'original') {
            if(($anchor.Instructions -join "`n") -cne ($original.Instructions -join "`n")) { throw 'Inactive anchor differs from original' }
            $tail=Check-OriginalNormal $buffer.Instructions
            Write-Output "INFO observerOriginalNormalAsm height=$height count=$count prefixInstructions=41 prefixOperandsExact=1 liveNormalRegistersUnwritten=1 packingTailOperandsExact=1 packingTailIndex=$tail instructionCount=$($buffer.Instructions.Count) driverCodeInspected=0 liveCauseProven=0"
        }
        ++$cases
    }
} }
$rejected=0
foreach($mutation in @(0,1,2,3,4)) {
    $bad=@($original.Instructions)
    if($mutation -eq 0) { $bad[18]=$bad[18].Replace('0.400000','0.400001') }
    if($mutation -eq 1) { $bad[41]='mov r8.x, l(0)' }
    if($mutation -eq 2) { $bad[41]='mov r1.w, l(1.000000)' }
    if($mutation -eq 3) { $bad[1763]=$bad[1763].Replace('0.500000','0.500001') }
    if($mutation -eq 4) { $bad[41]='mov o2.x, l(0)' }
    $failed=$false;try { $null=Check-OriginalNormal $bad } catch { $failed=$true }
    if(!$failed) { throw "Malformed normal assembly admitted: $mutation" };++$rejected
}
Write-Output "PASS observerNormalAsmAudit=1 variants=$cases originalNormalCases=4 earlyOnlyWholeInstructionsExact=1 deadNoEarlyWholeDeclarationsExact=1 rejectedMutations=$rejected opcodeRegisterOperandsNotNormalized=1 actualFrameReplay=0 liveCauseProven=0 productionAccepted=0"
