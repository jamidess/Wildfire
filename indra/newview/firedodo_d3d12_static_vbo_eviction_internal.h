// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Standalone cold CPU-VBO eviction coordinator and GPU-to-GPU StaticArena compaction module.
// Filename intentionally ends with `_internal.h` (excluded from FIREDODO_VIEWER_HEADER_ABI_ID
// in scripts/firedodo_source_id.py). Include ONLY from `.cpp` translation units, NEVER from
// public/global viewer headers. Keeps zero SL/D3D12 header dependencies so standalone CPU unit
// tests can compile `firedodo_d3d12_static_vbo_eviction.cpp` directly with /W4 /WX /std:c++20.

class LLVertexBuffer;
class LLSpatialGroup;

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12Fence;
struct ID3D12Resource;
struct ID3D12CommandAllocator;
struct ID3D12GraphicsCommandList;

// Flat C++-linkage hooks used across translation units without widening global headers.
void firedodoUnregisterSpatialGroupColdVboOwner(const LLSpatialGroup* group) noexcept;
void firedodoUnregisterColdVboDestroyed(const LLVertexBuffer* vb) noexcept;
bool firedodoRequestRebuildForColdEvictedVbo(const LLVertexBuffer* vb) noexcept;
bool firedodoIsColdCpuVboEvictionEnabled() noexcept;

