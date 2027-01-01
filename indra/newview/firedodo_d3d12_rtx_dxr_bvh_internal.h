// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rtx_dxr_bvh_internal.h
 * @brief DXR BLAS slab pool, compaction ring, and multi-part BVH cache state & helpers (M6b).
 */

#pragma once

#include "firedodo_d3d12_rtx_dxr_raytracing_internal.h"
#include "firedodo_dxr_static_arena_policy.h"

#include <algorithm>
#include <atomic>
#include <utility>

namespace firedodo_d3d12_rtx
{
    struct alignas(256) DxrBindlessFrameCBData
    {
        float    uDxrInvViewProj[16];
        float    uDxrSunDirAndMaxDist[4];
        float    uDxrCameraOriginAndRoughCut[4];
        uint32_t uDxrGeomCounts[4];
        uint32_t uDxrFlags[4];
        float    uDxrIndirectParams[4];
        float    uDxrWaterParams[4];
        float    uDxrWaterFogColor[4];
        float    uDxrRestirParams0[4];          // x=punctualLightCount (<=512), y=historyValid(0/1), z=camNearZ, w=camFarZ
        uint32_t uDxrRestirSlotChangedMask[4];  // low 128-bit mask: slots 0..127
        float    uDxrMultiBounceParams[4];      // x=multiBounceEnabled, y=baseCellMeters, z=radCacheReset, w=bounce2Intensity
        uint32_t uDxrRadCacheParams[4];         // x=cacheCapacity, y=maxAgeFrames, z=flags, w=frameIdx
        float    uDxrSoftShadowParams[4];       // x=penumbraScale, y=tan(sunHalfAngleRad), z=activeLightCount, w=probeAmbScale
        // Extended 256B block (bytes 256..511) for 512-light clustered DXR & ReSTIR DI:
        float    uDxrViewProj[16];              // row-major camera-relative ViewProj for secondary-hit 16x9x24 cluster lookup
        uint32_t uDxrRestirSlotChangedMask1[4]; // slots 128..255
        uint32_t uDxrRestirSlotChangedMask2[4]; // slots 256..383
        uint32_t uDxrRestirSlotChangedMask3[4]; // slots 384..511
        uint32_t uDxrClusterAndExtraSlots[4];   // x=restirTop4SrvSlot, y=restirTop4UavSlot, z=maxPunctualLights(512), w=maxPerCluster(128)
        float    uDxrSkyAmbientAndMode[4];      // xyz=linear raster-parity EEP amblit, w=classicMode (1.0/0.0)
        float    uDxrSkyTintAndValid[4];        // xyz=linear EEP sky horizon/zenith tint, w=1.0 when sky ambient valid
        float    uDxrSkinLook[4];               // x=light scattering in skin, y=shine of bare skin, z=light through leaves (0 = off)
        float    uDxrHitLight[4];               // x=how strongly self-lit surfaces shine, y=smallest share of the sky light, z=room light, w=enough for it
        float    uDxrAirOldRow[3][4];           // clip x, y and w in the view that the old grid of air light was filled in
        float    uDxrAirLight[4];               // x=1 when the old grid can be used, y=its SRV slot, z=UAV slot of the new grid, w=ReSTIR GI slot base (6 consecutive slots, 0=off)
    };
    static_assert(sizeof(DxrBindlessFrameCBData) == 512, "DxrBindlessFrameCBData must be 512B");

    struct DxrBlasAllocation
    {
        std::uint32_t slabIdx = UINT32_MAX;
        UINT64 byteOffset = 0u;
        UINT64 byteSize = 0u;
        D3D12_GPU_VIRTUAL_ADDRESS gpuVa = 0u;
        ID3D12Resource* dedicatedRes = nullptr;

        bool valid() const noexcept
        {
            return gpuVa != 0u && byteSize >= 256ULL;
        }
    };

    struct DxrBlasSlabPool
    {
        static constexpr UINT64 kSlabBytes = 16ULL * 1024ULL * 1024ULL;
        static constexpr UINT64 kAlignBytes = 256ULL; // D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT
        static constexpr UINT64 kDedicatedThresholdBytes = 8ULL * 1024ULL * 1024ULL;

