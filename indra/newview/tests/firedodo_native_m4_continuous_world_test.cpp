// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "../firedodo_native_continuous_world.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
using Microsoft::WRL::ComPtr;
using namespace firedodo_native;

#define CHECK_BOOL(cond, msg)                                                              \
    do                                                                                     \
    {                                                                                      \
        const bool checkOk_ = static_cast<bool>(cond);                                     \
        if (!checkOk_)                                                                     \
        {                                                                                  \
            std::cerr << "[FAIL] " << __FUNCTION__ << ":" << __LINE__ << " - " << (msg)    \
                      << " (" << #cond << ")\n";                                           \
            return false;                                                                  \
        }                                                                                  \
    } while (0)

struct HardwareAdapterSession
{
    ComPtr<IDXGIFactory6> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<ID3D12Device> device;
    std::string adapterName;
    UINT vendorId = 0;
    UINT deviceId = 0;
    LUID adapterLuid{};

    bool initialize()
    {
        HRESULT hr = ::CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) return false;

        for (UINT idx = 0;; ++idx)
        {
            ComPtr<IDXGIAdapter1> cand;
            if ( factory->EnumAdapterByGpuPreference(
                     idx, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&cand)) == DXGI_ERROR_NOT_FOUND )
            {
                break;
            }
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(cand->GetDesc1(&desc))) continue;
            if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;

            ComPtr<ID3D12Device> dev;
            if (SUCCEEDED(::D3D12CreateDevice(cand.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev))))
            {
                adapter = cand;
                device = dev;
                vendorId = desc.VendorId;
                deviceId = desc.DeviceId;
                adapterLuid = desc.AdapterLuid;
                char buf[256]{};
                std::size_t converted = 0;
                ::wcstombs_s(&converted, buf, sizeof(buf), desc.Description, _TRUNCATE);
                adapterName = buf;
                return true;
            }
        }
        return false;
    }
};

SkyTextureSnapshot makeSolidOrPatternTexture(
    Id id,
    std::uint64_t revision,
    std::uint32_t width,
    std::uint32_t height,
    std::uint8_t baseR,
    std::uint8_t baseG,
    std::uint8_t baseB,
    std::uint8_t baseA = 255u,
    SkyTextureRole role = SkyTextureRole::Environment)
{
    SkyTextureSnapshot snap{};
    snap.resource = id;
    snap.revision = revision;
    snap.role = role;
    snap.format = SkyTextureFormat::LinearRGBA8;
    snap.u = SkyTextureWrap::Repeat;
    snap.v = SkyTextureWrap::Repeat;
    snap.filter = SkyTextureFilter::Linear;
    snap.lastMip = 0;

    SkyTextureMip mip{};
    mip.width = width;
    mip.height = height;
    mip.bytes.resize(static_cast<std::size_t>(width) * height * 4u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::size_t i = (static_cast<std::size_t>(y) * width + x) * 4u;
            const std::uint8_t checker = static_cast<std::uint8_t>(((x ^ y) & 3u) * 14u);
            mip.bytes[i + 0] = static_cast<std::uint8_t>(std::min<int>(255, baseR + checker));
            mip.bytes[i + 1] = static_cast<std::uint8_t>(std::min<int>(255, baseG + (checker / 2)));
            mip.bytes[i + 2] = static_cast<std::uint8_t>(std::min<int>(255, baseB + (checker / 3)));
            mip.bytes[i + 3] = baseA;
        }
    }
    snap.mips = {std::move(mip)};
    return snap;
}

