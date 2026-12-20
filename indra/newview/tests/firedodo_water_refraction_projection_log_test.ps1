# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$LivePath='')
$ErrorActionPreference='Stop';Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'firedodo_water_shared_depth_log_policy.ps1')
. (Join-Path $PSScriptRoot 'firedodo_water_depth_neighborhood_log_policy.ps1')
function Require([bool]$ok,[string]$why){if(-not $ok){throw $why}}
function Fields([string]$line){$r=@{};foreach($m in [regex]::Matches($line,'(?:^|\s)(\w+)=(\S+)')){
    $k=$m.Groups[1].Value;Require (-not $r.ContainsKey($k)) "Duplicate $k";$r[$k]=$m.Groups[2].Value};return $r}
function One($lines,[string]$pattern){$a=@($lines|Where-Object{$_ -match $pattern});Require ($a.Count -eq 1) "Unique $pattern";return (Fields $a[0])}
function Need($r,[string]$k,[string]$v){Require ($r.ContainsKey($k) -and $r[$k] -ceq $v) "Required $k=$v"}
function Values([string]$text){$a=$text.Split(',');Require ($a.Count -eq 4) 'Four floats';$r=@()
    foreach($v in $a){$d=0.0;Require ([double]::TryParse($v,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$d)) 'Numeric'
        $f=[single]$d;Require (-not [single]::IsNaN($f) -and -not [single]::IsInfinity($f)) 'Finite float32';$r+=$f};return ,$r}
