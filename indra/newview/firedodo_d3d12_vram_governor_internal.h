// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Paket B (ARCH C1 + Gap G7/G9): Unified VRAM Governor, hard texRes overshoot
// admission brake + accelerated pressure mip-trim policy, and eviction rescue
// damping tracker to prevent evict->reupload thrashing and WDDM PCIe demotion.
// Pure STL header so standalone C++ unit tests compile and verify every path.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

namespace firedodo_d3d12_vram_governor
{
    enum class VramGovernorLevel : std::uint8_t
    {
        Normal = 0u,
        Elevated = 1u,
        Severe = 2u,
        Critical = 3u,
    };

    struct UnifiedVramInputs
    {
        std::uint64_t dxgiLocalBudgetBytes = 0u;
        std::uint64_t dxgiLocalUsageBytes = 0u;
        std::uint64_t dxgiNonLocalBudgetBytes = 0u;
        std::uint64_t dxgiNonLocalUsageBytes = 0u;
        std::uint64_t dxgiNonLocalBaselineBytes = 0u;
        std::uint64_t worldTexResidentBytes = 0u;
        std::uint64_t worldTexSlabBackedBytes = 0u;
        std::uint64_t worldTexBudgetTargetBytes = 0u;
        std::uint64_t staticArenaBytes = 0u;
        std::uint64_t riggedArenaBytes = 0u;
        std::uint64_t rtDepthBytes = 0u;
        std::uint64_t uploadRingBytes = 0u;
        std::uint64_t bufferFactorySparesBytes = 0u;
        bool subtractUploadRingsFromDemotion = true;
    };

    struct UnifiedVramDecision
    {
        VramGovernorLevel level = VramGovernorLevel::Normal;
        bool nonLocalDemotionDetected = false;
        bool usedNetNonLocalForDemotion = true;
        std::uint64_t nonLocalEffectiveBytes = 0u;
        std::uint64_t nonLocalBaselineBytes = 0u;
        std::uint64_t worldOvershootBytes = 0u;
        std::uint64_t totalAccountedBytes = 0u;
        std::uint32_t recommendedMaxDim = 2048u;
        std::uint32_t stagingMaxItems = 24u;
        std::uint64_t stagingMaxBytes = 8ull * 1024ull * 1024ull;
        double stagingMaxWallMs = 0.75;
        std::uint32_t pressureTrimCadenceMask = 15u;
        std::uint32_t pressureTrimMaxTextures = 4u;
        std::uint64_t pressureTrimMaxNewBytes = 8ull * 1024ull * 1024ull;
        bool pressureTrimAllowDrawnSevere = false;
        bool forceBufferFactorySevereCap = false;
    };

    inline constexpr std::uint64_t kMiB = 1024ull * 1024ull;
    inline constexpr std::uint64_t kGiB = 1024ull * kMiB;
    inline constexpr std::uint64_t kLargeGpuBudgetThresholdBytes = 11ull * kGiB;
    inline constexpr std::uint64_t kNonLocalDemotionSurgeBytes = 128ull * kMiB;
    inline constexpr std::uint64_t kNonLocalBaselineCalmUsagePct = 75u;
    inline constexpr std::uint32_t kNonLocalBaselineLowerConfirmSamples = 3u;
    inline constexpr std::uint64_t kOvershootElevatedBytes = 128ull * kMiB;
    inline constexpr std::uint64_t kOvershootSevereBytes = 384ull * kMiB;
    inline constexpr std::uint64_t kOvershootCriticalBytes = 640ull * kMiB;
    // Textures above their target are no shortage in themselves: the target leaves up to 2 GiB free, and the clean-up
    // brings them back to it in its own time. The levels cost sharpness, bodies and spare buffers, so they count only
    // what is missing from this much free memory: one step at 1280 MiB free, the next at 1024, the last at 768.
    inline constexpr std::uint64_t kOvershootFreeFloorBytes = 1408ull * kMiB;

    inline constexpr std::uint64_t computeNetNonLocalBytes(
        std::uint64_t dxgiNonLocalUsageBytes,
        std::uint64_t trackedUploadAndReadbackBytes) noexcept
    {
        return (dxgiNonLocalUsageBytes > trackedUploadAndReadbackBytes)
            ? (dxgiNonLocalUsageBytes - trackedUploadAndReadbackBytes)
            : 0u;
    }

