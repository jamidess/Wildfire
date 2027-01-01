// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_render_bridge.h
 * @brief Firedodo 3D-Guided Neural Rendering & DLSS Bridge
 *
 * <FS:Firedodo> Architecture for NVIDIA DLSS and 3D-Guided Neural Rendering
 */

#ifndef FIREDODO_RENDER_BRIDGE_H
#define FIREDODO_RENDER_BRIDGE_H

#include "stdtypes.h"
#include "v2math.h"
#include "v3math.h"
#include "v4math.h"
#include "m4math.h"
#include "llrendertarget.h"
#include "llimage.h"
#include "lluuid.h"
#include "firedodo_ngx_ownership.h"
#include "firedodo_shared_interop_lifetime.h"
#include "firedodo_water_normal_control.h"
#include "firedodo_gpu_budget_pressure.h"
#include "firedodo_native_texture_demand.h"
#include "firedodo_native_cache_close_retry.h"
#include "firedodo_native_once_status.h"
#include "firedodo_rtx_preferences_internal.h"

#include <memory>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class FiredodoGLPassViewport;
extern bool firedodoIsStagedDlssRrRuntimeAvailable() noexcept;
class FiredodoAlphaSamplerCache;
class LLDrawInfo;
class LLViewerTexture;
namespace firedodo_bridge { struct LiveAssetPreflight; }
namespace firedodo_native { struct SkyTextureSnapshot; struct GrassVertex; struct ViewerWorldDrawIdentityDescriptor; struct WorldObjectRegistryMutationReceipt; struct WorldObjectRegistryTelemetry; struct NativeContinuousWorldBridgeTelemetry; struct NativeF4aHandoffTelemetry; struct NativeF4aExecutionRequest; struct NativeF4aTickReceipt; struct NativeF4bInWorldMediaFrame; struct NativeF4bHandoffAndSourceTelemetry; struct NativeF4bExecutionRequest; struct NativeF4bTickReceipt; struct NativeWebMediaFramePacket; struct NativeF4cSessionTelemetry; struct NativeF4cExecutionRequest; struct NativeF4cTickReceipt; enum class NativeF8BackendModePreference : unsigned; enum class NativeF8ResolvedBackend : unsigned; struct NativeF8WindowsReleaseTelemetry; struct NativeF8ExecutionRequest; struct NativeF8TickReceipt; class Session; struct FrameCommands; class GrassSnapshot; struct GrassFrameView; struct TerrainLightingParameters; }

/**
 * 3D Guidance Buffer Pack:
 * Holds references to the 3D G-buffers and camera metadata
 * required for 3D-Guided Neural Rendering, DLSS Super Resolution,
 * and DLSS Frame Generation.
 */
struct Firedodo3DGuidancePack
{
    // Color inputs and outputs
    LLRenderTarget* mColorSource = nullptr;       // Lower-resolution rendered 3D scene (HDR/LDR)
    LLRenderTarget* mColorTarget = nullptr;       // Target buffer for upscaled presentation (Native resolution)

    // 3D Geometric Guidance Buffers
    LLRenderTarget* mDepthBuffer = nullptr;       // Z-depth buffer from mRT->screen
    LLRenderTarget* mMotionVectors = nullptr;     // Screen-space 2D velocity (mRT->deferredVelocity)
    LLRenderTarget* mNormals = nullptr;           // Surface normals from mRT->deferredScreen (Attachment 2)
    LLRenderTarget* mMaterialORM = nullptr;       // PBR Occlusion/Roughness/Metallic (Attachment 1)
    LLRenderTarget* mAlbedo = nullptr;            // Diffuse/Base color (Attachment 0)

    // Camera and Projection Transform State
    LLMatrix4 mCurrentViewProj;
    LLMatrix4 mPreviousViewProj;
    LLVector3 mCameraPosition;
    LLVector3 mCameraForward;
    LLVector2 mCameraJitter;                      // Sub-pixel jitter offset in normalized device coordinates
    F32 mJitterScaleX = 1.0f;
    F32 mJitterScaleY = 1.0f;
    F32 mNearClip = 0.1f;
    F32 mFarClip = 1024.0f;
    F32 mFieldOfViewRad = 1.0f;
    bool mResetHistory = false;                   // True if camera jumped, teleported, or scene cut occurred
    U64 mNativeRrWorldSubmission = 0u;
    bool mAllowSnapshotDispatch = false;          // True when invoked from native D3D12 Snapshot Tool PT capture
};

/**
 * <FS:Firedodo> RTXDI (RTX Direct Illumination / ReSTIR) Light Definition
 */
struct FiredodoRTXDILight
{
    float position[3];
    float radius;
    float color[3];
    float falloff;
    float direction[3];
    float spotAngle; // cos(cutoff angle), -1.0f for point lights
};

/**
 * DLSS Operating Mode
 */
enum class EFiredodoDLSSMode
{
    Disabled = 0,
    Quality,          // 1.5x scaling (67% resolution per axis)
    Balanced,         // 1.7x scaling (58% resolution per axis)
    Performance,      // 2.0x scaling (50% resolution per axis)
    UltraPerformance, // 3.0x scaling (33% resolution per axis)
    DLAA              // Deep Learning Anti-Aliasing (1.0x native rendering with neural reconstruction)
};

/**
 * FiredodoRenderBridge:
 * Coordinates zero-copy VRAM interop between Firestorm's OpenGL/Vulkan pipeline
 * and NVIDIA RTX hardware features (DLSS Super Resolution, Frame Generation, and TensorRT)
 * alongside native Direct3D 12 rendering and presentation.
 */
class FiredodoRenderBridge
{
public:
    static FiredodoRenderBridge& getInstance();
    static FiredodoRenderBridge* getExistingInstance();

