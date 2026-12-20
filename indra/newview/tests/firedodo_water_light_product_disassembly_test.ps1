# SPDX-License-Identifier: LGPL-2.1-only
# Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
param([string]$Executable = (Join-Path $PSScriptRoot '../../../build-vc170-64/firedodo-water-light-product-disassembly.exe'))
$ErrorActionPreference='Stop'
function Get-LightStreamHash($lines) {
    $sha=[Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes(($lines -join "`n")))).Replace('-','')
    } finally { $sha.Dispose() }
}
$guard=@(& $Executable light-product-source-test)
if($LASTEXITCODE -ne 0 -or $guard.Count -ne 1 -or $guard[0] -cne 'OfflineWaterLightProductSourceTest policies=4 exactOneAssignment=1 defaultImmutable=1 atomicGuards=1 deviceCreated=0 gpuSubmitted=0') { throw 'Atomic light-product guard failed' }
Write-Output $guard[0]
# Frozen whole UTF-8 disassembly/metadata stream digests, LF-separated without a
# terminal newline. No register normalization or opcode-only comparison.
$expectedHashes=@{
    'original baseline'='49D8A58453EC0162E7CA59C65C64952D5A3D34A6B11B987927B9E9B9238E29AF'
    'noexports baseline'='3A4570C126C139033EBE3541EB18D0557EB4E52476CF5770F98F3567D07631B2'
    'bit4 baseline'='156666FC26D07DED91FD0F8294980FD59A49FC476EA7E07178BA55A971D6D132'
    'zero baseline'='BDC78C025999CF1941FC8FB932A4F51199ABDBFCBA92AA50BE432454EED52C50'
    'full baseline'='27843287676D43E285BD33FB082421178EBCEDEFB665F121F6CDF6FF75F88503'
    'original color-direct-product-grouped'='27F9D12C0786530C1080869444305CEB92D89EDDA54234A196FDEAD60D7D1825'
    'original color-reflection-product-grouped'='90078433D8808FD5558D93BAEA702E03FB11151BBD2EE1BE5EF8AC1D014D7B6F'
    'original color-direct-contribution-zero'='0E3988CC3B10E73514F1C94A617FF7959FA559F6A8A37937E5597150923D4BD0'
    'original color-reflection-contribution-zero'='CDA346A65210C4196D7421F72D327435B8EAC48AD334E3A31B63C70505CFF35A'
    'noexports color-direct-product-grouped'='6B5C43D44159C3BD2E9BC4F8D856B0ECA4AD15E898A6492F91B336FA9A6293A0'
    'noexports color-reflection-product-grouped'='C3302F4707DFCF2DF33DFC3B39E9DA1CF25B0F1F581B9387E3216FFF21197AD8'
    'noexports color-direct-contribution-zero'='3015BB97CD704F84D1EFBE3F22114D5372B2A21EEDE0FF3C2BBB011FACCAEFB4'
    'noexports color-reflection-contribution-zero'='66E4FB41F1C4B09CA1EABBC83C2E067D87FD5750C9D1421859EEE348149D667F'
    'bit4 color-direct-product-grouped'='23E31D3CD62ACC6B68F4A096880D3174DDC251821D8D1969044917B1BCD4689C'
    'bit4 color-reflection-product-grouped'='0B5C8C577219F82E022B26C2D2E3D44E312EBC0431F347DE950278014D4012F3'
    'bit4 color-direct-contribution-zero'='99B93C9EF0B194B33EF9DFCD699539F6E20A4D9B364CFAE582B17D421F31B97E'
    'bit4 color-reflection-contribution-zero'='6079F23B16C576FF09810ACF1520E08431DBB980BD94EAEC48385AA377721A12'
    'zero color-direct-product-grouped'='B3D56EAE96886EFFCDEC138C1B17D53856862001879CB7D0CCB63CCCF3EBEDDE'
    'zero color-reflection-product-grouped'='A1C5AABB102ABA2B4F45B3F24D381572A478E103A67FB2BA3CF34463D0A8071C'
    'zero color-direct-contribution-zero'='BEC27D0F635B48C55549E9787234064EF7EB3F0D0A23156E4CD6548778EBD350'
    'zero color-reflection-contribution-zero'='3945139C2E0B78922F0EB5D60E78B6F7166FBE523A21F92DE038E3D4DFFF2CEA'
    'full color-direct-product-grouped'='466AEC1D93F96B2666E3C8608D08FC4EA573A7A4C5FEC9DEB540F60F527099B7'
    'full color-reflection-product-grouped'='27AA32493BA131A0ABEB20CBCA9E1E84449D092524800FC6F0AC36628C442325'
    'full color-direct-contribution-zero'='F575C6E6593BD7282A59AE8DECB773DFFF3C4C2C123C5352AD6E975627E0848C'
    'full color-reflection-contribution-zero'='FCDE9A0D392A772356AB3593C1EC9AE44EA0CEF2594505025AFE4471FEA0A28B'
}
$expectedStats=@{
    'original color-direct-product-grouped'=@(1768,2,0)
    'original color-reflection-product-grouped'=@(1768,4,0)
    'original color-direct-contribution-zero'=@(1765,1545,0)
    'original color-reflection-contribution-zero'=@(1676,1504,0)
    'noexports color-direct-product-grouped'=@(1768,2,0)
    'noexports color-reflection-product-grouped'=@(1768,4,0)
    'noexports color-direct-contribution-zero'=@(1765,1545,0)
    'noexports color-reflection-contribution-zero'=@(1676,1504,0)
    'bit4 color-direct-product-grouped'=@(1764,2,0)
    'bit4 color-reflection-product-grouped'=@(1764,4,0)
    'bit4 color-direct-contribution-zero'=@(1760,1522,0)
    'bit4 color-reflection-contribution-zero'=@(1669,1629,0)
    'zero color-direct-product-grouped'=@(1762,2,0)
    'zero color-reflection-product-grouped'=@(1762,2,0)
    'zero color-direct-contribution-zero'=@(1754,1349,0)
    'zero color-reflection-contribution-zero'=@(1665,1627,0)
    'full color-direct-product-grouped'=@(1755,2,0)
    'full color-reflection-product-grouped'=@(1755,2,0)
    'full color-direct-contribution-zero'=@(1123,1657,0)
    'full color-reflection-contribution-zero'=@(1659,1621,0)
}
$modes=@('original','noexports','bit4','zero','full')
$policies=@('color-direct-product-grouped','color-reflection-product-grouped','color-direct-contribution-zero','color-reflection-contribution-zero')
foreach($mode in $modes) {
    $baseline=@(& $Executable $mode)
    if($LASTEXITCODE -ne 0 -or $baseline[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1") { throw 'Incomplete base stream' }
    $baseHash=Get-LightStreamHash $baseline
    if($baseHash -cne $expectedHashes["$mode baseline"]) { throw 'Immutable unqualified default changed' }
    $baseInstructions=@($baseline | Where-Object { $_ -match '^\s*\d+:' })
    foreach($policy in $policies) {
        $candidate=@(& $Executable $mode $policy)
        if($LASTEXITCODE -ne 0 -or $candidate[-1] -cne "OfflineWaterPSEnd mode=$mode complete=1" -or
            $candidate[0] -notmatch "colorPolicy=$policy baselineBytecodeExact=0 strictness=1 profile=ps_5_0 entry=ps deviceCreated=0 gpuSubmitted=0 liveCauseProven=0$") { throw 'Compile policy/completeness changed' }
        $candidateHash=Get-LightStreamHash $candidate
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
        Write-Output "OfflineWaterLightProduct mode=$mode policy=$policy instructions=$($instructions.Count) literalPositionDifferences=$changes preciseInstructions=$precise fullStreamSHA256=$candidateHash baselineSHA256=$baseHash sourceAssignmentCount=1 actualInstructionLocalityUnproven=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0"
    }
}
foreach($arguments in @(
    @('original','color-direct-product-grouped','precise-diffuse'),
    @('original','color-reflection-product-grouped','color-shoreline-mad'),
    @('precision-base','color-direct-product-grouped'),
    @('wave-precision-base','color-reflection-product-grouped'),
    @('original','color-light-product-invalid'))) {
    $ErrorActionPreference='Continue'
    $ignored=@(& $Executable @arguments 2>&1)
    $code=$LASTEXITCODE
    $ErrorActionPreference='Stop'
    if($code -ne 2) { throw 'Invalid/combined light-product policy accepted' }
}
Write-Output 'OfflineWaterLightProduct modes=5 policies=4 atomicGuards=1 complete=1 defaultFrozen=1 noRegisterNormalization=1 deviceCreated=0 gpuSubmitted=0 liveCauseProven=0'
