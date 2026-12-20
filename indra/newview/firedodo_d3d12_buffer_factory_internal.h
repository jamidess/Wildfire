// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_buffer_factory_internal.h
 * @brief Round 38: DEFAULT-heap arena buffers created ahead of need on a worker thread.
 *
 * In the R37 club a new arena buffer took 150-550 ms to create while the video memory was at
 * its budget (11.9-13.3 of 13.0-13.2 GB): skinned arena growth on the render thread
 * (GpuSkinDefaultCreate), static arena growth (StaticArenaPrepare) and the new buffers of a
 * rigged bind compaction (createMs) on the scene thread. ID3D12Device creation methods are
 * free-threaded, so a worker creates those buffers instead. An arena asks for the next buffer
 * before it needs it; the thread that needs it takes the ready buffer, or creates one itself
 * as before when none is ready (counted as a sync creation).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"

namespace firedodo_d3d12_buffer_factory
{
    // One slot per arena buffer that grows, shrinks or is replaced by a compaction.
    enum class Slot : U32
    {
        StaticVertex = 0u,
        StaticIndex,
        RiggedBindVertex,
        RiggedIndex,
        SkinnedCurr,
        SkinnedPrev,
        RiggedCompactVertex,
        RiggedCompactIndex,
        Count
    };
    inline constexpr U32 kSlotCount = static_cast<U32>(Slot::Count);

    const char* slotName(Slot slot) noexcept;

    // The policy, pure functions:
    // An arena buffer of capBytes holding usedBytes gets its successor made at 80 % fill, unless
    // it already has the arena's largest size (maxBytes).
    bool shouldRequestSuccessor(U64 usedBytes, U64 capBytes, U64 maxBytes) noexcept;
    // A ready or queued buffer of haveBytes serves a request of wantBytes when it is at least
    // that large and at most maxBytes (0 = twice wantBytes).
    bool servesRequest(U64 haveBytes, U64 wantBytes, U64 maxBytes = 0u) noexcept;
    // A ready buffer nobody took is released after this many seconds.
    inline constexpr double kReadyExpirySeconds = 60.0;
    // The successor is only made while the arena grows: its used bytes rose within this many
    // seconds. An arena that stays at 80-99 % fill does not keep a spare buffer of its next size.
    inline constexpr double kSuccessorGrowthWindowSeconds = 20.0;
    bool successorWanted(U64 usedBytes, U64 capBytes, U64 maxBytes, double secondsSinceGrowth) noexcept;

    // Asks the worker for a DEFAULT-heap buffer of bytes (state COMMON, high residency priority)
    // for the slot. Never blocks. A ready or queued buffer that serves the request (see
    // servesRequest) is kept; any other ready buffer of the slot is released. Round 39: a spare
    // that serves the request becomes the slot's ready buffer instead, unless a creation that
    // serves it is already running; a queued creation it replaces is cancelled.
    void request(ID3D12Device* dev, Slot slot, U64 bytes, D3D12_RESOURCE_FLAGS flags, U64 maxBytes = 0u) noexcept;

    // Notes the arena's used bytes (for the growth window) and asks for its successor of
    // nextBytes when successorWanted.
    void requestSuccessor(
        ID3D12Device* dev,
        Slot slot,
        U64 usedBytes,
        U64 capBytes,
        U64 maxBytes,
        U64 nextBytes,
        D3D12_RESOURCE_FLAGS flags) noexcept;

    // True when the slot holds a ready buffer of dev and flags with minBytes..maxBytes.
    bool ready(ID3D12Device* dev, Slot slot, U64 minBytes, U64 maxBytes, D3D12_RESOURCE_FLAGS flags) noexcept;

    // Takes that ready buffer: the caller owns the reference and outBytes is its size.
    // Round 39: else the smallest spare of dev and flags with minBytes..maxBytes.
    // nullptr when there is no such buffer.
    ID3D12Resource* take(
        ID3D12Device* dev,
        Slot slot,
        U64 minBytes,
        U64 maxBytes,
        D3D12_RESOURCE_FLAGS flags,
        U64& outBytes) noexcept;

    // The render thread's device, noted every frame (a reference is held until releaseAll or
    // the next device), so the scene thread can ask for buffers without the cutover lock.
    void noteDevice(ID3D12Device* dev) noexcept;
    // request() and ready() on the noted device (nothing / false before one is noted).
    void requestOnCurrentDevice(Slot slot, U64 bytes, D3D12_RESOURCE_FLAGS flags, U64 maxBytes = 0u) noexcept;
    bool readyOnCurrentDevice(Slot slot, U64 minBytes, U64 maxBytes, D3D12_RESOURCE_FLAGS flags) noexcept;
    // Round 39: true when the slot's ready buffer or a spare of the noted device has flags and
    // minBytes..maxBytes, so request() would serve it from video memory already allocated.
    bool heldOnCurrentDevice(Slot slot, U64 minBytes, U64 maxBytes, D3D12_RESOURCE_FLAGS flags) noexcept;

    // A buffer of the slot was created on the calling thread because none was ready.
    void noteSyncCreate(Slot slot, U64 bytes, double ms) noexcept;

    // Round 39: spares. In the R38 club every rigged compaction made a new 763 MB buffer pair
    // (22 times in 12 minutes, up to 387 ms on the worker) and released the old pair, and the
    // arenas made 152 more buffers as they grew and shrank. An arena buffer the GPU has finished
    // with now becomes a spare instead of being released (offerSpare, from the deferred release
    // queue). request() and take() of any slot use the smallest spare of their device and flags
    // that serves them before the worker makes a buffer, so a compaction copies into the pair the
    // previous one left. Spares older than kSpareExpirySeconds, and the oldest beyond
    // kSpareCapBytes, are released on the worker. FIREDODO_D3D12_BUFFER_SPARES=0 at start turns
    // the spares off.
    inline constexpr U64 kSpareMinBytes = 16ull * 1024ull * 1024ull;
    inline constexpr U64 kSpareCapBytes = 1024ull * 1024ull * 1024ull;
    inline constexpr double kSpareExpirySeconds = 120.0;

