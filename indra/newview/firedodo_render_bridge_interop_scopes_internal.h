// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// <FS:Firedodo>
// firedodo_render_bridge_interop_scopes_internal.h
// D3D12 interop helpers, RTT 3D preview scopes, and Streamline runtime split from firedodo_render_bridge_internal.h (ARCH C7).
// Included via firedodo_render_bridge_internal.h.
#pragma once

#include "firedodo_d3d12_kept_surfaces_internal.h"

// --- Shared block from firedodo_render_bridge.cpp (lines 25261-25417) ---
// owner is the pointer that will hold the surface (see createWorldSurface).
inline ID3D12Resource* MakeD3D12Tex(ID3D12Device* dev, UINT w, UINT h, DXGI_FORMAT fmt, bool uav, const void* owner)
{
    if (!dev || w == 0 || h == 0) return nullptr;
    D3D12_HEAP_PROPERTIES hp = {};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd = {};
    rd.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width            = w;
    rd.Height           = h;
    rd.DepthOrArraySize = 1;
    rd.MipLevels        = 1;
    rd.Format           = fmt;
    rd.SampleDesc.Count = 1;
    rd.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    rd.Flags            = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    ID3D12Resource *t = nullptr;
    HRESULT hr = firedodo_d3d12_kept_surfaces::createWorldSurface(
        dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr, &t, owner);
    if (FAILED(hr) || !t) return nullptr;
    (void)t->SetName(uav ? L"Firedodo_InteropUavTex" : L"Firedodo_InteropTex");
    return t;
}

inline double firedodoGpuBudgetNowSeconds()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// --- Shared block from firedodo_render_bridge.cpp (lines 25556-25655) ---
inline U64 sD3D12MainAllocatorFenceValues[3] = { 0, 0, 0 };
inline constexpr S32 kD3D12AuxAllocatorRingSize = 24;
inline ID3D12CommandAllocator* sD3D12AuxCommandAllocators[kD3D12AuxAllocatorRingSize] = {};
inline U64 sD3D12AuxAllocatorFenceValues[kD3D12AuxAllocatorRingSize] = {};
inline S32 sD3D12AuxAllocatorSlot = 0;
inline bool sD3D12AuxAllocatorUsedLastAcquire = false;

inline ID3D12CommandAllocator* acquireAndResetD3D12MainCommandAllocator(
    void* allocators[3],
    S32& frameSlot,
    void* fencePtr,
    void* fenceEvent)
{
    ID3D12Fence* fence = reinterpret_cast<ID3D12Fence*>(fencePtr);
    const S32 nextAuxSlot = (sD3D12AuxAllocatorSlot + 1) % kD3D12AuxAllocatorRingSize;
    ID3D12CommandAllocator* auxAlloc = sD3D12AuxCommandAllocators[nextAuxSlot];
    if (auxAlloc)
    {
        sD3D12AuxAllocatorSlot = nextAuxSlot;
        sD3D12AuxAllocatorUsedLastAcquire = true;
        const U64 requiredFence = sD3D12AuxAllocatorFenceValues[sD3D12AuxAllocatorSlot];
        if (fence && requiredFence > 0 && fence->GetCompletedValue() < requiredFence)
        {
            if (fenceEvent && SUCCEEDED(fence->SetEventOnCompletion(requiredFence, reinterpret_cast<HANDLE>(fenceEvent))))
            {
                WaitForSingleObject(reinterpret_cast<HANDLE>(fenceEvent), 2000);
            }
            if (fence->GetCompletedValue() < requiredFence)
            {
                LL_WARNS("Firedodo") << "D3D12 aux command allocator slot " << sD3D12AuxAllocatorSlot
                                     << " still in flight after wait; skipping reset." << LL_ENDL;
                return nullptr;
            }
        }
        if (FAILED(auxAlloc->Reset()))
        {
            return nullptr;
        }
        return auxAlloc;
    }

    sD3D12AuxAllocatorUsedLastAcquire = false;
    frameSlot = (frameSlot + 1) % 3;
    if (frameSlot < 0)
    {
        frameSlot = 0;
    }
    ID3D12CommandAllocator* alloc = reinterpret_cast<ID3D12CommandAllocator*>(allocators[frameSlot]);
    if (!alloc)
    {
        return nullptr;
    }
    const U64 requiredFence = sD3D12MainAllocatorFenceValues[frameSlot];
    if (fence && requiredFence > 0 && fence->GetCompletedValue() < requiredFence)
    {
        if (fenceEvent && SUCCEEDED(fence->SetEventOnCompletion(requiredFence, reinterpret_cast<HANDLE>(fenceEvent))))
        {
            WaitForSingleObject(reinterpret_cast<HANDLE>(fenceEvent), 2000);
        }
        if (fence->GetCompletedValue() < requiredFence)
        {
            LL_WARNS("Firedodo") << "D3D12 main command allocator slot " << frameSlot
                                 << " still in flight after wait; skipping reset." << LL_ENDL;
            return nullptr;
        }
    }
    if (FAILED(alloc->Reset()))
    {
        return nullptr;
    }
    return alloc;
}

