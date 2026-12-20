// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_arenas.cpp
 * @brief Upload, Indirect, Cluster, MipFeedback, and Static/Rigged Arena implementations (M2f).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_arenas_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_d3d12_vram_governor_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_d3d12_reserved_arena_internal.h"
#include "firedodo_d3d12_compact_rigged_vb_internal.h"
#include "firedodo_d3d12_pos_shadow_vb_internal.h"
#include "llerror.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <vector>

extern const char* firedodoGetBindlessClusterBuildComputeHlsl() noexcept;
extern bool firedodoCompileD3D12Sm66BindlessBytecode(
    ID3D12Device* dev,
    const char* cacheTag,
    const char* hlslSrc,
    std::size_t hlslLen,
    const char* entryPoint,
    const char* targetProfile,
    const D3D_SHADER_MACRO* defines,
    std::vector<std::uint8_t>& outBytecode,
    std::string* outError = nullptr) noexcept;

namespace firedodo_d3d12_cutover
{
    U32 computeRestrainedUploadGrowBytes(U32 requiredBytes, U32 existingCapBytes) noexcept
    {
        constexpr U64 k4MB = 4ull * 1024ull * 1024ull;
        constexpr U64 k16MB = 16ull * 1024ull * 1024ull;
        constexpr U64 k64MB = 64ull * 1024ull * 1024ull;
        constexpr U64 kMaxUploadCap = 0x7FFF0000ull;
        const U64 alignedReq = (static_cast<U64>(std::max<U32>(requiredBytes, 65536u)) + 65535ull) & ~65535ull;
        if (alignedReq > k64MB || existingCapBytes >= static_cast<U32>(k64MB))
        {
            const U64 grown125 = (alignedReq + (alignedReq >> 2u) + 65535ull) & ~65535ull;
            return static_cast<U32>(std::min<U64>(std::max<U64>(alignedReq, grown125), kMaxUploadCap));
        }
        // Round 44: give >4 MB upload buffers +50% (and 2x doubling up to 16 MB) headroom so
        // riggedDeltaUpload, skinFrameUpload, and texUploadArena cut synchronous UPLOAD creates
        // in half during club ramp-up (leaving <=4 MB doubling unchanged for R41).
        if (alignedReq > k4MB)
        {
            const U64 grown150 = (alignedReq + (alignedReq >> 1u) + 65535ull) & ~65535ull;
            U64 target = grown150;
            if (existingCapBytes > 0u && alignedReq <= k16MB)
            {
                const U64 doubled = (static_cast<U64>(existingCapBytes) * 2ull + 65535ull) & ~65535ull;
                target = std::max<U64>(target, std::min<U64>(doubled, k16MB));
            }
            const U64 grownSub64 = std::min<U64>(k64MB, target);
            return static_cast<U32>(std::max<U64>(alignedReq, grownSub64));
        }
        // Round 41: give sub-4 MB growth buffers geometric headroom instead of exact 64 KB steps
        // so club draw ramp-up does not trigger dozens of synchronous CreateCommittedResource(UPLOAD) calls.
        if (existingCapBytes > 0u)
        {
            const U64 doubled = (static_cast<U64>(existingCapBytes) * 2ull + 65535ull) & ~65535ull;
            const U64 grownSmall = std::min<U64>(k4MB, std::max<U64>(alignedReq, doubled));
            return static_cast<U32>(std::min<U64>(grownSmall, kMaxUploadCap));
        }
        return static_cast<U32>(std::min<U64>(alignedReq, kMaxUploadCap));
    }

