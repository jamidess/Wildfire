// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_fur_shell_class_internal.h
 * @brief Client-side geometric fur/fluff stacked alpha-shell detector (100% Shared Experience /
 *        TPVP compliant; zero creator tags or in-world conventions).
 *
 * Detects 3-10+ stacked parallel alpha shells used for Second Life fluffy sweaters (mohair,
 * angora, knit wool, faux fur), Animesh animals (cats, dogs, foxes, sheep), furry avatars,
 * and static plush/sheepskin objects while strictly rejecting double-sided cloth, 2-layer lace,
 * glossy eye corneas, crossed hair cards, and BoM skin.
 */

#pragma once

#include "firedodo_d3d12_hair_class_internal.h"
#include "firedodo_d3d12_skin_class_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace firedodo_d3d12_fur_shell_class
{
// 2-bit thickness/fluff tier carried in FiredodoGpuDrawPacket::metaPacked[0] bits 5..6
// whenever bit 7 (kPacketFlagBit) is 1.
enum class FurShellTier : std::uint8_t
{
    FineKnit     = 0u, // H < 2.2 mm  : fine knit / cashmere / angora
    MediumMohair = 1u, // 2.2 - 5.5 mm: medium mohair / short cat & dog fur
    ThickWoolFur = 2u, // 5.5 - 12 mm : thick wool / fox & rabbit fur
    LongPlushFur = 3u, // > 12 mm     : long plush fur / sheepskin wool
};

// Travels to shaders in metaPacked.x bits 5..7 on all non-terrain draws ((matFlags & 2048u) == 0u):
//   bit 7     : kPacketFlagBit (128u) — 1 = FurShell active (trumps HairClass -> HairClass reads 0)
//   bits 5..6 : FurShellTier (0..3)
inline constexpr std::uint32_t kPacketTierShift = 5u;
inline constexpr std::uint32_t kPacketFlagBit   = 1u << 7u;
inline constexpr std::uint32_t kPacketMask      = 7u << kPacketTierShift;

static_assert(
    (kPacketMask & (0x7u | (3u << firedodo_d3d12_skin_class::kPacketShift))) == 0u,
    "FurShell packet bits must not overlap sampler or SkinClass bits");
static_assert(
    (kPacketMask & ~0xE0u) == 0u,
    "FurShell packet bits must reside strictly in bits 5..7");

constexpr std::uint32_t packetBits(bool isFurShell, FurShellTier tier) noexcept
{
    return isFurShell
        ? (kPacketFlagBit | ((static_cast<std::uint32_t>(tier) & 3u) << kPacketTierShift))
        : 0u;
}

constexpr bool packetHasFurShell(std::uint32_t metaPacked0) noexcept
{
    return (metaPacked0 & kPacketFlagBit) != 0u;
}

constexpr FurShellTier packetTier(std::uint32_t metaPacked0) noexcept
{
    return static_cast<FurShellTier>((metaPacked0 >> kPacketTierShift) & 3u);
}

constexpr FurShellTier classifyFurShellTier(float thicknessM) noexcept
{
    if (thicknessM < 0.0022f)
    {
        return FurShellTier::FineKnit;
    }
    if (thicknessM < 0.0055f)
    {
        return FurShellTier::MediumMohair;
    }
    if (thicknessM < 0.0120f)
    {
        return FurShellTier::ThickWoolFur;
    }
    return FurShellTier::LongPlushFur;
}

constexpr float tierRepresentativeThicknessM(FurShellTier tier) noexcept
{
    switch (tier)
    {
        case FurShellTier::FineKnit:     return 0.0018f;
        case FurShellTier::MediumMohair: return 0.0040f;
        case FurShellTier::ThickWoolFur: return 0.0085f;
        case FurShellTier::LongPlushFur: return 0.0160f;
    }
    return 0.0040f;
}

// Geometric thresholds from specification:
//   0.35 mm <= H <= min(29 mm, 0.12 * meshExtent)
inline constexpr float kMinStackThicknessM       = 0.00035f;
inline constexpr float kMaxStackThicknessM       = 0.02900f;
inline constexpr float kMaxRelativeThicknessFrac = 0.12f;
inline constexpr std::uint32_t kMinShellLayers   = 3u;
inline constexpr float kMinNormalDot             = 0.92f;
inline constexpr float kMinAtlasNormalDot        = 0.95f;
inline constexpr float kSameUvTolerance          = 0.015f;
inline constexpr float kAtlasUvTolerance         = 0.018f;
inline constexpr float kMinStepThicknessM        = 0.00008f; // 0.08 mm seam deduplication floor
inline constexpr std::uint32_t kMinMatchedAnchors = 8u;
inline constexpr float kMinMatchRatio            = 0.32f;
inline constexpr std::size_t kMaxTrackedFaces    = 16u;

enum class FurShellRejectReason : std::uint8_t
{
    None            = 0u,
    FewVerts        = 1u,
    SmallExtent     = 2u,
    FewLayers       = 3u,
    ThicknessRange  = 4u,
    StepUniformity  = 5u,
    CombNonMonotone = 6u,
    LowMatchRatio   = 7u,
};

struct MaterialEligibilityInput
{
    bool isAlphaSurface = false;
    bool isGltfPbr = false;
    firedodo_d3d12_skin_class::SkinClass skinClass = firedodo_d3d12_skin_class::SkinClass::Guess;
    bool isBomSkinBake = false;
    bool isWater = false;
    bool isTerrain = false;
    bool isParticle = false;
    bool isHud = false;
    bool isMirror = false;
    bool isFullbright = false;
    float pbrMetallic = 0.0f;
    float pbrRoughness = 0.85f;
    float legacyGloss = 0.0f;
    float legacyEnvIntensity = 0.0f;
};

constexpr bool isMaterialEligibleForFurShell(const MaterialEligibilityInput& m) noexcept
{
    if (!m.isAlphaSurface ||
        m.isBomSkinBake ||
        m.skinClass == firedodo_d3d12_skin_class::SkinClass::Skin ||
        m.skinClass == firedodo_d3d12_skin_class::SkinClass::Eye ||
        m.isWater ||
        m.isTerrain ||
        m.isParticle ||
        m.isHud ||
        m.isMirror ||
        m.isFullbright)
    {
        return false;
    }
    if (m.isGltfPbr)
    {
        // Exclude metallic jewelry/trims and glossy surfaces (glasses, animal eye corneas).
        if (m.pbrMetallic >= 0.25f || m.pbrRoughness < 0.35f)
        {
            return false;
        }
    }
    else
    {
        // Exclude legacy glossy/reflective surfaces (glasses, jewelry, wet eye corneas)
        // while allowing SL Shininess=Low (0.25) and matte/velvet legacy fabric specular maps.
        if (m.legacyGloss >= 0.65f || m.legacyEnvIntensity >= 0.35f)
        {
            return false;
        }
    }
    return true;
}

struct FurShellFaceResult
{
    bool isFurShell = false;
    FurShellTier tier = FurShellTier::FineKnit;
    std::uint8_t shellCount = 0u;
    bool hasOpaqueCore = false;
    bool isMultiFaceVbo = false;
    bool isOutermostFace = false;
    float medianThicknessM = 0.0f;
    float confidence = 0.0f;
    float medianRelH = -1.0f;      // [0..1] face height in full stack when known (< 0 if unknown)
    float medianNextStepM = 0.0f;  // distance to next outer shell in meters (0 if outermost/unknown)
    std::array<float, 3> avgCombOffset{0.0f, 0.0f, 0.0f};
    FurShellRejectReason rejectReason = FurShellRejectReason::None;
    std::uint8_t diagMaxLayers = 0u;
    float diagBestThicknessM = 0.0f;
    float diagMeshExtentM = 0.0f;
};

struct FurShellMeshAnalysis
{
    std::uint32_t faceCount = 0u;
    bool anyFurShell = false;
    float meshExtentM = 0.0f;
    std::array<FurShellFaceResult, kMaxTrackedFaces> faces{};
};

constexpr bool resolveStaticCachedFurShell(
    bool geomIsFurShell,
    FurShellTier geomTier,
    std::uint32_t pipelineKind,
    bool isGltfPbr,
    float matParam0,
    float matParam1,
    float matParam2,
    bool isWater,
    bool isTerrain,
    bool isParticle,
    bool isFoliage,
    bool isMirror,
    bool isUnlitFullbrightFlag,
    bool& outIsFurShell,
    FurShellTier& outFurTier) noexcept
{
    if (!geomIsFurShell || isFoliage)
    {
        outIsFurShell = false;
        outFurTier = FurShellTier::FineKnit;
        return false;
    }
    MaterialEligibilityInput mat{};
    mat.isAlphaSurface = (pipelineKind == 1u) || (pipelineKind == 2u);
    mat.isGltfPbr = isGltfPbr;
    mat.skinClass = firedodo_d3d12_skin_class::SkinClass::NotSkin;
    mat.isBomSkinBake = false;
    mat.isWater = isWater;
    mat.isTerrain = isTerrain;
    mat.isParticle = isParticle;
    mat.isHud = false;
    mat.isMirror = isMirror;
    mat.isFullbright = isUnlitFullbrightFlag || (!isGltfPbr && matParam2 > 0.5f);
    mat.pbrRoughness = matParam0;
    mat.pbrMetallic = matParam1;
    mat.legacyGloss = 1.0f - matParam0;
    mat.legacyEnvIntensity = matParam1;
    if (isMaterialEligibleForFurShell(mat))
    {
        outIsFurShell = true;
        outFurTier = geomTier;
        return true;
    }
    outIsFurShell = false;
    outFurTier = FurShellTier::FineKnit;
    return false;
}

// FurShell trumps HairClass: on Animesh animals rigged to mHead/mNeck, stacked alpha fur shells
// must receive uniform fur shading rather than human HairCard anisotropic highlights.
constexpr void resolveSurfaceFurAndHair(
    const FurShellFaceResult& geomFur,
    const MaterialEligibilityInput& mat,
    firedodo_d3d12_hair_class::HairClass candidateHair,
    bool& outIsFurShell,
    FurShellTier& outFurTier,
    firedodo_d3d12_hair_class::HairClass& outHairClass) noexcept
{
    if (geomFur.isFurShell && isMaterialEligibleForFurShell(mat))
    {
        outIsFurShell = true;
        outFurTier = geomFur.tier;
        outHairClass = firedodo_d3d12_hair_class::HairClass::None;
    }
    else
    {
        outIsFurShell = false;
        outFurTier = FurShellTier::FineKnit;
        outHairClass = candidateHair;
    }
}

// Optional row-major 3x4 affine transform to map local mesh positions/normals into meters
// (e.g. LLMeshSkinInfo::mBindShapeMatrix for rigged meshes, or non-uniform object scale for static meshes).
struct Affine3x4
{
    float m[12]{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f};
    bool isIdentity = true;

    static constexpr Affine3x4 identity() noexcept
    {
        return Affine3x4{};
    }

    static constexpr Affine3x4 fromScale(float sx, float sy, float sz) noexcept
    {
        Affine3x4 a{};
        a.m[0] = sx;
        a.m[5] = sy;
        a.m[10] = sz;
        a.isIdentity = (sx == 1.0f && sy == 1.0f && sz == 1.0f);
        return a;
    }

    // Convert SL row-vector 4x4 matrix (translation in m16[12..14]) to column-vector 3x4 affine,
    // matching LLMatrix4a::affineTransform, with optional uniform extraScale (e.g. skin metric scale).
    static inline Affine3x4 fromSlRowMajor16(
        const float* m16,
        float extraScale = 1.0f,
        bool zeroTranslation = false) noexcept
    {
        Affine3x4 out{};
        if (!m16 || !std::isfinite(extraScale) || extraScale <= 0.0f)
        {
            return out;
        }
        const bool linearFinite =
            std::isfinite(m16[0]) && std::isfinite(m16[1]) && std::isfinite(m16[2]) &&
            std::isfinite(m16[4]) && std::isfinite(m16[5]) && std::isfinite(m16[6]) &&
            std::isfinite(m16[8]) && std::isfinite(m16[9]) && std::isfinite(m16[10]);
        const bool transFinite = zeroTranslation ||
            (std::isfinite(m16[12]) && std::isfinite(m16[13]) && std::isfinite(m16[14]));
        if (!linearFinite || !transFinite)
        {
            return out;
        }
        out.m[0]  = m16[0] * extraScale;
        out.m[1]  = m16[4] * extraScale;
        out.m[2]  = m16[8] * extraScale;
        out.m[3]  = zeroTranslation ? 0.0f : (m16[12] * extraScale);
        out.m[4]  = m16[1] * extraScale;
        out.m[5]  = m16[5] * extraScale;
        out.m[6]  = m16[9] * extraScale;
        out.m[7]  = zeroTranslation ? 0.0f : (m16[13] * extraScale);
        out.m[8]  = m16[2] * extraScale;
        out.m[9]  = m16[6] * extraScale;
        out.m[10] = m16[10] * extraScale;
        out.m[11] = zeroTranslation ? 0.0f : (m16[14] * extraScale);
        out.isIdentity =
            (std::fabs(out.m[0] - 1.0f) <= 1e-5f) && (std::fabs(out.m[1]) <= 1e-5f) &&
            (std::fabs(out.m[2]) <= 1e-5f) && (std::fabs(out.m[3]) <= 1e-5f) &&
            (std::fabs(out.m[4]) <= 1e-5f) && (std::fabs(out.m[5] - 1.0f) <= 1e-5f) &&
            (std::fabs(out.m[6]) <= 1e-5f) && (std::fabs(out.m[7]) <= 1e-5f) &&
            (std::fabs(out.m[8]) <= 1e-5f) && (std::fabs(out.m[9]) <= 1e-5f) &&
            (std::fabs(out.m[10] - 1.0f) <= 1e-5f) && (std::fabs(out.m[11]) <= 1e-5f);
        return out;
    }
};

// Isotropic linear scale factor cbrt(|det(upper3x3)|) of an SL row-major 4x4 matrix.
inline float cbrtAbsDet3x3Sl16(const float* m16) noexcept
{
    if (!m16)
    {
        return 0.0f;
    }
    const double a00 = m16[0], a01 = m16[1], a02 = m16[2];
    const double a10 = m16[4], a11 = m16[5], a12 = m16[6];
    const double a20 = m16[8], a21 = m16[9], a22 = m16[10];
    const double det =
        a00 * (a11 * a22 - a12 * a21) -
        a01 * (a10 * a22 - a12 * a20) +
        a02 * (a10 * a21 - a11 * a20);
    if (!std::isfinite(det) || std::fabs(det) <= 1e-18)
    {
        return 0.0f;
    }
    return static_cast<float>(std::cbrt(std::fabs(det)));
}

// Isotropic linear scale factor cbrt(|det(upper3x3)|) of a 3x4 affine matrix (row-major 12 floats).
inline float cbrtAbsDet3x3ColMajor3x4(const float* m12) noexcept
{
    if (!m12)
    {
        return 0.0f;
    }
    const double a00 = m12[0], a01 = m12[1], a02 = m12[2];
    const double a10 = m12[4], a11 = m12[5], a12 = m12[6];
    const double a20 = m12[8], a21 = m12[9], a22 = m12[10];
    const double det =
        a00 * (a11 * a22 - a12 * a21) -
        a01 * (a10 * a22 - a12 * a20) +
        a02 * (a10 * a21 - a11 * a20);
    if (!std::isfinite(det) || std::fabs(det) <= 1e-18)
    {
        return 0.0f;
    }
    return static_cast<float>(std::cbrt(std::fabs(det)));
}

// Finalize median bind-shape-to-world-meters scale across active skin joints.
// Snaps values within 3% of 1.0 to exact 1.0f so standard avatars remain cache-stable.
inline float finalizeRiggedMetricScale(float* jointScales, std::size_t count) noexcept
{
    if (!jointScales || count == 0u)
    {
        return 1.0f;
    }
    std::size_t validCount = 0u;
    for (std::size_t i = 0u; i < count; ++i)
    {
        const float s = jointScales[i];
        if (std::isfinite(s) && s >= 1e-4f && s <= 1e3f)
        {
            jointScales[validCount++] = s;
        }
    }
    if (validCount == 0u)
    {
        return 1.0f;
    }
    const std::size_t mid = validCount / 2u;
    std::nth_element(jointScales, jointScales + mid, jointScales + validCount);
    const float med = jointScales[mid];
    return (std::fabs(med - 1.0f) <= 0.03f) ? 1.0f : med;
}

// 256-bit joint activity mask collected from SL WEIGHT4 (<jointIndex>.<weight>) vertex samples
// so unused dummy/collision bones in LLMeshSkinInfo cannot skew rigged metric scale estimation.
struct WeightedJointMask
{
    std::array<std::uint64_t, 4u> bits{};
    bool anyWeighted = false;

    constexpr void set(std::uint32_t jointIdx) noexcept
    {
        if (jointIdx < 256u)
        {
            bits[jointIdx >> 6u] |= (1ULL << (jointIdx & 63u));
            anyWeighted = true;
        }
    }

    constexpr bool test(std::uint32_t jointIdx) const noexcept
    {
        return (jointIdx < 256u) && ((bits[jointIdx >> 6u] & (1ULL << (jointIdx & 63u))) != 0ULL);
    }

    constexpr std::uint64_t hash64() const noexcept
    {
        std::uint64_t h = 14695981039346656037ULL;
        for (std::uint64_t w : bits)
        {
            h = (h ^ w) * 1099511628211ULL;
        }
        return h;
    }
};

// Observe one SL packed WEIGHT4 vertex (4 floats formatted as <jointIndex>.<weight>).
inline void observePackedWeight4(
    const float* w4,
    std::uint32_t maxJoints,
    WeightedJointMask& outMask) noexcept
{
    if (!w4 || maxJoints == 0u)
    {
        return;
    }
    const std::uint32_t cappedJoints = std::min<std::uint32_t>(maxJoints, 256u);
    for (int k = 0; k < 4; ++k)
    {
        const float raw = w4[k];
        if (!std::isfinite(raw) || raw <= 0.0f)
        {
            continue;
        }
        const float fl = std::floor(raw);
        const float weight = raw - fl;
        if (weight <= 1e-4f)
        {
            continue;
        }
        const std::int32_t jIdx = static_cast<std::int32_t>(fl);
        if (jIdx >= 0 && static_cast<std::uint32_t>(jIdx) < cappedJoints)
        {
            outMask.set(static_cast<std::uint32_t>(jIdx));
        }
    }
}

// Resolve bind-shape-to-world-meters scale preferring joints actually weighted by mesh vertices,
// falling back to all valid joints when weight data is unavailable or yields no valid scales.
inline float finalizeWeightedRiggedMetricScale(
    const float* perJointScales,
    std::size_t jointCount,
    const WeightedJointMask* weightedMask = nullptr) noexcept
{
    if (!perJointScales || jointCount == 0u)
    {
        return 1.0f;
    }
    const std::size_t count = std::min<std::size_t>(jointCount, 256u);
    std::array<float, 256u> buf{};
    std::size_t n = 0u;
    if (weightedMask && weightedMask->anyWeighted)
    {
        for (std::size_t ji = 0u; ji < count; ++ji)
        {
            if (!weightedMask->test(static_cast<std::uint32_t>(ji)))
            {
                continue;
            }
            const float s = perJointScales[ji];
            if (std::isfinite(s) && s >= 1e-4f && s <= 1e3f)
            {
                buf[n++] = s;
            }
        }
    }
    if (n == 0u)
    {
        for (std::size_t ji = 0u; ji < count; ++ji)
        {
            const float s = perJointScales[ji];
            if (std::isfinite(s) && s >= 1e-4f && s <= 1e3f)
            {
                buf[n++] = s;
            }
        }
    }
    return finalizeRiggedMetricScale(buf.data(), n);
}

// Logarithmic cache-key quantization spanning [1e-4, 1e3] (~2% resolution per bucket).
inline std::uint32_t quantizeScaleForCacheKey(float s) noexcept
{
    if (!std::isfinite(s) || s <= 0.0f)
    {
        return 512u;
    }
    const float clamped = std::clamp(s, 1e-4f, 1e3f);
    const long q = std::lround(std::log2(clamped) * 32.0f) + 512L;
    return static_cast<std::uint32_t>(std::clamp<long>(q, 0L, 1023L));
}

// Quantized FNV-1a 64-bit hash of an SL 4x4 matrix's upper-left 3x3 (for bind-shape cache keys).
inline std::uint64_t hashSlRowMajor16Linear(const float* m16) noexcept
{
    if (!m16)
    {
        return 0u;
    }
    std::uint64_t h = 14695981039346656037ULL;
    constexpr int kIdx[9] = {0, 1, 2, 4, 5, 6, 8, 9, 10};
    for (int idx : kIdx)
    {
        const float v = std::isfinite(m16[idx]) ? std::clamp(m16[idx], -1e5f, 1e5f) : 0.0f;
        const auto q = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(v * 2000.0f)));
        h = (h ^ static_cast<std::uint64_t>(q)) * 1099511628211ULL;
    }
    return h;
}

