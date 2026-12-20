# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
# Observation-only analysis of bounded, retired normal controls. No viewer,
# texture sampling, production input injection or implicit-footprint oracle.
Set-StrictMode -Version Latest

function Get-WaterNormalLodReport {
    [CmdletBinding()]
    param([Parameter(Mandatory)][string[]]$Lines,
          [Parameter(Mandatory)][uint64]$Frame)

    function Read-Number([string]$Text) {
        $value = 0.0
        if (-not [double]::TryParse($Text, [Globalization.NumberStyles]::Float,
                [Globalization.CultureInfo]::InvariantCulture, [ref]$value) -or
            [double]::IsNaN($value) -or [double]::IsInfinity($value)) {
            throw "Nonfinite or invalid number: $Text"
        }
        return $value
    }
    function Read-Vector($Row, [string]$Field) {
        if (-not $Row.ContainsKey($Field)) { throw "Missing $Field" }
        $parts = $Row[$Field].Split(',')
        if ($parts.Length -ne 3) { throw "Expected three components: $Field" }
        return ,([double[]]@($parts | ForEach-Object { Read-Number $_ }))
    }
    function Need($Row, [string]$Field, [string]$Value) {
        if (-not $Row.ContainsKey($Field) -or $Row[$Field] -cne $Value) {
            throw "Missing or rejected gate: $Field=$Value"
        }
    }
    function Is-Zero([double[]]$Vector) {
        return @($Vector | Where-Object { $_ -ne 0 }).Length -eq 0
    }
    function Equal-Vector([double[]]$A, [double[]]$B) {
        for ($c = 0; $c -lt 3; ++$c) { if ($A[$c] -ne $B[$c]) { return $false } }
        return $true
    }
    # Algebra tolerance ONLY for parsing/summing logged double observations.
    # This is not a color, guard, interpolation or rendering acceptance limit.
    function Need-Algebra([double]$A, [double]$B) {
        if ([Math]::Abs($A - $B) -gt 1e-15 * [Math]::Max(1.0, [Math]::Max([Math]::Abs($A), [Math]::Abs($B)))) {
            throw 'Observed algebra does not close'
        }
    }
    $points = @{}; $paths = @{}; $samples = @{}; $summaries = @{}
    foreach ($line in $Lines) {
        if ($line -notmatch ' : (?<kind>NativeWaterNativeLodNormalSample|NativeWaterNativeLodNormalPoint|NativeWaterNativeLodNormalSummary|NativeWaterWavePath|NativeWaterWavePathSummary) v1 (?<fields>.*)$') { continue }
        $kind = $Matches.kind; $fields = $Matches.fields; $row = @{}
        foreach ($match in [regex]::Matches($fields, '(?:^|\s)(?<key>\w+)=(?<value>\S+)')) {
            if ($row.ContainsKey($match.Groups['key'].Value)) { throw 'Duplicate field' }
            $row[$match.Groups['key'].Value] = $match.Groups['value'].Value
        }
        Need $row 'frame' "$Frame"
        Need $row 'diagnosticOnly' '1'; Need $row 'parityCertified' '0'
        if ($kind.EndsWith('Summary')) {
            if ($summaries.ContainsKey($kind)) { throw 'Duplicate summary' }
            $summaries[$kind] = $row; continue
        }
        if (-not $row.ContainsKey('pixel') -or $row.pixel -notmatch '^\d+,\d+$' -or
            -not $row.ContainsKey('region') -or $row.region -notmatch '^-?\d+$') { throw 'Missing point identity' }
        $identity = "$($row.region):$($row.pixel)"
        switch ($kind) {
            'NativeWaterNativeLodNormalPoint' {
                if ($points.ContainsKey($identity)) { throw 'Duplicate LOD point' }
                $points[$identity] = $row
            }
            'NativeWaterWavePath' {
                if ($paths.ContainsKey($identity)) { throw 'Duplicate wave path' }
                $paths[$identity] = $row
            }
            'NativeWaterNativeLodNormalSample' {
                if (-not $row.ContainsKey('wave') -or $row.wave -notmatch '^[012]$') { throw 'Invalid wave index' }
                $key = "$identity/$($row.wave)"
                if ($samples.ContainsKey($key)) { throw 'Duplicate normal sample' }
                $samples[$key] = $row
            }
        }
    }
    if ($summaries.Count -ne 2 -or $points.Count -eq 0 -or $points.Count -gt 17 -or
        $paths.Count -ne $points.Count -or $samples.Count -ne 3 * $points.Count) { throw 'Incomplete or oversized bounded controls' }
    $summary = $summaries.NativeWaterNativeLodNormalSummary
    $pathSummary = $summaries.NativeWaterWavePathSummary
    foreach ($gate in @('pass','countsOnlyAccepted','unavailableIsNotAgreement','originalControlsRetained')) { Need $summary $gate '1' }
    Need $summary 'rejected' '0'; Need $summary 'apiSampleMismatch' '0'
    Need $summary 'remainingImplicitSampleMismatch' '0'; Need $summary 'pointBound' '17'
    Need $summary 'points' "$($points.Count)"; Need $summary 'eligible' "$($points.Count)"
    Need $summary 'samples' "$($samples.Count)"; Need $pathSummary 'points' "$($paths.Count)"
    Need $pathSummary 'bound' '17'; Need $pathSummary 'extraGpuPasses' '0'
    Need $pathSummary 'unavailableIsNotAgreement' '1'
    $expected = Read-Number $summary.expected; $skipped = Read-Number $summary.skipped
    if ($expected -ne [Math]::Truncate($expected) -or $expected -lt 1 -or $expected -gt 17 -or
        $skipped -ne [Math]::Truncate($skipped) -or $skipped -lt 0 -or $expected -ne $points.Count + $skipped) {
        throw 'Invalid eligibility accounting'
    }
    Need $pathSummary 'expected' "$($summary.expected)"; Need $pathSummary 'rejected' "$($summary.skipped)"
    $result = @(); $positive = 0; $negative = 0; $zero = 0; $ownedSource = $null
    foreach ($identity in @($points.Keys | Sort-Object)) {
        if (-not $paths.ContainsKey($identity)) { throw 'Missing paired wave path' }
        $point = $points[$identity]; $path = $paths[$identity]
        foreach ($gate in @('apiExact','nativeLiteralMatchesImplicit','sharedGlLodControlRetained','implicitFootprintNotReproduced')) { Need $point $gate '1' }
        foreach ($gate in @('apiAtGlExact','apiAtNativeExact','glLiteralMatchesImplicit','rawRasterAndFreshCoordinateColorGated','implicitFootprintNotReproduced')) { Need $path $gate '1' }
        Need $point 'epsilonUnchanged' '.05'; Need $path 'epsilonUnchanged' '.05'
        $uv = Read-Vector $path 'weightedUv'; $lod = Read-Vector $point 'weightedLodContribution'
        $prior = Read-Vector $point 'weightedPriorResidual'
        foreach ($field in @('weightedRemainingResidual','closureResidual')) {
            if (-not (Is-Zero (Read-Vector $point $field))) { throw 'Unexplained LOD residual' }
        }
        foreach ($field in @('weightedApi','weightedGlResidual')) {
            if (-not (Is-Zero (Read-Vector $path $field))) { throw 'Unexplained wave path residual' }
        }
        # Closure is a sum/subtraction of logged doubles, not a sampled value.
        # Mixed UV+LOD paths can leave a sub-double-rounding cancellation tail.
        # API and implicit sample residual gates above remain strictly zero.
        foreach ($component in (Read-Vector $path 'weightedClosureResidual')) {
            Need-Algebra $component 0.0
        }
        if (-not (Equal-Vector $lod $prior) -or -not (Equal-Vector $prior (Read-Vector $path 'weightedNativeResidual'))) {
            throw 'Paired LOD and wave path observations disagree'
        }
        $weighted = [double[]]@(0,0,0); $weights = @(.5,.2,.3); $anySampleLodChange = $false
        for ($wave = 0; $wave -lt 3; ++$wave) {
            $key = "$identity/$wave"
            if (-not $samples.ContainsKey($key)) { throw 'Missing wave sample' }
            $sample = $samples[$key]
            foreach ($gate in @('apiExact','nativeLiteralMatchesImplicit','exactUVAndMarkerRetained','rawRasterAndFreshCoordinateColorGated','blendFactorZeroRequired','implicitFootprintNotReproduced')) { Need $sample $gate '1' }
            Need $sample 'normalTexture' '0'; Need $sample 'lodSource' 'native-query-unclamped-both-apis'
            if (-not $sample.ContainsKey('source') -or $sample.source -notmatch '^[1-9]\d*$' -or
                -not $sample.ContainsKey('ownedRevision') -or $sample.ownedRevision -notmatch '^[1-9]\d*$') { throw 'Missing owned normal source' }
            $source = "$($sample.source)/$($sample.ownedRevision)"
            if ($null -eq $ownedSource) { $ownedSource = $source }
            if ($source -cne $ownedSource) { throw 'Normal source changed within controls' }
            if (-not $sample.ContainsKey('sharedNativeUV') -or $sample.sharedNativeUV.Split(',').Length -ne 2) { throw 'Missing shared native UV' }
            foreach ($component in $sample.sharedNativeUV.Split(',')) { $null = Read-Number $component }
            $gl = Read-Vector $sample 'glAtNativeLod'; $native = Read-Vector $sample 'nativeAtNativeLod'
            if (-not (Equal-Vector $gl $native) -or -not (Is-Zero (Read-Vector $sample 'nativeMinusGL')) -or
                -not (Is-Zero (Read-Vector $sample 'remainingImplicitResidual'))) { throw 'Sample API or implicit mismatch' }
            $contribution = Read-Vector $sample 'lodContribution'
            $anySampleLodChange = $anySampleLodChange -or -not (Is-Zero $contribution)
            if (-not (Equal-Vector $contribution (Read-Vector $sample 'priorImplicitResidual'))) { throw 'Sample LOD residual does not close' }
            for ($c = 0; $c -lt 3; ++$c) { $weighted[$c] += $weights[$wave] * $contribution[$c] }
            $delta = Read-Number $sample.lodDelta
            Need-Algebra $delta ((Read-Number $sample.sharedNativeUnclampedLod) - (Read-Number $sample.previousSharedGlLod))
            if ($delta -gt 0) { ++$positive } elseif ($delta -lt 0) { ++$negative } else { ++$zero }
        }
        for ($c = 0; $c -lt 3; ++$c) { Need-Algebra $weighted[$c] $lod[$c] }
        $hasUv = -not (Is-Zero $uv); $hasLod = -not (Is-Zero $lod)
        $class = if ($hasUv -and $hasLod) { 'UV+LOD' } elseif ($hasUv) { 'UV-only' } elseif ($hasLod) { 'LOD-only' } else { 'Neither' }
        # Exactness is per sample, not weighted: opposite changes can cancel.
        Need $path 'nativeLiteralMatchesImplicit' $(if ($anySampleLodChange) { '0' } else { '1' })
        $result += [pscustomobject]@{ Region = [int]$point.region; Pixel = $point.pixel; Class = $class; WeightedUV = $uv; WeightedLOD = $lod }
    }
    return [pscustomobject]@{ Frame = $Frame; Expected = [int]$expected; Accepted = $points.Count; Skipped = [int]$skipped;
        Samples = $samples.Count; PositiveLodDeltas = $positive; NegativeLodDeltas = $negative; ZeroLodDeltas = $zero;
        OwnedSource = $ownedSource; Points = $result; DiagnosticOnly = $true; ParityCertified = $false }
}
