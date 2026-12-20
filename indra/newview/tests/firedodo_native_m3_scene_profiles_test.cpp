// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "../firedodo_native_frontend_backend.h"

namespace m3_scene_profiles_test
{
using namespace firedodo_native;
template <class T>
using Com = Microsoft::WRL::ComPtr<T>;

static unsigned gChecks = 0;

static void require(bool condition, const char* message)
{
    ++gChecks;
    if (!condition)
    {
        throw std::runtime_error(std::string("M3 check failed: ") + (message ? message : "unknown"));
    }
}

static SkyTextureSnapshot makeSolidTexture(
    Id resourceId,
    std::uint64_t revision,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b,
    std::uint8_t a = 255)
{
    SkyTextureSnapshot snap{};
    snap.resource = resourceId;
    snap.revision = revision;
    snap.role = SkyTextureRole::Environment;
    snap.format = SkyTextureFormat::LinearRGBA8;
    snap.u = SkyTextureWrap::Repeat;
    snap.v = SkyTextureWrap::Repeat;
    snap.filter = SkyTextureFilter::Trilinear;

    SkyTextureMip mip0{};
    mip0.width = 4;
    mip0.height = 4;
    mip0.bytes.resize(4 * 4 * 4);
    for (std::size_t i = 0; i < 16; ++i)
    {
        mip0.bytes[i * 4 + 0] = r;
        mip0.bytes[i * 4 + 1] = g;
        mip0.bytes[i * 4 + 2] = b;
        mip0.bytes[i * 4 + 3] = a;
    }

    SkyTextureMip mip1{};
    mip1.width = 2;
    mip1.height = 2;
    mip1.bytes = {
        r, g, b, a,
        r, g, b, a,
        r, g, b, a,
        r, g, b, a};

    SkyTextureMip mip2{};
    mip2.width = 1;
    mip2.height = 1;
    mip2.bytes = {r, g, b, a};

    snap.mips = {mip0, mip1, mip2};
    return snap;
}

static SkyTextureSnapshot makeCheckerTexture(
    Id resourceId,
    std::uint64_t revision,
    std::uint8_t r0, std::uint8_t g0, std::uint8_t b0, std::uint8_t a0,
    std::uint8_t r1, std::uint8_t g1, std::uint8_t b1, std::uint8_t a1)
{
    SkyTextureSnapshot snap{};
    snap.resource = resourceId;
    snap.revision = revision;
    snap.role = SkyTextureRole::Environment;
    snap.format = SkyTextureFormat::LinearRGBA8;
    snap.u = SkyTextureWrap::Repeat;
    snap.v = SkyTextureWrap::Repeat;
    snap.filter = SkyTextureFilter::Point;

    for (std::uint32_t dim = 8; dim >= 1; dim >>= 1)
    {
        SkyTextureMip mip{};
        mip.width = dim;
        mip.height = dim;
        mip.bytes.resize(static_cast<std::size_t>(dim) * dim * 4u);
        for (unsigned y = 0; y < dim; ++y)
        {
            for (unsigned x = 0; x < dim; ++x)
            {
                const bool odd = ((x + y) & 1u) != 0u;
                const std::size_t idx = (y * dim + x) * 4u;
                mip.bytes[idx + 0] = odd ? r1 : r0;
                mip.bytes[idx + 1] = odd ? g1 : g0;
                mip.bytes[idx + 2] = odd ? b1 : b0;
                mip.bytes[idx + 3] = odd ? a1 : a0;
            }
        }
        snap.mips.push_back(std::move(mip));
    }
    return snap;
}

static NativeVertexBufferContract makeQuadBuffer(
    Id bufferId,
    std::uint64_t revision,
    float xMin, float yMin, float xMax, float yMax,
    float zDepth,
    std::array<float, 4> weights = {0.f, 0.f, 0.f, 0.f})
{
    NativeVertexBufferContract buf{};
    buf.bufferId = bufferId;
    buf.revision = revision;
    buf.vertices.resize(4);

    const float coords[4][2] = {
        {xMin, yMin},
        {xMax, yMin},
        {xMax, yMax},
        {xMin, yMax}};
    const float uvs[4][2] = {
        {0.f, 0.f},
        {1.f, 0.f},
        {1.f, 1.f},
        {0.f, 1.f}};

    for (unsigned i = 0; i < 4; ++i)
    {
        auto& v = buf.vertices[i];
        v.position = {coords[i][0], coords[i][1], zDepth};
        v.normal = {0.f, 0.f, 1.f};
        v.uv = {uvs[i][0], uvs[i][1]};
        v.color = {255, 255, 255, 255};
        v.weights = weights;
    }
    buf.indices = {0, 1, 2, 0, 2, 3};
    return buf;
}

static NativeMaterialSlotBinding makeSlot(Id assetId, std::uint64_t rev = 1)
{
    NativeMaterialSlotBinding slot{};
    slot.assetId = assetId;
    slot.contentRevision = rev;
    slot.role = SkyTextureRole::Environment;
    slot.sampler.format = SkyTextureFormat::LinearRGBA8;
    slot.sampler.filter = SkyTextureFilter::Trilinear;
    return slot;
}

static NativeSceneProfilePacket makeBaseProfilePacket(
    Id frameNo,
    Id epoch,
    NativeCameraProfileKind profileKind = NativeCameraProfileKind::MainScene,
    std::uint32_t subPassIndex = 0)
{
    NativeSceneProfilePacket sp{};
    sp.profileKind = profileKind;
    sp.subPassIndex = subPassIndex;
    sp.enforceStrictStageOrder = true;

    auto& pkt = sp.basePacket;
    pkt.frame.number = frameNo;
    pkt.frame.previous = frameNo > 1 ? (frameNo - 1) : 0;
    pkt.frame.reset = (frameNo == 1) ? Reset::FirstFrame : Reset::None;
    pkt.epoch = epoch;

    pkt.camera.frame = frameNo;
    pkt.camera.epoch = epoch;
    pkt.camera.viewport = {64, 64};
    pkt.camera.origin = {0.f, 2.f, 0.f};
    pkt.camera.nearClip = 0.1f;
    pkt.camera.farClip = 100.0f;
    pkt.camera.fovYRadians =
        (profileKind == NativeCameraProfileKind::ReflectionProbeDefaultFace ||
         profileKind == NativeCameraProfileKind::ReflectionProbeLocalFace)
        ? 1.57079632679f
        : 1.04719755f;
    pkt.camera.mirrored = (profileKind == NativeCameraProfileKind::PlanarHeroMirror);

    pkt.sceneTarget.targetId = 10;
    pkt.sceneTarget.epoch = epoch;
    pkt.sceneTarget.extent = {64, 64};
    pkt.sceneTarget.colorTargetCount = 1;
    pkt.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pkt.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
    pkt.sceneTarget.hasDepth = true;

    pkt.uiTarget = pkt.sceneTarget;
    pkt.uiTarget.targetId = 11;
    pkt.sceneClearColor = {0.04f, 0.06f, 0.09f, 1.0f};

    NativeSceneDrawCommand d{};
    d.drawId = 1;
    d.vertexBufferId = 500;
    d.vertexBufferRevision = 1;
    d.firstIndex = 0;
    d.indexCount = 6;
    d.passStage = (profileKind == NativeCameraProfileKind::ShadowCascade ||
                   profileKind == NativeCameraProfileKind::ProjectorShadow)
        ? NativeScenePassStage::ShadowCaster
        : NativeScenePassStage::OpaqueWorld;
    d.castsShadow = true;
    d.material.materialId = 300;
    d.material.revision = 1;
    d.material.family = NativeMaterialFamily::PbrOpaque;
    d.material.slotCount = 4;
    d.material.slots[0] = makeSlot(2001, 1); // baseColor
    d.material.slots[1] = makeSlot(2002, 1); // normal
    d.material.slots[2] = makeSlot(2003, 1); // metallicRoughness
    d.material.slots[3] = makeSlot(2004, 1); // emissive
    d.shader.program = (profileKind == NativeCameraProfileKind::ShadowCascade ||
                        profileKind == NativeCameraProfileKind::ProjectorShadow)
        ? NativeShaderProgramKind::ShadowCasterDepth
        : NativeShaderProgramKind::PbrMesh;
    d.renderState.blendMode = NativeBlendMode::Opaque;
    d.renderState.cullMode = NativeCullMode::None;
    d.renderState.depthEnable = true;
    d.renderState.depthWrite = true;
    pkt.sceneDraws.push_back(d);

    sp.activeFeatureMask = nativeM3FeatureBit(NativeM3Feature::PbrMultiSrvOpaqueAndMask);
    return sp;
}

static void runCpuTests()
{
    // 1. Validate 26-feature M3 matrix and verify local-probe exclusions never imply missing MainScene support
    require(validateM3FeatureProfileMatrix(),
        "M3 feature profile matrix covers all 26 features across all 7 camera profiles");
    const auto& mat = m3FeatureProfileMatrix();
    require(mat.size() == 26, "M3 feature profile matrix has 26 rows");

    const NativeM3Feature localExcludedFeatures[] = {
        NativeM3Feature::PbrAlphaBlend,
        NativeM3Feature::RiggedAvatarSkinning,
        NativeM3Feature::ParticleSystemAndLights,
        NativeM3Feature::OrderedAlphaPreWater,
        NativeM3Feature::WaterAboveAndUnderwater,
        NativeM3Feature::OrderedAlphaPostWater,
        NativeM3Feature::HeroPlanarMirror,
        NativeM3Feature::DepthOfField,
        NativeM3Feature::ScreenSpaceGlobalIllumination,
        NativeM3Feature::SubsurfaceScattering,
        NativeM3Feature::VolumetricLighting,
        NativeM3Feature::WaterCaustics,
        NativeM3Feature::CustomGltfAndControlAvatar};

    for (auto feat : localExcludedFeatures)
    {
        const auto& row = mat[static_cast<std::size_t>(feat)];
        require(row.policyByProfile[static_cast<std::size_t>(NativeCameraProfileKind::ReflectionProbeLocalFace)] ==
                    NativeProfileSupportPolicy::IntentionallyExcludedByProfile &&
                row.policyByProfile[static_cast<std::size_t>(NativeCameraProfileKind::MainScene)] !=
                    NativeProfileSupportPolicy::IntentionallyExcludedByProfile,
            "feature excluded in ReflectionProbeLocalFace is explicitly supported in MainScene");
    }

    // 2. Validate 4-slot multi-SRV material contract & accessors
    const auto validMain = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::MainScene);
    require(validMain.basePacket.sceneDraws[0].material.hasMultiSrvPbrSlots() &&
            validMain.basePacket.sceneDraws[0].material.baseColorSlot().assetId == 2001 &&
            validMain.basePacket.sceneDraws[0].material.normalSlot().assetId == 2002 &&
            validMain.basePacket.sceneDraws[0].material.metallicRoughnessSlot().assetId == 2003 &&
            validMain.basePacket.sceneDraws[0].material.emissiveSlot().assetId == 2004,
        "4-slot multi-SRV material exposes baseColor, normal, metallicRoughness, and emissive bindings");

