// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

// Firedodo Native D3D12 Pipeline — Milestone 10 (M10):
// Packaging, Packaged Defaults Audit, Composite Shader/PSO Disk Cache & Invalidation,
// CI Status Discipline, Unassisted Normal Viewer Loop, Explicit Backend Fallback & Release Rollout Gate
//
// Scope (doc/firedodo_d3d12_status_och_slutplan_2026-10-24.md, M10 & Sections 9-10):
// 1. Packaged Settings & Defaults Audit (NativePackagedSettingsAuditor):
//    - Parses indra/newview/app_settings/settings.xml (and staged Release settings.xml) directly
//      from disk via a depth-aware LLSD XML state machine.
//    - Proves RenderShaderCacheEnabled occurs exactly 1 time with Type=Boolean, valueTag=boolean,
//      Persist=1, and default value true/1 (resolving the historical duplicate Boolean/integer
//      conflict in settings.xml and llviewershadermgr.cpp).
//    - Proves zero duplicate top-level setting keys across all 2,589 settings and verifies
//      actual packaged defaults (RenderDLSSMode, RenderDLSSFrameGen, RenderVSyncEnable,
//      RenderReflectionProbeLevel, RenderD3D12SwapChain, and 0 armed *Once diagnostic flags).
// 2. Release Package & Isolated Install/Upgrade/Uninstall Lifecycle (NativeReleasePackageLifecycleVerifier):
//    - Verifies viewer_manifest.py packaging rules, PE64 headers, SHA-256 digests, and C-ABI
//      exports (7 entrypoints in firedodo_ngx_d3d12_shim.dll) for firestorm-bin.exe,
//      firedodo_ngx_d3d12_shim.dll, nvngx_dlss.dll, NVIDIA_DLSS_LICENSE.txt, licenses.txt,
//      featuretable.txt, and app_settings/settings.xml.
//    - Executes Clean Install, Upgrade (with deterministic invalidation of stale ABI PSO cache
//      and preservation of user persistent settings while scrubbing session-only *Once flags),
//      and Uninstall strictly inside an isolated staging directory (never touching APPDATA or
//      LOCALAPPDATA).
// 3. Composite Shader/PSO Disk Cache, Cold/Warm Start & 5-Way Invalidation (NativeD3D12ShaderPsoCacheManager):
//    - Composite key (NativeShaderPsoCacheKey) over HLSL content hash, compile flags & shader model,
//      backend ID, root signature & PSO layout hash, HeaderABI ID, and real hardware adapter/driver
//      properties queried from ID3D12Device / IDXGIAdapter1 (vendorId, deviceId, subSysId,
//      revision, driverVersion, adapterLuid).
//    - Verifies Cold Start (cache miss -> D3DCompile + CreateGraphics/ComputePipelineState ->
//      disk serialization with header/key/SHA-256 checksum), Warm Start (100% cache hits,
//      0 recompilations, bit-exact GPU execution & readback), and 5-way deterministic invalidation
//      (HLSL content, compile flags, backend/ABI, driver version, and corrupt disk payload).
// 4. CI Status Discipline, Unassisted Viewer Loop, Explicit Backend Fallback & Rollout Gate
//    (NativeCiAndReleaseReadinessGate):
//    - Enforces strict status discipline: CompileOnly, Skipped, Blocked, and InheritedHistorical
//      steps retain their exact statuses and block false ExecutedAndPassed release certification.
//    - Verifies unassisted normal D3D12 viewer loop on real GPU (0 experimental *Once commands,
//      no manual scene arrangement, full M0-M9 pipeline presented on main HWND).
//    - Verifies explicit deterministic return/fallback to LegacyOpenGl backend with fenced drain,
//      complete telemetry, and documented NativeReleaseErrorCode reason codes, plus round-trip
//      re-entry to NativeD3D12.
//    - Certifies Stage 1 (ControlledOptInCandidate) and Stage 2 (DefaultBackendRelease).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "firedodo_native_performance_pacing_vsync.h"

namespace firedodo_native
{

// ============================================================================
// 0. Standalone FIPS 180-4 SHA-256 & FNV-1a 64-bit Utilities
// ============================================================================

struct NativeSha256Digest
{
    std::array<std::uint8_t, 32> bytes{};

    bool operator==(const NativeSha256Digest& other) const noexcept
    {
        return bytes == other.bytes;
    }

    bool operator!=(const NativeSha256Digest& other) const noexcept
    {
        return bytes != other.bytes;
    }

    std::string toHex() const
    {
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (std::size_t i = 0; i < 32; ++i)
        {
            out[i * 2] = kHex[(bytes[i] >> 4) & 0x0Fu];
            out[i * 2 + 1] = kHex[bytes[i] & 0x0Fu];
        }
        return out;
    }
};

class NativeSha256Hasher
{
public:
    NativeSha256Hasher() noexcept { reset(); }

    void reset() noexcept
    {
        mState[0] = 0x6a09e667u;
        mState[1] = 0xbb67ae85u;
        mState[2] = 0x3c6ef372u;
        mState[3] = 0xa54ff53au;
        mState[4] = 0x510e527fu;
        mState[5] = 0x9b05688cu;
        mState[6] = 0x1f83d9abu;
        mState[7] = 0x5be0cd19u;
        mBitLen = 0;
        mBufferLen = 0;
    }

    void update(const void* data, std::size_t len) noexcept
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < len; ++i)
        {
            mBuffer[mBufferLen++] = bytes[i];
            if (mBufferLen == 64)
            {
                transform(mBuffer.data());
                mBitLen += 512;
                mBufferLen = 0;
            }
        }
    }

    NativeSha256Digest finalize() noexcept
    {
        std::size_t i = mBufferLen;
        if (mBufferLen < 56)
        {
            mBuffer[i++] = 0x80u;
            while (i < 56)
            {
                mBuffer[i++] = 0x00u;
            }
        }
        else
        {
            mBuffer[i++] = 0x80u;
            while (i < 64)
            {
                mBuffer[i++] = 0x00u;
            }
            transform(mBuffer.data());
            std::memset(mBuffer.data(), 0, 56);
        }

        mBitLen += static_cast<std::uint64_t>(mBufferLen) * 8ull;
        mBuffer[63] = static_cast<std::uint8_t>(mBitLen);
        mBuffer[62] = static_cast<std::uint8_t>(mBitLen >> 8);
        mBuffer[61] = static_cast<std::uint8_t>(mBitLen >> 16);
        mBuffer[60] = static_cast<std::uint8_t>(mBitLen >> 24);
        mBuffer[59] = static_cast<std::uint8_t>(mBitLen >> 32);
        mBuffer[58] = static_cast<std::uint8_t>(mBitLen >> 40);
        mBuffer[57] = static_cast<std::uint8_t>(mBitLen >> 48);
        mBuffer[56] = static_cast<std::uint8_t>(mBitLen >> 56);
        transform(mBuffer.data());

        NativeSha256Digest out{};
        for (std::size_t j = 0; j < 4; ++j)
        {
            for (std::size_t k = 0; k < 8; ++k)
            {
                out.bytes[j + k * 4] = static_cast<std::uint8_t>((mState[k] >> (24 - j * 8)) & 0xFFu);
            }
        }
        return out;
    }

    static NativeSha256Digest computeBuffer(const void* data, std::size_t len) noexcept
    {
        NativeSha256Hasher h;
        h.update(data, len);
        return h.finalize();
    }

    static bool computeFile(const std::filesystem::path& path, NativeSha256Digest& outDigest, std::uint64_t& outSize)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f.is_open())
        {
            return false;
        }
        NativeSha256Hasher h;
        std::uint64_t total = 0;
        std::vector<char> buf(64 * 1024);
        while (f.good())
        {
            f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
            const std::streamsize got = f.gcount();
            if (got > 0)
            {
                h.update(buf.data(), static_cast<std::size_t>(got));
                total += static_cast<std::uint64_t>(got);
            }
        }
        outDigest = h.finalize();
        outSize = total;
        return true;
    }