inline void recordD3D12MainCommandAllocatorFence(
    S32 frameSlot,
    void* queuePtr,
    void* fencePtr,
    U64& fenceValue)
{
    ID3D12CommandQueue* queue = reinterpret_cast<ID3D12CommandQueue*>(queuePtr);
    ID3D12Fence* fence = reinterpret_cast<ID3D12Fence*>(fencePtr);
    if (queue && fence)
    {
        ++fenceValue;
        queue->Signal(fence, fenceValue);
        if (sD3D12AuxAllocatorUsedLastAcquire)
        {
            const S32 auxIdx = (sD3D12AuxAllocatorSlot >= 0) ? (sD3D12AuxAllocatorSlot % kD3D12AuxAllocatorRingSize) : 0;
            sD3D12AuxAllocatorFenceValues[auxIdx] = fenceValue;
        }
        else
        {
            const S32 slotIdx = (frameSlot >= 0) ? (frameSlot % 3) : 0;
            sD3D12MainAllocatorFenceValues[slotIdx] = fenceValue;
        }
    }
}

inline U64 sD3D12PresentAllocatorFenceValues[3] = { 0, 0, 0 };

inline bool firedodoInteropTimingEnabled()
{
    return LLStartUp::getStartupState() == STATE_STARTED &&
        !gCubeSnapshot && !gSnapshot && !LLPipeline::sReflectionRender &&
        !LLPipeline::sShadowRender && !LLPipeline::sImpostorRender && !LLPipeline::sRenderingHUDs &&
        LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD;
}

