# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$OptimizedLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase_compiler_optimized_20261008.log'),
      [string]$NooptLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase_compiler_noopt_20261008.log'),
      [string]$PreciseLog=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_quad_rephase_compiler_precise_20261008.log'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$compilerPaths=@($OptimizedLog,$NooptLog,$PreciseLog)
# Original rejected optimized case and all prior capture/negative gates retained.
$null=. (Join-Path $PSScriptRoot 'firedodo_water_quad_rephase46591_log_test.ps1')
function CheckCompiler([string[]]$Lines,[int]$Policy) {
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Complete successful measurement'
    Require (@($Lines|Where-Object{$_ -match '^RephaseRendererCase '}).Count -eq 36) 'Six complete immutable six-pass fixtures'
    Require (@($Lines|Where-Object{$_ -match '^RephaseCompilerPlane '}).Count -eq 24) 'Four raw plane comparisons per fixture'
    $changed=0;$fineChanges=0;$evenRejects=0
    foreach($fixture in 0..5){foreach($pass in 0..5){$row=Unique $Lines "^RephaseRendererCase fixture=$fixture .*\bpass=$pass\b"
        Gate $row 'extent' $(if($fixture%2){'64,64'}else{'64,63'})
        Gate $row 'perspective' $(if($fixture -ge 2){'1'}else{'0'});Gate $row 'clipped' $(if($fixture -ge 4){'1'}else{'0'})
        Gate $row 'candidate' $(if($pass -eq 3){'1'}else{'0'});Gate $row 'nativeFine' $(if($pass -eq 2){'1'}else{'0'});Gate $row 'inactive' $(if($pass -eq 1){'1'}else{'0'})
        foreach($key in 'alphaCoverageExact','d32Exact','originalNotRebased','syntheticMaps','basicOpticsOnly'){Gate $row $key};Gate $row 'productionAccepted' '0'
        if($pass -eq 0){Gate $row 'exactPlanes' '0'}elseif($pass -eq 1 -or $pass -ge 4){Gate $row 'exactPlanes' '4';Gate $row 'normalChanged' '0'}
        if($pass -eq 3){$changed+=[int]$row.normalChanged;$fineChanges+=[int]([int]$row.fineExactPlanes -lt 4)
            $reject=$fixture -eq 5 -and $Policy -eq 0;Gate $row 'evenFineRejected' ([int]$reject).ToString();$evenRejects+=[int]$reject
            Gate $row 'fineExactPlanes' $(if($fixture -eq 2 -or $fixture -eq 4){'2'}elseif($reject){'3'}else{'4'})
        }else{Gate $row 'evenFineRejected' '0'}
    }
    foreach($plane in 0..3){$row=Unique $Lines "^RephaseCompilerPlane fixture=$fixture plane=$plane "
        foreach($key in 'sameOriginalVSRoot','originalTextureUVUnchanged'){Gate $row $key};Gate $row 'productionAccepted' '0'
        $oddChanged=($fixture -eq 2 -or $fixture -eq 4) -and ($plane -eq 0 -or $plane -eq 2)
        $evenChanged=$fixture -eq 5 -and $plane -eq 2 -and $Policy -eq 0
        if(-not ($oddChanged -or $evenChanged)){Gate $row 'exact';Gate $row 'differentComponents' '0';Gate $row 'maximum' '0'
            Gate $row 'firstComponent' $(if($plane -eq 3){if($fixture%2){'4096'}else{'4032'}}else{if($fixture%2){'16384'}else{'16128'}})
        }elseif($evenChanged){Gate $row 'exact' '0';Gate $row 'differentComponents' '1';Gate $row 'maximum' '1.52588e-05';Gate $row 'firstComponent' '10672';Gate $row 'fineBits' '1056130291';Gate $row 'candidateBits' '1056129779'
        }else{Gate $row 'exact' '0';Require ([int]$row.differentComponents -gt 100 -and [double]$row.maximum -gt 0) 'Odd perspective effect remains nonvacuous'}
    }}
    $control=Unique $Lines '^RephaseCompilerPolicy '
    Gate $control 'skipOptimization' $(if($Policy -eq 1){'1'}else{'0'});Gate $control 'preciseWave' $(if($Policy -eq 2){'1'}else{'0'})
    foreach($key in 'activePSOnly','originalPSOriginalFlags','originalVSRootRetained','originalAllPlanesRestored','basicOpticsOnly','candidateRejected'){Gate $control $key}
    Gate $control 'originalCaptureTextureReplayed' '0';Gate $control 'evenFineMismatchCases' "$evenRejects";Gate $control 'productionAccepted' '0';Gate $control 'parityCertified' '0'
    $summary=Unique $Lines '^PASS RephaseRenderer '
    foreach($pair in @(@('cases','6'),@('passes','36'),@('changedNormalCases',"$changed"),@('changedVersusFine',"$fineChanges"),@('evenFineMismatchCases',"$evenRejects"),@('debugErrors','0'),@('originalCaptureTextureReplayed','0'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $pair[0] $pair[1]}
    Require ($changed -eq 5 -and $fineChanges -eq $(if($Policy -eq 0){3}else{2})) 'Measured effect counts, not a full-renderer fix'
    foreach($key in 'candidateRejected','inactiveOriginalExact','originalRestoresExact','retainedVSRoot','alphaCoverageD32Exact','immutableOriginalsExact','viewerOpticsNotReplayed'){Gate $summary $key}
}
$allCompilerRows=@();$negativeCount=0
foreach($policy in 0..2){$rows=@(Get-Content -LiteralPath $compilerPaths[$policy]);CheckCompiler $rows $policy;$allCompilerRows+=,@($rows)
    $text=$rows -join [char]10
    foreach($m in @(@('originalPSOriginalFlags=1','originalPSOriginalFlags=0'),@('alphaCoverageExact=1','alphaCoverageExact=0'),@('d32Exact=1','d32Exact=0'),@('originalRestoresExact=1','originalRestoresExact=0'),@('candidateRejected=1','candidateRejected=0'),@('productionAccepted=0','productionAccepted=1'))){
        $bad=$text.Replace($m[0],$m[1]);Require ($bad -cne $text) 'Nonvacuous mutation';$rejected=$false
        try{CheckCompiler $bad.Split([char]10) $policy}catch{$rejected=$true};Require $rejected "Rejected $($m[0])";++$negativeCount
    }
    $pattern='^RephaseCompilerPlane fixture=5 plane=2 '
    $row=@($rows|Where-Object{$_ -match $pattern});Require ($row.Count -eq 1) 'Unique even-clipped comparator'
    foreach($kind in 'missing','duplicate'){$bad=if($kind -ceq 'missing'){@($rows|Where-Object{$_ -notmatch $pattern})}else{@($rows)+$row};$rejected=$false
        try{CheckCompiler $bad $policy}catch{$rejected=$true};Require $rejected 'Missing/duplicate comparator rejected';++$negativeCount
    }
}
# All four odd-perspective changed rows are identical between compiler policies.
foreach($fixture in 2,4){foreach($plane in 0,2){$base=Unique $allCompilerRows[0] "^RephaseCompilerPlane fixture=$fixture plane=$plane "
    foreach($policy in 1,2){$other=Unique $allCompilerRows[$policy] "^RephaseCompilerPlane fixture=$fixture plane=$plane "
        foreach($key in 'differentComponents','maximum','firstComponent','fineBits','candidateBits'){Require ($base.$key -ceq $other.$key) 'Odd transport effect unchanged by arithmetic controls'}
    }
}}
Write-Output "[PASS] Rephase compiler controls:108 actual renderer passes/72 raw plane comparisons; negativeCases=$negativeCount"
Write-Output '[PASS] One optimized clipped-even normal component differs; noopt and precise-wave controls remove it; odd transport effects retained; original restore exact; no production admission'