function Bits($v){return (($v|ForEach-Object{[BitConverter]::ToInt32([BitConverter]::GetBytes([single]$_),0)}) -join ',')}
function CheckBodyComparison($r,[string]$stage,[string]$model){
    $keys=@('bodyComparisonEvaluated','bodyStorageExact','bodyOriginalColorExact','bodyPacketPlaneExactBits','bodyPacketComponentExactBits')
    if($model -cnotin @('shared-input-projection-v16','shared-input-projection-v17')){
        foreach($k in $keys){Require (-not $r.ContainsKey($k)) 'Legacy model cannot publish v16 comparison status'};return
    }
    foreach($k in $keys){Require ($r.ContainsKey($k) -and $r[$k] -cmatch '^(0|[1-9][0-9]*)$') 'Canonical bounded comparison status'}
    foreach($k in $keys[0..2]){Require ($r[$k] -cin @('0','1')) 'Comparison booleans'}
    $planes=0;$components=0
    Require ([int]::TryParse($r.bodyPacketPlaneExactBits,[ref]$planes) -and $planes -ge 0 -and $planes -le 31) 'Five plane bits only'
    Require ([int]::TryParse($r.bodyPacketComponentExactBits,[ref]$components) -and $components -ge 0 -and $components -le 1048575) 'Twenty component bits only'
    $post=$stage -cin @('body-replay-changed','body-audit-accepted','matrix-unavailable','matrix-invalid','gl-execution-error',
        'samples-invalid','reference-z-mismatch','warped-z-mismatch','body-ndc-mismatch','final-packet-rejected','accepted')
    Need $r 'bodyComparisonEvaluated' $(if($post){'1'}else{'0'})
    if(-not $post){foreach($k in $keys){Need $r $k '0'};return}
    Need $r 'baseReplayStage' 'accepted';Need $r 'bodyReplayStage' 'accepted'
    $expected=0;foreach($i in 0..4){if((($components -shr (4*$i)) -band 15) -eq 15){$expected=$expected -bor (1 -shl $i)}}
    Require ($planes -eq $expected) 'Plane mask derives from all four component bits'
    $exact=$r.bodyStorageExact -ceq '1' -and $r.bodyOriginalColorExact -ceq '1' -and $planes -eq 31
    Require ($exact -eq ($stage -cne 'body-replay-changed')) 'Post-body failure iff at least one exact subcheck fails'
}
function CheckBodyAudit($lines,$projection,$eligible,$admitted,$discrepant){
    $b=One $lines 'NativeWaterOriginalWaveRefractionBodyAuditSummary v1 '
    Need $b 'frame' $projection.frame;Need $b 'model' $(if($projection.model -cin @('shared-input-projection-v16','shared-input-projection-v17')){'original-body-color-packet-v3'}elseif($projection.model -ceq 'shared-input-projection-v15'){'original-body-color-packet-v2'}else{'original-body-color-packet-v1'})
    Need $b 'selectionRule' 'projection-else-first-discrepancy-or-first-admitted-v1'
    foreach($k in @('depthIndependent','nativeComparisonNotAuthorized','rejectedValuesWithheld','noDuplicateProjectionReplay',
        'originalHelperSourceUnchanged','diagnosticOnly')){Need $b $k '1'}
    foreach($k in @('numericalExports','productionAccepted','parityCertified')){Need $b $k '0'}
    Need $b 'pointBound' '1';Need $b 'replayGLPassBound' '12';Need $b 'totalAdditionalGLPassBound' '16'
    $allowed='frame model selectionRule selected location providerPresent source stage baseReplayStage baseReplayDraws bodyReplayStage bodyReplayDraws originalBodyRecheckExact accepted depthIndependent nativeComparisonNotAuthorized numericalExports rejectedValuesWithheld pointBound replayGLPassBound totalAdditionalGLPassBound noDuplicateProjectionReplay bodyModeIsolated originalHelperSourceUnchanged diagnosticOnly productionAccepted parityCertified'.Split(' ')
    if($projection.model -cin @('shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){
        $allowed+=@('bodyModePredicate','bodyObservesAllModes');Need $b 'bodyModePredicate' '0';Need $b 'bodyObservesAllModes' '1'
    }
    if($projection.model -cin @('shared-input-projection-v16','shared-input-projection-v17')){
        $allowed+=@('bodyComparisonEvaluated','bodyStorageExact','bodyOriginalColorExact','bodyPacketPlaneExactBits','bodyPacketComponentExactBits')
    }
    foreach($k in $b.Keys){Require ($k -cin $allowed) 'Body audit publishes bounded status only'}
    Need $b 'bodyModeIsolated' $(if($projection.model -cin @('shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){'0'}else{'1'})
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionBodyAudit(?!Summary)\w* v1 '}).Count -eq 0) 'No body audit numerical rows'
    foreach($k in @('selected','providerPresent','originalBodyRecheckExact','accepted')){Require ($b[$k] -cin @('0','1')) "Body boolean $k"}
    Need $b 'providerPresent' $projection.providerPresent
    $chosen=if($eligible.Count){$eligible[0]}elseif($discrepant.Count){$discrepant[0]}elseif($admitted.Count){$admitted[0]}else{$null}
    Need $b 'selected' $(if($null -ne $chosen){'1'}else{'0'})
    Need $b 'location' $(if($null -ne $chosen){$chosen.location}else{'0'})
    Need $b 'source' $(if($eligible.Count){'projection'}else{'replay-only'})
    $stages=@('not-started','input-rejected','original-replay-rejected','original-replay-changed','provider-exception',
        'bridge-packet-rejected','provider-unavailable','body-observer-unavailable','body-replay-rejected','body-replay-changed',
        'final-packet-rejected','body-audit-accepted')
    $postBody=@('matrix-unavailable','matrix-invalid','gl-execution-error','samples-invalid','reference-z-mismatch',
        'warped-z-mismatch','body-ndc-mismatch','final-packet-rejected','accepted')
    if($eligible.Count){$stages+=@($postBody);Need $b 'stage' $projection.glStage
        foreach($k in @('baseReplayStage','baseReplayDraws','bodyReplayStage','bodyReplayDraws')){Need $b $k $projection[$k]}
        Require ($b.stage -cne 'body-audit-accepted') 'Body-only status cannot admit projection'
    }
    Require ($b.stage -cin $stages) 'Known body audit stage'
    CheckBodyComparison $b $b.stage $projection.model
    if($eligible.Count -and $projection.model -cin @('shared-input-projection-v16','shared-input-projection-v17')){
        foreach($k in @('bodyComparisonEvaluated','bodyStorageExact','bodyOriginalColorExact','bodyPacketPlaneExactBits','bodyPacketComponentExactBits')){Need $b $k $projection[$k]}
    }
    foreach($prefix in @('base','body')){
        $stage=$b["${prefix}ReplayStage"]
        Require ($stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected','color-gl-error',
            'original-color-nonfinite','clone-color-nonfinite','stored-color-mismatch','packet-gl-error','packet-invalid','accepted')) 'Known body subcheck'
        $count=if($stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected')){'0'}
            elseif($stage -cin @('packet-gl-error','packet-invalid','accepted')){'6'}else{'1'}
        Need $b "${prefix}ReplayDraws" $count
    }
    if($b.selected -eq '0' -or $b.providerPresent -eq '0'){Need $b 'stage' 'not-started'}
    elseif($projection.submitted -eq '0' -and $projection.uncertain -eq '0'){Require ($b.stage -cne 'not-started') 'Selected body audit must report a stage'}
    if($b.stage -cin @('not-started','input-rejected','provider-exception','bridge-packet-rejected','provider-unavailable')){
        Need $b 'baseReplayStage' 'not-started';Need $b 'bodyReplayStage' 'not-started'
    }elseif($b.stage -ceq 'original-replay-rejected'){
        Require ($b.baseReplayStage -cnotin @('not-started','accepted')) 'Body audit failed base subcheck';Need $b 'bodyReplayStage' 'not-started'
    }else{
        Need $b 'baseReplayStage' 'accepted'
        if($b.stage -cin @('original-replay-changed','body-observer-unavailable')){Need $b 'bodyReplayStage' 'not-started'}
        elseif($b.stage -ceq 'body-replay-rejected'){Require ($b.bodyReplayStage -cnotin @('not-started','accepted')) 'Body audit failed body subcheck'}
        else{Need $b 'bodyReplayStage' 'accepted'}
    }
    $accepted=if(($eligible.Count -and $b.stage -cin $postBody) -or $b.stage -ceq 'body-audit-accepted'){'1'}else{'0'}
    Need $b 'accepted' $accepted;Need $b 'originalBodyRecheckExact' $accepted
    if($accepted -eq '1'){Need $b 'selected' '1';Need $b 'providerPresent' '1'
        Need $b 'baseReplayStage' 'accepted';Need $b 'bodyReplayStage' 'accepted'}
}
function CheckInstrumentation($lines,$projection){
    $s=One $lines 'NativeWaterOriginalWaveRefractionInstrumentationSummary v1 '
    $b=One $lines 'NativeWaterOriginalWaveRefractionBodyAuditSummary v1 '
    Need $s 'frame' $projection.frame;Need $s 'location' $b.location;Need $s 'model' $(if($projection.model -ceq 'shared-input-projection-v17'){'body-color-isolation-v6'}elseif($projection.model -cin @('shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16')){'body-color-isolation-v5'}elseif($projection.model -cin @('shared-input-projection-v12','shared-input-projection-v13')){'body-color-isolation-v4'}elseif($projection.model -ceq 'shared-input-projection-v11'){'body-color-isolation-v3'}elseif($projection.model -ceq 'shared-input-projection-v10'){'body-color-isolation-v2'}else{'body-color-isolation-v1'})
    Need $s 'trigger' 'body-stored-color-mismatch-only-v1';Need $s 'colorPassBound' '5';Need $s 'additionalProgramBound' '3'
    Need $s 'totalAdditionalGLPassBound' '16'
    foreach($k in @('requested','statusValid','sameOriginalCapture','baseRecheckBeforeAfter','modeZeroOnly','nativeComparisonNotAuthorized','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('numericalExports','productionAccepted','parityCertified')){Need $s $k '0'}
    $allowed='frame model location requested triggered statusValid complete interpretable controlCount draws trigger colorPassBound additionalProgramBound totalAdditionalGLPassBound sameOriginalCapture baseRecheckBeforeAfter modeZeroOnly numericalExports nativeComparisonNotAuthorized diagnosticOnly productionAccepted parityCertified'.Split(' ')
    foreach($k in $s.Keys){Require ($k -cin $allowed) 'Isolation summary is status only'}
    $trigger=($b.stage -ceq 'body-replay-rejected' -and $b.baseReplayStage -ceq 'accepted' -and
        $b.bodyReplayStage -ceq 'stored-color-mismatch' -and $b.bodyReplayDraws -ceq '1')
    Need $s 'triggered' $(if($trigger){'1'}else{'0'})
    $controls=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionInstrumentationControl v1 '})
    Require (@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionInstrumentation(?!Control|Summary)\w* v1 '}).Count -eq 0) 'No numerical isolation rows'
    Need $s 'controlCount' $(if($trigger){'5'}else{'0'})
    Require ($controls.Count -eq $(if($trigger){5}else{0})) 'Bounded five unique isolation controls'
    if(-not $trigger){foreach($k in @('complete','interpretable','draws')){Need $s $k '0'};return}
    $names=if($projection.model -ceq 'shared-input-projection-v17'){@('base-before','forward-calls','unconditional-copy-no-exports','unconditional-observed-no-exports','base-after')}elseif($projection.model -cin @('shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16')){@('base-before','forward-calls','hoisted-conditional-no-exports','conditional-forward-no-exports','base-after')}elseif($projection.model -cin @('shared-input-projection-v12','shared-input-projection-v13')){@('base-before','forward-calls','uniform-forward-no-exports','conditional-forward-no-exports','base-after')}elseif($projection.model -ceq 'shared-input-projection-v11'){@('base-before','forward-calls','constant-exports','conditional-forward-no-exports','base-after')}elseif($projection.model -ceq 'shared-input-projection-v10'){@('base-before','conditional-forward-exports','conditional-copy-exports','observed-no-exports','base-after')}else{@('base-before','unused-provider','forward-calls','constant-exports','base-after')};$draws=0;$c=@()
    for($i=0;$i -lt 5;++$i){$r=One $controls " control=$i "
        Need $r 'frame' $s.frame;Need $r 'location' $s.location;Need $r 'name' $names[$i];Need $r 'mode' '0'
        foreach($k in @('colorOnly','nativeComparisonNotAuthorized','diagnosticOnly')){Need $r $k '1'}
        foreach($k in @('numericalExports','productionAccepted','parityCertified')){Need $r $k '0'}
        $allowed='frame location control name cloneReady stage draws exactStoredRGBA mode colorOnly numericalExports nativeComparisonNotAuthorized diagnosticOnly productionAccepted parityCertified'.Split(' ')
        foreach($k in $r.Keys){Require ($k -cin $allowed) 'Isolation control is status only'}
        Require ($r.cloneReady -cin @('0','1')) 'Isolation readiness boolean'
        Require ($r.stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected','color-gl-error',
            'original-color-nonfinite','clone-color-nonfinite','stored-color-mismatch','accepted')) 'Known color-only subcheck'
        $draw=if($r.stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected')){'0'}else{'1'}
        Need $r 'draws' $draw;Need $r 'exactStoredRGBA' $(if($r.stage -ceq 'accepted'){'1'}else{'0'})
        if($r.cloneReady -eq '0'){Need $r 'stage' 'not-started'}
        $draws+=[int]$draw;$c+=,$r
    }
    Need $c[0] 'cloneReady' '1';Need $c[4] 'cloneReady' '1';Need $s 'draws' "$draws"
    Require (([int]$b.baseReplayDraws+[int]$b.bodyReplayDraws+$draws) -le 16) 'Total isolation plus replay draw bound'
    if($c[0].stage -cne 'accepted'){
        Require ($c[0].stage -cne 'not-started') 'Base-before must be attempted'
        Need $s 'complete' '0';Need $s 'interpretable' '0'
        for($i=1;$i -lt 5;++$i){Need $c[$i] 'stage' 'not-started';if($i -lt 4){Need $c[$i] 'cloneReady' '0'}}
        return
    }
    Need $s 'complete' '1';Require ($c[4].stage -cne 'not-started') 'Base-after must be attempted'
    $interpretable=$c[4].stage -ceq 'accepted'
    for($i=1;$i -lt 4;++$i){
        Require (($c[$i].cloneReady -eq '1') -eq ($c[$i].stage -cne 'not-started')) 'Variant readiness agrees with attempted color control'
        $interpretable=$interpretable -and $c[$i].cloneReady -eq '1' -and $c[$i].stage -cin @('accepted','stored-color-mismatch')
    }
    Need $s 'interpretable' $(if($interpretable){'1'}else{'0'})
}
function Check($lines){
    $s=One $lines 'NativeWaterOriginalWaveRefractionProjectionSummary v1 '
    Require ($s.model -cin @('shared-input-projection-v1','shared-input-projection-v2','shared-input-projection-v3','shared-input-projection-v4','shared-input-projection-v5','shared-input-projection-v6','shared-input-projection-v7','shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')) 'Known projection model'
    $audit=$s.model -cin @('shared-input-projection-v5','shared-input-projection-v6','shared-input-projection-v7','shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')
    $body=$s.model -cin @('shared-input-projection-v4','shared-input-projection-v5','shared-input-projection-v6','shared-input-projection-v7','shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')
    if($s.model -cin @('shared-input-projection-v6','shared-input-projection-v7','shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){
        Need $s 'bodyModeIsolated' $(if($s.model -cin @('shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){'0'}else{'1'});Need $s 'originalHelperSourceUnchanged' '1';Need $s 'bodyHelperCallBound' '2'
    }
    $broader=$s.model -cne 'shared-input-projection-v1'
    if($s.model -cin @('shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){Need $s 'bodyModePredicate' '0';Need $s 'bodyObservesAllModes' '1'}
    else{Require (-not $s.ContainsKey('bodyModePredicate') -and -not $s.ContainsKey('bodyObservesAllModes')) 'Legacy projection cannot claim unconditional observer'}
    if($broader){Need $s 'selectionRule' 'equal-depth-guard-or-z-difference-v2'}
    Need $s 'pointBound' '1';Need $s 'sampleCount' '3';Need $s 'additionalGLPassBound' $(if($body){'16'}else{'9'})
    Need $s 'noTextureSampling' $(if($body){'0'}else{'1'})
    if($body){foreach($k in @('glOwnSamplesOriginalBody','bodyObserverProgramBound','originalBodySceneDepthSampling','literalHelperNoTextureSampling')){Need $s $k '1'}}
    foreach($k in @('shaderContextNotEquivalent','unsupportedIsNotAgreement','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('productionAccepted','parityCertified')){Need $s $k '0'}
    foreach($k in @('selected','providerPresent','glValid','matrixBitEqual','nativeRetired','accepted','submitted','uncertain')){
        Require ($s.ContainsKey($k) -and $s[$k] -cin @('0','1')) "Boolean $k"}
    if($s.model -cin @('shared-input-projection-v3','shared-input-projection-v4','shared-input-projection-v5','shared-input-projection-v6','shared-input-projection-v7','shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){
        Need $s 'rejectedValuesWithheld' '1'
        Require ($s.ContainsKey('glStage') -and $s.glStage -cin @('not-started','input-rejected','original-replay-rejected',
            'original-replay-changed','matrix-unavailable','matrix-invalid','gl-execution-error','samples-invalid',
            'reference-z-mismatch','warped-z-mismatch','final-packet-rejected','accepted','provider-exception',
            'bridge-packet-rejected','provider-unavailable','body-observer-unavailable','body-replay-rejected',
            'body-replay-changed','body-ndc-mismatch')) 'Known bounded GL status'
        if($s.glValid -eq '1'){Need $s 'glStage' 'accepted'}else{Require ($s.glStage -cne 'accepted') 'Rejected GL cannot claim accepted status'}
        if($s.selected -eq '0' -or $s.providerPresent -eq '0'){Need $s 'glStage' 'not-started'}
        elseif($s.submitted -eq '0' -and $s.uncertain -eq '0'){Require ($s.glStage -cne 'not-started') 'Selected available retired work must report a stage'}
    }
    if($audit){
        foreach($prefix in @('base','body')){
            $stageKey="${prefix}ReplayStage";$drawKey="${prefix}ReplayDraws"
            Require ($s.ContainsKey($stageKey) -and $s.ContainsKey($drawKey)) 'Replay audit present'
            $stage=$s[$stageKey];$count=$s[$drawKey]
            Require ($stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected','color-gl-error',
                'original-color-nonfinite','clone-color-nonfinite','stored-color-mismatch','packet-gl-error','packet-invalid','accepted')) 'Known replay subcheck'
            $expected=if($stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected')){'0'}
                elseif($stage -cin @('packet-gl-error','packet-invalid','accepted')){'6'}else{'1'}
            Need $s $drawKey $expected
        }
        $early=$s.glStage -cin @('not-started','input-rejected','provider-exception','bridge-packet-rejected','provider-unavailable')
        if($early){foreach($prefix in @('base','body')){Need $s "${prefix}ReplayStage" 'not-started';Need $s "${prefix}ReplayDraws" '0'}}
        elseif($s.glStage -ceq 'original-replay-rejected'){
            Require ($s.baseReplayStage -cnotin @('not-started','accepted')) 'Failed base replay must report failed subcheck'
            Need $s 'bodyReplayStage' 'not-started'
        }else{
            Need $s 'baseReplayStage' 'accepted'
            if($s.glStage -cin @('original-replay-changed','body-observer-unavailable')){Need $s 'bodyReplayStage' 'not-started'}
            elseif($s.glStage -ceq 'body-replay-rejected'){Require ($s.bodyReplayStage -cnotin @('not-started','accepted')) 'Failed body replay must report failed subcheck'}
            else{Need $s 'bodyReplayStage' 'accepted'}
        }
    }
    $pair=One $lines 'NativeWaterOriginalWaveRefractionGLSummary v1 ';Need $pair 'frame' $s.frame
    CheckBodyComparison $s $(if($s.ContainsKey('glStage')){$s.glStage}else{''}) $s.model
    $eligible=@();$admitted=@();$discrepant=@()
    foreach($line in @($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionGLPoint v1 .* plane=3 '})){
        $p=Fields $line;$depth=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$($p.location) .* plane=2 "
        $g=Values $p.gl;$n=Values $p.original;$gd=Values $depth.gl;$nd=Values $depth.original
        $differentZ=(Bits @($gd[3])) -cne (Bits @($nd[3]))
        $admitted+=,$p
        if($g[3] -ne $n[3] -or $differentZ){$discrepant+=,$p}
        if(($g[3] -ne $n[3] -or ($broader -and $differentZ)) -and (Bits @($gd[2])) -ceq (Bits @($nd[2]))){$eligible+=,$p}
    }
    $eligible=@($eligible|Sort-Object {[int]$_.location})
    $admitted=@($admitted|Sort-Object {[int]$_.location});$discrepant=@($discrepant|Sort-Object {[int]$_.location})
    if($s.model -cin @('shared-input-projection-v7','shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){CheckBodyAudit $lines $s $eligible $admitted $discrepant}
    if($s.model -cin @('shared-input-projection-v8','shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){CheckInstrumentation $lines $s}
    if($s.model -cin @('shared-input-projection-v9','shared-input-projection-v10','shared-input-projection-v11','shared-input-projection-v12','shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){$null=CheckSharedDepth $lines $s}
    if($s.model -cin @('shared-input-projection-v13','shared-input-projection-v14','shared-input-projection-v15','shared-input-projection-v16','shared-input-projection-v17')){CheckDepthNeighborhood $lines $s}
    else{Require (@($lines|Where-Object{$_ -match 'DepthNeighborhood\w* v1 '}).Count -eq 0) 'No neighborhood rows under legacy projection models'}
    Need $s 'selected' ([string][int]($eligible.Count -gt 0))
    $matrices=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionProjectionMatrix v1 '})
    $points=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionProjectionPoint v1 '})
    if($eligible.Count){Need $s 'location' $eligible[0].location}else{Need $s 'location' '0'}
    if($s.accepted -eq '0'){
        Require ($matrices.Count -eq 0 -and $points.Count -eq 0) 'No partial projection packets on rejection'
        if($s.selected -eq '0' -or $s.providerPresent -eq '0'){
            foreach($k in @('glValid','matrixBitEqual','nativeRetired')){Need $s $k '0'};Need $s 'hr' '0x1'
        }
        Require ($s.glValid -eq '1' -or ($s.matrixBitEqual -eq '0' -and $s.nativeRetired -eq '0')) 'No native work after failed GL gate'
        Require ($s.matrixBitEqual -eq '1' -or $s.nativeRetired -eq '0') 'No native work after failed matrix gate'
        return $s
    }
    foreach($k in @('selected','providerPresent','glValid','matrixBitEqual','nativeRetired')){Need $s $k '1'}
    foreach($k in @('submitted','uncertain')){Need $s $k '0'};Need $s 'hr' '0x0'
    Need $pair 'nativeInterpretable' '1';Need $pair 'providerPresent' '1'
    Require ($matrices.Count -eq 4 -and $points.Count -eq 3) 'Complete bounded matrix/sample packets'
    $source=$eligible[0];$location=$source.location;$pixel=$source.pixel
    $ref=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$location .* plane=0 "
    $uv=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$location .* plane=1 "
    $depth=One $lines "NativeWaterOriginalWaveRefractionGLPoint v1 .* location=$location .* plane=2 "
    foreach($r in @($ref,$uv,$depth,$source)){
        Need $r 'frame' $s.frame;Need $r 'pixel' $pixel
        foreach($k in @('exactStoredRGBA','sameProductionAfter','sameCapture','nativeObserverControls')){Need $r $k '1'}}
    $gr=Values $ref.gl;$gu=Values $uv.gl;$nu=Values $uv.original;$gd=Values $depth.gl;$nd=Values $depth.original
    $inputs=@(@($gr[0],$gr[1],$gd[0],1),@($gu[0],$gu[1],$gd[2],1),@($nu[0],$nu[1],$nd[2],1))
    for($row=0;$row -lt 4;++$row){$r=One $matrices " row=$row "
        Need $r 'frame' $s.frame;Need $r 'location' $location;Need $r 'pixel' $pixel;Need $r 'layout' 'row-major'
        Need $r 'source' 'active-original-gl-inverse-projection';Need $r 'matrixBitEqual' '1';Need $r 'diagnosticOnly' '1'
        Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0';$null=Values $r.values}
    for($sample=0;$sample -lt 3;++$sample){$r=One $points " sample=$sample "
        Need $r 'frame' $s.frame;Need $r 'location' $location;Need $r 'pixel' $pixel
        foreach($k in @('sameCapture','matrixBitEqual','originalGLRecheckExact','glOwnReturnedZExact','nativeOwnReturnedZExact','retired','shaderContextNotEquivalent','diagnosticOnly')){Need $r $k '1'}
        Need $r 'noTextureSampling' $(if($body -and $sample -lt 2){'0'}else{'1'})
        if($body){Need $r 'glSampleSource' $(if($sample -lt 2){'original-body'}else{'literal-helper'});
            Need $r 'originalBodyRecheckExact' '1';Need $r 'nativeLiteralNoTextureSampling' '1'}
        Need $r 'productionAccepted' '0';Need $r 'parityCertified' '0'
        $input=Values $r.input;$g=Values $r.gl;$n=Values $r.native
        Require ((Bits $input) -ceq (Bits $inputs[$sample])) 'Exact shared-input roles'
        Require ($g[0] -ge -1 -and $g[0] -le 1 -and $n[0] -ge -1 -and $n[0] -le 1 -and $g[2] -ne 0 -and $n[2] -ne 0) 'Valid Z/W outputs'
        Require ((Bits @($g[0])) -ceq (Bits @($n[0]))) 'Identical shared NDC-Z'
        $expectedNdc=[single]([single](2*$input[2])-1)
        Require ((Bits @($g[0])) -ceq (Bits @($expectedNdc))) 'NDC-Z derived from exact shared depth'
        if($sample -eq 0){Require ((Bits @($g[3])) -ceq (Bits @($gd[1]))) 'Exact GL reference Z'}
        if($sample -eq 1){Require ((Bits @($g[3])) -ceq (Bits @($gd[3]))) 'Exact GL own warped Z'}
        if($sample -eq 2){Require ((Bits @($n[3])) -ceq (Bits @($nd[3]))) 'Exact native own warped Z'}
    }
    return $s
}
# Synthetic protocol fixture built from the archived point's inputs, NOT a new
# capture or GPU result. Matrix and literal samples below are parser scaffolding.
$base=@(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_gl_paired_live_frame29658.log'))
$rows=@($base);$ref=One $base 'GLPoint v1 .* location=0 .* plane=0 ';$uv=One $base 'GLPoint v1 .* location=0 .* plane=1 '
$depth=One $base 'GLPoint v1 .* location=0 .* plane=2 ';$gr=Values $ref.gl;$gu=Values $uv.gl;$nu=Values $uv.original;$gd=Values $depth.gl;$nd=Values $depth.original
$inputs=@(@($gr[0],$gr[1],$gd[0],1),@($gu[0],$gu[1],$gd[2],1),@($nu[0],$nu[1],$nd[2],1))
for($row=0;$row -lt 4;++$row){$v=@(0,0,0,0);$v[$row]=1
    $rows+="NativeWaterOriginalWaveRefractionProjectionMatrix v1 frame=29658 location=0 pixel=903,1473 row=$row values=$($v -join ',') layout=row-major source=active-original-gl-inverse-projection matrixBitEqual=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "}
for($sample=0;$sample -lt 3;++$sample){$glZ=if($sample -eq 0){$gd[1]}else{$gd[3]};$nativeZ=if($sample -eq 0){$nd[1]}else{$nd[3]}
    $ndc=[single]([single](2*$inputs[$sample][2])-1)
    $i=($inputs[$sample]|ForEach-Object{([single]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}) -join ','
    $g=(@($ndc,$glZ,1,$glZ)|ForEach-Object{([single]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}) -join ','
    $n=(@($ndc,$nativeZ,1,$nativeZ)|ForEach-Object{([single]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}) -join ','
    $rows+="NativeWaterOriginalWaveRefractionProjectionPoint v1 frame=29658 location=0 pixel=903,1473 sample=$sample input=$i gl=$g native=$n sameCapture=1 matrixBitEqual=1 originalGLRecheckExact=1 glOwnReturnedZExact=1 nativeOwnReturnedZExact=1 retired=1 noTextureSampling=1 shaderContextNotEquivalent=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "}
$summary='NativeWaterOriginalWaveRefractionProjectionSummary v1 frame=29658 model=shared-input-projection-v1 selected=1 location=0 providerPresent=1 glValid=1 matrixBitEqual=1 nativeRetired=1 accepted=1 hr=0x0 submitted=0 uncertain=0 pointBound=1 sampleCount=3 additionalGLPassBound=9 noTextureSampling=1 shaderContextNotEquivalent=1 unsupportedIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 '
$rows+=$summary;$null=Check $rows;$negatives=0;$text=$rows -join "`n"
foreach($pair in @(@('pointBound=1','pointBound=2'),@('sampleCount=3','sampleCount=4'),@('additionalGLPassBound=9','additionalGLPassBound=10'),
    @('originalGLRecheckExact=1','originalGLRecheckExact=0'),@('glOwnReturnedZExact=1','glOwnReturnedZExact=0'),@('nativeOwnReturnedZExact=1','nativeOwnReturnedZExact=0'),
    @('matrixBitEqual=1','matrixBitEqual=0'),@('nativeRetired=1','nativeRetired=0'),@('shaderContextNotEquivalent=1','shaderContextNotEquivalent=0'),
    @('noTextureSampling=1','noTextureSampling=0'),@('submitted=0','submitted=1'),@('uncertain=0','uncertain=1'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),@('layout=row-major','layout=column-major'),
    @('values=1,0,0,0','values=NaN,0,0,0'),@('selected=1','selected=0'),@('location=0','location=1'),@('sample=2','sample=1'),
    @('exactStoredRGBA=1','exactStoredRGBA=0'),@('sameProductionAfter=1','sameProductionAfter=0'))){
    $bad=$text.Replace($pair[0],$pair[1]);Require ($bad -cne $text) 'Mutation changes fixture';$failed=$false
    try{$null=Check ($bad -split "`n")}catch{$failed=$true};Require $failed "Reject $($pair[0])";++$negatives}
foreach($pattern in @('ProjectionSummary v1 ','ProjectionPoint v1 .* sample=1 ','ProjectionMatrix v1 .* row=2 ')){
    foreach($duplicate in @($false,$true)){$bad=if($duplicate){@($rows)+@($rows|Where-Object{$_ -match $pattern})}else{@($rows|Where-Object{$_ -notmatch $pattern})}
        $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Reject missing/duplicate control';++$negatives}}
$rejected=@($base)+@($summary.Replace('accepted=1','accepted=0'));$null=Check $rejected
foreach($gate in @('provider','gl','matrix')){
    $s=$summary.Replace('accepted=1','accepted=0').Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1')
    if($gate -in @('provider','gl')){$s=$s.Replace('glValid=1','glValid=0')}
    $s=$s.Replace('matrixBitEqual=1','matrixBitEqual=0')
    if($gate -eq 'provider'){$s=$s.Replace('providerPresent=1','providerPresent=0')}
    $null=Check (@($base)+@($s))
}
foreach($mutation in @('input','gl-own-z','native-own-z','zero-w','nan','ndc')){
    $bad=@($rows|ForEach-Object{
        if($_ -match 'ProjectionPoint v1 .* sample=1 '){
            $r=Fields $_;$g=Values $r.gl;$n=Values $r.native;$i=Values $r.input
            switch($mutation){
                'input' {$i[0]=[single]($i[0]+.01);$_.Replace('input='+$r.input,'input='+($i -join ','))}
                'gl-own-z' {$g[3]=[single]($g[3]+.01);$_.Replace('gl='+$r.gl,'gl='+($g -join ','))}
                'zero-w' {$g[2]=0;$_.Replace('gl='+$r.gl,'gl='+($g -join ','))}
                'nan' {$_.Replace('gl='+$r.gl,'gl=NaN,0,1,0')}
                'ndc' {$g[0]=0;$n[0]=0;$_.Replace('gl='+$r.gl,'gl='+($g -join ',')).Replace('native='+$r.native,'native='+($n -join ','))}
                default {$_}
            }
        }elseif($mutation -eq 'native-own-z' -and $_ -match 'ProjectionPoint v1 .* sample=2 '){
            $r=Fields $_;$n=Values $r.native;$n[3]=[single]($n[3]+.01);$_.Replace('native='+$r.native,'native='+($n -join ','))
        }else{$_}
    })
    $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Reject changed numeric literal/control';++$negatives
}
$bad=@($rows|ForEach-Object{if($_ -match 'ProjectionSummary v1 '){$_.Replace('accepted=1','accepted=0')}else{$_}})
$failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Reject publication after failed context gate';++$negatives
# Version2 selection controls: still synthetic protocol scaffolding, not GPU
# samples. Historical v1 retains its original guard-only interpretation.
$v2=@($rows|ForEach-Object{$_.Replace('model=shared-input-projection-v1',
    'model=shared-input-projection-v2 selectionRule=equal-depth-guard-or-z-difference-v2')})
$null=Check $v2
$sameGuard=@($v2|ForEach-Object{
    if($_ -match 'GLPoint v1 .* location=0 .* plane=3 '){
        $f=Fields $_;$g=Values $f.gl;$n=Values $f.original;$g[3]=$n[3]
        $value=($g|ForEach-Object{([single]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}) -join ','
        $_.Replace('gl='+$f.gl,'gl='+$value)
    }else{$_}
})
$null=Check $sameGuard
$failed=$false;try{$null=Check @($sameGuard|ForEach-Object{$_.Replace(
    'model=shared-input-projection-v2 selectionRule=equal-depth-guard-or-z-difference-v2','model=shared-input-projection-v1')})}catch{$failed=$true}
Require $failed 'Historical guard-only model cannot admit same-guard witness';++$negatives
# Actual old frame19034 supplies ONLY eligibility inputs. No new results are
# invented: v2 must select location2, then report unavailable provider and no rows.
$historic=@(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_projection_live_frame19034.log')|
    Where-Object{$_ -notmatch 'Projection(?:Summary|Point|Matrix) v1 '})
$noProvider='NativeWaterOriginalWaveRefractionProjectionSummary v1 frame=19034 model=shared-input-projection-v2 selectionRule=equal-depth-guard-or-z-difference-v2 selected=1 location=2 providerPresent=0 glValid=0 matrixBitEqual=0 nativeRetired=0 accepted=0 hr=0x1 submitted=0 uncertain=0 pointBound=1 sampleCount=3 additionalGLPassBound=9 noTextureSampling=1 shaderContextNotEquivalent=1 unsupportedIsNotAgreement=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 '
$null=Check (@($historic)+@($noProvider))
$noEligible=@($historic|ForEach-Object{
    if($_ -match 'GLPoint v1 .* plane=2 '){
        $f=Fields $_;$g=Values $f.gl;$n=Values $f.original;$g[3]=$n[3]
        $value=($g|ForEach-Object{([single]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}) -join ','
        $_.Replace('gl='+$f.gl,'gl='+$value)
    }else{$_}
})
$null=Check (@($noEligible)+@($noProvider.Replace('selected=1 location=2','selected=0 location=0')))
foreach($wrong in @('location=0','location=3','location=9')){
    $failed=$false;try{$null=Check (@($historic)+@($noProvider.Replace('location=2',$wrong)))}catch{$failed=$true}
    Require $failed 'Select first eligible original point, not failed/color/model-selected point';++$negatives
}
$bad=@($sameGuard|ForEach-Object{$_.Replace('selectionRule=equal-depth-guard-or-z-difference-v2','selectionRule=relaxed')})
$failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Exact v2 selection rule';++$negatives
$v3=@($v2|ForEach-Object{$_.Replace('model=shared-input-projection-v2',
    'model=shared-input-projection-v3 glStage=accepted rejectedValuesWithheld=1')})
$null=Check $v3
$statusPositive=0
foreach($stage in @('input-rejected','original-replay-rejected','original-replay-changed','matrix-unavailable','matrix-invalid',
    'gl-execution-error','samples-invalid','reference-z-mismatch','warped-z-mismatch','final-packet-rejected',
    'provider-exception','bridge-packet-rejected','provider-unavailable')){
    $s=$summary.Replace('model=shared-input-projection-v1',
        "model=shared-input-projection-v3 selectionRule=equal-depth-guard-or-z-difference-v2 glStage=$stage rejectedValuesWithheld=1").
        Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').Replace('matrixBitEqual=1','matrixBitEqual=0').
        Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1')
    $null=Check (@($base)+@($s));++$statusPositive
}
$null=Check (@($noEligible)+@($noProvider.Replace('selected=1 location=2','selected=0 location=0').
    Replace('model=shared-input-projection-v2','model=shared-input-projection-v3 glStage=not-started rejectedValuesWithheld=1')))
foreach($pair in @(@('glStage=accepted','glStage=reference-z-mismatch'),@('glStage=accepted','glStage=not-started'),
    @('glStage=accepted','glStage=unknown'),@('rejectedValuesWithheld=1','rejectedValuesWithheld=0'))){
    $bad=($v3 -join "`n").Replace($pair[0],$pair[1]);$failed=$false
    try{$null=Check ($bad -split "`n")}catch{$failed=$true};Require $failed 'Status cannot waive acceptance';++$negatives
}
$bad=$s.Replace('glStage=provider-unavailable','glStage=accepted');$failed=$false
try{$null=Check (@($base)+@($bad))}catch{$failed=$true};Require $failed 'Failed GL cannot report accepted';++$negatives
$v4=@($v3|ForEach-Object{
    if($_ -match 'ProjectionSummary v1 '){$_.Replace('model=shared-input-projection-v3','model=shared-input-projection-v4').
        Replace('additionalGLPassBound=9','additionalGLPassBound=16').Replace('noTextureSampling=1',
        'noTextureSampling=0 glOwnSamplesOriginalBody=1 bodyObserverProgramBound=1 originalBodySceneDepthSampling=1 literalHelperNoTextureSampling=1')}
    elseif($_ -match 'ProjectionPoint v1 '){$f=Fields $_;$source=if([int]$f.sample -lt 2){'original-body'}else{'literal-helper'}
        $_.Replace('noTextureSampling=1',"noTextureSampling=$([int]([int]$f.sample -eq 2)) glSampleSource=$source originalBodyRecheckExact=1 nativeLiteralNoTextureSampling=1")}
    else{$_}
})
$null=Check $v4
foreach($pair in @(@('additionalGLPassBound=16','additionalGLPassBound=17'),@('originalBodyRecheckExact=1','originalBodyRecheckExact=0'),
    @('glSampleSource=original-body','glSampleSource=literal-helper'),@('bodyObserverProgramBound=1','bodyObserverProgramBound=2'),
    @('originalBodySceneDepthSampling=1','originalBodySceneDepthSampling=0'),@('nativeLiteralNoTextureSampling=1','nativeLiteralNoTextureSampling=0'))){
    $bad=($v4 -join "`n").Replace($pair[0],$pair[1]);$failed=$false
    try{$null=Check ($bad -split "`n")}catch{$failed=$true};Require $failed 'Exact original-body provenance and bounds';++$negatives
}
foreach($stage in @('body-observer-unavailable','body-replay-rejected','body-replay-changed','body-ndc-mismatch')){
    $s=@($v4|Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('glStage=accepted',"glStage=$stage").
        Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').Replace('matrixBitEqual=1','matrixBitEqual=0').
        Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1')
    $null=Check (@($base)+@($s))
}
$v5=@($v4|ForEach-Object{$_.Replace('model=shared-input-projection-v4',
    'model=shared-input-projection-v5 baseReplayStage=accepted baseReplayDraws=6 bodyReplayStage=accepted bodyReplayDraws=6')})
$null=Check $v5
$auditPositive=1
foreach($stage in @('state-rejected','scissor-rejected','buffer-rejected','color-gl-error','original-color-nonfinite',
    'clone-color-nonfinite','stored-color-mismatch','packet-gl-error','packet-invalid')){
    $count=if($stage -cin @('state-rejected','scissor-rejected','buffer-rejected')){0}elseif($stage -cin @('packet-gl-error','packet-invalid')){6}else{1}
    foreach($prefix in @('base','body')){
        $s=@($v5|Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('glStage=accepted',
            $(if($prefix -eq 'base'){'glStage=original-replay-rejected'}else{'glStage=body-replay-rejected'})).
            Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').Replace('matrixBitEqual=1','matrixBitEqual=0').
            Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1').
            Replace("${prefix}ReplayStage=accepted ${prefix}ReplayDraws=6","${prefix}ReplayStage=$stage ${prefix}ReplayDraws=$count")
        if($prefix -eq 'base'){$s=$s.Replace('bodyReplayStage=accepted bodyReplayDraws=6','bodyReplayStage=not-started bodyReplayDraws=0')}
        $null=Check (@($base)+@($s));++$auditPositive
        foreach($bad in @($s.Replace("${prefix}ReplayDraws=$count","${prefix}ReplayDraws=7"),
            $s.Replace("${prefix}ReplayStage=$stage","${prefix}ReplayStage=accepted"))){
            $failed=$false;try{$null=Check (@($base)+@($bad))}catch{$failed=$true};Require $failed 'Audit cannot claim impossible count or accepted failed subcheck';++$negatives
        }
    }
}
foreach($pair in @(@('bodyReplayStage=accepted','bodyReplayStage=unknown'),@('baseReplayDraws=6','baseReplayDraws=5'),
    @('bodyReplayDraws=6','bodyReplayDraws=0'),@('bodyReplayStage=accepted bodyReplayDraws=6',''),
    @('baseReplayStage=accepted baseReplayDraws=6',''))){
    $failed=$false;try{$null=Check (($v5 -join "`n").Replace($pair[0],$pair[1]) -split "`n")}catch{$failed=$true}
    Require $failed 'Accepted v5 requires complete valid audits';++$negatives
}
foreach($stage in @('input-rejected','provider-exception','bridge-packet-rejected','provider-unavailable',
    'original-replay-changed','body-observer-unavailable','body-replay-changed','body-ndc-mismatch',
    'matrix-unavailable','matrix-invalid','gl-execution-error','samples-invalid','reference-z-mismatch',
    'warped-z-mismatch','final-packet-rejected')){
    $s=@($v5|Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('glStage=accepted',"glStage=$stage").
        Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').Replace('matrixBitEqual=1','matrixBitEqual=0').
        Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1')
    if($stage -cin @('input-rejected','provider-exception','bridge-packet-rejected','provider-unavailable')){
        $s=$s.Replace('baseReplayStage=accepted baseReplayDraws=6','baseReplayStage=not-started baseReplayDraws=0')
    }
    if($stage -cin @('input-rejected','provider-exception','bridge-packet-rejected','provider-unavailable','original-replay-changed','body-observer-unavailable')){
        $s=$s.Replace('bodyReplayStage=accepted bodyReplayDraws=6','bodyReplayStage=not-started bodyReplayDraws=0')
    }
    $null=Check (@($base)+@($s));++$auditPositive
    $point=@($v5|Where-Object{$_ -match 'ProjectionPoint v1 '})[0]
    $failed=$false;try{$null=Check (@($base)+@($s,$point))}catch{$failed=$true}
    Require $failed 'Status metadata cannot publish rejected numerical samples';++$negatives
}
$s=@($v5|Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('selected=1','selected=0').
    Replace('glStage=accepted','glStage=not-started').Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').
    Replace('matrixBitEqual=1','matrixBitEqual=0').Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1').
    Replace('baseReplayStage=accepted baseReplayDraws=6','baseReplayStage=not-started baseReplayDraws=0').
    Replace('bodyReplayStage=accepted bodyReplayDraws=6','bodyReplayStage=not-started bodyReplayDraws=0')
$s=$s.Replace('frame=29658','frame=19034')
$null=Check (@($noEligible)+@($s));++$auditPositive
$v6=@($v5|ForEach-Object{$_.Replace('model=shared-input-projection-v5',
    'model=shared-input-projection-v6 bodyModeIsolated=1 originalHelperSourceUnchanged=1 bodyHelperCallBound=2')})
$null=Check $v6;++$auditPositive
foreach($pair in @(@('bodyModeIsolated=1','bodyModeIsolated=0'),@('originalHelperSourceUnchanged=1','originalHelperSourceUnchanged=0'),
    @('bodyHelperCallBound=2','bodyHelperCallBound=3'),@('bodyModeIsolated=1',''),@('bodyReplayStage=accepted','bodyReplayStage=unknown'))){
    $failed=$false;try{$null=Check (($v6 -join "`n").Replace($pair[0],$pair[1]) -split "`n")}catch{$failed=$true}
    Require $failed 'Mode isolation cannot waive original replay admission';++$negatives
}
$s=@($v6|Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('glStage=accepted','glStage=body-replay-rejected').
    Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').Replace('matrixBitEqual=1','matrixBitEqual=0').
    Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1').
    Replace('bodyReplayStage=accepted bodyReplayDraws=6','bodyReplayStage=stored-color-mismatch bodyReplayDraws=1')
$null=Check (@($base)+@($s));++$auditPositive
function BodyRow($s,[string]$source,[string]$location,[string]$stage,[string]$baseStage,[string]$baseDraws,[string]$bodyStage,[string]$bodyDraws,[string]$accepted,[string]$selected='1'){
    return "NativeWaterOriginalWaveRefractionBodyAuditSummary v1 frame=$($s.frame) model=original-body-color-packet-v1 selectionRule=projection-else-first-discrepancy-or-first-admitted-v1 selected=$selected location=$location providerPresent=$($s.providerPresent) source=$source stage=$stage baseReplayStage=$baseStage baseReplayDraws=$baseDraws bodyReplayStage=$bodyStage bodyReplayDraws=$bodyDraws originalBodyRecheckExact=$accepted accepted=$accepted depthIndependent=1 nativeComparisonNotAuthorized=1 numericalExports=0 rejectedValuesWithheld=1 pointBound=1 replayGLPassBound=12 totalAdditionalGLPassBound=16 noDuplicateProjectionReplay=1 bodyModeIsolated=1 originalHelperSourceUnchanged=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
}
$v7=@($v6|ForEach-Object{$_.Replace('model=shared-input-projection-v6','model=shared-input-projection-v7')})
$v7s=One $v7 'ProjectionSummary v1 '
$v7body=BodyRow $v7s 'projection' '0' 'accepted' 'accepted' '6' 'accepted' '6' '1'
$v7+=$v7body;$null=Check $v7;++$auditPositive
# Historical GL input packets only. Independent audit results below are synthetic,
# NOT a new capture or a successful live v7 clone replay.
$fallbackInput=@(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_projection_v6_live_frame32828.log')|
    Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionGL(?:Point|Summary|Rejected) v1 '})
$fallbackSummary=@(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_projection_v6_live_frame32828.log')|
    Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('model=shared-input-projection-v6','model=shared-input-projection-v7')
$fallbackFields=Fields $fallbackSummary
$fallbackBody=BodyRow $fallbackFields 'replay-only' '0' 'body-audit-accepted' 'accepted' '6' 'accepted' '6' '1'
$fallback=@($fallbackInput)+@($fallbackSummary,$fallbackBody);$null=Check $fallback;++$auditPositive
foreach($stage in @('reference-z-mismatch','warped-z-mismatch','matrix-unavailable','samples-invalid','body-ndc-mismatch')){
    $s=@($v7|Where-Object{$_ -match 'ProjectionSummary v1 '})[0].Replace('glStage=accepted',"glStage=$stage").
        Replace('accepted=1','accepted=0').Replace('glValid=1','glValid=0').Replace('matrixBitEqual=1','matrixBitEqual=0').
        Replace('nativeRetired=1','nativeRetired=0').Replace('hr=0x0','hr=0x1')
    $null=Check (@($base)+@($s,$v7body.Replace('stage=accepted',"stage=$stage")));++$auditPositive
}
foreach($stage in @('clone-color-nonfinite','stored-color-mismatch','packet-invalid','packet-gl-error')){
    $count=if($stage -cin @('packet-invalid','packet-gl-error')){'6'}else{'1'}
    $body=BodyRow $fallbackFields 'replay-only' '0' 'body-replay-rejected' 'accepted' '6' $stage $count '0'
    $null=Check (@($fallbackInput)+@($fallbackSummary,$body));++$auditPositive
}
$allMatch=@($fallbackInput|ForEach-Object{
    if($_ -match 'GLPoint v1 .* plane=[23] '){$f=Fields $_;[regex]::Replace($_,' original=\S+'," original=$($f.gl)")}
    else{$_}
})
$null=Check (@($allMatch)+@($fallbackSummary,$fallbackBody));++$auditPositive
$secondDiscrepancy=@($allMatch|ForEach-Object{
    if($_ -match 'GLPoint v1 .* location=2 .* plane=2 '){$f=Fields $_;$v=Values $f.original;$v[2]=.5;$v[3]-=.125
        $v=($v|ForEach-Object{([single]$_).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}) -join ','
        [regex]::Replace($_,' original=\S+'," original=$v")}
    else{$_}
})
$secondBody=$fallbackBody.Replace('location=0','location=2')
$null=Check (@($secondDiscrepancy)+@($fallbackSummary,$secondBody));++$auditPositive
$emptyBody=BodyRow $fallbackFields 'replay-only' '0' 'not-started' 'not-started' '0' 'not-started' '0' '0' '0'
$emptyInput=@($fallbackInput|Where-Object{$_ -match 'GLSummary v1 '})
$null=Check (@($emptyInput)+@($fallbackSummary,$emptyBody));++$auditPositive
foreach($pair in @(@('location=0','location=1'),@('source=replay-only','source=projection'),@('depthIndependent=1','depthIndependent=0'),
    @('nativeComparisonNotAuthorized=1','nativeComparisonNotAuthorized=0'),@('numericalExports=0','numericalExports=1'),
    @('replayGLPassBound=12','replayGLPassBound=13'),@('totalAdditionalGLPassBound=16','totalAdditionalGLPassBound=17'),
    @('noDuplicateProjectionReplay=1','noDuplicateProjectionReplay=0'),@('baseReplayDraws=6','baseReplayDraws=5'),
    @('bodyReplayStage=accepted','bodyReplayStage=stored-color-mismatch'),@('bodyReplayDraws=6','bodyReplayDraws=1'),
    @('stage=body-audit-accepted','stage=accepted'),@('originalBodyRecheckExact=1','originalBodyRecheckExact=0'),
    @('accepted=1','accepted=0'),@('selected=1','selected=0'),@('bodyModeIsolated=1','bodyModeIsolated=0'),
    @('originalHelperSourceUnchanged=1','originalHelperSourceUnchanged=0'),@('frame=32828','frame=32829'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),@('diagnosticOnly=1','diagnosticOnly=0'))){
    $bad=$fallbackBody.Replace($pair[0],$pair[1]);$failed=$false
    try{$null=Check (@($fallbackInput)+@($fallbackSummary,$bad))}catch{$failed=$true}
    Require $failed 'Independent body status cannot waive strict gates or selection';++$negatives
}
$badFixtures=@()
$badFixtures+=,(@($fallbackInput)+@($fallbackSummary))
$badFixtures+=,(@($fallback)+@($fallbackBody))
$badFixtures+=,(@($fallback)+@('NativeWaterOriginalWaveRefractionBodyAuditPoint v1 frame=32828 values=1,2,3,4'))
$badFixtures+=,(@($fallbackInput)+@($fallbackSummary,($fallbackBody+' samples=1,2,3,4 ')))
$badFixtures+=,(@($secondDiscrepancy)+@($fallbackSummary,$fallbackBody))
$badFixtures+=,(@($v7|ForEach-Object{$_.Replace('glStage=accepted','glStage=body-audit-accepted')}))
foreach($bad in $badFixtures){
    $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Reject missing duplicate numeric or misselected body audit';++$negatives
}
function IsolationSummary($s,[string]$triggered,[string]$complete,[string]$interpretable,[string]$draws){
    $count=if($triggered -eq '1'){'5'}else{'0'}
    return "NativeWaterOriginalWaveRefractionInstrumentationSummary v1 frame=$($s.frame) model=body-color-isolation-v1 location=$($s.location) requested=1 triggered=$triggered statusValid=1 complete=$complete interpretable=$interpretable controlCount=$count draws=$draws trigger=body-stored-color-mismatch-only-v1 colorPassBound=5 additionalProgramBound=3 totalAdditionalGLPassBound=16 sameOriginalCapture=1 baseRecheckBeforeAfter=1 modeZeroOnly=1 numericalExports=0 nativeComparisonNotAuthorized=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
}
function IsolationControl($s,[int]$index,[string]$stage='accepted',[string]$ready='1'){
    $names=@('base-before','unused-provider','forward-calls','constant-exports','base-after')
    $draw=if($stage -cin @('not-started','state-rejected','scissor-rejected','buffer-rejected')){'0'}else{'1'}
    $exact=if($stage -ceq 'accepted'){'1'}else{'0'}
    return "NativeWaterOriginalWaveRefractionInstrumentationControl v1 frame=$($s.frame) location=$($s.location) control=$index name=$($names[$index]) cloneReady=$ready stage=$stage draws=$draw exactStoredRGBA=$exact mode=0 colorOnly=1 numericalExports=0 nativeComparisonNotAuthorized=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
}
$v8=@($v7|ForEach-Object{$_.Replace('shared-input-projection-v7','shared-input-projection-v8')})
$v8b=One $v8 'BodyAuditSummary v1 ';$v8+=IsolationSummary $v8b '0' '0' '0' '0'
$null=Check $v8;++$auditPositive
# v7 capture supplies the failure context ONLY. All v8 isolation controls are
# synthetic protocol fixtures, not measured v8 viewer results.
$v8context=@(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_projection_v7_live_frame253384.log')|
    ForEach-Object{$_.Replace('shared-input-projection-v7','shared-input-projection-v8')})
$v8b=One $v8context 'BodyAuditSummary v1 '
$isolationSummary=IsolationSummary $v8b '1' '1' '1' '5'
$isolationControls=@(0..4|ForEach-Object{IsolationControl $v8b $_})
$v8failed=@($v8context)+@($isolationSummary)+@($isolationControls);$null=Check $v8failed;++$auditPositive
foreach($index in 1..3){$changed=@($isolationControls);$changed[$index]=IsolationControl $v8b $index 'stored-color-mismatch'
    $null=Check (@($v8context)+@($isolationSummary)+@($changed));++$auditPositive}
foreach($index in 1..3){$changed=@($isolationControls);$changed[$index]=IsolationControl $v8b $index 'not-started' '0'
    $s=IsolationSummary $v8b '1' '1' '0' '4'
    $null=Check (@($v8context)+@($s)+@($changed));++$auditPositive}
foreach($stage in @('color-gl-error','clone-color-nonfinite','original-color-nonfinite')){
    $changed=@($isolationControls);$changed[2]=IsolationControl $v8b 2 $stage
    $s=IsolationSummary $v8b '1' '1' '0' '5'
    $null=Check (@($v8context)+@($s)+@($changed));++$auditPositive
}
$changed=@($isolationControls);$changed[4]=IsolationControl $v8b 4 'stored-color-mismatch'
$s=IsolationSummary $v8b '1' '1' '0' '5'
$null=Check (@($v8context)+@($s)+@($changed));++$auditPositive
$changed=@(IsolationControl $v8b 0 'clone-color-nonfinite')
$changed+=@(1..3|ForEach-Object{IsolationControl $v8b $_ 'not-started' '0'})
$changed+=IsolationControl $v8b 4 'not-started'
$s=IsolationSummary $v8b '1' '0' '0' '1'
$null=Check (@($v8context)+@($s)+@($changed));++$auditPositive
foreach($pair in @(@('triggered=1','triggered=0'),@('statusValid=1','statusValid=0'),@('complete=1','complete=0'),
    @('interpretable=1','interpretable=0'),@('controlCount=5','controlCount=6'),@('draws=5','draws=6'),
    @('colorPassBound=5','colorPassBound=6'),@('additionalProgramBound=3','additionalProgramBound=4'),
    @('totalAdditionalGLPassBound=16','totalAdditionalGLPassBound=17'),@('sameOriginalCapture=1','sameOriginalCapture=0'),
    @('baseRecheckBeforeAfter=1','baseRecheckBeforeAfter=0'),@('modeZeroOnly=1','modeZeroOnly=0'),
    @('numericalExports=0','numericalExports=1'),@('nativeComparisonNotAuthorized=1','nativeComparisonNotAuthorized=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'),@('location=0','location=1'),
    @('frame=253384','frame=253385'),@('trigger=body-stored-color-mismatch-only-v1','trigger=always'))){
    $failed=$false;try{$null=Check (@($v8context)+@($isolationSummary.Replace($pair[0],$pair[1]))+@($isolationControls))}catch{$failed=$true}
    Require $failed 'Isolation provenance and bounds cannot change';++$negatives
}
foreach($pair in @(@('mode=0','mode=20'),@('colorOnly=1','colorOnly=0'),@('draws=1','draws=6'),
    @('exactStoredRGBA=1','exactStoredRGBA=0'),@('cloneReady=1','cloneReady=0'),@('stage=accepted','stage=packet-invalid'),
    @('stage=accepted','stage=stored-color-mismatch'),@('name=unused-provider','name=forward-calls'),
    @('numericalExports=0','numericalExports=1'),@('frame=253384','frame=253385'),@('location=0','location=1'),
    @('control=1','control=0'),@('diagnosticOnly=1','diagnosticOnly=0'))){
    $changed=@($isolationControls);$changed[1]=$changed[1].Replace($pair[0],$pair[1]);$failed=$false
    try{$null=Check (@($v8context)+@($isolationSummary)+@($changed))}catch{$failed=$true}
    Require $failed 'Isolation cannot report packet exports, numeric outputs or false exactness';++$negatives
}
$badFixtures=@()
$badFixtures+=,(@($v8context)+@($isolationControls))
$badFixtures+=,(@($v8failed)+@($isolationSummary))
$badFixtures+=,(@($v8context)+@($isolationSummary)+@($isolationControls|Select-Object -Skip 1))
$badFixtures+=,(@($v8failed)+@($isolationControls[0]))
$badFixtures+=,(@($v8failed)+@('NativeWaterOriginalWaveRefractionInstrumentationPoint v1 frame=253384 samples=1,2,3,4'))
$changed=@($isolationControls);$changed[1]+=' color=1,2,3,4 '
$badFixtures+=,(@($v8context)+@($isolationSummary)+@($changed))
$badFixtures+=,(@($v8context)+@($isolationSummary+' color=1,2,3,4 ')+@($isolationControls))
$badFixtures+=,(@($v8failed|ForEach-Object{$_.Replace('bodyReplayStage=stored-color-mismatch','bodyReplayStage=clone-color-nonfinite')}))
foreach($bad in $badFixtures){$failed=$false;try{$null=Check $bad}catch{$failed=$true}
    Require $failed 'Isolation rejects missing duplicate numeric and incorrectly triggered evidence';++$negatives}
# v9 rows below are protocol fixtures ONLY; the archived v8 frame is provenance
# for original UV/depth, not a measured v9 literal-sampling result.
$v9context=@(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_projection_v8_live_frame11044.log')|
    ForEach-Object{$_.Replace('shared-input-projection-v8','shared-input-projection-v9')})
function SharedSummary([string]$stage='accepted',[string]$gl='1',[string]$draws='4',[string]$after='accepted',
    [string]$retired='1',[string]$own='1',[string]$fetch='1',[string]$hr='0x0'){
    $accepted=if($stage -ceq 'accepted'){'1'}else{'0'};$count=if($accepted -ceq '1'){'1'}else{'0'}
    $rows=if($accepted -ceq '1'){'3'}else{'0'};$afterDraws=if($after -ceq 'not-started'){'0'}else{'1'}
    return "NativeWaterOriginalWaveRefractionSharedDepthSummary v1 frame=11044 model=shared-coordinate-depth-v1 location=0 requested=1 stage=$stage providerPresent=1 glValid=$gl glDraws=$draws afterReplayStage=$after afterReplayDraws=$afterDraws nativeRetired=$retired nativeOwnDepthExact=$own fetchCpuExact=$fetch apiSampleExactCount=$count accepted=$accepted rowCount=$rows hr=$hr submitted=0 uncertain=0 pointBound=1 sampleCount=3 additionalGLPassBound=4 totalAdditionalGLPassBound=16 originalBodyRequired=1 projectionMutuallyExclusive=1 originalNotRebased=1 glOwnDepthRequired=1 nativeOwnDepthRequired=1 exactFetchCpuRequired=1 rejectedValuesWithheld=1 shaderContextNotEquivalent=1 nearestBoundaryNotCertified=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
}
function SharedNumber($n){return ([double]$n).ToString('R',[Globalization.CultureInfo]::InvariantCulture)}
$ref=One $v9context 'NativeWaterOriginalWaveRefractionGLPoint v1 .* location=0 .* plane=0 '
$warp=One $v9context 'NativeWaterOriginalWaveRefractionGLPoint v1 .* location=0 .* plane=1 '
$depth=One $v9context 'NativeWaterOriginalWaveRefractionGLPoint v1 .* location=0 .* plane=2 '
$gd=Values $depth.gl;$nd=Values $depth.original
$uvs=@((Values $ref.gl),(Values $warp.gl),(Values $warp.original))
$sharedRows=@()
foreach($i in 0..2){$uv=$uvs[$i];$x=[math]::Floor([double]$uv[0]*3841);$y=[math]::Floor([double]$uv[1]*1978)
    $g=if($i -eq 0){$gd[0]}elseif($i -eq 1){$gd[2]}else{.5}
    $n=if($i -eq 0){$gd[0]}elseif($i -eq 1){.5}else{$nd[2]}
    $exact=if($i -eq 0){'1'}else{'0'};$role=@('gl-reference','gl-warp','native-warp')[$i]
    $input="$(SharedNumber $uv[0]),$(SharedNumber $uv[1]),$x,$y"
    $sharedRows+="NativeWaterOriginalWaveRefractionSharedDepthPoint v1 frame=11044 location=0 pixel=$($ref.pixel) sample=$i role=$role input=$input gl=$(SharedNumber $g),0.5,0,1 native=$(SharedNumber $n),0.5,0,1 cpu=0.5 apiSampleExact=$exact width=3841 height=1978 format=33190 filter=0 addressU=0 addressV=0 sameCapture=1 sameLiteralUVBits=1 sameIntegerTexel=1 ownContextRequired=1 fetchCpuExact=1 retired=1 originalNotRebased=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
}
$sharedSummary=SharedSummary;$v9=@($v9context)+@($sharedSummary)+@($sharedRows);$null=Check $v9;++$auditPositive
# Projection-selected and body-rejected contexts must skip shared work entirely.
$skip=(SharedSummary 'projection-selected' '0' '0' 'not-started' '0' '0' '0' '0x1').Replace('requested=1','requested=0').Replace('frame=11044','frame=253384')
$strictContext=@($v8failed|ForEach-Object{$_.Replace('shared-input-projection-v8','shared-input-projection-v9')})
$null=Check (@($strictContext)+@($skip));++$auditPositive
$blockedBody=@($v9context|ForEach-Object{if($_ -match 'NativeWaterOriginalWaveRefractionBodyAuditSummary v1 '){
    $_.Replace('stage=body-audit-accepted','stage=original-replay-rejected').Replace('baseReplayStage=accepted','baseReplayStage=clone-color-nonfinite').
        Replace('baseReplayDraws=6','baseReplayDraws=1').Replace('bodyReplayStage=accepted','bodyReplayStage=not-started').
        Replace('bodyReplayDraws=6','bodyReplayDraws=0').Replace('originalBodyRecheckExact=1','originalBodyRecheckExact=0').Replace('accepted=1','accepted=0')
}else{$_}})
$skip=(SharedSummary 'body-not-admitted' '0' '0' 'not-started' '0' '0' '0' '0x1').Replace('requested=1','requested=0')
$null=Check (@($blockedBody)+@($skip));++$auditPositive
foreach($spec in @(
    @('input-rejected','0','0','not-started','0','0','0','0x1'),
    @('source-rejected','0','0','not-started','0','0','0','0x1'),
    @('provider-exception','0','0','not-started','0','0','0','0x1'),
    @('literal-rejected','0','3','not-started','0','0','0','0x1'),
    @('after-replay-rejected','0','4','stored-color-mismatch','0','0','0','0x1'),
    @('after-replay-changed','0','4','accepted','0','0','0','0x1'),
    @('gl-own-depth-mismatch','0','4','accepted','0','0','0','0x1'),
    @('native-pass-rejected','1','4','accepted','0','0','0','0x80004005'),
    @('native-copy-rejected','1','4','accepted','1','0','0','0x80004005'),
    @('native-own-depth-mismatch','1','4','accepted','1','0','1','0x0'),
    @('fetch-cpu-mismatch','1','4','accepted','1','1','0','0x0'))){
    $summary=SharedSummary @spec;$null=Check (@($v9context)+@($summary));++$auditPositive
}
foreach($pair in @(@('originalBodyRequired=1','originalBodyRequired=0'),@('projectionMutuallyExclusive=1','projectionMutuallyExclusive=0'),
    @('originalNotRebased=1','originalNotRebased=0'),@('glOwnDepthRequired=1','glOwnDepthRequired=0'),
    @('nativeOwnDepthRequired=1','nativeOwnDepthRequired=0'),@('exactFetchCpuRequired=1','exactFetchCpuRequired=0'),
    @('apiSampleExactCount=1','apiSampleExactCount=3'),@('rowCount=3','rowCount=2'),@('glDraws=4','glDraws=5'),
    @('afterReplayDraws=1','afterReplayDraws=6'),@('afterReplayStage=accepted','afterReplayStage=stored-color-mismatch'),
    @('totalAdditionalGLPassBound=16','totalAdditionalGLPassBound=17'),@('nativeOwnDepthExact=1','nativeOwnDepthExact=0'),
    @('fetchCpuExact=1','fetchCpuExact=0'),@('requested=1','requested=0'),@('glValid=1','glValid=0'),
    @('nativeRetired=1','nativeRetired=0'),@('rejectedValuesWithheld=1','rejectedValuesWithheld=0'),
    @('parityCertified=0','parityCertified=1'),@('productionAccepted=0','productionAccepted=1'),@('frame=11044','frame=11045'),
    @('hr=0x0','hr=0x80004005'),@('additionalGLPassBound=4','additionalGLPassBound=5'))){
    $failed=$false;try{$null=Check (@($v9context)+@($sharedSummary.Replace($pair[0],$pair[1]))+@($sharedRows))}catch{$failed=$true}
    Require $failed 'Shared depth provenance/bounds/exact own-context gates required';++$negatives
}
foreach($pair in @(@('cpu=0.5','cpu=0.25'),@('apiSampleExact=1','apiSampleExact=0'),@('retired=1','retired=0'),
    @('sameLiteralUVBits=1','sameLiteralUVBits=0'),@('sameIntegerTexel=1','sameIntegerTexel=0'),
    @('width=3841','width=3840'),@('role=gl-reference','role=gl-warp'),@('sample=0','sample=1'),
    @(('gl='+(SharedNumber $gd[0])),'gl=0.5'),@('format=33190','format=123'),@('filter=0','filter=3'))){
    $changed=@($sharedRows);$changed[0]=$changed[0].Replace($pair[0],$pair[1]);$failed=$false
    try{$null=Check (@($v9context)+@($sharedSummary)+@($changed))}catch{$failed=$true}
    Require $failed 'Shared rows cannot change role/original/source/sampler/coverage';++$negatives
}
$badFixtures=@()
$badFixtures+=,(@($v9context)+@($sharedSummary))
$badFixtures+=,(@($v9)+@($sharedRows[0]))
$badFixtures+=,(@($v9)+@($sharedSummary))
$badFixtures+=,(@($v9context)+@($sharedSummary+' matrix=1,2,3,4 ')+@($sharedRows))
$badFixtures+=,(@($v9context)+@((SharedSummary 'native-own-depth-mismatch' '1' '4' 'accepted' '1' '0' '1' '0x0'))+@($sharedRows))
$badFixtures+=,(@($v9context)+@($sharedSummary)+@($sharedRows[0]+' extraDepth=0.5 ')+@($sharedRows|Select-Object -Skip 1))
foreach($bad in $badFixtures){$failed=$false;try{$null=Check $bad}catch{$failed=$true}
    Require $failed 'Missing duplicate rejected or undeclared numerical rows refused';++$negatives}
# v10 fixtures are renamed protocol data, not a measured v10 viewer capture.
$v10=@((@($strictContext)+@((SharedSummary 'projection-selected' '0' '0' 'not-started' '0' '0' '0' '0x1').Replace('requested=1','requested=0').Replace('frame=11044','frame=253384')))|ForEach-Object{
    $_.Replace('shared-input-projection-v9','shared-input-projection-v10').Replace('body-color-isolation-v1','body-color-isolation-v2').
        Replace('name=unused-provider','name=conditional-forward-exports').Replace('name=forward-calls','name=conditional-copy-exports').Replace('name=constant-exports','name=observed-no-exports')
})
$null=Check $v10;++$auditPositive
foreach($index in 1..3){$changed=@($v10|ForEach-Object{if($_ -match "InstrumentationControl v1 .* control=$index "){
    $_.Replace('stage=accepted','stage=stored-color-mismatch').Replace('exactStoredRGBA=1','exactStoredRGBA=0')
}else{$_}});$null=Check $changed;++$auditPositive}
foreach($pair in @(@('body-color-isolation-v2','body-color-isolation-v1'),@('shared-input-projection-v10','shared-input-projection-v9'),
    @('name=conditional-forward-exports','name=forward-calls'),@('name=conditional-copy-exports','name=constant-exports'),
    @('name=observed-no-exports','name=unused-provider'),@('numericalExports=0','numericalExports=1'),
    @('mode=0','mode=27'),@('colorPassBound=5','colorPassBound=6'),@('additionalProgramBound=3','additionalProgramBound=4'))){
    $failed=$false;try{$null=Check @($v10|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'v10 isolation model, names, mode-only and no numerical oracle gates required';++$negatives
}
# v11 keeps reduced and predicate-only controls at one point. Renamed fixture
# data below tests the protocol, not actual v11 shader or viewer outcomes.
$v11=@($v10|ForEach-Object{
    $_.Replace('shared-input-projection-v10','shared-input-projection-v11').Replace('body-color-isolation-v2','body-color-isolation-v3').
        Replace('name=conditional-forward-exports','name=forward-calls').Replace('name=conditional-copy-exports','name=constant-exports').
        Replace('name=observed-no-exports','name=conditional-forward-no-exports')
})
$null=Check $v11;++$auditPositive
$v11shared=@($v9|ForEach-Object{$_.Replace('shared-input-projection-v9','shared-input-projection-v11').Replace('body-color-isolation-v1','body-color-isolation-v3')})
$null=Check $v11shared;++$auditPositive
foreach($index in 1..3){$changed=@($v11|ForEach-Object{if($_ -match "InstrumentationControl v1 .* control=$index "){
    $_.Replace('stage=accepted','stage=stored-color-mismatch').Replace('exactStoredRGBA=1','exactStoredRGBA=0')
}else{$_}});$null=Check $changed;++$auditPositive}
foreach($pair in @(@('body-color-isolation-v3','body-color-isolation-v2'),@('shared-input-projection-v11','shared-input-projection-v10'),
    @('name=forward-calls','name=conditional-forward-exports'),@('name=constant-exports','name=conditional-copy-exports'),
    @('name=conditional-forward-no-exports','name=observed-no-exports'),@('numericalExports=0','numericalExports=1'),
    @('mode=0','mode=27'),@('colorPassBound=5','colorPassBound=6'),@('additionalProgramBound=3','additionalProgramBound=4'))){
    $failed=$false;try{$null=Check @($v11|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'v11 same-point control model/names/mode and status-only bounds required';++$negatives
}
# v12 protocol-only fixtures separate an unused provider uniform from predicate.
$v12=@($v11|ForEach-Object{$_.Replace('shared-input-projection-v11','shared-input-projection-v12').
    Replace('body-color-isolation-v3','body-color-isolation-v4').Replace('name=constant-exports','name=uniform-forward-no-exports')})
$null=Check $v12;++$auditPositive
$v12shared=@($v11shared|ForEach-Object{$_.Replace('shared-input-projection-v11','shared-input-projection-v12').Replace('body-color-isolation-v3','body-color-isolation-v4')})
$null=Check $v12shared;++$auditPositive
foreach($index in 1..3){$changed=@($v12|ForEach-Object{if($_ -match "InstrumentationControl v1 .* control=$index "){
    $_.Replace('stage=accepted','stage=stored-color-mismatch').Replace('exactStoredRGBA=1','exactStoredRGBA=0')
}else{$_}});$null=Check $changed;++$auditPositive}
foreach($pair in @(@('body-color-isolation-v4','body-color-isolation-v3'),@('shared-input-projection-v12','shared-input-projection-v11'),
    @('name=uniform-forward-no-exports','name=constant-exports'),@('name=conditional-forward-no-exports','name=observed-no-exports'),
    @('numericalExports=0','numericalExports=1'),@('mode=0','mode=27'),@('colorPassBound=5','colorPassBound=6'),
    @('additionalProgramBound=3','additionalProgramBound=4'))){
    $failed=$false;try{$null=Check @($v12|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'v12 declaration/predicate model/names/mode and bounded status-only provenance required';++$negatives
}
Write-Output "[PASS] RefractionProjectionParser syntheticOnly=1 positives=$($statusPositive+16+$auditPositive) rejectedMutations=$negatives legacyV1V2V3V4V5V6V7V8V9V10V11=1 declarationColorIsolation=1 samePointColorIsolation=1 conditionalColorIsolation=1 sharedDepth=1 colorIsolation=1 modeZeroOnly=1 independentBodyAudit=1 noProjectionAdmission=1 originalBodyProvenance=1 modeIsolatedBody=1 replaySubchecks=1 boundedStages=1 productionAccepted=0 parityCertified=0"
# v13 protocol fixtures, not actual viewer depth-neighborhood observations.
$neighborhoodNegatives=0;$neighborhoodPositives=0
function NeighborhoodSummary($shared,[string]$stage,[string]$accepted,[string]$requested,[int]$rows,[int]$neighbors){
    return "NativeWaterOriginalWaveRefractionDepthNeighborhoodSummary v1 frame=$($shared.frame) location=$($shared.location) model=owned-depth-local-values-v1 requested=$requested stage=$stage accepted=$accepted rowCount=$rows neighborRows=$neighbors pointBound=1 sampleCount=3 neighborBound=9 additionalGPUCalls=0 sharedGatesRequired=1 ownedUploadOnly=1 rejectedValuesWithheld=1 localOnly=1 globalUnique=0 selectionCertified=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "
}
$v13skip=@($v12|ForEach-Object{$_.Replace('shared-input-projection-v12','shared-input-projection-v13')})
$skipShared=One $v13skip 'SharedDepthSummary v1 '
$v13skip+=,(NeighborhoodSummary $skipShared 'shared-not-admitted' '0' '0' 0 0)
$null=Check $v13skip;++$neighborhoodPositives
$v13context=@($v9context|ForEach-Object{$_.Replace('shared-input-projection-v9','shared-input-projection-v13').Replace('body-color-isolation-v1','body-color-isolation-v4')})
$v13base=@($v13context)+@($sharedSummary)+@($sharedRows)
$sharedFields=Fields $sharedSummary
$rejectedNeighborhood=NeighborhoodSummary $sharedFields 'values-rejected' '0' '1' 0 0
$null=Check (@($v13base)+@($rejectedNeighborhood));++$neighborhoodPositives
$unsupported=@($v13base|ForEach-Object{$_.Replace('filter=0','filter=1')})
$null=Check (@($unsupported)+@((NeighborhoodSummary $sharedFields 'filter-unsupported' '0' '0' 0 0)));++$neighborhoodPositives
function NeighborhoodFixture([bool]$unique){
    $output=@();$total=0;$origin=Fields $sharedRows[0];$witness=(Values $origin.gl)[0];$originInput=Values $origin.input
    $witnessTexel="$(NeighborhoodAddress ([int]$originInput[2]-1) ([int]$origin.width) ([int]$origin.addressU)),$(NeighborhoodAddress ([int]$originInput[3]-1) ([int]$origin.height) ([int]$origin.addressV))"
    foreach($i in 0..2){$d=Fields $sharedRows[$i];$input=Values $d.input;$cx=[int]$input[2];$cy=[int]$input[3]
        $coords=@();foreach($dy in -1..1){foreach($dx in -1..1){
            $xy="$(NeighborhoodAddress ($cx+$dx) ([int]$d.width) ([int]$d.addressU)),$(NeighborhoodAddress ($cy+$dy) ([int]$d.height) ([int]$d.addressV))"
            if($xy -cnotin $coords){$coords+=,$xy}
        }}
        $depths=@($coords|ForEach-Object{if($unique -and $_ -ceq $witnessTexel){$witness}else{[single]0.5}})
        $p="NativeWaterOriginalWaveRefractionDepthNeighborhoodPoint v1 frame=$($d.frame) location=$($d.location) sample=$i expected=$cx,$cy expectedDepth=0.5 neighborCount=$($coords.Count)"
        foreach($api in @('gl','native')){$value=(Values $d[$api])[0];$matches=@(0..($coords.Count-1)|Where-Object{(Bits $depths[$_]) -ceq (Bits $value)})
            $expected=if((Bits ([single]0.5)) -ceq (Bits $value)){'1'}else{'0'}
            $local=if($matches.Count -eq 1){$coords[$matches[0]]}else{'0,0'}
            $p+=" ${api}Matches=$($matches.Count) ${api}Expected=$expected ${api}Unique=$local"
        }
        $output+=,($p+' localOnly=1 selectionCertified=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0 ')
        foreach($j in 0..($coords.Count-1)){$output+=,"NativeWaterOriginalWaveRefractionDepthNeighborhoodTexel v1 frame=$($d.frame) location=$($d.location) sample=$i neighbor=$j texel=$($coords[$j]) depth=$(SharedNumber $depths[$j]) ownedUploadOnly=1 diagnosticOnly=1 productionAccepted=0 parityCertified=0 "}
        $total+=$coords.Count
    }
    return ,(@($v13base)+@((NeighborhoodSummary $sharedFields 'accepted' '1' '1' 3 $total))+@($output))
}
$v13=NeighborhoodFixture $false;$null=Check $v13;++$neighborhoodPositives
$v13unique=NeighborhoodFixture $true;$null=Check $v13unique;++$neighborhoodPositives
$badImmutable=@($v13unique|ForEach-Object{if($_ -match 'DepthNeighborhoodTexel v1 .* sample=2 neighbor=3 '){[regex]::Replace($_,'depth=\S+','depth=0.25')}else{$_}})
$failed=$false;try{$null=Check $badImmutable}catch{$failed=$true};Require $failed 'Repeated owned texel cannot change value across roles';++$neighborhoodNegatives
$failed=$false;try{$null=Check @($v13unique|ForEach-Object{$_.Replace('glMatches=1','glMatches=2')})}catch{$failed=$true}
Require $failed 'Unique local value count independently recomputed';++$neighborhoodNegatives
foreach($pair in @(@('neighborBound=9','neighborBound=10'),@('additionalGPUCalls=0','additionalGPUCalls=1'),
    @('sharedGatesRequired=1','sharedGatesRequired=0'),@('globalUnique=0','globalUnique=1'),@('selectionCertified=0','selectionCertified=1'),
    @('localOnly=1','localOnly=0'),@('neighborRows=27','neighborRows=26'),@('rowCount=3','rowCount=2'),
    @('neighborCount=9','neighborCount=8'),@('glMatches=9','glMatches=1'),@('nativeExpected=1','nativeExpected=0'),
    @('expectedDepth=0.5','expectedDepth=0.25'),@('depth=0.5','depth=NaN'),@('ownedUploadOnly=1','ownedUploadOnly=0'),
    @('neighbor=0','neighbor=1'),@('requested=1','requested=0'),@('depth=0.5','depth=1.01'),
    @('depth=0.5','depth=-0.5'),@('shared-input-projection-v13','shared-input-projection-v12'))){
    $failed=$false;try{$null=Check @($v13|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'Neighborhood bounds/values/provenance required';++$neighborhoodNegatives
}
foreach($bad in @(
    ,@($v13|Where-Object{$_ -notmatch 'DepthNeighborhoodSummary v1 '})
    ,@($v13|Where-Object{$_ -notmatch 'DepthNeighborhoodTexel v1 .* sample=0 neighbor=0 '})
    ,(@($v13)+@($v13|Where-Object{$_ -match 'DepthNeighborhoodTexel v1 .* sample=0 neighbor=0 '}))
    ,(@($v13skip)+@($v13|Where-Object{$_ -match 'DepthNeighborhoodPoint v1 '}))
    ,(@($v13)+@('NativeWaterOriginalWaveRefractionDepthNeighborhoodSummaryExtra v1 depth=0.5 '))
)){ $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Missing duplicate or unadmitted neighborhood rows refused';++$neighborhoodNegatives }
Write-Output "[PASS] DepthNeighborhoodParser syntheticOnly=1 positives=$neighborhoodPositives rejectedMutations=$neighborhoodNegatives localOnly=1 additionalGPUCalls=0 selectionCertified=0"
# v14 replaces the already-separated declaration control with a hoisted call.
# Renamed data are protocol fixtures, never live v14 arithmetic measurements.
$hoistedPositive=0;$hoistedNegative=0
$v14=@($v13skip|ForEach-Object{$_.Replace('shared-input-projection-v13','shared-input-projection-v14').
    Replace('body-color-isolation-v4','body-color-isolation-v5').Replace('name=uniform-forward-no-exports','name=hoisted-conditional-no-exports')})
$null=Check $v14;++$hoistedPositive
$v14shared=@($v13|ForEach-Object{$_.Replace('shared-input-projection-v13','shared-input-projection-v14').Replace('body-color-isolation-v4','body-color-isolation-v5')})
$null=Check $v14shared;++$hoistedPositive
foreach($index in 1..3){$changed=@($v14|ForEach-Object{if($_ -match "InstrumentationControl v1 .* control=$index "){
    $_.Replace('stage=accepted','stage=stored-color-mismatch').Replace('exactStoredRGBA=1','exactStoredRGBA=0')
}else{$_}});$null=Check $changed;++$hoistedPositive}
foreach($pair in @(@('body-color-isolation-v5','body-color-isolation-v4'),@('shared-input-projection-v14','shared-input-projection-v13'),
    @('name=hoisted-conditional-no-exports','name=uniform-forward-no-exports'),@('name=conditional-forward-no-exports','name=hoisted-conditional-no-exports'),
    @('numericalExports=0','numericalExports=1'),@('mode=0','mode=27'),@('colorPassBound=5','colorPassBound=6'),
    @('additionalProgramBound=3','additionalProgramBound=4'))){
    $failed=$false;try{$null=Check @($v14|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'v14 same-point hoisted-control provenance and status-only bounds required';++$hoistedNegative
}
Write-Output "[PASS] HoistedColorIsolationParser syntheticOnly=1 positives=$hoistedPositive rejectedMutations=$hoistedNegative modeZeroOnly=1 productionAccepted=0 parityCertified=0"
# V15 fixtures rename protocol metadata only, not historical arithmetic evidence.
function UnconditionalFixture($rows){return @($rows|ForEach-Object{
    $_ -replace 'shared-input-projection-v(?:8|14)\b','shared-input-projection-v15' -replace 'original-body-color-packet-v1\b','original-body-color-packet-v2' -replace 'body-color-isolation-v1\b','body-color-isolation-v5' -replace 'bodyModeIsolated=1\b','bodyModeIsolated=0 bodyModePredicate=0 bodyObservesAllModes=1'
})}
$unconditionalPositive=0;$unconditionalNegative=0
$v15=UnconditionalFixture $v14;$null=Check $v15;++$unconditionalPositive
$v15shared=UnconditionalFixture $v14shared;$null=Check $v15shared;++$unconditionalPositive
$v15accepted=UnconditionalFixture $v8
$v15s=One $v15accepted 'ProjectionSummary v1 '
$v15skip=(SharedSummary 'projection-selected' '0' '0' 'not-started' '0' '0' '0' '0x1').Replace('requested=1','requested=0').Replace('frame=11044',"frame=$($v15s.frame)")
$v15accepted+=@($v15skip,(NeighborhoodSummary (Fields $v15skip) 'shared-not-admitted' '0' '0' 0 0))
$null=Check $v15accepted;++$unconditionalPositive
foreach($index in 1..3){$changed=@($v15|ForEach-Object{if($_ -match "InstrumentationControl v1 .* control=$index "){
    $_.Replace('stage=accepted','stage=stored-color-mismatch').Replace('exactStoredRGBA=1','exactStoredRGBA=0')
}else{$_}});$null=Check $changed;++$unconditionalPositive}
foreach($family in @('ProjectionSummary','BodyAuditSummary')){
    foreach($pair in @(@('bodyModeIsolated=0','bodyModeIsolated=1'),@('bodyModePredicate=0','bodyModePredicate=1'),
        @('bodyObservesAllModes=1','bodyObservesAllModes=0'),@('bodyModePredicate=0',''),@('bodyObservesAllModes=1',''),
        @('originalHelperSourceUnchanged=1','originalHelperSourceUnchanged=0'))){
        $bad=@($v15|ForEach-Object{if($_ -match "Refraction$family v1 "){$_.Replace($pair[0],$pair[1])}else{$_}})
        $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V15 unconditional provenance required independently in both summaries';++$unconditionalNegative
    }
}
foreach($pair in @(@('shared-input-projection-v15','shared-input-projection-v14'),@('original-body-color-packet-v2','original-body-color-packet-v1'),
    @('numericalExports=0','numericalExports=1'),@('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'))){
    $failed=$false;try{$null=Check @($v15|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'V15 model, status-only and production withholding required';++$unconditionalNegative
}
Write-Output "[PASS] UnconditionalBodyParser syntheticOnly=1 positives=$unconditionalPositive rejectedMutations=$unconditionalNegative originalColorPacketOwnZRequired=1 productionAccepted=0 parityCertified=0"
# V16 status-only protocol fixtures; no historical capture is relabelled live.
function BodyPostcheckFixture($rows){return @($rows|ForEach-Object{
    $line=$_.Replace('shared-input-projection-v15','shared-input-projection-v16').Replace('original-body-color-packet-v2','original-body-color-packet-v3')
    if($line -match 'Refraction(?:BodyAudit|Projection)Summary v1 '){
        $f=Fields $line;$stage=if($line -match 'BodyAuditSummary v1 '){$f.stage}else{$f.glStage}
        $post=$stage -cin @('body-replay-changed','body-audit-accepted','matrix-unavailable','matrix-invalid','gl-execution-error',
            'samples-invalid','reference-z-mismatch','warped-z-mismatch','body-ndc-mismatch','final-packet-rejected','accepted')
        $bits=if(-not $post){0}elseif($stage -ceq 'body-replay-changed'){1048574}else{1048575}
        $planes=if(-not $post){0}elseif($stage -ceq 'body-replay-changed'){30}else{31}
        $line+=" bodyComparisonEvaluated=$([int]$post) bodyStorageExact=$([int]$post) bodyOriginalColorExact=$([int]$post) bodyPacketPlaneExactBits=$planes bodyPacketComponentExactBits=$bits "
    };$line
})}
$postPositive=0;$postNegative=0
$v16accepted=BodyPostcheckFixture $v15accepted;$null=Check $v16accepted;++$postPositive
$v16shared=BodyPostcheckFixture $v15shared;$null=Check $v16shared;++$postPositive
$v16early=BodyPostcheckFixture $v15;$null=Check $v16early;++$postPositive
$v16changed=BodyPostcheckFixture @(Get-Content (Join-Path $PSScriptRoot '../../../doc/firedodo_water_refraction_projection_v15_live_frame36755.log'))
$null=Check $v16changed;++$postPositive
foreach($plane in 0..4){foreach($lane in 0..3){
    $planeBits=31 -bxor (1 -shl $plane);$laneBits=1048575 -bxor (1 -shl (4*$plane+$lane))
    $changed=@($v16changed|ForEach-Object{if($_ -match 'BodyAuditSummary v1 '){
        $_.Replace('bodyPacketPlaneExactBits=30',"bodyPacketPlaneExactBits=$planeBits").Replace('bodyPacketComponentExactBits=1048574',"bodyPacketComponentExactBits=$laneBits")
    }else{$_}});$null=Check $changed;++$postPositive
}}
foreach($key in @('bodyStorageExact','bodyOriginalColorExact')){
    $changed=@($v16changed|ForEach-Object{if($_ -match 'BodyAuditSummary v1 '){
        $_.Replace("${key}=1","${key}=0").Replace('bodyPacketPlaneExactBits=30','bodyPacketPlaneExactBits=31').Replace('bodyPacketComponentExactBits=1048574','bodyPacketComponentExactBits=1048575')
    }else{$_}});$null=Check $changed;++$postPositive
}
foreach($family in @('ProjectionSummary','BodyAuditSummary')){
    foreach($pair in @(@('bodyComparisonEvaluated=1','bodyComparisonEvaluated=0'),@('bodyStorageExact=1','bodyStorageExact=0'),
        @('bodyOriginalColorExact=1','bodyOriginalColorExact=0'),@('bodyPacketPlaneExactBits=31','bodyPacketPlaneExactBits=30'),
        @('bodyPacketComponentExactBits=1048575','bodyPacketComponentExactBits=1048574'),@('bodyPacketPlaneExactBits=31','bodyPacketPlaneExactBits=32'),
        @('bodyPacketComponentExactBits=1048575','bodyPacketComponentExactBits=1048576'),@('bodyComparisonEvaluated=1',''),
        @('bodyPacketComponentExactBits=1048575','bodyPacketComponentExactBits=1.0'),@('bodyPacketPlaneExactBits=31','bodyPacketPlaneExactBits=-1'),
        @('bodyComparisonEvaluated=1','bodyComparisonEvaluated=01'),@('bodyStorageExact=1',''),@('bodyOriginalColorExact=1',''),
        @('bodyPacketPlaneExactBits=31',''),@('bodyPacketComponentExactBits=1048575',''))){
        $bad=@($v16accepted|ForEach-Object{if($_ -match "Refraction$family v1 "){$_.Replace($pair[0],$pair[1])}else{$_}})
        $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V16 exactness status bounded, coherent, required and identical across strict summaries';++$postNegative
    }
}
foreach($fixture in @($v16changed,$v16early)){
    $bad=@($fixture|ForEach-Object{if($_ -match 'BodyAuditSummary v1 '){
        $_ -replace 'bodyComparisonEvaluated=\d+','bodyComparisonEvaluated=1' -replace 'bodyStorageExact=\d+','bodyStorageExact=1' -replace 'bodyOriginalColorExact=\d+','bodyOriginalColorExact=1' -replace 'bodyPacketPlaneExactBits=\d+','bodyPacketPlaneExactBits=31' -replace 'bodyPacketComponentExactBits=\d+','bodyPacketComponentExactBits=1048575'
    }else{$_}})
    $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'Rejected or unattempted body cannot publish all-exact status';++$postNegative
}
foreach($pair in @(@('shared-input-projection-v16','shared-input-projection-v15'),@('original-body-color-packet-v3','original-body-color-packet-v2'))){
    $failed=$false;try{$null=Check @($v16accepted|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true};Require $failed 'V16 comparison cannot masquerade as legacy model';++$postNegative
}
Write-Output "[PASS] BodyPostcheckParser syntheticOnly=1 positives=$postPositive rejectedMutations=$postNegative statusOnly=1 additionalGPUCalls=0 productionAccepted=0 parityCertified=0"
# V17 fixtures change metadata/control names only. They are NOT live arithmetic
# measurements and do not promote historical conditional controls to evidence.
function UnconditionalControlFixture($rows){return @($rows|ForEach-Object{
    $_.Replace('shared-input-projection-v16','shared-input-projection-v17').Replace('body-color-isolation-v5','body-color-isolation-v6').
        Replace('name=hoisted-conditional-no-exports','name=unconditional-copy-no-exports').
        Replace('name=conditional-forward-no-exports','name=unconditional-observed-no-exports')
})}
$copyPositive=0;$copyNegative=0
$v17=UnconditionalControlFixture $v16early
$v17accepted=UnconditionalControlFixture $v16accepted
$v17shared=UnconditionalControlFixture $v16shared
$v17changed=UnconditionalControlFixture $v16changed
foreach($fixture in @($v17accepted,$v17shared,$v17changed)){$null=Check $fixture;++$copyPositive}
foreach($mask in 0..7){
    $changed=@($v17|ForEach-Object{if($_ -match 'InstrumentationControl v1 '){
        $f=Fields $_;if([int]$f.control -ge 1 -and [int]$f.control -le 3 -and ($mask -band (1 -shl ([int]$f.control-1)))){
            $_.Replace('stage=accepted','stage=stored-color-mismatch').Replace('exactStoredRGBA=1','exactStoredRGBA=0')
        }else{$_}
    }else{$_}});$null=Check $changed;++$copyPositive
}
foreach($pair in @(@('shared-input-projection-v17','shared-input-projection-v16'),
    @('body-color-isolation-v6','body-color-isolation-v5'),
    @('name=unconditional-copy-no-exports','name=hoisted-conditional-no-exports'),
    @('name=unconditional-observed-no-exports','name=conditional-forward-no-exports'),
    @('name=unconditional-copy-no-exports','name=unconditional-observed-no-exports'),
    @('name=forward-calls','name=unused-provider'),@('mode=0','mode=27'),
    @('colorPassBound=5','colorPassBound=6'),@('additionalProgramBound=3','additionalProgramBound=4'),
    @('modeZeroOnly=1','modeZeroOnly=0'),@('sameOriginalCapture=1','sameOriginalCapture=0'),
    @('baseRecheckBeforeAfter=1','baseRecheckBeforeAfter=0'),@('numericalExports=0','numericalExports=1'),
    @('nativeComparisonNotAuthorized=1','nativeComparisonNotAuthorized=0'),
    @('productionAccepted=0','productionAccepted=1'),@('parityCertified=0','parityCertified=1'))){
    $failed=$false;try{$null=Check @($v17|ForEach-Object{$_.Replace($pair[0],$pair[1])})}catch{$failed=$true}
    Require $failed 'V17 control provenance and status-only bounds required';++$copyNegative
}
foreach($index in 0..4){
    $bad=@($v17|Where-Object{$_ -notmatch "InstrumentationControl v1 .* control=$index "})
    $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V17 each unique control required';++$copyNegative
    $bad=@($v17|ForEach-Object{if($_ -match "InstrumentationControl v1 .* control=$index "){
        $_.Replace('stage=accepted','stage=stored-color-mismatch')
    }else{$_}})
    $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V17 exactStoredRGBA must match actual stage';++$copyNegative
}
foreach($family in @('ProjectionSummary','BodyAuditSummary')){
    foreach($pair in @(@('bodyComparisonEvaluated=1','bodyComparisonEvaluated=0'),@('bodyStorageExact=1','bodyStorageExact=0'),
        @('bodyOriginalColorExact=1','bodyOriginalColorExact=0'),@('bodyPacketPlaneExactBits=31','bodyPacketPlaneExactBits=30'),
        @('bodyPacketComponentExactBits=1048575','bodyPacketComponentExactBits=1048574'),@('bodyPacketPlaneExactBits=31','bodyPacketPlaneExactBits=32'),
        @('bodyPacketComponentExactBits=1048575','bodyPacketComponentExactBits=1048576'),@('bodyComparisonEvaluated=1',''),
        @('bodyStorageExact=1',''),@('bodyOriginalColorExact=1',''),@('bodyPacketPlaneExactBits=31',''),@('bodyPacketComponentExactBits=1048575',''),
        @('bodyModePredicate=0','bodyModePredicate=1'),@('bodyObservesAllModes=1','bodyObservesAllModes=0'))){
        $bad=@($v17accepted|ForEach-Object{if($_ -match "Refraction$family v1 "){$_.Replace($pair[0],$pair[1])}else{$_}})
        $failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V17 exact body comparison and unconditional provenance preserved';++$copyNegative
    }
}
$bad=@($v17)+@($v17|Where-Object{$_ -match 'InstrumentationControl v1 .* control=2 '})
$failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V17 duplicate control forbidden';++$copyNegative
$bad=@($v17|ForEach-Object{if($_ -match 'InstrumentationControl v1 .* control=2 '){$_+' ndc=0,0,0,1'}else{$_}})
$failed=$false;try{$null=Check $bad}catch{$failed=$true};Require $failed 'V17 no numerical isolation fields';++$copyNegative
Write-Output "[PASS] UnconditionalColorIsolationParser syntheticOnly=1 positives=$copyPositive rejectedMutations=$copyNegative exactBodyPostchecksPreserved=1 modeZeroOnly=1 productionAccepted=0 parityCertified=0"
if($LivePath){
    & (Join-Path $PSScriptRoot 'firedodo_water_refraction_gl_paired_log_test.ps1') -LivePath $LivePath
    $all=@(Get-Content -LiteralPath $LivePath|Where-Object{$_ -match 'NativeWaterOriginalWave(?:Uv|Refraction)\w* v1 '})
    Require ($all.Count -gt 0) 'No measurement';$last=Fields $all[-1];$s=Check @($all|Where-Object{(Fields $_).frame -ceq $last.frame})
    Write-Output "[PASS] RefractionProjectionLive frame=$($s.frame) selected=$($s.selected) accepted=$($s.accepted) shaderContextNotEquivalent=1 productionAccepted=0 parityCertified=0"
}
