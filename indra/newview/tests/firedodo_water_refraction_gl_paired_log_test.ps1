# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LivePath='')
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){$r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value};return $r}
function One($lines,[string]$pattern){$a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Number($r,[string]$k){Require ($r.ContainsKey($k) -and $r[$k] -cmatch '^\d+$') "Unsigned $k";return [int]$r[$k]}
function Values([string]$text){$parts=$text.Split(',');Require ($parts.Count -eq 4) 'Four components';$values=@()
    foreach($v in $parts){$d=0.0;Require ([double]::TryParse($v,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$d)) 'Numeric value'
        $f=[single]$d;Require (-not [single]::IsNaN($f) -and -not [single]::IsInfinity($f)) 'Finite float32';$values+=$f};return ,$values}
function Bits($values){return (($values|ForEach-Object{[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$_),0)}) -join ',')}
function Packet($planes){Require ($planes.Count -eq 5) 'Five planes'
    Require ($planes[2][0] -ge 0 -and $planes[2][0] -le 1 -and $planes[2][2] -ge 0 -and $planes[2][2] -le 1) 'Depth range'
    Require ($planes[3][1] -ge 0 -and $planes[3][1] -le 1 -and $planes[3][2] -ge 0 -and $planes[3][2] -le 1) 'Fade/mask range'
    Require ($planes[3][3] -eq 1 -or $planes[3][3] -eq 2) 'Guard marker'
}
function Check($lines){
    $s=One $lines 'NativeWaterOriginalWaveRefractionGLSummary v1 '
    Need $s 'model' 'point-clone-refraction-v1'
    foreach($k in @('noOldObserverMatrix','compilerPerturbationNotExcluded','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('productionAccepted','parityCertified')){Need $s $k '0'}
    Need $s 'glPassesPerPoint' '6';Need $s 'pointBound' '12'
    $n=One $lines 'NativeWaterOriginalWaveRefractionSummary v1 ';Need $n 'frame' $s.frame
    Need $n 'model' 'controlled-refraction-v3';Need $n 'normalOutputSchedule' 'tail-v3'
    Need $n 'diagnosticOnly' '1';Need $n 'productionAccepted' '0';Need $n 'parityCertified' '0'
    Need $s 'nativeInterpretable' $n.interpretable
    $expected=Number $s 'expected';Require ($expected -le 12) 'Bounded point count';Need $n 'pointCount' ([string]$expected)
    $accepted=Number $s 'accepted';$rejected=Number $s 'rejected';$mismatches=Number $s 'originalGuardMismatches'
    Require ($mismatches -le $accepted) 'Bounded guard mismatch count'
    Require ($s.providerPresent -cin @('0','1') -and $s.nativeInterpretable -cin @('0','1')) 'Boolean provenance'
    $points=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionGLPoint v1 '})
    $rejects=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionGLRejected v1 '})
    Require ($points.Count -eq 5*$accepted -and $rejects.Count -eq $rejected) 'Complete accepted/rejected row counts'
    if($s.nativeInterpretable -eq '0' -or $s.providerPresent -eq '0'){
        Require ($accepted -eq 0 -and $rejected -eq 0 -and $mismatches -eq 0) 'No pairing when observer/provider unavailable';return $s
    }
    foreach($k in @('complete','negativesAccepted','originalRestoreExact','deltaRestoreExact','mainAndD32Exact','pointsComplete','sameObserverPS')){Need $n $k '1'}
    Need $n 'submitted' '0';Need $n 'uncertain' '0';Need $n 'exportOffGsBytecodeExact' '2'
    Require ($accepted+$rejected -eq $expected -and $expected -gt 0) 'Every eligible point accounted for'
    Require ($n.extent -cmatch '^(\d+),(\d+)$') 'Extent';$width=[int]$Matches[1];$height=[int]$Matches[2]
    Require ($width -gt 0 -and $height -gt 0 -and $width -le 4096 -and $height -le 4096) 'Bounded extent'
    $names=@('reference-prewarp','pre-post-guard','depth-z','fade-guard','chromatic-uv');$seen=@{};$guardMismatch=0
    for($location=0;$location -lt $expected;++$location){
        $native0=One $lines "NativeWaterOriginalWaveRefractionPoint v1 .* location=$location .* plane=reference-prewarp "
        Need $native0 'frame' $s.frame
        Require ($native0.pixel -cmatch '^(\d+),(\d+)$') 'Pixel';$x=[int]$Matches[1];$y=[int]$Matches[2]
        Require ($x -lt $width -and $y -lt $height -and -not $seen.ContainsKey($native0.pixel)) 'Deduplicated bounded pixel';$seen[$native0.pixel]=$true
        $rp=@($rejects|Where-Object{(Fields $_).location -ceq [string]$location})
        $pp=@($points|Where-Object{(Fields $_).location -ceq [string]$location})
        if($rp.Count){Require ($rp.Count -eq 1 -and $pp.Count -eq 0) 'Rejected point never publishes packets';$r=Fields $rp[0]
            Need $r 'frame' $s.frame;Need $r 'pixel' $native0.pixel;Need $r 'reason' 'missing-or-inexact-private-clone'
            Need $r 'unsupportedIsNotAgreement' '1';Need $r 'diagnosticOnly' '1';Need $r 'productionAccepted' '0';continue}
        Require ($pp.Count -eq 5) 'Complete point';$gp=@();$np=@();$dp=@();$format=''
        for($plane=0;$plane -lt 5;++$plane){
            $r=One $pp " plane=$plane ";Need $r 'frame' $s.frame;Need $r 'pixel' $native0.pixel
            foreach($k in @('exactStoredRGBA','sameProductionAfter','sameCapture','nativeObserverControls','compilerPerturbationNotExcluded','diagnosticOnly')){Need $r $k '1'}
            foreach($k in @('productionAccepted','parityCertified')){Need $r $k '0'}
            Require ($r.storageFormat -cin @('34842','34836','32856')) 'Supported original storage'
            if($plane){Need $r 'storageFormat' $format}else{$format=$r.storageFormat}
            $g=Values $r.gl;$o=Values $r.original;$d=Values $r.delta;$gp+=,$g;$np+=,$o;$dp+=,$d
            $nr=One $lines "NativeWaterOriginalWaveRefractionPoint v1 .* location=$location .* plane=$($names[$plane]) "
            Need $nr 'frame' $s.frame;Need $nr 'pixel' $native0.pixel
            Require ((Bits $o) -ceq (Bits (Values $nr.baseline)) -and (Bits $d) -ceq (Bits (Values $nr.candidate))) 'Exact same native packet'
        }
        Packet $gp;Packet $np;Packet $dp;if($gp[3][3] -ne $np[3][3]){++$guardMismatch}
    }
    Require ($guardMismatch -eq $mismatches) 'Recomputed categorical mismatch count';return $s
}
# Parser fixtures only: NOT live captures or GPU evidence.
function Fixture([int]$reject=-1,[bool]$native=$true,[bool]$provider=$true){
    $rows=@();$count=if($native){2}else{0};$accepted=if($native -and $provider){2-[int]($reject -ge 0)}else{0}
    $rejected=[int]($native -and $provider -and $reject -ge 0);$guard=[int]($native -and $provider -and $reject -ne 0)
    $rows+='NativeWaterOriginalWaveRefractionSummary v1 frame=42 model=controlled-refraction-v3 normalOutputSchedule=tail-v3 extent=20,20 pointCount='+$count+' interpretable='+[int]$native+' complete=1 negativesAccepted=1 originalRestoreExact=1 deltaRestoreExact=1 mainAndD32Exact=1 pointsComplete=1 sameObserverPS=1 exportOffGsBytecodeExact=2 submitted=0 uncertain=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0'
    $planes=@('0.1,0.2,0.3,0.4','0.3,0.4,0.3,0.4','1,-3,1,-3','-2,1,1,1','0.3,0.4,0.3,0.4');$names=@('reference-prewarp','pre-post-guard','depth-z','fade-guard','chromatic-uv')
    for($i=0;$i -lt $count;++$i){for($p=0;$p -lt 5;++$p){$rows+="NativeWaterOriginalWaveRefractionPoint v1 frame=42 location=$i pixel=$i,7 plane=$($names[$p]) baseline=$($planes[$p]) candidate=$($planes[$p]) "}
        if(-not $provider){continue}
        if($i -eq $reject){$rows+="NativeWaterOriginalWaveRefractionGLRejected v1 frame=42 location=$i pixel=$i,7 reason=missing-or-inexact-private-clone unsupportedIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0";continue}
        for($p=0;$p -lt 5;++$p){$g=if($i -eq 0 -and $p -eq 3){'-2,1,1,2'}else{$planes[$p]}
            $rows+="NativeWaterOriginalWaveRefractionGLPoint v1 frame=42 location=$i pixel=$i,7 plane=$p gl=$g original=$($planes[$p]) delta=$($planes[$p]) storageFormat=34842 exactStoredRGBA=1 sameProductionAfter=1 sameCapture=1 nativeObserverControls=1 compilerPerturbationNotExcluded=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "}
    }
    $rows+="NativeWaterOriginalWaveRefractionGLSummary v1 frame=42 model=point-clone-refraction-v1 expected=$count nativeInterpretable=$([int]$native) providerPresent=$([int]$provider) accepted=$accepted rejected=$rejected originalGuardMismatches=$guard glPassesPerPoint=6 pointBound=12 noOldObserverMatrix=1 compilerPerturbationNotExcluded=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
    return $rows
}
$good=Fixture;$null=Check $good;$null=Check (Fixture 0);$null=Check (Fixture 1);$null=Check (Fixture -1 $false);$null=Check (Fixture -1 $true $false)
$mutations=0;$text=$good -join "`n"
foreach($pair in @(@('exactStoredRGBA=1','exactStoredRGBA=0'),@('sameProductionAfter=1','sameProductionAfter=0'),@('sameCapture=1','sameCapture=0'),
    @('nativeObserverControls=1','nativeObserverControls=0'),@('compilerPerturbationNotExcluded=1','compilerPerturbationNotExcluded=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),@('storageFormat=34842','storageFormat=35907'),
    @('originalGuardMismatches=1','originalGuardMismatches=0'),@('accepted=2','accepted=1'),@('rejected=0','rejected=1'),
    @('expected=2','expected=13'),@('glPassesPerPoint=6','glPassesPerPoint=5'),@('pointBound=12','pointBound=13'),
    @('noOldObserverMatrix=1','noOldObserverMatrix=0'),@('providerPresent=1','providerPresent=0'),@('negativesAccepted=1','negativesAccepted=0'),
    @('mainAndD32Exact=1','mainAndD32Exact=0'),@('originalRestoreExact=1','originalRestoreExact=0'),@('deltaRestoreExact=1','deltaRestoreExact=0'),
    @('submitted=0','submitted=1'),@('uncertain=0','uncertain=1'),@('exportOffGsBytecodeExact=2','exportOffGsBytecodeExact=1'),
    @('pixel=1,7','pixel=0,7'),@('gl=1,-3,1,-3','gl=NaN,-3,1,-3'),@('gl=1,-3,1,-3','gl=1.1,-3,1,-3'),
    @('gl=-2,1,1,2','gl=-2,1,1,0'),@('original=0.1,0.2,0.3,0.4','original=0.2,0.2,0.3,0.4'),
    @('delta=0.1,0.2,0.3,0.4','delta=0.2,0.2,0.3,0.4'),@('frame=42','frame=42 frame=42'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Mutation changes fixture';$failed=$false
    try{$null=Check ($bad -split "`n")}catch{$failed=$true};Require $failed "Reject $($pair[0])";++$mutations
}
foreach($pattern in @('NativeWaterOriginalWaveRefractionGLSummary v1 ','NativeWaterOriginalWaveRefractionGLPoint v1 .* location=0 .* plane=2 ')){
    foreach($duplicate in @($false,$true)){$rows=if($duplicate){@($good)+@($good|Where-Object{$_ -match $pattern})}else{@($good|Where-Object{$_ -notmatch $pattern})}
        $failed=$false;try{$null=Check $rows}catch{$failed=$true};Require $failed 'Reject absent/duplicate packet';++$mutations}
}
$partial=Fixture 0;$bad=@($partial)+@($good|Where-Object{$_ -match 'GLPoint v1 .* location=0 '});$failed=$false
try{$null=Check $bad}catch{$failed=$true};Require $failed 'Reject packet publication after rejection';++$mutations
Write-Output "[PASS] GLRefractionPairParser syntheticOnly=1 positives=5 rejectedMutations=$mutations productionAccepted=0 parityCertified=0"
if($LivePath){
    # Existing independent parent/observer checkers keep ALL nine-plane gates.
    & (Join-Path $PSScriptRoot 'firedodo_water_original_wave_uv_live_log_test.ps1') -LivePath $LivePath
    & (Join-Path $PSScriptRoot 'firedodo_water_original_wave_refraction_log_test.ps1') -GpuPath (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_normal_tail_gpu_20261006.log') -LivePath $LivePath -Packed -NormalTail
    $all=@(Get-Content -LiteralPath $LivePath|Where-Object{$_ -match 'NativeWaterOriginalWave(?:Uv|Refraction)\w* v1 '})
    Require ($all.Count -gt 0) 'No live evidence';$last=Fields $all[-1];$rows=@($all|Where-Object{(Fields $_).frame -ceq $last.frame});$s=Check $rows
    Write-Output "[PASS] GLRefractionPairLive frame=$($s.frame) accepted=$($s.accepted) rejected=$($s.rejected) originalGuardMismatches=$($s.originalGuardMismatches) compilerPerturbationNotExcluded=1 productionAccepted=0 parityCertified=0"
}