NativeVertexBufferContract makeQuadMeshBuffer(
    Id bufferId,
    std::uint64_t revision,
    float halfExtent,
    float zOffset)
{
    NativeVertexBufferContract vb{};
    vb.bufferId = bufferId;
    vb.revision = revision;
    vb.vertices = {
        {{-halfExtent, -halfExtent, zOffset}, {0.f, 0.f, 1.f}, {0.f, 1.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
        {{ halfExtent, -halfExtent, zOffset}, {0.f, 0.f, 1.f}, {1.f, 1.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
        {{ halfExtent,  halfExtent, zOffset}, {0.f, 0.f, 1.f}, {1.f, 0.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
        {{-halfExtent,  halfExtent, zOffset}, {0.f, 0.f, 1.f}, {0.f, 0.f}, {255, 255, 255, 255}, {0.75f, 109.25f, 0.f, 0.f}},
    };
    vb.indices = {0, 1, 2, 0, 2, 3};
    return vb;
}

std::vector<NativeSkinJointMatrix> makeAnimated110JointPalette(float phaseRadians)
{
    std::vector<NativeSkinJointMatrix> joints(kMaxNativeSkinJoints);
    const float dx = std::sin(phaseRadians) * 0.22f;
    const float dy = std::cos(phaseRadians * 0.75f) * 0.16f;
    for (std::size_t j = 0; j < kMaxNativeSkinJoints; ++j)
    {
        const float jScale = 1.0f + 0.001f * static_cast<float>(j % 7u);
        joints[j] = {
            jScale, 0.f,    0.f,    dx * (1.0f + 0.01f * static_cast<float>(j % 5u)),
            0.f,    jScale, 0.f,    dy * (1.0f + 0.01f * static_cast<float>(j % 3u)),
            0.f,    0.f,    jScale, 0.f};
    }
    return joints;
}

NativeCameraStateContract makeOrbitingCamera(
    Id frameNum,
    Id epoch,
    NativeCameraProfileKind kind,
    float angleRad,
    std::uint32_t width,
    std::uint32_t height)
{
    NativeCameraStateContract cam{};
    cam.frame = frameNum;
    cam.epoch = epoch;
    cam.viewport = {width, height};
    cam.nearClip = 0.1f;
    cam.farClip = 100.0f;
    cam.fovYRadians =
        (kind == NativeCameraProfileKind::ReflectionProbeDefaultFace ||
         kind == NativeCameraProfileKind::ReflectionProbeLocalFace)
        ? 1.57079632679f
        : 1.04719755f;
    cam.mirrored = (kind == NativeCameraProfileKind::PlanarHeroMirror);

    const float panX = std::sin(angleRad) * 0.35f;
    const float panY = std::cos(angleRad) * 0.22f;
    cam.origin = {panX, 1.5f + panY, 0.0f};
    cam.view = {
        1.f, 0.f, 0.f, panX,
        0.f, 1.f, 0.f, panY,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    cam.projection = {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    return cam;
}

NativeSceneProfilePacket buildMainWorldProfilePacket(
    std::uint64_t frameNum,
    std::uint64_t prevFrameNum,
    Reset resetKind,
    std::uint64_t epoch,
    float cameraAngleRad,
    std::uint32_t width = 96u,
    std::uint32_t height = 64u)
{
    NativeSceneProfilePacket pkt{};
    pkt.profileKind = NativeCameraProfileKind::MainScene;
    pkt.basePacket.frame.number = frameNum;
    pkt.basePacket.frame.previous = prevFrameNum;
    pkt.basePacket.frame.reset =
        (prevFrameNum == 0u && resetKind == Reset::None) ? Reset::FirstFrame : resetKind;
    pkt.basePacket.epoch = epoch;

    pkt.basePacket.sceneTarget.targetId = 100u;
    pkt.basePacket.sceneTarget.epoch = epoch;
    pkt.basePacket.sceneTarget.extent = {width, height};
    pkt.basePacket.sceneTarget.colorTargetCount = 1u;
    pkt.basePacket.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pkt.basePacket.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
    pkt.basePacket.sceneTarget.hasDepth = true;

    pkt.basePacket.uiTarget = pkt.basePacket.sceneTarget;
    pkt.basePacket.uiTarget.targetId = 101u;
    pkt.basePacket.sceneClearColor = {0.06f, 0.08f, 0.12f, 1.0f};
    pkt.basePacket.camera = makeOrbitingCamera(
        frameNum, epoch, NativeCameraProfileKind::MainScene, cameraAngleRad, width, height);

    // Draw 1: Terrain / architecture PBR surface (4 slots)
    NativeSceneDrawCommand terrainDraw{};
    terrainDraw.drawId = 1u;
    terrainDraw.passStage = NativeScenePassStage::OpaqueWorld;
    terrainDraw.shader.program = NativeShaderProgramKind::PbrMesh;
    terrainDraw.shader.featureMask = 1u;
    terrainDraw.vertexBufferId = 500u;
    terrainDraw.vertexBufferRevision = 1u;
    terrainDraw.indexCount = 6u;
    terrainDraw.firstIndex = 0u;
    terrainDraw.modelMatrix = {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    terrainDraw.material.materialId = 300u;
    terrainDraw.material.revision = 1u;
    terrainDraw.material.family = NativeMaterialFamily::PbrOpaque;
    terrainDraw.material.slotCount = 4u;
    terrainDraw.material.baseColorFactor = {0.92f, 0.88f, 0.82f, 1.0f};
    terrainDraw.material.emissiveFactor = {0.05f, 0.07f, 0.10f};
    terrainDraw.material.metallicFactor = 0.35f;
    terrainDraw.material.roughnessFactor = 0.42f;
    terrainDraw.material.normalScale = 0.85f;
    terrainDraw.material.occlusionStrength = 0.75f;
    terrainDraw.material.environmentIntensity = 0.65f;
    for (unsigned s = 0; s < 4u; ++s)
    {
        terrainDraw.material.slots[s].assetId = 100u + s;
        terrainDraw.material.slots[s].contentRevision = 1u;
        terrainDraw.material.slots[s].role = SkyTextureRole::Environment;
        terrainDraw.material.slots[s].sampler.format = SkyTextureFormat::LinearRGBA8;
        terrainDraw.material.slots[s].sampler.wrapU = SkyTextureWrap::Repeat;
        terrainDraw.material.slots[s].sampler.wrapV = SkyTextureWrap::Repeat;
        terrainDraw.material.slots[s].sampler.filter = SkyTextureFilter::Linear;
        terrainDraw.material.slots[s].uvRow0 = {1.f, 0.f, 0.f, 0.f};
        terrainDraw.material.slots[s].uvRow1 = {0.f, 1.f, 0.f, 0.f};
    }
    terrainDraw.renderState.cullMode = NativeCullMode::None;
    terrainDraw.renderState.blendMode = NativeBlendMode::Opaque;
    terrainDraw.renderState.depthEnable = true;
    terrainDraw.renderState.depthWrite = true;
    terrainDraw.renderState.depthFunc = NativeDepthFunc::LessEqual;
    pkt.basePacket.sceneDraws.push_back(terrainDraw);

    // Draw 2: Rigged 110-joint avatar mesh
    NativeSceneDrawCommand avatarDraw = terrainDraw;
    avatarDraw.drawId = 2u;
    avatarDraw.vertexBufferId = 501u;
    avatarDraw.vertexBufferRevision = 1u;
    avatarDraw.material.materialId = 301u;
    avatarDraw.material.revision = 1u;
    avatarDraw.material.rigged = true;
    avatarDraw.isAvatarBody = true;
    avatarDraw.shader.skinned = true;
    avatarDraw.skinJoints = makeAnimated110JointPalette(cameraAngleRad);
    avatarDraw.material.baseColorFactor = {0.85f, 0.62f, 0.48f, 1.0f};
    avatarDraw.material.sssStrength = 0.45f;
    pkt.basePacket.sceneDraws.push_back(avatarDraw);

    // Draw 3: Water surface pass
    NativeSceneDrawCommand waterDraw = terrainDraw;
    waterDraw.drawId = 3u;
    waterDraw.passStage = NativeScenePassStage::WaterSurfaceAndOptics;
    waterDraw.shader.program = NativeShaderProgramKind::WaterSurface;
    waterDraw.shader.skinned = false;
    waterDraw.vertexBufferId = 502u;
    waterDraw.vertexBufferRevision = 1u;
    waterDraw.castsShadow = false;
    waterDraw.material.materialId = 302u;
    waterDraw.material.revision = 1u;
    waterDraw.material.family = NativeMaterialFamily::WaterSurface;
    waterDraw.material.rigged = false;
    waterDraw.material.slotCount = 2u;
    waterDraw.material.baseColorFactor = {0.20f, 0.52f, 0.78f, 0.72f};
    waterDraw.renderState.blendMode = NativeBlendMode::AlphaBlend;
    waterDraw.renderState.depthWrite = false;
    pkt.basePacket.sceneDraws.push_back(waterDraw);

    // 2D UI Overlay quad
    NativeUiDrawCommand uiCmd{};
    uiCmd.textureAssetId = 110u;
    uiCmd.textureRevision = 1u;
    uiCmd.uiScale = {1.0f, 1.0f, 1.0f};
    uiCmd.uiTranslation = {0.0f, 0.0f, 0.0f};
    uiCmd.renderState.cullMode = NativeCullMode::None;
    uiCmd.renderState.blendMode = NativeBlendMode::AlphaBlend;
    uiCmd.renderState.depthEnable = false;
    uiCmd.renderState.depthWrite = false;
    uiCmd.renderState.scissorEnable = true;
    uiCmd.renderState.scissorRect = {4, 4, 28, 20};
    uiCmd.vertices = {
        {{4.f,  4.f,  0.f}, {0.f, 0.f}, {240, 180, 60, 255}},
        {{28.f, 4.f,  0.f}, {1.f, 0.f}, {240, 180, 60, 255}},
        {{28.f, 20.f, 0.f}, {1.f, 1.f}, {240, 180, 60, 255}},
        {{4.f,  20.f, 0.f}, {0.f, 1.f}, {240, 180, 60, 255}},
    };
    uiCmd.indices = {0, 1, 2, 0, 2, 3};
    pkt.basePacket.uiDraws.push_back(uiCmd);

    pkt.hdriEnvironment.enabled = true;
    pkt.hdriEnvironment.hdriAssetId = 104u;
    pkt.hdriEnvironment.hdriRevision = 1u;
    pkt.hdriEnvironment.intensity = 1.15f;
    pkt.hdriEnvironment.rotationRadians = cameraAngleRad * 0.5f;

    pkt.cloudShadows.enabled = true;
    pkt.cloudShadows.cloudMaskAssetId = 105u;
    pkt.cloudShadows.cloudMaskRevision = 1u;
    pkt.cloudShadows.coverage = 0.45f;
    pkt.cloudShadows.shadowDarkening = 0.35f;
    pkt.cloudShadows.windOffset = {cameraAngleRad * 0.05f, cameraAngleRad * 0.03f};

    pkt.waterOptics.enabled = true;
    pkt.waterOptics.underwaterCamera = false;
    pkt.waterOptics.causticsEnabled = true;
    pkt.waterOptics.waterPlane = {0.f, 1.f, 0.f, 0.25f};
    pkt.waterOptics.waterFogColor = {0.08f, 0.28f, 0.42f, 1.0f};
    pkt.waterOptics.waterFogDensity = 0.22f;
    pkt.waterOptics.waterFogKs = 0.65f;
    pkt.waterOptics.fresnelScale = 0.60f;
    pkt.waterOptics.causticsIntensity = 0.40f;
    pkt.waterOptics.waveFoamIntensity = 0.25f;

    pkt.sss.enabled = true;
    pkt.sss.diffusionWidth = 0.42f;
    pkt.ssgi.enabled = true;
    pkt.ssgi.intensity = 0.38f;
    pkt.volumetrics.enabled = true;
    pkt.volumetrics.density = 0.25f;

    pkt.depthOfField.enabled = true;
    pkt.depthOfField.focalDistance = 0.45f;
    pkt.depthOfField.focalLengthMm = 50.0f;
    pkt.depthOfField.fStop = 2.8f;
    pkt.depthOfField.maxCoCRadiusPixels = 3.0f;

    pkt.shadowAttenuationFactor = 0.85f;
    pkt.probeEnvironmentBoost = 0.35f;
    return pkt;
}

NativeContinuousAuxiliaryPassRequest buildAuxiliaryPassRequest(
    NativeCameraProfileKind kind,
    NativeContinuousUpdatePriority priority,
    Id publishedAssetId,
    std::uint64_t frameNum,
    std::uint64_t prevFrameNum,
    std::uint64_t epoch,
    float angleRad,
    std::uint32_t width = 64u,
    std::uint32_t height = 64u)
{
    NativeContinuousAuxiliaryPassRequest req{};
    req.priority = priority;
    req.publishedAssetId = publishedAssetId;
    req.contentRevision = frameNum;

    auto& pkt = req.packet;
    pkt.profileKind = kind;
    pkt.basePacket.frame.number = frameNum;
    pkt.basePacket.frame.previous = prevFrameNum;
    pkt.basePacket.frame.reset = (prevFrameNum == 0u) ? Reset::FirstFrame : Reset::None;
    pkt.basePacket.epoch = epoch;

    pkt.basePacket.sceneTarget.targetId = 200u;
    pkt.basePacket.sceneTarget.epoch = epoch;
    pkt.basePacket.sceneTarget.extent = {width, height};
    pkt.basePacket.sceneTarget.colorTargetCount = 1u;
    pkt.basePacket.sceneTarget.colorFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pkt.basePacket.sceneTarget.depthFormat = DXGI_FORMAT_D32_FLOAT;
    pkt.basePacket.sceneTarget.hasDepth = true;

    pkt.basePacket.uiTarget = pkt.basePacket.sceneTarget;
    pkt.basePacket.uiTarget.targetId = 201u;
    pkt.basePacket.sceneClearColor = {0.10f, 0.14f, 0.20f, 1.0f};
    pkt.basePacket.camera = makeOrbitingCamera(frameNum, epoch, kind, angleRad, width, height);

    NativeSceneDrawCommand auxDraw{};
    auxDraw.drawId = 20u;
    if (kind == NativeCameraProfileKind::ShadowCascade ||
        kind == NativeCameraProfileKind::ProjectorShadow)
    {
        auxDraw.passStage = NativeScenePassStage::ShadowCaster;
        auxDraw.shader.program = NativeShaderProgramKind::ShadowCasterDepth;
        auxDraw.shader.emissiveTarget = false;
    }
    else
    {
        auxDraw.passStage = NativeScenePassStage::OpaqueWorld;
        auxDraw.shader.program = NativeShaderProgramKind::PbrMesh;
        auxDraw.shader.emissiveTarget = true;
    }
    auxDraw.vertexBufferId = 500u;
    auxDraw.vertexBufferRevision = 1u;
    auxDraw.indexCount = 6u;
    auxDraw.firstIndex = 0u;
    auxDraw.castsShadow = true;
    auxDraw.modelMatrix = {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    auxDraw.material.materialId = 320u;
    auxDraw.material.revision = 1u;
    auxDraw.material.family = NativeMaterialFamily::PbrOpaque;
    auxDraw.material.slotCount = 1u;
    auxDraw.material.baseColorFactor = {0.85f, 0.78f, 0.65f, 1.0f};
    auxDraw.material.slots[0].assetId = 100u;
    auxDraw.material.slots[0].contentRevision = 1u;
    auxDraw.material.slots[0].role = SkyTextureRole::Environment;
    auxDraw.material.slots[0].sampler.format = SkyTextureFormat::LinearRGBA8;
    auxDraw.material.slots[0].sampler.wrapU = SkyTextureWrap::Repeat;
    auxDraw.material.slots[0].sampler.wrapV = SkyTextureWrap::Repeat;
    auxDraw.material.slots[0].sampler.filter = SkyTextureFilter::Linear;
    auxDraw.renderState.cullMode = NativeCullMode::None;
    auxDraw.renderState.blendMode = NativeBlendMode::Opaque;
    auxDraw.renderState.depthEnable = true;
    auxDraw.renderState.depthWrite = true;
    pkt.basePacket.sceneDraws.push_back(auxDraw);

    if (kind == NativeCameraProfileKind::PlanarHeroMirror)
    {
        pkt.planarMirror.enabled = true;
        pkt.planarMirror.cameraMirrored = true;
        pkt.planarMirror.clipPlane = {0.f, 1.f, 0.f, 0.5f};
        pkt.planarMirror.reflectivity = 0.7f;
    }

    return req;
}

std::vector<SkyTextureSnapshot> buildInitialWorldTextures()
{
    return {
        makeSolidOrPatternTexture(100u, 1u, 16u, 16u, 175u, 145u, 110u, 255u, SkyTextureRole::Environment),
        makeSolidOrPatternTexture(101u, 1u, 16u, 16u, 128u, 128u, 245u, 255u, SkyTextureRole::CloudCurrent),
        makeSolidOrPatternTexture(102u, 1u, 16u, 16u, 210u, 130u, 90u,  255u, SkyTextureRole::Moon),
        makeSolidOrPatternTexture(103u, 1u, 16u, 16u, 80u,  160u, 210u, 255u, SkyTextureRole::Environment),
        makeSolidOrPatternTexture(104u, 1u, 16u, 16u, 95u,  155u, 225u, 255u, SkyTextureRole::Environment),
        makeSolidOrPatternTexture(105u, 1u, 16u, 16u, 190u, 195u, 205u, 255u, SkyTextureRole::CloudCurrent),
        makeSolidOrPatternTexture(110u, 1u, 8u,  8u,  245u, 195u, 65u,  255u, SkyTextureRole::Environment),
    };
}

std::vector<NativeVertexBufferContract> buildInitialWorldBuffers()
{
    return {
        makeQuadMeshBuffer(500u, 1u, 0.72f, 0.45f),
        makeQuadMeshBuffer(501u, 1u, 0.48f, 0.30f),
        makeQuadMeshBuffer(502u, 1u, 0.65f, 0.20f),
    };
}

std::size_t countDifferingPixels(
    const std::vector<std::uint8_t>& a,
    const std::vector<std::uint8_t>& b) noexcept
{
    if (a.size() != b.size() || a.empty()) return 0;
    std::size_t diffPixels = 0;
    for (std::size_t i = 0; i + 3 < a.size(); i += 4)
    {
        if (std::abs(static_cast<int>(a[i + 0]) - static_cast<int>(b[i + 0])) > 1 ||
            std::abs(static_cast<int>(a[i + 1]) - static_cast<int>(b[i + 1])) > 1 ||
            std::abs(static_cast<int>(a[i + 2]) - static_cast<int>(b[i + 2])) > 1)
        {
            ++diffPixels;
        }
    }
    return diffPixels;
}

// ============================================================================
// CPU Contract Suite
// ============================================================================
bool runCpuContractSuite()
{
    CHECK_BOOL(NativeContinuousWorldRenderer::kMaxInFlightFrames == 3u, "kMaxInFlightFrames == 3");
    CHECK_BOOL(
        std::strcmp(
            nativeContinuousPacingModeName(NativeContinuousPacingMode::NormalProduction),
            "NormalProduction") == 0,
        "NormalProduction name");
    CHECK_BOOL(
        std::strcmp(
            nativeContinuousPacingModeName(NativeContinuousPacingMode::DiagnosticValidationReadback),
            "DiagnosticValidationReadback") == 0,
        "DiagnosticValidationReadback name");
    CHECK_BOOL(
        std::strcmp(
            nativeContinuousUpdatePriorityName(NativeContinuousUpdatePriority::CriticalMainScene),
            "CriticalMainScene") == 0,
        "CriticalMainScene name");
    CHECK_BOOL(
        std::strcmp(
            nativeContinuousUpdatePriorityName(NativeContinuousUpdatePriority::StreamingCosmetic),
            "StreamingCosmetic") == 0,
        "StreamingCosmetic name");
    CHECK_BOOL(
        std::strcmp(
            nativeContinuousTickCheckName(NativeContinuousTickCheck::BackpressureSlotBusy),
            "BackpressureSlotBusy") == 0,
        "BackpressureSlotBusy name");
    CHECK_BOOL(
        std::strcmp(
            nativeContinuousTickCheckName(NativeContinuousTickCheck::PoisonedUncertainSubmission),
            "PoisonedUncertainSubmission") == 0,
        "PoisonedUncertainSubmission name");
    CHECK_BOOL(
        validateDirectGlCallInventory() == NativeGlIsolationCheck::Ready,
        "Zero direct GL call inventory");

    // Verify uninitialized renderer rejects ticks with PoisonedUncertainSubmission
    NativeContinuousWorldRenderer uninitRenderer;
    CHECK_BOOL(!uninitRenderer.valid(), "Uninitialized renderer is not valid");
    NativeGlAuditTracker glTracker;
    NativeContinuousTickReceipt receipt{};
    NativeContinuousTickCheck check = NativeContinuousTickCheck::Ready;
    NativeSceneProfilePacket dummyMain = buildMainWorldProfilePacket(1u, 0u, Reset::None, 1u, 0.0f);
    HRESULT hr = uninitRenderer.submitWorldTick(dummyMain, {}, glTracker, receipt, nullptr, &check);
    CHECK_BOOL(FAILED(hr), "Uninitialized submitWorldTick fails");
    CHECK_BOOL(
        check == NativeContinuousTickCheck::PoisonedUncertainSubmission,
        "Uninitialized check is PoisonedUncertainSubmission");

    return true;
}

// ============================================================================
// GPU Test 1: 36-Tick Continuous Moving-Camera & Animated-Scene Loop
// ============================================================================
struct GpuTest1Metrics
{
    std::uint64_t totalTicks = 0;
    std::uint64_t normalProductionTicks = 0;
    std::uint64_t normalTickFullFrameReadbacks = 0;
    std::uint64_t normalTickCpuBlockingDrains = 0;
    std::uint64_t slotReuseCount = 0;
    std::array<std::uint64_t, 3> perSlotSubmissions{0, 0, 0};
    std::uint64_t steadyStateRenderTargetAllocations = 0;
    std::uint64_t steadyStatePsoMisses = 0;
    std::uint64_t steadyStateShaderMisses = 0;
    std::uint64_t gpuDirectAuxiliaryPublications = 0;
    std::uint64_t gpuPublicationReusedTargets = 0;
    std::array<double, 3> checkpointSlotMeanLuma{0.0, 0.0, 0.0};
    std::array<double, 3> checkpointSlotEdgeVariance{0.0, 0.0, 0.0};
    std::array<std::uint32_t, 3> checkpointSlotUiPixels{0, 0, 0};
    std::array<std::uint32_t, 3> checkpointSlotNonBgPixels{0, 0, 0};
    std::size_t diffPixelsSlot0VsSlot1 = 0;
    std::size_t diffPixelsSlot1VsSlot2 = 0;
};

bool runGpuTest1Continuous36Ticks(ID3D12Device* device, GpuTest1Metrics& outMetrics)
{
    outMetrics = {};
    NativeContinuousWorldRenderer renderer;
    HRESULT hr = renderer.initialize(device, 1u);
    CHECK_BOOL(SUCCEEDED(hr) && renderer.valid(), "Renderer initialized for Test 1");
    CHECK_BOOL(
        renderer.pacingMode() == NativeContinuousPacingMode::NormalProduction,
        "Default pacing mode is NormalProduction");

    renderer.seedWorldAssets(buildInitialWorldTextures(), buildInitialWorldBuffers());

    NativeGlAuditTracker glTracker;
    constexpr std::uint64_t kTotalTicks = 36u;
    std::uint64_t prevGlobalFence = 0;

    for (std::uint64_t tick = 1; tick <= kTotalTicks; ++tick)
    {
        const float angle = static_cast<float>(tick) * 0.21f;

        // Enqueue continuous 110-joint rigging animation & water wave phase updates
        CHECK_BOOL(
            renderer.enqueueRiggingPaletteUpdate(
                2u, tick + 1u, makeAnimated110JointPalette(angle),
                NativeContinuousUpdatePriority::AvatarAndRigging, tick),
            "Enqueued 110-joint rigging update");

        NativeWaterOpticsContract water{};
        water.enabled = true;
        water.causticsEnabled = true;
        water.waterPlane = {0.f, 1.f, 0.f, 0.25f};
        water.waterFogColor = {
            0.08f + 0.04f * std::sin(angle),
            0.28f + 0.05f * std::cos(angle),
            0.44f,
            1.0f};
        water.waterFogDensity = 0.22f;
        water.waterFogKs = 0.65f;
        water.fresnelScale = 0.55f + 0.20f * std::sin(angle * 0.5f);
        water.causticsIntensity = 0.40f;
        water.waveFoamIntensity = 0.22f + 0.12f * std::cos(angle);

        CHECK_BOOL(
            renderer.enqueueDynamicEnvironmentUpdate(
                3u, tick + 1u, water,
                {1.f, 0.f, std::sin(angle) * 0.15f, 0.f},
                {0.f, 1.f, std::cos(angle) * 0.15f, 0.f},
                {0.20f + 0.15f * std::sin(angle), 0.52f, 0.78f, 0.75f},
                {0.04f, 0.08f, 0.12f},
                NativeContinuousUpdatePriority::CriticalMainScene, tick),
            "Enqueued dynamic water/material update");

        std::vector<NativeContinuousAuxiliaryPassRequest> auxReqs;
        auxReqs.push_back(buildAuxiliaryPassRequest(
            NativeCameraProfileKind::ShadowCascade,
            NativeContinuousUpdatePriority::ShadowAndProjector,
            300u, tick, tick - 1u, 1u, angle));
        auxReqs.push_back(buildAuxiliaryPassRequest(
            NativeCameraProfileKind::ReflectionProbeDefaultFace,
            NativeContinuousUpdatePriority::ReflectionProbe,
            301u, tick, tick - 1u, 1u, angle * 0.5f));

        NativeSceneProfilePacket mainPass = buildMainWorldProfilePacket(
            tick, tick - 1u, Reset::None, 1u, angle);

        NativeContinuousTickReceipt receipt{};
        NativeContinuousTickCheck check = NativeContinuousTickCheck::Ready;
        hr = renderer.submitWorldTick(mainPass, auxReqs, glTracker, receipt, nullptr, &check);
        CHECK_BOOL(SUCCEEDED(hr) && check == NativeContinuousTickCheck::Ready, "Tick Ready");
        CHECK_BOOL(!receipt.normalTickPerformedReadback, "No normal-tick readback");
        CHECK_BOOL(!receipt.normalTickPerformedBlockingDrain, "No normal-tick blocking drain");
        CHECK_BOOL(receipt.globalFenceValue > prevGlobalFence, "Monotonic global fence");
        prevGlobalFence = receipt.globalFenceValue;
        CHECK_BOOL(
            receipt.slotIndex == static_cast<std::uint32_t>((tick - 1u) % 3u),
            "Deterministic 3-slot round-robin assignment");
        if (tick > 3u)
        {
            CHECK_BOOL(receipt.slotWasReused, "Slot reused on tick > 3");
        }
    }

    const auto& tel = renderer.telemetry();
    const auto residency = renderer.assetCache().queryResidency();
    CHECK_BOOL(tel.acceptedTicks == kTotalTicks, "All 36 ticks accepted");
    CHECK_BOOL(tel.normalProductionTicks == kTotalTicks, "All 36 ticks in NormalProduction");
    CHECK_BOOL(tel.normalTickFullFrameReadbacks == 0u, "Zero full-frame readbacks in normal ticks");
    CHECK_BOOL(tel.normalTickCpuBlockingDrains == 0u, "Zero CPU blocking drains in normal ticks");
    CHECK_BOOL(tel.slotReuseCount == kTotalTicks - 3u, "Exact 33 slot reuses across 36 ticks");
    CHECK_BOOL(tel.perSlotSubmissions[0] == 12u, "Slot 0 submitted 12 times");
    CHECK_BOOL(tel.perSlotSubmissions[1] == 12u, "Slot 1 submitted 12 times");
    CHECK_BOOL(tel.perSlotSubmissions[2] == 12u, "Slot 2 submitted 12 times");
    CHECK_BOOL(
        tel.steadyStateRenderTargetAllocations == 0u,
        "Zero steady-state render target allocations");
    CHECK_BOOL(tel.steadyStatePsoMisses == 0u, "Zero steady-state PSO misses");
    CHECK_BOOL(tel.steadyStateShaderMisses == 0u, "Zero steady-state shader misses");
    CHECK_BOOL(tel.gpuDirectAuxiliaryPublications == kTotalTicks * 2u, "72 GPU-direct aux publications");
    CHECK_BOOL(
        residency.gpuPublicationReusedTargets >= 60u,
        "Auxiliary GPU-direct publication targets recycled in steady state without D3D12 heap churn");
    CHECK_BOOL(tel.glUnexpectedViolations == 0u, "Zero GL violations");

    // Explicit post-burst diagnostic checkpoint readback on slots 0, 1, 2 (frames 34, 35, 36)
    std::array<std::vector<std::uint8_t>, 3> slotPixels{};
    for (std::uint32_t s = 0; s < 3u; ++s)
    {
        hr = renderer.diagnosticCaptureSlotColorTarget(
            s,
            slotPixels[s],
            &outMetrics.checkpointSlotMeanLuma[s],
            &outMetrics.checkpointSlotEdgeVariance[s],
            nullptr,
            &outMetrics.checkpointSlotNonBgPixels[s],
            &outMetrics.checkpointSlotUiPixels[s]);
        CHECK_BOOL(SUCCEEDED(hr), "Diagnostic checkpoint readback succeeded");
        CHECK_BOOL(outMetrics.checkpointSlotUiPixels[s] > 50u, "Slot rendered UI overlay pixels");
        CHECK_BOOL(outMetrics.checkpointSlotNonBgPixels[s] > 200u, "Slot rendered non-bg scene pixels");
        CHECK_BOOL(outMetrics.checkpointSlotMeanLuma[s] > 5.0, "Slot mean luma > 5.0");
        CHECK_BOOL(outMetrics.checkpointSlotEdgeVariance[s] > 0.5, "Slot edge variance > 0.5");
    }

    outMetrics.diffPixelsSlot0VsSlot1 = countDifferingPixels(slotPixels[0], slotPixels[1]);
    outMetrics.diffPixelsSlot1VsSlot2 = countDifferingPixels(slotPixels[1], slotPixels[2]);
    CHECK_BOOL(outMetrics.diffPixelsSlot0VsSlot1 > 20u, "Moving camera slot 0 vs slot 1 differ");
    CHECK_BOOL(outMetrics.diffPixelsSlot1VsSlot2 > 20u, "Moving camera slot 1 vs slot 2 differ");

    outMetrics.totalTicks = tel.acceptedTicks;
    outMetrics.normalProductionTicks = tel.normalProductionTicks;
    outMetrics.normalTickFullFrameReadbacks = tel.normalTickFullFrameReadbacks;
    outMetrics.normalTickCpuBlockingDrains = tel.normalTickCpuBlockingDrains;
    outMetrics.slotReuseCount = tel.slotReuseCount;
    outMetrics.perSlotSubmissions = tel.perSlotSubmissions;
    outMetrics.steadyStateRenderTargetAllocations = tel.steadyStateRenderTargetAllocations;
    outMetrics.steadyStatePsoMisses = tel.steadyStatePsoMisses;
    outMetrics.steadyStateShaderMisses = tel.steadyStateShaderMisses;
    outMetrics.gpuDirectAuxiliaryPublications = tel.gpuDirectAuxiliaryPublications;
    outMetrics.gpuPublicationReusedTargets = residency.gpuPublicationReusedTargets;
    return true;
}

// ============================================================================
// GPU Test 2: Slow Consumer Lease Holding Slot + 3-Slot & Resource Backpressure
// ============================================================================
struct GpuTest2Metrics
{
    std::uint64_t ticksWhileSlot0HeldByConsumer = 0;
    std::uint64_t backpressureSlotBusyCount = 0;
    std::uint64_t backpressureResourceBusyCount = 0;
    std::uint64_t consumerLeasesAcquired = 0;
    std::uint64_t consumerLeasesFinished = 0;
    std::uint64_t consumerCommandListsAppended = 0;
    std::uint64_t delayedArenaLeaseExtensions = 0;
    bool outOfOrderLeaseReleaseVerified = false;
    bool atomicRollbackOnResourceBusyVerified = false;
};

bool runGpuTest2ConsumerLeaseAndBackpressure(ID3D12Device* device, GpuTest2Metrics& outMetrics)
{
    outMetrics = {};
    NativeContinuousWorldRenderer renderer;
    HRESULT hr = renderer.initialize(device, 1u);
    CHECK_BOOL(SUCCEEDED(hr) && renderer.valid(), "Renderer initialized for Test 2");
    renderer.seedWorldAssets(buildInitialWorldTextures(), buildInitialWorldBuffers());

    NativeGlAuditTracker glTracker;

    // Tick 1: Acquire slow downstream consumer lease on Slot 0
    NativeContinuousConsumerLease lease0{};
    NativeContinuousTickReceipt r1{};
    NativeContinuousTickCheck c1 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(1u, 0u, Reset::None, 1u, 0.1f),
        {}, glTracker, r1, &lease0, &c1);
    CHECK_BOOL(SUCCEEDED(hr) && c1 == NativeContinuousTickCheck::Ready, "Tick 1 Ready");
    CHECK_BOOL(lease0.active && lease0.slotIndex == 0u, "Lease 0 active on slot 0");
    CHECK_BOOL(renderer.activeConsumerLeaseCount() == 1u, "1 active consumer lease");
    CHECK_BOOL(renderer.resourceArena().stats().delayedLeaseExtensions > 0u, "Arena leases extended");

    // Ticks 2..7: Slot 0 remains held by lease0; slots 1 and 2 must cycle smoothly
    for (std::uint64_t tick = 2u; tick <= 7u; ++tick)
    {
        NativeContinuousTickReceipt r{};
        NativeContinuousTickCheck c = NativeContinuousTickCheck::Ready;
        hr = renderer.submitWorldTick(
            buildMainWorldProfilePacket(tick, tick - 1u, Reset::None, 1u, static_cast<float>(tick) * 0.15f),
            {}, glTracker, r, nullptr, &c);
        CHECK_BOOL(SUCCEEDED(hr) && c == NativeContinuousTickCheck::Ready, "Tick Ready while slot 0 leased");
        CHECK_BOOL(r.slotIndex != 0u, "Leased slot 0 is never overwritten while lease0 is active");
        ++outMetrics.ticksWhileSlot0HeldByConsumer;
    }

    // Wait for non-leased slots 1 and 2 to retire so we can deterministically lease them on Ticks 8 and 9
    CHECK_BOOL(SUCCEEDED(renderer.waitForSlotRetiredBounded(1u, 2000u)), "Slot 1 retired");
    CHECK_BOOL(SUCCEEDED(renderer.waitForSlotRetiredBounded(2u, 2000u)), "Slot 2 retired");

    NativeContinuousConsumerLease lease1{};
    NativeContinuousTickReceipt r8{};
    NativeContinuousTickCheck c8 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(8u, 7u, Reset::None, 1u, 0.8f),
        {}, glTracker, r8, &lease1, &c8);
    CHECK_BOOL(SUCCEEDED(hr) && c8 == NativeContinuousTickCheck::Ready && lease1.active, "Lease 1 acquired");

    NativeContinuousConsumerLease lease2{};
    NativeContinuousTickReceipt r9{};
    NativeContinuousTickCheck c9 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(9u, 8u, Reset::None, 1u, 0.9f),
        {}, glTracker, r9, &lease2, &c9);
    CHECK_BOOL(SUCCEEDED(hr) && c9 == NativeContinuousTickCheck::Ready && lease2.active, "Lease 2 acquired");

    CHECK_BOOL(renderer.occupiedSlotCount() == 3u, "All 3 slots occupied");
    CHECK_BOOL(renderer.activeConsumerLeaseCount() == 3u, "All 3 slots held by consumer leases");

    // Attempt Tick 10 while all 3 slots are held -> must return BackpressureSlotBusy without blocking
    NativeContinuousTickReceipt rBusy{};
    NativeContinuousTickCheck cBusy = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(10u, 9u, Reset::None, 1u, 1.0f),
        {}, glTracker, rBusy, nullptr, &cBusy);
    CHECK_BOOL(
        hr == DXGI_ERROR_WAS_STILL_DRAWING &&
            cBusy == NativeContinuousTickCheck::BackpressureSlotBusy,
        "Tick 10 returns BackpressureSlotBusy when all 3 slots are held");
    CHECK_BOOL(
        renderer.telemetry().lastAcceptedFrameNumber == 9u,
        "Rejected backpressure tick did not advance lastAcceptedFrameNumber");

    // Out-of-order consumer lease completion test:
    // Finish lease2 (acquired on Tick 9) FIRST while lease0 (Tick 1) and lease1 (Tick 8) are still active!
    // Shared world assets must retain lease0 and lease1's consumer hold fences (`>= lease1.holdFenceValue`).
    CHECK_BOOL(SUCCEEDED(renderer.finishConsumerLease(lease2)), "Finished lease2 out-of-order before lease0/lease1");
    CHECK_BOOL(!lease2.active, "lease2 marked inactive");
    CHECK_BOOL(
        renderer.assetCache().textureMaxConsumerFenceValue(100u) >= lease1.holdFenceValue,
        "Shared assets retain active consumer hold fences from lease0/lease1 after lease2 finishes out-of-order");
    CHECK_BOOL(SUCCEEDED(renderer.waitForSlotRetiredBounded(lease2.slotIndex, 2000u)), "Slot 2 retired after lease2");
    outMetrics.outOfOrderLeaseReleaseVerified = true;

    // Append a real D3D12 consumer command list to lease0 and finish lease0
    ComPtr<ID3D12CommandAllocator> consumerAlloc;
    ComPtr<ID3D12GraphicsCommandList> consumerList;
    CHECK_BOOL(
        SUCCEEDED(device->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&consumerAlloc))),
        "Created consumer command allocator");
    CHECK_BOOL(
        SUCCEEDED(device->CreateCommandList(
            0, D3D12_COMMAND_LIST_TYPE_DIRECT, consumerAlloc.Get(), nullptr,
            IID_PPV_ARGS(&consumerList))),
        "Created consumer command list");

    D3D12_RESOURCE_BARRIER consumerBarriers[2]{};
    consumerBarriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    consumerBarriers[0].Transition.pResource = lease0.colorTarget;
    consumerBarriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    consumerBarriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    consumerBarriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

    consumerBarriers[1] = consumerBarriers[0];
    consumerBarriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    consumerBarriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    consumerList->ResourceBarrier(2, consumerBarriers);
    CHECK_BOOL(SUCCEEDED(consumerList->Close()), "Closed consumer command list");

    CHECK_BOOL(
        SUCCEEDED(renderer.appendConsumerCommandList(lease0, consumerList.Get())),
        "Appended consumer command list to lease0");
    CHECK_BOOL(SUCCEEDED(renderer.finishConsumerLease(lease0)), "Finished lease0");
    CHECK_BOOL(!lease0.active, "lease0 marked inactive");

    // Now re-submit Tick 10 -> succeeds!
    NativeContinuousTickReceipt r10{};
    NativeContinuousTickCheck c10 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(10u, 9u, Reset::None, 1u, 1.0f),
        {}, glTracker, r10, nullptr, &c10);
    CHECK_BOOL(SUCCEEDED(hr) && c10 == NativeContinuousTickCheck::Ready, "Tick 10 succeeds after lease release");

    // Release remaining consumer lease1 and verify clean retirement
    CHECK_BOOL(SUCCEEDED(renderer.finishConsumerLease(lease1)), "Finished lease1");
    for (std::uint32_t s = 0; s < 3u; ++s)
    {
        CHECK_BOOL(SUCCEEDED(renderer.waitForSlotRetiredBounded(s, 2000u)), "Slot retired cleanly");
    }
    CHECK_BOOL(renderer.occupiedSlotCount() == 0u, "All 3 slots idle after retirement");

    // Sub-test 2B: BackpressureResourceBusy & Atomic Unsubmitted-Tick Rollback
    // Configure an arena with srvDescriptorCapacity = 80 (each main tick uses 37 SRV descriptors).
    // Hold 2 slots with consumer leases (74 SRVs in-flight), then submit Tick 3 with a streaming job
    // and an auxiliary pass (9 + 37 = 46 SRVs > 6 remaining SRVs).
    // Verify Tick 3 returns BackpressureResourceBusy, rolls back atomically without losing the queued
    // streaming job or auxiliary pass, leaks zero arena descriptors, and succeeds once leases finish!
    {
        NativeAssetCacheBudget assetBudget{};
        NativeResourceArenaBudget tightArenaBudget{};
        tightArenaBudget.uploadArenaBytes = 4ull * 1024ull * 1024ull;
        tightArenaBudget.cbvArenaBytes = 1ull * 1024ull * 1024ull;
        tightArenaBudget.srvDescriptorCapacity = 80u;
        tightArenaBudget.samplerDescriptorCapacity = 128u;
        NativeContinuousUpdateBudget updateBudget{};
        updateBudget.maxAuxiliaryPassesPerTick = 0u;

        NativeContinuousWorldRenderer tightRenderer;
        CHECK_BOOL(
            SUCCEEDED(tightRenderer.initialize(device, 1u, assetBudget, tightArenaBudget, updateBudget)),
            "Initialized tightRenderer for BackpressureResourceBusy test");
        tightRenderer.seedWorldAssets(buildInitialWorldTextures(), buildInitialWorldBuffers());

        NativeContinuousConsumerLease holdA{};
        NativeContinuousConsumerLease holdB{};
        NativeContinuousTickReceipt recA{};
        NativeContinuousTickReceipt recB{};
        NativeContinuousTickCheck chk = NativeContinuousTickCheck::Ready;
        CHECK_BOOL(
            SUCCEEDED(tightRenderer.submitWorldTick(
                buildMainWorldProfilePacket(1u, 0u, Reset::None, 1u, 0.1f),
                {}, glTracker, recA, &holdA, &chk)) &&
                chk == NativeContinuousTickCheck::Ready,
            "Tight arena Tick 1 Ready");
        CHECK_BOOL(
            SUCCEEDED(tightRenderer.submitWorldTick(
                buildMainWorldProfilePacket(2u, 1u, Reset::None, 1u, 0.2f),
                {buildAuxiliaryPassRequest(
                    NativeCameraProfileKind::ShadowCascade,
                    NativeContinuousUpdatePriority::ShadowAndProjector,
                    300u, 2u, 1u, 1u, 0.2f)},
                glTracker, recB, &holdB, &chk)) &&
                chk == NativeContinuousTickCheck::Ready,
            "Tight arena Tick 2 Ready with deferred aux pass");
        CHECK_BOOL(
            tightRenderer.deferredAuxiliaryPassCount() == 1u,
            "Aux pass queued in mDeferredAuxiliaryPasses before Tick 3");

        // Now allow 1 aux pass per tick and enqueue a streaming texture update for Tick 3
        updateBudget.maxAuxiliaryPassesPerTick = 1u;
        tightRenderer.setUpdateBudget(updateBudget);
        CHECK_BOOL(
            tightRenderer.enqueueStreamingTextureUpdate(
                makeSolidOrPatternTexture(100u, 2u, 16u, 16u, 220u, 110u, 90u),
                NativeContinuousUpdatePriority::CriticalMainScene, 3u),
            "Enqueued streaming job before BackpressureResourceBusy tick");

        // Tick 3 records the deferred aux pass (8 SRVs -> 62/80) and then fails in MainScene (62+27=89 > 80)
        NativeContinuousTickReceipt recBusy{};
        NativeContinuousTickCheck chkBusy = NativeContinuousTickCheck::Ready;
        HRESULT hrBusy = tightRenderer.submitWorldTick(
            buildMainWorldProfilePacket(3u, 2u, Reset::None, 1u, 0.3f),
            {},
            glTracker, recBusy, nullptr, &chkBusy);
        CHECK_BOOL(
            hrBusy == DXGI_ERROR_WAS_STILL_DRAWING &&
                chkBusy == NativeContinuousTickCheck::BackpressureResourceBusy,
            "Tick 3 returns BackpressureResourceBusy when arena descriptors are held by active leases");
        CHECK_BOOL(
            tightRenderer.telemetry().backpressureResourceBusyCount == 1u,
            "backpressureResourceBusyCount incremented");
        CHECK_BOOL(
            tightRenderer.telemetry().lastAcceptedFrameNumber == 2u,
            "Aborted tick did not advance lastAcceptedFrameNumber");
        CHECK_BOOL(
            tightRenderer.pendingStreamingJobCount() == 1u,
            "Atomic rollback preserved pending streaming job");
        CHECK_BOOL(
            tightRenderer.deferredAuxiliaryPassCount() == 1u,
            "Atomic rollback preserved deferred auxiliary pass request");

        // Finish holdA and holdB and retire slots -> all SRV descriptors must be reclaimed (0 in flight)!
        CHECK_BOOL(SUCCEEDED(tightRenderer.finishConsumerLease(holdA)), "Finished holdA");
        CHECK_BOOL(SUCCEEDED(tightRenderer.finishConsumerLease(holdB)), "Finished holdB");
        CHECK_BOOL(SUCCEEDED(tightRenderer.waitForSlotRetiredBounded(0u, 2000u)), "Slot 0 retired");
        CHECK_BOOL(SUCCEEDED(tightRenderer.waitForSlotRetiredBounded(1u, 2000u)), "Slot 1 retired");
        tightRenderer.retireCompletedSlotsNonBlocking();
        CHECK_BOOL(
            tightRenderer.resourceArena().stats().srvInFlight == 0u,
            "Zero leaked SRV descriptors after unsubmitted tick rollback and lease retirement");

        // Re-submit Tick 3 -> succeeds and executes both the preserved streaming job and auxiliary pass!
        NativeContinuousTickReceipt recRetry{};
        NativeContinuousTickCheck chkRetry = NativeContinuousTickCheck::Ready;
        CHECK_BOOL(
            SUCCEEDED(tightRenderer.submitWorldTick(
                buildMainWorldProfilePacket(3u, 2u, Reset::None, 1u, 0.3f),
                {}, glTracker, recRetry, nullptr, &chkRetry)) &&
                chkRetry == NativeContinuousTickCheck::Ready,
            "Tick 3 succeeds after arena descriptors are freed");
        CHECK_BOOL(
            recRetry.scheduledStreamingJobs == 1u && recRetry.scheduledAuxiliaryPasses == 1u,
            "Preserved streaming job and auxiliary pass executed on retry Tick 3");
        CHECK_BOOL(SUCCEEDED(tightRenderer.waitForSlotRetiredBounded(recRetry.slotIndex, 2000u)), "Retry slot retired");


        outMetrics.backpressureResourceBusyCount = tightRenderer.telemetry().backpressureResourceBusyCount;
        outMetrics.atomicRollbackOnResourceBusyVerified = true;
    }

    const auto& tel = renderer.telemetry();
    outMetrics.backpressureSlotBusyCount = tel.backpressureSlotBusyCount;
    outMetrics.consumerLeasesAcquired = tel.consumerLeasesAcquired;
    outMetrics.consumerLeasesFinished = tel.consumerLeasesFinished;
    outMetrics.consumerCommandListsAppended = tel.consumerCommandListsAppended;
    outMetrics.delayedArenaLeaseExtensions = renderer.resourceArena().stats().delayedLeaseExtensions;
    return true;
}

// ============================================================================
// GPU Test 3: Prioritized Streaming & Auxiliary Budgets + Bounded Residency
// ============================================================================
struct GpuTest3Metrics
{
    std::uint64_t enqueuedStreamingJobs = 0;
    std::uint64_t appliedStreamingJobs = 0;
    std::uint64_t budgetDeferredStreamingJobs = 0;
    std::uint64_t supersededStreamingJobsCancelled = 0;
    std::uint64_t droppedOverflowStreamingJobs = 0;
    std::uint64_t executedAuxiliaryPasses = 0;
    std::uint64_t budgetDeferredAuxiliaryPasses = 0;
    std::uint64_t assetVersionUpgrades = 0;
    std::uint64_t uniqueGpuResidentBytes = 0;
    std::uint64_t maxResidentBudgetBytes = 0;
};

bool runGpuTest3StreamingChurnAndBudgets(ID3D12Device* device, GpuTest3Metrics& outMetrics)
{
    outMetrics = {};
    NativeAssetCacheBudget assetBudget{};
    assetBudget.maxEntries = 32u;
    assetBudget.maxResidentBytes = 256ull * 1024ull;
    assetBudget.maxStagingBytes = 256ull * 1024ull;

    NativeResourceArenaBudget arenaBudget{};
    arenaBudget.uploadArenaBytes = 4ull * 1024ull * 1024ull;
    arenaBudget.cbvArenaBytes = 1ull * 1024ull * 1024ull;
    arenaBudget.srvDescriptorCapacity = 1024u;
    arenaBudget.samplerDescriptorCapacity = 256u;

    NativeContinuousUpdateBudget updateBudget{};
    updateBudget.maxTextureUploadsPerTick = 2u;
    updateBudget.maxBufferUploadsPerTick = 1u;
    updateBudget.maxUploadBytesPerTick = 32ull * 1024ull;
    updateBudget.maxAuxiliaryPassesPerTick = 1u;
    updateBudget.maxPendingUpdateQueueDepth = 6u;

    NativeContinuousWorldRenderer renderer;
    HRESULT hr = renderer.initialize(device, 1u, assetBudget, arenaBudget, updateBudget);
    CHECK_BOOL(SUCCEEDED(hr) && renderer.valid(), "Renderer initialized for Test 3");
    renderer.seedWorldAssets(buildInitialWorldTextures(), buildInitialWorldBuffers());

    // 1. Enqueue superseded texture revisions (rev 2 then rev 3 for texture 100) -> rev 2 cancelled
    CHECK_BOOL(
        renderer.enqueueStreamingTextureUpdate(
            makeSolidOrPatternTexture(100u, 2u, 16u, 16u, 200u, 100u, 80u),
            NativeContinuousUpdatePriority::CriticalMainScene, 1u),
        "Enqueued tex 100 rev 2");
    CHECK_BOOL(
        renderer.enqueueStreamingTextureUpdate(
            makeSolidOrPatternTexture(100u, 3u, 16u, 16u, 240u, 120u, 90u),
            NativeContinuousUpdatePriority::CriticalMainScene, 1u),
        "Enqueued tex 100 rev 3 superseding rev 2");
    CHECK_BOOL(
        renderer.telemetry().supersededStreamingJobsCancelled >= 1u,
        "Superseded revision cancelled immediately");

    // 2. Enqueue lower-priority cosmetic updates + higher-priority rigging/buffer/probe updates
    // exceeding maxPendingUpdateQueueDepth (6) to verify lowest-priority eviction and priority ordering
    for (std::uint32_t i = 0; i < 5u; ++i)
    {
        renderer.enqueueStreamingTextureUpdate(
            makeSolidOrPatternTexture(400u + i, 2u, 16u, 16u, static_cast<std::uint8_t>(90u + i * 20u), 110u, 150u),
            NativeContinuousUpdatePriority::StreamingCosmetic, 1u);
    }
    CHECK_BOOL(
        renderer.enqueueRiggingPaletteUpdate(
            2u, 2u, makeAnimated110JointPalette(0.6f),
            NativeContinuousUpdatePriority::AvatarAndRigging, 1u),
        "High-priority AvatarAndRigging job evicts StreamingCosmetic when queue full");
    CHECK_BOOL(
        renderer.enqueueStreamingBufferUpdate(
            makeQuadMeshBuffer(500u, 2u, 1.40f, 0.08f),
            NativeContinuousUpdatePriority::CriticalMainScene, 1u),
        "High-priority CriticalMainScene buffer update enqueued");
    CHECK_BOOL(
        renderer.enqueueStreamingTextureUpdate(
            makeSolidOrPatternTexture(101u, 2u, 16u, 16u, 140u, 140u, 250u, 255u, SkyTextureRole::CloudCurrent),
            NativeContinuousUpdatePriority::ShadowAndProjector, 1u),
        "Medium-priority ShadowAndProjector texture update enqueued");

    CHECK_BOOL(
        renderer.pendingStreamingJobCount() <= updateBudget.maxPendingUpdateQueueDepth,
        "Pending streaming queue depth strictly bounded");
    CHECK_BOOL(
        renderer.telemetry().droppedOverflowStreamingJobs > 0u,
        "Overflow dropped lowest-priority cosmetic jobs");

    // 3. Submit Tick 1 with 3 auxiliary pass requests (ImpostorAtlas, ReflectionProbeLocalFace, ShadowCascade)
    // while maxAuxiliaryPassesPerTick == 1 -> ShadowCascade must execute first and others defer!
    std::vector<NativeContinuousAuxiliaryPassRequest> auxBurst;
    auxBurst.push_back(buildAuxiliaryPassRequest(
        NativeCameraProfileKind::ImpostorAtlas,
        NativeContinuousUpdatePriority::ImpostorAtlas,
        304u, 1u, 0u, 1u, 0.2f));
    auxBurst.push_back(buildAuxiliaryPassRequest(
        NativeCameraProfileKind::ReflectionProbeLocalFace,
        NativeContinuousUpdatePriority::ReflectionProbe,
        303u, 1u, 0u, 1u, 0.2f));
    auxBurst.push_back(buildAuxiliaryPassRequest(
        NativeCameraProfileKind::ShadowCascade,
        NativeContinuousUpdatePriority::ShadowAndProjector,
        300u, 1u, 0u, 1u, 0.2f));

    NativeGlAuditTracker glTracker;
    NativeContinuousTickReceipt r1{};
    NativeContinuousTickCheck c1 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(1u, 0u, Reset::None, 1u, 0.2f),
        auxBurst, glTracker, r1, nullptr, &c1);
    CHECK_BOOL(SUCCEEDED(hr) && c1 == NativeContinuousTickCheck::Ready, "Tick 1 Ready under tight budget");
    CHECK_BOOL(r1.scheduledAuxiliaryPasses == 1u, "Exactly 1 aux pass executed on Tick 1");
    CHECK_BOOL(r1.deferredAuxiliaryPasses == 2u, "2 lower-priority aux passes deferred on Tick 1");
    CHECK_BOOL(
        r1.executedAuxiliaryProfiles[0] == NativeCameraProfileKind::ShadowCascade,
        "Highest-priority ShadowCascade executed first");
    CHECK_BOOL(!r1.appliedJobPriorities.empty(), "Streaming jobs scheduled on Tick 1");
    CHECK_BOOL(
        r1.appliedJobPriorities.front() == NativeContinuousUpdatePriority::CriticalMainScene,
        "CriticalMainScene update applied first");
    for (std::size_t i = 1; i < r1.appliedJobPriorities.size(); ++i)
    {
        CHECK_BOOL(
            static_cast<unsigned>(r1.appliedJobPriorities[i - 1]) <=
                static_cast<unsigned>(r1.appliedJobPriorities[i]),
            "Applied streaming jobs strictly ordered by priority");
    }

    // 4. Run Ticks 2..8 to drain deferred streaming & auxiliary updates and churn asset versions
    for (std::uint64_t tick = 2u; tick <= 8u; ++tick)
    {
        renderer.enqueueStreamingTextureUpdate(
            makeSolidOrPatternTexture(102u, tick, 16u, 16u, static_cast<std::uint8_t>(100u + tick * 12u), 150u, 90u),
            NativeContinuousUpdatePriority::ReflectionProbe, tick);
        NativeContinuousTickReceipt r{};
        NativeContinuousTickCheck c = NativeContinuousTickCheck::Ready;
        hr = renderer.submitWorldTick(
            buildMainWorldProfilePacket(tick, tick - 1u, Reset::None, 1u, static_cast<float>(tick) * 0.2f),
            {}, glTracker, r, nullptr, &c);
        CHECK_BOOL(SUCCEEDED(hr) && c == NativeContinuousTickCheck::Ready, "Churn tick Ready");
    }

    for (std::uint32_t s = 0; s < 3u; ++s)
    {
        CHECK_BOOL(SUCCEEDED(renderer.waitForSlotRetiredBounded(s, 2000u)), "Slot retired after churn");
    }

    const auto residency = renderer.assetCache().queryResidency();
    const auto& tel = renderer.telemetry();
    CHECK_BOOL(residency.versionUpgrades > 0u, "Version upgrades recorded in asset cache");
    CHECK_BOOL(
        residency.uniqueGpuResidentBytes <= assetBudget.maxResidentBytes,
        "GPU residency strictly within maxResidentBytes budget");
    CHECK_BOOL(tel.executedAuxiliaryPasses >= 3u, "All 3 prioritized aux passes eventually executed");
    CHECK_BOOL(tel.budgetDeferredStreamingJobs >= 1u, "Budget deferral of streaming jobs verified");
    CHECK_BOOL(tel.budgetDeferredAuxiliaryPasses >= 2u, "Budget deferral of aux passes verified");

    outMetrics.enqueuedStreamingJobs = tel.enqueuedStreamingJobs;
    outMetrics.appliedStreamingJobs = tel.appliedStreamingJobs;
    outMetrics.budgetDeferredStreamingJobs = tel.budgetDeferredStreamingJobs;
    outMetrics.supersededStreamingJobsCancelled = tel.supersededStreamingJobsCancelled;
    outMetrics.droppedOverflowStreamingJobs = tel.droppedOverflowStreamingJobs;
    outMetrics.executedAuxiliaryPasses = tel.executedAuxiliaryPasses;
    outMetrics.budgetDeferredAuxiliaryPasses = tel.budgetDeferredAuxiliaryPasses;
    outMetrics.assetVersionUpgrades = residency.versionUpgrades;
    outMetrics.uniqueGpuResidentBytes = residency.uniqueGpuResidentBytes;
    outMetrics.maxResidentBudgetBytes = assetBudget.maxResidentBytes;
    return true;
}

// ============================================================================
// GPU Test 4: Pause/Background, Profile Switch, Invalid/Incomplete & Poison Safety
// ============================================================================
struct GpuTest4Metrics
{
    std::uint64_t pausedOrBackgroundSkippedTicks = 0;
    std::uint64_t profileSwitchesCount = 0;
    std::uint64_t rejectedInvalidFrameIdentityCount = 0;
    std::uint64_t rejectedIncompleteFrameCount = 0;
    std::uint64_t rejectedPoisonedTickCount = 0;
    std::uint64_t poisonedStateTransitions = 0;
    std::uint32_t retainedSlotsDuringPoison = 0;
    bool diagnosticPacingModeVerified = false;
    bool recoveredOnNewDeviceEpoch = false;
};

bool runGpuTest4LifecycleAndPoisonSafety(ID3D12Device* device, GpuTest4Metrics& outMetrics)
{
    outMetrics = {};
    NativeContinuousWorldRenderer renderer;
    HRESULT hr = renderer.initialize(device, 1u);
    CHECK_BOOL(SUCCEEDED(hr) && renderer.valid(), "Renderer initialized for Test 4");
    renderer.seedWorldAssets(buildInitialWorldTextures(), buildInitialWorldBuffers());

    NativeGlAuditTracker glTracker;

    // 1. Submit initial foreground Tick 1
    NativeContinuousTickReceipt r1{};
    NativeContinuousTickCheck c1 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(1u, 0u, Reset::None, 1u, 0.1f),
        {}, glTracker, r1, nullptr, &c1);
    CHECK_BOOL(SUCCEEDED(hr) && c1 == NativeContinuousTickCheck::Ready, "Tick 1 Ready");

    // 2. Enqueue cosmetic streaming job, then transition to Paused -> cosmetic job cancelled,
    // and tick submission while Paused returns PausedOrBackgroundSkipped
    renderer.enqueueStreamingTextureUpdate(
        makeSolidOrPatternTexture(499u, 2u, 8u, 8u, 100u, 100u, 100u),
        NativeContinuousUpdatePriority::StreamingCosmetic, 1u);
    renderer.setActivityState(NativeContinuousActivityState::Paused);
    CHECK_BOOL(renderer.pendingStreamingJobCount() == 0u, "Cosmetic job cancelled on Pause");

    NativeContinuousTickReceipt rPaused{};
    NativeContinuousTickCheck cPaused = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(2u, 1u, Reset::None, 1u, 0.2f),
        {}, glTracker, rPaused, nullptr, &cPaused);
    CHECK_BOOL(
        cPaused == NativeContinuousTickCheck::PausedOrBackgroundSkipped,
        "Paused tick returns PausedOrBackgroundSkipped");

    // 3. Transition to BackgroundThrottled (modulo 2): odd frame 3 skipped, even frame 2 accepted
    renderer.setActivityState(NativeContinuousActivityState::BackgroundThrottled);
    NativeContinuousTickReceipt rBgSkip{};
    NativeContinuousTickCheck cBgSkip = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(3u, 1u, Reset::None, 1u, 0.3f),
        {}, glTracker, rBgSkip, nullptr, &cBgSkip);
    CHECK_BOOL(
        cBgSkip == NativeContinuousTickCheck::PausedOrBackgroundSkipped,
        "Odd frame skipped in BackgroundThrottled mode");

    NativeContinuousTickReceipt rBgRun{};
    NativeContinuousTickCheck cBgRun = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(2u, 1u, Reset::None, 1u, 0.2f),
        {buildAuxiliaryPassRequest(
            NativeCameraProfileKind::ImpostorAtlas,
            NativeContinuousUpdatePriority::ImpostorAtlas,
            304u, 2u, 1u, 1u, 0.2f)},
        glTracker, rBgRun, nullptr, &cBgRun);
    CHECK_BOOL(
        SUCCEEDED(hr) && cBgRun == NativeContinuousTickCheck::Ready,
        "Even frame 2 executes in BackgroundThrottled mode");
    CHECK_BOOL(
        rBgRun.scheduledAuxiliaryPasses == 0u && rBgRun.deferredAuxiliaryPasses == 1u,
        "ImpostorAtlas throttled in BackgroundThrottled mode");

    // 4. Return to ActiveForeground & switch camera profiles
    renderer.setActivityState(NativeContinuousActivityState::ActiveForeground);
    renderer.switchActiveCameraProfile(NativeCameraProfileKind::PlanarHeroMirror);
    renderer.switchActiveCameraProfile(NativeCameraProfileKind::MainScene);
    CHECK_BOOL(renderer.telemetry().profileSwitchesCount == 2u, "Profile switches tracked");

    // 5. Reject invalid frame identity (regressing frame number & mismatched previous frame)
    NativeContinuousTickReceipt rBadId{};
    NativeContinuousTickCheck cBadId = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(2u, 1u, Reset::None, 1u, 0.3f),
        {}, glTracker, rBadId, nullptr, &cBadId);
    CHECK_BOOL(
        FAILED(hr) && cBadId == NativeContinuousTickCheck::InvalidFrameIdentity,
        "Duplicate/regressing frame number rejected");

    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(5u, 4u, Reset::None, 1u, 0.3f),
        {}, glTracker, rBadId, nullptr, &cBadId);
    CHECK_BOOL(
        FAILED(hr) && cBadId == NativeContinuousTickCheck::InvalidFrameIdentity,
        "Mismatched frame.previous with Reset::None rejected");

    // Accept discontinuity frame when Reset::Discontinuity is explicitly specified
    NativeContinuousTickReceipt rReset{};
    NativeContinuousTickCheck cReset = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(5u, 0u, Reset::Discontinuity, 1u, 0.5f),
        {}, glTracker, rReset, nullptr, &cReset);
    CHECK_BOOL(
        SUCCEEDED(hr) && cReset == NativeContinuousTickCheck::Ready,
        "Discontinuity frame with Reset::Discontinuity accepted");

    // 6. Reject incomplete / partially recorded frame packet (empty sceneDraws)
    NativeSceneProfilePacket incompletePkt =
        buildMainWorldProfilePacket(6u, 5u, Reset::None, 1u, 0.6f);
    incompletePkt.basePacket.sceneDraws.clear();
    NativeContinuousTickReceipt rIncomp{};
    NativeContinuousTickCheck cIncomp = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(incompletePkt, {}, glTracker, rIncomp, nullptr, &cIncomp);
    CHECK_BOOL(
        FAILED(hr) && cIncomp == NativeContinuousTickCheck::IncompleteFrameRejected,
        "Empty sceneDraws frame rejected as IncompleteFrameRejected");

    // 7. Verify DiagnosticValidationReadback pacing mode on Frame 6, then switch back to NormalProduction
    renderer.setPacingMode(NativeContinuousPacingMode::DiagnosticValidationReadback);
    NativeContinuousConsumerLease heldLease{};
    NativeContinuousTickReceipt r6{};
    NativeContinuousTickCheck c6 = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(6u, 5u, Reset::None, 1u, 0.6f),
        {}, glTracker, r6, &heldLease, &c6);
    CHECK_BOOL(SUCCEEDED(hr) && c6 == NativeContinuousTickCheck::Ready && heldLease.active, "Frame 6 held");
    CHECK_BOOL(
        r6.normalTickPerformedReadback &&
            r6.normalTickPerformedBlockingDrain &&
            r6.mainSceneReceipt.meanLuma > 5.0,
        "DiagnosticValidationReadback mode performs explicit validation readback");
    renderer.setPacingMode(NativeContinuousPacingMode::NormalProduction);
    outMetrics.diagnosticPacingModeVerified = true;
    CHECK_BOOL(renderer.occupiedSlotCount() >= 1u, "At least 1 slot in-flight before poison");


    // Trigger poison via device epoch mismatch (simulating uncertain submission / device removal)
    NativeContinuousTickReceipt rPoison{};
    NativeContinuousTickCheck cPoison = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(7u, 6u, Reset::None, 99u, 0.7f),
        {}, glTracker, rPoison, nullptr, &cPoison);
    CHECK_BOOL(
        hr == DXGI_ERROR_DEVICE_REMOVED &&
            cPoison == NativeContinuousTickCheck::PoisonedUncertainSubmission,
        "Mismatched epoch transitions renderer to PoisonedUncertainSubmission");
    CHECK_BOOL(renderer.poisoned(), "Renderer is poisoned");
    CHECK_BOOL(renderer.assetCache().poisoned(), "AssetCache is poisoned");
    CHECK_BOOL(renderer.resourceArena().poisoned(), "ResourceArena is poisoned");

    // Verify in-flight slots and resources are strictly retained and never freed while poisoned
    renderer.retireCompletedSlotsNonBlocking();
    CHECK_BOOL(
        renderer.occupiedSlotCount() >= 1u && renderer.activeConsumerLeaseCount() == 1u,
        "In-flight slot and consumer lease retained while poisoned");
    CHECK_BOOL(
        FAILED(renderer.finishConsumerLease(heldLease)),
        "finishConsumerLease refuses to recycle while poisoned");

    outMetrics.retainedSlotsDuringPoison = renderer.occupiedSlotCount();

    const auto& telBeforeRecovery = renderer.telemetry();
    outMetrics.pausedOrBackgroundSkippedTicks = telBeforeRecovery.pausedOrBackgroundSkippedTicks;
    outMetrics.profileSwitchesCount = telBeforeRecovery.profileSwitchesCount;
    outMetrics.rejectedInvalidFrameIdentityCount = telBeforeRecovery.rejectedInvalidFrameIdentityCount;
    outMetrics.rejectedIncompleteFrameCount = telBeforeRecovery.rejectedIncompleteFrameCount;
    outMetrics.rejectedPoisonedTickCount = telBeforeRecovery.rejectedPoisonedTickCount;
    outMetrics.poisonedStateTransitions = telBeforeRecovery.poisonedStateTransitions;

    // 8. Cleanly recover by re-initializing on new deviceEpoch = 2
    hr = renderer.initialize(device, 2u);
    CHECK_BOOL(SUCCEEDED(hr) && renderer.valid() && !renderer.poisoned(), "Recovered on epoch 2");
    renderer.seedWorldAssets(buildInitialWorldTextures(), buildInitialWorldBuffers());

    NativeContinuousTickReceipt rRec{};
    NativeContinuousTickCheck cRec = NativeContinuousTickCheck::Ready;
    hr = renderer.submitWorldTick(
        buildMainWorldProfilePacket(1u, 0u, Reset::FirstFrame, 2u, 0.1f),
        {}, glTracker, rRec, nullptr, &cRec);
    CHECK_BOOL(SUCCEEDED(hr) && cRec == NativeContinuousTickCheck::Ready, "Tick 1 on epoch 2 Ready");
    CHECK_BOOL(SUCCEEDED(renderer.waitForSlotRetiredBounded(rRec.slotIndex, 2000u)), "Epoch 2 slot retired");
    outMetrics.recoveredOnNewDeviceEpoch = true;
    return true;
}

