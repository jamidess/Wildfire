// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_reflection_probes_internal.h
 * @brief Local & Multi Reflection Probe Runtime Management (M3b).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_cutover_probe.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>

namespace firedodo_d3d12_cutover
{
    struct CutoverLocalProbePublication
    {
        firedodo_native::ReflectionProbeNativeCube radiance;
        firedodo_native::ReflectionProbeNativeCube irradiance;
        std::array<float, 3> origin{};
        float radius = 0.0f;
        U64 region = 0u;
        U64 probeKey = 0u;
        U64 lightingEpoch = 0u; // of the light in it, see firedodoProbeLightingEpoch
    };

    struct CutoverLocalProbeState
    {
        std::unique_ptr<firedodo_native::CutoverProbeRuntime> runtime;
        std::shared_ptr<const CutoverLocalProbePublication> publication;
        std::unordered_set<ID3D12Resource*> captureTextures;
        std::chrono::steady_clock::time_point nextCapture{};
        std::chrono::steady_clock::time_point nextTick{};
        std::chrono::steady_clock::time_point nextWarnLog{};
        std::array<float, 3> captureOrigin{};
        float captureRadius = 0.0f;
        U64 probeKey = 0u;
        // The key that runtime was made for; it refuses all others. A picture from the cache changes probeKey only.
        U64 runtimeKey = 0u;
        U64 lastPublishedKey = 0u;
        U64 captureRegion = 0u;
        U64 captureLightingEpoch = 0u;
        U64 generation = 0u;
        U64 publishedGeneration = 0u;
        bool canceledPendingRetire = false;
        bool disabled = false;
    };

    template<typename RuntimeT, typename PubT>
    class CutoverProbeRuntimeLruPool
    {
    public:
        static constexpr std::size_t kMaxEntries = 8u;

        struct Entry
        {
            U64 probeKey = 0u;
            U64 generation = 0u;
            std::shared_ptr<const PubT> publication;
            std::unique_ptr<RuntimeT> runtime;
        };

        void clear() noexcept
        {
            mEntries.clear();
        }

        std::size_t size() const noexcept
        {
            return mEntries.size();
        }

        bool put(
            U64 probeKey,
            U64 generation,
            std::shared_ptr<const PubT> publication,
            std::unique_ptr<RuntimeT> runtime) noexcept
        {
            if (probeKey == 0u || !runtime || runtime->poisoned() ||
                !runtime->idle() || !runtime->safeToRelease())
            {
                return false;
            }
            for (auto it = mEntries.begin(); it != mEntries.end(); ++it)
            {
                if (it->probeKey == probeKey)
                {
                    mEntries.erase(it);
                    break;
                }
            }
            if (mEntries.size() >= kMaxEntries)
            {
                mEntries.pop_back();
            }
            try
            {
                Entry e;
                e.probeKey = probeKey;
                e.generation = generation;
                e.publication = std::move(publication);
                e.runtime = std::move(runtime);
                mEntries.insert(mEntries.begin(), std::move(e));
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        bool take(U64 probeKey, Entry& outEntry) noexcept
        {
            if (probeKey == 0u) return false;
            for (auto it = mEntries.begin(); it != mEntries.end(); ++it)
            {
                if (it->probeKey == probeKey)
                {
                    Entry found = std::move(*it);
                    mEntries.erase(it);
                    if (!found.runtime || found.runtime->poisoned() ||
                        !found.runtime->idle() || !found.runtime->safeToRelease())
                    {
                        return false;
                    }
                    outEntry = std::move(found);
                    return true;
                }
            }
            return false;
        }

    private:
        std::vector<Entry> mEntries;
    };

    inline constexpr U64 kMultiProbeCreateThrottleIntervalFrames = 30u;
    inline constexpr U64 kMultiProbeStartupThrottleBypassMaxFrame = 300u;

    inline bool allowMultiProbeNewCreateThisFrame(
        U64 frameSerial,
        bool hasLastCreateFrame,
        U64 lastCreateFrame) noexcept
    {
        if (frameSerial <= kMultiProbeStartupThrottleBypassMaxFrame || !hasLastCreateFrame)
        {
            return true;
        }
        return frameSerial >= (lastCreateFrame + kMultiProbeCreateThrottleIntervalFrames);
    }

    extern std::array<std::array<std::shared_ptr<const CutoverLocalProbePublication>, kDirectNativeMaxLocalProbeCubes>, 3>
        sMultiProbeFrames;

    void clearCutoverProbeFailureRecordLocked(U64 probeKey) noexcept;
    void releaseMultiProbesLocked() noexcept;
    void invalidateReflectionProbeCachesOnTeleportLocked(FiredodoD3D12NativeCutoverState& st) noexcept;
    void updateLocalProbeLocked(
        FiredodoD3D12NativeCutoverState& st, const NativeSceneCpuProbe* cpuProbe) noexcept;
    void updateMultiProbesLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot, const NativeSceneCpuProbe* cpuProbe) noexcept;
} // namespace firedodo_d3d12_cutover