    // Render-thread snapshot copy. No backend initialization, DXGI or OS query.
    // Scope identity is checked here; consumers separately validate freshness.
    bool getGpuBudgetSnapshot(firedodo_gpu::BudgetSnapshot& out) const;

    bool init();
    void shutdown();

    // Hardware capability queries
    EFiredodoGPUVendor getGPUVendor() const { return mGPUVendor; }
    EFiredodoGPUVendor getPresentationGpuVendor() const { return mD3D12Initialized ? mD3D12StatusVendor : mGPUVendor; }
    bool isNvidiaHardware() const { return mIsNvidia; }
    bool isAmdHardware() const { return mIsAmd; }
    bool isIntelHardware() const { return mIsIntel; }
    const std::string& getGPUModelName() const { return mGPUModelName; }
    U64 getDedicatedVRAMBytes() const { return mDedicatedVRAMBytes; }
    const char* getSuperResolutionTechName() const;
    bool isDLSSSupported() const { return mDLSSSupported; }
    bool isFrameGenSupported() const { return mFrameGenSupported; }

    // Runtime configuration
    void setDLSSMode(EFiredodoDLSSMode mode);
    EFiredodoDLSSMode getDLSSMode() const;

    void setFrameGenEnabled(bool enabled);
    bool isFrameGenEnabled() const;

    // Core execution hooks
    bool evaluateDLSS(const Firedodo3DGuidancePack& pack);

    // Interop state
    bool isInteropReady() const { return mInteropInitialized; }
    F32 getDLSSResolutionScale() const;
    void getDLSSRenderSize(U32 outputWidth, U32 outputHeight, U32& renderWidth, U32& renderHeight) const;

    // Sub-pixel Halton sequence generator for camera jittering
    static LLVector2 getHaltonJitter(U32 frameIndex, U32 renderWidth, U32 renderHeight);

    // Opt-in CPU -> COPY cache for migrated native textured-mesh consumers.
    // Main/render-thread only; worker producers use ViewerTextureInbox instead.
    bool nativeTextureStreamingRequested() const;
    bool captureNativeCpuTexture(U64 resource,firedodo_native::SkyTextureSnapshot& out) const;
    U64 nativeTextureStreamingEpoch() const;
    firedodo_native::NativeCopyTextureLookup lookupNativeCpuTexture(U64 resource,
        firedodo_native::SkyTextureSnapshot& out) const;
    firedodo_native::NativeCopyTextureLookup requestNativeCpuTexture(LLViewerTexture* source,
        firedodo_native::SkyTextureSnapshot& out,firedodo_native::TextureReofferResult* offered=nullptr);
    firedodo_native::TextureCopyMiss setNativeTextureWanted(U64 owner,U64 epoch,U64 frame,
        U64 deadline,const std::uint64_t* resources,std::size_t count);
    void clearNativeTextureWanted(U64 owner);
    firedodo_native::NativeOnceResult queueNativeTextureOnce(firedodo_native::RetainedOnceKey key,
        U64 start,U64 deadline,std::size_t selectedSourceDrawCount,
        const firedodo_native::GrassSnapshot& source,const firedodo_native::GrassFrameView& view,
        const firedodo_native::TerrainLightingParameters* lighting=nullptr);
    firedodo_native::NativeOnceResult nativeTextureOnceResult(firedodo_native::RetainedOnceKey key) const;
    void cancelNativeTextureOnce(firedodo_native::RetainedOnceKey key);
    bool resolveNativeWorldDrawGeometry(
        const firedodo_native::ViewerWorldDrawIdentityDescriptor& descriptor,
        const std::vector<firedodo_native::GrassVertex>& vertices,
        const std::vector<std::uint32_t>& indices,
        const std::array<float,16>& modelMatrix,
        const std::array<float,16>& textureMatrix,
        const std::vector<std::array<float,12>>* skinJoints,
        float alphaCutoff,
        bool skinned,
        U64& outResourceId,
        U64& outContentRevision,
        firedodo_native::WorldObjectRegistryMutationReceipt* outReceipt=nullptr) noexcept;
    firedodo_native::WorldObjectRegistryTelemetry nativeWorldObjectRegistryTelemetry() const noexcept;
    void resetNativeWorldObjectRegistry() noexcept;
    bool ensureNativeContinuousWorldBridge() noexcept;
    void pumpNativeContinuousWorldStreaming() noexcept;
    bool releaseNativeContinuousWorldBridge() noexcept;
    firedodo_native::NativeContinuousWorldBridgeTelemetry nativeContinuousWorldBridgeTelemetry() const noexcept;
    void setNativeF4aWorldProfileEnabled(bool enabled) noexcept;
    bool isNativeF4aWorldProfileEnabled() const noexcept;
    firedodo_native::NativeF4aHandoffTelemetry nativeF4aWorldHandoffTelemetry() const noexcept;
    firedodo_native::NativeF4aTickReceipt executeNativeF4aWorldProfileTick(
        const firedodo_native::NativeF4aExecutionRequest& request) noexcept;
    void setNativeF4bFullWorldProfileEnabled(bool enabled) noexcept;
    bool isNativeF4bFullWorldProfileEnabled() const noexcept;
    firedodo_native::NativeF4bHandoffAndSourceTelemetry nativeF4bFullWorldTelemetry() const noexcept;
    bool enqueueNativeF4bInWorldMediaSurfaceUpdate(
        const firedodo_native::NativeF4bInWorldMediaFrame& mediaFrame,
        std::uint64_t submittedAtFrame = 0) noexcept;
    firedodo_native::NativeF4bTickReceipt executeNativeF4bFullWorldProfileTick(
        const firedodo_native::NativeF4bExecutionRequest& request) noexcept;
    void setNativeF4cSessionProfileEnabled(bool enabled) noexcept;
    bool isNativeF4cSessionProfileEnabled() const noexcept;
    firedodo_native::NativeF4cSessionTelemetry nativeF4cSessionTelemetry() const noexcept;
    bool shouldSuppressLegacyGlSwapBuffersForF4c() const noexcept;
    bool enqueueNativeF4cUiWebMediaFrame(
        const firedodo_native::NativeWebMediaFramePacket& mediaPacket) noexcept;
    firedodo_native::NativeF4cTickReceipt executeNativeF4cSessionTick(
        const firedodo_native::NativeF4cExecutionRequest& request) noexcept;
    void setNativeF8WindowsReleaseProfileEnabled(bool enabled) noexcept;
    bool isNativeF8WindowsReleaseProfileEnabled() const noexcept;
    void setNativeF8BackendModePreference(
        firedodo_native::NativeF8BackendModePreference preference) noexcept;
    firedodo_native::NativeF8BackendModePreference nativeF8BackendModePreference() const noexcept;
    firedodo_native::NativeF8ResolvedBackend nativeF8ResolvedBackend() const noexcept;
    firedodo_native::NativeF8WindowsReleaseTelemetry nativeF8WindowsReleaseTelemetry() const noexcept;
    firedodo_native::NativeF8TickReceipt executeNativeF8WindowsReleaseSessionTick(
        const firedodo_native::NativeF8ExecutionRequest& request) noexcept;

