// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_arenas_internal.h
 * @brief Upload, Indirect, Cluster, MipFeedback, and Static/Rigged Arena helpers (M2f).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_d3d12_nextgen_state_internal.h"
#include "firedodo_d3d12_buffer_factory_internal.h"

#include <vector>

namespace firedodo_d3d12_scene
{
    // Round 38: the rigged arena caps of firedodo_d3d12_scene_rigged_helpers_internal.h (bind
    // vertices, bind indices, skinned output vertices), for the largest arena buffers.
    void riggedArenaMaxCounts(U32& bindVerts, U32& bindIndices, U32& skinnedVerts) noexcept;
}

namespace firedodo_d3d12_cutover
{
    // Round 38: an arena buffer size clamped to the arena's largest useful size (maxBytes rounded
    // up to 64 KiB), never below needBytes rounded up to 64 KiB. A need above the cap (test hooks
    // only) keeps capBytes, as growth was before.
    U64 clampArenaBufferBytes(U64 capBytes, U64 maxBytes, U64 needBytes) noexcept;
    U32 computeRestrainedUploadGrowBytes(U32 requiredBytes, U32 existingCapBytes) noexcept;

    bool ensureDirectNativeUploadBuffer(
        ID3D12Device* dev,
        U32 requiredBytes,
        ID3D12Resource*& inoutBuf,
        U32& inoutCapBytes,
        void** inoutMappedPtr = nullptr,
        bool allowImmediateShrink = true,
        const NativeSceneCpuProbe* cpuProbe = nullptr) noexcept;