        struct FreeRange
        {
            UINT64 offset = 0u;
            UINT64 size = 0u;
        };

        struct Slab
        {
            ID3D12Resource* resource = nullptr;
            D3D12_GPU_VIRTUAL_ADDRESS baseGpuVa = 0u;
            UINT64 capacityBytes = 0u;
            UINT64 liveBytes = 0u;
            std::uint32_t liveAllocCount = 0u;
            std::uint32_t idleReclaimCalls = 0u;
            std::vector<FreeRange> freeRanges;
        };

        struct DeferredFree
        {
            std::uint32_t slabIdx = UINT32_MAX;
            UINT64 offset = 0u;
            UINT64 size = 0u;
            U64 lastSubmittedFence = 0u;
            U64 lastAsyncDxrFence = 0u;
        };

        std::vector<Slab> slabs;
        std::vector<DeferredFree> deferredFrees;
        UINT64 totalSuballocatedBytes = 0u;
        UINT64 totalDedicatedBytes = 0u;
        std::size_t warmSlabsToKeep = 1u;
        std::uint64_t createdResourceCount = 0u;
        std::uint64_t asyncSpareAdoptedCount = 0u;

        static void coalesceFreeRange(std::vector<FreeRange>& ranges, UINT64 offset, UINT64 size);
        bool hasAnyResources() const noexcept;
        UINT64 totalUsedBytes() const noexcept;
        UINT64 totalFreeBytes() const noexcept;
        bool hasRoomInExistingSlabs(UINT64 reqBytes) const noexcept;
        bool hasRoomOrReadySpare(ID3D12Device5* dev5, UINT64 reqBytes) const noexcept;
        void prefetchSpareSlabIfNeeded(ID3D12Device5* dev5, UINT64 freeHeadroomThresholdBytes = kSlabBytes) noexcept;
        void reclaimCompletedFrees(
            std::uint64_t completedBridgeFence,
            void* devicePtr,
            void* queuePtr,
            void* mainFencePtr,
            void* mainFenceEvent,
            U64& mainFenceValue,
            void* presentFencePtr,
            void* presentFenceEvent,
            U64& presentFenceValue,
            U64 presentCount,
            const char* reason) noexcept;
        bool allocate(
            ID3D12Device5* dev5,
            UINT64 reqBytes,
            DxrBlasAllocation& outAlloc,
            bool allowSyncSlabCreate = true) noexcept;
        bool freeAllocation(
            DxrBlasAllocation& ioAlloc,
            U64 lastSubmittedFence,
            bool wasBuilt,
            std::uint64_t completedBridgeFence,
            void* devicePtr,
            void* queuePtr,
            void* mainFencePtr,
            void* mainFenceEvent,
            U64& mainFenceValue,
            void* presentFencePtr,
            void* presentFenceEvent,
            U64& presentFenceValue,
            U64 presentCount,
            const char* reason,
            U64 lastAsyncDxrFence = 0u) noexcept;
        bool retireAllSlabsFenceSafe(
            void* devicePtr,
            void* queuePtr,
            void* mainFencePtr,
            void* mainFenceEvent,
            U64& mainFenceValue,
            void* presentFencePtr,
            void* presentFenceEvent,
            U64& presentFenceValue,
            U64 presentCount,
            const char* reason) noexcept;
        void releaseAllAssumedDrained() noexcept;
        UINT64 totalCapacityBytes() const noexcept;
    };

