# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Executable = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-water-refraction-base-disassembly.exe'))
$ErrorActionPreference='Stop'
function Get-RefractionStreamHash($lines) {
    $sha=[Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes(($lines -join "`n")))).Replace('-','')
    } finally { $sha.Dispose() }
}
$guard=@(& $Executable refraction-base-source-test)
if($LASTEXITCODE -ne 0 -or $guard.Count -ne 1 -or $guard[0] -cne 'OfflineWaterRefractionBaseSourceTest policies=3 exactFirstAssignment=1 defaultImmutable=1 atomicGuards=1 symbolCollisionRejected=1 deviceCreated=0 gpuSubmitted=0') { throw 'Atomic base-color guard failed' }
Write-Output $guard[0]
# Frozen whole UTF-8 disassembly/metadata stream digests, LF-separated without a
# terminal newline. No register normalization or opcode-only comparison.
$expectedHashes=@{
    'original baseline'='49D8A58453EC0162E7CA59C65C64952D5A3D34A6B11B987927B9E9B9238E29AF'
    'original color-refraction-base-mad'='47C779986219B0D7FE68C1565A86216BF53FE5FF6682683F82387A3F4E8C7987'
    'original color-refraction-base-precise'='260F29F6D99AB83818EDC702E8A2C3F0B9F53BB2F7CF688CF9A3C90B46752F0D'
    'original color-refraction-base-zero'='F41522D0C4D4BDD725B41C80112AC7384897247C8EE06AC49CB4A44B6C98989D'
    'noexports baseline'='3A4570C126C139033EBE3541EB18D0557EB4E52476CF5770F98F3567D07631B2'
    'noexports color-refraction-base-mad'='77A3D27D0B22D05BCCEBE15AD78A135ACE719CC146ABBAA9EA255BFF614C9A40'
    'noexports color-refraction-base-precise'='18E95EE4605AEDDD2CACB1DF7230450FB3A9886E49A9B7BB07E17D8C01EFE7D3'
    'noexports color-refraction-base-zero'='08D8847B266338E964DDCD672DC7A391F4B1774FF7367B23E0CF25FDA6CFA446'
    'bit4 baseline'='156666FC26D07DED91FD0F8294980FD59A49FC476EA7E07178BA55A971D6D132'
    'bit4 color-refraction-base-mad'='165730FD8BFAEE3B7A9819E52E2198409B5EDE2C48BE3220D17BCEE43A7A692B'
    'bit4 color-refraction-base-precise'='141347362DECE8CAAA4E4E3A41B7C0CA67B2BDCEF0677DB6BE6B73170BFF7F37'
    'bit4 color-refraction-base-zero'='B193C0322F7766AA915043148632FF99378580ED5983C619F8F7748569E89E4E'
    'zero baseline'='BDC78C025999CF1941FC8FB932A4F51199ABDBFCBA92AA50BE432454EED52C50'
    'zero color-refraction-base-mad'='9849AEBF7C52AEF96EFEA2412747992EDDD2A56667A35E4FA87995D3BB657F42'
    'zero color-refraction-base-precise'='FB01C64AFA547E7385A53CB043A873CDB63ECCE6985BE86F2FA4084738185E56'
    'zero color-refraction-base-zero'='9DA31B932225F71A667B1665A1FFDDC76C2B684BCDC8398B1FE82149C6BA2122'
    'full baseline'='27843287676D43E285BD33FB082421178EBCEDEFB665F121F6CDF6FF75F88503'
    'full color-refraction-base-mad'='AA30BC3299374411277237D1DA40CCC38CD49D2953C86F4C5CEA24F48C058153'
    'full color-refraction-base-precise'='BE1856DFB908BC65FD46AEC78F19E477F29C05E97BF8B5F2A41CB3F1A5E9FED2'
    'full color-refraction-base-zero'='F0743412BC9C8635C97A1895A3BB7C209A15E88F7096CE443753B4C6BB0D154D'
}
$expectedStats=@{
    'original color-refraction-base-mad'=@(1767,1600,0)
    'original color-refraction-base-precise'=@(1876,1876,1462)
    'original color-refraction-base-zero'=@(1768,1557,0)
    'noexports color-refraction-base-mad'=@(1767,1600,0)
    'noexports color-refraction-base-precise'=@(1876,1876,1462)
    'noexports color-refraction-base-zero'=@(1768,1557,0)
    'bit4 color-refraction-base-mad'=@(1762,1598,0)
    'bit4 color-refraction-base-precise'=@(1871,1870,1462)
    'bit4 color-refraction-base-zero'=@(1764,1557,0)
    'zero color-refraction-base-mad'=@(1761,1597,0)
    'zero color-refraction-base-precise'=@(1871,1870,1463)
    'zero color-refraction-base-zero'=@(1760,1597,0)
    'full color-refraction-base-mad'=@(1755,1196,0)
    'full color-refraction-base-precise'=@(1865,1864,1462)
    'full color-refraction-base-zero'=@(1755,1545,0)
}
$modes=@('original','noexports','bit4','zero','full')
$policies=@('color-refraction-base-mad','color-refraction-base-precise','color-refraction-base-zero')
foreach($mode in $modes) {
    $baseline=@(& $Executable $mode)
    if($LASTEXITCODE -ne 0 -or $baseline[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Incomplete base stream' }
    $baseHash=Get-RefractionStreamHash $baseline
    if($baseHash -cne $expectedHashes["$mode baseline"]) { throw 'Immutable unqualified default changed' }
    $baseInstructions=@($baseline | Where-Object { $_ -match '^\s*\d+:' })
    foreach($policy in $policies) {
        $candidate=@(& $Executable $mode $policy)
        if($LASTEXITCODE -ne 0 -or $candidate[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1" -or
            $candidate[0] -notmatch "colorPolicy=$policy baselineBytecodeExact=0 strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$") { throw 'Compile policy/completeness changed' }
        $candidateHash=Get-RefractionStreamHash $candidate
        if($candidateHash -cne $expectedHashes["$mode $policy"]) { throw 'Frozen whole literal compiler stream changed' }
        $instructions=@($candidate | Where-Object { $_ -match '^\s*\d+:' })
        $changes=0
        for($i=0;$i -lt [Math]::Max($instructions.Count,$baseInstructions.Count);++$i) {
            $a=if($i -lt $instructions.Count) { $instructions[$i] } else { $null }
            $b=if($i -lt $baseInstructions.Count) { $baseInstructions[$i] } else { $null }
            if($a -cne $b) { ++$changes }
        }
        $precise=@($instructions | Where-Object { $_ -match '\[precise' }).Count
        $expected=$expectedStats["$mode $policy"]
        if($instructions.Count -ne $expected[0] -or $changes -ne $expected[1] -or $precise -ne $expected[2]) { throw 'Compiler footprint changed' }
        Write-Output $candidate[0]
        Write-Output "OfflineWaterRefractionBase mode=$mode policy=$policy instructions=$($instructions.Count) literalPositionDifferences=$changes preciseInstructions=$precise fullStreamSHA256=$candidateHash baselineSHA256=$baseHash sourceAssignmentCount=1 actualInstructionLocalityUnproven=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0"
    }
}
foreach($arguments in @(
    @('original','color-refraction-base-mad','precise-diffuse'),
    @('original','color-refraction-base-precise','color-shoreline-mad'),
    @('precision-base','color-refraction-base-mad'),
    @('wave-precision-base','color-refraction-base-precise'),
    @('original','color-refraction-base-invalid'))) {
    $ErrorActionPreference='Continue'
    $ignored=@(& $Executable @arguments 2>&1)
    $code=$LASTEXITCODE
    $ErrorActionPreference='Stop'
    if($code -ne 2) { throw 'Invalid/combined base-color policy accepted' }
}
Write-Output 'OfflineWaterRefractionBase modes=5 policies=3 atomicGuards=1 complete=1 defaultFrozen=1 noRegisterNormalization=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'
