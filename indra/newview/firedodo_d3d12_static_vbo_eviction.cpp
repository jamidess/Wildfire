// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "firedodo_d3d12_static_vbo_eviction_internal.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#endif

namespace firedodo_static_vbo_eviction
{
namespace
{
std::atomic<int> sKillswitchTestOverride{-1};
std::atomic<std::uint64_t> sColdZeroFillRehydrations{0u};
std::atomic<std::uint64_t> sCanonicalRebuildRequestsTotal{0u};
std::atomic<std::uint64_t> sCanonicalRebuildDeviceLossTotal{0u};
std::atomic<std::uint64_t> sCanonicalRebuildSliceMissTotal{0u};
std::atomic<std::uint64_t> sCanonicalRebuildUnmatchedTotal{0u};
std::atomic<std::uint64_t> sGpuCompactionsAttempted{0u};
std::atomic<std::uint64_t> sGpuCompactionsSucceeded{0u};
std::atomic<std::uint64_t> sGpuCompactionsFallbackReset{0u};
std::atomic<std::uint64_t> sGpuCompactionVertSpansCopied{0u};
std::atomic<std::uint64_t> sGpuCompactionIdxSpansCopied{0u};
std::atomic<std::uint64_t> sGpuCompactionBytesReclaimed{0u};

bool readColdEvictEnvCached() noexcept
{
    static const bool sEnabledFromEnv = []() noexcept -> bool {
#if defined(_MSC_VER)
        char* envBuf = nullptr;
        std::size_t envLen = 0u;
        if (_dupenv_s(&envBuf, &envLen, "FIREDODO_D3D12_COLD_CPU_VBO_EVICT") == 0 && envBuf != nullptr)
        {
            const bool parsed = parseColdEvictEnvValue(envBuf);
            std::free(envBuf);
            return parsed;
        }
        if (envBuf != nullptr)
        {
            std::free(envBuf);
        }
        return true;
#else
        return parseColdEvictEnvValue(std::getenv("FIREDODO_D3D12_COLD_CPU_VBO_EVICT"));
#endif
    }();
    return sEnabledFromEnv;
}

bool equalsIgnoreCaseAscii(const char* a, const char* b) noexcept
{
    if (!a || !b)
    {
        return false;
    }
    while (*a && *b)
    {
        const unsigned char ca = static_cast<unsigned char>(*a++);
        const unsigned char cb = static_cast<unsigned char>(*b++);
        if (std::tolower(ca) != std::tolower(cb))
        {
            return false;
        }
    }
    return *a == '\0' && *b == '\0';
}
} // namespace

std::uint64_t computeCompactArenaCapacityBytes(
    std::uint64_t requiredBytes,
    std::uint64_t minFloorBytes) noexcept
{
    if (requiredBytes == 0u)
    {
        return 0u;
    }
    constexpr std::uint64_t k16MB = 16ull * 1024ull * 1024ull;
    constexpr std::uint64_t k48MB = 48ull * 1024ull * 1024ull;
    constexpr std::uint64_t k64KB = 64ull * 1024ull;
    // R116 (Punkt 7): Keep live geometry + compact bounded headroom (12.5% clamped to [16, 48] MiB
    // for 16 MiB-aligned arenas, or 1.25x for small test floors) instead of 1.5x over-allocation.
    if (minFloorBytes >= k16MB)
    {
        const std::uint64_t headroom = std::clamp<std::uint64_t>(requiredBytes >> 3u, k16MB, k48MB);
        const std::uint64_t withHeadroom = requiredBytes + headroom;
        const std::uint64_t floored = std::max<std::uint64_t>(withHeadroom, minFloorBytes);
        return (floored + (k16MB - 1ull)) & ~(k16MB - 1ull);
    }
    const std::uint64_t withHeadroom = requiredBytes + (requiredBytes >> 2u);
    const std::uint64_t floored = std::max<std::uint64_t>(withHeadroom, k64KB);
    return (floored + (k64KB - 1ull)) & ~(k64KB - 1ull);
}

std::uint64_t clampCompactArenaCapacityBytes(
    std::uint64_t capacityBytes,
    std::uint64_t maxBytes,
    std::uint64_t requiredBytes) noexcept
{
    constexpr std::uint64_t k64KB = 64ull * 1024ull;
    const std::uint64_t maxRounded = (maxBytes + (k64KB - 1ull)) & ~(k64KB - 1ull);
    const std::uint64_t requiredRounded = (requiredBytes + (k64KB - 1ull)) & ~(k64KB - 1ull);
    return std::max<std::uint64_t>(std::min<std::uint64_t>(capacityBytes, maxRounded), requiredRounded);
}

bool parseColdEvictEnvValue(const char* rawValue) noexcept
{
    if (!rawValue || rawValue[0] == '\0')
    {
        return true;
    }
    while (*rawValue && std::isspace(static_cast<unsigned char>(*rawValue)))
    {
        ++rawValue;
    }
    if (*rawValue == '\0')
    {
        return true;
    }
    if (equalsIgnoreCaseAscii(rawValue, "0") ||
        equalsIgnoreCaseAscii(rawValue, "false") ||
        equalsIgnoreCaseAscii(rawValue, "off") ||
        equalsIgnoreCaseAscii(rawValue, "no"))
    {
        return false;
    }
    return true;
}

bool isColdCpuVboEvictionEnabled() noexcept
{
    const int ov = sKillswitchTestOverride.load(std::memory_order_acquire);
    if (ov == 0)
    {
        return false;
    }
    if (ov == 1)
    {
        return true;
    }
    return readColdEvictEnvCached();
}

void setColdCpuVboEvictionOverrideForTest(int overrideMode) noexcept
{
    sKillswitchTestOverride.store(overrideMode, std::memory_order_release);
}

std::uint32_t computeUniqueCoveredVerts(
    const VertexRange* ranges,
    std::size_t rangeCount,
    std::uint32_t vboNumVerts) noexcept
{
    if (!ranges || rangeCount == 0u || vboNumVerts == 0u)
    {
        return 0u;
    }
    try
    {
        std::vector<VertexRange> valid;
        valid.reserve(rangeCount);
        const std::uint32_t maxVertex = vboNumVerts - 1u;
        for (std::size_t i = 0u; i < rangeCount; ++i)
        {
            const std::uint32_t s = ranges[i].start;
            const std::uint32_t e = ranges[i].end;
            if (s > maxVertex || e < s)
            {
                continue;
            }
            valid.push_back(VertexRange{s, std::min<std::uint32_t>(e, maxVertex)});
        }
        if (valid.empty())
        {
            return 0u;
        }
        std::sort(valid.begin(), valid.end(), [](const VertexRange& a, const VertexRange& b) noexcept {
            if (a.start != b.start)
            {
                return a.start < b.start;
            }
            return a.end < b.end;
        });

        std::uint64_t totalCovered = 0u;
        std::uint32_t curStart = valid[0].start;
        std::uint32_t curEnd = valid[0].end;
        for (std::size_t i = 1u; i < valid.size(); ++i)
        {
            if (valid[i].start <= curEnd || (curEnd < maxVertex && valid[i].start == curEnd + 1u))
            {
                curEnd = std::max<std::uint32_t>(curEnd, valid[i].end);
            }
            else
            {
                totalCovered += static_cast<std::uint64_t>(curEnd - curStart) + 1ull;
                curStart = valid[i].start;
                curEnd = valid[i].end;
            }
        }
        totalCovered += static_cast<std::uint64_t>(curEnd - curStart) + 1ull;
        return static_cast<std::uint32_t>(std::min<std::uint64_t>(totalCovered, vboNumVerts));
    }
    catch (...)
    {
        return 0u;
    }
}

EvictionRejectReason evaluateVboEvictionEligibility(
    const VboEvictionCandidateInfo& info,
    bool killswitchEnabled) noexcept
{
    if (!killswitchEnabled)
    {
        return EvictionRejectReason::KillswitchDisabled;
    }
    if (!info.hasValidVbo)
    {
        return EvictionRejectReason::NullVbo;
    }
    if (info.alreadyColdEvicted)
    {
        return EvictionRejectReason::AlreadyEvicted;
    }
    if (info.pinnedReasonMask != kPinNone)
    {
        return EvictionRejectReason::Pinned;
    }
    if (info.hasPendingMap)
    {
        return EvictionRejectReason::HasPendingMap;
    }
    if (info.vboNumVerts == 0u)
    {
        return EvictionRejectReason::ZeroGeometry;
    }
    if (info.isDynamicOrActive)
    {
        return EvictionRejectReason::DynamicOrActive;
    }
    if (info.isRigged)
    {
        return EvictionRejectReason::Rigged;
    }
    if (info.isUiPass)
    {
        return EvictionRejectReason::UiPass;
    }
    if (info.isSpatialBridge)
    {
        return EvictionRejectReason::SpatialBridge;
    }
    if (info.isSelected)
    {
        return EvictionRejectReason::Selected;
    }
    if (info.isWaterExclusion)
    {
        return EvictionRejectReason::WaterExclusion;
    }
    if (info.hasTextureMatrix)
    {
        return EvictionRejectReason::TextureMatrix;
    }
    if (info.hasHiddenVerts)
    {
        return EvictionRejectReason::HiddenVerts;
    }
    if (!info.isVolumePartition)
    {
        return EvictionRejectReason::NonVolumePartition;
    }
    if (!info.hasOwningSpatialGroup)
    {
        return EvictionRejectReason::MissingOwnerGroup;
    }
    if (!info.allSlicesInCurrentArenaGen)
    {
        return EvictionRejectReason::NotResidentInCurrentArena;
    }
    if (!info.allSlicesReleasedLocalVerts)
    {
        return EvictionRejectReason::LocalVertsNotReleased;
    }
    if (info.coveredResidentVerts != info.vboNumVerts)
    {
        return EvictionRejectReason::PartialSliceCoverage;
    }
    if (info.residentSinceFrame == 0u ||
        info.currentFrame < info.residentSinceFrame ||
        (info.currentFrame - info.residentSinceFrame) < info.minColdFrames)
    {
        return EvictionRejectReason::TooWarmMinColdFrames;
    }
    return EvictionRejectReason::Eligible;
}

struct StaticVboEvictionCoordinator::Impl
{
    mutable std::mutex mutex;
    std::unordered_map<const LLVertexBuffer*, TrackedStaticVboRecord> vboToRecord;
    std::unordered_map<std::uint64_t, const LLVertexBuffer*> vboSerialToVbo;
    std::unordered_map<const LLSpatialGroup*, std::vector<const LLVertexBuffer*>> groupToVbos;
    std::size_t coldEvictedCount = 0u;
    SpatialGroupRebuildFn rebuildFn = nullptr;
    PinVboFn pinFn = nullptr;

