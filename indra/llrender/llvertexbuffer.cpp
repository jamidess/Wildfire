/**
 * @file llvertexbuffer.cpp
 * @brief LLVertexBuffer implementation
 *
 * $LicenseInfo:firstyear=2003&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "linden_common.h"

#include "llfasttimer.h"
#include "llsys.h"
#include "llvertexbuffer.h"
// #include "llrender.h"
#include "llglheaders.h"
#include "llrender.h"
#include "llvector4a.h"
#include "llshadermgr.h"
#include "llglslshader.h"
#include "llmemory.h"
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#if defined(_MSC_VER)
#include <malloc.h>
#endif

extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;

using FiredodoNativeUiVertexDrawFn = void (*)(
    const LLVertexBuffer* vb,
    U32 mode,
    bool indexed,
    U32 firstOrStart,
    U32 endVertex,
    U32 count,
    U32 indicesOffset,
    U32 typeMask,
    U32 numVerts,
    U32 numIndices,
    U32 indicesStride,
    const U8* mappedVertexData,
    const U8* mappedIndexData,
    const U32* offsets) noexcept;

using FiredodoVboSerialInvalidatedFn = void (*)(uint64_t vboSerial, uint32_t newEpochOrZeroIfDestroyed) noexcept;
using FiredodoColdVboCanEvictFn = bool (*)(
    const LLVertexBuffer* vb,
    uint64_t vboSerial,
    uint32_t vboEpoch,
    uint64_t frameIndex,
    uint64_t minColdFrames) noexcept;
using FiredodoColdVboStateNotifyFn = void (*)(const LLVertexBuffer* vb, bool isColdEvicted) noexcept;
using FiredodoColdVboDestroyedFn = void (*)(const LLVertexBuffer* vb) noexcept;
using FiredodoColdVboZeroFillNotifyFn = void (*)() noexcept;

class LLNavShapeVBOManager;

void firedodoPinVboPreventColdCpuEvictionWithReason(const LLVertexBuffer* vb, uint32_t reasonMask) noexcept;

namespace
{
std::atomic<FiredodoNativeUiVertexDrawFn> sFiredodoNativeUiVertexDrawFn{nullptr};
std::atomic<FiredodoVboSerialInvalidatedFn> sFiredodoVboSerialInvalidatedFn{nullptr};
std::atomic<FiredodoColdVboCanEvictFn> sFiredodoColdVboCanEvictFn{nullptr};
std::atomic<FiredodoColdVboStateNotifyFn> sFiredodoColdVboStateNotifyFn{nullptr};
std::atomic<FiredodoColdVboDestroyedFn> sFiredodoColdVboDestroyedFn{nullptr};
std::atomic<FiredodoColdVboZeroFillNotifyFn> sFiredodoColdVboZeroFillNotifyFn{nullptr};

struct FiredodoVboRegistryEntry
{
    uint64_t serial = 0u;
    uint32_t epoch = 1u;
    uint32_t evictedVertBytes = 0u;
    uint32_t evictedIdxBytes = 0u;
    bool usedInUiPass = false;
    bool coldEvicted = false;
    bool trackedForRetainedCache = false;
    bool trackedForDrawInfoBounds = false;
};

struct alignas(64) FiredodoVboRegistryShard
{
    std::mutex mutex;
    std::unordered_map<const LLVertexBuffer*, FiredodoVboRegistryEntry> map;
};

std::atomic<uint64_t> sNextFiredodoVboSerial{1u};
std::atomic<uint64_t> sColdEvictedVboCount{0u};
std::atomic<uint64_t> sColdCurrentlyEvictedBytes{0u};
std::atomic<uint64_t> sColdTotalReclaimedBytes{0u};
std::atomic<uint64_t> sColdRehydratedVboCount{0u};
std::atomic<uint64_t> sColdZeroFillRehydrations{0u};
std::atomic<uint64_t> sPendingEligibleVboCount{0u};
std::atomic<uint64_t> sEarliestEligibleResidentFrame{(std::numeric_limits<uint64_t>::max)()};

constexpr U32 kFiredodoRiggedTypeMask =
    LLVertexBuffer::MAP_WEIGHT |
    LLVertexBuffer::MAP_WEIGHT4 |
    LLVertexBuffer::MAP_CLOTHWEIGHT |
    LLVertexBuffer::MAP_JOINT;

void firedodoNoteEligibleCandidateAdded(uint64_t residentFrame) noexcept
{
    sPendingEligibleVboCount.fetch_add(1u, std::memory_order_acq_rel);
    uint64_t curMin = sEarliestEligibleResidentFrame.load(std::memory_order_acquire);
    while (residentFrame < curMin &&
           !sEarliestEligibleResidentFrame.compare_exchange_weak(
               curMin, residentFrame, std::memory_order_acq_rel, std::memory_order_acquire))
    {
    }
}

void firedodoNoteEligibleCandidateRemoved() noexcept
{
    uint64_t cur = sPendingEligibleVboCount.load(std::memory_order_acquire);
    while (cur > 0u &&
           !sPendingEligibleVboCount.compare_exchange_weak(
               cur, cur - 1u, std::memory_order_acq_rel, std::memory_order_acquire))
    {
    }
}

std::array<FiredodoVboRegistryShard, 16>& firedodoVboRegistryShards() noexcept
{
    static auto* const sShards = new std::array<FiredodoVboRegistryShard, 16>();
    return *sShards;
}

inline std::size_t firedodoVboShardIndex(const LLVertexBuffer* vb) noexcept
{
    const auto addr = static_cast<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(vb));
    return static_cast<std::size_t>((addr >> 6u) & 15u);
}

void firedodoInitVboColdEvictStateOnCreate(const LLVertexBuffer* vb) noexcept;
void firedodoResetVboColdEvictStateOnMutate(const LLVertexBuffer* vb, bool uiPassActive) noexcept;
void firedodoNoteVboColdEvictDestroyed(const LLVertexBuffer* vb) noexcept;

std::atomic<uint64_t> sFiredodoGlobalVboEpoch{1u};
std::atomic<uint64_t> sTrackedRetainedVboCount{0u};
std::atomic<uint64_t> sFiredodoDrawInfoBoundsVboEpoch{1u};
std::atomic<uint64_t> sTrackedDrawInfoBoundsVboCount{0u};

constexpr std::size_t kFiredodoDrawInfoBoundsVboEpochShards = 64u;
std::array<std::atomic<uint64_t>, kFiredodoDrawInfoBoundsVboEpochShards>& firedodoDrawInfoBoundsVboShardEpochs() noexcept
{
    static auto* const sShardEpochs = []() {
        auto* arr = new std::array<std::atomic<uint64_t>, kFiredodoDrawInfoBoundsVboEpochShards>();
        for (auto& e : *arr)
        {
            e.store(1u, std::memory_order_relaxed);
        }
        return arr;
    }();
    return *sShardEpochs;
}

inline std::size_t firedodoDrawInfoBoundsVboShardIdx(const LLVertexBuffer* vb) noexcept
{
    const auto addr = static_cast<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(vb));
    return static_cast<std::size_t>(((addr >> 6u) ^ (addr >> 15u)) & (kFiredodoDrawInfoBoundsVboEpochShards - 1u));
}

inline void firedodoBumpGlobalVboEpoch() noexcept
{
    sFiredodoGlobalVboEpoch.fetch_add(1u, std::memory_order_release);
}

inline void firedodoBumpDrawInfoBoundsVboEpoch(const LLVertexBuffer* vb = nullptr) noexcept
{
    sFiredodoDrawInfoBoundsVboEpoch.fetch_add(1u, std::memory_order_release);
    if (vb)
    {
        firedodoDrawInfoBoundsVboShardEpochs()[firedodoDrawInfoBoundsVboShardIdx(vb)].fetch_add(1u, std::memory_order_release);
    }
}

void firedodoBumpGlobalVboEpochForUnmap(const LLVertexBuffer* vb) noexcept
{
    if (!vb || firedodoIsNativeD3D12UiPassScopeActive())
    {
        return;
    }
    const bool isArenaResident = (vb->getLastArenaResidentFrame() != 0u);
    if (!isArenaResident &&
        sTrackedRetainedVboCount.load(std::memory_order_acquire) == 0u &&
        sTrackedDrawInfoBoundsVboCount.load(std::memory_order_acquire) == 0u)
    {
        return;
    }
    bool shouldBump = false;
    bool shouldBumpBounds = false;
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    {
        std::lock_guard<std::mutex> lock(shard.mutex);
        const auto it = shard.map.find(vb);
        if (it != shard.map.end() && !it->second.usedInUiPass)
        {
            shouldBump = isArenaResident || it->second.trackedForRetainedCache;
            shouldBumpBounds = it->second.trackedForDrawInfoBounds;
        }
    }
    if (shouldBump)
    {
        firedodoBumpGlobalVboEpoch();
    }
    if (shouldBumpBounds)
    {
        firedodoBumpDrawInfoBoundsVboEpoch(vb);
    }
}

void firedodoRegisterVboCreated(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return;
    }
    firedodoInitVboColdEvictStateOnCreate(vb);
    const uint64_t serial = sNextFiredodoVboSerial.fetch_add(1u, std::memory_order_relaxed);
    const bool uiPassActive = firedodoIsNativeD3D12UiPassScopeActive();
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    {
        std::lock_guard<std::mutex> lock(shard.mutex);
        FiredodoVboRegistryEntry entry{};
        entry.serial = serial;
        entry.epoch = 1u;
        entry.usedInUiPass = uiPassActive;
        shard.map[vb] = entry;
    }
}

void firedodoBumpVboEpoch(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return;
    }
    const bool uiPassActive = firedodoIsNativeD3D12UiPassScopeActive();
    const bool wasArenaResident = (vb->getLastArenaResidentFrame() != 0u);
    firedodoResetVboColdEvictStateOnMutate(vb, uiPassActive);
    uint64_t clearedEvictedBytes = 0u;
    bool clearedEvicted = false;
    uint64_t notifySerial = 0u;
    uint32_t notifyNewEpoch = 0u;
    bool bumpGlobalEpoch = false;
    bool bumpBoundsEpoch = false;
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    {
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto it = shard.map.find(vb);
        if (it != shard.map.end())
        {
            ++it->second.epoch;
            if (it->second.epoch == 0u)
            {
                it->second.epoch = 1u;
            }
            if (uiPassActive)
            {
                it->second.usedInUiPass = true;
                if (it->second.trackedForRetainedCache)
                {
                    it->second.trackedForRetainedCache = false;
                    sTrackedRetainedVboCount.fetch_sub(1u, std::memory_order_relaxed);
                }
                if (it->second.trackedForDrawInfoBounds)
                {
                    it->second.trackedForDrawInfoBounds = false;
                    sTrackedDrawInfoBoundsVboCount.fetch_sub(1u, std::memory_order_relaxed);
                }
            }
            bumpGlobalEpoch = !it->second.usedInUiPass &&
                              (wasArenaResident || it->second.trackedForRetainedCache);
            bumpBoundsEpoch = !it->second.usedInUiPass && it->second.trackedForDrawInfoBounds;
            if (!it->second.usedInUiPass && it->second.serial != 0u)
            {
                notifySerial = it->second.serial;
                notifyNewEpoch = it->second.epoch;
            }
            if (it->second.coldEvicted)
            {
                clearedEvicted = true;
                clearedEvictedBytes =
                    static_cast<uint64_t>(it->second.evictedVertBytes) +
                    static_cast<uint64_t>(it->second.evictedIdxBytes);
                it->second.coldEvicted = false;
                it->second.evictedVertBytes = 0u;
                it->second.evictedIdxBytes = 0u;
            }
        }
        else
        {
            const uint64_t serial = sNextFiredodoVboSerial.fetch_add(1u, std::memory_order_relaxed);
            FiredodoVboRegistryEntry entry{};
            entry.serial = serial;
            entry.epoch = 1u;
            entry.usedInUiPass = uiPassActive;
            bumpGlobalEpoch = !uiPassActive && wasArenaResident;
            shard.map.emplace(vb, entry);
        }
    }
    if (bumpGlobalEpoch)
    {
        firedodoBumpGlobalVboEpoch();
    }
    if (bumpBoundsEpoch)
    {
        firedodoBumpDrawInfoBoundsVboEpoch(vb);
    }
    if (clearedEvicted)
    {
        sColdEvictedVboCount.fetch_sub(1u, std::memory_order_relaxed);
        sColdCurrentlyEvictedBytes.fetch_sub(clearedEvictedBytes, std::memory_order_relaxed);
        if (const FiredodoColdVboStateNotifyFn fn = sFiredodoColdVboStateNotifyFn.load(std::memory_order_acquire))
        {
            fn(vb, false);
        }
    }
    if (notifySerial != 0u)
    {
        if (const FiredodoVboSerialInvalidatedFn fn = sFiredodoVboSerialInvalidatedFn.load(std::memory_order_acquire))
        {
            fn(notifySerial, notifyNewEpoch);
        }
    }
}

void firedodoNoteVboUsedInUiPass(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return;
    }
    firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_UI_PASS);
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    auto it = shard.map.find(vb);
    if (it != shard.map.end())
    {
        it->second.usedInUiPass = true;
        if (it->second.trackedForRetainedCache)
        {
            it->second.trackedForRetainedCache = false;
            sTrackedRetainedVboCount.fetch_sub(1u, std::memory_order_relaxed);
        }
        if (it->second.trackedForDrawInfoBounds)
        {
            it->second.trackedForDrawInfoBounds = false;
            sTrackedDrawInfoBoundsVboCount.fetch_sub(1u, std::memory_order_relaxed);
        }
    }
}

void firedodoUnregisterVboDestroyed(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return;
    }
    const bool wasArenaResident = (vb->getLastArenaResidentFrame() != 0u);
    firedodoNoteVboColdEvictDestroyed(vb);
    uint64_t clearedEvictedBytes = 0u;
    bool clearedEvicted = false;
    bool wasTrackedOrResident = wasArenaResident;
    bool wasTrackedForBounds = false;
    uint64_t destroyedSerial = 0u;
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    {
        std::lock_guard<std::mutex> lock(shard.mutex);
        auto it = shard.map.find(vb);
        if (it != shard.map.end())
        {
            if (it->second.trackedForRetainedCache)
            {
                wasTrackedOrResident = true;
                sTrackedRetainedVboCount.fetch_sub(1u, std::memory_order_relaxed);
            }
            if (it->second.trackedForDrawInfoBounds)
            {
                wasTrackedForBounds = true;
                sTrackedDrawInfoBoundsVboCount.fetch_sub(1u, std::memory_order_relaxed);
            }
            if (!it->second.usedInUiPass)
            {
                destroyedSerial = it->second.serial;
            }
            if (it->second.coldEvicted)
            {
                clearedEvicted = true;
                clearedEvictedBytes =
                    static_cast<uint64_t>(it->second.evictedVertBytes) +
                    static_cast<uint64_t>(it->second.evictedIdxBytes);
            }
            shard.map.erase(it);
        }
    }
    if (clearedEvicted)
    {
        sColdEvictedVboCount.fetch_sub(1u, std::memory_order_relaxed);
        sColdCurrentlyEvictedBytes.fetch_sub(clearedEvictedBytes, std::memory_order_relaxed);
    }
    if (const FiredodoColdVboDestroyedFn destroyFn = sFiredodoColdVboDestroyedFn.load(std::memory_order_acquire))
    {
        destroyFn(vb);
    }
    if (destroyedSerial != 0u)
    {
        if (wasTrackedOrResident)
        {
            firedodoBumpGlobalVboEpoch();
        }
        if (wasTrackedForBounds)
        {
            firedodoBumpDrawInfoBoundsVboEpoch(vb);
        }
        if (const FiredodoVboSerialInvalidatedFn fn = sFiredodoVboSerialInvalidatedFn.load(std::memory_order_acquire))
        {
            fn(destroyedSerial, 0u);
        }
    }
}
}

void firedodoMarkVboTrackedForRetainedCache(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return;
    }
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    auto it = shard.map.find(vb);
    if (it != shard.map.end() && !it->second.usedInUiPass && !it->second.trackedForRetainedCache)
    {
        it->second.trackedForRetainedCache = true;
        sTrackedRetainedVboCount.fetch_add(1u, std::memory_order_release);
    }
}

void firedodoMarkVboTrackedForDrawInfoBounds(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return;
    }
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    auto it = shard.map.find(vb);
    if (it != shard.map.end() && !it->second.usedInUiPass && !it->second.trackedForDrawInfoBounds)
    {
        it->second.trackedForDrawInfoBounds = true;
        sTrackedDrawInfoBoundsVboCount.fetch_add(1u, std::memory_order_release);
    }
}

uint64_t firedodoGetGlobalVboEpoch() noexcept
{
    return sFiredodoGlobalVboEpoch.load(std::memory_order_acquire);
}

uint64_t firedodoGetDrawInfoBoundsVboEpoch() noexcept
{
    return sFiredodoDrawInfoBoundsVboEpoch.load(std::memory_order_acquire);
}

uint64_t firedodoGetDrawInfoBoundsVboShardEpoch(const LLVertexBuffer* vb) noexcept
{
    if (!vb)
    {
        return 1u;
    }
    return firedodoDrawInfoBoundsVboShardEpochs()[firedodoDrawInfoBoundsVboShardIdx(vb)].load(std::memory_order_acquire);
}

void firedodoRegisterVboSerialInvalidatedHook(FiredodoVboSerialInvalidatedFn fn) noexcept
{
    sFiredodoVboSerialInvalidatedFn.store(fn, std::memory_order_release);
}

void firedodoRegisterColdCpuVboEvictionHooks(
    FiredodoColdVboCanEvictFn canEvictFn,
    FiredodoColdVboStateNotifyFn stateNotifyFn,
    FiredodoColdVboDestroyedFn destroyedFn,
    FiredodoColdVboZeroFillNotifyFn zeroFillNotifyFn) noexcept
{
    sFiredodoColdVboCanEvictFn.store(canEvictFn, std::memory_order_release);
    sFiredodoColdVboStateNotifyFn.store(stateNotifyFn, std::memory_order_release);
    sFiredodoColdVboDestroyedFn.store(destroyedFn, std::memory_order_release);
    sFiredodoColdVboZeroFillNotifyFn.store(zeroFillNotifyFn, std::memory_order_release);
}

void firedodoQueryVertexBufferSerialAndEpoch(
    const LLVertexBuffer* vb,
    uint64_t& outSerial,
    uint32_t& outEpoch) noexcept
{
    if (!vb)
    {
        outSerial = 0u;
        outEpoch = 0u;
        return;
    }
    auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    const auto it = shard.map.find(vb);
    if (it != shard.map.end())
    {
        outSerial = it->second.serial;
        outEpoch = it->second.epoch;
    }
    else
    {
        outSerial = 0u;
        outEpoch = 0u;
    }
}

void firedodoRegisterNativeD3D12UiVertexDrawHook(FiredodoNativeUiVertexDrawFn drawFn) noexcept
{
    sFiredodoNativeUiVertexDrawFn.store(drawFn, std::memory_order_release);
}

bool firedodoTryDirectNativeUiFlush(
    U32 mode,
    U32 attributeMask,
    U32 count,
    const LLVector4a* vertices,
    const LLVector2* texcoords,
    const LLColor4U* colors) noexcept
{
    if (!firedodoIsNativeD3D12UiPassScopeActive() || count == 0u || !vertices)
    {
        return false;
    }
    constexpr U32 kAllowedMask =
        LLVertexBuffer::MAP_VERTEX | LLVertexBuffer::MAP_TEXCOORD0 | LLVertexBuffer::MAP_COLOR;
    if ((attributeMask & ~kAllowedMask) != 0u)
    {
        return false;
    }
    FiredodoNativeUiVertexDrawFn drawFn = sFiredodoNativeUiVertexDrawFn.load(std::memory_order_acquire);
    if (!drawFn)
    {
        return false;
    }
    static_assert(sizeof(LLVector4a) == sizeof(LLVector4), "LLVector4a stride must match TYPE_VERTEX");
    static_assert(sizeof(LLVector2) == 8u, "LLVector2 stride must match TYPE_TEXCOORD0");
    static_assert(sizeof(LLColor4U) == 4u, "LLColor4U stride must match TYPE_COLOR");
    const bool hasUv = ((attributeMask & LLVertexBuffer::MAP_TEXCOORD0) != 0u) && (texcoords != nullptr);
    const bool hasColor = ((attributeMask & LLVertexBuffer::MAP_COLOR) != 0u) && (colors != nullptr);
    const U32 effMask = LLVertexBuffer::MAP_VERTEX |
        (hasUv ? LLVertexBuffer::MAP_TEXCOORD0 : 0u) |
        (hasColor ? LLVertexBuffer::MAP_COLOR : 0u);
    const U32 posBytes = count * static_cast<U32>(sizeof(LLVector4a));
    const U32 uvBytes = hasUv ? (count * static_cast<U32>(sizeof(LLVector2))) : 0u;
    const U32 colBytes = hasColor ? (count * static_cast<U32>(sizeof(LLColor4U))) : 0u;
    const U32 uvOff = (posBytes + 15u) & ~15u;
    const U32 colOff = (uvOff + uvBytes + 15u) & ~15u;
    const U32 totalBytes = colOff + colBytes;
    static thread_local std::vector<U8> sDirectUiScratch;
    if (sDirectUiScratch.size() < totalBytes)
    {
        sDirectUiScratch.resize(totalBytes);
    }
    U8* dst = sDirectUiScratch.data();
    std::memcpy(dst, vertices, posBytes);
    if (hasUv)
    {
        std::memcpy(dst + uvOff, texcoords, uvBytes);
    }
    if (hasColor)
    {
        std::memcpy(dst + colOff, colors, colBytes);
    }
    U32 offsets[LLVertexBuffer::TYPE_MAX]{};
    offsets[LLVertexBuffer::TYPE_VERTEX] = 0u;
    offsets[LLVertexBuffer::TYPE_TEXCOORD0] = uvOff;
    offsets[LLVertexBuffer::TYPE_COLOR] = colOff;
    drawFn(
        nullptr,
        mode,
        false,
        0u,
        count - 1u,
        count,
        0u,
        effMask,
        count,
        0u,
        0u,
        dst,
        nullptr,
        offsets);
    return true;
}

//Next Highest Power Of Two
//helper function, returns first number > v that is a power of 2, or v if v is already a power of 2
U32 nhpo2(U32 v)
{
    U32 r = 1;
    while (r < v) {
        r *= 2;
    }
    return r;
}

//which power of 2 is i?
//assumes i is a power of 2 > 0
U32 wpo2(U32 i)
{
    llassert(i > 0);
    llassert(nhpo2(i) == i);

    U32 r = 0;

    while (i >>= 1) ++r;

    return r;
}

struct CompareMappedRegion
{
    bool operator()(const LLVertexBuffer::MappedRegion& lhs, const LLVertexBuffer::MappedRegion& rhs)
    {
        return lhs.mStart < rhs.mStart;
    }
};

#define ENABLE_GL_WORK_QUEUE 0

#if ENABLE_GL_WORK_QUEUE

#define THREAD_COUNT 1

//============================================================================

// High performance WorkQueue for usage in real-time rendering work
class GLWorkQueue
{
public:
    using Work = std::function<void()>;

    GLWorkQueue();

    void post(const Work& value);

    size_t size();

    bool done();

    // Get the next element from the queue
    Work pop();

    void runOne();

    bool runPending();

    void runUntilClose();

    void close();

    bool isClosed();

    void syncGL();

private:
    std::mutex mMutex;
    std::condition_variable mCondition;
    std::queue<Work> mQueue;
    bool mClosed = false;
};

GLWorkQueue::GLWorkQueue()
{

}

void GLWorkQueue::syncGL()
{
    /*if (mSync)
    {
        std::lock_guard<std::mutex> lock(mMutex);
        glWaitSync(mSync, 0, GL_TIMEOUT_IGNORED);
        mSync = 0;
    }*/
}

