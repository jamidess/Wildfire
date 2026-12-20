// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Standalone CPU verification suite for NativeWorldObjectRegistry
// (indra/newview/firedodo_native_world_object_registry.h).
// Compiles and runs without D3D12, Windows, or OpenGL headers.
#include "../firedodo_native_world_object_registry.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace
{
using namespace firedodo_native;

unsigned gTotalChecks = 0;
unsigned gTotalFailures = 0;

struct FamilyRecord
{
    const char* name = "";
    unsigned checks = 0;
    unsigned failures = 0;
};

std::vector<FamilyRecord> gFamilies;

void check(bool condition, const char* label)
{
    ++gTotalChecks;
    if (!gFamilies.empty())
        ++gFamilies.back().checks;
    if (!condition)
    {
        ++gTotalFailures;
        if (!gFamilies.empty())
            ++gFamilies.back().failures;
        std::cerr << "FAIL: " << label << "\n";
    }
}

template <typename Fn>
void runFamily(const char* name, Fn&& fn)
{
    gFamilies.push_back({name, 0u, 0u});
    fn();
}

WorldObjectRegistryUuid makeUuid(std::uint8_t tag, std::uint8_t sub = 1u)
{
    WorldObjectRegistryUuid u{};
    u[0] = tag;
    u[15] = sub;
    return u;
}

std::vector<GrassVertex> makeQuadVertices(float xOffset, std::uint8_t r = 200u, std::uint8_t g = 100u)
{
    GrassVertex v0{{xOffset - 0.5f, -0.5f, 0.5f}, {0.f, 0.f, 1.f}, {0.f, 1.f}, {r, g, 50u, 255u}, {1.f, 0.f, 0.f, 0.f}};
    GrassVertex v1{{xOffset + 0.5f, -0.5f, 0.5f}, {0.f, 0.f, 1.f}, {1.f, 1.f}, {r, g, 50u, 255u}, {1.f, 0.f, 0.f, 0.f}};
    GrassVertex v2{{xOffset + 0.5f,  0.5f, 0.5f}, {0.f, 0.f, 1.f}, {1.f, 0.f}, {r, g, 50u, 255u}, {1.f, 0.f, 0.f, 0.f}};
    GrassVertex v3{{xOffset - 0.5f,  0.5f, 0.5f}, {0.f, 0.f, 1.f}, {0.f, 0.f}, {r, g, 50u, 255u}, {1.f, 0.f, 0.f, 0.f}};
    return {v0, v1, v2, v3};
}

std::vector<GrassVertex> makeTwoQuadVertices(float xOffset)
{
    auto q0 = makeQuadVertices(xOffset - 0.5f, 220u, 40u);
    auto q1 = makeQuadVertices(xOffset + 0.5f, 40u, 220u);
    q0.insert(q0.end(), q1.begin(), q1.end());
    return q0;
}

WorldGeometryPayloadObservation makeObservation(
    const WorldObjectRegistryUuid& assetUuid,
    std::uint8_t lod,
    bool sharedAsset,
    std::uintptr_t bufferCookie,
    std::uint64_t viewerMeta,
    std::vector<GrassVertex> verts,
    std::vector<std::uint32_t> indices,
    std::uint32_t firstIndex,
    std::uint32_t indexCount)
{
    WorldGeometryPayloadObservation obs{};
    obs.key.assetUuid = assetUuid;
    obs.key.lod = lod;
    obs.key.batchOrdinal = 0u;
    obs.key.sharedAsset = sharedAsset;
    obs.bufferLifetimeCookie = bufferCookie;
    obs.viewerMetadataCookie = viewerMeta;
    obs.vertices = std::move(verts);
    obs.indices = std::move(indices);
    obs.firstIndex = firstIndex;
    obs.indexCount = indexCount;
    return obs;
}

void testIdentityAndCookieSeparation()
{
    NativeWorldObjectRegistry reg(8u, 16u, 100u);
    check(reg.valid(), "registry valid");

    const auto uuidA = makeUuid(0xA1u);
    const auto uuidB = makeUuid(0xB2u);
    const auto validObs = makeObservation(
        uuidA, 0u, false, 0x90001000ull, 0x1111ull,
        makeQuadVertices(0.f), {0u, 1u, 2u, 0u, 2u, 3u}, 0u, 6u);

    // Reject invalid inputs without mutating state.
    check(reg.upsertObjectLodDraw({}, 0x1000u, 0u, validObs).status == WorldObjectRegistryStatus::Invalid,
        "reject zero object uuid");
    check(reg.upsertObjectLodDraw(uuidA, 0u, 0u, validObs).status == WorldObjectRegistryStatus::Invalid,
        "reject zero object lifetime cookie");
    check(reg.upsertObjectLodDraw(uuidA, 0x1000u, kMaxWorldObjectDrawsPerObject, validObs).status ==
        WorldObjectRegistryStatus::Invalid, "reject drawSlot out of range");

    auto badSliceObs = validObs;
    badSliceObs.firstIndex = 3u;
    badSliceObs.indexCount = 6u;
    check(reg.upsertObjectLodDraw(uuidA, 0x1000u, 0u, badSliceObs).status == WorldObjectRegistryStatus::Invalid,
        "reject out-of-bounds slice");
    check(reg.liveObjectCount() == 0u && reg.liveGeometryAssetCount() == 0u && reg.nextSerial() == 100u,
        "failed validations leave registry untouched");

    // Insert uuidA at cookie 0x1000.
    const auto insA = reg.upsertObjectLodDraw(uuidA, 0x1000u, 0u, validObs);
    check(insA.status == WorldObjectRegistryStatus::Inserted, "insert uuidA");
    check(insA.objectId == 100u && insA.drawId == 101u && insA.poseRevision == 102u &&
          insA.bufferId == 103u && insA.contentRevision == 104u,
        "monotonic serials never use cookie or viewer metadata");
    check(insA.geometryBufferUpdated && insA.retiredBuffers.empty(), "initial insert flags buffer update");

    // Replace uuidA with a new objectLifetimeCookie (0x2000): retires old drawId and bufferId.
    const auto repA = reg.upsertObjectLodDraw(uuidA, 0x2000u, 0u, validObs);
    check(repA.status == WorldObjectRegistryStatus::Replaced, "cookie change on same uuid replaces object");
    check(repA.objectId > insA.objectId && repA.drawId > insA.drawId &&
          repA.bufferId > insA.bufferId && repA.contentRevision > insA.contentRevision,
        "replacement mints strictly greater IDs and revisions");
    check(repA.retiredObjectIds.size() == 1u && repA.retiredObjectIds[0] == insA.objectId,
        "replacement retires previous objectId");
    check(repA.retiredDrawIds.size() == 1u && repA.retiredDrawIds[0] == insA.drawId,
        "replacement retires previous drawId");
    check(repA.retiredBuffers.size() == 1u &&
          repA.retiredBuffers[0].bufferId == insA.bufferId &&
          repA.retiredBuffers[0].removalRevision > insA.contentRevision,
        "replacement retires previous private buffer with monotonic removalRevision");

    // Address reuse collision: uuidB is allocated at the EXACT same address (0x2000) while uuidA
    // was still registered there (viewer freed uuidA without calling eraseObject first).
    const auto obsB = makeObservation(
        uuidB, 0u, false, 0x90001000ull, 0x1111ull,
        makeQuadVertices(1.f), {0u, 1u, 2u, 0u, 2u, 3u}, 0u, 6u);
    const auto insB = reg.upsertObjectLodDraw(uuidB, 0x2000u, 0u, obsB);
    check(insB.status == WorldObjectRegistryStatus::Inserted, "uuidB inserted at reused cookie address");
    check(insB.hadCookieCollisionRetirement, "cookie collision detected and retired");
    check(insB.retiredObjectIds.size() == 1u && insB.retiredObjectIds[0] == repA.objectId,
        "cookie collision retired stale uuidA objectId");
    check(insB.retiredDrawIds.size() == 1u && insB.retiredDrawIds[0] == repA.drawId,
        "cookie collision retired stale uuidA drawId");
    check(insB.retiredBuffers.size() == 1u && insB.retiredBuffers[0].bufferId == repA.bufferId,
        "cookie collision retired stale uuidA bufferId");
    check(insB.objectId > repA.objectId && insB.drawId > repA.drawId && insB.bufferId > repA.bufferId,
        "uuidB receives fresh monotonic IDs despite reusing both object and buffer cookies");
    check(reg.liveObjectCount() == 1u && reg.liveGeometryAssetCount() == 1u,
        "only uuidB remains live after cookie collision");
}

void testContentRevisionAuthorityAndDrawableRebuild()
{
    NativeWorldObjectRegistry reg(8u, 16u, 1u);
    const auto uuid = makeUuid(0xC3u);
    const std::uint64_t fakeViewerMeta = (1ull << 32) ^ (8ull << 16) ^ 12ull;

    auto obs = makeObservation(
        uuid, 0u, false, 0xAAAA0001ull, fakeViewerMeta,
        makeTwoQuadVertices(0.f),
        {0u, 1u, 2u, 0u, 2u, 3u, 4u, 5u, 6u, 4u, 6u, 7u},
        0u, 12u);

    const auto r1 = reg.upsertObjectLodDraw(uuid, 0x5000u, 0u, obs);
    check(r1.status == WorldObjectRegistryStatus::Inserted && r1.geometryBufferUpdated,
        "initial 2-quad buffer inserted");

    // 1. Drawable rebuild during movement: new LLVertexBuffer* cookie (0xAAAA0002),
    // identical counts/metadata and 100% identical vertex/index bytes.
    obs.bufferLifetimeCookie = 0xAAAA0002ull;
    const auto r2 = reg.upsertObjectLodDraw(uuid, 0x5000u, 0u, obs);
    check(r2.status == WorldObjectRegistryStatus::ObservedUnchanged,
        "drawable rebuild with identical bytes is ObservedUnchanged");
    check(!r2.geometryBufferUpdated && r2.bufferId == r1.bufferId && r2.contentRevision == r1.contentRevision,
        "drawable rebuild preserves bufferId and contentRevision with zero upload");
    check(reg.telemetry().drawableRebuildPreservedCount == 1u &&
          reg.telemetry().unchangedGeometryObservations == 1u,
        "drawable rebuild telemetry incremented");

    // 2. In-place CPU vertex deformation with IDENTICAL vertex count, index count, buffer cookie,
    // and viewerMetadataCookie ((typeMask, numVerts, numIndices) unchanged!).
    obs.viewerMetadataCookie = fakeViewerMeta;
    obs.vertices[0].position[1] += 0.125f;
    const auto r3 = reg.upsertObjectLodDraw(uuid, 0x5000u, 0u, obs);
    check(r3.status == WorldObjectRegistryStatus::ContentUpdated && r3.geometryBufferUpdated,
        "in-place vertex modification with identical counts triggers ContentUpdated");
    check(r3.bufferId == r1.bufferId && r3.contentRevision > r1.contentRevision,
        "in-place modification keeps bufferId and mints strictly larger contentRevision");
    check(reg.telemetry().inPlaceContentUpdatesWithSameMetadata == 1u,
        "in-place same-metadata telemetry incremented");

    // 3. Shrinking buffer: shrinks from 8 verts / 12 indices to 4 verts / 6 indices.
    // Raw viewer formula (typeMask<<32)^(numVerts<<16)^numIndices decreases here!
    const std::uint64_t smallerViewerMeta = (1ull << 32) ^ (4ull << 16) ^ 6ull;
    check(smallerViewerMeta < fakeViewerMeta, "viewer metadata formula shrinks on smaller buffer");
    auto shrunkObs = makeObservation(
        uuid, 0u, false, 0xAAAA0002ull, smallerViewerMeta,
        makeQuadVertices(0.f),
        {0u, 1u, 2u, 0u, 2u, 3u},
        0u, 6u);
    const auto r4 = reg.upsertObjectLodDraw(uuid, 0x5000u, 0u, shrunkObs);
    check(r4.status == WorldObjectRegistryStatus::ContentUpdated && r4.geometryBufferUpdated,
        "shrinking buffer triggers ContentUpdated");
    check(r4.bufferId == r1.bufferId && r4.contentRevision > r3.contentRevision,
        "shrinking buffer mints strictly monotonic contentRevision (never Stale)");
    check(reg.telemetry().shrinkingBufferUpdates == 1u,
        "shrinking buffer telemetry incremented");
}

void testPoseRiggingAndMaterialSeparation()
{
    NativeWorldObjectRegistry reg(8u, 16u, 1u);
    const auto uuid = makeUuid(0xD4u);
    const auto obs = makeObservation(
        uuid, 0u, false, 0xBBBB0001ull, 0x2222ull,
        makeQuadVertices(0.f), {0u, 1u, 2u, 0u, 2u, 3u}, 0u, 6u);

    const auto r0 = reg.upsertObjectLodDraw(uuid, 0x6000u, 0u, obs);
    check(r0.status == WorldObjectRegistryStatus::Inserted, "insert base object");

    // 1. Pure model-matrix movement.
    WorldDrawPoseAndStateObservation pose1{};
    pose1.modelMatrix[12] = 4.5f;
    const auto rPose = reg.updateObjectDrawPoseAndState(uuid, 0x6000u, 0u, pose1);
    check(rPose.status == WorldObjectRegistryStatus::PoseOrMaterialUpdated,
        "model-matrix change returns PoseOrMaterialUpdated");
    check(rPose.poseUpdated && !rPose.geometryBufferUpdated && !rPose.riggingPaletteUpdated &&
          !rPose.dynamicMaterialUpdated,
        "model-matrix change flags only poseUpdated");
    check(rPose.drawId == r0.drawId && rPose.bufferId == r0.bufferId &&
          rPose.contentRevision == r0.contentRevision && rPose.poseRevision > r0.poseRevision,
        "model-matrix change preserves drawId, bufferId, and contentRevision");

    // 2. Pure rigging palette update.
    pose1.skinJoints = {{1.f, 0.f, 0.f, 0.25f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f}};
    const auto rRig = reg.updateObjectDrawPoseAndState(uuid, 0x6000u, 0u, pose1);
    check(rRig.status == WorldObjectRegistryStatus::PoseOrMaterialUpdated,
        "skin palette change returns PoseOrMaterialUpdated");
    check(rRig.riggingPaletteUpdated && !rRig.geometryBufferUpdated && !rRig.poseUpdated,
        "skin palette change flags only riggingPaletteUpdated");
    check(rRig.contentRevision == r0.contentRevision && rRig.riggingRevision > rPose.riggingRevision,
        "skin palette change preserves contentRevision and advances riggingRevision");

    // 3. Pure dynamic material update.
    pose1.dynamicMaterial.enabled = true;
    pose1.dynamicMaterial.baseColorFactor = {0.2f, 0.8f, 0.4f, 1.f};
    const auto rMat = reg.updateObjectDrawPoseAndState(uuid, 0x6000u, 0u, pose1);
    check(rMat.status == WorldObjectRegistryStatus::PoseOrMaterialUpdated,
        "dynamic material change returns PoseOrMaterialUpdated");
    check(rMat.dynamicMaterialUpdated && !rMat.geometryBufferUpdated &&
          rMat.contentRevision == r0.contentRevision && rMat.materialRevision > rRig.materialRevision,
        "dynamic material change preserves contentRevision and advances materialRevision");

    // 4. Repeat identical pose/rigging/material -> ObservedUnchanged.
    const auto rSame = reg.updateObjectDrawPoseAndState(uuid, 0x6000u, 0u, pose1);
    check(rSame.status == WorldObjectRegistryStatus::ObservedUnchanged &&
          !rSame.poseUpdated && !rSame.riggingPaletteUpdated && !rSame.dynamicMaterialUpdated &&
          !rSame.geometryBufferUpdated,
        "repeating identical pose/rigging/material is ObservedUnchanged");

    // 5. Stale lifetime cookie rejected.
    check(reg.updateObjectDrawPoseAndState(uuid, 0x6001u, 0u, pose1).status ==
        WorldObjectRegistryStatus::StaleLifetime,
        "stale objectLifetimeCookie rejected on pose update");
    check(reg.telemetry().poseOnlyUpdates == 1u &&
          reg.telemetry().riggingOnlyUpdates == 1u &&
          reg.telemetry().materialOnlyUpdates == 1u &&
          reg.telemetry().geometryAssetsUpdated == 0u,
        "pose/rigging/material telemetry exact with zero geometry updates");
}

void testLodSwitchingAndPublishedFallbackResolution()
{
    NativeWorldObjectRegistry reg(8u, 16u, 1u);
    const auto uuid = makeUuid(0xE5u);

    // LOD0 has 2 quads (12 indices, slice [6, 6]); LOD1 has 1 quad (6 indices, slice [0, 6]).
    const auto lod0Obs = makeObservation(
        uuid, 0u, false, 0xCCCC0000ull, 0x1000ull,
        makeTwoQuadVertices(0.f),
        {0u, 1u, 2u, 0u, 2u, 3u, 4u, 5u, 6u, 4u, 6u, 7u},
        6u, 6u);
    const auto lod1Obs = makeObservation(
        uuid, 1u, false, 0xCCCC0001ull, 0x2000ull,
        makeQuadVertices(0.f),
        {0u, 1u, 2u, 0u, 2u, 3u},
        0u, 6u);

    const auto insLod0 = reg.upsertObjectLodDraw(uuid, 0x7000u, 0u, lod0Obs);
    check(insLod0.status == WorldObjectRegistryStatus::Inserted, "insert LOD0");

    // Simulate renderer published revisions: LOD0 is published, LOD1 is not yet published.
    Id lastDemandedBuffer = 0;
    std::uint64_t pubLod0 = insLod0.contentRevision;
    std::uint64_t pubLod1 = 0;
    const auto queryPub = [&](Id bufId) noexcept -> std::uint64_t {
        if (bufId == insLod0.bufferId) return pubLod0;
        return pubLod1;
    };
    const auto demandRes = [&](Id bufId) { lastDemandedBuffer = bufId; };

    WorldResolvedDrawBinding resolved{};
    check(reg.resolveDrawBinding(
            uuid, 0x7000u, 0u, WorldDrawResidencyPolicy::KeepPublishedUntilReady,
            queryPub, demandRes, resolved),
        "resolve published LOD0");
    check(!resolved.usingPublishedFallback && !resolved.targetPendingPublication &&
          resolved.vertexBufferId == insLod0.bufferId &&
          resolved.firstIndex == 6u && resolved.indexCount == 6u,
        "published LOD0 resolves directly with slice [6, 6]");

    // Switch object to LOD1 while LOD1 is still uploading (pubLod1 == 0).
    const auto insLod1 = reg.upsertObjectLodDraw(uuid, 0x7000u, 0u, lod1Obs);
    check(insLod1.status == WorldObjectRegistryStatus::ContentUpdated && insLod1.geometryBufferUpdated &&
          insLod1.bufferId != insLod0.bufferId && insLod1.activeLod == 1u,
        "LOD1 creates distinct bufferId and sets activeLod=1");

    lastDemandedBuffer = 0;
    check(reg.resolveDrawBinding(
            uuid, 0x7000u, 0u, WorldDrawResidencyPolicy::KeepPublishedUntilReady,
            queryPub, demandRes, resolved),
        "resolve during LOD0->LOD1 upload with KeepPublishedUntilReady");
    check(resolved.usingPublishedFallback && resolved.targetPendingPublication &&
          lastDemandedBuffer == insLod1.bufferId,
        "KeepPublishedUntilReady demands residency for LOD1 while using fallback LOD0");
    check(resolved.vertexBufferId == insLod0.bufferId &&
          resolved.vertexBufferRevision == insLod0.contentRevision &&
          resolved.firstIndex == 6u && resolved.indexCount == 6u &&
          resolved.resolvedLod == 0u && resolved.targetLod == 1u,
        "fallback draw preserves LOD0 buffer, revision, and slice [6, 6]");

    // Under RequireTargetRevision, the unpublished LOD1 is emitted immediately.
    WorldResolvedDrawBinding strictResolved{};
    check(reg.resolveDrawBinding(
            uuid, 0x7000u, 0u, WorldDrawResidencyPolicy::RequireTargetRevision,
            queryPub, demandRes, strictResolved),
        "resolve during LOD0->LOD1 upload with RequireTargetRevision");
    check(!strictResolved.usingPublishedFallback && strictResolved.targetPendingPublication &&
          strictResolved.vertexBufferId == insLod1.bufferId &&
          strictResolved.vertexBufferRevision == insLod1.contentRevision &&
          strictResolved.firstIndex == 0u && strictResolved.indexCount == 6u,
        "RequireTargetRevision emits target LOD1 buffer, revision, and slice [0, 6]");

    // Now LOD1 finishes COPY publication.
    pubLod1 = insLod1.contentRevision;
    lastDemandedBuffer = 0;
    check(reg.resolveDrawBinding(
            uuid, 0x7000u, 0u, WorldDrawResidencyPolicy::KeepPublishedUntilReady,
            queryPub, demandRes, resolved),
        "resolve after LOD1 published");
    check(!resolved.usingPublishedFallback && !resolved.targetPendingPublication &&
          lastDemandedBuffer == 0u &&
          resolved.vertexBufferId == insLod1.bufferId &&
          resolved.vertexBufferRevision == insLod1.contentRevision &&
          resolved.firstIndex == 0u && resolved.indexCount == 6u &&
          resolved.resolvedLod == 1u,
        "once published, draw switches atomically to LOD1 and slice [0, 6]");

    // Switch back to cached LOD0: zero new geometry upload!
    const auto backToLod0 = reg.selectObjectDrawCachedLod(uuid, 0x7000u, 0u, 0u);
    check(backToLod0.status == WorldObjectRegistryStatus::LodSwitched &&
          !backToLod0.geometryBufferUpdated &&
          backToLod0.bufferId == insLod0.bufferId &&
          backToLod0.contentRevision == insLod0.contentRevision &&
          backToLod0.firstIndex == 6u && backToLod0.indexCount == 6u,
        "switching back to cached LOD0 reuses bufferId and contentRevision with zero upload");
    check(reg.telemetry().cachedLodSwitchReuses == 1u, "cachedLodSwitchReuses incremented");
}

void testSharedAssetRefCountingAndCapacityGuards()
{
    NativeWorldObjectRegistry reg(2u, 2u, 1u);
    const auto sharedMeshUuid = makeUuid(0xF0u, 0x99u);
    const auto obj1Uuid = makeUuid(0x01u);
    const auto obj2Uuid = makeUuid(0x02u);
    const auto obj3Uuid = makeUuid(0x03u);

    const auto sharedObsSlice0 = makeObservation(
        sharedMeshUuid, 0u, true, 0xDDDD0001ull, 0x3333ull,
        makeTwoQuadVertices(0.f),
        {0u, 1u, 2u, 0u, 2u, 3u, 4u, 5u, 6u, 4u, 6u, 7u},
        0u, 6u);
    auto sharedObsSlice1 = sharedObsSlice0;
    sharedObsSlice1.firstIndex = 6u;
    sharedObsSlice1.indexCount = 6u;

    const auto r1 = reg.upsertObjectLodDraw(obj1Uuid, 0x8001u, 0u, sharedObsSlice0);
    const auto r2 = reg.upsertObjectLodDraw(obj2Uuid, 0x8002u, 0u, sharedObsSlice1);
    check(r1.status == WorldObjectRegistryStatus::Inserted && r1.geometryBufferUpdated,
        "first shared mesh instance creates geometry asset");
    check(r2.status == WorldObjectRegistryStatus::Inserted && !r2.geometryBufferUpdated,
        "second shared mesh instance reuses geometry asset with zero upload");
    check(r1.objectId != r2.objectId && r1.drawId != r2.drawId &&
          r1.bufferId == r2.bufferId && r1.contentRevision == r2.contentRevision,
        "shared mesh instances have distinct drawIds but identical bufferId and contentRevision");

    const auto snap = reg.findGeometryAsset(r1.bufferId);
    check(snap.valid() && snap.activeRefCount == 2u, "shared geometry asset has activeRefCount == 2");

    // Object capacity guard (maxObjects == 2).
    check(reg.upsertObjectLodDraw(obj3Uuid, 0x8003u, 0u, sharedObsSlice0).status ==
        WorldObjectRegistryStatus::ObjectCapacity,
        "third object rejected with ObjectCapacity");

    // Erase first instance: shared buffer stays alive (refCount drops 2 -> 1).
    const auto er1 = reg.eraseObject(obj1Uuid, 0x8001u);
    check(er1.status == WorldObjectRegistryStatus::Erased &&
          er1.retiredDrawIds.size() == 1u && er1.retiredDrawIds[0] == r1.drawId &&
          er1.retiredBuffers.empty(),
        "erasing first instance retires its drawId but keeps shared buffer alive");
    check(reg.findGeometryAsset(r1.bufferId).activeRefCount == 1u,
        "shared geometry asset has activeRefCount == 1 after first erase");

    // Erase second instance: shared buffer is now retired (refCount drops 1 -> 0).
    const auto er2 = reg.eraseObject(obj2Uuid, 0x8002u);
    check(er2.status == WorldObjectRegistryStatus::Erased &&
          er2.retiredDrawIds.size() == 1u && er2.retiredDrawIds[0] == r2.drawId &&
          er2.retiredBuffers.size() == 1u &&
          er2.retiredBuffers[0].bufferId == r1.bufferId &&
          er2.retiredBuffers[0].removalRevision > r1.contentRevision,
        "erasing last instance emits removalRevision for shared buffer");
    check(reg.liveObjectCount() == 0u && reg.liveGeometryAssetCount() == 0u,
        "all objects and geometry assets retired cleanly");

    // Serial exhaustion guard near invalidCompletion.
    NativeWorldObjectRegistry nearEnd(4u, 4u, invalidCompletion - 2u);
    check(nearEnd.upsertObjectLodDraw(obj1Uuid, 0x9001u, 0u, sharedObsSlice0).status ==
        WorldObjectRegistryStatus::SerialExhausted,
        "serial exhaustion rejected cleanly without partial state mutation");
    check(nearEnd.liveObjectCount() == 0u && nearEnd.liveGeometryAssetCount() == 0u,
        "serial exhaustion leaves registry empty");
}

void testViewerPoolDrawProducerResolution()
{
    NativeWorldObjectRegistry reg(8u, 16u, 1u);
    ViewerWorldCaptureBucketCounter buckets;

    ViewerWorldDrawIdentityDescriptor desc{};
    desc.domain = ViewerWorldDrawDomain::SimpleOpaque;
    desc.frame = 10u;
    desc.backendEpoch = 1u;
    desc.ownerUuid = makeUuid(0xA1u);
    desc.ownerLifetimeCookie = 0x5500u;
    desc.exclusiveOwnerCookie = false;
    desc.skinHash = 0x1234ull;
    desc.faceMask = 0x04ull;
    desc.materialUuid = makeUuid(0xB1u);
    desc.textureUuid = makeUuid(0xC1u);
    desc.textureResourceId = 77u;
    desc.groupOrdinal = 0u;
    desc.textureUnitIndex = 0u;
    desc.lod = 0u;
    desc.bufferLifetimeCookie = 0xDEAD1000u;
    desc.viewerMetadataCookie = (0x0123ull << 32) ^ (4ull << 16) ^ 6ull;
    desc.bucketDrawOrdinal = buckets.nextOrdinal(desc);

    const auto quad0 = makeQuadVertices(0.f);
    const std::vector<std::uint32_t> quadIndices{0u, 1u, 2u, 0u, 2u, 3u};
    std::array<float, 16> model0{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    std::array<float, 16> texMat0{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const auto callObserve = [&](const ViewerWorldDrawIdentityDescriptor& d,
                                 const std::vector<GrassVertex>& v,
                                 const std::vector<std::uint32_t>& idx,
                                 const std::array<float, 16>& m,
                                 const std::array<float, 16>& tm,
                                 const std::vector<std::array<float, 12>>* joints = nullptr,
                                 float alphaCutoff = 0.5f,
                                 bool skinned = false) -> WorldObjectRegistryMutationReceipt
    {
        Id outBuf = 0;
        std::uint64_t outRev = 0;
        WorldObjectRegistryMutationReceipt receipt{};
        const bool ok = reg.observeViewerPoolDraw(
            d, v, idx, m, tm, joints, alphaCutoff, skinned, outBuf, outRev, &receipt);
        if (!ok) receipt.status = WorldObjectRegistryStatus::Invalid;
        return receipt;
    };

    const auto r0 = callObserve(desc, quad0, quadIndices, model0, texMat0);
    check(r0.status == WorldObjectRegistryStatus::Inserted &&
          r0.geometryBufferUpdated &&
          r0.bufferId != 0u &&
          r0.bufferId != static_cast<Id>(desc.bufferLifetimeCookie) &&
          r0.contentRevision != 0u &&
          r0.contentRevision != desc.viewerMetadataCookie,
        "viewer pool draw resolves persistent bufferId and contentRevision distinct from raw VBO/metadata");

    // Multi-texture group split on the same source draw shares the same ObjectEntry on drawSlot 1.
    auto descGroup1 = desc;
    descGroup1.groupOrdinal = 1u;
    descGroup1.textureUnitIndex = 1u;
    descGroup1.textureUuid = makeUuid(0xC2u);
    descGroup1.textureResourceId = 78u;
    const auto quadGroup1 = makeQuadVertices(1.f);
    const auto rGroup1 = callObserve(descGroup1, quadGroup1, quadIndices, model0, texMat0);
    check(rGroup1.status == WorldObjectRegistryStatus::Inserted &&
          rGroup1.objectId == r0.objectId &&
          rGroup1.drawId != r0.drawId &&
          rGroup1.bufferId != r0.bufferId,
        "multi-texture group split attaches to drawSlot 1 of the same logical object with its own geometry asset");

    // Second draw in the same bucket on the same avatar/pool cookie does not collide or retire r0.
    auto desc2 = desc;
    desc2.bucketDrawOrdinal = buckets.nextOrdinal(desc2);
    const auto quad2 = makeQuadVertices(2.f);
    const auto rDraw2 = callObserve(desc2, quad2, quadIndices, model0, texMat0);
    check(desc2.bucketDrawOrdinal == 1u &&
          rDraw2.status == WorldObjectRegistryStatus::Inserted &&
          !rDraw2.hadCookieCollisionRetirement &&
          rDraw2.objectId != r0.objectId &&
          rDraw2.bufferId != r0.bufferId &&
          reg.liveObjectCount() == 2u,
        "second draw in same bucket gets ordinal 1 and coexists without false cookie collision");

    // Frame 11: VBO pointer rebuild with identical geometry preserves objectId, drawId, bufferId, and contentRevision.
    auto descRebuild = desc;
    descRebuild.frame = 11u;
    descRebuild.bufferLifetimeCookie = 0xDEAD2000u;
    const auto rRebuild = callObserve(descRebuild, quad0, quadIndices, model0, texMat0);
    check(rRebuild.status == WorldObjectRegistryStatus::ObservedUnchanged &&
          !rRebuild.geometryBufferUpdated &&
          rRebuild.objectId == r0.objectId &&
          rRebuild.drawId == r0.drawId &&
          rRebuild.bufferId == r0.bufferId &&
          rRebuild.contentRevision == r0.contentRevision,
        "viewer VBO rebuild with identical bytes preserves bufferId and contentRevision with zero re-upload");
    check(reg.telemetry().drawableRebuildPreservedCount == 1u,
        "drawableRebuildPreservedCount incremented on VBO pointer rebuild");

    // Frame 12: Pose + rigging + texture-matrix change updates revisions without geometry re-upload.
    auto descPose = descRebuild;
    descPose.frame = 12u;
    auto modelMoved = model0;
    modelMoved[12] = 9.f;
    auto texMatMoved = texMat0;
    texMatMoved[0] = 2.f;
    texMatMoved[12] = 0.25f;
    std::vector<std::array<float, 12>> jointsMoved{
        {1.f, 0.f, 0.f, 0.5f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f}};
    const auto rPose = callObserve(
        descPose, quad0, quadIndices, modelMoved, texMatMoved, &jointsMoved, 0.5f, true);
    check(rPose.status == WorldObjectRegistryStatus::PoseOrMaterialUpdated &&
          !rPose.geometryBufferUpdated &&
          rPose.poseUpdated && rPose.riggingPaletteUpdated && rPose.dynamicMaterialUpdated &&
          rPose.bufferId == r0.bufferId &&
          rPose.contentRevision == r0.contentRevision,
        "viewer draw pose/rigging/UV transform update does not re-upload geometry");
    check(rPose.poseRevision > r0.poseRevision &&
          rPose.riggingRevision > r0.riggingRevision &&
          rPose.materialRevision > r0.materialRevision,
        "pose, rigging, and material revisions advance monotonically");

    // Frame 13: In-place vertex edit with identical VBO pointer and identical viewerMetadataCookie.
    auto descInPlace = descPose;
    descInPlace.frame = 13u;
    const auto quadMoved = makeQuadVertices(3.5f);
    const auto rInPlace = callObserve(
        descInPlace, quadMoved, quadIndices, modelMoved, texMatMoved, &jointsMoved, 0.5f, true);
    check(rInPlace.status == WorldObjectRegistryStatus::ContentUpdated &&
          rInPlace.geometryBufferUpdated &&
          rInPlace.bufferId == r0.bufferId &&
          rInPlace.contentRevision > r0.contentRevision,
        "in-place vertex edit with identical VBO pointer and metadata advances contentRevision");
    check(reg.telemetry().inPlaceContentUpdatesWithSameMetadata == 1u,
        "inPlaceContentUpdatesWithSameMetadata incremented");

    // Frame 14 & 15: Expand then shrink geometry in the same draw.
    auto descExpand = descInPlace;
    descExpand.frame = 14u;
    const auto twoQuads = makeTwoQuadVertices(0.f);
    const std::vector<std::uint32_t> twoQuadIndices{
        0u, 1u, 2u, 0u, 2u, 3u, 4u, 5u, 6u, 4u, 6u, 7u};
    const auto rExpand = callObserve(
        descExpand, twoQuads, twoQuadIndices, modelMoved, texMatMoved, &jointsMoved, 0.5f, true);
    check(rExpand.status == WorldObjectRegistryStatus::ContentUpdated &&
          rExpand.geometryBufferUpdated &&
          rExpand.indexCount == 12u,
        "expanding viewer draw updates indexCount to 12");

    auto descShrink = descExpand;
    descShrink.frame = 15u;
    const auto rShrink = callObserve(
        descShrink, quadMoved, quadIndices, modelMoved, texMatMoved, &jointsMoved, 0.5f, true);
    check(rShrink.status == WorldObjectRegistryStatus::ContentUpdated &&
          rShrink.geometryBufferUpdated &&
          rShrink.indexCount == 6u &&
          rShrink.contentRevision > rExpand.contentRevision,
        "shrinking viewer draw updates indexCount to 6 and advances contentRevision");
    check(reg.telemetry().shrinkingBufferUpdates == 1u,
        "shrinkingBufferUpdates incremented on shrinking viewer draw");

    // Stale-frame eviction: rDraw2 was last observed in frame 10, while r0 was observed in frame 15.
    std::vector<WorldRetiredBufferNotice> evictedBufs;
    const auto evictedCount = reg.evictObjectsNotObservedInFrame(
        15u, 1u, &evictedBufs);
    check(evictedCount == 1u &&
          evictedBufs.size() == 1u &&
          evictedBufs[0].bufferId == rDraw2.bufferId &&
          reg.telemetry().staleFrameEvictions == 1u,
        "evictObjectsNotObservedInFrame evicts stale frame-10 object and retires its buffer");
    check(reg.liveObjectCount() == 1u && reg.liveGeometryAssetCount() == 2u,
        "frame-15 object and its two group geometry assets remain live");

    // resetKeepSerials clears live objects/assets while preserving monotonic serials.
    reg.resetKeepSerials();
    check(reg.liveObjectCount() == 0u && reg.liveGeometryAssetCount() == 0u,
        "resetKeepSerials clears all live objects and geometry assets");

    auto descPostReset = desc;
    descPostReset.frame = 16u;
    descPostReset.backendEpoch = 2u;
    const auto rPostReset = callObserve(descPostReset, quad0, quadIndices, model0, texMat0);
    check(rPostReset.status == WorldObjectRegistryStatus::Inserted &&
          rPostReset.objectId > rDraw2.objectId &&
          rPostReset.drawId > rDraw2.drawId &&
          rPostReset.bufferId > rDraw2.bufferId &&
          rPostReset.contentRevision > rShrink.contentRevision,
        "post-reset observation allocates strictly higher serials without aliasing prior epoch");
    check(reg.telemetry().viewerPoolDrawsObserved == 9u &&
          reg.telemetry().viewerPoolDrawsResolved == 9u,
        "viewerPoolDrawsObserved and viewerPoolDrawsResolved tracked in telemetry");

    auto invalidDesc = descPostReset;
    invalidDesc.bufferLifetimeCookie = 0u;
    check(callObserve(invalidDesc, quad0, quadIndices, model0, texMat0).status ==
              WorldObjectRegistryStatus::Invalid &&
          reg.liveObjectCount() == 1u,
        "invalid descriptor with zero bufferLifetimeCookie rejected without state mutation");
}
} // namespace

int main()
{
    runFamily("identityAndCookieSeparation", testIdentityAndCookieSeparation);
    runFamily("contentRevisionAuthorityAndDrawableRebuild", testContentRevisionAuthorityAndDrawableRebuild);
    runFamily("poseRiggingAndMaterialSeparation", testPoseRiggingAndMaterialSeparation);
    runFamily("lodSwitchingAndPublishedFallbackResolution", testLodSwitchingAndPublishedFallbackResolution);
    runFamily("sharedAssetRefCountingAndCapacityGuards", testSharedAssetRefCountingAndCapacityGuards);
    runFamily("viewerPoolDrawProducerResolution", testViewerPoolDrawProducerResolution);

    std::cout << "{\n"
              << "  \"schema\": \"firedodo-native-world-object-registry-cpu-v1\",\n"
              << "  \"status\": \"" << (gTotalFailures == 0u ? "PASS" : "FAIL") << "\",\n"
              << "  \"checks\": " << gTotalChecks << ",\n"
              << "  \"failures\": " << gTotalFailures << ",\n"
              << "  \"families\": [\n";
    for (std::size_t i = 0; i < gFamilies.size(); ++i)
    {
        const auto& f = gFamilies[i];
        std::cout << "    {\"name\": \"" << f.name << "\", \"checks\": " << f.checks
                  << ", \"failures\": " << f.failures << "}"
                  << (i + 1u < gFamilies.size() ? "," : "") << "\n";
    }
    std::cout << "  ]\n}\n";
    return gTotalFailures == 0u ? 0 : 1;
}