    bool ensureDirectNativeUploadBuffer(
        ID3D12Device* dev,
        U32 requiredBytes,
        ID3D12Resource*& inoutBuf,
        U32& inoutCapBytes,
        void** inoutMappedPtr,
        bool allowImmediateShrink,
        const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        if (!dev || requiredBytes == 0u) return false;
        const U32 alignedReqBytes = (std::max<U32>(requiredBytes, 65536u) + 65535u) & ~65535u;
        if (inoutBuf &&
            inoutCapBytes >= requiredBytes &&
            (!allowImmediateShrink || inoutCapBytes <= 4u * 1024u * 1024u || inoutCapBytes <= alignedReqBytes * 2u) &&
            (!inoutMappedPtr || *inoutMappedPtr != nullptr))
        {
            return true;
        }
        const bool isShrinkAlloc = (inoutBuf != nullptr && inoutCapBytes >= requiredBytes && allowImmediateShrink);
        const U32 alignedBytes = isShrinkAlloc
            ? alignedReqBytes
            : computeRestrainedUploadGrowBytes(requiredBytes, inoutCapBytes);

        auto& cutoverSt = nativeCutoverState();
        const bool deferOldToFenceQueue =
            (inoutBuf != nullptr) &&
            (cutoverSt.directPresentFence != nullptr) &&
            (cutoverSt.directPresentDevice == dev);
        if (deferOldToFenceQueue)
        {
            try
            {
                cutoverSt.deferredReleaseQueue.reserve(cutoverSt.deferredReleaseQueue.size() + 1u);
            }
            catch (...)
            {
                return false;
            }
        }

        D3D12_HEAP_PROPERTIES uploadHeap = {};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
        uploadHeap.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
        uploadHeap.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
        uploadHeap.CreationNodeMask = 1u;
        uploadHeap.VisibleNodeMask = 1u;

        D3D12_RESOURCE_DESC bufDesc = {};
        bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufDesc.Alignment = 0u;
        bufDesc.Width = alignedBytes;
        bufDesc.Height = 1u;
        bufDesc.DepthOrArraySize = 1;
        bufDesc.MipLevels = 1;
        bufDesc.Format = DXGI_FORMAT_UNKNOWN;
        bufDesc.SampleDesc.Count = 1u;
        bufDesc.SampleDesc.Quality = 0u;
        bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        bufDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        ID3D12Resource* newBuf = nullptr;
        NativeSceneCpuPhaseScope createCpu(cpuProbe, NativeSceneCpuPhase::UploadResourceCreate);
        // Round 44: avoid redundant OS/driver zero-fill on large UPLOAD staging buffers (fallback NONE).
        HRESULT createHr = dev->CreateCommittedResource(
                &uploadHeap,
                D3D12_HEAP_FLAG_CREATE_NOT_ZEROED,
                &bufDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&newBuf));
        if (FAILED(createHr) || !newBuf)
        {
            if (newBuf) { newBuf->Release(); newBuf = nullptr; }
            createHr = dev->CreateCommittedResource(
                    &uploadHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &bufDesc,
                    D3D12_RESOURCE_STATE_GENERIC_READ,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&newBuf));
        }
        createCpu.finish();
        if (FAILED(createHr) || !newBuf)
        {
            if (newBuf) newBuf->Release();
            return false;
        }
        (void)newBuf->SetName(L"Firedodo_ArenaUpload");
        void* newMappedPtr = nullptr;
        if (inoutMappedPtr)
        {
            const D3D12_RANGE emptyRead = {0u, 0u};
            NativeSceneCpuPhaseScope mapCpu(cpuProbe, NativeSceneCpuPhase::UploadResourceMap);
            const HRESULT mapHr = newBuf->Map(0u, &emptyRead, &newMappedPtr);
            mapCpu.finish();
            if (FAILED(mapHr) || !newMappedPtr)
            {
                newBuf->Release();
                return false;
            }
        }

        ID3D12Resource* oldBuf = inoutBuf;
        const U32 oldCapBytes = inoutCapBytes;
        const bool oldWasMapped = inoutMappedPtr && *inoutMappedPtr != nullptr;
        inoutBuf = newBuf;
        inoutCapBytes = alignedBytes;
        if (inoutMappedPtr) *inoutMappedPtr = newMappedPtr;
        if (oldBuf)
        {
            if (oldWasMapped) oldBuf->Unmap(0u, nullptr);
            if (deferOldToFenceQueue)
            {
                cutoverSt.deferredReleaseQueue.push_back(
                    {oldBuf, cutoverSt.directPresentFenceValue + 1u, static_cast<U64>(oldCapBytes)});
            }
            else
            {
                oldBuf->Release();
            }
        }
        return true;
    }

    void writeIndirectCullSlotDescriptorsLocked(
        ID3D12Device* dev,
        DirectNativeNextGenState& ng,
        U32 slot,
        U32 cullDrawCount,
        ID3D12Resource* boundsResOverride) noexcept
    {
        const auto& st = nativeCutoverState();
        ID3D12Resource* const activeBoundsRes = boundsResOverride ? boundsResOverride : ng.gpuCullBoundsDefault;
        if (!dev || !st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return;
        const U32 safeDrawElems = std::max<U32>(1u, cullDrawCount);
        const U32 visRawUints = std::max<U32>(1u, ng.indirectVisFlagsCapDraws);
        const U32 grpRawUints = std::max<U32>(24u, ng.indirectGroupCapGroups * 24u);
        const U32 argsRawUints = std::max<U32>(6u, 27u * ng.indirectArgsMaxDrawsPerBucket * 6u);

        D3D12_SHADER_RESOURCE_VIEW_DESC boundsSrv = {};
        boundsSrv.Format = DXGI_FORMAT_UNKNOWN;
        boundsSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        boundsSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        boundsSrv.Buffer.FirstElement = 0u;
        boundsSrv.Buffer.NumElements = safeDrawElems;
        boundsSrv.Buffer.StructureByteStride = sizeof(FiredodoGpuCullBounds);

        D3D12_SHADER_RESOURCE_VIEW_DESC nullBoundsSrv = boundsSrv;
        nullBoundsSrv.Buffer.NumElements = 1u;

        D3D12_SHADER_RESOURCE_VIEW_DESC hizSrv = {};
        hizSrv.Format = DXGI_FORMAT_R32_FLOAT;
        hizSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        hizSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        hizSrv.Texture2D.MostDetailedMip = 0u;
        hizSrv.Texture2D.MipLevels = std::max<U32>(1u, ng.hiZMipCount);

        D3D12_SHADER_RESOURCE_VIEW_DESC nullHizSrv = hizSrv;
        nullHizSrv.Texture2D.MipLevels = 1u;

        auto makeRawSrv = [](U32 numUints) noexcept -> D3D12_SHADER_RESOURCE_VIEW_DESC {
            D3D12_SHADER_RESOURCE_VIEW_DESC d = {};
            d.Format = DXGI_FORMAT_R32_TYPELESS;
            d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            d.Buffer.FirstElement = 0u;
            d.Buffer.NumElements = std::max<U32>(1u, numUints);
            d.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
            return d;
        };
        auto makeRawUav = [](U32 numUints) noexcept -> D3D12_UNORDERED_ACCESS_VIEW_DESC {
            D3D12_UNORDERED_ACCESS_VIEW_DESC d = {};
            d.Format = DXGI_FORMAT_R32_TYPELESS;
            d.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            d.Buffer.FirstElement = 0u;
            d.Buffer.NumElements = std::max<U32>(1u, numUints);
            d.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            return d;
        };

        const auto nullRawSrv = makeRawSrv(1u);
        const auto nullRawUav = makeRawUav(1u);
        const auto visSrv = makeRawSrv(visRawUints);
        const auto visUav = makeRawUav(visRawUints);
        const auto grpSrv = makeRawSrv(grpRawUints);
        const auto grpUav = makeRawUav(grpRawUints);
        const auto cntUav = makeRawUav(64u);
        const auto argUav = makeRawUav(argsRawUints);

        // Block 0 (0..7): Stage 1 Classify (t0=bounds, t1=hiz, u0=vis[0], u1=groupCounts)
        dev->CreateShaderResourceView(activeBoundsRes, &boundsSrv, indirectSvCpuHandle(ng, slot, 0u));
        dev->CreateShaderResourceView(
            ng.directPresentHiZPyramidD3D12,
            ng.directPresentHiZPyramidD3D12 ? &hizSrv : &nullHizSrv,
            indirectSvCpuHandle(ng, slot, 1u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, indirectSvCpuHandle(ng, slot, 2u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, indirectSvCpuHandle(ng, slot, 3u));
        dev->CreateUnorderedAccessView(ng.indirectVisFlagsDefault[0], nullptr, &visUav, indirectSvCpuHandle(ng, slot, 4u));
        dev->CreateUnorderedAccessView(ng.indirectGroupCountsDefault, nullptr, &grpUav, indirectSvCpuHandle(ng, slot, 5u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 6u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 7u));

        // Block 1 (8..15): Prefix Scan (t3=groupCounts, u1=groupOffsets, u2=bucketCounts)
        dev->CreateShaderResourceView(nullptr, &nullBoundsSrv, indirectSvCpuHandle(ng, slot, 8u));
        dev->CreateShaderResourceView(nullptr, &nullHizSrv, indirectSvCpuHandle(ng, slot, 9u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, indirectSvCpuHandle(ng, slot, 10u));
        dev->CreateShaderResourceView(ng.indirectGroupCountsDefault, &grpSrv, indirectSvCpuHandle(ng, slot, 11u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 12u));
        dev->CreateUnorderedAccessView(ng.indirectGroupOffsetsDefault, nullptr, &grpUav, indirectSvCpuHandle(ng, slot, 13u));
        dev->CreateUnorderedAccessView(ng.indirectBucketCountsDefault, nullptr, &cntUav, indirectSvCpuHandle(ng, slot, 14u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 15u));

        // Block 2 (16..23): Stage 1 Emit (t0=bounds, t2=vis[0], t3=groupOffsets, u3=indirectArgs)
        dev->CreateShaderResourceView(activeBoundsRes, &boundsSrv, indirectSvCpuHandle(ng, slot, 16u));
        dev->CreateShaderResourceView(nullptr, &nullHizSrv, indirectSvCpuHandle(ng, slot, 17u));
        dev->CreateShaderResourceView(ng.indirectVisFlagsDefault[0], &visSrv, indirectSvCpuHandle(ng, slot, 18u));
        dev->CreateShaderResourceView(ng.indirectGroupOffsetsDefault, &grpSrv, indirectSvCpuHandle(ng, slot, 19u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 20u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 21u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 22u));
        dev->CreateUnorderedAccessView(ng.indirectArgsDefault, nullptr, &argUav, indirectSvCpuHandle(ng, slot, 23u));

        // Block 3 (24..31): Stage 2 Classify (t0=bounds, t1=hiz, t2=vis[0], u0=vis[1], u1=groupCounts)
        dev->CreateShaderResourceView(activeBoundsRes, &boundsSrv, indirectSvCpuHandle(ng, slot, 24u));
        dev->CreateShaderResourceView(
            ng.directPresentHiZPyramidD3D12,
            ng.directPresentHiZPyramidD3D12 ? &hizSrv : &nullHizSrv,
            indirectSvCpuHandle(ng, slot, 25u));
        dev->CreateShaderResourceView(ng.indirectVisFlagsDefault[0], &visSrv, indirectSvCpuHandle(ng, slot, 26u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, indirectSvCpuHandle(ng, slot, 27u));
        dev->CreateUnorderedAccessView(ng.indirectVisFlagsDefault[1], nullptr, &visUav, indirectSvCpuHandle(ng, slot, 28u));
        dev->CreateUnorderedAccessView(ng.indirectGroupCountsDefault, nullptr, &grpUav, indirectSvCpuHandle(ng, slot, 29u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 30u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 31u));

        // Block 4 (32..39): Stage 2 Emit (t0=bounds, t2=vis[1], t3=groupOffsets, u3=indirectArgs)
        dev->CreateShaderResourceView(activeBoundsRes, &boundsSrv, indirectSvCpuHandle(ng, slot, 32u));
        dev->CreateShaderResourceView(nullptr, &nullHizSrv, indirectSvCpuHandle(ng, slot, 33u));
        dev->CreateShaderResourceView(ng.indirectVisFlagsDefault[1], &visSrv, indirectSvCpuHandle(ng, slot, 34u));
        dev->CreateShaderResourceView(ng.indirectGroupOffsetsDefault, &grpSrv, indirectSvCpuHandle(ng, slot, 35u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 36u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 37u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, indirectSvCpuHandle(ng, slot, 38u));
        dev->CreateUnorderedAccessView(ng.indirectArgsDefault, nullptr, &argUav, indirectSvCpuHandle(ng, slot, 39u));
    }

    bool ensurePersistentGpuSceneBuffersLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        ID3D12GraphicsCommandList* copyCmdList,
        U32 slot,
        U32 wantTotalSlots,
        U32 dirtyPktCount,
        U32 dirtyBoundsCount,
        U32 dirtyLodCount,
        U32 orderedMainCount) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u) return false;
        const U32 reqSlots = std::max<U32>(1024u, wantTotalSlots);

        const U32 wantDirtyPktBytes = std::max<U32>(
            256u,
            (std::max<U32>(1u, dirtyPktCount) * static_cast<U32>(sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuDirtyPacketUpdate)) + 255u) & ~255u);
        const U32 wantDirtyBndBytes = std::max<U32>(
            256u,
            (std::max<U32>(1u, dirtyBoundsCount) * static_cast<U32>(sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuDirtyBoundsUpdate)) + 255u) & ~255u);
        const U32 wantDirtyLodBytes = std::max<U32>(
            256u,
            (std::max<U32>(1u, dirtyLodCount) * static_cast<U32>(sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuDirtyLodUpdate)) + 255u) & ~255u);
        const U32 wantOrderedSlotsBytes = std::max<U32>(
            256u,
            (std::max<U32>(1u, orderedMainCount) * static_cast<U32>(sizeof(U32)) + 255u) & ~255u);

        if (!ensureDirectNativeUploadBuffer(
                dev, wantDirtyPktBytes,
                ng.gpuSceneDirtyPktUpload[slot], ng.gpuSceneDirtyPktCapBytes[slot], &ng.gpuSceneDirtyPktMapped[slot]) ||
            !ensureDirectNativeUploadBuffer(
                dev, wantDirtyBndBytes,
                ng.gpuSceneDirtyBoundsUpload[slot], ng.gpuSceneDirtyBoundsCapBytes[slot], &ng.gpuSceneDirtyBoundsMapped[slot]) ||
            !ensureDirectNativeUploadBuffer(
                dev, wantDirtyLodBytes,
                ng.gpuSceneDirtyLodUpload[slot], ng.gpuSceneDirtyLodCapBytes[slot], &ng.gpuSceneDirtyLodMapped[slot]) ||
            !ensureDirectNativeUploadBuffer(
                dev, wantOrderedSlotsBytes,
                ng.gpuSceneOrderedSlotsUpload[slot], ng.gpuSceneOrderedSlotsCapBytes[slot], &ng.gpuSceneOrderedSlotsMapped[slot]))
        {
            return false;
        }

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        const U64 retireFence = st.directPresentFenceValue + 1u;
        auto retireOldDefault = [&](ID3D12Resource*& oldRes, U64 approxBytes) noexcept {
            if (!oldRes) return;
            try
            {
                st.deferredReleaseQueue.push_back({oldRes, retireFence, approxBytes});
            }
            catch (...)
            {
                oldRes->Release();
            }
            oldRes = nullptr;
        };

        auto ensureSceneBuf = [&](
            ID3D12Resource*& bufRes,
            U32& capSlots,
            bool& inSrvState,
            D3D12_RESOURCE_STATES srvState,
            UINT64 elemBytes) noexcept -> bool
        {
            if (bufRes && capSlots >= reqSlots)
            {
                return true;
            }
            const U32 grownSlots = std::max<U32>(reqSlots, std::max<U32>(8192u, capSlots * 2u));
            const UINT64 byteWidth = static_cast<UINT64>(grownSlots) * elemBytes;
            if (byteWidth > 0x3FFFFFFFull) return false;
            D3D12_RESOURCE_DESC d = {};
            d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width = byteWidth;
            d.Height = 1u;
            d.DepthOrArraySize = 1;
            d.MipLevels = 1;
            d.Format = DXGI_FORMAT_UNKNOWN;
            d.SampleDesc.Count = 1u;
            d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            ID3D12Resource* newRes = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&newRes))) || !newRes)
            {
                return false;
            }
            (void)newRes->SetName(L"Firedodo_SceneDefaultBuf");
            setD3D12PageableResidencyPriorityHigh(dev, newRes);
            if (bufRes && capSlots > 0u && copyCmdList != nullptr)
            {
                D3D12_RESOURCE_BARRIER preCopy[2] = {};
                UINT nPre = 0u;
                if (inSrvState)
                {
                    preCopy[nPre].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preCopy[nPre].Transition.pResource = bufRes;
                    preCopy[nPre].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    preCopy[nPre].Transition.StateBefore = srvState;
                    preCopy[nPre].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                    ++nPre;
                }
                else
                {
                    preCopy[nPre].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    preCopy[nPre].Transition.pResource = bufRes;
                    preCopy[nPre].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                    preCopy[nPre].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                    preCopy[nPre].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
                    ++nPre;
                }
                preCopy[nPre].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                preCopy[nPre].Transition.pResource = newRes;
                preCopy[nPre].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                preCopy[nPre].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
                preCopy[nPre].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                ++nPre;
                copyCmdList->ResourceBarrier(nPre, preCopy);
                copyCmdList->CopyBufferRegion(newRes, 0u, bufRes, 0u, static_cast<UINT64>(capSlots) * elemBytes);
                D3D12_RESOURCE_BARRIER postCopy = {};
                postCopy.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                postCopy.Transition.pResource = newRes;
                postCopy.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                postCopy.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
                postCopy.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                copyCmdList->ResourceBarrier(1u, &postCopy);
            }
            retireOldDefault(bufRes, static_cast<UINT64>(capSlots) * elemBytes);
            bufRes = newRes;
            capSlots = grownSlots;
            inSrvState = false;
            return true;
        };

        constexpr D3D12_RESOURCE_STATES kReadBoth =
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        if (!ensureSceneBuf(ng.gpuSceneDrawPacketsDefault, ng.gpuSceneDrawPacketsCapSlots, ng.gpuSceneDrawPacketsInSrvState, kReadBoth, sizeof(FiredodoGpuDrawPacket)) ||
            !ensureSceneBuf(ng.gpuSceneCullBoundsDefault, ng.gpuSceneCullBoundsCapSlots, ng.gpuSceneCullBoundsInSrvState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, sizeof(FiredodoGpuCullBounds)) ||
            !ensureSceneBuf(ng.gpuSceneLodTableDefault, ng.gpuSceneLodTableCapSlots, ng.gpuSceneLodTableInSrvState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, sizeof(firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry)))
        {
            return false;
        }
        return true;
    }

    bool ensureDirectNativeBindlessAndIndirectBuffersLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        U32 drawPacketCount,
        U32 cullDrawCount,
        U32 maxDrawsPerBucket,
        U32 dxrInstanceCount,
        bool needIndirectBuffers,
        ID3D12Resource* cullBoundsOverride,
        const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u) return false;
        auto& ng = nextGenState();

        const U64 pktBytes64 =
            (static_cast<U64>(std::max<U32>(1u, drawPacketCount)) * sizeof(FiredodoGpuDrawPacket) + 255ull) & ~255ull;
        const U64 dxrMetaBytes64 =
            (static_cast<U64>(std::max<U32>(4u, dxrInstanceCount)) * sizeof(FiredodoGpuInstanceMetaV1) + 255ull) & ~255ull;
        if (pktBytes64 > 0x3FFFFFFFull || dxrMetaBytes64 > 0x3FFFFFFFull)
        {
            return false;
        }
        // R145: Match PacketPreparation's 2 MB active-world draw-packet ring floor (and 256 KB
        // DXR meta floor) so club entry avoids synchronous step-growth stalls across all 3 slots.
        const U32 pktWarmFloorBytes =
            (st.directPresentWorldStarted && drawPacketCount >= 128u) ? (2u * 1024u * 1024u) : 4096u;
        const U32 dxrMetaWarmFloorBytes =
            (st.directPresentWorldStarted && dxrInstanceCount >= 128u) ? (256u * 1024u) : 1024u;
        const U32 wantPktBytes = std::max<U32>(pktWarmFloorBytes, static_cast<U32>(pktBytes64));
        const U32 wantDxrMetaBytes = std::max<U32>(dxrMetaWarmFloorBytes, static_cast<U32>(dxrMetaBytes64));

        constexpr U32 kBindlessPassCbStride =
            static_cast<U32>((sizeof(FiredodoBindlessPassFrameCB) + 255u) & ~255u);
        // Round 139: Disable allowImmediateShrink on bindless frame-slot upload buffers and propagate
        // cpuProbe so (1) direct-written ng.gpuDrawPacketUploadMapped[slot] can NEVER be shrink-reallocated
        // out from under PacketPreparation (fixing R138's stale sStagedDrawPackets copy -> DXGI_ERROR_DEVICE_HUNG),
        // (2) >4 MB club packet rings never hitch 400+ ms on shrink-thrash CreateCommittedResource, and
        // (3) any growth allocation is attributed to UploadResourceCreate in slow-phase diagnostics.
        if (!ensureDirectNativeUploadBuffer(
                dev, 10u * kBindlessPassCbStride,
                ng.bindlessPassCbUpload[slot], ng.bindlessPassCbCapBytes[slot], &ng.bindlessPassCbMapped[slot],
                false, cpuProbe) ||
            !ensureDirectNativeUploadBuffer(
                dev, wantPktBytes,
                ng.gpuDrawPacketUpload[slot], ng.gpuDrawPacketUploadCapBytes[slot], &ng.gpuDrawPacketUploadMapped[slot],
                false, cpuProbe) ||
            !ensureDirectNativeUploadBuffer(
                dev, wantDxrMetaBytes,
                ng.dxrInstanceMetaUpload[slot], ng.dxrInstanceMetaCapBytes[slot], &ng.dxrInstanceMetaMapped[slot],
                false, cpuProbe))
        {
            return false;
        }

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        const U64 retireFence = st.directPresentFenceValue + 1u;
        auto retireOldDefault = [&](ID3D12Resource*& oldRes, U64 approxBytes) noexcept {
            if (!oldRes) return;
            try
            {
                st.deferredReleaseQueue.push_back({oldRes, retireFence, approxBytes});
            }
            catch (...)
            {
                oldRes->Release();
            }
            oldRes = nullptr;
        };

        auto allocDefaultBuffer = [&](UINT64 byteWidth, D3D12_RESOURCE_FLAGS flags, ID3D12Resource*& outRes) noexcept -> bool {
            D3D12_RESOURCE_DESC d = {};
            d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width = byteWidth;
            d.Height = 1u;
            d.DepthOrArraySize = 1;
            d.MipLevels = 1;
            d.Format = DXGI_FORMAT_UNKNOWN;
            d.SampleDesc.Count = 1u;
            d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            d.Flags = flags;
            outRes = nullptr;
            NativeSceneCpuPhaseScope defaultBufCreateCpu(cpuProbe, NativeSceneCpuPhase::UploadResourceCreate);
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &d,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes))) || outRes == nullptr)
            {
                return false;
            }
            defaultBufCreateCpu.finish();
            (void)outRes->SetName(L"Firedodo_IndirectDrawDefaultBuf");
            setD3D12PageableResidencyPriorityHigh(dev, outRes);
            return true;
        };

        if (!ng.gpuDrawPacketDefault || ng.gpuDrawPacketDefaultCapBytes < wantPktBytes)
        {
            const U32 grownBytes = std::max<U32>(wantPktBytes, std::max<U32>(1024u * 1024u, ng.gpuDrawPacketDefaultCapBytes * 2u));
            ID3D12Resource* newBuf = nullptr;
            if (!allocDefaultBuffer(grownBytes, D3D12_RESOURCE_FLAG_NONE, newBuf))
            {
                return false;
            }
            retireOldDefault(ng.gpuDrawPacketDefault, ng.gpuDrawPacketDefaultCapBytes);
            ng.gpuDrawPacketDefault = newBuf;
            ng.gpuDrawPacketDefaultCapBytes = grownBytes;
            ng.gpuDrawPacketDefaultInSrvState = false;
        }

        if (!needIndirectBuffers)
        {
            return true;
        }

        const U64 cullBytes64 =
            (static_cast<U64>(std::max<U32>(1u, cullDrawCount)) * sizeof(FiredodoGpuCullBounds) + 255ull) & ~255ull;
        if (cullBytes64 > 0x3FFFFFFFull)
        {
            return false;
        }
        const U32 wantCullBytes = std::max<U32>(4096u, static_cast<U32>(cullBytes64));
        if (!ensureDirectNativeUploadBuffer(
                dev, wantCullBytes,
                ng.gpuCullBoundsUpload[slot], ng.gpuCullBoundsUploadCapBytes[slot], &ng.gpuCullBoundsUploadMapped[slot],
                false, cpuProbe))
        {
            return false;
        }

        if (!ng.gpuCullBoundsDefault || ng.gpuCullBoundsDefaultCapBytes < wantCullBytes)
        {
            const U32 grownBytes = std::max<U32>(wantCullBytes, std::max<U32>(256u * 1024u, ng.gpuCullBoundsDefaultCapBytes * 2u));
            ID3D12Resource* newBuf = nullptr;
            if (!allocDefaultBuffer(grownBytes, D3D12_RESOURCE_FLAG_NONE, newBuf))
            {
                return false;
            }
            retireOldDefault(ng.gpuCullBoundsDefault, ng.gpuCullBoundsDefaultCapBytes);
            ng.gpuCullBoundsDefault = newBuf;
            ng.gpuCullBoundsDefaultCapBytes = grownBytes;
            ng.gpuCullBoundsDefaultInSrvState = false;
        }

        const U32 wantVisDraws = std::max<U32>(16384u, (std::max<U32>(1u, cullDrawCount) + 1023u) & ~1023u);
        if (!ng.indirectVisFlagsDefault[0] || !ng.indirectVisFlagsDefault[1] ||
            ng.indirectVisFlagsCapDraws < wantVisDraws)
        {
            const U32 grownDraws = std::max<U32>(wantVisDraws, ng.indirectVisFlagsCapDraws * 2u);
            ID3D12Resource* newV0 = nullptr;
            ID3D12Resource* newV1 = nullptr;
            if (!allocDefaultBuffer(static_cast<UINT64>(grownDraws) * 4ull, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newV0) ||
                !allocDefaultBuffer(static_cast<UINT64>(grownDraws) * 4ull, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newV1))
            {
                if (newV0) newV0->Release();
                if (newV1) newV1->Release();
                return false;
            }
            retireOldDefault(ng.indirectVisFlagsDefault[0], static_cast<U64>(ng.indirectVisFlagsCapDraws) * 4ull);
            retireOldDefault(ng.indirectVisFlagsDefault[1], static_cast<U64>(ng.indirectVisFlagsCapDraws) * 4ull);
            ng.indirectVisFlagsDefault[0] = newV0;
            ng.indirectVisFlagsDefault[1] = newV1;
            ng.indirectVisFlagsCapDraws = grownDraws;
            ng.indirectVisFlagsInSrvState[0] = false;
            ng.indirectVisFlagsInSrvState[1] = false;
        }

        const U32 wantGroups = std::max<U32>(64u, (wantVisDraws + 63u) / 64u);
        if (!ng.indirectGroupCountsDefault || !ng.indirectGroupOffsetsDefault ||
            ng.indirectGroupCapGroups < wantGroups)
        {
            const U32 grownGroups = std::max<U32>(wantGroups, ng.indirectGroupCapGroups * 2u);
            const UINT64 groupBytes = static_cast<UINT64>(grownGroups) * 24ull * 4ull;
            ID3D12Resource* newCnt = nullptr;
            ID3D12Resource* newOff = nullptr;
            if (!allocDefaultBuffer(groupBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newCnt) ||
                !allocDefaultBuffer(groupBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newOff))
            {
                if (newCnt) newCnt->Release();
                if (newOff) newOff->Release();
                return false;
            }
            retireOldDefault(ng.indirectGroupCountsDefault, static_cast<U64>(ng.indirectGroupCapGroups) * 96ull);
            retireOldDefault(ng.indirectGroupOffsetsDefault, static_cast<U64>(ng.indirectGroupCapGroups) * 96ull);
            ng.indirectGroupCountsDefault = newCnt;
            ng.indirectGroupOffsetsDefault = newOff;
            ng.indirectGroupCapGroups = grownGroups;
            ng.indirectGroupCountsInSrvState = false;
            ng.indirectGroupOffsetsInSrvState = false;
        }

        if (!ng.indirectBucketCountsDefault)
        {
            if (!allocDefaultBuffer(256ull, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, ng.indirectBucketCountsDefault))
            {
                return false;
            }
            ng.indirectBucketCountsInArgState = false;
        }

        const U32 wantMaxPerBucket = std::max<U32>(1024u, (std::max<U32>(1u, maxDrawsPerBucket) + 255u) & ~255u);
        if (!ng.indirectArgsDefault || ng.indirectArgsMaxDrawsPerBucket < wantMaxPerBucket)
        {
            const U32 grownMax = std::max<U32>(wantMaxPerBucket, ng.indirectArgsMaxDrawsPerBucket * 2u);
            const UINT64 argsBytes = 27ull * static_cast<UINT64>(grownMax) * sizeof(FiredodoGpuIndirectDrawCmd);
            ID3D12Resource* newArgs = nullptr;
            if (!allocDefaultBuffer(argsBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newArgs))
            {
                return false;
            }
            retireOldDefault(
                ng.indirectArgsDefault,
                27ull * static_cast<U64>(ng.indirectArgsMaxDrawsPerBucket) * sizeof(FiredodoGpuIndirectDrawCmd));
            ng.indirectArgsDefault = newArgs;
            ng.indirectArgsMaxDrawsPerBucket = grownMax;
            ng.indirectArgsInArgState = false;
        }

        writeIndirectCullSlotDescriptorsLocked(dev, ng, slot, cullDrawCount, cullBoundsOverride);
        ng.indirectBoundHiZPyramid = ng.directPresentHiZPyramidD3D12;
        return true;
    }

    bool ensureAlphaIndirectArgsBuffersLocked(
        ID3D12Device* dev,
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 slot,
        U32 requiredCommands) noexcept
    {
        if (!dev || slot >= 3u || requiredCommands == 0u) return false;
        const U64 reqBytes64 = static_cast<U64>(requiredCommands) * sizeof(FiredodoGpuIndirectDrawCmd);
        if (reqBytes64 == 0u || reqBytes64 > 0x3FFFFFFFull)
        {
            return false;
        }
        const U32 reqBytes = static_cast<U32>(reqBytes64);
        if (!ensureDirectNativeUploadBuffer(
                dev,
                reqBytes,
                ng.alphaIndirectArgsUpload[slot],
                ng.alphaIndirectArgsUploadCapBytes[slot],
                &ng.alphaIndirectArgsUploadMapped[slot],
                false) ||
            !ng.alphaIndirectArgsUpload[slot] ||
            !ng.alphaIndirectArgsUploadMapped[slot] ||
            ng.alphaIndirectArgsUploadCapBytes[slot] < reqBytes)
        {
            return false;
        }

        const U32 alignedReqBytes = static_cast<U32>((std::max<U64>(reqBytes64, 4096ull) + 255ull) & ~255ull);
        if (!ng.alphaIndirectArgsDefault || ng.alphaIndirectArgsDefaultCapBytes < alignedReqBytes)
        {
            if (ng.alphaIndirectArgsDefault)
            {
                try
                {
                    st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + 1u);
                }
                catch (...)
                {
                    return false;
                }
            }
            const U32 grownBytes = std::max<U32>(
                alignedReqBytes,
                std::max<U32>(16384u, ng.alphaIndirectArgsDefaultCapBytes * 2u));
            D3D12_HEAP_PROPERTIES defaultHeap = {};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC bufDesc = {};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = grownBytes;
            bufDesc.Height = 1u;
            bufDesc.DepthOrArraySize = 1;
            bufDesc.MipLevels = 1;
            bufDesc.Format = DXGI_FORMAT_UNKNOWN;
            bufDesc.SampleDesc.Count = 1u;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bufDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            ID3D12Resource* newDefaultBuf = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &bufDesc,
                    D3D12_RESOURCE_STATE_COMMON,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&newDefaultBuf))) ||
                !newDefaultBuf)
            {
                if (newDefaultBuf) newDefaultBuf->Release();
                return false;
            }
            (void)newDefaultBuf->SetName(L"Firedodo_AlphaIndirectArgsDefault");
            setD3D12PageableResidencyPriorityHigh(dev, newDefaultBuf);
            if (ng.alphaIndirectArgsDefault)
            {
                const U64 retireFence = st.directPresentFenceValue + 1u;
                st.deferredReleaseQueue.push_back(
                    {ng.alphaIndirectArgsDefault, retireFence, ng.alphaIndirectArgsDefaultCapBytes});
            }
            ng.alphaIndirectArgsDefault = newDefaultBuf;
            ng.alphaIndirectArgsDefaultCapBytes = grownBytes;
        }
        return ng.alphaIndirectArgsDefault != nullptr &&
               ng.alphaIndirectArgsDefaultCapBytes >= reqBytes;
    }

    bool ensureDirectNativeClusterBuildReadyLocked(
        ID3D12Device* dev,
        DirectNativeNextGenState& ng,
        U32 slot) noexcept
    {
        if (!dev || slot >= 3u) return false;
        if (ng.clusterPsoInitFailed) return false;

        if (!ng.clusterBuildRootSig)
        {
            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 3u;
            uavRange.BaseShaderRegister = 0u;
            uavRange.RegisterSpace = 0u;
            uavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER params[3] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.RegisterSpace = 0u;
            params[0].Constants.Num32BitValues = sizeof(FiredodoClusterBuildCbCPU) / 4u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[1].Descriptor.ShaderRegister = 0u;
            params[1].Descriptor.RegisterSpace = 0u;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1u;
            params[2].DescriptorTable.pDescriptorRanges = &uavRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 3u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_ClusterBuildRootSig", ng.clusterBuildRootSig))
            {
                ng.clusterPsoInitFailed = true;
                return false;
            }
        }

        if (!ng.clusterBuildPso)
        {
            const char* csHlsl = firedodoGetBindlessClusterBuildComputeHlsl();
            const std::size_t csLen = csHlsl ? std::strlen(csHlsl) : 0u;
            std::vector<std::uint8_t> csBytes;
            const bool clWaveOn = firedodo_d3d12_caps::waveIntrinsicsActiveForDevice(dev);
            static constexpr D3D_SHADER_MACRO kClDisableWave[] = {
                {"FIREDODO_DISABLE_WAVE_INTRINSICS", "1"},
                {nullptr, nullptr},
            };
            if (!firedodoCompileD3D12Sm66BindlessBytecode(
                    dev, "bindless_cluster_lights_build_cs_v1",
                    csHlsl, csLen, "CSClusterLightBuildMain", "cs_6_6",
                    clWaveOn ? nullptr : kClDisableWave, csBytes))
            {
                ng.clusterPsoInitFailed = true;
                return false;
            }
            if (clWaveOn)
            {
                firedodo_d3d12_caps::sWaveTelemetry.wavePipelinesCompiled.fetch_add(1u, std::memory_order_relaxed);
            }
            D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc = {};
            psoDesc.pRootSignature = ng.clusterBuildRootSig;
            psoDesc.CS = {csBytes.data(), csBytes.size()};
            if (FAILED(::firedodoLoadOrCreateComputePso(
                    dev, L"bindless_cluster_lights_build_cs_v1", psoDesc, &ng.clusterBuildPso)) ||
                !ng.clusterBuildPso)
            {
                ng.clusterPsoInitFailed = true;
                return false;
            }
        }

        auto allocClusterBuffer = [&](
            D3D12_HEAP_TYPE heapType,
            UINT64 byteWidth,
            D3D12_RESOURCE_FLAGS flags,
            D3D12_RESOURCE_STATES initialState,
            ID3D12Resource*& outRes) noexcept -> bool
        {
            D3D12_HEAP_PROPERTIES hp = {};
            hp.Type = heapType;
            hp.CreationNodeMask = 1u;
            hp.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC d = {};
            d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width = byteWidth;
            d.Height = 1u;
            d.DepthOrArraySize = 1u;
            d.MipLevels = 1u;
            d.Format = DXGI_FORMAT_UNKNOWN;
            d.SampleDesc = {1u, 0u};
            d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            d.Flags = flags;
            const bool ok = SUCCEEDED(dev->CreateCommittedResource(
                &hp, D3D12_HEAP_FLAG_NONE, &d, initialState, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes))) && outRes;
            if (ok) (void)outRes->SetName(L"Firedodo_ClusterLightsBuffer");
            return ok;
        };

        if (!ng.clusterStatsZeroUpload)
        {
            if (!allocClusterBuffer(
                    D3D12_HEAP_TYPE_UPLOAD, 64ull, D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_GENERIC_READ, ng.clusterStatsZeroUpload))
            {
                return false;
            }
            void* mappedZero = nullptr;
            const D3D12_RANGE noRead = {0u, 0u};
            if (SUCCEEDED(ng.clusterStatsZeroUpload->Map(0u, &noRead, &mappedZero)) && mappedZero)
            {
                std::memset(mappedZero, 0, 64u);
                ng.clusterStatsZeroUpload->Unmap(0u, nullptr);
            }
        }

        if (!ng.clusterGridDefault[slot] || !ng.clusterIndexDefault[slot] ||
            !ng.clusterStatsDefault[slot] || !ng.clusterStatsReadback[slot])
        {
            if (!ng.clusterGridDefault[slot] &&
                !allocClusterBuffer(
                    D3D12_HEAP_TYPE_DEFAULT,
                    static_cast<UINT64>(kDirectNativeClusterTotalCount) * 8ull,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_COMMON,
                    ng.clusterGridDefault[slot]))
            {
                return false;
            }
            if (!ng.clusterIndexDefault[slot] &&
                !allocClusterBuffer(
                    D3D12_HEAP_TYPE_DEFAULT,
                    static_cast<UINT64>(kDirectNativeClusterMaxLightIndices) * 4ull,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_COMMON,
                    ng.clusterIndexDefault[slot]))
            {
                return false;
            }
            if (!ng.clusterStatsDefault[slot] &&
                !allocClusterBuffer(
                    D3D12_HEAP_TYPE_DEFAULT,
                    64ull,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_COMMON,
                    ng.clusterStatsDefault[slot]))
            {
                return false;
            }
            if (!ng.clusterStatsReadback[slot] &&
                !allocClusterBuffer(
                    D3D12_HEAP_TYPE_READBACK,
                    64ull,
                    D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    ng.clusterStatsReadback[slot]))
            {
                return false;
            }
            ng.clusterDataState[slot] = D3D12_RESOURCE_STATE_COMMON;
            ng.clusterStatsState[slot] = D3D12_RESOURCE_STATE_COMMON;

            const auto& st = nativeCutoverState();
            if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u)
            {
                return false;
            }
            auto slotUavCpu = [&](U32 localIdx) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
                return unifiedSvCpuHandle(
                    st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedClusterBase, localIdx);
            };
            auto makeStructUav = [](U32 numElements, U32 stride) noexcept -> D3D12_UNORDERED_ACCESS_VIEW_DESC {
                D3D12_UNORDERED_ACCESS_VIEW_DESC u{};
                u.Format = DXGI_FORMAT_UNKNOWN;
                u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                u.Buffer.FirstElement = 0u;
                u.Buffer.NumElements = numElements;
                u.Buffer.StructureByteStride = stride;
                u.Buffer.CounterOffsetInBytes = 0u;
                u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
                return u;
            };
            const auto gridUav = makeStructUav(kDirectNativeClusterTotalCount, 8u);
            const auto idxUav = makeStructUav(kDirectNativeClusterMaxLightIndices, 4u);
            const auto statsUav = makeStructUav(16u, 4u);
            dev->CreateUnorderedAccessView(ng.clusterGridDefault[slot], nullptr, &gridUav, slotUavCpu(0u));
            dev->CreateUnorderedAccessView(ng.clusterIndexDefault[slot], nullptr, &idxUav, slotUavCpu(1u));
            dev->CreateUnorderedAccessView(ng.clusterStatsDefault[slot], nullptr, &statsUav, slotUavCpu(2u));
        }

        return true;
    }

    bool ensureDirectNativeGpuMipFeedbackResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u || !st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        auto& ng = nextGenState();
        if (ng.mipFeedbackInitFailed)
        {
            return false;
        }

        constexpr UINT64 kFeedbackBufBytes =
            static_cast<UINT64>(kDirectNativeWorldTexSlotCount) * sizeof(U32);
        auto allocFeedbackBuf = [&](
            D3D12_HEAP_TYPE heapType,
            D3D12_RESOURCE_FLAGS flags,
            D3D12_RESOURCE_STATES initialState,
            ID3D12Resource*& outRes) noexcept -> bool
        {
            D3D12_HEAP_PROPERTIES hp{};
            hp.Type = heapType;
            hp.CreationNodeMask = 1u;
            hp.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC d{};
            d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width = kFeedbackBufBytes;
            d.Height = 1u;
            d.DepthOrArraySize = 1;
            d.MipLevels = 1;
            d.Format = DXGI_FORMAT_UNKNOWN;
            d.SampleDesc = {1u, 0u};
            d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            d.Flags = flags;
            const bool ok = SUCCEEDED(dev->CreateCommittedResource(
                &hp, D3D12_HEAP_FLAG_NONE, &d, initialState, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes))) && outRes;
            if (ok) (void)outRes->SetName(L"Firedodo_GpuMipFeedbackBuffer");
            return ok;
        };

        if (!ng.mipFeedbackClearUpload)
        {
            if (!allocFeedbackBuf(
                    D3D12_HEAP_TYPE_UPLOAD,
                    D3D12_RESOURCE_FLAG_NONE,
                    D3D12_RESOURCE_STATE_GENERIC_READ,
                    ng.mipFeedbackClearUpload))
            {
                ng.mipFeedbackInitFailed = true;
                return false;
            }
            void* mappedClear = nullptr;
            const D3D12_RANGE noRead{0u, 0u};
            if (FAILED(ng.mipFeedbackClearUpload->Map(0u, &noRead, &mappedClear)) || !mappedClear)
            {
                ng.mipFeedbackClearUpload->Release();
                ng.mipFeedbackClearUpload = nullptr;
                ng.mipFeedbackInitFailed = true;
                return false;
            }
            std::fill_n(static_cast<U32*>(mappedClear), kDirectNativeWorldTexSlotCount, 0xFFu);
            ng.mipFeedbackClearUpload->Unmap(0u, nullptr);
        }

        if (!ng.mipFeedbackBuf)
        {
            if (!allocFeedbackBuf(
                    D3D12_HEAP_TYPE_DEFAULT,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_COMMON,
                    ng.mipFeedbackBuf))
            {
                ng.mipFeedbackInitFailed = true;
                return false;
            }
            ng.mipFeedbackBoundSrvHeap = nullptr;
        }

        for (U32 s = 0u; s < 3u; ++s)
        {
            if (!ng.mipFeedbackReadback[s])
            {
                if (!allocFeedbackBuf(
                        D3D12_HEAP_TYPE_READBACK,
                        D3D12_RESOURCE_FLAG_NONE,
                        D3D12_RESOURCE_STATE_COPY_DEST,
                        ng.mipFeedbackReadback[s]))
                {
                    ng.mipFeedbackInitFailed = true;
                    return false;
                }
                ng.mipFeedbackFenceValue[s] = 0u;
            }
        }

        if (ng.mipFeedbackBoundSrvHeap != st.directPresentSrvHeap)
        {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
            uavDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            uavDesc.Buffer.FirstElement = 0u;
            uavDesc.Buffer.NumElements = kDirectNativeWorldTexSlotCount;
            uavDesc.Buffer.StructureByteStride = 0u;
            uavDesc.Buffer.CounterOffsetInBytes = 0u;
            uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            for (U32 s = 0u; s < 3u; ++s)
            {
                const D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = unifiedSvCpuHandle(
                    st.directPresentSrvHeap,
                    st.directPresentSrvDescriptorSize,
                    s,
                    kUnifiedPostPassesBase,
                    kUnifiedMipFeedbackOffset);
                dev->CreateUnorderedAccessView(ng.mipFeedbackBuf, nullptr, &uavDesc, cpuHandle);
            }
            ng.mipFeedbackBoundSrvHeap = st.directPresentSrvHeap;
        }
        return true;
    }

    void harvestCompletedGpuMipFeedbackLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept
    {
        auto& ng = nextGenState();
        if (!st.directPresentFence)
        {
            return;
        }
        const U64 completed = st.directPresentFence->GetCompletedValue();
        if (completed == UINT64_MAX)
        {
            return;
        }

        U32 bestSlot = 3u;
        U64 bestFence = 0u;
        for (U32 s = 0u; s < 3u; ++s)
        {
            const U64 fv = ng.mipFeedbackFenceValue[s];
            if (fv != 0u && completed >= fv && ng.mipFeedbackReadback[s] != nullptr)
            {
                if (bestSlot >= 3u || fv > bestFence)
                {
                    bestSlot = s;
                    bestFence = fv;
                }
                ng.mipFeedbackFenceValue[s] = 0u;
            }
        }
        if (bestSlot >= 3u)
        {
            return;
        }

        void* mapped = nullptr;
        const D3D12_RANGE readRange{
            0u, static_cast<SIZE_T>(kDirectNativeWorldTexSlotCount) * sizeof(U32)};
        if (FAILED(ng.mipFeedbackReadback[bestSlot]->Map(0u, &readRange, &mapped)) || !mapped)
        {
            return;
        }
        const auto* srcU32 = static_cast<const U32*>(mapped);
        auto& table = gpuMipFeedbackTable();
        for (U32 wi = 0u; wi < kDirectNativeWorldTexSlotCount; ++wi)
        {
            const U32 raw = srcU32[wi];
            const std::uint8_t mipVal = (raw < 16u) ? static_cast<std::uint8_t>(raw) : 0xFFu;
            table.minMip[wi].store(mipVal, std::memory_order_relaxed);
        }
        const D3D12_RANGE noWrite{0u, 0u};
        ng.mipFeedbackReadback[bestSlot]->Unmap(0u, &noWrite);
        table.harvestCount.fetch_add(1u, std::memory_order_relaxed);
        table.lastHarvestFrame.store(st.frameIndex, std::memory_order_relaxed);
    }

    StaticArenaCopySpanState& staticArenaCopySpanState() noexcept
    {
        static StaticArenaCopySpanState* const sState = new StaticArenaCopySpanState();
        return *sState;
    }

    bool DirectNativeStaticArenaUploadBatch::validateAndCoalesceSpans(
        const std::vector<FiredodoRiggedBindCopySpan>& rawSpans,
        U32 deltaCount,
        U32 totalCount,
        U32 preservedCount,
        std::vector<FiredodoRiggedBindCopySpan>& outCoalesced,
        bool& outOverlapsPreserved) noexcept
    {
        outCoalesced.clear();
        outOverlapsPreserved = false;
        if (rawSpans.empty()) return true;
        outCoalesced.reserve(rawSpans.size());
        for (const auto& sp : rawSpans)
        {
            if (sp.elementCount == 0u) continue;
            if (static_cast<U64>(sp.srcDeltaOffset) + static_cast<U64>(sp.elementCount) > static_cast<U64>(deltaCount) ||
                static_cast<U64>(sp.dstBaseOffset) + static_cast<U64>(sp.elementCount) > static_cast<U64>(totalCount))
            {
                outCoalesced.clear();
                return false;
            }
            if (sp.dstBaseOffset < preservedCount)
            {
                outOverlapsPreserved = true;
            }
            if (!outCoalesced.empty())
            {
                auto& prev = outCoalesced.back();
                if (prev.dstBaseOffset + prev.elementCount == sp.dstBaseOffset &&
                    prev.srcDeltaOffset + prev.elementCount == sp.srcDeltaOffset)
                {
                    prev.elementCount += sp.elementCount;
                    continue;
                }
            }
            outCoalesced.push_back(sp);
        }
        return true;
    }


    DirectNativeStaticArenaUploadBatch::~DirectNativeStaticArenaUploadBatch() noexcept
    {
        if (newUpload)
        {
            if (newUploadMapped) newUpload->Unmap(0u, nullptr);
            newUpload->Release();
        }
        if (newVb) newVb->Release();
        if (newIb) newIb->Release();
        if (newPosVb) newPosVb->Release();
    }


    bool DirectNativeStaticArenaUploadBatch::createDefault(ID3D12Device* dev, U32 capacity, ID3D12Resource*& out) noexcept
    {
        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = capacity;
        desc.Height = 1u;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        // Round 43: avoid redundant zero-fill on large DEFAULT static arena buffers (fallback NONE).
        HRESULT createHr = dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_CREATE_NOT_ZEROED,
                &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&out));
        if (FAILED(createHr) || !out)
        {
            if (out) { out->Release(); out = nullptr; }
            createHr = dev->CreateCommittedResource(&defHeap, D3D12_HEAP_FLAG_NONE,
                    &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&out));
        }
        if (FAILED(createHr) || !out)
        {
            out = nullptr;
            return false;
        }
        (void)out->SetName(L"Firedodo_StaticArenaDefault");
        setD3D12PageableResidencyPriorityHigh(dev, out);
        return true;
    }

    U64 clampArenaBufferBytes(U64 capBytes, U64 maxBytes, U64 needBytes) noexcept
    {
        constexpr U64 k64KB = 65536ull;
        const U64 maxRounded = (maxBytes + (k64KB - 1ull)) & ~(k64KB - 1ull);
        const U64 needRounded = (needBytes + (k64KB - 1ull)) & ~(k64KB - 1ull);
        if (needRounded > maxRounded)
        {
            // A need above the arena cap is no arena the cap describes (the allocator keeps real
            // ones within it; the W21 fixture reserves 12M skinned output vertices): grow as before.
            return std::max<U64>(capBytes, needRounded);
        }
        return std::max<U64>(std::min<U64>(capBytes, maxRounded), needRounded);
    }

    namespace
    {
        // Round 38: the next static arena buffer, sized as the growth in prepare sizes it (1.5x,
        // at least the initial size), once the buffer is 80 % full while it grows. Made on the
        // worker.
        void requestStaticSuccessor(
            ID3D12Device* dev,
            firedodo_d3d12_buffer_factory::Slot slot,
            U32 usedBytes,
            U32 capBytes,
            U32 initialBytes) noexcept
        {
            constexpr U64 kMaxStaticBufferBytes = 0x7FFF0000ull;
            const U64 grownFrom = static_cast<U64>(capBytes) + 65536ull;
            const U64 next = std::min<U64>(
                (std::max<U64>(grownFrom + (grownFrom >> 1u), initialBytes) + 65535ull) & ~65535ull,
                kMaxStaticBufferBytes);
            firedodo_d3d12_buffer_factory::requestSuccessor(
                dev, slot, usedBytes, capBytes, kMaxStaticBufferBytes, next, D3D12_RESOURCE_FLAG_NONE);
        }
    } // namespace

    StaticDeltaUploadAction staticDeltaUploadAction(
        U32 capBytes, bool usable, U32 requiredBytes, StaticDeltaUploadKeep& keep) noexcept
    {
        if (requiredBytes == 0u)
        {
            keep.oversizeCalls = 0u;
            if (capBytes <= kStaticDeltaUploadSmallBytes)
            {
                keep.idleCalls = 0u;
                return StaticDeltaUploadAction::Keep;
            }
            if (++keep.idleCalls < kStaticDeltaUploadKeepCalls) return StaticDeltaUploadAction::Keep;
            keep.idleCalls = 0u;
            return StaticDeltaUploadAction::Trim;
        }
        keep.idleCalls = 0u;
        if (!usable || capBytes < requiredBytes)
        {
            keep.oversizeCalls = 0u;
            return StaticDeltaUploadAction::Create;
        }
        const U64 alignedReq = (static_cast<U64>(std::max<U32>(requiredBytes, 65536u)) + 65535ull) & ~65535ull;
        if (capBytes > kStaticDeltaUploadSmallBytes && static_cast<U64>(capBytes) > alignedReq * 4ull)
        {
            if (++keep.oversizeCalls < kStaticDeltaUploadKeepCalls) return StaticDeltaUploadAction::Reuse;
            keep.oversizeCalls = 0u;
            return StaticDeltaUploadAction::Create;
        }
        keep.oversizeCalls = 0u;
        return StaticDeltaUploadAction::Reuse;
    }

    U32 staticDeltaUploadCreateBytes(U32 capBytes, U32 requiredBytes) noexcept
    {
        const U64 alignedReq = (static_cast<U64>(std::max<U32>(requiredBytes, 65536u)) + 65535ull) & ~65535ull;
        const U64 base = (capBytes != 0u && capBytes < requiredBytes) ? static_cast<U64>(capBytes) : alignedReq;
        const U64 grown = (base + (base >> 1u) + 65535ull) & ~65535ull;
        return static_cast<U32>(std::min<U64>(std::max<U64>(alignedReq, grown), kStaticDeltaUploadMaxBytes));
    }

    bool DirectNativeStaticArenaUploadBatch::takeOrCreateDefault(
        ID3D12Device* dev,
        firedodo_d3d12_buffer_factory::Slot slot,
        U32 needBytes,
        U32& ioCapacity,
        ID3D12Resource*& out) noexcept
    {
        namespace bf = firedodo_d3d12_buffer_factory;
        U64 gotBytes = 0u;
        out = bf::take(dev, slot, needBytes, std::min<U64>(static_cast<U64>(ioCapacity) * 2ull, 0x7FFF0000ull),
                       D3D12_RESOURCE_FLAG_NONE, gotBytes);
        if (out)
        {
            ioCapacity = static_cast<U32>(gotBytes);
            return true;
        }
        const auto t0 = std::chrono::steady_clock::now();
        if (!createDefault(dev, ioCapacity, out)) return false;
        bf::noteSyncCreate(slot, ioCapacity,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        return true;
    }


    bool DirectNativeStaticArenaUploadBatch::prepare(
        FiredodoD3D12NativeCutoverState& st,
        CutoverScenePacketSlot* pktSlot,
        U32 frameSlot,
        bool hasDraws,
        const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        static U32 sStaticArenaLowUtilFrames = 0u;
        constexpr U64 k16MB = 16ull * 1024ull * 1024ull;
        constexpr U64 kMinShrinkSavingsBytes = 128ull * 1024ull * 1024ull;
        constexpr U32 kMinShrinkVbFloorBytes = 48u * 1024u * 1024u;
        constexpr U32 kMinShrinkIbFloorBytes = 16u * 1024u * 1024u;

        const bool pktForceShrink = pktSlot
            ? pktSlot->staticArenaForceShrinkOrReset
            : st.staticArenaForceShrinkOrReset;
        U32 shrinkHintVerts = 0u;
        U32 shrinkHintIndices = 0u;
        const bool explicitShrinkReq =
            firedodoConsumeStaticArenaGpuShrinkRequest(&shrinkHintVerts, &shrinkHintIndices) ||
            pktForceShrink;
        const U64 effectiveMinShrinkSavingsBytes = explicitShrinkReq
            ? (32ull * 1024ull * 1024ull)
            : kMinShrinkSavingsBytes;

        slot = frameSlot;
        generation = pktSlot ? pktSlot->staticArenaGeneration : st.staticArenaGeneration;
        totalVerts = pktSlot ? pktSlot->staticArenaTotalVerts : st.staticArenaTotalVerts;
        totalIndices = pktSlot ? pktSlot->staticArenaTotalIndices : st.staticArenaTotalIndices;
        if (pktSlot)
        {
            std::lock_guard<std::mutex> stLock(st.mutex);
            oldUploadedGeneration = st.staticArenaUploadedGen;
            oldUploadedVerts = st.staticArenaGpuUploadedVerts;
            oldUploadedIndices = st.staticArenaGpuUploadedIndices;
        }
        else
        {
            oldUploadedGeneration = st.staticArenaUploadedGen;
            oldUploadedVerts = st.staticArenaGpuUploadedVerts;
            oldUploadedIndices = st.staticArenaGpuUploadedIndices;
        }
        oldVb = st.directPresentStaticVertexDefault;
        oldIb = st.directPresentStaticIndexDefault;
        oldVbCap = st.directPresentStaticVertexCapBytes;
        oldIbCap = st.directPresentStaticIndexCapBytes;
        const U64 curCombinedCap = static_cast<U64>(oldVbCap) + static_cast<U64>(oldIbCap);

        const auto& srcDeltaVerts = pktSlot ? pktSlot->staticArenaDeltaVertices : st.staticArenaDeltaVertices;
        const auto& srcDeltaIndices = pktSlot ? pktSlot->staticArenaDeltaIndices : st.staticArenaDeltaIndices;
        if (totalVerts == 0u || totalIndices == 0u ||
            (!hasDraws && srcDeltaVerts.empty() && srcDeltaIndices.empty()))
        {
            if (totalVerts == 0u && totalIndices == 0u && curCombinedCap >= (kMinShrinkSavingsBytes + 64ull * 1024ull * 1024ull))
            {
                ++sStaticArenaLowUtilFrames;
                if (explicitShrinkReq || sStaticArenaLowUtilFrames >= 120u)
                {
                    try
                    {
                        st.deferredReleaseQueue.reserve(
                            st.deferredReleaseQueue.size() + (oldVb ? 1u : 0u) + (oldIb ? 1u : 0u));
                        idleEmptyShrink = true;
                        isGpuShrink = true;
                        gpuShrinkBytesPlanned = curCombinedCap;
                        sStaticArenaLowUtilFrames = 0u;
                    }
                    catch (...)
                    {
                    }
                }
            }
            else
            {
                sStaticArenaLowUtilFrames = 0u;
            }
            return true;
        }
        active = true;
        preservedVerts = (oldUploadedGeneration == generation && oldVb)
            ? std::min<U32>(oldUploadedVerts, totalVerts)
            : 0u;
        preservedIndices = (oldUploadedGeneration == generation && oldIb)
            ? std::min<U32>(oldUploadedIndices, totalIndices)
            : 0u;
        deltaVerts = static_cast<U32>(srcDeltaVerts.size());
        deltaIndices = static_cast<U32>(srcDeltaIndices.size());
        deltaVertexData = srcDeltaVerts.data();
        deltaIndexData = srcDeltaIndices.data();

        auto& spanSt = staticArenaCopySpanState();
        auto& stagedVertsRef = pktSlot ? pktSlot->staticArenaStagedVertSpans : spanSt.stagedVertSpans;
        auto& stagedIdxRef = pktSlot ? pktSlot->staticArenaStagedIdxSpans : spanSt.stagedIdxSpans;
        U64& spanGenRef = pktSlot ? pktSlot->staticArenaStagedSpanGeneration : spanSt.generation;
        if (spanGenRef != generation)
        {
            stagedVertsRef.clear();
            stagedIdxRef.clear();
            spanGenRef = generation;
        }
        stagedVertSpanCount = static_cast<U32>(stagedVertsRef.size());
        stagedIdxSpanCount = static_cast<U32>(stagedIdxRef.size());
        const bool spansVertOk = validateAndCoalesceSpans(
            stagedVertsRef, deltaVerts, totalVerts, preservedVerts,
            spanSt.coalescedVertSpans, vertSpanOverlapsPreserved);
        const bool spansIdxOk = validateAndCoalesceSpans(
            stagedIdxRef, deltaIndices, totalIndices, preservedIndices,
            spanSt.coalescedIdxSpans, idxSpanOverlapsPreserved);
        hasExplicitVertSpans = spansVertOk && !spanSt.coalescedVertSpans.empty();
        hasExplicitIdxSpans = spansIdxOk && !spanSt.coalescedIdxSpans.empty();

        // Wildfire R159b: Build sorted, merged exact GPU overwrite intervals during prepare() so
        // commitAfterExecute() publishes them with O(1) noexcept swaps and zero allocations.
        auto buildOverwriteIntervals = [](
            bool hasExplicit,
            const std::vector<FiredodoRiggedBindCopySpan>& coalesced,
            U32 preservedCnt,
            U32 deltaCnt,
            std::vector<StaticArenaOverwriteInterval>& outIntervals) {
            outIntervals.clear();
            if (deltaCnt == 0u) return;
            if (hasExplicit)
            {
                outIntervals.reserve(coalesced.size());
                for (const auto& sp : coalesced)
                {
                    if (sp.elementCount == 0u) continue;
                    const U64 end64 = static_cast<U64>(sp.dstBaseOffset) + static_cast<U64>(sp.elementCount);
                    const U32 end32 = (end64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<U32>(end64);
                    outIntervals.push_back(StaticArenaOverwriteInterval{sp.dstBaseOffset, end32});
                }
                if (outIntervals.size() > 1u)
                {
                    std::sort(
                        outIntervals.begin(),
                        outIntervals.end(),
                        [](const StaticArenaOverwriteInterval& a, const StaticArenaOverwriteInterval& b) noexcept {
                            return (a.begin != b.begin) ? (a.begin < b.begin) : (a.end < b.end);
                        });
                    std::size_t writeIdx = 0u;
                    for (std::size_t i = 1u; i < outIntervals.size(); ++i)
                    {
                        if (outIntervals[i].begin <= outIntervals[writeIdx].end)
                        {
                            outIntervals[writeIdx].end = std::max(outIntervals[writeIdx].end, outIntervals[i].end);
                        }
                        else
                        {
                            outIntervals[++writeIdx] = outIntervals[i];
                        }
                    }
                    outIntervals.resize(writeIdx + 1u);
                }
            }
            else
            {
                const U64 end64 = static_cast<U64>(preservedCnt) + static_cast<U64>(deltaCnt);
                const U32 end32 = (end64 > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<U32>(end64);
                outIntervals.push_back(StaticArenaOverwriteInterval{preservedCnt, end32});
            }
        };
        spanSt.preparedOverwriteTrackOk = true;
        try
        {
            buildOverwriteIntervals(hasExplicitVertSpans, spanSt.coalescedVertSpans, preservedVerts, deltaVerts, spanSt.preparedVertOverwrites);
            buildOverwriteIntervals(hasExplicitIdxSpans, spanSt.coalescedIdxSpans, preservedIndices, deltaIndices, spanSt.preparedIdxOverwrites);
        }
        catch (...)
        {
            spanSt.preparedVertOverwrites.clear();
            spanSt.preparedIdxOverwrites.clear();
            spanSt.preparedOverwriteTrackOk = false;
        }

        const bool vertLayoutValid = hasExplicitVertSpans
            ? (deltaVerts > 0u)
            : (spansVertOk && deltaVerts <= totalVerts && (totalVerts - deltaVerts == preservedVerts));
        const bool idxLayoutValid = hasExplicitIdxSpans
            ? (deltaIndices > 0u)
            : (spansIdxOk && deltaIndices <= totalIndices && (totalIndices - deltaIndices == preservedIndices));
        if (!vertLayoutValid || !idxLayoutValid ||
            static_cast<U64>(preservedVerts) * sizeof(D3D12NativeSceneVertex) > oldVbCap ||
            static_cast<U64>(preservedIndices) * sizeof(U32) > oldIbCap) return false;
        const U32 reqVb = totalVerts * static_cast<U32>(sizeof(D3D12NativeSceneVertex));
        const U32 reqIb = totalIndices * static_cast<U32>(sizeof(U32));
        plannedVb = oldVb;
        plannedIb = oldIb;
        plannedVbCap = oldVbCap;
        plannedIbCap = oldIbCap;

        const U64 liveCombinedBytes = static_cast<U64>(reqVb) + static_cast<U64>(reqIb);
        const U64 targetShrinkVb64 =
            (std::max<U64>(static_cast<U64>(reqVb) + (static_cast<U64>(reqVb) >> 1u), kMinShrinkVbFloorBytes) + (k16MB - 1ull)) & ~(k16MB - 1ull);
        const U64 targetShrinkIb64 =
            (std::max<U64>(static_cast<U64>(reqIb) + (static_cast<U64>(reqIb) >> 1u), kMinShrinkIbFloorBytes) + (k16MB - 1ull)) & ~(k16MB - 1ull);
        const U64 targetCombinedCap = targetShrinkVb64 + targetShrinkIb64;

        if (curCombinedCap >= targetCombinedCap + effectiveMinShrinkSavingsBytes &&
            liveCombinedBytes * 100ull < curCombinedCap * 45ull)
        {
            ++sStaticArenaLowUtilFrames;
        }
        else
        {
            sStaticArenaLowUtilFrames = 0u;
        }

        // Round 57 (Gap G5/G6 + ARCH C2 part 2): Reserved Tiled Static Arena (zero-copy grow & tail-trim).
        // Round 38 fallback: committed buffer from firedodo_d3d12_buffer_factory when tiled tier == 0
        // or FIREDODO_D3D12_RESERVED_STATIC_ARENA=0.
        auto& ngStat = nextGenState();
        const auto statD3dCaps = firedodo_d3d12_caps::queryD3D12CapsForDevice(st.directPresentDevice);
        const bool useReservedStaticArena =
            firedodo_d3d12_reserved_arena::isReservedStaticArenaEnvEnabled(statD3dCaps.tiledResourcesTier) &&
            st.directPresentQueue != nullptr;
        reservedVbActive = false;
        reservedIbActive = false;
        reservedPosVbActive = false;
        reservedVbFirstUse = false;
        reservedIbFirstUse = false;
        reservedPosVbFirstUse = false;
        posVbvReady = false;
        posVbInvalidated = false;
        reservedVbTrimTargetBytes = 0u;
        reservedIbTrimTargetBytes = 0u;
        reservedPosVbTrimTargetBytes = 0u;
        oldPosVb = ngStat.directPresentStaticPosVertexDefault;
        oldPosVbCap = ngStat.directPresentStaticPosVertexCapBytes;
        plannedPosVb = oldPosVb;
        plannedPosVbCap = oldPosVbCap;

        namespace bf = firedodo_d3d12_buffer_factory;
        const bool canUseReservedVb =
            useReservedStaticArena &&
            (oldVb == nullptr || ngStat.reservedStaticVb.active()) &&
            static_cast<U64>(reqVb) <= firedodo_d3d12_reserved_arena::kStaticVbVirtualCapBytes;
        const bool canUseReservedIb =
            useReservedStaticArena &&
            (oldIb == nullptr || ngStat.reservedStaticIb.active()) &&
            static_cast<U64>(reqIb) <= firedodo_d3d12_reserved_arena::kStaticIbVirtualCapBytes;

        if (canUseReservedVb &&
            (ngStat.reservedStaticVb.active() ||
             ngStat.reservedStaticVb.init(
                 st.directPresentDevice,
                 firedodo_d3d12_reserved_arena::kStaticVbVirtualCapBytes,
                 firedodo_d3d12_reserved_arena::kLargeArenaChunkBytes,
                 D3D12_RESOURCE_FLAG_NONE,
                 L"Firedodo_ReservedStaticVB",
                 &firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry)))
        {
            U64 mappedDelta = 0u;
            // Paket L: Commit only reqVb synchronously (popping pre-created async spare heap when ready)
            // and prefetch the next chunk asynchronously at 70% fill instead of stalling 2x chunks at once.
            if (!ngStat.reservedStaticVb.ensureCommittedBytes(
                    st.directPresentDevice,
                    st.directPresentQueue,
                    static_cast<U64>(reqVb),
                    mappedDelta,
                    &setD3D12PageableResidencyPriorityHigh,
                    L"Firedodo_ReservedStaticVB_Heap"))
            {
                return false;
            }
            ngStat.reservedStaticVb.prefetchNextChunkIfNeeded(
                st.directPresentDevice, static_cast<U64>(reqVb), !st.worldTexResidencyPressure.load(std::memory_order_relaxed));
            plannedVb = ngStat.reservedStaticVb.resource();
            plannedVbCap = static_cast<U32>(ngStat.reservedStaticVb.committedBytes());
            reservedVbActive = true;
            reservedVbFirstUse = ngStat.reservedStaticVbInCommon;
        }
        else if (!plannedVb || plannedVbCap < reqVb)
        {
            static constexpr U32 kInitialStaticVbCapBytes =
                ((524288u * static_cast<U32>(sizeof(D3D12NativeSceneVertex))) + 65535u) & ~65535u;
            plannedVbCap = (std::max<U32>(reqVb + (reqVb / 2u), kInitialStaticVbCapBytes) + 65535u) & ~65535u;
            if (!takeOrCreateDefault(st.directPresentDevice, bf::Slot::StaticVertex, reqVb, plannedVbCap, newVb)) return false;
            plannedVb = newVb;
        }

        if (canUseReservedIb &&
            (ngStat.reservedStaticIb.active() ||
             ngStat.reservedStaticIb.init(
                 st.directPresentDevice,
                 firedodo_d3d12_reserved_arena::kStaticIbVirtualCapBytes,
                 firedodo_d3d12_reserved_arena::kMediumArenaChunkBytes,
                 D3D12_RESOURCE_FLAG_NONE,
                 L"Firedodo_ReservedStaticIB",
                 &firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry)))
        {
            U64 mappedDelta = 0u;
            if (!ngStat.reservedStaticIb.ensureCommittedBytes(
                    st.directPresentDevice,
                    st.directPresentQueue,
                    static_cast<U64>(reqIb),
                    mappedDelta,
                    &setD3D12PageableResidencyPriorityHigh,
                    L"Firedodo_ReservedStaticIB_Heap"))
            {
                return false;
            }
            ngStat.reservedStaticIb.prefetchNextChunkIfNeeded(
                st.directPresentDevice, static_cast<U64>(reqIb), !st.worldTexResidencyPressure.load(std::memory_order_relaxed));
            plannedIb = ngStat.reservedStaticIb.resource();
            plannedIbCap = static_cast<U32>(ngStat.reservedStaticIb.committedBytes());
            reservedIbActive = true;
            reservedIbFirstUse = ngStat.reservedStaticIbInCommon;
        }
        else if (!plannedIb || plannedIbCap < reqIb)
        {
            static constexpr U32 kInitialStaticIbCapBytes =
                ((2097152u * static_cast<U32>(sizeof(U32))) + 65535u) & ~65535u;
            plannedIbCap = (std::max<U32>(reqIb + (reqIb / 2u), kInitialStaticIbCapBytes) + 65535u) & ~65535u;
            if (!takeOrCreateDefault(st.directPresentDevice, bf::Slot::StaticIndex, reqIb, plannedIbCap, newIb)) return false;
            plannedIb = newIb;
        }

        if (reservedVbActive && reservedIbActive)
        {
            // Keep reserved static arena chunks warm for 600 low-util frames (~15-20s) during active
            // scenes so brief camera pans in clubs never trigger trim -> synchronous EnqueueMakeResident
            // re-grow stalls (resStatGrows/resStatTrims churn); explicit region-change shrinks still run immediately.
            if ((explicitShrinkReq || sStaticArenaLowUtilFrames >= 600u) &&
                curCombinedCap >= targetCombinedCap + effectiveMinShrinkSavingsBytes)
            {
                U64 plannedTrimBytes = 0u;
                const U32 curVbChunks = static_cast<U32>(ngStat.reservedStaticVb.chunkCount());
                const U32 wantVbChunks = firedodo_d3d12_reserved_arena::computeCommittedChunksForBytes(
                    std::max<U64>(targetShrinkVb64, static_cast<U64>(reqVb)),
                    ngStat.reservedStaticVb.virtualCapBytes(),
                    ngStat.reservedStaticVb.chunkBytes());
                if (wantVbChunks < curVbChunks)
                {
                    reservedVbTrimTargetBytes = std::max<U64>(targetShrinkVb64, static_cast<U64>(reqVb));
                    plannedTrimBytes += static_cast<U64>(curVbChunks - wantVbChunks) * ngStat.reservedStaticVb.chunkBytes();
                }
                const U32 curIbChunks = static_cast<U32>(ngStat.reservedStaticIb.chunkCount());
                const U32 wantIbChunks = firedodo_d3d12_reserved_arena::computeCommittedChunksForBytes(
                    std::max<U64>(targetShrinkIb64, static_cast<U64>(reqIb)),
                    ngStat.reservedStaticIb.virtualCapBytes(),
                    ngStat.reservedStaticIb.chunkBytes());
                if (wantIbChunks < curIbChunks)
                {
                    reservedIbTrimTargetBytes = std::max<U64>(targetShrinkIb64, static_cast<U64>(reqIb));
                    plannedTrimBytes += static_cast<U64>(curIbChunks - wantIbChunks) * ngStat.reservedStaticIb.chunkBytes();
                }
                if (plannedTrimBytes > 0u)
                {
                    isGpuShrink = true;
                    gpuShrinkBytesPlanned = 0u; // accumulated from actual trimTailHeaps return in commitAfterExecute
                    sStaticArenaLowUtilFrames = 0u;
                }
            }
        }
        else if (!newVb && !newIb &&
            (explicitShrinkReq || sStaticArenaLowUtilFrames >= 120u) &&
            curCombinedCap >= targetCombinedCap + effectiveMinShrinkSavingsBytes &&
            targetShrinkVb64 <= 0x7FFFFFFFull && targetShrinkIb64 <= 0x7FFFFFFFull)
        {
            const U32 targetVb32 = static_cast<U32>(targetShrinkVb64);
            const U32 targetIb32 = static_cast<U32>(targetShrinkIb64);
            ID3D12Resource* shrunkVb = nullptr;
            ID3D12Resource* shrunkIb = nullptr;
            U64 shrunkVbCap = 0u;
            U64 shrunkIbCap = 0u;
            const bool wantVbShrink = oldVb && oldVbCap > targetVb32 && targetVb32 >= reqVb;
            const bool wantIbShrink = oldIb && oldIbCap > targetIb32 && targetIb32 >= reqIb;
            // A smaller buffer that saves at least half of the planned savings will do.
            const U64 vbShrinkMax = static_cast<U64>(targetVb32) + (oldVbCap > targetVb32 ? (oldVbCap - targetVb32) / 2u : 0u);
            const U64 ibShrinkMax = static_cast<U64>(targetIb32) + (oldIbCap > targetIb32 ? (oldIbCap - targetIb32) / 2u : 0u);
            ID3D12Device* const dev = st.directPresentDevice;
            const bool vbReady = !wantVbShrink || bf::ready(dev, bf::Slot::StaticVertex, reqVb, vbShrinkMax, D3D12_RESOURCE_FLAG_NONE);
            const bool ibReady = !wantIbShrink || bf::ready(dev, bf::Slot::StaticIndex, reqIb, ibShrinkMax, D3D12_RESOURCE_FLAG_NONE);
            if (vbReady && ibReady)
            {
                if (wantVbShrink)
                {
                    shrunkVb = bf::take(dev, bf::Slot::StaticVertex, reqVb, vbShrinkMax, D3D12_RESOURCE_FLAG_NONE, shrunkVbCap);
                }
                if (wantIbShrink)
                {
                    shrunkIb = bf::take(dev, bf::Slot::StaticIndex, reqIb, ibShrinkMax, D3D12_RESOURCE_FLAG_NONE, shrunkIbCap);
                }
            }
            else
            {
                if (!vbReady) bf::request(dev, bf::Slot::StaticVertex, targetVb32, D3D12_RESOURCE_FLAG_NONE, vbShrinkMax);
                if (!ibReady) bf::request(dev, bf::Slot::StaticIndex, targetIb32, D3D12_RESOURCE_FLAG_NONE, ibShrinkMax);
            }
            // Both wanted halves shrink together, as before. The shrink waits until the worker has
            // made both; an explicit request is posted again until then.
            const bool okShrink = (!wantVbShrink || shrunkVb) && (!wantIbShrink || shrunkIb);
            if (okShrink && (shrunkVb || shrunkIb))
            {
                U64 savedBytes = 0u;
                if (shrunkVb)
                {
                    newVb = shrunkVb;
                    plannedVb = newVb;
                    plannedVbCap = static_cast<U32>(shrunkVbCap);
                    savedBytes += static_cast<U64>(oldVbCap - plannedVbCap);
                }
                if (shrunkIb)
                {
                    newIb = shrunkIb;
                    plannedIb = newIb;
                    plannedIbCap = static_cast<U32>(shrunkIbCap);
                    savedBytes += static_cast<U64>(oldIbCap - plannedIbCap);
                }
                isGpuShrink = (savedBytes > 0u);
                gpuShrinkBytesPlanned = savedBytes;
                sStaticArenaLowUtilFrames = 0u;
            }
            else
            {
                // Only when a ready buffer expired between ready() and take().
                if (shrunkVb) shrunkVb->Release();
                if (shrunkIb) shrunkIb->Release();
                if (explicitShrinkReq && (wantVbShrink || wantIbShrink))
                {
                    firedodoRequestStaticArenaGpuShrink(shrinkHintVerts, shrinkHintIndices);
                }
            }
        }
        else if (!newVb && !newIb)
        {
            // Round 38: the next size of a buffer that is at least 80 % full, made on the worker.
            requestStaticSuccessor(st.directPresentDevice, bf::Slot::StaticVertex, reqVb, plannedVbCap,
                ((524288u * static_cast<U32>(sizeof(D3D12NativeSceneVertex))) + 65535u) & ~65535u);
            requestStaticSuccessor(st.directPresentDevice, bf::Slot::StaticIndex, reqIb, plannedIbCap,
                ((2097152u * static_cast<U32>(sizeof(U32))) + 65535u) & ~65535u);
        }
        plannedVerts = totalVerts;
        plannedIndices = totalIndices;
        vbOffset = static_cast<U64>(preservedVerts) * sizeof(D3D12NativeSceneVertex);
        ibOffset = static_cast<U64>(preservedIndices) * sizeof(U32);
        vbDeltaBytes = static_cast<U64>(deltaVerts) * sizeof(D3D12NativeSceneVertex);
        ibDeltaBytes = static_cast<U64>(deltaIndices) * sizeof(U32);
        if ((!hasExplicitVertSpans && vbOffset + vbDeltaBytes > plannedVbCap) ||
            (!hasExplicitIdxSpans && ibOffset + ibDeltaBytes > plannedIbCap) ||
            reqVb > plannedVbCap || reqIb > plannedIbCap) return false;
        ibUploadOffset = vbDeltaBytes ? ((vbDeltaBytes + 255ull) & ~255ull) : 0ull;
        U64 uploadBytes = ibUploadOffset + ibDeltaBytes;

        // Round 58 (Gap G13): Dedicated 12 B position-only static shadow vertex buffer.
        // Kept 100% vertex-index-synchronized with staticVb; falls back cleanly to 36 B staticVbv
        // if disabled or if a delta upload would exceed kStaticDeltaUploadMaxBytes.
        const U32 reqPosVb = totalVerts * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes;
        const U64 wantPosVbOffset = static_cast<U64>(preservedVerts) * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes;
        const U64 wantPosVbDeltaBytes = static_cast<U64>(deltaVerts) * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes;
        const U64 candPosUploadOffset = (wantPosVbDeltaBytes > 0u && uploadBytes > 0u)
            ? ((uploadBytes + 255ull) & ~255ull)
            : uploadBytes;
        const bool posUploadFits = (candPosUploadOffset + wantPosVbDeltaBytes) <= kStaticDeltaUploadMaxBytes;
        const bool posPreservedSynced =
            (preservedVerts == 0u) ||
            (oldPosVb != nullptr && wantPosVbOffset <= static_cast<U64>(oldPosVbCap));
        const bool wantPosVbThisFrame =
            firedodo_d3d12_pos_shadow_vb::posOnlyShadowVbEnabled() &&
            reqPosVb > 0u &&
            posPreservedSynced &&
            posUploadFits &&
            static_cast<U64>(reqPosVb) <= firedodo_d3d12_pos_shadow_vb::kStaticPosVbVirtualCapBytes;
        if (wantPosVbThisFrame)
        {
            const bool canUseReservedPosVb =
                useReservedStaticArena &&
                (oldPosVb == nullptr || ngStat.reservedStaticPosVb.active());
            bool posAllocOk = false;
            if (canUseReservedPosVb &&
                (ngStat.reservedStaticPosVb.active() ||
                 ngStat.reservedStaticPosVb.init(
                     st.directPresentDevice,
                     firedodo_d3d12_pos_shadow_vb::kStaticPosVbVirtualCapBytes,
                     firedodo_d3d12_reserved_arena::kMediumArenaChunkBytes,
                     D3D12_RESOURCE_FLAG_NONE,
                     L"Firedodo_ReservedStaticPosVB",
                     &firedodo_d3d12_reserved_arena::sReservedStaticArenaTelemetry)))
            {
                U64 posMappedDelta = 0u;
                if (ngStat.reservedStaticPosVb.ensureCommittedBytes(
                        st.directPresentDevice,
                        st.directPresentQueue,
                        reqPosVb,
                        posMappedDelta,
                        &setD3D12PageableResidencyPriorityHigh,
                        L"Firedodo_ReservedStaticPosVB_Heap"))
                {
                    ngStat.reservedStaticPosVb.prefetchNextChunkIfNeeded(
                        st.directPresentDevice, static_cast<U64>(reqPosVb), !st.worldTexResidencyPressure.load(std::memory_order_relaxed));
                    plannedPosVb = ngStat.reservedStaticPosVb.resource();
                    plannedPosVbCap = static_cast<U32>(ngStat.reservedStaticPosVb.committedBytes());
                    reservedPosVbActive = true;
                    reservedPosVbFirstUse = ngStat.reservedStaticPosVbInCommon;
                    posAllocOk = true;
                    if (reservedVbTrimTargetBytes > 0u)
                    {
                        const U64 posTrimKeep = std::max<U64>(
                            (reservedVbTrimTargetBytes / 3u),
                            static_cast<U64>(reqPosVb));
                        const U32 curPosChunks = static_cast<U32>(ngStat.reservedStaticPosVb.chunkCount());
                        const U32 wantPosChunks = firedodo_d3d12_reserved_arena::computeCommittedChunksForBytes(
                            posTrimKeep,
                            ngStat.reservedStaticPosVb.virtualCapBytes(),
                            ngStat.reservedStaticPosVb.chunkBytes());
                        if (wantPosChunks < curPosChunks)
                        {
                            reservedPosVbTrimTargetBytes = posTrimKeep;
                        }
                    }
                }
            }
            else if (!plannedPosVb || plannedPosVbCap < reqPosVb)
            {
                static constexpr U32 kInitialStaticPosVbCapBytes =
                    ((524288u * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes) + 65535u) & ~65535u;
                plannedPosVbCap = (std::max<U32>(reqPosVb + (reqPosVb / 2u), kInitialStaticPosVbCapBytes) + 65535u) & ~65535u;
                if (createDefault(st.directPresentDevice, plannedPosVbCap, newPosVb))
                {
                    plannedPosVb = newPosVb;
                    posAllocOk = true;
                }
            }
            else
            {
                posAllocOk = true;
            }

            if (posAllocOk &&
                plannedPosVb != nullptr &&
                reqPosVb <= plannedPosVbCap &&
                (hasExplicitVertSpans || (wantPosVbOffset + wantPosVbDeltaBytes <= plannedPosVbCap)))
            {
                posVbOffset = wantPosVbOffset;
                posVbDeltaBytes = wantPosVbDeltaBytes;
                posUploadOffset = candPosUploadOffset;
                uploadBytes = posUploadOffset + posVbDeltaBytes;
                posVbv.BufferLocation = plannedPosVb->GetGPUVirtualAddress();
                posVbv.SizeInBytes = reqPosVb;
                posVbv.StrideInBytes = firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes;
                posVbvReady = true;
            }
            else
            {
                if (newPosVb) { newPosVb->Release(); newPosVb = nullptr; }
                plannedPosVb = nullptr;
                plannedPosVbCap = 0u;
                reservedPosVbActive = false;
                reservedPosVbFirstUse = false;
                posVbInvalidated = (oldPosVb != nullptr);
            }
        }
        else if (oldPosVb != nullptr)
        {
            posVbInvalidated = true;
        }
        const std::size_t posRetireExtra = (newPosVb && oldPosVb) ? 1u : 0u;
        // Round 39: the slot's upload buffer is kept while it holds the delta (staticDeltaUploadAction).
        // Round 147 / Club profiling fix: directPresentStaticDeltaUpload lives in system RAM
        // (D3D12_HEAP_TYPE_UPLOAD, zero local VRAM), so keep it warm at >= 16 MB independent of
        // local VRAM texture pressure to eliminate 38-45 ms synchronous StaticDeltaUploadCreate stalls.
        static StaticDeltaUploadKeep sStaticDeltaUploadKeep[3];
        StaticDeltaUploadKeep& uploadKeep = sStaticDeltaUploadKeep[slot < 3u ? slot : 0u];
        const U32 uploadCapBytes = st.directPresentStaticDeltaUpload[slot] ? st.directPresentStaticDeltaUploadCapBytes[slot] : 0u;
        const bool uploadUsable = st.directPresentStaticDeltaUpload[slot] && st.directPresentStaticDeltaUploadMapped[slot];
        const bool staticSceneKeepUploadWarm =
            hasDraws &&
            totalVerts >= 65536u &&
            !explicitShrinkReq;
        constexpr U32 kCrowdMinStaticDeltaUploadBytes = 16u * 1024u * 1024u;
        constexpr U32 kCrowdWarmStaticDeltaUploadBytes = 32u * 1024u * 1024u;
        if (uploadBytes > 0u)
        {
            if (uploadBytes > kStaticDeltaUploadMaxBytes) return false;
            const U32 requiredBytes = static_cast<U32>(uploadBytes);
            if (staticSceneKeepUploadWarm && uploadUsable && uploadCapBytes >= requiredBytes)
            {
                uploadKeep.oversizeCalls = 0u;
            }
            if (staticDeltaUploadAction(uploadCapBytes, uploadUsable, requiredBytes, uploadKeep) ==
                StaticDeltaUploadAction::Reuse)
            {
                upload = st.directPresentStaticDeltaUpload[slot];
                uploadMapped = st.directPresentStaticDeltaUploadMapped[slot];
            }
            else
            {
                // Round 39: timed on its own; in the R38 club StaticArenaPrepare stalled 15 times,
                // only 7 of them with a sync arena buffer creation.
                NativeSceneCpuPhaseScope uploadCreateCpu(cpuProbe, NativeSceneCpuPhase::StaticDeltaUploadCreate);
                U32 targetCreateBytes = std::max<U32>(
                    staticDeltaUploadCreateBytes(uploadCapBytes, requiredBytes),
                    staticSceneKeepUploadWarm ? kCrowdMinStaticDeltaUploadBytes : 0u);
                if (staticSceneKeepUploadWarm && targetCreateBytes < kCrowdWarmStaticDeltaUploadBytes)
                {
                    targetCreateBytes = kCrowdWarmStaticDeltaUploadBytes;
                }
                if (!ensureDirectNativeUploadBuffer(st.directPresentDevice,
                        targetCreateBytes,
                        newUpload, newUploadCap, &newUploadMapped) ||
                    newUploadCap < requiredBytes) return false;
                upload = newUpload;
                uploadMapped = newUploadMapped;
            }
        }
        else
        {
            trimUpload = st.directPresentStaticDeltaUpload[slot] &&
                staticDeltaUploadAction(uploadCapBytes, uploadUsable, 0u, uploadKeep) == StaticDeltaUploadAction::Trim;
            if (trimUpload && staticSceneKeepUploadWarm)
            {
                if (uploadCapBytes <= (kCrowdWarmStaticDeltaUploadBytes * 2u))
                {
                    trimUpload = false;
                    uploadKeep.idleCalls = 0u;
                }
            }
        }
        const std::size_t retireCount =
            (newVb && oldVb ? 1u : 0u) +
            (newIb && oldIb ? 1u : 0u) +
            posRetireExtra +
            ((newUpload || trimUpload) && st.directPresentStaticDeltaUpload[slot] ? 1u : 0u);
        if (retireCount > 0u)
        {
            try { st.deferredReleaseQueue.reserve(st.deferredReleaseQueue.size() + retireCount); }
            catch (...) { return false; }
        }
        vbv.BufferLocation = plannedVb->GetGPUVirtualAddress();
        vbv.SizeInBytes = reqVb;
        vbv.StrideInBytes = sizeof(D3D12NativeSceneVertex);
        ibv.BufferLocation = plannedIb->GetGPUVirtualAddress();
        ibv.SizeInBytes = reqIb;
        ibv.Format = DXGI_FORMAT_R32_UINT;
        return true;
    }


    bool DirectNativeStaticArenaUploadBatch::pendingMatches(
        const FiredodoD3D12NativeCutoverState& st,
        const CutoverScenePacketSlot* pktSlot) const noexcept
    {
        if (pktSlot)
        {
            return !active || (pktSlot->staticArenaGeneration == generation &&
                pktSlot->staticArenaTotalVerts == totalVerts &&
                pktSlot->staticArenaTotalIndices == totalIndices &&
                pktSlot->staticArenaDeltaVertices.size() == deltaVerts &&
                pktSlot->staticArenaDeltaIndices.size() == deltaIndices &&
                pktSlot->staticArenaDeltaVertices.data() == deltaVertexData &&
                pktSlot->staticArenaDeltaIndices.data() == deltaIndexData &&
                pktSlot->staticArenaStagedVertSpans.size() == stagedVertSpanCount &&
                pktSlot->staticArenaStagedIdxSpans.size() == stagedIdxSpanCount &&
                st.directPresentStaticVertexDefault == oldVb && st.directPresentStaticIndexDefault == oldIb &&
                st.directPresentStaticVertexCapBytes == oldVbCap && st.directPresentStaticIndexCapBytes == oldIbCap);
        }
        const auto& spanSt = staticArenaCopySpanState();
        return !active || (st.staticArenaGeneration == generation &&
            st.staticArenaUploadedGen == oldUploadedGeneration &&
            st.staticArenaTotalVerts == totalVerts && st.staticArenaTotalIndices == totalIndices &&
            st.staticArenaGpuUploadedVerts == oldUploadedVerts && st.staticArenaGpuUploadedIndices == oldUploadedIndices &&
            st.staticArenaDeltaVertices.size() == deltaVerts && st.staticArenaDeltaIndices.size() == deltaIndices &&
            st.staticArenaDeltaVertices.data() == deltaVertexData && st.staticArenaDeltaIndices.data() == deltaIndexData &&
            spanSt.stagedVertSpans.size() == stagedVertSpanCount && spanSt.stagedIdxSpans.size() == stagedIdxSpanCount &&
            st.directPresentStaticVertexDefault == oldVb && st.directPresentStaticIndexDefault == oldIb &&
            st.directPresentStaticVertexCapBytes == oldVbCap && st.directPresentStaticIndexCapBytes == oldIbCap);
    }


    void DirectNativeStaticArenaUploadBatch::record(ID3D12GraphicsCommandList* cmdList, D3D12FramePerfStats& perf) noexcept
    {
        if (!active) return;
        D3D12ScopedPixEvent pixArenaScope(cmdList, L"Pass_StaticArenaUpload");
        auto& spanSt = staticArenaCopySpanState();
        auto transitionBuffer = [&](ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                                    D3D12_RESOURCE_STATES after) noexcept {
            D3D12_RESOURCE_BARRIER barrier = {};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition.pResource = resource;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = before;
            barrier.Transition.StateAfter = after;
            cmdList->ResourceBarrier(1u, &barrier);
            ++perf.resourceBarrierCalls;
            ++perf.resourceTransitionsCount;
        };
        if (vbDeltaBytes) std::memcpy(uploadMapped, deltaVertexData, static_cast<std::size_t>(vbDeltaBytes));
        if (ibDeltaBytes) std::memcpy(static_cast<U8*>(uploadMapped) + ibUploadOffset,
            deltaIndexData, static_cast<std::size_t>(ibDeltaBytes));
        if (posVbvReady && posVbDeltaBytes)
        {
            firedodo_d3d12_pos_shadow_vb::packSceneVerts36ToPos12(
                deltaVertexData,
                static_cast<std::size_t>(deltaVerts),
                static_cast<U8*>(uploadMapped) + posUploadOffset);
        }
        if (newVb) transitionBuffer(newVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        else if (reservedVbFirstUse) transitionBuffer(plannedVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        if (newIb) transitionBuffer(newIb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        else if (reservedIbFirstUse) transitionBuffer(plannedIb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        if (posVbvReady)
        {
            if (newPosVb) transitionBuffer(newPosVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            else if (reservedPosVbFirstUse) transitionBuffer(plannedPosVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
        }
        if (newVb && preservedVerts > 0u)
        {
            transitionBuffer(oldVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_SOURCE);
            cmdList->CopyBufferRegion(newVb, 0u, oldVb, 0u, vbOffset);
            if (hasExplicitVertSpans && vertSpanOverlapsPreserved)
            {
                transitionBuffer(newVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
                transitionBuffer(newVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
            }
        }
        if (newIb && preservedIndices > 0u)
        {
            transitionBuffer(oldIb, kIndexReadState, D3D12_RESOURCE_STATE_COPY_SOURCE);
            cmdList->CopyBufferRegion(newIb, 0u, oldIb, 0u, ibOffset);
            if (hasExplicitIdxSpans && idxSpanOverlapsPreserved)
            {
                transitionBuffer(newIb, D3D12_RESOURCE_STATE_COPY_DEST, kIndexReadState);
                transitionBuffer(newIb, kIndexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
            }
        }
        if (posVbvReady && newPosVb && preservedVerts > 0u && oldPosVb)
        {
            transitionBuffer(oldPosVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_SOURCE);
            cmdList->CopyBufferRegion(newPosVb, 0u, oldPosVb, 0u, posVbOffset);
            if (hasExplicitVertSpans && vertSpanOverlapsPreserved)
            {
                transitionBuffer(newPosVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
                transitionBuffer(newPosVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
            }
        }
        if (!newVb && !reservedVbFirstUse && vbDeltaBytes) transitionBuffer(plannedVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
        if (!newIb && !reservedIbFirstUse && ibDeltaBytes) transitionBuffer(plannedIb, kIndexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
        if (posVbvReady && !newPosVb && !reservedPosVbFirstUse && posVbDeltaBytes)
        {
            transitionBuffer(plannedPosVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_DEST);
        }
        if (vbDeltaBytes)
        {
            if (hasExplicitVertSpans)
            {
                for (const auto& sp : spanSt.coalescedVertSpans)
                {
                    cmdList->CopyBufferRegion(
                        plannedVb,
                        static_cast<U64>(sp.dstBaseOffset) * sizeof(D3D12NativeSceneVertex),
                        upload,
                        static_cast<U64>(sp.srcDeltaOffset) * sizeof(D3D12NativeSceneVertex),
                        static_cast<U64>(sp.elementCount) * sizeof(D3D12NativeSceneVertex));
                }
            }
            else
            {
                cmdList->CopyBufferRegion(plannedVb, vbOffset, upload, 0u, vbDeltaBytes);
            }
        }
        if (ibDeltaBytes)
        {
            if (hasExplicitIdxSpans)
            {
                for (const auto& sp : spanSt.coalescedIdxSpans)
                {
                    cmdList->CopyBufferRegion(
                        plannedIb,
                        static_cast<U64>(sp.dstBaseOffset) * sizeof(U32),
                        upload,
                        ibUploadOffset + static_cast<U64>(sp.srcDeltaOffset) * sizeof(U32),
                        static_cast<U64>(sp.elementCount) * sizeof(U32));
                }
            }
            else
            {
                cmdList->CopyBufferRegion(plannedIb, ibOffset, upload, ibUploadOffset, ibDeltaBytes);
            }
        }
        if (posVbvReady && posVbDeltaBytes)
        {
            if (hasExplicitVertSpans)
            {
                for (const auto& sp : spanSt.coalescedVertSpans)
                {
                    cmdList->CopyBufferRegion(
                        plannedPosVb,
                        static_cast<U64>(sp.dstBaseOffset) * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes,
                        upload,
                        posUploadOffset + static_cast<U64>(sp.srcDeltaOffset) * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes,
                        static_cast<U64>(sp.elementCount) * firedodo_d3d12_pos_shadow_vb::kStaticPosVertStrideBytes);
                }
            }
            else
            {
                cmdList->CopyBufferRegion(plannedPosVb, posVbOffset, upload, posUploadOffset, posVbDeltaBytes);
            }
        }
        if (newVb || reservedVbFirstUse || vbDeltaBytes) transitionBuffer(plannedVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
        if (newIb || reservedIbFirstUse || ibDeltaBytes) transitionBuffer(plannedIb, D3D12_RESOURCE_STATE_COPY_DEST, kIndexReadState);
        if (posVbvReady && (newPosVb || reservedPosVbFirstUse || posVbDeltaBytes))
        {
            transitionBuffer(plannedPosVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
        }
        perf.staticArenaBytesUploaded += vbDeltaBytes + ibDeltaBytes;
    }


    void DirectNativeStaticArenaUploadBatch::commitAfterExecute(
        FiredodoD3D12NativeCutoverState& st,
        CutoverScenePacketSlot* pktSlot,
        U64 retireFence) noexcept
    {
        auto& ngStat = nextGenState();
        U64 retiredCnt = 0u;
        auto deferReleaseStaticHeap = [&](ID3D12Heap* heap, U64 heapBytes) noexcept {
            if (!heap) return;
            try
            {
                st.deferredReleaseQueue.push_back({heap, retireFence, heapBytes});
                ++retiredCnt;
            }
            catch (...)
            {
                heap->Release();
            }
        };
        if (idleEmptyShrink)
        {
            U64 trimmedBytes = 0u;
            if (ngStat.reservedStaticVb.active())
            {
                trimmedBytes += ngStat.reservedStaticVb.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseStaticHeap);
                st.directPresentStaticVertexCapBytes = static_cast<U32>(ngStat.reservedStaticVb.committedBytes());
            }
            else if (oldVb && st.directPresentStaticVertexDefault == oldVb)
            {
                st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldVb, retireFence, oldVbCap)); // Round 39
                st.directPresentStaticVertexDefault = nullptr;
                st.directPresentStaticVertexCapBytes = 0u;
                ++retiredCnt;
            }
            if (ngStat.reservedStaticIb.active())
            {
                trimmedBytes += ngStat.reservedStaticIb.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseStaticHeap);
                st.directPresentStaticIndexCapBytes = static_cast<U32>(ngStat.reservedStaticIb.committedBytes());
            }
            else if (oldIb && st.directPresentStaticIndexDefault == oldIb)
            {
                st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldIb, retireFence, oldIbCap)); // Round 39
                st.directPresentStaticIndexDefault = nullptr;
                st.directPresentStaticIndexCapBytes = 0u;
                ++retiredCnt;
            }
            if (ngStat.reservedStaticPosVb.active())
            {
                trimmedBytes += ngStat.reservedStaticPosVb.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseStaticHeap);
                ngStat.directPresentStaticPosVertexCapBytes = static_cast<U32>(ngStat.reservedStaticPosVb.committedBytes());
            }
            else if (ngStat.directPresentStaticPosVertexDefault)
            {
                st.deferredReleaseQueue.push_back({ngStat.directPresentStaticPosVertexDefault, retireFence, ngStat.directPresentStaticPosVertexCapBytes});
                ngStat.directPresentStaticPosVertexDefault = nullptr;
                ngStat.directPresentStaticPosVertexCapBytes = 0u;
                ++retiredCnt;
            }
            firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowVbActive.store(0u, std::memory_order_relaxed);
            if (trimmedBytes > 0u)
            {
                gpuShrinkBytesPlanned = trimmedBytes;
            }
            if (pktSlot)
            {
                {
                    std::lock_guard<std::mutex> stLock(st.mutex);
                    st.staticArenaGpuUploadedVerts = 0u;
                    st.staticArenaGpuUploadedIndices = 0u;
                }
                pktSlot->staticArenaForceShrinkOrReset = false;
                pktSlot->staticArenaStagedVertSpans.clear();
                pktSlot->staticArenaStagedIdxSpans.clear();
            }
            else
            {
                st.staticArenaGpuUploadedVerts = 0u;
                st.staticArenaGpuUploadedIndices = 0u;
                st.staticArenaForceShrinkOrReset = false;
                auto& spanSt = staticArenaCopySpanState();
                spanSt.stagedVertSpans.clear();
                spanSt.stagedIdxSpans.clear();
            }
            if (retiredCnt > 0u)
            {
                sFas19Telemetry.staticArenaGpuShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                sFas19Telemetry.staticArenaGpuBytesFreedTotal.fetch_add(gpuShrinkBytesPlanned, std::memory_order_relaxed);
                sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredCnt, std::memory_order_relaxed);
            }
            {
                auto& spanSt = staticArenaCopySpanState();
                spanSt.lastCommittedVertOverwrites.clear();
                spanSt.lastCommittedIdxOverwrites.clear();
                spanSt.lastCommittedResetAll = true;
                spanSt.lastCommittedArenaGen = generation;
                ++spanSt.lastCommittedWriteSerial;
            }
            sFas19Telemetry.staticArenaGpuCapBytesLastFrame.store(0u, std::memory_order_relaxed);
            return;
        }
        if (!active)
        {
            if (pktSlot)
            {
                pktSlot->staticArenaForceShrinkOrReset = false;
            }
            else
            {
                st.staticArenaForceShrinkOrReset = false;
            }
            sFas19Telemetry.staticArenaGpuCapBytesLastFrame.store(
                static_cast<U64>(st.directPresentStaticVertexCapBytes) +
                    static_cast<U64>(st.directPresentStaticIndexCapBytes),
                std::memory_order_relaxed);
            return;
        }
        // The caller marked SubmissionUnfenced before entering this nonallocating commit.
        if (reservedVbActive)
        {
            if (reservedVbFirstUse)
            {
                ngStat.reservedStaticVbInCommon = false;
                reservedVbFirstUse = false;
            }
            st.directPresentStaticVertexDefault = plannedVb;
            st.directPresentStaticVertexCapBytes = plannedVbCap;
            if (reservedVbTrimTargetBytes > 0u && ngStat.reservedStaticVb.active())
            {
                gpuShrinkBytesPlanned += ngStat.reservedStaticVb.trimTailHeaps(
                    st.directPresentQueue, reservedVbTrimTargetBytes, deferReleaseStaticHeap);
                st.directPresentStaticVertexCapBytes = static_cast<U32>(ngStat.reservedStaticVb.committedBytes());
                reservedVbTrimTargetBytes = 0u;
            }
        }
        else if (newVb)
        {
            if (oldVb)
            {
                // Round 39: a buffer factory spare once the GPU is done with it.
                st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldVb, retireFence, oldVbCap));
                ++retiredCnt;
            }
            st.directPresentStaticVertexDefault = newVb;
            st.directPresentStaticVertexCapBytes = plannedVbCap;
            newVb = nullptr;
        }
        if (reservedIbActive)
        {
            if (reservedIbFirstUse)
            {
                ngStat.reservedStaticIbInCommon = false;
                reservedIbFirstUse = false;
            }
            st.directPresentStaticIndexDefault = plannedIb;
            st.directPresentStaticIndexCapBytes = plannedIbCap;
            if (reservedIbTrimTargetBytes > 0u && ngStat.reservedStaticIb.active())
            {
                gpuShrinkBytesPlanned += ngStat.reservedStaticIb.trimTailHeaps(
                    st.directPresentQueue, reservedIbTrimTargetBytes, deferReleaseStaticHeap);
                st.directPresentStaticIndexCapBytes = static_cast<U32>(ngStat.reservedStaticIb.committedBytes());
                reservedIbTrimTargetBytes = 0u;
            }
        }
        else if (newIb)
        {
            if (oldIb)
            {
                st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldIb, retireFence, oldIbCap)); // Round 39
                ++retiredCnt;
            }
            st.directPresentStaticIndexDefault = newIb;
            st.directPresentStaticIndexCapBytes = plannedIbCap;
            newIb = nullptr;
        }
        if (posVbvReady)
        {
            if (reservedPosVbActive)
            {
                if (reservedPosVbFirstUse)
                {
                    ngStat.reservedStaticPosVbInCommon = false;
                    reservedPosVbFirstUse = false;
                }
                ngStat.directPresentStaticPosVertexDefault = plannedPosVb;
                ngStat.directPresentStaticPosVertexCapBytes = plannedPosVbCap;
                if (reservedPosVbTrimTargetBytes > 0u && ngStat.reservedStaticPosVb.active())
                {
                    gpuShrinkBytesPlanned += ngStat.reservedStaticPosVb.trimTailHeaps(
                        st.directPresentQueue, reservedPosVbTrimTargetBytes, deferReleaseStaticHeap);
                    ngStat.directPresentStaticPosVertexCapBytes = static_cast<U32>(ngStat.reservedStaticPosVb.committedBytes());
                    reservedPosVbTrimTargetBytes = 0u;
                }
            }
            else if (newPosVb)
            {
                if (oldPosVb)
                {
                    st.deferredReleaseQueue.push_back({oldPosVb, retireFence, oldPosVbCap});
                    ++retiredCnt;
                }
                ngStat.directPresentStaticPosVertexDefault = newPosVb;
                ngStat.directPresentStaticPosVertexCapBytes = plannedPosVbCap;
                newPosVb = nullptr;
            }
            firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowVbActive.store(1u, std::memory_order_relaxed);
        }
        else if (posVbInvalidated)
        {
            if (ngStat.reservedStaticPosVb.active())
            {
                ngStat.directPresentStaticPosVertexCapBytes = 0u;
            }
            else if (ngStat.directPresentStaticPosVertexDefault)
            {
                st.deferredReleaseQueue.push_back({ngStat.directPresentStaticPosVertexDefault, retireFence, ngStat.directPresentStaticPosVertexCapBytes});
                ngStat.directPresentStaticPosVertexDefault = nullptr;
                ngStat.directPresentStaticPosVertexCapBytes = 0u;
                ++retiredCnt;
            }
            firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowVbActive.store(0u, std::memory_order_relaxed);
        }
        if (newUpload || trimUpload)
        {
            if (st.directPresentStaticDeltaUpload[slot])
            {
                if (st.directPresentStaticDeltaUploadMapped[slot])
                {
                    const D3D12_RANGE emptyWritten = {0u, 0u};
                    st.directPresentStaticDeltaUpload[slot]->Unmap(0u, &emptyWritten);
                }
                st.deferredReleaseQueue.push_back(
                    {st.directPresentStaticDeltaUpload[slot],
                     retireFence,
                     static_cast<U64>(st.directPresentStaticDeltaUploadCapBytes[slot])});
                ++retiredCnt;
            }
            st.directPresentStaticDeltaUpload[slot] = newUpload;
            st.directPresentStaticDeltaUploadCapBytes[slot] = newUploadCap;
            st.directPresentStaticDeltaUploadMapped[slot] = newUploadMapped;
            newUpload = nullptr;
            newUploadMapped = nullptr;
        }
        if (retiredCnt > 0u)
        {
            sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredCnt, std::memory_order_relaxed);
        }
        if (isGpuShrink && gpuShrinkBytesPlanned > 0u)
        {
            sFas19Telemetry.staticArenaGpuShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
            sFas19Telemetry.staticArenaGpuBytesFreedTotal.fetch_add(gpuShrinkBytesPlanned, std::memory_order_relaxed);
        }
        sFas19Telemetry.staticArenaGpuCapBytesLastFrame.store(
            static_cast<U64>(st.directPresentStaticVertexCapBytes) +
                static_cast<U64>(st.directPresentStaticIndexCapBytes),
            std::memory_order_relaxed);
        if (pktSlot)
        {
            std::lock_guard<std::mutex> stLock(st.mutex);
            st.staticArenaGpuUploadedVerts = plannedVerts;
            st.staticArenaGpuUploadedIndices = plannedIndices;
            st.staticArenaUploadedGen = generation;
        }
        else
        {
            st.staticArenaForceShrinkOrReset = false;
            st.staticArenaGpuUploadedVerts = plannedVerts;
            st.staticArenaGpuUploadedIndices = plannedIndices;
            st.staticArenaUploadedGen = generation;
        }
        st.staticArenaContentRevision = firedodo_dxr_static::nextContentRevision(
            st.staticArenaContentRevision, vbDeltaBytes != 0u || ibDeltaBytes != 0u);
        {
            auto& spanSt = staticArenaCopySpanState();
            spanSt.lastCommittedVertOverwrites.swap(spanSt.preparedVertOverwrites);
            spanSt.lastCommittedIdxOverwrites.swap(spanSt.preparedIdxOverwrites);
            spanSt.preparedVertOverwrites.clear();
            spanSt.preparedIdxOverwrites.clear();
            spanSt.lastCommittedResetAll =
                !spanSt.preparedOverwriteTrackOk ||
                (oldUploadedGeneration != generation) ||
                (oldVb != plannedVb) ||
                (oldIb != plannedIb);
            spanSt.preparedOverwriteTrackOk = true;
            spanSt.lastCommittedArenaGen = generation;
            ++spanSt.lastCommittedWriteSerial;
        }
        auto consumeStagedSpans = [](std::vector<FiredodoRiggedBindCopySpan>& spans, U32 consumedDelta) noexcept {
            if (consumedDelta == 0u || spans.empty()) return;
            std::size_t w = 0u;
            for (std::size_t r = 0u; r < spans.size(); ++r)
            {
                if (spans[r].srcDeltaOffset >= consumedDelta)
                {
                    spans[w] = spans[r];
                    spans[w].srcDeltaOffset -= consumedDelta;
                    ++w;
                }
            }
            spans.resize(w);
        };
        if (pktSlot)
        {
            pktSlot->staticArenaForceShrinkOrReset = false;
            consumeStagedSpans(pktSlot->staticArenaStagedVertSpans, deltaVerts);
            consumeStagedSpans(pktSlot->staticArenaStagedIdxSpans, deltaIndices);
            pktSlot->staticArenaDeltaVertices.erase(pktSlot->staticArenaDeltaVertices.begin(),
                pktSlot->staticArenaDeltaVertices.begin() + deltaVerts);
            pktSlot->staticArenaDeltaIndices.erase(pktSlot->staticArenaDeltaIndices.begin(),
                pktSlot->staticArenaDeltaIndices.begin() + deltaIndices);
            if (pktSlot->staticArenaDeltaVertices.empty())
            {
                pktSlot->staticArenaDeltaVertices.clear();
                pktSlot->staticArenaStagedVertSpans.clear();
            }
            if (pktSlot->staticArenaDeltaIndices.empty())
            {
                pktSlot->staticArenaDeltaIndices.clear();
                pktSlot->staticArenaStagedIdxSpans.clear();
            }
        }
        else
        {
            auto& spanSt = staticArenaCopySpanState();
            consumeStagedSpans(spanSt.stagedVertSpans, deltaVerts);
            consumeStagedSpans(spanSt.stagedIdxSpans, deltaIndices);
            st.staticArenaDeltaVertices.erase(st.staticArenaDeltaVertices.begin(),
                st.staticArenaDeltaVertices.begin() + deltaVerts);
            st.staticArenaDeltaIndices.erase(st.staticArenaDeltaIndices.begin(),
                st.staticArenaDeltaIndices.begin() + deltaIndices);
            if (st.staticArenaDeltaVertices.empty())
            {
                std::vector<D3D12NativeSceneVertex>().swap(st.staticArenaDeltaVertices);
                spanSt.stagedVertSpans.clear();
            }
            if (st.staticArenaDeltaIndices.empty())
            {
                std::vector<U32>().swap(st.staticArenaDeltaIndices);
                spanSt.stagedIdxSpans.clear();
            }
        }
    }

    GpuSkinStagingScratch& gpuSkinStagingScratch() noexcept
    {
        static GpuSkinStagingScratch* const sScratch = new GpuSkinStagingScratch();
        return *sScratch;
    }

    void resetGpuSkinStagingScratch() noexcept
    {
        gpuSkinStagingScratch() = GpuSkinStagingScratch{};
    }

    DirectNativeGpuSkinningBatch::~DirectNativeGpuSkinningBatch() noexcept
    {
        if (swappedStagedDeltas)
        {
            try
            {
                auto& ng = nextGenState();
                auto& scratch = gpuSkinStagingScratch();
                std::lock_guard<std::mutex> plock(ng.packetMutex);
                if (ng.stagedRiggedGen == generation)
                {
                    if (ng.stagedDeltaBindVerts.empty() && ng.stagedDeltaRiggedIndices.empty() &&
                        ng.stagedBindVertSpans.empty() && ng.stagedRiggedIdxSpans.empty())
                    {
                        std::swap(scratch.deltaBindVerts, ng.stagedDeltaBindVerts);
                        std::swap(scratch.deltaRiggedIndices, ng.stagedDeltaRiggedIndices);
                        std::swap(scratch.bindVertSpans, ng.stagedBindVertSpans);
                        std::swap(scratch.riggedIdxSpans, ng.stagedRiggedIdxSpans);
                    }
                    else
                    {
                        if (deltaBindVertCount > 0u)
                        {
                            ng.stagedDeltaBindVerts.insert(
                                ng.stagedDeltaBindVerts.begin(),
                                scratch.deltaBindVerts.begin(),
                                scratch.deltaBindVerts.end());
                            ng.stagedLastBatchVertBase += deltaBindVertCount;
                            for (auto& sp : ng.stagedBindVertSpans)
                            {
                                sp.srcDeltaOffset += deltaBindVertCount;
                            }
                        }
                        if (stagedVertSpanCount > 0u)
                        {
                            ng.stagedBindVertSpans.insert(
                                ng.stagedBindVertSpans.begin(),
                                scratch.bindVertSpans.begin(),
                                scratch.bindVertSpans.end());
                        }
                        if (deltaRiggedIndexCount > 0u)
                        {
                            ng.stagedDeltaRiggedIndices.insert(
                                ng.stagedDeltaRiggedIndices.begin(),
                                scratch.deltaRiggedIndices.begin(),
                                scratch.deltaRiggedIndices.end());
                            ng.stagedLastBatchIdxBase += deltaRiggedIndexCount;
                            for (auto& sp : ng.stagedRiggedIdxSpans)
                            {
                                sp.srcDeltaOffset += deltaRiggedIndexCount;
                            }
                        }
                        if (stagedIdxSpanCount > 0u)
                        {
                            ng.stagedRiggedIdxSpans.insert(
                                ng.stagedRiggedIdxSpans.begin(),
                                scratch.riggedIdxSpans.begin(),
                                scratch.riggedIdxSpans.end());
                        }
                    }
                }
            }
            catch (...)
            {
            }
            swappedStagedDeltas = false;
        }
        if (newDeltaUpload)
        {
            if (newDeltaUploadMapped) newDeltaUpload->Unmap(0u, nullptr);
            newDeltaUpload->Release();
        }
        if (newFrameUpload)
        {
            if (newFrameUploadMapped) newFrameUpload->Unmap(0u, nullptr);
            newFrameUpload->Release();
        }
        if (newBindVb) newBindVb->Release();
        if (newRiggedIb) newRiggedIb->Release();
        if (newSkinnedCurrVb) newSkinnedCurrVb->Release();
        if (newSkinnedPrevPos) newSkinnedPrevPos->Release();
        if (newSkinInputDefault) newSkinInputDefault->Release();
    }


    U64 DirectNativeGpuSkinningBatch::computeRestrainedDefaultCap(U64 reqBytes, U64 minCap, bool highCrowdHeadroom) noexcept
    {
        // Round 43: raise highCrowdHeadroom step cap from 48 MB to 128 MB so bindVb/skinCurr grow
        // in ~3-4 clean steps during a 70-avatar club arrival instead of 10-12 small reallocations
        // that outpace the worker thread and trigger 250-315 ms sync GpuSkinDefaultCreate stalls.
        constexpr U64 k128MB = 128ull * 1024ull * 1024ull;
        constexpr U64 k64MB = 64ull * 1024ull * 1024ull;
        const U64 grown = highCrowdHeadroom
            ? std::min<U64>(reqBytes + (reqBytes >> 1u), reqBytes + k128MB)
            : ((reqBytes > k64MB)
                ? (reqBytes + (reqBytes >> 2u))
                : (reqBytes + (reqBytes >> 1u)));
        return (std::max<U64>(grown, minCap) + 65535ull) & ~65535ull;
    }


    bool DirectNativeGpuSkinningBatch::createDefaultBuffer(
        ID3D12Device* dev,
        U64 byteCap,
        D3D12_RESOURCE_FLAGS flags,
        ID3D12Resource*& outRes,
        const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        D3D12_HEAP_PROPERTIES defHeap = {};
        defHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defHeap.CreationNodeMask = 1u;
        defHeap.VisibleNodeMask = 1u;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = byteCap;
        desc.Height = 1u;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Flags = flags;
        NativeSceneCpuPhaseScope createCpu(cpuProbe, NativeSceneCpuPhase::GpuSkinDefaultCreate);
        // Round 43: avoid redundant zero-fill on large DEFAULT rigged/skin arena fallback buffers.
        HRESULT createHr = dev->CreateCommittedResource(
                &defHeap, D3D12_HEAP_FLAG_CREATE_NOT_ZEROED, &desc,
                D3D12_RESOURCE_STATE_COMMON, nullptr,
                __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes));
        if (FAILED(createHr) || !outRes)
        {
            if (outRes) { outRes->Release(); outRes = nullptr; }
            createHr = dev->CreateCommittedResource(
                    &defHeap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&outRes));
        }
        createCpu.finish();
        if (FAILED(createHr) || !outRes)
        {
            return false;
        }
        (void)outRes->SetName(L"Firedodo_RiggedSkinArenaDefault");
        NativeSceneCpuPhaseScope priorityCpu(cpuProbe, NativeSceneCpuPhase::GpuSkinResidencyPriority);
        setD3D12PageableResidencyPriorityHigh(dev, outRes);
        return true;
    }

    bool DirectNativeGpuSkinningBatch::takeOrCreateDefaultBuffer(
        ID3D12Device* dev,
        firedodo_d3d12_buffer_factory::Slot slot,
        U64 needBytes,
        U64& ioCapBytes,
        D3D12_RESOURCE_FLAGS flags,
        ID3D12Resource*& outRes,
        const NativeSceneCpuProbe* cpuProbe) noexcept
    {
        namespace bf = firedodo_d3d12_buffer_factory;
        U64 gotBytes = 0u;
        outRes = bf::take(dev, slot, needBytes, ioCapBytes * 2u, flags, gotBytes);
        if (outRes)
        {
            ioCapBytes = gotBytes;
            return true;
        }
        const auto t0 = std::chrono::steady_clock::now();
        if (!createDefaultBuffer(dev, ioCapBytes, flags, outRes, cpuProbe)) return false;
        bf::noteSyncCreate(slot, ioCapBytes,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        return true;
    }

    ID3D12Resource* DirectNativeGpuSkinningBatch::takeShrinkBuffer(
        ID3D12Device* dev,
        firedodo_d3d12_buffer_factory::Slot slot,
        U64 needBytes,
        U64 targetBytes,
        U64 oldCapBytes,
        D3D12_RESOURCE_FLAGS flags,
        U64& outBytes) noexcept
    {
        namespace bf = firedodo_d3d12_buffer_factory;
        outBytes = 0u;
        const U64 maxBytes = targetBytes + (oldCapBytes > targetBytes ? (oldCapBytes - targetBytes) / 2u : 0u);
        if (ID3D12Resource* res = bf::take(dev, slot, needBytes, maxBytes, flags, outBytes))
        {
            return res;
        }
        bf::request(dev, slot, targetBytes, flags, maxBytes);
        return nullptr;
    }

    void DirectNativeGpuSkinningBatch::requestSuccessor(
        ID3D12Device* dev,
        firedodo_d3d12_buffer_factory::Slot slot,
        U64 usedBytes,
        U64 capBytes,
        U64 maxBytes,
        U64 minCap,
        bool highCrowdHeadroom,
        D3D12_RESOURCE_FLAGS flags) noexcept
    {
        // The size the growth below would pick once the buffer is just exceeded.
        const U64 grownFrom = capBytes + 65536u;
        const U64 next = clampArenaBufferBytes(
            computeRestrainedDefaultCap(grownFrom, minCap, highCrowdHeadroom), maxBytes, std::min<U64>(grownFrom, maxBytes));
        firedodo_d3d12_buffer_factory::requestSuccessor(dev, slot, usedBytes, capBytes, maxBytes, next, flags);
    }


    void DirectNativeGpuSkinningBatch::updateUploadRingAutoShrink(
        ID3D12Device* dev,
        U32 curSlot,
        U32 reqBytes,
        ID3D12Resource* const (&ringBufs)[3],
        const U32 (&ringCaps)[3],
        U32 (&lowDemandCounters)[3],
        ID3D12Resource*& inoutNewUpload,
        U32& inoutNewUploadCap,
        void*& inoutNewUploadMapped,
        ID3D12Resource*& inoutActiveUpload,
        void*& inoutActiveUploadMapped,
        bool suppressShrink) noexcept
    {
        constexpr U32 kShrinkCapThresholdBytes = 64u * 1024u * 1024u;
        constexpr U32 kShrinkLowDemandFrames = 600u;
        constexpr U32 kShrinkMaxTargetBytes = 32u * 1024u * 1024u;
        constexpr U32 kShrinkMinWarmBytes = 4u * 1024u * 1024u;

        if (suppressShrink)
        {
            return;
        }

        for (U32 i = 0u; i < 3u; ++i)
        {
            if (ringBufs[i] &&
                ringCaps[i] > kShrinkCapThresholdBytes &&
                static_cast<U64>(reqBytes) * 4ull < static_cast<U64>(ringCaps[i]))
            {
                ++lowDemandCounters[i];
            }
            else
            {
                lowDemandCounters[i] = 0u;
            }
        }

        if (!inoutNewUpload &&
            ringBufs[curSlot] &&
            ringCaps[curSlot] > kShrinkCapThresholdBytes &&
            lowDemandCounters[curSlot] >= kShrinkLowDemandFrames &&
            reqBytes <= kShrinkMaxTargetBytes)
        {
            const U32 alignedReq = (reqBytes > 0u) ? ((std::max<U32>(reqBytes, 65536u) + 65535u) & ~65535u) : 0u;
            const U32 shrinkTarget = (alignedReq == 0u)
                ? kShrinkMinWarmBytes
                : std::max<U32>(
                      alignedReq,
                      std::min<U32>(
                          kShrinkMaxTargetBytes,
                          std::max<U32>(
                              static_cast<U32>(std::min<U64>(kShrinkMaxTargetBytes, static_cast<U64>(alignedReq) * 2ull)),
                              kShrinkMinWarmBytes)));
            if (ensureDirectNativeUploadBuffer(
                    dev, shrinkTarget, inoutNewUpload, inoutNewUploadCap, &inoutNewUploadMapped, true))
            {
                lowDemandCounters[curSlot] = 0u;
                if (reqBytes > 0u)
                {
                    inoutActiveUpload = inoutNewUpload;
                    inoutActiveUploadMapped = inoutNewUploadMapped;
                }
            }
        }
    }


    bool DirectNativeGpuSkinningBatch::validateAndCoalesceSpans(
        const std::vector<FiredodoRiggedBindCopySpan>& rawSpans,
        U32 deltaCount,
        U32 totalCount,
        U32 preservedCount,
        std::vector<FiredodoRiggedBindCopySpan>& outCoalesced,
        bool& outOverlapsPreserved) noexcept
    {
        outCoalesced.clear();
        outOverlapsPreserved = false;
        if (rawSpans.empty()) return true;
        outCoalesced.reserve(rawSpans.size());
        for (const auto& sp : rawSpans)
        {
            if (sp.elementCount == 0u) continue;
            if (static_cast<U64>(sp.srcDeltaOffset) + static_cast<U64>(sp.elementCount) > static_cast<U64>(deltaCount) ||
                static_cast<U64>(sp.dstBaseOffset) + static_cast<U64>(sp.elementCount) > static_cast<U64>(totalCount))
            {
                outCoalesced.clear();
                return false;
            }
            if (sp.dstBaseOffset < preservedCount)
            {
                outOverlapsPreserved = true;
            }
            if (!outCoalesced.empty())
            {
                auto& prev = outCoalesced.back();
                if (prev.dstBaseOffset + prev.elementCount == sp.dstBaseOffset &&
                    prev.srcDeltaOffset + prev.elementCount == sp.srcDeltaOffset)
                {
                    prev.elementCount += sp.elementCount;
                    continue;
                }
            }
            outCoalesced.push_back(sp);
        }
        return true;
    }

    bool DirectNativeGpuSkinningBatch::prepare(
        FiredodoD3D12NativeCutoverState& st,
        U32 frameSlot,
        U32& outPrevMatrixCount,
        const NativeSceneCpuProbe* cpuProbe,
        CutoverSkinPacketOverride* overrideSkin) noexcept
    {
        static U32 sRiggedArenaLowUtilFrames = 0u;
        constexpr U64 k4MB = 4ull * 1024ull * 1024ull;
        constexpr U64 k16MB = 16ull * 1024ull * 1024ull;
        constexpr U64 kMinRiggedShrinkSavingsBytes = 128ull * 1024ull * 1024ull;
        constexpr U64 kMinBindFloorBytes = 32ull * 1024ull * 1024ull;
        constexpr U64 kMinIbFloorBytes = 8ull * 1024ull * 1024ull;
        constexpr U64 kMinCurrSkinnedFloorBytes = 16ull * 1024ull * 1024ull;
        constexpr U64 kMinPrevSkinnedFloorBytes = 8ull * 1024ull * 1024ull;

        U32 shrinkHintBindVerts = 0u;
        U32 shrinkHintIndices = 0u;
        U32 shrinkHintSkinnedVerts = 0u;
        const bool explicitRiggedShrinkReq = firedodoConsumeRiggedArenaGpuShrinkRequest(
            &shrinkHintBindVerts, &shrinkHintIndices, &shrinkHintSkinnedVerts);
        const bool suppressActiveRiggedArenaShrink = cpuProbe && cpuProbe->suppressActiveRiggedArenaShrink;
        const U64 effectiveMinRiggedShrinkSavings = explicitRiggedShrinkReq
            ? (32ull * 1024ull * 1024ull)
            : kMinRiggedShrinkSavingsBytes;

        slot = frameSlot % 3u;
        outPrevMatrixCount = 0u;
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev) return false;
        // Round 38: the device the scene thread's compaction asks the buffer factory with.
        firedodo_d3d12_buffer_factory::noteDevice(dev);
        firedodo_d3d12_buffer_factory::logIfDue();
        const U64 dxgiBudgetNow = st.lastMemoryStats.dxgiLocalBudgetBytes;
        const U64 dxgiUsageNow = st.lastMemoryStats.dxgiLocalUsageBytes;
        const U64 dxgiNonLocNow = st.lastMemoryStats.dxgiNonLocalUsageBytes;
        const U64 trackedUploadRingsNow =
            st.lastMemoryStats.meshUploadHeapBytes +
            st.lastMemoryStats.texUploadHeapBytes +
            st.lastMemoryStats.cbvUploadHeapBytes;
        // R125 (Granskning 3.9): Subtract our own tracked upload/readback rings from non-local
        // before triggering buffer-factory severe pressure (matches R110 Governor net non-local).
        const U64 netNonLocNow =
            firedodo_d3d12_vram_governor::computeNetNonLocalBytes(dxgiNonLocNow, trackedUploadRingsNow);
        const U64 dxgiHeadroomNow = (dxgiBudgetNow > dxgiUsageNow) ? (dxgiBudgetNow - dxgiUsageNow) : 0u;
        const bool factoryVramPressured =
            st.worldTexResidencyPressure.load(std::memory_order_relaxed) ||
            (dxgiBudgetNow > 0u && dxgiHeadroomNow < (1024ull * 1024ull * 1024ull));
        const bool factorySevereVramPressured =
            (firedodo_d3d12_vram_governor::sUnifiedVramGovernorAtomics.forceBufferFactorySevereCap.load(std::memory_order_relaxed) != 0u) ||
            ((dxgiBudgetNow > 0u) &&
             (dxgiHeadroomNow < (768ull * 1024ull * 1024ull) ||
              (netNonLocNow >= (384ull * 1024ull * 1024ull) && dxgiHeadroomNow < (1024ull * 1024ull * 1024ull))));
        firedodo_d3d12_buffer_factory::noteVramPressure(factoryVramPressured);
        firedodo_d3d12_buffer_factory::noteSevereVramPressure(factorySevereVramPressured);
        if (factorySevereVramPressured)
        {
            firedodo_d3d12_reserved_arena::clearSpareHeaps();
        }

        // Round 38: the largest useful size of each rigged arena buffer (the arena caps), and
        // whether a wanted shrink waits for the buffer factory's worker this frame.
        U32 maxBindVertCount = 0u;
        U32 maxBindIndexCount = 0u;
        U32 maxSkinnedVertCount = 0u;
        firedodo_d3d12_scene::riggedArenaMaxCounts(maxBindVertCount, maxBindIndexCount, maxSkinnedVertCount);
        const U64 gpuBindStrideBytes = firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes();
        const U64 maxBindBytes = static_cast<U64>(maxBindVertCount) * gpuBindStrideBytes;
        const U64 maxIbBytes = static_cast<U64>(maxBindIndexCount) * sizeof(U32);
        const U64 maxCurrBytes = static_cast<U64>(maxSkinnedVertCount) * sizeof(D3D12NativeSceneVertex);
        const U64 maxPrevBytes = static_cast<U64>(maxSkinnedVertCount) * (sizeof(float) * 4u);
        bool riggedShrinkWaits = false;

        auto& ng = nextGenState();
        auto& scratch = gpuSkinStagingScratch();
        const auto d3dCaps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
        const bool useReservedRiggedArena =
            firedodo_d3d12_reserved_arena::isReservedRiggedArenaEnvEnabled(d3dCaps.tiledResourcesTier) &&
            st.directPresentQueue != nullptr;
        bool anyReservedTilesMapped = false;
        reservedBindFirstUse = false;
        reservedIbFirstUse = false;
        reservedBindTrimTargetBytes = 0u;
        reservedIbTrimTargetBytes = 0u;
        reservedCurrTrimTargetBytes = 0u;
        reservedPrevTrimTargetBytes = 0u;
        const U64 curTotalRiggedGpuCap =
            ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes +
            ng.skinnedCurrVertexCapBytes + ng.skinnedPrevPosCapBytes;
        {
            std::lock_guard<std::mutex> plock(ng.packetMutex);
            const bool hasSkinPkt = (overrideSkin != nullptr) ? overrideSkin->valid : ng.hasPublishedSkinPacket;
            if (!hasSkinPkt)
            {
                scratch.prevDrawWorldMatrices16f.clear();
                scratch.consumedSkinPacketSerial = 0u;
                scratch.cachedPrevDrawWorldMatrixCount = 0u;
                ng.lastDispatchedSkinnedVerts = 0u;
                ID3D12Resource* dummyUp = nullptr;
                void* dummyMap = nullptr;
                updateUploadRingAutoShrink(
                    dev, slot, 0u, ng.riggedDeltaUpload, ng.riggedDeltaUploadCapBytes,
                    ng.riggedDeltaUploadLowDemandFrames, newDeltaUpload, newDeltaUploadCap,
                    newDeltaUploadMapped, dummyUp, dummyMap);
                updateUploadRingAutoShrink(
                    dev, slot, 0u, ng.skinFrameUpload, ng.skinFrameUploadCapBytes,
                    ng.skinFrameUploadLowDemandFrames, newFrameUpload, newFrameUploadCap,
                    newFrameUploadMapped, dummyUp, dummyMap);
                if (curTotalRiggedGpuCap >= (kMinRiggedShrinkSavingsBytes + 64ull * 1024ull * 1024ull))
                {
                    ++sRiggedArenaLowUtilFrames;
                    if (explicitRiggedShrinkReq || sRiggedArenaLowUtilFrames >= 120u)
                    {
                        idleEmptyRiggedShrink = true;
                        isRiggedGpuShrink = true;
                        riggedGpuShrinkBytesPlanned = curTotalRiggedGpuCap;
                        sRiggedArenaLowUtilFrames = 0u;
                    }
                }
                else
                {
                    sRiggedArenaLowUtilFrames = 0u;
                }
                return true;
            }
            if (overrideSkin != nullptr)
            {
                generation = overrideSkin->riggedGen;
                totalBindVerts = overrideSkin->totalBindVerts;
                totalRiggedIndices = overrideSkin->totalRiggedIndices;
                totalSkinnedOutVerts = overrideSkin->totalSkinnedOutputVerts;
                if (overrideSkin->deltaBindVerts) std::swap(scratch.deltaBindVerts, *overrideSkin->deltaBindVerts);
                else scratch.deltaBindVerts.clear();
                if (overrideSkin->deltaRiggedIndices) std::swap(scratch.deltaRiggedIndices, *overrideSkin->deltaRiggedIndices);
                else scratch.deltaRiggedIndices.clear();
                if (overrideSkin->bindVertSpans) std::swap(scratch.bindVertSpans, *overrideSkin->bindVertSpans);
                else scratch.bindVertSpans.clear();
                if (overrideSkin->riggedIdxSpans) std::swap(scratch.riggedIdxSpans, *overrideSkin->riggedIdxSpans);
                else scratch.riggedIdxSpans.clear();
                if (overrideSkin->deltaBindVerts) overrideSkin->deltaBindVerts->clear();
                if (overrideSkin->deltaRiggedIndices) overrideSkin->deltaRiggedIndices->clear();
                if (overrideSkin->bindVertSpans) overrideSkin->bindVertSpans->clear();
                if (overrideSkin->riggedIdxSpans) overrideSkin->riggedIdxSpans->clear();
                swappedStagedDeltas = true;
                if (scratch.consumedSkinPacketSerial != overrideSkin->skinPacketSerial ||
                    overrideSkin->skinPacketSerial == 0u)
                {
                    if (overrideSkin->skinJobs) std::swap(scratch.skinJobs, *overrideSkin->skinJobs);
                    if (overrideSkin->currPaletteFloat4) std::swap(scratch.currPaletteFloat4, *overrideSkin->currPaletteFloat4);
                    if (overrideSkin->prevPaletteFloat4) std::swap(scratch.prevPaletteFloat4, *overrideSkin->prevPaletteFloat4);
                    if (overrideSkin->prevDrawWorldMatrices16f) std::swap(scratch.prevDrawWorldMatrices16f, *overrideSkin->prevDrawWorldMatrices16f);
                    scratch.consumedSkinPacketSerial = overrideSkin->skinPacketSerial;
                    scratch.cachedPrevDrawWorldMatrixCount = overrideSkin->prevDrawWorldMatrixCount;
                }
            }
            else
            {
                generation = ng.stagedRiggedGen;
                totalBindVerts = ng.stagedTotalBindVerts;
                totalRiggedIndices = ng.stagedTotalRiggedIndices;
                totalSkinnedOutVerts = ng.stagedTotalSkinnedOutputVerts;
                std::swap(scratch.deltaBindVerts, ng.stagedDeltaBindVerts);
                std::swap(scratch.deltaRiggedIndices, ng.stagedDeltaRiggedIndices);
                std::swap(scratch.bindVertSpans, ng.stagedBindVertSpans);
                std::swap(scratch.riggedIdxSpans, ng.stagedRiggedIdxSpans);
                ng.stagedDeltaBindVerts.clear();
                ng.stagedDeltaRiggedIndices.clear();
                ng.stagedBindVertSpans.clear();
                ng.stagedRiggedIdxSpans.clear();
                ng.stagedLastBatchVertBase = 0u;
                ng.stagedLastBatchIdxBase = 0u;
                ng.stagedBatchHasDataForTrailingSpans = false;
                swappedStagedDeltas = true;
                if (scratch.consumedSkinPacketSerial != ng.stagedSkinPacketSerial || ng.stagedSkinPacketSerial == 0u)
                {
                    std::swap(scratch.skinJobs, ng.stagedSkinJobs);
                    std::swap(scratch.currPaletteFloat4, ng.stagedCurrBonePaletteFloat4);
                    std::swap(scratch.prevPaletteFloat4, ng.stagedPrevBonePaletteFloat4);
                    std::swap(scratch.prevDrawWorldMatrices16f, ng.stagedPrevDrawWorldMatrices16f);
                    scratch.consumedSkinPacketSerial = ng.stagedSkinPacketSerial;
                    scratch.cachedPrevDrawWorldMatrixCount = ng.stagedPrevDrawWorldMatrixCount;
                }
            }
            outPrevMatrixCount = scratch.cachedPrevDrawWorldMatrixCount;
        }

        deltaBindVertCount = static_cast<U32>(scratch.deltaBindVerts.size());
        deltaRiggedIndexCount = static_cast<U32>(scratch.deltaRiggedIndices.size());
        stagedVertSpanCount = static_cast<U32>(scratch.bindVertSpans.size());
        stagedIdxSpanCount = static_cast<U32>(scratch.riggedIdxSpans.size());
        jobCount = static_cast<U32>(scratch.skinJobs.size());
        currPaletteFloat4Count = static_cast<U32>(scratch.currPaletteFloat4.size() / 4u);
        prevPaletteFloat4Count = static_cast<U32>(scratch.prevPaletteFloat4.size() / 4u);

        U32 reqDeltaUpBytesForShrink = 0u;
        U32 reqSkinFrameUpBytesForShrink = 0u;

        if (totalBindVerts == 0u || totalRiggedIndices == 0u)
        {
            if (curTotalRiggedGpuCap >= (kMinRiggedShrinkSavingsBytes + 64ull * 1024ull * 1024ull))
            {
                ++sRiggedArenaLowUtilFrames;
                if (explicitRiggedShrinkReq || sRiggedArenaLowUtilFrames >= 120u)
                {
                    idleEmptyRiggedShrink = true;
                    isRiggedGpuShrink = true;
                    riggedGpuShrinkBytesPlanned = curTotalRiggedGpuCap;
                    sRiggedArenaLowUtilFrames = 0u;
                }
            }
            else
            {
                sRiggedArenaLowUtilFrames = 0u;
            }
        }

        bool crowdHeadroomActive = false;
        const auto& skinSceneDraws = (overrideSkin != nullptr && overrideSkin->sceneDraws != nullptr)
            ? *overrideSkin->sceneDraws
            : st.sceneDraws;
        if (totalBindVerts > 0u && totalRiggedIndices > 0u)
        {
            crowdHeadroomActive = (totalBindVerts >= 380000u || jobCount >= 350u);
            if (!crowdHeadroomActive && jobCount >= 60u && !skinSceneDraws.empty())
            {
                std::array<U32, 6> seenAvatars{};
                U32 seenAvatarCount = 0u;
                for (const auto& draw : skinSceneDraws)
                {
                    const U32 avId = draw.riggedAvatarId;
                    if (avId == 0u) continue;
                    bool found = false;
                    for (U32 si = 0u; si < seenAvatarCount; ++si)
                    {
                        if (seenAvatars[si] == avId) { found = true; break; }
                    }
                    if (!found)
                    {
                        seenAvatars[seenAvatarCount++] = avId;
                        if (seenAvatarCount >= 6u)
                        {
                            crowdHeadroomActive = true;
                            break;
                        }
                    }
                }
            }
            oldBindVb = ng.riggedBindVertexDefault;
            oldRiggedIb = ng.riggedIndexDefault;
            oldBindCap = ng.riggedBindVertexCapBytes;
            oldRiggedIbCap = ng.riggedIndexCapBytes;
            oldUploadedGen = ng.gpuUploadedRiggedGen;

            const U64 liveReqBindBytes = static_cast<U64>(totalBindVerts) * gpuBindStrideBytes;
            const U64 liveReqIbBytes = static_cast<U64>(totalRiggedIndices) * sizeof(U32);
            const U64 liveReqCurrBytes = static_cast<U64>(totalSkinnedOutVerts) * sizeof(D3D12NativeSceneVertex);
            const U64 liveReqPrevBytes = static_cast<U64>(totalSkinnedOutVerts) * (sizeof(float) * 4u);
            const U64 liveTotalRiggedBytes =
                liveReqBindBytes + liveReqIbBytes + liveReqCurrBytes + liveReqPrevBytes;

            const U64 targetShrinkBindCap =
                (std::max<U64>(liveReqBindBytes + (liveReqBindBytes >> 1u), kMinBindFloorBytes) + (k16MB - 1ull)) & ~(k16MB - 1ull);
            const U64 targetShrinkIbCap =
                (std::max<U64>(liveReqIbBytes + (liveReqIbBytes >> 1u), kMinIbFloorBytes) + (k4MB - 1ull)) & ~(k4MB - 1ull);
            const U64 targetShrinkCurrCap = (totalSkinnedOutVerts > 0u)
                ? ((std::max<U64>(liveReqCurrBytes + (liveReqCurrBytes >> 1u), kMinCurrSkinnedFloorBytes) + (k16MB - 1ull)) & ~(k16MB - 1ull))
                : 0ull;
            const U64 targetShrinkPrevCap = (totalSkinnedOutVerts > 0u)
                ? ((std::max<U64>(liveReqPrevBytes + (liveReqPrevBytes >> 1u), kMinPrevSkinnedFloorBytes) + (k4MB - 1ull)) & ~(k4MB - 1ull))
                : 0ull;
            const U64 targetTotalRiggedCap =
                targetShrinkBindCap + targetShrinkIbCap + targetShrinkCurrCap + targetShrinkPrevCap;

            if (curTotalRiggedGpuCap >= targetTotalRiggedCap + effectiveMinRiggedShrinkSavings &&
                liveTotalRiggedBytes * 100ull < curTotalRiggedGpuCap * 45ull)
            {
                ++sRiggedArenaLowUtilFrames;
            }
            else
            {
                sRiggedArenaLowUtilFrames = 0u;
            }
            const U32 activeRiggedShrinkDwell = useReservedRiggedArena ? 600u : 120u;
            const bool allowActiveRiggedShrink =
                !suppressActiveRiggedArenaShrink &&
                (explicitRiggedShrinkReq || sRiggedArenaLowUtilFrames >= activeRiggedShrinkDwell) &&
                (curTotalRiggedGpuCap >= targetTotalRiggedCap + effectiveMinRiggedShrinkSavings);

            preservedBindVerts =
                (oldUploadedGen == generation && oldBindVb) ? std::min<U32>(ng.gpuUploadedBindVerts, totalBindVerts) : 0u;
            preservedRiggedIndices =
                (oldUploadedGen == generation && oldRiggedIb) ? std::min<U32>(ng.gpuUploadedRiggedIndices, totalRiggedIndices) : 0u;

            const bool spansVertOk = validateAndCoalesceSpans(
                scratch.bindVertSpans, deltaBindVertCount, totalBindVerts, preservedBindVerts,
                scratch.coalescedVertSpans, vertSpanOverlapsPreserved);
            const bool spansIdxOk = validateAndCoalesceSpans(
                scratch.riggedIdxSpans, deltaRiggedIndexCount, totalRiggedIndices, preservedRiggedIndices,
                scratch.coalescedIdxSpans, idxSpanOverlapsPreserved);

            hasExplicitVertSpans = spansVertOk && !scratch.coalescedVertSpans.empty();
            hasExplicitIdxSpans = spansIdxOk && !scratch.coalescedIdxSpans.empty();

            const bool vertLayoutValid = hasExplicitVertSpans
                ? (deltaBindVertCount > 0u)
                : (spansVertOk &&
                   deltaBindVertCount <= totalBindVerts &&
                   (deltaBindVertCount == 0u || (totalBindVerts - deltaBindVertCount) == preservedBindVerts));
            const bool idxLayoutValid = hasExplicitIdxSpans
                ? (deltaRiggedIndexCount > 0u)
                : (spansIdxOk &&
                   deltaRiggedIndexCount <= totalRiggedIndices &&
                   (deltaRiggedIndexCount == 0u || (totalRiggedIndices - deltaRiggedIndexCount) == preservedRiggedIndices));

            if (vertLayoutValid &&
                idxLayoutValid &&
                static_cast<U64>(preservedBindVerts) * gpuBindStrideBytes <= oldBindCap &&
                static_cast<U64>(preservedRiggedIndices) * sizeof(U32) <= oldRiggedIbCap)
            {
                const U64 reqBindBytes = static_cast<U64>(totalBindVerts) * gpuBindStrideBytes;
                const U64 reqIbBytes = static_cast<U64>(totalRiggedIndices) * sizeof(U32);
                plannedBindVb = oldBindVb;
                plannedRiggedIb = oldRiggedIb;
                plannedBindCap = oldBindCap;
                plannedRiggedIbCap = oldRiggedIbCap;

                // Round 38: growth takes the buffer the worker made ahead of need (requestSuccessor
                // below) and is clamped to the arena cap; a shrink waits for the worker's smaller
                // buffer. In the R37 club the growth took 55-547 ms on the render thread 23 times.
                namespace bf = firedodo_d3d12_buffer_factory;
                const U64 minBindCap = crowdHeadroomActive
                    ? (96ull * 1024ull * 1024ull)
                    : (65536ull * gpuBindStrideBytes); // ~2.5-4 MB initial
                const U64 minIbCap = crowdHeadroomActive
                    ? (24ull * 1024ull * 1024ull)
                    : (262144ull * sizeof(U32)); // 1 MB initial
                bool bindShrinkWaits = false;
                bool ibShrinkWaits = false;
                bool handledBindByReserved = false;
                bool handledIbByReserved = false;
                if (useReservedRiggedArena)
                {
                    namespace ra = firedodo_d3d12_reserved_arena;
                    const U64 bindVirtCap = ra::alignUpTileBytes(
                        std::max<U64>({maxBindBytes, reqBindBytes, 1024ull * 1024ull * 1024ull}));
                    const U64 ibVirtCap = ra::alignUpTileBytes(
                        std::max<U64>({maxIbBytes, reqIbBytes, 320ull * 1024ull * 1024ull}));
                    if (ng.reservedRiggedBindVb.active() ||
                        (oldBindVb == nullptr &&
                         ng.reservedRiggedBindVb.init(
                             dev, bindVirtCap, ra::kLargeArenaChunkBytes,
                             D3D12_RESOURCE_FLAG_NONE, L"Firedodo_ReservedRiggedBindVB")))
                    {
                        U64 mappedDelta = 0u;
                        if (ng.reservedRiggedBindVb.ensureCommittedBytes(
                                dev, st.directPresentQueue, reqBindBytes, mappedDelta,
                                &setD3D12PageableResidencyPriorityHigh, L"Firedodo_ReservedRiggedBindVB_Heap"))
                        {
                            ng.reservedRiggedBindVb.prefetchNextChunkIfNeeded(
                                dev, reqBindBytes, !factorySevereVramPressured);
                            if (mappedDelta > 0u) anyReservedTilesMapped = true;
                            ng.riggedBindVertexDefault = ng.reservedRiggedBindVb.resource();
                            ng.riggedBindVertexCapBytes = ng.reservedRiggedBindVb.committedBytes();
                            plannedBindVb = ng.riggedBindVertexDefault;
                            plannedBindCap = ng.riggedBindVertexCapBytes;
                            reservedBindFirstUse = ng.reservedBindVbInCommon;
                            handledBindByReserved = true;
                            if (allowActiveRiggedShrink && plannedBindCap > targetShrinkBindCap && targetShrinkBindCap >= reqBindBytes)
                            {
                                const U32 curChunks = static_cast<U32>(ng.reservedRiggedBindVb.chunkCount());
                                const U32 keepChunks = ra::computeCommittedChunksForBytes(
                                    targetShrinkBindCap, ng.reservedRiggedBindVb.virtualCapBytes(),
                                    ng.reservedRiggedBindVb.chunkBytes());
                                if (keepChunks < curChunks)
                                {
                                    reservedBindTrimTargetBytes = targetShrinkBindCap;
                                    isRiggedGpuShrink = true;
                                }
                            }
                        }
                        else if (ng.reservedRiggedBindVb.active())
                        {
                            return false;
                        }
                    }
                    if (ng.reservedRiggedIb.active() ||
                        (oldRiggedIb == nullptr &&
                         ng.reservedRiggedIb.init(
                             dev, ibVirtCap, ra::kMediumArenaChunkBytes,
                             D3D12_RESOURCE_FLAG_NONE, L"Firedodo_ReservedRiggedIB")))
                    {
                        U64 mappedDelta = 0u;
                        if (ng.reservedRiggedIb.ensureCommittedBytes(
                                dev, st.directPresentQueue, reqIbBytes, mappedDelta,
                                &setD3D12PageableResidencyPriorityHigh, L"Firedodo_ReservedRiggedIB_Heap"))
                        {
                            ng.reservedRiggedIb.prefetchNextChunkIfNeeded(
                                dev, reqIbBytes, !factorySevereVramPressured);
                            if (mappedDelta > 0u) anyReservedTilesMapped = true;
                            ng.riggedIndexDefault = ng.reservedRiggedIb.resource();
                            ng.riggedIndexCapBytes = ng.reservedRiggedIb.committedBytes();
                            plannedRiggedIb = ng.riggedIndexDefault;
                            plannedRiggedIbCap = ng.riggedIndexCapBytes;
                            reservedIbFirstUse = ng.reservedRiggedIbInCommon;
                            handledIbByReserved = true;
                            if (allowActiveRiggedShrink && plannedRiggedIbCap > targetShrinkIbCap && targetShrinkIbCap >= reqIbBytes)
                            {
                                const U32 curChunks = static_cast<U32>(ng.reservedRiggedIb.chunkCount());
                                const U32 keepChunks = ra::computeCommittedChunksForBytes(
                                    targetShrinkIbCap, ng.reservedRiggedIb.virtualCapBytes(),
                                    ng.reservedRiggedIb.chunkBytes());
                                if (keepChunks < curChunks)
                                {
                                    reservedIbTrimTargetBytes = targetShrinkIbCap;
                                    isRiggedGpuShrink = true;
                                }
                            }
                        }
                        else if (ng.reservedRiggedIb.active())
                        {
                            return false;
                        }
                    }
                }
                if (!handledBindByReserved)
                {
                if (!plannedBindVb || plannedBindCap < reqBindBytes)
                {
                    plannedBindCap = clampArenaBufferBytes(
                        computeRestrainedDefaultCap(reqBindBytes, minBindCap, crowdHeadroomActive), maxBindBytes, reqBindBytes);
                    if (!takeOrCreateDefaultBuffer(
                            dev, bf::Slot::RiggedBindVertex, reqBindBytes, plannedBindCap, D3D12_RESOURCE_FLAG_NONE, newBindVb, cpuProbe))
                    {
                        return false;
                    }
                    plannedBindVb = newBindVb;
                }
                else if (allowActiveRiggedShrink && oldBindVb && oldBindCap > targetShrinkBindCap && targetShrinkBindCap >= reqBindBytes)
                {
                    U64 shrunkCap = 0u;
                    newBindVb = takeShrinkBuffer(dev, bf::Slot::RiggedBindVertex, reqBindBytes, targetShrinkBindCap,
                                                 oldBindCap, D3D12_RESOURCE_FLAG_NONE, shrunkCap);
                    if (newBindVb)
                    {
                        plannedBindVb = newBindVb;
                        plannedBindCap = shrunkCap;
                        isRiggedGpuShrink = true;
                        riggedGpuShrinkBytesPlanned += (oldBindCap - shrunkCap);
                    }
                    bindShrinkWaits = !newBindVb;
                }
                else
                {
                    requestSuccessor(dev, bf::Slot::RiggedBindVertex, reqBindBytes, plannedBindCap, maxBindBytes,
                                     minBindCap, crowdHeadroomActive, D3D12_RESOURCE_FLAG_NONE);
                }
                }
                if (!handledIbByReserved)
                {
                if (!plannedRiggedIb || plannedRiggedIbCap < reqIbBytes)
                {
                    plannedRiggedIbCap = clampArenaBufferBytes(
                        computeRestrainedDefaultCap(reqIbBytes, minIbCap, crowdHeadroomActive), maxIbBytes, reqIbBytes);
                    if (!takeOrCreateDefaultBuffer(
                            dev, bf::Slot::RiggedIndex, reqIbBytes, plannedRiggedIbCap, D3D12_RESOURCE_FLAG_NONE, newRiggedIb, cpuProbe))
                    {
                        return false;
                    }
                    plannedRiggedIb = newRiggedIb;
                }
                else if (allowActiveRiggedShrink && oldRiggedIb && oldRiggedIbCap > targetShrinkIbCap && targetShrinkIbCap >= reqIbBytes)
                {
                    U64 shrunkCap = 0u;
                    newRiggedIb = takeShrinkBuffer(dev, bf::Slot::RiggedIndex, reqIbBytes, targetShrinkIbCap,
                                                   oldRiggedIbCap, D3D12_RESOURCE_FLAG_NONE, shrunkCap);
                    if (newRiggedIb)
                    {
                        plannedRiggedIb = newRiggedIb;
                        plannedRiggedIbCap = shrunkCap;
                        isRiggedGpuShrink = true;
                        riggedGpuShrinkBytesPlanned += (oldRiggedIbCap - shrunkCap);
                    }
                    ibShrinkWaits = !newRiggedIb;
                }
                else
                {
                    requestSuccessor(dev, bf::Slot::RiggedIndex, reqIbBytes, plannedRiggedIbCap, maxIbBytes,
                                     minIbCap, crowdHeadroomActive, D3D12_RESOURCE_FLAG_NONE);
                }
                }
                riggedShrinkWaits = bindShrinkWaits || ibShrinkWaits;

                vbOffset = static_cast<U64>(preservedBindVerts) * gpuBindStrideBytes;
                ibOffset = static_cast<U64>(preservedRiggedIndices) * sizeof(U32);
                vbDeltaBytes = static_cast<U64>(deltaBindVertCount) * gpuBindStrideBytes;
                ibDeltaBytes = static_cast<U64>(deltaRiggedIndexCount) * sizeof(U32);
                ibUploadOffset = vbDeltaBytes ? ((vbDeltaBytes + 255ull) & ~255ull) : 0ull;
                const U64 totalDeltaBytes = ibUploadOffset + ibDeltaBytes;
                if (totalDeltaBytes > 0u)
                {
                    if (totalDeltaBytes > 0x7FFFFFFFull) return false;
                    const U32 reqUp = static_cast<U32>(totalDeltaBytes);
                    reqDeltaUpBytesForShrink = reqUp;
                    if (ng.riggedDeltaUpload[slot] &&
                        ng.riggedDeltaUploadCapBytes[slot] >= reqUp &&
                        ng.riggedDeltaUploadMapped[slot])
                    {
                        deltaUpload = ng.riggedDeltaUpload[slot];
                        deltaUploadMapped = ng.riggedDeltaUploadMapped[slot];
                    }
                    else
                    {
                        // Round 144/147: When already in a crowd, pre-size riggedDeltaUpload[slot] to at
                        // least 32 MB (0 local VRAM; system UPLOAD heap only) so arrival & walking bursts
                        // allocate once per slot instead of triggering 28-48 ms synchronous
                        // CreateCommittedResource stalls mid-club.
                        constexpr U32 kCrowdMinRiggedDeltaUploadBytes = 32u * 1024u * 1024u;
                        U32 growUp = std::max<U32>(
                            computeRestrainedUploadGrowBytes(reqUp, ng.riggedDeltaUploadCapBytes[slot]),
                            crowdHeadroomActive ? kCrowdMinRiggedDeltaUploadBytes : 0u);
                        constexpr U32 kCrowdWarmRiggedDeltaUploadBytes = 64u * 1024u * 1024u;
                        if (crowdHeadroomActive && growUp < kCrowdWarmRiggedDeltaUploadBytes)
                        {
                            growUp = kCrowdWarmRiggedDeltaUploadBytes;
                        }
                        if (!ensureDirectNativeUploadBuffer(
                                dev, growUp, newDeltaUpload, newDeltaUploadCap, &newDeltaUploadMapped, false, cpuProbe))
                        {
                            return false;
                        }
                        deltaUpload = newDeltaUpload;
                        deltaUploadMapped = newDeltaUploadMapped;
                    }
                }
                activeArenaUpload = true;

                riggedIbv.BufferLocation = plannedRiggedIb->GetGPUVirtualAddress();
                riggedIbv.SizeInBytes = static_cast<UINT>(reqIbBytes);
                riggedIbv.Format = DXGI_FORMAT_R32_UINT;
            }
            else if (deltaBindVertCount > 0u || deltaRiggedIndexCount > 0u)
            {
                static U32 sRiggedDeltaLayoutRejectLogs = 0u;
                if (sRiggedDeltaLayoutRejectLogs < 16u || (sRiggedDeltaLayoutRejectLogs % 256u) == 0u)
                {
                    LL_WARNS("FiredodoD3D12")
                        << "[D3D12RiggedDeltaLayoutReject] gen=" << generation
                        << " oldUploadedGen=" << oldUploadedGen
                        << " vertLayoutValid=" << (vertLayoutValid ? 1 : 0)
                        << " idxLayoutValid=" << (idxLayoutValid ? 1 : 0)
                        << " spansVertOk=" << (spansVertOk ? 1 : 0)
                        << " spansIdxOk=" << (spansIdxOk ? 1 : 0)
                        << " deltaVerts=" << deltaBindVertCount
                        << " totalVerts=" << totalBindVerts
                        << " preservedVerts=" << preservedBindVerts
                        << " deltaIdx=" << deltaRiggedIndexCount
                        << " totalIdx=" << totalRiggedIndices
                        << " preservedIdx=" << preservedRiggedIndices
                        << LL_ENDL;
                }
                ++sRiggedDeltaLayoutRejectLogs;
                if (!spansVertOk || !spansIdxOk)
                {
                    swappedStagedDeltas = false;
                }
                return false;
            }
        }

        if (activeArenaUpload && totalSkinnedOutVerts > 0u)
        {
            oldSkinnedCurrVb = ng.skinnedCurrVertexDefault;
            oldSkinnedPrevPos = ng.skinnedPrevPosDefault;
            oldSkinnedCurrCap = ng.skinnedCurrVertexCapBytes;
            oldSkinnedPrevCap = ng.skinnedPrevPosCapBytes;

            if (generation == ng.gpuResidentSkinnedGen &&
                oldSkinnedCurrVb != nullptr &&
                oldSkinnedPrevPos != nullptr &&
                ng.gpuResidentSkinnedVerts > 0u)
            {
                const U64 maxCurrVertsByCap = oldSkinnedCurrCap / sizeof(D3D12NativeSceneVertex);
                const U64 maxPrevVertsByCap = oldSkinnedPrevCap / (sizeof(float) * 4u);
                const U64 safeCapVerts = std::min<U64>(maxCurrVertsByCap, maxPrevVertsByCap);
                oldResidentSkinnedVerts = static_cast<U32>(std::min<U64>(
                    safeCapVerts,
                    static_cast<U64>(std::min<U32>(ng.gpuResidentSkinnedVerts, totalSkinnedOutVerts))));
            }
            else
            {
                oldResidentSkinnedVerts = 0u;
            }

            const U64 reqCurrBytes = static_cast<U64>(totalSkinnedOutVerts) * sizeof(D3D12NativeSceneVertex);
            const U64 reqPrevBytes = static_cast<U64>(totalSkinnedOutVerts) * (sizeof(float) * 4u);

            plannedSkinnedCurrVb = oldSkinnedCurrVb;
            plannedSkinnedPrevPos = oldSkinnedPrevPos;
            plannedSkinnedCurrCap = oldSkinnedCurrCap;
            plannedSkinnedPrevCap = oldSkinnedPrevCap;

            const U64 targetShrinkBindCheck =
                (std::max<U64>(static_cast<U64>(totalBindVerts) * gpuBindStrideBytes * 3ull / 2ull, kMinBindFloorBytes) + (k16MB - 1ull)) & ~(k16MB - 1ull);
            const U64 targetShrinkIbCheck =
                (std::max<U64>(static_cast<U64>(totalRiggedIndices) * sizeof(U32) * 3ull / 2ull, kMinIbFloorBytes) + (k4MB - 1ull)) & ~(k4MB - 1ull);
            const U64 targetShrinkCurrCap =
                (std::max<U64>(reqCurrBytes + (reqCurrBytes >> 1u), kMinCurrSkinnedFloorBytes) + (k16MB - 1ull)) & ~(k16MB - 1ull);
            const U64 targetShrinkPrevCap =
                (std::max<U64>(reqPrevBytes + (reqPrevBytes >> 1u), kMinPrevSkinnedFloorBytes) + (k4MB - 1ull)) & ~(k4MB - 1ull);
            const U64 targetTotalRiggedCap =
                targetShrinkBindCheck + targetShrinkIbCheck + targetShrinkCurrCap + targetShrinkPrevCap;
            const U32 activeSkinnedShrinkDwell = useReservedRiggedArena ? 600u : 120u;
            const bool allowSkinnedShrink =
                !suppressActiveRiggedArenaShrink &&
                (isRiggedGpuShrink ||
                 ((explicitRiggedShrinkReq || sRiggedArenaLowUtilFrames >= activeSkinnedShrinkDwell) &&
                  curTotalRiggedGpuCap >= targetTotalRiggedCap + effectiveMinRiggedShrinkSavings));

            // Round 38: as the bind arena above (worker-made growth, clamp to the cap, waiting shrink).
            namespace bf = firedodo_d3d12_buffer_factory;
            constexpr D3D12_RESOURCE_FLAGS kSkinnedFlags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            const U64 minCurrCap = crowdHeadroomActive
                ? (64ull * 1024ull * 1024ull)
                : (65536ull * sizeof(D3D12NativeSceneVertex));
            const U64 minPrevCap = crowdHeadroomActive
                ? (24ull * 1024ull * 1024ull)
                : (65536ull * 16ull);
            bool handledCurrByReserved = false;
            bool handledPrevByReserved = false;
            if (useReservedRiggedArena)
            {
                namespace ra = firedodo_d3d12_reserved_arena;
                const U64 currVirtCap = ra::alignUpTileBytes(
                    std::max<U64>({maxCurrBytes, reqCurrBytes, 640ull * 1024ull * 1024ull}));
                const U64 prevVirtCap = ra::alignUpTileBytes(
                    std::max<U64>({maxPrevBytes, reqPrevBytes, 256ull * 1024ull * 1024ull}));
                if (ng.reservedSkinnedCurrVb.active() ||
                    (oldSkinnedCurrVb == nullptr &&
                     ng.reservedSkinnedCurrVb.init(
                         dev, currVirtCap, ra::kLargeArenaChunkBytes,
                         kSkinnedFlags, L"Firedodo_ReservedSkinnedCurrVB")))
                {
                    U64 mappedDelta = 0u;
                    if (ng.reservedSkinnedCurrVb.ensureCommittedBytes(
                            dev, st.directPresentQueue, reqCurrBytes, mappedDelta,
                            &setD3D12PageableResidencyPriorityHigh, L"Firedodo_ReservedSkinnedCurrVB_Heap"))
                    {
                        ng.reservedSkinnedCurrVb.prefetchNextChunkIfNeeded(
                            dev, reqCurrBytes, !factorySevereVramPressured);
                        if (mappedDelta > 0u) anyReservedTilesMapped = true;
                        ng.skinnedCurrVertexDefault = ng.reservedSkinnedCurrVb.resource();
                        ng.skinnedCurrVertexCapBytes = ng.reservedSkinnedCurrVb.committedBytes();
                        plannedSkinnedCurrVb = ng.skinnedCurrVertexDefault;
                        plannedSkinnedCurrCap = ng.skinnedCurrVertexCapBytes;
                        handledCurrByReserved = true;
                        if (allowSkinnedShrink && plannedSkinnedCurrCap > targetShrinkCurrCap && targetShrinkCurrCap >= reqCurrBytes)
                        {
                            const U32 curChunks = static_cast<U32>(ng.reservedSkinnedCurrVb.chunkCount());
                            const U32 keepChunks = ra::computeCommittedChunksForBytes(
                                targetShrinkCurrCap, ng.reservedSkinnedCurrVb.virtualCapBytes(),
                                ng.reservedSkinnedCurrVb.chunkBytes());
                            if (keepChunks < curChunks)
                            {
                                reservedCurrTrimTargetBytes = targetShrinkCurrCap;
                                isRiggedGpuShrink = true;
                            }
                        }
                    }
                    else if (ng.reservedSkinnedCurrVb.active())
                    {
                        return false;
                    }
                }
                if (ng.reservedSkinnedPrevPos.active() ||
                    (oldSkinnedPrevPos == nullptr &&
                     ng.reservedSkinnedPrevPos.init(
                         dev, prevVirtCap, ra::kMediumArenaChunkBytes,
                         kSkinnedFlags, L"Firedodo_ReservedSkinnedPrevPos")))
                {
                    U64 mappedDelta = 0u;
                    if (ng.reservedSkinnedPrevPos.ensureCommittedBytes(
                            dev, st.directPresentQueue, reqPrevBytes, mappedDelta,
                            &setD3D12PageableResidencyPriorityHigh, L"Firedodo_ReservedSkinnedPrevPos_Heap"))
                    {
                        ng.reservedSkinnedPrevPos.prefetchNextChunkIfNeeded(
                            dev, reqPrevBytes, !factorySevereVramPressured);
                        if (mappedDelta > 0u) anyReservedTilesMapped = true;
                        ng.skinnedPrevPosDefault = ng.reservedSkinnedPrevPos.resource();
                        ng.skinnedPrevPosCapBytes = ng.reservedSkinnedPrevPos.committedBytes();
                        plannedSkinnedPrevPos = ng.skinnedPrevPosDefault;
                        plannedSkinnedPrevCap = ng.skinnedPrevPosCapBytes;
                        handledPrevByReserved = true;
                        if (allowSkinnedShrink && plannedSkinnedPrevCap > targetShrinkPrevCap && targetShrinkPrevCap >= reqPrevBytes)
                        {
                            const U32 curChunks = static_cast<U32>(ng.reservedSkinnedPrevPos.chunkCount());
                            const U32 keepChunks = ra::computeCommittedChunksForBytes(
                                targetShrinkPrevCap, ng.reservedSkinnedPrevPos.virtualCapBytes(),
                                ng.reservedSkinnedPrevPos.chunkBytes());
                            if (keepChunks < curChunks)
                            {
                                reservedPrevTrimTargetBytes = targetShrinkPrevCap;
                                isRiggedGpuShrink = true;
                            }
                        }
                    }
                    else if (ng.reservedSkinnedPrevPos.active())
                    {
                        return false;
                    }
                }
            }
            if (!handledCurrByReserved)
            {
            if (!plannedSkinnedCurrVb || plannedSkinnedCurrCap < reqCurrBytes)
            {
                plannedSkinnedCurrCap = clampArenaBufferBytes(
                    computeRestrainedDefaultCap(reqCurrBytes, minCurrCap, crowdHeadroomActive), maxCurrBytes, reqCurrBytes);
                if (!takeOrCreateDefaultBuffer(
                        dev, bf::Slot::SkinnedCurr, reqCurrBytes, plannedSkinnedCurrCap, kSkinnedFlags, newSkinnedCurrVb, cpuProbe))
                {
                    return false;
                }
                plannedSkinnedCurrVb = newSkinnedCurrVb;
            }
            else if (allowSkinnedShrink && oldSkinnedCurrVb && oldSkinnedCurrCap > targetShrinkCurrCap && targetShrinkCurrCap >= reqCurrBytes)
            {
                U64 shrunkCap = 0u;
                newSkinnedCurrVb = takeShrinkBuffer(dev, bf::Slot::SkinnedCurr, reqCurrBytes, targetShrinkCurrCap,
                                                    oldSkinnedCurrCap, kSkinnedFlags, shrunkCap);
                if (newSkinnedCurrVb)
                {
                    plannedSkinnedCurrVb = newSkinnedCurrVb;
                    plannedSkinnedCurrCap = shrunkCap;
                    isRiggedGpuShrink = true;
                    riggedGpuShrinkBytesPlanned += (oldSkinnedCurrCap - shrunkCap);
                }
                riggedShrinkWaits = riggedShrinkWaits || !newSkinnedCurrVb;
            }
            else
            {
                requestSuccessor(dev, bf::Slot::SkinnedCurr, reqCurrBytes, plannedSkinnedCurrCap, maxCurrBytes,
                                 minCurrCap, crowdHeadroomActive, kSkinnedFlags);
            }
            }
            if (!handledPrevByReserved)
            {
            if (!plannedSkinnedPrevPos || plannedSkinnedPrevCap < reqPrevBytes)
            {
                plannedSkinnedPrevCap = clampArenaBufferBytes(
                    computeRestrainedDefaultCap(reqPrevBytes, minPrevCap, crowdHeadroomActive), maxPrevBytes, reqPrevBytes);
                if (!takeOrCreateDefaultBuffer(
                        dev, bf::Slot::SkinnedPrev, reqPrevBytes, plannedSkinnedPrevCap, kSkinnedFlags, newSkinnedPrevPos, cpuProbe))
                {
                    return false;
                }
                plannedSkinnedPrevPos = newSkinnedPrevPos;
            }
            else if (allowSkinnedShrink && oldSkinnedPrevPos && oldSkinnedPrevCap > targetShrinkPrevCap && targetShrinkPrevCap >= reqPrevBytes)
            {
                U64 shrunkCap = 0u;
                newSkinnedPrevPos = takeShrinkBuffer(dev, bf::Slot::SkinnedPrev, reqPrevBytes, targetShrinkPrevCap,
                                                     oldSkinnedPrevCap, kSkinnedFlags, shrunkCap);
                if (newSkinnedPrevPos)
                {
                    plannedSkinnedPrevPos = newSkinnedPrevPos;
                    plannedSkinnedPrevCap = shrunkCap;
                    isRiggedGpuShrink = true;
                    riggedGpuShrinkBytesPlanned += (oldSkinnedPrevCap - shrunkCap);
                }
                riggedShrinkWaits = riggedShrinkWaits || !newSkinnedPrevPos;
            }
            else
            {
                requestSuccessor(dev, bf::Slot::SkinnedPrev, reqPrevBytes, plannedSkinnedPrevCap, maxPrevBytes,
                                 minPrevCap, crowdHeadroomActive, kSkinnedFlags);
            }
            }
            if (isRiggedGpuShrink)
            {
                sRiggedArenaLowUtilFrames = 0u;
            }

            skinnedVbv.BufferLocation = plannedSkinnedCurrVb->GetGPUVirtualAddress();
            skinnedVbv.SizeInBytes = static_cast<UINT>(reqCurrBytes);
            skinnedVbv.StrideInBytes = sizeof(D3D12NativeSceneVertex);
            activeSkinnedArena = true;

            scratch.subSkinJobs.clear();
            U64 sumDispatchedVerts = 0u;
            if (jobCount > 0u)
            {
                scratch.subSkinJobs.reserve(static_cast<std::size_t>(jobCount) * 4u);
                constexpr U32 kMaxD3D12SubJobs = 16u * 65535u;
                for (const auto& j : scratch.skinJobs)
                {
                    if (j.vertexCount == 0u) continue;
                    for (U32 off = 0u; off < j.vertexCount; off += 256u)
                    {
                        if (scratch.subSkinJobs.size() >= kMaxD3D12SubJobs) break;
                        GpuSkinJob32 sub = j;
                        sub.bindBaseVert = j.bindBaseVert + off;
                        sub.outSkinnedBaseVert = j.outSkinnedBaseVert + off;
                        sub.vertexCount = std::min<U32>(j.vertexCount - off, 256u);
                        scratch.subSkinJobs.push_back(sub);
                        sumDispatchedVerts += sub.vertexCount;
                    }
                    if (scratch.subSkinJobs.size() >= kMaxD3D12SubJobs) break;
                }
            }
            subJobCount = static_cast<U32>(scratch.subSkinJobs.size());
            dispatchedSkinVerts = static_cast<U32>(std::min<U64>(sumDispatchedVerts, 0xFFFFFFFFull));

            if (subJobCount > 0u &&
                currPaletteFloat4Count > 0u &&
                ng.skinCsRootSig &&
                ng.skinCsPso &&
                st.directPresentSrvHeap != nullptr &&
                st.directPresentSrvDescriptorSize != 0u)
            {
                subJobsPerRow = std::clamp<U32>(subJobCount, 1u, 16u);
                dispatchGroupsX = subJobsPerRow * 4u;
                dispatchGroupsY = (subJobCount + subJobsPerRow - 1u) / subJobsPerRow;

                hasPrevPalette = (prevPaletteFloat4Count > 0u);
                const U64 jobsBytes64 = static_cast<U64>(subJobCount) * sizeof(GpuSkinJob32);
                const U64 currPalBytes64 = static_cast<U64>(currPaletteFloat4Count) * 16ull;
                const U64 prevPalBytes64 = hasPrevPalette ? (static_cast<U64>(prevPaletteFloat4Count) * 16ull) : 0ull;
                const U64 currPalOff64 = (jobsBytes64 + 255ull) & ~255ull;
                const U64 prevPalOff64 = hasPrevPalette ? ((currPalOff64 + currPalBytes64 + 255ull) & ~255ull) : currPalOff64;
                const U64 totalFrameUp64 = hasPrevPalette ? (prevPalOff64 + prevPalBytes64) : (currPalOff64 + currPalBytes64);
                if (totalFrameUp64 > 0x7FFFFFFFull) return false;

                jobsByteOffset = 0u;
                currPaletteByteOffset = static_cast<U32>(currPalOff64);
                prevPaletteByteOffset = static_cast<U32>(prevPalOff64);
                const U32 totalFrameUpBytes = static_cast<U32>(totalFrameUp64);
                reqSkinFrameUpBytesForShrink = totalFrameUpBytes;

                if (ng.skinFrameUpload[slot] &&
                    ng.skinFrameUploadCapBytes[slot] >= totalFrameUpBytes &&
                    ng.skinFrameUploadMapped[slot])
                {
                    frameUpload = ng.skinFrameUpload[slot];
                    frameUploadMapped = ng.skinFrameUploadMapped[slot];
                }
                else
                {
                    // Round 144: Pre-size skinFrameUpload[slot] to at least 4 MB in crowds so bone
                    // palette & skin job uploads do not trigger mid-club CreateCommittedResource stalls.
                    constexpr U32 kCrowdMinSkinFrameUploadBytes = 4u * 1024u * 1024u;
                    const U32 growUp = std::max<U32>(
                        computeRestrainedUploadGrowBytes(
                            std::max<U32>(totalFrameUpBytes, 65536u),
                            ng.skinFrameUploadCapBytes[slot]),
                        crowdHeadroomActive ? kCrowdMinSkinFrameUploadBytes : 0u);
                    if (!ensureDirectNativeUploadBuffer(
                            dev, growUp, newFrameUpload, newFrameUploadCap, &newFrameUploadMapped, false, cpuProbe))
                    {
                        return false;
                    }
                    frameUpload = newFrameUpload;
                    frameUploadMapped = newFrameUploadMapped;
                }
                totalFrameUpBytesRecorded = totalFrameUpBytes;
                oldSkinInputDefault = ng.skinInputDefault;
                oldSkinInputDefaultCap = ng.skinInputDefaultCapBytes;
                plannedSkinInputDefault = oldSkinInputDefault;
                plannedSkinInputDefaultCap = oldSkinInputDefaultCap;
                if (!plannedSkinInputDefault || plannedSkinInputDefaultCap < totalFrameUp64)
                {
                    const U64 minSkinInputCap = crowdHeadroomActive
                        ? (4ull * 1024ull * 1024ull)
                        : 262144ull;
                    plannedSkinInputDefaultCap = computeRestrainedDefaultCap(totalFrameUp64, minSkinInputCap);
                    if (!createDefaultBuffer(
                            dev, plannedSkinInputDefaultCap, D3D12_RESOURCE_FLAG_NONE, newSkinInputDefault, cpuProbe))
                    {
                        return false;
                    }
                    plannedSkinInputDefault = newSkinInputDefault;
                }
                activeSkinDispatch = true;
            }
        }

        // Round 143: Also suppress upload-ring auto-shrink while crowdHeadroomActive is true so
        // riggedDeltaUpload does not shrink back down to 4 MB mid-club only to trigger 37-41 ms
        // synchronous CreateCommittedResource stalls on the next avatar upload burst.
        constexpr U32 kMaxCrowdPinnedUploadRingBytes = 128u * 1024u * 1024u;
        const bool anyUploadRingOversized =
            ng.riggedDeltaUploadCapBytes[slot] > kMaxCrowdPinnedUploadRingBytes ||
            ng.skinFrameUploadCapBytes[slot] > kMaxCrowdPinnedUploadRingBytes;
        const bool suppressUploadRingShrink =
            (factoryVramPressured || crowdHeadroomActive) && !anyUploadRingOversized;
        updateUploadRingAutoShrink(
            dev, slot, reqDeltaUpBytesForShrink, ng.riggedDeltaUpload, ng.riggedDeltaUploadCapBytes,
            ng.riggedDeltaUploadLowDemandFrames, newDeltaUpload, newDeltaUploadCap,
            newDeltaUploadMapped, deltaUpload, deltaUploadMapped, suppressUploadRingShrink);
        updateUploadRingAutoShrink(
            dev, slot, reqSkinFrameUpBytesForShrink, ng.skinFrameUpload, ng.skinFrameUploadCapBytes,
            ng.skinFrameUploadLowDemandFrames, newFrameUpload, newFrameUploadCap,
            newFrameUploadMapped, frameUpload, frameUploadMapped, suppressUploadRingShrink);

        if (anyReservedTilesMapped &&
            ng.sceneComputeQueue != nullptr &&
            st.directPresentQueue != nullptr)
        {
            // R123 (Granskning 3.5): Use a dedicated fence for UpdateTileMappings -> compute queue
            // synchronization so st.directPresentFenceValue is NEVER incremented mid-frame before
            // ExecuteCommandLists (which otherwise caused mid-frame directPresentFenceValue + 1
            // retirements to match this pre-submit signal and risk GPU use-after-free).
            if (!ng.reservedTileMapSyncFence && dev != nullptr)
            {
                if (FAILED(dev->CreateFence(
                        0u, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence),
                        reinterpret_cast<void**>(&ng.reservedTileMapSyncFence))))
                {
                    ng.reservedTileMapSyncFence = nullptr;
                }
                else if (ng.reservedTileMapSyncFence)
                {
                    (void)ng.reservedTileMapSyncFence->SetName(L"Firedodo_ReservedTileMapSyncFence");
                    ng.reservedTileMapSyncFenceValue = 0u;
                }
            }
            if (ng.reservedTileMapSyncFence != nullptr &&
                ng.reservedTileMapSyncFenceValue < UINT64_MAX - 2u)
            {
                const U64 tileMapFence = ++ng.reservedTileMapSyncFenceValue;
                if (SUCCEEDED(st.directPresentQueue->Signal(ng.reservedTileMapSyncFence, tileMapFence)))
                {
                    (void)ng.sceneComputeQueue->Wait(ng.reservedTileMapSyncFence, tileMapFence);
                }
            }
            else if (st.directPresentFence != nullptr &&
                     !st.directPresentSubmissionUnfenced &&
                     st.directPresentFenceValue < UINT64_MAX - 2u)
            {
                const U64 tileMapFence = ++st.directPresentFenceValue;
                if (SUCCEEDED(st.directPresentQueue->Signal(st.directPresentFence, tileMapFence)))
                {
                    (void)ng.sceneComputeQueue->Wait(st.directPresentFence, tileMapFence);
                }
            }
        }

        // Round 38: an explicit shrink request whose smaller buffers the worker has not made yet
        // stays posted, so the shrink runs once they are ready (if it is still wanted then).
        if (riggedShrinkWaits && explicitRiggedShrinkReq)
        {
            firedodoRequestRiggedArenaGpuShrink(shrinkHintBindVerts, shrinkHintIndices, shrinkHintSkinnedVerts);
        }
        return true;
    }


    void DirectNativeGpuSkinningBatch::record(
        FiredodoD3D12NativeCutoverState& st,
        ID3D12GraphicsCommandList* cmdList,
        D3D12FramePerfStats& perf,
        ID3D12GraphicsCommandList* asyncComputeCmdList) noexcept
    {
        recordedSkinOnAsyncCompute = false;
        needsDirectPostComputeSkinBarriers = false;
        if (!activeArenaUpload) return;
        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();
        auto& scratch = gpuSkinStagingScratch();

        const bool useCompactBindVb = firedodo_d3d12_compact_rigged_vb::compactRiggedBindVbEnabled();
        const U64 gpuBindStrideBytes = firedodo_d3d12_compact_rigged_vb::activeRiggedBindStrideBytes();
        firedodo_d3d12_compact_rigged_vb::sCompactRiggedVbTelemetry.residentArenaSavedBytes.store(
            useCompactBindVb
                ? (static_cast<U64>(totalBindVerts) * firedodo_d3d12_compact_rigged_vb::kBytesSavedPerVertex)
                : 0ull,
            std::memory_order_relaxed);

        if (vbDeltaBytes > 0u || ibDeltaBytes > 0u || newBindVb || newRiggedIb || reservedBindFirstUse || reservedIbFirstUse)
        {
            D3D12ScopedPixEvent pixBind(cmdList, L"Pass_RiggedBindArenaUpload");
            if (vbDeltaBytes > 0u)
            {
                if (useCompactBindVb)
                {
                    // Round 143 + Club profiling fix: Pack into an L3-cacheable staging super-chunk
                    // (parallelized across FiredodoD3D12MultiCorePool for large >= 32k-vert club bursts)
                    // before contiguous sequential memcpy into Write-Combined UPLOAD heap memory.
                    const std::size_t deltaVerts = std::min<std::size_t>(
                        static_cast<std::size_t>(
                            vbDeltaBytes / firedodo_d3d12_compact_rigged_vb::kCompactRiggedBindStrideBytes),
                        scratch.deltaBindVerts.size());
                    constexpr std::size_t kSuperChunkVerts = 262144u; // ~10 MiB L3-warm staging
                    constexpr std::size_t kParallelThresholdVerts = 32768u;
                    constexpr std::size_t kPackChunkVerts = 8192u;
                    static thread_local std::vector<firedodo_d3d12_compact_rigged_vb::GpuRiggedBindVertex40>
                        sPackStageChunk;
                    const std::size_t needStage = std::min<std::size_t>(deltaVerts, kSuperChunkVerts);
                    if (sPackStageChunk.size() < needStage)
                    {
                        sPackStageChunk.resize(needStage);
                    }
                    auto* dstBytes = static_cast<U8*>(deltaUploadMapped);
                    auto& pool = FiredodoD3D12MultiCorePool::instance();
                    const bool allowParallelPack = (pool.workerCount() > 1u);
                    for (std::size_t superOff = 0u; superOff < deltaVerts; superOff += kSuperChunkVerts)
                    {
                        const std::size_t superCount = std::min<std::size_t>(kSuperChunkVerts, deltaVerts - superOff);
                        const auto* srcBase = scratch.deltaBindVerts.data() + superOff;
                        auto* stageBase = sPackStageChunk.data();
                        if (allowParallelPack && superCount >= kParallelThresholdVerts)
                        {
                            const std::size_t sliceCount =
                                (superCount + kPackChunkVerts - 1u) / kPackChunkVerts;
                            pool.parallelFor(sliceCount, [&](std::size_t si) {
                                const std::size_t lo = si * kPackChunkVerts;
                                const std::size_t cnt = std::min<std::size_t>(kPackChunkVerts, superCount - lo);
                                firedodo_d3d12_compact_rigged_vb::packBindVerts64To40(
                                    srcBase + lo,
                                    stageBase + lo,
                                    cnt);
                            });
                        }
                        else
                        {
                            firedodo_d3d12_compact_rigged_vb::packBindVerts64To40(
                                srcBase,
                                stageBase,
                                superCount);
                        }
                        std::memcpy(
                            dstBytes + superOff * firedodo_d3d12_compact_rigged_vb::kCompactRiggedBindStrideBytes,
                            stageBase,
                            superCount * firedodo_d3d12_compact_rigged_vb::kCompactRiggedBindStrideBytes);
                    }
                }
                else
                {
                    std::memcpy(deltaUploadMapped, scratch.deltaBindVerts.data(), static_cast<std::size_t>(vbDeltaBytes));
                }
            }
            if (ibDeltaBytes > 0u)
            {
                std::memcpy(
                    static_cast<U8*>(deltaUploadMapped) + ibUploadOffset,
                    scratch.deltaRiggedIndices.data(),
                    static_cast<std::size_t>(ibDeltaBytes));
            }

            D3D12_RESOURCE_BARRIER toCopy[4] = {};
            U32 bc = 0u;
            auto pushTrans = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES bef, D3D12_RESOURCE_STATES aft) {
                toCopy[bc].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toCopy[bc].Transition.pResource = r;
                toCopy[bc].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toCopy[bc].Transition.StateBefore = bef;
                toCopy[bc].Transition.StateAfter = aft;
                ++bc;
            };
            if (newBindVb) pushTrans(newBindVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            else if (reservedBindFirstUse) pushTrans(plannedBindVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            else if (vbDeltaBytes > 0u) pushTrans(plannedBindVb, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            if (newRiggedIb) pushTrans(newRiggedIb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            else if (reservedIbFirstUse) pushTrans(plannedRiggedIb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            else if (ibDeltaBytes > 0u) pushTrans(plannedRiggedIb, D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_COPY_DEST);
            if (newBindVb && preservedBindVerts > 0u) pushTrans(oldBindVb, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
            if (newRiggedIb && preservedRiggedIndices > 0u) pushTrans(oldRiggedIb, D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_COPY_SOURCE);
            if (bc > 0u)
            {
                cmdList->ResourceBarrier(bc, toCopy);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += bc;
            }

            if (newBindVb && preservedBindVerts > 0u) cmdList->CopyBufferRegion(newBindVb, 0u, oldBindVb, 0u, vbOffset);
            if (newRiggedIb && preservedRiggedIndices > 0u) cmdList->CopyBufferRegion(newRiggedIb, 0u, oldRiggedIb, 0u, ibOffset);

            bc = 0u;
            if (newBindVb && preservedBindVerts > 0u && hasExplicitVertSpans && vertSpanOverlapsPreserved)
            {
                pushTrans(newBindVb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            }
            if (newRiggedIb && preservedRiggedIndices > 0u && hasExplicitIdxSpans && idxSpanOverlapsPreserved)
            {
                pushTrans(newRiggedIb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER);
            }
            if (bc > 0u)
            {
                cmdList->ResourceBarrier(bc, toCopy);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += bc;
                bc = 0u;
                if (newBindVb && preservedBindVerts > 0u && hasExplicitVertSpans && vertSpanOverlapsPreserved)
                {
                    pushTrans(newBindVb, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
                }
                if (newRiggedIb && preservedRiggedIndices > 0u && hasExplicitIdxSpans && idxSpanOverlapsPreserved)
                {
                    pushTrans(newRiggedIb, D3D12_RESOURCE_STATE_INDEX_BUFFER, D3D12_RESOURCE_STATE_COPY_DEST);
                }
                cmdList->ResourceBarrier(bc, toCopy);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += bc;
            }

            if (vbDeltaBytes > 0u)
            {
                if (hasExplicitVertSpans)
                {
                    for (const auto& sp : scratch.coalescedVertSpans)
                    {
                        cmdList->CopyBufferRegion(
                            plannedBindVb,
                            static_cast<U64>(sp.dstBaseOffset) * gpuBindStrideBytes,
                            deltaUpload,
                            static_cast<U64>(sp.srcDeltaOffset) * gpuBindStrideBytes,
                            static_cast<U64>(sp.elementCount) * gpuBindStrideBytes);
                    }
                }
                else
                {
                    cmdList->CopyBufferRegion(plannedBindVb, vbOffset, deltaUpload, 0u, vbDeltaBytes);
                }
            }
            if (ibDeltaBytes > 0u)
            {
                if (hasExplicitIdxSpans)
                {
                    for (const auto& sp : scratch.coalescedIdxSpans)
                    {
                        cmdList->CopyBufferRegion(
                            plannedRiggedIb,
                            static_cast<U64>(sp.dstBaseOffset) * sizeof(U32),
                            deltaUpload,
                            ibUploadOffset + static_cast<U64>(sp.srcDeltaOffset) * sizeof(U32),
                            static_cast<U64>(sp.elementCount) * sizeof(U32));
                    }
                }
                else
                {
                    cmdList->CopyBufferRegion(plannedRiggedIb, ibOffset, deltaUpload, ibUploadOffset, ibDeltaBytes);
                }
            }

            bc = 0u;
            if (newBindVb || vbDeltaBytes > 0u || reservedBindFirstUse) pushTrans(plannedBindVb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            if (newRiggedIb || ibDeltaBytes > 0u || reservedIbFirstUse) pushTrans(plannedRiggedIb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_INDEX_BUFFER);
            if (bc > 0u)
            {
                cmdList->ResourceBarrier(bc, toCopy);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += bc;
            }
            perf.staticArenaBytesUploaded += vbDeltaBytes + ibDeltaBytes;
            perf.riggedArenaBytesUploaded += vbDeltaBytes + ibDeltaBytes;
        }

        if (!activeSkinnedArena) return;

        constexpr D3D12_RESOURCE_STATES kSkinnedCurrReady =
            D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        D3D12_RESOURCE_STATES currSkinnedState =
            (newSkinnedCurrVb || ng.skinnedCurrInCommon) ? D3D12_RESOURCE_STATE_COMMON : kSkinnedCurrReady;
        D3D12_RESOURCE_STATES prevSkinnedState =
            (newSkinnedPrevPos || ng.skinnedPrevInCommon)
                ? D3D12_RESOURCE_STATE_COMMON
                : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        const U64 copyCurrResidentBytes = (newSkinnedCurrVb && oldSkinnedCurrVb && oldResidentSkinnedVerts > 0u)
            ? (static_cast<U64>(oldResidentSkinnedVerts) * sizeof(D3D12NativeSceneVertex))
            : 0ull;
        const U64 copyPrevResidentBytes = (newSkinnedPrevPos && oldSkinnedPrevPos && oldResidentSkinnedVerts > 0u)
            ? (static_cast<U64>(oldResidentSkinnedVerts) * (sizeof(float) * 4u))
            : 0ull;

        if (copyCurrResidentBytes > 0u || copyPrevResidentBytes > 0u)
        {
            D3D12ScopedPixEvent pixSkinPreserve(cmdList, L"Pass_SkinnedOutputArenaPreserveCopy");
            D3D12_RESOURCE_BARRIER presBarriers[4] = {};
            U32 pbc = 0u;
            auto pushPresTrans = [&](ID3D12Resource* r, D3D12_RESOURCE_STATES bef, D3D12_RESOURCE_STATES aft) {
                presBarriers[pbc].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                presBarriers[pbc].Transition.pResource = r;
                presBarriers[pbc].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                presBarriers[pbc].Transition.StateBefore = bef;
                presBarriers[pbc].Transition.StateAfter = aft;
                ++pbc;
            };
            if (copyCurrResidentBytes > 0u)
            {
                pushPresTrans(
                    oldSkinnedCurrVb,
                    ng.skinnedCurrInCommon ? D3D12_RESOURCE_STATE_COMMON : kSkinnedCurrReady,
                    D3D12_RESOURCE_STATE_COPY_SOURCE);
                pushPresTrans(newSkinnedCurrVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            }
            if (copyPrevResidentBytes > 0u)
            {
                pushPresTrans(
                    oldSkinnedPrevPos,
                    ng.skinnedPrevInCommon ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_COPY_SOURCE);
                pushPresTrans(newSkinnedPrevPos, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
            }
            if (pbc > 0u)
            {
                cmdList->ResourceBarrier(pbc, presBarriers);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += pbc;
            }
            if (copyCurrResidentBytes > 0u)
            {
                cmdList->CopyBufferRegion(newSkinnedCurrVb, 0u, oldSkinnedCurrVb, 0u, copyCurrResidentBytes);
                currSkinnedState = D3D12_RESOURCE_STATE_COPY_DEST;
            }
            if (copyPrevResidentBytes > 0u)
            {
                cmdList->CopyBufferRegion(newSkinnedPrevPos, 0u, oldSkinnedPrevPos, 0u, copyPrevResidentBytes);
                prevSkinnedState = D3D12_RESOURCE_STATE_COPY_DEST;
            }
        }

        if (!activeSkinDispatch)
        {
            D3D12_RESOURCE_BARRIER toReady[2] = {};
            U32 rbc = 0u;
            if (currSkinnedState != kSkinnedCurrReady)
            {
                toReady[rbc].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toReady[rbc].Transition.pResource = plannedSkinnedCurrVb;
                toReady[rbc].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toReady[rbc].Transition.StateBefore = currSkinnedState;
                toReady[rbc].Transition.StateAfter = kSkinnedCurrReady;
                ++rbc;
            }
            if (prevSkinnedState != D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)
            {
                toReady[rbc].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toReady[rbc].Transition.pResource = plannedSkinnedPrevPos;
                toReady[rbc].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toReady[rbc].Transition.StateBefore = prevSkinnedState;
                toReady[rbc].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                ++rbc;
            }
            if (rbc > 0u)
            {
                cmdList->ResourceBarrier(rbc, toReady);
                ++perf.resourceBarrierCalls;
                perf.resourceTransitionsCount += rbc;
            }
            return;
        }

        const bool runSkinOnComputeQueue =
            asyncComputeCmdList != nullptr &&
            vbDeltaBytes == 0u &&
            !newBindVb &&
            !reservedBindFirstUse &&
            copyCurrResidentBytes == 0u &&
            copyPrevResidentBytes == 0u &&
            currSkinnedState == D3D12_RESOURCE_STATE_COMMON &&
            prevSkinnedState == D3D12_RESOURCE_STATE_COMMON &&
            (totalFrameUpBytesRecorded == 0u ||
             plannedSkinInputDefault == nullptr ||
             newSkinInputDefault != nullptr ||
             !ng.skinInputDefaultInSrvState);
        ID3D12GraphicsCommandList* const skinCmd = runSkinOnComputeQueue ? asyncComputeCmdList : cmdList;

        D3D12ScopedPixEvent pixSkin(skinCmd, L"Pass_GpuComputeAvatarSkinning");
        auto* dstUp = static_cast<U8*>(frameUploadMapped);
        std::memcpy(
            dstUp + jobsByteOffset,
            scratch.subSkinJobs.data(),
            static_cast<std::size_t>(subJobCount) * sizeof(GpuSkinJob32));
        std::memcpy(
            dstUp + currPaletteByteOffset,
            scratch.currPaletteFloat4.data(),
            static_cast<std::size_t>(currPaletteFloat4Count) * 16u);
        if (hasPrevPalette)
        {
            std::memcpy(
                dstUp + prevPaletteByteOffset,
                scratch.prevPaletteFloat4.data(),
                static_cast<std::size_t>(prevPaletteFloat4Count) * 16u);
        }

        const bool useDefaultSkinInput =
            (plannedSkinInputDefault != nullptr && totalFrameUpBytesRecorded > 0u);
        if (useDefaultSkinInput)
        {
            if (runSkinOnComputeQueue)
            {
                D3D12_RESOURCE_BARRIER toCopyDst = {};
                toCopyDst.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toCopyDst.Transition.pResource = plannedSkinInputDefault;
                toCopyDst.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toCopyDst.Transition.StateBefore = (!newSkinInputDefault && ng.skinInputDefaultInSrvState)
                    ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                    : D3D12_RESOURCE_STATE_COMMON;
                toCopyDst.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                skinCmd->ResourceBarrier(1u, &toCopyDst);
                ++perf.resourceBarrierCalls;
                ++perf.resourceTransitionsCount;
            }
            else if (!newSkinInputDefault && ng.skinInputDefaultInSrvState)
            {
                D3D12_RESOURCE_BARRIER toCopyDst = {};
                toCopyDst.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                toCopyDst.Transition.pResource = plannedSkinInputDefault;
                toCopyDst.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                toCopyDst.Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                toCopyDst.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
                skinCmd->ResourceBarrier(1u, &toCopyDst);
                ++perf.resourceBarrierCalls;
                ++perf.resourceTransitionsCount;
            }
            skinCmd->CopyBufferRegion(
                plannedSkinInputDefault, 0u, frameUpload, 0u, totalFrameUpBytesRecorded);
            ng.diagLastSkinDefaultCopyBytes.store(
                totalFrameUpBytesRecorded, std::memory_order_relaxed);
        }
        else
        {
            ng.diagLastSkinDefaultCopyBytes.store(0u, std::memory_order_relaxed);
        }
        ID3D12Resource* const skinInputRes = useDefaultSkinInput ? plannedSkinInputDefault : frameUpload;

        // Write per-slot SRV [0..2] (t1..t3) + UAV [3..4] (u0..u1) in unified kUnifiedSkinHiZBase sub-range
        {
            const U64 bindByteSpan = std::min<U64>(
                static_cast<U64>(totalBindVerts) * gpuBindStrideBytes,
                plannedBindCap);
            D3D12_SHADER_RESOURCE_VIEW_DESC bindSrv = {};
            bindSrv.Format = DXGI_FORMAT_R32_TYPELESS;
            bindSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            bindSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            bindSrv.Buffer.FirstElement = 0u;
            bindSrv.Buffer.NumElements = static_cast<UINT>(bindByteSpan / 4u);
            bindSrv.Buffer.StructureByteStride = 0u;
            bindSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
            dev->CreateShaderResourceView(plannedBindVb, &bindSrv, nextGenSvCpuHandle(ng, slot, 0u));

            D3D12_SHADER_RESOURCE_VIEW_DESC currPalSrv = {};
            currPalSrv.Format = DXGI_FORMAT_UNKNOWN;
            currPalSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            currPalSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            currPalSrv.Buffer.FirstElement = currPaletteByteOffset / 16u;
            currPalSrv.Buffer.NumElements = currPaletteFloat4Count;
            currPalSrv.Buffer.StructureByteStride = 16u;
            dev->CreateShaderResourceView(skinInputRes, &currPalSrv, nextGenSvCpuHandle(ng, slot, 1u));

            D3D12_SHADER_RESOURCE_VIEW_DESC prevPalSrv = currPalSrv;
            if (hasPrevPalette)
            {
                prevPalSrv.Buffer.FirstElement = prevPaletteByteOffset / 16u;
                prevPalSrv.Buffer.NumElements = prevPaletteFloat4Count;
            }
            dev->CreateShaderResourceView(skinInputRes, &prevPalSrv, nextGenSvCpuHandle(ng, slot, 2u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC currUav = {};
            currUav.Format = DXGI_FORMAT_R32_TYPELESS;
            currUav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            currUav.Buffer.FirstElement = 0u;
            currUav.Buffer.NumElements = static_cast<UINT>(plannedSkinnedCurrCap / 4u);
            currUav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            dev->CreateUnorderedAccessView(
                plannedSkinnedCurrVb, nullptr, &currUav, nextGenSvCpuHandle(ng, slot, 3u));

            D3D12_UNORDERED_ACCESS_VIEW_DESC prevUav = {};
            prevUav.Format = DXGI_FORMAT_UNKNOWN;
            prevUav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            prevUav.Buffer.FirstElement = 0u;
            prevUav.Buffer.NumElements = static_cast<UINT>(plannedSkinnedPrevCap / 16u);
            prevUav.Buffer.StructureByteStride = 16u;
            dev->CreateUnorderedAccessView(
                plannedSkinnedPrevPos, nullptr, &prevUav, nextGenSvCpuHandle(ng, slot, 4u));
        }

        D3D12_RESOURCE_BARRIER toUav[3] = {};
        toUav[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toUav[0].Transition.pResource = plannedSkinnedCurrVb;
        toUav[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toUav[0].Transition.StateBefore = currSkinnedState;
        toUav[0].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        toUav[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        toUav[1].Transition.pResource = plannedSkinnedPrevPos;
        toUav[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        toUav[1].Transition.StateBefore = prevSkinnedState;
        toUav[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        UINT preDispatchBarrierCount = 2u;
        if (useDefaultSkinInput)
        {
            toUav[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toUav[2].Transition.pResource = plannedSkinInputDefault;
            toUav[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toUav[2].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
            toUav[2].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            preDispatchBarrierCount = 3u;
        }
        skinCmd->ResourceBarrier(preDispatchBarrierCount, toUav);
        ++perf.resourceBarrierCalls;
        perf.resourceTransitionsCount += preDispatchBarrierCount;

        skinCmd->SetComputeRootSignature(ng.skinCsRootSig);
        skinCmd->SetPipelineState(ng.skinCsPso);
        const U32 skinConsts[4] = {
            subJobCount,
            subJobsPerRow,
            totalSkinnedOutVerts,
            (hasPrevPalette ? 0u : 2u) | 4u |
                (useCompactBindVb ? firedodo_d3d12_compact_rigged_vb::kSkinCsFlagCompactBind40B : 0u)};
        skinCmd->SetComputeRoot32BitConstants(0u, 4u, skinConsts, 0u);
        skinCmd->SetComputeRootShaderResourceView(
            1u, skinInputRes->GetGPUVirtualAddress() + jobsByteOffset);
        skinCmd->SetComputeRootDescriptorTable(2u, nextGenSvGpuHandle(ng, slot, 0u));
        skinCmd->SetComputeRootDescriptorTable(3u, nextGenSvGpuHandle(ng, slot, 3u));

        const bool recordGfxSkinTs =
            !runSkinOnComputeQueue && st.directPresentTimestampQueryHeap != nullptr;
        const U32 gfxSkinTsBase =
            slot * FiredodoD3D12NativeCutoverState::kDirectPresentTimestampSlotsPerFrame;
        if (recordGfxSkinTs)
        {
            skinCmd->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                gfxSkinTsBase + 16u);
        }
        skinCmd->Dispatch(dispatchGroupsX, dispatchGroupsY, 1u);
        if (recordGfxSkinTs)
        {
            skinCmd->EndQuery(
                st.directPresentTimestampQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                gfxSkinTsBase + 17u);
            noteDirectNativeTimestampMask(st, slot, (1u << 16u) | (1u << 17u));
        }
        ++perf.psoSwitchCount;
        perf.rootDescTableCalls += 2u;
        perf.gpuSkinSubJobsDispatched = subJobCount;
        if (perf.gpuSkinVertsDispatched == 0u)
        {
            perf.gpuSkinVertsDispatched = dispatchedSkinVerts;
        }

        if (runSkinOnComputeQueue)
        {
            // COMPUTE queue decays buffers to COMMON: emit strictly compute-legal COMMON exit barriers.
            D3D12_RESOURCE_BARRIER fromUav[3] = {};
            fromUav[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            fromUav[0].Transition.pResource = plannedSkinnedCurrVb;
            fromUav[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            fromUav[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            fromUav[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;

            fromUav[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            fromUav[1].Transition.pResource = plannedSkinnedPrevPos;
            fromUav[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            fromUav[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            fromUav[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;

            UINT postCnt = 2u;
            if (useDefaultSkinInput)
            {
                fromUav[2].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                fromUav[2].Transition.pResource = plannedSkinInputDefault;
                fromUav[2].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                fromUav[2].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                fromUav[2].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
                postCnt = 3u;
            }
            skinCmd->ResourceBarrier(postCnt, fromUav);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += postCnt;
            recordedSkinOnAsyncCompute = true;
            needsDirectPostComputeSkinBarriers = true;
        }
        else
        {
            // Single batched barrier transitioning both skinned output buffers out of UAV
            D3D12_RESOURCE_BARRIER fromUav[2] = {};
            fromUav[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            fromUav[0].Transition.pResource = plannedSkinnedCurrVb;
            fromUav[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            fromUav[0].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            fromUav[0].Transition.StateAfter = kSkinnedCurrReady;

            fromUav[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            fromUav[1].Transition.pResource = plannedSkinnedPrevPos;
            fromUav[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            fromUav[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            fromUav[1].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
            cmdList->ResourceBarrier(2u, fromUav);
            ++perf.resourceBarrierCalls;
            perf.resourceTransitionsCount += 2u;
        }
    }


    void DirectNativeGpuSkinningBatch::commitAfterExecute(FiredodoD3D12NativeCutoverState& st, U64 retireFence) noexcept
    {
        if (activeArenaUpload || (deltaBindVertCount == 0u && deltaRiggedIndexCount == 0u))
        {
            swappedStagedDeltas = false;
        }
        auto& ng = nextGenState();
        auto& scratch = gpuSkinStagingScratch();
        U64 retiredCnt = 0u;
        auto retireOld = [&](ID3D12Resource* oldRes, U64 oldCap) noexcept {
            if (!oldRes) return;
            try
            {
                st.deferredReleaseQueue.push_back({oldRes, retireFence, oldCap});
                ++retiredCnt;
            }
            catch (...)
            {
                oldRes->Release();
            }
        };
        // Round 39: the DEFAULT-heap arena buffers become buffer factory spares instead.
        auto retireOldArena = [&](ID3D12Resource* oldRes, U64 oldCap) noexcept {
            if (!oldRes) return;
            try
            {
                st.deferredReleaseQueue.push_back(arenaBufferRetireEntry(oldRes, retireFence, oldCap));
                ++retiredCnt;
            }
            catch (...)
            {
                oldRes->Release();
            }
        };
        auto publishRiggedCapTelemetry = [&]() noexcept {
            if (retiredCnt > 0u)
            {
                sFas19Telemetry.deferredFenceRetirementsQueuedTotal.fetch_add(retiredCnt, std::memory_order_relaxed);
            }
            if (isRiggedGpuShrink && riggedGpuShrinkBytesPlanned > 0u)
            {
                sFas19Telemetry.riggedArenaGpuShrinksTotal.fetch_add(1u, std::memory_order_relaxed);
                sFas19Telemetry.riggedArenaGpuBytesFreedTotal.fetch_add(
                    riggedGpuShrinkBytesPlanned, std::memory_order_relaxed);
            }
            sFas19Telemetry.riggedArenaGpuCapBytesLastFrame.store(
                ng.riggedBindVertexCapBytes + ng.riggedIndexCapBytes +
                    ng.skinnedCurrVertexCapBytes + ng.skinnedPrevPosCapBytes,
                std::memory_order_relaxed);
        };

        auto deferReleaseHeap = [&](ID3D12Heap* heap, U64 heapBytes) noexcept {
            if (!heap) return;
            try
            {
                st.deferredReleaseQueue.push_back({heap, retireFence, heapBytes});
                ++retiredCnt;
            }
            catch (...)
            {
                heap->Release();
            }
        };
        if (idleEmptyRiggedShrink)
        {
            U64 trimmedBytes = 0u;
            if (ng.reservedRiggedBindVb.active())
            {
                trimmedBytes += ng.reservedRiggedBindVb.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseHeap);
                ng.riggedBindVertexCapBytes = ng.reservedRiggedBindVb.committedBytes();
            }
            else if (ng.riggedBindVertexDefault)
            {
                retireOldArena(ng.riggedBindVertexDefault, ng.riggedBindVertexCapBytes);
                ng.riggedBindVertexDefault = nullptr;
                ng.riggedBindVertexCapBytes = 0u;
            }
            if (ng.reservedRiggedIb.active())
            {
                trimmedBytes += ng.reservedRiggedIb.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseHeap);
                ng.riggedIndexCapBytes = ng.reservedRiggedIb.committedBytes();
            }
            else if (ng.riggedIndexDefault)
            {
                retireOldArena(ng.riggedIndexDefault, ng.riggedIndexCapBytes);
                ng.riggedIndexDefault = nullptr;
                ng.riggedIndexCapBytes = 0u;
            }
            if (ng.reservedSkinnedCurrVb.active())
            {
                trimmedBytes += ng.reservedSkinnedCurrVb.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseHeap);
                ng.skinnedCurrVertexCapBytes = ng.reservedSkinnedCurrVb.committedBytes();
            }
            else if (ng.skinnedCurrVertexDefault)
            {
                retireOldArena(ng.skinnedCurrVertexDefault, ng.skinnedCurrVertexCapBytes);
                ng.skinnedCurrVertexDefault = nullptr;
                ng.skinnedCurrVertexCapBytes = 0u;
            }
            if (ng.reservedSkinnedPrevPos.active())
            {
                trimmedBytes += ng.reservedSkinnedPrevPos.trimTailHeaps(st.directPresentQueue, 0u, deferReleaseHeap);
                ng.skinnedPrevPosCapBytes = ng.reservedSkinnedPrevPos.committedBytes();
            }
            else if (ng.skinnedPrevPosDefault)
            {
                retireOldArena(ng.skinnedPrevPosDefault, ng.skinnedPrevPosCapBytes);
                ng.skinnedPrevPosDefault = nullptr;
                ng.skinnedPrevPosCapBytes = 0u;
            }
            if (trimmedBytes > 0u)
            {
                riggedGpuShrinkBytesPlanned = trimmedBytes;
            }
            ng.gpuUploadedBindVerts = 0u;
            ng.gpuUploadedRiggedIndices = 0u;
            ng.gpuResidentSkinnedVerts = 0u;
            std::vector<GpuRiggedBindVertex64>().swap(scratch.deltaBindVerts);
            std::vector<std::uint32_t>().swap(scratch.deltaRiggedIndices);
            std::vector<FiredodoRiggedBindCopySpan>().swap(scratch.bindVertSpans);
            std::vector<FiredodoRiggedBindCopySpan>().swap(scratch.riggedIdxSpans);
            {
                std::lock_guard<std::mutex> plock(ng.packetMutex);
                if (ng.stagedDeltaBindVerts.empty())
                {
                    std::vector<GpuRiggedBindVertex64>().swap(ng.stagedDeltaBindVerts);
                }
                if (ng.stagedDeltaRiggedIndices.empty())
                {
                    std::vector<std::uint32_t>().swap(ng.stagedDeltaRiggedIndices);
                }
            }
        }

        if (newDeltaUpload)
        {
            if (ng.riggedDeltaUpload[slot])
            {
                if (ng.riggedDeltaUploadMapped[slot])
                {
                    const D3D12_RANGE emptyWritten = {0u, 0u};
                    ng.riggedDeltaUpload[slot]->Unmap(0u, &emptyWritten);
                }
                retireOld(ng.riggedDeltaUpload[slot], ng.riggedDeltaUploadCapBytes[slot]);
            }
            ng.riggedDeltaUpload[slot] = newDeltaUpload;
            ng.riggedDeltaUploadCapBytes[slot] = newDeltaUploadCap;
            ng.riggedDeltaUploadMapped[slot] = newDeltaUploadMapped;
            newDeltaUpload = nullptr;
            newDeltaUploadMapped = nullptr;
        }
        if (newFrameUpload)
        {
            if (ng.skinFrameUpload[slot])
            {
                if (ng.skinFrameUploadMapped[slot])
                {
                    const D3D12_RANGE emptyWritten = {0u, 0u};
                    ng.skinFrameUpload[slot]->Unmap(0u, &emptyWritten);
                }
                retireOld(ng.skinFrameUpload[slot], ng.skinFrameUploadCapBytes[slot]);
            }
            ng.skinFrameUpload[slot] = newFrameUpload;
            ng.skinFrameUploadCapBytes[slot] = newFrameUploadCap;
            ng.skinFrameUploadMapped[slot] = newFrameUploadMapped;
            newFrameUpload = nullptr;
            newFrameUploadMapped = nullptr;
        }

        if (!activeArenaUpload)
        {
            if (generation != 0u && generation != ng.gpuResidentSkinnedGen)
            {
                ng.gpuResidentSkinnedGen = generation;
                ng.gpuResidentSkinnedVerts = 0u;
            }
            ng.lastDispatchedSkinnedVerts = 0u;
            ng.diagLastRawJobCount.store(0u, std::memory_order_relaxed);
            ng.diagLastSubJobCount.store(0u, std::memory_order_relaxed);
            ng.diagLastDispatchGroupsX.store(0u, std::memory_order_relaxed);
            ng.diagLastDispatchGroupsY.store(0u, std::memory_order_relaxed);
            ng.diagLastDispatchedSkinVerts.store(0u, std::memory_order_relaxed);
            ng.diagLastResidentSkinnedVerts.store(0u, std::memory_order_relaxed);
            ng.diagSkinnedCurrCapBytes.store(ng.skinnedCurrVertexCapBytes, std::memory_order_relaxed);
            ng.diagRiggedBindCapBytes.store(ng.riggedBindVertexCapBytes, std::memory_order_relaxed);
            publishRiggedCapTelemetry();
            return;
        }

        if (reservedBindFirstUse)
        {
            ng.reservedBindVbInCommon = false;
            reservedBindFirstUse = false;
        }
        if (reservedIbFirstUse)
        {
            ng.reservedRiggedIbInCommon = false;
            reservedIbFirstUse = false;
        }
        if (reservedBindTrimTargetBytes > 0u && ng.reservedRiggedBindVb.active())
        {
            riggedGpuShrinkBytesPlanned += ng.reservedRiggedBindVb.trimTailHeaps(
                st.directPresentQueue, reservedBindTrimTargetBytes, deferReleaseHeap);
            ng.riggedBindVertexCapBytes = ng.reservedRiggedBindVb.committedBytes();
            reservedBindTrimTargetBytes = 0u;
        }
        if (reservedIbTrimTargetBytes > 0u && ng.reservedRiggedIb.active())
        {
            riggedGpuShrinkBytesPlanned += ng.reservedRiggedIb.trimTailHeaps(
                st.directPresentQueue, reservedIbTrimTargetBytes, deferReleaseHeap);
            ng.riggedIndexCapBytes = ng.reservedRiggedIb.committedBytes();
            reservedIbTrimTargetBytes = 0u;
        }
        if (reservedCurrTrimTargetBytes > 0u && ng.reservedSkinnedCurrVb.active())
        {
            riggedGpuShrinkBytesPlanned += ng.reservedSkinnedCurrVb.trimTailHeaps(
                st.directPresentQueue, reservedCurrTrimTargetBytes, deferReleaseHeap);
            ng.skinnedCurrVertexCapBytes = ng.reservedSkinnedCurrVb.committedBytes();
            reservedCurrTrimTargetBytes = 0u;
        }
        if (reservedPrevTrimTargetBytes > 0u && ng.reservedSkinnedPrevPos.active())
        {
            riggedGpuShrinkBytesPlanned += ng.reservedSkinnedPrevPos.trimTailHeaps(
                st.directPresentQueue, reservedPrevTrimTargetBytes, deferReleaseHeap);
            ng.skinnedPrevPosCapBytes = ng.reservedSkinnedPrevPos.committedBytes();
            reservedPrevTrimTargetBytes = 0u;
        }

        if (newBindVb)
        {
            retireOldArena(oldBindVb, oldBindCap);
            ng.riggedBindVertexDefault = newBindVb;
            ng.riggedBindVertexCapBytes = plannedBindCap;
            newBindVb = nullptr;
        }
        if (newRiggedIb)
        {
            retireOldArena(oldRiggedIb, oldRiggedIbCap);
            ng.riggedIndexDefault = newRiggedIb;
            ng.riggedIndexCapBytes = plannedRiggedIbCap;
            newRiggedIb = nullptr;
        }
        if (newSkinnedCurrVb)
        {
            retireOldArena(oldSkinnedCurrVb, oldSkinnedCurrCap);
            ng.skinnedCurrVertexDefault = newSkinnedCurrVb;
            ng.skinnedCurrVertexCapBytes = plannedSkinnedCurrCap;
            newSkinnedCurrVb = nullptr;
        }
        if (newSkinnedPrevPos)
        {
            retireOldArena(oldSkinnedPrevPos, oldSkinnedPrevCap);
            ng.skinnedPrevPosDefault = newSkinnedPrevPos;
            ng.skinnedPrevPosCapBytes = plannedSkinnedPrevCap;
            newSkinnedPrevPos = nullptr;
        }
        if (newSkinInputDefault)
        {
            retireOld(oldSkinInputDefault, oldSkinInputDefaultCap);
            ng.skinInputDefault = newSkinInputDefault;
            ng.skinInputDefaultCapBytes = plannedSkinInputDefaultCap;
            ng.skinInputDefaultInSrvState = false;
            newSkinInputDefault = nullptr;
        }
        if (activeSkinDispatch && plannedSkinInputDefault != nullptr && totalFrameUpBytesRecorded > 0u)
        {
            ng.skinInputDefaultInSrvState = !recordedSkinOnAsyncCompute;
        }

        ng.gpuUploadedRiggedGen = generation;
        ng.gpuUploadedBindVerts = totalBindVerts;
        ng.gpuUploadedRiggedIndices = totalRiggedIndices;
        if (activeSkinnedArena)
        {
            ng.skinnedCurrInCommon = false;
            ng.skinnedPrevInCommon = false;
            if (ng.gpuResidentSkinnedGen != generation)
            {
                ng.gpuResidentSkinnedGen = generation;
                ng.gpuResidentSkinnedVerts = totalSkinnedOutVerts;
            }
            else
            {
                ng.gpuResidentSkinnedVerts = std::max<U32>(oldResidentSkinnedVerts, totalSkinnedOutVerts);
            }
            ng.lastDispatchedSkinnedVerts = totalSkinnedOutVerts;
        }
        else
        {
            if (ng.gpuResidentSkinnedGen != generation)
            {
                ng.gpuResidentSkinnedGen = generation;
                ng.gpuResidentSkinnedVerts = 0u;
            }
            ng.lastDispatchedSkinnedVerts = 0u;
        }

        ng.diagLastRawJobCount.store(jobCount, std::memory_order_relaxed);
        ng.diagLastSubJobCount.store(activeSkinDispatch ? subJobCount : 0u, std::memory_order_relaxed);
        ng.diagLastDispatchGroupsX.store(activeSkinDispatch ? dispatchGroupsX : 0u, std::memory_order_relaxed);
        ng.diagLastDispatchGroupsY.store(activeSkinDispatch ? dispatchGroupsY : 0u, std::memory_order_relaxed);
        ng.diagLastDispatchedSkinVerts.store(activeSkinDispatch ? dispatchedSkinVerts : 0u, std::memory_order_relaxed);
        ng.diagLastResidentSkinnedVerts.store(ng.lastDispatchedSkinnedVerts, std::memory_order_relaxed);
        ng.diagSkinnedCurrCapBytes.store(ng.skinnedCurrVertexCapBytes, std::memory_order_relaxed);
        ng.diagRiggedBindCapBytes.store(ng.riggedBindVertexCapBytes, std::memory_order_relaxed);
        publishRiggedCapTelemetry();

        scratch.deltaBindVerts.clear();
        scratch.deltaRiggedIndices.clear();
        scratch.bindVertSpans.clear();
        scratch.riggedIdxSpans.clear();
        if (scratch.deltaBindVerts.capacity() > kMaxWarmDeltaVertCap)
        {
            std::vector<GpuRiggedBindVertex64>().swap(scratch.deltaBindVerts);
        }
        if (scratch.deltaRiggedIndices.capacity() > kMaxWarmDeltaIdxCap)
        {
            std::vector<std::uint32_t>().swap(scratch.deltaRiggedIndices);
        }
        {
            std::lock_guard<std::mutex> plock(ng.packetMutex);
            if (ng.stagedDeltaBindVerts.empty() && ng.stagedDeltaBindVerts.capacity() > kMaxWarmDeltaVertCap)
            {
                std::vector<GpuRiggedBindVertex64>().swap(ng.stagedDeltaBindVerts);
            }
            if (ng.stagedDeltaRiggedIndices.empty() && ng.stagedDeltaRiggedIndices.capacity() > kMaxWarmDeltaIdxCap)
            {
                std::vector<std::uint32_t>().swap(ng.stagedDeltaRiggedIndices);
            }
        }
    }
} // namespace firedodo_d3d12_cutover