#ifndef FIREDODO_FAS11_BRIDGE_PACKETS_DEFINED
#define FIREDODO_FAS11_BRIDGE_PACKETS_DEFINED
struct FiredodoFrameGenInputsV2
{
    ID3D12Resource* hudlessColorResource = nullptr;
    ID3D12Resource* worldHdrLinearResource = nullptr;
    ID3D12Resource* uiColorAndAlphaResource = nullptr;
    ID3D12Resource* depthResource = nullptr;
    ID3D12Resource* motionVectorsResource = nullptr;
    ID3D12Resource* normalRoughnessResource = nullptr;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t renderWidth = 0u;
    uint32_t renderHeight = 0u;
    uint32_t hudlessFormat = 0u;
    uint32_t reverseZ = 0u;
    uint32_t cameraCutReset = 0u;
    uint32_t hdr10Active = 0u;
    uint32_t hudlessColorState = 0u;
    uint32_t uiColorAndAlphaState = 0u;
    uint32_t depthState = 0u;
    uint32_t motionVectorsState = 0u;
    uint32_t normalRoughnessState = 0u;
    uint32_t statePad0 = 0u;
    float motionVecScaleToUvX = 0.0f;
    float motionVecScaleToUvY = 0.0f;
    float jitterOffsetPxX = 0.0f;
    float jitterOffsetPxY = 0.0f;
    float nearZ = 0.0f;
    float farZ = 0.0f;
    float fovYRadians = 0.0f;
    float aspectRatio = 0.0f;
    float cameraPosWorld[3]{};
    float pad0 = 0.0f;
    float cameraFwd[3]{};
    float pad1 = 0.0f;
    float cameraRight[3]{};
    float pad2 = 0.0f;
    float cameraUp[3]{};
    float pad3 = 0.0f;
    float currProj[16]{};
    float clipToPrevClip[16]{};
};
struct FiredodoGpuInstanceMetaV1
{
    uint32_t vbArenaKind;
    uint32_t firstIndex;
    int32_t  baseVertex;
    uint32_t baseColorHeapIdx;
    uint32_t normalHeapIdx;
    uint32_t ormHeapIdx;
    uint32_t materialFlags;
    uint32_t samplerHeapIdx;
    float    baseColor[4];
    float    uvScaleAndCutoff[4];
};
static_assert(sizeof(FiredodoGpuInstanceMetaV1) == 64, "FiredodoGpuInstanceMetaV1 must be 64B");
struct FiredodoDxrBindlessSceneV1
{
    ID3D12DescriptorHeap* srvHeap;
    ID3D12DescriptorHeap* samplerHeap;
    uint32_t srvFrameDescriptorBase;
    uint32_t reflUavLogicalSlot;
    uint32_t shadowUavLogicalSlot;
    uint32_t instanceCount;
    ID3D12Resource* staticVbResource;
    ID3D12Resource* staticIbResource;
    uint32_t staticVertexCount;
    uint32_t staticIndexCount;
    uint64_t staticContentRevision;
    uint32_t staticFirstIndex;
    int32_t staticBaseVertex;
    uint64_t staticWorldSerial;
    uint64_t staticWorldFence;
    float staticWorldTransform[12];
    ID3D12Resource* skinnedVbResource;
    ID3D12Resource* riggedIbResource;
    uint32_t skinnedVertexCount;
    uint32_t riggedIndexCount;
    D3D12_GPU_VIRTUAL_ADDRESS instanceMetaGpuVa;
    ID3D12Resource* depthResource;
    ID3D12Resource* normalRoughnessResource;
    float invViewProj[16];
    float viewProj[16];
    float sunDirWorld[4];
    float cameraOriginWorld[4];
    ID3D12Resource* primaryAlbedoResource;
    ID3D12Resource* velocityResource;
    uint32_t punctualLightCount;
    uint32_t restirOpaqueActive;
    float camNearZ;
    float camFarZ;
    uint32_t restirLightSlotChangedMask[16];
    uint32_t restirTop4SrvLogicalSlot;
    uint32_t restirTop4UavLogicalSlot;
    uint32_t airLightSrvLogicalSlot;
    uint32_t airLightUavLogicalSlot;
    uint32_t restirGiSlotBase;
    uint32_t skyAndDynamicSlotBase;
    float frameDeltaSeconds;
    float rtxShadowPenumbra;
    bool depthIsPixelShaderResource;
    bool waterRtActive;
    ID3D12Resource* waterRtSurfResource;
    ID3D12Resource* waterRtHalfReflResource;
};
#endif

#include "firedodo_viewer_d3d12_scopes_internal.h"
extern void firedodoQueryNativeD3D12UiCacheStats(uint64_t* outHits, uint64_t* outMisses, uint64_t* outBypassed, bool* outLastFrameHit) noexcept;
extern void firedodoSetDirectNativeHdr10DisplayConfig(bool hdr10Active, float paperWhiteNits, float peakLuminanceNits, float maxFullFrameLuminanceNits) noexcept;
extern bool firedodoIsDirectNativeHdr10Active() noexcept;
extern bool firedodoQueryDirectNativeFrameGenInputsV2(FiredodoFrameGenInputsV2* outInputs) noexcept;
extern bool firedodoQueryDirectNativeDxrBindlessSceneV1(ID3D12CommandQueue* consumerQueue, ID3D12Resource* reflUavTex, ID3D12Resource* shadowUavTex, FiredodoDxrBindlessSceneV1* outScene) noexcept;
extern void firedodoQueryDirectNativePhase11Telemetry(uint32_t* outBindlessActive, uint32_t* outIndirectActive, uint32_t* outIndirectBucketsDrawn, uint64_t* outGpuBcnEncodedTotal, uint64_t* outGpuBcnDiskQueuedTotal) noexcept;
extern bool firedodoSupportsD3D12Sm66Bindless(ID3D12Device* dev) noexcept;
extern bool firedodoCompileD3D12Sm66BindlessBytecode(ID3D12Device* dev, const char* cacheTag, const char* hlslSrc, size_t hlslLen, const char* entryPoint, const char* targetProfile, const D3D_SHADER_MACRO* defines, std::vector<uint8_t>& outBytecode, std::string* outError) noexcept;
extern bool firedodoCompileD3D12Sm69BindlessBytecode(ID3D12Device* dev, const char* cacheTag, const char* hlslSrc, size_t hlslLen, const char* entryPoint, const char* targetProfile, const D3D_SHADER_MACRO* defines, std::vector<uint8_t>& outBytecode, std::string* outError) noexcept;
extern const char* firedodoGetBindlessDxrRaytracingHlsl() noexcept;
extern const char* firedodoGetDxrOmmBakeHlsl() noexcept;
extern const char* firedodoGetDxrNrcTrainHlsl() noexcept;

