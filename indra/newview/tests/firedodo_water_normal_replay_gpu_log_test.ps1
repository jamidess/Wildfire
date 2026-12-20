# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_normal_replay_gpu20679_20261005.log'))
$ErrorActionPreference='Stop'
function Require([bool]$Ok,[string]$Message) { if(-not $Ok){throw $Message} }
function Vector([string]$Text) {
    $parts=$Text.Split(','); Require ($parts.Count -eq 3) 'Three vector components'
    $values=@()
    foreach($part in $parts) {
        $value=0.0
        Require ([double]::TryParse($part,[Globalization.NumberStyles]::Float,
            [Globalization.CultureInfo]::InvariantCulture,[ref]$value)) 'Numeric vector component'
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) 'Finite vector component'
        $values += $value
    }
    return ,$values
}
function Check([string[]]$Lines) {
    $identity=@($Lines | Where-Object {$_ -match '^Original normal sampling '})
    Require ($identity.Count -eq 1 -and $identity[0] -ceq
        'Original normal sampling frame=20679 pixel=2178,131 mipBytesRevision=9865571360290721318 pointSets=12') 'Original capture identity'
    Require (@($Lines | Where-Object {$_ -ceq 'Original packet SHA256 51A502673E96E1F5B79561858F389A52444359B47F86BD16DCF0EDF309D787D6'}).Count -eq 1) 'Original packet hash reference'
    $rows=@($Lines | Where-Object {$_ -match '^set='}); Require ($rows.Count -eq 12) 'Twelve complete sets'
    $sets=@{}; $pairs=0
    foreach($line in $rows) {
        Require ($line -match '^set=(\d+) APIBitExact=1 ') 'Set API gate'
        $id=[int]$Matches[1]; Require ($id -lt 12 -and -not $sets.ContainsKey($id)) 'Unique bounded set'
        $waves=[regex]::Matches($line,'wave=(\d) UVLOD=(\S+) GL=(\S+) native=(\S+)')
        Require ($waves.Count -eq 3) 'Three complete waves per set'; $parsed=@{}
        foreach($wave in $waves) {
            $w=[int]$wave.Groups[1].Value; Require ($w -lt 3 -and -not $parsed.ContainsKey($w)) 'Unique bounded wave'
            $uv=Vector $wave.Groups[2].Value; $gl=Vector $wave.Groups[3].Value; $native=Vector $wave.Groups[4].Value
            Require ($wave.Groups[3].Value -ceq $wave.Groups[4].Value) 'Independent exact API vector comparison'
            $parsed[$w]=@{UV=$uv; Normal=$gl; UVText=$wave.Groups[2].Value; NormalText=$wave.Groups[3].Value}; ++$pairs
        }
        $sets[$id]=$parsed
    }
    $glUV=@('-0.077037997543811798,4.7561311721801758','-29.656257629394531,128.03050231933594','-2.4356069564819336,27.967647552490234')
    $nativeUV=@('-0.077038034796714783,4.7561306953430176','-29.656259536743164,128.03050231933594','-2.4356067180633545,27.967649459838867')
    $glLOD=@(-3.30078125,1.07421875,-1.09765625); $nativeLOD=@(-3.30078125,1.0703125,-1.1015625)
    $original=@('0.021225333213806152,-0.034653246402740479,0.99215686321258545',
        '-0.033554613590240479,0.09810030460357666,0.9695429801940918',
        '-0.20341801643371582,-0.010299861431121826,0.9827268123626709')
    $changed=0
    for($w=0;$w -lt 3;++$w) {
        for($id=0;$id -lt 12;++$id) {
            $expectedUV=$glUV[$w]; if($id -eq 1 -or $id -eq 3){$expectedUV=$nativeUV[$w]}
            $expectedLOD=$glLOD[$w]
            if($id -eq 2 -or $id -eq 3){$expectedLOD=$nativeLOD[$w]}
            if($id -eq 4){$expectedLOD=0}; if($id -eq 5){$expectedLOD=5}
            if($id -ge 6 -and $id -le 10 -and $w -eq 1){$expectedLOD+=(($id-8)/256.0)}
            Require (($sets[$id][$w].UVText.Split(',')[0..1] -join ',') -ceq $expectedUV) 'Captured UVs unmodified'
            Require ($sets[$id][$w].UV[2] -eq $expectedLOD) 'Literal captured/control LOD'
        }
        Require ($sets[0][$w].NormalText -ceq $original[$w] -and $sets[0][$w].NormalText -ceq $sets[11][$w].NormalText) 'Independent original normal/restore anchor'
        Require ($sets[0][$w].NormalText -ceq $sets[1][$w].NormalText -and $sets[2][$w].NormalText -ceq $sets[3][$w].NormalText) 'No sample effect from captured UV delta at either LOD'
        for($c=0;$c -lt 3;++$c) {
            if($sets[1][$w].Normal[$c] -ne $sets[3][$w].Normal[$c]){++$changed; Require ($w -eq 1) 'Only wave one LOD-active'}
        }
    }
    Require ($pairs -eq 36 -and $changed -eq 3) 'Recomputed exact-pair and changed-component counts'
    Require ($sets[4][1].NormalText -cne $sets[0][1].NormalText -and $sets[5][1].NormalText -cne $sets[0][1].NormalText) 'Nonvacuous mip-zero/last negatives'
    $summary=@($Lines | Where-Object {$_ -match '^PASS '})
    Require ($summary.Count -eq 1) 'Unique complete summary'
    foreach($field in @('sharedStoredObservations=12','exactAPIPairs=36','ownLODImplicitComponents=9',
        'glOwnLODImplicitComponents=9','changedLODComponents=3','capturedUVEffectComponents=0',
        'uploadMipBytesExactBothAPIs=1','originalAnchorRestoreExact=1','originalImplicitFootprintReplayed=0',
        'fullRasterReplayed=0','physicalAdapterIdentityCertified=0','productionAccepted=0','parityCertified=0')) {
        Require ($summary[0] -match ('(?:^| )'+[regex]::Escape($field)+'(?: |$)')) "Summary gate $field"
    }
}
$lines=@(Get-Content -LiteralPath $Archive); Check $lines
$text=$lines -join "`n"
$mutations=@(
    $text.Replace('mipBytesRevision=9865571360290721318','mipBytesRevision=1'),
    $text.Replace('set=0 APIBitExact=1','set=0 APIBitExact=0'),
    $text.Replace('native=0.021225333213806152','native=0'),
    $text.Replace('UVLOD=-0.077037997543811798','UVLOD=NaN'),
    $text.Replace('exactAPIPairs=36','exactAPIPairs=35'),
    $text.Replace('ownLODImplicitComponents=9','ownLODImplicitComponents=8'),
    $text.Replace('originalImplicitFootprintReplayed=0','originalImplicitFootprintReplayed=1'),
    $text.Replace('physicalAdapterIdentityCertified=0','physicalAdapterIdentityCertified=1'),
    $text.Replace('parityCertified=0','parityCertified=1'),
    $text.Replace('1.07421875','1.078125')
)
foreach($mutation in $mutations) {
    Require ($mutation -cne $text) 'Mutation actually changes evidence'; $rejected=$false
    try{Check ($mutation -split "`n")}catch{$rejected=$true}; Require $rejected 'False evidence rejected'
}
foreach($negative in @('missing','duplicate')) {
    $altered=@($lines | Where-Object {$_ -notmatch '^set=11 '})
    if($negative -eq 'duplicate'){$altered += @($lines | Where-Object {$_ -match '^set=0 '})}
    $rejected=$false; try{Check $altered}catch{$rejected=$true}; Require $rejected "Rejected $negative set"
}
Write-Output '[PASS] Original six-mip packet GPU replay: 36 exact shared-input API sample pairs, both stored implicit anchors, captured UV delta inactive and wave1 LOD changes three components'
Write-Output '[PASS] Mip-zero/last controls and five-step requested-LOD sweep retain original anchors; ten false evidence mutations plus missing/duplicate sets rejected; no implicit footprint or production parity certificate'