    void unlinkFromGroupLocked(const LLSpatialGroup* group, const LLVertexBuffer* vb) noexcept
    {
        if (!group || !vb)
        {
            return;
        }
        auto itG = groupToVbos.find(group);
        if (itG == groupToVbos.end())
        {
            return;
        }
        auto& vec = itG->second;
        vec.erase(std::remove(vec.begin(), vec.end(), vb), vec.end());
        if (vec.empty())
        {
            groupToVbos.erase(itG);
        }
    }
};

StaticVboEvictionCoordinator::StaticVboEvictionCoordinator() noexcept
    : mImpl(new (std::nothrow) Impl())
{
}

StaticVboEvictionCoordinator::~StaticVboEvictionCoordinator() noexcept
{
    delete mImpl;
    mImpl = nullptr;
}

void StaticVboEvictionCoordinator::setCallbacks(SpatialGroupRebuildFn rebuildFn, PinVboFn pinFn) noexcept
{
    if (!mImpl)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    mImpl->rebuildFn = rebuildFn;
    mImpl->pinFn = pinFn;
}

bool StaticVboEvictionCoordinator::registerStaticVolumeVbo(
    const LLVertexBuffer* vb,
    LLSpatialGroup* ownerGroup,
    std::uint64_t vboSerial,
    std::uint32_t vboEpoch,
    std::uint64_t arenaGeneration,
    std::uint32_t vboNumVerts,
    const VertexRange* residentRanges,
    std::size_t residentRangeCount,
    std::uint64_t frameIndex) noexcept
{
    if (!mImpl || !vb || !ownerGroup || vboNumVerts == 0u || arenaGeneration == 0u)
    {
        return false;
    }
    const std::uint32_t covered = computeUniqueCoveredVerts(residentRanges, residentRangeCount, vboNumVerts);
    const bool fullCover = (covered == vboNumVerts);
    try
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        auto it = mImpl->vboToRecord.find(vb);
        if (it != mImpl->vboToRecord.end())
        {
            if (it->second.ownerGroup != ownerGroup)
            {
                mImpl->unlinkFromGroupLocked(it->second.ownerGroup, vb);
                auto& newVec = mImpl->groupToVbos[ownerGroup];
                if (std::find(newVec.begin(), newVec.end(), vb) == newVec.end())
                {
                    newVec.push_back(vb);
                }
                it->second.ownerGroup = ownerGroup;
            }
            const bool identityChanged =
                (it->second.vboSerial != vboSerial) || (it->second.vboEpoch != vboEpoch);
            if (identityChanged && it->second.coldEvicted)
            {
                it->second.coldEvicted = false;
                if (mImpl->coldEvictedCount > 0u)
                {
                    --mImpl->coldEvictedCount;
                }
            }
            if (it->second.vboSerial != vboSerial && it->second.vboSerial != 0u)
            {
                auto itOldSer = mImpl->vboSerialToVbo.find(it->second.vboSerial);
                if (itOldSer != mImpl->vboSerialToVbo.end() && itOldSer->second == vb)
                {
                    mImpl->vboSerialToVbo.erase(itOldSer);
                }
            }
            it->second.vboSerial = vboSerial;
            if (vboSerial != 0u)
            {
                mImpl->vboSerialToVbo[vboSerial] = vb;
            }
            it->second.vboEpoch = vboEpoch;
            it->second.arenaGeneration = arenaGeneration;
            it->second.vboNumVerts = vboNumVerts;
            it->second.coveredVerts = covered;
            it->second.fullCoverage = fullCover;
            if (identityChanged || it->second.registeredFrame == 0u)
            {
                it->second.registeredFrame = (frameIndex == 0u) ? 1u : frameIndex;
            }
        }
        else
        {
            TrackedStaticVboRecord rec{};
            rec.ownerGroup = ownerGroup;
            rec.vboSerial = vboSerial;
            rec.vboEpoch = vboEpoch;
            rec.arenaGeneration = arenaGeneration;
            rec.vboNumVerts = vboNumVerts;
            rec.coveredVerts = covered;
            rec.registeredFrame = (frameIndex == 0u) ? 1u : frameIndex;
            rec.fullCoverage = fullCover;
            rec.coldEvicted = false;
            mImpl->vboToRecord.emplace(vb, rec);
            if (vboSerial != 0u)
            {
                mImpl->vboSerialToVbo[vboSerial] = vb;
            }
            auto& vec = mImpl->groupToVbos[ownerGroup];
            if (std::find(vec.begin(), vec.end(), vb) == vec.end())
            {
                vec.push_back(vb);
            }
        }
        return fullCover;
    }
    catch (...)
    {
        return false;
    }
}

