// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Round 56 (ARCH C12 + ARCH C5b):
//   - ARCH C12: Configurable DXR 1.1 Inline RayQuery alpha-cutout traversal step caps
//     (packed into unused bits 8..31 of DxrBindlessFrameCB::uDxrFlags.x) + lightweight
//     alpha-only candidate shader evaluation.
//     Env override: FIREDODO_D3D12_DXR_ALPHA_MAX_HITS (default 24, clamped [6..64]; =12 restores legacy 12/8/6).
//   - ARCH C5b: Main-pipeline auxiliary render-pass orchestration via FiredodoRenderGraph
//     (MipFeedbackClear, DlssReactiveMask, ResolveWorldDepthToUiDsv, WaveC GTAO, HiZ Fallback).
//     Env kill-switch: FIREDODO_D3D12_MAIN_RENDER_GRAPH=0 restores direct manual barrier recording.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace firedodo_d3d12_dxr_alpha_and_rg
{
    inline constexpr std::uint32_t kDefaultDxrAlphaMaxHits = 24u;
    inline constexpr std::uint32_t kLegacyDxrAlphaMaxHits = 12u;
    inline constexpr std::uint32_t kMinDxrAlphaMaxHits = 6u;
    inline constexpr std::uint32_t kMaxDxrAlphaMaxHits = 64u;

    struct DxrAlphaStepCaps
    {
        std::uint32_t shadowReflCap = kDefaultDxrAlphaMaxHits; // bits 8..15
        std::uint32_t secondaryCap = 16u;                      // bits 16..23 (reflShadow & primary lookup)
        std::uint32_t bounceCap = 12u;                         // bits 24..31 (GI bounce & bounce shadow)
    };

    struct R56DxrAndMainRgTelemetry
    {
        std::atomic<std::uint64_t> dxrAlphaDispatches{0u};
        std::atomic<std::uint64_t> mainRgMipFbExec{0u};
        std::atomic<std::uint64_t> mainRgReactiveExec{0u};
        std::atomic<std::uint64_t> mainRgDepthResolveExec{0u};
        std::atomic<std::uint64_t> mainRgGtaoExec{0u};
        std::atomic<std::uint64_t> mainRgHiZFallbackExec{0u};
        std::atomic<std::uint64_t> mainRgAlphaWaterExec{0u};
        std::atomic<std::uint64_t> mainRgShadowExec{0u};
        std::atomic<std::uint64_t> mainRgSkinImpExec{0u};
        std::atomic<std::uint64_t> mainRgOpaqueExec{0u};
        std::atomic<std::uint64_t> mainRgPostPresExec{0u};
        std::atomic<std::uint64_t> mainRgPassesExecuted{0u};
    };

    inline R56DxrAndMainRgTelemetry sR56Telemetry{};

    inline std::uint32_t clampDxrAlphaMaxHits(std::uint32_t rawHits) noexcept
    {
        if (rawHits < kMinDxrAlphaMaxHits) return kMinDxrAlphaMaxHits;
        if (rawHits > kMaxDxrAlphaMaxHits) return kMaxDxrAlphaMaxHits;
        return rawHits;
    }

    inline DxrAlphaStepCaps computeDxrAlphaStepCaps(std::uint32_t primaryCap) noexcept
    {
        const std::uint32_t p = clampDxrAlphaMaxHits(primaryCap);
        const std::uint32_t s = std::clamp((p * 2u) / 3u, 6u, 32u);
        const std::uint32_t b = std::clamp(p / 2u, 4u, 24u);
        return DxrAlphaStepCaps{p, s, b};
    }

    // Packs (shadowReflCap, secondaryCap, bounceCap) into unused bits 8..31 of uDxrFlags.x.
    // Bits 0..7 are preserved untouched for existing reverseZ/RR/shadow/reflection flags.
    inline std::uint32_t packDxrAlphaStepCapsToFlags(std::uint32_t primaryCap) noexcept
    {
        const DxrAlphaStepCaps caps = computeDxrAlphaStepCaps(primaryCap);
        return ((caps.shadowReflCap & 0xFFu) << 8u) |
               ((caps.secondaryCap & 0xFFu) << 16u) |
               ((caps.bounceCap & 0xFFu) << 24u);
    }

    inline DxrAlphaStepCaps unpackDxrAlphaStepCapsFromFlags(std::uint32_t dxrFlagsX) noexcept
    {
        const std::uint32_t pRaw = (dxrFlagsX >> 8u) & 0xFFu;
        const std::uint32_t sRaw = (dxrFlagsX >> 16u) & 0xFFu;
        const std::uint32_t bRaw = (dxrFlagsX >> 24u) & 0xFFu;
        DxrAlphaStepCaps out{};
        out.shadowReflCap = (pRaw >= kMinDxrAlphaMaxHits) ? std::min(pRaw, kMaxDxrAlphaMaxHits) : kLegacyDxrAlphaMaxHits;
        out.secondaryCap = (sRaw >= 4u) ? std::min(sRaw, 32u) : 8u;
        out.bounceCap = (bRaw >= 4u) ? std::min(bRaw, 24u) : 6u;
        return out;
    }

    inline std::uint32_t parseEnvUintDefault(const char* envName, std::uint32_t defVal) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        std::uint32_t val = defVal;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            if (raw[0] != '\0')
            {
                char* endPtr = nullptr;
                const unsigned long parsed = std::strtoul(raw, &endPtr, 10);
                if (endPtr != raw && parsed > 0ul)
                {
                    val = static_cast<std::uint32_t>(parsed);
                }
            }
            std::free(raw);
        }
        return val;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return defVal;
        char* endPtr = nullptr;
        const unsigned long parsed = std::strtoul(raw, &endPtr, 10);
        return (endPtr != raw && parsed > 0ul) ? static_cast<std::uint32_t>(parsed) : defVal;
#endif
    }

    inline bool parseEnvBoolDefaultTrue(const char* envName) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            on = !(raw[0] == '0' && raw[1] == '\0') &&
                 _stricmp(raw, "false") != 0 &&
                 _stricmp(raw, "off") != 0;
            std::free(raw);
        }
        return on;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return true;
        return !(raw[0] == '0' && raw[1] == '\0');
#endif
    }

    inline std::uint32_t activeDxrAlphaMaxHits() noexcept
    {
        static const std::uint32_t sCap =
            clampDxrAlphaMaxHits(parseEnvUintDefault("FIREDODO_D3D12_DXR_ALPHA_MAX_HITS", kDefaultDxrAlphaMaxHits));
        return sCap;
    }

    inline bool mainRenderGraphPassesEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_MAIN_RENDER_GRAPH");
        return sEnabled;
    }
}
