# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_gradient_replay_gpu20679_20261005.log'))
$ErrorActionPreference='Stop'
function Require([bool]$Ok,[string]$Message) { if(-not $Ok){throw $Message} }
function Values([string]$Text,[int]$Count) {
    $parts=$Text.Split(','); Require ($parts.Count -eq $Count) 'Exact vector length'; $values=@()
    foreach($part in $parts) {
        $value=0.0
        Require ([double]::TryParse($part,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$value)) 'Numeric component'
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) 'Finite component'; $values+=$value
    }
    return ,$values
}
function Check([string[]]$Lines) {
    Require (@($Lines | Where-Object {$_ -ceq 'Original normal gradients frame=20679 pixel=2178,131 mipBytesRevision=9865571360290721318 pointSets=16'}).Count -eq 1) 'Original gradient identity'
    Require (@($Lines | Where-Object {$_ -ceq 'Original packet SHA256 51A502673E96E1F5B79561858F389A52444359B47F86BD16DCF0EDF309D787D6'}).Count -eq 1) 'Original packet hash reference'
    $rows=@($Lines | Where-Object {$_ -match '^gradientSet='}); Require ($rows.Count -eq 16) 'Sixteen complete sets'
    $sets=@{}; $pairs=0
    foreach($line in $rows) {
        Require ($line -match '^gradientSet=(\d+) APIBitExact=1 ') 'Gradient set API gate'; $id=[int]$Matches[1]
        Require ($id -lt 16 -and -not $sets.ContainsKey($id)) 'Unique bounded set'
        $waves=[regex]::Matches($line,'wave=(\d) UV=(\S+) DXDY=(\S+) GL=(\S+) native=(\S+)')
        Require ($waves.Count -eq 3) 'Three complete waves'; $parsed=@{}
        foreach($wave in $waves) {
            $w=[int]$wave.Groups[1].Value; Require ($w -lt 3 -and -not $parsed.ContainsKey($w)) 'Unique bounded wave'
            $uv=Values $wave.Groups[2].Value 2; $gradient=Values $wave.Groups[3].Value 4
            $normal=Values $wave.Groups[4].Value 3; $null=Values $wave.Groups[5].Value 3
            Require ($wave.Groups[4].Value -ceq $wave.Groups[5].Value) 'Independently compared API samples'; ++$pairs
            $parsed[$w]=@{UV=$wave.Groups[2].Value; Gradient=$gradient; Normal=$normal; NormalText=$wave.Groups[4].Value}
        }
        $sets[$id]=$parsed
    }
    $glUV=@('-0.077037997543811798,4.7561311721801758','-29.656257629394531,128.03050231933594','-2.4356069564819336,27.967647552490234')
    $nativeUV=@('-0.077038034796714783,4.7561306953430176','-29.656259536743164,128.03050231933594','-2.4356067180633545,27.967649459838867')
    $glGrad=@(@(-0.00025857985019683838,-0.00016069412231445312,0.00018719583749771118,-0.00033235549926757812),
        @(-0.002910614013671875,-0.0036163330078125,0.002109527587890625,-0.0074920654296875),
        @(-0.00064635276794433594,-0.00080108642578125,0.00046801567077636719,-0.0016632080078125))
    $nativeGrad=@(@(-0.00025857239961624146,-0.00016069412231445312,0.00018719583749771118,-0.00033235549926757812),
        @(-0.002910614013671875,-0.00360107421875,0.002105712890625,-0.007476806640625),
        @(-0.0006465911865234375,-0.0008029937744140625,0.00046801567077636719,-0.001659393310546875))
    $original=@('0.021225333213806152,-0.034653246402740479,0.99215686321258545',
        '-0.033554613590240479,0.09810030460357666,0.9695429801940918',
        '-0.20341801643371582,-0.010299861431121826,0.9827268123626709')
    $originalNative=@($original[0],'-0.031723499298095703,0.09803926944732666,0.9696650505065918',$original[2])
    $changed=0
    for($w=0;$w -lt 3;++$w) {
        Require ($sets[0][$w].NormalText -ceq $original[$w] -and $sets[3][$w].NormalText -ceq $originalNative[$w]) 'Independent stored implicit normal anchors'
        for($id=0;$id -lt 16;++$id) {
            $expectedUV=$glUV[$w]; if($id -eq 1 -or $id -eq 3 -or ($id -ge 7 -and $id -le 14)){$expectedUV=$nativeUV[$w]}
            Require ($sets[$id][$w].UV -ceq $expectedUV) 'Unmodified captured UV'
            for($c=0;$c -lt 4;++$c) {
                $expected=$glGrad[$w][$c]
                if($id -eq 2 -or $id -eq 3){$expected=$nativeGrad[$w][$c]}
                if($id -eq 4){$expected=0}; if($id -eq 5){$expected=0; if($c -eq 0 -or $c -eq 3){$expected=1}}
                if($id -ge 7 -and $id -le 14 -and $w -eq 1 -and $c -ge 1 -and (($id-7) -band (1 -shl ($c-1)))){$expected=$nativeGrad[$w][$c]}
                if($id -eq 15 -and $c -ge 2){$expected=-$expected}
                Require ($sets[$id][$w].Gradient[$c] -eq $expected) 'Exact original/component/control gradients'
            }
        }
        Require ($sets[0][$w].NormalText -ceq $sets[6][$w].NormalText -and $sets[0][$w].NormalText -ceq $sets[15][$w].NormalText) 'Original restore and dy sign controls exact'
        Require ($sets[0][$w].NormalText -ceq $sets[1][$w].NormalText -and $sets[2][$w].NormalText -ceq $sets[3][$w].NormalText) 'Captured UV delta inactive'
        for($c=0;$c -lt 3;++$c) {
            if($sets[1][$w].Normal[$c] -ne $sets[3][$w].Normal[$c]){++$changed; Require ($w -eq 1) 'Only wave one samples change'}
        }
    }
    Require ($pairs -eq 48 -and $changed -eq 3) 'Independent pair/change counts'
    $masks=@($Lines | Where-Object {$_ -match '^componentMask='}); Require ($masks.Count -eq 8) 'Eight complete masks'; $ids=@{}
    foreach($line in $masks) {
        Require ($line -match '^componentMask=([0-7]) dxVNative=([01]) dyUNative=([01]) dyVNative=([01]) RGBChangedFromGLGradient=(\d) normal=(\S+)$') 'Complete component mask row'
        $mask=[int]$Matches[1]; Require (-not $ids.ContainsKey($mask)) 'Unique mask'; $ids[$mask]=$true
        for($bit=0;$bit -lt 3;++$bit){Require ([int]$Matches[2+$bit] -eq (($mask -shr $bit) -band 1)) 'Exact mask selectors'}
        $count=0; for($c=0;$c -lt 3;++$c){if($sets[7+$mask][1].Normal[$c] -ne $sets[1][1].Normal[$c]){++$count}}
        Require ([int]$Matches[5] -eq $count -and $Matches[6] -ceq $sets[7+$mask][1].NormalText) 'Independent mask normal/change count'
        $expected=$sets[1][1].NormalText; if($mask -band 4){$expected=$sets[3][1].NormalText}
        Require ($sets[7+$mask][1].NormalText -ceq $expected) 'Only dy.v substitution selects native normal in this point'
    }
    Require ($sets[4][1].NormalText -cne $sets[0][1].NormalText -and $sets[5][1].NormalText -cne $sets[0][1].NormalText) 'Nonvacuous gradient scale controls'
    $summary=@($Lines | Where-Object {$_ -match '^PASS '}); Require ($summary.Count -eq 1) 'Unique summary'
    foreach($field in @('exactGradientAPIPairs=48','storedGLImplicitComponentsMatched=9','storedNativeImplicitComponentsMatched=9',
        'changedGradientComponents=3','capturedUVEffectComponents=0','componentMasks=8','uploadMipBytesExactBothAPIs=1',
        'originalAnchorRestoreExact=1','nativeDySignConverted=1','isotropicDySignControlExact=1','originalRasterReplayed=0',
        'originalQueryLODReplayed=0','productionAccepted=0','parityCertified=0')) {
        Require ($summary[0] -match ('(?:^| )'+[regex]::Escape($field)+'(?: |$)')) "Summary gate $field"
    }
}
$lines=@(Get-Content -LiteralPath $Archive); Check $lines; $text=$lines -join "`n"
$mutations=@($text.Replace('frame=20679','frame=20678'),$text.Replace('APIBitExact=1','APIBitExact=0'),
    $text.Replace('native=0.021225333213806152','native=0'),$text.Replace('DXDY=-0.00025857985019683838','DXDY=NaN'),
    $text.Replace('exactGradientAPIPairs=48','exactGradientAPIPairs=47'),$text.Replace('nativeDySignConverted=1','nativeDySignConverted=0'),
    $text.Replace('originalQueryLODReplayed=0','originalQueryLODReplayed=1'),$text.Replace('parityCertified=0','parityCertified=1'),
    $text.Replace('dyVNative=1','dyVNative=0'),$text.Replace('RGBChangedFromGLGradient=3','RGBChangedFromGLGradient=0'))
foreach($mutation in $mutations) {
    Require ($mutation -cne $text) 'Nonvacuous mutation'; $rejected=$false
    try{Check ($mutation -split "`n")}catch{$rejected=$true}; Require $rejected 'False evidence rejected'
}
foreach($kind in @('missing-set','duplicate-set','missing-mask')) {
    $altered=@($lines | Where-Object {$_ -notmatch '^gradientSet=15 '})
    if($kind -eq 'duplicate-set'){$altered+=@($lines | Where-Object {$_ -match '^gradientSet=0 '})}
    if($kind -eq 'missing-mask'){$altered=@($lines | Where-Object {$_ -notmatch '^componentMask=7 '})}
    $rejected=$false; try{Check $altered}catch{$rejected=$true}; Require $rejected "Rejected $kind"
}
Write-Output '[PASS] Original captured gradient GPU replay: 48 exact API sample pairs, both nine-component implicit anchors, eight exhaustive wave1 component masks and nonvacuous scale/sign controls'
Write-Output '[PASS] Only captured wave1 dy.v substitution reproduces native normal at this point; ten false mutations plus missing/duplicate set and missing-mask negatives rejected; no original query/raster/parity certificate'