struct FaceGeometryView
{
    const void* positions = nullptr;
    const void* normals = nullptr;
    const void* uvs = nullptr;
    std::size_t posStrideBytes = 12u;
    std::size_t normStrideBytes = 12u;
    std::size_t uvStrideBytes = 8u;
    std::uint32_t vertexCount = 0u;
    std::uint32_t faceId = 0u;
    bool isAlphaCandidate = true;
    bool scoreAnchors = true;
};

namespace detail
{
    struct SampleVert
    {
        float px, py, pz;
        float nx, ny, nz;
        float u, v;
        std::uint8_t faceSlot;
        std::uint8_t isAlpha;
    };

    inline bool readFiniteFloat3(const void* base, std::size_t strideBytes, std::uint32_t idx, float out[3]) noexcept
    {
        const auto* ptr = reinterpret_cast<const float*>(static_cast<const std::uint8_t*>(base) + idx * strideBytes);
        if (!std::isfinite(ptr[0]) || !std::isfinite(ptr[1]) || !std::isfinite(ptr[2]))
        {
            return false;
        }
        out[0] = ptr[0];
        out[1] = ptr[1];
        out[2] = ptr[2];
        return true;
    }

    inline bool readFiniteFloat2(const void* base, std::size_t strideBytes, std::uint32_t idx, float out[2]) noexcept
    {
        const auto* ptr = reinterpret_cast<const float*>(static_cast<const std::uint8_t*>(base) + idx * strideBytes);
        if (!std::isfinite(ptr[0]) || !std::isfinite(ptr[1]))
        {
            return false;
        }
        out[0] = ptr[0];
        out[1] = ptr[1];
        return true;
    }

    inline void computeNormalMatrix3x3(const Affine3x4& a, float outNm[9]) noexcept
    {
        if (a.isIdentity)
        {
            outNm[0] = 1.0f; outNm[1] = 0.0f; outNm[2] = 0.0f;
            outNm[3] = 0.0f; outNm[4] = 1.0f; outNm[5] = 0.0f;
            outNm[6] = 0.0f; outNm[7] = 0.0f; outNm[8] = 1.0f;
            return;
        }
        // Cofactor matrix (proportional to inverse-transpose of upper-left 3x3).
        const float a00 = a.m[0], a01 = a.m[1], a02 = a.m[2];
        const float a10 = a.m[4], a11 = a.m[5], a12 = a.m[6];
        const float a20 = a.m[8], a21 = a.m[9], a22 = a.m[10];
        const float c00 = a11 * a22 - a12 * a21;
        const float c01 = a12 * a20 - a10 * a22;
        const float c02 = a10 * a21 - a11 * a20;
        const float c10 = a02 * a21 - a01 * a22;
        const float c11 = a00 * a22 - a02 * a20;
        const float c12 = a01 * a20 - a00 * a21;
        const float c20 = a01 * a12 - a02 * a11;
        const float c21 = a02 * a10 - a00 * a12;
        const float c22 = a00 * a11 - a01 * a10;
        const float det = a00 * c00 + a01 * c01 + a02 * c02;
        if (std::fabs(det) > 1e-12f && std::isfinite(det))
        {
            const float sign = (det < 0.0f) ? -1.0f : 1.0f;
            outNm[0] = c00 * sign; outNm[1] = c01 * sign; outNm[2] = c02 * sign;
            outNm[3] = c10 * sign; outNm[4] = c11 * sign; outNm[5] = c12 * sign;
            outNm[6] = c20 * sign; outNm[7] = c21 * sign; outNm[8] = c22 * sign;
        }
        else
        {
            outNm[0] = a00; outNm[1] = a01; outNm[2] = a02;
            outNm[3] = a10; outNm[4] = a11; outNm[5] = a12;
            outNm[6] = a20; outNm[7] = a21; outNm[8] = a22;
        }
    }

    inline float fracPos(float x) noexcept
    {
        return x - std::floor(x);
    }

    inline float wrappedFracDelta(float a, float b) noexcept
    {
        const float d = std::fabs(a - b);
        return std::min(d, 1.0f - d);
    }

    inline std::uint32_t hashCell3(std::int32_t ix, std::int32_t iy, std::int32_t iz, std::uint32_t mask) noexcept
    {
        std::uint32_t h = static_cast<std::uint32_t>(ix) * 73856093u ^
                          static_cast<std::uint32_t>(iy) * 19349663u ^
                          static_cast<std::uint32_t>(iz) * 83492791u;
        h ^= (h >> 16u);
        return h & mask;
    }

    struct LayerCandidate
    {
        float d = 0.0f;
        float tx = 0.0f;
        float ty = 0.0f;
        float tz = 0.0f;
        float tDistSq = 0.0f;
        std::uint8_t isAlpha = 1u;
    };

    struct AnchorEvalResult
    {
        bool matched = false;
        std::uint8_t shellCount = 0u;
        bool hasOpaqueCore = false;
        bool isOutermost = false;
        float thicknessM = 0.0f;
        float relH = 0.0f;
        float nextUpStepM = 0.0f;
        float combX = 0.0f;
        float combY = 0.0f;
        float combZ = 0.0f;
        FurShellRejectReason failReason = FurShellRejectReason::None;
        std::uint8_t seenLayers = 1u;
        float seenSpanM = 0.0f;
    };

    inline float computeMedianFloat(std::vector<float>& vals) noexcept
    {
        if (vals.empty())
        {
            return 0.0f;
        }
        const std::size_t mid = vals.size() / 2u;
        std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(mid), vals.end());
        return vals[mid];
    }

    inline std::uint8_t computeMedianU8(std::vector<std::uint8_t>& vals) noexcept
    {
        if (vals.empty())
        {
            return 0u;
        }
        const std::size_t mid = vals.size() / 2u;
        std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(mid), vals.end());
        return vals[mid];
    }
} // namespace detail