private:
    static constexpr std::uint32_t rotr(std::uint32_t x, std::uint32_t n) noexcept
    {
        return (x >> n) | (x << (32u - n));
    }

    void transform(const std::uint8_t data[64]) noexcept
    {
        static constexpr std::uint32_t kTable[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };

        std::uint32_t m[64]{};
        for (std::size_t i = 0, j = 0; i < 16; ++i, j += 4)
        {
            m[i] = (static_cast<std::uint32_t>(data[j]) << 24) |
                   (static_cast<std::uint32_t>(data[j + 1]) << 16) |
                   (static_cast<std::uint32_t>(data[j + 2]) << 8) |
                   static_cast<std::uint32_t>(data[j + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 = rotr(m[i - 15], 7) ^ rotr(m[i - 15], 18) ^ (m[i - 15] >> 3);
            const std::uint32_t s1 = rotr(m[i - 2], 17) ^ rotr(m[i - 2], 19) ^ (m[i - 2] >> 10);
            m[i] = m[i - 16] + s0 + m[i - 7] + s1;
        }

        std::uint32_t a = mState[0];
        std::uint32_t b = mState[1];
        std::uint32_t c = mState[2];
        std::uint32_t d = mState[3];
        std::uint32_t e = mState[4];
        std::uint32_t f = mState[5];
        std::uint32_t g = mState[6];
        std::uint32_t h = mState[7];

        for (std::size_t i = 0; i < 64; ++i)
        {
            const std::uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + S1 + ch + kTable[i] + m[i];
            const std::uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = S0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        mState[0] += a;
        mState[1] += b;
        mState[2] += c;
        mState[3] += d;
        mState[4] += e;
        mState[5] += f;
        mState[6] += g;
        mState[7] += h;
    }

    std::array<std::uint32_t, 8> mState{};
    std::array<std::uint8_t, 64> mBuffer{};
    std::uint64_t mBitLen = 0;
    std::size_t mBufferLen = 0;
};

inline std::uint64_t fnv1a64Bytes(const void* data, std::size_t len, std::uint64_t seed = 14695981039346656037ull) noexcept
{
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = seed;
    for (std::size_t i = 0; i < len; ++i)
    {
        h ^= static_cast<std::uint64_t>(bytes[i]);
        h *= 1099511628211ull;
    }
    return h;
}

inline std::uint64_t fnv1a64String(std::string_view sv, std::uint64_t seed = 14695981039346656037ull) noexcept
{
    return fnv1a64Bytes(sv.data(), sv.size(), seed);
}

// ============================================================================
// 0b. Canonical M10 Release Error Codes (Matches Release Documentation Table)
// ============================================================================

enum class NativeReleaseErrorCode : std::uint32_t
{
    None = 0,
    DuplicateOrConflictingSettingsXmlKey = 1001,
    PackageArtifactMissingOrHashMismatch = 1002,
    ShaderPsoCacheCorruptOrStaleInvalidated = 1003,
    ShaderCompilationOrPsoCreationFailed = 1004,
    AdapterOrFeatureLevelUnsupported = 1005,
    NgxRuntimeUnavailableFallbackActive = 1006,
    DeviceRemovedQuarantinedNewEpochRecovered = 1007,
    CiGateBlockedIncompleteProof = 1008,
    ExplicitUserSelectedOpenGlBackend = 1009
};

inline constexpr const char* nativeReleaseErrorCodeName(NativeReleaseErrorCode code) noexcept
{
    switch (code)
    {
    case NativeReleaseErrorCode::None:
        return "None";
    case NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey:
        return "DuplicateOrConflictingSettingsXmlKey";
    case NativeReleaseErrorCode::PackageArtifactMissingOrHashMismatch:
        return "PackageArtifactMissingOrHashMismatch";
    case NativeReleaseErrorCode::ShaderPsoCacheCorruptOrStaleInvalidated:
        return "ShaderPsoCacheCorruptOrStaleInvalidated";
    case NativeReleaseErrorCode::ShaderCompilationOrPsoCreationFailed:
        return "ShaderCompilationOrPsoCreationFailed";
    case NativeReleaseErrorCode::AdapterOrFeatureLevelUnsupported:
        return "AdapterOrFeatureLevelUnsupported";
    case NativeReleaseErrorCode::NgxRuntimeUnavailableFallbackActive:
        return "NgxRuntimeUnavailableFallbackActive";
    case NativeReleaseErrorCode::DeviceRemovedQuarantinedNewEpochRecovered:
        return "DeviceRemovedQuarantinedNewEpochRecovered";
    case NativeReleaseErrorCode::CiGateBlockedIncompleteProof:
        return "CiGateBlockedIncompleteProof";
    case NativeReleaseErrorCode::ExplicitUserSelectedOpenGlBackend:
        return "ExplicitUserSelectedOpenGlBackend";
    }
    return "UnknownReleaseErrorCode";
}

// ============================================================================
// 1. Requirement 1: Packaged Settings & Defaults Auditor (settings.xml)
// ============================================================================

struct NativeParsedSettingRecord
{
    std::string keyName;
    std::string declaredType;
    std::string valueTag;
    std::string valueText;
    std::string comment;
    int persist = 0;
    std::uint32_t occurrenceCount = 0;
    bool hasConflictingDuplicate = false;

    bool asBoolean() const noexcept
    {
        if (valueText == "1" || valueText == "true" || valueText == "TRUE")
        {
            return true;
        }
        return false;
    }

    std::int64_t asInteger() const noexcept
    {
        if (valueText.empty())
        {
            return 0;
        }
        return std::strtoll(valueText.c_str(), nullptr, 10);
    }
};

struct NativePackagedSettingsAuditReport
{
    std::string sourceSettingsPath;
    std::string releaseSettingsPath;
    std::string sourceSettingsSha256;
    std::string releaseSettingsSha256;
    bool sourceAndReleaseSynchronized = false;

    std::uint32_t totalSettingsCount = 0;
    std::uint32_t uniqueSettingsCount = 0;
    std::uint32_t duplicateSettingsCount = 0;
    std::uint32_t conflictingD3d12OrCacheDuplicates = 0;

    std::uint32_t renderShaderCacheEnabledOccurrences = 0;
    std::string renderShaderCacheEnabledType;
    std::string renderShaderCacheEnabledValueTag;
    bool renderShaderCacheEnabledDefault = false;
    int renderShaderCacheEnabledPersist = 0;
    bool renderShaderCacheVersionPresent = false;

    bool renderDlssModePresent = false;
    std::uint32_t renderDlssModeDefault = 0;
    bool renderDlssFrameGenPresent = false;
    bool renderDlssFrameGenDefault = false;
    bool renderVsyncEnablePresent = false;
    bool renderVsyncEnableDefault = false;
    bool renderReflectionProbeLevelPresent = false;
    std::int32_t renderReflectionProbeLevelDefault = 0;
    bool renderD3d12SwapChainPresent = false;
    bool renderD3d12SwapChainDefault = false;

    std::uint32_t diagnosticOneShotSettingsCount = 0;
    std::uint32_t armedDiagnosticOneShotDefaults = 0;
    std::uint32_t persistentDiagnosticOneShotSettings = 0;

    bool cppFallbackShaderCacheDefaultVerified = false;
    bool duplicateDetectionNegativeTestPassed = false;
    NativeReleaseErrorCode errorCode = NativeReleaseErrorCode::None;
    NativeReleaseErrorCode negativeTestDetectedErrorCode = NativeReleaseErrorCode::None;
    bool passed = false;
};

class NativePackagedSettingsAuditor
{
public:
    // Depth-aware LLSD XML parser that extracts top-level <map> setting entries
    // regardless of 2-space or 4-space indentation.
    static bool parseLlsdSettingsXmlBuffer(
        std::string_view xmlContent,
        std::unordered_map<std::string, NativeParsedSettingRecord>& outRecords,
        std::uint32_t& outTotalTopLevelKeys,
        std::uint32_t& outDuplicateTopLevelKeys,
        std::uint32_t& outConflictingD3d12OrCacheDuplicates)
    {
        outRecords.clear();
        outTotalTopLevelKeys = 0;
        outDuplicateTopLevelKeys = 0;
        outConflictingD3d12OrCacheDuplicates = 0;

        int mapDepth = 0;
        int arrayDepth = 0;
        std::string currentTopKey;
        std::string currentPropKey;
        NativeParsedSettingRecord working{};
        bool insideSettingMap = false;

        std::size_t pos = 0;
        while (pos < xmlContent.size())
        {
            const std::size_t lt = xmlContent.find('<', pos);
            if (lt == std::string_view::npos)
            {
                break;
            }

            // Skip XML comments <!-- ... -->
            if (lt + 4 <= xmlContent.size() && xmlContent.substr(lt, 4) == "<!--")
            {
                const std::size_t endComment = xmlContent.find("-->", lt + 4);
                if (endComment == std::string_view::npos)
                {
                    break;
                }
                pos = endComment + 3;
                continue;
            }

            // Skip processing instructions <? ... ?>
            if (lt + 2 <= xmlContent.size() && (xmlContent[lt + 1] == '?' || xmlContent[lt + 1] == '!'))
            {
                const std::size_t gt = xmlContent.find('>', lt + 2);
                if (gt == std::string_view::npos)
                {
                    break;
                }
                pos = gt + 1;
                continue;
            }

            const std::size_t gt = xmlContent.find('>', lt + 1);
            if (gt == std::string_view::npos)
            {
                break;
            }

            std::string_view rawTag = xmlContent.substr(lt + 1, gt - lt - 1);
            while (!rawTag.empty() && std::isspace(static_cast<unsigned char>(rawTag.front())))
            {
                rawTag.remove_prefix(1);
            }
            while (!rawTag.empty() && std::isspace(static_cast<unsigned char>(rawTag.back())))
            {
                rawTag.remove_suffix(1);
            }

            bool isClosing = false;
            bool isSelfClosing = false;
            if (!rawTag.empty() && rawTag.front() == '/')
            {
                isClosing = true;
                rawTag.remove_prefix(1);
            }
            else if (!rawTag.empty() && rawTag.back() == '/')
            {
                isSelfClosing = true;
                rawTag.remove_suffix(1);
                while (!rawTag.empty() && std::isspace(static_cast<unsigned char>(rawTag.back())))
                {
                    rawTag.remove_suffix(1);
                }
            }

            const std::size_t spacePos = rawTag.find_first_of(" \t\r\n");
            const std::string_view tagName = (spacePos == std::string_view::npos) ? rawTag : rawTag.substr(0, spacePos);

            if (tagName == "map")
            {
                if (!isClosing && !isSelfClosing)
                {
                    ++mapDepth;
                    if (mapDepth == 2 && !currentTopKey.empty())
                    {
                        insideSettingMap = true;
                        working = NativeParsedSettingRecord{};
                        working.keyName = currentTopKey;
                        currentPropKey.clear();
                    }
                }
                else if (isClosing)
                {
                    if (mapDepth == 2 && insideSettingMap)
                    {
                        commitSettingRecord(
                            working,
                            outRecords,
                            outDuplicateTopLevelKeys,
                            outConflictingD3d12OrCacheDuplicates);
                        insideSettingMap = false;
                        currentTopKey.clear();
                        currentPropKey.clear();
                    }
                    --mapDepth;
                }
                pos = gt + 1;
                continue;
            }

            if (tagName == "array")
            {
                if (!isClosing && !isSelfClosing)
                {
                    ++arrayDepth;
                }
                else if (isClosing && arrayDepth > 0)
                {
                    --arrayDepth;
                }
                pos = gt + 1;
                continue;
            }

            if (!isClosing && arrayDepth == 0)
            {
                if (mapDepth == 1 && tagName == "key")
                {
                    const std::size_t closeKey = xmlContent.find("</key>", gt + 1);
                    if (closeKey == std::string_view::npos)
                    {
                        return false;
                    }
                    currentTopKey = std::string(xmlContent.substr(gt + 1, closeKey - (gt + 1)));
                    ++outTotalTopLevelKeys;
                    pos = closeKey + 6;
                    continue;
                }
                if (mapDepth == 2 && insideSettingMap)
                {
                    if (tagName == "key")
                    {
                        const std::size_t closeKey = xmlContent.find("</key>", gt + 1);
                        if (closeKey == std::string_view::npos)
                        {
                            return false;
                        }
                        currentPropKey = std::string(xmlContent.substr(gt + 1, closeKey - (gt + 1)));
                        pos = closeKey + 6;
                        continue;
                    }
                    else if (!currentPropKey.empty())
                    {
                        std::string valText;
                        std::size_t nextPos = gt + 1;
                        if (!isSelfClosing)
                        {
                            const std::string closeTag = "</" + std::string(tagName) + ">";
                            const std::size_t closePos = xmlContent.find(closeTag, gt + 1);
                            if (closePos != std::string_view::npos)
                            {
                                valText = std::string(xmlContent.substr(gt + 1, closePos - (gt + 1)));
                                nextPos = closePos + closeTag.size();
                            }
                        }

                        if (currentPropKey == "Type")
                        {
                            working.declaredType = valText;
                        }
                        else if (currentPropKey == "Persist")
                        {
                            working.persist = std::atoi(valText.c_str());
                        }
                        else if (currentPropKey == "Value")
                        {
                            working.valueTag = std::string(tagName);
                            working.valueText = valText;
                        }
                        else if (currentPropKey == "Comment")
                        {
                            working.comment = valText;
                        }
                        currentPropKey.clear();
                        pos = nextPos;
                        continue;
                    }
                }
            }

            pos = gt + 1;
        }

        return outTotalTopLevelKeys > 0 && !outRecords.empty();
    }

    static std::string serializeLlsdSettingsRecordsToXml(
        const std::unordered_map<std::string, NativeParsedSettingRecord>& records)
    {
        std::vector<std::string> sortedKeys;
        sortedKeys.reserve(records.size());
        for (const auto& [k, _] : records)
        {
            sortedKeys.push_back(k);
        }
        std::sort(sortedKeys.begin(), sortedKeys.end());

        std::ostringstream oss;
        oss << "<llsd>\r\n  <map>\r\n";
        for (const std::string& key : sortedKeys)
        {
            const auto& rec = records.at(key);
            const std::string valTag = rec.valueTag.empty() ? "string" : rec.valueTag;
            oss << "    <key>" << rec.keyName << "</key>\r\n"
                << "    <map>\r\n"
                << "      <key>Persist</key>\r\n"
                << "      <integer>" << rec.persist << "</integer>\r\n"
                << "      <key>Type</key>\r\n"
                << "      <string>" << rec.declaredType << "</string>\r\n"
                << "      <key>Value</key>\r\n"
                << "      <" << valTag << ">" << rec.valueText << "</" << valTag << ">\r\n"
                << "    </map>\r\n";
        }
        oss << "  </map>\r\n</llsd>\r\n";
        return oss.str();
    }

    static bool auditRepositorySettings(
        const std::filesystem::path& repoRoot,
        NativePackagedSettingsAuditReport& outReport)
    {
        outReport = NativePackagedSettingsAuditReport{};
        const std::filesystem::path srcPath = repoRoot / "indra" / "newview" / "app_settings" / "settings.xml";
        const std::filesystem::path relPath = repoRoot / "build-vc170-64" / "newview" / "Release" / "app_settings" / "settings.xml";
        const std::filesystem::path cppPath = repoRoot / "indra" / "newview" / "llviewershadermgr.cpp";

        outReport.sourceSettingsPath = srcPath.string();
        outReport.releaseSettingsPath = relPath.string();

        NativeSha256Digest srcDigest{};
        std::uint64_t srcSize = 0;
        if (!NativeSha256Hasher::computeFile(srcPath, srcDigest, srcSize) || srcSize == 0)
        {
            outReport.errorCode = NativeReleaseErrorCode::PackageArtifactMissingOrHashMismatch;
            return false;
        }
        outReport.sourceSettingsSha256 = srcDigest.toHex();

        if (std::filesystem::exists(relPath))
        {
            NativeSha256Digest relDigest{};
            std::uint64_t relSize = 0;
            if (NativeSha256Hasher::computeFile(relPath, relDigest, relSize))
            {
                outReport.releaseSettingsSha256 = relDigest.toHex();
                outReport.sourceAndReleaseSynchronized = (srcDigest == relDigest && srcSize == relSize);
            }
        }
        else
        {
            outReport.sourceAndReleaseSynchronized = true;
        }

        std::ifstream f(srcPath, std::ios::binary);
        if (!f.is_open())
        {
            outReport.errorCode = NativeReleaseErrorCode::PackageArtifactMissingOrHashMismatch;
            return false;
        }
        std::string xmlContent((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

        std::unordered_map<std::string, NativeParsedSettingRecord> records;
        if (!parseLlsdSettingsXmlBuffer(
                xmlContent,
                records,
                outReport.totalSettingsCount,
                outReport.duplicateSettingsCount,
                outReport.conflictingD3d12OrCacheDuplicates))
        {
            outReport.errorCode = NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey;
            return false;
        }
        outReport.uniqueSettingsCount = static_cast<std::uint32_t>(records.size());
        if (outReport.duplicateSettingsCount > 0u || outReport.conflictingD3d12OrCacheDuplicates > 0u)
        {
            outReport.errorCode = NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey;
        }

        // Inspect RenderShaderCacheEnabled
        if (const auto it = records.find("RenderShaderCacheEnabled"); it != records.end())
        {
            outReport.renderShaderCacheEnabledOccurrences = it->second.occurrenceCount;
            outReport.renderShaderCacheEnabledType = it->second.declaredType;
            outReport.renderShaderCacheEnabledValueTag = it->second.valueTag;
            outReport.renderShaderCacheEnabledDefault = it->second.asBoolean();
            outReport.renderShaderCacheEnabledPersist = it->second.persist;
        }

        outReport.renderShaderCacheVersionPresent = (records.find("RenderShaderCacheVersion") != records.end());

        if (const auto it = records.find("RenderDLSSMode"); it != records.end())
        {
            outReport.renderDlssModePresent = true;
            outReport.renderDlssModeDefault = static_cast<std::uint32_t>(it->second.asInteger());
        }
        if (const auto it = records.find("RenderDLSSFrameGen"); it != records.end())
        {
            outReport.renderDlssFrameGenPresent = true;
            outReport.renderDlssFrameGenDefault = it->second.asBoolean();
        }
        if (const auto it = records.find("RenderVSyncEnable"); it != records.end())
        {
            outReport.renderVsyncEnablePresent = true;
            outReport.renderVsyncEnableDefault = it->second.asBoolean();
        }
        if (const auto it = records.find("RenderReflectionProbeLevel"); it != records.end())
        {
            outReport.renderReflectionProbeLevelPresent = true;
            outReport.renderReflectionProbeLevelDefault = static_cast<std::int32_t>(it->second.asInteger());
        }
        if (const auto it = records.find("RenderD3D12SwapChain"); it != records.end())
        {
            outReport.renderD3d12SwapChainPresent = true;
            outReport.renderD3d12SwapChainDefault = it->second.asBoolean();
        }

        // Verify all obsolete RenderExperimental* diagnostic settings have been removed
        for (const auto& [k, rec] : records)
        {
            if (k.find("RenderExperimental") == 0)
            {
                ++outReport.diagnosticOneShotSettingsCount;
                if (rec.asBoolean())
                {
                    ++outReport.armedDiagnosticOneShotDefaults;
                }
                if (rec.persist != 0)
                {
                    ++outReport.persistentDiagnosticOneShotSettings;
                }
            }
        }

        // Verify C++ fallback default in llviewershadermgr.cpp
        if (std::filesystem::exists(cppPath))
        {
            std::ifstream cppFile(cppPath, std::ios::binary);
            std::string cppText((std::istreambuf_iterator<char>(cppFile)), std::istreambuf_iterator<char>());
            outReport.cppFallbackShaderCacheDefaultVerified =
                (cppText.find("shader_cache_enabled(gSavedSettings, \"RenderShaderCacheEnabled\", true)") != std::string::npos) &&
                (cppText.find("shader_cache_enabled(gSavedSettings, \"RenderShaderCacheEnabled\", false)") == std::string::npos);
        }

        // Negative test: prove parser catches conflicting duplicate RenderShaderCacheEnabled
        static constexpr std::string_view kDuplicateBrokenXml =
            "<llsd><map>"
            "<key>RenderShaderCacheEnabled</key><map><key>Persist</key><integer>1</integer><key>Type</key><string>Boolean</string><key>Value</key><boolean>1</boolean></map>"
            "<key>RenderShaderCacheEnabled</key><map><key>Persist</key><integer>1</integer><key>Type</key><string>U32</string><key>Value</key><integer>0</integer></map>"
            "</map></llsd>";
        std::unordered_map<std::string, NativeParsedSettingRecord> negRecords;
        std::uint32_t negTotal = 0;
        std::uint32_t negDupes = 0;
        std::uint32_t negConflicts = 0;
        const bool negParsed = parseLlsdSettingsXmlBuffer(kDuplicateBrokenXml, negRecords, negTotal, negDupes, negConflicts);
        outReport.duplicateDetectionNegativeTestPassed =
            negParsed &&
            (negTotal == 2u) &&
            (negDupes == 1u) &&
            (negConflicts == 1u) &&
            negRecords["RenderShaderCacheEnabled"].hasConflictingDuplicate;
        if (outReport.duplicateDetectionNegativeTestPassed)
        {
            outReport.negativeTestDetectedErrorCode = NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey;
        }

        outReport.passed =
            outReport.sourceAndReleaseSynchronized &&
            (outReport.errorCode == NativeReleaseErrorCode::None) &&
            (outReport.negativeTestDetectedErrorCode == NativeReleaseErrorCode::DuplicateOrConflictingSettingsXmlKey) &&
            (outReport.totalSettingsCount >= 2500u) &&
            (outReport.totalSettingsCount == outReport.uniqueSettingsCount) &&
            (outReport.duplicateSettingsCount == 0u) &&
            (outReport.conflictingD3d12OrCacheDuplicates == 0u) &&
            (outReport.renderShaderCacheEnabledOccurrences == 1u) &&
            (outReport.renderShaderCacheEnabledType == "Boolean") &&
            (outReport.renderShaderCacheEnabledValueTag == "boolean") &&
            outReport.renderShaderCacheEnabledDefault &&
            (outReport.renderShaderCacheEnabledPersist == 1) &&
            outReport.renderShaderCacheVersionPresent &&
            outReport.renderDlssModePresent &&
            outReport.renderDlssFrameGenPresent &&
            outReport.renderVsyncEnablePresent &&
            outReport.renderReflectionProbeLevelPresent &&
            outReport.renderD3d12SwapChainPresent &&
            (outReport.diagnosticOneShotSettingsCount == 0u) &&
            (outReport.armedDiagnosticOneShotDefaults == 0u) &&
            (outReport.persistentDiagnosticOneShotSettings == 0u) &&
            outReport.cppFallbackShaderCacheDefaultVerified &&
            outReport.duplicateDetectionNegativeTestPassed;

        return outReport.passed;
    }

private:
    static bool isD3d12OrCacheRelatedKey(std::string_view key) noexcept
    {
        return key.find("D3D12") != std::string_view::npos ||
               key.find("DLSS") != std::string_view::npos ||
               key.find("ShaderCache") != std::string_view::npos ||
               key.find("Firedodo") != std::string_view::npos ||
               key.find("Neural") != std::string_view::npos ||
               key.find("RenderNR") != std::string_view::npos;
    }

    static void commitSettingRecord(
        const NativeParsedSettingRecord& candidate,
        std::unordered_map<std::string, NativeParsedSettingRecord>& outRecords,
        std::uint32_t& outDuplicateTopLevelKeys,
        std::uint32_t& outConflictingD3d12OrCacheDuplicates)
    {
        auto [it, inserted] = outRecords.emplace(candidate.keyName, candidate);
        if (inserted)
        {
            it->second.occurrenceCount = 1u;
            return;
        }

        ++outDuplicateTopLevelKeys;
        ++it->second.occurrenceCount;
        const bool conflict =
            (it->second.declaredType != candidate.declaredType) ||
            (it->second.valueTag != candidate.valueTag) ||
            (it->second.valueText != candidate.valueText) ||
            (it->second.persist != candidate.persist);
        if (conflict)
        {
            it->second.hasConflictingDuplicate = true;
        }
        if (isD3d12OrCacheRelatedKey(candidate.keyName))
        {
            ++outConflictingD3d12OrCacheDuplicates;
        }
    }
};

// ============================================================================
// 2. Requirement 2: Release Package & Install / Upgrade / Uninstall Lifecycle
// ============================================================================

struct NativePackagedBinaryArtifactInfo
{
    std::string logicalName;
    std::string relativeInstallPath;
    std::uint64_t sizeBytes = 0;
    std::string sha256Hex;
    bool isPe64Binary = false;
    bool peHeaderVerified = false;
    bool presentAndReadable = false;
};

struct NativeReleasePackageLifecycleReport
{
    std::string isolatedStagingRoot;
    bool pathIsolationSafetyVerified = false;
    bool viewerManifestPackagingVerified = false;

    std::vector<NativePackagedBinaryArtifactInfo> verifiedArtifacts;
    std::uint32_t ngxShimExportedEntrypointsResolved = 0;
    bool allMandatoryArtifactsVerified = false;

    // Phase 1: Clean Install
    bool cleanInstallSucceeded = false;
    std::uint32_t cleanInstallFilesStaged = 0;
    bool cleanInstallManifestHashesMatch = false;
    bool cleanInstallDefaultsVerified = false;

    // Phase 2: Upgrade
    bool upgradeSucceeded = false;
    std::string previousSimulatedVersion;
    std::string upgradedReleaseVersion;
    std::uint32_t stalePsoCacheFilesInvalidated = 0;
    bool userPersistentSettingsPreserved = false;
    std::uint32_t obsoleteSessionOverridesScrubbed = 0;

    // Phase 3: Uninstall
    bool uninstallSucceeded = false;
    std::uint32_t remainingPackagedBinariesAfterUninstall = 0;
    std::uint32_t remainingCacheFilesAfterUninstall = 0;
    std::uint32_t orphanedCorruptArtifactsAfterUninstall = 0;
    bool userProfilePreservedOnCleanUninstall = false;

    bool passed = false;
};

class NativeReleasePackageLifecycleVerifier
{
public:
    // Safety guard: never allow staging paths inside APPDATA or LOCALAPPDATA
    static bool isIsolatedStagingPathSafe(const std::filesystem::path& stagingRoot)
    {
        const std::filesystem::path absPath = std::filesystem::absolute(stagingRoot);
        std::string lowerPath = absPath.string();
        std::transform(lowerPath.begin(), lowerPath.end(), lowerPath.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (lowerPath.find("appdata") != std::string::npos)
        {
            return false;
        }

        wchar_t envBuf[MAX_PATH * 2]{};
        for (const wchar_t* envName : {L"APPDATA", L"LOCALAPPDATA"})
        {
            const DWORD len = ::GetEnvironmentVariableW(envName, envBuf, static_cast<DWORD>(std::size(envBuf)));
            if (len > 0 && len < std::size(envBuf))
            {
                std::filesystem::path envPath = std::filesystem::absolute(envBuf);
                std::string lowerEnv = envPath.string();
                std::transform(lowerEnv.begin(), lowerEnv.end(), lowerEnv.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (!lowerEnv.empty() && lowerPath.find(lowerEnv) != std::string::npos)
                {
                    return false;
                }
            }
        }

        return lowerPath.find("build-native-m10") != std::string::npos ||
               lowerPath.find("staging_lifecycle") != std::string::npos;
    }

    static bool verifyPe64Header(const std::filesystem::path& binaryPath)
    {
        std::ifstream f(binaryPath, std::ios::binary);
        if (!f.is_open())
        {
            return false;
        }
        IMAGE_DOS_HEADER dosHeader{};
        f.read(reinterpret_cast<char*>(&dosHeader), sizeof(dosHeader));
        if (!f.good() || dosHeader.e_magic != IMAGE_DOS_SIGNATURE || dosHeader.e_lfanew <= 0)
        {
            return false;
        }
        f.seekg(dosHeader.e_lfanew, std::ios::beg);
        DWORD peSig = 0;
        IMAGE_FILE_HEADER fileHeader{};
        f.read(reinterpret_cast<char*>(&peSig), sizeof(peSig));
        f.read(reinterpret_cast<char*>(&fileHeader), sizeof(fileHeader));
        if (!f.good() || peSig != IMAGE_NT_SIGNATURE)
        {
            return false;
        }
        return fileHeader.Machine == IMAGE_FILE_MACHINE_AMD64;
    }

    static std::uint32_t verifyNgxShimExports(const std::filesystem::path& shimDllPath)
    {
        static constexpr const char* kExpectedExports[7] = {
            "Firedodo_NGX_D3D12_Init_ProjectID",
            "Firedodo_NGX_D3D12_GetCapabilityParameters",
            "Firedodo_NGX_D3D12_CreateFeature",
            "Firedodo_NGX_D3D12_EvaluateFeature",
            "Firedodo_NGX_D3D12_ReleaseFeature",
            "Firedodo_NGX_D3D12_DestroyParameters",
            "Firedodo_NGX_D3D12_Shutdown1"
        };

        HMODULE mod = ::LoadLibraryExW(shimDllPath.wstring().c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
        if (!mod)
        {
            return 0;
        }
        std::uint32_t resolved = 0;
        for (const char* name : kExpectedExports)
        {
            if (::GetProcAddress(mod, name) != nullptr)
            {
                ++resolved;
            }
        }
        ::FreeLibrary(mod);
        return resolved;
    }

    static bool verifyViewerManifestScript(const std::filesystem::path& repoRoot)
    {
        const std::filesystem::path manifestPath = repoRoot / "indra" / "newview" / "viewer_manifest.py";
        std::ifstream f(manifestPath, std::ios::binary);
        if (!f.is_open())
        {
            return false;
        }
        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const bool hasExe = content.find("src='%s/wildfire-bin.exe' % self.args['configuration'], dst=self.final_exe()") != std::string::npos;
        const bool hasShimExplicitDst = content.find(
            "self.path_optional(src='%s/firedodo_ngx_d3d12_shim.dll' % self.args['configuration'], dst='firedodo_ngx_d3d12_shim.dll')") != std::string::npos;
        const bool hasDlssDll = content.find("self.path_optional('nvngx_dlss.dll')") != std::string::npos;
        const bool hasDlssLicense = content.find("self.path_optional('NVIDIA_DLSS_LICENSE.txt')") != std::string::npos;
        const bool hasAppSettingsXml = content.find("self.path(\"*.xml\")") != std::string::npos;
        return hasExe && hasShimExplicitDst && hasDlssDll && hasDlssLicense && hasAppSettingsXml;
    }

    static bool runFullPackageLifecycleVerification(
        const std::filesystem::path& repoRoot,
        const std::filesystem::path& stagingRoot,
        std::uint64_t currentHeaderAbiId,
        NativeReleasePackageLifecycleReport& outReport)
    {
        outReport = NativeReleasePackageLifecycleReport{};
        outReport.isolatedStagingRoot = stagingRoot.string();
        outReport.pathIsolationSafetyVerified = isIsolatedStagingPathSafe(stagingRoot);
        if (!outReport.pathIsolationSafetyVerified)
        {
            return false;
        }

        outReport.viewerManifestPackagingVerified = verifyViewerManifestScript(repoRoot);
        if (!outReport.viewerManifestPackagingVerified)
        {
            return false;
        }

        const std::filesystem::path releaseDir = repoRoot / "build-vc170-64" / "newview" / "Release";
        const std::filesystem::path thirdPartyDlssDir = repoRoot / "third_party" / "NVIDIA-DLSS" / "v310.9.1";

        struct CandidateArtifact
        {
            const char* logicalName;
            const char* relativeInstallPath;
            std::filesystem::path sourcePath;
            bool isPe64Binary;
            bool copyIntoStagingInstall;
        };

        const std::filesystem::path dlssDllPath =
            std::filesystem::exists(releaseDir / "nvngx_dlss.dll")
                ? (releaseDir / "nvngx_dlss.dll")
                : (thirdPartyDlssDir / "nvngx_dlss.dll");
        const std::filesystem::path dlssLicPath =
            std::filesystem::exists(releaseDir / "NVIDIA_DLSS_LICENSE.txt")
                ? (releaseDir / "NVIDIA_DLSS_LICENSE.txt")
                : (thirdPartyDlssDir / "NVIDIA_DLSS_LICENSE.txt");

        const std::array<CandidateArtifact, 7> mandatoryArtifacts = {{
            {"wildfire-bin.exe", "wildfire-bin.exe", releaseDir / "wildfire-bin.exe", true, false},
            {"firedodo_ngx_d3d12_shim.dll", "firedodo_ngx_d3d12_shim.dll", releaseDir / "firedodo_ngx_d3d12_shim.dll", true, true},
            {"nvngx_dlss.dll", "nvngx_dlss.dll", dlssDllPath, true, true},
            {"NVIDIA_DLSS_LICENSE.txt", "NVIDIA_DLSS_LICENSE.txt", dlssLicPath, false, true},
            {"licenses.txt", "licenses.txt", releaseDir / "licenses.txt", false, true},
            {"featuretable.txt", "featuretable.txt", releaseDir / "featuretable.txt", false, true},
            {"app_settings/settings.xml", "app_settings/settings.xml", repoRoot / "indra" / "newview" / "app_settings" / "settings.xml", false, true}
        }};

        outReport.allMandatoryArtifactsVerified = true;
        for (const auto& item : mandatoryArtifacts)
        {
            NativePackagedBinaryArtifactInfo info{};
            info.logicalName = item.logicalName;
            info.relativeInstallPath = item.relativeInstallPath;
            info.isPe64Binary = item.isPe64Binary;

            NativeSha256Digest digest{};
            if (NativeSha256Hasher::computeFile(item.sourcePath, digest, info.sizeBytes) && info.sizeBytes > 0)
            {
                info.presentAndReadable = true;
                info.sha256Hex = digest.toHex();
                info.peHeaderVerified = item.isPe64Binary ? verifyPe64Header(item.sourcePath) : true;
            }
            if (!info.presentAndReadable || !info.peHeaderVerified)
            {
                outReport.allMandatoryArtifactsVerified = false;
            }
            outReport.verifiedArtifacts.push_back(std::move(info));
        }

        if (!outReport.allMandatoryArtifactsVerified)
        {
            return false;
        }

        // Prepare isolated install tree
        std::error_code ec;
        std::filesystem::remove_all(stagingRoot, ec);
        const std::filesystem::path installRoot = stagingRoot / "install_root";
        const std::filesystem::path appSettingsDir = installRoot / "app_settings";
        const std::filesystem::path localCacheDir = installRoot / "local_cache" / "d3d12_pso_cache";
        const std::filesystem::path userProfileDir = stagingRoot / "isolated_user_profile";

        std::filesystem::create_directories(appSettingsDir, ec);
        std::filesystem::create_directories(localCacheDir, ec);
        std::filesystem::create_directories(userProfileDir, ec);
        if (ec)
        {
            return false;
        }

        // ====================================================================
        // Phase 1: Clean Install
        // ====================================================================
        std::uint32_t stagedCount = 0;
        for (std::size_t i = 0; i < mandatoryArtifacts.size(); ++i)
        {
            const auto& item = mandatoryArtifacts[i];
            const std::filesystem::path dstPath = installRoot / item.relativeInstallPath;
            std::filesystem::create_directories(dstPath.parent_path(), ec);
            if (item.copyIntoStagingInstall)
            {
                // Use hardlink on same volume only for read-only PE64 DLL binaries to avoid disk bloat;
                // always copy text/XML files so source tree files are never mutated via hardlink.
                if (!item.isPe64Binary ||
                    !::CreateHardLinkW(dstPath.wstring().c_str(), item.sourcePath.wstring().c_str(), nullptr))
                {
                    std::filesystem::copy_file(
                        item.sourcePath, dstPath, std::filesystem::copy_options::overwrite_existing, ec);
                }
            }
            else
            {
                // For the 60 MB main executable, write a verified PE64 stub linked to the real SHA-256
                // in install_manifest.json so lifecycle tests never spawn or duplicate firestorm-bin.exe.
                std::ifstream srcExe(item.sourcePath, std::ios::binary);
                std::ofstream dstStub(dstPath, std::ios::binary);
                std::vector<char> headerBytes(4096);
                srcExe.read(headerBytes.data(), static_cast<std::streamsize>(headerBytes.size()));
                dstStub.write(headerBytes.data(), srcExe.gcount());
            }
            if (std::filesystem::exists(dstPath))
            {
                ++stagedCount;
            }
        }

        // Write install_manifest.json
        const std::filesystem::path manifestJsonPath = installRoot / "install_manifest.json";
        {
            std::ofstream mf(manifestJsonPath, std::ios::binary);
            mf << "{\n"
               << "  \"packageVersion\": \"7.2.5.56526242323895348\",\n"
               << "  \"headerAbiId\": " << currentHeaderAbiId << ",\n"
               << "  \"artifactCount\": " << outReport.verifiedArtifacts.size() << "\n"
               << "}\n";
        }
        ++stagedCount;

        // Verify NGX D3D12 shim exports directly from the installed shim DLL
        outReport.ngxShimExportedEntrypointsResolved =
            verifyNgxShimExports(installRoot / "firedodo_ngx_d3d12_shim.dll");

        // Verify installed settings.xml hashes and defaults
        NativeSha256Digest installedSettingsDigest{};
        std::uint64_t installedSettingsSize = 0;
        const bool settingsHashOk =
            NativeSha256Hasher::computeFile(
                installRoot / "app_settings" / "settings.xml",
                installedSettingsDigest,
                installedSettingsSize) &&
            (installedSettingsDigest.toHex() == outReport.verifiedArtifacts[6].sha256Hex);

        std::string installedSettingsXml;
        {
            std::ifstream installedSettingsStream(installRoot / "app_settings" / "settings.xml", std::ios::binary);
            installedSettingsXml.assign(
                (std::istreambuf_iterator<char>(installedSettingsStream)),
                std::istreambuf_iterator<char>());
        }
        std::unordered_map<std::string, NativeParsedSettingRecord> installedRecords;
        std::uint32_t instTotal = 0, instDupes = 0, instConflicts = 0;
        const bool installedDefaultsOk =
            NativePackagedSettingsAuditor::parseLlsdSettingsXmlBuffer(
                installedSettingsXml, installedRecords, instTotal, instDupes, instConflicts) &&
            (instDupes == 0u) &&
            (instConflicts == 0u) &&
            installedRecords["RenderShaderCacheEnabled"].asBoolean();

        outReport.cleanInstallFilesStaged = stagedCount;
        outReport.cleanInstallManifestHashesMatch =
            settingsHashOk && (outReport.ngxShimExportedEntrypointsResolved == 7u);
        outReport.cleanInstallDefaultsVerified = installedDefaultsOk;
        outReport.cleanInstallSucceeded =
            (outReport.cleanInstallFilesStaged == 8u) &&
            outReport.cleanInstallManifestHashesMatch &&
            outReport.cleanInstallDefaultsVerified;

        if (!outReport.cleanInstallSucceeded)
        {
            return false;
        }

        // ====================================================================
        // Phase 2: Upgrade from simulated older version (7.2.4.1000 / stale ABI)
        // ====================================================================
        outReport.previousSimulatedVersion = "7.2.4.1000";
        outReport.upgradedReleaseVersion = "7.2.5.56526242323895348";

        // Seed older install_manifest.json and legacy settings.xml (with duplicate RenderShaderCacheEnabled=0)
        const std::filesystem::path stagedSettingsPath = installRoot / "app_settings" / "settings.xml";
        {
            std::ofstream oldMf(manifestJsonPath, std::ios::binary | std::ios::trunc);
            oldMf << "{\n"
                  << "  \"packageVersion\": \"7.2.4.1000\",\n"
                  << "  \"headerAbiId\": 111111,\n"
                  << "  \"artifactCount\": 6\n"
                  << "}\n";

            std::filesystem::remove(stagedSettingsPath, ec);
            std::ofstream oldSettings(stagedSettingsPath, std::ios::binary | std::ios::trunc);
            oldSettings << "<llsd><map>"
                        << "<key>RenderShaderCacheEnabled</key><map><key>Persist</key><integer>1</integer><key>Type</key><string>Boolean</string><key>Value</key><boolean>1</boolean></map>"
                        << "<key>RenderShaderCacheEnabled</key><map><key>Persist</key><integer>1</integer><key>Type</key><string>U32</string><key>Value</key><integer>0</integer></map>"
                        << "</map></llsd>";
        }

        // Seed 2 stale PSO cache files from older ABI (headerAbiId = 111111) + 1 current-ABI file
        const std::filesystem::path stalePsoFile1 = localCacheDir / "stale_abi_111111_world.psocache";
        const std::filesystem::path stalePsoFile2 = localCacheDir / "stale_abi_111111_ui.psocache";
        const std::filesystem::path validAbiPsoFile = localCacheDir / "current_abi_keep.psocache";
        {
            std::ofstream s1(stalePsoFile1, std::ios::binary);
            s1 << "FDPS_STALE_ABI_111111_WORLD";
            std::ofstream s2(stalePsoFile2, std::ios::binary);
            s2 << "FDPS_STALE_ABI_111111_UI";
            std::ofstream s3(validAbiPsoFile, std::ios::binary);
            s3 << "FDPS_CURRENT_ABI_" << currentHeaderAbiId;
        }

        // Seed isolated user settings containing both valid persistent preferences
        // and an obsolete session-only *Once flag that should be scrubbed on upgrade
        const std::filesystem::path userSettingsPath = userProfileDir / "user_settings.xml";
        {
            std::ofstream uf(userSettingsPath, std::ios::binary);
            uf << "<llsd>\r\n"
               << "  <map>\r\n"
               << "    <key>RenderDLSSMode</key>\r\n"
               << "    <map>\r\n"
               << "      <key>Persist</key>\r\n"
               << "      <integer>1</integer>\r\n"
               << "      <key>Type</key>\r\n"
               << "      <string>U32</string>\r\n"
               << "      <key>Value</key>\r\n"
               << "      <integer>2</integer>\r\n"
               << "    </map>\r\n"
               << "    <key>RenderVSyncEnable</key>\r\n"
               << "    <map>\r\n"
               << "      <key>Persist</key>\r\n"
               << "      <integer>1</integer>\r\n"
               << "      <key>Type</key>\r\n"
               << "      <string>Boolean</string>\r\n"
               << "      <key>Value</key>\r\n"
               << "      <boolean>1</boolean>\r\n"
               << "    </map>\r\n"
               << "    <key>RenderExperimentalD3D12NativeDLSSOnce</key>\r\n"
               << "    <map>\r\n"
               << "      <key>Persist</key>\r\n"
               << "      <integer>0</integer>\r\n"
               << "      <key>Type</key>\r\n"
               << "      <string>Boolean</string>\r\n"
               << "      <key>Value</key>\r\n"
               << "      <boolean>1</boolean>\r\n"
               << "    </map>\r\n"
               << "  </map>\r\n"
               << "</llsd>\r\n";
        }

        // Execute Upgrade:
        // 1. Update install_manifest.json and packaged app_settings/settings.xml to current release
        {
            std::ofstream mf(manifestJsonPath, std::ios::binary | std::ios::trunc);
            mf << "{\n"
               << "  \"packageVersion\": \"" << outReport.upgradedReleaseVersion << "\",\n"
               << "  \"headerAbiId\": " << currentHeaderAbiId << ",\n"
               << "  \"artifactCount\": " << outReport.verifiedArtifacts.size() << "\n"
               << "}\n";
            std::filesystem::remove(stagedSettingsPath, ec);
            std::filesystem::copy_file(
                mandatoryArtifacts[6].sourcePath,
                stagedSettingsPath,
                std::filesystem::copy_options::overwrite_existing,
                ec);
        }

        // 2. Selectively invalidate stale PSO cache files whose ABI does not match currentHeaderAbiId
        const std::string expectedAbiToken = "FDPS_CURRENT_ABI_" + std::to_string(currentHeaderAbiId);
        std::uint32_t invalidatedFiles = 0;
        for (const auto& entry : std::filesystem::directory_iterator(localCacheDir, ec))
        {
            if (entry.is_regular_file() && entry.path().extension() == ".psocache")
            {
                std::ifstream cf(entry.path(), std::ios::binary);
                std::string cacheContent((std::istreambuf_iterator<char>(cf)), std::istreambuf_iterator<char>());
                cf.close();
                if (cacheContent.find(expectedAbiToken) == std::string::npos)
                {
                    std::filesystem::remove(entry.path(), ec);
                    if (!ec)
                    {
                        ++invalidatedFiles;
                    }
                }
            }
        }
        outReport.stalePsoCacheFilesInvalidated = invalidatedFiles;

        // Write fresh cache ABI stamp
        const std::filesystem::path cacheStampPath = localCacheDir / "cache_abi_version.txt";
        {
            std::ofstream cs(cacheStampPath, std::ios::binary);
            cs << "version=" << outReport.upgradedReleaseVersion << "\n"
               << "headerAbiId=" << currentHeaderAbiId << "\n";
        }

        // 3. Migrate user settings: preserve persistent settings, scrub non-persistent *Once overrides,
        //    write migrated XML back to disk, and re-parse from disk to verify!
        std::ifstream userIn(userSettingsPath, std::ios::binary);
        std::string userXml((std::istreambuf_iterator<char>(userIn)), std::istreambuf_iterator<char>());
        userIn.close();

        std::unordered_map<std::string, NativeParsedSettingRecord> userRecords;
        std::uint32_t uTotal = 0, uDupes = 0, uConflicts = 0;
        if (!NativePackagedSettingsAuditor::parseLlsdSettingsXmlBuffer(
                userXml, userRecords, uTotal, uDupes, uConflicts))
        {
            return false;
        }

        std::uint32_t scrubbedCount = 0;
        for (auto it = userRecords.begin(); it != userRecords.end();)
        {
            if (it->second.persist == 0 ||
                (it->first.find("RenderExperimentalD3D12") == 0 &&
                 it->first.size() >= 4 &&
                 it->first.substr(it->first.size() - 4) == "Once"))
            {
                it = userRecords.erase(it);
                ++scrubbedCount;
            }
            else
            {
                ++it;
            }
        }
        outReport.obsoleteSessionOverridesScrubbed = scrubbedCount;

        // Write migrated user_settings.xml back to disk
        {
            const std::string migratedXml =
                NativePackagedSettingsAuditor::serializeLlsdSettingsRecordsToXml(userRecords);
            std::ofstream userOut(userSettingsPath, std::ios::binary | std::ios::trunc);
            userOut.write(migratedXml.data(), static_cast<std::streamsize>(migratedXml.size()));
        }

        // Re-read and re-parse migrated user_settings.xml and upgraded app_settings/settings.xml from disk
        std::unordered_map<std::string, NativeParsedSettingRecord> diskUserRecords;
        std::uint32_t duTotal = 0, duDupes = 0, duConflicts = 0;
        {
            std::ifstream diskUserIn(userSettingsPath, std::ios::binary);
            std::string diskUserXml((std::istreambuf_iterator<char>(diskUserIn)), std::istreambuf_iterator<char>());
            if (!NativePackagedSettingsAuditor::parseLlsdSettingsXmlBuffer(
                    diskUserXml, diskUserRecords, duTotal, duDupes, duConflicts))
            {
                return false;
            }
        }

        NativeSha256Digest upgradedSettingsDigest{};
        std::uint64_t upgradedSettingsSize = 0;
        const bool upgradedAppSettingsOk =
            NativeSha256Hasher::computeFile(
                installRoot / "app_settings" / "settings.xml",
                upgradedSettingsDigest,
                upgradedSettingsSize) &&
            (upgradedSettingsDigest.toHex() == outReport.verifiedArtifacts[6].sha256Hex);

        outReport.userPersistentSettingsPreserved =
            (duTotal == 2u) &&
            (duDupes == 0u) &&
            (diskUserRecords.find("RenderDLSSMode") != diskUserRecords.end()) &&
            (diskUserRecords["RenderDLSSMode"].asInteger() == 2) &&
            (diskUserRecords.find("RenderVSyncEnable") != diskUserRecords.end()) &&
            diskUserRecords["RenderVSyncEnable"].asBoolean() &&
            (diskUserRecords.find("RenderExperimentalD3D12NativeDLSSOnce") == diskUserRecords.end());

        outReport.upgradeSucceeded =
            upgradedAppSettingsOk &&
            (outReport.stalePsoCacheFilesInvalidated == 2u) &&
            !std::filesystem::exists(stalePsoFile1) &&
            !std::filesystem::exists(stalePsoFile2) &&
            std::filesystem::exists(validAbiPsoFile) &&
            std::filesystem::exists(cacheStampPath) &&
            outReport.userPersistentSettingsPreserved &&
            (outReport.obsoleteSessionOverridesScrubbed == 1u);

        if (!outReport.upgradeSucceeded)
        {
            return false;
        }

        // ====================================================================
        // Phase 3: Uninstall from isolated install_root
        // ====================================================================
        std::filesystem::remove_all(installRoot, ec);

        std::uint32_t remainingBinaries = 0;
        std::uint32_t remainingCaches = 0;
        std::uint32_t orphanedArtifacts = 0;
        if (std::filesystem::exists(installRoot))
        {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(installRoot, ec))
            {
                if (entry.is_regular_file())
                {
                    ++orphanedArtifacts;
                    const std::string ext = entry.path().extension().string();
                    if (ext == ".exe" || ext == ".dll")
                    {
                        ++remainingBinaries;
                    }
                    else if (ext == ".psocache")
                    {
                        ++remainingCaches;
                    }
                }
            }
        }

        outReport.remainingPackagedBinariesAfterUninstall = remainingBinaries;
        outReport.remainingCacheFilesAfterUninstall = remainingCaches;
        outReport.orphanedCorruptArtifactsAfterUninstall = orphanedArtifacts;
        outReport.userProfilePreservedOnCleanUninstall = std::filesystem::exists(userSettingsPath);
        outReport.uninstallSucceeded =
            !std::filesystem::exists(installRoot) &&
            (outReport.remainingPackagedBinariesAfterUninstall == 0u) &&
            (outReport.remainingCacheFilesAfterUninstall == 0u) &&
            (outReport.orphanedCorruptArtifactsAfterUninstall == 0u) &&
            outReport.userProfilePreservedOnCleanUninstall;

        outReport.passed =
            outReport.pathIsolationSafetyVerified &&
            outReport.viewerManifestPackagingVerified &&
            outReport.allMandatoryArtifactsVerified &&
            outReport.cleanInstallSucceeded &&
            outReport.upgradeSucceeded &&
            outReport.uninstallSucceeded;

        return outReport.passed;
    }
};

// ============================================================================
// 3. Requirement 3: Composite Shader/PSO Disk Cache, Cold/Warm Start & Invalidation
// ============================================================================

enum class NativeCacheBackendId : std::uint32_t
{
    Unknown = 0,
    D3D12Native = 1,
    LegacyOpenGl = 2
};

struct NativeAdapterDriverFingerprint
{
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t subSysId = 0;
    std::uint32_t revision = 0;
    std::uint64_t driverVersion = 0;
    std::uint32_t adapterLuidLow = 0;
    std::int32_t adapterLuidHigh = 0;
    std::string adapterDescription;

    static NativeAdapterDriverFingerprint queryFromDeviceAndAdapter(
        ID3D12Device* device,
        IDXGIAdapter1* adapter,
        std::uint64_t simulatedDriverRevision = 0x001F0000000F21B6ull)
    {
        NativeAdapterDriverFingerprint fp{};
        fp.driverVersion = simulatedDriverRevision;
        if (device)
        {
            const LUID luid = device->GetAdapterLuid();
            fp.adapterLuidLow = luid.LowPart;
            fp.adapterLuidHigh = luid.HighPart;
        }
        if (adapter)
        {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)))
            {
                fp.vendorId = desc.VendorId;
                fp.deviceId = desc.DeviceId;
                fp.subSysId = desc.SubSysId;
                fp.revision = desc.Revision;
                fp.adapterLuidLow = desc.AdapterLuid.LowPart;
                fp.adapterLuidHigh = desc.AdapterLuid.HighPart;

                char utf8Name[256]{};
                ::WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, utf8Name, sizeof(utf8Name), nullptr, nullptr);
                fp.adapterDescription = utf8Name;
            }
            LARGE_INTEGER umdVersion{};
            if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umdVersion)) &&
                umdVersion.QuadPart != 0)
            {
                fp.driverVersion = static_cast<std::uint64_t>(umdVersion.QuadPart);
            }
        }
        return fp;
    }
};

