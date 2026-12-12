/**
 * @file firedodo_d3d12_rtx_dlss_and_reflex.cpp
 * @brief DLSS SR, DLSS 3.5 Ray Reconstruction, Streamline Frame Generation, NVIDIA Reflex, and neural material methods (M5).
 */

#include "llviewerprecompiledheaders.h"
#include "llappviewer.h"
#include "llframetimer.h"
#include "firedodo_render_bridge_internal.h"
#include "firedodo_d3d12_render_packet_internal.h"
#include "firedodo_d3d12_render_thread_internal.h"
#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_dxr_static_arena_policy.h"
#include "firedodo_framegen_submission.h"
#include "firedodo_rr_guide_submission.h"
#include "firedodo_rr_guide_probe.h"
#include "firedodo_streamline_runtime.h"
#include "firedodo_streamline_framegen_delivery.h"
#include "firedodo_streamline_fg_active_pilot.h"
#include "firedodo_native_present_observer.h"
#include "firedodo_native_rtx_budget_probe.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002u
#endif

#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_d3d12_rtx_dlss_and_reflex_internal.h"

namespace firedodo_d3d12_rtx
{
bool   sPreTonemapDlssRrHandledThisFrame = false;
bool   sPreTonemapDlssRrSucceededThisFrame = false;
bool   sPreTonemapDlssRrOwnsFeature = false;
std::atomic<std::uint64_t> sNgxDlssVramBytesAtomic{0u};

inline std::uint64_t refreshNgxDlssVramStatsAtomic(void* params, bool featureActive) noexcept
{
#if FIREDODO_HAS_NVIDIA_NGX_SDK
    if (!featureActive || !params)
    {
        sNgxDlssVramBytesAtomic.store(0u, std::memory_order_relaxed);
        return 0u;
    }
    U64 queriedBytes = 0u;
    const NVSDK_NGX_Result res = safe_ngx_dlss_get_stats(
        reinterpret_cast<NVSDK_NGX_Parameter*>(params), &queriedBytes);
    if (NVSDK_NGX_SUCCEED(res))
    {
        sNgxDlssVramBytesAtomic.store(queriedBytes, std::memory_order_relaxed);
        return queriedBytes;
    }
    return sNgxDlssVramBytesAtomic.load(std::memory_order_relaxed);
#else
    (void)params;
    (void)featureActive;
    sNgxDlssVramBytesAtomic.store(0u, std::memory_order_relaxed);
    return 0u;
#endif
}
U32    sPreTonemapRrRenderW = 0u;
U32    sPreTonemapRrRenderH = 0u;
U32    sPreTonemapRrOutputW = 0u;
U32    sPreTonemapRrOutputH = 0u;
int    sPreTonemapRrPerfQuality = -1;
int    sPreTonemapRrCreateFlags = 0;
U32    sPreTonemapRrRenderPreset = UINT32_MAX;
ID3D12CommandAllocator* sPreTonemapRrCmdAlloc[4] = { nullptr, nullptr, nullptr, nullptr };
U64    sPreTonemapRrAllocFence[4] = { 0u, 0u, 0u, 0u };
ID3D12GraphicsCommandList* sPreTonemapRrCmdList = nullptr;
U32    sPreTonemapRrAllocSlot = 0u;

struct NativeDlssRrPreTonemapRequest
{
    ID3D12Resource* worldHdrInput = nullptr;
    D3D12_RESOURCE_STATES worldHdrInputState = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12Resource* worldHdrOutput = nullptr;
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    ID3D12Resource* depthInput = nullptr;
    D3D12_RESOURCE_STATES depthInputState = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    ID3D12Resource* velocityInput = nullptr;
    D3D12_RESOURCE_STATES velocityInputState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    ID3D12Resource* diffuseAlbedoGuide = nullptr;
    ID3D12Resource* specularAlbedoGuide = nullptr;
    ID3D12Resource* normalRoughnessGuide = nullptr;
    ID3D12Resource* hitDistanceGuide = nullptr;
    std::uint32_t renderWidth = 0u;
    std::uint32_t renderHeight = 0u;
    std::uint32_t outputWidth = 0u;
    std::uint32_t outputHeight = 0u;
    float mvScaleX = 1.0f;
    float mvScaleY = 1.0f;
    float jitterOffsetPxX = 0.0f;
    float jitterOffsetPxY = 0.0f;
    bool resetHistory = false;
    bool hasCameraMatrices = false;
    float worldToViewRowVec[16] = {};
    float viewToClipRowVec[16] = {};
    ID3D12Resource* exposureInput = nullptr;
    D3D12_RESOURCE_STATES exposureInputState = D3D12_RESOURCE_STATE_COMMON;
    float exposureScale = 1.0f;
    ID3D12Resource* reactiveMaskInput = nullptr;
    D3D12_RESOURCE_STATES reactiveMaskInputState = D3D12_RESOURCE_STATE_COMMON;
};

static thread_local const NativeDlssRrPreTonemapRequest* tNativeDlssRrPreTonemapReq = nullptr;

struct ScopedNativeDlssRrPreTonemapRequest
{
    const NativeDlssRrPreTonemapRequest* prev = nullptr;
    explicit ScopedNativeDlssRrPreTonemapRequest(const NativeDlssRrPreTonemapRequest* req) noexcept
        : prev(tNativeDlssRrPreTonemapReq)
    {
        tNativeDlssRrPreTonemapReq = req;
    }
    ~ScopedNativeDlssRrPreTonemapRequest() noexcept
    {
        tNativeDlssRrPreTonemapReq = prev;
    }
};

bool sSlDlssGSessionFailed = false;
bool sLiveFrameGenInitDone = false;
firedodo_native::FrameGenPresentMeasurements sFrameGenPresentMeasurements;

BuiltInD3D12ReflexPacerState sReflexPacer;

void invertRowMajor4x4(const float m[16], float outInv[16]) noexcept
{
    double aug[4][8] = {};
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            const float v = m[r * 4 + c];
            aug[r][c] = std::isfinite(v) ? static_cast<double>(v) : ((r == c) ? 1.0 : 0.0);
            aug[r][4 + c] = (r == c) ? 1.0 : 0.0;
        }
    }

    for (int col = 0; col < 4; ++col)
    {
        int pivot = col;
        double maxAbs = std::fabs(aug[col][col]);
        for (int r = col + 1; r < 4; ++r)
        {
            const double cand = std::fabs(aug[r][col]);
            if (cand > maxAbs)
            {
                maxAbs = cand;
                pivot = r;
            }
        }
        if (maxAbs < 1e-12)
        {
            std::memset(outInv, 0, sizeof(float) * 16u);
            outInv[0] = outInv[5] = outInv[10] = outInv[15] = 1.0f;
            return;
        }
        if (pivot != col)
        {
            for (int k = 0; k < 8; ++k)
            {
                std::swap(aug[col][k], aug[pivot][k]);
            }
        }
        const double invDiag = 1.0 / aug[col][col];
        for (int k = 0; k < 8; ++k)
        {
            aug[col][k] *= invDiag;
        }
        for (int r = 0; r < 4; ++r)
        {
            if (r != col)
            {
                const double factor = aug[r][col];
                for (int k = 0; k < 8; ++k)
                {
                    aug[r][k] -= factor * aug[col][k];
                }
            }
        }
    }

    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            outInv[r * 4 + c] = static_cast<float>(aug[r][4 + c]);
        }
    }
}

void copyToSlFloat4x4(const float src[16], firedodo_sl::float4x4& dst) noexcept
{
    for (int r = 0; r < 4; ++r)
    {
        dst.row[r].x = src[r * 4 + 0];
        dst.row[r].y = src[r * 4 + 1];
        dst.row[r].z = src[r * 4 + 2];
        dst.row[r].w = src[r * 4 + 3];
    }
}

void disableStreamlineFrameGenMode() noexcept
{
    firedodo_native::disableFrameGen<firedodo_sl::DLSSGOptions>(
        firedodo_sl::sRuntime, firedodo_sl::ViewportHandle(0u), sFrameGenPresentMeasurements);
}

struct StreamlineFrameGenBuiltPlan
{
    uint32_t effectiveRenderW = 0u;
    uint32_t effectiveRenderH = 0u;
    firedodo_sl::Extent fullExtent{};
    firedodo_sl::Extent renderExtent{};
    firedodo_sl::Resource resHudless{};
    firedodo_sl::Resource resUi{};
    firedodo_sl::Resource resDepth{};
    firedodo_sl::Resource resMvec{};
    firedodo_sl::Resource resNormRough{};
    firedodo_sl::ResourceTag tagHudless{};
    firedodo_sl::ResourceTag tagUi{};
    firedodo_sl::ResourceTag tagDepth{};
    firedodo_sl::ResourceTag tagMvec{};
    firedodo_sl::ResourceTag tagNormRough{};
    firedodo_sl::ResourceTag submittedTags[5]{};
    uint32_t submittedTagCount = 0u;
    firedodo_sl::DLSSGOptions opts{};
    firedodo_sl::Constants consts{};
};

bool buildStreamlineFrameGenPlan(
    const FiredodoFrameGenInputsV2& fgIn,
    int swapChainFormat,
    bool inspectResourceDesc,
    StreamlineFrameGenBuiltPlan& outPlan) noexcept
{
    outPlan = StreamlineFrameGenBuiltPlan{};
    if (fgIn.width == 0u || fgIn.height == 0u)
    {
        return false;
    }

    const uint32_t effectiveRenderW = (fgIn.renderWidth > 0u) ? fgIn.renderWidth : fgIn.width;
    const uint32_t effectiveRenderH = (fgIn.renderHeight > 0u) ? fgIn.renderHeight : fgIn.height;
    outPlan.effectiveRenderW = effectiveRenderW;
    outPlan.effectiveRenderH = effectiveRenderH;
    outPlan.fullExtent = firedodo_sl::Extent{ 0u, 0u, fgIn.width, fgIn.height };
    outPlan.renderExtent = firedodo_sl::Extent{ 0u, 0u, effectiveRenderW, effectiveRenderH };

    auto transposeRowMajor4x4 = [](const float src[16], float dst[16]) noexcept {
        for (int r = 0; r < 4; ++r)
        {
            for (int c = 0; c < 4; ++c)
            {
                dst[r * 4 + c] = src[c * 4 + r];
            }
        }
    };

    // Firedodo exports column-vector (M * v) matrices; Streamline 2.14.16 expects row-vector (v * M).
    float rowMajorCurrProj[16] = {};
    float rowMajorClipToPrevClip[16] = {};
    transposeRowMajor4x4(fgIn.currProj, rowMajorCurrProj);
    transposeRowMajor4x4(fgIn.clipToPrevClip, rowMajorClipToPrevClip);

    float invProj[16] = {};
    float prevToCurrClip[16] = {};
    const float identity4x4[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
    invertRowMajor4x4(rowMajorCurrProj, invProj);
    invertRowMajor4x4(rowMajorClipToPrevClip, prevToCurrClip);

    firedodo_sl::Constants& consts = outPlan.consts;
    copyToSlFloat4x4(rowMajorCurrProj, consts.cameraViewToClip);
    copyToSlFloat4x4(invProj, consts.clipToCameraView);
    copyToSlFloat4x4(identity4x4, consts.clipToLensClip);
    copyToSlFloat4x4(rowMajorClipToPrevClip, consts.clipToPrevClip);
    copyToSlFloat4x4(prevToCurrClip, consts.prevClipToClip);
    consts.jitterOffset = { fgIn.jitterOffsetPxX, fgIn.jitterOffsetPxY };
    const float effMvScaleX = (std::fabs(fgIn.motionVecScaleToUvX) > 1e-8f)
        ? fgIn.motionVecScaleToUvX
        : (-1.0f / static_cast<float>(effectiveRenderW));
    const float effMvScaleY = (std::fabs(fgIn.motionVecScaleToUvY) > 1e-8f)
        ? fgIn.motionVecScaleToUvY
        : (-1.0f / static_cast<float>(effectiveRenderH));
    consts.mvecScale = { effMvScaleX, effMvScaleY };
    consts.cameraPinholeOffset = { 0.0f, 0.0f };
    consts.cameraPos = { fgIn.cameraPosWorld[0], fgIn.cameraPosWorld[1], fgIn.cameraPosWorld[2] };
    consts.cameraUp = { fgIn.cameraUp[0], fgIn.cameraUp[1], fgIn.cameraUp[2] };
    consts.cameraRight = { fgIn.cameraRight[0], fgIn.cameraRight[1], fgIn.cameraRight[2] };
    consts.cameraFwd = { fgIn.cameraFwd[0], fgIn.cameraFwd[1], fgIn.cameraFwd[2] };
    consts.cameraNear = (fgIn.nearZ > 1e-4f) ? fgIn.nearZ : 0.1f;
    consts.cameraFar = (fgIn.farZ > consts.cameraNear) ? fgIn.farZ : 1024.0f;
    consts.cameraFOV = (fgIn.fovYRadians > 1e-3f) ? fgIn.fovYRadians : 1.04719755f;
    consts.cameraAspectRatio = (fgIn.aspectRatio > 1e-3f)
        ? fgIn.aspectRatio
        : (static_cast<float>(fgIn.width) / static_cast<float>(fgIn.height));
    consts.depthInverted = fgIn.reverseZ ? firedodo_sl::Boolean::eTrue : firedodo_sl::Boolean::eFalse;
    consts.cameraMotionIncluded = firedodo_sl::Boolean::eTrue;
    consts.motionVectors3D = firedodo_sl::Boolean::eFalse;
    consts.reset = fgIn.cameraCutReset ? firedodo_sl::Boolean::eTrue : firedodo_sl::Boolean::eFalse;
    consts.orthographicProjection = firedodo_sl::Boolean::eFalse;
    consts.motionVectorsDilated = firedodo_sl::Boolean::eFalse;
    consts.motionVectorsJittered = firedodo_sl::Boolean::eFalse;

    const uint32_t hudlessFmt = fgIn.hudlessFormat
        ? fgIn.hudlessFormat
        : static_cast<uint32_t>(swapChainFormat ? swapChainFormat : DXGI_FORMAT_R8G8B8A8_UNORM);

    auto buildSlTex2d = [inspectResourceDesc](
        ID3D12Resource* res,
        uint32_t stateBits,
        uint32_t fallbackW,
        uint32_t fallbackH,
        uint32_t fallbackFmt) noexcept
    {
        firedodo_sl::Resource slRes(firedodo_sl::ResourceType::eTex2d, res, stateBits);
        if (inspectResourceDesc && reinterpret_cast<std::uintptr_t>(res) >= 0x10000u)
        {
            const D3D12_RESOURCE_DESC d = res->GetDesc();
            slRes.width = static_cast<uint32_t>(d.Width);
            slRes.height = d.Height;
            slRes.nativeFormat = static_cast<uint32_t>(d.Format);
            slRes.mipLevels = d.MipLevels;
            slRes.arrayLayers = d.DepthOrArraySize;
        }
        else
        {
            slRes.width = fallbackW;
            slRes.height = fallbackH;
            slRes.nativeFormat = fallbackFmt;
        }
        return slRes;
    };

    outPlan.resHudless = buildSlTex2d(
        fgIn.hudlessColorResource, fgIn.hudlessColorState, fgIn.width, fgIn.height, hudlessFmt);
    outPlan.resUi = buildSlTex2d(
        fgIn.uiColorAndAlphaResource, fgIn.uiColorAndAlphaState, fgIn.width, fgIn.height, DXGI_FORMAT_R8G8B8A8_UNORM);
    outPlan.resDepth = buildSlTex2d(
        fgIn.depthResource, fgIn.depthState, effectiveRenderW, effectiveRenderH, DXGI_FORMAT_R32_TYPELESS);
    outPlan.resMvec = buildSlTex2d(
        fgIn.motionVectorsResource, fgIn.motionVectorsState, effectiveRenderW, effectiveRenderH, DXGI_FORMAT_R16G16_FLOAT);
    outPlan.resNormRough = buildSlTex2d(
        fgIn.normalRoughnessResource, fgIn.normalRoughnessState, effectiveRenderW, effectiveRenderH, DXGI_FORMAT_R10G10B10A2_UNORM);

    outPlan.tagHudless = firedodo_sl::ResourceTag(
        &outPlan.resHudless, firedodo_sl::kBufferTypeHUDLessColor, firedodo_sl::ResourceLifecycle::eValidUntilPresent, &outPlan.fullExtent);
    outPlan.tagUi = firedodo_sl::ResourceTag(
        &outPlan.resUi, firedodo_sl::kBufferTypeUIColorAndAlpha, firedodo_sl::ResourceLifecycle::eValidUntilPresent, &outPlan.fullExtent);
    outPlan.tagDepth = firedodo_sl::ResourceTag(
        &outPlan.resDepth, firedodo_sl::kBufferTypeDepth, firedodo_sl::ResourceLifecycle::eValidUntilPresent, &outPlan.renderExtent);
    outPlan.tagMvec = firedodo_sl::ResourceTag(
        &outPlan.resMvec, firedodo_sl::kBufferTypeMotionVectors, firedodo_sl::ResourceLifecycle::eValidUntilPresent, &outPlan.renderExtent);
    outPlan.tagNormRough = firedodo_sl::ResourceTag(
        &outPlan.resNormRough, firedodo_sl::kBufferTypeNormalRoughness, firedodo_sl::ResourceLifecycle::eValidUntilPresent, &outPlan.renderExtent);

    uint32_t tagCount = 0u;
    outPlan.submittedTags[tagCount++] = outPlan.tagHudless;
    outPlan.submittedTags[tagCount++] = outPlan.tagDepth;
    outPlan.submittedTags[tagCount++] = outPlan.tagMvec;
    if (fgIn.uiColorAndAlphaResource)
    {
        outPlan.submittedTags[tagCount++] = outPlan.tagUi;
    }
    if (fgIn.normalRoughnessResource)
    {
        outPlan.submittedTags[tagCount++] = outPlan.tagNormRough;
    }
    outPlan.submittedTagCount = tagCount;

    firedodo_sl::DLSSGOptions& opts = outPlan.opts;
    opts.mode = firedodo_sl::DLSSGMode::eOn;
    opts.numFramesToGenerate = 1u;
    opts.flags = static_cast<firedodo_sl::DLSSGFlags>(
        static_cast<uint32_t>(firedodo_sl::DLSSGFlags::eRetainResourcesWhenOff) |
        static_cast<uint32_t>(firedodo_sl::DLSSGFlags::eEnableFullscreenMenuDetection));
    opts.numBackBuffers = 3u;
    opts.mvecDepthWidth = effectiveRenderW;
    opts.mvecDepthHeight = effectiveRenderH;
    opts.colorWidth = fgIn.width;
    opts.colorHeight = fgIn.height;
    opts.colorBufferFormat = static_cast<uint32_t>(swapChainFormat ? swapChainFormat : hudlessFmt);
    opts.mvecBufferFormat = outPlan.resMvec.nativeFormat;
    opts.depthBufferFormat = outPlan.resDepth.nativeFormat;
    opts.hudLessBufferFormat = outPlan.resHudless.nativeFormat;
    opts.uiBufferFormat = fgIn.uiColorAndAlphaResource ? outPlan.resUi.nativeFormat : 0u;
    return true;
}

bool configureStreamlineFrameGenBeforePresent(
    bool fgRequested,
    uint32_t frameIdx,
    int swapChainFormat,
    U64 appPresentCount,
    U64& ioGeneratedFramesCount) noexcept
{
    auto& sl = firedodo_sl::sRuntime;
    if (!sl.initialized || !sl.interposerHooksActive || !sl.dlssGSupported || !sl.slDLSSGSetOptions)
    {
        return false;
    }
    if (!fgRequested)
    {
        sSlDlssGSessionFailed = false;
        disableStreamlineFrameGenMode();
        return false;
    }

    FiredodoFrameGenInputsV2 fgIn{};
    if (!firedodoQueryDirectNativeFrameGenInputsV2(&fgIn) ||
        !fgIn.hudlessColorResource ||
        !fgIn.depthResource ||
        !fgIn.motionVectorsResource ||
        fgIn.width == 0u ||
        fgIn.height == 0u)
    {
        disableStreamlineFrameGenMode();
        return false;
    }

    StreamlineFrameGenBuiltPlan plan{};
    if (!buildStreamlineFrameGenPlan(fgIn, swapChainFormat, true, plan))
    {
        disableStreamlineFrameGenMode();
        return false;
    }

    return firedodo_native::submitFrameGen<firedodo_sl::DLSSGState>(
        sl, firedodo_sl::ViewportHandle(0u), plan, frameIdx, appPresentCount,
        sFrameGenPresentMeasurements, ioGeneratedFramesCount, sSlDlssGSessionFailed);
}
} // namespace firedodo_d3d12_rtx