// Viewer RTT 3D preview & snapshot present-suppression scopes provided by firedodo_viewer_d3d12_scopes_internal.h.

inline uint32_t sD3D12ResourceBindingTier = 0u;

namespace firedodo_sl
{
    struct StructType
    {
        uint32_t data1;
        uint16_t data2;
        uint16_t data3;
        uint8_t  data4[8];
    };

    struct BaseStructure
    {
        BaseStructure* next = nullptr;
        StructType type{};
        size_t version = 1u;
    };

    enum class Result : int32_t
    {
        eOk = 0
    };

    enum class Boolean : uint8_t
    {
        eFalse = 0,
        eTrue = 1,
        eInvalid = 2
    };

    using Feature = uint32_t;
    inline constexpr Feature kFeatureDLSS   = 0u;
    inline constexpr Feature kFeatureReflex = 3u;
    inline constexpr Feature kFeaturePCL    = 12u;
    inline constexpr Feature kFeatureDLSS_G = 1000u;

    inline constexpr uint64_t makeSdkVersion(uint64_t major, uint64_t minor, uint64_t build) noexcept
    {
        return (major << 48u) | (minor << 32u) | (build << 16u) | 0x0001eb47ull;
    }

    enum class LogLevel : uint32_t
    {
        eOff = 0,
        eDefault = 1,
        eVerbose = 2
    };

    enum class PreferenceFlags : uint64_t
    {
        eNone = 0ull,
        eDisableCLStateTracking = 1ull << 0,
        eDisableDebugText = 1ull << 1,
        eUseManualHooking = 1ull << 2,
        eAllowOTA = 1ull << 3,
        eBypassOSVersionCheck = 1ull << 4,
        eUseDXGIFactoryProxy = 1ull << 5,
        eLoadDownloadedPlugins = 1ull << 6,
        eUseFrameBasedResourceTagging = 1ull << 7
    };

    enum class EngineType : uint32_t
    {
        eCustom = 0,
        eUnreal = 1,
        eUnity = 2
    };

    enum class RenderAPI : uint32_t
    {
        eD3D11 = 0,
        eD3D12 = 1,
        eVK = 2
    };

    using PFun_LogMessageCallback = void(LogLevel type, const char* msg);

    struct Preferences : BaseStructure
    {
        Preferences() noexcept
        {
            type = { 0x1ca10965u, 0xbf8eu, 0x432bu, { 0x8du, 0xa1u, 0x67u, 0x16u, 0xd8u, 0x79u, 0xfbu, 0x14u } };
            version = 1u;
        }
        bool showConsole = false;
        LogLevel logLevel = LogLevel::eOff;
        const wchar_t** pathsToPlugins = nullptr;
        uint32_t numPathsToPlugins = 0u;
        const wchar_t* pathToLogsAndData = nullptr;
        void* allocateCallback = nullptr;
        void* releaseCallback = nullptr;
        PFun_LogMessageCallback* logMessageCallback = nullptr;
        PreferenceFlags flags = static_cast<PreferenceFlags>(
            static_cast<uint64_t>(PreferenceFlags::eDisableCLStateTracking) |
            static_cast<uint64_t>(PreferenceFlags::eUseDXGIFactoryProxy));
        const Feature* featuresToLoad = nullptr;
        uint32_t numFeaturesToLoad = 0u;
        uint32_t applicationId = 231313132u;
        EngineType engine = EngineType::eCustom;
        const char* engineVersion = "1.0.0";
        const char* projectId = "a0f57b54-1daf-4934-90ae-c4035c19df04";
        RenderAPI renderAPI = RenderAPI::eD3D12;
    };

