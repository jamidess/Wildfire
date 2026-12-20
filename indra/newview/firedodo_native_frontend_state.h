// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-owned camera, material, shader, renderstate, LLRender/LLVertexBuffer/LLRenderTarget
// and scene/UI command contracts populated before draw without OpenGL queries or bindings.
#pragma once

#include "firedodo_native_frame.h"
#include "firedodo_native_grass.h"
#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_sky_texture.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace firedodo_native
{
inline std::array<float, 16> multiplyRowMajor4x4(
    const std::array<float, 16>& a, const std::array<float, 16>& b) noexcept
{
    std::array<float, 16> out{};
    for (unsigned r = 0; r < 4; ++r)
    {
        for (unsigned c = 0; c < 4; ++c)
        {
            double sum = 0.0;
            for (unsigned k = 0; k < 4; ++k)
                sum += static_cast<double>(a[r * 4 + k]) * static_cast<double>(b[k * 4 + c]);
            out[r * 4 + c] = static_cast<float>(sum);
        }
    }
    return out;
}

inline bool computeNormalTransform3x4(
    const std::array<float, 16>& modelView, std::array<float, 12>& outNormalTransform) noexcept
{
    outNormalTransform.fill(0.f);
    for (float v : modelView)
        if (!std::isfinite(v)) return false;
    const double m00 = modelView[0], m01 = modelView[1], m02 = modelView[2];
    const double m10 = modelView[4], m11 = modelView[5], m12 = modelView[6];
    const double m20 = modelView[8], m21 = modelView[9], m22 = modelView[10];
    const double c00 =  (m11 * m22 - m12 * m21);
    const double c01 = -(m10 * m22 - m12 * m20);
    const double c02 =  (m10 * m21 - m11 * m20);
    const double c10 = -(m01 * m22 - m02 * m21);
    const double c11 =  (m00 * m22 - m02 * m20);
    const double c12 = -(m00 * m21 - m01 * m20);
    const double c20 =  (m01 * m12 - m02 * m11);
    const double c21 = -(m00 * m12 - m02 * m10);
    const double c22 =  (m00 * m11 - m01 * m10);
    const double det = m00 * c00 + m01 * c01 + m02 * c02;
    if (!std::isfinite(det) || std::fabs(det) < 1e-18) return false;
    const double invDet = 1.0 / det;
    // Inverse-transpose of upper-left 3x3 packed as 3 rows of float4 (xyz0).
    outNormalTransform[0]  = static_cast<float>(c00 * invDet);
    outNormalTransform[1]  = static_cast<float>(c01 * invDet);
    outNormalTransform[2]  = static_cast<float>(c02 * invDet);
    outNormalTransform[3]  = 0.f;
    outNormalTransform[4]  = static_cast<float>(c10 * invDet);
    outNormalTransform[5]  = static_cast<float>(c11 * invDet);
    outNormalTransform[6]  = static_cast<float>(c12 * invDet);
    outNormalTransform[7]  = 0.f;
    outNormalTransform[8]  = static_cast<float>(c20 * invDet);
    outNormalTransform[9]  = static_cast<float>(c21 * invDet);
    outNormalTransform[10] = static_cast<float>(c22 * invDet);
    outNormalTransform[11] = 0.f;
    for (float v : outNormalTransform)
        if (!std::isfinite(v)) return false;
    return true;
}

struct NativeCameraStateContract
{
    Id frame = 0;
    Id epoch = 0;
    Extent viewport{};
    std::array<float, 16> view{
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    std::array<float, 16> projection{
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    std::array<float, 3> origin{0.f, 0.f, 0.f};
    std::array<float, 3> forward{0.f, 0.f, -1.f};
    std::array<float, 3> up{0.f, 1.f, 0.f};
    float nearClip = 0.1f;
    float farClip = 1024.f;
    float fovYRadians = 1.04719755f;
    bool mirrored = false;

    bool valid() const noexcept
    {
        if (!frame || !epoch || !viewport.valid()) return false;
        if (!std::isfinite(nearClip) || !std::isfinite(farClip) || !std::isfinite(fovYRadians)) return false;
        if (nearClip <= 0.f || farClip <= nearClip || fovYRadians <= 0.f || fovYRadians >= 3.14159265f) return false;
        for (float v : view) if (!std::isfinite(v)) return false;
        for (float v : projection) if (!std::isfinite(v)) return false;
        for (float v : origin) if (!std::isfinite(v)) return false;
        for (float v : forward) if (!std::isfinite(v)) return false;
        for (float v : up) if (!std::isfinite(v)) return false;
        std::array<float, 12> normal{};
        return computeNormalTransform3x4(view, normal);
    }

    bool deriveDrawMatrices(const std::array<float, 16>& model, GrassDrawMatrices& out) const noexcept
    {
        out = {};
        if (!valid()) return false;
        for (float v : model) if (!std::isfinite(v)) return false;
        out.modelView = multiplyRowMajor4x4(view, model);
        out.modelViewProjection = multiplyRowMajor4x4(projection, out.modelView);
        for (float v : out.modelViewProjection) if (!std::isfinite(v)) return false;
        return computeNormalTransform3x4(out.modelView, out.normalTransform);
    }
};

struct NativeSamplerStateContract
{
    SkyTextureFormat format = SkyTextureFormat::LinearRGBA8;
    SkyTextureWrap wrapU = SkyTextureWrap::Repeat;
    SkyTextureWrap wrapV = SkyTextureWrap::Repeat;
    SkyTextureFilter filter = SkyTextureFilter::Trilinear;
    std::optional<std::uint32_t> lastMip;

    bool valid() const noexcept
    {
        if (static_cast<unsigned>(format) > static_cast<unsigned>(SkyTextureFormat::LinearRGBA32F) ||
            static_cast<unsigned>(wrapU) > static_cast<unsigned>(SkyTextureWrap::Mirror) ||
            static_cast<unsigned>(wrapV) > static_cast<unsigned>(SkyTextureWrap::Mirror) ||
            static_cast<unsigned>(filter) > static_cast<unsigned>(SkyTextureFilter::NearestMipLinear))
            return false;
        if (lastMip && *lastMip >= 14) return false;
        return true;
    }

    bool operator==(const NativeSamplerStateContract& other) const noexcept
    {
        return format == other.format && wrapU == other.wrapU && wrapV == other.wrapV &&
               filter == other.filter && lastMip == other.lastMip;
    }
    bool operator!=(const NativeSamplerStateContract& other) const noexcept { return !(*this == other); }
};

struct NativeMaterialSlotBinding
{
    Id assetId = 0;
    std::uint64_t contentRevision = 0;
    SkyTextureRole role = SkyTextureRole::Environment;
    NativeSamplerStateContract sampler{};
    std::array<float, 4> uvRow0{1.f, 0.f, 0.f, 0.f};
    std::array<float, 4> uvRow1{0.f, 1.f, 0.f, 0.f};

    bool valid() const noexcept
    {
        if (!assetId || !contentRevision || !sampler.valid()) return false;
        if (static_cast<unsigned>(role) > static_cast<unsigned>(SkyTextureRole::Moon)) return false;
        for (float v : uvRow0) if (!std::isfinite(v)) return false;
        for (float v : uvRow1) if (!std::isfinite(v)) return false;
        return true;
    }
};

enum class NativeMaterialFamily : std::uint8_t
{
    SimpleOpaque = 0,
    SimpleAlphaMask,
    GrassMask,
    Fullbright,
    LegacyMaterial,
    Bump,
    PbrOpaque,
    PbrAlphaMask,
    PbrAlphaBlend,
    Ui2D,
    FullbrightShiny,
    PostBump,
    TerrainLegacy,
    TerrainPbr,
    TreeVegetation,
    WaterSurface,
    ParticleAlpha,
    ParticleAdditive,
    CustomGltfAvatar,
    ControlAvatar,
    SimpleAlphaBlend,
    LegacyAlphaBlend
};

struct NativeMaterialStateContract
{
    Id materialId = 0;
    std::uint64_t revision = 0;
    NativeMaterialFamily family = NativeMaterialFamily::SimpleOpaque;
    std::array<float, 4> baseColorFactor{1.f, 1.f, 1.f, 1.f};
    std::array<float, 3> emissiveFactor{0.f, 0.f, 0.f};
    float metallicFactor = 1.f;
    float roughnessFactor = 1.f;
    float alphaCutoff = 0.5f;
    float environmentIntensity = 0.f;
    float normalScale = 1.f;
    float occlusionStrength = 1.f;
    float glossinessFactor = 0.5f;
    float specularGlareAlpha = 0.f;
    std::array<float, 4> postBumpParams{0.f, 0.f, 0.f, 0.f}; // x=slopeScale, y=depthBias, z=offsetEnable, w=embossStrength
    std::array<float, 3> sssSubsurfaceColor{0.f, 0.f, 0.f};
    float sssStrength = 0.f;
    bool doubleSided = false;
    bool rigged = false;
    unsigned slotCount = 1;
    // Slot 0: baseColor/diffuse, Slot 1: normal/bump, Slot 2: metallicRoughness/specular, Slot 3: emissive
    std::array<NativeMaterialSlotBinding, 4> slots{};

    const NativeMaterialSlotBinding& baseColorSlot() const noexcept { return slots[0]; }
    const NativeMaterialSlotBinding& normalSlot() const noexcept { return slots[1]; }
    const NativeMaterialSlotBinding& metallicRoughnessSlot() const noexcept { return slots[2]; }
    const NativeMaterialSlotBinding& emissiveSlot() const noexcept { return slots[3]; }
    bool hasMultiSrvPbrSlots() const noexcept { return slotCount >= 4; }

    bool valid() const noexcept
    {
        if (!materialId || !revision || !slotCount || slotCount > slots.size()) return false;
        for (float v : baseColorFactor) if (!std::isfinite(v) || v < 0.f) return false;
        for (float v : emissiveFactor) if (!std::isfinite(v) || v < 0.f) return false;
        if (!std::isfinite(metallicFactor) || metallicFactor < 0.f || metallicFactor > 1.f) return false;
        if (!std::isfinite(roughnessFactor) || roughnessFactor < 0.f || roughnessFactor > 1.f) return false;
        if (!std::isfinite(alphaCutoff) || alphaCutoff < 0.f || alphaCutoff > 1.f) return false;
        if (!std::isfinite(environmentIntensity) || environmentIntensity < 0.f) return false;
        if (!std::isfinite(normalScale) || normalScale < 0.f) return false;
        if (!std::isfinite(occlusionStrength) || occlusionStrength < 0.f || occlusionStrength > 1.f) return false;
        if (!std::isfinite(glossinessFactor) || glossinessFactor < 0.f || glossinessFactor > 1.f) return false;
        if (!std::isfinite(specularGlareAlpha) || specularGlareAlpha < 0.f || specularGlareAlpha > 1.f) return false;
        for (float v : postBumpParams) if (!std::isfinite(v)) return false;
        for (float v : sssSubsurfaceColor) if (!std::isfinite(v) || v < 0.f) return false;
        if (!std::isfinite(sssStrength) || sssStrength < 0.f || sssStrength > 1.f) return false;
        for (unsigned i = 0; i < slotCount; ++i)
            if (!slots[i].valid()) return false;
        return true;
    }
};

enum class NativeShaderProgramKind : std::uint8_t
{
    SimpleOpaque = 0,
    SimpleAlphaMask,
    GrassMask,
    PbrMesh,
    LegacyMaterial,
    Bump,
    Ui2D,
    Fullbright,
    FullbrightShiny,
    PostBump,
    TerrainSurface,
    TreeVegetation,
    WaterSurface,
    ParticleLight,
    CustomGltfAvatar,
    ShadowCasterDepth,
    PlanarMirrorClipped,
    PostProcessDofAndEnv
};

enum class NativeScenePassStage : std::uint8_t
{
    ShadowCaster = 0,
    OpaqueWorld = 1,
    PostBump = 2,
    FullbrightAndShiny = 3,
    DefaultProbeBaseSoften = 4,
    DefaultProbeAdditiveLocalLights = 5,
    DefaultProbeAtmosphere = 6,
    WorldAlphaBeforeWater = 7,
    WaterSurfaceAndOptics = 8,
    WorldAlphaAfterWater = 9,
    PostProcessAndDisplay = 10,
    UiOverlay = 11
};

struct NativeShaderStateContract
{
    NativeShaderProgramKind program = NativeShaderProgramKind::SimpleOpaque;
    std::uint32_t featureMask = 0;
    bool emissiveTarget = true;
    bool skinned = false;
    std::vector<std::pair<std::uint32_t, std::int32_t>> intUniforms;
    std::vector<std::pair<std::uint32_t, float>> floatUniforms;
    std::vector<std::pair<std::uint32_t, std::array<float, 4>>> vec4Uniforms;

    bool valid() const noexcept
    {
        for (const auto& kv : floatUniforms)
            if (!std::isfinite(kv.second)) return false;
        for (const auto& kv : vec4Uniforms)
            for (float v : kv.second) if (!std::isfinite(v)) return false;
        return true;
    }

    std::uint64_t permutationKey() const noexcept
    {
        std::uint64_t hash = 1469598103934665603ull;
        const auto mix = [&](std::uint64_t v) {
            for (unsigned s = 0; s < 64; s += 8)
            {
                hash ^= static_cast<std::uint8_t>(v >> s);
                hash *= 1099511628211ull;
            }
        };
        mix(static_cast<std::uint64_t>(program));
        mix(featureMask);
        mix(emissiveTarget ? 1u : 0u);
        mix(skinned ? 1u : 0u);
        return hash ? hash : 1;
    }
};

enum class NativeBlendMode : std::uint8_t
{
    Opaque = 0,
    AlphaBlend,
    Additive,
    AdditiveWithAlpha,
    Multiply
};

enum class NativeCullMode : std::uint8_t
{
    None = 0,
    Back,
    Front
};

enum class NativeDepthFunc : std::uint8_t
{
    Never = 0,
    Always,
    Less,
    LessEqual,
    Equal,
    Greater,
    GreaterEqual
};

struct NativeRenderStateContract
{
    NativeBlendMode blendMode = NativeBlendMode::Opaque;
    NativeCullMode cullMode = NativeCullMode::Back;
    NativeDepthFunc depthFunc = NativeDepthFunc::LessEqual;
    bool depthEnable = true;
    bool depthWrite = true;
    bool scissorEnable = false;
    std::uint8_t colorWriteMask = 0x0Fu;
    std::array<int, 4> scissorRect{0, 0, 0, 0}; // left, top, right, bottom

    bool valid(const Extent& targetExtent) const noexcept
    {
        if (!targetExtent.valid() || (colorWriteMask & ~0x0Fu) != 0) return false;
        if (scissorEnable)
        {
            if (scissorRect[0] < 0 || scissorRect[1] < 0 ||
                scissorRect[2] <= scissorRect[0] || scissorRect[3] <= scissorRect[1] ||
                static_cast<unsigned>(scissorRect[2]) > targetExtent.width ||
                static_cast<unsigned>(scissorRect[3]) > targetExtent.height)
                return false;
        }
        return true;
    }
};

// CPU-owned representation of LLVertexBuffer / LLRender batches.
struct NativeVertexBufferContract
{
    Id bufferId = 0;
    std::uint64_t revision = 0;
    std::vector<GrassVertex> vertices;
    std::vector<std::uint32_t> indices;

    bool valid() const noexcept
    {
        if (!bufferId || !revision || vertices.empty() || indices.empty() || (indices.size() % 3) != 0)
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
            if (idx >= vertices.size()) return false;
        return true;
    }

    std::uint64_t byteSize() const noexcept
    {
        return static_cast<std::uint64_t>(vertices.size()) * sizeof(GrassVertex) +
               static_cast<std::uint64_t>(indices.size()) * sizeof(std::uint32_t);
    }
};

// CPU-owned representation of LLRenderTarget.
struct NativeRenderTargetContract
{
    Id targetId = 0;
    Id epoch = 0;
    Extent extent{};
    unsigned colorTargetCount = 1;
    std::array<DXGI_FORMAT, 4> colorFormats{
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        DXGI_FORMAT_UNKNOWN,
        DXGI_FORMAT_UNKNOWN,
        DXGI_FORMAT_UNKNOWN};
    DXGI_FORMAT depthFormat = DXGI_FORMAT_D32_FLOAT;
    bool hasDepth = true;

    bool valid() const noexcept
    {
        if (!targetId || !epoch || !extent.valid() || !colorTargetCount || colorTargetCount > 4)
            return false;
        for (unsigned i = 0; i < colorTargetCount; ++i)
            if (colorFormats[i] == DXGI_FORMAT_UNKNOWN) return false;
        if (hasDepth && depthFormat != DXGI_FORMAT_D32_FLOAT && depthFormat != DXGI_FORMAT_D24_UNORM_S8_UINT)
            return false;
        return true;
    }
};

struct NativeUiVertex
{
    std::array<float, 3> position{0.f, 0.f, 0.f};
    std::array<float, 2> uv{0.f, 0.f};
    std::array<std::uint8_t, 4> color{255, 255, 255, 255};
};

struct NativeUiDrawCommand
{
    Id textureAssetId = 0;
    std::uint64_t textureRevision = 0;
    std::array<float, 3> uiTranslation{0.f, 0.f, 0.f};
    std::array<float, 3> uiScale{1.f, 1.f, 1.f};
    NativeRenderStateContract renderState{};
    std::vector<NativeUiVertex> vertices;
    std::vector<std::uint32_t> indices;

    bool valid(const Extent& screenExtent) const noexcept
    {
        if (!textureAssetId || !textureRevision || vertices.empty() || indices.empty() || (indices.size() % 3) != 0)
            return false;
        for (float v : uiTranslation) if (!std::isfinite(v)) return false;
        for (float v : uiScale) if (!std::isfinite(v) || v <= 0.f) return false;
        if (!renderState.valid(screenExtent)) return false;
        for (const auto& v : vertices)
        {
            for (float c : v.position) if (!std::isfinite(c)) return false;
            for (float c : v.uv) if (!std::isfinite(c)) return false;
        }
        for (std::uint32_t idx : indices)
            if (idx >= vertices.size()) return false;
        return true;
    }
};

inline constexpr std::size_t kMaxNativeSkinJoints = 110u;

struct NativeSceneDrawCommand
{
    Id drawId = 0;
    Id vertexBufferId = 0;
    std::uint64_t vertexBufferRevision = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::array<float, 16> modelMatrix{
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f};
    NativeMaterialStateContract material{};
    NativeShaderStateContract shader{};
    NativeRenderStateContract renderState{};
    NativeScenePassStage passStage = NativeScenePassStage::OpaqueWorld;
    bool castsShadow = true;
    bool isAvatarBody = false;
    bool isCustomGltfOrControlAvatar = false;
    std::vector<std::array<float, 12>> skinJoints;

    bool valid(const Extent& renderExtent) const noexcept
    {
        if (!drawId || !vertexBufferId || !vertexBufferRevision || !indexCount || (indexCount % 3) != 0)
            return false;
        if (static_cast<unsigned>(passStage) > static_cast<unsigned>(NativeScenePassStage::UiOverlay))
            return false;
        for (float v : modelMatrix) if (!std::isfinite(v)) return false;
        if (!material.valid() || !shader.valid() || !renderState.valid(renderExtent))
            return false;
        if (material.rigged != !skinJoints.empty() || shader.skinned != !skinJoints.empty())
            return false;
        if (skinJoints.size() > kMaxNativeSkinJoints)
            return false;
        for (const auto& joint : skinJoints)
            for (float v : joint) if (!std::isfinite(v)) return false;
        return true;
    }
};

struct NativeFrontendFramePacket
{
    Frame frame{};
    Id epoch = 0;
    NativeCameraStateContract camera{};
    NativeRenderTargetContract sceneTarget{};
    NativeRenderTargetContract uiTarget{};
    std::array<float, 4> sceneClearColor{0.f, 0.f, 0.f, 1.f};
    std::vector<NativeSceneDrawCommand> sceneDraws;
    std::vector<NativeUiDrawCommand> uiDraws;

    bool valid() const noexcept
    {
        if (!frame.valid() || !epoch || !camera.valid() || !sceneTarget.valid() || !uiTarget.valid())
            return false;
        if (camera.frame != frame.number || camera.epoch != epoch ||
            sceneTarget.epoch != epoch || uiTarget.epoch != epoch)
            return false;
        if (camera.viewport.width != sceneTarget.extent.width ||
            camera.viewport.height != sceneTarget.extent.height)
            return false;
        for (float v : sceneClearColor) if (!std::isfinite(v)) return false;
        if (sceneDraws.empty() && uiDraws.empty()) return false;
        for (const auto& draw : sceneDraws)
            if (!draw.valid(sceneTarget.extent)) return false;
        for (const auto& ui : uiDraws)
            if (!ui.valid(uiTarget.extent)) return false;
        return true;
    }
};
}
