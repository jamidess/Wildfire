// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Persistent viewer-to-native world object, LOD geometry, slice, pose, skinning,
// and material identity registry. Separates logical geometry/LOD/content
// revisions from draw/instance IDs, model matrices, and rigging palettes,
// without trusting raw viewer pointers or (typeMask, numVerts, numIndices)
// metadata as persistent IDs or monotonic content revisions.
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_index_range.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firedodo_native
{
static_assert(sizeof(GrassVertex) == 52u, "GrassVertex must remain tightly packed at 52 bytes");

using WorldObjectRegistryUuid = std::array<std::uint8_t, 16>;

inline constexpr std::size_t kDefaultWorldObjectRegistryMaxObjects = 512u;
inline constexpr std::size_t kDefaultWorldObjectRegistryMaxGeometryAssets = 1024u;
inline constexpr std::size_t kMaxWorldObjectDrawsPerObject = 16u;
inline constexpr std::size_t kMaxWorldObjectLods = 4u;
inline constexpr std::size_t kMaxWorldObjectSkinJoints = 110u;

inline bool validWorldObjectRegistryUuid(const WorldObjectRegistryUuid& uuid) noexcept
{
    for (std::uint8_t b : uuid)
    {
        if (b != 0u) return true;
    }
    return false;
}

enum class WorldObjectRegistryStatus : std::uint8_t
{
    Invalid = 0,
    ObjectCapacity,
    GeometryCapacity,
    SerialExhausted,
    Absent,
    StaleLifetime,
    ObservedUnchanged,
    Inserted,
    Replaced,
    ContentUpdated,
    LodSwitched,
    PoseOrMaterialUpdated,
    Erased
};

enum class WorldDrawResidencyPolicy : std::uint8_t
{
    // Keep rendering the previously published LOD/revision and its matching slice
    // while the newly requested LOD or revision is staged/uploading on COPY.
    KeepPublishedUntilReady = 0,
    // Immediately emit the target LOD/revision and slice; if not yet published in
    // CopyQueueGeometryCache mode, the tick reports PendingCopy.
    RequireTargetRevision
};

struct WorldGeometryAssetKey
{
    WorldObjectRegistryUuid assetUuid{};
    std::uint8_t lod = 0;
    std::uint32_t batchOrdinal = 0;
    bool sharedAsset = false;

    bool valid() const noexcept
    {
        return validWorldObjectRegistryUuid(assetUuid) && lod < kMaxWorldObjectLods;
    }
};

struct WorldGeometryPayloadObservation
{
    WorldGeometryAssetKey key{};
    // Borrowed observation of the viewer's LLVertexBuffer* address only; never
    // used as a native bufferId or lookup key.
    std::uintptr_t bufferLifetimeCookie = 0;
    // Informational viewer metadata e.g. (typeMask<<32)^(numVerts<<16)^numIndices;
    // tracked for telemetry only and never trusted as contentRevision.
    std::uint64_t viewerMetadataCookie = 0;
    std::vector<GrassVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;

    bool validPayload() const noexcept
    {
        if (!key.valid() || !bufferLifetimeCookie || vertices.empty() || indices.empty() ||
            (indices.size() % 3u) != 0u)
            return false;
        if (vertices.size() > GrassSnapshot::maxVertices || indices.size() > GrassSnapshot::maxIndices)
            return false;
        for (const auto& v : vertices)
        {
            for (float c : v.position) if (!std::isfinite(c)) return false;
            for (float c : v.normal) if (!std::isfinite(c)) return false;
            for (float c : v.uv) if (!std::isfinite(c)) return false;
            for (float c : v.weights) if (!std::isfinite(c)) return false;
        }
        for (std::uint32_t idx : indices)
        {
            if (idx >= vertices.size()) return false;
        }
        if (indexCount == 0u || (indexCount % 3u) != 0u)
            return false;
        return nativeDrawIndexRangeFits(firstIndex, indexCount, indices.size());
    }
};

struct WorldDrawDynamicMaterialState
{
    bool enabled = false;
    std::array<float, 4> uvRow0{1.f, 0.f, 0.f, 0.f};
    std::array<float, 4> uvRow1{0.f, 1.f, 0.f, 0.f};
    std::array<float, 4> baseColorFactor{1.f, 1.f, 1.f, 1.f};
    std::array<float, 3> emissiveFactor{0.f, 0.f, 0.f};
    bool waterOpticsEnabled = false;
    float waterWaveAmplitude = 0.f;

    bool valid() const noexcept
    {
        for (float v : uvRow0) if (!std::isfinite(v)) return false;
        for (float v : uvRow1) if (!std::isfinite(v)) return false;
        for (float v : baseColorFactor) if (!std::isfinite(v)) return false;
        for (float v : emissiveFactor) if (!std::isfinite(v)) return false;
        return std::isfinite(waterWaveAmplitude);
    }

    bool operator==(const WorldDrawDynamicMaterialState& o) const noexcept
    {
        return enabled == o.enabled &&
               uvRow0 == o.uvRow0 &&
               uvRow1 == o.uvRow1 &&
               baseColorFactor == o.baseColorFactor &&
               emissiveFactor == o.emissiveFactor &&
               waterOpticsEnabled == o.waterOpticsEnabled &&
               waterWaveAmplitude == o.waterWaveAmplitude;
    }

    bool operator!=(const WorldDrawDynamicMaterialState& o) const noexcept
    {
        return !(*this == o);
    }
};

struct WorldDrawPoseAndStateObservation
{
    std::array<float, 16> modelMatrix{
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    std::vector<std::array<float, 12>> skinJoints;
    WorldDrawDynamicMaterialState dynamicMaterial{};

    bool valid() const noexcept
    {
        for (float v : modelMatrix) if (!std::isfinite(v)) return false;
        if (skinJoints.size() > kMaxWorldObjectSkinJoints) return false;
        for (const auto& joint : skinJoints)
        {
            for (float v : joint) if (!std::isfinite(v)) return false;
        }
        return dynamicMaterial.valid();
    }
};

struct WorldRetiredBufferNotice
{
    Id bufferId = 0;
    std::uint64_t removalRevision = 0;
};

struct WorldObjectRegistryMutationReceipt
{
    WorldObjectRegistryStatus status = WorldObjectRegistryStatus::Invalid;
    Id objectId = 0;
    Id drawId = 0;
    Id bufferId = 0;
    std::uint64_t contentRevision = 0;
    std::uint8_t activeLod = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint64_t poseRevision = 0;
    std::uint64_t riggingRevision = 0;
    std::uint64_t materialRevision = 0;

    bool geometryBufferUpdated = false;
    bool poseUpdated = false;
    bool riggingPaletteUpdated = false;
    bool dynamicMaterialUpdated = false;
    bool hadCookieCollisionRetirement = false;

    std::vector<Id> retiredObjectIds;
    std::vector<Id> retiredDrawIds;
    std::vector<WorldRetiredBufferNotice> retiredBuffers;

    bool accepted() const noexcept
    {
        return status == WorldObjectRegistryStatus::ObservedUnchanged ||
               status == WorldObjectRegistryStatus::Inserted ||
               status == WorldObjectRegistryStatus::Replaced ||
               status == WorldObjectRegistryStatus::ContentUpdated ||
               status == WorldObjectRegistryStatus::LodSwitched ||
               status == WorldObjectRegistryStatus::PoseOrMaterialUpdated ||
               status == WorldObjectRegistryStatus::Erased;
    }
};

struct WorldResolvedDrawBinding
{
    Id objectId = 0;
    Id drawId = 0;
    Id vertexBufferId = 0;
    std::uint64_t vertexBufferRevision = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint8_t resolvedLod = 0;
    Id targetBufferId = 0;
    std::uint64_t targetContentRevision = 0;
    std::uint8_t targetLod = 0;
    bool usingPublishedFallback = false;
    bool targetPendingPublication = false;
    std::uint64_t poseRevision = 0;
    std::uint64_t riggingRevision = 0;
    std::uint64_t materialRevision = 0;
    std::array<float, 16> modelMatrix{
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    std::vector<std::array<float, 12>> skinJoints;
    WorldDrawDynamicMaterialState dynamicMaterial{};

    bool valid() const noexcept
    {
        return objectId != 0 && drawId != 0 && vertexBufferId != 0 &&
               vertexBufferRevision != 0 && indexCount != 0 && (indexCount % 3u) == 0u;
    }
};

struct WorldGeometryAssetSnapshotView
{
    Id bufferId = 0;
    std::uint64_t contentRevision = 0;
    WorldGeometryAssetKey key{};
    Id ownerObjectId = 0;
    std::uint32_t activeRefCount = 0;
    std::uintptr_t lastBufferLifetimeCookie = 0;
    std::uint64_t lastViewerMetadataCookie = 0;
    const std::vector<GrassVertex>* vertices = nullptr;
    const std::vector<std::uint32_t>* indices = nullptr;

    bool valid() const noexcept
    {
        return bufferId != 0 && contentRevision != 0 && vertices != nullptr && indices != nullptr;
    }
};

struct WorldDrawStateSnapshotView
{
    Id objectId = 0;
    Id drawId = 0;
    std::uint8_t activeLod = 0;
    std::uint64_t poseRevision = 0;
    std::uint64_t riggingRevision = 0;
    std::uint64_t materialRevision = 0;
    const std::array<float, 16>* modelMatrix = nullptr;
    const std::vector<std::array<float, 12>>* skinJoints = nullptr;
    const WorldDrawDynamicMaterialState* dynamicMaterial = nullptr;

    bool valid() const noexcept
    {
        return objectId != 0 && drawId != 0 && modelMatrix != nullptr &&
               skinJoints != nullptr && dynamicMaterial != nullptr;
    }
};

struct WorldRegisteredDrawSlotKey
{
    WorldObjectRegistryUuid objectUuid{};
    std::uintptr_t objectLifetimeCookie = 0;
    Id objectId = 0;
    std::uint32_t drawSlot = 0;
    Id drawId = 0;
    std::uint8_t activeLod = 0;
    Id activeBufferId = 0;
    std::uint64_t activeContentRevision = 0;
    std::uint64_t poseRevision = 0;
    std::uint64_t riggingRevision = 0;
    std::uint64_t materialRevision = 0;
    std::uint64_t lastObservedFrame = 0;

    bool valid() const noexcept
    {
        return validWorldObjectRegistryUuid(objectUuid) && objectLifetimeCookie != 0 &&
               objectId != 0 && drawSlot < kMaxWorldObjectDrawsPerObject &&
               drawId != 0 && activeBufferId != 0 && activeContentRevision != 0;
    }
};

struct WorldObjectRegistryTelemetry
{
    std::uint64_t objectsInserted = 0;
    std::uint64_t objectsReplaced = 0;
    std::uint64_t objectsErased = 0;
    std::uint64_t cookieCollisionRetirements = 0;
    std::uint64_t drawsInserted = 0;
    std::uint64_t drawsRetired = 0;
    std::uint64_t geometryAssetsCreated = 0;
    std::uint64_t geometryAssetsUpdated = 0;
    std::uint64_t geometryAssetsRetired = 0;
    std::uint64_t unchangedGeometryObservations = 0;
    std::uint64_t drawableRebuildPreservedCount = 0;
    std::uint64_t inPlaceContentUpdatesWithSameMetadata = 0;
    std::uint64_t shrinkingBufferUpdates = 0;
    std::uint64_t lodSwitches = 0;
    std::uint64_t cachedLodSwitchReuses = 0;
    std::uint64_t poseOnlyUpdates = 0;
    std::uint64_t riggingOnlyUpdates = 0;
    std::uint64_t materialOnlyUpdates = 0;
    std::uint64_t fallbackDrawsResolved = 0;
    std::uint64_t viewerPoolDrawsObserved = 0;
    std::uint64_t viewerPoolDrawsResolved = 0;
    std::uint64_t staleFrameEvictions = 0;
};

enum class ViewerWorldDrawDomain : std::uint32_t
{
    Invalid = 0,
    SimpleOpaque = 1,
    SimpleAlphaMask = 2,
    Grass = 3,
    SimpleProbeSource = 4,
    AlphaMaskProbeSource = 5
};

struct ViewerWorldDrawIdentityDescriptor
{
    ViewerWorldDrawDomain domain = ViewerWorldDrawDomain::Invalid;
    std::uint64_t frame = 0;
    std::uint64_t backendEpoch = 0;
    // Persistent logical owner UUID when known (e.g. draw->mFiredodoOwnerID or draw->mAvatar->getID()).
    WorldObjectRegistryUuid ownerUuid{};
    // Optional lifetime cookie of the logical owner (e.g. LLVOAvatar* or LLMeshSkinInfo*);
    // NEVER set to LLVertexBuffer* unless no owner/material/texture/pool identity exists.
    std::uintptr_t ownerLifetimeCookie = 0;
    // True only when ownerLifetimeCookie is a 1:1 C++ object address for ownerUuid whose
    // reuse by a different ownerUuid proves the previous object was destroyed.
    bool exclusiveOwnerCookie = false;
    std::uint64_t skinHash = 0;
    std::uint64_t faceMask = 0;
    WorldObjectRegistryUuid materialUuid{};
    WorldObjectRegistryUuid textureUuid{};
    std::uint64_t textureResourceId = 0;
    // Stable draw ordinal within the (ownerUuid, skinHash, faceMask, materialUuid, textureUuid, textureResourceId)
    // bucket during the current pass capture.
    std::uint32_t bucketDrawOrdinal = 0;
    // Texture-split sub-batch group index (0..N-1) and bound texture unit index.
    std::uint32_t groupOrdinal = 0;
    std::uint32_t textureUnitIndex = 0;
    std::uint8_t lod = 0;
    // Borrowed observation of the viewer's LLVertexBuffer* address; tracked for VBO-rebuild
    // telemetry and NEVER used as the native bufferId or object lookup key.
    std::uintptr_t bufferLifetimeCookie = 0;
    // Informational viewer metadata e.g. (typeMask<<32)^(numVerts<<16)^numIndices;
    // tracked for telemetry only and NEVER trusted as contentRevision.
    std::uint64_t viewerMetadataCookie = 0;

    bool valid() const noexcept
    {
        return domain != ViewerWorldDrawDomain::Invalid &&
               lod < kMaxWorldObjectLods &&
               bufferLifetimeCookie != 0;
    }
};

// Per-pass bucket counter that assigns a deterministic 0-based draw ordinal within each
// logical (domain, ownerUuid, skinHash, faceMask, materialUuid, textureUuid, textureResourceId,
// groupOrdinal, textureUnitIndex) bucket during a capture pass, so culling of unrelated
// batches in the pool does not perturb this batch's logical ordinal.
class ViewerWorldCaptureBucketCounter
{
private:
    struct BucketEntry
    {
        std::uint64_t hashLow = 0;
        std::uint64_t hashHigh = 0;
        std::uint32_t nextOrdinal = 0;
    };
    std::vector<BucketEntry> mBuckets;

    static void fnvMixBytes(std::uint64_t& h, const void* data, std::size_t len) noexcept
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < len; ++i)
        {
            h ^= static_cast<std::uint64_t>(bytes[i]);
            h *= 1099511628211ull;
        }
    }

    static void fnvMixU64(std::uint64_t& h, std::uint64_t v) noexcept
    {
        fnvMixBytes(h, &v, sizeof(v));
    }

public:
    void reset() noexcept { mBuckets.clear(); }

    std::uint32_t nextOrdinal(const ViewerWorldDrawIdentityDescriptor& desc)
    {
        const bool hasOwner = validWorldObjectRegistryUuid(desc.ownerUuid);
        const std::uint64_t groupChunk =
            desc.groupOrdinal / static_cast<std::uint32_t>(kMaxWorldObjectDrawsPerObject);
        std::uint64_t h1 = 14695981039346656037ull;
        std::uint64_t h2 = 1099511628211ull ^ 0x9e3779b97f4a7c15ull;
        const std::uint64_t dom = static_cast<std::uint64_t>(desc.domain);
        fnvMixU64(h1, dom);
        fnvMixBytes(h1, desc.ownerUuid.data(), desc.ownerUuid.size());
        fnvMixU64(h1, desc.skinHash);
        fnvMixU64(h1, desc.faceMask);
        fnvMixBytes(h1, desc.materialUuid.data(), desc.materialUuid.size());
        if (!hasOwner)
        {
            fnvMixBytes(h1, desc.textureUuid.data(), desc.textureUuid.size());
            fnvMixU64(h1, desc.textureResourceId);
        }
        fnvMixU64(h1, groupChunk);

        fnvMixBytes(h2, desc.materialUuid.data(), desc.materialUuid.size());
        fnvMixBytes(h2, desc.ownerUuid.data(), desc.ownerUuid.size());
        fnvMixU64(h2, desc.skinHash ^ (dom << 32));
        fnvMixU64(h2, desc.faceMask);
        if (!hasOwner)
        {
            fnvMixU64(h2, desc.textureResourceId);
            fnvMixBytes(h2, desc.textureUuid.data(), desc.textureUuid.size());
        }
        fnvMixU64(h2, groupChunk);

        for (auto& b : mBuckets)
        {
            if (b.hashLow == h1 && b.hashHigh == h2)
                return b.nextOrdinal++;
        }
        mBuckets.push_back({h1, h2, 1u});
        return 0u;
    }
};

inline void deriveViewerWorldDrawObjectIdentity(
    const ViewerWorldDrawIdentityDescriptor& desc,
    WorldObjectRegistryUuid& outObjectUuid,
    std::uintptr_t& outObjectLifetimeCookie,
    std::uint32_t& outDrawSlot,
    WorldGeometryAssetKey& outAssetKey) noexcept
{
    auto mixBytes = [](std::uint64_t& h, const void* data, std::size_t len) noexcept
    {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < len; ++i)
        {
            h ^= static_cast<std::uint64_t>(bytes[i]);
            h *= 1099511628211ull;
        }
    };
    auto mixU64 = [&](std::uint64_t& h, std::uint64_t v) noexcept
    {
        mixBytes(h, &v, sizeof(v));
    };
    auto splitMix64 = [](std::uint64_t x) noexcept -> std::uint64_t
    {
        x += 0x9e3779b97f4a7c15ull;
        x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
        return x ^ (x >> 31);
    };

    const bool hasOwner = validWorldObjectRegistryUuid(desc.ownerUuid);
    const std::uint32_t groupChunk =
        desc.groupOrdinal / static_cast<std::uint32_t>(kMaxWorldObjectDrawsPerObject);
    outDrawSlot =
        desc.groupOrdinal % static_cast<std::uint32_t>(kMaxWorldObjectDrawsPerObject);

    std::uint64_t objLow = 14695981039346656037ull;
    std::uint64_t objHigh = 0x84222325449b4c2full;
    mixU64(objLow, static_cast<std::uint64_t>(desc.domain));
    mixBytes(objLow, desc.ownerUuid.data(), desc.ownerUuid.size());
    mixU64(objLow, desc.skinHash);
    mixU64(objLow, desc.faceMask);
    mixBytes(objLow, desc.materialUuid.data(), desc.materialUuid.size());
    if (!hasOwner)
    {
        mixBytes(objLow, desc.textureUuid.data(), desc.textureUuid.size());
        mixU64(objLow, desc.textureResourceId);
    }
    mixU64(objLow, desc.bucketDrawOrdinal);
    mixU64(objLow, groupChunk);

    mixU64(objHigh, groupChunk);
    mixU64(objHigh, desc.bucketDrawOrdinal);
    if (!hasOwner)
    {
        mixU64(objHigh, desc.textureResourceId);
        mixBytes(objHigh, desc.textureUuid.data(), desc.textureUuid.size());
    }
    mixBytes(objHigh, desc.materialUuid.data(), desc.materialUuid.size());
    mixU64(objHigh, desc.faceMask);
    mixU64(objHigh, desc.skinHash);
    mixBytes(objHigh, desc.ownerUuid.data(), desc.ownerUuid.size());
    mixU64(objHigh, static_cast<std::uint64_t>(desc.domain));

    objLow = splitMix64(objLow);
    objHigh = splitMix64(objHigh ^ objLow);
    if (objLow == 0ull && objHigh == 0ull)
        objLow = 1ull;
    std::memcpy(outObjectUuid.data(), &objLow, 8u);
    std::memcpy(outObjectUuid.data() + 8u, &objHigh, 8u);

    if (desc.exclusiveOwnerCookie && desc.ownerLifetimeCookie != 0u)
    {
        std::uint64_t cookieHash = 14695981039346656037ull;
        mixU64(cookieHash, static_cast<std::uint64_t>(desc.ownerLifetimeCookie));
        mixU64(cookieHash, static_cast<std::uint64_t>(desc.domain));
        mixU64(cookieHash, desc.bucketDrawOrdinal);
        mixU64(cookieHash, groupChunk);
        cookieHash = splitMix64(cookieHash);
        outObjectLifetimeCookie = static_cast<std::uintptr_t>(cookieHash ? cookieHash : 1ull);
    }
    else
    {
        std::uint64_t cookieHash = splitMix64(
            objLow ^ objHigh ^ static_cast<std::uint64_t>(desc.ownerLifetimeCookie));
        if (cookieHash == 0ull)
            cookieHash = 1ull;
        outObjectLifetimeCookie = static_cast<std::uintptr_t>(cookieHash);
    }

    std::uint64_t assetLow = splitMix64(objLow ^ (static_cast<std::uint64_t>(outDrawSlot) + 1ull));
    std::uint64_t assetHigh = splitMix64(
        objHigh ^ desc.textureResourceId ^
        (static_cast<std::uint64_t>(desc.textureUnitIndex) << 32) ^
        static_cast<std::uint64_t>(desc.groupOrdinal));
    mixBytes(assetLow, desc.textureUuid.data(), desc.textureUuid.size());
    assetLow = splitMix64(assetLow);
    if (assetLow == 0ull && assetHigh == 0ull)
        assetLow = 1ull;
    std::memcpy(outAssetKey.assetUuid.data(), &assetLow, 8u);
    std::memcpy(outAssetKey.assetUuid.data() + 8u, &assetHigh, 8u);
    outAssetKey.lod = desc.lod;
    outAssetKey.batchOrdinal = desc.groupOrdinal;
    outAssetKey.sharedAsset = false;
}

