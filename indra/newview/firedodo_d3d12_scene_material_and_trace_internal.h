// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_material_and_trace_internal.h
 * @brief glTF material sanitization/hashing, PBR role UV transforms, and world/mirror trace helpers (M4a).
 */

#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "lluuid.h"
#include "v3math.h"
#include "v4math.h"
#include "llquaternion.h"
#include "llfetchedgltfmaterial.h"

#include <array>
#include <cstdint>
#include <iosfwd>
#include <optional>

class LLDrawable;
class LLFace;
class LLDrawInfo;
class LLViewerObject;
class LLVOVolume;
class LLViewerTexture;
class LLMatrix4;
class LLVector4a;

extern void firedodoNoteSelfAvatarWorldTextureKey(U64 texKey) noexcept;
extern bool firedodoIsFailedFetchedGltfMaterial(const LLGLTFMaterial* mat) noexcept;
extern bool firedodoGltfMaterialHttpForbidden(const LLGLTFMaterial* mat) noexcept;

namespace firedodo_d3d12_scene
{
    inline const LLGLTFMaterial* sanitizeLiveGltfMat(const LLGLTFMaterial* gm) noexcept
    {
        return (gm != nullptr && !firedodoIsFailedFetchedGltfMaterial(gm)) ? gm : nullptr;
    }

    inline LLFetchedGLTFMaterial* sanitizeLiveFetchedGltfMat(LLFetchedGLTFMaterial* gm) noexcept
    {
        return (gm != nullptr && !firedodoIsFailedFetchedGltfMaterial(gm)) ? gm : nullptr;
    }

    inline const LLFetchedGLTFMaterial* sanitizeLiveFetchedGltfMat(const LLFetchedGLTFMaterial* gm) noexcept
    {
        return (gm != nullptr && !firedodoIsFailedFetchedGltfMaterial(gm)) ? gm : nullptr;
    }

    inline std::uint64_t mixGltfHashU64(std::uint64_t h, std::uint64_t v) noexcept
    {
        h ^= v;
        h *= 1099511628211ULL;
        return h;
    }

    inline std::uint64_t mixGltfHashF32(std::uint64_t h, float f) noexcept
    {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &f, sizeof(bits));
        if (bits == 0x80000000u) bits = 0u;
        return mixGltfHashU64(h, static_cast<std::uint64_t>(bits));
    }

    std::uint64_t computeLiveGltfMatContentHash(const LLGLTFMaterial* gm) noexcept;
    std::uint64_t computeDrawableGltfMatContentStamp(const LLDrawable* d, const LLViewerObject* obj) noexcept;
    bool isBuiltInInvisibleTexId(const LLUUID& id) noexcept;
    bool isSinglePrimAuthoredMirrorSurface(const LLViewerObject* obj) noexcept;
    void noteAndBoostSelfAvatarTex(LLViewerTexture* tex);
    LLQuaternion resolveEffectiveProbeRotation(const LLViewerObject* o, const LLQuaternion& candidate) noexcept;

    bool parsePbrOpaqueModelOriginEnv(const char* value) noexcept;
    bool pbrOpaqueModelOriginEnabled() noexcept;

    inline constexpr U32 kPbrAuthoredTextureAnimation = 8192u;
    using PbrRoleUvBasis = std::array<float, 12>;
    inline constexpr firedodo_d3d12_cutover::PbrRoleUvTransform kIdentityPbrRoleUv{1.f, 0.f, 0.f, 0.f, 1.f, 0.f};

    PbrRoleUvBasis makePbrRoleUvBasis(float scaleU, float scaleV, float angle, float offsetU, float offsetV,
        bool primaryApplied, const F32* animation) noexcept;
    std::array<double, 6> pbrRoleUvMatrix(float scaleU, float scaleV, float angle,
        float offsetU, float offsetV) noexcept;
    std::array<float, 6> extractGpuTexMatrix2x3(
        const F32* texMat,
        bool hasGltfBase = false,
        float gScaleU = 1.0f,
        float gScaleV = 1.0f,
        float gRot = 0.0f,
        float gOffU = 0.0f,
        float gOffV = 0.0f) noexcept;
    std::optional<firedodo_d3d12_cutover::PbrRoleUvPair> makePbrRoleUvPair(const PbrRoleUvBasis& basis,
        const LLGLTFMaterial::TextureTransform* orm, const LLGLTFMaterial::TextureTransform* emissive) noexcept;

    const LLFace* getSelectedWorldTraceFace();
    const LLViewerTexture* getWorldTraceBaseTexture(const LLFace& face);
    bool pbrTraceBatchContainsFace(const LLDrawInfo& info, const LLFace& face);

    struct MirrorTraceBounds
    {
        LLVector3 min;
        LLVector3 max;
    };

    MirrorTraceBounds mirrorTraceAgentBounds(const LLVector4a* extents, const LLDrawable& drawable);

    struct MirrorTraceViewHit
    {
        float distance;
        bool centerRay;
    };

    std::optional<MirrorTraceViewHit> mirrorTraceViewHit(
        const MirrorTraceBounds& bounds, const LLVector3& eye, const LLVector3& forward,
        const LLVector3& rayEnd);

    struct MirrorTraceTriangleHit
    {
        float distance;
        LLVector3 normal;
    };

    std::optional<MirrorTraceTriangleHit> mirrorTraceFaceRay(
        const LLVOVolume& object, S32 faceIndex, const LLVector3& eye, const LLVector3& end);

    void appendMirrorTraceTexture(std::ostream& log, const char* role, const LLUUID& id,
        const LLViewerTexture* tex);
    void appendPbrTraceMatrix(std::ostream& log, const LLMatrix4* matrix);
    void appendPbrTraceMaterial(std::ostream& log, const LLGLTFMaterial& material);
} // namespace firedodo_d3d12_scene
