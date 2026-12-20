// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_material_and_trace.cpp
 * @brief glTF material sanitization/hashing, PBR role UV transforms, and world/mirror trace helpers (M4a).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "lldrawable.h"
#include "llface.h"
#include "llviewerobject.h"
#include "llvovolume.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llgltfmateriallist.h"
#include "llselectmgr.h"
#include "llframetimer.h"
#include "llviewercamera.h"
#include "pipeline.h"
#include "lldrawpool.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ostream>

namespace firedodo_d3d12_scene
{
std::uint64_t computeLiveGltfMatContentHash(const LLGLTFMaterial* gm) noexcept
{
    if (!gm)
    {
        return 0u;
    }
    const bool isFailed = firedodoIsFailedFetchedGltfMaterial(gm);
    std::uint64_t h = 14695981039346656037ULL;
    h = mixGltfHashU64(h, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(gm)));
    h = mixGltfHashU64(h, isFailed ? 0xFA11ED01ULL : 0xAC710E00ULL);
    if (isFailed)
    {
        return (h != 0u) ? h : 1ULL;
    }
    h = mixGltfHashF32(h, gm->mBaseColor.mV[0]);
    h = mixGltfHashF32(h, gm->mBaseColor.mV[1]);
    h = mixGltfHashF32(h, gm->mBaseColor.mV[2]);
    h = mixGltfHashF32(h, gm->mBaseColor.mV[3]);
    h = mixGltfHashF32(h, gm->mEmissiveColor.mV[0]);
    h = mixGltfHashF32(h, gm->mEmissiveColor.mV[1]);
    h = mixGltfHashF32(h, gm->mEmissiveColor.mV[2]);
    h = mixGltfHashF32(h, gm->mRoughnessFactor);
    h = mixGltfHashF32(h, gm->mMetallicFactor);
    h = mixGltfHashF32(h, gm->mAlphaCutoff);
    h = mixGltfHashU64(h, static_cast<std::uint64_t>(gm->mAlphaMode));
    h = mixGltfHashU64(h, gm->mDoubleSided ? 1u : 0u);
    for (int ti = 0; ti < LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT; ++ti)
    {
        std::uint64_t u0 = 0u;
        std::uint64_t u1 = 0u;
        std::memcpy(&u0, gm->mTextureId[ti].mData + 0, 8u);
        std::memcpy(&u1, gm->mTextureId[ti].mData + 8, 8u);
        h = mixGltfHashU64(h, u0);
        h = mixGltfHashU64(h, u1);
    }
    if (const auto* fetched = dynamic_cast<const LLFetchedGLTFMaterial*>(gm))
    {
        const std::uint64_t fetchBits =
            (fetched->isFetching() ? 1u : 0u) |
            (fetched->isLoaded() ? 2u : 0u) |
            (fetched->mBaseColorTexture.notNull() ? 4u : 0u) |
            (fetched->mNormalTexture.notNull() ? 8u : 0u) |
            (fetched->mMetallicRoughnessTexture.notNull() ? 16u : 0u) |
            (fetched->mEmissiveTexture.notNull() ? 32u : 0u);
        h = mixGltfHashU64(h, fetchBits);
    }
    return (h != 0u) ? h : 1ULL;
}