size_t GLWorkQueue::size()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    std::lock_guard<std::mutex> lock(mMutex);
    return mQueue.size();
}

bool GLWorkQueue::done()
{
    return size() == 0 && isClosed();
}

void GLWorkQueue::post(const GLWorkQueue::Work& value)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mQueue.push(std::move(value));
    }

    mCondition.notify_one();
}

// Get the next element from the queue
GLWorkQueue::Work GLWorkQueue::pop()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    // Lock the mutex
    {
        std::unique_lock<std::mutex> lock(mMutex);

        // Wait for a new element to become available or for the queue to close
        {
            mCondition.wait(lock, [=] { return !mQueue.empty() || mClosed; });
        }
    }

    Work ret;

    {
        std::lock_guard<std::mutex> lock(mMutex);

        // Get the next element from the queue
        if (mQueue.size() > 0)
        {
            ret = mQueue.front();
            mQueue.pop();
        }
        else
        {
            ret = []() {};
        }
    }

    return ret;
}

void GLWorkQueue::runOne()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    Work w = pop();
    w();
    //mSync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

void GLWorkQueue::runUntilClose()
{
    while (!isClosed())
    {
        runOne();
    }
}

void GLWorkQueue::close()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mClosed = true;
    }

    mCondition.notify_all();
}

