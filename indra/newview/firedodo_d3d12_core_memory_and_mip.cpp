// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_core_memory_and_mip.cpp
 * @brief D3D12 VRAM budget computation, memory accounting, draw-age tracking, and mip trim/cohort management (M3d).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_core_shared_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_d3d12_shadow_opt_internal.h"
#include "firedodo_d3d12_arena_indirection_internal.h"
#include "firedodo_d3d12_reserved_arena_internal.h"
#include "firedodo_d3d12_reserved_compact_internal.h"
#include "firedodo_d3d12_residency_guard_internal.h"
#include "firedodo_d3d12_root_sig_helper_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_d3d12_cpu_c6_opt_internal.h"
#include "firedodo_d3d12_compact_rigged_vb_internal.h"
#include "firedodo_d3d12_static_instancing_internal.h"
#include "firedodo_d3d12_dxr_alpha_policy_internal.h"
#include "firedodo_d3d12_pos_shadow_vb_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_pass_epilogue_compute_internal.h"
#include "firedodo_d3d12_buffer_factory_internal.h"
#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_fsr3_runtime.h"

namespace firedodo_d3d12_cutover
{
    bool isSystemRamUnderSeverePressure60FrameCached() noexcept
    {
        static std::atomic<U64> sLastPollBucket{UINT64_MAX};
        static std::atomic<bool> sCachedSeverePressure{false};
        const U64 curBucket = activeViewerFrameCount64() / 60u;
        U64 prevBucket = sLastPollBucket.load(std::memory_order_relaxed);
        if (curBucket != prevBucket &&
            sLastPollBucket.compare_exchange_strong(prevBucket, curBucket, std::memory_order_acq_rel))
        {
            MEMORYSTATUSEX memStat{};
            memStat.dwLength = sizeof(memStat);
            if (GlobalMemoryStatusEx(&memStat))
            {
                constexpr U64 kMinAvailPhysBytes = 1536ull * 1024ull * 1024ull;
                const bool severe =
                    (memStat.ullAvailPhys < kMinAvailPhysBytes) || (memStat.dwMemoryLoad >= 90u);
                sCachedSeverePressure.store(severe, std::memory_order_release);
                return severe;
            }
        }
        return sCachedSeverePressure.load(std::memory_order_acquire);
    }

    static thread_local U64 tWorldTextureBudgetCapForTest = 0u;

    std::uint64_t exchangeWorldTextureBudgetCapForTest(std::uint64_t bytes) noexcept
    {
        const auto previous = tWorldTextureBudgetCapForTest;
        tWorldTextureBudgetCapForTest = bytes;
        return previous;
    }

    bool isWorldTextureBudgetCapForTestActive() noexcept
    {
        return tWorldTextureBudgetCapForTest != 0u;
    }

    U64 directNativeWorldTexBudgetBytes(
        U64 dxgiBudget,
        U64 dxgiUsage,
        U64 worldResidentBytes,
        U64 explicitWorldBackedDxgiBytes,
        bool ignoreRamPressureForDiag) noexcept
    {
        constexpr U64 kMinBudgetBytes = 1024ULL * 1024ULL * 1024ULL;
        constexpr U64 kMaxBudgetBytes = 11264ULL * 1024ULL * 1024ULL;
        constexpr U64 kSafetyHeadroomBytes = 1024ULL * 1024ULL * 1024ULL;
        constexpr U64 kLargeGpuThresholdBytes = 11ULL * 1024ULL * 1024ULL * 1024ULL;
        // Round 113 (Punkt 4): after R69 + R112 eliminated full-arena compaction spikes (<= 32 MiB
        // scratch) and shrank the impostor atlas, lower the large-GPU safety margin from 1.75 GiB
        // to 1.0 GiB (trigger at 1.25 GiB / 94%) and raise large-GPU % caps so headroomCap controls
        // smoothly with zero cliff and +768 MiB more texture cache capacity.
        // R125 (Granskning 3.3): 1152 MiB (1.125 GiB) large-GPU safety margin leaves a clean
        // 256 MiB buffer above Governor Elevated (896 MiB) so a full texture cache stays 0% Elevated.
        constexpr U64 kLargeGpuSafetyHeadroomBytes = 1152ULL * 1024ULL * 1024ULL;
        constexpr U64 kLargeGpuPressureTriggerHeadroomBytes = 1280ULL * 1024ULL * 1024ULL;
        U64 baseBudget = 0u;
        if (dxgiBudget > 0u)
        {
            const bool isLargeGpu = (dxgiBudget >= kLargeGpuThresholdBytes);
            const U64 safetyHeadroomBytes = isLargeGpu ? kLargeGpuSafetyHeadroomBytes : kSafetyHeadroomBytes;
            const U64 pressureTriggerHeadroomBytes =
                isLargeGpu ? kLargeGpuPressureTriggerHeadroomBytes : kSafetyHeadroomBytes;
            const U64 pct70 = (dxgiBudget * 70u) / 100u;
            const U64 pct72 = (dxgiBudget * 72u) / 100u;
            const U64 pctNormal = isLargeGpu ? ((dxgiBudget * 78u) / 100u) : pct72;
            const U64 pctPressured = isLargeGpu ? ((dxgiBudget * 74u) / 100u) : ((dxgiBudget * 66u) / 100u);
            const U64 trackedWorldBacked = (explicitWorldBackedDxgiBytes != 0u)
                ? explicitWorldBackedDxgiBytes
                : textureSlabAllocator().worldBackedDxgiBytesFast();
            const U64 worldBackedDxgiBytes = std::max(worldResidentBytes, trackedWorldBacked);
            const U64 nonWorldBytes = (dxgiUsage > worldBackedDxgiBytes) ? (dxgiUsage - worldBackedDxgiBytes) : 0u;
            const U64 reservedBytes = nonWorldBytes + safetyHeadroomBytes;
            const U64 headroomCap = (dxgiBudget > reservedBytes) ? (dxgiBudget - reservedBytes) : kMinBudgetBytes;
            const U64 dxgiHeadroom = (dxgiBudget > dxgiUsage) ? (dxgiBudget - dxgiUsage) : 0u;
            const U64 pressurePctThreshold = isLargeGpu ? 94u : 92u;
            const bool dxgiVramPressured =
                (dxgiUsage >= (dxgiBudget * pressurePctThreshold) / 100u) ||
                (dxgiHeadroom < pressureTriggerHeadroomBytes);
            U64 anchoredBudget = std::min(dxgiVramPressured ? pctPressured : pctNormal, headroomCap);
            // Round 48: on large GPUs (>= 11 GiB), never override headroomCap upward with pct70;
            // doing so created a 2.3 GB cliff at the pressure boundary
            // that drove eviction->reupload oscillation and WDDM PCIe spills.
            if (!dxgiVramPressured && !isLargeGpu)
            {
                anchoredBudget = std::max(anchoredBudget, pct70);
            }
            baseBudget = std::clamp<U64>(anchoredBudget, kMinBudgetBytes, kMaxBudgetBytes);
        }
        else
        {
            const U64 vramMb = (gGLManager.mVRAM > 0) ? static_cast<U64>(gGLManager.mVRAM) : 4096ULL;
            baseBudget = std::clamp<U64>(
                (vramMb * 720ULL) * 1024ULL,
                kMinBudgetBytes,
                kMaxBudgetBytes);
        }
        (void)ignoreRamPressureForDiag;
        return tWorldTextureBudgetCapForTest != 0u && !ignoreRamPressureForDiag
            ? std::min(baseBudget, tWorldTextureBudgetCapForTest)
            : baseBudget;
    }

    U64 directNativeEffectiveWorldTexBudgetBytes(
        U64 dxgiBudget,
        U64 dxgiUsage,
        U64 worldResidentBytes) noexcept
    {
        U64 targetBudget = directNativeWorldTexBudgetBytes(dxgiBudget, dxgiUsage, worldResidentBytes);
        constexpr U64 kLargeGpuThresholdBytes = 11ULL * 1024ULL * 1024ULL * 1024ULL;
        const bool fsr3FgActiveOrWrapped = firedodo_fsr3::isFrameGenSwapChainWrapped();
#if defined(LL_WINDOWS)
        const U64 dxrResumeReserveBytes = firedodoQueryDxrReservedVramForResumeBytes();
#else
        U64 dxrResumeReserveBytes = 0u;
#endif
        const bool dxrActive =
            (firedodoQueryDxrGpuVramBytes() > (16ULL * 1024ULL * 1024ULL)) ||
            (dxrResumeReserveBytes > 0u);
        const U64 safetyHeadroomMiB =
            1536ULL + (fsr3FgActiveOrWrapped ? 256ULL : 0ULL) + (dxrActive ? 512ULL : 0ULL);
        const U64 kLargeGpuSafetyHeadroomBytes = safetyHeadroomMiB * 1024ULL * 1024ULL;
        const U64 kLargeGpuPressureTriggerHeadroomBytes = (safetyHeadroomMiB + 128ULL) * 1024ULL * 1024ULL;
        constexpr U64 kEmergencyHeadroomBytes = 640ULL * 1024ULL * 1024ULL;
        const U64 effectiveEmergencyHeadroomBytes =
            dxrActive ? (1024ULL * 1024ULL * 1024ULL) : kEmergencyHeadroomBytes;
        constexpr U64 kDeadbandBytes = 256ULL * 1024ULL * 1024ULL;
        constexpr U64 kMaxDropStepBytes = 256ULL * 1024ULL * 1024ULL;
        constexpr U64 kMinBudgetBytes = 1024ULL * 1024ULL * 1024ULL;
        const U64 dxgiHeadroom = (dxgiBudget > dxgiUsage) ? (dxgiBudget - dxgiUsage) : 0u;
        if (dxgiBudget >= kLargeGpuThresholdBytes)
        {
            const U64 worldBackedDxgiBytes =
                std::max(worldResidentBytes, textureSlabAllocator().worldBackedDxgiBytesFast());
            const U64 nonWorldBytes =
                (dxgiUsage > worldBackedDxgiBytes) ? (dxgiUsage - worldBackedDxgiBytes) : 0u;
            // When user-enabled DXR/PT is temporarily VRAM-paused, keep reserving its rebuild
            // footprint so world textures never grow into PT's vacated VRAM and lock PT out.
            const U64 reservedBytes = nonWorldBytes + kLargeGpuSafetyHeadroomBytes + dxrResumeReserveBytes;
            const U64 strictHeadroomCap =
                (dxgiBudget > reservedBytes) ? (dxgiBudget - reservedBytes) : kMinBudgetBytes;
            const U64 usagePctTrigger = (dxrActive || fsr3FgActiveOrWrapped) ? 86u : 89u;
            const bool pressured =
                (dxrResumeReserveBytes > 0u) ||
                (dxgiUsage >= (dxgiBudget * usagePctTrigger) / 100u) ||
                (dxgiHeadroom < kLargeGpuPressureTriggerHeadroomBytes);
            if (pressured)
            {
                targetBudget = std::min(targetBudget, std::max(kMinBudgetBytes, strictHeadroomCap));
            }
        }

        // Hysteresis deadband (256 MB) + gradual downward/upward clamp prevents eviction oscillation
        // and transient WDDM DXGI budget spike jumps (Round 40).
        static std::mutex sBudgetHysteresisMutex;
        static U64 sLastDxgiBudget = 0u;
        static U64 sSmoothedBudget = 0u;
        static std::chrono::steady_clock::time_point sLastDropStepAt{};
        std::lock_guard<std::mutex> lock(sBudgetHysteresisMutex);
        const auto nowStep = std::chrono::steady_clock::now();
        if (sSmoothedBudget == 0u || dxgiBudget == 0u)
        {
            sLastDxgiBudget = dxgiBudget;
            sSmoothedBudget = targetBudget;
            sLastDropStepAt = nowStep;
            return targetBudget;
        }
        const bool dxgiBudgetDropped = (dxgiBudget < sLastDxgiBudget);
        sLastDxgiBudget = dxgiBudget;
        if (dxgiBudgetDropped && targetBudget < sSmoothedBudget)
        {
            sSmoothedBudget = targetBudget;
            sLastDropStepAt = nowStep;
            return targetBudget;
        }
        if (targetBudget >= sSmoothedBudget)
        {
            if (dxrResumeReserveBytes > 0u)
            {
                return sSmoothedBudget;
            }
            // Round 113 (Punkt 4): require 128 MiB hysteresis above the 1.0 GiB large-GPU safety
            // margin (1.125 GiB = 1152 MiB free VRAM) before stepping the smoothed budget upward.
            // Keeping this below typical steady-state free VRAM (~1.2 GiB) prevents budget ratchet
            // lock-in after transient dips while deadband (256 MiB) + 250 ms pacing prevent oscillation.
            // It has to stay below what the target itself leaves free. While it followed that margin (2 GiB with
            // ray tracing), textures that kept to their target never left enough room to raise it: in a club it
            // stood at 4.4 GB for a minute while the formula above said 5.8, and 1.4 GB in view went for nothing.
            constexpr U64 kLargeGpuUpwardHysteresisBytes = 128ULL * 1024ULL * 1024ULL;
            constexpr U64 kRaiseHeadroomBytes = 1024ULL * 1024ULL * 1024ULL + kLargeGpuUpwardHysteresisBytes;
            if (dxgiBudget >= kLargeGpuThresholdBytes && dxgiHeadroom < kRaiseHeadroomBytes)
            {
                return sSmoothedBudget;
            }
            const U64 riseDelta = targetBudget - sSmoothedBudget;
            if (riseDelta > kDeadbandBytes &&
                (sLastDropStepAt.time_since_epoch().count() == 0 ||
                 (nowStep - sLastDropStepAt) >= std::chrono::milliseconds(250)))
            {
                const U64 step = std::min(riseDelta, kMaxDropStepBytes);
                sSmoothedBudget += step;
                sLastDropStepAt = nowStep;
            }
            return sSmoothedBudget;
        }
        const U64 dropDelta = sSmoothedBudget - targetBudget;
        if (dxgiBudget > 0u && dxgiHeadroom < effectiveEmergencyHeadroomBytes)
        {
            sSmoothedBudget = targetBudget;
            sLastDropStepAt = nowStep;
            return sSmoothedBudget;
        }
        if (dropDelta <= kDeadbandBytes && (dxgiBudget == 0u || dxgiHeadroom >= kLargeGpuSafetyHeadroomBytes))
        {
            return sSmoothedBudget;
        }
        if (sLastDropStepAt.time_since_epoch().count() == 0 ||
            (nowStep - sLastDropStepAt) >= std::chrono::milliseconds(250))
        {
            const U64 step = std::min(dropDelta, kMaxDropStepBytes);
            sSmoothedBudget = (sSmoothedBudget > step) ? (sSmoothedBudget - step) : targetBudget;
            sLastDropStepAt = nowStep;
        }
        return sSmoothedBudget;
    }