    // Tracks the non-local DXGI memory baseline after subtracting our own tracked upload/readback
    // rings. While local VRAM usage is calm (< 75%), non-local growth cannot be WDDM local-VRAM
    // demotion, so the baseline follows world-startup and steady-state non-local allocations.
    // Once local VRAM reaches >= 75%, the baseline freezes so genuine WDDM demotion surges
    // (>= 128 MiB at >= 82% local usage) are still detected without false alarms.
    class NonLocalBaselineTracker
    {
    public:
        void reset() noexcept
        {
            mBaselineBytes = 0u;
            mCalmLowerStreak = 0u;
            mCalmLowerMaxBytes = 0u;
        }

        std::uint64_t baselineBytes() const noexcept
        {
            return mBaselineBytes;
        }

        std::uint64_t update(
            bool worldStarted,
            std::uint64_t dxgiLocalBudgetBytes,
            std::uint64_t dxgiLocalUsageBytes,
            std::uint64_t dxgiNonLocalUsageBytes,
            std::uint64_t trackedUploadAndReadbackBytes) noexcept
        {
            if (!worldStarted)
            {
                reset();
                return 0u;
            }
            if (dxgiNonLocalUsageBytes == 0u)
            {
                return mBaselineBytes;
            }
            const std::uint64_t netBytes =
                computeNetNonLocalBytes(dxgiNonLocalUsageBytes, trackedUploadAndReadbackBytes);
            const bool localCalm =
                (dxgiLocalBudgetBytes == 0u) ||
                (((dxgiLocalUsageBytes * 100u) / dxgiLocalBudgetBytes) < kNonLocalBaselineCalmUsagePct);
            if (localCalm)
            {
                if (netBytes >= mBaselineBytes)
                {
                    if (netBytes > 0u)
                    {
                        mBaselineBytes = netBytes;
                    }
                    mCalmLowerStreak = 0u;
                    mCalmLowerMaxBytes = 0u;
                }
                else if (netBytes > 0u)
                {
                    // Require consecutive calm samples before lowering the baseline so a single
                    // stale DXGI snapshot right after an upload-ring grow cannot drag it down.
                    mCalmLowerMaxBytes = std::max(mCalmLowerMaxBytes, netBytes);
                    ++mCalmLowerStreak;
                    if (mCalmLowerStreak >= kNonLocalBaselineLowerConfirmSamples)
                    {
                        mBaselineBytes = mCalmLowerMaxBytes;
                        mCalmLowerStreak = 0u;
                        mCalmLowerMaxBytes = 0u;
                    }
                }
            }
            else
            {
                mCalmLowerStreak = 0u;
                mCalmLowerMaxBytes = 0u;
                if (mBaselineBytes == 0u && netBytes > 0u)
                {
                    mBaselineBytes = netBytes;
                }
            }
            return mBaselineBytes;
        }

    private:
        std::uint64_t mBaselineBytes = 0u;
        std::uint32_t mCalmLowerStreak = 0u;
        std::uint64_t mCalmLowerMaxBytes = 0u;
    };