bool GLWorkQueue::isClosed()
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_THREAD;
    std::lock_guard<std::mutex> lock(mMutex);
    return mClosed;
}

#include "llwindow.h"

class LLGLWorkerThread : public LLThread
{
public:
    LLGLWorkerThread(const std::string& name, GLWorkQueue* queue, LLWindow* window)
        : LLThread(name)
    {
        mWindow = window;
        mContext = mWindow->createSharedContext();
        mQueue = queue;
    }

    void run() override
    {
        mWindow->makeContextCurrent(mContext);
        gGL.init(false);
        LL_PROFILER_GPU_CONTEXT_NS("LLGLWorker Context", 18);
        mQueue->runUntilClose();
        gGL.shutdown();
        mWindow->destroySharedContext(mContext);
    }

    GLWorkQueue* mQueue;
    LLWindow* mWindow;
    void* mContext = nullptr;
};


static LLGLWorkerThread* sVBOThread[THREAD_COUNT];
static GLWorkQueue* sQueue = nullptr;

#endif

//============================================================================
// Pool of reusable VertexBuffer state

static void delete_buffers(S32 count, GLuint* buffers)
{
    (void)count;
    (void)buffers;
}


#define ANALYZE_VBO_POOL 0

// VBO Pool interface
class LLVBOPool
{
    public:
    virtual ~LLVBOPool() = default;
    virtual void adjustSize(U32& size) {}
    virtual void allocate(GLenum type, U32 size, GLuint& name, U8*& data) = 0;
    virtual void free(GLenum type, U32 size, GLuint name, U8* data) = 0;
    virtual void freeColdEvicted(GLenum type, U32 size, GLuint name, U8* data)
    {
        free(type, size, name, data);
    }
    virtual uint64_t trimIdleFreeList(uint64_t maxReservedBytes)
    {
        (void)maxReservedBytes;
        return 0u;
    }
    virtual U64 getVramBytesUsed() = 0;
};

// VBO Pool for Apple GPUs (as in M1/M2 etc, not Intel macs)
// Effectively disables VBO pooling
class LLAppleVBOPool final: public LLVBOPool
{
public:
    U64 mAllocated = 0;

    U64 getVramBytesUsed() override
    {
        return mAllocated;
    }

    void allocate(GLenum type, U32 size, GLuint& name, U8*& data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        STOP_GLERROR;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(name == 0); // non zero name indicates a gl name that wasn't freed
        llassert(data == nullptr);  // non null data indicates a buffer that wasn't freed
        llassert(size >= 2);  // any buffer size smaller than a single index is nonsensical

        mAllocated += size;

        { //allocate a new buffer
            LL_PROFILE_GPU_ZONE("vbo alloc");
            // ON OS X, we don't allocate a VBO until the last possible moment
            // in unmapBuffer
            data = (U8*) ll_aligned_malloc_16(size);
            STOP_GLERROR;
        }
    }

    void free(GLenum type, U32 size, GLuint name, U8* data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(size >= 2);

        if (data)
        {
            ll_aligned_free_16(data);
        }

        mAllocated -= size;
        STOP_GLERROR;
        if (name)
        {
            delete_buffers(1, &name);
        }
        STOP_GLERROR;
    }
};

// VBO Pool for GPUs that benefit from VBO pooling
class LLDefaultVBOPool final : public LLVBOPool
{
public:
    typedef std::chrono::steady_clock::time_point Time;
    struct Entry
    {
        U8* mData;
        GLuint mGLName;
        Time mAge;
    };

    ~LLDefaultVBOPool() override
    {
        clear();
    }

    typedef std::unordered_map<U32, std::list<Entry>> Pool;

    Pool mVBOPool;
    Pool mIBOPool;

    U32 mTouchCount = 0;

    U64 mDistributed = 0;
    U64 mAllocated = 0;
    U64 mReserved = 0;
    U32 mMisses = 0;
    U32 mHits = 0;

    U64 getVramBytesUsed() override
    {
        return mAllocated + mReserved;
    }

    // increase the size to some common value (e.g. a power of two) to increase hit rate
    void adjustSize(U32& size) override
    {
        if (firedodoIsNativeD3D12ZeroGlModeActive())
        {
            size = (size + 15u) & ~15u;
            return;
        }
        // size = nhpo2(size);  // (193/303)/580 MB (distributed/allocated)/reserved in VBO Pool. Overhead: 66 percent. Hit rate: 77 percent

        //(245/276)/385 MB (distributed/allocated)/reserved in VBO Pool. Overhead: 57 percent. Hit rate: 69 percent
        //(187/209)/397 MB (distributed/allocated)/reserved in VBO Pool. Overhead: 112 percent. Hit rate: 76 percent
        U32 block_size = llmax(nhpo2(size) / 8, (U32) 16);
        size += block_size - (size % block_size);
    }

    void allocate(GLenum type, U32 size, GLuint& name, U8*& data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(name == 0); // non zero name indicates a gl name that wasn't freed
        llassert(data == nullptr);  // non null data indicates a buffer that wasn't freed
        llassert(size >= 2);  // any buffer size smaller than a single index is nonsensical

        mDistributed += size;
        adjustSize(size);
        mAllocated += size;

        auto& pool = type == GL_ELEMENT_ARRAY_BUFFER ? mIBOPool : mVBOPool;

        Pool::iterator iter = pool.find(size);
        if (iter == pool.end())
        { // cache miss, allocate a new buffer
            LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("vbo pool miss");
            LL_PROFILE_GPU_ZONE("vbo alloc");

            mMisses++;
            name = 0;
            data = (U8*)ll_aligned_malloc_16(size);
        }
        else
        {
            mHits++;
            llassert(mReserved >= size); // assert if accounting gets messed up
            mReserved -= size;

            std::list<Entry>& entries = iter->second;
            Entry& entry = entries.back();
            name = 0;
            data = entry.mData;

            entries.pop_back();
            if (entries.empty())
            {
                pool.erase(iter);
            }
        }

        clean();
    }

    void evictEntry(U32 bucketSize, Entry& entry) noexcept
    {
        ll_aligned_free_16(entry.mData);
        if (entry.mGLName != 0)
        {
            if (LLVertexBuffer::sGLRenderBuffer == entry.mGLName)
            {
                LLVertexBuffer::sGLRenderBuffer = 0;
            }
            if (LLVertexBuffer::sGLRenderIndices == entry.mGLName)
            {
                LLVertexBuffer::sGLRenderIndices = 0;
            }
            delete_buffers(1, &entry.mGLName);
        }
        llassert(mReserved >= bucketSize);
        mReserved = (mReserved >= bucketSize) ? (mReserved - bucketSize) : 0u;
    }

    void trimIdleToCap(U64 maxReservedBytes)
    {
        if (mReserved <= maxReservedBytes)
        {
            return;
        }
        Pool* pools[] = { &mVBOPool, &mIBOPool };
        bool evictedAny = true;
        while (mReserved > maxReservedBytes && evictedAny)
        {
            evictedAny = false;
            for (Pool* pool : pools)
            {
                for (Pool::iterator iter = pool->begin(); iter != pool->end() && mReserved > maxReservedBytes; )
                {
                    auto& entries = iter->second;
                    if (!entries.empty())
                    {
                        evictEntry(iter->first, entries.back());
                        entries.pop_back();
                        evictedAny = true;
                    }
                    if (entries.empty())
                    {
                        iter = pool->erase(iter);
                    }
                    else
                    {
                        ++iter;
                    }
                }
            }
        }
    }