    struct DynamicSkinnedSliceBlasEntry
    {
        ID3D12Resource* vb = nullptr;
        ID3D12Resource* ib = nullptr;
        std::uint64_t sliceKey = 0u;
        std::uint32_t firstIndex = 0u;
        std::uint32_t indexCount = 0u;
        std::uint32_t baseVertex = 0u;
        std::uint32_t vertexCount = 0u;
        std::uint64_t poseHash = 0u;
        std::uint64_t pendingPoseHash = 0u;
        DxrBlasAllocation alloc{};
        DxrBlasAllocation ommAlloc{};
        UINT64 scratchCap = 256ULL;
        UINT64 ommScratchCap = 0u;
        std::uint64_t ommMaterialKey = 0u;
        std::uint32_t ommTriCount = 0u;
        std::uint8_t ommSubdivLevel = 3u;
        U64 lastSubmittedFence = 0u;
        U64 lastAsyncDxrFence = 0u;
        std::uint64_t lastRefitFrame = 0u;
        std::uint64_t lastUsedFrame = 0u;
        U32 refitCount = 0u;
        float initialAabbExtent = 0.0f;
        float prevAabbExtent = 0.0f;
        bool hasOmm = false;
        bool isDynamicFlexi = false;
        bool ommBuilt = false;
        bool built = false;
        bool usedThisFrame = false;
    };

    enum class SkinnedBlasOp : uint8_t
    {
        None = 0u,
        Build = 1u,
        Refit = 2u,
    };

    enum class StaticBlasCompactionState : uint8_t
    {
        None = 0u,
        PostbuildEmitted = 1u,
        Compacting = 2u,
        Compacted = 3u,
        Skipped = 4u,
    };

    struct MultiPartStaticBlasEntry
    {
        firedodo_dxr_static::GeometryKey key{};
        DxrBlasAllocation alloc{};
        UINT64 scratchCap = 256ULL;
        DxrBlasAllocation ommAlloc{};
        UINT64 ommScratchCap = 0u;
        std::uint64_t ommMaterialKey = 0u;
        std::uint32_t ommTriCount = 0u;
        std::uint8_t ommSubdivLevel = 3u;
        U64 lastSubmittedFence = 0u;
        U64 lastAsyncDxrFence = 0u;
        std::uint64_t lastUsedFrame = 0u;
        std::uint64_t arenaGen = 0u;
        std::uint64_t builtDxrFrame = 0u;
        StaticBlasCompactionState compactionState = StaticBlasCompactionState::None;
        UINT64 compactedSizeBytes = 0u;
        UINT32 compactionRingSlot = 0u;
        UINT32 compactionItemIdx = 0u;
        bool built = false;
        bool usedThisFrame = false;
        bool hasOmm = false;
        bool isDynamicFlexi = false;
        bool ommBuilt = false;
    };

    struct DxrBlasCompactionRing
    {
        static constexpr UINT kSlotCount = 3u;
        static constexpr UINT kMaxQueriesPerSlot = 64u;

        struct EmitItem
        {
            firedodo_dxr_static::GeometryKey key{};
            D3D12_GPU_VIRTUAL_ADDRESS srcGpuVa = 0u;
            UINT64 allocatedBytes = 0u;
        };

        struct Slot
        {
            ID3D12Resource* uavScratch = nullptr;
            ID3D12Resource* readback = nullptr;
            U64 bridgeFence = 0u;
            U64 asyncDxrFence = 0u;
            std::vector<EmitItem> items;
            bool pendingHarvest = false;
        };

        Slot slots[kSlotCount]{};

        bool hasAnyResources() const noexcept;
        bool ensureSlotResources(ID3D12Device5* dev5, UINT slotIdx) noexcept;
        bool retireAllFenceSafe(
            void* devicePtr,
            void* queuePtr,
            void* mainFencePtr,
            void* mainFenceEvent,
            U64& mainFenceValue,
            void* presentFencePtr,
            void* presentFenceEvent,
            U64& presentFenceValue,
            U64 presentCount) noexcept;
        void releaseAllAssumedDrained() noexcept;
    };

    struct DxrInstDescSliceCache
    {
        ID3D12Resource* instRes = nullptr;
        UINT instanceCount = 0u;
        std::uint64_t staticSnapEpoch = 0u;
        std::uint64_t staticInstDescRev = 0u;
        std::size_t staticPartCount = 0u;
        UINT maxWrittenActiveCount = 0u;
        D3D12_GPU_VIRTUAL_ADDRESS fallbackBlasAddr = 0ULL;
        bool initializedFullSlice = false;
    };