    // Frame lifecycle & DLSS 3 Frame Generation
    void beginFrame();
    void endFrame();
    bool processFrameGeneration();
    void captureHUDLessScene();
    bool initFrameGeneration();
    void shutdownFrameGeneration();
    bool allocateFrameGenResources(U32 w, U32 h);
    void releaseFrameGenResources();

    // Statistics
    U32 getFrameCounter() const { return mFrameCounter; }
    U64 getGeneratedFramesCount() const { return mGeneratedFramesCount; }
    U64 getDLSSEvaluationCount() const { return mDLSSEvaluationCount; }

    // Insert each owned alpha material at its sorted Firestorm draw-info
    // boundary while the ordinary scene target is still active.
    bool prepareLiveGBufferSceneReplacementFrame(const LLUUID& ownerId, U64 faceMask,
                                                  const LLMatrix4* ownerModelMatrix,
                                                  const LLDrawInfo* nextDraw = nullptr, bool requirePrefetched = false);
    void cancelLiveScenePrefetch();
    struct LiveSceneDrawInput
    {
        std::vector<LLMatrix4> transforms;
        LLMatrix4 camera;
        size_t drawIndex = 0;
    };
    bool validateLiveSceneDrawInput(const LLUUID& ownerId, U64 faceMask,
                                   const LLMatrix4* ownerModelMatrix, LiveSceneDrawInput& input);
    bool renderLiveGBufferSceneReplacement(const LLUUID& ownerId, U64 faceMask,
                                           const LLMatrix4* ownerModelMatrix,
                                           FiredodoGLPassViewport& passViewport,
                                           FiredodoAlphaSamplerCache& passSamplers,
                                           S32 targetWidth, S32 targetHeight, bool simpleLitAlpha = false,
                                           bool normalLitAlpha = false,
                                           const LLDrawInfo* nextDraw = nullptr, bool validationOnly = false,
                                           bool* composited = nullptr, bool requirePrefetched = false,
                                           const firedodo_bridge::LiveAssetPreflight* assetPreflight = nullptr);
    unsigned renderLiveGBufferSceneReplacementRun(const LLDrawInfo& draw, const LLDrawInfo* nextDraw,
                                           FiredodoGLPassViewport& passViewport,
                                           FiredodoAlphaSamplerCache& passSamplers,
                                           S32 targetWidth, S32 targetHeight, bool particle);
    void renderLiveGBufferComposite(S32 screenWidth, S32 screenHeight);
    void renderDebugOverlay(S32 screenWidth, S32 screenHeight);

    // Main-thread ownership boundary between Firestorm's alpha pass and the
    // experimental D3D12 scene replacement.  Draw-info generation uses the
    // pending ownership set to split batches before replacement is activated.
    bool ownsLiveSceneReplacementObject(const LLUUID& id) const;
    bool getLiveSceneReplacementDrawIdentity(const LLUUID& id, S32 teOffset,
                                             U64& faceMask) const;
    bool suppressLiveSceneReplacementAlpha(const LLUUID& id, U64 faceMask);
    void noteLiveSceneReplacementAlphaDrawSkipped();

    // Automated Self-Test Diagnostic Suite (Layer 3)
    bool runAllPreflights();

    // Direct3D 12 Backend Lifecycle
    bool initD3D12();
    void shutdownD3D12();
    static bool setupArchSpoof();

    // <FS:Firedodo> DirectX 12 DirectFlip SwapChain, Auto-HDR & Presentation
    bool initD3D12SwapChain(void* hwnd, U32 width, U32 height);
    bool releaseD3D12SwapChain();
    bool presentD3D12();
    bool isD3D12SwapChainActive() const { return mD3D12SwapChainActive; }
    std::uint32_t getNativeSwapChainFormat() const { return static_cast<std::uint32_t>(mSwapChainFormat); }
    U32 getNativeSwapChainWidth() const { return mSwapChainWidth; }
    U32 getNativeSwapChainHeight() const { return mSwapChainHeight; }
    U32 getNativeSwapChainAllocatedBufferCount() const
    {
        U32 count = 0u;
        for (void* buf : mSwapChainBuffers)
        {
            if (buf) ++count;
        }
        return count;
    }
    bool hasActiveNgxDlssFeature() const noexcept { return mDLSSFeature != nullptr || mDLSSRRFeature != nullptr; }
    bool isMainWindowNativePresenterActive() const { return mMainWindowNativePresenterActive; }
    void setMainWindowNativePresenterActive(bool active) { mMainWindowNativePresenterActive = active; }
    bool isMainWindowNativePresenterQuarantined() const { return mMainWindowNativePresenterQuarantined; }
    bool isHDRActive() const { return mHDRActive; }
    bool isHDRSupported() const { return mHDRSupported; }

