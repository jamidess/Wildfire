// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Firedodo Native D3D12 — M5 Verification Suite:
// Motion, Temporal History, SSR/Exposure/Glow Persistence, Native Temporal/Spatial
// Upscalers, and Full Public NGX D3D12 DLSS Path.
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>

#include "../firedodo_native_frontend_backend.h"
#include "../firedodo_native_continuous_world.h"
#include "../firedodo_native_temporal_motion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace firedodo_native;

namespace
{

void requireCheck(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "[FAIL] " << message << std::endl;
        std::exit(1);
    }
}

float halfToFloat(std::uint16_t h) noexcept
{
    const std::uint32_t sign = static_cast<std::uint32_t>(h & 0x8000u) << 16;
    std::uint32_t exp = (h >> 10) & 0x1Fu;
    std::uint32_t mant = h & 0x03FFu;
    std::uint32_t bits = 0;

    if (exp == 0)
    {
        if (mant == 0)
        {
            bits = sign;
        }
        else
        {
            exp = 1;
            while ((mant & 0x0400u) == 0)
            {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
        }
    }
    else if (exp == 31)
    {
        bits = sign | 0x7F800000u | (mant << 13);
    }
    else
    {
        bits = sign | ((exp + (127 - 15)) << 23) | (mant << 13);
    }

    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(float));
    return out;
}

std::array<float, 4> readHalf4Pixel(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t rowPitch,
    std::uint32_t x,
    std::uint32_t y)
{
    const auto* row = bytes.data() + static_cast<std::size_t>(y) * rowPitch;
    std::uint16_t raw[4]{};
    std::memcpy(raw, row + static_cast<std::size_t>(x) * 8u, 8u);
    return {
        halfToFloat(raw[0]),
        halfToFloat(raw[1]),
        halfToFloat(raw[2]),
        halfToFloat(raw[3])};
}

std::array<float, 2> readFloat2Pixel(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t rowPitch,
    std::uint32_t x,
    std::uint32_t y)
{
    const auto* row = bytes.data() + static_cast<std::size_t>(y) * rowPitch;
    float raw[2]{};
    std::memcpy(raw, row + static_cast<std::size_t>(x) * 8u, 8u);
    return {raw[0], raw[1]};
}

float readFloatPixel(
    const std::vector<std::uint8_t>& bytes,
    std::uint32_t rowPitch,
    std::uint32_t x,
    std::uint32_t y)
{
    const auto* row = bytes.data() + static_cast<std::size_t>(y) * rowPitch;
    float raw = 0.0f;
    std::memcpy(&raw, row + static_cast<std::size_t>(x) * 4u, 4u);
    return raw;
}

std::array<float, 16> makeTranslationMatrix(float tx, float ty, float tz) noexcept
{
    auto m = makeIdentityMatrix4();
    m[12] = tx;
    m[13] = ty;
    m[14] = tz;
    return m;
}

NativeTemporalMotionDrawCommand makeQuadDraw(
    Id entityId,
    float centerX,
    float centerY,
    float halfW,
    float halfH,
    float zDepth,
    const std::array<float, 4>& hdrColor,
    NativeVelocityWritePolicy policy = NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming)
{
    NativeTemporalMotionDrawCommand cmd{};
    cmd.entityId = entityId;
    cmd.velocityPolicy = policy;
    cmd.baseHdrColor = hdrColor;
    cmd.worldMatrix = makeTranslationMatrix(centerX, centerY, 0.0f);

    const float x0 = -halfW;
    const float x1 = +halfW;
    const float y0 = -halfH;
    const float y1 = +halfH;

    cmd.vertices = {
        {{x0, y0, zDepth}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 0.0f}},
        {{x1, y0, zDepth}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 0.0f}},
        {{x1, y1, zDepth}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 0.0f}},
        {{x0, y1, zDepth}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 0.0f}},
    };
    cmd.indices = {0, 1, 2, 0, 2, 3};
    return cmd;
}

