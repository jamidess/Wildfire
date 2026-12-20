// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_rigged_helpers.cpp
 * @brief Rigged helpers definitions, TLS callback bridge, and Phase 14/Fas 17 telemetry (M4a).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "firedodo_d3d12_scene_impostor_tracker_internal.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include <chrono>
#include <cstddef>
#include <memory>
#include <thread>
#include <unordered_set>

namespace firedodo_d3d12_scene
{
    static_assert(sizeof(GpuRiggedBindVertex64) == sizeof(firedodo_rigged_async_pack::RiggedBindVertex64));
    static_assert(alignof(GpuRiggedBindVertex64) == alignof(firedodo_rigged_async_pack::RiggedBindVertex64));
    static_assert(offsetof(GpuRiggedBindVertex64, pos) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, pos));
    static_assert(offsetof(GpuRiggedBindVertex64, colorPacked) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, colorPacked));
    static_assert(offsetof(GpuRiggedBindVertex64, norm) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, norm));
    static_assert(offsetof(GpuRiggedBindVertex64, jointsPacked) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, jointsPacked));
    static_assert(offsetof(GpuRiggedBindVertex64, uv) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, uv));
    static_assert(offsetof(GpuRiggedBindVertex64, pad) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, pad));
    static_assert(offsetof(GpuRiggedBindVertex64, weights) == offsetof(firedodo_rigged_async_pack::RiggedBindVertex64, weights));
    namespace
    {
        thread_local void* sTlsViewerObjCtx = nullptr;
        thread_local void (*sTlsViewerObjFn)(void*, LLViewerObject*) noexcept = nullptr;
    }

    void setTlsViewerObjCallback(void* ctx, void (*fn)(void*, LLViewerObject*) noexcept) noexcept
    {
        sTlsViewerObjCtx = ctx;
        sTlsViewerObjFn = fn;
    }

    void clearTlsViewerObjCallback() noexcept
    {
        sTlsViewerObjCtx = nullptr;
        sTlsViewerObjFn = nullptr;
    }

    void invokeTlsViewerObjCallback(LLDrawable* d) noexcept
    {
        if (d && !d->isDead() && sTlsViewerObjFn)
        {
            sTlsViewerObjFn(sTlsViewerObjCtx, d->getVObj());
        }
    }

    Fas17SceneTelemetryCounters sFas17SceneTelemetry;
} // namespace firedodo_d3d12_scene

using namespace firedodo_d3d12_scene;