using namespace firedodo_d3d12_rtx;

bool firedodoIsNativeD3D12StreamlineFrameGenActive() noexcept
{
    if (LLStartUp::getStartupState() < STATE_STARTED ||
        gCubeSnapshot || gSnapshot || LLPipeline::sReflectionRender ||
        LLPipeline::sShadowRender || LLPipeline::sImpostorRender ||
        sSlDlssGSessionFailed)
    {
        return false;
    }
    const FiredodoRenderBridge* bridge = FiredodoRenderBridge::getExistingInstance();
    if (!bridge || !bridge->isD3D12SwapChainActive() || !bridge->isFrameGenEnabled())
    {
        return false;
    }
    const auto& sl = firedodo_sl::sRuntime;
    return sl.initialized &&
           sl.interposerHooksActive &&
           sl.dlssGSupported &&
           sl.slDLSSGSetOptions != nullptr &&
           (sl.slSetTagForFrame != nullptr || sl.slSetTag != nullptr);
}

bool FiredodoRenderBridge::initFrameGeneration()
{
    if (!mIsNvidia || !mFrameGenSupported)
    {
        return false;
    }

    if (!mD3D12Initialized)
    {
        if (!initD3D12())
        {
            return false;
        }
    }

    if (firedodo_streamline::isLiveFrameGenSupported())
    {
        LL_INFOS_ONCE("Firedodo") << "DLSS 3 Frame Generation ready via NVIDIA Streamline 2.14.16." << LL_ENDL;
        return true;
    }

    if (firedodo_sl::sRuntime.initialized &&
        firedodo_sl::sRuntime.interposerHooksActive &&
        firedodo_sl::sRuntime.dlssGSupported &&
        firedodo_sl::sRuntime.slDLSSGSetOptions != nullptr)
    {
        LL_INFOS_ONCE("Firedodo") << "DLSS 3 Frame Generation ready via NVIDIA Streamline v2 (sl.dlss_g)." << LL_ENDL;
        return true;
    }

    return false;
}

void FiredodoRenderBridge::shutdownFrameGeneration()
{
    ScopedForceBridgeSyncDrain forceSyncDrain;
    firedodo_streamline::disableLiveFrameGen(true);
    sSlDlssGSessionFailed = false;
    sLiveFrameGenInitDone = false;
    disableStreamlineFrameGenMode();
    releaseFrameGenResources();

#if FIREDODO_HAS_NVIDIA_NGX_SDK
    if (mFrameGenParameters && nvsdk_ngx_d3d12_destroyparameters)
    {
        nvsdk_ngx_d3d12_destroyparameters(mFrameGenParameters);
        mFrameGenParameters = nullptr;
    }
#else
    mFrameGenParameters = nullptr;
#endif
}

bool FiredodoRenderBridge::allocateFrameGenResources(U32 w, U32 h)
{
    (void)w;
    (void)h;
    return false;
}

void FiredodoRenderBridge::releaseFrameGenResources()
{
    if (mFrameGenFeature || mFrameGenOutputD3D12 || mHUDLessSharedD3D12)
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "framegen-resource-release"))
        {
            return;
        }
    }

    if (mFrameGenFeature && nvsdk_ngx_d3d12_releasefeature)
    {
        safe_ngx_d3d12_release_feature(nvsdk_ngx_d3d12_releasefeature, mFrameGenFeature);
        mFrameGenFeature = nullptr;
    }

    if (mFrameGenOutputD3D12)
    {
        reinterpret_cast<ID3D12Resource*>(mFrameGenOutputD3D12)->Release();
        mFrameGenOutputD3D12 = nullptr;
    }

    destroySharedD3D12GLTexture(mHUDLessSharedD3D12, mHUDLessGL, mHUDLessGLHandle);

    mFrameGenWidth = 0;
    mFrameGenHeight = 0;
}

void FiredodoRenderBridge::captureHUDLessScene()
{
}

bool FiredodoRenderBridge::processFrameGeneration()
{
    const bool worldStarted = tActiveBridgeRenderPacket
        ? tActiveBridgeRenderPacket->camera.worldStarted
        : (LLStartUp::getStartupState() >= STATE_STARTED);
    if (!worldStarted)
    {
        return false;
    }
    const bool snapshotPass = tActiveBridgeRenderPacket
        ? (tActiveBridgeRenderPacket->camera.cubeSnapshot ||
           tActiveBridgeRenderPacket->camera.snapshot ||
           tActiveBridgeRenderPacket->camera.reflectionRender ||
           tActiveBridgeRenderPacket->camera.shadowRender ||
           tActiveBridgeRenderPacket->camera.impostorRender)
        : (gCubeSnapshot || gSnapshot || LLPipeline::sReflectionRender ||
           LLPipeline::sShadowRender || LLPipeline::sImpostorRender);
    if (snapshotPass)
    {
        return false;
    }
    const bool fgEnabled = tActiveBridgeRenderPacket
        ? tActiveBridgeRenderPacket->camera.runNativeFrameGen
        : isFrameGenEnabled();
    const bool hasWindow = tActiveBridgeRenderPacket
        ? (tActiveBridgeRenderPacket->camera.hwnd != nullptr)
        : (gViewerWindow != nullptr);
    if (!mInitialized || !fgEnabled || !mD3D12SwapChainActive || !hasWindow)
    {
        firedodo_streamline::disableLiveFrameGen(false);
        sSlDlssGSessionFailed = false;
        disableStreamlineFrameGenMode();
        return false;
    }

    if (firedodo_streamline::isLiveFrameGenSupported())
    {
        if (mReflexMode <= 0)
        {
            // R78 (B15): Activate Reflex for Frame Gen without permanently overwriting RenderNVIDIAReflex.
            setReflexMode(1, false);
        }
        return true;
    }

    if (firedodo_sl::sRuntime.initialized &&
        firedodo_sl::sRuntime.interposerHooksActive &&
        firedodo_sl::sRuntime.dlssGSupported &&
        firedodo_sl::sRuntime.slDLSSGSetOptions != nullptr)
    {
        if (mReflexMode <= 0)
        {
            setReflexMode(1, false);
        }
        return configureStreamlineFrameGenBeforePresent(
            true,
            static_cast<uint32_t>(mD3D12FrameCount),
            mSwapChainFormat,
            mD3D12PresentCount,
            mGeneratedFramesCount);
    }

    disableStreamlineFrameGenMode();
    return false;
}

namespace
{
struct NativeDlssInternalRequest
{
    enum class Op : uint8_t
    {
        Prepare = 0u,
        RecordEvaluateHdr = 1u
    };

    Op op = Op::Prepare;

    // Prepare inputs & outputs
    std::uint32_t outputWidth = 0u;
    std::uint32_t outputHeight = 0u;
    std::uint32_t* outRenderWidth = nullptr;
    std::uint32_t* outRenderHeight = nullptr;
    float* outSharpness = nullptr;
    bool* outResetHistory = nullptr;
    bool hasEngineExposureTexture = false;

    // RecordEvaluateHdr inputs
    ID3D12GraphicsCommandList* cmdList = nullptr;
    ID3D12Resource* worldHdrInput = nullptr;
    D3D12_RESOURCE_STATES worldHdrInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* worldHdrOutput = nullptr;
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore = D3D12_RESOURCE_STATE_COMMON;
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* depthInput = nullptr;
    D3D12_RESOURCE_STATES depthInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* velocityInput = nullptr;
    D3D12_RESOURCE_STATES velocityInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* normalRoughnessInput = nullptr;
    D3D12_RESOURCE_STATES normalRoughnessInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* reactiveMaskInput = nullptr;
    D3D12_RESOURCE_STATES reactiveMaskInputState = D3D12_RESOURCE_STATE_COMMON;
    ID3D12Resource* exposureInput = nullptr;
    D3D12_RESOURCE_STATES exposureInputState = D3D12_RESOURCE_STATE_COMMON;
    float exposureScale = 1.0f;
    std::uint32_t renderWidth = 0u;
    std::uint32_t renderHeight = 0u;
    float mvScaleX = 1.0f;
    float mvScaleY = 1.0f;
    float jitterOffsetPxX = 0.0f;
    float jitterOffsetPxY = 0.0f;
    float sharpness = 0.0f;
    bool resetHistory = false;
};

thread_local NativeDlssInternalRequest* tNativeDlssReq = nullptr;
int sLastCreatedDlssFeatureFlags = 0;
U32 sLastCreatedDlssRenderPreset = UINT32_MAX;
F32 sCachedDlssOptimalSharpness = 0.0f;

struct NativeCutoverDlssOwnerState
{
    void* lastEvaluatedFeature = nullptr;
    EFiredodoDLSSMode optimalMode = EFiredodoDLSSMode::Disabled;
    std::uint32_t optimalOutputWidth = 0u;
    std::uint32_t optimalOutputHeight = 0u;
    std::uint32_t optimalRenderWidth = 0u;
    std::uint32_t optimalRenderHeight = 0u;
    bool optimalValid = false;
    bool resetPending = true;
};
NativeCutoverDlssOwnerState sNativeCutoverDlssOwner{};

struct ScopedNativeDlssRequest
{
    NativeDlssInternalRequest* prev = nullptr;
    explicit ScopedNativeDlssRequest(NativeDlssInternalRequest* req) noexcept
        : prev(tNativeDlssReq)
    {
        tNativeDlssReq = req;
    }
    ~ScopedNativeDlssRequest() noexcept
    {
        tNativeDlssReq = prev;
    }
};

U32 queryConfiguredDlssRenderPreset() noexcept
{
    if (gSavedSettings.controlExists("RenderDLSSRenderPreset"))
    {
        return gSavedSettings.getU32("RenderDLSSRenderPreset");
    }
    return 0u;
}

#if FIREDODO_HAS_NVIDIA_NGX_SDK
void applyDlssRenderPresetHints(NVSDK_NGX_Parameter* params, U32 presetSetting) noexcept
{
    if (!params)
    {
        return;
    }
    // R83 (C14 / Sec 4 #14): Explicit DLSS 4 Transformer preset selection (K/M/L) or explicit user override.
    // 0 = Auto (K for DLAA/UltraQuality/Quality/Balanced, M for Performance, L for UltraPerformance).
    // 10 = J, 11 = K, 12 = L, 13 = M.
    auto resolvePreset = [presetSetting](NVSDK_NGX_DLSS_Hint_Render_Preset autoPreset) noexcept -> unsigned int {
        switch (presetSetting)
        {
            case 10u: return static_cast<unsigned int>(NVSDK_NGX_DLSS_Hint_Render_Preset_J);
            case 11u: return static_cast<unsigned int>(NVSDK_NGX_DLSS_Hint_Render_Preset_K);
            case 12u: return static_cast<unsigned int>(NVSDK_NGX_DLSS_Hint_Render_Preset_L);
            case 13u: return static_cast<unsigned int>(NVSDK_NGX_DLSS_Hint_Render_Preset_M);
            default:  return static_cast<unsigned int>(autoPreset);
        }
    };
    params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA,
                resolvePreset(NVSDK_NGX_DLSS_Hint_Render_Preset_K));
    params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraQuality,
                resolvePreset(NVSDK_NGX_DLSS_Hint_Render_Preset_K));
    params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,
                resolvePreset(NVSDK_NGX_DLSS_Hint_Render_Preset_K));
    params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced,
                resolvePreset(NVSDK_NGX_DLSS_Hint_Render_Preset_K));
    params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance,
                resolvePreset(NVSDK_NGX_DLSS_Hint_Render_Preset_M));
    params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance,
                resolvePreset(NVSDK_NGX_DLSS_Hint_Render_Preset_L));
}

int queryNativeDlssCreateFlags(bool useEngineExposure) noexcept
{
    static const bool sReverseZ = []() noexcept {
        const char* value = std::getenv("FIREDODO_D3D12_NATIVE_MAIN_REVERSE_Z");
        return value && std::strcmp(value, "1") == 0;
    }();
    int createFlags =
        static_cast<int>(NVSDK_NGX_DLSS_Feature_Flags_IsHDR) |
        static_cast<int>(NVSDK_NGX_DLSS_Feature_Flags_MVLowRes) |
        firedodo_dlss::viewerFeatureFlags();
    // R83 (C14 / Sec 4 #14): Omit AutoExposure when our engine provides its 1x1 R32_FLOAT ExposureTexture;
    // NGX ignores ExposureTexture if AutoExposure is enabled. Keep AutoExposure only as fallback when absent.
    if (!useEngineExposure)
    {
        createFlags |= static_cast<int>(NVSDK_NGX_DLSS_Feature_Flags_AutoExposure);
    }
    if (sReverseZ)
    {
        createFlags |= static_cast<int>(NVSDK_NGX_DLSS_Feature_Flags_DepthInverted);
    }
    return createFlags;
}
#endif

bool getDLSSOptimalRenderSize(
    void* params,
    EFiredodoDLSSMode mode,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t& outRenderW,
    std::uint32_t& outRenderH,
    F32& outOptSharpness) noexcept
{
    outOptSharpness = 0.0f;
    if (outputWidth < 64u || outputHeight < 64u || mode == EFiredodoDLSSMode::Disabled)
    {
        outRenderW = outputWidth;
        outRenderH = outputHeight;
        return false;
    }

    if (mode == EFiredodoDLSSMode::DLAA)
    {
#if FIREDODO_HAS_NVIDIA_NGX_SDK
        if (params)
        {
            U32 optW = 0u;
            U32 optH = 0u;
            U32 maxW = 0u;
            U32 maxH = 0u;
            U32 minW = 0u;
            U32 minH = 0u;
            F32 ngxSharpness = 0.0f;
            const NVSDK_NGX_Result res = safe_ngx_dlss_get_optimal_settings(
                reinterpret_cast<NVSDK_NGX_Parameter*>(params),
                outputWidth,
                outputHeight,
                NVSDK_NGX_PerfQuality_Value_DLAA,
                &optW,
                &optH,
                &maxW,
                &maxH,
                &minW,
                &minH,
                &ngxSharpness);
            if (NVSDK_NGX_SUCCEED(res) && std::isfinite(ngxSharpness))
            {
                outOptSharpness = ngxSharpness;
            }
        }
#else
        (void)params;
#endif
        outRenderW = outputWidth;
        outRenderH = outputHeight;
        return true;
    }

#if FIREDODO_HAS_NVIDIA_NGX_SDK
    if (params)
    {
        U32 optW = 0u;
        U32 optH = 0u;
        U32 maxW = 0u;
        U32 maxH = 0u;
        U32 minW = 0u;
        U32 minH = 0u;
        F32 ngxSharpness = 0.0f;
        const NVSDK_NGX_Result res = safe_ngx_dlss_get_optimal_settings(
            reinterpret_cast<NVSDK_NGX_Parameter*>(params),
            outputWidth,
            outputHeight,
            getNGXDLSSPerfQuality(mode),
            &optW,
            &optH,
            &maxW,
            &maxH,
            &minW,
            &minH,
            &ngxSharpness);
        if (NVSDK_NGX_SUCCEED(res) && optW >= 64u && optH >= 64u &&
            optW <= outputWidth && optH <= outputHeight)
        {
            optW = std::min(outputWidth, std::max(64u, optW & ~1u));
            optH = std::min(outputHeight, std::max(64u, optH & ~1u));
            outRenderW = optW;
            outRenderH = optH;
            outOptSharpness = std::isfinite(ngxSharpness) ? ngxSharpness : 0.0f;
            return true;
        }
    }
#endif

    std::uint32_t fallbackW = outputWidth;
    std::uint32_t fallbackH = outputHeight;
    firedodo_bridge::dlssRenderSize(
        static_cast<firedodo_bridge::DLSSMode>(mode),
        outputWidth,
        outputHeight,
        fallbackW,
        fallbackH);
    outRenderW = std::min(outputWidth, std::max(64u, fallbackW & ~1u));
    outRenderH = std::min(outputHeight, std::max(64u, fallbackH & ~1u));
    return true;
}
} // namespace