class NativeWorldObjectRegistry
{
private:
    struct GeometryAssetEntry
    {
        bool occupied = false;
        Id bufferId = 0;
        std::uint64_t contentRevision = 0;
        WorldGeometryAssetKey key{};
        // Zero when key.sharedAsset == true; otherwise the owning ObjectEntry::objectId.
        Id ownerObjectId = 0;
        std::uint32_t activeRefCount = 0;
        std::uintptr_t lastBufferLifetimeCookie = 0;
        std::uint64_t lastViewerMetadataCookie = 0;
        std::vector<GrassVertex> vertices;
        std::vector<std::uint32_t> indices;
    };

    struct LodBindingRecord
    {
        bool bound = false;
        Id bufferId = 0;
        std::uint64_t contentRevision = 0;
        std::uint32_t firstIndex = 0;
        std::uint32_t indexCount = 0;
        std::uint8_t lod = 0;
        std::uint32_t batchOrdinal = 0;
    };

    struct DrawSlotEntry
    {
        bool active = false;
        Id drawId = 0;
        std::uint8_t activeLod = 0;
        std::array<LodBindingRecord, kMaxWorldObjectLods> lodBindings{};
        LodBindingRecord publishedFallback{};
        LodBindingRecord previousBinding{};
        std::uint64_t poseRevision = 0;
        std::uint64_t riggingRevision = 0;
        std::uint64_t materialRevision = 0;
        std::array<float, 16> modelMatrix{
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f};
        std::vector<std::array<float, 12>> skinJoints;
        WorldDrawDynamicMaterialState dynamicMaterial{};
    };