    struct DxrMetaExtrasSliceCache
    {
        ID3D12Resource* metaRes = nullptr;
        ID3D12Resource* extrasRes = nullptr;
        std::uint64_t staticSnapEpoch = 0u;
        std::size_t staticPartCount = 0u;
    };

    struct CachedMultiPartStaticSnapshotState
    {
        std::uint64_t snapshotEpoch = 0u;
        std::uint64_t staticArenaGen = 0u;
        std::uint64_t staticArenaRecycleEpoch = 0u;
        std::uint64_t blasCacheMutationEpoch = 0u;
        std::uint64_t instDescRev = 0u;
        ID3D12Resource* staticVb = nullptr;
        ID3D12Resource* staticIb = nullptr;
        std::size_t rawPartCount = 0u;
        std::uint32_t sumVerts = 0u;
        std::uint32_t sumIndices = 0u;
        std::uint32_t maxEndVert = 0u;
        std::uint32_t maxEndIdx = 0u;
        bool allBuiltConfirmed = false;
        bool hasPendingColdParts = false;
        bool hasLastAlphaCutCamPos = false;
        LLVector3 lastAlphaCutCamPos{};
        std::vector<FiredodoDxrStaticPartV1> admittedParts;
        std::vector<std::size_t> cacheIndices;
        std::vector<D3D12_GPU_VIRTUAL_ADDRESS> packedBlasAddrs;
        std::vector<D3D12_RAYTRACING_INSTANCE_DESC> packedStaticInstDescs;
        std::vector<std::uint32_t> alphaCutPartIndices;
        std::vector<FiredodoGpuInstanceMetaV1> packedMeta;
        std::vector<float> packedExtras;

        void invalidate() noexcept
        {
            snapshotEpoch = 0u;
            staticArenaGen = 0u;
            staticArenaRecycleEpoch = 0u;
            blasCacheMutationEpoch = 0u;
            instDescRev = 0u;
            staticVb = nullptr;
            staticIb = nullptr;
            rawPartCount = 0u;
            sumVerts = 0u;
            sumIndices = 0u;
            maxEndVert = 0u;
            maxEndIdx = 0u;
            allBuiltConfirmed = false;
            hasPendingColdParts = false;
            hasLastAlphaCutCamPos = false;
            admittedParts.clear();
            cacheIndices.clear();
            packedBlasAddrs.clear();
            packedStaticInstDescs.clear();
            alphaCutPartIndices.clear();
            packedMeta.clear();
            packedExtras.clear();
        }
    };

    extern ID3D12Resource*               sDynamicSkinnedBLASBuffer;
    extern ID3D12Resource*               sDynamicSkinnedScratchBuffer;
    extern UINT64                        sDynamicSkinnedBLASCapacity;
    extern UINT64                        sDynamicSkinnedScratchCapacity;
    extern ID3D12Resource*               sDynamicSkinnedLastVb;
    extern ID3D12Resource*               sDynamicSkinnedLastIb;
    extern std::uint32_t                 sDynamicSkinnedLastTriVertCount;
    extern std::uint32_t                 sDynamicSkinnedLastIdxCount;
    extern bool                          sDynamicSkinnedBLASBuilt;
    extern D3D12_GPU_VIRTUAL_ADDRESS     sLastBuiltTLASSlot0BLASAddress;
    extern D3D12_GPU_VIRTUAL_ADDRESS     sLastBuiltTLASSlot3BLASAddress;
    extern std::uint32_t                 sLastBuiltTLASSkinnedTriVerts;

    extern ID3D12Resource*               sStaticArenaBLASBuffer;
    extern ID3D12Resource*               sStaticArenaScratchBuffer;
    extern UINT64                        sStaticArenaBLASCapacity;
    extern UINT64                        sStaticArenaScratchCapacity;
    extern firedodo_dxr_static::BlasHistory sStaticArenaBlasHistory;