    void free(GLenum type, U32 size, GLuint name, U8* data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        llassert(size >= 2);
        llassert(data != nullptr);

        if (firedodoIsNativeD3D12ZeroGlModeActive() && name != 0)
        {
            if (LLVertexBuffer::sGLRenderBuffer == name)
            {
                LLVertexBuffer::sGLRenderBuffer = 0;
            }
            if (LLVertexBuffer::sGLRenderIndices == name)
            {
                LLVertexBuffer::sGLRenderIndices = 0;
            }
            delete_buffers(1, &name);
            name = 0;
        }

        clean();

        mDistributed = (mDistributed >= size) ? (mDistributed - size) : 0u;
        adjustSize(size);
        mAllocated = (mAllocated >= size) ? (mAllocated - size) : 0u;
        mReserved += size;

        auto& pool = type == GL_ELEMENT_ARRAY_BUFFER ? mIBOPool : mVBOPool;

        Pool::iterator iter = pool.find(size);

        if (iter == pool.end())
        {
            std::list<Entry> newlist;
            newlist.push_front({ data, name, std::chrono::steady_clock::now() });
            pool.emplace(size, std::move(newlist));
        }
        else
        {
            auto& entries = iter->second;
            entries.push_front({ data, name, std::chrono::steady_clock::now() });
            constexpr std::size_t kMaxIdleEntriesPerBucket = 32u;
            while (entries.size() > kMaxIdleEntriesPerBucket)
            {
                evictEntry(size, entries.back());
                entries.pop_back();
            }
        }

        const bool tightPoolCap =
            LLVertexBuffer::sLazyGLBufferMode ||
            firedodoIsNativeD3D12ZeroGlModeActive() ||
            firedodoIsNativeD3D12UiPassScopeActive();
        const U64 maxReservedBytes = tightPoolCap ? (16ULL * 1024ULL * 1024ULL) : (48ULL * 1024ULL * 1024ULL);
        if (mReserved > maxReservedBytes)
        {
            trimIdleToCap(maxReservedBytes);
        }
    }

    void freeColdEvicted(GLenum type, U32 size, GLuint name, U8* data) override
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        llassert(type == GL_ARRAY_BUFFER || type == GL_ELEMENT_ARRAY_BUFFER);
        if (size > 0u)
        {
            mDistributed = (mDistributed >= size) ? (mDistributed - size) : 0u;
            U32 adjSize = size;
            adjustSize(adjSize);
            mAllocated = (mAllocated >= adjSize) ? (mAllocated - adjSize) : 0u;
        }
        if (data)
        {
            ll_aligned_free_16(data);
        }
        if (name != 0)
        {
            if (LLVertexBuffer::sGLRenderBuffer == name)
            {
                LLVertexBuffer::sGLRenderBuffer = 0;
            }
            if (LLVertexBuffer::sGLRenderIndices == name)
            {
                LLVertexBuffer::sGLRenderIndices = 0;
            }
            delete_buffers(1, &name);
        }
    }

    uint64_t trimIdleFreeList(uint64_t maxReservedBytes) override
    {
        const U64 before = mReserved;
        if (before == 0u)
        {
            return 0u;
        }
        if (maxReservedBytes == 0u)
        {
            clear();
            return before;
        }
        const U64 proportionalCap = mAllocated / 8ULL;
        const U64 effectiveCap = (maxReservedBytes < proportionalCap) ? maxReservedBytes : proportionalCap;
        if (mReserved > effectiveCap)
        {
            trimIdleToCap(effectiveCap);
        }
        return (before >= mReserved) ? (before - mReserved) : 0u;
    }

    // clean periodically (clean gets called for every alloc/free)
    void clean()
    {
        mTouchCount++;
        const bool tightPoolMode =
            LLVertexBuffer::sLazyGLBufferMode ||
            firedodoIsNativeD3D12ZeroGlModeActive();
        const U32 cleanThreshold = tightPoolMode ? 256u : 1024u;
        if (mTouchCount < cleanThreshold && (!tightPoolMode || mReserved < 32u * 1024u * 1024u))
        {
            return;
        }
        mTouchCount = 0;

        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;

        std::unordered_map<U32, std::list<Entry>>* pools[] = { &mVBOPool, &mIBOPool };

        using namespace std::chrono_literals;

        Time cutoff = std::chrono::steady_clock::now() - (tightPoolMode ? 2s : 5s);

        for (auto* pool : pools)
        {
            for (Pool::iterator iter = pool->begin(); iter != pool->end(); )
            {
                auto& entries = iter->second;

                while (!entries.empty() && entries.back().mAge < cutoff)
                {
                    LL_PROFILE_ZONE_NAMED_CATEGORY_VERTEX("vbo cache timeout");
                    evictEntry(iter->first, entries.back());
                    entries.pop_back();
                }

                if (entries.empty())
                {
                    iter = pool->erase(iter);
                }
                else
                {
                    ++iter;
                }
            }
        }

        const U64 maxReservedBytes = tightPoolMode ? (32ULL * 1024ULL * 1024ULL) : (64ULL * 1024ULL * 1024ULL);
        if (mReserved > maxReservedBytes)
        {
            trimIdleToCap(maxReservedBytes);
        }

#if 0
        LL_INFOS() << llformat("(%d/%d)/%d MB (distributed/allocated)/total in VBO Pool. Overhead: %d percent. Hit rate: %d percent",
            mDistributed / 1000000,
            mAllocated / 1000000,
            (mAllocated + mReserved) / 1000000, // total bytes
            ((mAllocated+mReserved-mDistributed)*100)/llmax(mDistributed, (U64) 1), // overhead percent
            (mHits*100)/llmax(mMisses+mHits, (U32)1)) // hit rate percent
            << LL_ENDL;
#endif
    }

    void clear()
    {
        for (auto& entries : mIBOPool)
        {
            for (auto& entry : entries.second)
            {
                ll_aligned_free_16(entry.mData);
                if (entry.mGLName != 0)
                {
                    if (LLVertexBuffer::sGLRenderIndices == entry.mGLName)
                    {
                        LLVertexBuffer::sGLRenderIndices = 0;
                    }
                    delete_buffers(1, &entry.mGLName);
                }
            }
        }

        for (auto& entries : mVBOPool)
        {
            for (auto& entry : entries.second)
            {
                ll_aligned_free_16(entry.mData);
                if (entry.mGLName != 0)
                {
                    if (LLVertexBuffer::sGLRenderBuffer == entry.mGLName)
                    {
                        LLVertexBuffer::sGLRenderBuffer = 0;
                    }
                    delete_buffers(1, &entry.mGLName);
                }
            }
        }

        mReserved = 0;

        mIBOPool.clear();
        mVBOPool.clear();
    }
};

static LLVBOPool* sVBOPool = nullptr;

uint64_t firedodoTrimVboPoolIdleFreeList(uint64_t maxReservedBytes) noexcept;

class LLNavShapeVBOManager
{
public:
    struct DetachedColdAllocation
    {
        U8* vertData = nullptr;
        U8* idxData = nullptr;
        U32 vertBytes = 0u;
        U32 idxBytes = 0u;
        GLuint glBuf = 0u;
        GLuint glIdx = 0u;
    };