    struct ObjectEntry
    {
        bool occupied = false;
        WorldObjectRegistryUuid objectUuid{};
        std::uintptr_t objectLifetimeCookie = 0;
        Id objectId = 0;
        std::uint64_t lastObservedFrame = 0;
        std::array<DrawSlotEntry, kMaxWorldObjectDrawsPerObject> draws{};
    };

    std::vector<ObjectEntry> mObjects;
    std::vector<GeometryAssetEntry> mGeometryAssets;
    std::size_t mMaxObjects = 0;
    std::size_t mMaxGeometryAssets = 0;
    std::size_t mLiveObjectCount = 0;
    std::size_t mLiveGeometryCount = 0;
    Id mNextSerial = 1;
    std::uint64_t mCurrentObservationFrame = 0;
    WorldObjectRegistryTelemetry mTelemetry{};

    bool canReserveSerials(std::size_t count) const noexcept
    {
        if (!mNextSerial || mNextSerial == invalidCompletion || count == 0u)
            return false;
        return static_cast<Id>(count) <= (invalidCompletion - mNextSerial);
    }

    Id allocateSerial() noexcept
    {
        const Id s = mNextSerial;
        ++mNextSerial;
        return s;
    }

    static bool sameGeometryPayload(
        const std::vector<GrassVertex>& aVerts,
        const std::vector<std::uint32_t>& aIdx,
        const std::vector<GrassVertex>& bVerts,
        const std::vector<std::uint32_t>& bIdx) noexcept
    {
        if (aVerts.size() != bVerts.size() || aIdx.size() != bIdx.size())
            return false;
        if (!aVerts.empty() &&
            std::memcmp(aVerts.data(), bVerts.data(), aVerts.size() * sizeof(GrassVertex)) != 0)
            return false;
        if (!aIdx.empty() &&
            std::memcmp(aIdx.data(), bIdx.data(), aIdx.size() * sizeof(std::uint32_t)) != 0)
            return false;
        return true;
    }

    std::size_t findObjectByUuid(const WorldObjectRegistryUuid& uuid) const noexcept
    {
        for (std::size_t i = 0; i < mObjects.size(); ++i)
        {
            if (mObjects[i].occupied && mObjects[i].objectUuid == uuid)
                return i;
        }
        return mObjects.size();
    }

    std::size_t findObjectByCookieCollision(
        const WorldObjectRegistryUuid& incomingUuid,
        std::uintptr_t cookie) const noexcept
    {
        for (std::size_t i = 0; i < mObjects.size(); ++i)
        {
            if (mObjects[i].occupied &&
                mObjects[i].objectLifetimeCookie == cookie &&
                mObjects[i].objectUuid != incomingUuid)
            {
                return i;
            }
        }
        return mObjects.size();
    }

    std::size_t findFreeObjectSlot() const noexcept
    {
        for (std::size_t i = 0; i < mObjects.size(); ++i)
        {
            if (!mObjects[i].occupied) return i;
        }
        return mObjects.size();
    }

    std::size_t findGeometryByBufferId(Id bufferId) const noexcept
    {
        if (!bufferId || bufferId == invalidCompletion) return mGeometryAssets.size();
        for (std::size_t i = 0; i < mGeometryAssets.size(); ++i)
        {
            if (mGeometryAssets[i].occupied && mGeometryAssets[i].bufferId == bufferId)
                return i;
        }
        return mGeometryAssets.size();
    }

    std::size_t findGeometryByKey(const WorldGeometryAssetKey& key, Id ownerObjectId) const noexcept
    {
        const Id effectiveOwner = key.sharedAsset ? Id{0} : ownerObjectId;
        for (std::size_t i = 0; i < mGeometryAssets.size(); ++i)
        {
            const auto& g = mGeometryAssets[i];
            if (!g.occupied) continue;
            if (g.key.sharedAsset == key.sharedAsset &&
                g.key.lod == key.lod &&
                g.key.batchOrdinal == key.batchOrdinal &&
                g.key.assetUuid == key.assetUuid &&
                g.ownerObjectId == effectiveOwner)
            {
                return i;
            }
        }
        return mGeometryAssets.size();
    }