std::uint64_t computeDrawableGltfMatContentStamp(const LLDrawable* d, const LLViewerObject* obj) noexcept
{
    if (!d)
    {
        return 0u;
    }
    const S32 numFaces = d->getNumFaces();
    if (numFaces <= 0)
    {
        return 0u;
    }
    const U8 numTes = obj ? obj->getNumTEs() : 0u;
    std::uint64_t h = 14695981039346656037ULL;
    const LLGLTFMaterial* lastGm = nullptr;
    std::uint64_t lastGmHash = 0u;
    for (S32 fi = 0; fi < numFaces; ++fi)
    {
        const LLFace* f = d->getFace(fi);
        if (!f || !f->hasGeometry())
        {
            continue;
        }
        const U32 fPool = f->getPoolType();
        if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
            fPool == LLDrawPool::POOL_WATER ||
            fPool == LLDrawPool::POOL_WL_SKY)
        {
            continue;
        }
        const LLTextureEntry* fTe = f->getTextureEntry();
        if (!fTe && obj)
        {
            const S32 rawOff = f->getTEOffset();
            const U8 teIdx = (rawOff >= 0 && rawOff < static_cast<S32>(numTes))
                ? static_cast<U8>(rawOff)
                : static_cast<U8>(fi);
            if (teIdx < numTes)
            {
                fTe = obj->getTE(teIdx);
            }
        }
        const LLGLTFMaterial* gm = fTe
            ? (fTe->getGLTFRenderMaterial() ? fTe->getGLTFRenderMaterial() : fTe->getGLTFMaterial())
            : nullptr;
        std::uint64_t gmHash = 0u;
        if (gm != nullptr)
        {
            if (gm == lastGm)
            {
                gmHash = lastGmHash;
            }
            else
            {
                gmHash = computeLiveGltfMatContentHash(gm);
                lastGm = gm;
                lastGmHash = gmHash;
            }
        }
        h = mixGltfHashU64(h, static_cast<std::uint64_t>(static_cast<U32>(fi)));
        h = mixGltfHashU64(h, gmHash);
    }
    return h;
}

bool isBuiltInInvisibleTexId(const LLUUID& id) noexcept
{
    static const LLUUID kTransp1("8dcd4a48-2d37-4909-9f78-f7a9eb4ef903"); // IMG_TRANSPARENT
    static const LLUUID kTransp2("38b86f85-2575-52a9-a531-23108d8da837"); // IMG_INVISIBLE
    static const LLUUID kTransp3("f54a0c32-3cd1-d49a-5b4f-7b792bebc204"); // UIImgInvisibleUUID
    static const LLUUID kTransp4("e97cf410-8e61-7005-ec06-629eba4cd1fb"); // TEX_INVISIPRIM
    return id == kTransp1 || id == kTransp2 || id == kTransp3 || id == kTransp4;
}

bool isSinglePrimAuthoredMirrorSurface(const LLViewerObject* obj) noexcept
{
    if (!obj || obj->isDead() || obj->getPCode() != LL_PCODE_VOLUME)
    {
        return false;
    }
    const LLVOVolume* vovol = static_cast<const LLVOVolume*>(obj);
    if (!vovol || !vovol->getReflectionProbeIsMirror())
    {
        return false;
    }
    const U8 numTes = vovol->getNumTEs();
    for (U8 ti = 0u; ti < numTes; ++ti)
    {
        const LLTextureEntry* te = vovol->getTE(ti);
        if (!te)
        {
            continue;
        }
        const LLGLTFMaterial* gm = sanitizeLiveGltfMat(
            te->getGLTFRenderMaterial() ? te->getGLTFRenderMaterial() : te->getGLTFMaterial());
        if (gm)
        {
            if (gm->mBaseColor.mV[3] < 0.004f)
            {
                continue;
            }
            if (gm->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_OPAQUE &&
                isBuiltInInvisibleTexId(gm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]))
            {
                continue;
            }
            const auto* fetchedGm = dynamic_cast<const LLFetchedGLTFMaterial*>(gm);
            const bool hasOrmTex =
                gm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull() ||
                (fetchedGm != nullptr && fetchedGm->mMetallicRoughnessTexture.notNull());
            if ((gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE ||
                 gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK ||
                 gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND) &&
                (gm->mMetallicFactor >= 0.5f || gm->mRoughnessFactor <= 0.40f || hasOrmTex))
            {
                return true;
            }
            continue;
        }
        if (te->getColor().mV[3] < 0.004f || isBuiltInInvisibleTexId(te->getID()))
        {
            continue;
        }
        // Admit Legacy Blinn-Phong smooth mirror faces (SHINY_LOW/MEDIUM/HIGH or glossy/env LLMaterial).
        if (te->getShiny() >= 1u)
        {
            return true;
        }
        if (const LLMaterial* legacy = te->getMaterialParams().get())
        {
            if (legacy->getEnvironmentIntensity() >= 16u ||
                legacy->getSpecularLightColor().mV[3] >= 32u)
            {
                return true;
            }
        }
    }
    return false;
}