namespace firedodo_static_vbo_eviction
{
// ---------------------------------------------------------------------------
// 1. Killswitch & Pin Reason Bitmask (mirrors LLVertexBuffer::ColdEvictPinReason)
// ---------------------------------------------------------------------------
inline constexpr std::uint32_t kPinNone           = 0u;
inline constexpr std::uint32_t kPinGeneric        = 1u << 0u;
inline constexpr std::uint32_t kPinUiPass         = 1u << 1u;
inline constexpr std::uint32_t kPinRigged         = 1u << 2u;
inline constexpr std::uint32_t kPinDynamic        = 1u << 3u;
inline constexpr std::uint32_t kPinBridge         = 1u << 4u;
inline constexpr std::uint32_t kPinSelected       = 1u << 5u;
inline constexpr std::uint32_t kPinWaterExclusion = 1u << 6u;
inline constexpr std::uint32_t kPinTexMat         = 1u << 7u;
inline constexpr std::uint32_t kPinHiddenVerts    = 1u << 8u;
inline constexpr std::uint32_t kPinPartialCover   = 1u << 9u;
inline constexpr std::uint32_t kPinMutated        = 1u << 10u;
inline constexpr std::uint32_t kPinDeviceLoss     = 1u << 11u;
inline constexpr std::uint32_t kPinMissRebuild    = 1u << 12u;

inline constexpr std::uint64_t kDefaultMinColdFrames = 180u;

// Default ON once all three documented leaks are closed; opt out via FIREDODO_D3D12_COLD_CPU_VBO_EVICT=0.
bool parseColdEvictEnvValue(const char* rawValue) noexcept;
bool isColdCpuVboEvictionEnabled() noexcept;
// Test-only override: -1 = read env/default, 0 = force disabled, 1 = force enabled.
void setColdCpuVboEvictionOverrideForTest(int overrideMode) noexcept;

// ---------------------------------------------------------------------------
// 2. Eligibility Evaluation & Exact Vertex-Range Coverage Union
// ---------------------------------------------------------------------------
struct VertexRange
{
    std::uint32_t start = 0u; // inclusive vertex index
    std::uint32_t end = 0u;   // inclusive vertex index
};

// Computes the exact number of distinct vertices in [0, vboNumVerts) covered by the
// union of inclusive intervals [start, end]. Overlapping ranges are deduplicated so
// duplicate/variant slices can never fake 100% coverage.
std::uint32_t computeUniqueCoveredVerts(
    const VertexRange* ranges,
    std::size_t rangeCount,
    std::uint32_t vboNumVerts) noexcept;

enum class EvictionRejectReason : std::uint32_t
{
    Eligible = 0u,
    KillswitchDisabled,
    NullVbo,
    Pinned,
    AlreadyEvicted,
    HasPendingMap,
    ZeroGeometry,
    DynamicOrActive,
    Rigged,
    UiPass,
    SpatialBridge,
    Selected,
    WaterExclusion,
    TextureMatrix,
    HiddenVerts,
    NonVolumePartition,
    MissingOwnerGroup,
    NotResidentInCurrentArena,
    LocalVertsNotReleased,
    PartialSliceCoverage,
    TooWarmMinColdFrames,
};

struct VboEvictionCandidateInfo
{
    bool hasValidVbo = false;
    bool alreadyColdEvicted = false;
    bool hasPendingMap = false;
    std::uint32_t pinnedReasonMask = 0u;
    std::uint32_t vboNumVerts = 0u;
    std::uint32_t vboNumIndices = 0u;
    bool isDynamicOrActive = false;
    bool isRigged = false;
    bool isUiPass = false;
    bool isSpatialBridge = false;
    bool isSelected = false;
    bool isWaterExclusion = false;
    bool hasTextureMatrix = false;
    bool hasHiddenVerts = false;
    bool isVolumePartition = false;
    bool hasOwningSpatialGroup = false;
    bool allSlicesInCurrentArenaGen = false;
    bool allSlicesReleasedLocalVerts = false;
    std::uint32_t coveredResidentVerts = 0u;
    std::uint64_t residentSinceFrame = 0u;
    std::uint64_t currentFrame = 0u;
    std::uint64_t minColdFrames = kDefaultMinColdFrames;
};

EvictionRejectReason evaluateVboEvictionEligibility(
    const VboEvictionCandidateInfo& info,
    bool killswitchEnabled = true) noexcept;

// ---------------------------------------------------------------------------
// 3. Canonical Rebuild Registry (coldEvictedVbo -> LLSpatialGroup*) & Telemetry
// ---------------------------------------------------------------------------
struct StaticVboEvictionTelemetry
{
    std::uint64_t coldZeroFillRehydrations = 0u;
    std::uint64_t canonicalRebuildRequestsTotal = 0u;
    std::uint64_t canonicalRebuildDeviceLossTotal = 0u;
    std::uint64_t canonicalRebuildSliceMissTotal = 0u;
    std::uint64_t canonicalRebuildUnmatchedTotal = 0u;
    std::uint64_t gpuCompactionsAttempted = 0u;
    std::uint64_t gpuCompactionsSucceeded = 0u;
    std::uint64_t gpuCompactionsFallbackReset = 0u;
    std::uint64_t gpuCompactionVertSpansCopied = 0u;
    std::uint64_t gpuCompactionIdxSpansCopied = 0u;
    std::uint64_t gpuCompactionBytesReclaimed = 0u;
    std::uint64_t trackedVboOwnerCount = 0u;
    std::uint64_t trackedColdEvictedCount = 0u;
};

using SpatialGroupRebuildFn = void (*)(LLSpatialGroup* group, const LLVertexBuffer* triggerVb) noexcept;
using PinVboFn = void (*)(const LLVertexBuffer* vb, std::uint32_t reasonMask) noexcept;

struct TrackedStaticVboRecord
{
    LLSpatialGroup* ownerGroup = nullptr;
    std::uint64_t vboSerial = 0u;
    std::uint32_t vboEpoch = 0u;
    std::uint64_t arenaGeneration = 0u;
    std::uint32_t vboNumVerts = 0u;
    std::uint32_t coveredVerts = 0u;
    std::uint64_t registeredFrame = 0u;
    bool fullCoverage = false;
    bool coldEvicted = false;
};

class StaticVboEvictionCoordinator
{
public:
    StaticVboEvictionCoordinator() noexcept;
    ~StaticVboEvictionCoordinator() noexcept;

    StaticVboEvictionCoordinator(const StaticVboEvictionCoordinator&) = delete;
    StaticVboEvictionCoordinator& operator=(const StaticVboEvictionCoordinator&) = delete;

    void setCallbacks(SpatialGroupRebuildFn rebuildFn, PinVboFn pinFn) noexcept;