    struct AdapterInfo : BaseStructure
    {
        AdapterInfo() noexcept
        {
            type = { 0x0677315fu, 0xa746u, 0x4492u, { 0x9fu, 0x42u, 0xcbu, 0x61u, 0x42u, 0xc9u, 0xc3u, 0xd4u } };
            version = 1u;
        }
        uint8_t* deviceLUID = nullptr;
        uint32_t deviceLUIDSizeInBytes = 0u;
        void* vkPhysicalDevice = nullptr;
    };

    struct ViewportHandle : BaseStructure
    {
        explicit ViewportHandle(uint32_t id = 0u) noexcept : value(id)
        {
            type = { 0x171b6435u, 0x9b3cu, 0x4fc8u, { 0x99u, 0x94u, 0xfbu, 0xe5u, 0x25u, 0x69u, 0xaau, 0xa4u } };
            version = 1u;
        }
        uint32_t value = 0u;
    };

    struct FrameToken
    {
        virtual operator uint32_t() const = 0;
    };

    struct Extent
    {
        uint32_t top = 0u;
        uint32_t left = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
    };

    enum class ResourceType : uint8_t
    {
        eTex2d = 0,
        eBuffer = 1
    };

    enum class ResourceLifecycle : uint32_t
    {
        eOnlyValidNow = 0,
        eValidUntilPresent = 1,
        eValidUntilEvaluate = 2
    };

    using BufferType = uint32_t;
    inline constexpr BufferType kBufferTypeDepth              = 0u;
    inline constexpr BufferType kBufferTypeMotionVectors      = 1u;
    inline constexpr BufferType kBufferTypeHUDLessColor       = 2u;
    inline constexpr BufferType kBufferTypeScalingInputColor  = 3u;
    inline constexpr BufferType kBufferTypeScalingOutputColor = 4u;
    inline constexpr BufferType kBufferTypeNormalRoughness    = 14u;
    inline constexpr BufferType kBufferTypeUIColorAndAlpha    = 23u;

    struct Resource : BaseStructure
    {
        Resource() noexcept
        {
            type = { 0x3a9d70cfu, 0x2418u, 0x4b72u, { 0x83u, 0x91u, 0x13u, 0xf8u, 0x72u, 0x1cu, 0x72u, 0x61u } };
            version = 1u;
        }
        Resource(ResourceType resType, void* nativeRes, uint32_t d3dState = 0u) noexcept : Resource()
        {
            resourceType = resType;
            native = nativeRes;
            state = d3dState;
        }
        ResourceType resourceType = ResourceType::eTex2d;
        void* native = nullptr;
        void* memory = nullptr;
        void* view = nullptr;
        uint32_t state = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        uint32_t nativeFormat = 0u;
        uint32_t mipLevels = 1u;
        uint32_t arrayLayers = 1u;
        uint64_t gpuVirtualAddress = 0ull;
        uint32_t flags = 0u;
        uint32_t usage = 0u;
        uint32_t reserved = 0u;
    };

    struct ResourceTag : BaseStructure
    {
        ResourceTag() noexcept
        {
            type = { 0x4c6a5226u, 0x8e51u, 0x471cu, { 0x90u, 0x14u, 0x61u, 0x5bu, 0xd8u, 0x29u, 0x6bu, 0xabu } };
            version = 1u;
        }
        ResourceTag(Resource* res, BufferType btype, ResourceLifecycle life, const Extent* ext = nullptr) noexcept
            : ResourceTag()
        {
            resource = res;
            bufferType = btype;
            lifecycle = life;
            if (ext) extent = *ext;
        }
        Resource* resource = nullptr;
        BufferType bufferType = 0u;
        ResourceLifecycle lifecycle = ResourceLifecycle::eValidUntilPresent;
        Extent extent{};
    };

    struct float2 { float x = 0.0f, y = 0.0f; };
    struct float3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
    struct float4 { float x = 0.0f, y = 0.0f, z = 0.0f, w = 0.0f; };
    struct float4x4 { float4 row[4]{}; };