    std::size_t findFreeGeometrySlot() const noexcept
    {
        for (std::size_t i = 0; i < mGeometryAssets.size(); ++i)
        {
            if (!mGeometryAssets[i].occupied) return i;
        }
        return mGeometryAssets.size();
    }

    void releaseBufferReference(
        Id bufferId,
        std::vector<WorldRetiredBufferNotice>& outRetiredBuffers) noexcept
    {
        const std::size_t gIdx = findGeometryByBufferId(bufferId);
        if (gIdx >= mGeometryAssets.size()) return;
        auto& g = mGeometryAssets[gIdx];
        if (g.activeRefCount > 0u)
            --g.activeRefCount;
        if (g.activeRefCount == 0u)
        {
            const Id removalRev = allocateSerial();
            outRetiredBuffers.push_back({g.bufferId, removalRev});
            g = GeometryAssetEntry{};
            if (mLiveGeometryCount > 0u) --mLiveGeometryCount;
            ++mTelemetry.geometryAssetsRetired;
        }
    }

    std::size_t countRetiringBuffersForObject(std::size_t objIdx) const noexcept
    {
        if (objIdx >= mObjects.size() || !mObjects[objIdx].occupied) return 0u;
        const auto& obj = mObjects[objIdx];
        std::size_t count = 0u;
        for (std::size_t gIdx = 0; gIdx < mGeometryAssets.size(); ++gIdx)
        {
            const auto& g = mGeometryAssets[gIdx];
            if (!g.occupied || g.activeRefCount == 0u) continue;
            std::uint32_t refsFromObj = 0u;
            for (const auto& d : obj.draws)
            {
                if (!d.active) continue;
                for (const auto& lb : d.lodBindings)
                {
                    if (lb.bound && lb.bufferId == g.bufferId)
                        ++refsFromObj;
                }
            }
            if (refsFromObj >= g.activeRefCount)
                ++count;
        }
        return count;
    }

    void retireObjectSlot(
        std::size_t objIdx,
        WorldObjectRegistryMutationReceipt& ioReceipt) noexcept
    {
        if (objIdx >= mObjects.size() || !mObjects[objIdx].occupied) return;
        auto& obj = mObjects[objIdx];
        ioReceipt.retiredObjectIds.push_back(obj.objectId);
        for (auto& d : obj.draws)
        {
            if (!d.active) continue;
            ioReceipt.retiredDrawIds.push_back(d.drawId);
            ++mTelemetry.drawsRetired;
            for (auto& lb : d.lodBindings)
            {
                if (lb.bound)
                {
                    releaseBufferReference(lb.bufferId, ioReceipt.retiredBuffers);
                    lb = LodBindingRecord{};
                }
            }
            d = DrawSlotEntry{};
        }
        obj = ObjectEntry{};
        if (mLiveObjectCount > 0u) --mLiveObjectCount;
    }

public:
    explicit NativeWorldObjectRegistry(
        std::size_t maxObjects = kDefaultWorldObjectRegistryMaxObjects,
        std::size_t maxGeometryAssets = kDefaultWorldObjectRegistryMaxGeometryAssets,
        Id firstSerial = 1)
        : mMaxObjects(maxObjects),
          mMaxGeometryAssets(maxGeometryAssets),
          mNextSerial(firstSerial)
    {
        if (mMaxObjects > 0u && mMaxGeometryAssets > 0u &&
            mNextSerial > 0u && mNextSerial != invalidCompletion)
        {
            mObjects.resize(mMaxObjects);
            mGeometryAssets.resize(mMaxGeometryAssets);
        }
        else
        {
            mMaxObjects = 0u;
            mMaxGeometryAssets = 0u;
        }
    }

    NativeWorldObjectRegistry(const NativeWorldObjectRegistry&) = delete;
    NativeWorldObjectRegistry& operator=(const NativeWorldObjectRegistry&) = delete;
    NativeWorldObjectRegistry(NativeWorldObjectRegistry&&) = default;
    NativeWorldObjectRegistry& operator=(NativeWorldObjectRegistry&&) = default;

    bool valid() const noexcept
    {
        return mMaxObjects > 0u && mMaxGeometryAssets > 0u &&
               mNextSerial > 0u && mNextSerial != invalidCompletion;
    }

    std::size_t liveObjectCount() const noexcept { return mLiveObjectCount; }
    std::size_t liveGeometryAssetCount() const noexcept { return mLiveGeometryCount; }
    std::size_t maxObjects() const noexcept { return mMaxObjects; }
    std::size_t maxGeometryAssets() const noexcept { return mMaxGeometryAssets; }
    Id nextSerial() const noexcept { return mNextSerial; }
    const WorldObjectRegistryTelemetry& telemetry() const noexcept { return mTelemetry; }

    WorldGeometryAssetSnapshotView findGeometryAsset(Id bufferId) const noexcept
    {
        const std::size_t idx = findGeometryByBufferId(bufferId);
        if (idx >= mGeometryAssets.size()) return {};
        const auto& g = mGeometryAssets[idx];
        WorldGeometryAssetSnapshotView view{};
        view.bufferId = g.bufferId;
        view.contentRevision = g.contentRevision;
        view.key = g.key;
        view.ownerObjectId = g.ownerObjectId;
        view.activeRefCount = g.activeRefCount;
        view.lastBufferLifetimeCookie = g.lastBufferLifetimeCookie;
        view.lastViewerMetadataCookie = g.lastViewerMetadataCookie;
        view.vertices = &g.vertices;
        view.indices = &g.indices;
        return view;
    }

    WorldDrawStateSnapshotView findDrawState(Id drawId) const noexcept
    {
        if (!drawId || drawId == invalidCompletion) return {};
        for (const auto& obj : mObjects)
        {
            if (!obj.occupied) continue;
            for (const auto& d : obj.draws)
            {
                if (d.active && d.drawId == drawId)
                {
                    WorldDrawStateSnapshotView view{};
                    view.objectId = obj.objectId;
                    view.drawId = d.drawId;
                    view.activeLod = d.activeLod;
                    view.poseRevision = d.poseRevision;
                    view.riggingRevision = d.riggingRevision;
                    view.materialRevision = d.materialRevision;
                    view.modelMatrix = &d.modelMatrix;
                    view.skinJoints = &d.skinJoints;
                    view.dynamicMaterial = &d.dynamicMaterial;
                    return view;
                }
            }
        }
        return {};
    }