// Analyzes one or more faces belonging to the same mesh/object (or VBO slice + neighbors).
// Handles BOTH single-face stacked shells and multi-face stacked shells (with or without opaque core).
inline FurShellMeshAnalysis analyzeFurShellMesh(
    const FaceGeometryView* faces,
    std::size_t faceCount,
    const Affine3x4& toMeters = Affine3x4::identity()) noexcept
{
    FurShellMeshAnalysis out{};
    if (!faces || faceCount == 0u)
    {
        return out;
    }
    const std::size_t trackedCount = std::min<std::size_t>(faceCount, kMaxTrackedFaces);
    out.faceCount = static_cast<std::uint32_t>(trackedCount);

    bool anyAlphaFace = false;
    std::size_t totalInputVerts = 0u;
    for (std::size_t fi = 0u; fi < trackedCount; ++fi)
    {
        const auto& f = faces[fi];
        if (!f.positions || !f.normals || !f.uvs || f.vertexCount < 3u)
        {
            continue;
        }
        totalInputVerts += f.vertexCount;
        if (f.isAlphaCandidate && f.scoreAnchors)
        {
            anyAlphaFace = true;
        }
    }
    if (!anyAlphaFace || totalInputVerts < 24u)
    {
        for (std::size_t fi = 0u; fi < trackedCount; ++fi)
        {
            if (faces[fi].isAlphaCandidate && faces[fi].scoreAnchors)
            {
                out.faces[fi].rejectReason = FurShellRejectReason::FewVerts;
            }
        }
        return out;
    }

    float nm[9]{};
    detail::computeNormalMatrix3x3(toMeters, nm);

    // Cap stored spatial-hash vertices to keep worst-case cache-miss cost bounded (< ~0.25 ms).
    // When subsampling huge meshes (> 81920 verts), target 40960 verts (2x headroom) with
    // 2x2-atlas-invariant UV-hash thinning PLUS a guaranteed water-filled per-face budget cap so
    // UV-clustering variance or collapsed UVs on early faces can NEVER starve later faces.
    constexpr std::size_t kMaxHashedVerts = 81920u;
    constexpr std::size_t kTargetHashedVerts = 40960u;
    std::uint32_t uvThinMask = 0u;
    std::array<std::uint32_t, kMaxTrackedFaces> faceCap{};
    if (totalInputVerts > kMaxHashedVerts)
    {
        while (totalInputVerts > kTargetHashedVerts * static_cast<std::size_t>(uvThinMask + 1u) && uvThinMask < 1023u)
        {
            uvThinMask = (uvThinMask << 1u) | 1u;
        }
        constexpr std::size_t kMinFaceFloor = 256u;
        std::array<std::size_t, kMaxTrackedFaces> minFloor{};
        std::size_t sumMinFloor = 0u;
        std::size_t sumExcess = 0u;
        for (std::size_t fi = 0u; fi < trackedCount; ++fi)
        {
            const auto& f = faces[fi];
            if (!f.positions || !f.normals || !f.uvs || f.vertexCount < 3u)
            {
                continue;
            }
            minFloor[fi] = std::min<std::size_t>(f.vertexCount, kMinFaceFloor);
            sumMinFloor += minFloor[fi];
            sumExcess += static_cast<std::size_t>(f.vertexCount) - minFloor[fi];
        }
        const std::size_t remBudget = (kMaxHashedVerts > sumMinFloor) ? (kMaxHashedVerts - sumMinFloor) : 0u;
        for (std::size_t fi = 0u; fi < trackedCount; ++fi)
        {
            const auto& f = faces[fi];
            if (!f.positions || !f.normals || !f.uvs || f.vertexCount < 3u)
            {
                continue;
            }
            const std::size_t excess = static_cast<std::size_t>(f.vertexCount) - minFloor[fi];
            const std::size_t extraShare = (sumExcess > 0u)
                ? static_cast<std::size_t>(
                      (static_cast<std::uint64_t>(excess) * static_cast<std::uint64_t>(remBudget)) /
                      static_cast<std::uint64_t>(sumExcess))
                : 0u;
            faceCap[fi] = static_cast<std::uint32_t>(
                std::min<std::size_t>(f.vertexCount, minFloor[fi] + extraShare));
        }
    }
    else
    {
        for (std::size_t fi = 0u; fi < trackedCount; ++fi)
        {
            faceCap[fi] = faces[fi].vertexCount;
        }
    }

    std::vector<detail::SampleVert> verts;
    verts.reserve(std::min<std::size_t>(totalInputVerts, kMaxHashedVerts));

    float minX = 1e30f, minY = 1e30f, minZ = 1e30f;
    float maxX = -1e30f, maxY = -1e30f, maxZ = -1e30f;
    std::array<std::uint32_t, kMaxTrackedFaces> faceStartIdx{};
    std::array<std::uint32_t, kMaxTrackedFaces> faceSampleCount{};

    auto appendTransformedVert = [&](
        const FaceGeometryView& f,
        std::size_t fi,
        std::uint32_t vi,
        const float uv[2]) noexcept -> bool
    {
        float p[3]{}, n[3]{};
        if (!detail::readFiniteFloat3(f.positions, f.posStrideBytes, vi, p) ||
            !detail::readFiniteFloat3(f.normals, f.normStrideBytes, vi, n))
        {
            return false;
        }
        float px = p[0], py = p[1], pz = p[2];
        float nx = n[0], ny = n[1], nz = n[2];
        if (!toMeters.isIdentity)
        {
            px = toMeters.m[0] * p[0] + toMeters.m[1] * p[1] + toMeters.m[2] * p[2] + toMeters.m[3];
            py = toMeters.m[4] * p[0] + toMeters.m[5] * p[1] + toMeters.m[6] * p[2] + toMeters.m[7];
            pz = toMeters.m[8] * p[0] + toMeters.m[9] * p[1] + toMeters.m[10] * p[2] + toMeters.m[11];
            nx = nm[0] * n[0] + nm[1] * n[1] + nm[2] * n[2];
            ny = nm[3] * n[0] + nm[4] * n[1] + nm[5] * n[2];
            nz = nm[6] * n[0] + nm[7] * n[1] + nm[8] * n[2];
        }
        const float nLenSq = nx * nx + ny * ny + nz * nz;
        if (nLenSq <= 1e-10f || !std::isfinite(nLenSq))
        {
            return false;
        }
        const float invN = 1.0f / std::sqrt(nLenSq);
        nx *= invN;
        ny *= invN;
        nz *= invN;

        verts.push_back(detail::SampleVert{
            px, py, pz, nx, ny, nz, uv[0], uv[1],
            static_cast<std::uint8_t>(fi),
            static_cast<std::uint8_t>(f.isAlphaCandidate ? 1u : 0u)});
        return true;
    };

    for (std::size_t fi = 0u; fi < trackedCount; ++fi)
    {
        faceStartIdx[fi] = static_cast<std::uint32_t>(verts.size());
        const auto& f = faces[fi];
        if (!f.positions || !f.normals || !f.uvs || f.vertexCount < 3u || faceCap[fi] == 0u)
        {
            continue;
        }
        std::uint32_t faceAdded = 0u;
        const std::uint32_t capThisFace = faceCap[fi];
        bool hitCapEarly = false;
        std::uint32_t localUvMask = uvThinMask;
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            verts.resize(faceStartIdx[fi]);
            faceAdded = 0u;
            hitCapEarly = false;
            bool seenPassUh = false;
            std::uint32_t firstPassUh = 0u;
            bool allSamePassUh = true;
            for (std::uint32_t vi = 0u; vi < f.vertexCount; ++vi)
            {
                float uv[2]{};
                if (!detail::readFiniteFloat2(f.uvs, f.uvStrideBytes, vi, uv))
                {
                    continue;
                }
                if (localUvMask != 0u)
                {
                    const std::uint32_t qu = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(detail::fracPos(uv[0] * 2.0f) * 64.0f)));
                    const std::uint32_t qv = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(detail::fracPos(uv[1] * 2.0f) * 64.0f)));
                    const std::uint32_t uh = (qu * 2654435761u) ^ (qv * 2246822519u);
                    if ((uh & localUvMask) != 0u)
                    {
                        continue;
                    }
                    if (!seenPassUh)
                    {
                        firstPassUh = uh;
                        seenPassUh = true;
                    }
                    else if (uh != firstPassUh)
                    {
                        allSamePassUh = false;
                    }
                }
                if (faceAdded >= capThisFace)
                {
                    hitCapEarly = true;
                    break;
                }
                if (appendTransformedVert(f, fi, vi, uv))
                {
                    ++faceAdded;
                }
            }
            if (!hitCapEarly || localUvMask == 0u || allSamePassUh || localUvMask >= 4095u)
            {
                break;
            }
            // UV clustering caused this face to overflow capThisFace before reaching the end of its
            // vertex buffer (which would truncate later stacked shells in a single-face mesh).
            // Tighten localUvMask to a strict subset of the shared UV bins so shells remain aligned.
            localUvMask = (localUvMask << 1u) | 1u;
        }
        // Whole-face uniform fallback for collapsed/constant-UV or extreme UV-skewed large faces:
        // spans the ENTIRE [0, f.vertexCount) range via exact rational indexing (no floor-division
        // tail truncation) so all stacked layers inside a single-face or multi-face mesh are sampled.
        const std::uint32_t minExpected = std::min<std::uint32_t>(capThisFace, 16u);
        if (uvThinMask != 0u && (hitCapEarly || faceAdded < minExpected))
        {
            verts.resize(faceStartIdx[fi]);
            faceAdded = 0u;
            const std::uint32_t targetSamples = std::min<std::uint32_t>(f.vertexCount, capThisFace);
            for (std::uint32_t s = 0u; s < targetSamples; ++s)
            {
                const std::uint32_t vi = static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(s) * static_cast<std::uint64_t>(f.vertexCount)) /
                    static_cast<std::uint64_t>(targetSamples));
                float uv[2]{};
                if (!detail::readFiniteFloat2(f.uvs, f.uvStrideBytes, vi, uv))
                {
                    continue;
                }
                if (appendTransformedVert(f, fi, vi, uv))
                {
                    ++faceAdded;
                }
            }
        }
        faceSampleCount[fi] = faceAdded;
    }

    if (verts.size() < 24u)
    {
        return out;
    }

    for (const auto& v : verts)
    {
        minX = std::min(minX, v.px);
        minY = std::min(minY, v.py);
        minZ = std::min(minZ, v.pz);
        maxX = std::max(maxX, v.px);
        maxY = std::max(maxY, v.py);
        maxZ = std::max(maxZ, v.pz);
    }

    const float dxB = maxX - minX;
    const float dyB = maxY - minY;
    const float dzB = maxZ - minZ;
    const float meshExtent = std::sqrt(dxB * dxB + dyB * dyB + dzB * dzB);
    out.meshExtentM = meshExtent;
    if (meshExtent < 0.02f || !std::isfinite(meshExtent))
    {
        for (std::size_t fi = 0u; fi < trackedCount; ++fi)
        {
            if (faces[fi].isAlphaCandidate && faces[fi].scoreAnchors)
            {
                out.faces[fi].rejectReason = FurShellRejectReason::SmallExtent;
                out.faces[fi].diagMeshExtentM = std::isfinite(meshExtent) ? meshExtent : 0.0f;
            }
        }
        return out;
    }

    const float maxThicknessM = std::min(kMaxStackThicknessM, kMaxRelativeThicknessFrac * meshExtent);
    if (maxThicknessM <= kMinStackThicknessM)
    {
        for (std::size_t fi = 0u; fi < trackedCount; ++fi)
        {
            if (faces[fi].isAlphaCandidate && faces[fi].scoreAnchors)
            {
                out.faces[fi].rejectReason = FurShellRejectReason::SmallExtent;
                out.faces[fi].diagMeshExtentM = meshExtent;
            }
        }
        return out;
    }

    // Build flat chaining 3D spatial hash table (1 allocation for heads + 1 for next pointers).
    // Insert in pseudorandom permutation order (bijection mod nextPow2) so dense buckets never
    // bias toward only the outermost shell if a very dense region approaches the chain guard.
    const float cellSize = std::clamp(maxThicknessM * 1.15f, 0.006f, 0.042f);
    const float invCell = 1.0f / cellSize;
    std::uint32_t tableSize = 1024u;
    while (tableSize < verts.size() * 2u && tableSize < 65536u)
    {
        tableSize <<= 1u;
    }
    const std::uint32_t tableMask = tableSize - 1u;
    std::vector<std::int32_t> bucketHead(tableSize, -1);
    std::vector<std::int32_t> nextVert(verts.size(), -1);
    std::uint32_t permPow2 = 1u;
    while (permPow2 < verts.size())
    {
        permPow2 <<= 1u;
    }
    const std::uint32_t permMask = permPow2 - 1u;
    std::uint32_t permCur = 0u;
    for (std::uint32_t stepIdx = 0u; stepIdx < permPow2; ++stepIdx)
    {
        permCur = (permCur + 2654435761u) & permMask;
        if (permCur >= verts.size())
        {
            continue;
        }
        const std::size_t vi = static_cast<std::size_t>(permCur);
        const auto& v = verts[vi];
        const auto ix = static_cast<std::int32_t>(std::floor((v.px - minX) * invCell));
        const auto iy = static_cast<std::int32_t>(std::floor((v.py - minY) * invCell));
        const auto iz = static_cast<std::int32_t>(std::floor((v.pz - minZ) * invCell));
        const std::uint32_t b = detail::hashCell3(ix, iy, iz, tableMask);
        nextVert[vi] = bucketHead[b];
        bucketHead[b] = static_cast<std::int32_t>(vi);
    }

    // UV-seam deduplication epsilon strictly bounded to [0.08 mm, 0.12 mm] so fine-knit
    // mohair/angora shells spaced 0.20..0.40 mm apart are never merged into fewer layers.
    const float dedupEps = std::clamp(0.003f * maxThicknessM, kMinStepThicknessM, 0.00012f);
    const float maxTangentialCap = std::min(0.035f, 0.08f * meshExtent);

    std::vector<detail::LayerCandidate> candidates;
    candidates.reserve(32u);
    std::vector<detail::LayerCandidate> layers;
    layers.reserve(16u);
    std::vector<float> stepBuf;
    stepBuf.reserve(16u);

    auto evaluateAnchor = [&](std::uint32_t anchorIdx) noexcept -> detail::AnchorEvalResult
    {
        detail::AnchorEvalResult res{};
        const auto& a = verts[anchorIdx];
        const auto ax = static_cast<std::int32_t>(std::floor((a.px - minX) * invCell));
        const auto ay = static_cast<std::int32_t>(std::floor((a.py - minY) * invCell));
        const auto az = static_cast<std::int32_t>(std::floor((a.pz - minZ) * invCell));
        const float aAtlasU = detail::fracPos(a.u * 2.0f);
        const float aAtlasV = detail::fracPos(a.v * 2.0f);

        candidates.clear();
        candidates.push_back(detail::LayerCandidate{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, a.isAlpha});

        for (std::int32_t dz = -1; dz <= 1; ++dz)
        {
            for (std::int32_t dy = -1; dy <= 1; ++dy)
            {
                for (std::int32_t dx = -1; dx <= 1; ++dx)
                {
                    const std::uint32_t b = detail::hashCell3(ax + dx, ay + dy, az + dz, tableMask);
                    std::uint32_t chainGuard = 0u;
                    for (std::int32_t qi = bucketHead[b]; qi >= 0 && chainGuard < 512u; qi = nextVert[static_cast<std::size_t>(qi)], ++chainGuard)
                    {
                        if (static_cast<std::uint32_t>(qi) == anchorIdx)
                        {
                            continue;
                        }
                        const auto& q = verts[static_cast<std::size_t>(qi)];
                        const float nDot = a.nx * q.nx + a.ny * q.ny + a.nz * q.nz;
                        if (nDot <= kMinNormalDot)
                        {
                            continue;
                        }
                        const float dpx = q.px - a.px;
                        const float dpy = q.py - a.py;
                        const float dpz = q.pz - a.pz;
                        const float d = dpx * a.nx + dpy * a.ny + dpz * a.nz;
                        const float absD = std::fabs(d);
                        if (absD > maxThicknessM * 1.05f)
                        {
                            continue;
                        }
                        const float tx = dpx - d * a.nx;
                        const float ty = dpy - d * a.ny;
                        const float tz = dpz - d * a.nz;
                        const float tDistSq = tx * tx + ty * ty + tz * tz;

                        const float du = std::fabs(q.u - a.u);
                        const float dv = std::fabs(q.v - a.v);
                        const bool sameUv = (du < kSameUvTolerance && dv < kSameUvTolerance);
                        bool uvMatched = false;
                        float tLimit = 0.0f;
                        if (sameUv)
                        {
                            uvMatched = true;
                            tLimit = std::min(maxTangentialCap, std::max(0.004f, 1.65f * absD + 0.0025f));
                        }
                        else if (nDot > kMinAtlasNormalDot)
                        {
                            const float qAtlasU = detail::fracPos(q.u * 2.0f);
                            const float qAtlasV = detail::fracPos(q.v * 2.0f);
                            if (detail::wrappedFracDelta(aAtlasU, qAtlasU) < kAtlasUvTolerance &&
                                detail::wrappedFracDelta(aAtlasV, qAtlasV) < kAtlasUvTolerance)
                            {
                                uvMatched = true;
                                tLimit = std::min(maxTangentialCap, std::max(0.0025f, 0.55f * absD + 0.0015f));
                            }
                            else if (nDot > 0.965f && absD >= kMinStepThicknessM)
                            {
                                // Per-shell UV offset (anti-moire shift) or arbitrary 1x4 / 4x4 UV atlas:
                                // require near-collinear normal extrusion while tolerating curved garment drift.
                                uvMatched = true;
                                tLimit = std::min(0.0022f, 0.25f * absD + 0.0006f);
                            }
                        }
                        if (!uvMatched || tDistSq > tLimit * tLimit)
                        {
                            continue;
                        }
                        candidates.push_back(detail::LayerCandidate{d, tx, ty, tz, tDistSq, q.isAlpha});
                    }
                }
            }
        }

        if (candidates.size() < kMinShellLayers)
        {
            res.failReason = FurShellRejectReason::FewLayers;
            res.seenLayers = static_cast<std::uint8_t>(std::min<std::size_t>(candidates.size(), 255u));
            return res;
        }

        std::sort(
            candidates.begin(),
            candidates.end(),
            [](const detail::LayerCandidate& lhs, const detail::LayerCandidate& rhs) noexcept {
                return lhs.d < rhs.d;
            });

        // Merge coincident seam vertices into distinct shell layers, keeping the tightest tangential match per layer.
        layers.clear();
        for (const auto& c : candidates)
        {
            if (!layers.empty() && (c.d - layers.back().d) < dedupEps)
            {
                if (c.tDistSq < layers.back().tDistSq)
                {
                    const std::uint8_t combinedAlpha = std::min(layers.back().isAlpha, c.isAlpha);
                    layers.back() = c;
                    layers.back().isAlpha = combinedAlpha;
                }
                else if (c.isAlpha == 0u)
                {
                    layers.back().isAlpha = 0u;
                }
            }
            else
            {
                layers.push_back(c);
            }
        }

        res.seenLayers = static_cast<std::uint8_t>(std::min<std::size_t>(layers.size(), 255u));
        if (layers.size() >= 2u)
        {
            res.seenSpanM = layers.back().d - layers.front().d;
        }
        if (layers.size() < kMinShellLayers)
        {
            res.failReason = FurShellRejectReason::FewLayers;
            return res;
        }

        // Trim any spurious outlier far from the anchor's contiguous stack if total span exceeds maxThicknessM.
        // Keep the tightest contiguous run of layers containing the anchor (d == 0) within maxThicknessM.
        std::size_t bestStart = 0u;
        std::size_t bestEnd = 0u;
        for (std::size_t s = 0u; s < layers.size(); ++s)
        {
            if (layers[s].d > 1e-5f)
            {
                break;
            }
            for (std::size_t e = s + 1u; e < layers.size(); ++e)
            {
                if (layers[e].d < -1e-5f)
                {
                    continue;
                }
                const float span = layers[e].d - layers[s].d;
                if (span > maxThicknessM)
                {
                    break;
                }
                if ((e - s) > (bestEnd - bestStart))
                {
                    bestStart = s;
                    bestEnd = e;
                }
            }
        }

        const std::size_t runLen = (bestEnd >= bestStart) ? (bestEnd - bestStart + 1u) : 0u;
        if (runLen < kMinShellLayers)
        {
            res.failReason = (layers.size() >= kMinShellLayers && res.seenSpanM > maxThicknessM)
                ? FurShellRejectReason::ThicknessRange
                : FurShellRejectReason::FewLayers;
            return res;
        }

        const float totalH = layers[bestEnd].d - layers[bestStart].d;
        res.seenSpanM = totalH;
        res.seenLayers = static_cast<std::uint8_t>(std::min<std::size_t>(runLen, 255u));
        if (totalH < kMinStackThicknessM || totalH > maxThicknessM)
        {
            res.failReason = FurShellRejectReason::ThicknessRange;
            return res;
        }

        // Verify monotonic step spacing between consecutive shells (allowing graded inner->outer fluff).
        stepBuf.clear();
        float minStep = 1e30f;
        float maxStep = 0.0f;
        for (std::size_t k = bestStart; k < bestEnd; ++k)
        {
            const float st = layers[k + 1u].d - layers[k].d;
            if (st < kMinStepThicknessM)
            {
                res.failReason = FurShellRejectReason::StepUniformity;
                return res;
            }
            stepBuf.push_back(st);
            minStep = std::min(minStep, st);
            maxStep = std::max(maxStep, st);
        }
        const float medStep = detail::computeMedianFloat(stepBuf);
        if (medStep <= 1e-6f)
        {
            res.failReason = FurShellRejectReason::StepUniformity;
            return res;
        }
        if (runLen == 3u)
        {
            if (maxStep > minStep * 4.0f)
            {
                res.failReason = FurShellRejectReason::StepUniformity;
                return res;
            }
        }
        else
        {
            if (maxStep > medStep * 4.0f || minStep < medStep * 0.15f)
            {
                res.failReason = FurShellRejectReason::StepUniformity;
                return res;
            }
        }

        // Comb vector P_outer - P_inner (normal lift + tangential comb drift).
        const auto& innerL = layers[bestStart];
        const auto& outerL = layers[bestEnd];
        const float combNormal = outerL.d - innerL.d;
        const float combTx = outerL.tx - innerL.tx;
        const float combTy = outerL.ty - innerL.ty;
        const float combTz = outerL.tz - innerL.tz;

        // Check comb monotonicity when significant tangential combing is present.
        const float combTLenSq = combTx * combTx + combTy * combTy + combTz * combTz;
        if (combTLenSq > 1e-6f && runLen >= 4u)
        {
            float prevProj = -1e9f;
            const float invCombTLen = 1.0f / std::sqrt(combTLenSq);
            const float ux = combTx * invCombTLen;
            const float uy = combTy * invCombTLen;
            const float uz = combTz * invCombTLen;
            const float tol = 0.002f + 0.15f * std::sqrt(combTLenSq);
            for (std::size_t k = bestStart; k <= bestEnd; ++k)
            {
                const float proj = (layers[k].tx - innerL.tx) * ux +
                                   (layers[k].ty - innerL.ty) * uy +
                                   (layers[k].tz - innerL.tz) * uz;
                if (proj + tol < prevProj)
                {
                    res.failReason = FurShellRejectReason::CombNonMonotone;
                    return res;
                }
                prevProj = std::max(prevProj, proj);
            }
        }

        float nextUpD = 0.0f;
        for (std::size_t k = bestStart; k <= bestEnd; ++k)
        {
            if (layers[k].d > dedupEps)
            {
                nextUpD = layers[k].d;
                break;
            }
        }
        res.matched = true;
        res.shellCount = static_cast<std::uint8_t>(std::min<std::size_t>(runLen, 255u));
        res.hasOpaqueCore = (innerL.isAlpha == 0u);
        res.isOutermost = (nextUpD <= 0.0f);
        res.thicknessM = totalH;
        res.relH = std::clamp((0.0f - innerL.d) / std::max(totalH, 1e-6f), 0.0f, 1.0f);
        res.nextUpStepM = nextUpD;
        res.combX = a.nx * combNormal + combTx;
        res.combY = a.ny * combNormal + combTy;
        res.combZ = a.nz * combNormal + combTz;
        return res;
    };

    std::vector<float> matchedH;
    std::vector<float> matchedRelH;
    std::vector<float> matchedNextStepM;
    std::vector<std::uint8_t> matchedShellCounts;
    matchedH.reserve(256u);
    matchedRelH.reserve(256u);
    matchedNextStepM.reserve(256u);
    matchedShellCounts.reserve(256u);

    for (std::size_t fi = 0u; fi < trackedCount; ++fi)
    {
        if (!faces[fi].isAlphaCandidate || !faces[fi].scoreAnchors || faceSampleCount[fi] < 8u)
        {
            continue;
        }
        const std::uint32_t fStart = faceStartIdx[fi];
        const std::uint32_t fCnt = faceSampleCount[fi];
        constexpr std::uint32_t kMaxAnchorsPerFace = 192u;
        const std::uint32_t step = std::max<std::uint32_t>(1u, fCnt / kMaxAnchorsPerFace);

        matchedH.clear();
        matchedRelH.clear();
        matchedNextStepM.clear();
        matchedShellCounts.clear();
        std::uint32_t tested = 0u;
        std::uint32_t opaqueCoreVotes = 0u;
        std::uint32_t outermostVotes = 0u;
        double combSumX = 0.0, combSumY = 0.0, combSumZ = 0.0;
        std::array<std::uint32_t, 8u> failHist{};
        std::uint8_t faceMaxLayers = 1u;
        float faceBestSpanM = 0.0f;

        for (std::uint32_t off = 0u; off < fCnt; off += step)
        {
            ++tested;
            const detail::AnchorEvalResult aRes = evaluateAnchor(fStart + off);
            if (aRes.seenLayers > faceMaxLayers)
            {
                faceMaxLayers = aRes.seenLayers;
                faceBestSpanM = aRes.seenSpanM;
            }
            else if (aRes.seenLayers == faceMaxLayers && aRes.seenSpanM > faceBestSpanM)
            {
                faceBestSpanM = aRes.seenSpanM;
            }
            if (aRes.matched)
            {
                matchedH.push_back(aRes.thicknessM);
                matchedRelH.push_back(aRes.relH);
                if (aRes.nextUpStepM > 0.0f)
                {
                    matchedNextStepM.push_back(aRes.nextUpStepM);
                }
                matchedShellCounts.push_back(aRes.shellCount);
                if (aRes.hasOpaqueCore)
                {
                    ++opaqueCoreVotes;
                }
                if (aRes.isOutermost)
                {
                    ++outermostVotes;
                }
                combSumX += static_cast<double>(aRes.combX);
                combSumY += static_cast<double>(aRes.combY);
                combSumZ += static_cast<double>(aRes.combZ);
            }
            else
            {
                const auto rIdx = static_cast<std::size_t>(aRes.failReason);
                if (rIdx < failHist.size())
                {
                    ++failHist[rIdx];
                }
            }
        }

        const std::uint32_t matched = static_cast<std::uint32_t>(matchedH.size());
        const float ratio = (tested > 0u) ? (static_cast<float>(matched) / static_cast<float>(tested)) : 0.0f;
        const std::uint32_t minReq = (tested < 16u) ? 6u : kMinMatchedAnchors;
        auto& fr = out.faces[fi];
        fr.diagMaxLayers = faceMaxLayers;
        fr.diagBestThicknessM = faceBestSpanM;
        fr.diagMeshExtentM = meshExtent;
        if (matched >= minReq && ratio >= kMinMatchRatio)
        {
            const float medH = detail::computeMedianFloat(matchedH);
            const std::uint8_t medLayers = detail::computeMedianU8(matchedShellCounts);
            fr.isFurShell = true;
            fr.tier = classifyFurShellTier(medH);
            fr.shellCount = medLayers;
            fr.hasOpaqueCore = (opaqueCoreVotes * 2u >= matched);
            fr.isOutermostFace = (outermostVotes * 2u >= matched);
            fr.medianThicknessM = medH;
            fr.confidence = ratio;
            fr.medianRelH = detail::computeMedianFloat(matchedRelH);
            fr.medianNextStepM = !matchedNextStepM.empty() ? detail::computeMedianFloat(matchedNextStepM) : 0.0f;
            const double invM = 1.0 / static_cast<double>(matched);
            fr.avgCombOffset = {
                static_cast<float>(combSumX * invM),
                static_cast<float>(combSumY * invM),
                static_cast<float>(combSumZ * invM)};
            fr.rejectReason = FurShellRejectReason::None;
            out.anyFurShell = true;
        }
        else
        {
            fr.confidence = ratio;
            if (matched > 0u && ratio < kMinMatchRatio)
            {
                fr.rejectReason = FurShellRejectReason::LowMatchRatio;
                fr.diagBestThicknessM = detail::computeMedianFloat(matchedH);
            }
            else
            {
                FurShellRejectReason dom = FurShellRejectReason::FewLayers;
                std::uint32_t domCnt = 0u;
                // Prefer reporting geometric failures (ThicknessRange/StepUniformity/CombNonMonotone) if substantial.
                for (std::uint8_t r = 3u; r <= 6u; ++r)
                {
                    if (failHist[r] > domCnt)
                    {
                        domCnt = failHist[r];
                        dom = static_cast<FurShellRejectReason>(r);
                    }
                }
                fr.rejectReason = dom;
            }
        }
    }

    return out;
}