void noteAndBoostSelfAvatarTex(LLViewerTexture* tex)
{
    if (!tex)
    {
        return;
    }
    struct SelfTexPinSlot
    {
        U32 frame = 0xFFFFFFFFu;
        std::uintptr_t ptr = 0u;
        U64 resKey = 0u;
    };
    static thread_local std::array<SelfTexPinSlot, 512u> sSelfTexPinMemo{};
    const U32 curFrame = static_cast<U32>(LLFrameTimer::getFrameCount());
    const std::uintptr_t texAddr = reinterpret_cast<std::uintptr_t>(tex);
    const U64 resKey = tex->getNativeCopyTextureResource();
    const std::size_t slotIdx = ((texAddr >> 5u) ^ (texAddr >> 14u)) & 511u;
    auto& memo = sSelfTexPinMemo[slotIdx];
    if (memo.frame == curFrame && memo.ptr == texAddr && memo.resKey == resKey)
    {
        return;
    }
    memo.frame = curFrame;
    memo.ptr = texAddr;
    memo.resKey = resKey;
    if (resKey != 0u)
    {
        firedodoNoteSelfAvatarWorldTextureKey(resKey);
    }
    firedodoNoteSelfAvatarWorldTextureKey(static_cast<U64>(texAddr));
    if (tex->getBoostLevel() < LLGLTexture::BOOST_AVATAR_SELF)
    {
        tex->setBoostLevel(LLGLTexture::BOOST_AVATAR_SELF);
    }
}