bool firedodoValidateStreamlineTaggingForTest(
    const FiredodoFrameGenInputsV2& inputs,
    int swapChainFormat,
    std::uint32_t* outHudlessExtentW,
    std::uint32_t* outHudlessExtentH,
    std::uint32_t* outUiExtentW,
    std::uint32_t* outUiExtentH,
    std::uint32_t* outDepthExtentW,
    std::uint32_t* outDepthExtentH,
    std::uint32_t* outMvecExtentW,
    std::uint32_t* outMvecExtentH,
    std::uint32_t* outNormRoughExtentW,
    std::uint32_t* outNormRoughExtentH,
    std::uint32_t* outHudlessState,
    std::uint32_t* outUiState,
    std::uint32_t* outDepthState,
    std::uint32_t* outMvecState,
    std::uint32_t* outNormRoughState,
    std::uint32_t* outMvecDepthWidth,
    std::uint32_t* outMvecDepthHeight,
    std::uint32_t* outColorWidth,
    std::uint32_t* outColorHeight,
    std::uint32_t* outSubmittedTagCount) noexcept
{
    StreamlineFrameGenBuiltPlan plan{};
    if (!buildStreamlineFrameGenPlan(inputs, swapChainFormat, true, plan))
    {
        return false;
    }

    if (outHudlessExtentW) *outHudlessExtentW = plan.tagHudless.extent.width;
    if (outHudlessExtentH) *outHudlessExtentH = plan.tagHudless.extent.height;
    if (outUiExtentW) *outUiExtentW = plan.tagUi.extent.width;
    if (outUiExtentH) *outUiExtentH = plan.tagUi.extent.height;
    if (outDepthExtentW) *outDepthExtentW = plan.tagDepth.extent.width;
    if (outDepthExtentH) *outDepthExtentH = plan.tagDepth.extent.height;
    if (outMvecExtentW) *outMvecExtentW = plan.tagMvec.extent.width;
    if (outMvecExtentH) *outMvecExtentH = plan.tagMvec.extent.height;
    if (outNormRoughExtentW) *outNormRoughExtentW = plan.tagNormRough.extent.width;
    if (outNormRoughExtentH) *outNormRoughExtentH = plan.tagNormRough.extent.height;

    if (outHudlessState) *outHudlessState = plan.resHudless.state;
    if (outUiState) *outUiState = plan.resUi.state;
    if (outDepthState) *outDepthState = plan.resDepth.state;
    if (outMvecState) *outMvecState = plan.resMvec.state;
    if (outNormRoughState) *outNormRoughState = plan.resNormRough.state;

    if (outMvecDepthWidth) *outMvecDepthWidth = plan.opts.mvecDepthWidth;
    if (outMvecDepthHeight) *outMvecDepthHeight = plan.opts.mvecDepthHeight;
    if (outColorWidth) *outColorWidth = plan.opts.colorWidth;
    if (outColorHeight) *outColorHeight = plan.opts.colorHeight;
    if (outSubmittedTagCount) *outSubmittedTagCount = plan.submittedTagCount;

    const std::uint32_t expectedRenderW = (inputs.renderWidth > 0u) ? inputs.renderWidth : inputs.width;
    const std::uint32_t expectedRenderH = (inputs.renderHeight > 0u) ? inputs.renderHeight : inputs.height;

    if (plan.tagHudless.extent.top != 0u || plan.tagHudless.extent.left != 0u ||
        plan.tagHudless.extent.width != inputs.width || plan.tagHudless.extent.height != inputs.height)
    {
        return false;
    }
    if (plan.tagUi.extent.top != 0u || plan.tagUi.extent.left != 0u ||
        plan.tagUi.extent.width != inputs.width || plan.tagUi.extent.height != inputs.height)
    {
        return false;
    }
    if (plan.tagDepth.extent.top != 0u || plan.tagDepth.extent.left != 0u ||
        plan.tagDepth.extent.width != expectedRenderW || plan.tagDepth.extent.height != expectedRenderH)
    {
        return false;
    }
    if (plan.tagMvec.extent.top != 0u || plan.tagMvec.extent.left != 0u ||
        plan.tagMvec.extent.width != expectedRenderW || plan.tagMvec.extent.height != expectedRenderH)
    {
        return false;
    }
    if (plan.tagNormRough.extent.top != 0u || plan.tagNormRough.extent.left != 0u ||
        plan.tagNormRough.extent.width != expectedRenderW || plan.tagNormRough.extent.height != expectedRenderH)
    {
        return false;
    }

    if (plan.resHudless.state != inputs.hudlessColorState ||
        plan.resUi.state != inputs.uiColorAndAlphaState ||
        plan.resDepth.state != inputs.depthState ||
        plan.resMvec.state != inputs.motionVectorsState ||
        plan.resNormRough.state != inputs.normalRoughnessState)
    {
        return false;
    }

    if (plan.opts.mvecDepthWidth != expectedRenderW ||
        plan.opts.mvecDepthHeight != expectedRenderH ||
        plan.opts.colorWidth != inputs.width ||
        plan.opts.colorHeight != inputs.height)
    {
        return false;
    }

    for (std::uint32_t i = 0u; i < plan.submittedTagCount; ++i)
    {
        const firedodo_sl::ResourceTag& t = plan.submittedTags[i];
        if (!t.resource || t.extent.width > t.resource->width || t.extent.height > t.resource->height)
        {
            return false;
        }
    }

    return true;
}

bool firedodoValidateStreamlineTaggingForTest(
    const FiredodoFrameGenInputsV2& inputs,
    std::uint32_t outTagWidths[5],
    std::uint32_t outTagHeights[5],
    std::uint32_t outResourceStates[5],
    std::uint32_t outDlssGDims[4],
    std::uint32_t* outSubmittedTagCount) noexcept
{
    std::uint32_t tw[5] = {};
    std::uint32_t th[5] = {};
    std::uint32_t st[5] = {};
    std::uint32_t dm[4] = {};
    const bool ok = firedodoValidateStreamlineTaggingForTest(
        inputs,
        static_cast<int>(inputs.hudlessFormat ? inputs.hudlessFormat : DXGI_FORMAT_R8G8B8A8_UNORM),
        &tw[0], &th[0],
        &tw[1], &th[1],
        &tw[2], &th[2],
        &tw[3], &th[3],
        &tw[4], &th[4],
        &st[0], &st[1], &st[2], &st[3], &st[4],
        &dm[0], &dm[1], &dm[2], &dm[3],
        outSubmittedTagCount);
    if (outTagWidths)
    {
        std::memcpy(outTagWidths, tw, sizeof(tw));
    }
    if (outTagHeights)
    {
        std::memcpy(outTagHeights, th, sizeof(th));
    }
    if (outResourceStates)
    {
        std::memcpy(outResourceStates, st, sizeof(st));
    }
    if (outDlssGDims)
    {
        std::memcpy(outDlssGDims, dm, sizeof(dm));
    }
    return ok;
}

bool firedodoQueryDlssModeConfigForTest(
    std::uint32_t dlssMode,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    int* outNgxPerfQuality,
    bool* outIsDlaaNative1To1) noexcept
{
    if (dlssMode > static_cast<std::uint32_t>(EFiredodoDLSSMode::DLAA))
    {
        return false;
    }
    const EFiredodoDLSSMode mode = static_cast<EFiredodoDLSSMode>(dlssMode);
    std::uint32_t renderW = outputWidth;
    std::uint32_t renderH = outputHeight;
    F32 optSharpness = 0.0f;
    const bool active = getDLSSOptimalRenderSize(
        nullptr, mode, outputWidth, outputHeight, renderW, renderH, optSharpness);
    const int perfQuality =
#if FIREDODO_HAS_NVIDIA_NGX_SDK
        static_cast<int>(getNGXDLSSPerfQuality(mode));
#else
        firedodo_bridge::ngxPerfQualityValue(static_cast<firedodo_bridge::DLSSMode>(mode));
#endif
    if (outRenderWidth) *outRenderWidth = renderW;
    if (outRenderHeight) *outRenderHeight = renderH;
    if (outNgxPerfQuality) *outNgxPerfQuality = perfQuality;
    if (outIsDlaaNative1To1)
    {
        *outIsDlaaNative1To1 = active &&
            mode == EFiredodoDLSSMode::DLAA &&
#if FIREDODO_HAS_NVIDIA_NGX_SDK
            perfQuality == static_cast<int>(NVSDK_NGX_PerfQuality_Value_DLAA) &&
#else
            perfQuality == firedodo_bridge::ngxPerfQualityValue(firedodo_bridge::DLSSMode::DLAA) &&
#endif
            renderW == outputWidth &&
            renderH == outputHeight;
    }
    return active;
}

bool firedodoPrepareNativeD3D12DlssFrame(
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    float* outSharpness,
    bool* outResetHistory,
    bool hasEngineExposureTexture) noexcept
{
    if (outRenderWidth)
    {
        *outRenderWidth = outputWidth;
    }
    if (outRenderHeight)
    {
        *outRenderHeight = outputHeight;
    }
    if (outSharpness)
    {
        *outSharpness = 0.0f;
    }
    if (outResetHistory)
    {
        *outResetHistory = false;
    }

    FiredodoRenderBridge* bridge = FiredodoRenderBridge::getExistingInstance();
    if (!bridge)
    {
        return false;
    }

    NativeDlssInternalRequest req{};
    req.op = NativeDlssInternalRequest::Op::Prepare;
    req.outputWidth = outputWidth;
    req.outputHeight = outputHeight;
    req.outRenderWidth = outRenderWidth;
    req.outRenderHeight = outRenderHeight;
    req.outSharpness = outSharpness;
    req.outResetHistory = outResetHistory;
    req.hasEngineExposureTexture = hasEngineExposureTexture;

    ScopedNativeDlssRequest guard(&req);
    Firedodo3DGuidancePack unusedPack{};
    return bridge->evaluateDLSS(unusedPack);
}

bool firedodoRecordNativeD3D12DlssEvaluateHdr(
    ID3D12GraphicsCommandList* cmdList,
    ID3D12Resource* worldHdrInput,
    D3D12_RESOURCE_STATES worldHdrInputState,
    ID3D12Resource* worldHdrOutput,
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore,
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter,
    ID3D12Resource* depthInput,
    D3D12_RESOURCE_STATES depthInputState,
    ID3D12Resource* velocityInput,
    D3D12_RESOURCE_STATES velocityInputState,
    ID3D12Resource* normalRoughnessInput,
    D3D12_RESOURCE_STATES normalRoughnessInputState,
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    float mvScaleX,
    float mvScaleY,
    float jitterOffsetPxX,
    float jitterOffsetPxY,
    float sharpness,
    bool resetHistory,
    ID3D12Resource* reactiveMaskInput,
    D3D12_RESOURCE_STATES reactiveMaskInputState,
    ID3D12Resource* exposureInput,
    D3D12_RESOURCE_STATES exposureInputState,
    float exposureScale) noexcept
{
    FiredodoRenderBridge* bridge = FiredodoRenderBridge::getExistingInstance();
    if (!bridge)
    {
        return false;
    }

    NativeDlssInternalRequest req{};
    req.op = NativeDlssInternalRequest::Op::RecordEvaluateHdr;
    req.cmdList = cmdList;
    req.worldHdrInput = worldHdrInput;
    req.worldHdrInputState = worldHdrInputState;
    req.worldHdrOutput = worldHdrOutput;
    req.worldHdrOutputStateBefore = worldHdrOutputStateBefore;
    req.worldHdrOutputStateAfter = worldHdrOutputStateAfter;
    req.depthInput = depthInput;
    req.depthInputState = depthInputState;
    req.velocityInput = velocityInput;
    req.velocityInputState = velocityInputState;
    req.normalRoughnessInput = normalRoughnessInput;
    req.normalRoughnessInputState = normalRoughnessInputState;
    req.reactiveMaskInput = reactiveMaskInput;
    req.reactiveMaskInputState = reactiveMaskInputState;
    req.exposureInput = exposureInput;
    req.exposureInputState = exposureInputState;
    req.exposureScale = exposureScale;
    req.renderWidth = renderWidth;
    req.renderHeight = renderHeight;
    req.outputWidth = outputWidth;
    req.outputHeight = outputHeight;
    req.mvScaleX = mvScaleX;
    req.mvScaleY = mvScaleY;
    req.jitterOffsetPxX = jitterOffsetPxX;
    req.jitterOffsetPxY = jitterOffsetPxY;
    req.sharpness = sharpness;
    req.resetHistory = resetHistory;

    ScopedNativeDlssRequest guard(&req);
    Firedodo3DGuidancePack unusedPack{};
    return bridge->evaluateDLSS(unusedPack);
}

bool firedodoRecordNativeD3D12DlssEvaluateHdr(
    ID3D12GraphicsCommandList* cmdList,
    ID3D12Resource* worldHdrInput,
    D3D12_RESOURCE_STATES worldHdrInputState,
    ID3D12Resource* worldHdrOutput,
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore,
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter,
    ID3D12Resource* depthInput,
    D3D12_RESOURCE_STATES depthInputState,
    ID3D12Resource* velocityInput,
    D3D12_RESOURCE_STATES velocityInputState,
    ID3D12Resource* normalRoughnessInput,
    D3D12_RESOURCE_STATES normalRoughnessInputState,
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    float mvScaleX,
    float mvScaleY,
    float jitterOffsetPxX,
    float jitterOffsetPxY,
    float sharpness,
    bool resetHistory) noexcept
{
    return firedodoRecordNativeD3D12DlssEvaluateHdr(
        cmdList,
        worldHdrInput,
        worldHdrInputState,
        worldHdrOutput,
        worldHdrOutputStateBefore,
        worldHdrOutputStateAfter,
        depthInput,
        depthInputState,
        velocityInput,
        velocityInputState,
        normalRoughnessInput,
        normalRoughnessInputState,
        renderWidth,
        renderHeight,
        outputWidth,
        outputHeight,
        mvScaleX,
        mvScaleY,
        jitterOffsetPxX,
        jitterOffsetPxY,
        sharpness,
        resetHistory,
        nullptr,
        D3D12_RESOURCE_STATE_COMMON,
        nullptr,
        D3D12_RESOURCE_STATE_COMMON,
        1.0f);
}