    // Registers a pure static PARTITION_VOLUME non-bridge VBO and its owning LLSpatialGroup*.
    // Returns true iff coveredResidentVerts == vboNumVerts (100% coverage) and ownerGroup != nullptr.
    bool registerStaticVolumeVbo(
        const LLVertexBuffer* vb,
        LLSpatialGroup* ownerGroup,
        std::uint64_t vboSerial,
        std::uint32_t vboEpoch,
        std::uint64_t arenaGeneration,
        std::uint32_t vboNumVerts,
        const VertexRange* residentRanges,
        std::size_t residentRangeCount,
        std::uint64_t frameIndex) noexcept;

    bool isRegisteredFullCoverageStaticVbo(
        const LLVertexBuffer* vb,
        std::uint64_t expectedArenaGeneration) const noexcept;

    bool queryTrackedVbo(
        const LLVertexBuffer* vb,
        TrackedStaticVboRecord& outRecord) const noexcept;

    void noteVboColdEvicted(const LLVertexBuffer* vb) noexcept;
    void noteVboRebuiltOrUnEvicted(const LLVertexBuffer* vb) noexcept;

    // Advances tracked arenaGeneration from oldGeneration -> newGeneration after lossless
    // GPU-to-GPU CopyBufferRegion compaction so surviving cold-evicted VBOs stay valid.
    std::size_t noteArenaGenerationCompacted(
        std::uint64_t oldGeneration,
        std::uint64_t newGeneration) noexcept;

    // Safe lifetime cleanup called from ~LLVertexBuffer and ~LLSpatialGroup (zero dangling ptrs).
    void unregisterVbo(const LLVertexBuffer* vb) noexcept;
    void unregisterSpatialGroup(const LLSpatialGroup* group) noexcept;

    LLSpatialGroup* lookupOwnerGroup(const LLVertexBuffer* vb) const noexcept;

    // Leak #3 recovery: pins vb and invokes registered SpatialGroupRebuildFn outside internal lock.
    bool requestCanonicalRebuildForVbo(
        const LLVertexBuffer* vb,
        bool isDeviceLoss = false) noexcept;

    bool requestCanonicalRebuildForVboSerialIfColdEvicted(
        std::uint64_t vboSerial) noexcept;

    // Device-loss / full-reset recovery: pins all currently cold-evicted VBOs and requests
    // canonical REBUILD_ALL | GEOM_DIRTY once per unique live owning LLSpatialGroup*.
    std::size_t requestCanonicalRebuildAllColdEvictedForDeviceLoss() noexcept;

    std::size_t trackedVboCount() const noexcept;
    std::size_t trackedColdEvictedCount() const noexcept;

