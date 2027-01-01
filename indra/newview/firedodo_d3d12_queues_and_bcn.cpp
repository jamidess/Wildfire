// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_queues_and_bcn.cpp
 * @brief Command queue sync, async copy/scene compute, GPU-BCn pipeline, and login warmup (M3a).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_queues_and_bcn_internal.h"
#include "firedodo_d3d12_pso_library_internal.h"
#include "firedodo_d3d12_bcn_disk_cache_internal.h"
#include "firedodo_d3d12_ui_engine_internal.h"
#include "firedodo_d3d12_nextgen_targets_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_step2a_raw_admission_profile.h"
#include "firedodo_rgba_alpha_probe.h"
#include "llviewertexture.h"
#include "lldir.h"
#include "llframetimer.h"
#include "llerror.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <unordered_map>
#include <vector>

extern bool firedodoCompileD3D12HlslBytecode(
    ID3D12Device* device,
    const char* virtualName,
    const char* hlslSource,
    std::size_t hlslLength,
    const char* entryPoint,
    const char* targetStage,
    bool preferSm66Dxil,
    std::vector<std::uint8_t>& outBytecode) noexcept;
extern const char* firedodoGetGpuBcnMipAndCompressComputeHlsl() noexcept;
extern const char* firedodoGetDlssReactiveMaskComputeHlsl() noexcept;
extern const char* firedodoGetDxrDenoiseHlsl() noexcept;
extern const char* firedodoGetDxrHdrReflectionCompositeHlsl() noexcept;
extern const char* firedodoGetNativeContactShadowsComputeHlsl() noexcept;
extern const char* firedodoGetNativeTaaResolveComputeHlsl() noexcept;
extern const char* firedodoGetScreenSpaceSunShadowComputeHlsl() noexcept;

namespace firedodo_d3d12_cutover
{
    namespace
    {
        // What the first pictures of the world take the longest to make. Only the shaders are made ahead: the
        // places that use them (firedodo_d3d12_nextgen_targets.cpp, by the same names) find them in the cache.
        struct WorldShader
        {
            const char* cacheKey;
            const char* (*source)() noexcept;
            const char* entry;
            const char* stage;
        };
        constexpr WorldShader kWorldShaders[] = {
            {"native_screen_sun_shadow_cs_v21", &firedodoGetScreenSpaceSunShadowComputeHlsl, "CSScreenSpaceSunShadowMaskMain", "cs"},
            {"dxr_denoise_atrous_cs_v25", &firedodoGetDxrDenoiseHlsl, "CSDxrDenoiseAtrousMain", "cs"},
            {"dxr_denoise_atrous_step2_lds_cs_v10", &firedodoGetDxrDenoiseHlsl, "CSDxrDenoiseAtrousStep2LdsMain", "cs"},
            {"dxr_denoise_temporal_cs_v26", &firedodoGetDxrDenoiseHlsl, "CSDxrDenoiseTemporalMain", "cs"},
            {"dxr_denoise_atrous_step1_lds_cs_v10", &firedodoGetDxrDenoiseHlsl, "CSDxrDenoiseAtrousStep1LdsMain", "cs"},
            {"dxr_denoise_fast_copy_cs_v2", &firedodoGetDxrDenoiseHlsl, "CSDxrDenoiseFastCopyMain", "cs"},
            {"dxr_denoise_reset_indirect_cs_v1", &firedodoGetDxrDenoiseHlsl, "CSDxrDenoiseResetIndirectMain", "cs"},
            {"dxr_hdr_refl_comp_ps_v21", &firedodoGetDxrHdrReflectionCompositeHlsl, "PSDxrHdrComposite", "ps"},
            {"dxr_hdr_refl_comp_vs_v2", &firedodoGetDxrHdrReflectionCompositeHlsl, "VSDxrHdrCompositeFullScreen", "vs"},
            {"native_taa_resolve_cs_v3", &firedodoGetNativeTaaResolveComputeHlsl, "CSNativeTaaResolveMain", "cs"},
            {"native_contact_shadows_cs_v6", &firedodoGetNativeContactShadowsComputeHlsl, "CSContactShadowsMain", "cs"},
        };
    } // namespace

    bool waitForDirectNativeFenceLocked(
        ID3D12Fence* fence,
        HANDLE fenceEvent,
        U64 targetValue,
        const char* phase) noexcept
    {
        U64 completedValue = fence ? fence->GetCompletedValue() : 0u;
        if (targetValue == 0u && completedValue != UINT64_MAX)
        {
            return true;
        }
        if (fence && completedValue != UINT64_MAX && completedValue >= targetValue)
        {
            return true;
        }

        HRESULT eventResult = E_FAIL;
        DWORD waitResult = WAIT_FAILED;
        if (fence && fenceEvent && completedValue != UINT64_MAX)
        {
            eventResult = fence->SetEventOnCompletion(targetValue, fenceEvent);
            if (SUCCEEDED(eventResult))
            {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
                DWORD remainingMs = 2000u;
                for (;;)
                {
                    waitResult = WaitForSingleObject(fenceEvent, remainingMs);
                    completedValue = fence->GetCompletedValue();
                    if (completedValue == UINT64_MAX ||
                        (waitResult != WAIT_OBJECT_0 && waitResult != WAIT_TIMEOUT)) break;
                    if (completedValue >= targetValue) return true;
                    if (waitResult == WAIT_TIMEOUT) break;

                    // A previously timed-out registration can signal the shared auto-reset event.
                    // Keep the current registration and consume stale wakes within this deadline.
                    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                        deadline - std::chrono::steady_clock::now()).count();
                    if (remaining <= 0)
                    {
                        waitResult = WAIT_TIMEOUT;
                        break;
                    }
                    remainingMs = static_cast<DWORD>(remaining);
                }
            }
        }

