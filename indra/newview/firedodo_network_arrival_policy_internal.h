// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_network_arrival_policy_internal.h
 * @brief Round 40: teleport arrival network budget lift, draw distance on arrival, message counters.
 *
 * Club tests R37-R39: Firedodo's 4 ms / 12 ms per-frame message cap (FiredodoNetworkMaxFrameMs)
 * backed up 441 packets across 102 frames after a teleport into a full club, delayed ACKs by
 * seconds, and made LLViewerThrottle tighten the bandwidth in all five club visits.
 *
 * Rounds 40-44 also asked the simulator to begin again when avatars lacked attachments. That is now in
 * wildfire_outfit_request_policy.h, with what the club logs say about when it helps and when it does harm.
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