    void resetForTest() noexcept;

private:
    struct Impl;
    Impl* mImpl = nullptr;
};

StaticVboEvictionCoordinator& globalCoordinator() noexcept;

void noteColdZeroFillRehydration() noexcept;
std::uint64_t coldZeroFillRehydrations() noexcept;
void noteGpuCompactionStats(
    bool succeeded,
    std::size_t vertSpansCopied,
    std::size_t idxSpansCopied,
    std::uint64_t bytesReclaimed) noexcept;
StaticVboEvictionTelemetry queryTelemetry() noexcept;
void resetTelemetryForTest() noexcept;

// ---------------------------------------------------------------------------
// 4. GPU-to-GPU StaticArena Span Compaction Planner & D3D12 CopyBufferRegion Executor
// ---------------------------------------------------------------------------
struct StaticArenaLiveSliceInput
{
    std::uint64_t sliceKey = 0u;
    std::uint32_t oldBaseVert = 0u;
    std::uint32_t vertCount = 0u;
    std::uint32_t oldFirstIdx = 0u;
    std::uint32_t idxCount = 0u;
};

struct StaticArenaGpuCopyRegion
{
    std::uint32_t srcElementOffset = 0u;
    std::uint32_t dstElementOffset = 0u;
    std::uint32_t elementCount = 0u;
};

struct StaticArenaSliceRemap
{
    std::uint64_t sliceKey = 0u;
    std::uint32_t newBaseVert = 0u;
    std::uint32_t newFirstIdx = 0u;
};

// Capacity of a compacted arena buffer: 1.5x the live bytes, at least minFloorBytes when that is
// 16 MiB or more (else 64 KiB), rounded up. Round 37: also the bind copy estimate (slice cache).
std::uint64_t computeCompactArenaCapacityBytes(std::uint64_t requiredBytes, std::uint64_t minFloorBytes) noexcept;

// Round 38: that capacity clamped to the arena's largest useful size (maxBytes rounded up to
// 64 KiB), never below requiredBytes rounded up to 64 KiB. In the R37 club a bind copy of
// 8.6-9.6M live vertices made 752-1088 MB of buffers for an arena of at most 800 MB.
std::uint64_t clampCompactArenaCapacityBytes(
    std::uint64_t capacityBytes, std::uint64_t maxBytes, std::uint64_t requiredBytes) noexcept;

struct StaticArenaCompactPlan
{
    bool valid = false;
    std::uint32_t compactedVerts = 0u;
    std::uint32_t compactedIndices = 0u;
    std::uint32_t newVbCapBytes = 0u;
    std::uint32_t newIbCapBytes = 0u;
    std::vector<StaticArenaGpuCopyRegion> vertCopies;
    std::vector<StaticArenaGpuCopyRegion> idxCopies;
    std::vector<StaticArenaSliceRemap> sliceRemaps;
};

// Builds a coalesced, overlap-free GPU-to-GPU CopyBufferRegion compaction plan from live
// StaticArena spans. Independent VB/IB sorting maximizes contiguous DMA copy coalescing.
StaticArenaCompactPlan buildStaticArenaCompactPlan(
    const StaticArenaLiveSliceInput* liveSlices,
    std::size_t liveSliceCount,
    std::uint32_t oldUploadedVerts,
    std::uint32_t oldUploadedIndices,
    std::uint32_t vertexStrideBytes,
    std::uint32_t indexStrideBytes,
    std::uint32_t maxArenaVerts,
    std::uint32_t maxArenaIndices) noexcept;

struct StaticArenaGpuCompactDeviceContext
{
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12Fence* fence = nullptr;
    std::uint64_t* ioFenceValue = nullptr;
    ID3D12Resource* oldVb = nullptr;
    std::uint32_t oldVbCapBytes = 0u;
    ID3D12Resource* oldIb = nullptr;
    std::uint32_t oldIbCapBytes = 0u;
    std::uint32_t vertexStrideBytes = 0u;
    std::uint32_t indexStrideBytes = 0u;
    // Round 57: when true, copies compacted data back into oldVb/oldIb in-place (for reserved tiled static arenas).
    bool copyBackInPlace = false;
    // Round 58 (Gap G13): optional 12 B position-only static shadow VB compacted in the same GPU command list.
    ID3D12Resource* oldPosVb = nullptr;
    std::uint32_t oldPosVbCapBytes = 0u;
    std::uint32_t posVertexStrideBytes = 12u;
};

struct StaticArenaGpuCompactResult
{
    bool succeeded = false;
    bool submissionUnfenced = false;
    ID3D12Resource* newVb = nullptr;
    std::uint32_t newVbCapBytes = 0u;
    ID3D12Resource* newIb = nullptr;
    std::uint32_t newIbCapBytes = 0u;
    ID3D12Resource* newPosVb = nullptr;
    std::uint32_t newPosVbCapBytes = 0u;
    std::uint64_t retireFenceValue = 0u;
    ID3D12CommandAllocator* transientCmdAlloc = nullptr;
    ID3D12GraphicsCommandList* transientCmdList = nullptr;
};

// Allocates compact DEFAULT-heap VB/IB buffers, records CopyBufferRegion commands from
// oldVb/oldIb -> newVb/newIb with read-state barriers, executes on ctx.queue, and signals
// ctx.fence without stalling the CPU. Caller commits newVb/newIb and pushes oldVb, oldIb,
// transientCmdList, and transientCmdAlloc onto its fence-deferred release queue.
StaticArenaGpuCompactResult executeStaticArenaGpuCompaction(
    const StaticArenaGpuCompactDeviceContext& ctx,
    const StaticArenaCompactPlan& plan) noexcept;

} // namespace firedodo_static_vbo_eviction