    static void initColdEvictStateOnCreate(const LLVertexBuffer* vb) noexcept
    {
        if (!vb)
        {
            return;
        }
        uint32_t pinMask = LLVertexBuffer::COLD_PIN_NONE;
        if (firedodoIsNativeD3D12UiPassScopeActive())
        {
            pinMask |= LLVertexBuffer::COLD_PIN_UI_PASS;
        }
        if ((vb->mTypeMask & kFiredodoRiggedTypeMask) != 0u)
        {
            pinMask |= LLVertexBuffer::COLD_PIN_RIGGED;
        }
        if (pinMask != LLVertexBuffer::COLD_PIN_NONE)
        {
            vb->mPinnedReasonMask.fetch_or(pinMask, std::memory_order_acq_rel);
            vb->mColdEvictState.store(
                static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Pinned),
                std::memory_order_release);
        }
    }

    static void pinLockFree(const LLVertexBuffer* vb, uint32_t reasonMask) noexcept
    {
        if (!vb)
        {
            return;
        }
        const uint32_t effMask = (reasonMask != 0u)
            ? reasonMask
            : static_cast<uint32_t>(LLVertexBuffer::COLD_PIN_GENERIC);
        vb->mPinnedReasonMask.fetch_or(effMask, std::memory_order_acq_rel);
        uint8_t cur = vb->mColdEvictState.load(std::memory_order_acquire);
        constexpr uint8_t kPinned = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Pinned);
        constexpr uint8_t kEligible = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Eligible);
        constexpr uint8_t kEvicted = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::ColdEvicted);
        while (cur != kEvicted && cur != kPinned)
        {
            if (vb->mColdEvictState.compare_exchange_weak(
                    cur, kPinned, std::memory_order_acq_rel, std::memory_order_acquire))
            {
                vb->mLastArenaResidentFrame.store(0u, std::memory_order_release);
                if (cur == kEligible)
                {
                    firedodoNoteEligibleCandidateRemoved();
                }
                break;
            }
        }
    }

    static void noteResidentLockFree(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept
    {
        if (!vb || vb->mNumVerts == 0u || vb->mMappedData == nullptr)
        {
            return;
        }
        if ((vb->mTypeMask & kFiredodoRiggedTypeMask) != 0u)
        {
            pinLockFree(vb, LLVertexBuffer::COLD_PIN_RIGGED);
            return;
        }
        if (vb->mPinnedReasonMask.load(std::memory_order_acquire) != 0u)
        {
            return;
        }
        constexpr uint8_t kUnclassified = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Unclassified);
        constexpr uint8_t kEligible = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Eligible);
        constexpr uint8_t kPinned = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Pinned);
        uint8_t cur = vb->mColdEvictState.load(std::memory_order_acquire);
        if (cur != kUnclassified)
        {
            // Keep original resident-since frame so untouched static VBOs age monotonically.
            return;
        }
        const uint64_t normFrame = (frameIndex == 0u) ? 1u : frameIndex;
        if (!vb->mColdEvictState.compare_exchange_strong(
                cur, kEligible, std::memory_order_acq_rel, std::memory_order_acquire))
        {
            return;
        }
        if (vb->mPinnedReasonMask.load(std::memory_order_acquire) != 0u)
        {
            uint8_t expected = kEligible;
            vb->mColdEvictState.compare_exchange_strong(
                expected, kPinned, std::memory_order_acq_rel, std::memory_order_acquire);
            return;
        }
        vb->mLastArenaResidentFrame.store(normFrame, std::memory_order_release);
        firedodoNoteEligibleCandidateAdded(normFrame);
    }

    static void resetStateOnMutate(const LLVertexBuffer* vb, bool uiPassActive) noexcept
    {
        if (!vb)
        {
            return;
        }
        if (uiPassActive)
        {
            vb->mPinnedReasonMask.fetch_or(LLVertexBuffer::COLD_PIN_UI_PASS, std::memory_order_acq_rel);
        }
        vb->mLastArenaResidentFrame.store(0u, std::memory_order_release);
        const uint8_t target = (vb->mPinnedReasonMask.load(std::memory_order_acquire) != 0u)
            ? static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Pinned)
            : static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Unclassified);
        constexpr uint8_t kEligible = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Eligible);
        const uint8_t prev = vb->mColdEvictState.exchange(target, std::memory_order_acq_rel);
        if (prev == kEligible)
        {
            firedodoNoteEligibleCandidateRemoved();
        }
    }

    static void noteDestroyed(const LLVertexBuffer* vb) noexcept
    {
        if (!vb)
        {
            return;
        }
        constexpr uint8_t kEligible = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Eligible);
        constexpr uint8_t kUnclassified = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Unclassified);
        const uint8_t prev = vb->mColdEvictState.exchange(kUnclassified, std::memory_order_acq_rel);
        if (prev == kEligible)
        {
            firedodoNoteEligibleCandidateRemoved();
        }
    }

    static void ensureCpuBackingRehydrated(LLVertexBuffer* vb) noexcept
    {
        if (!vb)
        {
            return;
        }
        const bool needVerts = (vb->mNumVerts > 0u && vb->mMappedData == nullptr);
        const bool needIdx = (vb->mNumIndices > 0u && vb->mMappedIndexData == nullptr);
        if (!needVerts && !needIdx)
        {
            return;
        }
        const bool wasColdEvicted =
            (vb->mColdEvictState.load(std::memory_order_acquire) ==
             static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::ColdEvicted));
        if (needVerts)
        {
            const U32 neededVertBytes = LLVertexBuffer::calcOffsets(vb->mTypeMask, vb->mOffsets, vb->mNumVerts);
            vb->mSize = 0u;
            vb->mGLBuffer = 0u;
            if (neededVertBytes > 0u)
            {
                vb->genBuffer(neededVertBytes);
                if (vb->mMappedData && vb->mSize > 0u)
                {
                    std::memset(vb->mMappedData, 0, vb->mSize);
                }
            }
        }
        if (needIdx)
        {
            const U32 idxStride = (vb->mIndicesStride == 4u) ? 4u : 2u;
            const U32 neededIdxBytes = idxStride * vb->mNumIndices;
            vb->mIndicesSize = 0u;
            vb->mGLIndices = 0u;
            if (neededIdxBytes > 0u)
            {
                vb->genIndices(neededIdxBytes);
                if (vb->mMappedIndexData && vb->mIndicesSize > 0u)
                {
                    std::memset(vb->mMappedIndexData, 0, vb->mIndicesSize);
                }
            }
        }
        if (wasColdEvicted)
        {
            const uint64_t zeroFillTotal = sColdZeroFillRehydrations.fetch_add(1u, std::memory_order_relaxed) + 1u;
            if (const FiredodoColdVboZeroFillNotifyFn zeroFn =
                    sFiredodoColdVboZeroFillNotifyFn.load(std::memory_order_acquire))
            {
                zeroFn();
            }
            vb->mPinnedReasonMask.fetch_or(LLVertexBuffer::COLD_PIN_MISS_REBUILD, std::memory_order_acq_rel);
            vb->mLastArenaResidentFrame.store(0u, std::memory_order_release);
            vb->mColdEvictState.store(
                static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Pinned),
                std::memory_order_release);
            uint64_t clearedBytes = 0u;
            bool clearedShard = false;
            {
                auto& shard = firedodoVboRegistryShards()[firedodoVboShardIndex(vb)];
                std::lock_guard<std::mutex> lock(shard.mutex);
                auto it = shard.map.find(vb);
                if (it != shard.map.end() && it->second.coldEvicted)
                {
                    clearedShard = true;
                    clearedBytes =
                        static_cast<uint64_t>(it->second.evictedVertBytes) +
                        static_cast<uint64_t>(it->second.evictedIdxBytes);
                    it->second.coldEvicted = false;
                    it->second.evictedVertBytes = 0u;
                    it->second.evictedIdxBytes = 0u;
                }
            }
            if (clearedShard)
            {
                sColdEvictedVboCount.fetch_sub(1u, std::memory_order_relaxed);
                sColdCurrentlyEvictedBytes.fetch_sub(clearedBytes, std::memory_order_relaxed);
            }
            if (const FiredodoColdVboStateNotifyFn notifyFn =
                    sFiredodoColdVboStateNotifyFn.load(std::memory_order_acquire))
            {
                notifyFn(vb, false);
            }
            LL_WARNS("Firedodo")
                << "Cold-evicted LLVertexBuffer hit memset(0) fallback in ensureCpuBackingRehydrated"
                << " vb=" << vb
                << " verts=" << vb->mNumVerts
                << " indices=" << vb->mNumIndices
                << " coldZeroFillRehydrations=" << zeroFillTotal
                << LL_ENDL;
        }
        sColdRehydratedVboCount.fetch_add(1u, std::memory_order_relaxed);
    }

    static uint64_t flushColdEvictions(uint64_t frameIndex, uint64_t minColdFrames) noexcept
    {
        if (!sVBOPool || !firedodoIsNativeD3D12ZeroGlModeActive())
        {
            return 0u;
        }
        const FiredodoColdVboCanEvictFn canEvictFn =
            sFiredodoColdVboCanEvictFn.load(std::memory_order_acquire);
        if (!canEvictFn)
        {
            // Never evict without the viewer eviction coordinator confirming 100% StaticArena
            // coverage, killswitch state, and live owning LLSpatialGroup canonical rebuild mapping.
            return 0u;
        }
        if (sPendingEligibleVboCount.load(std::memory_order_acquire) == 0u)
        {
            return 0u;
        }
        constexpr uint64_t kMaxU64 = (std::numeric_limits<uint64_t>::max)();
        const uint64_t earliest = sEarliestEligibleResidentFrame.load(std::memory_order_acquire);
        if (earliest == kMaxU64 || frameIndex < earliest || (frameIndex - earliest) < minColdFrames)
        {
            return 0u;
        }

        struct CandidateRef
        {
            LLVertexBuffer* vb = nullptr;
            uint64_t serial = 0u;
            uint32_t epoch = 0u;
            uint64_t residentFrame = 0u;
            std::size_t shardIdx = 0u;
        };

        std::vector<CandidateRef> dueCandidates;
        uint64_t nextEarliestResidentFrame = kMaxU64;
        uint64_t remainingEligible = 0u;

        try
        {
            auto& shards = firedodoVboRegistryShards();
            constexpr uint8_t kEligible = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Eligible);
            for (std::size_t si = 0u; si < shards.size(); ++si)
            {
                std::lock_guard<std::mutex> lock(shards[si].mutex);
                for (const auto& kv : shards[si].map)
                {
                    const LLVertexBuffer* vb = kv.first;
                    const FiredodoVboRegistryEntry& entry = kv.second;
                    if (!vb || entry.usedInUiPass || entry.coldEvicted)
                    {
                        continue;
                    }
                    if (vb->mColdEvictState.load(std::memory_order_acquire) != kEligible)
                    {
                        continue;
                    }
                    if (vb->mPinnedReasonMask.load(std::memory_order_acquire) != 0u ||
                        vb->mMapped ||
                        !vb->mMappedVertexRegions.empty() ||
                        !vb->mMappedIndexRegions.empty() ||
                        vb->mNumVerts == 0u ||
                        (vb->mMappedData == nullptr && vb->mMappedIndexData == nullptr) ||
                        (vb->mTypeMask & kFiredodoRiggedTypeMask) != 0u)
                    {
                        continue;
                    }
                    const uint64_t resFrame = vb->mLastArenaResidentFrame.load(std::memory_order_acquire);
                    if (resFrame == 0u)
                    {
                        continue;
                    }
                    if (frameIndex < resFrame || (frameIndex - resFrame) < minColdFrames)
                    {
                        nextEarliestResidentFrame = (std::min)(nextEarliestResidentFrame, resFrame);
                        ++remainingEligible;
                        continue;
                    }
                    dueCandidates.push_back(CandidateRef{
                        const_cast<LLVertexBuffer*>(vb),
                        entry.serial,
                        entry.epoch,
                        resFrame,
                        si});
                }
            }
        }
        catch (...)
        {
            return 0u;
        }

        const FiredodoColdVboStateNotifyFn stateNotifyFn =
            sFiredodoColdVboStateNotifyFn.load(std::memory_order_acquire);
        uint64_t totalReclaimedThisPass = 0u;
        auto& shards = firedodoVboRegistryShards();
        constexpr uint8_t kEligible = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::Eligible);
        constexpr uint8_t kEvicted = static_cast<uint8_t>(LLVertexBuffer::ColdEvictState::ColdEvicted);
        bool anyDeferredDue = false;

        for (const CandidateRef& cand : dueCandidates)
        {
            LLVertexBuffer* vb = cand.vb;
            if (!vb)
            {
                continue;
            }
            if (!canEvictFn(vb, cand.serial, cand.epoch, frameIndex, minColdFrames))
            {
                if (vb->mColdEvictState.load(std::memory_order_acquire) == kEligible &&
                    vb->mPinnedReasonMask.load(std::memory_order_acquire) == 0u)
                {
                    ++remainingEligible;
                    anyDeferredDue = true;
                }
                continue;
            }

            DetachedColdAllocation det{};
            bool didEvict = false;
            {
                auto& shard = shards[cand.shardIdx];
                std::lock_guard<std::mutex> lock(shard.mutex);
                auto it = shard.map.find(vb);
                if (it != shard.map.end() &&
                    it->second.serial == cand.serial &&
                    it->second.epoch == cand.epoch &&
                    !it->second.usedInUiPass &&
                    !it->second.coldEvicted &&
                    vb->mPinnedReasonMask.load(std::memory_order_acquire) == 0u &&
                    !vb->mMapped &&
                    vb->mMappedVertexRegions.empty() &&
                    vb->mMappedIndexRegions.empty() &&
                    vb->mNumVerts > 0u &&
                    (vb->mMappedData != nullptr || vb->mMappedIndexData != nullptr))
                {
                    uint8_t expected = kEligible;
                    if (vb->mColdEvictState.compare_exchange_strong(
                            expected, kEvicted, std::memory_order_acq_rel, std::memory_order_acquire))
                    {
                        det.vertData = vb->mMappedData;
                        det.vertBytes = vb->mSize;
                        det.glBuf = vb->mGLBuffer;
                        det.idxData = vb->mMappedIndexData;
                        det.idxBytes = vb->mIndicesSize;
                        det.glIdx = vb->mGLIndices;

                        vb->mMappedData = nullptr;
                        vb->mSize = 0u;
                        vb->mGLBuffer = 0u;
                        vb->mMappedIndexData = nullptr;
                        vb->mIndicesSize = 0u;
                        vb->mGLIndices = 0u;

                        it->second.coldEvicted = true;
                        it->second.evictedVertBytes = det.vertBytes;
                        it->second.evictedIdxBytes = det.idxBytes;
                        didEvict = true;
                    }
                }
            }

            if (didEvict)
            {
                if (det.vertData != nullptr || det.glBuf != 0u)
                {
                    sVBOPool->freeColdEvicted(GL_ARRAY_BUFFER, det.vertBytes, det.glBuf, det.vertData);
                }
                if (det.idxData != nullptr || det.glIdx != 0u)
                {
                    sVBOPool->freeColdEvicted(GL_ELEMENT_ARRAY_BUFFER, det.idxBytes, det.glIdx, det.idxData);
                }
                const uint64_t reclaimed =
                    static_cast<uint64_t>(det.vertBytes) + static_cast<uint64_t>(det.idxBytes);
                firedodoNoteEligibleCandidateRemoved();
                sColdEvictedVboCount.fetch_add(1u, std::memory_order_relaxed);
                sColdCurrentlyEvictedBytes.fetch_add(reclaimed, std::memory_order_relaxed);
                sColdTotalReclaimedBytes.fetch_add(reclaimed, std::memory_order_relaxed);
                totalReclaimedThisPass += reclaimed;
                if (stateNotifyFn)
                {
                    stateNotifyFn(vb, true);
                }
            }
        }

        if (anyDeferredDue)
        {
            const uint64_t retryAnchor =
                (frameIndex + 16u > minColdFrames) ? (frameIndex + 16u - minColdFrames) : 1u;
            nextEarliestResidentFrame = (std::min)(nextEarliestResidentFrame, retryAnchor);
        }
        sEarliestEligibleResidentFrame.store(
            (remainingEligible > 0u) ? nextEarliestResidentFrame : kMaxU64,
            std::memory_order_release);

        if (totalReclaimedThisPass > 0u)
        {
            (void)firedodoTrimVboPoolIdleFreeList(32ULL * 1024ULL * 1024ULL);
        }
        return totalReclaimedThisPass;
    }
};

