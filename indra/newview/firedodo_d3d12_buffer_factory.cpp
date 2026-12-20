// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_buffer_factory.cpp
 * @brief Round 38: DEFAULT-heap arena buffers created ahead of need on a worker thread.
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_buffer_factory_internal.h"
#include "firedodo_d3d12_texture_slab_allocator_internal.h"
#include "firedodo_d3d12_residency_guard_internal.h"
#include "llerror.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

namespace firedodo_d3d12_buffer_factory
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        struct SlotStats
        {
            U32 requests = 0u;  // creations queued for the worker
            U32 made = 0u;      // creations the worker finished
            U32 failed = 0u;    // creations that failed on the worker
            U32 takes = 0u;     // ready buffers handed out
            U32 syncs = 0u;     // buffers created by the thread that needed them
            U32 dropped = 0u;   // ready buffers released unused (replaced, stale or expired)
            U32 reused = 0u;    // Round 39: spares handed to the slot (by request or take)
            double workMsMax = 0.0;
            double workMsSum = 0.0;
            double syncMsMax = 0.0;
            double syncMsSum = 0.0;
            U64 syncBytesMax = 0u;

            bool any() const noexcept
            {
                return (requests | made | failed | takes | syncs | dropped | reused) != 0u;
            }
        };

        // Round 39: an idle arena buffer kept for reuse (offerSpare).
        struct Spare
        {
            ID3D12Resource* res = nullptr;
            U64 bytes = 0u;
            D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
            const ID3D12Device* dev = nullptr; // only compared, never dereferenced
            Clock::time_point since{};
        };

        // Round 39: an object the worker releases, with its size for the log line.
        struct ReleaseItem
        {
            IUnknown* obj = nullptr;
            U64 bytes = 0u;
        };

        // Round 39: spares and worker releases since the last [D3D12BufferFactory] line.
        struct SpareStats
        {
            U32 offered = 0u;  // arena buffers kept as spares
            U32 refused = 0u;  // offers declined: not a DEFAULT-heap buffer, size, another device,
                               // no worker, or spares off
            U32 reused = 0u;   // spares handed to a slot
            U32 expired = 0u;  // spares released after kSpareExpirySeconds
            U32 evicted = 0u;  // spares released to stay within kSpareCapBytes
            U32 released = 0u; // objects the worker released (spares, stale buffers, releaseOnWorker)
            double releaseMsMax = 0.0;
            double releaseMsSum = 0.0;
            U64 releaseBytesMax = 0u;

            bool any() const noexcept
            {
                return (offered | refused | reused | expired | evicted | released) != 0u;
            }
        };

        struct SlotState
        {
            // The queued or running creation. wantDev holds a reference while queued.
            bool queued = false;
            bool creating = false;
            U64 wantBytes = 0u;
            D3D12_RESOURCE_FLAGS wantFlags = D3D12_RESOURCE_FLAG_NONE;
            ID3D12Device* wantDev = nullptr;
            const ID3D12Device* wantDevKey = nullptr;
            U64 wantSerial = 0u;
            // The ready buffer. readyDev is only compared, never dereferenced.
            ID3D12Resource* ready = nullptr;
            U64 readyBytes = 0u;
            D3D12_RESOURCE_FLAGS readyFlags = D3D12_RESOURCE_FLAG_NONE;
            const ID3D12Device* readyDev = nullptr;
            Clock::time_point readySince{};
            // requestSuccessor: the arena's used/cap bytes and when used bytes last rose.
            U64 lastUsedBytes = 0u;
            U64 lastCapBytes = 0u;
            Clock::time_point lastGrowth{};
            // Round 47: post-drop cooldown state to break drop->recreate thrashing on steady 85% arenas.
            Clock::time_point lastDropped{};
            U64 lastDroppedUsedBytes = 0u;
            SlotStats stats;
        };

        struct FactoryState
        {
            std::mutex mutex;
            std::condition_variable cv;
            std::thread worker;
            bool workerRunning = false;
            bool workerFailed = false;
            bool stop = false;
            U64 serial = 0u;
            SlotState slots[kSlotCount];
            // Buffers to release on the worker: a large committed resource can take a while to
            // free while the video memory is at its budget.
            std::vector<ReleaseItem> toRelease;
            // Round 39: idle arena buffers, oldest first.
            std::vector<Spare> spares;
            SpareStats spareStats;
            Clock::time_point lastLog{};
            ID3D12Device* currentDevice = nullptr; // noteDevice, holds a reference
            bool vramPressured = false; // Round 40: tightens total held cap and idle expiry
            bool severeVramPressured = false; // Round 47: caps non-compaction ready + spares to 512 MiB
        };

        FactoryState& factoryState() noexcept
        {
            // Never destroyed: the worker may still wait on it while the process exits.
            static FactoryState* const sState = new FactoryState();
            return *sState;
        }

        bool anyQueuedLocked(const FactoryState& s) noexcept
        {
            for (const SlotState& sl : s.slots)
            {
                if (sl.queued) return true;
            }
            return false;
        }

        void setBufferResidencyPriority(
            ID3D12Device* dev,
            ID3D12Resource* res,
            D3D12_RESIDENCY_PRIORITY prio) noexcept
        {
            if (!dev || !res) return;
            ID3D12Device1* dev1 = nullptr;
            if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
            {
                ID3D12Pageable* objs[1] = {res};
                (void)dev1->SetResidencyPriority(1u, objs, &prio);
                dev1->Release();
            }
        }

        void applySpareParkOrReusePriority(ID3D12Device* dev, ID3D12Resource* res, bool parkingAsSpare) noexcept
        {
            const SpareResidencyMode mode = activeSpareResidencyMode();
            if (mode == SpareResidencyMode::KeepHigh) return;
            if (parkingAsSpare)
            {
                setBufferResidencyPriority(
                    dev,
                    res,
                    mode == SpareResidencyMode::DemoteLow
                        ? D3D12_RESIDENCY_PRIORITY_LOW
                        : D3D12_RESIDENCY_PRIORITY_NORMAL);
            }
            else
            {
                setBufferResidencyPriority(dev, res, D3D12_RESIDENCY_PRIORITY_HIGH);
            }
        }

        const wchar_t* slotWideName(Slot slot) noexcept
        {
            switch (slot)
            {
            case Slot::StaticVertex: return L"Firedodo_BF_staticVb";
            case Slot::StaticIndex: return L"Firedodo_BF_staticIb";
            case Slot::RiggedBindVertex: return L"Firedodo_BF_bindVb";
            case Slot::RiggedIndex: return L"Firedodo_BF_rigIb";
            case Slot::SkinnedCurr: return L"Firedodo_BF_skinCurr";
            case Slot::SkinnedPrev: return L"Firedodo_BF_skinPrev";
            case Slot::RiggedCompactVertex: return L"Firedodo_BF_compactVb";
            case Slot::RiggedCompactIndex: return L"Firedodo_BF_compactIb";
            default: return L"Firedodo_BF_unknown";
            }
        }

        bool createDefaultBufferOnWorker(
            ID3D12Device* dev,
            U64 bytes,
            D3D12_RESOURCE_FLAGS flags,
            ID3D12Resource*& outRes) noexcept
        {
            outRes = nullptr;
            D3D12_HEAP_PROPERTIES heap = {};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = 1u;
            heap.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = bytes;
            desc.Height = 1u;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1u;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = flags;
            // Round 42 + Round 63 (ARCH C1 / Gap G7): avoid redundant zero-fill and guard large
            // speculative background spares (>= 16 MiB) with CREATE_NOT_RESIDENT +
            // EnqueueMakeResident(DENY_OVERBUDGET) so worker pre-allocation never evicts live arenas.
            if (!firedodo_d3d12_residency_guard::createCommittedBufferWithResidencyGuard(
                    dev,
                    heap,
                    desc,
                    D3D12_RESOURCE_STATE_COMMON,
                    /*allowOverbudgetFallback=*/false,
                    &outRes) || !outRes)
            {
                outRes = nullptr;
                return false;
            }
            // Round 46: park idle ready buffers at LOW priority until take() promotes them to HIGH
            // so pre-created/spare buffers never push live rendering arenas into system RAM.
            if (activeSpareResidencyMode() == SpareResidencyMode::KeepHigh)
            {
                setD3D12PageableResidencyPriorityHigh(dev, outRes);
            }
            else
            {
                applySpareParkOrReusePriority(dev, outRes, true);
            }
            return true;
        }

        // Queues obj for release on the worker. false = out of memory, the caller keeps it.
        bool queueReleaseLocked(FactoryState& s, IUnknown* obj, U64 bytes) noexcept
        {
            try
            {
                s.toRelease.push_back({obj, bytes});
                return true;
            }
            catch (...)
            {
                return false;
            }
        }

        // Moves ready buffers older than the active ready expiry to toRelease.
        void expireReadyLocked(FactoryState& s, Clock::time_point now) noexcept
        {
            const double expirySec = s.vramPressured ? kPressuredReadyExpirySeconds : kReadyExpirySeconds;
            for (SlotState& sl : s.slots)
            {
                if (sl.ready &&
                    std::chrono::duration<double>(now - sl.readySince).count() >= expirySec)
                {
                    if (!queueReleaseLocked(s, sl.ready, sl.readyBytes))
                    {
                        continue; // try again at the next wake
                    }
                    sl.ready = nullptr;
                    sl.readyBytes = 0u;
                    sl.readyDev = nullptr;
                    sl.lastDropped = now;
                    sl.lastDroppedUsedBytes = sl.lastUsedBytes;
                    ++sl.stats.dropped;
                }
            }
        }

        U64 readyBytesLocked(const FactoryState& s) noexcept
        {
            U64 total = 0u;
            for (const SlotState& sl : s.slots)
            {
                if (sl.ready) total += sl.readyBytes;
            }
            return total;
        }

        U64 spareBytesLocked(const FactoryState& s) noexcept
        {
            U64 total = 0u;
            for (const Spare& sp : s.spares) total += sp.bytes;
            return total;
        }

        bool isCompactionSlot(Slot slot) noexcept
        {
            return slot == Slot::RiggedCompactVertex || slot == Slot::RiggedCompactIndex;
        }

        // Round 40: when evicting a spare, prefer releasing the oldest smaller spare before
        // evicting a large (>= kCompactionPrioritySpareMinBytes) compaction-sized spare.
        std::size_t chooseSpareEvictIndexLocked(const FactoryState& s) noexcept
        {
            for (std::size_t i = 0u; i < s.spares.size(); ++i)
            {
                if (s.spares[i].bytes < kCompactionPrioritySpareMinBytes)
                {
                    return i;
                }
            }
            return 0u;
        }

        // Round 39: moves spares older than kSpareExpirySeconds to toRelease.
        void expireSparesLocked(FactoryState& s, Clock::time_point now) noexcept
        {
            for (std::size_t i = 0u; i < s.spares.size();)
            {
                const Spare& sp = s.spares[i];
                if (std::chrono::duration<double>(now - sp.since).count() >= kSpareExpirySeconds &&
                    queueReleaseLocked(s, sp.res, sp.bytes))
                {
                    s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(i));
                    ++s.spareStats.expired;
                    continue;
                }
                ++i;
            }
        }

        // Round 40: tighter expiry while DXGI VRAM is under pressure.
        void expireUnderVramPressureLocked(FactoryState& s, Clock::time_point now) noexcept
        {
            if (!s.vramPressured) return;
            for (std::size_t i = 0u; i < s.spares.size();)
            {
                const Spare& sp = s.spares[i];
                if (std::chrono::duration<double>(now - sp.since).count() >= kPressuredSpareExpirySeconds &&
                    queueReleaseLocked(s, sp.res, sp.bytes))
                {
                    s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(i));
                    ++s.spareStats.expired;
                    continue;
                }
                ++i;
            }
        }

        // Round 39: releases the oldest spares (on the worker) until they fit kSpareCapBytes.
        void evictSparesToCapLocked(FactoryState& s) noexcept
        {
            U64 total = spareBytesLocked(s);
            while (total > kSpareCapBytes && !s.spares.empty())
            {
                const Spare oldest = s.spares.front();
                if (!queueReleaseLocked(s, oldest.res, oldest.bytes))
                {
                    oldest.res->Release(); // out of memory: release it here
                }
                s.spares.erase(s.spares.begin());
                total -= oldest.bytes;
                ++s.spareStats.evicted;
            }
        }

        // Round 40: makes room before adding a spare of incomingBytes by evicting oldest smaller
        // spares first so a large (>= 256 MiB) compaction spare is preserved across small additions.
        void makeRoomForSpareLocked(FactoryState& s, U64 incomingBytes) noexcept
        {
            U64 total = spareBytesLocked(s);
            while (incomingBytes <= kSpareCapBytes &&
                   total > (kSpareCapBytes - incomingBytes) &&
                   !s.spares.empty())
            {
                const std::size_t victimIdx = chooseSpareEvictIndexLocked(s);
                const Spare victim = s.spares[victimIdx];
                if (!queueReleaseLocked(s, victim.res, victim.bytes))
                {
                    victim.res->Release();
                }
                s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(victimIdx));
                total = (total > victim.bytes) ? (total - victim.bytes) : 0u;
                ++s.spareStats.evicted;
            }
        }

        // Round 40/43/47: keeps combined ready + spare held memory within active cap.
        // Round 43: never evicts protectedSlot (a ready buffer the worker just finished creating) so
        // growth slots cannot ping-pong into a create/drop thrashing loop under pressure.
        void enforceTotalHeldCapLocked(FactoryState& s, Slot protectedSlot = Slot::Count) noexcept
        {
            const U64 cap = s.severeVramPressured
                ? kSeverePressuredTotalHeldCapBytes
                : totalHeldCapBytes(s.vramPressured);
            U64 totalHeld = readyBytesLocked(s) + spareBytesLocked(s);
            while (totalHeld > cap && !s.spares.empty())
            {
                const std::size_t victimIdx = chooseSpareEvictIndexLocked(s);
                const Spare victim = s.spares[victimIdx];
                if (!queueReleaseLocked(s, victim.res, victim.bytes))
                {
                    victim.res->Release();
                }
                s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(victimIdx));
                totalHeld = (totalHeld > victim.bytes) ? (totalHeld - victim.bytes) : 0u;
                ++s.spareStats.evicted;
            }
            // Round 44/47: protect freshly created ready buffers from cross-slot ping-pong,
            // tightening grace window from 10 s to 4 s during severe VRAM pressure.
            constexpr double kReadyEvictGraceSeconds = 10.0;
            const double readyEvictGraceSeconds = s.severeVramPressured ? 4.0 : kReadyEvictGraceSeconds;
            const auto now = Clock::now();
            while (totalHeld > cap)
            {
                U32 victimSlot = kSlotCount;
                Clock::time_point oldestSince{};
                for (U32 i = 0u; i < kSlotCount; ++i)
                {
                    const Slot curSlot = static_cast<Slot>(i);
                    if (isCompactionSlot(curSlot) || curSlot == protectedSlot) continue;
                    const SlotState& sl = s.slots[i];
                    if (!sl.ready) continue;
                    const double readyAgeSec = std::chrono::duration<double>(now - sl.readySince).count();
                    if (readyAgeSec < readyEvictGraceSeconds)
                    {
                        continue;
                    }
                    if (s.severeVramPressured && sl.lastGrowth != Clock::time_point{})
                    {
                        const double sinceGrowthSec = std::chrono::duration<double>(now - sl.lastGrowth).count();
                        if (readyBufferProtectedFromSevereEvict(
                                readyAgeSec, sinceGrowthSec, sl.lastUsedBytes, sl.lastCapBytes))
                        {
                            continue;
                        }
                    }
                    if (victimSlot == kSlotCount || sl.readySince < oldestSince)
                    {
                        victimSlot = i;
                        oldestSince = sl.readySince;
                    }
                }
                if (victimSlot >= kSlotCount) break;
                SlotState& sl = s.slots[victimSlot];
                if (!queueReleaseLocked(s, sl.ready, sl.readyBytes))
                {
                    sl.ready->Release();
                }
                totalHeld = (totalHeld > sl.readyBytes) ? (totalHeld - sl.readyBytes) : 0u;
                sl.ready = nullptr;
                sl.readyBytes = 0u;
                sl.readyDev = nullptr;
                sl.lastDropped = now;
                sl.lastDroppedUsedBytes = sl.lastUsedBytes;
                ++sl.stats.dropped;
            }
        }

        // Round 43: when an active growth slot needs a successor under VRAM pressure and no spare
        // can serve it, evict non-serving spares to s.toRelease first. Because workerMain drains
        // s.toRelease BEFORE calling createDefaultBufferOnWorker, those old undersized spares are
        // freed from VRAM before the new successor is allocated off the render thread.
        void evictSparesForSuccessorLocked(FactoryState& s, U64 cap, U64 reservedBytes) noexcept
        {
            U64 sparesTotal = spareBytesLocked(s);
            while (reservedBytes + sparesTotal > cap && !s.spares.empty())
            {
                const std::size_t victimIdx = chooseSpareEvictIndexLocked(s);
                const Spare victim = s.spares[victimIdx];
                if (!queueReleaseLocked(s, victim.res, victim.bytes))
                {
                    victim.res->Release();
                }
                s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(victimIdx));
                sparesTotal = (sparesTotal > victim.bytes) ? (sparesTotal - victim.bytes) : 0u;
                ++s.spareStats.evicted;
            }
        }

        // Round 39: FIREDODO_D3D12_BUFFER_SPARES=0 at start turns the spares off: offered buffers are
        // released (on the worker from 16 MB) as before. For A/B tests, and a way back without a
        // build if spares misbehave.
        bool sparesEnabled() noexcept
        {
            static const bool sEnabled = []() noexcept {
                const char* raw = std::getenv("FIREDODO_D3D12_BUFFER_SPARES");
                return !(raw && raw[0] == '0' && raw[1] == '\0');
            }();
            return sEnabled;
        }

        // Round 39: keeps an idle buffer as a spare. false = refused, the caller keeps it.
        bool addSpareLocked(
            FactoryState& s,
            ID3D12Resource* res,
            U64 bytes,
            D3D12_RESOURCE_FLAGS flags,
            const ID3D12Device* dev) noexcept
        {
            if (!res || !dev || !spareSizeAccepted(bytes) || !sparesEnabled()) return false;
            try
            {
                s.spares.push_back({res, bytes, flags, dev, Clock::now()});
            }
            catch (...)
            {
                return false;
            }
            evictSparesToCapLocked(s); // never the new one: it alone fits the cap
            return true;
        }

        // Round 39: the smallest spare of dev and flags with minBytes..maxBytes, or
        // s.spares.size().
        std::size_t pickSpareLocked(
            const FactoryState& s,
            const ID3D12Device* dev,
            D3D12_RESOURCE_FLAGS flags,
            U64 minBytes,
            U64 maxBytes) noexcept
        {
            std::size_t best = s.spares.size();
            for (std::size_t i = 0u; i < s.spares.size(); ++i)
            {
                const Spare& sp = s.spares[i];
                if (sp.dev != dev || sp.flags != flags || sp.bytes < minBytes || sp.bytes > maxBytes) continue;
                if (best == s.spares.size() || sp.bytes < s.spares[best].bytes) best = i;
            }
            return best;
        }

        // Round 39: removes spare idx and returns its buffer.
        ID3D12Resource* takeSpareLocked(FactoryState& s, std::size_t idx, U64& outBytes) noexcept
        {
            ID3D12Resource* const res = s.spares[idx].res;
            outBytes = s.spares[idx].bytes;
            s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(idx));
            ++s.spareStats.reused;
            return res;
        }

        void workerMain() noexcept
        {
#if defined(_WIN32)
            (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
            FactoryState& s = factoryState();
            std::vector<ReleaseItem> releaseNow;
            for (;;)
            {
                U32 pick = kSlotCount;
                U64 bytes = 0u;
                D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
                ID3D12Device* dev = nullptr;
                U64 serial = 0u;
                {
                    std::unique_lock<std::mutex> lk(s.mutex);
                    s.cv.wait_for(lk, std::chrono::seconds(5), [&s]() noexcept {
                        return s.stop || !s.toRelease.empty() || anyQueuedLocked(s);
                    });
                    if (s.stop) break;
                    expireReadyLocked(s, Clock::now());
                    expireSparesLocked(s, Clock::now()); // Round 39
                    expireUnderVramPressureLocked(s, Clock::now()); // Round 40
                    releaseNow.swap(s.toRelease);
                    U64 oldest = ~0ull;
                    for (U32 i = 0u; i < kSlotCount; ++i)
                    {
                        if (s.slots[i].queued && s.slots[i].wantSerial < oldest)
                        {
                            oldest = s.slots[i].wantSerial;
                            pick = i;
                        }
                    }
                    if (pick < kSlotCount)
                    {
                        SlotState& sl = s.slots[pick];
                        sl.queued = false;
                        sl.creating = true;
                        bytes = sl.wantBytes;
                        flags = sl.wantFlags;
                        dev = sl.wantDev; // the job owns the reference now
                        sl.wantDev = nullptr;
                        serial = sl.wantSerial;
                    }
                }
                // Round 39: each release is timed for the [D3D12BufferFactory] line.
                U32 releasedCount = 0u;
                double releaseMsMax = 0.0;
                double releaseMsSum = 0.0;
                U64 releaseBytesMax = 0u;
                for (const ReleaseItem& item : releaseNow)
                {
                    IUnknown* const r = item.obj;
                    const auto tRel = Clock::now();
                    r->Release();
                    const double relMs = std::chrono::duration<double, std::milli>(Clock::now() - tRel).count();
                    ++releasedCount;
                    releaseMsMax = std::max(releaseMsMax, relMs);
                    releaseMsSum += relMs;
                    releaseBytesMax = std::max(releaseBytesMax, item.bytes);
                }
                releaseNow.clear();
                if (releasedCount > 0u)
                {
                    std::lock_guard<std::mutex> statsLk(s.mutex);
                    s.spareStats.released += releasedCount;
                    s.spareStats.releaseMsMax = std::max(s.spareStats.releaseMsMax, releaseMsMax);
                    s.spareStats.releaseMsSum += releaseMsSum;
                    s.spareStats.releaseBytesMax = std::max(s.spareStats.releaseBytesMax, releaseBytesMax);
                }
                if (pick >= kSlotCount || !dev)
                {
                    continue;
                }

                const auto t0 = Clock::now();
                ID3D12Resource* res = nullptr;
                const bool ok = createDefaultBufferOnWorker(dev, bytes, flags, res);
                if (ok && res) (void)res->SetName(slotWideName(static_cast<Slot>(pick)));
                const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

                ID3D12Resource* drop = nullptr;
                {
                    std::lock_guard<std::mutex> lk(s.mutex);
                    SlotState& sl = s.slots[pick];
                    sl.creating = false;
                    sl.stats.workMsMax = std::max(sl.stats.workMsMax, ms);
                    sl.stats.workMsSum += ms;
                    if (!ok)
                    {
                        ++sl.stats.failed;
                    }
                    else
                    {
                        ++sl.stats.made;
                        // A newer request that this buffer does not serve replaced the job.
                        if (s.stop || sl.wantSerial != serial || sl.queued)
                        {
                            // Round 39/40: the unused new buffer becomes a spare when it may.
                            if (!s.stop) makeRoomForSpareLocked(s, bytes);
                            if (s.stop || !addSpareLocked(s, res, bytes, flags, dev))
                            {
                                drop = res;
                                ++sl.stats.dropped;
                            }
                            else
                            {
                                applySpareParkOrReusePriority(dev, res, true);
                                enforceTotalHeldCapLocked(s);
                            }
                        }
                        else
                        {
                            drop = sl.ready; // normally none: request() releases it first
                            if (drop) ++sl.stats.dropped;
                            sl.ready = res;
                            sl.readyBytes = bytes;
                            sl.readyFlags = flags;
                            sl.readyDev = dev;
                            sl.readySince = Clock::now();
                            enforceTotalHeldCapLocked(s, static_cast<Slot>(pick));
                        }
                    }
                }
                if (drop) drop->Release();
                dev->Release();
            }
        }

        // Starts the worker on first use. The caller holds s.mutex.
        bool ensureWorkerLocked(FactoryState& s) noexcept
        {
            if (s.workerRunning) return true;
            if (s.workerFailed) return false;
            try
            {
                s.worker = std::thread(workerMain);
                s.workerRunning = true;
                return true;
            }
            catch (...)
            {
                s.workerFailed = true;
                return false;
            }
        }
    } // namespace

    const char* slotName(Slot slot) noexcept
    {
        switch (slot)
        {
        case Slot::StaticVertex: return "staticVb";
        case Slot::StaticIndex: return "staticIb";
        case Slot::RiggedBindVertex: return "bindVb";
        case Slot::RiggedIndex: return "rigIb";
        case Slot::SkinnedCurr: return "skinCurr";
        case Slot::SkinnedPrev: return "skinPrev";
        case Slot::RiggedCompactVertex: return "compactVb";
        case Slot::RiggedCompactIndex: return "compactIb";
        default: return "?";
        }
    }

    bool shouldRequestSuccessor(U64 usedBytes, U64 capBytes, U64 maxBytes) noexcept
    {
        return capBytes > 0u && capBytes < maxBytes && usedBytes * 5u >= capBytes * 4u;
    }

    bool servesRequest(U64 haveBytes, U64 wantBytes, U64 maxBytes) noexcept
    {
        if (wantBytes == 0u || haveBytes < wantBytes) return false;
        return maxBytes != 0u ? haveBytes <= maxBytes : haveBytes - wantBytes <= wantBytes;
    }

    bool successorWanted(U64 usedBytes, U64 capBytes, U64 maxBytes, double secondsSinceGrowth) noexcept
    {
        return shouldRequestSuccessor(usedBytes, capBytes, maxBytes) &&
               secondsSinceGrowth <= kSuccessorGrowthWindowSeconds;
    }

    bool spareSizeAccepted(U64 bytes) noexcept
    {
        return bytes >= kSpareMinBytes && bytes <= kSpareCapBytes;
    }

    U64 spareMaxBytesForSlot(Slot slot, U64 wantBytes, U64 maxBytes) noexcept
    {
        const U64 doubled = (wantBytes <= (UINT64_MAX / 2u)) ? (wantBytes * 2u) : UINT64_MAX;
        const U64 baseMax = (maxBytes != 0u) ? maxBytes : doubled;
        if (isCompactionSlot(slot) || baseMax < kCompactionPrioritySpareMinBytes)
        {
            return baseMax;
        }
        const U64 quarter = wantBytes >> 2u;
        const U64 tightCap = (wantBytes <= UINT64_MAX - quarter) ? (wantBytes + quarter) : UINT64_MAX;
        return std::min<U64>(baseMax, std::max<U64>(tightCap, kCompactionPrioritySpareMinBytes - 1ull));
    }

    U64 totalHeldCapBytes(bool vramPressured) noexcept
    {
        return vramPressured ? kPressuredTotalHeldCapBytes : kTotalHeldCapBytes;
    }

    bool successorAllowedByPressureAndCooldown(
        bool vramPressured,
        U64 usedBytes,
        U64 capBytes,
        bool hadPriorDrop,
        double secondsSinceDrop,
        U64 lastDroppedUsedBytes) noexcept
    {
        if (capBytes == 0u) return false;
        const bool imminentOverflow = (usedBytes * 100ull >= capBytes * 94ull);
        if (vramPressured && (usedBytes * 100ull < capBytes * 90ull))
        {
            return false;
        }
        if (hadPriorDrop)
        {
            const double cooldownSec = vramPressured
                ? kPostDropSuccessorCooldownSeconds
                : (kPostDropSuccessorCooldownSeconds * 0.5);
            if (secondsSinceDrop < cooldownSec && !imminentOverflow)
            {
                const U64 minGrowthDelta = std::max<U64>(capBytes / 25u, 8ull * 1024ull * 1024ull);
                if (usedBytes <= lastDroppedUsedBytes ||
                    (usedBytes - lastDroppedUsedBytes) < minGrowthDelta)
                {
                    return false;
                }
            }
        }
        return true;
    }

    bool readyBufferProtectedFromSevereEvict(
        double readyAgeSec,
        double secondsSinceGrowth,
        U64 usedBytes,
        U64 capBytes) noexcept
    {
        if (capBytes == 0u) return false;
        if (readyAgeSec < 0.0 || readyAgeSec >= kActiveGrowthReadyProtectMaxAgeSeconds) return false;
        if (secondsSinceGrowth < 0.0 || secondsSinceGrowth > kActiveGrowthRecentWindowSeconds) return false;
        return usedBytes * 100ull >= capBytes * 88ull;
    }

    void noteVramPressure(bool pressured) noexcept
    {
        FactoryState& s = factoryState();
        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            if (s.stop) return;
            const bool entered = pressured && !s.vramPressured;
            s.vramPressured = pressured;
            if (!pressured) s.severeVramPressured = false;
            const U64 activeCap = s.severeVramPressured
                ? kSeverePressuredTotalHeldCapBytes
                : totalHeldCapBytes(true);
            if (pressured && (entered || readyBytesLocked(s) + spareBytesLocked(s) > activeCap))
            {
                expireReadyLocked(s, Clock::now());
                expireSparesLocked(s, Clock::now());
                expireUnderVramPressureLocked(s, Clock::now());
                enforceTotalHeldCapLocked(s);
                wake = !s.toRelease.empty();
            }
        }
        if (wake) s.cv.notify_one();
    }

    void noteSevereVramPressure(bool severe) noexcept
    {
        FactoryState& s = factoryState();
        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            if (s.stop) return;
            const bool entered = severe && !s.severeVramPressured;
            s.severeVramPressured = severe;
            if (severe) s.vramPressured = true;
            if (severe && (entered || readyBytesLocked(s) + spareBytesLocked(s) > kSeverePressuredTotalHeldCapBytes))
            {
                expireReadyLocked(s, Clock::now());
                expireSparesLocked(s, Clock::now());
                expireUnderVramPressureLocked(s, Clock::now());
                enforceTotalHeldCapLocked(s);
                wake = !s.toRelease.empty();
            }
        }
        if (wake) s.cv.notify_one();
    }

    void request(ID3D12Device* dev, Slot slot, U64 bytes, D3D12_RESOURCE_FLAGS flags, U64 maxBytes) noexcept
    {
        const U32 i = static_cast<U32>(slot);
        if (!dev || bytes == 0u || i >= kSlotCount) return;
        FactoryState& s = factoryState();
        ID3D12Device* oldWant = nullptr;
        bool queued = false;
        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            if (s.stop) return;
            SlotState& sl = s.slots[i];
            if (sl.ready && sl.readyDev == dev && sl.readyFlags == flags &&
                servesRequest(sl.readyBytes, bytes, maxBytes))
            {
                return;
            }
            const bool wantServes = (sl.queued || sl.creating) && sl.wantDevKey == dev && sl.wantFlags == flags &&
                                    servesRequest(sl.wantBytes, bytes, maxBytes);
            if (sl.creating && wantServes)
            {
                return; // the running creation serves it; the spares stay for others
            }
            // Round 39: the smallest spare that serves the request becomes the ready buffer. The
            // slot's unfit ready buffer becomes a spare too (it is idle), a queued creation is
            // cancelled, and a running one (which does not serve the request) ends as a spare.
            const U64 serveMax = maxBytes != 0u ? maxBytes : bytes * 2u;
            const U64 slotServeMax = spareMaxBytesForSlot(slot, bytes, serveMax);
            const std::size_t spareIdx = pickSpareLocked(s, dev, flags, bytes, slotServeMax);
            if (spareIdx < s.spares.size())
            {
                const Spare sp = s.spares[spareIdx];
                s.spares.erase(s.spares.begin() + static_cast<std::ptrdiff_t>(spareIdx));
                ++s.spareStats.reused;
                if (sl.ready)
                {
                    makeRoomForSpareLocked(s, sl.readyBytes);
                    if (!addSpareLocked(s, sl.ready, sl.readyBytes, sl.readyFlags, sl.readyDev))
                    {
                        if (!queueReleaseLocked(s, sl.ready, sl.readyBytes))
                        {
                            sl.ready->Release(); // out of memory: release it here
                        }
                        ++sl.stats.dropped;
                    }
                    else if (sl.readyDev == dev)
                    {
                        applySpareParkOrReusePriority(dev, sl.ready, true);
                    }
                }
                if (sl.queued)
                {
                    oldWant = sl.wantDev; // released below, outside the lock
                    sl.wantDev = nullptr;
                    sl.queued = false;
                }
                if (sl.creating)
                {
                    sl.wantSerial = ++s.serial; // its buffer must not replace this one
                }
                sl.ready = sp.res;
                sl.readyBytes = sp.bytes;
                sl.readyFlags = sp.flags;
                sl.readyDev = sp.dev;
                sl.readySince = Clock::now();
                // Round 46: keep parked priority while sitting idle in sl.ready; take() promotes to HIGH.
                ++sl.stats.reused;
                enforceTotalHeldCapLocked(s);
            }
            else
            {
                if (wantServes)
                {
                    return; // the queued creation serves it
                }
                if (!ensureWorkerLocked(s)) return;
                if (sl.ready)
                {
                    if (!queueReleaseLocked(s, sl.ready, sl.readyBytes))
                    {
                        return; // keep the old buffer, ask again later
                    }
                    sl.ready = nullptr;
                    sl.readyBytes = 0u;
                    sl.readyDev = nullptr;
                    ++sl.stats.dropped;
                }
                oldWant = sl.wantDev; // a queued, not started creation
                dev->AddRef();
                sl.wantDev = dev;
                sl.wantDevKey = dev;
                sl.wantBytes = bytes;
                sl.wantFlags = flags;
                sl.wantSerial = ++s.serial;
                sl.queued = true;
                ++sl.stats.requests;
                queued = true;
            }
            wake = queued || !s.toRelease.empty(); // Round 39: or a buffer to release
        }
        if (oldWant) oldWant->Release();
        if (wake) s.cv.notify_one();
    }

    void requestSuccessor(
        ID3D12Device* dev,
        Slot slot,
        U64 usedBytes,
        U64 capBytes,
        U64 maxBytes,
        U64 nextBytes,
        D3D12_RESOURCE_FLAGS flags) noexcept
    {
        const U32 i = static_cast<U32>(slot);
        if (!dev || i >= kSlotCount) return;
        FactoryState& s = factoryState();
        double sinceGrowth = 0.0;
        bool alreadyServed = false;
        bool vramPressuredNow = false;
        bool severeVramPressuredNow = false;
        bool hadPriorDrop = false;
        double sinceDrop = 0.0;
        U64 lastDroppedUsed = 0u;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            SlotState& sl = s.slots[i];
            const auto now = Clock::now();
            if (usedBytes > sl.lastUsedBytes || sl.lastGrowth == Clock::time_point{})
            {
                sl.lastGrowth = now;
            }
            sl.lastUsedBytes = usedBytes;
            sl.lastCapBytes = capBytes;
            sinceGrowth = std::chrono::duration<double>(now - sl.lastGrowth).count();
            vramPressuredNow = s.vramPressured;
            severeVramPressuredNow = s.severeVramPressured;
            hadPriorDrop = (sl.lastDropped != Clock::time_point{});
            sinceDrop = hadPriorDrop ? std::chrono::duration<double>(now - sl.lastDropped).count() : 0.0;
            lastDroppedUsed = sl.lastDroppedUsedBytes;
            const bool readyServes =
                sl.ready && sl.readyDev == dev && sl.readyFlags == flags &&
                servesRequest(sl.readyBytes, nextBytes, 0u);
            const bool wantServes =
                (sl.queued || sl.creating) && sl.wantDevKey == dev && sl.wantFlags == flags &&
                servesRequest(sl.wantBytes, nextBytes, 0u);
            alreadyServed = readyServes || wantServes;
        }
        if (nextBytes > capBytes && successorWanted(usedBytes, capBytes, maxBytes, sinceGrowth))
        {
            if (alreadyServed) return;
            if (!isCompactionSlot(slot) &&
                !successorAllowedByPressureAndCooldown(
                    vramPressuredNow, usedBytes, capBytes, hadPriorDrop, sinceDrop, lastDroppedUsed))
            {
                return;
            }
            if (vramPressuredNow && !isCompactionSlot(slot))
            {
                bool allowRequest = true;
                bool wakeForRelease = false;
                {
                    std::lock_guard<std::mutex> lk(s.mutex);
                    const SlotState& sl = s.slots[i];
                    const U64 slotServeMax = spareMaxBytesForSlot(slot, nextBytes, 0u);
                    const bool hasServingSpare =
                        pickSpareLocked(s, dev, flags, nextBytes, slotServeMax) < s.spares.size();
                    if (!hasServingSpare)
                    {
                        const U64 cap = severeVramPressuredNow
                            ? kSeverePressuredTotalHeldCapBytes
                            : totalHeldCapBytes(true);
                        const U64 allReady = readyBytesLocked(s);
                        const U64 thisReady = sl.ready ? sl.readyBytes : 0u;
                        const U64 otherReady = (allReady >= thisReady) ? (allReady - thisReady) : 0u;
                        // Round 43/47: evict old undersized spares first so they never block an
                        // active growth successor, and raise imminent override from 85% to 94% so
                        // steady 85% slots cannot thrash 610+207 MB ready buffers past cap.
                        if (otherReady + spareBytesLocked(s) + nextBytes > cap)
                        {
                            evictSparesForSuccessorLocked(s, cap, otherReady + nextBytes);
                            wakeForRelease = !s.toRelease.empty();
                        }
                        const bool imminentGrowth =
                            (capBytes > 0u) && (usedBytes * 100ull >= capBytes * 94ull);
                        if (!imminentGrowth && (otherReady + spareBytesLocked(s) + nextBytes > cap))
                        {
                            allowRequest = false;
                        }
                    }
                }
                if (!allowRequest)
                {
                    if (wakeForRelease) s.cv.notify_one();
                    return;
                }
            }
            request(dev, slot, nextBytes, flags);
        }
    }

    bool ready(ID3D12Device* dev, Slot slot, U64 minBytes, U64 maxBytes, D3D12_RESOURCE_FLAGS flags) noexcept
    {
        const U32 i = static_cast<U32>(slot);
        if (!dev || i >= kSlotCount) return false;
        FactoryState& s = factoryState();
        std::lock_guard<std::mutex> lk(s.mutex);
        const SlotState& sl = s.slots[i];
        return sl.ready && sl.readyDev == dev && sl.readyFlags == flags &&
               sl.readyBytes >= minBytes && sl.readyBytes <= maxBytes;
    }

    ID3D12Resource* take(
        ID3D12Device* dev,
        Slot slot,
        U64 minBytes,
        U64 maxBytes,
        D3D12_RESOURCE_FLAGS flags,
        U64& outBytes) noexcept
    {
        outBytes = 0u;
        const U32 i = static_cast<U32>(slot);
        if (!dev || i >= kSlotCount) return nullptr;
        FactoryState& s = factoryState();
        std::lock_guard<std::mutex> lk(s.mutex);
        SlotState& sl = s.slots[i];
        if (!sl.ready || sl.readyDev != dev || sl.readyFlags != flags ||
            sl.readyBytes < minBytes || sl.readyBytes > maxBytes)
        {
            // Round 39/40: else the smallest spare that fits the slot's cap.
            const U64 slotMaxBytes = spareMaxBytesForSlot(slot, minBytes, maxBytes);
            const std::size_t spareIdx = pickSpareLocked(s, dev, flags, minBytes, slotMaxBytes);
            if (spareIdx >= s.spares.size())
            {
                return nullptr;
            }
            ++sl.stats.takes;
            ++sl.stats.reused;
            applySpareParkOrReusePriority(dev, s.spares[spareIdx].res, false);
            return takeSpareLocked(s, spareIdx, outBytes);
        }
        ID3D12Resource* const res = sl.ready;
        outBytes = sl.readyBytes;
        sl.ready = nullptr;
        sl.readyBytes = 0u;
        sl.readyDev = nullptr;
        sl.lastDropped = Clock::time_point{};
        sl.lastDroppedUsedBytes = 0u;
        ++sl.stats.takes;
        // Round 46: promote idle ready buffer to HIGH residency priority right before live arena use.
        applySpareParkOrReusePriority(dev, res, false);
        return res;
    }

    void noteDevice(ID3D12Device* dev) noexcept
    {
        FactoryState& s = factoryState();
        ID3D12Device* old = nullptr;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            if (s.currentDevice == dev || s.stop) return;
            old = s.currentDevice;
            if (dev) dev->AddRef();
            s.currentDevice = dev;
        }
        if (old) old->Release();
    }

    void requestOnCurrentDevice(Slot slot, U64 bytes, D3D12_RESOURCE_FLAGS flags, U64 maxBytes) noexcept
    {
        FactoryState& s = factoryState();
        ID3D12Device* dev = nullptr;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            dev = s.currentDevice;
            if (!dev) return;
            dev->AddRef(); // kept alive across request() below
        }
        request(dev, slot, bytes, flags, maxBytes);
        dev->Release();
    }

    bool readyOnCurrentDevice(Slot slot, U64 minBytes, U64 maxBytes, D3D12_RESOURCE_FLAGS flags) noexcept
    {
        const U32 i = static_cast<U32>(slot);
        if (i >= kSlotCount) return false;
        FactoryState& s = factoryState();
        std::lock_guard<std::mutex> lk(s.mutex);
        const SlotState& sl = s.slots[i];
        return s.currentDevice && sl.ready && sl.readyDev == s.currentDevice && sl.readyFlags == flags &&
               sl.readyBytes >= minBytes && sl.readyBytes <= maxBytes;
    }

    bool heldOnCurrentDevice(Slot slot, U64 minBytes, U64 maxBytes, D3D12_RESOURCE_FLAGS flags) noexcept
    {
        const U32 i = static_cast<U32>(slot);
        if (i >= kSlotCount) return false;
        FactoryState& s = factoryState();
        std::lock_guard<std::mutex> lk(s.mutex);
        if (!s.currentDevice) return false;
        const SlotState& sl = s.slots[i];
        if (sl.ready && sl.readyDev == s.currentDevice && sl.readyFlags == flags &&
            sl.readyBytes >= minBytes && sl.readyBytes <= maxBytes)
        {
            return true;
        }
        const U64 slotMaxBytes = spareMaxBytesForSlot(slot, minBytes, maxBytes);
        return pickSpareLocked(s, s.currentDevice, flags, minBytes, slotMaxBytes) < s.spares.size();
    }

    void noteSyncCreate(Slot slot, U64 bytes, double ms) noexcept
    {
        const U32 i = static_cast<U32>(slot);
        if (i >= kSlotCount) return;
        FactoryState& s = factoryState();
        std::lock_guard<std::mutex> lk(s.mutex);
        SlotStats& st = s.slots[i].stats;
        ++st.syncs;
        st.syncMsMax = std::max(st.syncMsMax, ms);
        st.syncMsSum += ms;
        st.syncBytesMax = std::max(st.syncBytesMax, bytes);
    }

    bool offerSpare(ID3D12Device* dev, ID3D12Resource* res) noexcept
    {
        if (!dev || !res) return false;
        FactoryState& s = factoryState();
        const D3D12_RESOURCE_DESC desc = res->GetDesc();
        D3D12_HEAP_PROPERTIES heap = {};
        D3D12_HEAP_FLAGS heapFlags = D3D12_HEAP_FLAG_NONE;
        const bool defaultBuffer = desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER &&
                                   SUCCEEDED(res->GetHeapProperties(&heap, &heapFlags)) &&
                                   heap.Type == D3D12_HEAP_TYPE_DEFAULT;
        bool wake = false;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            // Only for the device noteDevice named: after releaseAll (teardown, device loss) a
            // spare would keep the old device alive, and D3D12 hands out a live device again.
            if (!defaultBuffer || s.stop || dev != s.currentDevice || !spareSizeAccepted(desc.Width) ||
                !ensureWorkerLocked(s))
            {
                ++s.spareStats.refused;
                return false;
            }
            makeRoomForSpareLocked(s, desc.Width);
            if (!addSpareLocked(s, res, desc.Width, desc.Flags, dev))
            {
                ++s.spareStats.refused;
                return false;
            }
            applySpareParkOrReusePriority(dev, res, true);
            enforceTotalHeldCapLocked(s);
            ++s.spareStats.offered;
            wake = !s.toRelease.empty(); // spares evicted to stay within kSpareCapBytes
        }
        if (wake) s.cv.notify_one();
        return true;
    }

    bool releaseOnWorker(IUnknown* obj, U64 bytes) noexcept
    {
        if (!obj) return false;
        FactoryState& s = factoryState();
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            // No device after releaseAll until noteDevice: teardown releases on its own thread.
            if (s.stop || !s.currentDevice || !ensureWorkerLocked(s) || !queueReleaseLocked(s, obj, bytes)) return false;
        }
        s.cv.notify_one();
        return true;
    }

    namespace
    {
        // The [D3D12BufferFactory] line: at most every 10 s (logIfDue), and once more at teardown
        // with what is left since the last line (a short session or test run never reaches 10 s).
        void logStats(bool teardown) noexcept
        {
            FactoryState& s = factoryState();
            SlotStats stats[kSlotCount];
            U64 readyBytes[kSlotCount] = {};
            bool queued[kSlotCount] = {};
            SpareStats spareStats;
            U64 spareBytes = 0u;
            std::size_t spareCount = 0u;
            {
                std::lock_guard<std::mutex> lk(s.mutex);
                const auto now = Clock::now();
                if (!teardown && s.lastLog != Clock::time_point{} &&
                    std::chrono::duration<double>(now - s.lastLog).count() < 10.0)
                {
                    return;
                }
                bool any = s.spareStats.any();
                for (const SlotState& sl : s.slots) any = any || sl.stats.any();
                if (!any) return;
                s.lastLog = now;
                for (U32 i = 0u; i < kSlotCount; ++i)
                {
                    stats[i] = s.slots[i].stats;
                    readyBytes[i] = s.slots[i].ready ? s.slots[i].readyBytes : 0u;
                    queued[i] = s.slots[i].queued || s.slots[i].creating;
                    s.slots[i].stats = SlotStats{};
                }
                spareStats = s.spareStats;
                s.spareStats = SpareStats{};
                spareBytes = spareBytesLocked(s);
                spareCount = s.spares.size();
            }
            try
            {
                constexpr double kMB = 1024.0 * 1024.0;
                U64 heldBytes = 0u;
                std::ostringstream line;
                for (U32 i = 0u; i < kSlotCount; ++i)
                {
                    heldBytes += readyBytes[i];
                    const SlotStats& st = stats[i];
                    if (!st.any()) continue;
                    line << ' ' << slotName(static_cast<Slot>(i))
                         << "(req=" << st.requests << " made=" << st.made << " fail=" << st.failed
                         << " take=" << st.takes << " sync=" << st.syncs << " drop=" << st.dropped
                         << " reuse=" << st.reused
                         << " workMsMax=" << st.workMsMax << " workMs=" << st.workMsSum
                         << " syncMsMax=" << st.syncMsMax << " syncMs=" << st.syncMsSum
                         << " syncMBMax=" << (static_cast<double>(st.syncBytesMax) / kMB)
                         << " readyMB=" << (static_cast<double>(readyBytes[i]) / kMB)
                         << " pending=" << (queued[i] ? 1 : 0) << ')';
                }
                // Round 38: per slot since the last line: creations queued for the worker, made and
                // failed there, ready buffers taken, buffers the needing thread created itself (sync)
                // with their time, ready buffers released unused, and what is ready or pending now.
                // Round 39: heldMB includes the spares; reuse = spares the slot got. spares(...): the
                // spares now, and since the last line the buffers kept, refused, reused, expired and
                // evicted; rel = what the worker released, with the slowest release.
                heldBytes += spareBytes;
                const SpareResidencyMode prioMode = activeSpareResidencyMode();
                const char* prioTag =
                    (prioMode == SpareResidencyMode::DemoteLow) ? " prio=low" :
                    (prioMode == SpareResidencyMode::DemoteNormal) ? " prio=normal" : "";
                line << " spares(n=" << spareCount << " MB=" << (static_cast<double>(spareBytes) / kMB)
                     << " kept=" << spareStats.offered << " refused=" << spareStats.refused
                     << " reused=" << spareStats.reused << " expired=" << spareStats.expired
                     << " evicted=" << spareStats.evicted << (sparesEnabled() ? "" : " off=1") << prioTag << ')'
                     << " rel(n=" << spareStats.released << " msMax=" << spareStats.releaseMsMax
                     << " ms=" << spareStats.releaseMsSum
                     << " MBMax=" << (static_cast<double>(spareStats.releaseBytesMax) / kMB) << ')';
                LL_INFOS("Firedodo") << "[D3D12BufferFactory] heldMB=" << (static_cast<double>(heldBytes) / kMB)
                                     << (teardown ? " teardown=1" : "") << line.str() << LL_ENDL;
            }
            catch (...)
            {
            }
        }
    } // namespace

    void releaseAll() noexcept
    {
        FactoryState& s = factoryState();
        std::thread worker;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            s.stop = true;
            if (s.workerRunning)
            {
                worker = std::move(s.worker);
            }
        }
        s.cv.notify_all();
        if (worker.joinable())
        {
            worker.join(); // waits for a running creation
        }
        logStats(true);
        std::vector<ReleaseItem> resources;
        std::vector<ID3D12Device*> devices;
        ID3D12Device* current = nullptr;
        {
            std::lock_guard<std::mutex> lk(s.mutex);
            current = s.currentDevice;
            s.currentDevice = nullptr;
            try
            {
                resources.swap(s.toRelease);
                // Round 39: room for everything first, so no push below throws halfway.
                resources.reserve(resources.size() + kSlotCount + s.spares.size());
                devices.reserve(kSlotCount);
                for (SlotState& sl : s.slots)
                {
                    if (sl.ready) resources.push_back({sl.ready, sl.readyBytes});
                    if (sl.wantDev) devices.push_back(sl.wantDev);
                    const SlotStats keep = sl.stats;
                    sl = SlotState{};
                    sl.stats = keep;
                }
                for (const Spare& sp : s.spares) resources.push_back({sp.res, sp.bytes}); // Round 39
                s.spares.clear();
            }
            catch (...)
            {
                // Out of memory while tearing down: release what is reachable below.
                for (SlotState& sl : s.slots)
                {
                    if (sl.ready) { sl.ready->Release(); sl.ready = nullptr; }
                    if (sl.wantDev) { sl.wantDev->Release(); sl.wantDev = nullptr; }
                    sl.queued = false;
                    sl.creating = false;
                }
                for (const Spare& sp : s.spares) sp.res->Release();
                s.spares.clear();
            }
            s.workerRunning = false;
            s.stop = false;
        }
        for (const ReleaseItem& item : resources) item.obj->Release();
        for (ID3D12Device* d : devices) d->Release();
        if (current) current->Release();
    }

    SpareResidencyMode parseSpareResidencyMode(const char* raw) noexcept
    {
        if (!raw || raw[0] == '\0') return SpareResidencyMode::KeepHigh;
        if ((raw[0] == '1' && raw[1] == '\0') || _stricmp(raw, "low") == 0)
        {
            return SpareResidencyMode::DemoteLow;
        }
        if (_stricmp(raw, "normal") == 0)
        {
            return SpareResidencyMode::DemoteNormal;
        }
        return SpareResidencyMode::KeepHigh;
    }

    SpareResidencyMode activeSpareResidencyMode() noexcept
    {
        static const SpareResidencyMode sMode = []() noexcept {
            // Round 46: demote idle spares & ready buffers to LOW by default so 700+ MB of idle
            // factory buffers never evict active rendering arenas into PCIe system RAM (7-8 GB/s).
            // Override with FIREDODO_D3D12_SPARE_LOW_PRIORITY=0/high or normal for A/B testing.
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            SpareResidencyMode mode = SpareResidencyMode::DemoteLow;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_SPARE_LOW_PRIORITY") == 0 && raw != nullptr)
            {
                if (raw[0] != '\0')
                {
                    mode = parseSpareResidencyMode(raw);
                }
                std::free(raw);
            }
            return mode;
#else
            const char* raw = std::getenv("FIREDODO_D3D12_SPARE_LOW_PRIORITY");
            return (raw && raw[0] != '\0') ? parseSpareResidencyMode(raw) : SpareResidencyMode::DemoteLow;
#endif
        }();
        return sMode;
    }

    HeldBreakdown queryHeldBreakdown() noexcept
    {
        FactoryState& s = factoryState();
        std::lock_guard<std::mutex> lk(s.mutex);
        HeldBreakdown out{};
        for (const SlotState& sl : s.slots)
        {
            if (sl.ready) out.readyBytes += sl.readyBytes;
        }
        for (const Spare& sp : s.spares)
        {
            out.spareBytes += sp.bytes;
        }
        out.spareCount = static_cast<U32>(s.spares.size());
        return out;
    }

    void logIfDue() noexcept
    {
        logStats(false);
    }
} // namespace firedodo_d3d12_buffer_factory
