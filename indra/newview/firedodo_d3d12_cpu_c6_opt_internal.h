// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Round 53 (ARCH C6 / Gap G4 + Step 2a arenaMs spike elimination):
// 1. Multi-core parallelization thresholds & kill-switch for scene crowd prepass
//    (parallel attachment signature precomputation + parallel incremental owner-hierarchy audit).
// 2. Per-frame synchronous static shadow-IB index budget to prevent 11-16 ms Step2a arenaMs
//    spikes during heavy static slice bursts (overflow slices still render identically via
//    the normal static arena index buffer).
// 3. O(1) adjacent retired-span coalescing helper for static arena span lists.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace firedodo_d3d12_cpu_c6
{
    inline constexpr std::size_t kMinParallelOwnerAuditAvatars = 8u;
    inline constexpr std::size_t kMinParallelBudgetSigJobs = 4u;
    inline constexpr std::size_t kMinParallelRigVertEstJobs = 2u;
    inline constexpr std::uint32_t kDefaultStaticShadowIbFrameIndexBudget = 65536u;
    inline constexpr std::uint32_t kMaxSingleSyncShadowIbIndices = 98304u;
    inline constexpr std::size_t kMaxIncrementalDirtyAvatarsC6 = 40u;

    struct CpuC6OptTelemetry
    {
        std::atomic<std::uint64_t> ownerAuditParDispatches{0u};
        std::atomic<std::uint64_t> ownerAuditParAvatars{0u};
        std::atomic<std::uint64_t> sigPrecompParDispatches{0u};
        std::atomic<std::uint64_t> sigPrecompParAvatars{0u};
        std::atomic<std::uint64_t> rigEstParDispatches{0u};
        std::atomic<std::uint64_t> rigEstParAvatars{0u};
        std::atomic<std::uint64_t> retiredSpanTailCoalesces{0u};
    };

    inline CpuC6OptTelemetry sCpuC6Telemetry{};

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

    inline std::uint32_t parseEnvU32Default(const char* envName, std::uint32_t defaultVal) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        std::uint32_t val = defaultVal;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            if (raw[0] != '\0')
            {
                char* endp = nullptr;
                const unsigned long parsed = std::strtoul(raw, &endp, 10);
                if (endp != raw)
                {
                    val = static_cast<std::uint32_t>(
                        std::min<unsigned long>(parsed, 0xFFFFFFFFul));
                }
            }
            std::free(raw);
        }
        return val;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return defaultVal;
        char* endp = nullptr;
        const unsigned long parsed = std::strtoul(raw, &endp, 10);
        return (endp != raw) ? static_cast<std::uint32_t>(parsed) : defaultVal;
#endif
    }

    inline bool c6ParallelCrowdEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_C6_PARALLEL_CROWD");
        return sEnabled;
    }

    // 0 disables the per-frame cap (legacy unlimited behavior); default 65536 indices/frame.
    inline std::uint32_t staticShadowIbFrameIndexBudget() noexcept
    {
        static const std::uint32_t sBudget = parseEnvU32Default(
            "FIREDODO_D3D12_SHADOW_IB_FRAME_BUDGET",
            kDefaultStaticShadowIbFrameIndexBudget);
        return sBudget;
    }

    inline bool shouldParallelizeCrowdPhase(
        bool enabled,
        std::size_t workItemCount,
        std::size_t minThreshold) noexcept
    {
        return enabled && workItemCount >= minThreshold;
    }

    struct StaticShadowIbFrameBudgetTracker
    {
        std::uint32_t lastFrameNum = 0u;
        std::uint32_t indicesBuiltThisFrame = 0u;

        // Returns true if this static slice is within the synchronous per-frame shadow-IB budget.
        // Budget == 0 means unlimited (legacy). The first slice on a frame is allowed up to
        // max(budget, kMaxSingleSyncShadowIbIndices) so a normal large mesh is not starved.
        bool tryConsume(std::uint32_t frameNum, std::uint32_t wantIndices, std::uint32_t budget) noexcept
        {
            if (budget == 0u)
            {
                return true;
            }
            if (frameNum != lastFrameNum)
            {
                lastFrameNum = frameNum;
                indicesBuiltThisFrame = 0u;
            }
            const std::uint64_t nextTotal =
                static_cast<std::uint64_t>(indicesBuiltThisFrame) + static_cast<std::uint64_t>(wantIndices);
            if (indicesBuiltThisFrame == 0u)
            {
                const std::uint32_t firstCap = std::max<std::uint32_t>(budget, kMaxSingleSyncShadowIbIndices);
                if (wantIndices <= firstCap)
                {
                    indicesBuiltThisFrame = wantIndices;
                    return true;
                }
                return false;
            }
            if (nextTotal <= static_cast<std::uint64_t>(budget))
            {
                indicesBuiltThisFrame = static_cast<std::uint32_t>(nextTotal);
                return true;
            }
            return false;
        }
    };

    // O(1) tail coalescing for retired static arena spans with identical retiredFrame.
    // Preserves exact maturity semantics while cutting linear scan length during churn.
    template <typename SpanT>
    inline bool pushOrCoalesceRetiredSpan(
        std::vector<SpanT>& spans,
        std::uint32_t offset,
        std::uint32_t count,
        std::uint32_t retiredAtFrame)
    {
        if (count == 0u)
        {
            return false;
        }
        if (!spans.empty())
        {
            SpanT& back = spans.back();
            if (back.retiredFrame == retiredAtFrame)
            {
                const std::uint64_t backEnd =
                    static_cast<std::uint64_t>(back.offset) + static_cast<std::uint64_t>(back.count);
                const std::uint64_t newEnd =
                    static_cast<std::uint64_t>(offset) + static_cast<std::uint64_t>(count);
                if (backEnd == static_cast<std::uint64_t>(offset) &&
                    static_cast<std::uint64_t>(back.count) + static_cast<std::uint64_t>(count) <= 0xFFFFFFFFull)
                {
                    back.count += count;
                    return true;
                }
                if (newEnd == static_cast<std::uint64_t>(back.offset) &&
                    static_cast<std::uint64_t>(back.count) + static_cast<std::uint64_t>(count) <= 0xFFFFFFFFull)
                {
                    back.offset = offset;
                    back.count += count;
                    return true;
                }
            }
        }
        spans.push_back(SpanT{offset, count, retiredAtFrame});
        return false;
    }
}