extern bool firedodoRunPhase14Step2aWorkerTlsSelfTest() noexcept;
bool firedodoRunPhase14Step2aWorkerTlsSelfTest() noexcept
{
    try
    {
        auto testStPtr = std::make_unique<firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState>();
        auto& stMut = *testStPtr;

        constexpr U32 kPoolDiffA = 5u;
        constexpr U32 kPoolNormBc5 = 385u;
        constexpr U32 kPoolDiffUpper = 9000u;
        constexpr U64 kKeyDiffA = 0x1111222233334444ULL;
        constexpr U64 kKeyNormBc5 = 0x385ULL;
        constexpr U64 kKeyDiffUpper = 0xCAFEBABE12345678ULL;
        constexpr U64 kKeyMiss = 0xDEAD0000BEEF0001ULL;

        stMut.directPresentWorldTexFormat[kPoolDiffA] = static_cast<std::uint16_t>(DXGI_FORMAT_BC7_UNORM_SRGB);
        stMut.directPresentWorldTexKeyAtomic[kPoolDiffA].store(kKeyDiffA, std::memory_order_release);

        stMut.directPresentWorldTexFormat[kPoolNormBc5] = static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM);
        stMut.directPresentWorldTexKeyAtomic[kPoolNormBc5].store(kKeyNormBc5, std::memory_order_release);

        stMut.directPresentWorldTexFormat[kPoolDiffUpper] = static_cast<std::uint16_t>(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        stMut.directPresentWorldTexKeyAtomic[kPoolDiffUpper].store(kKeyDiffUpper, std::memory_order_release);

        stMut.worldTexCommitSerialAtomic.store(77u, std::memory_order_release);

        const auto& stShared = *testStPtr;

        // Verify belt-and-suspenders guard on uninitialized or undersized slot tables.
        {
            RoWorldTexKeySlotTable uninitTable;
            if (uninitTable.findSrvSlot(stShared, kKeyDiffA, false) != 0u)
            {
                return false;
            }
            uninitTable.initialized = true;
            uninitTable.slots.clear();
            if (uninitTable.findSrvSlot(stShared, kKeyNormBc5, true) != 0u)
            {
                return false;
            }
        }

        RoWorldTexKeySlotTable localTable;
        localTable.rebuildIfNeeded(stShared);
        const auto& roTexKeyToSlot = localTable;
        const RoWorldTexKeySlotTable* const mainSingletonAddr = &sRoWorldTexKeyToSlot;

        constexpr std::size_t kChunkCount = 16u;
        std::array<std::thread::id, kChunkCount> chunkThreadIds{};
        std::array<std::uint8_t, kChunkCount> chunkPassed{};
        const std::thread::id callerTid = std::this_thread::get_id();
        std::thread::id chunk0Tid{};
        std::atomic<bool> chunk0Ready{false};
        std::atomic<bool> secondThreadObserved{false};
        std::atomic<bool> bgWorkerObserved{false};

        constexpr U32 kExpectedSlotDiffA = firedodoWorldTexPoolIdxToSrvSlot(kPoolDiffA);
        constexpr U32 kExpectedSlotNormBc5 = firedodoWorldTexPoolIdxToSrvSlot(kPoolNormBc5);
        constexpr U32 kExpectedSlotDiffUpper = firedodoWorldTexPoolIdxToSrvSlot(kPoolDiffUpper);

        firedodo_d3d12_cutover::FiredodoD3D12MultiCorePool::instance().parallelFor(
            kChunkCount,
            [&](std::size_t chunkIdx) {
                if (chunkIdx >= kChunkCount)
                {
                    return;
                }
                const std::thread::id tid = std::this_thread::get_id();
                chunkThreadIds[chunkIdx] = tid;
                if (tid != callerTid)
                {
                    bgWorkerObserved.store(true, std::memory_order_release);
                }
                if (chunkIdx == 0u)
                {
                    chunk0Tid = tid;
                    chunk0Ready.store(true, std::memory_order_release);
                }
                else
                {
                    const auto chunk0Deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
                    while (!chunk0Ready.load(std::memory_order_acquire) &&
                           std::chrono::steady_clock::now() < chunk0Deadline)
                    {
                        std::this_thread::yield();
                    }
                    if (tid != chunk0Tid)
                    {
                        secondThreadObserved.store(true, std::memory_order_release);
                    }
                }

                bool ok = (&sRoWorldTexKeyToSlot == mainSingletonAddr) &&
                          (sRoWorldTexKeyToSlot.slots.size() >= RoWorldTexKeySlotTable::kCapPow2);

                for (U32 rep = 0u; rep < 32u && ok; ++rep)
                {
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyDiffA, false) == kExpectedSlotDiffA);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyDiffA, true) == kExpectedSlotDiffA);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyNormBc5, true) == kExpectedSlotNormBc5);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyNormBc5, false) == 0u);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyDiffUpper, false) == kExpectedSlotDiffUpper);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyMiss + rep + static_cast<U64>(chunkIdx), false) == 0u);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, kKeyMiss + rep + static_cast<U64>(chunkIdx), true) == 0u);
                    ok = ok && (roTexKeyToSlot.findSrvSlot(stShared, 0u, false) == 0u);
                }

                chunkPassed[chunkIdx] = ok ? 1u : 0u;

                if (chunkIdx == 0u)
                {
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
                    while ((!secondThreadObserved.load(std::memory_order_acquire) ||
                            !bgWorkerObserved.load(std::memory_order_acquire)) &&
                           std::chrono::steady_clock::now() < deadline)
                    {
                        std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }
                }
            });

        std::unordered_set<std::thread::id> uniqueTids;
        for (std::size_t ci = 0u; ci < kChunkCount; ++ci)
        {
            if (chunkPassed[ci] != 1u || chunkThreadIds[ci] == std::thread::id{})
            {
                return false;
            }
            uniqueTids.insert(chunkThreadIds[ci]);
        }
        const std::size_t workerThreadIdsSeen = uniqueTids.size();
        return workerThreadIdsSeen >= 2u && bgWorkerObserved.load(std::memory_order_acquire);
    }
    catch (...)
    {
        return false;
    }
}

void firedodoQueryFas17SceneTelemetry(FiredodoFas17SceneTelemetry* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    outTelemetry->normalAvatarJellyFallbackEmitsTotal = 0u;
    outTelemetry->jellyDoll3DEmitsLastFrame =
        sFas17SceneTelemetry.jellyDoll3DEmitsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->rlvSilhouetteJellyDollsLastFrame =
        sFas17SceneTelemetry.rlvSilhouetteJellyDollsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->activeImpostorsLastFrame =
        sFas17SceneTelemetry.activeNormalImpostorsCount.load(std::memory_order_relaxed) +
        sFas17SceneTelemetry.activeJellyDollImpostorsCount.load(std::memory_order_relaxed);
    outTelemetry->staleModeImpostorRejectsTotal =
        static_cast<std::uint32_t>(sFas17SceneTelemetry.staleModeImpostorRejectsTotal.load(std::memory_order_relaxed));
    outTelemetry->incompleteTexRebakeTriggersTotal =
        static_cast<std::uint32_t>(sFas17SceneTelemetry.unreadyTexImpostorRebakesTotal.load(std::memory_order_relaxed));
    outTelemetry->selfRiggedSlicesProtectedCount =
        sFas17SceneTelemetry.selfRiggedSlicesProtectedCount.load(std::memory_order_relaxed);
    outTelemetry->riggedTexPollRetainedValidSlotTotal =
        sFas17SceneTelemetry.riggedTexPollRetainedValidSlotTotal.load(std::memory_order_relaxed);
}