    extern ID3D12RootSignature*          sDxrBindlessRootSig;
    extern ID3D12PipelineState*          sDxrBindlessCsPso;
    extern ID3D12PipelineState*          sDxrSunShadowOnlyPso;
    extern ID3D12PipelineState*          sDxrRestirTemporalPso;
    extern ID3D12PipelineState*          sDxrRestirSpatialShadePso;
    extern ID3D12PipelineState*          sDxrRestirDenoisePso;
    extern ID3D12PipelineState*          sDxrRestirGiTemporalPso;
    extern ID3D12PipelineState*          sDxrRestirGiSpatialPso;
    extern ID3D12PipelineState*          sDxrRadCacheResolvePso;
    extern ID3D12PipelineState*          sDxrWaterReflPso;
    extern ID3D12PipelineState*          sDxrAirLightPso;
    extern ID3D12RootSignature*          sDxrNrcTrainRootSig;
    extern ID3D12PipelineState*          sDxrNrcTrainGradPso;
    extern ID3D12PipelineState*          sDxrNrcTrainOptPso;
    extern ID3D12RootSignature*          sDxrOmmBakeRootSig;
    extern ID3D12PipelineState*          sDxrOmmBakePso;
    extern ID3D12StateObject*            sDxrSerRtPso;
    extern ID3D12Resource*               sDxrSerSbtUpload;
    extern ID3D12Resource*               sDxrOmmBakeStagingRaw[3];
    extern UINT64                        sDxrOmmBakeStagingRawCap[3];
    extern ID3D12Resource*               sDxrOmmBakeStagingDescs[3];
    extern UINT64                        sDxrOmmBakeStagingDescsCap[3];
    extern bool                          sDxrSm69OmmPsoActive;
    extern bool                          sDxrSerActuallyReorders;
    extern bool                          sDxrSerRtPsoActive;
    extern ID3D12Resource*               sDxrBindlessCbUpload;
    extern uint8_t*                      sDxrBindlessCbMapped;
    extern ID3D12Resource*               sDxrSkyExtUpload;
    extern uint8_t*                      sDxrSkyExtMapped;
    extern ID3D12Resource*               sDxrFallbackMetaUpload;
    extern uint8_t*                      sDxrFallbackMetaMapped;
    extern uint8_t*                      sDxrInstanceDescMapped;
    extern bool                          sDxrBindlessCompileAttempted;

    extern DxrBlasSlabPool               sStaticBlasSlabPool;
    extern DxrBlasSlabPool               sStaticOmmSlabPool;
    extern DxrBlasSlabPool               sSkinnedBlasSlabPool;
    extern std::uint64_t                 sStaticBlasFrameSerial;
    extern std::uint64_t                 sSkinnedBlasFrameSerial;

    extern std::vector<DynamicSkinnedSliceBlasEntry> sDynamicSkinnedSliceBlasCache;
    extern UINT64                        sDynamicSkinnedSliceBlasBytes;

    extern DxrBlasCompactionRing         sDxrCompactionRing;
    extern std::uint32_t                 sDxrLastCompactedCount;
    extern std::uint64_t                 sDxrTotalCompactionsCompleted;
    extern std::uint64_t                 sDxrTotalCompactionBytesSaved;
    extern std::uint64_t                 sDxrCompactionSubmitCounter;

    extern std::vector<MultiPartStaticBlasEntry> sMultiPartStaticBlasCache;
    extern ID3D12Resource*               sDxrMultiPartMetaUpload[3];
    extern uint8_t*                      sDxrMultiPartMetaMapped[3];
    extern UINT64                        sDxrMultiPartMetaCap[3];
    extern ID3D12Resource*               sDxrMultiPartExtrasUpload[3];
    extern uint8_t*                      sDxrMultiPartExtrasMapped[3];
    extern UINT64                        sDxrMultiPartExtrasCap[3];
    extern UINT64                        sMultiPartBlasCacheBytes;
    extern UINT64                        sDxrTlasScratchCapBytes;
    extern std::atomic<std::uint64_t>    sDxrBridgeTlasAndRtVramBytes;
    extern std::vector<D3D12_GPU_VIRTUAL_ADDRESS> sLastBuiltMultiPartBlasAddrs;
    extern ID3D12Resource*               sLastBuiltTLASBuffer;
    extern UINT                          sLastBuiltTLASInstanceCount;
    extern std::uint32_t                 sConsecutiveTlasUpdates;
    extern LLVector3                     sLastTlasBuildCamPos;
    extern bool                          sHasLastTlasBuildCamPos;

