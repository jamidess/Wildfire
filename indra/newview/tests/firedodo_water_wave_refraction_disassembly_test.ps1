# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Executable=(Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-diagnostics/wave-refraction-dxbc.exe'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Stream($lines){return @($lines|Where-Object {$_ -match '^\s*\d+:'}|ForEach-Object {$_ -replace '^\s*\d+: ',''})}
function Check($original,$observer,$tail){
    foreach($pair in @(@('original',$original),@('observer',$observer),@('observer-tail',$tail))){
        $name=$pair[0];$lines=$pair[1]
        Require ($lines[0] -cmatch "^WaveRefractionDXBC mode=$name bytes=\d+ strictness=1 deviceCreated=0 gpuSubmitted=0$") 'Exact offline configuration'
        Require ($lines[-1] -ceq 'WaveRefractionDXBCEnd complete=1') 'Complete compiler output'
        Require (@($lines|Where-Object {$_ -match 'error|Warning: truncated|\[precise'}).Count -eq 0) 'No compiler failure, truncation or added precision'
    }
    $a=Stream $original;$b=Stream $observer;$c=Stream $tail
    Require ($a.Count -eq 1797 -and $b.Count -eq 1825 -and $c.Count -eq 1825) 'Current strict compiler instruction counts'
    $expected=@($b)
    $normal=@('div r0.xy, r8.xyxx, r2.wwww','add o2.xy, r0.xyxx, l(0.500000, 0.500000, 0.000000, 0.000000)')
    Require (($b[1812..1813] -join "`n") -ceq ($normal -join "`n")) 'Literal old observer normal encode'
    $block=@('if_nz r0.z','  mov o3.xyzw, r9.xyzw','  mov o4.xyzw, r12.xyzw','  mov o5.xyzw, r11.xyzw',
        '  mov o6.xyzw, r13.xyzw','  mov o7.xyzw, r14.xyzw','endif ')
    Require (($b[1814..1820] -join "`n") -ceq ($block -join "`n")) 'Literal observer export block'
    $replacement=$block+$normal;for($i=0;$i -lt 9;++$i){$expected[1812+$i]=$replacement[$i]}
    Require (($c -join "`n") -ceq ($expected -join "`n")) 'Every other instruction/operand unchanged, no arithmetic rewrite'
    $declB=@($observer|Where-Object {$_ -match '^\s+dcl_'});$declC=@($tail|Where-Object {$_ -match '^\s+dcl_'})
    Require (($declB -join "`n") -ceq ($declC -join "`n")) 'All input, output, constant, sampler and resource declarations unchanged'
    Require (($a[1791..1792] -join "`n") -ceq (($normal -join "`n").Replace('r2.wwww','r1.wwww'))) 'Original division/add equation with literal denominator-register mapping'
    Require (($a[67..69] -join "`n") -ceq (($b[69..71] -join "`n").Replace('r2.w','r1.w'))) 'Same mad/max/sqrt denominator schedule'
}
$results=@{};foreach($mode in @('original','observer','observer-tail')){
    $results[$mode]=@(& $Executable $mode);Require ($LASTEXITCODE -eq 0) 'Compiler/disassembler exit'
}
Check $results.original $results.observer $results.'observer-tail'
$negatives=0
foreach($pair in @(@('div r0.xy, r8.xyxx, r2.wwww','mul r0.xy, r8.xyxx, r2.wwww'),
    @('l(0.500000, 0.500000, 0.000000, 0.000000)','l(0.510000, 0.500000, 0.000000, 0.000000)'),
    @('mov o7.xyzw, r14.xyzw','mov o7.xyzw, r13.xyzw'),@('dcl_output o2.xyzw','dcl_output o2.xyz'),
    @('mad r3.xyz','mul r3.xyz'),@('complete=1','complete=0'),@('deviceCreated=0','deviceCreated=1'))){
    $text=$results.'observer-tail' -join "`n";$bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Mutation changes evidence'
    $failed=$false;try{Check $results.original $results.observer ($bad -split "`n")}catch{$failed=$true}
    Require $failed 'Reject unexpected compiler stream/declaration/configuration';++$negatives
}
Write-Output "[PASS] WaveRefractionNormalSchedule originalInstructions=1797 observerInstructions=1825 movedEncodeInstructions=2 allOtherOperandsExact=1 declarationsExact=1 normalEquationUnchanged=1 rejected=$negatives deviceCreated=0 gpuSubmitted=0 driverEquivalenceUnproven=1 productionAccepted=0"