    // Observe or update an object's draw slot at a given LOD with canonical CPU
    // vertex/index payload and pose/rigging/material state.
    WorldObjectRegistryMutationReceipt upsertObjectLodDraw(
        const WorldObjectRegistryUuid& objectUuid,
        std::uintptr_t objectLifetimeCookie,
        std::uint32_t drawSlot,
        const WorldGeometryPayloadObservation& geometryObs,
        const WorldDrawPoseAndStateObservation& poseObs = {})
    {
        WorldObjectRegistryMutationReceipt receipt{};
        if (!valid() || !validWorldObjectRegistryUuid(objectUuid) || !objectLifetimeCookie ||
            drawSlot >= kMaxWorldObjectDrawsPerObject ||
            !geometryObs.validPayload() || !poseObs.valid())
        {
            receipt.status = WorldObjectRegistryStatus::Invalid;
            return receipt;
        }

        const std::size_t collisionIdx = findObjectByCookieCollision(objectUuid, objectLifetimeCookie);
        const std::size_t existingUuidIdx = findObjectByUuid(objectUuid);
        const bool hasCookieCollision = (collisionIdx < mObjects.size());
        const bool hasExistingUuid = (existingUuidIdx < mObjects.size());
        const bool replacingUuidCookie =
            hasExistingUuid && (mObjects[existingUuidIdx].objectLifetimeCookie != objectLifetimeCookie);

        // Check object capacity before any mutation.
        if (!hasExistingUuid && !hasCookieCollision && mLiveObjectCount >= mMaxObjects)
        {
            receipt.status = WorldObjectRegistryStatus::ObjectCapacity;
            return receipt;
        }

        // Conservatively bound serials needed for this transaction:
        //retiring collision object + retiring replaced UUID object + old LOD buffer release +
        //objectId + drawId + bufferId + contentRevision + pose + rigging + material (<= 16 + retiring).
        const std::size_t retiringSerials =
            (hasCookieCollision ? countRetiringBuffersForObject(collisionIdx) : 0u) +
            (replacingUuidCookie ? countRetiringBuffersForObject(existingUuidIdx) : 0u) + 12u;
        if (!canReserveSerials(retiringSerials))
        {
            receipt.status = WorldObjectRegistryStatus::SerialExhausted;
            return receipt;
        }

        // Determine if a new geometry asset slot will be needed before mutating.
        Id preExistingObjectId = 0;
        if (hasExistingUuid && !replacingUuidCookie)
            preExistingObjectId = mObjects[existingUuidIdx].objectId;
        const std::size_t existingGeomIdx =
            (preExistingObjectId != 0 || geometryObs.key.sharedAsset)
                ? findGeometryByKey(geometryObs.key, preExistingObjectId)
                : mGeometryAssets.size();
        const std::size_t reclaimableGeomSlots =
            (hasCookieCollision ? countRetiringBuffersForObject(collisionIdx) : 0u) +
            (replacingUuidCookie ? countRetiringBuffersForObject(existingUuidIdx) : 0u);
        if (existingGeomIdx >= mGeometryAssets.size() &&
            mLiveGeometryCount >= mMaxGeometryAssets + reclaimableGeomSlots)
        {
            receipt.status = WorldObjectRegistryStatus::GeometryCapacity;
            return receipt;
        }

        // 1. If another live object had the same C++ address (lifetime cookie), it died
        // and its address was reused; retire that stale object first.
        if (hasCookieCollision)
        {
            retireObjectSlot(collisionIdx, receipt);
            receipt.hadCookieCollisionRetirement = true;
            ++mTelemetry.cookieCollisionRetirements;
        }

        // 2. Locate or create the target object entry.
        std::size_t objIdx = findObjectByUuid(objectUuid);
        bool objectWasInserted = false;
        bool objectWasReplaced = false;
        if (objIdx < mObjects.size() && mObjects[objIdx].objectLifetimeCookie != objectLifetimeCookie)
        {
            retireObjectSlot(objIdx, receipt);
            objIdx = mObjects.size();
            objectWasReplaced = true;
            ++mTelemetry.objectsReplaced;
        }
        if (objIdx >= mObjects.size())
        {
            objIdx = findFreeObjectSlot();
            if (objIdx >= mObjects.size())
            {
                receipt.status = WorldObjectRegistryStatus::ObjectCapacity;
                return receipt;
            }
            auto& obj = mObjects[objIdx];
            obj.occupied = true;
            obj.objectUuid = objectUuid;
            obj.objectLifetimeCookie = objectLifetimeCookie;
            obj.objectId = allocateSerial();
            ++mLiveObjectCount;
            if (!objectWasReplaced)
            {
                objectWasInserted = true;
                ++mTelemetry.objectsInserted;
            }
        }

        auto& obj = mObjects[objIdx];
        obj.lastObservedFrame = mCurrentObservationFrame;
        auto& draw = obj.draws[drawSlot];
        bool drawWasInserted = false;
        if (!draw.active)
        {
            draw.active = true;
            draw.drawId = allocateSerial();
            draw.activeLod = geometryObs.key.lod;
            draw.poseRevision = allocateSerial();
            draw.modelMatrix = poseObs.modelMatrix;
            if (!poseObs.skinJoints.empty())
            {
                draw.riggingRevision = allocateSerial();
                draw.skinJoints = poseObs.skinJoints;
                receipt.riggingPaletteUpdated = true;
            }
            if (poseObs.dynamicMaterial.enabled || poseObs.dynamicMaterial.waterOpticsEnabled)
            {
                draw.materialRevision = allocateSerial();
                draw.dynamicMaterial = poseObs.dynamicMaterial;
                receipt.dynamicMaterialUpdated = true;
            }
            else
            {
                draw.materialRevision = 1u;
                draw.dynamicMaterial = poseObs.dynamicMaterial;
            }
            receipt.poseUpdated = true;
            drawWasInserted = true;
            ++mTelemetry.drawsInserted;
        }

        // 3. Resolve or update the logical geometry asset for (key, ownerObjectId).
        const Id effectiveOwner = geometryObs.key.sharedAsset ? Id{0} : obj.objectId;
        std::size_t geomIdx = findGeometryByKey(geometryObs.key, effectiveOwner);
        bool geometryCreated = false;
        bool geometryContentChanged = false;
        if (geomIdx >= mGeometryAssets.size())
        {
            // Check if the draw's target LOD slot already holds an older private buffer that
            // will be released if replaced.
            auto& existingLodSlot = draw.lodBindings[geometryObs.key.lod];
            if (existingLodSlot.bound)
            {
                releaseBufferReference(existingLodSlot.bufferId, receipt.retiredBuffers);
                existingLodSlot = LodBindingRecord{};
            }
            geomIdx = findFreeGeometrySlot();
            if (geomIdx >= mGeometryAssets.size())
            {
                receipt.status = WorldObjectRegistryStatus::GeometryCapacity;
                return receipt;
            }
            auto& g = mGeometryAssets[geomIdx];
            g.occupied = true;
            g.bufferId = allocateSerial();
            g.contentRevision = allocateSerial();
            g.key = geometryObs.key;
            g.ownerObjectId = effectiveOwner;
            g.activeRefCount = 0u;
            g.lastBufferLifetimeCookie = geometryObs.bufferLifetimeCookie;
            g.lastViewerMetadataCookie = geometryObs.viewerMetadataCookie;
            g.vertices = geometryObs.vertices;
            g.indices = geometryObs.indices;
            ++mLiveGeometryCount;
            geometryCreated = true;
            receipt.geometryBufferUpdated = true;
            ++mTelemetry.geometryAssetsCreated;
        }
        else
        {
            auto& g = mGeometryAssets[geomIdx];
            if (sameGeometryPayload(
                    g.vertices, g.indices, geometryObs.vertices, geometryObs.indices))
            {
                if (g.lastBufferLifetimeCookie != 0u &&
                    g.lastBufferLifetimeCookie != geometryObs.bufferLifetimeCookie)
                {
                    ++mTelemetry.drawableRebuildPreservedCount;
                }
                g.lastBufferLifetimeCookie = geometryObs.bufferLifetimeCookie;
                g.lastViewerMetadataCookie = geometryObs.viewerMetadataCookie;
                ++mTelemetry.unchangedGeometryObservations;
            }
            else
            {
                const bool shrunk =
                    geometryObs.vertices.size() < g.vertices.size() ||
                    geometryObs.indices.size() < g.indices.size();
                const bool sameCountsAndMeta =
                    geometryObs.vertices.size() == g.vertices.size() &&
                    geometryObs.indices.size() == g.indices.size() &&
                    (geometryObs.viewerMetadataCookie == 0u ||
                     geometryObs.viewerMetadataCookie == g.lastViewerMetadataCookie);
                g.contentRevision = allocateSerial();
                g.lastBufferLifetimeCookie = geometryObs.bufferLifetimeCookie;
                g.lastViewerMetadataCookie = geometryObs.viewerMetadataCookie;
                g.vertices = geometryObs.vertices;
                g.indices = geometryObs.indices;
                geometryContentChanged = true;
                receipt.geometryBufferUpdated = true;
                ++mTelemetry.geometryAssetsUpdated;
                if (sameCountsAndMeta)
                    ++mTelemetry.inPlaceContentUpdatesWithSameMetadata;
                if (shrunk)
                    ++mTelemetry.shrinkingBufferUpdates;
            }
        }

        auto& g = mGeometryAssets[geomIdx];
        auto& lodSlot = draw.lodBindings[geometryObs.key.lod];
        const bool wasDifferentLod = (draw.activeLod != geometryObs.key.lod);
        const bool wasDifferentSlice =
            !lodSlot.bound ||
            lodSlot.firstIndex != geometryObs.firstIndex ||
            lodSlot.indexCount != geometryObs.indexCount ||
            lodSlot.bufferId != g.bufferId;

        if (!drawWasInserted && draw.lodBindings[draw.activeLod].bound &&
            (geometryContentChanged || wasDifferentLod || wasDifferentSlice))
        {
            draw.previousBinding = draw.lodBindings[draw.activeLod];
        }

        if (!lodSlot.bound || lodSlot.bufferId != g.bufferId)
        {
            if (lodSlot.bound)
                releaseBufferReference(lodSlot.bufferId, receipt.retiredBuffers);
            ++g.activeRefCount;
        }
        lodSlot.bound = true;
        lodSlot.bufferId = g.bufferId;
        lodSlot.contentRevision = g.contentRevision;
        lodSlot.firstIndex = geometryObs.firstIndex;
        lodSlot.indexCount = geometryObs.indexCount;
        lodSlot.lod = geometryObs.key.lod;
        lodSlot.batchOrdinal = geometryObs.key.batchOrdinal;

        if (!draw.publishedFallback.bound)
            draw.publishedFallback = lodSlot;

        if (wasDifferentLod && !drawWasInserted)
        {
            ++mTelemetry.lodSwitches;
            if (!geometryCreated && !geometryContentChanged)
                ++mTelemetry.cachedLodSwitchReuses;
        }
        draw.activeLod = geometryObs.key.lod;

        // 4. Compare and update pose, rigging palette, and dynamic material if draw already existed.
        if (!drawWasInserted)
        {
            if (draw.modelMatrix != poseObs.modelMatrix)
            {
                draw.modelMatrix = poseObs.modelMatrix;
                draw.poseRevision = allocateSerial();
                receipt.poseUpdated = true;
            }
            if (draw.skinJoints != poseObs.skinJoints)
            {
                draw.skinJoints = poseObs.skinJoints;
                draw.riggingRevision = allocateSerial();
                receipt.riggingPaletteUpdated = !draw.skinJoints.empty();
            }
            if (draw.dynamicMaterial != poseObs.dynamicMaterial)
            {
                draw.dynamicMaterial = poseObs.dynamicMaterial;
                draw.materialRevision = allocateSerial();
                receipt.dynamicMaterialUpdated =
                    draw.dynamicMaterial.enabled || draw.dynamicMaterial.waterOpticsEnabled;
            }
        }

        receipt.objectId = obj.objectId;
        receipt.drawId = draw.drawId;
        receipt.bufferId = g.bufferId;
        receipt.contentRevision = g.contentRevision;
        receipt.activeLod = draw.activeLod;
        receipt.firstIndex = lodSlot.firstIndex;
        receipt.indexCount = lodSlot.indexCount;
        receipt.poseRevision = draw.poseRevision;
        receipt.riggingRevision = draw.riggingRevision;
        receipt.materialRevision = draw.materialRevision;

        if (objectWasReplaced)
            receipt.status = WorldObjectRegistryStatus::Replaced;
        else if (objectWasInserted || drawWasInserted)
            receipt.status = WorldObjectRegistryStatus::Inserted;
        else if (geometryCreated || geometryContentChanged)
            receipt.status = WorldObjectRegistryStatus::ContentUpdated;
        else if (wasDifferentLod || wasDifferentSlice)
            receipt.status = WorldObjectRegistryStatus::LodSwitched;
        else if (receipt.poseUpdated || receipt.riggingPaletteUpdated || receipt.dynamicMaterialUpdated)
        {
            if (receipt.poseUpdated && !receipt.riggingPaletteUpdated && !receipt.dynamicMaterialUpdated)
                ++mTelemetry.poseOnlyUpdates;
            if (receipt.riggingPaletteUpdated && !receipt.geometryBufferUpdated)
                ++mTelemetry.riggingOnlyUpdates;
            if (receipt.dynamicMaterialUpdated && !receipt.geometryBufferUpdated)
                ++mTelemetry.materialOnlyUpdates;
            receipt.status = WorldObjectRegistryStatus::PoseOrMaterialUpdated;
        }
        else
            receipt.status = WorldObjectRegistryStatus::ObservedUnchanged;

        return receipt;
    }

