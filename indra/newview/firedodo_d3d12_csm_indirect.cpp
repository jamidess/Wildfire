// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_csm_indirect.cpp
 * @brief Standalone GPU-driven ExecuteIndirect implementation for Pass_ShadowCSM (Wave C, Rank 2).
 */

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "firedodo_d3d12_csm_indirect_internal.h"
#include "firedodo_d3d12_root_sig_helper_internal.h"
#include "firedodo_d3d12_gpu_scene_internal.h"
#include "firedodo_d3d12_static_instancing_internal.h"
#include "firedodo_d3d12_pos_shadow_vb_internal.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cstdlib>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#endif

namespace firedodo_d3d12_csm_indirect
{
    namespace
    {
        static constexpr std::uint32_t kCsmDescsPerSlot = 21u; // 3 blocks x (3 SRVs + 4 UAVs)
        static_assert(kCsmDescsPerSlot <= 24u, "CSM indirect descriptors must fit in kUnifiedCsmIndirectCount");
        static constexpr std::uint32_t kIdleShrinkFramesThreshold = 120u;
        static constexpr std::uint64_t kMinShrinkableArgsBytes = 4ull * 1024ull * 1024ull;

        inline std::uint64_t splitmix64(std::uint64_t x) noexcept
        {
            x += 0x9E3779B97F4A7C15ull;
            x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
            x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
            return x ^ (x >> 31u);
        }

        inline std::uint64_t mixHash64(std::uint64_t h, std::uint64_t v) noexcept
        {
            h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            return h;
        }

        inline bool csmNonTranslationEquals(
            const std::array<float, 16>& a,
            const std::array<float, 16>& b) noexcept
        {
            return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] &&
                a[4] == b[4] && a[5] == b[5] && a[6] == b[6] &&
                a[8] == b[8] && a[9] == b[9] && a[10] == b[10] &&
                a[12] == b[12] && a[13] == b[13] && a[14] == b[14] && a[15] == b[15];
        }

        inline bool equalsIgnoreCaseAscii(const char* a, const char* b) noexcept
        {
            if (!a || !b) return false;
            while (*a && *b)
            {
                char ca = *a++;
                char cb = *b++;
                if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca - 'A' + 'a');
                if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb - 'A' + 'a');
                if (ca != cb) return false;
            }
            return *a == '\0' && *b == '\0';
        }

#if defined(_WIN32)
        using PfnCsmLoadOrCreateComputePso = HRESULT(*)(
            ID3D12Device*,
            const wchar_t*,
            const D3D12_COMPUTE_PIPELINE_STATE_DESC&,
            ID3D12PipelineState**) noexcept;
        std::atomic<PfnCsmLoadOrCreateComputePso> sCsmComputePsoFactory{nullptr};

        void setHighResidencyPriority(ID3D12Device* dev, ID3D12Pageable* obj) noexcept
        {
            if (!dev || !obj) return;
            // D3D12 contract: Shader-visible ID3D12DescriptorHeaps are kernel-pinned in local VRAM by D3D12/WDDM
            // and must NEVER be passed to ID3D12Device1::SetResidencyPriority (#999 SETRESIDENCYPRIORITY_INVALID_PAGEABLE).
            ID3D12DescriptorHeap* descHeap = nullptr;
            if (SUCCEEDED(obj->QueryInterface(__uuidof(ID3D12DescriptorHeap), reinterpret_cast<void**>(&descHeap))) && descHeap)
            {
                descHeap->Release();
                return;
            }
            ID3D12Device1* dev1 = nullptr;
            if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
            {
                const D3D12_RESIDENCY_PRIORITY prio = D3D12_RESIDENCY_PRIORITY_HIGH;
                (void)dev1->SetResidencyPriority(1u, &obj, &prio);
                dev1->Release();
            }
        }

        bool allocDefaultBuffer(
            ID3D12Device* dev,
            UINT64 byteWidth,
            D3D12_RESOURCE_FLAGS flags,
            ID3D12Resource*& outRes) noexcept
        {
            if (!dev || byteWidth == 0u) return false;
            D3D12_HEAP_PROPERTIES heapProps{};
            heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
            heapProps.CreationNodeMask = 1u;
            heapProps.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = byteWidth;
            desc.Height = 1u;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1u;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = flags;

            outRes = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &heapProps,
                    D3D12_HEAP_FLAG_NONE,
                    &desc,
                    D3D12_RESOURCE_STATE_COMMON,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&outRes))) ||
                !outRes)
            {
                outRes = nullptr;
                return false;
            }
            (void)outRes->SetName(L"Firedodo_CsmIndirectDefaultBuf");
            setHighResidencyPriority(dev, outRes);
            return true;
        }

        bool allocUploadBuffer(
            ID3D12Device* dev,
            UINT64 byteWidth,
            ID3D12Resource*& outRes,
            void*& outMapped) noexcept
        {
            if (!dev || byteWidth == 0u) return false;
            D3D12_HEAP_PROPERTIES heapProps{};
            heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
            heapProps.CreationNodeMask = 1u;
            heapProps.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = byteWidth;
            desc.Height = 1u;
            desc.DepthOrArraySize = 1u;
            desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1u;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = D3D12_RESOURCE_FLAG_NONE;

            outRes = nullptr;
            outMapped = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &heapProps,
                    D3D12_HEAP_FLAG_NONE,
                    &desc,
                    D3D12_RESOURCE_STATE_GENERIC_READ,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&outRes))) ||
                !outRes)
            {
                outRes = nullptr;
                return false;
            }
            const D3D12_RANGE readRange{0u, 0u};
            if (FAILED(outRes->Map(0u, &readRange, &outMapped)) || !outMapped)
            {
                outRes->Release();
                outRes = nullptr;
                outMapped = nullptr;
                return false;
            }
            (void)outRes->SetName(L"Firedodo_CsmIndirectUploadBuf");
            return true;
        }

        inline D3D12_RESOURCE_BARRIER makeBufTransition(
            ID3D12Resource* res,
            D3D12_RESOURCE_STATES before,
            D3D12_RESOURCE_STATES after) noexcept
        {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition.pResource = res;
            b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            b.Transition.StateBefore = before;
            b.Transition.StateAfter = after;
            return b;
        }

        inline void retireOrReleaseResource(
            ID3D12Resource*& res,
            std::uint64_t approxBytes,
            CsmDeferredReleaseFn deferReleaseFn,
            void* deferReleaseCtx,
            bool immediate) noexcept
        {
            if (!res) return;
            if (!immediate && deferReleaseFn != nullptr)
            {
                deferReleaseFn(deferReleaseCtx, res, approxBytes);
            }
            else
            {
                res->Release();
            }
            res = nullptr;
        }