// ============================================================================
// CPU Contract Verification Suite
// ============================================================================
void runCpuContractSuite()
{
    // 1. Camera source classification and ownership
    requireCheck(
        classifyCameraSourceProfile(NativeCameraProfileKind::MainScene) ==
            NativeCameraSourceProfile::MainCamera,
        "MainScene maps to MainCamera");
    requireCheck(
        classifyCameraSourceProfile(NativeCameraProfileKind::ShadowCascade) ==
            NativeCameraSourceProfile::ShadowDirectionalAndProjector &&
        classifyCameraSourceProfile(NativeCameraProfileKind::ProjectorShadow) ==
            NativeCameraSourceProfile::ShadowDirectionalAndProjector,
        "Shadow cameras map to ShadowDirectionalAndProjector");
    requireCheck(
        classifyCameraSourceProfile(NativeCameraProfileKind::ReflectionProbeDefaultFace) ==
            NativeCameraSourceProfile::ReflectionProbeCapture &&
        classifyCameraSourceProfile(NativeCameraProfileKind::ReflectionProbeLocalFace) ==
            NativeCameraSourceProfile::ReflectionProbeCapture,
        "ReflectionProbe faces map to ReflectionProbeCapture");
    requireCheck(
        classifyCameraSourceProfile(NativeCameraProfileKind::ImpostorAtlas) ==
            NativeCameraSourceProfile::ImpostorCapture,
        "ImpostorAtlas maps to ImpostorCapture");
    requireCheck(
        classifyCameraSourceProfile(NativeCameraProfileKind::PlanarHeroMirror) ==
            NativeCameraSourceProfile::MirrorPlanarAux,
        "PlanarHeroMirror maps to MirrorPlanarAux");

    requireCheck(
        doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::MainCamera) &&
        !doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::ReflectionWaterClip) &&
        !doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::ShadowDirectionalAndProjector) &&
        !doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::ReflectionProbeCapture) &&
        !doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::ImpostorCapture) &&
        !doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::MirrorPlanarAux) &&
        !doesCameraProfileOwnTemporalHistory(NativeCameraSourceProfile::DepthOfFieldAux),
        "Only MainCamera owns temporal history");

    requireCheck(
        doesCameraProfileApplyTemporalJitter(
            NativeCameraSourceProfile::MainCamera,
            NativeUpscaleMode::DlssSuperResolution) &&
        doesCameraProfileApplyTemporalJitter(
            NativeCameraSourceProfile::MainCamera,
            NativeUpscaleMode::NativeTemporalUpscale) &&
        !doesCameraProfileApplyTemporalJitter(
            NativeCameraSourceProfile::MainCamera,
            NativeUpscaleMode::NativeSpatialUpscale) &&
        !doesCameraProfileApplyTemporalJitter(
            NativeCameraSourceProfile::ShadowDirectionalAndProjector,
            NativeUpscaleMode::DlssSuperResolution),
        "Jitter applies only to MainCamera in DLSS or NativeTemporalUpscale modes");

    // 2. Halton(2, 3) subpixel jitter & projection jitter separation
    const Config cfg{{640, 360}, {1280, 720}};
    const std::uint32_t phases = recommendedHaltonPhaseCount(cfg.render, cfg.output);
    requireCheck(phases == 32u, "2x upscale recommends 32 Halton phases");

    for (Id f = 1; f <= 32; ++f)
    {
        float jx = 0.0f, jy = 0.0f;
        computeHaltonJitterRenderPixels(f, phases, jx, jy);
        requireCheck(
            jx >= -0.5f && jx <= 0.5f && jy >= -0.5f && jy <= 0.5f,
            "Halton(2,3) jitter stays within [-0.5, +0.5] render pixels");
    }

    auto unjitteredProj = makeIdentityMatrix4();
    std::array<float, 16> jitteredProj{};
    applySubpixelJitterToProjection(unjitteredProj, 0.25f, -0.25f, cfg.render, jitteredProj);
    requireCheck(
        std::fabs(jitteredProj[12] - (2.0f * 0.25f / 640.0f)) < 1e-6f &&
        std::fabs(jitteredProj[13] - (-2.0f * -0.25f / 360.0f)) < 1e-6f &&
        unjitteredProj[12] == 0.0f && unjitteredProj[13] == 0.0f,
        "applySubpixelJitterToProjection offsets clip space while leaving unjitteredProj intact");

    // 3. Analytical motion vector & 110-joint skinning (joint 109) + deformation + impostor
    std::array<float, 330> prevSkin330{};
    std::array<float, 330> currSkin330{};
    // Initialize identity for first 27 joints in 330-float helper or test full 1320-float state
    NativeEntityMotionState entityTest{};
    entityTest.initializeIdentitySkinPalettes();
    // Offset joint 109 in currSkinPaletteFloats by +0.25 in X
    entityTest.currSkinPaletteFloats[109u * 12u + 3u] = 0.25f;

    float mvX = 0.0f, mvY = 0.0f;
    computeAnalyticalRenderPixelMotionVector(
        {0.0f, 0.0f, 0.5f},
        makeIdentityMatrix4(),
        {0.25f, -0.125f, 0.5f},
        makeIdentityMatrix4(),
        cfg.render,
        Reset::None,
        mvX,
        mvY);
    requireCheck(
        std::fabs(mvX - (-0.25f * 0.5f * 640.0f)) < 1e-4f &&
        std::fabs(mvY - (-0.125f * 0.5f * 360.0f)) < 1e-4f,
        "Analytical motion vector matches unjittered prevRenderPixel - currRenderPixel");

    float cutMvX = 99.0f, cutMvY = 99.0f;
    computeAnalyticalRenderPixelMotionVector(
        {0.0f, 0.0f, 0.5f},
        makeIdentityMatrix4(),
        {0.25f, -0.125f, 0.5f},
        makeIdentityMatrix4(),
        cfg.render,
        Reset::CameraCut,
        cutMvX,
        cutMvY);
    requireCheck(cutMvX == 0.0f && cutMvY == 0.0f, "Reset::CameraCut zeroes analytical motion vector");

    // 4. NativeMainCameraTemporalHistory isolation & reset discipline
    NativeMainCameraTemporalHistory history;
    NativeTemporalCanonicalContract c1{}, cAux{}, c2{}, cCut{};
    auto view1 = makeTranslationMatrix(0.0f, 0.0f, 0.0f);
    auto view2 = makeTranslationMatrix(-0.1f, 0.0f, 0.0f);
    auto proj = makeIdentityMatrix4();

    requireCheck(
        history.beginCameraPass(
            NativeCameraSourceProfile::MainCamera,
            1, cfg, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
            view1, proj, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
            1.5f, 0.8f, 1.0f / 60.0f, Reset::None, c1) &&
        c1.valid() && c1.frame.reset == Reset::FirstFrame,
        "First MainCamera frame initializes temporal history with Reset::FirstFrame");

    const float savedJitterX = history.currentJitterX();
    const float savedExposure = history.exposureAndGlow().adaptedExposure;

    // Interleave auxiliary passes (Shadow, Probe, WaterClip, Impostor, Mirror)
    auto auxView = makeTranslationMatrix(500.0f, -300.0f, 100.0f);
    requireCheck(
        !history.beginCameraPass(
            NativeCameraSourceProfile::ShadowDirectionalAndProjector,
            99, {{1024, 1024}, {1024, 1024}},
            NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
            auxView, proj, {500.0f, -300.0f, 100.0f}, {0.0f, -1.0f, 0.0f},
            12.0f, 9.0f, 1.0f / 60.0f, Reset::CameraCut, cAux) &&
        history.auxCameraPassesIsolated() == 1u &&
        history.currentFrameNumber() == 1u &&
        history.currentJitterX() == savedJitterX &&
        history.exposureAndGlow().adaptedExposure == savedExposure,
        "Auxiliary camera pass is strictly isolated from MainCamera temporal history");

    requireCheck(
        history.beginCameraPass(
            NativeCameraSourceProfile::MainCamera,
            2, cfg, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
            view2, proj, {0.1f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
            3.5f, 2.0f, 1.0f / 60.0f, Reset::None, c2) &&
        c2.valid() && c2.frame.reset == Reset::None && c2.frame.previous == 1u &&
        history.currentSsrContract().hasHistory &&
        history.exposureAndGlow().adaptedExposure > 1.5f &&
        history.exposureAndGlow().adaptedExposure < 3.5f,
        "Second MainCamera frame retains history, enables SSR N-1 contract, and smoothly adapts exposure");

    // Teleport camera cut (> cameraCutTranslationThreshold)
    requireCheck(
        history.beginCameraPass(
            NativeCameraSourceProfile::MainCamera,
            3, cfg, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
            view2, proj, {50.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
            0.6f, 0.1f, 1.0f / 60.0f, Reset::None, cCut) &&
        cCut.frame.reset == Reset::CameraCut &&
        !history.currentSsrContract().hasHistory &&
        std::fabs(history.exposureAndGlow().adaptedExposure - 0.6f) < 1e-5f &&
        history.exposureAndGlow().glowPersistenceCarryover == 0.0f &&
        history.exposureAndGlow().glowHistoryClearedOnLastStep,
        "Large camera translation automatically triggers Reset::CameraCut, resets SSR, snaps exposure, and clears glow carryover");

    // 4b. Sky dome pure camera rotation velocity & full 4x4 inverseModelViewDelta under rotation
    {
        float skyTransMvX = 99.0f, skyTransMvY = 99.0f;
        const auto rotOnlyTrans1 = stripViewTranslation(makeTranslationMatrix(0.0f, 0.0f, 0.0f));
        const auto rotOnlyTrans2 = stripViewTranslation(makeTranslationMatrix(25.0f, -15.0f, 8.0f));
        computeSkyDomeFarPlaneMotionRenderPixels(
            {0.0f, 0.0f, -1.0f},
            rotOnlyTrans1,
            rotOnlyTrans2,
            cfg.render,
            Reset::None,
            skyTransMvX,
            skyTransMvY);
        requireCheck(
            std::fabs(skyTransMvX) < 1e-6f && std::fabs(skyTransMvY) < 1e-6f,
            "SkyDomeFarPlane produces zero velocity under pure camera translation");

        const float cosA = std::cos(0.10f);
        const float sinA = std::sin(0.10f);
        auto rotView = makeIdentityMatrix4();
        rotView[0] = cosA;
        rotView[2] = -sinA;
        rotView[8] = sinA;
        rotView[10] = cosA;
        rotView[12] = 12.0f; // Add translation too; sky dome must ignore translation!

        float skyRotMvX = 0.0f, skyRotMvY = 0.0f;
        const auto rotOnlyView = stripViewTranslation(rotView);
        computeSkyDomeFarPlaneMotionRenderPixels(
            {0.0f, 0.0f, 0.5f},
            makeIdentityMatrix4(),
            rotOnlyView,
            cfg.render,
            Reset::None,
            skyRotMvX,
            skyRotMvY);
        requireCheck(
            std::fabs(skyRotMvX - (0.0f - (0.5f * sinA)) * 0.5f * 640.0f) < 1e-4f &&
            std::fabs(skyRotMvY) < 1e-6f,
            "SkyDomeFarPlane produces exact rotation-only velocity while ignoring camera translation");

        NativeTemporalCanonicalContract cRot1{}, cRot2{};
        requireCheck(
            history.beginCameraPass(
                NativeCameraSourceProfile::MainCamera,
                4, cfg, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
                makeIdentityMatrix4(), proj, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                1.0f, 0.5f, 1.0f / 60.0f, Reset::CameraCut, cRot1) &&
            history.beginCameraPass(
                NativeCameraSourceProfile::MainCamera,
                5, cfg, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
                rotView, proj, {0.0f, 0.0f, 0.0f}, {sinA, 0.0f, -cosA},
                1.2f, 0.8f, 1.0f / 60.0f, Reset::None, cRot2) &&
            std::fabs(history.currentSsrContract().inverseModelViewDelta[0] - cosA) < 1e-5f &&
            std::fabs(history.currentSsrContract().inverseModelViewDelta[2] - sinA) < 1e-5f &&
            history.exposureAndGlow().glowPersistenceCarryover > 0.0f &&
            !history.exposureAndGlow().glowHistoryClearedOnLastStep,
            "Full 4x4 inverseModelViewDelta captures camera rotation and continuous frame preserves glow carryover");
    }

    // 5. M3/M4 NativeSceneProfilePacket -> M5 NativeTemporalMotionDrawCommand bridge (with sourceBuffers)
    NativeSceneProfilePacket profilePkt{};
    profilePkt.profileKind = NativeCameraProfileKind::MainScene;

    NativeVertexBufferContract srcBuf{};
    srcBuf.bufferId = 500;
    srcBuf.revision = 1;
    srcBuf.vertices = {
        {{-1.0f, -1.0f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
        {{+1.0f, -1.0f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
        {{+1.0f, +1.0f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
    };
    srcBuf.indices = {0, 1, 2};

    NativeSceneDrawCommand dOpaque{};
    dOpaque.drawId = 10;
    dOpaque.vertexBufferId = 500;
    dOpaque.vertexBufferRevision = 1;
    dOpaque.indexCount = 3;
    dOpaque.passStage = NativeScenePassStage::OpaqueWorld;
    dOpaque.material.family = NativeMaterialFamily::PbrOpaque;
    dOpaque.material.rigged = true;
    dOpaque.shader.skinned = true;
    dOpaque.skinJoints.resize(110, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
    dOpaque.skinJoints[109][3] = 2.5f;

    NativeSceneDrawCommand dSky{};
    dSky.drawId = 11;
    dSky.vertexBufferId = 500;
    dSky.vertexBufferRevision = 1;
    dSky.indexCount = 3;
    dSky.passStage = NativeScenePassStage::DefaultProbeAtmosphere;

    NativeSceneDrawCommand dWater{};
    dWater.drawId = 12;
    dWater.vertexBufferId = 500;
    dWater.vertexBufferRevision = 1;
    dWater.indexCount = 3;
    dWater.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
    dWater.material.family = NativeMaterialFamily::WaterSurface;

    NativeSceneDrawCommand dParticle{};
    dParticle.drawId = 13;
    dParticle.vertexBufferId = 500;
    dParticle.vertexBufferRevision = 1;
    dParticle.indexCount = 3;
    dParticle.passStage = NativeScenePassStage::WorldAlphaAfterWater;
    dParticle.material.family = NativeMaterialFamily::ParticleAlpha;
    dParticle.renderState.blendMode = NativeBlendMode::AlphaBlend;
    dParticle.renderState.depthWrite = false;

    profilePkt.basePacket.sceneDraws = {dOpaque, dSky, dWater, dParticle};
    const std::vector<NativeVertexBufferContract> srcBuffers = {srcBuf};
    std::vector<NativeTemporalMotionDrawCommand> translatedDraws;
    const auto translatedCam = translateSceneProfilePacketToTemporalMotionDraws(
        profilePkt, translatedDraws, &srcBuffers);
    requireCheck(
        translatedCam == NativeCameraSourceProfile::MainCamera &&
        translatedDraws.size() == 4u &&
        translatedDraws[0].vertexBufferId == 500u &&
        translatedDraws[0].indexCount == 3u &&
        translatedDraws[0].vertices.size() == 3u &&
        translatedDraws[0].velocityPolicy == NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming &&
        translatedDraws[0].isSkinnedRigged &&
        std::fabs(translatedDraws[0].skinPaletteFloats[109u * 12u + 3u] - 2.5f) < 1e-6f &&
        translatedDraws[1].velocityPolicy == NativeVelocityWritePolicy::SkyDomeFarPlane &&
        translatedDraws[2].velocityPolicy == NativeVelocityWritePolicy::WaterSurfaceVelocity &&
        translatedDraws[2].enableSsrReflection &&
        translatedDraws[3].velocityPolicy == NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite,
        "translateSceneProfilePacketToTemporalMotionDraws maps all M3/M4 draw stages, geometry, velocity policies, and 110 joints");

    std::cout << "[PASS] M5 CPU temporal & motion contract suite passed." << std::endl;
}

// ============================================================================
// GPU Verification Suite
// ============================================================================
struct M5GpuReportMetrics
{
    std::string adapterName;
    bool ngxDlssInitialized = false;

    // Test 1: Camera motion & Halton jitter
    float test1MaxMotionErrorPx = 0.0f;
    float test1ExpectedMotionX = 0.0f;
    float test1ActualMotionX = 0.0f;

    // Test 2: Rigid object motion vs static background + SkyDomeFarPlane
    float test2ObjectMotionX = 0.0f;
    float test2ExpectedObjectMotionX = 0.0f;
    float test2BackgroundMotionMag = 0.0f;
    float test2ObjectDepth = 0.0f;
    float test2BackgroundDepth = 0.0f;
    float test2SkyTranslationOnlyMotionMag = 0.0f;
    float test2SkyRotationOnlyMotionX = 0.0f;

    // Test 3: 110-joint skinning (joint 109) + cloth/flexi deformation + impostor
    float test3Joint109MotionX = 0.0f;
    float test3ExpectedJoint109MotionX = 0.0f;
    float test3DeformMotionX = 0.0f;
    float test3ImpostorMotionY = 0.0f;

    // Test 4: Disocclusion & ghosting benchmark
    double test4UncompensatedGhostRmse = 0.0;
    double test4NativeTemporalGhostRmse = 0.0;
    double test4DlssGhostRmse = 0.0;
    double test4UncompensatedPsnrDb = 0.0;
    double test4NativeTemporalPsnrDb = 0.0;
    double test4DlssPsnrDb = 0.0;

    // Test 5: Transparency holdout + SSR N-1 + Auto-exposure/glow
    float test5OpaqueOnlyMotionX = 0.0f;
    float test5WithTransparentMotionX = 0.0f;
    float test5WithTransparentDepth = 0.0f;
    float test5ColorDeltaFromTransparency = 0.0f;
    float test5WaterLumaNoSsr = 0.0f;
    float test5WaterLumaWithSsr = 0.0f;
    float test5AdaptedExposureMid = 0.0f;
    float test5CutSnappedExposure = 0.0f;
    float test5GpuMeanLuminance = 0.0f;
    float test5GpuGlowCarryover = 0.0f;
    float test5CutClearedGlowCarryover = 0.0f;

    // Test 6: Auxiliary camera isolation
    std::uint64_t test6AuxPassesIsolated = 0;
    float test6MotionDiffVsUninterrupted = 0.0f;
    float test6JitterDiffVsUninterrupted = 0.0f;
    std::uint32_t test6AssetCacheBufferDraws = 0;

    // Test 7: Dynamic resize + live mode switches + camera cut
    std::uint32_t test7ModesVerified = 0;
    std::uint32_t test7ResizesVerified = 0;
    float test7PostCutGhostRed = 0.0f;
    float test7PostCutBlue = 0.0f;
    bool test7NgxFallbackVerified = false;
};

void writeJsonReport(const std::string& path, const M5GpuReportMetrics& m)
{
    if (path.empty()) return;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return;

    out << std::fixed << std::setprecision(5);
    out << "{\n";
    out << "  \"milestone\": \"M5_Motion_Temporal_History_And_Full_Native_DLSS\",\n";
    out << "  \"status\": \"PASS\",\n";
    out << "  \"adapter\": \"" << m.adapterName << "\",\n";
    out << "  \"ngxDlssInitialized\": " << (m.ngxDlssInitialized ? "true" : "false") << ",\n";
    out << "  \"test1_cameraMotionAndHaltonJitter\": {\n";
    out << "    \"expectedMotionX_px\": " << m.test1ExpectedMotionX << ",\n";
    out << "    \"actualMotionX_px\": " << m.test1ActualMotionX << ",\n";
    out << "    \"maxMotionError_px\": " << m.test1MaxMotionErrorPx << "\n";
    out << "  },\n";
    out << "  \"test2_rigidObjectMotionVsBackground\": {\n";
    out << "    \"expectedObjectMotionX_px\": " << m.test2ExpectedObjectMotionX << ",\n";
    out << "    \"actualObjectMotionX_px\": " << m.test2ObjectMotionX << ",\n";
    out << "    \"backgroundMotionMagnitude_px\": " << m.test2BackgroundMotionMag << ",\n";
    out << "    \"objectDepth\": " << m.test2ObjectDepth << ",\n";
    out << "    \"backgroundDepth\": " << m.test2BackgroundDepth << ",\n";
    out << "    \"skyDomeTranslationOnlyMotionMag_px\": " << m.test2SkyTranslationOnlyMotionMag << ",\n";
    out << "    \"skyDomeRotationOnlyMotionX_px\": " << m.test2SkyRotationOnlyMotionX << "\n";
    out << "  },\n";
    out << "  \"test3_rigged110JointSkinningDeformAndImpostor\": {\n";
    out << "    \"expectedJoint109MotionX_px\": " << m.test3ExpectedJoint109MotionX << ",\n";
    out << "    \"actualJoint109MotionX_px\": " << m.test3Joint109MotionX << ",\n";
    out << "    \"clothFlexiDeformMotionX_px\": " << m.test3DeformMotionX << ",\n";
    out << "    \"impostorMotionY_px\": " << m.test3ImpostorMotionY << "\n";
    out << "  },\n";
    out << "  \"test4_disocclusionAndGhostingBenchmark\": {\n";
    out << "    \"uncompensatedTemporalGhostWakeRmse\": " << m.test4UncompensatedGhostRmse << ",\n";
    out << "    \"nativeTemporalUpscaleGhostWakeRmse\": " << m.test4NativeTemporalGhostRmse << ",\n";
    out << "    \"ngxDlssSuperResolutionGhostWakeRmse\": " << m.test4DlssGhostRmse << ",\n";
    out << "    \"uncompensatedTemporalPsnr_dB\": " << m.test4UncompensatedPsnrDb << ",\n";
    out << "    \"nativeTemporalUpscalePsnr_dB\": " << m.test4NativeTemporalPsnrDb << ",\n";
    out << "    \"ngxDlssSuperResolutionPsnr_dB\": " << m.test4DlssPsnrDb << "\n";
    out << "  },\n";
    out << "  \"test5_transparencyHoldoutSsrAndExposure\": {\n";
    out << "    \"opaqueMotionX_px\": " << m.test5OpaqueOnlyMotionX << ",\n";
    out << "    \"withTransparentOverlayMotionX_px\": " << m.test5WithTransparentMotionX << ",\n";
    out << "    \"withTransparentOverlayDepth\": " << m.test5WithTransparentDepth << ",\n";
    out << "    \"hdrColorDeltaFromTransparentOverlay\": " << m.test5ColorDeltaFromTransparency << ",\n";
    out << "    \"waterLumaWithoutSsrHistory\": " << m.test5WaterLumaNoSsr << ",\n";
    out << "    \"waterLumaWithSsrPreviousFrameReflection\": " << m.test5WaterLumaWithSsr << ",\n";
    out << "    \"adaptedExposureMidTransition\": " << m.test5AdaptedExposureMid << ",\n";
    out << "    \"cameraCutSnappedExposure\": " << m.test5CutSnappedExposure << ",\n";
    out << "    \"gpuMeanSceneLuminance\": " << m.test5GpuMeanLuminance << ",\n";
    out << "    \"gpuGlowPersistenceCarryover\": " << m.test5GpuGlowCarryover << ",\n";
    out << "    \"cameraCutClearedGpuGlowCarryover\": " << m.test5CutClearedGlowCarryover << "\n";
    out << "  },\n";
    out << "  \"test6_auxiliaryCameraIsolation\": {\n";
    out << "    \"auxiliaryPassesIsolated\": " << m.test6AuxPassesIsolated << ",\n";
    out << "    \"mainCameraMotionPerturbation_px\": " << m.test6MotionDiffVsUninterrupted << ",\n";
    out << "    \"mainCameraJitterPerturbation_px\": " << m.test6JitterDiffVsUninterrupted << ",\n";
    out << "    \"residentAssetCacheBufferDraws\": " << m.test6AssetCacheBufferDraws << "\n";
    out << "  },\n";
    out << "  \"test7_dynamicResizeModeSwitchAndCameraCut\": {\n";
    out << "    \"upscaleModesVerified\": " << m.test7ModesVerified << ",\n";
    out << "    \"dynamicResizesVerified\": " << m.test7ResizesVerified << ",\n";
    out << "    \"postCameraCutResidualRed\": " << m.test7PostCutGhostRed << ",\n";
    out << "    \"postCameraCutNewSceneBlue\": " << m.test7PostCutBlue << ",\n";
    out << "    \"ngxUnavailableFallbackVerified\": " << (m.test7NgxFallbackVerified ? "true" : "false") << "\n";
    out << "  }\n";
    out << "}\n";
}

void runGpuVerificationSuite(const std::string& reportPath)
{
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory;
    requireCheck(
        SUCCEEDED(::CreateDXGIFactory1(IID_PPV_ARGS(&factory))),
        "CreateDXGIFactory1 succeeded");

    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    std::string adapterName = "Default Hardware Adapter";
    for (UINT i = 0;
         factory->EnumAdapterByGpuPreference(
             i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND;
         ++i)
    {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
            continue;
        char narrow[256]{};
        ::WideCharToMultiByte(
            CP_UTF8, 0, desc.Description, -1,
            narrow, static_cast<int>(sizeof(narrow) - 1), nullptr, nullptr);
        adapterName = narrow;
        break;
    }
    requireCheck(adapter != nullptr, "Hardware DXGI adapter found");

    Microsoft::WRL::ComPtr<ID3D12Device> device;
    requireCheck(
        SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device))),
        "D3D12CreateDevice succeeded");

    D3D12_COMMAND_QUEUE_DESC qDesc{};
    qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    requireCheck(
        SUCCEEDED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue))),
        "CreateCommandQueue DIRECT succeeded");

    M5GpuReportMetrics metrics{};
    metrics.adapterName = adapterName;

    const Config baseConfig{{320, 180}, {640, 360}};
    NativeTemporalMotionGpuExecutor executor;
    requireCheck(
        SUCCEEDED(executor.initialize(
            device.Get(), queue.Get(), baseConfig,
            NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality)),
        "NativeTemporalMotionGpuExecutor initialized with public NGX D3D12 DLSS");
    metrics.ngxDlssInitialized = true;

    const auto idProj = makeIdentityMatrix4();

    // ========================================================================
    // GPU Test 1: Camera Motion + Halton Jitter vs Analytical Pixel Deltas
    // ========================================================================
    {
        auto staticWorldQuad = makeQuadDraw(
            101, 0.0f, 0.0f, 0.8f, 0.8f, 0.5f, {0.8f, 0.6f, 0.4f, 1.0f});

        // Frame 1 (Reset::FirstFrame, camera at x = 0.0)
        NativeTemporalMotionFrameReceipt r1{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeTranslationMatrix(0.0f, 0.0f, 0.0f),
                idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {staticWorldQuad}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::FirstFrame, r1)) &&
            r1.resetReason == Reset::FirstFrame,
            "GPU Test 1 frame 1 executed");

        std::vector<std::uint8_t> mvBytes1;
        std::uint32_t w = 0, h = 0, pitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(r1.reservationId, 2, mvBytes1, w, h, pitch)),
            "GPU Test 1 frame 1 motion readback");
        const auto mv1 = readFloat2Pixel(mvBytes1, pitch, w / 2, h / 2);
        requireCheck(
            std::fabs(mv1[0]) < 1e-5f && std::fabs(mv1[1]) < 1e-5f,
            "GPU Test 1 Reset::FirstFrame zeroes motion vectors");

        // Frame 2 (Camera shifts view by +0.125 in NDC X, with active Halton jitter)
        NativeTemporalMotionFrameReceipt r2{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeTranslationMatrix(0.125f, -0.0625f, 0.0f),
                idProj,
                {-0.125f, 0.0625f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {staticWorldQuad}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::None, r2)) &&
            r2.resetReason == Reset::None &&
            (std::fabs(r2.jitterX) > 1e-4f || std::fabs(r2.jitterY) > 1e-4f),
            "GPU Test 1 frame 2 executed with active Halton jitter");

        std::vector<std::uint8_t> mvBytes2;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 2, mvBytes2, w, h, pitch)),
            "GPU Test 1 frame 2 motion readback");
        const auto mv2 = readFloat2Pixel(mvBytes2, pitch, w / 2, h / 2);

        float expectedMvX = 0.0f, expectedMvY = 0.0f;
        computeAnalyticalRenderPixelMotionVector(
            {0.0f, 0.0f, 0.5f},
            makeTranslationMatrix(0.0f, 0.0f, 0.0f),
            {0.0f, 0.0f, 0.5f},
            makeTranslationMatrix(0.125f, -0.0625f, 0.0f),
            baseConfig.render,
            Reset::None,
            expectedMvX,
            expectedMvY);

        const float errX = std::fabs(mv2[0] - expectedMvX);
        const float errY = std::fabs(mv2[1] - expectedMvY);
        metrics.test1ExpectedMotionX = expectedMvX;
        metrics.test1ActualMotionX = mv2[0];
        metrics.test1MaxMotionErrorPx = std::max(errX, errY);

        requireCheck(
            metrics.test1MaxMotionErrorPx < 1e-3f,
            "GPU Test 1: GPU velocity matches analytical unjittered camera delta (< 1e-3 px)");
        std::cout << "[PASS] GPU Test 1 (Camera Motion + Halton Jitter): expected=("
                  << expectedMvX << ", " << expectedMvY << ") actual=("
                  << mv2[0] << ", " << mv2[1] << ") maxErr=" << metrics.test1MaxMotionErrorPx << " px\n";
    }

    // ========================================================================
    // GPU Test 2: Independent Rigid Object Motion vs Static Background + SkyDomeFarPlane
    // ========================================================================
    {
        auto bgQuad = makeQuadDraw(
            201, 0.0f, 0.0f, 0.95f, 0.95f, 0.75f, {0.2f, 0.3f, 0.5f, 1.0f});
        auto fgQuad1 = makeQuadDraw(
            202, -0.10f, 0.0f, 0.35f, 0.35f, 0.35f, {1.2f, 0.5f, 0.2f, 1.0f});
        auto fgQuad2 = makeQuadDraw(
            202, +0.10f, 0.0f, 0.35f, 0.35f, 0.35f, {1.2f, 0.5f, 0.2f, 1.0f});

        NativeTemporalMotionFrameReceipt r1{}, r2{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgQuad, fgQuad1}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::CameraCut, r1)),
            "GPU Test 2 frame 1");

        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgQuad, fgQuad2}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::None, r2)),
            "GPU Test 2 frame 2");

        std::vector<std::uint8_t> mvBytes, depthBytes;
        std::uint32_t w = 0, h = 0, mvPitch = 0, dPitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 2, mvBytes, w, h, mvPitch)) &&
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 1, depthBytes, w, h, dPitch)),
            "GPU Test 2 readback");

        const auto fgMv = readFloat2Pixel(mvBytes, mvPitch, w / 2, h / 2);
        const auto bgMv = readFloat2Pixel(mvBytes, mvPitch, w / 8, h / 8);
        const float fgDepth = readFloatPixel(depthBytes, dPitch, w / 2, h / 2);
        const float bgDepth = readFloatPixel(depthBytes, dPitch, w / 8, h / 8);

        const float expectedObjMvX = (-0.10f - 0.10f) * 0.5f * static_cast<float>(w);
        metrics.test2ExpectedObjectMotionX = expectedObjMvX;
        metrics.test2ObjectMotionX = fgMv[0];
        metrics.test2BackgroundMotionMag = std::hypot(bgMv[0], bgMv[1]);
        metrics.test2ObjectDepth = fgDepth;
        metrics.test2BackgroundDepth = bgDepth;

        // Also verify SkyDomeFarPlane on the GPU:
        // 1) Pure camera translation produces 0.0 sky velocity
        // 2) Camera rotation produces exact non-zero rotation-only sky velocity
        auto skyQuad = makeQuadDraw(
            203, 0.0f, 0.0f, 0.95f, 0.95f, 0.50f, {0.3f, 0.5f, 0.9f, 1.0f},
            NativeVelocityWritePolicy::SkyDomeFarPlane);
        NativeTemporalMotionFrameReceipt rSky1{}, rSkyTrans{}, rSkyRot{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {skyQuad}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::CameraCut, rSky1)) &&
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeTranslationMatrix(0.25f, -0.15f, 0.0f), idProj,
                {-0.25f, 0.15f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {skyQuad}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::None, rSkyTrans)),
            "GPU Test 2 SkyDomeFarPlane pure camera translation");

        std::vector<std::uint8_t> skyTransMvBytes;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rSkyTrans.reservationId, 2, skyTransMvBytes, w, h, mvPitch)),
            "GPU Test 2 SkyDomeFarPlane translation readback");
        const auto skyTransMv = readFloat2Pixel(skyTransMvBytes, mvPitch, w / 2, h / 2);

        const float cosA = std::cos(0.10f);
        const float sinA = std::sin(0.10f);
        auto rotView = makeIdentityMatrix4();
        rotView[0] = cosA;
        rotView[2] = -sinA;
        rotView[8] = sinA;
        rotView[10] = cosA;
        rotView[12] = 0.25f;
        rotView[13] = -0.15f;
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                rotView, idProj,
                {-0.25f, 0.15f, 0.0f}, {sinA, 0.0f, -cosA},
                {skyQuad}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::None, rSkyRot)),
            "GPU Test 2 SkyDomeFarPlane camera rotation + translation");

        std::vector<std::uint8_t> skyRotMvBytes;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rSkyRot.reservationId, 2, skyRotMvBytes, w, h, mvPitch)),
            "GPU Test 2 SkyDomeFarPlane rotation readback");
        const auto skyRotMv = readFloat2Pixel(skyRotMvBytes, mvPitch, w / 2, h / 2);
        const float expectedSkyRotMvX = (0.0f - (0.50f * sinA)) * 0.5f * static_cast<float>(w);
        metrics.test2SkyTranslationOnlyMotionMag = std::hypot(skyTransMv[0], skyTransMv[1]);
        metrics.test2SkyRotationOnlyMotionX = skyRotMv[0];

        requireCheck(
            std::fabs(fgMv[0] - expectedObjMvX) < 1e-3f &&
            metrics.test2BackgroundMotionMag < 1e-5f &&
            std::fabs(fgDepth - 0.35f) < 1e-4f &&
            std::fabs(bgDepth - 0.75f) < 1e-4f &&
            metrics.test2SkyTranslationOnlyMotionMag < 1e-5f &&
            std::fabs(skyRotMv[0] - expectedSkyRotMvX) < 0.25f,
            "GPU Test 2: Independent object motion, depth occlusion, and SkyDomeFarPlane rotation-only velocity verified");
        std::cout << "[PASS] GPU Test 2 (Rigid Object Motion vs Background + SkyDomeFarPlane): objMvX="
                  << fgMv[0] << " px (expected " << expectedObjMvX
                  << "), bgMv=" << metrics.test2BackgroundMotionMag
                  << ", skyTransMv=" << std::hypot(skyTransMv[0], skyTransMv[1])
                  << ", skyRotMvX=" << skyRotMv[0] << " px (expected " << expectedSkyRotMvX << ")\n";
    }

    // ========================================================================
    // GPU Test 3: 110-Joint Rigged Avatar (Joint 109) + Cloth/Flexi Deformation + Impostor
    // ========================================================================
    {
        // Left region (x in [-0.75, -0.35]): Skinned avatar weighted 100% to joint index 109!
        auto makeSkinnedDraw = [](float joint109OffsetX)
        {
            auto d = makeQuadDraw(301, -0.55f, 0.0f, 0.18f, 0.4f, 0.30f, {1.0f, 0.8f, 0.6f, 1.0f});
            d.isSkinnedRigged = true;
            for (auto& v : d.vertices)
            {
                v.weights[0] = 1.0f;
                v.weights[1] = 0.0f;
                v.weights[2] = 0.0f;
                v.weights[3] = 109.0f / 255.0f; // Joint index 109 (the 110th joint)
            }
            d.skinPaletteFloats[109u * 12u + 3u] = joint109OffsetX;
            return d;
        };

        // Center region (x in [-0.18, +0.18]): Deforming cloth/flexi quad
        auto makeDeformDraw = [](float phaseTime)
        {
            auto d = makeQuadDraw(302, 0.0f, 0.0f, 0.18f, 0.4f, 0.30f, {0.3f, 1.1f, 0.4f, 1.0f});
            d.hasVertexDeformation = true;
            d.deformParams.amplitude = 0.10f;
            d.deformParams.frequency = 1.0f;
            d.deformParams.phaseTime = phaseTime;
            d.deformParams.windDirection = {1.0f, 0.0f};
            for (auto& v : d.vertices)
                v.weights[0] = 1.0f;
            return d;
        };

        // Right region (x in [+0.35, +0.75]): Moving Impostor billboard
        auto makeImpostorDraw = [](float anchorY)
        {
            auto d = makeQuadDraw(303, 0.0f, 0.0f, 0.18f, 0.3f, 0.30f, {0.5f, 0.7f, 1.3f, 1.0f});
            d.impostorTransform.active = true;
            d.impostorTransform.anchorPosition = {0.55f, anchorY, 0.30f};
            d.impostorTransform.rightAxis = {1.0f, 0.0f, 0.0f};
            d.impostorTransform.upAxis = {0.0f, 1.0f, 0.0f};
            d.impostorTransform.halfExtents = {0.18f, 0.30f};
            return d;
        };

        NativeTemporalMotionFrameReceipt r1{}, r2{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {makeSkinnedDraw(0.0f), makeDeformDraw(0.0f), makeImpostorDraw(-0.08f)},
                1.0f, 0.2f, 1.0f / 60.0f, Reset::CameraCut, r1)),
            "GPU Test 3 frame 1");

        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {makeSkinnedDraw(+0.10f), makeDeformDraw(1.5707963f), makeImpostorDraw(+0.08f)},
                1.0f, 0.2f, 1.0f / 60.0f, Reset::None, r2)),
            "GPU Test 3 frame 2");

        std::vector<std::uint8_t> mvBytes;
        std::uint32_t w = 0, h = 0, mvPitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 2, mvBytes, w, h, mvPitch)),
            "GPU Test 3 motion readback");

        // Sample skinned avatar center (NDC x = -0.45 -> pixel x = ( -0.45 * 0.5 + 0.5 ) * w)
        const std::uint32_t skinPxX = static_cast<std::uint32_t>((-0.45f * 0.5f + 0.5f) * w);
        const std::uint32_t deformPxX = w / 2;
        const std::uint32_t impPxX = static_cast<std::uint32_t>((0.55f * 0.5f + 0.5f) * w);
        const std::uint32_t centerY = h / 2;

        const auto skinMv = readFloat2Pixel(mvBytes, mvPitch, skinPxX, centerY);
        const auto deformMv = readFloat2Pixel(mvBytes, mvPitch, deformPxX, centerY);
        const auto impMv = readFloat2Pixel(mvBytes, mvPitch, impPxX, centerY);

        const float expectedSkinMvX = (0.0f - 0.10f) * 0.5f * static_cast<float>(w);
        const float expectedImpMvY = (0.08f - (-0.08f)) * 0.5f * static_cast<float>(h);

        metrics.test3ExpectedJoint109MotionX = expectedSkinMvX;
        metrics.test3Joint109MotionX = skinMv[0];
        metrics.test3DeformMotionX = deformMv[0];
        metrics.test3ImpostorMotionY = impMv[1];

        requireCheck(
            std::fabs(skinMv[0] - expectedSkinMvX) < 1e-2f &&
            std::fabs(deformMv[0]) > 2.0f &&
            std::fabs(impMv[1] - expectedImpMvY) < 1e-2f,
            "GPU Test 3: Joint 109 skinning, cloth/flexi deformation, and impostor velocity verified");
        std::cout << "[PASS] GPU Test 3 (Joint 109 Skinning + Cloth Deform + Impostor): joint109MvX="
                  << skinMv[0] << " px (expected " << expectedSkinMvX
                  << "), deformMvX=" << deformMv[0]
                  << " px, impostorMvY=" << impMv[1] << " px (expected " << expectedImpMvY << ")\n";
    }

    // ========================================================================
    // GPU Test 4: Disocclusion & Ghosting Quantitative Benchmark
    // Compares Naive Uncompensated Temporal Blend vs NativeTemporalUpscale vs NGX DLSS
    // against a clean Ground-Truth reference frame when a bright moving occluder
    // disoccludes a dark background region.
    // ========================================================================
    {
        auto bgPattern = makeQuadDraw(
            401, 0.0f, 0.0f, 0.95f, 0.95f, 0.80f, {0.15f, 0.18f, 0.22f, 1.0f});
        bgPattern.checkerboardPattern = true;
        bgPattern.checkerScale = 12.0f;
        bgPattern.secondaryHdrColor = {0.25f, 0.28f, 0.32f, 1.0f};

        // Frame N-1: Bright orange occluder sits at X = 0.0 (covering center)
        auto occluderPrev = makeQuadDraw(
            402, 0.0f, 0.0f, 0.22f, 0.55f, 0.30f, {2.8f, 1.4f, 0.1f, 1.0f});
        // Frame N: Occluder jumps right to X = +0.55, disoccluding X in [-0.20, +0.20]!
        auto occluderCurr = makeQuadDraw(
            402, +0.55f, 0.0f, 0.22f, 0.55f, 0.30f, {2.8f, 1.4f, 0.1f, 1.0f});

        // 4A. Render clean Ground-Truth reference of Frame N (Reset::CameraCut at Frame N state)
        requireCheck(
            SUCCEEDED(executor.reconfigureModeOrSize(
                baseConfig, NativeUpscaleMode::NativeSpatialUpscale)),
            "Switch to NativeSpatialUpscale for Ground Truth reference");
        NativeTemporalMotionFrameReceipt rGt{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgPattern, occluderCurr}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::CameraCut, rGt)),
            "Render Ground Truth frame N");
        std::vector<std::uint8_t> gtBytes, prevRawBytes;
        std::uint32_t outW = 0, outH = 0, gtPitch = 0, prevPitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rGt.reservationId, 3, gtBytes, outW, outH, gtPitch)),
            "Readback Ground Truth frame N");

        // Also render Frame N-1 spatially to compute the Naive Uncompensated Temporal Blend (88% N-1 + 12% N)
        NativeTemporalMotionFrameReceipt rPrevSpatial{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgPattern, occluderPrev}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::CameraCut, rPrevSpatial)),
            "Render Frame N-1 for naive uncompensated baseline");
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(
                rPrevSpatial.reservationId, 3, prevRawBytes, outW, outH, prevPitch)),
            "Readback Frame N-1");

        // 4B. Run NativeTemporalUpscale across Frame N-1 -> Frame N
        requireCheck(
            SUCCEEDED(executor.reconfigureModeOrSize(
                baseConfig, NativeUpscaleMode::NativeTemporalUpscale)),
            "Switch to NativeTemporalUpscale");
        NativeTemporalMotionFrameReceipt rTaa1{}, rTaa2{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgPattern, occluderPrev}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::CameraCut, rTaa1)) &&
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgPattern, occluderCurr}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::None, rTaa2)),
            "Execute NativeTemporalUpscale disocclusion pair");
        std::vector<std::uint8_t> taaBytes;
        std::uint32_t taaPitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rTaa2.reservationId, 3, taaBytes, outW, outH, taaPitch)),
            "Readback NativeTemporalUpscale frame N");

        // 4C. Run Public NGX DlssSuperResolution (Quality) across Frame N-1 -> Frame N
        requireCheck(
            SUCCEEDED(executor.reconfigureModeOrSize(
                baseConfig, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality)),
            "Switch to Public NGX DlssSuperResolution");
        NativeTemporalMotionFrameReceipt rDlss1{}, rDlss2{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgPattern, occluderPrev}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::CameraCut, rDlss1)) &&
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {bgPattern, occluderCurr}, 1.0f, 0.2f, 1.0f / 60.0f,
                Reset::None, rDlss2)),
            "Execute Public NGX DLSS disocclusion pair");
        std::vector<std::uint8_t> dlssBytes;
        std::uint32_t dlssPitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rDlss2.reservationId, 3, dlssBytes, outW, outH, dlssPitch)),
            "Readback Public NGX DLSS frame N");

        // Evaluate Ghosting Wake RMSE (in the disoccluded center region x in [0.42*W, 0.58*W], y in [0.35*H, 0.65*H])
        // and whole-image PSNR against Ground Truth
        double sumSqWakeUncomp = 0.0, sumSqWakeTaa = 0.0, sumSqWakeDlss = 0.0;
        std::uint64_t wakeSamples = 0;
        double sumSqAllUncomp = 0.0, sumSqAllTaa = 0.0, sumSqAllDlss = 0.0;
        std::uint64_t allSamples = 0;

        const std::uint32_t wakeX0 = static_cast<std::uint32_t>(outW * 0.42);
        const std::uint32_t wakeX1 = static_cast<std::uint32_t>(outW * 0.58);
        const std::uint32_t wakeY0 = static_cast<std::uint32_t>(outH * 0.35);
        const std::uint32_t wakeY1 = static_cast<std::uint32_t>(outH * 0.65);

        for (std::uint32_t y = 16; y < outH - 16; ++y)
        {
            for (std::uint32_t x = 16; x < outW - 16; ++x)
            {
                const auto gt = readHalf4Pixel(gtBytes, gtPitch, x, y);
                const auto prev = readHalf4Pixel(prevRawBytes, prevPitch, x, y);
                const auto taa = readHalf4Pixel(taaBytes, taaPitch, x, y);
                const auto dlss = readHalf4Pixel(dlssBytes, dlssPitch, x, y);

                const bool inWake = (x >= wakeX0 && x <= wakeX1 && y >= wakeY0 && y <= wakeY1);
                for (int c = 0; c < 3; ++c)
                {
                    const double g = std::clamp(static_cast<double>(gt[c]), 0.0, 4.0);
                    const double u = std::clamp(0.12 * g + 0.88 * static_cast<double>(prev[c]), 0.0, 4.0);
                    const double t = std::clamp(static_cast<double>(taa[c]), 0.0, 4.0);
                    const double d = std::clamp(static_cast<double>(dlss[c]), 0.0, 4.0);

                    const double du = u - g;
                    const double dt = t - g;
                    const double dd = d - g;

                    sumSqAllUncomp += du * du;
                    sumSqAllTaa += dt * dt;
                    sumSqAllDlss += dd * dd;
                    ++allSamples;

                    if (inWake)
                    {
                        sumSqWakeUncomp += du * du;
                        sumSqWakeTaa += dt * dt;
                        sumSqWakeDlss += dd * dd;
                        ++wakeSamples;
                    }
                }
            }
        }

        auto toPsnr = [](double mse, double peak = 3.0)
        {
            if (mse <= 1e-10) return 99.0;
            return 10.0 * std::log10((peak * peak) / mse);
        };

        metrics.test4UncompensatedGhostRmse = std::sqrt(sumSqWakeUncomp / std::max<std::uint64_t>(1, wakeSamples));
        metrics.test4NativeTemporalGhostRmse = std::sqrt(sumSqWakeTaa / std::max<std::uint64_t>(1, wakeSamples));
        metrics.test4DlssGhostRmse = std::sqrt(sumSqWakeDlss / std::max<std::uint64_t>(1, wakeSamples));

        metrics.test4UncompensatedPsnrDb = toPsnr(sumSqAllUncomp / std::max<std::uint64_t>(1, allSamples));
        metrics.test4NativeTemporalPsnrDb = toPsnr(sumSqAllTaa / std::max<std::uint64_t>(1, allSamples));
        metrics.test4DlssPsnrDb = toPsnr(sumSqAllDlss / std::max<std::uint64_t>(1, allSamples));

        requireCheck(
            metrics.test4NativeTemporalGhostRmse < metrics.test4UncompensatedGhostRmse * 0.25 &&
            metrics.test4DlssGhostRmse < metrics.test4UncompensatedGhostRmse * 0.35 &&
            metrics.test4NativeTemporalPsnrDb > metrics.test4UncompensatedPsnrDb + 6.0 &&
            metrics.test4DlssPsnrDb > metrics.test4UncompensatedPsnrDb + 5.0,
            "GPU Test 4: Both NativeTemporalUpscale and NGX DLSS dramatically reduce disocclusion ghosting vs uncompensated blend");

        std::cout << "[PASS] GPU Test 4 (Disocclusion & Ghosting Benchmark):\n"
                  << "       Wake Ghost RMSE: Uncompensated=" << metrics.test4UncompensatedGhostRmse
                  << ", NativeTemporalUpscale=" << metrics.test4NativeTemporalGhostRmse
                  << ", NGX DLSS=" << metrics.test4DlssGhostRmse << "\n"
                  << "       Whole-Frame PSNR: Uncompensated=" << metrics.test4UncompensatedPsnrDb
                  << " dB, NativeTemporalUpscale=" << metrics.test4NativeTemporalPsnrDb
                  << " dB, NGX DLSS=" << metrics.test4DlssPsnrDb << " dB\n";
    }

    // ========================================================================
    // GPU Test 5: Transparency Velocity Holdout, Water SSR (N-1 Reflection),
    // and Temporal Auto-Exposure/Glow Adaptation + Cut Snap
    // ========================================================================
    {
        // Opaque moving object at depth 0.40 moving from x = -0.10 to x = +0.10
        auto opaquePrev = makeQuadDraw(
            501, -0.10f, 0.0f, 0.35f, 0.35f, 0.40f, {0.2f, 0.8f, 0.3f, 1.0f},
            NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming);
        auto opaqueCurr = makeQuadDraw(
            501, +0.10f, 0.0f, 0.35f, 0.35f, 0.40f, {0.2f, 0.8f, 0.3f, 1.0f},
            NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming);

        // Semi-transparent particle card in front (depth = 0.20) moving in the OPPOSITE direction
        auto transPrev = makeQuadDraw(
            502, +0.25f, 0.0f, 0.35f, 0.35f, 0.20f, {1.6f, 0.1f, 1.4f, 0.45f},
            NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite);
        auto transCurr = makeQuadDraw(
            502, -0.25f, 0.0f, 0.35f, 0.35f, 0.20f, {1.6f, 0.1f, 1.4f, 0.45f},
            NativeVelocityWritePolicy::TransparentHoldoutNoOverwrite);

        // Upper half: bright emissive sky/beacon at y = +0.50 (to be reflected in lower water at y = -0.50)
        auto brightBeacon = makeQuadDraw(
            503, 0.0f, +0.50f, 0.80f, 0.35f, 0.60f, {3.5f, 2.8f, 1.2f, 1.0f},
            NativeVelocityWritePolicy::OpaqueOrAlphaMaskDeforming);

        // Lower half: reflective water surface at y = -0.50
        auto waterQuad = makeQuadDraw(
            504, 0.0f, -0.50f, 0.80f, 0.35f, 0.50f, {0.05f, 0.12f, 0.20f, 1.0f},
            NativeVelocityWritePolicy::WaterSurfaceVelocity);
        waterQuad.enableSsrReflection = true;

        // Frame 1 (Reset::CameraCut): SSR has no history yet on cut frame; exposure starts at 1.0
        NativeTemporalMotionFrameReceipt r1{}, r2{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {opaquePrev, transPrev, brightBeacon, waterQuad},
                1.0f, 0.5f, 1.0f / 60.0f, Reset::CameraCut, r1)) &&
            !r1.ssrHistoryActive,
            "GPU Test 5 frame 1 (cut frame, no SSR history yet)");

        std::vector<std::uint8_t> colorBytes1;
        std::uint32_t w = 0, h = 0, cPitch1 = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(r1.reservationId, 0, colorBytes1, w, h, cPitch1)),
            "GPU Test 5 frame 1 color readback");
        const std::uint32_t waterSampleY = static_cast<std::uint32_t>(h * 0.75);
        const auto waterCol1 = readHalf4Pixel(colorBytes1, cPitch1, w / 2, waterSampleY);
        metrics.test5WaterLumaNoSsr = 0.2126f * waterCol1[0] + 0.7152f * waterCol1[1] + 0.0722f * waterCol1[2];

        // Frame 2 (Continuous frame): SSR N-1 history is now active! Target exposure steps toward 3.0
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {opaqueCurr, transCurr, brightBeacon, waterQuad},
                3.0f, 2.5f, 1.0f / 30.0f, Reset::None, r2)) &&
            r2.ssrHistoryActive,
            "GPU Test 5 frame 2 (SSR N-1 active + exposure adapting)");

        std::vector<std::uint8_t> colorBytes2, mvBytes2, depthBytes2;
        std::uint32_t cPitch2 = 0, mvPitch2 = 0, dPitch2 = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 0, colorBytes2, w, h, cPitch2)) &&
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 2, mvBytes2, w, h, mvPitch2)) &&
            SUCCEEDED(executor.readbackSlotTextureBytes(r2.reservationId, 1, depthBytes2, w, h, dPitch2)),
            "GPU Test 5 frame 2 MRT readback");

        NativeGpuExposureGlowReadback gpuExp2{};
        requireCheck(
            SUCCEEDED(executor.readbackGpuExposureAndGlowState(r2.reservationId, gpuExp2)) &&
            executor.latestSsrSceneHistory() &&
            executor.latestSsrSceneHistory()->valid() &&
            gpuExp2.meanLuminance > 0.0f &&
            gpuExp2.logAverageLuminance > 0.0f &&
            gpuExp2.glowPersistenceCarryover > 0.0f &&
            gpuExp2.resetClearedHistory == 0u,
            "GPU Test 5 frame 2 GPU luminance/exposure/glow state and SsrSceneHistory verified");

        const auto centerColor = readHalf4Pixel(colorBytes2, cPitch2, w / 2, h / 2);
        const auto centerMv = readFloat2Pixel(mvBytes2, mvPitch2, w / 2, h / 2);
        const float centerDepth = readFloatPixel(depthBytes2, dPitch2, w / 2, h / 2);
        const auto waterCol2 = readHalf4Pixel(colorBytes2, cPitch2, w / 2, waterSampleY);

        const float expectedOpaqueMvX = (-0.10f - 0.10f) * 0.5f * static_cast<float>(w);
        metrics.test5OpaqueOnlyMotionX = expectedOpaqueMvX;
        metrics.test5WithTransparentMotionX = centerMv[0];
        metrics.test5WithTransparentDepth = centerDepth;
        metrics.test5ColorDeltaFromTransparency = centerColor[0] - (0.2f * r2.adaptedExposure);
        metrics.test5WaterLumaWithSsr = 0.2126f * waterCol2[0] + 0.7152f * waterCol2[1] + 0.0722f * waterCol2[2];
        metrics.test5AdaptedExposureMid = r2.adaptedExposure;

        // Frame 3: CameraCut snaps exposure immediately to 0.55 and clears GPU glow carryover
        NativeTemporalMotionFrameReceipt r3{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {opaqueCurr}, 0.55f, 0.1f, 1.0f / 60.0f, Reset::CameraCut, r3)),
            "GPU Test 5 frame 3 camera cut exposure snap");
        metrics.test5CutSnappedExposure = r3.adaptedExposure;

        NativeGpuExposureGlowReadback gpuExp3{};
        requireCheck(
            SUCCEEDED(executor.readbackGpuExposureAndGlowState(r3.reservationId, gpuExp3)) &&
            gpuExp3.glowPersistenceCarryover == 0.0f &&
            gpuExp3.resetClearedHistory == 1u,
            "GPU Test 5 frame 3 Reset::CameraCut cleared GPU glow persistence carryover");
        metrics.test5GpuMeanLuminance = gpuExp2.meanLuminance;
        metrics.test5GpuGlowCarryover = gpuExp2.glowPersistenceCarryover;
        metrics.test5CutClearedGlowCarryover = gpuExp3.glowPersistenceCarryover;

        requireCheck(
            std::fabs(centerMv[0] - expectedOpaqueMvX) < 1e-3f &&
            std::fabs(centerDepth - 0.40f) < 1e-4f &&
            metrics.test5ColorDeltaFromTransparency > 0.15f &&
            metrics.test5WaterLumaWithSsr > metrics.test5WaterLumaNoSsr * 2.5f &&
            metrics.test5AdaptedExposureMid > 1.05f && metrics.test5AdaptedExposureMid < 2.95f &&
            std::fabs(metrics.test5CutSnappedExposure - 0.55f) < 1e-5f,
            "GPU Test 5: Transparent holdout preserved opaque velocity & depth, SSR reflected N-1 beacon, and exposure adapted & snapped");

        std::cout << "[PASS] GPU Test 5 (Transparency Holdout + SSR N-1 + Auto-Exposure):\n"
                  << "       Velocity under transparent particle: " << centerMv[0] << " px (expected opaque " << expectedOpaqueMvX << " px), depth=" << centerDepth << "\n"
                  << "       Water Luma: noSsr=" << metrics.test5WaterLumaNoSsr << " -> withSsr=" << metrics.test5WaterLumaWithSsr << "\n"
                  << "       Exposure: midAdapt=" << metrics.test5AdaptedExposureMid << " -> cutSnap=" << metrics.test5CutSnappedExposure
                  << " (gpuMeanLuma=" << gpuExp2.meanLuminance << ", gpuGlowCarryover=" << gpuExp2.glowPersistenceCarryover << ")\n";
    }

    // ========================================================================
    // GPU Test 6: Auxiliary Camera History Isolation
    // Runs MainCamera frame A -> frame B uninterrupted, then runs MainCamera frame A ->
    // 5 auxiliary passes (Shadow, Probe, WaterClip, Impostor, Mirror) -> MainCamera frame B,
    // and proves 0.0 perturbation on MainCamera motion vectors and jitter!
    // ========================================================================
    {
        auto objA = makeQuadDraw(601, -0.15f, 0.05f, 0.4f, 0.4f, 0.45f, {0.9f, 0.5f, 0.3f, 1.0f});
        auto objB = makeQuadDraw(601, +0.05f, -0.05f, 0.4f, 0.4f, 0.45f, {0.9f, 0.5f, 0.3f, 1.0f});
        auto auxWildObj = makeQuadDraw(601, +0.85f, -0.85f, 0.9f, 0.9f, 0.15f, {9.0f, 9.0f, 9.0f, 1.0f});

        // Sequence 1: Uninterrupted MainCamera A -> B
        NativeTemporalMotionFrameReceipt rUnintA{}, rUnintB{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {objA}, 1.2f, 0.4f, 1.0f / 60.0f, Reset::CameraCut, rUnintA)) &&
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeTranslationMatrix(0.05f, 0.0f, 0.0f), idProj,
                {-0.05f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {objB}, 1.2f, 0.4f, 1.0f / 60.0f, Reset::None, rUnintB)),
            "GPU Test 6 uninterrupted MainCamera pair");

        std::vector<std::uint8_t> mvUnintBytes;
        std::uint32_t w = 0, h = 0, mvPitch = 0;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rUnintB.reservationId, 2, mvUnintBytes, w, h, mvPitch)),
            "GPU Test 6 uninterrupted motion readback");
        const auto mvUnint = readFloat2Pixel(mvUnintBytes, mvPitch, w / 2, h / 2);

        // Sequence 2: MainCamera A -> 5 Auxiliary Camera Passes -> MainCamera B
        const std::uint64_t auxBefore = executor.history().auxCameraPassesIsolated();
        NativeTemporalMotionFrameReceipt rIsoA{}, rAux{}, rIsoB{};
        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeIdentityMatrix4(), idProj,
                {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {objA}, 1.2f, 0.4f, 1.0f / 60.0f, Reset::CameraCut, rIsoA)),
            "GPU Test 6 isolated MainCamera frame A");

        const NativeCameraSourceProfile auxProfiles[] = {
            NativeCameraSourceProfile::ShadowDirectionalAndProjector,
            NativeCameraSourceProfile::ReflectionProbeCapture,
            NativeCameraSourceProfile::ReflectionWaterClip,
            NativeCameraSourceProfile::ImpostorCapture,
            NativeCameraSourceProfile::MirrorPlanarAux};

        for (auto auxProf : auxProfiles)
        {
            requireCheck(
                SUCCEEDED(executor.executeCameraFrame(
                    auxProf,
                    makeTranslationMatrix(250.0f, -400.0f, 120.0f), idProj,
                    {250.0f, -400.0f, 120.0f}, {0.0f, 1.0f, 0.0f},
                    {auxWildObj}, 15.0f, 12.0f, 1.0f / 60.0f, Reset::CameraCut, rAux)) &&
                !rAux.mainCameraHistoryUpdated,
                "GPU Test 6 auxiliary pass executed without mutating MainCamera history");
        }

        requireCheck(
            SUCCEEDED(executor.executeCameraFrame(
                NativeCameraSourceProfile::MainCamera,
                makeTranslationMatrix(0.05f, 0.0f, 0.0f), idProj,
                {-0.05f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                {objB}, 1.2f, 0.4f, 1.0f / 60.0f, Reset::None, rIsoB)),
            "GPU Test 6 isolated MainCamera frame B");

        std::vector<std::uint8_t> mvIsoBytes;
        requireCheck(
            SUCCEEDED(executor.readbackSlotTextureBytes(rIsoB.reservationId, 2, mvIsoBytes, w, h, mvPitch)),
            "GPU Test 6 isolated motion readback");
        const auto mvIso = readFloat2Pixel(mvIsoBytes, mvPitch, w / 2, h / 2);

        metrics.test6AuxPassesIsolated = executor.history().auxCameraPassesIsolated() - auxBefore;
        metrics.test6MotionDiffVsUninterrupted = std::hypot(mvIso[0] - mvUnint[0], mvIso[1] - mvUnint[1]);

        float expectedJx = 0.0f, expectedJy = 0.0f;
        computeHaltonJitterRenderPixels(
            rIsoB.frameNumber,
            recommendedHaltonPhaseCount(baseConfig.render, baseConfig.output),
            expectedJx, expectedJy);
        metrics.test6JitterDiffVsUninterrupted = std::hypot(rIsoB.jitterX - expectedJx, rIsoB.jitterY - expectedJy);

        // Also verify end-to-end NativeSceneProfilePacket + NativeAssetCache resident GPU buffer execution
        {
            NativeAssetCache assetCache;
            requireCheck(
                SUCCEEDED(assetCache.create(device.Get(), {}, 1u)),
                "GPU Test 6 NativeAssetCache initialized");

            NativeVertexBufferContract residentBuf{};
            residentBuf.bufferId = 650;
            residentBuf.revision = 1;
            residentBuf.vertices = {
                {{-0.4f, -0.4f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
                {{+0.4f, -0.4f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
                {{+0.4f, +0.4f, 0.5f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
                {{-0.4f, +0.4f, 0.5f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {255, 255, 255, 255}, {1.0f, 0.0f, 0.0f, 0.0f}},
            };
            residentBuf.indices = {0, 1, 2, 0, 2, 3};

            NativeCachedBufferLease bufLease{};
            requireCheck(
                SUCCEEDED(assetCache.acquireVertexBuffer(residentBuf, 1u, bufLease)),
                "GPU Test 6 acquireVertexBuffer succeeded");

            Microsoft::WRL::ComPtr<ID3D12CommandAllocator> upAlloc;
            Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> upCmd;
            Microsoft::WRL::ComPtr<ID3D12Fence> upFence;
            requireCheck(
                SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&upAlloc))) &&
                SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, upAlloc.Get(), nullptr, IID_PPV_ARGS(&upCmd))) &&
                SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&upFence))),
                "GPU Test 6 upload command list created");
            unsigned upCount = 0;
            requireCheck(
                SUCCEEDED(assetCache.recordPendingUploads(upCmd.Get(), 1u, &upCount)) &&
                SUCCEEDED(upCmd->Close()),
                "GPU Test 6 recordPendingUploads succeeded");
            ID3D12CommandList* upLists[] = {upCmd.Get()};
            queue->ExecuteCommandLists(1, upLists);
            queue->Signal(upFence.Get(), 1u);
            HANDLE upEv = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
            upFence->SetEventOnCompletion(1u, upEv);
            ::WaitForSingleObject(upEv, 5000);
            ::CloseHandle(upEv);
            (void)assetCache.retire(1u);

            NativeSceneProfilePacket scenePkt{};
            scenePkt.profileKind = NativeCameraProfileKind::MainScene;
            scenePkt.basePacket.camera.view = makeIdentityMatrix4();
            scenePkt.basePacket.camera.projection = idProj;
            NativeSceneDrawCommand sceneDraw{};
            sceneDraw.drawId = 651;
            sceneDraw.vertexBufferId = 650;
            sceneDraw.vertexBufferRevision = 1;
            sceneDraw.indexCount = 6;
            sceneDraw.passStage = NativeScenePassStage::OpaqueWorld;
            sceneDraw.material.family = NativeMaterialFamily::PbrOpaque;
            sceneDraw.modelMatrix = makeIdentityMatrix4();
            scenePkt.basePacket.sceneDraws = {sceneDraw};

            const std::vector<NativeVertexBufferContract> srcBuffers = {residentBuf};
            NativeTemporalMotionFrameReceipt rScenePkt{};
            requireCheck(
                SUCCEEDED(executeSceneProfilePacketOnTemporalExecutor(
                    executor, scenePkt,
                    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                    1.0f, 0.2f, 1.0f / 60.0f, Reset::CameraCut, rScenePkt,
                    &assetCache, &srcBuffers)) &&
                rScenePkt.assetCacheBufferDraws == 1u,
                "GPU Test 6 executeSceneProfilePacketOnTemporalExecutor bound resident NativeAssetCache GPU vertex buffer");
            metrics.test6AssetCacheBufferDraws = rScenePkt.assetCacheBufferDraws;
        }

        requireCheck(
            metrics.test6AuxPassesIsolated == 5u &&
            metrics.test6MotionDiffVsUninterrupted < 1e-5f &&
            metrics.test6JitterDiffVsUninterrupted < 1e-6f,
            "GPU Test 6: Auxiliary camera passes caused zero perturbation to MainCamera motion or jitter");
        std::cout << "[PASS] GPU Test 6 (Auxiliary Camera History Isolation + NativeAssetCache Bridge): auxPassesIsolated="
                  << metrics.test6AuxPassesIsolated
                  << ", motionDiff=" << metrics.test6MotionDiffVsUninterrupted
                  << " px, jitterDiff=" << metrics.test6JitterDiffVsUninterrupted << " px\n";
    }

    // ========================================================================
    // GPU Test 7: Dynamic Resize, Live Upscale Mode Switching (DLSS Quality/Balanced/
    // Performance/UltraPerformance/DLAA, NativeTemporalUpscale, NativeSpatialUpscale),
    // NGX-Unavailable Seamless Fallback, and Teleport Camera Cut
    // ========================================================================
    {
        auto sceneRed = makeQuadDraw(701, 0.0f, 0.0f, 0.9f, 0.9f, 0.5f, {2.0f, 0.0f, 0.0f, 1.0f});
        auto sceneBlue = makeQuadDraw(701, 0.0f, 0.0f, 0.9f, 0.9f, 0.5f, {0.0f, 0.0f, 2.0f, 1.0f});

        struct ModeStep
        {
            Config cfg;
            NativeUpscaleMode mode;
            DlssQuality quality;
        };
        const ModeStep steps[] = {
            {{{320, 180}, {640, 360}}, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality},
            {{{320, 180}, {640, 360}}, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Performance},
            {{{320, 180}, {960, 540}}, NativeUpscaleMode::DlssSuperResolution, DlssQuality::UltraPerformance},
            {{{480, 270}, {480, 270}}, NativeUpscaleMode::DlssSuperResolution, DlssQuality::DLAA},
            {{{480, 270}, {960, 540}}, NativeUpscaleMode::NativeTemporalUpscale, DlssQuality::Quality},
            {{{480, 270}, {960, 540}}, NativeUpscaleMode::NativeSpatialUpscale, DlssQuality::Quality},
            {{{480, 270}, {960, 540}}, NativeUpscaleMode::DlssSuperResolution, DlssQuality::Balanced},
        };

        Config prevCfg = executor.config();
        for (const auto& step : steps)
        {
            const bool resized =
                (step.cfg.render.width != prevCfg.render.width) ||
                (step.cfg.output.width != prevCfg.output.width);
            requireCheck(
                SUCCEEDED(executor.reconfigureModeOrSize(step.cfg, step.mode, step.quality)),
                "GPU Test 7 reconfigureModeOrSize succeeded");
            if (resized) ++metrics.test7ResizesVerified;
            prevCfg = step.cfg;

            NativeTemporalMotionFrameReceipt rA{}, rB{};
            requireCheck(
                SUCCEEDED(executor.executeCameraFrame(
                    NativeCameraSourceProfile::MainCamera,
                    makeIdentityMatrix4(), idProj,
                    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                    {sceneRed}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::None, rA)) &&
                SUCCEEDED(executor.executeCameraFrame(
                    NativeCameraSourceProfile::MainCamera,
                    makeIdentityMatrix4(), idProj,
                    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                    {sceneRed}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::None, rB)),
                "GPU Test 7 mode execution succeeded");
            ++metrics.test7ModesVerified;
        }

        // Verify seamless fallback to NativeTemporalUpscale when NGX DLSS is unavailable (allowNgxDlss = false)
        {
            NativeTemporalMotionGpuExecutor fallbackExec;
            requireCheck(
                SUCCEEDED(fallbackExec.initialize(
                    device.Get(), queue.Get(), baseConfig,
                    NativeUpscaleMode::DlssSuperResolution, DlssQuality::Quality,
                    /*allowNgxDlss=*/false)) &&
                fallbackExec.ngxFallbackTriggered() &&
                fallbackExec.upscaleMode() == NativeUpscaleMode::NativeTemporalUpscale,
                "GPU Test 7 seamless fallback to NativeTemporalUpscale when NGX DLSS is unavailable");

            NativeTemporalMotionFrameReceipt rFb{};
            requireCheck(
                SUCCEEDED(fallbackExec.executeCameraFrame(
                    NativeCameraSourceProfile::MainCamera,
                    makeIdentityMatrix4(), idProj,
                    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                    {sceneRed}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::CameraCut, rFb)) &&
                rFb.upscaleMode == NativeUpscaleMode::NativeTemporalUpscale &&
                SUCCEEDED(fallbackExec.shutdown()),
                "GPU Test 7 fallback executor frame execution and shutdown succeeded");
            metrics.test7NgxFallbackVerified = true;
        }

        // Now test Teleport CameraCut (from bright Red scene at origin to bright Blue scene at x = +100.0)
        // under NativeTemporalUpscale and DlssSuperResolution to verify zero red ghosting on cut frame
        for (auto mode : {NativeUpscaleMode::NativeTemporalUpscale, NativeUpscaleMode::DlssSuperResolution})
        {
            const Config cutCfg{{320, 180}, {640, 360}};
            requireCheck(
                SUCCEEDED(executor.reconfigureModeOrSize(cutCfg, mode, DlssQuality::Quality)),
                "GPU Test 7 configure for teleport camera cut");

            NativeTemporalMotionFrameReceipt rRed1{}, rRed2{}, rBlueCut{};
            requireCheck(
                SUCCEEDED(executor.executeCameraFrame(
                    NativeCameraSourceProfile::MainCamera,
                    makeIdentityMatrix4(), idProj,
                    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                    {sceneRed}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::CameraCut, rRed1)) &&
                SUCCEEDED(executor.executeCameraFrame(
                    NativeCameraSourceProfile::MainCamera,
                    makeIdentityMatrix4(), idProj,
                    {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
                    {sceneRed}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::None, rRed2)) &&
                SUCCEEDED(executor.executeCameraFrame(
                    NativeCameraSourceProfile::MainCamera,
                    makeIdentityMatrix4(), idProj,
                    {100.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, // Automatic CameraCut teleport!
                    {sceneBlue}, 1.0f, 0.2f, 1.0f / 60.0f, Reset::None, rBlueCut)) &&
                rBlueCut.resetReason == Reset::CameraCut,
                "GPU Test 7 automatic teleport Reset::CameraCut triggered");

            std::vector<std::uint8_t> cutBytes;
            std::uint32_t outW = 0, outH = 0, cutPitch = 0;
            requireCheck(
                SUCCEEDED(executor.readbackSlotTextureBytes(rBlueCut.reservationId, 3, cutBytes, outW, outH, cutPitch)),
                "GPU Test 7 post-cut resolved readback");
            const auto centerPx = readHalf4Pixel(cutBytes, cutPitch, outW / 2, outH / 2);
            metrics.test7PostCutGhostRed = centerPx[0];
            metrics.test7PostCutBlue = centerPx[2];

            requireCheck(
                centerPx[0] < 0.02f && centerPx[2] > 1.5f,
                "GPU Test 7: Teleport Reset::CameraCut eliminated pre-cut red history");
        }

        std::cout << "[PASS] GPU Test 7 (Dynamic Resize, Mode Switches, NGX Fallback & Teleport Cut): modesVerified="
                  << metrics.test7ModesVerified << ", resizesVerified=" << metrics.test7ResizesVerified
                  << ", postCutRed=" << metrics.test7PostCutGhostRed
                  << ", postCutBlue=" << metrics.test7PostCutBlue << "\n";
    }

    requireCheck(SUCCEEDED(executor.shutdown()), "NativeTemporalMotionGpuExecutor clean shutdown");
    writeJsonReport(reportPath, metrics);
    std::cout << "[PASS] All M5 GPU verification suites passed on " << adapterName << "!\n";
}

} // namespace

int main(int argc, char** argv)
{
    bool cpuOnly = false;
    bool runGpu = false;
    std::string reportPath;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "--cpu-only")
            cpuOnly = true;
        else if (arg == "--gpu")
            runGpu = true;
        else if (arg == "--report" && i + 1 < argc)
            reportPath = argv[++i];
    }

    if (!cpuOnly && !runGpu)
        cpuOnly = true;

    runCpuContractSuite();
    if (runGpu)
        runGpuVerificationSuite(reportPath);

    return 0;
}
