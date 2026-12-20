# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
# Imported by the projection parser; uses its strict Fields/Need/Values/Bits helpers.
function CheckSharedDepth($lines,$projection){
    $s=One $lines 'NativeWaterOriginalWaveRefractionSharedDepthSummary v1 '
    $body=One $lines 'NativeWaterOriginalWaveRefractionBodyAuditSummary v1 '
    Need $s 'frame' $projection.frame;Need $s 'location' $body.location;Need $s 'model' 'shared-coordinate-depth-v1'
    foreach($k in @('pointBound','originalBodyRequired','projectionMutuallyExclusive','originalNotRebased','glOwnDepthRequired',
        'nativeOwnDepthRequired','exactFetchCpuRequired','rejectedValuesWithheld','shaderContextNotEquivalent','nearestBoundaryNotCertified','diagnosticOnly')){Need $s $k '1'}
    Need $s 'sampleCount' '3';Need $s 'additionalGLPassBound' '4';Need $s 'totalAdditionalGLPassBound' '16'
    Need $s 'productionAccepted' '0';Need $s 'parityCertified' '0'
    Require ($s.hr -cmatch '^0x[0-9a-fA-F]{1,8}$') 'Valid HRESULT spelling'
    $allowed='frame model location requested stage providerPresent glValid glDraws afterReplayStage afterReplayDraws nativeRetired nativeOwnDepthExact fetchCpuExact apiSampleExactCount accepted rowCount hr submitted uncertain pointBound sampleCount additionalGLPassBound totalAdditionalGLPassBound originalBodyRequired projectionMutuallyExclusive originalNotRebased glOwnDepthRequired nativeOwnDepthRequired exactFetchCpuRequired rejectedValuesWithheld shaderContextNotEquivalent nearestBoundaryNotCertified diagnosticOnly productionAccepted parityCertified'.Split(' ')
    foreach($k in $s.Keys){Require ($k -cin $allowed) 'Shared summary is bounded status only'}
    foreach($k in @('requested','providerPresent','glValid','nativeRetired','nativeOwnDepthExact','fetchCpuExact','accepted','submitted','uncertain')){
        Require ($s.ContainsKey($k) -and $s[$k] -cin @('0','1')) "Shared boolean $k"}
    Need $s 'submitted' $projection.submitted;Need $s 'uncertain' $projection.uncertain
    $requested=$projection.selected -ceq '0' -and $body.accepted -ceq '1'
    Need $s 'requested' $(if($requested){'1'}else{'0'})
    $early=@('projection-selected','body-not-admitted','not-started','provider-unavailable','input-rejected','source-rejected','provider-exception','bridge-packet-rejected')
    $glFailures=@('literal-rejected','after-replay-rejected','after-replay-changed','gl-own-depth-mismatch')
    $native=@('native-pass-rejected','native-copy-rejected','native-own-depth-mismatch','fetch-cpu-mismatch','accepted')
    Require ($s.stage -cin @($early+$glFailures+$native)) 'Known shared depth status'
    Require ($s.glDraws -cmatch '^[0-4]$' -and $s.afterReplayDraws -cin @('0','1') -and $s.apiSampleExactCount -cmatch '^[0-3]$') 'Shared bounded draw/count fields'
    Require ($s.afterReplayStage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected','color-gl-error',
        'original-color-nonfinite','clone-color-nonfinite','stored-color-mismatch','accepted')) 'Known color-only postcheck status'
    Need $s 'afterReplayDraws' $(if($s.afterReplayStage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected')){'0'}else{'1'})
    if($s.stage -cin $early){Need $s 'glDraws' '0';Need $s 'afterReplayStage' 'not-started'}
    if($s.stage -ceq 'literal-rejected'){Require ([int]$s.glDraws -le 3) 'Three literal depth passes';Need $s 'afterReplayStage' 'not-started'}
    if($s.stage -ceq 'after-replay-rejected'){
        Require ([int]$s.glDraws -eq 3+[int]$s.afterReplayDraws) 'Postcheck follows three samples'
        Require ($s.afterReplayStage -cnotin @('not-started','accepted')) 'Failed postcheck cannot be exact'
    }
    if($s.stage -cin @($native+@('after-replay-changed','gl-own-depth-mismatch'))){Need $s 'glDraws' '4';Need $s 'afterReplayStage' 'accepted'}
    Need $s 'glValid' $(if($s.stage -cin $native){'1'}else{'0'})
    if($s.glValid -ceq '0'){Need $s 'nativeRetired' '0';Need $s 'nativeOwnDepthExact' '0';Need $s 'fetchCpuExact' '0';Need $s 'hr' '0x1'}
    else{Need $s 'requested' '1';Need $s 'providerPresent' '1'}
    Need $s 'nativeRetired' $(if($s.stage -cin @('native-copy-rejected','native-own-depth-mismatch','fetch-cpu-mismatch','accepted')){'1'}else{'0'})
    if($s.stage -cin @('native-pass-rejected','native-copy-rejected')){Need $s 'nativeOwnDepthExact' '0';Need $s 'fetchCpuExact' '0'}
    if($s.stage -ceq 'native-pass-rejected'){Require ([Convert]::ToUInt32($s.hr.Substring(2),16) -ge 2147483648) 'Native pass failure HRESULT required'}
    if($s.stage -cin @('native-own-depth-mismatch','fetch-cpu-mismatch')){Need $s 'hr' '0x0'}
    if($s.stage -ceq 'native-own-depth-mismatch'){Need $s 'nativeOwnDepthExact' '0'}
    if($s.stage -ceq 'fetch-cpu-mismatch'){Need $s 'nativeOwnDepthExact' '1';Need $s 'fetchCpuExact' '0'}
    if(-not $requested){Need $s 'stage' $(if($projection.selected -ceq '1'){'projection-selected'}else{'body-not-admitted'})}
    elseif($s.providerPresent -ceq '0'){Need $s 'stage' 'provider-unavailable'}
    elseif($s.submitted -ceq '0' -and $s.uncertain -ceq '0'){Require ($s.stage -cne 'not-started') 'Available shared request reports result'}
    Need $s 'accepted' $(if($s.stage -ceq 'accepted'){'1'}else{'0'})
    $rows=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionSharedDepthPoint v1 '})
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionSharedDepth(?!Summary|Point)\w* v1 '}).Count -eq 0) 'No unrecognized shared numerical rows'
    Need $s 'rowCount' $(if($s.accepted -ceq '1'){'3'}else{'0'})
    Require ($rows.Count -eq [int]$s.rowCount) 'No missing duplicate or rejected numerical shared rows'
    if($s.accepted -ceq '0'){Need $s 'apiSampleExactCount' '0';return $s}
    foreach($k in @('nativeOwnDepthExact','fetchCpuExact')){Need $s $k '1'}
    foreach($k in @('submitted','uncertain')){Need $s $k '0'};Need $s 'hr' '0x0'
    $ref=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$($s.location) .* plane=0 "
    $warp=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$($s.location) .* plane=1 "
    $depth=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$($s.location) .* plane=2 "
    $parent=One $lines 'NativeWaterOriginalWaveRefractionSummary v1 '
    $gref=Values $ref.gl;$gwarp=Values $warp.gl;$nwarp=Values $warp.original
    $gd=Values $depth.gl;$nd=Values $depth.original;$count=0;$metadata=$null
    foreach($i in 0..2){
        $r=One $rows " sample=$i ";Need $r 'frame' $s.frame;Need $r 'location' $s.location;Need $r 'pixel' $ref.pixel
        Need $r 'role' @('gl-reference','gl-warp','native-warp')[$i]
        $allowed='frame location pixel sample role input gl native cpu apiSampleExact width height format filter addressU addressV sameCapture sameLiteralUVBits sameIntegerTexel ownContextRequired fetchCpuExact retired originalNotRebased diagnosticOnly productionAccepted parityCertified'.Split(' ')
        foreach($k in $r.Keys){Require ($k -cin $allowed) 'Shared point only publishes declared numerical fields'}
        foreach($k in @('sameCapture','sameLiteralUVBits','sameIntegerTexel','ownContextRequired','fetchCpuExact','retired','originalNotRebased','diagnosticOnly')){Need $r $k '1'}
        Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
        Require ($r.width -cmatch '^\d+$' -and $r.height -cmatch '^\d+$' -and [int]$r.width -gt 0 -and [int]$r.width -le 4096 -and [int]$r.height -gt 0 -and [int]$r.height -le 4096) 'Valid shared extent'
        Require ("$($r.width),$($r.height)" -ceq $parent.extent) 'Shared depth uses original scene extent'
        Require ($r.filter -cin @('0','1') -and $r.addressU -cin @('0','1','2') -and $r.addressV -cin @('0','1','2') -and $r.format -cin @('33190','36012','35056')) 'Actual supported depth/sampler metadata'
        if($null -eq $metadata){$metadata=$r}else{foreach($k in @('width','height','filter','addressU','addressV','format')){Need $r $k $metadata[$k]}}
        $input=Values $r.input;$g=Values $r.gl;$n=Values $r.native;$cpu=(Values "$($r.cpu),0,0,1")[0]
        $uv=@($gref,$gwarp,$nwarp)[$i]
        Require ((Bits @($input[0],$input[1])) -ceq (Bits @($uv[0],$uv[1]))) 'Shared UV must be original float32 bits, never candidate/rebased'
        foreach($axis in 0..1){
            $address=[double]$input[$axis];$mode=@($r.addressU,$r.addressV)[$axis]
            if($mode -ceq '1'){$address-=[math]::Floor($address)}
            elseif($mode -ceq '2'){$address-=[math]::Floor($address/2)*2;if($address -gt 1){$address=2-$address}}
            else{$address=[math]::Min(1.,[math]::Max(0.,$address))}
            $extent=[int]@($r.width,$r.height)[$axis]
            Require ($input[$axis+2] -eq [math]::Min($extent-1,[math]::Floor($address*$extent))) 'Explicit integer texel has addressed UV provenance'
        }
        foreach($v in @($g,$n)){Require ($v[0] -ge 0 -and $v[0] -le 1 -and $v[1] -ge 0 -and $v[1] -le 1 -and $v[2] -eq 0 -and $v[3] -eq 1) 'Valid covered depth sample'}
        Require ((Bits @($g[1])) -ceq (Bits @($cpu)) -and (Bits @($n[1])) -ceq (Bits @($cpu))) 'Exact GL fetch/native load/owned upload witness'
        $own=if($i -eq 0){$gd[0]}elseif($i -eq 1){$gd[2]}else{$nd[2]}
        $actual=if($i -eq 2){$n[0]}else{$g[0]}
        Require ((Bits @($own)) -ceq (Bits @($actual))) 'Original own-context depth cannot be waived'
        $exact=(Bits @($g[0])) -ceq (Bits @($n[0]));Need $r 'apiSampleExact' $(if($exact){'1'}else{'0'});$count+=[int]$exact
    }
    Need $s 'apiSampleExactCount' ([string]$count);return $s
}