    // NVIDIA Reflex Low Latency System
    bool initReflex();
    void shutdownReflex();
    void setLatencyMarker(int markerType, U64 frameID = 0);
    void sleepReflex();
    bool isReflexActive() const { return mReflexActive; }
    bool isReflexSupported() const { return mReflexSupported; }
    int  getReflexMode() const { return mReflexMode; }
    void setReflexMode(int mode, bool persistSetting = true);

    // DirectX Raytracing (DXR) via RTX RT Cores
    bool initDXR();
    void shutdownDXR();
    bool isDXRSupported() const { if (!mD3D12Initialized) const_cast<FiredodoRenderBridge*>(this)->initD3D12Backend(); return mDXRSupported; }
    bool isDXRActive() const { return mDXRActive; }
    bool isDXREnabled() const;
    void setDXREnabled(bool enabled);
    U32  getRaytracingTier() const { return mRaytracingTier; }
    U64  getRaysDispatchedCount() const { return mRaysDispatchedCount; }
    bool buildSceneBVH();
    bool dispatchRayTracing(const Firedodo3DGuidancePack& pack);
    bool dispatchPreLitSunShadowOnly(const Firedodo3DGuidancePack& pack, U64 targetSerial, void** outSunShadowTex) noexcept;
    bool dispatchRayTracingForSnapshot(const float camPos[3], const float camFwd[3], void** outReflectionTex) noexcept;
    bool allocateRTResources(U32 w, U32 h);
    void followWorldSize(U32 w, U32 h, void* shadowDepth) noexcept;
    void releaseRTResources();

    void* getRTReflectionGL() const { return mRTReflectionGL; }
    void* getRTShadowGL() const { return mRTShadowGL; }

    // Variable Rate Shading (VRS Tier 2) via Direct3D 12 Ultimate
    bool initVRS();
    void shutdownVRS();
    bool isVRSSupported() const { if (!mD3D12Initialized) const_cast<FiredodoRenderBridge*>(this)->initD3D12Backend(); return mVRSSupported; }
    bool isVRSActive() const { return mVRSActive; }
    bool isVRSEnabled() const;
    void setVRSEnabled(bool enabled);
    U32  getVRSTier() const { return mVRSTier; }
    U32  getVRSTileSize() const { return mVRSTileSize; }
    U64  getVRSFramesEvaluated() const { return mVRSFramesEvaluated; }
    bool updateShadingRateMap(const Firedodo3DGuidancePack& pack);
    bool allocateVRSResources(U32 renderWidth, U32 renderHeight);
    void releaseVRSResources();
    void* getVRSImageD3D12() const { return mVRSImageD3D12; }

    // DLSS 3.5 Ray Reconstruction (DLSS-RR / Feature 13) via NVIDIA NGX D3D12
    bool initDLSSRR();
    void shutdownDLSSRR();
    bool isDLSSRREnabled() const;
    void setDLSSRREnabled(bool enabled);
    bool isDLSSRRActive() const { return mDLSSRRActive; }
    bool isDLSSRRSupported() const { if (!mD3D12Initialized) const_cast<FiredodoRenderBridge*>(this)->initD3D12Backend(); return (mDLSSRRSupported || (mIsNvidia && mDXRSupported)) && firedodoIsStagedDlssRrRuntimeAvailable(); }
    U64  getDLSSRREvaluationCount() const { return mDLSSRREvaluationCount; }
    bool evaluateDLSSRR(const Firedodo3DGuidancePack& pack);
    bool allocateDLSSRRResources(U32 renderWidth, U32 renderHeight);
    void releaseDLSSRRResources();
    void* getDLSSRROutputD3D12() const { return mDLSSRROutputD3D12; }

    // RTXDI (RTX Direct Illumination / ReSTIR) via DXR & RT Cores
    bool initRTXDI();
    void shutdownRTXDI();
    bool isRTXDISupported() const { if (!mD3D12Initialized) const_cast<FiredodoRenderBridge*>(this)->initD3D12Backend(); return mRTXDISupported || (mIsNvidia && mDXRSupported); }
    bool isRTXDIActive() const { return mRTXDIActive; }
    bool isRTXDIEnabled() const;
    void setRTXDIEnabled(bool enabled);
    U64  getRTXDIEvaluationCount() const { return mRTXDIEvaluationCount; }
    U32  getRTXDILightCount() const { return mRTXDILightCount; }
    bool updateRTXDILights(const std::vector<FiredodoRTXDILight>& lights);
    bool dispatchRTXDI(const Firedodo3DGuidancePack& pack);
    bool allocateRTXDIResources(U32 renderWidth, U32 renderHeight);
    void releaseRTXDIResources();
    void* getRTXDILightingGL() const { return mRTXDILightingGL; }

