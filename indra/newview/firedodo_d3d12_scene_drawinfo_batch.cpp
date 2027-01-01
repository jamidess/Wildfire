// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_drawinfo_batch.cpp
 * @brief SceneGBufferRecorder draw-info batch builder and rigged/static slice encoder (M4g).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_shadow_opt_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"

namespace firedodo_d3d12_scene
{
    thread_local bool sLastRiggedDrawDroppedByArenaOrBudget = false;
    thread_local bool sLastRiggedDrawDroppedByArenaFull = false;
    void noteIncompleteMainAvatar(U32 owner, U32 frame);
    bool hasPreviousMainAvatarMesh(const FrameAvatarDecisionEntry& dec, U32 frame);
    void noteFirstBakeIncompleteSubReason(const char* reason) noexcept;
    void noteBakeTextureWait(LLViewerTexture* tex, U32 slot, const char* site) noexcept; // avatar_harvest.cpp
    bool isFirstBakeStagingOnly() noexcept;
    void noteRigOwnerUploadWait(U32 owner, U32 frame, bool arenaFull); // slice_cache.cpp
    void noteRigOwnerLevelSwitch(U32 owner, U32 frame); // slice_cache.cpp, Round 29 dropout reasons
    void noteRigOwnerGenWait(U32 owner, U32 frame);     // slice_cache.cpp, Round 29 dropout reasons

    // Round 26: bake texture minimum. A bake waits until the pool holds kBakeTextureMinExtent
    // of every texture (or its full size), so a bake draw also requests at least that much,
    // however small the avatar is on screen: a rigged surface beyond 48 m asked for 64 px (its
    // screen coverage) while the bake waited for 128 px, and in the R25 run the first bake of
    // such an avatar never finished (199 required-color waits, most of them on a texture whose
    // fetch had settled at 64 px). A texture below the minimum is still taken once its fetch has
    // settled: the fetcher is idle and already delivered the discard level it wants (VRAM
    // pressure can keep that level up), the pool holds at least kBakeLowResMinExtent, and the
    // bakes have waited kBakeLowResSettleFrames for it. A wait not renewed for
    // kBakeLowResWaitResetFrames starts over.
    constexpr U32 kBakeTextureMinExtent = 128u;
    constexpr U32 kBakeLowResMinExtent = 64u;
    constexpr U32 kBakeLowResSettleFrames = 90u;
    constexpr U32 kBakeLowResWaitResetFrames = 600u;

    struct BakeLowResWait
    {
        U32 firstFrame = 0u;
        U32 lastFrame = 0u;
        bool accepted = false; // logged (D3D12BakeLowResAccept)
    };

    // Frames the bakes have waited for a texture below the minimum extent.
    U32 advanceBakeLowResWait(BakeLowResWait& wait, U32 frame) noexcept
    {
        if (wait.firstFrame == 0u || frame < wait.lastFrame || frame - wait.lastFrame > kBakeLowResWaitResetFrames)
        {
            wait = BakeLowResWait{};
            wait.firstFrame = frame;
        }
        wait.lastFrame = frame;
        return frame - wait.firstFrame;
    }

    bool bakeLowResTextureSettled(U32 residentExtent, bool fetching, S32 discard, S32 desiredDiscard,
                                  U32 waitedFrames) noexcept
    {
        return residentExtent >= kBakeLowResMinExtent && !fetching && discard >= 0 && desiredDiscard >= 0 &&
            discard <= desiredDiscard && waitedFrames >= kBakeLowResSettleFrames;
    }

    // Round 26: per-texture waits of acceptSettledLowResBakeTexture.
    namespace
    {
        thread_local std::unordered_map<LLUUID, BakeLowResWait> sBakeLowResWaits;
        thread_local U32 sBakeLowResWaitsPruneFrame = 0u;
        thread_local U32 sBakeLowResLogWindowFrame = 0u;
        thread_local U32 sBakeLowResLogLines = 0u;
        constexpr U32 kMaxBakeLowResLogLinesPerWindow = 30u;

        // A bake waits on tex (resident below the minimum): take it if its fetch has settled.
        bool acceptSettledLowResBakeTexture(LLViewerTexture* tex, U32 residentExtent, U32 frame) noexcept
        {
            if (tex == nullptr || residentExtent < kBakeLowResMinExtent) return false;
            const S8 type = tex->getType();
            if (type != LLViewerTexture::FETCHED_TEXTURE && type != LLViewerTexture::LOD_TEXTURE) return false;
            if (sBakeLowResWaitsPruneFrame == 0u || frame < sBakeLowResWaitsPruneFrame ||
                frame - sBakeLowResWaitsPruneFrame >= kBakeLowResWaitResetFrames)
            {
                sBakeLowResWaitsPruneFrame = frame;
                for (auto it = sBakeLowResWaits.begin(); it != sBakeLowResWaits.end();)
                {
                    it = (frame < it->second.lastFrame || frame - it->second.lastFrame > kBakeLowResWaitResetFrames)
                        ? sBakeLowResWaits.erase(it)
                        : std::next(it);
                }
            }
            auto* fetched = static_cast<LLViewerFetchedTexture*>(tex); // a fetched or LOD texture
            BakeLowResWait& wait = sBakeLowResWaits[tex->getID()];
            const U32 waited = advanceBakeLowResWait(wait, frame);
            const S32 discard = fetched->getDiscardLevel();
            const S32 desired = fetched->getDesiredDiscardLevel();
            const bool fetching = fetched->isFetching();
            if (!bakeLowResTextureSettled(residentExtent, fetching, discard, desired, waited)) return false;
            if (!wait.accepted)
            {
                wait.accepted = true;
                if (sBakeLowResLogWindowFrame == 0u || frame < sBakeLowResLogWindowFrame ||
                    frame - sBakeLowResLogWindowFrame >= kBakeLowResWaitResetFrames)
                {
                    sBakeLowResLogWindowFrame = frame;
                    sBakeLowResLogLines = 0u;
                }
                if (sBakeLowResLogLines < kMaxBakeLowResLogLinesPerWindow)
                {
                    ++sBakeLowResLogLines;
                    LL_INFOS("Firedodo") << "D3D12BakeLowResAccept frame=" << frame << " tex=" << tex->getID()
                        << " resident=" << residentExtent << " size=" << tex->getFullWidth() << "x"
                        << tex->getFullHeight() << " discard=" << discard << " desired=" << desired
                        << " waited=" << waited << " vsize=" << fetched->getMaxVirtualSize()
                        << " boost=" << fetched->getBoostLevel() << LL_ENDL;
                }
            }
            return true;
        }
    }

    std::uint64_t clippedStaticSliceHash(std::uint64_t vboSerial, U32 vboEpoch,
                                         U32 vStart, U32 vEnd, U32 iOffset, U32 iCount,
                                         const std::vector<RenderedVbIntervalNode>& intervals,
                                         S32 head) noexcept
    {
        std::uint64_t hash = 14695981039346656037ULL;
        const auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 1099511628211ULL; };
        mix(vboSerial);
        mix(vboEpoch);
        mix(vStart);
        mix(vEnd);
        mix(iOffset);
        mix(iCount);
        for (S32 idx = head; idx >= 0; idx = intervals[idx].nextIdx)
        {
            const auto& range = intervals[idx];
            if (vStart <= range.vEnd && vEnd >= range.vStart)
            {
                mix(range.vStart);
                mix(range.vEnd);
            }
        }
        return hash;
    }

    namespace
    {
        struct Step2aMeshStages
        {
            double setupMs{}, sliceBookkeepingMs{}, vertexPackMs{}, indexPackMs{}, materialMs{}, furMs{}, arenaMs{}, emitMs{};
            U64 inputVertices{}, inputIndices{}, furAnalyses{};
        };
        thread_local Step2aMeshStages sStep2aMeshStages;
        thread_local std::size_t sReserveVertices{}, sReserveIndices{};

        struct Step2aMeshClock
        {
            using Clock = std::chrono::steady_clock;
            double* elapsed;
            Clock::time_point start;
            explicit Step2aMeshClock(bool enabled)
                : elapsed(enabled ? &sStep2aMeshStages.setupMs : nullptr), start(enabled ? Clock::now() : Clock::time_point{})
            {}
            void next(double* phase)
            {
                if (!elapsed) return;
                const auto now = Clock::now();
                *elapsed += std::chrono::duration<double, std::milli>(now - start).count();
                elapsed = phase;
                start = now;
            }
            ~Step2aMeshClock() { next(nullptr); }
        };

        // Wildfire R149 + R159: Resolve true SL per-face glow intensity from LLVertexBuffer::TYPE_EMISSIVE
        // (alpha byte = te->getGlow() * 255) across the full vertex range — INCLUDING alpha faces that SL
        // never submits to PASS_GLOW — while cleanly rejecting non-glowing faces whose TYPE_EMISSIVE is 0.
        inline float resolveFiredodoVertexGlow01(
            bool glowFeatureEnabled,
            bool hasGlowHint,
            float envIntensity,
            const U8* emissiveBase,
            U32 numVertsTotal,
            U32 vStart,
            U32 vEnd,
            bool& outEffectiveGlow) noexcept
        {
            outEffectiveGlow = false;
            if (!glowFeatureEnabled)
            {
                return 0.0f;
            }
            if (hasGlowHint && envIntensity < 0.0f && std::isfinite(envIntensity))
            {
                const float synthGlow = std::clamp(-envIntensity, 0.0f, 1.0f);
                if (synthGlow <= 1e-4f)
                {
                    return 0.0f;
                }
                outEffectiveGlow = true;
                return synthGlow;
            }
            if (emissiveBase != nullptr && vEnd >= vStart && vStart < numVertsTotal && vEnd < numVertsTotal)
            {
                // Wildfire R159c: Scan EVERY vertex in [vStart, vEnd] (never stride-skip) so tiny
                // 4-64 vertex lamp / fairy-light faces batched inside large spatial-group VBOs
                // never lose their TYPE_EMISSIVE glow byte.
                U8 gMax = 0u;
                for (U32 v = vStart; v <= vEnd; ++v)
                {
                    const U8 g = emissiveBase[static_cast<std::size_t>(v) * 4u + 3u];
                    if (g > gMax)
                    {
                        gMax = g;
                        if (gMax == 255u) break;
                    }
                }
                if (gMax == 0u)
                {
                    return 0.0f;
                }
                outEffectiveGlow = true;
                return static_cast<float>(gMax) * (1.0f / 255.0f);
            }
            if (!hasGlowHint)
            {
                return 0.0f;
            }
            outEffectiveGlow = true;
            return 0.35f;
        }

        // Compute bind-shape-space -> world-meters linear scale for a rigged mesh (1.0 for normal
        // meter-scale SL exports, 0.01 for cm-scale Maya exports, mGlobalScale for resized Animesh).
        // Prefers joints actually weighted by the slice/mesh (immune to unused dummy/collision bones)
        // and reuses already-resolved liveSkinPalette when available. Cached per frame so hot calls are O(1).
        inline float resolveRiggedBindToMetersScaleCached(
            const LLMeshSkinInfo* skin,
            LLVOAvatar* av,
            U32 curFrame,
            const LLMatrix4a* liveSkinPalette = nullptr,
            U32 liveSkinPaletteCount = 0u,
            const firedodo_d3d12_fur_shell_class::WeightedJointMask* weightedMask = nullptr) noexcept
        {
            if (!skin || skin->mInvBindMatrix.empty())
            {
                return 1.0f;
            }
            const bool hasLivePal = (liveSkinPalette != nullptr && liveSkinPaletteCount > 0u);
            const std::uint64_t maskHash = (weightedMask && weightedMask->anyWeighted)
                ? weightedMask->hash64()
                : 0u;
            struct FrameRiggedScaleSlot
            {
                U32 frame = 0xFFFFFFFFu;
                const LLVOAvatar* av = nullptr;
                const LLMeshSkinInfo* skin = nullptr;
                U64 skinHash = 0u;
                std::uint64_t maskHash = 0u;
                bool usedLivePal = false;
                float scale = 1.0f;
            };
            static thread_local std::array<FrameRiggedScaleSlot, 64u> sFrameRiggedScaleCache{};
            const std::size_t slotIdx =
                (static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(av) >> 4u) ^
                 static_cast<std::size_t>(reinterpret_cast<std::uintptr_t>(skin) >> 4u) ^
                 static_cast<std::size_t>(skin->mHash) ^
                 static_cast<std::size_t>(maskHash >> 3u)) & 63u;
            FrameRiggedScaleSlot& slot = sFrameRiggedScaleCache[slotIdx];
            if (slot.frame == curFrame &&
                slot.av == av &&
                slot.skin == skin &&
                slot.skinHash == skin->mHash &&
                slot.maskHash == maskHash &&
                (slot.usedLivePal || !hasLivePal))
            {
                return slot.scale;
            }

            std::array<float, 256u> perJointScales{};
            std::size_t jointCount = 0u;
            bool anyValid = false;
            if (hasLivePal)
            {
                // liveSkinPalette[j] is already invBind[j] * joint->getWorldMatrix4a().
                jointCount = std::min<std::size_t>(
                    static_cast<std::size_t>(liveSkinPaletteCount), perJointScales.size());
                for (std::size_t ji = 0u; ji < jointCount; ++ji)
                {
                    const float s = firedodo_d3d12_fur_shell_class::cbrtAbsDet3x3Sl16(
                        liveSkinPalette[ji].getF32ptr());
                    if (std::isfinite(s) && s > 1e-5f && s < 1e4f)
                    {
                        perJointScales[ji] = s;
                        anyValid = true;
                    }
                }
            }
            if (!anyValid && av && !av->isDead())
            {
                if (!std::atomic_ref<bool>(const_cast<LLMeshSkinInfo*>(skin)->mJointNumsInitialized)
                         .load(std::memory_order_acquire))
                {
                    LLSkinningUtil::initJointNums(const_cast<LLMeshSkinInfo*>(skin), av);
                }
                if (std::atomic_ref<bool>(const_cast<LLMeshSkinInfo*>(skin)->mJointNumsInitialized)
                        .load(std::memory_order_acquire) &&
                    !skin->mJointNums.empty())
                {
                    if (av->mRoot && (av->mRoot->mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
                    {
                        av->mRoot->updateWorldMatrixChildren();
                    }
                    const auto& skeleton = av->getSkeleton();
                    const S32 numBones = llmin(av->mNumBones, static_cast<S32>(skeleton.size()));
                    const S32 numColEnd = av->mCollisionVolumes
                        ? (av->mNumBones + av->mNumCollisionVolumes)
                        : av->mNumBones;
                    jointCount = std::min<std::size_t>(
                        std::min<std::size_t>(skin->mJointNums.size(), skin->mInvBindMatrix.size()),
                        perJointScales.size());
                    for (std::size_t ji = 0u; ji < jointCount; ++ji)
                    {
                        const S32 jNum = skin->mJointNums[ji];
                        LLJoint* joint = nullptr;
                        if (jNum >= 0)
                        {
                            if (jNum < numBones)
                            {
                                joint = skeleton[static_cast<std::size_t>(jNum)];
                            }
                            else if (jNum < numColEnd)
                            {
                                joint = &av->mCollisionVolumes[jNum - av->mNumBones];
                            }
                            else
                            {
                                joint = av->getJoint(jNum);
                            }
                        }
                        if (!joint)
                        {
                            continue;
                        }
                        const float sInv = firedodo_d3d12_fur_shell_class::cbrtAbsDet3x3Sl16(
                            skin->mInvBindMatrix[ji].getF32ptr());
                        const float sWorld = firedodo_d3d12_fur_shell_class::cbrtAbsDet3x3Sl16(
                            joint->getWorldMatrix4a().getF32ptr());
                        const float s = sInv * sWorld;
                        if (std::isfinite(s) && s > 1e-5f && s < 1e4f)
                        {
                            perJointScales[ji] = s;
                            anyValid = true;
                        }
                    }
                }
            }
            if (!anyValid)
            {
                // Fallback when skeleton joint indices are unavailable: sample standard m* bones
                // (excluding uppercase fitted-mesh collision volumes whose invBind carries 1/colScale).
                perJointScales.fill(0.0f);
                jointCount = std::min<std::size_t>(
                    std::min<std::size_t>(skin->mJointNames.size(), skin->mInvBindMatrix.size()),
                    perJointScales.size());
                for (std::size_t ji = 0u; ji < jointCount; ++ji)
                {
                    if (skin->mJointNames[ji].empty() || skin->mJointNames[ji][0] != 'm')
                    {
                        continue;
                    }
                    const float sInv = firedodo_d3d12_fur_shell_class::cbrtAbsDet3x3Sl16(
                        skin->mInvBindMatrix[ji].getF32ptr());
                    if (std::isfinite(sInv) && sInv > 1e-5f && sInv < 1e4f)
                    {
                        perJointScales[ji] = sInv;
                        anyValid = true;
                    }
                }
            }
            const float resolved = anyValid
                ? firedodo_d3d12_fur_shell_class::finalizeWeightedRiggedMetricScale(
                      perJointScales.data(), jointCount, weightedMask)
                : 1.0f;
            slot.frame = curFrame;
            slot.av = av;
            slot.skin = skin;
            slot.skinHash = skin->mHash;
            slot.maskHash = maskHash;
            slot.usedLivePal = hasLivePal;
            slot.scale = resolved;
            return resolved;
        }

        // Cache-miss-only resolver locating the owning LLVOVolume and overlapping TE face bitmask
        // for a draw slice (supports Animesh LLControlAvatar and self/live avatar attachments,
        // including linkset children at arbitrary depth up to 64 visited objects).
        inline LLVOVolume* findOwningRiggedVolumeForSlice(
            const LLDrawInfo* info,
            LLVOAvatar* resolvedAvatar,
            const LLVertexBuffer* vb,
            U32 vStart,
            U32 vEnd,
            std::uint32_t& outTeMask) noexcept
        {
            outTeMask = 0u;
            if (!vb)
            {
                return nullptr;
            }
            auto matchVolumeDrawable = [&](LLViewerObject* candObj) noexcept -> LLVOVolume* {
                if (!candObj || candObj->isDead() || candObj->isHUDAttachment() ||
                    candObj->getPCode() != LL_PCODE_VOLUME)
                {
                    return nullptr;
                }
                LLDrawable* drw = candObj->mDrawable.get();
                if (!drw || drw->isDead())
                {
                    return nullptr;
                }
                const S32 fc = drw->getNumFaces();
                std::uint32_t mask = 0u;
                for (S32 fi = 0; fi < fc; ++fi)
                {
                    LLFace* f = drw->getFace(fi);
                    if (!f || f->getVertexBuffer() != vb)
                    {
                        continue;
                    }
                    const U32 fStart = f->getGeomStart();
                    const U32 fCount = f->getGeomCount();
                    if (fCount == 0u)
                    {
                        continue;
                    }
                    const U32 fEnd = fStart + fCount - 1u;
                    if (fStart <= vEnd && fEnd >= vStart)
                    {
                        const S32 teOff = (f->getTEOffset() >= 0) ? f->getTEOffset() : fi;
                        if (teOff >= 0 &&
                            teOff < static_cast<S32>(firedodo_d3d12_fur_shell_class::kMaxTrackedFaces))
                        {
                            mask |= (1u << static_cast<std::uint32_t>(teOff));
                        }
                    }
                }
                if (mask != 0u)
                {
                    outTeMask = mask;
                    return static_cast<LLVOVolume*>(candObj);
                }
                return nullptr;
            };
            auto matchVolumeSubtree = [&](LLViewerObject* rootObj) noexcept -> LLVOVolume* {
                if (!rootObj || rootObj->isDead() || rootObj->isHUDAttachment())
                {
                    return nullptr;
                }
                std::array<LLViewerObject*, 64u> stack{};
                std::size_t sp = 0u;
                std::size_t visited = 0u;
                stack[sp++] = rootObj;
                while (sp > 0u && visited < 64u)
                {
                    LLViewerObject* cur = stack[--sp];
                    ++visited;
                    if (!cur || cur->isDead() || cur->isHUDAttachment())
                    {
                        continue;
                    }
                    if (LLVOVolume* hit = matchVolumeDrawable(cur))
                    {
                        return hit;
                    }
                    for (const LLPointer<LLViewerObject>& childObj : cur->getChildren())
                    {
                        if (childObj.notNull() && !childObj->isDead() && !childObj->isHUDAttachment() &&
                            sp < stack.size())
                        {
                            stack[sp++] = childObj.get();
                        }
                    }
                }
                return nullptr;
            };

            if (info && info->mFiredodoOwnerID.notNull())
            {
                if (LLViewerObject* fastObj = sRoFrameAttachmentOwners.findObjectByUuid(info->mFiredodoOwnerID))
                {
                    if (LLVOVolume* hit = matchVolumeSubtree(fastObj))
                    {
                        return hit;
                    }
                }
                if (LLViewerObject* listObj = gObjectList.findObject(info->mFiredodoOwnerID))
                {
                    if (LLVOVolume* hit = matchVolumeSubtree(listObj))
                    {
                        return hit;
                    }
                }
            }

            if (!resolvedAvatar || resolvedAvatar->isDead())
            {
                return nullptr;
            }
            if (resolvedAvatar->isControlAvatar())
            {
                auto* ctrlAv = static_cast<LLControlAvatar*>(resolvedAvatar);
                return matchVolumeSubtree(ctrlAv->mRootVolp);
            }

            for (const auto& ap : resolvedAvatar->mAttachmentPoints)
            {
                if (!ap.second)
                {
                    continue;
                }
                for (const LLPointer<LLViewerObject>& attObj : ap.second->mAttachedObjects)
                {
                    if (LLVOVolume* hit = matchVolumeSubtree(attObj.get()))
                    {
                        return hit;
                    }
                }
            }
            return nullptr;
        }

        // Full multi-face LLVolume fur-shell analysis (parity with avatar_proxy_harvest.cpp):
        // resolves multi-VBO splits (e.g. opaque core in PASS_SIMPLE_RIGGED + 2 alpha shells in PASS_ALPHA)
        // and cold-evicted VBOs (posBase == nullptr). For rigged meshes transforms LLVolumeFace::mPositions
        // via mBindShapeMatrix * riggedMetricScale; for unrigged attachments transforms via vol->getScale().
        inline firedodo_d3d12_fur_shell_class::FurShellFaceResult analyzeRiggedVolumeFurShell(
            LLVOVolume* vol,
            const LLMeshSkinInfo* skinInfo,
            LLVOAvatar* resolvedAvatar,
            U32 curFrame,
            const LLMatrix4a* liveSkinPalette,
            U32 liveSkinPaletteCount,
            float riggedMetricScale,
            bool hasWeightedMask,
            std::uint32_t matchedTeMask,
            bool& outDeferCache) noexcept
        {
            outDeferCache = false;
            firedodo_d3d12_fur_shell_class::FurShellFaceResult best{};
            if (!vol || !vol->isMesh() || matchedTeMask == 0u)
            {
                return best;
            }
            const LLVolume* volMesh = vol->getVolume();
            if (!volMesh || !volMesh->isMeshAssetLoaded())
            {
                outDeferCache = true;
                return best;
            }
            const S32 volFaceCount = std::min<S32>(
                volMesh->getNumVolumeFaces(),
                static_cast<S32>(firedodo_d3d12_fur_shell_class::kMaxTrackedFaces));
            if (volFaceCount <= 0)
            {
                return best;
            }

            std::uint32_t opaqueFaceMask = 0u;
            for (S32 vfi = 0; vfi < volFaceCount; ++vfi)
            {
                const std::uint32_t bit = 1u << static_cast<std::uint32_t>(vfi);
                if ((matchedTeMask & bit) != 0u)
                {
                    continue; // Active draw's own alpha face(s) must always be scored as alpha candidates.
                }
                const LLTextureEntry* vte = (vfi < static_cast<S32>(vol->getNumTEs()))
                    ? vol->getTE(static_cast<U8>(vfi))
                    : nullptr;
                if (!vte)
                {
                    continue;
                }
                const LLGLTFMaterial* vGm = sanitizeLiveGltfMat(
                    vte->getGLTFRenderMaterial() ? vte->getGLTFRenderMaterial() : vte->getGLTFMaterial());
                bool definitelyOpaque = false;
                if (vGm != nullptr)
                {
                    definitelyOpaque =
                        (vGm->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_MASK) &&
                        (vGm->mAlphaMode != LLGLTFMaterial::ALPHA_MODE_BLEND);
                }
                else
                {
                    const LLMaterial* vLm = vte->getMaterialParams().get();
                    const U8 dm = vLm ? vLm->getDiffuseAlphaMode() : LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT;
                    if (vte->getColor().mV[3] >= 0.99f)
                    {
                        if (dm == LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                            dm == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE)
                        {
                            definitelyOpaque = true;
                        }
                        else if (dm == LLMaterial::DIFFUSE_ALPHA_MODE_DEFAULT)
                        {
                            const LLViewerTexture* vTex = vol->getTEImage(static_cast<U8>(vfi));
                            if (vTex && vTex->getDiscardLevel() >= 0 && vTex->getComponents() == 3)
                            {
                                definitelyOpaque = true;
                            }
                        }
                    }
                }
                if (definitelyOpaque)
                {
                    opaqueFaceMask |= bit;
                }
            }

            // On cold-evicted rigged VBOs (weightBase == nullptr), sample weighted joint indices from
            // LLVolumeFace::mWeights so unused dummy bones cannot skew riggedMetricScale.
            float effMetricScale = riggedMetricScale;
            if (skinInfo != nullptr && !hasWeightedMask && !skinInfo->mInvBindMatrix.empty())
            {
                firedodo_d3d12_fur_shell_class::WeightedJointMask volWeightMask{};
                const auto maxJoints = static_cast<std::uint32_t>(
                    std::min<std::size_t>(skinInfo->mInvBindMatrix.size(), 256u));
                for (S32 vfi = 0; vfi < volFaceCount; ++vfi)
                {
                    if ((matchedTeMask & (1u << static_cast<std::uint32_t>(vfi))) == 0u)
                    {
                        continue;
                    }
                    const LLVolumeFace& vf = volMesh->getVolumeFace(vfi);
                    if (vf.mWeights != nullptr && vf.mNumVertices > 0)
                    {
                        const U32 nv = static_cast<U32>(vf.mNumVertices);
                        const U32 step = std::max<U32>(1u, nv / 64u);
                        for (U32 vi = 0u; vi < nv; vi += step)
                        {
                            firedodo_d3d12_fur_shell_class::observePackedWeight4(
                                vf.mWeights[vi].getF32ptr(), maxJoints, volWeightMask);
                        }
                    }
                }
                if (volWeightMask.anyWeighted)
                {
                    effMetricScale = resolveRiggedBindToMetersScaleCached(
                        skinInfo, resolvedAvatar, curFrame, liveSkinPalette, liveSkinPaletteCount, &volWeightMask);
                }
            }

            const LLVector3 objScale = vol->getScale();
            std::uint64_t cacheKey = 14695981039346656037ULL;
            auto mixKey64 = [&](std::uint64_t v) noexcept {
                cacheKey = (cacheKey ^ v) * 1099511628211ULL;
            };
            mixKey64(0x46555232ULL);
            std::uint64_t idLo = 0u, idHi = 0u;
            const U8* sculptBytes = volMesh->getParams().getSculptID().mData;
            std::memcpy(&idLo, sculptBytes, 8u);
            std::memcpy(&idHi, sculptBytes + 8u, 8u);
            mixKey64(idLo);
            mixKey64(idHi);
            mixKey64(static_cast<std::uint64_t>(vol->getLOD()));
            mixKey64(static_cast<std::uint64_t>(opaqueFaceMask));
            if (skinInfo != nullptr)
            {
                mixKey64(1u);
                mixKey64(skinInfo->mHash);
                mixKey64(firedodo_d3d12_fur_shell_class::hashSlRowMajor16Linear(
                    skinInfo->mBindShapeMatrix.getF32ptr()));
                mixKey64(static_cast<std::uint64_t>(
                    firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(effMetricScale)));
            }
            else
            {
                mixKey64(0u);
                mixKey64(static_cast<std::uint64_t>(
                    firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(objScale.mV[0])));
                mixKey64(static_cast<std::uint64_t>(
                    firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(objScale.mV[1])));
                mixKey64(static_cast<std::uint64_t>(
                    firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(objScale.mV[2])));
            }
            if (cacheKey == 0u) cacheKey = 1u;

            static thread_local firedodo_d3d12_fur_shell_class::FixedFurShellCache<
                firedodo_d3d12_fur_shell_class::FurShellMeshAnalysis, 2048u> sDrawInfoVolFurCache{};
            firedodo_d3d12_fur_shell_class::FurShellMeshAnalysis analysis{};
            if (const auto* cached = sDrawInfoVolFurCache.find(cacheKey))
            {
                analysis = *cached;
            }
            else
            {
                std::array<firedodo_d3d12_fur_shell_class::FaceGeometryView,
                           firedodo_d3d12_fur_shell_class::kMaxTrackedFaces> views{};
                std::size_t totalValidVerts = 0u;
                bool anyIncompleteFace = false;
                for (S32 vfi = 0; vfi < volFaceCount; ++vfi)
                {
                    const LLVolumeFace& vf = volMesh->getVolumeFace(vfi);
                    auto& fv = views[static_cast<std::size_t>(vfi)];
                    fv.positions = vf.mPositions;
                    fv.normals = vf.mNormals;
                    fv.uvs = vf.mTexCoords;
                    fv.posStrideBytes = sizeof(LLVector4a);
                    fv.normStrideBytes = sizeof(LLVector4a);
                    fv.uvStrideBytes = sizeof(LLVector2);
                    fv.vertexCount = (vf.mNumVertices > 0) ? static_cast<std::uint32_t>(vf.mNumVertices) : 0u;
                    fv.faceId = static_cast<std::uint32_t>(vfi);
                    fv.isAlphaCandidate = ((opaqueFaceMask & (1u << static_cast<std::uint32_t>(vfi))) == 0u);
                    if (fv.vertexCount > 0u)
                    {
                        if (!fv.positions || !fv.normals || !fv.uvs)
                        {
                            anyIncompleteFace = true;
                        }
                        else
                        {
                            totalValidVerts += fv.vertexCount;
                        }
                    }
                }
                if (totalValidVerts < 24u || anyIncompleteFace)
                {
                    outDeferCache = true;
                    return best;
                }
                const auto volToMeters = (skinInfo != nullptr)
                    ? firedodo_d3d12_fur_shell_class::Affine3x4::fromSlRowMajor16(
                          skinInfo->mBindShapeMatrix.getF32ptr(), effMetricScale)
                    : firedodo_d3d12_fur_shell_class::Affine3x4::fromScale(
                          objScale.mV[0], objScale.mV[1], objScale.mV[2]);
                analysis = firedodo_d3d12_fur_shell_class::analyzeFurShellMesh(
                    views.data(), static_cast<std::size_t>(volFaceCount), volToMeters);
                sDrawInfoVolFurCache.store(cacheKey, analysis);
            }

            firedodo_d3d12_fur_shell_class::FurShellFaceResult bestFail{};
            for (S32 vfi = 0; vfi < static_cast<S32>(analysis.faceCount); ++vfi)
            {
                if ((matchedTeMask & (1u << static_cast<std::uint32_t>(vfi))) == 0u)
                {
                    continue;
                }
                const auto& fr = analysis.faces[static_cast<std::size_t>(vfi)];
                if (fr.isFurShell)
                {
                    if (!best.isFurShell || fr.confidence > best.confidence)
                    {
                        best = fr;
                    }
                }
                else if (fr.diagMaxLayers > bestFail.diagMaxLayers ||
                         (fr.diagMaxLayers == bestFail.diagMaxLayers && fr.confidence > bestFail.confidence))
                {
                    bestFail = fr;
                }
            }
            return best.isFurShell ? best : bestFail;
        }

        struct FurShellDiagSample
        {
            U32 vCount = 0u;
            U32 iCount = 0u;
            U8 isSelf = 0u;
            U8 isPbr = 0u;
            U8 whyCode = 0u;
            U8 maxLayers = 0u;
            float p0 = 0.0f;
            float p1 = 0.0f;
            float bestMm = 0.0f;
            float ratio = 0.0f;
            float extCm = 0.0f;
        };

        struct FurShellDiagSnapshot
        {
            U32 frame = 0xFFFFFFFFu;
            U32 selfTotal = 0u;
            U32 selfFlagged = 0u;
            U32 anyTotal = 0u;
            U32 anyFlagged = 0u;
            U32 rejMatGloss = 0u;
            U32 rejMatEnv = 0u;
            U32 rejMatMetal = 0u;
            U32 rejMatRough = 0u;
            U32 rejMatSkin = 0u;
            U32 rejMatFb = 0u;
            U32 rejMatOther = 0u;
            U32 rejGeomFewL = 0u;
            U32 rejGeomStep = 0u;
            U32 rejGeomThick = 0u;
            U32 rejGeomRatio = 0u;
            U32 rejGeomCold = 0u;
            U32 rejGeomOther = 0u;
            std::array<FurShellDiagSample, 6u> topRej{};
            U32 topRejCount = 0u;
        };

        inline const char* furShellDiagWhyName(U8 code) noexcept
        {
            switch (code)
            {
                case 1u:  return "matGloss";
                case 2u:  return "matEnv";
                case 3u:  return "matMetal";
                case 4u:  return "matRough";
                case 5u:  return "matSkin";
                case 6u:  return "matFb";
                case 7u:  return "matOther";
                case 8u:  return "fewV";
                case 9u:  return "smallExt";
                case 10u: return "fewL";
                case 11u: return "thick";
                case 12u: return "step";
                case 13u: return "comb";
                case 14u: return "ratio";
                case 15u: return "coldNoVol";
                default:  return "other";
            }
        }

        inline void recordAndMaybeFlushRiggedFurDiag(
            U32 frameNum,
            bool isSelfRigged,
            bool isAnyRigged,
            bool isFoliage,
            bool isFurFlagged,
            U32 vCount,
            U32 iCount,
            const firedodo_d3d12_fur_shell_class::MaterialEligibilityInput& furMat,
            const firedodo_d3d12_fur_shell_class::FurShellFaceResult& geomFur) noexcept
        {
            static std::mutex sDiagMtx;
            static std::atomic<U32> sPendingFrame{0xFFFFFFFFu};
            static FurShellDiagSnapshot sDiag{};

            const U32 pendingF = sPendingFrame.load(std::memory_order_relaxed);
            if (pendingF != 0xFFFFFFFFu && pendingF != frameNum)
            {
                FurShellDiagSnapshot snap{};
                bool emitSnap = false;
                {
                    std::lock_guard<std::mutex> lk(sDiagMtx);
                    if (sDiag.frame != 0xFFFFFFFFu && sDiag.frame != frameNum)
                    {
                        snap = sDiag;
                        sDiag = FurShellDiagSnapshot{};
                        sPendingFrame.store(0xFFFFFFFFu, std::memory_order_relaxed);
                        emitSnap = (snap.anyTotal > 0u);
                    }
                }
                if (emitSnap)
                {
                    std::ostringstream oss;
                    oss << "[D3D12FurShellDiag] frame=" << snap.frame
                        << " self=" << snap.selfFlagged << "/" << snap.selfTotal
                        << " rig=" << snap.anyFlagged << "/" << snap.anyTotal
                        << " matRej(g=" << snap.rejMatGloss
                        << ",e=" << snap.rejMatEnv
                        << ",m=" << snap.rejMatMetal
                        << ",r=" << snap.rejMatRough
                        << ",skin=" << snap.rejMatSkin
                        << ",fb=" << snap.rejMatFb
                        << ",oth=" << snap.rejMatOther << ")"
                        << " geomRej(fewL=" << snap.rejGeomFewL
                        << ",step=" << snap.rejGeomStep
                        << ",thick=" << snap.rejGeomThick
                        << ",ratio=" << snap.rejGeomRatio
                        << ",cold=" << snap.rejGeomCold
                        << ",oth=" << snap.rejGeomOther << ")";
                    for (U32 ti = 0u; ti < snap.topRejCount; ++ti)
                    {
                        const auto& s = snap.topRej[ti];
                        oss << " r" << ti << "("
                            << (s.isSelf ? "S" : "O")
                            << ",v=" << s.vCount
                            << ",i=" << s.iCount
                            << ",pbr=" << static_cast<U32>(s.isPbr)
                            << ",p0=" << static_cast<int>(s.p0 * 100.0f + 0.5f)
                            << ",p1=" << static_cast<int>(s.p1 * 100.0f + 0.5f)
                            << ",why=" << furShellDiagWhyName(s.whyCode)
                            << ",K=" << static_cast<U32>(s.maxLayers)
                            << ",mm=" << static_cast<int>(s.bestMm * 10.0f + 0.5f) * 0.1f
                            << ",rat=" << static_cast<int>(s.ratio * 100.0f + 0.5f)
                            << ",ext=" << static_cast<int>(s.extCm + 0.5f) << ")";
                    }
                    LL_INFOS("Firedodo") << oss.str() << LL_ENDL;
                }
            }

            if ((frameNum % 300u) != 0u || !isAnyRigged || !furMat.isAlphaSurface || isFoliage)
            {
                return;
            }

            U8 whyCode = 0u;
            if (!isFurFlagged)
            {
                if (!firedodo_d3d12_fur_shell_class::isMaterialEligibleForFurShell(furMat))
                {
                    if (furMat.isBomSkinBake || furMat.skinClass == firedodo_d3d12_skin_class::SkinClass::Skin) whyCode = 5u;
                    else if (furMat.isFullbright) whyCode = 6u;
                    else if (furMat.isGltfPbr && furMat.pbrMetallic >= 0.25f) whyCode = 3u;
                    else if (furMat.isGltfPbr && furMat.pbrRoughness < 0.35f) whyCode = 4u;
                    else if (!furMat.isGltfPbr && furMat.legacyGloss >= 0.65f) whyCode = 1u;
                    else if (!furMat.isGltfPbr && furMat.legacyEnvIntensity >= 0.35f) whyCode = 2u;
                    else whyCode = 7u;
                }
                else
                {
                    switch (geomFur.rejectReason)
                    {
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::FewVerts:        whyCode = 8u; break;
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::SmallExtent:     whyCode = 9u; break;
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::FewLayers:       whyCode = 10u; break;
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::ThicknessRange:  whyCode = 11u; break;
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::StepUniformity:  whyCode = 12u; break;
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::CombNonMonotone: whyCode = 13u; break;
                        case firedodo_d3d12_fur_shell_class::FurShellRejectReason::LowMatchRatio:   whyCode = 14u; break;
                        default: whyCode = 15u; break;
                    }
                }
            }

            std::lock_guard<std::mutex> lk(sDiagMtx);
            if (sDiag.frame != frameNum)
            {
                sDiag = FurShellDiagSnapshot{};
                sDiag.frame = frameNum;
                sPendingFrame.store(frameNum, std::memory_order_relaxed);
            }
            ++sDiag.anyTotal;
            if (isSelfRigged) ++sDiag.selfTotal;
            if (isFurFlagged)
            {
                ++sDiag.anyFlagged;
                if (isSelfRigged) ++sDiag.selfFlagged;
                return;
            }
            switch (whyCode)
            {
                case 1u:  ++sDiag.rejMatGloss; break;
                case 2u:  ++sDiag.rejMatEnv; break;
                case 3u:  ++sDiag.rejMatMetal; break;
                case 4u:  ++sDiag.rejMatRough; break;
                case 5u:  ++sDiag.rejMatSkin; break;
                case 6u:  ++sDiag.rejMatFb; break;
                case 7u:  ++sDiag.rejMatOther; break;
                case 10u: ++sDiag.rejGeomFewL; break;
                case 11u: ++sDiag.rejGeomThick; break;
                case 12u: ++sDiag.rejGeomStep; break;
                case 14u: ++sDiag.rejGeomRatio; break;
                case 15u: ++sDiag.rejGeomCold; break;
                default:  ++sDiag.rejGeomOther; break;
            }
            FurShellDiagSample sample{};
            sample.vCount = vCount;
            sample.iCount = iCount;
            sample.isSelf = isSelfRigged ? 1u : 0u;
            sample.isPbr = furMat.isGltfPbr ? 1u : 0u;
            sample.whyCode = whyCode;
            sample.maxLayers = geomFur.diagMaxLayers;
            sample.p0 = furMat.isGltfPbr ? furMat.pbrRoughness : furMat.legacyGloss;
            sample.p1 = furMat.isGltfPbr ? furMat.pbrMetallic : furMat.legacyEnvIntensity;
            sample.bestMm = geomFur.diagBestThicknessM * 1000.0f;
            sample.ratio = geomFur.confidence;
            sample.extCm = geomFur.diagMeshExtentM * 100.0f;

            auto betterThan = [](const FurShellDiagSample& a, const FurShellDiagSample& b) noexcept {
                if (a.isSelf != b.isSelf) return a.isSelf > b.isSelf;
                return a.vCount > b.vCount;
            };
            if (sDiag.topRejCount < sDiag.topRej.size())
            {
                sDiag.topRej[sDiag.topRejCount++] = sample;
                for (U32 k = sDiag.topRejCount - 1u; k > 0u && betterThan(sDiag.topRej[k], sDiag.topRej[k - 1u]); --k)
                {
                    std::swap(sDiag.topRej[k], sDiag.topRej[k - 1u]);
                }
            }
            else if (betterThan(sample, sDiag.topRej.back()))
            {
                sDiag.topRej.back() = sample;
                for (U32 k = static_cast<U32>(sDiag.topRej.size()) - 1u; k > 0u && betterThan(sDiag.topRej[k], sDiag.topRej[k - 1u]); --k)
                {
                    std::swap(sDiag.topRej[k], sDiag.topRej[k - 1u]);
                }
            }
        }
    }

    void resetStep2aMeshStages() { sStep2aMeshStages = {}; }

    void setStep2aArenaReserveHint(U64 vertices, U64 indices)
    {
        // Transient upload staging only, shared by all eligible slices in this harvest.
        sReserveVertices = std::min<U64>(vertices, 16u * 1024u * 1024u / sizeof(D3D12NativeSceneVertex));
        sReserveIndices = std::min<U64>(indices, 8u * 1024u * 1024u / sizeof(U32));
    }

    std::string step2aMeshStagesLog()
    {
        const auto& s = sStep2aMeshStages;
        std::ostringstream out;
        out << " drawSetupMs=" << s.setupMs << " sliceBookkeepingMs=" << s.sliceBookkeepingMs
            << " vertexPackMs=" << s.vertexPackMs << " indexPackMs=" << s.indexPackMs
            << " materialMs=" << s.materialMs << " furMs=" << s.furMs << " furN=" << s.furAnalyses
            << " arenaMs=" << s.arenaMs << " emitMs=" << s.emitMs
            << " inputVertices=" << s.inputVertices << " inputIndices=" << s.inputIndices;
        return out.str();
    }

    void SceneGBufferRecorder::appendDrawInfoBatchImpl(
        LLDrawInfo* info,
        bool isRiggedPass,
        U32 drawMode,
        LLViewerTexture* overrideTex,
        const LLColor4* fallbackFaceColor,
        U32 poolType,
        U32 callerObjLocalId,
        float precomputedDistSq,
        U32 passType,
        bool cacheOnly,
        const std::array<float, 4>& pbrEmissiveRgb)
    {
        Step2aMeshClock meshClock(activeStep2aProfile != nullptr && !isRiggedPass);
        auto& texResolver = *texResolverPtr;
        (void)texResolver;
        if (!info || info->mCount < 3 || !info->mVertexBuffer.notNull()) return;
        if (!cacheOnly && !sBakeRedirect.suppressMainScene && mergedDraws.size() >= kMaxDirectNativeSceneDraws) return;
        LLVertexBuffer* vb = info->mVertexBuffer.get();
        if (!vb || !vb->hasDataType(LLVertexBuffer::TYPE_VERTEX))
        {
            return;
        }
        const bool vbColdEvicted = firedodoIsVboColdCpuEvicted(vb);
        if (!vbColdEvicted && (!vb->getMappedData() || !vb->getMappedIndices()))
        {
            if (sBakeRedirect.active)
            {
                sBakeRedirect.hasIncompleteBake = true;
                noteFirstBakeIncompleteSubReason("vb-unmapped");
            }
            return;
        }
        const U32 vStart = info->mStart;
        const U32 vEnd = info->mEnd;
        const auto markVbRangeIntentionallySkipped = [&](U64 sliceKey = 0u) {
            markVbRangeRendered(vb, vStart, info->mEnd, sliceKey);
            if (sBakeRedirect.active && vb != nullptr)
            {
                noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
            }
        };
        const U32 idxType = vb->getIndicesType();
        const S32 idxStride = vb->getIndicesStride();
        const bool isIdx16 = (idxType == GL_UNSIGNED_SHORT && idxStride == 2);
        const bool isIdx32 = (idxType == GL_UNSIGNED_INT && idxStride == 4);
        if (!isIdx16 && !isIdx32)
        {
            return;
        }
        const U32 numVertsTotal = vb->getNumVerts();
        const U32 numIdxTotal = vb->getNumIndices();
        if (vStart >= numVertsTotal || vEnd >= numVertsTotal || vEnd < vStart)
        {
            return;
        }
        const U32 vCount = (vEnd - vStart) + 1u;
        const U32 iOffset = info->mOffset;
        const U32 iCount = (static_cast<U32>(info->mCount) / 3u) * 3u;
        if (vCount < 3u || vCount > 65536u || iCount < 3u ||
            static_cast<std::size_t>(iOffset) + static_cast<std::size_t>(iCount) > static_cast<std::size_t>(numIdxTotal))
        {
            return;
        }
        const bool isRiggedDraw = isRiggedPass || info->mSkinInfo.notNull();
        const U32 effectivePassType = (passType != 0u) ? passType : activeHarvestPassType;
        const bool isSecondaryOverlayPass =
            effectivePassType == LLRenderPass::PASS_POST_BUMP ||
            effectivePassType == LLRenderPass::PASS_POST_BUMP_RIGGED ||
            effectivePassType == LLRenderPass::PASS_GLOW ||
            effectivePassType == LLRenderPass::PASS_GLOW_RIGGED ||
            effectivePassType == LLRenderPass::PASS_GLTF_GLOW ||
            effectivePassType == LLRenderPass::PASS_GLTF_GLOW_RIGGED;
        if (!cacheOnly && !sBakeRedirect.active && isVbRangeRendered(vb, info->mStart, info->mEnd))
        {
            return;
        }
        const std::uint64_t drawKey = computeDrawCallKey(
            vb,
            vStart,
            vEnd,
            iOffset,
            iCount,
            isRiggedDraw,
            info->mAvatar.get(),
            info->mModelMatrix);
        if (!cacheOnly && !sBakeRedirect.active && renderedDrawKeys.contains(drawKey))
        {
            return;
        }
        std::size_t maxStaticDrawsAllowed = kMaxDirectNativeStaticDraws;
        if (!cacheOnly && !sBakeRedirect.suppressMainScene && !isRiggedDraw)
        {
            if (staticIndicesEmitted + iCount > kMaxDirectNativeStaticIndices ||
                staticVertsEmitted + vCount > kMaxDirectNativeStaticVertices ||
                staticDrawsEmitted >= kMaxDirectNativeStaticDraws)
            {
                return;
            }
            if (callerObjLocalId == 0u &&
                (staticVertsEmitted + vCount > (kMaxDirectNativeStaticVertices - 65536u) ||
                 staticDrawsEmitted >= (kMaxDirectNativeStaticDraws - 512u)))
            {
                const float drawDistSq = (precomputedDistSq >= 0.0f)
                    ? precomputedDistSq
                    : computeDrawInfoCamDistSq(info, camOriginArr);
                if (drawDistSq > (zFar * zFar * 1.25f))
                {
                    maxStaticDrawsAllowed = kMaxDirectNativeStaticDraws - 512u;
                    return;
                }
            }
        }
        if (!cacheOnly && !sBakeRedirect.suppressMainScene && !isRiggedDraw &&
            (plannedDynVerts + vCount > kMaxDirectNativeSceneVertices ||
             plannedDynIndices + iCount > kMaxDirectNativeSceneIndices))
        {
            return;
        }

        const bool isFailedFetchedGltf =
            info->mGLTFMaterial.notNull() &&
            firedodoIsFailedFetchedGltfMaterial(info->mGLTFMaterial.get());
        struct FailedGltfFallbackScope
        {
            LLDrawInfo* target = nullptr;
            LLPointer<LLFetchedGLTFMaterial> savedGltf;
            LLPointer<LLMaterial> savedLegacyMat;
            LLPointer<LLViewerTexture> savedNormalMap;
            LLPointer<LLViewerTexture> savedSpecularMap;

            ~FailedGltfFallbackScope() noexcept
            {
                if (target)
                {
                    target->mGLTFMaterial = savedGltf;
                    target->mMaterial = savedLegacyMat;
                    target->mNormalMap = savedNormalMap;
                    target->mSpecularMap = savedSpecularMap;
                }
            }
        } failedGltfScope;
        LLColor4 failedGltfFallbackColor(1.0f, 1.0f, 1.0f, 1.0f);
        if (isFailedFetchedGltf)
        {
            failedGltfScope.target = info;
            failedGltfScope.savedGltf = info->mGLTFMaterial;
            failedGltfScope.savedLegacyMat = info->mMaterial;
            failedGltfScope.savedNormalMap = info->mNormalMap;
            failedGltfScope.savedSpecularMap = info->mSpecularMap;
            if (fallbackFaceColor == nullptr)
            {
                const bool watched = failedGltfGroupsProbe &&
                    (!failedGltfGroupsProbe->watchBuffer || failedGltfGroupsProbe->watchBuffer == vb) &&
                    (failedGltfGroupsProbe->watchStart < 0 || static_cast<U32>(failedGltfGroupsProbe->watchStart) == vStart);
                struct FailedGltfFaceCacheKey
                {
                    const LLVertexBuffer* vb = nullptr;
                    U32 vStart = 0u;
                    const void* gltfMat = nullptr;
                    bool operator==(const FailedGltfFaceCacheKey& o) const noexcept
                    {
                        return vb == o.vb && vStart == o.vStart && gltfMat == o.gltfMat;
                    }
                };
                struct FailedGltfFaceCacheKeyHash
                {
                    std::size_t operator()(const FailedGltfFaceCacheKey& k) const noexcept
                    {
                        std::size_t h = std::hash<const void*>{}(k.vb);
                        h ^= std::hash<U32>{}(k.vStart) + 0x9e3779b97f4a7c15ULL + (h << 6u) + (h >> 2u);
                        h ^= std::hash<const void*>{}(k.gltfMat) + 0x9e3779b97f4a7c15ULL + (h << 6u) + (h >> 2u);
                        return h;
                    }
                };
                struct FailedGltfFaceCacheEntry
                {
                    LLColor4 color{1.0f, 1.0f, 1.0f, 1.0f};
                    LLUUID texId{};
                    U64 vboSerial = 0u;
                    U32 vboEpoch = 0u;
                    U32 cachedFrame = 0u;
                    U32 matchedObjLocalId = 0u;
                    bool hasColor = false;
                    bool hasTexId = false;
                    bool forceAlpha = false;
                };
                static thread_local std::unordered_map<
                    FailedGltfFaceCacheKey,
                    FailedGltfFaceCacheEntry,
                    FailedGltfFaceCacheKeyHash> sFailedGltfFallbackCache;
                static thread_local U32 sFailedGltfCacheLastPruneFrame = 0u;
                if (!watched &&
                    (sFailedGltfFallbackCache.size() > 2048u ||
                     (frameNum >= sFailedGltfCacheLastPruneFrame + 120u && !sFailedGltfFallbackCache.empty())))
                {
                    sFailedGltfCacheLastPruneFrame = frameNum;
                    for (auto itFg = sFailedGltfFallbackCache.begin(); itFg != sFailedGltfFallbackCache.end();)
                    {
                        if (frameNum < itFg->second.cachedFrame || (frameNum - itFg->second.cachedFrame) > 120u)
                        {
                            itFg = sFailedGltfFallbackCache.erase(itFg);
                        }
                        else
                        {
                            ++itFg;
                        }
                    }
                }
                uint64_t failedVbSer = 0u;
                uint32_t failedVbEp = 0u;
                bool usedFailedGltfCache = false;
                const FailedGltfFaceCacheKey fgKey{vb, vStart, failedGltfScope.savedGltf.get()};
                if (!watched)
                {
                    queryVboSerialAndEpochCached(vb, failedVbSer, failedVbEp);
                    const auto itFg = sFailedGltfFallbackCache.find(fgKey);
                    if (itFg != sFailedGltfFallbackCache.end() &&
                        itFg->second.vboSerial == failedVbSer &&
                        itFg->second.vboEpoch == failedVbEp &&
                        frameNum >= itFg->second.cachedFrame &&
                        (frameNum - itFg->second.cachedFrame) <= 60u)
                    {
                        const FailedGltfFaceCacheEntry& fg = itFg->second;
                        if (fg.hasColor)
                        {
                            failedGltfFallbackColor = fg.color;
                            fallbackFaceColor = &failedGltfFallbackColor;
                        }
                        if (!overrideTex && fg.hasTexId && fg.texId.notNull())
                        {
                            overrideTex = LLViewerTextureManager::getFetchedTexture(
                                fg.texId,
                                FTT_DEFAULT,
                                true,
                                LLGLTexture::BOOST_NONE,
                                LLViewerTexture::LOD_TEXTURE);
                        }
                        if (fg.forceAlpha)
                        {
                            poolType = LLDrawPool::POOL_ALPHA;
                            drawMode = 2u;
                        }
                        if (callerObjLocalId == 0u && fg.matchedObjLocalId != 0u)
                        {
                            callerObjLocalId = fg.matchedObjLocalId;
                        }
                        usedFailedGltfCache = true;
                    }
                }
                if (!usedFailedGltfCache)
                {
                LLFace* matchedFailedFace = nullptr;
                if (!watched && info->mAvatar.notNull() && !info->mAvatar->isDead())
                {
                    auto scanDrawableForFailedFace = [&](LLDrawable* drw) noexcept -> LLFace* {
                        if (!drw || drw->isDead()) return nullptr;
                        const S32 fc = drw->getNumFaces();
                        for (S32 fi = 0; fi < fc; ++fi)
                        {
                            LLFace* f = drw->getFace(fi);
                            if (f && f->getVertexBuffer() == vb &&
                                vStart >= f->getGeomStart() &&
                                vStart < f->getGeomStart() + std::max<U32>(1u, f->getGeomCount()))
                            {
                                return f;
                            }
                        }
                        return nullptr;
                    };
                    LLVOAvatar* avHint = info->mAvatar.get();
                    matchedFailedFace = scanDrawableForFailedFace(avHint->mDrawable.get());
                    if (!matchedFailedFace)
                    {
                        for (const auto& ap : avHint->mAttachmentPoints)
                        {
                            if (!ap.second) continue;
                            for (LLViewerObject* attObj : ap.second->mAttachedObjects)
                            {
                                if (!attObj || attObj->isDead() || attObj->isHUDAttachment()) continue;
                                matchedFailedFace = scanDrawableForFailedFace(attObj->mDrawable.get());
                                if (matchedFailedFace) break;
                                for (LLViewerObject* childObj : attObj->getChildren())
                                {
                                    if (!childObj || childObj->isDead()) continue;
                                    matchedFailedFace = scanDrawableForFailedFace(childObj->mDrawable.get());
                                    if (matchedFailedFace) break;
                                }
                                if (matchedFailedFace) break;
                            }
                            if (matchedFailedFace) break;
                        }
                    }
                }
                if (!matchedFailedFace)
                {
                    const auto* groups = watched && failedGltfGroupsProbe->forceLegacy
                        ? nullptr : currentFinalWorldGroups(frameNum, camera_projection, final_world_groups);
                    matchedFailedFace = recoverFailedFetchedGltfFace(
                        groups, vb, vStart, watched ? &failedGltfGroupsProbe->sample : nullptr);
                }
                LLViewerObject* matchedObj = matchedFailedFace ? matchedFailedFace->getViewerObject() : nullptr;
                const S32 rawTeOff = matchedFailedFace ? matchedFailedFace->getTEOffset() : 0;
                const U8 teIdx = (matchedObj && rawTeOff >= 0 && rawTeOff < static_cast<S32>(matchedObj->getNumTEs()))
                    ? static_cast<U8>(rawTeOff)
                    : 0u;
                const LLTextureEntry* matchedTe = (matchedFailedFace && matchedFailedFace->getTextureEntry())
                    ? matchedFailedFace->getTextureEntry()
                    : ((matchedObj && teIdx < matchedObj->getNumTEs())
                           ? matchedObj->getTE(teIdx)
                           : (!failedGltfScope.savedGltf->mTextureEntires.empty()
                                  ? *failedGltfScope.savedGltf->mTextureEntires.begin()
                                  : nullptr));
                bool hasCacheableLegacyOnly = true;
                if (matchedTe)
                {
                    failedGltfFallbackColor = matchedTe->getColor();
                    fallbackFaceColor = &failedGltfFallbackColor;
                    if (!overrideTex)
                    {
                        overrideTex = (matchedFailedFace && matchedFailedFace->getTexture())
                            ? matchedFailedFace->getTexture()
                            : (matchedObj ? matchedObj->getTEImage(teIdx) : nullptr);
                        if (!overrideTex && matchedTe->getID().notNull())
                        {
                            overrideTex = LLViewerTextureManager::getFetchedTexture(
                                matchedTe->getID(),
                                FTT_DEFAULT,
                                true,
                                LLGLTexture::BOOST_NONE,
                                LLViewerTexture::LOD_TEXTURE);
                        }
                    }
                    info->mMaterial = matchedTe->getMaterialParams();
                    if (info->mMaterial.notNull()) hasCacheableLegacyOnly = false;
                }
                else if (matchedFailedFace)
                {
                    failedGltfFallbackColor = matchedFailedFace->getFaceColor();
                    fallbackFaceColor = &failedGltfFallbackColor;
                }
                bool forceAlphaForFailed = false;
                if (matchedFailedFace)
                {
                    info->mNormalMap = matchedFailedFace->getTexture(LLRender::NORMAL_MAP)
                        ? matchedFailedFace->getTexture(LLRender::NORMAL_MAP)
                        : (matchedObj ? matchedObj->getTENormalMap(teIdx) : nullptr);
                    info->mSpecularMap = matchedFailedFace->getTexture(LLRender::SPECULAR_MAP)
                        ? matchedFailedFace->getTexture(LLRender::SPECULAR_MAP)
                        : (matchedObj ? matchedObj->getTESpecularMap(teIdx) : nullptr);
                    if (info->mNormalMap.notNull() || info->mSpecularMap.notNull())
                    {
                        hasCacheableLegacyOnly = false;
                    }
                    if (matchedFailedFace->getPoolType() == LLDrawPool::POOL_ALPHA ||
                        failedGltfFallbackColor.mV[3] < 0.99f)
                    {
                        poolType = LLDrawPool::POOL_ALPHA;
                        drawMode = 2u;
                        forceAlphaForFailed = true;
                    }
                }
                if (callerObjLocalId == 0u && matchedObj)
                {
                    callerObjLocalId = static_cast<U32>(matchedObj->getLocalID());
                }
                if (!watched && hasCacheableLegacyOnly && failedVbSer != 0u)
                {
                    FailedGltfFaceCacheEntry ent{};
                    ent.color = failedGltfFallbackColor;
                    ent.hasColor = (fallbackFaceColor != nullptr);
                    if (overrideTex && overrideTex->getID().notNull())
                    {
                        ent.texId = overrideTex->getID();
                        ent.hasTexId = true;
                    }
                    ent.vboSerial = failedVbSer;
                    ent.vboEpoch = failedVbEp;
                    ent.cachedFrame = frameNum;
                    ent.matchedObjLocalId = matchedObj ? static_cast<U32>(matchedObj->getLocalID()) : 0u;
                    ent.forceAlpha = forceAlphaForFailed;
                    sFailedGltfFallbackCache[fgKey] = ent;
                }
                }
            }
            info->mGLTFMaterial = nullptr;
        }

        const U8* baseBytePtr = vb->getMappedData();
        const U8* rawIdxBytePtr = vb->getMappedIndices();
        const LLVector4a* posBase = baseBytePtr
            ? reinterpret_cast<const LLVector4a*>(baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_VERTEX))
            : nullptr;
        const LLVector4a* normBase = (baseBytePtr && vb->hasDataType(LLVertexBuffer::TYPE_NORMAL))
            ? reinterpret_cast<const LLVector4a*>(baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_NORMAL))
            : nullptr;
        const LLVector2* uvBase = (baseBytePtr && vb->hasDataType(LLVertexBuffer::TYPE_TEXCOORD0))
            ? reinterpret_cast<const LLVector2*>(baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_TEXCOORD0))
            : nullptr;
        const U8* colBase = (baseBytePtr && !isFailedFetchedGltf && info->mGLTFMaterial.isNull() && vb->hasDataType(LLVertexBuffer::TYPE_COLOR))
            ? (baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_COLOR))
            : nullptr;
        const U8* emissiveBase = (baseBytePtr && vb->hasDataType(LLVertexBuffer::TYPE_EMISSIVE))
            ? (baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_EMISSIVE))
            : nullptr;
        const bool hasWeight4 = vb->hasDataType(LLVertexBuffer::TYPE_WEIGHT4);
        const LLVector4a* weightBase = (baseBytePtr && hasWeight4)
            ? reinterpret_cast<const LLVector4a*>(baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_WEIGHT4))
            : nullptr;
        const U16* idxPtr16 = (rawIdxBytePtr && isIdx16) ? reinterpret_cast<const U16*>(rawIdxBytePtr) : nullptr;
        const U32* idxPtr32 = (rawIdxBytePtr && isIdx32) ? reinterpret_cast<const U32*>(rawIdxBytePtr) : nullptr;

        const LLMatrix4a* skinPalette = nullptr;
        U32 skinPaletteCount = 0u;
        bool hasRiggedSkin = false;
        FrameAvatarSkinPaletteEntry* cachedAvatarPaletteEntry = nullptr;
        LLVOAvatar* resolvedAvatar = info->mAvatar.get();
        std::uint16_t ownerDecIdx = (activeHarvestAvatarDecIdx != 0u)
            ? activeHarvestAvatarDecIdx
            : sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(info, callerObjLocalId, 0u);
        U32 ownerAvatarLocalId = 0u;
        const auto noteIncompleteRiggedDraw = [&] {
            if (!ownerAvatarLocalId || sBakeRedirect.active || cacheOnly || !profileWorldCamera) return;
            const auto* control = resolvedAvatar && resolvedAvatar->isControlAvatar()
                ? static_cast<LLControlAvatar*>(resolvedAvatar) : nullptr;
            const auto* owner = control ? control->getAttachedAvatar() : resolvedAvatar;
            if (asyncRiggedPackAllowedForRemote ||
                (owner && owner->isSelf() && !selfInMouselookMainView && !activeHarvestHideInMainCameraView))
                noteIncompleteMainAvatar(ownerAvatarLocalId, frameNum);
        };
        const bool savedBatchHideInMainView = activeHarvestHideInMainCameraView;
        struct ScopedBatchHideInMainViewReset
        {
            bool& flag;
            bool prev;
            ~ScopedBatchHideInMainViewReset() noexcept { flag = prev; }
        } scopedBatchHideReset{activeHarvestHideInMainCameraView, savedBatchHideInMainView};
        if (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
        {
            const FrameAvatarDecisionEntry& ownerDec = sRoFrameAvatarDecisions[ownerDecIdx];
            ownerAvatarLocalId = ownerDec.avLocalId;
            if (!resolvedAvatar && ownerDec.avatarp && !ownerDec.avatarp->isDead())
            {
                resolvedAvatar = ownerDec.avatarp;
            }
            const bool isHiddenSelfBatchDraw =
                !sBakeRedirect.active && ownerDec.isSelf && isSelfDrawInfoHiddenInMouselook(info, callerObjLocalId);
            if (!sBakeRedirect.active &&
                ((!ownerDec.isSelf &&
                  (ownerDec.isInvisible || ownerDec.isJellyDoll || ownerDec.suppress3DInMainView)) ||
                 (isHiddenSelfBatchDraw && !retainMouselookHiddenSelfDraws)))
            {
                markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                return;
            }
            if (isHiddenSelfBatchDraw)
            {
                activeHarvestHideInMainCameraView = true;
            }
        }
        if (resolvedAvatar && !resolvedAvatar->isDead())
        {
            if (ownerAvatarLocalId == 0u)
            {
                ownerAvatarLocalId = static_cast<U32>(resolvedAvatar->getLocalID());
            }
            if (!sBakeRedirect.active && ownerDecIdx == 0u)
            {
                bool avInvisible = false;
                bool avJellyDoll = false;
                classifyAvatarVisibilityMode(resolvedAvatar, avInvisible, avJellyDoll);
                if (avInvisible || avJellyDoll)
                {
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    return;
                }
            }
        }
        if (isRiggedPass || info->mSkinInfo.notNull())
        {
            if (!resolvedAvatar && ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
            {
                resolvedAvatar = sRoFrameAvatarDecisions[ownerDecIdx].avatarp;
            }
            if (!resolvedAvatar && info->mFiredodoOwnerID.notNull())
            {
                if (LLViewerObject* ownerObj = gObjectList.findObject(info->mFiredodoOwnerID))
                {
                    resolvedAvatar = ownerObj->getAvatar();
                    if (!resolvedAvatar)
                    {
                        if (LLViewerObject* rootEdit = ownerObj->getRootEdit(); rootEdit && !rootEdit->isDead())
                        {
                            resolvedAvatar = rootEdit->getAvatar();
                        }
                    }
                }
            }
            if (!hasWeight4 || (!weightBase && !vbColdEvicted) ||
                info->mSkinInfo.isNull() || !resolvedAvatar || resolvedAvatar->isDead())
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("missing-skin-inputs");
                }
                else if (resolvedAvatar)
                {
                    noteIncompleteRiggedDraw();
                }
                return;
            }
            if (ownerAvatarLocalId == 0u)
            {
                ownerAvatarLocalId = static_cast<U32>(resolvedAvatar->getLocalID());
            }
            if (ownerDecIdx == 0u)
            {
                ownerDecIdx = sRoFrameAttachmentOwners.findByAvatar(resolvedAvatar);
            }
            if (!sBakeRedirect.active)
            {
                if (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
                {
                    const FrameAvatarDecisionEntry& rDec = sRoFrameAvatarDecisions[ownerDecIdx];
                    const bool isHiddenSelfRigBatch =
                        rDec.isSelf && isSelfDrawInfoHiddenInMouselook(info, callerObjLocalId);
                    if ((!rDec.isSelf && (rDec.isInvisible || rDec.isJellyDoll || rDec.suppress3DInMainView)) ||
                        (isHiddenSelfRigBatch && !retainMouselookHiddenSelfDraws))
                    {
                        markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                        return;
                    }
                    if (isHiddenSelfRigBatch)
                    {
                        activeHarvestHideInMainCameraView = true;
                    }
                }
                else
                {
                    bool avInvisible = false;
                    bool avJellyDoll = false;
                    classifyAvatarVisibilityMode(resolvedAvatar, avInvisible, avJellyDoll);
                    if (avInvisible || avJellyDoll)
                    {
                        markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                        return;
                    }
                }
            }
            skinPaletteCount = static_cast<U32>(LLSkinningUtil::getMeshJointCount(info->mSkinInfo.get()));
            if (skinPaletteCount == 0u)
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("zero-skin-joints");
                }
                else
                {
                    noteIncompleteRiggedDraw();
                }
                return;
            }
            hasRiggedSkin = true;
        }

        std::array<float, 16> drawWorldMatCamRel = identityCamRelMatrix;
        if (!hasRiggedSkin)
        {
            if (info->mModelMatrix)
            {
                const F32* mm = &info->mModelMatrix->mMatrix[0][0];
                drawWorldMatCamRel = {
                    mm[0], mm[4], mm[8],  mm[12] - camOriginArr[0],
                    mm[1], mm[5], mm[9],  mm[13] - camOriginArr[1],
                    mm[2], mm[6], mm[10], mm[14] - camOriginArr[2],
                    0.0f,  0.0f,  0.0f,   1.0f};
            }
            else
            {
                drawWorldMatCamRel = {
                    1.0f, 0.0f, 0.0f, -camOriginArr[0],
                    0.0f, 1.0f, 0.0f, -camOriginArr[1],
                    0.0f, 0.0f, 1.0f, -camOriginArr[2],
                    0.0f, 0.0f, 0.0f,  1.0f};
            }
        }

        const bool isAnyRiggedSurface = (isRiggedDraw || hasRiggedSkin);
        const bool isAvatarAttachmentSurface =
            activeHarvestIsAttachment ||
            (ownerDecIdx != 0u) ||
            (ownerAvatarLocalId != 0u) ||
            (resolvedAvatar != nullptr);
        const bool debugAlphaForDraw =
            showDebugAlpha &&
            !sBakeRedirect.active &&
            !cacheOnly &&
            !activeHarvestIsParticle &&
            !isSecondaryOverlayPass &&
            (!isAnyRiggedSurface || LLDrawPoolAlpha::sShowDebugAlphaRigged);
        float drawWorldRadius = isAnyRiggedSurface ? 1.6f : 1.0f;
        float computedDrawDistSq = 0.0f;
        if (isAnyRiggedSurface)
        {
            if (precomputedDistSq >= 0.0f)
            {
                computedDrawDistSq = precomputedDistSq;
            }
            else if (resolvedAvatar)
            {
                LLVector3 avPos = resolvedAvatar->getRenderPosition();
                if (!std::isfinite(avPos.mV[0]) || !std::isfinite(avPos.mV[1]) || !std::isfinite(avPos.mV[2]))
                {
                    avPos = resolvedAvatar->getPositionAgent();
                }
                const float adx = avPos.mV[0] - camOriginArr[0];
                const float ady = avPos.mV[1] - camOriginArr[1];
                const float adz = avPos.mV[2] - camOriginArr[2];
                const float dSq = adx * adx + ady * ady + adz * adz;
                computedDrawDistSq = std::isfinite(dSq) ? dSq : 0.0f;
            }
            else
            {
                computedDrawDistSq = computeDrawInfoCamDistSqAndRadius(info, camOriginArr, drawWorldRadius, nullptr);
            }
        }
        else
        {
            computedDrawDistSq = computeDrawInfoCamDistSqAndRadius(info, camOriginArr, drawWorldRadius, nullptr);
            if (precomputedDistSq >= 0.0f)
            {
                computedDrawDistSq = precomputedDistSq;
            }
        }
        const bool isSelfAvatarSurface =
            !sBakeRedirect.active && (resolvedAvatar && resolvedAvatar->isSelf());
        const bool isSelfRiggedSurface =
            isAnyRiggedSurface && isSelfAvatarSurface;
        const bool isPriorityRiggedSurface =
            isAnyRiggedSurface &&
            !sBakeRedirect.active &&
            (isSelfRiggedSurface || computedDrawDistSq <= 16.0f);
        const bool isAvatarBc7QualitySurface =
            !sBakeRedirect.active &&
            (isSelfAvatarSurface ||
             ((isAnyRiggedSurface || resolvedAvatar != nullptr) && computedDrawDistSq <= 100.0f));
        if (isSelfAvatarSurface)
        {
            texResolverPtr->activeDrawScreenGoalDim = kDirectNativeWorldTexDim;
        }
        else if (isAnyRiggedSurface)
        {
            const U32 riggedDistCapDim = firedodo_d3d12_cutover::firedodoComputeRiggedDistCapDim(computedDrawDistSq);
            const U32 covGoal = computeScreenCoverageGoalDim(computedDrawDistSq, drawWorldRadius, riggedDistCapDim);
            texResolverPtr->activeDrawScreenGoalDim = firedodo_d3d12_cutover::firedodoComputeRiggedScreenGoalDim(
                false, sBakeRedirect.active, computedDrawDistSq, covGoal, kBakeTextureMinExtent);
        }
        else
        {
            texResolverPtr->activeDrawScreenGoalDim = computeScreenCoverageGoalDim(computedDrawDistSq, drawWorldRadius, kDirectNativeWorldTexDim);
            if (sBakeRedirect.active)
            {
                texResolverPtr->activeDrawScreenGoalDim = std::clamp<U32>(
                    texResolverPtr->activeDrawScreenGoalDim,
                    kBakeTextureMinExtent,
                    firedodo_d3d12_cutover::kImpostorBakeMaxTexDim);
            }
        }
        if (poolType == LLDrawPool::POOL_TREE)
        {
            // LLDrawPoolTree requests 1024^2 texels for its leaf/trunk atlas.
            // Restore that quality goal while retaining native progressive admission.
            texResolverPtr->activeDrawScreenGoalDim = std::max<U32>(
                texResolverPtr->activeDrawScreenGoalDim, std::min<U32>(1024u, kDirectNativeWorldTexDim));
        }
        // Round 26 + R115 (Punkt 5): Impostor bake draws stay within [kBakeTextureMinExtent, 512 px]
        // matching the 512x512 impostor atlas cell (prevents 1024/2048 px ImpOnly bloat).
        if (sBakeRedirect.active && texResolverPtr->activeDrawScreenGoalDim != 0u)
        {
            texResolverPtr->activeDrawScreenGoalDim = std::clamp<U32>(
                texResolverPtr->activeDrawScreenGoalDim,
                kBakeTextureMinExtent,
                firedodo_d3d12_cutover::kImpostorBakeMaxTexDim);
        }
        if (sBakeRedirect.active)
        {
            texResolverPtr->activeDrawOwnerBit = firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake;
        }
        else if (isAnyRiggedSurface || resolvedAvatar != nullptr)
        {
            texResolverPtr->activeDrawOwnerBit = (resolvedAvatar && resolvedAvatar->isSelf())
                ? firedodo_d3d12_cutover::kWorldTexOwnerBitSelfAvatar
                : firedodo_d3d12_cutover::kWorldTexOwnerBitOtherAvatar;
        }
        else if (poolType == LLDrawPool::POOL_TERRAIN)
        {
            texResolverPtr->activeDrawOwnerBit = firedodo_d3d12_cutover::kWorldTexOwnerBitTerrain;
        }
        else
        {
            texResolverPtr->activeDrawOwnerBit = firedodo_d3d12_cutover::kWorldTexOwnerBitWorld;
        }

        const F32* texMat = info->mTextureMatrix ? &info->mTextureMatrix->mMatrix[0][0] : nullptr;
        if (texMat != nullptr)
        {
            firedodoPinVboPreventColdCpuEviction(vb);
            if (vbColdEvicted && info->mFiredodoOwnerID.notNull())
            {
                if (LLViewerObject* animObj = gObjectList.findObject(info->mFiredodoOwnerID);
                    animObj && !animObj->isDead() && animObj->mDrawable.notNull() && !animObj->mDrawable->isDead())
                {
                    gPipeline.markRebuild(animObj->mDrawable, LLDrawable::REBUILD_TCOORD);
                }
            }
        }
        const bool fallbackFaceExplicitlyOpaque =
            (fallbackFaceColor != nullptr &&
             fallbackFaceColor->mV[3] >= 0.995f &&
             info->mGLTFMaterial.isNull() &&
             !activeHarvestIsParticle);
        const bool vertexColorAlphaIsTransparency =
            !fallbackFaceExplicitlyOpaque &&
            (poolType == LLDrawPool::POOL_ALPHA ||
             info->mGLTFMaterial.notNull() ||
             (drawMode == 2u && fallbackFaceColor == nullptr));
        std::array<float, 4> baseCol = {1.0f, 1.0f, 1.0f, 1.0f};
        if (fallbackFaceColor)
        {
            if (!colBase)
            {
                baseCol = {
                    fallbackFaceColor->mV[0],
                    fallbackFaceColor->mV[1],
                    fallbackFaceColor->mV[2],
                    fallbackFaceColor->mV[3]};
            }
            else if ((!vertexColorAlphaIsTransparency ||
                      colBase[static_cast<std::size_t>(vStart) * 4u + 3u] == 255u) &&
                     fallbackFaceColor->mV[3] < 0.99f)
            {
                baseCol[3] *= fallbackFaceColor->mV[3];
            }
        }
        // R80 (A4) + Wildfire R149: Gate prim-glow emissive on RenderGlow, resolve true per-face
        // glow intensity from LLVertexBuffer::TYPE_EMISSIVE (never TYPE_COLOR opaque alpha = 255),
        // and reject non-glowing faces in shared VBOs whose TYPE_EMISSIVE byte is 0.
        static LLCachedControl<bool> renderGlowPrimCtrl(gSavedSettings, "RenderGlow", true);
        const bool glowFeatureEnabled = static_cast<bool>(renderGlowPrimCtrl) && LLPipeline::sRenderGlow;
        const bool hasGlowHint = info->mHasGlow || doesVbRangeHaveGlow(vb, vStart, vEnd);
        bool effectiveHasGlow = false;
        const float glow01 = resolveFiredodoVertexGlow01(
            glowFeatureEnabled,
            hasGlowHint,
            info->mEnvIntensity,
            emissiveBase,
            numVertsTotal,
            vStart,
            vEnd,
            effectiveHasGlow);
        const std::uint8_t drawBlendMode = classifyDrawInfoAlphaBlendMode(
            static_cast<U32>(info->mBlendFuncSrc),
            static_cast<U32>(info->mBlendFuncDst));
        const bool blendIgnoresSrcAlpha =
            (drawBlendMode == kFiredodoBlendAdditiveOneOne ||
             drawBlendMode == kFiredodoBlendModulateDestColor);
        // Wildfire R158: Lift low-range SL prim glow curve so typical 0.05..0.40 fairy lights / lamps
        // produce a clear halo, and encode Fullbright+Glow additively above 0.55f so glow <= 0.42
        // is never swallowed by the fullbright baseline.
        const float hdrGlowEmissive = effectiveHasGlow
            ? (glow01 * (1.20f + glow01 * 1.80f))
            : 0.0f;
        float roughness = (info->mShiny == 3u) ? 0.15f : (info->mShiny == 2u ? 0.30f : (info->mShiny == 1u ? 0.48f : 0.65f));
        float metallic = (info->mShiny >= 2u) ? 0.35f : 0.05f;
        float emissive = info->mFullbright
            ? (effectiveHasGlow ? (0.55f + hdrGlowEmissive) : 0.55f)
            : (effectiveHasGlow ? hdrGlowEmissive : 0.0f);

        U32 effectiveDrawMode = (drawBlendMode != kFiredodoBlendAlphaInvSrcAlpha) ? 2u : drawMode;
        float resolvedAlphaCutoff = 0.0f;
        const bool authoredPbrMask = pbrAuthoredMaskTrialEnabled() && info->mGLTFMaterial.notNull() &&
            info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK;

        LLViewerTexture* primaryTex = overrideTex ? overrideTex : info->mTexture.get();
        U32 normalTexSlot = 0u;
        U32 ormTexSlot = 0u;
        U32 emissiveTexSlot = 0u;
        U32 matFlags = isAnyRiggedSurface ? 128u : 0u;
        // R107: Flag authored SL texture animation on BOTH classic Blinn-Phong and glTF PBR draws
        // so texture-animated foliage is always classified as a dynamic shadow caster across all replay paths.
        if (texMat != nullptr)
        {
            matFlags |= kPbrAuthoredTextureAnimation;
        }
        const bool forceCleanUnlitNormals =
            (info->mGLTFMaterial.isNull() && info->mFullbright);
        if (forceCleanUnlitNormals)
        {
            matFlags |= kSceneMatFlagUnlitFullbright;
        }
        U32 pbrQualityGoalDim = isSelfRiggedSurface ? kDirectNativeWorldTexDim : texResolverPtr->activeDrawScreenGoalDim;
        float pbrMinVsize = static_cast<float>(pbrQualityGoalDim) * static_cast<float>(pbrQualityGoalDim);
        if (info->mGLTFMaterial.isNull() && !info->mFullbright && effectiveHasGlow)
        {
            matFlags |= 1024u;
        }
        bool hasGltfBaseColorTransform = false;
        float gltfBaseScaleU = 1.0f;
        float gltfBaseScaleV = 1.0f;
        float gltfBaseOffsetU = 0.0f;
        float gltfBaseOffsetV = 0.0f;
        float gltfBaseRot = 0.0f;
        float gltfBaseCosR = 1.0f;
        float gltfBaseSinR = 0.0f;
        bool gltfBaseTrigComputed = false;
        auto ensureGltfBaseTrig = [&]() noexcept {
            if (!gltfBaseTrigComputed)
            {
                if (std::fabs(gltfBaseRot) > 1e-5f)
                {
                    gltfBaseCosR = std::cos(gltfBaseRot);
                    gltfBaseSinR = std::sin(gltfBaseRot);
                }
                gltfBaseTrigComputed = true;
            }
        };
        float normScaleU = 1.0f;
        float normScaleV = 1.0f;
        if (info->mGLTFMaterial.notNull())
        {
            // When an object has a PBR (glTF) material, ONLY render the PBR material properties;
            // completely ignore any legacy Blinn-Phong diffuse texture, tint/alpha, shininess, or fullbright.
            matFlags |= 32u;
            if (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_OCCLUSION].notNull())
            {
                matFlags |= 64u;
            }
            {
                const LLUUID& ormId = info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS];
                const LLViewerFetchedTexture* initOrmTex = info->mGLTFMaterial->mMetallicRoughnessTexture.notNull()
                    ? info->mGLTFMaterial->mMetallicRoughnessTexture.get()
                    : (ormId.notNull() ? LLViewerTextureManager::findFetchedTexture(ormId, TEX_LIST_STANDARD) : nullptr);
                if ((ormId.notNull() || initOrmTex != nullptr) &&
                    !(initOrmTex != nullptr && initOrmTex->isMissingAsset()))
                {
                    matFlags |= 4096u;
                }
            }
            LLViewerTexture* gltfBaseTex = overrideTex ? overrideTex : info->mGLTFMaterial->mBaseColorTexture.get();
            if (!gltfBaseTex)
            {
                const LLUUID& baseColId = info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
                if (baseColId.notNull())
                {
                    if (LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(baseColId))
                    {
                        if (resolvedAvatar && !resolvedAvatar->isDead())
                        {
                            gltfBaseTex = resolvedAvatar->getBakedTexture(
                                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(baseColId));
                        }
                        if (!gltfBaseTex)
                        {
                            gltfBaseTex = info->mTexture.get();
                        }
                    }
                    else
                    {
                        info->mGLTFMaterial->mBaseColorTexture = LLViewerTextureManager::getFetchedTexture(
                            baseColId, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
                        gltfBaseTex = info->mGLTFMaterial->mBaseColorTexture.get();
                    }
                }
            }
            primaryTex = gltfBaseTex;
            refreshWorldTextureStats(primaryTex, pbrMinVsize);
            roughness = std::clamp(info->mGLTFMaterial->mRoughnessFactor, 0.0f, 1.0f);
            metallic = std::clamp(info->mGLTFMaterial->mMetallicFactor, 0.0f, 1.0f);
            const float pbrEmLuma = std::max({
                std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[0]) ? info->mGLTFMaterial->mEmissiveColor.mV[0] : 0.0f,
                std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[1]) ? info->mGLTFMaterial->mEmissiveColor.mV[1] : 0.0f,
                std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[2]) ? info->mGLTFMaterial->mEmissiveColor.mV[2] : 0.0f});
            emissive = (pbrEmLuma > 0.0f)
                ? std::clamp(pbrEmLuma, 0.0f, 64.0f)
                : (effectiveHasGlow ? hdrGlowEmissive : 0.0f);
            if (effectiveHasGlow)
            {
                emissive = std::max(emissive, hdrGlowEmissive);
                matFlags |= 1024u;
            }
            baseCol[0] = info->mGLTFMaterial->mBaseColor.mV[0];
            baseCol[1] = info->mGLTFMaterial->mBaseColor.mV[1];
            baseCol[2] = info->mGLTFMaterial->mBaseColor.mV[2];
            baseCol[3] = llclamp(info->mGLTFMaterial->mBaseColor.mV[3], 0.0f, 1.0f);
            const U32 primaryTfChannel =
                info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull()
                    ? LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR
                    : (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].notNull()
                           ? LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL
                           : (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull()
                                  ? LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS
                                  : LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR));
            const auto& baseTf = info->mGLTFMaterial->mTextureTransform[primaryTfChannel];
            gltfBaseScaleU = baseTf.mScale.mV[0];
            gltfBaseScaleV = baseTf.mScale.mV[1];
            gltfBaseOffsetU = baseTf.mOffset.mV[0];
            gltfBaseOffsetV = baseTf.mOffset.mV[1];
            gltfBaseRot = baseTf.mRotation;
            if (std::fabs(gltfBaseRot) > 1e-5f ||
                std::fabs(gltfBaseScaleU - 1.0f) > 1e-5f ||
                std::fabs(gltfBaseScaleV - 1.0f) > 1e-5f ||
                std::fabs(gltfBaseOffsetU) > 1e-5f ||
                std::fabs(gltfBaseOffsetV) > 1e-5f)
            {
                hasGltfBaseColorTransform = true;
            }
            if (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].notNull() &&
                primaryTfChannel != LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL)
            {
                const auto& normTf = info->mGLTFMaterial->mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL];
                if (std::fabs(gltfBaseScaleU) > 1e-4f && std::fabs(normTf.mScale.mV[0]) > 1e-4f)
                {
                    normScaleU = normTf.mScale.mV[0] / gltfBaseScaleU;
                }
                if (std::fabs(gltfBaseScaleV) > 1e-4f && std::fabs(normTf.mScale.mV[1]) > 1e-4f)
                {
                    normScaleV = normTf.mScale.mV[1] / gltfBaseScaleV;
                }
            }
            bool hasPositiveModelScale = true;
            if (info->mModelMatrix)
            {
                const F32* mm = &info->mModelMatrix->mMatrix[0][0];
                const float det3x3 =
                    mm[0] * (mm[5] * mm[10] - mm[6] * mm[9]) -
                    mm[1] * (mm[4] * mm[10] - mm[6] * mm[8]) +
                    mm[2] * (mm[4] * mm[9] - mm[5] * mm[8]);
                hasPositiveModelScale = std::isfinite(det3x3) && det3x3 > 0.0f;
            }
            if (info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
            {
                effectiveDrawMode = 1u;
                resolvedAlphaCutoff = authoredPbrMask ? info->mGLTFMaterial->mAlphaCutoff
                    : std::clamp(info->mGLTFMaterial->mAlphaCutoff, 0.01f, 0.99f);
                if (authoredPbrMask) matFlags |= kPbrAuthoredMask;
            }
            else if (info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND)
            {
                effectiveDrawMode = 2u;
                if (!isRiggedDraw && !hasRiggedSkin && hasPositiveModelScale && !info->mGLTFMaterial->mDoubleSided)
                {
                    matFlags |= kPbrSingleSidedBlend;
                }
                if (baseCol[3] < 0.004f && !blendIgnoresSrcAlpha && !debugAlphaForDraw)
                {
                    markVbRangeIntentionallySkipped();
                    return;
                }
            }
            else if (info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE)
            {
                effectiveDrawMode = (drawBlendMode != kFiredodoBlendAlphaInvSrcAlpha) ? 2u : 0u;
                resolvedAlphaCutoff = 0.0f;
                baseCol[3] = 1.0f;
            }
        }
        else
        {
            if (!primaryTex && !info->mTextureList.empty() && info->mTextureList[0].notNull())
            {
                primaryTex = info->mTextureList[0].get();
            }
            static constexpr float kShinyToEnv[4] = {0.0f, 0.25f, 0.50f, 0.75f};
            const float shinySpec = kShinyToEnv[std::min<U32>(info->mShiny, 3u)];
            float legacyGloss = shinySpec;
            float legacyEnv = shinySpec;
            if (info->mMaterial.notNull() && info->mMaterial->getSpecularID().notNull())
            {
                legacyGloss = std::clamp(static_cast<float>(info->mMaterial->getSpecularLightExponent()) * (1.0f / 255.0f), 0.0f, 1.0f);
                legacyEnv = std::clamp(static_cast<float>(info->mMaterial->getEnvironmentIntensity()) * (1.0f / 255.0f), 0.0f, 1.0f);
            }
            else if (info->mSpecularMap.notNull())
            {
                legacyGloss = std::clamp(info->mSpecColor.mV[3], 0.0f, 1.0f);
                legacyEnv = std::clamp(info->mEnvIntensity, 0.0f, 1.0f);
            }
            if (poolType == LLDrawPool::POOL_TREE || poolType == LLDrawPool::POOL_GRASS)
            {
                // Stock Firestorm treeF.glsl:52 / grassF.glsl write frag_data[1] = vec4(0.0) (purely matte).
                legacyGloss = 0.0f;
                legacyEnv = 0.0f;
            }
            roughness = std::clamp(1.0f - legacyGloss, 0.0f, 1.0f);
            metallic = std::clamp(legacyEnv, 0.0f, 1.0f);
            if (info->mMaterial.notNull())
            {
                const U8 diffAlphaMode = info->mMaterial->getDiffuseAlphaMode();
                const float explicitFaceAlpha = fallbackFaceColor ? fallbackFaceColor->mV[3] : baseCol[3];
                if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_MASK)
                {
                    if (drawBlendMode == kFiredodoBlendAlphaInvSrcAlpha &&
                        baseCol[3] >= 0.99f &&
                        explicitFaceAlpha >= 0.99f)
                    {
                        effectiveDrawMode = 1u;
                        resolvedAlphaCutoff = std::clamp(
                            static_cast<float>(info->mMaterial->getAlphaMaskCutoff()) * (1.0f / 255.0f),
                            0.01f,
                            0.99f);
                    }
                    else
                    {
                        effectiveDrawMode = 2u;
                    }
                }
                else if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND)
                {
                    if (poolType == LLDrawPool::POOL_ALPHA ||
                        drawMode == 2u ||
                        drawBlendMode != kFiredodoBlendAlphaInvSrcAlpha ||
                        baseCol[3] < 0.995f ||
                        explicitFaceAlpha < 0.995f)
                    {
                        effectiveDrawMode = 2u;
                    }
                }
                else if ((diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                          diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE) &&
                         poolType != LLDrawPool::POOL_ALPHA &&
                         drawMode != 2u &&
                         drawBlendMode == kFiredodoBlendAlphaInvSrcAlpha &&
                         baseCol[3] >= 0.99f)
                {
                    effectiveDrawMode = 0u;
                    resolvedAlphaCutoff = 0.0f;
                    if (diffAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE)
                    {
                        matFlags |= 1024u;
                        // R108 + Wildfire R159: Encode Blinn-Phong DIFFUSE_ALPHA_MODE_EMISSIVE with negative
                        // emissive: [-1.0, 0) = self-lit mask with 0 glow halo; < -1.001 = self-lit mask PLUS
                        // texAlpha-modulated Prim Glow (-1.0f - hdrGlowEmissive). Plain opaque Prim Glow stays
                        // positive so an ignored diffuse texture alpha=0 channel can never erase opaque glow.
                        if (!effectiveHasGlow)
                        {
                            emissive = -1.0f;
                        }
                        else if (!info->mFullbright)
                        {
                            emissive = -(1.0f + hdrGlowEmissive);
                        }
                    }
                }
            }
        }

        const bool isAvatarAttachmentOrRigged =
            isAnyRiggedSurface ||
            skinPalette != nullptr ||
            resolvedAvatar != nullptr ||
            ownerAvatarLocalId != 0u ||
            activeHarvestAvatarDecIdx != 0u;
        // Which of the avatar's baked textures `tex` is, or BAKED_NUM_INDICES when it is none of them.
        auto bakedIndexOfTex = [&](const LLViewerTexture* tex) noexcept
            -> LLAvatarAppearanceDefines::EBakedTextureIndex {
            if (!tex || !isAvatarAttachmentOrRigged) return LLAvatarAppearanceDefines::BAKED_NUM_INDICES;
            const LLUUID& tid = tex->getID();
            if (tid.notNull() &&
                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(tid))
            {
                return LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(tid);
            }
            if (resolvedAvatar && !resolvedAvatar->isDead())
            {
                static constexpr LLAvatarAppearanceDefines::EBakedTextureIndex kLookupOrder[] = {
                    LLAvatarAppearanceDefines::BAKED_HEAD,
                    LLAvatarAppearanceDefines::BAKED_UPPER,
                    LLAvatarAppearanceDefines::BAKED_LOWER,
                    LLAvatarAppearanceDefines::BAKED_EYES,
                    LLAvatarAppearanceDefines::BAKED_SKIRT,
                    LLAvatarAppearanceDefines::BAKED_LEFT_ARM,
                    LLAvatarAppearanceDefines::BAKED_LEFT_LEG,
                    LLAvatarAppearanceDefines::BAKED_AUX1,
                    LLAvatarAppearanceDefines::BAKED_AUX2,
                    LLAvatarAppearanceDefines::BAKED_AUX3,
                    LLAvatarAppearanceDefines::BAKED_HAIR,
                };
                for (const auto bi : kLookupOrder)
                {
                    const LLViewerTexture* bt = resolvedAvatar->getBakedTexture(static_cast<U8>(bi));
                    if (bt != nullptr && (bt == tex || (tid.notNull() && bt->getID() == tid)))
                    {
                        return bi;
                    }
                }
            }
            return LLAvatarAppearanceDefines::BAKED_NUM_INDICES;
        };
        // R109 + Wildfire R150: Identify solid BoM baked body/head/limb/eye textures (excluding BAKED_HAIR
        // and sheer BAKED_AUX1..3 overlay layers used on mesh heads for BoM eyelashes/brows/babyhair/makeup)
        // so BoM mesh bodies and BoM eyeballs (BAKED_EYES) stay in opaque/ALPHA_MASK (inside DXR TLAS so
        // DLSS-RR receives true white sclera uRrDiff instead of 0.18 fallback) while non-baked avatar hair,
        // eyelashes, eyebrows, BAKED_AUX1..3 overlays, and jewelry stay ALPHA_BLEND.
        auto isBomBakedBodyMaskTex = [&](const LLViewerTexture* tex) noexcept -> bool {
            const auto bi = bakedIndexOfTex(tex);
            return bi != LLAvatarAppearanceDefines::BAKED_NUM_INDICES &&
                   bi != LLAvatarAppearanceDefines::BAKED_HAIR &&
                   bi != LLAvatarAppearanceDefines::BAKED_AUX1 &&
                   bi != LLAvatarAppearanceDefines::BAKED_AUX2 &&
                   bi != LLAvatarAppearanceDefines::BAKED_AUX3;
        };
        const bool isPrimaryBomBakedBodyTex = isBomBakedBodyMaskTex(primaryTex);
        // Core solid BoM body bakes (head/upper/lower/eyes/skirt/limbs — excluding BAKED_HAIR and
        // sheer BAKED_AUX1..3 overlay layers) must never stay stranded in ALPHA_BLEND (pipelineKind = 2u)
        // when off-frustum or when solid skin has no >=1% alpha cutout (which drops CSM & DXR shadows).
        auto isCoreSolidBomBodyTex = [&](const LLViewerTexture* tex) noexcept -> bool {
            const auto bi = bakedIndexOfTex(tex);
            return bi == LLAvatarAppearanceDefines::BAKED_HEAD ||
                   bi == LLAvatarAppearanceDefines::BAKED_UPPER ||
                   bi == LLAvatarAppearanceDefines::BAKED_LOWER ||
                   bi == LLAvatarAppearanceDefines::BAKED_EYES ||
                   bi == LLAvatarAppearanceDefines::BAKED_SKIRT ||
                   bi == LLAvatarAppearanceDefines::BAKED_LEFT_ARM ||
                   bi == LLAvatarAppearanceDefines::BAKED_LEFT_LEG;
        };
        auto skinClassOfTex = [&](const LLViewerTexture* tex) noexcept -> firedodo_d3d12_skin_class::SkinClass {
            if (!tex && info->mGLTFMaterial.isNull())
            {
                return firedodo_d3d12_skin_class::SkinClass::Guess; // no texture to judge by
            }
            auto bi = bakedIndexOfTex(tex);
            if (bi == LLAvatarAppearanceDefines::BAKED_NUM_INDICES && info->mGLTFMaterial.notNull())
            {
                bi = bakedIndexOfTex(info->mTexture.get()); // a PBR material worn on a body part
            }
            return firedodo_d3d12_skin_class::classOfTexture(
                bi != LLAvatarAppearanceDefines::BAKED_NUM_INDICES
                    ? static_cast<int>(bi)
                    : firedodo_d3d12_skin_class::kNoBake);
        };
        // Phase 3: Client-side HairClass from actual per-face vertex weights & Skull attachment point
        // (zero in-world tags; cached by skinInfo hash so per-frame CPU overhead is negligible).
        firedodo_d3d12_hair_class::RiggedJointSummary drawRigJointSummary{};
        firedodo_d3d12_hair_class::RiggedWeightSummary drawRigWeightSummary{};
        firedodo_d3d12_fur_shell_class::WeightedJointMask drawWeightedJointMask{};
        if (info->mSkinInfo.notNull() && !info->mSkinInfo->mJointNames.empty())
        {
            struct CachedJointSummarySlot
            {
                U64 hash = 0u;
                std::size_t count = 0u;
                firedodo_d3d12_hair_class::RiggedJointSummary summary{};
                std::array<firedodo_d3d12_hair_class::JointBucket, 256u> buckets{};
            };
            static thread_local std::array<CachedJointSummarySlot, 256u> sJointSummaryCache{};
            const U64 skHash = info->mSkinInfo->mHash;
            const std::size_t jCount = std::min<std::size_t>(info->mSkinInfo->mJointNames.size(), 256u);
            CachedJointSummarySlot& slot = sJointSummaryCache[skHash & 255u];
            if (skHash != 0u && slot.hash == skHash && slot.count == jCount)
            {
                drawRigJointSummary = slot.summary;
            }
            else
            {
                firedodo_d3d12_hair_class::RiggedJointSummary freshSummary{};
                for (std::size_t ji = 0u; ji < jCount; ++ji)
                {
                    const std::string& jName = info->mSkinInfo->mJointNames[ji];
                    freshSummary.observe(jName);
                    slot.buckets[ji] = firedodo_d3d12_hair_class::classifyJointBucket(jName);
                }
                drawRigJointSummary = freshSummary;
                if (skHash != 0u)
                {
                    slot.hash = skHash;
                    slot.count = jCount;
                    slot.summary = freshSummary;
                }
            }
            if (weightBase != nullptr && vCount > 0u && vStart + vCount <= vb->getNumVerts())
            {
                const U32 step = std::max<U32>(1u, vCount / 64u);
                for (U32 vi = 0u; vi < vCount; vi += step)
                {
                    const F32* w4 = weightBase[vStart + vi].getF32ptr();
                    firedodo_d3d12_hair_class::accumulatePackedWeight4(
                        w4, slot.buckets.data(), jCount, drawRigWeightSummary);
                    firedodo_d3d12_fur_shell_class::observePackedWeight4(
                        w4, static_cast<std::uint32_t>(jCount), drawWeightedJointMask);
                }
            }
        }
        int drawAttachPointId = 0;
        if (isAvatarAttachmentSurface)
        {
            // Unrigged attachment draws carry their attachment matrix pointer in info->mModelMatrix
            // (whereas info->mFiredodoOwnerID stores the avatar owner UUID, not the attachment object UUID).
            if (info->mModelMatrix != nullptr)
            {
                drawAttachPointId = static_cast<int>(
                    sRoFrameAttachmentOwners.findPtrAttachPoint(
                        sRoFrameAttachmentOwners.matPtrSlots, info->mModelMatrix));
            }
            if (drawAttachPointId == 0 && info->mFiredodoOwnerID.notNull())
            {
                if (LLViewerObject* attObj = sRoFrameAttachmentOwners.findObjectByUuid(info->mFiredodoOwnerID))
                {
                    if (!attObj->isDead())
                    {
                        LLViewerObject* rootObj = static_cast<LLViewerObject*>(attObj->getRootEdit());
                        if (!rootObj || rootObj->isDead()) rootObj = attObj;
                        drawAttachPointId = static_cast<int>(ATTACHMENT_ID_FROM_STATE(rootObj->getAttachmentState()));
                    }
                }
            }
        }
        auto hairClassOfDraw = [&](const D3D12NativeMeshDrawItem& draw, const LLViewerTexture* tex) noexcept
            -> firedodo_d3d12_hair_class::HairClass
        {
            const bool isRiggedMat = ((draw.materialFlags & 128u) != 0u);
            if (!isRiggedMat && !draw.isAttachment)
            {
                return firedodo_d3d12_hair_class::HairClass::None;
            }
            const auto bi = bakedIndexOfTex(tex);
            const int bakedIdx = (bi != LLAvatarAppearanceDefines::BAKED_NUM_INDICES)
                ? static_cast<int>(bi)
                : firedodo_d3d12_skin_class::kNoBake;
            const bool isAlphaCard = ((draw.materialFlags & (16u | 256u | 512u | 16384u)) != 0u) ||
                (draw.pipelineKind == 2u) ||
                ((draw.pipelineKind == 1u) &&
                 (draw.skinClass != firedodo_d3d12_skin_class::SkinClass::Skin) &&
                 (bakedIdx == firedodo_d3d12_skin_class::kNoBake));
            if (isRiggedMat)
            {
                return firedodo_d3d12_hair_class::classifyRiggedSurfaceWithWeights(
                    drawRigWeightSummary, drawRigJointSummary, draw.skinClass, bakedIdx, isAlphaCard, drawAttachPointId);
            }
            return firedodo_d3d12_hair_class::classifyUnriggedAttachment(
                drawAttachPointId, draw.skinClass, bakedIdx, isAlphaCard);
        };
        const bool isPrimaryCoreSolidBomBodyTex = isCoreSolidBomBodyTex(primaryTex);
        const bool hasExplicitAuthoredMask =
            (info->mGLTFMaterial.notNull() &&
             info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK) ||
            (info->mGLTFMaterial.isNull() &&
             ((info->mMaterial.notNull() &&
               info->mMaterial->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_MASK) ||
              info->mDiffuseAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_MASK));
        // R108 + R109: Never leave non-authored avatar hair/jewelry/ribbons in hard ALPHA_MASK (pipelineKind = 1u);
        // preserve explicit authored DIFFUSE_ALPHA_MODE_MASK / glTF ALPHA_MODE_MASK and BoM baked body cutouts.
        if (isAvatarAttachmentOrRigged &&
            effectiveDrawMode == 1u &&
            !hasExplicitAuthoredMask &&
            !isPrimaryBomBakedBodyTex &&
            poolType != LLDrawPool::POOL_TREE &&
            poolType != LLDrawPool::POOL_GRASS)
        {
            effectiveDrawMode = 2u;
            resolvedAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
        }

        const bool hasExplicitBlinnAlphaBlend =
            info->mGLTFMaterial.isNull() &&
            info->mMaterial.notNull() &&
            info->mMaterial->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND;
        auto isBlankOrDefaultBlendTex = [](const LLViewerTexture* t) noexcept -> bool {
            if (!t) return true;
            const LLUUID& id = t->getID();
            return id.isNull() || id == IMG_DEFAULT || id == IMG_WHITE ||
                id == LLUUID("5748decc-f629-461c-9a36-a35a221fe21f");
        };
        const bool allowUntexturedGlassBlend =
            hasExplicitBlinnAlphaBlend &&
            baseCol[3] < 0.99f &&
            isBlankOrDefaultBlendTex(primaryTex);
        if (resolvedAvatar && resolvedAvatar->isSelf())
        {
            noteAndBoostSelfAvatarTex(primaryTex);
            noteAndBoostSelfAvatarTex(info->mNormalMap.get());
            noteAndBoostSelfAvatarTex(info->mSpecularMap.get());
            for (const auto& tEntry : info->mTextureList)
            {
                noteAndBoostSelfAvatarTex(tEntry.get());
            }
            if (const LLFetchedGLTFMaterial* gmSelf = dynamic_cast<const LLFetchedGLTFMaterial*>(info->mGLTFMaterial.get()))
            {
                noteAndBoostSelfAvatarTex(gmSelf->mBaseColorTexture.get());
                noteAndBoostSelfAvatarTex(gmSelf->mNormalTexture.get());
                noteAndBoostSelfAvatarTex(gmSelf->mMetallicRoughnessTexture.get());
                noteAndBoostSelfAvatarTex(gmSelf->mEmissiveTexture.get());
            }
        }
        const bool canPromoteBlinnAlphaBlend =
            info->mGLTFMaterial.isNull() &&
            (info->mMaterial.isNull() || hasExplicitBlinnAlphaBlend) &&
            (isAvatarAttachmentOrRigged ||
             hasExplicitBlinnAlphaBlend ||
             info->mShiny == 0u ||
             poolType == LLDrawPool::POOL_ALPHA ||
             drawMode == 2u);
        const bool canAutoPromoteTexMask =
            poolType != LLDrawPool::POOL_ALPHA &&
            drawMode != 2u &&
            drawBlendMode == kFiredodoBlendAlphaInvSrcAlpha &&
            info->mGLTFMaterial.isNull() &&
            !info->mFullbright &&
            (isRiggedDraw ||
             hasRiggedSkin ||
             info->mShiny == 0u ||
             info->mMaterial.notNull() ||
             poolType == LLDrawPool::POOL_ALPHA_MASK ||
             poolType == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
             poolType == LLDrawPool::POOL_TREE ||
             poolType == LLDrawPool::POOL_GRASS) &&
            (info->mMaterial.isNull() ||
             (info->mMaterial->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_NONE &&
              info->mMaterial->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
              info->mMaterial->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_BLEND));
        const bool canPromoteBomSolidBodyMask =
            isAvatarAttachmentOrRigged &&
            info->mGLTFMaterial.isNull() &&
            !info->mFullbright &&
            drawBlendMode == kFiredodoBlendAlphaInvSrcAlpha &&
            baseCol[3] >= 0.99f &&
            (!fallbackFaceColor || fallbackFaceColor->mV[3] >= 0.99f) &&
            (info->mMaterial.isNull() ||
             (info->mMaterial->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_NONE &&
              info->mMaterial->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
              info->mMaterial->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_BLEND));
        const float bomSolidBodyMaskCutoff =
            (info->mAlphaMaskCutoff > 0.01f && info->mAlphaMaskCutoff < 1.0f)
                ? info->mAlphaMaskCutoff
                : 0.5f;
        if (effectiveDrawMode == 1u || canAutoPromoteTexMask)
        {
            texResolverPtr->activeDrawIsAlphaMaskOrFoliage = true;
            if (std::isfinite(computedDrawDistSq) &&
                computedDrawDistSq >= 0.0f &&
                computedDrawDistSq <= 1600.0f &&
                texResolverPtr->activeDrawScreenGoalDim < 512u)
            {
                texResolverPtr->activeDrawScreenGoalDim = 512u;
            }
            if (!isSelfRiggedSurface && pbrQualityGoalDim < texResolverPtr->activeDrawScreenGoalDim)
            {
                pbrQualityGoalDim = texResolverPtr->activeDrawScreenGoalDim;
                pbrMinVsize = static_cast<float>(pbrQualityGoalDim) * static_cast<float>(pbrQualityGoalDim);
            }
        }
        const float autoMaskCutoff =
            (info->mAlphaMaskCutoff > 0.01f &&
             info->mAlphaMaskCutoff < 1.0f &&
             std::fabs(info->mAlphaMaskCutoff - 0.5f) > 1e-4f)
                ? info->mAlphaMaskCutoff
                : 0.20f;

        if (effectiveDrawMode == 1u && resolvedAlphaCutoff <= 0.0f && !authoredPbrMask)
        {
            resolvedAlphaCutoff = (info->mAlphaMaskCutoff > 0.01f && info->mAlphaMaskCutoff < 1.0f)
                ? info->mAlphaMaskCutoff
                : 0.5f;
        }
        if (!authoredPbrMask && !blendIgnoresSrcAlpha && baseCol[3] < 0.004f && !debugAlphaForDraw)
        {
            markVbRangeIntentionallySkipped();
            return;
        }
        if (!debugAlphaForDraw &&
            info->mGLTFMaterial.isNull() &&
            info->mTextureList.size() <= 1u &&
            (effectiveDrawMode != 0u || canAutoPromoteTexMask) &&
            isBuiltInInvisibleTexture(primaryTex))
        {
            markVbRangeIntentionallySkipped();
            return;
        }

        auto peekGltfSecondaryTexture = [&](U32 roleIdx, const LLPointer<LLViewerFetchedTexture>& matSlot) noexcept -> LLViewerTexture* {
            if (matSlot.notNull())
            {
                return matSlot.get();
            }
            const LLUUID& roleId = info->mGLTFMaterial->mTextureId[roleIdx];
            if (roleId.notNull() &&
                resolvedAvatar &&
                !resolvedAvatar->isDead() &&
                LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(roleId))
            {
                return resolvedAvatar->getBakedTexture(
                    LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(roleId));
            }
            return nullptr;
        };
        auto resolveGltfSecondaryTexture = [&](U32 roleIdx, LLPointer<LLViewerFetchedTexture>& matSlot) -> LLViewerTexture* {
            if (matSlot.notNull())
            {
                return matSlot.get();
            }
            const LLUUID& roleId = info->mGLTFMaterial->mTextureId[roleIdx];
            if (roleId.isNull())
            {
                return nullptr;
            }
            if (LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(roleId))
            {
                if (resolvedAvatar && !resolvedAvatar->isDead())
                {
                    return resolvedAvatar->getBakedTexture(
                        LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(roleId));
                }
                return nullptr;
            }
            matSlot = LLViewerTextureManager::getFetchedTexture(
                roleId, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
            return matSlot.get();
        };

        auto secondaryTextureKeysStillMatch = [&](U32 normalSlot, U32 ormSlot, U32 emissiveSlot) noexcept -> bool {
            if (info->mGLTFMaterial.notNull())
            {
                LLViewerTexture* nTex = peekGltfSecondaryTexture(
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture);
                LLViewerTexture* oTex = peekGltfSecondaryTexture(
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture);
                LLViewerTexture* eTex = peekGltfSecondaryTexture(
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture);
                return cachedWorldTextureSlotMatchesKey(normalSlot, worldTextureKeyForTex(nTex), true) &&
                    cachedWorldTextureSlotMatchesKey(ormSlot, worldTextureKeyForTex(oTex), false) &&
                    cachedWorldTextureSlotMatchesKey(emissiveSlot, worldTextureKeyForTex(eTex), false);
            }
            return cachedWorldTextureSlotMatchesKey(normalSlot, worldTextureKeyForTex(info->mNormalMap.get()), false) &&
                cachedWorldTextureSlotMatchesKey(ormSlot, worldTextureKeyForTex(info->mSpecularMap.get()), false) &&
                cachedWorldTextureSlotMatchesKey(emissiveSlot, 0u, false);
        };
        bool secondaryMaterialResolved = false;
        auto resolveSecondaryMaterialTextures = [&]() {
            if (secondaryMaterialResolved) return;
            secondaryMaterialResolved = true;
            // R115 (Punkt 5): Sync normal/ORM/emissive goal dim with the primary color texture's GPU mip feedback.
            const U32 secQualityGoalDim = texResolverPtr->computeSecondaryGoalDimFromPrimaryFeedback(
                primaryTex, 0u, pbrQualityGoalDim, !isSelfRiggedSurface);
            const float secMinVsize = static_cast<float>(secQualityGoalDim) * static_cast<float>(secQualityGoalDim);
            const U32 savedSecScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
            if (!isSelfRiggedSurface && secQualityGoalDim < texResolverPtr->activeDrawScreenGoalDim)
            {
                texResolverPtr->activeDrawScreenGoalDim = secQualityGoalDim;
            }
            if (info->mGLTFMaterial.notNull())
            {
                LLViewerTexture* normTex = resolveGltfSecondaryTexture(
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture);
                if (normTex != nullptr)
                {
                    firedodo_d3d12_cutover::noteWorldTexLinearData(worldTextureKeyForTex(normTex));
                    refreshWorldTextureStats(normTex, secMinVsize);
                    normalTexSlot = resolveWorldTextureSrvSlot(
                        normTex, 0u, isPriorityRiggedSurface, secQualityGoalDim, true);
                    if (normalTexSlot != 0u)
                    {
                        matFlags |= 1u;
                    }
                }
                LLViewerTexture* ormTex = resolveGltfSecondaryTexture(
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture);
                if (ormTex != nullptr)
                {
                    const auto* fetchedOrm =
                        (ormTex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                         ormTex->getType() == LLViewerTexture::LOD_TEXTURE)
                            ? static_cast<const LLViewerFetchedTexture*>(ormTex)
                            : nullptr;
                    if ((fetchedOrm && fetchedOrm->isMissingAsset()) ||
                        (info->mGLTFMaterial->mMetallicRoughnessTexture.notNull() &&
                         info->mGLTFMaterial->mMetallicRoughnessTexture->isMissingAsset()))
                    {
                        matFlags &= ~4096u;
                    }
                    else
                    {
                        const U64 ormTexKey = worldTextureKeyForTex(ormTex);
                        firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(ormTexKey);
                        firedodo_d3d12_cutover::noteWorldTexLinearData(ormTexKey);
                        refreshWorldTextureStats(ormTex, secMinVsize);
                        ormTexSlot = resolveWorldTextureSrvSlot(
                            ormTex, 0u, isPriorityRiggedSurface, secQualityGoalDim);
                        if (ormTexSlot != 0u)
                        {
                            matFlags |= 2u;
                        }
                    }
                }
                LLViewerTexture* emTex = resolveGltfSecondaryTexture(
                    LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture);
                if (emTex != nullptr)
                {
                    refreshWorldTextureStats(emTex, secMinVsize);
                    emissiveTexSlot = resolveWorldTextureSrvSlot(
                        emTex, 0u, isPriorityRiggedSurface, secQualityGoalDim);
                    if (emissiveTexSlot != 0u)
                    {
                        matFlags |= 4u;
                        const float emLuma = std::max({
                            std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[0]) ? info->mGLTFMaterial->mEmissiveColor.mV[0] : 0.0f,
                            std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[1]) ? info->mGLTFMaterial->mEmissiveColor.mV[1] : 0.0f,
                            std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[2]) ? info->mGLTFMaterial->mEmissiveColor.mV[2] : 0.0f});
                        emissive = std::clamp(emLuma, 0.0f, 64.0f);
                    }
                }
            }
            else
            {
                if (normalTexSlot == 0u && info->mNormalMap.notNull())
                {
                    const bool legacyNormalCarriesGloss =
                        (info->mMaterial.notNull() && info->mMaterial->getSpecularID().notNull()) ||
                        info->mSpecularMap.notNull() ||
                        info->mShiny != 0u;
                    const U64 legacyNormKey = worldTextureKeyForTex(info->mNormalMap.get());
                    firedodo_d3d12_cutover::noteWorldTexLinearData(legacyNormKey);
                    if (legacyNormalCarriesGloss || isPriorityRiggedSurface)
                    {
                        firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(worldTextureKeyForTex(info->mNormalMap.get()));
                    }
                    refreshWorldTextureStats(info->mNormalMap.get(), secMinVsize);
                    normalTexSlot = resolveWorldTextureSrvSlot(
                        info->mNormalMap.get(), 0u, isPriorityRiggedSurface, secQualityGoalDim, false);
                    if (normalTexSlot != 0u)
                    {
                        matFlags |= 1u;
                    }
                }
                if (ormTexSlot == 0u && info->mSpecularMap.notNull())
                {
                    const U64 specMapKey = worldTextureKeyForTex(info->mSpecularMap.get());
                    firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(specMapKey);
                    firedodo_d3d12_cutover::noteWorldTexLinearData(specMapKey);
                    refreshWorldTextureStats(info->mSpecularMap.get(), secMinVsize);
                    ormTexSlot = resolveWorldTextureSrvSlot(
                        info->mSpecularMap.get(), 0u, isPriorityRiggedSurface, secQualityGoalDim);
                    if (ormTexSlot != 0u)
                    {
                        matFlags |= 8u;
                    }
                }
            }
            texResolverPtr->activeDrawScreenGoalDim = savedSecScreenGoal;
        };

        U32 localObjId = callerObjLocalId;
        if (localObjId == 0u && hasRiggedSkin && resolvedAvatar)
        {
            localObjId = static_cast<U32>(resolvedAvatar->getLocalID());
        }

        const U32 numTexList = (info->mGLTFMaterial.isNull() && !overrideTex && info->mTextureList.size() > 1u)
            ? static_cast<U32>(std::min<std::size_t>(info->mTextureList.size(), 32u))
            : 0u;
        const bool hasMapTexIndex =
            numTexList > 1u &&
            (vb->getTypeMask() & LLVertexBuffer::MAP_TEXTURE_INDEX) != 0u;
        static thread_local std::array<std::vector<U32>, 32> sPerTexIndicesScratch;

        const F32* rawModelMat = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
        const bool hasHiddenVerts = doesVbRangeOverlapHidden(vb, vStart, vEnd);
        PbrRoleUvBasis pbrRoleUvBasis{};
        std::optional<PbrRoleUvPair> pbrRoleUvPair;
        // A live draw-info with source UVs has a known primary KHR and animation basis.
        // Raw geometry fallback and cache-only replay keep their existing role coordinates.
        if (pbrRoleUvTrial && uvBase && info->mGLTFMaterial.notNull())
        {
            pbrRoleUvBasis = makePbrRoleUvBasis(gltfBaseScaleU, gltfBaseScaleV, gltfBaseRot,
                gltfBaseOffsetU, gltfBaseOffsetV, hasGltfBaseColorTransform, nullptr);
            const auto& material = *info->mGLTFMaterial;
            const auto orm = LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS;
            const auto emissiveMap = LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE;
            pbrRoleUvPair = makePbrRoleUvPair(pbrRoleUvBasis,
                (material.mMetallicRoughnessTexture.notNull() || material.mTextureId[orm].notNull())
                    ? &material.mTextureTransform[orm] : nullptr,
                (material.mEmissiveTexture.notNull() || material.mTextureId[emissiveMap].notNull())
                    ? &material.mTextureTransform[emissiveMap] : nullptr);
        }
        else if (pbrRoleUvTrial && uvBase && info->mGLTFMaterial.isNull() &&
                 info->mMaterial.notNull() && texMat == nullptr && vCount >= 3u)
        {
            // Match Firestorm materialV.glsl:93-99: legacy LLMaterial faces can have independent Normal
            // (TEXCOORD1) and Specular (TEXCOORD2) repeat/offset/rotation relative to Diffuse (TEXCOORD0).
            const LLVector2* legacyNormUvBase = (vb->hasDataType(LLVertexBuffer::TYPE_TEXCOORD1) &&
                info->mNormalMap.notNull())
                ? reinterpret_cast<const LLVector2*>(baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_TEXCOORD1))
                : nullptr;
            const LLVector2* legacySpecUvBase = (vb->hasDataType(LLVertexBuffer::TYPE_TEXCOORD2) &&
                info->mSpecularMap.notNull())
                ? reinterpret_cast<const LLVector2*>(baseBytePtr + vb->getOffset(LLVertexBuffer::TYPE_TEXCOORD2))
                : nullptr;
            auto fitLegacyRoleAffine = [&](const LLVector2* targetUvBase, PbrRoleUvTransform& outTf) noexcept -> bool {
                if (!targetUvBase) return false;
                const U32 probeLimit = std::min<U32>(vEnd, vStart + 64u);
                bool differs = false;
                for (U32 vi = vStart; vi < std::min<U32>(probeLimit, vStart + 8u); ++vi)
                {
                    if (std::fabs(targetUvBase[vi].mV[0] - uvBase[vi].mV[0]) > 1e-4f ||
                        std::fabs(targetUvBase[vi].mV[1] - uvBase[vi].mV[1]) > 1e-4f)
                    {
                        differs = true;
                        break;
                    }
                }
                if (!differs) return false;
                const double u0 = uvBase[vStart].mV[0];
                const double v0 = uvBase[vStart].mV[1];
                double bestAbsDet = 0.0;
                U32 bestB = vStart, bestC = vStart;
                for (U32 b = vStart + 1u; b < probeLimit; ++b)
                {
                    const double du1 = static_cast<double>(uvBase[b].mV[0]) - u0;
                    const double dv1 = static_cast<double>(uvBase[b].mV[1]) - v0;
                    if (du1 * du1 + dv1 * dv1 < 1e-10) continue;
                    for (U32 c = b + 1u; c < probeLimit; ++c)
                    {
                        const double du2 = static_cast<double>(uvBase[c].mV[0]) - u0;
                        const double dv2 = static_cast<double>(uvBase[c].mV[1]) - v0;
                        const double ad = std::fabs(du1 * dv2 - dv1 * du2);
                        if (ad > bestAbsDet)
                        {
                            bestAbsDet = ad;
                            bestB = b;
                            bestC = c;
                        }
                    }
                    if (bestAbsDet > 1e-3) break;
                }
                if (bestAbsDet < 1e-7) return false;
                const double du1 = static_cast<double>(uvBase[bestB].mV[0]) - u0;
                const double dv1 = static_cast<double>(uvBase[bestB].mV[1]) - v0;
                const double du2 = static_cast<double>(uvBase[bestC].mV[0]) - u0;
                const double dv2 = static_cast<double>(uvBase[bestC].mV[1]) - v0;
                const double det = du1 * dv2 - dv1 * du2;
                const double tu0 = targetUvBase[vStart].mV[0], tv0 = targetUvBase[vStart].mV[1];
                const double dtu1 = static_cast<double>(targetUvBase[bestB].mV[0]) - tu0;
                const double dtv1 = static_cast<double>(targetUvBase[bestB].mV[1]) - tv0;
                const double dtu2 = static_cast<double>(targetUvBase[bestC].mV[0]) - tu0;
                const double dtv2 = static_cast<double>(targetUvBase[bestC].mV[1]) - tv0;
                const double r00 = (dtu1 * dv2 - dtu2 * dv1) / det;
                const double r01 = (du1 * dtu2 - du2 * dtu1) / det;
                const double r02 = tu0 - r00 * u0 - r01 * v0;
                const double r10 = (dtv1 * dv2 - dtv2 * dv1) / det;
                const double r11 = (du1 * dtv2 - du2 * dtv1) / det;
                const double r12 = tv0 - r10 * u0 - r11 * v0;
                const double vals[6] = {r00, r01, r02, r10, r11, r12};
                for (double x : vals)
                {
                    if (!std::isfinite(x) || std::fabs(x) > 1e4) return false;
                }
                for (U32 vi = vStart; vi < std::min<U32>(probeLimit, vStart + 12u); ++vi)
                {
                    const double su = uvBase[vi].mV[0], sv = uvBase[vi].mV[1];
                    const double pu = r00 * su + r01 * sv + r02;
                    const double pv = r10 * su + r11 * sv + r12;
                    if (std::fabs(pu - targetUvBase[vi].mV[0]) > 2e-3 ||
                        std::fabs(pv - targetUvBase[vi].mV[1]) > 2e-3)
                    {
                        return false;
                    }
                }
                outTf = {
                    static_cast<float>(r00), static_cast<float>(r01), static_cast<float>(r02),
                    static_cast<float>(r10), static_cast<float>(r11), static_cast<float>(r12)};
                return true;
            };
            PbrRoleUvPair legacyPair{kIdentityPbrRoleUv, kIdentityPbrRoleUv};
            const bool hasNormTf = fitLegacyRoleAffine(legacyNormUvBase, legacyPair[0]);
            const bool hasSpecTf = fitLegacyRoleAffine(legacySpecUvBase, legacyPair[1]);
            if (hasNormTf || hasSpecTf)
            {
                pbrRoleUvPair = legacyPair;
            }
        }
        const std::array<float, 6> drawGpuTexMat2x3 = (texMat != nullptr)
            ? extractGpuTexMatrix2x3(
                  texMat,
                  hasGltfBaseColorTransform,
                  gltfBaseScaleU,
                  gltfBaseScaleV,
                  gltfBaseRot,
                  gltfBaseOffsetU,
                  gltfBaseOffsetV)
            : std::array<float, 6>{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        const bool drawHasNonIdentityGpuTexMat =
            (texMat != nullptr) && !firedodoIsIdentityTexMatrix2x3(drawGpuTexMat2x3);
        uint64_t vboSerial = 0u;
        uint32_t vboEpoch = 0u;
        queryVboSerialAndEpochCached(vb, vboSerial, vboEpoch);
        bool isStaticRegionModelMatrix = false;
        if (rawModelMat != nullptr)
        {
            for (const F32* regMm : sStaticRegionRenderMatPtrs)
            {
                if (regMm == rawModelMat)
                {
                    isStaticRegionModelMatrix = true;
                    break;
                }
            }
        }
        const std::uint64_t drawVelocitySliceBaseId =
            (!isRiggedDraw && !hasRiggedSkin && !activeHarvestIsParticle &&
             info->mModelMatrix != nullptr && !isStaticRegionModelMatrix)
            ? computeStaticVboSliceKey(
                  nullptr,
                  vboSerial != 0u ? vboSerial : static_cast<uint64_t>(reinterpret_cast<std::uintptr_t>(baseBytePtr)),
                  0u,
                  vStart,
                  vCount,
                  iOffset,
                  iCount,
                  0u)
            : 0u;
        const bool isFoliageDrawPool =
            (poolType == LLDrawPool::POOL_TREE || poolType == LLDrawPool::POOL_GRASS);
        U32 pbrRoleUvIndex = 0u;
        float activeSliceEffectiveAlpha = baseCol[3];
        std::array<float, 3> activeSliceExactWorldTrans{0.0f, 0.0f, 0.0f};
        bool activeSliceHasExactWorldTrans = false;
        bool drawInfoGeomFurQueried = false;
        firedodo_d3d12_fur_shell_class::FurShellFaceResult drawInfoGeomFur{};
        std::shared_ptr<const firedodo_d3d12_fur_shell_class::FurShellCollapseData> drawInfoGeomFurCollapse;
        auto evaluateDrawInfoGeomFurShell = [&]() noexcept -> const firedodo_d3d12_fur_shell_class::FurShellFaceResult& {
            if (drawInfoGeomFurQueried)
            {
                return drawInfoGeomFur;
            }
            drawInfoGeomFurQueried = true;
            if (isFoliageDrawPool || vCount < 8u || vb == nullptr)
            {
                return drawInfoGeomFur;
            }
            firedodo_d3d12_fur_shell_class::Affine3x4 vboToMeters =
                firedodo_d3d12_fur_shell_class::Affine3x4::identity();
            float riggedMetricScale = 1.0f;
            std::uint64_t scaleMix = 0u;
            if (isAnyRiggedSurface && info->mSkinInfo.notNull())
            {
                // NOTE: Rigged LLVertexBuffer positions/normals already have mBindShapeMatrix baked
                // in by LLFace::getGeometryVolume (llface.cpp). Only the residual bind-shape-to-meters
                // skinning scale (mInvBindMatrix * jointWorld, e.g. 0.01 for cm-scale Maya exports or
                // LLControlAvatar::mGlobalScale for resized Animesh) applies to posBase; raw LLVolumeFace
                // fallback below applies mBindShapeMatrix * riggedMetricScale.
                riggedMetricScale = resolveRiggedBindToMetersScaleCached(
                    info->mSkinInfo.get(),
                    resolvedAvatar,
                    frameNum,
                    skinPalette,
                    skinPaletteCount,
                    drawWeightedJointMask.anyWeighted ? &drawWeightedJointMask : nullptr);
                if (std::fabs(riggedMetricScale - 1.0f) > 0.03f)
                {
                    vboToMeters = firedodo_d3d12_fur_shell_class::Affine3x4::fromScale(
                        riggedMetricScale, riggedMetricScale, riggedMetricScale);
                }
                scaleMix =
                    (info->mSkinInfo->mHash * 0x9E3779B97F4A7C15ULL) ^
                    (static_cast<std::uint64_t>(
                         firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(riggedMetricScale)) << 1u) ^
                    1ULL;
            }
            else if (!isAnyRiggedSurface && info->mModelMatrix != nullptr)
            {
                const F32* mm = &info->mModelMatrix->mMatrix[0][0];
                const float c0 = std::sqrt(mm[0] * mm[0] + mm[1] * mm[1] + mm[2] * mm[2]);
                const float c1 = std::sqrt(mm[4] * mm[4] + mm[5] * mm[5] + mm[6] * mm[6]);
                const float c2 = std::sqrt(mm[8] * mm[8] + mm[9] * mm[9] + mm[10] * mm[10]);
                if (std::isfinite(c0) && std::isfinite(c1) && std::isfinite(c2) &&
                    (std::fabs(c0 - 1.0f) > 0.01f || std::fabs(c1 - 1.0f) > 0.01f || std::fabs(c2 - 1.0f) > 0.01f))
                {
                    vboToMeters = firedodo_d3d12_fur_shell_class::Affine3x4::fromSlRowMajor16(
                        mm, 1.0f, true /* zeroTranslation */);
                    scaleMix =
                        (static_cast<std::uint64_t>(firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(c0)) << 22u) ^
                        (static_cast<std::uint64_t>(firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(c1)) << 12u) ^
                        (static_cast<std::uint64_t>(firedodo_d3d12_fur_shell_class::quantizeScaleForCacheKey(c2)) << 2u);
                }
            }
            std::uint64_t fKey = (vboSerial != 0u)
                ? vboSerial
                : static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(vb));
            fKey ^= static_cast<std::uint64_t>(vboEpoch) * 0x9E3779B97F4A7C15ULL;
            fKey ^= (static_cast<std::uint64_t>(vStart) << 32u) | static_cast<std::uint64_t>(vCount);
            fKey ^= scaleMix * 0xBF58476D1CE4E5B9ULL;
            if (hasMapTexIndex)
            {
                fKey ^= 0x243F6A8885A308D3ULL;
            }
            if (fKey == 0u) fKey = 1u;

            struct CachedDrawInfoFurShellEntry
            {
                firedodo_d3d12_fur_shell_class::FurShellFaceResult faceRes{};
                std::shared_ptr<const firedodo_d3d12_fur_shell_class::FurShellCollapseData> collapse;
            };
            static thread_local firedodo_d3d12_fur_shell_class::FixedFurShellCache<
                CachedDrawInfoFurShellEntry, 16384u> sDrawInfoFurShellCache{};
            if (const auto* cached = sDrawInfoFurShellCache.find(fKey))
            {
                drawInfoGeomFur = cached->faceRes;
                drawInfoGeomFurCollapse = cached->collapse;
                return drawInfoGeomFur;
            }

            // Pace fresh fur-shell geometry analyses during dense club teleports so Step 2a
            // never spikes when hundreds of new alpha meshes stream in on a single frame.
            static thread_local U32 sFurBudgetFrame = 0xFFFFFFFFu;
            static thread_local U32 sFurBudgetUsed = 0u;
            static thread_local double sFurBudgetMs = 0.0;
            if (sFurBudgetFrame != frameNum)
            {
                sFurBudgetFrame = frameNum;
                sFurBudgetUsed = 0u;
                sFurBudgetMs = 0.0;
            }
            constexpr U32 kMaxFreshFurGeomAnalysesPerFrame = 24u;
            constexpr double kMaxFreshFurGeomMsPerFrame = 2.5;
            if (!isSelfRiggedSurface &&
                (sFurBudgetUsed >= kMaxFreshFurGeomAnalysesPerFrame || sFurBudgetMs >= kMaxFreshFurGeomMsPerFrame))
            {
                return drawInfoGeomFur;
            }
            // Defer heavy non-avatar static alpha meshes during camera motion so turning past
            // large foliage/curtain/overlay meshes never blocks the main thread.
            if (!isSelfRiggedSurface && !isAvatarAttachmentOrRigged && !isAnyRiggedSurface &&
                isCameraMovingForBudget && vCount >= 16384u)
            {
                return drawInfoGeomFur;
            }
            ++sFurBudgetUsed;
            struct ScopedFurBudgetTimer
            {
                std::chrono::steady_clock::time_point start;
                double& budgetMs;
                ~ScopedFurBudgetTimer() noexcept
                {
                    const double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - start).count();
                    budgetMs += ms;
                    sStep2aMeshStages.furMs += ms;
                    ++sStep2aMeshStages.furAnalyses;
                }
            } furBudgetTimer{std::chrono::steady_clock::now(), sFurBudgetMs};

            const bool vboReadable =
                (posBase != nullptr && normBase != nullptr && uvBase != nullptr &&
                 vStart + vCount <= vb->getNumVerts());
            bool didAnalyzeGeometry = vboReadable;
            if (vboReadable)
            {
                // Multi-face sibling VBO scanning (up to 262k verts) targets rigged Animesh & clothes;
                // skip it for large non-avatar static alpha meshes to avoid double-running analyzeFurShellMesh.
                const bool allowMultiFaceVboScan =
                    isAvatarAttachmentOrRigged || isAnyRiggedSurface ||
                    (vb->getNumVerts() <= 65536u && vCount < 16384u);
                drawInfoGeomFur = firedodo_d3d12_fur_shell_class::analyzeFurShellVboSlice(
                    posBase, sizeof(LLVector4a),
                    normBase, sizeof(LLVector4a),
                    uvBase, sizeof(LLVector2),
                    vb->getNumVerts(),
                    vStart,
                    vCount,
                    vboToMeters,
                    allowMultiFaceVboScan);
            }

            bool deferCacheStore = false;
            LLVOVolume* furOwnerVol = nullptr;
            std::uint32_t furMatchedTeMask = 0u;
            const bool allowVolFallback =
                (isAnyRiggedSurface && info->mSkinInfo.notNull()) ||
                (!isAnyRiggedSurface && isAvatarAttachmentSurface && info->mFiredodoOwnerID.notNull());
            if (allowVolFallback && (!vboReadable || !drawInfoGeomFur.isFurShell))
            {
                LLVOVolume* ownerVol = findOwningRiggedVolumeForSlice(
                    info, resolvedAvatar, vb, vStart, vEnd, furMatchedTeMask);
                if (ownerVol != nullptr)
                {
                    furOwnerVol = ownerVol;
                    const auto volRes = analyzeRiggedVolumeFurShell(
                        ownerVol,
                        isAnyRiggedSurface ? info->mSkinInfo.get() : nullptr,
                        resolvedAvatar,
                        frameNum,
                        skinPalette,
                        skinPaletteCount,
                        riggedMetricScale,
                        drawWeightedJointMask.anyWeighted,
                        furMatchedTeMask,
                        deferCacheStore);
                    if (!deferCacheStore)
                    {
                        didAnalyzeGeometry = true;
                    }
                    if (volRes.isFurShell ||
                        (!drawInfoGeomFur.isFurShell &&
                         (volRes.diagMaxLayers > drawInfoGeomFur.diagMaxLayers ||
                          (volRes.diagMaxLayers == drawInfoGeomFur.diagMaxLayers && volRes.confidence > drawInfoGeomFur.confidence) ||
                          drawInfoGeomFur.rejectReason == firedodo_d3d12_fur_shell_class::FurShellRejectReason::None)))
                    {
                        drawInfoGeomFur = volRes;
                    }
                }
            }

            if (drawInfoGeomFur.isFurShell &&
                drawInfoGeomFur.confidence >= firedodo_d3d12_fur_shell_class::kFurUpsampleMinConfidence)
            {
                const void* rawIdxSlice = idxPtr16
                    ? static_cast<const void*>(idxPtr16 + iOffset)
                    : (idxPtr32 ? static_cast<const void*>(idxPtr32 + iOffset) : nullptr);
                const std::size_t rawIdxStride = idxPtr16 ? sizeof(U16) : sizeof(U32);
                if (vboReadable && rawIdxSlice != nullptr && iCount >= 3u &&
                    vCount <= firedodo_d3d12_fur_shell_class::kMaxFurCollapseVerts)
                {
                    std::vector<std::array<float, 3>> sibPos;
                    std::vector<std::array<float, 3>> sibNorm;
                    std::vector<std::array<float, 2>> sibUv;
                    const U32 totalVbVerts = vb->getNumVerts();
                    if (drawInfoGeomFur.isMultiFaceVbo && totalVbVerts > vCount && totalVbVerts <= 262144u)
                    {
                        auto toMeterPt = [&](const F32* p, float outM[3]) noexcept -> bool {
                            if (vboToMeters.isIdentity)
                            {
                                outM[0] = p[0]; outM[1] = p[1]; outM[2] = p[2];
                                return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
                            }
                            outM[0] = vboToMeters.m[0] * p[0] + vboToMeters.m[1] * p[1] + vboToMeters.m[2] * p[2] + vboToMeters.m[3];
                            outM[1] = vboToMeters.m[4] * p[0] + vboToMeters.m[5] * p[1] + vboToMeters.m[6] * p[2] + vboToMeters.m[7];
                            outM[2] = vboToMeters.m[8] * p[0] + vboToMeters.m[9] * p[1] + vboToMeters.m[10] * p[2] + vboToMeters.m[11];
                            return std::isfinite(outM[0]) && std::isfinite(outM[1]) && std::isfinite(outM[2]);
                        };
                        float minX = 1e30f, minY = 1e30f, minZ = 1e30f;
                        float maxX = -1e30f, maxY = -1e30f, maxZ = -1e30f;
                        for (U32 si = 0u; si < vCount; ++si)
                        {
                            float mp[3]{};
                            if (!toMeterPt(posBase[vStart + si].getF32ptr(), mp)) continue;
                            minX = std::min(minX, mp[0]); minY = std::min(minY, mp[1]); minZ = std::min(minZ, mp[2]);
                            maxX = std::max(maxX, mp[0]); maxY = std::max(maxY, mp[1]); maxZ = std::max(maxZ, mp[2]);
                        }
                        if (minX <= maxX)
                        {
                            constexpr float kPadM = 0.040f;
                            minX -= kPadM; minY -= kPadM; minZ -= kPadM;
                            maxX += kPadM; maxY += kPadM; maxZ += kPadM;
                            const std::size_t capSib = std::min<std::size_t>(totalVbVerts - vCount, 32768u);
                            sibPos.reserve(std::min<std::size_t>(capSib, 4096u));
                            sibNorm.reserve(std::min<std::size_t>(capSib, 4096u));
                            sibUv.reserve(std::min<std::size_t>(capSib, 4096u));
                            for (U32 svi = 0u; svi < totalVbVerts && sibPos.size() < capSib; ++svi)
                            {
                                if (svi >= vStart && svi < vStart + vCount) continue;
                                const F32* sp = posBase[svi].getF32ptr();
                                float mp[3]{};
                                if (!toMeterPt(sp, mp)) continue;
                                if (mp[0] < minX || mp[0] > maxX ||
                                    mp[1] < minY || mp[1] > maxY ||
                                    mp[2] < minZ || mp[2] > maxZ)
                                {
                                    continue;
                                }
                                const F32* sn = normBase[svi].getF32ptr();
                                const LLVector2& suv = uvBase[svi];
                                sibPos.push_back({sp[0], sp[1], sp[2]});
                                sibNorm.push_back({sn[0], sn[1], sn[2]});
                                sibUv.push_back({suv.mV[0], suv.mV[1]});
                            }
                        }
                    }
                    std::vector<std::uint8_t> vertGroups;
                    if (hasMapTexIndex && numTexList > 1u)
                    {
                        vertGroups.resize(vCount);
                        for (U32 si = 0u; si < vCount; ++si)
                        {
                            const U32 rawTexIdx = reinterpret_cast<const U32*>(posBase[vStart + si].getF32ptr())[3];
                            vertGroups[si] = static_cast<std::uint8_t>(std::min(rawTexIdx, numTexList - 1u));
                        }
                    }
                    auto col = std::make_shared<firedodo_d3d12_fur_shell_class::FurShellCollapseData>(
                        firedodo_d3d12_fur_shell_class::extractFurShellCollapse(
                            posBase + vStart, sizeof(LLVector4a),
                            normBase + vStart, sizeof(LLVector4a),
                            uvBase + vStart, sizeof(LLVector2),
                            vCount,
                            rawIdxSlice, rawIdxStride, iCount, vStart,
                            vboToMeters,
                            isAnyRiggedSurface,
                            drawInfoGeomFur,
                            sibPos.empty() ? nullptr : sibPos.data(), sizeof(std::array<float, 3>),
                            sibNorm.empty() ? nullptr : sibNorm.data(), sizeof(std::array<float, 3>),
                            sibUv.empty() ? nullptr : sibUv.data(), sizeof(std::array<float, 2>),
                            static_cast<std::uint32_t>(sibPos.size()),
                            vertGroups.empty() ? nullptr : vertGroups.data()));
                    if (col->isValid)
                    {
                        drawInfoGeomFurCollapse = std::move(col);
                    }
                }
                if ((!drawInfoGeomFurCollapse || !drawInfoGeomFurCollapse->isValid) &&
                    !vboReadable && furOwnerVol != nullptr && furMatchedTeMask != 0u &&
                    (furMatchedTeMask & (furMatchedTeMask - 1u)) == 0u &&
                    vCount <= firedodo_d3d12_fur_shell_class::kMaxFurCollapseVerts)
                {
                    // Cold-evicted single-face rigged/attachment VBO: extract full single-face collapse
                    // and per-vertex tangent-frame comb directly from the matching LLVolumeFace!
                    const LLVolume* volMesh = furOwnerVol->getVolume();
                    S32 singleTe = -1;
                    for (S32 bi = 0; bi < static_cast<S32>(firedodo_d3d12_fur_shell_class::kMaxTrackedFaces); ++bi)
                    {
                        if ((furMatchedTeMask & (1u << static_cast<std::uint32_t>(bi))) != 0u)
                        {
                            singleTe = bi;
                            break;
                        }
                    }
                    if (volMesh && volMesh->isMeshAssetLoaded() &&
                        singleTe >= 0 && singleTe < volMesh->getNumVolumeFaces())
                    {
                        const LLVolumeFace& vf = volMesh->getVolumeFace(singleTe);
                        if (vf.mPositions && vf.mNormals && vf.mTexCoords && vf.mIndices &&
                            vf.mNumVertices > 0 && static_cast<U32>(vf.mNumVertices) == vCount &&
                            vf.mNumIndices >= 3 && static_cast<U32>(vf.mNumIndices) == iCount)
                        {
                            const LLVector3 objScale = furOwnerVol->getScale();
                            const auto volToMeters = (isAnyRiggedSurface && info->mSkinInfo.notNull())
                                ? firedodo_d3d12_fur_shell_class::Affine3x4::fromSlRowMajor16(
                                      info->mSkinInfo->mBindShapeMatrix.getF32ptr(), riggedMetricScale)
                                : firedodo_d3d12_fur_shell_class::Affine3x4::fromScale(
                                      objScale.mV[0], objScale.mV[1], objScale.mV[2]);
                            auto col = std::make_shared<firedodo_d3d12_fur_shell_class::FurShellCollapseData>(
                                firedodo_d3d12_fur_shell_class::extractFurShellCollapse(
                                    vf.mPositions, sizeof(LLVector4a),
                                    vf.mNormals, sizeof(LLVector4a),
                                    vf.mTexCoords, sizeof(LLVector2),
                                    vCount,
                                    vf.mIndices, sizeof(U16), iCount, 0u,
                                    volToMeters,
                                    isAnyRiggedSurface,
                                    drawInfoGeomFur));
                            if (col->isValid)
                            {
                                drawInfoGeomFurCollapse = std::move(col);
                            }
                        }
                    }
                }
                if (!drawInfoGeomFurCollapse || !drawInfoGeomFurCollapse->isValid)
                {
                    // Cold/evicted or volume-fallback: valid multi-face sub-shell span using detected thickness & layer count.
                    auto col = std::make_shared<firedodo_d3d12_fur_shell_class::FurShellCollapseData>();
                    const std::uint8_t authoredK = std::max<std::uint8_t>(
                        drawInfoGeomFur.shellCount,
                        static_cast<std::uint8_t>(firedodo_d3d12_fur_shell_class::kMinShellLayers));
                    const float totalH = (drawInfoGeomFur.medianThicknessM > firedodo_d3d12_fur_shell_class::kMinStackThicknessM)
                        ? drawInfoGeomFur.medianThicknessM
                        : firedodo_d3d12_fur_shell_class::tierRepresentativeThicknessM(drawInfoGeomFur.tier);
                    col->isValid = true;
                    col->isCollapsedSingleFace = false;
                    col->authoredShellCount = authoredK;
                    col->tier = drawInfoGeomFur.tier;
                    if (drawInfoGeomFur.medianRelH >= 0.0f)
                    {
                        if (!drawInfoGeomFur.isOutermostFace &&
                            drawInfoGeomFur.medianNextStepM >= firedodo_d3d12_fur_shell_class::kMinStepThicknessM)
                        {
                            col->hStart = std::clamp(drawInfoGeomFur.medianRelH, drawInfoGeomFur.hasOpaqueCore ? 0.22f : 0.16f, 0.85f);
                            col->medianThicknessM = std::clamp(
                                drawInfoGeomFur.medianNextStepM,
                                firedodo_d3d12_fur_shell_class::kMinStepThicknessM,
                                firedodo_d3d12_fur_shell_class::kMaxStackThicknessM * 0.65f);
                            col->hEnd = std::clamp(
                                col->hStart + col->medianThicknessM / std::max(totalH, 0.0008f),
                                std::min(col->hStart + 0.25f, 1.0f),
                                1.0f);
                        }
                        else
                        {
                            col->hStart = std::clamp(drawInfoGeomFur.medianRelH * 0.68f, 0.55f, 0.72f);
                            col->hEnd = 1.0f;
                            col->medianThicknessM = std::clamp(
                                std::max(totalH * 0.55f, 0.0028f),
                                0.0022f,
                                0.0085f);
                        }
                    }
                    else
                    {
                        col->medianThicknessM = std::clamp(totalH * 0.65f, 0.0025f, 0.0080f);
                        col->hStart = 0.28f;
                        col->hEnd = 1.0f;
                    }
                    col->sourceVertexCount = vCount;
                    drawInfoGeomFurCollapse = std::move(col);
                }
            }

            if (didAnalyzeGeometry && !deferCacheStore)
            {
                sDrawInfoFurShellCache.store(fKey, CachedDrawInfoFurShellEntry{drawInfoGeomFur, drawInfoGeomFurCollapse});
            }
            return drawInfoGeomFur;
        };

        auto appendOrdinaryDraw = [&](D3D12NativeMeshDrawItem& draw, U32 velocitySubIdx = 0u, LLViewerTexture* subDrawTex = nullptr) {
            if (isAvatarAttachmentSurface)
            {
                draw.isAttachment = true;
            }
            const bool isRiggedMatForClass = ((draw.materialFlags & 128u) != 0u);
            const bool isEyeByBone = isRiggedMatForClass &&
                (drawRigWeightSummary.hasWeights()
                    ? drawRigWeightSummary.isEyeBallRigCandidate()
                    : drawRigJointSummary.isEyeBallOnlyRig());
            const bool isTeethByBone = isRiggedMatForClass &&
                (drawRigWeightSummary.hasWeights()
                    ? drawRigWeightSummary.isTeethRigCandidate()
                    : drawRigJointSummary.isTeethOnlyRig());
            const bool isEyeByAttach = !isRiggedMatForClass && draw.isAttachment &&
                firedodo_d3d12_hair_class::isEyeAttachPoint(drawAttachPointId);
            draw.isKnownNonSkinOrgan = false;
            if (isRiggedMatForClass)
            {
                draw.skinClass = skinClassOfTex(subDrawTex ? subDrawTex : primaryTex);
                if (isEyeByBone)
                {
                    draw.skinClass = firedodo_d3d12_skin_class::SkinClass::Eye;
                }
                else if (isTeethByBone && draw.skinClass != firedodo_d3d12_skin_class::SkinClass::Skin)
                {
                    draw.isKnownNonSkinOrgan = true;
                }
            }
            else if (draw.isAttachment)
            {
                if (isEyeByAttach ||
                    skinClassOfTex(subDrawTex ? subDrawTex : primaryTex) == firedodo_d3d12_skin_class::SkinClass::Eye)
                {
                    draw.skinClass = firedodo_d3d12_skin_class::SkinClass::Eye;
                }
            }
            const auto candidateHairClass = hairClassOfDraw(draw, subDrawTex ? subDrawTex : primaryTex);
            firedodo_d3d12_fur_shell_class::MaterialEligibilityInput furMat{};
            const bool drawIsPbrMat = ((draw.materialFlags & 32u) != 0u);
            const bool drawIsAlphaBlend = (draw.pipelineKind == 2u) || ((draw.materialFlags & 16u) != 0u);
            const bool drawIsFullbright =
                ((draw.materialFlags & kMatFlagUnlitFullbright) != 0u) ||
                (!drawIsPbrMat && draw.materialParams[2] > 0.5f);
            draw.isEyeCorneaOverlayCandidate =
                (draw.skinClass == firedodo_d3d12_skin_class::SkinClass::Eye) &&
                firedodo_d3d12_skin_class::isEyeCorneaOverlayMaterial(
                    drawIsAlphaBlend,
                    drawIsPbrMat,
                    drawIsFullbright,
                    draw.materialParams[0],
                    draw.materialParams[1],
                    1.0f - draw.materialParams[0],
                    draw.materialParams[1]);
            const auto furBakedIdx = bakedIndexOfTex(subDrawTex ? subDrawTex : primaryTex);
            const bool drawIsBomSkinBake =
                (draw.skinClass == firedodo_d3d12_skin_class::SkinClass::Skin) ||
                (furBakedIdx != LLAvatarAppearanceDefines::BAKED_NUM_INDICES &&
                 firedodo_d3d12_skin_class::classOfTexture(static_cast<int>(furBakedIdx)) ==
                     firedodo_d3d12_skin_class::SkinClass::Skin);
            furMat.isAlphaSurface = (draw.pipelineKind == 2u) || (draw.pipelineKind == 1u);
            furMat.isGltfPbr = drawIsPbrMat;
            furMat.skinClass = draw.skinClass;
            furMat.isBomSkinBake = drawIsBomSkinBake;
            furMat.isWater = draw.isWater;
            furMat.isTerrain = draw.isTerrain;
            furMat.isParticle = activeHarvestIsParticle || draw.isParticle;
            furMat.isHud = false;
            furMat.isMirror = ((draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u);
            furMat.isFullbright = drawIsFullbright;
            furMat.pbrRoughness = draw.materialParams[0];
            furMat.pbrMetallic = draw.materialParams[1];
            furMat.legacyGloss = 1.0f - draw.materialParams[0];
            furMat.legacyEnvIntensity = draw.materialParams[1];

            firedodo_d3d12_fur_shell_class::FurShellFaceResult geomFur{};
            if (!isFoliageDrawPool &&
                firedodo_d3d12_fur_shell_class::isMaterialEligibleForFurShell(furMat))
            {
                geomFur = evaluateDrawInfoGeomFurShell();
            }
            firedodo_d3d12_fur_shell_class::resolveSurfaceFurAndHair(
                geomFur,
                furMat,
                candidateHairClass,
                draw.isFurShell,
                draw.furShellTier,
                draw.hairClass);
            recordAndMaybeFlushRiggedFurDiag(
                frameNum,
                isSelfRiggedSurface,
                isAnyRiggedSurface,
                isFoliageDrawPool,
                draw.isFurShell,
                vCount,
                draw.indexCount,
                furMat,
                geomFur);
            if (draw.isFurShell && drawInfoGeomFurCollapse && drawInfoGeomFurCollapse->isValid &&
                (draw.dxrSliceVertexCount == 0u || draw.dxrSliceVertexCount == drawInfoGeomFurCollapse->sourceVertexCount))
            {
                draw.furShellCollapse = drawInfoGeomFurCollapse;
                draw.furShellMultiTexSubDraw = (subDrawTex != nullptr);
            }
            else
            {
                draw.furShellCollapse.reset();
                draw.furShellMultiTexSubDraw = false;
            }
            draw.blendMode = (draw.pipelineKind == 2u) ? drawBlendMode : 0u;
            draw.texMatrix2x3 = drawGpuTexMat2x3;
            draw.hasTexMatrix2x3 = drawHasNonIdentityGpuTexMat;
            if (drawHasNonIdentityGpuTexMat)
            {
                draw.materialFlags |= kMatFlagHasTexMatrix2x3;
            }
            if (activeHarvestIsParticle)
            {
                draw.isParticle = true;
                draw.useStaticArena = false;
                draw.materialFlags |= kMatFlagParticleDraw;
                draw.particleGroupId = activeHarvestParticleGroupId;
                draw.spatialGroupKey = activeHarvestParticleSpatialGroupKey;
                sFas18Telemetry.particleDrawsEmittedLastFrame.fetch_add(1u, std::memory_order_relaxed);
                ++sFrameParticleDynDrawsCount;
                sFrameParticleDynBytesCount +=
                    static_cast<U64>(vCount) * sizeof(D3D12NativeSceneVertex) +
                    static_cast<U64>(draw.indexCount) * sizeof(U32);
            }
            if (debugAlphaForDraw && !draw.isWater && !draw.isTerrain)
            {
                const bool isRiggedDebugDraw = isRiggedDraw || hasRiggedSkin || ((draw.materialFlags & 128u) != 0u);
                if (!isRiggedDebugDraw || LLDrawPoolAlpha::sShowDebugAlphaRigged)
                {
                    LLViewerTexture* effTex = subDrawTex ? subDrawTex : primaryTex;
                    const bool isDebugRedInvisible =
                        activeHarvestDebugInvisibleRed ||
                        (!authoredPbrMask && !blendIgnoresSrcAlpha && activeSliceEffectiveAlpha < 0.02f) ||
                        (info->mGLTFMaterial.isNull() &&
                         (draw.pipelineKind != 0u || canAutoPromoteTexMask) &&
                         isBuiltInInvisibleTexture(effTex)) ||
                        (info->mGLTFMaterial.isNull() &&
                         !blendIgnoresSrcAlpha &&
                         (draw.pipelineKind != 0u || canAutoPromoteTexMask) &&
                         firedodoIsWorldTexSrvSlot(draw.textureSlot) &&
                         texSlotIsFullyTransparent(draw.textureSlot));
                    const bool isDebugAlphaBlend =
                        draw.pipelineKind == 2u ||
                        poolType == LLDrawPool::POOL_ALPHA ||
                        (info->mMaterial.notNull() &&
                         info->mMaterial->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND) ||
                        (info->mGLTFMaterial.notNull() &&
                         info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND);
                    const bool isDebugAlphaMask =
                        !isDebugAlphaBlend &&
                        (draw.pipelineKind == 1u ||
                         authoredPbrMask ||
                         (info->mMaterial.notNull() &&
                          info->mMaterial->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_MASK));
                    if (isDebugRedInvisible)
                    {
                        // Match Firestorm renderDebugAlpha: red for non-rigged invisible, green for rigged invisible.
                        draw.pipelineKind = 2u;
                        draw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                        draw.materialFlags |= (kMatFlagWorldHighlight | kSceneMatFlagUnlitFullbright);
                        draw.debugAlphaMode = 3u;
                        draw.baseColor = isRiggedDebugDraw
                            ? std::array<float, 4>{0.02f, 1.0f, 0.02f, 0.42f}
                            : std::array<float, 4>{1.0f, 0.02f, 0.02f, 0.42f};
                        draw.texCoordScaleBias[2] = 0.0f;
                        draw.texCoordScaleBias[3] = 1.0f;
                    }
                    else if (isDebugAlphaBlend)
                    {
                        // Match Firestorm renderAlphaHighlight: red for static alpha-blend, orange for rigged alpha-blend.
                        draw.pipelineKind = 2u;
                        draw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                        draw.materialFlags |= (kMatFlagWorldHighlight | kSceneMatFlagUnlitFullbright);
                        draw.debugAlphaMode = 3u;
                        draw.baseColor = isRiggedDebugDraw
                            ? std::array<float, 4>{1.0f, 0.50f, 0.02f, 0.42f}
                            : std::array<float, 4>{1.0f, 0.02f, 0.02f, 0.42f};
                        draw.texCoordScaleBias[2] = 0.0f;
                        draw.texCoordScaleBias[3] = 1.0f;
                    }
                    else if (isDebugAlphaMask)
                    {
                        // Match Firestorm renderDebugAlpha: material/PBR alpha-mask -> blue (cyan if rigged),
                        // plain alpha-mask -> red (green if rigged).
                        const bool isMaterialOrPbrMask =
                            info->mMaterial.notNull() || info->mGLTFMaterial.notNull();
                        draw.pipelineKind = 2u;
                        draw.blendMode = kFiredodoBlendAlphaInvSrcAlpha;
                        draw.materialFlags |= (kMatFlagWorldHighlight | kSceneMatFlagUnlitFullbright);
                        draw.debugAlphaMode = 3u;
                        if (isMaterialOrPbrMask)
                        {
                            draw.baseColor = isRiggedDebugDraw
                                ? std::array<float, 4>{0.02f, 1.0f, 1.0f, 0.42f}
                                : std::array<float, 4>{0.02f, 0.15f, 1.0f, 0.42f};
                        }
                        else
                        {
                            draw.baseColor = isRiggedDebugDraw
                                ? std::array<float, 4>{0.02f, 1.0f, 0.02f, 0.42f}
                                : std::array<float, 4>{1.0f, 0.02f, 0.02f, 0.42f};
                        }
                        draw.texCoordScaleBias[2] = 0.0f;
                        draw.texCoordScaleBias[3] = 1.0f;
                    }
                }
            }
            if (pbrRoleUvPair && draw.pipelineKind <= 2u && (draw.materialFlags & (32u | 1u | 8u)) != 0u)
            {
                if (pbrRoleUvIndex == 0u && mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                {
                    mergedPbrRoleUvPairs.push_back(*pbrRoleUvPair);
                    pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                }
                draw.pbrRoleUvIndex = pbrRoleUvIndex;
            }
            const std::uint64_t velKey = (drawVelocitySliceBaseId != 0u)
                ? makeDrawVelocityKey(drawVelocitySliceBaseId, 0u, velocitySubIdx)
                : 0u;
            if (activeSliceHasExactWorldTrans)
            {
                sPendingExactWorldTrans = activeSliceExactWorldTrans;
                sPendingExactWorldTransValid = true;
            }
            sPendingMultiLodSliceKey = lastAppendedStaticSliceKey;
            pushMergedDraw(draw, velKey, isFoliageDrawPool);
            if (draw.useStaticArena)
            {
                ++staticArenaDrawsEmittedThisFrame;
            }
            if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
            {
                ++riggedArenaDrawsEmittedThisFrame;
                if (resolvedAvatar)
                {
                    sAvatarLastLiveRiggedFrame.set(resolvedAvatar, frameNum);
                }
            }
        };


        auto computeUvXformHash = [&]() noexcept -> std::uint64_t {
            std::uint64_t h = 0u;
            if (hasGltfBaseColorTransform)
            {
                h = 14695981039346656037ULL;
                h = (h ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(gltfBaseScaleU * 4096.0f))) * 1099511628211ULL;
                h = (h ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(gltfBaseScaleV * 4096.0f))) * 1099511628211ULL;
                h = (h ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(gltfBaseRot * 4096.0f))) * 1099511628211ULL;
                h = (h ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(gltfBaseOffsetU * 4096.0f))) * 1099511628211ULL;
                h = (h ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(gltfBaseOffsetV * 4096.0f))) * 1099511628211ULL;
            }
            return h;
        };

        if (!isRiggedDraw && !hasRiggedSkin && !activeHarvestIsParticle)
        {
            const std::uint64_t uvXformHash = computeUvXformHash();

            const bool modelOriginPolicy = pbrOpaqueModelOrigin &&
                rawModelMat &&
                info->mGLTFMaterial.notNull() &&
                std::all_of(rawModelMat, rawModelMat + 16, [](float value) { return std::isfinite(value); });
            const U32 sliceVariantSalt =
                (info->mGLTFMaterial.notNull() ? 1u : 0u) |
                (vertexColorAlphaIsTransparency ? 2u : 0u) |
                (modelOriginPolicy ? 4u : 0u) |
                (hasHiddenVerts ? 16u : 0u) |
                (forceCleanUnlitNormals ? 32u : 0u) |
                (isFailedFetchedGltf ? 64u : 0u);
            const std::uint64_t sliceCacheKey = computeStaticVboSliceKey(
                vb,
                vboSerial,
                vboEpoch,
                info->mStart,
                vCount,
                iOffset,
                iCount,
                hasMapTexIndex ? numTexList : 0u,
                0u,
                sliceVariantSalt);

            auto itCache = staticVboSliceCache.find(sliceCacheKey);
            const void* curMappedIdxPtr = vb->getMappedIndices();
            const bool vboIdentityMatches =
                (itCache != staticVboSliceCache.end()) &&
                (vboSerial != 0u) &&
                (itCache->second.vboSerial == vboSerial) &&
                (itCache->second.vboEpoch == vboEpoch);
            const bool uvHashMatches =
                (itCache != staticVboSliceCache.end()) &&
                (itCache->second.cachedUvXformHash == uvXformHash) &&
                (!pbrRoleUvPair || itCache->second.cachedPbrRoleUvBasis == pbrRoleUvBasis);
            const bool canSkipContentHash =
                !hasHiddenVerts &&
                vboIdentityMatches &&
                uvHashMatches &&
                ((vbColdEvicted && itCache->second.arenaGeneration == sStaticArenaGeneration) ||
                 (baseBytePtr != nullptr &&
                  curMappedIdxPtr != nullptr &&
                  itCache->second.mappedVertsPtr == baseBytePtr &&
                  itCache->second.mappedIdxPtr == curMappedIdxPtr)) &&
                (itCache->second.vStart == vStart) &&
                (itCache->second.vCount == vCount) &&
                (itCache->second.iOffset == iOffset) &&
                (itCache->second.iCount == iCount) &&
                (itCache->second.arenaGeneration == sStaticArenaGeneration || itCache->second.localVerts.size() == vCount);

            if (!canSkipContentHash && (!posBase || (!idxPtr16 && !idxPtr32)))
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("static-vb-unmapped");
                }
                if (vbColdEvicted)
                {
                    (void)firedodoRequestRebuildForColdEvictedVbo(vb);
                }
                else
                {
                    firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_MISS_REBUILD);
                }
                return;
            }

            std::uint64_t contentHash = canSkipContentHash ? itCache->second.contentHash : 14695981039346656037ULL;
            if (!canSkipContentHash)
            {
                if (vboSerial != 0u && hasHiddenVerts)
                {
                    const S32* head = hiddenVbIntervalHeads.findPtr(vb);
                    contentHash = clippedStaticSliceHash(vboSerial, vboEpoch, vStart, vEnd, iOffset, iCount,
                                                         hiddenVbIntervalNodes, head ? *head : -1);
                }
                else
                {
                    auto hashSampleVert = [&](std::uint64_t h, U32 relV) -> std::uint64_t {
                        const U32 svIdx = vStart + std::min<U32>(relV, vCount - 1u);
                        const U32* pBits = reinterpret_cast<const U32*>(posBase[svIdx].getF32ptr());
                        h = (h ^ static_cast<std::uint64_t>(pBits[0])) * 1099511628211ULL;
                        h = (h ^ static_cast<std::uint64_t>(pBits[1])) * 1099511628211ULL;
                        h = (h ^ static_cast<std::uint64_t>(pBits[2])) * 1099511628211ULL;
                        if (hasMapTexIndex)
                        {
                            h = (h ^ static_cast<std::uint64_t>(pBits[3])) * 1099511628211ULL;
                        }
                        return h;
                    };
                    contentHash = hashSampleVert(contentHash, 0u);
                    contentHash = hashSampleVert(contentHash, vCount / 4u);
                    contentHash = hashSampleVert(contentHash, vCount / 2u);
                    contentHash = hashSampleVert(contentHash, (vCount * 3u) / 4u);
                    contentHash = hashSampleVert(contentHash, vCount - 1u);
                    const U32 sampleIdx0 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset]) : idxPtr32[iOffset];
                    const U32 sampleIdxMid = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + (iCount / 2u)]) : idxPtr32[iOffset + (iCount / 2u)];
                    const U32 sampleIdxEnd = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + iCount - 1u]) : idxPtr32[iOffset + iCount - 1u];
                    contentHash = (contentHash ^ static_cast<std::uint64_t>(sampleIdx0)) * 1099511628211ULL;
                    contentHash = (contentHash ^ static_cast<std::uint64_t>(sampleIdxMid)) * 1099511628211ULL;
                    contentHash = (contentHash ^ static_cast<std::uint64_t>(sampleIdxEnd)) * 1099511628211ULL;
                    contentHash = (contentHash ^ static_cast<std::uint64_t>((colBase != nullptr ? 1u : 0u) | (uvBase != nullptr ? 2u : 0u) | (hasMapTexIndex ? 4u : 0u) | (vertexColorAlphaIsTransparency ? 8u : 0u) | (hasHiddenVerts ? 16u : 0u))) * 1099511628211ULL;
                    if (hasHiddenVerts)
                    {
                        const S32* headPtr = hiddenVbIntervalHeads.findPtr(vb);
                        for (S32 hIdx = headPtr ? *headPtr : -1; hIdx >= 0; hIdx = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)].nextIdx)
                        {
                            const auto& hiv = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)];
                            if (vStart <= hiv.vEnd && vEnd >= hiv.vStart)
                            {
                                contentHash = (contentHash ^ static_cast<std::uint64_t>(hiv.vStart)) * 1099511628211ULL;
                                contentHash = (contentHash ^ static_cast<std::uint64_t>(hiv.vEnd)) * 1099511628211ULL;
                            }
                        }
                    }
                    if (colBase)
                    {
                        const U32 cFirst = *reinterpret_cast<const U32*>(colBase + static_cast<std::size_t>(vStart) * 4u);
                        const U32 cLast = *reinterpret_cast<const U32*>(colBase + static_cast<std::size_t>(vEnd) * 4u);
                        contentHash = (contentHash ^ static_cast<std::uint64_t>(cFirst)) * 1099511628211ULL;
                        contentHash = (contentHash ^ static_cast<std::uint64_t>(cLast)) * 1099511628211ULL;
                    }
                }
            }

            if (itCache == staticVboSliceCache.end() ||
                (vboSerial != 0u && !vboIdentityMatches) ||
                !uvHashMatches ||
                itCache->second.contentHash != contentHash ||
                (itCache->second.arenaGeneration != sStaticArenaGeneration && itCache->second.localVerts.size() != vCount))
            {
                if (!posBase || (!idxPtr16 && !idxPtr32))
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("static-vb-unmapped");
                    }
                    if (vbColdEvicted)
                    {
                        (void)firedodoRequestRebuildForColdEvictedVbo(vb);
                    }
                    else
                    {
                        firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_MISS_REBUILD);
                    }
                    return;
                }
                const Step2aCpuScope sliceBuild(activeStep2aProfile ? &activeStep2aProfile->staticSliceBuildMs : nullptr);
                const char* sliceRebuildReason =
                    (itCache == staticVboSliceCache.end()) ? "new"
                    : ((vboSerial != 0u && !vboIdentityMatches) ? "vboId"
                       : (!uvHashMatches ? "uv"
                          : ((itCache->second.contentHash != contentHash) ? "hash" : "gen")));
                meshClock.next(&sStep2aMeshStages.sliceBookkeepingMs);
                U32 nextUvChangeCount = (itCache != staticVboSliceCache.end())
                    ? itCache->second.uvXformChangeCount
                    : 0u;
                U32 nextLastUvChangeFrame = (itCache != staticVboSliceCache.end())
                    ? itCache->second.lastUvChangeFrame
                    : 0u;
                uint32_t nextVboMutationCount = (itCache != staticVboSliceCache.end())
                    ? itCache->second.vboMutationCount
                    : 0u;
                U32 nextLastMutatedFrame = (itCache != staticVboSliceCache.end())
                    ? itCache->second.lastMutatedFrame
                    : 0u;
                if (itCache != staticVboSliceCache.end())
                {
                    if (!uvHashMatches)
                    {
                        nextUvChangeCount = std::min<U32>(nextUvChangeCount + 1u, 1024u);
                        nextLastUvChangeFrame = frameNum;
                    }
                    if (itCache->second.contentHash != contentHash &&
                        (itCache->second.arenaGeneration == sStaticArenaGeneration ||
                         itCache->second.localVerts.size() == vCount))
                    {
                        nextVboMutationCount = std::min<uint32_t>(nextVboMutationCount + 1u, 1024u);
                        nextLastMutatedFrame = frameNum;
                    }
                }
                if (vboSerial != 0u)
                {
                    const std::uint64_t lineageKey = computeStaticVboSliceKey(
                        vb,
                        vboSerial,
                        0u,
                        info->mStart,
                        vCount,
                        iOffset,
                        iCount,
                        hasMapTexIndex ? numTexList : 0u,
                        0u,
                        sliceVariantSalt);
                    auto itLin = sStaticSliceLineage.find(lineageKey);
                    if (itLin != sStaticSliceLineage.end())
                    {
                        if (itLin->second.lastEpoch != vboEpoch && itLin->second.lastSliceKey != sliceCacheKey)
                        {
                            nextVboMutationCount = std::min<uint32_t>(itLin->second.mutationCount + 1u, 1024u);
                            nextLastMutatedFrame = frameNum;
                            if (itLin->second.lastUvHash != uvXformHash)
                            {
                                nextUvChangeCount = std::min<U32>(itLin->second.uvChangeCount + 1u, 1024u);
                                nextLastUvChangeFrame = frameNum;
                            }
                            else
                            {
                                nextUvChangeCount = std::max(nextUvChangeCount, itLin->second.uvChangeCount);
                                nextLastUvChangeFrame = std::max(nextLastUvChangeFrame, itLin->second.lastUvChangeFrame);
                            }
                            auto itOldEpoch = staticVboSliceCache.find(itLin->second.lastSliceKey);
                            if (itOldEpoch != staticVboSliceCache.end())
                            {
                                const std::uint64_t deadSliceVboSerial = itOldEpoch->second.vboSerial;
                                noteStaticArenaSliceDead(itOldEpoch->second);
                                sSliceKeyToMultiLodMap.erase(itOldEpoch->first);
                                retainSliceBuffersIfQueuedThisFrame(itOldEpoch->second);
                                releaseStaticSliceHeapBytes(itOldEpoch->second);
                                staticVboSliceCache.erase(itOldEpoch);
                                if (deadSliceVboSerial != 0u && !sRetainedSpatialGroupCache.empty())
                                {
                                    std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                                    auto itRetV = sVboSerialToRetainedSgs.find(deadSliceVboSerial);
                                    if (itRetV != sVboSerialToRetainedSgs.end())
                                    {
                                        for (const LLSpatialGroup* invSg : itRetV->second)
                                        {
                                            sRetainedGroupRejectCooldown.erase(invSg);
                                            sRetainedGroupTexMatCache.erase(invSg);
                                            sRetainedSpatialGroupCache.erase(invSg);
                                        }
                                    }
                                }
                                itCache = staticVboSliceCache.find(sliceCacheKey);
                            }
                        }
                        else
                        {
                            nextVboMutationCount = std::max(nextVboMutationCount, itLin->second.mutationCount);
                            nextLastMutatedFrame = std::max(nextLastMutatedFrame, itLin->second.lastMutatedFrame);
                            if (itCache == staticVboSliceCache.end() && itLin->second.lastUvHash != uvXformHash)
                            {
                                nextUvChangeCount = std::min<U32>(itLin->second.uvChangeCount + 1u, 1024u);
                                nextLastUvChangeFrame = frameNum;
                            }
                            else
                            {
                                nextUvChangeCount = std::max(nextUvChangeCount, itLin->second.uvChangeCount);
                                nextLastUvChangeFrame = std::max(nextLastUvChangeFrame, itLin->second.lastUvChangeFrame);
                            }
                        }
                        itLin->second.lastEpoch = vboEpoch;
                        itLin->second.mutationCount = nextVboMutationCount;
                        itLin->second.lastMutatedFrame = nextLastMutatedFrame;
                        itLin->second.uvChangeCount = nextUvChangeCount;
                        itLin->second.lastUvChangeFrame = nextLastUvChangeFrame;
                        itLin->second.lastUvHash = uvXformHash;
                        itLin->second.lastSliceKey = sliceCacheKey;
                    }
                    else
                    {
                        sStaticSliceLineage.emplace(
                            lineageKey,
                            StaticSliceLineage{
                                vboEpoch,
                                nextVboMutationCount,
                                nextLastMutatedFrame,
                                nextUvChangeCount,
                                nextLastUvChangeFrame,
                                uvXformHash,
                                sliceCacheKey});
                    }
                }
                StaticVboSlice newSlice{};
                newSlice.vboSerial = vboSerial;
                newSlice.vboEpoch = vboEpoch;
                newSlice.vboMutationCount = nextVboMutationCount;
                newSlice.lastMutatedFrame = nextLastMutatedFrame;
                newSlice.lastUvChangeFrame = nextLastUvChangeFrame;
                // Check compact model coordinates only when rebuilding an eligible slice.
                // Region-scale source coordinates still benefit from first-vertex rebasing.
                newSlice.usesModelOrigin = modelOriginPolicy && std::all_of(posBase + vStart, posBase + vEnd + 1,
                    [](const LLVector4a& position) {
                        constexpr float kMaxModelCoordinate = 4100.0f;
                        const float* p = position.getF32ptr();
                        return std::isfinite(p[0]) && std::abs(p[0]) <= kMaxModelCoordinate &&
                               std::isfinite(p[1]) && std::abs(p[1]) <= kMaxModelCoordinate &&
                               std::isfinite(p[2]) && std::abs(p[2]) <= kMaxModelCoordinate;
                    });
                newSlice.mappedVertsPtr = baseBytePtr;
                newSlice.mappedIdxPtr = curMappedIdxPtr;
                newSlice.contentHash = contentHash;
                newSlice.cachedUvXformHash = uvXformHash;
                newSlice.cachedPbrRoleUvBasis = pbrRoleUvBasis;
                newSlice.uvXformChangeCount = nextUvChangeCount;
                newSlice.vStart = vStart;
                newSlice.vEnd = vEnd;
                newSlice.vCount = vCount;
                newSlice.iOffset = iOffset;
                newSlice.iCount = iCount;
                newSlice.hasColor = (colBase != nullptr);
                newSlice.lastUsedFrame = frameNum;
                newSlice.ownerAvatarLocalId = ownerAvatarLocalId;

                const F32* p0 = posBase[vStart].getF32ptr();
                const float px0 = std::isfinite(p0[0]) ? p0[0] : 0.0f;
                const float py0 = std::isfinite(p0[1]) ? p0[1] : 0.0f;
                const float pz0 = std::isfinite(p0[2]) ? p0[2] : 0.0f;
                if (!newSlice.usesModelOrigin)
                {
                    newSlice.refOrigin = {px0, py0, pz0};
                }
                std::array<float, 3> lMin = {px0, py0, pz0};
                std::array<float, 3> lMax = {px0, py0, pz0};

                std::uint8_t sliceMaxAlpha = 0u;
                bool fusedHasUniformColor = true;
                std::array<std::uint8_t, 4> fusedUniformColor = {255u, 255u, 255u, 255u};
                if (hasGltfBaseColorTransform)
                {
                    ensureGltfBaseTrig();
                }
                meshClock.next(&sStep2aMeshStages.vertexPackMs);
                if (meshClock.elapsed)
                {
                    sStep2aMeshStages.inputVertices += vCount;
                    sStep2aMeshStages.inputIndices += iCount;
                }
                newSlice.localVerts.reserve(vCount);
                for (U32 vi = 0u; vi < vCount; ++vi)
                {
                    const U32 srcV = vStart + vi;
                    const F32* p = posBase[srcV].getF32ptr();
                    const F32* n = normBase ? normBase[srcV].getF32ptr() : nullptr;
                    const float px = std::isfinite(p[0]) ? p[0] : px0;
                    const float py = std::isfinite(p[1]) ? p[1] : py0;
                    const float pz = std::isfinite(p[2]) ? p[2] : pz0;
                    lMin[0] = std::min(lMin[0], px);
                    lMin[1] = std::min(lMin[1], py);
                    lMin[2] = std::min(lMin[2], pz);
                    lMax[0] = std::max(lMax[0], px);
                    lMax[1] = std::max(lMax[1], py);
                    lMax[2] = std::max(lMax[2], pz);

                    D3D12NativeSceneVertex sv{};
                    sv.position[0] = newSlice.usesModelOrigin ? px : px - px0;
                    sv.position[1] = newSlice.usesModelOrigin ? py : py - py0;
                    sv.position[2] = newSlice.usesModelOrigin ? pz : pz - pz0;
                    if (forceCleanUnlitNormals)
                    {
                        sv.normal[0] = 0.0f;
                        sv.normal[1] = 0.0f;
                        sv.normal[2] = 1.0f;
                    }
                    else
                    {
                        sv.normal[0] = (n && std::isfinite(n[0])) ? n[0] : 0.0f;
                        sv.normal[1] = (n && std::isfinite(n[1])) ? n[1] : 0.0f;
                        sv.normal[2] = (n && std::isfinite(n[2])) ? n[2] : 1.0f;
                    }
                    if (uvBase)
                    {
                        float u = std::isfinite(uvBase[srcV].mV[0]) ? uvBase[srcV].mV[0] : 0.0f;
                        float v = std::isfinite(uvBase[srcV].mV[1]) ? uvBase[srcV].mV[1] : 0.0f;
                        if (hasGltfBaseColorTransform)
                        {
                            const float su = u * gltfBaseScaleU;
                            const float sv_coord = (1.0f - v) * gltfBaseScaleV;
                            const float ru = su * gltfBaseCosR + sv_coord * gltfBaseSinR + gltfBaseOffsetU;
                            const float rv = -su * gltfBaseSinR + sv_coord * gltfBaseCosR + gltfBaseOffsetV;
                            u = ru;
                            v = 1.0f - rv;
                        }
                        sv.uv[0] = u;
                        sv.uv[1] = v;
                    }
                    else
                    {
                        sv.uv[0] = px * 0.25f;
                        sv.uv[1] = py * 0.25f;
                    }
                    if (colBase)
                    {
                        const U8* c4 = colBase + static_cast<std::size_t>(srcV) * 4u;
                        sv.color[0] = c4[0];
                        sv.color[1] = c4[1];
                        sv.color[2] = c4[2];
                        sv.color[3] = vertexColorAlphaIsTransparency ? c4[3] : 255u;
                        if (!vertexColorAlphaIsTransparency && sv.color[3] == 0u)
                        {
                            sv.color[3] = 255u;
                        }
                        if (vi == 0u)
                        {
                            fusedUniformColor = {sv.color[0], sv.color[1], sv.color[2], sv.color[3]};
                        }
                        else if (fusedHasUniformColor &&
                                 (sv.color[0] != fusedUniformColor[0] ||
                                  sv.color[1] != fusedUniformColor[1] ||
                                  sv.color[2] != fusedUniformColor[2] ||
                                  sv.color[3] != fusedUniformColor[3]))
                        {
                            fusedHasUniformColor = false;
                        }
                    }
                    else
                    {
                        sv.color[0] = 255u;
                        sv.color[1] = 255u;
                        sv.color[2] = 255u;
                        sv.color[3] = 255u;
                    }
                    sliceMaxAlpha = std::max(sliceMaxAlpha, sv.color[3]);
                    newSlice.localVerts.push_back(sv);
                }
                newSlice.localMinE = lMin;
                newSlice.localMaxE = lMax;
                newSlice.localCenterOffset = {
                    0.5f * (lMin[0] + lMax[0]) - newSlice.refOrigin[0],
                    0.5f * (lMin[1] + lMax[1]) - newSlice.refOrigin[1],
                    0.5f * (lMin[2] + lMax[2]) - newSlice.refOrigin[2]};
                newSlice.maxVertAlpha = sliceMaxAlpha;
                if (!newSlice.hasColor || newSlice.localVerts.empty())
                {
                    newSlice.hasUniformVertColor = true;
                    newSlice.uniformVertColor = {255u, 255u, 255u, 255u};
                }
                else
                {
                    newSlice.hasUniformVertColor = fusedHasUniformColor;
                    newSlice.uniformVertColor = fusedUniformColor;
                }

                meshClock.next(&sStep2aMeshStages.indexPackMs);
                newSlice.localIndices.reserve(iCount);
                // Clip once per vertex range. Testing every triangle against the
                // linked list made shared probe VBOs scale with indices * ranges.
                static thread_local std::vector<U8> hiddenVertices;
                if (hasHiddenVerts)
                {
                    hiddenVertices.assign(vCount, 0u);
                    const S32* head = hiddenVbIntervalHeads.findPtr(vb);
                    for (S32 idx = head ? *head : -1; idx >= 0; idx = hiddenVbIntervalNodes[idx].nextIdx)
                    {
                        const auto& range = hiddenVbIntervalNodes[idx];
                        const U32 first = std::max(vStart, range.vStart);
                        const U32 last = std::min(vEnd, range.vEnd);
                        if (first <= last)
                        {
                            std::fill_n(hiddenVertices.begin() + (first - vStart), last - first + 1u, U8{1});
                        }
                    }
                }
                if (hasMapTexIndex)
                {
                    for (U32 ti = 0u; ti < numTexList; ++ti)
                    {
                        sPerTexIndicesScratch[ti].clear();
                    }
                }
                for (U32 ii = 0u; ii + 2u < iCount; ii += 3u)
                {
                    const U32 raw0 = idxPtr16 ? idxPtr16[iOffset + ii] : idxPtr32[iOffset + ii];
                    const U32 raw1 = idxPtr16 ? idxPtr16[iOffset + ii + 1u] : idxPtr32[iOffset + ii + 1u];
                    const U32 raw2 = idxPtr16 ? idxPtr16[iOffset + ii + 2u] : idxPtr32[iOffset + ii + 2u];
                    if (raw0 < vStart || raw0 > vEnd || raw1 < vStart || raw1 > vEnd ||
                        raw2 < vStart || raw2 > vEnd) continue;
                    const U32 i0 = raw0 - vStart;
                    const U32 i1 = raw1 - vStart;
                    const U32 i2 = raw2 - vStart;
                    if (hasHiddenVerts && (hiddenVertices[i0] || hiddenVertices[i1] || hiddenVertices[i2])) continue;
                    auto* dest = &newSlice.localIndices;
                    if (hasMapTexIndex)
                    {
                        const U32 rawTexIdx = reinterpret_cast<const U32*>(posBase[raw0].getF32ptr())[3];
                        dest = &sPerTexIndicesScratch[std::min(rawTexIdx, numTexList - 1u)];
                    }
                    dest->push_back(i0);
                    dest->push_back(i1);
                    dest->push_back(i2);
                }
                auto appendGlowAwareSubBatch = [&](U32 texIdx, const std::vector<U32>& srcIndices) {
                    if (srcIndices.size() < 3u) return;
                    const bool trackSbGlow = (emissiveBase != nullptr && vStart < numVertsTotal);
                    auto buildSubBatch = [&](const std::vector<U32>& inds, std::uint8_t fixedGlowMax) {
                        if (inds.size() < 3u) return;
                        D3D12CachedStaticSubBatch sb{};
                        sb.textureListIndex = texIdx;
                        sb.firstIndexInSlice = static_cast<U32>(newSlice.localIndices.size());
                        sb.indexCount = static_cast<U32>(inds.size());
                        std::array<float, 3> sbMin = {1e30f, 1e30f, 1e30f};
                        std::array<float, 3> sbMax = {-1e30f, -1e30f, -1e30f};
                        for (U32 bi : inds)
                        {
                            if (bi < newSlice.localVerts.size())
                            {
                                const auto& lv = newSlice.localVerts[bi].position;
                                const float wx = lv[0] + newSlice.refOrigin[0];
                                const float wy = lv[1] + newSlice.refOrigin[1];
                                const float wz = lv[2] + newSlice.refOrigin[2];
                                sbMin[0] = std::min(sbMin[0], wx);
                                sbMin[1] = std::min(sbMin[1], wy);
                                sbMin[2] = std::min(sbMin[2], wz);
                                sbMax[0] = std::max(sbMax[0], wx);
                                sbMax[1] = std::max(sbMax[1], wy);
                                sbMax[2] = std::max(sbMax[2], wz);
                            }
                        }
                        sb.maxGlow255 = fixedGlowMax;
                        sb.hasVertexGlowData = trackSbGlow;
                        sb.subMinE = sbMin;
                        sb.subMaxE = sbMax;
                        sb.localCenterOffset = {
                            0.5f * (sbMin[0] + sbMax[0]) - newSlice.refOrigin[0],
                            0.5f * (sbMin[1] + sbMax[1]) - newSlice.refOrigin[1],
                            0.5f * (sbMin[2] + sbMax[2]) - newSlice.refOrigin[2]};
                        newSlice.localIndices.insert(newSlice.localIndices.end(), inds.begin(), inds.end());
                        newSlice.subBatches.push_back(sb);
                    };
                    std::uint8_t sbMaxGlow = 0u;
                    bool anyZeroTri = false;
                    bool anyGlowTri = false;
                    if (trackSbGlow)
                    {
                        for (std::size_t tiIdx = 0u; tiIdx + 2u < srcIndices.size(); tiIdx += 3u)
                        {
                            const U32 b0 = srcIndices[tiIdx];
                            const U32 b1 = srcIndices[tiIdx + 1u];
                            const U32 b2 = srcIndices[tiIdx + 2u];
                            const U8 g0 = ((vStart + b0) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b0) * 4u + 3u] : 0u;
                            const U8 g1 = ((vStart + b1) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b1) * 4u + 3u] : 0u;
                            const U8 g2 = ((vStart + b2) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b2) * 4u + 3u] : 0u;
                            const U8 triG = std::max(g0, std::max(g1, g2));
                            if (triG > 0u)
                            {
                                anyGlowTri = true;
                                if (triG > sbMaxGlow) sbMaxGlow = triG;
                            }
                            else
                            {
                                anyZeroTri = true;
                            }
                        }
                    }
                    // Wildfire R159c: When a single texture bucket (e.g. blank white or a reindeer atlas)
                    // batches both non-glowing surfaces and tiny glowing bulbs together, split them into
                    // separate non-glowing and glowing sub-batches so bulbs glow cleanly without lighting walls.
                    if (trackSbGlow && anyZeroTri && anyGlowTri && info->mGLTFMaterial.isNull())
                    {
                        static thread_local std::vector<U32> sNonGlowTrisScratch;
                        static thread_local std::vector<U32> sGlowTrisScratch;
                        sNonGlowTrisScratch.clear();
                        sGlowTrisScratch.clear();
                        for (std::size_t tiIdx = 0u; tiIdx + 2u < srcIndices.size(); tiIdx += 3u)
                        {
                            const U32 b0 = srcIndices[tiIdx];
                            const U32 b1 = srcIndices[tiIdx + 1u];
                            const U32 b2 = srcIndices[tiIdx + 2u];
                            const U8 g0 = ((vStart + b0) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b0) * 4u + 3u] : 0u;
                            const U8 g1 = ((vStart + b1) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b1) * 4u + 3u] : 0u;
                            const U8 g2 = ((vStart + b2) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b2) * 4u + 3u] : 0u;
                            auto& dstVec = (std::max(g0, std::max(g1, g2)) > 0u) ? sGlowTrisScratch : sNonGlowTrisScratch;
                            dstVec.push_back(b0);
                            dstVec.push_back(b1);
                            dstVec.push_back(b2);
                        }
                        buildSubBatch(sNonGlowTrisScratch, 0u);
                        buildSubBatch(sGlowTrisScratch, sbMaxGlow);
                        return;
                    }
                    buildSubBatch(srcIndices, sbMaxGlow);
                };
                if (hasMapTexIndex)
                {
                    for (U32 ti = 0u; ti < numTexList; ++ti)
                    {
                        appendGlowAwareSubBatch(ti, sPerTexIndicesScratch[ti]);
                    }
                }
                else if (emissiveBase != nullptr && vStart < numVertsTotal && info->mGLTFMaterial.isNull() && newSlice.localIndices.size() >= 6u)
                {
                    bool anyZeroTri = false;
                    bool anyGlowTri = false;
                    for (std::size_t tiIdx = 0u; tiIdx + 2u < newSlice.localIndices.size(); tiIdx += 3u)
                    {
                        const U32 b0 = newSlice.localIndices[tiIdx];
                        const U32 b1 = newSlice.localIndices[tiIdx + 1u];
                        const U32 b2 = newSlice.localIndices[tiIdx + 2u];
                        const U8 g0 = ((vStart + b0) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b0) * 4u + 3u] : 0u;
                        const U8 g1 = ((vStart + b1) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b1) * 4u + 3u] : 0u;
                        const U8 g2 = ((vStart + b2) < numVertsTotal) ? emissiveBase[static_cast<std::size_t>(vStart + b2) * 4u + 3u] : 0u;
                        if (std::max(g0, std::max(g1, g2)) > 0u) anyGlowTri = true;
                        else anyZeroTri = true;
                        if (anyZeroTri && anyGlowTri) break;
                    }
                    if (anyZeroTri && anyGlowTri)
                    {
                        static thread_local std::vector<U32> sSingleTexSrcScratch;
                        sSingleTexSrcScratch.swap(newSlice.localIndices);
                        newSlice.localIndices.clear();
                        newSlice.localIndices.reserve(sSingleTexSrcScratch.size());
                        appendGlowAwareSubBatch(0u, sSingleTexSrcScratch);
                    }
                }
                meshClock.next(&sStep2aMeshStages.sliceBookkeepingMs);
                newSlice.emittedIndexCount = static_cast<U32>(newSlice.localIndices.size());
                if (newSlice.localIndices.capacity() > newSlice.localIndices.size() + 64u)
                {
                    newSlice.localIndices.shrink_to_fit();
                }
                if (itCache != staticVboSliceCache.end())
                {
                    const std::uint64_t deadSliceVboSerial =
                        (itCache->second.vboSerial != 0u) ? itCache->second.vboSerial : vboSerial;
                    noteStaticArenaSliceDead(itCache->second);
                    sSliceKeyToMultiLodMap.erase(itCache->first);
                    retainSliceBuffersIfQueuedThisFrame(itCache->second);
                    releaseStaticSliceHeapBytes(itCache->second);
                    if (deadSliceVboSerial != 0u && !sRetainedSpatialGroupCache.empty())
                    {
                        std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                        auto itRetV = sVboSerialToRetainedSgs.find(deadSliceVboSerial);
                        if (itRetV != sVboSerialToRetainedSgs.end())
                        {
                            for (const LLSpatialGroup* invSg : itRetV->second)
                            {
                                sRetainedGroupRejectCooldown.erase(invSg);
                                sRetainedGroupTexMatCache.erase(invSg);
                                sRetainedSpatialGroupCache.erase(invSg);
                            }
                        }
                    }
                }
                itCache = staticVboSliceCache.insert_or_assign(sliceCacheKey, std::move(newSlice)).first;
                if (activeStep2aProfile) ++activeStep2aProfile->staticSlicesBuilt;
                if (!gHeadlessClient && (vCount >= 50000u || iCount >= 250000u))
                {
                    static thread_local U32 sLastLargeSliceChurnFrame = 0u;
                    if (sLastLargeSliceChurnFrame == 0u || frameNum < sLastLargeSliceChurnFrame ||
                        frameNum - sLastLargeSliceChurnFrame >= 30u)
                    {
                        sLastLargeSliceChurnFrame = frameNum;
                        LL_WARNS("Firedodo")
                            << "[D3D12StaticSliceChurn] frame=" << frameNum
                            << " reason=" << sliceRebuildReason
                            << " pass=" << static_cast<U32>(activeHarvestPassType)
                            << " ownerAv=" << ownerAvatarLocalId
                            << " v=" << vCount
                            << " i=" << iCount
                            << " vboSer=" << vboSerial
                            << " vboEp=" << vboEpoch
                            << " mut=" << nextVboMutationCount
                            << " uvChg=" << nextUvChangeCount
                            << " hasMap=" << (hasMapTexIndex ? 1 : 0)
                            << " hasHidden=" << (hasHiddenVerts ? 1 : 0)
                            << " nTex=" << numTexList
                            << LL_ENDL;
                    }
                }
                syncStaticSliceHeapBytes(itCache->second);
                if (vboSerial != 0u)
                {
                    auto& vec = sVboSerialToSliceKeys[vboSerial];
                    if (std::find(vec.begin(), vec.end(), sliceCacheKey) == vec.end())
                    {
                        vec.push_back(sliceCacheKey);
                    }
                }
            }

            meshClock.next(&sStep2aMeshStages.materialMs);
            StaticVboSlice& cachedSlice = itCache->second;
            lastAppendedStaticSliceKey = sliceCacheKey;
            cachedSlice.lastUsedFrame = frameNum;
            if (sPendingVolObjKey64 != 0u)
            {
                cachedSlice.volumeObjKey64 = sPendingVolObjKey64;
            }
            cachedSlice.isPbrSurface = info->mGLTFMaterial.notNull();
            if (ownerAvatarLocalId != 0u)
            {
                cachedSlice.ownerAvatarLocalId = ownerAvatarLocalId;
                updateFastDrawInfoDescOwnerIfZero(info, ownerAvatarLocalId);
            }
            else if (cachedSlice.ownerAvatarLocalId != 0u)
            {
                ownerAvatarLocalId = cachedSlice.ownerAvatarLocalId;
                updateFastDrawInfoDescOwnerIfZero(info, ownerAvatarLocalId);
            }
            if (cachedSlice.emittedIndexCount < 3u)
            {
                markVbRangeIntentionallySkipped();
                return;
            }
            const std::array<float, 3> sliceHalfExtents = resolveCachedSliceHalfExtents(cachedSlice, rawModelMat);
            const float effectiveFaceAlpha = baseCol[3] *
                (vertexColorAlphaIsTransparency
                     ? (static_cast<float>(cachedSlice.maxVertAlpha) * (1.0f / 255.0f))
                     : 1.0f);
            activeSliceEffectiveAlpha = effectiveFaceAlpha;
            // A blended glTF material keeps its own pass, and the cards of trees and grass are lit as leaves on purpose.
            const bool canDemoteOpaqueBc1Alpha =
                (info->mGLTFMaterial.isNull() ||
                 info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK) &&
                !isFoliageDrawPool &&
                !activeHarvestIsParticle &&
                !isRiggedDraw &&
                !hasRiggedSkin &&
                !debugAlphaForDraw &&
                !allowUntexturedGlassBlend &&
                drawBlendMode == kFiredodoBlendAlphaInvSrcAlpha &&
                baseCol[3] >= 0.995f &&
                effectiveFaceAlpha >= 0.995f &&
                (!vertexColorAlphaIsTransparency ||
                 (cachedSlice.hasUniformVertColor && cachedSlice.uniformVertColor[3] >= 254u));
            if (!authoredPbrMask && !blendIgnoresSrcAlpha && effectiveFaceAlpha < 0.004f && !debugAlphaForDraw)
            {
                markVbRangeIntentionallySkipped();
                return;
            }
            if (effectiveDrawMode == 0u && (((poolType == LLDrawPool::POOL_ALPHA || drawMode == 2u) && vertexColorAlphaIsTransparency && cachedSlice.maxVertAlpha < 250u) || baseCol[3] < 0.98f))
            {
                effectiveDrawMode = 2u;
            }
            if (effectiveDrawMode == 1u)
            {
                if (!authoredPbrMask)
                {
                    resolvedAlphaCutoff = std::clamp(resolvedAlphaCutoff > 0.01f ? resolvedAlphaCutoff : 0.5f, 0.02f, 0.99f);
                }
            }
            else if (effectiveDrawMode == 2u)
            {
                resolvedAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
            }
            else
            {
                resolvedAlphaCutoff = 0.0f;
            }
            const U32 preTexBaseDrawMode = effectiveDrawMode;
            const float preTexBaseAlphaCutoff = resolvedAlphaCutoff;

            const bool skipUnloadedTextureDraw =
                !activeHarvestIsParticle &&
                !allowUntexturedGlassBlend &&
                (poolType == LLDrawPool::POOL_TREE ||
                 poolType == LLDrawPool::POOL_GRASS ||
                 (effectiveDrawMode == 2u && !isRiggedDraw && !hasRiggedSkin));
            auto boostUnloadedTex = [&](LLViewerTexture* tex) {
                if (!tex) return;
                refreshWorldTextureStats(tex, pbrMinVsize);
            };

            const auto& refOrigin = cachedSlice.refOrigin;
            std::array<float, 16> sliceWorldMatCamRel = drawWorldMatCamRel;
            if (info->mModelMatrix && !cachedSlice.usesModelOrigin)
            {
                sliceWorldMatCamRel[3] =
                    drawWorldMatCamRel[0] * refOrigin[0] +
                    drawWorldMatCamRel[1] * refOrigin[1] +
                    drawWorldMatCamRel[2] * refOrigin[2] +
                    drawWorldMatCamRel[3];
                sliceWorldMatCamRel[7] =
                    drawWorldMatCamRel[4] * refOrigin[0] +
                    drawWorldMatCamRel[5] * refOrigin[1] +
                    drawWorldMatCamRel[6] * refOrigin[2] +
                    drawWorldMatCamRel[7];
                sliceWorldMatCamRel[11] =
                    drawWorldMatCamRel[8] * refOrigin[0] +
                    drawWorldMatCamRel[9] * refOrigin[1] +
                    drawWorldMatCamRel[10] * refOrigin[2] +
                    drawWorldMatCamRel[11];
            }
            else if (!info->mModelMatrix)
            {
                sliceWorldMatCamRel[3] = refOrigin[0] - camOriginArr[0];
                sliceWorldMatCamRel[7] = refOrigin[1] - camOriginArr[1];
                sliceWorldMatCamRel[11] = refOrigin[2] - camOriginArr[2];
            }
            const F32* rawBatchMmPtr = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
            if (rawBatchMmPtr && !cachedSlice.usesModelOrigin)
            {
                activeSliceExactWorldTrans = {
                    rawBatchMmPtr[0] * refOrigin[0] + rawBatchMmPtr[4] * refOrigin[1] + rawBatchMmPtr[8] * refOrigin[2] + rawBatchMmPtr[12],
                    rawBatchMmPtr[1] * refOrigin[0] + rawBatchMmPtr[5] * refOrigin[1] + rawBatchMmPtr[9] * refOrigin[2] + rawBatchMmPtr[13],
                    rawBatchMmPtr[2] * refOrigin[0] + rawBatchMmPtr[6] * refOrigin[1] + rawBatchMmPtr[10] * refOrigin[2] + rawBatchMmPtr[14]};
                activeSliceHasExactWorldTrans = true;
            }
            else if (rawBatchMmPtr)
            {
                activeSliceExactWorldTrans = {rawBatchMmPtr[12], rawBatchMmPtr[13], rawBatchMmPtr[14]};
                activeSliceHasExactWorldTrans = true;
            }
            else
            {
                activeSliceExactWorldTrans = refOrigin;
                activeSliceHasExactWorldTrans = true;
            }
            const bool batchDynamicCaster =
                activeHarvestDynamicShadowCaster ||
                activeHarvestIsFlexible ||
                (ownerDecIdx > 0u) ||
                (rawBatchMmPtr != nullptr && sFrameMovingMatPtrs.contains(rawBatchMmPtr)) ||
                (info->mTextureMatrix != nullptr) ||
                (poolType == LLDrawPool::POOL_TREE);

            const bool isPbrMatDraw = info->mGLTFMaterial.notNull();
            auto isSlotFullResEnough = [&](U32 slotIdx, LLViewerTexture* texObj) noexcept -> bool {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
                if (wi >= kDirectNativeWorldTexSlotCount) return false;
                const U32 maxDim = nativePbrTextureEffectiveGoalDim(texObj, pbrQualityGoalDim);
                const U32 fullExt = texObj
                    ? static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()))
                    : 0u;
                const U32 targetExt = (fullExt > 0u) ? std::min<U32>(maxDim, fullExt) : maxDim;
                return nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) >= targetExt;
            };
            const bool requiresPrimaryAlpha = (effectiveDrawMode == 1u || effectiveDrawMode == 2u);
            auto isCachedTexSlotStillValid = [&](LLViewerTexture* texObj, U32 slotIdx, bool isNormalRole = false) noexcept -> bool {
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
                if (!texObj || isSelectedWorldMedia(texObj) || wi >= kDirectNativeWorldTexSlotCount) return false;
                const U64 expectedKey = (texObj->getNativeCopyTextureResource() != 0u)
                    ? texObj->getNativeCopyTextureResource()
                    : static_cast<U64>(reinterpret_cast<std::uintptr_t>(texObj));
                auto& stCheck = nativeCutoverState();
                if (stCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey)
                {
                    return false;
                }
                if (!isNormalRole &&
                    stCheck.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                {
                    return false;
                }
                const U32 srcExt = stCheck.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                harvestedTextureKeys.note(slotIdx, expectedKey);
                const U32 maxDim = nativePbrTextureEffectiveGoalDim(texObj, pbrQualityGoalDim);
                refreshWorldTextureStats(texObj, static_cast<float>(maxDim) * static_cast<float>(maxDim), slotIdx);
                const U32 fullExt = static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()));
                const U32 targetExt = (fullExt > 0u) ? std::min<U32>(maxDim, fullExt) : maxDim;
                const U32 pollMask = (srcExt <= 128u) ? 1u : 3u;
                if (srcExt < targetExt && ((frameNum + wi) & pollMask) == 0u)
                {
                    return false;
                }
                touchWorldTextureSlotForKey(wi, expectedKey);
                return true;
            };
            const bool secondaryKeysMatch = secondaryTextureKeysStillMatch(
                cachedSlice.cachedNormalTexSlot, cachedSlice.cachedOrmTexSlot, cachedSlice.cachedEmissiveTexSlot);
            const bool hasUnresolvedSecondaryTex =
                (((frameNum + static_cast<U32>(sliceCacheKey)) & 3u) == 0u) &&
                ((info->mGLTFMaterial.notNull() &&
                  (((info->mGLTFMaterial->mNormalTexture.notNull() || info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].notNull()) && !isSlotFullResEnough(cachedSlice.cachedNormalTexSlot, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture))) ||
                   ((info->mGLTFMaterial->mMetallicRoughnessTexture.notNull() || info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull()) && !isSlotFullResEnough(cachedSlice.cachedOrmTexSlot, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture))) ||
                   ((info->mGLTFMaterial->mEmissiveTexture.notNull() || info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull()) && !isSlotFullResEnough(cachedSlice.cachedEmissiveTexSlot, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture))))) ||
                 (info->mGLTFMaterial.isNull() &&
                  ((info->mNormalMap.notNull() && !isSlotFullResEnough(cachedSlice.cachedNormalTexSlot, info->mNormalMap.get())) ||
                   (info->mSpecularMap.notNull() && !isSlotFullResEnough(cachedSlice.cachedOrmTexSlot, info->mSpecularMap.get())))));
            const bool primarySlotStillValid =
                (cachedSlice.cachedPrimaryTex.key == worldTextureKeyForTex(primaryTex)) &&
                (primaryTex == nullptr ||
                 (firedodoIsWorldTexSrvSlot(cachedSlice.cachedTexSlot) &&
                  isCachedTexSlotStillValid(primaryTex, cachedSlice.cachedTexSlot, false)));
            const bool reuseCachedSecondaryTex =
                secondaryKeysMatch &&
                !hasUnresolvedSecondaryTex &&
                primarySlotStillValid;
            if (reuseCachedSecondaryTex)
            {
                normalTexSlot = cachedSlice.cachedNormalTexSlot;
                ormTexSlot = cachedSlice.cachedOrmTexSlot;
                emissiveTexSlot = cachedSlice.cachedEmissiveTexSlot;
                touchWorldTexSlotFrame(normalTexSlot);
                touchWorldTexSlotFrame(ormTexSlot);
                touchWorldTexSlotFrame(emissiveTexSlot);
                const U32 cachedSecGoalDim = texResolverPtr->computeSecondaryGoalDimFromPrimaryFeedback(
                    primaryTex, cachedSlice.cachedTexSlot, pbrQualityGoalDim, !isSelfRiggedSurface);
                const float cachedSecMinVsize = static_cast<float>(cachedSecGoalDim) * static_cast<float>(cachedSecGoalDim);
                const U32 savedCachedSecGoal = texResolverPtr->activeDrawScreenGoalDim;
                if (!isSelfRiggedSurface && cachedSecGoalDim < texResolverPtr->activeDrawScreenGoalDim)
                {
                    texResolverPtr->activeDrawScreenGoalDim = cachedSecGoalDim;
                }
                if (info->mGLTFMaterial.notNull())
                {
                    auto refreshPbrSecStats = [&](LLViewerTexture* secTex, U32 secSlot, bool isNormRole) noexcept {
                        if (!secTex) return;
                        const U32 secDim = nativePbrTextureEffectiveGoalDim(secTex, cachedSecGoalDim);
                        refreshWorldTextureStats(secTex, static_cast<float>(secDim) * static_cast<float>(secDim), secSlot, isNormRole);
                    };
                    refreshPbrSecStats(peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture), normalTexSlot, true);
                    refreshPbrSecStats(peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture), ormTexSlot, false);
                    refreshPbrSecStats(peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture), emissiveTexSlot, false);
                }
                else
                {
                    refreshWorldTextureStats(info->mNormalMap.get(), cachedSecMinVsize, normalTexSlot, true);
                    refreshWorldTextureStats(info->mSpecularMap.get(), cachedSecMinVsize, ormTexSlot, false);
                }
                texResolverPtr->activeDrawScreenGoalDim = savedCachedSecGoal;
                matFlags = (cachedSlice.cachedMaterialFlags & ~(4096u | kPbrAuthoredTextureAnimation | kPbrSingleSidedBlend | kPbrAuthoredMask | kSceneMatFlagUnlitFullbright)) |
                    (matFlags & (32u | 64u | 1024u | 4096u | kPbrAuthoredTextureAnimation | kPbrSingleSidedBlend | kPbrAuthoredMask | kSceneMatFlagUnlitFullbright));
                cachedSlice.cachedMaterialFlags = matFlags;
            }
            else
            {
                resolveSecondaryMaterialTextures();
                cachedSlice.cachedNormalTexSlot = normalTexSlot;
                cachedSlice.cachedOrmTexSlot = ormTexSlot;
                cachedSlice.cachedEmissiveTexSlot = emissiveTexSlot;
                cachedSlice.cachedMaterialFlags = matFlags;
                if (info->mGLTFMaterial.notNull())
                {
                    rememberWorldTexture(cachedSlice.cachedNormalTex, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture));
                    rememberWorldTexture(cachedSlice.cachedOrmTex, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture));
                    rememberWorldTexture(cachedSlice.cachedEmissiveTex, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture));
                }
                else
                {
                    rememberWorldTexture(cachedSlice.cachedNormalTex, info->mNormalMap.get());
                    rememberWorldTexture(cachedSlice.cachedOrmTex, info->mSpecularMap.get());
                    rememberWorldTexture(cachedSlice.cachedEmissiveTex, nullptr);
                }
            }
            rememberWorldTexture(cachedSlice.cachedPrimaryTex, primaryTex);
            cachedSlice.basePipelineKind = preTexBaseDrawMode;
            cachedSlice.baseAlphaCutoff = preTexBaseAlphaCutoff;
            cachedSlice.canPromoteBlinnAlpha = canPromoteBlinnAlphaBlend;
            cachedSlice.canAutoPromoteMask = canAutoPromoteTexMask && (!isAvatarAttachmentOrRigged || isPrimaryBomBakedBodyTex);
            cachedSlice.canDemoteOpaqueBc1Alpha = canDemoteOpaqueBc1Alpha;
            cachedSlice.doubleSidedMaterialOrTree =
                (info->mGLTFMaterial.notNull() && info->mGLTFMaterial->mDoubleSided) ||
                (poolType == LLDrawPool::POOL_TREE);
            cachedSlice.autoMaskCutoff = autoMaskCutoff;
            cachedSlice.cachedPipelineKind = effectiveDrawMode;
            cachedSlice.cachedAlphaCutoff = resolvedAlphaCutoff;
            cachedSlice.cachedNormScaleU = normScaleU;
            cachedSlice.cachedNormScaleV = normScaleV;
            cachedSlice.cachedBaseColor = baseCol;
            cachedSlice.cachedMaterialParams = {roughness, metallic, emissive, 0.0f};
            cachedSlice.cachedPbrEmissiveRgb = pbrEmissiveRgb;
            firedodo_d3d12_fur_shell_class::MaterialEligibilityInput sliceFurMat{};
            sliceFurMat.isAlphaSurface = (effectiveDrawMode == 1u || effectiveDrawMode == 2u);
            sliceFurMat.isGltfPbr = isPbrMatDraw;
            sliceFurMat.skinClass = firedodo_d3d12_skin_class::SkinClass::NotSkin;
            sliceFurMat.isWater = (effectiveDrawMode == 3u);
            sliceFurMat.isTerrain = (poolType == LLDrawPool::POOL_TERRAIN);
            sliceFurMat.isParticle = activeHarvestIsParticle;
            sliceFurMat.isHud = false;
            sliceFurMat.isMirror = ((matFlags & kMatFlagPlanarMirrorReceiver) != 0u);
            sliceFurMat.isFullbright =
                info->mFullbright ||
                ((matFlags & kMatFlagUnlitFullbright) != 0u) ||
                (!isPbrMatDraw && emissive > 0.5f);
            sliceFurMat.pbrRoughness = roughness;
            sliceFurMat.pbrMetallic = metallic;
            sliceFurMat.legacyGloss = 1.0f - roughness;
            sliceFurMat.legacyEnvIntensity = metallic;
            if (!isFoliageDrawPool &&
                firedodo_d3d12_fur_shell_class::isMaterialEligibleForFurShell(sliceFurMat))
            {
                const auto& sliceGeomFur = evaluateDrawInfoGeomFurShell();
                cachedSlice.cachedGeomFurShell = sliceGeomFur.isFurShell;
                cachedSlice.cachedGeomFurShellTier = sliceGeomFur.tier;
                cachedSlice.cachedFurShellCollapse = sliceGeomFur.isFurShell ? drawInfoGeomFurCollapse : nullptr;
            }
            else
            {
                cachedSlice.cachedGeomFurShell = false;
                cachedSlice.cachedGeomFurShellTier = firedodo_d3d12_fur_shell_class::FurShellTier::FineKnit;
                cachedSlice.cachedFurShellCollapse.reset();
            }

            auto inspectTexForFastDesc = [&](
                LLViewerTexture* texObj,
                U32 slotIdx,
                bool isNormRole,
                U64& outKey,
                U32& outTargetExt,
                bool& outIsFull) noexcept -> bool {
                if (!texObj ||
                    ((texObj->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                      texObj->getType() == LLViewerTexture::LOD_TEXTURE) &&
                     static_cast<const LLViewerFetchedTexture*>(texObj)->isMissingAsset()))
                {
                    outKey = 0u;
                    outTargetExt = 0u;
                    outIsFull = true;
                    return !firedodoIsWorldTexSrvSlot(slotIdx);
                }
                if (isSelectedWorldMedia(texObj))
                {
                    return false;
                }
                const U64 expectedKey = (texObj->getNativeCopyTextureResource() != 0u)
                    ? texObj->getNativeCopyTextureResource()
                    : static_cast<U64>(reinterpret_cast<std::uintptr_t>(texObj));
                if (expectedKey == 0u)
                {
                    return false;
                }
                const U32 maxDim = nativePbrTextureEffectiveGoalDim(texObj, pbrQualityGoalDim);
                const U32 fullExt = static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()));
                const U32 targetExt = (fullExt > 0u) ? std::min<U32>(maxDim, fullExt) : maxDim;
                outKey = expectedKey;
                outTargetExt = targetExt;
                if (!firedodoIsWorldTexSrvSlot(slotIdx))
                {
                    outIsFull = false;
                    return true;
                }
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
                if (wi >= kDirectNativeWorldTexSlotCount)
                {
                    return false;
                }
                auto& stFast = nativeCutoverState();
                if (stFast.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey)
                {
                    return false;
                }
                if (!isNormRole &&
                    stFast.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                {
                    return false;
                }
                const U32 srcExt = stFast.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                bool needsBc5Upgrade = false;
                if (isNormRole && sceneBc5Trial && fullExt >= 64u && srcExt > 0u &&
                    firedodoClassifyWorldBc5FaceUse(*texObj) != firedodo_d3d12_bc5::RawRole::FullChannels)
                {
                    // Round 11: Read lock-free (key already verified via directPresentWorldTexKeyAtomic
                    // above and format is already read lock-free at L2263) to avoid stalling the main
                    // thread on stFast.mutex during render-thread heap allocations / queue waits.
                    if (stFast.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_R8G8B8A8_UNORM) &&
                        stFast.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == expectedKey)
                    {
                        needsBc5Upgrade = true;
                    }
                }
                outIsFull = (srcExt > 0u && srcExt >= targetExt && !needsBc5Upgrade);
                return true;
            };

            cachedSlice.ownerAvatarLocalId = ownerAvatarLocalId;
            meshClock.next(&sStep2aMeshStages.arenaMs);
            const bool canAdmit = !activeHarvestIsFlexible && canAdmitSliceToStaticArena(cachedSlice);
            if (canAdmit && cachedSlice.arenaGeneration != sStaticArenaGeneration &&
                cachedSlice.localVerts.size() >= 3u && cachedSlice.localIndices.size() >= 3u)
            {
                // An incoming batch demonstrably crosses capacity. Grow once towards
                // the capped draw-list estimate, then use normal vector growth.
                const auto reserveBatch = [](auto& delta, std::size_t count, std::size_t& hint) {
                    if (delta.size() + count > delta.capacity() && hint >= 8192u)
                    {
                        if (hint > delta.capacity() && hint >= delta.size() + count) delta.reserve(hint);
                        hint = 0u;
                    }
                };
                reserveBatch(sStaticArenaDeltaVerts, cachedSlice.localVerts.size(), sReserveVertices);
                reserveBatch(sStaticArenaDeltaIndices, cachedSlice.localIndices.size(), sReserveIndices);
            }
            const bool inStaticArena = canAdmit && ensureSliceInStaticArena(cachedSlice);
            meshClock.next(&sStep2aMeshStages.emitMs);
            const U64 sliceWorldTransformHash = inStaticArena
                ? computeStaticWorldTransformHashFromSliceMm(rawBatchMmPtr, cachedSlice.usesModelOrigin, refOrigin)
                : 0u;
            if (inStaticArena &&
                texMat == nullptr &&
                !activeHarvestIsParticle &&
                vboSerial != 0u &&
                !hasHiddenVerts &&
                vb->getColdEvictState() == LLVertexBuffer::ColdEvictState::Unclassified &&
                vb->getColdEvictPinReasonMask() == 0u &&
                cachedSlice.lastMutatedFrame + 180u <= frameNum &&
                cachedSlice.lastUvChangeFrame + 180u <= frameNum &&
                (((frameNum + static_cast<U32>(sliceCacheKey)) & 63u) == 0u) &&
                firedodo_static_vbo_eviction::globalCoordinator().isRegisteredFullCoverageStaticVbo(
                    vb, sStaticArenaGeneration))
            {
                firedodoNoteVboGpuArenaResident(vb, frameNum);
            }
            if (hasMapTexIndex || !cachedSlice.subBatches.empty())
            {
                bool anyCachedSubBatchEmitted = false;
                bool anyCachedSubBatchBakeEmitted = false;
                bool anyCachedSubBatchSkippedUnloadedTex = false;
                U32 outBaseVertCached = 0u;
                U32 sbEmitOrd = 0u;
                for (auto& sb : cachedSlice.subBatches)
                {
                    ++sbEmitOrd;
                    LLViewerTexture* bucketTex = (sb.textureListIndex < info->mTextureList.size())
                        ? info->mTextureList[sb.textureListIndex].get()
                        : nullptr;
                    if (!bucketTex)
                    {
                        bucketTex = primaryTex;
                    }
                    const U64 bucketKey = worldTextureKeyForTex(bucketTex);
                    if (sb.cachedTex.key != bucketKey)
                    {
                        sb.cachedIsFullyTransparent = false;
                        sb.cachedIsAlphaMasked = false;
                    }
                    U32 bucketSlot = (firedodoIsWorldTexSrvSlot(sb.cachedTexSlot) &&
                                       sb.cachedTex.key == bucketKey &&
                                      isCachedTexSlotStillValid(bucketTex, sb.cachedTexSlot, false))
                        ? sb.cachedTexSlot
                        : resolveWorldTextureSrvSlot(bucketTex, 2u, false, pbrQualityGoalDim, false, requiresPrimaryAlpha);
                    if (firedodoIsWorldTexSrvSlot(bucketSlot))
                    {
                        touchWorldTexSlotFrame(bucketSlot);
                        sb.cachedIsFullyTransparent = texSlotIsFullyTransparent(bucketSlot);
                        sb.cachedIsAlphaMasked = texSlotIsMasked(bucketSlot);
                    }
                    else
                    {
                        sb.cachedIsFullyTransparent = false;
                        sb.cachedIsAlphaMasked = false;
                    }
                    rememberWorldTexture(sb.cachedTex, bucketTex);
                    sb.cachedTexSlot = bucketSlot;
                    if (bucketTex != nullptr && !isSlotFullResEnough(bucketSlot, bucketTex))
                    {
                        boostUnloadedTex(bucketTex);
                    }
                    if (cacheOnly)
                    {
                        continue;
                    }
                    if (sb.indexCount < 3u ||
                        static_cast<std::size_t>(sb.firstIndexInSlice) + static_cast<std::size_t>(sb.indexCount) > cachedSlice.emittedIndexCount ||
                        mergedDraws.size() >= kMaxDirectNativeSceneDraws ||
                        staticDrawsEmitted >= maxStaticDrawsAllowed ||
                        (!inStaticArena &&
                         ((!anyCachedSubBatchEmitted && plannedDynVerts + vCount > kMaxDirectNativeSceneVertices) ||
                          plannedDynIndices + sb.indexCount > kMaxDirectNativeSceneIndices)) ||
                        staticIndicesEmitted + sb.indexCount > kMaxDirectNativeStaticIndices)
                    {
                        continue;
                    }
                    if (bucketTex != nullptr &&
                        (effectiveDrawMode == 1u || effectiveDrawMode == 2u || isFoliageDrawPool ||
                         canAutoPromoteTexMask || canPromoteBlinnAlphaBlend || activeHarvestIsParticle))
                    {
                        markAndBoostVisibleAlphaOrMaskTex(bucketTex, bucketKey, bucketSlot);
                    }
                    if (activeHarvestIsParticle && bucketTex != nullptr && (bucketSlot == 2u || bucketSlot == 0u))
                    {
                        boostUnloadedTex(bucketTex);
                        bucketSlot = ensureSoftParticleFallbackSlot();
                    }
                    if (bucketTex != nullptr && bucketSlot == 2u && skipUnloadedTextureDraw)
                    {
                        boostUnloadedTex(bucketTex);
                        anyCachedSubBatchSkippedUnloadedTex = true;
                        if (sBakeRedirect.active) noteBakeTextureWait(bucketTex, bucketSlot, "slice-sub-unloaded");
                        continue;
                    }
                    if (!debugAlphaForDraw &&
                        !cachedSlice.isPbrSurface &&
                        ((effectiveDrawMode != 0u || canAutoPromoteTexMask) && isBuiltInInvisibleTexture(bucketTex)))
                    {
                        continue;
                    }
                    if (!debugAlphaForDraw &&
                        !cachedSlice.isPbrSurface &&
                        !blendIgnoresSrcAlpha &&
                        effectiveDrawMode != 0u &&
                        (sb.cachedIsFullyTransparent || texSlotIsFullyTransparent(bucketSlot)))
                    {
                        continue;
                    }
                    const std::array<float, 3> sbHalfExtents = resolveCachedSubBatchHalfExtents(sb, rawModelMat);
                    U32 bucketDrawMode = effectiveDrawMode;
                    float bucketAlphaCutoff = resolvedAlphaCutoff;
                    const bool bucketMasked = sb.cachedIsAlphaMasked || texSlotIsMasked(bucketSlot);
                    if ((bucketDrawMode == 0u || bucketDrawMode == 2u) &&
                        canPromoteBomSolidBodyMask &&
                        isBomBakedBodyMaskTex(bucketTex) &&
                        (bucketMasked ||
                         (isCoreSolidBomBodyTex(bucketTex) &&
                          bucketSlot > 2u &&
                          !texSlotIsFullyTransparent(bucketSlot) &&
                          texSlotHasAlphaChannel(bucketSlot, bucketTex))))
                    {
                        bucketDrawMode = 1u;
                        bucketAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
                    }
                    else if (bucketDrawMode == 2u &&
                             canPromoteBomSolidBodyMask &&
                             isBomBakedBodyMaskTex(bucketTex) &&
                             bucketSlot > 2u &&
                             !texSlotIsFullyTransparent(bucketSlot) &&
                             !texSlotHasAlphaChannel(bucketSlot, bucketTex))
                    {
                        bucketDrawMode = 0u;
                        bucketAlphaCutoff = 0.0f;
                    }
                    else if (bucketDrawMode == 0u)
                    {
                        if (canAutoPromoteTexMask && bucketMasked)
                        {
                            if (isAvatarAttachmentOrRigged && !isBomBakedBodyMaskTex(bucketTex))
                            {
                                bucketDrawMode = 2u;
                                bucketAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                            }
                            else
                            {
                                bucketDrawMode = 1u;
                                bucketAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                            }
                        }
                        else if (canPromoteBlinnAlphaBlend &&
                                 texSlotHasAlphaChannel(bucketSlot, bucketTex))
                        {
                            bucketDrawMode = 2u;
                            bucketAlphaCutoff = 0.01f;
                        }
                    }
                    else if (canDemoteOpaqueBc1Alpha &&
                             alphaDrawIsSolid(bucketDrawMode, bucketAlphaCutoff, bucketSlot, bucketTex))
                    {
                        bucketDrawMode = 0u;
                        bucketAlphaCutoff = 0.0f;
                    }
                    if (bucketSlot == 2u && bucketDrawMode == 1u)
                    {
                        bucketDrawMode = 0u;
                        bucketAlphaCutoff = 0.0f;
                    }
                    S32 bucketBaseVert = 0;
                    U32 bucketFirstIdx = 0u;
                    if (inStaticArena)
                    {
                        if (!anyCachedSubBatchEmitted)
                        {
                            staticVertsEmitted += vCount;
                            anyCachedSubBatchEmitted = true;
                        }
                        bucketBaseVert = cachedSlice.arenaBaseVert;
                        bucketFirstIdx = cachedSlice.arenaFirstIdx + sb.firstIndexInSlice;
                    }
                    else
                    {
                        U32 vertCopyCount = 0u;
                        if (sBakeRedirect.active && cachedSlice.localVerts.size() >= vCount)
                        {
                            const U32 bakeBaseV = static_cast<U32>(impostorBakeVerts.size());
                            const U32 bakeFirstI = static_cast<U32>(impostorBakeIndices.size());
                            impostorBakeVerts.insert(
                                impostorBakeVerts.end(),
                                cachedSlice.localVerts.begin(),
                                cachedSlice.localVerts.begin() + vCount);
                            impostorBakeIndices.insert(
                                impostorBakeIndices.end(),
                                cachedSlice.localIndices.begin() + sb.firstIndexInSlice,
                                cachedSlice.localIndices.begin() + sb.firstIndexInSlice + sb.indexCount);
                            sBakeRedirect.hasDynOverride = true;
                            sBakeRedirect.overrideBaseVert = static_cast<S32>(bakeBaseV);
                            sBakeRedirect.overrideFirstIdx = bakeFirstI;
                        }
                        if (!sBakeRedirect.suppressMainScene)
                        {
                            if (!anyCachedSubBatchEmitted)
                            {
                                outBaseVertCached = static_cast<U32>(plannedDynVerts);
                                plannedDynVerts += vCount;
                                vertCopyCount = vCount;
                                staticVertsEmitted += vCount;
                                anyCachedSubBatchEmitted = true;
                            }
                            bucketBaseVert = static_cast<S32>(outBaseVertCached);
                            bucketFirstIdx = static_cast<U32>(plannedDynIndices);
                            plannedDynIndices += sb.indexCount;
                            queueDirectDynamicPackJob(
                                cachedSlice,
                                vertCopyCount > 0u ? cachedSlice.localVerts.data() : nullptr,
                                vertCopyCount,
                                outBaseVertCached,
                                cachedSlice.localIndices.data() + sb.firstIndexInSlice,
                                sb.indexCount,
                                bucketFirstIdx);
                        }
                    }

                    const bool drawHasPositiveScale = [&]() noexcept -> bool {
                        if (!info->mModelMatrix) return true;
                        const F32* mm = &info->mModelMatrix->mMatrix[0][0];
                        const float det3x3 =
                            mm[0] * (mm[5] * mm[10] - mm[6] * mm[9]) -
                            mm[1] * (mm[4] * mm[10] - mm[6] * mm[8]) +
                            mm[2] * (mm[4] * mm[9] - mm[5] * mm[8]);
                        return std::isfinite(det3x3) && det3x3 > 0.0f;
                    }();
                    const bool drawDoubleSidedOrMirrored =
                        firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                            (info->mGLTFMaterial.notNull() && info->mGLTFMaterial->mDoubleSided) ||
                                (poolType == LLDrawPool::POOL_TREE),
                            drawHasPositiveScale,
                            isRiggedDraw || hasRiggedSkin);
                    // Wildfire R159: Per-sub-batch vertex glow resolution so merged multi-texture draws
                    // apply exact glow ONLY to glowing lamp sub-batches without bleeding onto dark neighbors.
                    U32 sbMatFlags = matFlags;
                    float sbEmissive = emissive;
                    if (sb.hasVertexGlowData && info->mGLTFMaterial.isNull() && glowFeatureEnabled)
                    {
                        const bool sbIsDiffAlphaEm =
                            (info->mMaterial.notNull() &&
                             info->mMaterial->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE &&
                             bucketDrawMode == 0u);
                        if (sb.maxGlow255 > 0u)
                        {
                            const float sbGlow01 = static_cast<float>(sb.maxGlow255) * (1.0f / 255.0f);
                            const float sbHdrGlow = sbGlow01 * (1.20f + sbGlow01 * 1.80f);
                            if (info->mFullbright)
                            {
                                sbEmissive = 0.55f + sbHdrGlow;
                            }
                            else if (sbIsDiffAlphaEm)
                            {
                                sbMatFlags |= 1024u;
                                sbEmissive = -(1.0f + sbHdrGlow);
                            }
                            else
                            {
                                sbMatFlags |= 1024u;
                                sbEmissive = sbHdrGlow;
                            }
                        }
                        else
                        {
                            if (info->mFullbright)
                            {
                                sbEmissive = 0.55f;
                            }
                            else if (sbIsDiffAlphaEm)
                            {
                                sbMatFlags |= 1024u;
                                sbEmissive = -0.85f;
                            }
                            else
                            {
                                sbMatFlags &= ~1024u;
                                sbEmissive = 0.0f;
                            }
                        }
                    }
                    D3D12NativeMeshDrawItem draw{};
                    draw.drawId = localObjId;
                    draw.firstIndex = bucketFirstIdx;
                    draw.indexCount = sb.indexCount;
                    draw.baseVertex = bucketBaseVert;
                    draw.opaqueDoubleSidedOrMirrored = drawDoubleSidedOrMirrored;
                    draw.dxrSliceSourceVbo = cachedSlice.vboSerial;
                    draw.dxrSliceRevision = inStaticArena ? cachedSlice.dxrRangeRevision : 0u;
                    draw.dxrSliceVertexCount = cachedSlice.vCount;
                    draw.textureSlot = bucketSlot;
                    draw.normalTextureSlot = normalTexSlot;
                    draw.ormTextureSlot = ormTexSlot;
                    draw.emissiveTextureSlot = emissiveTexSlot;
                    draw.materialFlags = sbMatFlags;
                    draw.pipelineKind = bucketDrawMode;
                    draw.isWater = (bucketDrawMode == 3u);
                    draw.useStaticArena = inStaticArena;
                    draw.isDynamicShadowCaster = batchDynamicCaster;
                    draw.staticWorldTransformHash = sliceWorldTransformHash;
                    draw.hasLocalCenter = true;
                    draw.localCenter = sb.localCenterOffset;
                    draw.worldHalfExtents = sbHalfExtents;
                    draw.worldMatrixCamRel = sliceWorldMatCamRel;
                    draw.baseColor = baseCol;
                    draw.materialParams = {roughness, metallic, sbEmissive, 0.0f};
                    draw.texCoordScaleBias = {
                        normScaleU,
                        normScaleV,
                        bucketAlphaCutoff,
                        (bucketDrawMode == 2u) ? 1.0f : 0.0f};
                    appendOrdinaryDraw(draw, sbEmitOrd, bucketTex);
                    if (drawInfoGeomFurQueried && draw.isFurShell && !cachedSlice.cachedGeomFurShell)
                    {
                        cachedSlice.cachedGeomFurShell = true;
                        cachedSlice.cachedGeomFurShellTier = drawInfoGeomFur.tier;
                        cachedSlice.cachedFurShellCollapse = drawInfoGeomFurCollapse;
                    }
                    anyCachedSubBatchBakeEmitted = true;
                    if (bucketDrawMode == 3u)
                    {
                        ++waterDrawsEmitted;
                    }
                    staticIndicesEmitted += sb.indexCount;
                    ++staticDrawsEmitted;
                }
                if (cacheOnly)
                {
                    return;
                }
                if (sBakeRedirect.active && vb != nullptr && !anyCachedSubBatchSkippedUnloadedTex)
                {
                    noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
                }
                if (anyCachedSubBatchEmitted && !anyCachedSubBatchSkippedUnloadedTex)
                {
                    renderedDrawKeys.insert(drawKey);
                    markVbRangeRendered(vb, vStart, info->mEnd, sliceCacheKey);

                    bool anyMixedSubBatchGlow = false;
                    if (!cachedSlice.subBatches.empty())
                    {
                        const std::uint8_t refSbGlow = cachedSlice.subBatches[0].maxGlow255;
                        for (const auto& sbChk : cachedSlice.subBatches)
                        {
                            if (sbChk.hasVertexGlowData && sbChk.maxGlow255 != refSbGlow)
                            {
                                anyMixedSubBatchGlow = true;
                                break;
                            }
                        }
                    }
                    if (inStaticArena &&
                        hasMapTexIndex &&
                        !anyMixedSubBatchGlow &&
                        !(effectiveHasGlow && !hasGlowHint) &&
                        !activeHarvestIsParticle &&
                        !showDebugAlpha &&
                        !isRiggedPass &&
                        !isRiggedDraw &&
                        !hasRiggedSkin &&
                        overrideTex == nullptr &&
                        fallbackFaceColor == nullptr &&
                        !hasHiddenVerts &&
                        vboSerial != 0u &&
                        callerObjLocalId == 0u &&
                        info->mGLTFMaterial.isNull() &&
                        info->mTextureList.size() > 1u &&
                        info->mTextureList.size() <= kMaxFastDrawSubBatches &&
                        !cachedSlice.subBatches.empty() &&
                        cachedSlice.subBatches.size() <= kMaxFastDrawSubBatches &&
                        tracedPbrFace == nullptr)
                    {
                        LLViewerTexture* normTexPtr = info->mNormalMap.get();
                        LLViewerTexture* ormTexPtr = info->mSpecularMap.get();
                        U64 normKey = 0u, ormKey = 0u, emKey = 0u;
                        U32 normTgt = 0u, ormTgt = 0u, emTgt = 0u;
                        bool normFull = false, ormFull = false, emFull = false;
                        bool multiSubOk =
                            inspectTexForFastDesc(normTexPtr, normalTexSlot, true, normKey, normTgt, normFull) &&
                            inspectTexForFastDesc(ormTexPtr, ormTexSlot, false, ormKey, ormTgt, ormFull) &&
                            inspectTexForFastDesc(nullptr, emissiveTexSlot, false, emKey, emTgt, emFull);
                        std::array<FastDrawSubBatchDesc, kMaxFastDrawSubBatches> fastSubs{};
                        U32 fastSubCount = 0u;
                        bool anySubWarmup = false;
                        U32 maxSubTargetExt = pbrQualityGoalDim;
                        if (multiSubOk)
                        {
                            for (const auto& sb : cachedSlice.subBatches)
                            {
                                if (sb.indexCount < 3u ||
                                    static_cast<std::size_t>(sb.firstIndexInSlice) + static_cast<std::size_t>(sb.indexCount) > cachedSlice.emittedIndexCount)
                                {
                                    continue;
                                }
                                LLViewerTexture* bucketTex = (sb.textureListIndex < info->mTextureList.size())
                                    ? info->mTextureList[sb.textureListIndex].get()
                                    : nullptr;
                                if (!bucketTex)
                                {
                                    bucketTex = primaryTex;
                                }
                                if ((effectiveDrawMode != 0u || canAutoPromoteTexMask) && isBuiltInInvisibleTexture(bucketTex))
                                {
                                    continue;
                                }
                                if (bucketTex != nullptr &&
                                    !firedodoIsWorldTexSrvSlot(sb.cachedTexSlot) &&
                                    sb.cachedTexSlot != 2u)
                                {
                                    multiSubOk = false;
                                    break;
                                }
                                U64 sbKey = 0u;
                                U32 sbTgt = 0u;
                                bool sbFull = false;
                                if (!inspectTexForFastDesc(bucketTex, sb.cachedTexSlot, false, sbKey, sbTgt, sbFull))
                                {
                                    multiSubOk = false;
                                    break;
                                }
                                U32 bucketDrawMode = effectiveDrawMode;
                                float bucketAlphaCutoff = resolvedAlphaCutoff;
                                const bool sbMasked = sb.cachedIsAlphaMasked || texSlotIsMasked(sb.cachedTexSlot);
                                if ((bucketDrawMode == 0u || bucketDrawMode == 2u) &&
                                    canPromoteBomSolidBodyMask &&
                                    isBomBakedBodyMaskTex(bucketTex) &&
                                    (sbMasked ||
                                     (isCoreSolidBomBodyTex(bucketTex) &&
                                      sb.cachedTexSlot > 2u &&
                                      !texSlotIsFullyTransparent(sb.cachedTexSlot) &&
                                      texSlotHasAlphaChannel(sb.cachedTexSlot, bucketTex))))
                                {
                                    bucketDrawMode = 1u;
                                    bucketAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
                                }
                                else if (bucketDrawMode == 2u &&
                                         canPromoteBomSolidBodyMask &&
                                         isBomBakedBodyMaskTex(bucketTex) &&
                                         sb.cachedTexSlot > 2u &&
                                         !texSlotIsFullyTransparent(sb.cachedTexSlot) &&
                                         !texSlotHasAlphaChannel(sb.cachedTexSlot, bucketTex))
                                {
                                    bucketDrawMode = 0u;
                                    bucketAlphaCutoff = 0.0f;
                                }
                                else if (bucketDrawMode == 0u)
                                {
                                    if (canAutoPromoteTexMask && sbMasked)
                                    {
                                        if (isAvatarAttachmentOrRigged && !isBomBakedBodyMaskTex(bucketTex))
                                        {
                                            bucketDrawMode = 2u;
                                            bucketAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                                        }
                                        else
                                        {
                                            bucketDrawMode = 1u;
                                            bucketAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                                        }
                                    }
                                    else if (canPromoteBlinnAlphaBlend &&
                                             texSlotHasAlphaChannel(sb.cachedTexSlot, bucketTex))
                                    {
                                        bucketDrawMode = 2u;
                                        bucketAlphaCutoff = 0.01f;
                                    }
                                }
                                else if (canDemoteOpaqueBc1Alpha &&
                                         alphaDrawIsSolid(bucketDrawMode, bucketAlphaCutoff, sb.cachedTexSlot, bucketTex))
                                {
                                    bucketDrawMode = 0u;
                                    bucketAlphaCutoff = 0.0f;
                                }
                                if (sb.cachedTexSlot == 2u && bucketDrawMode == 1u)
                                {
                                    bucketDrawMode = 0u;
                                    bucketAlphaCutoff = 0.0f;
                                }
                                FastDrawSubBatchDesc fsub{};
                                fsub.textureListIndex = sb.textureListIndex;
                                fsub.firstIndexInSlice = sb.firstIndexInSlice;
                                fsub.indexCount = sb.indexCount;
                                fsub.texPtr = bucketTex;
                                fsub.texSlot = sb.cachedTexSlot;
                                fsub.texKey = sbKey;
                                fsub.texTargetExt = sbTgt;
                                fsub.basePipelineKind = preTexBaseDrawMode;
                                fsub.baseAlphaCutoff = preTexBaseAlphaCutoff;
                                fsub.pipelineKind = bucketDrawMode;
                                fsub.alphaCutoff = bucketAlphaCutoff;
                                fsub.localCenterOffset = sb.localCenterOffset;
                                fsub.subMinE = sb.subMinE;
                                fsub.subMaxE = sb.subMaxE;
                                fastSubs[fastSubCount++] = fsub;
                                anySubWarmup = anySubWarmup || !sbFull;
                                maxSubTargetExt = std::max(maxSubTargetExt, sbTgt);
                            }
                        }
                        if (multiSubOk && fastSubCount > 0u)
                        {
                            const float shx = sliceHalfExtents[0];
                            const float shy = sliceHalfExtents[1];
                            const float shz = sliceHalfExtents[2];
                            const float sliceWorldRad = std::max(0.15f, std::sqrt(shx * shx + shy * shy + shz * shz));
                            FastDrawInfoSliceDesc desc{};
                            desc.info = info;
                            desc.vb = vb;
                            desc.vboSerial = vboSerial;
                            desc.vboEpoch = vboEpoch;
                            desc.arenaGeneration = sStaticArenaGeneration;
                            desc.dxrRangeRevision = cachedSlice.dxrRangeRevision;
                            desc.vStart = info->mStart;
                            desc.vEnd = info->mEnd;
                            desc.vCount = vCount;
                            desc.iOffset = iOffset;
                            desc.iCount = iCount;
                            desc.emittedIndexCount = cachedSlice.emittedIndexCount;
                            desc.passDrawMode = drawMode;
                            desc.passPoolType = poolType;
                            desc.gltfMatPtr = nullptr;
                            desc.legacyMatPtr = info->mMaterial.get();
                            desc.primaryTexPtr = primaryTex;
                            desc.normalTexPtr = normTexPtr;
                            desc.ormTexPtr = ormTexPtr;
                            desc.emissiveTexPtr = nullptr;
                            desc.hadTexMat = (texMat != nullptr);
                            desc.hasGltfBaseUvXform = hasGltfBaseColorTransform;
                            desc.gltfBaseUvParams = {
                                gltfBaseScaleU,
                                gltfBaseScaleV,
                                gltfBaseRot,
                                gltfBaseOffsetU,
                                gltfBaseOffsetV};
                            desc.gltfStateHash = computeFastDrawMatStateHash(info);
                            desc.bump = info->mBump;
                            desc.shiny = info->mShiny;
                            desc.fullbright = info->mFullbright;
                            desc.hasGlow = effectiveHasGlow;
                            desc.blendFuncSrc = static_cast<std::uint8_t>(info->mBlendFuncSrc);
                            desc.blendFuncDst = static_cast<std::uint8_t>(info->mBlendFuncDst);
                            desc.blendMode = drawBlendMode;
                            desc.infoAlphaMaskCutoff = info->mAlphaMaskCutoff;
                            desc.texSlot = fastSubs[0].texSlot;
                            desc.normalSlot = normalTexSlot;
                            desc.ormSlot = ormTexSlot;
                            desc.emissiveSlot = emissiveTexSlot;
                            desc.texKey = fastSubs[0].texKey;
                            desc.normalKey = normKey;
                            desc.ormKey = ormKey;
                            desc.emissiveKey = emKey;
                            desc.texTargetExt = fastSubs[0].texTargetExt;
                            desc.normalTargetExt = normTgt;
                            desc.ormTargetExt = ormTgt;
                            desc.emissiveTargetExt = emTgt;
                            desc.screenGoalDim = pbrQualityGoalDim;
                            desc.worldRadius = sliceWorldRad;
                            desc.primaryMinVsize = static_cast<float>(maxSubTargetExt) * static_cast<float>(maxSubTargetExt);
                            desc.secondaryMinVsize = pbrMinVsize;
                            desc.texSlotCommitEpoch = nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
                            desc.lastTexPollFrame = frameNum;
                            desc.warmupPending = !(normFull && ormFull && emFull) || anySubWarmup;
                            desc.requiresPrimaryAlpha = requiresPrimaryAlpha;
                            desc.isPbrMatDraw = false;
                            desc.canPromoteBlinnAlpha = canPromoteBlinnAlphaBlend;
                            desc.canAutoPromoteMask = canAutoPromoteTexMask && (!isAvatarAttachmentOrRigged || isPrimaryBomBakedBodyTex);
                            desc.canDemoteOpaqueBc1Alpha = canDemoteOpaqueBc1Alpha;
                            desc.autoMaskCutoff = autoMaskCutoff;
                            desc.localObjId = localObjId;
                            desc.ownerAvatarLocalId = ownerAvatarLocalId;
                            desc.arenaBaseVert = cachedSlice.arenaBaseVert;
                            desc.arenaFirstIdx = cachedSlice.arenaFirstIdx;
                            desc.usesModelOrigin = cachedSlice.usesModelOrigin;
                            desc.refOrigin = cachedSlice.refOrigin;
                            desc.localCenterOffset = cachedSlice.localCenterOffset;
                            desc.localMinE = cachedSlice.localMinE;
                            desc.localMaxE = cachedSlice.localMaxE;
                            desc.checkSingleSidedDet = false;
                            desc.doubleSidedMaterialOrTree =
                                (info->mGLTFMaterial.notNull() && info->mGLTFMaterial->mDoubleSided) ||
                                (poolType == LLDrawPool::POOL_TREE);
                            desc.geomFurShell = cachedSlice.cachedGeomFurShell;
                            desc.geomFurShellTier = cachedSlice.cachedGeomFurShellTier;
                            desc.furShellCollapse = cachedSlice.cachedFurShellCollapse;
                            desc.baseMatFlags = matFlags & ~kPbrSingleSidedBlend;
                            desc.basePipelineKind = preTexBaseDrawMode;
                            desc.baseAlphaCutoff = preTexBaseAlphaCutoff;
                            desc.pipelineKind = effectiveDrawMode;
                            desc.baseColor = baseCol;
                            desc.materialParams = {roughness, metallic, emissive, 0.0f};
                            desc.pbrEmissiveRgb = pbrEmissiveRgb;
                            desc.texCoordScaleBias = {
                                normScaleU,
                                normScaleV,
                                resolvedAlphaCutoff,
                                (effectiveDrawMode == 2u) ? 1.0f : 0.0f};
                            desc.hasMultiTexSubBatches = true;
                            desc.numTextureListExpected = numTexList;
                            desc.subBatchCount = fastSubCount;
                            desc.subBatches = fastSubs;
                            desc.sliceCacheKey = sliceCacheKey;
                            desc.velocityBaseKey64 = drawVelocitySliceBaseId;
                            desc.velocityKey = (drawVelocitySliceBaseId != 0u)
                                ? makeDrawVelocityKey(drawVelocitySliceBaseId, 0u, 1u)
                                : 0u;
                            desc.lastUsedFrame = frameNum;
                            storeFastDrawInfoDesc(desc);
                        }
                    }
                }
                else if (anyCachedSubBatchSkippedUnloadedTex)
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasUnreadyTextures = true;
                        sBakeRedirect.hasIncompleteBake = true;
                    }
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                }
                return;
            }

            const U32 slicePrimaryFallbackSlot = (info->mGLTFMaterial.notNull() && primaryTex == nullptr) ? 0u : 2u;
            U32 resolvedTexSlot = (primarySlotStillValid &&
                                   firedodoIsWorldTexSrvSlot(cachedSlice.cachedTexSlot))
                ? cachedSlice.cachedTexSlot
                : resolveWorldTextureSrvSlot(
                      primaryTex, slicePrimaryFallbackSlot, false, pbrQualityGoalDim, false, requiresPrimaryAlpha);
            if (firedodoIsWorldTexSrvSlot(resolvedTexSlot))
            {
                touchWorldTexSlotFrame(resolvedTexSlot);
                cachedSlice.cachedIsFullyTransparent = texSlotIsFullyTransparent(resolvedTexSlot);
                cachedSlice.cachedIsAlphaMasked = texSlotIsMasked(resolvedTexSlot);
            }
            else
            {
                cachedSlice.cachedIsFullyTransparent = false;
                cachedSlice.cachedIsAlphaMasked = false;
            }
            cachedSlice.cachedTexSlot = resolvedTexSlot;
            if (primaryTex != nullptr && !isSlotFullResEnough(resolvedTexSlot, primaryTex))
            {
                boostUnloadedTex(primaryTex);
                if (sBakeRedirect.active && !isBuiltInInvisibleTexture(primaryTex))
                {
                    const U32 wiBake = firedodoWorldTexSrvSlotToPoolIdx(resolvedTexSlot);
                    const U32 srcExtBake = (wiBake < kDirectNativeWorldTexSlotCount)
                        ? nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wiBake].load(std::memory_order_relaxed)
                        : 0u;
                    const U32 fullExtBake = static_cast<U32>(std::max<S32>(primaryTex->getFullWidth(), primaryTex->getFullHeight()));
                    if (!firedodoIsWorldTexSrvSlot(resolvedTexSlot) ||
                        fullExtBake == 0u ||
                        (srcExtBake < std::min<U32>(kBakeTextureMinExtent, fullExtBake) &&
                         !acceptSettledLowResBakeTexture(primaryTex, srcExtBake, frameNum))) // Round 26
                    {
                        sBakeRedirect.hasUnreadyTextures = true;
                        noteBakeTextureWait(primaryTex, resolvedTexSlot, "slice-low-res");
                    }
                }
            }
            auto tryStoreSingleTexFastDesc = [&]() {
                if (!inStaticArena ||
                    activeHarvestIsParticle ||
                    (effectiveHasGlow && !hasGlowHint) ||
                    showDebugAlpha ||
                    isFailedFetchedGltf ||
                    cachedSlice.emittedIndexCount < 3u ||
                    isRiggedPass ||
                    isRiggedDraw ||
                    hasRiggedSkin ||
                    overrideTex != nullptr ||
                    fallbackFaceColor != nullptr ||
                    hasHiddenVerts ||
                    vboSerial == 0u ||
                    callerObjLocalId != 0u ||
                    info->mTextureList.size() > 1u ||
                    tracedPbrFace != nullptr)
                {
                    return;
                }
                LLViewerTexture* normTexPtr = info->mGLTFMaterial.notNull()
                    ? peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture)
                    : info->mNormalMap.get();
                LLViewerTexture* ormTexPtr = info->mGLTFMaterial.notNull()
                    ? peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture)
                    : info->mSpecularMap.get();
                LLViewerTexture* emTexPtr = info->mGLTFMaterial.notNull()
                    ? peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture)
                    : nullptr;
                const bool allAuthoredPbrTexPtrsBound =
                    info->mGLTFMaterial.isNull() ||
                    ((info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].isNull() || primaryTex != nullptr) &&
                     (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].isNull() || normTexPtr != nullptr) &&
                     (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].isNull() || ormTexPtr != nullptr) &&
                     (info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].isNull() || emTexPtr != nullptr));
                U64 primKey = 0u, normKey = 0u, ormKey = 0u, emKey = 0u;
                U32 primTgt = 0u, normTgt = 0u, ormTgt = 0u, emTgt = 0u;
                bool primFull = false, normFull = false, ormFull = false, emFull = false;
                if (allAuthoredPbrTexPtrsBound &&
                    inspectTexForFastDesc(primaryTex, resolvedTexSlot, false, primKey, primTgt, primFull) &&
                    inspectTexForFastDesc(normTexPtr, normalTexSlot, true, normKey, normTgt, normFull) &&
                    inspectTexForFastDesc(ormTexPtr, ormTexSlot, false, ormKey, ormTgt, ormFull) &&
                    inspectTexForFastDesc(emTexPtr, emissiveTexSlot, false, emKey, emTgt, emFull))
                {
                    const float shx = sliceHalfExtents[0];
                    const float shy = sliceHalfExtents[1];
                    const float shz = sliceHalfExtents[2];
                    const float sliceWorldRad = std::max(0.15f, std::sqrt(shx * shx + shy * shy + shz * shz));
                    FastDrawInfoSliceDesc desc{};
                    desc.info = info;
                    desc.vb = vb;
                    desc.vboSerial = vboSerial;
                    desc.vboEpoch = vboEpoch;
                    desc.arenaGeneration = sStaticArenaGeneration;
                    desc.dxrRangeRevision = cachedSlice.dxrRangeRevision;
                    desc.vStart = info->mStart;
                    desc.vEnd = info->mEnd;
                    desc.vCount = vCount;
                    desc.iOffset = iOffset;
                    desc.iCount = iCount;
                    desc.emittedIndexCount = cachedSlice.emittedIndexCount;
                    desc.passDrawMode = drawMode;
                    desc.passPoolType = poolType;
                    desc.gltfMatPtr = info->mGLTFMaterial.get();
                    desc.legacyMatPtr = info->mMaterial.get();
                    desc.primaryTexPtr = primaryTex;
                    desc.normalTexPtr = normTexPtr;
                    desc.ormTexPtr = ormTexPtr;
                    desc.emissiveTexPtr = emTexPtr;
                    desc.hadTexMat = (texMat != nullptr);
                    desc.hasGltfBaseUvXform = hasGltfBaseColorTransform;
                    desc.gltfBaseUvParams = {
                        gltfBaseScaleU,
                        gltfBaseScaleV,
                        gltfBaseRot,
                        gltfBaseOffsetU,
                        gltfBaseOffsetV};
                    desc.gltfStateHash = computeFastDrawMatStateHash(info);
                    desc.bump = info->mBump;
                    desc.shiny = info->mShiny;
                    desc.fullbright = info->mFullbright;
                    desc.hasGlow = effectiveHasGlow;
                    desc.blendFuncSrc = static_cast<std::uint8_t>(info->mBlendFuncSrc);
                    desc.blendFuncDst = static_cast<std::uint8_t>(info->mBlendFuncDst);
                    desc.blendMode = drawBlendMode;
                    desc.infoAlphaMaskCutoff = info->mAlphaMaskCutoff;
                    desc.texSlot = resolvedTexSlot;
                    desc.normalSlot = normalTexSlot;
                    desc.ormSlot = ormTexSlot;
                    desc.emissiveSlot = emissiveTexSlot;
                    desc.texKey = primKey;
                    desc.normalKey = normKey;
                    desc.ormKey = ormKey;
                    desc.emissiveKey = emKey;
                    desc.texTargetExt = primTgt;
                    desc.normalTargetExt = normTgt;
                    desc.ormTargetExt = ormTgt;
                    desc.emissiveTargetExt = emTgt;
                    desc.screenGoalDim = pbrQualityGoalDim;
                    desc.worldRadius = sliceWorldRad;
                    desc.primaryMinVsize = static_cast<float>(primTgt) * static_cast<float>(primTgt);
                    desc.secondaryMinVsize = pbrMinVsize;
                    desc.texSlotCommitEpoch = nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
                    desc.lastTexPollFrame = frameNum;
                    desc.warmupPending = !(primFull && normFull && ormFull && emFull);
                    desc.requiresPrimaryAlpha = requiresPrimaryAlpha;
                    desc.isPbrMatDraw = isPbrMatDraw;
                    desc.canPromoteBlinnAlpha = canPromoteBlinnAlphaBlend;
                    desc.canAutoPromoteMask = canAutoPromoteTexMask && (!isAvatarAttachmentOrRigged || isPrimaryBomBakedBodyTex);
                    desc.canDemoteOpaqueBc1Alpha = canDemoteOpaqueBc1Alpha;
                    desc.autoMaskCutoff = autoMaskCutoff;
                    desc.localObjId = localObjId;
                    desc.ownerAvatarLocalId = ownerAvatarLocalId;
                    desc.arenaBaseVert = cachedSlice.arenaBaseVert;
                    desc.arenaFirstIdx = cachedSlice.arenaFirstIdx;
                    desc.usesModelOrigin = cachedSlice.usesModelOrigin;
                    desc.refOrigin = cachedSlice.refOrigin;
                    desc.localCenterOffset = cachedSlice.localCenterOffset;
                    desc.localMinE = cachedSlice.localMinE;
                    desc.localMaxE = cachedSlice.localMaxE;
                    desc.checkSingleSidedDet =
                        info->mGLTFMaterial.notNull() &&
                        info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND &&
                        !info->mGLTFMaterial->mDoubleSided;
                    desc.doubleSidedMaterialOrTree =
                        (info->mGLTFMaterial.notNull() && info->mGLTFMaterial->mDoubleSided) ||
                        (poolType == LLDrawPool::POOL_TREE);
                    desc.geomFurShell = cachedSlice.cachedGeomFurShell;
                    desc.geomFurShellTier = cachedSlice.cachedGeomFurShellTier;
                    desc.furShellCollapse = cachedSlice.cachedFurShellCollapse;
                    desc.baseMatFlags = matFlags & ~kPbrSingleSidedBlend;
                    desc.basePipelineKind = preTexBaseDrawMode;
                    desc.baseAlphaCutoff = preTexBaseAlphaCutoff;
                    desc.pipelineKind = effectiveDrawMode;
                    desc.baseColor = baseCol;
                    desc.materialParams = {roughness, metallic, emissive, 0.0f};
                    desc.pbrEmissiveRgb = pbrEmissiveRgb;
                    desc.texCoordScaleBias = {
                        normScaleU,
                        normScaleV,
                        resolvedAlphaCutoff,
                        (effectiveDrawMode == 2u) ? 1.0f : 0.0f};
                    desc.hasPbrRoleUvPair = pbrRoleUvPair.has_value();
                    if (pbrRoleUvPair)
                    {
                        desc.pbrRoleUvPair = *pbrRoleUvPair;
                    }
                    desc.sliceCacheKey = sliceCacheKey;
                    desc.velocityKey = (drawVelocitySliceBaseId != 0u)
                        ? makeDrawVelocityKey(drawVelocitySliceBaseId, 0u, 0u)
                        : 0u;
                    desc.lastUsedFrame = frameNum;
                    storeFastDrawInfoDesc(desc);
                }
            };
            if (!debugAlphaForDraw &&
                !cachedSlice.isPbrSurface &&
                (effectiveDrawMode != 0u || canAutoPromoteTexMask) &&
                isBuiltInInvisibleTexture(primaryTex))
            {
                tryStoreSingleTexFastDesc();
                markVbRangeIntentionallySkipped();
                return;
            }
            if (!debugAlphaForDraw &&
                !cachedSlice.isPbrSurface &&
                !blendIgnoresSrcAlpha &&
                effectiveDrawMode != 0u &&
                (cachedSlice.cachedIsFullyTransparent || texSlotIsFullyTransparent(resolvedTexSlot)))
            {
                tryStoreSingleTexFastDesc();
                markVbRangeIntentionallySkipped();
                return;
            }
            if (!cacheOnly && primaryTex != nullptr &&
                (effectiveDrawMode == 1u || effectiveDrawMode == 2u || isFoliageDrawPool ||
                 canAutoPromoteTexMask || canPromoteBlinnAlphaBlend || activeHarvestIsParticle))
            {
                markAndBoostVisibleAlphaOrMaskTex(primaryTex, 0u, resolvedTexSlot);
            }
            if (activeHarvestIsParticle && primaryTex != nullptr && (resolvedTexSlot == 2u || resolvedTexSlot == 0u))
            {
                boostUnloadedTex(primaryTex);
                resolvedTexSlot = ensureSoftParticleFallbackSlot();
            }
            const bool isSelfRiggedCached = isRiggedDraw && resolvedAvatar && resolvedAvatar->isSelf();
            if (!cacheOnly && primaryTex != nullptr && resolvedTexSlot == 2u && skipUnloadedTextureDraw)
            {
                boostUnloadedTex(primaryTex);
                if (isSelfRiggedCached)
                {
                    noteAndBoostSelfAvatarTex(primaryTex);
                    resolvedTexSlot = 0u;
                    effectiveDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                    resolvedAlphaCutoff = 0.0f;
                }
                else
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasUnreadyTextures = true;
                        noteBakeTextureWait(primaryTex, resolvedTexSlot, "slice-unloaded");
                        sBakeRedirect.hasIncompleteBake = true;
                    }
                    if (isRiggedDraw)
                    {
                        sLastRiggedDrawDroppedByArenaOrBudget = true;
                        noteIncompleteRiggedDraw();
                    }
                    tryStoreSingleTexFastDesc();
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    return;
                }
            }
            const bool slotMasked = cachedSlice.cachedIsAlphaMasked || texSlotIsMasked(resolvedTexSlot);
            if ((effectiveDrawMode == 0u || effectiveDrawMode == 2u) &&
                canPromoteBomSolidBodyMask &&
                isPrimaryBomBakedBodyTex &&
                (slotMasked ||
                 (isPrimaryCoreSolidBomBodyTex &&
                  resolvedTexSlot > 2u &&
                  !texSlotIsFullyTransparent(resolvedTexSlot) &&
                  texSlotHasAlphaChannel(resolvedTexSlot, primaryTex))))
            {
                effectiveDrawMode = 1u;
                resolvedAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
            }
            else if (effectiveDrawMode == 2u &&
                     canPromoteBomSolidBodyMask &&
                     isPrimaryBomBakedBodyTex &&
                     resolvedTexSlot > 2u &&
                     !texSlotIsFullyTransparent(resolvedTexSlot) &&
                     !texSlotHasAlphaChannel(resolvedTexSlot, primaryTex))
            {
                effectiveDrawMode = 0u;
                resolvedAlphaCutoff = 0.0f;
            }
            else if (effectiveDrawMode == 0u)
            {
                if (canAutoPromoteTexMask && slotMasked)
                {
                    if (isAvatarAttachmentOrRigged && !isPrimaryBomBakedBodyTex)
                    {
                        effectiveDrawMode = 2u;
                        resolvedAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                    }
                    else
                    {
                        effectiveDrawMode = 1u;
                        resolvedAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                    }
                }
                else if (canPromoteBlinnAlphaBlend &&
                         texSlotHasAlphaChannel(resolvedTexSlot, primaryTex))
                {
                    effectiveDrawMode = 2u;
                    resolvedAlphaCutoff = 0.01f;
                }
            }
            else if (canDemoteOpaqueBc1Alpha &&
                     alphaDrawIsSolid(effectiveDrawMode, resolvedAlphaCutoff, resolvedTexSlot, primaryTex))
            {
                effectiveDrawMode = 0u;
                resolvedAlphaCutoff = 0.0f;
            }
            if ((resolvedTexSlot == 2u || resolvedTexSlot == 0u) &&
                !allowUntexturedGlassBlend &&
                ((effectiveDrawMode == 1u && (info->mGLTFMaterial.isNull() || primaryTex != nullptr)) ||
                 (isRiggedDraw && effectiveDrawMode == 2u && primaryTex != nullptr) ||
                 (isRiggedDraw && poolType == LLDrawPool::POOL_ALPHA && primaryTex != nullptr)))
            {
                if (!cacheOnly && primaryTex != nullptr)
                {
                    boostUnloadedTex(primaryTex);
                    if (isSelfRiggedCached)
                    {
                        noteAndBoostSelfAvatarTex(primaryTex);
                        resolvedTexSlot = 0u;
                        effectiveDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                        resolvedAlphaCutoff = 0.0f;
                    }
                    else
                    {
                        if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasUnreadyTextures = true;
                            noteBakeTextureWait(primaryTex, resolvedTexSlot, "slice-fallback");
                            sBakeRedirect.hasIncompleteBake = true;
                        }
                        if (isRiggedDraw)
                        {
                            sLastRiggedDrawDroppedByArenaOrBudget = true;
                            noteIncompleteRiggedDraw();
                        }
                        tryStoreSingleTexFastDesc();
                        markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                        return;
                    }
                }
                else
                {
                    effectiveDrawMode = 0u;
                    resolvedAlphaCutoff = 0.0f;
                }
            }
            cachedSlice.cachedPipelineKind = effectiveDrawMode;
            cachedSlice.cachedAlphaCutoff = resolvedAlphaCutoff;
            if (cacheOnly)
            {
                return;
            }
            if (cachedSlice.emittedIndexCount >= 3u &&
                (inStaticArena ||
                 (plannedDynVerts + vCount <= kMaxDirectNativeSceneVertices &&
                  plannedDynIndices + cachedSlice.emittedIndexCount <= kMaxDirectNativeSceneIndices)) &&
                staticIndicesEmitted + cachedSlice.emittedIndexCount <= kMaxDirectNativeStaticIndices)
            {
                S32 outBaseVertCached = 0;
                U32 outFirstIdxCached = 0u;
                if (inStaticArena)
                {
                    outBaseVertCached = cachedSlice.arenaBaseVert;
                    outFirstIdxCached = cachedSlice.arenaFirstIdx;
                }
                else
                {
                    if (sBakeRedirect.active && cachedSlice.localVerts.size() >= vCount)
                    {
                        const U32 bakeBaseV = static_cast<U32>(impostorBakeVerts.size());
                        const U32 bakeFirstI = static_cast<U32>(impostorBakeIndices.size());
                        impostorBakeVerts.insert(
                            impostorBakeVerts.end(),
                            cachedSlice.localVerts.begin(),
                            cachedSlice.localVerts.begin() + vCount);
                        impostorBakeIndices.insert(
                            impostorBakeIndices.end(),
                            cachedSlice.localIndices.begin(),
                            cachedSlice.localIndices.begin() + cachedSlice.emittedIndexCount);
                        sBakeRedirect.hasDynOverride = true;
                        sBakeRedirect.overrideBaseVert = static_cast<S32>(bakeBaseV);
                        sBakeRedirect.overrideFirstIdx = bakeFirstI;
                    }
                    if (!sBakeRedirect.suppressMainScene)
                    {
                        const U32 dynBaseV = static_cast<U32>(plannedDynVerts);
                        outBaseVertCached = static_cast<S32>(dynBaseV);
                        outFirstIdxCached = static_cast<U32>(plannedDynIndices);
                        plannedDynVerts += vCount;
                        plannedDynIndices += cachedSlice.emittedIndexCount;
                        queueDirectDynamicPackJob(
                            cachedSlice,
                            cachedSlice.localVerts.data(),
                            vCount,
                            dynBaseV,
                            cachedSlice.localIndices.data(),
                            cachedSlice.emittedIndexCount,
                            outFirstIdxCached);
                    }
                }

                const bool singleHasPositiveScale = [&]() noexcept -> bool {
                    if (!info->mModelMatrix) return true;
                    const F32* mm = &info->mModelMatrix->mMatrix[0][0];
                    const float det3x3 =
                        mm[0] * (mm[5] * mm[10] - mm[6] * mm[9]) -
                        mm[1] * (mm[4] * mm[10] - mm[6] * mm[8]) +
                        mm[2] * (mm[4] * mm[9] - mm[5] * mm[8]);
                    return std::isfinite(det3x3) && det3x3 > 0.0f;
                }();
                D3D12NativeMeshDrawItem draw{};
                draw.drawId = localObjId;
                draw.firstIndex = outFirstIdxCached;
                draw.indexCount = cachedSlice.emittedIndexCount;
                draw.baseVertex = outBaseVertCached;
                if (inStaticArena && effectiveDrawMode == 0u && cachedSlice.arenaShadowIdxCount >= 3u)
                {
                    draw.shadowFirstIndex = cachedSlice.arenaShadowFirstIdx;
                    draw.shadowIndexCount = cachedSlice.arenaShadowIdxCount;
                }
                draw.opaqueDoubleSidedOrMirrored =
                    firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                        (info->mGLTFMaterial.notNull() && info->mGLTFMaterial->mDoubleSided) ||
                            (poolType == LLDrawPool::POOL_TREE),
                        singleHasPositiveScale,
                        isRiggedDraw || hasRiggedSkin);
                draw.dxrSliceSourceVbo = cachedSlice.vboSerial;
                draw.dxrSliceRevision = inStaticArena ? cachedSlice.dxrRangeRevision : 0u;
                draw.dxrSliceVertexCount = cachedSlice.vCount;
                draw.textureSlot = resolvedTexSlot;
                draw.normalTextureSlot = normalTexSlot;
                draw.ormTextureSlot = ormTexSlot;
                draw.emissiveTextureSlot = emissiveTexSlot;
                draw.materialFlags = matFlags;
                draw.pipelineKind = effectiveDrawMode;
                draw.isWater = (effectiveDrawMode == 3u);
                draw.useStaticArena = inStaticArena;
                draw.isDynamicShadowCaster = batchDynamicCaster;
                draw.staticWorldTransformHash = sliceWorldTransformHash;
                draw.hasLocalCenter = true;
                draw.localCenter = cachedSlice.localCenterOffset;
                draw.worldHalfExtents = sliceHalfExtents;
                draw.worldMatrixCamRel = sliceWorldMatCamRel;
                draw.baseColor = baseCol;
                draw.materialParams = {roughness, metallic, emissive, 0.0f};
                draw.texCoordScaleBias = {
                    normScaleU,
                    normScaleV,
                    resolvedAlphaCutoff,
                    (effectiveDrawMode == 2u) ? 1.0f : 0.0f};
                appendOrdinaryDraw(draw);
                if (drawInfoGeomFurQueried && draw.isFurShell && !cachedSlice.cachedGeomFurShell)
                {
                    cachedSlice.cachedGeomFurShell = true;
                    cachedSlice.cachedGeomFurShellTier = drawInfoGeomFur.tier;
                    cachedSlice.cachedFurShellCollapse = drawInfoGeomFurCollapse;
                }
                if (effectiveDrawMode == 3u)
                {
                    ++waterDrawsEmitted;
                }
                staticVertsEmitted += vCount;
                staticIndicesEmitted += cachedSlice.emittedIndexCount;
                ++staticDrawsEmitted;
                renderedDrawKeys.insert(drawKey);
                markVbRangeRendered(vb, vStart, info->mEnd, sliceCacheKey);
                if (sBakeRedirect.active && vb != nullptr)
                {
                    noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
                }
                tryStoreSingleTexFastDesc();
            }
            return;
        }

        if (cacheOnly)
        {
            return;
        }

        const bool skipUnloadedTextureDraw =
            !activeHarvestIsParticle &&
            !allowUntexturedGlassBlend &&
            (poolType == LLDrawPool::POOL_TREE ||
             poolType == LLDrawPool::POOL_GRASS ||
             (effectiveDrawMode == 2u && !isRiggedDraw && !hasRiggedSkin));
        auto boostUnloadedTexUncached = [&](LLViewerTexture* tex) {
            if (!tex) return;
            refreshWorldTextureStats(tex, pbrMinVsize);
        };

        const U32 primaryFallbackSlot = (isRiggedDraw || (info->mGLTFMaterial.notNull() && primaryTex == nullptr)) ? 0u : 2u;
        const U64 curSkinHash = info->mSkinInfo.notNull() ? info->mSkinInfo->mHash : 0u;
        std::uint64_t riggedSliceKey = 0u;
        D3D12CachedRiggedSlice* preFetchedRiggedSlice = nullptr;
        const bool isEligibleRiggedCacheSlice =
            hasRiggedSkin && (weightBase != nullptr || vbColdEvicted) && skinPaletteCount > 0u;
        if (isEligibleRiggedCacheSlice)
        {
            const U32 riggedVariantSalt =
                (info->mGLTFMaterial.notNull() ? 1u : 0u) |
                (vertexColorAlphaIsTransparency ? 2u : 0u) |
                (hasHiddenVerts ? 16u : 0u) |
                (forceCleanUnlitNormals ? 32u : 0u) |
                (isFailedFetchedGltf ? 64u : 0u);
            riggedSliceKey = computeStaticVboSliceKey(
                vb,
                vboSerial,
                0u,
                vStart,
                vCount,
                iOffset,
                iCount,
                hasMapTexIndex ? numTexList : 0u,
                0u,
                riggedVariantSalt);
            riggedSliceKey = (riggedSliceKey ^ curSkinHash) * 1099511628211ULL;
            riggedSliceKey = (riggedSliceKey ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(resolvedAvatar))) * 1099511628211ULL;
            // Bug 1C fix: Read-only lookup first; NEVER insert empty placeholder entries into
            // sRiggedSliceCache before tryConsumeOrEnqueueSlice / upload admission succeeds.
            auto itPreRig = sRiggedSliceCache.find(riggedSliceKey);
            if (itPreRig != sRiggedSliceCache.end())
            {
                preFetchedRiggedSlice = &itPreRig->second;
                preFetchedRiggedSlice->lastUsedFrame = frameNum;
                if (!sBakeRedirect.active)
                {
                    preFetchedRiggedSlice->lastLive3DFrame = frameNum;
                }
                if (resolvedAvatar && resolvedAvatar->isSelf())
                {
                    preFetchedRiggedSlice->isSelfOwner = true;
                }
                noteRiggedSliceOwner(ownerAvatarLocalId, riggedSliceKey, *preFetchedRiggedSlice);
            }
        }
        const bool requiresRiggedOrUncachedAlpha = (effectiveDrawMode == 1u || effectiveDrawMode == 2u);
        auto isRiggedWorldSlotStillLiveForTex = [&](LLViewerTexture* texObj, U32 slotIdx, bool isNormalRole = false) noexcept -> bool {
            if (!firedodoIsWorldTexSrvSlot(slotIdx)) return false;
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
            if (!texObj || isSelectedWorldMedia(texObj) || wi >= kDirectNativeWorldTexSlotCount) return false;
            const U64 expectedKey = (texObj->getNativeCopyTextureResource() != 0u)
                ? texObj->getNativeCopyTextureResource()
                : static_cast<U64>(reinterpret_cast<std::uintptr_t>(texObj));
            auto& stCheck = nativeCutoverState();
            if (stCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey)
            {
                return false;
            }
            if (!isNormalRole &&
                stCheck.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
            {
                return false;
            }
            harvestedTextureKeys.note(slotIdx, expectedKey);
            const U32 goalExt = (texResolverPtr->activeDrawScreenGoalDim != 0u) ? texResolverPtr->activeDrawScreenGoalDim : kDirectNativeWorldTexDim;
            refreshWorldTextureStats(
                texObj,
                static_cast<float>(goalExt) * static_cast<float>(goalExt),
                slotIdx);
            touchWorldTextureSlotForKey(wi, expectedKey);
            if (resolvedAvatar && resolvedAvatar->isSelf())
            {
                noteAndBoostSelfAvatarTex(texObj);
            }
            return true;
        };
        auto noteRiggedBakeTexReadiness = [&](LLViewerTexture* texObj, U32 slotIdx) noexcept {
            if (!sBakeRedirect.active || !texObj || isBuiltInInvisibleTexture(texObj)) return;
            if (!firedodoIsWorldTexSrvSlot(slotIdx))
            {
                sBakeRedirect.hasUnreadyTextures = true;
                noteBakeTextureWait(texObj, slotIdx, "rig-not-resident");
                return;
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
            const U32 srcExt = (wi < kDirectNativeWorldTexSlotCount)
                ? nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed)
                : 0u;
            const U32 fullExt = static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()));
            if (fullExt == 0u ||
                (srcExt < std::min<U32>(kBakeTextureMinExtent, fullExt) &&
                 !acceptSettledLowResBakeTexture(texObj, srcExt, frameNum))) // Round 26
            {
                sBakeRedirect.hasUnreadyTextures = true;
                noteBakeTextureWait(texObj, slotIdx, "rig-low-res");
            }
        };
        auto isCachedRiggedTexSlotValid = [&](LLViewerTexture* texObj, U32 slotIdx, bool isNormalRole = false) noexcept -> bool {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
            if (!texObj || isSelectedWorldMedia(texObj) || wi >= kDirectNativeWorldTexSlotCount) return false;
            const U64 expectedKey = (texObj->getNativeCopyTextureResource() != 0u)
                ? texObj->getNativeCopyTextureResource()
                : static_cast<U64>(reinterpret_cast<std::uintptr_t>(texObj));
            auto& stCheck = nativeCutoverState();
            if (stCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey)
            {
                return false;
            }
            if (!isNormalRole &&
                stCheck.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
            {
                return false;
            }
            const U32 srcExt = stCheck.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
            harvestedTextureKeys.note(slotIdx, expectedKey);
            const U32 goalExt = (texResolverPtr->activeDrawScreenGoalDim != 0u) ? texResolverPtr->activeDrawScreenGoalDim : kDirectNativeWorldTexDim;
            refreshWorldTextureStats(
                texObj,
                static_cast<float>(goalExt) * static_cast<float>(goalExt),
                slotIdx);
            const U32 fullExt = static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()));
            const bool confirmedSmall =
                fullExt > 0u &&
                (texObj->getDiscardLevel() == 0 ||
                 ((texObj->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                   texObj->getType() == LLViewerTexture::LOD_TEXTURE) &&
                  !static_cast<const LLViewerFetchedTexture*>(texObj)->isFetching() &&
                  static_cast<const LLViewerFetchedTexture*>(texObj)->getRawImageLevel() <= 0));
            const U32 targetExt = (fullExt > 64u || confirmedSmall) ? std::min<U32>(goalExt, fullExt) : std::min<U32>(goalExt, 1024u);
            const U32 pollMask = (srcExt <= 128u) ? 1u : 3u;
            if (srcExt < targetExt && ((frameNum + wi) & pollMask) == 0u)
            {
                return false;
            }
            touchWorldTextureSlotForKey(wi, expectedKey);
            return true;
        };
        const U64 curPrimaryRiggedTexKey = worldTextureKeyForTex(primaryTex);
        U32 prevValidRiggedWorldSlot = 0u;
        U32 preResolvedTexSlot = 0u;
        if (!hasMapTexIndex)
        {
            bool cachedSlotReusable = false;
            if (preFetchedRiggedSlice != nullptr &&
                primaryTex != nullptr &&
                preFetchedRiggedSlice->cachedPrimaryTexKey == curPrimaryRiggedTexKey &&
                isRiggedWorldSlotStillLiveForTex(primaryTex, preFetchedRiggedSlice->cachedTexSlot, false))
            {
                prevValidRiggedWorldSlot = preFetchedRiggedSlice->cachedTexSlot;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(prevValidRiggedWorldSlot);
                const U32 srcExt = nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                const U32 goalExt = (texResolverPtr->activeDrawScreenGoalDim != 0u) ? texResolverPtr->activeDrawScreenGoalDim : kDirectNativeWorldTexDim;
                const U32 fullExt = static_cast<U32>(std::max<S32>(primaryTex->getFullWidth(), primaryTex->getFullHeight()));
                const bool confirmedSmall =
                    fullExt > 0u &&
                    (primaryTex->getDiscardLevel() == 0 ||
                     ((primaryTex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                       primaryTex->getType() == LLViewerTexture::LOD_TEXTURE) &&
                      !static_cast<const LLViewerFetchedTexture*>(primaryTex)->isFetching() &&
                      static_cast<const LLViewerFetchedTexture*>(primaryTex)->getRawImageLevel() <= 0));
                const U32 targetExt = (fullExt > 64u || confirmedSmall) ? std::min<U32>(goalExt, fullExt) : std::min<U32>(goalExt, 1024u);
                const U32 pollMask = (srcExt <= 128u) ? 1u : 3u;
                cachedSlotReusable = !(srcExt < targetExt && ((frameNum + wi) & pollMask) == 0u);
            }
            if (isAvatarBc7QualitySurface && primaryTex != nullptr && !isFoliageDrawPool)
            {
                // Preserve 8-bit BC7 quality (including Mode 5 for alpha cutout/blend clothing & hair)
                // for self and close avatar surfaces instead of RGB565 BC1/BC3.
                firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(curPrimaryRiggedTexKey);
            }
            preResolvedTexSlot = cachedSlotReusable
                ? prevValidRiggedWorldSlot
                : resolveWorldTextureSrvSlot(
                      primaryTex,
                      primaryFallbackSlot,
                      isPriorityRiggedSurface,
                      pbrQualityGoalDim,
                      false,
                      requiresRiggedOrUncachedAlpha);
        }
        if (!hasMapTexIndex &&
            prevValidRiggedWorldSlot != 0u &&
            !firedodoIsWorldTexSrvSlot(preResolvedTexSlot))
        {
            // Retain previously uploaded live world texture slot instead of dropping rigged mesh draw on transient poll cap!
            preResolvedTexSlot = prevValidRiggedWorldSlot;
            sFas17SceneTelemetry.riggedTexPollRetainedValidSlotTotal.fetch_add(1u, std::memory_order_relaxed);
        }
        if (preFetchedRiggedSlice && !hasMapTexIndex)
        {
            preFetchedRiggedSlice->cachedPrimaryTexKey = curPrimaryRiggedTexKey;
            preFetchedRiggedSlice->cachedTexSlot = preResolvedTexSlot;
        }
        if (!hasMapTexIndex)
        {
            noteRiggedBakeTexReadiness(primaryTex, preResolvedTexSlot);
        }
        bool forcedSelfUnreadyTexFallback = false;
        if (!hasMapTexIndex)
        {
            if (!debugAlphaForDraw &&
                info->mGLTFMaterial.isNull() &&
                (effectiveDrawMode != 0u || canAutoPromoteTexMask) &&
                isBuiltInInvisibleTexture(primaryTex))
            {
                markVbRangeIntentionallySkipped();
                return;
            }
            if (!debugAlphaForDraw &&
                info->mGLTFMaterial.isNull() &&
                !blendIgnoresSrcAlpha &&
                effectiveDrawMode != 0u &&
                texSlotIsFullyTransparent(preResolvedTexSlot))
            {
                if (primaryTex != nullptr)
                {
                    boostUnloadedTexUncached(primaryTex);
                }
                markVbRangeIntentionallySkipped();
                return;
            }
            if (primaryTex != nullptr &&
                (effectiveDrawMode == 1u || effectiveDrawMode == 2u || isFoliageDrawPool ||
                 canAutoPromoteTexMask || canPromoteBlinnAlphaBlend || activeHarvestIsParticle))
            {
                markAndBoostVisibleAlphaOrMaskTex(primaryTex, 0u, preResolvedTexSlot);
            }
            if (activeHarvestIsParticle && primaryTex != nullptr && (preResolvedTexSlot == 2u || preResolvedTexSlot == 0u))
            {
                boostUnloadedTexUncached(primaryTex);
                preResolvedTexSlot = ensureSoftParticleFallbackSlot();
            }
            if (primaryTex != nullptr && preResolvedTexSlot == 2u && skipUnloadedTextureDraw)
            {
                boostUnloadedTexUncached(primaryTex);
                if (isRiggedDraw && resolvedAvatar && resolvedAvatar->isSelf())
                {
                    noteAndBoostSelfAvatarTex(primaryTex);
                    preResolvedTexSlot = 0u;
                    effectiveDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                    resolvedAlphaCutoff = 0.0f;
                    forcedSelfUnreadyTexFallback = true;
                }
                else
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasUnreadyTextures = true;
                        noteBakeTextureWait(primaryTex, preResolvedTexSlot, "rig-unloaded");
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("unready-tex-pre");
                    }
                    if (isRiggedDraw)
                    {
                        sLastRiggedDrawDroppedByArenaOrBudget = true;
                        noteIncompleteRiggedDraw();
                    }
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    return;
                }
            }
        }

        const S32 maxJointIdx = static_cast<S32>(skinPaletteCount > 0u ? (skinPaletteCount - 1u) : 0u);

        // GPU Compute Avatar Skinning + Persistent Rigged Bind-Pose Arena (zero per-frame CPU vertex skinning,
        // zero per-frame System RAM -> UPLOAD vertex/index copies):
        if (isEligibleRiggedCacheSlice)
        {
            const std::uint64_t uvXformHash = computeUvXformHash();

            bool initialSelfUnreadyTexFallback = false;
            if (resolvedAvatar && resolvedAvatar->isSelf() && !hasMapTexIndex && !sBakeRedirect.active)
            {
                const bool selfFallbackNow =
                    forcedSelfUnreadyTexFallback ||
                    ((preResolvedTexSlot == 2u || preResolvedTexSlot == 0u) &&
                     primaryTex != nullptr &&
                     !allowUntexturedGlassBlend &&
                     ((primaryTex->getID() != IMG_DEFAULT && primaryTex->getID() != IMG_WHITE) ||
                      effectiveDrawMode == 1u ||
                      effectiveDrawMode == 2u ||
                      poolType == LLDrawPool::POOL_ALPHA));
                if (selfFallbackNow)
                {
                    if (preFetchedRiggedSlice)
                    {
                        preFetchedRiggedSlice->usedUnreadyTexFallback = true;
                    }
                    else
                    {
                        initialSelfUnreadyTexFallback = true;
                    }
                }
                else if (preFetchedRiggedSlice &&
                         firedodoIsWorldTexSrvSlot(preResolvedTexSlot) &&
                         preFetchedRiggedSlice->usedUnreadyTexFallback)
                {
                    // Force fresh GPU re-skin on the frame self's fallback texture promotes to loaded SRV.
                    preFetchedRiggedSlice->usedUnreadyTexFallback = false;
                    preFetchedRiggedSlice->lastGpuSkinnedFrame = 0u;
                    preFetchedRiggedSlice->lastGpuSkinnedPoseHash = 0u;
                }
            }
            const void* curMappedIdxPtr = vb->getMappedIndices();
            const bool rVboIdentityMatches =
                (preFetchedRiggedSlice != nullptr) &&
                (vboSerial != 0u) &&
                (preFetchedRiggedSlice->vboSerial == vboSerial) &&
                (preFetchedRiggedSlice->vboEpoch == vboEpoch) &&
                (preFetchedRiggedSlice->cachedSkinHash == curSkinHash);
            std::uint64_t baseContentHash = rVboIdentityMatches
                ? preFetchedRiggedSlice->contentHash
                : 14695981039346656037ULL;
            if (!rVboIdentityMatches)
            {
                if (!posBase || !weightBase || (!idxPtr16 && !idxPtr32))
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("rig-vb-unmapped");
                    }
                    firedodoPinVboPreventColdCpuEviction(vb);
                    return;
                }
                const U32 sampleVi[3] = {0u, vCount >> 1u, vCount - 1u};
                for (U32 si = 0u; si < 3u; ++si)
                {
                    const U32 svIdx = vStart + sampleVi[si];
                    const U32* pBits = reinterpret_cast<const U32*>(posBase[svIdx].getF32ptr());
                    const U32* wBits = reinterpret_cast<const U32*>(weightBase[svIdx].getF32ptr());
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(pBits[0])) * 1099511628211ULL;
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(pBits[1])) * 1099511628211ULL;
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(pBits[2])) * 1099511628211ULL;
                    if (hasMapTexIndex)
                    {
                        baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(pBits[3])) * 1099511628211ULL;
                    }
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(wBits[0])) * 1099511628211ULL;
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(wBits[1])) * 1099511628211ULL;
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(wBits[2])) * 1099511628211ULL;
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(wBits[3])) * 1099511628211ULL;
                }
                const U32 sampleIi[3] = {iOffset, iOffset + (iCount >> 1u), iOffset + iCount - 1u};
                for (U32 si = 0u; si < 3u; ++si)
                {
                    const U32 idxVal = idxPtr16
                        ? static_cast<U32>(idxPtr16[sampleIi[si]])
                        : idxPtr32[sampleIi[si]];
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(idxVal)) * 1099511628211ULL;
                }
                if (colBase)
                {
                    const U32 cFirst = *reinterpret_cast<const U32*>(colBase + static_cast<std::size_t>(vStart) * 4u);
                    const U32 cLast = *reinterpret_cast<const U32*>(colBase + static_cast<std::size_t>(vEnd) * 4u);
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(cFirst)) * 1099511628211ULL;
                    baseContentHash = (baseContentHash ^ static_cast<std::uint64_t>(cLast)) * 1099511628211ULL;
                }
                baseContentHash = (baseContentHash ^ curSkinHash) * 1099511628211ULL;
            }
            std::uint64_t curHiddenVertsHash = 0u;
            if (hasHiddenVerts)
            {
                std::uint64_t hv = 14695981039346656037ULL;
                const S32* headPtr = hiddenVbIntervalHeads.findPtr(vb);
                for (S32 hIdx = headPtr ? *headPtr : -1; hIdx >= 0; hIdx = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)].nextIdx)
                {
                    const auto& hiv = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)];
                    if (vStart <= hiv.vEnd && vEnd >= hiv.vStart)
                    {
                        hv = (hv ^ static_cast<std::uint64_t>(hiv.vStart)) * 1099511628211ULL;
                        hv = (hv ^ static_cast<std::uint64_t>(hiv.vEnd)) * 1099511628211ULL;
                    }
                }
                curHiddenVertsHash = hv;
            }
            const bool inRiggedArenaAlready =
                (preFetchedRiggedSlice != nullptr) &&
                (preFetchedRiggedSlice->riggedArenaGeneration == sRiggedBindArenaGeneration &&
                 preFetchedRiggedSlice->emittedIndexCount >= 3u);
            // The packed slice still matches this vertex buffer range (any generated level).
            const bool rSourceValid =
                (preFetchedRiggedSlice != nullptr) &&
                (vboSerial == 0u || rVboIdentityMatches) &&
                ((vbColdEvicted && inRiggedArenaAlready) ||
                 (baseBytePtr != nullptr &&
                  curMappedIdxPtr != nullptr &&
                  preFetchedRiggedSlice->mappedVertsPtr == baseBytePtr &&
                  preFetchedRiggedSlice->mappedIdxPtr == curMappedIdxPtr)) &&
                (preFetchedRiggedSlice->cachedSkinHash == curSkinHash) &&
                (preFetchedRiggedSlice->contentHash == baseContentHash) &&
                (preFetchedRiggedSlice->hiddenVertsHash == curHiddenVertsHash) &&
                (preFetchedRiggedSlice->vStart == vStart) &&
                (riggedSliceSourceVertexCount(*preFetchedRiggedSlice) == vCount) &&
                (preFetchedRiggedSlice->iOffset == iOffset) &&
                (preFetchedRiggedSlice->iCount == iCount) &&
                (preFetchedRiggedSlice->skinPaletteCount == skinPaletteCount) &&
                (preFetchedRiggedSlice->uvXformHash == uvXformHash) &&
                (!pbrRoleUvPair || preFetchedRiggedSlice->cachedPbrRoleUvBasis == pbrRoleUvBasis) &&
                (preFetchedRiggedSlice->vertexAlphaFlag == vertexColorAlphaIsTransparency) &&
                (preFetchedRiggedSlice->hasMapTexIndexFlag == hasMapTexIndex) &&
                (inRiggedArenaAlready || preFetchedRiggedSlice->bindVerts.size() == preFetchedRiggedSlice->vCount);

            // Round 28: generated avatar LODs (FiredodoAvatarGeneratedLods). A rigged slice of
            // another avatar packs the level its avatar chose once the generator has built it, and
            // the source mesh until then. Self slices always pack the source. Round 28b:
            // texture-index slices get levels too; the simplifier keeps every triangle within its
            // face, so each generated triangle keeps its face's texture index (position w).
            namespace genlod = firedodo_d3d12_avatar_generated_lod;
            std::uint8_t genLodLevel = 0u;
            std::uint8_t genDesiredLevel = 0u;
            std::uint64_t genLodKey = 0u;
            genlod::EntryState genState = genlod::EntryState::Missing;
            genlod::LevelView genLodView{};
            bool genSimplifiable = false;     // telemetry: a skinned slice of another avatar
            std::uint8_t genReadyLevel = 0u;  // telemetry: resolved desired level of a ready entry
            const bool genLodSourceReadable =
                posBase != nullptr && weightBase != nullptr && (idxPtr16 != nullptr || idxPtr32 != nullptr);
            const bool genLodAvatar =
                genlod::activeThisFrame() &&
                resolvedAvatar != nullptr &&
                !resolvedAvatar->isSelf() &&
                !resolvedAvatar->isControlAvatar() &&
                ownerAvatarLocalId != 0u;
            // A slice in a whole-avatar async load keeps the level it joined with (see pinSliceLevel).
            std::uint8_t genPinnedLevel = 0u;
            const bool genHasPin =
                genLodAvatar && !rSourceValid && genlod::pinnedSliceLevel(riggedSliceKey, frameNum, genPinnedLevel);
            const bool isAlphaOrMaskDraw = (effectiveDrawMode != 0u);
            if (rSourceValid && preFetchedRiggedSlice != nullptr)
            {
                preFetchedRiggedSlice->isAlphaOrMaskSlice = isAlphaOrMaskDraw;
            }
            if (genLodAvatar && info->mSkinInfo.notNull())
            {
                genSimplifiable = true;
                const bool hasOwnerDecForLod =
                    (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size());
                const std::uint8_t rawGenDesiredLevel = hasOwnerDecForLod
                    ? sRoFrameAvatarDecisions[ownerDecIdx].generatedLodLevel
                    : 0u;
                const float ownerAvDistMeters = hasOwnerDecForLod
                    ? sRoFrameAvatarDecisions[ownerDecIdx].distMeters
                    : -1.0f;
                genDesiredLevel = genlod::applyAlphaHairLodGuard(
                    rawGenDesiredLevel, ownerAvDistMeters, isAlphaOrMaskDraw);
                static thread_local std::vector<genlod::SliceSource::HiddenRange> sGenLodHiddenScratch;
                genlod::SliceSource genSrc{};
                if (genLodSourceReadable)
                {
                    sGenLodHiddenScratch.clear();
                    if (hasHiddenVerts)
                    {
                        const S32* headPtr = hiddenVbIntervalHeads.findPtr(vb);
                        for (S32 hIdx = headPtr ? *headPtr : -1; hIdx >= 0; hIdx = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)].nextIdx)
                        {
                            const auto& hiv = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)];
                            if (vStart <= hiv.vEnd && vEnd >= hiv.vStart)
                            {
                                sGenLodHiddenScratch.push_back(genlod::SliceSource::HiddenRange{hiv.vStart, hiv.vEnd});
                            }
                        }
                    }
                    genSrc.pos4 = posBase[vStart].getF32ptr();
                    genSrc.norm4 = normBase ? normBase[vStart].getF32ptr() : nullptr;
                    genSrc.indices16 = idxPtr16 ? (idxPtr16 + iOffset) : nullptr;
                    genSrc.indices32 = idxPtr32 ? (idxPtr32 + iOffset) : nullptr;
                    genSrc.vStart = vStart;
                    genSrc.vCount = vCount;
                    genSrc.iCount = iCount;
                    genSrc.hidden = sGenLodHiddenScratch.empty() ? nullptr : sGenLodHiddenScratch.data();
                    genSrc.hiddenCount = sGenLodHiddenScratch.size();
                }
                const bool reuseGenKey =
                    rSourceValid && rVboIdentityMatches && preFetchedRiggedSlice->genLodKey != 0u;
                genLodKey = reuseGenKey
                    ? preFetchedRiggedSlice->genLodKey
                    : (genLodSourceReadable ? genlod::sliceContentKey(info->mSkinInfo->mMeshID, genSrc) : 0u);
                if (rSourceValid && preFetchedRiggedSlice->genLodKey == 0u)
                {
                    // The key describes the vertex buffer range (it was read from it just now), so it
                    // holds for the packed slice at any level. The fast replays find the slice's
                    // levels through it. Without a readable range the fast replays retry later.
                    preFetchedRiggedSlice->genLodKey = genLodKey;
                    if (genLodKey == 0u && genDesiredLevel != 0u)
                    {
                        deferRiggedSliceGenLodRetry(*preFetchedRiggedSlice, frameNum);
                    }
                }
                const U32 genSourceTris = iCount / 3u;
                const bool genEligible = genLodKey != 0u && genSourceTris >= genlod::kMinGeneratedSliceTriangles;
                const genlod::SliceLookup genLook = genlod::lookupSlice(genLodKey, genDesiredLevel, genSourceTris, frameNum);
                genState = genLook.state;
                genReadyLevel = genLook.view.level;
                const bool genWaiting = genEligible &&
                    (genLook.state == genlod::EntryState::Missing || genLook.state == genlod::EntryState::Pending);
                genlod::noteAvatarSlice(ownerAvatarLocalId, riggedSliceKey, genLook.levelTriangles,
                                        genlod::isReducibleSlice(genLodKey, genSourceTris, genLook.state), genWaiting,
                                        frameNum);
                if (genLook.state == genlod::EntryState::Missing && genEligible)
                {
                    const bool requested = genLodSourceReadable && genlod::requestSlice(genLodKey, genSrc, frameNum);
                    if (!requested && rSourceValid)
                    {
                        // No snapshot room this frame (or an unreadable range): the fast replays keep
                        // the packed level for a few frames before the harvest asks again.
                        deferRiggedSliceGenLodRetry(*preFetchedRiggedSlice, frameNum);
                    }
                }
                if (genLook.state == genlod::EntryState::Ready)
                {
                    genLodLevel = genLook.view.level;
                    genLodView = genLook.view;
                }
                if (genHasPin && genPinnedLevel != genLodLevel &&
                    !(genDesiredLevel == 0u && genPinnedLevel > 0u))
                {
                    if (genPinnedLevel == 0u)
                    {
                        genLodLevel = 0u;
                        genLodView = genlod::LevelView{};
                    }
                    else
                    {
                        const genlod::SliceLookup pinLook =
                            genlod::lookupSlice(genLodKey, genPinnedLevel, genSourceTris, frameNum);
                        if (pinLook.state == genlod::EntryState::Ready && pinLook.view.level == genPinnedLevel)
                        {
                            genLodLevel = genPinnedLevel;
                            genLodView = pinLook.view;
                        }
                    }
                }
            }
            // First appearance: an avatar without packed slices waits a little for its generated
            // levels instead of uploading the source and repacking right after.
            // Round 142: Never block near Level-0 avatars (genDesiredLevel == 0u) or active
            // Proxy/Impostor -> 3D promotions (hasReadyAnimatedProxy / proxyDiscoveryHold /
            // isInImpostorTransition) behind shouldWaitForGeneratedLevels — aborting PendingDiscovery
            // cancels the transition prematurely, and skipping without setting
            // sLastRiggedDrawDroppedByArenaOrBudget poisons sFastRiggedMapSkipDraws for 30-45 frames!
            if (genLodAvatar && !rSourceValid && !genHasPin && asyncRiggedPackAllowedForRemote &&
                !sBakeRedirect.active && !cacheOnly)
            {
                const bool skipGenLodArrivalWait =
                    (genDesiredLevel == 0u) ||
                    (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size() &&
                     (sRoFrameAvatarDecisions[ownerDecIdx].hasReadyAnimatedProxy ||
                      sRoFrameAvatarDecisions[ownerDecIdx].proxyDiscoveryHold)) ||
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isInImpostorTransition(
                        ownerAvatarLocalId, sRiggedBindArenaGeneration);
                if (!skipGenLodArrivalWait)
                {
                    static thread_local U32 sGenLodOwner = 0u;
                    static thread_local U32 sGenLodOwnerFrame = 0u;
                    static thread_local bool sGenLodOwnerBusy = false;
                    if (sGenLodOwner != ownerAvatarLocalId || sGenLodOwnerFrame != frameNum)
                    {
                        sGenLodOwner = ownerAvatarLocalId;
                        sGenLodOwnerFrame = frameNum;
                        sGenLodOwnerBusy = firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasActiveBatch(
                            ownerAvatarLocalId, sRiggedBindArenaGeneration);
                        auto itOwn = sGenLodOwnerBusy ? sRiggedOwnerSliceKeys.end() : sRiggedOwnerSliceKeys.find(ownerAvatarLocalId);
                        if (itOwn != sRiggedOwnerSliceKeys.end())
                        {
                            for (U64 k : itOwn->second)
                            {
                                auto itC = sRiggedSliceCache.find(k);
                                if (itC != sRiggedSliceCache.end() &&
                                    !itC->second.isClassicPolyMesh &&
                                    itC->second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                                    itC->second.emittedIndexCount >= 3u)
                                {
                                    sGenLodOwnerBusy = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (!sGenLodOwnerBusy && genlod::shouldWaitForGeneratedLevels(ownerAvatarLocalId, frameNum))
                    {
                        // Handled for this frame: the avatar-loop harvest must not pick the face up again,
                        // and sLastRiggedDrawDroppedByArenaOrBudget MUST be set so tryCaptureRiggedMapDraw
                        // never caches this transient gen-wait into a 30-45 frame sFastRiggedMapSkipDraws blackout!
                        sLastRiggedDrawDroppedByArenaOrBudget = true;
                        noteIncompleteRiggedDraw();
                        firedodoPinVboPreventColdCpuEviction(vb);
                        markVbRangeIntentionallySkipped();
                        noteRigOwnerGenWait(ownerAvatarLocalId, frameNum);
                        return;
                    }
                }
            }
            // A level switch repacks the slice: it retires the packed spans first and allocates new
            // ones after. The packed level therefore stays until the whole switch can happen in one
            // frame: the source must be readable, no whole-avatar async load may be in flight or
            // pending (it would take the slice), the new level must fit this frame's upload
            // allowance, and all three arena spans for it must be free now without evicting
            // anything. The avatar never loses the slice on a switch. Round 28b: and the switch
            // must fit this frame's switch allowance (genlod::admitLevelSwitch, checked last).
            if (rSourceValid && inRiggedArenaAlready && preFetchedRiggedSlice->genLodLevel != genLodLevel)
            {
                // A level that is being (re)built is no reason to fall back to the source.
                const bool waitingForTarget = genLodLevel == 0u && genDesiredLevel != 0u &&
                    (genState == genlod::EntryState::Missing || genState == genlod::EntryState::Pending);
                const U32 switchVerts = genLodLevel != 0u ? genLodView.keptCount : vCount;
                const U32 switchIndices = genLodLevel != 0u ? genLodView.indexCount : iCount;
                auto& asyncPackerForSwitch = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
                const bool canSwitch = !waitingForTarget && genLodSourceReadable &&
                    !asyncPackerForSwitch.hasActiveBatch(ownerAvatarLocalId, sRiggedBindArenaGeneration) &&
                    !asyncPackerForSwitch.isInImpostorTransition(ownerAvatarLocalId, sRiggedBindArenaGeneration) &&
                    canAdmitRiggedSliceUpload(resolvedAvatar, switchVerts, switchIndices) &&
                    canPlaceRiggedSliceWithoutEviction(switchVerts, switchIndices, preFetchedRiggedSlice->isSelfOwner) &&
                    genlod::admitLevelSwitch(switchVerts, frameNum);
                if (!waitingForTarget)
                {
                    genlod::noteLevelSwitch(!canSwitch);
                }
                if (canSwitch)
                {
                    noteRigOwnerLevelSwitch(ownerAvatarLocalId, frameNum);
                }
                if (!canSwitch)
                {
                    if (!waitingForTarget && !genLodSourceReadable && vbColdEvicted)
                    {
                        (void)firedodoRequestRebuildForColdEvictedVbo(vb);
                    }
                    if (!waitingForTarget)
                    {
                        deferRiggedSliceGenLodRetry(*preFetchedRiggedSlice, frameNum);
                    }
                    genLodLevel = preFetchedRiggedSlice->genLodLevel;
                }
            }
            const bool rTopologyValid = rSourceValid && preFetchedRiggedSlice->genLodLevel == genLodLevel;

            U32 preStagedVerts = 0u;
            U32 preStagedIndices = 0u;
            U32 preStagedVertOff = 0u;
            U32 preStagedIdxOff = 0u;
            firedodo_rigged_async_pack::PackedRiggedSliceResult asyncPackedResult{};
            bool commitFromAsyncResult = false;
            bool ownerHasLiveRiggedArenaSlices = false;
            bool ownerHasActiveAsyncBatch = false;
            if (!rTopologyValid && asyncRiggedPackAllowedForRemote && !sBakeRedirect.active && !cacheOnly &&
                ownerAvatarLocalId != 0u && resolvedAvatar != nullptr && !resolvedAvatar->isSelf())
            {
                ownerHasActiveAsyncBatch =
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasActiveBatch(
                        ownerAvatarLocalId, sRiggedBindArenaGeneration);
                if (!ownerHasActiveAsyncBatch)
                {
                    auto itOwnArena = sRiggedOwnerSliceKeys.find(ownerAvatarLocalId);
                    if (itOwnArena != sRiggedOwnerSliceKeys.end())
                    {
                        for (U64 k : itOwnArena->second)
                        {
                            auto itC = sRiggedSliceCache.find(k);
                            if (itC != sRiggedSliceCache.end() &&
                                !itC->second.isClassicPolyMesh &&
                                itC->second.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                                itC->second.emittedIndexCount >= 3u)
                            {
                                ownerHasLiveRiggedArenaSlices = true;
                                break;
                            }
                        }
                    }
                }
            }
            const bool isAvatarAsyncImpostorTransition =
                !rTopologyValid &&
                asyncRiggedPackAllowedForRemote &&
                !sBakeRedirect.active &&
                !cacheOnly &&
                ownerAvatarLocalId != 0u &&
                resolvedAvatar != nullptr &&
                !resolvedAvatar->isSelf() &&
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isInImpostorTransition(
                    ownerAvatarLocalId, sRiggedBindArenaGeneration);
            // A whole-outfit cold load can follow both declouding and a complete
            // remap. A cached billboard does not make an established 3D remap synchronous.
            // Additions to an otherwise live outfit continue to pack independently.
            const bool isNewlyDecloudedAsyncLoad =
                !rTopologyValid &&
                asyncRiggedPackAllowedForRemote &&
                !sBakeRedirect.active &&
                !cacheOnly &&
                ownerAvatarLocalId != 0u &&
                resolvedAvatar != nullptr &&
                !resolvedAvatar->isSelf() &&
                (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                !sRoFrameAvatarDecisions[ownerDecIdx].suppress3DInMainView &&
                (ownerHasActiveAsyncBatch || !ownerHasLiveRiggedArenaSlices) &&
                (!sRoFrameAvatarDecisions[ownerDecIdx].hasValidGpuImpostor ||
                 hasPreviousMainAvatarMesh(sRoFrameAvatarDecisions[ownerDecIdx], frameNum));
            // Paket D1 (R50 CPU follow-up): slice-keyed arena-full backoff blocks repeated
            // fallthrough from harvestUnrenderedDrawableFaces (crwMs temporary stack LLDrawInfo)
            // BEFORE attRigPacks counting, evictIdleRiggedSlicesForArenaSpace, and allocFails.
            if (!rTopologyValid && !sBakeRedirect.active && !cacheOnly &&
                resolvedAvatar != nullptr && !resolvedAvatar->isSelf() &&
                sRiggedSliceArenaFullBackoff.isActive(
                    riggedSliceKey, frameNum, sRiggedBindArenaGeneration, sRiggedSliceEraseEpoch, vboSerial, vboEpoch))
            {
                firedodo_d3d12_arena_indirection::noteRiggedSliceBackoffHit();
                sLastRiggedDrawDroppedByArenaOrBudget = true;
                sLastRiggedDrawDroppedByArenaFull = true;
                noteIncompleteRiggedDraw();
                markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                firedodoPinVboPreventColdCpuEviction(vb);
                return;
            }
            if (!rTopologyValid)
            {
                // Round 30: club breakdown part attRigPackMs (null outside the attachment window).
                Step2aCpuScope attRigPackScope(attStageProfile ? &attStageProfile->attRigPackMs : nullptr);
                if (attStageProfile) ++attStageProfile->attRigPacks;
                if (!posBase || !weightBase || (!idxPtr16 && !idxPtr32))
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("rig-vb-unmapped");
                    }
                    firedodoPinVboPreventColdCpuEviction(vb);
                    return;
                }
                // Round 28: a generated level packs a compact copy of its kept vertices with indices
                // that start at 0; the hidden faces were already left out when the level was built.
                const bool packGenLevel = genLodLevel != 0u;
                const U32 packVCount = packGenLevel ? genLodView.keptCount : vCount;
                const U32 packICount = packGenLevel ? genLodView.indexCount : iCount;
                static thread_local std::vector<LLVector4a> sGenLodPos;
                static thread_local std::vector<LLVector4a> sGenLodNorm;
                static thread_local std::vector<LLVector4a> sGenLodWeight;
                static thread_local std::vector<LLVector2> sGenLodUv;
                static thread_local std::vector<U8> sGenLodColor;
                if (packGenLevel)
                {
                    const bool gatherNorm = !forceCleanUnlitNormals && normBase != nullptr;
                    sGenLodPos.resize(packVCount);
                    sGenLodWeight.resize(packVCount);
                    sGenLodNorm.resize(gatherNorm ? packVCount : 0u);
                    sGenLodUv.resize(uvBase ? packVCount : 0u);
                    sGenLodColor.resize(colBase ? static_cast<std::size_t>(packVCount) * 4u : 0u);
                    for (U32 gi = 0u; gi < packVCount; ++gi)
                    {
                        const U32 sv = vStart + (genLodView.kept16 ? static_cast<U32>(genLodView.kept16[gi]) : genLodView.kept32[gi]);
                        sGenLodPos[gi] = posBase[sv];
                        sGenLodWeight[gi] = weightBase[sv];
                        if (gatherNorm) sGenLodNorm[gi] = normBase[sv];
                        if (uvBase) sGenLodUv[gi] = uvBase[sv];
                        if (colBase) std::memcpy(&sGenLodColor[static_cast<std::size_t>(gi) * 4u], colBase + static_cast<std::size_t>(sv) * 4u, 4u);
                    }
                }
                const U32 estTriIndices = (packICount / 3u) * 3u;
                if (hasGltfBaseColorTransform)
                {
                    ensureGltfBaseTrig();
                }

                static thread_local std::vector<firedodo_rigged_async_pack::HiddenVertRange> sRiggedHiddenRangesScratch;
                sRiggedHiddenRangesScratch.clear();
                if (hasHiddenVerts && !packGenLevel)
                {
                    const S32* headPtr = hiddenVbIntervalHeads.findPtr(vb);
                    for (S32 hIdx = headPtr ? *headPtr : -1; hIdx >= 0; hIdx = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)].nextIdx)
                    {
                        const auto& hiv = hiddenVbIntervalNodes[static_cast<std::size_t>(hIdx)];
                        if (vStart <= hiv.vEnd && vEnd >= hiv.vStart)
                        {
                            sRiggedHiddenRangesScratch.push_back(firedodo_rigged_async_pack::HiddenVertRange{hiv.vStart, hiv.vEnd});
                        }
                    }
                }

                firedodo_rigged_async_pack::RawRiggedSourceView srcView{};
                srcView.identity.sliceKey = riggedSliceKey;
                srcView.identity.vboSerial = vboSerial;
                srcView.identity.vboEpoch = vboEpoch;
                srcView.identity.skinHash = curSkinHash;
                srcView.identity.contentHash = baseContentHash ^ (curHiddenVertsHash * 0x9E3779B97F4A7C15ULL) ^
                    (packGenLevel ? (genLodKey * 0xC2B2AE3D27D4EB4FULL + genLodLevel) : 0u);
                srcView.identity.uvXformHash = uvXformHash;
                srcView.identity.vStart = packGenLevel ? 0u : vStart;
                srcView.identity.vCount = packVCount;
                srcView.identity.iOffset = iOffset;
                srcView.identity.iCount = packICount;
                srcView.identity.skinPaletteCount = skinPaletteCount;
                srcView.identity.numTexList = hasMapTexIndex ? numTexList : 0u;
                srcView.identity.vertexAlphaFlag = vertexColorAlphaIsTransparency;
                srcView.identity.hasMapTexIndexFlag = hasMapTexIndex;
                srcView.identity.forceCleanUnlitNormals = forceCleanUnlitNormals;
                srcView.uvXform.hasGltfBaseColorTransform = hasGltfBaseColorTransform;
                srcView.uvXform.scaleU = gltfBaseScaleU;
                srcView.uvXform.scaleV = gltfBaseScaleV;
                srcView.uvXform.offsetU = gltfBaseOffsetU;
                srcView.uvXform.offsetV = gltfBaseOffsetV;
                srcView.uvXform.rot = gltfBaseRot;
                srcView.uvXform.cosR = gltfBaseCosR;
                srcView.uvXform.sinR = gltfBaseSinR;
                srcView.uvXform.trigPrecomputed = hasGltfBaseColorTransform;
                if (packGenLevel)
                {
                    srcView.pos4 = sGenLodPos.data()->getF32ptr();
                    srcView.norm4 = sGenLodNorm.empty() ? nullptr : sGenLodNorm.data()->getF32ptr();
                    srcView.uv2 = sGenLodUv.empty() ? nullptr : sGenLodUv.data()->mV;
                    srcView.color4 = sGenLodColor.empty() ? nullptr : sGenLodColor.data();
                    srcView.weight4 = sGenLodWeight.data()->getF32ptr();
                    srcView.indices16 = genLodView.indices16;
                    srcView.indices32 = genLodView.indices32;
                }
                else
                {
                    srcView.pos4 = posBase[vStart].getF32ptr();
                    srcView.norm4 = (!forceCleanUnlitNormals && normBase != nullptr) ? normBase[vStart].getF32ptr() : nullptr;
                    srcView.uv2 = uvBase ? uvBase[vStart].mV : nullptr;
                    srcView.color4 = colBase ? (colBase + static_cast<std::size_t>(vStart) * 4u) : nullptr;
                    srcView.weight4 = weightBase[vStart].getF32ptr();
                    srcView.indices16 = idxPtr16 ? (idxPtr16 + iOffset) : nullptr;
                    srcView.indices32 = idxPtr32 ? (idxPtr32 + iOffset) : nullptr;
                }
                srcView.hiddenVertRanges = sRiggedHiddenRangesScratch.empty() ? nullptr : sRiggedHiddenRangesScratch.data();
                srcView.hiddenVertRangeCount = sRiggedHiddenRangesScratch.size();
                srcView.callerMxcsr = _mm_getcsr();
                srcView.hasCallerMxcsr = true;

                // Route Impostor -> 3D transitions AND newly-declouded remote avatars through
                // whole-avatar async packing; route suppressed impostor bakes through per-slice
                // background worker packing (never calling markAvatarDeferredThisFrame).
                const bool useAsyncPackForThisSlice =
                    (isAvatarAsyncImpostorTransition || isNewlyDecloudedAsyncLoad) &&
                    !sBakeRedirect.active &&
                    estTriIndices >= 3u;
                const bool useAsyncBakePackForThisSlice =
                    asyncRiggedPackAllowedForRemote &&
                    sBakeRedirect.active &&
                    !cacheOnly &&
                    ownerAvatarLocalId != 0u &&
                    resolvedAvatar != nullptr &&
                    !resolvedAvatar->isSelf() &&
                    estTriIndices >= 3u;
                // A new LOD or attachment on a visible avatar can pack independently.
                // Existing draws and whole-avatar transition admission stay valid.
                // R111: For already-visible nearby 3D avatars (<= 12 m), synchronously repack
                // rebuilt clothing/attachment slices in parallel up to a bounded per-frame budget
                // (65,536 verts/frame, <= 32,768 verts/slice) when upload + arena space are ready,
                // eliminating 1-8 frame clothing blink-outs after spatial-group VBO rebuilds.
                static thread_local U32 sNearLiveSyncRepackFrame = 0u;
                static thread_local U32 sNearLiveSyncRepackVerts = 0u;
                static thread_local U32 sSyncRemoteRigPackCount = 0u;
                static thread_local double sSyncRemoteRigPackWallMs = 0.0;
                if (sNearLiveSyncRepackFrame != frameNum)
                {
                    sNearLiveSyncRepackFrame = frameNum;
                    sNearLiveSyncRepackVerts = 0u;
                    sSyncRemoteRigPackCount = 0u;
                    sSyncRemoteRigPackWallMs = 0.0;
                }
                constexpr float kNearLiveSyncRepackMaxDistSq = 12.0f * 12.0f;
                constexpr U32 kMaxNearLiveSyncRepackSliceVerts = 32768u;
                constexpr U32 kMaxNearLiveSyncRepackVertsPerFrame = 32768u;
                constexpr double kMaxNearLiveSyncRepackWallMsPerFrame = 3.0;
                constexpr double kMaxSyncRemoteRigPackWallMsPerFrame = 4.0;
                constexpr U32 kAsyncLiveSliceMinVerts = 1536u;
                const bool isNearLive3DOwner =
                    !gHeadlessClient &&
                    !sBakeRedirect.active &&
                    (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                    ((sRoFrameAvatarDecisions[ownerDecIdx].hasSelfAnchor &&
                      sRoFrameAvatarDecisions[ownerDecIdx].selfDistSq <= kNearLiveSyncRepackMaxDistSq) ||
                     (sRoFrameAvatarDecisions[ownerDecIdx].distSq <= kNearLiveSyncRepackMaxDistSq));
                bool bypassAsyncForNearLiveRepack = false;
                if (ownerHasLiveRiggedArenaSlices &&
                    !preFetchedRiggedSlice &&
                    packVCount >= kAsyncLiveSliceMinVerts &&
                    packVCount <= kMaxNearLiveSyncRepackSliceVerts &&
                    estTriIndices >= 3u &&
                    isNearLive3DOwner &&
                    sSyncRemoteRigPackWallMs < kMaxNearLiveSyncRepackWallMsPerFrame &&
                    (sNearLiveSyncRepackVerts + packVCount <= kMaxNearLiveSyncRepackVertsPerFrame) &&
                    canAdmitRiggedSliceUpload(resolvedAvatar, packVCount, estTriIndices) &&
                    canPlaceRiggedSliceWithoutEviction(packVCount, estTriIndices, false))
                {
                    bypassAsyncForNearLiveRepack = true;
                    sNearLiveSyncRepackVerts += packVCount;
                }
                const bool asyncLiveSlice = ownerHasLiveRiggedArenaSlices &&
                    !bypassAsyncForNearLiveRepack &&
                    !preFetchedRiggedSlice && packVCount >= kAsyncLiveSliceMinVerts && estTriIndices >= 3u;

                bool isAdmittedCommitFrame = false;
                if (useAsyncPackForThisSlice)
                {
                    if (genLodAvatar)
                    {
                        genlod::pinSliceLevel(riggedSliceKey, genLodLevel, frameNum);
                    }
                    struct CanAdmitCtx
                    {
                        SceneGBufferRecorder* self;
                        const LLVOAvatar* avatar;
                    } admitCtx{this, resolvedAvatar};
                    const auto admitThunk = [](void* rawCtx, std::uint32_t batchV, std::uint32_t batchI) noexcept -> bool {
                        auto* c = static_cast<CanAdmitCtx*>(rawCtx);
                        return c->self->canAdmitRiggedBatchCommit(c->avatar, batchV, batchI);
                    };
                    isAdmittedCommitFrame =
                        (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                        !sRoFrameAvatarDecisions[ownerDecIdx].emitImpostorBillboard &&
                        !sRoFrameAvatarDecisions[ownerDecIdx].suppress3DInMainView &&
                        !sRoFrameAvatarDecisions[ownerDecIdx].deferredAsyncRigUpload &&
                        firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isBatchReady(
                            ownerAvatarLocalId, sRiggedBindArenaGeneration);
                    const auto action = firedodo_rigged_async_pack::RiggedAsyncPacker::instance().tryConsumeOrEnqueueSlice(
                        ownerAvatarLocalId,
                        srcView,
                        sRiggedBindArenaGeneration,
                        frameNum,
                        asyncPackedResult,
                        admitThunk,
                        &admitCtx,
                        isAdmittedCommitFrame);
                    if (action == firedodo_rigged_async_pack::AsyncSliceAction::EnqueuedPending ||
                        action == firedodo_rigged_async_pack::AsyncSliceAction::InFlightPending)
                    {
                        firedodoPinVboPreventColdCpuEviction(vb);
                        return;
                    }
                    commitFromAsyncResult = (action == firedodo_rigged_async_pack::AsyncSliceAction::ReadyCommitted);
                }
                else if (useAsyncBakePackForThisSlice || asyncLiveSlice)
                {
                    // Bound immutable input copies for independent live slices. Let the
                    // first large mesh through even when it fills a frame's allowance.
                    static thread_local U32 sLiveSnapshotFrame = 0u;
                    static thread_local U64 sLiveSnapshotBytes = 0u;
                    if (sLiveSnapshotFrame != frameNum)
                    {
                        sLiveSnapshotFrame = frameNum;
                        sLiveSnapshotBytes = 0u;
                    }
                    constexpr U64 kLiveSnapshotBytesPerFrame = 2ull * 1024ull * 1024ull;
                    const U64 snapshotBytes = U64(packVCount) * sizeof(GpuRiggedBindVertex64) +
                        U64(packICount) * sizeof(U32);
                    if (asyncLiveSlice && sLiveSnapshotBytes != 0u &&
                        sLiveSnapshotBytes + snapshotBytes > kLiveSnapshotBytesPerFrame)
                    {
                        sLastRiggedDrawDroppedByArenaOrBudget = true;
                        noteIncompleteRiggedDraw();
                        firedodoPinVboPreventColdCpuEviction(vb);
                        return;
                    }
                    struct SliceAdmission
                    {
                        SceneGBufferRecorder* self;
                        const LLVOAvatar* avatar;
                        bool rejectedByUploadCap = false;
                    } admission{this, resolvedAvatar};
                    const auto admitSlice = [](void* rawCtx, std::uint32_t estV, std::uint32_t estI) noexcept -> bool {
                        auto& ctx = *static_cast<SliceAdmission*>(rawCtx);
                        ctx.rejectedByUploadCap = !ctx.self->canAdmitRiggedSliceUpload(ctx.avatar, estV, estI);
                        return !ctx.rejectedByUploadCap;
                    };
                    const auto sliceAction = firedodo_rigged_async_pack::RiggedAsyncPacker::instance().tryConsumeOrEnqueueBakeSlice(
                        ownerAvatarLocalId,
                        srcView,
                        sRiggedBindArenaGeneration,
                        frameNum,
                        asyncPackedResult,
                        admitSlice,
                        &admission);
                    if (sliceAction == firedodo_rigged_async_pack::AsyncSliceAction::EnqueuedPending ||
                        sliceAction == firedodo_rigged_async_pack::AsyncSliceAction::InFlightPending)
                    {
                        if (asyncLiveSlice)
                        {
                            if (sliceAction == firedodo_rigged_async_pack::AsyncSliceAction::EnqueuedPending)
                            {
                                sLiveSnapshotBytes += snapshotBytes;
                            }
                            if (admission.rejectedByUploadCap && resolvedAvatar != nullptr && !resolvedAvatar->isSelf())
                            {
                                noteRigOwnerUploadWait(ownerAvatarLocalId, frameNum, false);
                            }
                            // Never cache a pending live slice as an intentionally skipped draw.
                            sLastRiggedDrawDroppedByArenaOrBudget = true;
                            noteIncompleteRiggedDraw();
                        }
                        else
                        {
                            sBakeRedirect.hasIncompleteBake = true;
                            if (admission.rejectedByUploadCap)
                            {
                                sBakeRedirect.abortedByUploadCap = true;
                                noteFirstBakeIncompleteSubReason("upload-cap");
                            }
                            else
                            {
                                sBakeRedirect.abortedByAsyncPending = true;
                                noteFirstBakeIncompleteSubReason("async-bake-pending");
                            }
                            ++frameDeferredBakeSlices;
                        }
                        firedodoPinVboPreventColdCpuEviction(vb);
                        return;
                    }
                    commitFromAsyncResult = (sliceAction == firedodo_rigged_async_pack::AsyncSliceAction::ReadyCommitted);
                }

                if (!commitFromAsyncResult && estTriIndices >= 3u &&
                    !canAdmitRiggedSliceUpload(resolvedAvatar, packVCount, estTriIndices))
                {
                    if (useAsyncPackForThisSlice)
                    {
                        firedodo_rigged_async_pack::RiggedAsyncPacker::instance().markAvatarDeferredThisFrame(
                            ownerAvatarLocalId, frameNum);
                    }
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasIncompleteBake = true;
                        sBakeRedirect.abortedByUploadCap = true;
                        noteFirstBakeIncompleteSubReason("upload-cap");
                        ++frameDeferredBakeSlices;
                    }
                    sLastRiggedDrawDroppedByArenaOrBudget = true;
                    noteIncompleteRiggedDraw();
                    if (!sBakeRedirect.active && resolvedAvatar != nullptr && !resolvedAvatar->isSelf())
                    {
                        noteRigOwnerUploadWait(ownerAvatarLocalId, frameNum, false);
                        markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                        firedodo_d3d12_arena_indirection::noteRiggedUploadCapCrwSkip();
                    }
                    firedodoPinVboPreventColdCpuEviction(vb);
                    return;
                }
                // Paket E: Cap synchronous non-self rigged packing wall time per frame (4.0 ms,
                // always allowing >= 1 slice and never interrupting an already-admitted whole-avatar
                // commit or self avatar) so uncapped fallback sync packs cannot stall 2bAv map/emit
                // for 50-114 ms on a single frame.
                if (!commitFromAsyncResult &&
                    !gHeadlessClient &&
                    !sBakeRedirect.active &&
                    !isAdmittedCommitFrame &&
                    resolvedAvatar != nullptr &&
                    !resolvedAvatar->isSelf() &&
                    sSyncRemoteRigPackCount >= 1u &&
                    sSyncRemoteRigPackWallMs >= kMaxSyncRemoteRigPackWallMsPerFrame)
                {
                    sLastRiggedDrawDroppedByArenaOrBudget = true;
                    noteIncompleteRiggedDraw();
                    noteRigOwnerUploadWait(ownerAvatarLocalId, frameNum, false);
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    firedodo_d3d12_arena_indirection::noteRiggedUploadCapCrwSkip();
                    firedodoPinVboPreventColdCpuEviction(vb);
                    return;
                }
                // Round 50: for non-self live 3D draws about to run synchronous CPU packRiggedSliceToBuffers,
                // verify bind/skinned arena capacity BEFORE packing so saturated arenas do not burn
                // 25-37 ms/frame packing ~100 slices only to discard them in rollbackPreStagedToSlice().
                if (!commitFromAsyncResult && estTriIndices >= 3u &&
                    resolvedAvatar != nullptr && !resolvedAvatar->isSelf() && !sBakeRedirect.active &&
                    !canPlaceRiggedSliceForSyncPack(
                        preFetchedRiggedSlice, packVCount, estTriIndices, false, ownerAvatarLocalId))
                {
                    sLastRiggedDrawDroppedByArenaOrBudget = true;
                    sLastRiggedDrawDroppedByArenaFull = true;
                    noteIncompleteRiggedDraw();
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    sRiggedSliceArenaFullBackoff.record(
                        riggedSliceKey, frameNum, sRiggedBindArenaGeneration, sRiggedSliceEraseEpoch, vboSerial, vboEpoch);
                    firedodo_d3d12_arena_indirection::noteRiggedSliceBackoffRecord();
                    firedodoPinVboPreventColdCpuEviction(vb);
                    return;
                }
                sRiggedSliceArenaFullBackoff.erase(riggedSliceKey);
                if (!preFetchedRiggedSlice)
                {
                    preFetchedRiggedSlice = &sRiggedSliceCache[riggedSliceKey];
                    preFetchedRiggedSlice->lastUsedFrame = frameNum;
                    if (!sBakeRedirect.active)
                    {
                        preFetchedRiggedSlice->lastLive3DFrame = frameNum;
                    }
                    if (resolvedAvatar && resolvedAvatar->isSelf())
                    {
                        preFetchedRiggedSlice->isSelfOwner = true;
                    }
                    if (!hasMapTexIndex)
                    {
                        preFetchedRiggedSlice->cachedPrimaryTexKey = curPrimaryRiggedTexKey;
                        preFetchedRiggedSlice->cachedTexSlot = preResolvedTexSlot;
                    }
                    if (initialSelfUnreadyTexFallback)
                    {
                        preFetchedRiggedSlice->usedUnreadyTexFallback = true;
                    }
                    noteRiggedSliceOwner(ownerAvatarLocalId, riggedSliceKey, *preFetchedRiggedSlice);
                }
                D3D12CachedRiggedSlice& rSlice = *preFetchedRiggedSlice;
                if (sBakeRedirect.active)
                {
                    ++frameRiggedUploadBake;
                }
                else if (commitFromAsyncResult)
                {
                    ++frameRiggedUploadAsync;
                }
                else if (inRiggedArenaAlready)
                {
                    ++frameRiggedUploadGeom;
                }
                else
                {
                    ++frameRiggedUploadNew;
                }
                rememberBindRetirement(riggedSliceKey, rSlice,
                    inRiggedArenaAlready ? RiggedBindMiss::GeometryChanged : RiggedBindMiss::ArenaReset);
                noteRiggedBindArenaSliceDead(rSlice, frameNum);
                rSlice.riggedArenaGeneration = 0u;
                rSlice.skinnedArenaGeneration = 0u;
                rSlice.persistentSkinnedVertCount = 0u;
                rSlice.emittedIndexCount = 0u;
                rSlice.vboSerial = vboSerial;
                rSlice.vboEpoch = vboEpoch;
                noteRiggedSliceVboSerial(vboSerial, riggedSliceKey);
                rSlice.cachedSkinHash = curSkinHash;
                rSlice.mappedVertsPtr = baseBytePtr;
                rSlice.mappedIdxPtr = curMappedIdxPtr;
                rSlice.cachedSkinInfo = info->mSkinInfo.get();
                rSlice.contentHash = baseContentHash;
                rSlice.hiddenVertsHash = curHiddenVertsHash;
                rSlice.vStart = vStart;
                rSlice.vCount = packVCount;
                rSlice.genLodLevel = genLodLevel;
                rSlice.isAlphaOrMaskSlice = isAlphaOrMaskDraw;
                rSlice.sourceVCount = vCount;
                rSlice.genLodKey = genLodKey;
                rSlice.iOffset = iOffset;
                rSlice.iCount = iCount;
                rSlice.skinPaletteCount = skinPaletteCount;
                rSlice.uvXformHash = uvXformHash;
                rSlice.cachedPbrRoleUvBasis = pbrRoleUvBasis;
                rSlice.vertexAlphaFlag = vertexColorAlphaIsTransparency;
                rSlice.hasMapTexIndexFlag = hasMapTexIndex;
                rSlice.hasValidBounds = false;
                rSlice.lastEmittedFrame = 0u;
                rSlice.lastGpuSkinnedFrame = 0u;
                rSlice.lastGpuSkinnedPoseHash = 0u;
                rSlice.usePreviousSkinnedPosition = false;
                std::vector<D3D12NativeSceneVertex>().swap(rSlice.skinnedVerts);
                std::vector<D3D12PreunpackedRiggedWeight>().swap(rSlice.unpackedWeights);

                auto assignPackedMetadataToSlice = [&](
                    const std::vector<firedodo_rigged_async_pack::RiggedJointBindBox>& boxes,
                    const std::vector<firedodo_rigged_async_pack::RiggedSubBatchRange>& batches,
                    std::uint8_t maxAlpha) {
                    rSlice.maxVertAlpha = maxAlpha;
                    rSlice.jointBindBoxes.clear();
                    rSlice.jointBindBoxes.reserve(boxes.size());
                    for (const auto& jb : boxes)
                    {
                        rSlice.jointBindBoxes.push_back(D3D12RiggedJointBindAabb{jb.jointIdx, jb.minP, jb.maxP});
                    }
                    if (rSlice.jointBindBoxes.capacity() > boxes.size() + 8u)
                    {
                        rSlice.jointBindBoxes.shrink_to_fit();
                    }
                    rSlice.subBatches.clear();
                    rSlice.subBatches.reserve(batches.size());
                    for (const auto& sb : batches)
                    {
                        rSlice.subBatches.push_back(D3D12RiggedSubBatch{sb.texIndex, sb.firstIndexInSlice, sb.indexCount});
                    }
                    rSlice.subBatches.shrink_to_fit();
                };

                if (commitFromAsyncResult)
                {
                    assignPackedMetadataToSlice(
                        asyncPackedResult.jointBindBoxes,
                        asyncPackedResult.subBatches,
                        asyncPackedResult.maxVertAlpha);
                    stageAsyncPackedRiggedSliceToDelta(
                        rSlice,
                        asyncPackedResult,
                        preStagedVerts,
                        preStagedIndices,
                        preStagedVertOff,
                        preStagedIdxOff);
                }
                else
                {
                    const bool trackRemoteSyncPackTime =
                        !gHeadlessClient && !sBakeRedirect.active &&
                        resolvedAvatar != nullptr && !resolvedAvatar->isSelf();
                    const auto tSyncRigPackStart = trackRemoteSyncPackTime
                        ? std::chrono::steady_clock::now()
                        : std::chrono::steady_clock::time_point{};
                    const bool directDeltaBuild = !hasMapTexIndex && (packVCount >= 3u) && (packICount >= 3u);
                    GpuRiggedBindVertex64* dstBindVerts = nullptr;
                    if (directDeltaBuild)
                    {
                        rSlice.bindVerts.clear();
                        rSlice.localIndices.clear();
                        preStagedVertOff = static_cast<U32>(sRiggedBindArenaDeltaVerts.size());
                        const std::size_t needVerts = static_cast<std::size_t>(preStagedVertOff) + packVCount;
                        if (sRiggedBindArenaDeltaVerts.capacity() < needVerts)
                        {
                            sRiggedBindArenaDeltaVerts.reserve(
                                std::max<std::size_t>({needVerts, sRiggedBindArenaDeltaVerts.capacity() * 2u, 65536u}));
                        }
                        sRiggedBindArenaDeltaVerts.resize(needVerts);
                        dstBindVerts = sRiggedBindArenaDeltaVerts.data() + preStagedVertOff;
                        preStagedVerts = packVCount;
                    }
                    else
                    {
                        if (rSlice.bindVerts.empty() && sBuildSliceBindVertsScratch.capacity() > rSlice.bindVerts.capacity())
                        {
                            sBuildSliceBindVertsScratch.clear();
                            std::swap(rSlice.bindVerts, sBuildSliceBindVertsScratch);
                        }
                        rSlice.bindVerts.resize(packVCount);
                        dstBindVerts = rSlice.bindVerts.data();
                        if (hasMapTexIndex && rSlice.localIndices.empty() &&
                            sBuildSliceLocalIndicesScratch.capacity() > rSlice.localIndices.capacity())
                        {
                            sBuildSliceLocalIndicesScratch.clear();
                            std::swap(rSlice.localIndices, sBuildSliceLocalIndicesScratch);
                        }
                        rSlice.localIndices.clear();
                    }

                    static thread_local std::vector<firedodo_rigged_async_pack::RiggedJointBindBox> sSyncJointBoxesScratch;
                    static thread_local std::vector<firedodo_rigged_async_pack::RiggedSubBatchRange> sSyncSubBatchesScratch;
                    std::uint8_t packedMaxAlpha = colBase ? 0u : 255u;
                    U32 emittedIdxCount = 0u;
                    const auto syncParallelFor = [](void*, std::size_t jobCount, void (*body)(void*, std::size_t), void* bodyCtx) {
                        auto& pool = FiredodoD3D12MultiCorePool::instance();
                        sD3D12MultiCoreWorkerCount = pool.workerCount();
                        pool.parallelFor(jobCount, [body, bodyCtx](std::size_t job) noexcept {
                            body(bodyCtx, job);
                        });
                    };
                    const auto sliceParallelFn = (packVCount >= 4096u) ? +syncParallelFor : nullptr;

                    if (directDeltaBuild)
                    {
                        preStagedIdxOff = static_cast<U32>(sRiggedBindArenaDeltaIndices.size());
                        (void)firedodo_rigged_async_pack::packRiggedSliceToBuffers(
                            srcView,
                            reinterpret_cast<firedodo_rigged_async_pack::RiggedBindVertex64*>(dstBindVerts),
                            sRiggedBindArenaDeltaIndices,
                            preStagedIdxOff,
                            emittedIdxCount,
                            sSyncJointBoxesScratch,
                            sSyncSubBatchesScratch,
                            packedMaxAlpha,
                            sliceParallelFn,
                            nullptr);
                        preStagedIndices = emittedIdxCount;
                        rSlice.emittedIndexCount = preStagedIndices;
                    }
                    else
                    {
                        (void)firedodo_rigged_async_pack::packRiggedSliceToBuffers(
                            srcView,
                            reinterpret_cast<firedodo_rigged_async_pack::RiggedBindVertex64*>(dstBindVerts),
                            rSlice.localIndices,
                            0u,
                            emittedIdxCount,
                            sSyncJointBoxesScratch,
                            sSyncSubBatchesScratch,
                            packedMaxAlpha,
                            sliceParallelFn,
                            nullptr);
                        rSlice.emittedIndexCount = emittedIdxCount;
                    }
                    assignPackedMetadataToSlice(sSyncJointBoxesScratch, sSyncSubBatchesScratch, packedMaxAlpha);
                    if (trackRemoteSyncPackTime)
                    {
                        ++sSyncRemoteRigPackCount;
                        sSyncRemoteRigPackWallMs += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - tSyncRigPackStart).count();
                    }
                }
                syncRiggedSliceHeapBytes(rSlice);
            }

            D3D12CachedRiggedSlice& rSlice = *preFetchedRiggedSlice;
            const float effectiveFaceAlphaCached = baseCol[3] *
                (vertexColorAlphaIsTransparency
                     ? (static_cast<float>(rSlice.maxVertAlpha) * (1.0f / 255.0f))
                     : 1.0f);
            activeSliceEffectiveAlpha = effectiveFaceAlphaCached;
            if ((!authoredPbrMask && !debugAlphaForDraw && effectiveFaceAlphaCached < 0.004f) || rSlice.emittedIndexCount < 3u)
            {
                if (preStagedVerts > 0u)
                {
                    if (preStagedIndices >= 3u)
                    {
                        rSlice.bindVerts.assign(
                            sRiggedBindArenaDeltaVerts.begin() + preStagedVertOff,
                            sRiggedBindArenaDeltaVerts.begin() + preStagedVertOff + preStagedVerts);
                        rSlice.localIndices.assign(
                            sRiggedBindArenaDeltaIndices.begin() + preStagedIdxOff,
                            sRiggedBindArenaDeltaIndices.begin() + preStagedIdxOff + preStagedIndices);
                        syncRiggedSliceHeapBytes(rSlice);
                    }
                    sRiggedBindArenaDeltaVerts.resize(preStagedVertOff);
                    sRiggedBindArenaDeltaIndices.resize(preStagedIdxOff);
                }
                markVbRangeIntentionallySkipped();
                return;
            }

            const bool inRiggedArena = ensureSliceInRiggedBindArena(
                rSlice, riggedSliceKey, resolvedAvatar,
                preStagedVerts, preStagedIndices, preStagedVertOff, preStagedIdxOff);
            const bool stagingOnlyBake = sBakeRedirect.active && isFirstBakeStagingOnly();
            const bool hasPersistentSkinnedSlot =
                inRiggedArena && (stagingOnlyBake || ensureSlicePersistentSkinnedSlot(rSlice, rSlice.vCount));
            const bool canGpuSkinThisSlice = inRiggedArena && hasPersistentSkinnedSlot;
            if (!canGpuSkinThisSlice)
            {
                const bool lateAsyncImpostorTransition =
                    rTopologyValid &&
                    asyncRiggedPackAllowedForRemote &&
                    !sBakeRedirect.active && !cacheOnly &&
                    ownerAvatarLocalId != 0u && resolvedAvatar != nullptr && !resolvedAvatar->isSelf() &&
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().isInImpostorTransition(
                        ownerAvatarLocalId, sRiggedBindArenaGeneration);
                if ((isAvatarAsyncImpostorTransition || isNewlyDecloudedAsyncLoad || lateAsyncImpostorTransition) &&
                    !sBakeRedirect.active && !cacheOnly &&
                    ownerAvatarLocalId != 0u && resolvedAvatar != nullptr && !resolvedAvatar->isSelf())
                {
                    // Prevent half-3D during Impostor -> 3D transition if any sibling slice fails
                    // arena/slot allocation: restore uncommitted async slice into the ready batch
                    // so endFrame() preserves it without repacking, and mark deferred for compaction.
                    if (commitFromAsyncResult && asyncPackedResult.valid)
                    {
                        (void)firedodo_rigged_async_pack::RiggedAsyncPacker::instance().unconsumeReadySlice(
                            ownerAvatarLocalId, riggedSliceKey, std::move(asyncPackedResult));
                    }
                    firedodo_rigged_async_pack::RiggedAsyncPacker::instance().markAvatarDeferredThisFrame(
                        ownerAvatarLocalId, frameNum);
                    firedodoPinVboPreventColdCpuEviction(vb);
                    return;
                }
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason(inRiggedArena ? "skinned-slot-alloc" : "bind-arena-alloc");
                }
            }

            if (canGpuSkinThisSlice)
            {
                // If this suppressed impostor bake already aborted (upload cap / async pending),
                // all impostorBakeDraws for this avatar will be discarded — skip wasted palette/skin/tex work.
                if (sBakeRedirect.active &&
                    sBakeRedirect.suppressMainScene &&
                    (sBakeRedirect.abortedByUploadCap || sBakeRedirect.abortedByAsyncPending))
                {
                    if (vb != nullptr)
                    {
                        noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
                    }
                    return;
                }
                if (resolvedAvatar && !resolvedAvatar->isDead())
                {
                    const U32 admAvId = static_cast<U32>(resolvedAvatar->getLocalID());
                    if (admAvId != 0u)
                    {
                        sFrameAdmittedUploadAvatarIds.insert(admAvId);
                    }
                }
                if (genLodAvatar && !sBakeRedirect.active && !cacheOnly)
                {
                    const genlod::DrawnReason drawnReason = genlod::classifyDrawnSlice(
                        rSlice.genLodLevel, genSimplifiable, iCount / 3u, genLodKey, genDesiredLevel, genState,
                        genReadyLevel);
                    genlod::noteDrawnSlice(riggedSliceKey, rSlice.genLodLevel, rSlice.vCount,
                                           rSlice.emittedIndexCount / 3u, drawnReason, frameNum);
                }
                // Round 28c: the owner's skin cadence from the crowd prepass, so every part of an
                // avatar refreshes on the same frames. Impostor bakes capture the current pose.
                U32 effSkinCadence = 1u;
                U32 avatarStagger = localObjId;
                if (resolvedAvatar && !sBakeRedirect.active)
                {
                    namespace skin = firedodo_d3d12_avatar_skin_cadence;
                    if (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
                    {
                        effSkinCadence = sRoFrameAvatarDecisions[ownerDecIdx].skinCadence;
                        avatarStagger = sRoFrameAvatarDecisions[ownerDecIdx].skinStagger;
                    }
                    else
                    {
                        skin::Input skinIn;
                        skinIn.self = resolvedAvatar->isSelf();
                        skinIn.forceFullRate = skin::fullRateSkinningRequested();
                        skinIn.near3D = resolvedAvatar->isD3D12Near3D();
                        skinIn.distSq = computedDrawDistSq;
                        skinIn.throttleFrames = skin::fallbackThrottleFrames(computedDrawDistSq);
                        skinIn.active3DCrowd = sActive3DCrowdCountThisFrame;
                        skinIn.decisionCount = sRoFrameAvatarDecisions.size();
                        effSkinCadence = skin::cadence(skinIn);
                        if (resolvedAvatar->isControlAvatar())
                        {
                            LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(resolvedAvatar);
                            LLVOAvatar* ctrlOwner = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                            skin::AnimeshCadenceInput animIn{};
                            animIn.isControlAvatar = true;
                            animIn.isAttachedToAvatar = (ctrlOwner != nullptr);
                            animIn.attachedOwnerIsSelf = (ctrlOwner != nullptr && ctrlOwner->isSelf());
                            animIn.distSq = computedDrawDistSq;
                            effSkinCadence = skin::resolveAnimeshSkinCadence(animIn, effSkinCadence);
                        }
                        avatarStagger = skin::avatarStagger(reinterpret_cast<std::uintptr_t>(resolvedAvatar),
                                                            static_cast<U32>(resolvedAvatar->getLocalID()));
                    }
                }
                const bool allowPoseRefreshThisFrame =
                    firedodo_d3d12_avatar_skin_cadence::refreshesThisFrame(effSkinCadence, frameNum, avatarStagger);
                const bool allowPrevVelocityPalette = effSkinCadence <= 1u && !sBakeRedirect.active;

                const bool canSkipThrottledPaletteResolve =
                    !allowPoseRefreshThisFrame &&
                    rTopologyValid &&
                    rSlice.hasValidBounds &&
                    rSlice.lastGpuSkinnedFrame != 0u &&
                    rSlice.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                    rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration;

                std::uint64_t fullPalettePoseHash = rSlice.lastGpuSkinnedPoseHash;
                std::uint64_t skinPaletteHash = rSlice.skinPaletteHash;
                if (stagingOnlyBake)
                {
                    // Multi-frame staging only validates bind residency, materials and textures.
                    // Live palette resolution, bounds, skinned-slot allocation and GPU skinning
                    // run coherently on the single publication frame.
                }
                else if (canSkipThrottledPaletteResolve)
                {
                    sP23ThrottledPaletteUpdatesSkippedTotal.fetch_add(1u, std::memory_order_relaxed);
                }
                else
                {
                    cachedAvatarPaletteEntry = resolveFrameAvatarSkinPalette(resolvedAvatar, info->mSkinInfo.get());
                    if (!cachedAvatarPaletteEntry || !cachedAvatarPaletteEntry->palettePtr ||
                        cachedAvatarPaletteEntry->paletteJointCount == 0u)
                    {
                        if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasIncompleteBake = true;
                            noteFirstBakeIncompleteSubReason("no-skin-palette");
                        }
                        return;
                    }
                    skinPalette = cachedAvatarPaletteEntry->palettePtr;
                    skinPaletteCount = cachedAvatarPaletteEntry->paletteJointCount;
                    fullPalettePoseHash = cachedAvatarPaletteEntry->palettePoseHash;
                    if (fullPalettePoseHash == 0u && skinPalette != nullptr && skinPaletteCount > 0u)
                    {
                        fullPalettePoseHash = 14695981039346656037ULL;
                        for (U32 bi = 0u; bi < skinPaletteCount; ++bi)
                        {
                            fullPalettePoseHash = hashQuantizedBoneMatrix3x4(fullPalettePoseHash, skinPalette[bi].getF32ptr());
                        }
                        if (fullPalettePoseHash == 0u) fullPalettePoseHash = 1ULL;
                    }
                    skinPaletteHash = (fullPalettePoseHash != 0u)
                        ? fullPalettePoseHash
                        : rSlice.skinPaletteHash;
                    if (fullPalettePoseHash != 0u &&
                        rSlice.lastVerifiedFullPalHash == fullPalettePoseHash &&
                        rSlice.hasValidBounds &&
                        rSlice.skinPaletteHash != 0u)
                    {
                        skinPaletteHash = rSlice.skinPaletteHash;
                    }
                    else if (!rSlice.jointBindBoxes.empty() && skinPalette != nullptr && skinPaletteCount > 0u)
                    {
                        std::uint64_t weightedHash = 14695981039346656037ULL;
                        const std::uint32_t* preHashes =
                            (cachedAvatarPaletteEntry && cachedAvatarPaletteEntry->jointQuantHashCount > 0u)
                                ? cachedAvatarPaletteEntry->jointQuantHashes32.data()
                                : nullptr;
                        const U32 preHashCount = preHashes ? cachedAvatarPaletteEntry->jointQuantHashCount : 0u;
                        for (const auto& jb : rSlice.jointBindBoxes)
                        {
                            if (jb.jointIdx < skinPaletteCount)
                            {
                                const U32 jIdx = jb.jointIdx;
                                weightedHash = (weightedHash ^ static_cast<std::uint64_t>(jIdx)) * 1099511628211ULL;
                                if (jIdx < preHashCount)
                                {
                                    weightedHash = (weightedHash ^ static_cast<std::uint64_t>(preHashes[jIdx])) * 1099511628211ULL;
                                }
                                else
                                {
                                    weightedHash = hashQuantizedBoneMatrix3x4(weightedHash, skinPalette[jIdx].getF32ptr());
                                }
                            }
                        }
                        skinPaletteHash = (weightedHash != 0u) ? weightedHash : 1ULL;
                        rSlice.lastVerifiedFullPalHash = fullPalettePoseHash;
                    }
                    else
                    {
                        rSlice.lastVerifiedFullPalHash = fullPalettePoseHash;
                    }
                }

                const bool needBoundsUpdate =
                    !stagingOnlyBake &&
                    !canSkipThrottledPaletteResolve &&
                    (!rSlice.hasValidBounds ||
                     !rTopologyValid ||
                     (allowPoseRefreshThisFrame && rSlice.skinPaletteHash != skinPaletteHash));
                if (needBoundsUpdate)
                {
                    rSlice.hasValidBounds = false;
                    float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                    float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                    for (const auto& jb : rSlice.jointBindBoxes)
                    {
                        const U32 jIdx = std::min<U32>(jb.jointIdx, skinPaletteCount - 1u);
                        const F32* m = skinPalette[jIdx].getF32ptr();
                        const float cx = 0.5f * (jb.minP[0] + jb.maxP[0]);
                        const float cy = 0.5f * (jb.minP[1] + jb.maxP[1]);
                        const float cz = 0.5f * (jb.minP[2] + jb.maxP[2]);
                        const float hx = 0.5f * std::max(0.0f, jb.maxP[0] - jb.minP[0]);
                        const float hy = 0.5f * std::max(0.0f, jb.maxP[1] - jb.minP[1]);
                        const float hz = 0.5f * std::max(0.0f, jb.maxP[2] - jb.minP[2]);
                        const float wcx = cx * m[0] + cy * m[4] + cz * m[8] + m[12];
                        const float wcy = cx * m[1] + cy * m[5] + cz * m[9] + m[13];
                        const float wcz = cx * m[2] + cy * m[6] + cz * m[10] + m[14];
                        const float whx = hx * std::fabs(m[0]) + hy * std::fabs(m[4]) + hz * std::fabs(m[8]);
                        const float why = hx * std::fabs(m[1]) + hy * std::fabs(m[5]) + hz * std::fabs(m[9]);
                        const float whz = hx * std::fabs(m[2]) + hy * std::fabs(m[6]) + hz * std::fabs(m[10]);
                        if (std::isfinite(wcx) && std::isfinite(wcy) && std::isfinite(wcz) &&
                            std::isfinite(whx) && std::isfinite(why) && std::isfinite(whz))
                        {
                            minWx = std::min(minWx, wcx - whx);
                            minWy = std::min(minWy, wcy - why);
                            minWz = std::min(minWz, wcz - whz);
                            maxWx = std::max(maxWx, wcx + whx);
                            maxWy = std::max(maxWy, wcy + why);
                            maxWz = std::max(maxWz, wcz + whz);
                        }
                    }
                    const bool finiteGeomBox =
                        (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz) &&
                        std::isfinite(minWx) && std::isfinite(minWy) && std::isfinite(minWz) &&
                        std::isfinite(maxWx) && std::isfinite(maxWy) && std::isfinite(maxWz);
                    const float geomMaxExt = finiteGeomBox
                        ? (0.5f * std::max({maxWx - minWx, maxWy - minWy, maxWz - minWz}))
                        : 0.0f;
                    if (finiteGeomBox && std::isfinite(geomMaxExt) && geomMaxExt > 1e-5f)
                    {
                        rSlice.geomMaxHalfExtent = geomMaxExt;
                        const float refCx = 0.5f * (minWx + maxWx);
                        const float refCy = 0.5f * (minWy + maxWy);
                        const float refCz = 0.5f * (minWz + maxWz);
                        if (cachedAvatarPaletteEntry && cachedAvatarPaletteEntry->hasJointWorldBBox)
                        {
                            unionRiggedEnvelopePoint(
                                cachedAvatarPaletteEntry->jointWorldMin[0],
                                cachedAvatarPaletteEntry->jointWorldMin[1],
                                cachedAvatarPaletteEntry->jointWorldMin[2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.0f, 0.0f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            unionRiggedEnvelopePoint(
                                cachedAvatarPaletteEntry->jointWorldMax[0],
                                cachedAvatarPaletteEntry->jointWorldMax[1],
                                cachedAvatarPaletteEntry->jointWorldMax[2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.0f, 0.0f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        }
                        else
                        {
                            for (U32 bi = 0u; bi < skinPaletteCount; ++bi)
                            {
                                const F32* pm = skinPalette[bi].getF32ptr();
                                unionRiggedEnvelopePoint(
                                    pm[12], pm[13], pm[14],
                                    refCx, refCy, refCz,
                                    8.0f * 8.0f, 0.0f, 0.0f,
                                    minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                            const LLMeshSkinInfo* skinInfo = info->mSkinInfo.get();
                            if (skinInfo && skinInfo->mJointNumsInitialized && resolvedAvatar && !resolvedAvatar->isDead())
                            {
                                const std::size_t skelCount = resolvedAvatar->getSkeletonJointCount();
                                const std::size_t jointNumsCount = skinInfo->mJointNums.size();
                                for (const auto& jb : rSlice.jointBindBoxes)
                                {
                                    const std::size_t jIdx = static_cast<std::size_t>(jb.jointIdx);
                                    if (jIdx < jointNumsCount)
                                    {
                                        const S32 jNum = skinInfo->mJointNums[jIdx];
                                        if (jNum >= 0 && static_cast<std::size_t>(jNum) < skelCount)
                                        {
                                            if (LLJoint* skJoint = resolvedAvatar->getSkeletonJoint(jNum))
                                            {
                                                const auto& jm = skJoint->getWorldMatrix().mMatrix;
                                                unionRiggedEnvelopePoint(
                                                    jm[3][0], jm[3][1], jm[3][2],
                                                    refCx, refCy, refCz,
                                                    12.0f * 12.0f, 0.0f, 0.0f,
                                                    minWx, minWy, minWz, maxWx, maxWy, maxWz);
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        std::array<float, 3> pelvisW{};
                        std::array<float, 3> rootW{};
                        bool hasPelvisW = false;
                        bool hasRootW = false;
                        if (cachedAvatarPaletteEntry)
                        {
                            pelvisW = cachedAvatarPaletteEntry->pelvisWorld;
                            rootW = cachedAvatarPaletteEntry->rootWorld;
                            hasPelvisW = cachedAvatarPaletteEntry->hasPelvisWorld;
                            hasRootW = cachedAvatarPaletteEntry->hasRootWorld;
                        }
                        else
                        {
                            resolveAvatarPelvisAndRootWorld(resolvedAvatar, pelvisW, hasPelvisW, rootW, hasRootW);
                        }
                        if (hasPelvisW)
                        {
                            unionRiggedEnvelopePoint(
                                pelvisW[0], pelvisW[1], pelvisW[2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.20f, 0.25f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        }
                        if (hasRootW)
                        {
                            unionRiggedEnvelopePoint(
                                rootW[0], rootW[1], rootW[2],
                                refCx, refCy, refCz,
                                12.0f * 12.0f, 0.20f, 0.25f,
                                minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        }
                        if (cachedAvatarPaletteEntry && cachedAvatarPaletteEntry->hasAnchorJumpDelta)
                        {
                            const float adx = cachedAvatarPaletteEntry->anchorJumpDelta[0];
                            const float ady = cachedAvatarPaletteEntry->anchorJumpDelta[1];
                            const float adz = cachedAvatarPaletteEntry->anchorJumpDelta[2];
                            minWx = std::min(minWx, minWx - adx);
                            minWy = std::min(minWy, minWy - ady);
                            minWz = std::min(minWz, minWz - adz);
                            maxWx = std::max(maxWx, maxWx - adx);
                            maxWy = std::max(maxWy, maxWy - ady);
                            maxWz = std::max(maxWz, maxWz - adz);
                        }
                        rSlice.hasValidBounds = finalizeConservativeRiggedAabb(
                            minWx, minWy, minWz,
                            maxWx, maxWy, maxWz,
                            rSlice.worldCenter,
                            rSlice.worldHalfExtents);
                    }
                    if (!rSlice.hasValidBounds)
                    {
                        // Avatar-anchored conservative fallback AABB so collapsed/degenerate
                        // jointBindBoxes never leave hasValidBounds=false and cause infinite replayMiss loops.
                        std::array<float, 3> fbCenter{};
                        bool hasFbCenter = false;
                        if (cachedAvatarPaletteEntry && cachedAvatarPaletteEntry->hasPelvisWorld)
                        {
                            fbCenter = cachedAvatarPaletteEntry->pelvisWorld;
                            hasFbCenter = true;
                        }
                        else if (cachedAvatarPaletteEntry && cachedAvatarPaletteEntry->hasRootWorld)
                        {
                            fbCenter = cachedAvatarPaletteEntry->rootWorld;
                            hasFbCenter = true;
                        }
                        else if (resolvedAvatar && !resolvedAvatar->isDead())
                        {
                            const LLVector3 avPos = resolvedAvatar->getRenderPosition();
                            if (std::isfinite(avPos.mV[0]) && std::isfinite(avPos.mV[1]) && std::isfinite(avPos.mV[2]))
                            {
                                fbCenter = {avPos.mV[0], avPos.mV[1], avPos.mV[2]};
                                hasFbCenter = true;
                            }
                        }
                        if (hasFbCenter &&
                            std::isfinite(fbCenter[0]) && std::isfinite(fbCenter[1]) && std::isfinite(fbCenter[2]))
                        {
                            rSlice.worldCenter = fbCenter;
                            rSlice.worldHalfExtents = {1.0f, 1.0f, 1.25f};
                            rSlice.hasValidBounds = true;
                        }
                    }
                    rSlice.skinPaletteHash = skinPaletteHash;
                    rSlice.lastSkinFrame = frameNum;
                }

                if (effectiveDrawMode == 0u && (((poolType == LLDrawPool::POOL_ALPHA || drawMode == 2u) && vertexColorAlphaIsTransparency && rSlice.maxVertAlpha < 250u) || baseCol[3] < 0.98f))
                {
                    effectiveDrawMode = 2u;
                }

                auto isRiggedSlotFullResEnough = [&](U32 slotIdx, LLViewerTexture* texObj) noexcept -> bool {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slotIdx);
                    if (wi >= kDirectNativeWorldTexSlotCount) return false;
                    const U32 goalCap = (texResolverPtr->activeDrawScreenGoalDim != 0u) ? texResolverPtr->activeDrawScreenGoalDim : kDirectNativeWorldTexDim;
                    const U32 maxDim = info->mGLTFMaterial.notNull()
                        ? nativePbrTextureEffectiveGoalDim(texObj, pbrQualityGoalDim)
                        : goalCap;
                    const U32 fullExt = texObj
                        ? static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()))
                        : 0u;
                    const bool confirmedSmall =
                        texObj != nullptr && fullExt > 0u &&
                        (texObj->getDiscardLevel() == 0 ||
                         ((texObj->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                           texObj->getType() == LLViewerTexture::LOD_TEXTURE) &&
                          !static_cast<const LLViewerFetchedTexture*>(texObj)->isFetching() &&
                          static_cast<const LLViewerFetchedTexture*>(texObj)->getRawImageLevel() <= 0));
                    const U32 targetExt = (fullExt > 64u || confirmedSmall) ? std::min<U32>(maxDim, fullExt) : std::min<U32>(maxDim, 1024u);
                    return nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) >= targetExt;
                };
                const U32 curSecCommitSerial =
                    nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
                const bool rSecondaryBackoffActive =
                    rTopologyValid &&
                    (rSlice.lastSecondaryPollCommitSerial == curSecCommitSerial) &&
                    (frameNum < rSlice.nextSecondaryPollFrame);
                const bool rSecondaryKeysMatch = secondaryTextureKeysStillMatch(
                    rSlice.cachedNormalTexSlot, rSlice.cachedOrmTexSlot, rSlice.cachedEmissiveTexSlot);
                bool rSecondaryResidentIntact = rSecondaryKeysMatch;
                if (!rSecondaryResidentIntact && rSecondaryBackoffActive)
                {
                    // Allow short backoff on slot-0 (missing/unloaded) secondary maps when no world textures
                    // committed and every already-resident secondary slot still matches its key.
                    auto residentOrZeroMatches = [&](U32 slot, U64 key, bool isNorm) noexcept -> bool {
                        if (slot == 0u) return true;
                        return cachedWorldTextureSlotMatchesKey(slot, key, isNorm);
                    };
                    if (info->mGLTFMaterial.notNull())
                    {
                        LLViewerTexture* nTex = peekGltfSecondaryTexture(
                            LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture);
                        LLViewerTexture* oTex = peekGltfSecondaryTexture(
                            LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture);
                        LLViewerTexture* eTex = peekGltfSecondaryTexture(
                            LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture);
                        rSecondaryResidentIntact =
                            residentOrZeroMatches(rSlice.cachedNormalTexSlot, worldTextureKeyForTex(nTex), true) &&
                            residentOrZeroMatches(rSlice.cachedOrmTexSlot, worldTextureKeyForTex(oTex), false) &&
                            residentOrZeroMatches(rSlice.cachedEmissiveTexSlot, worldTextureKeyForTex(eTex), false);
                    }
                    else
                    {
                        rSecondaryResidentIntact =
                            residentOrZeroMatches(rSlice.cachedNormalTexSlot, worldTextureKeyForTex(info->mNormalMap.get()), true) &&
                            residentOrZeroMatches(rSlice.cachedOrmTexSlot, worldTextureKeyForTex(info->mSpecularMap.get()), false) &&
                            residentOrZeroMatches(rSlice.cachedEmissiveTexSlot, 0u, false);
                    }
                }
                const bool rHasUnresolvedSecondaryTex =
                    !rSecondaryBackoffActive &&
                    (((frameNum + static_cast<U32>(riggedSliceKey)) & 3u) == 0u) &&
                    ((info->mGLTFMaterial.notNull() &&
                      (((info->mGLTFMaterial->mNormalTexture.notNull() || info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].notNull()) && !isRiggedSlotFullResEnough(rSlice.cachedNormalTexSlot, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL, info->mGLTFMaterial->mNormalTexture))) ||
                       ((info->mGLTFMaterial->mMetallicRoughnessTexture.notNull() || info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull()) && !isRiggedSlotFullResEnough(rSlice.cachedOrmTexSlot, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS, info->mGLTFMaterial->mMetallicRoughnessTexture))) ||
                       ((info->mGLTFMaterial->mEmissiveTexture.notNull() || info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull()) && !isRiggedSlotFullResEnough(rSlice.cachedEmissiveTexSlot, peekGltfSecondaryTexture(LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE, info->mGLTFMaterial->mEmissiveTexture))))) ||
                     (info->mGLTFMaterial.isNull() &&
                      ((info->mNormalMap.notNull() && !isRiggedSlotFullResEnough(rSlice.cachedNormalTexSlot, info->mNormalMap.get())) ||
                       (info->mSpecularMap.notNull() && !isRiggedSlotFullResEnough(rSlice.cachedOrmTexSlot, info->mSpecularMap.get())))));
                const bool rReuseSecondaryTex =
                    rSecondaryResidentIntact &&
                    rTopologyValid &&
                    !rHasUnresolvedSecondaryTex &&
                    (rSecondaryBackoffActive || !(((matFlags & 4096u) != 0u) && rSlice.cachedOrmTexSlot == 0u));
                if (rReuseSecondaryTex)
                {
                    normalTexSlot = rSlice.cachedNormalTexSlot;
                    ormTexSlot = rSlice.cachedOrmTexSlot;
                    emissiveTexSlot = rSlice.cachedEmissiveTexSlot;
                    touchWorldTexSlotFrame(normalTexSlot);
                    touchWorldTexSlotFrame(ormTexSlot);
                    touchWorldTexSlotFrame(emissiveTexSlot);
                    matFlags = (rSlice.cachedMaterialFlags & ~(kPbrAuthoredTextureAnimation | kPbrSingleSidedBlend | kPbrAuthoredMask | kFiredodoGpuSkinnedArenaFlag | kSceneMatFlagUnlitFullbright)) |
                        (matFlags & (32u | 64u | 1024u | 4096u | kPbrAuthoredTextureAnimation | kPbrSingleSidedBlend | kPbrAuthoredMask | kSceneMatFlagUnlitFullbright));
                    rSlice.cachedMaterialFlags = matFlags;
                }
                else
                {
                    resolveSecondaryMaterialTextures();
                    rSlice.cachedNormalTexSlot = normalTexSlot;
                    rSlice.cachedOrmTexSlot = ormTexSlot;
                    rSlice.cachedEmissiveTexSlot = emissiveTexSlot;
                    rSlice.cachedMaterialFlags = matFlags;
                    rSlice.lastSecondaryPollCommitSerial = curSecCommitSerial;
                    rSlice.nextSecondaryPollFrame = frameNum + 8u;
                }

                const std::array<float, 16> riggedWorldMatCamRel = {
                    1.0f, 0.0f, 0.0f, -camOriginArr[0],
                    0.0f, 1.0f, 0.0f, -camOriginArr[1],
                    0.0f, 0.0f, 1.0f, -camOriginArr[2],
                    0.0f, 0.0f, 0.0f,  1.0f};

                if (hasMapTexIndex)
                {
                    bool anyRiggedSubAdded = false;
                    bool anyRiggedSubSkippedUnloaded = false;
                    bool anyRiggedSubUsedUnreadyFallback = false;
                    for (auto& sb : rSlice.subBatches)
                    {
                        if (sb.indexCount < 3u || mergedDraws.size() >= kMaxDirectNativeSceneDraws)
                        {
                            continue;
                        }
                        LLViewerTexture* bucketTex = (sb.texIndex < numTexList)
                            ? info->mTextureList[sb.texIndex].get()
                            : nullptr;
                        if (!bucketTex) bucketTex = primaryTex;
                        if (!debugAlphaForDraw &&
                            info->mGLTFMaterial.isNull() &&
                            (effectiveDrawMode != 0u || canAutoPromoteTexMask) &&
                            isBuiltInInvisibleTexture(bucketTex))
                        {
                            continue;
                        }
                        const U64 bucketTexKey = worldTextureKeyForTex(bucketTex);
                        if (isAvatarBc7QualitySurface && bucketTex != nullptr && !isFoliageDrawPool)
                        {
                            firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(bucketTexKey);
                        }
                        const U32 prevBucketLiveSlot =
                            (bucketTex != nullptr &&
                             sb.cachedTexKey == bucketTexKey &&
                             isRiggedWorldSlotStillLiveForTex(bucketTex, sb.cachedTexSlot, false))
                                ? sb.cachedTexSlot
                                : 0u;
                        U32 bucketSlot =
                            (bucketTex != nullptr &&
                             sb.cachedTexKey == bucketTexKey &&
                             isCachedRiggedTexSlotValid(bucketTex, sb.cachedTexSlot, false))
                                ? sb.cachedTexSlot
                                : resolveWorldTextureSrvSlot(
                                      bucketTex, 0u, isPriorityRiggedSurface, pbrQualityGoalDim, false, requiresRiggedOrUncachedAlpha);
                        if (prevBucketLiveSlot != 0u && !firedodoIsWorldTexSrvSlot(bucketSlot))
                        {
                            bucketSlot = prevBucketLiveSlot;
                            sFas17SceneTelemetry.riggedTexPollRetainedValidSlotTotal.fetch_add(1u, std::memory_order_relaxed);
                        }
                        sb.cachedTexKey = bucketTexKey;
                        sb.cachedTexSlot = bucketSlot;
                        noteRiggedBakeTexReadiness(bucketTex, bucketSlot);
                        if (!debugAlphaForDraw &&
                            info->mGLTFMaterial.isNull() &&
                            !blendIgnoresSrcAlpha &&
                            effectiveDrawMode != 0u &&
                            texSlotIsFullyTransparent(bucketSlot))
                        {
                            if (bucketTex != nullptr)
                            {
                                boostUnloadedTexUncached(bucketTex);
                            }
                            continue;
                        }
                        if (bucketTex != nullptr &&
                            (effectiveDrawMode == 1u || effectiveDrawMode == 2u ||
                             canAutoPromoteTexMask || canPromoteBlinnAlphaBlend))
                        {
                            markAndBoostVisibleAlphaOrMaskTex(bucketTex, bucketTexKey, bucketSlot);
                        }
                        const bool isSelfRiggedSub =
                            (isRiggedDraw || skinPalette != nullptr) && resolvedAvatar && resolvedAvatar->isSelf();
                        if (bucketTex != nullptr && bucketSlot == 2u && skipUnloadedTextureDraw)
                        {
                            boostUnloadedTexUncached(bucketTex);
                            if (isSelfRiggedSub)
                            {
                                noteAndBoostSelfAvatarTex(bucketTex);
                                bucketSlot = 0u;
                            }
                            else
                            {
                                if (sBakeRedirect.active)
                                {
                                    sBakeRedirect.hasUnreadyTextures = true;
                                    noteBakeTextureWait(bucketTex, bucketSlot, "rig-sub-unloaded");
                                    sBakeRedirect.hasIncompleteBake = true;
                                    noteFirstBakeIncompleteSubReason("unready-tex-sub");
                                }
                                anyRiggedSubSkippedUnloaded = true;
                                continue;
                            }
                        }
                        U32 bucketDrawMode = effectiveDrawMode;
                        float bucketAlphaCutoff = resolvedAlphaCutoff;
                        if ((bucketDrawMode == 0u || bucketDrawMode == 2u) &&
                            canPromoteBomSolidBodyMask &&
                            isBomBakedBodyMaskTex(bucketTex) &&
                            (texSlotIsMasked(bucketSlot) ||
                             (isCoreSolidBomBodyTex(bucketTex) &&
                              bucketSlot > 2u &&
                              !texSlotIsFullyTransparent(bucketSlot) &&
                              texSlotHasAlphaChannel(bucketSlot, bucketTex))))
                        {
                            bucketDrawMode = 1u;
                            bucketAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
                        }
                        else if (bucketDrawMode == 2u &&
                                 canPromoteBomSolidBodyMask &&
                                 isBomBakedBodyMaskTex(bucketTex) &&
                                 bucketSlot > 2u &&
                                 !texSlotIsFullyTransparent(bucketSlot) &&
                                 !texSlotHasAlphaChannel(bucketSlot, bucketTex))
                        {
                            bucketDrawMode = 0u;
                            bucketAlphaCutoff = 0.0f;
                        }
                        else if (bucketDrawMode == 0u && canAutoPromoteTexMask && texSlotIsMasked(bucketSlot))
                        {
                            if (isBomBakedBodyMaskTex(bucketTex))
                            {
                                bucketDrawMode = 1u;
                                bucketAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                            }
                            else
                            {
                                bucketDrawMode = 2u;
                                bucketAlphaCutoff = 0.01f;
                            }
                        }
                        else if (bucketDrawMode == 0u &&
                                 canPromoteBlinnAlphaBlend &&
                                 texSlotHasAlphaChannel(bucketSlot, bucketTex))
                        {
                            bucketDrawMode = 2u;
                            bucketAlphaCutoff = 0.01f;
                        }
                        const bool allowBucketGlass =
                            hasExplicitBlinnAlphaBlend &&
                            baseCol[3] < 0.99f &&
                            isBlankOrDefaultBlendTex(bucketTex);
                        if ((bucketSlot == 2u || bucketSlot == 0u) &&
                            !allowBucketGlass &&
                            (bucketDrawMode == 1u || (bucketDrawMode == 2u && bucketTex != nullptr)))
                        {
                            if (bucketTex != nullptr)
                            {
                                boostUnloadedTexUncached(bucketTex);
                                if (isSelfRiggedSub && !sBakeRedirect.active)
                                {
                                    noteAndBoostSelfAvatarTex(bucketTex);
                                    bucketSlot = 0u;
                                    bucketDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                                    bucketAlphaCutoff = 0.0f;
                                    rSlice.usedUnreadyTexFallback = true;
                                    anyRiggedSubUsedUnreadyFallback = true;
                                }
                                else if (sBakeRedirect.active)
                                {
                                    sBakeRedirect.hasUnreadyTextures = true;
                                    noteBakeTextureWait(bucketTex, bucketSlot, "rig-sub-fallback");
                                    sBakeRedirect.hasIncompleteBake = true;
                                    noteFirstBakeIncompleteSubReason("unready-tex-sub");
                                    anyRiggedSubSkippedUnloaded = true;
                                    continue;
                                }
                                else
                                {
                                    anyRiggedSubSkippedUnloaded = true;
                                    continue;
                                }
                            }
                            else
                            {
                                bucketDrawMode = 0u;
                                bucketAlphaCutoff = 0.0f;
                            }
                        }
                        if (bucketDrawMode == 1u)
                        {
                            if (!authoredPbrMask)
                            {
                                bucketAlphaCutoff = std::clamp(bucketAlphaCutoff > 0.01f ? bucketAlphaCutoff : 0.5f, 0.02f, 0.99f);
                            }
                        }
                        else if (bucketDrawMode == 2u)
                        {
                            bucketAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                        }
                        else
                        {
                            bucketAlphaCutoff = 0.0f;
                        }

                        const U32 outSkinnedBaseVert = stagingOnlyBake
                            ? 0u
                            : dispatchOrReuseGpuSkinnedSlice(
                                rSlice,
                                rSlice.vCount,
                                allowPoseRefreshThisFrame,
                                allowPrevVelocityPalette,
                                skinPaletteHash,
                                fullPalettePoseHash,
                                cachedAvatarPaletteEntry,
                                skinPalette,
                                skinPaletteCount,
                                resolvedAvatar,
                                info->mSkinInfo.get(),
                                curSkinHash,
                                localObjId);
                        D3D12NativeMeshDrawItem draw{};
                        draw.drawId = localObjId;
                        draw.firstIndex = rSlice.riggedArenaFirstIdx + sb.firstIndexInSlice;
                        draw.indexCount = sb.indexCount;
                        draw.baseVertex = static_cast<S32>(outSkinnedBaseVert);
                        draw.opaqueDoubleSidedOrMirrored = true;
                        draw.textureSlot = bucketSlot;
                        draw.normalTextureSlot = normalTexSlot;
                        draw.ormTextureSlot = ormTexSlot;
                        draw.emissiveTextureSlot = emissiveTexSlot;
                        const bool gpuPressShadow =
                            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegUnderPressure.load(std::memory_order_relaxed) != 0u;
                        bool subPressCulled = false;
                        const bool subCrowdNoShadow =
                            (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                            firedodo_d3d12_shadow_opt::shouldSuppressRiggedAvatarShadow(
                                sActive3DCrowdCountThisFrame,
                                sRoFrameAvatarDecisions[ownerDecIdx].crowdRank,
                                sRoFrameAvatarDecisions[ownerDecIdx].isSelf,
                                gpuPressShadow,
                                firedodo_d3d12_shadow_opt::pressureAvatarShadowCullEnabled(),
                                &subPressCulled);
                        if (subPressCulled)
                        {
                            firedodo_d3d12_shadow_opt::sShadowOptTelemetry.pressureAvatarShadowCulledDraws.fetch_add(
                                1u, std::memory_order_relaxed);
                        }
                        const bool subNoShadow =
                            !sBakeRedirect.active &&
                            ((rSlice.geomMaxHalfExtent > 0.0f && rSlice.geomMaxHalfExtent < 0.09f) ||
                             subCrowdNoShadow);
                        draw.materialFlags = matFlags | kFiredodoGpuSkinnedArenaFlag | (subNoShadow ? kSceneRiggedNoShadowFlag : 0u);
                        draw.dxrSliceVertexCount = rSlice.vCount;
                        draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                        draw.dxrSliceSourceVbo = riggedSliceKey;
                        draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                        draw.pipelineKind = bucketDrawMode;
                        draw.isWater = (bucketDrawMode == 3u);
                        draw.hasLocalCenter = rSlice.hasValidBounds;
                        draw.localCenter = rSlice.worldCenter;
                        draw.worldHalfExtents = rSlice.worldHalfExtents;
                        draw.worldMatrixCamRel = riggedWorldMatCamRel;
                        draw.baseColor = baseCol;
                        draw.materialParams = {roughness, metallic, emissive, 0.0f};
                        draw.texCoordScaleBias = {
                            normScaleU,
                            normScaleV,
                            bucketAlphaCutoff,
                            (bucketDrawMode == 2u) ? 1.0f : 0.0f};
                        populateRiggedDrawMetadata(draw, resolvedAvatar, localObjId);
                        appendOrdinaryDraw(draw, sb.texIndex + 1u, bucketTex);
                        if (!sBakeRedirect.active && !cacheOnly && needEmittedRiggedOutlineSlices && draw.indexCount >= 3u)
                        {
                            sFrameEmittedRiggedSlices.push_back(EmittedRiggedOutlineSlice{
                                vb,
                                vStart,
                                iOffset,
                                localObjId,
                                draw.baseVertex,
                                draw.firstIndex,
                                draw.indexCount});
                        }
                        if (bucketDrawMode == 3u)
                        {
                            ++waterDrawsEmitted;
                        }
                        anyRiggedSubAdded = true;
                    }
                    if (anyRiggedSubAdded && !anyRiggedSubSkippedUnloaded)
                    {
                        if (!anyRiggedSubUsedUnreadyFallback && rSlice.usedUnreadyTexFallback)
                        {
                            rSlice.usedUnreadyTexFallback = false;
                        }
                        renderedDrawKeys.insert(drawKey);
                        markVbRangeRendered(vb, vStart, info->mEnd);
                        if (sBakeRedirect.active && vb != nullptr)
                        {
                            noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
                        }
                    }
                    else if (anyRiggedSubSkippedUnloaded)
                    {
                        sLastRiggedDrawDroppedByArenaOrBudget = true;
                        noteIncompleteRiggedDraw();
                        markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    }
                    else
                    {
                        // Every sub-batch in this rigged slice was intentionally invisible/empty.
                        markVbRangeIntentionallySkipped();
                    }
                    return;
                }

                if ((effectiveDrawMode == 0u || effectiveDrawMode == 2u) &&
                    canPromoteBomSolidBodyMask &&
                    isPrimaryBomBakedBodyTex &&
                    (texSlotIsMasked(preResolvedTexSlot) ||
                     (isPrimaryCoreSolidBomBodyTex &&
                      preResolvedTexSlot > 2u &&
                      !texSlotIsFullyTransparent(preResolvedTexSlot) &&
                      texSlotHasAlphaChannel(preResolvedTexSlot, primaryTex))))
                {
                    effectiveDrawMode = 1u;
                    resolvedAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
                }
                else if (effectiveDrawMode == 2u &&
                         canPromoteBomSolidBodyMask &&
                         isPrimaryBomBakedBodyTex &&
                         preResolvedTexSlot > 2u &&
                         !texSlotIsFullyTransparent(preResolvedTexSlot) &&
                         !texSlotHasAlphaChannel(preResolvedTexSlot, primaryTex))
                {
                    effectiveDrawMode = 0u;
                    resolvedAlphaCutoff = 0.0f;
                }
                else if (effectiveDrawMode == 0u && canAutoPromoteTexMask && texSlotIsMasked(preResolvedTexSlot))
                {
                    if (isPrimaryBomBakedBodyTex)
                    {
                        effectiveDrawMode = 1u;
                        resolvedAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                    }
                    else
                    {
                        effectiveDrawMode = 2u;
                        resolvedAlphaCutoff = 0.01f;
                    }
                }
                else if (effectiveDrawMode == 0u &&
                         canPromoteBlinnAlphaBlend &&
                         texSlotHasAlphaChannel(preResolvedTexSlot, primaryTex))
                {
                    effectiveDrawMode = 2u;
                    resolvedAlphaCutoff = 0.01f;
                }
                if ((preResolvedTexSlot == 2u || preResolvedTexSlot == 0u) &&
                    !allowUntexturedGlassBlend &&
                    ((effectiveDrawMode == 1u && (info->mGLTFMaterial.isNull() || primaryTex != nullptr)) ||
                     (effectiveDrawMode == 2u && primaryTex != nullptr) ||
                     (poolType == LLDrawPool::POOL_ALPHA && primaryTex != nullptr)))
                {
                    if (primaryTex != nullptr)
                    {
                        boostUnloadedTexUncached(primaryTex);
                        if (resolvedAvatar && resolvedAvatar->isSelf() && !sBakeRedirect.active)
                        {
                            noteAndBoostSelfAvatarTex(primaryTex);
                            preResolvedTexSlot = 0u;
                            effectiveDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                            resolvedAlphaCutoff = 0.0f;
                            rSlice.usedUnreadyTexFallback = true;
                        }
                        else if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasUnreadyTextures = true;
                            noteBakeTextureWait(primaryTex, preResolvedTexSlot, "rig-fallback");
                            sBakeRedirect.hasIncompleteBake = true;
                            noteFirstBakeIncompleteSubReason("unready-tex-rig");
                            return;
                        }
                        else if (primaryTex->isMissingAsset())
                        {
                            // Permanently missing/404 asset will never upload an SRV; render neutral
                            // fallback instead of permanently dropping avatar hair/clothing faces.
                            preResolvedTexSlot = 0u;
                            effectiveDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                            resolvedAlphaCutoff = 0.0f;
                            rSlice.usedUnreadyTexFallback = true;
                        }
                        else
                        {
                            // Unready/evicted/non-SRV remote rigged alpha/mask face: keep registered as
                            // wanted by visible alpha/mask and boosted so it cannot thrash out of VRAM;
                            // mark VB range handled this frame so Step-2b attMs does not re-run appendDrawInfoBatch
                            // a second time on the exact same frame, and set sLastRiggedDrawDroppedByArenaOrBudget
                            // so evicted avatar textures never get locked into a 12-45 frame skip-cache blackout.
                            markAndBoostVisibleAlphaOrMaskTex(primaryTex, 0u, preResolvedTexSlot);
                            sLastRiggedDrawDroppedByArenaOrBudget = true;
                            noteIncompleteRiggedDraw();
                            markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                            return;
                        }
                    }
                    else
                    {
                        effectiveDrawMode = 0u;
                        resolvedAlphaCutoff = 0.0f;
                    }
                }
                if (effectiveDrawMode == 1u)
                {
                    if (!authoredPbrMask)
                    {
                        resolvedAlphaCutoff = std::clamp(resolvedAlphaCutoff > 0.01f ? resolvedAlphaCutoff : 0.5f, 0.02f, 0.99f);
                    }
                }
                else if (effectiveDrawMode == 2u)
                {
                    resolvedAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                }
                else
                {
                    resolvedAlphaCutoff = 0.0f;
                }

                const U32 outSkinnedBaseVert = stagingOnlyBake
                    ? 0u
                    : dispatchOrReuseGpuSkinnedSlice(
                        rSlice,
                        rSlice.vCount,
                        allowPoseRefreshThisFrame,
                        allowPrevVelocityPalette,
                        skinPaletteHash,
                        fullPalettePoseHash,
                        cachedAvatarPaletteEntry,
                        skinPalette,
                        skinPaletteCount,
                        resolvedAvatar,
                        info->mSkinInfo.get(),
                        curSkinHash,
                        localObjId);
                const bool isSelfOrCloseHeroAvatar =
                    (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                    (sRoFrameAvatarDecisions[ownerDecIdx].isSelf || sRoFrameAvatarDecisions[ownerDecIdx].crowdRank < 2u);
                if (effectiveDrawMode == 0u && !sBakeRedirect.active && !isSelfOrCloseHeroAvatar &&
                    rSlice.genLodLevel == 0u && rSlice.riggedShadowIdxCount == 0u && !rSlice.riggedShadowLodTried)
                {
                    tryAttachRiggedShadowLodSpan(rSlice);
                }
                D3D12NativeMeshDrawItem draw{};
                draw.drawId = localObjId;
                draw.firstIndex = rSlice.riggedArenaFirstIdx;
                draw.indexCount = rSlice.emittedIndexCount;
                draw.baseVertex = static_cast<S32>(outSkinnedBaseVert);
                // Keep full LOD-0 geometry for self-avatar and close hero shadows so decimated LOD-2
                // proxy triangles never cast jagged low-poly self-shadows onto smooth avatar skin.
                if (effectiveDrawMode == 0u && !isSelfOrCloseHeroAvatar && rSlice.riggedShadowIdxCount >= 3u)
                {
                    draw.shadowFirstIndex = rSlice.riggedShadowFirstIdx;
                    draw.shadowIndexCount = rSlice.riggedShadowIdxCount;
                }
                draw.opaqueDoubleSidedOrMirrored = true;
                draw.textureSlot = preResolvedTexSlot;
                draw.normalTextureSlot = normalTexSlot;
                draw.ormTextureSlot = ormTexSlot;
                draw.emissiveTextureSlot = emissiveTexSlot;
                const bool gpuPressShadow =
                    firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegUnderPressure.load(std::memory_order_relaxed) != 0u;
                bool primPressCulled = false;
                const bool primCrowdNoShadow =
                    (ownerDecIdx > 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                    firedodo_d3d12_shadow_opt::shouldSuppressRiggedAvatarShadow(
                        sActive3DCrowdCountThisFrame,
                        sRoFrameAvatarDecisions[ownerDecIdx].crowdRank,
                        sRoFrameAvatarDecisions[ownerDecIdx].isSelf,
                        gpuPressShadow,
                        firedodo_d3d12_shadow_opt::pressureAvatarShadowCullEnabled(),
                        &primPressCulled);
                if (primPressCulled)
                {
                    firedodo_d3d12_shadow_opt::sShadowOptTelemetry.pressureAvatarShadowCulledDraws.fetch_add(
                        1u, std::memory_order_relaxed);
                }
                const bool primNoShadow =
                    !sBakeRedirect.active &&
                    ((rSlice.geomMaxHalfExtent > 0.0f && rSlice.geomMaxHalfExtent < 0.09f) ||
                     primCrowdNoShadow);
                draw.materialFlags = matFlags | kFiredodoGpuSkinnedArenaFlag | (primNoShadow ? kSceneRiggedNoShadowFlag : 0u);
                draw.dxrSliceVertexCount = rSlice.vCount;
                draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                draw.dxrSliceSourceVbo = riggedSliceKey;
                draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                draw.pipelineKind = effectiveDrawMode;
                draw.isWater = (effectiveDrawMode == 3u);
                draw.hasLocalCenter = rSlice.hasValidBounds;
                draw.localCenter = rSlice.worldCenter;
                draw.worldHalfExtents = rSlice.worldHalfExtents;
                draw.worldMatrixCamRel = riggedWorldMatCamRel;
                draw.baseColor = baseCol;
                draw.materialParams = {roughness, metallic, emissive, 0.0f};
                draw.texCoordScaleBias = {
                    normScaleU,
                    normScaleV,
                    resolvedAlphaCutoff,
                    (effectiveDrawMode == 2u) ? 1.0f : 0.0f};
                populateRiggedDrawMetadata(draw, resolvedAvatar, localObjId);
                appendOrdinaryDraw(draw, 0u);
                if (!sBakeRedirect.active && !cacheOnly && needEmittedRiggedOutlineSlices && draw.indexCount >= 3u)
                {
                    sFrameEmittedRiggedSlices.push_back(EmittedRiggedOutlineSlice{
                        vb,
                        vStart,
                        iOffset,
                        localObjId,
                        draw.baseVertex,
                        draw.firstIndex,
                        draw.indexCount});
                }
                if (effectiveDrawMode == 3u)
                {
                    ++waterDrawsEmitted;
                }
                renderedDrawKeys.insert(drawKey);
                markVbRangeRendered(vb, vStart, info->mEnd);
                if (sBakeRedirect.active && vb != nullptr)
                {
                    noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
                }
                return;
            }
        }

        if (!posBase || (!idxPtr16 && !idxPtr32))
        {
            if (sBakeRedirect.active)
            {
                sBakeRedirect.hasIncompleteBake = true;
                noteFirstBakeIncompleteSubReason("dyn-vb-unmapped");
            }
            firedodoPinVboPreventColdCpuEviction(vb);
            return;
        }
        if (hasRiggedSkin)
        {
            // Phase 15: HARD BAN main-thread CPU skinning for non-self crowd avatars, and cap
            // emergency CPU-skinned fallback strictly to kMaxEmergencyCpuSkinnedVertsPerFrame (16,384u).
            if (!weightBase || !resolvedAvatar || (!resolvedAvatar->isSelf() && !sBakeRedirect.active) ||
                totalRiggedVertsSkinned + vCount > kMaxEmergencyCpuSkinnedVertsPerFrame ||
                sPerAvatarCpuRiggedVerts.get(resolvedAvatar) + vCount > kMaxEmergencyCpuSkinnedVertsPerFrame)
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("cpu-skin-cap");
                }
                sLastRiggedDrawDroppedByArenaOrBudget = true;
                if (isEligibleRiggedCacheSlice)
                {
                    sLastRiggedDrawDroppedByArenaFull = true;
                }
                noteIncompleteRiggedDraw();
                markVbRangeRendered(vb, vStart, info->mEnd);
                return;
            }
            if (!skinPalette)
            {
                cachedAvatarPaletteEntry = resolveFrameAvatarSkinPalette(resolvedAvatar, info->mSkinInfo.get());
                if (!cachedAvatarPaletteEntry || !cachedAvatarPaletteEntry->palettePtr ||
                    cachedAvatarPaletteEntry->paletteJointCount == 0u)
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("dyn-no-palette");
                    }
                    return;
                }
                skinPalette = cachedAvatarPaletteEntry->palettePtr;
                skinPaletteCount = cachedAvatarPaletteEntry->paletteJointCount;
            }
        }

        const std::size_t stagingVertStart = sUncachedDynStagingVerts.size();

        std::uint8_t maxVertAlpha = 0u;
        float minDynVx = 1e30f, minDynVy = 1e30f, minDynVz = 1e30f;
        float maxDynVx = -1e30f, maxDynVy = -1e30f, maxDynVz = -1e30f;
        if (hasGltfBaseColorTransform)
        {
            ensureGltfBaseTrig();
        }
        sUncachedDynStagingVerts.reserve(stagingVertStart + vCount);
        for (U32 vi = 0u; vi < vCount; ++vi)
        {
            const U32 srcV = vStart + vi;
            const F32* p = posBase[srcV].getF32ptr();
            const F32* n = normBase ? normBase[srcV].getF32ptr() : nullptr;

            float vx = p[0];
            float vy = p[1];
            float vz = p[2];
            float nx = forceCleanUnlitNormals ? 0.0f : ((n && std::isfinite(n[0])) ? n[0] : 0.0f);
            float ny = forceCleanUnlitNormals ? 0.0f : ((n && std::isfinite(n[1])) ? n[1] : 0.0f);
            float nz = forceCleanUnlitNormals ? 1.0f : ((n && std::isfinite(n[2])) ? n[2] : 1.0f);

            if (skinPalette && weightBase && skinPaletteCount > 0u)
            {
                const F32* w4 = weightBase[srcV].getF32ptr();
                LLVector4a inPos;
                inPos.set(vx, vy, vz, 1.0f);
                LLVector4a outPos;
                LLVector4a inNorm;
                inNorm.set(nx, ny, nz, 0.0f);
                LLVector4a outNorm;

                // Fast inline 4-weight matrix blend with std::floor and non-zero weight filtering
                S32 activeIdx[4]{0, 0, 0, 0};
                float activeW[4]{1.0f, 0.0f, 0.0f, 0.0f};
                U32 activeCnt = 0u;
                float wSum = 0.0f;
                S32 fallbackIdx0 = 0;
                for (U32 k = 0u; k < 4u; ++k)
                {
                    const float wk = std::isfinite(w4[k]) ? w4[k] : 0.0f;
                    const float fl = std::floor(wk);
                    const S32 ik = llclamp(static_cast<S32>(fl), 0, maxJointIdx);
                    if (k == 0u) fallbackIdx0 = ik;
                    const float fk = std::clamp(wk - fl, 0.0f, 1.0f);
                    if (fk > 1e-4f)
                    {
                        activeIdx[activeCnt] = ik;
                        activeW[activeCnt] = fk;
                        wSum += fk;
                        ++activeCnt;
                    }
                }
                if (activeCnt == 0u || wSum <= 1e-5f)
                {
                    skinPalette[fallbackIdx0].affineTransform(inPos, outPos);
                    skinPalette[fallbackIdx0].rotate(inNorm, outNorm);
                }
                else if (activeCnt == 1u)
                {
                    skinPalette[activeIdx[0]].affineTransform(inPos, outPos);
                    skinPalette[activeIdx[0]].rotate(inNorm, outNorm);
                }
                else
                {
                    const float invSum = 1.0f / wSum;
                    LLMatrix4a skinMat;
                    skinMat.setMul(skinPalette[activeIdx[0]], activeW[0] * invSum);
                    for (U32 ai = 1u; ai < activeCnt; ++ai)
                    {
                        LLMatrix4a mw;
                        mw.setMul(skinPalette[activeIdx[ai]], activeW[ai] * invSum);
                        skinMat.add(mw);
                    }
                    skinMat.affineTransform(inPos, outPos);
                    skinMat.rotate(inNorm, outNorm);
                }

                const F32* op = outPos.getF32ptr();
                if (std::isfinite(op[0]) && std::isfinite(op[1]) && std::isfinite(op[2]))
                {
                    vx = op[0];
                    vy = op[1];
                    vz = op[2];
                }
                if (forceCleanUnlitNormals)
                {
                    nx = 0.0f;
                    ny = 0.0f;
                    nz = 1.0f;
                }
                else
                {
                    const F32* on = outNorm.getF32ptr();
                    const float nLenSq = on[0] * on[0] + on[1] * on[1] + on[2] * on[2];
                    if (nLenSq > 1e-10f && std::isfinite(nLenSq))
                    {
                        const float invLen = 1.0f / std::sqrt(nLenSq);
                        nx = on[0] * invLen;
                        ny = on[1] * invLen;
                        nz = on[2] * invLen;
                    }
                }
            }

            if (skinPalette)
            {
                vx -= camOriginArr[0];
                vy -= camOriginArr[1];
                vz -= camOriginArr[2];
            }
            if (std::isfinite(vx) && std::isfinite(vy) && std::isfinite(vz))
            {
                minDynVx = std::min(minDynVx, vx);
                minDynVy = std::min(minDynVy, vy);
                minDynVz = std::min(minDynVz, vz);
                maxDynVx = std::max(maxDynVx, vx);
                maxDynVy = std::max(maxDynVy, vy);
                maxDynVz = std::max(maxDynVz, vz);
            }

            D3D12NativeSceneVertex sv{};
            sv.position[0] = vx;
            sv.position[1] = vy;
            sv.position[2] = vz;
            sv.normal[0] = nx;
            sv.normal[1] = ny;
            sv.normal[2] = nz;

            if (uvBase)
            {
                float u = std::isfinite(uvBase[srcV].mV[0]) ? uvBase[srcV].mV[0] : 0.0f;
                float v = std::isfinite(uvBase[srcV].mV[1]) ? uvBase[srcV].mV[1] : 0.0f;
                if (hasGltfBaseColorTransform)
                {
                    const float su = u * gltfBaseScaleU;
                    const float sv_coord = (1.0f - v) * gltfBaseScaleV;
                    const float ru = su * gltfBaseCosR + sv_coord * gltfBaseSinR + gltfBaseOffsetU;
                    const float rv = -su * gltfBaseSinR + sv_coord * gltfBaseCosR + gltfBaseOffsetV;
                    u = ru;
                    v = 1.0f - rv;
                }
                sv.uv[0] = u;
                sv.uv[1] = v;
            }
            else
            {
                sv.uv[0] = vx * 0.25f;
                sv.uv[1] = vy * 0.25f;
            }

            if (colBase)
            {
                const U8* c4 = colBase + static_cast<std::size_t>(srcV) * 4u;
                sv.color[0] = c4[0];
                sv.color[1] = c4[1];
                sv.color[2] = c4[2];
                sv.color[3] = vertexColorAlphaIsTransparency ? c4[3] : 255u;
                if (!vertexColorAlphaIsTransparency && sv.color[3] == 0u)
                {
                    sv.color[3] = 255u;
                }
            }
            else
            {
                sv.color[0] = 255u;
                sv.color[1] = 255u;
                sv.color[2] = 255u;
                sv.color[3] = 255u;
            }
            maxVertAlpha = std::max(maxVertAlpha, sv.color[3]);
            sUncachedDynStagingVerts.push_back(sv);
        }

        const float effectiveFaceAlpha = baseCol[3] *
            (vertexColorAlphaIsTransparency
                 ? (static_cast<float>(maxVertAlpha) * (1.0f / 255.0f))
                 : 1.0f);
        activeSliceEffectiveAlpha = effectiveFaceAlpha;
        if (!authoredPbrMask && !blendIgnoresSrcAlpha && effectiveFaceAlpha < 0.004f && !debugAlphaForDraw)
        {
            sUncachedDynStagingVerts.resize(stagingVertStart);
            markVbRangeIntentionallySkipped();
            return;
        }
        if (effectiveDrawMode == 0u && (((poolType == LLDrawPool::POOL_ALPHA || drawMode == 2u) && vertexColorAlphaIsTransparency && maxVertAlpha < 250u) || baseCol[3] < 0.98f))
        {
            effectiveDrawMode = 2u;
        }
        if (effectiveDrawMode == 1u)
        {
            if (!authoredPbrMask)
            {
                resolvedAlphaCutoff = std::clamp(resolvedAlphaCutoff > 0.01f ? resolvedAlphaCutoff : 0.5f, 0.02f, 0.99f);
            }
        }
        else if (effectiveDrawMode == 2u)
        {
            resolvedAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
        }
        else
        {
            resolvedAlphaCutoff = 0.0f;
        }

        bool hasDynBounds =
            (minDynVx <= maxDynVx && minDynVy <= maxDynVy && minDynVz <= maxDynVz) &&
            std::isfinite(minDynVx) && std::isfinite(minDynVy) && std::isfinite(minDynVz) &&
            std::isfinite(maxDynVx) && std::isfinite(maxDynVy) && std::isfinite(maxDynVz);
        std::array<float, 3> dynLocalCenter{0.0f, 0.0f, 0.0f};
        std::array<float, 3> dynWorldHalfExtents{1.0f, 1.0f, 1.0f};
        if (skinPalette != nullptr || isRiggedDraw)
        {
            const float geomMaxExt = hasDynBounds
                ? (0.5f * std::max({maxDynVx - minDynVx, maxDynVy - minDynVy, maxDynVz - minDynVz}))
                : 0.0f;
            if (!hasDynBounds || !std::isfinite(geomMaxExt) || geomMaxExt <= 1e-5f)
            {
                hasDynBounds = false;
            }
            else
            {
                const float refCx = 0.5f * (minDynVx + maxDynVx);
                const float refCy = 0.5f * (minDynVy + maxDynVy);
                const float refCz = 0.5f * (minDynVz + maxDynVz);
                const float originOffX = (skinPalette != nullptr) ? camOriginArr[0] : 0.0f;
                const float originOffY = (skinPalette != nullptr) ? camOriginArr[1] : 0.0f;
                const float originOffZ = (skinPalette != nullptr) ? camOriginArr[2] : 0.0f;
                if (skinPalette != nullptr)
                {
                    for (U32 bi = 0u; bi < skinPaletteCount; ++bi)
                    {
                        const F32* pm = skinPalette[bi].getF32ptr();
                        unionRiggedEnvelopePoint(
                            pm[12] - originOffX, pm[13] - originOffY, pm[14] - originOffZ,
                            refCx, refCy, refCz,
                            8.0f * 8.0f, 0.0f, 0.0f,
                            minDynVx, minDynVy, minDynVz, maxDynVx, maxDynVy, maxDynVz);
                    }
                }
                const LLMeshSkinInfo* skinInfo = info->mSkinInfo.get();
                if (skinInfo && skinInfo->mJointNumsInitialized && resolvedAvatar && !resolvedAvatar->isDead())
                {
                    const std::size_t skelCount = resolvedAvatar->getSkeletonJointCount();
                    const std::size_t jointNumsCount = skinInfo->mJointNums.size();
                    for (std::size_t bi = 0u; bi < jointNumsCount; ++bi)
                    {
                        const S32 jNum = skinInfo->mJointNums[bi];
                        if (jNum >= 0 && static_cast<std::size_t>(jNum) < skelCount)
                        {
                            if (LLJoint* skJoint = resolvedAvatar->getSkeletonJoint(jNum))
                            {
                                const auto& jm = skJoint->getWorldMatrix().mMatrix;
                                unionRiggedEnvelopePoint(
                                    jm[3][0] - originOffX, jm[3][1] - originOffY, jm[3][2] - originOffZ,
                                    refCx, refCy, refCz,
                                    12.0f * 12.0f, 0.0f, 0.0f,
                                    minDynVx, minDynVy, minDynVz, maxDynVx, maxDynVy, maxDynVz);
                            }
                        }
                    }
                }
                std::array<float, 3> pelvisW{};
                std::array<float, 3> rootW{};
                bool hasPelvisW = false;
                bool hasRootW = false;
                resolveAvatarPelvisAndRootWorld(resolvedAvatar, pelvisW, hasPelvisW, rootW, hasRootW);
                if (hasPelvisW)
                {
                    unionRiggedEnvelopePoint(
                        pelvisW[0] - originOffX, pelvisW[1] - originOffY, pelvisW[2] - originOffZ,
                        refCx, refCy, refCz,
                        12.0f * 12.0f, 0.20f, 0.25f,
                        minDynVx, minDynVy, minDynVz, maxDynVx, maxDynVy, maxDynVz);
                }
                if (hasRootW)
                {
                    unionRiggedEnvelopePoint(
                        rootW[0] - originOffX, rootW[1] - originOffY, rootW[2] - originOffZ,
                        refCx, refCy, refCz,
                        12.0f * 12.0f, 0.20f, 0.25f,
                        minDynVx, minDynVy, minDynVz, maxDynVx, maxDynVy, maxDynVz);
                }
                hasDynBounds = finalizeConservativeRiggedAabb(
                    minDynVx, minDynVy, minDynVz,
                    maxDynVx, maxDynVy, maxDynVz,
                    dynLocalCenter,
                    dynWorldHalfExtents);
            }
        }
        else if (hasDynBounds)
        {
            dynLocalCenter = {
                0.5f * (minDynVx + maxDynVx),
                0.5f * (minDynVy + maxDynVy),
                0.5f * (minDynVz + maxDynVz)};
            if (rawModelMat)
            {
                const RenderedPbrWorldBox dynWb = computeWorldBoxFromLocalExtents(
                    {minDynVx, minDynVy, minDynVz},
                    {maxDynVx, maxDynVy, maxDynVz},
                    rawModelMat);
                dynWorldHalfExtents = {
                    std::max(0.05f, 0.5f * (dynWb.maxW[0] - dynWb.minW[0])),
                    std::max(0.05f, 0.5f * (dynWb.maxW[1] - dynWb.minW[1])),
                    std::max(0.05f, 0.5f * (dynWb.maxW[2] - dynWb.minW[2]))};
            }
            else
            {
                dynWorldHalfExtents = {
                    std::max(0.05f, 0.5f * (maxDynVx - minDynVx)),
                    std::max(0.05f, 0.5f * (maxDynVy - minDynVy)),
                    std::max(0.05f, 0.5f * (maxDynVz - minDynVz))};
            }
        }

        bool anySubDrawAdded = false;
        bool anySubBatchSkippedUnloadedTex = false;
        if (hasMapTexIndex)
        {
            for (U32 ti = 0u; ti < numTexList; ++ti)
            {
                sPerTexIndicesScratch[ti].clear();
            }
            for (U32 ii = 0u; ii + 2u < iCount; ii += 3u)
            {
                const U32 raw0 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + ii + 0u]) : idxPtr32[iOffset + ii + 0u];
                const U32 raw1 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + ii + 1u]) : idxPtr32[iOffset + ii + 1u];
                const U32 raw2 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + ii + 2u]) : idxPtr32[iOffset + ii + 2u];
                if (raw0 >= vStart && raw1 >= vStart && raw2 >= vStart)
                {
                    if (hasHiddenVerts && (isVertexHidden(vb, raw0) || isVertexHidden(vb, raw1) || isVertexHidden(vb, raw2)))
                    {
                        continue;
                    }
                    const U32 i0 = raw0 - vStart;
                    const U32 i1 = raw1 - vStart;
                    const U32 i2 = raw2 - vStart;
                    if (i0 < vCount && i1 < vCount && i2 < vCount)
                    {
                        const U32 rawTexIdx = reinterpret_cast<const U32*>(posBase[raw0].getF32ptr())[3];
                        const U32 bucketIdx = std::min<U32>(rawTexIdx, numTexList - 1u);
                        sPerTexIndicesScratch[bucketIdx].push_back(i0);
                        sPerTexIndicesScratch[bucketIdx].push_back(i1);
                        sPerTexIndicesScratch[bucketIdx].push_back(i2);
                    }
                }
            }

            U32 outBaseVert = 0u;
            bool vertsQueued = false;
            for (U32 ti = 0u; ti < numTexList; ++ti)
            {
                const auto& bucketIndices = sPerTexIndicesScratch[ti];
                if (bucketIndices.size() < 3u ||
                    mergedDraws.size() >= kMaxDirectNativeSceneDraws ||
                    ((!vertsQueued && plannedDynVerts + vCount > kMaxDirectNativeSceneVertices) ||
                     plannedDynIndices + bucketIndices.size() > kMaxDirectNativeSceneIndices) ||
                    (!isRiggedDraw &&
                     (staticDrawsEmitted >= maxStaticDrawsAllowed ||
                      staticIndicesEmitted + bucketIndices.size() > kMaxDirectNativeStaticIndices)))
                {
                    continue;
                }
                LLViewerTexture* bucketTex = info->mTextureList[ti].get();
                if (!bucketTex)
                {
                    bucketTex = primaryTex;
                }
                if (isAvatarBc7QualitySurface && bucketTex != nullptr && !isFoliageDrawPool)
                {
                    firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(worldTextureKeyForTex(bucketTex));
                }
                const U32 bucketFallbackSlot = isRiggedDraw ? 0u : 2u;
                U32 bucketSlot = resolveWorldTextureSrvSlot(
                    bucketTex, bucketFallbackSlot, isPriorityRiggedSurface, pbrQualityGoalDim, false, requiresRiggedOrUncachedAlpha);
                if (bucketTex != nullptr &&
                    (effectiveDrawMode == 1u || effectiveDrawMode == 2u || isFoliageDrawPool ||
                     canAutoPromoteTexMask || canPromoteBlinnAlphaBlend || activeHarvestIsParticle))
                {
                    markAndBoostVisibleAlphaOrMaskTex(bucketTex, 0u, bucketSlot);
                }
                if (activeHarvestIsParticle && bucketTex != nullptr && (bucketSlot == 2u || bucketSlot == 0u))
                {
                    boostUnloadedTexUncached(bucketTex);
                    bucketSlot = ensureSoftParticleFallbackSlot();
                }
                if (bucketTex != nullptr && bucketSlot == 2u && skipUnloadedTextureDraw)
                {
                    boostUnloadedTexUncached(bucketTex);
                    if ((isRiggedDraw || skinPalette != nullptr) && resolvedAvatar && resolvedAvatar->isSelf())
                    {
                        noteAndBoostSelfAvatarTex(bucketTex);
                        bucketSlot = 0u;
                    }
                    else
                    {
                        if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasUnreadyTextures = true;
                            noteBakeTextureWait(bucketTex, bucketSlot, "dyn-sub-unloaded");
                            sBakeRedirect.hasIncompleteBake = true;
                        }
                        anySubBatchSkippedUnloadedTex = true;
                        continue;
                    }
                }
                U32 bucketDrawMode = effectiveDrawMode;
                float bucketAlphaCutoff = resolvedAlphaCutoff;
                if ((bucketDrawMode == 0u || bucketDrawMode == 2u) &&
                    canPromoteBomSolidBodyMask &&
                    isBomBakedBodyMaskTex(bucketTex) &&
                    (texSlotIsMasked(bucketSlot) ||
                     (isCoreSolidBomBodyTex(bucketTex) &&
                      bucketSlot > 2u &&
                      !texSlotIsFullyTransparent(bucketSlot) &&
                      texSlotHasAlphaChannel(bucketSlot, bucketTex))))
                {
                    bucketDrawMode = 1u;
                    bucketAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
                }
                else if (bucketDrawMode == 2u &&
                         canPromoteBomSolidBodyMask &&
                         isBomBakedBodyMaskTex(bucketTex) &&
                         bucketSlot > 2u &&
                         !texSlotIsFullyTransparent(bucketSlot) &&
                         !texSlotHasAlphaChannel(bucketSlot, bucketTex))
                {
                    bucketDrawMode = 0u;
                    bucketAlphaCutoff = 0.0f;
                }
                else if (bucketDrawMode == 0u &&
                         canAutoPromoteTexMask &&
                         texSlotIsMasked(bucketSlot))
                {
                    if (isAvatarAttachmentOrRigged && !isBomBakedBodyMaskTex(bucketTex))
                    {
                        bucketDrawMode = 2u;
                        bucketAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                    }
                    else
                    {
                        bucketDrawMode = 1u;
                        bucketAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                    }
                }
                else if (bucketDrawMode == 0u &&
                         canPromoteBlinnAlphaBlend &&
                         texSlotHasAlphaChannel(bucketSlot, bucketTex))
                {
                    bucketDrawMode = 2u;
                    bucketAlphaCutoff = 0.01f;
                    const bool allowDynSubGlass =
                        hasExplicitBlinnAlphaBlend &&
                        baseCol[3] < 0.99f &&
                        isBlankOrDefaultBlendTex(bucketTex);
                    if (!activeHarvestIsParticle && !allowDynSubGlass &&
                        bucketTex != nullptr && bucketSlot == 2u && !isRiggedDraw && skinPalette == nullptr)
                    {
                        boostUnloadedTexUncached(bucketTex);
                        anySubBatchSkippedUnloadedTex = true;
                        continue;
                    }
                }
                const bool allowDynSubGlass2 =
                    hasExplicitBlinnAlphaBlend &&
                    baseCol[3] < 0.99f &&
                    isBlankOrDefaultBlendTex(bucketTex);
                if ((bucketSlot == 2u || bucketSlot == 0u) &&
                    !allowDynSubGlass2 &&
                    (bucketDrawMode == 1u || (isRiggedDraw && bucketDrawMode == 2u && bucketTex != nullptr)))
                {
                    if (bucketTex != nullptr)
                    {
                        boostUnloadedTexUncached(bucketTex);
                        if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasUnreadyTextures = true;
                            noteBakeTextureWait(bucketTex, bucketSlot, "dyn-sub-fallback");
                            sBakeRedirect.hasIncompleteBake = true;
                        }
                        anySubBatchSkippedUnloadedTex = true;
                        continue;
                    }
                    else
                    {
                        bucketDrawMode = 0u;
                        bucketAlphaCutoff = 0.0f;
                    }
                }
                resolveSecondaryMaterialTextures();
                const std::size_t stagingIdxStart = sUncachedDynStagingIndices.size();
                sUncachedDynStagingIndices.insert(sUncachedDynStagingIndices.end(), bucketIndices.begin(), bucketIndices.end());
                const U32 bucketIdxCount = static_cast<U32>(bucketIndices.size());
                if (sBakeRedirect.active)
                {
                    const U32 bakeBaseV = static_cast<U32>(impostorBakeVerts.size());
                    const U32 bakeFirstI = static_cast<U32>(impostorBakeIndices.size());
                    impostorBakeVerts.insert(
                        impostorBakeVerts.end(),
                        sUncachedDynStagingVerts.begin() + stagingVertStart,
                        sUncachedDynStagingVerts.begin() + stagingVertStart + vCount);
                    impostorBakeIndices.insert(
                        impostorBakeIndices.end(),
                        bucketIndices.begin(),
                        bucketIndices.end());
                    sBakeRedirect.hasDynOverride = true;
                    sBakeRedirect.overrideBaseVert = static_cast<S32>(bakeBaseV);
                    sBakeRedirect.overrideFirstIdx = bakeFirstI;
                }
                U32 bucketFirstIdx = 0u;
                if (!sBakeRedirect.suppressMainScene)
                {
                    U32 jobVertCount = 0u;
                    if (!vertsQueued)
                    {
                        outBaseVert = static_cast<U32>(plannedDynVerts);
                        plannedDynVerts += vCount;
                        jobVertCount = vCount;
                        vertsQueued = true;
                    }
                    bucketFirstIdx = static_cast<U32>(plannedDynIndices);
                    plannedDynIndices += bucketIdxCount;
                    PendingDynamicPackJob job{};
                    job.kind = DynPackJobKind::StagingOffsetCopy;
                    job.stagingVertOffset = stagingVertStart;
                    job.stagingIdxOffset = stagingIdxStart;
                    job.vertCount = jobVertCount;
                    job.idxCount = bucketIdxCount;
                    job.dstBaseVert = outBaseVert;
                    job.dstFirstIdx = bucketFirstIdx;
                    sPendingDynPackJobs.push_back(job);
                }

                D3D12NativeMeshDrawItem draw{};
                draw.drawId = localObjId;
                draw.firstIndex = bucketFirstIdx;
                draw.indexCount = bucketIdxCount;
                draw.baseVertex = static_cast<S32>(outBaseVert);
                draw.textureSlot = bucketSlot;
                draw.normalTextureSlot = normalTexSlot;
                draw.ormTextureSlot = ormTexSlot;
                draw.emissiveTextureSlot = emissiveTexSlot;
                draw.materialFlags = matFlags;
                draw.pipelineKind = bucketDrawMode;
                draw.isWater = (bucketDrawMode == 3u);
                draw.hasLocalCenter = hasDynBounds;
                draw.localCenter = dynLocalCenter;
                draw.worldHalfExtents = dynWorldHalfExtents;
                draw.worldMatrixCamRel = drawWorldMatCamRel;
                draw.baseColor = baseCol;
                draw.materialParams = {roughness, metallic, emissive, 0.0f};
                draw.texCoordScaleBias = {
                    normScaleU,
                    normScaleV,
                    bucketAlphaCutoff,
                    (bucketDrawMode == 2u) ? 1.0f : 0.0f};
                if (isRiggedDraw || skinPalette != nullptr)
                {
                    populateRiggedDrawMetadata(draw, resolvedAvatar, localObjId);
                }
                appendOrdinaryDraw(draw, ti + 1u, bucketTex);
                if (bucketDrawMode == 3u)
                {
                    ++waterDrawsEmitted;
                }
                if (!isRiggedDraw)
                {
                    staticIndicesEmitted += bucketIdxCount;
                    ++staticDrawsEmitted;
                }
                anySubDrawAdded = true;
            }
        }
        else
        {
            U32 resolvedTexSlot = preResolvedTexSlot;
            if (primaryTex != nullptr &&
                (effectiveDrawMode == 1u || effectiveDrawMode == 2u || isFoliageDrawPool ||
                 canAutoPromoteTexMask || canPromoteBlinnAlphaBlend || activeHarvestIsParticle))
            {
                markAndBoostVisibleAlphaOrMaskTex(primaryTex, 0u, resolvedTexSlot);
            }
            if (activeHarvestIsParticle && primaryTex != nullptr && (resolvedTexSlot == 2u || resolvedTexSlot == 0u))
            {
                boostUnloadedTexUncached(primaryTex);
                resolvedTexSlot = ensureSoftParticleFallbackSlot();
            }
            const bool isSelfUncachedRigged =
                (isRiggedDraw || skinPalette != nullptr) && resolvedAvatar && resolvedAvatar->isSelf();
            if (primaryTex != nullptr && resolvedTexSlot == 2u && skipUnloadedTextureDraw)
            {
                boostUnloadedTexUncached(primaryTex);
                if (isSelfUncachedRigged)
                {
                    noteAndBoostSelfAvatarTex(primaryTex);
                    resolvedTexSlot = 0u;
                }
                else
                {
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasUnreadyTextures = true;
                        noteBakeTextureWait(primaryTex, resolvedTexSlot, "dyn-unloaded");
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("unready-tex-dyn");
                    }
                    sUncachedDynStagingVerts.resize(stagingVertStart);
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    return;
                }
            }
            if ((effectiveDrawMode == 0u || effectiveDrawMode == 2u) &&
                canPromoteBomSolidBodyMask &&
                isPrimaryBomBakedBodyTex &&
                (texSlotIsMasked(resolvedTexSlot) ||
                 (isPrimaryCoreSolidBomBodyTex &&
                  resolvedTexSlot > 2u &&
                  !texSlotIsFullyTransparent(resolvedTexSlot) &&
                  texSlotHasAlphaChannel(resolvedTexSlot, primaryTex))))
            {
                effectiveDrawMode = 1u;
                resolvedAlphaCutoff = std::clamp(bomSolidBodyMaskCutoff, 0.02f, 0.99f);
            }
            else if (effectiveDrawMode == 2u &&
                     canPromoteBomSolidBodyMask &&
                     isPrimaryBomBakedBodyTex &&
                     resolvedTexSlot > 2u &&
                     !texSlotIsFullyTransparent(resolvedTexSlot) &&
                     !texSlotHasAlphaChannel(resolvedTexSlot, primaryTex))
            {
                effectiveDrawMode = 0u;
                resolvedAlphaCutoff = 0.0f;
            }
            else if (effectiveDrawMode == 0u &&
                     canAutoPromoteTexMask &&
                     texSlotIsMasked(resolvedTexSlot))
            {
                if (isAvatarAttachmentOrRigged && !isPrimaryBomBakedBodyTex)
                {
                    effectiveDrawMode = 2u;
                    resolvedAlphaCutoff = blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                }
                else
                {
                    effectiveDrawMode = 1u;
                    resolvedAlphaCutoff = std::clamp(autoMaskCutoff, 0.02f, 0.99f);
                }
            }
            else if (effectiveDrawMode == 0u &&
                     canPromoteBlinnAlphaBlend &&
                     texSlotHasAlphaChannel(resolvedTexSlot, primaryTex))
            {
                effectiveDrawMode = 2u;
                resolvedAlphaCutoff = 0.01f;
                if (!activeHarvestIsParticle && !allowUntexturedGlassBlend &&
                    primaryTex != nullptr && resolvedTexSlot == 2u && !isRiggedDraw && skinPalette == nullptr)
                {
                    boostUnloadedTexUncached(primaryTex);
                    if (sBakeRedirect.active)
                    {
                        sBakeRedirect.hasUnreadyTextures = true;
                        noteBakeTextureWait(primaryTex, resolvedTexSlot, "dyn-glass");
                        sBakeRedirect.hasIncompleteBake = true;
                        noteFirstBakeIncompleteSubReason("unready-tex-dyn");
                    }
                    sUncachedDynStagingVerts.resize(stagingVertStart);
                    markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                    return;
                }
            }
            if ((resolvedTexSlot == 2u || resolvedTexSlot == 0u) &&
                !allowUntexturedGlassBlend &&
                ((effectiveDrawMode == 1u && (info->mGLTFMaterial.isNull() || primaryTex != nullptr)) ||
                 (isRiggedDraw && effectiveDrawMode == 2u && primaryTex != nullptr) ||
                 (isRiggedDraw && poolType == LLDrawPool::POOL_ALPHA && primaryTex != nullptr)))
            {
                if (primaryTex != nullptr)
                {
                    boostUnloadedTexUncached(primaryTex);
                    if (isSelfUncachedRigged && !sBakeRedirect.active)
                    {
                        noteAndBoostSelfAvatarTex(primaryTex);
                        resolvedTexSlot = 0u;
                        effectiveDrawMode = (baseCol[3] < 0.99f) ? 2u : 0u;
                        resolvedAlphaCutoff = 0.0f;
                    }
                    else
                    {
                        if (sBakeRedirect.active)
                        {
                            sBakeRedirect.hasUnreadyTextures = true;
                            noteBakeTextureWait(primaryTex, resolvedTexSlot, "dyn-fallback");
                            sBakeRedirect.hasIncompleteBake = true;
                            noteFirstBakeIncompleteSubReason("unready-tex-dyn");
                        }
                        sUncachedDynStagingVerts.resize(stagingVertStart);
                        markVbRangeRendered(vb, vStart, info->mEnd, 0u);
                        return;
                    }
                }
                else
                {
                    effectiveDrawMode = 0u;
                    resolvedAlphaCutoff = 0.0f;
                }
            }
            resolveSecondaryMaterialTextures();

            const std::size_t stagingIdxStart = sUncachedDynStagingIndices.size();
            sUncachedDynStagingIndices.reserve(stagingIdxStart + iCount);
            for (U32 ii = 0u; ii + 2u < iCount; ii += 3u)
            {
                const U32 raw0 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + ii + 0u]) : idxPtr32[iOffset + ii + 0u];
                const U32 raw1 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + ii + 1u]) : idxPtr32[iOffset + ii + 1u];
                const U32 raw2 = idxPtr16 ? static_cast<U32>(idxPtr16[iOffset + ii + 2u]) : idxPtr32[iOffset + ii + 2u];
                if (raw0 >= vStart && raw1 >= vStart && raw2 >= vStart)
                {
                    if (hasHiddenVerts && (isVertexHidden(vb, raw0) || isVertexHidden(vb, raw1) || isVertexHidden(vb, raw2)))
                    {
                        continue;
                    }
                    const U32 i0 = raw0 - vStart;
                    const U32 i1 = raw1 - vStart;
                    const U32 i2 = raw2 - vStart;
                    if (i0 < vCount && i1 < vCount && i2 < vCount)
                    {
                        sUncachedDynStagingIndices.push_back(i0);
                        sUncachedDynStagingIndices.push_back(i1);
                        sUncachedDynStagingIndices.push_back(i2);
                    }
                }
            }

            const U32 addedIdxCount = static_cast<U32>(sUncachedDynStagingIndices.size() - stagingIdxStart);
            if (addedIdxCount >= 3u &&
                (sBakeRedirect.suppressMainScene ||
                 (plannedDynVerts + vCount <= kMaxDirectNativeSceneVertices &&
                  plannedDynIndices + addedIdxCount <= kMaxDirectNativeSceneIndices)))
            {
                if (sBakeRedirect.active)
                {
                    const U32 bakeBaseV = static_cast<U32>(impostorBakeVerts.size());
                    const U32 bakeFirstI = static_cast<U32>(impostorBakeIndices.size());
                    impostorBakeVerts.insert(
                        impostorBakeVerts.end(),
                        sUncachedDynStagingVerts.begin() + stagingVertStart,
                        sUncachedDynStagingVerts.begin() + stagingVertStart + vCount);
                    impostorBakeIndices.insert(
                        impostorBakeIndices.end(),
                        sUncachedDynStagingIndices.begin() + stagingIdxStart,
                        sUncachedDynStagingIndices.begin() + stagingIdxStart + addedIdxCount);
                    sBakeRedirect.hasDynOverride = true;
                    sBakeRedirect.overrideBaseVert = static_cast<S32>(bakeBaseV);
                    sBakeRedirect.overrideFirstIdx = bakeFirstI;
                }
                U32 outBaseVert = 0u;
                U32 outFirstIdx = 0u;
                if (!sBakeRedirect.suppressMainScene)
                {
                    outBaseVert = static_cast<U32>(plannedDynVerts);
                    outFirstIdx = static_cast<U32>(plannedDynIndices);
                    plannedDynVerts += vCount;
                    plannedDynIndices += addedIdxCount;
                    PendingDynamicPackJob job{};
                    job.kind = DynPackJobKind::StagingOffsetCopy;
                    job.stagingVertOffset = stagingVertStart;
                    job.stagingIdxOffset = stagingIdxStart;
                    job.vertCount = vCount;
                    job.idxCount = addedIdxCount;
                    job.dstBaseVert = outBaseVert;
                    job.dstFirstIdx = outFirstIdx;
                    sPendingDynPackJobs.push_back(job);
                }

                D3D12NativeMeshDrawItem draw{};
                draw.drawId = localObjId;
                draw.firstIndex = outFirstIdx;
                draw.indexCount = addedIdxCount;
                draw.baseVertex = static_cast<S32>(outBaseVert);
                draw.textureSlot = resolvedTexSlot;
                draw.normalTextureSlot = normalTexSlot;
                draw.ormTextureSlot = ormTexSlot;
                draw.emissiveTextureSlot = emissiveTexSlot;
                draw.materialFlags = matFlags;
                draw.pipelineKind = effectiveDrawMode;
                draw.isWater = (effectiveDrawMode == 3u);
                draw.hasLocalCenter = hasDynBounds;
                draw.localCenter = dynLocalCenter;
                draw.worldHalfExtents = dynWorldHalfExtents;
                draw.worldMatrixCamRel = drawWorldMatCamRel;
                draw.baseColor = baseCol;
                draw.materialParams = {roughness, metallic, emissive, 0.0f};
                draw.texCoordScaleBias = {
                    normScaleU,
                    normScaleV,
                    resolvedAlphaCutoff,
                    (effectiveDrawMode == 2u) ? 1.0f : 0.0f};
                if (isRiggedDraw || skinPalette != nullptr)
                {
                    populateRiggedDrawMetadata(draw, resolvedAvatar, localObjId);
                }
                appendOrdinaryDraw(draw);
                if (effectiveDrawMode == 3u)
                {
                    ++waterDrawsEmitted;
                }
                if (!isRiggedDraw)
                {
                    staticIndicesEmitted += addedIdxCount;
                    ++staticDrawsEmitted;
                }
                anySubDrawAdded = true;
            }
            else
            {
                if (sBakeRedirect.active && addedIdxCount >= 3u)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("dyn-ring-cap");
                }
                sUncachedDynStagingIndices.resize(stagingIdxStart);
            }
        }

        if (anySubDrawAdded)
        {
            if (skinPalette)
            {
                sPerAvatarCpuRiggedVerts.add(resolvedAvatar, vCount);
                totalRiggedVertsSkinned += vCount;
            }
            if (!isRiggedDraw)
            {
                staticVertsEmitted += vCount;
            }
            if (!anySubBatchSkippedUnloadedTex)
            {
                renderedDrawKeys.insert(drawKey);
                markVbRangeRendered(vb, vStart, info->mEnd);
                if (sBakeRedirect.active && vb != nullptr)
                {
                    noteBakeVbRangeEmitted(vb, vStart, info->mEnd);
                }
            }
            else
            {
                markVbRangeRendered(vb, vStart, info->mEnd, 0u);
            }
        }
        else
        {
            sUncachedDynStagingVerts.resize(stagingVertStart);
            if (anySubBatchSkippedUnloadedTex)
            {
                markVbRangeRendered(vb, vStart, info->mEnd, 0u);
            }
            else if (!sBakeRedirect.hasIncompleteBake)
            {
                markVbRangeIntentionallySkipped();
            }
        }
    }

    void SceneGBufferRecorder::appendDrawInfoBatch(LLDrawInfo* info, bool isRiggedPass, U32 drawMode,
        LLViewerTexture* overrideTex, const LLColor4* fallbackFaceColor,
        U32 poolType, U32 callerObjLocalId, float precomputedDistSq,
        U32 passType, bool cacheOnly)
    {
        auto& texResolver = *texResolverPtr;
        (void)texResolver;
        const bool matches = tracedPbrFace && info && pbrTraceBatchContainsFace(*info, *tracedPbrFace);
        const std::size_t firstDraw = mergedDraws.size();
        std::array<float, 4> pbrEmissiveRgb{};
        if (pbrEmissiveRgbTrial && info && sanitizeLiveFetchedGltfMat(info->mGLTFMaterial.get()) != nullptr)
        {
            const auto& color = info->mGLTFMaterial->mEmissiveColor.mV;
            const bool hasAuthoredEmissiveTex =
                info->mGLTFMaterial->mEmissiveTexture.notNull() ||
                info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull();
            const float c0 = std::isfinite(color[0]) ? std::clamp(color[0], 0.0f, 64.0f) : 0.0f;
            const float c1 = std::isfinite(color[1]) ? std::clamp(color[1], 0.0f, 64.0f) : 0.0f;
            const float c2 = std::isfinite(color[2]) ? std::clamp(color[2], 0.0f, 64.0f) : 0.0f;
            static LLCachedControl<bool> renderGlowPbrCtrl(gSavedSettings, "RenderGlow", true);
            const bool pbrGlowFeatureEnabled = static_cast<bool>(renderGlowPbrCtrl) && LLPipeline::sRenderGlow;
            const LLVertexBuffer* const pbrVb = info->mVertexBuffer.get();
            const U8* const pbrBaseBytePtr = pbrVb ? pbrVb->getMappedData() : nullptr;
            const U8* const pbrEmissiveBase =
                (pbrBaseBytePtr && pbrVb->hasDataType(LLVertexBuffer::TYPE_EMISSIVE))
                    ? (pbrBaseBytePtr + pbrVb->getOffset(LLVertexBuffer::TYPE_EMISSIVE))
                    : nullptr;
            const U32 pbrNumVerts = pbrVb ? static_cast<U32>(std::max<S32>(0, pbrVb->getNumVerts())) : 0u;
            const bool pbrGlowHint =
                info->mHasGlow ||
                (pbrVb != nullptr && doesVbRangeHaveGlow(pbrVb, info->mStart, info->mEnd));
            bool pbrGlowActive = false;
            const float pbrGlow01 = resolveFiredodoVertexGlow01(
                pbrGlowFeatureEnabled,
                pbrGlowHint,
                info->mEnvIntensity,
                pbrEmissiveBase,
                pbrNumVerts,
                info->mStart,
                info->mEnd,
                pbrGlowActive);
            if (std::max({c0, c1, c2}) > 0.0f || hasAuthoredEmissiveTex)
            {
                pbrEmissiveRgb = {c0, c1, c2, hasAuthoredEmissiveTex ? 2.0f : 1.0f};
            }
            else if (pbrGlowActive)
            {
                const auto& bc = info->mGLTFMaterial->mBaseColor.mV;
                const bool hasBaseTex =
                    info->mGLTFMaterial->mBaseColorTexture.notNull() ||
                    info->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull();
                const float hdrGlowScale = pbrGlow01 * (1.20f + pbrGlow01 * 1.80f);
                const float br = std::isfinite(bc[0]) ? std::clamp(bc[0], 0.08f, 4.0f) : 1.0f;
                const float bg = std::isfinite(bc[1]) ? std::clamp(bc[1], 0.08f, 4.0f) : 1.0f;
                const float bb = std::isfinite(bc[2]) ? std::clamp(bc[2], 0.08f, 4.0f) : 1.0f;
                // Packet W=3 modulates TE glow with base RGB; W=4 is untextured PBR TE glow; W=2 is authored emissive map.
                pbrEmissiveRgb = {br * hdrGlowScale, bg * hdrGlowScale, bb * hdrGlowScale, hasBaseTex ? 3.0f : 4.0f};
            }
        }
        else if (info && info->mGLTFMaterial.isNull())
        {
            // Match OpenGL llvovolume.cpp:6572-6613: LLMaterial specular color/exponent apply ONLY when
            // getSpecularID().notNull(); otherwise Shiny drives (s,s,s,s) and matte faces (shiny==0) get zero specular.
            if (info->mMaterial.notNull() && info->mMaterial->getSpecularID().notNull())
            {
                const LLColor4U& spCol = info->mMaterial->getSpecularLightColor();
                pbrEmissiveRgb = {
                    static_cast<float>(spCol.mV[0]) * (1.0f / 255.0f),
                    static_cast<float>(spCol.mV[1]) * (1.0f / 255.0f),
                    static_cast<float>(spCol.mV[2]) * (1.0f / 255.0f),
                    -1.0f};
            }
            else if (info->mSpecularMap.notNull())
            {
                const float sr = std::isfinite(info->mSpecColor.mV[0]) ? std::clamp(info->mSpecColor.mV[0], 0.0f, 1.0f) : 1.0f;
                const float sg = std::isfinite(info->mSpecColor.mV[1]) ? std::clamp(info->mSpecColor.mV[1], 0.0f, 1.0f) : 1.0f;
                const float sb = std::isfinite(info->mSpecColor.mV[2]) ? std::clamp(info->mSpecColor.mV[2], 0.0f, 1.0f) : 1.0f;
                pbrEmissiveRgb = {sr, sg, sb, -1.0f};
            }
            else
            {
                static constexpr float kLegacyShinySpec[4] = {0.0f, 0.25f, 0.50f, 0.75f};
                const float s = kLegacyShinySpec[std::min<U32>(info->mShiny, 3u)];
                pbrEmissiveRgb = {s, s, s, -1.0f};
            }
        }
        const U32 savedBatchScreenGoalDim = texResolverPtr->activeDrawScreenGoalDim;
        const std::uint8_t savedBatchOwnerBit = texResolverPtr->activeDrawOwnerBit;
        const bool savedDrawIsParticle = texResolverPtr->activeDrawIsParticle;
        const bool savedDrawIsAlphaMaskOrFoliage = texResolverPtr->activeDrawIsAlphaMaskOrFoliage;
        texResolverPtr->activeDrawIsParticle = activeHarvestIsParticle;
        const U32 effPassForQuota = (passType != 0u) ? passType : activeHarvestPassType;
        texResolverPtr->activeDrawIsAlphaMaskOrFoliage =
            (poolType == LLDrawPool::POOL_TREE ||
             poolType == LLDrawPool::POOL_GRASS ||
             drawMode == 1u ||
             effPassForQuota == LLRenderPass::PASS_ALPHA_MASK);
        appendDrawInfoBatchImpl(info, isRiggedPass, drawMode, overrideTex, fallbackFaceColor,
                                poolType, callerObjLocalId, precomputedDistSq, passType, cacheOnly, pbrEmissiveRgb);
        texResolverPtr->activeDrawIsAlphaMaskOrFoliage = savedDrawIsAlphaMaskOrFoliage;
        texResolverPtr->activeDrawIsParticle = savedDrawIsParticle;
        texResolverPtr->activeDrawOwnerBit = savedBatchOwnerBit;
        texResolverPtr->activeDrawScreenGoalDim = savedBatchScreenGoalDim;
        if (pbrEmissiveRgb[3] != 0.0f)
        {
            for (std::size_t i = firstDraw; i < mergedDraws.size(); ++i)
            {
                mergedDraws[i].pbrEmissiveRgb = pbrEmissiveRgb;
            }
        }
        if (!matches || ++tracedBatchCount > 4u) return;

        *pbrTrace << " batch=[pass=" << (passType ? passType : activeHarvestPassType)
                  << " pool=" << poolType << " synthetic=" << (callerObjLocalId != 0u)
                  << " cacheOnly=" << cacheOnly << " matrix=";
        appendPbrTraceMatrix(*pbrTrace, info->mTextureMatrix);
        const auto* faceMaterial = tracedPbrFace->getTextureEntry()->getGLTFRenderMaterial();
        *pbrTrace << " sameMaterial=" << (info->mGLTFMaterial.get() == faceMaterial);
        if (info->mGLTFMaterial.notNull() && info->mGLTFMaterial.get() != faceMaterial)
        {
            appendPbrTraceMaterial(*pbrTrace, *info->mGLTFMaterial);
        }
        *pbrTrace << " packetDraws=" << (mergedDraws.size() - firstDraw);
        for (std::size_t i = firstDraw; i < mergedDraws.size() && i - firstDraw < 4u; ++i)
        {
            const auto& draw = mergedDraws[i];
            if (!tracedPbrDrawIndex && (draw.materialFlags & 32u) != 0u)
            {
                tracedPbrDrawIndex = i;
            }
            *pbrTrace << " draw=" << i << ',' << draw.pipelineKind << ',' << draw.materialFlags << ','
                      << draw.useStaticArena;
            for (U32 slot : {draw.textureSlot, draw.normalTextureSlot, draw.ormTextureSlot, draw.emissiveTextureSlot})
            {
                *pbrTrace << ',' << slot;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    const auto& state = nativeCutoverState();
                    const U64 key = state.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
                    if (harvestedTextureKeys.matchesWorldSlotKey(slot, key))
                    {
                        *pbrTrace << ':' << state.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                    }
                    else
                    {
                        *pbrTrace << ":key-mismatch";
                    }
                }
            }
        }
        *pbrTrace << ']';
    }

} // namespace firedodo_d3d12_scene
