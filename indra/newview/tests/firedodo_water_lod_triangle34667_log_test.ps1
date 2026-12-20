# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_lod_triangle34667_tests_20261005.log'),
    [string]$InputArchive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_gl_ownership_frame34667.log'),
    [string]$NoTextureArchive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_lod_triangle34667_no_texture_20261005.log'))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
function Require([bool]$Ok,[string]$Message) { if (-not $Ok) { throw $Message } }
function Fields([string]$Line) {
    $row = @{}
    foreach ($field in [regex]::Matches($Line,'(?:^|\s)(?<key>\w+)=(?<value>\S+)')) {
        $key = $field.Groups['key'].Value; Require (-not $row.ContainsKey($key)) "Duplicate $key"
        $row[$key] = $field.Groups['value'].Value
    }
    return $row
}
function Gate($Row,[string]$Name,[string]$Value='1') {
    Require ($Row.ContainsKey($Name) -and $Row[$Name] -ceq $Value) "Rejected $Name=$Value"
}
function Vector($Row,[string]$Name,[int]$Size) {
    Require ($Row.ContainsKey($Name)) "Missing $Name"
    $parts = $Row[$Name].Split(','); Require ($parts.Count -eq $Size) "Size $Name"
    $result = @()
    foreach ($part in $parts) {
        $value = 0.0
        Require ([double]::TryParse($part,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$value)) "Number $Name"
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) "Finite $Name"
        $result += $value
    }
    return ,$result
}
function Unique([string[]]$Lines,[string]$Pattern) {
    $rows = @($Lines | Where-Object { $_ -match $Pattern }); Require ($rows.Count -eq 1) "Unique $Pattern"
    return Fields $rows[0]
}
function Check([string[]]$Lines,[string[]]$Inputs) {
    Require (-not ($Lines -match 'FAIL:|truncated|fatal error')) 'Successful complete GPU output'
    $pass = '[PASS] Selected3526,1255 covered in both APIs; four complete same-owner clipped quads, no pixel relocation; no D3D12 debug-layer errors'
    Require (@($Lines | Where-Object { $_ -ceq $pass }).Count -eq 1) 'Completed selected/debug layer controls'
    $retainedPattern = '^WaterLodTriangle(?:Derivative|Quad|QuadDerivative|UV) frame=34667 '
    $before = @((Get-Content -LiteralPath $NoTextureArchive) | Where-Object { $_ -match $retainedPattern })
    $after = @($Lines | Where-Object { $_ -match $retainedPattern })
    Require ($before.Count -eq 72 -and $after.Count -eq 72) 'Complete independent no-texture anchor'
    for ($i=0;$i -lt 72;++$i) { Require ($before[$i] -ceq $after[$i]) 'Query enrichment leaves original geometry/gradient/quad evidence exact' }
    foreach ($entry in @(@('SelectedCoverage',4),@('Derivative',12),@('Quad',32),@('QuadDerivative',24),@('MipQuery',12),@('SharedGradient',24),@('UV',4))) {
        Require (@($Lines | Where-Object { $_ -match "^WaterLodTriangle$($entry[0]) frame=34667 " }).Count -eq $entry[1]) "Complete $($entry[0]) matrix"
    }
    $source = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'firedodo_water_literal_interpolation_test.h') -Raw
    $fixture = [regex]::Match($source,'(?s)fixtures\[0\]=\{-2,3526,1255,\{\{(?<vertices>.*?)\}\},4,1,true\};')
    Require $fixture.Success 'Explicit original selected clipped fixture'
    $values = @([regex]::Matches($fixture.Groups['vertices'].Value,'(?<number>-?\d+(?:\.\d*)?(?:[eE][+-]?\d+)?)f') |
        ForEach-Object { [single]::Parse($_.Groups['number'].Value,[Globalization.CultureInfo]::InvariantCulture) })
    Require ($values.Count -eq 60) 'Three complete captured vertex packets'
    $owner = Unique $Inputs ' : NativeWaterGLFragmentOwnership v1 frame=34667 pixel=3526,1255 '
    foreach ($field in 'accepted','mappingValid','exactOriginalStoredRGBAGated','originalGLExecutionUnobserved','compilerPerturbationNotExcluded') { Gate $owner $field }
    Gate $owner 'globalPrimitive' '23098'; Gate $owner 'draw' '8'; Gate $owner 'localPrimitive' '58'
    $pair = Unique $Inputs ' : NativeWaterFragmentOwnershipPair v1 frame=34667 region=-2 pixel=3526,1255 '
    Gate $pair 'accepted'; Gate $pair 'same'; Gate $pair 'cpuCoverageNotUsed'; Gate $pair 'parityCertified' '0'
    for ($vertex=0;$vertex -lt 3;++$vertex) {
        $clip = Unique $Inputs " : NativeWaterD3D12VertexPair v1 frame=34667 region=-2 pixel=3526,1255 primitive=23098 vertex=$vertex "
        Gate $clip 'GLCloneColorAndReferenceGated'; Gate $clip 'originalGLVertexValuesUnobserved'
        foreach ($api in 0,1) {
            $p = Vector $clip $(if ($api) {'nativeClip'} else {'glClip'}) 4
            for ($c=0;$c -lt 4;++$c) { Require ([single]$p[$c] -eq $values[20*$vertex+4*$api+$c]) 'Unchanged captured input clip bits' }
        }
        for ($wave=0;$wave -lt 3;++$wave) {
            $uv = Unique $Inputs " : NativeWaterVertexWavePair v1 frame=34667 region=-2 pixel=3526,1255 primitive=23098 vertex=$vertex wave=$wave "
            foreach ($field in 'vertexUVExact','originalRawAndFreshCoordinateColorGated','originalGLVertexValuesUnobserved') { Gate $uv $field }
            foreach ($api in 0,1) {
                $p = Vector $uv $(if ($api) {'nativeVertexUV'} else {'glVertexUV'}) 2
                for ($c=0;$c -lt 2;++$c) { Require ([single]$p[$c] -eq $values[20*$vertex+8+6*$api+2*$wave+$c]) 'Unchanged captured input UV bits' }
            }
        }
    }
    $lod = @(@('0,-0.2421875,0,0','0,-0.2421875,0,0'),
        @('4.24609375,4.24609375,4.24609375,4.24609375','4.24609375,4.24609375,4.24609375,4.24609375'),
        @('2.078125,2.078125,2.078125,2.078125','2.07421875,2.07421875,2.07421875,2.07421875'))
    for ($combination=0;$combination -lt 4;++$combination) {
        $coverage = Unique $Lines "^WaterLodTriangleSelectedCoverage frame=34667 combination=$combination "
        foreach ($field in 'glCovered','nativeCovered','bothCovered','selectedDerivativeMeasured','capturedVerticesUnchanged','emittedClipsExact',
            'originalGLVertexValuesUnobserved','originalNativeRasterPSOUnobserved') { Gate $coverage $field }
        Gate $coverage 'pixel' '3526,1255'; Gate $coverage 'actualPrivateOwner' '23098'; Gate $coverage 'productionAccepted' '0'
        for ($vertex=0;$vertex -lt 3;++$vertex) {
            foreach ($api in 'GL','D3D12') {
                $nativeClip = $combination -in 1,3
                $offset = 20*$vertex + $(if($nativeClip) {4} else {0})
                $expected = [single[]]@($values[$offset..($offset+3)])
                if($api -ceq 'GL' -and $nativeClip) { $expected[2] = [single](2*$expected[2]-$expected[3]) }
                if($api -ceq 'D3D12' -and -not $nativeClip) { $expected[2] = [single]([single]($expected[2]+$expected[3])*.5) }
                $emitted = Unique $Lines "^WaterLiteralVertex region=-2 variant=$combination setup=0 api=$api vertex=$vertex "
                Gate $emitted 'geometryStage' '0'; Gate $emitted 'hiddenRasterVertexUnobserved'
                $actual = Vector $emitted 'observedClip' 4
                for ($c=0;$c -lt 4;++$c) { Require ([single]$actual[$c] -eq $expected[$c]) 'Exact uploaded/emitted clip including explicit depth convention' }
            }
        }
        for ($wave=0;$wave -lt 3;++$wave) {
            $row = Unique $Lines "^WaterLodTriangleDerivative frame=34667 combination=$combination wave=$wave "
            Gate $row 'pixel' '3526,1255'; Gate $row 'selectedCapturePixel'; Gate $row 'derivativeOrigin' 'bottom-left'
            Gate $row 'glDefaultEqualsFine'; Gate $row 'nativeDefaultEqualsFine'; Gate $row 'nativeDefaultEqualsCoarse'; Gate $row 'glDefaultEqualsCoarse' '0'
            Gate $row 'productionAccepted' '0'; Gate $row 'originalShaderUnobserved'
            foreach ($api in 'gl','native') {
                $null = Vector $row "${api}Default" 4; $null = Vector $row "${api}Fine" 4; $null = Vector $row "${api}Coarse" 4
                Gate $row "${api}Fine" $row["${api}Default"]
            }
            $live = Unique $Inputs " : NativeWaterNormalGradientObservation v1 frame=34667 region=-2 pixel=3526,1255 wave=$wave "
            Gate $live 'accepted'; $liveGradient = Vector $live 'defaultDXDY' 4; $actualGradient = Vector $row 'nativeDefault' 4
            for ($c=0;$c -lt 4;++$c) { Require ($actualGradient[$c] -eq $(if($c -ge 2) {-$liveGradient[$c]} else {$liveGradient[$c]})) 'Native derivative equals live bits with explicit origin remap' }
            foreach ($api in 'GL','D3D12') {
                $quad = Unique $Lines "^WaterLodTriangleQuadDerivative frame=34667 combination=$combination api=$api wave=$wave "
                Gate $quad 'selectedBottomLeftRow' '1'; Gate $quad 'coarseBottomLeftRow' $(if($api -ceq 'GL') {'0'} else {'1'})
                foreach ($field in 'measuredFineVsQuad','measuredCoarseVsOwnRowQuad','measuredDefaultVsFineQuad','productionAccepted') { Gate $quad $field '0' }
                Gate $quad 'coveredPixels' '4'; Gate $quad 'quadPixelStorageNotDerivativeOracle'
                Gate $quad 'quadFine' $row[$(if($api -ceq 'GL') {'glFine'} else {'nativeFine'})]
            }
            $query = Unique $Lines "^WaterLodTriangleMipQuery frame=34667 combination=$combination wave=$wave "
            Gate $query 'glClampedUnclampedImplicitFineLod' $lod[$wave][0]; Gate $query 'nativeClampedUnclampedImplicitFineLod' $lod[$wave][1]
            Gate $query 'textureExtent' '256,256'; Gate $query 'levels' '9'; Gate $query 'format' 'RGBA32F'
            Gate $query 'syntheticConstantDyadicMips'; Gate $query 'originalNormalTextureNotReplayed'; Gate $query 'productionAccepted' '0'
            foreach ($inputKind in 'GL','native') {
                $sample = Unique $Lines "^WaterLodTriangleSharedGradient frame=34667 combination=$combination wave=$wave source=$inputKind "
                $red = if($wave -eq 0) {'0'} elseif($wave -eq 1) {'0.53076171875'} elseif($inputKind -ceq 'GL') {'0.259765625'} else {'0.25927734375'}
                Gate $sample 'glRGBA' "$red,0,0,1"; Gate $sample 'nativeRGBA' "$red,0,0,1"
                foreach ($field in 'exactSharedGradientRGBA','nativeDySignRemapped','syntheticConstantDyadicMips','originalNormalTextureNotReplayed') { Gate $sample $field }
                Gate $sample 'productionAccepted' '0'; Gate $sample 'sharedUV' '.375,.625'
            }
        }
        foreach ($api in 'GL','D3D12') {
            for ($corner=0;$corner -lt 4;++$corner) {
                $q = Unique $Lines "^WaterLodTriangleQuad frame=34667 combination=$combination api=$api corner=$corner "
                Gate $q 'pixel' "$((3526+($corner%2))),$((1254+[Math]::Floor($corner/2)))"
                Gate $q 'covered'; Gate $q 'sameInteriorPixelExact'; Gate $q 'originalShaderUnobserved'; Gate $q 'productionAccepted' '0'
                $null = Vector $q 'uv' 6
            }
        }
    }
    $observer = Unique $Inputs ' : NativeWaterObserverFactorSummary v18 frame=34667 '
    Gate $observer 'fullObserverExactOriginalRGBA' '0'; Gate $observer 'originalBaselineAccepted' '0'; Gate $observer 'productionAccepted' '0'
}
$lines = @(Get-Content -LiteralPath $Archive); $inputs = @(Get-Content -LiteralPath $InputArchive)
Check $lines $inputs
$rejected = 0
foreach ($case in @(
    @('WaterLodTriangleSelectedCoverage','bothCovered=1','bothCovered=0'),
    @('WaterLiteralVertex','observedClip=22.280658721923828','observedClip=22'),
    @('WaterLodTriangleSelectedCoverage','selectedDerivativeMeasured=1','selectedDerivativeMeasured=0'),
    @('WaterLodTriangleDerivative','selectedCapturePixel=1','selectedCapturePixel=0'),
    @('WaterLodTriangleDerivative','nativeDefault=-0.00060717761516571045','nativeDefault=NaN'),
    @('WaterLodTriangleQuad','covered=1','covered=0'),
    @('WaterLodTriangleQuadDerivative','measuredFineVsQuad=0','measuredFineVsQuad=0.001'),
    @('WaterLodTriangleMipQuery','originalNormalTextureNotReplayed=1','originalNormalTextureNotReplayed=0'),
    @('WaterLodTriangleSharedGradient','exactSharedGradientRGBA=1','exactSharedGradientRGBA=0'),
    @('WaterLodTriangleSharedGradient','glRGBA=0,0,0,1','glRGBA=0,0,0,0'),
    @('WaterLodTriangleSharedGradient','nativeDySignRemapped=1','nativeDySignRemapped=0'),
    @('WaterLodTriangleMipQuery','productionAccepted=0','productionAccepted=1')
)) {
    $target = @($lines | Where-Object { $_ -match $(if($case[0] -ceq 'WaterLiteralVertex') {'^WaterLiteralVertex region=-2 '} else {"^$($case[0]) frame=34667 "}) })[0]
    $changed = $target.Replace($case[1],$case[2]); Require ($changed -cne $target) 'Effective mutation'; $failed = $false
    try { Check @($lines | ForEach-Object { if($_ -ceq $target) {$changed} else {$_} }) $inputs } catch { $failed = $true }
    Require $failed "Rejected false $($case[0])"; ++$rejected
}
foreach ($kind in 'WaterLodTriangleQuad','WaterLodTriangleMipQuery','WaterLodTriangleSharedGradient') {
    $target = @($lines | Where-Object { $_ -match "^$kind frame=34667 " })[0]; $failed = $false
    try { Check @($lines | Where-Object { $_ -cne $target }) $inputs } catch { $failed = $true }
    Require $failed "Missing $kind is not agreement"
}
Write-Output '[PASS] frame34667 original selected3526,1255: captured actual private owner23098, unchanged three-vertex clip/UV inputs, four clipped combinations, 32 covered quad pixels'
Write-Output '[PASS] 12 derivatives and 24 own-quad controls; native gradients match live bits, default=fine; no selected pixel relocation or original shader parity claim'
Write-Output '[PASS] 12 synthetic mip queries reproduce live LODs; all24 identical-input GL/native gradient samples exact, wave2 GL-input2.078125 versus native-input2.07421875 in both APIs'
Write-Output "[PASS] $rejected false evidence mutations and three missing-row negatives rejected; RGBA32F dyadic fixture only, original normal texture and original full observer not certified"