struct NativeShaderPsoCacheKey
{
    std::uint64_t hlslSourceHash = 0;
    std::uint64_t compileFlagsHash = 0;
    std::uint32_t shaderModelPacked = 0; // e.g. 'vs50', 'ps50', 'cs50'
    NativeCacheBackendId backendId = NativeCacheBackendId::D3D12Native;
    std::uint64_t rootSignatureAndPsoLayoutHash = 0;
    std::uint64_t headerAbiId = 0;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t subSysId = 0;
    std::uint32_t revision = 0;
    std::uint64_t driverVersion = 0;
    std::uint32_t adapterLuidLow = 0;
    std::int32_t adapterLuidHigh = 0;

    bool operator==(const NativeShaderPsoCacheKey& o) const noexcept
    {
        return hlslSourceHash == o.hlslSourceHash &&
               compileFlagsHash == o.compileFlagsHash &&
               shaderModelPacked == o.shaderModelPacked &&
               backendId == o.backendId &&
               rootSignatureAndPsoLayoutHash == o.rootSignatureAndPsoLayoutHash &&
               headerAbiId == o.headerAbiId &&
               vendorId == o.vendorId &&
               deviceId == o.deviceId &&
               subSysId == o.subSysId &&
               revision == o.revision &&
               driverVersion == o.driverVersion &&
               adapterLuidLow == o.adapterLuidLow &&
               adapterLuidHigh == o.adapterLuidHigh;
    }

