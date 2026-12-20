// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_dxr_and_skin_queries.cpp
 * @brief Skinning packet publish + GBuffer/FrameGen/DXR/RR/Phase11/StreamingV2/MipFeedback query APIs (M3c).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_dxr_and_skin_queries_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_d3d12_arenas_internal.h"
#include "firedodo_rr_guide_probe.h"
#include "firedodo_dxr_quality_tier.h"
#include "llviewercontrol.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

void firedodoPublishDirectNativeGpuSkinAndVelocityPacket(
    std::uint64_t riggedArenaGeneration,
    std::uint32_t riggedArenaTotalBindVerts,
    std::uint32_t riggedArenaTotalIndices,
    const void* deltaBindVerts64,
    std::uint32_t deltaBindVertCount,
    const std::uint32_t* deltaRiggedIndices,
    std::uint32_t deltaRiggedIndexCount,
    const std::uint32_t* skinJobs8xU32,
    std::uint32_t skinJobCount,
    std::uint32_t totalSkinnedOutputVerts,
    const float* currBonePaletteFloat4,
    std::uint32_t currBonePaletteFloat4Count,
    const float* prevBonePaletteFloat4,
    std::uint32_t prevBonePaletteFloat4Count,
    const float* prevDrawWorldMatricesCamRel16f,
    std::uint32_t prevDrawWorldMatrixCount) noexcept
{
    try
    {
        auto& ng = nextGenState();
        std::lock_guard<std::mutex> lock(ng.packetMutex);
        if (ng.stagedRiggedGen != riggedArenaGeneration)
        {
            ng.stagedDeltaBindVerts.clear();
            ng.stagedDeltaRiggedIndices.clear();
            ng.stagedBindVertSpans.clear();
            ng.stagedRiggedIdxSpans.clear();
            ng.stagedLastBatchVertBase = 0u;
            ng.stagedLastBatchIdxBase = 0u;
            ng.stagedBatchHasDataForTrailingSpans = false;
            ng.stagedPendingSpansForNextPacket = false;
            ng.stagedRiggedGen = riggedArenaGeneration;
        }
        const U32 batchVertBase = static_cast<U32>(ng.stagedDeltaBindVerts.size());
        const U32 batchIdxBase = static_cast<U32>(ng.stagedDeltaRiggedIndices.size());
        if (deltaBindVerts64 && deltaBindVertCount > 0u)
        {
            const std::size_t needVerts = ng.stagedDeltaBindVerts.size() + deltaBindVertCount;
            if (ng.stagedDeltaBindVerts.capacity() < needVerts)
            {
                ng.stagedDeltaBindVerts.reserve(std::max<std::size_t>(needVerts, 32768u));
            }
            const auto* srcVerts = static_cast<const GpuRiggedBindVertex64*>(deltaBindVerts64);
            ng.stagedDeltaBindVerts.insert(
                ng.stagedDeltaBindVerts.end(),
                srcVerts,
                srcVerts + deltaBindVertCount);
        }
        if (deltaRiggedIndices && deltaRiggedIndexCount > 0u)
        {
            const std::size_t needIndices = ng.stagedDeltaRiggedIndices.size() + deltaRiggedIndexCount;
            if (ng.stagedDeltaRiggedIndices.capacity() < needIndices)
            {
                ng.stagedDeltaRiggedIndices.reserve(std::max<std::size_t>(needIndices, 65536u));
            }
            ng.stagedDeltaRiggedIndices.insert(
                ng.stagedDeltaRiggedIndices.end(),
                deltaRiggedIndices,
                deltaRiggedIndices + deltaRiggedIndexCount);
        }
        if (ng.stagedPendingSpansForNextPacket)
        {
            ng.stagedPendingSpansForNextPacket = false;
            ng.stagedBatchHasDataForTrailingSpans = false;
        }
        else
        {
            ng.stagedLastBatchVertBase = batchVertBase;
            ng.stagedLastBatchIdxBase = batchIdxBase;
            ng.stagedBatchHasDataForTrailingSpans = (deltaBindVertCount > 0u || deltaRiggedIndexCount > 0u);
        }
        ng.stagedTotalBindVerts = riggedArenaTotalBindVerts;
        ng.stagedTotalRiggedIndices = riggedArenaTotalIndices;

        if (skinJobs8xU32 && skinJobCount > 0u)
        {
            const auto* srcJobs = reinterpret_cast<const GpuSkinJob32*>(skinJobs8xU32);
            ng.stagedSkinJobs.assign(srcJobs, srcJobs + skinJobCount);
        }
        else
        {
            ng.stagedSkinJobs.clear();
        }
        ng.stagedTotalSkinnedOutputVerts = totalSkinnedOutputVerts;

        const std::size_t currFloatCount = static_cast<std::size_t>(currBonePaletteFloat4Count) * 4u;
        if (currBonePaletteFloat4 && currFloatCount > 0u)
        {
            ng.stagedCurrBonePaletteFloat4.assign(
                currBonePaletteFloat4,
                currBonePaletteFloat4 + currFloatCount);
        }
        else
        {
            ng.stagedCurrBonePaletteFloat4.clear();
        }

        const std::size_t prevFloatCount = static_cast<std::size_t>(prevBonePaletteFloat4Count) * 4u;
        if (prevBonePaletteFloat4 && prevFloatCount > 0u)
        {
            ng.stagedPrevBonePaletteFloat4.assign(
                prevBonePaletteFloat4,
                prevBonePaletteFloat4 + prevFloatCount);
        }
        else
        {
            ng.stagedPrevBonePaletteFloat4.clear();
        }

        const std::size_t prevMatFloatCount = static_cast<std::size_t>(prevDrawWorldMatrixCount) * 16u;
        if (prevDrawWorldMatricesCamRel16f && prevMatFloatCount > 0u)
        {
            ng.stagedPrevDrawWorldMatrices16f.assign(
                prevDrawWorldMatricesCamRel16f,
                prevDrawWorldMatricesCamRel16f + prevMatFloatCount);
            ng.stagedPrevDrawWorldMatrixCount = prevDrawWorldMatrixCount;
        }
        else
        {
            ng.stagedPrevDrawWorldMatrices16f.clear();
            ng.stagedPrevDrawWorldMatrixCount = 0u;
        }
        ++ng.stagedSkinPacketSerial;
        if (ng.stagedSkinPacketSerial == 0u) ng.stagedSkinPacketSerial = 1u;
        ng.hasPublishedSkinPacket = true;
    }
    catch (...)
    {
    }
}

void firedodoPublishDirectNativeGpuSkinAndVelocityPacketSwapDeltas(
    std::uint64_t riggedArenaGeneration,
    std::uint32_t riggedArenaTotalBindVerts,
    std::uint32_t riggedArenaTotalIndices,
    std::vector<::FiredodoSwapRiggedBindVertex64>& inOutDeltaBindVerts,
    std::vector<std::uint32_t>& inOutDeltaRiggedIndices,
    const std::uint32_t* skinJobs8xU32,
    std::uint32_t skinJobCount,
    std::uint32_t totalSkinnedOutputVerts,
    std::vector<float>& inOutCurrBonePaletteFloat4,
    std::vector<float>& inOutPrevBonePaletteFloat4,
    std::vector<float>& inOutPrevDrawWorldMatricesCamRel16f,
    std::uint32_t prevDrawWorldMatrixCount,
    const FiredodoRiggedBindCopySpan* vertSpans,
    std::uint32_t vertSpanCount,
    const FiredodoRiggedBindCopySpan* idxSpans,
    std::uint32_t idxSpanCount) noexcept
{
    try
    {
        auto& ng = nextGenState();
        std::lock_guard<std::mutex> lock(ng.packetMutex);
        if (ng.stagedRiggedGen != riggedArenaGeneration)
        {
            ng.stagedDeltaBindVerts.clear();
            ng.stagedDeltaRiggedIndices.clear();
            ng.stagedBindVertSpans.clear();
            ng.stagedRiggedIdxSpans.clear();
            ng.stagedLastBatchVertBase = 0u;
            ng.stagedLastBatchIdxBase = 0u;
            ng.stagedBatchHasDataForTrailingSpans = false;
            ng.stagedPendingSpansForNextPacket = false;
            ng.stagedRiggedGen = riggedArenaGeneration;
        }
        const U32 deltaBindVertCount = static_cast<U32>(inOutDeltaBindVerts.size());
        const U32 deltaRiggedIndexCount = static_cast<U32>(inOutDeltaRiggedIndices.size());
        const U32 batchVertBase = static_cast<U32>(ng.stagedDeltaBindVerts.size());
        const U32 batchIdxBase = static_cast<U32>(ng.stagedDeltaRiggedIndices.size());
        if (deltaBindVertCount > 0u)
        {
            if (ng.stagedDeltaBindVerts.empty())
            {
                std::swap(ng.stagedDeltaBindVerts, inOutDeltaBindVerts);
            }
            else
            {
                const std::size_t needVerts = ng.stagedDeltaBindVerts.size() + deltaBindVertCount;
                if (ng.stagedDeltaBindVerts.capacity() < needVerts)
                {
                    ng.stagedDeltaBindVerts.reserve(std::max<std::size_t>(needVerts, 32768u));
                }
                ng.stagedDeltaBindVerts.insert(
                    ng.stagedDeltaBindVerts.end(),
                    inOutDeltaBindVerts.begin(),
                    inOutDeltaBindVerts.end());
                inOutDeltaBindVerts.clear();
            }
        }
        if (deltaRiggedIndexCount > 0u)
        {
            if (ng.stagedDeltaRiggedIndices.empty())
            {
                std::swap(ng.stagedDeltaRiggedIndices, inOutDeltaRiggedIndices);
            }
            else
            {
                const std::size_t needIndices = ng.stagedDeltaRiggedIndices.size() + deltaRiggedIndexCount;
                if (ng.stagedDeltaRiggedIndices.capacity() < needIndices)
                {
                    ng.stagedDeltaRiggedIndices.reserve(std::max<std::size_t>(needIndices, 65536u));
                }
                ng.stagedDeltaRiggedIndices.insert(
                    ng.stagedDeltaRiggedIndices.end(),
                    inOutDeltaRiggedIndices.begin(),
                    inOutDeltaRiggedIndices.end());
                inOutDeltaRiggedIndices.clear();
            }
        }
        if (ng.stagedPendingSpansForNextPacket)
        {
            ng.stagedPendingSpansForNextPacket = false;
            ng.stagedBatchHasDataForTrailingSpans = false;
        }
        else
        {
            ng.stagedLastBatchVertBase = batchVertBase;
            ng.stagedLastBatchIdxBase = batchIdxBase;
            ng.stagedBatchHasDataForTrailingSpans = (deltaBindVertCount > 0u || deltaRiggedIndexCount > 0u);
        }
        ng.stagedTotalBindVerts = riggedArenaTotalBindVerts;
        ng.stagedTotalRiggedIndices = riggedArenaTotalIndices;

        if (skinJobs8xU32 && skinJobCount > 0u)
        {
            const auto* srcJobs = reinterpret_cast<const GpuSkinJob32*>(skinJobs8xU32);
            ng.stagedSkinJobs.assign(srcJobs, srcJobs + skinJobCount);
        }
        else
        {
            ng.stagedSkinJobs.clear();
        }
        ng.stagedTotalSkinnedOutputVerts = totalSkinnedOutputVerts;

        if (!inOutCurrBonePaletteFloat4.empty())
        {
            std::swap(ng.stagedCurrBonePaletteFloat4, inOutCurrBonePaletteFloat4);
            inOutCurrBonePaletteFloat4.clear();
        }
        else
        {
            ng.stagedCurrBonePaletteFloat4.clear();
        }

        if (!inOutPrevBonePaletteFloat4.empty())
        {
            std::swap(ng.stagedPrevBonePaletteFloat4, inOutPrevBonePaletteFloat4);
            inOutPrevBonePaletteFloat4.clear();
        }
        else
        {
            ng.stagedPrevBonePaletteFloat4.clear();
        }

        const std::size_t prevMatFloatCount = static_cast<std::size_t>(prevDrawWorldMatrixCount) * 16u;
        if (prevMatFloatCount > 0u && inOutPrevDrawWorldMatricesCamRel16f.size() >= prevMatFloatCount)
        {
            inOutPrevDrawWorldMatricesCamRel16f.resize(prevMatFloatCount);
            std::swap(ng.stagedPrevDrawWorldMatrices16f, inOutPrevDrawWorldMatricesCamRel16f);
            inOutPrevDrawWorldMatricesCamRel16f.clear();
            ng.stagedPrevDrawWorldMatrixCount = prevDrawWorldMatrixCount;
        }
        else
        {
            ng.stagedPrevDrawWorldMatrices16f.clear();
            ng.stagedPrevDrawWorldMatrixCount = 0u;
        }
        if ((vertSpans && vertSpanCount > 0u) || (idxSpans && idxSpanCount > 0u))
        {
            U32 baseV = 0u;
            U32 baseI = 0u;
            if (ng.stagedBatchHasDataForTrailingSpans)
            {
                baseV = ng.stagedLastBatchVertBase;
                baseI = ng.stagedLastBatchIdxBase;
                ng.stagedBatchHasDataForTrailingSpans = false;
                ng.stagedPendingSpansForNextPacket = false;
            }
            else
            {
                baseV = static_cast<U32>(ng.stagedDeltaBindVerts.size());
                baseI = static_cast<U32>(ng.stagedDeltaRiggedIndices.size());
                ng.stagedPendingSpansForNextPacket = true;
            }
            if (vertSpans && vertSpanCount > 0u)
            {
                ng.stagedBindVertSpans.reserve(ng.stagedBindVertSpans.size() + vertSpanCount);
                for (std::uint32_t i = 0u; i < vertSpanCount; ++i)
                {
                    FiredodoRiggedBindCopySpan sp = vertSpans[i];
                    if (sp.elementCount == 0u) continue;
                    sp.srcDeltaOffset += baseV;
                    ng.stagedBindVertSpans.push_back(sp);
                }
            }
            if (idxSpans && idxSpanCount > 0u)
            {
                ng.stagedRiggedIdxSpans.reserve(ng.stagedRiggedIdxSpans.size() + idxSpanCount);
                for (std::uint32_t i = 0u; i < idxSpanCount; ++i)
                {
                    FiredodoRiggedBindCopySpan sp = idxSpans[i];
                    if (sp.elementCount == 0u) continue;
                    sp.srcDeltaOffset += baseI;
                    ng.stagedRiggedIdxSpans.push_back(sp);
                }
            }
        }
        ++ng.stagedSkinPacketSerial;
        if (ng.stagedSkinPacketSerial == 0u) ng.stagedSkinPacketSerial = 1u;
        ng.hasPublishedSkinPacket = true;
    }
    catch (...)
    {
    }
}