    struct Constants : BaseStructure
    {
        Constants() noexcept
        {
            type = { 0xdcd35c2bu, 0x4e39u, 0x4a21u, { 0x99u, 0x94u, 0x46u, 0x7eu, 0x92u, 0x8du, 0x78u, 0x21u } };
            version = 2u;
        }
        float4x4 cameraViewToClip{};
        float4x4 clipToCameraView{};
        float4x4 clipToLensClip{};
        float4x4 clipToPrevClip{};
        float4x4 prevClipToClip{};
        float2 jitterOffset{};
        float2 mvecScale{};
        float2 cameraPinholeOffset{};
        float3 cameraPos{};
        float3 cameraUp{};
        float3 cameraRight{};
        float3 cameraFwd{};
        float cameraNear = 0.1f;
        float cameraFar = 1024.0f;
        float cameraFOV = 1.04719755f;
        float cameraAspectRatio = 1.77777778f;
        float motionVectorsInvalidValue = -1e10f;
        Boolean depthInverted = Boolean::eFalse;
        Boolean cameraMotionIncluded = Boolean::eTrue;
        Boolean motionVectors3D = Boolean::eFalse;
        Boolean reset = Boolean::eFalse;
        Boolean orthographicProjection = Boolean::eFalse;
        Boolean motionVectorsDilated = Boolean::eFalse;
        Boolean motionVectorsJittered = Boolean::eFalse;
        float minRelativeLinearDepthObjectSeparation = 40.0f;
    };

    enum class DLSSGMode : uint32_t
    {
        eOff = 0u,
        eOn = 1u,
        eAuto = 2u
    };

    enum class DLSSGFlags : uint32_t
    {
        eShowOnlyInterpolatedFrame = 1u << 0,
        eDynamicResolutionEnabled = 1u << 1,
        eRequestVRAMEstimate = 1u << 2,
        eRetainResourcesWhenOff = 1u << 3,
        eEnableFullscreenMenuDetection = 1u << 4
    };

    enum class DLSSGStatus : uint32_t
    {
        eOk = 0u
    };

    struct DLSSGOptions : BaseStructure
    {
        DLSSGOptions() noexcept
        {
            type = { 0xfac5f1cbu, 0x2dfdu, 0x4f36u, { 0xa1u, 0xe6u, 0x3au, 0x9eu, 0x86u, 0x52u, 0x56u, 0xc5u } };
            version = 1u;
        }
        DLSSGMode mode = DLSSGMode::eOff;
        uint32_t numFramesToGenerate = 1u;
        DLSSGFlags flags = DLSSGFlags::eRetainResourcesWhenOff;
        uint32_t dynamicResWidth = 0u;
        uint32_t dynamicResHeight = 0u;
        uint32_t numBackBuffers = 3u;
        uint32_t mvecDepthWidth = 0u;
        uint32_t mvecDepthHeight = 0u;
        uint32_t colorWidth = 0u;
        uint32_t colorHeight = 0u;
        uint32_t colorBufferFormat = 0u;
        uint32_t mvecBufferFormat = 0u;
        uint32_t depthBufferFormat = 0u;
        uint32_t hudLessBufferFormat = 0u;
        uint32_t uiBufferFormat = 0u;
        void* onErrorCallback = nullptr;
    };

    struct DLSSGState : BaseStructure
    {
        DLSSGState() noexcept
        {
            type = { 0x6ef716e3u, 0x9614u, 0x4362u, { 0x84u, 0x66u, 0xecu, 0x2fu, 0x91u, 0x1eu, 0x63u, 0x58u } };
            version = 1u;
        }
        uint64_t estimatedVRAMUsageInBytes = 0ull;
        DLSSGStatus status = DLSSGStatus::eOk;
        uint32_t minWidthOrHeight = 0u;
        uint32_t numFramesActuallyPresented = 0u;
    };

    enum class ReflexMode : uint32_t
    {
        eOff = 0u,
        eLowLatency = 1u,
        eLowLatencyWithBoost = 2u
    };

    enum class PCLMarker : uint32_t
    {
        eSimulationStart = 0u,
        eSimulationEnd = 1u,
        eRenderSubmitStart = 2u,
        eRenderSubmitEnd = 3u,
        ePresentStart = 4u,
        ePresentEnd = 5u,
        eInputSample = 6u,
        eTriggerFlash = 7u,
        ePCLLatencyPing = 8u
    };