#endif
    } // namespace

    bool isGpuCsmIndirectEnabled(
        bool staticCsmIndirectEnabled,
        bool profileLegacyStaticCsmIndirect) noexcept
    {
#if defined(_WIN32)
        char buf[32]{};
        const DWORD len = GetEnvironmentVariableA(
            "FIREDODO_D3D12_GPU_CSM_INDIRECT", buf, static_cast<DWORD>(sizeof(buf)));
        if (len > 0u && len < sizeof(buf))
        {
            if (equalsIgnoreCaseAscii(buf, "0") ||
                equalsIgnoreCaseAscii(buf, "off") ||
                equalsIgnoreCaseAscii(buf, "false"))
            {
                return false;
            }
            if (equalsIgnoreCaseAscii(buf, "1") ||
                equalsIgnoreCaseAscii(buf, "on") ||
                equalsIgnoreCaseAscii(buf, "true"))
            {
                return true;
            }
        }
#endif
        return staticCsmIndirectEnabled && !profileLegacyStaticCsmIndirect;
    }

    void populateShadowCullBoundsEntry(
        CsmCullBoundsView& inoutBounds,
        std::uint32_t drawPacketIdx,
        std::uint32_t indexCount,
        std::uint32_t firstIndex,
        std::int32_t baseVertex,
        const float worldMatrixCamRel[16],
        const float localCenter[3],
        const float worldHalfExtents[3],
        const float riggedSortAnchorCamRel[3],
        bool hasLocalCenter,
        bool hasRiggedSortAnchor,
        bool useStaticArena,
        std::uint32_t actualArenaMode,
        std::uint8_t candFlags,
        bool hasExistingMainViewBounds,
        std::uint8_t mapsWithout) noexcept
    {
        constexpr std::uint32_t kOwnBits = kCullFlagShadowAllBitsMask | kCullFlagShadowMapsWithoutMask;
        if (!hasExistingMainViewBounds)
        {
            inoutBounds.indexCount = indexCount;
            inoutBounds.firstIndex = firstIndex;
            inoutBounds.baseVertex = baseVertex;
            inoutBounds.drawPacketIdx = drawPacketIdx;
        }

        if ((candFlags & kCsmCandEligible) == 0u)
        {
            inoutBounds.cullFlags &= ~kOwnBits;
            return;
        }

        const bool isAlphaMask = (candFlags & kCsmCandAlphaMask) != 0u;
        const bool isEffDynamic = (candFlags & kCsmCandEffectiveDynamic) != 0u;
        const bool isRigged = (candFlags & kCsmCandRigged) != 0u;
        const bool isSelfOrNear3D = (candFlags & kCsmCandSelfOrNear3D) != 0u;

        std::uint32_t shFlags = kCullFlagShadowEligible | packShadowArenaCullFlag(actualArenaMode);
        if (isAlphaMask) shFlags |= kCullFlagShadowAlphaMask;
        if (isEffDynamic) shFlags |= kCullFlagShadowEffectiveDynamic;
        if (isRigged) shFlags |= kCullFlagShadowRigged;
        if (isSelfOrNear3D) shFlags |= kCullFlagShadowSelfOrNear3D;
        if (hasLocalCenter) shFlags |= kCullFlagShadowHasLocalCenter;
        if (actualArenaMode == 1u && !isEffDynamic)
        {
            shFlags |= (static_cast<std::uint32_t>(mapsWithout) & 0x0Fu) << kCullFlagShadowMapsWithoutShift;
        }

        const bool hasShadowBounds = useStaticArena || hasLocalCenter || isRigged;
        if (hasExistingMainViewBounds && ((inoutBounds.cullFlags & 1u) != 0u))
        {
            // Main-view cull already populated exact finite minCamRel/maxCamRel for this draw.
            shFlags |= kCullFlagShadowHasFiniteBounds;
        }
        else if (hasShadowBounds)
        {
            float mcx = worldMatrixCamRel[3];
            float mcy = worldMatrixCamRel[7];
            float mcz = worldMatrixCamRel[11];
            if (isRigged && !hasLocalCenter && hasRiggedSortAnchor)
            {
                mcx = riggedSortAnchorCamRel[0];
                mcy = riggedSortAnchorCamRel[1];
                mcz = riggedSortAnchorCamRel[2];
            }
            else if (hasLocalCenter)
            {
                const float vx = localCenter[0];
                const float vy = localCenter[1];
                const float vz = localCenter[2];
                mcx += vx * worldMatrixCamRel[0] + vy * worldMatrixCamRel[1] + vz * worldMatrixCamRel[2];
                mcy += vx * worldMatrixCamRel[4] + vy * worldMatrixCamRel[5] + vz * worldMatrixCamRel[6];
                mcz += vx * worldMatrixCamRel[8] + vy * worldMatrixCamRel[9] + vz * worldMatrixCamRel[10];
            }

            float hx = worldHalfExtents[0];
            float hy = worldHalfExtents[1];
            float hz = worldHalfExtents[2];
            if (!hasLocalCenter || (hx + hy + hz) <= 0.001f)
            {
                const float sxSq =
                    worldMatrixCamRel[0] * worldMatrixCamRel[0] +
                    worldMatrixCamRel[4] * worldMatrixCamRel[4] +
                    worldMatrixCamRel[8] * worldMatrixCamRel[8];
                const float sySq =
                    worldMatrixCamRel[1] * worldMatrixCamRel[1] +
                    worldMatrixCamRel[5] * worldMatrixCamRel[5] +
                    worldMatrixCamRel[9] * worldMatrixCamRel[9];
                const float szSq =
                    worldMatrixCamRel[2] * worldMatrixCamRel[2] +
                    worldMatrixCamRel[6] * worldMatrixCamRel[6] +
                    worldMatrixCamRel[10] * worldMatrixCamRel[10];
                hx = std::max(hx, 0.5f * std::sqrt(sxSq));
                hy = std::max(hy, 0.5f * std::sqrt(sySq));
                hz = std::max(hz, 0.5f * std::sqrt(szSq));
            }

            if (std::isfinite(mcx) && std::isfinite(mcy) && std::isfinite(mcz) &&
                std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz))
            {
                inoutBounds.minCamRel[0] = mcx - hx;
                inoutBounds.minCamRel[1] = mcy - hy;
                inoutBounds.minCamRel[2] = mcz - hz;
                inoutBounds.maxCamRel[0] = mcx + hx;
                inoutBounds.maxCamRel[1] = mcy + hy;
                inoutBounds.maxCamRel[2] = mcz + hz;
                shFlags |= kCullFlagShadowHasFiniteBounds;
            }
        }

        inoutBounds.cullFlags = (inoutBounds.cullFlags & ~kOwnBits) | shFlags;
    }

    void fillCsmClassifyCb(
        CsmClassifyCbCpu& outCb,
        const std::array<std::array<float, 16>, 4>& csmViewProj,
        std::uint32_t drawCount,
        std::uint32_t maxDrawsPerBucket,
        bool denseClubShadowScene,
        bool staticBuffersReady,
        bool dynamicBuffersReady,
        bool gpuSkinnedBuffersReady,
        bool allowAlphaMaskPso,
        std::uint32_t activeStaticCascadeMask,
        std::uint32_t activeDynamicCascadeMask) noexcept
    {
        outCb = CsmClassifyCbCpu{};
        for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
        {
            std::memcpy(outCb.csmViewProj[ci], csmViewProj[ci].data(), 16u * sizeof(float));
            const auto& cm = csmViewProj[ci];
            outCb.csmProjScales[ci] = std::sqrt(cm[0] * cm[0] + cm[1] * cm[1] + cm[2] * cm[2]);
        }
        static constexpr float kMinDimsNormal[4]    = {0.08f, 0.20f, 0.50f, 1.00f};
        static constexpr float kMinDimsDenseClub[4] = {0.18f, 0.30f, 1.00f, 1.50f};
        const float* const dims = denseClubShadowScene ? kMinDimsDenseClub : kMinDimsNormal;
        for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
        {
            outCb.minCasterDims[ci] = dims[ci];
        }
        outCb.outerInvShadowProjScale =
            (outCb.csmProjScales[3] > 1e-6f) ? (1.0f / outCb.csmProjScales[3]) : 0.0f;
        outCb.drawCount = drawCount;
        outCb.maxDrawsPerBucket = std::max<std::uint32_t>(1u, maxDrawsPerBucket);
        outCb.flags =
            (denseClubShadowScene ? 1u : 0u) |
            (staticBuffersReady ? 2u : 0u) |
            (dynamicBuffersReady ? 4u : 0u) |
            (gpuSkinnedBuffersReady ? 8u : 0u) |
            (allowAlphaMaskPso ? 16u : 0u);
        outCb.activeStaticCascadeMask = activeStaticCascadeMask & 0x0Fu;
        outCb.activeDynamicCascadeMask = activeDynamicCascadeMask & 0x0Fu;
        outCb.numGroups = (drawCount + 63u) >> 6u;
    }

    std::uint32_t classifyCsmDrawBucketsReference(
        const CsmCullBoundsView& b,
        const CsmClassifyCbCpu& cb) noexcept
    {
        if (b.indexCount < 3u || (b.cullFlags & kCullFlagShadowEligible) == 0u)
        {
            return 0u;
        }

        const bool isAlphaMask     = (b.cullFlags & kCullFlagShadowAlphaMask) != 0u;
        const bool isEffDynamic    = (b.cullFlags & kCullFlagShadowEffectiveDynamic) != 0u;
        const bool isRigged        = (b.cullFlags & kCullFlagShadowRigged) != 0u;
        const bool isSelfOrNear3D  = (b.cullFlags & kCullFlagShadowSelfOrNear3D) != 0u;
        const bool hasLocalCenter  = (b.cullFlags & kCullFlagShadowHasLocalCenter) != 0u;
        const bool hasShadowBounds = (b.cullFlags & kCullFlagShadowHasFiniteBounds) != 0u;
        const std::uint32_t actualArena = unpackShadowArenaCullFlag(b.cullFlags);
        const bool denseClub       = (cb.flags & 1u) != 0u;

        if (isAlphaMask && (cb.flags & 16u) == 0u) return 0u;
        if (actualArena == 1u && (cb.flags & 2u) == 0u) return 0u;
        if (actualArena == 0u && (cb.flags & 4u) == 0u) return 0u;
        if (actualArena == 2u && (cb.flags & 8u) == 0u) return 0u;

        const std::uint32_t lane = resolveCsmLane(actualArena, isEffDynamic);
        const std::uint32_t onTopCascadeMask = (lane == 0u)
            ? ((b.cullFlags >> kCullFlagShadowMapsWithoutShift) & cb.activeDynamicCascadeMask &
               ~cb.activeStaticCascadeMask & 0x0Fu)
            : 0u;
        const std::uint32_t activeLaneCascadeMask =
            (lane == 0u) ? (cb.activeStaticCascadeMask | onTopCascadeMask) : cb.activeDynamicCascadeMask;
        if (activeLaneCascadeMask == 0u)
        {
            return 0u;
        }

        std::uint32_t csmMask = 0u;
        float maxHalf = 0.0f;

        if (!hasShadowBounds)
        {
            csmMask = 0x0Fu & activeLaneCascadeMask;
        }
        else
        {
            if (!std::isfinite(b.minCamRel[0]) || !std::isfinite(b.minCamRel[1]) || !std::isfinite(b.minCamRel[2]) ||
                !std::isfinite(b.maxCamRel[0]) || !std::isfinite(b.maxCamRel[1]) || !std::isfinite(b.maxCamRel[2]))
            {
                return 0u;
            }
            const float cx = 0.5f * (b.minCamRel[0] + b.maxCamRel[0]);
            const float cy = 0.5f * (b.minCamRel[1] + b.maxCamRel[1]);
            const float cz = 0.5f * (b.minCamRel[2] + b.maxCamRel[2]);
            const float hx = std::max(0.0f, 0.5f * (b.maxCamRel[0] - b.minCamRel[0]));
            const float hy = std::max(0.0f, 0.5f * (b.maxCamRel[1] - b.minCamRel[1]));
            const float hz = std::max(0.0f, 0.5f * (b.maxCamRel[2] - b.minCamRel[2]));
            const float distSq = cx * cx + cy * cy + cz * cz;
            maxHalf = std::max(hx, std::max(hy, hz));

            if (isRigged)
            {
                const float maxRiggedDistSq = denseClub
                    ? (isAlphaMask ? 81.0f : 324.0f)
                    : ((isAlphaMask && isSelfOrNear3D) ? 144.0f : 784.0f);
                if (cz > 140.0f || cz < -80.0f || distSq > maxRiggedDistSq)
                {
                    return 0u;
                }
            }

            if ((hx > 96.0f && hy > 96.0f && hz > 48.0f) || std::max(hx, hy) > 144.0f)
            {
                return 0u;
            }
            if (maxHalf < (denseClub ? 0.09f : 0.08f))
            {
                return 0u;
            }
            if (denseClub && isRigged && hasLocalCenter && maxHalf < 0.11f)
            {
                return 0u;
            }

            const float* const outerVp = cb.csmViewProj[3];
            if (actualArena == 1u && !isRigged)
            {
                const float clipZ = outerVp[8] * cx + outerVp[9] * cy + outerVp[10] * cz + outerVp[11];
                if (clipZ < -0.15f || clipZ > 1.15f)
                {
                    return 0u;
                }
            }
            else if (cz > 260.0f || cz < -220.0f || distSq > (265.0f * 265.0f))
            {
                return 0u;
            }

            if (isAlphaMask && !isSelfOrNear3D &&
                hz < 0.55f && std::min(hx, hy) > 4.0f &&
                std::max(hx, hy) > (hz * 8.0f))
            {
                return 0u;
            }

            const float outerClipX = outerVp[0] * cx + outerVp[1] * cy + outerVp[2] * cz + outerVp[3];
            const float outerClipY = outerVp[4] * cx + outerVp[5] * cy + outerVp[6] * cz + outerVp[7];
            const float absClipMax = std::max(std::fabs(outerClipX), std::fabs(outerClipY));
            if (absClipMax > 1.15f)
            {
                const float minReqRad = (absClipMax - 1.15f) * cb.outerInvShadowProjScale - 3.5f;
                if (minReqRad > 0.0f && (hx * hx + hy * hy + hz * hz) < (minReqRad * minReqRad))
                {
                    return 0u;
                }
            }

            // R79 (B1): Allow rigged avatars into C0+C1 in dense clubs (size-gated in C1 below)
            // so avatars 7-18m away do not lose their shadows when PCSS C0 radius is 6.8m.
            const std::uint32_t maxCascade = isRigged ? 2u : 4u;
            const float maxAxisDimMeters = 2.0f * maxHalf;
            const float boundRad = std::sqrt(hx * hx + hy * hy + hz * hz) + 1.5f;
            for (std::uint32_t ci = 0u; ci < maxCascade; ++ci)
            {
                if ((activeLaneCascadeMask & (1u << ci)) == 0u) continue;
                if (maxAxisDimMeters < cb.minCasterDims[ci]) continue;
                const float* const cm = cb.csmViewProj[ci];
                const float clipX = cm[0] * cx + cm[1] * cy + cm[2] * cz + cm[3];
                const float clipY = cm[4] * cx + cm[5] * cy + cm[6] * cz + cm[7];
                const float maxClipNdc = 1.04f + boundRad * cb.csmProjScales[ci];
                if (std::fabs(clipX) <= maxClipNdc && std::fabs(clipY) <= maxClipNdc)
                {
                    csmMask |= (1u << ci);
                }
            }
        }

        if (lane != 0u && csmMask != 0u)
        {
            if (actualArena == 2u)
            {
                csmMask &= 3u;
                const float riggedC1MinDim = denseClub ? 0.45f : 0.15f;
                if (hasLocalCenter && (maxHalf * 2.0f) < riggedC1MinDim)
                {
                    csmMask &= ~2u;
                }
            }
            else if (actualArena == 0u && hasLocalCenter && maxHalf > 0.0f)
            {
                const float fullDim = maxHalf * 2.0f;
                if (fullDim < 0.20f) csmMask &= ~2u;
                if (fullDim < (denseClub ? 1.00f : 0.50f)) csmMask &= ~4u;
                if (fullDim < (denseClub ? 1.50f : 1.00f)) csmMask &= ~8u;
            }
        }

        csmMask &= activeLaneCascadeMask;
        if (csmMask == 0u)
        {
            return 0u;
        }

        const std::uint32_t psoKind = isAlphaMask ? 1u : 0u;
        std::uint32_t bucketMask = 0u;
        for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
        {
            if ((csmMask & (1u << ci)) != 0u)
            {
                const std::uint32_t laneCi = ((onTopCascadeMask & (1u << ci)) != 0u) ? 1u : lane;
                bucketMask |= (1u << csmBucketIndex(laneCi, ci, psoKind));
            }
        }
        return bucketMask;
    }

    std::uint8_t computeConservativeCsmCascadeMask(
        const float worldMatrixCamRel[16],
        const float localCenter[3],
        const float worldHalfExtents[3],
        const float riggedSortAnchorCamRel[3],
        bool hasLocalCenter,
        bool hasRiggedSortAnchor,
        bool useStaticArena,
        std::uint32_t actualArenaMode,
        bool isAlphaMask,
        bool isEffectiveDynamic,
        bool isRigged,
        bool isSelfOrNear3D,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& csmViewProj,
        const std::array<float, kCsmCascadeCount>& csmProjScales,
        bool denseClub,
        float preCx,
        float preCy,
        float preCz,
        bool hasPreCenter) noexcept
    {
        const std::uint32_t lane = resolveCsmLane(actualArenaMode, isEffectiveDynamic);
        const bool hasFiniteBounds = useStaticArena || hasLocalCenter || isRigged;
        if (!hasFiniteBounds)
        {
            if (lane != 0u && actualArenaMode == 2u)
            {
                return 0x03u;
            }
            return 0x0Fu;
        }

        float cx = preCx;
        float cy = preCy;
        float cz = preCz;
        if (isRigged && !hasLocalCenter && hasRiggedSortAnchor && riggedSortAnchorCamRel)
        {
            cx = riggedSortAnchorCamRel[0];
            cy = riggedSortAnchorCamRel[1];
            cz = riggedSortAnchorCamRel[2];
        }
        else if (!hasPreCenter && worldMatrixCamRel)
        {
            cx = worldMatrixCamRel[3];
            cy = worldMatrixCamRel[7];
            cz = worldMatrixCamRel[11];
            if (hasLocalCenter && localCenter)
            {
                const float vx = localCenter[0];
                const float vy = localCenter[1];
                const float vz = localCenter[2];
                cx += vx * worldMatrixCamRel[0] + vy * worldMatrixCamRel[1] + vz * worldMatrixCamRel[2];
                cy += vx * worldMatrixCamRel[4] + vy * worldMatrixCamRel[5] + vz * worldMatrixCamRel[6];
                cz += vx * worldMatrixCamRel[8] + vy * worldMatrixCamRel[9] + vz * worldMatrixCamRel[10];
            }
        }
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz))
        {
            return 0u;
        }

        float hx = worldHalfExtents ? std::max(0.0f, worldHalfExtents[0]) : 0.0f;
        float hy = worldHalfExtents ? std::max(0.0f, worldHalfExtents[1]) : 0.0f;
        float hz = worldHalfExtents ? std::max(0.0f, worldHalfExtents[2]) : 0.0f;
        if (!hasLocalCenter || (hx + hy + hz) <= 0.001f)
        {
            if (worldMatrixCamRel)
            {
                const float sxSq = worldMatrixCamRel[0] * worldMatrixCamRel[0] +
                    worldMatrixCamRel[4] * worldMatrixCamRel[4] +
                    worldMatrixCamRel[8] * worldMatrixCamRel[8];
                const float sySq = worldMatrixCamRel[1] * worldMatrixCamRel[1] +
                    worldMatrixCamRel[5] * worldMatrixCamRel[5] +
                    worldMatrixCamRel[9] * worldMatrixCamRel[9];
                const float szSq = worldMatrixCamRel[2] * worldMatrixCamRel[2] +
                    worldMatrixCamRel[6] * worldMatrixCamRel[6] +
                    worldMatrixCamRel[10] * worldMatrixCamRel[10];
                hx = std::max(hx, 0.5f * std::sqrt(std::max(0.0f, sxSq)));
                hy = std::max(hy, 0.5f * std::sqrt(std::max(0.0f, sySq)));
                hz = std::max(hz, 0.5f * std::sqrt(std::max(0.0f, szSq)));
            }
        }
        if (!std::isfinite(hx) || !std::isfinite(hy) || !std::isfinite(hz))
        {
            return 0u;
        }

        const float distSq = cx * cx + cy * cy + cz * cz;
        const float maxHalf = std::max(hx, std::max(hy, hz));
        if (isRigged)
        {
            const float maxRiggedDistSq = denseClub
                ? (isAlphaMask ? 81.0f : 324.0f)
                : ((isAlphaMask && isSelfOrNear3D) ? 144.0f : 784.0f);
            if (cz > 140.0f || cz < -80.0f || distSq > maxRiggedDistSq)
            {
                return 0u;
            }
        }
        if ((hx > 96.0f && hy > 96.0f && hz > 48.0f) || std::max(hx, hy) > 144.0f)
        {
            return 0u;
        }
        if (maxHalf < (denseClub ? 0.09f : 0.08f))
        {
            return 0u;
        }
        if (denseClub && isRigged && hasLocalCenter && maxHalf < 0.11f)
        {
            return 0u;
        }
        if (isAlphaMask && !isSelfOrNear3D &&
            hz < 0.55f && std::min(hx, hy) > 4.0f &&
            std::max(hx, hy) > (hz * 8.0f))
        {
            return 0u;
        }
        if (actualArenaMode == 1u && !isRigged)
        {
            const auto& outerVp = csmViewProj[3];
            const float clipZ = outerVp[8] * cx + outerVp[9] * cy + outerVp[10] * cz + outerVp[11];
            if (clipZ < -0.20f || clipZ > 1.20f)
            {
                return 0u;
            }
        }
        else if (cz > 260.0f || cz < -220.0f || distSq > (265.0f * 265.0f))
        {
            return 0u;
        }

        const float minDims[4] = {
            denseClub ? 0.18f : 0.08f,
            denseClub ? 0.30f : 0.20f,
            denseClub ? 1.00f : 0.50f,
            denseClub ? 1.50f : 1.00f};
        const std::uint32_t maxCascade = isRigged ? 2u : 4u;
        const float maxAxisDimMeters = 2.0f * maxHalf;
        // Strict upper bound on sqrt(hx^2 + hy^2 + hz^2) + 1.5f with zero sqrt().
        const float boundRadUpper = (hx + hy + hz) + 1.5f;
        std::uint8_t csmMask = 0u;
        for (std::uint32_t ci = 0u; ci < maxCascade; ++ci)
        {
            if (maxAxisDimMeters < minDims[ci]) continue;
            const auto& cm = csmViewProj[ci];
            const float clipX = cm[0] * cx + cm[1] * cy + cm[2] * cz + cm[3];
            const float clipY = cm[4] * cx + cm[5] * cy + cm[6] * cz + cm[7];
            // 1.08f > 1.04f in CS_CsmClassify ensures strict superset with margin against float rounding.
            const float maxClipNdc = 1.08f + boundRadUpper * csmProjScales[ci];
            if (std::fabs(clipX) <= maxClipNdc && std::fabs(clipY) <= maxClipNdc)
            {
                csmMask |= static_cast<std::uint8_t>(1u << ci);
            }
        }
        if (lane != 0u && csmMask != 0u)
        {
            if (actualArenaMode == 2u)
            {
                csmMask &= static_cast<std::uint8_t>(3u);
                const float riggedC1MinDim = denseClub ? 0.45f : 0.15f;
                if (hasLocalCenter && maxAxisDimMeters < riggedC1MinDim)
                {
                    csmMask &= static_cast<std::uint8_t>(~2u);
                }
            }
            else if (actualArenaMode == 0u && hasLocalCenter && maxHalf > 0.0f)
            {
                if (maxAxisDimMeters < 0.20f) csmMask &= static_cast<std::uint8_t>(~2u);
                if (maxAxisDimMeters < (denseClub ? 1.00f : 0.50f)) csmMask &= static_cast<std::uint8_t>(~4u);
                if (maxAxisDimMeters < (denseClub ? 1.50f : 1.00f)) csmMask &= static_cast<std::uint8_t>(~8u);
            }
        }
        return csmMask;
    }

    std::uint64_t computeMovedStaticCasterMask(const CsmStaticCandidateDigest& digest) noexcept
    {
        if (digest.movedStaticCount == 0u)
        {
            return 0u;
        }
        std::uint64_t h = 0x517CC1B727220A95ull;
        h = mixHash64(h, digest.movedStaticCount);
        h = mixHash64(h, digest.movedStaticSum);
        h = mixHash64(h, digest.movedStaticXor);
        return splitmix64(h);
    }

    std::uint64_t computeStaticSetDigest(const CsmStaticCandidateDigest& digest) noexcept
    {
        std::uint64_t h = 0xCBF29CE484222325ull;
        h = mixHash64(h, digest.staticSetSum);
        h = mixHash64(h, digest.staticSetXor);
        h = mixHash64(
            h,
            (static_cast<std::uint64_t>(digest.staticBakedOpaqueCount) << 32u) |
                digest.staticBakedMaskedCount);
        return splitmix64(h);
    }

    std::uint64_t computeCascadeMovedStaticCasterMask(const CsmStaticCandidateDigest& digest, std::uint32_t ci) noexcept
    {
        if (!digest.hasPerCascadeStats || ci >= kCsmCascadeCount)
        {
            return computeMovedStaticCasterMask(digest);
        }
        if (digest.cascadeMovedStaticCount[ci] == 0u)
        {
            return 0u;
        }
        std::uint64_t h = 0x517CC1B727220A95ull;
        h = mixHash64(h, digest.cascadeMovedStaticCount[ci]);
        h = mixHash64(h, digest.cascadeMovedStaticSum[ci]);
        h = mixHash64(h, digest.cascadeMovedStaticXor[ci]);
        return splitmix64(h);
    }

    std::uint64_t computeCascadeStaticSetDigest(const CsmStaticCandidateDigest& digest, std::uint32_t ci) noexcept
    {
        if (!digest.hasPerCascadeStats || ci >= kCsmCascadeCount)
        {
            return computeStaticSetDigest(digest);
        }
        std::uint64_t h = 0xCBF29CE484222325ull;
        h = mixHash64(h, digest.cascadeStaticSetSum[ci]);
        h = mixHash64(h, digest.cascadeStaticSetXor[ci]);
        h = mixHash64(
            h,
            (static_cast<std::uint64_t>(digest.cascadeStaticBakedOpaqueCount[ci]) << 32u) |
                digest.cascadeStaticBakedMaskedCount[ci]);
        return splitmix64(h);
    }

    std::array<std::int64_t, 3> quantizeCsmTexelSnappedOrigin(
        double anchorLightX,
        double anchorLightY,
        double anchorLightZ) noexcept
    {
        auto quantCoord = [](double v) noexcept -> std::int64_t {
            if (!std::isfinite(v)) return 0;
            return static_cast<std::int64_t>(std::llround(v * 65536.0));
        };
        return {{quantCoord(anchorLightX), quantCoord(anchorLightY), quantCoord(anchorLightZ)}};
    }

    std::uint64_t computeStaticCacheVersionHash(const CsmStaticCacheVersionKey& key) noexcept
    {
        std::uint64_t h = 0xA5A5F00DC0FFEE11ull;
        h = mixHash64(h, key.staticArenaGeneration);
        h = mixHash64(
            h,
            (static_cast<std::uint64_t>(key.staticDrawCount) << 32u) |
                static_cast<std::uint64_t>(key.staticMaskedDrawCount));
        h = mixHash64(
            h,
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.sunDirQuantized[0])) << 32u) |
                static_cast<std::uint32_t>(key.sunDirQuantized[1]));
        h = mixHash64(
            h,
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.sunDirQuantized[2])) << 2u) |
                (key.rtxReplaceShadowsActive ? 1u : 0u) |
                (key.pbrAuthoredMask ? 2u : 0u));
        h = mixHash64(h, static_cast<std::uint64_t>(key.csmTexelSnappedOrigin[0]));
        h = mixHash64(h, static_cast<std::uint64_t>(key.csmTexelSnappedOrigin[1]));
        h = mixHash64(h, static_cast<std::uint64_t>(key.csmTexelSnappedOrigin[2]));
        h = mixHash64(h, key.movedStaticCasterMask);
        h = mixHash64(h, key.staticSetDigest);
        return splitmix64(h);
    }

    CsmStaticCacheEvalResult evaluateStaticShadowCacheO1(
        const std::array<CsmStaticCacheSliceCheckInput, kCsmCascadeCount>& prevSlices,
        const std::array<std::array<float, 16>, kCsmCascadeCount>& curViewProj,
        const std::array<std::int32_t, 3>& curQuantizedSunDir,
        std::uint64_t curStaticArenaGen,
        const CsmStaticCandidateDigest& digest,
        std::uint64_t curMaskedTexReadyEpoch,
        std::uint64_t curFrameSerial,
        std::uint8_t clearedInitMask,
        bool sharedCacheResourceMatches,
        bool rtxReplaceShadowsActive,
        bool pbrAuthoredMask) noexcept
    {
        CsmStaticCacheEvalResult out{};
        const std::uint64_t globalMovedMask = computeMovedStaticCasterMask(digest);
        const std::uint64_t globalStaticSetHash = computeStaticSetDigest(digest);

        bool matrixAndAnchorValid[kCsmCascadeCount]{};
        bool rawHit[kCsmCascadeCount]{};
        for (std::uint32_t ci = 0u; ci < kCsmCascadeCount; ++ci)
        {
            const auto& prev = prevSlices[ci];
            const std::uint32_t opaqueCountCi = digest.hasPerCascadeStats
                ? digest.cascadeStaticBakedOpaqueCount[ci]
                : digest.staticBakedOpaqueCount;
            const std::uint32_t maskedCountCi = digest.hasPerCascadeStats
                ? digest.cascadeStaticBakedMaskedCount[ci]
                : digest.staticBakedMaskedCount;
            const std::uint64_t movedMaskCi = digest.hasPerCascadeStats
                ? computeCascadeMovedStaticCasterMask(digest, ci)
                : globalMovedMask;
            const std::uint64_t staticSetHashCi = digest.hasPerCascadeStats
                ? computeCascadeStaticSetDigest(digest, ci)
                : globalStaticSetHash;
            const std::uint64_t maskedTexEpochCi =
                (digest.hasPerCascadeStats && maskedCountCi == 0u) ? 0u : curMaskedTexReadyEpoch;

            CsmStaticCacheVersionKey key{};
            key.staticArenaGeneration = curStaticArenaGen;
            key.staticDrawCount = opaqueCountCi + maskedCountCi;
            key.staticMaskedDrawCount = maskedCountCi;
            key.sunDirQuantized = curQuantizedSunDir;
            key.csmTexelSnappedOrigin = quantizeCsmTexelSnappedOrigin(
                prev.anchorLightX, prev.anchorLightY, prev.anchorLightZ);
            key.movedStaticCasterMask = movedMaskCi;
            key.staticSetDigest = staticSetHashCi;
            key.maskedTexReadyEpoch = maskedTexEpochCi;
            key.rtxReplaceShadowsActive = rtxReplaceShadowsActive;
            key.pbrAuthoredMask = pbrAuthoredMask;

            const std::uint64_t curVerHash = computeStaticCacheVersionHash(key);
            out.cascadeVersionHashes[ci] = curVerHash;
            out.cascadeMaskedTexEpochs[ci] = maskedTexEpochCi;

            const bool maskedTexStableOrPaced =
                (prev.storedMaskedTexEpoch == maskedTexEpochCi) ||
                (prev.lastBakeFrame != 0u &&
                 curFrameSerial >= prev.lastBakeFrame &&
                 (curFrameSerial - prev.lastBakeFrame) < 16u);

            matrixAndAnchorValid[ci] =
                sharedCacheResourceMatches &&
                prev.valid &&
                prev.hasWorldAnchor &&
                prev.rtxReplaceShadowsActive == rtxReplaceShadowsActive &&
                prev.quantizedSunDir == curQuantizedSunDir &&
                csmNonTranslationEquals(prev.cachedViewProj, curViewProj[ci]) &&
                prev.staticArenaUploadedGen == curStaticArenaGen;

            rawHit[ci] =
                matrixAndAnchorValid[ci] &&
                prev.storedOpaqueCount == opaqueCountCi &&
                prev.storedMaskedCount == maskedCountCi &&
                prev.storedVersionHash == curVerHash &&
                maskedTexStableOrPaced;
        }

        if (rawHit[0])
        {
            out.sliceCacheHit[0] = true;
            out.sliceHitMask |= 1u;
        }
        else
        {
            out.missCascades[out.numCacheMissSlices++] = 0u;
            out.pendingSliceCommit[0] = true;
        }

        bool anyMandatoryFarBake = false;
        for (std::uint32_t ci = 1u; ci < kCsmCascadeCount; ++ci)
        {
            if (!matrixAndAnchorValid[ci])
            {
                anyMandatoryFarBake = true;
            }
        }
        std::uint32_t chosenContentFarBakeCi = kCsmCascadeCount;
        if (!anyMandatoryFarBake)
        {
            // While C1 changes in every frame, C2 and C3 get every other turn. Otherwise they would keep
            // the shadows of parts that have moved away for as long as that lasts.
            const auto hasWaited = [&](std::uint32_t ci) noexcept
            {
                return !rawHit[ci] && curFrameSerial - prevSlices[ci].lastBakeFrame >= 4u;
            };
            const bool othersTurn =
                curFrameSerial == prevSlices[1].lastBakeFrame + 1u && (hasWaited(2u) || hasWaited(3u));
            if (!rawHit[1] && digest.movedStaticCount > 0u && !othersTurn)
            {
                // Prioritize C1 immediately when a previously-static caster becomes moving
                // so C1 never retains a stale ghost shadow behind C2/C3 stagger order.
                chosenContentFarBakeCi = 1u;
            }
            else
            {
                std::uint64_t oldestFarBakeFrame = UINT64_MAX;
                for (std::uint32_t ci = 1u; ci < kCsmCascadeCount; ++ci)
                {
                    if (!rawHit[ci])
                    {
                        const std::uint64_t bakeFrame = prevSlices[ci].lastBakeFrame;
                        if (chosenContentFarBakeCi >= kCsmCascadeCount || bakeFrame < oldestFarBakeFrame)
                        {
                            chosenContentFarBakeCi = ci;
                            oldestFarBakeFrame = bakeFrame;
                        }
                    }
                }
            }
        }
        for (std::uint32_t ci = 1u; ci < kCsmCascadeCount; ++ci)
        {
            const bool bakeFarCi = !matrixAndAnchorValid[ci] || (ci == chosenContentFarBakeCi);
            if (bakeFarCi)
            {
                out.missCascades[out.numCacheMissSlices++] = ci;
                out.pendingSliceCommit[ci] = true;
            }
            else
            {
                out.sliceCacheHit[ci] = true;
                out.sliceHitMask |= (1u << ci);
                if (!prevSlices[ci].valid && ((clearedInitMask & static_cast<std::uint8_t>(1u << ci)) == 0u))
                {
                    out.deferredInitClearMask |= static_cast<std::uint8_t>(1u << ci);
                }
            }
        }
        return out;
    }

    FiredodoD3D12CsmIndirectEngine::~FiredodoD3D12CsmIndirectEngine() noexcept
    {
        releaseTargets(nullptr, nullptr, true);
    }

    bool FiredodoD3D12CsmIndirectEngine::isPipelineReady() const noexcept
    {
        return !mPipelineInitFailed &&
            mRootSig != nullptr &&
            mClassifyPso != nullptr &&
            mPrefixScanPso != nullptr &&
            mEmitArgsPso != nullptr &&
            mSrvDescStride != 0u;
    }

    std::uint64_t FiredodoD3D12CsmIndirectEngine::allocatedDefaultBytes() const noexcept
    {
        std::uint64_t total = 0u;
        if (mDrawMasksDefault) total += static_cast<std::uint64_t>(mDrawMasksCapDraws) * 4ull;
        if (mGroupCountsDefault) total += static_cast<std::uint64_t>(mGroupCapGroups) * kCsmBucketCount * 4ull;
        if (mGroupOffsetsDefault) total += static_cast<std::uint64_t>(mGroupCapGroups) * kCsmBucketCount * 4ull;
        if (mIndirectCountsDefault) total += kCsmCountsBufferBytes;
        if (mBucketMetaDefault) total += kCsmBucketMetaBufferBytes;
        if (mIndirectArgsDefault)
        {
            total += static_cast<std::uint64_t>(kCsmBucketCount) * mMaxDrawsPerBucket * kCsmIndirectCmdBytes;
        }
        return total;
    }

    bool FiredodoD3D12CsmIndirectEngine::ensurePipelines(
        ID3D12Device* dev,
        const char* hlslSource,
        std::size_t hlslLen,
        CsmShaderCompileFn compileFn,
        void* compileCtx) noexcept
    {
#if defined(_WIN32)
        if (!dev || !hlslSource || !compileFn) return false;
        if (mBoundDevice != nullptr && mBoundDevice != dev)
        {
            releaseTargets(nullptr, nullptr, true);
        }
        if (mPipelineInitFailed) return false;
        if (isPipelineReady()) return true;
        mBoundDevice = dev;

        if (!mRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange{};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 3u; // t0..t2
            srvRange.BaseShaderRegister = 0u;
            srvRange.RegisterSpace = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_DESCRIPTOR_RANGE uavRange{};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 4u; // u0..u3
            uavRange.BaseShaderRegister = 0u;
            uavRange.RegisterSpace = 0u;
            uavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

            D3D12_ROOT_PARAMETER params[4]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor.ShaderRegister = 0u;
            params[0].Descriptor.RegisterSpace = 0u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1u;
            params[2].DescriptorTable.pDescriptorRanges = &uavRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            // Param[3]: Root SRV t3, space0 (gCsmLodTable for GPU 4-LOD selection; 0 heap slots).
            params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
            params[3].Descriptor.ShaderRegister = 3u;
            params[3].Descriptor.RegisterSpace = 0u;
            params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc{};
            rsDesc.NumParameters = 4u;
            rsDesc.pParameters = params;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_CsmIndirectRootSig", mRootSig))
            {
                mPipelineInitFailed = true;
                return false;
            }
        }

        bool onItsWay = false;
        auto makePso = [&](const char* cacheTag, const char* entryPoint, ID3D12PipelineState*& outPso) noexcept -> bool {
            if (outPso) return true;
            std::uint8_t* bytesPtr = nullptr;
            std::size_t bytesLen = 0u;
            if (!compileFn(dev, cacheTag, hlslSource, hlslLen, entryPoint, "cs_6_6", compileCtx, &bytesPtr, &bytesLen) ||
                !bytesPtr || bytesLen == 0u)
            {
                return false;
            }
            D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
            desc.pRootSignature = mRootSig;
            desc.CS = {bytesPtr, bytesLen};
            const auto pfnLoadOrCreate = sCsmComputePsoFactory.load(std::memory_order_acquire);
            HRESULT hrPso = E_FAIL;
            if (pfnLoadOrCreate)
            {
                wchar_t wideName[96]{};
                if (cacheTag)
                {
                    std::size_t wi = 0u;
                    while (cacheTag[wi] != '\0' && wi + 1u < sizeof(wideName) / sizeof(wideName[0]))
                    {
                        wideName[wi] = static_cast<wchar_t>(static_cast<unsigned char>(cacheTag[wi]));
                        ++wi;
                    }
                    wideName[wi] = L'\0';
                }
                hrPso = pfnLoadOrCreate(dev, wideName[0] ? wideName : L"csm_indirect_cs", desc, &outPso);
            }
            else
            {
                hrPso = dev->CreateComputePipelineState(
                    &desc,
                    __uuidof(ID3D12PipelineState),
                    reinterpret_cast<void**>(&outPso));
            }
            if (hrPso == E_PENDING)
            {
                onItsWay = true; // written down: this is asked again when it is made
                return true;
            }
            return SUCCEEDED(hrPso) && outPso != nullptr;
        };

        if (!makePso("wavec_csm_ind_classify_cs_v3", "CS_CsmClassify", mClassifyPso) ||
            !makePso("wavec_csm_ind_prefix_scan_cs_v1", "CS_CsmBucketPrefixScan", mPrefixScanPso) ||
            !makePso("wavec_csm_ind_emit_args_cs_v3", "CS_CsmEmitArgs", mEmitArgsPso))
        {
            mPipelineInitFailed = true;
            return false;
        }
        if (onItsWay) return false;

        if (mSrvDescStride == 0u)
        {
            mSrvDescStride = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }

        return isPipelineReady();
#else
        (void)dev; (void)hlslSource; (void)hlslLen; (void)compileFn; (void)compileCtx;
        return false;
#endif
    }

    void FiredodoD3D12CsmIndirectEngine::writeSlotDescriptors(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* unifiedSrvHeap,
        std::uint32_t unifiedSrvFrameStride,
        std::uint32_t unifiedSrvBaseOffset,
        std::uint32_t frameSlot,
        std::uint32_t drawCount,
        ID3D12Resource* gpuCullBoundsDefault) noexcept
    {
#if defined(_WIN32)
        if (!dev || !unifiedSrvHeap || mSrvDescStride == 0u) return;
        const std::uint32_t slot = frameSlot % 3u;
        const D3D12_CPU_DESCRIPTOR_HANDLE heapStart = unifiedSrvHeap->GetCPUDescriptorHandleForHeapStart();
        auto cpuAt = [&](std::uint32_t localOffset) noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
            D3D12_CPU_DESCRIPTOR_HANDLE h = heapStart;
            h.ptr += static_cast<SIZE_T>(slot * unifiedSrvFrameStride + unifiedSrvBaseOffset + localOffset) * mSrvDescStride;
            return h;
        };

        const std::uint32_t safeDrawElems = std::max<std::uint32_t>(1u, drawCount);
        const std::uint32_t maskRawUints = std::max<std::uint32_t>(1u, mDrawMasksCapDraws);
        const std::uint32_t grpRawUints = std::max<std::uint32_t>(kCsmBucketCount, mGroupCapGroups * kCsmBucketCount);
        const std::uint32_t argsRawUints = std::max<std::uint32_t>(6u, kCsmBucketCount * mMaxDrawsPerBucket * 6u);

        D3D12_SHADER_RESOURCE_VIEW_DESC boundsSrv{};
        boundsSrv.Format = DXGI_FORMAT_UNKNOWN;
        boundsSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        boundsSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        boundsSrv.Buffer.FirstElement = 0u;
        boundsSrv.Buffer.NumElements = safeDrawElems;
        boundsSrv.Buffer.StructureByteStride = sizeof(CsmCullBoundsView);

        D3D12_SHADER_RESOURCE_VIEW_DESC nullBoundsSrv = boundsSrv;
        nullBoundsSrv.Buffer.NumElements = 1u;

        auto makeRawSrv = [](std::uint32_t numUints) noexcept -> D3D12_SHADER_RESOURCE_VIEW_DESC {
            D3D12_SHADER_RESOURCE_VIEW_DESC d{};
            d.Format = DXGI_FORMAT_R32_TYPELESS;
            d.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            d.Buffer.FirstElement = 0u;
            d.Buffer.NumElements = std::max<std::uint32_t>(1u, numUints);
            d.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
            return d;
        };
        auto makeRawUav = [](std::uint32_t numUints) noexcept -> D3D12_UNORDERED_ACCESS_VIEW_DESC {
            D3D12_UNORDERED_ACCESS_VIEW_DESC d{};
            d.Format = DXGI_FORMAT_R32_TYPELESS;
            d.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            d.Buffer.FirstElement = 0u;
            d.Buffer.NumElements = std::max<std::uint32_t>(1u, numUints);
            d.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
            return d;
        };

        const auto nullRawSrv = makeRawSrv(1u);
        const auto nullRawUav = makeRawUav(1u);
        const auto maskSrv = makeRawSrv(maskRawUints);
        const auto maskUav = makeRawUav(maskRawUints);
        const auto grpSrv = makeRawSrv(grpRawUints);
        const auto grpUav = makeRawUav(grpRawUints);
        const auto cntUav = makeRawUav(kCsmCountsBufferBytes / 4u);
        const auto metaUav = makeRawUav(kCsmBucketMetaBufferBytes / 4u);
        const auto argsUav = makeRawUav(argsRawUints);

        // Block 0 (+0..+6): CS_CsmClassify (t0=bounds, u0=drawMasks, u1=groupCounts)
        dev->CreateShaderResourceView(gpuCullBoundsDefault, &boundsSrv, cpuAt(0u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, cpuAt(1u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, cpuAt(2u));
        dev->CreateUnorderedAccessView(mDrawMasksDefault, nullptr, &maskUav, cpuAt(3u));
        dev->CreateUnorderedAccessView(mGroupCountsDefault, nullptr, &grpUav, cpuAt(4u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, cpuAt(5u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, cpuAt(6u));

        // Block 1 (+7..+13): CS_CsmBucketPrefixScan (t2=groupCounts, u1=groupOffsets, u2=indirectCounts, u3=bucketMeta)
        dev->CreateShaderResourceView(nullptr, &nullBoundsSrv, cpuAt(7u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, cpuAt(8u));
        dev->CreateShaderResourceView(mGroupCountsDefault, &grpSrv, cpuAt(9u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, cpuAt(10u));
        dev->CreateUnorderedAccessView(mGroupOffsetsDefault, nullptr, &grpUav, cpuAt(11u));
        dev->CreateUnorderedAccessView(mIndirectCountsDefault, nullptr, &cntUav, cpuAt(12u));
        dev->CreateUnorderedAccessView(mBucketMetaDefault, nullptr, &metaUav, cpuAt(13u));

        // Block 2 (+14..+20): CS_CsmEmitArgs (t0=bounds, t1=drawMasks, t2=groupOffsets, u3=indirectArgs)
        dev->CreateShaderResourceView(gpuCullBoundsDefault, &boundsSrv, cpuAt(14u));
        dev->CreateShaderResourceView(mDrawMasksDefault, &maskSrv, cpuAt(15u));
        dev->CreateShaderResourceView(mGroupOffsetsDefault, &grpSrv, cpuAt(16u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, cpuAt(17u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, cpuAt(18u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, cpuAt(19u));
        dev->CreateUnorderedAccessView(mIndirectArgsDefault, nullptr, &argsUav, cpuAt(20u));
#else
        (void)dev; (void)frameSlot; (void)drawCount; (void)gpuCullBoundsDefault;
#endif
    }

    bool FiredodoD3D12CsmIndirectEngine::ensureFrameBuffers(
        ID3D12Device* dev,
        ID3D12DescriptorHeap* unifiedSrvHeap,
        std::uint32_t unifiedSrvFrameStride,
        std::uint32_t unifiedSrvBaseOffset,
        std::uint32_t frameSlot,
        std::uint32_t drawCount,
        std::uint32_t maxSingleBucketCandidates,
        ID3D12Resource* gpuCullBoundsDefault,
        CsmDeferredReleaseFn deferReleaseFn,
        void* deferReleaseCtx) noexcept
    {
#if defined(_WIN32)
        if (!dev || !unifiedSrvHeap || !gpuCullBoundsDefault || frameSlot >= 3u) return false;

        if (!mClassifyCbUpload[frameSlot])
        {
            if (!allocUploadBuffer(
                    dev,
                    sizeof(CsmClassifyCbCpu),
                    mClassifyCbUpload[frameSlot],
                    mClassifyCbMapped[frameSlot]))
            {
                return false;
            }
        }

        const std::uint32_t wantDraws = std::max<std::uint32_t>(
            1024u, (std::max<std::uint32_t>(1u, drawCount) + 1023u) & ~1023u);
        if (!mDrawMasksDefault || mDrawMasksCapDraws < wantDraws)
        {
            const std::uint32_t grownDraws = std::max<std::uint32_t>(wantDraws, mDrawMasksCapDraws * 2u);
            ID3D12Resource* newMasks = nullptr;
            if (!allocDefaultBuffer(
                    dev, static_cast<UINT64>(grownDraws) * 4ull,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newMasks))
            {
                return false;
            }
            retireOrReleaseResource(
                mDrawMasksDefault, static_cast<std::uint64_t>(mDrawMasksCapDraws) * 4ull,
                deferReleaseFn, deferReleaseCtx, false);
            mDrawMasksDefault = newMasks;
            mDrawMasksCapDraws = grownDraws;
            mDrawMasksState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        }

        const std::uint32_t wantGroups = std::max<std::uint32_t>(64u, (wantDraws + 63u) / 64u);
        if (!mGroupCountsDefault || !mGroupOffsetsDefault || mGroupCapGroups < wantGroups)
        {
            const std::uint32_t grownGroups = std::max<std::uint32_t>(wantGroups, mGroupCapGroups * 2u);
            const UINT64 groupBytes = static_cast<UINT64>(grownGroups) * kCsmBucketCount * 4ull;
            ID3D12Resource* newCnt = nullptr;
            ID3D12Resource* newOff = nullptr;
            if (!allocDefaultBuffer(dev, groupBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newCnt) ||
                !allocDefaultBuffer(dev, groupBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newOff))
            {
                if (newCnt) newCnt->Release();
                if (newOff) newOff->Release();
                return false;
            }
            const std::uint64_t oldGroupBytes = static_cast<std::uint64_t>(mGroupCapGroups) * kCsmBucketCount * 4ull;
            retireOrReleaseResource(mGroupCountsDefault, oldGroupBytes, deferReleaseFn, deferReleaseCtx, false);
            retireOrReleaseResource(mGroupOffsetsDefault, oldGroupBytes, deferReleaseFn, deferReleaseCtx, false);
            mGroupCountsDefault = newCnt;
            mGroupOffsetsDefault = newOff;
            mGroupCapGroups = grownGroups;
            mGroupCountsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
            mGroupOffsetsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        }

        if (!mIndirectCountsDefault)
        {
            if (!allocDefaultBuffer(
                    dev, kCsmCountsBufferBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, mIndirectCountsDefault))
            {
                return false;
            }
            mIndirectCountsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        }

        if (!mBucketMetaDefault)
        {
            if (!allocDefaultBuffer(
                    dev, kCsmBucketMetaBufferBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, mBucketMetaDefault))
            {
                return false;
            }
            mBucketMetaState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        }

        const std::uint32_t wantMaxPerBucket = std::max<std::uint32_t>(
            256u, (std::max<std::uint32_t>(1u, maxSingleBucketCandidates) + 255u) & ~255u);
        if (!mIndirectArgsDefault || mMaxDrawsPerBucket < wantMaxPerBucket)
        {
            const std::uint32_t grownMax = std::max<std::uint32_t>(wantMaxPerBucket, mMaxDrawsPerBucket * 2u);
            const UINT64 argsBytes =
                static_cast<UINT64>(kCsmBucketCount) * static_cast<UINT64>(grownMax) * kCsmIndirectCmdBytes;
            ID3D12Resource* newArgs = nullptr;
            if (!allocDefaultBuffer(dev, argsBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, newArgs))
            {
                return false;
            }
            const std::uint64_t oldArgsBytes =
                static_cast<std::uint64_t>(kCsmBucketCount) * mMaxDrawsPerBucket * kCsmIndirectCmdBytes;
            retireOrReleaseResource(mIndirectArgsDefault, oldArgsBytes, deferReleaseFn, deferReleaseCtx, false);
            mIndirectArgsDefault = newArgs;
            mMaxDrawsPerBucket = grownMax;
            mIndirectArgsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        }

        writeSlotDescriptors(dev, unifiedSrvHeap, unifiedSrvFrameStride, unifiedSrvBaseOffset, frameSlot, drawCount, gpuCullBoundsDefault);
        return true;
#else
        (void)dev; (void)unifiedSrvHeap; (void)unifiedSrvFrameStride; (void)unifiedSrvBaseOffset;
        (void)frameSlot; (void)drawCount; (void)maxSingleBucketCandidates;
        (void)gpuCullBoundsDefault; (void)deferReleaseFn; (void)deferReleaseCtx;
        return false;
#endif
    }

    bool FiredodoD3D12CsmIndirectEngine::dispatchClassifyAndEmit(
        const CsmIndirectDispatchInput& in,
        CsmDeferredReleaseFn deferReleaseFn,
        void* deferReleaseCtx,
        CsmIndirectDispatchStats& outStats) noexcept
    {
        outStats = CsmIndirectDispatchStats{};
        mDispatchedCurrentFrame = false;
#if defined(_WIN32)
        if (!isPipelineReady() || !in.dev || !in.cmdList || !in.unifiedSrvHeap || !in.gpuCullBoundsDefault || in.frameSlot >= 3u)
        {
            return false;
        }
        const std::uint32_t activeStatic = in.activeStaticCascadeMask & 0x0Fu;
        const std::uint32_t activeDynamic = in.activeDynamicCascadeMask & 0x0Fu;
        if (in.drawCount == 0u || (activeStatic == 0u && activeDynamic == 0u))
        {
            return true;
        }

        if (!ensureFrameBuffers(
                in.dev,
                in.unifiedSrvHeap,
                in.unifiedSrvFrameStride,
                in.unifiedSrvBaseOffset,
                in.frameSlot,
                in.drawCount,
                in.maxSingleBucketCandidates,
                in.gpuCullBoundsDefault,
                deferReleaseFn,
                deferReleaseCtx))
        {
            return false;
        }

        CsmClassifyCbCpu cb{};
        fillCsmClassifyCb(
            cb,
            in.csmViewProj,
            in.drawCount,
            mMaxDrawsPerBucket,
            in.denseClubShadowScene,
            in.staticBuffersReady,
            in.dynamicBuffersReady,
            in.gpuSkinnedBuffersReady,
            in.allowAlphaMaskPso,
            activeStatic,
            activeDynamic);
        const bool csmStaticInstOn = firedodo_d3d12_static_instancing::staticInstancingEnabled();
        if (csmStaticInstOn)
        {
            cb.flags |= firedodo_d3d12_pos_shadow_vb::kCsmClassifyFlagStaticInstancing;
            firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.csmGpuInstDispatches.fetch_add(1u, std::memory_order_relaxed);
        }
        firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.csmGpuIndirectDispatches.fetch_add(1u, std::memory_order_relaxed);
        if (in.denseClubShadowScene)
        {
            firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.csmGpuDenseClubDispatches.fetch_add(1u, std::memory_order_relaxed);
        }
        const auto& sceneBridge = firedodo_d3d12_gpu_scene::activeCsmPersistentSceneBridge();
        std::memcpy(&cb.padTail[0], sceneBridge.cameraOriginWorld, sizeof(sceneBridge.cameraOriginWorld));
        std::memcpy(&cb.padTail[3], &sceneBridge.lodFactor, sizeof(sceneBridge.lodFactor));
        cb.padTail[4] = sceneBridge.persistentFlags;
        std::memcpy(mClassifyCbMapped[in.frameSlot], &cb, sizeof(cb));

        const UINT numGroups = static_cast<UINT>((in.drawCount + 63u) / 64u);
        const std::uint32_t slot = in.frameSlot % 3u;
        const D3D12_GPU_DESCRIPTOR_HANDLE heapGpuStart = in.unifiedSrvHeap->GetGPUDescriptorHandleForHeapStart();
        auto gpuAt = [&](std::uint32_t localOffset) noexcept -> D3D12_GPU_DESCRIPTOR_HANDLE {
            D3D12_GPU_DESCRIPTOR_HANDLE h = heapGpuStart;
            h.ptr += static_cast<UINT64>(slot * in.unifiedSrvFrameStride + in.unifiedSrvBaseOffset + localOffset) * mSrvDescStride;
            return h;
        };

        // Transition all working buffers -> UNORDERED_ACCESS (only emitting barriers for state changes).
        D3D12_RESOURCE_BARRIER toUav[6]{};
        UINT toUavCount = 0u;
        auto pushTransition = [&](ID3D12Resource* res, std::uint32_t& trackedState, D3D12_RESOURCE_STATES dst) noexcept {
            const auto cur = static_cast<D3D12_RESOURCE_STATES>(trackedState);
            if (cur != dst)
            {
                toUav[toUavCount++] = makeBufTransition(res, cur, dst);
                trackedState = static_cast<std::uint32_t>(dst);
            }
        };
        pushTransition(mDrawMasksDefault, mDrawMasksState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        pushTransition(mGroupCountsDefault, mGroupCountsState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        pushTransition(mGroupOffsetsDefault, mGroupOffsetsState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        pushTransition(mIndirectCountsDefault, mIndirectCountsState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (static_cast<D3D12_RESOURCE_STATES>(mBucketMetaState) == D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
        {
            D3D12_RESOURCE_BARRIER uavBar{};
            uavBar.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
            uavBar.UAV.pResource = mBucketMetaDefault;
            toUav[toUavCount++] = uavBar;
        }
        else
        {
            pushTransition(mBucketMetaDefault, mBucketMetaState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        }
        pushTransition(mIndirectArgsDefault, mIndirectArgsState, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (toUavCount > 0u)
        {
            in.cmdList->ResourceBarrier(toUavCount, toUav);
            ++outStats.barrierCalls;
            outStats.transitionsCount += toUavCount;
        }

        in.cmdList->SetComputeRootSignature(mRootSig);
        in.cmdList->SetComputeRootConstantBufferView(0u, mClassifyCbUpload[in.frameSlot]->GetGPUVirtualAddress());
        in.cmdList->SetComputeRootShaderResourceView(
            3u,
            sceneBridge.lodTableDefault
                ? sceneBridge.lodTableDefault->GetGPUVirtualAddress()
                : in.gpuCullBoundsDefault->GetGPUVirtualAddress());

        // Stage 1: CS_CsmClassify
        in.cmdList->SetPipelineState(mClassifyPso);
        ++outStats.psoSwitches;
        in.cmdList->SetComputeRootDescriptorTable(1u, gpuAt(0u));
        in.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(3u));
        outStats.rootDescTables += 2u;
        in.cmdList->Dispatch(numGroups, 1u, 1u);

        D3D12_RESOURCE_BARRIER clsToScan[2] = {
            makeBufTransition(
                mDrawMasksDefault,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            makeBufTransition(
                mGroupCountsDefault,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
        mDrawMasksState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        mGroupCountsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        in.cmdList->ResourceBarrier(2u, clsToScan);
        ++outStats.barrierCalls;
        outStats.transitionsCount += 2u;

        // Stage 2: CS_CsmBucketPrefixScan (32 buckets in parallel, 256 threads/group)
        in.cmdList->SetPipelineState(mPrefixScanPso);
        ++outStats.psoSwitches;
        in.cmdList->SetComputeRootDescriptorTable(1u, gpuAt(7u));
        in.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(10u));
        outStats.rootDescTables += 2u;
        in.cmdList->Dispatch(kCsmBucketCount, 1u, 1u);

        D3D12_RESOURCE_BARRIER scanToEmit = makeBufTransition(
            mGroupOffsetsDefault,
            D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        mGroupOffsetsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        in.cmdList->ResourceBarrier(1u, &scanToEmit);
        ++outStats.barrierCalls;
        ++outStats.transitionsCount;

        // Stage 3: CS_CsmEmitArgs
        in.cmdList->SetPipelineState(mEmitArgsPso);
        ++outStats.psoSwitches;
        in.cmdList->SetComputeRootDescriptorTable(1u, gpuAt(14u));
        in.cmdList->SetComputeRootDescriptorTable(2u, gpuAt(17u));
        outStats.rootDescTables += 2u;
        in.cmdList->Dispatch(numGroups, 1u, 1u);

        // Transition indirect counts + indirect args -> INDIRECT_ARGUMENT (shared read-only across parallel worker CLs).
        D3D12_RESOURCE_BARRIER emitToArgs[2] = {
            makeBufTransition(
                mIndirectCountsDefault,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT),
            makeBufTransition(
                mIndirectArgsDefault,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)};
        mIndirectCountsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        mIndirectArgsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
        in.cmdList->ResourceBarrier(2u, emitToArgs);
        ++outStats.barrierCalls;
        outStats.transitionsCount += 2u;

        mDispatchedCurrentFrame = true;
        outStats.dispatched = true;
        return true;
#else
        (void)in; (void)deferReleaseFn; (void)deferReleaseCtx;
        return false;
#endif
    }

    void FiredodoD3D12CsmIndirectEngine::recordCascadeExecuteIndirect(
        const CsmIndirectRecordInput& in,
        CsmIndirectRecordStats& outStats) const noexcept
    {
        outStats = CsmIndirectRecordStats{};
#if defined(_WIN32)
        if (!mDispatchedCurrentFrame ||
            !in.cmdList ||
            !in.indirectCmdSig ||
            !mIndirectArgsDefault ||
            !mIndirectCountsDefault ||
            mMaxDrawsPerBucket == 0u ||
            in.cascadeIndex >= kCsmCascadeCount)
        {
            return;
        }

        const bool wantStaticLane = (in.maxArenaMode >= 1);
        const bool wantDynamicLanes = (in.minArenaMode <= 0);
        const bool staticBakeOnly = (in.minArenaMode == 1 && in.maxArenaMode == 1);

        // Lane order per PSO: StaticBaked (when enabled), then GpuSkinned, StaticEffectiveDynamic, DynamicArena.
        std::uint32_t lanes[4]{};
        std::uint32_t laneCount = 0u;
        if (wantStaticLane)
        {
            lanes[laneCount++] = static_cast<std::uint32_t>(CsmBucketLane::StaticBaked);
        }
        if (wantDynamicLanes)
        {
            lanes[laneCount++] = static_cast<std::uint32_t>(CsmBucketLane::GpuSkinnedArena);
            lanes[laneCount++] = static_cast<std::uint32_t>(CsmBucketLane::StaticEffectiveDynamic);
            lanes[laneCount++] = static_cast<std::uint32_t>(CsmBucketLane::DynamicArena);
        }

        ID3D12PipelineState* currentPso = nullptr;
        int boundArena = -1;

        for (std::uint32_t psoKind = 0u; psoKind < kCsmPsoCount; ++psoKind)
        {
            ID3D12PipelineState* targetPso = (psoKind == 1u) ? in.shadowAlphaMaskPso : in.shadowOpaquePso;
            if (!targetPso) continue;

            for (std::uint32_t li = 0u; li < laneCount; ++li)
            {
                const std::uint32_t lane = lanes[li];
                const std::uint32_t bucket = csmBucketIndex(lane, in.cascadeIndex, psoKind);
                const std::uint32_t candCount = in.lanePsoCascadeCandidateCounts
                    ? in.lanePsoCascadeCandidateCounts[bucket]
                    : (in.lanePsoCandidateCounts
                           ? in.lanePsoCandidateCounts[(lane * 2u) + psoKind]
                           : mMaxDrawsPerBucket);
                if (candCount == 0u) continue;

                const int arenaMode = (lane == static_cast<std::uint32_t>(CsmBucketLane::GpuSkinnedArena))
                    ? 2
                    : ((lane == static_cast<std::uint32_t>(CsmBucketLane::DynamicArena)) ? 0 : 1);
                if (arenaMode == 2 && (!in.gpuSkinnedBuffersReady || !in.gpuSkinnedVbv || !in.gpuRiggedIbv)) continue;
                if (arenaMode == 1 && (!in.staticBuffersReady || !in.staticVbv || !in.staticIbv)) continue;
                if (arenaMode == 0 && (!in.dynamicBuffersReady || !in.dynamicVbv || !in.dynamicIbv)) continue;

                ID3D12PipelineState* lanePso = targetPso;
                // Two-sided parts of the still lane are drawn once more by the caller; the other lanes are not.
                if (psoKind == 0u && lane != static_cast<std::uint32_t>(CsmBucketLane::StaticBaked) &&
                    in.shadowOpaqueDoubleSidedPso)
                {
                    lanePso = in.shadowOpaqueDoubleSidedPso;
                }

                if (currentPso != lanePso)
                {
                    in.cmdList->SetPipelineState(lanePso);
                    currentPso = lanePso;
                    ++outStats.psoSwitches;
                }
                const bool usePosOnlyStaticVbv = (arenaMode == 1 && psoKind == 0u && in.staticPosVbv != nullptr);
                const int bindKey = usePosOnlyStaticVbv ? 3 : arenaMode;
                if (boundArena != bindKey)
                {
                    const D3D12_VERTEX_BUFFER_VIEW* vbv = (arenaMode == 2)
                        ? in.gpuSkinnedVbv
                        : (arenaMode == 1 ? (usePosOnlyStaticVbv ? in.staticPosVbv : in.staticVbv) : in.dynamicVbv);
                    const D3D12_INDEX_BUFFER_VIEW* ibv = (arenaMode == 2)
                        ? in.gpuRiggedIbv
                        : (arenaMode == 1 ? in.staticIbv : in.dynamicIbv);
                    in.cmdList->IASetVertexBuffers(0u, 1u, vbv);
                    in.cmdList->IASetIndexBuffer(ibv);
                    boundArena = bindKey;
                    if (usePosOnlyStaticVbv)
                    {
                        firedodo_d3d12_pos_shadow_vb::sPosShadowTelemetry.posShadowBinds.fetch_add(1u, std::memory_order_relaxed);
                    }
                }

                const std::uint32_t maxCmds = std::min<std::uint32_t>(candCount, mMaxDrawsPerBucket);
                const UINT64 argOffset =
                    static_cast<UINT64>(bucket) * static_cast<UINT64>(mMaxDrawsPerBucket) * kCsmIndirectCmdBytes;
                const UINT64 countOffset = static_cast<UINT64>(bucket) * sizeof(std::uint32_t);

                in.cmdList->ExecuteIndirect(
                    in.indirectCmdSig,
                    maxCmds,
                    mIndirectArgsDefault,
                    argOffset,
                    mIndirectCountsDefault,
                    countOffset);

                ++outStats.indirectBucketsDrawn;
                outStats.shadowDraws += maxCmds;
                if (staticBakeOnly)
                {
                    ++outStats.csmStaticIndirectBatches;
                    outStats.csmStaticIndirectDraws += maxCmds;
                }
                if (in.countDynamicOverlay)
                {
                    outStats.csmDynamicOverlayDraws += maxCmds;
                }
            }
        }
#else
        (void)in;
#endif
    }

    void FiredodoD3D12CsmIndirectEngine::shrinkIfIdle(
        std::uint32_t curDrawCount,
        std::uint32_t curMaxCandidates,
        bool forceTrim,
        CsmDeferredReleaseFn deferReleaseFn,
        void* deferReleaseCtx) noexcept
    {
#if defined(_WIN32)
        const std::uint64_t argsBytes =
            static_cast<std::uint64_t>(kCsmBucketCount) * mMaxDrawsPerBucket * kCsmIndirectCmdBytes;
        const bool oversized =
            (mIndirectArgsDefault != nullptr &&
             argsBytes >= kMinShrinkableArgsBytes &&
             curMaxCandidates * 4u < mMaxDrawsPerBucket) ||
            (mDrawMasksDefault != nullptr &&
             mDrawMasksCapDraws >= 16384u &&
             curDrawCount * 4u < mDrawMasksCapDraws);

        if (!oversized && !forceTrim)
        {
            mLowDemandFrames = 0u;
            return;
        }
        if (!forceTrim)
        {
            ++mLowDemandFrames;
            if (mLowDemandFrames < kIdleShrinkFramesThreshold)
            {
                return;
            }
        }
        mLowDemandFrames = 0u;
        releaseTargets(deferReleaseFn, deferReleaseCtx, false);
#else
        (void)curDrawCount; (void)curMaxCandidates; (void)forceTrim;
        (void)deferReleaseFn; (void)deferReleaseCtx;
#endif
    }

    void FiredodoD3D12CsmIndirectEngine::releaseTargets(
        CsmDeferredReleaseFn deferReleaseFn,
        void* deferReleaseCtx,
        bool immediate) noexcept
    {
        mDispatchedCurrentFrame = false;
        mLowDemandFrames = 0u;
#if defined(_WIN32)
        retireOrReleaseResource(
            mDrawMasksDefault, static_cast<std::uint64_t>(mDrawMasksCapDraws) * 4ull,
            deferReleaseFn, deferReleaseCtx, immediate);
        mDrawMasksCapDraws = 0u;
        mDrawMasksState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);

        const std::uint64_t grpBytes = static_cast<std::uint64_t>(mGroupCapGroups) * kCsmBucketCount * 4ull;
        retireOrReleaseResource(mGroupCountsDefault, grpBytes, deferReleaseFn, deferReleaseCtx, immediate);
        retireOrReleaseResource(mGroupOffsetsDefault, grpBytes, deferReleaseFn, deferReleaseCtx, immediate);
        mGroupCapGroups = 0u;
        mGroupCountsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);
        mGroupOffsetsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);

        retireOrReleaseResource(
            mIndirectCountsDefault, kCsmCountsBufferBytes, deferReleaseFn, deferReleaseCtx, immediate);
        mIndirectCountsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);

        retireOrReleaseResource(
            mBucketMetaDefault, kCsmBucketMetaBufferBytes, deferReleaseFn, deferReleaseCtx, immediate);
        mBucketMetaState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);

        const std::uint64_t argsBytes =
            static_cast<std::uint64_t>(kCsmBucketCount) * mMaxDrawsPerBucket * kCsmIndirectCmdBytes;
        retireOrReleaseResource(mIndirectArgsDefault, argsBytes, deferReleaseFn, deferReleaseCtx, immediate);
        mMaxDrawsPerBucket = 0u;
        mIndirectArgsState = static_cast<std::uint32_t>(D3D12_RESOURCE_STATE_COMMON);

        if (immediate)
        {
            for (std::uint32_t i = 0u; i < 3u; ++i)
            {
                if (mClassifyCbUpload[i])
                {
                    if (mClassifyCbMapped[i])
                    {
                        mClassifyCbUpload[i]->Unmap(0u, nullptr);
                        mClassifyCbMapped[i] = nullptr;
                    }
                    mClassifyCbUpload[i]->Release();
                    mClassifyCbUpload[i] = nullptr;
                }
            }
            mSrvDescStride = 0u;
            if (mClassifyPso) { mClassifyPso->Release(); mClassifyPso = nullptr; }
            if (mPrefixScanPso) { mPrefixScanPso->Release(); mPrefixScanPso = nullptr; }
            if (mEmitArgsPso) { mEmitArgsPso->Release(); mEmitArgsPso = nullptr; }
            if (mRootSig) { mRootSig->Release(); mRootSig = nullptr; }
            mPipelineInitFailed = false;
            mBoundDevice = nullptr;
        }
#else
        (void)deferReleaseFn; (void)deferReleaseCtx; (void)immediate;
#endif
    }

    void releaseD3D12ResourceSafe(ID3D12Resource* res) noexcept
    {
#if defined(_WIN32)
        if (res) res->Release();
#else
        (void)res;
#endif
    }

#if defined(_WIN32)
    void setCsmIndirectComputePsoFactory(PfnCsmLoadOrCreateComputePso fn) noexcept
    {
        sCsmComputePsoFactory.store(fn, std::memory_order_release);
    }
#endif

    FiredodoD3D12CsmIndirectEngine& globalCsmIndirectEngine() noexcept
    {
        static FiredodoD3D12CsmIndirectEngine sEngine;
        return sEngine;
    }
} // namespace firedodo_d3d12_csm_indirect
