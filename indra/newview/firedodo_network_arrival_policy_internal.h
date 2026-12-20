// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_network_arrival_policy_internal.h
 * @brief Round 40: teleport arrival network budget lift and bounded one-shot InterestList recovery.
 *
 * Club tests R37-R39 showed two independent facts about avatars staying in the classic Linden body:
 * 1. The cutoff is not a 40 m radius: every avatar after ~#59-#66 in the initial teleport stream
 *    (including avatars 0.7-13.9 m behind the camera) missed static attachments, while Firedodo's
 *    4 ms / 12 ms per-frame message cap (FiredodoNetworkMaxFrameMs) backed up 441 packets across
 *    102 frames, delayed ACKs by seconds, and caused LLViewerThrottle to tighten bandwidth in all
 *    five club visits.
 * 2. When a simulator's initial interest-list burst still leaves multiple avatars stuck in
 *    announced-missing with not-sent attachments (and zero KillObject kills) after arrival settles,
 *    Second Life provides an official HTTP DELETE on the region's "InterestList" capability
 *    (LLViewerRegion::resetInterestList) to trigger a clean one-shot re-evaluation.
 *
 * Pure standard C++20 so compiled unit tests can include this header directly without viewer mocks.
 */

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace firedodo_network_arrival
{
    inline constexpr double kArrivalNetworkBoostWindowSec = 15.0;
    inline constexpr float kArrivalNetworkDefaultMs = 20.0f;
    inline constexpr float kArrivalNetworkCeilingMs = 60.0f;
    inline constexpr std::int32_t kBacklogNetworkBoostMinPackets = 32;
    inline constexpr float kBacklogNetworkCeilingMs = 24.0f;

    struct NetworkFrameBudget
    {
        float defaultMaxTimeSec = 0.004f;
        float maxTimeCeilingSec = 0.012f;
        bool boosted = false;
    };

    inline NetworkFrameBudget computeNetworkFrameBudget(
        float baseMaxMs,
        bool activeWorldRender,
        bool inTeleportOrArrival,
        std::int32_t bufferedPackets,
        float upstreamDefaultSec,
        float upstreamCeilingSec) noexcept
    {
        if (!activeWorldRender)
        {
            return NetworkFrameBudget{upstreamDefaultSec, upstreamCeilingSec, false};
        }
        const float clampedBaseMs = std::clamp(baseMaxMs, 1.0f, 50.0f);
        if (inTeleportOrArrival)
        {
            const float defMs = std::max(clampedBaseMs, kArrivalNetworkDefaultMs);
            const float ceilMs = std::max(clampedBaseMs * 3.0f, kArrivalNetworkCeilingMs);
            return NetworkFrameBudget{
                std::min(defMs * 0.001f, upstreamCeilingSec),
                std::min(ceilMs * 0.001f, upstreamCeilingSec),
                true};
        }
        if (bufferedPackets >= kBacklogNetworkBoostMinPackets)
        {
            const float ceilMs = std::max(clampedBaseMs * 3.0f, kBacklogNetworkCeilingMs);
            const float defMs = std::min(clampedBaseMs, ceilMs);
            return NetworkFrameBudget{
                std::min(defMs * 0.001f, upstreamCeilingSec),
                std::min(ceilMs * 0.001f, upstreamCeilingSec),
                true};
        }
        const float steadyCeilSec = std::min(clampedBaseMs * 0.001f * 3.0f, 0.012f);
        const float steadyDefSec = std::min(clampedBaseMs * 0.001f, steadyCeilSec);
        return NetworkFrameBudget{steadyDefSec, steadyCeilSec, false};
    }

    class ArrivalNetworkWindowTracker
    {
    public:
        bool isArrivalBoostActive(std::uint64_t regionHandle, bool teleporting, double nowSec) noexcept
        {
            if (teleporting)
            {
                if (regionHandle != 0u)
                {
                    mLastRegionHandle = regionHandle;
                }
                mArrivalWindowStartSec = nowSec;
                return true;
            }
            if (regionHandle != 0u && regionHandle != mLastRegionHandle)
            {
                mLastRegionHandle = regionHandle;
                mArrivalWindowStartSec = nowSec;
                return true;
            }
            if (mArrivalWindowStartSec < 0.0)
            {
                return false;
            }
            if (nowSec < mArrivalWindowStartSec)
            {
                mArrivalWindowStartSec = nowSec;
                return true;
            }
            return (nowSec - mArrivalWindowStartSec) <= kArrivalNetworkBoostWindowSec;
        }

        void reset() noexcept
        {
            mLastRegionHandle = 0u;
            mArrivalWindowStartSec = -1.0;
        }

    private:
        std::uint64_t mLastRegionHandle = 0u;
        double mArrivalWindowStartSec = -1.0;
    };

    inline constexpr double kInterestListMinArrivalAgeSec = 12.0;
    inline constexpr double kInterestListMaxArrivalAgeSec = 60.0;
    inline constexpr double kInterestListFollowupDelaySec = 15.0;
    inline constexpr float kInterestListMinAvatarAgeSec = 10.0f;
    inline constexpr std::uint32_t kInterestListMinStuckAvatars = 3u;
    inline constexpr std::uint32_t kInterestListMinMissingNotSentPerAvatar = 2u;
    // Round 43: let the initial club arrival storm settle (35 s) before spending the first
    // InterestList reset, and allow up to 3 cooldown-gated resets per region visit when fully
    // naked zero-root avatars (all announced attachments :not-sent, age >= 25 s) remain or arrive late.
    inline constexpr double kInterestListSettledArrivalAgeSec = 35.0;
    inline constexpr double kInterestListFollowupResetCooldownSec = 75.0;
    inline constexpr float kInterestListMinNakedAvatarAgeSec = 25.0f;
    inline constexpr std::uint32_t kInterestListMinNakedSimAttachments = 3u;
    inline constexpr std::uint32_t kInterestListMaxResetsPerRegion = 3u;
    // Round 44: per-avatar UUID attempt quota so avatars who teleport into a busy club later in
    // the evening (after the initial 3 resets) still get up to 2 recovery attempts with >=75 s
    // global cooldown, while a permanently broken avatar can never cause an infinite reset loop.
    inline constexpr std::uint8_t kInterestListMaxAttemptsPerAvatar = 2u;
    inline constexpr std::uint32_t kInterestListHardSafetyCapPerRegion = 24u;
    inline constexpr std::size_t kInterestListAvatarQuotaMaxTracked = 512u;

    class InterestListAvatarQuotaTracker
    {
    public:
        void resetForRegion(std::uint64_t regionHandle) noexcept
        {
            if (regionHandle != mRegionHandle)
            {
                mRegionHandle = regionHandle;
                mCount = 0u;
            }
        }

        std::uint8_t attemptsForAvatar(std::uint64_t avatarKey) const noexcept
        {
            if (avatarKey == 0u) return kInterestListMaxAttemptsPerAvatar;
            for (std::size_t i = 0u; i < mCount; ++i)
            {
                if (mEntries[i].key == avatarKey) return mEntries[i].attempts;
            }
            return 0u;
        }

        bool isAvatarEligible(std::uint64_t avatarKey) const noexcept
        {
            return avatarKey != 0u && attemptsForAvatar(avatarKey) < kInterestListMaxAttemptsPerAvatar;
        }

        void recordResetForAvatars(const std::uint64_t* keys, std::size_t count) noexcept
        {
            if (!keys || count == 0u) return;
            for (std::size_t k = 0u; k < count; ++k)
            {
                const std::uint64_t key = keys[k];
                if (key == 0u) continue;
                bool found = false;
                for (std::size_t i = 0u; i < mCount; ++i)
                {
                    if (mEntries[i].key == key)
                    {
                        if (mEntries[i].attempts < kInterestListMaxAttemptsPerAvatar)
                        {
                            ++mEntries[i].attempts;
                        }
                        found = true;
                        break;
                    }
                }
                if (!found && mCount < kInterestListAvatarQuotaMaxTracked)
                {
                    mEntries[mCount++] = Entry{key, 1u};
                }
            }
        }

        std::size_t trackedCount() const noexcept { return mCount; }

    private:
        struct Entry
        {
            std::uint64_t key = 0u;
            std::uint8_t attempts = 0u;
        };
        std::uint64_t mRegionHandle = 0u;
        std::size_t mCount = 0u;
        std::array<Entry, kInterestListAvatarQuotaMaxTracked> mEntries{};
    };

    inline bool autoResetInterestListEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool enabled = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_AUTO_RESET_INTEREST_LIST") == 0 && raw != nullptr)
            {
                enabled = !(raw[0] == '0' && raw[1] == '\0');
                std::free(raw);
            }
            return enabled;
#else
            const char* raw = std::getenv("FIREDODO_AUTO_RESET_INTEREST_LIST");
            return !(raw && raw[0] == '0' && raw[1] == '\0');
#endif
        }();
        return sEnabled;
    }

    enum class InterestListRecoveryAction : std::uint8_t
    {
        None = 0u,
        ResetInterestList,
        LogFollowup
    };

    struct InterestListRecoveryObservation
    {
        std::uint64_t regionHandle = 0u;
        double nowSec = 0.0;
        bool teleportActive = false;
        bool regionReady = false;
        std::uint32_t stuckAvatars = 0u;
        std::uint32_t totalMissingNotSent = 0u;
        // Round 43: avatars with roots==0, >=3 announced attachments, 100% :not-sent, age >= 25 s.
        std::uint32_t nakedZeroRootAvatars = 0u;
        // Round 43: defer the first reset until kInterestListSettledArrivalAgeSec (35 s).
        bool deferEarlyArrivalBurst = false;
        // Round 44: unique avatars missing rigged body (riggedRoots==0, >=50% :not-sent, >=3 missing,
        // age >= 25 s) that still have remaining per-UUID recovery quota (< 2 attempts).
        std::uint32_t eligibleNewNakedAvatars = 0u;
    };

    class InterestListRecoveryController
    {
    public:
        InterestListRecoveryAction evaluate(
            const InterestListRecoveryObservation& obs,
            bool enabled = true) noexcept
        {
            if (obs.regionHandle != mRegionHandle)
            {
                mRegionHandle = obs.regionHandle;
                mRegionEnteredSec = obs.nowSec;
                mResetSent = false;
                mFollowupLogged = false;
                mResetSentSec = -1.0;
                mStuckAtReset = 0u;
                mMissingAtReset = 0u;
                mNakedAtReset = 0u;
                mResetsSent = 0u;
                return InterestListRecoveryAction::None;
            }
            if (mRegionHandle == 0u)
            {
                return InterestListRecoveryAction::None;
            }
            if (obs.teleportActive)
            {
                mRegionEnteredSec = obs.nowSec;
                return InterestListRecoveryAction::None;
            }
            if (!enabled || !obs.regionReady)
            {
                return InterestListRecoveryAction::None;
            }
            if (mResetsSent == 0u)
            {
                const double elapsed = obs.nowSec - mRegionEnteredSec;
                const double minAge = obs.deferEarlyArrivalBurst
                    ? kInterestListSettledArrivalAgeSec
                    : kInterestListMinArrivalAgeSec;
                const bool initialWindowTrigger =
                    elapsed >= minAge &&
                    elapsed <= kInterestListMaxArrivalAgeSec &&
                    obs.stuckAvatars >= kInterestListMinStuckAvatars;
                const bool nakedAvatarTrigger =
                    elapsed >= minAge &&
                    (obs.nakedZeroRootAvatars >= 1u || obs.eligibleNewNakedAvatars >= 1u);
                if (initialWindowTrigger || nakedAvatarTrigger)
                {
                    mResetSent = true;
                    mFollowupLogged = false;
                    mResetSentSec = obs.nowSec;
                    mStuckAtReset = obs.stuckAvatars;
                    mMissingAtReset = obs.totalMissingNotSent;
                    mNakedAtReset = std::max(obs.nakedZeroRootAvatars, obs.eligibleNewNakedAvatars);
                    ++mResetsSent;
                    return InterestListRecoveryAction::ResetInterestList;
                }
                return InterestListRecoveryAction::None;
            }
            if (!mFollowupLogged && (obs.nowSec - mResetSentSec) >= kInterestListFollowupDelaySec)
            {
                mFollowupLogged = true;
                return InterestListRecoveryAction::LogFollowup;
            }
            const bool r43WithinFixedCap =
                obs.nakedZeroRootAvatars >= 1u && mResetsSent < kInterestListMaxResetsPerRegion;
            const bool r44NewAvatarQuota =
                obs.eligibleNewNakedAvatars >= 1u && mResetsSent < kInterestListHardSafetyCapPerRegion;
            if (mFollowupLogged &&
                (r43WithinFixedCap || r44NewAvatarQuota) &&
                (obs.nowSec - mResetSentSec) >= kInterestListFollowupResetCooldownSec)
            {
                mFollowupLogged = false;
                mResetSentSec = obs.nowSec;
                mStuckAtReset = obs.stuckAvatars;
                mMissingAtReset = obs.totalMissingNotSent;
                mNakedAtReset = std::max(obs.nakedZeroRootAvatars, obs.eligibleNewNakedAvatars);
                ++mResetsSent;
                return InterestListRecoveryAction::ResetInterestList;
            }
            return InterestListRecoveryAction::None;
        }

        double elapsedSinceArrivalSec(double nowSec) const noexcept
        {
            return (mRegionEnteredSec >= 0.0 && nowSec >= mRegionEnteredSec)
                ? (nowSec - mRegionEnteredSec)
                : 0.0;
        }

        bool resetSentForRegion() const noexcept { return mResetSent; }
        std::uint32_t resetsSentForRegion() const noexcept { return mResetsSent; }
        std::uint32_t stuckAtReset() const noexcept { return mStuckAtReset; }
        std::uint32_t missingAtReset() const noexcept { return mMissingAtReset; }
        std::uint32_t nakedAtReset() const noexcept { return mNakedAtReset; }

    private:
        std::uint64_t mRegionHandle = 0u;
        double mRegionEnteredSec = -1.0;
        double mResetSentSec = -1.0;
        std::uint32_t mStuckAtReset = 0u;
        std::uint32_t mMissingAtReset = 0u;
        std::uint32_t mNakedAtReset = 0u;
        std::uint32_t mResetsSent = 0u;
        bool mResetSent = false;
        bool mFollowupLogged = false;
    };

    // Round 41: opt-in A/B experiment to send full draw distance during TELEPORT_ARRIVING
    // instead of LL's max(DD/2, 50m) arrival clamp + 10%/s ramp. Off by default.
    inline bool arrivalFullFarEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool enabled = false;
            if (_dupenv_s(&raw, &len, "FIREDODO_ARRIVAL_FULL_FAR") == 0 && raw != nullptr)
            {
                enabled = (raw[0] == '1' && raw[1] == '\0');
                std::free(raw);
            }
            return enabled;