    extern std::uint64_t                 sMultiPartBlasCacheMutationEpoch;
    extern std::uint64_t                 sNextDxrInstDescRev;
    extern std::uint64_t                 sLastBuiltStaticSnapEpoch;
    extern std::uint64_t                 sLastBuiltStaticBlasMutationEpoch;
    extern std::size_t                   sLastBuiltStaticSnapPartCount;
    extern std::vector<D3D12_GPU_VIRTUAL_ADDRESS> sLastBuiltSkinnedBlasAddrs;

    extern DxrInstDescSliceCache         sDxrInstSliceCache[3];
    extern DxrMetaExtrasSliceCache       sDxrMetaExtrasSliceCache[3];
    extern CachedMultiPartStaticSnapshotState sCachedMultiPartStaticSnap;

    void unmapDxrUploadPointer(ID3D12Resource* res, uint8_t*& mappedPtr) noexcept;
    uint8_t* mapDxrUploadPersistent(ID3D12Resource* res, uint8_t*& mappedPtr) noexcept;
    bool sameDxrGeometryKey(
        const firedodo_dxr_static::GeometryKey& a,
        const firedodo_dxr_static::GeometryKey& b) noexcept;

    float extractStaticPartCamDistSq(
        const FiredodoDxrStaticPartV1& part,
        float camX,
        float camY,
        float camZ) noexcept;
    float extractStaticPartEdgeDistSq(
        const FiredodoDxrStaticPartV1& part,
        float camX,
        float camY,
        float camZ) noexcept;
    bool shouldForceDistantFoliageOpaque(
        const FiredodoDxrStaticPartV1& part,
        float camX,
        float camY,
        float camZ) noexcept;
    float extractSkinnedPartAabbExtent(const FiredodoDxrStaticPartV1& part) noexcept;
    void releaseDynamicSkinnedBLASResourcesAssumedDrained() noexcept;

    std::uint32_t dxrMaxConsecutiveTlasUpdates() noexcept;
    bool dxrInstanceCacheEnabled() noexcept;
    bool dxrAsyncComputeQueueEnabled() noexcept;
    void invalidateDxrPerSliceUploadCaches() noexcept;

