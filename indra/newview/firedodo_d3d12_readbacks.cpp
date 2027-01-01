// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_readbacks.cpp
 * @brief Present target / depth target readbacks and offscreen snapshot frame entrypoints (M3b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_readbacks_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_d3d12_login_media_gpu.h"
#include "llappviewer.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>

bool firedodoReadbackNativeD3D12PresentTargetRGB8(
    U32 xOffset, U32 yOffset, U32 width, U32 height, std::uint8_t* dstRgbPixels, U32 dstRowStridePixels) noexcept;
extern bool gCubeSnapshot;
extern bool firedodoIsNativeRtxBudgetSuppressed() noexcept;
extern void firedodoResetDxrRestirHistoryForSnapshot() noexcept;
extern bool firedodoIsSnapshotThumbnailPass() noexcept;

void firedodo_d3d12_login_media::captureComposed(U64 presentCount, U32 width, U32 height) noexcept
{
    (void)presentCount;
    (void)width;
    (void)height;
}

static bool readbackNativeD3D12PresentTargetRGB8Locked(
    FiredodoD3D12NativeCutoverState& st,
    U32 xOffset,
    U32 yOffset,
    U32 width,
    U32 height,
    std::uint8_t* dstRgbPixels,
    U32 dstRowStridePixels) noexcept
{
    if (!dstRgbPixels || width == 0u || height == 0u)
    {
        return false;
    }
    ID3D12Resource* const srcTarget =
        (!sLastFrameDirectSwapChainComposite.load(std::memory_order_relaxed) &&
         st.directPresentCompositeD3D12)
            ? st.directPresentCompositeD3D12
            : st.directPresentTargetD3D12;
    if (!st.directPresentDevice ||
        !st.directPresentQueue ||
        !st.directPresentFence ||
        !srcTarget ||
        !st.directPresentCmdAlloc[0])
    {
        return false;
    }

    if (firedodoUiCoreIsDeviceRemoved(st.directPresentDevice, st.directPresentFence) ||
        st.directPresentFenceValue >= UINT64_MAX - 1u) return false;
    if (st.directPresentSubmissionUnfenced &&
        !firedodoUiCoreDrainQueueLocked(st, "snapshot-unfenced-recovery")) return false;
    if (st.directPresentFenceValue >= UINT64_MAX - 1u) return false;
    if (!firedodoUiCoreWaitForFenceLocked(st.directPresentFence, st.directPresentFenceEvent,
            st.directPresentFenceValue, "snapshot-before-reset")) return false;
    // A prior timed-out snapshot is retired before another buffer is allocated.
    firedodoUiCoreRetireDeferredResourcesLocked(st, st.directPresentFence->GetCompletedValue());
    try
    {
        st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + 1u);
    }
    catch (...)
    {
        return false; // Reserve failure occurs before any new GPU submission.
    }

    const D3D12_RESOURCE_DESC texDesc = srcTarget->GetDesc();
    const U32 texW = static_cast<U32>(texDesc.Width);
    const U32 texH = static_cast<U32>(texDesc.Height);
    if (texW == 0u || texH == 0u)
    {
        return false;
    }

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT numRows = 0u;
    UINT64 rowSizeInBytes = 0u;
    UINT64 totalBytes = 0u;
    st.directPresentDevice->GetCopyableFootprints(
        &texDesc,
        0u,
        1u,
        0u,
        &footprint,
        &numRows,
        &rowSizeInBytes,
        &totalBytes);
    if (totalBytes == 0u)
    {
        return false;
    }

    D3D12_HEAP_PROPERTIES heapProps = {};
    heapProps.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bufDesc = {};
    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width = totalBytes;
    bufDesc.Height = 1u;
    bufDesc.DepthOrArraySize = 1u;
    bufDesc.MipLevels = 1u;
    bufDesc.Format = DXGI_FORMAT_UNKNOWN;
    bufDesc.SampleDesc.Count = 1u;
    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ID3D12Resource* readbackBuf = nullptr;
    if (FAILED(st.directPresentDevice->CreateCommittedResource(
            &heapProps,
            D3D12_HEAP_FLAG_NONE,
            &bufDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&readbackBuf))) ||
        !readbackBuf)
    {
        return false;
    }
    (void)readbackBuf->SetName(L"Firedodo_SnapshotColorReadback");

    if (!firedodoCoreResetDirectNativeCommandListLocked(st, 0u))
    {
        readbackBuf->Release();
        return false;
    }
    ID3D12GraphicsCommandList* cmdList = st.directPresentCmdList;

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = srcTarget;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    cmdList->ResourceBarrier(1u, &barrier);

    D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
    dstLoc.pResource = readbackBuf;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint = footprint;

    D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
    srcLoc.pResource = srcTarget;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = 0u;
    cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
    cmdList->ResourceBarrier(1u, &barrier);

    const HRESULT closeHr = cmdList->Close();
    firedodoCoreSetDirectNativeCmdListOpen(false);
    if (FAILED(closeHr))
    {
        readbackBuf->Release();
        return false;
    }

    ID3D12CommandList* lists[] = {cmdList};
    st.directPresentQueue->ExecuteCommandLists(1u, lists);
    st.directPresentSubmissionUnfenced = true;
    const U64 sigVal = ++st.directPresentFenceValue;
    st.directPresentSlotFenceValues[0] = sigVal;
    const bool signaled = SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, sigVal));
    if (signaled) st.directPresentSubmissionUnfenced = false;
    if (!signaled || !firedodoUiCoreWaitForFenceLocked(st.directPresentFence,
            st.directPresentFenceEvent, sigVal, "snapshot-readback"))
    {
        if (firedodoUiCoreIsDeviceRemoved(st.directPresentDevice, st.directPresentFence))
        {
            readbackBuf->Release(); // Confirmed device removal cancels GPU use.
        }
        else
        {
            // A later accepted tail on this same queue also covers this copy,
            // including the case where its original Signal failed.
            st.deferredReleaseQueue.push_back({readbackBuf, sigVal, static_cast<U64>(totalBytes)});
        }
        return false;
    }

    void* mapped = nullptr;
    D3D12_RANGE readRange = {0u, static_cast<SIZE_T>(totalBytes)};
    if (FAILED(readbackBuf->Map(0u, &readRange, &mapped)) || !mapped)
    {
        readbackBuf->Release();
        return false;
    }

    const auto* srcBase = static_cast<const std::uint8_t*>(mapped) + footprint.Offset;
    const U32 rowPitch = footprint.Footprint.RowPitch;
    const bool isBgra =
        (texDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
         texDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
         texDesc.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS);
    const bool isRgb10A2 =
        (texDesc.Format == DXGI_FORMAT_R10G10B10A2_UNORM ||
         texDesc.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS);
    const bool isRgba16F =
        (texDesc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ||
         texDesc.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS);
    const U32 effRowStride = (dstRowStridePixels >= width) ? dstRowStridePixels : width;

    auto fp16ToFloat = [](std::uint16_t h) noexcept -> float {
        const std::uint32_t sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
        const std::uint32_t exp = (h >> 10) & 0x1Fu;
        const std::uint32_t mant = h & 0x03FFu;
        std::uint32_t bits = 0u;
        if (exp == 0u)
        {
            if (mant == 0u)
            {
                bits = sign;
            }
            else
            {
                std::uint32_t m = mant;
                std::int32_t e = -14;
                while ((m & 0x0400u) == 0u)
                {
                    m <<= 1;
                    --e;
                }
                m &= 0x03FFu;
                bits = sign | (static_cast<std::uint32_t>(e + 127) << 23) | (m << 13);
            }
        }
        else if (exp == 31u)
        {
            bits = sign | 0x7F800000u | (mant << 13);
        }
        else
        {
            bits = sign | ((exp + 112u) << 23) | (mant << 13);
        }
        float out = 0.0f;
        std::memcpy(&out, &bits, sizeof(float));
        return out;
    };
    auto linearToSrgb8 = [](float v) noexcept -> std::uint8_t {
        if (!std::isfinite(v) || v <= 0.0f) return 0u;
        const float c = std::min(v, 1.0f);
        const float s = (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
        return static_cast<std::uint8_t>(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
    };

    const bool decodeHdr10Pq = isRgb10A2 && st.directPresentHdr10Active;
    const float hdrPaperWhiteNits = std::clamp(st.directPresentHdrPaperWhiteNits, 80.0f, 400.0f);
    const float hdrInvPaperWhite = 1.0f / hdrPaperWhiteNits;
    const float hdrPeakRatio = std::max(
        1.25f, std::clamp(st.directPresentHdrPeakNits, 400.0f, 10000.0f) * hdrInvPaperWhite);

    static const std::array<float, 1024> sPq10ToNitsLut = []() noexcept {
        std::array<float, 1024> lut{};
        constexpr double m1 = 2610.0 / 16384.0;
        constexpr double m2 = (2523.0 / 4096.0) * 128.0;
        constexpr double c1 = 3424.0 / 4096.0;
        constexpr double c2 = (2413.0 / 4096.0) * 32.0;
        constexpr double c3 = (2392.0 / 4096.0) * 32.0;
        for (std::size_t i = 0u; i < 1024u; ++i)
        {
            const double p = static_cast<double>(i) / 1023.0;
            const double pPow = std::pow(p, 1.0 / m2);
            const double num = std::max(pPow - c1, 0.0);
            const double den = std::max(c2 - c3 * pPow, 1e-12);
            lut[i] = static_cast<float>(10000.0 * std::pow(num / den, 1.0 / m1));
        }
        return lut;
    }();
    static const std::array<std::uint8_t, 4096> sLinearToSrgb8Lut = []() noexcept {
        std::array<std::uint8_t, 4096> lut{};
        for (std::size_t i = 0u; i < 4096u; ++i)
        {
            const float c = static_cast<float>(i) / 4095.0f;
            const float s = (c <= 0.0031308f)
                ? (c * 12.92f)
                : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
            lut[i] = static_cast<std::uint8_t>(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
        }
        return lut;
    }();
    auto applyHdrReadbackKnee = [hdrPeakRatio](float v) noexcept -> float {
        constexpr float kKnee = 0.85f;
        if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
        if (v <= kKnee) return v;
        const float spanIn = std::max(hdrPeakRatio - kKnee, 0.25f);
        constexpr float kSpanOut = 1.0f - kKnee;
        const float d = v - kKnee;
        const float c = std::max(0.0f, (spanIn - kSpanOut) / (spanIn * kSpanOut));
        return std::min(1.0f, kKnee + d / (1.0f + c * d));
    };

    for (U32 outY = 0u; outY < height; ++outY)
    {
        const U32 glY = yOffset + outY;
        const U32 srcY = (glY < texH) ? ((texH - 1u) - glY) : 0u;
        const std::uint8_t* srcRow = srcBase + static_cast<std::size_t>(srcY) * rowPitch;
        std::uint8_t* dstRow = dstRgbPixels + static_cast<std::size_t>(outY) * effRowStride * 3u;
        for (U32 outX = 0u; outX < width; ++outX)
        {
            const U32 srcX = std::min<U32>(xOffset + outX, texW - 1u);
            if (isRgba16F)
            {
                std::uint16_t rgba16[4]{};
                std::memcpy(rgba16, srcRow + static_cast<std::size_t>(srcX) * 8u, 8u);
                dstRow[outX * 3u + 0u] = linearToSrgb8(fp16ToFloat(rgba16[0]));
                dstRow[outX * 3u + 1u] = linearToSrgb8(fp16ToFloat(rgba16[1]));
                dstRow[outX * 3u + 2u] = linearToSrgb8(fp16ToFloat(rgba16[2]));
            }
            else if (isRgb10A2)
            {
                std::uint32_t packed = 0u;
                std::memcpy(&packed, srcRow + static_cast<std::size_t>(srcX) * 4u, sizeof(std::uint32_t));
                const std::uint32_t r10 = packed & 0x3FFu;
                const std::uint32_t g10 = (packed >> 10) & 0x3FFu;
                const std::uint32_t b10 = (packed >> 20) & 0x3FFu;
                if (decodeHdr10Pq)
                {
                    const float rNits = sPq10ToNitsLut[r10];
                    const float gNits = sPq10ToNitsLut[g10];
                    const float bNits = sPq10ToNitsLut[b10];
                    // Rec.2020 -> Rec.709 linear nits, normalized to BT.2408 paper-white (203 nits)
                    const float r709 = ( 1.6604910f * rNits - 0.5876411f * gNits - 0.0728499f * bNits) * hdrInvPaperWhite;
                    const float g709 = (-0.1245505f * rNits + 1.1328999f * gNits - 0.0083494f * bNits) * hdrInvPaperWhite;
                    const float b709 = (-0.0181508f * rNits - 0.1005789f * gNits + 1.1187297f * bNits) * hdrInvPaperWhite;
                    const U32 ri = static_cast<U32>(applyHdrReadbackKnee(r709) * 4095.0f + 0.5f);
                    const U32 gi = static_cast<U32>(applyHdrReadbackKnee(g709) * 4095.0f + 0.5f);
                    const U32 bi = static_cast<U32>(applyHdrReadbackKnee(b709) * 4095.0f + 0.5f);
                    dstRow[outX * 3u + 0u] = sLinearToSrgb8Lut[std::min<U32>(ri, 4095u)];
                    dstRow[outX * 3u + 1u] = sLinearToSrgb8Lut[std::min<U32>(gi, 4095u)];
                    dstRow[outX * 3u + 2u] = sLinearToSrgb8Lut[std::min<U32>(bi, 4095u)];
                }
                else
                {
                    dstRow[outX * 3u + 0u] = static_cast<std::uint8_t>((r10 * 255u + 511u) / 1023u);
                    dstRow[outX * 3u + 1u] = static_cast<std::uint8_t>((g10 * 255u + 511u) / 1023u);
                    dstRow[outX * 3u + 2u] = static_cast<std::uint8_t>((b10 * 255u + 511u) / 1023u);
                }
            }
            else
            {
                const std::uint8_t* sp = srcRow + static_cast<std::size_t>(srcX) * 4u;
                if (isBgra)
                {
                    dstRow[outX * 3u + 0u] = sp[2];
                    dstRow[outX * 3u + 1u] = sp[1];
                    dstRow[outX * 3u + 2u] = sp[0];
                }
                else
                {
                    dstRow[outX * 3u + 0u] = sp[0];
                    dstRow[outX * 3u + 1u] = sp[1];
                    dstRow[outX * 3u + 2u] = sp[2];
                }
            }
        }
    }

    D3D12_RANGE emptyWritten = {0u, 0u};
    readbackBuf->Unmap(0u, &emptyWritten);
    readbackBuf->Release();
    return true;
}

bool firedodoReadbackNativeD3D12PresentTargetRGB8(
    U32 xOffset, U32 yOffset, U32 width, U32 height, std::uint8_t* dstRgbPixels, U32 dstRowStridePixels) noexcept
{
    firedodoFlushRenderThread();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    return readbackNativeD3D12PresentTargetRGB8Locked(st, xOffset, yOffset, width, height, dstRgbPixels, dstRowStridePixels);
}

U64 firedodoNativeD3D12WorldSnapshotGeneration() noexcept
{
    if (!firedodoIsNativeD3D12FullCutoverActive()) return 0u;
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    return st.directPresentWorldStarted && st.directPresentTargetD3D12 ? st.gbufferPassesRecorded : 0u;
}

static bool renderSnapshotWithOptionalDxrLocked(
    FiredodoD3D12NativeCutoverState& st,
    U32 width,
    U32 height,
    bool allowOffscreenNativeUi) noexcept
{
    auto& bridge = FiredodoRenderBridge::getInstance();
    const U32 dxrTier = firedodoGetActiveDxrQualityTier();
    const bool dxrWantedForSnapshot =
        !gCubeSnapshot &&
        st.directPresentWorldStarted &&
        bridge.isDXREnabled() &&
        !firedodoIsNativeRtxBudgetSuppressed() &&
        (dxrTier >= 1u);

    if (!dxrWantedForSnapshot)
    {
        return ensureAndRenderDirectNativePresentTargetLocked(
            st, width, height, nullptr, allowOffscreenNativeUi, nullptr, nullptr);
    }

    struct SnapshotDxrBridgeCtx
    {
        float camPos[3] = {0.0f, 0.0f, 0.0f};
        float camFwd[3] = {0.0f, 1.0f, 0.0f};
        bool lastDispatchSucceeded = false;
    };
    SnapshotDxrBridgeCtx snapCtx{};
    snapCtx.camPos[0] = st.cameraOrigin[0];
    snapCtx.camPos[1] = st.cameraOrigin[1];
    snapCtx.camPos[2] = st.cameraOrigin[2];
    snapCtx.camFwd[0] = -st.viewMatrix[8];
    snapCtx.camFwd[1] = -st.viewMatrix[9];
    snapCtx.camFwd[2] = -st.viewMatrix[10];

    FiredodoDxrPrePostDispatch snapDxr{};
    snapDxr.context = &snapCtx;
    snapDxr.callback = [](void* rawCtx, uint64_t /*pendingWorldSub*/, ID3D12Resource** outReflectionTex) noexcept {
        if (outReflectionTex)
        {
            *outReflectionTex = nullptr;
        }
        auto* ctx = static_cast<SnapshotDxrBridgeCtx*>(rawCtx);
        if (!ctx)
        {
            return;
        }
        ctx->lastDispatchSucceeded = false;
        void* reflPtr = nullptr;
        if (FiredodoRenderBridge::getInstance().dispatchRayTracingForSnapshot(
                ctx->camPos, ctx->camFwd, &reflPtr) &&
            reflPtr != nullptr)
        {
            ctx->lastDispatchSucceeded = true;
            if (outReflectionTex)
            {
                *outReflectionTex = reinterpret_cast<ID3D12Resource*>(reflPtr);
            }
        }
    };

    // Reset temporal histories before and after snapshot accumulation so live viewport
    // or adjacent high-resolution tiles never bleed into each other, while accumulating
    // stratified Owen-Sobol PT/ReSTIR samples across static passes at full native resolution.
    auto& ng = nextGenState();
    ng.hasPrevCameraHistory = false;
    ng.dxrDenoiseHistoryValid = false;
    firedodoResetDxrRestirHistoryForSnapshot();

    const bool isThumbnailSnap = firedodoIsSnapshotThumbnailPass();
    const bool isTiledSnap =
        (LLViewerCamera::instanceExists() && LLViewerCamera::instance().getZoomFactor() > 1.0f) ||
        (std::fabs(st.projMatrix[2]) > 0.05f || std::fabs(st.projMatrix[6]) > 0.05f);
    const bool isHighResTarget = (static_cast<U64>(width) * static_cast<U64>(height)) >= 4000000ull;
    static LLCachedControl<U32> sDxrSnapSamplesCtrl(gSavedSettings, "RenderDXRSnapshotSamples", 16u);
    const U32 configuredPtSamples = std::clamp(static_cast<U32>(sDxrSnapSamplesCtrl), 4u, 32u);
    const U32 accumPasses = isThumbnailSnap
        ? 2u
        : ((dxrTier < 2u)
               ? 4u
               : (isTiledSnap
                      ? std::clamp(configuredPtSamples, 4u, 12u)
                      : configuredPtSamples));
    (void)isHighResTarget;
    U32 dxrSuccessPasses = 0u;
    bool ok = false;
    for (U32 pass = 0u; pass < accumPasses; ++pass)
    {
        if (LLAppViewer::instance())
        {
            LLAppViewer::instance()->pingMainloopTimeout("D3D12SnapshotPt");
        }
        const bool isFinalPass = (pass + 1u == accumPasses);
        snapCtx.lastDispatchSucceeded = false;
        bool dxrDispatched = false;
        ok = ensureAndRenderDirectNativePresentTargetLocked(
            st,
            width,
            height,
            nullptr,
            isFinalPass ? allowOffscreenNativeUi : false,
            &snapDxr,
            &dxrDispatched);
        if (!ok)
        {
            break;
        }
        const bool passDxrOk = dxrDispatched && snapCtx.lastDispatchSucceeded;
        if (passDxrOk)
        {
            ++dxrSuccessPasses;
        }
        if (pass == 0u && !passDxrOk)
        {
            if (!isFinalPass && allowOffscreenNativeUi)
            {
                ok = ensureAndRenderDirectNativePresentTargetLocked(
                    st, width, height, nullptr, true, nullptr, nullptr);
            }
            break;
        }
    }

    LL_INFOS("Firedodo") << "[D3D12SnapshotPt] w=" << width << " h=" << height
        << " tier=" << dxrTier << " passes=" << accumPasses
        << " dxrOk=" << dxrSuccessPasses << " ok=" << (ok ? 1 : 0) << LL_ENDL;

    ng.hasPrevCameraHistory = false;
    ng.dxrDenoiseHistoryValid = false;
    firedodoResetDxrRestirHistoryForSnapshot();
    return ok;
}

bool firedodoRenderFreshNativeD3D12WorldSnapshotRGB8(
    U64 previousGeneration, U32 width, U32 height, U32 xOffset, U32 yOffset,
    U32 cropWidth, U32 cropHeight, std::uint8_t* dstRgbPixels) noexcept
{
    if (!previousGeneration || previousGeneration == UINT64_MAX || width == 0u || height == 0u ||
        cropWidth == 0u || cropHeight == 0u || xOffset > width || yOffset > height ||
        cropWidth > width - xOffset || cropHeight > height - yOffset ||
        !dstRgbPixels || !firedodoIsNativeD3D12FullCutoverActive()) return false;

    firedodoFlushRenderThread();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    if (!st.directPresentWorldStarted || st.gbufferPassesRecorded != previousGeneration + 1u ||
        st.viewportWidth == 0u || st.viewportHeight == 0u ||
        st.viewportWidth > width + 4u || st.viewportHeight > height + 4u ||
        !st.directPresentTargetD3D12 || !st.directPresentDepthD3D12 || !st.directPresentShadowDepthD3D12) return false;

    const auto format = st.directPresentTargetD3D12->GetDesc().Format;
    const bool sdrWorldColor = format == DXGI_FORMAT_R8G8B8A8_TYPELESS &&
        st.directPresentTargetFormat == DXGI_FORMAT_R8G8B8A8_UNORM && firedodoCorePbrSdrColorTrialRequested();
    const bool hdrWorldColor = hdrWorldColorEnabled() && !sdrWorldColor;
    if (hdrWorldColor && !st.directPresentWorldHdrD3D12) return false;
    if (!sdrWorldColor && format != DXGI_FORMAT_R8G8B8A8_UNORM && format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
        format != DXGI_FORMAT_B8G8R8A8_UNORM && format != DXGI_FORMAT_B8G8R8A8_UNORM_SRGB &&
        format != DXGI_FORMAT_R10G10B10A2_UNORM && format != DXGI_FORMAT_R16G16B16A16_FLOAT) return false;

    // With no swapchain buffer, render the fresh world packet (with full PT/DXR accumulation when enabled).
    if (!renderSnapshotWithOptionalDxrLocked(st, width, height, false)) return false;
    return readbackNativeD3D12PresentTargetRGB8Locked(st, xOffset, yOffset, cropWidth, cropHeight, dstRgbPixels, cropWidth);
}

bool firedodoRenderOffscreenNativeD3D12SnapshotFrame(U32 width, U32 height) noexcept
{
    if (width == 0u || height == 0u || !firedodoIsNativeD3D12FullCutoverActive()) return false;
    if (sSuppressSwapChainPresentForSnapshot.load(std::memory_order_acquire))
    {
        nextGenState().wave3cSuppressedSwapChainPresentsTotal.fetch_add(1u, std::memory_order_relaxed);
    }
    firedodoFlushRenderThread();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    if (!st.directPresentDevice || !st.directPresentQueue) return false;
    return renderSnapshotWithOptionalDxrLocked(st, width, height, true);
}

bool firedodoReadbackNativeD3D12DepthTargetRGB8(
    std::uint8_t* dstRgb8OrRgba8,
    std::uint32_t width,
    std::uint32_t height,
    int channels,
    bool encode24Bit) noexcept
{
    if (!dstRgb8OrRgba8 || width == 0u || height == 0u || channels < 1 || channels > 4)
    {
        return false;
    }
    firedodoFlushRenderThread();
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    ID3D12Resource* const depthRes = st.directPresentDepthD3D12;
    if (!st.directPresentDevice ||
        !st.directPresentQueue ||
        !st.directPresentFence ||
        !depthRes ||
        !st.directPresentCmdAlloc[0])
    {
        return false;
    }
    if (firedodoUiCoreIsDeviceRemoved(st.directPresentDevice, st.directPresentFence) ||
        st.directPresentFenceValue >= UINT64_MAX - 1u)
    {
        return false;
    }
    if (st.directPresentSubmissionUnfenced &&
        !firedodoUiCoreDrainQueueLocked(st, "depth-snapshot-unfenced-recovery"))
    {
        return false;
    }
    if (st.directPresentFenceValue >= UINT64_MAX - 1u)
    {
        return false;
    }
    if (!firedodoUiCoreWaitForFenceLocked(
            st.directPresentFence,
            st.directPresentFenceEvent,
            st.directPresentFenceValue,
            "depth-snapshot-before-reset"))
    {
        return false;
    }
    firedodoUiCoreRetireDeferredResourcesLocked(st, st.directPresentFence->GetCompletedValue());
    try
    {
        st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + 1u);
    }
    catch (...)
    {
        return false;
    }

    D3D12_RESOURCE_DESC copyDesc = depthRes->GetDesc();
    const U32 depthW = static_cast<U32>(copyDesc.Width);
    const U32 depthH = static_cast<U32>(copyDesc.Height);
    if (depthW == 0u || depthH == 0u)
    {
        return false;
    }
    if (copyDesc.Format == DXGI_FORMAT_R32_TYPELESS || copyDesc.Format == DXGI_FORMAT_D32_FLOAT)
    {
        copyDesc.Format = DXGI_FORMAT_R32_FLOAT;
    }
    copyDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT numRows = 0u;
    UINT64 rowSizeInBytes = 0u;
    UINT64 totalBytes = 0u;
    st.directPresentDevice->GetCopyableFootprints(
        &copyDesc,
        0u,
        1u,
        0u,
        &footprint,
        &numRows,
        &rowSizeInBytes,
        &totalBytes);
    if (totalBytes == 0u)
    {
        return false;
    }

    D3D12_HEAP_PROPERTIES heapProps = {};
    heapProps.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bufDesc = {};
    bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bufDesc.Width = totalBytes;
    bufDesc.Height = 1u;
    bufDesc.DepthOrArraySize = 1u;
    bufDesc.MipLevels = 1u;
    bufDesc.Format = DXGI_FORMAT_UNKNOWN;
    bufDesc.SampleDesc.Count = 1u;
    bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ID3D12Resource* readbackBuf = nullptr;
    if (FAILED(st.directPresentDevice->CreateCommittedResource(
            &heapProps,
            D3D12_HEAP_FLAG_NONE,
            &bufDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,
            IID_PPV_ARGS(&readbackBuf))) ||
        !readbackBuf)
    {
        return false;
    }
    (void)readbackBuf->SetName(L"Firedodo_SnapshotDepthReadback");

    if (!firedodoCoreResetDirectNativeCommandListLocked(st, 0u))
    {
        readbackBuf->Release();
        return false;
    }
    ID3D12GraphicsCommandList* cmdList = st.directPresentCmdList;

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = depthRes;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    cmdList->ResourceBarrier(1u, &barrier);

    D3D12_TEXTURE_COPY_LOCATION dstLoc = {};
    dstLoc.pResource = readbackBuf;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLoc.PlacedFootprint = footprint;
    dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R32_FLOAT;

    D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
    srcLoc.pResource = depthRes;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLoc.SubresourceIndex = 0u;
    cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    cmdList->ResourceBarrier(1u, &barrier);

    const HRESULT closeHr = cmdList->Close();
    firedodoCoreSetDirectNativeCmdListOpen(false);
    if (FAILED(closeHr))
    {
        readbackBuf->Release();
        return false;
    }

    ID3D12CommandList* lists[] = {cmdList};
    st.directPresentQueue->ExecuteCommandLists(1u, lists);
    st.directPresentSubmissionUnfenced = true;
    const U64 sigVal = ++st.directPresentFenceValue;
    st.directPresentSlotFenceValues[0] = sigVal;
    const bool signaled = SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, sigVal));
    if (signaled) st.directPresentSubmissionUnfenced = false;
    if (!signaled || !firedodoUiCoreWaitForFenceLocked(
            st.directPresentFence,
            st.directPresentFenceEvent,
            sigVal,
            "depth-snapshot-readback"))
    {
        if (firedodoUiCoreIsDeviceRemoved(st.directPresentDevice, st.directPresentFence))
        {
            readbackBuf->Release();
        }
        else
        {
            st.deferredReleaseQueue.push_back({readbackBuf, sigVal, static_cast<U64>(totalBytes)});
        }
        return false;
    }

    void* mapped = nullptr;
    D3D12_RANGE readRange = {0u, static_cast<SIZE_T>(totalBytes)};
    if (FAILED(readbackBuf->Map(0u, &readRange, &mapped)) || !mapped)
    {
        readbackBuf->Release();
        return false;
    }

    const bool reverseZ = nativeMainReverseZTrialEnabled();
    float nearZ = 0.1f;
    float farZ = 512.0f;
    {
        const float zs = st.projMatrix[10];
        const float zo = st.projMatrix[11];
        if (std::isfinite(zs) && std::isfinite(zo) && std::fabs(zo) > 1e-6f)
        {
            if (reverseZ)
            {
                const float denomNear = 1.0f + zs;
                if (std::fabs(denomNear) > 1e-6f) nearZ = std::fabs(zo / denomNear);
                if (std::fabs(zs) > 1e-8f) farZ = std::fabs(zo / zs);
            }
            else
            {
                if (std::fabs(zs) > 1e-6f) nearZ = std::fabs(zo / zs);
                const float denomFar = 1.0f + zs;
                if (std::fabs(denomFar) > 1e-8f) farZ = std::fabs(zo / denomFar);
            }
        }
        nearZ = std::clamp(nearZ, 0.01f, 64.0f);
        farZ = std::max(farZ, nearZ + 1.0f);
    }

    const auto* srcBase = static_cast<const std::uint8_t*>(mapped) + footprint.Offset;
    const U32 rowPitch = footprint.Footprint.RowPitch;
    const bool exact1To1 = (depthW == width && depthH == height);
    const std::size_t chStride = static_cast<std::size_t>(channels);
    const float invDepthSpan = 1.0f / std::max(farZ - nearZ, 1e-3f);

    auto loadDepthAt = [&](U32 sx, U32 sy) noexcept -> float {
        const std::uint8_t* rowPtr = srcBase + static_cast<std::size_t>(sy) * rowPitch;
        float d = reverseZ ? 0.0f : 1.0f;
        std::memcpy(&d, rowPtr + static_cast<std::size_t>(sx) * sizeof(float), sizeof(float));
        return std::isfinite(d) ? std::clamp(d, 0.0f, 1.0f) : (reverseZ ? 0.0f : 1.0f);
    };

    for (U32 outY = 0u; outY < height; ++outY)
    {
        std::uint8_t* dstRow = dstRgb8OrRgba8 + static_cast<std::size_t>(outY) * width * chStride;
        const U32 topDownOutY = (height - 1u) - outY;
        for (U32 outX = 0u; outX < width; ++outX)
        {
            float rawD = reverseZ ? 0.0f : 1.0f;
            if (exact1To1)
            {
                rawD = loadDepthAt(outX, topDownOutY);
            }
            else
            {
                const float u = (static_cast<float>(outX) + 0.5f) / static_cast<float>(width);
                const float v = (static_cast<float>(topDownOutY) + 0.5f) / static_cast<float>(height);
                const float sxF = u * static_cast<float>(depthW) - 0.5f;
                const float syF = v * static_cast<float>(depthH) - 0.5f;
                const int bx = static_cast<int>(std::floor(sxF));
                const int by = static_cast<int>(std::floor(syF));
                const U32 x0 = static_cast<U32>(std::clamp(bx, 0, static_cast<int>(depthW) - 1));
                const U32 x1 = static_cast<U32>(std::clamp(bx + 1, 0, static_cast<int>(depthW) - 1));
                const U32 y0 = static_cast<U32>(std::clamp(by, 0, static_cast<int>(depthH) - 1));
                const U32 y1 = static_cast<U32>(std::clamp(by + 1, 0, static_cast<int>(depthH) - 1));
                const float d00 = loadDepthAt(x0, y0);
                const float d10 = loadDepthAt(x1, y0);
                const float d01 = loadDepthAt(x0, y1);
                const float d11 = loadDepthAt(x1, y1);
                rawD = reverseZ
                    ? std::max(std::max(d00, d10), std::max(d01, d11))
                    : std::min(std::min(d00, d10), std::min(d01, d11));
            }

            float zLin = farZ;
            if (reverseZ)
            {
                if (rawD > 1e-6f)
                {
                    zLin = (nearZ * farZ) / std::max(nearZ + rawD * (farZ - nearZ), 1e-6f);
                }
            }
            else
            {
                if (rawD < 0.999999f)
                {
                    zLin = (nearZ * farZ) / std::max(farZ - rawD * (farZ - nearZ), 1e-6f);
                }
            }
            const float normDepth = std::clamp((zLin - nearZ) * invDepthSpan, 0.0f, 1.0f);
            std::uint8_t* px = dstRow + static_cast<std::size_t>(outX) * chStride;
            if (encode24Bit && channels >= 3)
            {
                // Match Firestorm FIRE-15667 24-bit linear depth encoding: near=0 (black), far=16777215 (white).
                const std::uint32_t rgb24 = static_cast<std::uint32_t>(
                    std::clamp(static_cast<double>(normDepth) * 16777215.0 + 0.5, 0.0, 16777215.0));
                px[0] = static_cast<std::uint8_t>((rgb24 >> 16u) & 0xFFu);
                px[1] = static_cast<std::uint8_t>((rgb24 >> 8u) & 0xFFu);
                px[2] = static_cast<std::uint8_t>(rgb24 & 0xFFu);
                if (channels >= 4) px[3] = 255u;
            }
            else
            {
                // Match Firestorm / SL 8-bit linear depth encoding: near=0 (black), far=255 (white).
                const std::uint8_t gray = static_cast<std::uint8_t>(
                    std::clamp(normDepth * 255.0f + 0.5f, 0.0f, 255.0f));
                px[0] = gray;
                if (channels >= 2) px[1] = gray;
                if (channels >= 3) px[2] = gray;
                if (channels >= 4) px[3] = 255u;
            }
        }
    }

    D3D12_RANGE emptyWritten = {0u, 0u};
    readbackBuf->Unmap(0u, &emptyWritten);
    readbackBuf->Release();
    nextGenState().wave3cDepthSnapshotReadbacksTotal.fetch_add(1u, std::memory_order_relaxed);
    return true;
}

