// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/** Main-thread CPU scene snapshot for the native D3D12 reflection probe. */
#pragma once

#include "firedodo_d3d12_cutover_probe.h"

namespace firedodo_native
{
namespace
{
    constexpr std::uint64_t kAutomaticProbeKeyBit = std::uint64_t{1} << 63;
    constexpr S32 kProbeObjectScanLimit = 32768;
    constexpr S32 kProbeFaceScanLimit = 8192;
    constexpr std::size_t kProbeObjectCandidateLimit = 512;

    struct ProbeSceneVolume
    {
        const LLVOVolume* object = nullptr;
        LLVector3 position;
        LLVector3 scale;
        float distance = 0.f;
    };

    bool setProbeSceneOrigin(CutoverProbeScene& scene, const LLVector3& anchor,
                             LLViewerRegion* region, S32 objectCount)
    {
        float nearestDistance = std::numeric_limits<float>::infinity();
        for (S32 i = 0; i < objectCount; ++i)
        {
            const auto* object = dynamic_cast<const LLVOVolume*>(gObjectList.getObject(i));
            if (!object || object->getRegion() != region || object->isAttachment() ||
                !object->isReflectionProbe() || object->getReflectionProbeIsMirror())
            {
                continue;
            }

            const LLVector3 position = object->getPositionAgent();
            const LLVector3 halfScale = object->getScale() * 0.5f;
            const float smallestHalfExtent = std::min({halfScale.mV[0], halfScale.mV[1], halfScale.mV[2]});
            if (!position.isFinite() || !halfScale.isFinite() || smallestHalfExtent <= 0.f)
            {
                continue;
            }

            const LLVector3 delta = anchor - position;
            const float distance = delta.length();
            if (distance >= nearestDistance) continue;
            // The receiver currently supports spheres. Keep a box's influence inside its authored bounds.
            const float radius = object->getReflectionProbeIsBox() ? smallestHalfExtent : halfScale.mV[0];
            if (!std::isfinite(radius) || distance > radius) continue;

            const auto key = object->getID().getDigest64() & ~kAutomaticProbeKeyBit;
            const float nearClip = std::max(0.1f, object->getReflectionProbeNearClip());
            const float farClip = std::clamp(2.f * radius, 64.f, 256.f);
            if (key == 0u || !std::isfinite(nearClip) || nearClip >= farClip) continue;
            nearestDistance = distance;
            scene.probeKey = key;
            scene.origin = {position.mV[0], position.mV[1], position.mV[2]};
            scene.radius = radius;
            scene.nearClip = nearClip;
            scene.farClip = farClip;
        }
        if (scene.probeKey != 0u) return true;

        // Keep the fallback stable as the camera moves and never snap it below the anchor.
        if (anchor.lengthSquared() > 1048576.f * 1048576.f) return false;
        const auto gridX = static_cast<S32>(std::round(anchor.mV[0] / 16.f));
        const auto gridY = static_cast<S32>(std::round(anchor.mV[1] / 16.f));
        const auto gridZ = static_cast<S32>(std::ceil(anchor.mV[2] / 2.f));
        std::uint64_t key = region->getHandle();
        for (const S32 cell : {gridX, gridY, gridZ})
        {
            key ^= static_cast<std::uint64_t>(static_cast<U32>(cell)) +
                0x9e3779b97f4a7c15ull + (key << 6) + (key >> 2);
        }
        scene.probeKey = key | kAutomaticProbeKeyBit;
        scene.origin = {static_cast<float>(gridX) * 16.f,
                        static_cast<float>(gridY) * 16.f,
                        static_cast<float>(gridZ) * 2.f};
        scene.radius = 32.f;
        scene.nearClip = 0.1f;
        scene.farClip = 64.f;
        return true;
    }