    inline UnifiedVramDecision evaluateUnifiedVramGovernor(const UnifiedVramInputs& in) noexcept
    {
        UnifiedVramDecision out{};
        const std::uint64_t effectiveWorld = std::max(in.worldTexResidentBytes, in.worldTexSlabBackedBytes);
        out.worldOvershootBytes =
            (in.worldTexBudgetTargetBytes > 0u && effectiveWorld > in.worldTexBudgetTargetBytes)
                ? (effectiveWorld - in.worldTexBudgetTargetBytes)
                : 0u;
        out.totalAccountedBytes =
            effectiveWorld + in.staticArenaBytes + in.riggedArenaBytes +
            in.rtDepthBytes + in.uploadRingBytes + in.bufferFactorySparesBytes;

        out.usedNetNonLocalForDemotion = in.subtractUploadRingsFromDemotion;
        out.nonLocalEffectiveBytes = in.subtractUploadRingsFromDemotion
            ? computeNetNonLocalBytes(in.dxgiNonLocalUsageBytes, in.uploadRingBytes)
            : in.dxgiNonLocalUsageBytes;
        out.nonLocalBaselineBytes = in.dxgiNonLocalBaselineBytes;

        if (in.dxgiLocalBudgetBytes == 0u)
        {
            if (out.worldOvershootBytes >= kOvershootCriticalBytes)
            {
                out.level = VramGovernorLevel::Critical;
            }
            else if (out.worldOvershootBytes >= kOvershootSevereBytes)
            {
                out.level = VramGovernorLevel::Severe;
            }
            else if (out.worldOvershootBytes >= kOvershootElevatedBytes)
            {
                out.level = VramGovernorLevel::Elevated;
            }
        }
        else
        {
            const bool isLargeGpu = (in.dxgiLocalBudgetBytes >= kLargeGpuBudgetThresholdBytes);
            const std::uint64_t headroom = (in.dxgiLocalBudgetBytes > in.dxgiLocalUsageBytes)
                ? (in.dxgiLocalBudgetBytes - in.dxgiLocalUsageBytes)
                : 0u;
            const std::uint64_t usagePct =
                (in.dxgiLocalUsageBytes * 100u) / in.dxgiLocalBudgetBytes;
            const std::uint64_t shortBytes = (headroom < kOvershootFreeFloorBytes)
                ? std::min(out.worldOvershootBytes, kOvershootFreeFloorBytes - headroom)
                : 0u;
            const std::uint64_t nonLocalGrowth =
                (in.dxgiNonLocalBaselineBytes > 0u && out.nonLocalEffectiveBytes > in.dxgiNonLocalBaselineBytes)
                    ? (out.nonLocalEffectiveBytes - in.dxgiNonLocalBaselineBytes)
                    : 0u;
            out.nonLocalDemotionDetected =
                (usagePct >= 82u) && (nonLocalGrowth >= kNonLocalDemotionSurgeBytes);

            // Round 113 + Round 125 (Granskning 3.3): separate large-GPU Elevated (< 896 MiB free)
            // from the 1152 MiB steady-state texture safety margin (+256 MiB buffer = 2 tiled atlas
            // slices) so a full texture cache stays 0% Elevated/Severe without weakening Severe (768 MiB).
            const std::uint64_t elevatedHeadroom = isLargeGpu ? (896ull * kMiB) : (768ull * kMiB);
            const std::uint64_t severeHeadroom = isLargeGpu ? (768ull * kMiB) : (512ull * kMiB);
            const std::uint64_t criticalHeadroom = isLargeGpu ? (512ull * kMiB) : (384ull * kMiB);
            const std::uint64_t elevatedUsagePct = isLargeGpu ? 94u : 90u;
            const std::uint64_t severeUsagePct = isLargeGpu ? 96u : 93u;
            const std::uint64_t criticalUsagePct = isLargeGpu ? 98u : 96u;

            const bool isCritical =
                (headroom < criticalHeadroom) ||
                (usagePct >= criticalUsagePct) ||
                (shortBytes >= kOvershootCriticalBytes) ||
                (out.nonLocalDemotionDetected &&
                 (usagePct >= severeUsagePct || out.worldOvershootBytes >= kOvershootSevereBytes));

            const bool isSevere =
                isCritical ||
                (headroom < severeHeadroom) ||
                (usagePct >= severeUsagePct) ||
                (shortBytes >= kOvershootSevereBytes) ||
                out.nonLocalDemotionDetected;

            const bool isElevated =
                isSevere ||
                (headroom < elevatedHeadroom) ||
                (usagePct >= elevatedUsagePct) ||
                (shortBytes >= kOvershootElevatedBytes);

            if (isCritical)
            {
                out.level = VramGovernorLevel::Critical;
            }
            else if (isSevere)
            {
                out.level = VramGovernorLevel::Severe;
            }
            else if (isElevated)
            {
                out.level = VramGovernorLevel::Elevated;
            }
        }

        switch (out.level)
        {
        case VramGovernorLevel::Normal:
            out.recommendedMaxDim = 2048u;
            out.stagingMaxItems = 24u;
            out.stagingMaxBytes = 8ull * kMiB;
            out.stagingMaxWallMs = 0.75;
            out.pressureTrimCadenceMask = 15u;
            out.pressureTrimMaxTextures = 4u;
            out.pressureTrimMaxNewBytes = 8ull * kMiB;
            out.pressureTrimAllowDrawnSevere = false;
            out.forceBufferFactorySevereCap = false;
            break;
        case VramGovernorLevel::Elevated:
            out.recommendedMaxDim = 1024u;
            out.stagingMaxItems = 14u;
            out.stagingMaxBytes = 5ull * kMiB;
            out.stagingMaxWallMs = 0.65;
            out.pressureTrimCadenceMask = 7u;
            out.pressureTrimMaxTextures = 8u;
            out.pressureTrimMaxNewBytes = 14ull * kMiB;
            out.pressureTrimAllowDrawnSevere = false;
            out.forceBufferFactorySevereCap = false;
            break;
        case VramGovernorLevel::Severe:
            out.recommendedMaxDim = 512u;
            out.stagingMaxItems = 6u;
            out.stagingMaxBytes = 2ull * kMiB;
            out.stagingMaxWallMs = 0.45;
            out.pressureTrimCadenceMask = 3u;
            out.pressureTrimMaxTextures = 16u;
            out.pressureTrimMaxNewBytes = 24ull * kMiB;
            out.pressureTrimAllowDrawnSevere = true;
            out.forceBufferFactorySevereCap = true;
            break;
        case VramGovernorLevel::Critical:
            out.recommendedMaxDim = 512u;
            out.stagingMaxItems = 2u;
            out.stagingMaxBytes = 1ull * kMiB;
            out.stagingMaxWallMs = 0.30;
            out.pressureTrimCadenceMask = 1u;
            out.pressureTrimMaxTextures = 24u;
            out.pressureTrimMaxNewBytes = 32ull * kMiB;
            out.pressureTrimAllowDrawnSevere = true;
            out.forceBufferFactorySevereCap = true;
            break;
        }
        return out;
    }

