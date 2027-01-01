// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_mirrors_outlines.cpp
 * @brief Step 2C water/sky/lights, planar mirror candidate selection, local probes, and editor outlines (M4e).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_avatar_part_dropout_internal.h"
#include "hbxxh.h"

extern bool firedodoHasDirectNativeDxrInitFailed() noexcept;

namespace firedodo_d3d12_scene
{
    extern void firedodoResetFramePlanarMirrorPortal() noexcept;
    void invalidateFirstBakeStagedPackets() noexcept;
    bool querySelfRiggedMapStatsForFrame(U32 frame, std::array<U32, 10>& outStats) noexcept;
    U32 rigOwnerDropoutCause(U32 owner, U32 frame) noexcept; // slice_cache.cpp
    void rigOwnerGeneratedLodEventFrames(U32 owner, U32& levelSwitchFrame, U32& genWaitFrame) noexcept; // slice_cache.cpp
    bool isAttachmentFaceIntentionallyHidden(const LLViewerObject* obj, const LLFace* face, S32 faceIndex) noexcept; // avatar_harvest.cpp

    namespace
    {
        // A rig batch can be discovered after several of its owner's draws have
        // already been emitted. The whole batch must remain unpublished. Keep the
        // last main-view representation independently of the packer's working set.
        struct HeldAvatarDraw
        {
            D3D12NativeMeshDrawItem draw;
            std::array<U64, 4> textureKeys{};
        };

        struct HeldSelfFace
        {
            LLUUID object;
            S32 face = 0;
        };

        struct HeldAvatarMesh
        {
            U64 uuidLo = 0, uuidHi = 0, attachmentEpoch = 0, appearance = 0;
            U64 regionHandle = 0, outfitIdentity = 0;
            U64 rigGeneration = 0, staticGeneration = 0;
            U32 seenFrame = 0;
            U32 holdStartFrame = 0;
            U32 ownerDraws = 0, expectedDraws = 0, identifiedDraws = 0;
            bool replaying = false;
            bool complete = false;
            bool hasAvatarPos = false;
            std::array<float, 3> camera{};
            std::array<float, 3> avatarPos{};
            std::vector<HeldAvatarDraw> draws;
            std::vector<PbrRoleUvPair> uv;
            // Only packet-local geometry is copied. Ordinary rigged and static
            // meshes retain small draw descriptors and validated arena references.
            std::vector<D3D12NativeSceneVertex> verts;
            std::vector<U32> indices;
            std::vector<HeldSelfFace> selfFaces;
        };

        thread_local std::unordered_map<U32, HeldAvatarMesh> sHeldAvatarMeshes;
        thread_local std::vector<U32> sIncompleteAvatars;
        thread_local U32 sIncompleteFrame = 0u;

        // Round 23: remote owners drawn in 3D in the main view, whether or not their outfit was
        // complete enough to hold. The crowd prepass keeps their 3D seat in the next frame.
        struct MainAvatarSeat
        {
            U64 uuidLo = 0u, uuidHi = 0u, regionHandle = 0u;
            U32 frame = 0u;
        };
        thread_local std::unordered_map<U32, MainAvatarSeat> sMainAvatarSeats;

        // Round 24: part dropout state machine. The representation log sees an owner that leaves
        // 3D (3d->none->3d) but not one that keeps some of its draws: in the R23 Warehouse 21 run
        // heads, hands and hair blinked while their owners stayed "3d". A drop starts in a frame
        // in which a tracked owner emits at least 2 draws fewer than its stable count (the same
        // count in two consecutive frames). It ends when the count is back within 1 of the stable
        // count (recovered: a dropout of 1-30 frames) or after kPartDropoutMaxFrames (persistent:
        // the outfit changed, and the new count becomes the stable count). An owner that was not
        // tracked in the previous frame starts over.
        constexpr U32 kPartDropoutMaxFrames = 30u;

        enum class PartDropoutEvent : U8
        {
            None,
            Started,
            Recovered,
            Persistent
        };

        struct PartDropoutTrack
        {
            U32 lastFrame = 0u;
            U32 lastDraws = 0u;
            U32 stableDraws = 0u;
            U32 dropStart = 0u; // first frame of the current drop, 0 = none
            U32 dropMinDraws = 0u;
        };

        PartDropoutEvent advancePartDropout(PartDropoutTrack& t, U32 frame, U32 draws) noexcept
        {
            if (t.lastFrame == 0u || t.lastFrame + 1u != frame)
            {
                t = {};
                t.lastFrame = frame;
                t.lastDraws = draws;
                return PartDropoutEvent::None;
            }
            PartDropoutEvent ev = PartDropoutEvent::None;
            if (t.dropStart != 0u)
            {
                t.dropMinDraws = std::min(t.dropMinDraws, draws);
                if (draws + 1u >= t.stableDraws)
                {
                    ev = PartDropoutEvent::Recovered;
                    t.dropStart = 0u;
                }
                else if (frame - t.dropStart >= kPartDropoutMaxFrames)
                {
                    ev = PartDropoutEvent::Persistent;
                    t.dropStart = 0u;
                    t.stableDraws = draws;
                }
            }
            else if (t.stableDraws >= 2u && draws + 2u <= t.stableDraws)
            {
                ev = PartDropoutEvent::Started;
                t.dropStart = frame;
                t.dropMinDraws = draws;
            }
            if (t.dropStart == 0u && draws == t.lastDraws)
            {
                t.stableDraws = draws;
            }
            t.lastFrame = frame;
            t.lastDraws = draws;
            return ev;
        }

        // Round 24: dropout tracking of the main view. Remote owners are tracked while they are in
        // view and not shown as an impostor. A suppressed owner without a held mesh has no draws
        // and counts as a whole-avatar dropout. Causes: 1-4 from rigOwnerDropoutCause, else
        // suppressed (main-scene suppression by the policy) or other. Round 29: "other" is split
        // into level-switch, gen-wait, source-lod and unbuilt (firedodo_d3d12_avatar_part_dropout).
        namespace dropout = firedodo_d3d12_avatar_part_dropout;

        struct PartDropoutOwner
        {
            U64 uuidLo = 0u, uuidHi = 0u;
            PartDropoutTrack track;
            U32 cause = 0u;
        };

        struct PartDropoutSummary
        {
            U32 events = 0u, whole = 0u, parts = 0u, oneFrame = 0u, upTo5 = 0u, upTo30 = 0u, persistent = 0u;
            std::array<U32, dropout::CauseCount> causes{};
            U32 lines = 0u;
            U32 lastLogFrame = 0u;
        };

        // Round 29: a visible face of one of the avatar's attachments has geometry but no vertex
        // buffer yet, or its drawable waits in the rebuild queue. Faces that are hidden on purpose
        // (fully transparent, invisible texture) never get a vertex buffer and do not count.
        bool hasUnbuiltAttachmentFace(const LLVOAvatar& avatar)
        {
            const auto unbuilt = [](const LLViewerObject* obj) {
                const LLDrawable* drawable = obj ? obj->mDrawable.get() : nullptr;
                if (!drawable || drawable->isDead())
                {
                    return false;
                }
                if (drawable->isState(LLDrawable::IN_REBUILD_Q))
                {
                    return true;
                }
                for (S32 fi = 0; fi < drawable->getNumFaces(); ++fi)
                {
                    const LLFace* face = drawable->getFace(fi);
                    if (face && face->hasGeometry() && !face->getVertexBuffer() &&
                        !isAttachmentFaceIntentionallyHidden(obj, face, fi))
                    {
                        return true;
                    }
                }
                return false;
            };
            for (const auto& pointPair : avatar.mAttachmentPoints)
            {
                const LLViewerJointAttachment* point = pointPair.second;
                if (!point || point->getIsHUDAttachment())
                {
                    continue;
                }
                for (const LLPointer<LLViewerObject>& root : point->mAttachedObjects)
                {
                    if (root.isNull() || root->isDead())
                    {
                        continue;
                    }
                    if (unbuilt(root.get()))
                    {
                        return true;
                    }
                    for (const LLPointer<LLViewerObject>& child : root->getChildren())
                    {
                        if (child.notNull() && !child->isDead() && unbuilt(child.get()))
                        {
                            return true;
                        }
                    }
                }
            }
            return false;
        }

        thread_local std::unordered_map<U32, PartDropoutOwner> sPartDropoutOwners;
        thread_local std::vector<U32> sHeldReplayDraws; // per decision index, draws replayed by maintainHeldAvatarMeshes
        thread_local PartDropoutSummary sPartDropouts;

        bool isMainAvatarView()
        {
            return gPipeline.mRT == &gPipeline.mMainRT && !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender &&
                !LLPipeline::sImpostorRender && !LLPipeline::sRenderingHUDs && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror();
        }

        bool canShowHeldAvatar(const FrameAvatarDecisionEntry& d)
        {
            return d.avLocalId && d.avatarp && !d.avatarp->isDead() && !d.avatarp->isControlAvatar() &&
                !d.isInvisible && !d.culledOffFrustum && !d.isCloudUnready && !d.isJellyDoll &&
                !d.emitImpostorBillboard;
        }

        U64 avatarOutfitIdentity(const LLVOAvatar& avatar, std::vector<HeldSelfFace>* selfFaces = nullptr)
        {
            // The impostor appearance hash also tracks texture resolution and the
            // number of ready faces. Neither changes the identity of a worn mesh.
            HBXXH64 hash;
            hash.update(&avatar.mLastUpdateReceivedCOFVersion, sizeof(avatar.mLastUpdateReceivedCOFVersion));
            const auto* dictionary = avatar.getDictionary();
            for (U8 i = 0; dictionary && i < avatar.getNumBakes(); ++i)
            {
                const auto teIndex = dictionary->bakedToLocalTextureIndex(
                    static_cast<LLAvatarAppearanceDefines::EBakedTextureIndex>(i));
                const LLTextureEntry* te = avatar.getTE(static_cast<U8>(teIndex));
                const auto& id = te ? te->getID() : LLUUID::null;
                hash.update(id.mData, UUID_BYTES);
            }
            static thread_local std::vector<const LLViewerObject*> pending;
            pending.clear();
            for (const auto& [pointId, point] : avatar.mAttachmentPoints)
            {
                if (!point || point->getIsHUDAttachment() || point->mAttachedObjects.empty()) continue;
                hash.update(&pointId, sizeof(pointId));
                for (const auto& root : point->mAttachedObjects) pending.push_back(root.get());
                while (!pending.empty())
                {
                    const auto* obj = pending.back();
                    pending.pop_back();
                    if (!obj || obj->isDead() || obj->isHUDAttachment()) continue;
                    hash.update(obj->getID().mData, UUID_BYTES);
                    const auto* sculpt = obj->getSculptParams();
                    const auto& assetId = sculpt ? sculpt->getSculptTexture() : LLUUID::null;
                    hash.update(assetId.mData, UUID_BYTES);
                    const bool hidden = obj->mDrawable && obj->mDrawable->isState(LLDrawable::FORCE_INVISIBLE);
                    hash.update(&hidden, sizeof(hidden));
                    if (avatar.isSelf())
                    {
                        const LLDrawable* drawable = obj->mDrawable.get();
                        const auto faceCount = obj->getNumTEs();
                        hash.update(&faceCount, sizeof(faceCount));
                        for (S32 i = 0; i < faceCount; ++i)
                        {
                            const LLTextureEntry* te = obj->getTE(i);
                            if (!te) continue;
                            const auto& texture = te->getID();
                            const auto* renderMaterial = te->getGLTFRenderMaterial();
                            const auto* material = sanitizeLiveGltfMat(renderMaterial ? renderMaterial : te->getGLTFMaterial());
                            const bool blend = material && material->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND;
                            const float alpha = material ? material->mBaseColor.mV[3] : te->getColor().mV[3];
                            hash.update(texture.mData, UUID_BYTES);
                            hash.update(&alpha, sizeof(alpha));
                            hash.update(&blend, sizeof(blend));
                            const bool invisible = material ? blend && alpha < 0.004f : alpha < 0.004f || texture == IMG_INVISIBLE;
                            if (!selfFaces || hidden || invisible ||
                                !drawable || drawable->isDead() || i >= drawable->getNumFaces()) continue;
                            const LLFace* face = drawable->getFace(i);
                            if (face && face->getGeomCount() >= 3 && face->getIndicesCount() >= 3 && face->getVertexBuffer())
                                selfFaces->push_back({obj->getID(), i});
                        }
                    }
                    for (const auto& child : obj->getChildren()) pending.push_back(child.get());
                }
            }
            return hash.digest();
        }

        bool sameVisibleAvatar(HeldAvatarMesh& mesh, const FrameAvatarDecisionEntry& d, U64 appearance, U32 frame)
        {
            if (mesh.seenFrame + 1u != frame || mesh.uuidLo != d.uuidLo || mesh.uuidHi != d.uuidHi ||
                !d.avatarp->getRegion() || mesh.regionHandle != d.avatarp->getRegion()->getHandle()) return false;
            if (d.isSelf || mesh.attachmentEpoch != d.attachmentDirtyEpoch || mesh.appearance != appearance)
            {
                if (mesh.outfitIdentity != avatarOutfitIdentity(*d.avatarp)) return false;
                mesh.attachmentEpoch = d.attachmentDirtyEpoch;
                mesh.appearance = appearance;
            }
            return true;
        }

        std::array<U32, 4> avatarTextureSlots(const D3D12NativeMeshDrawItem& d)
        {
            return {d.textureSlot, d.normalTextureSlot, d.ormTextureSlot, d.emissiveTextureSlot};
        }

        bool selfFaceLostBuffer(const HeldSelfFace& prior)
        {
            const auto* object = gObjectList.findObject(prior.object);
            if (!object || object->isDead() || object->getPCode() != LL_PCODE_VOLUME) return false;
            const auto* volume = static_cast<const LLVOVolume*>(object)->getVolume();
            if (!volume) return true;
            if (prior.face >= volume->getNumVolumeFaces()) return false;
            const auto& geometry = volume->peekVolumeFace(prior.face);
            if (geometry.mNumVertices < 3 || geometry.mNumIndices < 3) return false;
            const LLDrawable* drawable = object->mDrawable.get();
            const LLFace* face = drawable && !drawable->isDead() && prior.face < drawable->getNumFaces()
                ? drawable->getFace(prior.face) : nullptr;
            return !face || !face->getVertexBuffer() || face->getGeomCount() < 3 || face->getIndicesCount() < 3;
        }