// Convenience helper for single-slice VBO analysis in firedodo_d3d12_scene_drawinfo_batch.cpp.
// First analyzes [vStart, vStart + vCount); if < 3 layers are present inside the slice alone and
// the enclosing VBO is <= 262144 vertices, also checks neighboring vertices in the same VBO that
// fall inside the slice's meter-space AABB + 35 mm pad to detect multi-face stacked shells in a shared VBO.
inline FurShellFaceResult analyzeFurShellVboSlice(
    const void* posBase,
    std::size_t posStrideBytes,
    const void* normBase,
    std::size_t normStrideBytes,
    const void* uvBase,
    std::size_t uvStrideBytes,
    std::uint32_t totalVbVerts,
    std::uint32_t vStart,
    std::uint32_t vCount,
    const Affine3x4& toMeters = Affine3x4::identity(),
    bool allowMultiFaceScan = true) noexcept
{
    FurShellFaceResult none{};
    if (!posBase || !normBase || !uvBase || vCount < 8u || vStart + vCount > totalVbVerts)
    {
        return none;
    }

    const auto* posBytes = static_cast<const std::uint8_t*>(posBase);
    const auto* normBytes = static_cast<const std::uint8_t*>(normBase);
    const auto* uvBytes = static_cast<const std::uint8_t*>(uvBase);

    FaceGeometryView sliceView{};
    sliceView.positions = posBytes + vStart * posStrideBytes;
    sliceView.normals = normBytes + vStart * normStrideBytes;
    sliceView.uvs = uvBytes + vStart * uvStrideBytes;
    sliceView.posStrideBytes = posStrideBytes;
    sliceView.normStrideBytes = normStrideBytes;
    sliceView.uvStrideBytes = uvStrideBytes;
    sliceView.vertexCount = vCount;
    sliceView.faceId = 0u;
    sliceView.isAlphaCandidate = true;
    sliceView.scoreAnchors = true;

    const FurShellMeshAnalysis direct = analyzeFurShellMesh(&sliceView, 1u, toMeters);
    if (direct.faces[0].isFurShell)
    {
        return direct.faces[0];
    }

    // Multi-face shell fallback inside the same VBO (common on rigged Animesh & multi-face clothes).
    if (!allowMultiFaceScan || totalVbVerts <= vCount || totalVbVerts > 262144u)
    {
        return direct.faces[0];
    }

    auto toMeterPoint = [&](const float p[3], float outM[3]) noexcept -> bool
    {
        if (toMeters.isIdentity)
        {
            outM[0] = p[0];
            outM[1] = p[1];
            outM[2] = p[2];
            return true;
        }
        outM[0] = toMeters.m[0] * p[0] + toMeters.m[1] * p[1] + toMeters.m[2] * p[2] + toMeters.m[3];
        outM[1] = toMeters.m[4] * p[0] + toMeters.m[5] * p[1] + toMeters.m[6] * p[2] + toMeters.m[7];
        outM[2] = toMeters.m[8] * p[0] + toMeters.m[9] * p[1] + toMeters.m[10] * p[2] + toMeters.m[11];
        return std::isfinite(outM[0]) && std::isfinite(outM[1]) && std::isfinite(outM[2]);
    };

    // Build AABB in meter space so rotated, sheared, or heavily anisotropic toMeters matrices
    // always receive exact 35 mm isotropic padding in every world direction.
    float minX = 1e30f, minY = 1e30f, minZ = 1e30f;
    float maxX = -1e30f, maxY = -1e30f, maxZ = -1e30f;
    for (std::uint32_t i = 0u; i < vCount; ++i)
    {
        float p[3]{}, mp[3]{};
        if (!detail::readFiniteFloat3(sliceView.positions, posStrideBytes, i, p) ||
            !toMeterPoint(p, mp))
        {
            continue;
        }
        minX = std::min(minX, mp[0]);
        minY = std::min(minY, mp[1]);
        minZ = std::min(minZ, mp[2]);
        maxX = std::max(maxX, mp[0]);
        maxY = std::max(maxY, mp[1]);
        maxZ = std::max(maxZ, mp[2]);
    }
    if (minX > maxX)
    {
        return none;
    }
    constexpr float kMeterPad = 0.040f;
    minX -= kMeterPad; minY -= kMeterPad; minZ -= kMeterPad;
    maxX += kMeterPad; maxY += kMeterPad; maxZ += kMeterPad;

    std::vector<std::array<float, 3>> ctxPos;
    std::vector<std::array<float, 3>> ctxNorm;
    std::vector<std::array<float, 2>> ctxUv;
    const std::size_t maxExtra = std::min<std::size_t>(totalVbVerts - vCount, 65536u);
    ctxPos.reserve(std::min<std::size_t>(maxExtra, 8192u));
    ctxNorm.reserve(std::min<std::size_t>(maxExtra, 8192u));
    ctxUv.reserve(std::min<std::size_t>(maxExtra, 8192u));

    for (std::uint32_t vi = 0u; vi < totalVbVerts; ++vi)
    {
        if (vi >= vStart && vi < vStart + vCount)
        {
            continue;
        }
        float p[3]{}, mp[3]{};
        if (!detail::readFiniteFloat3(posBase, posStrideBytes, vi, p) ||
            !toMeterPoint(p, mp))
        {
            continue;
        }
        if (mp[0] < minX || mp[0] > maxX || mp[1] < minY || mp[1] > maxY || mp[2] < minZ || mp[2] > maxZ)
        {
            continue;
        }
        float n[3]{}, uv[2]{};
        if (!detail::readFiniteFloat3(normBase, normStrideBytes, vi, n) ||
            !detail::readFiniteFloat2(uvBase, uvStrideBytes, vi, uv))
        {
            continue;
        }
        ctxPos.push_back({p[0], p[1], p[2]});
        ctxNorm.push_back({n[0], n[1], n[2]});
        ctxUv.push_back({uv[0], uv[1]});
        if (ctxPos.size() >= maxExtra)
        {
            break;
        }
    }
    if (ctxPos.size() < 8u)
    {
        return direct.faces[0];
    }

    FaceGeometryView views[2]{};
    views[0] = sliceView;
    views[1].positions = ctxPos.data();
    views[1].normals = ctxNorm.data();
    views[1].uvs = ctxUv.data();
    views[1].posStrideBytes = sizeof(std::array<float, 3>);
    views[1].normStrideBytes = sizeof(std::array<float, 3>);
    views[1].uvStrideBytes = sizeof(std::array<float, 2>);
    views[1].vertexCount = static_cast<std::uint32_t>(ctxPos.size());
    views[1].faceId = 1u;
    views[1].isAlphaCandidate = true; // sibling slices in a shared alpha VBO are alpha layers, not opaque core
    views[1].scoreAnchors = false;    // context layers only; we only score face 0 (our slice)

    const FurShellMeshAnalysis multi = analyzeFurShellMesh(views, 2u, toMeters);
    FurShellFaceResult outFace = multi.faces[0];
    if (outFace.isFurShell)
    {
        outFace.isMultiFaceVbo = true;
        return outFace;
    }
    if (direct.faces[0].diagMaxLayers > outFace.diagMaxLayers ||
        (direct.faces[0].diagMaxLayers == outFace.diagMaxLayers && direct.faces[0].confidence > outFace.confidence))
    {
        return direct.faces[0];
    }
    return outFace;
}