bool FiredodoRenderBridge::evaluateDLSS(const Firedodo3DGuidancePack& pack)
{
    (void)pack;
#if !FIREDODO_HAS_NVIDIA_NGX_SDK
    mPublicDLSSActive = false;
    sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(0u, std::memory_order_relaxed);
    return false;
#else
    NativeDlssInternalRequest* const req = tNativeDlssReq;
    if (!req)
    {
        mPublicDLSSActive = false;
        sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(0u, std::memory_order_relaxed);
        return false;
    }

    const bool dxrActiveThisFrame =
        mDXRActive &&
        isDXREnabled() &&
        mD3D12Device5 != nullptr &&
        mD3D12CommandList4 != nullptr;

    if (req->op == NativeDlssInternalRequest::Op::Prepare)
    {
        auto disableDlssForFrame = [this]() noexcept -> bool {
            if (mPublicDLSSActive)
            {
                sNativeCutoverDlssOwner.resetPending = true;
                mDLSSResetPending = true;
            }
            mPublicDLSSActive = false;
            sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(0u, std::memory_order_relaxed);
            return false;
        };

        if (tActiveBridgeRenderPacket == nullptr)
        {
            const EFiredodoDLSSMode configuredMode = getDLSSMode();
            if (mDLSSMode != configuredMode)
            {
                mDLSSMode = configuredMode;
            }
        }
        if (sNativeCutoverDlssOwner.optimalValid &&
            sNativeCutoverDlssOwner.optimalMode != mDLSSMode)
        {
            sNativeCutoverDlssOwner.optimalValid = false;
            sNativeCutoverDlssOwner.resetPending = true;
        }

        bool fsaaAllowsDlss = true;
        if (tActiveBridgeRenderPacket != nullptr)
        {
            fsaaAllowsDlss = (tActiveBridgeRenderPacket->settings.renderFsaaType == 3u);
        }
        else if (gSavedSettings.controlExists("RenderFSAAType"))
        {
            static LLCachedControl<U32> sFsaaType(gSavedSettings, "RenderFSAAType", 3u);
            fsaaAllowsDlss = (sFsaaType() == 3u);
        }
        const bool dlssWorldStarted = (tActiveBridgeRenderPacket != nullptr)
            ? tActiveBridgeRenderPacket->camera.worldStarted
            : (LLStartUp::getStartupState() >= STATE_STARTED);
        const bool dlssSnapshotBlocked = (tActiveBridgeRenderPacket != nullptr)
            ? (tActiveBridgeRenderPacket->camera.cubeSnapshot ||
               tActiveBridgeRenderPacket->camera.snapshot ||
               tActiveBridgeRenderPacket->camera.reflectionRender ||
               tActiveBridgeRenderPacket->camera.shadowRender ||
               tActiveBridgeRenderPacket->camera.impostorRender)
            : (gCubeSnapshot || gSnapshot ||
               LLPipeline::sReflectionRender || LLPipeline::sShadowRender || LLPipeline::sImpostorRender);
        // Experimental RR runs after world post-processing, on reflection scratch.
        // Keep SR available for the main HDR image.
        const bool dlssDisabledByConfig =
            !fsaaAllowsDlss || mDLSSMode == EFiredodoDLSSMode::Disabled;
        if (dlssDisabledByConfig &&
            !dlssSnapshotBlocked &&
            mDLSSFeature != nullptr &&
            mInitialized && mNGXInitialized && mD3D12SwapChainActive &&
            mDLSSSessionFault == DLSSSessionFault::None && !mNGXCleanupFailed &&
            mSharedInteropLifetime.allowsCommands() &&
            nvsdk_ngx_d3d12_releasefeature)
        {
            const U32 oldW = mDLSSWidth;
            const U32 oldH = mDLSSHeight;
            const U32 oldOutW = mDLSSOutputWidth;
            const U32 oldOutH = mDLSSOutputHeight;
            const std::uint64_t estOldDlssBytes =
                static_cast<std::uint64_t>(std::max<U32>(1u, oldOutW)) *
                static_cast<std::uint64_t>(std::max<U32>(1u, oldOutH)) * 16ULL;
            if (retireNgxFeatureFenceDeferredOrDrain(
                    mDLSSFeature,
                    nvsdk_ngx_d3d12_releasefeature,
                    estOldDlssBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount,
                    "native-dlss-sr-disabled",
                    &mNGXCleanupFailed))
            {
                sNativeCutoverDlssOwner.lastEvaluatedFeature = nullptr;
                sNativeCutoverDlssOwner.optimalValid = false;
                sNativeCutoverDlssOwner.resetPending = true;
                mDLSSWidth = 0u;
                mDLSSHeight = 0u;
                mDLSSOutputWidth = 0u;
                mDLSSOutputHeight = 0u;
                mDLSSFeatureMode = EFiredodoDLSSMode::Disabled;
                sLastCreatedDlssFeatureFlags = 0;
                sLastCreatedDlssRenderPreset = 0u;
                (void)refreshNgxDlssVramStatsAtomic(
                    reinterpret_cast<NVSDK_NGX_Parameter*>(mNGXParameters),
                    mDLSSRRFeature != nullptr);
                LL_INFOS("Firedodo") << "Native D3D12 DLSS SR feature retired on disable ("
                                     << oldW << "x" << oldH << " -> " << oldOutW << "x" << oldOutH
                                     << ", estMB=" << (static_cast<double>(estOldDlssBytes) / (1024.0 * 1024.0))
                                     << ")" << LL_ENDL;
            }
        }
        if (req->outputWidth < 64u ||
            req->outputHeight < 64u ||
            !dlssWorldStarted ||
            !mD3D12SwapChainActive ||
            dlssSnapshotBlocked ||
            dlssDisabledByConfig ||
            !mInitialized || !mIsNvidia || !mDLSSSupported ||
            mDLSSSessionFault != DLSSSessionFault::None || mNGXCleanupFailed ||
            !mSharedInteropLifetime.allowsCommands())
        {
            return disableDlssForFrame();
        }

        mDLSSNRActive = false;
        if (!mNGXInitialized)
        {
            initNGX();
        }

        ID3D12Device* dev12 = reinterpret_cast<ID3D12Device*>(mD3D12Device);
        ID3D12CommandQueue* queue = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
        ID3D12GraphicsCommandList* list = reinterpret_cast<ID3D12GraphicsCommandList*>(mD3D12CommandList);
        NVSDK_NGX_Parameter* params = reinterpret_cast<NVSDK_NGX_Parameter*>(mNGXParameters);
        if (!mNGXInitialized || !dev12 || !queue || !list || !params ||
            !nvsdk_ngx_d3d12_createfeature || !nvsdk_ngx_d3d12_evaluatefeature)
        {
            return disableDlssForFrame();
        }

        std::uint32_t renderW = req->outputWidth;
        std::uint32_t renderH = req->outputHeight;
        F32 optSharpness = sCachedDlssOptimalSharpness;
        if (sNativeCutoverDlssOwner.optimalValid &&
            sNativeCutoverDlssOwner.optimalMode == mDLSSMode &&
            sNativeCutoverDlssOwner.optimalOutputWidth == req->outputWidth &&
            sNativeCutoverDlssOwner.optimalOutputHeight == req->outputHeight &&
            sNativeCutoverDlssOwner.optimalRenderWidth >= 64u &&
            sNativeCutoverDlssOwner.optimalRenderHeight >= 64u &&
            sNativeCutoverDlssOwner.optimalRenderWidth <= req->outputWidth &&
            sNativeCutoverDlssOwner.optimalRenderHeight <= req->outputHeight)
        {
            renderW = sNativeCutoverDlssOwner.optimalRenderWidth;
            renderH = sNativeCutoverDlssOwner.optimalRenderHeight;
        }
        else
        {
            if (!getDLSSOptimalRenderSize(
                    params, mDLSSMode, req->outputWidth, req->outputHeight, renderW, renderH, optSharpness))
            {
                return disableDlssForFrame();
            }
            sNativeCutoverDlssOwner.optimalValid = true;
            sNativeCutoverDlssOwner.optimalMode = mDLSSMode;
            sNativeCutoverDlssOwner.optimalOutputWidth = req->outputWidth;
            sNativeCutoverDlssOwner.optimalOutputHeight = req->outputHeight;
            sNativeCutoverDlssOwner.optimalRenderWidth = renderW;
            sNativeCutoverDlssOwner.optimalRenderHeight = renderH;
            sCachedDlssOptimalSharpness = optSharpness;
            sNativeCutoverDlssOwner.resetPending = true;
        }

        mDLSSOptimalSettingsAttempted = true;
        mDLSSOptimalSettingsValid = true;
        mDLSSOptimalMode = mDLSSMode;
        mDLSSOptimalOutputWidth = req->outputWidth;
        mDLSSOptimalOutputHeight = req->outputHeight;
        mDLSSOptimalRenderWidth = renderW;
        mDLSSOptimalRenderHeight = renderH;

        const int createFlags = queryNativeDlssCreateFlags(req->hasEngineExposureTexture);
        const U32 dlssRenderPreset = queryConfiguredDlssRenderPreset();
        const NVSDK_NGX_PerfQuality_Value perfQuality = getNGXDLSSPerfQuality(mDLSSMode);
        if (!mDLSSFeature ||
            mDLSSWidth != renderW ||
            mDLSSHeight != renderH ||
            mDLSSOutputWidth != req->outputWidth ||
            mDLSSOutputHeight != req->outputHeight ||
            mDLSSFeatureMode != mDLSSMode ||
            sLastCreatedDlssFeatureFlags != createFlags ||
            sLastCreatedDlssRenderPreset != dlssRenderPreset)
        {
            if (mDLSSFeature && nvsdk_ngx_d3d12_releasefeature)
            {
                const std::uint64_t estOldDlssBytes =
                    static_cast<std::uint64_t>(mDLSSOutputWidth) *
                    static_cast<std::uint64_t>(mDLSSOutputHeight) * 16ULL;
                if (!retireNgxFeatureFenceDeferredOrDrain(
                        mDLSSFeature,
                        nvsdk_ngx_d3d12_releasefeature,
                        estOldDlssBytes,
                        mD3D12Device, mD3D12Queue,
                        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount,
                        "native-dlss-sr-recreate",
                        &mNGXCleanupFailed))
                {
                    return disableDlssForFrame();
                }
                sNativeCutoverDlssOwner.lastEvaluatedFeature = nullptr;
            }

            params->Set(NVSDK_NGX_Parameter_CreationNodeMask, 1u);
            params->Set(NVSDK_NGX_Parameter_VisibilityNodeMask, 1u);
            params->Set(NVSDK_NGX_Parameter_Width, static_cast<unsigned int>(renderW));
            params->Set(NVSDK_NGX_Parameter_Height, static_cast<unsigned int>(renderH));
            params->Set(NVSDK_NGX_Parameter_OutWidth, static_cast<unsigned int>(req->outputWidth));
            params->Set(NVSDK_NGX_Parameter_OutHeight, static_cast<unsigned int>(req->outputHeight));
            params->Set(NVSDK_NGX_Parameter_PerfQualityValue, perfQuality);
            params->Set(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags, createFlags);
            // R87 (VRAM A2): Ask NGX to free DLSS SR VRAM promptly when the feature is released/resized.
            params->Set("FreeMemOnReleaseFeature", 1);
            applyDlssRenderPresetHints(params, dlssRenderPreset);

            ID3D12CommandAllocator* createAlloc = acquireAndResetD3D12MainCommandAllocator(
                mD3D12Allocators, mD3D12FrameSlot, mD3D12Fence, mD3D12FenceEvent);
            if (!createAlloc || FAILED(list->Reset(createAlloc, nullptr)))
            {
                return disableDlssForFrame();
            }

            void* featureHandle = nullptr;
            const int createRes = safe_ngx_d3d12_create_feature(
                nvsdk_ngx_d3d12_createfeature,
                firedodo_streamline::nativeInterface(list).get(),
                NVSDK_NGX_Feature_SuperSampling,
                mNGXParameters,
                &featureHandle);
            if (featureHandle)
            {
                mDLSSFeature = featureHandle;
            }
            if (!isNGXSuccess(createRes) || FAILED(list->Close()))
            {
                if (!isNGXSuccess(createRes))
                {
                    mDLSSSessionFault = DLSSSessionFault::Quarantined;
                    LL_WARNS("Firedodo") << "Native D3D12 DLSS SR CreateFeature failed (NGX=0x"
                        << std::hex << static_cast<std::uint32_t>(createRes) << std::dec
                        << "); continuing with native raster." << LL_ENDL;
                }
                (void)list->Close();
                return disableDlssForFrame();
            }

            ID3D12CommandList* createLists[] = { list };
            queue->ExecuteCommandLists(1u, createLists);
            recordD3D12MainCommandAllocatorFence(mD3D12FrameSlot, mD3D12Queue, mD3D12Fence, mD3D12FenceValue);
            if (reinterpret_cast<ID3D12Fence*>(mD3D12Fence)->GetCompletedValue() < mD3D12FenceValue)
            {
                reinterpret_cast<ID3D12Fence*>(mD3D12Fence)->SetEventOnCompletion(mD3D12FenceValue, mD3D12FenceEvent);
                WaitForSingleObject(mD3D12FenceEvent, 5000u);
            }

            mDLSSWidth = renderW;
            mDLSSHeight = renderH;
            mDLSSOutputWidth = req->outputWidth;
            mDLSSOutputHeight = req->outputHeight;
            mDLSSFeatureMode = mDLSSMode;
            sLastCreatedDlssFeatureFlags = createFlags;
            sLastCreatedDlssRenderPreset = dlssRenderPreset;
            sNativeCutoverDlssOwner.lastEvaluatedFeature = nullptr;
            sNativeCutoverDlssOwner.resetPending = true;
            const U64 ngxVramBytes = refreshNgxDlssVramStatsAtomic(params, true);

            LL_INFOS("Firedodo") << "Native D3D12 Pre-Tonemap DLSS SR feature created: "
                                 << renderW << "x" << renderH << " -> "
                                 << req->outputWidth << "x" << req->outputHeight
                                 << " (mode=" << static_cast<U32>(mDLSSMode)
                                 << ", perfQuality=" << static_cast<int>(perfQuality)
                                 << ", flags=0x" << std::hex << createFlags << std::dec
                                 << ", preset=" << dlssRenderPreset
                                 << ", ngxVramMB=" << (static_cast<double>(ngxVramBytes) / (1024.0 * 1024.0))
                                 << ")" << LL_ENDL;
        }
        else if (sNativeCutoverDlssOwner.lastEvaluatedFeature != mDLSSFeature)
        {
            sNativeCutoverDlssOwner.resetPending = true;
        }

        mDLSSResetPending = sNativeCutoverDlssOwner.resetPending;

        float rawSharpness = 0.4f;
        if (tActiveBridgeRenderPacket != nullptr)
        {
            rawSharpness = tActiveBridgeRenderPacket->settings.renderCasSharpness;
        }
        else if (gSavedSettings.controlExists("RenderCASSharpness"))
        {
            static LLCachedControl<F32> sCasSharpness(gSavedSettings, "RenderCASSharpness", 0.4f);
            rawSharpness = static_cast<float>(sCasSharpness());
        }
        const float effectiveSharpness = std::isfinite(rawSharpness)
            ? std::clamp(rawSharpness, 0.0f, 1.0f)
            : 0.0f;

        if (req->outRenderWidth)
        {
            *req->outRenderWidth = renderW;
        }
        if (req->outRenderHeight)
        {
            *req->outRenderHeight = renderH;
        }
        if (req->outSharpness)
        {
            *req->outSharpness = effectiveSharpness;
        }
        if (req->outResetHistory)
        {
            *req->outResetHistory = mDLSSResetPending;
        }

        mPublicDLSSActive = true;
        sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(
            dxrActiveThisFrame ? 0u : 1u, std::memory_order_relaxed);
        return true;
    }

    // Op::RecordEvaluateHdr — record directly onto caller's cmdList (epilogueCmdList),
    // zero CopyResource, zero extra ExecuteCommandLists!
    if (!req->cmdList || !req->worldHdrInput || !req->worldHdrOutput ||
        !req->depthInput || !req->velocityInput ||
        req->worldHdrInput == req->worldHdrOutput ||
        req->renderWidth < 64u || req->renderHeight < 64u ||
        req->outputWidth < req->renderWidth || req->outputHeight < req->renderHeight ||
        !mInitialized || !mNGXInitialized || !mDLSSFeature || !mNGXParameters ||
        !nvsdk_ngx_d3d12_evaluatefeature || mDLSSSessionFault != DLSSSessionFault::None || mNGXCleanupFailed ||
        mDLSSWidth != req->renderWidth || mDLSSHeight != req->renderHeight ||
        mDLSSOutputWidth != req->outputWidth || mDLSSOutputHeight != req->outputHeight)
    {
        mPublicDLSSActive = false;
        sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(0u, std::memory_order_relaxed);
        return false;
    }

    NVSDK_NGX_Parameter* params = reinterpret_cast<NVSDK_NGX_Parameter*>(mNGXParameters);
    D3D12_RESOURCE_BARRIER preBarriers[7] = {};
    UINT preCount = 0u;
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 7u, req->worldHdrInput,
        req->worldHdrInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 7u, req->depthInput,
        req->depthInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 7u, req->velocityInput,
        req->velocityInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (req->normalRoughnessInput)
    {
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 7u, req->normalRoughnessInput,
            req->normalRoughnessInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (req->reactiveMaskInput)
    {
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 7u, req->reactiveMaskInput,
            req->reactiveMaskInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (req->exposureInput)
    {
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 7u, req->exposureInput,
            req->exposureInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }

    const UINT inputPreCount = preCount;
    if (req->worldHdrOutputStateBefore != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 7u, req->worldHdrOutput,
            req->worldHdrOutputStateBefore, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    }
    else if (preCount < 7u)
    {
        D3D12_RESOURCE_BARRIER& uavPre = preBarriers[preCount++];
        uavPre = {};
        uavPre.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavPre.UAV.pResource = req->worldHdrOutput;
    }

    if (preCount > 0u)
    {
        req->cmdList->ResourceBarrier(preCount, preBarriers);
    }

    const bool doReset = req->resetHistory || sNativeCutoverDlssOwner.resetPending;
    const float safeJitterX = std::isfinite(req->jitterOffsetPxX) ? req->jitterOffsetPxX : 0.0f;
    const float safeJitterY = std::isfinite(req->jitterOffsetPxY) ? req->jitterOffsetPxY : 0.0f;
    const float safeMvScaleX = std::isfinite(req->mvScaleX) ? req->mvScaleX : 1.0f;
    const float safeMvScaleY = std::isfinite(req->mvScaleY) ? req->mvScaleY : 1.0f;
    const float safeExpScale = (std::isfinite(req->exposureScale) && req->exposureScale > 0.0f)
        ? std::clamp(req->exposureScale, 0.05f, 16.0f)
        : 1.0f;

    params->Set(NVSDK_NGX_Parameter_Color, req->worldHdrInput);
    params->Set(NVSDK_NGX_Parameter_Output, req->worldHdrOutput);
    params->Set(NVSDK_NGX_Parameter_Depth, req->depthInput);
    params->Set(NVSDK_NGX_Parameter_MotionVectors, req->velocityInput);
    params->Set(NVSDK_NGX_Parameter_GBuffer_Normals, req->normalRoughnessInput);
    params->Set(NVSDK_NGX_Parameter_GBuffer_Roughness, req->normalRoughnessInput);
    if (req->reactiveMaskInput)
    {
        params->Set(NVSDK_NGX_Parameter_DLSS_Input_Bias_Current_Color_Mask, req->reactiveMaskInput);
    }
    else
    {
        params->Set(NVSDK_NGX_Parameter_DLSS_Input_Bias_Current_Color_Mask, static_cast<ID3D12Resource*>(nullptr));
    }
    // R83 (C14 / Sec 4 #14): Bind our engine's 1x1 R32_FLOAT ExposureTexture & manual Exposure_Scale
    // (input HDR is unexposed so Pre_Exposure remains 1.0; deprecated NGX Sharpness is omitted because CAS handles sharpening).
    params->Set(NVSDK_NGX_Parameter_ExposureTexture, req->exposureInput);
    params->Set(NVSDK_NGX_Parameter_Reset, doReset ? 1 : 0);
    params->Set(NVSDK_NGX_Parameter_Jitter_Offset_X, safeJitterX);
    params->Set(NVSDK_NGX_Parameter_Jitter_Offset_Y, safeJitterY);
    params->Set(NVSDK_NGX_Parameter_MV_Scale_X, safeMvScaleX);
    params->Set(NVSDK_NGX_Parameter_MV_Scale_Y, safeMvScaleY);
    params->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width, static_cast<unsigned int>(req->renderWidth));
    params->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height, static_cast<unsigned int>(req->renderHeight));
    params->Set(NVSDK_NGX_Parameter_DLSS_Pre_Exposure, 1.0f);
    params->Set(NVSDK_NGX_Parameter_DLSS_Exposure_Scale, safeExpScale);

    bool evalException = false;
    const int evalResult = safe_ngx_d3d12_evaluate_feature(
        nvsdk_ngx_d3d12_evaluatefeature,
        firedodo_streamline::nativeInterface(req->cmdList).get(),
        mDLSSFeature,
        mNGXParameters,
        nullptr,
        &evalException);
    const bool evalOk = isNGXSuccess(evalResult);

    D3D12_RESOURCE_BARRIER postBarriers[7] = {};
    UINT postCount = 0u;
    for (UINT i = 0u; i < inputPreCount && postCount < 6u; ++i)
    {
        const D3D12_RESOURCE_BARRIER& pb = preBarriers[i];
        if (pb.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || !pb.Transition.pResource)
        {
            continue;
        }
        D3D12_RESOURCE_BARRIER& rev = postBarriers[postCount++];
        rev = pb;
        rev.Transition.StateBefore = pb.Transition.StateAfter;
        rev.Transition.StateAfter = pb.Transition.StateBefore;
    }

    const D3D12_RESOURCE_STATES targetOutState =
        evalOk ? req->worldHdrOutputStateAfter : req->worldHdrOutputStateBefore;
    if (targetOutState != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
    {
        D3D12_RESOURCE_BARRIER& outPost = postBarriers[postCount++];
        outPost = {};
        outPost.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        outPost.Transition.pResource = req->worldHdrOutput;
        outPost.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        outPost.Transition.StateAfter = targetOutState;
        outPost.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    }
    else
    {
        D3D12_RESOURCE_BARRIER& outUav = postBarriers[postCount++];
        outUav = {};
        outUav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        outUav.UAV.pResource = req->worldHdrOutput;
    }

    if (postCount > 0u)
    {
        req->cmdList->ResourceBarrier(postCount, postBarriers);
    }

    if (!evalOk)
    {
        mPublicDLSSActive = false;
        mDLSSSessionFault = evalException ? DLSSSessionFault::Quarantined : DLSSSessionFault::EvaluationError;
        LL_WARNS("Firedodo") << "Native D3D12 DLSS SR EvaluateFeature failed (NGX=0x"
            << std::hex << static_cast<std::uint32_t>(evalResult) << std::dec
            << "); continuing with native raster." << LL_ENDL;
        sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(0u, std::memory_order_relaxed);
        return false;
    }

    mDLSSEvaluationCount++;
    sNativeCutoverDlssOwner.lastEvaluatedFeature = mDLSSFeature;
    sNativeCutoverDlssOwner.resetPending = false;
    mDLSSResetPending = false;
    mPublicDLSSActive = true;
    sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.store(
        dxrActiveThisFrame ? 0u : 1u, std::memory_order_relaxed);
    return true;
#endif
}
bool FiredodoRenderBridge::synthesizeNeuralMaterials(const Firedodo3DGuidancePack& pack)
{
    if (!mD3D12SwapChainActive)
    {
        return false;
    }
    if (gCubeSnapshot || gSnapshot || LLPipeline::sReflectionRender ||
        LLPipeline::sShadowRender || LLPipeline::sImpostorRender || LLPipeline::sRenderingHUDs ||
        LLViewerCamera::sCurCameraID != LLViewerCamera::CAMERA_WORLD)
    {
        return false;
    }
    if (!mInitialized || !is3DGuidedNeuralRenderingEnabled() || !pack.mNormals || !pack.mDepthBuffer)
    {
        return false;
    }

    auto& neuralMaterials = FiredodoNeuralMaterials::getInstance();
    if (!neuralMaterials.init())
    {
        return false;
    }
    if (neuralMaterials.isHardwareAccelerated())
    {
        mTensorRTSupported = true;
    }
    if (!mTensorRTSupported)
    {
        return false;
    }

    return neuralMaterials.synthesizeScreenSpaceMaterials(pack);
}

bool FiredodoRenderBridge::synthesizeOrUpscaleRawTexture(LLPointer<LLImageRaw>& rawImage, const LLUUID& id)
{
    if (!mInitialized || !is3DGuidedNeuralRenderingEnabled() || !rawImage)
    {
        return false;
    }

    return FiredodoNeuralMaterials::getInstance().synthesizeTexture(rawImage, id);
}

// ============================================================================
// <FS:Firedodo> ETAPP 2: DirectX 12 SwapChain, DirectFlip, Auto-HDR & Reflex
// ============================================================================

static constexpr unsigned NVAPI_ID_SET_SLEEP_MODE     = 0xAC1CA9E0u;
static constexpr unsigned NVAPI_ID_SLEEP              = 0x852CD1D2u;
static constexpr unsigned NVAPI_ID_SET_LATENCY_MARKER = 0xD9984C05u;

bool FiredodoRenderBridge::initReflex()
{
    // General bridge initialization can run before the native presenter.
    // Choose and apply the backend only when it can use the real device.
    if (!mD3D12Device || !mD3D12Queue || !mD3D12SwapChain || !mD3D12SwapChainActive)
    {
        return false;
    }

    if (mReflexInitialized)
    {
        // A recreated swapchain must apply the requested policy again after
        // its queue and waitable object have been bound.
        setReflexMode(mReflexMode);
        return mReflexSupported;
    }

    mReflexSupported = false;
    mReflexActive = false;
    sReflexPacer.ensureFreq();

    if (gSavedSettings.controlExists("RenderNVIDIAReflex"))
    {
        mReflexMode = std::clamp(static_cast<int>(gSavedSettings.getU32("RenderNVIDIAReflex")), 0, 2);
    }
    else
    {
        mReflexMode = 0;
    }

    if (firedodo_streamline::bindReflexSwapChain(*static_cast<IDXGISwapChain3*>(mD3D12SwapChain)))
    {
        sReflexPacer.backend = ReflexBackendKind::Streamline;
        mReflexSupported = true;
        mReflexInitialized = true;
        LL_INFOS("Firedodo") << "NVIDIA Reflex initialized via Streamline v2 (sl.reflex)." << LL_ENDL;
        setReflexMode(mReflexMode);
        return true;
    }

    // Tier 2: Direct NvAPI Reflex Low Latency SDK (nvapi64.dll)
    if (mIsNvidia)
    {
        HMODULE nvapi = LoadLibraryW(L"nvapi64.dll");
        if (nvapi)
        {
            auto qi = reinterpret_cast<PFN_NvQueryInterface>(GetProcAddress(nvapi, "nvapi_QueryInterface"));
            if (qi)
            {
                pfn_NvAPI_D3D_SetSleepMode = qi(NVAPI_ID_SET_SLEEP_MODE);
                pfn_NvAPI_D3D_Sleep = qi(NVAPI_ID_SLEEP);
                pfn_NvAPI_D3D_SetLatencyMarker = qi(NVAPI_ID_SET_LATENCY_MARKER);
                if (pfn_NvAPI_D3D_SetSleepMode && pfn_NvAPI_D3D_Sleep && pfn_NvAPI_D3D_SetLatencyMarker)
                {
                    sReflexPacer.backend = ReflexBackendKind::NvApi;
                    mReflexSupported = true;
                    mReflexInitialized = true;
                    LL_INFOS("Firedodo") << "NVIDIA Reflex Low Latency SDK initialized via NvAPI." << LL_ENDL;
                    setReflexMode(mReflexMode);
                    return true;
                }
            }
        }
    }

    // Tier 3: Built-In D3D12 Low-Latency Pacer (zero artificial main-thread sleep)
    sReflexPacer.backend = ReflexBackendKind::D3D12WaitablePacer;
    mReflexSupported = true;
    mReflexInitialized = true;
    setReflexMode(mReflexMode);
    return true;
}

static std::uint32_t sLastAppliedReflexFrameLimitUs = 0u;
static std::atomic<bool> sReflexHardwareFrameLimitingActive{false};

void FiredodoRenderBridge::shutdownReflex()
{
    if (sReflexPacer.backend == ReflexBackendKind::Streamline)
    {
        firedodo_streamline::unbindReflexSwapChain();
    }
    else if (mReflexActive && pfn_NvAPI_D3D_SetSleepMode && mD3D12Device)
    {
        const auto nativeDevice = firedodo_streamline::nativeInterface(
            reinterpret_cast<ID3D12Device*>(mD3D12Device));
        IUnknown* dev = nativeDevice.get();
        if (dev)
        {
            struct {
                uint32_t version;
                uint8_t  bLowLatencyMode;
                uint8_t  bLowLatencyBoost;
                uint32_t minimumIntervalUs;
                uint8_t  bUseMarkersToOptimize;
                uint8_t  rsvd[31];
            } sleepParams = {};
            static_assert(sizeof(sleepParams) == 44, "NV_SET_SLEEP_MODE_PARAMS_V1 must be 44 bytes (0x0001002C)");
            sleepParams.version = sizeof(sleepParams) | 0x10000;
            sleepParams.bLowLatencyMode = 0;
            reinterpret_cast<int (__cdecl *)(IUnknown*, void*)>(pfn_NvAPI_D3D_SetSleepMode)(dev, &sleepParams);
        }
    }
    sReflexPacer.shutdownPacer();
    sLastAppliedReflexFrameLimitUs = 0u;
    sReflexHardwareFrameLimitingActive.store(false, std::memory_order_relaxed);
    mReflexActive = false;
    mReflexSupported = false;
    mReflexInitialized = false;
    pfn_NvAPI_D3D_SetSleepMode = nullptr;
    pfn_NvAPI_D3D_Sleep = nullptr;
    pfn_NvAPI_D3D_SetLatencyMarker = nullptr;
}

static std::uint32_t queryConfiguredReflexFrameLimitUs() noexcept
{
    if (tActiveBridgeRenderPacket != nullptr)
    {
        return sLastAppliedReflexFrameLimitUs;
    }
    if (gSavedSettings.controlExists("FSLimitFramerate") &&
        gSavedSettings.getBOOL("FSLimitFramerate") &&
        gSavedSettings.controlExists("FramePerSecondLimit"))
    {
        const U32 maxFps = gSavedSettings.getU32("FramePerSecondLimit");
        if (maxFps > 0u)
        {
            const std::uint64_t intervalUs = 1000000ULL / static_cast<std::uint64_t>(maxFps);
            return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(intervalUs, 1000ULL, 1000000ULL));
        }
    }
    return 0u;
}

