# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LogDirectory=(Join-Path $PSScriptRoot '../../../doc'))
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
$originalTextureLogDirectory=$LogDirectory
# Preserve the prior capture/same-pass and rejected synthetic renderer evidence.
$null=. (Join-Path $PSScriptRoot 'firedodo_water_same_pass_normal46591_log_test.ps1')
function CheckOriginalTexture46591([string[]]$Lines,[string]$PolicyName){
    Require (-not ($Lines -match 'FAIL|truncated|fatal error')) 'Complete successful original-texture renderer archive'
    $metadata=Unique $Lines '^RephaseOriginalTexture46591Input '
    foreach($p in @(@('frame','46591'),@('extent','1544,1335'),@('pixel','628,1030'),@('primitive','14894'),@('draw','7'),@('local','46'),@('texture','3947'),@('revision','9865571360290721318'),@('mips','6'))){Gate $metadata $p[0] $p[1]}
    foreach($key in 'singleOriginalTextureBothSlots','syntheticGeometry','basicOpticsOnly'){Gate $metadata $key}
    foreach($key in 'captureGeometryReplayed','viewerFullColorReplayed','productionAccepted','parityCertified'){Gate $metadata $key '0'}
    foreach($p in @(@('RephaseOriginalTexture46591Plane',144),@('RephaseRendererCase',36),@('RephaseCompilerPlane',24))){Require (@($Lines|Where-Object{$_ -match "^$($p[0]) "}).Count -eq $p[1]) 'Bounded complete unique row matrix'}
    $changed=0;$versusFine=0
    foreach($fixture in 0..5){$height=if($fixture%2){64}else{63}
        foreach($pass in 0..5){$row=Unique $Lines "^RephaseRendererCase fixture=$fixture .* pass=$pass "
            Gate $row 'extent' "64,$height";Gate $row 'perspective' ([int]($fixture -ge 2)).ToString();Gate $row 'clipped' ([int]($fixture -ge 4)).ToString()
            Gate $row 'candidate' ([int]($pass -eq 3)).ToString();Gate $row 'nativeFine' ([int]($pass -eq 2)).ToString();Gate $row 'inactive' ([int]($pass -eq 1)).ToString()
            foreach($key in 'alphaCoverageExact','d32Exact','originalNotRebased','originalCaptureTextureReplayed','basicOpticsOnly'){Gate $row $key}
            Gate $row 'syntheticMaps' '0';Gate $row 'productionAccepted' '0';Gate $row 'evenFineRejected' '0'
            $exactPlanes=0;$finePlanes=0;$normalChanged=0
            foreach($plane in 0..3){$values=Unique $Lines "^RephaseOriginalTexture46591Plane fixture=$fixture pass=$pass plane=$plane "
                Gate $values 'components' ([int](64*$height*$(if($plane -eq 3){1}else{4}))).ToString()
                foreach($key in 'finite','rawOriginalComparisonRetained','originalCaptureTextureReplayed'){Gate $values $key};Gate $values 'productionAccepted' '0'
                $null=[uint64]::Parse($values.decodedFloatBitsHash,[Globalization.CultureInfo]::InvariantCulture)
                $original=Unique $Lines "^RephaseOriginalTexture46591Plane fixture=$fixture pass=0 plane=$plane "
                if($values.decodedFloatBitsHash -ceq $original.decodedFloatBitsHash){++$exactPlanes}
                if($pass -in 1,4,5 -or $plane -eq 3){Gate $values 'decodedFloatBitsHash' $original.decodedFloatBitsHash}
                if($pass -eq 3){$fine=Unique $Lines "^RephaseOriginalTexture46591Plane fixture=$fixture pass=2 plane=$plane "
                    $same=$values.decodedFloatBitsHash -ceq $fine.decodedFloatBitsHash;$finePlanes+=[int]$same
                    if($plane -eq 2){$normalChanged=[int]($values.decodedFloatBitsHash -cne $original.decodedFloatBitsHash)}
                    $compiler=Unique $Lines "^RephaseCompilerPlane fixture=$fixture plane=$plane "
                    Gate $compiler 'exact' ([int]$same).ToString();Gate $compiler 'sameOriginalVSRoot';Gate $compiler 'originalTextureUVUnchanged';Gate $compiler 'productionAccepted' '0'
                    if($same){Gate $compiler 'differentComponents' '0';Gate $compiler 'maximum' '0';Gate $compiler 'firstComponent' $values.components}
                    else{Require ([int]$compiler.differentComponents -gt 0 -and [double]$compiler.maximum -gt 0 -and [int]$compiler.firstComponent -lt [int]$values.components) 'Active compiler difference is measured'}
                }
            }
            if($pass -ne 0){Gate $row 'exactPlanes' $exactPlanes.ToString()}else{Gate $row 'exactPlanes' '0'}
            Gate $row 'fineExactPlanes' $finePlanes.ToString()
            if($pass -eq 3){Gate $row 'normalChanged' $normalChanged.ToString();$changed+=$normalChanged;$versusFine+=[int]($finePlanes -lt 4)
                if($height -eq 64){Require ($finePlanes -eq 4) 'Even-height original texture candidate exactly equals native fine'}
            }
        }
    }
    Require ($changed -eq 5 -and $versusFine -eq 2) 'Nonvacuous normal and odd-height fine effect recomputed'
    $compilerPolicy=Unique $Lines '^RephaseCompilerPolicy '
    Gate $compilerPolicy 'skipOptimization' ([int]($PolicyName -ceq 'noopt')).ToString();Gate $compilerPolicy 'preciseWave' ([int]($PolicyName -ceq 'precise')).ToString()
    foreach($key in 'activePSOnly','originalPSOriginalFlags','originalVSRootRetained','originalAllPlanesRestored','originalCaptureTextureReplayed','basicOpticsOnly','candidateRejected'){Gate $compilerPolicy $key}
    Gate $compilerPolicy 'evenFineMismatchCases' '0';Gate $compilerPolicy 'productionAccepted' '0';Gate $compilerPolicy 'parityCertified' '0'
    $complete=Unique $Lines '^RephaseOriginalTexture46591Complete '
    foreach($key in 'inputImmutable','originalSnapshotMipBytesExact','allOriginalTextureSlots','originalRendererVS','originalRootRasterRetained'){Gate $complete $key}
    Gate $complete 'productionAccepted' '0';Gate $complete 'parityCertified' '0'
    $summary=Unique $Lines '^PASS RephaseRenderer '
    foreach($p in @(@('cases','6'),@('passes','36'),@('changedNormalCases','5'),@('changedVersusFine','2'),@('evenFineMismatchCases','0'),@('debugErrors','0'))){Gate $summary $p[0] $p[1]}
    foreach($key in 'candidateRejected','inactiveOriginalExact','originalRestoresExact','retainedVSRoot','alphaCoverageD32Exact','immutableOriginalsExact','originalCaptureTextureReplayed','viewerOpticsNotReplayed'){Gate $summary $key}
    Gate $summary 'productionAccepted' '0';Gate $summary 'parityCertified' '0'
}
$originalTextureRows=@{}
foreach($name in 'optimized','noopt','precise'){$originalTextureRows[$name]=@(Get-Content -LiteralPath (Join-Path $originalTextureLogDirectory "firedodo_water_original_texture46591_renderer_${name}_20261008.log"));CheckOriginalTexture46591 $originalTextureRows[$name] $name}
$crossOriginal=0
foreach($fixture in 0..5){foreach($plane in 0..3){$base=Unique $originalTextureRows.optimized "^RephaseOriginalTexture46591Plane fixture=$fixture pass=0 plane=$plane "
    foreach($policy in 'noopt','precise'){$row=Unique $originalTextureRows[$policy] "^RephaseOriginalTexture46591Plane fixture=$fixture pass=0 plane=$plane ";Gate $row 'decodedFloatBitsHash' $base.decodedFloatBitsHash;++$crossOriginal}
}}
function CheckOriginalTextureCrossPolicy($Archives){
    $crossPlanes=0
    foreach($fixture in 0..5){foreach($pass in 0..5){foreach($plane in 0..3){
        $base=Unique $Archives.optimized "^RephaseOriginalTexture46591Plane fixture=$fixture pass=$pass plane=$plane "
        foreach($name in 'noopt','precise'){$row=Unique $Archives[$name] "^RephaseOriginalTexture46591Plane fixture=$fixture pass=$pass plane=$plane "
            Gate $row 'decodedFloatBitsHash' $base.decodedFloatBitsHash;++$crossPlanes}
    }}}
    Require ($crossPlanes -eq 288) 'All decoded plane fingerprints agree across private compiler controls'
}
CheckOriginalTextureCrossPolicy $originalTextureRows
$rows=$originalTextureRows.optimized;$text=$rows -join [char]10;$originalTextureNegatives=0
foreach($m in @(@('frame=46591','frame=14333'),@('revision=9865571360290721318','revision=9865571360290721319'),@('mips=6','mips=9'),@('syntheticMaps=0','syntheticMaps=1'),@('singleOriginalTextureBothSlots=1','singleOriginalTextureBothSlots=0'),@('captureGeometryReplayed=0','captureGeometryReplayed=1'),@('viewerFullColorReplayed=0','viewerFullColorReplayed=1'),@('originalSnapshotMipBytesExact=1','originalSnapshotMipBytesExact=0'),@('inputImmutable=1','inputImmutable=0'),@('activePSOnly=1','activePSOnly=0'),@('rawOriginalComparisonRetained=1','rawOriginalComparisonRetained=0'),@('alphaCoverageD32Exact=1','alphaCoverageD32Exact=0'),@('evenFineMismatchCases=0','evenFineMismatchCases=1'),@('debugErrors=0','debugErrors=1'),@('candidateRejected=1','candidateRejected=0'),@('productionAccepted=0','productionAccepted=1'))){
    $bad=$text.Replace($m[0],$m[1]);Require ($bad -cne $text) 'Nonvacuous original texture archive mutation';$rejected=$false
    try{CheckOriginalTexture46591 $bad.Split([char]10) 'optimized'}catch{$rejected=$true};Require $rejected "Reject $($m[0])";++$originalTextureNegatives
}
$pattern='^RephaseOriginalTexture46591Plane fixture=5 pass=3 plane=2 '
foreach($kind in 'missing','duplicate','changedBits'){$selected=@($rows|Where-Object{$_ -match $pattern})
    $bad=if($kind -ceq 'missing'){@($rows|Where-Object{$_ -notmatch $pattern})}elseif($kind -ceq 'duplicate'){@($rows)+$selected}else{@($rows|ForEach-Object{if($_ -match $pattern){[regex]::Replace($_,'decodedFloatBitsHash=\d+','decodedFloatBitsHash=0')}else{$_}})}
    $rejected=$false;try{CheckOriginalTexture46591 $bad 'optimized'}catch{$rejected=$true};Require $rejected 'Missing/duplicate/corrupt candidate plane rejected';++$originalTextureNegatives
}
$crossBad=@{};foreach($name in 'optimized','noopt','precise'){$crossBad[$name]=@($originalTextureRows[$name])}
$crossBad.precise=@($crossBad.precise|ForEach-Object{if($_ -match $pattern){[regex]::Replace($_,'decodedFloatBitsHash=\d+','decodedFloatBitsHash=0')}else{$_}})
$rejected=$false;try{CheckOriginalTextureCrossPolicy $crossBad}catch{$rejected=$true};Require $rejected 'Changed cross-policy fingerprint rejected';++$originalTextureNegatives
Write-Output "[PASS] Actual native water renderer with original texture46591:108 passes,48 cross-policy original plane fingerprints,zero even/fine mismatches; negativeCases=$originalTextureNegatives"
Write-Output '[PASS] All288 cross-policy decoded plane fingerprints agree; raw resource/original restoration comparisons retained'
Write-Output '[PASS] Synthetic optimized even/clipped rejection retained; original texture success is NOT complete viewer color or production parity'
