// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rigged_async_pack_internal.h
 * @brief Standalone asynchronous background GpuRiggedBindVertex64 + index packing module for Step-2bAv.
 *
 * Internal header (filename intentionally ends with `_internal.h` so scripts/firedodo_source_id.py
 * excludes it from FIREDODO_VIEWER_HEADER_ABI_ID). Include ONLY from `.cpp` translation units,
 * NEVER from public/global viewer headers. Keeps zero SL/OpenGL/D3D12 header dependencies so
 * standalone CPU unit and stress tests can compile `firedodo_d3d12_rigged_async_pack.cpp` directly.
 */

#ifndef FIREDODO_D3D12_RIGGED_ASYNC_PACK_INTERNAL_H
#define FIREDODO_D3D12_RIGGED_ASYNC_PACK_INTERNAL_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace firedodo_rigged_async_pack
{
    // Exact binary layout match for ::FiredodoSwapRiggedBindVertex64 (64 bytes).
    struct RiggedBindVertex64
    {
        float pos[3];
        std::uint32_t colorPacked;
        float norm[3];
        std::uint32_t jointsPacked;
        float uv[2];
        std::uint32_t pad[2];
        float weights[4];
    };
    static_assert(sizeof(RiggedBindVertex64) == 64u, "RiggedBindVertex64 must be 64 bytes");

    struct RiggedJointBindBox
    {
        std::uint8_t jointIdx = 0u;
        std::array<float, 3> minP{0.0f, 0.0f, 0.0f};
        std::array<float, 3> maxP{0.0f, 0.0f, 0.0f};
    };

    struct RiggedSubBatchRange
    {
        std::uint32_t texIndex = 0u;
        std::uint32_t firstIndexInSlice = 0u;
        std::uint32_t indexCount = 0u;
    };

    struct HiddenVertRange
    {
        std::uint32_t vStart = 0u;
        std::uint32_t vEnd = 0u;
    };

    struct RiggedUvTransformParams
    {
        bool hasGltfBaseColorTransform = false;
        float scaleU = 1.0f;
        float scaleV = 1.0f;
        float offsetU = 0.0f;
        float offsetV = 0.0f;
        float rot = 0.0f;
        float cosR = 1.0f;
        float sinR = 0.0f;
        bool trigPrecomputed = false;
    };

    // Complete topology + transform identity verified before committing any async-packed slice.
    struct RiggedSliceIdentity
    {
        std::uint64_t sliceKey = 0u;
        std::uint64_t vboSerial = 0u;
        std::uint32_t vboEpoch = 0u;
        std::uint64_t skinHash = 0u;
        std::uint64_t contentHash = 0u;
        std::uint64_t uvXformHash = 0u;
        std::uint32_t vStart = 0u;
        std::uint32_t vCount = 0u;
        std::uint32_t iOffset = 0u;
        std::uint32_t iCount = 0u;
        std::uint32_t skinPaletteCount = 0u;
        std::uint32_t numTexList = 0u;
        bool vertexAlphaFlag = false;
        bool hasMapTexIndexFlag = false;
        bool forceCleanUnlitNormals = false;

        bool operator==(const RiggedSliceIdentity& o) const noexcept = default;
    };

    // Non-owning view of raw source streams for zero-copy sync packing or snapshotting into
    // ImmutableRiggedSourceSlice. All vertex pointers start at vertex `vStart` (length `vCount`);
    // index pointers start at index `iOffset` (length `iCount`).
    struct RawRiggedSourceView
    {
        RiggedSliceIdentity identity{};
        RiggedUvTransformParams uvXform{};
        const float* pos4 = nullptr;        // required: vCount * 4 floats (w holds raw U32 texIdx when hasMapTexIndexFlag)
        const float* norm4 = nullptr;       // optional: vCount * 4 floats (xyz used; nullptr or forceCleanUnlitNormals -> (0,0,1))
        const float* uv2 = nullptr;         // optional: vCount * 2 floats
        const std::uint8_t* color4 = nullptr; // optional: vCount * 4 uint8 (RGBA)
        const float* weight4 = nullptr;     // required: vCount * 4 floats (packed SL joint.weight)
        const float* tangent4 = nullptr;    // optional: vCount * 4 floats (copied into snapshot if provided; reserved)
        const std::uint16_t* indices16 = nullptr; // either indices16 or indices32 required: iCount entries
        const std::uint32_t* indices32 = nullptr;
        const HiddenVertRange* hiddenVertRanges = nullptr;
        std::size_t hiddenVertRangeCount = 0u;
        std::uint32_t callerMxcsr = 0u;
        bool hasCallerMxcsr = false;
    };

    // Reusable bounded slab pool so steady-state cold-slice snapshots avoid repeated OS heap churn.
    class RiggedSourceSlabPool;

    // Self-contained immutable snapshot of a single rigged slice's raw streams.
    // Background workers read ONLY from this object and NEVER touch any live LLVertexBuffer*.
    class ImmutableRiggedSourceSlice
    {
    public:
        ImmutableRiggedSourceSlice() noexcept = default;
        ~ImmutableRiggedSourceSlice() noexcept;

        ImmutableRiggedSourceSlice(const ImmutableRiggedSourceSlice&) = delete;
        ImmutableRiggedSourceSlice& operator=(const ImmutableRiggedSourceSlice&) = delete;
        ImmutableRiggedSourceSlice(ImmutableRiggedSourceSlice&&) = delete;
        ImmutableRiggedSourceSlice& operator=(ImmutableRiggedSourceSlice&&) = delete;

        static std::shared_ptr<ImmutableRiggedSourceSlice> createFromView(
            const RawRiggedSourceView& view,
            const std::shared_ptr<RiggedSourceSlabPool>& slabPool = nullptr);

        const RiggedSliceIdentity& identity() const noexcept { return mIdentity; }
        const RiggedUvTransformParams& uvXform() const noexcept { return mUvXform; }
        std::uint32_t callerMxcsr() const noexcept { return mCallerMxcsr; }
        bool hasCallerMxcsr() const noexcept { return mHasCallerMxcsr; }

        const float* pos4() const noexcept;
        const float* norm4() const noexcept;
        const float* uv2() const noexcept;
        const std::uint8_t* color4() const noexcept;
        const float* weight4() const noexcept;
        const float* tangent4() const noexcept;
        const std::uint16_t* indices16() const noexcept;
        const std::uint32_t* indices32() const noexcept;
        const std::vector<HiddenVertRange>& hiddenVertRanges() const noexcept { return mHiddenVertRanges; }
        std::size_t slabByteSize() const noexcept { return mSlabBytesUsed; }

        RawRiggedSourceView asSourceView() const noexcept;

    private:
        friend class RiggedSourceSlabPool;

        RiggedSliceIdentity mIdentity{};
        RiggedUvTransformParams mUvXform{};
        std::uint32_t mCallerMxcsr = 0u;
        bool mHasCallerMxcsr = false;

        std::weak_ptr<RiggedSourceSlabPool> mOwnerPool;
        std::vector<std::uint8_t> mSlab;
        std::size_t mSlabBytesUsed = 0u;

        static constexpr std::size_t kInvalidOffset = ~std::size_t{0u};
        std::size_t mPosOffset = kInvalidOffset;
        std::size_t mNormOffset = kInvalidOffset;
        std::size_t mUvOffset = kInvalidOffset;
        std::size_t mColorOffset = kInvalidOffset;
        std::size_t mWeightOffset = kInvalidOffset;
        std::size_t mTangentOffset = kInvalidOffset;
        std::size_t mIndices16Offset = kInvalidOffset;
        std::size_t mIndices32Offset = kInvalidOffset;

        std::vector<HiddenVertRange> mHiddenVertRanges;
    };

    struct PackedRiggedSliceResult
    {
        RiggedSliceIdentity identity{};
        std::vector<RiggedBindVertex64> bindVerts;
        std::vector<std::uint32_t> indices;
        std::vector<RiggedJointBindBox> jointBindBoxes;
        std::vector<RiggedSubBatchRange> subBatches;
        std::uint8_t maxVertAlpha = 255u;
        bool valid = false;
    };

    // Optional parallel-for hook used only by the synchronous fallback path on large slices.
    using ParallelForFn = void (*)(void* ctx, std::size_t jobCount, void (*body)(void* bodyCtx, std::size_t jobIdx), void* bodyCtx);

    // Pure CPU packing kernel: packs directly into caller-provided output buffers (zero extra copy
    // for direct-delta sync builds) or into PackedRiggedSliceResult.
    // Sync and async paths share this exact kernel for bit-identical outputs.
    bool packRiggedSliceToBuffers(
        const RawRiggedSourceView& view,
        RiggedBindVertex64* dstBindVerts,
        std::vector<std::uint32_t>& outIndices,
        std::size_t outIndicesWriteOffset,
        std::uint32_t& outEmittedIndexCount,
        std::vector<RiggedJointBindBox>& outJointBindBoxes,
        std::vector<RiggedSubBatchRange>& outSubBatches,
        std::uint8_t& outMaxVertAlpha,
        ParallelForFn parallelFor = nullptr,
        void* parallelForCtx = nullptr) noexcept;

    bool packRiggedSliceSync(
        const RawRiggedSourceView& view,
        PackedRiggedSliceResult& outResult,
        ParallelForFn parallelFor = nullptr,
        void* parallelForCtx = nullptr) noexcept;

    bool packImmutableRiggedSlice(
        const ImmutableRiggedSourceSlice& src,
        PackedRiggedSliceResult& outResult) noexcept;

    // Runtime mode policy:
    // - FIREDODO_D3D12_ASYNC_RIGGED_PACK=0 -> always sync fallback
    // - FIREDODO_D3D12_FORCE_ASYNC_RIGGED_PACK=1 or FIREDODO_D3D12_ASYNC_RIGGED_PACK=1
    //   -> force async on remote avatars (even in headless/offline GPU gates)
    // - unset -> async enabled in live interactive 3D mode (sync when headless/probe/snapshot)
    enum class AsyncPackEnvOverride : std::uint8_t
    {
        Default = 0u,
        ForceDisabled = 1u,
        ForceEnabled = 2u
    };

    AsyncPackEnvOverride parseAsyncRiggedPackEnv(const char* envValue) noexcept;
    AsyncPackEnvOverride parseAsyncRiggedPackEnvPair(
        const char* asyncEnvValue,
        const char* forceAsyncEnvValue) noexcept;
    AsyncPackEnvOverride queryAsyncRiggedPackEnvOverride() noexcept;
    bool shouldUseAsyncRiggedPack(
        bool isHeadlessClient,
        bool isSelfAvatar,
        bool isDeterministicProbeOrSnapshot,
        AsyncPackEnvOverride envOverride) noexcept;

    // Explicit per-avatar Impostor -> 3D async transition phase tracked separately from
    // CrowdAvatarImpostorRecord::wasImpostorMode so resumeD3D12Avatar3D() fires ONCE on
    // policy transition and already-3D avatars are never torn down to stale 2D billboards.
    enum class ImpostorTransitionPhase : std::uint8_t
    {
        None = 0u,
        WakeHold = 1u,
        PendingDiscovery = 2u,
        PackingOrCommitting = 3u
    };

    // Per-avatar atomic batch tracked across frames N -> N+1/N+2.
    struct AsyncSliceJob
    {
        RiggedSliceIdentity identity{};
        PackedRiggedSliceResult result{};
        std::atomic<bool> completed{false};
        std::atomic<bool> cancelled{false};
        bool consumed = false;
    };

    struct AvatarAsyncPackBatch
    {
        std::uint32_t avatarLocalId = 0u;
        std::uint64_t arenaGeneration = 0u;
        std::uint64_t cancelEpoch = 0u;
        std::uint32_t createdFrame = 0u;
        std::uint32_t lastSeenFrame = 0u;
        std::uint32_t commitStartedFrame = 0u;
        std::uint32_t commitAdmittedFrame = 0u;
        bool commitStarted = false;
        bool commitAdmitted = false;
        std::uint32_t totalSlices = 0u;
        std::uint64_t estimatedVerts = 0u;
        std::uint64_t estimatedIndices = 0u;
        bool sealed = false;
        std::atomic<std::uint32_t> completedSlices{0u};
        std::atomic<bool> cancelled{false};

        bool isReadyAtomic() const noexcept
        {
            return sealed &&
                   totalSlices > 0u &&
                   !cancelled.load(std::memory_order_acquire) &&
                   completedSlices.load(std::memory_order_acquire) == totalSlices;
        }
    };

    enum class AsyncSliceAction : std::uint8_t
    {
        FallbackSync = 0u,     // Caller must pack synchronously (shutdown, invalid input, or late extra slice mid-commit)
        EnqueuedPending = 1u,  // Newly snapshotted and enqueued onto background workers; caller must defer 3D emit
        InFlightPending = 2u,  // Already queued/packing (or ready but deferred by upload cap); caller must defer 3D emit
        ReadyCommitted = 3u    // Entire avatar batch is ready and identity matched; outResult holds pre-packed slice
    };

    struct AsyncPackStats
    {
        std::uint64_t slicesEnqueued = 0u;
        std::uint64_t slicesPackedByWorkers = 0u;
        std::uint64_t slicesCommitted = 0u;
        std::uint64_t staleDiscardsAndRequeues = 0u;
        std::uint64_t batchesCancelled = 0u;
        std::uint64_t slabPoolHits = 0u;
        std::uint64_t slabPoolMisses = 0u;
        std::uint64_t activeBatches = 0u;
    };

    class RiggedAsyncPacker
    {
    public:
        static RiggedAsyncPacker& instance() noexcept;

        explicit RiggedAsyncPacker(std::uint32_t requestedWorkers = 0u) noexcept;
        ~RiggedAsyncPacker() noexcept;

        RiggedAsyncPacker(const RiggedAsyncPacker&) = delete;
        RiggedAsyncPacker& operator=(const RiggedAsyncPacker&) = delete;

        // Primary per-slice entry point called from Step-2bAv on a cold miss (!rTopologyValid).
        // `canAdmitCommit` (optional): called ONLY when the avatar's entire batch is ready and
        // commit has not yet started on this frame; returning false keeps the ready batch intact
        // for the next frame without consuming or repacking.
        // `fallbackSyncOnReadyMismatch`: when true (admitted 3D commit frame whose Step-2a
        // unrigged attachments already emitted), a surprise late identity mismatch or extra slice
        // falls back to sync for just that slice instead of tearing the avatar back to 2D.
        AsyncSliceAction tryConsumeOrEnqueueSlice(
            std::uint32_t avatarLocalId,
            const RawRiggedSourceView& sourceView,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum,
            PackedRiggedSliceResult& outResult,
            bool (*canAdmitCommit)(void* ctx, std::uint32_t estVerts, std::uint32_t estIndices) noexcept = nullptr,
            void* canAdmitCtx = nullptr,
            bool fallbackSyncOnReadyMismatch = false) noexcept;

        // Per-avatar Impostor -> 3D async transition tracking (decoupled from policy wasImpostorMode).
        void beginImpostorTransition(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum,
            bool wakeHoldOneFrame = false) noexcept;

        ImpostorTransitionPhase transitionPhase(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum) noexcept;

        bool isInImpostorTransition(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration) const noexcept;

        // Lock-free fast check: true if any avatar currently has an active transition or async batch.
        bool hasAnyActiveTransitionOrBatch() const noexcept;

        void cancelAvatarTransition(std::uint32_t avatarLocalId) noexcept;

        // Returns true if `avatarLocalId` currently has any live batch (pending OR ready)
        // for `arenaGeneration`.
        bool hasActiveBatch(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration) const noexcept;

        // Returns true if `avatarLocalId` currently has an incomplete (or unsealed) async batch
        // for `arenaGeneration`, so Step-2a keeps the avatar on its existing complete 2D impostor.
        bool hasPendingBatch(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum) noexcept;

        // Returns true if `avatarLocalId` has a sealed, 100% completed batch ready to commit.
        bool isBatchReady(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration) const noexcept;

        // Queries the ready batch's aggregate vertex and index totals for pre-Step-2a admission.
        bool getReadyBatchTotals(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::uint32_t& outEstVerts,
            std::uint32_t& outEstIndices) const noexcept;

        // Marks a ready batch admitted for 3D commit on `frameNum` (pre-Step-2a), so endFrame()
        // retires it even if a slice in the batch was detached before Step-2bAv ran.
        void markCommitAdmittedForFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) noexcept;

        // Returns true if `avatarLocalId` has a pre-admitted or active async commit batch for `frameNum`.
        bool isCommitAdmittedForFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) const noexcept;

        // Background-worker slice packing for impostor bakes (`sBakeRedirect.active && suppressMainScene`)
        // WITHOUT entering mBatches/mTransitions or triggering main-scene lockstep deferral compaction.
        AsyncSliceAction tryConsumeOrEnqueueBakeSlice(
            std::uint32_t avatarLocalId,
            const RawRiggedSourceView& sourceView,
            std::uint64_t arenaGeneration,
            std::uint32_t frameNum,
            PackedRiggedSliceResult& outResult,
            bool (*canAdmitSlice)(void* ctx, std::uint32_t estVerts, std::uint32_t estIndices) noexcept = nullptr,
            void* canAdmitCtx = nullptr) noexcept;

        // Restores a slice that was consumed from a ready batch but failed GPU arena allocation,
        // so endFrame() preserves the uncommitted portion of the batch without re-packing.
        bool unconsumeReadySlice(
            std::uint32_t avatarLocalId,
            std::uint64_t sliceKey,
            PackedRiggedSliceResult&& packedSlice) noexcept;

        // Returns true if `avatarLocalId` had any slice deferred (EnqueuedPending/InFlightPending)
        // or failed commit admission/arena allocation on `frameNum`, so Step-2bAv can keep the
        // avatar on its complete 2D impostor with zero half-3D.
        bool wasAvatarDeferredThisFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) const noexcept;

        // Marks `avatarLocalId` deferred on `frameNum` (e.g. if a sibling slice failed GPU arena
        // allocation or upload admission) so post-harvest lockstep compaction strips all partial draws.
        void markAvatarDeferredThisFrame(
            std::uint32_t avatarLocalId,
            std::uint32_t frameNum) noexcept;

        // Copies all remote avatar IDs deferred on `frameNum` for post-harvest lockstep compaction.
        void copyDeferredAvatarsForFrame(
            std::uint32_t frameNum,
            std::vector<std::uint32_t>& outAvatarIds) const noexcept;

        // Atomically takes all packed slices of a ready batch (primarily for tests/batch consumers).
        // Returns false while completedSlices < totalSlices or if unsealed/cancelled/epoch mismatched.
        bool tryTakeReadyBatch(
            std::uint32_t avatarLocalId,
            std::uint64_t arenaGeneration,
            std::vector<PackedRiggedSliceResult>& outSlices) noexcept;

        // Seals batches opened during `frameNum`, retires committed batches from `frameNum`,
        // prunes abandoned batches older than `kMaxIdleFrames`, and clears per-frame deferred marks.
        void endFrame(std::uint32_t frameNum, std::uint64_t arenaGeneration) noexcept;

        // Non-blocking teleport / region change / arena reset cancellation.
        // Advances cancel epoch, marks all in-flight batches cancelled, and clears queued jobs.
        void cancelAllAndAdvanceEpoch() noexcept;

        // Race-free, idempotent worker shutdown. Safe to call multiple times or from destructor.
        void shutdown() noexcept;

        bool isShutdown() const noexcept;
        std::uint64_t cancelEpoch() const noexcept;
        std::uint32_t workerCount() const noexcept;
        AsyncPackStats stats() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

    void shutdownGlobalRiggedAsyncPacker() noexcept;
} // namespace firedodo_rigged_async_pack

#endif // FIREDODO_D3D12_RIGGED_ASYNC_PACK_INTERNAL_H