bool firedodoIsReflexHardwareFrameLimitingActive() noexcept
{
    return sReflexHardwareFrameLimitingActive.load(std::memory_order_relaxed);
}

void FiredodoRenderBridge::setReflexMode(int mode, bool persistSetting)
{
    mReflexMode = std::clamp(mode, 0, 2);
    if (persistSetting && tActiveBridgeRenderPacket == nullptr && gSavedSettings.controlExists("RenderNVIDIAReflex"))
    {
        gSavedSettings.setU32("RenderNVIDIAReflex", static_cast<U32>(mReflexMode));
    }

    if (mD3D12SwapChain)
    {
        IDXGISwapChain3* sc3 = reinterpret_cast<IDXGISwapChain3*>(mD3D12SwapChain);
        (void)sc3->SetMaximumFrameLatency((mReflexMode > 0) ? 1u : 2u);
    }

    const std::uint32_t frameLimitUs = (mReflexMode > 0) ? queryConfiguredReflexFrameLimitUs() : 0u;
    sLastAppliedReflexFrameLimitUs = frameLimitUs;
    sReflexHardwareFrameLimitingActive.store(false, std::memory_order_relaxed);

    mReflexActive = false;
    if (!mReflexSupported)
    {
        return;
    }

    if (sReflexPacer.backend == ReflexBackendKind::Streamline)
    {
        if (firedodo_streamline::applyReflexModeWithFrameLimit(mReflexMode, frameLimitUs))
        {
            mReflexActive = (mReflexMode > 0);
            sReflexHardwareFrameLimitingActive.store(mReflexActive && frameLimitUs > 0u, std::memory_order_relaxed);
            LL_INFOS("Firedodo") << "Streamline Reflex Low Latency set to mode: "
                                 << (mReflexMode == 2 ? "ON + BOOST" : (mReflexMode == 1 ? "ON" : "DISABLED"))
                                 << " (frameLimitUs=" << frameLimitUs << ")" << LL_ENDL;
            return;
        }
        LL_WARNS("Firedodo") << "Streamline Reflex rejected the requested mode; falling back to D3D12 Waitable Low-Latency Pacer." << LL_ENDL;
        firedodo_streamline::unbindReflexSwapChain();
        sReflexPacer.backend = ReflexBackendKind::D3D12WaitablePacer;
    }

    if (sReflexPacer.backend == ReflexBackendKind::NvApi && pfn_NvAPI_D3D_SetSleepMode)
    {
        const auto nativeDevice = firedodo_streamline::nativeInterface(
            reinterpret_cast<ID3D12Device*>(mD3D12Device));
        IUnknown* dev = nativeDevice.get();
        if (!dev)
        {
            return;
        }

        struct {
            uint32_t version;
            uint8_t  bLowLatencyMode;
            uint8_t  bLowLatencyBoost;
            uint32_t minimumIntervalUs;
            uint8_t  bUseMarkersToOptimize;
            uint8_t  rsvd[31];
        } sleepParams = {};
        static_assert(sizeof(sleepParams) == 44, "NV_SET_SLEEP_MODE_PARAMS_V1 must be 44 bytes (0x0001002C)");
        sleepParams.version = sizeof(sleepParams) | 0x10000;
        sleepParams.bLowLatencyMode = (mReflexMode > 0) ? 1u : 0u;
        sleepParams.bLowLatencyBoost = (mReflexMode == 2) ? 1u : 0u;
        sleepParams.bUseMarkersToOptimize = (mReflexMode > 0) ? 1u : 0u;
        sleepParams.minimumIntervalUs = frameLimitUs;

        int r = reinterpret_cast<int (__cdecl *)(IUnknown*, void*)>(pfn_NvAPI_D3D_SetSleepMode)(dev, &sleepParams);
        if (r == 0)
        {
            mReflexActive = (mReflexMode > 0);
            sReflexHardwareFrameLimitingActive.store(mReflexActive && frameLimitUs > 0u, std::memory_order_relaxed);
            LL_INFOS("Firedodo") << "NVIDIA Reflex Low Latency set to mode: "
                                 << (mReflexMode == 2 ? "ON + BOOST" : (mReflexMode == 1 ? "ON" : "DISABLED"))
                                 << " (frameLimitUs=" << frameLimitUs << ")" << LL_ENDL;
            return;
        }
        LL_WARNS("Firedodo") << "NvAPI_D3D_SetSleepMode returned status " << r
                             << "; falling back to D3D12 Waitable Low-Latency Pacer." << LL_ENDL;
        sReflexPacer.backend = ReflexBackendKind::D3D12WaitablePacer;
    }

    if (sReflexPacer.backend == ReflexBackendKind::D3D12WaitablePacer)
    {
        mReflexActive = (mReflexMode > 0);
        LL_INFOS("Firedodo") << "D3D12 Low-Latency Pacer set to mode: "
                             << (mReflexMode == 2 ? "ON + BOOST" : (mReflexMode == 1 ? "ON" : "DISABLED")) << LL_ENDL;
    }
}

// R80 (B14): Ensures Reflex sleep + SIMULATION_START executes once per viewer frame
// immediately before gatherInput() in LLAppViewer::doFrame(), with display() as safe fallback.
bool firedodoBeginFrameReflexIfPending(U64 frameNumber) noexcept
{
    static U64 sLastReflexSimStartFrame = 0u;
    if (frameNumber != 0u && sLastReflexSimStartFrame == frameNumber)
    {
        return false;
    }
    sLastReflexSimStartFrame = frameNumber;
    return true;
}

void FiredodoRenderBridge::sleepReflex()
{
    sReflexPacer.pollCompletedPresentFences(reinterpret_cast<ID3D12Fence*>(mD3D12PresentFence));

    if (!gSnapshot && !gCubeSnapshot && gDisplaySwapBuffers &&
        !firedodo_streamline::isLiveFrameGenActive() &&
        sReflexPacer.backend != ReflexBackendKind::Streamline)
    {
        waitForSwapChainFrameLatencyTicket(
            mD3D12SwapChainActive, mD3D12SwapChain, mSwapChainWidth, mSwapChainHeight,
            mD3D12FrameCount, false);
    }
    if (mReflexSupported && mD3D12SwapChainActive && gSavedSettings.controlExists("RenderNVIDIAReflex"))
    {
        int desiredMode = static_cast<int>(gSavedSettings.getU32("RenderNVIDIAReflex"));
        const bool forcedByFrameGen =
            (desiredMode <= 0 &&
             sReflexPacer.backend == ReflexBackendKind::Streamline &&
             isFrameGenEnabled());
        if (forcedByFrameGen)
        {
            desiredMode = 1;
        }
        const std::uint32_t desiredFrameLimitUs = (desiredMode > 0) ? queryConfiguredReflexFrameLimitUs() : 0u;
        if (desiredMode != mReflexMode || desiredFrameLimitUs != sLastAppliedReflexFrameLimitUs)
        {
            setReflexMode(desiredMode, !forcedByFrameGen);
        }
    }
    if (!mD3D12SwapChainActive)
    {
        return;
    }

    if (sReflexPacer.backend == ReflexBackendKind::Streamline)
    {
        firedodo_streamline::beginReflexFrame();
        sReflexPacer.updateFromStreamlineState();
        return;
    }

    if (!mReflexActive)
    {
        return;
    }

    if (sReflexPacer.backend == ReflexBackendKind::NvApi && pfn_NvAPI_D3D_Sleep)
    {
        const auto nativeDevice = firedodo_streamline::nativeInterface(
            reinterpret_cast<ID3D12Device*>(mD3D12Device));
        IUnknown* dev = nativeDevice.get();
        if (dev)
        {
            reinterpret_cast<int (__cdecl *)(IUnknown*)>(pfn_NvAPI_D3D_Sleep)(dev);
        }
        return;
    }

    if (sReflexPacer.backend == ReflexBackendKind::D3D12WaitablePacer &&
        !gSnapshot && !gCubeSnapshot && gDisplaySwapBuffers)
    {
        sReflexPacer.sleepIfGpuBound(mReflexMode);
    }
}