namespace
{
void firedodoInitVboColdEvictStateOnCreate(const LLVertexBuffer* vb) noexcept
{
    LLNavShapeVBOManager::initColdEvictStateOnCreate(vb);
}

void firedodoResetVboColdEvictStateOnMutate(const LLVertexBuffer* vb, bool uiPassActive) noexcept
{
    LLNavShapeVBOManager::resetStateOnMutate(vb, uiPassActive);
}

void firedodoNoteVboColdEvictDestroyed(const LLVertexBuffer* vb) noexcept
{
    LLNavShapeVBOManager::noteDestroyed(vb);
}
}

void firedodoNoteVboGpuArenaResident(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept
{
    LLNavShapeVBOManager::noteResidentLockFree(vb, frameIndex);
    firedodoMarkVboTrackedForRetainedCache(vb);
}

void firedodoMarkVboEligibleForColdCpuEviction(const LLVertexBuffer* vb, uint64_t frameIndex) noexcept
{
    firedodoNoteVboGpuArenaResident(vb, frameIndex);
}

void firedodoPinVboPreventColdCpuEvictionWithReason(const LLVertexBuffer* vb, uint32_t reasonMask) noexcept
{
    LLNavShapeVBOManager::pinLockFree(vb, reasonMask);
}

void firedodoPinVboPreventColdCpuEviction(const LLVertexBuffer* vb) noexcept
{
    LLNavShapeVBOManager::pinLockFree(vb, LLVertexBuffer::COLD_PIN_GENERIC);
}

bool firedodoIsVboColdCpuEvicted(const LLVertexBuffer* vb) noexcept
{
    return vb != nullptr && vb->isColdCpuEvicted();
}

uint64_t firedodoFlushColdCpuVboEvictions(uint64_t frameIndex, uint64_t minColdFrames) noexcept
{
    return LLNavShapeVBOManager::flushColdEvictions(frameIndex, minColdFrames);
}

uint64_t firedodoGetColdZeroFillRehydrations() noexcept
{
    return sColdZeroFillRehydrations.load(std::memory_order_relaxed);
}

uint64_t firedodoTrimVboPoolIdleFreeList(uint64_t maxReservedBytes) noexcept
{
    if (!sVBOPool)
    {
        return 0u;
    }
    const uint64_t trimmed = sVBOPool->trimIdleFreeList(maxReservedBytes);
    return trimmed;
}

void firedodoQueryColdCpuVboEvictionStats(
    uint64_t* outEvictedCount,
    uint64_t* outCurrentlyEvictedBytes,
    uint64_t* outTotalReclaimedBytes,
    uint64_t* outRehydratedCount) noexcept
{
    if (outEvictedCount)
    {
        *outEvictedCount = sColdEvictedVboCount.load(std::memory_order_relaxed);
    }
    if (outCurrentlyEvictedBytes)
    {
        *outCurrentlyEvictedBytes = sColdCurrentlyEvictedBytes.load(std::memory_order_relaxed);
    }
    if (outTotalReclaimedBytes)
    {
        *outTotalReclaimedBytes = sColdTotalReclaimedBytes.load(std::memory_order_relaxed);
    }
    if (outRehydratedCount)
    {
        *outRehydratedCount = sColdRehydratedVboCount.load(std::memory_order_relaxed);
    }
}

void LLVertexBufferData::drawWithMatrix()
{
    if (!mVB)
    {
        llassert(false);
        // Not supposed to happen, check buffer generation
        return;
    }

    if (mTexName)
    {
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mTexName);
    }
    else
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(mModelView));
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(mProjection));
    gGL.matrixMode(LLRender::MM_TEXTURE0);
    gGL.pushMatrix();
    gGL.loadMatrix(glm::value_ptr(mTexture0));

    mVB->setBuffer();
    mVB->drawArrays(mMode, 0, mCount);

    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_PROJECTION);
    gGL.popMatrix();
    gGL.matrixMode(LLRender::MM_MODELVIEW);
    gGL.popMatrix();
}

void LLVertexBufferData::draw()
{
    if (!mVB)
    {
        llassert(false);
        // Not supposed to happen, check buffer generation
        return;
    }

    if (mTexName)
    {
        gGL.getTexUnit(0)->bindManual(LLTexUnit::TT_TEXTURE, mTexName);
    }
    else
    {
        gGL.getTexUnit(0)->unbind(LLTexUnit::TT_TEXTURE);
    }

    mVB->setBuffer();
    mVB->drawArrays(mMode, 0, mCount);
}

//============================================================================

//static
U64 LLVertexBuffer::getBytesAllocated()
{
    return sVBOPool ? sVBOPool->getVramBytesUsed() : 0;
}

//============================================================================
//
//static
bool LLVertexBuffer::sLazyGLBufferMode = true;
U32 LLVertexBuffer::sGLRenderBuffer = 0;
U32 LLVertexBuffer::sGLRenderIndices = 0;
U32 LLVertexBuffer::sLastMask = 0;
U32 LLVertexBuffer::sVertexCount = 0;


//NOTE: each component must be AT LEAST 4 bytes in size to avoid a performance penalty on AMD hardware
const U32 LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_MAX] =
{
    sizeof(LLVector4), // TYPE_VERTEX,
    sizeof(LLVector4), // TYPE_NORMAL,
    sizeof(LLVector2), // TYPE_TEXCOORD0,
    sizeof(LLVector2), // TYPE_TEXCOORD1,
    sizeof(LLVector2), // TYPE_TEXCOORD2,
    sizeof(LLVector2), // TYPE_TEXCOORD3,
    sizeof(LLColor4U), // TYPE_COLOR,
    sizeof(LLColor4U), // TYPE_EMISSIVE, only alpha is used currently
    sizeof(LLVector4), // TYPE_TANGENT,
    sizeof(F32),       // TYPE_WEIGHT,
    sizeof(LLVector4), // TYPE_WEIGHT4,
    sizeof(LLVector4), // TYPE_CLOTHWEIGHT,
    sizeof(U64),       // TYPE_JOINT,
    sizeof(LLVector4), // TYPE_TEXTURE_INDEX (actually exists as position.w), no extra data, but stride is 16 bytes
};

static const std::string vb_type_name[] =
{
    "TYPE_VERTEX",
    "TYPE_NORMAL",
    "TYPE_TEXCOORD0",
    "TYPE_TEXCOORD1",
    "TYPE_TEXCOORD2",
    "TYPE_TEXCOORD3",
    "TYPE_COLOR",
    "TYPE_EMISSIVE",
    "TYPE_TANGENT",
    "TYPE_WEIGHT",
    "TYPE_WEIGHT4",
    "TYPE_CLOTHWEIGHT",
    "TYPE_JOINT"
    "TYPE_TEXTURE_INDEX",
    "TYPE_MAX",
    "TYPE_INDEX",
};

const U32 LLVertexBuffer::sGLMode[LLRender::NUM_MODES] =
{
    GL_TRIANGLES,
    GL_TRIANGLE_STRIP,
    GL_TRIANGLE_FAN,
    GL_POINTS,
    GL_LINES,
    GL_LINE_STRIP,
    GL_LINE_LOOP,
};

//static
void LLVertexBuffer::setupClientArrays(U32 data_mask)
{
    sLastMask = data_mask;
}

//static
void LLVertexBuffer::drawArrays(U32 mode, const std::vector<LLVector3>& pos)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    gGL.begin(mode);
    for (auto& v : pos)
    {
        gGL.vertex3fv(v.mV);
    }
    gGL.end();
    gGL.flush();
}

//static
void LLVertexBuffer::drawElements(U32 mode, const LLVector4a* pos, const LLVector2* tc, U32 num_indices, const U16* indicesp)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    llassert(LLGLSLShader::sCurBoundShaderPtr != NULL);

    // <FS:Beq> FIRE-29679 trap empty calls that cause crashes when rezzing in OpenSim.
    if(pos == nullptr || indicesp == nullptr )
    {
        LL_WARNS() << "Called drawElements with null pos or null indices" << LL_ENDL;
        return;
    }
    // </FS:Beq>

    // <FS:Ansariel> Crash fix due to invalid calls to drawElements by Drake Arconis
    if (num_indices == 0)
    {
        LL_WARNS() << "Called drawElements with 0 indices" << LL_ENDL;
        return;
    }
    // </FS:Ansariel>

    STOP_GLERROR;

    gGL.syncMatrices();

    unbind();

    gGL.begin(mode);

    if (tc != nullptr)
    {
        for (U32 i = 0; i < num_indices; ++i)
        {
            U16 idx = indicesp[i];
            gGL.texCoord2fv(tc[idx].mV);
            gGL.vertex3fv(pos[idx].getF32ptr());
        }
    }
    else
    {
        for (U32 i = 0; i < num_indices; ++i)
        {
            U16 idx = indicesp[i];
            gGL.vertex3fv(pos[idx].getF32ptr());
        }
    }
    gGL.end();
    gGL.flush();
}

bool LLVertexBuffer::validateRange(U32 start, U32 end, U32 count, U32 indices_offset) const
{
    if (!gDebugGL)
    {
        return true;
    }

    llassert(start < mNumVerts);
    llassert(end < mNumVerts);

    if (start >= mNumVerts ||
        end >= mNumVerts)
    {
        LL_ERRS() << "Bad vertex buffer draw range: [" << start << ", " << end << "] vs " << mNumVerts << LL_ENDL;
    }

    if (indices_offset >= mNumIndices ||
        indices_offset + count > mNumIndices)
    {
        LL_ERRS() << "Bad index buffer draw range: [" << indices_offset << ", " << indices_offset+count << "]" << LL_ENDL;
    }

    {
#if 0  // not a reliable test for VBOs that are not backed by a CPU buffer
        U16* idx = (U16*) mMappedIndexData+indices_offset;
        for (U32 i = 0; i < count; ++i)
        {
            llassert(idx[i] >= start);
            llassert(idx[i] <= end);

            if (idx[i] < start || idx[i] > end)
            {
                LL_ERRS() << "Index out of range: " << idx[i] << " not in [" << start << ", " << end << "]" << LL_ENDL;
            }
        }

        LLVector4a* v = (LLVector4a*)mMappedData;

        for (U32 i = start; i <= end; ++i)
        {
            if (!v[i].isFinite3())
            {
                LL_ERRS() << "Non-finite vertex position data detected." << LL_ENDL;
            }
        }

        LLGLSLShader* shader = LLGLSLShader::sCurBoundShaderPtr;

        if (shader && shader->mFeatures.mIndexedTextureChannels > 1)
        {
            LLVector4a* v = (LLVector4a*) mMappedData;

            for (U32 i = start; i < end; i++)
            {
                U32 idx = (U32) (v[i][3]+0.25f);
                if (idx >= (U32)shader->mFeatures.mIndexedTextureChannels)
                {
                    LL_ERRS() << "Bad texture index found in vertex data stream." << LL_ENDL;
                }
            }
        }
#endif
    }

    return true;
}

#if LL_PROFILER_ENABLE_RENDER_DOC
void LLVertexBuffer::setLabel(const char* label) {
    LL_LABEL_OBJECT_GL(GL_BUFFER, mGLBuffer, strlen(label), label);
}
#endif