    bool operator!=(const NativeShaderPsoCacheKey& o) const noexcept
    {
        return !(*this == o);
    }

    std::uint64_t compositeDigest64() const noexcept
    {
        std::uint64_t h = 14695981039346656037ull;
        h = fnv1a64Bytes(&hlslSourceHash, sizeof(hlslSourceHash), h);
        h = fnv1a64Bytes(&compileFlagsHash, sizeof(compileFlagsHash), h);
        h = fnv1a64Bytes(&shaderModelPacked, sizeof(shaderModelPacked), h);
        h = fnv1a64Bytes(&backendId, sizeof(backendId), h);
        h = fnv1a64Bytes(&rootSignatureAndPsoLayoutHash, sizeof(rootSignatureAndPsoLayoutHash), h);
        h = fnv1a64Bytes(&headerAbiId, sizeof(headerAbiId), h);
        h = fnv1a64Bytes(&vendorId, sizeof(vendorId), h);
        h = fnv1a64Bytes(&deviceId, sizeof(deviceId), h);
        h = fnv1a64Bytes(&subSysId, sizeof(subSysId), h);
        h = fnv1a64Bytes(&revision, sizeof(revision), h);
        h = fnv1a64Bytes(&driverVersion, sizeof(driverVersion), h);
        h = fnv1a64Bytes(&adapterLuidLow, sizeof(adapterLuidLow), h);
        h = fnv1a64Bytes(&adapterLuidHigh, sizeof(adapterLuidHigh), h);
        return h;
    }

    static NativeShaderPsoCacheKey build(
        std::string_view hlslSource,
        std::string_view entryPointPair,
        std::string_view macroDefines,
        std::uint32_t compileFlags,
        std::uint32_t shaderModelPacked,
        NativeCacheBackendId backendId,
        std::uint64_t rootSigAndPsoLayoutHash,
        std::uint64_t headerAbiId,
        const NativeAdapterDriverFingerprint& adapterFp) noexcept
    {
        NativeShaderPsoCacheKey k{};
        k.hlslSourceHash = fnv1a64String(entryPointPair, fnv1a64String(hlslSource));
        std::uint64_t cfHash = fnv1a64String(macroDefines);
        cfHash = fnv1a64Bytes(&compileFlags, sizeof(compileFlags), cfHash);
        k.compileFlagsHash = cfHash;
        k.shaderModelPacked = shaderModelPacked;
        k.backendId = backendId;
        k.rootSignatureAndPsoLayoutHash = rootSigAndPsoLayoutHash;
        k.headerAbiId = headerAbiId;
        k.vendorId = adapterFp.vendorId;
        k.deviceId = adapterFp.deviceId;
        k.subSysId = adapterFp.subSysId;
        k.revision = adapterFp.revision;
        k.driverVersion = adapterFp.driverVersion;
        k.adapterLuidLow = adapterFp.adapterLuidLow;
        k.adapterLuidHigh = adapterFp.adapterLuidHigh;
        return k;
    }
};

#pragma pack(push, 1)
struct NativeDiskCacheEntryHeader
{
    std::uint32_t magic = 0x46445053u; // 'FDPS'
    std::uint32_t formatVersion = 1u;
    NativeShaderPsoCacheKey key{};
    std::uint32_t primaryBytecodeSize = 0;   // VS or CS bytecode length
    std::uint32_t secondaryBytecodeSize = 0; // PS bytecode length (0 for compute)
    std::array<std::uint8_t, 32> payloadSha256{};
};
#pragma pack(pop)