void FiredodoRenderBridge::setLatencyMarker(int markerType, U64 frameID)
{
    if (!mD3D12SwapChainActive)
    {
        return;
    }

    sReflexPacer.recordMarkerQpc(markerType);

    if (sReflexPacer.backend == ReflexBackendKind::Streamline)
    {
        firedodo_streamline::markReflex(markerType);
        return;
    }

    if (!mReflexActive)
    {
        return;
    }

    const U64 effFrameId = frameID ? frameID : mD3D12FrameCount;
    // R88 (B14): Legacy NVAPI SetLatencyMarker supports markers 0..8 (including INPUT_SAMPLE=6, PC_LATENCY_PING=8),
    // while Streamline-only PCL markers such as eCameraConstructed(17) are handled above.
    if (markerType >= 0 && markerType <= 8 &&
        sReflexPacer.backend == ReflexBackendKind::NvApi && pfn_NvAPI_D3D_SetLatencyMarker)
    {
        const auto nativeDevice = firedodo_streamline::nativeInterface(
            reinterpret_cast<ID3D12Device*>(mD3D12Device));
        IUnknown* dev = nativeDevice.get();
        if (dev)
        {
            struct {
                uint32_t version;
                uint64_t frameID;
                uint32_t markerType;
                uint64_t rsvd0;
                uint8_t  rsvd[56];
            } markerParams = {};
            markerParams.version = sizeof(markerParams) | 0x10000;
            markerParams.frameID = effFrameId;
            markerParams.markerType = static_cast<uint32_t>(markerType);

            reinterpret_cast<int (__cdecl *)(IUnknown*, void*)>(pfn_NvAPI_D3D_SetLatencyMarker)(dev, &markerParams);
        }
    }
}

// ============================================================================
// <FS:Firedodo> DLSS 3.5 Ray Reconstruction (DLSS-RR / Feature 13) via NVIDIA NGX D3D12
// ============================================================================

static U64 sDlssRrCreationFence = 0u;

bool FiredodoRenderBridge::isDLSSRREnabled() const
{
    if (!mDLSSRRSupported || !isDXREnabled()) return false;
    if (tActiveBridgeRenderPacket != nullptr)
    {
        return tActiveBridgeRenderPacket->settings.renderDlssRayReconstruction;
    }
    static LLCachedControl<bool> sDLSSRREnabled(gSavedSettings, "RenderDLSSRayReconstruction", false);
    return sDLSSRREnabled();
}

void FiredodoRenderBridge::setDLSSRREnabled(bool enabled)
{
    if (gSavedSettings.controlExists("RenderDLSSRayReconstruction"))
    {
        gSavedSettings.setBOOL("RenderDLSSRayReconstruction", enabled);
    }
    if (!enabled)
    {
        mDLSSRRActive = false;
    }
}

bool FiredodoRenderBridge::initDLSSRR()
{
    mDLSSRRActive = false;
#if !FIREDODO_HAS_NVIDIA_NGX_SDK
    return false;
#else
    if (!mIsNvidia || !mDLSSSupported || !isDLSSRREnabled() || mNGXCleanupFailed)
    {
        return false;
    }

    if (!mD3D12Initialized)
    {
        if (!initD3D12Backend()) return false;
    }

    if (!nvsdk_ngx_d3d12_createfeature || !nvsdk_ngx_d3d12_evaluatefeature ||
        !nvsdk_ngx_d3d12_releasefeature)
    {
        return false;
    }

    if (!mDLSSRRParameters)
    {
        if (!nvsdk_ngx_d3d12_allocateparameters || !nvsdk_ngx_d3d12_destroyparameters)
        {
            return false;
        }
        void* parameters = nullptr;
        const int allocRes = firedodo_ngx::guardD3D12Call(nvsdk_ngx_d3d12_allocateparameters, &parameters);
        if (!isNGXSuccess(allocRes) || !parameters)
        {
            if (parameters && !isNGXSuccess(safe_ngx_d3d12_destroy_parameters(nvsdk_ngx_d3d12_destroyparameters, parameters)))
            {
                mDLSSRRParameters = parameters;
                mNGXCleanupFailed = true;
            }
            LL_WARNS("Firedodo") << "Failed to allocate DLSS-RR parameters (code: " << allocRes << ")." << LL_ENDL;
            return false;
        }
        mDLSSRRParameters = parameters;
    }

    mDLSSRRInitialized = true;
    return true;
#endif
}

