# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$SamplesArchive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_preclip20679_samples_gpu_20261006.log'))
$ErrorActionPreference='Stop'
. (Join-Path $PSScriptRoot 'firedodo_water_raster20679_log_test.ps1')
$pcSampleRows=@(Get-Content -LiteralPath $SamplesArchive)
$pcRasterRows=@(Get-Content -LiteralPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_preclip20679_retainedW_gpu_20261006.log'))
$pcSampleExpected=@{};$pcSampleOriginal=@{}
for($a=0;$a -lt 2;++$a){
    # Wave tokens repeat in the earlier combined source; use its unambiguous
    # individual component-mask samples for wave1 and unchanged waves0/2.
    $line=@($normalArchive|Where-Object {$_ -match "^gradientSet=$([int](3*$a)) "})[0]
    for($w=0;$w -lt 3;++$w){$part=[regex]::Match($line,"wave=$w UV=(\S+) DXDY=(\S+) GL=(\S+) native=(\S+)")
        Require $part.Success 'Original normal sample source';$pcSampleOriginal["$a/$w"]=@{UV=(Vector @{u=$part.Groups[1].Value} 'u' 2);Gradient=(Vector @{g=$part.Groups[2].Value} 'g' 4);RGB=(Vector @{rgb=$part.Groups[3].Value} 'rgb' 3)}
    }
}
for($comb=0;$comb -lt 4;++$comb){for($set=0;$set -lt 14;++$set){$a=$set%2;$api='GL';if($a){$api='D3D12'}
    if($set -lt 2 -or $set -ge 12){for($w=0;$w -lt 3;++$w){$pcSampleExpected["$comb/$set/$w"]=$pcSampleOriginal["$a/$w"]};continue}
    $root=[int][math]::Floor(($set-2)/2);$q=Unique $pcRasterRows "^Preclip20679Quad combination=$comb api=$api root=$root corner=2 ";$uv=Vector $q 'implicitUV' 6
    Gate $q 'perspectiveUVMeaningPreserved';Gate $q 'covered';$g=@();for($p=0;$p -lt 3;++$p){$r=Unique $pcRasterRows "^Preclip20679Derivative combination=$comb api=$api root=$root selector=$p ";$g+=,(Vector $r 'value' 4)}
    for($w=0;$w -lt 3;++$w){$gradient=$g[2];if($w -lt 2){$gradient=@($g[0][2*$w],$g[0][2*$w+1],$g[1][2*$w],$g[1][2*$w+1])}
        $pcSampleExpected["$comb/$set/$w"]=@{UV=@($uv[2*$w],$uv[2*$w+1]);Gradient=$gradient}
    }
}}
function CheckPreclipSamples([string[]]$Rows){
    Require (-not ($Rows -match 'FAIL:|truncated|fatal error')) 'Complete preclip texture execution'
    Require (@($Rows|Where-Object {$_ -match '^Preclip20679Sample '}).Count -eq 168 -and @($Rows|Where-Object {$_ -match '^Preclip20679SampleMatch '}).Count -eq 56) 'Complete normal outputs'
    $id=Unique $Rows '^Preclip20679Samples ';foreach($f in @(@('frame','20679'),@('pixel','2178,131'),@('revision','9865571360290721318'),@('combinations','4'),@('setsPerCombination','14'),
        @('independentRasterQuads','192'),@('derivativePackets','432'),@('originalSixMips','1'),@('allFanRoots','1'),@('unitWRejected','1'))){Gate $id $f[0] $f[1]}
    $glComplete=0;$nativeComplete=0;$nativeClipRecovery=0
    for($comb=0;$comb -lt 4;++$comb){for($set=0;$set -lt 14;++$set){$mg=0;$mn=0
        for($w=0;$w -lt 3;++$w){$row=Unique $Rows "^Preclip20679Sample combination=$comb set=$set wave=$w ";$e=$pcSampleExpected["$comb/$set/$w"]
            Same (Vector $row 'UV' 2) $e.UV;Same (Vector $row 'gradient' 4) $e.Gradient;$gl=Vector $row 'GL' 3;$native=Vector $row 'native' 3;Same $gl $native;Gate $row 'APIExact'
            if($set -lt 2 -or $set -ge 12){Same $gl $e.RGB}
            for($c=0;$c -lt 3;++$c){$mg+=[int]($gl[$c] -eq $pcSampleOriginal["0/$w"].RGB[$c]);$mn+=[int]($native[$c] -eq $pcSampleOriginal["1/$w"].RGB[$c])}
        }
        $match=Unique $Rows "^Preclip20679SampleMatch combination=$comb set=$set ";Gate $match 'originalGLComponents' ([string]$mg);Gate $match 'originalNativeComponents' ([string]$mn);Gate $match 'of' '9';Gate $match 'noRootSelected'
        if($set -ge 2 -and $set -lt 12){$glComplete+=[int]($mg -eq 9);$nativeComplete+=[int]($mn -eq 9);if(($comb -band 1) -and ($set%2 -eq 1)){$nativeClipRecovery+=[int]($mg -eq 9)}}
    }}
    Require ($glComplete -eq 10 -and $nativeComplete -eq 18 -and $nativeClipRecovery -eq 0) 'No native-clip/native-raster root recovers original GL normal'
    $summary=Unique $Rows '^PASS preclipSamplePairs='
    foreach($f in @(@('preclipSamplePairs','168'),@('originalAnchorComponents','72'),@('originalRestoreExact','1'),@('candidateSets','40'),@('candidateAllGLComponents',[string]$glComplete),
        @('candidateAllNativeComponents',[string]$nativeComplete),@('uploadMipBytesExactBothAPIs','1'),@('fullWaterRGBReplayed','0'),@('originalObserverNotCertified','1'),@('productionAccepted','0'),@('parityCertified','0'))){Gate $summary $f[0] $f[1]}
}
CheckPreclipSamples $pcSampleRows;$pcSampleText=$pcSampleRows -join [char]10
$mutations=@(@('originalSixMips=1','originalSixMips=0'),@('allFanRoots=1','allFanRoots=0'),@('unitWRejected=1','unitWRejected=0'),@('APIExact=1','APIExact=0'),
    @('noRootSelected=1','noRootSelected=0'),@('originalGLComponents=9','originalGLComponents=8'),@('originalNativeComponents=9','originalNativeComponents=8'),
    @('originalRestoreExact=1','originalRestoreExact=0'),@('candidateAllGLComponents=10','candidateAllGLComponents=40'),@('candidateAllNativeComponents=18','candidateAllNativeComponents=40'),
    @('uploadMipBytesExactBothAPIs=1','uploadMipBytesExactBothAPIs=0'),@('fullWaterRGBReplayed=0','fullWaterRGBReplayed=1'),@('originalObserverNotCertified=1','originalObserverNotCertified=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),@('UV=-0.077037997543811798','UV=NaN'))
foreach($m in $mutations){Require ($pcSampleText.Contains($m[0])) 'Nonvacuous sampler mutation';$rejected=$false;try{CheckPreclipSamples ($pcSampleText.Replace($m[0],$m[1]).Split([char]10))}catch{$rejected=$true};Require $rejected 'False texture recovery claim rejected'}
foreach($pattern in '^Preclip20679Samples ','^Preclip20679Sample combination=0 set=2 wave=0 ','^Preclip20679SampleMatch combination=0 set=2 ','^PASS preclipSamplePairs='){
    $picked=@($pcSampleRows|Where-Object {$_ -match $pattern});Require ($picked.Count -eq 1) 'Nonvacuous sampler missing/duplicate case'
    foreach($candidate in @(@($pcSampleRows|Where-Object {$_ -notmatch $pattern}),@($pcSampleRows+$picked))){$rejected=$false;try{CheckPreclipSamples $candidate}catch{$rejected=$true};Require $rejected 'Missing/duplicate sampler observation rejected'}
}
Write-Output 'PASS all retained-W raster UV/default gradients carried to original six-mip texture; 168 shared-input API pairs exact, 72 original anchor components restored; 10/40 GL normal recoveries, 18/40 native matches, 0/10 native-clip/native-raster GL recoveries; 16 mutations and eight missing/duplicate negatives rejected; no root selected and no full-observer certificate.'