    inline D3D12_CPU_DESCRIPTOR_HANDLE indirectSvCpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept
    {
        (void)ng;
        const auto& st = nativeCutoverState();
        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return {};
        return unifiedSvCpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedIndirectBase, localOffset);
    }

    inline D3D12_GPU_DESCRIPTOR_HANDLE indirectSvGpuHandle(
        const DirectNativeNextGenState& ng, U32 slot, U32 localOffset) noexcept
    {
        (void)ng;
        const auto& st = nativeCutoverState();
        if (!st.directPresentSrvHeap || st.directPresentSrvDescriptorSize == 0u) return {};
        return unifiedSvGpuHandle(
            st.directPresentSrvHeap, st.directPresentSrvDescriptorSize, slot, kUnifiedIndirectBase, localOffset);
    }

    void writeIndirectCullSlotDescriptorsLocked(
        ID3D12Device* dev,
        DirectNativeNextGenState& ng,
        U32 slot,
        U32 cullDrawCount,
        ID3D12Resource* boundsResOverride = nullptr) noexcept;

    bool ensurePersistentGpuSceneBuffersLocked(
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        ID3D12GraphicsCommandList* copyCmdList,
        U32 slot,
        U32 wantTotalSlots,
        U32 dirtyPktCount,
        U32 dirtyBoundsCount,
        U32 dirtyLodCount,
        U32 orderedMainCount = 0u) noexcept;

    bool ensureDirectNativeBindlessAndIndirectBuffersLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        U32 drawPacketCount,
        U32 cullDrawCount,
        U32 maxDrawsPerBucket,
        U32 dxrInstanceCount,
        bool needIndirectBuffers,
        ID3D12Resource* cullBoundsOverride = nullptr,
        const NativeSceneCpuProbe* cpuProbe = nullptr) noexcept;

    bool ensureAlphaIndirectArgsBuffersLocked(
        ID3D12Device* dev,
        FiredodoD3D12NativeCutoverState& st,
        DirectNativeNextGenState& ng,
        U32 slot,
        U32 requiredCommands) noexcept;

    struct FiredodoClusterBuildCbCPU
    {
        float viewRow0[4] = {1.0f, 0.0f, 0.0f, 0.0f};
        float viewRow1[4] = {0.0f, 1.0f, 0.0f, 0.0f};
        float viewRow2[4] = {0.0f, 0.0f, 1.0f, 0.0f};
        float projScaleX = 1.0f;
        float projScaleY = 1.0f;
        float nearZ = 0.1f;
        float farZ = 512.0f;
        U32 lightCount = 0u;
        U32 clusterX = kDirectNativeClusterCountX;
        U32 clusterY = kDirectNativeClusterCountY;
        U32 clusterZ = kDirectNativeClusterCountZ;
        U32 maxIndices = kDirectNativeClusterMaxLightIndices;
        float projOffsetX = 0.0f;
        float projOffsetY = 0.0f;
        U32 pad2 = 0u;
    };
    static_assert(sizeof(FiredodoClusterBuildCbCPU) == 96u);

    bool ensureDirectNativeClusterBuildReadyLocked(
        ID3D12Device* dev,
        DirectNativeNextGenState& ng,
        U32 slot) noexcept;

    bool ensureDirectNativeGpuMipFeedbackResourcesLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept;

    void harvestCompletedGpuMipFeedbackLocked(
        FiredodoD3D12NativeCutoverState& st) noexcept;

    struct StaticArenaOverwriteInterval
    {
        U32 begin = 0u;
        U32 end = 0u;
    };

    struct StaticArenaCopySpanState
    {
        U64 generation = 0u;
        std::vector<FiredodoRiggedBindCopySpan> stagedVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> stagedIdxSpans;
        std::vector<FiredodoRiggedBindCopySpan> coalescedVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> coalescedIdxSpans;
        // Wildfire R159b: Exact sorted GPU vertex/index overwrite intervals published on commitAfterExecute
        // so off-frustum DXR caches immediately prune recycled static-arena spans (zero allocation on commit).
        std::vector<StaticArenaOverwriteInterval> preparedVertOverwrites;
        std::vector<StaticArenaOverwriteInterval> preparedIdxOverwrites;
        std::vector<StaticArenaOverwriteInterval> lastCommittedVertOverwrites;
        std::vector<StaticArenaOverwriteInterval> lastCommittedIdxOverwrites;
        U64 lastCommittedWriteSerial = 0u;
        U64 lastCommittedArenaGen = 0u;
        bool preparedOverwriteTrackOk = true;
        bool lastCommittedResetAll = false;
    };

    StaticArenaCopySpanState& staticArenaCopySpanState() noexcept;

    // Round 39: the static arena's delta upload buffer of a frame slot. Before Round 39 a new one
    // was made whenever the slot's buffer was more than twice the delta (above 2 MB), and it was
    // trimmed on the first prepare without a delta, so a region load made a new upload buffer on
    // most frames. Now the buffer is kept while it holds the delta; a new one grows by half. It is
    // trimmed after kStaticDeltaUploadKeepCalls prepares without a delta, and replaced by a smaller
    // one after that many prepares at more than four times the delta.
    enum class StaticDeltaUploadAction : U8
    {
        Reuse,  // copy the delta into the slot's buffer
        Create, // make a buffer of staticDeltaUploadCreateBytes
        Keep,   // no delta: keep the buffer
        Trim,   // no delta: release the buffer
    };
    struct StaticDeltaUploadKeep
    {
        U32 idleCalls = 0u;     // prepares without a delta in a row
        U32 oversizeCalls = 0u; // prepares at more than four times the delta in a row
    };
    // Each frame slot prepares every third frame: 200 prepares are about 600 frames.
    inline constexpr U32 kStaticDeltaUploadKeepCalls = 200u;
    inline constexpr U32 kStaticDeltaUploadSmallBytes = 2u * 1024u * 1024u;
    inline constexpr U32 kStaticDeltaUploadMaxBytes = 0x7FFF0000u;
    // capBytes = the slot buffer's size (0 = none), usable = it exists and is mapped, requiredBytes =
    // this prepare's delta (0 = none). Updates keep.
    StaticDeltaUploadAction staticDeltaUploadAction(
        U32 capBytes, bool usable, U32 requiredBytes, StaticDeltaUploadKeep& keep) noexcept;
    // The size of a new buffer for requiredBytes: half again the old size (at least the delta) when
    // the old one is too small, else one and a half times the delta (64 KB granules, at most
    // kStaticDeltaUploadMaxBytes).
    U32 staticDeltaUploadCreateBytes(U32 capBytes, U32 requiredBytes) noexcept;

    struct DirectNativeStaticArenaUploadBatch
    {
        static constexpr D3D12_RESOURCE_STATES kVertexReadState = static_cast<D3D12_RESOURCE_STATES>(
            D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        static constexpr D3D12_RESOURCE_STATES kIndexReadState = static_cast<D3D12_RESOURCE_STATES>(
            D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        ID3D12Resource* oldVb = nullptr;
        ID3D12Resource* oldIb = nullptr;
        ID3D12Resource* oldPosVb = nullptr;
        ID3D12Resource* newVb = nullptr;
        ID3D12Resource* newIb = nullptr;
        ID3D12Resource* newPosVb = nullptr;
        ID3D12Resource* newUpload = nullptr;
        void* newUploadMapped = nullptr;
        ID3D12Resource* plannedVb = nullptr;
        ID3D12Resource* plannedIb = nullptr;
        ID3D12Resource* plannedPosVb = nullptr;
        ID3D12Resource* upload = nullptr;
        void* uploadMapped = nullptr;
        U32 oldVbCap = 0u, oldIbCap = 0u, oldPosVbCap = 0u;
        U32 plannedVbCap = 0u, plannedIbCap = 0u, plannedPosVbCap = 0u, newUploadCap = 0u;
        U32 oldUploadedVerts = 0u, oldUploadedIndices = 0u;
        U32 preservedVerts = 0u, preservedIndices = 0u;
        U32 plannedVerts = 0u, plannedIndices = 0u;
        U32 totalVerts = 0u, totalIndices = 0u;
        U32 deltaVerts = 0u, deltaIndices = 0u;
        U32 stagedVertSpanCount = 0u, stagedIdxSpanCount = 0u;
        U64 generation = 0u, oldUploadedGeneration = 0u;
        U64 vbOffset = 0u, ibOffset = 0u, vbDeltaBytes = 0u, ibDeltaBytes = 0u, ibUploadOffset = 0u;
        U64 posVbOffset = 0u, posVbDeltaBytes = 0u, posUploadOffset = 0u;
        const void* deltaVertexData = nullptr;
        const void* deltaIndexData = nullptr;
        U32 slot = 0u;
        bool active = false, trimUpload = false, idleEmptyShrink = false, isGpuShrink = false;
        bool hasExplicitVertSpans = false, hasExplicitIdxSpans = false;
        bool vertSpanOverlapsPreserved = false, idxSpanOverlapsPreserved = false;
        bool reservedVbActive = false, reservedIbActive = false, reservedPosVbActive = false;
        bool reservedVbFirstUse = false, reservedIbFirstUse = false, reservedPosVbFirstUse = false;
        bool posVbvReady = false, posVbInvalidated = false;
        U64 reservedVbTrimTargetBytes = 0u, reservedIbTrimTargetBytes = 0u, reservedPosVbTrimTargetBytes = 0u;
        U64 gpuShrinkBytesPlanned = 0u;
        D3D12_VERTEX_BUFFER_VIEW vbv = {};
        D3D12_VERTEX_BUFFER_VIEW posVbv = {};
        D3D12_INDEX_BUFFER_VIEW ibv = {};


        static bool validateAndCoalesceSpans(
            const std::vector<FiredodoRiggedBindCopySpan>& rawSpans,
            U32 deltaCount,
            U32 totalCount,
            U32 preservedCount,
            std::vector<FiredodoRiggedBindCopySpan>& outCoalesced,
            bool& outOverlapsPreserved) noexcept;

        DirectNativeStaticArenaUploadBatch() = default;
        DirectNativeStaticArenaUploadBatch(const DirectNativeStaticArenaUploadBatch&) = delete;
        DirectNativeStaticArenaUploadBatch& operator=(const DirectNativeStaticArenaUploadBatch&) = delete;
        ~DirectNativeStaticArenaUploadBatch() noexcept;

        static bool createDefault(ID3D12Device* dev, U32 capacity, ID3D12Resource*& out) noexcept;

        // Round 38: the buffer the worker made ahead of need (firedodo_d3d12_buffer_factory), else
        // createDefault here as before. ioCapacity is the size made.
        static bool takeOrCreateDefault(
            ID3D12Device* dev,
            firedodo_d3d12_buffer_factory::Slot slot,
            U32 needBytes,
            U32& ioCapacity,
            ID3D12Resource*& out) noexcept;

        bool prepare(
            FiredodoD3D12NativeCutoverState& st,
            CutoverScenePacketSlot* pktSlot,
            U32 frameSlot,
            bool hasDraws,
            const NativeSceneCpuProbe* cpuProbe = nullptr) noexcept;

        bool pendingMatches(
            const FiredodoD3D12NativeCutoverState& st,
            const CutoverScenePacketSlot* pktSlot) const noexcept;

        void record(ID3D12GraphicsCommandList* cmdList, D3D12FramePerfStats& perf) noexcept;

        void commitAfterExecute(
            FiredodoD3D12NativeCutoverState& st,
            CutoverScenePacketSlot* pktSlot,
            U64 retireFence) noexcept;
    };

    struct GpuSkinStagingScratch
    {
        std::vector<GpuRiggedBindVertex64> deltaBindVerts;
        std::vector<std::uint32_t> deltaRiggedIndices;
        std::vector<FiredodoRiggedBindCopySpan> bindVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> riggedIdxSpans;
        std::vector<FiredodoRiggedBindCopySpan> coalescedVertSpans;
        std::vector<FiredodoRiggedBindCopySpan> coalescedIdxSpans;
        std::vector<GpuSkinJob32> skinJobs;
        std::vector<GpuSkinJob32> subSkinJobs;
        std::vector<float> currPaletteFloat4;
        std::vector<float> prevPaletteFloat4;
        std::vector<float> prevDrawWorldMatrices16f;
        U64 consumedSkinPacketSerial = 0u;
        U32 cachedPrevDrawWorldMatrixCount = 0u;
    };

    GpuSkinStagingScratch& gpuSkinStagingScratch() noexcept;
    void resetGpuSkinStagingScratch() noexcept;

    struct DirectNativeGpuSkinningBatch
    {
        ID3D12Resource* oldBindVb = nullptr;
        ID3D12Resource* oldRiggedIb = nullptr;
        ID3D12Resource* oldSkinnedCurrVb = nullptr;
        ID3D12Resource* oldSkinnedPrevPos = nullptr;

        ID3D12Resource* newBindVb = nullptr;
        ID3D12Resource* newRiggedIb = nullptr;
        ID3D12Resource* newSkinnedCurrVb = nullptr;
        ID3D12Resource* newSkinnedPrevPos = nullptr;

        ID3D12Resource* plannedBindVb = nullptr;
        ID3D12Resource* plannedRiggedIb = nullptr;
        ID3D12Resource* plannedSkinnedCurrVb = nullptr;
        ID3D12Resource* plannedSkinnedPrevPos = nullptr;

        ID3D12Resource* newDeltaUpload = nullptr;
        void* newDeltaUploadMapped = nullptr;
        U32 newDeltaUploadCap = 0u;
        ID3D12Resource* deltaUpload = nullptr;
        void* deltaUploadMapped = nullptr;

        ID3D12Resource* newFrameUpload = nullptr;
        void* newFrameUploadMapped = nullptr;
        U32 newFrameUploadCap = 0u;
        ID3D12Resource* frameUpload = nullptr;
        void* frameUploadMapped = nullptr;

        ID3D12Resource* oldSkinInputDefault = nullptr;
        ID3D12Resource* newSkinInputDefault = nullptr;
        ID3D12Resource* plannedSkinInputDefault = nullptr;
        U64 oldSkinInputDefaultCap = 0u;
        U64 plannedSkinInputDefaultCap = 0u;
        U32 totalFrameUpBytesRecorded = 0u;

        U64 oldBindCap = 0u, oldRiggedIbCap = 0u, oldSkinnedCurrCap = 0u, oldSkinnedPrevCap = 0u;
        U64 plannedBindCap = 0u, plannedRiggedIbCap = 0u, plannedSkinnedCurrCap = 0u, plannedSkinnedPrevCap = 0u;

        U64 generation = 0u, oldUploadedGen = 0u;
        U32 totalBindVerts = 0u, totalRiggedIndices = 0u;
        U32 preservedBindVerts = 0u, preservedRiggedIndices = 0u;
        U32 oldResidentSkinnedVerts = 0u;
        U32 deltaBindVertCount = 0u, deltaRiggedIndexCount = 0u;
        U32 stagedVertSpanCount = 0u, stagedIdxSpanCount = 0u;
        U64 vbOffset = 0u, ibOffset = 0u, vbDeltaBytes = 0u, ibDeltaBytes = 0u, ibUploadOffset = 0u;
        U64 posVbOffset = 0u, posVbDeltaBytes = 0u, posUploadOffset = 0u;

        U32 jobCount = 0u;
        U32 subJobCount = 0u;
        U32 subJobsPerRow = 1u;
        U32 dispatchGroupsX = 0u;
        U32 dispatchGroupsY = 0u;
        U32 dispatchedSkinVerts = 0u;
        U32 totalSkinnedOutVerts = 0u;
        U32 currPaletteFloat4Count = 0u;
        U32 prevPaletteFloat4Count = 0u;
        U32 jobsByteOffset = 0u;
        U32 currPaletteByteOffset = 0u;
        U32 prevPaletteByteOffset = 0u;

        U32 slot = 0u;
        bool activeArenaUpload = false;
        bool activeSkinnedArena = false;
        bool activeSkinDispatch = false;
        bool hasPrevPalette = false;
        bool hasExplicitVertSpans = false;
        bool hasExplicitIdxSpans = false;
        bool vertSpanOverlapsPreserved = false;
        bool idxSpanOverlapsPreserved = false;
        bool idleEmptyRiggedShrink = false;
        bool retireIdleSkinnedBuffers = false;
        bool isRiggedGpuShrink = false;
        bool swappedStagedDeltas = false;
        bool recordedSkinOnAsyncCompute = false;
        bool needsDirectPostComputeSkinBarriers = false;
        bool reservedBindFirstUse = false;
        bool reservedIbFirstUse = false;
        U64 reservedBindTrimTargetBytes = 0u;
        U64 reservedIbTrimTargetBytes = 0u;
        U64 reservedCurrTrimTargetBytes = 0u;
        U64 reservedPrevTrimTargetBytes = 0u;
        U64 riggedGpuShrinkBytesPlanned = 0u;

        static constexpr std::size_t kMaxWarmDeltaVertCap = 131072u;
        static constexpr std::size_t kMaxWarmDeltaIdxCap = 524288u;

        D3D12_VERTEX_BUFFER_VIEW skinnedVbv = {};
        D3D12_INDEX_BUFFER_VIEW riggedIbv = {};


        DirectNativeGpuSkinningBatch() = default;
        DirectNativeGpuSkinningBatch(const DirectNativeGpuSkinningBatch&) = delete;
        DirectNativeGpuSkinningBatch& operator=(const DirectNativeGpuSkinningBatch&) = delete;
        ~DirectNativeGpuSkinningBatch() noexcept;

        static U64 computeRestrainedDefaultCap(U64 reqBytes, U64 minCap, bool highCrowdHeadroom = false) noexcept;

        static bool createDefaultBuffer(
            ID3D12Device* dev,
            U64 byteCap,
            D3D12_RESOURCE_FLAGS flags,
            ID3D12Resource*& outRes,
            const NativeSceneCpuProbe* cpuProbe) noexcept;

        // Round 38: growth takes the buffer the worker made ahead of need when it holds needBytes,
        // else creates ioCapBytes here as before (a sync creation). ioCapBytes is the size made.
        static bool takeOrCreateDefaultBuffer(
            ID3D12Device* dev,
            firedodo_d3d12_buffer_factory::Slot slot,
            U64 needBytes,
            U64& ioCapBytes,
            D3D12_RESOURCE_FLAGS flags,
            ID3D12Resource*& outRes,
            const NativeSceneCpuProbe* cpuProbe) noexcept;

        // Round 38: a shrink only takes a smaller buffer the worker made: one that holds needBytes
        // and saves at least half of oldCapBytes - targetBytes. Otherwise it asks for targetBytes
        // and the shrink waits. nullptr = no shrink this frame.
        static ID3D12Resource* takeShrinkBuffer(
            ID3D12Device* dev,
            firedodo_d3d12_buffer_factory::Slot slot,
            U64 needBytes,
            U64 targetBytes,
            U64 oldCapBytes,
            D3D12_RESOURCE_FLAGS flags,
            U64& outBytes) noexcept;

        // Round 38: asks the worker for the next size of a buffer that is at least 80 % full.
        static void requestSuccessor(
            ID3D12Device* dev,
            firedodo_d3d12_buffer_factory::Slot slot,
            U64 usedBytes,
            U64 capBytes,
            U64 maxBytes,
            U64 minCap,
            bool highCrowdHeadroom,
            D3D12_RESOURCE_FLAGS flags) noexcept;

        static void updateUploadRingAutoShrink(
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
            bool suppressShrink = false) noexcept;

        static bool validateAndCoalesceSpans(
            const std::vector<FiredodoRiggedBindCopySpan>& rawSpans,
            U32 deltaCount,
            U32 totalCount,
            U32 preservedCount,
            std::vector<FiredodoRiggedBindCopySpan>& outCoalesced,
            bool& outOverlapsPreserved) noexcept;

        struct CutoverSkinPacketOverride
        {
            std::vector<GpuSkinJob32>* skinJobs = nullptr;
            std::vector<float>* currPaletteFloat4 = nullptr;
            std::vector<float>* prevPaletteFloat4 = nullptr;
            std::vector<float>* prevDrawWorldMatrices16f = nullptr;
            std::vector<GpuRiggedBindVertex64>* deltaBindVerts = nullptr;
            std::vector<U32>* deltaRiggedIndices = nullptr;
            std::vector<FiredodoRiggedBindCopySpan>* bindVertSpans = nullptr;
            std::vector<FiredodoRiggedBindCopySpan>* riggedIdxSpans = nullptr;
            U64 skinPacketSerial = 0u;
            U32 prevDrawWorldMatrixCount = 0u;
            U64 riggedGen = 0u;
            U32 totalBindVerts = 0u;
            U32 totalRiggedIndices = 0u;
            U32 totalSkinnedOutputVerts = 0u;
            bool valid = false;
            const std::vector<D3D12NativeMeshDrawItem>* sceneDraws = nullptr;
        };

        bool prepare(
            FiredodoD3D12NativeCutoverState& st,
            U32 frameSlot,
            U32& outPrevMatrixCount,
            const NativeSceneCpuProbe* cpuProbe,
            CutoverSkinPacketOverride* overrideSkin = nullptr) noexcept;

        void record(
            FiredodoD3D12NativeCutoverState& st,
            ID3D12GraphicsCommandList* cmdList,
            D3D12FramePerfStats& perf,
            ID3D12GraphicsCommandList* asyncComputeCmdList = nullptr) noexcept;

        void commitAfterExecute(FiredodoD3D12NativeCutoverState& st, U64 retireFence) noexcept;
    };
} // namespace firedodo_d3d12_cutover