    // Gap G9: Eviction rescue & re-upload damping tracker.
    // Prevents an evicted texture that was immediately re-uploaded from being
    // re-evicted in an endless thrash loop; forces mip-trimming instead of eviction.
    class EvictionRescueTracker
    {
    public:
        static constexpr std::uint64_t kBaseRescueGraceFrames = 900u;
        static constexpr std::uint64_t kEscalatedRescueGraceFrames = 1800u;
        static constexpr std::uint64_t kEmergencyImmunityFrames = 300u;

        void noteReuploadAfterEviction(std::uint64_t key, std::uint64_t frame) noexcept
        {
            if (key == 0u) return;
            auto& bucket = bucketFor(key);
            Entry* victim = &bucket.front();
            for (auto& e : bucket)
            {
                if (e.key == key)
                {
                    const std::uint32_t nextHits = (e.reuploadHits < 255u) ? (e.reuploadHits + 1u) : 255u;
                    const std::uint64_t grace = (nextHits >= 2u) ? kEscalatedRescueGraceFrames : kBaseRescueGraceFrames;
                    e.reuploadHits = static_cast<std::uint8_t>(nextHits);
                    e.rescueStartFrame = frame;
                    e.rescueUntilFrame = frame + grace;
                    mHotReuploadEvents.fetch_add(1u, std::memory_order_relaxed);
                    return;
                }
                if (e.key == 0u || frame >= e.rescueUntilFrame ||
                    (victim->key != 0u && e.rescueUntilFrame < victim->rescueUntilFrame))
                {
                    victim = &e;
                }
            }
            *victim = Entry{key, frame, frame + kBaseRescueGraceFrames, 1u};
            mHotReuploadEvents.fetch_add(1u, std::memory_order_relaxed);
        }

        bool isProtectedFromEviction(
            std::uint64_t key,
            std::uint64_t curFrame,
            bool allowEmergencyTier) noexcept
        {
            if (key == 0u) return false;
            const auto& bucket = bucketFor(key);
            for (const auto& e : bucket)
            {
                if (e.key != key) continue;
                if (curFrame < e.rescueStartFrame || curFrame >= e.rescueUntilFrame)
                {
                    return false;
                }
                if (!allowEmergencyTier)
                {
                    mRescuesBlockedEviction.fetch_add(1u, std::memory_order_relaxed);
                    return true;
                }
                // Under emergency VRAM pressure, still protect freshly re-uploaded keys for
                // kEmergencyImmunityFrames (or longer if repeatedly thrashed) to break ping-pong.
                const std::uint64_t immFrames =
                    (e.reuploadHits >= 2u) ? (kEmergencyImmunityFrames * 2u) : kEmergencyImmunityFrames;
                if (curFrame - e.rescueStartFrame < immFrames)
                {
                    mRescuesBlockedEviction.fetch_add(1u, std::memory_order_relaxed);
                    return true;
                }
                return false;
            }
            return false;
        }

        void clear() noexcept
        {
            mBuckets.fill({});
        }