    struct ReflexOptions : BaseStructure
    {
        ReflexOptions() noexcept
        {
            type = { 0xf0bb5985u, 0xd5adu, 0x4312u, { 0x88u, 0x4cu, 0x32u, 0x11u, 0xd4u, 0x11u, 0x55u, 0x89u } };
            version = 1u;
        }
        ReflexMode mode = ReflexMode::eOff;
        uint32_t frameLimitUs = 0u;
        bool useMarkersToOptimize = true;
        uint16_t virtualKey = 0u;
        uint32_t idThread = 0u;
    };

    struct ReflexFrameReport
    {
        uint64_t frameID = 0ull;
        uint64_t inputSampleTime = 0ull;
        uint64_t simStartTime = 0ull;
        uint64_t simEndTime = 0ull;
        uint64_t renderSubmitStartTime = 0ull;
        uint64_t renderSubmitEndTime = 0ull;
        uint64_t presentStartTime = 0ull;
        uint64_t presentEndTime = 0ull;
        uint64_t driverStartTime = 0ull;
        uint64_t driverEndTime = 0ull;
        uint64_t osRenderQueueStartTime = 0ull;
        uint64_t osRenderQueueEndTime = 0ull;
        uint64_t gpuRenderStartTime = 0ull;
        uint64_t gpuRenderEndTime = 0ull;
        uint32_t gpuActiveRenderTimeUs = 0u;
        uint32_t gpuFrameTimeUs = 0u;
    };

    struct ReflexState : BaseStructure
    {
        ReflexState() noexcept
        {
            type = { 0xf0e38d58u, 0x6e03u, 0x49b2u, { 0xafu, 0xb1u, 0x65u, 0x92u, 0x7cu, 0x43u, 0x89u, 0x6au } };
            version = 1u;
        }
        bool lowLatencyAvailable = false;
        bool latencyReportAvailable = false;
        uint32_t statsWindowMessage = 0u;
        ReflexFrameReport frameReport[64]{};
        bool flashIndicatorDriverControlled = false;
    };

    using PFun_slInit = Result(*)(const Preferences& pref, uint64_t sdkVersion);
    using PFun_slShutdown = Result(*)();
    using PFun_slIsFeatureSupported = Result(*)(Feature feature, const AdapterInfo& adapterInfo);
    using PFun_slIsFeatureLoaded = Result(*)(Feature feature, bool& loaded);
    using PFun_slSetFeatureLoaded = Result(*)(Feature feature, bool loaded);
    using PFun_slEvaluateFeature = Result(*)(Feature feature, const FrameToken& frame, const BaseStructure** inputs, uint32_t numInputs, void* commandBuffer);
    using PFun_slGetNewFrameToken = Result(*)(FrameToken*& token, const uint32_t* frameIndex);
    using PFun_slSetConstants = Result(*)(const Constants& values, const FrameToken& frame, const ViewportHandle& viewport);
    using PFun_slSetTag = Result(*)(const ViewportHandle& viewport, const ResourceTag* tags, uint32_t numTags, void* commandBuffer);
    using PFun_slSetTagForFrame = Result(*)(const FrameToken& frame, const ViewportHandle& viewport, const ResourceTag* tags, uint32_t numTags, void* commandBuffer);
    using PFun_slGetFeatureFunction = Result(*)(Feature feature, const char* functionName, void*& function);
    using PFun_slGetNativeInterface = Result(*)(void* proxyInterface, void** baseInterface);
    using PFun_slUpgradeInterface = Result(*)(void** baseInterface);

    using PFun_slDLSSGSetOptions = Result(*)(const ViewportHandle& viewport, const DLSSGOptions& options);
    using PFun_slDLSSGGetState = Result(*)(const ViewportHandle& viewport, DLSSGState& state, const DLSSGOptions* options);
    using PFun_slReflexSetOptions = Result(*)(const ReflexOptions& options);
    using PFun_slReflexSleep = Result(*)(const FrameToken& frame);
    using PFun_slReflexGetState = Result(*)(ReflexState& state);
    using PFun_slPCLSetMarker = Result(*)(PCLMarker marker, const FrameToken& frame);
    using PFun_slReflexSetMarker = Result(*)(PCLMarker marker, const FrameToken& frame);

