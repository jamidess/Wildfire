# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_observation_gpu_20261005.log'))
$ErrorActionPreference = 'Stop'
function Require([bool]$Ok,[string]$Message) { if(-not $Ok) { throw $Message } }
function Check([string[]]$Lines) {
    $observations = @($Lines | Where-Object { $_ -match '^\[INFO\] Native normal observation fixture=' })
    $gradients = @($Lines | Where-Object { $_ -match '^\[INFO\] Native normal gradient fixture=' })
    Require ($observations.Count -eq 27 -and $gradients.Count -eq 9) 'Complete nine-fixture, three-wave evidence'
    Require (@($Lines | Where-Object { $_ -match '^\[PASS\] Focused guard candidate suite:.*no D3D12 debug-layer errors$' }).Count -eq 1) 'Suite completed with debug-layer checks'
    $ids = @{}
    foreach($line in $observations) {
        Require ($line -match '^\[INFO\] Native normal observation fixture=(?<fixture>[0-8]) wave=(?<wave>[0-2]) ') 'Bounded observation identity'
        $fixture = [int]$Matches.fixture; $wave = [int]$Matches.wave; $key = "$fixture/$wave"
        Require (-not $ids.ContainsKey($key)) 'Unique wave evidence'; $ids[$key] = $true
        foreach($gate in @('originalColorSpecNormalD32FadeExact','defaultSampleExact','originalUVGradientQueryLODExact',
            'calculatedNotHardwareOracle','inactiveRestoreNineExact','unavailableIsNotAgreement')) {
            Require ($line -match "(?:^| )$gate=1(?: |$)") "Rejected $gate"
        }
        Require ($line -match '(?:^| )productionAccepted=0(?: |$)') 'No production acceptance'
        Require ($line -match ' derivativesChanged=(?<derivatives>\d+) samplesChanged=(?<samples>\d+) ') 'Measured differences'
        $derivatives = [int]$Matches.derivatives; $samples = [int]$Matches.samples
        if($fixture -eq 8) {
            Require ($derivatives -eq 2 -and $samples -eq $(if($wave -eq 0) {0} else {3})) 'Perspective odd-lane derivatives/sample nonvacuity'
        } else { Require ($derivatives -eq 0 -and $samples -eq 0) 'Eight derivative-agreement fixtures remain zero'
        }
    }
    foreach($line in $gradients) {
        foreach($gate in @('defaultNegativeNineExact','fineMeasured','originalRestoreNineExact','failedNegativeIsNotAgreement')) {
            Require ($line -match "(?:^| )$gate=1(?: |$)") "Gradient gate $gate"
        }
        Require ($line -match 'productionAccepted=0(?: |$)') 'Gradient diagnostic only'
    }
}
$lines = @(Get-Content -LiteralPath $Archive); Check $lines
$source = @($lines | Where-Object { $_ -match '^\[INFO\] Native normal observation fixture=8 wave=1 ' })[0]
$rejected = 0
foreach($mutation in @(
    @('originalColorSpecNormalD32FadeExact=1','originalColorSpecNormalD32FadeExact=0'),
    @('defaultSampleExact=1','defaultSampleExact=0'),
    @('originalUVGradientQueryLODExact=1','originalUVGradientQueryLODExact=0'),
    @('inactiveRestoreNineExact=1','inactiveRestoreNineExact=0'),
    @('calculatedNotHardwareOracle=1','calculatedNotHardwareOracle=0'),
    @('samplesChanged=3','samplesChanged=0'),
    @('productionAccepted=0','productionAccepted=1')
)) {
    $changed = $source.Replace($mutation[0],$mutation[1]); Require ($changed -cne $source) 'Effective negative mutation'
    $failed = $false
    try { Check @($lines | ForEach-Object { if($_ -ceq $source) {$changed} else {$_} }) } catch { $failed = $true }
    Require $failed "Rejected false observation $($mutation[0])"; ++$rejected
}
$failed = $false
try { Check @($lines | Where-Object { $_ -cne $source }) } catch { $failed = $true }
Require $failed 'Missing observation cannot pass'
Write-Output '[PASS] 27/27 wave observations: original RGB/specular/normal/D32/fade, default sample and original UV/derivative/query exact; all inactive/restore controls exact'
Write-Output '[PASS] Perspective odd-X fixture: two derivative components changed per wave, fine normal samples changed in waves1/2; eight other fixtures unchanged'
Write-Output "[PASS] $rejected false gate/nonvacuity/production mutations and missing-wave negative rejected; calculated LOD not a hardware oracle"