        void captureAvatarDraw(SceneGBufferRecorder& scene, HeldAvatarMesh& mesh, D3D12NativeMeshDrawItem d)
        {
            if (!mesh.complete || d.hideInMainCameraView || d.isHudAttachment || d.indexCount == 0u) return;
            HeldAvatarDraw saved{};
            const auto slots = avatarTextureSlots(d);
            for (size_t i = 0; i < slots.size(); ++i)
            {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slots[i]);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    saved.textureKeys[i] = scene.harvestedTextureKeys.expectedKeys[wi];
                    if (!scene.harvestedTextureKeys.matchesWorldSlotKey(slots[i], saved.textureKeys[i]))
                    {
                        mesh.complete = false;
                        return;
                    }
                    touchWorldTexSlotFrame(slots[i]);
                }
            }
            if (d.materialFlags & kFiredodoGpuSkinnedArenaFlag)
            {
                const auto it = scene.sRiggedSliceCache.find(d.dxrSliceSourceVbo);
                if (it == scene.sRiggedSliceCache.end()) { mesh.complete = false; return; }
                auto& s = it->second;
                if (!d.riggedAvatarId || s.ownerAvatarLocalId != d.riggedAvatarId || d.baseVertex < 0 ||
                    !d.dxrSliceVertexCount || !s.lastGpuSkinnedFrame ||
                    s.skinnedArenaGeneration != mesh.rigGeneration || s.riggedArenaGeneration != mesh.rigGeneration ||
                    s.persistentSkinnedBaseVert != U32(d.baseVertex) || s.persistentSkinnedVertCount < d.dxrSliceVertexCount ||
                    d.firstIndex < s.riggedArenaFirstIdx || U64(d.firstIndex) + d.indexCount > U64(s.riggedArenaFirstIdx) + s.emittedIndexCount)
                {
                    mesh.complete = false;
                    return;
                }
                s.lastLive3DFrame = s.lastUsedFrame = scene.frameNum;
            }
            if (d.pbrRoleUvIndex)
            {
                if (d.pbrRoleUvIndex > scene.mergedPbrRoleUvPairs.size()) { mesh.complete = false; return; }
                mesh.uv.push_back(scene.mergedPbrRoleUvPairs[d.pbrRoleUvIndex - 1u]);
                d.pbrRoleUvIndex = static_cast<U32>(mesh.uv.size());
            }
            if (!d.useStaticArena && !(d.materialFlags & kFiredodoGpuSkinnedArenaFlag))
            {
                if (U64(d.firstIndex) + d.indexCount > scene.mergedIndices.size()) { mesh.complete = false; return; }
                const auto first = scene.mergedIndices.begin() + d.firstIndex;
                const auto last = first + d.indexCount;
                const auto [low, high] = std::minmax_element(first, last);
                const S64 vertexBegin = S64(d.baseVertex) + *low;
                const S64 vertexEnd = S64(d.baseVertex) + *high + 1;
                if (vertexBegin < 0 || U64(vertexEnd) > scene.mergedVerts.size()) { mesh.complete = false; return; }
                d.baseVertex = static_cast<S32>(mesh.verts.size());
                d.firstIndex = static_cast<U32>(mesh.indices.size());
                mesh.verts.insert(mesh.verts.end(), scene.mergedVerts.begin() + vertexBegin, scene.mergedVerts.begin() + vertexEnd);
                for (auto it = first; it != last; ++it) mesh.indices.push_back(*it - *low);
            }
            saved.draw = d;
            mesh.draws.push_back(saved);
        }

        // A VBO remap can retire the old index and skinned-output allocations
        // before the replacement is ready. Extend only their existing grace
        // period: a mature free span might already have been reassigned.
        bool retainUnreusedSpan(std::vector<RetiredRiggedArenaSpan>& retired, U32 offset, U32 count, U32 frame)
        {
            if (!count) return false;
            for (auto& span : retired)
            {
                if (frame >= span.retiredFrame && frame - span.retiredFrame <= 1u &&
                    frame - span.retiredFrame < kRetiredArenaSpanSafeDelayFrames &&
                    offset >= span.offset && U64(offset) + count <= U64(span.offset) + span.count)
                {
                    span.retiredFrame = frame;
                    return true;
                }
            }
            return false;
        }

        bool avatarDrawResourcesLive(SceneGBufferRecorder& scene, const HeldAvatarMesh& mesh, HeldAvatarDraw& saved,
                                     const char** outFailReason = nullptr)
        {
            const auto fail = [&](const char* reason) noexcept {
                if (outFailReason && !*outFailReason) *outFailReason = reason;
                return false;
            };
            auto& d = saved.draw;
            std::array<U32*, 4> slots{&d.textureSlot, &d.normalTextureSlot, &d.ormTextureSlot, &d.emissiveTextureSlot};
            auto& state = nativeCutoverState();
            for (size_t i = 0; i < slots.size(); ++i)
            {
                U32 wi = firedodoWorldTexSrvSlotToPoolIdx(*slots[i]);
                if (wi >= kDirectNativeWorldTexSlotCount) continue;
                const U64 key = saved.textureKeys[i];
                if (key == 0u) continue;
                if (state.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != key)
                {
                    // The same image may now live in a different slot. Verify
                    // both key and role before using it as a new packet input.
                    std::unique_lock lock(state.mutex, std::try_to_lock);
                    if (!lock.owns_lock())
                    {
                        if (i > 0u) { *slots[i] = 0u; saved.textureKeys[i] = 0u; continue; }
                        return fail("tex-lock");
                    }
                    const auto it = state.directPresentWorldTexKeyToSlotIdx.find(static_cast<std::uintptr_t>(key));
                    if (it == state.directPresentWorldTexKeyToSlotIdx.end())
                    {
                        if (i > 0u) { *slots[i] = 0u; saved.textureKeys[i] = 0u; continue; }
                        return fail("tex-evict");
                    }
                    wi = it->second;
                    if (wi >= kDirectNativeWorldTexSlotCount || state.directPresentWorldTexKey[wi] != key ||
                        (i != 1 && state.directPresentWorldTexFormat[wi] == DXGI_FORMAT_BC5_UNORM))
                    {
                        if (i > 0u) { *slots[i] = 0u; saved.textureKeys[i] = 0u; continue; }
                        return fail("tex-evict");
                    }
                    *slots[i] = firedodoWorldTexPoolIdxToSrvSlot(wi);
                }
                if (scene.harvestedTextureKeys.expectedKeys[wi] &&
                    !scene.harvestedTextureKeys.matchesWorldSlotKey(*slots[i], key))
                {
                    if (i > 0u) { *slots[i] = 0u; saved.textureKeys[i] = 0u; continue; }
                    return fail("tex-conflict");
                }
                touchWorldTexSlotFrame(*slots[i]);
            }
            if (d.materialFlags & kFiredodoGpuSkinnedArenaFlag)
            {
                if (mesh.rigGeneration != scene.sRiggedBindArenaGeneration || d.baseVertex < 0) return fail("rig-gen");
                const auto it = scene.sRiggedSliceCache.find(d.dxrSliceSourceVbo);
                bool liveVerts = false, liveIndices = false;
                if (it != scene.sRiggedSliceCache.end() && it->second.ownerAvatarLocalId == d.riggedAvatarId)
                {
                    auto& s = it->second;
                    liveVerts = s.skinnedArenaGeneration == mesh.rigGeneration && s.lastGpuSkinnedFrame &&
                        s.persistentSkinnedBaseVert == U32(d.baseVertex) && s.persistentSkinnedVertCount >= d.dxrSliceVertexCount;
                    liveIndices = s.riggedArenaGeneration == mesh.rigGeneration && d.firstIndex >= s.riggedArenaFirstIdx &&
                        U64(d.firstIndex) + d.indexCount <= U64(s.riggedArenaFirstIdx) + s.emittedIndexCount;
                    if (liveVerts || liveIndices) s.lastLive3DFrame = s.lastUsedFrame = scene.frameNum;
                }
                if (!(liveVerts || retainUnreusedSpan(scene.sSkinnedOutputFreeSpans, U32(d.baseVertex), d.dxrSliceVertexCount, scene.frameNum)) ||
                    !(liveIndices || retainUnreusedSpan(scene.sRiggedBindFreeIdxSpans, d.firstIndex, d.indexCount, scene.frameNum)))
                {
                    return fail("rig-span");
                }
            }
            else if (d.useStaticArena)
            {
                if (mesh.staticGeneration != scene.sStaticArenaGeneration) return fail("static-gen");
                const auto keys = scene.sVboSerialToSliceKeys.find(d.dxrSliceSourceVbo);
                if (keys == scene.sVboSerialToSliceKeys.end()) return fail("static-slice");
                for (const U64 key : keys->second)
                {
                    const auto it = scene.staticVboSliceCache.find(key);
                    if (it == scene.staticVboSliceCache.end()) continue;
                    auto& s = it->second;
                    if (s.arenaGeneration == mesh.staticGeneration && s.dxrRangeRevision == d.dxrSliceRevision &&
                        s.arenaBaseVert == d.baseVertex && d.firstIndex >= s.arenaFirstIdx &&
                        U64(d.firstIndex) + d.indexCount <= U64(s.arenaFirstIdx) + s.emittedIndexCount)
                    {
                        s.lastUsedFrame = scene.frameNum;
                        return true;
                    }
                }
                return fail("static-slice");
            }
            return true;
        }

        bool canReplayHeldAvatar(SceneGBufferRecorder& scene, HeldAvatarMesh& mesh,
                                 const char** outFailReason = nullptr)
        {
            const auto fail = [&](const char* reason) noexcept {
                if (outFailReason && !*outFailReason) *outFailReason = reason;
                return false;
            };
            if (!mesh.complete) return fail("incomplete");
            if (mesh.identifiedDraws != mesh.expectedDraws) return fail("count");
            if (mesh.draws.empty()) return fail("empty");
            if (scene.mergedDraws.size() + mesh.draws.size() > kMaxDirectNativeSceneDraws ||
                scene.mergedVerts.size() + mesh.verts.size() > kMaxDirectNativeSceneVertices ||
                scene.mergedIndices.size() + mesh.indices.size() > kMaxDirectNativeSceneIndices ||
                scene.mergedPbrRoleUvPairs.size() + mesh.uv.size() > kMaxPbrRoleUvPairs)
            {
                return fail("cap");
            }
            return std::all_of(mesh.draws.begin(), mesh.draws.end(), [&](auto& saved) {
                return avatarDrawResourcesLive(scene, mesh, saved, outFailReason);
            });
        }

        bool selfMeshHoldAllowed(const HeldAvatarMesh& mesh, const FrameAvatarDecisionEntry& d, U32 frame) noexcept
        {
            if (!mesh.hasAvatarPos) return false;
            const float dx = d.renderCenterWorld[0] - mesh.avatarPos[0];
            const float dy = d.renderCenterWorld[1] - mesh.avatarPos[1];
            const float dz = d.renderCenterWorld[2] - mesh.avatarPos[2];
            const float moveSq = dx * dx + dy * dy + dz * dz;
            // Never freeze the local player's entire outfit at an old world position while moving
            // or for more than a tiny transient gap (post-teleport face-VBO rebuilds can take 2-3s).
            if (!std::isfinite(moveSq) || moveSq > (0.08f * 0.08f)) return false;
            if (mesh.replaying && mesh.holdStartFrame != 0u && frame >= mesh.holdStartFrame &&
                (frame - mesh.holdStartFrame) >= 4u)
            {
                return false;
            }
            return true;
        }

        void replayHeldAvatar(SceneGBufferRecorder& scene, HeldAvatarMesh& mesh,
                              const FrameAvatarDecisionEntry& decision, bool async, const char* reason = nullptr)
        {
            const S32 vertOffset = static_cast<S32>(scene.mergedVerts.size());
            const U32 indexOffset = static_cast<U32>(scene.mergedIndices.size());
            const U32 uvOffset = static_cast<U32>(scene.mergedPbrRoleUvPairs.size());
            scene.mergedVerts.insert(scene.mergedVerts.end(), mesh.verts.begin(), mesh.verts.end());
            scene.mergedIndices.insert(scene.mergedIndices.end(), mesh.indices.begin(), mesh.indices.end());
            scene.mergedPbrRoleUvPairs.insert(scene.mergedPbrRoleUvPairs.end(), mesh.uv.begin(), mesh.uv.end());
            for (const auto& saved : mesh.draws)
            {
                auto d = saved.draw;
                if (!d.useStaticArena && !(d.materialFlags & kFiredodoGpuSkinnedArenaFlag))
                {
                    d.baseVertex += vertOffset;
                    d.firstIndex += indexOffset;
                }
                if (d.pbrRoleUvIndex) d.pbrRoleUvIndex += uvOffset;
                const auto slots = avatarTextureSlots(d);
                const std::uint8_t heldOwnerBit = decision.isSelf
                    ? firedodo_d3d12_cutover::kWorldTexOwnerBitSelfAvatar
                    : firedodo_d3d12_cutover::kWorldTexOwnerBitOtherAvatar;
                const U32 heldGoalDim = firedodo_d3d12_cutover::firedodoComputeFastReplayAvatarGoalDim(
                    decision.isSelf, false, decision.distSq);
                auto& stHeldDemand = nativeCutoverState();
                for (size_t i = 0; i < slots.size(); ++i)
                {
                    if (saved.textureKeys[i]) scene.harvestedTextureKeys.note(slots[i], saved.textureKeys[i]);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(stHeldDemand, slots[i], heldOwnerBit, heldGoalDim);
                }
                for (size_t i = 0; i < 3; ++i)
                {
                    // Skinned vertices already contain the last world-space pose.
                    // Keep the entire outfit there, including its rigid attachments.
                    const float delta = mesh.camera[i] - scene.camOriginArr[i];
                    d.worldMatrixCamRel[i * 4 + 3] += delta;
                    if (d.hasRiggedSortAnchor) d.riggedSortAnchorCamRel[i] += delta;
                }
                d.usePreviousSkinnedPosition = false;
                scene.pushMergedDraw(d, 0u, false, true);
            }
            if (!mesh.replaying)
            {
                mesh.holdStartFrame = scene.frameNum;
                if (decision.isSelf || scene.profileClubScene)
                    LL_INFOS("Firedodo") << "[D3D12AvatarMeshHold] begin frame=" << scene.frameNum << " local=" << decision.avLocalId
                        << " draws=" << mesh.draws.size() << " async=" << async << " self=" << decision.isSelf
                        << " reason=" << (reason ? reason : "remote-reload") << LL_ENDL;
            }
            mesh.seenFrame = scene.frameNum;
            mesh.replaying = true;
        }

        U32 heldDrawOwnerIndex(const D3D12NativeMeshDrawItem& d)
        {
            const auto idx = d.riggedAvatarId ? sRoFrameAttachmentOwners.findByAvatarLocalId(d.riggedAvatarId) : 0u;
            return idx || !d.drawId ? idx : sRoFrameAttachmentOwners.findByObjLocalId(d.drawId);
        }

        void trackAvatarPartDropouts(U32 frame)
        {
            for (size_t i = 1; i < sRoFrameAvatarDecisions.size(); ++i)
            {
                const auto& d = sRoFrameAvatarDecisions[i];
                if (d.isSelf || !canShowHeldAvatar(d)) continue;
                const U32 draws = d.emitted3DDrawCount + (i < sHeldReplayDraws.size() ? sHeldReplayDraws[i] : 0u);
                auto& owner = sPartDropoutOwners[d.avLocalId];
                if (owner.uuidLo != d.uuidLo || owner.uuidHi != d.uuidHi)
                {
                    owner = {};
                    owner.uuidLo = d.uuidLo;
                    owner.uuidHi = d.uuidHi;
                }
                const U32 stable = owner.track.stableDraws;
                const U32 dropStart = owner.track.dropStart;
                const PartDropoutEvent ev = advancePartDropout(owner.track, frame, draws);
                if (ev == PartDropoutEvent::Started)
                {
                    const U32 rigCause = rigOwnerDropoutCause(d.avLocalId, frame);
                    U32 levelSwitchFrame = 0u, genWaitFrame = 0u;
                    rigOwnerGeneratedLodEventFrames(d.avLocalId, levelSwitchFrame, genWaitFrame);
                    dropout::Inputs in;
                    in.rigCause = rigCause;
                    in.suppressed = d.suppress3DInMainView;
                    in.framesSinceLevelSwitch = dropout::framesSince(levelSwitchFrame, frame);
                    in.framesSinceGenWait = dropout::framesSince(genWaitFrame, frame);
                    in.framesSinceSourceLod = d.avatarp->framesSinceD3D12AttachmentLodChange();
                    // The face walk only runs when nothing before it explains the drop.
                    in.unbuiltFace = dropout::classifyWithoutFaces(in) == dropout::Other &&
                        hasUnbuiltAttachmentFace(*d.avatarp);
                    owner.cause = dropout::classify(in);
                }
                else if (ev == PartDropoutEvent::Recovered)
                {
                    const U32 frames = frame - dropStart;
                    const bool whole = owner.track.dropMinDraws == 0u;
                    ++sPartDropouts.events;
                    ++(whole ? sPartDropouts.whole : sPartDropouts.parts);
                    ++(frames <= 1u ? sPartDropouts.oneFrame : (frames <= 5u ? sPartDropouts.upTo5 : sPartDropouts.upTo30));
                    const U32 cause = std::min<U32>(owner.cause, dropout::CauseCount - 1u);
                    ++sPartDropouts.causes[cause];
                    if (sPartDropouts.lines < 12u)
                    {
                        ++sPartDropouts.lines;
                        LL_INFOS("Firedodo") << "D3D12AvatarPartDropout frame=" << frame << " avatar=" << d.avLocalId
                            << " kind=" << (whole ? "whole" : "parts") << " frames=" << frames
                            << " draws=" << owner.track.dropMinDraws << "/" << stable << " distance=" << d.distMeters
                            << " reason=" << dropout::kCauseNames[cause] << " level=" << unsigned(d.generatedLodLevel)
                            << " cadence=" << d.skinCadence << LL_ENDL;
                    }
                }
                else if (ev == PartDropoutEvent::Persistent)
                {
                    ++sPartDropouts.persistent;
                }
            }
            std::erase_if(sPartDropoutOwners, [frame](const auto& p) { return p.second.track.lastFrame != frame; });
            if ((sPartDropouts.events > 0u || sPartDropouts.persistent > 0u) &&
                (sPartDropouts.lastLogFrame == 0u || frame - sPartDropouts.lastLogFrame >= 600u))
            {
                const auto& c = sPartDropouts.causes;
                LL_INFOS("Firedodo") << "D3D12AvatarPartDropouts frame=" << frame << " events=" << sPartDropouts.events
                    << " whole=" << sPartDropouts.whole << " parts=" << sPartDropouts.parts
                    << " oneFrame=" << sPartDropouts.oneFrame << " upTo5=" << sPartDropouts.upTo5
                    << " upTo30=" << sPartDropouts.upTo30 << " persistent=" << sPartDropouts.persistent
                    << " evicted=" << c[2] << " arenaFull=" << c[3] << " uploadCap=" << c[4]
                    << " compaction=" << c[1] << " suppressed=" << c[5] << " other=" << c[0]
                    << " levelSwitch=" << c[dropout::LevelSwitch] << " genWait=" << c[dropout::GenWait]
                    << " sourceLod=" << c[dropout::SourceLod] << " unbuilt=" << c[dropout::Unbuilt] << LL_ENDL;
                sPartDropouts = {};
                sPartDropouts.lastLogFrame = frame;
            }
        }

        void maintainHeldAvatarMeshes(SceneGBufferRecorder& scene, const std::vector<std::uint32_t>& deferredIds, bool selfHoldView)
        {
            if (scene.regionChangedOrUnloaded)
            {
                sHeldAvatarMeshes.clear();
                sMainAvatarSeats.clear();
                sPartDropoutOwners.clear();
            }
            if (!scene.profileWorldCamera || !isMainAvatarView()) return;
            sHeldReplayDraws.assign(sRoFrameAvatarDecisions.size(), 0u);

            // Round 23/141: record every remote owner whose live or held 3D draws survived compaction
            // (excluding Animated Proxy frames so hadMainAvatarDrawsLastFrame never mistakes a proxy
            // frame for a real 3D frame).
            for (size_t i = 1; i < sRoFrameAvatarDecisions.size(); ++i)
            {
                const auto& d = sRoFrameAvatarDecisions[i];
                if (d.isSelf || d.useAnimatedProxy || !d.emitted3DDrawCount || d.suppress3DInMainView ||
                    !canShowHeldAvatar(d) || !d.avatarp->getRegion()) continue;
                sMainAvatarSeats[d.avLocalId] = {d.uuidLo, d.uuidHi, d.avatarp->getRegion()->getHandle(), scene.frameNum};
            }
            std::erase_if(sMainAvatarSeats, [&](const auto& p) { return p.second.frame != scene.frameNum; });

            // Decide all owners before walking the draw list once. Control-avatar
            // meshes belong to their attached avatar for whole-outfit publication.
            static thread_local std::vector<HeldAvatarMesh*> capture;
            capture.assign(sRoFrameAvatarDecisions.size(), nullptr);
            bool haveCapture = false;
            const size_t currentDraws = scene.mergedDraws.size();
            for (size_t i = 1; i < sRoFrameAvatarDecisions.size(); ++i)
            {
                auto& d = sRoFrameAvatarDecisions[i];
                if (!canShowHeldAvatar(d) || (d.isSelf ? !selfHoldView : !scene.asyncRiggedPackAllowedForRemote)) continue;
                const auto* rec = d.isSelf ? nullptr : sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
                if (!d.isSelf && !rec) continue;
                const U64 appearance = rec ? rec->lastAppearanceHash : 0u;
                auto& mesh = sHeldAvatarMeshes[d.avLocalId];
                const bool deferred = std::find(deferredIds.begin(), deferredIds.end(), d.avLocalId) != deferredIds.end();
                if (deferred || d.suppress3DInMainView)
                {
                    if (d.isSelf || d.emitted3DDrawCount || !sameVisibleAvatar(mesh, d, appearance, scene.frameNum) ||
                        !canReplayHeldAvatar(scene, mesh)) continue;
                    sHeldReplayDraws[i] = static_cast<U32>(mesh.draws.size());
                    replayHeldAvatar(scene, mesh, d, deferred);
                    continue;
                }
                if (d.useAnimatedProxy || !d.emitted3DDrawCount || (rec && rec->lastObservedIncompleteMesh) || (sIncompleteFrame == scene.frameNum &&
                    std::find(sIncompleteAvatars.begin(), sIncompleteAvatars.end(), d.avLocalId) != sIncompleteAvatars.end())) continue;
                if (mesh.replaying && (d.isSelf || scene.profileClubScene))
                    LL_INFOS("Firedodo") << "[D3D12AvatarMeshHold] end frame=" << scene.frameNum << " local=" << d.avLocalId
                        << " self=" << d.isSelf << LL_ENDL;
                mesh.holdStartFrame = 0u;
                if (!d.avatarp->getRegion()) continue;
                const U64 region = d.avatarp->getRegion()->getHandle();
                if (d.isSelf)
                {
                    mesh.selfFaces.clear();
                    mesh.outfitIdentity = avatarOutfitIdentity(*d.avatarp, &mesh.selfFaces);
                }
                else if (mesh.seenFrame + 1u != scene.frameNum || mesh.regionHandle != region ||
                    mesh.uuidLo != d.uuidLo || mesh.uuidHi != d.uuidHi ||
                    mesh.attachmentEpoch != d.attachmentDirtyEpoch || mesh.appearance != appearance)
                {
                    mesh.outfitIdentity = avatarOutfitIdentity(*d.avatarp);
                }
                mesh.regionHandle = region;
                mesh.uuidLo = d.uuidLo;
                mesh.uuidHi = d.uuidHi;
                mesh.attachmentEpoch = d.attachmentDirtyEpoch;
                mesh.appearance = appearance;
                mesh.rigGeneration = scene.sRiggedBindArenaGeneration;
                mesh.staticGeneration = scene.sStaticArenaGeneration;
                mesh.camera = scene.camOriginArr;
                mesh.avatarPos = d.renderCenterWorld;
                mesh.hasAvatarPos = true;
                mesh.seenFrame = scene.frameNum;
                mesh.ownerDraws = mesh.expectedDraws = d.emitted3DDrawCount;
                mesh.identifiedDraws = 0u;
                mesh.complete = true;
                mesh.replaying = false;
                mesh.draws.clear();
                mesh.uv.clear();
                mesh.verts.clear();
                mesh.indices.clear();
                capture[i] = &mesh;
                haveCapture = true;
            }
            if (haveCapture)
            {
                for (size_t i = 1; i < sRoFrameAvatarDecisions.size(); ++i)
                {
                    const auto& d = sRoFrameAvatarDecisions[i];
                    if (d.avatarp && d.avatarp->isControlAvatar())
                    {
                        auto* owner = static_cast<LLControlAvatar*>(d.avatarp)->getAttachedAvatar();
                        const auto ownerIndex = sRoFrameAttachmentOwners.findByAvatar(owner);
                        if (ownerIndex < capture.size() && capture[ownerIndex])
                        {
                            capture[i] = capture[ownerIndex];
                            capture[i]->expectedDraws += d.emitted3DDrawCount;
                        }
                    }
                }
                for (size_t i = 0; i < currentDraws; ++i)
                {
                    const auto& d = scene.mergedDraws[i];
                    const auto index = heldDrawOwnerIndex(d);
                    if (index && index < capture.size() && capture[index])
                    {
                        ++capture[index]->identifiedDraws;
                        captureAvatarDraw(scene, *capture[index], d);
                    }
                }
            }
            std::erase_if(sHeldAvatarMeshes, [&](const auto& p) { return p.second.seenFrame != scene.frameNum; });
            trackAvatarPartDropouts(scene.frameNum);
        }
    }

    void invalidateHeldAvatarOutputs()
    {
        sHeldAvatarMeshes.clear();
        invalidateFirstBakeStagedPackets();
    }

    bool hasPreviousMainAvatarMesh(const FrameAvatarDecisionEntry& d, U32 frame)
    {
        if (gSnapshot || gCubeSnapshot || LLViewerCamera::sCurCameraID != LLViewerCamera::CAMERA_WORLD ||
            !isMainAvatarView() || d.isSelf || !canShowHeldAvatar(d)) return false;
        const auto it = sHeldAvatarMeshes.find(d.avLocalId);
        if (it == sHeldAvatarMeshes.end()) return false;
        auto& mesh = it->second;
        const auto* rec = sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
        return mesh.complete && mesh.identifiedDraws == mesh.expectedDraws && !mesh.draws.empty() &&
            rec && sameVisibleAvatar(mesh, d, rec->lastAppearanceHash, frame);
    }

    // Round 23: the owner was drawn in 3D in the previous main-view frame. Unlike
    // hasPreviousMainAvatarMesh this survives an appearance-hash change or an incomplete outfit.
    bool hadMainAvatarDrawsLastFrame(const FrameAvatarDecisionEntry& d, U32 frame)
    {
        if (gSnapshot || gCubeSnapshot || LLViewerCamera::sCurCameraID != LLViewerCamera::CAMERA_WORLD ||
            !isMainAvatarView() || d.isSelf || !canShowHeldAvatar(d) || !d.avatarp->getRegion()) return false;
        const auto it = sMainAvatarSeats.find(d.avLocalId);
        return it != sMainAvatarSeats.end() && it->second.frame + 1u == frame &&
            it->second.uuidLo == d.uuidLo && it->second.uuidHi == d.uuidHi &&
            it->second.regionHandle == d.avatarp->getRegion()->getHandle();
    }

    bool hasCompleteMainAvatarSample(U32 owner, U32 frame) noexcept
    {
        const auto it = sHeldAvatarMeshes.find(owner);
        if (it == sHeldAvatarMeshes.end()) return false;
        const auto& mesh = it->second;
        return mesh.seenFrame == frame && mesh.complete && mesh.identifiedDraws == mesh.expectedDraws &&
            !mesh.draws.empty();
    }

    bool wasMainAvatarPartDrawn(const FrameAvatarDecisionEntry& d, U32 frame, U32 localPart)
    {
        if (!localPart || !hasPreviousMainAvatarMesh(d, frame)) return false;
        const auto& draws = sHeldAvatarMeshes.find(d.avLocalId)->second.draws;
        return std::any_of(draws.begin(), draws.end(), [localPart](const HeldAvatarDraw& draw) {
            return draw.draw.drawId == localPart;
        });
    }

    void noteIncompleteMainAvatar(U32 owner, U32 frame)
    {
        if (!isMainAvatarView()) return;
        if (sIncompleteFrame != frame)
        {
            sIncompleteFrame = frame;
            sIncompleteAvatars.clear();
        }
        const auto idx = sRoFrameAttachmentOwners.findByAvatarLocalId(owner);
        if (idx && idx < sRoFrameAvatarDecisions.size())
        {
            auto* av = sRoFrameAvatarDecisions[idx].avatarp;
            if (av && av->isControlAvatar())
                if (const auto* attached = static_cast<LLControlAvatar*>(av)->getAttachedAvatar()) owner = attached->getLocalID();
        }
        if (std::find(sIncompleteAvatars.begin(), sIncompleteAvatars.end(), owner) == sIncompleteAvatars.end())
            sIncompleteAvatars.push_back(owner);
    }

    void SceneGBufferRecorder::runMirrorsAndOutlines()
    {
        auto& texResolver = *texResolverPtr;
        (void)texResolver;
        // Wave C (4.2C): Ensure any selected rigged attachment / Animesh volume has its GPU-skinned slice
        // harvested into SkinnedOutputArena before flushing dynamic pack jobs.
        if (!gSnapshot &&
            gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI) &&
            LLSelectMgr::instanceExists())
        {
            LLSelectMgr* selMgr = LLSelectMgr::getInstance();
            auto selList = selMgr ? selMgr->getSelection() : nullptr;
            if (selList && !selList->isEmpty() &&
                static_cast<bool>(selMgr->mRenderHighlightSelections) &&
                gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_SELECTED))
            {
                std::size_t selChecked = 0u;
                for (auto iter = selList->begin(); iter != selList->end() && selChecked < 512u; ++iter, ++selChecked)
                {
                    const LLSelectNode* node = *iter;
                    LLViewerObject* selObj = node ? const_cast<LLViewerObject*>(node->getObject()) : nullptr;
                    if (!selObj || selObj->isDead() || selObj->isHUDAttachment()) continue;
                    LLDrawable* selDr = selObj->mDrawable.get();
                    if (!selDr || selDr->isDead()) continue;
                    LLVOVolume* selVoVol = selDr->getVOVolume();
                    if (!selDr->isState(LLDrawable::RIGGED) && (!selVoVol || !selVoVol->isRiggedMesh())) continue;
                    bool anyMissingRiggedFace = false;
                    const S32 nf = selDr->getNumFaces();
                    for (S32 fi = 0; fi < nf; ++fi)
                    {
                        if (selMgr->getTEMode() && !node->isTESelected(fi)) continue;
                        const LLFace* f = selDr->getFace(fi);
                        if (!f || !f->getVertexBuffer() || f->getGeomCount() < 3u) continue;
                        const U32 vs = f->getGeomStart();
                        if (!isVbRangeRendered(f->getVertexBuffer(), vs, vs + f->getGeomCount() - 1u))
                        {
                            anyMissingRiggedFace = true;
                            break;
                        }
                    }
                    if (anyMissingRiggedFace)
                    {
                        LLVOAvatar* rigAv = selVoVol ? selVoVol->getAvatar() : selObj->getAvatar();
                        if (!rigAv && selObj->getRootEdit())
                        {
                            rigAv = selObj->getRootEdit()->getAvatar();
                        }
                        harvestUnrenderedDrawableFaces(selObj, rigAv, 0.0f);
                    }
                }
            }
        }

        // 2C. Merge parallel-harvested 3D volume & fallback avatar meshes
        if (!sPendingDynPackJobs.empty())
        {
            flushPendingDynamicPackJobs();
        }
        for (const auto& bucket : objectBuckets)
        {
            if (bucket.draws.empty() || bucket.verts.empty() || bucket.indices.empty())
            {
                continue;
            }
            if (mergedVerts.size() + bucket.verts.size() > kMaxDirectNativeSceneVertices ||
                mergedIndices.size() + bucket.indices.size() > kMaxDirectNativeSceneIndices)
            {
                break;
            }
            const S32 vertexOffset = static_cast<S32>(mergedVerts.size());
            const U32 indexOffset = static_cast<U32>(mergedIndices.size());
            mergedVerts.insert(mergedVerts.end(), bucket.verts.begin(), bucket.verts.end());
            mergedIndices.insert(mergedIndices.end(), bucket.indices.begin(), bucket.indices.end());
            U32 bucketSubIdx = 0u;
            for (auto d : bucket.draws)
            {
                d.baseVertex += vertexOffset;
                d.firstIndex += indexOffset;
                if ((d.materialFlags & 128u) != 0u && d.pipelineKind == 2u)
                {
                    const U32 avId = (d.riggedAvatarId != 0u) ? d.riggedAvatarId : d.drawId;
                    d.riggedAvatarId = avId;
                    d.riggedSubmeshOrder = ++sAvatarRiggedSubmeshCounter[avId];
                }
                const bool hasRigidCamRelMat =
                    (d.drawId != 0u) &&
                    (d.worldMatrixCamRel[3] != 0.0f || d.worldMatrixCamRel[7] != 0.0f || d.worldMatrixCamRel[11] != 0.0f);
                const std::uint64_t step2cVelKey = hasRigidCamRelMat
                    ? makeDrawVelocityKey(0x535445503243ULL, d.drawId, bucketSubIdx)
                    : 0u;
                pushMergedDraw(d, step2cVelKey);
                ++bucketSubIdx;
            }
        }

        // Lockstep compaction for avatars deferred to async rigged packing or reusing their last complete mesh.
        // (runs AFTER flushPendingDynamicPackJobs so avatarDrawIdx is finalized, and updates
        // mergedDraws, mergedDrawVelocityKeys, sPlanarMirrorCandidateIndices, sFrameTrackedVelocityDraws,
        // sFrameGpuTexMatrixDrawsCount, and emitted3DDrawCount atomically; 0 cost when empty),
        // followed by endFrame() to seal newly opened batches for frame N+1/N+2 atomic commit.
        const bool selfHoldView = profileWorldCamera && isMainAvatarView() &&
            !hideSelfAvatarInMainView && !selfInMouselookMainView;
        if (asyncRiggedPackAllowedForRemote || selfHoldView)
        {
            auto& asyncPacker = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
            static thread_local std::vector<std::uint32_t> sDeferredAsyncAvatarIds;
            sDeferredAsyncAvatarIds.clear();
            if (asyncRiggedPackAllowedForRemote)
            {
                asyncPacker.copyDeferredAvatarsForFrame(frameNum, sDeferredAsyncAvatarIds);
                // Do not strip an already-visible 3D avatar into a blank frame (3d -> none)
                // when it has neither an active impostor billboard nor a replayable held mesh.
                if (!sDeferredAsyncAvatarIds.empty() && !regionChangedOrUnloaded && profileWorldCamera && isMainAvatarView())
                {
                    std::erase_if(sDeferredAsyncAvatarIds, [&](U32 defId) {
                        const auto idx = sRoFrameAttachmentOwners.findByAvatarLocalId(defId);
                        if (!idx || idx >= sRoFrameAvatarDecisions.size()) return false;
                        const auto& d = sRoFrameAvatarDecisions[idx];
                        if (d.isSelf) return true;
                        if (d.emitImpostorBillboard || d.useAnimatedProxy || d.suppress3DInMainView || d.emitted3DDrawCount == 0u) return false;
                        const auto it = sHeldAvatarMeshes.find(defId);
                        const auto* rec = sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
                        const bool hasHeldFallback = it != sHeldAvatarMeshes.end() && rec != nullptr &&
                            canShowHeldAvatar(d) &&
                            sameVisibleAvatar(it->second, d, rec->lastAppearanceHash, frameNum) &&
                            canReplayHeldAvatar(*this, it->second);
                        if (hasHeldFallback) return false;
                        const bool coldFirstEntry =
                            it == sHeldAvatarMeshes.end() &&
                            asyncPacker.isInImpostorTransition(defId, sRiggedBindArenaGeneration);
                        return !coldFirstEntry;
                    });
                }
            }
            const size_t firstHeldDraw = mergedDraws.size();
            U32 selfMissingFaceOwner = 0u;
            U32 selfMissingFaceCount = 0u;
            U32 selfFirstMissingLocal = 0u;
            S32 selfFirstMissingFace = -1;
            // A missing face can disappear before it produces a draw-info or an
            // async job. Use the previous complete outfit during this gap as well.
            if (!regionChangedOrUnloaded && profileWorldCamera && isMainAvatarView())
            {
                for (auto& [id, mesh] : sHeldAvatarMeshes)
                {
                    const auto idx = sRoFrameAttachmentOwners.findByAvatarLocalId(id);
                    if (!idx || idx >= sRoFrameAvatarDecisions.size()) continue;
                    const auto& d = sRoFrameAvatarDecisions[idx];
                    if (!canShowHeldAvatar(d)) continue;
                    if (d.isSelf)
                    {
                        if (selfHoldView &&
                            selfMeshHoldAllowed(mesh, d, frameNum) &&
                            (d.emitted3DDrawCount < mesh.ownerDraws || mesh.replaying))
                        {
                            for (const auto& priorFace : mesh.selfFaces)
                            {
                                if (selfFaceLostBuffer(priorFace))
                                {
                                    if (selfMissingFaceCount == 0u)
                                    {
                                        if (const auto* missingObj = gObjectList.findObject(priorFace.object))
                                            selfFirstMissingLocal = static_cast<U32>(missingObj->getLocalID());
                                        selfFirstMissingFace = priorFace.face;
                                    }
                                    ++selfMissingFaceCount;
                                }
                            }
                            if (selfMissingFaceCount > 0u)
                            {
                                selfMissingFaceOwner = id;
                                noteIncompleteMainAvatar(id, frameNum);
                            }
                        }
                        continue;
                    }
                    if (!asyncRiggedPackAllowedForRemote || d.emitted3DDrawCount >= mesh.ownerDraws ||
                        (!d.selfProximityFloorExempt && d.distSq > 18.f * 18.f)) continue;
                    const auto* rec = sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
                    if (rec && rec->lastObservedIncompleteMesh && sameVisibleAvatar(mesh, d, rec->lastAppearanceHash, frameNum))
                        noteIncompleteMainAvatar(id, frameNum);
                }
            }
            // Independent live-slice jobs leave the rest of the avatar drawable.
            // Replace those partial emits only if its preceding whole outfit can be drawn.
            if (sIncompleteFrame == frameNum && !regionChangedOrUnloaded && profileWorldCamera && isMainAvatarView())
            {
                for (const U32 id : sIncompleteAvatars)
                {
                    if (std::find(sDeferredAsyncAvatarIds.begin(), sDeferredAsyncAvatarIds.end(), id) != sDeferredAsyncAvatarIds.end()) continue;
                    const auto idx = sRoFrameAttachmentOwners.findByAvatarLocalId(id);
                    if (!idx || idx >= sRoFrameAvatarDecisions.size()) continue;
                    const auto& d = sRoFrameAvatarDecisions[idx];
                    const auto it = sHeldAvatarMeshes.find(id);
                    if (!canShowHeldAvatar(d) || d.useAnimatedProxy || it == sHeldAvatarMeshes.end() || (d.isSelf && !selfHoldView)) continue;
                    const auto* rec = d.isSelf ? nullptr : sCrowdImpostorTracker.findPtr(d.uuidLo, d.uuidHi);
                    const bool outfitMatches = (d.isSelf || rec) &&
                        sameVisibleAvatar(it->second, d, rec ? rec->lastAppearanceHash : 0u, frameNum);
                    const char* selfReplayFailReason = nullptr;
                    const bool replayReady = outfitMatches &&
                        canReplayHeldAvatar(*this, it->second, d.isSelf ? &selfReplayFailReason : nullptr);
                    if (d.isSelf)
                    {
                        static thread_local U32 sLastSelfTelemFrame = 0u;
                        static thread_local U32 sLastSelfTelemDraws = 0xFFFFFFFFu;
                        if (sLastSelfTelemFrame == 0u || frameNum >= sLastSelfTelemFrame + 60u ||
                            d.emitted3DDrawCount != sLastSelfTelemDraws)
                        {
                            sLastSelfTelemFrame = frameNum;
                            sLastSelfTelemDraws = d.emitted3DDrawCount;
                            std::array<U32, 10> sm{};
                            (void)querySelfRiggedMapStatsForFrame(frameNum, sm);
                            const U32 smMiss = sm[1] + sm[2] + sm[3] + sm[4] + sm[5] + sm[6] + sm[7] + sm[8] + sm[9];
                            LL_INFOS("Firedodo") << "[D3D12SelfAvatarTelemetry] frame=" << frameNum
                                << " local=" << d.avLocalId
                                << " expectedDraws=" << it->second.ownerDraws
                                << " emittedDraws=" << d.emitted3DDrawCount
                                << " expectedFaces=" << it->second.selfFaces.size()
                                << " missingVboFaces=" << selfMissingFaceCount
                                << " firstMissingObj=" << selfFirstMissingLocal
                                << " firstMissingFace=" << selfFirstMissingFace
                                << " outfitSame=" << outfitMatches
                                << " canReplay=" << replayReady
                                << " replayFail=" << (replayReady ? "none" : (!outfitMatches ? "outfit" : (selfReplayFailReason ? selfReplayFailReason : "unknown")))
                                << " reason=" << (id == selfMissingFaceOwner ? "face-vbo" : "rig-reload")
                                << " rigHits=" << sm[0] << " rigMiss=" << smMiss
                                << " (gate=" << sm[1] << ",unc=" << sm[2] << ",key=" << sm[3]
                                << ",mat=" << sm[4] << ",pal=" << sm[5] << ",slc=" << sm[6]
                                << ",bnd=" << sm[7] << ",tex=" << sm[8] << ",pro=" << sm[9] << ")"
                                << LL_ENDL;
                        }
                    }
                    const bool allowHoldNow = !d.isSelf || selfMeshHoldAllowed(it->second, d, frameNum);
                    if (replayReady && allowHoldNow)
                    {
                        // Publish first. Current partial draws can now be safely removed
                        // even if other avatars consume the remaining frame capacity.
                        replayHeldAvatar(*this, it->second, d, !d.isSelf,
                            d.isSelf ? (id == selfMissingFaceOwner ? "face-vbo" : "rig-reload") : nullptr);
                        sDeferredAsyncAvatarIds.push_back(id);
                    }
                }
            }
            if (!sDeferredAsyncAvatarIds.empty())
            {
                static thread_local FiredodoFlatStampSet<U32, 256u> sDeferredAsyncAvatarSet;
                sDeferredAsyncAvatarSet.clear();
                for (const U32 defAvId : sDeferredAsyncAvatarIds)
                {
                    if (defAvId != 0u)
                    {
                        sDeferredAsyncAvatarSet.insert(defAvId);
                    }
                }
                for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
                {
                    auto& dec = sRoFrameAvatarDecisions[di];
                    // Bug 5 fix: Also mark attached Animesh (LLControlAvatar) deferred whenever its
                    // owner avatar is deferred so attached Bento wings/tails/pets are stripped in lockstep.
                    if (dec.avLocalId != 0u && dec.avatarp != nullptr && dec.avatarp->isControlAvatar())
                    {
                        if (LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(dec.avatarp))
                        {
                            if (LLVOAvatar* ctrlOwnerAv = ctrlAv->getAttachedAvatar();
                                ctrlOwnerAv != nullptr && !ctrlOwnerAv->isDead())
                            {
                                const U32 ownerId = static_cast<U32>(ctrlOwnerAv->getLocalID());
                                if (ownerId != 0u && sDeferredAsyncAvatarSet.contains(ownerId))
                                {
                                    sDeferredAsyncAvatarSet.insert(dec.avLocalId);
                                }
                            }
                        }
                    }
                    if (dec.avLocalId != 0u && sDeferredAsyncAvatarSet.contains(dec.avLocalId))
                    {
                        dec.emitted3DDrawCount = 0u;
                    }
                }

                const std::size_t oldDrawCount = mergedDraws.size();
                const std::size_t oldVelKeyCount = mergedDrawVelocityKeys.size();
                const std::size_t oldPersistentMetaCount = stagedPersistentMeta.size();
                constexpr std::size_t kDroppedDrawIdx = ~std::size_t{0u};
                static thread_local std::vector<std::size_t> sDeferredDrawRemap;
                sDeferredDrawRemap.assign(oldDrawCount, kDroppedDrawIdx);

                auto isDrawOwnedByDeferredAvatar = [&](const D3D12NativeMeshDrawItem& d) noexcept -> bool {
                    if (d.isHudAttachment || d.hideInMainCameraView || d.isProxyPerVertexMaterial) return false;
                    if (d.riggedAvatarId != 0u && sDeferredAsyncAvatarSet.contains(d.riggedAvatarId))
                    {
                        return true;
                    }
                    if (d.drawId != 0u)
                    {
                        if (sDeferredAsyncAvatarSet.contains(d.drawId))
                        {
                            return true;
                        }
                        const std::uint16_t attDecIdx = sRoFrameAttachmentOwners.findByObjLocalId(d.drawId);
                        if (attDecIdx > 0u && attDecIdx < sRoFrameAvatarDecisions.size())
                        {
                            const U32 ownAvId = sRoFrameAvatarDecisions[attDecIdx].avLocalId;
                            if (ownAvId != 0u && sDeferredAsyncAvatarSet.contains(ownAvId))
                            {
                                return true;
                            }
                        }
                    }
                    return false;
                };

                std::size_t writeIdx = 0u;
                for (std::size_t oldIdx = 0u; oldIdx < oldDrawCount; ++oldIdx)
                {
                    if (oldIdx < firstHeldDraw && isDrawOwnedByDeferredAvatar(mergedDraws[oldIdx]))
                    {
                        if (mergedDraws[oldIdx].hasTexMatrix2x3 && sFrameGpuTexMatrixDrawsCount > 0u)
                        {
                            --sFrameGpuTexMatrixDrawsCount;
                        }
                        continue;
                    }
                    if (oldIdx >= firstHeldDraw || mergedDraws[oldIdx].isProxyPerVertexMaterial)
                    {
                        const auto owner = heldDrawOwnerIndex(mergedDraws[oldIdx]);
                        if (owner && owner < sRoFrameAvatarDecisions.size() &&
                            (oldIdx >= firstHeldDraw ||
                             sDeferredAsyncAvatarSet.contains(sRoFrameAvatarDecisions[owner].avLocalId)))
                        {
                            ++sRoFrameAvatarDecisions[owner].emitted3DDrawCount;
                        }
                    }
                    sDeferredDrawRemap[oldIdx] = writeIdx;
                    if (writeIdx != oldIdx)
                    {
                        mergedDraws[writeIdx] = std::move(mergedDraws[oldIdx]);
                        if (oldIdx < oldVelKeyCount)
                        {
                            mergedDrawVelocityKeys[writeIdx] = mergedDrawVelocityKeys[oldIdx];
                        }
                        if (oldIdx < oldPersistentMetaCount)
                        {
                            stagedPersistentMeta[writeIdx] = std::move(stagedPersistentMeta[oldIdx]);
                        }
                    }
                    ++writeIdx;
                }
                if (writeIdx != oldDrawCount)
                {
                    mergedDraws.resize(writeIdx);
                    if (oldVelKeyCount >= oldDrawCount)
                    {
                        mergedDrawVelocityKeys.resize(writeIdx);
                    }
                    else if (writeIdx < oldVelKeyCount)
                    {
                        mergedDrawVelocityKeys.resize(writeIdx);
                    }
                    if (oldPersistentMetaCount >= oldDrawCount || writeIdx < oldPersistentMetaCount)
                    {
                        stagedPersistentMeta.resize(writeIdx);
                    }

                    std::size_t pmWrite = 0u;
                    for (std::size_t candIdx : sPlanarMirrorCandidateIndices)
                    {
                        if (candIdx < oldDrawCount && sDeferredDrawRemap[candIdx] != kDroppedDrawIdx)
                        {
                            sPlanarMirrorCandidateIndices[pmWrite++] = sDeferredDrawRemap[candIdx];
                        }
                    }
                    sPlanarMirrorCandidateIndices.resize(pmWrite);

                    std::size_t tvWrite = 0u;
                    for (const FrameTrackedVelocityDraw& tv : sFrameTrackedVelocityDraws)
                    {
                        if (tv.drawIndex < oldDrawCount && sDeferredDrawRemap[tv.drawIndex] != kDroppedDrawIdx)
                        {
                            sFrameTrackedVelocityDraws[tvWrite++] =
                                FrameTrackedVelocityDraw{sDeferredDrawRemap[tv.drawIndex], tv.velocityKey};
                        }
                    }
                    sFrameTrackedVelocityDraws.resize(tvWrite);
                }
            }
            maintainHeldAvatarMeshes(*this, sDeferredAsyncAvatarIds, selfHoldView);
            if (asyncRiggedPackAllowedForRemote) asyncPacker.endFrame(frameNum, sRiggedBindArenaGeneration);
        }

        waterSkyLightsOut = {};
        firedodoSceneHarvestWaterSkyAndLights(
            SceneWaterSkyLightsInput{
                width,
                height,
                zFar,
                aspect,
                frameNum,
                camOriginArr,
                up,
                viewProjMat,
                waterHeight,
                cameraWaterHeight,
                cameraInsideWaterExclusion,
                regionChangedOrUnloaded,
                sStaticArenaGeneration,
                completedEep,
                skyTextureProof,
                light_input,
                pbrSkyLightingReady ? &pbrSkyLighting : nullptr,
                (renderShadowDetailSceneSetting() >= 2),
                scenePassCallbacks,
                mergedVerts,
                mergedIndices,
                mergedDraws,
                waterDrawsEmitted,
                sActiveRegionWaterSpans,
                sFrameRegionWaterEntries,
                sFrameWaterRegionDiscontinuitiesCount,
            },
            waterSkyLightsOut);
        // From here on the surfaces, the traced light and the probes see what the clouds leave of the sun.
        pbrSkyLighting.skySunlightScale *= firedodo_weather::sunScaleUnder(
            waterSkyLightsOut.weatherDaylight, pbrSkyLighting.classicMode > 0.5f);
        moveHandleTriangles = waterSkyLightsOut.moveHandleTriangles;
        rotateHandleTriangles = waterSkyLightsOut.rotateHandleTriangles;
        scaleHandleTriangles = waterSkyLightsOut.scaleHandleTriangles;
        tStep2cEnd = waterSkyLightsOut.tStep2cEnd;
        frameEepSkyParams = waterSkyLightsOut.frameEepSkyParams;
        frameEepSkyParamsReady = waterSkyLightsOut.frameEepSkyParamsReady;
        frameCloudScrollXY = waterSkyLightsOut.frameCloudScrollXY;
        frameStarBrightnessAndTime = waterSkyLightsOut.frameStarBrightnessAndTime;
        frameProjShadowCount = waterSkyLightsOut.frameProjShadowCount;
        frameProjShadowVp = waterSkyLightsOut.frameProjShadowVp;
        frameProjShadowSphere = waterSkyLightsOut.frameProjShadowSphere;

        auto& st = nativeCutoverState();
        scenePassBridgeCtx.enableResolveStep2b = true;
        localProbesOut = {};
        firedodoSceneHarvestLocalProbes(
            SceneLocalProbesInput{
                st,
                camOriginArr,
                frameNum,
                waterHeight,
                planarMirrorActive,
                planarMirrorPlaneWorld,
                sStaticArenaGeneration,
                liveGltfMatMutationEpoch(),
                sStaticWorldVolumeOctreeEpoch.load(std::memory_order_acquire),
                sLocalProbeSeedProof,
                finalGroups,
                sLocalProbes,
                sCachedManualProbeObjects,
                sCachedStep2bCandidates,
                sFrameTerrainRegions,
                waterSkyLightsOut.sunDirection,
                waterSkyLightsOut.probeLinearSun,
                waterSkyLightsOut.probeLinearAmb,
                waterSkyLightsOut.probeLinearSky,
                waterSkyLightsOut.eepSunColorAndIntensity,
                waterSkyLightsOut.eepSkyZenithAndMoon,
                waterSkyLightsOut.eepSkyHorizonAndHaze,
                waterSkyLightsOut.eepCloudColorAndDensity,
                waterSkyLightsOut.waterFogColor,
                waterSkyLightsOut.punctualLights,
                scenePassCallbacks,
            },
            localProbesOut);
        probeRegionHandle = localProbesOut.probeRegionHandle;
        probeScene = std::move(localProbesOut.probeScene);
        auto& plannedMultiProbes = localProbesOut.plannedMultiProbes;
        plannedMultiCount = localProbesOut.plannedMultiCount;

        auto mirrorReceiverWorldCenter = [this](const D3D12NativeMeshDrawItem& d) {
            const auto& m = d.worldMatrixCamRel;
            const float lx = d.hasLocalCenter ? d.localCenter[0] : 0.0f;
            const float ly = d.hasLocalCenter ? d.localCenter[1] : 0.0f;
            const float lz = d.hasLocalCenter ? d.localCenter[2] : 0.0f;
            const float cx = m[0] * lx + m[1] * ly + m[2] * lz + m[3];
            const float cy = m[4] * lx + m[5] * ly + m[6] * lz + m[7];
            const float cz = m[8] * lx + m[9] * ly + m[10] * lz + m[11];
            return std::array{camOriginArr[0] + cx, camOriginArr[1] + cy, camOriginArr[2] + cz};
        };
        auto measureMirrorDrawPlane = [this](const D3D12NativeMeshDrawItem& d,
                                                               const std::array<float, 3>& center) {
            const auto [nx, ny, nz, dw] = planarMirrorPlaneWorld;
            const auto [wx, wy, wz] = center;
            const float planeDist = std::fabs(nx * wx + ny * wy + nz * wz + dw);
            const float projHalfExt = std::fabs(nx) * d.worldHalfExtents[0] +
                                      std::fabs(ny) * d.worldHalfExtents[1] +
                                      std::fabs(nz) * d.worldHalfExtents[2];
            return std::array{planeDist, projHalfExt};
        };
        bool mirrorReceiverFullScan = false;
        const bool dxrMultiMirrorTagActive =
            !sMatchedPlanarMirrors.empty() &&
            !::firedodoIsNativeRtxBudgetSuppressed() &&
            !::firedodoHasDirectNativeDxrInitFailed() &&
            gSavedSettings.controlExists("RenderDirectXRaytracing") &&
            gSavedSettings.getBOOL("RenderDirectXRaytracing") &&
            FiredodoRenderBridge::getInstance().isDXRSupported();
        // Wave B (3.6) + Fas 19 (P0.4a) + Paket 5: Tag visible mirror receiver draw(s) across all matched
        // in-frustum mirror probes when DXR is active (eliminating single-plane angle flicker between mirrors).
        if ((planarMirrorActive || dxrMultiMirrorTagActive) && !mergedDraws.empty())
        {
            const float mox = planarMirrorOriginWorld[0];
            const float moy = planarMirrorOriginWorld[1];
            const float moz = planarMirrorOriginWorld[2];
            bool anySmoothReceiverTagged = false;
            bool anyStandaloneAlphaMirrorTagged = false;

            auto evaluateMirrorReceiverDraw = [&](std::size_t di) {
                if (di >= mergedDraws.size()) return;
                auto& d = mergedDraws[di];
                if (d.isTerrain || d.isWater || d.pipelineKind > 2u || (d.materialFlags & 128u) != 0u) return;
                const auto [wx, wy, wz] = mirrorReceiverWorldCenter(d);
                const float dhx = std::max(0.05f, d.worldHalfExtents[0]);
                const float dhy = std::max(0.05f, d.worldHalfExtents[1]);
                const float dhz = std::max(0.05f, d.worldHalfExtents[2]);
                const float maxExt = std::max({dhx, dhy, dhz, 0.25f});
                bool nearMirrorAnchor = false;
                bool matchedWinningPlanar = false;
                float bestPlaneDist = 1e9f;
                float bestProjHalfExt = 0.0f;
                const auto& activeAnchors = dxrMultiMirrorTagActive
                    ? sMatchedPlanarMirrors
                    : sCoplanarMirrorAnchors;
                if (!activeAnchors.empty())
                {
                    for (const PlanarMirrorCandAnchor& anchor : activeAnchors)
                    {
                        const float dxM = wx - anchor.origin[0];
                        const float dyM = wy - anchor.origin[1];
                        const float dzM = wz - anchor.origin[2];
                        bool insideLat = false;
                        if (anchor.halfLatA > 0.0f && anchor.halfLatB > 0.0f)
                        {
                            const float projA =
                                std::fabs(anchor.axisA[0]) * dhx +
                                std::fabs(anchor.axisA[1]) * dhy +
                                std::fabs(anchor.axisA[2]) * dhz;
                            const float projB =
                                std::fabs(anchor.axisB[0]) * dhx +
                                std::fabs(anchor.axisB[1]) * dhy +
                                std::fabs(anchor.axisB[2]) * dhz;
                            const float distA = std::fabs(dxM * anchor.axisA[0] + dyM * anchor.axisA[1] + dzM * anchor.axisA[2]);
                            const float distB = std::fabs(dxM * anchor.axisB[0] + dyM * anchor.axisB[1] + dzM * anchor.axisB[2]);
                            insideLat = (distA <= anchor.halfLatA + projA + 0.18f &&
                                         distB <= anchor.halfLatB + projB + 0.18f);
                        }
                        else
                        {
                            const float maxOriginSpan = anchor.radius + maxExt + 0.18f;
                            insideLat = ((dxM * dxM + dyM * dyM + dzM * dzM) <= maxOriginSpan * maxOriginSpan);
                        }
                        if (!insideLat) continue;
                        const float aPlaneDist = std::fabs(anchor.nx * wx + anchor.ny * wy + anchor.nz * wz + anchor.dWorld);
                        const float aProjHalf = std::fabs(anchor.nx) * d.worldHalfExtents[0] +
                                                std::fabs(anchor.ny) * d.worldHalfExtents[1] +
                                                std::fabs(anchor.nz) * d.worldHalfExtents[2];
                        if (std::max(0.0f, aPlaneDist - aProjHalf) <= 0.24f)
                        {
                            nearMirrorAnchor = true;
                            if (aPlaneDist < bestPlaneDist)
                            {
                                bestPlaneDist = aPlaneDist;
                                bestProjHalfExt = aProjHalf;
                            }
                            if (planarMirrorActive)
                            {
                                const float winDot =
                                    anchor.nx * planarMirrorPlaneWorld[0] +
                                    anchor.ny * planarMirrorPlaneWorld[1] +
                                    anchor.nz * planarMirrorPlaneWorld[2];
                                if (winDot >= 0.96f &&
                                    std::fabs(anchor.dWorld - planarMirrorPlaneWorld[3]) <= 0.25f)
                                {
                                    matchedWinningPlanar = true;
                                }
                            }
                        }
                    }
                }
                else if (planarMirrorActive)
                {
                    const float dxM = wx - mox;
                    const float dyM = wy - moy;
                    const float dzM = wz - moz;
                    const float maxOriginSpan = planarMirrorRadius + maxExt + 0.18f;
                    if ((dxM * dxM + dyM * dyM + dzM * dzM) <= maxOriginSpan * maxOriginSpan)
                    {
                        const auto [pd, phe] = measureMirrorDrawPlane(d, {wx, wy, wz});
                        if (std::max(0.0f, pd - phe) <= 0.24f)
                        {
                            nearMirrorAnchor = true;
                            matchedWinningPlanar = true;
                            bestPlaneDist = pd;
                            bestProjHalfExt = phe;
                        }
                    }
                }
                if (!nearMirrorAnchor) return;

                const float planeDist = bestPlaneDist;
                const float projHalfExt = bestProjHalfExt;
                const float intervalPlaneDist = std::max(0.0f, planeDist - projHalfExt);
                if (intervalPlaneDist > 0.24f) return;

                const bool isPbrDraw = ((d.materialFlags & 32u) != 0u);
                const bool hasOrmMap = ((d.materialFlags & 2u) != 0u);
                const float maxBaseRgb = std::max({d.baseColor[0], d.baseColor[1], d.baseColor[2]});
                const bool isLegacySolidAlphaMirror =
                    (d.pipelineKind == 2u) && firedodoIsLegacySolidAlphaMirrorDraw(d, d.materialFlags);
                if (isPbrDraw)
                {
                    if (d.pipelineKind == 2u)
                    {
                        const bool isCoplanarMetallicBlendMirror =
                            (intervalPlaneDist <= 0.12f) &&
                            (d.materialParams[1] >= 0.50f) &&
                            (d.materialParams[0] <= 0.22f);
                        if (!isLegacySolidAlphaMirror && !isCoplanarMetallicBlendMirror)
                        {
                            return;
                        }
                    }
                    else
                    {
                        const bool isMetallicOpaqueMirror = (d.materialParams[1] >= 0.50f && (d.materialParams[0] <= 0.30f || hasOrmMap));
                        const bool isDarkGlassOpaqueMirror = (maxBaseRgb <= 0.16f && (d.materialParams[0] <= 0.20f || hasOrmMap));
                        if (!isMetallicOpaqueMirror && !isDarkGlassOpaqueMirror)
                        {
                            return;
                        }
                    }
                }
                else if (d.pipelineKind == 2u)
                {
                    if (!isLegacySolidAlphaMirror)
                    {
                        return;
                    }
                }

                if (d.materialParams[0] <= 0.32f ||
                    d.materialParams[1] >= 0.50f ||
                    ((d.materialFlags & (2u | 8u)) != 0u))
                {
                    d.materialFlags |= kMatFlagPlanarMirrorReceiver;
                    anySmoothReceiverTagged = true;
                    if (isLegacySolidAlphaMirror)
                    {
                        anyStandaloneAlphaMirrorTagged = true;
                    }
                    // Only thin opaque mirror panels or legacy .dae solid-alpha mirror sheets (projHalfExt <= 0.48m)
                    // on the winning planar mirror plane hide in Pass_PlanarHeroMirror; authored translucent PBR glass stays visible!
                    if (matchedWinningPlanar &&
                        (d.pipelineKind != 2u || isLegacySolidAlphaMirror) &&
                        projHalfExt <= 0.48f && planeDist <= 0.35f)
                    {
                        d.isPlanarMirrorReceiver = true;
                    }
                }
            };

            for (std::size_t candIdx : sPlanarMirrorCandidateIndices)
            {
                evaluateMirrorReceiverDraw(candIdx);
            }
            if (!anySmoothReceiverTagged)
            {
                mirrorReceiverFullScan = true;
                for (std::size_t di = 0u; di < mergedDraws.size(); ++di)
                {
                    evaluateMirrorReceiverDraw(di);
                }
            }
            // When DXR handles opaque mirrors, skip Pass_PlanarHeroMirror unless a standalone
            // legacy solid-alpha mirror sheet needs it (eliminates double-exposure ghosting + 4-12 ms GPU cost).
            if (!anySmoothReceiverTagged || (dxrMultiMirrorTagActive && !anyStandaloneAlphaMirrorTagged))
            {
                planarMirrorActive = false;
                firedodoResetFramePlanarMirrorPortal();
            }
        }

        static const bool traceMirrors = [] {
            const char* value = std::getenv("FIREDODO_D3D12_TRACE_MIRRORS");
            return value && std::strcmp(value, "1") == 0;
        }();
        static thread_local std::chrono::steady_clock::time_point nextMirrorTrace;
        if (traceMirrors && !gSnapshot && !gCubeSnapshot && gAgent.getRegion() &&
            tSceneStart >= nextMirrorTrace && assert_main_thread())
        {
            nextMirrorTrace = tSceneStart + std::chrono::seconds(5);
            const auto [nx, ny, nz, dw] = planarMirrorPlaneWorld;
            const LLVector3 planeNormal(nx, ny, nz);
            const LLVector3 rayEnd = orig + fwd * zFar;
            LL_INFOS("FiredodoMirrorTrace") << "scene frame=" << frameNum << " camera=" << orig
                << " forward=" << fwd << " region=" << gAgent.getRegion()->getHandle()
                << " renderMirrors=" << gSavedSettings.getBOOL("RenderMirrors")
                << " renderPlanarMirrors=" << gSavedSettings.getBOOL("RenderPlanarMirrors")
                << " planarActive=" << planarMirrorActive << " winningProbe=" << sLastWinningMirrorLocalId
                << " planarMirrorPlane=" << nx << ',' << ny << ',' << nz << ',' << dw
                << " planarOrigin=" << LLVector3(planarMirrorOriginWorld.data()) << " planarRadius=" << planarMirrorRadius
                << " coplanarAnchors=" << sCoplanarMirrorAnchors.size()
                << " receiverCandidates=" << sPlanarMirrorCandidateIndices.size()
                << " receiverFullScan=" << mirrorReceiverFullScan << LL_ENDL;

            struct NearbyFace
            {
                const LLVOVolume* object;
                const LLFace* face;
                S32 faceIndex;
                MirrorTraceBounds faceBounds;
                MirrorTraceBounds drawableBounds;
                std::optional<MirrorTraceTriangleHit> rayHit;
                float distance;
            };
            std::vector<NearbyFace> nearbyFaces;
            for (S32 oi = 0, count = gObjectList.getNumObjects(); oi < count; ++oi)
            {
                auto* object = fastAsVolume(gObjectList.getObject(oi));
                if (!object || object->isDead() || object->isHUDAttachment()) continue;
                LLDrawable* drawable = object->mDrawable.get();
                const bool liveDrawable = drawable && !drawable->isDead();
                const bool isProbe = object->getReflectionProbeParams() || object->mReflectionProbe.notNull();
                if (isProbe)
                {
                    const LLVector3 pos = liveDrawable ? object->getRenderPosition() : object->getPositionAgent();
                    if ((pos - orig).lengthSquared() <= 25.f * 25.f)
                    {
                        const LLQuaternion rot = resolveEffectiveProbeRotation(
                            object, liveDrawable ? object->getRenderRotation() : object->getRotationEdit());
                        LL_INFOS("FiredodoMirrorTrace") << "probe frame=" << frameNum << " authored=1"
                            << " localID=" << object->getLocalID() << " object=" << object->getID()
                            << " region=" << (object->getRegion() ? object->getRegion()->getHandle() : 0u)
                            << " source=" << (object->mReflectionProbe ? object->mReflectionProbe->firedodoSourceSerial() : 0u)
                            << " pos=" << pos << " scale=" << object->getScale() << " rot=" << rot
                            << " isBox=" << object->getReflectionProbeIsBox() << " isMirror=" << object->getReflectionProbeIsMirror()
                            << " isDynamic=" << object->getReflectionProbeIsDynamic() << LL_ENDL;
                    }
                }
                if (!liveDrawable || !drawable->getEntry() || drawable->isState(LLDrawable::FORCE_INVISIBLE) ||
                    (isProbe && !isSinglePrimAuthoredMirrorSurface(object) &&
                     !(LLDrawPoolAlpha::sShowDebugAlpha && gSavedSettings.getBOOL("RenderReflectionProbeShowTransparent")))) continue;
                const auto drawableBounds = mirrorTraceAgentBounds(drawable->getSpatialExtents(), *drawable);
                if (!mirrorTraceViewHit(drawableBounds, orig, fwd, rayEnd)) continue;
                for (S32 fi = 0; fi < drawable->getNumFaces(); ++fi)
                {
                    const LLFace* face = drawable->getFace(fi);
                    if (!face || !face->hasGeometry()) continue;
                    const auto faceBounds = mirrorTraceAgentBounds(face->mExtents, *drawable);
                    const auto viewHit = mirrorTraceViewHit(faceBounds, orig, fwd, rayEnd);
                    if (!viewHit) continue;
                    const auto hit = viewHit->centerRay ? mirrorTraceFaceRay(*object, fi, orig, rayEnd) : std::nullopt;
                    if (!hit && viewHit->distance > 8.f) continue;
                    nearbyFaces.push_back({object, face, fi, faceBounds, drawableBounds, hit,
                                           hit ? hit->distance : viewHit->distance});
                }
            }
            for (const auto& probe : gPipeline.mReflectionMapManager.firedodoGetRegisteredProbes())
            {
                if (!probe || probe->mViewerObject) continue;
                const LLVector3 pos(probe->mOrigin.getF32ptr());
                if ((pos - orig).lengthSquared() <= 25.f * 25.f)
                {
                    LL_INFOS("FiredodoMirrorTrace") << "probe frame=" << frameNum << " authored=0 localID=0"
                        << " source=" << probe->firedodoSourceSerial() << " pos=" << pos << " radius=" << probe->mRadius
                        << " groupProbe=" << (probe->mGroup != nullptr) << " complete=" << probe->mComplete << LL_ENDL;
                }
            }
            const std::size_t faceCount = std::min<std::size_t>(15u, nearbyFaces.size());
            const auto nearestRay = std::min_element(nearbyFaces.begin(), nearbyFaces.end(),
                [](const NearbyFace& a, const NearbyFace& b) {
                    return std::tuple{!a.rayHit, a.distance} < std::tuple{!b.rayHit, b.distance};
                });
            auto sortStart = nearbyFaces.begin();
            if (nearestRay != nearbyFaces.end() && nearestRay->rayHit)
            {
                std::iter_swap(sortStart, nearestRay);
                ++sortStart;
            }
            std::partial_sort(sortStart, nearbyFaces.begin() + faceCount, nearbyFaces.end(),
                [](const NearbyFace& a, const NearbyFace& b) {
                    return std::tuple{a.distance, a.object->getID(), a.faceIndex} <
                           std::tuple{b.distance, b.object->getID(), b.faceIndex};
                });
            for (std::size_t i = 0; i < faceCount; ++i)
            {
                const auto& sample = nearbyFaces[i];
                const LLFace& face = *sample.face;
                const LLVOVolume& object = *sample.object;
                const LLDrawable& drawable = *face.getDrawable();
                const LLSpatialGroup* group = drawable.getSpatialGroup();
                const LLReflectionMap* probe = group ? group->mReflectionProbe.get() : nullptr;
                const LLTextureEntry* te = face.getTextureEntry();
                const S32 teIndex = face.getTEOffset();
                const LLUUID materialId = teIndex >= 0 && teIndex < object.getNumTEs()
                    ? object.getRenderMaterialID(static_cast<U8>(teIndex)) : LLUUID::null;
                const LLGLTFMaterial* base = te ? te->getGLTFMaterial() : nullptr;
                const auto* fetched = dynamic_cast<const LLFetchedGLTFMaterial*>(base);
                const LLGLTFMaterial* material = te ? te->getGLTFRenderMaterial() : nullptr;
                const auto* renderFetched = dynamic_cast<const LLFetchedGLTFMaterial*>(material);
                std::ostringstream line;
                line << "face frame=" << frameNum << " localID=" << object.getLocalID() << " object=" << object.getID()
                    << " region=" << (object.getRegion() ? object.getRegion()->getHandle() : 0u)
                    << " face=" << sample.faceIndex << " teIndex=" << teIndex << " facePool=" << face.getPoolType()
                    << " distance=" << sample.distance << " centerRay=" << sample.rayHit.has_value()
                    << " drawableAabb=" << sample.drawableBounds.min << ',' << sample.drawableBounds.max
                    << " faceAabb=" << sample.faceBounds.min << ',' << sample.faceBounds.max
                    << " shiny=" << (te ? static_cast<int>(te->getShiny()) : -1)
                    << " gltfMatUUID=" << materialId << " materialFetching=" << (fetched && fetched->isFetching())
                    << " materialLoaded=" << (fetched && fetched->isLoaded()) << " materialFailed=" << firedodoIsFailedFetchedGltfMaterial(base)
                    << " materialHttp403=" << firedodoGltfMaterialHttpForbidden(base)
                    << " groupProbe=" << (probe != nullptr) << " probeSource=" << (probe ? probe->firedodoSourceSerial() : 0u);
                if (probe)
                    line << " probePos=" << LLVector3(probe->mOrigin.getF32ptr()) << " probeRadius=" << probe->mRadius
                         << " probeLocalID=" << (probe->mViewerObject ? probe->mViewerObject->getLocalID() : 0u);
                if (material)
                    line << " materialBaseColor=" << material->mBaseColor << " materialRoughness=" << material->mRoughnessFactor
                         << " materialMetallic=" << material->mMetallicFactor << " alphaMode=" << static_cast<U32>(material->mAlphaMode);
                else if (te)
                    line << " legacyBaseColor=" << te->getColor();
                appendMirrorTraceTexture(line, "baseTex", material ? material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]
                    : (te ? te->getID() : LLUUID::null), renderFetched ? renderFetched->mBaseColorTexture.get() : face.getTexture());
                appendMirrorTraceTexture(line, "ormTex", material ? material->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS]
                    : LLUUID::null, renderFetched ? renderFetched->mMetallicRoughnessTexture.get() : nullptr);

                const LLVector3 faceCenter = (sample.faceBounds.min + sample.faceBounds.max) * 0.5f;
                LLVector3 aim = faceCenter - orig;
                aim.normalize();
                const LLVector3 aimEnd = faceCenter + aim * ((sample.faceBounds.max - sample.faceBounds.min).length() * 0.5f);
                const auto normalHit = sample.rayHit ? sample.rayHit : mirrorTraceFaceRay(object, sample.faceIndex, orig, aimEnd);
                line << " facePlaneDist=" << (planarMirrorActive ? std::fabs(faceCenter * planeNormal + dw) : -1.f)
                     << " planeAlign=" << (planarMirrorActive && normalHit ? std::fabs(normalHit->normal * planeNormal) : -1.f);
                U64 serial = 0u;
                U32 epoch = 0u;
                const LLVertexBuffer* vb = face.getVertexBuffer();
                if (vb) firedodoQueryVertexBufferSerialAndEpoch(vb, serial, epoch);
                line << " vbo=" << serial << " vboEpoch=" << epoch;
                if (group)
                {
                    for (const auto& [pass, batches] : group->mDrawMap)
                    {
                        if (std::any_of(batches.begin(), batches.end(), [&](const auto& batch) {
                            return batch && pbrTraceBatchContainsFace(*batch, face);
                        })) line << " renderPass=" << pass;
                    }
                }
                LL_INFOS("FiredodoMirrorTrace") << line.str() << LL_ENDL;

                const auto keys = sVboSerialToSliceKeys.find(serial);
                bool matchedDraw = false;
                if (keys != sVboSerialToSliceKeys.end() && face.getIndicesStart() >= 0)
                {
                    for (const auto key : keys->second)
                    {
                        const auto it = staticVboSliceCache.find(key);
                        if (it == staticVboSliceCache.end()) continue;
                        const auto& slice = it->second;
                        const U32 faceIndexStart = static_cast<U32>(face.getIndicesStart());
                        if (slice.vboEpoch != epoch || !slice.dxrRangeRevision || slice.vStart > face.getGeomStart() ||
                            U64{slice.vEnd} + 1u < U64{face.getGeomStart()} + face.getGeomCount() ||
                            slice.iOffset > faceIndexStart || U64{slice.iOffset} + slice.iCount < U64{faceIndexStart} + face.getIndicesCount()) continue;
                        for (std::size_t di = 0; di < mergedDraws.size(); ++di)
                        {
                            const auto& draw = mergedDraws[di];
                            if (draw.dxrSliceSourceVbo != serial || draw.dxrSliceRevision != slice.dxrRangeRevision) continue;
                            matchedDraw = true;
                            const auto [dist, halfExtent] = measureMirrorDrawPlane(draw, mirrorReceiverWorldCenter(draw));
                            const bool receiverEvaluated = planarMirrorActive && (mirrorReceiverFullScan ||
                                std::binary_search(sPlanarMirrorCandidateIndices.begin(), sPlanarMirrorCandidateIndices.end(), di));
                            LL_INFOS("FiredodoMirrorTrace") << "draw frame=" << frameNum << " object=" << object.getID()
                                << " face=" << sample.faceIndex << " teIndex=" << teIndex << " drawIndex=" << di << " drawID=" << draw.drawId
                                << " match=" << (draw.indexCount == slice.emittedIndexCount ? "source-range" : "split-source-slice")
                                << " pipelineKind=" << draw.pipelineKind << " matFlags=" << draw.materialFlags
                                << " baseColor=" << LLColor4(draw.baseColor.data()) << " roughness=" << draw.materialParams[0]
                                << " metallic=" << draw.materialParams[1] << " baseSlot=" << draw.textureSlot << " ormSlot=" << draw.ormTextureSlot
                                << " planeDist=" << (planarMirrorActive ? dist : -1.f) << " projectedHalfExtent=" << halfExtent
                                << " intervalPlaneDist=" << (planarMirrorActive ? std::max(0.f, dist - halfExtent) : -1.f)
                                << " receiverEvaluated=" << receiverEvaluated << " receiverMaterialBit=" << ((draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u)
                                << " isPlanarMirrorReceiver=" << draw.isPlanarMirrorReceiver << LL_ENDL;
                        }
                    }
                }
                if (!matchedDraw)
                    LL_INFOS("FiredodoMirrorTrace") << "draw frame=" << frameNum << " object=" << object.getID()
                        << " face=" << sample.faceIndex << " teIndex=" << teIndex << " match=unresolved"
                        << " vboRangeProcessed=" << isVbRangeRendered(vb, face.getGeomStart(),
                               U32{face.getGeomStart()} + face.getGeomCount() - 1u) << LL_ENDL;
            }
        }

        // Draw the ordered object-beacon faces as unlit translucent overlays.
        if (beaconInput && beaconInput->ready && !gPipeline.mHighlightFaces.empty())
        {
            completedCull->restoreUnconsumedWorldBeaconFaces(frameNum, gPipeline.mHighlightFaces);
        }
        const bool useCompletedBeaconFaces = beaconInput && beaconInput->ready;
        const std::span<LLFace* const> beaconFaces = useCompletedBeaconFaces ?
            std::span<LLFace* const>(beaconInput->faces) : std::span<LLFace* const>(gPipeline.mHighlightFaces);
        if (beaconInput && !gCubeSnapshot)
        {
            beaconInput->readEntries = beaconFaces.size();
            ++(useCompletedBeaconFaces ? beaconInput->explicitReads : beaconInput->legacyReads);
        }
        auto* const beaconProbe = sWorldBeaconFaceProbe;
        if (beaconProbe)
        {
            for (const LLFace* face : beaconFaces)
            {
                U32 key = 0u;
                if (face)
                {
                    for (std::size_t marker = 0u; marker < beaconProbe->watched.size(); ++marker)
                    {
                        if (face->getDrawable() == beaconProbe->watched[marker])
                        {
                            key = static_cast<U32>((marker + 1u) * 256u) + face->getTEOffset();
                            break;
                        }
                    }
                }
                beaconProbe->order.push_back(key);
            }
        }
        if (!gCubeSnapshot && !beaconFaces.empty())
        {
            if (!gSnapshot && gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_SELECTED))
            {
                static thread_local FiredodoFlatStampSet<const LLFace*, 4096u> sVisitedHighlightFaces;
                sVisitedHighlightFaces.clear();
                const std::size_t hlStartVert = mergedVerts.size();
                const std::size_t hlStartIdx = mergedIndices.size();
                float hlMinX = 1e30f, hlMinY = 1e30f, hlMinZ = 1e30f;
                float hlMaxX = -1e30f, hlMaxY = -1e30f, hlMaxZ = -1e30f;
                std::size_t hlExamined = 0u;
                constexpr std::size_t kMaxHighlightFaces = 2048u;
                constexpr std::size_t kMaxHighlightVerts = 65536u;
                constexpr std::size_t kMaxHighlightIndices = 196608u;

                const std::array<float, 16> riggedHlWorldMatCamRel = {
                    1.0f, 0.0f, 0.0f, -camOriginArr[0],
                    0.0f, 1.0f, 0.0f, -camOriginArr[1],
                    0.0f, 0.0f, 1.0f, -camOriginArr[2],
                    0.0f, 0.0f, 0.0f,  1.0f};

                for (LLFace* face : beaconFaces)
                {
                    if (hlExamined++ >= kMaxHighlightFaces) break;
                    if (!face || sVisitedHighlightFaces.contains(face)) continue;
                    sVisitedHighlightFaces.insert(face);
                    LLDrawable* drawable = face->getDrawable();
                    if (!drawable || drawable->isDead()) continue;
                    const LLViewerObject* vobj = drawable->getVObj();
                    if (!vobj || vobj->isDead() || vobj->isHUDAttachment()) continue;
                    const LLVOVolume* vov = drawable->getVOVolume();
                    const bool isRiggedHl =
                        drawable->isState(LLDrawable::RIGGED) ||
                        face->mSkinInfo.notNull() ||
                        (vov && vov->isRiggedMesh());
                    if (isRiggedHl)
                    {
                        const LLVertexBuffer* fVb = face->getVertexBuffer();
                        const U32 fVStart = face->getGeomStart();
                        for (const auto& rEntry : sFrameEmittedRiggedSlices)
                        {
                            if (fVb != nullptr && rEntry.vb == fVb && rEntry.vStart == fVStart &&
                                mergedDraws.size() < kMaxDirectNativeSceneDraws)
                            {
                                D3D12NativeMeshDrawItem hlDraw{};
                                hlDraw.drawId = static_cast<U32>(vobj->getLocalID());
                                hlDraw.firstIndex = rEntry.firstIdx;
                                hlDraw.indexCount = rEntry.indexCount;
                                hlDraw.baseVertex = rEntry.skinnedBaseVert;
                                hlDraw.textureSlot = 2u;
                                hlDraw.pipelineKind = 2u;
                                hlDraw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                                hlDraw.materialFlags =
                                    kSceneMatFlagUnlitFullbright | kMatFlagWorldHighlight | kFiredodoGpuSkinnedArenaFlag;
                                hlDraw.debugAlphaMode = 3u;
                                hlDraw.worldMatrixCamRel = riggedHlWorldMatCamRel;
                                hlDraw.baseColor = {1.0f, 0.08f, 0.04f, 0.48f};
                                hlDraw.materialParams = {1.0f, 0.0f, 0.65f, 0.0f};
                                hlDraw.texCoordScaleBias = {1.0f, 1.0f, 0.0f, 1.0f};
                                sanitizeAndPadSceneDrawCullBounds(hlDraw, true);
                                pushMergedDraw(hlDraw, 0u);
                            }
                        }
                        continue;
                    }

                    const LLViewerRegion* region = drawable->getRegion();
                    if (!drawable->isActive() && !region) continue;
                    const LLVertexBuffer* vb = face->getVertexBuffer();
                    if (!vb) continue;
                    if (firedodoIsVboColdCpuEvicted(vb))
                    {
                        (void)firedodoRequestRebuildForColdEvictedVbo(vb);
                        continue;
                    }
                    if (!vb->hasDataType(LLVertexBuffer::TYPE_VERTEX) ||
                        !vb->getMappedData() || !vb->getMappedIndices()) continue;
                    const bool idx16 = vb->getIndicesType() == GL_UNSIGNED_SHORT && vb->getIndicesStride() == 2;
                    const bool idx32 = vb->getIndicesType() == GL_UNSIGNED_INT && vb->getIndicesStride() == 4;
                    const S32 firstIdxRaw = face->getIndicesStart();
                    const U32 idxCount = (face->getIndicesCount() / 3u) * 3u;
                    const U32 vStart = face->getGeomStart();
                    const U32 vCount = face->getGeomCount();
                    if ((!idx16 && !idx32) || firstIdxRaw < 0 || idxCount < 3u || vCount < 3u ||
                        vStart + vCount > vb->getNumVerts() ||
                        static_cast<std::size_t>(firstIdxRaw) + idxCount > vb->getNumIndices()) continue;
                    if ((mergedVerts.size() - hlStartVert) + vCount > kMaxHighlightVerts ||
                        (mergedIndices.size() - hlStartIdx) + idxCount > kMaxHighlightIndices ||
                        mergedVerts.size() + vCount > kMaxDirectNativeSceneVertices ||
                        mergedIndices.size() + idxCount > kMaxDirectNativeSceneIndices) break;

                    LLMatrix4 toCamRel = drawable->isActive() ? drawable->getRenderMatrix() : region->mRenderMatrix;
                    toCamRel.translate(-orig);
                    const U8* vData = vb->getMappedData();
                    const auto* posArr = reinterpret_cast<const LLVector4a*>(vData + vb->getOffset(LLVertexBuffer::TYPE_VERTEX));
                    const U8* iData = vb->getMappedIndices();
                    const U32 outVertBase = static_cast<U32>(mergedVerts.size());
                    const std::size_t outIdxBase = mergedIndices.size();
                    bool validFaceVerts = true;
                    for (U32 vi = 0u; vi < vCount; ++vi)
                    {
                        const F32* p = posArr[vStart + vi].getF32ptr();
                        const LLVector3 pt = LLVector3(p[0], p[1], p[2]) * toCamRel;
                        if (!pt.isFinite())
                        {
                            validFaceVerts = false;
                            break;
                        }
                        hlMinX = std::min(hlMinX, pt.mV[0]);
                        hlMinY = std::min(hlMinY, pt.mV[1]);
                        hlMinZ = std::min(hlMinZ, pt.mV[2]);
                        hlMaxX = std::max(hlMaxX, pt.mV[0]);
                        hlMaxY = std::max(hlMaxY, pt.mV[1]);
                        hlMaxZ = std::max(hlMaxZ, pt.mV[2]);
                        D3D12NativeSceneVertex sv{};
                        sv.position[0] = pt.mV[0];
                        sv.position[1] = pt.mV[1];
                        sv.position[2] = pt.mV[2];
                        sv.normal[2] = 1.0f;
                        sv.color[0] = 255u;
                        sv.color[1] = 255u;
                        sv.color[2] = 255u;
                        sv.color[3] = 255u;
                        mergedVerts.push_back(sv);
                    }
                    if (!validFaceVerts)
                    {
                        mergedVerts.resize(outVertBase);
                        continue;
                    }
                    const U32 firstU = static_cast<U32>(firstIdxRaw);
                    for (U32 ii = 0u; ii + 2u < idxCount; ii += 3u)
                    {
                        const U32 r0 = idx16 ? reinterpret_cast<const U16*>(iData)[firstU + ii + 0u]
                                             : reinterpret_cast<const U32*>(iData)[firstU + ii + 0u];
                        const U32 r1 = idx16 ? reinterpret_cast<const U16*>(iData)[firstU + ii + 1u]
                                             : reinterpret_cast<const U32*>(iData)[firstU + ii + 1u];
                        const U32 r2 = idx16 ? reinterpret_cast<const U16*>(iData)[firstU + ii + 2u]
                                             : reinterpret_cast<const U32*>(iData)[firstU + ii + 2u];
                        if (r0 >= vStart && r1 >= vStart && r2 >= vStart)
                        {
                            const U32 l0 = r0 - vStart;
                            const U32 l1 = r1 - vStart;
                            const U32 l2 = r2 - vStart;
                            if (l0 < vCount && l1 < vCount && l2 < vCount)
                            {
                                mergedIndices.push_back(outVertBase + l0);
                                mergedIndices.push_back(outVertBase + l1);
                                mergedIndices.push_back(outVertBase + l2);
                            }
                        }
                    }
                    if (mergedIndices.size() == outIdxBase)
                    {
                        mergedVerts.resize(outVertBase);
                    }
                    else if (beaconProbe)
                    {
                        for (std::size_t marker = 0u; marker < beaconProbe->watched.size(); ++marker)
                        {
                            if (drawable == beaconProbe->watched[marker] && face->getTEOffset() == beaconProbe->frontFace[marker])
                            {
                                beaconProbe->frontIndices[marker] += static_cast<U32>(mergedIndices.size() - outIdxBase);
                            }
                        }
                    }
                }

                const U32 totalHlIndices = static_cast<U32>(mergedIndices.size() - hlStartIdx);
                if (totalHlIndices >= 3u && mergedDraws.size() < kMaxDirectNativeSceneDraws)
                {
                    D3D12NativeMeshDrawItem hlDraw{};
                    hlDraw.firstIndex = static_cast<U32>(hlStartIdx);
                    hlDraw.indexCount = totalHlIndices;
                    hlDraw.baseVertex = 0;
                    hlDraw.textureSlot = 2u;
                    hlDraw.pipelineKind = 2u;
                    hlDraw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                    hlDraw.materialFlags = kSceneMatFlagUnlitFullbright | kMatFlagWorldHighlight;
                    hlDraw.debugAlphaMode = 3u;
                    hlDraw.hasLocalCenter = (hlMinX <= hlMaxX);
                    if (hlDraw.hasLocalCenter)
                    {
                        hlDraw.localCenter = {
                            0.5f * (hlMinX + hlMaxX),
                            0.5f * (hlMinY + hlMaxY),
                            0.5f * (hlMinZ + hlMaxZ)};
                        hlDraw.worldHalfExtents = {
                            std::max(0.1f, 0.5f * (hlMaxX - hlMinX)),
                            std::max(0.1f, 0.5f * (hlMaxY - hlMinY)),
                            std::max(0.1f, 0.5f * (hlMaxZ - hlMinZ))};
                    }
                    hlDraw.baseColor = {1.0f, 0.08f, 0.04f, 0.48f};
                    hlDraw.materialParams = {1.0f, 0.0f, 0.65f, 0.0f};
                    hlDraw.texCoordScaleBias = {1.0f, 1.0f, 0.0f, 1.0f};
                    sanitizeAndPadSceneDrawCullBounds(hlDraw, false);
                    const auto before = mergedDraws.size();
                    pushMergedDraw(hlDraw, 0u);
                    if (beaconProbe && mergedDraws.size() == before + 1u && mergedDraws.back().debugAlphaMode == 3u &&
                        (mergedDraws.back().materialFlags & kMatFlagWorldHighlight) != 0u)
                    {
                        ++beaconProbe->staticPackets;
                        beaconProbe->packetIndices += mergedDraws.back().indexCount;
                    }
                }
                else if (mergedVerts.size() > hlStartVert || mergedIndices.size() > hlStartIdx)
                {
                    mergedVerts.resize(hlStartVert);
                    mergedIndices.resize(hlStartIdx);
                }
            }
            if (!useCompletedBeaconFaces) gPipeline.mHighlightFaces.clear();
        }
        if (useCompletedBeaconFaces && !gCubeSnapshot)
        {
            beaconInput->faces.clear();
            beaconInput->ready = false;
        }

        static thread_local std::vector<FiredodoD3D12SelectionVertex> selectionOutlineVertices;
        static thread_local std::vector<D3D12NativeSelectionOutlineItem> sFrameSelectionOutlines;
        static thread_local std::vector<D3D12NativeSceneVertex> sFrameSelectionOutlineMeshVerts;
        static thread_local std::vector<U32> sFrameSelectionOutlineMeshIndices;
        static thread_local std::vector<FiredodoD3D12SelectionVertex> sFrameSelectionOutlineHudLineVerts;
        selectionOutlineVertices.clear();
        sFrameSelectionOutlines.clear();
        sFrameSelectionOutlineMeshVerts.clear();
        sFrameSelectionOutlineMeshIndices.clear();
        sFrameSelectionOutlineHudLineVerts.clear();
        U64 selectionOutlineSourceTriangles = 0u;
        if (!gSnapshot && gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
        {
            LLSelectMgr* selectMgr = LLSelectMgr::getInstance();
            selectionOutlineSourceTriangles =
                selectMgr->collectNativeD3D12WorldSelection(orig, selectionOutlineVertices);

            // Wave C (4.2C): Harvest RIGGED / Animesh selection outlines (from SkinnedOutputArena),
            // HUD attachment selection outlines (in HUD ortho clip space), and extend world selection
            // outline budgets from 128 nodes / 16,384 tris up to 512 nodes / 131,072 tris.
            auto selList = selectMgr->getSelection();
            if (selList && !selList->isEmpty() &&
                static_cast<bool>(selectMgr->mRenderHighlightSelections) &&
                gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_SELECTED))
            {
                constexpr std::size_t kMaxOutlineNodes = 512u;
                constexpr std::uint64_t kMaxOutlineTris = 131072u;
                constexpr std::size_t kLegacySelectNodesCap = 128u;
                constexpr std::uint64_t kLegacySelectTrisCap = 16384u;
                constexpr U32 kTriEdges[6] = {0u, 1u, 1u, 2u, 2u, 0u};

                const std::array<float, 16> riggedOutlineWorldMatCamRel = {
                    1.0f, 0.0f, 0.0f, -camOriginArr[0],
                    0.0f, 1.0f, 0.0f, -camOriginArr[1],
                    0.0f, 0.0f, 1.0f, -camOriginArr[2],
                    0.0f, 0.0f, 0.0f,  1.0f};

                bool hudTransformReady = false;
                std::array<float, 16> hudRootToClipMat{};
                auto ensureHudRootToClipMatrix = [&]() noexcept -> bool {
                    if (hudTransformReady) return true;
                    if (!LLPipeline::sShowHUDAttachments || !isAgentAvatarValid() || !gAgentAvatarp->hasHUDAttachment())
                    {
                        return false;
                    }
                    const LLBBox hudBBox = gAgentAvatarp->getHUDBBox();
                    const float hudZoom = (std::isfinite(gAgentCamera.mHUDCurZoom) && gAgentCamera.mHUDCurZoom > 0.01f)
                        ? gAgentCamera.mHUDCurZoom
                        : 1.0f;
                    const float safeHudAspect = std::max(0.05f, aspect);
                    const float hudDepth = std::max(1.0f, hudBBox.getExtentLocal().mV[VX] * 1.1f);
                    const float hudCenterX = hudBBox.getCenterLocal().mV[VX];
                    const float zSign = reverseMainDepth ? 1.0f : -1.0f;
                    const float zScaleHud = zSign * (0.8f * hudZoom / hudDepth);
                    const float zBiasHud = std::clamp(0.5f - zScaleHud * hudCenterX, 0.08f, 0.92f);
                    hudRootToClipMat = {
                        0.0f,      -2.0f * hudZoom / safeHudAspect, 0.0f,           0.0f,
                        0.0f,       0.0f,                           2.0f * hudZoom, 0.0f,
                        zScaleHud,  0.0f,                           0.0f,           zBiasHud,
                        0.0f,       0.0f,                           0.0f,           1.0f};
                    // The HUD and the clicks on it follow the camera's part of the window.
                    if (camera_projection && camera_projection->mainWorld)
                    {
                        widenProjectionToWindow(hudRootToClipMat, camera_projection->windowLeft, camera_projection->windowBottom,
                                                camera_projection->windowWide, camera_projection->windowHigh);
                    }
                    hudTransformReady = true;
                    return true;
                };

                static thread_local std::vector<std::uint64_t> sEmittedRiggedOutlineSpanKeys;
                sEmittedRiggedOutlineSpanKeys.clear();

                std::size_t nodesWalked = 0u;
                std::uint64_t totalOutlineTrisEmitted = selectionOutlineSourceTriangles;
                std::uint64_t legacyWorldMeshTrisSeen = 0u;
                const bool teMode = selectMgr->getTEMode();

                for (auto iter = selList->begin();
                     iter != selList->end() && nodesWalked < kMaxOutlineNodes && totalOutlineTrisEmitted < kMaxOutlineTris;
                     ++iter, ++nodesWalked)
                {
                    LLSelectNode* node = *iter;
                    const LLViewerObject* object = node ? node->getObject() : nullptr;
                    if (!object || object->isDead() || (teMode && !node->hasSelectedTE())) continue;
                    const LLDrawable* drawable = object->mDrawable.get();
                    if (!drawable || drawable->isDead()) continue;
                    LLVOVolume* volumeObject = drawable->getVOVolume();
                    if (!volumeObject) continue;

                    LLColor4 wireCol = (object->isRootEdit()
                        ? LLSelectMgr::sSilhouetteParentColor
                        : LLSelectMgr::sSilhouetteChildColor).get();
                    wireCol.mV[VALPHA] = LLSelectMgr::sHighlightAlpha;
                    if (node->isTransient())
                    {
                        wireCol = LLSelectMgr::sContextSilhouetteColor.get();
                    }
                    LLColor4 boostedWireCol = wireCol;
                    boostedWireCol.mV[VRED] *= 2.0f;
                    boostedWireCol.mV[VGREEN] *= 2.0f;
                    boostedWireCol.mV[VBLUE] *= 2.0f;
                    boostedWireCol.mV[VALPHA] = LLSelectMgr::sHighlightAlpha;
                    const LLColor4U packedWireCol = boostedWireCol;
                    const std::array<float, 4> outlineColRGBA = {
                        std::clamp(wireCol.mV[0] * 1.4f, 0.0f, 1.0f),
                        std::clamp(wireCol.mV[1] * 1.4f, 0.0f, 1.0f),
                        std::clamp(wireCol.mV[2] * 1.4f, 0.0f, 1.0f),
                        std::clamp(wireCol.mV[3], 0.35f, 1.0f)};

                    // 1) Selected HUD attachment (4.2C)
                    if (object->isHUDAttachment())
                    {
                        if (!ensureHudRootToClipMatrix()) continue;
                        const LLVolume* volume = volumeObject->getVolume();
                        if (!volume) continue;
                        LLMatrix4 toHudRoot = volumeObject->getRelativeXform();
                        if (drawable->isActive())
                        {
                            toHudRoot *= object->getRenderMatrix();
                        }
                        const F32* hm = &toHudRoot.mMatrix[0][0];
                        const S32 faceCount = std::min({
                            static_cast<S32>(object->getNumTEs()),
                            volume->getNumVolumeFaces(),
                            SELECT_MAX_TES});
                        for (S32 te = 0; te < faceCount && totalOutlineTrisEmitted < kMaxOutlineTris; ++te)
                        {
                            if (teMode && !node->isTESelected(te)) continue;
                            const LLVolumeFace& vf = volume->getVolumeFace(te);
                            const U32 vfVerts = static_cast<U32>(std::max<S32>(0, vf.mNumVertices));
                            const U32 vfIndices = (static_cast<U32>(std::max<S32>(0, vf.mNumIndices)) / 3u) * 3u;
                            if (!vf.mPositions || !vf.mIndices || vfVerts < 3u || vfIndices < 3u) continue;
                            const std::uint64_t faceTris = vfIndices / 3u;
                            const std::uint64_t allowedTris =
                                std::min<std::uint64_t>(faceTris, kMaxOutlineTris - totalOutlineTrisEmitted);
                            if (allowedTris == 0u) break;
                            const U32 emitIdxCount = static_cast<U32>(allowedTris * 3u);

                            const U32 meshVertBase = static_cast<U32>(sFrameSelectionOutlineMeshVerts.size());
                            const U32 meshFirstIdx = static_cast<U32>(sFrameSelectionOutlineMeshIndices.size());
                            bool validHudVerts = true;
                            for (U32 vi = 0u; vi < vfVerts; ++vi)
                            {
                                const F32* lp = vf.mPositions[vi].getF32ptr();
                                const LLVector3 hp = LLVector3(lp[0], lp[1], lp[2]) * toHudRoot;
                                if (!hp.isFinite())
                                {
                                    validHudVerts = false;
                                    break;
                                }
                                D3D12NativeSceneVertex sv{};
                                sv.position[0] = hp.mV[0];
                                sv.position[1] = hp.mV[1];
                                sv.position[2] = hp.mV[2];
                                if (vf.mNormals)
                                {
                                    const F32* ln = vf.mNormals[vi].getF32ptr();
                                    float nx = ln[0] * hm[0] + ln[1] * hm[4] + ln[2] * hm[8];
                                    float ny = ln[0] * hm[1] + ln[1] * hm[5] + ln[2] * hm[9];
                                    float nz = ln[0] * hm[2] + ln[1] * hm[6] + ln[2] * hm[10];
                                    const float nLenSq = nx * nx + ny * ny + nz * nz;
                                    if (std::isfinite(nLenSq) && nLenSq > 1e-10f)
                                    {
                                        const float invL = 1.0f / std::sqrt(nLenSq);
                                        sv.normal[0] = nx * invL;
                                        sv.normal[1] = ny * invL;
                                        sv.normal[2] = nz * invL;
                                    }
                                    else
                                    {
                                        sv.normal[0] = -1.0f;
                                    }
                                }
                                else
                                {
                                    sv.normal[0] = -1.0f;
                                }
                                sv.color[0] = packedWireCol.mV[0];
                                sv.color[1] = packedWireCol.mV[1];
                                sv.color[2] = packedWireCol.mV[2];
                                sv.color[3] = packedWireCol.mV[3];
                                sFrameSelectionOutlineMeshVerts.push_back(sv);
                            }
                            if (!validHudVerts)
                            {
                                sFrameSelectionOutlineMeshVerts.resize(meshVertBase);
                                continue;
                            }
                            for (U32 ii = 0u; ii + 2u < emitIdxCount; ii += 3u)
                            {
                                const U16 i0 = vf.mIndices[ii + 0u];
                                const U16 i1 = vf.mIndices[ii + 1u];
                                const U16 i2 = vf.mIndices[ii + 2u];
                                if (i0 < vfVerts && i1 < vfVerts && i2 < vfVerts)
                                {
                                    sFrameSelectionOutlineMeshIndices.push_back(i0);
                                    sFrameSelectionOutlineMeshIndices.push_back(i1);
                                    sFrameSelectionOutlineMeshIndices.push_back(i2);
                                    if (sFrameSelectionOutlineHudLineVerts.size() + 6u <= 32768u)
                                    {
                                        const U16 triI[3] = {i0, i1, i2};
                                        for (U32 ei : kTriEdges)
                                        {
                                            const auto& hp = sFrameSelectionOutlineMeshVerts[meshVertBase + triI[ei]].position;
                                            const float cx = hudRootToClipMat[1] * hp[1] + hudRootToClipMat[3];
                                            const float cy = hudRootToClipMat[6] * hp[2] + hudRootToClipMat[7];
                                            const float cz = std::clamp(hudRootToClipMat[8] * hp[0] + hudRootToClipMat[11], 0.05f, 0.95f);
                                            sFrameSelectionOutlineHudLineVerts.push_back({
                                                {cx, cy, cz},
                                                {packedWireCol.mV[0], packedWireCol.mV[1], packedWireCol.mV[2], packedWireCol.mV[3]}});
                                        }
                                    }
                                }
                            }
                            const U32 actualIdxCount =
                                static_cast<U32>(sFrameSelectionOutlineMeshIndices.size()) - meshFirstIdx;
                            if (actualIdxCount < 3u)
                            {
                                sFrameSelectionOutlineMeshVerts.resize(meshVertBase);
                                sFrameSelectionOutlineMeshIndices.resize(meshFirstIdx);
                                continue;
                            }
                            D3D12NativeSelectionOutlineItem item{};
                            item.useOutlineMeshBuffer = true;
                            item.isHudSpace = true;
                            item.skinnedVertexOffset = static_cast<S32>(meshVertBase);
                            item.indexOffset = meshFirstIdx;
                            item.firstIndex = meshFirstIdx;
                            item.indexCount = actualIdxCount;
                            item.outlineThicknessPx = 2.0f;
                            item.outlineColorRGBA = outlineColRGBA;
                            item.worldMatrixCamRel = hudRootToClipMat;
                            sFrameSelectionOutlines.push_back(item);
                            totalOutlineTrisEmitted += actualIdxCount / 3u;
                        }
                        continue;
                    }

                    // 2) Selected Rigged Mesh / Animesh (4.2C â€” active GPU-skinned slice in SkinnedOutputArena)
                    const bool isRiggedSel =
                        drawable->isState(LLDrawable::RIGGED) || volumeObject->isRiggedMesh();
                    if (isRiggedSel)
                    {
                        const U32 selLocalObjId = static_cast<U32>(object->getLocalID());
                        const S32 faceCount = std::min({
                            static_cast<S32>(object->getNumTEs()),
                            drawable->getNumFaces(),
                            SELECT_MAX_TES});
                        bool matchedAnyFace = false;
                        for (S32 te = 0; te < faceCount && totalOutlineTrisEmitted < kMaxOutlineTris; ++te)
                        {
                            if (teMode && !node->isTESelected(te)) continue;
                            const LLFace* face = drawable->getFace(te);
                            const LLVertexBuffer* fVb = face ? face->getVertexBuffer() : nullptr;
                            if (!fVb) continue;
                            const U32 fVStart = face->getGeomStart();
                            for (const auto& rEntry : sFrameEmittedRiggedSlices)
                            {
                                if (rEntry.vb != fVb || rEntry.vStart != fVStart || rEntry.indexCount < 3u) continue;
                                const std::uint64_t spanKey =
                                    (static_cast<std::uint64_t>(static_cast<U32>(rEntry.skinnedBaseVert)) << 32u) |
                                    static_cast<std::uint64_t>(rEntry.firstIdx);
                                if (std::find(
                                        sEmittedRiggedOutlineSpanKeys.begin(),
                                        sEmittedRiggedOutlineSpanKeys.end(),
                                        spanKey) != sEmittedRiggedOutlineSpanKeys.end())
                                {
                                    matchedAnyFace = true;
                                    continue;
                                }
                                sEmittedRiggedOutlineSpanKeys.push_back(spanKey);
                                D3D12NativeSelectionOutlineItem item{};
                                item.useSkinnedArena = true;
                                item.isHudSpace = false;
                                item.skinnedVertexOffset = rEntry.skinnedBaseVert;
                                item.indexOffset = rEntry.firstIdx;
                                item.firstIndex = rEntry.firstIdx;
                                item.indexCount = rEntry.indexCount;
                                item.outlineThicknessPx = 2.0f;
                                item.outlineColorRGBA = outlineColRGBA;
                                item.worldMatrixCamRel = riggedOutlineWorldMatCamRel;
                                sFrameSelectionOutlines.push_back(item);
                                totalOutlineTrisEmitted += rEntry.indexCount / 3u;
                                matchedAnyFace = true;
                                if (totalOutlineTrisEmitted >= kMaxOutlineTris) break;
                            }
                        }
                        if (!matchedAnyFace && !teMode && selLocalObjId != 0u)
                        {
                            for (const auto& rEntry : sFrameEmittedRiggedSlices)
                            {
                                if (rEntry.localObjId != selLocalObjId || rEntry.indexCount < 3u) continue;
                                const std::uint64_t spanKey =
                                    (static_cast<std::uint64_t>(static_cast<U32>(rEntry.skinnedBaseVert)) << 32u) |
                                    static_cast<std::uint64_t>(rEntry.firstIdx);
                                if (std::find(
                                        sEmittedRiggedOutlineSpanKeys.begin(),
                                        sEmittedRiggedOutlineSpanKeys.end(),
                                        spanKey) != sEmittedRiggedOutlineSpanKeys.end())
                                {
                                    continue;
                                }
                                sEmittedRiggedOutlineSpanKeys.push_back(spanKey);
                                D3D12NativeSelectionOutlineItem item{};
                                item.useSkinnedArena = true;
                                item.isHudSpace = false;
                                item.skinnedVertexOffset = rEntry.skinnedBaseVert;
                                item.indexOffset = rEntry.firstIdx;
                                item.firstIndex = rEntry.firstIdx;
                                item.indexCount = rEntry.indexCount;
                                item.outlineThicknessPx = 2.0f;
                                item.outlineColorRGBA = outlineColRGBA;
                                item.worldMatrixCamRel = riggedOutlineWorldMatCamRel;
                                sFrameSelectionOutlines.push_back(item);
                                totalOutlineTrisEmitted += rEntry.indexCount / 3u;
                                if (totalOutlineTrisEmitted >= kMaxOutlineTris) break;
                            }
                        }
                        continue;
                    }

                    // 3) Unrigged World Selection Cap Extension (nodes 128..511 and tris 16,385..131,072)
                    const LLVolume* volume = volumeObject->getVolume();
                    const LLViewerRegion* region = object->getRegion();
                    if (!volume || (!drawable->isActive() && !region)) continue;
                    if (!volumeObject->isMesh())
                    {
                        if (nodesWalked < kLegacySelectNodesCap) continue;
                        volumeObject->generateSilhouette(node, orig);
                        LLMatrix4 primToCamRel;
                        if (drawable->isActive())
                        {
                            primToCamRel = object->getRenderMatrix();
                        }
                        primToCamRel.translate(-orig);
                        const auto& pts = node->mSilhouetteVertices;
                        const std::size_t lineCnt = std::min<std::size_t>(pts.size() / 2u, 4096u);
                        for (std::size_t li = 0u; li < lineCnt; ++li)
                        {
                            const LLVector3 a = pts[li * 2u] * primToCamRel;
                            const LLVector3 b = pts[li * 2u + 1u] * primToCamRel;
                            if (a.isFinite() && b.isFinite())
                            {
                                selectionOutlineVertices.push_back({
                                    {a.mV[0], a.mV[1], a.mV[2]},
                                    {packedWireCol.mV[0], packedWireCol.mV[1], packedWireCol.mV[2], packedWireCol.mV[3]}});
                                selectionOutlineVertices.push_back({
                                    {b.mV[0], b.mV[1], b.mV[2]},
                                    {packedWireCol.mV[0], packedWireCol.mV[1], packedWireCol.mV[2], packedWireCol.mV[3]}});
                            }
                        }
                        continue;
                    }

                    LLMatrix4 meshToCamRel = volumeObject->getRelativeXform();
                    if (drawable->isActive())
                    {
                        meshToCamRel *= object->getRenderMatrix();
                    }
                    else
                    {
                        meshToCamRel.translate(region->getOriginAgent());
                    }
                    meshToCamRel.translate(-orig);

                    const S32 faceCount = std::min({
                        static_cast<S32>(object->getNumTEs()),
                        drawable->getNumFaces(),
                        volume->getNumVolumeFaces(),
                        SELECT_MAX_TES});
                    for (S32 te = 0; te < faceCount && totalOutlineTrisEmitted < kMaxOutlineTris; ++te)
                    {
                        if (!node->isTESelected(te)) continue;
                        const LLVolumeFace& vf = volume->getVolumeFace(te);
                        const std::uint64_t faceTris = static_cast<std::uint64_t>(std::max<S32>(0, vf.mNumIndices)) / 3u;
                        if (!vf.mPositions || !vf.mIndices || vf.mNumVertices <= 0 || faceTris == 0u) continue;
                        const bool coveredByLegacyCap =
                            (nodesWalked < kLegacySelectNodesCap) &&
                            (legacyWorldMeshTrisSeen + faceTris <= kLegacySelectTrisCap);
                        legacyWorldMeshTrisSeen += faceTris;
                        if (coveredByLegacyCap) continue;

                        const std::uint64_t emitTris =
                            std::min<std::uint64_t>(faceTris, kMaxOutlineTris - totalOutlineTrisEmitted);
                        for (std::uint64_t ti = 0u; ti < emitTris; ++ti)
                        {
                            const std::uint64_t srcTri = (2u * ti + 1u) * faceTris / (2u * emitTris);
                            const U16* triIdx = vf.mIndices + srcTri * 3u;
                            LLVector3 corners[3];
                            bool finiteTri = true;
                            for (int ci = 0; ci < 3; ++ci)
                            {
                                if (triIdx[ci] >= vf.mNumVertices)
                                {
                                    finiteTri = false;
                                    break;
                                }
                                const F32* p = vf.mPositions[triIdx[ci]].getF32ptr();
                                corners[ci] = LLVector3(p[0], p[1], p[2]) * meshToCamRel;
                                if (!corners[ci].isFinite())
                                {
                                    finiteTri = false;
                                    break;
                                }
                            }
                            if (!finiteTri) continue;
                            for (U32 ei : kTriEdges)
                            {
                                const LLVector3& ep = corners[ei];
                                selectionOutlineVertices.push_back({
                                    {ep.mV[0], ep.mV[1], ep.mV[2]},
                                    {packedWireCol.mV[0], packedWireCol.mV[1], packedWireCol.mV[2], packedWireCol.mV[3]}});
                            }
                        }
                        totalOutlineTrisEmitted += emitTris;
                        selectionOutlineSourceTriangles += emitTris;
                    }
                }
            }
        }

        if (selectionFaceOverlay.enabled)
        {
            auto selected = LLSelectMgr::getInstance()->getSelection();
            const auto startVertex = mergedVerts.size();
            const auto startIndex = mergedIndices.size();
            constexpr std::size_t maxSelectionNodes = 512;
            constexpr std::size_t maxSelectionVertices = 262144;
            std::size_t remainingIndices = 393216;
            std::size_t examinedNodes = 0;
            for (auto iter = selected->begin(); iter != selected->end(); ++iter)
            {
                if (examinedNodes++ == maxSelectionNodes || remainingIndices < 3u) break;
                const LLSelectNode* node = *iter;
                const LLViewerObject* object = node ? node->getObject() : nullptr;
                if (!object || object->isDead() || object->isHUDAttachment() || !node->hasSelectedTE()) continue;
                LLDrawable* drawable = object->mDrawable.get();
                if (!drawable || drawable->isDead() || drawable->isState(LLDrawable::RIGGED) ||
                    !drawable->getSpatialGroup()) continue;
                const LLVOVolume* volume = drawable->getVOVolume();
                if (!volume || volume->isRiggedMesh()) continue;
                const LLViewerRegion* region = drawable->getRegion();
                if (!drawable->isActive() && !region) continue;
                LLMatrix4 toCameraRelative = drawable->isActive() ? drawable->getRenderMatrix() : region->mRenderMatrix;
                toCameraRelative.translate(-orig);

                const S32 faces = std::min({static_cast<S32>(object->getNumTEs()), object->getNumFaces(),
                    drawable->getNumFaces(), SELECT_MAX_TES});
                for (S32 te = 0; te < faces; ++te)
                {
                    if (!node->isTESelected(te)) continue;
                    ++selectionFaceOverlay.selectedFaces;
                    const LLFace* face = drawable->getFace(te);
                    if (!face) continue;
                    const LLTextureEntry* entry = face->getTextureEntry();
                    const bool gltf = entry && entry->getGLTFRenderMaterial();
                    const LLVertexBuffer* buffer = face->getSelectionVertexBuffer();
                    if (gltf && drawable->isState(LLDrawable::REBUILD_VOLUME)) continue;
                    if (!buffer)
                    {
                        // Prepare the special PBR selector UVs through the normal CPU geometry build.
                        if (gltf && face->getVertexBuffer()) gPipeline.markRebuild(drawable, LLDrawable::REBUILD_VOLUME);
                        continue;
                    }
                    if (firedodoIsVboColdCpuEvicted(buffer))
                    {
                        firedodoPinVboPreventColdCpuEviction(buffer);
                        if (face->getVertexBuffer())
                        {
                            firedodoPinVboPreventColdCpuEviction(face->getVertexBuffer());
                        }
                        gPipeline.markRebuild(drawable, LLDrawable::REBUILD_VOLUME);
                        continue;
                    }
                    if (!buffer->hasDataType(LLVertexBuffer::TYPE_VERTEX) ||
                        !buffer->hasDataType(LLVertexBuffer::TYPE_TEXCOORD0) ||
                        !buffer->getMappedData() || !buffer->getMappedIndices()) continue;
                    const bool indices16 = buffer->getIndicesType() == GL_UNSIGNED_SHORT && buffer->getIndicesStride() == 2;
                    const bool indices32 = buffer->getIndicesType() == GL_UNSIGNED_INT && buffer->getIndicesStride() == 4;
                    const S32 first = face->getIndicesStart();
                    const U32 count = (face->getIndicesCount() / 3u) * 3u;
                    const U32 geomStart = face->getGeomStart();
                    const U32 geomEnd = geomStart + face->getGeomCount();
                    if ((!indices16 && !indices32) || first < 0 || count < 3u || count > remainingIndices ||
                        static_cast<std::size_t>(first) + count > buffer->getNumIndices() ||
                        geomEnd > buffer->getNumVerts() || geomEnd - geomStart < 3u ||
                        mergedIndices.size() + count > kMaxDirectNativeSceneIndices) continue;

                    const auto* indexData = buffer->getMappedIndices();
                    const auto readIndex = [&](U32 offset) -> U32 {
                        const auto i = static_cast<U32>(first) + offset;
                        return indices16 ? reinterpret_cast<const U16*>(indexData)[i]
                                         : reinterpret_cast<const U32*>(indexData)[i];
                    };
                    remainingIndices -= count;
                    U32 firstUsedVertex = geomEnd;
                    U32 lastUsedVertex = geomStart;
                    for (U32 i = 0; i < count; ++i)
                    {
                        const U32 index = readIndex(i);
                        firstUsedVertex = std::min(firstUsedVertex, index);
                        lastUsedVertex = std::max(lastUsedVertex, index);
                    }
                    if (firstUsedVertex < geomStart || lastUsedVertex >= geomEnd) continue;
                    const U32 vertexCount = lastUsedVertex - firstUsedVertex + 1u;
                    if (mergedVerts.size() - startVertex + vertexCount > maxSelectionVertices ||
                        mergedVerts.size() + vertexCount > kMaxDirectNativeSceneVertices) continue;

                    const auto* data = buffer->getMappedData();
                    const auto* positions = reinterpret_cast<const LLVector4a*>(data + buffer->getOffset(LLVertexBuffer::TYPE_VERTEX));
                    const auto* coords = reinterpret_cast<const LLVector2*>(data + buffer->getOffset(LLVertexBuffer::TYPE_TEXCOORD0));
                    const auto vertexBase = static_cast<U32>(mergedVerts.size());
                    for (U32 i = firstUsedVertex; i <= lastUsedVertex; ++i)
                    {
                        const LLVector3 point = LLVector3(positions[i][0], positions[i][1], positions[i][2]) * toCameraRelative;
                        const LLVector2& uv = coords[i];
                        if (!point.isFinite() || !uv.isFinite()) break;
                        D3D12NativeSceneVertex vertex;
                        std::copy_n(point.mV, 3u, vertex.position);
                        std::copy_n(uv.mV, 2u, vertex.uv);
                        mergedVerts.push_back(vertex);
                    }
                    if (mergedVerts.size() != vertexBase + vertexCount)
                    {
                        mergedVerts.resize(vertexBase);
                        continue;
                    }
                    for (U32 i = 0; i < count; ++i)
                    {
                        mergedIndices.push_back(vertexBase + (readIndex(i) - firstUsedVertex));
                    }
                }
            }
            selectionFaceOverlay.candidateIndexCount = static_cast<U32>(mergedIndices.size() - startIndex);
            if (selectionFaceOverlay.candidateIndexCount != 0u &&
                harvestedTextureKeys.matchesWorldSlotKey(selectionFaceOverlay.textureSlot, selectionFaceOverlay.textureKey) &&
                cachedWorldTextureSlotMatchesKey(selectionFaceOverlay.textureSlot, selectionFaceOverlay.textureKey))
            {
                selectionFaceOverlay.firstIndex = static_cast<U32>(startIndex);
                selectionFaceOverlay.indexCount = selectionFaceOverlay.candidateIndexCount;
            }
            else if (selectionFaceOverlay.candidateIndexCount != 0u)
            {
                mergedVerts.resize(startVertex);
                mergedIndices.resize(startIndex);
            }
        }

        // #358 P1 + Fas 19 (P0.4a): Evaluate previous-frame world matrices ONLY on sFrameTrackedVelocityDraws (0 linear scan of mergedDraws!)
        {
            struct MovingDrawPrevMat
            {
                U32 drawIdx = 0u;
                std::array<float, 16> prevMat{};
            };
            static thread_local std::vector<MovingDrawPrevMat> sMovingDrawPrevMats;
            sMovingDrawPrevMats.clear();

            const std::size_t totalVelocityDraws = mergedDraws.size();
            const D3D12NativeMeshDrawItem* const drawsPtr = mergedDraws.data();
            U32 movingVelocityDrawPrefixCount = 0u;

            for (const FrameTrackedVelocityDraw& tv : sFrameTrackedVelocityDraws)
            {
                const std::size_t di = tv.drawIndex;
                const std::uint64_t vKey = tv.velocityKey;
                if (vKey == 0u || di >= totalVelocityDraws)
                {
                    continue;
                }
                const auto& currMat = drawsPtr[di].worldMatrixCamRel;
                bool hasDistinctPrevMat = false;
                std::array<float, 16> outPrevMat = currMat;
                auto& slot = sPrevDrawWorldMatricesByKey.findOrAllocate(vKey);
                if (!frameCameraTeleportCut32m &&
                    slot.lastFrameNum != 0u &&
                    slot.lastFrameNum < frameNum &&
                    (frameNum - slot.lastFrameNum) <= 2u)
                {
                    std::array<float, 16> candidatePrev = slot.prevWorldMatCamRel;
                    candidatePrev[3] += preCheckCamDx;
                    candidatePrev[7] += preCheckCamDy;
                    candidatePrev[11] += preCheckCamDz;
                    const float objDx = currMat[3] - candidatePrev[3];
                    const float objDy = currMat[7] - candidatePrev[7];
                    const float objDz = currMat[11] - candidatePrev[11];
                    const float objJumpSq = objDx * objDx + objDy * objDy + objDz * objDz;
                    if (std::isfinite(objJumpSq) && objJumpSq <= (32.0f * 32.0f))
                    {
                        for (std::size_t mi = 0u; mi < 12u; ++mi)
                        {
                            if (std::fabs(candidatePrev[mi] - currMat[mi]) > 1e-5f)
                            {
                                hasDistinctPrevMat = true;
                                break;
                            }
                        }
                        if (hasDistinctPrevMat)
                        {
                            outPrevMat = candidatePrev;
                        }
                    }
                }
                if (slot.lastFrameNum < frameNum)
                {
                    slot.prevWorldMatCamRel = currMat;
                    slot.lastFrameNum = frameNum;
                }
                if (hasDistinctPrevMat)
                {
                    sMovingDrawPrevMats.push_back(MovingDrawPrevMat{static_cast<U32>(di), outPrevMat});
                    movingVelocityDrawPrefixCount = std::max<U32>(movingVelocityDrawPrefixCount, static_cast<U32>(di + 1u));
                }
            }

            if (movingVelocityDrawPrefixCount > 0u)
            {
                sPrevDrawWorldMatricesCamRel16f.resize(static_cast<std::size_t>(movingVelocityDrawPrefixCount) * 16u);
                float* const prevMatsDstPtr = sPrevDrawWorldMatricesCamRel16f.data();
                for (U32 di = 0u; di < movingVelocityDrawPrefixCount; ++di)
                {
                    std::memcpy(
                        prevMatsDstPtr + static_cast<std::size_t>(di) * 16u,
                        drawsPtr[di].worldMatrixCamRel.data(),
                        16u * sizeof(float));
                }
                for (const MovingDrawPrevMat& mv : sMovingDrawPrevMats)
                {
                    std::memcpy(
                        prevMatsDstPtr + static_cast<std::size_t>(mv.drawIdx) * 16u,
                        mv.prevMat.data(),
                        16u * sizeof(float));
                }
            }

            sLastVelocityCamOrigin = camOriginArr;
            sHasLastVelocityCamOrigin = true;
            sD3D12GpuSkinningDrawsLastFrame = riggedArenaDrawsEmittedThisFrame;

            firedodoPublishDirectNativeGpuSkinAndVelocityPacketSwapDeltas(
                sRiggedBindArenaGeneration,
                sRiggedBindArenaTotalVerts,
                sRiggedBindArenaTotalIndices,
                sRiggedBindArenaDeltaVerts,
                sRiggedBindArenaDeltaIndices,
                sFrameGpuSkinJobs.empty() ? nullptr : reinterpret_cast<const std::uint32_t*>(sFrameGpuSkinJobs.data()),
                static_cast<std::uint32_t>(sFrameGpuSkinJobs.size()),
                sSkinnedOutputArenaTotalVerts,
                sCurrBonePaletteFloat4,
                sPrevBonePaletteFloat4,
                sPrevDrawWorldMatricesCamRel16f,
                movingVelocityDrawPrefixCount,
                sRiggedBindCopyVertSpans.empty() ? nullptr : sRiggedBindCopyVertSpans.data(),
                static_cast<std::uint32_t>(sRiggedBindCopyVertSpans.size()),
                sRiggedBindCopyIdxSpans.empty() ? nullptr : sRiggedBindCopyIdxSpans.data(),
                static_cast<std::uint32_t>(sRiggedBindCopyIdxSpans.size()));

            sRiggedBindCopyVertSpans.clear();
            sRiggedBindCopyIdxSpans.clear();
            if (sRiggedBindCopyVertSpans.capacity() > 4096u)
            {
                std::vector<FiredodoRiggedBindCopySpan>().swap(sRiggedBindCopyVertSpans);
            }
            if (sRiggedBindCopyIdxSpans.capacity() > 4096u)
            {
                std::vector<FiredodoRiggedBindCopySpan>().swap(sRiggedBindCopyIdxSpans);
            }

            // Paket K: Keep delta staging buffers warm (up to 1M verts / 3M indices in RAM)
            // with 300-frame idle dwell before shrinking so consecutive heavy avatar arrivals
            // avoid 38-59 ms VirtualAlloc/page-fault storms inside 2bAv.map; still freed
            // immediately on region unload (sRiggedBindArenaTotalVerts == 0).
            static thread_local U32 sRigDeltaVertHighIdleFrames = 0u;
            static thread_local U32 sRigDeltaIdxHighIdleFrames = 0u;
            constexpr std::size_t kKeepWarmRigDeltaVertCap = 1048576u;
            constexpr std::size_t kKeepWarmRigDeltaIdxCap = 3145728u;
            constexpr U32 kRigDeltaShrinkDwellFrames = 300u;
            const std::size_t usedDeltaVerts = sRiggedBindArenaDeltaVerts.size();
            const std::size_t usedDeltaIdx = sRiggedBindArenaDeltaIndices.size();
            sRiggedBindArenaDeltaVerts.clear();
            sRiggedBindArenaDeltaIndices.clear();
            if (sRiggedBindArenaDeltaVerts.capacity() > kKeepWarmRigDeltaVertCap &&
                usedDeltaVerts <= (kKeepWarmRigDeltaVertCap / 2u))
            {
                if (++sRigDeltaVertHighIdleFrames >= kRigDeltaShrinkDwellFrames)
                {
                    std::vector<GpuRiggedBindVertex64>().swap(sRiggedBindArenaDeltaVerts);
                    sRigDeltaVertHighIdleFrames = 0u;
                }
            }
            else
            {
                sRigDeltaVertHighIdleFrames = 0u;
            }
            if (sRiggedBindArenaDeltaIndices.capacity() > kKeepWarmRigDeltaIdxCap &&
                usedDeltaIdx <= (kKeepWarmRigDeltaIdxCap / 2u))
            {
                if (++sRigDeltaIdxHighIdleFrames >= kRigDeltaShrinkDwellFrames)
                {
                    std::vector<U32>().swap(sRiggedBindArenaDeltaIndices);
                    sRigDeltaIdxHighIdleFrames = 0u;
                }
            }
            else
            {
                sRigDeltaIdxHighIdleFrames = 0u;
            }
            if (sRiggedBindArenaTotalVerts == 0u)
            {
                sRiggedArrivalBurstFrames = 0u;
                sRigDeltaVertHighIdleFrames = 0u;
                sRigDeltaIdxHighIdleFrames = 0u;
                std::vector<GpuRiggedBindVertex64>().swap(sRiggedBindArenaDeltaVerts);
                std::vector<U32>().swap(sRiggedBindArenaDeltaIndices);
                std::vector<GpuRiggedBindVertex64>().swap(sBuildSliceBindVertsScratch);
                std::vector<U32>().swap(sBuildSliceLocalIndicesScratch);
            }
            else
            {
                sRiggedArrivalBurstFrames = std::min<U32>(sRiggedArrivalBurstFrames + 1u, 1000000u);
            }
            if (sLiveRiggedCpuStagingBytes > kMaxRetainedRiggedCpuStagingHeapBytes)
            {
                for (auto& kv : sRiggedSliceCache)
                {
                    auto& r = kv.second;
                    if (r.accountedStagingHeapBytes == 0u) continue;
                    const bool uploadedToArena =
                        (r.riggedArenaGeneration == sRiggedBindArenaGeneration && r.emittedIndexCount >= 3u);
                    const bool staleCpuStaging = (r.vboSerial != 0u && frameNum > r.lastUsedFrame + 2u);
                    if (uploadedToArena || staleCpuStaging)
                    {
                        if (!r.bindVerts.empty() || r.bindVerts.capacity() > 0u)
                        {
                            std::vector<GpuRiggedBindVertex64>().swap(r.bindVerts);
                        }
                        if (!r.localIndices.empty() || r.localIndices.capacity() > 0u)
                        {
                            std::vector<U32>().swap(r.localIndices);
                        }
                        if (uploadedToArena)
                        {
                            std::vector<D3D12NativeSceneVertex>().swap(r.skinnedVerts);
                            std::vector<D3D12PreunpackedRiggedWeight>().swap(r.unpackedWeights);
                        }
                        syncRiggedSliceHeapBytes(r);
                        if (sLiveRiggedCpuStagingBytes <= (kMaxRetainedRiggedCpuStagingHeapBytes / 2u))
                        {
                            break;
                        }
                    }
                }
            }
        }

        const U64 o1SliceBytes =
            static_cast<U64>(staticVboSliceCache.bucket_count()) * sizeof(void*) +
            static_cast<U64>(staticVboSliceCache.size()) * sizeof(std::remove_reference_t<decltype(staticVboSliceCache)>::value_type) +
            sLiveStaticSliceHeapBytes;
        const U32 o1SliceCount = static_cast<U32>(staticVboSliceCache.size());
        const U64 o1RiggedBytes =
            static_cast<U64>(sRiggedSliceCache.bucket_count()) * sizeof(void*) +
            static_cast<U64>(sRiggedSliceCache.size()) * sizeof(std::remove_reference_t<decltype(sRiggedSliceCache)>::value_type) +
            sLiveRiggedSliceHeapBytes;
        const U32 o1RiggedCount = static_cast<U32>(sRiggedSliceCache.size());
        st.liveSliceCacheBytesAtomic.store(o1SliceBytes, std::memory_order_relaxed);
        st.liveSliceCacheCountAtomic.store(o1SliceCount, std::memory_order_relaxed);
        st.liveRiggedCacheBytesAtomic.store(o1RiggedBytes, std::memory_order_relaxed);
        st.liveRiggedCacheCountAtomic.store(o1RiggedCount, std::memory_order_relaxed);

        // Follow a known grass object even when it cannot be selected because it
        // never became a drawable. Neither the cache lookup nor the trace loads it.
        struct GrassTraceTarget
        {
            LLUUID id;
            U32 localId = 0u;
        };
        static const GrassTraceTarget grassTraceTarget = [] {
            GrassTraceTarget target;
            if (const char* uuid = std::getenv("FIREDODO_D3D12_TRACE_GRASS_OBJECT"))
            {
                target.id.set(uuid, false);
            }
            if (const char* localId = std::getenv("FIREDODO_D3D12_TRACE_GRASS_LOCAL_ID"))
            {
                const char* end = localId + std::strlen(localId);
                const auto parsed = std::from_chars(localId, end, target.localId);
                if (parsed.ec != std::errc{} || parsed.ptr != end) target.localId = 0u;
            }
            return target;
        }();
        static U32 grassTraceSamples = 0u;
        static std::chrono::steady_clock::time_point nextGrassTrace;
        traceGrassThisFrame = false;
        grassAtlasKey = 0u;
        if (grassTraceTarget.id.notNull() && !gSnapshot && grassTraceSamples < 120u &&
            tSceneStart >= nextGrassTrace && assert_main_thread())
        {
            traceGrassThisFrame = true;
            ++grassTraceSamples;
            nextGrassTrace = tSceneStart + std::chrono::seconds(2);
            LLViewerObject* object = gObjectList.findObject(grassTraceTarget.id);
            const bool grassLoaded = object && !object->isDead() && object->getPCode() == LL_PCODE_LEGACY_GRASS;
            LLViewerRegion* traceRegion = grassLoaded ? object->getRegion() : gAgent.getRegion();
            const U32 localId = grassLoaded ? object->getLocalID() : grassTraceTarget.localId;
            const LLVOCacheEntry* cache = traceRegion && localId != 0u
                ? traceRegion->getCacheEntry(localId, false) : nullptr;
            LLDrawable* drawable = grassLoaded ? object->mDrawable.get() : nullptr;
            LLSpatialGroup* group = drawable && !drawable->isDead() ? drawable->getSpatialGroup() : nullptr;
            LLFace* face = drawable && drawable->getNumFaces() > 0 ? drawable->getFace(0) : nullptr;
            const LLVertexBuffer* vb = face ? face->getVertexBuffer() : nullptr;
            const U32 verts = face ? face->getGeomCount() : 0u;
            const U32 start = face ? face->getGeomStart() : 0u;
            bool inGrassPass = false;
            if (group && vb && verts > 0u)
            {
                const auto pass = group->mDrawMap.find(LLRenderPass::PASS_GRASS);
                if (pass != group->mDrawMap.end())
                {
                    inGrassPass = std::any_of(pass->second.begin(), pass->second.end(), [&](const auto& info) {
                        return info && info->mVertexBuffer.get() == vb &&
                            info->mStart <= start && info->mEnd >= start + verts - 1u;
                    });
                }
            }
            LLViewerTexture* atlas = face ? face->getTexture() : nullptr;
            grassAtlasKey = atlas ? worldTextureKeyForTex(atlas) : 0u;
            LL_INFOS("Firedodo") << "D3D12GrassObjectTrace frame=" << frameNum
                << " object=" << grassTraceTarget.id << " localId=" << localId
                << " region=" << (traceRegion ? traceRegion->getName() : "(none)")
                << " cameraRegion=" << (traceRegion ? orig - traceRegion->getOriginAgent() : orig)
                << " cachePresent=" << (cache != nullptr) << " cacheValid=" << (cache && cache->isValid())
                << " cacheState=" << (cache ? cache->getState() : 0u)
                << " liveGrass=" << grassLoaded << " hasDrawable=" << (drawable != nullptr)
                << " visible=" << (drawable && drawable->isVisible())
                << " grassRenderEnabled=" << gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_GRASS)
                << " grassPassEnabled=" << gPipeline.hasRenderType(LLRenderPass::PASS_GRASS)
                << " groupDirty=" << (group && group->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY))
                << " hasVbo=" << (vb != nullptr) << " vertices=" << verts
                << " indices=" << (face ? face->getIndicesCount() : 0u)
                << " mapContainsFace=" << inGrassPass
                << " rangeAccounted=" << (vb && verts > 0u && isVbRangeRendered(vb, start, start + verts - 1u))
                << " atlas=" << (atlas ? atlas->getID() : LLUUID::null)
                << LL_ENDL;
        }

        // Opt-in, bounded main-thread evidence for a selected legacy foliage object.
        // Collect viewer/VBO state before st.mutex; no worker or TLS state is added.
        static const bool fas20TraceLegacyAlphaEnabled = []() noexcept {
            const char* value = std::getenv("FIREDODO_D3D12_TRACE_LEGACY_ALPHA");
            return value != nullptr && std::strcmp(value, "1") == 0;
        }();
        fas20LegacyAlphaFaces = {};
        fas20LegacyAlphaFaceCount = 0u;
        if (fas20TraceLegacyAlphaEnabled && fas20LegacyAlphaTraceLines < 256u &&
            !gSnapshot && tSceneStart >= fas20NextLegacyAlphaTrace && assert_main_thread())
        {
            fas20NextLegacyAlphaTrace = tSceneStart + std::chrono::milliseconds(1337);
            auto selection = LLSelectMgr::getInstance()->getSelection();
            U32 nodesWalked = 0u;
            for (auto nodeIt = selection->begin(); nodeIt != selection->end() &&
                 nodesWalked < 32u && fas20LegacyAlphaFaceCount < 16u; ++nodeIt, ++nodesWalked)
            {
                LLSelectNode* node = *nodeIt;
                const LLViewerObject* object = node ? node->getObject() : nullptr;
                LLDrawable* drawable = object && !object->isDead() && !object->isHUDAttachment()
                    ? object->mDrawable.get() : nullptr;
                if (!drawable || drawable->isDead()) continue;
                LLSpatialGroup* group = drawable->getSpatialGroup();
                for (S32 fi = 0; fi < drawable->getNumFaces() && fas20LegacyAlphaFaceCount < 16u; ++fi)
                {
                    const LLFace* face = drawable->getFace(fi);
                    const LLTextureEntry* entry = face ? face->getTextureEntry() : nullptr;
                    if (!face || (entry && entry->getGLTFRenderMaterial())) continue;
                    const LLMaterial* material = entry ? entry->getMaterialParams().get() : nullptr;
                    const U32 pool = face->getPoolType();
                    if (pool != LLDrawPool::POOL_ALPHA && pool != LLDrawPool::POOL_TREE &&
                        pool != LLDrawPool::POOL_GRASS && pool != LLDrawPool::POOL_ALPHA_MASK &&
                        pool != LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK &&
                        (!material || material->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_BLEND)) continue;
                    LLViewerTexture* texture = face->getTexture();
                    const U64 textureKey = texture ? worldTextureKeyForTex(texture) : 0u;
                    const S32 alphaMode = material ? static_cast<S32>(material->getDiffuseAlphaMode()) : -1;
                    const U64 caseKey = textureKey ^ (static_cast<U64>(alphaMode + 2) << 56u) ^
                        (static_cast<U64>(pool) << 40u);
                    const auto caseEnd = fas20LegacyAlphaTraceCases.begin() + fas20LegacyAlphaTraceCaseCount;
                    if (std::find(fas20LegacyAlphaTraceCases.begin(), caseEnd, caseKey) == caseEnd)
                    {
                        if (fas20LegacyAlphaTraceCaseCount >= fas20LegacyAlphaTraceCases.size()) continue;
                        fas20LegacyAlphaTraceCases[fas20LegacyAlphaTraceCaseCount++] = caseKey;
                    }
                    auto& trace = fas20LegacyAlphaFaces[fas20LegacyAlphaFaceCount++];
                    trace.objectId = object->getID();
                    trace.textureId = texture ? texture->getID() : LLUUID::null;
                    trace.textureKey = textureKey;
                    trace.localId = object->getLocalID();
                    trace.face = fi;
                    trace.te = face->getTEOffset();
                    trace.materialAlphaMode = alphaMode;
                    trace.materialEmpty = material && material->isEmpty();
                    trace.poolType = pool;
                    trace.vertices = face->getGeomCount();
                    trace.indices = face->getIndicesCount();
                    trace.primaryFormat = texture ? texture->getPrimaryFormat() : 0u;
                    trace.groupGeomDirty = group && group->hasState(LLSpatialGroup::GEOM_DIRTY);
                    trace.groupMeshDirty = group && group->hasState(LLSpatialGroup::MESH_DIRTY);
                    trace.faceMinZ = face->mExtents[0].getF32ptr()[2];
                    trace.faceMaxZ = face->mExtents[1].getF32ptr()[2];
                    const float centerX = 0.5f * (face->mExtents[0].getF32ptr()[0] + face->mExtents[1].getF32ptr()[0]);
                    const float centerY = 0.5f * (face->mExtents[0].getF32ptr()[1] + face->mExtents[1].getF32ptr()[1]);
                    trace.regionWaterZ = firedodoResolveAgentRegionWaterHeight(
                        std::span<const FiredodoGpuRegionWaterEntry>(sFrameRegionWaterEntries),
                        centerX, centerY, sFrameHomeWaterZ);
                    LLVertexBuffer* vb = face->getVertexBuffer();
                    trace.hasVbo = vb != nullptr;
                    if (!vb) continue;
                    trace.vboCold = firedodoIsVboColdCpuEvicted(vb);
                    firedodoQueryVertexBufferSerialAndEpoch(vb, trace.vboSerial, trace.vboEpoch);
                    const U32 faceStart = face->getGeomStart();
                    const U32 faceEnd = trace.vertices > 0u ? faceStart + trace.vertices - 1u : faceStart;
                    trace.rangeMarked = isVbRangeRendered(vb, faceStart, faceEnd);
                    // Validate the raw face mDrawInfo by membership in the current group's owning draw map.
                    // A stale face pointer is never dereferenced.
                    const LLDrawInfo* currentInfo = nullptr;
                    U32 currentInfoPriority = 0u;
                    if (group)
                    {
                        for (const auto& pass : group->mDrawMap)
                        {
                            for (const auto& info : pass.second)
                            {
                                if (info.notNull() && info->mVertexBuffer.get() == vb &&
                                    info->mStart <= faceStart && info->mEnd >= faceEnd)
                                {
                                    const U32 priority = pass.first == LLRenderPass::PASS_ALPHA ? 3u :
                                        (info.get() == face->mDrawInfo ? 2u : 1u);
                                    if (priority > currentInfoPriority)
                                    {
                                        currentInfo = info.get();
                                        currentInfoPriority = priority;
                                        trace.infoPass = pass.first;
                                    }
                                }
                            }
                        }
                    }
                    trace.currentDrawInfo = currentInfo != nullptr;
                    if (currentInfo)
                    {
                        const U32 count = (static_cast<U32>(currentInfo->mCount) / 3u) * 3u;
                        trace.cpuKeyEmitted = renderedDrawKeys.contains(computeDrawCallKey(
                            vb, currentInfo->mStart, currentInfo->mEnd, currentInfo->mOffset, count,
                            currentInfo->mSkinInfo.notNull(), currentInfo->mAvatar.get(), currentInfo->mModelMatrix));
                    }
                }
            }
        }

        std::lock_guard<std::mutex> lock(st.mutex);
        st.selectionOutlines.swap(sFrameSelectionOutlines);
        st.selectionOutlineMeshVertices.swap(sFrameSelectionOutlineMeshVerts);
        st.selectionOutlineMeshIndices.swap(sFrameSelectionOutlineMeshIndices);
        st.selectionOutlineHudVertices.swap(sFrameSelectionOutlineHudLineVerts);
        st.selectionOutlineVertices.swap(selectionOutlineVertices);
        st.selectionOutlineSourceTriangles = selectionOutlineSourceTriangles;
        st.selectionFaceOverlay = selectionFaceOverlay;
        st.selectionMoveHandleTriangles = moveHandleTriangles;
        st.selectionRotateHandleTriangles = rotateHandleTriangles;
        st.selectionScaleHandleTriangles = scaleHandleTriangles;
        if (st.localProbeSceneRegion != probeRegionHandle) st.localProbePendingScene.reset();
        st.localProbeSceneRegion = probeRegionHandle;
        if (probeScene) st.localProbePendingScene = std::move(probeScene);
        st.frameIndex = frameNum;
        st.pbrSkyLighting = pbrSkyLighting;
        st.pbrSkyLightingFrame = frameNum;
        st.pbrSkyLightingReady = pbrSkyLightingReady;
        st.weatherDaylight = waterSkyLightsOut.weatherDaylight;
        if (auto* profile = firedodo_display_environment::current;
            profile && profile->viewerFrame == frameNum && pbrSkyLightingReady)
        {
            ++profile->publications;
        }
        st.eepSkyParams = frameEepSkyParams;
        st.eepSkyParamsFrame = frameNum;
        st.eepSkyParamsReady = frameEepSkyParamsReady;
        {
            U64 nextEpoch = st.displayAndExposurePolicy.epoch > 0u ? st.displayAndExposurePolicy.epoch : 1u;
            if (!gSnapshot)
            {
                const float dxCam = camOriginArr[0] - st.lastExposureEpochCamOrigin[0];
                const float dyCam = camOriginArr[1] - st.lastExposureEpochCamOrigin[1];
                const float dzCam = camOriginArr[2] - st.lastExposureEpochCamOrigin[2];
                const float camJumpSq = dxCam * dxCam + dyCam * dyCam + dzCam * dzCam;
                const bool regionChanged = (probeRegionHandle != 0u && st.lastExposureEpochRegion != probeRegionHandle);
                const bool cameraCut = !st.hasLastExposureEpochCam || !std::isfinite(camJumpSq) || camJumpSq > (32.0f * 32.0f);
                // Track discrete EEP/preset changes rather than per-frame updateSettingsUniforms() writes:
                // getSkyLightingUniformRevision() increments on every display() call (including every tile
                // of a high-res snapshot), which broke temporal eye adaptation and defeated snapshot
                // exposure freezing across tiles.
                const U64 curSkyEnvRev = LLEnvironment::instanceExists()
                    ? LLEnvironment::instance().getEnvironmentSelectionRevision()
                    : 0u;
                const bool skyEnvChanged =
                    (curSkyEnvRev != 0u && st.lastExposureEpochSkyRev != 0u && curSkyEnvRev != st.lastExposureEpochSkyRev);
                const bool transferModeChanged =
                    (st.lastExposureEpochTransfer != 0xFFFFFFFFu) &&
                    (st.lastExposureEpochTransfer != displayAndExposurePolicy.transfer ||
                     st.lastExposureEpochLegacy != displayAndExposurePolicy.legacy ||
                     st.lastExposureEpochNoPost != displayAndExposurePolicy.noPost);
                if (regionChanged || cameraCut || skyEnvChanged || transferModeChanged)
                {
                    ++nextEpoch;
                    st.lastExposureEpochRegion = probeRegionHandle;
                    st.hasLastExposureEpochCam = true;
                }
                if (curSkyEnvRev != 0u)
                {
                    st.lastExposureEpochSkyRev = curSkyEnvRev;
                }
                st.lastExposureEpochTransfer = displayAndExposurePolicy.transfer;
                st.lastExposureEpochLegacy = displayAndExposurePolicy.legacy;
                st.lastExposureEpochNoPost = displayAndExposurePolicy.noPost;
                st.lastExposureEpochCamOrigin = camOriginArr;
            }
            displayAndExposurePolicy.epoch = nextEpoch;
            st.displayAndExposurePolicy = displayAndExposurePolicy;
            st.displayAndExposurePolicyFrame = frameNum;
            st.displayAndExposurePolicyReady = displayAndExposurePolicyReady;
        }
        st.viewportWidth = std::max<U32>(1u, width);
        st.viewportHeight = std::max<U32>(1u, height);
        if (width > 0u && height > 0u)
        {
            st.viewportWidth = width;
            st.viewportHeight = height;
        }
        st.cameraOrigin = camOriginArr;
        st.viewMatrix = viewMat;
        st.projMatrix = projMat;
        st.viewProjMatrix = viewProjMat;
        st.invViewProjMatrix = invViewProjMat;
        st.jitterPixels = jitterPx;
        st.sunDirection = waterSkyLightsOut.sunDirection;
        st.eepSunColorAndIntensity = waterSkyLightsOut.eepSunColorAndIntensity;
        st.eepAmbientColorAndProbeAmb = waterSkyLightsOut.eepAmbientColorAndProbeAmb;
        st.eepSkyZenithAndMoon = waterSkyLightsOut.eepSkyZenithAndMoon;
        st.eepSkyHorizonAndHaze = waterSkyLightsOut.eepSkyHorizonAndHaze;
        st.eepCloudColorAndDensity = waterSkyLightsOut.eepCloudColorAndDensity;
        st.localProbeKeys.fill(0u);
        for (auto& q : st.localProbeInvQuat)
        {
            q = {0.0f, 0.0f, 0.0f, 1.0f};
        }
        if (plannedMultiCount > 0u)
        {
            st.localProbeCount = static_cast<U32>(std::min<U32>(plannedMultiCount, kFiredodoMaxActiveMultiProbes));
            for (U32 pi = 0u; pi < st.localProbeCount; ++pi)
            {
                if (pi < kFiredodoMaxActiveMultiProbes && plannedMultiProbes[pi].valid)
                {
                    st.localProbePosAndRadius[pi] = plannedMultiProbes[pi].posAndRadius;
                    st.localProbeExtentsAndAmbiance[pi] = plannedMultiProbes[pi].extentsAndAmbiance;
                    st.localProbeKeys[pi] = plannedMultiProbes[pi].probeKey;
                    st.localProbeInvQuat[pi] = plannedMultiProbes[pi].invQuat;
                }
                else
                {
                    st.localProbePosAndRadius[pi] = {0.0f, 0.0f, 0.0f, 0.0f};
                    st.localProbeExtentsAndAmbiance[pi] = {0.0f, 0.0f, 0.0f, 0.0f};
                    st.localProbeKeys[pi] = 0u;
                    st.localProbeInvQuat[pi] = {0.0f, 0.0f, 0.0f, 1.0f};
                }
            }
        }
        else
        {
            st.localProbeCount = static_cast<U32>(std::min<std::size_t>(sLocalProbes.size(), kFiredodoMaxActiveMultiProbes));
            for (U32 pi = 0u; pi < st.localProbeCount; ++pi)
            {
                st.localProbePosAndRadius[pi] = sLocalProbes[pi].posAndRadius;
                st.localProbeExtentsAndAmbiance[pi] = sLocalProbes[pi].extentsAndAmbiance;
                st.localProbeKeys[pi] = sLocalProbes[pi].probeKey;
                st.localProbeInvQuat[pi] = sLocalProbes[pi].invQuat;
            }
        }
    }
} // namespace firedodo_d3d12_scene