    // NVIDIA RTX Video Super Resolution (VSR) for In-World Media
    bool initRTXVSR();
    void shutdownRTXVSR();
    bool isRTXVSRSupported() const { return mIsNvidia; }
    bool isRTXVSRActive() const { return mRTXVSRActive; }
    bool isRTXVSREnabled() const;
    void setRTXVSREnabled(bool enabled);
    U32  getRTXVSRQuality() const;
    void setRTXVSRQuality(U32 quality);
    U64  getRTXVSREvaluationCount() const { return mRTXVSREvaluationCount; }
    bool processVideoSuperResolution(U8* pPixels, S32 width, S32 height, S32 components);
    bool allocateVSRResources(U32 width, U32 height);
    void releaseVSRResources();

    // DirectX 12 Ultimate Mesh Shaders (Tier 1) & GPU-driven Meshlet Culling
    bool initMeshShaders();
    void shutdownMeshShaders();
    bool isMeshShaderSupported() const { if (!mD3D12Initialized) const_cast<FiredodoRenderBridge*>(this)->initD3D12Backend(); return mMeshShaderSupported; }
    bool isMeshShaderActive() const { return mMeshShaderActive; }
    bool isMeshShaderEnabled() const;
    void setMeshShaderEnabled(bool enabled);
    U32  getMeshShaderTier() const { return mMeshShaderTier; }
    U64  getMeshletsProcessedCount() const { return mMeshletsProcessedCount; }
    U64  getMeshletsCulledCount() const { return mMeshletsCulledCount; }
    bool processMeshletCulling(U32 meshletCount, U32& outVisibleMeshlets);
    bool dispatchMeshShaders(const Firedodo3DGuidancePack& pack);
    // </FS:Firedodo>

    bool isPublicDLSSActive() const { return mPublicDLSSActive && mInitialized && mDLSSSessionFault == DLSSSessionFault::None
        && !mNGXCleanupFailed && mSharedInteropLifetime.allowsCommands()
        && mDLSSMode != EFiredodoDLSSMode::Disabled; }
    firedodo_rtx::NativeUpscalerStatus getNativeUpscalerStatus(bool requested) const
    {
        return firedodo_rtx::nativeUpscaler(getPresentationGpuVendor(), mDLSSSupported, requested,
            !mMainWindowNativePresenterQuarantined && isPublicDLSSActive());
    }

private:
    FiredodoRenderBridge();
    ~FiredodoRenderBridge();

    bool mInitialized = false;
    EFiredodoGPUVendor mGPUVendor = EFiredodoGPUVendor::Unknown;
    bool mIsNvidia = false;
    bool mIsAmd = false;
    bool mIsIntel = false;
    std::string mGPUModelName = "Unknown GPU";
    U64 mDedicatedVRAMBytes = 0;
    // Status describes the selected native device, which may differ on hybrid systems.
    EFiredodoGPUVendor mD3D12StatusVendor = EFiredodoGPUVendor::Unknown;
    std::string mD3D12StatusName = "Unknown GPU";
    U64 mD3D12StatusDedicatedVramBytes = 0u;
    bool mDLSSSupported = false;
    bool mFrameGenSupported = false;

    EFiredodoDLSSMode mDLSSMode = EFiredodoDLSSMode::Disabled;
    bool mFrameGenEnabled = false;
    U32 mFrameCounter = 0;
    U64 mGeneratedFramesCount = 0;
    U64 mDLSSEvaluationCount = 0;

    // Zero-Copy Interop Layer (OpenGL <-> Direct3D 12 via GL_EXT_memory_object_win32 / GL_EXT_semaphore_win32)
    bool initInterop(bool initializeLegacyNGX=true);
    void shutdownInterop();
    bool mInteropInitialized = false;
    bool mInteropAttempted = false;