bool StaticVboEvictionCoordinator::isRegisteredFullCoverageStaticVbo(
    const LLVertexBuffer* vb,
    std::uint64_t expectedArenaGeneration) const noexcept
{
    if (!mImpl || !vb || expectedArenaGeneration == 0u)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    const auto it = mImpl->vboToRecord.find(vb);
    if (it == mImpl->vboToRecord.end())
    {
        return false;
    }
    return it->second.ownerGroup != nullptr &&
           it->second.fullCoverage &&
           it->second.arenaGeneration == expectedArenaGeneration;
}

bool StaticVboEvictionCoordinator::queryTrackedVbo(
    const LLVertexBuffer* vb,
    TrackedStaticVboRecord& outRecord) const noexcept
{
    outRecord = TrackedStaticVboRecord{};
    if (!mImpl || !vb)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    const auto it = mImpl->vboToRecord.find(vb);
    if (it == mImpl->vboToRecord.end())
    {
        return false;
    }
    outRecord = it->second;
    return true;
}

void StaticVboEvictionCoordinator::noteVboColdEvicted(const LLVertexBuffer* vb) noexcept
{
    if (!mImpl || !vb)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    auto it = mImpl->vboToRecord.find(vb);
    if (it != mImpl->vboToRecord.end() && !it->second.coldEvicted)
    {
        it->second.coldEvicted = true;
        ++mImpl->coldEvictedCount;
    }
}

void StaticVboEvictionCoordinator::noteVboRebuiltOrUnEvicted(const LLVertexBuffer* vb) noexcept
{
    if (!mImpl || !vb)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    auto it = mImpl->vboToRecord.find(vb);
    if (it != mImpl->vboToRecord.end() && it->second.coldEvicted)
    {
        it->second.coldEvicted = false;
        if (mImpl->coldEvictedCount > 0u)
        {
            --mImpl->coldEvictedCount;
        }
    }
}

std::size_t StaticVboEvictionCoordinator::noteArenaGenerationCompacted(
    std::uint64_t oldGeneration,
    std::uint64_t newGeneration) noexcept
{
    if (!mImpl || oldGeneration == 0u || newGeneration == 0u)
    {
        return 0u;
    }
    std::size_t updated = 0u;
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    for (auto& kv : mImpl->vboToRecord)
    {
        if (kv.second.arenaGeneration == oldGeneration)
        {
            kv.second.arenaGeneration = newGeneration;
            ++updated;
        }
    }
    return updated;
}

void StaticVboEvictionCoordinator::unregisterVbo(const LLVertexBuffer* vb) noexcept
{
    if (!mImpl || !vb)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    auto it = mImpl->vboToRecord.find(vb);
    if (it == mImpl->vboToRecord.end())
    {
        return;
    }
    if (it->second.coldEvicted && mImpl->coldEvictedCount > 0u)
    {
        --mImpl->coldEvictedCount;
    }
    if (it->second.vboSerial != 0u)
    {
        auto itSer = mImpl->vboSerialToVbo.find(it->second.vboSerial);
        if (itSer != mImpl->vboSerialToVbo.end() && itSer->second == vb)
        {
            mImpl->vboSerialToVbo.erase(itSer);
        }
    }
    const LLSpatialGroup* owner = it->second.ownerGroup;
    mImpl->vboToRecord.erase(it);
    mImpl->unlinkFromGroupLocked(owner, vb);
}

void StaticVboEvictionCoordinator::unregisterSpatialGroup(const LLSpatialGroup* group) noexcept
{
    if (!mImpl || !group)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    auto itG = mImpl->groupToVbos.find(group);
    if (itG == mImpl->groupToVbos.end())
    {
        return;
    }
    for (const LLVertexBuffer* vb : itG->second)
    {
        auto itV = mImpl->vboToRecord.find(vb);
        if (itV != mImpl->vboToRecord.end())
        {
            if (itV->second.coldEvicted && mImpl->coldEvictedCount > 0u)
            {
                --mImpl->coldEvictedCount;
            }
            if (itV->second.vboSerial != 0u)
            {
                auto itSer = mImpl->vboSerialToVbo.find(itV->second.vboSerial);
                if (itSer != mImpl->vboSerialToVbo.end() && itSer->second == vb)
                {
                    mImpl->vboSerialToVbo.erase(itSer);
                }
            }
            mImpl->vboToRecord.erase(itV);
        }
    }
    mImpl->groupToVbos.erase(itG);
}

