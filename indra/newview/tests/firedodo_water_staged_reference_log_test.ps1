# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Archive=(Join-Path $PSScriptRoot '../../../doc/firedodo_water_reference14333_live_20261008.log'))
$ErrorActionPreference='Stop'; Set-StrictMode -Version Latest
# Offline audit of separate color-gated clones. Neither double models nor
# tolerance-gated coordinate exports certify original shader instructions.
function Require([bool]$Ok,[string]$Message){if(-not $Ok){throw $Message}}
function Fields([string]$Line){
    $r=@{}; foreach($m in [regex]::Matches($Line,'(?:^|\s)(\w+)=(\S+)')){
        $k=$m.Groups[1].Value; Require (-not $r.ContainsKey($k)) "Duplicate $k"; $r[$k]=$m.Groups[2].Value
    }; return $r
}
function One($Rows,[string]$Kind,[string]$Suffix=''){
    $r=@($Rows|Where-Object{$_ -match " : $Kind v1 " -and $_ -match $Suffix})
    Require ($r.Count -eq 1) "Unique $Kind $Suffix"; return Fields $r[0]
}
function Gate($Row,[string]$Name,[string]$Value='1'){
    Require ($Row.ContainsKey($Name) -and $Row[$Name] -ceq $Value) "Gate $Name=$Value"
}
function Vector([string]$Text,[int]$Count){
    $p=$Text.Split(','); Require ($p.Count -eq $Count) 'Vector length'; $r=@()
    foreach($s in $p){$d=0.0; Require ([double]::TryParse($s,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$d)) 'Numeric vector'
        Require (-not [double]::IsNaN($d) -and -not [double]::IsInfinity($d)) 'Finite vector'; $r+=$d
    }; return ,$r
}
function SingleVector([string]$Text,[int]$Count){
    $r=@();foreach($v in (Vector $Text $Count)){Require (-not [single]::IsInfinity([single]$v)) 'Finite binary32';$r+=[double][single]$v};return ,$r
}
function Same($A,$B){Require ($A.Count -eq $B.Count) 'Same length';for($i=0;$i -lt $A.Count;++$i){Require ($A[$i] -eq $B[$i]) 'Same values'}}
function Audit([string[]]$Rows){
    Require (-not ($Rows -match 'truncated|FAIL:|fatal error')) 'Untruncated excerpt'
    $scene=One $Rows 'NativeWaterSceneCapture';Gate $scene 'complete';Gate $scene 'check' '0';Gate $scene 'nativeSubmission'
    Gate $scene 'depthTransfer' 'gl-texelFetch-private-R32F';Gate $scene 'coordinateOrigin' 'bottom-left'
    Require ($scene.extent -cmatch '^(\d+)x(\d+)$') 'Extent';$extent=@([int]$Matches[1],[int]$Matches[2])
    Require ($extent[0] -gt 0 -and $extent[1] -gt 0 -and $extent[0] -le 4096 -and $extent[1] -le 4096) 'Bounded extent'
    Require ([long]$scene.depthValues -eq [long]$extent[0]*$extent[1]) 'Depth size'
    $frame=$scene.frame;Require ($frame -cmatch '^\d+$') 'Frame'
    foreach($line in $Rows){Require ($line -match "\bframe=$frame\b") 'Same capture frame'}
    $restore=One $Rows 'NativeWaterOriginalReplaySummary';foreach($n in 'accepted','immutableOriginalBaseline','downstreamRequiresExact'){Gate $restore $n}
    foreach($phase in 0..1){$r=One $Rows 'NativeWaterOriginalReplay' "\bphase=$phase\b";foreach($n in 'accepted','retired','exactOriginalRGBA','exactOriginalDepth','available'){Gate $r $n}}
    $rawSummary=One $Rows 'NativeWaterRawRasterSummary';$coordSummary=One $Rows 'NativeWaterCoordinatesSummary';$stageSummary=One $Rows 'NativeWaterReferenceStagesSummary'
    foreach($s in @($rawSummary,$coordSummary,$stageSummary)){Gate $s 'pass';Gate $s 'parityCertified' '0';Gate $s 'bound' '17'}
    Gate $rawSummary 'colorMeasured';Gate $stageSummary 'colorMeasured';Gate $coordSummary 'freshColorGate'
    $expected=[int]$rawSummary.expected;Require ($expected -gt 0 -and $expected -le 17) 'Bounded points'
    Require ([int]$coordSummary.expected -eq $expected -and [int]$stageSummary.expected -eq $expected) 'Same expected counts'
    $rawGates=@($Rows|Where-Object{$_ -match ' : NativeWaterRawRasterGate v1 '});Require ($rawGates.Count -eq $expected) 'All raw gates'
    $regions=@{};$out=@();$rawAccepted=0;$coordinateAccepted=0;$stageAccepted=0;$stageRejected=0;$stageSkipped=0
    foreach($line in $rawGates){
        $gate=Fields $line;$region=$gate.region;Require (-not $regions.ContainsKey($region)) 'Unique point region';$regions[$region]=$true
        $suffix="\bregion=$region(?:\s|$)";$coordinates=One $Rows 'NativeWaterCoordinateColorGate' $suffix
        Gate $coordinates 'parityCertified' '0';Gate $gate 'parityCertified' '0'
        Require ($gate.pixel -cmatch '^(\d+),(\d+)$') 'Pixel';$pixel=@([int]$Matches[1],[int]$Matches[2])
        Require ($pixel[0] -lt $extent[0] -and $pixel[1] -lt $extent[1]) 'Pixel extent'
        Gate $coordinates 'pixel' $gate.pixel
        $coordinateLines=@($Rows|Where-Object{$_ -match ' : NativeWaterCoordinates v1 ' -and $_ -match $suffix})
        $stageLines=@($Rows|Where-Object{$_ -match ' : NativeWaterReferenceStagesGate v1 ' -and $_ -match $suffix})
        if($gate.accepted -ceq '0'){
            Require (-not @($Rows|Where-Object{$_ -match ' : NativeWaterRawRaster v1 ' -and $_ -match $suffix}).Count) 'Rejected raw not interpreted'
            Require (-not $coordinateLines.Count -and -not $stageLines.Count) 'Rejected raw cannot support staged attribution';continue
        }
        foreach($n in 'accepted','glComplete','nativeRead','nativeOwnershipValid','originalGLProductionColorGated','independentOfReconstruction'){Gate $gate $n}
        Gate $gate 'exactGLRGBAError' '0';Gate $gate 'exactNativeRGBError' '0';++$rawAccepted
        $raw=One $Rows 'NativeWaterRawRaster' $suffix;Gate $raw 'pixel' $gate.pixel
        foreach($n in 'exactGLRGBAAndNativeRGBGated','privateCompilerPerturbationNotExcluded','originalRasterExecutionsUnobserved'){Gate $raw $n};Gate $raw 'parityCertified' '0'
        $g=Vector $raw.glReference 3;$n=Vector $raw.nativeReference 3;$reported=Vector $raw.nativeMinusGLReference 3
        for($c=0;$c -lt 3;++$c){Require ($g[$c] -eq [double][single]$g[$c] -and $n[$c] -eq [double][single]$n[$c]) 'Exact raw binary32';Require ($reported[$c] -eq $n[$c]-$g[$c]) 'Independent raw difference'}
        $position=Vector $raw.glFragCoord 4;Same @($position[0],$position[1]) @(($pixel[0]+.5),($pixel[1]+.5))
        $w=(Vector $raw.nativeRawPSPositionW 1)[0];Require ($w -gt 0) 'Positive raw W';$rw=(Vector $raw.nativeReciprocalWDouble 1)[0]
        Require ([Math]::Abs($rw-1/$w) -le 1e-16) 'Independent reciprocal W'
        $owner=One $Rows 'NativeWaterFragmentOwnershipPair' $suffix;Gate $owner 'pixel' $gate.pixel
        foreach($key in 'accepted','same','glAccepted','nativeRawAccepted','drawMappingMatches','exactOriginalStoredRGBAMatches','exactOriginalStoredRGBAGated'){Gate $owner $key}
        foreach($key in 'Primitive','Draw'){Gate $owner "gl$key" $owner["native$key"];Gate $raw "native$key" $owner["native$key"]}
        if($coordinates.accepted -ceq '0'){
            Require (-not $coordinateLines.Count -and -not $stageLines.Count) 'Rejected coordinate planes absent';++$stageSkipped
            $out+=[pscustomobject]@{region=$region;pixel=$gate.pixel;rawAccepted=$true;coordinatesAccepted=$false};continue
        }
        Gate $coordinates 'accepted';Gate $coordinates 'valid';Gate $coordinates 'nativeColorError' '0';Gate $coordinates 'storageTolerance' '0.0005'
        $error=(Vector $coordinates.glColorError 1)[0];Require ($error -ge 0 -and $error -le .0005) 'Tolerance color gate, not exact color'
        ++$coordinateAccepted;Require ($coordinateLines.Count -eq 5) 'Five admitted planes'
        $planes=@();foreach($plane in 0..4){$p=One $Rows 'NativeWaterCoordinates' "$suffix.*\bplane=$plane\b";Gate $p 'pixel' $gate.pixel;Gate $p 'stagedExpression';Gate $p 'colorGated';Gate $p 'compilerPerturbationNotExcluded'
            $planes+=,@{gl=(SingleVector $p.gl 4);native=(SingleVector $p.native 4)}
        }
        Same $g $planes[0].gl[0..2];Same $n $planes[0].native[0..2]
        $boundary=One $Rows 'NativeWaterCoordinateBoundary' $suffix;Gate $boundary 'pixel' $gate.pixel;Gate $boundary 'nativeOriginalAvailable';Gate $boundary 'samplerRoundingNotCertified'
        Same (Vector $boundary.glStagedMinusOriginalReferenceTexels 2) @(0,0);Same (Vector $boundary.nativeStagedMinusOriginalReferenceTexels 2) @(0,0)
        $b=SingleVector $boundary.referenceDeltaTexels 2;for($axis=0;$axis -lt 2;++$axis){Require ($b[$axis] -eq [double][single](($planes[1].native[$axis+2]-$planes[1].gl[$axis+2])*$extent[$axis])) 'Independent reference texel delta'}
        $stage=One $Rows 'NativeWaterReferenceStagesGate' $suffix
        if($stage.accepted -ceq '0'){++$stageRejected;continue}
        foreach($key in 'accepted','valid','originalGLColorGated'){Gate $stage $key};Gate $stage 'nativeColorError' '0'
        Require ((Vector $stage.baselineReferenceError 1)[0] -le 1e-5) 'Stage reference gate';Gate $stage 'baselineReferenceTolerance' '1e-5';++$stageAccepted
        $ref=One $Rows 'NativeWaterReferenceStagesReference' $suffix;Gate $ref 'pixel' $gate.pixel;Gate $ref 'arithmeticHypothesesOnly';Gate $ref 'originalGLVertexValuesUnobserved';Gate $ref 'compilerPerturbationNotExcluded'
        Same (SingleVector $ref.gl 3) $g;Same (SingleVector $ref.nativeBaseline 3) $n
        $uv=One $Rows 'NativeWaterReferenceStagesUV' $suffix;Gate $uv 'pixel' $gate.pixel;Gate $uv 'modelNotOriginalShaderOracle';Gate $uv 'productionColorAndShadowUnchanged';Gate $uv 'parityCertified' '0'
        $glUV=SingleVector $uv.gl 2;$nativeUV=SingleVector $uv.nativeBaseline 2;Same $glUV $planes[1].gl[2..3];Same $nativeUV $planes[1].native[2..3]
        Require ($g[2] -ne 0 -and $n[2] -ne 0) 'Nonzero reference denominator'
        foreach($axis in 0..1){
            $modelDelta=($n[$axis]/$n[2]-$g[$axis]/$g[2])*.5;$observed=$nativeUV[$axis]-$glUV[$axis]
            $out+=[pscustomobject]@{region=$region;pixel=$gate.pixel;axis=$axis;rawAccepted=$true;coordinatesAccepted=$true
                rawInputModelDeltaTexels=$modelDelta*$extent[$axis];observedReferenceDeltaTexels=$observed*$extent[$axis]
                modelResidualTexels=($observed-$modelDelta)*$extent[$axis]
                exportedOffsetDeltaTexels=($planes[3].native[$axis+2]-$planes[3].gl[$axis+2])*$extent[$axis]
                glPerspectiveErrorTexels=((SingleVector $uv.glPerspective 2)[$axis]-$glUV[$axis])*$extent[$axis]
                baselineErrorTexels=$observed*$extent[$axis];exactCoordinateRGBA=($error -eq 0)}
        }
    }
    Require ($rawAccepted -eq [int]$rawSummary.points -and $expected-$rawAccepted -eq [int]$rawSummary.rejected) 'Raw summary counts'
    Require ($coordinateAccepted -eq [int]$coordSummary.points -and $expected-$coordinateAccepted -eq [int]$coordSummary.rejected) 'Coordinate summary counts'
    Require ($stageAccepted -eq [int]$stageSummary.points -and $stageRejected -eq [int]$stageSummary.rejected -and $stageSkipped -eq [int]$stageSummary.skipped) 'Stage summary counts'
    Require (@($Rows|Where-Object{$_ -match ' : NativeWaterCoordinates v1 '}).Count -eq 5*$coordinateAccepted) 'No orphan planes'
    Require (@($Rows|Where-Object{$_ -match ' : NativeWaterRawRaster v1 '}).Count -eq $rawAccepted) 'No orphan raw packets'
    Require (@($Rows|Where-Object{$_ -match ' : NativeWaterCoordinateColorGate v1 '}).Count -eq $expected) 'No orphan coordinate gates'
    Require (@($Rows|Where-Object{$_ -match ' : NativeWaterReferenceStagesGate v1 '}).Count -eq $stageAccepted+$stageRejected) 'No orphan stage gates'
    foreach($kind in 'NativeWaterReferenceStagesReference','NativeWaterReferenceStagesUV'){
        Require (@($Rows|Where-Object{$_ -match " : $kind v1 "}).Count -eq $stageAccepted) 'No orphan stage exports'
    }
    return [pscustomobject]@{frame=$frame;raw=$rawAccepted;coordinates=$coordinateAccepted;rejected=$expected-$coordinateAccepted;results=$out}
}
$rows=@(Get-Content -LiteralPath $Archive);$audit=Audit $rows;$text=$rows -join [char]10;$negatives=0
# Nonvacuous archive mutations; absence, cross-frame data and failed gates must
# never turn into zero delta or an agreement report.
$mutations=@(@('frame=14333','frame=14334'),@('exactGLRGBAError=0','exactGLRGBAError=0.001'),@('exactNativeRGBError=0','exactNativeRGBError=0.001'),
    @('same=1 glPrimitive=','same=0 glPrimitive='),@('exactOriginalStoredRGBAMatches=1','exactOriginalStoredRGBAMatches=0'),
    @('glReference=254.1688232421875','glReference=NaN'),@('nativeRawPSPositionW=799.8468017578125','nativeRawPSPositionW=0'),
    @('glFragCoord=1542.5,1727.5','glFragCoord=1543.5,1727.5'),@('points=13 rejected=3','points=16 rejected=0'),
    @('glColorError=1.43386e-05','glColorError=0.001'),@('glStagedMinusOriginalReferenceTexels=0,0','glStagedMinusOriginalReferenceTexels=0,1'),
    @('nativeOriginalAvailable=1','nativeOriginalAvailable=0'),@('arithmeticHypothesesOnly=1','arithmeticHypothesesOnly=0'),
    @('privateCompilerPerturbationNotExcluded=1','privateCompilerPerturbationNotExcluded=0'),@('parityCertified=0','parityCertified=1'))