    // Direct3D 12 Backend for Tensor Core Neural Rendering
    bool initD3D12Backend();
    void shutdownD3D12Backend();
    void updateLiveGBuffer();
    bool releaseLiveGBuffer();
    void updateLiveSceneReplacementOwnership();
    void suspendLiveSceneReplacementPresentation();
    void clearLiveSceneReplacementOwnership();
    void* mLiveGBuffer = nullptr;
    bool mLiveGBufferFailed = false;
    U64 mLiveGBufferNextAttempt = 0;
    U64 mLiveGBufferRetryAt = 0;
    U32 mLiveGBufferConsecutiveFailures = 0;
    U32 mLiveGBufferSceneAlphaCandidateOffset = 0;
    std::vector<LLUUID> mLiveGBufferPendingObjectIds;
    void* mLiveGBufferRefreshSource = nullptr;
    std::vector<LLUUID> mLiveSceneReplacementObjectIds;
    std::vector<std::pair<LLUUID, U64>> mLiveSceneReplacementDrawIdentities;
    U64 mLiveSceneReplacementAlphaDrawsSkipped = 0;
    U64 mLiveSceneReplacementFallbackFrames = 0;
    U64 mLiveSceneReplacementCameraFallbackFrames = 0;
    U64 mLiveSceneReplacementTransformFallbackFrames = 0;
    U64 mLiveSceneReplacementSameFrameSubmissions = 0;
    U64 mLiveSceneReplacementSameFrameUnavailable = 0;
    U64 mLiveSceneReplacementCameraStableSince = 0;
    U64 mLiveSceneReplacementPreparedCompletion = 0;
    U32 mLiveSceneReplacementPreparedSlot = 0xffffffffu;
    size_t mLiveSceneReplacementPreparedDrawIndex = static_cast<size_t>(-1);
    std::vector<size_t> mLiveSceneReplacementPresentedDrawIndices;
    F32 mLiveSceneReplacementBoundaryCameraDeltaMax = 0.f;
    LLMatrix4 mLiveSceneReplacementObservedCamera;
    LLMatrix4 mLiveSceneReplacementPreparedCamera;
    bool mLiveSceneReplacementActive = false;
    bool mLiveSceneReplacementFrameReady = false;
    bool mLiveSceneReplacementPresentedThisFrame = false;
    bool mLiveSceneReplacementSubmittedThisFrame = false;
    bool mLiveSceneReplacementReleaseDeferredThisFrame = false;
    bool mLiveSceneReplacementHaveObservedCamera = false;
    bool mLiveSceneReplacementCameraFallbackCountedThisFrame = false;
    bool mLiveSceneReplacementCameraFallbackLogged = false;
    bool mLiveSceneReplacementTransformFallbackCountedThisFrame = false;
    bool mLiveSceneReplacementTransformFallbackLogged = false;
    bool mLiveSceneReplacementGeometryFallbackLogged = false;
    bool mLiveSceneReplacementAssetFallbackLogged = false;
    bool mLiveSceneReplacementFaceEditFallbackLogged = false;
    bool mLiveSceneReplacementOwnerWaitLogged = false;
    bool mLiveGBufferSceneConsumerWaitLogged = false;
    bool retireSharedInteropResources(U32 timeoutMs);
    bool signalSharedInteropWorkFence();
    bool waitSharedInteropWorkFence(U64 target, U32 timeoutMs, bool* waited = nullptr);
    bool hasSharedInteropResources() const
    {
        return mColorSourceSharedD3D12 || mColorTargetSharedD3D12 || mDepthSharedD3D12 ||
            mMotionVectorsSharedD3D12 || mColorSourceD3D12 || mColorTargetD3D12 ||
            mDepthD3D12 || mMotionVectorsD3D12 || mColorSourceGL || mColorTargetGL ||
            mDepthGL || mMotionVectorsGL || mColorSourceGLHandle || mColorTargetGLHandle ||
            mDepthGLHandle || mMotionVectorsGLHandle || mColorSourceFBO || mDepthFBO || mMotionVectorsFBO;
    }
    bool initSharedInteropFence();
    void shutdownSharedInteropFence();
    bool signalGLInteropFence(U64& value);
    bool waitD3D12ForInteropFence(U64 value);
    bool signalD3D12InteropFence(U64& value);
    bool waitGLForInteropFence(U64 value);
    bool mD3D12Initialized = false;
    U64 mNativeImpostorBackendEpoch = 0;
    void refreshGpuBudgetSnapshot();
    void invalidateGpuBudgetSnapshot();
    firedodo_gpu::BudgetSnapshot mGpuBudgetSnapshot;
    firedodo_gpu::TexturePressureController mNativeRtxBudgetPressure;
    bool mNativeRtxBudgetSuppressed = false;
    F64 mGpuBudgetSampleAtSeconds = 0;
    F64 mGpuBudgetNextAttemptSeconds = 0;
    U64 mGpuBudgetSerial = 0;
    U32 mGpuBudgetLuidLow = 0;
    S32 mGpuBudgetLuidHigh = 0;
    bool mGpuBudgetLuidKnown = false;
    bool mGpuBudgetScopeActive = false;
    bool mGpuBudgetDeviceLost = false;
    bool mNativeImpostorCacheClosing = false;
    bool mNativeImpostorBackendShutdownRequested = false;
    void* mD3D12Module = nullptr;
    void* mDXGIModule = nullptr;
    void* mD3D12Device = nullptr;
    void* mD3D12Queue = nullptr;
    void* mNativeCopyTextureCache = nullptr;
    void* mNativeGeometryCache = nullptr; // Shared bounded Simple/Grass packet cache; outlives every Once borrower.
    void* mNativeWorldObjectRegistry = nullptr; // Persistent viewer-to-native world object/LOD/content/pose registry.
    void* mNativeContinuousWorldBridge = nullptr; // Opt-in continuous world D3D12 coordinator (3-slot + CopyQueueGeometryCache).
    bool mNativeCopyTextureClosing = false;
    bool mNativeCopyTextureFailed = false;
    U64 mNativeCopyPumpFrame = ~U64(0);
    U64 mNativeCopyReofferFrame = ~U64(0), mNativeCopyReofferBytes = 0;
    U32 mNativeCopyReoffers = 0;
    U64 mNativeCopyCacheInstallSerial = 0;
    firedodo_native::CacheCloseRetry mNativeCopyCloseRetry{};
    firedodo_native::CacheCloseIdentity mNativeCopyClosePrerequisite{};
    bool mNativeCopyClosePrerequisiteArmed = false;
    void* mNativeRetainedGrassOnce = nullptr;
    void pumpNativeTextureOnce();
    bool releaseNativeTextureOnce();
    bool ensureNativeGeometryCache();
    void pumpNativeGeometryStreaming();
    bool releaseNativeGeometryCache();
    firedodo_native::CacheCloseIdentity nativeTextureCloseIdentity() const noexcept;
    bool retireNativeTextureCacheAtShutdown();
    void maintainNativeTextureClose();
    bool maintainNativeTextureMemoPressure(bool fresh);
    void pumpNativeTextureStreaming();
    void* mD3D12Allocators[3] = { nullptr, nullptr, nullptr };
    int   mD3D12FrameSlot = 0;
    void* mD3D12CommandList = nullptr;
    void* mD3D12Fence = nullptr;
    void* mD3D12FenceEvent = nullptr;
    U64   mD3D12FenceValue = 0;

    // Reusable OpenGL/D3D12 timeline semaphore ownership primitive.
    bool  mSharedInteropFenceInitialized = false;
    void* mSharedInteropFenceD3D12 = nullptr;
    void* mSharedInteropSemaphoreGL = nullptr;
    U64   mSharedInteropFenceValue = 0;
    firedodo_bridge::SharedInteropLifetime mSharedInteropLifetime;
    void* mSharedInteropGLContext = nullptr;
    void* mSharedInteropRetireGLSync = nullptr;
    U64 mSharedInteropRetireWorkValue = 0;
    U64 mSharedInteropAcceptedWorkValue = 0;
    U64 mSharedInteropAcceptedFenceValue = 0;
    bool mSharedInteropRetireWarned = false;
    // Interop hand-off telemetry.
    U64   mGLToD3D12HandoffCount = 0;
    U64   mD3D12ToGLHandoffCount = 0;
    U64   mD3D12InteropHandoffFailureCount = 0;

