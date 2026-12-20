# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param(
    [string]$Archive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_lod_triangle37938_tests_20261005.log'),
    [string]$InputArchive = (Join-Path $PSScriptRoot '../../../doc/firedodo_water_lod_triangle37938_input.log'))
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$fixtureSource = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'firedodo_water_literal_interpolation_test.h') -Raw
$fixtureBlock = [regex]::Match($fixtureSource,'(?s)fixtures\[0\]=\{12,708,1631,\{\{(?<vertices>.*?)\}\}\};')
if (-not $fixtureBlock.Success) { throw 'Missing explicitly separate interior fixture' }
$fixtureValues = @([regex]::Matches($fixtureBlock.Groups['vertices'].Value,'(?<number>-?\d+(?:\.\d*)?(?:[eE][+-]?\d+)?)f') |
    ForEach-Object { [single]::Parse($_.Groups['number'].Value,[Globalization.CultureInfo]::InvariantCulture) })
if ($fixtureValues.Count -ne 60) { throw 'Complete three-vertex clip/UV fixture required' }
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
    $values = @()
    foreach ($part in $parts) {
        $value = 0.0
        Require ([double]::TryParse($part,[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture,[ref]$value)) "Number $Name"
        Require (-not [double]::IsNaN($value) -and -not [double]::IsInfinity($value)) "Finite $Name"
        $values += $value
    }
    return ,$values
}
function Check([string[]]$Lines,[string[]]$Inputs) {
    Require (@($Lines | Where-Object { $_ -match '^\[PASS\] Selected708,1629 coverage recorded separately;.*no D3D12 debug-layer errors$' }).Count -eq 1) 'Completed bounded/debug-layer suite'
    $coverage = @($Lines | Where-Object { $_ -match '^WaterLodTriangleSelectedCoverage frame=37938 ' })
    $derivatives = @($Lines | Where-Object { $_ -match '^WaterLodTriangleDerivative frame=37938 ' })
    $quads = @($Lines | Where-Object { $_ -match '^WaterLodTriangleQuad frame=37938 ' })
    $quadDerivatives = @($Lines | Where-Object { $_ -match '^WaterLodTriangleQuadDerivative frame=37938 ' })
    Require ($coverage.Count -eq 4 -and $derivatives.Count -eq 12 -and $quads.Count -eq 32 -and $quadDerivatives.Count -eq 24) 'Complete four-combination matrix'
    $identities = @{}; $maximum = 0.0
    foreach ($line in $coverage) {
        $row = Fields $line; Require ($row.combination -match '^[0-3]$') 'Bounded coverage combination'
        Require (-not $identities.ContainsKey($row.combination)) 'Unique coverage'; $identities[$row.combination] = $true
        Gate $row 'pixel' '708,1629'; Gate $row 'separateInteriorPixel' '708,1631'
        foreach ($name in @('capturedVerticesUnchanged','emittedClipsExact','failedCoverageIsNotAgreement',
            'originalGLVertexValuesUnobserved','originalNativeRasterPSOUnobserved')) { Gate $row $name }
        foreach ($name in @('glCovered','bothCovered','selectedDerivativeMeasured','productionAccepted')) { Gate $row $name '0' }
        Gate $row 'nativeCovered' $(if ([int]$row.combination % 2) {'1'} else {'0'})
    }
    $identities = @{}
    foreach ($line in $derivatives) {
        $row = Fields $line; Require ($row.combination -match '^[0-3]$' -and $row.wave -match '^[0-2]$') 'Bounded derivative'
        $key = "$($row.combination)/$($row.wave)"; Require (-not $identities.ContainsKey($key)) 'Unique derivative'; $identities[$key] = $true
        Gate $row 'pixel' '708,1631'; Gate $row 'selectedCapturePixel' '0'; Gate $row 'originalShaderUnobserved'
        Gate $row 'productionAccepted' '0'; Gate $row 'derivativeOrigin' 'bottom-left'
        foreach ($name in @('glDefaultEqualsFine','nativeDefaultEqualsFine','nativeDefaultEqualsCoarse')) { Gate $row $name }
        Gate $row 'glDefaultEqualsCoarse' '0'
        $gd = Vector $row 'glDefault' 4; $nd = Vector $row 'nativeDefault' 4
        foreach ($name in @('glFine','nativeFine','glCoarse','nativeCoarse')) { $null = Vector $row $name 4 }
        Require ($row.glDefault -ceq $row.glFine -and $row.nativeDefault -ceq $row.nativeFine -and $row.nativeDefault -ceq $row.nativeCoarse) 'Measured default relations'
        Require ($row.glDefault -cne $row.glCoarse) 'GL explicit coarse is not GL default at interior'
        for ($c=0;$c -lt 4;++$c) { $maximum = [Math]::Max($maximum,[Math]::Abs($gd[$c]-$nd[$c])) }
    }
    # Recorded observation bound, not a relaxed production acceptance tolerance.
    Require ($maximum -eq 0.00002288818359375) 'Interior observation maximum, not selected-point residual'
    $identities = @{}
    foreach ($line in $quads) {
        $row = Fields $line; Require ($row.combination -match '^[0-3]$' -and $row.corner -match '^[0-3]$' -and $row.api -cmatch '^(GL|D3D12)$') 'Bounded quad'
        $key = "$($row.combination)/$($row.api)/$($row.corner)"; Require (-not $identities.ContainsKey($key)) 'Unique quad'; $identities[$key] = $true
        $corner = [int]$row.corner; Gate $row 'pixel' "$((708+($corner%2))),$((1630+[Math]::Floor($corner/2)))"
        foreach ($name in @('covered','sameInteriorPixelExact','originalShaderUnobserved')) { Gate $row $name }
        Gate $row 'productionAccepted' '0'; $null = Vector $row 'uv' 6
    }
    $identities = @{}
    foreach ($line in $quadDerivatives) {
        $row = Fields $line; Require ($row.combination -match '^[0-3]$' -and $row.wave -match '^[0-2]$' -and $row.api -cmatch '^(GL|D3D12)$') 'Bounded quad derivative'
        $key = "$($row.combination)/$($row.api)/$($row.wave)"; Require (-not $identities.ContainsKey($key)) 'Unique quad derivative'; $identities[$key] = $true
        Gate $row 'selectedBottomLeftRow' '1'; Gate $row 'coarseBottomLeftRow' $(if($row.api -ceq 'GL') {'0'} else {'1'})
        Gate $row 'coveredPixels' '4'; Gate $row 'quadPixelStorageNotDerivativeOracle'
        foreach ($name in @('measuredFineVsQuad','measuredCoarseVsOwnRowQuad','measuredDefaultVsFineQuad','productionAccepted')) { Gate $row $name '0' }
        $null = Vector $row 'quadFine' 4; $null = Vector $row 'quadCoarse' 4
    }
    $captured = @($Inputs | Where-Object { $_ -match ' : NativeWaterD3D12VertexPair v1 frame=37938 region=12 pixel=708,1629 ' })
    Require ($captured.Count -eq 3) 'Three archived captured vertices'
    $capturedWaves = @($Inputs | Where-Object { $_ -match ' : NativeWaterVertexWavePair v1 frame=37938 region=12 pixel=708,1629 ' })
    Require ($capturedWaves.Count -eq 9) 'Three waves at each captured vertex'
    for($corner=0;$corner -lt 3;++$corner) {
        $clipLines = @($captured | Where-Object { $_ -match " vertex=$corner " }); Require ($clipLines.Count -eq 1) 'Unique captured clip'
        $clipRow = Fields $clipLines[0]
        foreach($apiIndex in @(0,1)) {
            $clip = Vector $clipRow $(if($apiIndex) {'nativeClip'} else {'glClip'}) 4
            for($c=0;$c -lt 4;++$c) { Require ([single]$clip[$c] -eq $fixtureValues[20*$corner+4*$apiIndex+$c]) 'Unchanged source fixture clip' }
        }
        for($wave=0;$wave -lt 3;++$wave) {
            $waveLines = @($capturedWaves | Where-Object { $_ -match " vertex=$corner wave=$wave " }); Require ($waveLines.Count -eq 1) 'Unique captured wave'
            $waveRow = Fields $waveLines[0]
            Gate $waveRow 'primitive' '22580'; Gate $waveRow 'GLPrimitiveIsCPUHypothesis'
            foreach($apiIndex in @(0,1)) {
                $uv = Vector $waveRow $(if($apiIndex) {'nativeVertexUV'} else {'glVertexUV'}) 2
                for($c=0;$c -lt 2;++$c) { Require ([single]$uv[$c] -eq $fixtureValues[20*$corner+8+6*$apiIndex+2*$wave+$c]) 'Unchanged source fixture UV' }
            }
        }
    }
    $emitted = @($Lines | Where-Object { $_ -match '^WaterLiteralVertex region=12 variant=[0-3] setup=0 ' })
    Require ($emitted.Count -eq 24) 'Both APIs, four combinations, three unchanged clip vertices'
    $identities = @{}
    foreach ($line in $emitted) {
        $row = Fields $line; Require ($row.vertex -match '^[0-2]$' -and $row.api -cmatch '^(GL|D3D12)$') 'Bounded emitted vertex'
        $key = "$($row.variant)/$($row.api)/$($row.vertex)"; Require (-not $identities.ContainsKey($key)) 'Unique emitted vertex'; $identities[$key] = $true
        $input = @($captured | Where-Object { $_ -match " vertex=$($row.vertex) " }); Require ($input.Count -eq 1) 'Unique source vertex'
        $source = Fields $input[0]
        Gate $source 'primitive' '22580'; Gate $source 'sameFragmentPrimitive'; Gate $source 'fragmentOwnershipValid'
        Gate $source 'originalGLVertexValuesUnobserved'; Gate $source 'originalNativeRasterPSOUnobserved'
        $variant = [int]$row.variant; $ownNativeClip = $variant -eq 1 -or $variant -eq 3
        $reference = Vector $source $(if($ownNativeClip) {'nativeClip'} else {'glClip'}) 4
        $expected = @($reference | ForEach-Object { [single]$_ })
        if($row.api -ceq 'D3D12' -and -not $ownNativeClip) { $expected[2] = [single]([single]($expected[2]+$expected[3])*[single]0.5) }
        if($row.api -ceq 'GL' -and $ownNativeClip) { $expected[2] = [single]([single]([single]2*$expected[2])-$expected[3]) }
        $actual = Vector $row 'observedClip' 4
        for($c=0;$c -lt 4;++$c) {
            Require ([BitConverter]::ToInt32([BitConverter]::GetBytes([single]$actual[$c]),0) -eq
                [BitConverter]::ToInt32([BitConverter]::GetBytes($expected[$c]),0)) 'Exact archived uploaded/emitted clip bits'
        }
    }
}
$lines = @(Get-Content -LiteralPath $Archive); $inputs = @(Get-Content -LiteralPath $InputArchive)
Check $lines $inputs
$coverageSource = @($lines | Where-Object { $_ -match '^WaterLodTriangleSelectedCoverage frame=37938 combination=1 ' })[0]
$derivativeSource = @($lines | Where-Object { $_ -match '^WaterLodTriangleDerivative frame=37938 combination=1 wave=0 ' })[0]
$quadSource = @($lines | Where-Object { $_ -match '^WaterLodTriangleQuad frame=37938 combination=1 api=GL corner=0 ' })[0]
$rejected=0
foreach($case in @(
    @($coverageSource,'glCovered=0','glCovered=1'),
    @($coverageSource,'selectedDerivativeMeasured=0','selectedDerivativeMeasured=1'),
    @($coverageSource,'emittedClipsExact=1','emittedClipsExact=0'),
    @($coverageSource,'failedCoverageIsNotAgreement=1','failedCoverageIsNotAgreement=0'),
    @($derivativeSource,'pixel=708,1631','pixel=708,1629'),
    @($derivativeSource,'glDefaultEqualsCoarse=0','glDefaultEqualsCoarse=1'),
    @($derivativeSource,'glDefaultEqualsFine=1','glDefaultEqualsFine=0'),
    @($quadSource,'covered=1','covered=0'),
    @($quadSource,'productionAccepted=0','productionAccepted=1')
)) {
    $changed = $case[0].Replace($case[1],$case[2]); Require ($changed -cne $case[0]) 'Effective negative'
    $failed=$false
    try { Check @($lines | ForEach-Object { if($_ -ceq $case[0]) {$changed} else {$_} }) $inputs } catch { $failed=$true }
    Require $failed "Rejected false evidence $($case[1])"; ++$rejected
}
$failed=$false
try { Check @($lines | Where-Object { $_ -cne $quadSource }) $inputs } catch { $failed=$true }
Require $failed 'Missing covered pixel is unavailable, not agreement'
Write-Output '[PASS] Four original edge coverage controls: GL uncovered, native own-clip covered; 24 unchanged uploaded/emitted clip vertices; original GL owner still unobserved'
Write-Output '[PASS] Separate interior708,1631: 12 default/fine/coarse observations, 32 covered quad pixels, 24 exact own-quad derivative controls; maximum API derivative delta .00002288818359375'
Write-Output '[PASS] GL interior default=fine, not coarse; native default=fine=coarse at this lane; no selected-point derivative or original-production parity claim'
Write-Output "[PASS] $rejected false coverage/identity/convention/production mutations plus missing-quad negative rejected"