LLSpatialGroup* StaticVboEvictionCoordinator::lookupOwnerGroup(const LLVertexBuffer* vb) const noexcept
{
    if (!mImpl || !vb)
    {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    const auto it = mImpl->vboToRecord.find(vb);
    return (it != mImpl->vboToRecord.end()) ? it->second.ownerGroup : nullptr;
}

bool StaticVboEvictionCoordinator::requestCanonicalRebuildForVbo(
    const LLVertexBuffer* vb,
    bool isDeviceLoss) noexcept
{
    if (!mImpl || !vb)
    {
        return false;
    }
    LLSpatialGroup* targetGroup = nullptr;
    SpatialGroupRebuildFn rebuildFn = nullptr;
    PinVboFn pinFn = nullptr;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        rebuildFn = mImpl->rebuildFn;
        pinFn = mImpl->pinFn;
        auto it = mImpl->vboToRecord.find(vb);
        if (it != mImpl->vboToRecord.end())
        {
            targetGroup = it->second.ownerGroup;
            it->second.fullCoverage = false;
            it->second.arenaGeneration = 0u;
            if (it->second.coldEvicted)
            {
                it->second.coldEvicted = false;
                if (mImpl->coldEvictedCount > 0u)
                {
                    --mImpl->coldEvictedCount;
                }
            }
        }
    }
    if (pinFn)
    {
        pinFn(vb, isDeviceLoss ? kPinDeviceLoss : kPinMissRebuild);
    }
    if (!targetGroup || !rebuildFn)
    {
        sCanonicalRebuildUnmatchedTotal.fetch_add(1u, std::memory_order_relaxed);
        return false;
    }
    sCanonicalRebuildRequestsTotal.fetch_add(1u, std::memory_order_relaxed);
    if (isDeviceLoss)
    {
        sCanonicalRebuildDeviceLossTotal.fetch_add(1u, std::memory_order_relaxed);
    }
    else
    {
        sCanonicalRebuildSliceMissTotal.fetch_add(1u, std::memory_order_relaxed);
    }
    rebuildFn(targetGroup, vb);
    return true;
}

bool StaticVboEvictionCoordinator::requestCanonicalRebuildForVboSerialIfColdEvicted(
    std::uint64_t vboSerial) noexcept
{
    if (!mImpl || vboSerial == 0u)
    {
        return false;
    }
    const LLVertexBuffer* targetVb = nullptr;
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        const auto itSer = mImpl->vboSerialToVbo.find(vboSerial);
        if (itSer != mImpl->vboSerialToVbo.end())
        {
            const auto itRec = mImpl->vboToRecord.find(itSer->second);
            if (itRec != mImpl->vboToRecord.end() &&
                itRec->second.vboSerial == vboSerial &&
                itRec->second.coldEvicted)
            {
                targetVb = itSer->second;
            }
        }
    }
    return targetVb ? requestCanonicalRebuildForVbo(targetVb, false) : false;
}

std::size_t StaticVboEvictionCoordinator::requestCanonicalRebuildAllColdEvictedForDeviceLoss() noexcept
{
    if (!mImpl)
    {
        return 0u;
    }
    std::vector<const LLVertexBuffer*> evictedVbos;
    std::vector<LLSpatialGroup*> uniqueGroups;
    SpatialGroupRebuildFn rebuildFn = nullptr;
    PinVboFn pinFn = nullptr;
    try
    {
        std::lock_guard<std::mutex> lock(mImpl->mutex);
        rebuildFn = mImpl->rebuildFn;
        pinFn = mImpl->pinFn;
        if (mImpl->vboToRecord.empty())
        {
            return 0u;
        }
        std::unordered_set<LLSpatialGroup*> seenGroups;
        evictedVbos.reserve(mImpl->coldEvictedCount);
        uniqueGroups.reserve(mImpl->coldEvictedCount);
        for (auto& kv : mImpl->vboToRecord)
        {
            kv.second.fullCoverage = false;
            kv.second.arenaGeneration = 0u;
            if (kv.second.coldEvicted)
            {
                evictedVbos.push_back(kv.first);
                if (kv.second.ownerGroup != nullptr && seenGroups.insert(kv.second.ownerGroup).second)
                {
                    uniqueGroups.push_back(kv.second.ownerGroup);
                }
                kv.second.coldEvicted = false;
            }
        }
        mImpl->coldEvictedCount = 0u;
    }
    catch (...)
    {
        return 0u;
    }

    if (pinFn)
    {
        for (const LLVertexBuffer* vb : evictedVbos)
        {
            pinFn(vb, kPinDeviceLoss);
        }
    }
    if (!rebuildFn)
    {
        if (!evictedVbos.empty())
        {
            sCanonicalRebuildUnmatchedTotal.fetch_add(evictedVbos.size(), std::memory_order_relaxed);
        }
        return 0u;
    }
    for (LLSpatialGroup* group : uniqueGroups)
    {
        sCanonicalRebuildRequestsTotal.fetch_add(1u, std::memory_order_relaxed);
        sCanonicalRebuildDeviceLossTotal.fetch_add(1u, std::memory_order_relaxed);
        rebuildFn(group, nullptr);
    }
    return uniqueGroups.size();
}