    // NVIDIA NGX Runtime Layer
    bool initNGX();
    bool drainLegacyNGX(U32 timeoutMs, S32& result);
    bool cleanupLegacyNGXState();
    bool initNativeNGXSession();
    bool shutdownNativeNGXSession();
    void shutdownNGX();
    void invalidateDLSSOptimalSettings();
    void updateDLSSOptimalSettings(U32 outputWidth, U32 outputHeight);
    bool mNGXInitialized = false;
    bool mNGXAttempted = false;
    bool mNGXCleanupFailed = false;
    enum class DLSSSessionFault { None, EvaluationError, Quarantined };
    DLSSSessionFault mDLSSSessionFault = DLSSSessionFault::None;
    firedodo_native::NgxOwnership mNGXOwnership;
    firedodo_native::NgxLease mLegacyNGXLease;
#if defined(FIREDODO_NATIVE_DLSS_DYNAMIC_DISPATCH)
    std::unique_ptr<firedodo_native::Session> mNativeNGXSession;
    // Retained only when an evaluated command list cannot prove retirement.
    // Successful shutdown drains the session before releasing this owner.
    std::unique_ptr<firedodo_native::FrameCommands> mNativeNGXDiagnosticCommands;
    firedodo_native::NgxLease mNativeNGXLease;
    void* mNativeNGXModule = nullptr;
#endif
    void* mNGXModule = nullptr;
    void* mNGXParameters = nullptr;
    void* mDLSSFeature = nullptr;
    U32 mDLSSWidth = 0;
    U32 mDLSSHeight = 0;
    U32 mDLSSOutputWidth = 0;
    U32 mDLSSOutputHeight = 0;
    EFiredodoDLSSMode mDLSSFeatureMode = EFiredodoDLSSMode::Disabled;
    bool mDLSSResetPending = true;

    // These dimensions come from the active NGX DLSS runtime.  Until NGX has
    // initialized, the renderer uses the documented fallback scale for the
    // first frame and then resizes to the runtime's exact recommendation.
    bool mDLSSOptimalSettingsValid = false;
    bool mDLSSOptimalSettingsAttempted = false;
    U32 mDLSSOptimalOutputWidth = 0;
    U32 mDLSSOptimalOutputHeight = 0;
    U32 mDLSSOptimalRenderWidth = 0;
    U32 mDLSSOptimalRenderHeight = 0;
    EFiredodoDLSSMode mDLSSOptimalMode = EFiredodoDLSSMode::Disabled;

    bool mPublicDLSSActive = false;
    void* mForwarderModule = nullptr;

    void* mColorSourceD3D12 = nullptr;
    void* mColorTargetD3D12 = nullptr;
    void* mDepthD3D12 = nullptr;
    void* mMotionVectorsD3D12 = nullptr;
    void* mColorSourceGL = nullptr;
    void* mColorTargetGL = nullptr;
    void* mColorSourceSharedD3D12 = nullptr;
    void* mColorSourceGLHandle = nullptr;
    void* mColorTargetSharedD3D12 = nullptr;
    void* mColorTargetGLHandle = nullptr;

    // <FS:Firedodo> Shared 3D G-Buffer Guidance Interop (OpenGL <-> D3D12)
    void* mDepthSharedD3D12 = nullptr;
    void* mDepthGL = nullptr;
    void* mDepthGLHandle = nullptr;
    GLuint mDepthFBO = 0;

    void* mMotionVectorsSharedD3D12 = nullptr;
    void* mMotionVectorsGL = nullptr;
    void* mMotionVectorsGLHandle = nullptr;
    GLuint mMotionVectorsFBO = 0;
    // </FS:Firedodo>

    U32 mSharedTexWidth = 0;
    U32 mSharedTexHeight = 0;
    U32 mSharedSourceTexWidth = 0;
    U32 mSharedSourceTexHeight = 0;
    GLuint mColorSourceFBO = 0;

    bool allocateSharedResources(U32 srcW, U32 srcH, U32 dstW, U32 dstH);
    bool releaseSharedResources();

    // <FS:Firedodo> DirectX 12 Flip-Model SwapChain & HDR
    void* mD3D12SwapChain = nullptr;
    void* mSwapChainBuffers[3] = { nullptr, nullptr, nullptr };
    U32   mSwapChainWidth = 0;
    U32   mSwapChainHeight = 0;
    int   mSwapChainFormat = 0;
    bool  mD3D12SwapChainActive = false;
    bool  mMainWindowNativePresenterActive = false;
    bool  mMainWindowNativePresenterQuarantined = false;
    U64   mD3D12PresentCount = 0;
    U64   mD3D12FrameCount = 0;
    bool  mHDRSupported = false;
    bool  mHDRActive = false;
    F32   mDisplayMaxLuminance = 1000.0f;
    F32   mDisplayMinLuminance = 0.001f;

    void* mD3D12PresentAllocators[3] = { nullptr, nullptr, nullptr };
    void* mD3D12PresentCommandList = nullptr;
    void* mD3D12PresentFence = nullptr;
    void* mD3D12PresentFenceEvent = nullptr;
    U64   mD3D12PresentFenceValue = 0;