    void retireMultiPartStaticBlasCacheFenceSafe(
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    // True when everything ray tracing needs is made (or could not be made). In the viewer it is made behind the
    // picture, and the answer is false until then. Only on the thread that draws.
    bool dxrPipelinesSettled(ID3D12Device5* dev5) noexcept;
    bool ensureDxrBindlessComputePipeline(ID3D12Device5* dev5) noexcept;

    bool isDxrPartEligibleForStaticOmm(const FiredodoDxrStaticPartV1& part) noexcept;
    std::uint64_t computeDxrPartOmmMaterialKey(const FiredodoDxrStaticPartV1& part) noexcept;
    UINT computeDxrStaticInstanceFlags(
        const FiredodoDxrStaticPartV1& part,
        const MultiPartStaticBlasEntry* entry,
        bool forceDistantFoliageOpaque,
        bool ommEnabledThisFrame) noexcept;
    UINT computeDxrSkinnedInstanceFlags(
        const FiredodoDxrStaticPartV1& part,
        const DynamicSkinnedSliceBlasEntry* entry,
        bool ommEnabledThisFrame) noexcept;
    bool ensureDxrOmmBakeStagingSlice(
        ID3D12Device5* dev5,
        UINT sliceIdx,
        UINT64 needRawBytes,
        UINT64 needDescBytes,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    D3D12_RAYTRACING_GEOMETRY_DESC describeDxrTrianglesWithStride(
        ID3D12Resource& vertices,
        ID3D12Resource& indices,
        UINT64 vertexStrideBytes,
        const firedodo_dxr_static::GeometryRange& range) noexcept;

    D3D12_RAYTRACING_GEOMETRY_DESC describeStaticArenaTriangles(
        ID3D12Resource& vertices,
        ID3D12Resource& indices,
        const firedodo_dxr_static::GeometryRange& range) noexcept;

    std::pair<std::uint32_t, std::uint32_t> prepareStaticArenaBLASResources(
        bool dxrEnabled,
        ID3D12Device5* dev5,
        ID3D12Resource* staticVbRes,
        ID3D12Resource* staticIbRes,
        const firedodo_dxr_static::GeometryRange& range,
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    bool recordStaticArenaBLASBuildIfNeeded(
        ID3D12GraphicsCommandList4* cmdList4,
        ID3D12Resource* staticVbRes,
        ID3D12Resource* staticIbRes,
        const firedodo_dxr_static::GeometryRange& range,
        const firedodo_dxr_static::GeometryKey& candidate) noexcept;

    bool ensureDxrUploadBufferSlice(
        ID3D12Device5* dev5,
        UINT sliceIdx,
        UINT64 neededBytes,
        ID3D12Resource* (&uploadSlots)[3],
        uint8_t* (&mappedSlots)[3],
        UINT64 (&capSlots)[3],
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        const char* reason) noexcept;

    bool ensureSharedMultiPartBlasScratchBuffer(
        ID3D12Device5* dev5,
        UINT64 maxSingleScratchBytes,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    bool evictUnusedStaticBlasEntriesWithHysteresis(
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        std::vector<std::size_t>* optIoCacheIndices) noexcept;

    void tickStaticBlasCacheIdleFrame(
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    bool tryReuseMultiPartStaticBLASResourcesFromSnapshot(
        ID3D12Device5* dev5,
        ID3D12Resource* staticVbRes,
        ID3D12Resource* staticIbRes,
        std::uint64_t queriedEpoch,
        std::size_t queriedPartCount,
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    bool prepareMultiPartStaticBLASResources(
        ID3D12Device5* dev5,
        ID3D12Resource* staticVbRes,
        ID3D12Resource* staticIbRes,
        const std::vector<FiredodoDxrStaticPartV1>& rawParts,
        const LLVector3& camPos,
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        std::vector<FiredodoDxrStaticPartV1>& outAdmittedParts,
        std::vector<std::size_t>& outCacheIndices,
        bool& outAnyNeedsBuild,
        UINT64& outMaxScratchBytes) noexcept;

    std::uint32_t prepareDynamicSkinnedBLASResources(
        bool dxrEnabled,
        ID3D12Device5* dev5,
        ID3D12Resource* skinnedVbRes,
        std::uint32_t skinnedVertexCount,
        ID3D12Resource* riggedIbRes,
        std::uint32_t riggedIndexCount,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        std::uint32_t* outEffectiveIdxCount = nullptr) noexcept;

    bool recordDynamicSkinnedBLASBuildOrUpdate(
        ID3D12GraphicsCommandList4* cmdList4,
        ID3D12Resource* skinnedVbRes,
        std::uint32_t triVertCount,
        ID3D12Resource* riggedIbRes,
        std::uint32_t effIdxCount) noexcept;

    bool prepareMultiPartDynamicSkinnedBLASResources(
        ID3D12Device5* dev5,
        ID3D12Resource* skinnedVbRes,
        ID3D12Resource* riggedIbRes,
        const std::vector<FiredodoDxrStaticPartV1>& rawParts,
        const std::vector<std::uint64_t>& sliceKeys,
        const std::vector<std::uint64_t>& poseHashes,
        const LLVector3& camPos,
        std::uint64_t completedBridgeFence,
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount,
        std::vector<FiredodoDxrStaticPartV1>& outAdmittedParts,
        std::vector<std::size_t>& outCacheIndices,
        std::vector<SkinnedBlasOp>& outOps,
        std::uint32_t& outRebuilt,
        std::uint32_t& outRefitted,
        std::uint32_t& outReused,
        std::uint32_t& outRetired,
        UINT64& outMaxScratchBytes,
        ID3D12Resource* dynamicVbRes = nullptr,
        ID3D12Resource* dynamicIbRes = nullptr) noexcept;
} // namespace firedodo_d3d12_rtx
