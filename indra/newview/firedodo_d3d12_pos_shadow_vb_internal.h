// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Round 58 (Gap G13 + Gap G12 / ARCH C4):
//   - Gap G13: Dedicated 12-byte position-only static shadow vertex stream (float3 pos[3],
//     -66.7% vertex memory bandwidth vs 36-byte interleaved vertex buffer in opaque static shadows).
//     Env kill-switch: FIREDODO_D3D12_POS_ONLY_SHADOW_VB=0 restores 36-byte shadow VB.
//   - Gap G12 / ARCH C4: GPU-driven CSM Indirect static instancing (bit 5 = 32u in CsmClassifyCB::uFlags,
//     up to 16 instances/run packed in disjoint bits 16..19 of static-lane draw masks) + explicit
//     GPU-CSM activation & denseClub telemetry.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace firedodo_d3d12_pos_shadow_vb
{
    inline constexpr std::uint32_t kStaticPosVertStrideBytes = 12u;
    // Covers full kMaxStaticArenaVerts (32,000,000 * 12 B = 384,000,000 B < 384 MiB).
    inline constexpr std::uint64_t kStaticPosVbVirtualCapBytes = 384ull * 1024ull * 1024ull;
    // Matches bit 5 (32u) in CsmClassifyCB::uFlags.
    inline constexpr std::uint32_t kCsmClassifyFlagStaticInstancing = 32u;

    struct PosShadowVbAndGpuCsmTelemetry
    {
        std::atomic<std::uint32_t> posShadowVbActive{0u};
        std::atomic<std::uint64_t> posShadowVertsPacked{0u};
        std::atomic<std::uint64_t> posShadowBinds{0u};
        std::atomic<std::uint64_t> csmGpuIndirectDispatches{0u};
        std::atomic<std::uint64_t> csmGpuDenseClubDispatches{0u};
        std::atomic<std::uint64_t> csmGpuInstDispatches{0u};
    };

    inline PosShadowVbAndGpuCsmTelemetry sPosShadowTelemetry{};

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

    inline bool posOnlyShadowVbEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_POS_ONLY_SHADOW_VB");
        return sEnabled;
    }

    // Packs float3 position (first 12 bytes) from each 36-byte scene vertex into a tight 12-byte stream.
    // Exact bit-for-bit FP32 copy -> guaranteed 100% depth parity with full 36-byte vertex stream.
    inline void packSceneVerts36ToPos12(
        const void* srcVerts36,
        std::size_t vertCount,
        void* dstPos12) noexcept
    {
        if (!srcVerts36 || !dstPos12 || vertCount == 0u)
        {
            return;
        }
        const auto* src = static_cast<const std::uint8_t*>(srcVerts36);
        auto* dst = static_cast<std::uint8_t*>(dstPos12);
        for (std::size_t i = 0u; i < vertCount; ++i)
        {
            std::memcpy(dst + i * 12u, src + i * 36u, 12u);
        }
        sPosShadowTelemetry.posShadowVertsPacked.fetch_add(
            static_cast<std::uint64_t>(vertCount), std::memory_order_relaxed);
    }

    // Decodes a 32-bit GPU-CSM draw mask word produced by CS_CsmClassify:
    // Static lanes (0, 1) occupy bits 0..15 exclusively; dynamic/skinned lanes (2, 3) occupy bits 16..31.
    // When any bit in 0..15 is set, bits 16..19 hold extraInst = (instanceCount - 1) in [0..15].
    inline void decodeCsmDrawMaskWord(
        std::uint32_t rawMaskWord,
        std::uint32_t& outBucketMask,
        std::uint32_t& outInstanceCount) noexcept
    {
        if ((rawMaskWord & 0x0000FFFFu) != 0u)
        {
            outBucketMask = rawMaskWord & 0x0000FFFFu;
            outInstanceCount = 1u + ((rawMaskWord >> 16u) & 0xFu);
        }
        else
        {
            outBucketMask = rawMaskWord;
            outInstanceCount = 1u;
        }
    }

    inline std::uint32_t encodeCsmStaticDrawMaskWord(
        std::uint32_t staticBucketMask,
        std::uint32_t instanceCount) noexcept
    {
        const std::uint32_t cleanMask = staticBucketMask & 0x0000FFFFu;
        if (cleanMask == 0u) return 0u;
        const std::uint32_t clampedInst = (instanceCount < 1u) ? 1u : (instanceCount > 16u ? 16u : instanceCount);
        return cleanMask | (((clampedInst - 1u) & 0xFu) << 16u);
    }
}