    // Update only pose, rigging palette, or dynamic material on an existing object draw
    // without touching or re-uploading any geometry buffer.
    WorldObjectRegistryMutationReceipt updateObjectDrawPoseAndState(
        const WorldObjectRegistryUuid& objectUuid,
        std::uintptr_t objectLifetimeCookie,
        std::uint32_t drawSlot,
        const WorldDrawPoseAndStateObservation& poseObs)
    {
        WorldObjectRegistryMutationReceipt receipt{};
        if (!valid() || !validWorldObjectRegistryUuid(objectUuid) || !objectLifetimeCookie ||
            drawSlot >= kMaxWorldObjectDrawsPerObject || !poseObs.valid())
        {
            receipt.status = WorldObjectRegistryStatus::Invalid;
            return receipt;
        }

        const std::size_t objIdx = findObjectByUuid(objectUuid);
        if (objIdx >= mObjects.size())
        {
            receipt.status = WorldObjectRegistryStatus::Absent;
            return receipt;
        }
        auto& obj = mObjects[objIdx];
        if (obj.objectLifetimeCookie != objectLifetimeCookie)
        {
            receipt.status = WorldObjectRegistryStatus::StaleLifetime;
            return receipt;
        }
        auto& draw = obj.draws[drawSlot];
        if (!draw.active)
        {
            receipt.status = WorldObjectRegistryStatus::Absent;
            return receipt;
        }

        const bool poseDiff = (draw.modelMatrix != poseObs.modelMatrix);
        const bool rigDiff = (draw.skinJoints != poseObs.skinJoints);
        const bool matDiff = (draw.dynamicMaterial != poseObs.dynamicMaterial);
        const std::size_t neededSerials =
            (poseDiff ? 1u : 0u) + (rigDiff ? 1u : 0u) + (matDiff ? 1u : 0u);
        if (neededSerials > 0u && !canReserveSerials(neededSerials))
        {
            receipt.status = WorldObjectRegistryStatus::SerialExhausted;
            return receipt;
        }

        if (poseDiff)
        {
            draw.modelMatrix = poseObs.modelMatrix;
            draw.poseRevision = allocateSerial();
            receipt.poseUpdated = true;
            ++mTelemetry.poseOnlyUpdates;
        }
        if (rigDiff)
        {
            draw.skinJoints = poseObs.skinJoints;
            draw.riggingRevision = allocateSerial();
            receipt.riggingPaletteUpdated = !draw.skinJoints.empty();
            ++mTelemetry.riggingOnlyUpdates;
        }
        if (matDiff)
        {
            draw.dynamicMaterial = poseObs.dynamicMaterial;
            draw.materialRevision = allocateSerial();
            receipt.dynamicMaterialUpdated =
                draw.dynamicMaterial.enabled || draw.dynamicMaterial.waterOpticsEnabled;
            ++mTelemetry.materialOnlyUpdates;
        }

        const auto& activeLodSlot = draw.lodBindings[draw.activeLod];
        const std::size_t gIdx = findGeometryByBufferId(activeLodSlot.bufferId);
        const std::uint64_t latestRev =
            (gIdx < mGeometryAssets.size()) ? mGeometryAssets[gIdx].contentRevision : activeLodSlot.contentRevision;

        receipt.objectId = obj.objectId;
        receipt.drawId = draw.drawId;
        receipt.bufferId = activeLodSlot.bufferId;
        receipt.contentRevision = latestRev;
        receipt.activeLod = draw.activeLod;
        receipt.firstIndex = activeLodSlot.firstIndex;
        receipt.indexCount = activeLodSlot.indexCount;
        receipt.poseRevision = draw.poseRevision;
        receipt.riggingRevision = draw.riggingRevision;
        receipt.materialRevision = draw.materialRevision;
        receipt.status = (neededSerials > 0u)
            ? WorldObjectRegistryStatus::PoseOrMaterialUpdated
            : WorldObjectRegistryStatus::ObservedUnchanged;
        return receipt;
    }

    // Switch an existing draw slot to a previously registered LOD without re-submitting
    // vertex/index arrays (zero geometry upload).
    WorldObjectRegistryMutationReceipt selectObjectDrawCachedLod(
        const WorldObjectRegistryUuid& objectUuid,
        std::uintptr_t objectLifetimeCookie,
        std::uint32_t drawSlot,
        std::uint8_t targetLod) noexcept
    {
        WorldObjectRegistryMutationReceipt receipt{};
        if (!valid() || !validWorldObjectRegistryUuid(objectUuid) || !objectLifetimeCookie ||
            drawSlot >= kMaxWorldObjectDrawsPerObject || targetLod >= kMaxWorldObjectLods)
        {
            receipt.status = WorldObjectRegistryStatus::Invalid;
            return receipt;
        }

        const std::size_t objIdx = findObjectByUuid(objectUuid);
        if (objIdx >= mObjects.size())
        {
            receipt.status = WorldObjectRegistryStatus::Absent;
            return receipt;
        }
        auto& obj = mObjects[objIdx];
        if (obj.objectLifetimeCookie != objectLifetimeCookie)
        {
            receipt.status = WorldObjectRegistryStatus::StaleLifetime;
            return receipt;
        }
        auto& draw = obj.draws[drawSlot];
        if (!draw.active || !draw.lodBindings[targetLod].bound)
        {
            receipt.status = WorldObjectRegistryStatus::Absent;
            return receipt;
        }

        auto& targetSlot = draw.lodBindings[targetLod];
        const std::size_t gIdx = findGeometryByBufferId(targetSlot.bufferId);
        if (gIdx >= mGeometryAssets.size())
        {
            receipt.status = WorldObjectRegistryStatus::Absent;
            return receipt;
        }
        targetSlot.contentRevision = mGeometryAssets[gIdx].contentRevision;

        const bool switched = (draw.activeLod != targetLod);
        if (switched && draw.lodBindings[draw.activeLod].bound)
            draw.previousBinding = draw.lodBindings[draw.activeLod];
        draw.activeLod = targetLod;
        if (switched)
        {
            ++mTelemetry.lodSwitches;
            ++mTelemetry.cachedLodSwitchReuses;
        }

        receipt.objectId = obj.objectId;
        receipt.drawId = draw.drawId;
        receipt.bufferId = targetSlot.bufferId;
        receipt.contentRevision = targetSlot.contentRevision;
        receipt.activeLod = draw.activeLod;
        receipt.firstIndex = targetSlot.firstIndex;
        receipt.indexCount = targetSlot.indexCount;
        receipt.poseRevision = draw.poseRevision;
        receipt.riggingRevision = draw.riggingRevision;
        receipt.materialRevision = draw.materialRevision;
        receipt.status = switched
            ? WorldObjectRegistryStatus::LodSwitched
            : WorldObjectRegistryStatus::ObservedUnchanged;
        return receipt;
    }

    // Erase an object and retire its draws; any geometry buffer whose live reference
    // count reaches zero emits a monotonic removalRevision notice.
    WorldObjectRegistryMutationReceipt eraseObject(
        const WorldObjectRegistryUuid& objectUuid,
        std::uintptr_t objectLifetimeCookie) noexcept
    {
        WorldObjectRegistryMutationReceipt receipt{};
        if (!valid() || !validWorldObjectRegistryUuid(objectUuid) || !objectLifetimeCookie)
        {
            receipt.status = WorldObjectRegistryStatus::Invalid;
            return receipt;
        }

        const std::size_t objIdx = findObjectByUuid(objectUuid);
        if (objIdx >= mObjects.size())
        {
            receipt.status = WorldObjectRegistryStatus::Absent;
            return receipt;
        }
        if (mObjects[objIdx].objectLifetimeCookie != objectLifetimeCookie)
        {
            receipt.status = WorldObjectRegistryStatus::StaleLifetime;
            return receipt;
        }

        const std::size_t retiringBufs = countRetiringBuffersForObject(objIdx);
        if (retiringBufs > 0u && !canReserveSerials(retiringBufs))
        {
            receipt.status = WorldObjectRegistryStatus::SerialExhausted;
            return receipt;
        }

        receipt.objectId = mObjects[objIdx].objectId;
        retireObjectSlot(objIdx, receipt);
        ++mTelemetry.objectsErased;
        receipt.status = WorldObjectRegistryStatus::Erased;
        return receipt;
    }