void FiredodoRenderBridge::releaseDLSSRRResources()
{
    if (!sForceBridgeSyncDrain && mD3D12Fence != nullptr &&
        (mDLSSRRFeature || mDLSSRROutputD3D12 || sPreTonemapRrCmdList ||
         sPreTonemapRrCmdAlloc[0] || sPreTonemapRrCmdAlloc[1] || sPreTonemapRrCmdAlloc[2] || sPreTonemapRrCmdAlloc[3]))
    {
        bool allRetired = true;
        if (mDLSSRRFeature)
        {
            if (!nvsdk_ngx_d3d12_releasefeature)
            {
                mNGXCleanupFailed = true;
                return;
            }
            const std::uint64_t approxBytes =
                static_cast<std::uint64_t>(std::max<U32>(1u, sPreTonemapRrOutputW ? sPreTonemapRrOutputW : mDLSSRRWidth)) *
                static_cast<std::uint64_t>(std::max<U32>(1u, sPreTonemapRrOutputH ? sPreTonemapRrOutputH : mDLSSRRHeight)) * 8ULL;
            if (!retireNgxFeatureFenceDeferredOrDrain(
                    mDLSSRRFeature, nvsdk_ngx_d3d12_releasefeature, approxBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount, "dlss-rr-feature-retire", &mNGXCleanupFailed))
            {
                allRetired = false;
            }
        }
        if (mDLSSRROutputD3D12 &&
            !retireVoidD3D12ResourceFenceDeferredOrDrain(
                mDLSSRROutputD3D12, 0u,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dlss-rr-output-retire"))
        {
            allRetired = false;
        }
        auto deferRrD3D12Object = [&](IUnknown* obj, U64 extraFence) noexcept -> bool {
            if (!obj)
            {
                return true;
            }
            const U64 retireFence = std::max(mD3D12FenceValue, extraFence);
            if (enqueueBridgeDeferredRelease(
                    obj, 0u, mD3D12Device, mD3D12Fence, retireFence, mD3D12PresentFenceValue) ||
                deferReleaseD3D12ObjectWithTelemetry(obj, 0u))
            {
                return true;
            }
            return false;
        };
        if (sPreTonemapRrCmdList)
        {
            U64 maxAllocFence = 0u;
            for (U32 i = 0u; i < 4u; ++i)
            {
                maxAllocFence = std::max(maxAllocFence, sPreTonemapRrAllocFence[i]);
            }
            if (deferRrD3D12Object(sPreTonemapRrCmdList, maxAllocFence))
            {
                sPreTonemapRrCmdList = nullptr;
            }
            else
            {
                allRetired = false;
            }
        }
        for (U32 i = 0u; i < 4u; ++i)
        {
            if (sPreTonemapRrCmdAlloc[i])
            {
                if (deferRrD3D12Object(sPreTonemapRrCmdAlloc[i], sPreTonemapRrAllocFence[i]))
                {
                    sPreTonemapRrCmdAlloc[i] = nullptr;
                    sPreTonemapRrAllocFence[i] = 0u;
                }
                else
                {
                    allRetired = false;
                }
            }
            else
            {
                sPreTonemapRrAllocFence[i] = 0u;
            }
        }
        if (allRetired)
        {
            sPreTonemapRrAllocSlot = 0u;
            sPreTonemapDlssRrOwnsFeature = false;
            sPreTonemapRrRenderW = 0u;
            sPreTonemapRrRenderH = 0u;
            sPreTonemapRrOutputW = 0u;
            sPreTonemapRrOutputH = 0u;
            sPreTonemapRrPerfQuality = -1;
            sPreTonemapRrCreateFlags = 0;
            sPreTonemapRrRenderPreset = UINT32_MAX;
            mDLSSRRWidth = 0;
            mDLSSRRHeight = 0;
            sDlssRrCreationFence = 0u;
            (void)firedodo_d3d12_rtx::refreshNgxDlssVramStatsAtomic(
                mNGXParameters,
                mDLSSFeature != nullptr);
            return;
        }
    }
    if (mDLSSRRFeature || mDLSSRROutputD3D12 || sPreTonemapRrCmdList ||
        sPreTonemapRrCmdAlloc[0] || sPreTonemapRrCmdAlloc[1] || sPreTonemapRrCmdAlloc[2] || sPreTonemapRrCmdAlloc[3])
    {
        if (!waitBridgeD3D12QueueForRelease(
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount, "dlss-rr-resource-release"))
        {
            return;
        }
        flushDeferredNgxFeatureReleasesAssumedDrained();
    }

    if (mDLSSRRFeature)
    {
        if (!nvsdk_ngx_d3d12_releasefeature ||
            !isNGXSuccess(safe_ngx_d3d12_release_feature(nvsdk_ngx_d3d12_releasefeature, mDLSSRRFeature)))
        {
            mNGXCleanupFailed = true;
            return;
        }
        mDLSSRRFeature = nullptr;
    }

    if (mDLSSRROutputD3D12)
    {
        reinterpret_cast<ID3D12Resource*>(mDLSSRROutputD3D12)->Release();
        mDLSSRROutputD3D12 = nullptr;
    }

    if (sPreTonemapRrCmdList)
    {
        sPreTonemapRrCmdList->Release();
        sPreTonemapRrCmdList = nullptr;
    }
    for (U32 i = 0u; i < 4u; ++i)
    {
        if (sPreTonemapRrCmdAlloc[i])
        {
            sPreTonemapRrCmdAlloc[i]->Release();
            sPreTonemapRrCmdAlloc[i] = nullptr;
        }
        sPreTonemapRrAllocFence[i] = 0u;
    }
    sPreTonemapRrAllocSlot = 0u;
    sPreTonemapDlssRrOwnsFeature = false;
    sPreTonemapRrRenderW = 0u;
    sPreTonemapRrRenderH = 0u;
    sPreTonemapRrOutputW = 0u;
    sPreTonemapRrOutputH = 0u;
    sPreTonemapRrPerfQuality = -1;
    sPreTonemapRrCreateFlags = 0;
    sPreTonemapRrRenderPreset = UINT32_MAX;

    mDLSSRRWidth = 0;
    mDLSSRRHeight = 0;
    sDlssRrCreationFence = 0u;
    (void)firedodo_d3d12_rtx::refreshNgxDlssVramStatsAtomic(
        mNGXParameters,
        mDLSSFeature != nullptr);
}

void FiredodoRenderBridge::shutdownDLSSRR()
{
    ScopedForceBridgeSyncDrain forceSyncDrain;
    mDLSSRRInitialized = false;
    mDLSSRRActive = false;
    releaseDLSSRRResources();
    pumpBridgeDeferredReleases(mD3D12Fence, mD3D12PresentFence);
    if (mDLSSRRFeature || mDLSSRROutputD3D12)
    {
        return;
    }

#if FIREDODO_HAS_NVIDIA_NGX_SDK
    if (mDLSSRRParameters)
    {
        if (!nvsdk_ngx_d3d12_destroyparameters ||
            !isNGXSuccess(safe_ngx_d3d12_destroy_parameters(nvsdk_ngx_d3d12_destroyparameters, mDLSSRRParameters)))
        {
            mNGXCleanupFailed = true;
            return;
        }
        mDLSSRRParameters = nullptr;
    }
#else
    mDLSSRRParameters = nullptr;
#endif

    LL_INFOS("Firedodo") << "DLSS 3.5 Ray Reconstruction subsystem shutdown complete." << LL_ENDL;
}

bool FiredodoRenderBridge::allocateDLSSRRResources(U32 w, U32 h)
{
#if !FIREDODO_HAS_NVIDIA_NGX_SDK
    (void)w;
    (void)h;
    return false;
#else
    if (mNGXCleanupFailed || (!mDLSSRRInitialized && !initDLSSRR()) || !mDLSSRRParameters ||
        !nvsdk_ngx_d3d12_createfeature || !nvsdk_ngx_d3d12_releasefeature ||
        !mD3D12CommandList || !mD3D12Queue || !mD3D12Fence || !mD3D12FenceEvent)
    {
        return false;
    }

    auto* fence = reinterpret_cast<ID3D12Fence*>(mD3D12Fence);
    const auto creationReady = [fence]() noexcept {
        const U64 completed = fence->GetCompletedValue();
        if (completed == UINT64_MAX || completed < sDlssRrCreationFence)
        {
            return false;
        }
        sDlssRrCreationFence = 0u;
        return true;
    };
    if (sDlssRrCreationFence && !creationReady())
    {
        return false;
    }

    DXGI_FORMAT fmt = mHDRActive ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
    if (ID3D12Resource* existingRefl = reinterpret_cast<ID3D12Resource*>(
            mRTReflectionSharedD3D12 ? mRTReflectionSharedD3D12 : mColorSourceD3D12))
    {
        const DXGI_FORMAT reflFmt = existingRefl->GetDesc().Format;
        if (reflFmt != DXGI_FORMAT_UNKNOWN)
        {
            fmt = reflFmt;
        }
    }
    if (w == mDLSSRRWidth && h == mDLSSRRHeight && mDLSSRRFeature && mDLSSRROutputD3D12 &&
        reinterpret_cast<ID3D12Resource*>(mDLSSRROutputD3D12)->GetDesc().Format == fmt)
    {
        return true;
    }

    if (mDLSSRRFeature || mDLSSRROutputD3D12)
    {
        const std::uint64_t oldRrBytes =
            static_cast<std::uint64_t>(mDLSSRRWidth) *
            static_cast<std::uint64_t>(mDLSSRRHeight) * 8ULL;
        if (mDLSSRRFeature && nvsdk_ngx_d3d12_releasefeature)
        {
            if (!retireNgxFeatureFenceDeferredOrDrain(
                    mDLSSRRFeature,
                    nvsdk_ngx_d3d12_releasefeature,
                    oldRrBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount,
                    "dlss-rr-feature-resize",
                    &mNGXCleanupFailed))
            {
                return false;
            }
        }
        else
        {
            mDLSSRRFeature = nullptr;
        }

        if (!retireVoidD3D12ResourceFenceDeferredOrDrain(
                mDLSSRROutputD3D12,
                oldRrBytes,
                mD3D12Device, mD3D12Queue,
                mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                mD3D12PresentCount,
                "dlss-rr-output-resize"))
        {
            return false;
        }
        mDLSSRRWidth = 0;
        mDLSSRRHeight = 0;
    }

    ID3D12Device* dev12 = reinterpret_cast<ID3D12Device*>(mD3D12Device);
    if (!dev12)
    {
        return false;
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> outRes;
    outRes.Attach(MakeD3D12Tex(dev12, w, h, fmt, true));
    if (!outRes)
    {
        LL_WARNS("Firedodo") << "Failed to create D3D12 DLSS-RR Output target texture." << LL_ENDL;
        return false;
    }
    auto* params = reinterpret_cast<NVSDK_NGX_Parameter*>(mDLSSRRParameters);
    params->Reset();
    params->Set(NVSDK_NGX_Parameter_CreationNodeMask, 1u);
    params->Set(NVSDK_NGX_Parameter_VisibilityNodeMask, 1u);
    params->Set(NVSDK_NGX_Parameter_Width, w);
    params->Set(NVSDK_NGX_Parameter_Height, h);
    params->Set(NVSDK_NGX_Parameter_OutWidth, w);
    params->Set(NVSDK_NGX_Parameter_OutHeight, h);
    params->Set(NVSDK_NGX_Parameter_PerfQualityValue, 1);
    params->Set(NVSDK_NGX_Parameter_RTXValue, 1);
    params->Set(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags, firedodo_dlss::viewerFeatureFlags());

    auto* alloc = acquireAndResetD3D12MainCommandAllocator(
        mD3D12Allocators, mD3D12FrameSlot, mD3D12Fence, mD3D12FenceEvent);
    auto* list = reinterpret_cast<ID3D12GraphicsCommandList*>(mD3D12CommandList);
    if (!alloc || FAILED(list->Reset(alloc, nullptr)))
    {
        return false;
    }
    void* featureHandle = nullptr;
    const int createRes = safe_ngx_d3d12_create_feature(
        nvsdk_ngx_d3d12_createfeature, firedodo_streamline::nativeInterface(list).get(),
        NVSDK_NGX_Feature_RayReconstruction, params, &featureHandle);
    const HRESULT closeResult = list->Close();
    if (!isNGXSuccess(createRes) || !featureHandle || FAILED(closeResult))
    {
        if (featureHandle && !isNGXSuccess(safe_ngx_d3d12_release_feature(nvsdk_ngx_d3d12_releasefeature, featureHandle)))
        {
            mDLSSRRFeature = featureHandle;
            mNGXCleanupFailed = true;
        }
        LL_WARNS("Firedodo") << "DLSS Ray Reconstruction feature creation failed, NGX code 0x"
                             << std::hex << createRes << ", command list close code 0x" << closeResult
                             << std::dec << LL_ENDL;
        return false;
    }

    ID3D12CommandList* lists[] = { list };
    reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue)->ExecuteCommandLists(1, lists);
    recordD3D12MainCommandAllocatorFence(mD3D12FrameSlot, mD3D12Queue, mD3D12Fence, mD3D12FenceValue);
    mDLSSRRFeature = featureHandle;
    mDLSSRROutputD3D12 = outRes.Detach();
    mDLSSRRWidth = w;
    mDLSSRRHeight = h;
    // Keep ownership while creation is pending and let the next frame poll.
    sDlssRrCreationFence = mD3D12FenceValue;
    return creationReady();
#endif
}

bool FiredodoRenderBridge::evaluateDLSSRR(const Firedodo3DGuidancePack& pack)
{
#if !FIREDODO_HAS_NVIDIA_NGX_SDK
    (void)pack;
    mDLSSRRActive = false;
    return false;
#else
    if (const NativeDlssRrPreTonemapRequest* const rrReq = tNativeDlssRrPreTonemapReq)
    {
        mDLSSRRActive = false;
        if (!firedodoIsStagedDlssRrRuntimeAvailable() ||
            !mIsNvidia || !mDLSSSupported || !isDLSSRREnabled() || mNGXCleanupFailed ||
            !mD3D12SwapChainActive || !mD3D12Device || !mD3D12Queue || !mD3D12Fence || !mD3D12FenceEvent ||
            !nvsdk_ngx_d3d12_createfeature || !nvsdk_ngx_d3d12_evaluatefeature || !nvsdk_ngx_d3d12_releasefeature ||
            !rrReq->worldHdrInput || !rrReq->worldHdrOutput || !rrReq->depthInput || !rrReq->velocityInput ||
            rrReq->worldHdrInput == rrReq->worldHdrOutput ||
            !rrReq->diffuseAlbedoGuide || !rrReq->specularAlbedoGuide || !rrReq->normalRoughnessGuide ||
            rrReq->renderWidth < 64u || rrReq->renderHeight < 64u ||
            rrReq->outputWidth < rrReq->renderWidth || rrReq->outputHeight < rrReq->renderHeight)
        {
            return false;
        }
        sPreTonemapDlssRrHandledThisFrame = true;
        sPreTonemapDlssRrSucceededThisFrame = false;

        if ((!mDLSSRRInitialized && !initDLSSRR()) || !mDLSSRRParameters)
        {
            return false;
        }

        ID3D12Device* dev12 = reinterpret_cast<ID3D12Device*>(mD3D12Device);
        ID3D12CommandQueue* queue12 = reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue);
        ID3D12Fence* fence12 = reinterpret_cast<ID3D12Fence*>(mD3D12Fence);
        auto* params = reinterpret_cast<NVSDK_NGX_Parameter*>(mDLSSRRParameters);

        auto ensureRrCmdSlot = [&](U32 slotIdx) noexcept -> bool {
            if (!sPreTonemapRrCmdAlloc[slotIdx])
            {
                if (FAILED(dev12->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_DIRECT,
                        __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&sPreTonemapRrCmdAlloc[slotIdx]))) ||
                    !sPreTonemapRrCmdAlloc[slotIdx])
                {
                    return false;
                }
            }
            const U64 waitFence = sPreTonemapRrAllocFence[slotIdx];
            if (waitFence > 0u)
            {
                const U64 completed = fence12->GetCompletedValue();
                if (completed == UINT64_MAX)
                {
                    return false;
                }
                if (completed < waitFence)
                {
                    fence12->SetEventOnCompletion(waitFence, mD3D12FenceEvent);
                    WaitForSingleObject(mD3D12FenceEvent, 5000u);
                }
            }
            if (FAILED(sPreTonemapRrCmdAlloc[slotIdx]->Reset()))
            {
                return false;
            }
            if (!sPreTonemapRrCmdList)
            {
                if (FAILED(dev12->CreateCommandList(
                        0u,
                        D3D12_COMMAND_LIST_TYPE_DIRECT,
                        sPreTonemapRrCmdAlloc[slotIdx],
                        nullptr,
                        __uuidof(ID3D12GraphicsCommandList),
                        reinterpret_cast<void**>(&sPreTonemapRrCmdList))) ||
                    !sPreTonemapRrCmdList)
                {
                    return false;
                }
            }
            else if (FAILED(sPreTonemapRrCmdList->Reset(sPreTonemapRrCmdAlloc[slotIdx], nullptr)))
            {
                return false;
            }
            return true;
        };

        const int perfQuality = static_cast<int>(getNGXDLSSPerfQuality(mDLSSMode));
        const int createFlags = queryNativeDlssCreateFlags(rrReq->exposureInput != nullptr);
        const U32 rrRenderPreset = queryConfiguredDlssRenderPreset();
        constexpr int kNgxFeatureRayReconstructionLocal = NVSDK_NGX_Feature_RayReconstruction;
        constexpr const char* kDlssDenoiseModeKey = "DLSS.Denoise.Mode";
        constexpr const char* kDlssRoughnessModeKey = "DLSS.Roughness.Mode";
        constexpr const char* kDlssUseHwDepthKey = "DLSS.Use.HW.Depth";
        constexpr const char* kDlssEnableOutputSubrectsKey = "DLSS.Enable.Output.Subrects";
        constexpr const char* kFreeMemOnReleaseKey = "FreeMemOnReleaseFeature";
        constexpr const char* kDlssInputDiffuseAlbedoKey = "DLSS.Input.DiffuseAlbedo";
        constexpr const char* kDlssInputSpecularAlbedoKey = "DLSS.Input.SpecularAlbedo";
        constexpr const char* kDlssInputRayTracingHitDistanceKey = "RayTracingHitDistance";
        constexpr const char* kWorldToViewMatrixKey = "WorldToViewMatrix";
        constexpr const char* kViewToClipMatrixKey = "ViewToClipMatrix";

        bool rrJustCreated = false;
        if (!mDLSSRRFeature ||
            !sPreTonemapDlssRrOwnsFeature ||
            sPreTonemapRrRenderW != rrReq->renderWidth ||
            sPreTonemapRrRenderH != rrReq->renderHeight ||
            sPreTonemapRrOutputW != rrReq->outputWidth ||
            sPreTonemapRrOutputH != rrReq->outputHeight ||
            sPreTonemapRrPerfQuality != perfQuality ||
            sPreTonemapRrCreateFlags != createFlags ||
            sPreTonemapRrRenderPreset != rrRenderPreset)
        {
            if (mDLSSRRFeature && nvsdk_ngx_d3d12_releasefeature)
            {
                const std::uint64_t estBytes =
                    static_cast<std::uint64_t>(std::max<U32>(1u, sPreTonemapRrOutputW)) *
                    static_cast<std::uint64_t>(std::max<U32>(1u, sPreTonemapRrOutputH)) * 8ULL;
                if (!retireNgxFeatureFenceDeferredOrDrain(
                        mDLSSRRFeature,
                        nvsdk_ngx_d3d12_releasefeature,
                        estBytes,
                        mD3D12Device, mD3D12Queue,
                        mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                        mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                        mD3D12PresentCount,
                        "dlss-rr-pretonemap-recreate",
                        &mNGXCleanupFailed))
                {
                    return false;
                }
                sPreTonemapDlssRrOwnsFeature = false;
            }
            sDlssRrCreationFence = 0u;

            const U32 createSlot = sPreTonemapRrAllocSlot;
            if (!ensureRrCmdSlot(createSlot))
            {
                return false;
            }

            params->Reset();
            params->Set(NVSDK_NGX_Parameter_CreationNodeMask, 1u);
            params->Set(NVSDK_NGX_Parameter_VisibilityNodeMask, 1u);
            params->Set(NVSDK_NGX_Parameter_Width, static_cast<unsigned int>(rrReq->renderWidth));
            params->Set(NVSDK_NGX_Parameter_Height, static_cast<unsigned int>(rrReq->renderHeight));
            params->Set(NVSDK_NGX_Parameter_OutWidth, static_cast<unsigned int>(rrReq->outputWidth));
            params->Set(NVSDK_NGX_Parameter_OutHeight, static_cast<unsigned int>(rrReq->outputHeight));
            params->Set(NVSDK_NGX_Parameter_PerfQualityValue, perfQuality);
            params->Set(NVSDK_NGX_Parameter_RTXValue, 1);
            params->Set(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags, createFlags);
            applyDlssRenderPresetHints(params, rrRenderPreset);
            params->Set(kDlssDenoiseModeKey, 1);
            params->Set(kDlssRoughnessModeKey, 1u);
            params->Set(kDlssUseHwDepthKey, 1u);
            params->Set(kDlssEnableOutputSubrectsKey, 0);
            params->Set(kFreeMemOnReleaseKey, 1);

            void* featureHandle = nullptr;
            const int createRes = safe_ngx_d3d12_create_feature(
                nvsdk_ngx_d3d12_createfeature,
                firedodo_streamline::nativeInterface(sPreTonemapRrCmdList).get(),
                kNgxFeatureRayReconstructionLocal,
                mDLSSRRParameters,
                &featureHandle);
            const HRESULT closeHr = sPreTonemapRrCmdList->Close();
            if (!isNGXSuccess(createRes) || !featureHandle || FAILED(closeHr))
            {
                if (featureHandle && !isNGXSuccess(safe_ngx_d3d12_release_feature(nvsdk_ngx_d3d12_releasefeature, featureHandle)))
                {
                    mDLSSRRFeature = featureHandle;
                    mNGXCleanupFailed = true;
                }
                LL_WARNS("Firedodo") << "Pre-tonemap DLSS-RR CreateFeature failed (NGX=0x"
                    << std::hex << static_cast<std::uint32_t>(createRes) << ", close=0x" << closeHr << std::dec << ")." << LL_ENDL;
                return false;
            }

            ID3D12CommandList* createLists[1] = { sPreTonemapRrCmdList };
            queue12->ExecuteCommandLists(1u, createLists);
            if (mD3D12FenceValue < UINT64_MAX - 1u)
            {
                ++mD3D12FenceValue;
                (void)queue12->Signal(fence12, mD3D12FenceValue);
                sPreTonemapRrAllocFence[createSlot] = mD3D12FenceValue;
                if (fence12->GetCompletedValue() < mD3D12FenceValue)
                {
                    fence12->SetEventOnCompletion(mD3D12FenceValue, mD3D12FenceEvent);
                    WaitForSingleObject(mD3D12FenceEvent, 5000u);
                }
            }
            sPreTonemapRrAllocSlot = (createSlot + 1u) % 3u;
            mDLSSRRFeature = featureHandle;
            sPreTonemapDlssRrOwnsFeature = true;
            rrJustCreated = true;
            sPreTonemapRrRenderW = rrReq->renderWidth;
            sPreTonemapRrRenderH = rrReq->renderHeight;
            sPreTonemapRrOutputW = rrReq->outputWidth;
            sPreTonemapRrOutputH = rrReq->outputHeight;
            sPreTonemapRrPerfQuality = perfQuality;
            sPreTonemapRrCreateFlags = createFlags;
            sPreTonemapRrRenderPreset = rrRenderPreset;
            (void)refreshNgxDlssVramStatsAtomic(params, true);
        }

        const U32 evalSlot = sPreTonemapRrAllocSlot;
        if (!ensureRrCmdSlot(evalSlot))
        {
            return false;
        }

        D3D12_RESOURCE_BARRIER preBarriers[6] = {};
        UINT preCount = 0u;
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 6u, rrReq->worldHdrInput,
            rrReq->worldHdrInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 6u, rrReq->worldHdrOutput,
            rrReq->worldHdrOutputStateBefore, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 6u, rrReq->depthInput,
            rrReq->depthInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 6u, rrReq->velocityInput,
            rrReq->velocityInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        if (rrReq->exposureInput)
        {
            appendUniqueTransitionBarrier(
                preBarriers, preCount, 6u, rrReq->exposureInput,
                rrReq->exposureInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (rrReq->reactiveMaskInput)
        {
            appendUniqueTransitionBarrier(
                preBarriers, preCount, 6u, rrReq->reactiveMaskInput,
                rrReq->reactiveMaskInputState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (preCount > 0u)
        {
            sPreTonemapRrCmdList->ResourceBarrier(preCount, preBarriers);
        }

        const float safeJitterX = std::isfinite(rrReq->jitterOffsetPxX) ? rrReq->jitterOffsetPxX : 0.0f;
        const float safeJitterY = std::isfinite(rrReq->jitterOffsetPxY) ? rrReq->jitterOffsetPxY : 0.0f;
        const float safeMvScaleX = std::isfinite(rrReq->mvScaleX) ? rrReq->mvScaleX : 1.0f;
        const float safeMvScaleY = std::isfinite(rrReq->mvScaleY) ? rrReq->mvScaleY : 1.0f;
        const float safeRrExpScale = (std::isfinite(rrReq->exposureScale) && rrReq->exposureScale > 0.0f)
            ? std::clamp(rrReq->exposureScale, 0.05f, 16.0f)
            : 1.0f;

        params->Set(NVSDK_NGX_Parameter_Color, rrReq->worldHdrInput);
        params->Set(NVSDK_NGX_Parameter_Output, rrReq->worldHdrOutput);
        params->Set(NVSDK_NGX_Parameter_Depth, rrReq->depthInput);
        params->Set(NVSDK_NGX_Parameter_MotionVectors, rrReq->velocityInput);
        params->Set(kDlssInputDiffuseAlbedoKey, rrReq->diffuseAlbedoGuide);
        params->Set(kDlssInputSpecularAlbedoKey, rrReq->specularAlbedoGuide);
        params->Set(NVSDK_NGX_Parameter_GBuffer_Normals, rrReq->normalRoughnessGuide);
        params->Set(NVSDK_NGX_Parameter_GBuffer_Roughness, rrReq->normalRoughnessGuide);
        params->Set(kDlssInputRayTracingHitDistanceKey, rrReq->hitDistanceGuide);
        if (rrReq->reactiveMaskInput)
        {
            params->Set(NVSDK_NGX_Parameter_DLSS_Input_Bias_Current_Color_Mask, rrReq->reactiveMaskInput);
        }
        else
        {
            params->Set(NVSDK_NGX_Parameter_DLSS_Input_Bias_Current_Color_Mask, static_cast<ID3D12Resource*>(nullptr));
        }
        params->Set(NVSDK_NGX_Parameter_ExposureTexture, rrReq->exposureInput);
        params->Set(NVSDK_NGX_Parameter_Reset, (rrReq->resetHistory || rrJustCreated) ? 1 : 0);
        params->Set(NVSDK_NGX_Parameter_Jitter_Offset_X, safeJitterX);
        params->Set(NVSDK_NGX_Parameter_Jitter_Offset_Y, safeJitterY);
        params->Set(NVSDK_NGX_Parameter_MV_Scale_X, safeMvScaleX);
        params->Set(NVSDK_NGX_Parameter_MV_Scale_Y, safeMvScaleY);
        params->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width, static_cast<unsigned int>(rrReq->renderWidth));
        params->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height, static_cast<unsigned int>(rrReq->renderHeight));
        params->Set(NVSDK_NGX_Parameter_DLSS_Pre_Exposure, 1.0f);
        params->Set(NVSDK_NGX_Parameter_DLSS_Exposure_Scale, safeRrExpScale);

        // R79b: Supply NVIDIA row-vector (v * M) unjittered camera matrices so nvngx_dlssd.dll
        // transforms world-space normal guides (GBuffer.Normals) and HW depth accurately.
        float rrWorldToViewRowVec[16] = {};
        float rrViewToClipRowVec[16] = {};
        if (rrReq->hasCameraMatrices)
        {
            std::memcpy(rrWorldToViewRowVec, rrReq->worldToViewRowVec, sizeof(rrWorldToViewRowVec));
            std::memcpy(rrViewToClipRowVec, rrReq->viewToClipRowVec, sizeof(rrViewToClipRowVec));
            params->Set(kWorldToViewMatrixKey, static_cast<void*>(rrWorldToViewRowVec));
            params->Set(kViewToClipMatrixKey, static_cast<void*>(rrViewToClipRowVec));
        }

        bool evalException = false;
        const int evalRes = safe_ngx_d3d12_evaluate_feature(
            nvsdk_ngx_d3d12_evaluatefeature,
            firedodo_streamline::nativeInterface(sPreTonemapRrCmdList).get(),
            mDLSSRRFeature,
            mDLSSRRParameters,
            nullptr,
            &evalException);
        if (!isNGXSuccess(evalRes))
        {
            (void)sPreTonemapRrCmdList->Close();
            if (mDLSSRRFeature && nvsdk_ngx_d3d12_releasefeature)
            {
                const std::uint64_t estBytes =
                    static_cast<std::uint64_t>(std::max<U32>(1u, sPreTonemapRrOutputW)) *
                    static_cast<std::uint64_t>(std::max<U32>(1u, sPreTonemapRrOutputH)) * 8ULL;
                (void)retireNgxFeatureFenceDeferredOrDrain(
                    mDLSSRRFeature,
                    nvsdk_ngx_d3d12_releasefeature,
                    estBytes,
                    mD3D12Device, mD3D12Queue,
                    mD3D12Fence, mD3D12FenceEvent, mD3D12FenceValue,
                    mD3D12PresentFence, mD3D12PresentFenceEvent, mD3D12PresentFenceValue,
                    mD3D12PresentCount,
                    "dlss-rr-pretonemap-eval-fault",
                    &mNGXCleanupFailed);
            }
            sPreTonemapDlssRrOwnsFeature = false;
            mDLSSRRActive = false;
            LL_WARNS("Firedodo") << "Pre-tonemap DLSS-RR EvaluateFeature failed (NGX=0x"
                << std::hex << static_cast<std::uint32_t>(evalRes) << std::dec
                << ", seh=" << (evalException ? 1 : 0) << "); falling back to SR." << LL_ENDL;
            return false;
        }

        D3D12_RESOURCE_BARRIER uavOut = {};
        uavOut.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uavOut.UAV.pResource = rrReq->worldHdrOutput;
        sPreTonemapRrCmdList->ResourceBarrier(1u, &uavOut);

        D3D12_RESOURCE_BARRIER postBarriers[6] = {};
        UINT postCount = 0u;
        for (UINT i = 0u; i < preCount; ++i)
        {
            D3D12_RESOURCE_BARRIER& rev = postBarriers[postCount++];
            rev = preBarriers[i];
            std::swap(rev.Transition.StateBefore, rev.Transition.StateAfter);
            if (rev.Transition.pResource == rrReq->worldHdrOutput)
            {
                rev.Transition.StateAfter = rrReq->worldHdrOutputStateAfter;
            }
        }
        if (postCount > 0u)
        {
            sPreTonemapRrCmdList->ResourceBarrier(postCount, postBarriers);
        }

        if (FAILED(sPreTonemapRrCmdList->Close()))
        {
            return false;
        }

        ID3D12CommandList* evalLists[1] = { sPreTonemapRrCmdList };
        queue12->ExecuteCommandLists(1u, evalLists);
        if (mD3D12FenceValue < UINT64_MAX - 1u)
        {
            ++mD3D12FenceValue;
            (void)queue12->Signal(fence12, mD3D12FenceValue);
            sPreTonemapRrAllocFence[evalSlot] = mD3D12FenceValue;
        }
        sPreTonemapRrAllocSlot = (evalSlot + 1u) % 4u;
        mDLSSRREvaluationCount++;
        sNativeCutoverDlssOwner.lastEvaluatedFeature = mDLSSFeature;
        sNativeCutoverDlssOwner.resetPending = false;
        mDLSSResetPending = false;
        mDLSSRRActive = true;
        sPreTonemapDlssRrSucceededThisFrame = true;
        return true;
    }

    // This experimental pass runs after world post-processing and has no
    // consumer for its reconstructed reflection in the presented HDR image.
    mDLSSRRActive = false;
    const bool isFullCutover = firedodoIsNativeD3D12FullCutoverActive();
    const bool worldStartedRr = tActiveBridgeRenderPacket
        ? tActiveBridgeRenderPacket->camera.worldStarted
        : (LLStartUp::getStartupState() >= STATE_STARTED);
    if (isFullCutover && !worldStartedRr)
    {
        return false;
    }
    if (!mD3D12SwapChainActive)
    {
        return false;
    }
    const bool rrSnapshotPass = tActiveBridgeRenderPacket
        ? (tActiveBridgeRenderPacket->camera.cubeSnapshot ||
           tActiveBridgeRenderPacket->camera.snapshot ||
           tActiveBridgeRenderPacket->camera.reflectionRender ||
           tActiveBridgeRenderPacket->camera.shadowRender ||
           tActiveBridgeRenderPacket->camera.impostorRender ||
           tActiveBridgeRenderPacket->camera.renderingHUDs ||
           (!isFullCutover && tActiveBridgeRenderPacket->camera.curCameraId != static_cast<std::uint32_t>(LLViewerCamera::CAMERA_WORLD)))
        : (gCubeSnapshot || gSnapshot || LLPipeline::sReflectionRender ||
           LLPipeline::sShadowRender || LLPipeline::sImpostorRender || LLPipeline::sRenderingHUDs ||
           (!isFullCutover && LLViewerCamera::sCurCameraID != LLViewerCamera::CAMERA_WORLD));
    if (rrSnapshotPass)
    {
        return false;
    }
    if (!isDLSSRREnabled() || mNGXCleanupFailed || !mD3D12Device || !mD3D12Queue || !mD3D12CommandList ||
        !nvsdk_ngx_d3d12_evaluatefeature)
    {
        return false;
    }

    const NativeCutoverGBufferAndVelocitySnapshot nativeGBuf = queryActiveNativeCutoverGBufferAndVelocity();

    U32 w = mRTTexWidth;
    U32 h = mRTTexHeight;
    if (w < 64 || h < 64)
    {
        if (nativeGBuf.valid)
        {
            w = nativeGBuf.width;
            h = nativeGBuf.height;
        }
        else if (pack.mDepthBuffer)
        {
            w = static_cast<U32>(pack.mDepthBuffer->getWidth());
            h = static_cast<U32>(pack.mDepthBuffer->getHeight());
        }
    }
    if (w < 64 || h < 64)
    {
        return false;
    }

    const bool nativeExtentMatch =
        nativeGBuf.valid &&
        nativeGBuf.width == w &&
        nativeGBuf.height == h;
    auto* proof = firedodo_rr::currentGuideProofForTest();
    const auto earlyPixelJitter = firedodo_dlss::projectionJitterToPixels(
        pack.mCameraJitter.mV[0], pack.mCameraJitter.mV[1],
        static_cast<int>(w), static_cast<int>(h));
    if (isFullCutover)
    {
        const bool fresh = firedodo_rr::sameSubmittedFrame(
            pack.mNativeRrWorldSubmission, nativeGBuf.worldSubmission, nativeGBuf.guideSubmission,
            mNativeRrReflectionSubmission);
        if (FiredodoNativeRrJitterProof* const jp = firedodoExchangeRrJitterProofForTest(nullptr))
        {
            (void)firedodoExchangeRrJitterProofForTest(jp);
            jp->valid = nativeExtentMatch;
            jp->gateFresh = fresh;
            jp->packCameraJitterX = pack.mCameraJitter.mV[0];
            jp->packCameraJitterY = pack.mCameraJitter.mV[1];
            jp->rrPixelJitterX = earlyPixelJitter[0];
            jp->rrPixelJitterY = earlyPixelJitter[1];
            jp->width = w;
            jp->height = h;
        }
        if (proof)
        {
            proof->gateVisited = true;
            proof->freshnessMatched = fresh;
            proof->requested = pack.mNativeRrWorldSubmission;
            proof->world = nativeGBuf.worldSubmission;
            proof->guides = nativeGBuf.guideSubmission;
            proof->reflection = mNativeRrReflectionSubmission;
            proof->width = nativeGBuf.width;
            proof->height = nativeGBuf.height;
        }
        if (!nativeExtentMatch || !nativeGBuf.depthRes || !nativeGBuf.motionVectorsRes ||
            !nativeGBuf.normalRoughnessRes || !fresh)
        {
            return false;
        }
    }

    ID3D12Resource* reflRes = reinterpret_cast<ID3D12Resource*>(
        mRTReflectionSharedD3D12 ? mRTReflectionSharedD3D12 : (isFullCutover ? nullptr : mColorSourceD3D12));
    if (!reflRes)
    {
        return false;
    }
    if (!mDLSSRRInitialized && !initDLSSRR())
    {
        return false;
    }

    if (!allocateDLSSRRResources(w, h))
    {
        return false;
    }

    ID3D12Resource* outRes = reinterpret_cast<ID3D12Resource*>(mDLSSRROutputD3D12);
    if (!outRes || !mDLSSRRFeature || !mDLSSRRParameters)
    {
        return false;
    }
    const auto reflectionDesc = reflRes->GetDesc();
    const auto outputDesc = outRes->GetDesc();
    if (reflectionDesc.Dimension != outputDesc.Dimension || reflectionDesc.Format != outputDesc.Format ||
        reflectionDesc.Width != outputDesc.Width || reflectionDesc.Height != outputDesc.Height ||
        reflectionDesc.MipLevels != outputDesc.MipLevels || reflectionDesc.DepthOrArraySize != outputDesc.DepthOrArraySize ||
        reflectionDesc.SampleDesc.Count != outputDesc.SampleDesc.Count ||
        reflectionDesc.SampleDesc.Quality != outputDesc.SampleDesc.Quality)
    {
        return false;
    }

    const bool useNativeDepth = nativeExtentMatch && nativeGBuf.depthRes != nullptr;
    const bool useNativeMotionVectors = nativeExtentMatch && nativeGBuf.motionVectorsRes != nullptr;
    const bool useNativeNormalRoughness = nativeExtentMatch && nativeGBuf.normalRoughnessRes != nullptr;

    ID3D12Resource* depthRes = useNativeDepth ? nativeGBuf.depthRes : nullptr;
    ID3D12Resource* mvecRes = useNativeMotionVectors ? nativeGBuf.motionVectorsRes : nullptr;
    ID3D12Resource* normalRoughnessRes = useNativeNormalRoughness
        ? nativeGBuf.normalRoughnessRes
        : nullptr;
    if (!depthRes || !mvecRes)
    {
        return false;
    }

    if (proof) proof->sdkSetupReached = true;
    auto* params = reinterpret_cast<NVSDK_NGX_Parameter*>(mDLSSRRParameters);
    const auto pixelJitter = firedodo_dlss::projectionJitterToPixels(
        pack.mCameraJitter.mV[0], pack.mCameraJitter.mV[1],
        static_cast<int>(w), static_cast<int>(h));

    params->Set(NVSDK_NGX_Parameter_Color, reflRes);
    params->Set(NVSDK_NGX_Parameter_Output, outRes);
    params->Set(NVSDK_NGX_Parameter_Depth, depthRes);
    params->Set(NVSDK_NGX_Parameter_MotionVectors, mvecRes);
    params->Set(NVSDK_NGX_Parameter_GBuffer_Normals, normalRoughnessRes);
    params->Set(NVSDK_NGX_Parameter_GBuffer_Roughness, normalRoughnessRes);
    params->Set(NVSDK_NGX_Parameter_Reset, pack.mResetHistory ? 1 : 0);
    params->Set(NVSDK_NGX_Parameter_Jitter_Offset_X, pixelJitter[0]);
    params->Set(NVSDK_NGX_Parameter_Jitter_Offset_Y, pixelJitter[1]);
    params->Set(NVSDK_NGX_Parameter_MV_Scale_X, nativeGBuf.mvScaleX);
    params->Set(NVSDK_NGX_Parameter_MV_Scale_Y, nativeGBuf.mvScaleY);
    params->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width, static_cast<unsigned int>(w));
    params->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height, static_cast<unsigned int>(h));
    params->Set(NVSDK_NGX_Parameter_DLSS_Pre_Exposure, 1.0f);
    params->Set(NVSDK_NGX_Parameter_DLSS_Exposure_Scale, 1.0f);

    bool rrUsedAuxAlloc = false;
    S32 rrAllocSlotIdx = 0;
    bool rrReusedAlloc = false;
    ID3D12CommandAllocator* alloc = acquireRtxPresentFrameCommandAllocator(
        mD3D12Allocators,
        mD3D12FrameSlot,
        mD3D12Fence,
        mD3D12FenceEvent,
        rrUsedAuxAlloc,
        rrAllocSlotIdx,
        rrReusedAlloc);
    (void)rrReusedAlloc;
    if (!alloc)
    {
        return false;
    }
    ID3D12GraphicsCommandList* list = reinterpret_cast<ID3D12GraphicsCommandList*>(mD3D12CommandList);
    if (FAILED(list->Reset(alloc, nullptr)))
    {
        return false;
    }

    // 1. Transition resources for DLSS-RR evaluation
    D3D12_RESOURCE_BARRIER preBarriers[5] = {};
    UINT preCount = 0u;
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 5u, reflRes,
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 5u, outRes,
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 5u, depthRes,
        useNativeDepth ? kNativeCutoverDepthSteadyState : D3D12_RESOURCE_STATE_COMMON,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    appendUniqueTransitionBarrier(
        preBarriers, preCount, 5u, mvecRes,
        useNativeMotionVectors ? kNativeCutoverSrvSteadyState : D3D12_RESOURCE_STATE_COMMON,
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if (normalRoughnessRes)
    {
        appendUniqueTransitionBarrier(
            preBarriers, preCount, 5u, normalRoughnessRes,
            kNativeCutoverSrvSteadyState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    }
    if (preCount > 0u)
    {
        list->ResourceBarrier(preCount, preBarriers);
    }

    const int evalRes = safe_ngx_d3d12_evaluate_feature(
        nvsdk_ngx_d3d12_evaluatefeature, firedodo_streamline::nativeInterface(list).get(), mDLSSRRFeature, params, nullptr);
    if (!isNGXSuccess(evalRes))
    {
        (void)list->Close();
        return false;
    }

    // 2. Restore exact steady-state resource states for all bound inputs/outputs
    emitReverseTransitionBarriers(list, preBarriers, preCount);

    // Copy validated output into the experimental reflection resource.
    D3D12_RESOURCE_BARRIER copyBarriers[2] = {};
    UINT copyCount = 0u;
    appendUniqueTransitionBarrier(copyBarriers, copyCount, 2u, reflRes,
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
    appendUniqueTransitionBarrier(copyBarriers, copyCount, 2u, outRes,
        D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->ResourceBarrier(copyCount, copyBarriers);
    list->CopyResource(reflRes, outRes);
    emitReverseTransitionBarriers(list, copyBarriers, copyCount);

    if (FAILED(list->Close()))
    {
        return false;
    }

    ID3D12CommandList* lists[] = { list };
    reinterpret_cast<ID3D12CommandQueue*>(mD3D12Queue)->ExecuteCommandLists(1, lists);
    recordRtxPresentFrameCommandAllocatorFence(
        rrUsedAuxAlloc, rrAllocSlotIdx, mD3D12Queue, mD3D12Fence, mD3D12FenceValue);
    publishClosedRtxPresentFrameCommandAllocator(alloc, rrUsedAuxAlloc, rrAllocSlotIdx);

    mDLSSRREvaluationCount++;
    return true;
#endif
}

bool firedodoEvaluateNativeD3D12DlssRrPreTonemap(
    ID3D12Resource* worldHdrInput,
    D3D12_RESOURCE_STATES worldHdrInputState,
    ID3D12Resource* worldHdrOutput,
    D3D12_RESOURCE_STATES worldHdrOutputStateBefore,
    D3D12_RESOURCE_STATES worldHdrOutputStateAfter,
    ID3D12Resource* depthInput,
    D3D12_RESOURCE_STATES depthInputState,
    ID3D12Resource* velocityInput,
    D3D12_RESOURCE_STATES velocityInputState,
    ID3D12Resource* diffuseAlbedoGuide,
    ID3D12Resource* specularAlbedoGuide,
    ID3D12Resource* normalRoughnessGuide,
    std::uint32_t renderWidth,
    std::uint32_t renderHeight,
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    float mvScaleX,
    float mvScaleY,
    float jitterOffsetPxX,
    float jitterOffsetPxY,
    bool resetHistory,
    const float* worldToViewColVec16,
    const float* viewToClipColVec16,
    ID3D12Resource* exposureInput,
    D3D12_RESOURCE_STATES exposureInputState,
    float exposureScale,
    ID3D12Resource* reactiveMaskInput,
    D3D12_RESOURCE_STATES reactiveMaskInputState,
    ID3D12Resource* hitDistanceGuide) noexcept
{
    FiredodoRenderBridge* bridge = FiredodoRenderBridge::getExistingInstance();
    if (!bridge)
    {
        return false;
    }
    NativeDlssRrPreTonemapRequest req{};
    req.worldHdrInput = worldHdrInput;
    req.worldHdrInputState = worldHdrInputState;
    req.worldHdrOutput = worldHdrOutput;
    req.worldHdrOutputStateBefore = worldHdrOutputStateBefore;
    req.worldHdrOutputStateAfter = worldHdrOutputStateAfter;
    req.depthInput = depthInput;
    req.depthInputState = depthInputState;
    req.velocityInput = velocityInput;
    req.velocityInputState = velocityInputState;
    req.diffuseAlbedoGuide = diffuseAlbedoGuide;
    req.specularAlbedoGuide = specularAlbedoGuide;
    req.normalRoughnessGuide = normalRoughnessGuide;
    req.hitDistanceGuide = hitDistanceGuide;
    req.exposureInput = exposureInput;
    req.exposureInputState = exposureInputState;
    req.exposureScale = exposureScale;
    req.reactiveMaskInput = reactiveMaskInput;
    req.reactiveMaskInputState = reactiveMaskInputState;
    req.renderWidth = renderWidth;
    req.renderHeight = renderHeight;
    req.outputWidth = outputWidth;
    req.outputHeight = outputHeight;
    req.mvScaleX = mvScaleX;
    req.mvScaleY = mvScaleY;
    req.jitterOffsetPxX = jitterOffsetPxX;
    req.jitterOffsetPxY = jitterOffsetPxY;
    req.resetHistory = resetHistory;
    if (worldToViewColVec16 != nullptr && viewToClipColVec16 != nullptr)
    {
        bool allFinite = true;
        // Firedodo uses column-vector (M * v) matrices; NGX DLSS-D expects row-vector (v * M).
        for (int r = 0; r < 4; ++r)
        {
            for (int c = 0; c < 4; ++c)
            {
                const float wv = worldToViewColVec16[c * 4 + r];
                const float vc = viewToClipColVec16[c * 4 + r];
                if (!std::isfinite(wv) || !std::isfinite(vc))
                {
                    allFinite = false;
                }
                req.worldToViewRowVec[r * 4 + c] = wv;
                req.viewToClipRowVec[r * 4 + c] = vc;
            }
        }
        req.hasCameraMatrices = allFinite;
    }

    ScopedNativeDlssRrPreTonemapRequest guard(&req);
    Firedodo3DGuidancePack unusedPack{};
    return bridge->evaluateDLSSRR(unusedPack);
}

std::uint64_t firedodoQueryNgxDlssGpuVramBytes() noexcept
{
    const auto* bridge = FiredodoRenderBridge::getExistingInstance();
    if (!bridge || !bridge->hasActiveNgxDlssFeature())
    {
        return 0u;
    }
    return firedodo_d3d12_rtx::sNgxDlssVramBytesAtomic.load(std::memory_order_relaxed);
}

std::uint64_t firedodoQuerySwapChainGpuVramBytes() noexcept
{
    const auto* bridge = FiredodoRenderBridge::getExistingInstance();
    if (!bridge || !bridge->isD3D12SwapChainActive())
    {
        return 0u;
    }
    const U64 w = static_cast<U64>(bridge->getNativeSwapChainWidth());
    const U64 h = static_cast<U64>(bridge->getNativeSwapChainHeight());
    const U64 bufs = static_cast<U64>(bridge->getNativeSwapChainAllocatedBufferCount());
    if (w == 0u || h == 0u || bufs == 0u)
    {
        return 0u;
    }
    const DXGI_FORMAT fmt = static_cast<DXGI_FORMAT>(bridge->getNativeSwapChainFormat());
    const U64 bpp = (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) ? 8ull : 4ull;
    return w * h * bufs * bpp;
}