void LLVertexBuffer::clone(LLVertexBuffer& target) const
{
    target.mTypeMask = mTypeMask;
    target.mIndicesType = mIndicesType;
    target.mIndicesStride = mIndicesStride;
    if (target.getNumVerts() != getNumVerts() ||
        target.getNumIndices() != getNumIndices())
    {
        target.allocateBuffer(getNumVerts(), getNumIndices());
    }
}

void LLVertexBuffer::drawRange(U32 mode, U32 start, U32 end, U32 count, U32 indices_offset) const
{
    llassert(validateRange(start, end, count, indices_offset));
    llassert(mGLBuffer == sGLRenderBuffer);
    llassert(mGLIndices == sGLRenderIndices);
    if (firedodoIsNativeD3D12UiPassScopeActive())
    {
        if (count > 0)
        {
            firedodoNoteVboUsedInUiPass(this);
            LLNavShapeVBOManager::ensureCpuBackingRehydrated(const_cast<LLVertexBuffer*>(this));
            if (FiredodoNativeUiVertexDrawFn drawFn = sFiredodoNativeUiVertexDrawFn.load(std::memory_order_acquire))
            {
                drawFn(
                    this,
                    mode,
                    true,
                    start,
                    end,
                    count,
                    indices_offset,
                    mTypeMask,
                    mNumVerts,
                    mNumIndices,
                    mIndicesStride,
                    mMappedData,
                    mMappedIndexData,
                    mOffsets);
            }
        }
    }
}

void LLVertexBuffer::drawRangeFast(U32 mode, U32 start, U32 end, U32 count, U32 indices_offset) const
{
    if (firedodoIsNativeD3D12UiPassScopeActive())
    {
        if (count > 0)
        {
            firedodoNoteVboUsedInUiPass(this);
            LLNavShapeVBOManager::ensureCpuBackingRehydrated(const_cast<LLVertexBuffer*>(this));
            if (FiredodoNativeUiVertexDrawFn drawFn = sFiredodoNativeUiVertexDrawFn.load(std::memory_order_acquire))
            {
                drawFn(
                    this,
                    mode,
                    true,
                    start,
                    end,
                    count,
                    indices_offset,
                    mTypeMask,
                    mNumVerts,
                    mNumIndices,
                    mIndicesStride,
                    mMappedData,
                    mMappedIndexData,
                    mOffsets);
            }
        }
    }
}


void LLVertexBuffer::draw(U32 mode, U32 count, U32 indices_offset) const
{
    if (mNumVerts == 0 || count == 0)
    {
        return;
    }
    drawRange(mode, 0, mNumVerts-1, count, indices_offset);
}


void LLVertexBuffer::drawArrays(U32 mode, U32 first, U32 count) const
{
    llassert(first + count <= mNumVerts);
    llassert(mGLBuffer == sGLRenderBuffer);
    llassert(mGLIndices == sGLRenderIndices);

    if (firedodoIsNativeD3D12UiPassScopeActive())
    {
        if (count > 0)
        {
            firedodoNoteVboUsedInUiPass(this);
            LLNavShapeVBOManager::ensureCpuBackingRehydrated(const_cast<LLVertexBuffer*>(this));
            if (FiredodoNativeUiVertexDrawFn drawFn = sFiredodoNativeUiVertexDrawFn.load(std::memory_order_acquire))
            {
                drawFn(
                    this,
                    mode,
                    false,
                    first,
                    first + count - 1u,
                    count,
                    0u,
                    mTypeMask,
                    mNumVerts,
                    mNumIndices,
                    mIndicesStride,
                    mMappedData,
                    mMappedIndexData,
                    mOffsets);
            }
        }
    }
}

//static
void LLVertexBuffer::initClass(LLWindow* window)
{
    llassert(sVBOPool == nullptr);

    if (gGLManager.mIsApple)
    {
        LL_INFOS() << "VBO Pooling Disabled" << LL_ENDL;
        sVBOPool = new LLAppleVBOPool();
    }
    else
    {
        LL_INFOS() << "VBO Pooling Enabled" << LL_ENDL;
        sVBOPool = new LLDefaultVBOPool();
    }

#if ENABLE_GL_WORK_QUEUE
    sQueue = new GLWorkQueue();

    for (int i = 0; i < THREAD_COUNT; ++i)
    {
        sVBOThread[i] = new LLGLWorkerThread("VBO Worker", sQueue, window);
        sVBOThread[i]->start();
    }
#endif
}

//static
void LLVertexBuffer::unbind()
{
    sGLRenderBuffer = 0;
    sGLRenderIndices = 0;
}

//static
void LLVertexBuffer::cleanupClass()
{
    unbind();

    delete sVBOPool;
    sVBOPool = nullptr;

#if ENABLE_GL_WORK_QUEUE
    sQueue->close();
    for (int i = 0; i < THREAD_COUNT; ++i)
    {
        sVBOThread[i]->shutdown();
        delete sVBOThread[i];
        sVBOThread[i] = nullptr;
    }

    delete sQueue;
    sQueue = nullptr;
#endif
}

//----------------------------------------------------------------------------

LLVertexBuffer::LLVertexBuffer(U32 typemask)
:   LLRefCount(),
    mTypeMask(typemask)
{
    //zero out offsets
    for (U32 i = 0; i < TYPE_MAX; i++)
    {
        mOffsets[i] = 0;
    }
    firedodoRegisterVboCreated(this);
}

//static
void LLVertexBuffer::flushBuffers()
{
    // Phase 9 Zero-GL: CPU-mapped buffers need no GL dirty-region flush.
}

//static
U32 LLVertexBuffer::calcOffsets(const U32& typemask, U32* offsets, U32 num_vertices)
{
    U32 offset = 0;
    for (U32 i=0; i<TYPE_TEXTURE_INDEX; i++)
    {
        U32 mask = 1<<i;
        if (typemask & mask)
        {
            if (offsets && LLVertexBuffer::sTypeSize[i])
            {
                offsets[i] = offset;
                offset += LLVertexBuffer::sTypeSize[i]*num_vertices;
                offset = (offset + 0xF) & ~0xF;
            }
        }
    }

    offsets[TYPE_TEXTURE_INDEX] = offsets[TYPE_VERTEX] + 12;

    return offset;
}

//static
U32 LLVertexBuffer::calcVertexSize(const U32& typemask)
{
    U32 size = 0;
    for (U32 i = 0; i < TYPE_TEXTURE_INDEX; i++)
    {
        U32 mask = 1<<i;
        if (typemask & mask)
        {
            size += LLVertexBuffer::sTypeSize[i];
        }
    }

    return size;
}

// protected, use unref()
//virtual
LLVertexBuffer::~LLVertexBuffer()
{
    firedodoUnregisterVboDestroyed(this);
    if (mMapped)
    { // is on the mapped buffer list but doesn't need to be flushed
        mMapped = false;
        unmapBuffer();
    }

    destroyGLBuffer();
    destroyGLIndices();

    if (mMappedData)
    {
        LL_ERRS() << "Failed to clear vertex buffer's vertices" << LL_ENDL;
    }
    if (mMappedIndexData)
    {
        LL_ERRS() << "Failed to clear vertex buffer's indices" << LL_ENDL;
    }
};

//----------------------------------------------------------------------------

void LLVertexBuffer::genBuffer(U32 size)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    llassert(sVBOPool);

    if (sVBOPool)
    {
        llassert(mSize == 0);
        llassert(mGLBuffer == 0);
        llassert(mMappedData == nullptr);

        mSize = size;
        sVBOPool->allocate(GL_ARRAY_BUFFER, mSize, mGLBuffer, mMappedData);
    }
}

void LLVertexBuffer::genIndices(U32 size)
{
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    llassert(sVBOPool);

    if (sVBOPool)
    {
        llassert(mIndicesSize == 0);
        llassert(mGLIndices == 0);
        llassert(mMappedIndexData == nullptr);
        mIndicesSize = size;
        sVBOPool->allocate(GL_ELEMENT_ARRAY_BUFFER, mIndicesSize, mGLIndices, mMappedIndexData);
    }
}

bool LLVertexBuffer::createGLBuffer(U32 size)
{
    firedodoBumpVboEpoch(this);
    if (mGLBuffer || mMappedData)
    {
        destroyGLBuffer();
    }

    if (size == 0)
    {
        return true;
    }

    bool success = true;

    genBuffer(size);

    if (!mMappedData)
    {
        success = false;
    }
    return success;
}

bool LLVertexBuffer::createGLIndices(U32 size)
{
    firedodoBumpVboEpoch(this);
    if (mGLIndices || mMappedIndexData)
    {
        destroyGLIndices();
    }

    if (size == 0)
    {
        return true;
    }

    bool success = true;

    genIndices(size);

    if (!mMappedIndexData)
    {
        success = false;
    }
    return success;
}

void LLVertexBuffer::destroyGLBuffer()
{
    if (mGLBuffer || mMappedData)
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        //llassert(sVBOPool);
        if (sVBOPool)
        {
            sVBOPool->free(GL_ARRAY_BUFFER, mSize, mGLBuffer, mMappedData);
        }

        mSize = 0;
        mGLBuffer = 0;
        mMappedData = nullptr;
    }
    mMappedVertexRegions.clear();
}

void LLVertexBuffer::destroyGLIndices()
{
    if (mGLIndices || mMappedIndexData)
    {
        LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
        //llassert(sVBOPool);
        if (sVBOPool)
        {
            sVBOPool->free(GL_ELEMENT_ARRAY_BUFFER, mIndicesSize, mGLIndices, mMappedIndexData);
        }

        mIndicesSize = 0;
        mGLIndices = 0;
        mMappedIndexData = nullptr;
    }
    mMappedIndexRegions.clear();
}

bool LLVertexBuffer::updateNumVerts(U32 nverts)
{
    llassert(nverts >= 0);

    firedodoBumpVboEpoch(this);

    bool success = true;

    U32 needed_size = calcOffsets(mTypeMask, mOffsets, nverts);

    if (needed_size != mSize)
    {
        success &= createGLBuffer(needed_size);
    }

    llassert(mSize == needed_size);
    mNumVerts = nverts;
    return success;
}

bool LLVertexBuffer::updateNumIndices(U32 nindices)
{
    llassert(nindices >= 0);

    firedodoBumpVboEpoch(this);

    bool success = true;

    U32 needed_size = sizeof(U16) * nindices;

    if (needed_size != mIndicesSize)
    {
        success &= createGLIndices(needed_size);
    }

    llassert(mIndicesSize == needed_size);
    mNumIndices = nindices;
    return success;
}

bool LLVertexBuffer::allocateBuffer(U32 nverts, U32 nindices)
{
    if (nverts < 0 || nindices < 0)
    {
        LL_ERRS() << "Bad vertex buffer allocation: " << nverts << " : " << nindices << LL_ENDL;
    }

    firedodoBumpVboEpoch(this);

    bool success = true;

    success &= updateNumVerts(nverts);
    success &= updateNumIndices(nindices);

    return success;
}

//----------------------------------------------------------------------------