    // Resolve a draw slot's effective buffer, revision, and slice for a frame tick.
    // `queryPublishedRevision(Id bufferId)` returns the renderer's currently published
    // revision for `bufferId` (or `~0ull` in LegacyUploadAssetCache mode).
    // `requestResidency(Id bufferId)` notifies the renderer that `bufferId` is demanded
    // by this object even if the draw temporarily renders its published fallback LOD.
    template <typename PublishedRevQueryFn, typename RequestResidencyFn>
    bool resolveDrawBinding(
        const WorldObjectRegistryUuid& objectUuid,
        std::uintptr_t objectLifetimeCookie,
        std::uint32_t drawSlot,
        WorldDrawResidencyPolicy policy,
        PublishedRevQueryFn&& queryPublishedRevision,
        RequestResidencyFn&& requestResidency,
        WorldResolvedDrawBinding& outBinding) noexcept
    {
        outBinding = {};
        if (!valid() || !validWorldObjectRegistryUuid(objectUuid) || !objectLifetimeCookie ||
            drawSlot >= kMaxWorldObjectDrawsPerObject)
            return false;

        const std::size_t objIdx = findObjectByUuid(objectUuid);
        if (objIdx >= mObjects.size()) return false;
        auto& obj = mObjects[objIdx];
        if (obj.objectLifetimeCookie != objectLifetimeCookie) return false;
        auto& draw = obj.draws[drawSlot];
        if (!draw.active) return false;

        auto& targetSlot = draw.lodBindings[draw.activeLod];
        if (!targetSlot.bound) return false;
        const std::size_t gIdx = findGeometryByBufferId(targetSlot.bufferId);
        if (gIdx >= mGeometryAssets.size()) return false;
        targetSlot.contentRevision = mGeometryAssets[gIdx].contentRevision;

        const std::uint64_t publishedTargetRev = queryPublishedRevision(targetSlot.bufferId);
        const bool targetIsPublished = (publishedTargetRev >= targetSlot.contentRevision);

        if (!targetIsPublished)
        {
            requestResidency(targetSlot.bufferId);
        }

        outBinding.objectId = obj.objectId;
        outBinding.drawId = draw.drawId;
        outBinding.targetBufferId = targetSlot.bufferId;
        outBinding.targetContentRevision = targetSlot.contentRevision;
        outBinding.targetLod = draw.activeLod;
        outBinding.targetPendingPublication = !targetIsPublished;
        outBinding.poseRevision = draw.poseRevision;
        outBinding.riggingRevision = draw.riggingRevision;
        outBinding.materialRevision = draw.materialRevision;
        outBinding.modelMatrix = draw.modelMatrix;
        outBinding.skinJoints = draw.skinJoints;
        outBinding.dynamicMaterial = draw.dynamicMaterial;

        if (targetIsPublished)
        {
            draw.publishedFallback = targetSlot;
            outBinding.vertexBufferId = targetSlot.bufferId;
            outBinding.vertexBufferRevision = targetSlot.contentRevision;
            outBinding.firstIndex = targetSlot.firstIndex;
            outBinding.indexCount = targetSlot.indexCount;
            outBinding.resolvedLod = draw.activeLod;
            outBinding.usingPublishedFallback = false;
            return true;
        }

        if (policy == WorldDrawResidencyPolicy::KeepPublishedUntilReady)
        {
            if (draw.previousBinding.bound &&
                findGeometryByBufferId(draw.previousBinding.bufferId) < mGeometryAssets.size())
            {
                const std::uint64_t prevPubRev =
                    queryPublishedRevision(draw.previousBinding.bufferId);
                if (prevPubRev >= draw.previousBinding.contentRevision)
                {
                    draw.publishedFallback = draw.previousBinding;
                }
            }
            if (draw.publishedFallback.bound &&
                findGeometryByBufferId(draw.publishedFallback.bufferId) < mGeometryAssets.size())
            {
                const std::uint64_t fallbackPubRev =
                    queryPublishedRevision(draw.publishedFallback.bufferId);
                if (fallbackPubRev >= draw.publishedFallback.contentRevision)
                {
                    outBinding.vertexBufferId = draw.publishedFallback.bufferId;
                    outBinding.vertexBufferRevision = draw.publishedFallback.contentRevision;
                    outBinding.firstIndex = draw.publishedFallback.firstIndex;
                    outBinding.indexCount = draw.publishedFallback.indexCount;
                    outBinding.resolvedLod = draw.publishedFallback.lod;
                    outBinding.usingPublishedFallback = true;
                    ++mTelemetry.fallbackDrawsResolved;
                    return true;
                }
            }
        }

        outBinding.vertexBufferId = targetSlot.bufferId;
        outBinding.vertexBufferRevision = targetSlot.contentRevision;
        outBinding.firstIndex = targetSlot.firstIndex;
        outBinding.indexCount = targetSlot.indexCount;
        outBinding.resolvedLod = draw.activeLod;
        outBinding.usingPublishedFallback = false;
        return true;
    }

    // Clear all live objects and geometry assets while preserving the monotonic
    // serial counter so subsequent IDs/revisions never rewind or collide.
    void resetKeepSerials() noexcept
    {
        for (auto& obj : mObjects)
        {
            obj = ObjectEntry{};
        }
        for (auto& g : mGeometryAssets)
        {
            g = GeometryAssetEntry{};
        }
        mLiveObjectCount = 0u;
        mLiveGeometryCount = 0u;
    }

    // Evict up to `maxObjectsToEvict` objects whose `lastObservedFrame != activeFrame`,
    // selecting the oldest `lastObservedFrame` (and smallest `objectId` tie-breaker) first.
    std::size_t evictObjectsNotObservedInFrame(
        std::uint64_t activeFrame,
        std::size_t maxObjectsToEvict = 1u,
        std::vector<WorldRetiredBufferNotice>* outRetiredBuffers = nullptr) noexcept
    {
        if (!valid() || maxObjectsToEvict == 0u || mLiveObjectCount == 0u)
            return 0u;

        std::size_t evicted = 0u;
        while (evicted < maxObjectsToEvict && mLiveObjectCount > 0u)
        {
            std::size_t victimIdx = mObjects.size();
            for (std::size_t i = 0; i < mObjects.size(); ++i)
            {
                const auto& cand = mObjects[i];
                if (!cand.occupied || cand.lastObservedFrame == activeFrame)
                    continue;
                if (victimIdx >= mObjects.size() ||
                    cand.lastObservedFrame < mObjects[victimIdx].lastObservedFrame ||
                    (cand.lastObservedFrame == mObjects[victimIdx].lastObservedFrame &&
                     cand.objectId < mObjects[victimIdx].objectId))
                {
                    victimIdx = i;
                }
            }
            if (victimIdx >= mObjects.size())
                break;

            const std::size_t retiringBufs = countRetiringBuffersForObject(victimIdx);
            if (retiringBufs > 0u && !canReserveSerials(retiringBufs))
                break;

            WorldObjectRegistryMutationReceipt evictReceipt{};
            retireObjectSlot(victimIdx, evictReceipt);
            if (outRetiredBuffers)
            {
                outRetiredBuffers->insert(
                    outRetiredBuffers->end(),
                    evictReceipt.retiredBuffers.begin(),
                    evictReceipt.retiredBuffers.end());
            }
            ++mTelemetry.objectsErased;
            ++mTelemetry.staleFrameEvictions;
            ++evicted;
        }
        return evicted;
    }