        std::uint64_t rescuesBlockedEviction() const noexcept
        {
            return mRescuesBlockedEviction.load(std::memory_order_relaxed);
        }

        std::uint64_t hotReuploadEvents() const noexcept
        {
            return mHotReuploadEvents.load(std::memory_order_relaxed);
        }

    private:
        struct Entry
        {
            std::uint64_t key = 0u;
            std::uint64_t rescueStartFrame = 0u;
            std::uint64_t rescueUntilFrame = 0u;
            std::uint8_t reuploadHits = 0u;
        };
        using Bucket = std::array<Entry, 4u>;
        std::array<Bucket, 1024u> mBuckets{};
        std::atomic<std::uint64_t> mRescuesBlockedEviction{0u};
        std::atomic<std::uint64_t> mHotReuploadEvents{0u};

        Bucket& bucketFor(std::uint64_t key) noexcept
        {
            return mBuckets[(key ^ (key >> 27u) ^ (key >> 49u)) & (mBuckets.size() - 1u)];
        }
    };

    // R93 (Gap G9): Pre-eviction two-stage probation & rescue grace window.
    // During non-emergency budget/proactive sweeps, a victim texture is first marked on probation
    // for kProbationGraceFrames (~1.5-3s) while remaining resident with zero descriptor churn.
    // If drawn again during grace, it is rescued in-place (saving full CPU/BCn/GPU re-upload);
    // under emergency/low-headroom VRAM pressure probation is bypassed immediately.
    class EvictionProbationTracker
    {
    public:
        static constexpr std::uint64_t kProbationGraceFrames = 90u;
        static constexpr std::uint64_t kRescuedCooldownFrames = 450u;

        enum class Decision : std::uint8_t
        {
            MarkProbation = 0u,
            HoldInGrace = 1u,
            RescuedByReuse = 2u,
            AllowEvict = 3u
        };

        Decision evaluateCandidate(
            std::uint64_t key,
            std::uint64_t curFrame,
            std::uint64_t lastActiveFrame,
            std::uint64_t physBytes,
            bool bypassForEmergency) noexcept
        {
            if (key == 0u)
            {
                return Decision::AllowEvict;
            }
            auto& bucket = bucketFor(key);
            Entry* existing = nullptr;
            Entry* victim = &bucket.front();
            for (auto& e : bucket)
            {
                if (e.key == key)
                {
                    existing = &e;
                    break;
                }
                if (e.key == 0u)
                {
                    victim = &e;
                }
                else if (victim->key != 0u && e.markedFrame < victim->markedFrame)
                {
                    victim = &e;
                }
            }

            if (bypassForEmergency)
            {
                if (existing)
                {
                    *existing = Entry{};
                }
                return Decision::AllowEvict;
            }

            if (existing)
            {
                if (existing->cooldownUntilFrame > 0u)
                {
                    if (curFrame < existing->cooldownUntilFrame)
                    {
                        return Decision::HoldInGrace;
                    }
                    // Cooldown expired: start fresh probation if still cold.
                    existing->markedFrame = curFrame;
                    existing->markedRefFrame = lastActiveFrame;
                    existing->cooldownUntilFrame = 0u;
                    mMarkedCount.fetch_add(1u, std::memory_order_relaxed);
                    return Decision::MarkProbation;
                }
                if (lastActiveFrame > existing->markedRefFrame)
                {
                    existing->markedFrame = curFrame;
                    existing->markedRefFrame = lastActiveFrame;
                    existing->cooldownUntilFrame = curFrame + kRescuedCooldownFrames;
                    mRescuedCount.fetch_add(1u, std::memory_order_relaxed);
                    mRescuedSavedBytes.fetch_add(physBytes, std::memory_order_relaxed);
                    return Decision::RescuedByReuse;
                }
                if (curFrame >= existing->markedFrame &&
                    (curFrame - existing->markedFrame) < kProbationGraceFrames)
                {
                    return Decision::HoldInGrace;
                }
                *existing = Entry{};
                mExpiredEvictCount.fetch_add(1u, std::memory_order_relaxed);
                return Decision::AllowEvict;
            }

            *victim = Entry{key, curFrame, lastActiveFrame, 0u};
            mMarkedCount.fetch_add(1u, std::memory_order_relaxed);
            return Decision::MarkProbation;
        }

        void clear() noexcept
        {
            mBuckets.fill({});
        }

        std::uint64_t markedCount() const noexcept
        {
            return mMarkedCount.load(std::memory_order_relaxed);
        }