        // An event wakeup alone does not prove completion, and UINT64_MAX means device removal.
        static LLFrameTimer reportTimer;
        static bool reported = false;
        if (!reported || reportTimer.getElapsedTimeF32() >= 10.f)
        {
            LL_WARNS("Firedodo") << "D3D12FenceBlocked phase=" << phase
                << " target=" << targetValue << " completed=" << completedValue
                << " eventHr=" << eventResult << " waitResult=" << waitResult
                << " deviceRemoved=" << (completedValue == UINT64_MAX)
                << LL_ENDL;
            reported = true;
            reportTimer.reset();
        }
        return false;
    }

    bool isNativeD3D12DeviceRemoved(ID3D12Device* device, ID3D12Fence* fence) noexcept
    {
        return (fence && fence->GetCompletedValue() == UINT64_MAX) ||
            (device && FAILED(device->GetDeviceRemovedReason()));
    }

    bool drainNativeD3D12Queue(ID3D12Device* device, ID3D12CommandQueue* queue,
        ID3D12Fence* fence, HANDLE fenceEvent, U64& fenceValue,
        const char* phase, bool allowRemovedDevice) noexcept
    {
        if (isNativeD3D12DeviceRemoved(device, fence)) return allowRemovedDevice;
        // Partial initialization has no submitted work before a fence exists.
        if (!queue || !fence) return fenceValue == 0u;
        if (fenceValue >= UINT64_MAX - 1u) return false;
        const U64 tailValue = ++fenceValue;
        const HRESULT signalResult = queue->Signal(fence, tailValue);
        if (FAILED(signalResult))
        {
            static LLFrameTimer reportTimer;
            static bool reported = false;
            if (!reported || reportTimer.getElapsedTimeF32() >= 10.f)
            {
                LL_WARNS("Firedodo") << "D3D12FenceSignalBlocked phase=" << phase
                    << " target=" << tailValue << " signalHr=" << signalResult
                    << " deviceRemoved=" << isNativeD3D12DeviceRemoved(device, fence) << LL_ENDL;
                reported = true;
                reportTimer.reset();
            }
            return allowRemovedDevice && isNativeD3D12DeviceRemoved(device, fence);
        }
        if (waitForDirectNativeFenceLocked(fence, fenceEvent, tailValue, phase)) return true;
        return allowRemovedDevice && isNativeD3D12DeviceRemoved(device, fence);
    }

    bool drainDirectNativeAsyncCopyQueueLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* phase,
        bool allowRemovedDevice) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.copyQueue || !ng.copyFence) return true;
        return drainNativeD3D12Queue(
            st.directPresentDevice ? st.directPresentDevice : ng.copyDevice,
            ng.copyQueue,
            ng.copyFence,
            ng.copyFenceEvent,
            ng.copyFenceValue,
            phase,
            allowRemovedDevice);
    }

    void releaseDirectNativeAsyncCopyQueueLocked() noexcept
    {
        auto& ng = nextGenState();
        if (ng.copyCmdList)
        {
            if (ng.copyCmdListOpen)
            {
                (void)ng.copyCmdList->Close();
                ng.copyCmdListOpen = false;
            }
            ng.copyCmdList->Release();
            ng.copyCmdList = nullptr;
        }
        ng.copyCmdListOpen = false;
        for (int i = 0; i < 3; ++i)
        {
            ng.copySlotFenceValues[i] = 0u;
            if (ng.copyCmdAlloc[i])
            {
                ng.copyCmdAlloc[i]->Release();
                ng.copyCmdAlloc[i] = nullptr;
            }
        }
        if (ng.copyTsQueryHeap)
        {
            ng.copyTsQueryHeap->Release();
            ng.copyTsQueryHeap = nullptr;
        }
        if (ng.copyTsReadback)
        {
            ng.copyTsReadback->Release();
            ng.copyTsReadback = nullptr;
        }
        ng.copyTsFreq = 0u;
        for (int i = 0; i < 3; ++i)
        {
            ng.copyTsValidMask[i] = 0u;
        }
        ng.copyClockCal = firedodo_d3d12_caps::QueueClockCalibration{};
        if (ng.copyQueue)
        {
            ng.copyQueue->Release();
            ng.copyQueue = nullptr;
        }
        if (ng.copyFence)
        {
            ng.copyFence->Release();
            ng.copyFence = nullptr;
        }
        if (ng.copyFenceEvent)
        {
            CloseHandle(ng.copyFenceEvent);
            ng.copyFenceEvent = nullptr;
        }
        ng.copyDevice = nullptr;
        ng.copyFenceValue = 0u;
    }

    bool ensureDirectNativeAsyncCopyReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u) return false;
        auto& ng = nextGenState();
        if (ng.copyDevice && ng.copyDevice != dev)
        {
            (void)drainDirectNativeAsyncCopyQueueLocked(st, "copy-device-switch", true);
            releaseDirectNativeAsyncCopyQueueLocked();
        }
        if (!ng.copyQueue)
        {
            D3D12_COMMAND_QUEUE_DESC qDesc = {};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_COPY;
            qDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
            qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
            qDesc.NodeMask = 0u;
            if (FAILED(dev->CreateCommandQueue(
                    &qDesc, __uuidof(ID3D12CommandQueue),
                    reinterpret_cast<void**>(&ng.copyQueue))) || !ng.copyQueue)
            {
                releaseDirectNativeAsyncCopyQueueLocked();
                return false;
            }
            (void)ng.copyQueue->SetName(L"Firedodo_AsyncCopyQueue");
            ng.copyDevice = dev;
            const auto caps = firedodo_d3d12_caps::queryD3D12CapsForDevice(dev);
            if (caps.copyQueueTimestampQueriesSupported)
            {
                UINT64 cFreq = 0u;
                if (SUCCEEDED(ng.copyQueue->GetTimestampFrequency(&cFreq)) && cFreq > 0u)
                {
                    ng.copyTsFreq = cFreq;
                }
                if (ng.copyTsFreq > 0u && !ng.copyTsQueryHeap)
                {
                    D3D12_QUERY_HEAP_DESC qh{};
                    qh.Type = D3D12_QUERY_HEAP_TYPE_COPY_QUEUE_TIMESTAMP;
                    qh.Count = 3u * DirectNativeNextGenState::kCopyTsSlotsPerFrame;
                    qh.NodeMask = 0u;
                    if (SUCCEEDED(dev->CreateQueryHeap(
                            &qh, __uuidof(ID3D12QueryHeap),
                            reinterpret_cast<void**>(&ng.copyTsQueryHeap))) && ng.copyTsQueryHeap)
                    {
                        (void)ng.copyTsQueryHeap->SetName(L"Firedodo_CopyTsQueryHeap");
                    }
                }
                if (ng.copyTsQueryHeap && !ng.copyTsReadback)
                {
                    D3D12_HEAP_PROPERTIES rbHeap{};
                    rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                    rbHeap.CreationNodeMask = 1u;
                    rbHeap.VisibleNodeMask = 1u;
                    D3D12_RESOURCE_DESC rbDesc{};
                    rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                    rbDesc.Width = 3u * static_cast<UINT64>(DirectNativeNextGenState::kCopyTsSlotsPerFrame) * sizeof(UINT64);
                    rbDesc.Height = 1u;
                    rbDesc.DepthOrArraySize = 1;
                    rbDesc.MipLevels = 1;
                    rbDesc.Format = DXGI_FORMAT_UNKNOWN;
                    rbDesc.SampleDesc.Count = 1u;
                    rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                    if (SUCCEEDED(dev->CreateCommittedResource(
                            &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                            D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                            __uuidof(ID3D12Resource),
                            reinterpret_cast<void**>(&ng.copyTsReadback))) && ng.copyTsReadback)
                    {
                        (void)ng.copyTsReadback->SetName(L"Firedodo_CopyTsReadback");
                    }
                }
            }
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.copyCmdAlloc[i])
            {
                if (FAILED(dev->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_COPY,
                        __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&ng.copyCmdAlloc[i]))) || !ng.copyCmdAlloc[i])
                {
                    releaseDirectNativeAsyncCopyQueueLocked();
                    return false;
                }
            }
        }
        if (!ng.copyCmdList)
        {
            if (FAILED(dev->CreateCommandList(
                    0u, D3D12_COMMAND_LIST_TYPE_COPY, ng.copyCmdAlloc[0], nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&ng.copyCmdList))) || !ng.copyCmdList)
            {
                releaseDirectNativeAsyncCopyQueueLocked();
                return false;
            }
            (void)ng.copyCmdList->Close();
            ng.copyCmdListOpen = false;
        }
        if (!ng.copyFence)
        {
            if (FAILED(dev->CreateFence(
                    0u, D3D12_FENCE_FLAG_NONE,
                    __uuidof(ID3D12Fence),
                    reinterpret_cast<void**>(&ng.copyFence))) || !ng.copyFence)
            {
                releaseDirectNativeAsyncCopyQueueLocked();
                return false;
            }
            (void)ng.copyFence->SetName(L"Firedodo_AsyncCopyFence");
            ng.copyFenceValue = 0u;
        }
        if (!ng.copyFenceEvent)
        {
            ng.copyFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!ng.copyFenceEvent)
            {
                releaseDirectNativeAsyncCopyQueueLocked();
                return false;
            }
        }
        if (ng.copyCmdListOpen)
        {
            (void)ng.copyCmdList->Close();
            ng.copyCmdListOpen = false;
        }
        if (ng.copySlotFenceValues[slot] > 0u &&
            !waitForDirectNativeFenceLocked(
                ng.copyFence, ng.copyFenceEvent, ng.copySlotFenceValues[slot], "async-copy-slot"))
        {
            return false;
        }
        if (FAILED(ng.copyCmdAlloc[slot]->Reset()) ||
            FAILED(ng.copyCmdList->Reset(ng.copyCmdAlloc[slot], nullptr)))
        {
            ng.copyCmdListOpen = false;
            return false;
        }
        ng.copyCmdListOpen = true;
        ng.copyTsValidMask[slot] = 0u;
        if (ng.copyTsQueryHeap && ng.copyTsReadback)
        {
            ng.copyCmdList->EndQuery(
                ng.copyTsQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * DirectNativeNextGenState::kCopyTsSlotsPerFrame + 0u);
        }
        return true;
    }

    // =========================================================================
    // Phase 11 Domain 2: Dedicated GPU Compute BCn Mip + BC1/BC3/BC5 Pipeline
    // =========================================================================

    bool gpuBcnEnabled() noexcept
    {
        static const int sCached = []() noexcept -> int {
            char buf[32] = {};
            const DWORD n = GetEnvironmentVariableA("FIREDODO_D3D12_GPU_BCN", buf, sizeof(buf));
            if (n > 0u && n < sizeof(buf))
            {
                if (buf[0] == '0' || buf[0] == 'f' || buf[0] == 'F' || buf[0] == 'n' || buf[0] == 'N')
                    return 0;
                return 1;
            }
            return 1;
        }();
        return sCached != 0;
    }



    bool gpuBcnMediaSourceShape(U32 width, U32 height) noexcept
    {
        if (width == kGpuBcnMediaMinExtent && height == kGpuBcnMediaMinExtent) return true;
        if (std::min(width, height) < kGpuBcnMediaMinExtent ||
            std::max(width, height) > kGpuBcnMediaTrialMaxExtent ||
            (width & (width - 1u)) != 0u || (height & (height - 1u)) != 0u) return false;
        static const bool enabled = [] {
            const char* value = std::getenv("FIREDODO_D3D12_TRIAL_RESIDENT_BC1_MEDIA_LAYOUT");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        return enabled;
    }

    U32 gpuBcnMediaFullMipCount(U32 width, U32 height) noexcept
    {
        U32 mips = 0u;
        for (U32 side = std::max(width, height); side > 0u; side >>= 1u) ++mips;
        return mips;
    }

    // Registry writes, lookups and cleanup are under the world registry mutex.
    static std::unordered_map<U64, std::weak_ptr<GpuBcnMediaRefreshState>> sGpuBcnMediaOwners;

    std::shared_ptr<GpuBcnMediaRefreshState> gpuBcnMediaOwnerLocked(
        const FiredodoD3D12NativeCutoverState& st, U64 key) noexcept
    {
        if (sGpuBcnMediaOwners.empty()) return {};
        const auto found = sGpuBcnMediaOwners.find(key);
        if (found == sGpuBcnMediaOwners.end()) return {};
        auto owner = found->second.lock();
        if (owner && owner->latestRevision.load(std::memory_order_acquire) != 0u &&
            !st.worldTexResidencyPressure.load(std::memory_order_relaxed) &&
            owner->slot < kDirectNativeWorldTexSlotCount && !firedodoCoreWorldMediaOwnsSlot(st, owner->slot) &&
            owner->epoch == firedodoLoadAsyncWorldTexGlobalEpoch() &&
            st.directPresentWorldTexKey[owner->slot] == key &&
            st.directPresentWorldTexSlotGeneration[owner->slot] == owner->generation)
        {
            return owner;
        }
        sGpuBcnMediaOwners.erase(found);
        return {};
    }

    bool gpuBcnMediaOwnsKeyLocked(const FiredodoD3D12NativeCutoverState& st, U64 key) noexcept
    {
        return static_cast<bool>(gpuBcnMediaOwnerLocked(st, key));
    }


    bool gpuBcnMediaRefreshOwnsSlotLocked(const FiredodoD3D12NativeCutoverState& st,
        const GpuBcnMediaRefreshTicket& ticket) noexcept
    {
        const U32 slot = ticket.slot;
        if (!ticket.state || !ticket.key || !ticket.revision || !ticket.generation ||
            slot >= kDirectNativeWorldTexSlotCount || firedodoCoreWorldMediaOwnsSlot(st, slot) ||
            ticket.epoch != firedodoLoadAsyncWorldTexGlobalEpoch() ||
            st.directPresentWorldTexKey[slot] != ticket.key ||
            st.directPresentWorldTexSlotGeneration[slot] != ticket.generation)
        {
            return false;
        }
        const auto mapped = st.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(ticket.key));
        return mapped != st.directPresentWorldTexKeyToSlotIdx.end() && mapped->second == slot &&
            gpuBcnMediaOwnerLocked(st, ticket.key) == ticket.state;
    }

    bool isGpuBcnMediaJobShape(const PendingGpuBcnRawJob& job) noexcept
    {
        return !job.ownerTex && !job.hasAssetUuid && !job.flipY && !job.isAlphaOnlyFormat &&
            !job.hasAlphaMaskPixels && !job.hasSemiTransparentPixels && !job.isFullyTransparentTex &&
            job.srcComponents == 4u && gpuBcnMediaSourceShape(job.srcWidth, job.srcHeight) &&
            job.targetW == job.srcWidth && job.targetH == job.srcHeight &&
            job.cappedSrcExtent == std::max(job.srcWidth, job.srcHeight) &&
            job.chosenFormat == DXGI_FORMAT_BC1_UNORM &&
            job.mipCount == gpuBcnMediaFullMipCount(job.srcWidth, job.srcHeight) &&
            job.rawPixels.size() == static_cast<std::size_t>(job.srcWidth) * job.srcHeight * job.srcComponents;
    }

    bool gpuBcnMediaHasOwnedLayout(const FiredodoD3D12NativeCutoverState& st,
        const GpuBcnMediaRefreshState& owner) noexcept
    {
        const U32 slot = owner.slot;
        return st.directPresentWorldTexFirstResidentMip[slot] == 0u &&
            st.directPresentWorldTexWidth[slot] == owner.width &&
            st.directPresentWorldTexHeight[slot] == owner.height &&
            st.directPresentWorldTexFormat[slot] == DXGI_FORMAT_BC1_UNORM &&
            st.directPresentWorldTexMipCount[slot] == owner.mipCount;
    }

    bool canRecordGpuBcnMediaRefreshLocked(const FiredodoD3D12NativeCutoverState& st,
        const PendingGpuBcnRawJob& job, const GpuBcnMediaRefreshTicket& ticket) noexcept
    {
        if (!gpuBcnMediaRefreshOwnsSlotLocked(st, ticket) || st.directPresentSubmissionUnfenced) return false;
        const U64 latest = ticket.state->latestRevision.load(std::memory_order_acquire);
        if ((ticket.initialUpload ? latest < ticket.revision : latest != ticket.revision) ||
            ticket.state->queuedRevision.load(std::memory_order_acquire) != ticket.revision ||
            ticket.revision <= ticket.state->submittedRevision || job.textureKey != ticket.key ||
            job.preReservedSlotIdx != ticket.slot || job.preReservedSlotGen != ticket.generation ||
            job.enqueueEpoch != ticket.epoch || !isGpuBcnMediaJobShape(job))
        {
            return false;
        }
        const U32 slot = ticket.slot;
        const auto& owner = *ticket.state;
        if (st.directPresentWorldTexDirty[slot] || !gpuBcnMediaHasOwnedLayout(st, owner) ||
            owner.width != job.targetW || owner.height != job.targetH || owner.mipCount != job.mipCount)
        {
            return false;
        }
        if (ticket.initialUpload)
            return st.directPresentWorldTexSubmittedExtent[slot] == 0u && ticket.state->submittedRevision == 0u;
        auto* texture = st.directPresentWorldTexD3D12[slot];
        if (!texture || !st.directPresentWorldTexResourceInSrvState[slot] ||
            st.directPresentWorldTexSubmittedExtent[slot] != job.cappedSrcExtent) return false;
        const auto desc = texture->GetDesc();
        return desc.Width == job.targetW && desc.Height == job.targetH &&
            desc.Format == job.chosenFormat && desc.MipLevels == job.mipCount;
    }


    void finishGpuBcnMediaRefreshesLocked(FiredodoD3D12NativeCutoverState& st,
        const RecordedGpuBcnMediaRefreshes& recorded, U64 fence) noexcept
    {
        for (U32 i = 0u; i < recorded.count; ++i)
        {
            const auto& row = recorded.entries[i];
            auto& ticket = *row.ticket;
            if (!gpuBcnMediaRefreshOwnsSlotLocked(st, ticket) ||
                st.directPresentWorldTexD3D12[ticket.slot] != row.destination ||
                ticket.state->queuedRevision.load(std::memory_order_acquire) != ticket.revision)
            {
                continue;
            }
            if (!fence)
            {
                // The copy may have executed; this backing cannot authorize another upload.
                ticket.state->latestRevision.store(0u, std::memory_order_release);
            }
            else if (st.directPresentWorldTexResourceInSrvState[ticket.slot] &&
                     gpuBcnMediaHasOwnedLayout(st, *ticket.state) &&
                     st.directPresentWorldTexSubmittedExtent[ticket.slot] == ticket.state->extent() &&
                     ticket.state->latestRevision.load(std::memory_order_acquire) != 0u &&
                     ticket.revision > ticket.state->submittedRevision)
            {
                // A newer paint may already be pending. Publish only the bytes in this command list.
                ticket.state->submittedRevision = ticket.revision;
                ticket.state->submittedFence = fence;
                ticket.initialSubmitted = ticket.initialUpload;
            }
        }
    }

    std::mutex sPendingGpuBcnMutex;
    std::deque<PendingGpuBcnRawJob> sPendingGpuBcnQueue;
    std::atomic<std::size_t> sPendingGpuBcnQueuedBytes{0u};
    std::atomic<U32> sPendingGpuBcnQueuedCount{0u};
    std::array<std::vector<PendingGpuBcnReadbackItem>, 3> sBcnPendingReadbacks;

    // Opt-in allocation-only trial for the measured 512x512 RGBA offers.
    // Empty buffers are counted alongside existing logical queued bytes.
    static std::array<std::vector<std::uint8_t>, kRawBufferTrialCount> sRawBufferTrialFree;
    std::size_t sRawBufferTrialFreeCount = 0u;
    static U64 sRawBufferTrialEpoch = 0u;
    static bool sRawBufferTrialMemoryHealthy = false;

    int gpuBcnRawBufferTrialMode() noexcept
    {
        static const int mode = [] {
            const auto* value = std::getenv("FIREDODO_D3D12_TRIAL_GPU_BCN_RAW_REUSE");
            return value && (value[0] == '0' || value[0] == '1') && value[1] == '\0'
                ? value[0] - '0' : -1;
        }();
        return mode;
    }

    // The caller holds sPendingGpuBcnMutex.
    void trimGpuBcnRawTrialFreeLocked(std::size_t keep) noexcept
    {
        while (sRawBufferTrialFreeCount > keep)
        {
            std::vector<std::uint8_t>().swap(sRawBufferTrialFree[--sRawBufferTrialFreeCount]);
        }
    }

    void serviceGpuBcnRawTrial(bool worldStarted, bool residencyPressure) noexcept
    {
        if (gpuBcnRawBufferTrialMode() != 1) return;
        // Sample the existing system-memory policy only on the render thread.
        const bool healthy = worldStarted && !residencyPressure && !LLViewerTexture::isSystemMemoryLow();
        const U64 epoch = firedodoLoadAsyncWorldTexGlobalEpoch();
        std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
        if (!healthy || epoch != sRawBufferTrialEpoch)
        {
            trimGpuBcnRawTrialFreeLocked(0u);
        }
        sRawBufferTrialMemoryHealthy = healthy;
        sRawBufferTrialEpoch = epoch;
    }

    bool takeGpuBcnRawTrialBuffer(std::size_t bytes, std::vector<std::uint8_t>& target)
    {
        if (bytes != kRawBufferTrialBytes || gpuBcnRawBufferTrialMode() != 1) return false;
        std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
        if (!sRawBufferTrialMemoryHealthy || !sRawBufferTrialFreeCount ||
            sRawBufferTrialEpoch != firedodoLoadAsyncWorldTexGlobalEpoch())
        {
            return false;
        }
        target.swap(sRawBufferTrialFree[--sRawBufferTrialFreeCount]);
        return true;
    }

    void releaseGpuBcnRawAfterUpload(PendingGpuBcnRawJob& consumed) noexcept
    {
        auto& bytes = consumed.rawPixels;
        if (gpuBcnRawBufferTrialMode() == 1 && bytes.size() == kRawBufferTrialBytes &&
            bytes.capacity() == kRawBufferTrialBytes)
        {
            std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
            if (sRawBufferTrialMemoryHealthy && sRawBufferTrialFreeCount < kRawBufferTrialCount &&
                sRawBufferTrialEpoch == consumed.enqueueEpoch &&
                sRawBufferTrialEpoch == firedodoLoadAsyncWorldTexGlobalEpoch() &&
                sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed) +
                    (sRawBufferTrialFreeCount + 1u) * kRawBufferTrialBytes <= kGpuBcnMaxQueuedRawBytes)
            {
                bytes.swap(sRawBufferTrialFree[sRawBufferTrialFreeCount++]);
                return;
            }
        }
        std::vector<std::uint8_t>().swap(bytes);
    }

    void clearPendingGpuBcnQueue() noexcept
    {
        std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
        trimGpuBcnRawTrialFreeLocked(0u);
        sRawBufferTrialMemoryHealthy = false;
        sPendingGpuBcnQueue.clear();
        sPendingGpuBcnQueuedBytes.store(0u, std::memory_order_relaxed);
        sPendingGpuBcnQueuedCount.store(0u, std::memory_order_relaxed);
    }

    bool preClassifyWorldTextureForGpuBcn(
        U64 textureKey,
        LLViewerFetchedTexture* ownerTex,
        const U8* optAssetUuid16,
        U16 fullSrcWidth,
        U16 fullSrcHeight,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcPixels,
        bool flipY,
        U32 srcComponents,
        bool isAlphaOnlyFormat,
        PendingGpuBcnRawJob& outJob) noexcept
    {
        using namespace firedodo_step2a_raw;
        Span classify(Stage::GpuRouteClassify);
        if (!gpuBcnEnabled() || textureKey == 0u || !srcPixels ||
            srcWidth == 0u || srcHeight == 0u || srcComponents < 1u || srcComponents > 4u)
        {
            return false;
        }
        const U32 targetW = firedodoCoreWorldTextureTargetDimension(srcWidth);
        const U32 targetH = firedodoCoreWorldTextureTargetDimension(srcHeight);
        if (targetW < 64u || targetH < 64u || (targetW & 3u) != 0u || (targetH & 3u) != 0u)
        {
            return false;
        }
        const std::size_t rawBytes = static_cast<std::size_t>(srcWidth) * srcHeight * srcComponents;
        if (rawBytes == 0u || rawBytes > kGpuBcnMaxRawUploadBytesPerSlot)
        {
            return false;
        }

        std::uint8_t minAlpha = 255u;
        std::uint8_t maxAlpha = 0u;
        U32 transparentAlphaSamples = 0u;
        U32 opaqueAlphaSamples = 0u;
        U32 midAlphaSamples = 0u;
        U32 whiteTransparentMatteSamples = 0u;
        U32 zeroAlphaColoredSamples = 0u;
        const bool srcHasAlphaChannel =
            (srcComponents == 4u) ||
            (srcComponents == 2u) ||
            (srcComponents == 1u && isAlphaOnlyFormat);
        const bool srcHasRgbChannels = (srcComponents >= 3u) && !isAlphaOnlyFormat;
        const U32 sampleStepY = (srcHeight <= 512u) ? 1u : std::max<U32>(1u, srcHeight / 512u);
        const U32 sampleStepX = (srcWidth <= 512u) ? 1u : std::max<U32>(1u, srcWidth / 512u);
        const std::size_t alphaCompOffset =
            (srcComponents == 4u) ? 3u : ((srcComponents == 2u) ? 1u : 0u);
        // R125 (Granskning 3.6): Exact full-scan alpha opacity check at ALL resolutions (including
        // 1024/2048) so sparse 1-2 px lace/mesh alpha holes are never missed by 2x/4x subsampling
        // and wrongly compressed as opaque BC1. Also faster on genuinely opaque high-res textures.
        const bool opaquePackedRgba = srcComponents == 4u &&
            firedodo_texture::rgbaAlphaIsOpaqueForCompression(srcPixels, static_cast<std::size_t>(srcWidth) * srcHeight);
        if (srcComponents == 4u && !opaquePackedRgba)
        {
            minAlpha = 251u;
        }
        if (srcHasAlphaChannel && !opaquePackedRgba)
        {
            for (U32 sy = 0u; sy < srcHeight; sy += sampleStepY)
            {
                const std::size_t rowBase = static_cast<std::size_t>(sy) * srcWidth * srcComponents;
                for (U32 sx = 0u; sx < srcWidth; sx += sampleStepX)
                {
                    const std::size_t pxBase = rowBase + static_cast<std::size_t>(sx) * srcComponents;
                    const std::uint8_t a = srcPixels[pxBase + alphaCompOffset];
                    minAlpha = std::min(minAlpha, a);
                    maxAlpha = std::max(maxAlpha, a);
                    if (a < 16u)
                    {
                        ++transparentAlphaSamples;
                        if (srcHasRgbChannels)
                        {
                            const std::uint8_t pr = srcPixels[pxBase + 0u];
                            const std::uint8_t pg = srcPixels[pxBase + 1u];
                            const std::uint8_t pb = srcPixels[pxBase + 2u];
                            const std::uint8_t maxRgb = std::max(std::max(pr, pg), pb);
                            const std::uint8_t minRgb = std::min(std::min(pr, pg), pb);
                            if (minRgb >= 225u)
                            {
                                ++whiteTransparentMatteSamples;
                            }
                            else if (maxRgb > 16u && minRgb < 240u && (maxRgb - minRgb) > 8u)
                            {
                                ++zeroAlphaColoredSamples;
                            }
                        }
                    }
                    else if (a >= 224u) ++opaqueAlphaSamples;
                    else ++midAlphaSamples;
                }
            }
        }
        else
        {
            maxAlpha = 255u;
            opaqueAlphaSamples = 1u;
        }
        const U32 totalAlphaSamples = transparentAlphaSamples + opaqueAlphaSamples + midAlphaSamples;
        constexpr std::uint8_t kVisibleAlphaThreshold = 4u;
        const bool preserveLegacyEmissiveRgb = firedodoCoreWorldTexRequiresLegacyEmissiveRgb(textureKey);
        if (!preserveLegacyEmissiveRgb && srcWidth > 64u && srcHeight > 64u &&
            srcHasAlphaChannel && totalAlphaSamples > 0u && maxAlpha < kVisibleAlphaThreshold)
        {
            // Delegate potentially fully-transparent >64x64 textures to the CPU transparent check.
            // Never mark <=64x64 mips as fully transparent.
            return false;
        }
        const bool hasAlphaMaskPixels = classifyWorldTextureAlphaMaskSamples(
            transparentAlphaSamples, midAlphaSamples, opaqueAlphaSamples);
        const bool isServerBakedBomTex =
            (ownerTex != nullptr) && (ownerTex->getFTType() == FTT_SERVER_BAKE);
        const bool hasZeroAlphaColoredArtwork =
            isServerBakedBomTex ||
            (srcHasRgbChannels && transparentAlphaSamples > 0u &&
             (zeroAlphaColoredSamples * 4u >= transparentAlphaSamples));
        const bool preserveZeroAlphaRgb = preserveLegacyEmissiveRgb || hasZeroAlphaColoredArtwork;
        const bool hasWhiteTransparentMatte =
            srcHasRgbChannels &&
            (opaqueAlphaSamples > 0u) &&
            (transparentAlphaSamples > 0u) &&
            (whiteTransparentMatteSamples >= 4u) &&
            (whiteTransparentMatteSamples * 3u >= transparentAlphaSamples);
        const bool cutoutOrWhiteMatte =
            !isAlphaOnlyFormat && (hasAlphaMaskPixels || hasWhiteTransparentMatte);
        const bool hasSemiTransparentPixels = (minAlpha < 252u);

        const bool allowBc7ForThisTex = !firedodoOpaqueBc1Preferred() || hasSemiTransparentPixels;
        // R152: Keep uncorrelated multi-channel PBR ORM, specular, and close/self avatar textures in BC7.
        const bool preserveBc7Material = firedodoBcnCacheWantsBc7MaterialQuality(textureKey);
        const bool isLinearDataTex =
            isAlphaOnlyFormat ||
            firedodoCoreWorldTexIsLinearData(textureKey) ||
            firedodoCoreWorldBc5TrialWantsNormal(textureKey);
        const bool isPriorityAvatarTex =
            (ownerTex != nullptr) &&
            (ownerTex->getBoostLevel() == LLGLTexture::BOOST_AVATAR ||
             ownerTex->getBoostLevel() == LLGLTexture::BOOST_AVATAR_SELF ||
             ownerTex->getBoostLevel() == LLGLTexture::BOOST_AVATAR_BAKED ||
             ownerTex->getBoostLevel() == LLGLTexture::BOOST_AVATAR_BAKED_SELF ||
             ownerTex->getFTType() == FTT_SERVER_BAKE);
        DXGI_FORMAT chosenFormat = hasSemiTransparentPixels ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_BC1_UNORM;
        if (srcHasRgbChannels &&
            (srcComponents == 3u || (srcComponents == 4u && !hasSemiTransparentPixels)) &&
            !isAlphaOnlyFormat && firedodoCoreWorldBc5TrialWantsNormal(textureKey))
        {
            chosenFormat = DXGI_FORMAT_BC5_UNORM;
        }
        else if (preserveBc7Material &&
                 firedodoCoreGpuBc7Enabled() && !nextGenState().bcnComputeInitFailed &&
                 !nativeCutoverState().worldTexResidencyPressure.load(std::memory_order_relaxed) &&
                 sPendingGpuBcnQueuedCount.load(std::memory_order_relaxed) <= 256u)
        {
            chosenFormat = DXGI_FORMAT_BC7_UNORM;
        }
        else if (allowBc7ForThisTex &&
                 firedodoCoreGpuBc7Enabled() && !nextGenState().bcnComputeInitFailed &&
                 !nativeCutoverState().worldTexResidencyPressure.load(std::memory_order_relaxed) &&
                 sPendingGpuBcnQueuedCount.load(std::memory_order_relaxed) <= 96u)
        {
            chosenFormat = DXGI_FORMAT_BC7_UNORM;
        }

        U32 mipCount = 1u;
        U64 totalMipScratchBytes = static_cast<U64>(targetW) * targetH * 4u;
        {
            U32 mw = targetW;
            U32 mh = targetH;
            while (mipCount < kDirectNativeWorldTexMipCapacity && (mw > 1u || mh > 1u))
            {
                mw = std::max<U32>(1u, mw >> 1u);
                mh = std::max<U32>(1u, mh >> 1u);
                totalMipScratchBytes += static_cast<U64>(((mw * mh * 4u) + 15u) & ~15u);
                ++mipCount;
            }
        }
        const D3D12WorldTexUploadLayout layout =
            computeD3D12WorldTexUploadLayout(targetW, targetH, chosenFormat, mipCount);
        if (totalMipScratchBytes > kGpuBcnMipScratchBytes ||
            layout.totalUploadBytes == 0u ||
            layout.totalUploadBytes > kGpuBcnCompressedBlockBytes)
        {
            return false;
        }

        U32 modeFlags = 0u;
        const U32 srgbMipFlag = !isLinearDataTex ? kGpuBcnModeFlagSrgbGamma : 0u;
        if (chosenFormat == DXGI_FORMAT_BC5_UNORM)
        {
            modeFlags = kGpuBcnModeFlagNormalMapBc5 | (flipY ? kGpuBcnModeFlagFlipY : 0u);
        }
        else if (chosenFormat == DXGI_FORMAT_BC3_UNORM ||
                 (chosenFormat == DXGI_FORMAT_BC7_UNORM && hasSemiTransparentPixels))
        {
            // Paket 4 + Reborn BoM addon fix: Preserve zero-alpha RGB for legacy emissive textures,
            // BoM server-baked skins (reused with DIFFUSE_ALPHA_MODE_NONE on Reborn/Legacy/Maitreya
            // body addons), and textures carrying real colored artwork under a == 0, while keeping
            // alpha-weighted mip averaging and matte bleed for feathered hair/white-matte cards.
            modeFlags = (preserveZeroAlphaRgb
                             ? kGpuBcnModeFlagPreserveZeroAlphaNonBlackRgb : 0u) |
                kGpuBcnModeFlagAlphaWeightedRgb |
                (cutoutOrWhiteMatte ? kGpuBcnModeFlagCutoutMaskPreserveCoverage : 0u) |
                srgbMipFlag |
                (flipY ? kGpuBcnModeFlagFlipY : 0u) |
                (isAlphaOnlyFormat ? kGpuBcnModeFlagAlphaOnly1Ch : 0u);
        }
        else
        {
            modeFlags = kGpuBcnModeFlagKaiserSharpen |
                ((srcComponents == 4u && !cutoutOrWhiteMatte) ? kGpuBcnModeFlagPreserveZeroAlphaNonBlackRgb : 0u) |
                srgbMipFlag |
                (flipY ? kGpuBcnModeFlagFlipY : 0u) |
                (isAlphaOnlyFormat ? kGpuBcnModeFlagAlphaOnly1Ch : 0u);
        }

        classify.finish();
        try
        {
            Span copy(Stage::GpuOwnedCopy);
            const bool reused = takeGpuBcnRawTrialBuffer(rawBytes, outJob.rawPixels);
            outJob.rawPixels.assign(srcPixels, srcPixels + rawBytes);
            copy.copied(rawBytes);
            if (reused) copy.reusedAllocation();
        }
        catch (...)
        {
            return false;
        }

        outJob.textureKey = textureKey;
        outJob.ownerTex = ownerTex;
        outJob.hasAssetUuid = false;
        outJob.assetUuid.fill(0u);
        if (optAssetUuid16 != nullptr)
        {
            bool nonZero = false;
            for (std::size_t i = 0u; i < 16u; ++i)
            {
                outJob.assetUuid[i] = optAssetUuid16[i];
                if (optAssetUuid16[i] != 0u) nonZero = true;
            }
            outJob.hasAssetUuid = nonZero;
        }
        outJob.fullSrcWidth = fullSrcWidth;
        outJob.fullSrcHeight = fullSrcHeight;
        outJob.srcWidth = srcWidth;
        outJob.srcHeight = srcHeight;
        outJob.srcComponents = srcComponents;
        outJob.targetW = targetW;
        outJob.targetH = targetH;
        outJob.cappedSrcExtent = std::min<U32>(std::max<U32>(srcWidth, srcHeight), kDirectNativeWorldTexDim);
        outJob.mipCount = mipCount;
        outJob.chosenFormat = chosenFormat;
        outJob.modeFlags = modeFlags;
        outJob.flipY = flipY;
        outJob.isAlphaOnlyFormat = isAlphaOnlyFormat;
        outJob.hasSemiTransparentPixels = hasSemiTransparentPixels;
        outJob.hasAlphaMaskPixels = hasAlphaMaskPixels;
        outJob.isFullyTransparentTex = false;
        outJob.preserveBc7Material = preserveBc7Material;
        outJob.priorityAvatarTex = isPriorityAvatarTex;
        outJob.enqueueEpoch = firedodoLoadAsyncWorldTexGlobalEpoch();
        outJob.preReservedSlotIdx = UINT32_MAX;
        outJob.preReservedSlotGen = 0u;
        return true;
    }

    bool enqueuePendingGpuBcnRawJob(PendingGpuBcnRawJob&& job) noexcept
    {
        using namespace firedodo_step2a_raw;
        Span queue(Stage::GpuQueue);
        const std::size_t jobBytes = job.rawPixels.size();
        if (jobBytes == 0u) return false;
        try
        {
            std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
            const std::size_t curBytes = sPendingGpuBcnQueuedBytes.load(std::memory_order_relaxed);
            if ((curBytes + jobBytes) > kGpuBcnMaxQueuedRawBytes)
            {
                return false;
            }
            if (sRawBufferTrialFreeCount)
            {
                // Never reject a live job to retain unused allocations.
                const auto freeBytes = kGpuBcnMaxQueuedRawBytes - curBytes - jobBytes;
                trimGpuBcnRawTrialFreeLocked(freeBytes / kRawBufferTrialBytes);
            }
            for (auto& existing : sPendingGpuBcnQueue)
            {
                if (existing.textureKey == job.textureKey &&
                    existing.preReservedSlotIdx == UINT32_MAX &&
                    job.preReservedSlotIdx == UINT32_MAX)
                {
                    const bool repairsEmissiveRgb = firedodoCoreWorldTexRequiresLegacyEmissiveRgb(job.textureKey) &&
                        (job.modeFlags & kGpuBcnModeFlagPreserveZeroAlphaNonBlackRgb) != 0u &&
                        (existing.modeFlags & kGpuBcnModeFlagPreserveZeroAlphaNonBlackRgb) == 0u;
                    if (repairsEmissiveRgb || job.cappedSrcExtent >= existing.cappedSrcExtent)
                    {
                        const std::size_t oldBytes = existing.rawPixels.size();
                        existing = std::move(job);
                        sPendingGpuBcnQueuedBytes.store(
                            (curBytes - oldBytes) + jobBytes, std::memory_order_relaxed);
                        queue.replaced();
                    }
                    else
                    {
                        queue.kept();
                    }
                    return true;
                }
            }
            if (job.priorityAvatarTex)
            {
                sPendingGpuBcnQueue.push_front(std::move(job));
            }
            else
            {
                sPendingGpuBcnQueue.push_back(std::move(job));
            }
            queue.inserted();
            sPendingGpuBcnQueuedBytes.store(curBytes + jobBytes, std::memory_order_relaxed);
            sPendingGpuBcnQueuedCount.store(
                static_cast<U32>(sPendingGpuBcnQueue.size()), std::memory_order_relaxed);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    void requeuePendingGpuBcnRawJob(PendingGpuBcnRawJob& job) noexcept
    {
        if (!enqueuePendingGpuBcnRawJob(std::move(job))) job.mediaRefresh.reset();
    }

    std::shared_ptr<GpuBcnMediaRefreshState> bindInitialGpuBcnMediaJobLocked(
        const FiredodoD3D12NativeCutoverState& st, U64 key, U32 slot, U64 revision,
        std::span<const U8> rgba, std::size_t maxOwners)
    {
        if (gpuBcnMediaOwnsKeyLocked(st, key) || st.directPresentWorldTexSubmittedExtent[slot] != 0u ||
            st.directPresentWorldTexFirstResidentMip[slot] != 0u || st.directPresentWorldTexDirty[slot]) return {};
        const U64 epoch = firedodoLoadAsyncWorldTexGlobalEpoch();
        const U64 generation = st.directPresentWorldTexSlotGeneration[slot];
        if (sGpuBcnMediaOwners.size() >= maxOwners)
        {
            std::erase_if(sGpuBcnMediaOwners, [&](const auto& row) {
                const auto owner = row.second.lock();
                return !owner || owner->latestRevision.load(std::memory_order_acquire) == 0u ||
                    owner->epoch != epoch || owner->slot >= kDirectNativeWorldTexSlotCount ||
                    st.directPresentWorldTexSlotGeneration[owner->slot] != owner->generation;
            });
        }
        if (sGpuBcnMediaOwners.size() >= maxOwners) return {};

        // The stock import reserved this slot before returning. Match its actual owned raw job.
        std::lock_guard<std::mutex> lock(sPendingGpuBcnMutex);
        PendingGpuBcnRawJob* baseline = nullptr;
        for (auto& job : sPendingGpuBcnQueue)
        {
            if (job.textureKey != key) continue;
            if (baseline || job.mediaRefresh || job.preReservedSlotIdx != slot || job.preReservedSlotGen != generation ||
                job.enqueueEpoch != epoch || !isGpuBcnMediaJobShape(job) ||
                st.directPresentWorldTexWidth[slot] != job.targetW || st.directPresentWorldTexHeight[slot] != job.targetH ||
                st.directPresentWorldTexFormat[slot] != job.chosenFormat || st.directPresentWorldTexMipCount[slot] != job.mipCount ||
                job.rawPixels.size() != rgba.size() ||
                !std::equal(job.rawPixels.begin(), job.rawPixels.end(), rgba.begin())) return {};
            baseline = &job;
        }
        if (!baseline || !generation) return {};
        auto owner = std::make_shared<GpuBcnMediaRefreshState>();
        owner->latestRevision.store(revision, std::memory_order_relaxed);
        owner->queuedRevision.store(revision, std::memory_order_relaxed);
        owner->generation = generation;
        owner->epoch = epoch;
        owner->slot = slot;
        owner->width = baseline->targetW;
        owner->height = baseline->targetH;
        owner->mipCount = baseline->mipCount;
        auto ticket = std::make_unique<GpuBcnMediaRefreshTicket>(owner, key, slot, generation, revision, epoch, true);
        sGpuBcnMediaOwners.insert_or_assign(key, owner);
        baseline->mediaRefresh = std::move(ticket);
        return owner;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE gpuBcnSvCpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept
    {
        (void)ng;
        const auto& st = nativeCutoverState();
        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return {};
        return unifiedSvCpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedBcnBase, localOffset);
    }

    D3D12_GPU_DESCRIPTOR_HANDLE gpuBcnSvGpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept
    {
        (void)ng;
        const auto& st = nativeCutoverState();
        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return {};
        return unifiedSvGpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedBcnBase, localOffset);
    }

    void writeGpuBcnSlotDescriptorsLocked(
        ID3D12Device* dev, DirectNativeNextGenState& ng, U32 slot) noexcept
    {
        const auto& st = nativeCutoverState();
        if (!dev || !st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u ||
            !ng.bcnMipScratchDefault || !ng.bcnCompressedBlockDefault || slot >= 3u)
        {
            return;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC nullRawSrv = {};
        nullRawSrv.Format = DXGI_FORMAT_R32_TYPELESS;
        nullRawSrv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        nullRawSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullRawSrv.Buffer.FirstElement = 0u;
        nullRawSrv.Buffer.NumElements = 1u;
        nullRawSrv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;

        D3D12_UNORDERED_ACCESS_VIEW_DESC nullRawUav = {};
        nullRawUav.Format = DXGI_FORMAT_R32_TYPELESS;
        nullRawUav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        nullRawUav.Buffer.FirstElement = 0u;
        nullRawUav.Buffer.NumElements = 1u;
        nullRawUav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;

        D3D12_SHADER_RESOURCE_VIEW_DESC rawUploadSrv = nullRawSrv;
        ID3D12Resource* rawUploadRes = ng.bcnRawUploadRing[slot];
        if (rawUploadRes && ng.bcnRawUploadCapBytes[slot] >= 4u)
        {
            rawUploadSrv.Buffer.NumElements = ng.bcnRawUploadCapBytes[slot] / 4u;
        }
        else
        {
            rawUploadRes = nullptr;
        }

        D3D12_UNORDERED_ACCESS_VIEW_DESC mipScratchUav = nullRawUav;
        mipScratchUav.Buffer.NumElements = ng.bcnMipScratchCapBytes / 4u;

        D3D12_SHADER_RESOURCE_VIEW_DESC mipScratchSrv = nullRawSrv;
        mipScratchSrv.Buffer.NumElements = ng.bcnMipScratchCapBytes / 4u;

        D3D12_UNORDERED_ACCESS_VIEW_DESC compBlockUav = nullRawUav;
        compBlockUav.Buffer.NumElements = ng.bcnCompressedBlockCapBytes / 4u;

        // Phase A [0..3]: t0 = rawUpload, t1 = null; u0 = mipScratch, u1 = null
        dev->CreateShaderResourceView(rawUploadRes, &rawUploadSrv, gpuBcnSvCpuHandle(ng, slot, 0u));
        dev->CreateShaderResourceView(nullptr, &nullRawSrv, gpuBcnSvCpuHandle(ng, slot, 1u));
        dev->CreateUnorderedAccessView(ng.bcnMipScratchDefault, nullptr, &mipScratchUav, gpuBcnSvCpuHandle(ng, slot, 2u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, gpuBcnSvCpuHandle(ng, slot, 3u));

        // Phase B [4..7]: t0 = rawUpload, t1 = mipScratch; u0 = null, u1 = compressedBlocks
        dev->CreateShaderResourceView(rawUploadRes, &rawUploadSrv, gpuBcnSvCpuHandle(ng, slot, 4u));
        dev->CreateShaderResourceView(ng.bcnMipScratchDefault, &mipScratchSrv, gpuBcnSvCpuHandle(ng, slot, 5u));
        dev->CreateUnorderedAccessView(nullptr, nullptr, &nullRawUav, gpuBcnSvCpuHandle(ng, slot, 6u));
        dev->CreateUnorderedAccessView(ng.bcnCompressedBlockDefault, nullptr, &compBlockUav, gpuBcnSvCpuHandle(ng, slot, 7u));

        ng.bcnRawUploadBoundRes[slot] = ng.bcnRawUploadRing[slot];
    }

    bool isDirectNativeGpuBcnSlotBusyLocked(
        const DirectNativeNextGenState& ng,
        U32 slot) noexcept
    {
        if (slot >= 3u || !ng.bcnComputeFence || ng.bcnComputeSlotFenceValues[slot] == 0u)
        {
            return false;
        }
        const U64 completed = ng.bcnComputeFence->GetCompletedValue();
        if (completed == UINT64_MAX)
        {
            return true;
        }
        return completed < ng.bcnComputeSlotFenceValues[slot];
    }

    void harvestCompletedGpuBcnReadbacksLocked(
        FiredodoD3D12NativeCutoverState& st, U32 slot) noexcept
    {
        if (slot >= 3u) return;
        auto& pending = sBcnPendingReadbacks[slot];
        if (pending.empty()) return;

        auto& ng = nextGenState();
        ID3D12Resource* rbRes = ng.bcnReadbackRing[slot];
        if (!rbRes)
        {
            pending.clear();
            return;
        }

        const U64 computeCompleted = ng.bcnComputeFence ? ng.bcnComputeFence->GetCompletedValue() : 0u;
        const U64 directCompleted = st.directPresentFence ? st.directPresentFence->GetCompletedValue() : 0u;
        if (computeCompleted == UINT64_MAX || directCompleted == UINT64_MAX)
        {
            pending.clear();
            return;
        }

        U32 maxEndOffset = 0u;
        bool anyReady = false;
        for (const auto& item : pending)
        {
            const U64 doneVal = item.usedDirectQueue ? directCompleted : computeCompleted;
            if (doneVal >= item.fenceVal)
            {
                anyReady = true;
                maxEndOffset = std::max(maxEndOffset, item.readbackEndOffset);
            }
        }
        if (!anyReady) return;

        maxEndOffset = std::min(maxEndOffset, ng.bcnReadbackCapBytes[slot]);
        if (maxEndOffset == 0u)
        {
            pending.clear();
            return;
        }

        void* mappedPtr = nullptr;
        D3D12_RANGE readRange{0u, static_cast<SIZE_T>(maxEndOffset)};
        if (FAILED(rbRes->Map(0u, &readRange, &mappedPtr)) || !mappedPtr)
        {
            pending.clear();
            return;
        }

        const U8* baseBytes = static_cast<const U8*>(mappedPtr);
        std::size_t writeKeepIdx = 0u;
        for (std::size_t i = 0u; i < pending.size(); ++i)
        {
            auto& item = pending[i];
            const U64 doneVal = item.usedDirectQueue ? directCompleted : computeCompleted;
            if (doneVal < item.fenceVal)
            {
                if (writeKeepIdx != i) pending[writeKeepIdx] = std::move(item);
                ++writeKeepIdx;
                continue;
            }
            if (item.tightTotalBytes == 0u || item.readbackEndOffset > maxEndOffset || item.mipCount == 0u)
            {
                continue;
            }

            FiredodoD3D12DiskBcnCache::AsyncTightWriteJob writeJob{};
            writeJob.assetUuid = item.assetUuid;
            writeJob.chosenFormat = item.chosenFormat;
            writeJob.targetW = item.targetW;
            writeJob.targetH = item.targetH;
            writeJob.cappedSrcExtent = item.cappedSrcExtent;
            writeJob.fullWidth = item.fullWidth;
            writeJob.fullHeight = item.fullHeight;
            writeJob.mipCount = item.mipCount;
            writeJob.metaFlags = item.metaFlags;
            writeJob.unpaddedGpuBytes = item.unpaddedGpuBytes;
            try
            {
                writeJob.tightBytes.resize(item.tightTotalBytes);
            }
            catch (...)
            {
                continue;
            }

            std::size_t dstOff = 0u;
            bool copyValid = true;
            for (U32 mip = 0u; mip < item.mipCount; ++mip)
            {
                const auto& m = item.mips[mip];
                if (m.numRows == 0u || m.tightRowBytes == 0u || m.rowPitch < m.tightRowBytes)
                {
                    copyValid = false;
                    break;
                }
                const std::size_t mipSpan =
                    static_cast<std::size_t>(m.numRows - 1u) * m.rowPitch + m.tightRowBytes;
                if (static_cast<std::size_t>(m.offsetInReadback) + mipSpan > maxEndOffset ||
                    dstOff + static_cast<std::size_t>(m.numRows) * m.tightRowBytes > writeJob.tightBytes.size())
                {
                    copyValid = false;
                    break;
                }
                const U8* srcSlice = baseBytes + m.offsetInReadback;
                // Large BCn mips commonly have a naturally aligned row pitch.
                // Repack those with one copy on the present worker.
                if (m.rowPitch == m.tightRowBytes)
                {
                    std::memcpy(writeJob.tightBytes.data() + dstOff, srcSlice, mipSpan);
                    dstOff += mipSpan;
                    continue;
                }
                for (U32 r = 0u; r < m.numRows; ++r)
                {
                    std::memcpy(
                        writeJob.tightBytes.data() + dstOff,
                        srcSlice + static_cast<std::size_t>(r) * m.rowPitch,
                        m.tightRowBytes);
                    dstOff += m.tightRowBytes;
                }
            }
            if (copyValid && dstOff == writeJob.tightBytes.size())
            {
                if (FiredodoD3D12DiskBcnCache::instance().enqueueTightWriteAsync(std::move(writeJob)))
                {
                    ng.gpuBcnDiskQueuedTotal.fetch_add(1u, std::memory_order_relaxed);
                }
            }
        }
        pending.resize(writeKeepIdx);

        D3D12_RANGE writtenRange{0u, 0u};
        rbRes->Unmap(0u, &writtenRange);
    }

    bool drainDirectNativeGpuBcnQueueLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* phase,
        bool allowRemovedDevice) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.bcnComputeQueue || !ng.bcnComputeFence) return true;
        return drainNativeD3D12Queue(
            st.directPresentDevice ? st.directPresentDevice : ng.bcnDevice,
            ng.bcnComputeQueue,
            ng.bcnComputeFence,
            ng.bcnComputeFenceEvent,
            ng.bcnComputeFenceValue,
            phase,
            allowRemovedDevice);
    }

    void releaseDirectNativeGpuBcnLocked() noexcept
    {
        auto& ng = nextGenState();
        for (auto& v : sBcnPendingReadbacks) v.clear();

        if (ng.bcnComputeCmdList)
        {
            if (ng.bcnComputeCmdListOpen)
            {
                (void)ng.bcnComputeCmdList->Close();
                ng.bcnComputeCmdListOpen = false;
            }
            ng.bcnComputeCmdList->Release();
            ng.bcnComputeCmdList = nullptr;
        }
        ng.bcnComputeCmdListOpen = false;
        for (int i = 0; i < 3; ++i)
        {
            ng.bcnComputeSlotFenceValues[i] = 0u;
            if (ng.bcnComputeCmdAlloc[i])
            {
                ng.bcnComputeCmdAlloc[i]->Release();
                ng.bcnComputeCmdAlloc[i] = nullptr;
            }
            if (ng.bcnRawUploadRing[i])
            {
                if (ng.bcnRawUploadMapped[i])
                {
                    ng.bcnRawUploadRing[i]->Unmap(0u, nullptr);
                    ng.bcnRawUploadMapped[i] = nullptr;
                }
                ng.bcnRawUploadRing[i]->Release();
                ng.bcnRawUploadRing[i] = nullptr;
            }
            ng.bcnRawUploadCapBytes[i] = 0u;
            ng.bcnRawUploadBoundRes[i] = nullptr;
            if (ng.bcnReadbackRing[i])
            {
                ng.bcnReadbackRing[i]->Release();
                ng.bcnReadbackRing[i] = nullptr;
            }
            ng.bcnReadbackCapBytes[i] = 0u;
        }
        if (ng.bcnMipScratchDefault)
        {
            ng.bcnMipScratchDefault->Release();
            ng.bcnMipScratchDefault = nullptr;
        }
        ng.bcnMipScratchCapBytes = 0u;
        if (ng.bcnCompressedBlockDefault)
        {
            ng.bcnCompressedBlockDefault->Release();
            ng.bcnCompressedBlockDefault = nullptr;
        }
        ng.bcnCompressedBlockCapBytes = 0u;
        ng.bcnLastBoundSrvHeap = nullptr;
        ng.bcnLastSubmitFrame = 0u;
        ng.bcnLastSubmitTime = {};

        auto releasePso = [](ID3D12PipelineState*& p) noexcept {
            if (p) { p->Release(); p = nullptr; }
        };
        releasePso(ng.bcnUnpackMip0Pso);
        releasePso(ng.bcnDownsampleMipPso);
        releasePso(ng.bcnEncodeBc1Pso);
        releasePso(ng.bcnEncodeBc3Pso);
        releasePso(ng.bcnEncodeBc5Pso);
        releasePso(ng.bcnEncodeBc7Pso);
        if (ng.bcnRootSig)
        {
            ng.bcnRootSig->Release();
            ng.bcnRootSig = nullptr;
        }
        if (ng.bcnComputeQueue)
        {
            ng.bcnComputeQueue->Release();
            ng.bcnComputeQueue = nullptr;
        }
        if (ng.bcnComputeFence)
        {
            ng.bcnComputeFence->Release();
            ng.bcnComputeFence = nullptr;
        }
        if (ng.bcnComputeFenceEvent)
        {
            CloseHandle(ng.bcnComputeFenceEvent);
            ng.bcnComputeFenceEvent = nullptr;
        }
        ng.bcnDevice = nullptr;
        ng.bcnComputeFenceValue = 0u;
        ng.bcnComputeInitFailed = false;
    }

    // R116 (Punkt 7): Reclaim the 96 MiB GPU BCn DEFAULT scratch buffers (64 MiB mip scratch +
    // 32 MiB compressed blocks) after ~20 s of compute-queue idleness while keeping the queue,
    // fence, PSOs, and allocators alive. ensureDirectNativeGpuBcnReadyLocked() recreates them
    // transparently on the next texture upload burst.
    bool releaseIdleDirectNativeGpuBcnScratchLocked(
        FiredodoD3D12NativeCutoverState& /*st*/,
        U64 curViewerFrame) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.bcnMipScratchDefault && !ng.bcnCompressedBlockDefault)
        {
            return false;
        }
        if (ng.bcnComputeCmdListOpen)
        {
            return false;
        }
        constexpr U64 kIdleReclaimFrames = 1200u;
        constexpr std::chrono::seconds kIdleReclaimMinWallSeconds{30};
        if (ng.bcnLastSubmitFrame == 0u || curViewerFrame <= ng.bcnLastSubmitFrame + kIdleReclaimFrames)
        {
            return false;
        }
        if (ng.bcnLastSubmitTime.time_since_epoch().count() != 0 &&
            (std::chrono::steady_clock::now() - ng.bcnLastSubmitTime) < kIdleReclaimMinWallSeconds)
        {
            return false;
        }
        for (U32 s = 0u; s < 3u; ++s)
        {
            if (isDirectNativeGpuBcnSlotBusyLocked(ng, s) || !sBcnPendingReadbacks[s].empty())
            {
                return false;
            }
        }
        if (ng.bcnMipScratchDefault)
        {
            ng.bcnMipScratchDefault->Release();
            ng.bcnMipScratchDefault = nullptr;
        }
        ng.bcnMipScratchCapBytes = 0u;
        if (ng.bcnCompressedBlockDefault)
        {
            ng.bcnCompressedBlockDefault->Release();
            ng.bcnCompressedBlockDefault = nullptr;
        }
        ng.bcnCompressedBlockCapBytes = 0u;
        ng.bcnLastBoundSrvHeap = nullptr;
        ng.bcnPoolIdleReclaimsTotal.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }

    bool ensureDirectNativeGpuBcnPipelineAndBuffersLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        U32 neededRawBytes,
        U32 neededReadbackBytes,
        bool allowBlockingWait) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u || neededRawBytes > kGpuBcnMaxRawUploadBytesPerSlot)
        {
            return false;
        }
        auto& ng = nextGenState();
        if (ng.bcnDevice && ng.bcnDevice != dev)
        {
            (void)drainDirectNativeGpuBcnQueueLocked(st, "bcn-device-switch", true);
            releaseDirectNativeGpuBcnLocked();
        }
        ng.bcnDevice = dev;

        if (!ng.bcnRootSig)
        {
            D3D12_DESCRIPTOR_RANGE srvRange = {};
            srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            srvRange.NumDescriptors = 2u;
            srvRange.BaseShaderRegister = 0u;
            srvRange.RegisterSpace = 0u;
            srvRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_DESCRIPTOR_RANGE uavRange = {};
            uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
            uavRange.NumDescriptors = 2u;
            uavRange.BaseShaderRegister = 0u;
            uavRange.RegisterSpace = 0u;
            uavRange.OffsetInDescriptorsFromTableStart = 0u;

            D3D12_ROOT_PARAMETER params[3] = {};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[0].Constants.ShaderRegister = 0u;
            params[0].Constants.RegisterSpace = 0u;
            params[0].Constants.Num32BitValues = 16u;
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[1].DescriptorTable.NumDescriptorRanges = 1u;
            params[1].DescriptorTable.pDescriptorRanges = &srvRange;
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[2].DescriptorTable.NumDescriptorRanges = 1u;
            params[2].DescriptorTable.pDescriptorRanges = &uavRange;
            params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
            rsDesc.NumParameters = 3u;
            rsDesc.pParameters = params;
            rsDesc.NumStaticSamplers = 0u;
            rsDesc.pStaticSamplers = nullptr;
            rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

            if (!firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
                    dev, rsDesc, L"Firedodo_GpuBcnRootSig", ng.bcnRootSig))
            {
                return false;
            }
        }

        if (!ng.bcnUnpackMip0Pso || !ng.bcnDownsampleMipPso ||
            !ng.bcnEncodeBc1Pso || !ng.bcnEncodeBc3Pso || !ng.bcnEncodeBc5Pso ||
            !ng.bcnEncodeBc7Pso)
        {
            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            const char* hlsl = firedodoGetGpuBcnMipAndCompressComputeHlsl();
            const std::size_t hlslLen = hlsl ? std::strlen(hlsl) : 0u;
            if (!hlsl || hlslLen == 0u) return false;

            auto buildCsPso = [&](const char* cacheKey, const char* entry, ID3D12PipelineState*& outPso) noexcept -> bool {
                if (outPso) return true;
                std::vector<std::uint8_t> csBytes;
                if (!firedodoCompileD3D12HlslBytecode(dev, cacheKey, hlsl, hlslLen, entry, "cs", true, csBytes))
                {
                    return false;
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
                desc.pRootSignature = ng.bcnRootSig;
                desc.CS = {csBytes.data(), csBytes.size()};
                std::wstring psoLibName;
                if (cacheKey)
                {
                    for (const char* p = cacheKey; *p != '\0'; ++p)
                    {
                        psoLibName.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*p)));
                    }
                }
                return SUCCEEDED(::firedodoLoadOrCreateComputePso(
                    dev,
                    psoLibName.empty() ? L"gpu_bcn_cs_v1" : psoLibName.c_str(),
                    desc,
                    &outPso)) && outPso != nullptr;
            };

            const bool okPsos =
                buildCsPso("gpu_bcn_unpack_mip0_cs_v1", "CSUnpackBaseMip0Main", ng.bcnUnpackMip0Pso) &&
                buildCsPso("gpu_bcn_downsample_mip_cs_v2", "CSDownsampleMipPyramidMain", ng.bcnDownsampleMipPso) &&
                buildCsPso("gpu_bcn_encode_bc1_cs_v1", "CSEncodeBc1Main", ng.bcnEncodeBc1Pso) &&
                buildCsPso("gpu_bcn_encode_bc3_cs_v1", "CSEncodeBc3Main", ng.bcnEncodeBc3Pso) &&
                buildCsPso("gpu_bcn_encode_bc5_cs_v1", "CSEncodeBc5Main", ng.bcnEncodeBc5Pso) &&
                buildCsPso("gpu_bcn_encode_bc7_cs_v2", "CSBcnEncodeBc7Main", ng.bcnEncodeBc7Pso);
            saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);
            if (!okPsos) return false;
        }

        D3D12_HEAP_PROPERTIES defaultHeap = {};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        defaultHeap.CreationNodeMask = 1u;
        defaultHeap.VisibleNodeMask = 1u;

        bool needAllSlotDescInit = false;
        if (!ng.bcnMipScratchDefault)
        {
            D3D12_RESOURCE_DESC bufDesc = {};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = kGpuBcnMipScratchBytes;
            bufDesc.Height = 1u;
            bufDesc.DepthOrArraySize = 1;
            bufDesc.MipLevels = 1;
            bufDesc.Format = DXGI_FORMAT_UNKNOWN;
            bufDesc.SampleDesc.Count = 1u;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.bcnMipScratchDefault))) ||
                !ng.bcnMipScratchDefault)
            {
                return false;
            }
            (void)ng.bcnMipScratchDefault->SetName(L"Firedodo_GpuBcnMipScratch");
            ng.bcnMipScratchCapBytes = kGpuBcnMipScratchBytes;
            needAllSlotDescInit = true;
        }

        if (!ng.bcnCompressedBlockDefault)
        {
            D3D12_RESOURCE_DESC bufDesc = {};
            bufDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            bufDesc.Width = kGpuBcnCompressedBlockBytes;
            bufDesc.Height = 1u;
            bufDesc.DepthOrArraySize = 1;
            bufDesc.MipLevels = 1;
            bufDesc.Format = DXGI_FORMAT_UNKNOWN;
            bufDesc.SampleDesc.Count = 1u;
            bufDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            bufDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap, D3D12_HEAP_FLAG_NONE, &bufDesc,
                    D3D12_RESOURCE_STATE_COMMON, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.bcnCompressedBlockDefault))) ||
                !ng.bcnCompressedBlockDefault)
            {
                return false;
            }
            (void)ng.bcnCompressedBlockDefault->SetName(L"Firedodo_GpuBcnCompressedBlocks");
            ng.bcnCompressedBlockCapBytes = kGpuBcnCompressedBlockBytes;
            needAllSlotDescInit = true;
        }

        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u)
        {
            return false;
        }
        if (ng.bcnLastBoundSrvHeap != st.directPresentSrvHeap)
        {
            ng.bcnLastBoundSrvHeap = st.directPresentSrvHeap;
            needAllSlotDescInit = true;
        }

        if (needAllSlotDescInit)
        {
            // Ensure no in-flight async BCN batch on another slot still reads old descriptors before initializing [0..2].
            (void)drainDirectNativeGpuBcnQueueLocked(st, "gpu-bcn-unified-heap-init", true);
            for (U32 s = 0u; s < 3u; ++s)
            {
                writeGpuBcnSlotDescriptorsLocked(dev, ng, s);
            }
        }

        if (neededRawBytes > ng.bcnRawUploadCapBytes[slot] || !ng.bcnRawUploadRing[slot] || !ng.bcnRawUploadMapped[slot])
        {
            if (isDirectNativeGpuBcnSlotBusyLocked(ng, slot))
            {
                if (!allowBlockingWait || !ng.bcnComputeFenceEvent ||
                    !waitForDirectNativeFenceLocked(
                        ng.bcnComputeFence, ng.bcnComputeFenceEvent, ng.bcnComputeSlotFenceValues[slot], "gpu-bcn-slot-ring-grow"))
                {
                    return false;
                }
            }
            constexpr U32 kAlignChunk = 4u * 1024u * 1024u;
            const U32 allocBytes = std::min<U32>(
                kGpuBcnMaxRawUploadBytesPerSlot,
                std::max<U32>(8u * 1024u * 1024u, (neededRawBytes + (kAlignChunk - 1u)) & ~(kAlignChunk - 1u)));
            if (ng.bcnRawUploadRing[slot])
            {
                if (ng.bcnRawUploadMapped[slot])
                {
                    ng.bcnRawUploadRing[slot]->Unmap(0u, nullptr);
                    ng.bcnRawUploadMapped[slot] = nullptr;
                }
                ng.bcnRawUploadRing[slot]->Release();
                ng.bcnRawUploadRing[slot] = nullptr;
                ng.bcnRawUploadCapBytes[slot] = 0u;
            }

            D3D12_HEAP_PROPERTIES uploadHeap = {};
            uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
            uploadHeap.CreationNodeMask = 1u;
            uploadHeap.VisibleNodeMask = 1u;

            D3D12_RESOURCE_DESC upDesc = {};
            upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            upDesc.Width = allocBytes;
            upDesc.Height = 1u;
            upDesc.DepthOrArraySize = 1;
            upDesc.MipLevels = 1;
            upDesc.Format = DXGI_FORMAT_UNKNOWN;
            upDesc.SampleDesc.Count = 1u;
            upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            upDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

            if (FAILED(dev->CreateCommittedResource(
                    &uploadHeap, D3D12_HEAP_FLAG_NONE, &upDesc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                    __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.bcnRawUploadRing[slot]))) ||
                !ng.bcnRawUploadRing[slot])
            {
                return false;
            }
            (void)ng.bcnRawUploadRing[slot]->SetName(L"Firedodo_GpuBcnRawUploadRing");
            D3D12_RANGE noRead{0u, 0u};
            if (FAILED(ng.bcnRawUploadRing[slot]->Map(0u, &noRead, &ng.bcnRawUploadMapped[slot])) ||
                !ng.bcnRawUploadMapped[slot])
            {
                ng.bcnRawUploadRing[slot]->Release();
                ng.bcnRawUploadRing[slot] = nullptr;
                return false;
            }
            ng.bcnRawUploadCapBytes[slot] = allocBytes;
            writeGpuBcnSlotDescriptorsLocked(dev, ng, slot);
        }
        else if (ng.bcnRawUploadBoundRes[slot] != ng.bcnRawUploadRing[slot])
        {
            if (isDirectNativeGpuBcnSlotBusyLocked(ng, slot))
            {
                if (!allowBlockingWait || !ng.bcnComputeFenceEvent ||
                    !waitForDirectNativeFenceLocked(
                        ng.bcnComputeFence, ng.bcnComputeFenceEvent, ng.bcnComputeSlotFenceValues[slot], "gpu-bcn-slot-desc-sync"))
                {
                    return false;
                }
            }
            writeGpuBcnSlotDescriptorsLocked(dev, ng, slot);
        }

        if (neededReadbackBytes > 0u && neededReadbackBytes <= kGpuBcnReadbackBytesPerSlot &&
            (neededReadbackBytes > ng.bcnReadbackCapBytes[slot] || !ng.bcnReadbackRing[slot]))
        {
            // Only reallocate readback if no unharvested items remain on this slot.
            if (sBcnPendingReadbacks[slot].empty())
            {
                constexpr U32 kRbChunk = 4u * 1024u * 1024u;
                const U32 rbBytes = std::min<U32>(
                    kGpuBcnReadbackBytesPerSlot,
                    std::max<U32>(4u * 1024u * 1024u, (neededReadbackBytes + (kRbChunk - 1u)) & ~(kRbChunk - 1u)));
                if (ng.bcnReadbackRing[slot])
                {
                    ng.bcnReadbackRing[slot]->Release();
                    ng.bcnReadbackRing[slot] = nullptr;
                    ng.bcnReadbackCapBytes[slot] = 0u;
                }
                D3D12_HEAP_PROPERTIES rbHeap = {};
                rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                rbHeap.CreationNodeMask = 1u;
                rbHeap.VisibleNodeMask = 1u;

                D3D12_RESOURCE_DESC rbDesc = {};
                rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rbDesc.Width = rbBytes;
                rbDesc.Height = 1u;
                rbDesc.DepthOrArraySize = 1;
                rbDesc.MipLevels = 1;
                rbDesc.Format = DXGI_FORMAT_UNKNOWN;
                rbDesc.SampleDesc.Count = 1u;
                rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                rbDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

                if (SUCCEEDED(dev->CreateCommittedResource(
                        &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        __uuidof(ID3D12Resource), reinterpret_cast<void**>(&ng.bcnReadbackRing[slot]))) &&
                    ng.bcnReadbackRing[slot])
                {
                    (void)ng.bcnReadbackRing[slot]->SetName(L"Firedodo_GpuBcnReadbackRing");
                    ng.bcnReadbackCapBytes[slot] = rbBytes;
                }
            }
        }

        return true;
    }

    bool ensureDirectNativeGpuBcnComputeQueueReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        bool allowBlockingWait) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u) return false;
        auto& ng = nextGenState();
        if (ng.bcnComputeInitFailed) return false;

        if (!ng.bcnComputeQueue)
        {
            D3D12_COMMAND_QUEUE_DESC qDesc = {};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
            qDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
            qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
            qDesc.NodeMask = 0u;
            if (FAILED(dev->CreateCommandQueue(
                    &qDesc, __uuidof(ID3D12CommandQueue),
                    reinterpret_cast<void**>(&ng.bcnComputeQueue))) || !ng.bcnComputeQueue)
            {
                ng.bcnComputeInitFailed = true;
                return false;
            }
            (void)ng.bcnComputeQueue->SetName(L"Firedodo_GpuBcnComputeQueue");
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.bcnComputeCmdAlloc[i])
            {
                if (FAILED(dev->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_COMPUTE,
                        __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&ng.bcnComputeCmdAlloc[i]))) || !ng.bcnComputeCmdAlloc[i])
                {
                    ng.bcnComputeInitFailed = true;
                    return false;
                }
            }
        }
        if (!ng.bcnComputeCmdList)
        {
            if (FAILED(dev->CreateCommandList(
                    0u, D3D12_COMMAND_LIST_TYPE_COMPUTE, ng.bcnComputeCmdAlloc[0], nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&ng.bcnComputeCmdList))) || !ng.bcnComputeCmdList)
            {
                ng.bcnComputeInitFailed = true;
                return false;
            }
            (void)ng.bcnComputeCmdList->Close();
            ng.bcnComputeCmdListOpen = false;
        }
        if (!ng.bcnComputeFence)
        {
            if (FAILED(dev->CreateFence(
                    0u, D3D12_FENCE_FLAG_NONE,
                    __uuidof(ID3D12Fence),
                    reinterpret_cast<void**>(&ng.bcnComputeFence))) || !ng.bcnComputeFence)
            {
                ng.bcnComputeInitFailed = true;
                return false;
            }
            (void)ng.bcnComputeFence->SetName(L"Firedodo_GpuBcnComputeFence");
            ng.bcnComputeFenceValue = 0u;
        }
        if (!ng.bcnComputeFenceEvent)
        {
            ng.bcnComputeFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!ng.bcnComputeFenceEvent)
            {
                ng.bcnComputeInitFailed = true;
                return false;
            }
        }
        if (ng.bcnComputeCmdListOpen)
        {
            (void)ng.bcnComputeCmdList->Close();
            ng.bcnComputeCmdListOpen = false;
        }
        if (isDirectNativeGpuBcnSlotBusyLocked(ng, slot))
        {
            if (!allowBlockingWait ||
                !waitForDirectNativeFenceLocked(
                    ng.bcnComputeFence, ng.bcnComputeFenceEvent, ng.bcnComputeSlotFenceValues[slot], "gpu-bcn-compute-slot"))
            {
                return false;
            }
        }
        if (FAILED(ng.bcnComputeCmdAlloc[slot]->Reset()) ||
            FAILED(ng.bcnComputeCmdList->Reset(ng.bcnComputeCmdAlloc[slot], nullptr)))
        {
            ng.bcnComputeCmdListOpen = false;
            return false;
        }
        ng.bcnComputeCmdListOpen = true;
        bindUnifiedDescriptorHeaps(ng.bcnComputeCmdList, st.directPresentSrvHeap, nullptr, nullptr);
        return true;
    }

    bool drainDirectNativeSceneComputeQueueLocked(
        FiredodoD3D12NativeCutoverState& st,
        const char* phase,
        bool allowRemovedDevice) noexcept
    {
        auto& ng = nextGenState();
        if (!ng.sceneComputeQueue || !ng.sceneComputeFence) return true;
        return drainNativeD3D12Queue(
            st.directPresentDevice ? st.directPresentDevice : ng.sceneComputeDevice,
            ng.sceneComputeQueue,
            ng.sceneComputeFence,
            ng.sceneComputeFenceEvent,
            ng.sceneComputeFenceValue,
            phase,
            allowRemovedDevice);
    }

    void releaseDirectNativeSceneComputeQueueLocked() noexcept
    {
        auto& ng = nextGenState();
        if (ng.sceneComputeCmdList)
        {
            if (ng.sceneComputeCmdListOpen)
            {
                (void)ng.sceneComputeCmdList->Close();
                ng.sceneComputeCmdListOpen = false;
            }
            ng.sceneComputeCmdList->Release();
            ng.sceneComputeCmdList = nullptr;
        }
        ng.sceneComputeCmdListOpen = false;
        if (ng.sceneComputeEpilogueCmdList)
        {
            if (ng.sceneComputeEpilogueCmdListOpen)
            {
                (void)ng.sceneComputeEpilogueCmdList->Close();
                ng.sceneComputeEpilogueCmdListOpen = false;
            }
            ng.sceneComputeEpilogueCmdList->Release();
            ng.sceneComputeEpilogueCmdList = nullptr;
        }
        ng.sceneComputeEpilogueCmdListOpen = false;
        for (U32 i = 0u; i < 3u; ++i)
        {
            ng.sceneComputeSlotFenceValues[i] = 0u;
            if (ng.sceneComputeCmdAlloc[i])
            {
                ng.sceneComputeCmdAlloc[i]->Release();
                ng.sceneComputeCmdAlloc[i] = nullptr;
            }
            ng.sceneComputeEpilogueSlotFenceValues[i] = 0u;
            if (ng.sceneComputeEpilogueCmdAlloc[i])
            {
                ng.sceneComputeEpilogueCmdAlloc[i]->Release();
                ng.sceneComputeEpilogueCmdAlloc[i] = nullptr;
            }
        }
        if (ng.sceneComputeTsQueryHeap)
        {
            ng.sceneComputeTsQueryHeap->Release();
            ng.sceneComputeTsQueryHeap = nullptr;
        }
        if (ng.sceneComputeTsReadback)
        {
            ng.sceneComputeTsReadback->Release();
            ng.sceneComputeTsReadback = nullptr;
        }
        ng.sceneComputeTsFreq = 0u;
        for (int i = 0; i < 3; ++i)
        {
            ng.sceneComputeTsValidMask[i] = 0u;
        }
        ng.sceneComputeClockCal = firedodo_d3d12_caps::QueueClockCalibration{};
        if (ng.sceneComputeQueue)
        {
            ng.sceneComputeQueue->Release();
            ng.sceneComputeQueue = nullptr;
        }
        if (ng.sceneComputeFence)
        {
            ng.sceneComputeFence->Release();
            ng.sceneComputeFence = nullptr;
        }
        if (ng.directToComputeFence)
        {
            ng.directToComputeFence->Release();
            ng.directToComputeFence = nullptr;
        }
        if (ng.sceneComputeFenceEvent)
        {
            CloseHandle(ng.sceneComputeFenceEvent);
            ng.sceneComputeFenceEvent = nullptr;
        }
        ng.sceneComputeDevice = nullptr;
        ng.sceneComputeFenceValue = 0u;
        ng.directToComputeFenceValue = 0u;
        ng.sceneComputeInitFailed = false;
    }

    bool ensureDirectNativeSceneComputeQueueReadyLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u) return false;
        auto& ng = nextGenState();
        if (ng.sceneComputeDevice && ng.sceneComputeDevice != dev)
        {
            (void)drainDirectNativeSceneComputeQueueLocked(st, "scene-compute-device-switch", true);
            releaseDirectNativeSceneComputeQueueLocked();
        }
        if (ng.sceneComputeInitFailed) return false;

        if (!ng.sceneComputeQueue)
        {
            D3D12_COMMAND_QUEUE_DESC qDesc = {};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
            qDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
            qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
            qDesc.NodeMask = 0u;
            if (FAILED(dev->CreateCommandQueue(
                    &qDesc, __uuidof(ID3D12CommandQueue),
                    reinterpret_cast<void**>(&ng.sceneComputeQueue))) || !ng.sceneComputeQueue)
            {
                ng.sceneComputeInitFailed = true;
                return false;
            }
            (void)ng.sceneComputeQueue->SetName(L"Firedodo_SceneComputeQueue");
            ng.sceneComputeDevice = dev;
            UINT64 compFreq = 0u;
            if (SUCCEEDED(ng.sceneComputeQueue->GetTimestampFrequency(&compFreq)) && compFreq > 0u)
            {
                ng.sceneComputeTsFreq = compFreq;
            }
            if (ng.sceneComputeTsFreq > 0u && !ng.sceneComputeTsQueryHeap)
            {
                D3D12_QUERY_HEAP_DESC qh{};
                qh.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
                qh.Count = 3u * DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame;
                qh.NodeMask = 0u;
                if (SUCCEEDED(dev->CreateQueryHeap(
                        &qh, __uuidof(ID3D12QueryHeap),
                        reinterpret_cast<void**>(&ng.sceneComputeTsQueryHeap))) && ng.sceneComputeTsQueryHeap)
                {
                    (void)ng.sceneComputeTsQueryHeap->SetName(L"Firedodo_ComputeTsQueryHeap");
                }
            }
            if (ng.sceneComputeTsQueryHeap && !ng.sceneComputeTsReadback)
            {
                D3D12_HEAP_PROPERTIES rbHeap{};
                rbHeap.Type = D3D12_HEAP_TYPE_READBACK;
                rbHeap.CreationNodeMask = 1u;
                rbHeap.VisibleNodeMask = 1u;
                D3D12_RESOURCE_DESC rbDesc{};
                rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rbDesc.Width = 3u * static_cast<UINT64>(DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame) * sizeof(UINT64);
                rbDesc.Height = 1u;
                rbDesc.DepthOrArraySize = 1;
                rbDesc.MipLevels = 1;
                rbDesc.Format = DXGI_FORMAT_UNKNOWN;
                rbDesc.SampleDesc.Count = 1u;
                rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if (SUCCEEDED(dev->CreateCommittedResource(
                        &rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc,
                        D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                        __uuidof(ID3D12Resource),
                        reinterpret_cast<void**>(&ng.sceneComputeTsReadback))) && ng.sceneComputeTsReadback)
                {
                    (void)ng.sceneComputeTsReadback->SetName(L"Firedodo_ComputeTsReadback");
                }
            }
        }
        for (U32 i = 0u; i < 3u; ++i)
        {
            if (!ng.sceneComputeCmdAlloc[i])
            {
                if (FAILED(dev->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_COMPUTE,
                        __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&ng.sceneComputeCmdAlloc[i]))) || !ng.sceneComputeCmdAlloc[i])
                {
                    ng.sceneComputeInitFailed = true;
                    return false;
                }
            }
            if (!ng.sceneComputeEpilogueCmdAlloc[i])
            {
                if (FAILED(dev->CreateCommandAllocator(
                        D3D12_COMMAND_LIST_TYPE_COMPUTE,
                        __uuidof(ID3D12CommandAllocator),
                        reinterpret_cast<void**>(&ng.sceneComputeEpilogueCmdAlloc[i]))) || !ng.sceneComputeEpilogueCmdAlloc[i])
                {
                    ng.sceneComputeInitFailed = true;
                    return false;
                }
            }
        }
        if (!ng.sceneComputeCmdList)
        {
            if (FAILED(dev->CreateCommandList(
                    0u, D3D12_COMMAND_LIST_TYPE_COMPUTE, ng.sceneComputeCmdAlloc[0], nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&ng.sceneComputeCmdList))) || !ng.sceneComputeCmdList)
            {
                ng.sceneComputeInitFailed = true;
                return false;
            }
            (void)ng.sceneComputeCmdList->Close();
            ng.sceneComputeCmdListOpen = false;
        }
        if (!ng.sceneComputeEpilogueCmdList)
        {
            if (FAILED(dev->CreateCommandList(
                    0u, D3D12_COMMAND_LIST_TYPE_COMPUTE, ng.sceneComputeEpilogueCmdAlloc[0], nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&ng.sceneComputeEpilogueCmdList))) || !ng.sceneComputeEpilogueCmdList)
            {
                ng.sceneComputeInitFailed = true;
                return false;
            }
            (void)ng.sceneComputeEpilogueCmdList->Close();
            ng.sceneComputeEpilogueCmdListOpen = false;
        }
        if (!ng.sceneComputeFence)
        {
            if (FAILED(dev->CreateFence(
                    0u, D3D12_FENCE_FLAG_NONE,
                    __uuidof(ID3D12Fence),
                    reinterpret_cast<void**>(&ng.sceneComputeFence))) || !ng.sceneComputeFence)
            {
                ng.sceneComputeInitFailed = true;
                return false;
            }
            (void)ng.sceneComputeFence->SetName(L"Firedodo_SceneComputeFence");
            ng.sceneComputeFenceValue = 0u;
        }
        if (!ng.directToComputeFence)
        {
            if (FAILED(dev->CreateFence(
                    0u, D3D12_FENCE_FLAG_NONE,
                    __uuidof(ID3D12Fence),
                    reinterpret_cast<void**>(&ng.directToComputeFence))) || !ng.directToComputeFence)
            {
                ng.sceneComputeInitFailed = true;
                return false;
            }
            (void)ng.directToComputeFence->SetName(L"Firedodo_DirectToComputeFence");
            ng.directToComputeFenceValue = 0u;
        }
        if (!ng.sceneComputeFenceEvent)
        {
            ng.sceneComputeFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (!ng.sceneComputeFenceEvent)
            {
                ng.sceneComputeInitFailed = true;
                return false;
            }
        }
        return true;
    }

    std::atomic<U32> sUnifiedAsyncHeapSwitchCount{0u};

    bool beginDirectNativeSceneComputePreGfxListLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        if (!ensureDirectNativeSceneComputeQueueReadyLocked(st, slot)) return false;
        auto& ng = nextGenState();
        if (ng.sceneComputeCmdListOpen) return true;
        if (ng.sceneComputeSlotFenceValues[slot] > 0u &&
            !waitForDirectNativeFenceLocked(
                ng.sceneComputeFence, ng.sceneComputeFenceEvent,
                ng.sceneComputeSlotFenceValues[slot], "scene-compute-pregfx-slot"))
        {
            return false;
        }
        if (FAILED(ng.sceneComputeCmdAlloc[slot]->Reset()) ||
            FAILED(ng.sceneComputeCmdList->Reset(ng.sceneComputeCmdAlloc[slot], nullptr)))
        {
            ng.sceneComputeCmdListOpen = false;
            return false;
        }
        ng.sceneComputeCmdListOpen = true;
        ng.sceneComputeTsValidMask[slot] &= static_cast<U8>(~1u);
        if (ng.sceneComputeTsQueryHeap && ng.sceneComputeTsReadback)
        {
            ng.sceneComputeCmdList->EndQuery(
                ng.sceneComputeTsQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame + 0u);
        }
        bindUnifiedDescriptorHeaps(ng.sceneComputeCmdList, st.directPresentSrvHeap, nullptr, nullptr);
        sUnifiedAsyncHeapSwitchCount.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }

    bool beginDirectNativeSceneComputeEpilogueListLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        if (!ensureDirectNativeSceneComputeQueueReadyLocked(st, slot)) return false;
        auto& ng = nextGenState();
        if (ng.sceneComputeEpilogueCmdListOpen) return true;
        if (ng.sceneComputeEpilogueSlotFenceValues[slot] > 0u &&
            !waitForDirectNativeFenceLocked(
                ng.sceneComputeFence, ng.sceneComputeFenceEvent,
                ng.sceneComputeEpilogueSlotFenceValues[slot], "scene-compute-epilogue-slot"))
        {
            return false;
        }
        if (FAILED(ng.sceneComputeEpilogueCmdAlloc[slot]->Reset()) ||
            FAILED(ng.sceneComputeEpilogueCmdList->Reset(ng.sceneComputeEpilogueCmdAlloc[slot], nullptr)))
        {
            ng.sceneComputeEpilogueCmdListOpen = false;
            return false;
        }
        ng.sceneComputeEpilogueCmdListOpen = true;
        ng.sceneComputeTsValidMask[slot] &= static_cast<U8>(~2u);
        if (ng.sceneComputeTsQueryHeap && ng.sceneComputeTsReadback)
        {
            ng.sceneComputeEpilogueCmdList->EndQuery(
                ng.sceneComputeTsQueryHeap,
                D3D12_QUERY_TYPE_TIMESTAMP,
                slot * DirectNativeNextGenState::kSceneComputeTsSlotsPerFrame + 2u);
        }
        bindUnifiedDescriptorHeaps(ng.sceneComputeEpilogueCmdList, st.directPresentSrvHeap, nullptr, nullptr);
        sUnifiedAsyncHeapSwitchCount.fetch_add(1u, std::memory_order_relaxed);
        return true;
    }

    bool beginDirectNativeSecondaryDirectListLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        ID3D12CommandAllocator* (&allocs)[3],
        ID3D12GraphicsCommandList*& cmdList,
        bool countHeapSwitch) noexcept
    {
        ID3D12Device* dev = st.directPresentDevice;
        if (!dev || slot >= 3u) return false;
        auto& ng = nextGenState();
        if (!allocs[slot] &&
            FAILED(dev->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                __uuidof(ID3D12CommandAllocator),
                reinterpret_cast<void**>(&allocs[slot]))))
        {
            return false;
        }
        if (FAILED(allocs[slot]->Reset()))
        {
            return false;
        }
        if (!cmdList)
        {
            if (FAILED(dev->CreateCommandList(
                    0u,
                    D3D12_COMMAND_LIST_TYPE_DIRECT,
                    allocs[slot],
                    nullptr,
                    __uuidof(ID3D12GraphicsCommandList),
                    reinterpret_cast<void**>(&cmdList))) ||
                !cmdList)
            {
                return false;
            }
        }
        else if (FAILED(cmdList->Reset(allocs[slot], nullptr)))
        {
            return false;
        }
        bindUnifiedDescriptorHeaps(cmdList, st.directPresentSrvHeap, ng.bindlessSamplerHeap, nullptr);
        if (countHeapSwitch)
        {
            sUnifiedAsyncHeapSwitchCount.fetch_add(1u, std::memory_order_relaxed);
        }
        return true;
    }

    bool beginDirectNativeAsyncEpilogueDirectBListLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        auto& ng = nextGenState();
        return beginDirectNativeSecondaryDirectListLocked(
            st, slot, ng.asyncEpilogueDirectBAlloc, ng.asyncEpilogueDirectBList, true);
    }

    bool beginDirectNativeUiOverlapListLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        auto& ng = nextGenState();
        return beginDirectNativeSecondaryDirectListLocked(
            st, slot, ng.uiOverlapDirectAlloc, ng.uiOverlapDirectList, true);
    }


    U32 resolveDesiredDirectNativeShadowMapDim() noexcept
    {
        FiredodoRenderSettingsSnapshot rtSettingsFallback{};
        const auto& rtSettings = firedodoCoreActiveRenderSettings(rtSettingsFallback);
        const float rawScale = rtSettings.renderShadowResolutionScale;
        const float scale = std::isfinite(rawScale)
            ? std::clamp(rawScale, 0.25f, 2.0f)
            : 1.0f;
        if (scale < 0.75f)
        {
            return 1024u;
        }
        // When DXR hardware sun shadows actively replace CSM on all opaque & alpha-mask geometry,
        // CSM only feeds translucent forward-alpha, water, and volumetric fog (6.6 mm C0 texels at 2048).
        // Capping at 2048 cuts shadow fill by 4x and frees ~402 MB Dedicated VRAM for world textures.
        const bool dxrSunShadowsActive =
            firedodoGetActiveDxrQualityTier() >= 1u &&
            rtSettings.renderDxrTraceShadowMask &&
            rtSettings.renderRtxReplaceShadows;
        if (scale > 1.5f && !dxrSunShadowsActive)
        {
            return 4096u;
        }
        return kDirectNativeShadowMapDim;
    }


    LoginBgWarmupState& loginBgWarmupState() noexcept
    {
        static LoginBgWarmupState* sState = new LoginBgWarmupState();
        return *sState;
    }

    void releaseLoginBgWarmupPsosLocked(LoginBgWarmupState& ws) noexcept
    {
        auto rel = [](ID3D12PipelineState*& p) noexcept {
            if (p) { p->Release(); p = nullptr; }
        };
        rel(ws.dlssReactiveCsPso);
        rel(ws.bcnUnpackMip0Pso);
        rel(ws.bcnDownsampleMipPso);
        rel(ws.bcnEncodeBc1Pso);
        rel(ws.bcnEncodeBc3Pso);
        rel(ws.bcnEncodeBc5Pso);
        rel(ws.bcnEncodeBc7Pso);
    }

    void stopAndJoinLoginWarmupWorker() noexcept
    {
        auto& ws = loginBgWarmupState();
        ws.stopRequested.store(true, std::memory_order_release);
        std::thread toJoin;
        {
            std::lock_guard<std::mutex> lock(ws.mutex);
            if (ws.worker.joinable())
            {
                toJoin = std::move(ws.worker);
            }
        }
        if (toJoin.joinable())
        {
            toJoin.join();
        }
        {
            std::lock_guard<std::mutex> lock(ws.mutex);
            releaseLoginBgWarmupPsosLocked(ws);
            ws.targetDevice = nullptr;
            ws.started = false;
            ws.completed = false;
            ws.stopRequested.store(false, std::memory_order_release);
        }
    }

    bool ensureGpuBcnRootSigLocked(ID3D12Device* dev, DirectNativeNextGenState& ng) noexcept
    {
        if (!dev) return false;
        if (ng.bcnRootSig) return true;

        D3D12_DESCRIPTOR_RANGE srvRange = {};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 2u;
        srvRange.BaseShaderRegister = 0u;
        srvRange.RegisterSpace = 0u;
        srvRange.OffsetInDescriptorsFromTableStart = 0u;

        D3D12_DESCRIPTOR_RANGE uavRange = {};
        uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
        uavRange.NumDescriptors = 2u;
        uavRange.BaseShaderRegister = 0u;
        uavRange.RegisterSpace = 0u;
        uavRange.OffsetInDescriptorsFromTableStart = 0u;

        D3D12_ROOT_PARAMETER params[3] = {};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.ShaderRegister = 0u;
        params[0].Constants.RegisterSpace = 0u;
        params[0].Constants.Num32BitValues = 16u;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1u;
        params[1].DescriptorTable.pDescriptorRanges = &srvRange;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable.NumDescriptorRanges = 1u;
        params[2].DescriptorTable.pDescriptorRanges = &uavRange;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
        rsDesc.NumParameters = 3u;
        rsDesc.pParameters = params;
        rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        return firedodo_d3d12_root_sig::createRootSignature1_1OrFallback(
            dev, rsDesc, L"Firedodo_GpuBcnRootSig", ng.bcnRootSig);
    }

    void adoptLoginBgWarmupResultsLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        auto& ws = loginBgWarmupState();
        std::lock_guard<std::mutex> lock(ws.mutex);
        if (!ws.completed || ws.targetDevice != st.directPresentDevice)
        {
            return;
        }
        auto& ng = nextGenState();
        auto adopt = [](ID3D12PipelineState*& dst, ID3D12PipelineState*& src) noexcept {
            if (!src) return;
            if (!dst)
            {
                dst = src;
                src = nullptr;
            }
            else
            {
                src->Release();
                src = nullptr;
            }
        };
        adopt(ng.dlssReactiveCsPso, ws.dlssReactiveCsPso);
        adopt(ng.bcnUnpackMip0Pso, ws.bcnUnpackMip0Pso);
        adopt(ng.bcnDownsampleMipPso, ws.bcnDownsampleMipPso);
        adopt(ng.bcnEncodeBc1Pso, ws.bcnEncodeBc1Pso);
        adopt(ng.bcnEncodeBc3Pso, ws.bcnEncodeBc3Pso);
        adopt(ng.bcnEncodeBc5Pso, ws.bcnEncodeBc5Pso);
        adopt(ng.bcnEncodeBc7Pso, ws.bcnEncodeBc7Pso);
    }

    // Incremental pre-world login frame DXIL/PSO warmup (offloaded to background worker when ID3D12Device1 is live).
    // STRICT INVARIANT: Pure DXIL/SM50 shader & D3D12 PSO compilation ONLY — ZERO NGX, ZERO CUDA, ZERO command-list mutation!
    void warmUpLoginShadersIncrementalLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 maxStepsPerFrame) noexcept
    {
        if (maxStepsPerFrame == 0u || st.directPresentWorldStarted || !st.directPresentDevice)
        {
            return;
        }

        ID3D12Device* dev = st.directPresentDevice;
        auto& ng = nextGenState();

        const char* bgEnv = std::getenv("FIREDODO_D3D12_BG_PSO_WARMUP");
        const bool bgAllowed = !(bgEnv && (std::strcmp(bgEnv, "0") == 0 || std::strcmp(bgEnv, "off") == 0));
        ID3D12Device1* dev1Probe = nullptr;
        const bool hasDevice1 = SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&dev1Probe))) && dev1Probe != nullptr;
        if (dev1Probe)
        {
            dev1Probe->Release();
            dev1Probe = nullptr;
        }

        if (bgAllowed && hasDevice1)
        {
            adoptLoginBgWarmupResultsLocked(st);
            auto& ws = loginBgWarmupState();
            bool needLaunch = false;
            {
                std::lock_guard<std::mutex> lock(ws.mutex);
                if (ws.started && ws.targetDevice != dev)
                {
                    // Device changed; caller teardown handles join, or join safely outside ws.mutex below.
                    needLaunch = false;
                }
                else if (!ws.started)
                {
                    needLaunch = true;
                }
            }
            if (!needLaunch)
            {
                return;
            }

            // Prepare root signatures & resolved shader paths on the main thread before spawning worker.
            (void)ensureDirectNativeDlssReactiveMaskPipelineLocked(st);
            if (gpuBcnEnabled())
            {
                if (!ng.bcnDevice || ng.bcnDevice == dev)
                {
                    ng.bcnDevice = dev;
                    (void)ensureGpuBcnRootSigLocked(dev, ng);
                }
            }

            struct ResolvedWarmupSpec
            {
                std::string relPath;
                std::string fullPath;
                std::string vsEntry;
                std::string psEntry;
                std::string csEntry;
            };
            std::vector<ResolvedWarmupSpec> resolvedSpecs;
            try
            {
                resolvedSpecs.reserve(kWarmUpShaderSpecCount);
                for (std::size_t i = 0u; i < kWarmUpShaderSpecCount; ++i)
                {
                    const auto& spec = kWarmUpShaderSpecs[i];
                    ResolvedWarmupSpec rs{};
                    rs.relPath = spec.relPath ? spec.relPath : "";
                    if (spec.vsEntry) rs.vsEntry = spec.vsEntry;
                    if (spec.psEntry) rs.psEntry = spec.psEntry;
                    if (spec.csEntry) rs.csEntry = spec.csEntry;
#ifdef LL_INFOS
                    if (gDirUtilp && !rs.relPath.empty())
                    {
                        rs.fullPath = gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, "shaders_hlsl", rs.relPath);
                    }
#endif
                    if (rs.fullPath.empty() && !rs.relPath.empty())
                    {
                        rs.fullPath = std::string("app_settings/shaders_hlsl/") + rs.relPath;
                    }
                    resolvedSpecs.push_back(std::move(rs));
                }
            }
            catch (...)
            {
                return;
            }

            const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
            const std::size_t diskCacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
            ID3D12RootSignature* dlssRs = ng.dlssReactiveCsRootSig;
            ID3D12RootSignature* bcnRs = (ng.bcnDevice == dev) ? ng.bcnRootSig : nullptr;
            const bool wantBcn = gpuBcnEnabled() && (bcnRs != nullptr);
            const char* bcnHlslStr = wantBcn ? firedodoGetGpuBcnMipAndCompressComputeHlsl() : nullptr;
            const char* dlssHlslStr = firedodoGetDlssReactiveMaskComputeHlsl();
            const std::string bcnHlslCopy = (bcnHlslStr && bcnHlslStr[0] != '\0') ? std::string(bcnHlslStr) : std::string();
            const std::string dlssHlslCopy = (dlssHlslStr && dlssHlslStr[0] != '\0') ? std::string(dlssHlslStr) : std::string();

            dev->AddRef();
            if (dlssRs) dlssRs->AddRef();
            if (bcnRs) bcnRs->AddRef();

            std::lock_guard<std::mutex> lock(ws.mutex);
            if (ws.started)
            {
                if (bcnRs) bcnRs->Release();
                if (dlssRs) dlssRs->Release();
                dev->Release();
                return;
            }
            ws.stopRequested.store(false, std::memory_order_release);
            ws.started = true;
            ws.completed = false;
            ws.targetDevice = dev;
            try
            {
                ws.worker = std::thread(
                    [&ws,
                     dev,
                     dlssRs,
                     bcnRs,
                     psoCachePath,
                     diskCacheBefore,
                     resolvedSpecs = std::move(resolvedSpecs),
                     bcnHlslCopy,
                     dlssHlslCopy]() mutable noexcept
                    {
                        auto& compiler = FiredodoD3D12ShaderCompiler::instance();
                        const char* vsTarget = compiler.isDxcAvailable() ? "vs_6_6" : "vs_5_0";
                        const char* psTarget = compiler.isDxcAvailable() ? "ps_6_6" : "ps_5_0";
                        const char* csTarget = compiler.isDxcAvailable() ? "cs_6_6" : "cs_5_0";

                        for (const auto& rs : resolvedSpecs)
                        {
                            if (ws.stopRequested.load(std::memory_order_acquire)) break;
                            std::ifstream ifs(rs.fullPath, std::ios::binary);
                            if (!ifs.is_open()) continue;
                            std::string src(
                                (std::istreambuf_iterator<char>(ifs)),
                                std::istreambuf_iterator<char>());
                            if (src.empty()) continue;

                            std::vector<std::uint8_t> bytecode;
                            if (!rs.vsEntry.empty() && !ws.stopRequested.load(std::memory_order_acquire))
                            {
                                (void)compiler.compileOrGetCached(rs.relPath, rs.vsEntry, vsTarget, src, 0ull, bytecode);
                            }
                            if (!rs.psEntry.empty() && !ws.stopRequested.load(std::memory_order_acquire))
                            {
                                (void)compiler.compileOrGetCached(rs.relPath, rs.psEntry, psTarget, src, 0ull, bytecode);
                            }
                            if (!rs.csEntry.empty() && !ws.stopRequested.load(std::memory_order_acquire))
                            {
                                (void)compiler.compileOrGetCached(rs.relPath, rs.csEntry, csTarget, src, 0ull, bytecode);
                            }
                        }

                        ID3D12PipelineState* localDlssPso = nullptr;
                        if (!ws.stopRequested.load(std::memory_order_acquire) && dlssRs && !dlssHlslCopy.empty())
                        {
                            std::vector<std::uint8_t> csBytes;
                            if (firedodoCompileD3D12HlslBytecode(
                                    dev, "dlss_reactive_mask_cs_v4", dlssHlslCopy.c_str(),
                                    dlssHlslCopy.size(), "CSBuildDlssReactiveMask", "cs", true, csBytes))
                            {
                                D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
                                desc.pRootSignature = dlssRs;
                                desc.CS = {csBytes.data(), csBytes.size()};
                                (void)::firedodoLoadOrCreateComputePso(
                                    dev, L"dlss_reactive_mask_cs_v4", desc, &localDlssPso);
                            }
                        }

                        ID3D12PipelineState* localBcnPsos[6] = {};
                        if (!ws.stopRequested.load(std::memory_order_acquire) && bcnRs && !bcnHlslCopy.empty())
                        {
                            struct BgBcnEntry
                            {
                                const char* cacheKey;
                                const wchar_t* psoName;
                                const char* entry;
                            };
                            static constexpr BgBcnEntry kBgBcnEntries[6] = {
                                {"gpu_bcn_unpack_mip0_cs_v1", L"gpu_bcn_unpack_mip0_cs_v1", "CSUnpackBaseMip0Main"},
                                {"gpu_bcn_downsample_mip_cs_v2", L"gpu_bcn_downsample_mip_cs_v2", "CSDownsampleMipPyramidMain"},
                                {"gpu_bcn_encode_bc1_cs_v1", L"gpu_bcn_encode_bc1_cs_v1", "CSEncodeBc1Main"},
                                {"gpu_bcn_encode_bc3_cs_v1", L"gpu_bcn_encode_bc3_cs_v1", "CSEncodeBc3Main"},
                                {"gpu_bcn_encode_bc5_cs_v1", L"gpu_bcn_encode_bc5_cs_v1", "CSEncodeBc5Main"},
                                {"gpu_bcn_encode_bc7_cs_v2", L"gpu_bcn_encode_bc7_cs_v2", "CSBcnEncodeBc7Main"},
                            };
                            for (std::size_t bi = 0u; bi < 6u; ++bi)
                            {
                                if (ws.stopRequested.load(std::memory_order_acquire)) break;
                                std::vector<std::uint8_t> csBytes;
                                if (firedodoCompileD3D12HlslBytecode(
                                        dev, kBgBcnEntries[bi].cacheKey, bcnHlslCopy.c_str(),
                                        bcnHlslCopy.size(), kBgBcnEntries[bi].entry, "cs", true, csBytes))
                                {
                                    D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
                                    desc.pRootSignature = bcnRs;
                                    desc.CS = {csBytes.data(), csBytes.size()};
                                    (void)::firedodoLoadOrCreateComputePso(
                                        dev, kBgBcnEntries[bi].psoName, desc, &localBcnPsos[bi]);
                                }
                            }
                        }

                        {
                            std::lock_guard<std::mutex> resLock(ws.mutex);
                            if (ws.stopRequested.load(std::memory_order_acquire) || ws.targetDevice != dev)
                            {
                                if (localDlssPso) localDlssPso->Release();
                                for (auto*& p : localBcnPsos)
                                {
                                    if (p) p->Release();
                                }
                            }
                            else
                            {
                                ws.dlssReactiveCsPso = localDlssPso;
                                ws.bcnUnpackMip0Pso = localBcnPsos[0];
                                ws.bcnDownsampleMipPso = localBcnPsos[1];
                                ws.bcnEncodeBc1Pso = localBcnPsos[2];
                                ws.bcnEncodeBc3Pso = localBcnPsos[3];
                                ws.bcnEncodeBc5Pso = localBcnPsos[4];
                                ws.bcnEncodeBc7Pso = localBcnPsos[5];
                                ws.completed = true;
                            }
                        }

                        for (const WorldShader& shader : kWorldShaders)
                        {
                            if (ws.stopRequested.load(std::memory_order_acquire)) break;
                            const char* const source = shader.source();
                            if (!source) continue;
                            std::vector<std::uint8_t> bytecode;
                            (void)firedodoCompileD3D12HlslBytecode(
                                dev, shader.cacheKey, source, std::strlen(source), shader.entry, shader.stage, true, bytecode);
                        }

                        saveDiskPsoCacheIfGrown(psoCachePath, diskCacheBefore);

                        if (bcnRs) bcnRs->Release();
                        if (dlssRs) dlssRs->Release();
                        dev->Release();
                    });
            }
            catch (...)
            {
                ws.started = false;
                ws.targetDevice = nullptr;
                if (bcnRs) bcnRs->Release();
                if (dlssRs) dlssRs->Release();
                dev->Release();
            }
            return;
        }

        U32 usedSteps = firedodoCoreWarmUpShaderLibraryStep(maxStepsPerFrame);
        if (usedSteps >= maxStepsPerFrame)
        {
            return;
        }

        if (!ng.dlssReactiveCsPso && !ng.dlssReactiveInitFailed)
        {
            (void)ensureDirectNativeDlssReactiveMaskPipelineLocked(st);
            if (++usedSteps >= maxStepsPerFrame)
            {
                return;
            }
        }

        // Pre-warm GPU BCn compute root signature & PSOs incrementally (without allocating world scratch buffers).
        if (gpuBcnEnabled() &&
            (!ng.bcnUnpackMip0Pso || !ng.bcnDownsampleMipPso ||
             !ng.bcnEncodeBc1Pso || !ng.bcnEncodeBc3Pso || !ng.bcnEncodeBc5Pso ||
             !ng.bcnEncodeBc7Pso))
        {
            if (ng.bcnDevice && ng.bcnDevice != dev)
            {
                return;
            }
            ng.bcnDevice = dev;
            (void)ensureGpuBcnRootSigLocked(dev, ng);
            if (ng.bcnRootSig)
            {
                const std::string psoCachePath = ensureDiskPsoCacheLoadedOnce();
                const std::size_t cacheBefore = FiredodoD3D12DiskPsoCache::instance().entryCount();
                const char* hlsl = firedodoGetGpuBcnMipAndCompressComputeHlsl();
                const std::size_t hlslLen = hlsl ? std::strlen(hlsl) : 0u;
                if (hlsl && hlslLen > 0u)
                {
                    struct BcnWarmEntry
                    {
                        const char* cacheKey;
                        const wchar_t* psoName;
                        const char* entry;
                        ID3D12PipelineState** outPso;
                    };
                    BcnWarmEntry bcnEntries[6] = {
                        {"gpu_bcn_unpack_mip0_cs_v1", L"gpu_bcn_unpack_mip0_cs_v1", "CSUnpackBaseMip0Main", &ng.bcnUnpackMip0Pso},
                        {"gpu_bcn_downsample_mip_cs_v2", L"gpu_bcn_downsample_mip_cs_v2", "CSDownsampleMipPyramidMain", &ng.bcnDownsampleMipPso},
                        {"gpu_bcn_encode_bc1_cs_v1", L"gpu_bcn_encode_bc1_cs_v1", "CSEncodeBc1Main", &ng.bcnEncodeBc1Pso},
                        {"gpu_bcn_encode_bc3_cs_v1", L"gpu_bcn_encode_bc3_cs_v1", "CSEncodeBc3Main", &ng.bcnEncodeBc3Pso},
                        {"gpu_bcn_encode_bc5_cs_v1", L"gpu_bcn_encode_bc5_cs_v1", "CSEncodeBc5Main", &ng.bcnEncodeBc5Pso},
                        {"gpu_bcn_encode_bc7_cs_v2", L"gpu_bcn_encode_bc7_cs_v2", "CSBcnEncodeBc7Main", &ng.bcnEncodeBc7Pso},
                    };
                    for (auto& be : bcnEntries)
                    {
                        if (*be.outPso != nullptr) continue;
                        std::vector<std::uint8_t> csBytes;
                        if (firedodoCompileD3D12HlslBytecode(
                                dev, be.cacheKey, hlsl, hlslLen, be.entry, "cs", true, csBytes))
                        {
                            D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
                            desc.pRootSignature = ng.bcnRootSig;
                            desc.CS = {csBytes.data(), csBytes.size()};
                            (void)::firedodoLoadOrCreateComputePso(dev, be.psoName, desc, be.outPso);
                        }
                        if (++usedSteps >= maxStepsPerFrame)
                        {
                            break;
                        }
                    }
                    saveDiskPsoCacheIfGrown(psoCachePath, cacheBefore);
                }
            }
        }
    }


} // namespace firedodo_d3d12_cutover