LLQuaternion resolveEffectiveProbeRotation(const LLViewerObject* o, const LLQuaternion& candidate) noexcept
{
    if (!o)
    {
        return candidate;
    }
    auto hasNonZeroVec = [](const LLQuaternion& q) noexcept -> bool {
        return (std::fabs(q.mQ[0]) + std::fabs(q.mQ[1]) + std::fabs(q.mQ[2])) > 1e-6f;
    };
    if (hasNonZeroVec(candidate))
    {
        return candidate;
    }
    const LLQuaternion localRot = o->getRotation();
    if (!o->isRootEdit())
    {
        if (const LLViewerObject* parentObj = static_cast<const LLViewerObject*>(o->getParent());
            parentObj && !parentObj->isDead())
        {
            const LLQuaternion pCand = (parentObj->mDrawable.notNull() && !parentObj->mDrawable->isDead())
                ? parentObj->getRenderRotation()
                : parentObj->getRotationRegion();
            const LLQuaternion pRot = hasNonZeroVec(pCand) ? pCand : parentObj->getRotation();
            const LLQuaternion combined = localRot * pRot;
            if (hasNonZeroVec(combined))
            {
                return combined;
            }
        }
    }
    return hasNonZeroVec(localRot) ? localRot : candidate;
}

    bool parsePbrOpaqueModelOriginEnv(const char* value) noexcept
    {
        return !(value && std::strcmp(value, "0") == 0);
    }

    bool pbrOpaqueModelOriginEnabled() noexcept
    {
        static const bool enabled =
            parsePbrOpaqueModelOriginEnv(std::getenv("FIREDODO_D3D12_PBR_OPAQUE_MODEL_ORIGIN"));
        return enabled;
    }



    PbrRoleUvBasis makePbrRoleUvBasis(float scaleU, float scaleV, float angle, float offsetU, float offsetV,
        bool primaryApplied, const F32* animation) noexcept
    {
        const PbrRoleUvBasis basis{
            primaryApplied ? scaleU : 1.f, primaryApplied ? scaleV : 1.f,
            primaryApplied && std::fabs(angle) > 1.e-5f ? angle : 0.f,
            primaryApplied ? offsetU : 0.f, primaryApplied ? offsetV : 0.f, primaryApplied ? 1.f : 0.f,
            animation ? animation[0] : 1.f, animation ? animation[4] : 0.f, animation ? animation[12] : 0.f,
            animation ? animation[1] : 0.f, animation ? animation[5] : 1.f, animation ? animation[13] : 0.f};
        if (!std::isfinite(scaleU) || !std::isfinite(scaleV) || !std::isfinite(angle) ||
            !std::isfinite(offsetU) || !std::isfinite(offsetV) ||
            !std::all_of(basis.begin(), basis.end(), [](float v) { return std::isfinite(v); })) return {};
        return basis;
    }

    std::array<double, 6> pbrRoleUvMatrix(float scaleU, float scaleV, float angle,
        float offsetU, float offsetV) noexcept
    {
        const double c = std::cos(static_cast<double>(angle));
        const double s = std::sin(static_cast<double>(angle));
        return {c * scaleU, -s * scaleV, s * scaleV + offsetU,
            s * scaleU, c * scaleV, 1. - c * scaleV - offsetV};
    }

    std::array<float, 6> extractGpuTexMatrix2x3(
        const F32* texMat,
        bool hasGltfBase,
        float gScaleU,
        float gScaleV,
        float gRot,
        float gOffU,
        float gOffV) noexcept
    {
        constexpr std::array<float, 6> kIdent{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        if (!texMat)
        {
            return kIdent;
        }
        const double t00 = static_cast<double>(texMat[0]);
        const double t01 = static_cast<double>(texMat[4]);
        const double t02 = static_cast<double>(texMat[12]);
        const double t10 = static_cast<double>(texMat[1]);
        const double t11 = static_cast<double>(texMat[5]);
        const double t12 = static_cast<double>(texMat[13]);
        if (!std::isfinite(t00) || !std::isfinite(t01) || !std::isfinite(t02) ||
            !std::isfinite(t10) || !std::isfinite(t11) || !std::isfinite(t12))
        {
            return kIdent;
        }
        std::array<double, 6> m{t00, t01, t02, t10, t11, t12};
        if (hasGltfBase)
        {
            const auto g = pbrRoleUvMatrix(gScaleU, gScaleV, gRot, gOffU, gOffV);
            const double det = g[0] * g[4] - g[1] * g[3];
            if (std::isfinite(det) && std::abs(det) >= 1.0e-8)
            {
                const double inv00 = g[4] / det;
                const double inv01 = -g[1] / det;
                const double inv02 = (g[1] * g[5] - g[4] * g[2]) / det;
                const double inv10 = -g[3] / det;
                const double inv11 = g[0] / det;
                const double inv12 = (g[3] * g[2] - g[0] * g[5]) / det;
                // First compose T o G^{-1}
                const double tg00 = t00 * inv00 + t01 * inv10;
                const double tg01 = t00 * inv01 + t01 * inv11;
                const double tg02 = t00 * inv02 + t01 * inv12 + t02;
                const double tg10 = t10 * inv00 + t11 * inv10;
                const double tg11 = t10 * inv01 + t11 * inv11;
                const double tg12 = t10 * inv02 + t11 * inv12 + t12;
                // Then compose G o (T o G^{-1})
                m = {
                    g[0] * tg00 + g[1] * tg10,
                    g[0] * tg01 + g[1] * tg11,
                    g[0] * tg02 + g[1] * tg12 + g[2],
                    g[3] * tg00 + g[4] * tg10,
                    g[3] * tg01 + g[4] * tg11,
                    g[3] * tg02 + g[4] * tg12 + g[5]};
            }
        }
        std::array<float, 6> out{};
        for (std::size_t i = 0u; i < 6u; ++i)
        {
            if (!std::isfinite(m[i]) || std::abs(m[i]) > 65536.0)
            {
                return kIdent;
            }
            out[i] = static_cast<float>(m[i]);
        }
        return out;
    }

    std::optional<PbrRoleUvPair> makePbrRoleUvPair(const PbrRoleUvBasis& basis,
        const LLGLTFMaterial::TextureTransform* orm, const LLGLTFMaterial::TextureTransform* emissive) noexcept
    {
        if ((!orm && !emissive) || basis == PbrRoleUvBasis{}) return {};
        const auto primary = pbrRoleUvMatrix(basis[0], basis[1], basis[2], basis[3], basis[4]);
        const double det = primary[0] * primary[4] - primary[1] * primary[3];
        if (!std::isfinite(det) || std::abs(det) < 1.e-8) return {};

        PbrRoleUvPair result{kIdentityPbrRoleUv, kIdentityPbrRoleUv};
        const std::array<const LLGLTFMaterial::TextureTransform*, 2> targets{orm, emissive};
        for (std::size_t role = 0; role < targets.size(); ++role)
        {
            const auto* target = targets[role];
            if (!target) continue;
            const float su = target->mScale.mV[0], sv = target->mScale.mV[1];
            const float angle = target->mRotation, ou = target->mOffset.mV[0], ov = target->mOffset.mV[1];
            if (su == basis[0] && sv == basis[1] && angle == basis[2] && ou == basis[3] && ov == basis[4]) continue;
            const auto wanted = pbrRoleUvMatrix(su, sv, angle, ou, ov);
            const double x = (wanted[0] * primary[4] - wanted[1] * primary[3]) / det;
            const double y = (wanted[1] * primary[0] - wanted[0] * primary[1]) / det;
            const double z = (wanted[3] * primary[4] - wanted[4] * primary[3]) / det;
            const double w = (wanted[4] * primary[0] - wanted[3] * primary[1]) / det;
            const std::array<double, 6> relative{x, y, wanted[2] - x * primary[2] - y * primary[5],
                z, w, wanted[5] - z * primary[2] - w * primary[5]};
            for (std::size_t i = 0; i < relative.size(); ++i)
            {
                if (!std::isfinite(relative[i]) || std::abs(relative[i]) > 65536.) return {};
                result[role][i] = static_cast<float>(relative[i]);
            }
        }
        if (result[0] == kIdentityPbrRoleUv && result[1] == kIdentityPbrRoleUv) return {};
        return result;
    }


    const LLFace* getSelectedWorldTraceFace()
    {
        auto selection = LLSelectMgr::getInstance()->getSelection();
        if (selection->getNumNodes() != 1) return nullptr;
        LLViewerObject* object = selection->getPrimaryObject();
        if (!object || object->isDead() || object->isHUDAttachment() ||
            !object->mDrawable || object->mDrawable->isDead()) return nullptr;
        const LLSelectNode* node = selection->findNode(object);
        if (!node) return nullptr;
        S32 teIndex = -1;
        const S32 teCount = std::min<S32>(object->getNumTEs(), SELECT_MAX_TES);
        for (S32 i = 0; i < teCount; ++i)
        {
            if (!node->isTESelected(i)) continue;
            if (teIndex >= 0) return nullptr;
            teIndex = i;
        }
        if (teIndex < 0 || !object->getTE(static_cast<U8>(teIndex))) return nullptr;
        for (S32 i = 0; i < object->mDrawable->getNumFaces(); ++i)
        {
            const LLFace* face = object->mDrawable->getFace(i);
            if (face && face->getViewerObject() == object && face->getTEOffset() == teIndex) return face;
        }
        return nullptr;
    }

    const LLViewerTexture* getWorldTraceBaseTexture(const LLFace& face)
    {
        const auto* object = face.getViewerObject();
        const auto teIndex = static_cast<U8>(face.getTEOffset());
        const auto* entry = face.getTextureEntry();
        if (!object || !entry) return nullptr;
        if (const auto* material = entry->getGLTFRenderMaterial())
        {
            const auto* fetched = dynamic_cast<const LLFetchedGLTFMaterial*>(material);
            const LLUUID& effectiveId = material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
            if (effectiveId.isNull()) return nullptr;
            if (fetched && fetched->mBaseColorTexture &&
                (fetched->mBaseColorTexture->getID() == effectiveId ||
                 LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(effectiveId)))
            {
                return fetched->mBaseColorTexture.get();
            }
            const auto* texture = face.getTexture(LLRender::BASECOLOR_MAP);
            return texture && texture->getID() == effectiveId ? texture : nullptr;
        }
        if (entry->getGLTFMaterial() || object->getRenderMaterialID(teIndex).notNull()) return nullptr;
        if (const auto* texture = face.getTexture()) return texture;
        return object->getTEImage(teIndex);
    }

    bool pbrTraceBatchContainsFace(const LLDrawInfo& info, const LLFace& face)
    {
        const S32 first = face.getIndicesStart();
        return info.mVertexBuffer.notNull() && info.mVertexBuffer.get() == face.getVertexBuffer() &&
               first >= 0 && face.getIndicesCount() >= 3u && face.getGeomCount() >= 3u &&
               info.mOffset <= static_cast<U32>(first) &&
               U64{info.mOffset} + info.mCount >= U64{static_cast<U32>(first)} + face.getIndicesCount() &&
               info.mStart <= face.getGeomStart() &&
               U32{info.mEnd} + 1u >= U32{face.getGeomStart()} + face.getGeomCount();
    }

    MirrorTraceBounds mirrorTraceAgentBounds(const LLVector4a* extents, const LLDrawable& drawable)
    {
        LLVector4a transformed[2];
        if (drawable.isActive())
        {
            LLMatrix4a matrix;
            matrix.loadu(drawable.getRenderMatrix());
            matMulBoundBox(matrix, extents, transformed);
            extents = transformed;
        }
        return {LLVector3(extents[0].getF32ptr()), LLVector3(extents[1].getF32ptr())};
    }

    std::optional<MirrorTraceViewHit> mirrorTraceViewHit(
        const MirrorTraceBounds& bounds, const LLVector3& eye, const LLVector3& forward,
        const LLVector3& rayEnd)
    {
        const LLVector3 half = (bounds.max - bounds.min) * 0.5f;
        if (!half.isFinite() || half.mV[0] < 0.f || half.mV[1] < 0.f || half.mV[2] < 0.f)
            return std::nullopt;
        const LLVector3 center = bounds.min + half;
        if (!center.isFinite()) return std::nullopt;
        const LLVector3 closest(
            std::clamp(eye.mV[0], bounds.min.mV[0], bounds.max.mV[0]),
            std::clamp(eye.mV[1], bounds.min.mV[1], bounds.max.mV[1]),
            std::clamp(eye.mV[2], bounds.min.mV[2], bounds.max.mV[2]));
        const float distance = (closest - eye).length();
        const LLVector3 toCenter = center - eye;
        const bool centerRay = LLLineSegmentBoxIntersect(eye, rayEnd, center, half);
        // Allow nearby panels alongside the one under the crosshair (30-degree half angle).
        if (centerRay || (distance <= 8.f && toCenter * forward + half.length() >= 0.8660254f * toCenter.length()))
            return MirrorTraceViewHit{distance, centerRay};
        return std::nullopt;
    }

    std::optional<MirrorTraceTriangleHit> mirrorTraceFaceRay(
        const LLVOVolume& object, S32 faceIndex, const LLVector3& eye, const LLVector3& end)
    {
        const LLVolume* volume = object.getVolume();
        if (!volume || faceIndex >= volume->getNumVolumeFaces() || object.isRiggedMesh())
            return std::nullopt;
        const auto& face = volume->getVolumeFace(faceIndex);
        if (!face.mPositions || !face.mIndices) return std::nullopt;
        const LLVector3 start = object.agentPositionToVolume(eye);
        const LLVector3 delta = object.agentPositionToVolume(end) - start;
        if (!start.isFinite() || !delta.isFinite()) return std::nullopt;
        LLVector4a rayStart, rayDelta;
        rayStart.load3(start.mV);
        rayDelta.load3(delta.mV);
        float nearest = 1.f;
        std::optional<MirrorTraceTriangleHit> hit;
        for (S32 i = 0; i + 2 < face.mNumIndices; i += 3)
        {
            const U16 a = face.mIndices[i], b = face.mIndices[i + 1], c = face.mIndices[i + 2];
            if (a >= face.mNumVertices || b >= face.mNumVertices || c >= face.mNumVertices) continue;
            const LLVector4a& v0 = face.mPositions[a];
            const LLVector4a& v1 = face.mPositions[b];
            const LLVector4a& v2 = face.mPositions[c];
            float u, v, t;
            const bool intersects = LLTriangleRayIntersect(v0, v1, v2, rayStart, rayDelta, u, v, t) ||
                                    LLTriangleRayIntersect(v0, v2, v1, rayStart, rayDelta, u, v, t);
            if (!intersects || !std::isfinite(t) || t < 0.f || t > nearest) continue;
            LLVector4a edge1, edge2, normal;
            edge1.setSub(v1, v0);
            edge2.setSub(v2, v0);
            normal.setCross3(edge1, edge2);
            LLVector3 agentNormal = object.volumeDirectionToAgent(LLVector3(normal.getF32ptr()));
            if (!agentNormal.isFinite() || agentNormal.normalize() == 0.f) continue;
            nearest = t;
            hit = MirrorTraceTriangleHit{t, agentNormal};
        }
        if (hit) hit->distance *= (end - eye).length();
        return hit;
    }

    void appendMirrorTraceTexture(std::ostream& log, const char* role, const LLUUID& id,
                                  const LLViewerTexture* texture)
    {
        if (!texture && id.notNull()) texture = gTextureList.findImage(id, TEX_LIST_STANDARD);
        const auto* fetched = dynamic_cast<const LLViewerFetchedTexture*>(texture);
        log << ' ' << role << '=' << id;
        if (texture)
        {
            log << ' ' << role << "Resolved=" << texture->getID() << ' ' << role << "Discard=" << texture->getDiscardLevel()
                << ' ' << role << "Missing=" << texture->isMissingAsset();
            if (fetched) log << ' ' << role << "Fetching=" << fetched->isFetching();
        }
        else
        {
            log << ' ' << role << "State=" << (id.isNull() ? "absent" : "no-handle");
        }
    }

    void appendPbrTraceMatrix(std::ostream& log, const LLMatrix4* matrix)
    {
        if (!matrix)
        {
            log << "none";
            return;
        }
        log << matrix->mMatrix[0][0] << ',' << matrix->mMatrix[0][1] << ','
            << matrix->mMatrix[1][0] << ',' << matrix->mMatrix[1][1] << ','
            << matrix->mMatrix[3][0] << ',' << matrix->mMatrix[3][1];
    }

    void appendPbrTraceMaterial(std::ostream& log, const LLGLTFMaterial& material)
    {
        const char* names[] = {"base", "normal", "orm", "emissive"};
        static_assert(std::size(names) == LLGLTFMaterial::GLTF_TEXTURE_INFO_COUNT);
        log << " alphaMode=" << static_cast<U32>(material.mAlphaMode)
            << " roughness=" << material.mRoughnessFactor << " metallic=" << material.mMetallicFactor;
        for (std::size_t i = 0; i < std::size(names); ++i)
        {
            const auto& transform = material.mTextureTransform[i];
            log << ' ' << names[i] << "Khr=" << material.mTextureId[i].notNull() << ','
                << transform.mScale.mV[0] << ',' << transform.mScale.mV[1] << ','
                << transform.mRotation << ',' << transform.mOffset.mV[0] << ',' << transform.mOffset.mV[1];
        }
    }

} // namespace firedodo_d3d12_scene