    // A spare may join when it is kSpareMinBytes..kSpareCapBytes. Pure.
    bool spareSizeAccepted(U64 bytes) noexcept;

    // Round 40: prevent smaller growth slots (e.g. staticVb) from stealing the large compaction
    // spare (610 MB), keep total held memory (ready + spares) bounded so heldMB cannot grow to
    // 2.6 GB, and tighten the cap and expiry while DXGI VRAM is under pressure.
    inline constexpr U64 kTotalHeldCapBytes = 1280ull * 1024ull * 1024ull;
    inline constexpr U64 kPressuredTotalHeldCapBytes = 896ull * 1024ull * 1024ull;
    // Round 47: tighter cap when DXGI headroom is severely low (< 1280 MiB or heavy PCIe spill)
    // and post-drop cooldown to prevent the 610 MB + 207 MB ready-buffer create/drop ping-pong loop.
    inline constexpr U64 kSeverePressuredTotalHeldCapBytes = 512ull * 1024ull * 1024ull;
    inline constexpr U64 kCompactionPrioritySpareMinBytes = 256ull * 1024ull * 1024ull;
    inline constexpr double kPressuredSpareExpirySeconds = 30.0;
    inline constexpr double kPressuredReadyExpirySeconds = 20.0;
    inline constexpr double kPostDropSuccessorCooldownSeconds = 30.0;
    // Round 48: protect freshly pre-created ready buffers belonging to actively growing slots
    // (>= 88% full and grown within 12 s) from premature severe-pressure eviction so a 792 MB
    // staticVb / 336 MB staticIb cannot be dropped seconds before overflow forces a sync create.
    inline constexpr double kActiveGrowthReadyProtectMaxAgeSeconds = 20.0;
    inline constexpr double kActiveGrowthRecentWindowSeconds = 12.0;

    // Upper spare size that slot may claim for a request of wantBytes (bounded by maxBytes;
    // 0 = twice wantBytes). Compaction slots may use the full window; growth slots only claim
    // large (>= kCompactionPrioritySpareMinBytes) spares within +25% of wantBytes. Pure.
    U64 spareMaxBytesForSlot(Slot slot, U64 wantBytes, U64 maxBytes = 0u) noexcept;
    // Total held memory cap (ready buffers + spares combined) for the current VRAM pressure state. Pure.
    U64 totalHeldCapBytes(bool vramPressured) noexcept;
    // Round 47: gates growth-slot successor pre-allocation under VRAM pressure (>= 90% fill) and
    // blocks immediate drop->recreate thrashing after an unused ready buffer was evicted/expired. Pure.
    bool successorAllowedByPressureAndCooldown(
        bool vramPressured,
        U64 usedBytes,
        U64 capBytes,
        bool hadPriorDrop,
        double secondsSinceDrop,
        U64 lastDroppedUsedBytes) noexcept;
    // Round 48: returns true when a ready buffer belongs to an actively growing slot close to
    // overflow and should be spared from severe-pressure eviction (while spares and idle ready
    // buffers are still evicted immediately). Pure.
    bool readyBufferProtectedFromSevereEvict(
        double readyAgeSec,
        double secondsSinceGrowth,
        U64 usedBytes,
        U64 capBytes) noexcept;
    // Notes whether DXGI VRAM is currently under pressure; enforces tighter held cap when active.
    void noteVramPressure(bool pressured) noexcept;
    // Round 47: notes severe VRAM pressure (local headroom < 1280 MiB or heavy non-local spill).
    void noteSevereVramPressure(bool severe) noexcept;

    // Takes res as a spare: a DEFAULT-heap buffer of dev that the GPU no longer uses and that
    // nobody else references. true = the factory holds the caller's reference now; false = the
    // caller still holds it (not a DEFAULT-heap buffer, a size spareSizeAccepted refuses, dev is
    // not the device noteDevice named, or no worker). releaseAll forgets the device, so nothing
    // retired during teardown keeps the old device alive.
    bool offerSpare(ID3D12Device* dev, ID3D12Resource* res) noexcept;

    // Round 39: releases obj on the worker; bytes is its size for the [D3D12BufferFactory] line.
    // false = the caller still holds the reference and releases it itself (also from releaseAll
    // until the next noteDevice).
    bool releaseOnWorker(IUnknown* obj, U64 bytes) noexcept;

    // Releases every ready buffer and stops the worker (device teardown). A later request
    // starts a new worker.
    void releaseAll() noexcept;

    // Round 42: exact ready + spares VRAM snapshot for [D3D12MemoryTelemetry].
    struct HeldBreakdown
    {
        U64 readyBytes = 0u;
        U64 spareBytes = 0u;
        U32 spareCount = 0u;
    };
    HeldBreakdown queryHeldBreakdown() noexcept;

    // Round 42 (B1): opt-in residency priority demotion for parked spares
    // (FIREDODO_D3D12_SPARE_LOW_PRIORITY=1/low or normal; default KeepHigh for A/B).
    enum class SpareResidencyMode : U8
    {
        KeepHigh = 0u,
        DemoteNormal = 1u,
        DemoteLow = 2u
    };
    SpareResidencyMode parseSpareResidencyMode(const char* raw) noexcept;
    SpareResidencyMode activeSpareResidencyMode() noexcept;

    // [D3D12BufferFactory] line at most every 10 s when a slot had activity.
    void logIfDue() noexcept;
} // namespace firedodo_d3d12_buffer_factory