// Map for data access
U8* LLVertexBuffer::mapVertexBuffer(LLVertexBuffer::AttributeType type, U32 index, S32 count)
{
    (void)count;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    LLNavShapeVBOManager::ensureCpuBackingRehydrated(this);
    firedodoBumpVboEpoch(this);
    return mMappedData ? (mMappedData + mOffsets[type] + sTypeSize[type] * index) : nullptr;
}


U8* LLVertexBuffer::mapIndexBuffer(U32 index, S32 count)
{
    (void)count;
    LL_PROFILE_ZONE_SCOPED_CATEGORY_VERTEX;
    LLNavShapeVBOManager::ensureCpuBackingRehydrated(this);
    firedodoBumpVboEpoch(this);
    const U32 stride = (mIndicesStride == 4u) ? 4u : sizeof(U16);
    return mMappedIndexData ? (mMappedIndexData + stride * index) : nullptr;
}

void LLVertexBuffer::flush_vbo(GLenum target, U32 start, U32 end, void* data, U8* dst)
{
    if (dst == nullptr &&
        ((target == GL_ARRAY_BUFFER && mNumVerts > 0u) ||
         (target == GL_ELEMENT_ARRAY_BUFFER && mNumIndices > 0u)))
    {
        LLNavShapeVBOManager::ensureCpuBackingRehydrated(this);
        dst = (target == GL_ELEMENT_ARRAY_BUFFER) ? mMappedIndexData : mMappedData;
    }
    firedodoBumpVboEpoch(this);
    if (dst != nullptr && data != nullptr && (U8*)data != dst + start && end >= start)
    {
        memcpy(dst + start, data, end - start + 1);
    }
}

void LLVertexBuffer::unmapBuffer()
{
    mMapped = false;
    firedodoBumpGlobalVboEpochForUnmap(this);
}

void LLVertexBuffer::_mapBuffer()
{
}

void LLVertexBuffer::ensureGLBufferReady()
{
}

void LLVertexBuffer::_unmapBuffer()
{
    mMapped = false;
    firedodoBumpGlobalVboEpochForUnmap(this);
}

//----------------------------------------------------------------------------

template <class T,LLVertexBuffer::AttributeType type> struct VertexBufferStrider
{
    typedef LLStrider<T> strider_t;
    static bool get(LLVertexBuffer& vbo,
                    strider_t& strider,
                    S32 index, S32 count)
    {
        if (type == LLVertexBuffer::TYPE_INDEX)
        {
            U8* ptr = vbo.mapIndexBuffer(index, count);

            if (ptr == NULL)
            {
                LL_WARNS() << "mapIndexBuffer failed!" << LL_ENDL;
                return false;
            }

            strider = (T*)ptr;
            strider.setStride(0);
            return true;
        }
        else if (vbo.hasDataType(type))
        {
            U32 stride = LLVertexBuffer::sTypeSize[type];

            U8* ptr = vbo.mapVertexBuffer(type, index, count);

            if (ptr == NULL)
            {
                LL_WARNS() << "mapVertexBuffer failed!" << LL_ENDL;
                return false;
            }

            strider = (T*)ptr;
            strider.setStride(stride);
            return true;
        }
        else
        {
            LL_ERRS() << "VertexBufferStrider could not find valid vertex data." << LL_ENDL;
        }
        return false;
    }
};

bool LLVertexBuffer::getVertexStrider(LLStrider<LLVector3>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector3,TYPE_VERTEX>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getVertexStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_VERTEX>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getIndexStrider(LLStrider<U16>& strider, U32 index, S32 count)
{
    llassert(mIndicesStride == 2); // cannot access 32-bit indices with U16 strider
    llassert(mIndicesType == GL_UNSIGNED_SHORT);
    return VertexBufferStrider<U16,TYPE_INDEX>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTexCoord0Strider(LLStrider<LLVector2>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector2,TYPE_TEXCOORD0>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTexCoord1Strider(LLStrider<LLVector2>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector2,TYPE_TEXCOORD1>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTexCoord2Strider(LLStrider<LLVector2>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector2,TYPE_TEXCOORD2>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getNormalStrider(LLStrider<LLVector3>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector3,TYPE_NORMAL>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getNormalStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a, TYPE_NORMAL>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTangentStrider(LLStrider<LLVector3>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector3,TYPE_TANGENT>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getTangentStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_TANGENT>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getColorStrider(LLStrider<LLColor4U>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLColor4U,TYPE_COLOR>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getEmissiveStrider(LLStrider<LLColor4U>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLColor4U,TYPE_EMISSIVE>::get(*this, strider, index, count);
}
bool LLVertexBuffer::getWeightStrider(LLStrider<F32>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<F32,TYPE_WEIGHT>::get(*this, strider, index, count);
}

// <FS:Ansariel> Vectorized Weight4Strider and ClothWeightStrider by Drake Arconis
//bool LLVertexBuffer::getWeight4Strider(LLStrider<LLVector4>& strider, U32 index, S32 count)
//{
//  return VertexBufferStrider<LLVector4,TYPE_WEIGHT4>::get(*this, strider, index, count);
//}
//
//bool LLVertexBuffer::getClothWeightStrider(LLStrider<LLVector4>& strider, U32 index, S32 count)
//{
//  return VertexBufferStrider<LLVector4,TYPE_CLOTHWEIGHT>::get(*this, strider, index, count);
//}
bool LLVertexBuffer::getWeight4Strider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_WEIGHT4>::get(*this, strider, index, count);
}

bool LLVertexBuffer::getClothWeightStrider(LLStrider<LLVector4a>& strider, U32 index, S32 count)
{
    return VertexBufferStrider<LLVector4a,TYPE_CLOTHWEIGHT>::get(*this, strider, index, count);
}
// </FS:Ansariel>

//----------------------------------------------------------------------------


// Set for rendering
void LLVertexBuffer::setBuffer()
{
    if (mMapped)
    {
        LL_WARNS_ONCE() << "Missing call to unmapBuffer or flushBuffers" << LL_ENDL;
        flushBuffers();
    }
    ensureGLBufferReady();
    llassert(mMappedVertexRegions.empty());
    llassert(mMappedIndexRegions.empty());
    llassert(LLGLSLShader::sCurBoundShaderPtr);
    if (LLGLSLShader::sCurBoundShaderPtr)
    {
        U32 data_mask = LLGLSLShader::sCurBoundShaderPtr->mAttributeMask;
        llassert_msg((data_mask & mTypeMask) == data_mask,
            "Attribute mask mismatch! mTypeMask should be a superset of data_mask.  data_mask: 0x"
                    << std::hex << data_mask << " mTypeMask: 0x" << mTypeMask << " Missing: 0x" << (data_mask & ~mTypeMask) <<  std::dec);
        sLastMask = data_mask;
    }
    sGLRenderBuffer = mGLBuffer;
    sGLRenderIndices = mGLIndices;
}


// virtual (default)
void LLVertexBuffer::setupVertexBuffer()
{
    // Phase 9 Zero-GL: GL vertex attribute pointer setup purged.
}

void LLVertexBuffer::setPositionData(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, 0, sizeof(LLVector4a) * getNumVerts()-1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setTexCoord0Data(const LLVector2* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD0], mOffsets[TYPE_TEXCOORD0] + sTypeSize[TYPE_TEXCOORD0] * getNumVerts() - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTexCoord1Data(const LLVector2* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD1], mOffsets[TYPE_TEXCOORD1] + sTypeSize[TYPE_TEXCOORD1] * getNumVerts() - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setColorData(const LLColor4U* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_COLOR], mOffsets[TYPE_COLOR] + sTypeSize[TYPE_COLOR] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setNormalData(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_NORMAL], mOffsets[TYPE_NORMAL] + sTypeSize[TYPE_NORMAL] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setTangentData(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TANGENT], mOffsets[TYPE_TANGENT] + sTypeSize[TYPE_TANGENT] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setWeight4Data(const LLVector4a* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_WEIGHT4], mOffsets[TYPE_WEIGHT4] + sTypeSize[TYPE_WEIGHT4] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setJointData(const U64* data)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_JOINT], mOffsets[TYPE_JOINT] + sTypeSize[TYPE_JOINT] * getNumVerts() - 1, (U8*) data, mMappedData);
}

void LLVertexBuffer::setIndexData(const U16* data)
{
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, 0, sizeof(U16) * getNumIndices() - 1, (U8*) data, mMappedIndexData);
}

void LLVertexBuffer::setIndexData(const U32* data)
{
    if (mIndicesType != GL_UNSIGNED_INT)
    { // HACK -- vertex buffers are initialized as 16-bit indices, but can be switched to 32-bit indices
        mIndicesType = GL_UNSIGNED_INT;
        mIndicesStride = 4;
        mNumIndices /= 2;
    }
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, 0, sizeof(U32) * getNumIndices() - 1, (U8*)data, mMappedIndexData);
}

void LLVertexBuffer::setPositionData(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, offset * sizeof(LLVector4a), (offset + count) * sizeof(LLVector4a) - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setNormalData(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_NORMAL] + offset * sTypeSize[TYPE_NORMAL], mOffsets[TYPE_NORMAL] + (offset + count) * sTypeSize[TYPE_NORMAL] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTexCoord0Data(const LLVector2* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD0] + offset * sTypeSize[TYPE_TEXCOORD0], mOffsets[TYPE_TEXCOORD0] + (offset + count) * sTypeSize[TYPE_TEXCOORD0] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTexCoord1Data(const LLVector2* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TEXCOORD1] + offset * sTypeSize[TYPE_TEXCOORD1], mOffsets[TYPE_TEXCOORD1] + (offset + count) * sTypeSize[TYPE_TEXCOORD1] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setColorData(const LLColor4U* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_COLOR] + offset * sTypeSize[TYPE_COLOR], mOffsets[TYPE_COLOR] + (offset + count) * sTypeSize[TYPE_COLOR] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setTangentData(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_TANGENT] + offset * sTypeSize[TYPE_TANGENT], mOffsets[TYPE_TANGENT] + (offset + count) * sTypeSize[TYPE_TANGENT] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setWeight4Data(const LLVector4a* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_WEIGHT4] + offset * sTypeSize[TYPE_WEIGHT4], mOffsets[TYPE_WEIGHT4] + (offset + count) * sTypeSize[TYPE_WEIGHT4] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setJointData(const U64* data, U32 offset, U32 count)
{
    flush_vbo(GL_ARRAY_BUFFER, mOffsets[TYPE_JOINT] + offset * sTypeSize[TYPE_JOINT], mOffsets[TYPE_JOINT] + (offset + count) * sTypeSize[TYPE_JOINT] - 1, (U8*)data, mMappedData);
}

void LLVertexBuffer::setIndexData(const U16* data, U32 offset, U32 count)
{
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, offset * sizeof(U16), (offset + count) * sizeof(U16) - 1, (U8*)data, mMappedIndexData);
}

void LLVertexBuffer::setIndexData(const U32* data, U32 offset, U32 count)
{
    if (mIndicesType != GL_UNSIGNED_INT)
    { // HACK -- vertex buffers are initialized as 16-bit indices, but can be switched to 32-bit indices
        mIndicesType = GL_UNSIGNED_INT;
        mIndicesStride = 4;
        mNumIndices /= 2;
    }
    flush_vbo(GL_ELEMENT_ARRAY_BUFFER, offset * sizeof(U32), (offset + count) * sizeof(U32) - 1, (U8*)data, mMappedIndexData);
}