bool writeJsonReport(
    const std::string& outputDir,
    const HardwareAdapterSession& session,
    const GpuTest1Metrics& t1,
    const GpuTest2Metrics& t2,
    const GpuTest3Metrics& t3,
    const GpuTest4Metrics& t4)
{
    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);
    const std::filesystem::path reportPath = std::filesystem::path(outputDir) / "report.json";
    std::ofstream out(reportPath, std::ios::binary);
    if (!out.is_open()) return false;

    out << "{\n"
        << "  \"milestone\": \"M4_ContinuousNativeWorld\",\n"
        << "  \"status\": \"PASS\",\n"
        << "  \"adapter\": {\n"
        << "    \"name\": \"" << session.adapterName << "\",\n"
        << "    \"vendorId\": " << session.vendorId << ",\n"
        << "    \"deviceId\": " << session.deviceId << "\n"
        << "  },\n"
        << "  \"test1_continuous36Ticks\": {\n"
        << "    \"totalTicks\": " << t1.totalTicks << ",\n"
        << "    \"normalProductionTicks\": " << t1.normalProductionTicks << ",\n"
        << "    \"normalTickFullFrameReadbacks\": " << t1.normalTickFullFrameReadbacks << ",\n"
        << "    \"normalTickCpuBlockingDrains\": " << t1.normalTickCpuBlockingDrains << ",\n"
        << "    \"slotReuseCount\": " << t1.slotReuseCount << ",\n"
        << "    \"perSlotSubmissions\": ["
        << t1.perSlotSubmissions[0] << ", "
        << t1.perSlotSubmissions[1] << ", "
        << t1.perSlotSubmissions[2] << "],\n"
        << "    \"steadyStateRenderTargetAllocations\": " << t1.steadyStateRenderTargetAllocations << ",\n"
        << "    \"steadyStatePsoMisses\": " << t1.steadyStatePsoMisses << ",\n"
        << "    \"steadyStateShaderMisses\": " << t1.steadyStateShaderMisses << ",\n"
        << "    \"gpuDirectAuxiliaryPublications\": " << t1.gpuDirectAuxiliaryPublications << ",\n"
        << "    \"gpuPublicationReusedTargets\": " << t1.gpuPublicationReusedTargets << ",\n"
        << "    \"checkpointSlotMeanLuma\": ["
        << t1.checkpointSlotMeanLuma[0] << ", "
        << t1.checkpointSlotMeanLuma[1] << ", "
        << t1.checkpointSlotMeanLuma[2] << "],\n"
        << "    \"checkpointSlotEdgeVariance\": ["
        << t1.checkpointSlotEdgeVariance[0] << ", "
        << t1.checkpointSlotEdgeVariance[1] << ", "
        << t1.checkpointSlotEdgeVariance[2] << "],\n"
        << "    \"checkpointSlotUiPixels\": ["
        << t1.checkpointSlotUiPixels[0] << ", "
        << t1.checkpointSlotUiPixels[1] << ", "
        << t1.checkpointSlotUiPixels[2] << "],\n"
        << "    \"checkpointSlotNonBgPixels\": ["
        << t1.checkpointSlotNonBgPixels[0] << ", "
        << t1.checkpointSlotNonBgPixels[1] << ", "
        << t1.checkpointSlotNonBgPixels[2] << "],\n"
        << "    \"diffPixelsSlot0VsSlot1\": " << t1.diffPixelsSlot0VsSlot1 << ",\n"
        << "    \"diffPixelsSlot1VsSlot2\": " << t1.diffPixelsSlot1VsSlot2 << "\n"
        << "  },\n"
        << "  \"test2_consumerLeaseAndBackpressure\": {\n"
        << "    \"ticksWhileSlot0HeldByConsumer\": " << t2.ticksWhileSlot0HeldByConsumer << ",\n"
        << "    \"backpressureSlotBusyCount\": " << t2.backpressureSlotBusyCount << ",\n"
        << "    \"backpressureResourceBusyCount\": " << t2.backpressureResourceBusyCount << ",\n"
        << "    \"consumerLeasesAcquired\": " << t2.consumerLeasesAcquired << ",\n"
        << "    \"consumerLeasesFinished\": " << t2.consumerLeasesFinished << ",\n"
        << "    \"consumerCommandListsAppended\": " << t2.consumerCommandListsAppended << ",\n"
        << "    \"delayedArenaLeaseExtensions\": " << t2.delayedArenaLeaseExtensions << ",\n"
        << "    \"outOfOrderLeaseReleaseVerified\": " << (t2.outOfOrderLeaseReleaseVerified ? "true" : "false") << ",\n"
        << "    \"atomicRollbackOnResourceBusyVerified\": " << (t2.atomicRollbackOnResourceBusyVerified ? "true" : "false") << "\n"
        << "  },\n"
        << "  \"test3_streamingChurnAndBudgets\": {\n"
        << "    \"enqueuedStreamingJobs\": " << t3.enqueuedStreamingJobs << ",\n"
        << "    \"appliedStreamingJobs\": " << t3.appliedStreamingJobs << ",\n"
        << "    \"budgetDeferredStreamingJobs\": " << t3.budgetDeferredStreamingJobs << ",\n"
        << "    \"supersededStreamingJobsCancelled\": " << t3.supersededStreamingJobsCancelled << ",\n"
        << "    \"droppedOverflowStreamingJobs\": " << t3.droppedOverflowStreamingJobs << ",\n"
        << "    \"executedAuxiliaryPasses\": " << t3.executedAuxiliaryPasses << ",\n"
        << "    \"budgetDeferredAuxiliaryPasses\": " << t3.budgetDeferredAuxiliaryPasses << ",\n"
        << "    \"assetVersionUpgrades\": " << t3.assetVersionUpgrades << ",\n"
        << "    \"uniqueGpuResidentBytes\": " << t3.uniqueGpuResidentBytes << ",\n"
        << "    \"maxResidentBudgetBytes\": " << t3.maxResidentBudgetBytes << "\n"
        << "  },\n"
        << "  \"test4_lifecycleAndPoisonSafety\": {\n"
        << "    \"pausedOrBackgroundSkippedTicks\": " << t4.pausedOrBackgroundSkippedTicks << ",\n"
        << "    \"profileSwitchesCount\": " << t4.profileSwitchesCount << ",\n"
        << "    \"rejectedInvalidFrameIdentityCount\": " << t4.rejectedInvalidFrameIdentityCount << ",\n"
        << "    \"rejectedIncompleteFrameCount\": " << t4.rejectedIncompleteFrameCount << ",\n"
        << "    \"rejectedPoisonedTickCount\": " << t4.rejectedPoisonedTickCount << ",\n"
        << "    \"poisonedStateTransitions\": " << t4.poisonedStateTransitions << ",\n"
        << "    \"retainedSlotsDuringPoison\": " << t4.retainedSlotsDuringPoison << ",\n"
        << "    \"diagnosticPacingModeVerified\": " << (t4.diagnosticPacingModeVerified ? "true" : "false") << ",\n"
        << "    \"recoveredOnNewDeviceEpoch\": " << (t4.recoveredOnNewDeviceEpoch ? "true" : "false") << "\n"
        << "  }\n"
        << "}\n";
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    bool runGpu = false;
    std::string outputDir;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--gpu") == 0)
            runGpu = true;
        else if (std::strcmp(argv[i], "--cpu-only") == 0)
            runGpu = false;
        else if (std::strcmp(argv[i], "--output") == 0 && i + 1 < argc)
            outputDir = argv[++i];
    }

    if (!runCpuContractSuite())
    {
        std::cerr << "[FAIL] M4 CPU contract suite failed.\n";
        return 1;
    }
    std::cout << "[PASS] M4 CPU contract suite passed.\n";

    if (!runGpu)
    {
        return 0;
    }

    HardwareAdapterSession session;
    if (!session.initialize())
    {
        std::cerr << "[FAIL] No D3D12 hardware adapter found.\n";
        return 1;
    }
    std::cout << "[INFO] Using D3D12 hardware adapter: " << session.adapterName
              << " (vendor=" << session.vendorId << ", device=" << session.deviceId << ")\n";

    GpuTest1Metrics t1{};
    if (!runGpuTest1Continuous36Ticks(session.device.Get(), t1))
    {
        std::cerr << "[FAIL] M4 GPU Test 1 (36-tick continuous world loop) failed.\n";
        return 1;
    }
    std::cout << "[PASS] M4 GPU Test 1: 36 moving-camera ticks, slotReuse=" << t1.slotReuseCount
              << ", reusedPubTargets=" << t1.gpuPublicationReusedTargets
              << ", normalReadbacks=" << t1.normalTickFullFrameReadbacks
              << ", normalDrains=" << t1.normalTickCpuBlockingDrains << "\n";

    GpuTest2Metrics t2{};
    if (!runGpuTest2ConsumerLeaseAndBackpressure(session.device.Get(), t2))
    {
        std::cerr << "[FAIL] M4 GPU Test 2 (consumer lease & backpressure) failed.\n";
        return 1;
    }
    std::cout << "[PASS] M4 GPU Test 2: ticksWhileSlot0Leased=" << t2.ticksWhileSlot0HeldByConsumer
              << ", backpressureSlotBusy=" << t2.backpressureSlotBusyCount
              << ", backpressureResourceBusy=" << t2.backpressureResourceBusyCount
              << ", consumerLeasesFinished=" << t2.consumerLeasesFinished << "\n";

    GpuTest3Metrics t3{};
    if (!runGpuTest3StreamingChurnAndBudgets(session.device.Get(), t3))
    {
        std::cerr << "[FAIL] M4 GPU Test 3 (streaming churn & budgets) failed.\n";
        return 1;
    }
    std::cout << "[PASS] M4 GPU Test 3: appliedJobs=" << t3.appliedStreamingJobs
              << ", supersededCancelled=" << t3.supersededStreamingJobsCancelled
              << ", versionUpgrades=" << t3.assetVersionUpgrades
              << ", residentBytes=" << t3.uniqueGpuResidentBytes << "/" << t3.maxResidentBudgetBytes << "\n";

    GpuTest4Metrics t4{};
    if (!runGpuTest4LifecycleAndPoisonSafety(session.device.Get(), t4))
    {
        std::cerr << "[FAIL] M4 GPU Test 4 (pause/background, profile switch & poison safety) failed.\n";
        return 1;
    }
    std::cout << "[PASS] M4 GPU Test 4: pausedOrBgSkipped=" << t4.pausedOrBackgroundSkippedTicks
              << ", invalidFrameRejected=" << t4.rejectedInvalidFrameIdentityCount
              << ", incompleteRejected=" << t4.rejectedIncompleteFrameCount
              << ", retainedSlotsDuringPoison=" << t4.retainedSlotsDuringPoison << "\n";

    if (!outputDir.empty())
    {
        if (!writeJsonReport(outputDir, session, t1, t2, t3, t4))
        {
            std::cerr << "[FAIL] Failed to write report.json to " << outputDir << "\n";
            return 1;
        }
        std::cout << "[PASS] Wrote M4 GPU verification report to " << outputDir << "/report.json\n";
    }

    return 0;
}