    const auto admMain = evaluateSceneProfileAdmission(validMain);
    require(admMain.admitted() &&
            admMain.census.fourSlotPbrDraws == 1 &&
            admMain.census.slotsWithBaseColor == 1 &&
            admMain.census.slotsWithNormal == 1 &&
            admMain.census.slotsWithMetallicRoughness == 1 &&
            admMain.census.slotsWithEmissive == 1,
        "MainScene admission certifies 4-slot multi-SRV physical census");

    // 3. Negative admission: UnknownFeatureBit
    {
        auto badBit = validMain;
        badBit.activeFeatureMask |= (1u << 30);
        const auto res = evaluateSceneProfileAdmission(badBit);
        require(!res.admitted() &&
                res.check == NativeSceneProfileAdmissionCheck::UnknownFeatureBit &&
                res.missingOrForbiddenFeatureMask == (1u << 30),
            "rejects unknown feature bit in activeFeatureMask");
    }

    // 4. Negative admission: MissingActiveFeatureDraws (zero silent fallback when an active feature has 0 draws)
    {
        auto missingDraws = validMain;
        missingDraws.activeFeatureMask |=
            nativeM3FeatureBit(NativeM3Feature::RiggedAvatarSkinning) |
            nativeM3FeatureBit(NativeM3Feature::BumpAndPostBump) |
            nativeM3FeatureBit(NativeM3Feature::CustomGltfAndControlAvatar);
        const auto res = evaluateSceneProfileAdmission(missingDraws);
        require(!res.admitted() &&
                res.check == NativeSceneProfileAdmissionCheck::MissingActiveFeatureDraws &&
                (res.missingOrForbiddenFeatureMask & nativeM3FeatureBit(NativeM3Feature::RiggedAvatarSkinning)) != 0 &&
                (res.missingOrForbiddenFeatureMask & nativeM3FeatureBit(NativeM3Feature::BumpAndPostBump)) != 0 &&
                (res.missingOrForbiddenFeatureMask & nativeM3FeatureBit(NativeM3Feature::CustomGltfAndControlAvatar)) != 0,
            "hard-rejects when activeFeatureMask requests draw families that have 0 physical draws");
    }

    // 5. Strict Alpha/Water Ordering: WorldAlphaBeforeWater -> WaterSurfaceAndOptics -> WorldAlphaAfterWater
    {
        auto orderedPkt = validMain;
        orderedPkt.waterOptics.enabled = true;
        orderedPkt.waterOptics.underwaterCamera = false;
        orderedPkt.waterOptics.waterPlane = {0.f, 1.f, 0.f, 0.f};

        NativeSceneDrawCommand preAlpha = orderedPkt.basePacket.sceneDraws[0];
        preAlpha.drawId = 2;
        preAlpha.passStage = NativeScenePassStage::WorldAlphaBeforeWater;
        preAlpha.material.family = NativeMaterialFamily::SimpleAlphaBlend;
        preAlpha.renderState.blendMode = NativeBlendMode::AlphaBlend;
        preAlpha.renderState.depthWrite = false;

        NativeSceneDrawCommand waterDraw = orderedPkt.basePacket.sceneDraws[0];
        waterDraw.drawId = 3;
        waterDraw.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
        waterDraw.material.family = NativeMaterialFamily::WaterSurface;
        waterDraw.shader.program = NativeShaderProgramKind::WaterSurface;
        waterDraw.renderState.blendMode = NativeBlendMode::AlphaBlend;

        NativeSceneDrawCommand postAlpha = preAlpha;
        postAlpha.drawId = 4;
        postAlpha.passStage = NativeScenePassStage::WorldAlphaAfterWater;
        postAlpha.material.family = NativeMaterialFamily::PbrAlphaBlend;

        orderedPkt.basePacket.sceneDraws.push_back(preAlpha);
        orderedPkt.basePacket.sceneDraws.push_back(waterDraw);
        orderedPkt.basePacket.sceneDraws.push_back(postAlpha);
        orderedPkt.activeFeatureMask |=
            nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater) |
            nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater) |
            nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPostWater) |
            nativeM3FeatureBit(NativeM3Feature::PbrAlphaBlend);

        const auto okOrder = evaluateSceneProfileAdmission(orderedPkt);
        require(okOrder.admitted() &&
                okOrder.census.alphaBeforeWaterDraws == 1 &&
                okOrder.census.waterSurfaceDraws == 1 &&
                okOrder.census.alphaAfterWaterDraws == 1 &&
                okOrder.census.strictStageOrderMaintained,
            "admits strictly ordered Opaque -> WorldAlphaBeforeWater -> WaterSurfaceAndOptics -> WorldAlphaAfterWater");

        // Swap WorldAlphaBeforeWater after WaterSurfaceAndOptics -> must fail with AlphaWaterOrderViolation
        auto badPreAfterWater = orderedPkt;
        std::swap(badPreAfterWater.basePacket.sceneDraws[1], badPreAfterWater.basePacket.sceneDraws[2]);
        const auto resBad1 = evaluateSceneProfileAdmission(badPreAfterWater);
        require(!resBad1.admitted() &&
                resBad1.check == NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation &&
                !resBad1.census.strictStageOrderMaintained,
            "rejects WorldAlphaBeforeWater placed after WaterSurfaceAndOptics");

        // Swap WaterSurfaceAndOptics after WorldAlphaAfterWater -> must fail with AlphaWaterOrderViolation
        auto badWaterAfterPost = orderedPkt;
        std::swap(badWaterAfterPost.basePacket.sceneDraws[2], badWaterAfterPost.basePacket.sceneDraws[3]);
        const auto resBad2 = evaluateSceneProfileAdmission(badWaterAfterPost);
        require(!resBad2.admitted() &&
                resBad2.check == NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation &&
                !resBad2.census.strictStageOrderMaintained,
            "rejects WaterSurfaceAndOptics placed after WorldAlphaAfterWater");

        // Place OpaqueWorld after WorldAlphaAfterWater -> must fail with StageSequenceViolation
        auto badOpaqueLate = orderedPkt;
        NativeSceneDrawCommand lateOpaque = orderedPkt.basePacket.sceneDraws[0];
        lateOpaque.drawId = 5;
        badOpaqueLate.basePacket.sceneDraws.push_back(lateOpaque);
        const auto resBad3 = evaluateSceneProfileAdmission(badOpaqueLate);
        require(!resBad3.admitted() &&
                resBad3.check == NativeSceneProfileAdmissionCheck::StageSequenceViolation,
            "rejects OpaqueWorld draw placed after alpha/water stages");
    }

    // 6. Water above-water vs underwater camera-side consistency checks
    {
        auto badWaterSide = validMain;
        badWaterSide.waterOptics.enabled = true;
        badWaterSide.waterOptics.waterPlane = {0.f, 1.f, 0.f, 0.f};
        badWaterSide.basePacket.camera.origin = {0.f, 3.f, 0.f}; // above water (y = +3)
        badWaterSide.waterOptics.underwaterCamera = true;       // claims underwater!
        const auto res = evaluateSceneProfileAdmission(badWaterSide);
        require(!res.admitted() &&
                res.check == NativeSceneProfileAdmissionCheck::WaterCameraSideMismatch,
            "rejects underwaterCamera=true when camera origin is above waterPlane");
    }

    // 7. Default-Probe Additive Local Lights contract & stage ordering checks
    {
        auto defProbe = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::ReflectionProbeDefaultFace, 2);
        defProbe.defaultProbeLights.enabled = true;
        defProbe.defaultProbeLights.executedAfterBaseSoften = true;
        defProbe.defaultProbeLights.executedBeforeAtmosphereAndWater = true;
        defProbe.defaultProbeLights.hdrClampMax = 10.0f;
        defProbe.defaultProbeLights.classicAttenuationScale = 1.0f;
        defProbe.defaultProbeLights.storageRoundingBits = 8;

        NativeLocalLightContract pt{};
        pt.lightId = 1;
        pt.isSpot = false;
        pt.positionView = {0.f, 0.f, -1.5f};
        pt.colorLinear = {0.8f, 0.6f, 0.3f};
        pt.radius = 6.0f;
        defProbe.defaultProbeLights.pointLights.push_back(pt);

        NativeLocalLightContract spLight{};
        spLight.lightId = 2;
        spLight.isSpot = true;
        spLight.positionView = {0.2f, 0.2f, -2.0f};
        spLight.directionView = {0.f, 0.f, 1.f};
        spLight.colorLinear = {0.3f, 0.7f, 0.9f};
        spLight.radius = 8.0f;
        spLight.spotCosInner = 0.95f;
        spLight.spotCosOuter = 0.75f;
        defProbe.defaultProbeLights.spotLights.push_back(spLight);

        defProbe.defaultProbeLights.clippedLightProofCount = 2;
        defProbe.defaultProbeLights.totalSubmittedLocalLightDraws = 4; // 1 point + 1 spot + 2 clipped
        defProbe.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);

        const auto okDef = evaluateSceneProfileAdmission(defProbe);
        require(okDef.admitted() &&
                okDef.census.localPointLightCount == 1 &&
                okDef.census.localSpotLightCount == 1 &&
                okDef.census.clippedLocalLightProofs == 2,
            "admits ReflectionProbeDefaultFace with point+spot additive lights and clipped proofs");

        // Order violation: executedBeforeAtmosphereAndWater = false
        auto badOrderDef = defProbe;
        badOrderDef.defaultProbeLights.executedBeforeAtmosphereAndWater = false;
        require(evaluateSceneProfileAdmission(badOrderDef).check ==
                NativeSceneProfileAdmissionCheck::DefaultProbeLightOrderViolation,
            "rejects default-source local lights when not ordered before atmosphere/water");

        // Census mismatch: totalSubmittedLocalLightDraws != point + spot + clipped
        auto badCountDef = defProbe;
        badCountDef.defaultProbeLights.totalSubmittedLocalLightDraws = 99;
        require(evaluateSceneProfileAdmission(badCountDef).check ==
                NativeSceneProfileAdmissionCheck::InvalidDefaultProbeLightContract,
            "rejects default-source local lights when totalSubmittedLocalLightDraws mismatches census");
    }

    // 8. Local Probe Source Profile Exclusions & Deterministic Draw Filtering
    {
        auto localProbe = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::ReflectionProbeLocalFace, 0);
        require(evaluateSceneProfileAdmission(localProbe).admitted(),
            "admits clean static opaque draw in ReflectionProbeLocalFace");

        // Inject avatar body draw into ReflectionProbeLocalFace -> must hard-reject
        auto badLocalAvatar = localProbe;
        badLocalAvatar.basePacket.sceneDraws[0].isAvatarBody = true;
        require(evaluateSceneProfileAdmission(badLocalAvatar).check ==
                NativeSceneProfileAdmissionCheck::ForbiddenDrawInCameraProfile,
            "ReflectionProbeLocalFace rejects avatar body draw");

        // Inject custom GLTF / control avatar into ReflectionProbeLocalFace -> must hard-reject
        auto badLocalGltf = localProbe;
        badLocalGltf.basePacket.sceneDraws[0].material.family = NativeMaterialFamily::CustomGltfAvatar;
        require(evaluateSceneProfileAdmission(badLocalGltf).check ==
                NativeSceneProfileAdmissionCheck::ForbiddenDrawInCameraProfile,
            "ReflectionProbeLocalFace rejects CustomGltfAvatar draw");

        // Verify filterDrawsForCameraProfile strips excluded draws while keeping static geometry
        std::vector<NativeSceneDrawCommand> mixedDraws = {
            localProbe.basePacket.sceneDraws[0],
            badLocalAvatar.basePacket.sceneDraws[0],
            badLocalGltf.basePacket.sceneDraws[0]};
        std::uint32_t excludedCount = 0;
        const auto filteredLocal = filterDrawsForCameraProfile(
            mixedDraws, NativeCameraProfileKind::ReflectionProbeLocalFace, &excludedCount);
        require(filteredLocal.size() == 1 && excludedCount == 2,
            "filterDrawsForCameraProfile strips avatar body and custom GLTF from ReflectionProbeLocalFace");
    }

    // 9. Hero/Planar Mirror, HDRI, DoF, SSGI, SSS, Volumetrics, and Cloud Shadows Contract Validation
    {
        auto mirrorCam = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::PlanarHeroMirror, 0);
        mirrorCam.planarMirror.enabled = true;
        mirrorCam.planarMirror.cameraMirrored = true;
        mirrorCam.planarMirror.clipPlane = {0.f, 1.f, 0.f, 0.f};
        mirrorCam.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
        require(evaluateSceneProfileAdmission(mirrorCam).admitted(),
            "admits valid PlanarHeroMirror camera with unit clipPlane and mirrored=true");

        auto unmirroredCam = mirrorCam;
        unmirroredCam.basePacket.camera.mirrored = false;
        require(evaluateSceneProfileAdmission(unmirroredCam).check ==
                NativeSceneProfileAdmissionCheck::InvalidMirrorClipPlaneOrCamera,
            "rejects PlanarHeroMirror when camera.mirrored is false");

        auto badHdri = validMain;
        badHdri.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::HdriEnvironmentSky);
        require(evaluateSceneProfileAdmission(badHdri).check ==
                NativeSceneProfileAdmissionCheck::MissingHdriEnvironmentContract,
            "rejects HdriEnvironmentSky without enabled contract and valid assetId");

        auto badDof = validMain;
        badDof.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::DepthOfField);
        badDof.depthOfField.enabled = true;
        badDof.depthOfField.focalDistance = -2.0f;
        require(evaluateSceneProfileAdmission(badDof).check ==
                NativeSceneProfileAdmissionCheck::InvalidDepthOfFieldContract,
            "rejects DepthOfField with negative focalDistance");

        auto badSsgi = validMain;
        badSsgi.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ScreenSpaceGlobalIllumination);
        badSsgi.ssgi.enabled = true;
        badSsgi.ssgi.raySteps = 0;
        require(evaluateSceneProfileAdmission(badSsgi).check ==
                NativeSceneProfileAdmissionCheck::InvalidSsgiContract,
            "rejects SSGI with raySteps=0");

        auto badSss = validMain;
        badSss.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::SubsurfaceScattering);
        badSss.sss.enabled = true;
        badSss.sss.diffusionWidth = 0.0f;
        require(evaluateSceneProfileAdmission(badSss).check ==
                NativeSceneProfileAdmissionCheck::InvalidSssContract,
            "rejects SSS with diffusionWidth=0");

        auto badVol = validMain;
        badVol.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::VolumetricLighting);
        badVol.volumetrics.enabled = true;
        badVol.volumetrics.marchSteps = 0;
        require(evaluateSceneProfileAdmission(badVol).check ==
                NativeSceneProfileAdmissionCheck::InvalidVolumetricsContract,
            "rejects VolumetricLighting with marchSteps=0");

        auto badCloud = validMain;
        badCloud.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::CloudShadows);
        badCloud.cloudShadows.enabled = true;
        badCloud.cloudShadows.cloudMaskAssetId = 0;
        require(evaluateSceneProfileAdmission(badCloud).check ==
                NativeSceneProfileAdmissionCheck::InvalidCloudShadowContract,
            "rejects CloudShadows with missing cloudMaskAssetId");

        // Alpha-blend family in OpaqueWorld or ReflectionProbeLocalFace must be rejected
        auto badAlphaOpaque = validMain;
        badAlphaOpaque.basePacket.sceneDraws[0].material.family = NativeMaterialFamily::SimpleAlphaBlend;
        badAlphaOpaque.activeFeatureMask = nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater);
        require(evaluateSceneProfileAdmission(badAlphaOpaque).check ==
                NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation,
            "rejects SimpleAlphaBlend material family placed in OpaqueWorld pass stage");

        auto badLocalProbeAlpha = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::ReflectionProbeLocalFace, 0);
        badLocalProbeAlpha.basePacket.sceneDraws[0].material.family = NativeMaterialFamily::SimpleAlphaBlend;
        require(evaluateSceneProfileAdmission(badLocalProbeAlpha).check ==
                NativeSceneProfileAdmissionCheck::ForbiddenDrawInCameraProfile,
            "rejects SimpleAlphaBlend draw in ReflectionProbeLocalFace camera profile");

        // DefaultProbeBaseSoften after DefaultProbeAdditiveLocalLights must be rejected
        auto badDefProbeStages = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::ReflectionProbeDefaultFace, 0);
        badDefProbeStages.defaultProbeLights.enabled = true;
        badDefProbeStages.defaultProbeLights.executedAfterBaseSoften = true;
        badDefProbeStages.defaultProbeLights.executedBeforeAtmosphereAndWater = true;
        NativeLocalLightContract pt{};
        pt.lightId = 1;
        pt.radius = 5.0f;
        badDefProbeStages.defaultProbeLights.pointLights.push_back(pt);
        badDefProbeStages.defaultProbeLights.clippedLightProofCount = 1;
        badDefProbeStages.defaultProbeLights.totalSubmittedLocalLightDraws = 2;
        NativeSceneDrawCommand addLightDraw = badDefProbeStages.basePacket.sceneDraws[0];
        addLightDraw.drawId = 2;
        addLightDraw.passStage = NativeScenePassStage::DefaultProbeAdditiveLocalLights;
        NativeSceneDrawCommand lateSoftenDraw = badDefProbeStages.basePacket.sceneDraws[0];
        lateSoftenDraw.drawId = 3;
        lateSoftenDraw.passStage = NativeScenePassStage::DefaultProbeBaseSoften;
        badDefProbeStages.basePacket.sceneDraws.push_back(addLightDraw);
        badDefProbeStages.basePacket.sceneDraws.push_back(lateSoftenDraw);
        badDefProbeStages.activeFeatureMask |=
            nativeM3FeatureBit(NativeM3Feature::ReflectionProbesNative) |
            nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
        require(evaluateSceneProfileAdmission(badDefProbeStages).check ==
                NativeSceneProfileAdmissionCheck::DefaultProbeLightOrderViolation,
            "rejects DefaultProbeBaseSoften placed after DefaultProbeAdditiveLocalLights");

        // filterDrawsForCameraProfile must strip MainScene-only sssStrength and specularGlareAlpha
        auto mainWithSssAndGlare = validMain;
        mainWithSssAndGlare.basePacket.sceneDraws[0].material.sssStrength = 0.45f;
        mainWithSssAndGlare.basePacket.sceneDraws[0].material.specularGlareAlpha = 0.60f;
        auto shadowFiltered = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::ShadowCascade, 0);
        shadowFiltered.basePacket.sceneDraws = filterDrawsForCameraProfile(
            mainWithSssAndGlare.basePacket.sceneDraws, NativeCameraProfileKind::ShadowCascade);
        shadowFiltered.activeFeatureMask =
            nativeM3FeatureBit(NativeM3Feature::PbrMultiSrvOpaqueAndMask) |
            nativeM3FeatureBit(NativeM3Feature::ShadowCascadesAndProjectors);
        require(shadowFiltered.basePacket.sceneDraws.size() == 1 &&
                shadowFiltered.basePacket.sceneDraws[0].material.sssStrength == 0.0f &&
                shadowFiltered.basePacket.sceneDraws[0].material.specularGlareAlpha == 0.0f &&
                evaluateSceneProfileAdmission(shadowFiltered).admitted(),
            "filterDrawsForCameraProfile strips MainScene-only sssStrength/specularGlareAlpha and admits ShadowCascade");
    }
}