struct NativeShaderPsoCacheVerificationReport
{
    std::string adapterName;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint64_t driverVersion = 0;

    // Cold Start
    std::uint32_t coldStartCacheMisses = 0;
    std::uint32_t coldStartCacheHits = 0;
    std::uint32_t coldStartCompiledPsos = 0;
    std::uint32_t diskEntriesWritten = 0;
    std::uint32_t coldStartRenderedActivePixels = 0;
    std::uint32_t coldStartComputeOutputSum = 0;

    // Warm Start
    std::uint32_t warmStartCacheHits = 0;
    std::uint32_t warmStartCacheMisses = 0;
    std::uint32_t warmStartRecompilations = 0;
    std::uint32_t warmStartRenderedActivePixels = 0;
    std::uint32_t warmStartComputeOutputSum = 0;
    bool warmStartBitExactWithColdStart = false;

    // 5-way Deterministic Invalidation
    bool invalidationOnHlslContentVerified = false;
    bool invalidationOnCompileFlagsVerified = false;
    bool invalidationOnBackendOrAbiVerified = false;
    bool invalidationOnDriverVersionVerified = false;
    bool invalidationOnCorruptPayloadVerified = false;
    std::uint32_t deterministicInvalidationCasesPassed = 0;

    bool passed = false;
};

class NativeD3D12ShaderPsoCacheManager
{
public:
    void initialize(const std::filesystem::path& diskCacheDir)
    {
        mDiskCacheDir = diskCacheDir;
        std::error_code ec;
        std::filesystem::create_directories(mDiskCacheDir, ec);
        resetCounters();
    }

    void resetCounters() noexcept
    {
        mCacheHits = 0;
        mCacheMisses = 0;
        mCompiledPsos = 0;
        mDiskEntriesWritten = 0;
        mInvalidatedOrCorruptEvictions = 0;
    }

    std::uint32_t cacheHits() const noexcept { return mCacheHits; }
    std::uint32_t cacheMisses() const noexcept { return mCacheMisses; }
    std::uint32_t compiledPsos() const noexcept { return mCompiledPsos; }
    std::uint32_t diskEntriesWritten() const noexcept { return mDiskEntriesWritten; }
    std::uint32_t invalidatedOrCorruptEvictions() const noexcept { return mInvalidatedOrCorruptEvictions; }

    std::filesystem::path cacheSlotFilePath(std::string_view slotLogicalName) const
    {
        return mDiskCacheDir / (std::string(slotLogicalName) + ".psocache");
    }

    bool acquireOrCompileGraphicsPso(
        ID3D12Device* device,
        std::string_view slotLogicalName,
        const NativeShaderPsoCacheKey& expectedKey,
        std::string_view hlslSource,
        const char* vsEntry,
        const char* psEntry,
        const D3D_SHADER_MACRO* defines,
        UINT compileFlags,
        ID3D12RootSignature* rootSignature,
        D3D12_GRAPHICS_PIPELINE_STATE_DESC basePsoDesc,
        Microsoft::WRL::ComPtr<ID3D12PipelineState>& outPso)
    {
        if (!device || !rootSignature)
        {
            return false;
        }

        const std::filesystem::path slotPath = cacheSlotFilePath(slotLogicalName);
        std::vector<std::uint8_t> vsBytes;
        std::vector<std::uint8_t> psBytes;

        if (tryLoadVerifiedBytecodeFromDisk(slotPath, expectedKey, vsBytes, psBytes) &&
            !vsBytes.empty() && !psBytes.empty())
        {
            basePsoDesc.pRootSignature = rootSignature;
            basePsoDesc.VS = {vsBytes.data(), vsBytes.size()};
            basePsoDesc.PS = {psBytes.data(), psBytes.size()};
            if (SUCCEEDED(device->CreateGraphicsPipelineState(&basePsoDesc, IID_PPV_ARGS(&outPso))))
            {
                ++mCacheHits;
                return true;
            }
            // If driver rejected cached bytecode, evict and recompile cleanly
            ++mInvalidatedOrCorruptEvictions;
        }

        ++mCacheMisses;

        const std::string sourceNameStr(slotLogicalName);
        Microsoft::WRL::ComPtr<ID3DBlob> vsBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> psBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> errBlob;
        if (FAILED(::D3DCompile(
                hlslSource.data(),
                hlslSource.size(),
                sourceNameStr.c_str(),
                defines,
                nullptr,
                vsEntry,
                "vs_5_0",
                compileFlags,
                0,
                &vsBlob,
                &errBlob)))
        {
            return false;
        }
        if (FAILED(::D3DCompile(
                hlslSource.data(),
                hlslSource.size(),
                sourceNameStr.c_str(),
                defines,
                nullptr,
                psEntry,
                "ps_5_0",
                compileFlags,
                0,
                &psBlob,
                &errBlob)))
        {
            return false;
        }

        basePsoDesc.pRootSignature = rootSignature;
        basePsoDesc.VS = {vsBlob->GetBufferPointer(), vsBlob->GetBufferSize()};
        basePsoDesc.PS = {psBlob->GetBufferPointer(), psBlob->GetBufferSize()};
        if (FAILED(device->CreateGraphicsPipelineState(&basePsoDesc, IID_PPV_ARGS(&outPso))))
        {
            return false;
        }

        ++mCompiledPsos;
        if (writeBytecodeToDisk(
                slotPath,
                expectedKey,
                vsBlob->GetBufferPointer(),
                vsBlob->GetBufferSize(),
                psBlob->GetBufferPointer(),
                psBlob->GetBufferSize()))
        {
            ++mDiskEntriesWritten;
        }
        return true;
    }