    struct StreamlineRuntime
    {
        HMODULE hInterposer = nullptr;
        bool initialized = false;
        bool interposerHooksActive = false;
        bool dlssGSupported = false;
        bool dlssGActive = false;
        bool reflexSupported = false;
        bool pclSupported = false;
        uint32_t lastFrameIndex = 0u;
        FrameToken* currentFrameToken = nullptr;

        PFun_slInit slInit = nullptr;
        PFun_slShutdown slShutdown = nullptr;
        PFun_slIsFeatureSupported slIsFeatureSupported = nullptr;
        PFun_slIsFeatureLoaded slIsFeatureLoaded = nullptr;
        PFun_slSetFeatureLoaded slSetFeatureLoaded = nullptr;
        PFun_slEvaluateFeature slEvaluateFeature = nullptr;
        PFun_slGetNewFrameToken slGetNewFrameToken = nullptr;
        PFun_slSetConstants slSetConstants = nullptr;
        PFun_slSetTag slSetTag = nullptr;
        PFun_slSetTagForFrame slSetTagForFrame = nullptr;
        PFun_slGetFeatureFunction slGetFeatureFunction = nullptr;
        PFun_slGetNativeInterface slGetNativeInterface = nullptr;
        PFun_slUpgradeInterface slUpgradeInterface = nullptr;

        PFun_slDLSSGSetOptions slDLSSGSetOptions = nullptr;
        PFun_slDLSSGGetState slDLSSGGetState = nullptr;
        PFun_slReflexSetOptions slReflexSetOptions = nullptr;
        PFun_slReflexSleep slReflexSleep = nullptr;
        PFun_slReflexGetState slReflexGetState = nullptr;
        PFun_slPCLSetMarker slPCLSetMarker = nullptr;
        PFun_slReflexSetMarker slReflexSetMarker = nullptr;

        template <typename T>
        T* unwrapNative(T* proxyOrNative) const noexcept
        {
            if (!proxyOrNative || !initialized || !slGetNativeInterface)
            {
                return proxyOrNative;
            }
            void* rawPtr = nullptr;
            if (slGetNativeInterface(proxyOrNative, &rawPtr) == Result::eOk && rawPtr)
            {
                return reinterpret_cast<T*>(rawPtr);
            }
            return proxyOrNative;
        }

        FrameToken* ensureFrameToken(uint32_t frameIdx) noexcept
        {
            if (!initialized || !slGetNewFrameToken)
            {
                return nullptr;
            }
            if (currentFrameToken && lastFrameIndex == frameIdx)
            {
                return currentFrameToken;
            }
            FrameToken* tok = nullptr;
            if (slGetNewFrameToken(tok, &frameIdx) == Result::eOk && tok)
            {
                currentFrameToken = tok;
                lastFrameIndex = frameIdx;
                return tok;
            }
            return currentFrameToken;
        }

        void resetFunctionTable() noexcept
        {
            initialized = false;
            interposerHooksActive = false;
            dlssGSupported = false;
            dlssGActive = false;
            reflexSupported = false;
            pclSupported = false;
            lastFrameIndex = 0u;
            currentFrameToken = nullptr;
            slInit = nullptr;
            slShutdown = nullptr;
            slIsFeatureSupported = nullptr;
            slIsFeatureLoaded = nullptr;
            slSetFeatureLoaded = nullptr;
            slEvaluateFeature = nullptr;
            slGetNewFrameToken = nullptr;
            slSetConstants = nullptr;
            slSetTag = nullptr;
            slSetTagForFrame = nullptr;
            slGetFeatureFunction = nullptr;
            slGetNativeInterface = nullptr;
            slUpgradeInterface = nullptr;
            slDLSSGSetOptions = nullptr;
            slDLSSGGetState = nullptr;
            slReflexSetOptions = nullptr;
            slReflexSleep = nullptr;
            slReflexGetState = nullptr;
            slPCLSetMarker = nullptr;
            slReflexSetMarker = nullptr;
        }
    };

    inline StreamlineRuntime sRuntime;
}
// </FS:Firedodo>