        std::uint64_t rescuedCount() const noexcept
        {
            return mRescuedCount.load(std::memory_order_relaxed);
        }

        std::uint64_t rescuedSavedBytes() const noexcept
        {
            return mRescuedSavedBytes.load(std::memory_order_relaxed);
        }

        std::uint64_t expiredEvictCount() const noexcept
        {
            return mExpiredEvictCount.load(std::memory_order_relaxed);
        }

    private:
        struct Entry
        {
            std::uint64_t key = 0u;
            std::uint64_t markedFrame = 0u;
            std::uint64_t markedRefFrame = 0u;
            std::uint64_t cooldownUntilFrame = 0u;
        };
        using Bucket = std::array<Entry, 4u>;
        std::array<Bucket, 2048u> mBuckets{};
        std::atomic<std::uint64_t> mMarkedCount{0u};
        std::atomic<std::uint64_t> mRescuedCount{0u};
        std::atomic<std::uint64_t> mRescuedSavedBytes{0u};
        std::atomic<std::uint64_t> mExpiredEvictCount{0u};

        Bucket& bucketFor(std::uint64_t key) noexcept
        {
            return mBuckets[(key ^ (key >> 23u) ^ (key >> 45u)) & (mBuckets.size() - 1u)];
        }
    };

    struct PublishedGovernorAtomics
    {
        std::atomic<std::uint32_t> level{0u};
        std::atomic<std::uint32_t> nonLocalDemote{0u};
        std::atomic<std::uint32_t> netNonLocalMode{1u};
        std::atomic<std::uint64_t> nonLocalEffectiveBytes{0u};
        std::atomic<std::uint64_t> nonLocalBaselineBytes{0u};
        std::atomic<std::uint64_t> worldOvershootBytes{0u};
        std::atomic<std::uint32_t> stagingMaxItems{24u};
        std::atomic<std::uint64_t> stagingMaxBytes{8ull * kMiB};
        std::atomic<std::uint32_t> stagingMaxWallUs{750u};
        std::atomic<std::uint32_t> pressureTrimCadenceMask{15u};
        std::atomic<std::uint32_t> pressureTrimMaxTextures{4u};
        std::atomic<std::uint64_t> pressureTrimMaxNewBytes{8ull * kMiB};
        std::atomic<std::uint32_t> pressureTrimAllowDrawnSevere{0u};
        std::atomic<std::uint32_t> forceBufferFactorySevereCap{0u};

        void publish(const UnifiedVramDecision& d) noexcept
        {
            level.store(static_cast<std::uint32_t>(d.level), std::memory_order_relaxed);
            nonLocalDemote.store(d.nonLocalDemotionDetected ? 1u : 0u, std::memory_order_relaxed);
            netNonLocalMode.store(d.usedNetNonLocalForDemotion ? 1u : 0u, std::memory_order_relaxed);
            nonLocalEffectiveBytes.store(d.nonLocalEffectiveBytes, std::memory_order_relaxed);
            nonLocalBaselineBytes.store(d.nonLocalBaselineBytes, std::memory_order_relaxed);
            worldOvershootBytes.store(d.worldOvershootBytes, std::memory_order_relaxed);
            stagingMaxItems.store(d.stagingMaxItems, std::memory_order_relaxed);
            stagingMaxBytes.store(d.stagingMaxBytes, std::memory_order_relaxed);
            stagingMaxWallUs.store(static_cast<std::uint32_t>(d.stagingMaxWallMs * 1000.0), std::memory_order_relaxed);
            pressureTrimCadenceMask.store(d.pressureTrimCadenceMask, std::memory_order_relaxed);
            pressureTrimMaxTextures.store(d.pressureTrimMaxTextures, std::memory_order_relaxed);
            pressureTrimMaxNewBytes.store(d.pressureTrimMaxNewBytes, std::memory_order_relaxed);
            pressureTrimAllowDrawnSevere.store(d.pressureTrimAllowDrawnSevere ? 1u : 0u, std::memory_order_relaxed);
            forceBufferFactorySevereCap.store(d.forceBufferFactorySevereCap ? 1u : 0u, std::memory_order_relaxed);
        }

        void reset() noexcept
        {
            publish(UnifiedVramDecision{});
        }
    };

    inline PublishedGovernorAtomics sUnifiedVramGovernorAtomics{};
} // namespace firedodo_d3d12_vram_governor