std::size_t StaticVboEvictionCoordinator::trackedVboCount() const noexcept
{
    if (!mImpl)
    {
        return 0u;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    return mImpl->vboToRecord.size();
}

std::size_t StaticVboEvictionCoordinator::trackedColdEvictedCount() const noexcept
{
    if (!mImpl)
    {
        return 0u;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    return mImpl->coldEvictedCount;
}

void StaticVboEvictionCoordinator::resetForTest() noexcept
{
    if (!mImpl)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(mImpl->mutex);
    mImpl->vboToRecord.clear();
    mImpl->vboSerialToVbo.clear();
    mImpl->groupToVbos.clear();
    mImpl->coldEvictedCount = 0u;
    mImpl->rebuildFn = nullptr;
    mImpl->pinFn = nullptr;
}

StaticVboEvictionCoordinator& globalCoordinator() noexcept
{
    static auto* const sCoord = new StaticVboEvictionCoordinator();
    return *sCoord;
}

void noteColdZeroFillRehydration() noexcept
{
    sColdZeroFillRehydrations.fetch_add(1u, std::memory_order_relaxed);
}

std::uint64_t coldZeroFillRehydrations() noexcept
{
    return sColdZeroFillRehydrations.load(std::memory_order_relaxed);
}

void noteGpuCompactionStats(
    bool succeeded,
    std::size_t vertSpansCopied,
    std::size_t idxSpansCopied,
    std::uint64_t bytesReclaimed) noexcept
{
    sGpuCompactionsAttempted.fetch_add(1u, std::memory_order_relaxed);
    if (succeeded)
    {
        sGpuCompactionsSucceeded.fetch_add(1u, std::memory_order_relaxed);
        sGpuCompactionVertSpansCopied.fetch_add(static_cast<std::uint64_t>(vertSpansCopied), std::memory_order_relaxed);
        sGpuCompactionIdxSpansCopied.fetch_add(static_cast<std::uint64_t>(idxSpansCopied), std::memory_order_relaxed);
        sGpuCompactionBytesReclaimed.fetch_add(bytesReclaimed, std::memory_order_relaxed);
    }
    else
    {
        sGpuCompactionsFallbackReset.fetch_add(1u, std::memory_order_relaxed);
    }
}

StaticVboEvictionTelemetry queryTelemetry() noexcept
{
    StaticVboEvictionTelemetry t{};
    t.coldZeroFillRehydrations = sColdZeroFillRehydrations.load(std::memory_order_relaxed);
    t.canonicalRebuildRequestsTotal = sCanonicalRebuildRequestsTotal.load(std::memory_order_relaxed);
    t.canonicalRebuildDeviceLossTotal = sCanonicalRebuildDeviceLossTotal.load(std::memory_order_relaxed);
    t.canonicalRebuildSliceMissTotal = sCanonicalRebuildSliceMissTotal.load(std::memory_order_relaxed);
    t.canonicalRebuildUnmatchedTotal = sCanonicalRebuildUnmatchedTotal.load(std::memory_order_relaxed);
    t.gpuCompactionsAttempted = sGpuCompactionsAttempted.load(std::memory_order_relaxed);
    t.gpuCompactionsSucceeded = sGpuCompactionsSucceeded.load(std::memory_order_relaxed);
    t.gpuCompactionsFallbackReset = sGpuCompactionsFallbackReset.load(std::memory_order_relaxed);
    t.gpuCompactionVertSpansCopied = sGpuCompactionVertSpansCopied.load(std::memory_order_relaxed);
    t.gpuCompactionIdxSpansCopied = sGpuCompactionIdxSpansCopied.load(std::memory_order_relaxed);
    t.gpuCompactionBytesReclaimed = sGpuCompactionBytesReclaimed.load(std::memory_order_relaxed);
    const auto& coord = globalCoordinator();
    t.trackedVboOwnerCount = static_cast<std::uint64_t>(coord.trackedVboCount());
    t.trackedColdEvictedCount = static_cast<std::uint64_t>(coord.trackedColdEvictedCount());
    return t;
}

void resetTelemetryForTest() noexcept
{
    sColdZeroFillRehydrations.store(0u, std::memory_order_relaxed);
    sCanonicalRebuildRequestsTotal.store(0u, std::memory_order_relaxed);
    sCanonicalRebuildDeviceLossTotal.store(0u, std::memory_order_relaxed);
    sCanonicalRebuildSliceMissTotal.store(0u, std::memory_order_relaxed);
    sCanonicalRebuildUnmatchedTotal.store(0u, std::memory_order_relaxed);
    sGpuCompactionsAttempted.store(0u, std::memory_order_relaxed);
    sGpuCompactionsSucceeded.store(0u, std::memory_order_relaxed);
    sGpuCompactionsFallbackReset.store(0u, std::memory_order_relaxed);
    sGpuCompactionVertSpansCopied.store(0u, std::memory_order_relaxed);
    sGpuCompactionIdxSpansCopied.store(0u, std::memory_order_relaxed);
    sGpuCompactionBytesReclaimed.store(0u, std::memory_order_relaxed);
}

StaticArenaCompactPlan buildStaticArenaCompactPlan(
    const StaticArenaLiveSliceInput* liveSlices,
    std::size_t liveSliceCount,
    std::uint32_t oldUploadedVerts,
    std::uint32_t oldUploadedIndices,
    std::uint32_t vertexStrideBytes,
    std::uint32_t indexStrideBytes,
    std::uint32_t maxArenaVerts,
    std::uint32_t maxArenaIndices) noexcept
{
    StaticArenaCompactPlan plan{};
    if (vertexStrideBytes == 0u || indexStrideBytes == 0u)
    {
        return plan;
    }
    if (liveSliceCount == 0u)
    {
        plan.valid = true;
        return plan;
    }
    if (!liveSlices)
    {
        return plan;
    }
    try
    {
        std::uint64_t totalVerts64 = 0u;
        std::uint64_t totalIdx64 = 0u;
        for (std::size_t i = 0u; i < liveSliceCount; ++i)
        {
            const auto& sl = liveSlices[i];
            if (sl.vertCount == 0u || sl.idxCount == 0u)
            {
                return StaticArenaCompactPlan{};
            }
            const std::uint64_t vEnd = static_cast<std::uint64_t>(sl.oldBaseVert) + static_cast<std::uint64_t>(sl.vertCount);
            const std::uint64_t iEnd = static_cast<std::uint64_t>(sl.oldFirstIdx) + static_cast<std::uint64_t>(sl.idxCount);
            if (vEnd > static_cast<std::uint64_t>(oldUploadedVerts) ||
                iEnd > static_cast<std::uint64_t>(oldUploadedIndices))
            {
                return StaticArenaCompactPlan{};
            }
            totalVerts64 += static_cast<std::uint64_t>(sl.vertCount);
            totalIdx64 += static_cast<std::uint64_t>(sl.idxCount);
        }
        constexpr std::uint64_t kMaxSignedInt32 = static_cast<std::uint64_t>((std::numeric_limits<std::int32_t>::max)());
        if (totalVerts64 > static_cast<std::uint64_t>(maxArenaVerts) ||
            totalVerts64 > kMaxSignedInt32 ||
            totalIdx64 > static_cast<std::uint64_t>(maxArenaIndices) ||
            totalIdx64 > 0xFFFFFFFFull)
        {
            return StaticArenaCompactPlan{};
        }

        const std::uint64_t reqVbBytes = totalVerts64 * static_cast<std::uint64_t>(vertexStrideBytes);
        const std::uint64_t reqIbBytes = totalIdx64 * static_cast<std::uint64_t>(indexStrideBytes);
        constexpr std::uint64_t kMinVbFloor = 48ull * 1024ull * 1024ull;
        constexpr std::uint64_t kMinIbFloor = 16ull * 1024ull * 1024ull;
        // For tiny arenas in tests or sparse scenes, avoid forcing a 48 MiB allocation if the old arena was smaller.
        const std::uint64_t oldReqVbBytes = static_cast<std::uint64_t>(oldUploadedVerts) * static_cast<std::uint64_t>(vertexStrideBytes);
        const std::uint64_t oldReqIbBytes = static_cast<std::uint64_t>(oldUploadedIndices) * static_cast<std::uint64_t>(indexStrideBytes);
        const std::uint64_t vbFloor = (oldReqVbBytes >= kMinVbFloor) ? kMinVbFloor : 0u;
        const std::uint64_t ibFloor = (oldReqIbBytes >= kMinIbFloor) ? kMinIbFloor : 0u;
        // Round 38: no larger than the arena can ever fill.
        const std::uint64_t newVbCap64 = clampCompactArenaCapacityBytes(
            computeCompactArenaCapacityBytes(reqVbBytes, vbFloor),
            static_cast<std::uint64_t>(maxArenaVerts) * static_cast<std::uint64_t>(vertexStrideBytes),
            reqVbBytes);
        const std::uint64_t newIbCap64 = clampCompactArenaCapacityBytes(
            computeCompactArenaCapacityBytes(reqIbBytes, ibFloor),
            static_cast<std::uint64_t>(maxArenaIndices) * static_cast<std::uint64_t>(indexStrideBytes),
            reqIbBytes);
        if (newVbCap64 > 0x7FFFFFFFull || newIbCap64 > 0x7FFFFFFFull ||
            reqVbBytes > newVbCap64 || reqIbBytes > newIbCap64)
        {
            return StaticArenaCompactPlan{};
        }

        std::vector<std::size_t> vertOrder(liveSliceCount);
        std::vector<std::size_t> idxOrder(liveSliceCount);
        for (std::size_t i = 0u; i < liveSliceCount; ++i)
        {
            vertOrder[i] = i;
            idxOrder[i] = i;
        }
        std::sort(vertOrder.begin(), vertOrder.end(), [liveSlices](std::size_t a, std::size_t b) noexcept {
            if (liveSlices[a].oldBaseVert != liveSlices[b].oldBaseVert)
            {
                return liveSlices[a].oldBaseVert < liveSlices[b].oldBaseVert;
            }
            return liveSlices[a].sliceKey < liveSlices[b].sliceKey;
        });
        std::sort(idxOrder.begin(), idxOrder.end(), [liveSlices](std::size_t a, std::size_t b) noexcept {
            if (liveSlices[a].oldFirstIdx != liveSlices[b].oldFirstIdx)
            {
                return liveSlices[a].oldFirstIdx < liveSlices[b].oldFirstIdx;
            }
            return liveSlices[a].sliceKey < liveSlices[b].sliceKey;
        });

        plan.sliceRemaps.resize(liveSliceCount);
        for (std::size_t i = 0u; i < liveSliceCount; ++i)
        {
            plan.sliceRemaps[i].sliceKey = liveSlices[i].sliceKey;
        }

        plan.vertCopies.reserve(liveSliceCount);
        std::uint32_t nextDstVert = 0u;
        for (const std::size_t idx : vertOrder)
        {
            const auto& sl = liveSlices[idx];
            plan.sliceRemaps[idx].newBaseVert = nextDstVert;
            if (!plan.vertCopies.empty())
            {
                auto& prev = plan.vertCopies.back();
                if (prev.srcElementOffset + prev.elementCount == sl.oldBaseVert &&
                    prev.dstElementOffset + prev.elementCount == nextDstVert)
                {
                    prev.elementCount += sl.vertCount;
                    nextDstVert += sl.vertCount;
                    continue;
                }
            }
            plan.vertCopies.push_back(StaticArenaGpuCopyRegion{sl.oldBaseVert, nextDstVert, sl.vertCount});
            nextDstVert += sl.vertCount;
        }

        plan.idxCopies.reserve(liveSliceCount);
        std::uint32_t nextDstIdx = 0u;
        for (const std::size_t idx : idxOrder)
        {
            const auto& sl = liveSlices[idx];
            plan.sliceRemaps[idx].newFirstIdx = nextDstIdx;
            if (!plan.idxCopies.empty())
            {
                auto& prev = plan.idxCopies.back();
                if (prev.srcElementOffset + prev.elementCount == sl.oldFirstIdx &&
                    prev.dstElementOffset + prev.elementCount == nextDstIdx)
                {
                    prev.elementCount += sl.idxCount;
                    nextDstIdx += sl.idxCount;
                    continue;
                }
            }
            plan.idxCopies.push_back(StaticArenaGpuCopyRegion{sl.oldFirstIdx, nextDstIdx, sl.idxCount});
            nextDstIdx += sl.idxCount;
        }

        plan.compactedVerts = nextDstVert;
        plan.compactedIndices = nextDstIdx;
        plan.newVbCapBytes = static_cast<std::uint32_t>(newVbCap64);
        plan.newIbCapBytes = static_cast<std::uint32_t>(newIbCap64);
        plan.valid = (plan.compactedVerts == static_cast<std::uint32_t>(totalVerts64)) &&
                     (plan.compactedIndices == static_cast<std::uint32_t>(totalIdx64));
        return plan;
    }
    catch (...)
    {
        return StaticArenaCompactPlan{};
    }
}

StaticArenaGpuCompactResult executeStaticArenaGpuCompaction(
    const StaticArenaGpuCompactDeviceContext& ctx,
    const StaticArenaCompactPlan& plan) noexcept
{
    StaticArenaGpuCompactResult res{};
#if defined(_WIN32)
    if (!plan.valid ||
        plan.compactedVerts == 0u ||
        plan.compactedIndices == 0u ||
        plan.newVbCapBytes == 0u ||
        plan.newIbCapBytes == 0u ||
        !ctx.device ||
        !ctx.queue ||
        !ctx.fence ||
        !ctx.ioFenceValue ||
        !ctx.oldVb ||
        !ctx.oldIb ||
        ctx.vertexStrideBytes == 0u ||
        ctx.indexStrideBytes == 0u)
    {
        return res;
    }
    if (ctx.device->GetDeviceRemovedReason() != S_OK ||
        ctx.fence->GetCompletedValue() == UINT64_MAX ||
        *ctx.ioFenceValue >= UINT64_MAX - 2u)
    {
        return res;
    }

    for (const auto& sp : plan.vertCopies)
    {
        const std::uint64_t srcEnd =
            (static_cast<std::uint64_t>(sp.srcElementOffset) + static_cast<std::uint64_t>(sp.elementCount)) *
            static_cast<std::uint64_t>(ctx.vertexStrideBytes);
        const std::uint64_t dstEnd =
            (static_cast<std::uint64_t>(sp.dstElementOffset) + static_cast<std::uint64_t>(sp.elementCount)) *
            static_cast<std::uint64_t>(ctx.vertexStrideBytes);
        if (srcEnd > static_cast<std::uint64_t>(ctx.oldVbCapBytes) ||
            dstEnd > static_cast<std::uint64_t>(plan.newVbCapBytes))
        {
            return res;
        }
    }
    for (const auto& sp : plan.idxCopies)
    {
        const std::uint64_t srcEnd =
            (static_cast<std::uint64_t>(sp.srcElementOffset) + static_cast<std::uint64_t>(sp.elementCount)) *
            static_cast<std::uint64_t>(ctx.indexStrideBytes);
        const std::uint64_t dstEnd =
            (static_cast<std::uint64_t>(sp.dstElementOffset) + static_cast<std::uint64_t>(sp.elementCount)) *
            static_cast<std::uint64_t>(ctx.indexStrideBytes);
        if (srcEnd > static_cast<std::uint64_t>(ctx.oldIbCapBytes) ||
            dstEnd > static_cast<std::uint64_t>(plan.newIbCapBytes))
        {
            return res;
        }
    }

    auto createDefaultBuffer = [](ID3D12Device* dev, std::uint32_t capBytes, ID3D12Resource*& outRes) noexcept -> bool {
        outRes = nullptr;
        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        heapProps.CreationNodeMask = 1u;
        heapProps.VisibleNodeMask = 1u;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = capBytes;
        desc.Height = 1u;
        desc.DepthOrArraySize = 1u;
        desc.MipLevels = 1u;
        desc.Format = DXGI_FORMAT_UNKNOWN;
        desc.SampleDesc.Count = 1u;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (SUCCEEDED(dev->CreateCommittedResource(
                &heapProps,
                D3D12_HEAP_FLAG_NONE,
                &desc,
                D3D12_RESOURCE_STATE_COMMON,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&outRes))) && outRes != nullptr)
        {
            (void)outRes->SetName(L"Firedodo_StaticCompactionArenaBuf");
            return true;
        }
        return false;
    };

    ID3D12Resource* newVb = nullptr;
    ID3D12Resource* newIb = nullptr;
    ID3D12Resource* newPosVb = nullptr;
    ID3D12CommandAllocator* cmdAlloc = nullptr;
    ID3D12GraphicsCommandList* cmdList = nullptr;

    auto releaseAllLocal = [&]() noexcept {
        if (cmdList) { cmdList->Release(); cmdList = nullptr; }
        if (cmdAlloc) { cmdAlloc->Release(); cmdAlloc = nullptr; }
        if (newPosVb) { newPosVb->Release(); newPosVb = nullptr; }
        if (newIb) { newIb->Release(); newIb = nullptr; }
        if (newVb) { newVb->Release(); newVb = nullptr; }
    };

    const std::uint32_t wantPosVbCapBytes = (ctx.oldPosVb && ctx.posVertexStrideBytes > 0u)
        ? static_cast<std::uint32_t>(
              ((static_cast<std::uint64_t>(plan.compactedVerts) * ctx.posVertexStrideBytes) + 65535ull) & ~65535ull)
        : 0u;
    bool compactPosVb = (ctx.oldPosVb != nullptr && wantPosVbCapBytes > 0u && ctx.oldPosVbCapBytes > 0u);
    if (compactPosVb)
    {
        for (const auto& sp : plan.vertCopies)
        {
            const std::uint64_t srcEnd =
                (static_cast<std::uint64_t>(sp.srcElementOffset) + static_cast<std::uint64_t>(sp.elementCount)) *
                static_cast<std::uint64_t>(ctx.posVertexStrideBytes);
            if (srcEnd > static_cast<std::uint64_t>(ctx.oldPosVbCapBytes))
            {
                compactPosVb = false;
                break;
            }
        }
    }

    if (!createDefaultBuffer(ctx.device, plan.newVbCapBytes, newVb) ||
        !createDefaultBuffer(ctx.device, plan.newIbCapBytes, newIb))
    {
        releaseAllLocal();
        return res;
    }
    if (compactPosVb && !createDefaultBuffer(ctx.device, wantPosVbCapBytes, newPosVb))
    {
        compactPosVb = false;
        newPosVb = nullptr;
    }

    if (FAILED(ctx.device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            __uuidof(ID3D12CommandAllocator),
            reinterpret_cast<void**>(&cmdAlloc))) ||
        !cmdAlloc)
    {
        releaseAllLocal();
        return res;
    }

    if (FAILED(ctx.device->CreateCommandList(
            0u,
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            cmdAlloc,
            nullptr,
            __uuidof(ID3D12GraphicsCommandList),
            reinterpret_cast<void**>(&cmdList))) ||
        !cmdList)
    {
        releaseAllLocal();
        return res;
    }

    constexpr D3D12_RESOURCE_STATES kVertexReadState = static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    constexpr D3D12_RESOURCE_STATES kIndexReadState = static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    auto makeBarrier = [](ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = resource;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = before;
        b.Transition.StateAfter = after;
        return b;
    };

    D3D12_RESOURCE_BARRIER preBarriers[6]{};
    UINT preCount = 0u;
    preBarriers[preCount++] = makeBarrier(ctx.oldVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_SOURCE);
    preBarriers[preCount++] = makeBarrier(ctx.oldIb, kIndexReadState, D3D12_RESOURCE_STATE_COPY_SOURCE);
    preBarriers[preCount++] = makeBarrier(newVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
    preBarriers[preCount++] = makeBarrier(newIb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
    if (compactPosVb)
    {
        preBarriers[preCount++] = makeBarrier(ctx.oldPosVb, kVertexReadState, D3D12_RESOURCE_STATE_COPY_SOURCE);
        preBarriers[preCount++] = makeBarrier(newPosVb, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
    }
    cmdList->ResourceBarrier(preCount, preBarriers);

    for (const auto& sp : plan.vertCopies)
    {
        cmdList->CopyBufferRegion(
            newVb,
            static_cast<std::uint64_t>(sp.dstElementOffset) * static_cast<std::uint64_t>(ctx.vertexStrideBytes),
            ctx.oldVb,
            static_cast<std::uint64_t>(sp.srcElementOffset) * static_cast<std::uint64_t>(ctx.vertexStrideBytes),
            static_cast<std::uint64_t>(sp.elementCount) * static_cast<std::uint64_t>(ctx.vertexStrideBytes));
        if (compactPosVb)
        {
            cmdList->CopyBufferRegion(
                newPosVb,
                static_cast<std::uint64_t>(sp.dstElementOffset) * static_cast<std::uint64_t>(ctx.posVertexStrideBytes),
                ctx.oldPosVb,
                static_cast<std::uint64_t>(sp.srcElementOffset) * static_cast<std::uint64_t>(ctx.posVertexStrideBytes),
                static_cast<std::uint64_t>(sp.elementCount) * static_cast<std::uint64_t>(ctx.posVertexStrideBytes));
        }
    }
    for (const auto& sp : plan.idxCopies)
    {
        cmdList->CopyBufferRegion(
            newIb,
            static_cast<std::uint64_t>(sp.dstElementOffset) * static_cast<std::uint64_t>(ctx.indexStrideBytes),
            ctx.oldIb,
            static_cast<std::uint64_t>(sp.srcElementOffset) * static_cast<std::uint64_t>(ctx.indexStrideBytes),
            static_cast<std::uint64_t>(sp.elementCount) * static_cast<std::uint64_t>(ctx.indexStrideBytes));
    }

    if (ctx.copyBackInPlace)
    {
        const std::uint64_t compactedVbBytes =
            static_cast<std::uint64_t>(plan.compactedVerts) * static_cast<std::uint64_t>(ctx.vertexStrideBytes);
        const std::uint64_t compactedIbBytes =
            static_cast<std::uint64_t>(plan.compactedIndices) * static_cast<std::uint64_t>(ctx.indexStrideBytes);
        const std::uint64_t compactedPosBytes =
            static_cast<std::uint64_t>(plan.compactedVerts) * static_cast<std::uint64_t>(ctx.posVertexStrideBytes);
        D3D12_RESOURCE_BARRIER copyBackPre[6]{};
        UINT cbCount = 0u;
        copyBackPre[cbCount++] = makeBarrier(newVb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
        copyBackPre[cbCount++] = makeBarrier(newIb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
        copyBackPre[cbCount++] = makeBarrier(ctx.oldVb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        copyBackPre[cbCount++] = makeBarrier(ctx.oldIb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        if (compactPosVb)
        {
            copyBackPre[cbCount++] = makeBarrier(newPosVb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
            copyBackPre[cbCount++] = makeBarrier(ctx.oldPosVb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        }
        cmdList->ResourceBarrier(cbCount, copyBackPre);
        cmdList->CopyBufferRegion(ctx.oldVb, 0u, newVb, 0u, compactedVbBytes);
        cmdList->CopyBufferRegion(ctx.oldIb, 0u, newIb, 0u, compactedIbBytes);
        if (compactPosVb)
        {
            cmdList->CopyBufferRegion(ctx.oldPosVb, 0u, newPosVb, 0u, compactedPosBytes);
        }
        D3D12_RESOURCE_BARRIER postBarriers[3]{};
        UINT postCount = 0u;
        postBarriers[postCount++] = makeBarrier(ctx.oldVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
        postBarriers[postCount++] = makeBarrier(ctx.oldIb, D3D12_RESOURCE_STATE_COPY_DEST, kIndexReadState);
        if (compactPosVb)
        {
            postBarriers[postCount++] = makeBarrier(ctx.oldPosVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
        }
        cmdList->ResourceBarrier(postCount, postBarriers);
    }
    else
    {
        D3D12_RESOURCE_BARRIER postBarriers[3]{};
        UINT postCount = 0u;
        postBarriers[postCount++] = makeBarrier(newVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
        postBarriers[postCount++] = makeBarrier(newIb, D3D12_RESOURCE_STATE_COPY_DEST, kIndexReadState);
        if (compactPosVb)
        {
            postBarriers[postCount++] = makeBarrier(newPosVb, D3D12_RESOURCE_STATE_COPY_DEST, kVertexReadState);
        }
        cmdList->ResourceBarrier(postCount, postBarriers);
    }

    if (FAILED(cmdList->Close()))
    {
        releaseAllLocal();
        return res;
    }

    ID3D12CommandList* execLists[1] = {cmdList};
    ctx.queue->ExecuteCommandLists(1u, execLists);

    const std::uint64_t sigVal = ++(*ctx.ioFenceValue);
    if (FAILED(ctx.queue->Signal(ctx.fence, sigVal)))
    {
        // GPU work was submitted without a valid fence signal; caller must mark submission unfenced.
        res.submissionUnfenced = true;
        res.newVb = newVb;
        res.newVbCapBytes = plan.newVbCapBytes;
        res.newIb = newIb;
        res.newIbCapBytes = plan.newIbCapBytes;
        res.newPosVb = newPosVb;
        res.newPosVbCapBytes = compactPosVb ? wantPosVbCapBytes : 0u;
        res.retireFenceValue = sigVal;
        res.transientCmdAlloc = cmdAlloc;
        res.transientCmdList = cmdList;
        return res;
    }

    res.succeeded = true;
    res.newVb = newVb;
    res.newVbCapBytes = plan.newVbCapBytes;
    res.newIb = newIb;
    res.newIbCapBytes = plan.newIbCapBytes;
    res.newPosVb = newPosVb;
    res.newPosVbCapBytes = compactPosVb ? wantPosVbCapBytes : 0u;
    res.retireFenceValue = sigVal;
    res.transientCmdAlloc = cmdAlloc;
    res.transientCmdList = cmdList;
    return res;
#else
    (void)ctx;
    (void)plan;
    return res;
#endif
}

} // namespace firedodo_static_vbo_eviction

void firedodoUnregisterSpatialGroupColdVboOwner(const LLSpatialGroup* group) noexcept
{
    firedodo_static_vbo_eviction::globalCoordinator().unregisterSpatialGroup(group);
}

void firedodoUnregisterColdVboDestroyed(const LLVertexBuffer* vb) noexcept
{
    firedodo_static_vbo_eviction::globalCoordinator().unregisterVbo(vb);
}

bool firedodoRequestRebuildForColdEvictedVbo(const LLVertexBuffer* vb) noexcept
{
    return firedodo_static_vbo_eviction::globalCoordinator().requestCanonicalRebuildForVbo(vb, false);
}

bool firedodoIsColdCpuVboEvictionEnabled() noexcept
{
    return firedodo_static_vbo_eviction::isColdCpuVboEvictionEnabled();
}