// Fixed-capacity O(1) cache (zero dynamic map node churn) for caching mesh/VBO analysis results.
template <typename ValueT, std::size_t kSlotCount = 2048u>
class FixedFurShellCache
{
    static_assert((kSlotCount & (kSlotCount - 1u)) == 0u, "kSlotCount must be power of two");

public:
    struct Slot
    {
        std::uint64_t key = 0u;
        ValueT value{};
    };

    const ValueT* find(std::uint64_t key) const noexcept
    {
        if (key == 0u)
        {
            return nullptr;
        }
        const std::size_t idx = static_cast<std::size_t>(mixKey(key) & (kSlotCount - 1u));
        const Slot& s = mSlots[idx];
        return (s.key == key) ? &s.value : nullptr;
    }

    void store(std::uint64_t key, const ValueT& val) noexcept
    {
        if (key == 0u)
        {
            return;
        }
        const std::size_t idx = static_cast<std::size_t>(mixKey(key) & (kSlotCount - 1u));
        mSlots[idx].key = key;
        mSlots[idx].value = val;
    }

    void clear() noexcept
    {
        for (auto& s : mSlots)
        {
            s.key = 0u;
        }
    }

private:
    static constexpr std::uint64_t mixKey(std::uint64_t x) noexcept
    {
        x ^= x >> 33u;
        x *= 0xff51afd7ed558ccdULL;
        x ^= x >> 33u;
        x *= 0xc4ceb9fe1a85ec53ULL;
        x ^= x >> 33u;
        return x;
    }

    std::array<Slot, kSlotCount> mSlots{};
};

// ============================================================================
// Fas 3: GPU Shell-Collapse + Instanced Micro-Shells with Hashed Alpha & Comb
// ============================================================================
inline constexpr std::uint32_t kMaxFurUpsampleDrawsPerFrame = 64u;
inline constexpr float kFurUpsampleMaxDistM                 = 8.0f;
inline constexpr float kFurUpsampleMinConfidence            = kMinMatchRatio;
inline constexpr std::uint32_t kMaxFurCollapseVerts         = 131072u;

// Auto-gating: instanced Hashed-Alpha Fur Shells require FurFluff + RenderFurShellUpsample
// AND an active temporal AA / DLSS pass (Native TAA, DLSS SR/DLAA, or DLSS-RR) so sub-pixel
// tapered fibers integrate smoothly with zero dithering noise; otherwise falls back to Fas 2.
constexpr bool evaluateFurShellUpsampleActive(
    bool furFluffEnabled,
    bool furShellUpsampleEnabled,
    bool nativeTaaActive,
    std::uint32_t dlssMode,
    bool dlssRayReconstruction) noexcept
{
    return furFluffEnabled && furShellUpsampleEnabled &&
           (nativeTaaActive || (dlssMode != 0u) || dlssRayReconstruction);
}

// Distance-adaptive shell count N for Phase 3 instanced micro-shells:
//   < 2.0 m   : 16 shells (portrait / extreme close-up collar & silhouette)
//   2.0..4.5m : 10 shells (normal avatar & Animesh viewing)
//   4.5..8.0m :  6 shells (mid-range before seamless Fas 2 fallback)
//   > 8.0 m   :  0 (falls back cleanly to Fas 2)
constexpr std::uint32_t computeFurUpsampleShellCount(
    float camDistM,
    std::uint32_t authoredShellCount,
    bool isCollapsedSingleFace) noexcept
{
    if (!(camDistM >= 0.0f) || camDistM > kFurUpsampleMaxDistM)
    {
        return 0u;
    }
    const std::uint32_t targetTotal =
        (camDistM < 2.0f) ? 16u :
        ((camDistM < 4.5f) ? 10u : 6u);
    if (isCollapsedSingleFace)
    {
        return targetTotal;
    }
    // Multi-face stacked shells: each alpha face keeps its own authored texture/tint
    // and bridges its local inter-shell gap with subN micro-shells (K * subN ~= targetTotal).
    const std::uint32_t k = std::clamp<std::uint32_t>(authoredShellCount, 3u, 12u);
    const std::uint32_t subN = (targetTotal + k - 1u) / k;
    return std::clamp<std::uint32_t>(subN, 2u, 6u);
}

// 16-byte GPU per-vertex comb record (matches StructuredBuffer<float4> in HLSL):
//   w > 0 : rigged GPU-skinned tangent-frame mode -> (x=cT, y=cB, z=cN, w=localThicknessM)
//   w < 0 : static/rigid object-local comb mode   -> (x=dx, y=dy, z=dz, w=-localThicknessM)
//   w == 0: solid 1-layer non-extruded vertex (e.g. ribbed collar/cuff -> drawn once at shellIdx == 0)
struct FurShellCombVertex
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};
static_assert(sizeof(FurShellCombVertex) == 16u, "FurShellCombVertex must be 16B float4");

struct FurShellCollapseData
{
    bool isValid = false;
    bool isCollapsedSingleFace = false; // true: duplicate outer shells stripped -> use collapsedIndices
    std::uint8_t authoredShellCount = 0u;
    FurShellTier tier = FurShellTier::FineKnit;
    float medianThicknessM = 0.0f;
    float hStart = 0.0f;
    float hEnd = 1.0f;
    std::uint32_t sourceVertexCount = 0u;
    // 0-based local indices (same baseVertex space as original draw) for single-face collapsed base shell.
    std::vector<std::uint32_t> collapsedIndices;
    // Per-vertex comb data (size == sourceVertexCount when per-vertex comb is available; empty -> uniform N extrusion).
    std::vector<FurShellCombVertex> perVertexComb;
};

namespace detail
{
    inline std::uint32_t readIndexElem(const void* base, std::size_t strideBytes, std::uint32_t idx) noexcept
    {
        const auto* p = static_cast<const std::uint8_t*>(base) + static_cast<std::size_t>(idx) * strideBytes;
        if (strideBytes == 2u)
        {
            std::uint16_t v = 0u;
            std::copy_n(p, 2u, reinterpret_cast<std::uint8_t*>(&v));
            return static_cast<std::uint32_t>(v);
        }
        std::uint32_t v = 0u;
        std::copy_n(p, 4u, reinterpret_cast<std::uint8_t*>(&v));
        return v;
    }

    // Smooth per-vertex tangent frame matching CSSkinnedTangentAccumMain + CSSkinnedTangentFinalizeMain
    // in firedodo_d3d12_shaders_cull_skin.cpp so rigged tangent-space comb vectors (cT, cB, cN) rotate
    // 1:1 with GPU-skinned smooth tangents packed in gPrevSkinnedPos[].w.
    inline void computeSmoothBindTangents(
        const std::vector<std::array<float, 3>>& posM,
        const std::vector<std::array<float, 3>>& normM,
        const std::vector<std::array<float, 2>>& uv,
        const std::vector<std::uint32_t>& triIndices,
        std::vector<std::array<float, 4>>& outTangents) noexcept
    {
        const std::size_t vCount = posM.size();
        outTangents.assign(vCount, {0.0f, 0.0f, 0.0f, 0.0f});
        if (vCount == 0u || triIndices.size() < 3u)
        {
            return;
        }
        std::vector<std::array<double, 4>> acc(vCount, {0.0, 0.0, 0.0, 0.0});
        const std::size_t triCount = triIndices.size() / 3u;
        for (std::size_t ti = 0u; ti < triCount; ++ti)
        {
            const std::uint32_t i0 = triIndices[ti * 3u + 0u];
            const std::uint32_t i1 = triIndices[ti * 3u + 1u];
            const std::uint32_t i2 = triIndices[ti * 3u + 2u];
            if (i0 >= vCount || i1 >= vCount || i2 >= vCount)
            {
                continue;
            }
            const auto& p0 = posM[i0];
            const auto& p1 = posM[i1];
            const auto& p2 = posM[i2];
            const float e1x = p1[0] - p0[0], e1y = p1[1] - p0[1], e1z = p1[2] - p0[2];
            const float e2x = p2[0] - p0[0], e2y = p2[1] - p0[1], e2z = p2[2] - p0[2];
            const float d1u = uv[i1][0] - uv[i0][0], d1v = uv[i1][1] - uv[i0][1];
            const float d2u = uv[i2][0] - uv[i0][0], d2v = uv[i2][1] - uv[i0][1];
            const float det = d1u * d2v - d2u * d1v;
            const float fnx = e1y * e2z - e1z * e2y;
            const float fny = e1z * e2x - e1x * e2z;
            const float fnz = e1x * e2y - e1y * e2x;
            const float area2Sq = fnx * fnx + fny * fny + fnz * fnz;
            if (std::fabs(det) <= 1e-12f || area2Sq <= 1e-16f || !std::isfinite(det) || !std::isfinite(area2Sq))
            {
                continue;
            }
            const float invDet = 1.0f / det;
            const float ttx = (e1x * d2v - e2x * d1v) * invDet;
            const float tty = (e1y * d2v - e2y * d1v) * invDet;
            const float ttz = (e1z * d2v - e2z * d1v) * invDet;
            const float btx = (e2x * d1u - e1x * d2u) * invDet;
            const float bty = (e2y * d1u - e1y * d2u) * invDet;
            const float btz = (e2z * d1u - e1z * d2u) * invDet;
            const float tLenSq = ttx * ttx + tty * tty + ttz * ttz;
            if (tLenSq <= 1e-12f || !std::isfinite(tLenSq))
            {
                continue;
            }
            const float invTLen = 1.0f / std::sqrt(tLenSq);
            const float tux = ttx * invTLen, tuy = tty * invTLen, tuz = ttz * invTLen;
            const auto& n0 = normM[i0];
            const float fnDotN0 = fnx * n0[0] + fny * n0[1] + fnz * n0[2];
            const float rnx = (fnDotN0 < 0.0f) ? -fnx : fnx;
            const float rny = (fnDotN0 < 0.0f) ? -fny : fny;
            const float rnz = (fnDotN0 < 0.0f) ? -fnz : fnz;
            const float cx = rny * tuz - rnz * tuy;
            const float cy = rnz * tux - rnx * tuz;
            const float cz = rnx * tuy - rny * tux;
            const float signF = ((cx * btx + cy * bty + cz * btz) < 0.0f) ? -1.0f : 1.0f;
            const double w = static_cast<double>(std::clamp(std::sqrt(area2Sq) * 5000.0f, 0.25f, 16.0f));
            const std::uint32_t triV[3] = {i0, i1, i2};
            for (std::uint32_t vi : triV)
            {
                acc[vi][0] += static_cast<double>(tux) * w;
                acc[vi][1] += static_cast<double>(tuy) * w;
                acc[vi][2] += static_cast<double>(tuz) * w;
                acc[vi][3] += static_cast<double>(signF) * w;
            }
        }
        for (std::size_t vi = 0u; vi < vCount; ++vi)
        {
            const auto& n = normM[vi];
            float tx = static_cast<float>(acc[vi][0]);
            float ty = static_cast<float>(acc[vi][1]);
            float tz = static_cast<float>(acc[vi][2]);
            const float ndt = n[0] * tx + n[1] * ty + n[2] * tz;
            tx -= n[0] * ndt;
            ty -= n[1] * ndt;
            tz -= n[2] * ndt;
            const float tLenSq = tx * tx + ty * ty + tz * tz;
            if (tLenSq > 1e-8f && std::isfinite(tLenSq))
            {
                const float invT = 1.0f / std::sqrt(tLenSq);
                outTangents[vi] = {tx * invT, ty * invT, tz * invT, (acc[vi][3] >= 0.0) ? 1.0f : -1.0f};
            }
        }
    }
} // namespace detail