    void* mPresentSharedD3D12 = nullptr;
    void* mPresentGL = nullptr;
    void* mPresentGLHandle = nullptr;
    U32   mPresentTexWidth = 0;
    U32   mPresentTexHeight = 0;
    bool  allocatePresentResources(U32 w, U32 h);
    bool  releasePresentResources();

    // NVIDIA Reflex Low Latency
    bool  mReflexInitialized = false;
    bool  mReflexSupported = false;
    bool  mReflexActive = false;
    int   mReflexMode = 1;
    void* pfn_NvAPI_D3D_SetSleepMode = nullptr;
    void* pfn_NvAPI_D3D_Sleep = nullptr;
    void* pfn_NvAPI_D3D_SetLatencyMarker = nullptr;

    // DLSS 3 Frame Generation (RTX 40-series Optical Flow Accelerator)
    void* mFrameGenFeature = nullptr;
    void* mFrameGenParameters = nullptr;
    U32   mFrameGenWidth = 0;
    U32   mFrameGenHeight = 0;

    void* mHUDLessSharedD3D12 = nullptr;
    void* mHUDLessGL = nullptr;
    void* mHUDLessGLHandle = nullptr;

    void* mFrameGenOutputD3D12 = nullptr;

    // DirectX Raytracing (DXR) State & Acceleration Structures (BVH)
    bool  mDXRSupported = false;
    bool  mDXRActive = false;
    U32   mRaytracingTier = 0;
    U64   mRaysDispatchedCount = 0;

    void* mD3D12Device5 = nullptr;
    void* mD3D12CommandList4 = nullptr;

    void* mTLASBuffer = nullptr;
    void* mBLASBuffer = nullptr;
    void* mInstanceDescBuffer = nullptr;
    void* mScratchBuffer = nullptr;
    void* mMeshVertexBuffer = nullptr;
    void* mMeshIndexBuffer = nullptr;
    U64   mTLASSize = 0;
    U64   mBLASSize = 0;
    U32   mInstanceCount = 0;

    // Ray Traced Reflection and Shadow Shared Textures
    void* mRTReflectionSharedD3D12 = nullptr;
    void* mRTReflectionGL = nullptr;
    void* mRTReflectionGLHandle = nullptr;

    void* mRTShadowSharedD3D12 = nullptr;
    void* mRTShadowGL = nullptr;
    void* mRTShadowGLHandle = nullptr;
    void* mRTSunShadowPreLitD3D12 = nullptr; // R16G16_FLOAT current-frame pre-lit DXR sun shadow (.r=vis, .g=signedHitT)

    // Split Demodulated Diffuse GI Raw Output (Phase 2 ReBLUR)
    void* mRTDiffuseGiSharedD3D12 = nullptr;

    U32   mRTTexWidth = 0;
    U32   mRTTexHeight = 0;

    // Variable Rate Shading (VRS Tier 2) State
    bool  mVRSSupported = false;
    bool  mVRSActive = false;
    U32   mVRSTier = 0;
    U32   mVRSTileSize = 16;
    U32   mVRSImageWidth = 0;
    U32   mVRSImageHeight = 0;
    U64   mVRSFramesEvaluated = 0;
    void* mD3D12CommandList5 = nullptr;
    void* mVRSImageD3D12 = nullptr;
    void* mVRSUploadBuffer = nullptr;
    U32   mVRSImageState = 0; // D3D12_RESOURCE_STATE_COMMON

    // DLSS 3.5 Ray Reconstruction (DLSS-RR) State
    bool  mDLSSRRSupported = false;
    bool  mDLSSRRActive = false;
    U64   mNativeRrReflectionSubmission = 0u;
    bool  mDLSSRRInitialized = false;
    U64   mDLSSRREvaluationCount = 0;
    void* mDLSSRRFeature = nullptr;
    void* mDLSSRRParameters = nullptr;
    void* mDLSSRROutputD3D12 = nullptr;
    U32   mDLSSRRWidth = 0;
    U32   mDLSSRRHeight = 0;

    // RTXDI (RTX Direct Illumination) State & Resources
    bool  mRTXDISupported = false;
    bool  mRTXDIActive = false;
    bool  mRTXDIInitialized = false;
    U64   mRTXDIEvaluationCount = 0;
    U32   mRTXDILightCount = 0;
    U32   mRTXDIWidth = 0;
    U32   mRTXDIHeight = 0;

    void* mRTXDILightBuffer = nullptr;
    void* mRTXDILightUploadBuffer = nullptr;
    void* mRTXDIReservoirBuffer = nullptr;

    void* mRTXDILightingSharedD3D12 = nullptr;
    void* mRTXDILightingGL = nullptr;
    void* mRTXDILightingGLHandle = nullptr;

    // NVIDIA RTX Video Super Resolution (VSR) State & Resources
    bool  mRTXVSRSupported = false;
    bool  mRTXVSRActive = false;
    bool  mRTXVSRInitialized = false;
    U64   mRTXVSREvaluationCount = 0;
    U32   mVSRBufferWidth = 0;
    U32   mVSRBufferHeight = 0;
    void* mVSRScratchBuffer = nullptr;

    // DirectX 12 Ultimate Mesh Shaders State & Resources
    bool  mMeshShaderSupported = false;
    bool  mMeshShaderActive = false;
    bool  mMeshShaderInitialized = false;
    U32   mMeshShaderTier = 0;
    U64   mMeshletsProcessedCount = 0;
    U64   mMeshletsCulledCount = 0;
    void* mMeshShaderCommandList6 = nullptr;
    void* mMeshletBuffer = nullptr;
    void* mMeshletCullOutputBuffer = nullptr;
    // </FS:Firedodo>
};

#endif // FIREDODO_RENDER_BRIDGE_H
