# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_gl_ownership_gpu_20261005.log'))
$ErrorActionPreference='Stop'
function Require([bool]$Ok,[string]$Message) { if(-not $Ok) { throw $Message } }
function Check([string[]]$Lines) {
    Require (-not ($Lines -match 'FAIL:|truncated|fatal error')) 'Complete successful standalone output'
    $owners=@($Lines | Where-Object { $_ -match '^\[PASS\] GLFragmentOwnership draw=' })
    Require ($owners.Count -eq 2) 'Both actual indexed draw ownership controls'
    foreach($d in 0,1) {
        $depth=if($d -eq 0){'LESS'}else{'LEQUAL'}
        $global=$d*2+1
        Require ($owners[$d] -ceq "[PASS] GLFragmentOwnership draw=$d local=1 global=$global depth=$depth exactRGBAReferencePosition=1 exactOriginalStoredRGBA=1 originalStateRestored=1") 'Exact fragment ownership gates, draw-local restart, unchanged color'
    }
    Require (@($Lines | Where-Object { $_ -ceq '[PASS] GLFragmentOwnership exact whole production color/depth, eleven negative mutations, draw mismatch, order/count/uncovered/bounds/restart/mask/logic failures and state restoration' }).Count -eq 1) 'Production attachment and rejection checks'
    $storage=@($Lines | Where-Object { $_ -match '^\[PASS\] GLFragmentOwnership storageFormat=' })
    Require ($storage.Count -eq 2) 'Both additional supported storage precisions'
    foreach($format in 34836,32856) {
        Require (@($storage | Where-Object { $_ -ceq "[PASS] GLFragmentOwnership storageFormat=$format exactOriginalStoredRGBA=1 owner=1,0,1 originalStateRestored=1" }).Count -eq 1) 'Exact GPU storage conversion and original RGBA gates'
    }
}
$lines=Get-Content -LiteralPath $Archive
Check $lines
$rejected=0
foreach($mutation in @(
    @('draw=1 local=1 global=3','draw=1 local=1 global=1'),
    @('draw=0 local=1 global=1','draw=1 local=1 global=1'),
    @('exactRGBAReferencePosition=1','exactRGBAReferencePosition=0'),
    @('exactOriginalStoredRGBA=1','exactOriginalStoredRGBA=0'),
    @('originalStateRestored=1','originalStateRestored=0'),
    @('storageFormat=32856','storageFormat=35907'),
    @('eleven negative mutations','zero negative mutations')
)) {
    $changed=@($lines | ForEach-Object { $_.Replace($mutation[0],$mutation[1]) })
    $failed=$false; try { Check $changed } catch { $failed=$true }
    Require $failed "Rejected false GPU evidence $($mutation[0])"; ++$rejected
}
$failed=$false
try { Check @($lines | Where-Object { $_ -notmatch 'storageFormat=32856' }) } catch { $failed=$true }
Require $failed 'Missing precision control is unavailable, not agreement'
Write-Output '[PASS] Private actual GL fragment ID: independent indexed draws, reset-local ID and equal-color different owner; exact RGBA/reference/position/original storage gates'
Write-Output '[PASS] Whole original color/depth unchanged; eleven negative mutations and ordered draw/coverage/bounds/restart/mask/logic rejection paths; three storage precisions'
Write-Output "[PASS] $rejected false identity/gate/precision mutations plus missing-storage negative rejected; fixture only, no live-scene parity claim"