// Extracts Fas 3 GPU Shell-Collapse + per-vertex combOffset for a confirmed FurShell face/slice:
//  - Single-face stacked shells (all K shells merged in one slice): strips duplicate outer shell
//    triangles (Layers 1..K-1), keeps Layer-0 base fur triangles with exact per-vertex comb vector
//    (P_outer - P_inner), and keeps solid 1-layer collar/cuff triangles with w == 0 (drawn once at shellIdx == 0).
//  - Multi-face stacked shells (each shell is its own face with separate texture/tint): preserves
//    original face indices and computes exact layer span [hStart..hEnd] + per-vertex inter-shell comb step
//    when sibling context vertices are provided, or clean tier-calibrated fallback span otherwise.
inline FurShellCollapseData extractFurShellCollapse(
    const void* posBase,
    std::size_t posStrideBytes,
    const void* normBase,
    std::size_t normStrideBytes,
    const void* uvBase,
    std::size_t uvStrideBytes,
    std::uint32_t vCount,
    const void* indexBase,
    std::size_t indexStrideBytes,
    std::uint32_t indexCount,
    std::uint32_t indexVertexOffset,
    const Affine3x4& toMeters,
    bool isRiggedTangentSpace,
    const FurShellFaceResult& faceResult,
    const void* ctxPosBase = nullptr,
    std::size_t ctxPosStrideBytes = 12u,
    const void* ctxNormBase = nullptr,
    std::size_t ctxNormStrideBytes = 12u,
    const void* ctxUvBase = nullptr,
    std::size_t ctxUvStrideBytes = 8u,
    std::uint32_t ctxVertCount = 0u,
    const std::uint8_t* vertGroupIds = nullptr) noexcept
{
    FurShellCollapseData out{};
    if (!faceResult.isFurShell ||
        faceResult.confidence < kFurUpsampleMinConfidence ||
        !posBase || !normBase || !uvBase ||
        vCount < 8u || vCount > kMaxFurCollapseVerts ||
        !indexBase || (indexStrideBytes != 2u && indexStrideBytes != 4u) || indexCount < 3u)
    {
        return out;
    }

    float nm[9]{};
    detail::computeNormalMatrix3x3(toMeters, nm);

    std::vector<std::array<float, 3>> rawPos(vCount, {0.0f, 0.0f, 0.0f});
    std::vector<std::array<float, 3>> posM(vCount, {0.0f, 0.0f, 0.0f});
    std::vector<std::array<float, 3>> normM(vCount, {0.0f, 0.0f, 1.0f});
    std::vector<std::array<float, 2>> uv(vCount, {0.0f, 0.0f});
    std::vector<std::uint8_t> validVert(vCount, 0u);

    float minX = 1e30f, minY = 1e30f, minZ = 1e30f;
    float maxX = -1e30f, maxY = -1e30f, maxZ = -1e30f;
    std::uint32_t validCount = 0u;

    auto transformPointNormal = [&](const float p[3], const float n[3], float outP[3], float outN[3]) noexcept -> bool {
        float px = p[0], py = p[1], pz = p[2];
        float nx = n[0], ny = n[1], nz = n[2];
        if (!toMeters.isIdentity)
        {
            px = toMeters.m[0] * p[0] + toMeters.m[1] * p[1] + toMeters.m[2] * p[2] + toMeters.m[3];
            py = toMeters.m[4] * p[0] + toMeters.m[5] * p[1] + toMeters.m[6] * p[2] + toMeters.m[7];
            pz = toMeters.m[8] * p[0] + toMeters.m[9] * p[1] + toMeters.m[10] * p[2] + toMeters.m[11];
            nx = nm[0] * n[0] + nm[1] * n[1] + nm[2] * n[2];
            ny = nm[3] * n[0] + nm[4] * n[1] + nm[5] * n[2];
            nz = nm[6] * n[0] + nm[7] * n[1] + nm[8] * n[2];
        }
        const float nLenSq = nx * nx + ny * ny + nz * nz;
        if (nLenSq <= 1e-10f || !std::isfinite(nLenSq) ||
            !std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
        {
            return false;
        }
        const float invN = 1.0f / std::sqrt(nLenSq);
        outP[0] = px; outP[1] = py; outP[2] = pz;
        outN[0] = nx * invN; outN[1] = ny * invN; outN[2] = nz * invN;
        return true;
    };

    for (std::uint32_t vi = 0u; vi < vCount; ++vi)
    {
        float p[3]{}, n[3]{}, u[2]{};
        if (!detail::readFiniteFloat3(posBase, posStrideBytes, vi, p) ||
            !detail::readFiniteFloat3(normBase, normStrideBytes, vi, n) ||
            !detail::readFiniteFloat2(uvBase, uvStrideBytes, vi, u))
        {
            continue;
        }
        float mp[3]{}, mn[3]{};
        if (!transformPointNormal(p, n, mp, mn))
        {
            continue;
        }
        rawPos[vi] = {p[0], p[1], p[2]};
        posM[vi] = {mp[0], mp[1], mp[2]};
        normM[vi] = {mn[0], mn[1], mn[2]};
        uv[vi] = {u[0], u[1]};
        validVert[vi] = 1u;
        ++validCount;
        minX = std::min(minX, mp[0]); minY = std::min(minY, mp[1]); minZ = std::min(minZ, mp[2]);
        maxX = std::max(maxX, mp[0]); maxY = std::max(maxY, mp[1]); maxZ = std::max(maxZ, mp[2]);
    }
    if (validCount < 8u || minX > maxX)
    {
        return out;
    }

    const float dxB = maxX - minX, dyB = maxY - minY, dzB = maxZ - minZ;
    const float meshExtent = std::sqrt(dxB * dxB + dyB * dyB + dzB * dzB);
    const float maxThicknessM = std::min(kMaxStackThicknessM, kMaxRelativeThicknessFrac * meshExtent);
    if (meshExtent < 0.02f || maxThicknessM <= kMinStackThicknessM)
    {
        return out;
    }

    const float cellSize = std::clamp(maxThicknessM * 1.15f, 0.006f, 0.042f);
    const float invCell = 1.0f / cellSize;
    std::uint32_t tableSize = 1024u;
    while (tableSize < static_cast<std::size_t>(vCount) * 2u && tableSize < 65536u)
    {
        tableSize <<= 1u;
    }
    const std::uint32_t tableMask = tableSize - 1u;
    std::vector<std::int32_t> bucketHead(tableSize, -1);
    std::vector<std::int32_t> nextVert(vCount, -1);
    std::uint32_t permPow2 = 1u;
    while (permPow2 < vCount)
    {
        permPow2 <<= 1u;
    }
    const std::uint32_t permMask = permPow2 - 1u;
    std::uint32_t permCur = 0u;
    for (std::uint32_t s = 0u; s < permPow2; ++s)
    {
        permCur = (permCur + 2654435761u) & permMask;
        if (permCur >= vCount || !validVert[permCur])
        {
            continue;
        }
        const auto& p = posM[permCur];
        const auto ix = static_cast<std::int32_t>(std::floor((p[0] - minX) * invCell));
        const auto iy = static_cast<std::int32_t>(std::floor((p[1] - minY) * invCell));
        const auto iz = static_cast<std::int32_t>(std::floor((p[2] - minZ) * invCell));
        const std::uint32_t b = detail::hashCell3(ix, iy, iz, tableMask);
        nextVert[permCur] = bucketHead[b];
        bucketHead[b] = static_cast<std::int32_t>(permCur);
    }

    const float dedupEps = std::clamp(0.003f * maxThicknessM, kMinStepThicknessM, 0.00012f);
    const float maxTangentialCap = std::min(0.035f, 0.08f * meshExtent);

    struct CollapseLayerCand
    {
        float d = 0.0f;
        float tx = 0.0f;
        float ty = 0.0f;
        float tz = 0.0f;
        float tDistSq = 0.0f;
        std::uint32_t vIdx = 0u;
    };

    std::vector<CollapseLayerCand> cands;
    cands.reserve(24u);
    std::vector<CollapseLayerCand> layers;
    layers.reserve(16u);

    // 0 = solid 1-layer vertex (e.g. ribbed collar), 1 = base fur shell (Layer 0), 2 = outer duplicate (strip)
    std::vector<std::uint8_t> vertRole(vCount, 0u);
    std::vector<std::array<float, 3>> vertCombM(vCount, {0.0f, 0.0f, 0.0f});
    std::vector<std::array<float, 3>> vertCombRaw(vCount, {0.0f, 0.0f, 0.0f});
    std::vector<float> vertLocalH(vCount, 0.0f);
    std::uint32_t baseFurVertCount = 0u;
    std::uint32_t outerDupVertCount = 0u;

    for (std::uint32_t vi = 0u; vi < vCount; ++vi)
    {
        if (!validVert[vi])
        {
            continue;
        }
        const auto& ap = posM[vi];
        const auto& an = normM[vi];
        const auto& auv = uv[vi];
        const auto ax = static_cast<std::int32_t>(std::floor((ap[0] - minX) * invCell));
        const auto ay = static_cast<std::int32_t>(std::floor((ap[1] - minY) * invCell));
        const auto az = static_cast<std::int32_t>(std::floor((ap[2] - minZ) * invCell));
        const float aAtlasU = detail::fracPos(auv[0] * 2.0f);
        const float aAtlasV = detail::fracPos(auv[1] * 2.0f);

        cands.clear();
        cands.push_back(CollapseLayerCand{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, vi});

        for (std::int32_t dz = -1; dz <= 1; ++dz)
        {
            for (std::int32_t dy = -1; dy <= 1; ++dy)
            {
                for (std::int32_t dx = -1; dx <= 1; ++dx)
                {
                    const std::uint32_t b = detail::hashCell3(ax + dx, ay + dy, az + dz, tableMask);
                    std::uint32_t chainGuard = 0u;
                    for (std::int32_t qi = bucketHead[b]; qi >= 0 && chainGuard < 512u; qi = nextVert[static_cast<std::size_t>(qi)], ++chainGuard)
                    {
                        const std::uint32_t qu = static_cast<std::uint32_t>(qi);
                        if (qu == vi)
                        {
                            continue;
                        }
                        if (vertGroupIds != nullptr && vertGroupIds[qu] != vertGroupIds[vi])
                        {
                            continue;
                        }
                        const auto& qn = normM[qu];
                        const float nDot = an[0] * qn[0] + an[1] * qn[1] + an[2] * qn[2];
                        if (nDot <= kMinNormalDot)
                        {
                            continue;
                        }
                        const auto& qp = posM[qu];
                        const float dpx = qp[0] - ap[0], dpy = qp[1] - ap[1], dpz = qp[2] - ap[2];
                        const float d = dpx * an[0] + dpy * an[1] + dpz * an[2];
                        const float absD = std::fabs(d);
                        if (absD > maxThicknessM * 1.05f)
                        {
                            continue;
                        }
                        const float tx = dpx - d * an[0];
                        const float ty = dpy - d * an[1];
                        const float tz = dpz - d * an[2];
                        const float tDistSq = tx * tx + ty * ty + tz * tz;

                        const auto& quv = uv[qu];
                        const bool sameUv = (std::fabs(quv[0] - auv[0]) < kSameUvTolerance &&
                                             std::fabs(quv[1] - auv[1]) < kSameUvTolerance);
                        bool uvMatched = false;
                        float tLimit = 0.0f;
                        if (sameUv)
                        {
                            uvMatched = true;
                            tLimit = std::min(maxTangentialCap, std::max(0.004f, 1.65f * absD + 0.0025f));
                        }
                        else if (nDot > kMinAtlasNormalDot)
                        {
                            const float qAtlasU = detail::fracPos(quv[0] * 2.0f);
                            const float qAtlasV = detail::fracPos(quv[1] * 2.0f);
                            if (detail::wrappedFracDelta(aAtlasU, qAtlasU) < kAtlasUvTolerance &&
                                detail::wrappedFracDelta(aAtlasV, qAtlasV) < kAtlasUvTolerance)
                            {
                                uvMatched = true;
                                tLimit = std::min(maxTangentialCap, std::max(0.0025f, 0.55f * absD + 0.0015f));
                            }
                            else if (nDot > 0.965f && absD >= kMinStepThicknessM)
                            {
                                uvMatched = true;
                                tLimit = std::min(0.0022f, 0.25f * absD + 0.0006f);
                            }
                        }
                        if (!uvMatched || tDistSq > tLimit * tLimit)
                        {
                            continue;
                        }
                        cands.push_back(CollapseLayerCand{d, tx, ty, tz, tDistSq, qu});
                    }
                }
            }
        }

        if (cands.size() < kMinShellLayers)
        {
            continue;
        }
        std::sort(cands.begin(), cands.end(), [](const CollapseLayerCand& a, const CollapseLayerCand& b) noexcept {
            return a.d < b.d;
        });

        layers.clear();
        for (const auto& c : cands)
        {
            if (!layers.empty() && (c.d - layers.back().d) < dedupEps)
            {
                if (c.tDistSq < layers.back().tDistSq)
                {
                    layers.back() = c;
                }
            }
            else
            {
                layers.push_back(c);
            }
        }
        if (layers.size() < kMinShellLayers)
        {
            continue;
        }

        std::size_t bestStart = 0u, bestEnd = 0u;
        for (std::size_t s = 0u; s < layers.size(); ++s)
        {
            if (layers[s].d > 1e-5f) break;
            for (std::size_t e = s + 1u; e < layers.size(); ++e)
            {
                if (layers[e].d < -1e-5f) continue;
                if ((layers[e].d - layers[s].d) > maxThicknessM) break;
                if ((e - s) > (bestEnd - bestStart))
                {
                    bestStart = s;
                    bestEnd = e;
                }
            }
        }
        const std::size_t runLen = (bestEnd >= bestStart) ? (bestEnd - bestStart + 1u) : 0u;
        if (runLen < kMinShellLayers)
        {
            continue;
        }
        const float totalH = layers[bestEnd].d - layers[bestStart].d;
        if (totalH < kMinStackThicknessM || totalH > maxThicknessM)
        {
            continue;
        }

        // Determine if vi sits on the innermost layer (Layer 0) or on a duplicate outer layer (1..K-1).
        if ((0.0f - layers[bestStart].d) <= dedupEps)
        {
            vertRole[vi] = 1u;
            ++baseFurVertCount;
            const auto& outL = layers[bestEnd];
            const float cN = std::clamp(outL.d - layers[bestStart].d, kMinStackThicknessM, maxThicknessM);
            vertLocalH[vi] = cN;
            vertCombM[vi] = {
                an[0] * cN + (outL.tx - layers[bestStart].tx),
                an[1] * cN + (outL.ty - layers[bestStart].ty),
                an[2] * cN + (outL.tz - layers[bestStart].tz)};
            const std::uint32_t outIdx = outL.vIdx;
            if (outIdx < vCount && validVert[outIdx])
            {
                vertCombRaw[vi] = {
                    rawPos[outIdx][0] - rawPos[vi][0],
                    rawPos[outIdx][1] - rawPos[vi][1],
                    rawPos[outIdx][2] - rawPos[vi][2]};
            }
        }
        else
        {
            vertRole[vi] = 2u;
            ++outerDupVertCount;
        }
    }

    // Attempt single-face shell collapse if internal duplicate outer layers were found.
    const std::uint32_t origTriCount = indexCount / 3u;
    if (baseFurVertCount >= 8u && outerDupVertCount >= 8u && origTriCount >= 3u)
    {
        std::vector<std::uint32_t> keptIndices;
        keptIndices.reserve(static_cast<std::size_t>(origTriCount) * 3u / 2u);
        for (std::uint32_t ti = 0u; ti < origTriCount; ++ti)
        {
            const std::uint32_t raw0 = detail::readIndexElem(indexBase, indexStrideBytes, ti * 3u + 0u);
            const std::uint32_t raw1 = detail::readIndexElem(indexBase, indexStrideBytes, ti * 3u + 1u);
            const std::uint32_t raw2 = detail::readIndexElem(indexBase, indexStrideBytes, ti * 3u + 2u);
            if (raw0 < indexVertexOffset || raw1 < indexVertexOffset || raw2 < indexVertexOffset)
            {
                continue;
            }
            const std::uint32_t i0 = raw0 - indexVertexOffset;
            const std::uint32_t i1 = raw1 - indexVertexOffset;
            const std::uint32_t i2 = raw2 - indexVertexOffset;
            if (i0 >= vCount || i1 >= vCount || i2 >= vCount)
            {
                continue;
            }
            // Strip any triangle touching an outer duplicate shell layer (Layer 1..K-1).
            if (vertRole[i0] == 2u || vertRole[i1] == 2u || vertRole[i2] == 2u)
            {
                continue;
            }
            keptIndices.push_back(i0);
            keptIndices.push_back(i1);
            keptIndices.push_back(i2);
        }

        const std::size_t maxKept = (static_cast<std::size_t>(origTriCount) * 3u * 88u) / 100u;
        if (keptIndices.size() >= 3u && keptIndices.size() <= maxKept)
        {
            std::vector<FurShellCombVertex> combVerts(vCount);
            if (isRiggedTangentSpace)
            {
                std::vector<std::array<float, 4>> tangents;
                detail::computeSmoothBindTangents(posM, normM, uv, keptIndices, tangents);
                for (std::uint32_t vi = 0u; vi < vCount; ++vi)
                {
                    if (vertRole[vi] == 2u)
                    {
                        // Outer duplicate shell vertex (Layer 1..K-1): sentinel w > 1e6f lets VS cull
                        // duplicate triangles cleanly on multi-texture sub-bucket draws using arena IB.
                        combVerts[vi] = FurShellCombVertex{0.0f, 0.0f, 0.0f, 1e9f};
                        continue;
                    }
                    if (vertRole[vi] != 1u)
                    {
                        continue; // Solid 1-layer collar/cuff keeps w == 0.0f
                    }
                    const auto& n = normM[vi];
                    const auto& dM = vertCombM[vi];
                    const float cN = std::clamp(vertLocalH[vi], kMinStackThicknessM, maxThicknessM);
                    float cT = 0.0f, cB = 0.0f;
                    const auto& t = tangents[vi];
                    if (std::fabs(t[3]) > 0.5f)
                    {
                        const float bx = (n[1] * t[2] - n[2] * t[1]) * t[3];
                        const float by = (n[2] * t[0] - n[0] * t[2]) * t[3];
                        const float bz = (n[0] * t[1] - n[1] * t[0]) * t[3];
                        cT = dM[0] * t[0] + dM[1] * t[1] + dM[2] * t[2];
                        cB = dM[0] * bx + dM[1] * by + dM[2] * bz;
                        const float tanMax = std::min(0.035f, cN * 2.0f);
                        const float tanLen = std::sqrt(cT * cT + cB * cB);
                        if (tanLen > tanMax && tanLen > 1e-6f)
                        {
                            const float sc = tanMax / tanLen;
                            cT *= sc;
                            cB *= sc;
                        }
                    }
                    combVerts[vi] = FurShellCombVertex{cT, cB, cN, cN};
                }
            }
            else
            {
                for (std::uint32_t vi = 0u; vi < vCount; ++vi)
                {
                    if (vertRole[vi] == 2u)
                    {
                        combVerts[vi] = FurShellCombVertex{0.0f, 0.0f, 0.0f, 1e9f};
                        continue;
                    }
                    if (vertRole[vi] != 1u)
                    {
                        continue;
                    }
                    const float cN = std::clamp(vertLocalH[vi], kMinStackThicknessM, maxThicknessM);
                    const auto& dRaw = vertCombRaw[vi];
                    combVerts[vi] = FurShellCombVertex{dRaw[0], dRaw[1], dRaw[2], -cN};
                }
            }

            out.isValid = true;
            out.isCollapsedSingleFace = true;
            out.authoredShellCount = std::max<std::uint8_t>(faceResult.shellCount, static_cast<std::uint8_t>(kMinShellLayers));
            out.tier = faceResult.tier;
            out.medianThicknessM = (faceResult.medianThicknessM > kMinStackThicknessM)
                ? faceResult.medianThicknessM
                : tierRepresentativeThicknessM(faceResult.tier);
            out.hStart = 0.0f;
            out.hEnd = 1.0f;
            out.sourceVertexCount = vCount;
            out.collapsedIndices = std::move(keptIndices);
            out.perVertexComb = std::move(combVerts);
            return out;
        }
    }

    // Multi-face stacked shell mode: preserve original face indices & authored per-face texture/tint,
    // and bridge this face's local inter-shell gap with instanced micro-shells.
    const std::uint8_t authoredK = std::max<std::uint8_t>(faceResult.shellCount, static_cast<std::uint8_t>(kMinShellLayers));
    const float totalH = (faceResult.medianThicknessM > kMinStackThicknessM)
        ? faceResult.medianThicknessM
        : tierRepresentativeThicknessM(faceResult.tier);
    float hStart = 0.28f;
    float hEnd = 1.0f;
    float stepM = std::clamp(totalH * 0.65f, 0.0025f, 0.0080f);
    if (faceResult.medianRelH >= 0.0f)
    {
        if (!faceResult.isOutermostFace && faceResult.medianNextStepM >= kMinStepThicknessM)
        {
            hStart = std::clamp(faceResult.medianRelH, faceResult.hasOpaqueCore ? 0.22f : 0.16f, 0.85f);
            stepM = std::clamp(faceResult.medianNextStepM, kMinStepThicknessM, maxThicknessM * 0.65f);
            hEnd = std::clamp(hStart + stepM / std::max(totalH, 0.0008f), std::min(hStart + 0.25f, 1.0f), 1.0f);
        }
        else
        {
            // Outermost alpha shell: feather delicate fuzzy tips past the outer mesh silhouette.
            hStart = std::clamp(faceResult.medianRelH * 0.68f, 0.55f, 0.72f);
            hEnd = 1.0f;
            stepM = std::clamp(std::max(totalH * 0.55f, 0.0028f), 0.0022f, 0.0085f);
        }
    }

    // When sibling context vertices from the shared VBO / LLVolume are supplied, locate this face's
    // exact normalized height band [hStart..hEnd] inside the multi-face stack!
    if (ctxPosBase && ctxNormBase && ctxUvBase && ctxVertCount >= 8u)
    {
        const std::uint32_t ctxUse = std::min<std::uint32_t>(ctxVertCount, 32768u);
        std::vector<std::array<float, 3>> cPosM;
        std::vector<std::array<float, 3>> cNormM;
        std::vector<std::array<float, 2>> cUv;
        cPosM.reserve(ctxUse);
        cNormM.reserve(ctxUse);
        cUv.reserve(ctxUse);

        float cMinX = minX, cMinY = minY, cMinZ = minZ;
        for (std::uint32_t ci = 0u; ci < ctxUse; ++ci)
        {
            float p[3]{}, n[3]{}, u[2]{}, mp[3]{}, mn[3]{};
            if (!detail::readFiniteFloat3(ctxPosBase, ctxPosStrideBytes, ci, p) ||
                !detail::readFiniteFloat3(ctxNormBase, ctxNormStrideBytes, ci, n) ||
                !detail::readFiniteFloat2(ctxUvBase, ctxUvStrideBytes, ci, u) ||
                !transformPointNormal(p, n, mp, mn))
            {
                continue;
            }
            cPosM.push_back({mp[0], mp[1], mp[2]});
            cNormM.push_back({mn[0], mn[1], mn[2]});
            cUv.push_back({u[0], u[1]});
            cMinX = std::min(cMinX, mp[0]);
            cMinY = std::min(cMinY, mp[1]);
            cMinZ = std::min(cMinZ, mp[2]);
        }

        if (cPosM.size() >= 8u)
        {
            std::uint32_t cTabSize = 1024u;
            while (cTabSize < cPosM.size() * 2u && cTabSize < 65536u)
            {
                cTabSize <<= 1u;
            }
            const std::uint32_t cTabMask = cTabSize - 1u;
            std::vector<std::int32_t> cHead(cTabSize, -1);
            std::vector<std::int32_t> cNext(cPosM.size(), -1);
            for (std::size_t ci = 0u; ci < cPosM.size(); ++ci)
            {
                const auto ix = static_cast<std::int32_t>(std::floor((cPosM[ci][0] - cMinX) * invCell));
                const auto iy = static_cast<std::int32_t>(std::floor((cPosM[ci][1] - cMinY) * invCell));
                const auto iz = static_cast<std::int32_t>(std::floor((cPosM[ci][2] - cMinZ) * invCell));
                const std::uint32_t b = detail::hashCell3(ix, iy, iz, cTabMask);
                cNext[ci] = cHead[b];
                cHead[b] = static_cast<std::int32_t>(ci);
            }

            std::vector<float> relPosSamples;
            std::vector<float> nextStepSamples;
            relPosSamples.reserve(96u);
            nextStepSamples.reserve(96u);
            const std::uint32_t anchorStep = std::max<std::uint32_t>(1u, vCount / 96u);
            for (std::uint32_t vi = 0u; vi < vCount; vi += anchorStep)
            {
                if (!validVert[vi]) continue;
                const auto& ap = posM[vi];
                const auto& an = normM[vi];
                const auto& auv = uv[vi];
                const auto ax = static_cast<std::int32_t>(std::floor((ap[0] - cMinX) * invCell));
                const auto ay = static_cast<std::int32_t>(std::floor((ap[1] - cMinY) * invCell));
                const auto az = static_cast<std::int32_t>(std::floor((ap[2] - cMinZ) * invCell));
                float minD = 0.0f;
                float maxD = 0.0f;
                float nextUpD = 1e30f;
                std::uint32_t hits = 0u;
                for (std::int32_t dz = -1; dz <= 1; ++dz)
                {
                    for (std::int32_t dy = -1; dy <= 1; ++dy)
                    {
                        for (std::int32_t dx = -1; dx <= 1; ++dx)
                        {
                            const std::uint32_t b = detail::hashCell3(ax + dx, ay + dy, az + dz, cTabMask);
                            std::uint32_t cg = 0u;
                            for (std::int32_t qi = cHead[b]; qi >= 0 && cg < 256u; qi = cNext[static_cast<std::size_t>(qi)], ++cg)
                            {
                                const std::size_t qu = static_cast<std::size_t>(qi);
                                const auto& qn = cNormM[qu];
                                if ((an[0] * qn[0] + an[1] * qn[1] + an[2] * qn[2]) <= kMinNormalDot) continue;
                                const float dpx = cPosM[qu][0] - ap[0];
                                const float dpy = cPosM[qu][1] - ap[1];
                                const float dpz = cPosM[qu][2] - ap[2];
                                const float d = dpx * an[0] + dpy * an[1] + dpz * an[2];
                                const float absD = std::fabs(d);
                                if (absD > maxThicknessM * 1.05f || absD < dedupEps) continue;
                                const float tx = dpx - d * an[0], ty = dpy - d * an[1], tz = dpz - d * an[2];
                                const float tLim = std::min(maxTangentialCap, std::max(0.004f, 1.65f * absD + 0.0025f));
                                if ((tx * tx + ty * ty + tz * tz) > tLim * tLim) continue;
                                if (std::fabs(cUv[qu][0] - auv[0]) >= kSameUvTolerance ||
                                    std::fabs(cUv[qu][1] - auv[1]) >= kSameUvTolerance) continue;
                                minD = std::min(minD, d);
                                maxD = std::max(maxD, d);
                                if (d > dedupEps)
                                {
                                    nextUpD = std::min(nextUpD, d);
                                }
                                ++hits;
                            }
                        }
                    }
                }
                const float span = maxD - minD;
                if (hits >= 2u && span >= kMinStackThicknessM && span <= maxThicknessM)
                {
                    relPosSamples.push_back(std::clamp((0.0f - minD) / span, 0.0f, 1.0f));
                    if (nextUpD < maxThicknessM)
                    {
                        nextStepSamples.push_back(nextUpD);
                    }
                }
            }

            if (relPosSamples.size() >= 6u)
            {
                hStart = detail::computeMedianFloat(relPosSamples);
                if (nextStepSamples.size() >= 4u)
                {
                    stepM = std::clamp(detail::computeMedianFloat(nextStepSamples), kMinStepThicknessM, maxThicknessM * 0.5f);
                }
                else
                {
                    // Outermost face: extrude a crisp outer tip tuft so silhouette tips feather visibly.
                    stepM = std::clamp(std::max((totalH / static_cast<float>(authoredK)) * 1.15f, 0.0022f), 0.0018f, 0.0075f);
                }
                hEnd = std::clamp(hStart + stepM / std::max(totalH, 0.0008f), hStart + 0.08f, 1.0f);
            }
        }
    }

    out.isValid = true;
    out.isCollapsedSingleFace = false;
    out.authoredShellCount = authoredK;
    out.tier = faceResult.tier;
    out.medianThicknessM = std::clamp(stepM, kMinStepThicknessM, maxThicknessM);
    out.hStart = hStart;
    out.hEnd = hEnd;
    out.sourceVertexCount = vCount;
    return out;
}

// ============================================================================
// Fas 3 Shared HLSL Generator (Prepass + Lit bit-for-bit VS & Hashed Alpha parity)
// ============================================================================
inline std::string firedodoBuildFurShellSharedHlsl(
    std::uint32_t combSrvSlot,
    bool includeFiberOctave)
{
    std::string s;
    s.reserve(includeFiberOctave ? 7200u : 5200u);
    s += "\nstatic const uint kFiredodoFurCombSrvSlot = ";
    s += std::to_string(combSrvSlot);
    s += "u;\n";

    if (includeFiberOctave)
    {
        s += R"(
float3 firedodoFurHash23(int2 c)
{
    uint h0 = (uint(c.x) * 0x8DA6B343u) ^ (uint(c.y) * 0xD8163841u);
    h0 = (h0 ^ (h0 >> 13u)) * 0x5BD1E995u;
    h0 ^= (h0 >> 15u);
    uint h1 = h0 * 0x27D4EB2Du + 0x165667B1u;
    h1 ^= (h1 >> 15u);
    uint h2 = h1 * 0x85EBCA6Bu + 0xC2B2AE35u;
    h2 ^= (h2 >> 13u);
    return float3(
        float(h0 & 0xFFFFu) * (1.0f / 65536.0f),
        float(h1 & 0xFFFFu) * (1.0f / 65536.0f),
        float(h2 & 0xFFFFu) * (1.0f / 65536.0f));
}

float firedodoEvalFurFiberOctave(float2 p, float h, float2 bendShift, out float2 outSlope)
{
    outSlope = float2(0.0f, 0.0f);
    const float2 warped = p - bendShift * (h * h);
    const float2 baseCell = floor(warped);
    const float2 fracP = warped - baseCell;
    const int2 stepDir = int2((fracP.x < 0.5f) ? -1 : 1, (fracP.y < 0.5f) ? -1 : 1);
    const int2 iBase = int2(baseCell);

    float bestCov = 0.0f;
    float2 bestDelta = float2(0.0f, 0.0f);
    [unroll]
    for (int cy = 0; cy <= 1; ++cy)
    {
        [unroll]
        for (int cx = 0; cx <= 1; ++cx)
        {
            const int2 cell = iBase + int2(cx * stepDir.x, cy * stepDir.y);
            const float3 rnd = firedodoFurHash23(cell);
            const float strandLen = lerp(0.58f, 1.00f, rnd.z);
            if (h <= strandLen + 0.08f)
            {
                const float relH = saturate(h / max(strandLen, 0.10f));
                const float2 curl = (float2(rnd.x, rnd.y) - 0.5f) * (0.28f * h * h);
                const float2 center = float2(cell) + lerp(0.18f, 0.82f, rnd.xy) + curl;
                const float2 d = warped - center;
                const float dist = length(d);
                const float radius = lerp(0.56f, 0.24f, pow(relH, 0.78f));
                const float tipFade = 1.0f - smoothstep(strandLen - 0.06f, strandLen + 0.06f, h);
                const float cov = (1.0f - smoothstep(radius * 0.48f, radius, dist)) * tipFade;
                if (cov > bestCov)
                {
                    bestCov = cov;
                    bestDelta = d / max(radius, 0.08f);
                }
            }
        }
    }
    outSlope = bestDelta * bestCov;
    return bestCov;
}
)";
    }

    s += R"(
// Bit-for-bit shared VS extrusion for VSFurShellPrepassBindlessMain and VSFurShellLitBindlessMain.
// Returns false on outer shells (shellIdx > 0) of solid 1-layer collar/cuff vertices so VS clips them cleanly.
bool firedodoFurShellEvalExtrusion(
    uint vertexId,
    uint shellIdx,
    FiredodoGpuDrawPacket pkt,
    float3 inputNormal,
    precise float3 baseCurrWorldPos,
    float3 basePrevWorldPos,
    float3 tWS,
    float tSign,
    bool hasValidTangent,
    out precise float3 outCurrWorldPos,
    out float3 outPrevWorldPos,
    out float3 outNormalWS,
    out float outShellH,
    out float outSolidCollar,
    out float outCellM)
{
    const uint shellCount = max((uPassAux >> 8u) & 31u, 1u);
    const uint furDescIdx = (uPassAux >> 13u) & 1023u;
    StructuredBuffer<float4> gFurCombBuf = ResourceDescriptorHeap[uSrvHeapFrameBase + kFiredodoFurCombSrvSlot];
    const uint4 hdr0 = asuint(gFurCombBuf[furDescIdx * 2u + 0u]);
    const float4 hdr1 = gFurCombBuf[furDescIdx * 2u + 1u];

    const uint combVertBase = hdr0.x;
    const uint combVertCount = hdr0.y;
    const float thicknessM = hdr1.x;
    const float hStart = hdr1.y;
    const float hEnd = hdr1.z;
    outCellM = max(hdr1.w, 0.0008f);

    const float t = (float(shellIdx) + 0.5f) / float(shellCount);
    const float hGlobal = saturate(lerp(hStart, hEnd, t));
    outShellH = hGlobal;
    outSolidCollar = 0.0f;

    const float3 nRaw = float3(
        dot(pkt.worldRow0.xyz, inputNormal),
        dot(pkt.worldRow1.xyz, inputNormal),
        dot(pkt.worldRow2.xyz, inputNormal));
    const float3 nWS = nRaw * rsqrt(max(dot(nRaw, nRaw), 1e-10f));
    const float3 prevNRaw = float3(
        dot(pkt.prevWorldRow0.xyz, inputNormal),
        dot(pkt.prevWorldRow1.xyz, inputNormal),
        dot(pkt.prevWorldRow2.xyz, inputNormal));
    const float3 prevNWS = prevNRaw * rsqrt(max(dot(prevNRaw, prevNRaw), 1e-10f));
    outNormalWS = nWS;

    float3 extrudeCurrWS = float3(0.0f, 0.0f, 0.0f);
    float3 extrudePrevWS = float3(0.0f, 0.0f, 0.0f);
    const float bendCurve = pow(t, 1.45f);
    const float droopFactor = 0.14f * (hGlobal * hGlobal);
    const float3 gravTanCurr = float3(0.0f, 0.0f, -1.0f) - nWS * (-nWS.z);
    const float3 gravTanPrev = float3(0.0f, 0.0f, -1.0f) - prevNWS * (-prevNWS.z);

    if (combVertBase != 0xFFFFFFFFu && vertexId < combVertCount)
    {
        const float4 cv = gFurCombBuf[combVertBase + vertexId];
        if (cv.w > 1e6f)
        {
            // Outer duplicate shell vertex (Layer 1..K-1) in multi-texture sub-bucket mode:
            // return false on every shell instance so VS culls the duplicate with Quiet NaN.
            outCurrWorldPos = baseCurrWorldPos;
            outPrevWorldPos = basePrevWorldPos;
            return false;
        }
        if (abs(cv.w) < 1e-5f)
        {
            if (shellIdx > 0u)
            {
                outCurrWorldPos = baseCurrWorldPos;
                outPrevWorldPos = basePrevWorldPos;
                return false;
            }
            outShellH = 0.0f;
            outSolidCollar = 1.0f;
            outCurrWorldPos = baseCurrWorldPos;
            outPrevWorldPos = basePrevWorldPos;
            return true;
        }
        if (cv.w > 0.0f)
        {
            // Rigged GPU-skinned tangent-frame mode: (cT, cB, cN, cN)
            const float cN = cv.z;
            float3 tangComb = float3(0.0f, 0.0f, 0.0f);
            if (hasValidTangent)
            {
                const float3 bWS = cross(nWS, tWS) * tSign;
                tangComb = tWS * cv.x + bWS * cv.y;
            }
            extrudeCurrWS = nWS * (cN * t) + tangComb * bendCurve + gravTanCurr * (cN * droopFactor);
            extrudePrevWS = prevNWS * (cN * t) + tangComb * bendCurve + gravTanPrev * (cN * droopFactor);
        }
        else
        {
            // Static / rigid object-local comb mode: (dx, dy, dz, -cN)
            const float cN = -cv.w;
            const float3 dCurrWS = float3(
                dot(pkt.worldRow0.xyz, cv.xyz),
                dot(pkt.worldRow1.xyz, cv.xyz),
                dot(pkt.worldRow2.xyz, cv.xyz));
            const float3 dPrevWS = float3(
                dot(pkt.prevWorldRow0.xyz, cv.xyz),
                dot(pkt.prevWorldRow1.xyz, cv.xyz),
                dot(pkt.prevWorldRow2.xyz, cv.xyz));
            const float dCurrN = dot(dCurrWS, nWS);
            const float dPrevN = dot(dPrevWS, prevNWS);
            const float3 dCurrTan = dCurrWS - nWS * dCurrN;
            const float3 dPrevTan = dPrevWS - prevNWS * dPrevN;
            extrudeCurrWS = nWS * (dCurrN * t) + dCurrTan * bendCurve + gravTanCurr * (cN * droopFactor);
            extrudePrevWS = prevNWS * (dPrevN * t) + dPrevTan * bendCurve + gravTanPrev * (cN * droopFactor);
        }
    }
    else
    {
        extrudeCurrWS = nWS * (thicknessM * t) + gravTanCurr * (thicknessM * droopFactor);
        extrudePrevWS = prevNWS * (thicknessM * t) + gravTanPrev * (thicknessM * droopFactor);
    }

    outCurrWorldPos = baseCurrWorldPos + extrudeCurrWS;
    outPrevWorldPos = basePrevWorldPos + extrudePrevWS;
    return true;
}

// Bit-for-bit shared instanced Hashed-Alpha microfiber clip for Prepass & Lit parity.
bool firedodoFurShellInstancedAlphaTest(
    float2 baseUv,
    float2 dUvDx,
    float2 dUvDy,
    float3 dPdx,
    float3 dPdy,
    float3 geomN,
    float hGlobal,
    uint shellIdx,
    float solidCollarFlag,
    float cellM,
    float authoredAlpha,
    float strength,
    float3 worldCamRel,
    float3 cameraOrigin,
    uint frameIndex,
    out float2 outSlope,
    out float outFiberLodW)
{
    outSlope = float2(0.0f, 0.0f);
    outFiberLodW = 0.0f;
    if (solidCollarFlag > 0.5f)
    {
        return authoredAlpha >= 0.01f;
    }
    if (shellIdx == 0u && hGlobal < 0.15f && authoredAlpha >= 0.96f)
    {
        return true;
    }
    if (authoredAlpha <= 0.004f)
    {
        return false;
    }

    const float3 faceVec = cross(dPdx, dPdy);
    const float faceArea = length(faceVec);
    const float uvArea = abs(dUvDx.x * dUvDy.y - dUvDx.y * dUvDy.x);
    float effAlpha = authoredAlpha * lerp(1.00f, 0.58f, pow(saturate(hGlobal), 0.75f));

    if (faceArea > 1e-16f && uvArea > 1e-20f)
    {
        const float metresPerUv = sqrt(faceArea / uvArea);
        const float level = log2(clamp(metresPerUv / max(cellM, 0.0005f), 16.0f, 4096.0f));
        const float coarseLevel = floor(level);
        const float cells0 = exp2(coarseLevel);
        const float uvStepPx = sqrt(max(dot(dUvDx, dUvDx), dot(dUvDy, dUvDy)));
        const float cellPx0 = 1.0f / max(cells0 * uvStepPx, 1e-7f);
        const float fiberLodW = smoothstep(1.6f, 4.4f, cellPx0);
        outFiberLodW = fiberLodW;

        if (fiberLodW > 1e-4f)
        {
            const float shift0 = 13.7f * coarseLevel;
            const float2 bendShift = float2(0.0f, 0.14f);
            float2 sl0 = float2(0.0f, 0.0f);
            const float fibCov = firedodoEvalFurFiberOctave(baseUv * cells0 + shift0, hGlobal, bendShift, sl0);
            outSlope = sl0;

            const float densityFloor = lerp(0.76f, 0.24f, pow(saturate(hGlobal), 0.70f));
            const float tipAtten = lerp(1.00f, 0.76f, pow(saturate(hGlobal), 0.78f));
            const float taperedAlpha = saturate(authoredAlpha * lerp(densityFloor, 2.15f, fibCov) * tipAtten);
            // Protect only the innermost solid knit core (h < 0.25 and alpha > 0.90) from pinhole erosion;
            // all elevated fur shells carve crisp individually tapered microfibers even when texture alpha is high.
            const float baseSolidGuard = smoothstep(0.90f, 0.98f, authoredAlpha) * (1.0f - smoothstep(0.10f, 0.26f, hGlobal));
            effAlpha = lerp(effAlpha, taperedAlpha, fiberLodW * saturate(strength) * (1.0f - baseSolidGuard));
            effAlpha = lerp(effAlpha, authoredAlpha, baseSolidGuard);
        }
    }

    const float threshold = firedodoHashedAlphaThreshold(worldCamRel, cameraOrigin, frameIndex + shellIdx * 17u);
    return (effAlpha >= threshold);
}
)";
    return s;
}
} // namespace firedodo_d3d12_fur_shell_class
