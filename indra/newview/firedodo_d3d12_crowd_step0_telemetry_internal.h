// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
/**
 * @file firedodo_d3d12_crowd_step0_telemetry_internal.h
 * @brief Round 126 (Step 0): Exact 2bAv per-zone breakdown, graphics-queue GPU skinning &
 *        impostor-bake timestamps, avatar draw share, and club dance-sync telemetry.
 *
 * Pure C++20 header (no LL or Win32 headers) so unit tests compile it directly under /W4 /WX.
 */

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace firedodo_d3d12_crowd_step0
{
    enum class Step0AvatarZoneKind : std::uint8_t
    {
        Near3DSteady     = 0u,
        TransitionOrBake = 1u,
        ImpostorSteady   = 2u,
    };

    struct Step0ZoneClassifyInputs
    {
        bool wantImpostor = false;
        bool emitImpostorBillboard = false;
        bool hasValidGpuImpostor = false;
        bool willBakeThisFrame = false;
        bool modeChangedRecently = false;
        bool uploadedRiggedThisFrame = false;
        bool asyncPackPending = false;
    };

    constexpr Step0AvatarZoneKind classifyStep0AvatarZone(const Step0ZoneClassifyInputs& in) noexcept
    {
        if (in.willBakeThisFrame ||
            in.modeChangedRecently ||
            in.uploadedRiggedThisFrame ||
            in.asyncPackPending ||
            (in.wantImpostor && !(in.emitImpostorBillboard && in.hasValidGpuImpostor)))
        {
            return Step0AvatarZoneKind::TransitionOrBake;
        }
        if (in.emitImpostorBillboard && in.hasValidGpuImpostor)
        {
            return Step0AvatarZoneKind::ImpostorSteady;
        }
        return Step0AvatarZoneKind::Near3DSteady;
    }

    struct DanceSyncSample
    {
        std::uint64_t motionUuidHash = 0u;
        std::uint32_t phaseBucket200ms = 0u;
    };

    struct DanceSyncSummary
    {
        std::uint32_t sampledAvatars = 0u;
        std::uint32_t withActiveMotion = 0u;
        std::uint32_t sameMotionAvatars = 0u;   // avatars in a motion group of size >= 2
        std::uint32_t syncedPhaseAvatars = 0u;  // avatars in a (motion, phase200ms) group of size >= 2
        std::uint32_t topMotionGroupSize = 0u;
        std::uint32_t topSyncedGroupSize = 0u;
        std::uint32_t uniqueMotions = 0u;

        double sameMotionPct() const noexcept
        {
            return (sampledAvatars > 0u)
                ? (100.0 * static_cast<double>(sameMotionAvatars) / static_cast<double>(sampledAvatars))
                : 0.0;
        }

        double syncedPhasePct() const noexcept
        {
            return (sampledAvatars > 0u)
                ? (100.0 * static_cast<double>(syncedPhaseAvatars) / static_cast<double>(sampledAvatars))
                : 0.0;
        }
    };

    inline DanceSyncSummary computeDanceSyncStats(
        const DanceSyncSample* samples,
        std::size_t count)
    {
        DanceSyncSummary out{};
        out.sampledAvatars = static_cast<std::uint32_t>(count);
        if (!samples || count == 0u)
        {
            return out;
        }

        std::unordered_map<std::uint64_t, std::uint32_t> motionCounts;
        std::unordered_map<std::uint64_t, std::uint32_t> syncedCounts;
        motionCounts.reserve(count);
        syncedCounts.reserve(count);

        for (std::size_t i = 0u; i < count; ++i)
        {
            const std::uint64_t mh = samples[i].motionUuidHash;
            if (mh == 0u)
            {
                continue;
            }
            ++out.withActiveMotion;
            ++motionCounts[mh];

            const std::uint64_t pairKey =
                (mh * 0x9E3779B97F4A7C15ULL) ^
                (static_cast<std::uint64_t>(samples[i].phaseBucket200ms) + 0x517CC1B727220A95ULL);
            ++syncedCounts[pairKey];
        }

        out.uniqueMotions = static_cast<std::uint32_t>(motionCounts.size());
        for (const auto& kv : motionCounts)
        {
            if (kv.second >= 2u)
            {
                out.sameMotionAvatars += kv.second;
            }
            if (kv.second > out.topMotionGroupSize)
            {
                out.topMotionGroupSize = kv.second;
            }
        }
        for (const auto& kv : syncedCounts)
        {
            if (kv.second >= 2u)
            {
                out.syncedPhaseAvatars += kv.second;
            }
            if (kv.second > out.topSyncedGroupSize)
            {
                out.topSyncedGroupSize = kv.second;
            }
        }
        return out;
    }

    struct Step0HarvestFrameSample
    {
        std::uint32_t near3dCount = 0u;
        std::uint32_t transitionCount = 0u;
        std::uint32_t impostorSteadyCount = 0u;
        double near3dMs = 0.0;
        double transitionMs = 0.0;
        double impostorSteadyMs = 0.0;
        double rigMapMs = 0.0;
        double arenaMs = 0.0;
        std::uint32_t avatarOpaqueDraws = 0u;
        std::uint32_t avatarAlphaDraws = 0u;
        std::uint32_t avatarImpostorDraws = 0u;
        std::uint32_t worldOpaqueDraws = 0u;
        std::uint32_t worldAlphaDraws = 0u;
        bool hasDanceSync = false;
        DanceSyncSummary danceSync{};
    };

    struct Step0GpuFrameSample
    {
        bool skinOnAsyncCompute = false;
        double gpuSkinGfxMs = 0.0;
        double gpuAsyncCompPreMs = 0.0;
        double gpuImpostorBakeMs = 0.0;
        std::uint32_t skinVerts = 0u;
        std::uint32_t skinSubJobs = 0u;
        std::uint32_t impostorBakesSubmitted = 0u;
    };

    struct Step0WindowSummary
    {
        std::uint32_t harvestFrames = 0u;
        double near3dAvgCount = 0.0;
        double near3dAvgMs = 0.0;
        double near3dMaxMs = 0.0;
        double transAvgCount = 0.0;
        double transAvgMs = 0.0;
        double transMaxMs = 0.0;
        double impAvgCount = 0.0;
        double impAvgMs = 0.0;
        double impMaxMs = 0.0;
        double rigMapAvgMs = 0.0;
        double rigMapMaxMs = 0.0;
        double arenaAvgMs = 0.0;
        double avOpqAvg = 0.0;
        double avAlpAvg = 0.0;
        double avImpAvg = 0.0;
        double worldOpqAvg = 0.0;
        double worldAlpAvg = 0.0;

        std::uint32_t gpuSkinGfxFrames = 0u;
        double gpuSkinGfxAvgMs = 0.0;
        double gpuSkinGfxMaxMs = 0.0;
        double gpuSkinGfxMsPerMVert = 0.0;
        std::uint32_t gpuSkinAcFrames = 0u;
        double gpuSkinAcAvgMs = 0.0;
        double gpuSkinVertsAvg = 0.0;

        std::uint32_t impBakeGpuFrames = 0u;
        std::uint32_t impBakeTotalAvatars = 0u;
        double impBakeGpuAvgMs = 0.0;
        double impBakeGpuMaxMs = 0.0;

        bool hasDanceSync = false;
        DanceSyncSummary lastDanceSync{};
    };

    class Step0CrowdTelemetryAggregator
    {
    public:
        void recordHarvest(const Step0HarvestFrameSample& s) noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            ++mHarvestFrames;
            mNear3dCountSum += s.near3dCount;
            mNear3dMsSum += s.near3dMs;
            mNear3dMsMax = std::max(mNear3dMsMax, s.near3dMs);
            mTransCountSum += s.transitionCount;
            mTransMsSum += s.transitionMs;
            mTransMsMax = std::max(mTransMsMax, s.transitionMs);
            mImpCountSum += s.impostorSteadyCount;
            mImpMsSum += s.impostorSteadyMs;
            mImpMsMax = std::max(mImpMsMax, s.impostorSteadyMs);
            mRigMapMsSum += s.rigMapMs;
            mRigMapMsMax = std::max(mRigMapMsMax, s.rigMapMs);
            mArenaMsSum += s.arenaMs;
            mAvOpqSum += s.avatarOpaqueDraws;
            mAvAlpSum += s.avatarAlphaDraws;
            mAvImpSum += s.avatarImpostorDraws;
            mWorldOpqSum += s.worldOpaqueDraws;
            mWorldAlpSum += s.worldAlphaDraws;
            if (s.hasDanceSync)
            {
                mHasDanceSync = true;
                mLastDanceSync = s.danceSync;
            }
        }

        void recordGpu(const Step0GpuFrameSample& g) noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            ++mGpuFrames;
            mSkinVertsSum += g.skinVerts;
            if (!g.skinOnAsyncCompute && g.gpuSkinGfxMs > 0.0)
            {
                ++mGpuSkinGfxFrames;
                mGpuSkinGfxMsSum += g.gpuSkinGfxMs;
                mGpuSkinGfxMsMax = std::max(mGpuSkinGfxMsMax, g.gpuSkinGfxMs);
                mGpuSkinGfxVertsSum += g.skinVerts;
            }
            else if (g.skinOnAsyncCompute && g.gpuAsyncCompPreMs > 0.0)
            {
                ++mGpuSkinAcFrames;
                mGpuSkinAcMsSum += g.gpuAsyncCompPreMs;
            }
            if (g.gpuImpostorBakeMs > 0.0)
            {
                ++mImpBakeGpuFrames;
                mImpBakeGpuMsSum += g.gpuImpostorBakeMs;
                mImpBakeGpuMsMax = std::max(mImpBakeGpuMsMax, g.gpuImpostorBakeMs);
            }
            mImpBakeAvatarsSum += g.impostorBakesSubmitted;
        }

        Step0WindowSummary consumeSummary() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            Step0WindowSummary out{};
            out.harvestFrames = mHarvestFrames;
            if (mHarvestFrames > 0u)
            {
                const double inv = 1.0 / static_cast<double>(mHarvestFrames);
                out.near3dAvgCount = static_cast<double>(mNear3dCountSum) * inv;
                out.near3dAvgMs = mNear3dMsSum * inv;
                out.near3dMaxMs = mNear3dMsMax;
                out.transAvgCount = static_cast<double>(mTransCountSum) * inv;
                out.transAvgMs = mTransMsSum * inv;
                out.transMaxMs = mTransMsMax;
                out.impAvgCount = static_cast<double>(mImpCountSum) * inv;
                out.impAvgMs = mImpMsSum * inv;
                out.impMaxMs = mImpMsMax;
                out.rigMapAvgMs = mRigMapMsSum * inv;
                out.rigMapMaxMs = mRigMapMsMax;
                out.arenaAvgMs = mArenaMsSum * inv;
                out.avOpqAvg = static_cast<double>(mAvOpqSum) * inv;
                out.avAlpAvg = static_cast<double>(mAvAlpSum) * inv;
                out.avImpAvg = static_cast<double>(mAvImpSum) * inv;
                out.worldOpqAvg = static_cast<double>(mWorldOpqSum) * inv;
                out.worldAlpAvg = static_cast<double>(mWorldAlpSum) * inv;
            }
            out.gpuSkinGfxFrames = mGpuSkinGfxFrames;
            if (mGpuSkinGfxFrames > 0u)
            {
                out.gpuSkinGfxAvgMs = mGpuSkinGfxMsSum / static_cast<double>(mGpuSkinGfxFrames);
                out.gpuSkinGfxMaxMs = mGpuSkinGfxMsMax;
                if (mGpuSkinGfxVertsSum > 0u)
                {
                    out.gpuSkinGfxMsPerMVert =
                        (mGpuSkinGfxMsSum * 1000000.0) / static_cast<double>(mGpuSkinGfxVertsSum);
                }
            }
            out.gpuSkinAcFrames = mGpuSkinAcFrames;
            if (mGpuSkinAcFrames > 0u)
            {
                out.gpuSkinAcAvgMs = mGpuSkinAcMsSum / static_cast<double>(mGpuSkinAcFrames);
            }
            if (mGpuFrames > 0u)
            {
                out.gpuSkinVertsAvg = static_cast<double>(mSkinVertsSum) / static_cast<double>(mGpuFrames);
            }
            out.impBakeGpuFrames = mImpBakeGpuFrames;
            out.impBakeTotalAvatars = mImpBakeAvatarsSum;
            if (mImpBakeGpuFrames > 0u)
            {
                out.impBakeGpuAvgMs = mImpBakeGpuMsSum / static_cast<double>(mImpBakeGpuFrames);
                out.impBakeGpuMaxMs = mImpBakeGpuMsMax;
            }
            out.hasDanceSync = mHasDanceSync;
            out.lastDanceSync = mLastDanceSync;

            resetLocked();
            return out;
        }

        void reset() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            resetLocked();
        }

    private:
        void resetLocked() noexcept
        {
            mHarvestFrames = 0u;
            mNear3dCountSum = 0u;
            mTransCountSum = 0u;
            mImpCountSum = 0u;
            mNear3dMsSum = 0.0;
            mNear3dMsMax = 0.0;
            mTransMsSum = 0.0;
            mTransMsMax = 0.0;
            mImpMsSum = 0.0;
            mImpMsMax = 0.0;
            mRigMapMsSum = 0.0;
            mRigMapMsMax = 0.0;
            mArenaMsSum = 0.0;
            mAvOpqSum = 0u;
            mAvAlpSum = 0u;
            mAvImpSum = 0u;
            mWorldOpqSum = 0u;
            mWorldAlpSum = 0u;
            mGpuFrames = 0u;
            mSkinVertsSum = 0u;
            mGpuSkinGfxFrames = 0u;
            mGpuSkinGfxMsSum = 0.0;
            mGpuSkinGfxMsMax = 0.0;
            mGpuSkinGfxVertsSum = 0u;
            mGpuSkinAcFrames = 0u;
            mGpuSkinAcMsSum = 0.0;
            mImpBakeGpuFrames = 0u;
            mImpBakeAvatarsSum = 0u;
            mImpBakeGpuMsSum = 0.0;
            mImpBakeGpuMsMax = 0.0;
            mHasDanceSync = false;
            mLastDanceSync = {};
        }

        std::mutex mMutex;
        std::uint32_t mHarvestFrames = 0u;
        std::uint64_t mNear3dCountSum = 0u;
        std::uint64_t mTransCountSum = 0u;
        std::uint64_t mImpCountSum = 0u;
        double mNear3dMsSum = 0.0;
        double mNear3dMsMax = 0.0;
        double mTransMsSum = 0.0;
        double mTransMsMax = 0.0;
        double mImpMsSum = 0.0;
        double mImpMsMax = 0.0;
        double mRigMapMsSum = 0.0;
        double mRigMapMsMax = 0.0;
        double mArenaMsSum = 0.0;
        std::uint64_t mAvOpqSum = 0u;
        std::uint64_t mAvAlpSum = 0u;
        std::uint64_t mAvImpSum = 0u;
        std::uint64_t mWorldOpqSum = 0u;
        std::uint64_t mWorldAlpSum = 0u;
        std::uint32_t mGpuFrames = 0u;
        std::uint64_t mSkinVertsSum = 0u;
        std::uint32_t mGpuSkinGfxFrames = 0u;
        double mGpuSkinGfxMsSum = 0.0;
        double mGpuSkinGfxMsMax = 0.0;
        std::uint64_t mGpuSkinGfxVertsSum = 0u;
        std::uint32_t mGpuSkinAcFrames = 0u;
        double mGpuSkinAcMsSum = 0.0;
        std::uint32_t mImpBakeGpuFrames = 0u;
        std::uint32_t mImpBakeAvatarsSum = 0u;
        double mImpBakeGpuMsSum = 0.0;
        double mImpBakeGpuMsMax = 0.0;
        bool mHasDanceSync = false;
        DanceSyncSummary mLastDanceSync{};
    };

    inline Step0CrowdTelemetryAggregator& step0CrowdTelemetry() noexcept
    {
        static Step0CrowdTelemetryAggregator sAgg{};
        return sAgg;
    }

    inline Step0HarvestFrameSample& pendingStep0HarvestSample() noexcept
    {
        static thread_local Step0HarvestFrameSample sPending{};
        return sPending;
    }
} // namespace firedodo_d3d12_crowd_step0