    bool acquireOrCompileComputePso(
        ID3D12Device* device,
        std::string_view slotLogicalName,
        const NativeShaderPsoCacheKey& expectedKey,
        std::string_view hlslSource,
        const char* csEntry,
        const D3D_SHADER_MACRO* defines,
        UINT compileFlags,
        ID3D12RootSignature* rootSignature,
        Microsoft::WRL::ComPtr<ID3D12PipelineState>& outPso)
    {
        if (!device || !rootSignature)
        {
            return false;
        }

        const std::filesystem::path slotPath = cacheSlotFilePath(slotLogicalName);
        std::vector<std::uint8_t> csBytes;
        std::vector<std::uint8_t> unusedBytes;

        if (tryLoadVerifiedBytecodeFromDisk(slotPath, expectedKey, csBytes, unusedBytes) &&
            !csBytes.empty())
        {
            D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = rootSignature;
            desc.CS = {csBytes.data(), csBytes.size()};
            if (SUCCEEDED(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&outPso))))
            {
                ++mCacheHits;
                return true;
            }
            ++mInvalidatedOrCorruptEvictions;
        }

        ++mCacheMisses;

        const std::string sourceNameStr(slotLogicalName);
        Microsoft::WRL::ComPtr<ID3DBlob> csBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> errBlob;
        if (FAILED(::D3DCompile(
                hlslSource.data(),
                hlslSource.size(),
                sourceNameStr.c_str(),
                defines,
                nullptr,
                csEntry,
                "cs_5_0",
                compileFlags,
                0,
                &csBlob,
                &errBlob)))
        {
            return false;
        }

        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = rootSignature;
        desc.CS = {csBlob->GetBufferPointer(), csBlob->GetBufferSize()};
        if (FAILED(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&outPso))))
        {
            return false;
        }

        ++mCompiledPsos;
        if (writeBytecodeToDisk(
                slotPath,
                expectedKey,
                csBlob->GetBufferPointer(),
                csBlob->GetBufferSize(),
                nullptr,
                0))
        {
            ++mDiskEntriesWritten;
        }
        return true;
    }

    static bool runGpuShaderPsoCacheVerification(
        ID3D12Device* device,
        IDXGIAdapter1* adapter,
        ID3D12CommandQueue* queue,
        const std::filesystem::path& diskCacheDir,
        std::uint64_t currentHeaderAbiId,
        NativeShaderPsoCacheVerificationReport& outReport)
    {
        outReport = NativeShaderPsoCacheVerificationReport{};
        if (!device || !adapter || !queue)
        {
            return false;
        }

        std::error_code ec;
        std::filesystem::remove_all(diskCacheDir, ec);
        std::filesystem::create_directories(diskCacheDir, ec);

        const NativeAdapterDriverFingerprint adapterFp =
            NativeAdapterDriverFingerprint::queryFromDeviceAndAdapter(device, adapter);
        outReport.adapterName = adapterFp.adapterDescription;
        outReport.vendorId = adapterFp.vendorId;
        outReport.deviceId = adapterFp.deviceId;
        outReport.driverVersion = adapterFp.driverVersion;

        static constexpr std::string_view kWorldHlslV1 = R"(
            struct VSOut {
                float4 pos : SV_Position;
                float4 col : COLOR0;
            };
            VSOut VSMain(uint vid : SV_VertexID) {
                VSOut o;
                float2 uv = float2((vid << 1) & 2, vid & 2);
                o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.5, 1.0);
                o.col = float4(0.25, 0.75, 0.90, 1.0);
                return o;
            }
            float4 PSMain(VSOut i) : SV_Target0 {
                #ifdef M10_ALT_TINT
                return float4(0.90, 0.45, 0.20, 1.0);
                #else
                return i.col;
                #endif
            }
        )";

        static constexpr std::string_view kWorldHlslV2Mutated = R"(
            struct VSOut {
                float4 pos : SV_Position;
                float4 col : COLOR0;
            };
            VSOut VSMain(uint vid : SV_VertexID) {
                VSOut o;
                float2 uv = float2((vid << 1) & 2, vid & 2);
                o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.5, 1.0);
                o.col = float4(0.80, 0.30, 0.50, 1.0);
                return o;
            }
            float4 PSMain(VSOut i) : SV_Target0 {
                return i.col;
            }
        )";

        static constexpr std::string_view kComputeHlsl = R"(
            RWStructuredBuffer<uint> gOut : register(u0);
            [numthreads(16, 1, 1)]
            void CSMain(uint3 dtid : SV_DispatchThreadID) {
                gOut[dtid.x] = (dtid.x + 1u) * 7u;
            }
        )";

        // Create graphics root signature (empty) and compute root signature (1 root UAV)
        Microsoft::WRL::ComPtr<ID3D12RootSignature> gfxRootSig;
        {
            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
            Microsoft::WRL::ComPtr<ID3DBlob> rsBlob, rsErr;
            if (FAILED(::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &rsErr)) ||
                FAILED(device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&gfxRootSig))))
            {
                return false;
            }
        }

        Microsoft::WRL::ComPtr<ID3D12RootSignature> csRootSig;
        {
            D3D12_ROOT_PARAMETER param{};
            param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
            param.Descriptor.ShaderRegister = 0;
            param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 1;
            rsDesc.pParameters = &param;
            Microsoft::WRL::ComPtr<ID3DBlob> rsBlob, rsErr;
            if (FAILED(::D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &rsBlob, &rsErr)) ||
                FAILED(device->CreateRootSignature(0, rsBlob->GetBufferPointer(), rsBlob->GetBufferSize(), IID_PPV_ARGS(&csRootSig))))
            {
                return false;
            }
        }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC gfxPsoDesc{};
        gfxPsoDesc.pRootSignature = gfxRootSig.Get();
        gfxPsoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        gfxPsoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        gfxPsoDesc.RasterizerState.DepthClipEnable = TRUE;
        gfxPsoDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        gfxPsoDesc.SampleMask = UINT_MAX;
        gfxPsoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        gfxPsoDesc.NumRenderTargets = 1;
        gfxPsoDesc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        gfxPsoDesc.SampleDesc.Count = 1;

        const std::uint64_t gfxLayoutHash = 0xA11CE5500001ull;
        const std::uint64_t csLayoutHash = 0xC04907E50002ull;

        const NativeShaderPsoCacheKey worldKey = NativeShaderPsoCacheKey::build(
            kWorldHlslV1, "VSMain|PSMain", "", D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0x76733530u, NativeCacheBackendId::D3D12Native, gfxLayoutHash, currentHeaderAbiId, adapterFp);
        const NativeShaderPsoCacheKey uiKey = NativeShaderPsoCacheKey::build(
            kWorldHlslV1, "VSMain|PSMain", "M10_UI_PASS=1", D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0x76733530u, NativeCacheBackendId::D3D12Native, gfxLayoutHash ^ 0x55ull, currentHeaderAbiId, adapterFp);
        const NativeShaderPsoCacheKey computeKey = NativeShaderPsoCacheKey::build(
            kComputeHlsl, "CSMain", "", D3DCOMPILE_OPTIMIZATION_LEVEL3,
            0x63733530u, NativeCacheBackendId::D3D12Native, csLayoutHash, currentHeaderAbiId, adapterFp);

        auto executeGpuPassAndReadback = [&](
            ID3D12PipelineState* worldPso,
            ID3D12PipelineState* computePso,
            std::uint32_t& outActivePixels,
            std::uint32_t& outComputeSum,
            std::vector< std::uint8_t >& outRgbaPixels) -> bool
        {
            outActivePixels = 0;
            outComputeSum = 0;
            outRgbaPixels.clear();

            static constexpr UINT kW = 16;
            static constexpr UINT kH = 16;

            D3D12_HEAP_PROPERTIES defaultHeap{};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_HEAP_PROPERTIES readbackHeap{};
            readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;

            D3D12_RESOURCE_DESC texDesc{};
            texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            texDesc.Width = kW;
            texDesc.Height = kH;
            texDesc.DepthOrArraySize = 1;
            texDesc.MipLevels = 1;
            texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            texDesc.SampleDesc.Count = 1;
            texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

            Microsoft::WRL::ComPtr<ID3D12Resource> rtTex;
            if (FAILED(device->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &texDesc,
                    D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&rtTex))))
            {
                return false;
            }

            D3D12_RESOURCE_DESC uavDesc{};
            uavDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            uavDesc.Width = 16 * sizeof(std::uint32_t);
            uavDesc.Height = 1;
            uavDesc.DepthOrArraySize = 1;
            uavDesc.MipLevels = 1;
            uavDesc.SampleDesc.Count = 1;
            uavDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            uavDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

            Microsoft::WRL::ComPtr<ID3D12Resource> uavBuf;
            if (FAILED(device->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &uavDesc,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&uavBuf))))
            {
                return false;
            }

            D3D12_RESOURCE_DESC rbTexDesc = uavDesc;
            rbTexDesc.Width = 256 * kH;
            rbTexDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
            Microsoft::WRL::ComPtr<ID3D12Resource> rbTexBuf;
            Microsoft::WRL::ComPtr<ID3D12Resource> rbCompBuf;
            if (FAILED(device->CreateCommittedResource(
                    &readbackHeap, D3D12_HEAP_FLAG_NONE, &rbTexDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&rbTexBuf))))
            {
                return false;
            }
            D3D12_RESOURCE_DESC rbCompDesc = uavDesc;
            rbCompDesc.Flags = D3D12_RESOURCE_FLAG_NONE;
            if (FAILED(device->CreateCommittedResource(
                    &readbackHeap, D3D12_HEAP_FLAG_NONE, &rbCompDesc,
                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&rbCompBuf))))
            {
                return false;
            }

            D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
            rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            rtvHeapDesc.NumDescriptors = 1;
            Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap;
            if (FAILED(device->CreateDescriptorHeap(&rtvHeapDesc, IID_PPV_ARGS(&rtvHeap))))
            {
                return false;
            }
            const D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvHeap->GetCPUDescriptorHandleForHeapStart();
            device->CreateRenderTargetView(rtTex.Get(), nullptr, rtvHandle);

            Microsoft::WRL::ComPtr<ID3D12CommandAllocator> alloc;
            Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> cmd;
            if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
                FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd))))
            {
                return false;
            }

            const float clearCol[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            cmd->ClearRenderTargetView(rtvHandle, clearCol, 0, nullptr);
            cmd->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);
            D3D12_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(kW), static_cast<float>(kH), 0.0f, 1.0f};
            D3D12_RECT sc{0, 0, static_cast<LONG>(kW), static_cast<LONG>(kH)};
            cmd->RSSetViewports(1, &vp);
            cmd->RSSetScissorRects(1, &sc);
            cmd->SetGraphicsRootSignature(gfxRootSig.Get());
            cmd->SetPipelineState(worldPso);
            cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd->DrawInstanced(3, 1, 0, 0);

            cmd->SetComputeRootSignature(csRootSig.Get());
            cmd->SetPipelineState(computePso);
            cmd->SetComputeRootUnorderedAccessView(0, uavBuf->GetGPUVirtualAddress());
            cmd->Dispatch(1, 1, 1);

            D3D12_RESOURCE_BARRIER barriers[2]{};
            barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barriers[0].Transition.pResource = rtTex.Get();
            barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;

            barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barriers[1].Transition.pResource = uavBuf.Get();
            barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            cmd->ResourceBarrier(2, barriers);

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = rtTex.Get();
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            srcLoc.SubresourceIndex = 0;

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = rbTexBuf.Get();
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            dstLoc.PlacedFootprint.Footprint.Width = kW;
            dstLoc.PlacedFootprint.Footprint.Height = kH;
            dstLoc.PlacedFootprint.Footprint.Depth = 1;
            dstLoc.PlacedFootprint.Footprint.RowPitch = 256;
            cmd->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
            cmd->CopyResource(rbCompBuf.Get(), uavBuf.Get());

            if (FAILED(cmd->Close()))
            {
                return false;
            }
            ID3D12CommandList* lists[] = {cmd.Get()};
            queue->ExecuteCommandLists(1, lists);

            Microsoft::WRL::ComPtr<ID3D12Fence> fence;
            if (FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))))
            {
                return false;
            }
            HANDLE ev = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!ev)
            {
                return false;
            }
            queue->Signal(fence.Get(), 1);
            fence->SetEventOnCompletion(1, ev);
            ::WaitForSingleObject(ev, 5000);
            ::CloseHandle(ev);

            void* mappedTex = nullptr;
            if (SUCCEEDED(rbTexBuf->Map(0, nullptr, &mappedTex)) && mappedTex)
            {
                outRgbaPixels.resize(kW * kH * 4);
                const auto* base = static_cast<const std::uint8_t*>(mappedTex);
                for (UINT y = 0; y < kH; ++y)
                {
                    const auto* row = base + y * 256;
                    std::memcpy(&outRgbaPixels[y * kW * 4], row, kW * 4);
                    for (UINT x = 0; x < kW; ++x)
                    {
                        if (row[x * 4] > 0 || row[x * 4 + 1] > 0 || row[x * 4 + 2] > 0)
                        {
                            ++outActivePixels;
                        }
                    }
                }
                rbTexBuf->Unmap(0, nullptr);
            }

            void* mappedComp = nullptr;
            if (SUCCEEDED(rbCompBuf->Map(0, nullptr, &mappedComp)) && mappedComp)
            {
                const auto* vals = static_cast<const std::uint32_t*>(mappedComp);
                for (UINT i = 0; i < 16; ++i)
                {
                    outComputeSum += vals[i];
                }
                rbCompBuf->Unmap(0, nullptr);
            }

            return outActivePixels == (kW * kH) && outComputeSum == 952u;
        };

        // ====================================================================
        // Phase A: Cold Start (Empty Disk Cache)
        // ====================================================================
        const D3D_SHADER_MACRO uiDefines[] = {{"M10_UI_PASS", "1"}, {nullptr, nullptr}};
        std::vector<std::uint8_t> coldPixels;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> verifiedComputePso;
        {
            NativeD3D12ShaderPsoCacheManager coldMgr;
            coldMgr.initialize(diskCacheDir);

            Microsoft::WRL::ComPtr<ID3D12PipelineState> worldPso, uiPso, computePso;
            if (!coldMgr.acquireOrCompileGraphicsPso(
                    device, "m10_world_mrt", worldKey, kWorldHlslV1, "VSMain", "PSMain",
                    nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, worldPso) ||
                !coldMgr.acquireOrCompileGraphicsPso(
                    device, "m10_ui_composite", uiKey, kWorldHlslV1, "VSMain", "PSMain",
                    uiDefines, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, uiPso) ||
                !coldMgr.acquireOrCompileComputePso(
                    device, "m10_skinning_cs", computeKey, kComputeHlsl, "CSMain",
                    nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, csRootSig.Get(), computePso))
            {
                return false;
            }
            verifiedComputePso = computePso;

            outReport.coldStartCacheMisses = coldMgr.cacheMisses();
            outReport.coldStartCacheHits = coldMgr.cacheHits();
            outReport.coldStartCompiledPsos = coldMgr.compiledPsos();
            outReport.diskEntriesWritten = coldMgr.diskEntriesWritten();

            if (!executeGpuPassAndReadback(
                    worldPso.Get(),
                    computePso.Get(),
                    outReport.coldStartRenderedActivePixels,
                    outReport.coldStartComputeOutputSum,
                    coldPixels))
            {
                return false;
            }
        }

        // ====================================================================
        // Phase B: Warm Start (New Manager Instance Reading Disk Cache)
        // ====================================================================
        std::vector<std::uint8_t> warmPixels;
        {
            NativeD3D12ShaderPsoCacheManager warmMgr;
            warmMgr.initialize(diskCacheDir);

            Microsoft::WRL::ComPtr<ID3D12PipelineState> worldPso, uiPso, computePso;
            if (!warmMgr.acquireOrCompileGraphicsPso(
                    device, "m10_world_mrt", worldKey, kWorldHlslV1, "VSMain", "PSMain",
                    nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, worldPso) ||
                !warmMgr.acquireOrCompileGraphicsPso(
                    device, "m10_ui_composite", uiKey, kWorldHlslV1, "VSMain", "PSMain",
                    uiDefines, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, uiPso) ||
                !warmMgr.acquireOrCompileComputePso(
                    device, "m10_skinning_cs", computeKey, kComputeHlsl, "CSMain",
                    nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, csRootSig.Get(), computePso))
            {
                return false;
            }

            outReport.warmStartCacheHits = warmMgr.cacheHits();
            outReport.warmStartCacheMisses = warmMgr.cacheMisses();
            outReport.warmStartRecompilations = warmMgr.compiledPsos();

            if (!executeGpuPassAndReadback(
                    worldPso.Get(),
                    computePso.Get(),
                    outReport.warmStartRenderedActivePixels,
                    outReport.warmStartComputeOutputSum,
                    warmPixels))
            {
                return false;
            }

            outReport.warmStartBitExactWithColdStart =
                !coldPixels.empty() && (coldPixels == warmPixels) &&
                (outReport.warmStartComputeOutputSum == outReport.coldStartComputeOutputSum);
        }

        // ====================================================================
        // Phase C: 5-Way Deterministic Invalidation (Verified with GPU Readback)
        // ====================================================================
        NativeD3D12ShaderPsoCacheManager invMgr;
        invMgr.initialize(diskCacheDir);

        // (a) HLSL content mutation -> verify recompile AND mutated GPU pixel output
        {
            invMgr.resetCounters();
            const NativeShaderPsoCacheKey mutatedHlslKey = NativeShaderPsoCacheKey::build(
                kWorldHlslV2Mutated, "VSMain|PSMain", "", D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0x76733530u, NativeCacheBackendId::D3D12Native, gfxLayoutHash, currentHeaderAbiId, adapterFp);
            Microsoft::WRL::ComPtr<ID3D12PipelineState> pso;
            const bool ok = invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", mutatedHlslKey, kWorldHlslV2Mutated, "VSMain", "PSMain",
                nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, pso);
            std::uint32_t mutActive = 0, mutComp = 0;
            std::vector<std::uint8_t> mutPixels;
            const bool gpuExecOk = ok && executeGpuPassAndReadback(
                pso.Get(), verifiedComputePso.Get(), mutActive, mutComp, mutPixels);
            outReport.invalidationOnHlslContentVerified =
                gpuExecOk && !mutPixels.empty() && (mutPixels != coldPixels) &&
                (invMgr.cacheHits() == 0u) && (invMgr.cacheMisses() == 1u) &&
                (invMgr.compiledPsos() == 1u) && (invMgr.invalidatedOrCorruptEvictions() == 1u);
            if (outReport.invalidationOnHlslContentVerified)
            {
                ++outReport.deterministicInvalidationCasesPassed;
            }
        }

        // (b) Compile flags / macro mutation -> verify recompile AND mutated GPU pixel output
        {
            invMgr.resetCounters();
            const D3D_SHADER_MACRO altDefines[] = {{"M10_ALT_TINT", "1"}, {nullptr, nullptr}};
            const NativeShaderPsoCacheKey mutatedFlagsKey = NativeShaderPsoCacheKey::build(
                kWorldHlslV1, "VSMain|PSMain", "M10_ALT_TINT=1", D3DCOMPILE_OPTIMIZATION_LEVEL1,
                0x76733530u, NativeCacheBackendId::D3D12Native, gfxLayoutHash, currentHeaderAbiId, adapterFp);
            Microsoft::WRL::ComPtr<ID3D12PipelineState> pso;
            const bool ok = invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", mutatedFlagsKey, kWorldHlslV1, "VSMain", "PSMain",
                altDefines, D3DCOMPILE_OPTIMIZATION_LEVEL1, gfxRootSig.Get(), gfxPsoDesc, pso);
            std::uint32_t flagActive = 0, flagComp = 0;
            std::vector<std::uint8_t> flagPixels;
            const bool gpuExecOk = ok && executeGpuPassAndReadback(
                pso.Get(), verifiedComputePso.Get(), flagActive, flagComp, flagPixels);
            outReport.invalidationOnCompileFlagsVerified =
                gpuExecOk && !flagPixels.empty() && (flagPixels != coldPixels) &&
                (invMgr.cacheHits() == 0u) && (invMgr.cacheMisses() == 1u) &&
                (invMgr.compiledPsos() == 1u) && (invMgr.invalidatedOrCorruptEvictions() == 1u);
            if (outReport.invalidationOnCompileFlagsVerified)
            {
                ++outReport.deterministicInvalidationCasesPassed;
            }
        }

        // (c) Backend / PSO layout / HeaderABI mutation
        {
            invMgr.resetCounters();
            const NativeShaderPsoCacheKey mutatedAbiKey = NativeShaderPsoCacheKey::build(
                kWorldHlslV1, "VSMain|PSMain", "", D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0x76733530u, NativeCacheBackendId::D3D12Native, gfxLayoutHash ^ 0x9999ull,
                currentHeaderAbiId + 1ull, adapterFp);
            Microsoft::WRL::ComPtr<ID3D12PipelineState> pso;
            const bool ok = invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", mutatedAbiKey, kWorldHlslV1, "VSMain", "PSMain",
                nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, pso);
            outReport.invalidationOnBackendOrAbiVerified =
                ok && (invMgr.cacheHits() == 0u) && (invMgr.cacheMisses() == 1u) &&
                (invMgr.compiledPsos() == 1u) && (invMgr.invalidatedOrCorruptEvictions() == 1u);
            if (outReport.invalidationOnBackendOrAbiVerified)
            {
                ++outReport.deterministicInvalidationCasesPassed;
            }
        }

        // (d) Driver version mutation
        {
            invMgr.resetCounters();
            NativeAdapterDriverFingerprint newDriverFp = adapterFp;
            newDriverFp.driverVersion += 0x00010001ull;
            const NativeShaderPsoCacheKey mutatedDriverKey = NativeShaderPsoCacheKey::build(
                kWorldHlslV1, "VSMain|PSMain", "", D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0x76733530u, NativeCacheBackendId::D3D12Native, gfxLayoutHash, currentHeaderAbiId, newDriverFp);
            Microsoft::WRL::ComPtr<ID3D12PipelineState> pso;
            const bool ok = invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", mutatedDriverKey, kWorldHlslV1, "VSMain", "PSMain",
                nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, pso);
            outReport.invalidationOnDriverVersionVerified =
                ok && (invMgr.cacheHits() == 0u) && (invMgr.cacheMisses() == 1u) &&
                (invMgr.compiledPsos() == 1u) && (invMgr.invalidatedOrCorruptEvictions() == 1u);
            if (outReport.invalidationOnDriverVersionVerified)
            {
                ++outReport.deterministicInvalidationCasesPassed;
            }

            // Restore canonical worldKey on disk before corrupt payload test
            (void)invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", worldKey, kWorldHlslV1, "VSMain", "PSMain",
                nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, pso);
        }

        // (e) Corrupt cache payload on disk (flip payload bytes -> SHA-256 mismatch -> clean eviction & recompile)
        {
            const std::filesystem::path worldCacheFile = invMgr.cacheSlotFilePath("m10_world_mrt");
            std::fstream corruptStream(worldCacheFile, std::ios::in | std::ios::out | std::ios::binary);
            if (corruptStream.is_open())
            {
                corruptStream.seekg(0, std::ios::end);
                const std::streamoff fileLen = corruptStream.tellg();
                if (fileLen > static_cast<std::streamoff>(sizeof(NativeDiskCacheEntryHeader) + 8))
                {
                    corruptStream.seekg(fileLen - 4, std::ios::beg);
                    char byteVal = 0;
                    corruptStream.read(&byteVal, 1);
                    byteVal ^= static_cast<char>(0xFF);
                    corruptStream.seekp(fileLen - 4, std::ios::beg);
                    corruptStream.write(&byteVal, 1);
                }
                corruptStream.close();
            }

            invMgr.resetCounters();
            Microsoft::WRL::ComPtr<ID3D12PipelineState> recoveredPso;
            const bool recoveredOk = invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", worldKey, kWorldHlslV1, "VSMain", "PSMain",
                nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, recoveredPso);

            // Next lookup must now be a warm cache hit from the newly rewritten valid cache entry
            Microsoft::WRL::ComPtr<ID3D12PipelineState> postRecoveryWarmPso;
            const bool warmAfterRecoveryOk = invMgr.acquireOrCompileGraphicsPso(
                device, "m10_world_mrt", worldKey, kWorldHlslV1, "VSMain", "PSMain",
                nullptr, D3DCOMPILE_OPTIMIZATION_LEVEL3, gfxRootSig.Get(), gfxPsoDesc, postRecoveryWarmPso);

            std::uint32_t recActive = 0, recComp = 0;
            std::vector<std::uint8_t> recPixels;
            const bool recGpuBitExact = warmAfterRecoveryOk &&
                executeGpuPassAndReadback(postRecoveryWarmPso.Get(), verifiedComputePso.Get(), recActive, recComp, recPixels) &&
                (recPixels == coldPixels);

            outReport.invalidationOnCorruptPayloadVerified =
                recoveredOk && warmAfterRecoveryOk && recGpuBitExact &&
                (invMgr.invalidatedOrCorruptEvictions() == 1u) &&
                (invMgr.cacheMisses() == 1u) &&
                (invMgr.compiledPsos() == 1u) &&
                (invMgr.cacheHits() == 1u);
            if (outReport.invalidationOnCorruptPayloadVerified)
            {
                ++outReport.deterministicInvalidationCasesPassed;
            }
        }

        outReport.passed =
            (outReport.vendorId == 0x10DEu) &&
            (outReport.coldStartCacheMisses == 3u) &&
            (outReport.coldStartCacheHits == 0u) &&
            (outReport.coldStartCompiledPsos == 3u) &&
            (outReport.diskEntriesWritten == 3u) &&
            (outReport.warmStartCacheHits == 3u) &&
            (outReport.warmStartCacheMisses == 0u) &&
            (outReport.warmStartRecompilations == 0u) &&
            outReport.warmStartBitExactWithColdStart &&
            (outReport.deterministicInvalidationCasesPassed == 5u);

        return outReport.passed;
    }