void firedodoPublishDirectNativeRiggedBindCopySpans(
    std::uint64_t arenaGeneration,
    const FiredodoRiggedBindCopySpan* vertSpans,
    std::uint32_t vertSpanCount,
    const FiredodoRiggedBindCopySpan* idxSpans,
    std::uint32_t idxSpanCount) noexcept
{
    try
    {
        auto& ng = nextGenState();
        std::lock_guard<std::mutex> lock(ng.packetMutex);
        if (ng.stagedRiggedGen != arenaGeneration)
        {
            ng.stagedDeltaBindVerts.clear();
            ng.stagedDeltaRiggedIndices.clear();
            ng.stagedBindVertSpans.clear();
            ng.stagedRiggedIdxSpans.clear();
            ng.stagedLastBatchVertBase = 0u;
            ng.stagedLastBatchIdxBase = 0u;
            ng.stagedBatchHasDataForTrailingSpans = false;
            ng.stagedPendingSpansForNextPacket = false;
            ng.stagedRiggedGen = arenaGeneration;
        }

        U32 baseV = 0u;
        U32 baseI = 0u;
        if (ng.stagedBatchHasDataForTrailingSpans)
        {
            baseV = ng.stagedLastBatchVertBase;
            baseI = ng.stagedLastBatchIdxBase;
            ng.stagedBatchHasDataForTrailingSpans = false;
            ng.stagedPendingSpansForNextPacket = false;
        }
        else
        {
            baseV = static_cast<U32>(ng.stagedDeltaBindVerts.size());
            baseI = static_cast<U32>(ng.stagedDeltaRiggedIndices.size());
            ng.stagedPendingSpansForNextPacket = (vertSpanCount > 0u || idxSpanCount > 0u);
        }

        if (vertSpans && vertSpanCount > 0u)
        {
            ng.stagedBindVertSpans.reserve(ng.stagedBindVertSpans.size() + vertSpanCount);
            for (std::uint32_t i = 0u; i < vertSpanCount; ++i)
            {
                FiredodoRiggedBindCopySpan sp = vertSpans[i];
                if (sp.elementCount == 0u) continue;
                sp.srcDeltaOffset += baseV;
                ng.stagedBindVertSpans.push_back(sp);
            }
        }
        if (idxSpans && idxSpanCount > 0u)
        {
            ng.stagedRiggedIdxSpans.reserve(ng.stagedRiggedIdxSpans.size() + idxSpanCount);
            for (std::uint32_t i = 0u; i < idxSpanCount; ++i)
            {
                FiredodoRiggedBindCopySpan sp = idxSpans[i];
                if (sp.elementCount == 0u) continue;
                sp.srcDeltaOffset += baseI;
                ng.stagedRiggedIdxSpans.push_back(sp);
            }
        }
    }
    catch (...)
    {
    }
}

void firedodoQueryPhase15SkinningDiagnostics(FiredodoPhase15SkinningDiagnostics* outDiag) noexcept
{
    if (!outDiag) return;
    auto& ng = nextGenState();
    outDiag->lastRawJobCount = ng.diagLastRawJobCount.load(std::memory_order_relaxed);
    outDiag->lastSubJobCount = ng.diagLastSubJobCount.load(std::memory_order_relaxed);
    outDiag->lastDispatchGroupsX = ng.diagLastDispatchGroupsX.load(std::memory_order_relaxed);
    outDiag->lastDispatchGroupsY = ng.diagLastDispatchGroupsY.load(std::memory_order_relaxed);
    outDiag->lastDispatchedSkinVerts = ng.diagLastDispatchedSkinVerts.load(std::memory_order_relaxed);
    outDiag->lastResidentSkinnedVerts = ng.diagLastResidentSkinnedVerts.load(std::memory_order_relaxed);
    outDiag->skinnedCurrCapBytes = ng.diagSkinnedCurrCapBytes.load(std::memory_order_relaxed);
    outDiag->riggedBindCapBytes = ng.diagRiggedBindCapBytes.load(std::memory_order_relaxed);
}

namespace
{
inline bool isCompatibleDirectMainViewportDim(U32 vpDim, U32 targetDim, U32 renderDim) noexcept
{
    if (vpDim <= 1u || vpDim == targetDim || vpDim == renderDim)
    {
        return true;
    }
    return (vpDim <= targetDim + 4u) && (vpDim * 2u >= targetDim);
}
} // namespace

