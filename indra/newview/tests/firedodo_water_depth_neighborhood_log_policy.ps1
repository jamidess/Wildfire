# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
# Imported by the strict projection parser. Owned-upload values, not GPU tags.
function NeighborhoodFields($r,[string]$allowed){
    foreach($k in $r.Keys){Require ($k -cin $allowed.Split(' ')) "Undeclared neighborhood field $k"}
}
function NeighborhoodDepth([string]$text){
    $f=(Values "$text,0,0,1")[0];Require ($f -ge 0 -and $f -le 1) 'Owned depth in range';return $f
}
function NeighborhoodAddress([int]$i,[int]$extent,[int]$mode){
    if($mode -eq 0){return [Math]::Clamp($i,0,$extent-1)}
    $period=if($mode -eq 1){$extent}else{2*$extent};$j=(($i%$period)+$period)%$period
    if($j -lt $extent){return $j};return $period-1-$j
}
function CheckDepthNeighborhood($lines,$projection){
    $s=One $lines 'NativeWaterOriginalWaveRefractionDepthNeighborhoodSummary v1 '
    $shared=One $lines 'NativeWaterOriginalWaveRefractionSharedDepthSummary v1 '
    Need $s 'frame' $projection.frame;Need $s 'location' $shared.location;Need $s 'model' 'owned-depth-local-values-v1'
    NeighborhoodFields $s 'frame location model requested stage accepted rowCount neighborRows pointBound sampleCount neighborBound additionalGPUCalls sharedGatesRequired ownedUploadOnly rejectedValuesWithheld localOnly globalUnique selectionCertified diagnosticOnly productionAccepted parityCertified'
    foreach($k in @('pointBound','sharedGatesRequired','ownedUploadOnly','rejectedValuesWithheld','localOnly','diagnosticOnly')){Need $s $k '1'}
    foreach($k in @('additionalGPUCalls','globalUnique','selectionCertified','productionAccepted','parityCertified')){Need $s $k '0'}
    Need $s 'sampleCount' '3';Need $s 'neighborBound' '9'
    Require ($s.accepted -cin @('0','1')) 'Neighborhood accepted boolean'
    $points=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionDepthNeighborhoodPoint v1 '})
    $texels=@($lines|Where-Object{$_ -match 'NativeWaterOriginalWaveRefractionDepthNeighborhoodTexel v1 '})
    Require (@($lines|Where-Object{$_ -match 'DepthNeighborhood\w* v1 '}).Count -eq (1+$points.Count+$texels.Count)) 'Known neighborhood families only'
    if($shared.accepted -ceq '0'){
        Need $s 'requested' '0';Need $s 'stage' 'shared-not-admitted';Need $s 'accepted' '0'
    }else{
        $first=One $lines 'SharedDepthPoint v1 .* sample=0 '
        Need $s 'requested' $(if($first.filter -ceq '0'){'1'}else{'0'})
        if($first.filter -cne '0'){Need $s 'stage' 'filter-unsupported';Need $s 'accepted' '0'}
        else{Need $s 'stage' $(if($s.accepted -ceq '1'){'accepted'}else{'values-rejected'})}
    }
    if($s.accepted -ceq '0'){
        Need $s 'rowCount' '0';Need $s 'neighborRows' '0'
        Require ($points.Count -eq 0 -and $texels.Count -eq 0) 'Rejected neighborhood numeric values withheld';return
    }
    Need $s 'rowCount' '3';Require ($points.Count -eq 3) 'Three neighborhood roles';$total=0;$owned=@{}
    foreach($i in 0..2){
        $p=One $points "DepthNeighborhoodPoint v1 .* sample=$i "
        $d=One $lines "SharedDepthPoint v1 .* sample=$i "
        NeighborhoodFields $p 'frame location sample expected expectedDepth neighborCount glMatches nativeMatches glExpected nativeExpected glUnique nativeUnique localOnly selectionCertified diagnosticOnly productionAccepted parityCertified'
        Need $p 'frame' $s.frame;Need $p 'location' $s.location
        foreach($k in @('localOnly','diagnosticOnly')){Need $p $k '1'}
        foreach($k in @('selectionCertified','productionAccepted','parityCertified')){Need $p $k '0'}
        Need $d 'filter' '0';$input=Values $d.input;$center=@([int]$input[2],[int]$input[3]);Need $p 'expected' ($center -join ',')
        $coords=@();foreach($dy in -1..1){foreach($dx in -1..1){
            $x=NeighborhoodAddress ($center[0]+$dx) ([int]$d.width) ([int]$d.addressU)
            $y=NeighborhoodAddress ($center[1]+$dy) ([int]$d.height) ([int]$d.addressV)
            $xy="$x,$y";if($xy -cnotin $coords){$coords+=,$xy}
        }}
        Need $p 'neighborCount' ([string]$coords.Count)
        $rows=@($texels|Where-Object{(Fields $_).sample -ceq [string]$i});Require ($rows.Count -eq $coords.Count) 'Complete deduplicated neighborhood'
        $depths=@();foreach($j in 0..($coords.Count-1)){
            $t=One $rows "DepthNeighborhoodTexel v1 .* neighbor=$j "
            NeighborhoodFields $t 'frame location sample neighbor texel depth ownedUploadOnly diagnosticOnly productionAccepted parityCertified'
            Need $t 'frame' $s.frame;Need $t 'location' $s.location;Need $t 'texel' $coords[$j]
            foreach($k in @('ownedUploadOnly','diagnosticOnly')){Need $t $k '1'}
            foreach($k in @('productionAccepted','parityCertified')){Need $t $k '0'}
            $depth=NeighborhoodDepth $t.depth;$bits=Bits $depth
            if($owned.ContainsKey($t.texel)){Require ($owned[$t.texel] -ceq $bits) 'Same owned texel immutable across roles'}else{$owned[$t.texel]=$bits}
            $depths+=,$depth
        }
        $total+=$coords.Count;$expected=NeighborhoodDepth $p.expectedDepth
        Require ((Bits $expected) -ceq (Bits (NeighborhoodDepth $d.cpu))) 'Expected owned depth equals exact fetched shared texel'
        $at=[Array]::IndexOf($coords,($center -join ','));Require ($at -ge 0 -and (Bits $expected) -ceq (Bits $depths[$at])) 'Center depth preserved'
        foreach($api in @('gl','native')){
            $value=(Values $d[$api])[0];$matches=@(0..($coords.Count-1)|Where-Object{(Bits $depths[$_]) -ceq (Bits $value)})
            Need $p ($api+'Matches') ([string]$matches.Count)
            Need $p ($api+'Expected') $(if((Bits $expected) -ceq (Bits $value)){'1'}else{'0'})
            Need $p ($api+'Unique') $(if($matches.Count -eq 1){$coords[$matches[0]]}else{'0,0'})
        }
    }
    Need $s 'neighborRows' ([string]$total);Require ($texels.Count -eq $total) 'Bounded complete texel rows'
}