# A uniform frame rename is legal; change one row only for a cross-frame negative.
foreach($m in $mutations){Require ($text.Contains($m[0])) 'Nonvacuous mutation';$changed=$text.Replace($m[0],$m[1]);if($m[0] -ceq 'frame=14333'){$i=$text.IndexOf($m[0]);$changed=$text.Substring(0,$i)+$m[1]+$text.Substring($i+$m[0].Length)}
    $rejected=$false;try{$null=Audit $changed.Split([char]10)}catch{$rejected=$true};Require $rejected "Mutation rejected: $($m[0])";++$negatives
}
foreach($pattern in 'NativeWaterCoordinates v1 .*region=14 .*plane=1 ','NativeWaterRawRasterGate v1 .*region=14 ','NativeWaterReferenceStagesSummary v1 '){
    $removed=@($rows|Where-Object{$_ -notmatch $pattern});Require ($removed.Count -lt $rows.Count) 'Nonvacuous removal';$rejected=$false;try{$null=Audit $removed}catch{$rejected=$true};Require $rejected 'Missing row rejected';++$negatives
}
$duplicate=@($rows|Where-Object{$_ -match 'NativeWaterRawRasterGate v1 .*region=14 '});$rejected=$false;try{$null=Audit @($rows+$duplicate)}catch{$rejected=$true};Require $rejected 'Duplicate region rejected';++$negatives
foreach($point in $audit.results){
    if(-not $point.coordinatesAccepted){Write-Output "[OBSERVE] StagedReference frame=$($audit.frame) region=$($point.region) pixel=$($point.pixel) rawAccepted=1 coordinatesAccepted=0 rejectedNotAgreement=1";continue}
    Write-Output ([string]::Format([Globalization.CultureInfo]::InvariantCulture,"[OBSERVE] StagedReference frame={0} region={1} pixel={2} axis={3} rawInputModelDeltaTexels={4:R} observedReferenceDeltaTexels={5:R} modelResidualTexels={6:R} exportedOffsetDeltaTexels={7:R} baselineErrorTexels={8:R} glPerspectiveErrorTexels={9:R} exactCoordinateRGBA={10} instructionOriginCertified=0 productionAccepted=0 parityCertified=0",@($audit.frame,$point.region,$point.pixel,$point.axis,$point.rawInputModelDeltaTexels,$point.observedReferenceDeltaTexels,$point.modelResidualTexels,$point.exportedOffsetDeltaTexels,$point.baselineErrorTexels,$point.glPerspectiveErrorTexels,[int]$point.exactCoordinateRGBA)))
}
Write-Output "[PASS] StagedReference frame=$($audit.frame) raw=$($audit.raw) staged=$($audit.coordinates) rejected=$($audit.rejected) negativeCases=$negatives separateCloneArithmeticOnly=1 GPUNotExecuted=1 productionAccepted=0 parityCertified=0"