    bool worldTextureDrawAgeEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_WORLD_TEX_AGE");
            return !(value && std::strcmp(value, "0") == 0);
        }();
        return enabled;
    }

    bool sWorldTextureMipTrialSubmitted = false;
    U64 sWorldTextureMipTrialLastAttempt = UINT64_MAX;

    bool worldTextureMipTrialEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_WORLD_MIP_TRIAL");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        return enabled;
    }

    bool worldTextureMipCohortEnabled() noexcept
    {
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_WORLD_MIP_TRIAL");
            return value && std::strcmp(value, "scene8") == 0;
        }();
        return enabled;
    }

    bool worldTextureMipCohortFenceReady(const FiredodoD3D12NativeCutoverState& st) noexcept
    {
        if (sWorldTextureMipCohortFence == 0u) return true;
        const U64 completed = st.directPresentFence ? st.directPresentFence->GetCompletedValue() : 0u;
        return completed != UINT64_MAX && completed >= sWorldTextureMipCohortFence;
    }

    void recordWorldTextureDrawAge(
        FiredodoD3D12NativeCutoverState& st,
        const D3D12WorldTextureUseSample& sample,
        U32 viewerFrame) noexcept
    {
        // Encode frame zero as one so a cleared slot has an unambiguous sentinel.
        const U64 stamp = static_cast<U64>(viewerFrame) + 1u;
        if (st.worldTexFirstTrackedFrame == 0u) st.worldTexFirstTrackedFrame = stamp;
        ++st.worldTexTrackedSubmissions;
        for (U32 wi = 0u; wi < sample.roles.size(); ++wi)
        {
            if (sample.roles[wi] != 0u) st.worldTexLastSubmittedFrame[wi] = stamp;
        }
    }

    void serviceWorldTextureMipRestoresLocked(FiredodoD3D12NativeCutoverState& st,
        const D3D12WorldTextureUseSample* submitted) noexcept
    {
        const auto now = WorldTraceClock::now();
        if (auto* active = sActiveWorldTextureMipRestore)
        {
            const bool ownsSlot = worldTextureMipRestoreOwnsSlotLocked(st, *active);
            if (active->fetching || active->encoding || (ownsSlot && st.directPresentWorldTexDirty[active->owner.slot]))
                return;
            const auto deadline = active->expires != WorldTraceClock::time_point{} ? active->expires : active->offerDeadline;
            if (ownsSlot && !active->forbidden && (deadline == WorldTraceClock::time_point{} || now < deadline)) return;

            releaseActiveWorldTextureMipRestoreLocked();
            if (!ownsSlot) *active = {};
            else if (!active->forbidden)
            {
                active->nextAttempt = now + std::chrono::seconds(5);
                LL_INFOS("Firedodo") << "D3D12WorldMipTrial stage=restoreExpired key=" << active->key << LL_ENDL;
            }
        }
        for (auto& demand : sWorldTextureMipRestores)
        {
            if (!worldTextureMipRestoreOwnsSlotLocked(st, demand) || demand.forbidden || now < demand.nextAttempt ||
                st.directPresentWorldTexDirty[demand.owner.slot]) continue;
            if (demand.requiresDraw && (!submitted || submitted->roles[demand.owner.slot] == 0u)) continue;
            activateWorldTextureMipRestoreLocked(demand, demand.requiresDraw ? now + std::chrono::seconds(2)
                : WorldTraceClock::time_point{});
            break;
        }
    }


    struct D3D12WorldTextureMipCensus
    {
        struct Savings
        {
            U32 slots = 0u;
            U64 logicalBytes = 0u;
            U64 allocationBytes = 0u;

            void add(U64 logical, U64 allocated) noexcept
            {
                ++slots;
                logicalBytes += logical;
                allocationBytes += allocated;
            }
        };

        static constexpr std::array formats{DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_BC1_UNORM,
            DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_BC5_UNORM, DXGI_FORMAT_BC7_UNORM};
        std::array<Savings, formats.size()> byFormat{};
        Savings total;
        Savings neverSubmitted;
        U32 unsupportedSlots = 0u;
        U32 probeHeldSlots = 0u;
        U32 unknownAllocationSlots = 0u;
        U32 noAllocationSavingSlots = 0u;

        struct AllocationEstimate
        {
            U64 width;
            U32 height;
            UINT16 mips;
            DXGI_FORMAT format;
            U64 bytes;
        };
        // Share the driver's answer across identical descriptors within this sample.
        // The fixed table bounds driver calls and avoids allocating in the render loop.
        std::array<AllocationEstimate, 64u> estimates{};
        U32 allocationQueries = 0u;

        U64 allocationForTail(ID3D12Device& device, const D3D12_RESOURCE_DESC& tail) noexcept
        {
            for (U32 i = 0u; i < allocationQueries; ++i)
            {
                const auto& entry = estimates[i];
                if (entry.width == tail.Width && entry.height == tail.Height &&
                    entry.mips == tail.MipLevels && entry.format == tail.Format) return entry.bytes;
            }
            if (allocationQueries == estimates.size()) return UINT64_MAX;
            const U64 bytes = device.GetResourceAllocationInfo(0u, 1u, &tail).SizeInBytes;
            estimates[allocationQueries++] = {tail.Width, tail.Height, tail.MipLevels, tail.Format, bytes};
            return bytes;
        }

        void note(const FiredodoD3D12NativeCutoverState& st, U32 wi, const D3D12_RESOURCE_DESC& source) noexcept
        {
            D3D12_RESOURCE_DESC tail{};
            const U64 oldLogical = st.directPresentWorldTexGpuBytes[wi];
            if (oldLogical == 0u || st.directPresentWorldTexSrcExtent[wi] == 0u ||
                st.directPresentWorldTexFirstResidentMip[wi] != 0u || !st.directPresentWorldTexResourceInSrvState[wi] ||
                !makeWorldTextureMipTailDesc(source, st.directPresentWorldTexSubmittedExtent[wi], tail))
            {
                ++unsupportedSlots;
                return;
            }
            if (worldTextureMipSourceCapturedByProbe(st, st.directPresentWorldTexD3D12[wi]))
            {
                ++probeHeldSlots;
                return;
            }
            const U64 oldAllocation = st.directPresentWorldTexAllocationBytes[wi];
            const U64 newAllocation = oldAllocation != 0u && oldAllocation != UINT64_MAX
                ? allocationForTail(*st.directPresentDevice, tail) : UINT64_MAX;
            if (newAllocation == 0u || newAllocation == UINT64_MAX)
            {
                ++unknownAllocationSlots;
                return;
            }
            const U64 newLogical = computeD3D12WorldTexUploadLayout(static_cast<U32>(tail.Width),
                tail.Height, tail.Format, tail.MipLevels).totalGpuBytes;
            if (newAllocation >= oldAllocation || newLogical >= oldLogical)
            {
                ++noAllocationSavingSlots;
                return;
            }
            const DXGI_FORMAT canonicalFormat =
                (tail.Format == DXGI_FORMAT_BC7_UNORM_SRGB) ? DXGI_FORMAT_BC7_UNORM : tail.Format;
            const auto formatIndex = static_cast<std::size_t>(
                std::find(formats.begin(), formats.end(), canonicalFormat) - formats.begin());
            const U64 logicalSavings = oldLogical - newLogical;
            const U64 allocationSavings = oldAllocation - newAllocation;
            if (formatIndex < byFormat.size())
            {
                byFormat[formatIndex].add(logicalSavings, allocationSavings);
            }
            total.add(logicalSavings, allocationSavings);
            if (st.worldTexLastSubmittedFrame[wi] == 0u) neverSubmitted.add(logicalSavings, allocationSavings);
        }
    };

    bool shouldMeasureWorldTextureMipCensus(const FiredodoD3D12NativeCutoverState& st,
        U64 budgetBytes, U32 viewerFrame) noexcept
    {
        return st.directPresentDevice && st.residentWorldTexGpuBytes > budgetBytes &&
            st.worldTexTrackedSubmissions != 0u && st.worldTexFirstTrackedFrame != 0u &&
            viewerFrame - static_cast<U32>(st.worldTexFirstTrackedFrame - 1u) >=
                D3D12WorldTextureDrawAgeCounts::windowViewerFrames;
    }

    void updateAndLogD3D12MemoryAccountingLocked(
        FiredodoD3D12NativeCutoverState& st,
        const D3D12WorldTextureUseSample* submittedWorldTextures,
        const D3D12SceneTextureKeyPacket& activeTextureKeyPacket,
        const char* reason) noexcept
    {
        const bool forceLog = submittedWorldTextures != nullptr;
        auto& mem = st.lastMemoryStats;
        if (forceLog)
        {
            PROCESS_MEMORY_COUNTERS_EX pmc = {};
            pmc.cb = sizeof(pmc);
            if (K32GetProcessMemoryInfo(
                    GetCurrentProcess(),
                    reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                    sizeof(pmc)))
            {
                mem.processPrivateCommitBytes = static_cast<U64>(pmc.PrivateUsage);
                mem.peakProcessPrivateCommitBytes = std::max(mem.peakProcessPrivateCommitBytes, mem.processPrivateCommitBytes);
                mem.processWorkingSetBytes = static_cast<U64>(pmc.WorkingSetSize);
                mem.peakProcessWorkingSetBytes = std::max(mem.peakProcessWorkingSetBytes, static_cast<U64>(pmc.PeakWorkingSetSize));
            }
        }

        bool gotBridgeSnap = false;
        if (auto* bridge = FiredodoRenderBridge::getExistingInstance())
        {
            firedodo_gpu::BudgetSnapshot gpuSnap{};
            if (bridge->getGpuBudgetSnapshot(gpuSnap))
            {
                if (gpuSnap.local.known)
                {
                    mem.dxgiLocalUsageBytes = gpuSnap.local.usageBytes;
                    mem.dxgiLocalBudgetBytes = gpuSnap.local.budgetBytes;
                    mem.peakDxgiLocalUsageBytes = std::max(mem.peakDxgiLocalUsageBytes, mem.dxgiLocalUsageBytes);
                    gotBridgeSnap = (gpuSnap.local.budgetBytes > 0u);
                }
                if (gpuSnap.nonLocal.known)
                {
                    mem.dxgiNonLocalUsageBytes = gpuSnap.nonLocal.usageBytes;
                    mem.dxgiNonLocalBudgetBytes = gpuSnap.nonLocal.budgetBytes;
                    mem.peakDxgiNonLocalUsageBytes = std::max(mem.peakDxgiNonLocalUsageBytes, mem.dxgiNonLocalUsageBytes);
                }
            }
        }
        if (!gotBridgeSnap && st.directPresentDevice && (forceLog || mem.dxgiLocalBudgetBytes == 0u))
        {
            const LUID luid = st.directPresentDevice->GetAdapterLuid();
            static Microsoft::WRL::ComPtr<IDXGIAdapter3> sCachedAdapter3;
            static LUID sCachedLuid = {};
            if (!sCachedAdapter3 || sCachedLuid.LowPart != luid.LowPart || sCachedLuid.HighPart != luid.HighPart)
            {
                sCachedAdapter3.Reset();
                Microsoft::WRL::ComPtr<IDXGIFactory4> dxgiFactory;
                if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&dxgiFactory))) && dxgiFactory)
                {
                    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
                    if (SUCCEEDED(dxgiFactory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter1))) && adapter1)
                    {
                        (void)adapter1.As(&sCachedAdapter3);
                        if (sCachedAdapter3) sCachedLuid = luid;
                    }
                }
            }
            if (sCachedAdapter3)
            {
                DXGI_QUERY_VIDEO_MEMORY_INFO localInfo{};
                if (SUCCEEDED(sCachedAdapter3->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localInfo)) &&
                    localInfo.Budget > 0u)
                {
                    mem.dxgiLocalUsageBytes = localInfo.CurrentUsage;
                    mem.dxgiLocalBudgetBytes = localInfo.Budget;
                    mem.peakDxgiLocalUsageBytes = std::max(mem.peakDxgiLocalUsageBytes, mem.dxgiLocalUsageBytes);
                }
                DXGI_QUERY_VIDEO_MEMORY_INFO nonLocalInfo{};
                if (SUCCEEDED(sCachedAdapter3->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocalInfo)))
                {
                    mem.dxgiNonLocalUsageBytes = nonLocalInfo.CurrentUsage;
                    mem.dxgiNonLocalBudgetBytes = nonLocalInfo.Budget;
                    mem.peakDxgiNonLocalUsageBytes = std::max(mem.peakDxgiNonLocalUsageBytes, mem.dxgiNonLocalUsageBytes);
                }
            }
        }

        const UiEngineMemoryAccounting uiMem = queryNativeD3D12UiEngineMemoryAccounting();
        const auto slabStats = textureSlabAllocator().queryStats();

        // 0. WorldTexturesGpuDefault + NativeUiTexturesGpu (tracked incrementally in O(1))
        U64 worldTexGpuBytes = st.residentWorldTexGpuBytes + uiMem.texGpuPhysicalBytes;
        U32 worldTexGpuCount = st.residentWorldTexGpuCount + uiMem.texGpuCount;
        for (int ti = 0; ti < 4; ++ti)
        {
            if (st.directPresentDefaultTexD3D12[ti])
            {
                worldTexGpuBytes += 32u * 32u * 4u;
                ++worldTexGpuCount;
            }
        }
        mem.texGpuDefaultBytes = worldTexGpuBytes;
        mem.peakTexGpuDefaultBytes = std::max(mem.peakTexGpuDefaultBytes, worldTexGpuBytes);
        mem.liveTexturesCount = worldTexGpuCount;
        mem.peakLiveTexturesCount = std::max(mem.peakLiveTexturesCount, worldTexGpuCount);

        // 1. WorldTexturesUploadStaging + NativeUiUploads
        U64 worldTexUpBytes = uiMem.uploadHeapBytes;
        U32 worldTexUpCount = uiMem.uploadBufCount;
        for (int ti = 0; ti < 4; ++ti)
        {
            if (st.directPresentDefaultTexUpload[ti])
            {
                worldTexUpBytes += 256u * 32u;
                ++worldTexUpCount;
            }
        }
        for (int i = 0; i < 3; ++i)
        {
            if (st.directPresentTexUploadArena[i])
            {
                worldTexUpBytes += st.directPresentTexUploadArenaCapBytes[i];
                ++worldTexUpCount;
            }
        }
        mem.texUploadHeapBytes = worldTexUpBytes;
        mem.peakTexUploadHeapBytes = std::max(mem.peakTexUploadHeapBytes, worldTexUpBytes);
        mem.texUploadHeapCount = worldTexUpCount;

        // 2. WorldTexturesCpuStaging
        U64 worldTexCpuBytes = mem.texCpuStagingBytes;
        U32 occupiedWorldTexSlots = 0u;
        U32 dirtyWorldTexSlots = 0u;
        U32 worldGpuDirtyCount = 0u;
        U32 worldGpuCleanAgeBlockedCount = 0u;
        U32 worldGpuCleanEligibleCount = 0u;
        U64 worldGpuDirtyBytes = 0u;
        U64 worldGpuCleanAgeBlockedBytes = 0u;
        U64 worldGpuCleanEligibleBytes = 0u;
        U32 worldGpuDrawReferencedSlots = 0u;
        U32 worldMipCohortLiveSlots = 0u;
        U64 worldMipCohortLiveSavedBytes = 0u;
        U32 worldGpuSubmittedExtentSlots = 0u;
        U32 worldGpuStagedWithoutSubmittedExtentSlots = 0u;
        U32 worldGpuStagedLargerExtentSlots = 0u;
        U32 worldGpuSubmittedExtentMismatchSlots = 0u;
        U64 worldGpuSlotAllocationBytes = 0u;
        U32 worldGpuSlotAllocationUnknownCount = 0u;
        U64 worldGpuDrawReferencedBytes = 0u;
        U64 worldGpuDrawUnreferencedAgeBlockedBytes = 0u;
        D3D12WorldTextureDrawAgeCounts drawAgeCounts;
        std::optional<D3D12WorldTextureMipCensus> mipCensus;
        const U64 worldBudgetBytes = directNativeEffectiveWorldTexBudgetBytes(
            mem.dxgiLocalBudgetBytes, mem.dxgiLocalUsageBytes, st.residentWorldTexGpuBytes);
        U64 worldGpuDrawNormalOnlyRgba8Bytes = 0u;
        U64 worldGpuDrawNormalMixedRgba8Bytes = 0u;
        U64 worldGpuBc5SavedBytes = 0u;
        std::array<U32, 6> worldGpuFormatCounts{};
        std::array<U64, 6> worldGpuFormatBytes{};
        U32 worldGpuFormatEstimatedCount = 0u;
        // R114 (Punkt 6): Size histogram (<=256, 512, 1024, >=2048), owner breakdown
        // (SelfAv, OtherAv, ImpOnly, World, Unseen), and bytes resident above screen goal.
        std::array<U32, 4> worldTexSizeHistCounts{};
        std::array<U64, 4> worldTexSizeHistBytes{};
        std::array<U32, 5> worldTexOwnerCounts{};
        std::array<U64, 5> worldTexOwnerBytes{};
        U32 worldTexOverGoalCount = 0u;
        U64 worldTexOverGoalBytes = 0u;
        std::array<U64, 5> worldTexOverGoalOwnerBytes{};
        if (forceLog)
        {
            WorldTexRegistryLockGuard regLock(st);
            worldTexCpuBytes =
                static_cast<U64>(st.directPresentWorldTexKeyToSlotIdx.bucket_count()) * sizeof(void*) +
                static_cast<U64>(st.directPresentWorldTexKeyToSlotIdx.size()) * 24u +
                static_cast<U64>(st.directPresentWantedTexKeyLastFrame.bucket_count()) * sizeof(void*) +
                static_cast<U64>(st.directPresentWantedTexKeyLastFrame.size()) * 24u;
            U32 worldTexCpuCount = 0u;
            const U64 residentSnapshotViewerFrame = activeViewerFrameCount64();
            if (worldTextureMipCohortEnabled())
            {
                for (const auto& demand : sWorldTextureMipRestores)
                {
                    if (!demand.requiresDraw || !worldTextureMipRestoreOwnsSlotLocked(st, demand)) continue;
                    ++worldMipCohortLiveSlots;
                    const U64 allocated = st.directPresentWorldTexAllocationBytes[demand.owner.slot];
                    if (allocated != 0u && allocated < demand.allocationBytes)
                        worldMipCohortLiveSavedBytes += demand.allocationBytes - allocated;
                }
            }
            if (shouldMeasureWorldTextureMipCensus(st, worldBudgetBytes, static_cast<U32>(residentSnapshotViewerFrame)))
                mipCensus.emplace();
            for (U32 wi = 0u; wi < kDirectNativeWorldTexSlotCount; ++wi)
            {
                occupiedWorldTexSlots += (st.directPresentWorldTexKey[wi] != 0u);
                dirtyWorldTexSlots += st.directPresentWorldTexDirty[wi];
                const U32 submittedExtent = st.directPresentWorldTexSubmittedExtent[wi];
                auto* resource = st.directPresentWorldTexD3D12[wi];
                worldGpuSubmittedExtentSlots += (submittedExtent != 0u);
                if (st.directPresentWorldTexDirty[wi])
                {
                    const U32 stagedExtent = std::max(st.directPresentWorldTexWidth[wi], st.directPresentWorldTexHeight[wi]);
                    worldGpuStagedWithoutSubmittedExtentSlots += (submittedExtent == 0u);
                    worldGpuStagedLargerExtentSlots += (submittedExtent != 0u && stagedExtent > submittedExtent);
                }
                worldGpuSubmittedExtentMismatchSlots += (submittedExtent != 0u && !resource);
                // This is the existing seen/demand age, not GPU-use age.
                // Eligibility is a snapshot predicate, not a promise of eviction.
                if (resource)
                {
                    const U32 tw = st.directPresentWorldTexWidth[wi] ? static_cast<U32>(st.directPresentWorldTexWidth[wi]) : 256u;
                    const U32 th = st.directPresentWorldTexHeight[wi] ? static_cast<U32>(st.directPresentWorldTexHeight[wi]) : 256u;
                    const U64 slotBytes = st.directPresentWorldTexGpuBytes[wi]
                        ? static_cast<U64>(st.directPresentWorldTexGpuBytes[wi])
                        : (static_cast<U64>(tw) * th * 4u);
                    const U64 allocationBytes = st.directPresentWorldTexAllocationBytes[wi];
                    if (allocationBytes == UINT64_MAX || allocationBytes == 0u)
                    {
                        ++worldGpuSlotAllocationUnknownCount;
                        worldGpuSlotAllocationBytes += slotBytes;
                    }
                    else
                    {
                        worldGpuSlotAllocationBytes += allocationBytes;
                    }
                    // Classify the existing resource from cached slot metadata when clean; only query COM GetDesc()
                    // on dirty/uninitialized slots or when mipCensus specifically requests a full resource desc.
                    const bool cleanCachedSlotMeta =
                        (st.directPresentWorldTexDirty[wi] == 0u) &&
                        (st.directPresentWorldTexFormat[wi] != 0u) &&
                        (st.directPresentWorldTexWidth[wi] > 0u) &&
                        (st.directPresentWorldTexHeight[wi] > 0u);
                    D3D12_RESOURCE_DESC resourceDesc = {};
                    bool hasResourceDesc = false;
                    if (!cleanCachedSlotMeta)
                    {
                        resourceDesc = resource->GetDesc();
                        hasResourceDesc = true;
                    }
                    else
                    {
                        resourceDesc.Width = static_cast<UINT64>(st.directPresentWorldTexWidth[wi]);
                        resourceDesc.Height = static_cast<UINT>(st.directPresentWorldTexHeight[wi]);
                        resourceDesc.Format = static_cast<DXGI_FORMAT>(st.directPresentWorldTexFormat[wi]);
                        resourceDesc.MipLevels = st.directPresentWorldTexMipCount[wi]
                            ? static_cast<UINT16>(st.directPresentWorldTexMipCount[wi])
                            : 1u;
                    }
                    worldGpuSubmittedExtentMismatchSlots += (submittedExtent != 0u &&
                        (submittedExtent != std::max<U64>(resourceDesc.Width, resourceDesc.Height) ||
                         !st.directPresentWorldTexResourceInSrvState[wi]));
                    const DXGI_FORMAT resourceFormat = resourceDesc.Format;
                    U32 formatBin = 3u;
                    switch (resourceFormat)
                    {
                    case DXGI_FORMAT_BC1_TYPELESS:
                    case DXGI_FORMAT_BC1_UNORM:
                    case DXGI_FORMAT_BC1_UNORM_SRGB: formatBin = 0u; break;
                    case DXGI_FORMAT_BC3_TYPELESS:
                    case DXGI_FORMAT_BC3_UNORM:
                    case DXGI_FORMAT_BC3_UNORM_SRGB: formatBin = 1u; break;
                    case DXGI_FORMAT_BC7_TYPELESS:
                    case DXGI_FORMAT_BC7_UNORM:
                    case DXGI_FORMAT_BC7_UNORM_SRGB: formatBin = 5u; break;
                    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
                    case DXGI_FORMAT_R8G8B8A8_UNORM:
                    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
                    case DXGI_FORMAT_R8G8B8A8_UINT:
                    case DXGI_FORMAT_R8G8B8A8_SNORM:
                    case DXGI_FORMAT_R8G8B8A8_SINT: formatBin = 2u; break;
                    case DXGI_FORMAT_BC5_UNORM: formatBin = 4u; break;
                    default: break;
                    }
                    ++worldGpuFormatCounts[formatBin];
                    worldGpuFormatBytes[formatBin] += slotBytes;
                    const U32 maxExtent = std::max<U32>(static_cast<U32>(resourceDesc.Width), resourceDesc.Height);
                    const U32 sizeBin = firedodoWorldTexSizeBin(maxExtent);
                    ++worldTexSizeHistCounts[sizeBin];
                    worldTexSizeHistBytes[sizeBin] += slotBytes;
                    const std::uint8_t winOwnerMask =
                        st.directPresentWorldTexWindowOwnerMaskAtomic[wi].exchange(0u, std::memory_order_relaxed);
                    const U32 winMaxGoal = static_cast<U32>(
                        st.directPresentWorldTexWindowMaxGoalDimAtomic[wi].exchange(0u, std::memory_order_relaxed));
                    const U32 ownerBin = firedodoWorldTexOwnerBucket(winOwnerMask);
                    ++worldTexOwnerCounts[ownerBin];
                    worldTexOwnerBytes[ownerBin] += slotBytes;
                    if (winMaxGoal > 0u)
                    {
                        const U64 overGoal = firedodoWorldTexBytesOverGoal(maxExtent, winMaxGoal, slotBytes);
                        if (overGoal > 0u)
                        {
                            ++worldTexOverGoalCount;
                            worldTexOverGoalBytes += overGoal;
                            worldTexOverGoalOwnerBytes[ownerBin] += overGoal;
                        }
                    }
                    if (resourceFormat == DXGI_FORMAT_BC5_UNORM)
                    {
                        const auto rgba = computeD3D12WorldTexUploadLayout(static_cast<U32>(resourceDesc.Width),
                            resourceDesc.Height, DXGI_FORMAT_R8G8B8A8_UNORM, resourceDesc.MipLevels);
                        if (rgba.totalGpuBytes > slotBytes) worldGpuBc5SavedBytes += rgba.totalGpuBytes - slotBytes;
                    }
                    worldGpuFormatEstimatedCount += (st.directPresentWorldTexGpuBytes[wi] == 0u);
                    const U8 drawRoles = submittedWorldTextures->roles[wi];
                    if (drawRoles != 0u)
                    {
                        ++worldGpuDrawReferencedSlots;
                        worldGpuDrawReferencedBytes += slotBytes;
                        if (formatBin == 2u && (drawRoles & D3D12WorldTextureUseSample::Normal) != 0u)
                        {
                            if (drawRoles == D3D12WorldTextureUseSample::Normal)
                                worldGpuDrawNormalOnlyRgba8Bytes += slotBytes;
                            else
                                worldGpuDrawNormalMixedRgba8Bytes += slotBytes;
                        }
                    }
                    if (st.directPresentWorldTexDirty[wi])
                    {
                        ++worldGpuDirtyCount;
                        worldGpuDirtyBytes += slotBytes;
                    }
                    else if (isWorldTexSlotEvictableByTrueDrawAge(
                                 st, wi, residentSnapshotViewerFrame, &activeTextureKeyPacket))
                    {
                        ++worldGpuCleanEligibleCount;
                        worldGpuCleanEligibleBytes += slotBytes;
                    }
                    else
                    {
                        ++worldGpuCleanAgeBlockedCount;
                        worldGpuCleanAgeBlockedBytes += slotBytes;
                        if (drawRoles == 0u)
                        {
                            worldGpuDrawUnreferencedAgeBlockedBytes += slotBytes;
                            if (st.worldTexTrackedSubmissions != 0u)
                            {
                                const auto group = drawAgeCounts.note(static_cast<U32>(residentSnapshotViewerFrame),
                                    st.worldTexLastSubmittedFrame[wi],
                                    activeTextureKeyPacket.matchesWorldSlotKey(
                                        firedodoWorldTexPoolIdxToSrvSlot(wi), st.directPresentWorldTexKey[wi]),
                                    slotBytes);
                                if (mipCensus && group == D3D12WorldTextureDrawAgeCounts::PacketExpected)
                                {
                                    if (!hasResourceDesc)
                                    {
                                        resourceDesc = resource->GetDesc();
                                        hasResourceDesc = true;
                                    }
                                    mipCensus->note(st, wi, resourceDesc);
                                }
                            }
                        }
                    }
                }
                const U64 cap = static_cast<U64>(st.directPresentWorldTexCpuStaging[wi].capacity());
                if (cap > 0u)
                {
                    worldTexCpuBytes += cap;
                    ++worldTexCpuCount;
                }
            }
            mem.texCpuStagingBytes = worldTexCpuBytes;
            mem.peakTexCpuStagingBytes = std::max(mem.peakTexCpuStagingBytes, worldTexCpuBytes);
            mem.texCpuStagingCount = worldTexCpuCount;
        }
        else
        {
            mem.peakTexCpuStagingBytes = std::max(mem.peakTexCpuStagingBytes, mem.texCpuStagingBytes);
        }

        // 3. StaticGeometryGpuDefault (+ GPU Rigged Bind & Skinned Avatar DEFAULT Arenas)
        auto& ngMem = nextGenState();
        const U64 riggedGpuCapBytes =
            (ngMem.riggedBindVertexDefault ? ngMem.riggedBindVertexCapBytes : 0u) +
            (ngMem.riggedIndexDefault ? ngMem.riggedIndexCapBytes : 0u) +
            (ngMem.skinnedCurrVertexDefault ? ngMem.skinnedCurrVertexCapBytes : 0u) +
            (ngMem.skinnedPrevPosDefault ? ngMem.skinnedPrevPosCapBytes : 0u);
        const U32 riggedGpuCount =
            (ngMem.riggedBindVertexDefault ? 1u : 0u) +
            (ngMem.riggedIndexDefault ? 1u : 0u) +
            (ngMem.skinnedCurrVertexDefault ? 1u : 0u) +
            (ngMem.skinnedPrevPosDefault ? 1u : 0u);
        const U64 staticVbBytes = st.directPresentStaticVertexDefault ? static_cast<U64>(st.directPresentStaticVertexCapBytes) : 0u;
        const U64 staticIbBytes = st.directPresentStaticIndexDefault ? static_cast<U64>(st.directPresentStaticIndexCapBytes) : 0u;
        const U64 staticPosVbBytes = ngMem.directPresentStaticPosVertexDefault
            ? static_cast<U64>(ngMem.directPresentStaticPosVertexCapBytes)
            : 0u;
        const U32 staticGpuCount =
            (st.directPresentStaticVertexDefault ? 1u : 0u) +
            (st.directPresentStaticIndexDefault ? 1u : 0u) +
            (ngMem.directPresentStaticPosVertexDefault ? 1u : 0u) +
            riggedGpuCount;
        mem.meshGpuStaticArenaCapBytes = staticVbBytes + staticIbBytes + staticPosVbBytes + riggedGpuCapBytes;
        mem.meshGpuStaticArenaUsedBytes =
            static_cast<U64>(st.staticArenaGpuUploadedVerts) * sizeof(D3D12NativeSceneVertex) +
            static_cast<U64>(st.staticArenaGpuUploadedIndices) * sizeof(U32) +
            static_cast<U64>(ngMem.gpuUploadedBindVerts) * firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes() +
            static_cast<U64>(ngMem.gpuUploadedRiggedIndices) * sizeof(U32) +
            static_cast<U64>(ngMem.lastDispatchedSkinnedVerts) * (sizeof(D3D12NativeSceneVertex) + 16u);
        mem.peakMeshGpuStaticArenaCapBytes = std::max(mem.peakMeshGpuStaticArenaCapBytes, mem.meshGpuStaticArenaCapBytes);

        // 4. DynamicGeometryUploadRing
        U64 dynRingBytes = 0u;
        U64 dynRingVbBytes = 0u;
        U64 dynRingIbBytes = 0u;
        U64 dynRingSdBytes = 0u;
        U64 dynRingRdBytes = 0u;
        U64 dynRingSkBytes = 0u;
        U64 dynRingBcnBytes = 0u;
        U64 dynRingOthBytes = 0u;
        U32 dynRingCount = 0u;
        for (int i = 0; i < 3; ++i)
        {
            if (st.directPresentVertexUpload[i])
            {
                dynRingVbBytes += st.directPresentVertexUploadCapBytes[i];
                dynRingBytes += st.directPresentVertexUploadCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentPbrRoleUvUpload[i])
            {
                dynRingOthBytes += st.directPresentPbrRoleUvUploadCapBytes[i];
                dynRingBytes += st.directPresentPbrRoleUvUploadCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentSelectionUpload[i])
            {
                dynRingOthBytes += st.directPresentSelectionUploadCapBytes[i];
                dynRingBytes += st.directPresentSelectionUploadCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentIndexUpload[i])
            {
                dynRingIbBytes += st.directPresentIndexUploadCapBytes[i];
                dynRingBytes += st.directPresentIndexUploadCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentUiVertexUpload[i])
            {
                dynRingOthBytes += st.directPresentUiVertexUploadCapBytes[i];
                dynRingBytes += st.directPresentUiVertexUploadCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentStaticDeltaUpload[i])
            {
                dynRingSdBytes += st.directPresentStaticDeltaUploadCapBytes[i];
                dynRingBytes += st.directPresentStaticDeltaUploadCapBytes[i];
                ++dynRingCount;
            }
            if (ngMem.riggedDeltaUpload[i])
            {
                dynRingRdBytes += ngMem.riggedDeltaUploadCapBytes[i];
                dynRingBytes += ngMem.riggedDeltaUploadCapBytes[i];
                ++dynRingCount;
            }
            if (ngMem.skinFrameUpload[i])
            {
                dynRingSkBytes += ngMem.skinFrameUploadCapBytes[i];
                dynRingBytes += ngMem.skinFrameUploadCapBytes[i];
                ++dynRingCount;
            }
            if (ngMem.cullAabbUpload[i])
            {
                dynRingOthBytes += ngMem.cullAabbUploadCapBytes[i];
                dynRingBytes += ngMem.cullAabbUploadCapBytes[i];
                ++dynRingCount;
            }
            if (ngMem.bcnRawUploadRing[i])
            {
                dynRingBcnBytes += ngMem.bcnRawUploadCapBytes[i];
                dynRingBytes += ngMem.bcnRawUploadCapBytes[i];
                ++dynRingCount;
            }
            if (ngMem.bcnReadbackRing[i])
            {
                dynRingBcnBytes += ngMem.bcnReadbackCapBytes[i];
                dynRingBytes += ngMem.bcnReadbackCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentRegionWaterUpload[i])
            {
                dynRingOthBytes += st.directPresentRegionWaterUploadCapBytes[i];
                dynRingBytes += st.directPresentRegionWaterUploadCapBytes[i];
                ++dynRingCount;
            }
            if (st.directPresentDrawTexMatrixUpload[i])
            {
                dynRingOthBytes += st.directPresentDrawTexMatrixUploadCapBytes[i];
                dynRingBytes += st.directPresentDrawTexMatrixUploadCapBytes[i];
                ++dynRingCount;
            }
        }
        mem.meshUploadHeapBytes = dynRingBytes;
        mem.peakMeshUploadHeapBytes = std::max(mem.peakMeshUploadHeapBytes, dynRingBytes);
        mem.meshUploadBufferCount = dynRingCount;

        // 5. FrameConstantsUploadRing
        U64 cbRingBytes = 0u;
        U32 cbRingCount = 0u;
        for (int i = 0; i < 3; ++i)
        {
            if (st.directPresentFrameCbvUpload[i])
            {
                cbRingBytes += st.directPresentFrameCbvUploadCapBytes[i];
                ++cbRingCount;
            }
        }
        if (st.directPresentTimestampReadback)
        {
            cbRingBytes += 24u * sizeof(UINT64);
            ++cbRingCount;
        }
        mem.cbvUploadHeapBytes = cbRingBytes;

        // 6. RenderTargetsAndDepthGpu
        U64 rtDepthBytes = 0u;
        U32 rtDepthCount = 0u;
        if (st.directPresentTargetD3D12)
        {
            rtDepthBytes += static_cast<U64>(st.directPresentTargetWidth) * st.directPresentTargetHeight * 4u;
            ++rtDepthCount;
        }
        if (st.directPresentUiLayerD3D12)
        {
            rtDepthBytes += static_cast<U64>(st.directPresentTargetWidth) * st.directPresentTargetHeight * 4u;
            ++rtDepthCount;
        }
        if (st.directPresentCompositeD3D12)
        {
            rtDepthBytes += static_cast<U64>(st.directPresentTargetWidth) * st.directPresentTargetHeight * 4u;
            ++rtDepthCount;
        }
        // R89: bcnMipScratchDefault & bcnCompressedBlockDefault are accounted in gpuBcnPoolBytes
        // (D3D12_GpuBcnPool_MB) below so they are not double-counted in rtDepthBytes.
        // R114 (Punkt 6 / 5.4): World HDR and World Depth are allocated at render resolution (not
        // output resolution under DLSS), and DLSS upscaled HDR + UI depth + Water pre-alpha HDR +
        // SSGI history targets are accounted explicitly.
        const U32 worldRenderW = st.directPresentWorldRenderWidth
            ? st.directPresentWorldRenderWidth
            : st.directPresentTargetWidth;
        const U32 worldRenderH = st.directPresentWorldRenderHeight
            ? st.directPresentWorldRenderHeight
            : st.directPresentTargetHeight;
        if (st.directPresentWorldHdrD3D12)
        {
            rtDepthBytes += static_cast<U64>(worldRenderW) * worldRenderH * 8u;
            ++rtDepthCount;
        }
        if (st.directPresentWorldHdrUpscaledD3D12)
        {
            const U32 upW = st.directPresentWorldHdrUpscaledWidth
                ? st.directPresentWorldHdrUpscaledWidth
                : st.directPresentTargetWidth;
            const U32 upH = st.directPresentWorldHdrUpscaledHeight
                ? st.directPresentWorldHdrUpscaledHeight
                : st.directPresentTargetHeight;
            const U64 upBpp =
                (st.directPresentWorldHdrUpscaledD3D12->GetDesc().Format == DXGI_FORMAT_R16G16B16A16_FLOAT)
                ? 8ull
                : 4ull;
            rtDepthBytes += static_cast<U64>(upW) * upH * upBpp;
            ++rtDepthCount;
        }
        if (st.directPresentDepthD3D12)
        {
            rtDepthBytes += static_cast<U64>(worldRenderW) * worldRenderH * 4u;
            ++rtDepthCount;
        }
        if (st.directPresentUiDepthD3D12 && st.directPresentUiDepthD3D12 != st.directPresentDepthD3D12)
        {
            const U32 uiDepthW = st.directPresentUiDepthWidth
                ? st.directPresentUiDepthWidth
                : st.directPresentTargetWidth;
            const U32 uiDepthH = st.directPresentUiDepthHeight
                ? st.directPresentUiDepthHeight
                : st.directPresentTargetHeight;
            rtDepthBytes += static_cast<U64>(uiDepthW) * uiDepthH * 4u;
            ++rtDepthCount;
        }
        if (ngMem.waterPreAlphaHdrD3D12 && ngMem.waterTargetsWidth > 0u && ngMem.waterTargetsHeight > 0u)
        {
            const U64 waterBpp = (ngMem.waterPreAlphaFormat == DXGI_FORMAT_R16G16B16A16_FLOAT) ? 8ull : 4ull;
            rtDepthBytes += static_cast<U64>(ngMem.waterTargetsWidth) * ngMem.waterTargetsHeight * waterBpp;
            ++rtDepthCount;
        }
        if (ngMem.ssgiWidth > 0u && ngMem.ssgiHeight > 0u)
        {
            for (ID3D12Resource* ssgiRes : {
                     ngMem.ssgiHistoryD3D12[0],
                     ngMem.ssgiHistoryD3D12[1],
                     ngMem.ssgiPrevHdrD3D12})
            {
                if (ssgiRes)
                {
                    rtDepthBytes += static_cast<U64>(ngMem.ssgiWidth) * ngMem.ssgiHeight * 8u;
                    ++rtDepthCount;
                }
            }
        }
        if (st.waterOpaqueShoreDepthD3D12)
        {
            rtDepthBytes += static_cast<U64>(st.waterOpaqueShoreDepthWidth) * st.waterOpaqueShoreDepthHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.directPresentVelocityD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.targetsWidth) * ngMem.targetsHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.directPresentThinGBufferD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.targetsWidth) * ngMem.targetsHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.directPresentPrimaryAlbedoD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.targetsWidth) * ngMem.targetsHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.directPresentHiZPyramidD3D12)
        {
            rtDepthBytes += (static_cast<U64>(ngMem.targetsWidth) * ngMem.targetsHeight * 4u * 4u) / 3u;
            ++rtDepthCount;
        }
        if (ngMem.directPresentHiZPredicationDefault)
        {
            rtDepthBytes += static_cast<U64>(ngMem.predicationCapDraws) * sizeof(U64);
            ++rtDepthCount;
        }
        if (ngMem.directPresentPreAlphaHdrD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.dlssReactiveTargetsWidth) * ngMem.dlssReactiveTargetsHeight * 8u;
            ++rtDepthCount;
        }
        if (ngMem.directPresentDlssReactiveMaskD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.dlssReactiveTargetsWidth) * ngMem.dlssReactiveTargetsHeight;
            ++rtDepthCount;
        }
        if (ngMem.directPresentDlssTransparencyHintD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.dlssReactiveTargetsWidth) * ngMem.dlssReactiveTargetsHeight;
            ++rtDepthCount;
        }
        for (ID3D12Resource* rrRes : {ngMem.rrDiffuseAlbedoD3D12, ngMem.rrSpecularAlbedoD3D12, ngMem.rrNormalRoughnessD3D12})
        {
            if (rrRes)
            {
                rtDepthBytes += static_cast<U64>(ngMem.rrGuideTargetsWidth) * ngMem.rrGuideTargetsHeight * 8u;
                ++rtDepthCount;
            }
        }
        if (ngMem.rrHitDistanceD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.rrGuideTargetsWidth) * ngMem.rrGuideTargetsHeight * 2u;
            ++rtDepthCount;
        }
        if (ngMem.vrsShadingRateD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.vrsSriWidth) * ngMem.vrsSriHeight;
            ++rtDepthCount;
        }
        if (ngMem.vrsPrevLumaD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.vrsTargetsWidth) * ngMem.vrsTargetsHeight;
            ++rtDepthCount;
        }
        for (ID3D12Resource* taaRes : ngMem.nativeTaaHistoryD3D12)
        {
            if (taaRes)
            {
                rtDepthBytes += static_cast<U64>(ngMem.nativeTaaWidth) * ngMem.nativeTaaHeight * 8u;
                ++rtDepthCount;
            }
        }
        for (ID3D12Resource* dnRes : {
                 ngMem.dxrDenoiseHistoryD3D12[0],
                 ngMem.dxrDenoiseHistoryD3D12[1],
                 ngMem.dxrSpecFastHistD3D12[0],
                 ngMem.dxrSpecFastHistD3D12[1],
                 ngMem.dxrDiffHistoryD3D12[0],
                 ngMem.dxrDiffHistoryD3D12[1],
                 ngMem.dxrDiffFastHistD3D12[0],
                 ngMem.dxrDiffFastHistD3D12[1],
                 ngMem.dxrDiffOutScratch_D3D12,
                 ngMem.dxrDenoiseScratchA_D3D12,
                 ngMem.dxrDenoiseScratchB_D3D12})
        {
            if (dnRes)
            {
                rtDepthBytes += static_cast<U64>(ngMem.dxrDenoiseWidth) * ngMem.dxrDenoiseHeight * 8u;
                ++rtDepthCount;
            }
        }
        for (ID3D12Resource* dn4Res : {
                 ngMem.dxrDenoiseLinDepthD3D12[0],
                 ngMem.dxrDenoiseLinDepthD3D12[1],
                 ngMem.dxrSpecMomentsD3D12[0],
                 ngMem.dxrSpecMomentsD3D12[1],
                 ngMem.dxrDiffMomentsD3D12[0],
                 ngMem.dxrDiffMomentsD3D12[1],
                 ngMem.dxrDenoiseVarScratchD3D12[0],
                 ngMem.dxrDenoiseVarScratchD3D12[1]})
        {
            if (dn4Res)
            {
                rtDepthBytes += static_cast<U64>(ngMem.dxrDenoiseWidth) * ngMem.dxrDenoiseHeight * 4u;
                ++rtDepthCount;
            }
        }
        for (ID3D12Resource* tcRes : ngMem.dxrDenoiseTileClassD3D12)
        {
            if (tcRes)
            {
                rtDepthBytes += static_cast<U64>(ngMem.dxrDenoiseTileGridW) * ngMem.dxrDenoiseTileGridH;
                ++rtDepthCount;
            }
        }
        if (ngMem.dxrDenoiseTileListsD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.dxrDenoiseTileGridW) * ngMem.dxrDenoiseTileGridH * 12u * 4u;
            ++rtDepthCount;
        }
        if (ngMem.dxrDenoiseIndirectArgsD3D12)
        {
            rtDepthBytes += 256u;
            ++rtDepthCount;
        }
        for (ID3D12Resource* dnRestirRes : {
                 ngMem.dxrRestirHistoryD3D12[0],
                 ngMem.dxrRestirHistoryD3D12[1],
                 ngMem.dxrRestirFastHistD3D12[0],
                 ngMem.dxrRestirFastHistD3D12[1],
                 ngMem.dxrRestirOutScratch_D3D12})
        {
            if (dnRestirRes)
            {
                rtDepthBytes += static_cast<U64>(ngMem.dxrRestirDenoiseWidth) * ngMem.dxrRestirDenoiseHeight * 8u;
                ++rtDepthCount;
            }
        }
        for (ID3D12Resource* dnRestir4Res : {
                 ngMem.dxrRestirMomentsD3D12[0],
                 ngMem.dxrRestirMomentsD3D12[1]})
        {
            if (dnRestir4Res)
            {
                rtDepthBytes += static_cast<U64>(ngMem.dxrRestirDenoiseWidth) * ngMem.dxrRestirDenoiseHeight * 4u;
                ++rtDepthCount;
            }
        }
        const U64 trackedShadowDim = std::max<U32>(512u, st.directPresentShadowMapDim);
        if (st.directPresentShadowDepthD3D12)
        {
            // Round 42: account for all cascades (DepthOrArraySize, e.g. 4 = 64 MiB at 2048).
            const D3D12_RESOURCE_DESC shDesc = st.directPresentShadowDepthD3D12->GetDesc();
            const U64 shSlices = std::max<U64>(1u, static_cast<U64>(shDesc.DepthOrArraySize));
            rtDepthBytes += trackedShadowDim * trackedShadowDim * shSlices * 4u;
            ++rtDepthCount;
        }
        if (sStaticShadowCache.directPresentStaticShadowCacheD3D12)
        {
            rtDepthBytes += trackedShadowDim * trackedShadowDim *
                            kDirectNativeCsmStaticCacheCascadeCount * 4u;
            ++rtDepthCount;
        }
        if (sStaticProjectorShadowCache.cacheDepthD3D12)
        {
            rtDepthBytes += static_cast<U64>(kDirectNativeProjectorShadowMapDim) * kDirectNativeProjectorShadowMapDim *
                            kDirectNativeProjectorShadowSlotCount * 4u;
            ++rtDepthCount;
        }
        // R89: Account for R83-R86 persistent GPU targets (screen shadow mask, VolFog temporal history,
        // live projector shadow map, planar mirror, and 16-probe TextureCubeArrays).
        if (ngMem.projectorShadowDepthD3D12)
        {
            rtDepthBytes += static_cast<U64>(kDirectNativeProjectorShadowMapDim) * kDirectNativeProjectorShadowMapDim *
                            kDirectNativeProjectorShadowSlotCount * 4u;
            ++rtDepthCount;
        }
        if (ngMem.screenShadowMaskTex && ngMem.screenShadowMaskW > 0u && ngMem.screenShadowMaskH > 0u)
        {
            rtDepthBytes += static_cast<U64>(ngMem.screenShadowMaskW) * ngMem.screenShadowMaskH;
            ++rtDepthCount;
        }
        for (ID3D12Resource* ssLinD : ngMem.screenShadowLinDepthTex)
        {
            if (ssLinD && ngMem.screenShadowMaskW > 0u && ngMem.screenShadowMaskH > 0u)
            {
                rtDepthBytes += static_cast<U64>(ngMem.screenShadowMaskW) * ngMem.screenShadowMaskH * 4u;
                ++rtDepthCount;
            }
        }
        for (ID3D12Resource* ssrHist : ngMem.ssrHistoryD3D12)
        {
            if (ssrHist && ngMem.ssrWidth > 0u && ngMem.ssrHeight > 0u)
            {
                rtDepthBytes += static_cast<U64>(ngMem.ssrWidth) * ngMem.ssrHeight * 8u;
                ++rtDepthCount;
            }
        }
        if (ngMem.ssrMinHiZD3D12 && ngMem.ssrMinHiZWidth > 0u && ngMem.ssrMinHiZHeight > 0u)
        {
            rtDepthBytes += (static_cast<U64>(ngMem.ssrMinHiZWidth) * ngMem.ssrMinHiZHeight * 4u * 4u) / 3u;
            ++rtDepthCount;
        }
        const U64 vfDepthSlices = static_cast<U64>(std::max<U32>(1u, ngMem.volFogDepth));
        for (ID3D12Resource* vfHist : ngMem.volFogHistoryD3D12)
        {
            if (vfHist && ngMem.volFogWidth > 0u && ngMem.volFogHeight > 0u)
            {
                rtDepthBytes += static_cast<U64>(ngMem.volFogWidth) * ngMem.volFogHeight * vfDepthSlices * 8u;
                ++rtDepthCount;
            }
        }
        if (ngMem.volFogFroxelIntegratedD3D12 && ngMem.volFogWidth > 0u && ngMem.volFogHeight > 0u)
        {
            rtDepthBytes += static_cast<U64>(ngMem.volFogWidth) * ngMem.volFogHeight * vfDepthSlices * 8u;
            ++rtDepthCount;
        }
        if (ngMem.planarMirrorHdrD3D12 && ngMem.planarMirrorWidth > 0u && ngMem.planarMirrorHeight > 0u)
        {
            rtDepthBytes += static_cast<U64>(ngMem.planarMirrorWidth) * ngMem.planarMirrorHeight * 8u;
            ++rtDepthCount;
        }
        if (ngMem.planarMirrorDepthD3D12 && ngMem.planarMirrorWidth > 0u && ngMem.planarMirrorHeight > 0u)
        {
            rtDepthBytes += static_cast<U64>(ngMem.planarMirrorWidth) * ngMem.planarMirrorHeight * 4u;
            ++rtDepthCount;
        }
        U64 localProbeArrayBytes = 0u;
        auto addCubeArrayBytes = [&](ID3D12Resource* res, U32 dim, U32 mips, DXGI_FORMAT fmt) noexcept {
            if (!res || dim == 0u) return;
            const U32 safeMips = std::max<U32>(1u, mips);
            const U64 bpp = (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) ? 8ull : 4ull;
            const U64 faces = static_cast<U64>(kDirectNativeMaxLocalProbeCubes) * 6ull;
            U64 faceBytes = 0u;
            U32 d = dim;
            for (U32 m = 0u; m < safeMips; ++m)
            {
                faceBytes += static_cast<U64>(d) * static_cast<U64>(d) * bpp;
                d = std::max<U32>(1u, d >> 1u);
            }
            localProbeArrayBytes += faceBytes * faces;
            ++rtDepthCount;
        };
        addCubeArrayBytes(
            ngMem.multiProbeRadCubeArrayD3D12, ngMem.multiProbeRadArrayDim,
            ngMem.multiProbeRadArrayMips, ngMem.multiProbeRadArrayFmt);
        addCubeArrayBytes(
            ngMem.multiProbeIrrCubeArrayD3D12, ngMem.multiProbeIrrArrayDim,
            ngMem.multiProbeIrrArrayMips, ngMem.multiProbeIrrArrayFmt);
        rtDepthBytes += localProbeArrayBytes;
        const U32 impSlices = (ngMem.impostorAtlasAllocatedSlices > 0u)
            ? ngMem.impostorAtlasAllocatedSlices
            : kFiredodoAvatarImpostorAtlasSlices;
        if (ngMem.impostorAlbedoAtlasD3D12)
        {
            rtDepthBytes += static_cast<U64>(kFiredodoAvatarImpostorAtlasWidth) * kFiredodoAvatarImpostorAtlasHeight *
                            static_cast<U64>(impSlices) * 4u;
            ++rtDepthCount;
        }
        if (ngMem.impostorNormalAtlasD3D12)
        {
            rtDepthBytes += static_cast<U64>(kFiredodoAvatarImpostorAtlasWidth) * kFiredodoAvatarImpostorAtlasHeight *
                            static_cast<U64>(impSlices) * 4u;
            ++rtDepthCount;
        }
        if (ngMem.impostorBakeScratchAlbedoD3D12)
        {
            rtDepthBytes += static_cast<U64>(kFiredodoAvatarImpostorTileWidth) * kFiredodoAvatarImpostorTileHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.impostorBakeScratchNormalD3D12)
        {
            rtDepthBytes += static_cast<U64>(kFiredodoAvatarImpostorTileWidth) * kFiredodoAvatarImpostorTileHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.impostorBakeDepthD3D12)
        {
            rtDepthBytes += static_cast<U64>(kFiredodoAvatarImpostorTileWidth) * kFiredodoAvatarImpostorTileHeight * 4u;
            ++rtDepthCount;
        }
        if (ngMem.ppllHeadTexD3D12)
        {
            rtDepthBytes += static_cast<U64>(ngMem.ppllTargetsWidth) * static_cast<U64>(ngMem.ppllTargetsHeight) * 4ull;
            ++rtDepthCount;
        }
        if (ngMem.ppllNodesBufD3D12 && ngMem.ppllMaxNodes > 0u)
        {
            rtDepthBytes += (static_cast<U64>(ngMem.ppllMaxNodes) + 1ull) * 16ull;
            ++rtDepthCount;
        }
        rtDepthBytes += uiMem.rttGpuPhysicalBytes;
        rtDepthCount += uiMem.rttGpuCount;
        mem.renderTargetAndDepthBytes = rtDepthBytes;
        mem.peakRenderTargetAndDepthBytes = std::max(mem.peakRenderTargetAndDepthBytes, rtDepthBytes);
        mem.renderTargetCount = rtDepthCount;

        // 7. DescriptorAndQueryHeaps & PipelineAndShaderCache
        U32 psoCount = 0u;
        if (st.directPresentShadowPso) ++psoCount;
        if (st.directPresentShadowAlphaMaskPso) ++psoCount;
        if (st.directPresentSkyPso) ++psoCount;
        if (st.directPresentLitMeshPso) ++psoCount;
        for (auto* sp : ngMem.litOpaqueZeroWritePso) if (sp) ++psoCount;
        if (ngMem.skinCsPso) ++psoCount;
        if (ngMem.prepassOpaquePso) ++psoCount;
        if (ngMem.prepassMaskPso) ++psoCount;
        if (ngMem.hiZMip0CsPso) ++psoCount;
        if (ngMem.hiZDownCsPso) ++psoCount;
        if (ngMem.hiZCullCsPso) ++psoCount;
        if (ngMem.dlssReactiveCsPso) ++psoCount;
        if (ngMem.vrsBuildSriPso) ++psoCount;
        if (ngMem.vrsDownsampleLumaPso) ++psoCount;
        if (ngMem.nativeTaaResolvePso) ++psoCount;
        if (ngMem.impostorBakePso) ++psoCount;
        if (ngMem.impostorBakeSoftAlphaPso) ++psoCount;
        if (ngMem.impostorBillboardShadowPso) ++psoCount;
        if (ngMem.impostorBillboardPrepassPso) ++psoCount;
        if (ngMem.impostorBillboardLitZeroWritePso) ++psoCount;
        if (ngMem.impostorBillboardLitDepthWritePso) ++psoCount;
        if (st.directPresentSelectionOutlinePso) ++psoCount;
        if (st.directPresentFaceSelectionPso) ++psoCount;
        if (st.directPresentAlphaMaskPso) ++psoCount;
        if (st.directPresentAlphaDepthPrepassPso) ++psoCount;
        if (st.directPresentRiggedPbrGeometricAlphaPso) ++psoCount;
        if (st.directPresentRiggedAlphaCorePso) ++psoCount;
        if (st.directPresentRiggedAlphaFringePso) ++psoCount;
        if (st.directPresentAlphaPso) ++psoCount;
        if (st.directPresentPreWaterAlphaDepthPso) ++psoCount;
        if (st.bindlessPreWaterAlphaDepthPso) ++psoCount;
        if (st.directPresentPbrGeometricAlphaPso) ++psoCount;
        if (st.directPresentPbrAlphaBackCullPso) ++psoCount;
        if (st.directPresentWaterPso) ++psoCount;
        if (st.directPresentUiBatchPso) ++psoCount;
        mem.psoCount = psoCount;
        mem.rootSigCount = st.directPresentRootSig ? 1u : 0u;
        mem.liveDescriptorsCount = kDirectNativeWorldTexBaseSlot + worldTexGpuCount;

        // 8. SceneCpuVectorsAndCaches
        const U64 sceneVbCpu = static_cast<U64>(st.sceneVertices.capacity()) * sizeof(D3D12NativeSceneVertex) +
            static_cast<U64>(st.impostorBakeVertices.capacity()) * sizeof(D3D12NativeSceneVertex) +
            static_cast<U64>(st.selectionOutlineVertices.capacity()) * sizeof(FiredodoD3D12SelectionVertex);
        const U64 sceneIbCpu = static_cast<U64>(st.sceneIndices.capacity()) * sizeof(U32) +
            static_cast<U64>(st.impostorBakeIndices.capacity()) * sizeof(U32);
        const U64 sceneDrawCpu = static_cast<U64>(st.sceneDraws.capacity()) * sizeof(D3D12NativeMeshDrawItem) +
            static_cast<U64>(st.impostorBakeDraws.capacity()) * sizeof(D3D12NativeMeshDrawItem) +
            static_cast<U64>(st.impostorBakeJobs.capacity()) * sizeof(FiredodoAvatarImpostorBakeJob) +
            static_cast<U64>(st.impostorBillboards.capacity()) * sizeof(FiredodoAvatarImpostorBillboardItem) +
            static_cast<U64>(st.scenePbrRoleUvPairs.capacity()) * sizeof(PbrRoleUvPair);
        const U64 pickCpu = static_cast<U64>(st.pickableObjects.capacity()) * sizeof(D3D12PickableObjectRecord);
        const U64 deltaVbCpu = static_cast<U64>(st.staticArenaDeltaVertices.capacity()) * sizeof(D3D12NativeSceneVertex);
        const U64 deltaIbCpu = static_cast<U64>(st.staticArenaDeltaIndices.capacity()) * sizeof(U32);
        const U64 sliceCacheBytes = st.liveSliceCacheBytesAtomic.load(std::memory_order_relaxed);
        const U32 sliceCacheCount = st.liveSliceCacheCountAtomic.load(std::memory_order_relaxed);
        const U64 riggedCacheBytes = st.liveRiggedCacheBytesAtomic.load(std::memory_order_relaxed);
        const U32 riggedCacheCount = st.liveRiggedCacheCountAtomic.load(std::memory_order_relaxed);
        mem.meshCpuSliceCacheBytes = sliceCacheBytes;
        mem.peakMeshCpuSliceCacheBytes = std::max(mem.peakMeshCpuSliceCacheBytes, sliceCacheBytes);
        mem.meshCpuSliceCount = sliceCacheCount;
        mem.meshCpuRiggedCacheBytes = riggedCacheBytes;
        mem.meshCpuRiggedSliceCount = riggedCacheCount;
        mem.meshCpuDynamicBytes = sceneVbCpu + sceneIbCpu + sceneDrawCpu + pickCpu + deltaVbCpu + deltaIbCpu;
        mem.peakMeshCpuDynamicBytes = std::max(mem.peakMeshCpuDynamicBytes, mem.meshCpuDynamicBytes);
        const U64 totalSceneCpu = mem.meshCpuDynamicBytes + sliceCacheBytes + riggedCacheBytes;

        // 9. DeferredReleaseQueue
        U64 defBytes = 0u;
        U64 deferredNonSlabVramBytes = 0u;
        U32 defCount = 0u;
        U64 worldGpuDeferredAllocationBytes = 0u;
        U32 worldGpuDeferredAllocationUnknownCount = 0u;
        for (const auto& entry : st.deferredReleaseQueue)
        {
            if (entry.resource)
            {
                defBytes += entry.estimatedBytes;
                ++defCount;
                if (entry.worldTextureAllocationBytes == UINT64_MAX)
                {
                    ++worldGpuDeferredAllocationUnknownCount;
                }
                else if (entry.worldTextureAllocationBytes > 0u)
                {
                    worldGpuDeferredAllocationBytes += entry.worldTextureAllocationBytes;
                }
                else
                {
                    // Non-slab deferred GPU allocations (retired buffers, targets, atlases, heaps)
                    // are not covered by slabStats.worldBackedDxgiBytes; count separately.
                    deferredNonSlabVramBytes += entry.estimatedBytes;
                }
            }
        }
        const U64 bridgeDeferredBytes = firedodoQueryBridgeDeferredReleaseBytes();
        defBytes += bridgeDeferredBytes;
        deferredNonSlabVramBytes += bridgeDeferredBytes;
        mem.deferredReleaseCount = defCount;
        mem.peakDeferredReleaseCount = std::max(mem.peakDeferredReleaseCount, defCount);
        mem.deferredReleaseBytes = defBytes;
        mem.peakDeferredReleaseBytes = std::max(mem.peakDeferredReleaseBytes, defBytes);

        // 10. LegacyOpenGlAndCpuPools
        mem.openGlTextureBytes = static_cast<U64>(LLImageGL::getTextureBytesAllocated());
        mem.openGlVboAllocatedBytes = static_cast<U64>(LLVertexBuffer::getBytesAllocated());
        mem.openGlRawImageBytes = static_cast<U64>(std::max<S32>(0, LLImageFormatted::sGlobalFormattedMemory));

        mem.liveD3D12ResourcesCount =
            worldTexGpuCount + worldTexUpCount + staticGpuCount + dynRingCount + cbRingCount + rtDepthCount + defCount;
        mem.peakLiveD3D12ResourcesCount = std::max(mem.peakLiveD3D12ResourcesCount, mem.liveD3D12ResourcesCount);

        if (forceLog)
        {
            const U64 rawAttachedBytes = LLImageRaw::getAttachedDataBytes();
            const U64 rawAttachedPeakBytes = std::max(rawAttachedBytes, LLImageRaw::getPeakAttachedDataBytes());
            const U32 selectionSlot = st.selectionFaceOverlay.textureSlot;
            const U32 selectionSlotIndex = firedodoWorldTexSrvSlotToPoolIdx(selectionSlot);
            U32 selectionTextureExtent = 0u;
            if (selectionSlotIndex < kDirectNativeWorldTexSlotCount)
            {
                WorldTexRegistryLockGuard regLock(st);
                if (st.directPresentWorldTexKey[selectionSlotIndex] == st.selectionFaceOverlay.textureKey)
                {
                    selectionTextureExtent = st.directPresentWorldTexSubmittedExtent[selectionSlotIndex];
                }
            }
            const bool pbrGeomAlphaActive =
                (ngMem.bindlessPbrGeometricAlphaPso != nullptr || st.directPresentPbrGeometricAlphaPso != nullptr);
            const bool pbrAlphaSidednessActive =
                (ngMem.bindlessPbrAlphaBackCullPso != nullptr || st.directPresentPbrAlphaBackCullPso != nullptr);
            const bool riggedAlphaTwoPassActive =
                ((ngMem.bindlessRiggedAlphaCorePso != nullptr && ngMem.bindlessRiggedAlphaFringePso != nullptr) ||
                 (st.directPresentRiggedAlphaCorePso != nullptr && st.directPresentRiggedAlphaFringePso != nullptr));
            const bool riggedPbrGeomAlphaActive =
                (ngMem.bindlessRiggedPbrGeometricAlphaPso != nullptr ||
                 st.directPresentRiggedPbrGeometricAlphaPso != nullptr);
            const auto factoryBreakdown = firedodo_d3d12_buffer_factory::queryHeldBreakdown();
            const U64 transientPoolBytes =
                ngMem.directTransientPool.totalAllocatedBytes() +
                ngMem.epilogueComputeTransientPool.totalAllocatedBytes();
            const U64 gpuBcnPoolBytes =
                (ngMem.bcnMipScratchDefault ? static_cast<U64>(ngMem.bcnMipScratchCapBytes) : 0u) +
                (ngMem.bcnCompressedBlockDefault ? static_cast<U64>(ngMem.bcnCompressedBlockCapBytes) : 0u);
            const U64 sceneDefaultBufBytes =
                (ngMem.gpuSceneDrawPacketsDefault
                    ? (static_cast<U64>(ngMem.gpuSceneDrawPacketsCapSlots) * sizeof(FiredodoGpuDrawPacket)) : 0u) +
                (ngMem.gpuSceneCullBoundsDefault
                    ? (static_cast<U64>(ngMem.gpuSceneCullBoundsCapSlots) * sizeof(FiredodoGpuCullBounds)) : 0u) +
                (ngMem.gpuSceneLodTableDefault
                    ? (static_cast<U64>(ngMem.gpuSceneLodTableCapSlots) * sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry)) : 0u) +
                (ngMem.gpuDrawPacketDefault ? static_cast<U64>(ngMem.gpuDrawPacketDefaultCapBytes) : 0u) +
                (ngMem.gpuCullBoundsDefault ? static_cast<U64>(ngMem.gpuCullBoundsDefaultCapBytes) : 0u) +
                (ngMem.indirectVisFlagsDefault[0] ? (static_cast<U64>(ngMem.indirectVisFlagsCapDraws) * 4ull) : 0u) +
                (ngMem.indirectVisFlagsDefault[1] ? (static_cast<U64>(ngMem.indirectVisFlagsCapDraws) * 4ull) : 0u) +
                (ngMem.indirectGroupCountsDefault ? (static_cast<U64>(ngMem.indirectGroupCapGroups) * 96ull) : 0u) +
                (ngMem.indirectGroupOffsetsDefault ? (static_cast<U64>(ngMem.indirectGroupCapGroups) * 96ull) : 0u) +
                (ngMem.indirectArgsDefault
                    ? (27ull * static_cast<U64>(ngMem.indirectArgsMaxDrawsPerBucket) * sizeof(FiredodoGpuIndirectDrawCmd)) : 0u);
            const U64 dxrGpuVramBytes = firedodoQueryDxrGpuVramBytes();
            const U64 ngxDlssVramBytes = firedodoQueryNgxDlssGpuVramBytes();
            const U64 swapChainVramBytes = firedodoQuerySwapChainGpuVramBytes();
            const U64 accountedVramBytes =
                std::max(st.residentWorldTexGpuBytes, slabStats.worldBackedDxgiBytes) +
                mem.meshGpuStaticArenaCapBytes +
                rtDepthBytes +
                swapChainVramBytes +
                ngxDlssVramBytes +
                deferredNonSlabVramBytes +
                uiMem.texGpuPhysicalBytes +
                factoryBreakdown.readyBytes +
                factoryBreakdown.spareBytes +
                transientPoolBytes +
                gpuBcnPoolBytes +
                sceneDefaultBufBytes +
                dxrGpuVramBytes;
            const U64 unaccountedVramBytes =
                (mem.dxgiLocalUsageBytes > accountedVramBytes)
                    ? (mem.dxgiLocalUsageBytes - accountedVramBytes)
                    : 0u;
            constexpr double kToMB = 1.0 / (1024.0 * 1024.0);
            LL_INFOS("Firedodo")
                << "[D3D12MemoryTelemetry] reason=" << (reason ? reason : "periodic")
                << " pbrGeometricAlphaEnabled=" << pbrGeomAlphaActive
                << " pbrGeometricAlphaDraws=" << sPbrGeometricAlphaDraws
                << " legacyAlphaNearGeometryEnabled=" << legacyAlphaNearGeometryEnabled()
                << " legacyAlphaNearGeometryDraws=" << sLegacyAlphaNearGeometryDraws
                << " nativeMainReverseZ=" << ((ngMem.bindlessLitOpaqueZeroWritePso[0] != nullptr || st.directPresentLitMeshPso != nullptr) && nativeMainReverseZTrialEnabled())
                << " pbrAlphaSidednessEnabled=" << pbrAlphaSidednessActive
                << " pbrAlphaSidednessDraws=" << sPbrAlphaSidednessDraws
                << " pbrEmissiveRgbEnabled=" << pbrEmissiveRgbTrialEnabled()
                << " pbrEmissiveRgbDraws=" << sPbrEmissiveRgbDraws
                << " pbrCapturedIblEnabled=" << pbrCapturedIblTrialEnabled()
                << " pbrCapturedIblEligibleDraws=" << sPbrCapturedIblEligibleDraws
                << " pbrAuthoredMaskEnabled=" << pbrAuthoredMaskTrialEnabled()
                << " pbrAuthoredMaskDraws=" << sPbrAuthoredMaskDraws
                << " pbrRoleUvEnabled=" << pbrRoleUvTrialEnabled()
                << " pbrRoleUvDraws=" << sPbrRoleUvDraws
                << " alphaGroupOrderEnabled=" << alphaGroupOrderTrialEnabled()
                << " alphaGroupOrderDraws=" << sAlphaGroupOrderDraws
                << " alphaGroupOrderMovedDraws=" << sAlphaGroupOrderMovedDraws
                << " pbrOpaqueMapOrderEnabled=" << pbrOpaqueMapOrderEnabled()
                << " pbrOpaqueMapOrderDraws=" << sPbrOpaqueMapOrderDraws
                << " pbrOpaqueMapOrderMovedDraws=" << sPbrOpaqueMapOrderMovedDraws
                << " bc3AlphaEndpointsEnabled=" << worldBc3AlphaEndpointsTrialEnabled()
                << " riggedAlphaTwoPassEnabled=" << riggedAlphaTwoPassActive
                << " riggedAlphaTwoPassDraws=" << sRiggedAlphaTwoPassDraws
                << " riggedAlphaWboitEnabled=" << (riggedAlphaWboitEnabled() && ngMem.bindlessWboitPso != nullptr)
                << " riggedAlphaWboitDraws=" << sRiggedAlphaWboitDraws
                << " exactRiggedOitEnabled=" << (exactRiggedOitEnabled() && ngMem.bindlessRiggedPpllPso != nullptr)
                << " riggedAlphaPpllDraws=" << sRiggedAlphaPpllDraws
                << " riggedAlphaOrderedEnabled=" << (riggedAlphaOrderedTrialEnabled() || riggedAlphaTwoPassActive)
                << " riggedAlphaOrderedDraws=" << sRiggedAlphaOrderedDraws
                << " riggedPbrGeometricAlphaEnabled=" << riggedPbrGeomAlphaActive
                << " riggedPbrGeometricAlphaDraws=" << sRiggedPbrGeometricAlphaDraws
                << " frame=" << st.directPresentFrameSerial
                << " scenePacketExpectedSlots=" << st.sceneTextureKeyPacket.expectedSlotCount
                << " scenePacketConflictSlots=" << st.sceneTextureKeyPacket.conflictSlotCount
                << " frameKeyRejectChecks=" << st.lastFramePerfStats.textureKeyRejectChecks
                << " PrivateCommitMB=" << (static_cast<double>(mem.processPrivateCommitBytes) * kToMB)
                << " (peak=" << (static_cast<double>(mem.peakProcessPrivateCommitBytes) * kToMB) << ")"
                << " WorkingSetMB=" << (static_cast<double>(mem.processWorkingSetBytes) * kToMB)
                << " PeakWSMB=" << (static_cast<double>(mem.peakProcessWorkingSetBytes) * kToMB)
                << " DedicatedVRAM_MB=" << (static_cast<double>(mem.dxgiLocalUsageBytes) * kToMB)
                << "/" << (static_cast<double>(mem.dxgiLocalBudgetBytes) * kToMB)
                << " SharedGPU_MB=" << (static_cast<double>(mem.dxgiNonLocalUsageBytes) * kToMB)
                << "/" << (static_cast<double>(mem.dxgiNonLocalBudgetBytes) * kToMB)
                << " | D3D12_WorldTexGPU_MB=" << (static_cast<double>(worldTexGpuBytes) * kToMB)
                << " (" << worldTexGpuCount << " tex)"
                << " worldGpuResidentMB=" << (static_cast<double>(st.residentWorldTexGpuBytes) * kToMB)
                << " worldBackedDxgiMB=" << (static_cast<double>(std::max(st.residentWorldTexGpuBytes, slabStats.worldBackedDxgiBytes)) * kToMB)
                << " worldGpuBudgetTargetMB=" << (static_cast<double>(worldBudgetBytes) * kToMB)
                << " worldGpuSlotAllocationMiB=" << (static_cast<double>(worldGpuSlotAllocationBytes) * kToMB)
                << " worldGpuDeferredAllocationMiB=" << (static_cast<double>(worldGpuDeferredAllocationBytes) * kToMB)
                << " worldGpuSlotAllocationUnknownCount=" << worldGpuSlotAllocationUnknownCount
                << " worldGpuDeferredAllocationUnknownCount=" << worldGpuDeferredAllocationUnknownCount
                << " worldGpuDirtyCount=" << worldGpuDirtyCount
                << " worldGpuDirtyMB=" << (static_cast<double>(worldGpuDirtyBytes) * kToMB)
                << " worldGpuCleanAgeBlockedCount=" << worldGpuCleanAgeBlockedCount
                << " worldGpuCleanAgeBlockedMB=" << (static_cast<double>(worldGpuCleanAgeBlockedBytes) * kToMB)
                << " worldGpuCleanEligibleCount=" << worldGpuCleanEligibleCount
                << " worldGpuCleanEligibleMB=" << (static_cast<double>(worldGpuCleanEligibleBytes) * kToMB)
                << " worldGpuDrawReferencedSlots=" << worldGpuDrawReferencedSlots
                << " worldGpuSubmittedExtentSlots=" << worldGpuSubmittedExtentSlots
                << " worldGpuStagedWithoutSubmittedExtentSlots=" << worldGpuStagedWithoutSubmittedExtentSlots
                << " worldGpuStagedLargerExtentSlots=" << worldGpuStagedLargerExtentSlots
                << " worldGpuSubmittedExtentMismatchSlots=" << worldGpuSubmittedExtentMismatchSlots
                << " worldMipTrialEnabled=" << worldTextureMipTrialEnabled()
                << " worldMipTrialSubmitted=" << sWorldTextureMipTrialSubmitted
                << " worldMipCohortEnabled=" << worldTextureMipCohortEnabled()
                << " worldMipCohortNominated=" << sWorldTextureMipCohortNominated
                << " worldMipCohortLastNominationMiB=" << (static_cast<double>(sWorldTextureMipCohortLastNominationBytes) * kToMB)
                << " worldMipCohortSourceConfirmed=" << sWorldTextureMipCohortSourceConfirmed
                << " worldMipCohortTrimmed=" << sWorldTextureMipCohortTrimmed
                << " worldMipCohortRestored=" << sWorldTextureMipCohortRestored
                << " worldMipCohortLiveSlots=" << worldMipCohortLiveSlots
                << " worldMipCohortLiveSavedMiB=" << (static_cast<double>(worldMipCohortLiveSavedBytes) * kToMB)
                << " worldGpuDrawReferencedMB=" << (static_cast<double>(worldGpuDrawReferencedBytes) * kToMB)
                << " worldGpuDrawUnreferencedAgeBlockedMB=" << (static_cast<double>(worldGpuDrawUnreferencedAgeBlockedBytes) * kToMB)
                << " worldGpuDrawNormalOnlyRGBA8MB=" << (static_cast<double>(worldGpuDrawNormalOnlyRgba8Bytes) * kToMB)
                << " worldGpuDrawNormalMixedRGBA8MB=" << (static_cast<double>(worldGpuDrawNormalMixedRgba8Bytes) * kToMB)
                << " worldGpuBC1Count=" << worldGpuFormatCounts[0]
                << " worldGpuBC1MB=" << (static_cast<double>(worldGpuFormatBytes[0]) * kToMB)
                << " worldGpuBC3Count=" << worldGpuFormatCounts[1]
                << " worldGpuBC3MB=" << (static_cast<double>(worldGpuFormatBytes[1]) * kToMB)
                << " worldGpuBC7Count=" << worldGpuFormatCounts[5]
                << " worldGpuBC7MB=" << (static_cast<double>(worldGpuFormatBytes[5]) * kToMB)
                << " worldGpuRGBA8Count=" << worldGpuFormatCounts[2]
                << " worldGpuRGBA8MB=" << (static_cast<double>(worldGpuFormatBytes[2]) * kToMB)
                << " worldGpuOtherFormatCount=" << worldGpuFormatCounts[3]
                << " worldGpuOtherFormatMB=" << (static_cast<double>(worldGpuFormatBytes[3]) * kToMB)
                << " worldGpuBC5Count=" << worldGpuFormatCounts[4]
                << " worldGpuBC5MB=" << (static_cast<double>(worldGpuFormatBytes[4]) * kToMB)
                << " worldGpuBC5SavedMB=" << (static_cast<double>(worldGpuBc5SavedBytes) * kToMB)
                << " worldBc5TrialKeys=" << worldTexTrackedRoleCount()
                << " worldBc5FullChannelsRequired=" << sWorldBc5FullChannelsRequired
                << " worldBc5CanceledStagingBytes=" << sWorldBc5CanceledStagingBytes
                << " worldBc5SceneLimit=" << worldBc5TrialSceneLimit()
                << " worldBc5EarlyRawEnabled=" << firedodoWorldBc5TrialUsesEarlyRawRoles()
                << " worldBc5RawOnly=" << worldBc5TrialRawOnly()
                << " worldBc5EarlyRawKeys=" << sWorldBc5EarlyRawKeys
                << " worldGpuFormatTrackedMatch=" <<
                    ((worldGpuFormatCounts[0] + worldGpuFormatCounts[1] + worldGpuFormatCounts[2] + worldGpuFormatCounts[3] + worldGpuFormatCounts[4] + worldGpuFormatCounts[5] == st.residentWorldTexGpuCount) &&
                     (worldGpuSlotAllocationBytes == st.residentWorldTexGpuBytes))
                << " worldGpuFormatEstimatedCount=" << worldGpuFormatEstimatedCount
                << " worldTexSizeHistCnt=" << worldTexSizeHistCounts[0]
                << "/" << worldTexSizeHistCounts[1]
                << "/" << worldTexSizeHistCounts[2]
                << "/" << worldTexSizeHistCounts[3]
                << " worldTexSizeHistMB=" << (static_cast<double>(worldTexSizeHistBytes[0]) * kToMB)
                << "/" << (static_cast<double>(worldTexSizeHistBytes[1]) * kToMB)
                << "/" << (static_cast<double>(worldTexSizeHistBytes[2]) * kToMB)
                << "/" << (static_cast<double>(worldTexSizeHistBytes[3]) * kToMB)
                << " worldTexOwnerCnt=" << worldTexOwnerCounts[0]
                << "/" << worldTexOwnerCounts[1]
                << "/" << worldTexOwnerCounts[2]
                << "/" << worldTexOwnerCounts[3]
                << "/" << worldTexOwnerCounts[4]
                << " worldTexOwnerMB=" << (static_cast<double>(worldTexOwnerBytes[0]) * kToMB)
                << "/" << (static_cast<double>(worldTexOwnerBytes[1]) * kToMB)
                << "/" << (static_cast<double>(worldTexOwnerBytes[2]) * kToMB)
                << "/" << (static_cast<double>(worldTexOwnerBytes[3]) * kToMB)
                << "/" << (static_cast<double>(worldTexOwnerBytes[4]) * kToMB)
                << " worldTexOverGoalCnt=" << worldTexOverGoalCount
                << " worldTexOverGoalMB=" << (static_cast<double>(worldTexOverGoalBytes) * kToMB)
                << " worldTexOverGoalOwnerMB=" << (static_cast<double>(worldTexOverGoalOwnerBytes[0]) * kToMB)
                << "/" << (static_cast<double>(worldTexOverGoalOwnerBytes[1]) * kToMB)
                << "/" << (static_cast<double>(worldTexOverGoalOwnerBytes[2]) * kToMB)
                << "/" << (static_cast<double>(worldTexOverGoalOwnerBytes[3]) * kToMB)
                << "/" << (static_cast<double>(worldTexOverGoalOwnerBytes[4]) * kToMB)
                << " D3D12_TexSlabCount=" << slabStats.slabCount
                << " D3D12_TexSlabs_MB=" << (static_cast<double>(slabStats.totalSlabBytes) * kToMB)
                << " D3D12_TexSlabPlaced_MB=" << (static_cast<double>(slabStats.usedPlacedBytes) * kToMB)
                << " D3D12_TexSlabPlacedCount=" << slabStats.livePlacedCount
                << " D3D12_TexSlabSmallAlignCount=" << slabStats.smallAlignedCount
                << " worldSlabWarmHits=" << slabStats.worldSlabWarmHits
                << " worldSlabSyncCreates=" << slabStats.worldSlabSyncCreates
                << " worldSlabSyncMaxMs=" << slabStats.worldSlabSyncMaxMs
                << " worldSlabWarmReady=" << (slabStats.hasWarmWorldSlab ? 1 : 0)
                << " worldSlabFillHist=" << slabStats.worldSlabFillHist[0]
                << "/" << slabStats.worldSlabFillHist[1]
                << "/" << slabStats.worldSlabFillHist[2]
                << "/" << slabStats.worldSlabFillHist[3]
                << " worldSlabFillOct=" << slabStats.worldSlabFillHist8[0]
                << "/" << slabStats.worldSlabFillHist8[1]
                << "/" << slabStats.worldSlabFillHist8[2]
                << "/" << slabStats.worldSlabFillHist8[3]
                << "/" << slabStats.worldSlabFillHist8[4]
                << "/" << slabStats.worldSlabFillHist8[5]
                << "/" << slabStats.worldSlabFillHist8[6]
                << "/" << slabStats.worldSlabFillHist8[7]
                << " worldSlabSlackMiB=" << (static_cast<double>(slabStats.worldSlabSlackBytes) * kToMB)
                << " worldSlabSlackPct=" << slabStats.worldSlabSlackPct
                << " worldSlabDefragMoves=" << slabStats.worldSlabDefragMoves
                << " worldSlabEmptyFreed=" << sFas19Telemetry.emptyTexSlabsFreedTotal.load(std::memory_order_relaxed)
                << " D3D12_UiTexGPU_MB=" << (static_cast<double>(uiMem.texGpuPhysicalBytes) * kToMB)
                << " (" << uiMem.texGpuCount << " uiTex)"
                << " D3D12_UiRttGPU_MB=" << (static_cast<double>(uiMem.rttGpuPhysicalBytes) * kToMB)
                << " D3D12_UiUpload_MB=" << (static_cast<double>(uiMem.uploadHeapBytes) * kToMB)
                << " D3D12_UiCpuStaging_KB=" << (uiMem.texCpuBytes / 1024u)
                << " D3D12_StaticArenaGPU_MB=" << (static_cast<double>(mem.meshGpuStaticArenaCapBytes) * kToMB)
                << " (staticOnlyMB=" << (static_cast<double>(staticVbBytes + staticIbBytes + staticPosVbBytes) * kToMB)
                << ",posVbMB=" << (static_cast<double>(staticPosVbBytes) * kToMB)
                << ",riggedMB=" << (static_cast<double>(riggedGpuCapBytes) * kToMB)
                << ",usedKB=" << (mem.meshGpuStaticArenaUsedBytes / 1024u) << ")"
                << " D3D12_RiggedArenaGPU_MB=" << (static_cast<double>(riggedGpuCapBytes) * kToMB)
                << " D3D12_DynRingUpload_MB=" << (static_cast<double>(dynRingBytes + cbRingBytes) * kToMB)
                << " (vb=" << (static_cast<double>(dynRingVbBytes) * kToMB)
                << ",ib=" << (static_cast<double>(dynRingIbBytes) * kToMB)
                << ",sd=" << (static_cast<double>(dynRingSdBytes) * kToMB)
                << ",rd=" << (static_cast<double>(dynRingRdBytes) * kToMB)
                << ",sk=" << (static_cast<double>(dynRingSkBytes) * kToMB)
                << ",bcn=" << (static_cast<double>(dynRingBcnBytes) * kToMB)
                << ",cb=" << (static_cast<double>(cbRingBytes) * kToMB)
                << ",oth=" << (static_cast<double>(dynRingOthBytes) * kToMB) << ")"
                << " D3D12_RTDepthGPU_MB=" << (static_cast<double>(rtDepthBytes) * kToMB)
                << " D3D12_SwapChainGPU_MB=" << (static_cast<double>(swapChainVramBytes) * kToMB)
                << " D3D12_NgxDlssVRAM_MB=" << (static_cast<double>(ngxDlssVramBytes) * kToMB)
                << " D3D12_DeferredNonSlab_MB=" << (static_cast<double>(deferredNonSlabVramBytes) * kToMB)
                << " D3D12_LocalProbeArrays_MB=" << (static_cast<double>(localProbeArrayBytes) * kToMB)
                << " D3D12_BufferFactoryReady_MB=" << (static_cast<double>(factoryBreakdown.readyBytes) * kToMB)
                << " D3D12_BufferFactorySpares_MB=" << (static_cast<double>(factoryBreakdown.spareBytes) * kToMB)
                << " D3D12_TransientPools_MB=" << (static_cast<double>(transientPoolBytes) * kToMB)
                << " D3D12_GpuBcnPool_MB=" << (static_cast<double>(gpuBcnPoolBytes) * kToMB)
                << " bcnIdleReclaims=" << ngMem.bcnPoolIdleReclaimsTotal.load(std::memory_order_relaxed)
                << " D3D12_SceneBuffers_MB=" << (static_cast<double>(sceneDefaultBufBytes) * kToMB)
                << " D3D12_DxrTotal_MB=" << (static_cast<double>(dxrGpuVramBytes) * kToMB)
                << " D3D12_UnaccountedVRAM_MB=" << (static_cast<double>(unaccountedVramBytes) * kToMB)
                << " D3D12_CpuSceneAndSlices_MB=" << (static_cast<double>(totalSceneCpu) * kToMB)
                << " (slices=" << sliceCacheCount << ",rigged=" << riggedCacheCount << ")"
                << " D3D12_TexCpuStaging_KB=" << (worldTexCpuBytes / 1024u)
                << " D3D12_TexUploadHeap_MB=" << (static_cast<double>(mem.texUploadHeapBytes) * kToMB)
                << " D3D12_TexUploadHeapPeak_MB=" << (static_cast<double>(mem.peakTexUploadHeapBytes) * kToMB)
                << " worldSlotsOccupied=" << occupiedWorldTexSlots
                << " selectionOutlineLines=" << (st.selectionOutlineVertices.size() / 2u)
                << " selectionOutlineSourceTriangles=" << st.selectionOutlineSourceTriangles
                << " selectionFaceTriangles=" << (st.selectionFaceOverlay.indexCount / 3u)
                << " selectionFaceChannel=" << st.selectionFaceOverlay.highlightChannel
                << " selectionFaceEnabled=" << st.selectionFaceOverlay.enabled
                << " selectionFaceSelected=" << st.selectionFaceOverlay.selectedFaces
                << " selectionFaceCandidateTriangles=" << (st.selectionFaceOverlay.candidateIndexCount / 3u)
                << " selectionFaceTextureSlot=" << selectionSlot
                << " selectionFaceTextureExtent=" << selectionTextureExtent
                << " selectionMoveHandleTriangles=" << st.selectionMoveHandleTriangles
                << " selectionMoveHandleDrawnTriangles=" << st.lastFrameMoveHandleTriangles
                << " selectionRotateHandleTriangles=" << st.selectionRotateHandleTriangles
                << " selectionRotateHandleDrawnTriangles=" << st.lastFrameRotateHandleTriangles
                << " selectionScaleHandleTriangles=" << st.selectionScaleHandleTriangles
                << " selectionScaleHandleDrawnTriangles=" << st.lastFrameScaleHandleTriangles
                << " worldSlotsFree=" << (kDirectNativeWorldTexSlotCount - occupiedWorldTexSlots)
                << " worldSlotKeys=" << st.directPresentWorldTexKeyToSlotIdx.size()
                << " worldSlotsDirty=" << dirtyWorldTexSlots
                << " worldSlotReplacementsTotal=" << st.worldSlotReplacementsTotal
                << " worldGpuBudgetEvictionsTotal=" << st.worldGpuBudgetEvictionsTotal
                << " worldVramPressureEvictions="
                << sWorldTexVramPressureEvictionsTotal.load(std::memory_order_relaxed)
                << " worldPressureMipTrims="
                << sWorldTexPressureMipTrimsTotal.load(std::memory_order_relaxed)
                << " worldPressureMipSavedMiB="
                << (static_cast<double>(sWorldTexPressureMipSavedBytesTotal.load(std::memory_order_relaxed)) * kToMB)
                << " worldPressureMaxDim="
                << sWorldTexPressureMaxDimAtomic.load(std::memory_order_relaxed)
                << " worldDemandMipShrinks="
                << sWorldTexDemandMipShrinksTotal.load(std::memory_order_relaxed)
                << " worldDemandMipSavedMiB="
                << (static_cast<double>(sWorldTexDemandMipSavedBytesTotal.load(std::memory_order_relaxed)) * kToMB)
                << " worldDemandMipNetSavedMiB="
                << (static_cast<double>(sWorldTexDemandMipNetSavedBytes.load(std::memory_order_relaxed)) * kToMB)
                << " worldDemandMipByKind="
                << sWorldTexDemandMipShrinksImpOnly.load(std::memory_order_relaxed) << "/"
                << sWorldTexDemandMipShrinksOver2Mip.load(std::memory_order_relaxed) << "/"
                << sWorldTexDemandMipShrinksUnseen.load(std::memory_order_relaxed) << "/"
                << sWorldTexDemandMipShrinksOver1MipSoft.load(std::memory_order_relaxed)
                << " worldDemandMipReupgrades="
                << sWorldTexDemandMipReupgradesTotal.load(std::memory_order_relaxed)
                << " worldDemandMipReupByKind="
                << sWorldTexDemandMipReupgradesImpOnly.load(std::memory_order_relaxed) << "/"
                << sWorldTexDemandMipReupgradesOver2Mip.load(std::memory_order_relaxed) << "/"
                << sWorldTexDemandMipReupgradesUnseen.load(std::memory_order_relaxed) << "/"
                << sWorldTexDemandMipReupgradesOver1MipSoft.load(std::memory_order_relaxed)
                << " worldDemandMipTrimFails="
                << sWorldTexDemandMipTrimFailsTotal.load(std::memory_order_relaxed)
                << " worldBudgetSweepPeak=" << sWorldBudgetEvictionHistory.sweepPeak
                << " worldBudgetSweepPeakRetiredMiB=" << (static_cast<double>(sWorldBudgetSweepPeakRetiredBytes) * kToMB)
                << " worldBudgetSweepPaced=" << (worldBudgetSweepPaced() ? 1 : 0)
                << " worldBudgetReuploads=" << sWorldBudgetEvictionHistory.reuploads
                << " worldBudgetReuploadPayloadMiB=" << (static_cast<double>(sWorldBudgetEvictionHistory.payloadBytes) * kToMB)
                << " worldBudgetHistoryOverwrites=" << sWorldBudgetEvictionHistory.historyOverwrites
                << " worldBudgetReuploadWindowFrames=" << WorldBudgetEvictionHistory::kWindowFrames
                << " vramGovLevel=" << sUnifiedVramGovernorAtomics.level.load(std::memory_order_relaxed)
                << " vramGovDemote=" << sUnifiedVramGovernorAtomics.nonLocalDemote.load(std::memory_order_relaxed)
                << " vramGovNetMode=" << sUnifiedVramGovernorAtomics.netNonLocalMode.load(std::memory_order_relaxed)
                << " vramGovNonLocalNetMB=" << (static_cast<double>(sUnifiedVramGovernorAtomics.nonLocalEffectiveBytes.load(std::memory_order_relaxed)) * kToMB)
                << " vramGovNonLocalBaseMB=" << (static_cast<double>(sUnifiedVramGovernorAtomics.nonLocalBaselineBytes.load(std::memory_order_relaxed)) * kToMB)
                << " vramGovOvershootMB=" << (static_cast<double>(sUnifiedVramGovernorAtomics.worldOvershootBytes.load(std::memory_order_relaxed)) * kToMB)
                << " vramGovRescued=" << sWorldTexEvictionRescueTracker.rescuesBlockedEviction()
                << " evictProbMarked=" << sWorldTexEvictionProbationTracker.markedCount()
                << " evictProbRescued=" << sWorldTexEvictionProbationTracker.rescuedCount()
                << " evictProbSavedMiB=" << (static_cast<double>(sWorldTexEvictionProbationTracker.rescuedSavedBytes()) * kToMB)
                << " evictProbExpired=" << sWorldTexEvictionProbationTracker.expiredEvictCount()
                << " shadowOptStaticIb=" << firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbSlicesBuilt.load(std::memory_order_relaxed)
                << " shadowOptStaticSavedV=" << (
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVertsBefore.load(std::memory_order_relaxed) >=
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVertsAfter.load(std::memory_order_relaxed)
                        ? (firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVertsBefore.load(std::memory_order_relaxed) -
                           firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVertsAfter.load(std::memory_order_relaxed))
                        : 0ull)
                << " shadowOptRigLod=" << firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodSlicesBuilt.load(std::memory_order_relaxed)
                << " shadowOptRigSavedT=" << (
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodMainTris.load(std::memory_order_relaxed) >=
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodShadowTris.load(std::memory_order_relaxed)
                        ? (firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodMainTris.load(std::memory_order_relaxed) -
                           firedodo_d3d12_shadow_opt::sShadowOptTelemetry.riggedShadowLodShadowTris.load(std::memory_order_relaxed))
                        : 0ull)
                << " opaqueBackCull=" << (ngMem.opaqueBackCullActive ? 1 : 0)
                << " arenaRemapRetained=" << firedodo_d3d12_arena_indirection::sArenaIndirectionTelemetry.retainedGroupsRemapped.load(std::memory_order_relaxed)
                << " arenaRemapStep2b=" << firedodo_d3d12_arena_indirection::sArenaIndirectionTelemetry.step2bEntriesRemapped.load(std::memory_order_relaxed)
                << " rigSliceBackoffHits=" << firedodo_d3d12_arena_indirection::sArenaIndirectionTelemetry.riggedSliceBackoffHits.load(std::memory_order_relaxed)
                << " attPartialWalkSkips=" << firedodo_d3d12_arena_indirection::sArenaIndirectionTelemetry.attPartialWalkSkips.load(std::memory_order_relaxed)
                << " resRigActive=" << firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.activeArenas.load(std::memory_order_relaxed)
                << " resRigVirtMB=" << (static_cast<double>(firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.reservedVirtualBytes.load(std::memory_order_relaxed)) * kToMB)
                << " resRigCommitMB=" << (static_cast<double>(firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.committedHeapBytes.load(std::memory_order_relaxed)) * kToMB)
                << " resRigGrows=" << firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.inPlaceGrowOps.load(std::memory_order_relaxed)
                << " resRigTrims=" << firedodo_d3d12_reserved_arena::sReservedArenaTelemetry.tailTrimOps.load(std::memory_order_relaxed)
                << " resStatActive=" << firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry.activeArenas.load(std::memory_order_relaxed)
                << " resStatVirtMB=" << (static_cast<double>(firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry.reservedVirtualBytes.load(std::memory_order_relaxed)) * kToMB)
                << " resStatCommitMB=" << (static_cast<double>(firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry.committedHeapBytes.load(std::memory_order_relaxed)) * kToMB)
                << " resStatGrows=" << firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry.inPlaceGrowOps.load(std::memory_order_relaxed)
                << " resStatTrims=" << firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry.tailTrimOps.load(std::memory_order_relaxed)
                << " resStatCompacts=" << firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry.compactionInPlaceOps.load(std::memory_order_relaxed)
                << " resChunkOn=" << (firedodo_d3d12_reserved_compact::reservedCompactChunkedEnabled() ? 1 : 0)
                << " resChunkRuns=" << firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.chunkedRuns.load(std::memory_order_relaxed)
                << " resStatChunkRuns=" << firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.staticChunkedRuns.load(std::memory_order_relaxed)
                << " impAtlasSlices=" << ngMem.impostorAtlasAllocatedSlices
                << " impAtlasTiled=" << (ngMem.impostorAtlasIsTiled ? 1 : 0)
                << " impAtlasGrowPeakMB=" << (static_cast<double>(firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.peakGrowFootprintBytes.load(std::memory_order_relaxed)) * kToMB)
                << " impAtlasGrowFail=" << firedodo_d3d12_tiled_impostor_atlas::sTiledImpostorAtlasTelemetry.growFailCount.load(std::memory_order_relaxed)
                << " resChunkSkipMB=" << (static_cast<double>(firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.skippedUnmovedBytesTotal.load(std::memory_order_relaxed)) * kToMB)
                << " resChunkMoveMB=" << (static_cast<double>(firedodo_d3d12_reserved_compact::sReservedCompactTelemetry.movedBytesTotal.load(std::memory_order_relaxed)) * kToMB)
                << " rs11Count=" << firedodo_d3d12_root_sig::sRootSigTelemetry.serializedV11Count.load(std::memory_order_relaxed)
                << " rs10Fallback=" << firedodo_d3d12_root_sig::sRootSigTelemetry.serializedV10FallbackCount.load(std::memory_order_relaxed)
                << " epilogueRgExec=" << sEpilogueComputeRgExecCount.load(std::memory_order_relaxed)
                << " hybridImpActive=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.active.load(std::memory_order_relaxed)
                << " hybridSeatCap=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.seatCap.load(std::memory_order_relaxed)
                << " hybridImpCount=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.impostorCount.load(std::memory_order_relaxed)
                << " hybridKeep3DBaking=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.keep3DBakingCount.load(std::memory_order_relaxed)
                << " classicBodySync=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicBodySyncCount.load(std::memory_order_relaxed)
                << " hybridBakeDefer=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.bakeDeferredBusyCount.load(std::memory_order_relaxed)
                << " hybridAutoReg=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegEnabled.load(std::memory_order_relaxed)
                << " hybridRegCap=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.regulatedSeatCap.load(std::memory_order_relaxed)
                << " hybridRegDown=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.regStepDowns.load(std::memory_order_relaxed)
                << " hybridRegUp=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.regStepUps.load(std::memory_order_relaxed)
                << " hybridGpuEmaMs=" << (static_cast<double>(firedodo_d3d12_hybrid_impostor::sHybridTelemetry.gpuEmaTenthsMs.load(std::memory_order_relaxed)) * 0.1)
                << " hybridHarvEmaMs=" << (static_cast<double>(firedodo_d3d12_hybrid_impostor::sHybridTelemetry.harvEmaTenthsMs.load(std::memory_order_relaxed)) * 0.1)
                << " hybridCostRankOn=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedRankEnabled.load(std::memory_order_relaxed)
                << " hybridCostRankActive=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedRankActive.load(std::memory_order_relaxed)
                << " hybridCostPenalized=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedPenalizedAvatars.load(std::memory_order_relaxed)
                << " hybridCostReorders=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.costWeightedReorders.load(std::memory_order_relaxed)
                << " classicKeep3DBaking=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicKeep3DBakingCount.load(std::memory_order_relaxed)
                << " classicPressActive=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicPressureActive.load(std::memory_order_relaxed)
                << " classicArrBoost=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.classicArrivalBoostFrames.load(std::memory_order_relaxed)
                << " provFirstImp=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.provisionalFirstTilesPublished.load(std::memory_order_relaxed)
                << " crystalsSuppressed=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.loadingCrystalsSuppressed.load(std::memory_order_relaxed)
                << " adaptive3Zone=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.adaptive3ZoneActive.load(std::memory_order_relaxed)
                << " angleRebakesSched=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesScheduled.load(std::memory_order_relaxed)
                << " angleRebakesDef=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesDeferred.load(std::memory_order_relaxed)
                << " angleRebakesSubm=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesSubmitted.load(std::memory_order_relaxed)
                << " angleRebakesProm=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesPromoted.load(std::memory_order_relaxed)
                << " angleRebakesProvProm=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesProvPromoted.load(std::memory_order_relaxed)
                << " angleRebakesGpuRej=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesGpuRejected.load(std::memory_order_relaxed)
                << " angleRebakesAbort=" << firedodo_d3d12_hybrid_impostor::sHybridTelemetry.angleRebakesAborted.load(std::memory_order_relaxed)
                << " shadowOptStaticIbDefer=" << firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbBudgetDeferred.load(std::memory_order_relaxed)
                << " shadowOptStaticIbVcacheSkip=" << firedodo_d3d12_shadow_opt::sShadowOptTelemetry.staticShadowIbVcacheSkippedLarge.load(std::memory_order_relaxed)
                << " c6OwnerPar=" << firedodo_d3d12_cpu_c6::sCpuC6Telemetry.ownerAuditParDispatches.load(std::memory_order_relaxed)
                << " c6OwnerParAv=" << firedodo_d3d12_cpu_c6::sCpuC6Telemetry.ownerAuditParAvatars.load(std::memory_order_relaxed)
                << " c6SigPar=" << firedodo_d3d12_cpu_c6::sCpuC6Telemetry.sigPrecompParDispatches.load(std::memory_order_relaxed)
                << " c6SigParAv=" << firedodo_d3d12_cpu_c6::sCpuC6Telemetry.sigPrecompParAvatars.load(std::memory_order_relaxed)
                << " c6RigEstPar=" << firedodo_d3d12_cpu_c6::sCpuC6Telemetry.rigEstParDispatches.load(std::memory_order_relaxed)
                << " staticSpanCoalesce=" << firedodo_d3d12_cpu_c6::sCpuC6Telemetry.retiredSpanTailCoalesces.load(std::memory_order_relaxed)
                << " compactRigVbStride=" << firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes()
                << " compactRigVbPacked=" << firedodo_d3d12_compact_rigged_vb::sCompactRiggedVbTelemetry.vertsPackedTotal.load(std::memory_order_relaxed)
                << " compactRigVbSavedMB=" << (static_cast<double>(firedodo_d3d12_compact_rigged_vb::sCompactRiggedVbTelemetry.residentArenaSavedBytes.load(std::memory_order_relaxed)) * kToMB)
                << " compactRigVbUpSavedMB=" << (static_cast<double>(firedodo_d3d12_compact_rigged_vb::sCompactRiggedVbTelemetry.uploadBytesSavedTotal.load(std::memory_order_relaxed)) * kToMB)
                << " staticInstOn=" << (firedodo_d3d12_static_instancing::staticInstancingEnabled() ? 1 : 0)
                << " staticInstRuns=" << firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.instancedRunsEmitted.load(std::memory_order_relaxed)
                << " staticInstShIndSaved=" << firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.shadowIndirectMergedDraws.load(std::memory_order_relaxed)
                << " staticInstShDirSaved=" << firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.shadowDirectMergedDraws.load(std::memory_order_relaxed)
                << " staticInstPreDirSaved=" << firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.prepassDirectMergedDraws.load(std::memory_order_relaxed)
                << " staticInstLitDirSaved=" << firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.litDirectMergedDraws.load(std::memory_order_relaxed)
                << " staticInstGpuDisp=" << firedodo_d3d12_static_instancing::sStaticInstancingTelemetry.gpuIndirectInstDispatches.load(std::memory_order_relaxed)
                << " dxrAlphaCap=" << firedodo_d3d12_dxr_alpha_and_rg::activeDxrAlphaMaxHits()
                << " dxrAlphaDisp=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.dxrAlphaDispatches.load(std::memory_order_relaxed)
                << " mainRgOn=" << (firedodo_d3d12_dxr_alpha_and_rg::mainRenderGraphPassesEnabled() ? 1 : 0)
                << " mainRgGtao=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgGtaoExec.load(std::memory_order_relaxed)
                << " mainRgMipFb=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgMipFbExec.load(std::memory_order_relaxed)
                << " mainRgReactive=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgReactiveExec.load(std::memory_order_relaxed)
                << " mainRgDepthRes=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgDepthResolveExec.load(std::memory_order_relaxed)
                << " mainRgHiZFallback=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgHiZFallbackExec.load(std::memory_order_relaxed)
                << " mainRgAlphaWater=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgAlphaWaterExec.load(std::memory_order_relaxed)
                << " mainRgShadows=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgShadowExec.load(std::memory_order_relaxed)
                << " mainRgSkinImp=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgSkinImpExec.load(std::memory_order_relaxed)
                << " mainRgOpaque=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgOpaqueExec.load(std::memory_order_relaxed)
                << " mainRgPostPres=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPostPresExec.load(std::memory_order_relaxed)
                << " mainRgPasses=" << firedodo_d3d12_dxr_alpha_and_rg::sR56Telemetry.mainRgPassesExecuted.load(std::memory_order_relaxed)
                << " posShVbOn=" << (firedodo_d3d12_pos_shadow_vb::posOnlyShadowVbEnabled() ? 1 : 0)
                << " posShVbActive=" << firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowVbActive.load(std::memory_order_relaxed)
                << " posShVbPacked=" << firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowVertsPacked.load(std::memory_order_relaxed)
                << " posShVbBinds=" << firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowBinds.load(std::memory_order_relaxed)
                << " csmGpuDisp=" << firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.csmGpuIndirectDispatches.load(std::memory_order_relaxed)
                << " csmGpuDense=" << firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.csmGpuDenseClubDispatches.load(std::memory_order_relaxed)
                << " csmGpuInst=" << firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.csmGpuInstDispatches.load(std::memory_order_relaxed)
                << [&]() {
                    std::uint64_t sloppyBuilds = 0u;
                    std::uint64_t sloppyTris = 0u;
                    std::uint64_t gpuFbSteps = 0u;
                    firedodo_d3d12_avatar_generated_lod::querySloppyFallbackTelemetry(sloppyBuilds, sloppyTris);
                    firedodo_d3d12_avatar_generated_lod::queryGpuFeedbackTelemetry(gpuFbSteps);
                    return std::string(" genLodSloppyOn=") +
                        (firedodo_d3d12_avatar_generated_lod::sloppyFallbackEnabled() ? "1" : "0") +
                        " genLodSloppyBuilds=" + std::to_string(sloppyBuilds) +
                        " genLodSloppySavedT=" + std::to_string(sloppyTris) +
                        " genLodGpuFbOn=" + (firedodo_d3d12_avatar_generated_lod::gpuFeedbackEnabled() ? "1" : "0") +
                        " genLodGpuFbSteps=" + std::to_string(gpuFbSteps);
                }()
                << " shAvCullOn=" << (firedodo_d3d12_shadow_opt::pressureAvatarShadowCullEnabled() ? 1 : 0)
                << " shAvCullSkipped=" << firedodo_d3d12_shadow_opt::sShadowOptTelemetry.pressureAvatarShadowCulledDraws.load(std::memory_order_relaxed)
                << " shDensePressure=" << firedodo_d3d12_shadow_opt::sShadowOptTelemetry.pressureDenseClubShadowFrames.load(std::memory_order_relaxed)
                << " waveOpsOn=" << firedodo_d3d12_caps::sWaveTelemetry.active.load(std::memory_order_relaxed)
                << " waveLanes=" << firedodo_d3d12_caps::sWaveTelemetry.laneCount.load(std::memory_order_relaxed)
                << " wavePsos=" << firedodo_d3d12_caps::sWaveTelemetry.wavePipelinesCompiled.load(std::memory_order_relaxed)
                << " resGuardOn=" << (firedodo_d3d12_residency_guard::explicitResidencyGuardEnabled() ? 1 : 0)
                << " resMakeResOk=" << firedodo_d3d12_residency_guard::sResidencyGuardTelemetry.makeResidentOk.load(std::memory_order_relaxed)
                << " resDenyOverbudget=" << firedodo_d3d12_residency_guard::sResidencyGuardTelemetry.denyOverbudget.load(std::memory_order_relaxed)
                << " resDenyFallback=" << firedodo_d3d12_residency_guard::sResidencyGuardTelemetry.denyOverbudgetFallbackOk.load(std::memory_order_relaxed)
                << " resDenyReject=" << firedodo_d3d12_residency_guard::sResidencyGuardTelemetry.denyOverbudgetRejected.load(std::memory_order_relaxed)
                << [&]() {
                    const auto psoSnap = firedodoSnapshotDriverPsoTelemetry();
                    const auto bcnSnap = FiredodoD3D12DiskBcnCache::instance().snapshotTelemetry();
                    char buf[384] = {};
                    std::snprintf(
                        buf, sizeof(buf),
                        " psoComp=%llu psoHits=%llu psoFail=%llu psoMsTot=%.2f psoMsMax=%.2f"
                        " psoParOn=%d psoParBatches=%llu psoParJobs=%llu psoParWorkers=%u psoParWallMs=%.2f"
                        " bcnReads=%llu bcnHits=%llu bcnReadMsTot=%.2f bcnReadMsMax=%.2f",
                        static_cast<unsigned long long>(psoSnap.compilesTotal),
                        static_cast<unsigned long long>(psoSnap.cacheHits),
                        static_cast<unsigned long long>(psoSnap.compileFailed),
                        static_cast<double>(psoSnap.compileTotalUs) * 0.001,
                        static_cast<double>(psoSnap.compileMaxUs) * 0.001,
                        firedodoParallelPsoCompileEnabled() ? 1 : 0,
                        static_cast<unsigned long long>(psoSnap.parallelBatches),
                        static_cast<unsigned long long>(psoSnap.parallelJobs),
                        static_cast<unsigned>(psoSnap.parallelMaxWorkers),
                        static_cast<double>(psoSnap.parallelWallUs) * 0.001,
                        static_cast<unsigned long long>(bcnSnap.diskReads),
                        static_cast<unsigned long long>(bcnSnap.hits),
                        static_cast<double>(bcnSnap.diskReadTotalUs) * 0.001,
                        static_cast<double>(bcnSnap.diskReadMaxUs) * 0.001);
                    return std::string(buf);
                }()
                << " worldLowerExtentResultsSkippedTotal=" << sWorldLowerExtentResultsSkippedTotal
                << " worldStaleOwnerResultsSkippedTotal=" << sWorldTextureStaleOwnerResultsSkippedTotal
                << " DeferredRel=" << defCount << " (" << (defBytes / 1024u) << " KB, totalRel=" << mem.totalResourcesReleased << ")"
                << " | LegacyGLTex_MB=" << (static_cast<double>(mem.openGlTextureBytes) * kToMB)
                << " CpuVBOPool_MB=" << (static_cast<double>(mem.openGlVboAllocatedBytes) * kToMB)
                << " CpuImageFormatted_MB=" << (static_cast<double>(mem.openGlRawImageBytes) * kToMB)
                << " CpuImageRawAttached_MB=" << (static_cast<double>(rawAttachedBytes) * kToMB)
                << " CpuImageRawAttachedPeak_MB=" << (static_cast<double>(rawAttachedPeakBytes) * kToMB)
                << " rawImgCount=" << LLImageRaw::sRawImageCount
                << " openGlDelayLoads=" << sZeroGlOpenGlPreLoadCount.load(std::memory_order_relaxed)
                << " openGlDelayProcs=" << sZeroGlOpenGlPreGetProcCount.load(std::memory_order_relaxed)
                << LL_ENDL;
            {
                const auto bcnDiskSnap = FiredodoD3D12DiskBcnCache::instance().snapshotTelemetry();
                LL_INFOS("Firedodo")
                    << "[D3D12BcnDiskCache] frame=" << st.directPresentFrameSerial
                    << " hits=" << bcnDiskSnap.hits
                    << " misses=" << bcnDiskSnap.misses
                    << " warmCommits=" << bcnDiskSnap.warmCommits
                    << " writes=" << bcnDiskSnap.writes
                    << " corruptRejected=" << bcnDiskSnap.corruptRejected
                    << " entries=" << bcnDiskSnap.entryCount
                    << " cachedMB=" << (static_cast<double>(bcnDiskSnap.totalBytes) * kToMB)
                    << " thrownOut=" << bcnDiskSnap.thrownOut
                    << " comesBackMB=" << (static_cast<double>(bcnDiskSnap.comesBackBytes) * kToMB)
                    << " warmSliced=" << bcnDiskSnap.warmSliced
                    << " warmSliceSavedMB=" << (static_cast<double>(bcnDiskSnap.warmSliceSavedBytes) * kToMB)
                    << " diskReads=" << bcnDiskSnap.diskReads
                    << " readMsTot=" << (static_cast<double>(bcnDiskSnap.diskReadTotalUs) * 0.001)
                    << " readMsMax=" << (static_cast<double>(bcnDiskSnap.diskReadMaxUs) * 0.001)
                    << " downloadsRead=" << bcnDiskSnap.downloadsRead
                    << " downloadsNotThere=" << bcnDiskSnap.downloadsNotThere
                    << " downloadsWritten=" << bcnDiskSnap.downloadsWritten
                    << " downloadMB=" << (static_cast<double>(bcnDiskSnap.downloadBytes) * kToMB)
                    << " writesDropped=" << bcnDiskSnap.writesDropped
                    << " compQPeakJobs=" << bcnDiskSnap.compressQueuePeakJobs
                    << " compQPeakMB=" << (static_cast<double>(bcnDiskSnap.compressQueuePeakBytes) * kToMB)
                    << " writeQPeakJobs=" << bcnDiskSnap.writeQueuePeakJobs
                    << " writeQPeakMB=" << (static_cast<double>(bcnDiskSnap.writeQueuePeakBytes) * kToMB)
                    << " dlSuperseded=" << bcnDiskSnap.downloadsSuperseded
                    << " dlThrownSpare=" << bcnDiskSnap.downloadsThrownOutSpare
                    << " dlReadWithBcn=" << bcnDiskSnap.downloadsReadWithBcn
                    << " dlCacheHits=" << bcnDiskSnap.downloadCacheHits
                    << " bcnSuperseded=" << bcnDiskSnap.bcnSuperseded
                    << " v2Reads=" << bcnDiskSnap.v2Reads
                    << " v2Writes=" << bcnDiskSnap.v2Writes
                    << " v2SkipMB=" << (static_cast<double>(bcnDiskSnap.v2PrefixBytesSkipped) * kToMB)
                    << " v2Trim2048=" << bcnDiskSnap.v2Trimmed2048
                    << " v2TrimSavedMB=" << (static_cast<double>(bcnDiskSnap.v2TrimSavedBytes) * kToMB)
                    << " v1Mig=" << bcnDiskSnap.v1Migrated
                    << " v1MigSavedMB=" << (static_cast<double>(bcnDiskSnap.v1MigratedSavedBytes) * kToMB)
                    << " warm2048Reads=" << bcnDiskSnap.warm2048Reads
                    << " warm2048TopMip=" << bcnDiskSnap.warm2048UsedTopMip
                    << LL_ENDL;
            }
            if (st.worldTexTrackedSubmissions != 0u)
            {
                using DrawAge = D3D12WorldTextureDrawAgeCounts;
                const U32 trackedViewerFrames = activeViewerFrameCount32() -
                    static_cast<U32>(st.worldTexFirstTrackedFrame - 1u);
                LL_INFOS("Firedodo")
                    << "[D3D12WorldTextureDrawAge] frame=" << st.directPresentFrameSerial
                    << " windowViewerFrames=" << DrawAge::windowViewerFrames
                    << " trackedViewerFrames=" << trackedViewerFrames
                    << " trackedSubmissions=" << st.worldTexTrackedSubmissions
                    << " recentSlots=" << drawAgeCounts.slots[DrawAge::Recent]
                    << " recentMB=" << (static_cast<double>(drawAgeCounts.bytes[DrawAge::Recent]) * kToMB)
                    << " packetExpectedSlots=" << drawAgeCounts.slots[DrawAge::PacketExpected]
                    << " packetExpectedMB=" << (static_cast<double>(drawAgeCounts.bytes[DrawAge::PacketExpected]) * kToMB)
                    << " otherSlots=" << drawAgeCounts.slots[DrawAge::Other]
                    << " otherMB=" << (static_cast<double>(drawAgeCounts.bytes[DrawAge::Other]) * kToMB)
                    << " neverSubmittedSlots=" << drawAgeCounts.neverSubmitted
                    << LL_ENDL;
            }
            logWorldBc5RawCensusLocked(st.directPresentFrameSerial);
            if (mipCensus)
            {
                const auto& [rgba8, bc1, bc3, bc5, bc7] = mipCensus->byFormat;
                const auto& total = mipCensus->total;
                LL_INFOS("Firedodo") << "[D3D12WorldMipCensus] frame=" << st.directPresentFrameSerial
                    << " excessLogicalMiB=" << (static_cast<double>(st.residentWorldTexGpuBytes - worldBudgetBytes) * kToMB)
                    << " packetColdSlots=" << drawAgeCounts.slots[D3D12WorldTextureDrawAgeCounts::PacketExpected]
                    << " savingsSlots=" << total.slots
                    << " logicalSavingsMiB=" << (static_cast<double>(total.logicalBytes) * kToMB)
                    << " allocationSavingsMiB=" << (static_cast<double>(total.allocationBytes) * kToMB)
                    << " neverSubmittedSavingsSlots=" << mipCensus->neverSubmitted.slots
                    << " neverSubmittedAllocationSavingsMiB=" << (static_cast<double>(mipCensus->neverSubmitted.allocationBytes) * kToMB)
                    << " unsupportedSlots=" << mipCensus->unsupportedSlots
                    << " probeHeldSlots=" << mipCensus->probeHeldSlots
                    << " probePending=" << static_cast<bool>(st.localProbePendingScene)
                    << " unknownAllocationSlots=" << mipCensus->unknownAllocationSlots
                    << " noAllocationSavingSlots=" << mipCensus->noAllocationSavingSlots
                    << " allocationQueries=" << mipCensus->allocationQueries
                    << " formatFields=slots,logicalMiB,allocationMiB"
                    << " rgba8=" << rgba8.slots << ',' << (static_cast<double>(rgba8.logicalBytes) * kToMB) << ',' << (static_cast<double>(rgba8.allocationBytes) * kToMB)
                    << " bc1=" << bc1.slots << ',' << (static_cast<double>(bc1.logicalBytes) * kToMB) << ',' << (static_cast<double>(bc1.allocationBytes) * kToMB)
                    << " bc3=" << bc3.slots << ',' << (static_cast<double>(bc3.logicalBytes) * kToMB) << ',' << (static_cast<double>(bc3.allocationBytes) * kToMB)
                    << " bc5=" << bc5.slots << ',' << (static_cast<double>(bc5.logicalBytes) * kToMB) << ',' << (static_cast<double>(bc5.allocationBytes) * kToMB)
                    << " bc7=" << bc7.slots << ',' << (static_cast<double>(bc7.logicalBytes) * kToMB) << ',' << (static_cast<double>(bc7.allocationBytes) * kToMB)
                    << LL_ENDL;
            }
        }
    }


    bool worldTextureMipSourceCapturedByProbe(const FiredodoD3D12NativeCutoverState& st,
        ID3D12Resource* source) noexcept
    {
        if (st.directPresentLocalProbe && st.directPresentLocalProbe->captureTextures.count(source) != 0u)
        {
            return true;
        }
        const auto& ng = nextGenState();
        for (const auto& mp : ng.multiProbeStates)
        {
            if (mp && mp->captureTextures.count(source) != 0u)
            {
                return true;
            }
        }
        return false;
    }

    bool worldTextureMipCohortCandidateIsCurrentLocked(const FiredodoD3D12NativeCutoverState& st,
        const WorldTextureMipCohortCandidate& candidate) noexcept
    {
        const U32 wi = candidate.owner.slot;
        return candidate.key != 0u && wi < kDirectNativeWorldTexSlotCount &&
            st.directPresentWorldTexKey[wi] == candidate.key &&
            st.directPresentWorldTexSlotGeneration[wi] == candidate.owner.generation &&
            sWorldTextureMipCohortUploadFrame[wi] == candidate.uploadFrame && !st.directPresentWorldTexDirty[wi] &&
            st.directPresentWorldTexFirstResidentMip[wi] == 0u;
    }

    static bool worldTextureMipCohortSlotIsColdLocked(const FiredodoD3D12NativeCutoverState& st, U32 wi,
        const D3D12SceneTextureKeyPacket& packet, const D3D12WorldTextureUseSample& submitted, U32 frame) noexcept
    {
        constexpr U32 coldFrames = D3D12WorldTextureDrawAgeCounts::windowViewerFrames;
        const U64 upload = sWorldTextureMipCohortUploadFrame[wi];
        const U64 drawn = st.worldTexLastSubmittedFrame[wi];
        const U64 allocation = st.directPresentWorldTexAllocationBytes[wi];
        const U64 key = st.directPresentWorldTexKey[wi];
        auto* resource = st.directPresentWorldTexD3D12[wi];
        return resource && submitted.roles[wi] == 0u && !st.directPresentWorldTexDirty[wi] &&
            st.directPresentWorldTexResourceInSrvState[wi] && st.directPresentWorldTexFirstResidentMip[wi] == 0u &&
            st.directPresentWorldTexSrcExtent[wi] != 0u && st.directPresentWorldTexSubmittedExtent[wi] >= 1024u &&
            st.directPresentWorldTexFormat[wi] == DXGI_FORMAT_R8G8B8A8_UNORM &&
            allocation > kWorldTextureMipCohortMinSavingBytes && allocation != UINT64_MAX &&
            upload != 0u && st.directPresentFrameSerial >= upload && st.directPresentFrameSerial - upload > coldFrames &&
            (drawn == 0u || frame - static_cast<U32>(drawn - 1u) > coldFrames) &&
            static_cast<U64>(frame) <= st.directPresentWorldTexLastUsedFrame[wi] + coldFrames &&
            packet.matchesWorldSlotKey(firedodoWorldTexPoolIdxToSrvSlot(wi), key) &&
            std::find(sWorldTextureMipCohortTrimmedKeys.begin(), sWorldTextureMipCohortTrimmedKeys.end(), key) ==
                sWorldTextureMipCohortTrimmedKeys.end() &&
            !worldTextureMipSourceCapturedByProbe(st, resource);
    }

    bool makeWorldTextureMipTrimDescLocked(const FiredodoD3D12NativeCutoverState& st, U32 wi,
        bool cohort, D3D12_RESOURCE_DESC& tail) noexcept
    {
        const auto source = st.directPresentWorldTexD3D12[wi]->GetDesc();
        if (source.Format != DXGI_FORMAT_R8G8B8A8_UNORM ||
            (cohort && (source.Width != st.directPresentWorldTexWidth[wi] ||
                        source.Height != st.directPresentWorldTexHeight[wi]))) return false;
        return makeWorldTextureMipTailDesc(source, st.directPresentWorldTexSubmittedExtent[wi], tail);
    }

    U64 worldTextureMipTrimAllocationSaving(U64 oldAllocation, U64 newAllocation, bool cohort) noexcept
    {
        constexpr U64 maxReplacementBytes = 8ull * 1024ull * 1024ull;
        if (oldAllocation == UINT64_MAX || newAllocation == 0u || newAllocation >= oldAllocation ||
            newAllocation > maxReplacementBytes) return 0u;
        const U64 saving = oldAllocation - newAllocation;
        return cohort && saving < kWorldTextureMipCohortMinSavingBytes ? 0u : saving;
    }

    U64 nextWorldTextureMipCohortKeyLocked(const FiredodoD3D12NativeCutoverState& st,
        const D3D12SceneTextureKeyPacket& packet, const D3D12WorldTextureUseSample& submitted, U32 frame) noexcept
    {
        const auto now = WorldTraceClock::now();
        auto& candidate = sWorldTextureMipCohortCandidate;
        if (worldTextureMipCohortCandidateIsCurrentLocked(st, candidate) && now < candidate.deadline &&
            worldTextureMipCohortSlotIsColdLocked(st, candidate.owner.slot, packet, submitted, frame))
        {
            if (!candidate.sourceConfirmed) return 0u;
            const U64 key = candidate.key;
            clearWorldTextureMipCohortCandidateLocked();
            return key;
        }
        clearWorldTextureMipCohortCandidateLocked();

        if (!st.directPresentDevice) return 0u;
        // Reuse the census descriptor cache to bound driver queries for the whole scan.
        D3D12WorldTextureMipCensus estimates;
        U32 bestSlot = kDirectNativeWorldTexSlotCount;
        U64 bestSaving = 0u;
        for (U32 wi = 0u; wi < kDirectNativeWorldTexSlotCount; ++wi)
        {
            const U64 oldAllocation = st.directPresentWorldTexAllocationBytes[wi];
            if (oldAllocation <= bestSaving || !worldTextureMipCohortSlotIsColdLocked(st, wi, packet, submitted, frame)) continue;
            const U64 key = st.directPresentWorldTexKey[wi];
            const bool coolingDown = std::any_of(sWorldTextureMipCohortCooldowns.begin(), sWorldTextureMipCohortCooldowns.end(),
                [&](const auto& entry) { return entry.key == key && now < entry.retryAt; });
            if (coolingDown) continue;

            D3D12_RESOURCE_DESC tail{};
            if (!makeWorldTextureMipTrimDescLocked(st, wi, true, tail)) continue;
            const U64 newAllocation = estimates.allocationForTail(*st.directPresentDevice, tail);
            const U64 saving = worldTextureMipTrimAllocationSaving(oldAllocation, newAllocation, true);
            if (saving > bestSaving)
            {
                bestSaving = saving;
                bestSlot = wi;
            }
        }
        if (bestSlot == kDirectNativeWorldTexSlotCount) return 0u;

        candidate.key = st.directPresentWorldTexKey[bestSlot];
        candidate.owner = {bestSlot, st.directPresentWorldTexSlotGeneration[bestSlot]};
        candidate.uploadFrame = sWorldTextureMipCohortUploadFrame[bestSlot];
        candidate.deadline = now + std::chrono::seconds(4);
        // Give other candidates a turn when the fetch owner never confirms this nomination.
        sWorldTextureMipCohortCooldowns[sWorldTextureMipCohortCooldownCursor] = {candidate.key, now + std::chrono::seconds(30)};
        sWorldTextureMipCohortCooldownCursor = (sWorldTextureMipCohortCooldownCursor + 1u) % sWorldTextureMipCohortCooldowns.size();
        sWorldTextureMipCohortCandidateKey.store(candidate.key, std::memory_order_relaxed);
        sWorldTextureMipCohortLastNominationBytes = bestSaving;
        ++sWorldTextureMipCohortNominated;
        return 0u;
    }



    void recordWorldTextureMipTail(ID3D12GraphicsCommandList* cmdList,
        ID3D12Resource* source, ID3D12Resource* destination, U32 mipCount) noexcept
    {
        D3D12_RESOURCE_BARRIER barriers[2] = {};
        barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[0].Transition = {source, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE};
        cmdList->ResourceBarrier(1u, barriers);
        for (U32 mip = 0u; mip < mipCount; ++mip)
        {
            D3D12_TEXTURE_COPY_LOCATION from = {};
            from.pResource = source;
            from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            from.SubresourceIndex = mip + 1u;
            D3D12_TEXTURE_COPY_LOCATION to = {};
            to.pResource = destination;
            to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.SubresourceIndex = mip;
            cmdList->CopyTextureRegion(&to, 0u, 0u, 0u, &from, nullptr);
        }
        std::swap(barriers[0].Transition.StateBefore, barriers[0].Transition.StateAfter);
        barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[1].Transition = {destination, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        cmdList->ResourceBarrier(2u, barriers);
    }

    bool worldTextureMipTrialHasHeadroom(ID3D12Device* device, U64 allocationBytes)
    {
        const auto* bridge = FiredodoRenderBridge::getExistingInstance();
        firedodo_gpu::BudgetSnapshot snapshot{};
        if (!bridge || !bridge->getGpuBudgetSnapshot(snapshot)) return false;
        const auto adapter = device->GetAdapterLuid();
        constexpr U64 reserveBytes = 64ull * 1024u * 1024u;
        const U64 headroom = snapshot.local.headroom();
        return snapshot.scopeValid && snapshot.attempted && snapshot.backendEpoch != 0u &&
            snapshot.serial != 0u && snapshot.luidKnown &&
            snapshot.nodeIndex == 0u && snapshot.luidLow == adapter.LowPart && snapshot.luidHigh == adapter.HighPart &&
            std::isfinite(snapshot.ageSeconds) && snapshot.ageSeconds >= 0.0 &&
            snapshot.ageSeconds <= firedodo_gpu::TexturePressureController::maxAgeSeconds &&
            snapshot.local.result >= 0 && headroom >= reserveBytes && headroom - reserveBytes >= allocationBytes;
    }

} // namespace firedodo_d3d12_cutover

std::uint64_t firedodoQueryWorldSlabSlackBytes() noexcept
{
    return D3D12TextureSlabAllocator::instance().queryStats().worldSlabSlackBytes;
}