    bool appendProbeSceneFace(CutoverProbeScene& scene, const ProbeSceneVolume& source,
                              const LLQuaternion& rotation, const LLVolumeFace& geometry,
                              const LLTextureEntry& entry, const LLFace* face, U8 faceIndex)
    {
        if (!geometry.mPositions || !geometry.mNormals || !geometry.mTexCoords ||
            !geometry.mIndices || geometry.mWeights || geometry.mNumVertices < 3 ||
            geometry.mNumIndices < 3 || geometry.mNumIndices % 3 != 0 ||
            entry.hasMedia() || entry.getTexGen() != LLTextureEntry::TEX_GEN_DEFAULT ||
            (face && (face->isState(LLFace::RIGGED) || face->isState(LLFace::TEXTURE_ANIM) || face->mTextureMatrix)))
        {
            return false;
        }
        const auto vertexCount = static_cast<std::size_t>(geometry.mNumVertices);
        const auto indexCount = static_cast<std::size_t>(geometry.mNumIndices);
        if (vertexCount > CutoverProbeScene::maxVertices - scene.vertices.size() ||
            indexCount > CutoverProbeScene::maxIndices - scene.indices.size())
        {
            return false;
        }

        const LLGLTFMaterial* material = entry.getGLTFRenderMaterial();
        const LLViewerTexture* texture = nullptr;
        LLColor4 color = entry.getColor();
        LLVector2 uvScale(entry.getScaleS(), entry.getScaleT());
        LLVector2 uvOffset(entry.getOffsetS(), entry.getOffsetT());
        float uvRotation = entry.getRotation();
        if (material)
        {
            if (material->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_OPAQUE) return false;
            const auto* fetched = dynamic_cast<const LLFetchedGLTFMaterial*>(material);
            const auto role = LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR;
            const LLUUID& imageId = material->mTextureId[role];
            if (imageId.notNull())
            {
                texture = fetched ? fetched->mBaseColorTexture.get() : nullptr;
                if (!texture || texture->getID() != imageId) return false;
            }
            color = material->mBaseColor;
            const auto& transform = material->mTextureTransform[role];
            uvScale = transform.mScale;
            uvOffset = transform.mOffset;
            uvRotation = transform.mRotation;
        }
        else
        {
            if (entry.getGLTFMaterial() || color.mV[3] < 0.999f) return false;
            const auto* legacy = entry.getMaterialParams().get();
            const auto alphaMode = legacy ? legacy->getDiffuseAlphaMode() : LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT;
            if (alphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND ||
                alphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_MASK) return false;
            const U32 pool = face ? face->getPoolType() : 0u;
            if (alphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT &&
                pool != LLDrawPool::POOL_SIMPLE && pool != LLDrawPool::POOL_FULLBRIGHT &&
                pool != LLDrawPool::POOL_BUMP && pool != LLDrawPool::POOL_MATERIALS) return false;
            texture = source.object->getTEImage(faceIndex);
            if (!texture) return false;
        }
        if (texture && (texture->getType() == LLViewerTexture::MEDIA_TEXTURE ||
                        texture->getID() == IMG_INVISIBLE || texture->getID() == IMG_TRANSPARENT)) return false;
        if (!uvScale.isFinite() || !uvOffset.isFinite() || !std::isfinite(uvRotation) ||
            !std::all_of(color.mV, color.mV + 4, [](float c) { return std::isfinite(c); })) return false;

        if (std::any_of(geometry.mIndices, geometry.mIndices + indexCount,
                        [vertexCount](U16 index) { return index >= vertexCount; })) return false;

        const std::size_t firstVertex = scene.vertices.size();
        const float cosine = std::cos(uvRotation);
        const float sine = std::sin(uvRotation);
        const LLVector3 inverseScale(1.f / source.scale.mV[0], 1.f / source.scale.mV[1], 1.f / source.scale.mV[2]);
        for (std::size_t i = 0; i < vertexCount; ++i)
        {
            const LLVector3 localPosition(geometry.mPositions[i].getF32ptr());
            const LLVector3 position = localPosition.scaledVec(source.scale) * rotation + source.position;
            LLVector3 normal = LLVector3(geometry.mNormals[i].getF32ptr()).scaledVec(inverseScale) * rotation;
            const LLVector2& uv = geometry.mTexCoords[i];
            float u, v;
            if (material)
            {
                // KHR transform in glTF's top-down space, converted back to native UV.
                const float s = uv.mV[0] * uvScale.mV[0];
                const float t = (1.f - uv.mV[1]) * uvScale.mV[1];
                u = s * cosine + t * sine + uvOffset.mV[0];
                v = 1.f - (-s * sine + t * cosine + uvOffset.mV[1]);
            }
            else
            {
                const float s = uv.mV[0] - 0.5f;
                const float t = uv.mV[1] - 0.5f;
                u = (s * cosine + t * sine) * uvScale.mV[0] + uvOffset.mV[0] + 0.5f;
                v = (-s * sine + t * cosine) * uvScale.mV[1] + uvOffset.mV[1] + 0.5f;
            }
            const float normalLength = normal.normalize();
            if (!position.isFinite() || !normal.isFinite() || !std::isfinite(normalLength) || normalLength <= 0.f ||
                !std::isfinite(u) || !std::isfinite(v))
            {
                scene.vertices.resize(firstVertex);
                return false;
            }
            scene.vertices.push_back({{position.mV[0], position.mV[1], position.mV[2]},
                                      {normal.mV[0], normal.mV[1], normal.mV[2]}, {u, v}, {255u, 255u, 255u, 255u}});
        }

        CutoverProbeDraw draw{};
        draw.firstIndex = static_cast<U32>(scene.indices.size());
        draw.indexCount = static_cast<U32>(indexCount);
        draw.baseVertex = static_cast<S32>(firstVertex);
        draw.baseColor = {color.mV[0], color.mV[1], color.mV[2], 1.f};
        if (texture)
        {
            draw.textureKey = texture->getNativeCopyTextureResource();
            if (draw.textureKey == 0u) draw.textureKey = reinterpret_cast<std::uintptr_t>(texture);
        }
        scene.indices.insert(scene.indices.end(), geometry.mIndices, geometry.mIndices + indexCount);
        scene.draws.push_back(draw);
        return true;
    }
}

// Called outside the native state mutex, before the caller publishes the owned packet.
inline std::shared_ptr<CutoverProbeScene> collectCutoverProbeScene(const std::array<float, 3>& anchor)
{
    if (!assert_main_thread()) return {};
    LLViewerRegion* region = gAgent.getRegion();
    const LLVector3 anchorPosition(anchor.data());
    if (!region || !anchorPosition.isFinite()) return {};

    const S32 objectCount = std::min(gObjectList.getNumObjects(), kProbeObjectScanLimit);
    auto scene = std::make_shared<CutoverProbeScene>();
    if (!setProbeSceneOrigin(*scene, anchorPosition, region, objectCount)) return {};
    const LLVector3 origin(scene->origin.data());

    std::array<ProbeSceneVolume, kProbeObjectCandidateLimit> candidates;
    auto end = candidates.begin();
    const auto nearer = [](const ProbeSceneVolume& a, const ProbeSceneVolume& b) { return a.distance < b.distance; };
    for (S32 i = 0; i < objectCount; ++i)
    {
        const auto* object = dynamic_cast<const LLVOVolume*>(gObjectList.getObject(i));
        if (!object || object->isAttachment() || object->isReflectionProbe() || object->flagUsePhysics() ||
            object->isRiggedMesh() || object->isFlexible() || object->isAnimatedObject() || object->mTexAnimMode) continue;
        const auto* drawable = object->mDrawable.get();
        if (!drawable || drawable->isDead() || !drawable->isStatic() ||
            drawable->isState(LLDrawable::FORCE_INVISIBLE | LLDrawable::RIGGED)) continue;
        const LLVolume* volume = object->getVolumeConst();
        if (!volume || (object->isSculpted() && (!object->isMesh() || !volume->isMeshAssetLoaded()))) continue;

        const LLVector3 position = object->getRenderPosition();
        const LLVector3 scale = object->getScale();
        if (!position.isFinite() || !scale.isFinite() ||
            std::min({scale.mV[0], scale.mV[1], scale.mV[2]}) <= 0.f) continue;
        const float boundsRadius = std::max(0.5f * scale.length(), drawable->getRadius());
        const float distance = std::max(0.f, (position - origin).length() - boundsRadius);
        if (!std::isfinite(boundsRadius) || !std::isfinite(distance) || distance > scene->farClip) continue;
        if (end == candidates.end())
        {
            if (distance >= candidates.front().distance) continue;
            std::pop_heap(candidates.begin(), end, nearer);
            --end;
        }
        *end++ = {object, position, scale, distance};
        std::push_heap(candidates.begin(), end, nearer);
    }
    std::sort_heap(candidates.begin(), end, nearer);
    if (end == candidates.begin()) return {};

    scene->vertices.reserve(CutoverProbeScene::maxVertices);
    scene->indices.reserve(CutoverProbeScene::maxIndices);
    scene->draws.reserve(CutoverProbeScene::maxDraws);
    S32 remainingFaces = kProbeFaceScanLimit;
    for (auto it = candidates.begin(); it != end && remainingFaces > 0 &&
         scene->draws.size() < CutoverProbeScene::maxDraws; ++it)
    {
        const LLQuaternion rotation = it->object->getRenderRotation();
        if (!rotation.isFinite()) continue;
        const auto* drawable = it->object->mDrawable.get();
        const LLVolume* volume = it->object->getVolumeConst();
        const S32 count = std::min(volume->getNumVolumeFaces(), static_cast<S32>(it->object->getNumTEs()));
        for (S32 fi = 0; fi < count && remainingFaces > 0 && scene->draws.size() < CutoverProbeScene::maxDraws; ++fi)
        {
            --remainingFaces;
            const U8 te = static_cast<U8>(fi);
            const LLTextureEntry* entry = it->object->getTE(te);
            if (!entry) continue;
            const LLFace* face = fi < drawable->getNumFaces() ? drawable->getFace(fi) : nullptr;
            appendProbeSceneFace(*scene, *it, rotation, volume->getVolumeFace(fi), *entry, face, te);
        }
    }
    if (scene->draws.empty()) return {};
    return scene;
}
}