    // Resolve a viewer producer draw (Simple, AlphaMask, Grass, or probe source)
    // into persistent registry-minted (bufferId, contentRevision) and draw/pose state,
    // without using raw LLVertexBuffer* pointers or (typeMask, numVerts, numIndices)
    // metadata as native IDs or revisions.
    bool observeViewerPoolDraw(
        const ViewerWorldDrawIdentityDescriptor& desc,
        const std::vector<GrassVertex>& vertices,
        const std::vector<std::uint32_t>& indices,
        const std::array<float, 16>& modelMatrix,
        const std::array<float, 16>& textureMatrix,
        const std::vector<std::array<float, 12>>* skinJoints,
        float alphaCutoff,
        bool skinned,
        Id& outBufferId,
        std::uint64_t& outContentRevision,
        WorldObjectRegistryMutationReceipt* outReceipt = nullptr)
    {
        ++mTelemetry.viewerPoolDrawsObserved;
        outBufferId = 0;
        outContentRevision = 0;
        if (outReceipt) *outReceipt = {};
        if (!valid() || !desc.valid() || vertices.empty() || indices.empty() ||
            (indices.size() % 3u) != 0u)
        {
            return false;
        }

        WorldObjectRegistryUuid objectUuid{};
        std::uintptr_t objectLifetimeCookie = 0;
        std::uint32_t drawSlot = 0;
        WorldGeometryAssetKey assetKey{};
        deriveViewerWorldDrawObjectIdentity(
            desc, objectUuid, objectLifetimeCookie, drawSlot, assetKey);

        WorldDrawPoseAndStateObservation poseObs{};
        poseObs.modelMatrix = modelMatrix;
        if (skinned && skinJoints && !skinJoints->empty())
        {
            poseObs.skinJoints = *skinJoints;
        }
        poseObs.dynamicMaterial.enabled = true;
        poseObs.dynamicMaterial.uvRow0 = {
            textureMatrix[0], textureMatrix[4], textureMatrix[8], textureMatrix[12]};
        poseObs.dynamicMaterial.uvRow1 = {
            textureMatrix[1], textureMatrix[5], textureMatrix[9], textureMatrix[13]};
        poseObs.dynamicMaterial.baseColorFactor = {1.f, 1.f, 1.f, alphaCutoff};

        // Fast path: if the object, draw slot, and geometry asset already exist and the
        // geometry payload is unchanged, update observation frame and pose/rigging/material
        // directly without heap-allocating or copying vertices and indices.
        const std::size_t existingObjIdx = findObjectByUuid(objectUuid);
        const std::size_t cookieCollisionIdx =
            findObjectByCookieCollision(objectUuid, objectLifetimeCookie);
        if (existingObjIdx < mObjects.size() &&
            mObjects[existingObjIdx].objectLifetimeCookie == objectLifetimeCookie &&
            cookieCollisionIdx >= mObjects.size())
        {
            auto& obj = mObjects[existingObjIdx];
            auto& draw = obj.draws[drawSlot];
            const Id effectiveOwner = assetKey.sharedAsset ? Id{0} : obj.objectId;
            const std::size_t geomIdx = findGeometryByKey(assetKey, effectiveOwner);
            if (draw.active && geomIdx < mGeometryAssets.size() && canReserveSerials(12u))
            {
                auto& g = mGeometryAssets[geomIdx];
                auto& lodSlot = draw.lodBindings[assetKey.lod];
                if (draw.activeLod == assetKey.lod &&
                    lodSlot.bound &&
                    lodSlot.bufferId == g.bufferId &&
                    lodSlot.firstIndex == 0u &&
                    lodSlot.indexCount == static_cast<std::uint32_t>(indices.size()) &&
                    sameGeometryPayload(g.vertices, g.indices, vertices, indices))
                {
                    mCurrentObservationFrame = desc.frame;
                    obj.lastObservedFrame = desc.frame;
                    if (g.lastBufferLifetimeCookie != 0u &&
                        g.lastBufferLifetimeCookie != desc.bufferLifetimeCookie)
                    {
                        ++mTelemetry.drawableRebuildPreservedCount;
                    }
                    g.lastBufferLifetimeCookie = desc.bufferLifetimeCookie;
                    g.lastViewerMetadataCookie = desc.viewerMetadataCookie;
                    ++mTelemetry.unchangedGeometryObservations;
                    lodSlot.contentRevision = g.contentRevision;

                    WorldObjectRegistryMutationReceipt receipt{};
                    if (draw.modelMatrix != poseObs.modelMatrix)
                    {
                        draw.modelMatrix = poseObs.modelMatrix;
                        draw.poseRevision = allocateSerial();
                        receipt.poseUpdated = true;
                    }
                    if (draw.skinJoints != poseObs.skinJoints)
                    {
                        draw.skinJoints = poseObs.skinJoints;
                        draw.riggingRevision = allocateSerial();
                        receipt.riggingPaletteUpdated = !draw.skinJoints.empty();
                    }
                    if (draw.dynamicMaterial != poseObs.dynamicMaterial)
                    {
                        draw.dynamicMaterial = poseObs.dynamicMaterial;
                        draw.materialRevision = allocateSerial();
                        receipt.dynamicMaterialUpdated =
                            draw.dynamicMaterial.enabled || draw.dynamicMaterial.waterOpticsEnabled;
                    }

                    receipt.objectId = obj.objectId;
                    receipt.drawId = draw.drawId;
                    receipt.bufferId = g.bufferId;
                    receipt.contentRevision = g.contentRevision;
                    receipt.activeLod = draw.activeLod;
                    receipt.firstIndex = lodSlot.firstIndex;
                    receipt.indexCount = lodSlot.indexCount;
                    receipt.poseRevision = draw.poseRevision;
                    receipt.riggingRevision = draw.riggingRevision;
                    receipt.materialRevision = draw.materialRevision;

                    if (receipt.poseUpdated || receipt.riggingPaletteUpdated || receipt.dynamicMaterialUpdated)
                    {
                        if (receipt.poseUpdated && !receipt.riggingPaletteUpdated && !receipt.dynamicMaterialUpdated)
                            ++mTelemetry.poseOnlyUpdates;
                        if (receipt.riggingPaletteUpdated && !receipt.geometryBufferUpdated)
                            ++mTelemetry.riggingOnlyUpdates;
                        if (receipt.dynamicMaterialUpdated && !receipt.geometryBufferUpdated)
                            ++mTelemetry.materialOnlyUpdates;
                        receipt.status = WorldObjectRegistryStatus::PoseOrMaterialUpdated;
                    }
                    else
                    {
                        receipt.status = WorldObjectRegistryStatus::ObservedUnchanged;
                    }

                    if (outReceipt) *outReceipt = receipt;
                    outBufferId = receipt.bufferId;
                    outContentRevision = receipt.contentRevision;
                    ++mTelemetry.viewerPoolDrawsResolved;
                    return true;
                }
            }
        }

        WorldGeometryPayloadObservation geomObs{};
        geomObs.key = assetKey;
        geomObs.bufferLifetimeCookie = desc.bufferLifetimeCookie;
        geomObs.viewerMetadataCookie = desc.viewerMetadataCookie;
        geomObs.vertices = vertices;
        geomObs.indices = indices;
        geomObs.firstIndex = 0u;
        geomObs.indexCount = static_cast<std::uint32_t>(indices.size());

        mCurrentObservationFrame = desc.frame;
        WorldObjectRegistryMutationReceipt receipt =
            upsertObjectLodDraw(objectUuid, objectLifetimeCookie, drawSlot, geomObs, poseObs);
        if (receipt.status == WorldObjectRegistryStatus::ObjectCapacity ||
            receipt.status == WorldObjectRegistryStatus::GeometryCapacity)
        {
            std::vector<WorldRetiredBufferNotice> evictedBuffers;
            if (evictObjectsNotObservedInFrame(desc.frame, 8u, &evictedBuffers) > 0u)
            {
                receipt = upsertObjectLodDraw(
                    objectUuid, objectLifetimeCookie, drawSlot, geomObs, poseObs);
                receipt.retiredBuffers.insert(
                    receipt.retiredBuffers.begin(),
                    evictedBuffers.begin(),
                    evictedBuffers.end());
            }
        }

        if (outReceipt) *outReceipt = receipt;
        if (!receipt.accepted() || !receipt.bufferId || !receipt.contentRevision)
        {
            return false;
        }

        outBufferId = receipt.bufferId;
        outContentRevision = receipt.contentRevision;
        ++mTelemetry.viewerPoolDrawsResolved;
        return true;
    }

    // Enumerate all occupied geometry buffer IDs in deterministic ascending bufferId order.
    void enumerateActiveGeometryBufferIds(std::vector<Id>& outBufferIds) const
    {
        outBufferIds.clear();
        outBufferIds.reserve(mLiveGeometryCount);
        for (const auto& g : mGeometryAssets)
        {
            if (g.occupied && g.bufferId != 0 && g.contentRevision != 0)
            {
                outBufferIds.push_back(g.bufferId);
            }
        }
        std::sort(outBufferIds.begin(), outBufferIds.end());
    }

    // Enumerate all active object draw slots in deterministic ascending drawId order.
    void enumerateActiveObjectDrawSlots(std::vector<WorldRegisteredDrawSlotKey>& outDrawSlots) const
    {
        outDrawSlots.clear();
        for (const auto& obj : mObjects)
        {
            if (!obj.occupied) continue;
            for (std::uint32_t slot = 0; slot < kMaxWorldObjectDrawsPerObject; ++slot)
            {
                const auto& draw = obj.draws[slot];
                if (!draw.active || draw.activeLod >= kMaxWorldObjectLods)
                    continue;
                const auto& lb = draw.lodBindings[draw.activeLod];
                if (!lb.bound || lb.bufferId == 0)
                    continue;
                const std::size_t gIdx = findGeometryByBufferId(lb.bufferId);
                if (gIdx >= mGeometryAssets.size())
                    continue;

                WorldRegisteredDrawSlotKey entry{};
                entry.objectUuid = obj.objectUuid;
                entry.objectLifetimeCookie = obj.objectLifetimeCookie;
                entry.objectId = obj.objectId;
                entry.drawSlot = slot;
                entry.drawId = draw.drawId;
                entry.activeLod = draw.activeLod;
                entry.activeBufferId = lb.bufferId;
                entry.activeContentRevision = mGeometryAssets[gIdx].contentRevision;
                entry.poseRevision = draw.poseRevision;
                entry.riggingRevision = draw.riggingRevision;
                entry.materialRevision = draw.materialRevision;
                entry.lastObservedFrame = obj.lastObservedFrame;
                outDrawSlots.push_back(entry);
            }
        }
        std::sort(
            outDrawSlots.begin(),
            outDrawSlots.end(),
            [](const WorldRegisteredDrawSlotKey& a, const WorldRegisteredDrawSlotKey& b) noexcept {
                return a.drawId < b.drawId;
            });
    }
};
} // namespace firedodo_native