static void checkD3D12DebugMessages(ID3D12Device* device)
{
    Com<ID3D12InfoQueue> infoQueue;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&infoQueue))) || !infoQueue)
        return;

    const UINT64 count = infoQueue->GetNumStoredMessages();
    for (UINT64 i = 0; i < count; ++i)
    {
        SIZE_T len = 0;
        infoQueue->GetMessage(i, nullptr, &len);
        if (len == 0) continue;
        std::vector<std::uint8_t> buf(len);
        auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (SUCCEEDED(infoQueue->GetMessage(i, msg, &len)))
        {
            if (msg->Severity == D3D12_MESSAGE_SEVERITY_ERROR ||
                msg->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION)
            {
                throw std::runtime_error(
                    std::string("D3D12 debug layer error: ") +
                    (msg->pDescription ? msg->pDescription : "unknown"));
            }
        }
    }
}

static void runGpuTests(const std::filesystem::path& outputDir)
{
    require(!std::filesystem::exists(outputDir) &&
            std::filesystem::create_directories(outputDir),
        "creates fresh M3 GPU evidence directory");

    Com<ID3D12Debug> debug;
    if (SUCCEEDED(::D3D12GetDebugInterface(IID_PPV_ARGS(&debug))) && debug)
    {
        debug->EnableDebugLayer();
    }

    Com<IDXGIFactory6> factory;
    require(SUCCEEDED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))), "creates DXGI factory");

    Com<IDXGIAdapter1> adapter;
    Com<ID3D12Device> device;
    for (UINT idx = 0;
         factory->EnumAdapterByGpuPreference(
             idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
         ++idx)
    {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
        {
            break;
        }
        adapter.Reset();
    }
    require(device != nullptr, "acquires hardware D3D12 device");

    NativePipelineCache psoCache;
    psoCache.setDeviceEpoch(1);
    processNativePipelineCache().setDeviceEpoch(1);
    invalidateCachedD3DShaders();

    NativeAssetCache assetCache;
    require(SUCCEEDED(assetCache.create(device.Get(), {}, 1)),
        "creates M3 NativeAssetCache");

    NativeResourceArenaBudget arenaBudget{};
    arenaBudget.uploadArenaBytes = 8ull * 1024ull * 1024ull;
    arenaBudget.cbvArenaBytes = 2ull * 1024ull * 1024ull;
    arenaBudget.srvDescriptorCapacity = 2048u;
    arenaBudget.samplerDescriptorCapacity = 1024u;

    NativeResourceArena resourceArena;
    require(SUCCEEDED(resourceArena.initialize(device.Get(), 1, arenaBudget)),
        "initializes M3 NativeResourceArena");

    NativeFrontendBackendExecutor executor;
    require(SUCCEEDED(executor.initialize(device.Get(), 1)),
        "initializes M3 NativeFrontendBackendExecutor");

    std::vector<SkyTextureSnapshot> sourceTextures = {
        makeSolidTexture(2001, 1, 200, 90, 50, 255),                       // baseColor
        makeCheckerTexture(2002, 1, 200, 128, 255, 220, 60, 128, 255, 60), // normal / emboss map
        makeSolidTexture(2003, 1, 230, 80, 210, 255),                      // metallicRoughness (occ, rough, metal)
        makeSolidTexture(2004, 1, 90, 140, 220, 255),                      // emissive texture
        makeSolidTexture(2005, 1, 40, 160, 230, 180),                      // water / blue alpha
        makeSolidTexture(2006, 1, 240, 60, 60, 190),                       // red alpha
        makeSolidTexture(2007, 1, 60, 240, 90, 190),                       // green alpha
        makeCheckerTexture(2008, 1, 250, 250, 250, 255, 20, 20, 20, 255),  // high-contrast checker for DoF
        makeSolidTexture(2009, 1, 180, 200, 245, 255),                     // HDRI sky map (bright)
        makeSolidTexture(2010, 1, 120, 120, 120, 255),                     // cloud shadow mask (mid)
        makeSolidTexture(2011, 1, 255, 220, 60, 255),                      // UI overlay texture
        makeSolidTexture(2012, 1, 15, 20, 25, 255)                         // dark HDRI / dark cloud mask
    };

    std::vector<NativeVertexBufferContract> sourceBuffers = {
        makeQuadBuffer(500, 1, -0.7f, -0.7f, 0.7f, 0.7f, 0.35f, {0.5f, 0.5f, 0.f, 0.f}),
        makeQuadBuffer(501, 1, -0.45f, -0.45f, 0.45f, 0.45f, 0.25f, {1.75f, 0.25f, 0.f, 0.f}),
        makeQuadBuffer(502, 1, -0.8f, -0.8f, 0.8f, 0.8f, 0.50f),
        makeQuadBuffer(503, 1, -0.45f, -0.45f, 0.45f, 0.45f, 0.25f, {47.75f, 109.25f, 0.f, 0.f})};

    NativeGlAuditTracker glTracker;
    NativeFrontendBackendCheck execCheck = NativeFrontendBackendCheck::Ready;

    // -------------------------------------------------------------------------
    // GPU Corpus 1: Multi-SRV PBR (4-slot vs 1-slot + Per-Slot UV & Samplers)
    // -------------------------------------------------------------------------
    NativeSceneProfileReceipt multiSrvReceipt{}, singleSrvReceipt{};
    {
        auto pkt4 = makeBaseProfilePacket(1, 1, NativeCameraProfileKind::MainScene);
        pkt4.basePacket.sceneDraws[0].material.emissiveFactor = {0.35f, 0.35f, 0.35f};
        pkt4.basePacket.sceneDraws[0].material.normalScale = 1.25f;

        auto pkt1 = pkt4;
        pkt1.basePacket.frame.number = 2;
        pkt1.basePacket.camera.frame = 2;
        pkt1.basePacket.sceneDraws[0].material.slotCount = 1;
        pkt1.basePacket.sceneDraws[0].material.emissiveFactor = {0.f, 0.f, 0.f};

        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    pkt4, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    multiSrvReceipt, &execCheck)) &&
                execCheck == NativeFrontendBackendCheck::Ready,
            "executes 4-slot multi-SRV PBR draw on GPU");

        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    pkt1, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    singleSrvReceipt, &execCheck)) &&
                execCheck == NativeFrontendBackendCheck::Ready,
            "executes 1-slot PBR draw on GPU");

        require(multiSrvReceipt.admission.census.fourSlotPbrDraws == 1 &&
                multiSrvReceipt.meanLuma > singleSrvReceipt.meanLuma + 5.0 &&
                multiSrvReceipt.edgeVariance > singleSrvReceipt.edgeVariance,
            "4-slot multi-SRV (baseColor+normal+metallicRoughness+emissive) produces higher luma and normal-map detail than 1-slot");

        // Verify per-slot UV transform and per-slot Point sampler on slot 3 (emissive checker texture 2008)
        auto uvSlot3A = pkt4;
        uvSlot3A.basePacket.frame.number = 101;
        uvSlot3A.basePacket.camera.frame = 101;
        uvSlot3A.basePacket.sceneDraws[0].material.emissiveFactor = {0.85f, 0.85f, 0.85f};
        uvSlot3A.basePacket.sceneDraws[0].material.slots[3] = makeSlot(2008, 1);
        uvSlot3A.basePacket.sceneDraws[0].material.slots[3].sampler.filter = SkyTextureFilter::Point;
        uvSlot3A.basePacket.sceneDraws[0].material.slots[3].uvRow0 = {0.0f, 0.0f, 0.0f, 0.0625f}; // texel (0,0) = 250
        uvSlot3A.basePacket.sceneDraws[0].material.slots[3].uvRow1 = {0.0f, 0.0f, 0.0f, 0.0625f};

        auto uvSlot3B = uvSlot3A;
        uvSlot3B.basePacket.frame.number = 102;
        uvSlot3B.basePacket.camera.frame = 102;
        uvSlot3B.basePacket.sceneDraws[0].material.slots[3].uvRow0 = {0.0f, 0.0f, 0.0f, 0.1875f}; // texel (1,0) = 20
        uvSlot3B.basePacket.sceneDraws[0].material.slots[3].uvRow1 = {0.0f, 0.0f, 0.0f, 0.0625f};

        NativeSceneProfileReceipt uvRecA{}, uvRecB{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    uvSlot3A, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, uvRecA, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    uvSlot3B, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, uvRecB, &execCheck)) &&
                uvRecA.meanLuma > uvRecB.meanLuma + 10.0,
            "per-slot UV transform and per-slot sampler on slot 3 (sEmissive / uUvRow0[3]) independently shifts sampled emissive texture on GPU");
    }

    // -------------------------------------------------------------------------
    // GPU Corpus 2: Rigging / Skinning (matrixPalette deformation + 110 joints)
    // -------------------------------------------------------------------------
    NativeSceneProfileReceipt riggedReceipt{};
    {
        auto rigPkt = makeBaseProfilePacket(3, 1, NativeCameraProfileKind::MainScene);
        auto& d = rigPkt.basePacket.sceneDraws[0];
        d.vertexBufferId = 501;
        d.material.rigged = true;
        d.shader.skinned = true;
        d.isAvatarBody = true;
        // Joint 0 & Joint 1 shift X by +0.35 and Y by +0.25
        std::array<float, 12> j0 = {
            1.f, 0.f, 0.f, 0.35f,
            0.f, 1.f, 0.f, 0.25f,
            0.f, 0.f, 1.f, 0.0f};
        std::array<float, 12> j1 = {
            1.f, 0.f, 0.f, 0.45f,
            0.f, 1.f, 0.f, 0.30f,
            0.f, 0.f, 1.f, 0.0f};
        d.skinJoints = {j0, j1};
        rigPkt.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::RiggedAvatarSkinning);

        auto unriggedPkt = rigPkt;
        unriggedPkt.basePacket.frame.number = 4;
        unriggedPkt.basePacket.camera.frame = 4;
        unriggedPkt.basePacket.sceneDraws[0].material.rigged = false;
        unriggedPkt.basePacket.sceneDraws[0].shader.skinned = false;
        unriggedPkt.basePacket.sceneDraws[0].isAvatarBody = false;
        unriggedPkt.basePacket.sceneDraws[0].skinJoints.clear();
        unriggedPkt.activeFeatureMask = nativeM3FeatureBit(NativeM3Feature::PbrMultiSrvOpaqueAndMask);

        NativeSceneProfileReceipt unriggedReceipt{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    rigPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    riggedReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    unriggedPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    unriggedReceipt, &execCheck)),
            "executes rigged vs unrigged mesh on GPU");

        require(riggedReceipt.admission.census.riggedDraws == 1 &&
                riggedReceipt.admission.census.totalSkinJoints == 2 &&
                riggedReceipt.frameReceipt.rgba8Readback != unriggedReceipt.frameReceipt.rgba8Readback,
            "vertex skinning palette deforms mesh position on GPU relative to unrigged mesh");

        // Verify full 110-joint skinning palette (kMaxNativeSkinJoints = 110) with vertices weighted to joints 47 and 109
        auto rig110Pkt = rigPkt;
        rig110Pkt.basePacket.frame.number = 103;
        rig110Pkt.basePacket.camera.frame = 103;
        rig110Pkt.basePacket.sceneDraws[0].vertexBufferId = 503; // weighted to joints 47 and 109
        const std::array<float, 12> identJoint = {
            1.f, 0.f, 0.f, 0.0f,
            0.f, 1.f, 0.f, 0.0f,
            0.f, 0.f, 1.f, 0.0f};
        rig110Pkt.basePacket.sceneDraws[0].skinJoints.assign(kMaxNativeSkinJoints, identJoint);
        rig110Pkt.basePacket.sceneDraws[0].skinJoints[47] = j1;
        rig110Pkt.basePacket.sceneDraws[0].skinJoints[109] = j0;

        NativeSceneProfileReceipt rig110Receipt{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    rig110Pkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    rig110Receipt, &execCheck)) &&
                rig110Receipt.admission.census.totalSkinJoints == kMaxNativeSkinJoints &&
                rig110Receipt.frameReceipt.rgba8Readback == riggedReceipt.frameReceipt.rgba8Readback &&
                rig110Receipt.frameReceipt.rgba8Readback != unriggedReceipt.frameReceipt.rgba8Readback,
            "full 110-joint skinning palette deforms vertices weighted to joints 47 and 109 on GPU without truncation");
    }

    // -------------------------------------------------------------------------
    // GPU Corpus 3: Fullbright, FullbrightShiny, Bump, PostBump, and Spot Cone
    // -------------------------------------------------------------------------
    {
        auto fbLit = makeBaseProfilePacket(5, 1, NativeCameraProfileKind::MainScene);
        fbLit.basePacket.sceneDraws[0].passStage = NativeScenePassStage::FullbrightAndShiny;
        fbLit.basePacket.sceneDraws[0].material.family = NativeMaterialFamily::Fullbright;
        fbLit.basePacket.sceneDraws[0].shader.program = NativeShaderProgramKind::Fullbright;
        fbLit.activeFeatureMask = nativeM3FeatureBit(NativeM3Feature::Fullbright);
        fbLit.shadowAttenuationFactor = 1.0f;

        auto fbShadowed = fbLit;
        fbShadowed.basePacket.frame.number = 6;
        fbShadowed.basePacket.camera.frame = 6;
        fbShadowed.shadowAttenuationFactor = 0.1f;

        NativeSceneProfileReceipt fbRec1{}, fbRec2{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    fbLit, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, fbRec1, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    fbShadowed, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, fbRec2, &execCheck)),
            "executes Fullbright under shadowAttenuation=1.0 vs 0.1");
        require(fbRec1.centerPixelRgba == fbRec2.centerPixelRgba,
            "Fullbright shader output is invariant to direct shadow attenuation");

        // PostBump scalar emboss + depth offset
        auto postBumpPkt = makeBaseProfilePacket(7, 1, NativeCameraProfileKind::MainScene);
        postBumpPkt.basePacket.sceneDraws[0].passStage = NativeScenePassStage::PostBump;
        postBumpPkt.basePacket.sceneDraws[0].material.family = NativeMaterialFamily::PostBump;
        postBumpPkt.basePacket.sceneDraws[0].material.postBumpParams = {1.0f, -0.001f, 1.0f, 1.2f};
        postBumpPkt.basePacket.sceneDraws[0].shader.program = NativeShaderProgramKind::PostBump;
        postBumpPkt.activeFeatureMask = nativeM3FeatureBit(NativeM3Feature::BumpAndPostBump);

        NativeSceneProfileReceipt pbRec{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    postBumpPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, pbRec, &execCheck)) &&
                pbRec.admission.census.bumpAndPostBumpDraws == 1 &&
                pbRec.edgeVariance > 1.0,
            "PostBump executes scalar alpha-emboss with checker texture contrast on GPU");

        // Directional spot-light cone attenuation (aimed toward quad vs aimed away from quad)
        auto spotToward = makeBaseProfilePacket(104, 1, NativeCameraProfileKind::MainScene);
        NativeLocalLightContract sp{};
        sp.lightId = 77;
        sp.isSpot = true;
        sp.positionView = {0.0f, 0.0f, -2.0f};
        sp.directionView = {0.0f, 0.0f, 1.0f}; // aimed +Z toward quad at z=0.35
        sp.colorLinear = {2.5f, 2.5f, 2.5f};
        sp.radius = 10.0f;
        sp.spotCosInner = 0.95f;
        sp.spotCosOuter = 0.80f;
        spotToward.mainLocalLights.push_back(sp);
        spotToward.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);

        auto spotAway = spotToward;
        spotAway.basePacket.frame.number = 105;
        spotAway.basePacket.camera.frame = 105;
        spotAway.mainLocalLights[0].directionView = {0.0f, 0.0f, -1.0f}; // aimed -Z away from quad

        NativeSceneProfileReceipt spotTowardRec{}, spotAwayRec{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    spotToward, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, spotTowardRec, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    spotAway, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, spotAwayRec, &execCheck)) &&
                spotTowardRec.meanLuma > spotAwayRec.meanLuma + 5.0,
            "directional spot-light cone illuminates surface inside spotCosOuter and culls illumination when aimed away");
    }

    // -------------------------------------------------------------------------
    // GPU Corpus 4: Strict Ordered Alpha Before/After Water
    // -------------------------------------------------------------------------
    NativeSceneProfileReceipt orderedAlphaWaterReceipt{};
    {
        auto orderPktA = makeBaseProfilePacket(8, 1, NativeCameraProfileKind::MainScene);
        orderPktA.waterOptics.enabled = true;
        orderPktA.waterOptics.underwaterCamera = false;
        orderPktA.waterOptics.waterPlane = {0.f, 1.f, 0.f, 0.f};

        // Pre-water alpha draw (Red, 2006)
        NativeSceneDrawCommand preAlpha = orderPktA.basePacket.sceneDraws[0];
        preAlpha.drawId = 2;
        preAlpha.passStage = NativeScenePassStage::WorldAlphaBeforeWater;
        preAlpha.material.family = NativeMaterialFamily::SimpleAlphaBlend;
        preAlpha.material.slotCount = 1;
        preAlpha.material.slots[0] = makeSlot(2006, 1); // Red
        preAlpha.shader.program = NativeShaderProgramKind::SimpleOpaque;
        preAlpha.renderState.blendMode = NativeBlendMode::AlphaBlend;
        preAlpha.renderState.depthEnable = false;
        preAlpha.renderState.depthWrite = false;

        // Water surface draw (Blue, 2005)
        NativeSceneDrawCommand waterDraw = preAlpha;
        waterDraw.drawId = 3;
        waterDraw.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
        waterDraw.material.family = NativeMaterialFamily::WaterSurface;
        waterDraw.material.slotCount = 2;
        waterDraw.material.slots[0] = makeSlot(2005, 1);
        waterDraw.material.slots[1] = makeSlot(2002, 1);
        waterDraw.shader.program = NativeShaderProgramKind::WaterSurface;

        // Post-water alpha draw (Green, 2007)
        NativeSceneDrawCommand postAlpha = preAlpha;
        postAlpha.drawId = 4;
        postAlpha.passStage = NativeScenePassStage::WorldAlphaAfterWater;
        postAlpha.material.family = NativeMaterialFamily::PbrAlphaBlend;
        postAlpha.material.slots[0] = makeSlot(2007, 1); // Green

        orderPktA.basePacket.sceneDraws.push_back(preAlpha);
        orderPktA.basePacket.sceneDraws.push_back(waterDraw);
        orderPktA.basePacket.sceneDraws.push_back(postAlpha);
        orderPktA.activeFeatureMask |=
            nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPreWater) |
            nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater) |
            nativeM3FeatureBit(NativeM3Feature::OrderedAlphaPostWater) |
            nativeM3FeatureBit(NativeM3Feature::PbrAlphaBlend);

        // Second packet with Red/Green swapped between pre-water and post-water
        auto orderPktB = orderPktA;
        orderPktB.basePacket.frame.number = 9;
        orderPktB.basePacket.camera.frame = 9;
        orderPktB.basePacket.sceneDraws[1].material.slots[0] = makeSlot(2007, 1); // Green pre-water
        orderPktB.basePacket.sceneDraws[3].material.slots[0] = makeSlot(2006, 1); // Red post-water

        NativeSceneProfileReceipt orderRecB{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    orderPktA, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    orderedAlphaWaterReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    orderPktB, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    orderRecB, &execCheck)),
            "executes ordered WorldAlphaBeforeWater -> WaterSurfaceAndOptics -> WorldAlphaAfterWater on GPU");

        require(orderedAlphaWaterReceipt.centerPixelRgba[1] > orderRecB.centerPixelRgba[1] &&
                orderRecB.centerPixelRgba[0] > orderedAlphaWaterReceipt.centerPixelRgba[0],
            "post-water alpha draw composites on top of water surface while pre-water alpha is attenuated beneath water");

        // Verify negative GPU rejection when WorldAlphaBeforeWater is placed after WaterSurfaceAndOptics
        auto invalidOrderGpu = orderPktA;
        invalidOrderGpu.basePacket.frame.number = 10;
        invalidOrderGpu.basePacket.camera.frame = 10;
        std::swap(invalidOrderGpu.basePacket.sceneDraws[1], invalidOrderGpu.basePacket.sceneDraws[2]);
        NativeSceneProfileReceipt badOrderReceipt{};
        require(FAILED(executor.executeSceneProfileFrame(
                    invalidOrderGpu, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    badOrderReceipt, &execCheck)) &&
                execCheck == NativeFrontendBackendCheck::InvalidFramePacket &&
                badOrderReceipt.admission.check == NativeSceneProfileAdmissionCheck::AlphaWaterOrderViolation,
            "executor.executeSceneProfileFrame rejects out-of-order alpha/water packet before GPU submission");
    }

    // -------------------------------------------------------------------------
    // GPU Corpus 5: Water Above-Water vs Underwater Camera + Caustics
    // -------------------------------------------------------------------------
    NativeSceneProfileReceipt aboveWaterReceipt{}, underWaterReceipt{}, underWaterCausticsReceipt{};
    {
        auto abovePkt = makeBaseProfilePacket(11, 1, NativeCameraProfileKind::MainScene);
        abovePkt.basePacket.camera.origin = {0.f, 2.5f, 0.f};
        abovePkt.waterOptics.enabled = true;
        abovePkt.waterOptics.underwaterCamera = false;
        abovePkt.waterOptics.waterPlane = {0.f, 1.f, 0.f, 0.f};
        abovePkt.waterOptics.waterFogColor = {0.02f, 0.25f, 0.42f, 1.0f};
        abovePkt.waterOptics.waterFogDensity = 0.28f;

        NativeSceneDrawCommand waterSurf = abovePkt.basePacket.sceneDraws[0];
        waterSurf.drawId = 2;
        waterSurf.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
        waterSurf.material.family = NativeMaterialFamily::WaterSurface;
        waterSurf.material.baseColorFactor = {0.25f, 0.65f, 0.90f, 0.45f};
        waterSurf.material.slotCount = 2;
        waterSurf.material.slots[0] = makeSlot(2005, 1);
        waterSurf.material.slots[1] = makeSlot(2002, 1);
        waterSurf.shader.program = NativeShaderProgramKind::WaterSurface;
        waterSurf.renderState.blendMode = NativeBlendMode::AlphaBlend;
        waterSurf.renderState.depthWrite = false;
        abovePkt.basePacket.sceneDraws.push_back(waterSurf);
        abovePkt.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::WaterAboveAndUnderwater);

        auto underPkt = abovePkt;
        underPkt.basePacket.frame.number = 12;
        underPkt.basePacket.camera.frame = 12;
        underPkt.basePacket.camera.origin = {0.f, -2.5f, 0.f};
        underPkt.waterOptics.underwaterCamera = true;

        auto causticPkt = underPkt;
        causticPkt.basePacket.frame.number = 13;
        causticPkt.basePacket.camera.frame = 13;
        causticPkt.waterOptics.causticsEnabled = true;
        causticPkt.waterOptics.causticsIntensity = 0.75f;
        causticPkt.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::WaterCaustics);

        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    abovePkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, aboveWaterReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    underPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, underWaterReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    causticPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, underWaterCausticsReceipt, &execCheck)),
            "executes above-water, underwater, and underwater+caustics frames on GPU");

        require(aboveWaterReceipt.frameReceipt.rgba8Readback != underWaterReceipt.frameReceipt.rgba8Readback &&
                underWaterCausticsReceipt.meanLuma > underWaterReceipt.meanLuma,
            "underwater camera applies water absorption/fog and underwater caustics increase underwater luma");
    }

    // -------------------------------------------------------------------------
    // GPU Corpus 6: Planar Mirror Clip-Plane, Depth-Buffer DoF Post-Pass,
    // Deferred Specular-Glare Alpha, HDRI, SSGI, SSS, Volumetrics, Cloud Shadows
    // -------------------------------------------------------------------------
    NativeSceneProfileReceipt dofSharpReceipt{}, dofInFocusReceipt{}, dofBlurredReceipt{};
    NativeSceneProfileReceipt mirrorClipHalfReceipt{}, mirrorClipFullReceipt{};
    NativeSceneProfileReceipt glareAlphaReceipt{};
    {
        // 6a. PlanarHeroMirror clip-plane proof on GPU
        auto mirHalf = makeBaseProfilePacket(14, 1, NativeCameraProfileKind::PlanarHeroMirror, 0);
        mirHalf.planarMirror.enabled = true;
        mirHalf.planarMirror.cameraMirrored = true;
        mirHalf.planarMirror.clipPlane = {0.f, 1.f, 0.f, 0.f}; // clips y < 0 (half of quad [-0.7, +0.7])
        mirHalf.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);

        auto mirFull = mirHalf;
        mirFull.basePacket.frame.number = 15;
        mirFull.basePacket.camera.frame = 15;
        mirFull.planarMirror.clipPlane = {0.f, 1.f, 0.f, 5.f}; // y + 5 >= 0 keeps entire quad

        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    mirHalf, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, mirrorClipHalfReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    mirFull, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, mirrorClipFullReceipt, &execCheck)),
            "executes PlanarHeroMirror with half-quad clipPlane vs full-quad clipPlane on GPU");

        require(mirrorClipHalfReceipt.frameReceipt.nonBackgroundScenePixelCount > 200 &&
                mirrorClipHalfReceipt.frameReceipt.nonBackgroundScenePixelCount * 3 <
                    mirrorClipFullReceipt.frameReceipt.nonBackgroundScenePixelCount * 2,
            "PlanarHeroMirror GPU shader clips geometry behind clipPlane");

        // 6b. Depth of Field GPU post-process pass proof (depth-aware Circle-of-Confusion)
        auto sharpPkt = makeBaseProfilePacket(16, 1, NativeCameraProfileKind::MainScene);
        sharpPkt.basePacket.sceneDraws[0].material.slotCount = 1;
        sharpPkt.basePacket.sceneDraws[0].material.slots[0] = makeSlot(2008, 1); // high-contrast checker

        auto inFocusPkt = sharpPkt;
        inFocusPkt.basePacket.frame.number = 106;
        inFocusPkt.basePacket.camera.frame = 106;
        inFocusPkt.depthOfField.enabled = true;
        inFocusPkt.depthOfField.focalDistance = 0.35f; // matches quad depth z=0.35!
        inFocusPkt.depthOfField.focalLengthMm = 50.0f;
        inFocusPkt.depthOfField.fStop = 2.0f;
        inFocusPkt.depthOfField.maxCoCRadiusPixels = 6.0f;
        inFocusPkt.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::DepthOfField);

        auto blurPkt = inFocusPkt;
        blurPkt.basePacket.frame.number = 17;
        blurPkt.basePacket.camera.frame = 17;
        blurPkt.depthOfField.focalDistance = 4.0f; // far from quad depth z=0.35 -> large CoC blur!

        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    sharpPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, dofSharpReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    inFocusPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, dofInFocusReceipt, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    blurPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, dofBlurredReceipt, &execCheck)),
            "executes sharp, DoF in-focus (focalDistance=0.35), and DoF out-of-focus (focalDistance=4.0) scenes on GPU");

        require(!dofSharpReceipt.dofPostPassExecuted &&
                dofInFocusReceipt.dofPostPassExecuted &&
                dofBlurredReceipt.dofPostPassExecuted &&
                dofInFocusReceipt.edgeVariance > dofSharpReceipt.edgeVariance * 0.90 &&
                dofBlurredReceipt.edgeVariance < dofInFocusReceipt.edgeVariance * 0.75,
            "GPU Depth-of-Field post-pass samples hardware depth buffer (t1): in-focus geometry stays sharp while out-of-focus geometry blurs");

        // 6c. Deferred Specular-Glare Alpha proof on GPU
        auto glarePkt = makeBaseProfilePacket(18, 1, NativeCameraProfileKind::MainScene);
        glarePkt.basePacket.sceneDraws[0].material.specularGlareAlpha = 0.5f;
        glarePkt.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::DeferredSpecularGlareAlpha);

        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    glarePkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, glareAlphaReceipt, &execCheck)) &&
                glareAlphaReceipt.nonDefaultAlphaPixelCount > 800 &&
                glareAlphaReceipt.centerPixelRgba[3] >= 125 &&
                glareAlphaReceipt.centerPixelRgba[3] <= 130,
            "DeferredSpecularGlareAlpha writes specular glare weight (0.5 -> ~128) into target alpha channel on GPU");

        // 6d. CloudShadows darkening & HDRI+SSGI+SSS+Volumetrics brightening + SRV texture proof on GPU
        auto cloudPkt = makeBaseProfilePacket(19, 1, NativeCameraProfileKind::MainScene);
        cloudPkt.cloudShadows.enabled = true;
        cloudPkt.cloudShadows.cloudMaskAssetId = 2010;
        cloudPkt.cloudShadows.cloudMaskRevision = 1;
        cloudPkt.cloudShadows.coverage = 0.9f;
        cloudPkt.cloudShadows.shadowDarkening = 0.8f;
        cloudPkt.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::CloudShadows);

        auto cloudDarkMaskPkt = cloudPkt;
        cloudDarkMaskPkt.basePacket.frame.number = 107;
        cloudDarkMaskPkt.basePacket.camera.frame = 107;
        cloudDarkMaskPkt.cloudShadows.cloudMaskAssetId = 2012; // dark cloud mask texture (t6)

        auto litEnvPkt = makeBaseProfilePacket(20, 1, NativeCameraProfileKind::MainScene);
        litEnvPkt.hdriEnvironment.enabled = true;
        litEnvPkt.hdriEnvironment.hdriAssetId = 2009; // bright HDRI sky map (t4)
        litEnvPkt.hdriEnvironment.hdriRevision = 1;
        litEnvPkt.hdriEnvironment.intensity = 1.4f;
        litEnvPkt.ssgi.enabled = true;
        litEnvPkt.ssgi.intensity = 0.5f;
        litEnvPkt.sss.enabled = true;
        litEnvPkt.sss.diffusionWidth = 0.45f;
        litEnvPkt.volumetrics.enabled = true;
        litEnvPkt.volumetrics.density = 0.25f;
        litEnvPkt.activeFeatureMask |=
            nativeM3FeatureBit(NativeM3Feature::HdriEnvironmentSky) |
            nativeM3FeatureBit(NativeM3Feature::ScreenSpaceGlobalIllumination) |
            nativeM3FeatureBit(NativeM3Feature::SubsurfaceScattering) |
            nativeM3FeatureBit(NativeM3Feature::VolumetricLighting);

        auto darkHdriPkt = litEnvPkt;
        darkHdriPkt.basePacket.frame.number = 108;
        darkHdriPkt.basePacket.camera.frame = 108;
        darkHdriPkt.hdriEnvironment.hdriAssetId = 2012; // dark HDRI sky map (t4) with identical intensity

        NativeSceneProfileReceipt cloudRec{}, cloudDarkMaskRec{}, litEnvRec{}, darkHdriRec{};
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    cloudPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, cloudRec, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    cloudDarkMaskPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, cloudDarkMaskRec, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    litEnvPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, litEnvRec, &execCheck)) &&
                SUCCEEDED(executor.executeSceneProfileFrame(
                    darkHdriPkt, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker, darkHdriRec, &execCheck)) &&
                litEnvRec.meanLuma > glareAlphaReceipt.meanLuma &&
                cloudRec.meanLuma < glareAlphaReceipt.meanLuma &&
                litEnvRec.meanLuma > darkHdriRec.meanLuma + 2.0 &&
                cloudRec.meanLuma > cloudDarkMaskRec.meanLuma + 1.5,
            "CloudShadows (t6) and HDRI (t4) genuinely sample bound SRV textures on GPU in addition to SSGI+SSS+Volumetrics");
    }

    // -------------------------------------------------------------------------
    // GPU Corpus 7: Full Multi-Camera Native Scene Graph (4 Shadow Cascades,
    // 2 Projector Shadows, Default Probe Face with Additive Local Lights,
    // Filtered Local Probe Face, Impostor Atlas, Planar Hero Mirror -> Combined
    // All-Families MainScene) + GPU-Direct Publication + Steady-State Proof
    // -------------------------------------------------------------------------
    NativeMultiCameraGraphReceipt graphReceipt{};
    NativeSceneProfileReceipt steadyCombinedReceipt{};
    {
        // Build Combined All-Families MainScene first so we can derive filtered auxiliary passes from it
        auto mainCombined = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::MainScene, 0);
        mainCombined.basePacket.sceneDraws.clear();

        const auto addStageDraw = [&](
            Id drawId,
            NativeScenePassStage stage,
            NativeMaterialFamily family,
            NativeShaderProgramKind prog,
            NativeBlendMode blend = NativeBlendMode::Opaque,
            bool rigged = false,
            bool customGltf = false,
            float glareAlpha = 0.0f) {
            NativeSceneDrawCommand d{};
            d.drawId = drawId;
            d.vertexBufferId = rigged ? 501u : 500u;
            d.vertexBufferRevision = 1;
            d.firstIndex = 0;
            d.indexCount = 6;
            d.passStage = stage;
            d.castsShadow = (stage == NativeScenePassStage::OpaqueWorld);
            d.isAvatarBody = rigged;
            d.isCustomGltfOrControlAvatar = customGltf;
            d.material.materialId = 400u + drawId;
            d.material.revision = 1;
            d.material.family = family;
            d.material.rigged = rigged;
            d.material.specularGlareAlpha = glareAlpha;
            d.material.sssStrength = 0.35f;
            d.material.slotCount = 4;
            d.material.slots[0] = makeSlot(2001, 1);
            d.material.slots[1] = makeSlot(2002, 1);
            d.material.slots[2] = makeSlot(2003, 1);
            d.material.slots[3] = makeSlot(2004, 1);
            d.shader.program = prog;
            d.shader.skinned = rigged;
            d.renderState.blendMode = blend;
            d.renderState.cullMode = NativeCullMode::None;
            d.renderState.depthEnable = true;
            d.renderState.depthWrite = (blend == NativeBlendMode::Opaque);
            if (rigged)
            {
                d.skinJoints = {{
                    1.f, 0.f, 0.f, 0.02f,
                    0.f, 1.f, 0.f, 0.02f,
                    0.f, 0.f, 1.f, 0.0f}};
            }
            mainCombined.basePacket.sceneDraws.push_back(std::move(d));
        };

        // Populate all scene families in strict stage order:
        addStageDraw(1,  NativeScenePassStage::OpaqueWorld, NativeMaterialFamily::SimpleOpaque, NativeShaderProgramKind::SimpleOpaque);
        addStageDraw(2,  NativeScenePassStage::OpaqueWorld, NativeMaterialFamily::GrassMask, NativeShaderProgramKind::GrassMask);
        addStageDraw(3,  NativeScenePassStage::OpaqueWorld, NativeMaterialFamily::TerrainPbr, NativeShaderProgramKind::TerrainSurface);
        addStageDraw(4,  NativeScenePassStage::OpaqueWorld, NativeMaterialFamily::LegacyMaterial, NativeShaderProgramKind::LegacyMaterial, NativeBlendMode::Opaque, false, false, 0.45f);
        addStageDraw(5,  NativeScenePassStage::OpaqueWorld, NativeMaterialFamily::PbrOpaque, NativeShaderProgramKind::PbrMesh);
        addStageDraw(6,  NativeScenePassStage::OpaqueWorld, NativeMaterialFamily::CustomGltfAvatar, NativeShaderProgramKind::CustomGltfAvatar, NativeBlendMode::Opaque, true, true);
        addStageDraw(7,  NativeScenePassStage::PostBump, NativeMaterialFamily::PostBump, NativeShaderProgramKind::PostBump);
        addStageDraw(8,  NativeScenePassStage::FullbrightAndShiny, NativeMaterialFamily::Fullbright, NativeShaderProgramKind::Fullbright);
        addStageDraw(9,  NativeScenePassStage::FullbrightAndShiny, NativeMaterialFamily::FullbrightShiny, NativeShaderProgramKind::FullbrightShiny);
        addStageDraw(10, NativeScenePassStage::WorldAlphaBeforeWater, NativeMaterialFamily::ParticleAlpha, NativeShaderProgramKind::ParticleLight, NativeBlendMode::AlphaBlend);
        addStageDraw(11, NativeScenePassStage::WaterSurfaceAndOptics, NativeMaterialFamily::WaterSurface, NativeShaderProgramKind::WaterSurface, NativeBlendMode::AlphaBlend);
        addStageDraw(12, NativeScenePassStage::WorldAlphaAfterWater, NativeMaterialFamily::PbrAlphaBlend, NativeShaderProgramKind::PbrMesh, NativeBlendMode::AlphaBlend);

        // Verify that passing unfiltered MainScene draws into ReflectionProbeLocalFace fails admission
        {
            auto unfilteredLocalProbe = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::ReflectionProbeLocalFace, 0);
            unfilteredLocalProbe.basePacket.sceneDraws = mainCombined.basePacket.sceneDraws;
            NativeMultiCameraGraphReceipt badGraphRec{};
            require(FAILED(executor.executeMultiCameraSceneGraph(
                        {unfilteredLocalProbe}, {3099u}, mainCombined,
                        sourceTextures, sourceBuffers,
                        assetCache, resourceArena, psoCache, glTracker,
                        badGraphRec, &execCheck)) &&
                    execCheck == NativeFrontendBackendCheck::InvalidFramePacket,
                "executeMultiCameraSceneGraph rejects unfiltered MainScene draws containing avatars/alpha in ReflectionProbeLocalFace");
        }

        std::vector<NativeSceneProfilePacket> auxPasses;
        std::vector<Id> auxAssetIds;

        // 4 Shadow Cascades (0..3) filtered from mainCombined -> published as assets 3001..3004
        for (std::uint32_t c = 0; c < 4; ++c)
        {
            auto sc = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::ShadowCascade, c);
            sc.basePacket.sceneDraws = filterDrawsForCameraProfile(
                mainCombined.basePacket.sceneDraws, NativeCameraProfileKind::ShadowCascade);
            sc.activeFeatureMask =
                evaluateSceneProfileAdmission(sc).census.observedFeatureMask |
                nativeM3FeatureBit(NativeM3Feature::ShadowCascadesAndProjectors);
            auxPasses.push_back(std::move(sc));
            auxAssetIds.push_back(3001u + c);
        }

        // 2 Projector Shadows (0..1) filtered from mainCombined -> published as assets 3005..3006
        for (std::uint32_t p = 0; p < 2; ++p)
        {
            auto ps = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::ProjectorShadow, p);
            ps.basePacket.sceneDraws = filterDrawsForCameraProfile(
                mainCombined.basePacket.sceneDraws, NativeCameraProfileKind::ProjectorShadow);
            ps.activeFeatureMask =
                evaluateSceneProfileAdmission(ps).census.observedFeatureMask |
                nativeM3FeatureBit(NativeM3Feature::ShadowCascadesAndProjectors);
            auxPasses.push_back(std::move(ps));
            auxAssetIds.push_back(3005u + p);
        }

        // 1 Default Reflection Probe Face (face 0) with additive point+spot local lights -> asset 3007
        {
            auto defFace = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::ReflectionProbeDefaultFace, 0);
            defFace.defaultProbeLights.enabled = true;
            defFace.defaultProbeLights.executedAfterBaseSoften = true;
            defFace.defaultProbeLights.executedBeforeAtmosphereAndWater = true;
            defFace.defaultProbeLights.hdrClampMax = 10.0f;
            defFace.defaultProbeLights.classicAttenuationScale = 1.2f;
            defFace.defaultProbeLights.storageRoundingBits = 8;

            NativeLocalLightContract pt{};
            pt.lightId = 10;
            pt.isSpot = false;
            pt.positionView = {0.f, 0.f, -1.0f};
            pt.colorLinear = {0.9f, 0.7f, 0.4f};
            pt.radius = 6.0f;
            defFace.defaultProbeLights.pointLights.push_back(pt);

            NativeLocalLightContract sp{};
            sp.lightId = 11;
            sp.isSpot = true;
            sp.positionView = {0.1f, 0.1f, -1.5f};
            sp.directionView = {0.f, 0.f, 1.f};
            sp.colorLinear = {0.4f, 0.8f, 1.0f};
            sp.radius = 8.0f;
            sp.spotCosInner = 0.95f;
            sp.spotCosOuter = 0.70f;
            defFace.defaultProbeLights.spotLights.push_back(sp);

            defFace.defaultProbeLights.clippedLightProofCount = 1;
            defFace.defaultProbeLights.totalSubmittedLocalLightDraws = 3;
            defFace.activeFeatureMask |=
                nativeM3FeatureBit(NativeM3Feature::ReflectionProbesNative) |
                nativeM3FeatureBit(NativeM3Feature::ParticleSystemAndLights);
            auxPasses.push_back(std::move(defFace));
            auxAssetIds.push_back(3007u);
        }

        // 1 Local Reflection Probe Face (face 1) filtered from mainCombined -> asset 3008
        {
            auto locFace = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::ReflectionProbeLocalFace, 1);
            locFace.basePacket.sceneDraws = filterDrawsForCameraProfile(
                mainCombined.basePacket.sceneDraws, NativeCameraProfileKind::ReflectionProbeLocalFace);
            locFace.activeFeatureMask =
                evaluateSceneProfileAdmission(locFace).census.observedFeatureMask |
                nativeM3FeatureBit(NativeM3Feature::ReflectionProbesNative);
            auxPasses.push_back(std::move(locFace));
            auxAssetIds.push_back(3008u);
        }

        // 1 Impostor Atlas pass -> asset 3009
        {
            auto impPass = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::ImpostorAtlas, 0);
            impPass.basePacket.sceneDraws[0].vertexBufferId = 501;
            impPass.basePacket.sceneDraws[0].material.rigged = true;
            impPass.basePacket.sceneDraws[0].shader.skinned = true;
            impPass.basePacket.sceneDraws[0].isAvatarBody = true;
            impPass.basePacket.sceneDraws[0].skinJoints = {{
                1.f, 0.f, 0.f, 0.05f,
                0.f, 1.f, 0.f, 0.05f,
                0.f, 0.f, 1.f, 0.0f}};
            impPass.activeFeatureMask |=
                nativeM3FeatureBit(NativeM3Feature::RiggedAvatarSkinning) |
                nativeM3FeatureBit(NativeM3Feature::ImpostorAtlasNative);
            auxPasses.push_back(std::move(impPass));
            auxAssetIds.push_back(3009u);
        }

        // 1 Planar Hero Mirror pass -> asset 3010
        {
            auto mirPass = makeBaseProfilePacket(30, 1, NativeCameraProfileKind::PlanarHeroMirror, 0);
            mirPass.planarMirror.enabled = true;
            mirPass.planarMirror.cameraMirrored = true;
            mirPass.planarMirror.clipPlane = {0.f, 1.f, 0.f, 0.25f};
            mirPass.activeFeatureMask |= nativeM3FeatureBit(NativeM3Feature::HeroPlanarMirror);
            auxPasses.push_back(std::move(mirPass));
            auxAssetIds.push_back(3010u);
        }

        // Bind published ImpostorAtlas (3009) on post-water alpha draw slot 0 to prove native consumption
        mainCombined.impostorAtlasAssetId = 3009;
        mainCombined.basePacket.sceneDraws.back().material.slots[0] = makeSlot(3009, 30);
        mainCombined.basePacket.sceneDraws.back().material.slots[0].sampler.filter = SkyTextureFilter::Linear;
        mainCombined.basePacket.sceneDraws.back().material.slots[0].sampler.lastMip = 0;

        // Enable all contracts on mainCombined so all 26 M3 features are simultaneously active!
        mainCombined.waterOptics.enabled = true;
        mainCombined.waterOptics.underwaterCamera = false;
        mainCombined.waterOptics.waterPlane = {0.f, 1.f, 0.f, 0.f};
        mainCombined.waterOptics.causticsEnabled = true;
        mainCombined.waterOptics.causticsIntensity = 0.4f;

        mainCombined.hdriEnvironment.enabled = true;
        mainCombined.hdriEnvironment.hdriAssetId = 2009;
        mainCombined.hdriEnvironment.hdriRevision = 1;
        mainCombined.hdriEnvironment.intensity = 1.15f;

        mainCombined.planarMirror.enabled = true;
        mainCombined.planarMirror.mirrorTextureAssetId = 3010; // published by PlanarHeroMirror pass!
        mainCombined.planarMirror.mirrorTextureRevision = 30;
        mainCombined.planarMirror.clipPlane = {0.f, 1.f, 0.f, 0.25f};
        mainCombined.planarMirror.reflectivity = 0.65f;

        mainCombined.depthOfField.enabled = true;
        mainCombined.depthOfField.focalDistance = 4.0f;
        mainCombined.depthOfField.focalLengthMm = 50.0f;
        mainCombined.depthOfField.fStop = 2.8f;
        mainCombined.depthOfField.maxCoCRadiusPixels = 3.0f;

        mainCombined.ssgi.enabled = true;
        mainCombined.sss.enabled = true;
        mainCombined.volumetrics.enabled = true;

        mainCombined.cloudShadows.enabled = true;
        mainCombined.cloudShadows.cloudMaskAssetId = 2010;
        mainCombined.cloudShadows.cloudMaskRevision = 1;

        mainCombined.shadowAttenuationFactor = 0.85f;
        mainCombined.probeEnvironmentBoost = 0.35f;
        mainCombined.activeFeatureMask = kKnownNativeM3FeatureMask;

        // Add UI overlay draw in top-left 12x12 scissor box
        NativeUiDrawCommand ui{};
        ui.textureAssetId = 2011;
        ui.textureRevision = 1;
        ui.renderState.blendMode = NativeBlendMode::AlphaBlend;
        ui.renderState.cullMode = NativeCullMode::None;
        ui.renderState.depthEnable = false;
        ui.renderState.depthWrite = false;
        ui.renderState.scissorEnable = true;
        ui.renderState.scissorRect = {4, 4, 16, 16};
        ui.vertices = {
            {{4.f,  4.f, 0.f}, {0.f, 0.f}, {255, 220, 60, 255}},
            {{16.f, 4.f, 0.f}, {1.f, 0.f}, {255, 220, 60, 255}},
            {{16.f, 16.f, 0.f}, {1.f, 1.f}, {255, 220, 60, 255}},
            {{4.f,  16.f, 0.f}, {0.f, 1.f}, {255, 220, 60, 255}},
        };
        ui.indices = {0, 1, 2, 0, 2, 3};
        mainCombined.basePacket.uiDraws.push_back(ui);

        require(SUCCEEDED(executor.executeMultiCameraSceneGraph(
                    auxPasses, auxAssetIds, mainCombined,
                    sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    graphReceipt, &execCheck)) &&
                execCheck == NativeFrontendBackendCheck::Ready,
            "executes complete multi-camera native scene graph (ShadowCascades + ProjectorShadows + DefaultProbe + LocalProbe + ImpostorAtlas + PlanarMirror -> MainScene) without GL");

        require(graphReceipt.shadowCascadePassesExecuted == 4 &&
                graphReceipt.projectorShadowPassesExecuted == 2 &&
                graphReceipt.defaultProbeFacePassesExecuted == 1 &&
                graphReceipt.localProbeFacePassesExecuted == 1 &&
                graphReceipt.impostorAtlasPassesExecuted == 1 &&
                graphReceipt.planarMirrorPassesExecuted == 1 &&
                graphReceipt.publishedAuxiliaryTextures == 10 &&
                graphReceipt.gpuDirectPublishedTextures == 10 &&
                assetCache.queryResidency().gpuDirectPublications == 10 &&
                graphReceipt.mainSceneReceipt.frameReceipt.uploadedTextureCount == 1 &&
                graphReceipt.mainSceneReceipt.frameReceipt.assetTextureMissesDelta == 1 &&
                graphReceipt.glUnexpectedViolations == 0 &&
                graphReceipt.glTotalDependencies == 0 &&
                graphReceipt.mainSceneReceipt.admission.admitted() &&
                graphReceipt.mainSceneReceipt.admission.census.observedFeatureMask == kKnownNativeM3FeatureMask &&
                graphReceipt.mainSceneReceipt.frameReceipt.nonBackgroundScenePixelCount > 500 &&
                graphReceipt.mainSceneReceipt.frameReceipt.uiOverlayPixelCount == 12 * 12,
            "multi-camera graph certifies all 26 M3 features, 10 GPU-direct auxiliary publications (0 auxiliary cache misses or staging re-uploads in MainScene), and 0 GL dependencies");

        // Run a second steady-state frame of mainCombined (with wired auxiliary assets) and verify 0 misses!
        auto steadyMain = mainCombined;
        steadyMain.directionalShadowAssetId = 3001;
        steadyMain.directionalShadowRevision = 30;
        steadyMain.projectorShadowAssetId = 3005;
        steadyMain.projectorShadowRevision = 30;
        steadyMain.defaultProbeAssetId = 3007;
        steadyMain.defaultProbeRevision = 30;
        steadyMain.localProbeAssetId = 3008;
        steadyMain.localProbeRevision = 30;
        steadyMain.basePacket.frame.number = 31;
        steadyMain.basePacket.frame.previous = 30;
        steadyMain.basePacket.frame.reset = Reset::None;
        steadyMain.basePacket.camera.frame = 31;
        require(SUCCEEDED(executor.executeSceneProfileFrame(
                    steadyMain, sourceTextures, sourceBuffers,
                    assetCache, resourceArena, psoCache, glTracker,
                    steadyCombinedReceipt, &execCheck)) &&
                execCheck == NativeFrontendBackendCheck::Ready &&
                steadyCombinedReceipt.frameReceipt.uploadedTextureCount == 0 &&
                steadyCombinedReceipt.frameReceipt.psoCacheMissesDelta == 0 &&
                steadyCombinedReceipt.frameReceipt.rootSigMissesDelta == 0 &&
                steadyCombinedReceipt.frameReceipt.shaderMissesDelta == 0 &&
                steadyCombinedReceipt.frameReceipt.assetTextureMissesDelta == 0 &&
                steadyCombinedReceipt.frameReceipt.assetBufferMissesDelta == 0 &&
                steadyCombinedReceipt.frameReceipt.renderTargetReallocationsDelta == 0 &&
                steadyCombinedReceipt.frameReceipt.rgba8Readback ==
                    graphReceipt.mainSceneReceipt.frameReceipt.rgba8Readback,
            "steady-state combined M3 scene frame reuses all pipelines, shaders, textures, buffers, and targets with bit-exact output");
    }

    checkD3D12DebugMessages(device.Get());

    // Save binary readback and JSON report
    {
        std::ofstream binOut(outputDir / "m3_combined_main_rgba8.bin", std::ios::binary);
        binOut.write(
            reinterpret_cast<const char*>(graphReceipt.mainSceneReceipt.frameReceipt.rgba8Readback.data()),
            static_cast<std::streamsize>(graphReceipt.mainSceneReceipt.frameReceipt.rgba8Readback.size()));
        require(bool(binOut), "writes m3_combined_main_rgba8.bin");
    }

    std::ofstream report(outputDir / "report.json");
    report << "{\n"
           << "  \"schema\": \"firedodo-native-m3-scene-profiles-v1\",\n"
           << "  \"status\": \"pass\",\n"
           << "  \"hardwareGPUExecuted\": true,\n"
           << "  \"checksPassed\": " << gChecks << ",\n"
           << "  \"inventoriedM3Features\": " << m3FeatureProfileMatrix().size() << ",\n"
           << "  \"observedMainFeatureMask\": " << graphReceipt.mainSceneReceipt.admission.census.observedFeatureMask << ",\n"
           << "  \"expectedFullFeatureMask\": " << kKnownNativeM3FeatureMask << ",\n"
           << "  \"glDependenciesInNativeFrames\": " << graphReceipt.glTotalDependencies << ",\n"
           << "  \"glUnexpectedViolationsInNativeFrames\": " << graphReceipt.glUnexpectedViolations << ",\n"
           << "  \"shadowCascadePassesExecuted\": " << graphReceipt.shadowCascadePassesExecuted << ",\n"
           << "  \"projectorShadowPassesExecuted\": " << graphReceipt.projectorShadowPassesExecuted << ",\n"
           << "  \"defaultProbeFacePassesExecuted\": " << graphReceipt.defaultProbeFacePassesExecuted << ",\n"
           << "  \"localProbeFacePassesExecuted\": " << graphReceipt.localProbeFacePassesExecuted << ",\n"
           << "  \"impostorAtlasPassesExecuted\": " << graphReceipt.impostorAtlasPassesExecuted << ",\n"
           << "  \"planarMirrorPassesExecuted\": " << graphReceipt.planarMirrorPassesExecuted << ",\n"
           << "  \"publishedAuxiliaryTextures\": " << graphReceipt.publishedAuxiliaryTextures << ",\n"
           << "  \"gpuDirectPublishedTextures\": " << graphReceipt.gpuDirectPublishedTextures << ",\n"
           << "  \"combinedMainSceneDraws\": " << graphReceipt.mainSceneReceipt.admission.census.totalSceneDraws << ",\n"
           << "  \"combinedMainFourSlotPbrDraws\": " << graphReceipt.mainSceneReceipt.admission.census.fourSlotPbrDraws << ",\n"
           << "  \"combinedMainRiggedDraws\": " << graphReceipt.mainSceneReceipt.admission.census.riggedDraws << ",\n"
           << "  \"combinedMainScenePixels\": " << graphReceipt.mainSceneReceipt.frameReceipt.nonBackgroundScenePixelCount << ",\n"
           << "  \"combinedMainUiPixels\": " << graphReceipt.mainSceneReceipt.frameReceipt.uiOverlayPixelCount << ",\n"
           << "  \"steadyStateBitExact\": true,\n"
           << "  \"steadyStateUploadsPerFrame\": " << steadyCombinedReceipt.frameReceipt.uploadedTextureCount << ",\n"
           << "  \"steadyStatePsoMissesPerFrame\": " << steadyCombinedReceipt.frameReceipt.psoCacheMissesDelta << ",\n"
           << "  \"steadyStateShaderMissesPerFrame\": " << steadyCombinedReceipt.frameReceipt.shaderMissesDelta << ",\n"
           << "  \"steadyStateAssetMissesPerFrame\": " << steadyCombinedReceipt.frameReceipt.assetTextureMissesDelta << ",\n"
           << "  \"dofSharpEdgeVariance\": " << dofSharpReceipt.edgeVariance << ",\n"
           << "  \"dofInFocusEdgeVariance\": " << dofInFocusReceipt.edgeVariance << ",\n"
           << "  \"dofBlurredEdgeVariance\": " << dofBlurredReceipt.edgeVariance << ",\n"
           << "  \"mirrorClipHalfPixels\": " << mirrorClipHalfReceipt.frameReceipt.nonBackgroundScenePixelCount << ",\n"
           << "  \"mirrorClipFullPixels\": " << mirrorClipFullReceipt.frameReceipt.nonBackgroundScenePixelCount << ",\n"
           << "  \"glareAlphaCenterA\": " << static_cast<unsigned>(glareAlphaReceipt.centerPixelRgba[3]) << "\n"
           << "}\n";
    report.close();
    require(bool(report), "writes M3 GPU evidence report.json");
}
} // namespace m3_scene_profiles_test

int main(int argc, char** argv)
{
    try
    {
        const bool cpuOnly = (argc == 2 && std::strcmp(argv[1], "--cpu-only") == 0);
        const bool gpuRun = (argc == 3 && std::strcmp(argv[1], "--output") == 0);
        if (!cpuOnly && !gpuRun)
        {
            std::cerr << "Usage: --cpu-only | --output <new-directory>" << std::endl;
            return 1;
        }

        m3_scene_profiles_test::runCpuTests();
        if (cpuOnly)
        {
            std::cout << "PASS M3 scene & source profiles CPU checks="
                      << m3_scene_profiles_test::gChecks << std::endl;
            return 0;
        }

        const auto outPath = std::filesystem::absolute(std::filesystem::u8path(argv[2]));
        m3_scene_profiles_test::runGpuTests(outPath);
        std::cout << "PASS M3 scene & source profiles CPU+GPU checks="
                  << m3_scene_profiles_test::gChecks << std::endl;
        return 0;
    }
    catch (const std::exception& ex)
    {
        std::cerr << "FAIL M3 scene & source profiles: " << ex.what() << std::endl;
        return 1;
    }
}