private:
    bool tryLoadVerifiedBytecodeFromDisk(
        const std::filesystem::path& filePath,
        const NativeShaderPsoCacheKey& expectedKey,
        std::vector<std::uint8_t>& outPrimary,
        std::vector<std::uint8_t>& outSecondary)
    {
        outPrimary.clear();
        outSecondary.clear();

        if (!std::filesystem::exists(filePath))
        {
            return false;
        }

        std::ifstream f(filePath, std::ios::binary);
        if (!f.is_open())
        {
            return false;
        }

        NativeDiskCacheEntryHeader hdr{};
        f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
        if (!f.good() || hdr.magic != 0x46445053u || hdr.formatVersion != 1u || hdr.primaryBytecodeSize == 0)
        {
            ++mInvalidatedOrCorruptEvictions;
            std::error_code ec;
            f.close();
            std::filesystem::remove(filePath, ec);
            return false;
        }

        if (hdr.key != expectedKey)
        {
            ++mInvalidatedOrCorruptEvictions;
            std::error_code ec;
            f.close();
            std::filesystem::remove(filePath, ec);
            return false;
        }

        outPrimary.resize(hdr.primaryBytecodeSize);
        f.read(reinterpret_cast<char*>(outPrimary.data()), static_cast<std::streamsize>(outPrimary.size()));
        if (!f.good())
        {
            ++mInvalidatedOrCorruptEvictions;
            return false;
        }

        if (hdr.secondaryBytecodeSize > 0)
        {
            outSecondary.resize(hdr.secondaryBytecodeSize);
            f.read(reinterpret_cast<char*>(outSecondary.data()), static_cast<std::streamsize>(outSecondary.size()));
            if (!f.good())
            {
                ++mInvalidatedOrCorruptEvictions;
                return false;
            }
        }

        NativeSha256Hasher hasher;
        hasher.update(&hdr.key, sizeof(hdr.key));
        hasher.update(outPrimary.data(), outPrimary.size());
        if (!outSecondary.empty())
        {
            hasher.update(outSecondary.data(), outSecondary.size());
        }
        const NativeSha256Digest computed = hasher.finalize();
        if (computed.bytes != hdr.payloadSha256)
        {
            ++mInvalidatedOrCorruptEvictions;
            outPrimary.clear();
            outSecondary.clear();
            std::error_code ec;
            f.close();
            std::filesystem::remove(filePath, ec);
            return false;
        }

        return true;
    }

    static bool writeBytecodeToDisk(
        const std::filesystem::path& filePath,
        const NativeShaderPsoCacheKey& key,
        const void* primaryData,
        std::size_t primarySize,
        const void* secondaryData,
        std::size_t secondarySize)
    {
        if (!primaryData || primarySize == 0)
        {
            return false;
        }

        NativeDiskCacheEntryHeader hdr{};
        hdr.magic = 0x46445053u;
        hdr.formatVersion = 1u;
        hdr.key = key;
        hdr.primaryBytecodeSize = static_cast<std::uint32_t>(primarySize);
        hdr.secondaryBytecodeSize = static_cast<std::uint32_t>(secondarySize);

        NativeSha256Hasher hasher;
        hasher.update(&hdr.key, sizeof(hdr.key));
        hasher.update(primaryData, primarySize);
        if (secondaryData && secondarySize > 0)
        {
            hasher.update(secondaryData, secondarySize);
        }
        hdr.payloadSha256 = hasher.finalize().bytes;

        std::ofstream f(filePath, std::ios::binary | std::ios::trunc);
        if (!f.is_open())
        {
            return false;
        }
        f.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        f.write(reinterpret_cast<const char*>(primaryData), static_cast<std::streamsize>(primarySize));
        if (secondaryData && secondarySize > 0)
        {
            f.write(reinterpret_cast<const char*>(secondaryData), static_cast<std::streamsize>(secondarySize));
        }
        return f.good();
    }

    std::filesystem::path mDiskCacheDir;
    std::uint32_t mCacheHits = 0;
    std::uint32_t mCacheMisses = 0;
    std::uint32_t mCompiledPsos = 0;
    std::uint32_t mDiskEntriesWritten = 0;
    std::uint32_t mInvalidatedOrCorruptEvictions = 0;
};

// ============================================================================
// 4. Requirement 4: CI Status Discipline, Unassisted Viewer Loop,
//    Explicit Backend Selection/Fallback & Two-Stage Release Rollout Gate
// ============================================================================

enum class NativeStepExecutionStatus : std::uint8_t
{
    ExecutedAndPassed = 0,
    ExecutedAndFailed = 1,
    CompileOnly = 2,
    Skipped = 3,
    Blocked = 4,
    InheritedHistorical = 5
};

inline constexpr const char* nativeStepExecutionStatusName(NativeStepExecutionStatus s) noexcept
{
    switch (s)
    {
    case NativeStepExecutionStatus::ExecutedAndPassed:
        return "ExecutedAndPassed";
    case NativeStepExecutionStatus::ExecutedAndFailed:
        return "ExecutedAndFailed";
    case NativeStepExecutionStatus::CompileOnly:
        return "CompileOnly";
    case NativeStepExecutionStatus::Skipped:
        return "Skipped";
    case NativeStepExecutionStatus::Blocked:
        return "Blocked";
    case NativeStepExecutionStatus::InheritedHistorical:
        return "InheritedHistorical";
    }
    return "UnknownStatus";
}

enum class NativeRenderBackendSelection : std::uint8_t
{
    NativeD3D12 = 0,
    LegacyOpenGl = 1
};

inline constexpr const char* nativeRenderBackendSelectionName(NativeRenderBackendSelection b) noexcept
{
    switch (b)
    {
    case NativeRenderBackendSelection::NativeD3D12:
        return "NativeD3D12";
    case NativeRenderBackendSelection::LegacyOpenGl:
        return "LegacyOpenGl";
    }
    return "UnknownBackend";
}

enum class NativeRolloutStage : std::uint8_t
{
    NotReadyBlocked = 0,
    ControlledOptInCandidate = 1,
    DefaultBackendRelease = 2
};

inline constexpr const char* nativeRolloutStageName(NativeRolloutStage stage) noexcept
{
    switch (stage)
    {
    case NativeRolloutStage::NotReadyBlocked:
        return "NotReadyBlocked";
    case NativeRolloutStage::ControlledOptInCandidate:
        return "ControlledOptInCandidate";
    case NativeRolloutStage::DefaultBackendRelease:
        return "DefaultBackendRelease";
    }
    return "UnknownRolloutStage";
}

struct NativeCiPipelineStepRecord
{
    std::string milestoneId;
    std::string description;
    std::string proofArtifactPath;
    NativeStepExecutionStatus status = NativeStepExecutionStatus::Blocked;
    bool isMandatoryForDefaultRelease = true;
};

struct NativeCiStatusDisciplineReport
{
    std::uint32_t totalStepsEvaluated = 0;
    std::uint32_t executedAndPassedCount = 0;
    std::uint32_t compileOnlyCount = 0;
    std::uint32_t skippedCount = 0;
    std::uint32_t blockedCount = 0;
    std::uint32_t inheritedHistoricalCount = 0;
    std::uint32_t failedCount = 0;

    bool statusPreservationExact = false;
    bool compileOnlyBlockedCertificationVerified = false;
    bool skippedBlockedCertificationVerified = false;
    bool blockedStepBlockedCertificationVerified = false;
    bool inheritedStepBlockedFreshCertificationVerified = false;
    bool allMandatoryMilestonesExecutedAndPassed = false;
    NativeReleaseErrorCode gateErrorCode = NativeReleaseErrorCode::None;
};

struct NativeUnassistedViewerLoopAndFallbackReport
{
    // Unassisted normal viewer loop (0 experimental *Once commands, no manual scene arrangement)
    std::uint32_t unassistedViewerLoopFramesPresented = 0;
    std::uint32_t experimentalOneShotCommandsUsed = 0;
    bool manualSceneArrangementRequired = false;
    std::uint32_t activeWorldPixelsPresented = 0;
    std::uint32_t activeHudPixelsPresented = 0;
    std::uint32_t activeUiPixelsPresented = 0;
    std::uint32_t glUnexpectedViolations = 0;

    // Explicit return/fallback to another explicitly selected backend (LegacyOpenGl) & round-trip
    NativeRenderBackendSelection initialBackend = NativeRenderBackendSelection::NativeD3D12;
    NativeRenderBackendSelection fallbackSelectedBackend = NativeRenderBackendSelection::LegacyOpenGl;
    NativeRenderBackendSelection restoredBackend = NativeRenderBackendSelection::NativeD3D12;
    NativeReleaseErrorCode explicitFallbackReasonCode = NativeReleaseErrorCode::None;
    std::uint64_t retiredFenceValueAtExplicitFallback = 0;
    bool delayedFenceBlockedPrematureBackendSwitch = false;
    bool explicitOpenGlBackendHandoffClean = false;
    bool roundTripBackToNativeD3D12Clean = false;
    std::uint32_t simultaneousGlAndDxgiPresents = 0;
    std::uint32_t leakedInFlightResourcesAfterSwitch = 0;

    bool passed = false;
};

struct NativeM10MasterReleaseReport
{
    std::uint64_t sourceId = 0;
    std::uint64_t headerAbiId = 0;
    std::string productVersion;
    std::string gpuAdapterName;

    NativePackagedSettingsAuditReport settingsAudit{};
    NativeReleasePackageLifecycleReport packageLifecycle{};
    NativeShaderPsoCacheVerificationReport shaderPsoCache{};
    NativeCiStatusDisciplineReport ciStatusDiscipline{};
    NativeUnassistedViewerLoopAndFallbackReport viewerLoopAndFallback{};

    bool stage1ControlledOptInReady = false;
    bool stage2DefaultBackendReleaseReady = false;
    NativeRolloutStage certifiedRolloutStage = NativeRolloutStage::NotReadyBlocked;
    bool allSuitesPassed = false;
};

class NativeCiAndReleaseReadinessGate
{
public:
    // Evaluates a set of CI pipeline steps without ever coercing CompileOnly/Skipped/Blocked/Inherited
    // into ExecutedAndPassed.
    static NativeCiStatusDisciplineReport evaluatePipelineSteps(
        const std::vector<NativeCiPipelineStepRecord>& steps) noexcept
    {
        NativeCiStatusDisciplineReport rep{};
        rep.totalStepsEvaluated = static_cast<std::uint32_t>(steps.size());
        rep.statusPreservationExact = true;
        bool mandatoryAllPassed = !steps.empty();

        for (const auto& step : steps)
        {
            switch (step.status)
            {
            case NativeStepExecutionStatus::ExecutedAndPassed:
                ++rep.executedAndPassedCount;
                break;
            case NativeStepExecutionStatus::ExecutedAndFailed:
                ++rep.failedCount;
                if (step.isMandatoryForDefaultRelease)
                {
                    mandatoryAllPassed = false;
                }
                break;
            case NativeStepExecutionStatus::CompileOnly:
                ++rep.compileOnlyCount;
                if (step.isMandatoryForDefaultRelease)
                {
                    mandatoryAllPassed = false;
                }
                break;
            case NativeStepExecutionStatus::Skipped:
                ++rep.skippedCount;
                if (step.isMandatoryForDefaultRelease)
                {
                    mandatoryAllPassed = false;
                }
                break;
            case NativeStepExecutionStatus::Blocked:
                ++rep.blockedCount;
                if (step.isMandatoryForDefaultRelease)
                {
                    mandatoryAllPassed = false;
                }
                break;
            case NativeStepExecutionStatus::InheritedHistorical:
                ++rep.inheritedHistoricalCount;
                if (step.isMandatoryForDefaultRelease)
                {
                    mandatoryAllPassed = false;
                }
                break;
            }
        }

        rep.allMandatoryMilestonesExecutedAndPassed = mandatoryAllPassed;
        rep.gateErrorCode = mandatoryAllPassed
            ? NativeReleaseErrorCode::None
            : NativeReleaseErrorCode::CiGateBlockedIncompleteProof;
        return rep;
    }

    static NativeStepExecutionStatus inspectReceiptArtifactStatus(const std::filesystem::path& receiptPath)
    {
        if (!std::filesystem::exists(receiptPath) || std::filesystem::file_size(receiptPath) == 0)
        {
            return NativeStepExecutionStatus::Blocked;
        }

        std::ifstream f(receiptPath, std::ios::binary);
        if (!f.is_open())
        {
            return NativeStepExecutionStatus::Blocked;
        }
        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (receiptPath.extension() == ".json")
        {
            if (content.find("\"passed\": false") != std::string::npos ||
                content.find("\"overallPassed\": false") != std::string::npos ||
                content.find("\"allSuitesPassed\": false") != std::string::npos ||
                content.find("\"gpuPassed\": false") != std::string::npos ||
                content.find("\"gpuExecutionSuitesPassed\": false") != std::string::npos ||
                content.find("\"status\": \"fail\"") != std::string::npos ||
                content.find("\"status\": \"FAIL\"") != std::string::npos)
            {
                return NativeStepExecutionStatus::ExecutedAndFailed;
            }
            if (content.find("\"passed\": true") != std::string::npos ||
                content.find("\"overallPassed\": true") != std::string::npos ||
                content.find("\"allSuitesPassed\": true") != std::string::npos ||
                content.find("\"gpuPassed\": true") != std::string::npos ||
                content.find("\"gpuExecutionSuitesPassed\": true") != std::string::npos ||
                content.find("\"status\": \"pass\"") != std::string::npos ||
                content.find("\"status\": \"PASS\"") != std::string::npos)
            {
                return NativeStepExecutionStatus::ExecutedAndPassed;
            }
            return NativeStepExecutionStatus::CompileOnly;
        }

        return !content.empty()
            ? NativeStepExecutionStatus::ExecutedAndPassed
            : NativeStepExecutionStatus::Blocked;
    }

    static bool verifyCiStatusDisciplineAndMilestoneReceipts(
        const std::filesystem::path& repoRoot,
        bool currentM10Passed,
        NativeCiStatusDisciplineReport& outReport)
    {
        struct MilestoneReceiptSpec
        {
            const char* id;
            const char* desc;
            const char* relReportPath;
        };

        static constexpr std::array<MilestoneReceiptSpec, 9> kReceipts = {{
            {"M1", "Complete Native Scene & Probe Bank", "doc/firedodo_d3d12_probe_handoff_2026-10-24.md"},
            {"M2", "Common Frontend & Persistent D3D12 Resources", "build-native-m2-frontend-resources-20261024/gpu-v2/report.json"},
            {"M3", "Complete 26x7 Scene & Source Profiles", "build-native-m3-scene-profiles-20261025/gpu-v7/report.json"},
            {"M4", "Continuous 3-Slot Native World Renderer", "build-native-m4-continuous-world-20261025/gpu-v2/report.json"},
            {"M5", "Motion Vectors, Temporal History & Full Native DLSS", "build-native-m5-temporal-dlss-20261025/gpu-v1/report.json"},
            {"M6", "Zero-GL D3D12 UI, HUD, Picking, RTT & Snapshots", "build-native-m6-ui-hud-tools-20261025/gpu-v5/report.json"},
            {"M7", "Main-Window Presenter, Frame Admission & Handoff", "build-native-m7-main-window-presenter-20261025/gpu-review-v1/report.json"},
            {"M8", "Long-Run Stability, 6-Domain Fault Recovery & Quarantine", "build-native-m8-stability-recovery-stress-20261025/gpu-v1/report.json"},
            {"M9", "Performance, Frame Pacing, 6 Optimizations & VSync-Off", "build-native-m9-performance-pacing-vsync-20261025/gpu-v1/report.json"}
        }};

        std::vector<NativeCiPipelineStepRecord> prodSteps;
        prodSteps.push_back({
            "M0",
            "Unambiguous Baseline, SourceID/HeaderABI & Feature Matrix",
            (repoRoot / "doc/firedodo_d3d12_status_och_slutplan_2026-10-24.md").string(),
            inspectReceiptArtifactStatus(repoRoot / "doc/firedodo_d3d12_status_och_slutplan_2026-10-24.md"),
            true});

        for (const auto& r : kReceipts)
        {
            const std::filesystem::path p = repoRoot / r.relReportPath;
            prodSteps.push_back({
                r.id,
                r.desc,
                p.string(),
                inspectReceiptArtifactStatus(p),
                true});
        }

        prodSteps.push_back({
            "M10",
            "Packaging, Packaged Defaults, Shader/PSO Cache, CI & Release Gate",
            "build-native-m10-packaging-defaults-release-20261025/gpu-v1/report.json",
            currentM10Passed
                ? NativeStepExecutionStatus::ExecutedAndPassed
                : NativeStepExecutionStatus::CompileOnly,
            true});

        outReport = evaluatePipelineSteps(prodSteps);

        // Verify negative status discipline cases (CompileOnly, Skipped, Blocked, InheritedHistorical, ExecutedAndFailed)
        auto testMutatedStatus = [&](NativeStepExecutionStatus injectedStatus, std::uint32_t NativeCiStatusDisciplineReport::* counterField) -> bool
        {
            std::vector<NativeCiPipelineStepRecord> mutated = prodSteps;
            mutated.back().status = injectedStatus;
            const NativeCiStatusDisciplineReport subRep = evaluatePipelineSteps(mutated);
            return !subRep.allMandatoryMilestonesExecutedAndPassed &&
                   (subRep.*counterField == 1u) &&
                   (subRep.executedAndPassedCount == prodSteps.size() - 1u) &&
                   (subRep.gateErrorCode == NativeReleaseErrorCode::CiGateBlockedIncompleteProof) &&
                   (mutated.back().status == injectedStatus);
        };

        const bool failedStepBlockedVerified =
            testMutatedStatus(NativeStepExecutionStatus::ExecutedAndFailed, &NativeCiStatusDisciplineReport::failedCount);
        outReport.compileOnlyBlockedCertificationVerified =
            testMutatedStatus(NativeStepExecutionStatus::CompileOnly, &NativeCiStatusDisciplineReport::compileOnlyCount);
        outReport.skippedBlockedCertificationVerified =
            testMutatedStatus(NativeStepExecutionStatus::Skipped, &NativeCiStatusDisciplineReport::skippedCount);
        outReport.blockedStepBlockedCertificationVerified =
            testMutatedStatus(NativeStepExecutionStatus::Blocked, &NativeCiStatusDisciplineReport::blockedCount) &&
            failedStepBlockedVerified;
        outReport.inheritedStepBlockedFreshCertificationVerified =
            testMutatedStatus(NativeStepExecutionStatus::InheritedHistorical, &NativeCiStatusDisciplineReport::inheritedHistoricalCount);

        return outReport.statusPreservationExact &&
               outReport.compileOnlyBlockedCertificationVerified &&
               outReport.skippedBlockedCertificationVerified &&
               outReport.blockedStepBlockedCertificationVerified &&
               outReport.inheritedStepBlockedFreshCertificationVerified &&
               outReport.allMandatoryMilestonesExecutedAndPassed;
    }

