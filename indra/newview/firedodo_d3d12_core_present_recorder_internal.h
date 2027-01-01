// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_core_present_recorder_internal.h
 * @brief DirectNativePresentRecorder shared frame state, TLS pools, and pass declarations (M3e).
 */

#pragma once

#include "firedodo_d3d12_core_shared_internal.h"

extern thread_local FiredodoRenderFramePacket* tActiveRenderFramePacket;
extern std::uint64_t firedodoQueryDirectNativeStaticArenaRecycleEpoch() noexcept;

namespace firedodo_d3d12_cutover
{
    extern thread_local FiredodoNativeSceneListsProbe tSceneListsProbe;
    extern thread_local NativeSceneCpuProbe tNativeSceneCpuProbe;

    inline float activeCameraZoomFactor() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.zoomFactor
            : ((LLViewerCamera::instanceExists() && LLViewerCamera::getInstance())
                ? LLViewerCamera::getInstance()->getZoomFactor()
                : 1.0f);
    }

    inline U64 worldTraceDigest(const LLUUID& id) noexcept
    {
        U64 lo = 0u, hi = 0u;
        std::memcpy(&lo, id.mData, sizeof(lo));
        std::memcpy(&hi, id.mData + sizeof(lo), sizeof(hi));
        const U64 hash = lo ^ hi;
        return hash != 0u ? hash : 1u;
    }
    struct WorldTextureTraceEvent
    {
        const char* stage = nullptr;
        U64 key = 0u;
        U32 ms = 0u;
        S64 value = 0;
        S32 detail = 0;
    };

    struct WorldTextureTrace
    {
        std::mutex mutex;
        std::atomic<U64> digest{0u};
        std::array<std::atomic<U64>, 2> keys{};
        LLUUID id;
        bool selectionMode = false;
        bool truncated = false;
        U32 serial = 0u;
        WorldTraceClock::time_point start{};
        std::array<WorldTextureTraceEvent, 256> events{};
        std::size_t count = 0u;
        std::size_t logged = 0u;

        WorldTextureTrace()
        {
            const char* value = std::getenv("FIREDODO_D3D12_TEXTURE_TRACE");
            if (!value || !*value) return;
            selectionMode = std::strcmp(value, "selection") == 0;
            LLUUID configured;
            if (!selectionMode && configured.set(value, false) && configured.notNull())
                arm(configured);
        }

        void arm(const LLUUID& target) noexcept
        {
            id = target;
            start = {};
            count = logged = 0u;
            truncated = false;
            ++serial;
            for (auto& key : keys) key.store(0u, std::memory_order_relaxed);
            digest.store(worldTraceDigest(id), std::memory_order_relaxed);
        }

        bool matchesId(const LLUUID& candidate) const noexcept
        {
            const U64 active = digest.load(std::memory_order_relaxed);
            return active != 0u && active == worldTraceDigest(candidate);
        }

        bool matchesKey(U64 key) const noexcept
        {
            return key != 0u && (keys[0].load(std::memory_order_relaxed) == key ||
                keys[1].load(std::memory_order_relaxed) == key);
        }

        bool registerKey(U64 key) noexcept
        {
            if (key == 0u) return false;
            if (matchesKey(key)) return true;
            for (auto& entry : keys)
            {
                if (entry.load(std::memory_order_relaxed) != 0u) continue;
                entry.store(key, std::memory_order_relaxed);
                return true;
            }
            return false;
        }

        // Called only while holding the trace mutex. The workers never write
        // the log, allocate event buffers, or acquire the renderer mutex here.
        void note(const char* stage, U64 key, S64 value, S32 detail, bool retainValueChanges = false) noexcept
        {
            const auto now = WorldTraceClock::now();
            if (start == WorldTraceClock::time_point{}) start = now;
            if (now - start >= std::chrono::minutes(5)) return;
            // These are worker transitions, so repeated attempts carry new timing.
            const bool isMilestone = std::strncmp(stage, "cacheRead", 9u) == 0 ||
                std::strncmp(stage, "network", 7u) == 0 || std::strcmp(stage, "decodeQueued") == 0 ||
                std::strcmp(stage, "decodeComplete") == 0 || std::strcmp(stage, "requestAccepted") == 0;
            const bool isAdmissionRetry = std::strcmp(stage, "admissionWindow") == 0 ||
                std::strcmp(stage, "admissionBacklog") == 0;
            for (std::size_t i = count; !isMilestone && i != 0u; --i)
            {
                const auto& event = events[i - 1u];
                if (event.key != key) continue;
                const bool sameValue = event.value == value && (isAdmissionRetry || event.detail == detail);
                if ((sameValue || retainValueChanges) && std::strcmp(event.stage, stage) == 0)
                {
                    if (sameValue) return;
                    break;
                }
            }
            if (count == events.size())
            {
                truncated = true;
                return;
            }
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
            events[count++] = {stage, key, static_cast<U32>(ms), value, detail};
        }
    };
    WorldTextureTrace& worldTextureTrace() noexcept;
    WorldTexRole worldTexRoleOf(U64 key) noexcept;

    struct P23CoreFrameDiagAtomics
    {
        std::atomic<U32> worldTexGetDescCallsLastFrame{0u};
        std::atomic<U32> worldTexBc5BitsetActive{1u};
        std::atomic<U32> texMatScanSkippedLastFrame{0u};
        std::atomic<U32> texMatDrawsAppliedLastFrame{0u};
        std::atomic<U32> parallelOpaqueChunkSortsLastFrame{0u};
        std::atomic<U32> parallelCsmWorkerListsLastBake{0u};
    };
    extern P23CoreFrameDiagAtomics sP23CoreDiag;
    DirectNativeMasterSrvCacheState& masterSrvCacheState() noexcept;
    extern std::atomic<std::uint32_t> sActiveWorldRenderWidth;
    extern std::atomic<std::uint32_t> sActiveWorldRenderHeight;
    extern std::atomic<std::uint32_t> sActiveOutputWidth;
    extern std::atomic<std::uint32_t> sActiveOutputHeight;
    extern std::atomic<bool> sHasLiveDirectPresentDevice;
    extern std::array<bool, kDirectNativeSrvFrameRegionCount> sSrvSlotNeedsFullSync;
    extern std::array<std::array<U64, kDirectNativeSrvDirtyWords>, kDirectNativeSrvFrameRegionCount> sSrvSlotDirtyWords;
    double firedodoCsmCascadeOrthoRadiusMeters(
        std::size_t ci,
        bool rtxReplaceShadowsActive,
        float rtxShadowClarity = 1.5f) noexcept;
    extern std::vector<D3D12DeferredReleaseEntry> sExternalDeferredReleaseStaging;
    extern std::atomic<bool> sHasExternalDeferredReleases;
    extern std::atomic<U64> sLatestKnownFenceTargetAtomic;
    extern std::mutex sFastCachePreviewMutex;
    extern std::unordered_set<U64> sWorldTexLegacyEmissiveDiffuseKeys;
    extern std::unordered_set<U64> sWorldTexBc7MaterialKeys;
    extern std::atomic<U32> sWorldTexBc7MaterialKeyCount;
    extern thread_local FiredodoLocalProbePublicationProof* sLocalProbePublicationProof;
    bool riggedPbrGeometricDepthTrialEnabled() noexcept;
    bool transientAliasingEnabled() noexcept;
    bool gpuBc7Enabled() noexcept;
    bool gpuMipFeedbackEnabled() noexcept;
    bool isEnhancedBarriersActiveForDevice(ID3D12Device* dev) noexcept;
    bool worldBc5NormalEnabled() noexcept;
    U32 warmUpShaderLibraryStepInternal(FiredodoD3D12ShaderCompiler& compiler, U32 maxEntryPoints);
    U32 publishDirectNativePbrRoleUvLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        const std::vector<PbrRoleUvPair>* overridePairs) noexcept;
    void appendProceduralBoxMeshForPickable(
        const D3D12PickableObjectRecord& obj,
        std::vector<D3D12NativeSceneVertex>& ioVerts,
        std::vector<U32>& ioIndices,
        std::vector<D3D12NativeMeshDrawItem>& ioDraws,
        const std::array<float, 16>* customWorldMatrixCamRel);
    bool ensureAndRenderDirectNativePresentTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        ID3D12Resource* swapChainBackBuffer,
        bool allowOffscreenNativeUi,
        const FiredodoDxrPrePostDispatch* prePostDxr,
        bool* outPrePostDispatched) noexcept;
    extern std::atomic<bool> sGpuBc7EnabledAtomic;
    extern std::atomic<bool> sGpuMipFeedbackEnabledAtomic;

    struct ScopedActiveRenderPacketGuard
    {
        FiredodoRenderFramePacket* prev = nullptr;
        explicit ScopedActiveRenderPacketGuard(FiredodoRenderFramePacket* next) noexcept
            : prev(tActiveRenderFramePacket)
        {
            tActiveRenderFramePacket = next;
        }
        ~ScopedActiveRenderPacketGuard() noexcept
        {
            tActiveRenderFramePacket = prev;
        }
    };

    inline bool readEnvBoolFlag(const char* envName, bool defaultVal, bool* outExplicit = nullptr) noexcept
    {
        if (outExplicit) *outExplicit = false;
        char buf[32] = {};
        const DWORD n = GetEnvironmentVariableA(envName, buf, sizeof(buf));
        if (n > 0u && n < sizeof(buf))
        {
            if (outExplicit) *outExplicit = true;
            if (buf[0] == '0' || _stricmp(buf, "false") == 0 || _stricmp(buf, "off") == 0 ||
                buf[0] == 'f' || buf[0] == 'F' || buf[0] == 'n' || buf[0] == 'N')
            {
                return false;
            }
            if (buf[0] == '1' || _stricmp(buf, "true") == 0 || _stricmp(buf, "on") == 0)
            {
                return true;
            }
            return true;
        }
        return defaultVal;
    }

    extern float dynamicResolutionTargetFpsMainThread() noexcept;

    inline FiredodoRenderSettingsSnapshot captureRenderSettingsSnapshotMainThreadImpl() noexcept
    {
        FiredodoRenderSettingsSnapshot snap{};
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_RENDER_THREAD", true, &explicitEnv);
            snap.renderD3D12RenderThread = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12RenderThread")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12RenderThread"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_ASYNC_COMPUTE", true, &explicitEnv);
            snap.renderD3D12AsyncCompute = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12AsyncCompute")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12AsyncCompute"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_ALPHA_INDIRECT", true, &explicitEnv);
            snap.renderD3D12AlphaIndirect = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12AlphaIndirect")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12AlphaIndirect"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_HASHED_HAIR_ALPHA", false, &explicitEnv);
            snap.renderD3D12HashedHairAlpha = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12HashedHairAlpha")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12HashedHairAlpha"))
                    : false);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_WBOIT", false, &explicitEnv);
            snap.renderD3D12Wboit = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12Wboit")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12Wboit"))
                    : false);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_EXACT_RIGGED_OIT", true, &explicitEnv);
            snap.renderD3D12ExactRiggedOit = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12ExactRiggedOit")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12ExactRiggedOit"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_PERSISTENT_GPU_SCENE", true, &explicitEnv);
            snap.renderD3D12PersistentGpuScene = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12PersistentGpuScene")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12PersistentGpuScene"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_ENHANCED_BARRIERS", true, &explicitEnv);
            snap.renderD3D12EnhancedBarriers = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12EnhancedBarriers")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12EnhancedBarriers"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_TRANSIENT_ALIASING", true, &explicitEnv);
            snap.renderD3D12TransientAliasing = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12TransientAliasing")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12TransientAliasing"))
                    : true);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_GPU_BC7", true, &explicitEnv);
            snap.renderD3D12GpuBc7 = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12GpuBc7")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12GpuBc7"))
                    : true);
            sGpuBc7EnabledAtomic.store(snap.renderD3D12GpuBc7, std::memory_order_relaxed);
        }
        {
            bool explicitEnv = false;
            const bool envVal = readEnvBoolFlag("FIREDODO_D3D12_GPU_MIP_FEEDBACK", true, &explicitEnv);
            snap.renderD3D12GpuMipFeedback = explicitEnv
                ? envVal
                : (gSavedSettings.controlExists("RenderD3D12GpuMipFeedback")
                    ? static_cast<bool>(gSavedSettings.getBOOL("RenderD3D12GpuMipFeedback"))
                    : true);
            sGpuMipFeedbackEnabledAtomic.store(snap.renderD3D12GpuMipFeedback, std::memory_order_relaxed);
        }
        FiredodoD3D12DiskBcnCache::instance().syncMainThreadConfig();

        auto getBool = [](const char* key, bool def) noexcept -> bool {
            return gSavedSettings.controlExists(key)
                ? static_cast<bool>(gSavedSettings.getBOOL(key))
                : def;
        };
        auto getS32 = [](const char* key, S32 def) noexcept -> std::int32_t {
            return gSavedSettings.controlExists(key)
                ? static_cast<std::int32_t>(gSavedSettings.getS32(key))
                : def;
        };
        auto getU32 = [](const char* key, U32 def) noexcept -> std::uint32_t {
            return gSavedSettings.controlExists(key)
                ? static_cast<std::uint32_t>(gSavedSettings.getU32(key))
                : def;
        };
        auto getF32 = [](const char* key, F32 def) noexcept -> float {
            return gSavedSettings.controlExists(key)
                ? static_cast<float>(gSavedSettings.getF32(key))
                : def;
        };

        snap.renderNativeTaa = getBool("RenderNativeTAA", false);
        snap.renderNativeRenderScale = getF32("RenderNativeRenderScale", 1.0f);
        snap.renderDynamicResolutionFps = dynamicResolutionTargetFpsMainThread();
        snap.renderNativeVrs = getBool("RenderNativeVRS", false);

        snap.renderRtxReplaceShadows = getBool("RenderRTXReplaceShadows", false);
        snap.renderDxrTraceShadowMask = getBool("RenderDXRTraceShadowMask", false);
        snap.renderDxrRestirDi = getBool("RenderDXRRestirDi", true);
        snap.renderDxrRestirGi = getBool("RenderDXRRestirGi", true);
        snap.renderDxrMultiBounceGi = getBool("RenderDXRMultiBounceGi", true);
        snap.renderDxrOpacityMicromaps = getBool("RenderDXROpacityMicromaps", true);
        snap.renderRtxSkipHandDenoiseForRr = getBool("RenderRTXSkipHandDenoiseForRR", true);
        snap.renderDxrRestirTemporalDenoise = getBool("RenderDXRRestirTemporalDenoise", true);
        snap.renderDxrNeuralRadianceCache = getBool("RenderDXRNeuralRadianceCache", false);
        snap.renderDxrEmissiveLights = getBool("RenderDXREmissiveLights", true);
        snap.renderDxrEmissiveLightStrength = getF32("RenderDXREmissiveLightStrength", 0.85f);
        snap.renderDxrRoomLight = getF32("RenderDXRRoomLight", 0.0f);
        snap.renderDxrPathTracingQuality = getS32("RenderDXRPathTracingQuality", 3);
        snap.renderDxrAutoReduceQuality = getBool("RenderDXRAutoReduceQuality", false);
        snap.renderRtxShadowPenumbra = getF32("RenderRTXShadowPenumbra", 1.0f);
        snap.renderRtxShadowClarity = getF32("RenderRTXShadowClarity", 0.5f);

        snap.renderShadowDetail = getS32("RenderShadowDetail", 2);
        snap.renderShadowResolutionScale = getF32("RenderShadowResolutionScale", 1.0f);
        snap.renderHeroProbeResolution = getS32("RenderHeroProbeResolution", 1024);
        snap.renderHeroProbeUpdateRate = getS32("RenderHeroProbeUpdateRate", 2);

        snap.renderWaterCaustics = getBool("RenderWaterCaustics", false);
        snap.renderWaterCausticsIntensity = getF32("RenderWaterCausticsIntensity", 0.45f);
        snap.renderWaterPbrFresnel = getBool("RenderWaterPBRFresnel", false);
        snap.renderWaterSunGlint = getBool("RenderWaterSunGlint", false);
        snap.renderWaterSunGlintIntensity = getF32("RenderWaterSunGlintIntensity", 1.0f);
        snap.renderWaterMoonGlintIntensity = getF32("RenderWaterMoonGlintIntensity", 0.75f);

        snap.renderClusteredForwardLights = getBool("RenderClusteredForwardLights", false);
        snap.renderSpecularAa = getBool("RenderSpecularAA", false);
        snap.renderSpecularOcclusion = getBool("RenderSpecularOcclusion", true);

        snap.renderCloudShadows = getBool("RenderCloudShadows", false);
        snap.renderCloudShadowStrength = getF32("RenderCloudShadowStrength", 0.65f);
        snap.renderUseSss = getBool("RenderUseSSS", false);
        snap.renderUseScreenSpaceSss = getBool("RenderUseScreenSpaceSSS", true);
        snap.renderUseFoliageSss = getBool("RenderUseFoliageSSS", true);
        snap.renderSssSkinIntensity = getF32("RenderSSSSkinIntensity", 1.0f);
        snap.renderSssFoliageIntensity = getF32("RenderSSSFoliageIntensity", 1.0f);
        snap.renderSkinGlossIntensity = getF32("RenderSkinGlossIntensity", 1.0f);
        snap.renderSkinPeachFuzzStrength = getF32("RenderSkinPeachFuzzStrength", 1.0f);
        snap.renderSkinEarTransmissionStrength = getF32("RenderSkinEarTransmissionStrength", 1.0f);
        snap.renderEyeEnhancement = getBool("RenderEyeEnhancement", true);
        snap.renderSkinSharpShadowFloor = getBool("RenderSkinSharpShadowFloor", true);
        snap.renderSkinDirectSpecLayer = getBool("RenderSkinDirectSpecLayer", true);
        snap.renderSkinPlanarMirrorParity = getBool("RenderSkinPlanarMirrorParity", true);
        snap.renderDlssRrSssGuide = getBool("RenderDlssRrSssGuide", true);
        snap.renderLitParticles = getBool("RenderLitParticles", false);
        snap.renderSoftParticles = getBool("RenderSoftParticles", true);
        snap.renderSmoothLodTransitions = getBool("RenderSmoothLodTransitions", true);
        snap.renderHairAnisotropicSpecular = getBool("RenderHairAnisotropicSpecular", true);
        snap.renderHairAnisoIntensity = getF32("RenderHairAnisoIntensity", 1.0f);
        snap.renderGlassRefraction = getBool("RenderGlassRefraction", true);
        snap.renderFurFluffEnhancement = getBool("RenderFurFluffEnhancement", true);
        snap.renderFurFluffIntensity = getF32("RenderFurFluffIntensity", 1.0f);
        snap.renderFurShellUpsample = getBool("RenderFurShellUpsample", true);

        snap.renderCameraJitter = getBool("RenderCameraJitter", true);
        snap.renderDirectXRaytracing = getBool("RenderDirectXRaytracing", false) && !firedodoRayTracingAwaited();
        snap.renderRtxIndirectLighting = getBool("RenderRTXIndirectLighting", false);
        snap.renderRtxReflections = getBool("RenderRTXReflections", false);
        snap.renderDlssRayReconstruction = getBool("RenderDLSSRayReconstruction", false);
        snap.renderDlssMode = getU32("RenderDLSSMode", 0u);
        snap.renderDlssFrameGen = getBool("RenderDLSSFrameGen", false);
        snap.renderFsr3Mode = getU32("RenderFSR3Mode", 1u);
        snap.renderFsr3Sharpness = getF32("RenderFSR3Sharpness", 0.25f);
        snap.renderFsr3FrameGen = getBool("RenderFSR3FrameGen", false);

        snap.renderContactShadows = getBool("RenderContactShadows", false);
        snap.renderUseSsgi = getBool("RenderUseSSGI", false);
        snap.renderSsgiBounceIntensity = getF32("RenderSSGIBounceIntensity", 1.0f);
        snap.renderSsgiRadius = getF32("RenderSSGIRadius", 3.5f);
        snap.renderSsgiEmissiveBounce = getF32("RenderSSGIEmissiveBounce", 1.0f);

        snap.renderReflectionsEnabled = getBool("RenderReflectionsEnabled", true);
        snap.renderScreenSpaceReflections = getBool("RenderScreenSpaceReflections", false);
        snap.renderVolumetricRays = getBool("RenderVolumetricRays", false);
        snap.renderVolumetricDensity = getF32("RenderVolumetricDensity", 1.0f);
        snap.renderVolumetricFog = getBool("RenderVolumetricFog", false);
        snap.renderVolumetricFogDensity = getF32("RenderVolumetricFogDensity", 0.75f);
        snap.renderIndoorDust = getBool("RenderIndoorDust", true);
        snap.renderIndoorDustIntensity = getF32("RenderIndoorDustIntensity", 0.75f);

        snap.renderHdr10PaperWhiteNits = getF32("RenderHDR10PaperWhiteNits", 203.0f);
        snap.renderHdrEnabled = getBool("RenderHDREnabled", true);
        snap.renderSkySunlightScale = getF32("RenderSkySunlightScale", 1.0f);
        snap.renderHdrSkySunlightScale = getF32("RenderHDRSkySunlightScale", 1.0f);

        snap.renderFsaaType = getU32("RenderFSAAType", 3u);
        snap.renderCasSharpness = getF32("RenderCASSharpness", 0.4f);
        snap.renderVSyncEnable = getBool("RenderVSyncEnable", false);
        snap.renderNvidiaReflex = getU32("RenderNVIDIAReflex", 1u);
        if (!gSavedSettings.controlExists("RenderDynamicExposureEnabled"))
        {
            gSavedSettings.declareBOOL(
                "RenderDynamicExposureEnabled",
                true,
                "Enable dynamic HDR exposure adaptation",
                LLControlVariable::PERSIST_NONDFT);
        }
        snap.renderDynamicExposureEnabled = getBool("RenderDynamicExposureEnabled", true);
        snap.zeroGlModeActive = firedodoIsNativeD3D12ZeroGlModeActive();
        return snap;
    }

    inline double activeElapsedSeconds() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.elapsedSeconds
            : static_cast<double>(LLFrameTimer::getElapsedSeconds());
    }

    inline bool activeIsSnapshot() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.snapshot
            : gSnapshot;
    }

    inline bool activeIsCubeSnapshot() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.cubeSnapshot
            : gCubeSnapshot;
    }

    inline bool activeIsDisconnected() noexcept
    {
        return (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.disconnected
            : gDisconnected;
    }
    extern std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> sWorldTexGpuIsBc5Bits;
    extern std::atomic<U64> sWorldTexResidencyMutationEpoch;
    void clearWorldTexDirtyResidencySlots() noexcept;

    inline bool firedodoShouldCullDynamicCsmDraw(
        const D3D12NativeMeshDrawItem& draw,
        int actualArena,
        U32 ci,
        bool denseClubShadowScene) noexcept
    {
        const float maxHalf = std::max({
            draw.worldHalfExtents[0],
            draw.worldHalfExtents[1],
            draw.worldHalfExtents[2]});
        if (actualArena == 2)
        {
            // R79 (B1): Allow rigged avatar bodies into C0 and C1 even in dense clubs so avatar shadows
            // do not vanish beyond 6.8m when PCSS is active; keep small accessories (<0.45m) C0-only in clubs.
            if (ci >= 2u) return true;
            const float c1MinDim = denseClubShadowScene ? 0.45f : 0.15f;
            return (ci == 1u) && draw.hasLocalCenter && (maxHalf * 2.0f) < c1MinDim;
        }
        if (actualArena == 0 && !draw.isTerrain && draw.hasLocalCenter && maxHalf > 0.0f)
        {
            const float fullDim = maxHalf * 2.0f;
            if (ci == 1u && fullDim < 0.20f) return true;
            if (ci == 2u && fullDim < (denseClubShadowScene ? 1.00f : 0.50f)) return true;
            if (ci >= 3u && fullDim < (denseClubShadowScene ? 1.50f : 1.00f)) return true;
        }
        return false;
    }

    struct WorldTexRoleEntry
    {
        WorldTexRole role = WorldTexRole::Unknown;
        U32 slotId = 0xFFFFFFFFu;
    };
    extern std::mutex sWorldTexRolesMutex;
    extern std::unordered_map<U64, WorldTexRoleEntry> sWorldTexRoles;
    extern std::atomic<U64> sWorldTexRolesMutationEpoch;
    extern firedodo_d3d12_brdf_lut::Lut sPbrBrdfLut;
    extern std::array<std::atomic<U32>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotValidEpoch;
    extern std::array<std::atomic<U8>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotIsJellyDoll;
    extern std::array<std::atomic<U8>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotIncompleteTextures;

    inline constexpr U32 kPbrCapturedIbl = 1u << 17;
    inline constexpr U32 kOrderedRiggedAlphaPass = 3u;
    inline constexpr U32 kLegacyAlphaNearGeometry = 1u << 19;
    inline constexpr float kDirectPresentSkyClear[] = {0.14f, 0.22f, 0.36f, 1.0f};

    struct StaticCsmIndirectBatch
    {
        U64 byteOffset = 0u;
        U32 commandCount = 0u;
    };

    bool recordCacheOptEnabled() noexcept;
    bool bindlessSceneTrialEnabled() noexcept;
    bool executeIndirectTrialEnabled() noexcept;
    bool persistentGpuSceneEnabled() noexcept;
    bool staticCsmIndirectEnabled() noexcept;
    bool staticCsmIndirectProfilingEnabled() noexcept;
    bool hdrWorldColorEnabled() noexcept;
    bool pbrSdrColorTrialRequested() noexcept;
    bool nativeMainReverseZTrialEnabled() noexcept;
    bool directNativeAsyncComputeEnabled() noexcept;
    bool alphaIndirectTrialEnabled() noexcept;
    bool pbrEmissiveRgbTrialEnabled() noexcept;
    bool pbrCapturedIblTrialEnabled() noexcept;
    bool pbrAuthoredMaskTrialEnabled() noexcept;
    bool pbrRoleUvTrialEnabled() noexcept;
    bool pbrOpaqueMapOrderEnabled() noexcept;
    bool alphaGroupOrderTrialEnabled() noexcept;
    bool riggedAlphaOrderedTrialEnabled() noexcept;
    bool riggedAlphaWboitEnabled() noexcept;
    bool exactRiggedOitEnabled() noexcept;
    bool pbrGeometricAlphaTrialEnabled() noexcept;
    bool pbrAlphaSidednessTrialEnabled() noexcept;
    bool wboitTrialEnabled() noexcept;
    bool multiCommandListEnabled() noexcept;
    bool hashedHairAlphaTrialEnabled() noexcept;
    bool legacyAlphaNearGeometryEnabled() noexcept;
    bool legacyAlphaMayCrossNearAfterPull(const std::array<float, 16>& viewProjection,
        const std::array<float, 16>& model, const std::array<float, 3>& center,
        const std::array<float, 3>& halfExtents) noexcept;
    bool useLegacyAlphaNearGeometry(bool enabled, bool sceneHasBounds, bool terrain,
        unsigned int kind, unsigned int flags, unsigned int pass, unsigned int alphaPass) noexcept;
    U16 floatToFp16Bits(float val) noexcept;
    D3D12_CPU_DESCRIPTOR_HANDLE directPresentWorldRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap, bool separateWorldRtv) noexcept;
    D3D12_CPU_DESCRIPTOR_HANDLE directPresentUiLayerRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap) noexcept;
    D3D12_CPU_DESCRIPTOR_HANDLE directPresentCompositeRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap) noexcept;
    D3D12_CPU_DESCRIPTOR_HANDLE directPresentWorldHdrUpscaledRtv(
        ID3D12Device* device, ID3D12DescriptorHeap* heap) noexcept;

    inline void setWorldSlotBit(WorldSlotBitset& bits, U32 wi) noexcept
    {
        if (wi < kDirectNativeWorldTexSlotCount) bits[wi >> 6u] |= (U64{1} << (wi & 63u));
    }
    inline void clearWorldSlotBit(WorldSlotBitset& bits, U32 wi) noexcept
    {
        if (wi < kDirectNativeWorldTexSlotCount) bits[wi >> 6u] &= ~(U64{1} << (wi & 63u));
    }
    inline bool testWorldSlotBit(const WorldSlotBitset& bits, U32 wi) noexcept
    {
        return wi < kDirectNativeWorldTexSlotCount && (bits[wi >> 6u] & (U64{1} << (wi & 63u))) != 0u;
    }

    struct OpaqueSortEntry
    {
        U64 sortKey = 0u;
        U32 drawId = 0u;
        U32 di = 0u;
        float cx = 0.0f;
        float cy = 0.0f;
        float cz = 0.0f;
        U8 pipelineKind = 0u;
        U8 specializedKind = 0u;
        U8 arenaMode = 0u; // 0 = dynamic, 1 = static, 2 = gpuSkinned
        U8 hasValidCullBounds = 0u;
    };
    struct AlphaSortEntry
    {
        float distSq = 0.0f;
        float cz = 0.0f;
        U64 distMmBucket = 0u;
        U64 groupSortDistMm = 0u;
        U64 spatialGroupKey = 0u;
        U32 effectiveGroupOrder = UINT32_MAX;
        U32 alphaGroupOrder = 0u;
        U32 riggedAvatarId = 0u;
        U32 riggedSubmeshOrder = 0u;
        U32 drawId = 0u;
        U32 di = 0u;
        U8 isParticle = 0u;
        U8 groupDistNan = 0u;
    };

    struct ProjFrustumPlane
    {
        float nx = 0.0f;
        float ny = 0.0f;
        float nz = 0.0f;
        float nw = 0.0f;
        bool valid = false;
    };
    inline std::array<ProjFrustumPlane, 6> buildProjectorFrustumPlanes(const std::array<float, 16>& pvp) noexcept
    {
        std::array<ProjFrustumPlane, 6> projPlanes{};
        const float rawPlanes[6][4] = {
            {pvp[12] + pvp[0], pvp[13] + pvp[1], pvp[14] + pvp[2], pvp[15] + pvp[3]},
            {pvp[12] - pvp[0], pvp[13] - pvp[1], pvp[14] - pvp[2], pvp[15] - pvp[3]},
            {pvp[12] + pvp[4], pvp[13] + pvp[5], pvp[14] + pvp[6], pvp[15] + pvp[7]},
            {pvp[12] - pvp[4], pvp[13] - pvp[5], pvp[14] - pvp[6], pvp[15] - pvp[7]},
            {pvp[8],           pvp[9],           pvp[10],          pvp[11]},
            {pvp[12] - pvp[8], pvp[13] - pvp[9], pvp[14] - pvp[10], pvp[15] - pvp[11]},
        };
        for (int fi = 0; fi < 6; ++fi)
        {
            const float nLen = std::sqrt(
                rawPlanes[fi][0] * rawPlanes[fi][0] +
                rawPlanes[fi][1] * rawPlanes[fi][1] +
                rawPlanes[fi][2] * rawPlanes[fi][2]);
            if (std::isfinite(nLen) && nLen > 1e-6f && std::isfinite(rawPlanes[fi][3]))
            {
                const float invN = 1.0f / nLen;
                projPlanes[static_cast<std::size_t>(fi)] = {
                    rawPlanes[fi][0] * invN,
                    rawPlanes[fi][1] * invN,
                    rawPlanes[fi][2] * invN,
                    rawPlanes[fi][3] * invN,
                    true};
            }
        }
        return projPlanes;
    }
    inline bool drawOverlapsProjectorFrustum(
        const D3D12NativeMeshDrawItem& draw,
        const std::array<float, 4>& sp,
        const std::array<ProjFrustumPlane, 6>& projPlanes) noexcept
    {
        const auto& m = draw.worldMatrixCamRel;
        const float lx = draw.hasLocalCenter ? draw.localCenter[0] : 0.0f;
        const float ly = draw.hasLocalCenter ? draw.localCenter[1] : 0.0f;
        const float lz = draw.hasLocalCenter ? draw.localCenter[2] : 0.0f;
        const float dcx = m[0] * lx + m[1] * ly + m[2] * lz + m[3];
        const float dcy = m[4] * lx + m[5] * ly + m[6] * lz + m[7];
        const float dcz = m[8] * lx + m[9] * ly + m[10] * lz + m[11];
        float hx = draw.worldHalfExtents[0];
        float hy = draw.worldHalfExtents[1];
        float hz = draw.worldHalfExtents[2];
        if (!draw.hasLocalCenter || (hx + hy + hz) <= 0.001f)
        {
            hx = std::max(hx, 0.5f * std::sqrt(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]));
            hy = std::max(hy, 0.5f * std::sqrt(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]));
            hz = std::max(hz, 0.5f * std::sqrt(m[2] * m[2] + m[6] * m[6] + m[10] * m[10]));
        }
        const float drawSphRad = std::sqrt(hx * hx + hy * hy + hz * hz);
        const float rx = dcx - sp[0];
        const float ry = dcy - sp[1];
        const float rz = dcz - sp[2];
        const float distSq = rx * rx + ry * ry + rz * rz;
        const float maxReach = sp[3] + drawSphRad + 0.5f;
        if (distSq > (maxReach * maxReach))
        {
            return false;
        }
        if (drawSphRad < 0.08f && distSq > 36.0f)
        {
            return false;
        }
        for (const auto& pl : projPlanes)
        {
            if (pl.valid && (pl.nx * dcx + pl.ny * dcy + pl.nz * dcz + pl.nw) < (-drawSphRad - 0.15f))
            {
                return false;
            }
        }
        return true;
    }

    struct CsmCpuTrace
    {
        struct Interval
        {
            U64 beginNs = 0u;
            U64 endNs = 0u;
        };
        struct Task
        {
            const char* kind = nullptr;
            DWORD thread = 0u;
            Interval task;
            Interval csm;
            bool recordedCsm = false;
            U32 shadowDraws = 0u;
            U32 overlayDraws = 0u;
            U32 staticIndirectCalls = 0u;
            U32 staticIndirectDraws = 0u;
        };
        const std::chrono::steady_clock::time_point epoch = std::chrono::steady_clock::now();
        const DWORD caller = GetCurrentThreadId();
        std::array<Task, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists> tasks{};
        std::size_t taskCount = 0u;
        bool parallelTasks = false;
        Interval dispatch;
        Interval stage1Close;

        U64 now() const noexcept
        {
            return static_cast<U64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - epoch).count());
        }
    };

    struct ScopedCsmCpuRecord
    {
        const CsmCpuTrace* trace;
        CsmCpuTrace::Task* task;
        const WorkerSceneRecordStats& stats;

        ScopedCsmCpuRecord(const CsmCpuTrace* frame, CsmCpuTrace::Task* output,
                           const WorkerSceneRecordStats& recordStats) noexcept
            : trace(frame), task(output), stats(recordStats)
        {
            if (!task) return;
            task->recordedCsm = true;
            task->shadowDraws = stats.shadowDrawCount;
            task->overlayDraws = stats.csmDynamicOverlayDraws;
            task->staticIndirectCalls = stats.csmStaticIndirectBatches;
            task->staticIndirectDraws = stats.csmStaticIndirectDraws;
            task->csm.beginNs = trace->now();
        }

        ~ScopedCsmCpuRecord() noexcept
        {
            if (!task) return;
            task->csm.endNs = trace->now();
            task->shadowDraws = stats.shadowDrawCount - task->shadowDraws;
            task->overlayDraws = stats.csmDynamicOverlayDraws - task->overlayDraws;
            task->staticIndirectCalls = stats.csmStaticIndirectBatches - task->staticIndirectCalls;
            task->staticIndirectDraws = stats.csmStaticIndirectDraws - task->staticIndirectDraws;
        }
    };

    struct SceneRecordedDrawViews
    {
        const U32* staticOpaqueShadowPtr = nullptr;
        std::size_t staticOpaqueShadowCount = 0u;
        const U32* dynamicOpaqueShadowPtr = nullptr;
        std::size_t dynamicOpaqueShadowCount = 0u;
        const U32* staticMaskedShadowPtr = nullptr;
        std::size_t staticMaskedShadowCount = 0u;
        const U32* dynamicMaskedShadowPtr = nullptr;
        std::size_t dynamicMaskedShadowCount = 0u;
        std::array<const U32*, kDirectNativeCsmCascadeCount> staticOpaqueShadowCascadePtr{};
        std::array<std::size_t, kDirectNativeCsmCascadeCount> staticOpaqueShadowCascadeCount{};
        std::array<const U32*, kDirectNativeCsmCascadeCount> dynamicOpaqueShadowCascadePtr{};
        std::array<std::size_t, kDirectNativeCsmCascadeCount> dynamicOpaqueShadowCascadeCount{};
        std::array<const U32*, kDirectNativeCsmCascadeCount> staticMaskedShadowCascadePtr{};
        std::array<std::size_t, kDirectNativeCsmCascadeCount> staticMaskedShadowCascadeCount{};
        std::array<const U32*, kDirectNativeCsmCascadeCount> dynamicMaskedShadowCascadePtr{};
        std::array<std::size_t, kDirectNativeCsmCascadeCount> dynamicMaskedShadowCascadeCount{};
        const OpaqueSortEntry* sortedOpaquePtr = nullptr;
        std::size_t sortedOpaqueCount = 0u;
        const OpaqueSortEntry* mirrorOnlyOpaquePtr = nullptr;
        std::size_t mirrorOnlyOpaqueCount = 0u;
        const U32* waterDrawIndicesPtr = nullptr;
        std::size_t waterDrawIndicesCount = 0u;
        const U32* waterExclusionDrawIndicesPtr = nullptr;
        std::size_t waterExclusionDrawIndicesCount = 0u;
        const AlphaSortEntry* sortedAlphaPtr = nullptr;
        std::size_t sortedAlphaCount = 0u;
        const AlphaSortEntry* mirrorOnlyAlphaPtr = nullptr;
        std::size_t mirrorOnlyAlphaCount = 0u;
        const AlphaSortEntry* preWaterAlphaPtr = nullptr;
        std::size_t preWaterAlphaCount = 0u;
        const AlphaSortEntry* postWaterAlphaPtr = nullptr;
        std::size_t postWaterAlphaCount = 0u;
        const U32* drawToPacketIdxPtr = nullptr;
        std::size_t drawToPacketIdxCount = 0u;
        const U8* prepassDrawModePtr = nullptr;
        std::size_t prepassDrawModeCount = 0u;
        const U8* drawCsmCascadeMaskPtr = nullptr;
        std::size_t drawCsmCascadeMaskCount = 0u;
    };

    struct RecordedWorldTexUpload
    {
        U32 slot = 0u;
        U32 extent = 0u;
    };

    struct PerListMeshBindState
    {
        int currentBoundArenaMode = -1;
        ID3D12PipelineState* currentBoundPso = nullptr;
        U32 lastRawSlot1 = 0xFFFFFFFFu;
        U32 lastRawSlot4 = 0xFFFFFFFFu;
        U32 lastRawSlot5 = 0xFFFFFFFFu;
        U32 lastRawSlot6 = 0xFFFFFFFFu;
        U32 lastResolvedSlot4 = 0u;
        U32 lastResolvedSlot5 = 0u;
        U32 lastResolvedSlot6 = 0u;
        U32 lastBoundSlot1 = 0xFFFFFFFFu;
        U32 lastBoundSlot4 = 0u;
        U32 lastBoundSlot5 = 0u;
        U32 lastBoundSlot6 = 0u;
        float lastMatConsts[12] = {-9999.0f};
        bool hasLastWorldMat = false;
        std::array<float, 16> lastWorldMat{};
        std::array<float, 4> lastEmissiveRgb{};
    };

    enum class AlphaIndirectSubPass : U8
    {
        PreWaterAlpha = 0u,
        PreWaterBodyDepth = 1u,
        Water = 2u,
        PostWaterAlpha = 3u,
        PreWaterWboit = 4u,
        PostWaterWboit = 5u
    };
    struct AlphaIndirectRun
    {
        AlphaIndirectSubPass subPass = AlphaIndirectSubPass::PreWaterAlpha;
        U32 startCmd = 0u;
        U32 cmdCount = 0u;
        ID3D12PipelineState* pso = nullptr;
        int arena = -1;
        U32 modeFlags = 0u;
        bool vrsCoarse = false;
        bool isWboitRun = false;
        bool isPpllRun = false;
        bool hasWboitScissor = false;
        D3D12_RECT wboitScissor{0, 0, 0, 0};
    };
    struct AlphaIndirectFramePlan
    {
        bool ready = false;
        U32 totalDraws = 0u;
        U32 totalRuns = 0u;
        U32 vrs2x2Draws = 0u;
        U32 twoPassSkippedDraws = 0u;
        U32 copyBytes = 0u;
        U32 additiveAlphaDraws = 0u;
        U32 preWaterBodyDepthDraws = 0u;
        U64 riggedAlphaOrderedDraws = 0u;
        U64 riggedAlphaTwoPassDraws = 0u;
        U64 riggedAlphaWboitDraws = 0u;
        U64 riggedAlphaPpllDraws = 0u;
        U64 riggedPbrGeometricAlphaDraws = 0u;
        U64 pbrGeometricAlphaDraws = 0u;
        U64 pbrAlphaSidednessDraws = 0u;
        U32 furShellAlphaDraws = 0u;
        U32 furShellPpllDraws = 0u;
        U32 unlitAlphaDraws = 0u;
        U32 pbrLitAlphaDraws = 0u;
        U32 legacyLitAlphaDraws = 0u;
        U32 ppllBracketCount = 0u;
        U32 staticArenaDraws = 0u;
        U32 dynamicArenaDraws = 0u;
        std::array<U32, 6> subPassRunBegin{};
        std::array<U32, 6> subPassRunEnd{};
    };

    struct PendingWorldTexAllocCommit
    {
        U32 wi = 0u;
        ID3D12Resource* oldTex = nullptr;
        U64 oldAllocBytes = 0u;
        U64 oldRetireBytes = 0u;
        U32 oldLogicalGpuBytes = 0u;
        U32 oldSubmittedExtent = 0u;
        bool oldInSrvState = false;
        ID3D12Resource* newTex = nullptr;
        U64 newPhysBytes = 0u;
        U16 oldWidth = 0u;
        U16 oldHeight = 0u;
        U8 oldMipCount = 0u;
        U32 oldSrcExtent = 0u;
    };

    struct AsyncTexToSrvItem
    {
        U32 wi = 0u;
        ID3D12Resource* resource = nullptr;
    };

    struct DirectNativePresentTlsState
    {
        U64 sCsmWorldTexUploadEpoch = 0u;
        std::array<U64, kDirectNativeWorldTexSlotCount> sFrameWorldTexKeySnap{};
        std::array<std::uintptr_t, kDirectNativeWorldTexSlotCount> sFrameWorldTexResSnap{};
        std::array<U64, kDirectNativeWorldTexSlotCount> sFrameWorldTexSnapStamp{};
        U64 sFrameWorldTexSnapEpoch = 0u;
        std::array<U64, kDirectNativeWorldTexSlotCount> sWorldTexRoleCacheKey{};
        std::array<U64, kDirectNativeWorldTexSlotCount> sWorldTexRoleCacheStamp{};
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> sWorldTexRoleCacheFullChannelsBits{};
        U64 sWorldTexRoleCacheEpoch = 0u;
        U64 sWorldTexRoleCacheMutationEpoch = 0u;
        U64 sWorldTexRoleUpgradeEpoch = 0u;
        std::vector<U32> sStaticOpaqueShadowDraws;
        std::vector<U32> sDynamicOpaqueShadowDraws;
        std::vector<U32> sStaticMaskedShadowDraws;
        std::vector<U32> sDynamicMaskedShadowDraws;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount> sStaticOpaqueShadowByCascade;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount> sDynamicOpaqueShadowByCascade;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount> sStaticMaskedShadowByCascade;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount> sDynamicMaskedShadowByCascade;
        std::vector<U8> sDrawCsmCascadeMask;
        std::vector<U8> sDrawEffectiveDynamicShadow;
        std::vector<U8> sDrawShadowMapsWithout; // one bit per cascade whose stored map lacks the draw
        std::vector<OpaqueSortEntry> sSortedOpaqueDraws;
        std::vector<OpaqueSortEntry> sOpaqueMergeScratch;
        std::vector<OpaqueSortEntry> sMirrorOnlyOpaqueDraws;
        std::vector<U32> sWaterDrawIndices;
        std::vector<U32> sWaterExclusionDrawIndices;
        std::vector<AlphaSortEntry> sSortedAlphaDraws;
        std::vector<AlphaSortEntry> sMirrorOnlyAlphaDraws;
        struct FurShellUpsampleEntry
        {
            U32 drawIdx = 0u;
            U32 drawPacketIdx = 0u;
            U32 shellCount = 0u;
            U32 furDescIdx = 0u;
            U32 arenaMode = 0u;
            U32 collapsedFirstIdx = 0u;
            U32 collapsedIdxCount = 0u;
            U8  useCollapsedIb = 0u;
            float distSq = 0.0f;
        };
        std::vector<FurShellUpsampleEntry> sFurShellUpsampleDraws;
        std::vector<U32> sDrawToPacketIdx;
        std::vector<U32> sDrawToStagedPacketIdx;
        std::vector<U8> sPrepassDrawMode;
        std::vector<AlphaSortEntry> sPreWaterAlphaDraws;
        std::vector<AlphaSortEntry> sPostWaterAlphaDraws;
        std::vector<FiredodoGpuDrawPacket> sStagedDrawPackets;
        std::vector<FiredodoGpuCullBounds> sStagedCullBounds;
        std::vector<FiredodoGpuInstanceMetaV1> sStagedDxrInstanceMeta;
        std::vector<FiredodoGpuDrawTexMatrix2x3> sUniqueDrawTexMatrices;
        std::vector<U32> sDrawToTexMatrixMeta0Bits;
        std::vector<FiredodoGpuIndirectDrawCmd> sAlphaIndirectCmds;
        std::vector<AlphaIndirectRun> sAlphaIndirectRuns;
        std::vector<AsyncTexToSrvItem> sAsyncCopyToSrvItems;
        std::vector<AsyncTexToSrvItem> sBcnComputeToSrvItems;
        std::vector<PendingGpuBcnReadbackItem> sStagedGpuBcnReadbacks;
    };

    DirectNativePresentTlsState& directNativePresentTlsState() noexcept;

    struct DirectNativePresentRecorder
    {
        explicit DirectNativePresentRecorder(
            FiredodoD3D12NativeCutoverState& inSt,
            U32 inWidth,
            U32 inHeight,
            ID3D12Resource* inSwapBackBuffer,
            bool inAllowOffscreenNativeUi,
            const FiredodoDxrPrePostDispatch* inPrePostDxr,
            bool* inOutPrePostDispatched) noexcept
            : st(inSt)
            , width(inWidth)
            , height(inHeight)
            , swapChainBackBuffer(inSwapBackBuffer)
            , allowOffscreenNativeUi(inAllowOffscreenNativeUi)
            , prePostDxr(inPrePostDxr)
            , outPrePostDispatched(inOutPrePostDispatched)
            , tls(directNativePresentTlsState())
            , ng(nextGenState())
            , perf(inSt.lastFramePerfStats)
            , csmIndEngine(firedodo_d3d12_csm_indirect::globalCsmIndirectEngine())
            , textureTrace(worldTextureTrace())
        {}

        using CpuPhase = NativeSceneCpuPhase;
        FiredodoD3D12NativeCutoverState& st;
        U32 width = 0u;
        U32 height = 0u;
        ID3D12Resource* swapChainBackBuffer = nullptr;
        bool allowOffscreenNativeUi = false;
        const FiredodoDxrPrePostDispatch* prePostDxr = nullptr;
        bool* outPrePostDispatched = nullptr;
        DirectNativePresentTlsState& tls;
        DirectNativeNextGenState& ng;
        D3D12FramePerfStats& perf;
        decltype(firedodo_d3d12_csm_indirect::globalCsmIndirectEngine()) csmIndEngine;
        WorldTextureTrace& textureTrace;
        bool* earlyPreGfxComputeSubmittedPtr = nullptr;
        bool* earlyCopySubmittedPtr = nullptr;
        bool* earlyBcnSubmittedPtr = nullptr;
        ID3D12GraphicsCommandList** unsubmittedOpenWorkerListsPtr = nullptr;
        U32* unsubmittedOpenWorkerCountPtr = nullptr;
        std::optional<NativeSceneCpuPhaseScope> vertexUploadCpuStorage{};
        std::chrono::steady_clock::time_point tVbUpload0{};
        std::optional<NativeSceneCpuPhaseScope> preDrawSetupCpuStorage{};

        U64& sCsmWorldTexUploadEpoch = tls.sCsmWorldTexUploadEpoch;
        std::array<U64, kDirectNativeWorldTexSlotCount>& sFrameWorldTexKeySnap = tls.sFrameWorldTexKeySnap;
        std::array<std::uintptr_t, kDirectNativeWorldTexSlotCount>& sFrameWorldTexResSnap = tls.sFrameWorldTexResSnap;
        std::array<U64, kDirectNativeWorldTexSlotCount>& sFrameWorldTexSnapStamp = tls.sFrameWorldTexSnapStamp;
        U64& sFrameWorldTexSnapEpoch = tls.sFrameWorldTexSnapEpoch;
        std::array<U64, kDirectNativeWorldTexSlotCount>& sWorldTexRoleCacheKey = tls.sWorldTexRoleCacheKey;
        std::array<U64, kDirectNativeWorldTexSlotCount>& sWorldTexRoleCacheStamp = tls.sWorldTexRoleCacheStamp;
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u>& sWorldTexRoleCacheFullChannelsBits = tls.sWorldTexRoleCacheFullChannelsBits;
        U64& sWorldTexRoleCacheEpoch = tls.sWorldTexRoleCacheEpoch;
        U64& sWorldTexRoleCacheMutationEpoch = tls.sWorldTexRoleCacheMutationEpoch;
        U64& sWorldTexRoleUpgradeEpoch = tls.sWorldTexRoleUpgradeEpoch;
        std::vector<U32>& sStaticOpaqueShadowDraws = tls.sStaticOpaqueShadowDraws;
        std::vector<U32>& sDynamicOpaqueShadowDraws = tls.sDynamicOpaqueShadowDraws;
        std::vector<U32>& sStaticMaskedShadowDraws = tls.sStaticMaskedShadowDraws;
        std::vector<U32>& sDynamicMaskedShadowDraws = tls.sDynamicMaskedShadowDraws;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount>& sStaticOpaqueShadowByCascade = tls.sStaticOpaqueShadowByCascade;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount>& sDynamicOpaqueShadowByCascade = tls.sDynamicOpaqueShadowByCascade;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount>& sStaticMaskedShadowByCascade = tls.sStaticMaskedShadowByCascade;
        std::array<std::vector<U32>, kDirectNativeCsmCascadeCount>& sDynamicMaskedShadowByCascade = tls.sDynamicMaskedShadowByCascade;
        std::vector<U8>& sDrawCsmCascadeMask = tls.sDrawCsmCascadeMask;
        std::vector<U8>& sDrawEffectiveDynamicShadow = tls.sDrawEffectiveDynamicShadow;
        std::vector<U8>& sDrawShadowMapsWithout = tls.sDrawShadowMapsWithout;
        std::vector<OpaqueSortEntry>& sSortedOpaqueDraws = tls.sSortedOpaqueDraws;
        std::vector<OpaqueSortEntry>& sOpaqueMergeScratch = tls.sOpaqueMergeScratch;
        std::vector<OpaqueSortEntry>& sMirrorOnlyOpaqueDraws = tls.sMirrorOnlyOpaqueDraws;
        std::vector<U32>& sWaterDrawIndices = tls.sWaterDrawIndices;
        std::vector<U32>& sWaterExclusionDrawIndices = tls.sWaterExclusionDrawIndices;
        std::vector<AlphaSortEntry>& sSortedAlphaDraws = tls.sSortedAlphaDraws;
        std::vector<AlphaSortEntry>& sMirrorOnlyAlphaDraws = tls.sMirrorOnlyAlphaDraws;
        std::vector<DirectNativePresentTlsState::FurShellUpsampleEntry>& sFurShellUpsampleDraws = tls.sFurShellUpsampleDraws;
        std::vector<U32>& sDrawToPacketIdx = tls.sDrawToPacketIdx;
        std::vector<U32>& sDrawToStagedPacketIdx = tls.sDrawToStagedPacketIdx;
        std::vector<U8>& sPrepassDrawMode = tls.sPrepassDrawMode;
        std::vector<AlphaSortEntry>& sPreWaterAlphaDraws = tls.sPreWaterAlphaDraws;
        std::vector<AlphaSortEntry>& sPostWaterAlphaDraws = tls.sPostWaterAlphaDraws;
        std::vector<FiredodoGpuDrawPacket>& sStagedDrawPackets = tls.sStagedDrawPackets;
        std::vector<FiredodoGpuCullBounds>& sStagedCullBounds = tls.sStagedCullBounds;
        std::vector<FiredodoGpuInstanceMetaV1>& sStagedDxrInstanceMeta = tls.sStagedDxrInstanceMeta;
        std::vector<FiredodoGpuDrawTexMatrix2x3>& sUniqueDrawTexMatrices = tls.sUniqueDrawTexMatrices;
        std::vector<U32>& sDrawToTexMatrixMeta0Bits = tls.sDrawToTexMatrixMeta0Bits;
        std::vector<FiredodoGpuIndirectDrawCmd>& sAlphaIndirectCmds = tls.sAlphaIndirectCmds;
        std::vector<AlphaIndirectRun>& sAlphaIndirectRuns = tls.sAlphaIndirectRuns;
        std::vector<AsyncTexToSrvItem>& sAsyncCopyToSrvItems = tls.sAsyncCopyToSrvItems;
        std::vector<AsyncTexToSrvItem>& sBcnComputeToSrvItems = tls.sBcnComputeToSrvItems;
        std::vector<PendingGpuBcnReadbackItem>& sStagedGpuBcnReadbacks = tls.sStagedGpuBcnReadbacks;

        float mainDepthClear = 1.0f;
        std::chrono::steady_clock::time_point tRecordStart{};
        DXGI_FORMAT fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
        bool hdr10ActiveThisFrame = false;
        bool sdrWorldColor = false;
        bool hdrWorldColor = false;
        CutoverScenePacketSlot* activePktSlot = nullptr;
        FiredodoRenderSettingsSnapshot pktSettingsFallback{};
        const FiredodoRenderSettingsSnapshot* pktSettingsPtr = nullptr;
        const std::vector<D3D12NativeSceneVertex>* pktSceneVertsPtr = nullptr;
        const std::vector<U32>* pktSceneIndicesPtr = nullptr;
        const std::vector<D3D12NativeMeshDrawItem>* pktSceneDrawsPtr = nullptr;
        const std::vector<D3D12PickableObjectRecord>* pktPickableObjsPtr = nullptr;
        const D3D12SceneTextureKeyPacket* pktSceneTexPacketPtr = nullptr;
        const std::vector<PbrRoleUvPair>* pktScenePbrRolePairsPtr = nullptr;
        const std::vector<D3D12NativeSceneVertex>* pktImpostorVertsPtr = nullptr;
        const std::vector<U32>* pktImpostorIndicesPtr = nullptr;
        const std::vector<D3D12NativeMeshDrawItem>* pktImpostorDrawsPtr = nullptr;
        const std::vector<FiredodoAvatarImpostorBakeJob>* pktImpostorJobsPtr = nullptr;
        const std::vector<FiredodoAvatarImpostorBillboardItem>* pktImpostorBillboardsPtr = nullptr;
        const std::vector<FiredodoProxyMaterialDrawEntry>* pktProxyMaterialDrawsPtr = nullptr;
        bool pktProxyMaterialDrawsAnyTexMatrix = false;
        const std::vector<D3D12NativeSceneVertex>* pktWaterExclVertsPtr = nullptr;
        const std::vector<U32>* pktWaterExclIndicesPtr = nullptr;
        const std::vector<D3D12NativeMeshDrawItem>* pktWaterExclDrawsPtr = nullptr;
        const std::vector<FiredodoD3D12SelectionVertex>* pktSelectionOutlineVertsPtr = nullptr;
        const D3D12NativeSelectionFaceOverlay* pktSelectionFaceOverlayPtr = nullptr;
        const std::vector<D3D12NativeSelectionOutlineItem>* pktSelectionOutlinesPtr = nullptr;
        const std::vector<D3D12NativeSceneVertex>* pktSelectionMeshVertsPtr = nullptr;
        const std::vector<U32>* pktSelectionMeshIndicesPtr = nullptr;
        const std::vector<FiredodoGpuPunctualLight>* pktPunctualLightsPtr = nullptr;
        const std::vector<FiredodoGpuTerrainRegionMaterial>* pktTerrainRegionsPtr = nullptr;
        const std::vector<FiredodoGpuRegionWaterEntry>* pktRegionWaterEntriesPtr = nullptr;
        const std::array<std::array<float, 4>, kDirectNativeProjectorShadowSlotCount>* pktProjectorSpheresPtr = nullptr;
        const std::array<std::array<float, 16>, kDirectNativeProjectorShadowSlotCount>* pktProjectorViewProjsPtr = nullptr;
        const std::array<float, 16>* pktViewMatrixPtr = nullptr;
        const std::array<float, 16>* pktProjMatrixPtr = nullptr;
        const std::array<float, 16>* pktViewProjMatrixPtr = nullptr;
        const std::array<float, 16>* pktInvViewProjMatrixPtr = nullptr;
        const std::array<float, 3>* pktCamOriginPtr = nullptr;
        const std::array<float, 3>* pktSunDirPtr = nullptr;
        const std::array<float, 2>* pktJitterPixelsPtr = nullptr;
        const FiredodoEepSkyParams* pktEepSkyParamsPtr = nullptr;
        const std::array<float, 4>* pktEepSunColorPtr = nullptr;
        const std::array<float, 4>* pktEepAmbientColorPtr = nullptr;
        const std::array<float, 4>* pktEepZenithMoonPtr = nullptr;
        const std::array<float, 4>* pktEepHorizonHazePtr = nullptr;
        const std::array<float, 4>* pktEepCloudColorPtr = nullptr;
        const std::array<float, 4>* pktEepWaterFogColorPtr = nullptr;
        const firedodo_native::TerrainLightingParameters* pktPbrSkyLightingPtr = nullptr;
        const std::array<float, 16>* pktPlanarMirrorVpPtr = nullptr;
        const std::array<float, 4>* pktPlanarMirrorPlanePtr = nullptr;
        const std::array<float, 2>* pktCloudScrollXYPtr = nullptr;
        const std::array<float, 4>* pktCloudScaleCoverageDensityPtr = nullptr;
        const std::array<float, 3>* pktMoonDirectionPtr = nullptr;
        const std::array<float, 2>* pktMoonPhaseAndBrightnessPtr = nullptr;
        const std::array<float, 2>* pktStarBrightnessAndTimePtr = nullptr;
        const std::array<float, 4>* pktSunBillboardUpAndScalePtr = nullptr;
        const std::array<float, 4>* pktMoonBillboardUpAndScalePtr = nullptr;
        const std::array<std::array<float, 4>, kFiredodoMaxActiveMultiProbes>* pktLocalProbePosAndRadiusPtr = nullptr;
        const std::array<std::array<float, 4>, kFiredodoMaxActiveMultiProbes>* pktLocalProbeExtentsAndAmbiancePtr = nullptr;
        const std::array<U64, kFiredodoMaxActiveMultiProbes>* pktLocalProbeKeysPtr = nullptr;
        const std::array<std::array<float, 4>, kFiredodoMaxActiveMultiProbes>* pktLocalProbeInvQuatPtr = nullptr;
        const CutoverDisplayAndExposurePolicy* pktDisplayPolicyPtr = nullptr;
        const std::array<float, 16>* activeShadowViewProjPtr = nullptr;
        const std::vector<D3D12NativeSceneVertex>* activeVertsPtr = nullptr;
        const std::vector<U32>* activeIndicesPtr = nullptr;
        const std::vector<D3D12NativeMeshDrawItem>* activeDrawsPtr = nullptr;
        std::vector<D3D12NativeSceneVertex> fallbackVerts{};
        std::vector<U32> fallbackIndices{};
        std::vector<D3D12NativeMeshDrawItem> fallbackDraws{};
        const D3D12SceneTextureKeyPacket* activeTextureKeyPacket = nullptr;
        bool usingPrimarySceneDraws = false;
        U32 pktCloudNoiseSlot = 0u;
        U32 pktSunSlot = 0u;
        U32 pktMoonSlot = 0u;
        U32 pktProjectorShadowCount = 0u;
        U64 pktLocalProbeSceneRegion = 0u;
        U64 pktStaticArenaGeneration = 0u;
        bool frameSnapshotFlag = false;
        bool frameCubeSnapshotFlag = false;
        bool zeroGlStartupOrDisconnected = false;
        U32 renderW = 0u;
        U32 renderH = 0u;
        bool dlssPreparedThisFrame = false;
        bool fsr3PreparedThisFrame = false;
        bool nativeTaaActiveThisFrame = false;
        U32 slot = 0u;
        U32 activeSamplerBankBase = 0u;
        ID3D12GraphicsCommandList* cmdList = nullptr;
        bool worldTeleportedThisFrame = false;
        bool probeScene = false;
        NativeSceneCpuProbe frameCpuProbe{};
        const NativeSceneCpuProbe* cpuProbe = nullptr;
        std::array<U64, 2> tracedWorldKeys{};
        bool traceWorldDraws = false;
        std::array<U32, 2> tracedWorldDrawSlots{};
        std::optional<D3D12WorldTextureUseSample> submittedWorldTextures{};
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> recordedWorldTexUploadMask{};
        bool asyncComputeEnabledThisFrame = false;
        bool alphaIndirectEnabledThisFrame = false;
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> asyncCopyWorldTexUploadMask{};
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> gpuBcnWorldTexUploadMask{};
        std::atomic<bool> asyncCopyBatchReferencedByFrame{false};
        std::atomic<bool> gpuBcnBatchReferencedByFrame{false};
        bool preGfxComputeSubmitted = false;
        U64 preGfxComputeSigVal = 0u;
        bool asyncSkinThisFrame = false;
        bool asyncClusterThisFrame = false;
        bool asyncStage1CullThisFrame = false;
        std::array<S32, 3> curQuantizedSunDir{};
        bool rtxReplaceShadowsActive = false;
        U32 activeShadowDim = 512u;
        float timeSec = 0.0f;
        bool planarMirrorTargetsReadyThisFrame = false;
        bool gtaoTargetsReadyThisFrame = false;
        bool screenShadowTargetsReadyThisFrame = false;
        bool screenShadowPassReadyThisFrame = false;
        ID3D12Resource* screenShadowPrevDxrTexThisFrame = nullptr;
        ID3D12Resource* screenShadowCurLinDepthTexThisFrame = nullptr;
        bool screenShadowPrevLinDepthValidThisFrame = false;
        bool screenShadowIsCurrentFrameDxrThisFrame = false;
        bool splitDxrSunShadowThisFrame = false;
        U32 phase1ASubmittedListCount = 0u;
        std::array<ID3D12GraphicsCommandList*, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists + 1u> phase1ASubmittedLists{};
        U32 phase1ANextWorkerPoolSlot = 0u;
        bool phase1AUsedMultiCl = false;
        U64 dxrStaticTexMatrixDigestThisFrame = 0u;
        U32 drawTexMatrixCountThisFrame = 0u;
        bool csmShadowDetailEnabled = false;
        U32 activeProjectorShadowCount = 0u;
        bool reverseMainDepthPrepass = false;
        U32 pbrRoleUvPairCount = 0u;
        U32 srvFrameDescriptorBase = 0u;
        D3D12_CPU_DESCRIPTOR_HANDLE frameSrvCpu{};
        bool pbrEmissiveRgb = false;
        bool capturedIblReady = false;
        std::array<float, 4> lastPbrEmissiveRgb{};
        D3D12_GPU_DESCRIPTOR_HANDLE defaultWhiteSrv{};
        U32 recordedWorldMediaRevision = 0u;
        U64 curWorldTexSnapEpoch = 0u;
        U64 frameWorldMediaKeySnap = 0u;
        U32 frameWorldMediaSlotSnap = 0u;
        U32 frameWorldMediaRevSnap = 0u;
        U32 frameWorldMediaSrvSlotSnap = 0u;
        U32 frameWorldMediaActiveRevSnap = 0u;
        bool dynamicBuffersReady = false;
        D3D12_VERTEX_BUFFER_VIEW dynamicVbv{};
        D3D12_INDEX_BUFFER_VIEW dynamicIbv{};
        std::optional<DirectNativeStaticArenaUploadBatch> staticArenaBatchStorage{};
        bool staticBuffersReady = false;
        D3D12_VERTEX_BUFFER_VIEW staticVbv{};
        D3D12_INDEX_BUFFER_VIEW staticIbv{};
        std::optional<DirectNativeGpuSkinningBatch> gpuSkinBatchStorage{};
        U32 prevDrawWorldMatrixCount = 0u;
        bool gpuSkinnedBuffersReady = false;
        bool gpuPreviousSkinnedPositionsReady = false;
        D3D12_VERTEX_BUFFER_VIEW gpuSkinnedVbv{};
        D3D12_INDEX_BUFFER_VIEW gpuRiggedIbv{};
        bool sceneBuffersReady = false;
        WorldSlotBitset slotPacketValidBits{};
        WorldSlotBitset slotExtentReadyBits{};
        WorldSlotBitset slotNonBc5BindableBits{};
        WorldSlotBitset slotNeedsFullChannelsUpgradeBits{};
        bool anyTexMatrixDrawsThisFrame = false;
        bool anyBayerDitherActiveThisFrame = false;
        bool hasPrecomputedStaticOpaqueCsmHash = false;
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> precomputedOpaqueStaticCount{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> precomputedStaticOpaqueSum{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> precomputedStaticOpaqueXor{};
        bool hasPrecomputedDxrStaticDigest = false;
        U64 precomputedDxrStaticMaterialDigest = 0u;
        U64 precomputedDxrStaticCandCount = 0u;
        firedodo_d3d12_csm_indirect::CsmStaticCandidateDigest csmGpuDigest{};
        bool gpuCsmIndirectWant = false;
        bool gpuCsmIndirectActiveThisFrame = false;
        bool hashedHairAlphaActiveThisFrame = false;
        std::size_t pureOpaqueDrawCount = 0u;
        bool wantTwoPassWaterAlphaSplit = false;
        std::array<bool, kDirectNativeCsmStaticCacheCascadeCount> pendingStaticShadowSliceCommit{};
        U32 pendingStaticShadowHitMask = 0u;
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> pendingStaticShadowHash{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> pendingStaticShadowMaskedTexHash{};
        std::array<U64, kDirectNativeCsmStaticCacheCascadeCount> pendingStaticShadowMovedMask{};
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> pendingStaticShadowOpaqueCount{};
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> pendingStaticShadowMaskedCount{};
        bool csmCanUseStaticShadowCache = false;
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> csmCurOpaqueStaticCount{};
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> csmCurMaskedStaticCount{};
        std::array<bool, kDirectNativeCsmStaticCacheCascadeCount> csmSliceCacheHit{};
        U32 csmSliceHitMask = 0u;
        std::array<U32, kDirectNativeCsmStaticCacheCascadeCount> csmMissCascades{};
        U32 csmNumCacheMissSlices = 0u;
        ID3D12Resource* curStaticShadowVb = nullptr;
        ID3D12Resource* curStaticShadowIb = nullptr;
        U64 curStaticShadowArenaGen = 0u;
        U8 csmDeferredInitClearMask = 0u;
        U8 csmDynamicOverlayCascadeMask = 0u;
        U8 csmStaticCopyCascadeMask = 0x0Fu;
        bool projCanUseStaticShadowCache = false;
        std::array<bool, kDirectNativeProjectorShadowSlotCount> projSliceCacheHit{};
        std::array<bool, kDirectNativeProjectorShadowSlotCount> projSliceHasDynamicCasters{};
        std::array<bool, kDirectNativeProjectorShadowSlotCount> pendingProjShadowSliceCommit{};
        std::array<DirectNativeProjectorShadowCacheSliceMeta, kDirectNativeProjectorShadowSlotCount> pendingProjShadowMeta{};
        bool shadowsToRecord = false;
        std::optional<CsmCpuTrace> csmCpuTraceStorage{};
        CsmCpuTrace* csmCpuTrace = nullptr;
        bool projShadowsToRecord = false;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
        D3D12_CPU_DESCRIPTOR_HANDLE uiDsv{};
        D3D12_CPU_DESCRIPTOR_HANDLE worldRtv{};
        U32 worldVpW = 0u;
        U32 worldVpH = 0u;
        D3D12_VIEWPORT vpDesc{};
        D3D12_RECT fullScissor{};
        D3D12_VIEWPORT outputVpDesc{};
        D3D12_RECT outputScissor{};
        std::array<float, 16> unjitteredViewProj{};
        std::array<float, 16> unjitteredInvViewProj{};
        std::array<float, 2> frameJitterPixels{};
        float jitterNdcX = 0.0f;
        float jitterNdcY = 0.0f;
        std::array<float, 16> rasterViewProj{};
        std::array<float, 16> rasterInvViewProj{};
        std::array<float, 16> planarMirrorJitteredViewProj{};
        bool legacyAlphaNearGeometry = false;
        bool bindlessActiveThisFrame = false;
        bool indirectActiveThisFrame = false;
        bool persistentSceneActiveThisFrame = false;
        U32 persistentSceneDrawCount32 = 0u;
        U32 persistentOrderedMainDrawCount32 = 0u;
        bool recordedGpuSceneUpdatesThisFrame = false;
        const firedodo_d3d12_gpu_scene::FiredodoCpuDrawPersistentMeta* persistentMetaPtr = nullptr;
        std::size_t persistentMetaCount = 0u;
        float activeVolumeLodFactor = 1.0f;
        std::size_t activeDrawsTotalCount = 0u;
        SceneRecordedDrawViews sceneDrawViews{};
        bool pbrAuthoredMaskSceneFlag = false;
        U32 mainImpostorBillboardCount = 0u;
        U32 shadowImpostorBillboardCount = 0u;
        std::array<std::array<StaticCsmIndirectBatch, 2>, kDirectNativeCsmCascadeCount> staticCsmBatches{};
        WorldSlotBitset staticCsmNearMaskedTextureSlots{};
        ID3D12Resource* staticCsmIndirectArgs = nullptr;
        bool profileStaticCsmIndirect = false;
        double csmPrepareMs = 0.0;
        bool prepassTargetsReadyThisFrame = false;
        bool prepassRanDraws = false;
        bool hiZPredicationReady = false;
        bool hasValidPrevCamRelHistory = false;
        std::array<float, 16> prevViewProjForCurrCamRel{};
        std::array<float, 16> rasterPrevViewProjForCurrCamRel{};
        bool hasValidPrevHiZForStage1 = false;
        bool recordedGpuDrawPacketCopy = false;
        bool recordedGpuCullBoundsCopy = false;
        U32 preparedDxrInstanceCount = 0u;
        std::array<U32, 6> srcPrepassBucketCounts{};
        std::array<U32, 15> srcLitBucketCounts{};
        WorkerSceneRecordStats bindlessPrepStats{};
        std::size_t totalPrepassDraws = 0u;
        bool gtaoPassReadyThisFrame = false;
        U64 pktFrameIndex = 0u;
        float pktWaterHeight = 0.0f;
        const SeaSurfaceFrame* pktSeaSurface = nullptr;
        const firedodo_weather::WeatherDaylight* pktWeatherDaylight = nullptr;
        bool pktPlanarMirrorActive = false;
        float pktSsaoFactor = 1.0f;
        float pktSsaoEffect = 1.0f;
        float pktGtaoRadiusMeters = 1.0f;
        float pktSsaoMaxScale = 1.0f;
        bool frameHeadlessFlag = false;
        bool zeroGlNativeUi = false;
        U32 bc5TrialNormalDrawSlot = 0u;
        bool periodicCollectorActive = false;
        std::array<RecordedWorldTexUpload, 192u + kGpuBcnMaxTexturesPerFrame> recordedWorldTexUploads{};
        U32 recordedWorldTexUploadCount = 0u;
        bool allowCoarsePrepassVrs = false;
        U32 preWaterAlphaExtraFlags = 0u;
        U32 preWaterBodyDepthExtraFlags = 0u;
        U32 postWaterAlphaExtraFlags = 0u;
        bool ebActiveThisFrame = false;
        bool waterTargetsReadyThisFrame = false;
        float frameCamNearZ = 0.1f;
        float frameCamFarZ = 1024.0f;
        std::chrono::steady_clock::time_point tDrawPrep0{};
        bool frameSnapHit = false;
        bool frameSnapPatch = false;
        bool frameSnapMiss = false;
        U64 frameSnapScanned = 0u;
        U64 frameSnapMatched = 0u;
        double frameSnapMs = 0.0;
        bool opaqueDrawsAlreadySorted = false;
        bool foldOpaqueMapOrder = false;
        bool foldAlphaGroupOrder = false;
        std::size_t rankedOpaqueDrawCount = 0u;
        std::size_t rankedAlphaDrawCount = 0u;
        bool wboitActiveThisFrame = false;
        bool riggedAlphaWboitActiveThisFrame = false;
        bool exactRiggedOitActiveThisFrame = false;
        bool hasNonWboitAlphaDrawsThisFrame = false;
        bool frameCamUnderwater = false;
        float frameSunAndCamConsts[8]{};
        bool vrsReadyForOpaqueDraws = false;
        bool hasSortedAlphaForReactive = false;
        bool wantDlssReactiveMask = false;
        std::atomic<bool> preAlphaHdrSnapshotRecorded{false};
        bool dedicatedWaterExclBuffersReady = false;
        D3D12_VERTEX_BUFFER_VIEW dedicatedWaterExclVbv{};
        D3D12_INDEX_BUFFER_VIEW dedicatedWaterExclIbv{};
        bool hasWaterExclDrawsThisFrame = false;
        bool hasWaterDrawsThisFrame = false;
        bool snowBlanket3DActiveThisFrame = false;
        bool furFluffActiveThisFrame = false;
        bool furShellUpsampleActiveThisFrame = false;
        bool furShellUpsampleStagedThisFrame = false;
        U32 furFlaggedDrawsThisFrame = 0u;
        U32 furSkipNoColThisFrame = 0u;
        U32 furSkipGateThisFrame = 0u;
        U32 furSkipFarThisFrame = 0u;
        U32 fur3DCollapsedDrawsThisFrame = 0u;
        U32 fur3DShellInstancesThisFrame = 0u;
        U32 furAlphaDrawsThisFrame = 0u;
        U32 furPpllDrawsThisFrame = 0u;
        bool runWaveBWaterPrePasses = false;
        bool needWaterExclusionMaskPass = false;
        std::atomic<bool> waterExclInCommon{true};
        AlphaIndirectFramePlan alphaIndPlan{};
        U32 totalIndirectBucketsDrawnThisFrame = 0u;
        U32 totalWaveBAdditiveAlphaDrawsThisFrame = 0u;
        U32 totalWaveBWaterExclusionDrawsThisFrame = 0u;
        U32 totalWaveBWaterPreAlphaCopiesThisFrame = 0u;
        U32 totalWaveBPlanarMirrorRenderedThisFrame = 0u;
        U32 totalWaveCGtaoExecutedThisFrame = 0u;
        U32 totalWaveCDebugAlphaDrawsThisFrame = 0u;
        U32 totalFas19PreWaterBodyDepthDrawsThisFrame = 0u;
        U32 totalFas19CsmDynamicOverlayDrawsThisFrame = 0u;
        U32 totalCsmStaticIndirectBatchesThisFrame = 0u;
        U32 totalCsmStaticIndirectDrawsThisFrame = 0u;
        double totalCsmDrawRecordMs = 0.0;
        bool totalFas19ShoreDepthSavedThisFrame = false;
        U32 parallelSceneWorkersUsedThisFrame = 1u;
        std::array<ID3D12GraphicsCommandList*, FiredodoD3D12NativeCutoverState::kMaxSceneCmdLists + 1u> submitSceneLists{};
        U32 submitSceneListCount = 0u;
        ID3D12GraphicsCommandList* epilogueCmdList = nullptr;
        D3D12_CPU_DESCRIPTOR_HANDLE uiLayerRtv{};
        bool uiDepthResolvedThisFrame = false;
        bool renderUiOverlaysAndSelection = false;
        FiredodoNativeSceneListsProbe sceneProbe{};
        std::vector<PendingWorldTexAllocCommit> pendingWorldTexAllocs{};
        bool sampleWorldTextureMemory = false;
        std::optional<RecordedGpuBcnMediaRefreshes> recordedMediaRefreshes{};
        WorldTextureMipReplacement worldMipRestore{};
        bool recordedDefaultTexUpload = false;
        bool recordedPbrBrdfLutUpload = false;
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> deferredAsyncTexToSrvMask{};
        bool asyncCopySubmittedEarly = false;
        U64 earlyAsyncCopySigVal = 0u;
        bool bcnComputeSubmittedEarly = false;
        U64 earlyBcnComputeSigVal = 0u;
        U32 asyncCopyRecordedCount = 0u;
        U64 asyncCopyRecordedBytes = 0u;
        U32 gpuBcnComputeRecordedCount = 0u;
        U32 gpuBcnBatchTotalCount = 0u;
        U32 gpuBcnBc7BatchCount = 0u;
        bool pktEepSkyParamsReady = false;
        U64 pktPbrSkyLightingFrame = 0u;
        bool pktPbrSkyLightingReady = false;
        bool pktCamInsideWaterExcl = false;
        float pktPlanarMirrorIntensity = 0.0f;
        float pktTimeSeconds = 0.0f;
        U32 pktLocalProbeCount = 0u;
        bool pktGtaoEnabled = false;
        bool pktDisplayPolicyReady = false;
        bool pktNoPost = false;
        bool pktBloomEnabled = false;
        float pktBloomIntensity = 0.0f;
        float pktBloomThreshold = 0.0f;
        float pktBloomKnee = 0.0f;
        U32 pktBloomIterations = 5u;
        bool pktDofEnabled = false;
        float pktDofFocusDistance = 0.0f;
        float pktDofFNumber = 0.0f;
        float pktDofFocalLengthMm = 0.0f;
        float pktDofMaxCoCPixels = 0.0f;
        float pktDofFovRadians = 0.0f;
        U32 pktFsaaMode = 0u;
        bool pktDebugAlphaActive = false;
        U32 activeMultiProbeCubeCount = 0u;
        U32 clampedPunctualLightCount = 0u;
        bool boundWatchedPrimaryProbe = false;
        bool useMultiCl = false;
        // Paket C: rare static opaque/mask draws requiring CULL_MODE_NONE when FIREDODO_D3D12_OPAQUE_BACK_CULL=1.
        std::vector<U32> indirectDoubleSidedStaticOis;
        std::vector<U32> indirectDoubleSidedStaticMaskOis;

        bool wasWorldTexUploadRecorded(U32 wi) noexcept;
        void noteWorldTexUploadReferencedForAsyncSync(U32 wi) noexcept;
        D3D12_GPU_DESCRIPTOR_HANDLE srvGpuHandle(U32 descriptorSlot);
        U64 frameWorldTexKeySnapAt(U32 wi) noexcept;
        std::uintptr_t frameWorldTexResSnapAt(U32 wi) noexcept;
        void noteSubmittedWorldSlotLocal(WorkerSceneRecordStats& ls, U32 srvSlot, U8 roleMask) noexcept;
        bool checkWorldSlotFullChannelsLocal(U32 wi, WorkerSceneRecordStats& ls) noexcept;
        U32 resolveReadyWorldTexSlotLocal(
            U32 slotVal,
            U32 fallbackSlot,
            bool fullChannels,
            WorkerSceneRecordStats& ls) noexcept;
        void initSceneGraphicsCmdListState(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            bool bindMainWorldRtv,
            std::array<float, 4>& ioEmissiveRgb) noexcept;
        void recordTimestamp2AndMainTargetClear(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            bool bindShadowTableAndWorldRtv) noexcept;
        float computeShadowMaskCutoff(const D3D12NativeMeshDrawItem& draw) noexcept;
        U32 makeBindlessPassModeFlags(U32 passMode) noexcept;
        ID3D12Resource* activeDrawPacketBuffer() noexcept;
        ID3D12Resource* activeCullBoundsBuffer() noexcept;
        void bindBindlessGraphicsSceneState(
            ID3D12GraphicsCommandList* recList,
            U32 passMode,
            bool bindMainWorldRtv) noexcept;
        void emitImpostorBillboardsOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            ID3D12PipelineState* bbPso,
            U32 passMode,
            U32 firstInstOffset,
            U32 instCount,
            bool isShadowPass) noexcept;
        D3D12_CPU_DESCRIPTOR_HANDLE shadowDsvForCascade(U32 ci) noexcept;
        void recordShadowDrawsForModesOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            bool& boundBindlessOnList,
            int minArenaMode,
            int maxArenaMode,
            U32 ci,
            U32 extraBindlessPassFlags,
            bool countDynamicOverlay) noexcept;
        void recordSingleStaticShadowCascadeBakeOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            U32 ci,
            CsmCpuTrace::Task* tracedTask) noexcept;
        void recordShadowPassAndClear(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            bool freshWorkerCmdList,
            bool splitStaticCsmAcrossWorkers = false,
            U32 assignedStaticMissCascade = 0u,
            CsmCpuTrace::Task* tracedTask = nullptr) noexcept;
        bool runGpuSkinningBatch();
        void prepareShadowCastersAndRtvSetup();
        bool runPrepassTargetPrepBindlessPacketsAndImpostorBakes();
        void evaluateStaticShadowCacheAndProjectorMasks();
        bool drawPacketMatchesWorldTextureSlot(U32 srvSlot) noexcept;
        void applyRoleUpgradeBitsetOnMainThread(const WorldSlotBitset& upgradeBits) noexcept;
        static bool opaqueStateOrder(const OpaqueSortEntry& a, const OpaqueSortEntry& b) noexcept;
        void recordPrepassTargetsInit(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void applyNativeVrsOnList(ID3D12GraphicsCommandList* recList, bool enableCoarse) noexcept;
        void recordPrepassDrawsRange(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            std::size_t oiBeg,
            std::size_t oiEnd,
            bool initTargetsFirst,
            bool freshWorkerCmdList) noexcept;
        void recordWaveCGtaoOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void recordHiZOrFallback(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void emitSkyProceduralPassOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void emitBindlessSkyPassOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void emitBindlessSnowBlanketPrepassOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void emitBindlessSnowBlanketLitOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        bool prepareFurShellUpsampleBuffersLocked() noexcept;
        void emitBindlessFurShellPrepassOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void emitBindlessFurShellLitOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void emitMeshDrawItemOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            PerListMeshBindState& bs,
            U32 passStep,
            ID3D12PipelineState* passPso,
            const D3D12NativeMeshDrawItem& draw,
            U32 alphaSubPass = 0u,
            U8 opaqueSpecKind = 0u) noexcept;
        void recordIndirectPrepassAndHiZ(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void recordIndirectLitAndSky(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            bool freshWorkerCmdList) noexcept;
        void recordOpaqueChunkOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            std::size_t oiBeg,
            std::size_t oiEnd,
            bool freshWorkerCmdList,
            bool emitSkyAfter) noexcept;
        void recordPreAlphaHdrSnapshotIfNeeded(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void recordWaveBWaterPrePassesOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            D3D12_CPU_DESCRIPTOR_HANDLE& outReadOnlyDsv) noexcept;
        void restoreWaveBWaterDepthWriteOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        void recordOpaqueShoreDepthSnapshotOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls) noexcept;
        // Where the picture behind glass is kept, or null when no glass bends anything this frame.
        ID3D12Resource* glassBackdrop() noexcept;
        bool isEligibleMirrorGlassAlphaDraw(
            const D3D12NativeMeshDrawItem& alphaDraw,
            U32 cleanFlags) noexcept;
        void recordWaterAndAlphaOnList(
            ID3D12GraphicsCommandList* recList,
            WorkerSceneRecordStats& ls,
            bool freshWorkerCmdList) noexcept;
        void mergeWorkerSceneStats(
            const WorkerSceneRecordStats& ls,
            WorldSlotBitset& ioUpgradeBits,
            WorldSlotBitset& ioNormalBits,
            WorldSlotBitset& ioOtherBits) noexcept;
        void flushMergedWorldSlotUsage(
            const WorldSlotBitset& upgradeBits,
            const WorldSlotBitset& normalBits,
            const WorldSlotBitset& otherBits) noexcept;
        void publishSubmittedDxrStaticSnapshot(U64 targetSerial, U64 worldFenceVal) noexcept;
        void recordDirectUiLayerOnList(ID3D12GraphicsCommandList* targetUiCmdList) noexcept;
        void prepareSceneDrawListsAndSort();
        void finalizeShadowAndAlphaDrawLists();
        void prepareWaterAndAlphaIndirectPlan();
        void stampMirrorReceiverAlphaPrepass();
        void rollbackPendingWorldTexAllocs() noexcept;
        ID3D12GraphicsCommandList* acquireWorkerSceneCmdList(U32 workerIdx) noexcept;
        bool runWorldTextureUploadAndAsyncDispatch();
        bool runFrameConstantsTargetsAndVertexUpload();
        void recordMultiClAndSerialScene();
        bool recordMultiClAndSerialScenePhase1A();
        bool recordMultiClAndSerialScenePhase1B();
        bool record() noexcept;
    };
} // namespace firedodo_d3d12_cutover