bool firedodoQueryDirectNativeGBufferAndVelocityResources(
    ID3D12Resource** outDepthResource,
    ID3D12Resource** outMotionVectorsResource,
    ID3D12Resource** outNormalRoughnessResource,
    ID3D12Resource** outSkinnedDefaultVbResource,
    std::uint32_t* outSkinnedVertexCount,
    std::uint32_t* outWidth,
    std::uint32_t* outHeight,
    float* outMotionVecScaleX,
    float* outMotionVecScaleY,
    U64* outWorldSubmission,
    U64* outGuideSubmission) noexcept
{
    if (outWorldSubmission) *outWorldSubmission = 0u;
    if (outGuideSubmission) *outGuideSubmission = 0u;
    if (outDepthResource) *outDepthResource = nullptr;
    if (outMotionVectorsResource) *outMotionVectorsResource = nullptr;
    if (outNormalRoughnessResource) *outNormalRoughnessResource = nullptr;
    if (outSkinnedDefaultVbResource) *outSkinnedDefaultVbResource = nullptr;
    if (outSkinnedVertexCount) *outSkinnedVertexCount = 0u;
    if (outWidth) *outWidth = 0u;
    if (outHeight) *outHeight = 0u;
    if (outMotionVecScaleX) *outMotionVecScaleX = -1.0f;
    if (outMotionVecScaleY) *outMotionVecScaleY = -1.0f;

    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        auto& ng = nextGenState();
        const U32 expectedRenderW = (st.directPresentWorldRenderWidth > 0u)
            ? st.directPresentWorldRenderWidth
            : st.directPresentTargetWidth;
        const U32 expectedRenderH = (st.directPresentWorldRenderHeight > 0u)
            ? st.directPresentWorldRenderHeight
            : st.directPresentTargetHeight;
        if (!st.directPresentWorldStarted ||
            !ng.renderedWorldTargetsValid ||
            !st.directPresentDepthD3D12 ||
            !ng.directPresentVelocityD3D12 ||
            !ng.directPresentThinGBufferD3D12 ||
            ng.renderedWorldWidth == 0u ||
            ng.renderedWorldHeight == 0u ||
            st.directPresentTargetWidth == 0u ||
            st.directPresentTargetHeight == 0u ||
            ng.renderedWorldWidth != expectedRenderW ||
            ng.renderedWorldHeight != expectedRenderH ||
            !isCompatibleDirectMainViewportDim(st.viewportWidth, st.directPresentTargetWidth, expectedRenderW) ||
            !isCompatibleDirectMainViewportDim(st.viewportHeight, st.directPresentTargetHeight, expectedRenderH))
        {
            return false;
        }
        if (outDepthResource) *outDepthResource = st.directPresentDepthD3D12;
        if (outMotionVectorsResource) *outMotionVectorsResource = ng.directPresentVelocityD3D12;
        if (outNormalRoughnessResource) *outNormalRoughnessResource = ng.directPresentThinGBufferD3D12;
        if (outSkinnedDefaultVbResource)
        {
            *outSkinnedDefaultVbResource =
                (ng.lastDispatchedSkinnedVerts > 0u) ? ng.skinnedCurrVertexDefault : nullptr;
        }
        if (outSkinnedVertexCount)
        {
            *outSkinnedVertexCount =
                (ng.skinnedCurrVertexDefault != nullptr) ? ng.lastDispatchedSkinnedVerts : 0u;
        }
        if (outWidth) *outWidth = ng.renderedWorldWidth;
        if (outHeight) *outHeight = ng.renderedWorldHeight;
        if (outMotionVecScaleX) *outMotionVecScaleX = ng.motionVecScaleX;
        if (outMotionVecScaleY) *outMotionVecScaleY = ng.motionVecScaleY;
        if (outWorldSubmission)
        {
            *outWorldSubmission = st.dxrPrePostActiveSlotValid ? st.dxrPrePostTargetSerial : st.directPresentFrameSerial;
        }
        if (outGuideSubmission) *outGuideSubmission = ng.rrGuideFrameSerial;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void firedodoSetDirectNativeHdr10DisplayConfig(
    bool hdr10Active,
    float paperWhiteNits,
    float peakLuminanceNits,
    float maxFullFrameLuminanceNits) noexcept
{
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    st.directPresentHdr10Active = hdr10Active;
    st.directPresentHdrPaperWhiteNits =
        (std::isfinite(paperWhiteNits) && paperWhiteNits >= 80.0f && paperWhiteNits <= 1000.0f)
            ? paperWhiteNits
            : 203.0f;
    const float safePeak =
        (std::isfinite(peakLuminanceNits) && peakLuminanceNits >= 250.0f && peakLuminanceNits <= 10000.0f)
            ? peakLuminanceNits
            : 1000.0f;
    st.directPresentHdrPeakNits = std::max(safePeak, st.directPresentHdrPaperWhiteNits + 50.0f);
    st.directPresentHdrMaxFullFrameNits =
        (std::isfinite(maxFullFrameLuminanceNits) && maxFullFrameLuminanceNits >= 100.0f)
            ? std::min(maxFullFrameLuminanceNits, st.directPresentHdrPeakNits)
            : std::min(800.0f, st.directPresentHdrPeakNits);
}

bool firedodoIsDirectNativeHdr10Active() noexcept
{
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
    return st.directPresentHdr10Active;
}

namespace
{
    std::atomic<U32> sNativeFeatureReqMask{0u};
    std::atomic<U32> sNativeFeatureExecMask{0u};
    std::atomic<U32> sNativeFeatureFailMask{0u};
    std::atomic<U64> sNativeFeatureLastLogKey{0xFFFFFFFFFFFFFFFFull};
}

void firedodoQueryDirectNativeFeatureRuntimeMasks(
    U32& outReqMask,
    U32& outExecMask,
    U32& outFailMask) noexcept
{
    outReqMask = sNativeFeatureReqMask.load(std::memory_order_relaxed);
    outExecMask = sNativeFeatureExecMask.load(std::memory_order_relaxed);
    outFailMask = sNativeFeatureFailMask.load(std::memory_order_relaxed);
}

void firedodoUpdateDirectNativeFeatureRuntimeMasks(
    U32 reqMask,
    U32 execMask,
    U32 failMask,
    bool dxrVramSuppressed,
    bool ssgiSuppressedByDxr,
    bool ssrSuppressedByDxr,
    U32 activeLocalProbeCount) noexcept
{
    sNativeFeatureReqMask.store(reqMask, std::memory_order_relaxed);
    sNativeFeatureExecMask.store(execMask, std::memory_order_relaxed);
    sNativeFeatureFailMask.store(failMask, std::memory_order_relaxed);

    auto fnvMix = [](U64 h, U64 v) noexcept -> U64 {
        h ^= v;
        return h * 1099511628211ull;
    };
    U64 key = 14695981039346656037ull;
    key = fnvMix(key, static_cast<U64>(reqMask));
    key = fnvMix(key, static_cast<U64>(execMask));
    key = fnvMix(key, static_cast<U64>(failMask));
    key = fnvMix(key,
        (dxrVramSuppressed ? 1ull : 0ull) |
        (ssgiSuppressedByDxr ? 2ull : 0ull) |
        (ssrSuppressedByDxr ? 4ull : 0ull) |
        (static_cast<U64>(activeLocalProbeCount) << 8u));
    if (sNativeFeatureLastLogKey.exchange(key, std::memory_order_relaxed) == key)
    {
        return;
    }

    auto stateStr = [&](U32 bit, const char* altReason = nullptr) noexcept -> const char* {
        const U32 m = 1u << bit;
        if ((execMask & m) != 0u) return "on";
        if ((reqMask & m) == 0u) return "off";
        if (altReason) return altReason;
        if ((failMask & m) != 0u) return "init_fail";
        return "skipped";
    };

    LL_INFOS("Firedodo") << "[D3D12FeatureStatus]"
        << " dlss=" << stateStr(0u)
        << " rr=" << stateStr(1u, ((failMask & (1u << 1u)) != 0u) ? "unavailable_or_fallback" : nullptr)
        << " taa=" << stateStr(2u)
        << " vrs=" << stateStr(3u)
        << " dxr=" << stateStr(4u, dxrVramSuppressed ? "vram_paused" : nullptr)
        << " gtao=" << stateStr(5u)
        << " ssgi=" << stateStr(6u, ssgiSuppressedByDxr ? "suppressed_by_dxr" : nullptr)
        << " ssr=" << stateStr(7u, ssrSuppressedByDxr ? "suppressed_by_dxr" : nullptr)
        << " contactSh=" << stateStr(8u)
        << " volRays=" << stateStr(9u)
        << " volFog=" << stateStr(10u)
        << " hdr10=" << stateStr(11u)
        << " clust=" << stateStr(12u)
        << " cas=" << stateStr(13u)
        << " bloom=" << stateStr(14u)
        << " shMask=" << stateStr(15u)
        << " dxrSh=" << stateStr(16u, dxrVramSuppressed ? "vram_paused" : nullptr)
        << " probes=" << activeLocalProbeCount << "/16"
        << LL_ENDL;
}

std::uint64_t firedodoFrameGenPilotWorldFenceForTest(ID3D12CommandQueue& queue, std::uint64_t serial) noexcept
{
    auto& st = nativeCutoverState();
    std::lock_guard<std::recursive_mutex> guard(firedodoUiCoreRenderFrameMutex());
    return serial && serial == st.directPresentFrameSerial && &queue == st.directPresentQueue &&
        st.directPresentWorldStarted && st.directPresentFence && !st.directPresentSubmissionUnfenced &&
        st.directPresentFence->GetCompletedValue() != UINT64_MAX ? st.directPresentFenceValue : 0u;
}

bool firedodoQueryDirectNativeFrameGenInputsV2(FiredodoFrameGenInputsV2* outInputs) noexcept
{
    if (!outInputs) return false;
    *outInputs = FiredodoFrameGenInputsV2{};
    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        const auto* pktSlot = activeCutoverScenePacketSlot();
        auto& ng = nextGenState();
        const U32 expectedRenderW = (st.directPresentWorldRenderWidth > 0u)
            ? st.directPresentWorldRenderWidth
            : st.directPresentTargetWidth;
        const U32 expectedRenderH = (st.directPresentWorldRenderHeight > 0u)
            ? st.directPresentWorldRenderHeight
            : st.directPresentTargetHeight;
        const U32 activeViewportW = pktSlot ? pktSlot->viewportWidth : st.viewportWidth;
        const U32 activeViewportH = pktSlot ? pktSlot->viewportHeight : st.viewportHeight;
        if (!st.directPresentWorldStarted ||
            !ng.renderedWorldTargetsValid ||
            !st.directPresentTargetD3D12 ||
            !st.directPresentDepthD3D12 ||
            !ng.directPresentVelocityD3D12 ||
            !ng.directPresentThinGBufferD3D12 ||
            ng.renderedWorldWidth == 0u ||
            ng.renderedWorldHeight == 0u ||
            st.directPresentTargetWidth == 0u ||
            st.directPresentTargetHeight == 0u ||
            ng.renderedWorldWidth != expectedRenderW ||
            ng.renderedWorldHeight != expectedRenderH ||
            !isCompatibleDirectMainViewportDim(activeViewportW, st.directPresentTargetWidth, expectedRenderW) ||
            !isCompatibleDirectMainViewportDim(activeViewportH, st.directPresentTargetHeight, expectedRenderH))
        {
            return false;
        }

        const bool usedDlssUpscale =
            sLastFrameDlssEvaluated.load(std::memory_order_relaxed) &&
            st.directPresentWorldHdrUpscaledD3D12 != nullptr;
        outInputs->hudlessColorResource = st.directPresentTargetD3D12;
        outInputs->worldHdrLinearResource =
            usedDlssUpscale ? st.directPresentWorldHdrUpscaledD3D12 : st.directPresentWorldHdrD3D12;
        outInputs->uiColorAndAlphaResource = st.directPresentUiLayerD3D12;
        outInputs->depthResource = st.directPresentDepthD3D12;
        outInputs->motionVectorsResource = ng.directPresentVelocityD3D12;
        outInputs->normalRoughnessResource = ng.directPresentThinGBufferD3D12;
        outInputs->width = st.directPresentTargetWidth;
        outInputs->height = st.directPresentTargetHeight;
        outInputs->renderWidth = ng.renderedWorldWidth;
        outInputs->renderHeight = ng.renderedWorldHeight;
        outInputs->hudlessColorState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        outInputs->uiColorAndAlphaState = static_cast<std::uint32_t>(
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        outInputs->depthState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_DEPTH_WRITE);
        outInputs->motionVectorsState = static_cast<std::uint32_t>(
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        outInputs->normalRoughnessState = static_cast<std::uint32_t>(
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        outInputs->hudlessFormat = st.directPresentTargetFormat;
        outInputs->reverseZ = ng.exportedReverseZ ? 1u : 0u;
        outInputs->cameraCutReset = ng.exportedCameraCutReset;
        outInputs->hdr10Active =
            (st.directPresentHdr10Active &&
             st.directPresentTargetFormat == static_cast<U32>(DXGI_FORMAT_R10G10B10A2_UNORM))
                ? 1u
                : 0u;

        outInputs->motionVecScaleToUvX =
            ng.motionVecScaleX / static_cast<float>(std::max<U32>(1u, ng.renderedWorldWidth));
        outInputs->motionVecScaleToUvY =
            ng.motionVecScaleY / static_cast<float>(std::max<U32>(1u, ng.renderedWorldHeight));
        const auto& activeJitter = pktSlot ? pktSlot->jitterPixels : st.jitterPixels;
        outInputs->jitterOffsetPxX = activeJitter[0];
        outInputs->jitterOffsetPxY = activeJitter[1];

        const auto& p = ng.exportedCurrProj;
        const float xScale = std::fabs(p[0]);
        const float yScale = std::fabs(p[5]);
        outInputs->fovYRadians =
            (std::isfinite(yScale) && yScale > 1e-4f) ? (2.0f * std::atan(1.0f / yScale)) : 1.04719755f;
        outInputs->aspectRatio =
            (std::isfinite(xScale) && std::isfinite(yScale) && xScale > 1e-4f && yScale > 1e-4f)
                ? (yScale / xScale)
                : (static_cast<float>(ng.renderedWorldWidth) / static_cast<float>(ng.renderedWorldHeight));

        const float zs = p[10];
        const float zo = p[11];
        float nearZ = 0.1f;
        float farZ = 1024.0f;
        if (std::isfinite(zs) && std::isfinite(zo) && std::fabs(zo) > 1e-6f)
        {
            if (ng.exportedReverseZ)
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
        outInputs->nearZ = nearZ;
        outInputs->farZ = farZ;

        const auto& activeCamOrigin = pktSlot ? pktSlot->cameraOrigin : st.cameraOrigin;
        outInputs->cameraPosWorld[0] = activeCamOrigin[0];
        outInputs->cameraPosWorld[1] = activeCamOrigin[1];
        outInputs->cameraPosWorld[2] = activeCamOrigin[2];

        const auto& vm = pktSlot ? pktSlot->viewMatrix : st.viewMatrix;
        outInputs->cameraRight[0] = vm[0];
        outInputs->cameraRight[1] = vm[1];
        outInputs->cameraRight[2] = vm[2];
        outInputs->cameraUp[0] = vm[4];
        outInputs->cameraUp[1] = vm[5];
        outInputs->cameraUp[2] = vm[6];
        outInputs->cameraFwd[0] = -vm[8];
        outInputs->cameraFwd[1] = -vm[9];
        outInputs->cameraFwd[2] = -vm[10];

        std::memcpy(outInputs->currProj, ng.exportedCurrProj.data(), sizeof(outInputs->currProj));
        std::memcpy(outInputs->clipToPrevClip, ng.exportedClipToPrevClip.data(), sizeof(outInputs->clipToPrevClip));
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrRestirDiEnabled() noexcept
{
    try
    {
        const char* env = std::getenv("FIREDODO_D3D12_DXR_RESTIR_DI");
        if (env && env[0] != '\0')
        {
            if (_stricmp(env, "enabled") == 0 || _stricmp(env, "1") == 0 ||
                _stricmp(env, "true") == 0 || _stricmp(env, "on") == 0)
            {
                return true;
            }
            if (_stricmp(env, "disabled") == 0 || _stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 || _stricmp(env, "off") == 0)
            {
                return false;
            }
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderDirectXRaytracing &&
                   tActiveRenderFramePacket->settings.renderDxrRestirDi;
        }
        const bool dxrOn = gSavedSettings.controlExists("RenderDirectXRaytracing") &&
                           gSavedSettings.getBOOL("RenderDirectXRaytracing");
        const bool restirOn = !gSavedSettings.controlExists("RenderDXRRestirDi") ||
                              gSavedSettings.getBOOL("RenderDXRRestirDi");
        return dxrOn && restirOn;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrMultiBounceGiEnabled() noexcept
{
    try
    {
        const char* env = std::getenv("FIREDODO_D3D12_DXR_MULTI_BOUNCE_GI");
        if (env && env[0] != '\0')
        {
            if (_stricmp(env, "enabled") == 0 || _stricmp(env, "1") == 0 ||
                _stricmp(env, "true") == 0 || _stricmp(env, "on") == 0)
            {
                return true;
            }
            if (_stricmp(env, "disabled") == 0 || _stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 || _stricmp(env, "off") == 0)
            {
                return false;
            }
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderDirectXRaytracing &&
                   tActiveRenderFramePacket->settings.renderRtxIndirectLighting &&
                   tActiveRenderFramePacket->settings.renderDxrMultiBounceGi;
        }
        const bool dxrOn = gSavedSettings.controlExists("RenderDirectXRaytracing") &&
                           gSavedSettings.getBOOL("RenderDirectXRaytracing");
        const bool indirectOn = gSavedSettings.controlExists("RenderRTXIndirectLighting") &&
                                gSavedSettings.getBOOL("RenderRTXIndirectLighting");
        const bool multiOn = !gSavedSettings.controlExists("RenderDXRMultiBounceGi") ||
                             gSavedSettings.getBOOL("RenderDXRMultiBounceGi");
        return dxrOn && indirectOn && multiOn;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrOpacityMicromapsEnabled() noexcept
{
    try
    {
        const char* env = std::getenv("FIREDODO_D3D12_DXR_OMM");
        if (env && env[0] != '\0')
        {
            if (_stricmp(env, "enabled") == 0 || _stricmp(env, "1") == 0 ||
                _stricmp(env, "true") == 0 || _stricmp(env, "on") == 0)
            {
                return true;
            }
            if (_stricmp(env, "disabled") == 0 || _stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 || _stricmp(env, "off") == 0)
            {
                return false;
            }
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderDirectXRaytracing &&
                   tActiveRenderFramePacket->settings.renderDxrOpacityMicromaps;
        }
        const bool dxrOn = gSavedSettings.controlExists("RenderDirectXRaytracing") &&
                           gSavedSettings.getBOOL("RenderDirectXRaytracing");
        const bool ommOn = !gSavedSettings.controlExists("RenderDXROpacityMicromaps") ||
                           gSavedSettings.getBOOL("RenderDXROpacityMicromaps");
        return dxrOn && ommOn;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrSkipHandDenoiseForRr() noexcept
{
    // TODO(I1-cleanup): Diagnostic A/B toggle for RR-only denoising (default false; keep tuned hand denoiser active so dark shadows stay firefly-free).
    try
    {
        const char* env = std::getenv("FIREDODO_DXR_SKIP_HAND_DENOISE_RR");
        if (env && env[0] != '\0')
        {
            if (_stricmp(env, "enabled") == 0 || _stricmp(env, "1") == 0 ||
                _stricmp(env, "true") == 0 || _stricmp(env, "on") == 0)
            {
                return true;
            }
            if (_stricmp(env, "disabled") == 0 || _stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 || _stricmp(env, "off") == 0)
            {
                return false;
            }
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderRtxSkipHandDenoiseForRr;
        }
        return gSavedSettings.controlExists("RenderRTXSkipHandDenoiseForRR") &&
               static_cast<bool>(gSavedSettings.getBOOL("RenderRTXSkipHandDenoiseForRR"));
    }
    catch (...)
    {
        return false;
    }
}

namespace
{
    std::atomic<std::uint32_t> sDxrOmmSm69ActiveAtomic{0u};
    std::atomic<std::uint32_t> sDxrOmmEnabledAtomic{0u};
    std::atomic<std::uint32_t> sDxrOmmBlasCountAtomic{0u};
    std::atomic<std::uint64_t> sDxrOmmBytesAtomic{0u};
    std::atomic<std::uint32_t> sDxrSerSupportedAtomic{0u};
    std::atomic<std::uint32_t> sDxrSerDispatchActiveAtomic{0u};
}

namespace firedodo_d3d12_cutover
{
    extern std::array<std::atomic<U64>, kDirectNativeWorldTexSlotCount> sWorldTexSlotGenerationAtomic;
}

std::uint64_t firedodoQueryWorldTexHeapSlotOmmVersion(std::uint32_t srvSlot) noexcept
{
    const U32 wi = firedodo_d3d12_cutover::firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
    if (wi >= firedodo_d3d12_cutover::kDirectNativeWorldTexSlotCount)
    {
        return 0u;
    }
    return firedodo_d3d12_cutover::sWorldTexSlotGenerationAtomic[wi].load(std::memory_order_acquire);
}

void firedodoSetDxrOmmRuntimeTelemetry(
    bool sm69Active,
    bool ommEnabled,
    std::uint32_t ommBlasCount,
    std::uint64_t ommBytes,
    bool serSupported,
    bool serDispatchActive) noexcept
{
    sDxrOmmSm69ActiveAtomic.store(sm69Active ? 1u : 0u, std::memory_order_relaxed);
    sDxrOmmEnabledAtomic.store(ommEnabled ? 1u : 0u, std::memory_order_relaxed);
    sDxrOmmBlasCountAtomic.store(ommBlasCount, std::memory_order_relaxed);
    sDxrOmmBytesAtomic.store(ommBytes, std::memory_order_relaxed);
    sDxrSerSupportedAtomic.store(serSupported ? 1u : 0u, std::memory_order_relaxed);
    sDxrSerDispatchActiveAtomic.store(serDispatchActive ? 1u : 0u, std::memory_order_relaxed);
}

void firedodoGetDxrOmmRuntimeTelemetry(
    bool* outSm69Active,
    bool* outOmmEnabled,
    std::uint32_t* outOmmBlasCount,
    std::uint64_t* outOmmBytes,
    bool* outSerSupported,
    bool* outSerDispatchActive) noexcept
{
    if (outSm69Active) *outSm69Active = (sDxrOmmSm69ActiveAtomic.load(std::memory_order_relaxed) != 0u);
    if (outOmmEnabled) *outOmmEnabled = (sDxrOmmEnabledAtomic.load(std::memory_order_relaxed) != 0u);
    if (outOmmBlasCount) *outOmmBlasCount = sDxrOmmBlasCountAtomic.load(std::memory_order_relaxed);
    if (outOmmBytes) *outOmmBytes = sDxrOmmBytesAtomic.load(std::memory_order_relaxed);
    if (outSerSupported) *outSerSupported = (sDxrSerSupportedAtomic.load(std::memory_order_relaxed) != 0u);
    if (outSerDispatchActive) *outSerDispatchActive = (sDxrSerDispatchActiveAtomic.load(std::memory_order_relaxed) != 0u);
}

namespace
{
    std::mutex sDxrQualityTierMutex;
    firedodo_dxr_tier::QualityTierController sDxrQualityTierController{};
    std::atomic<std::uint32_t> sDxrActiveQualityTierAtomic{3u};
    std::atomic<std::int32_t> sDxrActiveQualityUserModeAtomic{0};
    std::atomic<std::uint32_t> sDxrActiveQualityReasonAtomic{0u};
    std::atomic<std::uint32_t> sDxrActiveSkinnedPartCapAtomic{128u};
    std::atomic<std::uint64_t> sDxrActiveEmaGpuMsBitsAtomic{0u};
    std::atomic<std::uint32_t> sDxrActiveRiggedAvatarsAtomic{0u};
}

void firedodoUpdateDxrQualityTierForFrame(
    std::int32_t userMode,
    bool dxrEnabled,
    bool vramSuppressed,
    bool wantRestirDi,
    bool wantMultiBounceGi,
    double lastDxrTotalGpuMs,
    std::uint32_t activeRiggedAvatars,
    bool ptVramSoftPressure,
    bool teleportWarmupActive,
    bool includesDenoiseAndRrOverhead,
    double lastFrameTotalGpuMs,
    bool rrActiveThisFrame) noexcept
{
    try
    {
        firedodo_dxr_tier::QualityTierInputs in{};
        in.userMode = userMode;
        in.dxrEnabled = dxrEnabled;
        in.vramSuppressed = vramSuppressed;
        in.wantRestirDi = wantRestirDi;
        in.wantMultiBounceGi = wantMultiBounceGi;
        in.lastDxrTotalGpuMs = lastDxrTotalGpuMs;
        in.activeRiggedAvatars = activeRiggedAvatars;
        in.ptVramSoftPressure = ptVramSoftPressure;
        in.teleportWarmupActive = teleportWarmupActive;
        in.lastFrameTotalGpuMs = lastFrameTotalGpuMs;
        in.rrActiveThisFrame = rrActiveThisFrame;

        firedodo_dxr_tier::QualityTierUpdateResult res{};
        {
            std::lock_guard<std::mutex> lk(sDxrQualityTierMutex);
            sDxrQualityTierController.includesDenoiseAndRrOverhead = includesDenoiseAndRrOverhead;
            res = sDxrQualityTierController.update(in);
        }

        sDxrActiveQualityTierAtomic.store(static_cast<std::uint32_t>(res.tier), std::memory_order_release);
        sDxrActiveQualityUserModeAtomic.store(userMode, std::memory_order_release);
        sDxrActiveQualityReasonAtomic.store(static_cast<std::uint32_t>(res.reason), std::memory_order_release);
        sDxrActiveSkinnedPartCapAtomic.store(res.skinnedPartCap, std::memory_order_release);
        std::uint64_t emaBits = 0u;
        std::memcpy(&emaBits, &res.emaDxrGpuMs, sizeof(emaBits));
        sDxrActiveEmaGpuMsBitsAtomic.store(emaBits, std::memory_order_release);
        sDxrActiveRiggedAvatarsAtomic.store(res.activeRiggedAvatars, std::memory_order_release);

        if (res.changed)
        {
            LL_INFOS("Firedodo") << "[DxrQualityTier] tier="
                << static_cast<std::uint32_t>(res.prevTier) << "->"
                << static_cast<std::uint32_t>(res.tier)
                << " (" << firedodo_dxr_tier::tierName(res.tier) << ")"
                << " reason=" << firedodo_dxr_tier::reasonName(res.reason)
                << " dxrMs=" << res.emaDxrGpuMs
                << " avatars=" << res.activeRiggedAvatars
                << " skinnedCap=" << res.skinnedPartCap << LL_ENDL;
        }
    }
    catch (...)
    {
    }
}

std::uint32_t firedodoGetActiveDxrQualityTier() noexcept
{
    return sDxrActiveQualityTierAtomic.load(std::memory_order_acquire);
}

std::int32_t firedodoGetActiveDxrQualityUserMode() noexcept
{
    return sDxrActiveQualityUserModeAtomic.load(std::memory_order_acquire);
}

std::uint32_t firedodoGetActiveDxrSkinnedPartCap() noexcept
{
    const std::uint32_t cap = sDxrActiveSkinnedPartCapAtomic.load(std::memory_order_acquire);
    return (cap > 0u) ? cap : 128u;
}

void firedodoGetActiveDxrQualitySnapshot(
    std::uint32_t* outTier,
    std::uint32_t* outReason,
    std::uint32_t* outSkinnedCap,
    double* outEmaDxrMs,
    std::uint32_t* outAvatars) noexcept
{
    if (outTier) *outTier = sDxrActiveQualityTierAtomic.load(std::memory_order_acquire);
    if (outReason) *outReason = sDxrActiveQualityReasonAtomic.load(std::memory_order_acquire);
    if (outSkinnedCap) *outSkinnedCap = sDxrActiveSkinnedPartCapAtomic.load(std::memory_order_acquire);
    if (outEmaDxrMs)
    {
        const std::uint64_t bits = sDxrActiveEmaGpuMsBitsAtomic.load(std::memory_order_acquire);
        double v = 0.0;
        std::memcpy(&v, &bits, sizeof(v));
        *outEmaDxrMs = v;
    }
    if (outAvatars) *outAvatars = sDxrActiveRiggedAvatarsAtomic.load(std::memory_order_acquire);
}

bool firedodoQueryDirectNativeDxrIndirectBounceEnabled() noexcept
{
    try
    {
        const char* env = std::getenv("FIREDODO_D3D12_DXR_INDIRECT_BOUNCE");
        if (env && env[0] != '\0')
        {
            static std::atomic<bool> sLoggedIndirectEnv{false};
            if (!sLoggedIndirectEnv.exchange(true, std::memory_order_relaxed))
            {
                LL_INFOS("Firedodo") << "[DXR] Environment override FIREDODO_D3D12_DXR_INDIRECT_BOUNCE="
                    << env << " overrides RenderRTXIndirectLighting." << LL_ENDL;
            }
            if (_stricmp(env, "enabled") == 0 ||
                _stricmp(env, "1") == 0 ||
                _stricmp(env, "true") == 0 ||
                _stricmp(env, "on") == 0)
            {
                return true;
            }
            if (_stricmp(env, "disabled") == 0 ||
                _stricmp(env, "0") == 0 ||
                _stricmp(env, "false") == 0 ||
                _stricmp(env, "off") == 0)
            {
                return false;
            }
        }
        if (tActiveRenderFramePacket != nullptr)
        {
            return tActiveRenderFramePacket->settings.renderRtxIndirectLighting;
        }
        return gSavedSettings.controlExists("RenderRTXIndirectLighting") &&
               gSavedSettings.getBOOL("RenderRTXIndirectLighting");
    }
    catch (...)
    {
        return false;
    }
}

extern bool gHeadlessClient;

bool firedodoQueryDirectNativeDxrReflectionsEnabled() noexcept
{
    try
    {
        const bool isHeadless = (tActiveRenderFramePacket != nullptr)
            ? tActiveRenderFramePacket->camera.headlessClient
            : gHeadlessClient;
        const char* dxrGeomEnv = std::getenv("FIREDODO_D3D12_DXR_GEOMETRY_TEST");
        const bool dxrGeometryTest =
            isHeadless && dxrGeomEnv != nullptr && dxrGeomEnv[0] != '\0' && std::strcmp(dxrGeomEnv, "0") != 0;
        // RenderReflectionsEnabled is deprecated (settings.xml) and must not silently disable DXR reflections.
        (void)dxrGeometryTest;
        const bool renderReflectionsEnabled = true;
        const bool renderRtxReflections =
            (tActiveRenderFramePacket != nullptr)
                ? tActiveRenderFramePacket->settings.renderRtxReflections
                : (gSavedSettings.controlExists("RenderRTXReflections") &&
                   static_cast<bool>(gSavedSettings.getBOOL("RenderRTXReflections")));
        const char* env = std::getenv("FIREDODO_D3D12_DXR_REFLECTIONS");
        if (env && env[0] != '\0')
        {
            static std::atomic<bool> sLoggedReflEnv{false};
            if (!sLoggedReflEnv.exchange(true, std::memory_order_relaxed))
            {
                LL_INFOS("Firedodo") << "[DXR] Environment override FIREDODO_D3D12_DXR_REFLECTIONS="
                    << env << " overrides RenderRTXReflections." << LL_ENDL;
            }
        }
        return firedodoEvaluateDxrReflectionsEnabledPolicy(
            renderReflectionsEnabled,
            renderRtxReflections,
            isHeadless,
            env);
    }
    catch (...)
    {
        return false;
    }
}

U32 firedodoQueryDirectNativeDxrDrawTexMatrixCount() noexcept
{
    return nextGenState().submittedDxrDrawTexMatrixCount;
}

bool firedodoQueryDirectNativeDxrClusteredReady() noexcept
{
    try
    {
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        const auto& st = nativeCutoverState();
        const auto& ng = nextGenState();
        if (ng.wave3cClusteredActiveLastFrame.load(std::memory_order_acquire) == 0u)
        {
            return false;
        }
        const U32 renderedSlot = st.dxrPrePostActiveSlotValid
            ? st.dxrPrePostActiveSlot
            : ((st.directPresentFrameSerial > 0u)
                   ? static_cast<U32>((st.directPresentFrameSerial - 1u) % kDirectNativeSrvFrameRegionCount)
                   : 0u);
        if (renderedSlot >= 3u)
        {
            return false;
        }
        constexpr D3D12_RESOURCE_STATES kClusterSrvState =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE |
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        return (ng.clusterGridDefault[renderedSlot] != nullptr) &&
               (ng.clusterIndexDefault[renderedSlot] != nullptr) &&
               (ng.clusterDataState[renderedSlot] == kClusterSrvState);
    }
    catch (...)
    {
        return false;
    }
}

void firedodoQueryDirectNativeDxrSunRadianceRgb(float outRgb[3]) noexcept
{
    if (!outRgb)
    {
        return;
    }
    outRgb[0] = 1.0f;
    outRgb[1] = 1.0f;
    outRgb[2] = 1.0f;
    try
    {
        const bool hdrEnabled =
            (tActiveRenderFramePacket != nullptr)
                ? tActiveRenderFramePacket->settings.renderHdrEnabled
                : (!gSavedSettings.controlExists("RenderHDREnabled") ||
                   gSavedSettings.getBOOL("RenderHDREnabled"));
        const char* scaleKey = hdrEnabled ? "RenderHDRSkySunlightScale" : "RenderSkySunlightScale";
        const float rawScale =
            (tActiveRenderFramePacket != nullptr)
                ? (hdrEnabled
                    ? tActiveRenderFramePacket->settings.renderHdrSkySunlightScale
                    : tActiveRenderFramePacket->settings.renderSkySunlightScale)
                : (gSavedSettings.controlExists(scaleKey) ? gSavedSettings.getF32(scaleKey) : 1.5f);
        const float sunScale = (std::isfinite(rawScale) && rawScale > 0.0f)
            ? std::clamp(rawScale, 0.1f, 8.0f)
            : 1.5f;

        std::array<float, 4> eepSun{};
        std::array<float, 4> eepAmb{};
        if (const auto* slot = firedodo_d3d12_cutover::activeCutoverScenePacketSlot())
        {
            eepSun = slot->eepSunColorAndIntensity;
            eepAmb = slot->eepAmbientColorAndProbeAmb;
        }
        else
        {
            std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
            const auto& st = nativeCutoverState();
            eepSun = st.eepSunColorAndIntensity;
            eepAmb = st.eepAmbientColorAndProbeAmb;
        }

        auto srgbToLinearCh = [](float v) noexcept -> float {
            if (!std::isfinite(v) || v <= 0.0f)
            {
                return 0.0f;
            }
            return (v <= 0.04045f) ? (v / 12.92f) : std::pow((v + 0.055f) / 1.055f, 2.4f);
        };
        if (const auto* slot = firedodo_d3d12_cutover::activeCutoverScenePacketSlot();
            slot != nullptr && slot->pbrSkyLightingReady)
        {
            const auto& pbr = slot->pbrSkyLighting;
            const float maxY = std::max(pbr.maxY, 1.0f);
            const float aboveHorizon = 1.0f / std::max(1e-6f, pbr.lightNorm[1]);
            const float classicMultPbr = (pbr.classicMode > 0.5f) ? 1.35f : 1.0f;
            const float attR = (pbr.blueDensity[0] + pbr.hazeDensity * 0.25f) * (pbr.densityMultiplier * maxY);
            const float attG = (pbr.blueDensity[1] + pbr.hazeDensity * 0.25f) * (pbr.densityMultiplier * maxY);
            const float attB = (pbr.blueDensity[2] + pbr.hazeDensity * 0.25f) * (pbr.densityMultiplier * maxY);
            const float r = srgbToLinearCh(pbr.sunlight[0] * std::exp(-std::clamp(attR * aboveHorizon, 0.0f, 40.0f))) * pbr.skySunlightScale * classicMultPbr;
            const float g = srgbToLinearCh(pbr.sunlight[1] * std::exp(-std::clamp(attG * aboveHorizon, 0.0f, 40.0f))) * pbr.skySunlightScale * classicMultPbr;
            const float b = srgbToLinearCh(pbr.sunlight[2] * std::exp(-std::clamp(attB * aboveHorizon, 0.0f, 40.0f))) * pbr.skySunlightScale * classicMultPbr;
            if (std::isfinite(r) && std::isfinite(g) && std::isfinite(b))
            {
                outRgb[0] = std::max(0.0f, r);
                outRgb[1] = std::max(0.0f, g);
                outRgb[2] = std::max(0.0f, b);
                return;
            }
        }
        const float classicMult = (std::isfinite(eepAmb[3]) && eepAmb[3] <= 0.0f) ? 1.35f : 1.0f;
        const float r = srgbToLinearCh(eepSun[0]) * sunScale * classicMult;
        const float g = srgbToLinearCh(eepSun[1]) * sunScale * classicMult;
        const float b = srgbToLinearCh(eepSun[2]) * sunScale * classicMult;
        // R78 (D5): Preserve genuine pitch-black night EEP sun radiance (0,0,0) instead of
        // falling back to white (1,1,1); only fall back on non-finite values.
        if (std::isfinite(r) && std::isfinite(g) && std::isfinite(b))
        {
            outRgb[0] = std::max(0.0f, r);
            outRgb[1] = std::max(0.0f, g);
            outRgb[2] = std::max(0.0f, b);
        }
    }
    catch (...)
    {
    }
}

float firedodoQueryDirectNativeDxrProbeAmbScale() noexcept
{
    try
    {
        if (masterSrvCacheState().lastBoundLocalProbeIrrRes == nullptr)
        {
            return -1.0f;
        }
        float probeAmb = 0.0f;
        bool classicMode = false;
        if (const auto* slot = firedodo_d3d12_cutover::activeCutoverScenePacketSlot())
        {
            probeAmb = slot->eepAmbientColorAndProbeAmb[3];
            classicMode = slot->pbrSkyLightingReady && (slot->pbrSkyLighting.classicMode > 0.5f);
        }
        else
        {
            std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
            const auto& st = nativeCutoverState();
            probeAmb = st.eepAmbientColorAndProbeAmb[3];
            classicMode = st.pbrSkyLightingReady && (st.pbrSkyLighting.classicMode > 0.5f);
        }
        if (classicMode || !std::isfinite(probeAmb) || probeAmb <= 0.001f)
        {
            return -1.0f;
        }
        return std::clamp(probeAmb, 0.0f, 4.0f);
    }
    catch (...)
    {
        return -1.0f;
    }
}

void firedodoQueryDirectNativeDxrWaterParams(float outWaterParams[4], float outWaterFogColor[4]) noexcept
{
    if (outWaterParams)
    {
        outWaterParams[0] = 20.0f;
        outWaterParams[1] = 0.0f;
        outWaterParams[2] = 0.0625f;
        outWaterParams[3] = 0.0f;
    }
    if (outWaterFogColor)
    {
        outWaterFogColor[0] = 0.02f;
        outWaterFogColor[1] = 0.11f;
        outWaterFogColor[2] = 0.18f;
        outWaterFogColor[3] = 0.0625f;
    }
    try
    {
        float waterZ = 20.0f;
        bool worldStarted = false;
        std::array<float, 4> waterFog{0.02f, 0.11f, 0.18f, 0.0625f};
        if (const auto* slot = firedodo_d3d12_cutover::activeCutoverScenePacketSlot())
        {
            waterZ = slot->waterHeight;
            waterFog = slot->eepWaterFogColorAndDensity;
            worldStarted = true;
        }
        else
        {
            std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
            const auto& st = nativeCutoverState();
            waterZ = st.waterHeight;
            waterFog = st.eepWaterFogColorAndDensity;
            worldStarted = st.directPresentWorldStarted;
        }
        if (outWaterParams && worldStarted && std::isfinite(waterZ) && waterZ > -1000.0f && waterZ < 4096.0f)
        {
            outWaterParams[0] = waterZ;
            outWaterParams[1] = 1.0f;
            outWaterParams[2] = std::isfinite(waterFog[3]) ? std::clamp(waterFog[3], 0.0f, 4.0f) : 0.0625f;
            outWaterParams[3] = 0.0f;
        }
        if (outWaterFogColor)
        {
            auto srgbToLin = [](float v) noexcept -> float {
                if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
                const float c = std::clamp(v, 0.0f, 1.0f);
                return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
            };
            outWaterFogColor[0] = srgbToLin(waterFog[0]);
            outWaterFogColor[1] = srgbToLin(waterFog[1]);
            outWaterFogColor[2] = srgbToLin(waterFog[2]);
            outWaterFogColor[3] = std::isfinite(waterFog[3]) ? std::clamp(waterFog[3], 0.0f, 4.0f) : 0.0625f;
        }
    }
    catch (...)
    {
    }
}

bool firedodoQueryDirectNativeDxrBindlessSceneV1(
    ID3D12CommandQueue* consumerQueue,
    ID3D12Resource* reflUavTex,
    ID3D12Resource* shadowUavTex,
    FiredodoDxrBindlessSceneV1* outScene) noexcept
{
    if (!outScene) return false;
    *outScene = FiredodoDxrBindlessSceneV1{};
    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        auto& ng = nextGenState();
        if (!st.directPresentWorldStarted ||
            !ng.renderedWorldTargetsValid ||
            !st.directPresentDevice ||
            !st.directPresentSrvHeap ||
            !ng.bindlessSamplerHeap ||
            st.directPresentSrvDescriptorSize == 0u ||
            !st.directPresentDepthD3D12 ||
            !ng.directPresentThinGBufferD3D12)
        {
            return false;
        }

        const U64 effectiveSerial = st.dxrPrePostActiveSlotValid ? st.dxrPrePostTargetSerial : st.directPresentFrameSerial;
        const U32 renderedSlot = st.dxrPrePostActiveSlotValid
            ? st.dxrPrePostActiveSlot
            : ((st.directPresentFrameSerial > 0u)
                   ? static_cast<U32>((st.directPresentFrameSerial - 1u) % kDirectNativeSrvFrameRegionCount)
                   : 0u);
        const U32 frameDescBase = renderedSlot * kDirectNativeSrvHeapDescriptors;

        auto slotCpuHandle = [&](U32 logicalSlot) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            D3D12_CPU_DESCRIPTOR_HANDLE h = st.directPresentSrvHeap->GetCPUDescriptorHandleForHeapStart();
            h.ptr += static_cast<SIZE_T>(frameDescBase + logicalSlot) * st.directPresentSrvDescriptorSize;
            return h;
        };

        // Phase 2 (F2): Feed DXR & ReSTIR DI the same pre-alpha opaque(+mirror-glass) depth snapshot as DLSS-RR
        // whenever valid so hair/body depth writes never pair with the backing wall's G-buffer normal/albedo.
        const bool useOpaqueShoreDepthForDxr =
            st.waterOpaqueShoreDepthValidThisFrame &&
            (st.waterOpaqueShoreDepthD3D12 != nullptr) &&
            (st.waterOpaqueShoreDepthWidth == ng.targetsWidth) &&
            (st.waterOpaqueShoreDepthHeight == ng.targetsHeight);
        ID3D12Resource* const dxrDepthRes = useOpaqueShoreDepthForDxr
            ? st.waterOpaqueShoreDepthD3D12
            : st.directPresentDepthD3D12;
        D3D12_SHADER_RESOURCE_VIEW_DESC depthSrv = {};
        depthSrv.Format = DXGI_FORMAT_R32_FLOAT;
        depthSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        depthSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        depthSrv.Texture2D.MostDetailedMip = 0u;
        depthSrv.Texture2D.MipLevels = 1u;
        st.directPresentDevice->CreateShaderResourceView(
            dxrDepthRes, &depthSrv, slotCpuHandle(8201u));

        D3D12_SHADER_RESOURCE_VIEW_DESC gbSrv = {};
        gbSrv.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        gbSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        gbSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        gbSrv.Texture2D.MostDetailedMip = 0u;
        gbSrv.Texture2D.MipLevels = 1u;
        st.directPresentDevice->CreateShaderResourceView(
            ng.directPresentThinGBufferD3D12, &gbSrv, slotCpuHandle(8202u));

        if (ng.directPresentPrimaryAlbedoD3D12 != nullptr)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC albSrv = {};
            albSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            albSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            albSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            albSrv.Texture2D.MostDetailedMip = 0u;
            albSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(
                ng.directPresentPrimaryAlbedoD3D12, &albSrv, slotCpuHandle(kDirectNativeDxrPrimaryAlbedoSrvSlot));
        }
        if (ng.directPresentVelocityD3D12 != nullptr)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC velSrv = {};
            velSrv.Format = DXGI_FORMAT_R16G16_FLOAT;
            velSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            velSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            velSrv.Texture2D.MostDetailedMip = 0u;
            velSrv.Texture2D.MipLevels = 1u;
            st.directPresentDevice->CreateShaderResourceView(
                ng.directPresentVelocityD3D12, &velSrv, slotCpuHandle(kDirectNativeDxrVelocitySrvSlot));
        }

        auto writeDxrTex2dUav = [&](ID3D12Resource* uavRes, U32 logicalSlot) noexcept {
            DXGI_FORMAT uavFmt = DXGI_FORMAT_R8G8B8A8_UNORM;
            if (uavRes)
            {
                const DXGI_FORMAT resFmt = uavRes->GetDesc().Format;
                if (resFmt != DXGI_FORMAT_UNKNOWN && resFmt != DXGI_FORMAT_R8G8B8A8_TYPELESS)
                {
                    uavFmt = resFmt;
                }
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
            uavDesc.Format = uavFmt;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uavDesc.Texture2D.MipSlice = 0u;
            uavDesc.Texture2D.PlaneSlice = 0u;
            st.directPresentDevice->CreateUnorderedAccessView(
                uavRes, nullptr, &uavDesc, slotCpuHandle(logicalSlot));
        };
        writeDxrTex2dUav(reflUavTex, kDirectNativeDxrReflUavSlot);
        writeDxrTex2dUav(shadowUavTex, kDirectNativeDxrShadowUavSlot);
        if (ng.rrDiffuseAlbedoD3D12 && ng.rrSpecularAlbedoD3D12 && ng.rrNormalRoughnessD3D12)
        {
            writeDxrTex2dUav(ng.rrDiffuseAlbedoD3D12, 8235u);
            writeDxrTex2dUav(ng.rrSpecularAlbedoD3D12, 8236u);
            writeDxrTex2dUav(ng.rrNormalRoughnessD3D12, 8237u);
            if (ng.rrHitDistanceD3D12)
            {
                writeDxrTex2dUav(ng.rrHitDistanceD3D12, kDirectNativeDxrRrHitDistUavSlot);
            }
        }

        const U32 slotInstCount = ng.dxrInstanceCountSlot[renderedSlot];
        ID3D12Resource* slotMetaBuf = ng.dxrInstanceMetaUpload[renderedSlot];

        outScene->srvHeap = st.directPresentSrvHeap;
        outScene->samplerHeap = ng.bindlessSamplerHeap;
        outScene->srvFrameDescriptorBase = frameDescBase;
        outScene->reflUavLogicalSlot = kDirectNativeDxrReflUavSlot;
        outScene->shadowUavLogicalSlot = kDirectNativeDxrShadowUavSlot;
        outScene->instanceCount = slotInstCount;
        // The bridge reads the arena after the raster submission on the same queue.
        // Bridge fence values guard the BLAS cache separately.
        if (consumerQueue && consumerQueue == st.directPresentQueue && st.directPresentFence &&
            (st.dxrPrePostActiveSlotValid || !st.directPresentSubmissionUnfenced) &&
            st.submittedDxrStaticSceneSerial != 0u &&
            st.submittedDxrStaticSceneSerial == effectiveSerial &&
            st.submittedDxrStaticWorldFence != 0u &&
            st.directPresentFence->GetCompletedValue() != UINT64_MAX)
        {
            outScene->staticVbResource = st.directPresentStaticVertexDefault;
            outScene->staticIbResource = st.directPresentStaticIndexDefault;
            const auto& range = st.submittedDxrStaticRange;
            outScene->staticVertexCount = range.vertexCount;
            outScene->staticIndexCount = range.indexCount;
            outScene->staticContentRevision = range.contentRevision;
            outScene->staticFirstIndex = range.firstIndex;
            outScene->staticBaseVertex = range.baseVertex;
            outScene->staticWorldSerial = st.submittedDxrStaticSceneSerial;
            outScene->staticWorldFence = st.submittedDxrStaticWorldFence;
            std::copy(st.submittedDxrStaticWorldTransform.begin(), st.submittedDxrStaticWorldTransform.end(),
                      outScene->staticWorldTransform);
        }
        outScene->skinnedVbResource =
            (ng.lastDispatchedSkinnedVerts > 0u) ? ng.skinnedCurrVertexDefault : nullptr;
        outScene->riggedIbResource = ng.riggedIndexDefault;
        outScene->skinnedVertexCount =
            (ng.skinnedCurrVertexDefault != nullptr) ? ng.lastDispatchedSkinnedVerts : 0u;
        outScene->riggedIndexCount =
            (ng.riggedIndexDefault != nullptr) ? ng.gpuUploadedRiggedIndices : 0u;
        outScene->instanceMetaGpuVa =
            (slotMetaBuf != nullptr && slotInstCount > 0u) ? slotMetaBuf->GetGPUVirtualAddress() : 0ull;
        const bool useOpaqueShoreDepthOut =
            st.waterOpaqueShoreDepthValidThisFrame &&
            (st.waterOpaqueShoreDepthD3D12 != nullptr) &&
            (st.waterOpaqueShoreDepthWidth == ng.targetsWidth) &&
            (st.waterOpaqueShoreDepthHeight == ng.targetsHeight);
        outScene->depthResource = useOpaqueShoreDepthOut
            ? st.waterOpaqueShoreDepthD3D12
            : st.directPresentDepthD3D12;
        outScene->depthIsPixelShaderResource = useOpaqueShoreDepthOut;
        outScene->waterRtActive =
            ng.waterRtTargetsValidThisFrame &&
            ng.waterRtDrawnThisFrame &&
            (ng.waterRtSurfD3D12 != nullptr) &&
            (ng.waterRtHalfReflD3D12 != nullptr) &&
            (ng.waterRtPrevReflD3D12 != nullptr);
        outScene->waterRtSurfResource = outScene->waterRtActive ? ng.waterRtSurfD3D12 : nullptr;
        outScene->waterRtHalfReflResource = outScene->waterRtActive ? ng.waterRtHalfReflD3D12 : nullptr;
        outScene->normalRoughnessResource = ng.directPresentThinGBufferD3D12;
        outScene->primaryAlbedoResource = ng.directPresentPrimaryAlbedoD3D12;
        outScene->velocityResource = ng.directPresentVelocityD3D12;
        outScene->punctualLightCount = ng.lastFramePunctualLightCount;
        outScene->restirOpaqueActive = ng.restirDiOpaqueHandledThisFrame ? 1u : 0u;
        outScene->camNearZ = ng.lastFrameCamNearZ;
        outScene->camFarZ = ng.lastFrameCamFarZ;
        for (int mi = 0; mi < 4; ++mi)
        {
            outScene->restirLightSlotChangedMask[mi] = ng.lastFramePunctualLightSlotChangedMask[mi];
        }

        const auto& slotInvVp = ng.dxrSlotInvViewProj[renderedSlot];
        double slotInvNormSq = 0.0;
        for (float v : slotInvVp) slotInvNormSq += static_cast<double>(v) * static_cast<double>(v);
        const auto* pktSlot = activeCutoverScenePacketSlot();
        const auto& activeInvVp = pktSlot ? pktSlot->invViewProjMatrix : st.invViewProjMatrix;
        const auto& activeSunDir = pktSlot ? pktSlot->sunDirection : st.sunDirection;
        const auto& activeCamOrigin = pktSlot ? pktSlot->cameraOrigin : st.cameraOrigin;
        if (slotInvNormSq > 1e-12)
        {
            std::memcpy(outScene->invViewProj, slotInvVp.data(), sizeof(outScene->invViewProj));
        }
        else
        {
            std::memcpy(outScene->invViewProj, activeInvVp.data(), sizeof(outScene->invViewProj));
        }
        outScene->sunDirWorld[0] = activeSunDir[0];
        outScene->sunDirWorld[1] = activeSunDir[1];
        outScene->sunDirWorld[2] = activeSunDir[2];
        outScene->sunDirWorld[3] = 256.0f;
        outScene->cameraOriginWorld[0] = activeCamOrigin[0];
        outScene->cameraOriginWorld[1] = activeCamOrigin[1];
        outScene->cameraOriginWorld[2] = activeCamOrigin[2];
        outScene->cameraOriginWorld[3] = 0.35f;
        FiredodoRenderSettingsSnapshot dxrSettingsFallback{};
        const auto& dxrPktSettings = firedodoCoreActiveRenderSettings(dxrSettingsFallback);
        outScene->rtxShadowPenumbra = std::isfinite(dxrPktSettings.renderRtxShadowPenumbra)
            ? std::clamp(dxrPktSettings.renderRtxShadowPenumbra, 0.0f, 2.5f)
            : 1.0f;
        return outScene->samplerHeap != nullptr &&
               outScene->instanceMetaGpuVa != 0ull &&
               outScene->instanceCount > 0u;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeRrGuideResourcesV1(
    ID3D12Resource** outDiffuse,
    ID3D12Resource** outSpecular,
    ID3D12Resource** outNormals,
    std::uint32_t* outRenderW,
    std::uint32_t* outRenderH,
    ID3D12Resource** outHitDistance) noexcept
{
    if (outDiffuse) *outDiffuse = nullptr;
    if (outSpecular) *outSpecular = nullptr;
    if (outNormals) *outNormals = nullptr;
    if (outRenderW) *outRenderW = 0u;
    if (outRenderH) *outRenderH = 0u;
    if (outHitDistance) *outHitDistance = nullptr;
    try
    {
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        auto& ng = nextGenState();
        if (!ng.rrDiffuseAlbedoD3D12 || !ng.rrSpecularAlbedoD3D12 || !ng.rrNormalRoughnessD3D12 ||
            ng.rrGuideTargetsWidth == 0u || ng.rrGuideTargetsHeight == 0u)
        {
            return false;
        }
        if (outDiffuse) *outDiffuse = ng.rrDiffuseAlbedoD3D12;
        if (outSpecular) *outSpecular = ng.rrSpecularAlbedoD3D12;
        if (outNormals) *outNormals = ng.rrNormalRoughnessD3D12;
        if (outRenderW) *outRenderW = ng.rrGuideTargetsWidth;
        if (outRenderH) *outRenderH = ng.rrGuideTargetsHeight;
        if (outHitDistance) *outHitDistance = ng.rrHitDistanceD3D12;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

namespace
{
    FiredodoNativeRrJitterProof* sRrJitterProofPtr = nullptr;
}

FiredodoNativeRrJitterProof* firedodoExchangeRrJitterProofForTest(FiredodoNativeRrJitterProof* proof) noexcept
{
    FiredodoNativeRrJitterProof* const prev = sRrJitterProofPtr;
    sRrJitterProofPtr = proof;
    return prev;
}

bool firedodoQueryDirectNativeJitterPixels(float* outX, float* outY) noexcept
{
    if (outX) *outX = 0.0f;
    if (outY) *outY = 0.0f;
    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        if (!st.directPresentWorldStarted || !nextGenState().renderedWorldTargetsValid)
        {
            return false;
        }
        const auto* pktSlot = activeCutoverScenePacketSlot();
        const auto& activeJitter = pktSlot ? pktSlot->jitterPixels : st.jitterPixels;
        if (outX) *outX = activeJitter[0];
        if (outY) *outY = activeJitter[1];
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrStaticSnapshotMetaV1(
    ID3D12CommandQueue* consumerQueue,
    std::uint64_t* outSnapshotEpoch,
    std::size_t* outPartCount,
    std::uint64_t* outSceneSerial,
    std::uint64_t* outWorldFence,
    ID3D12Resource** outStaticVbResource,
    ID3D12Resource** outStaticIbResource) noexcept
{
    if (outSnapshotEpoch) *outSnapshotEpoch = 0u;
    if (outPartCount) *outPartCount = 0u;
    if (outSceneSerial) *outSceneSerial = 0u;
    if (outWorldFence) *outWorldFence = 0u;
    if (outStaticVbResource) *outStaticVbResource = nullptr;
    if (outStaticIbResource) *outStaticIbResource = nullptr;
    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        auto& ng = nextGenState();
        const U64 effectiveSerial = st.dxrPrePostActiveSlotValid ? st.dxrPrePostTargetSerial : st.directPresentFrameSerial;
        if (!consumerQueue || consumerQueue != st.directPresentQueue || !st.directPresentFence ||
            (!st.dxrPrePostActiveSlotValid && st.directPresentSubmissionUnfenced) ||
            st.submittedDxrStaticSceneSerial == 0u ||
            st.submittedDxrStaticSceneSerial != effectiveSerial ||
            st.submittedDxrStaticWorldFence == 0u ||
            st.directPresentFence->GetCompletedValue() == UINT64_MAX ||
            ng.submittedDxrStaticParts.empty() ||
            !st.directPresentStaticVertexDefault ||
            !st.directPresentStaticIndexDefault)
        {
            return false;
        }
        if (outSnapshotEpoch) *outSnapshotEpoch = ng.submittedDxrStaticSnapshotEpoch;
        if (outPartCount) *outPartCount = ng.submittedDxrStaticParts.size();
        if (outSceneSerial) *outSceneSerial = st.submittedDxrStaticSceneSerial;
        if (outWorldFence) *outWorldFence = st.submittedDxrStaticWorldFence;
        if (outStaticVbResource) *outStaticVbResource = st.directPresentStaticVertexDefault;
        if (outStaticIbResource) *outStaticIbResource = st.directPresentStaticIndexDefault;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrStaticPartsV1(
    ID3D12CommandQueue* consumerQueue,
    std::vector<FiredodoDxrStaticPartV1>* outParts,
    uint64_t* outSceneSerial,
    uint64_t* outWorldFence,
    ID3D12Resource** outStaticVbResource,
    ID3D12Resource** outStaticIbResource) noexcept
{
    if (outParts) outParts->clear();
    if (outSceneSerial) *outSceneSerial = 0u;
    if (outWorldFence) *outWorldFence = 0u;
    if (outStaticVbResource) *outStaticVbResource = nullptr;
    if (outStaticIbResource) *outStaticIbResource = nullptr;
    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        auto& ng = nextGenState();
        const U64 effectiveSerial = st.dxrPrePostActiveSlotValid ? st.dxrPrePostTargetSerial : st.directPresentFrameSerial;
        if (!consumerQueue || consumerQueue != st.directPresentQueue || !st.directPresentFence ||
            (!st.dxrPrePostActiveSlotValid && st.directPresentSubmissionUnfenced) ||
            st.submittedDxrStaticSceneSerial == 0u ||
            st.submittedDxrStaticSceneSerial != effectiveSerial ||
            st.submittedDxrStaticWorldFence == 0u ||
            st.directPresentFence->GetCompletedValue() == UINT64_MAX ||
            ng.submittedDxrStaticParts.empty() ||
            !st.directPresentStaticVertexDefault ||
            !st.directPresentStaticIndexDefault)
        {
            return false;
        }
        if (outParts) *outParts = ng.submittedDxrStaticParts;
        if (outSceneSerial) *outSceneSerial = st.submittedDxrStaticSceneSerial;
        if (outWorldFence) *outWorldFence = st.submittedDxrStaticWorldFence;
        if (outStaticVbResource) *outStaticVbResource = st.directPresentStaticVertexDefault;
        if (outStaticIbResource) *outStaticIbResource = st.directPresentStaticIndexDefault;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool firedodoQueryDirectNativeDxrSkinnedPartsV1(
    ID3D12CommandQueue* consumerQueue,
    std::vector<FiredodoDxrStaticPartV1>* outParts,
    std::vector<std::uint64_t>* outSliceKeys,
    std::vector<std::uint64_t>* outPoseHashes,
    uint64_t* outSceneSerial,
    uint64_t* outWorldFence,
    ID3D12Resource** outSkinnedVbResource,
    ID3D12Resource** outRiggedIbResource) noexcept
{
    if (outParts) outParts->clear();
    if (outSliceKeys) outSliceKeys->clear();
    if (outPoseHashes) outPoseHashes->clear();
    if (outSceneSerial) *outSceneSerial = 0u;
    if (outWorldFence) *outWorldFence = 0u;
    if (outSkinnedVbResource) *outSkinnedVbResource = nullptr;
    if (outRiggedIbResource) *outRiggedIbResource = nullptr;
    try
    {
        auto& st = nativeCutoverState();
        std::lock_guard<std::recursive_mutex> renderLock(firedodoUiCoreRenderFrameMutex());
        auto& ng = nextGenState();
        const U64 effectiveSerial = st.dxrPrePostActiveSlotValid ? st.dxrPrePostTargetSerial : st.directPresentFrameSerial;
        if (!consumerQueue || consumerQueue != st.directPresentQueue || !st.directPresentFence ||
            (!st.dxrPrePostActiveSlotValid && st.directPresentSubmissionUnfenced) ||
            st.submittedDxrStaticSceneSerial == 0u ||
            st.submittedDxrStaticSceneSerial != effectiveSerial ||
            st.submittedDxrStaticWorldFence == 0u ||
            st.directPresentFence->GetCompletedValue() == UINT64_MAX ||
            ng.submittedDxrSkinnedParts.empty() ||
            !ng.submittedDxrSkinnedVbResource ||
            !ng.submittedDxrRiggedIbResource)
        {
            return false;
        }
        if (outParts) *outParts = ng.submittedDxrSkinnedParts;
        if (outSliceKeys) *outSliceKeys = ng.submittedDxrSkinnedSliceKeys;
        if (outPoseHashes) *outPoseHashes = ng.submittedDxrSkinnedPoseHashes;
        if (outSceneSerial) *outSceneSerial = st.submittedDxrStaticSceneSerial;
        if (outWorldFence) *outWorldFence = st.submittedDxrStaticWorldFence;
        if (outSkinnedVbResource) *outSkinnedVbResource = ng.submittedDxrSkinnedVbResource;
        if (outRiggedIbResource) *outRiggedIbResource = ng.submittedDxrRiggedIbResource;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

uint32_t firedodoQueryDirectNativeDxrHdrCompositeCountForTest() noexcept
{
    return nextGenState().dxrHdrCompositeCount.load(std::memory_order_relaxed);
}

std::uint64_t firedodoQueryDirectNativeStaticArenaGeneration() noexcept
{
    return nativeCutoverState().staticArenaGeneration;
}

void firedodoQueryDirectNativePhase11Telemetry(
    uint32_t* outBindlessActive,
    uint32_t* outIndirectActive,
    uint32_t* outIndirectBucketsDrawn,
    uint64_t* outGpuBcnEncodedTotal,
    uint64_t* outGpuBcnDiskQueuedTotal) noexcept
{
    auto& ng = nextGenState();
    if (outBindlessActive)
    {
        *outBindlessActive = ng.phase11BindlessActive.load(std::memory_order_relaxed);
    }
    if (outIndirectActive)
    {
        *outIndirectActive = ng.phase11IndirectActive.load(std::memory_order_relaxed);
    }
    if (outIndirectBucketsDrawn)
    {
        *outIndirectBucketsDrawn = ng.phase11IndirectBucketsDrawn.load(std::memory_order_relaxed);
    }
    if (outGpuBcnEncodedTotal)
    {
        *outGpuBcnEncodedTotal = ng.gpuBcnEncodedTotal.load(std::memory_order_relaxed);
    }
    if (outGpuBcnDiskQueuedTotal)
    {
        *outGpuBcnDiskQueuedTotal = ng.gpuBcnDiskQueuedTotal.load(std::memory_order_relaxed);
    }
}

void firedodoQueryDirectNativeStreamingV2Telemetry(
    uint64_t* outGpuBcnBc7EncodedTotal,
    uint64_t* outMipFeedbackHarvestCount) noexcept
{
    auto& ng = nextGenState();
    if (outGpuBcnBc7EncodedTotal)
    {
        *outGpuBcnBc7EncodedTotal = ng.gpuBcnBc7EncodedTotal.load(std::memory_order_relaxed);
    }
    if (outMipFeedbackHarvestCount)
    {
        *outMipFeedbackHarvestCount = gpuMipFeedbackTable().harvestCount.load(std::memory_order_relaxed);
    }
}

std::uint8_t firedodoQueryWorldTexPoolGpuMipFeedback(std::uint32_t poolIdx) noexcept
{
    if (!firedodoCoreGpuMipFeedbackEnabled() || poolIdx >= kDirectNativeWorldTexSlotCount)
    {
        return 0xFFu;
    }
    const std::uint8_t val = gpuMipFeedbackTable().minMip[poolIdx].load(std::memory_order_relaxed);
    return (val < 16u) ? val : 0xFFu;
}

std::uint8_t firedodoQueryWorldTexSrvSlotGpuMipFeedback(std::uint32_t srvSlot) noexcept
{
    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
    return firedodoQueryWorldTexPoolGpuMipFeedback(wi);
}

void firedodoResetWorldTexPoolGpuMipFeedback(std::uint32_t poolIdx) noexcept
{
    if (poolIdx < kDirectNativeWorldTexSlotCount)
    {
        gpuMipFeedbackTable().minMip[poolIdx].store(0xFFu, std::memory_order_relaxed);
    }
}

bool firedodoIsGpuMipFeedbackEnabled() noexcept
{
    return firedodoCoreGpuMipFeedbackEnabled();
}

bool firedodoWorldTexPoolHasSemiAlpha(std::uint32_t poolIdx) noexcept
{
    if (poolIdx >= kDirectNativeWorldTexSlotCount)
    {
        return false;
    }
    return gpuMipFeedbackTable().hasSemiAlpha[poolIdx].load(std::memory_order_acquire) != 0u;
}