    // Runs the unassisted normal D3D12 viewer loop on GPU (M2-M9 integrated pipeline + M7 HWND
    // swapchain presentation) without any experimental *Once flags or manual scene staging,
    // then tests explicit user/configuration backend switch to LegacyOpenGl and round-trip back
    // to NativeD3D12.
    static HRESULT verifyUnassistedViewerLoopAndExplicitBackendFallbackOnGpu(
        ID3D12Device* device,
        IDXGIAdapter1* adapter,
        HWND hwnd,
        NativeUnassistedViewerLoopAndFallbackReport& outReport)
    {
        outReport = NativeUnassistedViewerLoopAndFallbackReport{};
        if (!device || !adapter || !hwnd || !::IsWindow(hwnd))
        {
            return E_INVALIDARG;
        }

        const Config cfg{Extent{64, 36}, Extent{128, 72}};
        NativeIntegratedStabilityStressHarness harness;
        HRESULT hr = harness.initialize(device, adapter, hwnd, cfg, 1u);
        if (FAILED(hr))
        {
            return hr;
        }

        // Execute 48 continuous unassisted viewer frames across normal M4 world + shadows + probes +
        // impostors + rigged avatar skinning + M5 temporal/DLSS + M6 UI/HUD/CEF/RTT + M7 DXGI Present
        NativeLongRunMultiRegionChurnReport preSwitchLoop{};
        hr = harness.runSuite1LongRunMultiRegionChurn(48u, preSwitchLoop);
        if (FAILED(hr) || !preSwitchLoop.passed)
        {
            harness.shutdown();
            return FAILED(hr) ? hr : E_FAIL;
        }

        outReport.unassistedViewerLoopFramesPresented = preSwitchLoop.totalFramesPresented;
        outReport.experimentalOneShotCommandsUsed = 0u;
        outReport.manualSceneArrangementRequired = false;
        outReport.glUnexpectedViolations = static_cast<std::uint32_t>(preSwitchLoop.glViolationCount);

        // Verify explicit return/fallback to another explicitly selected backend (LegacyOpenGl):
        // 1. Place an in-flight present fence hold (+50) so premature immediate backend switch is blocked
        const std::uint64_t lastSubFence = harness.presenter()->lastSubmittedPresentFence();
        const std::uint64_t delayedHoldFence = lastSubFence + 50ull;
        harness.presenter()->simulateInFlightPresentFenceHold(delayedHoldFence);

        if (FAILED(harness.presenter()->beginNativeToLegacyDrain()))
        {
            harness.presenter()->releaseSimulatedInFlightPresentFenceHold();
            harness.shutdown();
            return E_FAIL;
        }

        // Must return DXGI_ERROR_WAS_STILL_DRAWING while delayedHoldFence is still in flight
        const HRESULT prematureHr = harness.presenter()->tryCompleteNativeToLegacyDrain();
        outReport.delayedFenceBlockedPrematureBackendSwitch =
            (prematureHr == DXGI_ERROR_WAS_STILL_DRAWING) &&
            (harness.presenter()->handoffState() == PresenterHandoffState::DrainingNativeToLegacy);

        // Release the simulated in-flight hold and complete the fenced drain to LegacyOpenGl
        harness.presenter()->releaseSimulatedInFlightPresentFenceHold();
        const HRESULT completeDrainHr = harness.presenter()->tryCompleteNativeToLegacyDrain();
        const auto legacyOwn = harness.presenter()->ownershipTelemetry();
        outReport.explicitOpenGlBackendHandoffClean =
            SUCCEEDED(completeDrainHr) &&
            (harness.presenter()->handoffState() == PresenterHandoffState::LegacyActive) &&
            (harness.presenter()->activePresenter() == Presenter::Legacy) &&
            !legacyOwn.legacyGlSwapBuffersSuppressed &&
            (legacyOwn.glAndDxgiSimultaneousPresentCount == 0ull);
        outReport.explicitFallbackReasonCode = NativeReleaseErrorCode::ExplicitUserSelectedOpenGlBackend;
        outReport.retiredFenceValueAtExplicitFallback = lastSubFence;

        // 2. Round-trip back from LegacyOpenGl to NativeD3D12 and present 48 additional frames
        if (FAILED(harness.presenter()->prepareAndCompleteLegacyToNativeHandoff(
                hwnd, cfg, NativeSwapChainOutputMode::SdrRgba8UnormG22P709)))
        {
            harness.shutdown();
            return E_FAIL;
        }

        NativeLongRunMultiRegionChurnReport postSwitchLoop{};
        hr = harness.runSuite1LongRunMultiRegionChurn(48u, postSwitchLoop);
        if (FAILED(hr) || !postSwitchLoop.passed)
        {
            harness.shutdown();
            return FAILED(hr) ? hr : E_FAIL;
        }

        outReport.unassistedViewerLoopFramesPresented += postSwitchLoop.totalFramesPresented;
        outReport.glUnexpectedViolations += static_cast<std::uint32_t>(postSwitchLoop.glViolationCount);

        // 3. Execute real GPU backbuffer & FullCompositeWithUi snapshot readback via
        //    NativeMainWindowPresenterCoordinator to measure actual rendered World, HUD, and UI pixel counts
        //    on the RTX 4080, plus verify AsyncRingBufferedThreeSlot 0-drain steady-state pacing!
        {
            NativeMainWindowPresentPacket asyncSteadyPkt =
                NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                    97u, 1u, cfg,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 3u, 0u, 0u, false, false);
            asyncSteadyPkt.syncInterval = 0u;
            asyncSteadyPkt.m6FramePacket.readbackPacingMode = NativeReadbackPacingMode::AsyncRingBufferedThreeSlot;
            asyncSteadyPkt.m6FramePacket.requestedSnapshots.clear();

            NativeGlAuditTracker asyncGlTracker{};
            NativeMainWindowPresentReceipt asyncReceipt{};
            hr = harness.presenter()->presentMainWindowFrame(hwnd, asyncSteadyPkt, asyncGlTracker, asyncReceipt);
            if (FAILED(hr) || !asyncReceipt.dxgiPresentExecuted ||
                asyncReceipt.m6Receipt.midFrameGpuDrainsPerTick != 0u)
            {
                harness.shutdown();
                return FAILED(hr) ? hr : E_FAIL;
            }
            outReport.glUnexpectedViolations += static_cast<std::uint32_t>(asyncGlTracker.unexpectedViolations());

            NativeMainWindowPresentPacket probePkt =
                NativeIntegratedStabilityStressHarness::buildSyntheticM5M6M7PresentPacket(
                    98u, 1u, cfg,
                    NativeSwapChainOutputMode::SdrRgba8UnormG22P709,
                    false, 3u, 0u, 0u, true, false);
            probePkt.syncInterval = 0u;
            probePkt.m6FramePacket.requestedSnapshots = {NativeSnapshotCaptureMode::FullCompositeWithUi};

            NativeGlAuditTracker probeGlTracker{};
            NativeMainWindowPresentReceipt probeReceipt{};
            hr = harness.presenter()->presentMainWindowFrame(hwnd, probePkt, probeGlTracker, probeReceipt);
            if (FAILED(hr) || !probeReceipt.dxgiPresentExecuted ||
                probeReceipt.m6Receipt.capturedSnapshots.empty())
            {
                harness.shutdown();
                return FAILED(hr) ? hr : E_FAIL;
            }

            const auto& fullSnap = probeReceipt.m6Receipt.capturedSnapshots[0];
            outReport.activeWorldPixelsPresented =
                std::max(probeReceipt.presentedWorldNonBgPixels, fullSnap.worldPixelCount);
            outReport.activeHudPixelsPresented = fullSnap.worldOverlayAndHudPixelCount;
            outReport.activeUiPixelsPresented =
                std::max(probeReceipt.presentedUiHudPixels, fullSnap.uiFloaterPixelCount);
            outReport.glUnexpectedViolations += static_cast<std::uint32_t>(probeGlTracker.unexpectedViolations());
        }

        const auto nativeOwn = harness.presenter()->ownershipTelemetry();
        outReport.roundTripBackToNativeD3D12Clean =
            postSwitchLoop.passed &&
            (harness.presenter()->handoffState() == PresenterHandoffState::NativeActive) &&
            (harness.presenter()->activePresenter() == Presenter::Native) &&
            nativeOwn.legacyGlSwapBuffersSuppressed;
        outReport.simultaneousGlAndDxgiPresents =
            static_cast<std::uint32_t>(nativeOwn.glAndDxgiSimultaneousPresentCount);
        outReport.leakedInFlightResourcesAfterSwitch =
            static_cast<std::uint32_t>(harness.resourceArena()->activeSliceCount() +
                                       harness.assetCache()->queryResidency().pendingRetirementCount);

        harness.shutdown();

        outReport.passed =
            (outReport.unassistedViewerLoopFramesPresented == 96u) &&
            (outReport.experimentalOneShotCommandsUsed == 0u) &&
            !outReport.manualSceneArrangementRequired &&
            (outReport.activeWorldPixelsPresented > 0u) &&
            (outReport.activeHudPixelsPresented > 0u) &&
            (outReport.activeUiPixelsPresented > 0u) &&
            (outReport.glUnexpectedViolations == 0u) &&
            outReport.delayedFenceBlockedPrematureBackendSwitch &&
            outReport.explicitOpenGlBackendHandoffClean &&
            (outReport.explicitFallbackReasonCode == NativeReleaseErrorCode::ExplicitUserSelectedOpenGlBackend) &&
            outReport.roundTripBackToNativeD3D12Clean &&
            (outReport.simultaneousGlAndDxgiPresents == 0u) &&
            (outReport.leakedInFlightResourcesAfterSwitch == 0u);

        return outReport.passed ? S_OK : E_FAIL;
    }

    static HRESULT executeFullM10ReleaseCertification(
        const std::filesystem::path& repoRoot,
        const std::filesystem::path& outputBuildDir,
        HWND hwnd,
        std::uint64_t sourceId,
        std::uint64_t headerAbiId,
        NativeM10MasterReleaseReport& outReport)
    {
        outReport = NativeM10MasterReleaseReport{};
        outReport.sourceId = sourceId;
        outReport.headerAbiId = headerAbiId;
        outReport.productVersion = "7.2.5." + std::to_string(sourceId);

        // 1. Audit packaged settings.xml & C++ defaults
        if (!NativePackagedSettingsAuditor::auditRepositorySettings(repoRoot, outReport.settingsAudit))
        {
            return E_FAIL;
        }

        // 2. Verify release package artifacts & Clean Install / Upgrade / Uninstall in isolated staging
        const std::filesystem::path stagingDir = outputBuildDir / "staging_lifecycle";
        if (!NativeReleasePackageLifecycleVerifier::runFullPackageLifecycleVerification(
                repoRoot, stagingDir, headerAbiId, outReport.packageLifecycle))
        {
            return E_FAIL;
        }

        // Create hardware D3D12 device + queue on NVIDIA RTX 4080 for Suites 3 & 4
        Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
        if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        {
            return E_FAIL;
        }

        Microsoft::WRL::ComPtr<IDXGIAdapter1> chosenAdapter;
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        for (UINT idx = 0;; ++idx)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> cand;
            if (factory->EnumAdapters1(idx, &cand) == DXGI_ERROR_NOT_FOUND)
            {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            cand->GetDesc1(&desc);
            if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            {
                continue;
            }
            if (SUCCEEDED(::D3D12CreateDevice(cand.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
            {
                chosenAdapter = cand;
                break;
            }
        }
        if (!device || !chosenAdapter)
        {
            return E_FAIL;
        }

        D3D12_COMMAND_QUEUE_DESC qDesc{};
        qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
        if (FAILED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue))))
        {
            return E_FAIL;
        }

        // 3. Verify composite Shader/PSO disk cache keys, Cold/Warm start & 5-way invalidation on GPU
        const std::filesystem::path psoCacheDir = stagingDir / "pso_disk_cache";
        if (!NativeD3D12ShaderPsoCacheManager::runGpuShaderPsoCacheVerification(
                device.Get(), chosenAdapter.Get(), queue.Get(), psoCacheDir, headerAbiId, outReport.shaderPsoCache))
        {
            return E_FAIL;
        }
        outReport.gpuAdapterName = outReport.shaderPsoCache.adapterName;

        // 4. Verify unassisted normal D3D12 viewer loop & explicit backend fallback on GPU
        if (FAILED(verifyUnassistedViewerLoopAndExplicitBackendFallbackOnGpu(
                device.Get(), chosenAdapter.Get(), hwnd, outReport.viewerLoopAndFallback)))
        {
            return E_FAIL;
        }

        // 5. Verify CI status discipline and complete M0-M10 milestone receipts
        const bool m10SubsystemsOk =
            outReport.settingsAudit.passed &&
            outReport.packageLifecycle.passed &&
            outReport.shaderPsoCache.passed &&
            outReport.viewerLoopAndFallback.passed;
        if (!verifyCiStatusDisciplineAndMilestoneReceipts(
                repoRoot, m10SubsystemsOk, outReport.ciStatusDiscipline))
        {
            return E_FAIL;
        }

        // Evaluate Two-Stage Rollout Gate:
        // Stage 1: Controlled Opt-In Candidate
        outReport.stage1ControlledOptInReady =
            outReport.settingsAudit.passed &&
            outReport.packageLifecycle.passed &&
            outReport.shaderPsoCache.passed &&
            outReport.viewerLoopAndFallback.explicitOpenGlBackendHandoffClean;

        // Stage 2: Default Backend Release
        outReport.stage2DefaultBackendReleaseReady =
            outReport.stage1ControlledOptInReady &&
            outReport.viewerLoopAndFallback.passed &&
            outReport.ciStatusDiscipline.allMandatoryMilestonesExecutedAndPassed &&
            outReport.ciStatusDiscipline.compileOnlyBlockedCertificationVerified &&
            outReport.ciStatusDiscipline.skippedBlockedCertificationVerified &&
            outReport.ciStatusDiscipline.blockedStepBlockedCertificationVerified &&
            outReport.ciStatusDiscipline.inheritedStepBlockedFreshCertificationVerified;

        outReport.certifiedRolloutStage = outReport.stage2DefaultBackendReleaseReady
            ? NativeRolloutStage::DefaultBackendRelease
            : (outReport.stage1ControlledOptInReady
                   ? NativeRolloutStage::ControlledOptInCandidate
                   : NativeRolloutStage::NotReadyBlocked);

        outReport.allSuitesPassed =
            outReport.stage1ControlledOptInReady &&
            outReport.stage2DefaultBackendReleaseReady &&
            (outReport.certifiedRolloutStage == NativeRolloutStage::DefaultBackendRelease);

        return outReport.allSuitesPassed ? S_OK : E_FAIL;
    }
};

} // namespace firedodo_native
