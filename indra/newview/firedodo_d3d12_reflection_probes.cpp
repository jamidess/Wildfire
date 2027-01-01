// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_reflection_probes.cpp
 * @brief Local & Multi Reflection Probe Runtime Management (M3b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_reflection_probes_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_local_probe_publication_proof.h"
#include "firedodo_native_scene_cpu_probe_internal.h"
#include "llerror.h"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>

extern bool gHeadlessClient;

namespace firedodo_d3d12_cutover
{
    namespace
    {
        struct ProbeWorldTexRegistryLockGuard
        {
            FiredodoD3D12NativeCutoverState& st;
            explicit ProbeWorldTexRegistryLockGuard(FiredodoD3D12NativeCutoverState& state) noexcept
                : st(state)
            {
                firedodoUiCoreLockWorldTexRegistry(st);
            }
            ~ProbeWorldTexRegistryLockGuard() noexcept
            {
                firedodoUiCoreUnlockWorldTexRegistry(st);
            }
            ProbeWorldTexRegistryLockGuard(const ProbeWorldTexRegistryLockGuard&) = delete;
            ProbeWorldTexRegistryLockGuard& operator=(const ProbeWorldTexRegistryLockGuard&) = delete;
        };
    }

    std::array<std::array<std::shared_ptr<const CutoverLocalProbePublication>, kDirectNativeMaxLocalProbeCubes>, 3>
        sMultiProbeFrames{};

    using MultiProbeRuntimeLru =
        CutoverProbeRuntimeLruPool<firedodo_native::CutoverProbeRuntime, CutoverLocalProbePublication>;
    class MultiProbeRuntimeLru16
    {
    public:
        static constexpr std::size_t kMaxEntries = 8u;
        using Entry = MultiProbeRuntimeLru::Entry;

        struct TrackedEntry
        {
            Entry entry;
            U64 region = 0u;
            U64 lightingEpoch = 0u;
        };

        void clear() noexcept { mEntries.clear(); }

        void invalidatePublications() noexcept
        {
            for (auto& te : mEntries)
            {
                // Keep te.entry.generation as the runtime's monotonic counter so
                // reusing an idle runtime after teleport/lighting changes never
                // passes a stale generation to ReflectionProbeUpdatePolicy::begin().
                te.entry.publication.reset();
                te.region = 0u;
                te.lightingEpoch = 0u;
            }
        }

        bool put(
            U64 probeKey,
            U64 region,
            U64 lightingEpoch,
            U64 generation,
            std::shared_ptr<const CutoverLocalProbePublication> publication,
            std::unique_ptr<firedodo_native::CutoverProbeRuntime> runtime) noexcept
        {
            if (probeKey == 0u || !runtime || runtime->poisoned() ||
                !runtime->idle() || !runtime->safeToRelease())
            {
                return false;
            }
            for (auto it = mEntries.begin(); it != mEntries.end(); ++it)
            {
                if (it->entry.probeKey == probeKey)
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
                TrackedEntry te{};
                te.entry.probeKey = probeKey;
                te.entry.generation = std::max<U64>(generation, runtime->lastGeneration());
                te.entry.publication = std::move(publication);
                te.entry.runtime = std::move(runtime);
                te.region = region;
                te.lightingEpoch = lightingEpoch;
                mEntries.insert(mEntries.begin(), std::move(te));
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        bool take(U64 probeKey, U64 activeRegion, U64 curLightingEpoch, Entry& outEntry) noexcept
        {
            if (probeKey == 0u) return false;
            for (auto it = mEntries.begin(); it != mEntries.end(); ++it)
            {
                if (it->entry.probeKey == probeKey)
                {
                    TrackedEntry found = std::move(*it);
                    mEntries.erase(it);
                    if (!found.entry.runtime || found.entry.runtime->poisoned() ||
                        !found.entry.runtime->idle() || !found.entry.runtime->safeToRelease())
                    {
                        return false;
                    }
                    const bool regionMatch =
                        (activeRegion != 0u && found.region == activeRegion);
                    const bool lightingMatch =
                        (curLightingEpoch != 0u && found.lightingEpoch == curLightingEpoch);
                    if (!regionMatch || !lightingMatch)
                    {
                        // Drop stale cubemap publication while keeping runtime's
                        // monotonic generation counter intact.
                        found.entry.publication.reset();
                    }
                    found.entry.generation = std::max<U64>(
                        found.entry.generation, found.entry.runtime->lastGeneration());
                    outEntry = std::move(found.entry);
                    return true;
                }
            }
            return false;
        }

    private:
        std::vector<TrackedEntry> mEntries;
    };
    static MultiProbeRuntimeLru16 sMultiProbeRuntimeLru;
    static U64 sProbeLightingEpoch = 1u;
    static bool sHasProbeLightingRef = false;
    static bool sLastProbeClassicMode = false;
    static std::array<float, 3> sLastProbeSunDir{0.0f, 0.0f, 1.0f};
    static std::array<float, 3> sLastProbeSunRgb{1.0f, 1.0f, 1.0f};
    static std::array<float, 3> sLastProbeAmbRgb{0.5f, 0.5f, 0.5f};
    static firedodo_weather::ProbeLightWatch sProbeWeatherLight;
    static U32 sLastProbePunctualBucket = 0u;
    static U32 sLastProbeTexReadyBucket = 0u;
    static U64 sLastProbeObservedRegion = 0u;
    static bool sHasLastMultiProbeCreateFrame = false;
    static U64 sLastMultiProbeCreateFrame = 0u;

    // Round 10: Shared 64-entry GPU cubemap publication cache across BOTH primary and multi-probes.
    // Once any probeKey is baked in a region, crossing probe boundaries or switching slots reuses
    // its published GPU radiance/irradiance cubemaps in O(1) with zero D3DCompile/PSO/face-render hitch.
    class PublishedProbeCubeCache64
    {
    public:
        static constexpr std::size_t kMaxEntries = 64u;
        struct Entry
        {
            U64 probeKey = 0u;
            U64 region = 0u;
            U64 lightingEpoch = 0u;
            U64 generation = 0u;
            std::array<float, 3> origin{};
            float radius = 0.0f;
            std::shared_ptr<const CutoverLocalProbePublication> publication;
        };

        void clear() noexcept
        {
            std::lock_guard<std::mutex> lk(mMutex);
            mEntries.clear();
        }

        void put(
            U64 probeKey,
            U64 region,
            U64 lightingEpoch,
            U64 generation,
            const std::array<float, 3>& origin,
            float radius,
            const std::shared_ptr<const CutoverLocalProbePublication>& pub) noexcept
        {
            if (probeKey == 0u || region == 0u || !pub || !pub->radiance.valid()) return;
            std::lock_guard<std::mutex> lk(mMutex);
            for (auto it = mEntries.begin(); it != mEntries.end(); ++it)
            {
                if (it->probeKey == probeKey && it->region == region)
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
                e.region = region;
                e.lightingEpoch = lightingEpoch;
                e.generation = generation;
                e.origin = origin;
                e.radius = radius;
                e.publication = pub;
                mEntries.insert(mEntries.begin(), std::move(e));
            }
            catch (...)
            {
            }
        }

        bool lookup(U64 probeKey, U64 region, U64 curLightingEpoch, Entry& outEntry) noexcept
        {
            if (probeKey == 0u || region == 0u) return false;
            std::lock_guard<std::mutex> lk(mMutex);
            for (auto it = mEntries.begin(); it != mEntries.end(); ++it)
            {
                if (it->probeKey == probeKey &&
                    it->region == region &&
                    it->lightingEpoch == curLightingEpoch)
                {
                    if (!it->publication || !it->publication->radiance.valid())
                    {
                        mEntries.erase(it);
                        return false;
                    }
                    Entry found = *it;
                    if (it != mEntries.begin())
                    {
                        mEntries.erase(it);
                        try { mEntries.insert(mEntries.begin(), found); } catch (...) {}
                    }
                    outEntry = std::move(found);
                    return true;
                }
            }
            return false;
        }

        bool contains(U64 probeKey, U64 region, U64 curLightingEpoch) noexcept
        {
            if (probeKey == 0u || region == 0u) return false;
            std::lock_guard<std::mutex> lk(mMutex);
            for (const auto& e : mEntries)
            {
                if (e.probeKey == probeKey &&
                    e.region == region &&
                    e.lightingEpoch == curLightingEpoch &&
                    e.publication && e.publication->radiance.valid())
                {
                    return true;
                }
            }
            return false;
        }

    private:
        std::mutex mMutex;
        std::vector<Entry> mEntries;
    };
    static PublishedProbeCubeCache64 sPublishedProbeCubeCache;
    static U64 sLastInteractiveProbeTickFrame = 0u;

    // Puts the capture program aside under the key it was made for, together with the picture it took. That picture also
    // stays in use: without one the whole room falls back to the light of the sky while the next is being captured.
    static void setProbeRuntimeAsideLocked(CutoverLocalProbeState& probe) noexcept
    {
        if (!probe.runtime) return;
        const bool ownPicture = probe.publication && probe.publication->probeKey == probe.runtimeKey;
        (void)sMultiProbeRuntimeLru.put(
            probe.runtimeKey,
            probe.captureRegion,
            ownPicture ? probe.publication->lightingEpoch : sProbeLightingEpoch,
            probe.generation,
            ownPicture ? probe.publication : nullptr,
            std::move(probe.runtime));
        probe.runtimeKey = 0u;
    }

    bool firedodoHasCachedProbePublication(U64 probeKey, U64 region) noexcept
    {
        return sPublishedProbeCubeCache.contains(probeKey, region, sProbeLightingEpoch);
    }

    // Goes up when the light has changed so much that all pictures have to be taken again.
    U64 firedodoProbeLightingEpoch() noexcept
    {
        return sProbeLightingEpoch;
    }

    static bool isProbeCameraMovingLocked(
        const std::array<float, 3>& curCamOrigin,
        const std::array<float, 16>& curViewMat,
        U64 frameSerial) noexcept
    {
        static thread_local bool sHasLastCam = false;
        static thread_local U64 sLastFrame = 0u;
        static thread_local std::array<float, 3> sLastCam{};
        static thread_local std::array<float, 3> sLastFwd{0.0f, 1.0f, 0.0f};
        static thread_local U32 sTailFrames = 0u;
        static thread_local bool sCachedMoving = false;
        if (sHasLastCam && sLastFrame == frameSerial)
        {
            return sCachedMoving;
        }
        const std::array<float, 3> curFwd{curViewMat[8], curViewMat[9], curViewMat[10]};
        bool moving = false;
        if (sHasLastCam)
        {
            const float dx = curCamOrigin[0] - sLastCam[0];
            const float dy = curCamOrigin[1] - sLastCam[1];
            const float dz = curCamOrigin[2] - sLastCam[2];
            const float moveSq = dx * dx + dy * dy + dz * dz;
            const float fwdDot =
                curFwd[0] * sLastFwd[0] + curFwd[1] * sLastFwd[1] + curFwd[2] * sLastFwd[2];
            // Round 11: Detect BOTH camera translation AND camera rotation so panning near probes
            // never triggers uncached CutoverProbeRuntime::create() D3DCompile/PSO stalls.
            if (!std::isfinite(moveSq) || moveSq > 0.0025f ||
                !std::isfinite(fwdDot) || fwdDot < 0.9995f)
            {
                sTailFrames = 12u;
                moving = true;
            }
            else if (sTailFrames > 0u)
            {
                --sTailFrames;
                moving = true;
            }
        }
        sLastCam = curCamOrigin;
        sLastFwd = curFwd;
        sLastFrame = frameSerial;
        sHasLastCam = true;
        sCachedMoving = moving;
        return moving;
    }

    void releaseMultiProbesLocked() noexcept
    {
        auto& ng = nextGenState();
        for (auto& mp : ng.multiProbeStates)
        {
            mp.reset();
        }
        ng.multiProbeTickCursor = 0u;
        sMultiProbeRuntimeLru.clear();
        sPublishedProbeCubeCache.clear();
        sHasProbeLightingRef = false;
        sLastProbeObservedRegion = 0u;
        ++sProbeLightingEpoch;
        sLastInteractiveProbeTickFrame = 0u;
        sHasLastMultiProbeCreateFrame = false;
        sLastMultiProbeCreateFrame = 0u;
    }

    static void invalidateAllProbePublicationsLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        ++sProbeLightingEpoch;
        sPublishedProbeCubeCache.clear();
        sMultiProbeRuntimeLru.invalidatePublications();
        const auto now = std::chrono::steady_clock::now();
        if (st.directPresentLocalProbe)
        {
            st.directPresentLocalProbe->publication.reset();
            st.directPresentLocalProbe->publishedGeneration = 0u;
            st.directPresentLocalProbe->lastPublishedKey = 0u;
            st.directPresentLocalProbe->nextCapture = now;
        }
        auto& ng = nextGenState();
        for (auto& mp : ng.multiProbeStates)
        {
            if (mp)
            {
                mp->publication.reset();
                mp->publishedGeneration = 0u;
                mp->lastPublishedKey = 0u;
                mp->nextCapture = now;
            }
        }
        for (auto& frameSlots : sMultiProbeFrames)
        {
            for (auto& pub : frameSlots)
            {
                pub.reset();
            }
        }
    }

    static void refreshProbePublicationsSoftLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        // Bump epoch and clear published cache so probes recapture cleanly on the next cycle WITHOUT
        // resetting live probe->publication handles (prevents probes from blinking out to empty sky).
        ++sProbeLightingEpoch;
        sPublishedProbeCubeCache.clear();
        sMultiProbeRuntimeLru.invalidatePublications();
        const auto now = std::chrono::steady_clock::now();
        if (st.directPresentLocalProbe)
        {
            st.directPresentLocalProbe->nextCapture = now;
        }
        auto& ng = nextGenState();
        for (auto& mp : ng.multiProbeStates)
        {
            if (mp)
            {
                mp->nextCapture = now;
            }
        }
    }

    void invalidateReflectionProbeCachesOnTeleportLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        sHasProbeLightingRef = false;
        sLastProbeObservedRegion = 0u;
        sLastProbePunctualBucket = 0u;
        sLastProbeTexReadyBucket = 0u;
        invalidateAllProbePublicationsLocked(st);
    }

    static void syncProbeLightingEpochLocked(FiredodoD3D12NativeCutoverState& st, U64 activeRegion) noexcept
    {
        static auto sLastSoftRefreshTime = std::chrono::steady_clock::time_point{};
        static auto sLastLightingSoftRefreshTime = std::chrono::steady_clock::time_point{};
        const auto* pktSlot = activeCutoverScenePacketSlot();
        const bool ready = pktSlot ? pktSlot->pbrSkyLightingReady : st.pbrSkyLightingReady;
        const auto& skyL = pktSlot ? pktSlot->pbrSkyLighting : st.pbrSkyLighting;
        if (activeRegion != 0u && sLastProbeObservedRegion != 0u && activeRegion != sLastProbeObservedRegion)
        {
            sLastProbeObservedRegion = activeRegion;
            sHasProbeLightingRef = false;
            sLastProbePunctualBucket = 0u;
            sLastProbeTexReadyBucket = 0u;
            sLastSoftRefreshTime = std::chrono::steady_clock::time_point{};
            sLastLightingSoftRefreshTime = std::chrono::steady_clock::time_point{};
            invalidateAllProbePublicationsLocked(st);
        }
        else if (activeRegion != 0u)
        {
            sLastProbeObservedRegion = activeRegion;
        }
        if (!ready) return;

        const bool curClassic = (skyL.classicMode > 0.5f);
        const std::array<float, 3> curDir = skyL.lightDirection;
        const std::array<float, 3> curSun = skyL.sunlight;
        const std::array<float, 3> curAmb = skyL.ambient;
        const firedodo_weather::WeatherDaylight& curWeather = pktSlot ? pktSlot->weatherDaylight : st.weatherDaylight;
        const auto& punctualVec = pktSlot ? pktSlot->punctualLights : st.punctualLights;
        const std::size_t nPunctual = punctualVec.size();
        const U32 curPunctualBucket = (nPunctual == 0u) ? 0u : ((nPunctual < 4u) ? 1u : ((nPunctual < 16u) ? 2u : 3u));
        const U32 curTexReadyBucket = std::min<U32>(st.residentWorldTexGpuCount >> 6u, 4u);
        if (!sHasProbeLightingRef)
        {
            sLastProbeClassicMode = curClassic;
            sLastProbeSunDir = curDir;
            sLastProbeSunRgb = curSun;
            sLastProbeAmbRgb = curAmb;
            sProbeWeatherLight.take(curWeather);
            sLastProbePunctualBucket = curPunctualBucket;
            sLastProbeTexReadyBucket = curTexReadyBucket;
            sHasProbeLightingRef = true;
            return;
        }
        const float dirDot = curDir[0] * sLastProbeSunDir[0] + curDir[1] * sLastProbeSunDir[1] + curDir[2] * sLastProbeSunDir[2];
        const float sunDelta = std::max({
            std::fabs(curSun[0] - sLastProbeSunRgb[0]),
            std::fabs(curSun[1] - sLastProbeSunRgb[1]),
            std::fabs(curSun[2] - sLastProbeSunRgb[2])});
        const float ambDelta = std::max({
            std::fabs(curAmb[0] - sLastProbeAmbRgb[0]),
            std::fabs(curAmb[1] - sLastProbeAmbRgb[1]),
            std::fabs(curAmb[2] - sLastProbeAmbRgb[2])});
        const auto now = std::chrono::steady_clock::now();
        // The light of the region stays the same under the clouds of the weather, so they are looked at by themselves.
        const bool weatherShifted =
            sProbeWeatherLight.outdated(curWeather, std::chrono::duration<double>(now.time_since_epoch()).count());
        const bool lightingShifted =
            (dirDot < 0.96f || sunDelta > 0.15f || ambDelta > 0.15f || weatherShifted);
        if (curClassic != sLastProbeClassicMode ||
            (lightingShifted &&
             (sLastLightingSoftRefreshTime == std::chrono::steady_clock::time_point{} ||
              (now - sLastLightingSoftRefreshTime) >= std::chrono::seconds(2))))
        {
            sLastProbeClassicMode = curClassic;
            sLastProbeSunDir = curDir;
            sLastProbeSunRgb = curSun;
            sLastProbeAmbRgb = curAmb;
            sProbeWeatherLight.take(curWeather);
            sLastProbePunctualBucket = curPunctualBucket;
            sLastProbeTexReadyBucket = curTexReadyBucket;
            sLastLightingSoftRefreshTime = now;
            {
                // What waits to be drawn was collected in the old light. Whoever asked for it asks again (the epoch is new).
                std::lock_guard<std::mutex> stLock(st.mutex);
                st.localProbePendingScene.reset();
                for (auto& request : st.multiProbeRequests) request.scene.reset();
            }
            // Soft refresh preserves live cubemap publications while recapturing so same-region
            // day-cycle / parcel EEP transitions never blink probes to 0/16 or flash room lighting.
            refreshProbePublicationsSoftLocked(st);
            return;
        }
        // One-way arrival step-up only (never invalidate on pulsing/blinking club lights!),
        // debounced by 15s and using soft refresh so published probes stay visible during recapture.
        const bool arrivalSteppedUp =
            (curPunctualBucket > sLastProbePunctualBucket) ||
            (curTexReadyBucket > sLastProbeTexReadyBucket);
        if (arrivalSteppedUp &&
            (sLastSoftRefreshTime == std::chrono::steady_clock::time_point{} ||
             (now - sLastSoftRefreshTime) >= std::chrono::seconds(15)))
        {
            sLastProbePunctualBucket = std::max(sLastProbePunctualBucket, curPunctualBucket);
            sLastProbeTexReadyBucket = std::max(sLastProbeTexReadyBucket, curTexReadyBucket);
            sLastSoftRefreshTime = now;
            refreshProbePublicationsSoftLocked(st);
        }
    }

    struct CutoverProbeKeyFailureRecord
    {
        U32 consecutiveInvalidArg = 0u;
        U64 quarantineUntilFrame = 0u;
        bool syncWaitBlocked = false;
    };
    static std::unordered_map<U64, CutoverProbeKeyFailureRecord> sCutoverProbeKeyFailures;

    static bool isCutoverProbeQuarantinedLocked(U64 probeKey, U64 curFrameSerial) noexcept
    {
        if (probeKey == 0u) return false;
        const auto it = sCutoverProbeKeyFailures.find(probeKey);
        if (it == sCutoverProbeKeyFailures.end()) return false;
        if (it->second.quarantineUntilFrame > curFrameSerial)
        {
            return true;
        }
        if (it->second.quarantineUntilFrame != 0u)
        {
            it->second.consecutiveInvalidArg = 0u;
            it->second.quarantineUntilFrame = 0u;
        }
        return false;
    }

    static bool isCutoverProbeSyncWaitBlockedLocked(U64 probeKey) noexcept
    {
        if (probeKey == 0u) return false;
        const auto it = sCutoverProbeKeyFailures.find(probeKey);
        return it != sCutoverProbeKeyFailures.end() && it->second.syncWaitBlocked;
    }

    void clearCutoverProbeFailureRecordLocked(U64 probeKey) noexcept
    {
        if (probeKey != 0u)
        {
            sCutoverProbeKeyFailures.erase(probeKey);
        }
    }

    static void resolveLocalProbeTexturesLocked(
        FiredodoD3D12NativeCutoverState& st, firedodo_native::CutoverProbeScene& scene)
    {
        // A capture can span multiple frames. Bound the resources it can keep
        // alive after the streaming cache has evicted or replaced them.
        constexpr U64 maxRetainedTextureBytes = 64ull * 1024ull * 1024ull;
        U64 retainedBytes = 0u;
        std::unordered_map<U64, U32> textureIndices;
        scene.textures.clear();
        for (auto& draw : scene.draws)
        {
            draw.textureIndex = firedodo_native::CutoverProbeDraw::noTexture;
            if (draw.textureKey == 0u) continue;
            const auto known = textureIndices.find(draw.textureKey);
            if (known != textureIndices.end())
            {
                draw.textureIndex = known->second;
                continue;
            }
            if (scene.textures.size() >= firedodo_native::CutoverProbeScene::maxTextures) continue;
            const auto it = st.directPresentWorldTexKeyToSlotIdx.find(
                static_cast<std::uintptr_t>(draw.textureKey));
            if (it == st.directPresentWorldTexKeyToSlotIdx.end()) continue;
            const U32 wi = it->second;
            if (wi >= kDirectNativeWorldTexSlotCount ||
                st.directPresentWorldTexKey[wi] != draw.textureKey ||
                !firedodoUiCoreRequireWorldTextureFullChannelsLocked(st, wi) ||
                st.directPresentWorldTexSubmittedExtent[wi] == 0u ||
                !st.directPresentWorldTexResourceInSrvState[wi]) continue;
            ID3D12Resource* resource = st.directPresentWorldTexD3D12[wi];
            const U64 bytes = st.directPresentWorldTexGpuBytes[wi];
            if (!resource || bytes == 0u || bytes > maxRetainedTextureBytes - retainedBytes) continue;
            const auto desc = resource->GetDesc();
            if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
                desc.DepthOrArraySize != 1u ||
                desc.SampleDesc.Count != 1u ||
                (desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) != 0 ||
                desc.MipLevels == 0u ||
                desc.Format == DXGI_FORMAT_UNKNOWN)
            {
                continue;
            }
            firedodo_native::CutoverProbeTexture texture;
            texture.resource = resource;
            texture.srv.Format = desc.Format;
            texture.srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            texture.srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            texture.srv.Texture2D.MipLevels = desc.MipLevels;
            draw.textureIndex = static_cast<U32>(scene.textures.size());
            scene.textures.push_back(std::move(texture));
            textureIndices.emplace(draw.textureKey, draw.textureIndex);
            retainedBytes += bytes;
        }
    }

    static U64 nextProbeTickStepSerialLocked(U64 frameIndex) noexcept
    {
        static U64 sProbeTickStepSerial = 0u;
        const U64 floorSerial = (frameIndex << 5u) + 1u;
        sProbeTickStepSerial = (sProbeTickStepSerial >= floorSerial)
            ? (sProbeTickStepSerial + 1u)
            : floorSerial;
        return sProbeTickStepSerial;
    }

    static bool waitAuthoredProbeGpuStepLocked(
        FiredodoD3D12NativeCutoverState& st, const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        NativeSceneCpuPhaseScope waitCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeAuthoredWait);
        return drainNativeD3D12Queue(
            st.directPresentDevice,
            st.directPresentQueue,
            st.directPresentFence,
            st.directPresentFenceEvent,
            st.directPresentFenceValue,
            "authored-probe-step",
            false);
    }

    static NativeSceneCpuPhase probeTickPhase(firedodo_native::ReflectionProbeUpdateStage stage) noexcept
    {
        using Stage = firedodo_native::ReflectionProbeUpdateStage;
        using Phase = NativeSceneCpuPhase;
        switch (stage)
        {
            case Stage::DirectFaces:
            case Stage::BounceFaces:
                return Phase::SetupProbeTickFaces;
            case Stage::AwaitIrradiance:
            case Stage::AwaitRadiance:
                return Phase::SetupProbeTickFilter;
            case Stage::AwaitIrradianceFence:
            case Stage::AwaitPublication:
                return Phase::SetupProbeTickFencePoll;
            case Stage::Idle:
                return Phase::SetupProbeTickIdle;
        }
        return Phase::SetupProbeTickIdle;
    }

    static bool pumpCutoverProbeRuntimeLocked(
        FiredodoD3D12NativeCutoverState& st,
        CutoverLocalProbeState& probe,
        U32 maxSteps,
        bool waitBetweenSteps,
        HRESULT* outFailureHr,
        const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        NativeSceneCpuPhaseScope pumpCpu(cpuProbe, NativeSceneCpuPhase::SetupProbePump);
        if (!probe.runtime)
        {
            return true;
        }
        const U32 steps = std::max<U32>(1u, maxSteps);
        for (U32 si = 0u; si < steps; ++si)
        {
            using Stage = firedodo_native::ReflectionProbeUpdateStage;
            const auto previousStage = cpuProbe ? probe.runtime->stage() : Stage::Idle;
            NativeSceneCpuPhaseScope tickCpu(
                cpuProbe, cpuProbe ? probeTickPhase(previousStage) : NativeSceneCpuPhase::SetupProbeTickIdle);
            const HRESULT hr = probe.runtime->tick(nextProbeTickStepSerialLocked(st.frameIndex));
            tickCpu.finish();
            if (cpuProbe)
            {
                // A transition out of an await-filter stage is the witness that
                // the tick just recorded and queued a filter, beyond polling.
                const auto stage = probe.runtime->stage();
                if (previousStage == Stage::AwaitIrradiance && stage == Stage::AwaitIrradianceFence)
                {
                    NativeSceneCpuPhaseScope queued(cpuProbe, NativeSceneCpuPhase::SetupProbeIrradianceQueued);
                }
                else if (previousStage == Stage::AwaitRadiance && stage == Stage::AwaitPublication)
                {
                    NativeSceneCpuPhaseScope queued(cpuProbe, NativeSceneCpuPhase::SetupProbeRadianceQueued);
                }
            }
            if (FAILED(hr) && hr != E_PENDING)
            {
                if (outFailureHr) *outFailureHr = hr;
                return false;
            }
            if (probe.runtime->idle() && probe.runtime->safeToRelease())
            {
                probe.captureTextures.clear();
            }
            auto generation = probe.runtime->published();
            if (probe.publishedGeneration != probe.generation &&
                generation.valid() && generation.radiance.info().generation == probe.generation)
            {
                NativeSceneCpuPhaseScope publishedCpu(cpuProbe, NativeSceneCpuPhase::SetupProbePublished);
                auto publication = std::make_shared<CutoverLocalProbePublication>();
                if (auto* proof = firedodoCoreGetLocalProbePublicationProof();
                    proof && !proof->publishedGeneration && st.directPresentLocalProbe.get() == &probe &&
                    proof->requestKey && proof->requestKey == probe.probeKey &&
                    proof->requestRegion == probe.captureRegion && proof->requestGeneration == probe.generation)
                {
                    const auto& witness = *generation.witness;
                    if (witness.identity.defaultProbe == proof->requestKey &&
                        witness.generation == proof->requestGeneration &&
                        generation.radiance.info().identity == witness.identity &&
                        generation.irradiance.info().identity == witness.identity &&
                        generation.irradiance.info().generation == witness.generation)
                    {
                        proof->publishedKey = witness.identity.defaultProbe;
                        proof->publishedGeneration = witness.generation;
                        proof->publishedFrame = st.frameIndex;
                        proof->producerFence = witness.completedFence;
                        proof->publishedRadiance = generation.radiance.resource();
                        proof->publishedIrradiance = generation.irradiance.resource();
                        for (std::size_t i = 0; i < witness.faces.size(); ++i)
                        {
                            const auto& face = witness.faces[i];
                            const auto& obs = face.observation;
                            proof->faces[i] = {obs.phase == firedodo_native::ReflectionProbeSourcePhase::Bounce,
                                obs.face, obs.extent.width, obs.extent.height, obs.frame, obs.camera,
                                face.submittedFence, {-obs.view[2], -obs.view[6], -obs.view[10]}};
                        }
                    }
                }
                publication->radiance = std::move(generation.radiance);
                publication->irradiance = std::move(generation.irradiance);
                publication->origin = probe.captureOrigin;
                publication->radius = probe.captureRadius;
                publication->region = probe.captureRegion;
                publication->probeKey = probe.probeKey;
                publication->lightingEpoch = probe.captureLightingEpoch;
                probe.publication = std::move(publication);
                probe.publishedGeneration = probe.generation;
                probe.lastPublishedKey = probe.probeKey;
                sPublishedProbeCubeCache.put(
                    probe.probeKey,
                    probe.captureRegion,
                    probe.captureLightingEpoch,
                    probe.generation,
                    probe.captureOrigin,
                    probe.captureRadius,
                    probe.publication);
                clearCutoverProbeFailureRecordLocked(probe.probeKey);
            }
            if (!waitBetweenSteps || (probe.runtime->idle() && probe.runtime->safeToRelease()))
            {
                break;
            }
            if (!waitAuthoredProbeGpuStepLocked(st, cpuProbe))
            {
                break;
            }
        }
        return true;
    }

    static void handleCutoverProbeFailureLocked(
        FiredodoD3D12NativeCutoverState& st,
        CutoverLocalProbeState& probe,
        const char* stage,
        HRESULT hr,
        std::chrono::steady_clock::time_point now) noexcept
    {
        const bool deviceRemoved =
            (st.directPresentDevice && FAILED(st.directPresentDevice->GetDeviceRemovedReason()));
        if (probe.runtime)
        {
            probe.runtime->cancel();
            if (probe.runtime->safeToRelease())
            {
                probe.runtime.reset();
                probe.captureTextures.clear();
                probe.canceledPendingRetire = false;
            }
            else
            {
                probe.canceledPendingRetire = true;
            }
        }
        if (deviceRemoved)
        {
            probe.disabled = true;
        }
        else
        {
            probe.nextCapture = now + std::chrono::seconds(20);
            if (probe.probeKey != 0u)
            {
                try
                {
                    auto& rec = sCutoverProbeKeyFailures[probe.probeKey];
                    rec.syncWaitBlocked = true;
                    if (hr == E_INVALIDARG)
                    {
                        ++rec.consecutiveInvalidArg;
                        if (rec.consecutiveInvalidArg >= 2u)
                        {
                            rec.quarantineUntilFrame = st.directPresentFrameSerial + 600u;
                            probe.nextTick = now + std::chrono::seconds(20);
                        }
                    }
                    else
                    {
                        rec.consecutiveInvalidArg = 0u;
                    }
                }
                catch (...)
                {
                }
            }
        }
        if (now >= probe.nextWarnLog)
        {
            probe.nextWarnLog = now + std::chrono::seconds(10);
            try
            {
                LL_WARNS("Firedodo") << "D3D12LocalProbe stage=" << stage
                    << " probeKey=" << probe.probeKey << " hr=" << hr
                    << " deviceRemoved=" << deviceRemoved << LL_ENDL;
            }
            catch (...)
            {
            }
        }
    }

    static bool serviceCanceledCutoverProbeRuntimeLocked(
        FiredodoD3D12NativeCutoverState& st,
        CutoverLocalProbeState& probe,
        std::chrono::steady_clock::time_point now) noexcept
    {
        if (!probe.canceledPendingRetire)
        {
            return false;
        }
        if (!probe.runtime)
        {
            probe.canceledPendingRetire = false;
            return false;
        }
        if (probe.runtime->safeToRelease())
        {
            probe.runtime.reset();
            probe.captureTextures.clear();
            probe.canceledPendingRetire = false;
            return false;
        }
        if (!probe.runtime->poisoned())
        {
            const HRESULT hr = probe.runtime->tick(nextProbeTickStepSerialLocked(st.frameIndex));
            if (FAILED(hr) && hr != E_PENDING)
            {
                handleCutoverProbeFailureLocked(st, probe, "cancelRetireTickFailed", hr, now);
                return probe.canceledPendingRetire;
            }
            if (probe.runtime && probe.runtime->safeToRelease())
            {
                probe.runtime.reset();
                probe.captureTextures.clear();
                probe.canceledPendingRetire = false;
                return false;
            }
        }
        if (st.directPresentDevice && FAILED(st.directPresentDevice->GetDeviceRemovedReason()))
        {
            probe.runtime.reset();
            probe.captureTextures.clear();
            probe.canceledPendingRetire = false;
            probe.disabled = true;
        }
        return true;
    }

    void updateLocalProbeLocked(
        FiredodoD3D12NativeCutoverState& st, const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        const auto* pktSlot = activeCutoverScenePacketSlot();
        const U64 activeProbeRegion = pktSlot ? pktSlot->localProbeSceneRegion : st.localProbeSceneRegion;
        const U64 activeFrameIndex = pktSlot ? pktSlot->frameIndex : st.frameIndex;
        if (!st.directPresentWorldStarted || activeProbeRegion == 0u) return;
        syncProbeLightingEpochLocked(st, activeProbeRegion);
        const ActiveNativeSceneCpuProbeScope activeCpuProbe(cpuProbe);
        const auto now = std::chrono::steady_clock::now();
        std::shared_ptr<firedodo_native::CutoverProbeScene> scene;
        {
            std::lock_guard<std::mutex> stLock(st.mutex);
            scene = st.localProbePendingScene;
        }
        auto clearPendingSceneIfSame = [&st, &scene]() noexcept {
            if (!scene) return;
            std::lock_guard<std::mutex> stLock(st.mutex);
            if (st.localProbePendingScene == scene)
            {
                st.localProbePendingScene.reset();
            }
            scene.reset();
        };
        try
        {
            if (!st.directPresentLocalProbe)
                st.directPresentLocalProbe = std::make_shared<CutoverLocalProbeState>();
            auto& probe = *st.directPresentLocalProbe;
            if (probe.disabled) return;
            const bool activeRuntimeBusy =
                (probe.runtime && (!probe.runtime->idle() || !probe.runtime->safeToRelease()));
            const bool pendingIsAuthored =
                (scene && ((scene->probeKey >> 63u) == 0u));
            const bool activeIsAuthored =
                (activeRuntimeBusy && ((probe.probeKey >> 63u) == 0u));
            const bool isAuthoredProbe = pendingIsAuthored || activeIsAuthored;
            if (!isAuthoredProbe && !scene && !activeRuntimeBusy && !probe.canceledPendingRetire && now < probe.nextTick) return;
            probe.nextTick = now + std::chrono::milliseconds(80);

            if (serviceCanceledCutoverProbeRuntimeLocked(st, probe, now))
            {
                if (probe.runtime && probe.runtime->poisoned())
                {
                    clearPendingSceneIfSame();
                }
                return;
            }

            const bool queueIdleForSyncProbe =
                !st.directPresentFence || (st.directPresentFence->GetCompletedValue() >= st.directPresentFenceValue);
            const bool allowLocalSyncWait =
                queueIdleForSyncProbe &&
                st.directPresentFrameSerial <= 300u &&
                !isCutoverProbeSyncWaitBlockedLocked(probe.probeKey) &&
                (!scene ||
                 !isCutoverProbeSyncWaitBlockedLocked(scene->probeKey));
            const bool allowGlobalInteractiveProbeTick =
                (st.directPresentFrameSerial <= 300u) || gHeadlessClient ||
                (firedodoCoreGetLocalProbePublicationProof() != nullptr) ||
                (sLastInteractiveProbeTickFrame != st.directPresentFrameSerial);
            if (probe.runtime && allowGlobalInteractiveProbeTick &&
                (activeRuntimeBusy || scene || probe.publishedGeneration != probe.generation))
            {
                const bool pendingNewKey =
                    (scene && probe.probeKey != scene->probeKey);
                const bool syncPre =
                    allowLocalSyncWait &&
                    ((pendingIsAuthored && (pendingNewKey || probe.publishedGeneration == 0u || st.directPresentFrameSerial <= 300u)) ||
                     (activeIsAuthored && (probe.publishedGeneration == 0u || st.directPresentFrameSerial <= 300u)));
                const U32 preSteps = syncPre ? ((pendingIsAuthored && !probe.runtime->idle()) ? 16u : 6u) : 1u;
                const bool waitPre = syncPre;
                const U64 prevPubGen = probe.publishedGeneration;
                HRESULT failHr = S_OK;
                sLastInteractiveProbeTickFrame = st.directPresentFrameSerial;
                if (!pumpCutoverProbeRuntimeLocked(st, probe, preSteps, waitPre, &failHr, cpuProbe))
                {
                    handleCutoverProbeFailureLocked(st, probe, "tickFailed", failHr, now);
                    clearPendingSceneIfSame();
                    return;
                }
                if (probe.publishedGeneration != prevPubGen && probe.publication)
                {
                    if (probe.publication->lightingEpoch != sProbeLightingEpoch)
                    {
                        probe.nextCapture = now; // the light changed while the picture was taken
                    }
                    else if (probe.probeKey != 0u && probe.probeKey == probe.lastPublishedKey)
                    {
                        probe.nextCapture = std::max(probe.nextCapture, now + std::chrono::seconds(60));
                    }
                    LL_INFOS("Firedodo") << "D3D12LocalProbe stage=published"
                        << " probeKey=" << probe.probeKey << " generation=" << probe.generation
                        << " faces=6 mips=" << probe.publication->radiance.srv().TextureCube.MipLevels
                        << " irradianceValid=" << probe.publication->irradiance.valid()
                        << " radius=" << probe.captureRadius << LL_ENDL;
                }
            }

            if (scene && isCutoverProbeQuarantinedLocked(scene->probeKey, st.directPresentFrameSerial))
            {
                clearPendingSceneIfSame();
            }
            if (scene && (!probe.runtime || probe.runtime->idle()))
            {
                const bool sceneIsAuthored = ((scene->probeKey >> 63u) == 0u);
                const bool isNewProbeKey = (!probe.runtime || probe.runtimeKey != scene->probeKey);
                const auto* pubProof = firedodoCoreGetLocalProbePublicationProof();
                const bool primaryNeedsProof = (pubProof != nullptr && !pubProof->publishedGeneration);
                const std::array<float, 3> curLocalCamOrigin = pktSlot ? pktSlot->cameraOrigin : st.cameraOrigin;
                const std::array<float, 16>& curLocalViewMat = pktSlot ? pktSlot->viewMatrix : st.viewMatrix;
                const bool localProbeCamMoving =
                    isProbeCameraMovingLocked(curLocalCamOrigin, curLocalViewMat, st.directPresentFrameSerial);
                if (!primaryNeedsProof)
                {
                    PublishedProbeCubeCache64::Entry pubCached{};
                    if (sPublishedProbeCubeCache.lookup(scene->probeKey, activeProbeRegion, sProbeLightingEpoch, pubCached))
                    {
                        probe.probeKey = scene->probeKey;
                        probe.generation = std::max<U64>(probe.generation, pubCached.generation);
                        probe.publishedGeneration = probe.generation;
                        probe.lastPublishedKey = probe.probeKey;
                        probe.publication = std::move(pubCached.publication);
                        probe.captureOrigin = scene->origin;
                        probe.captureRadius = scene->radius;
                        probe.captureRegion = activeProbeRegion;
                        probe.nextCapture = now + std::chrono::seconds(60);
                        clearPendingSceneIfSame();
                        return;
                    }
                }
                if (scene->draws.empty())
                {
                    // Fast-bind hint missed publication cache; drop cleanly so next frame harvests geometry.
                    clearPendingSceneIfSame();
                    return;
                }
                if (isNewProbeKey)
                {
                    if (probe.runtime && !probe.runtime->safeToRelease()) return;
                    if (!primaryNeedsProof)
                    {
                        MultiProbeRuntimeLru::Entry lruCached{};
                        if (sMultiProbeRuntimeLru.take(scene->probeKey, activeProbeRegion, sProbeLightingEpoch, lruCached))
                        {
                            setProbeRuntimeAsideLocked(probe);
                            probe.captureTextures.clear();
                            probe.runtime = std::move(lruCached.runtime);
                            probe.probeKey = probe.runtimeKey = scene->probeKey;
                            probe.generation = std::max<U64>(
                                probe.generation,
                                std::max<U64>(lruCached.generation, probe.runtime->lastGeneration()));
                            if (lruCached.publication && probe.generation > 0u)
                            {
                                probe.publication = std::move(lruCached.publication);
                                probe.publishedGeneration = probe.generation;
                                probe.lastPublishedKey = probe.probeKey;
                                probe.captureOrigin = scene->origin;
                                probe.captureRadius = scene->radius;
                                probe.captureRegion = activeProbeRegion;
                                probe.nextCapture = now + std::chrono::seconds(60);
                                clearPendingSceneIfSame();
                                return;
                            }
                            probe.publishedGeneration = 0u;
                            probe.lastPublishedKey = 0u;
                        }
                    }
                    if (!probe.runtime || probe.runtimeKey != scene->probeKey)
                    {
                        // Round 10: Never invoke uncached D3DCompile + CreateGraphicsPipelineState
                        // on the render thread while walking across probe / 16m cell boundaries.
                        if (!primaryNeedsProof && !gHeadlessClient && st.directPresentFrameSerial > 300u &&
                            (localProbeCamMoving ||
                             !allowMultiProbeNewCreateThisFrame(
                                 st.directPresentFrameSerial,
                                 sHasLastMultiProbeCreateFrame,
                                 sLastMultiProbeCreateFrame)))
                        {
                            return;
                        }
                        setProbeRuntimeAsideLocked(probe);
                        probe.runtime = std::make_unique<firedodo_native::CutoverProbeRuntime>();
                        probe.probeKey = probe.runtimeKey = scene->probeKey;
                        probe.lastPublishedKey = 0u;
                        probe.publishedGeneration = 0u;
                        sHasLastMultiProbeCreateFrame = true;
                        sLastMultiProbeCreateFrame = st.directPresentFrameSerial;
                        firedodo_native::ReflectionProbeUpdateIdentity identity{};
                        identity.backend = 1u;
                        identity.provider = static_cast<U64>(reinterpret_cast<std::uintptr_t>(probe.runtime.get()));
                        identity.epoch = probe.generation + 1u;
                        identity.defaultProbe = scene->probeKey;
                        NativeSceneCpuPhaseScope createCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeCreate);
                        const HRESULT hr = probe.runtime->create(st.directPresentDevice, st.directPresentQueue, identity, 128u);
                        createCpu.finish();
                        if (FAILED(hr))
                        {
                            handleCutoverProbeFailureLocked(st, probe, "createFailed", hr, now);
                            clearPendingSceneIfSame();
                            return;
                        }
                        if (queueIdleForSyncProbe && sceneIsAuthored && st.directPresentFrameSerial <= 300u &&
                            !isCutoverProbeSyncWaitBlockedLocked(scene->probeKey))
                        {
                            (void)waitAuthoredProbeGpuStepLocked(st, cpuProbe);
                        }
                    }
                }

                probe.probeKey = probe.runtimeKey; // the picture in use may be one from the store, of another place
                {
                    NativeSceneCpuPhaseScope resolveCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeTextureResolve);
                    ProbeWorldTexRegistryLockGuard regLock(st);
                    resolveLocalProbeTexturesLocked(st, *scene);
                }
                const U64 nextGen = std::max<U64>(probe.generation, probe.runtime->lastGeneration()) + 1u;
                const char* beginFailReason = nullptr;
                NativeSceneCpuPhaseScope beginCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeBegin);
                const HRESULT hr = probe.runtime->begin(nextGen, *scene, &beginFailReason);
                beginCpu.finish();
                // The scene stays in a cache until the next teleport. With its textures it would keep replaced and evicted ones,
                // and the memory blocks they lie in. The next capture looks them up again.
                const auto captured = std::exchange(scene->textures, {});
                if (hr == E_PENDING) return;
                if (FAILED(hr))
                {
                    if (beginFailReason)
                    {
                        LL_WARNS("Firedodo") << "D3D12LocalProbe stage=beginFailed reason=" << beginFailReason
                            << " probeKey=" << probe.probeKey
                            << " nextGen=" << nextGen
                            << " lastGen=" << probe.runtime->lastGeneration()
                            << " draws=" << scene->draws.size()
                            << " verts=" << scene->vertices.size()
                            << " textures=" << captured.size() << LL_ENDL;
                    }
                    handleCutoverProbeFailureLocked(st, probe, "beginFailed", hr, now);
                    clearPendingSceneIfSame();
                    return;
                }
                for (const auto& texture : captured)
                    probe.captureTextures.insert(texture.resource.Get());
                const bool hadPublishedBeforeBegin = !isNewProbeKey && (probe.publishedGeneration > 0u);
                const bool stationaryPublishedSameKey =
                    hadPublishedBeforeBegin && (probe.probeKey != 0u) && (probe.probeKey == probe.lastPublishedKey);
                const bool nonSparseAutoScene = (scene->draws.size() > 4u);
                probe.generation = nextGen;
                probe.captureOrigin = scene->origin;
                probe.captureRadius = scene->radius;
                probe.captureRegion = activeProbeRegion;
                probe.captureLightingEpoch = sProbeLightingEpoch;
                if (auto* proof = firedodoCoreGetLocalProbePublicationProof(); proof && !proof->requestGeneration)
                {
                    proof->requestKey = scene->probeKey;
                    proof->requestGeneration = probe.generation;
                    proof->requestRegion = probe.captureRegion;
                    proof->requestFrame = activeFrameIndex;
                    if (const auto& previous = probe.publication; previous && previous->radiance.valid())
                    {
                        proof->previousKey = previous->radiance.info().identity.defaultProbe;
                        proof->previousGeneration = previous->radiance.info().generation;
                    }
                }
                const bool richTexCapture = (captured.size() >= 12u) || (scene->draws.size() <= captured.size());
                probe.nextCapture = now + ((richTexCapture && (sceneIsAuthored || stationaryPublishedSameKey || nonSparseAutoScene))
                    ? std::chrono::seconds(20)
                    : std::chrono::seconds(4));
                LL_INFOS("Firedodo") << "D3D12LocalProbe stage=capturing"
                    << " probeKey=" << probe.probeKey << " generation=" << probe.generation
                    << " authored=" << sceneIsAuthored
                    << " vertices=" << scene->vertices.size() << " draws=" << scene->draws.size()
                    << " textures=" << captured.size() << " radius=" << scene->radius << LL_ENDL;
                clearPendingSceneIfSame();
                if (sceneIsAuthored)
                {
                    const bool syncAuthoredCapture =
                        queueIdleForSyncProbe &&
                        !isCutoverProbeSyncWaitBlockedLocked(probe.probeKey) &&
                        (st.directPresentFrameSerial <= 300u);
                    HRESULT postHr = S_OK;
                    if (!pumpCutoverProbeRuntimeLocked(
                            st, probe, syncAuthoredCapture ? 6u : 1u, syncAuthoredCapture, &postHr, cpuProbe))
                    {
                        handleCutoverProbeFailureLocked(st, probe, "postBeginTickFailed", postHr, now);
                        return;
                    }
                }
            }
            else if (!scene && (!probe.runtime || probe.runtime->idle()))
            {
                const std::array<float, 3> camNow = pktSlot ? pktSlot->cameraOrigin : st.cameraOrigin;
                const float mdx = camNow[0] - probe.captureOrigin[0];
                const float mdy = camNow[1] - probe.captureOrigin[1];
                const float mdz = camNow[2] - probe.captureOrigin[2];
                const bool isAutoProbe = (probe.probeKey != 0u) && ((probe.probeKey >> 63u) != 0u);
                const bool movedFromProbe = isAutoProbe && (probe.publishedGeneration > 0u) &&
                    ((mdx * mdx + mdy * mdy + mdz * mdz) > (3.5f * 3.5f));
                if (now >= probe.nextCapture || movedFromProbe)
                {
                    st.localProbeCaptureRequested.store(true, std::memory_order_relaxed);
                    const bool publishedAuthored =
                        (probe.publishedGeneration > 0u) && ((probe.probeKey >> 63u) == 0u);
                    const bool publishedStationarySameKey =
                        (probe.publishedGeneration > 0u) &&
                        (probe.probeKey != 0u) &&
                        (probe.probeKey == probe.lastPublishedKey) &&
                        !movedFromProbe;
                    probe.nextCapture = now + ((publishedAuthored || publishedStationarySameKey)
                        ? std::chrono::seconds(20)
                        : ((probe.publishedGeneration > 0u) ? std::chrono::seconds(4) : std::chrono::seconds(2)));
                }
            }
        }
        catch (...)
        {
            if (st.directPresentLocalProbe)
            {
                handleCutoverProbeFailureLocked(st, *st.directPresentLocalProbe, "updateException", E_FAIL, now);
            }
            clearPendingSceneIfSame();
        }
    }

    void updateMultiProbesLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot, const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        auto& ng = nextGenState();
        auto& slotPubs = sMultiProbeFrames[slot % 3u];
        for (auto& p : slotPubs) p.reset();
        if (!st.directPresentDevice || !st.directPresentQueue || !st.directPresentWorldStarted)
        {
            return;
        }
        const auto* pktSlot = activeCutoverScenePacketSlot();
        const U64 activeProbeRegion = pktSlot ? pktSlot->localProbeSceneRegion : st.localProbeSceneRegion;
        syncProbeLightingEpochLocked(st, activeProbeRegion);
        const std::array<float, 3> curProbeCamOrigin = pktSlot ? pktSlot->cameraOrigin : st.cameraOrigin;
        const std::array<float, 16>& curProbeViewMat = pktSlot ? pktSlot->viewMatrix : st.viewMatrix;
        const std::array<float, 3> curProbeCamFwd{curProbeViewMat[8], curProbeViewMat[9], curProbeViewMat[10]};
        static thread_local bool sHasLastMultiProbeCamOrigin = false;
        static thread_local std::array<float, 3> sLastMultiProbeCamOrigin{};
        static thread_local std::array<float, 3> sLastMultiProbeCamFwd{0.0f, 1.0f, 0.0f};
        static thread_local U32 sMultiProbeCamMotionTailFrames = 0u;
        bool multiProbeCamMoving = false;
        if (sHasLastMultiProbeCamOrigin)
        {
            const float cdx = curProbeCamOrigin[0] - sLastMultiProbeCamOrigin[0];
            const float cdy = curProbeCamOrigin[1] - sLastMultiProbeCamOrigin[1];
            const float cdz = curProbeCamOrigin[2] - sLastMultiProbeCamOrigin[2];
            const float moveSq = cdx * cdx + cdy * cdy + cdz * cdz;
            const float fwdDot =
                curProbeCamFwd[0] * sLastMultiProbeCamFwd[0] +
                curProbeCamFwd[1] * sLastMultiProbeCamFwd[1] +
                curProbeCamFwd[2] * sLastMultiProbeCamFwd[2];
            if (!std::isfinite(moveSq) || moveSq > 0.0025f ||
                !std::isfinite(fwdDot) || fwdDot < 0.9995f)
            {
                sMultiProbeCamMotionTailFrames = 12u;
                multiProbeCamMoving = true;
            }
            else if (sMultiProbeCamMotionTailFrames > 0u)
            {
                --sMultiProbeCamMotionTailFrames;
                multiProbeCamMoving = true;
            }
        }
        sLastMultiProbeCamOrigin = curProbeCamOrigin;
        sLastMultiProbeCamFwd = curProbeCamFwd;
        sHasLastMultiProbeCamOrigin = true;
        const ActiveNativeSceneCpuProbeScope activeCpuProbe(cpuProbe);
        const auto now = std::chrono::steady_clock::now();
        bool startedAnyCaptureThisFrame = false;

        for (U32 pi = 0u; pi < kDirectNativeMaxLocalProbeCubes; ++pi)
        {
            auto& mpPtr = ng.multiProbeStates[pi];
            std::shared_ptr<firedodo_native::CutoverProbeScene> pendingScene;
            {
                std::lock_guard<std::mutex> stLock(st.mutex);
                pendingScene = (pi < st.multiProbeRequests.size()) ? st.multiProbeRequests[pi].scene : nullptr;
            }
            auto clearSlotRequest = [&st, pi, &pendingScene]() noexcept {
                {
                    std::lock_guard<std::mutex> stLock(st.mutex);
                    if (pi < st.multiProbeRequests.size() && st.multiProbeRequests[pi].scene == pendingScene)
                    {
                        st.multiProbeRequests[pi].scene.reset();
                    }
                }
                pendingScene.reset();
            };
            if (!mpPtr && pendingScene)
            {
                try { mpPtr = std::make_shared<CutoverLocalProbeState>(); }
                catch (...) { clearSlotRequest(); continue; }
            }
            if (!mpPtr || mpPtr->disabled)
            {
                clearSlotRequest();
                continue;
            }
            auto& probe = *mpPtr;
            try
            {
                if (!serviceCanceledCutoverProbeRuntimeLocked(st, probe, now))
                {
                    const bool activeRuntimeBusy =
                        (probe.runtime && (!probe.runtime->idle() || !probe.runtime->safeToRelease()));
                    const bool pendingIsAuthored = (pendingScene && ((pendingScene->probeKey >> 63u) == 0u));
                    const bool activeIsAuthored = (activeRuntimeBusy && ((probe.probeKey >> 63u) == 0u));
                    const bool queueIdleForSyncProbe =
                        !st.directPresentFence || (st.directPresentFence->GetCompletedValue() >= st.directPresentFenceValue);
                    const bool allowMultiSyncWait =
                        queueIdleForSyncProbe &&
                        (st.directPresentFrameSerial <= 300u) &&
                        !isCutoverProbeSyncWaitBlockedLocked(probe.probeKey) &&
                        (!pendingScene || !isCutoverProbeSyncWaitBlockedLocked(pendingScene->probeKey));
                    bool slotFailed = false;
                    const bool allowGlobalInteractiveMultiTick =
                        (st.directPresentFrameSerial <= 300u) || gHeadlessClient ||
                        (sLastInteractiveProbeTickFrame != st.directPresentFrameSerial);
                    if (probe.runtime && allowGlobalInteractiveMultiTick &&
                        (activeRuntimeBusy || pendingScene || probe.publishedGeneration != probe.generation))
                    {
                        const bool pendingNewKey = (pendingScene && probe.probeKey != pendingScene->probeKey);
                        const bool syncPre =
                            allowMultiSyncWait &&
                            ((pendingIsAuthored && (pendingNewKey || probe.publishedGeneration == 0u || st.directPresentFrameSerial <= 300u)) ||
                             (activeIsAuthored && (probe.publishedGeneration == 0u || st.directPresentFrameSerial <= 300u)));
                        const U32 preSteps = syncPre ? ((pendingIsAuthored && activeRuntimeBusy) ? 16u : 6u) : 1u;
                        const bool waitPre = syncPre;
                        HRESULT failHr = S_OK;
                        sLastInteractiveProbeTickFrame = st.directPresentFrameSerial;
                        if (!pumpCutoverProbeRuntimeLocked(st, probe, preSteps, waitPre, &failHr, cpuProbe))
                        {
                            handleCutoverProbeFailureLocked(st, probe, "multiTickFailed", failHr, now);
                            clearSlotRequest();
                            slotFailed = true;
                        }
                    }

                    if (!slotFailed && pendingScene &&
                        isCutoverProbeQuarantinedLocked(pendingScene->probeKey, st.directPresentFrameSerial))
                    {
                        clearSlotRequest();
                        pendingScene.reset();
                    }

                    if (!slotFailed && !startedAnyCaptureThisFrame && pendingScene && (!probe.runtime || probe.runtime->idle()))
                    {
                        const bool sceneIsAuthored = ((pendingScene->probeKey >> 63u) == 0u);
                        const bool isNewProbeKey = (!probe.runtime || probe.runtimeKey != pendingScene->probeKey);
                        bool reusedValidLruPublication = false;
                        {
                            PublishedProbeCubeCache64::Entry pubCached{};
                            if (sPublishedProbeCubeCache.lookup(pendingScene->probeKey, activeProbeRegion, sProbeLightingEpoch, pubCached))
                            {
                                probe.probeKey = pendingScene->probeKey;
                                probe.generation = std::max<U64>(probe.generation, pubCached.generation);
                                probe.publishedGeneration = probe.generation;
                                probe.lastPublishedKey = probe.probeKey;
                                probe.publication = std::move(pubCached.publication);
                                probe.captureOrigin = pendingScene->origin;
                                probe.captureRadius = pendingScene->radius;
                                probe.captureRegion = activeProbeRegion;
                                probe.nextCapture = now + std::chrono::seconds(60);
                                clearSlotRequest();
                                reusedValidLruPublication = true;
                            }
                        }
                        if (!reusedValidLruPublication && pendingScene && pendingScene->draws.empty())
                        {
                            clearSlotRequest();
                            reusedValidLruPublication = true;
                        }
                        if (!reusedValidLruPublication && isNewProbeKey)
                        {
                            if (!probe.runtime || probe.runtime->safeToRelease())
                            {
                                MultiProbeRuntimeLru::Entry cached{};
                                if (sMultiProbeRuntimeLru.take(pendingScene->probeKey, activeProbeRegion, sProbeLightingEpoch, cached))
                                {
                                    setProbeRuntimeAsideLocked(probe);
                                    probe.captureTextures.clear();
                                    probe.runtime = std::move(cached.runtime);
                                    probe.probeKey = probe.runtimeKey = pendingScene->probeKey;
                                    probe.generation = std::max<U64>(
                                        probe.generation,
                                        std::max<U64>(cached.generation, probe.runtime->lastGeneration()));
                                    if (cached.publication && probe.generation > 0u)
                                    {
                                        probe.publication = std::move(cached.publication);
                                        // Preserve the valid cached cubemap publication on LRU hit instead of
                                        // wiping publishedGeneration=0 and forcing a 1.5-2.5ms recapture spike.
                                        probe.publishedGeneration = probe.generation;
                                        probe.lastPublishedKey = probe.probeKey;
                                        probe.captureOrigin = pendingScene->origin;
                                        probe.captureRadius = pendingScene->radius;
                                        probe.captureRegion = activeProbeRegion;
                                        probe.nextCapture = now + std::chrono::seconds(12);
                                        clearSlotRequest();
                                        reusedValidLruPublication = true;
                                    }
                                    else
                                    {
                                        probe.publishedGeneration = 0u;
                                        probe.lastPublishedKey = 0u;
                                    }
                                }
                                else if ((!multiProbeCamMoving || st.directPresentFrameSerial <= 300u || gHeadlessClient) &&
                                         allowMultiProbeNewCreateThisFrame(
                                             st.directPresentFrameSerial,
                                             sHasLastMultiProbeCreateFrame,
                                             sLastMultiProbeCreateFrame))
                                {
                                    setProbeRuntimeAsideLocked(probe);
                                    probe.captureTextures.clear();
                                    probe.runtime = std::make_unique<firedodo_native::CutoverProbeRuntime>();
                                    probe.probeKey = probe.runtimeKey = pendingScene->probeKey;
                                    probe.publishedGeneration = 0u;
                                    probe.lastPublishedKey = 0u;
                                    sHasLastMultiProbeCreateFrame = true;
                                    sLastMultiProbeCreateFrame = st.directPresentFrameSerial;
                                    firedodo_native::ReflectionProbeUpdateIdentity identity{};
                                    identity.backend = 1u;
                                    identity.provider = static_cast<U64>(reinterpret_cast<std::uintptr_t>(probe.runtime.get()));
                                    identity.epoch = probe.generation + 1u;
                                    identity.defaultProbe = pendingScene->probeKey;
                                    NativeSceneCpuPhaseScope createCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeCreate);
                                    const HRESULT hr = probe.runtime->create(st.directPresentDevice, st.directPresentQueue, identity, 128u);
                                    createCpu.finish();
                                    if (FAILED(hr))
                                    {
                                        handleCutoverProbeFailureLocked(st, probe, "multiCreateFailed", hr, now);
                                        clearSlotRequest();
                                        slotFailed = true;
                                    }
                                    else if (queueIdleForSyncProbe && sceneIsAuthored && st.directPresentFrameSerial <= 300u &&
                                             !isCutoverProbeSyncWaitBlockedLocked(pendingScene->probeKey))
                                    {
                                        (void)waitAuthoredProbeGpuStepLocked(st, cpuProbe);
                                    }
                                }
                            }
                        }
                        if (!reusedValidLruPublication && !slotFailed && pendingScene &&
                            probe.runtime && probe.runtimeKey == pendingScene->probeKey)
                        {
                            probe.probeKey = probe.runtimeKey; // as in updateLocalProbeLocked
                            {
                                NativeSceneCpuPhaseScope resolveCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeTextureResolve);
                                ProbeWorldTexRegistryLockGuard regLock(st);
                                resolveLocalProbeTexturesLocked(st, *pendingScene);
                            }
                            const U64 nextGen = std::max<U64>(probe.generation, probe.runtime->lastGeneration()) + 1u;
                            const char* beginFailReason = nullptr;
                            NativeSceneCpuPhaseScope beginCpu(cpuProbe, NativeSceneCpuPhase::SetupProbeBegin);
                            const HRESULT hr = probe.runtime->begin(nextGen, *pendingScene, &beginFailReason);
                            beginCpu.finish();
                            const auto captured = std::exchange(pendingScene->textures, {}); // see updateLocalProbeLocked
                            if (SUCCEEDED(hr))
                            {
                                for (const auto& texture : captured)
                                {
                                    probe.captureTextures.insert(texture.resource.Get());
                                }
                                probe.generation = nextGen;
                                probe.captureOrigin = pendingScene->origin;
                                probe.captureRadius = pendingScene->radius;
                                probe.captureRegion = activeProbeRegion;
                                probe.captureLightingEpoch = sProbeLightingEpoch;
                                probe.nextCapture = now + std::chrono::seconds(12);
                                clearSlotRequest();
                                startedAnyCaptureThisFrame = true;
                                if (sceneIsAuthored)
                                {
                                    const bool syncAuthoredCapture =
                                        queueIdleForSyncProbe &&
                                        !isCutoverProbeSyncWaitBlockedLocked(probe.probeKey) &&
                                        (st.directPresentFrameSerial <= 300u);
                                    HRESULT postHr = S_OK;
                                    if (!pumpCutoverProbeRuntimeLocked(
                                            st, probe, syncAuthoredCapture ? 6u : 1u, syncAuthoredCapture, &postHr, cpuProbe))
                                    {
                                        handleCutoverProbeFailureLocked(st, probe, "multiPostBeginTickFailed", postHr, now);
                                    }
                                }
                            }
                            else if (hr != E_PENDING)
                            {
                                if (beginFailReason)
                                {
                                    LL_WARNS("Firedodo") << "D3D12LocalProbe stage=multiBeginFailed reason=" << beginFailReason
                                        << " probeKey=" << probe.probeKey
                                        << " nextGen=" << nextGen
                                        << " lastGen=" << probe.runtime->lastGeneration()
                                        << " draws=" << pendingScene->draws.size()
                                        << " verts=" << pendingScene->vertices.size()
                                        << " textures=" << captured.size() << LL_ENDL;
                                }
                                handleCutoverProbeFailureLocked(st, probe, "multiBeginFailed", hr, now);
                                clearSlotRequest();
                            }
                        }
                    }
                }
                else if (probe.runtime && probe.runtime->poisoned())
                {
                    clearSlotRequest();
                }
            }
            catch (...)
            {
                handleCutoverProbeFailureLocked(st, probe, "multiUpdateException", E_FAIL, now);
                clearSlotRequest();
            }

            if (!probe.disabled && probe.publication &&
                activeProbeRegion != 0u &&
                probe.publication->region == activeProbeRegion &&
                (probe.probeKey == 0u ||
                 probe.publication->probeKey == 0u ||
                 probe.publication->probeKey == probe.probeKey))
            {
                slotPubs[pi] = probe.publication;
            }
        }
    }

} // namespace firedodo_d3d12_cutover