#else
            const char* raw = std::getenv("FIREDODO_ARRIVAL_FULL_FAR");
            return (raw && raw[0] == '1' && raw[1] == '\0');
#endif
        }();
        return sEnabled;
    }

    inline float computeArrivalAgentUpdateFar(
        float drawDistance,
        float memLimitedDrawDistance,
        bool isArriving,
        float& lastDrawDistanceStep,
        double nowSec,
        double& lastStepSec,
        bool fullFarOverride) noexcept
    {
        if (fullFarOverride)
        {
            lastDrawDistanceStep = memLimitedDrawDistance;
            lastStepSec = nowSec;
            return memLimitedDrawDistance;
        }
        if (isArriving)
        {
            lastDrawDistanceStep = std::min(std::max(drawDistance * 0.5f, 50.0f), memLimitedDrawDistance);
            lastStepSec = nowSec;
            return lastDrawDistanceStep;
        }
        if (lastDrawDistanceStep < memLimitedDrawDistance)
        {
            if (lastStepSec < 0.0 || (nowSec - lastStepSec) > 1.0)
            {
                lastStepSec = nowSec;
                const float step = memLimitedDrawDistance * 0.1f;
                lastDrawDistanceStep = std::min(lastDrawDistanceStep + step, memLimitedDrawDistance);
            }
            return lastDrawDistanceStep;
        }
        lastDrawDistanceStep = memLimitedDrawDistance;
        return memLimitedDrawDistance;
    }

    // Round 41: per-10s object-update message type and cache-miss counters for [FiredodoNetwork].
    struct ObjectMessageCounters
    {
        std::atomic<std::uint64_t> objectUpdateFull{0u};
        std::atomic<std::uint64_t> objectUpdateCompressed{0u};
        std::atomic<std::uint64_t> objectUpdateCached{0u};
        std::atomic<std::uint64_t> objectUpdateTerse{0u};
        std::atomic<std::uint64_t> killObject{0u};
        std::atomic<std::uint64_t> cacheMissReqs{0u};
        std::atomic<std::uint32_t> lastSentFarBits{0u};
    };

    inline ObjectMessageCounters& objectMessageCounters() noexcept
    {
        static ObjectMessageCounters sCounters;
        return sCounters;
    }

    inline void noteAgentUpdateFarSent(float farMeters) noexcept
    {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &farMeters, sizeof(bits));
        objectMessageCounters().lastSentFarBits.store(bits, std::memory_order_relaxed);
    }

    inline float readLastAgentUpdateFarSent() noexcept
    {
        const std::uint32_t bits = objectMessageCounters().lastSentFarBits.load(std::memory_order_relaxed);
        float farMeters = 0.0f;
        std::memcpy(&farMeters, &bits, sizeof(farMeters));
        return std::isfinite(farMeters) ? farMeters : 0.0f;
    }

    struct ObjectMessageSnapshot
    {
        std::uint64_t full = 0u;
        std::uint64_t compressed = 0u;
        std::uint64_t cached = 0u;
        std::uint64_t terse = 0u;
        std::uint64_t kill = 0u;
        std::uint64_t cacheMissReqs = 0u;
        float lastSentFar = 0.0f;
    };

    inline ObjectMessageSnapshot readObjectMessageSnapshot() noexcept
    {
        const auto& c = objectMessageCounters();
        return ObjectMessageSnapshot{
            c.objectUpdateFull.load(std::memory_order_relaxed),
            c.objectUpdateCompressed.load(std::memory_order_relaxed),
            c.objectUpdateCached.load(std::memory_order_relaxed),
            c.objectUpdateTerse.load(std::memory_order_relaxed),
            c.killObject.load(std::memory_order_relaxed),
            c.cacheMissReqs.load(std::memory_order_relaxed),
            readLastAgentUpdateFarSent()};
    }
} // namespace firedodo_network_arrival
