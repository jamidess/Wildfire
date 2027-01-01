// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_step2a_static.cpp
 * @brief Step 2A static/retained group harvest, rigged map inputs, and harvestUnrenderedDrawableFaces (M4f).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_gbuffer_recorder_internal.h"
#include "firedodo_d3d12_avatar_impostor_policy_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_rigged_async_pack_internal.h"
#include "firedodo_d3d12_shadow_opt_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"
#include "firedodo_weather_director.h"
#include "llskinningutil.h"
#include "llappviewer.h"

namespace firedodo_d3d12_scene
{
    void resetStep2aMeshStages();
    std::string step2aMeshStagesLog();
    void setStep2aArenaReserveHint(U64 vertices, U64 indices);
    bool hasPreviousMainAvatarMesh(const FrameAvatarDecisionEntry& dec, U32 frame);
    void noteAvatarRepresentationReason(U32 decisionIndex, U32 frame, const char* reason);
    void noteFirstBakeIncompleteSubReason(const char* reason) noexcept;
    void resetAvatarProxyCrossfadeState(U64 uuidLo, U64 uuidHi, std::uint8_t cov255) noexcept;

    namespace
    {
        thread_local U32 sSelfRiggedMapStatsFrame = 0u;
        thread_local std::array<U32, 10> sSelfRiggedMapStats{}; // [hits, gate, unc, key, mat, pal, slc, bnd, tex, pro]
    }

    bool querySelfRiggedMapStatsForFrame(U32 frame, std::array<U32, 10>& outStats) noexcept
    {
        if (sSelfRiggedMapStatsFrame != frame)
        {
            outStats.fill(0u);
            return false;
        }
        outStats = sSelfRiggedMapStats;
        return true;
    }

    std::uint64_t clippedStaticSliceHash(std::uint64_t vboSerial, U32 vboEpoch,
                                         U32 vStart, U32 vEnd, U32 iOffset, U32 iCount,
                                         const std::vector<RenderedVbIntervalNode>& intervals,
                                         S32 head) noexcept;
    extern thread_local bool sLastRiggedDrawDroppedByArenaOrBudget;
    extern thread_local bool sLastRiggedDrawDroppedByArenaFull;
    extern U32 firedodoStep2bFastReplayEraseBySgs(
        std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache,
        const std::unordered_set<const LLSpatialGroup*>& invSgs) noexcept;
    extern U32 firedodoStep2bFastReplayEraseByVbos(
        std::unordered_map<U64, Step2bFastReplayCacheEntry>& fastCache,
        const std::vector<PendingInvalidatedVboSerial>& invVbos) noexcept;

    namespace
    {
    // Retry a different portion of a saturated poll class on the next moving frame.
    // Draws retain their original ordering, including when a texture poll is deferred.
    struct Step2aPollQuota
    {
        U32 resume = 0u;
        U32 requests = 0u;
        U32 issued = 0u;

        bool take(U32 limit)
        {
            if (requests++ < resume || issued >= limit) return false;
            ++issued;
            return true;
        }

        void nextFrame()
        {
            resume = requests > resume + issued ? resume + issued : 0u;
            requests = 0u;
            issued = 0u;
        }
    };

    // Round 28: generated avatar LODs in both rigged fast replays (object records and draw-info
    // maps). A replayed slice whose level should change goes through the full harvest, which
    // repacks it, or keeps the packed level and sets a retry frame when the change cannot happen
    // this frame; until then the replay draws the packed level. Replayed slices still count toward
    // their avatar's level totals.
    struct GeneratedLodReplay
    {
        bool owner = false;
        bool bakeRedirect = false; // the recorder's sBakeRedirect.active
        std::uint8_t desired = 0u;
        float avatarDistMeters = -1.0f;
        U32 avatarLocalId = 0u;
        U32 frame = 0u;
        // Round 48: memoize the lookup from needsHarvest() so noteReplayed() on the same slice
        // reuses it instead of repeating entries.find() twice per rigged hit.
        mutable std::uint64_t lastLookupKey = 0u;
        mutable U32 lastLookupSourceTris = 0u;
        mutable firedodo_d3d12_avatar_generated_lod::SliceLookup lastLookup{};
        mutable bool hasLastLookup = false;

        GeneratedLodReplay(const LLVOAvatar* avatar, U32 avLocalId, std::size_t decisionIdx, U32 frameNum,
                           bool bakeRedirectActive) noexcept
            : bakeRedirect(bakeRedirectActive), avatarLocalId(avLocalId), frame(frameNum)
        {
            owner = firedodo_d3d12_avatar_generated_lod::activeThisFrame() && avatar != nullptr &&
                !avatar->isSelf() && !avatar->isControlAvatar() && avLocalId != 0u;
            desired = (owner && decisionIdx > 0u && decisionIdx < sRoFrameAvatarDecisions.size())
                ? sRoFrameAvatarDecisions[decisionIdx].generatedLodLevel
                : 0u;
            avatarDistMeters = (owner && decisionIdx > 0u && decisionIdx < sRoFrameAvatarDecisions.size())
                ? sRoFrameAvatarDecisions[decisionIdx].distMeters
                : -1.0f;
        }

        std::uint8_t effectiveDesired(const D3D12CachedRiggedSlice& slice) const noexcept
        {
            return firedodo_d3d12_avatar_generated_lod::applyAlphaHairLodGuard(
                desired, avatarDistMeters, slice.isAlphaOrMaskSlice);
        }

        // Round 28b: texture-index slices count too (the harvest simplifies them).
        bool countsSlice(const D3D12CachedRiggedSlice& slice) const noexcept
        {
            return owner && !slice.isClassicPolyMesh;
        }

        bool needsHarvest(const D3D12CachedRiggedSlice& slice) const noexcept
        {
            namespace genlod = firedodo_d3d12_avatar_generated_lod;
            const std::uint8_t sliceDesired = effectiveDesired(slice);
            bool change = false;
            if (!countsSlice(slice) || slice.iCount / 3u < genlod::kMinGeneratedSliceTriangles)
            {
                change = slice.genLodLevel != 0u; // back to the source
            }
            else if (slice.genLodKey == 0u)
            {
                // The harvest derives the key and requests the levels once they matter.
                change = sliceDesired != 0u || slice.genLodLevel != 0u;
            }
            else
            {
                const U32 sourceTris = slice.iCount / 3u;
                const genlod::SliceLookup look = genlod::lookupSlice(slice.genLodKey, sliceDesired, sourceTris, frame);
                lastLookupKey = slice.genLodKey;
                lastLookupSourceTris = sourceTris;
                lastLookup = look;
                hasLastLookup = true;
                switch (look.state)
                {
                case genlod::EntryState::Ready:
                    change = look.view.level != slice.genLodLevel;
                    break;
                case genlod::EntryState::Pending:
                    change = desired == 0u && slice.genLodLevel != 0u;
                    if (sliceDesired == 0u && slice.genLodLevel != 0u)
                    {
                        change = true;
                    }
                    break;
                case genlod::EntryState::Failed:
                    change = slice.genLodLevel != 0u;
                    break;
                case genlod::EntryState::Missing:
                default:
                    change = sliceDesired != 0u || slice.genLodLevel != 0u; // the harvest requests it again
                    break;
                }
            }
            return change && riggedSliceGenLodRetryDue(slice, frame);
        }

        void noteReplayed(const D3D12CachedRiggedSlice& slice, std::uint64_t sliceKey) const noexcept
        {
            namespace genlod = firedodo_d3d12_avatar_generated_lod;
            if (!owner || sliceKey == 0u)
            {
                return;
            }
            const U32 sourceTris = slice.iCount / 3u;
            if (!countsSlice(slice))
            {
                if (!bakeRedirect)
                {
                    genlod::noteDrawnSlice(sliceKey, slice.genLodLevel, slice.vCount, slice.emittedIndexCount / 3u,
                                           genlod::DrawnReason::Classic, frame);
                }
                return;
            }
            const std::uint8_t sliceDesired = effectiveDesired(slice);
            const genlod::SliceLookup look =
                (hasLastLookup && lastLookupKey == slice.genLodKey && lastLookupSourceTris == sourceTris)
                    ? lastLookup
                    : genlod::lookupSlice(slice.genLodKey, sliceDesired, sourceTris, frame);
            if (!bakeRedirect)
            {
                genlod::noteDrawnSlice(sliceKey, slice.genLodLevel, slice.vCount, slice.emittedIndexCount / 3u,
                                       genlod::classifyDrawnSlice(slice.genLodLevel, true, sourceTris, slice.genLodKey,
                                                                  sliceDesired, look.state, look.view.level),
                                       frame);
            }
            const bool waiting = slice.genLodKey != 0u && sourceTris >= genlod::kMinGeneratedSliceTriangles &&
                (look.state == genlod::EntryState::Missing || look.state == genlod::EntryState::Pending);
            genlod::noteAvatarSlice(avatarLocalId, sliceKey, look.levelTriangles,
                                    genlod::isReducibleSlice(slice.genLodKey, sourceTris, look.state), waiting, frame);
        }
    };

    struct ReadyRiggedFaceEmit
    {
        CachedRiggedObjFaceDesc* fd = nullptr;
        LLFace* liveFace = nullptr;
        LLVertexBuffer* liveVb = nullptr;
        const LLMeshSkinInfo* liveSkin = nullptr;
        D3D12CachedRiggedSlice* rSlice = nullptr;
        FrameAvatarSkinPaletteEntry* palEntry = nullptr;
        const LLMatrix4a* skinPalPtr = nullptr;
        U32 skinPalCount = 0u;
        std::uint64_t fullPalHash = 0u;
        std::uint64_t slicePalHash = 0u;
        bool skipEmptyDraw = false;
    };

    U64 captureRiggedSlotExpectedKey(U32 srvSlot) noexcept
    {
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
        if (wi >= kDirectNativeWorldTexSlotCount) return 0u;
        return nativeCutoverState().directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire);
    
    }

    bool isFaceIntentionallyHidden(const LLViewerObject* obj, const LLFace* face, S32 fi) noexcept
    {
        if (!face || !face->hasGeometry()) return true;
        const LLTextureEntry* te = face->getTextureEntry();
        if (!te && obj != nullptr)
        {
            const S32 rawTeOffset = face->getTEOffset();
            const U8 teIdx = (rawTeOffset >= 0 && rawTeOffset < static_cast<S32>(obj->getNumTEs()))
                ? static_cast<U8>(rawTeOffset)
                : static_cast<U8>(fi);
            te = obj->getTE(teIdx);
        }
        const LLGLTFMaterial* gm = te
            ? sanitizeLiveGltfMat(te->getGLTFRenderMaterial() ? te->getGLTFRenderMaterial() : te->getGLTFMaterial())
            : nullptr;
        if (gm != nullptr)
        {
            const bool pbrIsMask = (gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK);
            const bool pbrIsBlend = (gm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND);
            if (pbrIsBlend && gm->mBaseColor.mV[3] < 0.004f)
            {
                return true;
            }
            if (pbrIsMask && gm->mBaseColor.mV[3] < std::clamp(gm->mAlphaCutoff, 0.01f, 0.99f))
            {
                return true;
            }
            if ((pbrIsMask || pbrIsBlend) &&
                isBuiltInInvisibleTexId(gm->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR]))
            {
                return true;
            }
            return false;
        }
        const LLColor4& col = te ? te->getColor() : face->getFaceColor();
        if (col.mV[3] < 0.004f)
        {
            return true;
        }
        const LLMaterial* legacyMat = te ? te->getMaterialParams().get() : nullptr;
        const bool usesAlpha = !legacyMat || legacyMat->getDiffuseAlphaMode() != LLMaterial::DIFFUSE_ALPHA_MODE_NONE;
        if (const LLViewerTexture* primTex = face->getTexture())
        {
            if (primTex->getID() == IMG_INVISIBLE ||
                (usesAlpha && isBuiltInInvisibleTexId(primTex->getID())))
            {
                return true;
            }
        }
        if (te != nullptr &&
            (te->getID() == IMG_INVISIBLE ||
             (usesAlpha && isBuiltInInvisibleTexId(te->getID()))))
        {
            return true;
        }
        return false;
    }
    U32 readWorldTexSlotSrcExtent(U32 srvSlot) noexcept
    {
        if (!firedodoIsWorldTexSrvSlot(srvSlot)) return 0u;
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
        if (wi >= kDirectNativeWorldTexSlotCount) return 0u;
        return nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
    
    }
    bool isRiggedTemplateTexSlotAtFullRes(U32 srvSlot, const LLViewerTexture* texObj, bool isPbr) noexcept
    {
        if (!firedodoIsWorldTexSrvSlot(srvSlot))
        {
            return (texObj == nullptr || texObj->getID() == IMG_DEFAULT || texObj->getID() == IMG_WHITE);
        }
        const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
        if (wi >= kDirectNativeWorldTexSlotCount) return false;
        const U32 fullExt = texObj
            ? static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()))
            : 0u;
        const U32 maxCap = isPbr ? 2048u : kDirectNativeWorldTexDim;
        const bool isFullyDecodedNativeSmallTex =
            texObj != nullptr && fullExt > 0u &&
            (texObj->getDiscardLevel() == 0 ||
             ((texObj->getType() == LLViewerTexture::FETCHED_TEXTURE ||
               texObj->getType() == LLViewerTexture::LOD_TEXTURE) &&
              !static_cast<const LLViewerFetchedTexture*>(texObj)->isFetching() &&
              static_cast<const LLViewerFetchedTexture*>(texObj)->getRawImageLevel() <= 0));
        const U32 targetExt = (fullExt > 64u || isFullyDecodedNativeSmallTex)
            ? std::min<U32>(maxCap, fullExt)
            : std::min<U32>(maxCap, 1024u);
        return nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) >= targetExt;
    
    }
    }

    void RetainedSpatialGroupCacheEntry::noteSolidTextures()
    {
        solidTexRefs.clear();
        for (const RetainedSpatialGroupTemplateDraw& td : templateDraws)
        {
            if (td.basePipelineKind != 0u && td.drawTemplate.pipelineKind == 0u &&
                firedodoIsWorldTexSrvSlot(td.drawTemplate.textureSlot))
            {
                solidTexRefs.push_back({td.primaryKey, td.drawTemplate.textureSlot});
            }
        }
    }

    bool RetainedSpatialGroupCacheEntry::solidTextureShowsHole() const noexcept
    {
        return std::any_of(solidTexRefs.begin(), solidTexRefs.end(), [](const RetainedSpatialGroupSolidTexRef& ref) noexcept {
            return !SceneWorldTexResolver::texSlotIsVerifiedOpaqueBc1ByKey(ref.srvSlot, ref.key, nullptr, true);
        });
    }

    SceneGBufferRecorder::SnapshotDrawRangePtr SceneGBufferRecorder::noteSnapshotDrawRange(SnapshotDrawInput input, std::size_t size)
    {
        auto& range = snapshotDrawProof->ranges[static_cast<std::size_t>(input)];
        ++(snapshotDrawCull ? range.resultReads : range.ambientReads);
        range.entries += size;
        return &range;
    }

    LLCullResult::WorldAlphaGroups SceneGBufferRecorder::readSnapshotOrAmbientAlpha(WorldAlphaKind kind, SnapshotDrawInput input)
    {
        const bool rigged = kind == WorldAlphaKind::Rigged;
        const auto range = snapshotDrawCull
            ? (rigged ? std::pair{snapshotDrawCull->beginRiggedAlphaGroups(), snapshotDrawCull->endRiggedAlphaGroups()}
                      : std::pair{snapshotDrawCull->beginAlphaGroups(), snapshotDrawCull->endAlphaGroups()})
            : (rigged ? std::pair{gPipeline.beginRiggedAlphaGroups(), gPipeline.endRiggedAlphaGroups()}
                      : std::pair{gPipeline.beginAlphaGroups(), gPipeline.endAlphaGroups()});
        if (snapshotDrawProof)
        {
            const std::size_t entries = range.first == range.second ? 0u : static_cast<std::size_t>(range.second - range.first);
            noteSnapshotDrawRange(input, entries);
        }
        return LLCullResult::WorldAlphaGroups{range.first, range.second};
    }

    U32 SceneGBufferRecorder::countAvatarReadyTexturesForCrowd(LLVOAvatar* avp, firedodo_d3d12_scene::Step2aAvatarSample* profile) noexcept
    {
        auto& texResolver = *texResolverPtr;
        auto& sAttachmentBranches = firedodo_d3d12_scene::sceneCrowdPrepassTlsState().attachmentBranches;
        return firedodo_d3d12_scene::countAvatarReadyTexturesForCrowd(avp, texResolver, sAttachmentBranches, profile);
    }

    bool SceneGBufferRecorder::readWorldOpaqueInputRoute()
    {
        return completedCull ? completedCull->getWorldOpaqueInputRoute(frameNum, opaqueRoute) :
            firedodoGetWorldOpaqueInputRoute(frameNum, opaqueRoute);
    }

    std::uint64_t SceneGBufferRecorder::computeDrawableVboStampHash(LLDrawable* d, S32 nFaces, LLPCode dPcode) noexcept
    {
        if (!d || nFaces <= 0)
        {
            return 0u;
        }
        std::uint64_t h = 14695981039346656037ULL;
        auto mixU64 = [&](std::uint64_t v) noexcept {
            h ^= v;
            h *= 1099511628211ULL;
        };
        for (S32 fi = 0; fi < nFaces; ++fi)
        {
            LLFace* f = d->getFace(fi);
            if (!f)
            {
                continue;
            }
            const U32 fPool = f->getPoolType();
            const bool isTreeOrGrass =
                (dPcode == LL_PCODE_LEGACY_TREE ||
                 dPcode == LL_PCODE_LEGACY_GRASS ||
                 fPool == LLDrawPool::POOL_TREE ||
                 fPool == LLDrawPool::POOL_GRASS);
            if (!f->hasGeometry() && !isTreeOrGrass)
            {
                continue;
            }
            if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                fPool == LLDrawPool::POOL_WATER ||
                fPool == LLDrawPool::POOL_WL_SKY)
            {
                continue;
            }
            LLVertexBuffer* vb = f->getVertexBuffer();
            uint64_t vbSerial = 0u;
            uint32_t vbEpoch = 0u;
            if (vb)
            {
                queryVboSerialAndEpochCached(vb, vbSerial, vbEpoch);
            }
            mixU64(static_cast<std::uint64_t>(static_cast<U32>(fi)));
            mixU64(vbSerial);
            mixU64(static_cast<std::uint64_t>(vbEpoch));
            mixU64((static_cast<std::uint64_t>(f->getGeomStart()) << 32u) | static_cast<std::uint64_t>(f->getGeomCount()));
            mixU64((static_cast<std::uint64_t>(static_cast<U32>(std::max<S32>(0, f->getIndicesStart()))) << 32u) |
                   static_cast<std::uint64_t>(f->getIndicesCount()));
            const LLTextureEntry* fTe = f->getTextureEntry();
            const LLGLTFMaterial* fGltf = fTe
                ? (fTe->getGLTFRenderMaterial() ? fTe->getGLTFRenderMaterial() : fTe->getGLTFMaterial())
                : nullptr;
            mixU64(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(f->getTexture())));
            mixU64(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(fGltf)));
            mixU64(lookupMemoizedGltfMatHash(fGltf));
        }
        return h;
    }

    void SceneGBufferRecorder::populateFastRiggedFaceTemplate(
        CachedRiggedObjFaceDesc& fd,
        std::size_t drawsBeforeFace,
        const LLFetchedGLTFMaterial* liveGltfMat,
        LLViewerTexture* liveFaceTex,
        LLViewerTexture* liveNormMap,
        LLViewerTexture* liveSpecMap,
        const LLMeshSkinInfo* liveSkinInfo,
        LLVertexBuffer* faceVb,
        U32 faceVStart,
        U32 faceVEnd,
        bool faceIntentionallyHidden) noexcept
    {
        fd.hasFastGpuTemplate = false;
        fd.skipEmptyDraw = false;
        fd.primarySubTemplate = CachedRiggedSubDrawTemplate{};
        fd.extraSubTemplates.clear();
        if (mergedDraws.size() == drawsBeforeFace)
        {
            bool liveTexLooksUnreadyReal = false;
            if (!faceIntentionallyHidden && liveFaceTex != nullptr)
            {
                const LLUUID& tid = liveFaceTex->getID();
                if (tid.notNull() &&
                    tid != IMG_DEFAULT &&
                    tid != IMG_WHITE &&
                    tid != IMG_DEFAULT_AVATAR &&
                    tid != IMG_INVISIBLE &&
                    (liveFaceTex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                     liveFaceTex->getType() == LLViewerTexture::LOD_TEXTURE) &&
                    !static_cast<const LLViewerFetchedTexture*>(liveFaceTex)->isMissingAsset() &&
                    texResolverPtr != nullptr &&
                    texResolverPtr->lookupKnownResidentTexExtent(liveFaceTex, 0u, false) == 0u)
                {
                    liveTexLooksUnreadyReal = true;
                }
            }
            if (fd.isRiggedFace &&
                liveSkinInfo != nullptr &&
                faceVb != nullptr &&
                (faceIntentionallyHidden || !liveTexLooksUnreadyReal) &&
                (isVbRangeRendered(faceVb, faceVStart, faceVEnd) || faceIntentionallyHidden))
            {
                fd.skipEmptyDraw = true;
                fd.hasFastGpuTemplate = true;
                fd.primarySubTemplate.allTexAtFullRes = true;
            }
            return;
        }
        const std::size_t drawCount = mergedDraws.size() - drawsBeforeFace;
        if (!fd.isRiggedFace ||
            liveSkinInfo == nullptr ||
            drawCount == 0u ||
            drawCount > kMaxCachedRiggedSubDrawsPerFace)
        {
            return;
        }
        const bool isPbr = (liveGltfMat != nullptr);
        LLViewerTexture* normObj = isPbr ? liveGltfMat->mNormalTexture.get() : liveNormMap;
        LLViewerTexture* ormObj  = isPbr ? liveGltfMat->mMetallicRoughnessTexture.get() : liveSpecMap;
        LLViewerTexture* emObj   = isPbr ? liveGltfMat->mEmissiveTexture.get() : nullptr;
        auto isUnreadyFallbackRealTex = [&](LLViewerTexture* tex, U32 slot) noexcept -> bool {
            if (!tex ||
                tex->getID().isNull() ||
                tex->getID() == IMG_DEFAULT ||
                tex->getID() == IMG_WHITE ||
                tex->getID() == IMG_DEFAULT_AVATAR ||
                tex->getID() == IMG_INVISIBLE ||
                worldTextureKeyForTex(tex) == 0u)
            {
                return false;
            }
            if (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                tex->getType() == LLViewerTexture::LOD_TEXTURE)
            {
                if (static_cast<const LLViewerFetchedTexture*>(tex)->isMissingAsset())
                {
                    return false;
                }
            }
            else
            {
                return false;
            }
            return !firedodoIsWorldTexSrvSlot(slot);
        };
        auto captureSubTemplate = [&](const D3D12NativeMeshDrawItem& emitted, CachedRiggedSubDrawTemplate& subTpl) noexcept -> bool {
            if ((emitted.materialFlags & kFiredodoGpuSkinnedArenaFlag) == 0u ||
                emitted.dxrSliceSourceVbo == 0u ||
                emitted.indexCount < 3u)
            {
                return false;
            }
            subTpl.expectedPrimKey = firedodoIsWorldTexSrvSlot(emitted.textureSlot)
                ? captureRiggedSlotExpectedKey(emitted.textureSlot)
                : 0u;
            subTpl.expectedNormKey = firedodoIsWorldTexSrvSlot(emitted.normalTextureSlot)
                ? captureRiggedSlotExpectedKey(emitted.normalTextureSlot)
                : 0u;
            subTpl.expectedOrmKey = firedodoIsWorldTexSrvSlot(emitted.ormTextureSlot)
                ? captureRiggedSlotExpectedKey(emitted.ormTextureSlot)
                : 0u;
            subTpl.expectedEmKey = firedodoIsWorldTexSrvSlot(emitted.emissiveTextureSlot)
                ? captureRiggedSlotExpectedKey(emitted.emissiveTextureSlot)
                : 0u;
            if ((firedodoIsWorldTexSrvSlot(emitted.textureSlot) && subTpl.expectedPrimKey == 0u) ||
                (firedodoIsWorldTexSrvSlot(emitted.normalTextureSlot) && subTpl.expectedNormKey == 0u) ||
                (firedodoIsWorldTexSrvSlot(emitted.ormTextureSlot) && subTpl.expectedOrmKey == 0u) ||
                (firedodoIsWorldTexSrvSlot(emitted.emissiveTextureSlot) && subTpl.expectedEmKey == 0u))
            {
                return false;
            }
            subTpl.riggedSliceKey = emitted.dxrSliceSourceVbo;
            auto itSl = sRiggedSliceCache.find(subTpl.riggedSliceKey);
            if (itSl == sRiggedSliceCache.end())
            {
                return false;
            }
            const D3D12CachedRiggedSlice& sliceRef = itSl->second;
            if (!sliceRef.hasValidBounds ||
                emitted.firstIndex < sliceRef.riggedArenaFirstIdx ||
                static_cast<std::uint64_t>(emitted.firstIndex - sliceRef.riggedArenaFirstIdx) + emitted.indexCount >
                    sliceRef.emittedIndexCount)
            {
                return false;
            }
            subTpl.cachedSlicePtr = &itSl->second;
            subTpl.cachedSliceEraseEpoch = sRiggedSliceEraseEpoch;
            subTpl.firstIndexInSlice = emitted.firstIndex - sliceRef.riggedArenaFirstIdx;
            subTpl.capturedSliceEmittedIndexCount = sliceRef.emittedIndexCount;
            const bool primUnreadyFallback = (drawCount == 1u)
                ? (isUnreadyFallbackRealTex(liveFaceTex, emitted.textureSlot) || sliceRef.usedUnreadyTexFallback)
                : (emitted.textureSlot == 2u || sliceRef.usedUnreadyTexFallback);
            const bool secUnreadyFallback =
                isUnreadyFallbackRealTex(normObj, emitted.normalTextureSlot) ||
                isUnreadyFallbackRealTex(ormObj, emitted.ormTextureSlot) ||
                isUnreadyFallbackRealTex(emObj, emitted.emissiveTextureSlot);
            if (primUnreadyFallback || secUnreadyFallback)
            {
                return false;
            }
            subTpl.observedPrimExtent = readWorldTexSlotSrcExtent(emitted.textureSlot);
            subTpl.observedNormExtent = readWorldTexSlotSrcExtent(emitted.normalTextureSlot);
            subTpl.observedOrmExtent = readWorldTexSlotSrcExtent(emitted.ormTextureSlot);
            subTpl.observedEmExtent = readWorldTexSlotSrcExtent(emitted.emissiveTextureSlot);
            const bool primAtFullRes = !primUnreadyFallback && ((drawCount == 1u)
                ? isRiggedTemplateTexSlotAtFullRes(emitted.textureSlot, liveFaceTex, isPbr)
                : (!firedodoIsWorldTexSrvSlot(emitted.textureSlot) ||
                   subTpl.observedPrimExtent >= kDirectNativeWorldTexDim));
            subTpl.allTexAtFullRes =
                !secUnreadyFallback &&
                primAtFullRes &&
                isRiggedTemplateTexSlotAtFullRes(emitted.normalTextureSlot, normObj, isPbr) &&
                isRiggedTemplateTexSlotAtFullRes(emitted.ormTextureSlot, ormObj, isPbr) &&
                isRiggedTemplateTexSlotAtFullRes(emitted.emissiveTextureSlot, emObj, isPbr);
            subTpl.fastTemplateDraw = emitted;
            subTpl.fastTemplateDraw.pbrRoleUvIndex = 0u;
            subTpl.fastTemplateDraw.hideInMainCameraView = false;
            if (emitted.pbrRoleUvIndex > 0u && emitted.pbrRoleUvIndex <= mergedPbrRoleUvPairs.size())
            {
                subTpl.hasRoleUvPair = true;
                subTpl.roleUvPair = mergedPbrRoleUvPairs[emitted.pbrRoleUvIndex - 1u];
            }
            return true;
        };

        if (!captureSubTemplate(mergedDraws[drawsBeforeFace], fd.primarySubTemplate))
        {
            fd.primarySubTemplate = CachedRiggedSubDrawTemplate{};
            return;
        }
        if (drawCount > 1u)
        {
            fd.extraSubTemplates.reserve(drawCount - 1u);
            for (std::size_t d = 1u; d < drawCount; ++d)
            {
                CachedRiggedSubDrawTemplate extraTpl{};
                if (!captureSubTemplate(mergedDraws[drawsBeforeFace + d], extraTpl))
                {
                    fd.primarySubTemplate = CachedRiggedSubDrawTemplate{};
                    fd.extraSubTemplates.clear();
                    return;
                }
                fd.extraSubTemplates.push_back(extraTpl);
            }
        }
        fd.hasFastGpuTemplate = true;
    }

    CachedRiggedLiveFaceStamp SceneGBufferRecorder::captureLiveRiggedFaceStamp(
        LLViewerObject* obj,
        LLVOVolume* vovol,
        LLFace* rf,
        S32 fi,
        U8 numTes,
        bool queryVboSerial,
        bool& outCacheable) noexcept
    {
        CachedRiggedLiveFaceStamp fs{};
        fs.rawFacePtr = rf;
        if (!rf)
        {
            return fs;
        }
        if (rf->isState(LLFace::TEXTURE_ANIM) || rf->mTextureMatrix != nullptr)
        {
            outCacheable = false;
            return fs;
        }
        LLVertexBuffer* fVb = rf->getVertexBuffer();
        fs.vb = fVb;
        if (queryVboSerial && fVb)
        {
            queryVboSerialAndEpochCached(fVb, fs.expectedVbSerial, fs.expectedVbEpoch);
        }
        fs.geomStart = rf->getGeomStart();
        fs.geomCount = rf->getGeomCount();
        fs.indicesStart = static_cast<U32>(std::max<S32>(0, rf->getIndicesStart()));
        fs.indicesCount = rf->getIndicesCount();
        fs.poolType = rf->getPoolType();
        fs.hasGeom = rf->hasGeometry();
        const LLMeshSkinInfo* liveSkin = rf->mSkinInfo.notNull()
            ? rf->mSkinInfo.get()
            : (vovol ? vovol->getSkinInfo() : nullptr);
        fs.skinInfo = liveSkin;
        fs.skinHash = liveSkin ? liveSkin->mHash : 0u;
        fs.faceAvatar = rf->mAvatar;
        fs.rawTex0 = rf->getTexture();
        fs.rawBaseColTex = rf->getTexture(LLRender::BASECOLOR_MAP);
        fs.rawNormTex = rf->getTexture(LLRender::NORMAL_MAP);
        fs.rawSpecTex = rf->getTexture(LLRender::SPECULAR_MAP);
        const S32 rawTeOff = rf->getTEOffset();
        const U8 teIdx = (rawTeOff >= 0 && rawTeOff < static_cast<S32>(numTes))
            ? static_cast<U8>(rawTeOff)
            : static_cast<U8>(fi);
        fs.teIdx = teIdx;
        const LLTextureEntry* te = rf->getTextureEntry() ? rf->getTextureEntry() : obj->getTE(teIdx);
        fs.rawTePtr = te;
        const LLGLTFMaterial* rawGm = te ? te->getGLTFRenderMaterial() : nullptr;
        const LLGLTFMaterial* rawBaseGm = te ? te->getGLTFMaterial() : nullptr;
        const LLGLTFMaterial* gm = sanitizeLiveGltfMat(rawGm);
        const LLGLTFMaterial* baseGm = sanitizeLiveGltfMat(rawBaseGm);
        const bool isFailedGltfRig =
            (rawGm != nullptr && gm == nullptr) ||
            (rawGm == nullptr && rawBaseGm != nullptr && baseGm == nullptr);
        fs.hasPbrMaterial =
            !isFailedGltfRig &&
            (obj->getRenderMaterialID(teIdx).notNull() ||
             gm != nullptr ||
             baseGm != nullptr);
        if (fs.hasPbrMaterial)
        {
            fs.rawBaseColTex = rf->getTexture(LLRender::BASECOLOR_MAP);
        }
        else
        {
            fs.rawTex0 = rf->getTexture();
            fs.rawNormTex = rf->getTexture(LLRender::NORMAL_MAP);
            fs.rawSpecTex = rf->getTexture(LLRender::SPECULAR_MAP);
            if (!fs.rawTex0)
            {
                fs.rawTeImage = obj->getTEImage(teIdx);
            }
            const LLViewerTexture* primKeyTex = fs.rawTex0 ? fs.rawTex0 : fs.rawTeImage;
            fs.rawTex0WorldKey = primKeyTex ? worldTextureKeyForTex(primKeyTex) : 0u;
        }
        if (te)
        {
            fs.teTexId = te->getID();
            fs.teColor = te->getColor();
            fs.teGlow = te->getGlow();
            fs.teFullbright = te->getFullbright();
            fs.teShiny = te->getShiny();
            fs.teBump = te->getBumpmap();
            fs.rawLegacyMat = te->getMaterialParams().get();
            if (fs.rawLegacyMat)
            {
                fs.hasLegacyMat = true;
                fs.legacyDiffAlphaMode = fs.rawLegacyMat->getDiffuseAlphaMode();
                fs.legacyAlphaMaskCutoff = fs.rawLegacyMat->getAlphaMaskCutoff();
            }
            fs.rawGltfRenderMat = gm;
            fs.rawGltfBaseMat = baseGm;
            if (gm)
            {
                fs.gmBaseColor = gm->mBaseColor;
                fs.gmAlphaCutoff = gm->mAlphaCutoff;
                fs.gmAlphaMode = gm->mAlphaMode;
                for (std::size_t ti = 0u; ti < 4u; ++ti)
                {
                    std::memcpy(&fs.gmTexIdLo[ti], gm->mTextureId[ti].mData, 8u);
                }
                fs.gmTexIdLo[0] ^= lookupMemoizedGltfMatHash(gm);
            }
        }
        else
        {
            fs.teColor = rf->getFaceColor();
        }
        return fs;
    }

    bool SceneGBufferRecorder::validateLiveRiggedObjectRecord(
        CachedRiggedObjReplayRecord& rec,
        LLViewerObject* obj,
        LLVOVolume* vovol,
        LLDrawable* drawable,
        LLVOAvatar* effRigAv,
        S32 numFaces) noexcept
    {
        if (!vovol || vovol->mTextureAnimp != nullptr ||
            vovol->getVolume() == nullptr ||
            (vovol->isMesh() && !vovol->getVolume()->isMeshAssetLoaded()))
        {
            return false;
        }
        const U8 curNumTes = obj->getNumTEs();
        if (rec.rawObjPtr != obj ||
            rec.rawDrawablePtr != drawable ||
            rec.rawAvatarPtr != effRigAv ||
            rec.cachedNumFaces != numFaces ||
            rec.cachedNumTes != curNumTes ||
            rec.faces.empty() ||
            rec.liveFaceStamps.size() != static_cast<std::size_t>(numFaces) ||
            rec.objectId != obj->getID())
        {
            return false;
        }
        const std::uint64_t curLiveGltfEpoch = liveGltfMatMutationEpoch();
        const bool fastCrowdEpochMatch =
            effRigAv != nullptr &&
            !effRigAv->isSelf() &&
            sRoFrameAvatarDecisions.size() > 13u &&
            rec.verifiedGltfEpoch == curLiveGltfEpoch &&
            !drawable->isState(LLDrawable::REBUILD_ALL) &&
            (((frameNum + static_cast<U32>(obj->getLocalID())) & 15u) != 0u);
        const LLMeshSkinInfo* objSkinInfo = vovol->getSkinInfo();
        const LLMeshSkinInfo* lastVerifiedSkin = nullptr;
        const LLGLTFMaterial* prevVerifiedGm = nullptr;
        const LLVertexBuffer* lastVerifiedVb = nullptr;
        std::uint64_t lastVerifiedVbSerial = 0u;
        std::uint32_t lastVerifiedVbEpoch = 0u;
        for (S32 fi = 0; fi < numFaces; ++fi)
        {
            const CachedRiggedLiveFaceStamp& fs = rec.liveFaceStamps[static_cast<std::size_t>(fi)];
            LLFace* rf = drawable->getFace(fi);
            if (rf != fs.rawFacePtr)
            {
                return false;
            }
            if (!rf)
            {
                prevVerifiedGm = nullptr;
                continue;
            }
            if (rf->isState(LLFace::TEXTURE_ANIM) ||
                rf->mTextureMatrix != nullptr ||
                rf->getVertexBuffer() != fs.vb ||
                rf->getGeomStart() != fs.geomStart ||
                rf->getGeomCount() != fs.geomCount ||
                static_cast<U32>(std::max<S32>(0, rf->getIndicesStart())) != fs.indicesStart ||
                rf->getIndicesCount() != fs.indicesCount ||
                rf->getPoolType() != fs.poolType ||
                rf->hasGeometry() != fs.hasGeom ||
                rf->mAvatar != fs.faceAvatar)
            {
                return false;
            }
            if (fs.vb != nullptr && fs.expectedVbSerial != 0u)
            {
                std::uint64_t liveVbSerial = 0u;
                std::uint32_t liveVbEpoch = 0u;
                if (fs.vb == lastVerifiedVb)
                {
                    liveVbSerial = lastVerifiedVbSerial;
                    liveVbEpoch = lastVerifiedVbEpoch;
                }
                else
                {
                    queryVboSerialAndEpochCached(fs.vb, liveVbSerial, liveVbEpoch);
                    lastVerifiedVb = fs.vb;
                    lastVerifiedVbSerial = liveVbSerial;
                    lastVerifiedVbEpoch = liveVbEpoch;
                }
                if (liveVbSerial != fs.expectedVbSerial || liveVbEpoch != fs.expectedVbEpoch)
                {
                    return false;
                }
            }
            const LLMeshSkinInfo* liveSkin = rf->mSkinInfo.notNull()
                ? rf->mSkinInfo.get()
                : objSkinInfo;
            if (liveSkin != fs.skinInfo)
            {
                return false;
            }
            if (liveSkin != lastVerifiedSkin)
            {
                if ((liveSkin ? liveSkin->mHash : 0u) != fs.skinHash)
                {
                    return false;
                }
                lastVerifiedSkin = liveSkin;
            }
            const LLTextureEntry* te = rf->getTextureEntry() ? rf->getTextureEntry() : obj->getTE(fs.teIdx);
            if (te != fs.rawTePtr)
            {
                return false;
            }
            if (fastCrowdEpochMatch)
            {
                if (fs.hasPbrMaterial)
                {
                    const LLGLTFMaterial* rawLiveGm = te ? te->getGLTFRenderMaterial() : nullptr;
                    if (rf->getTexture(LLRender::BASECOLOR_MAP) != fs.rawBaseColTex ||
                        (te && rawLiveGm != fs.rawGltfRenderMat &&
                         sanitizeLiveGltfMat(rawLiveGm) != fs.rawGltfRenderMat))
                    {
                        return false;
                    }
                }
                else if (rf->getTexture() != fs.rawTex0)
                {
                    return false;
                }
                continue;
            }
            if (fs.hasPbrMaterial)
            {
                if (rf->getTexture(LLRender::BASECOLOR_MAP) != fs.rawBaseColTex)
                {
                    return false;
                }
            }
            else
            {
                if (rf->getTexture() != fs.rawTex0 ||
                    rf->getTexture(LLRender::NORMAL_MAP) != fs.rawNormTex ||
                    rf->getTexture(LLRender::SPECULAR_MAP) != fs.rawSpecTex)
                {
                    return false;
                }
                if (!fs.rawTex0 && obj->getTEImage(fs.teIdx) != fs.rawTeImage)
                {
                    return false;
                }
                const LLViewerTexture* livePrimKeyTex = fs.rawTex0 ? fs.rawTex0 : fs.rawTeImage;
                if ((livePrimKeyTex ? worldTextureKeyForTex(livePrimKeyTex) : 0u) != fs.rawTex0WorldKey)
                {
                    return false;
                }
            }
            if (te)
            {
                const LLMaterial* liveLegacyMat = te->getMaterialParams().get();
                if ((!fs.hasPbrMaterial && te->getID() != fs.teTexId) ||
                    te->getColor() != fs.teColor ||
                    te->getGlow() != fs.teGlow ||
                    te->getFullbright() != fs.teFullbright ||
                    te->getShiny() != fs.teShiny ||
                    te->getBumpmap() != fs.teBump ||
                    liveLegacyMat != fs.rawLegacyMat ||
                    (liveLegacyMat != nullptr) != fs.hasLegacyMat ||
                    (liveLegacyMat != nullptr &&
                     (liveLegacyMat->getDiffuseAlphaMode() != fs.legacyDiffAlphaMode ||
                      liveLegacyMat->getAlphaMaskCutoff() != fs.legacyAlphaMaskCutoff)))
                {
                    return false;
                }
                const LLGLTFMaterial* gm = sanitizeLiveGltfMat(te->getGLTFRenderMaterial());
                if (gm != fs.rawGltfRenderMat || sanitizeLiveGltfMat(te->getGLTFMaterial()) != fs.rawGltfBaseMat)
                {
                    return false;
                }
                if (gm)
                {
                    if (!(gm == prevVerifiedGm && fs.sameGmStampAsPrev))
                    {
                        if (gm->mBaseColor != fs.gmBaseColor ||
                            gm->mAlphaCutoff != fs.gmAlphaCutoff ||
                            gm->mAlphaMode != fs.gmAlphaMode)
                        {
                            return false;
                        }
                        const std::uint64_t liveGmHash = lookupMemoizedGltfMatHash(gm);
                        for (std::size_t ti = 0u; ti < 4u; ++ti)
                        {
                            std::uint64_t tidLo = 0u;
                            std::memcpy(&tidLo, gm->mTextureId[ti].mData, 8u);
                            if (ti == 0u)
                            {
                                tidLo ^= liveGmHash;
                            }
                            if (tidLo != fs.gmTexIdLo[ti])
                            {
                                return false;
                            }
                        }
                        prevVerifiedGm = gm;
                    }
                }
                else
                {
                    prevVerifiedGm = nullptr;
                }
            }
            else
            {
                prevVerifiedGm = nullptr;
                if (rf->getFaceColor() != fs.teColor)
                {
                    return false;
                }
            }
        }
        rec.verifiedGltfEpoch = curLiveGltfEpoch;
        return true;
    }

    bool SceneGBufferRecorder::tryReplayCachedRiggedObjectRecord(
        CachedRiggedObjReplayRecord& rec,
        LLViewerObject* obj,
        LLVOVolume* vovol,
        LLDrawable* drawable,
        LLVOAvatar* effRigAv,
        U32 objLocalId,
        std::uint64_t objKey64,
        float objDistSq,
        bool pollRiggedStampThisFrame,
        std::vector<std::uint8_t>* outHandledFaceFlags,
        std::vector<DeferredPartialRiggedVbMark>* outDeferredPartialVbMarks,
        bool* outPartialReplayActive)
    {
        static thread_local std::vector<ReadyRiggedFaceEmit> sReadyRiggedFaceEmits;
        const bool partialMode = !rec.allFacesFastTemplateReady;
        if (outHandledFaceFlags != nullptr)
        {
            outHandledFaceFlags->assign(static_cast<std::size_t>(std::max<S32>(0, rec.cachedNumFaces)), 0u);
        }
        if (outPartialReplayActive != nullptr)
        {
            *outPartialReplayActive = false;
        }
        const bool hasSpatialGroup = (drawable->getSpatialGroup() != nullptr);
        const bool trackVbRanges = hasSpatialGroup || rec.hasDuplicateVbRanges;
        std::uint16_t fastOwnerDecIdx = activeHarvestAvatarDecIdx;
        if (fastOwnerDecIdx == 0u)
        {
            fastOwnerDecIdx = sRoFrameAttachmentOwners.findByAvatar(effRigAv);
        }
        if (fastOwnerDecIdx > 0u && fastOwnerDecIdx < sRoFrameAvatarDecisions.size())
        {
            const FrameAvatarDecisionEntry& rDec = sRoFrameAvatarDecisions[fastOwnerDecIdx];
            if (!rDec.isSelf && (rDec.isInvisible || rDec.isJellyDoll || rDec.suppress3DInMainView))
            {
                rec.lastUsedFrame = frameNum;
                if (hasSpatialGroup)
                {
                    for (const CachedRiggedObjFaceDesc& fd : rec.faces)
                    {
                        LLFace* lf = drawable->getFace(fd.faceIndex);
                        LLVertexBuffer* lvb = lf ? lf->getVertexBuffer() : nullptr;
                        if (lvb) markVbRangeRendered(lvb, fd.vStart, fd.vEnd, 0u);
                    }
                    renderedDrawables.insert(drawable);
                }
                markObjKey64Rendered(objKey64);
                return true;
            }
        }
        const U32 effAvLocalId = static_cast<U32>(effRigAv->getLocalID());
        // Round 28c: the owner's skin cadence from the crowd prepass (see drawinfo batch).
        // Impostor bakes capture the current pose.
        namespace skin = firedodo_d3d12_avatar_skin_cadence;
        U32 effSkinCadence = 1u;
        U32 avatarStagger = skin::avatarStagger(reinterpret_cast<std::uintptr_t>(effRigAv), effAvLocalId);
        const bool hasFastOwnerDec = fastOwnerDecIdx > 0u && fastOwnerDecIdx < sRoFrameAvatarDecisions.size();
        if (!sBakeRedirect.active && hasFastOwnerDec)
        {
            effSkinCadence = sRoFrameAvatarDecisions[fastOwnerDecIdx].skinCadence;
            avatarStagger = sRoFrameAvatarDecisions[fastOwnerDecIdx].skinStagger;
        }
        else if (!sBakeRedirect.active)
        {
            skin::Input skinIn;
            skinIn.self = effRigAv->isSelf();
            skinIn.forceFullRate = skin::fullRateSkinningRequested();
            skinIn.near3D = effRigAv->isD3D12Near3D();
            skinIn.distSq = objDistSq;
            skinIn.throttleFrames = skin::fallbackThrottleFrames(objDistSq);
            skinIn.active3DCrowd = sActive3DCrowdCountThisFrame;
            skinIn.decisionCount = sRoFrameAvatarDecisions.size();
            effSkinCadence = skin::cadence(skinIn);
            if (effRigAv->isControlAvatar())
            {
                LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(effRigAv);
                LLVOAvatar* ctrlOwner = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                skin::AnimeshCadenceInput animIn{};
                animIn.isControlAvatar = true;
                animIn.isAttachedToAvatar = (ctrlOwner != nullptr);
                animIn.attachedOwnerIsSelf = (ctrlOwner != nullptr && ctrlOwner->isSelf());
                animIn.distSq = objDistSq;
                effSkinCadence = skin::resolveAnimeshSkinCadence(animIn, effSkinCadence);
            }
        }
        const bool allowPoseRefreshThisFrame = skin::refreshesThisFrame(effSkinCadence, frameNum, avatarStagger);
        const bool allowPrevVelocityPalette = effSkinCadence <= 1u && !sBakeRedirect.active;
        const bool gpuPressShadow =
            firedodo_d3d12_hybrid_impostor::sHybridTelemetry.autoRegUnderPressure.load(std::memory_order_relaxed) != 0u;
        bool step2aPressCulled = false;
        const bool crowdRankSuppressShadow =
            (fastOwnerDecIdx > 0u && fastOwnerDecIdx < sRoFrameAvatarDecisions.size()) &&
            firedodo_d3d12_shadow_opt::shouldSuppressRiggedAvatarShadow(
                sActive3DCrowdCountThisFrame,
                sRoFrameAvatarDecisions[fastOwnerDecIdx].crowdRank,
                sRoFrameAvatarDecisions[fastOwnerDecIdx].isSelf,
                gpuPressShadow,
                firedodo_d3d12_shadow_opt::pressureAvatarShadowCullEnabled(),
                &step2aPressCulled);
        if (step2aPressCulled)
        {
            firedodo_d3d12_shadow_opt::sShadowOptTelemetry.pressureAvatarShadowCulledDraws.fetch_add(
                1u, std::memory_order_relaxed);
        }

        // Round 28: generated avatar LODs (see GeneratedLodReplay). Replayed slices count toward
        // their avatar's level totals in Phase B.
        const GeneratedLodReplay genLod(effRigAv, effAvLocalId, fastOwnerDecIdx, frameNum, sBakeRedirect.active);

        // Phase A: Zero-side-effect validation of faces in rec.faces using ONLY live LLFace/LLVOVolume owners.
        // In full-object fast-replay mode, any miss returns false cleanly before Phase B mutates mergedDraws.
        // In partial mode (!rec.allFacesFastTemplateReady), valid faces fast-replay while missed/unready faces
        // are left for slow harvest in harvestUnrenderedDrawableFaces.
        sReadyRiggedFaceEmits.clear();
        sReadyRiggedFaceEmits.reserve(rec.faces.size());
        const LLMeshSkinInfo* objSkinInfo = vovol->getSkinInfo();
        const LLMeshSkinInfo* cachedObjSkinInfo = nullptr;
        FrameAvatarSkinPaletteEntry* cachedObjPalEntry = nullptr;
        bool cachedObjPalFailed = false;
        bool anyRigAlreadyRendered = false;
        bool anyNeedsSlowHarvest = false;
        std::size_t pendingSubDrawCount = 0u;
        auto& stRigReplayDemand = nativeCutoverState();
        const U32 curReplayTexCommitSerial =
            stRigReplayDemand.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
        const U64 curReplayEvictEpoch = stRigReplayDemand.worldGpuBudgetEvictionsTotal;
        const bool fastSkipTexSlotVerify =
            rec.verifiedTexSlotsValid &&
            rec.verifiedTexSlotsCommitSerial == curReplayTexCommitSerial &&
            rec.verifiedTexSlotsEvictEpoch == curReplayEvictEpoch &&
            !pollRiggedStampThisFrame &&
            (((frameNum + objLocalId) & 15u) != 0u);
        bool rebuiltTexKeyTable = false;
        auto rebuildRoWorldTexKeyToSlotBudgeted = [&](
            const firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState& st,
            U32 maxRebuildsPerFrame) noexcept {
            const U32 curSerial = st.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
            if (sRoWorldTexKeyToSlot.initialized && sRoWorldTexKeyToSlot.builtCommitSerial == curSerial)
            {
                return;
            }
            static thread_local U32 sBudgetFrame = 0xFFFFFFFFu;
            static thread_local U32 sRebuildsInFrame = 0u;
            if (sBudgetFrame != frameNum)
            {
                sBudgetFrame = frameNum;
                sRebuildsInFrame = 0u;
            }
            if (sRoWorldTexKeyToSlot.initialized && sRebuildsInFrame >= maxRebuildsPerFrame)
            {
                return;
            }
            ++sRebuildsInFrame;
            sRoWorldTexKeyToSlot.rebuildIfNeeded(st);
        };
        auto verifyOrRelocateTexSlot = [&](U32& slot, U64 expectedKey, bool isNorm, U32& verifiedSlot, U64& verifiedKey) noexcept -> bool {
            if (slot == verifiedSlot && expectedKey == verifiedKey)
            {
                return true;
            }
            if (firedodoIsWorldTexSrvSlot(slot) && !cachedWorldTextureSlotMatchesKey(slot, expectedKey, isNorm))
            {
                if (expectedKey == 0u)
                {
                    return false;
                }
                U32 relocatedSlot = sRoWorldTexKeyToSlot.findSrvSlot(stRigReplayDemand, expectedKey, isNorm);
                if (!firedodoIsWorldTexSrvSlot(relocatedSlot) && !rebuiltTexKeyTable)
                {
                    rebuildRoWorldTexKeyToSlotBudgeted(stRigReplayDemand, 2u);
                    rebuiltTexKeyTable = true;
                    relocatedSlot = sRoWorldTexKeyToSlot.findSrvSlot(stRigReplayDemand, expectedKey, isNorm);
                }
                if (!firedodoIsWorldTexSrvSlot(relocatedSlot))
                {
                    return false;
                }
                slot = relocatedSlot;
            }
            verifiedSlot = slot;
            verifiedKey = expectedKey;
            return true;
        };
        U32 verifiedPrimSlot = 0xFFFFFFFFu;
        U64 verifiedPrimKey = 0u;
        U32 verifiedNormSlot = 0xFFFFFFFFu;
        U64 verifiedNormKey = 0u;
        U32 verifiedOrmSlot = 0xFFFFFFFFu;
        U64 verifiedOrmKey = 0u;
        U32 verifiedEmSlot = 0xFFFFFFFFu;
        U64 verifiedEmKey = 0u;

        // R115 (Punkt 5) / Round 144: Live owner/goal demand stamp for rigged fast-replay, reusing
        // precomputed decision/object distSq instead of calling getPositionAgent() 600-1400x/frame.
        const bool isSelfRigReplay = (effRigAv != nullptr && effRigAv->isSelf());
        const float rigReplayDistSq = [&]() noexcept -> float {
            if (hasFastOwnerDec && sRoFrameAvatarDecisions[fastOwnerDecIdx].avatarp == effRigAv)
            {
                const float d2 = sRoFrameAvatarDecisions[fastOwnerDecIdx].distSq;
                if (std::isfinite(d2) && d2 >= 0.0f) return d2;
            }
            if (std::isfinite(objDistSq) && objDistSq >= 0.0f) return objDistSq;
            if (!effRigAv) return 0.0f;
            const LLVector3 p = effRigAv->getPositionAgent();
            const float dx = p.mV[0] - camOriginArr[0];
            const float dy = p.mV[1] - camOriginArr[1];
            const float dz = p.mV[2] - camOriginArr[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            return std::isfinite(d2) ? d2 : 0.0f;
        }();
        const std::uint8_t rigReplayOwnerBit = sBakeRedirect.active
            ? firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake
            : (isSelfRigReplay
                   ? firedodo_d3d12_cutover::kWorldTexOwnerBitSelfAvatar
                   : firedodo_d3d12_cutover::kWorldTexOwnerBitOtherAvatar);
        const U32 rigReplayGoalDim = firedodo_d3d12_cutover::firedodoComputeFastReplayAvatarGoalDim(
            isSelfRigReplay, sBakeRedirect.active, rigReplayDistSq);

        auto markFaceHandled = [&](S32 faceIndex) noexcept {
            if (outHandledFaceFlags != nullptr &&
                faceIndex >= 0 &&
                static_cast<std::size_t>(faceIndex) < outHandledFaceFlags->size())
            {
                (*outHandledFaceFlags)[static_cast<std::size_t>(faceIndex)] = 1u;
            }
        };

        auto resolveAndValidateSubTemplate = [&](CachedRiggedSubDrawTemplate& subTpl,
                                                 std::size_t subCount,
                                                 LLFace* liveFace,
                                                 const CachedRiggedObjFaceDesc& fd,
                                                 bool& inOutQueriedResTex,
                                                 bool& inOutIsPbrRes,
                                                 LLViewerTexture*& inOutPrimResTex,
                                                 LLViewerTexture*& inOutNormResTex,
                                                 LLViewerTexture*& inOutOrmResTex,
                                                 LLViewerTexture*& inOutEmResTex) noexcept -> D3D12CachedRiggedSlice* {
            D3D12CachedRiggedSlice* rSlicePtr =
                (subTpl.cachedSlicePtr != nullptr && subTpl.cachedSliceEraseEpoch == sRiggedSliceEraseEpoch)
                    ? subTpl.cachedSlicePtr
                    : nullptr;
            if (!rSlicePtr)
            {
                auto itSl = sRiggedSliceCache.find(subTpl.riggedSliceKey);
                if (itSl != sRiggedSliceCache.end())
                {
                    rSlicePtr = &itSl->second;
                    subTpl.cachedSlicePtr = rSlicePtr;
                    subTpl.cachedSliceEraseEpoch = sRiggedSliceEraseEpoch;
                }
            }
            if (!rSlicePtr)
            {
                return nullptr;
            }
            D3D12CachedRiggedSlice& rSlice = *rSlicePtr;
            D3D12NativeMeshDrawItem& tpl = subTpl.fastTemplateDraw;
            // A rebuilt bind slice can get a new index offset in the same arena generation.
            const bool sliceValid =
                rSlice.riggedArenaGeneration == sRiggedBindArenaGeneration &&
                rSlice.skinnedArenaGeneration == sRiggedBindArenaGeneration &&
                rSlice.persistentSkinnedVertCount == rSlice.vCount &&
                rSlice.emittedIndexCount == subTpl.capturedSliceEmittedIndexCount &&
                static_cast<std::uint64_t>(subTpl.firstIndexInSlice) + tpl.indexCount <= rSlice.emittedIndexCount &&
                rSlice.hasValidBounds;
            if (!sliceValid || genLod.needsHarvest(rSlice))
            {
                return nullptr;
            }
            const U32 expectedFirstIndex = rSlice.riggedArenaFirstIdx + subTpl.firstIndexInSlice;
            if (riggedImpostorProbe && tpl.firstIndex == expectedFirstIndex &&
                riggedImpostorProbe->injectStaleIndex &&
                riggedImpostorProbe->injectStaleIndex(riggedImpostorProbe->owner, tpl.drawId))
            {
                tpl.firstIndex ^= 1u;
            }
            if (expectedFirstIndex != tpl.firstIndex)
            {
                if (riggedImpostorProbe && riggedImpostorProbe->record)
                {
                    riggedImpostorProbe->record(riggedImpostorProbe->owner, {
                        firedodo_rigged_impostor::Kind::StaleIndexRejected, frameNum, rSlice.ownerAvatarLocalId,
                        tpl.drawId, subTpl.riggedSliceKey, rSlice.riggedArenaFirstIdx, false});
                }
                return nullptr;
            }
            if (!fastSkipTexSlotVerify)
            {
                Step2aCpuScope attRigTexScope(attStageProfile ? &attStageProfile->attRigTexCheckMs : nullptr);
                if (!verifyOrRelocateTexSlot(tpl.textureSlot, subTpl.expectedPrimKey, false, verifiedPrimSlot, verifiedPrimKey) ||
                    !verifyOrRelocateTexSlot(tpl.normalTextureSlot, subTpl.expectedNormKey, true, verifiedNormSlot, verifiedNormKey) ||
                    !verifyOrRelocateTexSlot(tpl.ormTextureSlot, subTpl.expectedOrmKey, false, verifiedOrmSlot, verifiedOrmKey) ||
                    !verifyOrRelocateTexSlot(tpl.emissiveTextureSlot, subTpl.expectedEmKey, false, verifiedEmSlot, verifiedEmKey))
                {
                    return nullptr;
                }
            }
            // Paket K: Stagger shrunk-slot upgrade & opaque->alpha promotion checks to pollRiggedStampThisFrame
            // (every frame for self, 1-in-32 staggered for remote avatars) instead of scanning all ~1,267
            // replayed rigged faces every single frame whenever any unrelated region texture commits.
            // Slot relocation (verifyOrRelocateTexSlot above) still runs every frame for zero visual glitches.
            if (pollRiggedStampThisFrame)
            {
                Step2aCpuScope attRigStampScope(attStageProfile ? &attStageProfile->attRigStampMs : nullptr);
                auto needsShrunkSlotUpgrade = [&](U32 slot, U32 observedExt) noexcept -> bool {
                    if (!firedodoIsWorldTexSrvSlot(slot) || observedExt <= 64u) return false;
                    const U32 curExt = readWorldTexSlotSrcExtent(slot);
                    const U32 wantExt = std::min<U32>(observedExt, rigReplayGoalDim);
                    return curExt > 0u && curExt < wantExt;
                };
                if (needsShrunkSlotUpgrade(tpl.textureSlot, subTpl.observedPrimExtent) ||
                    needsShrunkSlotUpgrade(tpl.normalTextureSlot, subTpl.observedNormExtent) ||
                    needsShrunkSlotUpgrade(tpl.ormTextureSlot, subTpl.observedOrmExtent) ||
                    needsShrunkSlotUpgrade(tpl.emissiveTextureSlot, subTpl.observedEmExtent))
                {
                    return nullptr;
                }
                if (tpl.pipelineKind == 0u &&
                    (tpl.materialFlags & 32u) == 0u &&
                    firedodoIsWorldTexSrvSlot(tpl.textureSlot) &&
                    (SceneWorldTexResolver::texSlotIsMaskedByKey(tpl.textureSlot, subTpl.expectedPrimKey) ||
                     SceneWorldTexResolver::texSlotHasAlphaChannelByKey(tpl.textureSlot, subTpl.expectedPrimKey, nullptr)))
                {
                    const LLTextureEntry* lteAlpha = liveFace->getTextureEntry()
                        ? liveFace->getTextureEntry()
                        : obj->getTE(fd.teIdx);
                    const LLMaterial* legacyAlphaMat = lteAlpha ? lteAlpha->getMaterialParams().get() : nullptr;
                    const bool faceForbidsAlpha = (legacyAlphaMat != nullptr) &&
                        (legacyAlphaMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                         legacyAlphaMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE);
                    if (!faceForbidsAlpha)
                    {
                        return nullptr;
                    }
                }
            }
            if (!subTpl.allTexAtFullRes &&
                pollRiggedStampThisFrame &&
                curReplayTexCommitSerial != rec.lastTexCheckCommitSerial)
            {
                const U32 curPrimExt = readWorldTexSlotSrcExtent(tpl.textureSlot);
                const U32 curNormExt = readWorldTexSlotSrcExtent(tpl.normalTextureSlot);
                const U32 curOrmExt = readWorldTexSlotSrcExtent(tpl.ormTextureSlot);
                const U32 curEmExt = readWorldTexSlotSrcExtent(tpl.emissiveTextureSlot);
                const bool needFallbackPromoRebuild =
                    (curPrimExt > subTpl.observedPrimExtent && subTpl.observedPrimExtent < 128u) ||
                    (curNormExt > subTpl.observedNormExtent && subTpl.observedNormExtent < 64u) ||
                    (curOrmExt > subTpl.observedOrmExtent && subTpl.observedOrmExtent < 64u) ||
                    (curEmExt > subTpl.observedEmExtent && subTpl.observedEmExtent < 64u);
                if (needFallbackPromoRebuild)
                {
                    return nullptr;
                }
                if (curPrimExt > subTpl.observedPrimExtent) subTpl.observedPrimExtent = curPrimExt;
                if (curNormExt > subTpl.observedNormExtent) subTpl.observedNormExtent = curNormExt;
                if (curOrmExt > subTpl.observedOrmExtent) subTpl.observedOrmExtent = curOrmExt;
                if (curEmExt > subTpl.observedEmExtent) subTpl.observedEmExtent = curEmExt;
                if (!inOutQueriedResTex)
                {
                    inOutQueriedResTex = true;
                    const LLTextureEntry* lteRes = liveFace->getTextureEntry()
                        ? liveFace->getTextureEntry()
                        : obj->getTE(fd.teIdx);
                    const LLFetchedGLTFMaterial* liveFetchedGltf = lteRes
                        ? sanitizeLiveFetchedGltfMat(dynamic_cast<const LLFetchedGLTFMaterial*>(lteRes->getGLTFRenderMaterial()))
                        : nullptr;
                    inOutIsPbrRes = (liveFetchedGltf != nullptr);
                    inOutPrimResTex = inOutIsPbrRes
                        ? liveFetchedGltf->mBaseColorTexture.get()
                        : (liveFace->getTexture() ? liveFace->getTexture() : obj->getTEImage(fd.teIdx));
                    inOutNormResTex = inOutIsPbrRes ? liveFetchedGltf->mNormalTexture.get() : liveFace->getTexture(LLRender::NORMAL_MAP);
                    inOutOrmResTex = inOutIsPbrRes ? liveFetchedGltf->mMetallicRoughnessTexture.get() : liveFace->getTexture(LLRender::SPECULAR_MAP);
                    inOutEmResTex = inOutIsPbrRes ? liveFetchedGltf->mEmissiveTexture.get() : nullptr;
                }
                const bool primAtFullRes = (subCount == 1u)
                    ? isRiggedTemplateTexSlotAtFullRes(tpl.textureSlot, inOutPrimResTex, inOutIsPbrRes)
                    : (!firedodoIsWorldTexSrvSlot(tpl.textureSlot) ||
                       curPrimExt >= kDirectNativeWorldTexDim);
                subTpl.allTexAtFullRes =
                    primAtFullRes &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.normalTextureSlot, inOutNormResTex, inOutIsPbrRes) &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.ormTextureSlot, inOutOrmResTex, inOutIsPbrRes) &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.emissiveTextureSlot, inOutEmResTex, inOutIsPbrRes);
            }
            return rSlicePtr;
        };

        for (CachedRiggedObjFaceDesc& fd : rec.faces)
        {
            LLFace* liveFace = drawable->getFace(fd.faceIndex);
            LLVertexBuffer* liveVb = liveFace ? liveFace->getVertexBuffer() : nullptr;
            if (!liveVb)
            {
                if (!partialMode)
                {
                    return false;
                }
                fd.hasFastGpuTemplate = false;
                fd.skipEmptyDraw = false;
                fd.extraSubTemplates.clear();
                anyNeedsSlowHarvest = true;
                continue;
            }
            if ((trackVbRanges || partialMode) && isVbRangeRendered(liveVb, fd.vStart, fd.vEnd))
            {
                anyRigAlreadyRendered = true;
                markFaceHandled(fd.faceIndex);
                continue;
            }
            if (!fd.hasFastGpuTemplate)
            {
                if (!partialMode)
                {
                    return false;
                }
                anyNeedsSlowHarvest = true;
                continue;
            }
            if (fd.skipEmptyDraw)
            {
                sReadyRiggedFaceEmits.push_back(ReadyRiggedFaceEmit{
                    &fd,
                    liveFace,
                    liveVb,
                    nullptr,
                    nullptr,
                    nullptr,
                    nullptr,
                    0u,
                    0u,
                    0u,
                    true});
                markFaceHandled(fd.faceIndex);
                continue;
            }
            const LLMeshSkinInfo* liveSkin = liveFace->mSkinInfo.notNull()
                ? liveFace->mSkinInfo.get()
                : objSkinInfo;
            const std::size_t subCount = fd.subTemplateCount();
            if (!fd.isRiggedFace ||
                liveSkin == nullptr ||
                subCount == 0u ||
                subCount > kMaxCachedRiggedSubDrawsPerFace ||
                (mergedDraws.size() + pendingSubDrawCount + subCount) > kMaxDirectNativeSceneDraws)
            {
                if (!partialMode)
                {
                    return false;
                }
                fd.hasFastGpuTemplate = false;
                fd.skipEmptyDraw = false;
                fd.extraSubTemplates.clear();
                anyNeedsSlowHarvest = true;
                continue;
            }

            bool queriedResTex = false;
            bool isPbrRes = false;
            LLViewerTexture* primResTex = nullptr;
            LLViewerTexture* normResTex = nullptr;
            LLViewerTexture* ormResTex = nullptr;
            LLViewerTexture* emResTex = nullptr;
            bool allSubsValid = true;
            D3D12CachedRiggedSlice* primarySlicePtr = nullptr;
            for (std::size_t si = 0u; si < subCount; ++si)
            {
                D3D12CachedRiggedSlice* slPtr = resolveAndValidateSubTemplate(
                    fd.subTemplateAt(si),
                    subCount,
                    liveFace,
                    fd,
                    queriedResTex,
                    isPbrRes,
                    primResTex,
                    normResTex,
                    ormResTex,
                    emResTex);
                if (!slPtr)
                {
                    allSubsValid = false;
                    break;
                }
                if (si == 0u)
                {
                    primarySlicePtr = slPtr;
                }
            }
            if (!allSubsValid || !primarySlicePtr)
            {
                if (!partialMode)
                {
                    return false;
                }
                fd.hasFastGpuTemplate = false;
                fd.skipEmptyDraw = false;
                fd.extraSubTemplates.clear();
                anyNeedsSlowHarvest = true;
                continue;
            }

            D3D12CachedRiggedSlice& rSlice = *primarySlicePtr;
            const bool canSkipPal =
                !allowPoseRefreshThisFrame &&
                rSlice.lastGpuSkinnedFrame != 0u;
            FrameAvatarSkinPaletteEntry* palEntry = nullptr;
            const LLMatrix4a* skinPalPtr = nullptr;
            U32 skinPalCount = rSlice.skinPaletteCount;
            std::uint64_t fullPalHash = rSlice.lastGpuSkinnedPoseHash;
            std::uint64_t slicePalHash = rSlice.skinPaletteHash;
            if (canSkipPal)
            {
                sP23ThrottledPaletteUpdatesSkippedTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            else
            {
                Step2aCpuScope attRigPalScope(attStageProfile ? &attStageProfile->attRigPalMs : nullptr);
                if (cachedObjSkinInfo != liveSkin)
                {
                    // Round 144: Frame-scoped micro-cache across consecutive attachment prims of the
                    // same avatar (sFrameAvatarSkinPaletteCache is a fixed-size per-frame array).
                    static thread_local U32 sReplayPalCacheFrame = 0xFFFFFFFFu;
                    static thread_local const LLVOAvatar* sReplayPalCacheAv = nullptr;
                    static thread_local const LLMeshSkinInfo* sReplayPalCacheSkin = nullptr;
                    static thread_local FrameAvatarSkinPaletteEntry* sReplayPalCacheEntry = nullptr;
                    cachedObjSkinInfo = liveSkin;
                    if (sReplayPalCacheFrame == frameNum &&
                        sReplayPalCacheAv == effRigAv &&
                        sReplayPalCacheSkin == liveSkin &&
                        sReplayPalCacheEntry != nullptr &&
                        sReplayPalCacheEntry->gen == sFrameAvatarSkinPaletteCache.curGen &&
                        sReplayPalCacheEntry->avatarPtr == effRigAv &&
                        sReplayPalCacheEntry->skinInfoPtr == liveSkin &&
                        sReplayPalCacheEntry->palettePtr != nullptr &&
                        sReplayPalCacheEntry->paletteJointCount > 0u)
                    {
                        cachedObjPalEntry = sReplayPalCacheEntry;
                    }
                    else
                    {
                        cachedObjPalEntry = resolveFrameAvatarSkinPalette(effRigAv, liveSkin);
                        if (cachedObjPalEntry && cachedObjPalEntry->palettePtr &&
                            cachedObjPalEntry->paletteJointCount > 0u)
                        {
                            sReplayPalCacheFrame = frameNum;
                            sReplayPalCacheAv = effRigAv;
                            sReplayPalCacheSkin = liveSkin;
                            sReplayPalCacheEntry = cachedObjPalEntry;
                        }
                    }
                    cachedObjPalFailed = (!cachedObjPalEntry || !cachedObjPalEntry->palettePtr ||
                                          cachedObjPalEntry->paletteJointCount == 0u);
                }
                if (cachedObjPalFailed)
                {
                    if (!partialMode)
                    {
                        return false;
                    }
                    fd.hasFastGpuTemplate = false;
                    fd.skipEmptyDraw = false;
                    fd.extraSubTemplates.clear();
                    anyNeedsSlowHarvest = true;
                    continue;
                }
                palEntry = cachedObjPalEntry;
                skinPalPtr = palEntry->palettePtr;
                skinPalCount = palEntry->paletteJointCount;
                fullPalHash = palEntry->palettePoseHash;
                if (fullPalHash == 0u)
                {
                    fullPalHash = 14695981039346656037ULL;
                    for (U32 bi = 0u; bi < skinPalCount; ++bi)
                    {
                        fullPalHash = hashQuantizedBoneMatrix3x4(fullPalHash, skinPalPtr[bi].getF32ptr());
                    }
                    if (fullPalHash == 0u) fullPalHash = 1ULL;
                }
                auto refreshSliceBoundsAndPose = [&](D3D12CachedRiggedSlice& targetSlice) noexcept -> std::uint64_t {
                    if (!allowPoseRefreshThisFrame &&
                        targetSlice.hasValidBounds &&
                        targetSlice.skinPaletteHash != 0u &&
                        targetSlice.lastGpuSkinnedPoseHash != 0u)
                    {
                        return targetSlice.skinPaletteHash;
                    }
                    std::uint64_t computedSliceHash = fullPalHash;
                    if (fullPalHash != 0u &&
                        targetSlice.lastVerifiedFullPalHash == fullPalHash &&
                        targetSlice.hasValidBounds &&
                        targetSlice.skinPaletteHash != 0u)
                    {
                        computedSliceHash = targetSlice.skinPaletteHash;
                    }
                    else if (!targetSlice.jointBindBoxes.empty())
                    {
                        std::uint64_t wh = 14695981039346656037ULL;
                        const std::uint32_t* preHashes =
                            (palEntry && palEntry->jointQuantHashCount > 0u)
                                ? palEntry->jointQuantHashes32.data()
                                : nullptr;
                        const U32 preHashCount = preHashes ? palEntry->jointQuantHashCount : 0u;
                        for (const auto& jb : targetSlice.jointBindBoxes)
                        {
                            if (jb.jointIdx < skinPalCount)
                            {
                                const U32 jIdx = jb.jointIdx;
                                wh = (wh ^ static_cast<std::uint64_t>(jIdx)) * 1099511628211ULL;
                                if (jIdx < preHashCount)
                                {
                                    wh = (wh ^ static_cast<std::uint64_t>(preHashes[jIdx])) * 1099511628211ULL;
                                }
                                else
                                {
                                    wh = hashQuantizedBoneMatrix3x4(wh, skinPalPtr[jIdx].getF32ptr());
                                }
                            }
                        }
                        computedSliceHash = (wh != 0u) ? wh : 1ULL;
                        targetSlice.lastVerifiedFullPalHash = fullPalHash;
                    }
                    else
                    {
                        targetSlice.lastVerifiedFullPalHash = fullPalHash;
                    }
                    if (allowPoseRefreshThisFrame && targetSlice.skinPaletteHash != computedSliceHash)
                    {
                        float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                        float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                        for (const auto& jb : targetSlice.jointBindBoxes)
                        {
                            const U32 jIdx = std::min<U32>(jb.jointIdx, skinPalCount - 1u);
                            const F32* m = skinPalPtr[jIdx].getF32ptr();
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
                        if (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz)
                        {
                            const float refCx = 0.5f * (minWx + maxWx);
                            const float refCy = 0.5f * (minWy + maxWy);
                            const float refCz = 0.5f * (minWz + maxWz);
                            if (palEntry->hasJointWorldBBox)
                            {
                                unionRiggedEnvelopePoint(
                                    palEntry->jointWorldMin[0], palEntry->jointWorldMin[1], palEntry->jointWorldMin[2],
                                    refCx, refCy, refCz, 144.0f, 0.0f, 0.0f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                                unionRiggedEnvelopePoint(
                                    palEntry->jointWorldMax[0], palEntry->jointWorldMax[1], palEntry->jointWorldMax[2],
                                    refCx, refCy, refCz, 144.0f, 0.0f, 0.0f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                            if (palEntry->hasPelvisWorld)
                            {
                                unionRiggedEnvelopePoint(
                                    palEntry->pelvisWorld[0], palEntry->pelvisWorld[1], palEntry->pelvisWorld[2],
                                    refCx, refCy, refCz, 144.0f, 0.20f, 0.25f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                            if (palEntry->hasRootWorld)
                            {
                                unionRiggedEnvelopePoint(
                                    palEntry->rootWorld[0], palEntry->rootWorld[1], palEntry->rootWorld[2],
                                    refCx, refCy, refCz, 144.0f, 0.20f, 0.25f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                            }
                            targetSlice.hasValidBounds = finalizeConservativeRiggedAabb(
                                minWx, minWy, minWz, maxWx, maxWy, maxWz, targetSlice.worldCenter, targetSlice.worldHalfExtents);
                        }
                        targetSlice.skinPaletteHash = computedSliceHash;
                        targetSlice.lastSkinFrame = frameNum;
                    }
                    return computedSliceHash;
                };
                {
                    Step2aCpuScope attRigBndScope(attStageProfile ? &attStageProfile->attRigBoundsMs : nullptr);
                    slicePalHash = refreshSliceBoundsAndPose(rSlice);
                    for (std::size_t si = 1u; si < subCount; ++si)
                    {
                        D3D12CachedRiggedSlice* extraSlicePtr = fd.subTemplateAt(si).cachedSlicePtr;
                        if (extraSlicePtr && extraSlicePtr != primarySlicePtr)
                        {
                            (void)refreshSliceBoundsAndPose(*extraSlicePtr);
                        }
                    }
                }
            }
            sReadyRiggedFaceEmits.push_back(ReadyRiggedFaceEmit{
                &fd,
                liveFace,
                liveVb,
                liveSkin,
                primarySlicePtr,
                palEntry,
                skinPalPtr,
                skinPalCount,
                fullPalHash,
                slicePalHash});
            pendingSubDrawCount += subCount;
            markFaceHandled(fd.faceIndex);
        }

        // Phase B: All faces validated â€” emit pure-value GPU-skinned draws!
        // Round 32: club breakdown part attRigEmitMs (null outside the attachment window).
        Step2aCpuScope attRigEmitScope(attStageProfile ? &attStageProfile->attRigEmitMs : nullptr);
        if (attStageProfile) attStageProfile->attRigEmitFaces += static_cast<U32>(sReadyRiggedFaceEmits.size());
        const bool deferVbMarksForDupRangePartial =
            partialMode && anyNeedsSlowHarvest && rec.hasDuplicateVbRanges && outDeferredPartialVbMarks != nullptr;
        const bool markEmittedVbRangesInPhaseB =
            !deferVbMarksForDupRangePartial && (trackVbRanges || (partialMode && anyNeedsSlowHarvest));
        if (!sReadyRiggedFaceEmits.empty() || !anyNeedsSlowHarvest)
        {
            rec.lastUsedFrame = frameNum;
            if (pollRiggedStampThisFrame)
            {
                rec.lastTexCheckCommitSerial = curReplayTexCommitSerial;
            }
            if (!anyNeedsSlowHarvest && !fastSkipTexSlotVerify)
            {
                rec.verifiedTexSlotsCommitSerial = curReplayTexCommitSerial;
                rec.verifiedTexSlotsEvictEpoch = curReplayEvictEpoch;
                rec.verifiedTexSlotsValid = true;
            }
        }
        const std::array<float, 16> riggedWorldMatCamRel = {
            1.0f, 0.0f, 0.0f, -camOriginArr[0],
            0.0f, 1.0f, 0.0f, -camOriginArr[1],
            0.0f, 0.0f, 1.0f, -camOriginArr[2],
            0.0f, 0.0f, 0.0f,  1.0f};
        U32 lastNotedPrimSlot = 0xFFFFFFFFu;
        U32 lastNotedNormSlot = 0xFFFFFFFFu;
        U32 lastNotedOrmSlot  = 0xFFFFFFFFu;
        U32 lastNotedEmSlot   = 0xFFFFFFFFu;
        U32 fastDirectDrawsEmitted = 0u;
        for (const ReadyRiggedFaceEmit& item : sReadyRiggedFaceEmits)
        {
            const CachedRiggedObjFaceDesc& fd = *item.fd;
            if (item.skipEmptyDraw)
            {
                if (markEmittedVbRangesInPhaseB)
                {
                    markVbRangeRendered(item.liveVb, fd.vStart, fd.vEnd);
                }
                else if (deferVbMarksForDupRangePartial)
                {
                    outDeferredPartialVbMarks->push_back(DeferredPartialRiggedVbMark{item.liveVb, fd.vStart, fd.vEnd});
                }
                continue;
            }
            const std::size_t subCount = fd.subTemplateCount();
            if (fd.fallbackMode == 1u || fd.fallbackMode == 2u)
            {
                const U32 knownSubSlot = (subCount > 0u)
                    ? fd.subTemplateAt(0u).fastTemplateDraw.textureSlot
                    : 2u;
                LLViewerTexture* liveBoostTex = item.liveFace->getTexture(LLRender::BASECOLOR_MAP);
                if (!liveBoostTex &&
                    (subCount == 0u || (fd.subTemplateAt(0u).fastTemplateDraw.materialFlags & 32u) != 0u))
                {
                    const LLTextureEntry* lte = item.liveFace->getTextureEntry()
                        ? item.liveFace->getTextureEntry()
                        : obj->getTE(fd.teIdx);
                    if (lte)
                    {
                        if (const LLGLTFMaterial* rawGltfMat = lte->getGLTFRenderMaterial())
                        {
                            if (const auto* lgm = dynamic_cast<const LLFetchedGLTFMaterial*>(rawGltfMat))
                            {
                                liveBoostTex = lgm->mBaseColorTexture.get();
                            }
                        }
                    }
                }
                if (!liveBoostTex)
                {
                    liveBoostTex = item.liveFace->getTexture();
                    if (!liveBoostTex) liveBoostTex = obj->getTEImage(fd.teIdx);
                }
                if (liveBoostTex)
                {
                    markAndBoostVisibleAlphaOrMaskTex(liveBoostTex, 0u, knownSubSlot);
                }
            }

            D3D12CachedRiggedSlice* lastDispatchedSlice = nullptr;
            U32 lastOutSkinnedBaseVert = 0u;
            for (std::size_t si = 0u; si < subCount; ++si)
            {
                const CachedRiggedSubDrawTemplate& subTpl = fd.subTemplateAt(si);
                D3D12CachedRiggedSlice& rSlice = *(subTpl.cachedSlicePtr);
                const auto& tpl = subTpl.fastTemplateDraw;
                rSlice.lastUsedFrame = frameNum;
                if (!sBakeRedirect.active && subTpl.riggedSliceKey != 0u)
                {
                    rSlice.lastLive3DFrame = frameNum;
                }
                if (tpl.textureSlot != lastNotedPrimSlot)
                {
                    lastNotedPrimSlot = tpl.textureSlot;
                    touchWorldTexSlotFrame(tpl.textureSlot);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stRigReplayDemand, tpl.textureSlot, rigReplayOwnerBit, rigReplayGoalDim);
                    if (subTpl.expectedPrimKey != 0u) harvestedTextureKeys.note(tpl.textureSlot, subTpl.expectedPrimKey);
                }
                if (tpl.normalTextureSlot != lastNotedNormSlot)
                {
                    lastNotedNormSlot = tpl.normalTextureSlot;
                    touchWorldTexSlotFrame(tpl.normalTextureSlot);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stRigReplayDemand, tpl.normalTextureSlot, rigReplayOwnerBit, rigReplayGoalDim);
                    if (subTpl.expectedNormKey != 0u) harvestedTextureKeys.note(tpl.normalTextureSlot, subTpl.expectedNormKey);
                }
                if (tpl.ormTextureSlot != lastNotedOrmSlot)
                {
                    lastNotedOrmSlot = tpl.ormTextureSlot;
                    touchWorldTexSlotFrame(tpl.ormTextureSlot);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stRigReplayDemand, tpl.ormTextureSlot, rigReplayOwnerBit, rigReplayGoalDim);
                    if (subTpl.expectedOrmKey != 0u) harvestedTextureKeys.note(tpl.ormTextureSlot, subTpl.expectedOrmKey);
                }
                if (tpl.emissiveTextureSlot != lastNotedEmSlot)
                {
                    lastNotedEmSlot = tpl.emissiveTextureSlot;
                    touchWorldTexSlotFrame(tpl.emissiveTextureSlot);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stRigReplayDemand, tpl.emissiveTextureSlot, rigReplayOwnerBit, rigReplayGoalDim);
                    if (subTpl.expectedEmKey != 0u) harvestedTextureKeys.note(tpl.emissiveTextureSlot, subTpl.expectedEmKey);
                }

                U32 outSkinnedBaseVert = lastOutSkinnedBaseVert;
                if (&rSlice != lastDispatchedSlice)
                {
                    const std::uint64_t subSlicePalHash =
                        (&rSlice == item.rSlice) ? item.slicePalHash : rSlice.skinPaletteHash;
                    outSkinnedBaseVert = dispatchOrReuseGpuSkinnedSlice(
                        rSlice,
                        rSlice.vCount,
                        allowPoseRefreshThisFrame,
                        allowPrevVelocityPalette,
                        subSlicePalHash,
                        item.fullPalHash,
                        item.palEntry,
                        item.skinPalPtr,
                        item.skinPalCount,
                        effRigAv,
                        item.liveSkin,
                        item.liveSkin->mHash,
                        objLocalId);
                    lastDispatchedSlice = &rSlice;
                    lastOutSkinnedBaseVert = outSkinnedBaseVert;
                    genLod.noteReplayed(rSlice, subTpl.riggedSliceKey);
                }

                const bool noShad = crowdRankSuppressShadow ||
                    (rSlice.geomMaxHalfExtent > 0.0f && rSlice.geomMaxHalfExtent < 0.09f);
                const S32 emittedBaseV = static_cast<S32>(outSkinnedBaseVert);
                if (!sBakeRedirect.active && tpl.pipelineKind != 2u && !tpl.hasTexMatrix2x3)
                {
                    {
                        firedodo_d3d12_gpu_scene::FiredodoCpuDrawPersistentMeta rMeta{};
                        rMeta.isStaticPersistable = false;
                        rMeta.worldTranslation[0] = 0.0f;
                        rMeta.worldTranslation[1] = 0.0f;
                        rMeta.worldTranslation[2] = 0.0f;
                        rMeta.hasExactWorldTranslation = true;
                        stagedPersistentMeta.push_back(rMeta);
                    }
                    sPendingExactWorldTransValid = false;
                    sPendingMultiLodSliceKey = 0u;
                    sPendingVolObjKey64 = 0u;
                    mergedDraws.push_back(tpl);
                    mergedDrawVelocityKeys.push_back(0u);
                    D3D12NativeMeshDrawItem& draw = mergedDraws.back();
                    draw.baseVertex = emittedBaseV;
                    draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                    draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                    draw.hasLocalCenter = rSlice.hasValidBounds;
                    draw.localCenter = rSlice.worldCenter;
                    draw.worldHalfExtents = rSlice.worldHalfExtents;
                    draw.worldMatrixCamRel = riggedWorldMatCamRel;
                    draw.riggedAvatarId = effAvLocalId;
                    draw.materialFlags = (draw.materialFlags | 128u) & ~kSceneRiggedNoShadowFlag;
                    if (noShad) draw.materialFlags |= kSceneRiggedNoShadowFlag;
                    draw.isDynamicShadowCaster = true;
                    draw.hideInMainCameraView = activeHarvestHideInMainCameraView;
                    std::uint16_t fastDitherDecIdx = activeHarvestAvatarDecIdx;
                    if (fastDitherDecIdx == 0u && effAvLocalId != 0u)
                    {
                        fastDitherDecIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(effAvLocalId);
                    }
                    draw.ditherCoverage255 =
                        (fastDitherDecIdx > 0u && fastDitherDecIdx < sRoFrameAvatarDecisions.size())
                            ? sRoFrameAvatarDecisions[fastDitherDecIdx].ditherCoverage3D
                            : 255u;
                    draw.invertBayerDither = 0u;
                    const bool hasFastDec = (fastDitherDecIdx > 0u && fastDitherDecIdx < sRoFrameAvatarDecisions.size());
                    draw.ownerBodyIsBaked = hasFastDec && sRoFrameAvatarDecisions[fastDitherDecIdx].bodyIsBaked;
                    if (hasFastDec && draw.isEyeCorneaOverlayCandidate)
                    {
                        sRoFrameAvatarDecisions[fastDitherDecIdx].observedEyeCorneaOverlayThisFrame = true;
                    }
                    draw.ownerHasEyeCorneaOverlay = hasFastDec &&
                        (sRoFrameAvatarDecisions[fastDitherDecIdx].hasEyeCorneaOverlay ||
                         sRoFrameAvatarDecisions[fastDitherDecIdx].observedEyeCorneaOverlayThisFrame);
                    if (subTpl.hasRoleUvPair && draw.pipelineKind <= 2u && (draw.materialFlags & 32u) != 0u &&
                        mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                    {
                        mergedPbrRoleUvPairs.push_back(subTpl.roleUvPair);
                        draw.pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                    }
                    ++fastDirectDrawsEmitted;
                }
                else
                {
                    D3D12NativeMeshDrawItem draw = tpl;
                    draw.baseVertex = emittedBaseV;
                    draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                    draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                    draw.hasLocalCenter = rSlice.hasValidBounds;
                    draw.localCenter = rSlice.worldCenter;
                    draw.worldHalfExtents = rSlice.worldHalfExtents;
                    draw.worldMatrixCamRel = riggedWorldMatCamRel;
                    if (noShad) draw.materialFlags |= kSceneRiggedNoShadowFlag;
                    else draw.materialFlags &= ~kSceneRiggedNoShadowFlag;
                    if (subTpl.hasRoleUvPair && draw.pipelineKind <= 2u && (draw.materialFlags & 32u) != 0u &&
                        mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                    {
                        mergedPbrRoleUvPairs.push_back(subTpl.roleUvPair);
                        draw.pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                    }
                    populateRiggedDrawMetadata(draw, effRigAv, objLocalId);
                    pushMergedDraw(draw, 0u, false, true);
                }
                ++riggedArenaDrawsEmittedThisFrame;
                if (needEmittedRiggedOutlineSlices)
                {
                    sFrameEmittedRiggedSlices.push_back(EmittedRiggedOutlineSlice{
                        item.liveVb,
                        fd.vStart,
                        fd.iOffset,
                        objLocalId,
                        emittedBaseV,
                        tpl.firstIndex,
                        tpl.indexCount});
                }
            }
            if (markEmittedVbRangesInPhaseB)
            {
                markVbRangeRendered(item.liveVb, fd.vStart, fd.vEnd);
            }
            else if (deferVbMarksForDupRangePartial)
            {
                outDeferredPartialVbMarks->push_back(DeferredPartialRiggedVbMark{item.liveVb, fd.vStart, fd.vEnd});
            }
        }
        if (fastDirectDrawsEmitted > 0u && fastOwnerDecIdx > 0u && fastOwnerDecIdx < sRoFrameAvatarDecisions.size())
        {
            sRoFrameAvatarDecisions[fastOwnerDecIdx].emitted3DDrawCount += fastDirectDrawsEmitted;
        }
        if (!sReadyRiggedFaceEmits.empty())
        {
            if (effAvLocalId != 0u)
            {
                sFrameAdmittedUploadAvatarIds.insert(effAvLocalId);
            }
            sAvatarLastLiveRiggedFrame.set(effRigAv, frameNum);
            ++frameStep2bRiggedFastReplayHits;
        }
        if (partialMode && anyNeedsSlowHarvest)
        {
            if (outPartialReplayActive != nullptr)
            {
                *outPartialReplayActive = (!sReadyRiggedFaceEmits.empty() || anyRigAlreadyRendered);
            }
            return false;
        }
        if (partialMode)
        {
            bool allReadyNow = !rec.faces.empty();
            for (const CachedRiggedObjFaceDesc& fdCheck : rec.faces)
            {
                if (!fdCheck.hasFastGpuTemplate)
                {
                    allReadyNow = false;
                    break;
                }
            }
            rec.allFacesFastTemplateReady = allReadyNow;
        }
        if (!sReadyRiggedFaceEmits.empty() || anyRigAlreadyRendered)
        {
            if (hasSpatialGroup) renderedDrawables.insert(drawable);
            markObjKey64Rendered(objKey64);
        }
        return true;
    }

    void SceneGBufferRecorder::harvestUnrenderedDrawableFaces(LLViewerObject* obj, LLVOAvatar* explicitRigAv, float precomputedObjDistSq)
    {
        if (!obj || obj->isDead() || obj->isHUDAttachment() || mergedDraws.size() >= kMaxDirectNativeSceneDraws)
        {
            return;
        }
        const U32 objLocalId = static_cast<U32>(obj->getLocalID());
        const std::uint64_t objKey64 = makeObjKey64(obj);
        if (!sBakeRedirect.active && isObjKey64Rendered(objKey64))
        {
            return;
        }
        if ((obj->mReflectionProbe.notNull() || obj->isReflectionProbe()) &&
            !isSinglePrimAuthoredMirrorSurface(obj))
        {
            return;
        }
        const LLPCode pcode = obj->getPCode();
        const bool isLegacyTreeOrGrassObj =
            (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_LEGACY_GRASS);
        if (pcode != LL_PCODE_VOLUME && !isLegacyTreeOrGrassObj)
        {
            return;
        }
        LLDrawable* drawable = obj->mDrawable.get();
        if (!drawable || drawable->isDead() || drawable->isState(LLDrawable::FORCE_INVISIBLE))
        {
            return;
        }
        const S32 numFaces = drawable->getNumFaces();
        static thread_local std::vector<std::uint8_t> sPartialRiggedHandledFaceFlags;
        static thread_local std::vector<DeferredPartialRiggedVbMark> sPartialRiggedDeferredVbMarks;
        sPartialRiggedHandledFaceFlags.clear();
        sPartialRiggedDeferredVbMarks.clear();
        CachedRiggedObjReplayRecord* partialRiggedReplayRec = nullptr;
        bool pendingUncachedRiggedReplayMiss = false;
        if (explicitRigAv != nullptr &&
            !explicitRigAv->isDead() &&
            !sBakeRedirect.active &&
            !showDebugAlpha &&
            tracedPbrFace == nullptr &&
            pcode == LL_PCODE_VOLUME &&
            numFaces > 0 &&
            objKey64 != 0u)
        {
            // Round 30: club breakdown part attRigReplayMs (null outside the attachment window).
            Step2aCpuScope attRigReplayScope(attStageProfile ? &attStageProfile->attRigReplayMs : nullptr);
            auto itFastRig = sCachedRiggedObjectFaces.find(objKey64);
            if (itFastRig != sCachedRiggedObjectFaces.end())
            {
                LLVOVolume* fastVovol = static_cast<LLVOVolume*>(obj);
                // Round 32: club breakdown parts attRigValidateMs and attRigReplayPrims.
                if (attStageProfile) ++attStageProfile->attRigReplayPrims;
                bool fastRecordValid = false;
                {
                    Step2aCpuScope attRigValidateScope(attStageProfile ? &attStageProfile->attRigValidateMs : nullptr);
                    fastRecordValid = validateLiveRiggedObjectRecord(
                        itFastRig->second, obj, fastVovol, drawable, explicitRigAv, numFaces);
                }
                if (fastRecordValid)
                {
                    const float fastDistSq = (precomputedObjDistSq >= 0.0f) ? precomputedObjDistSq : 0.0f;
                    const bool pollStamp = explicitRigAv->isSelf() || (((frameNum + objLocalId) & 31u) == 0u);
                    bool partialActive = false;
                    if (tryReplayCachedRiggedObjectRecord(
                            itFastRig->second, obj, fastVovol, drawable, explicitRigAv, objLocalId, objKey64, fastDistSq, pollStamp,
                            &sPartialRiggedHandledFaceFlags, &sPartialRiggedDeferredVbMarks, &partialActive))
                    {
                        if (attStageProfile) ++attStageProfile->attRigReplayHitPrims;
                        return;
                    }
                    if (partialActive)
                    {
                        partialRiggedReplayRec = &itFastRig->second;
                    }
                }
                else
                {
                    sCachedRiggedObjectFaces.erase(itFastRig);
                }
                if (!partialRiggedReplayRec)
                {
                    pendingUncachedRiggedReplayMiss = true;
                }
            }
            else
            {
                const LLVOVolume* fastRigCheckVov = fastAsVolume(obj);
                if (fastRigCheckVov != nullptr &&
                    fastRigCheckVov->isRiggedMesh() &&
                    fastRigCheckVov->mTextureAnimp == nullptr &&
                    fastRigCheckVov->getVolume() != nullptr &&
                    (!fastRigCheckVov->isMesh() || fastRigCheckVov->getVolume()->isMeshAssetLoaded()))
                {
                    bool anyCacheableRigFace = false;
                    bool anyUncacheableTexAnim = false;
                    for (S32 fi = 0; fi < numFaces; ++fi)
                    {
                        LLFace* cf = drawable->getFace(fi);
                        if (!cf) continue;
                        if (cf->isState(LLFace::TEXTURE_ANIM) || cf->mTextureMatrix != nullptr)
                        {
                            anyUncacheableTexAnim = true;
                            break;
                        }
                        if (cf->hasGeometry() &&
                            cf->mSkinInfo.notNull() &&
                            cf->getVertexBuffer() != nullptr &&
                            cf->getGeomCount() >= 3u &&
                            cf->getIndicesCount() >= 3u &&
                            (cf->getGeomStart() + cf->getGeomCount() - 1u) <= 65535u &&
                            !isVbRangeRendered(cf->getVertexBuffer(), cf->getGeomStart(), cf->getGeomStart() + cf->getGeomCount() - 1u) &&
                            !isFaceIntentionallyHidden(obj, cf, fi))
                        {
                            anyCacheableRigFace = true;
                        }
                    }
                    if (anyCacheableRigFace && !anyUncacheableTexAnim)
                    {
                        pendingUncachedRiggedReplayMiss = true;
                    }
                }
            }
        }
        const LLVOVolume* stampVov = (pcode == LL_PCODE_VOLUME) ? fastAsVolume(obj) : nullptr;
        const bool isFlexibleAttachmentObj =
            obj->isAttachment() &&
            stampVov != nullptr &&
            !stampVov->isRiggedMesh() &&
            stampVov->isFlexible();
        const bool isUnriggedAttachmentObj =
            obj->isAttachment() &&
            stampVov != nullptr &&
            !stampVov->isRiggedMesh() &&
            !stampVov->isFlexible();
        struct ScopedDynamicCasterGuard
        {
            bool& slot;
            bool prev;
            ScopedDynamicCasterGuard(bool& s, bool next) noexcept : slot(s), prev(s) { slot = next; }
            ~ScopedDynamicCasterGuard() noexcept { slot = prev; }
        } scopedDynCasterGuard(
            activeHarvestDynamicShadowCaster,
            isUnriggedAttachmentObj || isFlexibleAttachmentObj || isDrawableMovingShadowState(drawable));
        ScopedDynamicCasterGuard scopedAttGuard(
            activeHarvestIsAttachment,
            obj->isAttachment() && !obj->isHUDAttachment());
        ScopedDynamicCasterGuard scopedFlexGuard(
            activeHarvestIsFlexible,
            stampVov != nullptr && stampVov->isFlexible());
        if (partialRiggedReplayRec == nullptr &&
            !sBakeRedirect.active &&
            pcode == LL_PCODE_VOLUME &&
            numFaces > 0 &&
            (obj->isAttachment() || explicitRigAv != nullptr))
        {
            bool fastAnyRenderable = false;
            bool fastAllRendered = true;
            for (S32 fi = 0; fi < numFaces; ++fi)
            {
                LLFace* face = drawable->getFace(fi);
                if (!face || !face->hasGeometry())
                {
                    continue;
                }
                const U32 facePoolType = face->getPoolType();
                if (facePoolType == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                    facePoolType == LLDrawPool::POOL_WATER ||
                    facePoolType == LLDrawPool::POOL_WL_SKY)
                {
                    continue;
                }
                LLVertexBuffer* fastVb = face->getVertexBuffer();
                const U32 fastVCount = face->getGeomCount();
                if (fastVb && fastVCount >= 3u && !face->isState(LLFace::TEXTURE_ANIM) &&
                    isVbRangeRendered(fastVb, face->getGeomStart(), face->getGeomStart() + fastVCount - 1u))
                {
                    fastAnyRenderable = true;
                    continue;
                }
                if (isFaceIntentionallyHidden(obj, face, fi))
                {
                    continue;
                }
                if (!fastVb || fastVCount < 3u || face->getIndicesCount() < 3u)
                {
                    continue;
                }
                fastAllRendered = false;
                break;
            }
            if (fastAnyRenderable && fastAllRendered)
            {
                if (isUnriggedAttachmentObj && objKey64 != 0u && lastObjectSliceKeys.find(objKey64) == lastObjectSliceKeys.end())
                {
                    std::vector<std::uint64_t> sliceKeys;
                    sliceKeys.reserve(static_cast<std::size_t>(numFaces));
                    for (S32 fi = 0; fi < numFaces; ++fi)
                    {
                        LLFace* f = drawable->getFace(fi);
                        if (f && f->getVertexBuffer() && f->getGeomCount() >= 3u)
                        {
                            const std::uint64_t k = findExactRenderedVbSliceKey(
                                f->getVertexBuffer(),
                                f->getGeomStart(),
                                f->getGeomStart() + f->getGeomCount() - 1u);
                            if (k != 0u)
                            {
                                sliceKeys.push_back(k);
                            }
                        }
                    }
                    if (!sliceKeys.empty())
                    {
                        lastObjectSliceKeys[objKey64] = CachedObjectSliceRecord{
                            obj->getID(),
                            std::move(sliceKeys),
                            computeDrawableVboStampHash(drawable, numFaces, pcode)};
                    }
                }
                markObjKey64Rendered(objKey64);
                return;
            }
        }
        if (pendingUncachedRiggedReplayMiss)
        {
            ++frameStep2bRiggedFastReplayMisses;
        }
        const bool canTrackObjVboStamp =
            (pcode == LL_PCODE_VOLUME && numFaces > 0 && objKey64 != 0u &&
             ((!obj->isAttachment() && !explicitRigAv) || isUnriggedAttachmentObj));
        const std::uint64_t curObjVboStampHash = canTrackObjVboStamp
            ? computeDrawableVboStampHash(drawable, numFaces, pcode)
            : 0u;
        const auto itCachedObjSlices = (objKey64 != 0u) ? lastObjectSliceKeys.find(objKey64) : lastObjectSliceKeys.end();
        const bool hasCachedObjSliceKeys =
            canTrackObjVboStamp &&
            (itCachedObjSlices != lastObjectSliceKeys.end() && itCachedObjSlices->second.objectId == obj->getID());
        const bool vboStampMatchesCached =
            hasCachedObjSliceKeys &&
            (itCachedObjSlices->second.vboStampHash == curObjVboStampHash);
        if (partialRiggedReplayRec == nullptr && explicitRigAv == nullptr && !sBakeRedirect.active && pcode == LL_PCODE_VOLUME && numFaces > 0)
        {
            const bool mightNeedSliceKeyRefresh =
                canTrackObjVboStamp &&
                !vboStampMatchesCached;
            if (!mightNeedSliceKeyRefresh)
            {
                bool fastAnyRenderable = false;
                bool fastAllRendered = true;
                for (S32 fi = 0; fi < numFaces; ++fi)
                {
                    LLFace* face = drawable->getFace(fi);
                    if (!face)
                    {
                        continue;
                    }
                    const U32 facePoolType = face->getPoolType();
                    if (!face->hasGeometry() &&
                        facePoolType != LLDrawPool::POOL_TREE &&
                        facePoolType != LLDrawPool::POOL_GRASS)
                    {
                        continue;
                    }
                    if (facePoolType == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                        facePoolType == LLDrawPool::POOL_WATER ||
                        facePoolType == LLDrawPool::POOL_WL_SKY)
                    {
                        continue;
                    }
                    LLVertexBuffer* fastVb = face->getVertexBuffer();
                    const U32 fastVCount = face->getGeomCount();
                    if (!fastVb || fastVCount < 3u)
                    {
                        fastAllRendered = false;
                        break;
                    }
                    const U32 fastVStart = face->getGeomStart();
                    if (face->isState(LLFace::TEXTURE_ANIM) || !isVbRangeRendered(fastVb, fastVStart, fastVStart + fastVCount - 1u))
                    {
                        fastAllRendered = false;
                        break;
                    }
                    fastAnyRenderable = true;
                }
                if (fastAnyRenderable && fastAllRendered)
                {
                    if (persistentGpuSceneWant &&
                        objKey64 != 0u &&
                        firedodo_d3d12_gpu_scene::isVolumeOwnedWithResidentLods(objKey64))
                    {
                        LLVOVolume* fastVov = static_cast<LLVOVolume*>(obj);
                        bool allFastSlicesHaveLod3 =
                            (!fastVov->isMesh() ||
                             (fastVov->isMeshAtTargetLod() && !fastVov->hasStaleMeshFaceGeometry()));
                        for (S32 fi = 0; allFastSlicesHaveLod3 && fi < numFaces; ++fi)
                        {
                            LLFace* face = drawable->getFace(fi);
                            if (!face) continue;
                            const U32 facePoolType = face->getPoolType();
                            if (!face->hasGeometry() &&
                                facePoolType != LLDrawPool::POOL_TREE &&
                                facePoolType != LLDrawPool::POOL_GRASS)
                            {
                                continue;
                            }
                            if (facePoolType == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                                facePoolType == LLDrawPool::POOL_WATER ||
                                facePoolType == LLDrawPool::POOL_WL_SKY)
                            {
                                continue;
                            }
                            LLVertexBuffer* fastVb = face->getVertexBuffer();
                            const U32 fastVCount = face->getGeomCount();
                            if (!fastVb || fastVCount < 3u)
                            {
                                allFastSlicesHaveLod3 = false;
                                break;
                            }
                            const U32 fastVStart = face->getGeomStart();
                            const std::uint64_t exactKey = findExactRenderedVbSliceKey(
                                fastVb, fastVStart, fastVStart + fastVCount - 1u);
                            const auto itLod = (exactKey != 0u)
                                ? sSliceKeyToMultiLodMap.find(exactKey)
                                : sSliceKeyToMultiLodMap.end();
                            if (itLod == sSliceKeyToMultiLodMap.end() ||
                                itLod->second.arenaGen != sStaticArenaGeneration ||
                                (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u)
                            {
                                allFastSlicesHaveLod3 = false;
                                break;
                            }
                        }
                        if (!allFastSlicesHaveLod3)
                        {
                            firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(objKey64);
                            firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(objKey64);
                        }
                    }
                    markObjKey64Rendered(objKey64);
                    return;
                }
            }
        }
        LLVOVolume* vovol = (pcode == LL_PCODE_VOLUME) ? static_cast<LLVOVolume*>(obj) : nullptr;
        const bool isRiggedVol = (vovol != nullptr && vovol->isRiggedMesh());
        LLVOAvatar* rigAv = explicitRigAv ? explicitRigAv : (isRiggedVol ? vovol->getAvatar() : nullptr);
        if (isRiggedVol && (!rigAv || rigAv->isDead()))
        {
            return;
        }
        float objDistSq = (precomputedObjDistSq >= 0.0f) ? precomputedObjDistSq : 0.0f;
        if (precomputedObjDistSq < 0.0f && !obj->isAttachment() && !explicitRigAv)
        {
            const LLVector3 pos = obj->getRenderPosition();
            const LLVector3 refPos = (isRiggedVol && rigAv)
                ? rigAv->getPositionAgent()
                : pos;
            const float dx = refPos.mV[0] - camOriginArr[0];
            const float dy = refPos.mV[1] - camOriginArr[1];
            const float dz = refPos.mV[2] - camOriginArr[2];
            const float centerDistSq = dx * dx + dy * dy + dz * dz;
            float distSq = centerDistSq;
            float halfDiagSq = 0.0f;
            if (drawable->getEntry() != nullptr)
            {
                const LLVector4a* ext = drawable->getSpatialExtents();
                if (ext)
                {
                    const F32* eMin = ext[0].getF32ptr();
                    const F32* eMax = ext[1].getF32ptr();
                    if (eMin && eMax &&
                        std::isfinite(eMin[0]) && std::isfinite(eMin[1]) && std::isfinite(eMin[2]) &&
                        std::isfinite(eMax[0]) && std::isfinite(eMax[1]) && std::isfinite(eMax[2]) &&
                        (eMax[0] > eMin[0] || eMax[1] > eMin[1] || eMax[2] > eMin[2]))
                    {
                        const float cx = std::clamp(camOriginArr[0], eMin[0], eMax[0]);
                        const float cy = std::clamp(camOriginArr[1], eMin[1], eMax[1]);
                        const float cz = std::clamp(camOriginArr[2], eMin[2], eMax[2]);
                        const float adx = camOriginArr[0] - cx;
                        const float ady = camOriginArr[1] - cy;
                        const float adz = camOriginArr[2] - cz;
                        const float aabbDistSq = adx * adx + ady * ady + adz * adz;
                        distSq = std::min(centerDistSq, aabbDistSq);
                        const float ex = eMax[0] - eMin[0];
                        const float ey = eMax[1] - eMin[1];
                        const float ez = eMax[2] - eMin[2];
                        halfDiagSq = 0.25f * (ex * ex + ey * ey + ez * ez);
                    }
                }
            }
            objDistSq = distSq;
            if (distSq > (zFar * zFar * 1.5f))
            {
                return;
            }
            if (!isRiggedVol && !obj->isAttachment() && cam && distSq > 9.0f &&
                !(FiredodoRenderBridge::getInstance().isDXRActive() && distSq <= 400.0f))
            {
                const LLVector3 s = obj->getScale();
                const float drawRad = drawable ? drawable->getRadius() : 0.0f;
                const float maxScale = std::max(s.mV[0], std::max(s.mV[1], s.mV[2]));
                const float baseRad = std::max({1.0f, drawRad * 1.25f, maxScale * 0.9f});
                const float rad = (halfDiagSq > baseRad * baseRad) ? std::sqrt(halfDiagSq) : baseRad;
                if (!cam->sphereInFrustum(refPos, rad + 0.5f))
                {
                    bool keepForNearbySunShadow = false;
                    if (sunShadowSweepActive && distSq <= 4096.0f)
                    {
                        const float shadowReach = std::clamp(rad * 8.0f, 4.0f, 40.0f);
                        const LLVector3 sweptMid = refPos - LLVector3(
                            sunShadowToLight[0] * (shadowReach * 0.5f),
                            sunShadowToLight[1] * (shadowReach * 0.5f),
                            sunShadowToLight[2] * (shadowReach * 0.5f));
                        keepForNearbySunShadow = cam->sphereInFrustum(sweptMid, rad + shadowReach * 0.5f + 0.5f);
                    }
                    if (!keepForNearbySunShadow)
                    {
                        // Section 5: Never frustum-cull overhead roofs/ceilings within the 32m top-down
                        // Weather Shelter Map footprint while weather shelter is active, so indoor rain
                        // never leaks through on frame 0 after a teleport or when looking straight ahead
                        // with DXR disabled.
                        bool keepForWeatherRoofShelter = false;
                        if (roofsWanted)
                        {
                            const float rdx = refPos.mV[0] - camOriginArr[0];
                            const float rdy = refPos.mV[1] - camOriginArr[1];
                            const float rHorizLimit = 32.0f + rad;
                            if ((rdx * rdx + rdy * rdy) <= (rHorizLimit * rHorizLimit) &&
                                (refPos.mV[2] + rad) >= (camOriginArr[2] - 1.0f) &&
                                (refPos.mV[2] - rad) <= (camOriginArr[2] + 96.0f))
                            {
                                keepForWeatherRoofShelter = true;
                            }
                        }
                        if (!keepForWeatherRoofShelter)
                        {
                            return;
                        }
                    }
                }
            }
        }

        const LLMatrix4* modelMat = nullptr;
        LLViewerRegion* drawRegion = drawable->getRegion() ? drawable->getRegion() : obj->getRegion();
        if (!isRiggedVol)
        {
            if (pcode == LL_PCODE_LEGACY_GRASS)
            {
                modelMat = nullptr;
            }
            else if (pcode == LL_PCODE_LEGACY_TREE)
            {
                if (drawRegion)
                {
                    modelMat = &(drawRegion->mRenderMatrix);
                }
            }
            else if (drawable->isState(LLDrawable::ANIMATED_CHILD))
            {
                modelMat = &drawable->getWorldMatrix();
            }
            else if (drawable->isActive() || obj->isAttachment())
            {
                modelMat = &drawable->getRenderMatrix();
            }
            else if (drawRegion)
            {
                modelMat = &(drawRegion->mRenderMatrix);
            }
        }

        bool hasAnyRiggedFaceOnDrawable = isRiggedVol;
        if (!hasAnyRiggedFaceOnDrawable && vovol != nullptr)
        {
            for (S32 fi = 0; fi < numFaces; ++fi)
            {
                const LLFace* rf = drawable->getFace(fi);
                if (rf && rf->mSkinInfo.notNull())
                {
                    hasAnyRiggedFaceOnDrawable = true;
                    break;
                }
            }
        }
        LLVOAvatar* effRigAv = rigAv ? rigAv : (vovol ? vovol->getAvatar() : nullptr);

        const bool isNearbyStaticMesh =
            vovol != nullptr &&
            !hasAnyRiggedFaceOnDrawable &&
            !vovol->isAnimatedObject() &&
            !vovol->isFlexible() &&
            objDistSq <= (256.0f * 256.0f);
        const S32 curActualVolLod = (vovol != nullptr && vovol->getVolume() != nullptr)
            ? std::clamp(LLVolumeLODGroup::getVolumeDetailFromScale(vovol->getVolume()->getDetail()), 0, 3)
            : 0;
        const bool isMeshLodLoaded =
            vovol != nullptr &&
            vovol->getVolume() != nullptr &&
            (!vovol->isMesh() ||
             (vovol->getVolume()->isMeshAssetLoaded() &&
              vovol->isMeshAtTargetLod() &&
              !vovol->hasStaleMeshFaceGeometry()));
        if (sBakeRedirect.active && vovol != nullptr && vovol->isMesh() && !isMeshLodLoaded)
        {
            sBakeRedirect.hasIncompleteBake = true;
            noteFirstBakeIncompleteSubReason("mesh-lod-unloaded");
        }

        const bool canCacheRiggedObjFaces =
            !sBakeRedirect.active &&
            !showDebugAlpha &&
            tracedPbrFace == nullptr &&
            vovol != nullptr &&
            hasAnyRiggedFaceOnDrawable &&
            isMeshLodLoaded &&
            vovol->mTextureAnimp == nullptr &&
            objKey64 != 0u &&
            effRigAv != nullptr &&
            !effRigAv->isDead();
        const bool isSelfRiggedObj = (effRigAv != nullptr && effRigAv->isSelf());
        const bool pollRiggedStampThisFrame = isSelfRiggedObj || (((frameNum + objLocalId) & 31u) == 0u);
        if (canCacheRiggedObjFaces && explicitRigAv == nullptr && partialRiggedReplayRec == nullptr)
        {
            auto itExistingRig = sCachedRiggedObjectFaces.find(objKey64);
            if (itExistingRig != sCachedRiggedObjectFaces.end())
            {
                if (validateLiveRiggedObjectRecord(
                        itExistingRig->second, obj, vovol, drawable, effRigAv, numFaces))
                {
                    bool partialActive = false;
                    if (tryReplayCachedRiggedObjectRecord(
                            itExistingRig->second, obj, vovol, drawable, effRigAv, objLocalId, objKey64, objDistSq, pollRiggedStampThisFrame,
                            &sPartialRiggedHandledFaceFlags, &sPartialRiggedDeferredVbMarks, &partialActive))
                    {
                        return;
                    }
                    if (partialActive)
                    {
                        partialRiggedReplayRec = &itExistingRig->second;
                    }
                }
                else
                {
                    sCachedRiggedObjectFaces.erase(itExistingRig);
                }
            }
        }
        static thread_local std::vector<CachedRiggedLiveFaceStamp> sRecordingLiveFaceStamps;
        bool recordRiggedObjFaces = canCacheRiggedObjFaces;
        const bool hasCachedMeshSliceKeys =
            isNearbyStaticMesh &&
            hasCachedObjSliceKeys;
        const bool needRefreshMeshSliceKeys =
            !sBakeRedirect.active &&
            isNearbyStaticMesh &&
            (!hasCachedMeshSliceKeys || !vboStampMatchesCached);
        if (!sBakeRedirect.active &&
            hasCachedMeshSliceKeys &&
            !showDebugAlpha &&
            vboStampMatchesCached &&
            isMeshLodLoaded &&
            (!drawable->isActive() || isUnriggedAttachmentObj) &&
            (!drawable->isState(LLDrawable::ANIMATED_CHILD) || isUnriggedAttachmentObj) &&
            vovol->mTextureAnimp == nullptr &&
            tracedPbrFace == nullptr &&
            !itCachedObjSlices->second.sliceKeys.empty())
        {
            // Round 30: club breakdown part attStaticReplayMs (null outside the attachment window).
            Step2aCpuScope attStaticReplayScope(attStageProfile ? &attStageProfile->attStaticReplayMs : nullptr);
            bool canFastReplayAllSlices = true;
            bool hasAnyValidVbFace = false;
            bool hasAnyFoliageOrMaskFace = (pcode == LL_PCODE_LEGACY_TREE || pcode == LL_PCODE_LEGACY_GRASS);
            for (S32 fi = 0; fi < numFaces; ++fi)
            {
                LLFace* f = drawable->getFace(fi);
                if (!f || !f->hasGeometry()) continue;
                const U32 fPool = f->getPoolType();
                if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                    fPool == LLDrawPool::POOL_WATER ||
                    fPool == LLDrawPool::POOL_WL_SKY)
                {
                    continue;
                }
                if (fPool == LLDrawPool::POOL_TREE || fPool == LLDrawPool::POOL_GRASS || fPool == LLDrawPool::POOL_ALPHA_MASK)
                {
                    hasAnyFoliageOrMaskFace = true;
                }
                else if (const LLTextureEntry* fTe = f->getTextureEntry())
                {
                    const LLGLTFMaterial* fgm = sanitizeLiveGltfMat(
                        fTe->getGLTFRenderMaterial() ? fTe->getGLTFRenderMaterial() : fTe->getGLTFMaterial());
                    if (fgm && fgm->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
                    {
                        hasAnyFoliageOrMaskFace = true;
                    }
                }
                LLVertexBuffer* fVb = f->getVertexBuffer();
                const U32 fVCount = f->getGeomCount();
                if (!fVb || fVCount < 3u) continue;
                hasAnyValidVbFace = true;
                const U32 fVStart = f->getGeomStart();
                if (f->isState(LLFace::TEXTURE_ANIM) ||
                    isVbRangeRendered(fVb, fVStart, fVStart + fVCount - 1u))
                {
                    canFastReplayAllSlices = false;
                    break;
                }
            }
            if (hasAnyValidVbFace && canFastReplayAllSlices)
            {
                const U32 savedReplayScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
                const bool savedReplayMaskFoliage = texResolverPtr->activeDrawIsAlphaMaskOrFoliage;
                texResolverPtr->activeDrawIsAlphaMaskOrFoliage = hasAnyFoliageOrMaskFace;
                texResolverPtr->activeDrawScreenGoalDim = computeScreenCoverageGoalDim(
                    objDistSq,
                    std::max(0.25f, drawable->getRadius()),
                    kDirectNativeWorldTexDim,
                    hasAnyFoliageOrMaskFace,
                    false);
                const bool replayedAll = replayCachedObjectSlices(
                    objLocalId,
                    objKey64,
                    modelMat,
                    &itCachedObjSlices->second.sliceKeys,
                    &itCachedObjSlices->second.objectId,
                    isUnriggedAttachmentObj,
                    isDrawableMovingShadowState(drawable));
                texResolverPtr->activeDrawIsAlphaMaskOrFoliage = savedReplayMaskFoliage;
                texResolverPtr->activeDrawScreenGoalDim = savedReplayScreenGoal;
                if (replayedAll)
                {
                    markObjKey64Rendered(objKey64);
                    return;
                }
            }
        }
        static thread_local std::vector<std::uint64_t> sCurrentMeshSliceKeys;
        static thread_local std::vector<CachedRiggedObjFaceDesc> sRecordingRiggedFaces;
        if (needRefreshMeshSliceKeys)
        {
            sCurrentMeshSliceKeys.clear();
        }
        if (recordRiggedObjFaces)
        {
            sRecordingRiggedFaces.clear();
        }
        bool anyFacePresentThisFrame = false;

        bool anyRenderableFace = false;
        bool allRenderableFacesRendered = true;
        bool emittedClassicTreeDrawForObj = false;
        LLSpatialGroup* objSgForMultiLod = drawable->getSpatialGroup();
        const bool objMeshCleanLod3ForOwnership =
            vovol != nullptr &&
            (!vovol->isMesh() ||
             (vovol->getLOD() == 3 &&
              curActualVolLod == 3 &&
              vovol->getVolume() != nullptr &&
              vovol->getVolume()->isMeshAssetLoaded() &&
              vovol->isMeshAtTargetLod() &&
              !vovol->hasStaleMeshFaceGeometry()));
        const bool objDrawableCleanForOwnership =
            !drawable->isState(LLDrawable::REBUILD_ALL | LLDrawable::IN_REBUILD_Q) &&
            (objSgForMultiLod == nullptr ||
             !objSgForMultiLod->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO));
        const bool objCandidateForMultiLodOwnership =
            persistentGpuSceneWant &&
            !sBakeRedirect.active &&
            !showDebugAlpha &&
            vovol != nullptr &&
            !vovol->isDead() &&
            !drawable->isActive() &&
            !drawable->isState(LLDrawable::ANIMATED_CHILD) &&
            !hasAnyRiggedFaceOnDrawable &&
            !vovol->isAnimatedObject() &&
            !vovol->isFlexible() &&
            !vovol->isAttachment() &&
            objKey64 != 0u;
        bool objMultiLodComplete =
            objCandidateForMultiLodOwnership &&
            objMeshCleanLod3ForOwnership &&
            objDrawableCleanForOwnership;
        if (objCandidateForMultiLodOwnership && !objMultiLodComplete)
        {
            sFrameIncompleteMultiLodVols.insert(objKey64);
            firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(objKey64);
        }
        U32 objMultiLodCoveredFaceCount = 0u;
        U32 objMultiLodCombinedMask = 0u;
        std::uint64_t objMultiLodCoveredTeMask = 0u;
        std::uint64_t objIntentionallyHiddenTeMask = 0u;
        bool allFacesRecordedInMeshSliceKeys = true;
        auto markObjMultiLodIncomplete = [&]() {
            if (objKey64 != 0u)
            {
                sFrameIncompleteMultiLodVols.insert(objKey64);
                firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(objKey64);
            }
            objMultiLodComplete = false;
        };
        auto sliceKeyHasValidLod3 = [&](std::uint64_t sKey, U32& outMask) noexcept -> bool {
            outMask = 0u;
            if (sKey == 0u)
            {
                return false;
            }
            const auto itLod = sSliceKeyToMultiLodMap.find(sKey);
            if (itLod == sSliceKeyToMultiLodMap.end() ||
                itLod->second.arenaGen != sStaticArenaGeneration ||
                (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u)
            {
                return false;
            }
            outMask = itLod->second.lodEntry.availLodMask;
            return true;
        };
        for (S32 fi = 0; fi < numFaces; ++fi)
        {
            if (partialRiggedReplayRec != nullptr &&
                static_cast<std::size_t>(fi) < sPartialRiggedHandledFaceFlags.size() &&
                sPartialRiggedHandledFaceFlags[static_cast<std::size_t>(fi)] != 0u)
            {
                anyRenderableFace = true;
                anyFacePresentThisFrame = true;
                continue;
            }
            LLFace* face = drawable->getFace(fi);
            if (!face)
            {
                continue;
            }
            const S32 rawTeIdxForLod = face->getTEOffset();
            const U32 faceTeIdxForLod = (rawTeIdxForLod >= 0) ? static_cast<U32>(rawTeIdxForLod) : static_cast<U32>(fi);
            const U32 facePoolType = face->getPoolType();
            if (sBakeRedirect.active && vovol && vovol->isMesh() && isMeshLodLoaded &&
                fi < vovol->getVolume()->getNumVolumeFaces())
            {
                // SL mesh LODs encode an omitted material face as one vertex and
                // three zero indices. A complete atlas never needs that range.
                const auto& surface = vovol->getVolume()->peekVolumeFace(fi);
                if (surface.mNumVertices < 3 || surface.mNumIndices < 3) continue;
            }
            const bool isLegacyTreeOrGrass =
                (pcode == LL_PCODE_LEGACY_TREE ||
                 pcode == LL_PCODE_LEGACY_GRASS ||
                 facePoolType == LLDrawPool::POOL_TREE ||
                 facePoolType == LLDrawPool::POOL_GRASS);
            if (!face->hasGeometry() && !isLegacyTreeOrGrass)
            {
                if (objMultiLodComplete &&
                    (vovol->getLOD() < 3 || curActualVolLod < 3) &&
                    (!vovol->isMesh() || faceTeIdxForLod >= 64u))
                {
                    markObjMultiLodIncomplete();
                }
                continue;
            }
            if (facePoolType == LLDrawPool::POOL_ALPHA_PRE_WATER)
            {
                if (objMultiLodComplete)
                {
                    markObjMultiLodIncomplete();
                }
                continue;
            }
            if (facePoolType == LLDrawPool::POOL_WATER ||
                facePoolType == LLDrawPool::POOL_WL_SKY)
            {
                continue;
            }
            const bool hasTexAnim = face->isState(LLFace::TEXTURE_ANIM);
            if (LLVertexBuffer* fastVb = face->getVertexBuffer())
            {
                U32 fastVStart = face->getGeomStart();
                U32 fastVCount = face->getGeomCount();
                U32 fastICount = face->getIndicesCount();
                if (isLegacyTreeOrGrass && fastVCount < 3u && fastVb->getNumVerts() >= 3u && fastVb->getNumIndices() >= 3u)
                {
                    fastVStart = 0u;
                    fastVCount = fastVb->getNumVerts();
                    fastICount = fastVb->getNumIndices();
                }
                if (fastVCount >= 3u)
                {
                    const U32 fastVEnd = fastVStart + fastVCount - 1u;
                    if (!sBakeRedirect.active && !hasTexAnim && isVbRangeRendered(fastVb, fastVStart, fastVEnd))
                    {
                        bool needsFallbackTexRefresh = false;
                        const bool needExactKeyLookup =
                            objMultiLodComplete ||
                            (needRefreshMeshSliceKeys && isMeshLodLoaded && ((fastICount / 3u) * 3u) >= 3u);
                        const std::uint64_t exactKey = needExactKeyLookup
                            ? findExactRenderedVbSliceKey(fastVb, fastVStart, fastVEnd)
                            : 0u;
                        if (needRefreshMeshSliceKeys && isMeshLodLoaded && ((fastICount / 3u) * 3u) >= 3u)
                        {
                            if (exactKey != 0u)
                            {
                                auto itExistingSlice = staticVboSliceCache.find(exactKey);
                                if (itExistingSlice != staticVboSliceCache.end())
                                {
                                    if (itExistingSlice->second.cachedTexSlot == 2u)
                                    {
                                        needsFallbackTexRefresh = true;
                                    }
                                    else
                                    {
                                        itExistingSlice->second.lastUsedFrame = frameNum;
                                        sCurrentMeshSliceKeys.push_back(exactKey);
                                    }
                                }
                                else
                                {
                                    allFacesRecordedInMeshSliceKeys = false;
                                }
                            }
                            else
                            {
                                allFacesRecordedInMeshSliceKeys = false;
                            }
                        }
                        if (!needsFallbackTexRefresh)
                        {
                            if (objMultiLodComplete)
                            {
                                U32 covMask = 0u;
                                if (sliceKeyHasValidLod3(exactKey, covMask))
                                {
                                    ++objMultiLodCoveredFaceCount;
                                    objMultiLodCombinedMask |= covMask;
                                    if (faceTeIdxForLod < 64u)
                                    {
                                        objMultiLodCoveredTeMask |= (1ull << faceTeIdxForLod);
                                    }
                                }
                                else
                                {
                                    markObjMultiLodIncomplete();
                                }
                            }
                            anyRenderableFace = true;
                            anyFacePresentThisFrame = true;
                            continue;
                        }
                    }
                    else if (sBakeRedirect.active && !hasTexAnim &&
                             isBakeVbRangeEmitted(fastVb, fastVStart, fastVEnd) &&
                             (sBakeRedirect.suppressMainScene || isVbRangeRendered(fastVb, fastVStart, fastVEnd)))
                    {
                        anyRenderableFace = true;
                        anyFacePresentThisFrame = true;
                        continue;
                    }
                }
            }
            const S32 rawTeOffset = face->getTEOffset();
            const U8 teIdx = (rawTeOffset >= 0 && rawTeOffset < static_cast<S32>(obj->getNumTEs()))
                ? static_cast<U8>(rawTeOffset)
                : static_cast<U8>(fi);
            const LLTextureEntry* te = face->getTextureEntry();
            if (!te)
            {
                te = obj->getTE(teIdx);
            }
            const LLUUID renderMatId = obj->getRenderMaterialID(teIdx);
            if (renderMatId.notNull() && (!te || te->getGLTFRenderMaterial() == nullptr))
            {
                obj->updateTEMaterialTextures(teIdx);
                te = face->getTextureEntry() ? face->getTextureEntry() : obj->getTE(teIdx);
            }
            const LLGLTFMaterial* rawRenderGltfMat = te ? te->getGLTFRenderMaterial() : nullptr;
            const LLGLTFMaterial* rawBaseGltfMat = te ? te->getGLTFMaterial() : nullptr;
            const LLGLTFMaterial* renderGltfMat = sanitizeLiveGltfMat(rawRenderGltfMat);
            const LLGLTFMaterial* baseGltfLive = sanitizeLiveGltfMat(rawBaseGltfMat);
            const bool isFailedGltfOnFace =
                (rawRenderGltfMat != nullptr && renderGltfMat == nullptr) ||
                (rawRenderGltfMat == nullptr && rawBaseGltfMat != nullptr && baseGltfLive == nullptr);
            const bool hasPbrMaterial =
                !isFailedGltfOnFace &&
                (renderMatId.notNull() ||
                 renderGltfMat != nullptr ||
                 baseGltfLive != nullptr);
            const bool debugAlphaFaceAllow =
                showDebugAlpha && (!isRiggedVol || LLDrawPoolAlpha::sShowDebugAlphaRigged);
            if (!debugAlphaFaceAllow &&
                renderGltfMat &&
                renderGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND &&
                renderGltfMat->mBaseColor.mV[3] < 0.004f)
            {
                if (faceTeIdxForLod < 64u)
                {
                    objIntentionallyHiddenTeMask |= (1ull << faceTeIdxForLod);
                }
                continue;
            }
            LLColor4 teCol = hasPbrMaterial
                ? (renderGltfMat ? renderGltfMat->mBaseColor : LLColor4::white)
                : (te ? te->getColor() : face->getFaceColor());
            if (isLegacyTreeOrGrass && teCol.mV[3] < 0.01f)
            {
                teCol = LLColor4::white;
            }
            if (hasPbrMaterial &&
                (!renderGltfMat || renderGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE))
            {
                teCol.mV[3] = 1.0f;
            }
            const bool authoredPbrMask = pbrAuthoredMaskTrialEnabled() && renderGltfMat &&
                renderGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK;
            if (!debugAlphaFaceAllow &&
                ((!authoredPbrMask && teCol.mV[3] < 0.004f) ||
                 (!hasPbrMaterial && !te && !isLegacyTreeOrGrass && face->getFaceColor().mV[3] <= 0.004f)))
            {
                if (faceTeIdxForLod < 64u)
                {
                    objIntentionallyHiddenTeMask |= (1ull << faceTeIdxForLod);
                }
                continue;
            }
            LLViewerTexture* faceTex = nullptr;
            if (hasPbrMaterial)
            {
                faceTex = face->getTexture(LLRender::BASECOLOR_MAP);
                if (!faceTex && renderGltfMat)
                {
                    if (auto* fetchedGltf = dynamic_cast<const LLFetchedGLTFMaterial*>(renderGltfMat))
                    {
                        faceTex = fetchedGltf->mBaseColorTexture.get();
                    }
                    if (!faceTex)
                    {
                        const LLUUID& baseColId = renderGltfMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
                        if (baseColId.notNull())
                        {
                            if (LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(baseColId))
                            {
                                LLVOAvatar* bomAv = (rigAv && !rigAv->isDead())
                                    ? rigAv
                                    : (vovol ? vovol->getAvatar() : obj->getAvatar());
                                if (bomAv && !bomAv->isDead())
                                {
                                    const auto bakedIdx =
                                        LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(baseColId);
                                    if (bakedIdx != LLAvatarAppearanceDefines::TEX_NUM_INDICES)
                                    {
                                        faceTex = bomAv->getBakedTexture(bakedIdx);
                                    }
                                }
                                if (!faceTex)
                                {
                                    faceTex = obj->getBakedTextureForMagicId(baseColId);
                                }
                            }
                            else
                            {
                                faceTex = LLViewerTextureManager::getFetchedTexture(
                                    baseColId, FTT_DEFAULT, true, LLGLTexture::BOOST_NONE, LLViewerTexture::LOD_TEXTURE);
                            }
                        }
                    }
                }
            }
            else
            {
                faceTex = face->getTexture();
                if (!faceTex)
                {
                    faceTex = obj->getTEImage(teIdx);
                }
            }
            if (!debugAlphaFaceAllow &&
                !hasPbrMaterial &&
                ((faceTex && faceTex->getID() == IMG_INVISIBLE) ||
                 (te && te->getID() == IMG_INVISIBLE)))
            {
                if (faceTeIdxForLod < 64u)
                {
                    objIntentionallyHiddenTeMask |= (1ull << faceTeIdxForLod);
                }
                continue;
            }
            if (!hasPbrMaterial && faceTex && faceTex->getPrimaryFormat() == GL_ALPHA && !obj->isAttachment() && !isRiggedVol && !isLegacyTreeOrGrass)
            {
                if (faceTeIdxForLod < 64u)
                {
                    objIntentionallyHiddenTeMask |= (1ull << faceTeIdxForLod);
                }
                continue;
            }
            if (faceTex != nullptr &&
                (isLegacyTreeOrGrass ||
                 authoredPbrMask ||
                 (renderGltfMat && renderGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND) ||
                 facePoolType == LLDrawPool::POOL_ALPHA ||
                 facePoolType == LLDrawPool::POOL_ALPHA_MASK ||
                 facePoolType == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
                 teCol.mV[3] < 0.99f ||
                 face->canRenderAsMask()))
            {
                markAndBoostVisibleAlphaOrMaskTex(faceTex, 0u, 2u);
            }
            anyRenderableFace = true;
            LLVertexBuffer* vb = face->getVertexBuffer();
            if (!vb)
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("face-no-vb");
                }
                allRenderableFacesRendered = false;
                if (objMultiLodComplete)
                {
                    markObjMultiLodIncomplete();
                }
                continue;
            }
            U32 vStart = face->getGeomStart();
            U32 vCount = face->getGeomCount();
            U32 iCount = face->getIndicesCount();
            U32 iOffset = static_cast<U32>(std::max<S32>(0, face->getIndicesStart()));
            if (isLegacyTreeOrGrass && vCount < 3u && vb->getNumVerts() >= 3u && vb->getNumIndices() >= 3u)
            {
                vStart = 0u;
                vCount = vb->getNumVerts();
                iOffset = 0u;
                iCount = vb->getNumIndices();
            }
            if (vCount < 3u)
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("face-lt3-verts");
                }
                allRenderableFacesRendered = false;
                if (objMultiLodComplete)
                {
                    markObjMultiLodIncomplete();
                }
                continue;
            }
            const U32 vEnd = vStart + vCount - 1u;
            const U32 trimmedIdxCount = (iCount / 3u) * 3u;
            bool cacheSliceOnly = false;
            const bool alreadyRenderedInMain3D = isVbRangeRendered(vb, vStart, vEnd);
            const bool alreadyEmittedInThisBake = sBakeRedirect.active && isBakeVbRangeEmitted(vb, vStart, vEnd);
            if (!sBakeRedirect.active && alreadyRenderedInMain3D)
            {
                anyFacePresentThisFrame = true;
                const bool needExactKeyLookup =
                    objMultiLodComplete ||
                    (needRefreshMeshSliceKeys && isMeshLodLoaded && trimmedIdxCount >= 3u);
                const std::uint64_t exactKey = needExactKeyLookup
                    ? findExactRenderedVbSliceKey(vb, vStart, vEnd)
                    : 0u;
                if (needRefreshMeshSliceKeys && isMeshLodLoaded && trimmedIdxCount >= 3u)
                {
                    if (exactKey != 0u)
                    {
                        auto itExistingSlice = staticVboSliceCache.find(exactKey);
                        if (itExistingSlice != staticVboSliceCache.end())
                        {
                            itExistingSlice->second.lastUsedFrame = frameNum;
                            if (itExistingSlice->second.cachedTexSlot == 2u && faceTex != nullptr)
                            {
                                const bool existingNeedsAlpha =
                                    (itExistingSlice->second.cachedPipelineKind == 1u ||
                                     itExistingSlice->second.cachedPipelineKind == 2u);
                                rememberWorldTexture(itExistingSlice->second.cachedPrimaryTex, faceTex);
                                itExistingSlice->second.cachedTexSlot = resolveWorldTextureSrvSlot(
                                    faceTex,
                                    2u,
                                    hasPbrMaterial,
                                    hasPbrMaterial ? nativePbrTextureGoalDim(false) : 0u,
                                    false,
                                    existingNeedsAlpha);
                            }
                            sCurrentMeshSliceKeys.push_back(exactKey);
                        }
                        else
                        {
                            allFacesRecordedInMeshSliceKeys = false;
                        }
                    }
                    else
                    {
                        allFacesRecordedInMeshSliceKeys = false;
                    }
                }
                if (objMultiLodComplete)
                {
                    U32 covMask = 0u;
                    if (sliceKeyHasValidLod3(exactKey, covMask))
                    {
                        ++objMultiLodCoveredFaceCount;
                        objMultiLodCombinedMask |= covMask;
                        if (faceTeIdxForLod < 64u)
                        {
                            objMultiLodCoveredTeMask |= (1ull << faceTeIdxForLod);
                        }
                    }
                    else
                    {
                        markObjMultiLodIncomplete();
                    }
                }
                continue;
            }
            if (sBakeRedirect.active && alreadyEmittedInThisBake &&
                (sBakeRedirect.suppressMainScene || alreadyRenderedInMain3D))
            {
                anyFacePresentThisFrame = true;
                continue;
            }
            const U32 numIdxTotal = vb->getNumIndices();
            if (iCount < 3u ||
                vStart >= vb->getNumVerts() ||
                vEnd >= vb->getNumVerts() ||
                vEnd < vStart ||
                vEnd > 65535u ||
                static_cast<std::size_t>(iOffset) + static_cast<std::size_t>(iCount) > static_cast<std::size_t>(numIdxTotal))
            {
                if (sBakeRedirect.active)
                {
                    sBakeRedirect.hasIncompleteBake = true;
                    noteFirstBakeIncompleteSubReason("face-vb-bounds");
                }
                if (!cacheSliceOnly)
                {
                    allRenderableFacesRendered = false;
                }
                if (objMultiLodComplete)
                {
                    markObjMultiLodIncomplete();
                }
                continue;
            }

            const LLMaterial* teMat = (!hasPbrMaterial && te) ? te->getMaterialParams().get() : nullptr;
            const bool isAvatarAttachmentFace = isRiggedVol || face->mSkinInfo.notNull() || obj->isAttachment();
            const bool isBomBakedBodyFaceTex = [&]() noexcept -> bool {
                if (!isAvatarAttachmentFace || hasPbrMaterial) return false;
                auto isBodyBakeUuid = [](const LLUUID& tid) noexcept -> bool {
                    if (!tid.notNull() ||
                        !LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::isBakedImageId(tid))
                    {
                        return false;
                    }
                    const auto bi =
                        LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::assetIdToBakedTextureIndex(tid);
                    return bi != LLAvatarAppearanceDefines::BAKED_HAIR &&
                           bi != LLAvatarAppearanceDefines::BAKED_AUX1 &&
                           bi != LLAvatarAppearanceDefines::BAKED_AUX2 &&
                           bi != LLAvatarAppearanceDefines::BAKED_AUX3;
                };
                if ((faceTex && isBodyBakeUuid(faceTex->getID())) || (te && isBodyBakeUuid(te->getID())))
                {
                    return true;
                }
                LLVOAvatar* bomAv = (effRigAv && !effRigAv->isDead())
                    ? effRigAv
                    : (vovol ? vovol->getAvatar() : obj->getAvatar());
                if (faceTex && bomAv && !bomAv->isDead())
                {
                    static constexpr LLAvatarAppearanceDefines::EBakedTextureIndex kBodyBakes[] = {
                        LLAvatarAppearanceDefines::BAKED_HEAD,
                        LLAvatarAppearanceDefines::BAKED_UPPER,
                        LLAvatarAppearanceDefines::BAKED_LOWER,
                        LLAvatarAppearanceDefines::BAKED_EYES,
                        LLAvatarAppearanceDefines::BAKED_SKIRT,
                        LLAvatarAppearanceDefines::BAKED_LEFT_ARM,
                        LLAvatarAppearanceDefines::BAKED_LEFT_LEG,
                    };
                    for (const auto bi : kBodyBakes)
                    {
                        const LLViewerTexture* bt = bomAv->getBakedTexture(static_cast<U8>(bi));
                        if (bt != nullptr && (bt == faceTex || (faceTex->getID().notNull() && bt->getID() == faceTex->getID())))
                        {
                            return true;
                        }
                    }
                }
                return false;
            }();
            const bool hasExplicitFaceBlinnMask =
                (teMat != nullptr && teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_MASK);
            const bool hasExplicitFaceBlinnBlend =
                (teMat != nullptr && teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_BLEND);
            U32 fallbackMode = 0u;
            if (isLegacyTreeOrGrass)
            {
                fallbackMode = 1u;
            }
            else if (!hasPbrMaterial &&
                     teCol.mV[3] >= 0.99f &&
                     !hasExplicitFaceBlinnBlend &&
                     (hasExplicitFaceBlinnMask ||
                      ((!isAvatarAttachmentFace || isBomBakedBodyFaceTex) &&
                       (facePoolType == LLDrawPool::POOL_ALPHA_MASK ||
                        facePoolType == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
                        (facePoolType != LLDrawPool::POOL_ALPHA && face->canRenderAsMask())))))
            {
                fallbackMode = 1u;
            }
            else if (!hasPbrMaterial &&
                     (hasExplicitFaceBlinnBlend ||
                      facePoolType == LLDrawPool::POOL_ALPHA ||
                      face->isInAlphaPool() ||
                      teCol.mV[3] < 0.99f ||
                      (isAvatarAttachmentFace &&
                       !isBomBakedBodyFaceTex &&
                       !hasExplicitFaceBlinnMask &&
                       (facePoolType == LLDrawPool::POOL_ALPHA_MASK ||
                        facePoolType == LLDrawPool::POOL_FULLBRIGHT_ALPHA_MASK ||
                        face->canRenderAsMask()))))
            {
                fallbackMode = 2u;
            }
            if (teMat &&
                (teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_NONE ||
                 teMat->getDiffuseAlphaMode() == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE) &&
                facePoolType != LLDrawPool::POOL_ALPHA &&
                teCol.mV[3] >= 0.99f)
            {
                fallbackMode = 0u;
            }

            // Static objects in Second Life have face->isState(LLFace::GLOBAL) == true and store their vertices
            // in region-local coordinates [0..256], so they MUST keep modelMat = &(drawRegion->mRenderMatrix)!
            const LLMatrix4* faceModelMat = modelMat;
            static thread_local LLPointer<LLDrawInfo> sReusableSynthInfo;
            if (sReusableSynthInfo.isNull() || sReusableSynthInfo->getNumRefs() > 1)
            {
                sReusableSynthInfo = new LLDrawInfo(
                    static_cast<U16>(vStart),
                    static_cast<U16>(vEnd),
                    iCount,
                    iOffset,
                    faceTex,
                    vb,
                    (!hasPbrMaterial && te) ? (te->getFullbright() != 0) : false,
                    (!hasPbrMaterial && te) ? te->getBumpmap() : 0u);
            }
            else
            {
                LLDrawInfo* si = sReusableSynthInfo.get();
                si->mVertexBuffer = vb;
                si->mTexture = faceTex;
                si->mTextureList.clear();
                si->mModelMatrix = nullptr;
                si->mTextureMatrix = nullptr;
                si->mNormalMap = nullptr;
                si->mSpecularMap = nullptr;
                si->mMaterial = nullptr;
                si->mGLTFMaterial = nullptr;
                si->mAvatar = nullptr;
                si->mSkinInfo = nullptr;
                si->mFiredodoOwnerID.setNull();
                si->mStart = static_cast<U16>(vStart);
                si->mEnd = static_cast<U16>(vEnd);
                si->mCount = iCount;
                si->mOffset = iOffset;
                si->mFullbright = (!hasPbrMaterial && te) ? (te->getFullbright() != 0) : false;
                si->mBump = (!hasPbrMaterial && te) ? te->getBumpmap() : 0u;
                si->mAlphaMaskCutoff = 0.5f;
            }
            LLDrawInfo* synthInfo = sReusableSynthInfo.get();
            synthInfo->mModelMatrix = faceModelMat;
            synthInfo->mTextureMatrix = face->mTextureMatrix;
            synthInfo->mShiny = (!hasPbrMaterial && te) ? te->getShiny() : 0u;
            if (synthInfo->mShiny != 0u)
            {
                synthInfo->mSpecColor.setVec(1.0f, 1.0f, 1.0f, 0.5f);
            }
            else
            {
                synthInfo->mSpecColor.setVec(0.0f, 0.0f, 0.0f, 0.0f);
            }
            synthInfo->mHasGlow = (te && te->getGlow() > 0.01f);
            synthInfo->mEnvIntensity = synthInfo->mHasGlow
                ? -std::clamp(static_cast<float>(te->getGlow()), 0.01f, 1.0f)
                : 0.0f;
            synthInfo->mBlendFuncSrc = LLRender::BF_SOURCE_ALPHA;
            synthInfo->mBlendFuncDst = LLRender::BF_ONE_MINUS_SOURCE_ALPHA;
            const bool isRiggedFace = isRiggedVol || face->mSkinInfo.notNull();
            if (isRiggedFace)
            {
                synthInfo->mAvatar = face->mAvatar ? face->mAvatar : effRigAv;
                if (face->mSkinInfo.notNull())
                {
                    synthInfo->mSkinInfo = face->mSkinInfo;
                }
                else if (vovol)
                {
                    synthInfo->mSkinInfo = vovol->getSkinInfo();
                }
                if (effRigAv)
                {
                    synthInfo->mFiredodoOwnerID = effRigAv->getID();
                }
            }
            else if (obj->isAttachment())
            {
                synthInfo->mFiredodoOwnerID = (effRigAv && !effRigAv->isDead()) ? effRigAv->getID() : obj->getID();
            }
            if (!hasPbrMaterial)
            {
                synthInfo->mNormalMap = face->getTexture(LLRender::NORMAL_MAP);
                synthInfo->mSpecularMap = face->getTexture(LLRender::SPECULAR_MAP);
            }
            if (isLegacyTreeOrGrass)
            {
                // Match the classic tree and grass deferred passes. The
                // render-map grass path also uses 0.5; a lower fallback
                // cutoff changes the same object's alpha/depth contour.
                synthInfo->mAlphaMaskCutoff = 0.5f;
            }
            if (te)
            {
                if (!hasPbrMaterial)
                {
                    synthInfo->mMaterial = te->getMaterialParams();
                    if (fallbackMode == 1u && teMat && teMat->getAlphaMaskCutoff() > 0u)
                    {
                        synthInfo->mAlphaMaskCutoff = std::clamp(
                            static_cast<float>(teMat->getAlphaMaskCutoff()) * (1.0f / 255.0f),
                            0.02f,
                            0.99f);
                    }
                }
                if (auto* gltfMat = dynamic_cast<LLFetchedGLTFMaterial*>(te->getGLTFRenderMaterial()))
                {
                    // Keep mGLTFMaterial attached even when failed so appendDrawInfoBatchImpl's FailedGltfFallbackScope
                    // detects isFailedFetchedGltf == true and skips stale VBO vertex colors baked from {1,1,1,1}.
                    synthInfo->mGLTFMaterial = gltfMat;
                    if (!isFailedGltfOnFace)
                    {
                        if (gltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
                        {
                            fallbackMode = 1u;
                            synthInfo->mAlphaMaskCutoff = std::clamp(gltfMat->mAlphaCutoff, 0.02f, 0.99f);
                        }
                        else if (gltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND)
                        {
                            fallbackMode = 2u;
                        }
                        else if (gltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE && teCol.mV[3] >= 0.99f)
                        {
                            fallbackMode = 0u;
                        }
                    }
                }
                else if (const LLGLTFMaterial* baseGltfMat = sanitizeLiveGltfMat(te->getGLTFRenderMaterial()))
                {
                    if (baseGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_MASK)
                    {
                        fallbackMode = 1u;
                        synthInfo->mAlphaMaskCutoff = std::clamp(baseGltfMat->mAlphaCutoff, 0.02f, 0.99f);
                    }
                    else if (baseGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND)
                    {
                        fallbackMode = 2u;
                    }
                    else if (baseGltfMat->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE && teCol.mV[3] >= 0.99f)
                    {
                        fallbackMode = 0u;
                    }
                }
            }
            lastAppendedStaticSliceKey = 0u;
            const bool savedFaceBakeActive = sBakeRedirect.active;
            const bool savedFaceSuppressMain = sBakeRedirect.suppressMainScene;
            if (savedFaceBakeActive)
            {
                if (alreadyEmittedInThisBake)
                {
                    sBakeRedirect.active = false;
                    sBakeRedirect.suppressMainScene = false;
                }
                else if (alreadyRenderedInMain3D)
                {
                    sBakeRedirect.suppressMainScene = true;
                }
            }
            const std::size_t drawsBeforeTreeCheck = mergedDraws.size();
            const U32 effectiveFallbackPoolType = (pcode == LL_PCODE_LEGACY_TREE)
                ? static_cast<U32>(LLDrawPool::POOL_TREE)
                : ((pcode == LL_PCODE_LEGACY_GRASS)
                    ? static_cast<U32>(LLDrawPool::POOL_GRASS)
                    : facePoolType);
            CachedRiggedObjFaceDesc* targetRiggedFd = nullptr;
            if (recordRiggedObjFaces && !cacheSliceOnly)
            {
                CachedRiggedObjFaceDesc fd{};
                fd.faceIndex = fi;
                fd.teIdx = teIdx;
                fd.vStart = vStart;
                fd.vEnd = vEnd;
                fd.iCount = iCount;
                fd.iOffset = iOffset;
                fd.fallbackMode = fallbackMode;
                fd.isRiggedFace = isRiggedFace;
                if (partialRiggedReplayRec != nullptr)
                {
                    for (CachedRiggedObjFaceDesc& existingFd : partialRiggedReplayRec->faces)
                    {
                        if (existingFd.faceIndex == fi)
                        {
                            existingFd = std::move(fd);
                            targetRiggedFd = &existingFd;
                            break;
                        }
                    }
                    if (!targetRiggedFd)
                    {
                        partialRiggedReplayRec->faces.push_back(std::move(fd));
                        targetRiggedFd = &partialRiggedReplayRec->faces.back();
                    }
                }
                else
                {
                    sRecordingRiggedFaces.push_back(std::move(fd));
                    targetRiggedFd = &sRecordingRiggedFaces.back();
                }
            }
            sPendingVolObjKey64 = (persistentGpuSceneWant && vovol && !vovol->isDead() && !isRiggedFace &&
                !hasAnyRiggedFaceOnDrawable && !vovol->isAnimatedObject() && !vovol->isAttachment())
                ? objKey64
                : 0u;
            // Round 30: club breakdown parts attRigBatchMs and attStaticBatchMs (null outside the
            // attachment window).
            double* attBatchMs = nullptr;
            if (attStageProfile)
            {
                attBatchMs = isRiggedFace ? &attStageProfile->attRigBatchMs : &attStageProfile->attStaticBatchMs;
                ++(isRiggedFace ? attStageProfile->attRigFaces : attStageProfile->attStaticFaces);
            }
            {
                Step2aCpuScope attBatchScope(attBatchMs);
                appendDrawInfoBatch(synthInfo, isRiggedFace, fallbackMode, faceTex, &teCol, effectiveFallbackPoolType, objLocalId, objDistSq, 0u, cacheSliceOnly);
            }
            if (persistentGpuSceneWant &&
                !sBakeRedirect.active &&
                !cacheSliceOnly &&
                vovol != nullptr &&
                !vovol->isDead() &&
                !drawable->isActive() &&
                !drawable->isState(LLDrawable::ANIMATED_CHILD) &&
                !isRiggedFace &&
                !hasAnyRiggedFaceOnDrawable &&
                !vovol->isAnimatedObject() &&
                !vovol->isFlexible() &&
                face->isState(LLFace::GLOBAL) &&
                !isLegacyTreeOrGrass &&
                !vovol->isAttachment() &&
                !showDebugAlpha &&
                !hasTexAnim &&
                face->mTextureMatrix == nullptr &&
                (!te || te->getTexGen() == LLTextureEntry::TEX_GEN_DEFAULT) &&
                objKey64 != 0u &&
                lastAppendedStaticSliceKey != 0u &&
                mergedDraws.size() == drawsBeforeTreeCheck + 1u &&
                stagedPersistentMeta.size() == mergedDraws.size())
            {
                auto& dOut = mergedDraws[drawsBeforeTreeCheck];
                auto& pMetaOut = stagedPersistentMeta[drawsBeforeTreeCheck];
                LLVolume* curVol = vovol->getVolume();
                LLVolumeMgr* volMgr = LLPrimitive::getVolumeManager();
                auto itBaseSlice = staticVboSliceCache.find(lastAppendedStaticSliceKey);
                std::array<U8, 4> uniformLodVertColor{255u, 255u, 255u, 255u};
                bool lodVertColorOk = false;
                if (itBaseSlice != staticVboSliceCache.end())
                {
                    if (!itBaseSlice->second.hasColor)
                    {
                        lodVertColorOk = true;
                    }
                    else if (itBaseSlice->second.hasUniformVertColor)
                    {
                        uniformLodVertColor = itBaseSlice->second.uniformVertColor;
                        lodVertColorOk = true;
                    }
                }
                const S32 actualVolLod = (curVol != nullptr)
                    ? std::clamp(LLVolumeLODGroup::getVolumeDetailFromScale(curVol->getDetail()), 0, 3)
                    : 0;
                const U32 faceIdx = static_cast<U32>(std::max<S32>(0, face->getTEOffset()));
                bool meshFaceMatchesCurVol = true;
                if (vovol->isMesh())
                {
                    meshFaceMatchesCurVol = false;
                    if (curVol != nullptr &&
                        curVol->isMeshAssetLoaded() &&
                        vovol->isMeshAtTargetLod() &&
                        !vovol->hasStaleMeshFaceGeometry() &&
                        objDrawableCleanForOwnership &&
                        faceIdx < static_cast<U32>(curVol->getNumVolumeFaces()))
                    {
                        const LLVolumeFace& curVf = curVol->peekVolumeFace(static_cast<S32>(faceIdx));
                        if (curVf.mNumVertices >= 3 && curVf.mNumIndices >= 3)
                        {
                            const U16 expectedFaceVerts = static_cast<U16>((curVf.mNumVertices + 0x3) & ~0x3);
                            const U32 expectedFaceIndices = static_cast<U32>(curVf.mNumIndices);
                            meshFaceMatchesCurVol =
                                (face->getGeomCount() == expectedFaceVerts &&
                                 face->getIndicesCount() == expectedFaceIndices);
                        }
                    }
                }
                if (dOut.pipelineKind > 1u ||
                    dOut.opaqueDoubleSidedOrMirrored ||
                    dOut.isDynamicShadowCaster ||
                    (vovol->isMesh() && (vovol->getLOD() < 3 || actualVolLod < 3 || !meshFaceMatchesCurVol)))
                {
                    if (vovol->isMesh() && !meshFaceMatchesCurVol)
                    {
                        sSliceKeyToMultiLodMap.erase(lastAppendedStaticSliceKey);
                        const std::uint64_t staleVolFaceWords[2] = {objKey64, static_cast<std::uint64_t>(faceIdx)};
                        const std::uint64_t staleVolFaceKey = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(
                            staleVolFaceWords, sizeof(staleVolFaceWords), 0x517CC1B727220A95ull);
                        sCachedVolFaceMultiLodMap.erase(staleVolFaceKey);
                        firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(objKey64);
                    }
                    markObjMultiLodIncomplete();
                }
                else if (dOut.useStaticArena &&
                    !dOut.isTerrain &&
                    !dOut.isWater &&
                    !dOut.isParticle &&
                    dOut.pipelineKind <= 1u &&
                    curVol != nullptr &&
                    volMgr != nullptr &&
                    (!vovol->isSculpted() || (vovol->isMesh() && curVol->isMeshAssetLoaded() && actualVolLod == 3 && meshFaceMatchesCurVol)) &&
                    itBaseSlice != staticVboSliceCache.end() &&
                    itBaseSlice->second.subBatches.empty() &&
                    itBaseSlice->second.cachedUvXformHash == 0u &&
                    lodVertColorOk)
                {
                    const LLVolumeParams& volParams = curVol->getParams();
                    const LLUUID& sculptId = volParams.getSculptID();
                    std::uint64_t sculptOrParamsSig = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(
                        sculptId.mData, sizeof(sculptId.mData), 0xCBF29CE484222325ull);
                    if (sculptId.isNull())
                    {
                        if (const LLVolumeLODGroup* grpPtr = volMgr->getGroup(volParams))
                        {
                            const auto grpBits = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(grpPtr));
                            sculptOrParamsSig ^= grpBits * 0x9E3779B97F4A7C15ull;
                        }
                    }

                    vovol->updateRelativeXform(false);
                    const LLMatrix4& relMat = vovol->getRelativeXform();
                    const LLMatrix3& normMat = vovol->getRelativeXformInvTrans();
                    const auto& refOrigin = itBaseSlice->second.refOrigin;
                    const float relTransMinusRef[3] = {
                        relMat.mMatrix[3][0] - refOrigin[0],
                        relMat.mMatrix[3][1] - refOrigin[1],
                        relMat.mMatrix[3][2] - refOrigin[2]};
                    std::uint64_t xformSig = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(
                        relMat.mMatrix[0], 12u * sizeof(float), 0x9E3779B97F4A7C15ull);
                    xformSig = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(relTransMinusRef, sizeof(relTransMinusRef), xformSig);
                    const bool applyLegacyTeUv = ((dOut.materialFlags & 32u) == 0u);
                    const float teUvParams[5] = {
                        (applyLegacyTeUv && te) ? te->getScaleS() : 1.0f,
                        (applyLegacyTeUv && te) ? te->getScaleT() : 1.0f,
                        (applyLegacyTeUv && te) ? te->getOffsetS() : 0.0f,
                        (applyLegacyTeUv && te) ? te->getOffsetT() : 0.0f,
                        (applyLegacyTeUv && te) ? te->getRotation() : 0.0f};
                    xformSig = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(teUvParams, sizeof(teUvParams), xformSig);
                    xformSig = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(uniformLodVertColor.data(), sizeof(uniformLodVertColor), xformSig);

                    if (!sFrameRefreshedDirtyVolKeys.contains(objKey64) &&
                        firedodo_d3d12_gpu_scene::consumePersistentVolumeLodDirty(objKey64))
                    {
                        sFrameRefreshedDirtyVolKeys.insert(objKey64);
                    }
                    const bool forceLodRefresh = sFrameRefreshedDirtyVolKeys.contains(objKey64);

                    const std::uint64_t volFaceWords[2] = {objKey64, static_cast<std::uint64_t>(faceIdx)};
                    const std::uint64_t volFaceKey = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(
                        volFaceWords, sizeof(volFaceWords), 0x517CC1B727220A95ull);
                    auto itVolLod = sCachedVolFaceMultiLodMap.find(volFaceKey);
                    const bool borrowedSliceOk =
                        (itVolLod != sCachedVolFaceMultiLodMap.end()) &&
                        (itVolLod->second.borrowedSliceLod < 0 ||
                         (itVolLod->second.borrowedSliceLod == actualVolLod &&
                          itVolLod->second.borrowedSliceKey == lastAppendedStaticSliceKey &&
                          itVolLod->second.borrowedDxrRangeRev == itBaseSlice->second.dxrRangeRevision &&
                          itVolLod->second.borrowedBaseVertex == dOut.baseVertex &&
                          itVolLod->second.borrowedFirstIndex == dOut.firstIndex &&
                          itVolLod->second.borrowedIndexCount == dOut.indexCount));
                    const bool cachedLodEntryCompleteOrCooledDown =
                        (itVolLod != sCachedVolFaceMultiLodMap.end()) &&
                        (((itVolLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) != 0u) ||
                         itVolLod->second.lod3PermanentlyUnavailable ||
                         frameNum < itVolLod->second.lastRetryFrame + 60u);
                    const bool volLodCacheHit =
                        !forceLodRefresh &&
                        cachedLodEntryCompleteOrCooledDown &&
                        itVolLod->second.arenaGen == sStaticArenaGeneration &&
                        itVolLod->second.sculptOrParamsSig == sculptOrParamsSig &&
                        itVolLod->second.transformScaleSig == xformSig &&
                        borrowedSliceOk;

                    firedodo_d3d12_gpu_scene::FiredodoGpuLodEntry lodEntry{};
                    std::array<std::uint32_t, 4> lodVertexCount{0u, 0u, 0u, 0u};
                    bool hasLod3Bounds = false;
                    std::array<float, 3> lod3RelMin{0.0f, 0.0f, 0.0f};
                    std::array<float, 3> lod3RelMax{0.0f, 0.0f, 0.0f};
                    if (volLodCacheHit)
                    {
                        lodEntry = itVolLod->second.lodEntry;
                        lodVertexCount = itVolLod->second.lodVertexCount;
                        hasLod3Bounds = itVolLod->second.hasLod3LocalBounds;
                        lod3RelMin = itVolLod->second.lod3LocalMin;
                        lod3RelMax = itVolLod->second.lod3LocalMax;
                    }
                    else
                    {
                        // Always use the ACTUAL built volume detail (never vovol->getLOD(), which can be 3
                        // while LLVOVolume::setVolume temporarily substitutes a lower available_lod 0/1 mesh!).
                        const S32 curBuiltLod = actualVolLod;
                        const float curLodDiag = 2.0f * std::sqrt(
                            dOut.worldHalfExtents[0] * dOut.worldHalfExtents[0] +
                            dOut.worldHalfExtents[1] * dOut.worldHalfExtents[1] +
                            dOut.worldHalfExtents[2] * dOut.worldHalfExtents[2]);
                        float lod3Diag = (curBuiltLod == 3) ? curLodDiag : 0.0f;
                        std::int32_t borrowedSliceLod = -1;
                        bool lod3LoadedAndEmpty = false;
                        static thread_local std::vector<D3D12NativeSceneVertex> sLodTmpVerts;
                        static thread_local std::vector<U32> sLodTmpIndices;
                        for (S32 lodSigned = 3; lodSigned >= 0; --lodSigned)
                        {
                            const U32 lod = static_cast<U32>(lodSigned);
                            const std::uint64_t spanWords[4] = {
                                sculptOrParamsSig,
                                xformSig,
                                static_cast<std::uint64_t>(faceIdx),
                                static_cast<std::uint64_t>(lod)};
                            const std::uint64_t spanKey = firedodo_d3d12_gpu_scene::hashWordsFnv1a64(
                                spanWords, sizeof(spanWords), 0x9E3779B97F4A7C15ull);

                            auto itSpan = sCachedLodSpanMap.find(spanKey);
                            if (itSpan != sCachedLodSpanMap.end() && itSpan->second.arenaGen == sStaticArenaGeneration)
                            {
                                lodEntry.lodFirstIndex[lod] = itSpan->second.firstIndex;
                                lodEntry.lodIndexCount[lod] = itSpan->second.indexCount;
                                lodEntry.lodBaseVertex[lod] = itSpan->second.baseVertex;
                                lodVertexCount[lod] = itSpan->second.vertexCount;
                                lodEntry.availLodMask |= (1u << lod);
                                if (lod == 3u && itSpan->second.hasLocalBounds)
                                {
                                    hasLod3Bounds = true;
                                    lod3RelMin = itSpan->second.localMin;
                                    lod3RelMax = itSpan->second.localMax;
                                    const float d3x = std::max(0.0f, lod3RelMax[0] - lod3RelMin[0]);
                                    const float d3y = std::max(0.0f, lod3RelMax[1] - lod3RelMin[1]);
                                    const float d3z = std::max(0.0f, lod3RelMax[2] - lod3RelMin[2]);
                                    lod3Diag = std::sqrt(d3x * d3x + d3y * d3y + d3z * d3z);
                                }
                                continue;
                            }

                            if (static_cast<S32>(lod) == curBuiltLod)
                            {
                                if (lod == 3u)
                                {
                                    hasLod3Bounds = true;
                                    lod3RelMin = {
                                        itBaseSlice->second.localMinE[0] - refOrigin[0],
                                        itBaseSlice->second.localMinE[1] - refOrigin[1],
                                        itBaseSlice->second.localMinE[2] - refOrigin[2]};
                                    lod3RelMax = {
                                        itBaseSlice->second.localMaxE[0] - refOrigin[0],
                                        itBaseSlice->second.localMaxE[1] - refOrigin[1],
                                        itBaseSlice->second.localMaxE[2] - refOrigin[2]};
                                    lod3Diag = curLodDiag;
                                }
                                const bool borrowedIsDegenerate =
                                    vovol->isMesh() && lod < 3u &&
                                    lod3Diag > 0.05f && curLodDiag < lod3Diag * 0.05f;
                                if (!borrowedIsDegenerate)
                                {
                                    lodEntry.lodFirstIndex[lod] = dOut.firstIndex;
                                    lodEntry.lodIndexCount[lod] = dOut.indexCount;
                                    lodEntry.lodBaseVertex[lod] = dOut.baseVertex;
                                    lodVertexCount[lod] = dOut.dxrSliceVertexCount;
                                    lodEntry.availLodMask |= (1u << lod);
                                    borrowedSliceLod = static_cast<std::int32_t>(lod);
                                }
                                continue;
                            }

                            LLVolume* lodVol = volMgr->refVolume(volParams, static_cast<S32>(lod));
                            if (!lodVol)
                            {
                                continue;
                            }
                            const bool lodAssetOk = !vovol->isMesh() || lodVol->isMeshAssetLoaded();
                            if (lodAssetOk && faceIdx < static_cast<U32>(lodVol->getNumVolumeFaces()))
                            {
                                const LLVolumeFace& vf = lodVol->getVolumeFace(static_cast<S32>(faceIdx));
                                const U32 nVerts = (vf.mNumVertices > 0 && vf.mNumVertices <= 65535)
                                    ? static_cast<U32>(vf.mNumVertices) : 0u;
                                const U32 nRawIndices = (vf.mNumIndices >= 3)
                                    ? static_cast<U32>((vf.mNumIndices / 3) * 3) : 0u;
                                if (nVerts >= 3u && nRawIndices >= 3u && vf.mPositions != nullptr && vf.mIndices != nullptr)
                                {
                                    sLodTmpVerts.resize(nVerts);
                                    const float cosRot = (std::fabs(teUvParams[4]) > 1e-6f) ? std::cos(teUvParams[4]) : 1.0f;
                                    const float sinRot = (std::fabs(teUvParams[4]) > 1e-6f) ? std::sin(teUvParams[4]) : 0.0f;
                                    const bool hasRot = (std::fabs(teUvParams[4]) > 1e-6f);
                                    float lodMin[3] = { 1e30f, 1e30f, 1e30f };
                                    float lodMax[3] = { -1e30f, -1e30f, -1e30f };
                                    for (U32 vi = 0u; vi < nVerts; ++vi)
                                    {
                                        D3D12NativeSceneVertex& v = sLodTmpVerts[vi];
                                        const F32* p4 = vf.mPositions[vi].getF32ptr();
                                        const float wx = p4[0] * relMat.mMatrix[0][0] + p4[1] * relMat.mMatrix[1][0] + p4[2] * relMat.mMatrix[2][0] + relMat.mMatrix[3][0];
                                        const float wy = p4[0] * relMat.mMatrix[0][1] + p4[1] * relMat.mMatrix[1][1] + p4[2] * relMat.mMatrix[2][1] + relMat.mMatrix[3][1];
                                        const float wz = p4[0] * relMat.mMatrix[0][2] + p4[1] * relMat.mMatrix[1][2] + p4[2] * relMat.mMatrix[2][2] + relMat.mMatrix[3][2];
                                        v.position[0] = wx - refOrigin[0];
                                        v.position[1] = wy - refOrigin[1];
                                        v.position[2] = wz - refOrigin[2];
                                        lodMin[0] = std::min(lodMin[0], v.position[0]);
                                        lodMin[1] = std::min(lodMin[1], v.position[1]);
                                        lodMin[2] = std::min(lodMin[2], v.position[2]);
                                        lodMax[0] = std::max(lodMax[0], v.position[0]);
                                        lodMax[1] = std::max(lodMax[1], v.position[1]);
                                        lodMax[2] = std::max(lodMax[2], v.position[2]);

                                        LLVector3 nVec(0.0f, 0.0f, 1.0f);
                                        if (vf.mNormals != nullptr)
                                        {
                                            const F32* n4 = vf.mNormals[vi].getF32ptr();
                                            nVec = LLVector3(n4[0], n4[1], n4[2]) * normMat;
                                            const float nLen = nVec.magVec();
                                            if (nLen > 1e-6f && std::isfinite(nLen))
                                            {
                                                nVec *= (1.0f / nLen);
                                            }
                                            else
                                            {
                                                nVec.set(0.0f, 0.0f, 1.0f);
                                            }
                                        }
                                        v.normal[0] = nVec.mV[0];
                                        v.normal[1] = nVec.mV[1];
                                        v.normal[2] = nVec.mV[2];

                                        const float uvx = vf.mTexCoords ? vf.mTexCoords[vi].mV[0] : 0.0f;
                                        const float uvy = vf.mTexCoords ? vf.mTexCoords[vi].mV[1] : 0.0f;
                                        if ((dOut.materialFlags & 32u) == 0u)
                                        {
                                            float s = uvx - 0.5f;
                                            float t = uvy - 0.5f;
                                            if (hasRot)
                                            {
                                                const float tmpS = s;
                                                s = s * cosRot + t * sinRot;
                                                t = -tmpS * sinRot + t * cosRot;
                                            }
                                            v.uv[0] = s * teUvParams[0] + teUvParams[2] + 0.5f;
                                            v.uv[1] = t * teUvParams[1] + teUvParams[3] + 0.5f;
                                        }
                                        else
                                        {
                                            v.uv[0] = uvx;
                                            v.uv[1] = uvy;
                                        }
                                        v.color[0] = uniformLodVertColor[0];
                                        v.color[1] = uniformLodVertColor[1];
                                        v.color[2] = uniformLodVertColor[2];
                                        v.color[3] = uniformLodVertColor[3];
                                    }

                                    sLodTmpIndices.clear();
                                    sLodTmpIndices.reserve(nRawIndices);
                                    double lodAreaSum = 0.0;
                                    for (U32 ii = 0u; ii + 2u < nRawIndices; ii += 3u)
                                    {
                                        const U16 i0 = vf.mIndices[ii + 0u];
                                        const U16 i1 = vf.mIndices[ii + 1u];
                                        const U16 i2 = vf.mIndices[ii + 2u];
                                        if (i0 < nVerts && i1 < nVerts && i2 < nVerts)
                                        {
                                            const float* p0 = sLodTmpVerts[i0].position;
                                            const float* p1 = sLodTmpVerts[i1].position;
                                            const float* p2 = sLodTmpVerts[i2].position;
                                            const float e1x = p1[0] - p0[0];
                                            const float e1y = p1[1] - p0[1];
                                            const float e1z = p1[2] - p0[2];
                                            const float e2x = p2[0] - p0[0];
                                            const float e2y = p2[1] - p0[1];
                                            const float e2z = p2[2] - p0[2];
                                            const float cx = e1y * e2z - e1z * e2y;
                                            const float cy = e1z * e2x - e1x * e2z;
                                            const float cz = e1x * e2y - e1y * e2x;
                                            lodAreaSum += 0.5 * std::sqrt(static_cast<double>(cx * cx + cy * cy + cz * cz));
                                            sLodTmpIndices.push_back(i0);
                                            sLodTmpIndices.push_back(i1);
                                            sLodTmpIndices.push_back(i2);
                                        }
                                    }
                                    const float ldx = std::max(0.0f, lodMax[0] - lodMin[0]);
                                    const float ldy = std::max(0.0f, lodMax[1] - lodMin[1]);
                                    const float ldz = std::max(0.0f, lodMax[2] - lodMin[2]);
                                    const float lodDiag = std::sqrt(ldx * ldx + ldy * ldy + ldz * ldz);
                                    const float refDiag = (lod3Diag > 0.0f) ? lod3Diag : curLodDiag;
                                    const U32 emitIndices = static_cast<U32>(sLodTmpIndices.size());
                                    const U32 lod3IdxCount = lodEntry.lodIndexCount[3];
                                    const bool stubImpostorLowLod =
                                        vovol->isMesh() && lod < 3u &&
                                        ((lod3IdxCount >= 180u && emitIndices <= 12u) ||
                                         (lod3IdxCount >= 600u && emitIndices <= 24u));
                                    const bool degenerateMeshLowLod =
                                        vovol->isMesh() && lod < 3u &&
                                        (lodAreaSum <= 1e-6 || (refDiag > 0.05f && lodDiag < refDiag * 0.05f) || stubImpostorLowLod);
                                    if (!degenerateMeshLowLod && emitIndices >= 3u)
                                    {
                                        S32 allocBaseV = 0;
                                        U32 allocFirstI = 0u;
                                        if (allocStaticArenaRawSpan(
                                                sLodTmpVerts.data(), nVerts,
                                                sLodTmpIndices.data(), emitIndices,
                                                allocBaseV, allocFirstI))
                                        {
                                            lodEntry.lodFirstIndex[lod] = allocFirstI;
                                            lodEntry.lodIndexCount[lod] = emitIndices;
                                            lodEntry.lodBaseVertex[lod] = allocBaseV;
                                            lodVertexCount[lod] = nVerts;
                                            lodEntry.availLodMask |= (1u << lod);
                                            sCachedLodSpanMap[spanKey] = CachedLodSpanRecord{
                                                sStaticArenaGeneration,
                                                allocFirstI,
                                                emitIndices,
                                                allocBaseV,
                                                nVerts,
                                                true,
                                                {lodMin[0], lodMin[1], lodMin[2]},
                                                {lodMax[0], lodMax[1], lodMax[2]}};
                                            if (lod == 3u)
                                            {
                                                hasLod3Bounds = true;
                                                lod3RelMin = {lodMin[0], lodMin[1], lodMin[2]};
                                                lod3RelMax = {lodMax[0], lodMax[1], lodMax[2]};
                                                lod3Diag = lodDiag;
                                            }
                                        }
                                    }
                                    else if (lod == 3u)
                                    {
                                        lod3LoadedAndEmpty = true;
                                    }
                                }
                                else if (lod == 3u)
                                {
                                    lod3LoadedAndEmpty = true;
                                }
                            }
                            else if (lod == 3u && lodAssetOk)
                            {
                                lod3LoadedAndEmpty = true;
                            }
                            volMgr->unrefVolume(lodVol);
                        }

                        const LLVector3 volScale = vovol->getScale();
                        float lodRad = curVol->mLODScaleBias.scaledVec(volScale).length();
                        if (!std::isfinite(lodRad) || lodRad <= 0.01f)
                        {
                            lodRad = std::max(0.01f, volScale.length());
                        }
                        lodEntry.lodRadius = lodRad;
                        lodEntry.sceneFlags = (lodEntry.availLodMask != 0u)
                            ? firedodo_d3d12_gpu_scene::kSceneLodFlagMultiLodActive
                            : 0u;

                        const bool lod3PermUnavail =
                            ((lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u) &&
                            lod3LoadedAndEmpty;
                        sCachedVolFaceMultiLodMap[volFaceKey] = CachedVolumeFaceMultiLodRecord{
                            sStaticArenaGeneration,
                            sculptOrParamsSig,
                            xformSig,
                            borrowedSliceLod,
                            lastAppendedStaticSliceKey,
                            itBaseSlice->second.dxrRangeRevision,
                            dOut.baseVertex,
                            dOut.firstIndex,
                            dOut.indexCount,
                            lodEntry,
                            lodVertexCount,
                            frameNum,
                            lod3PermUnavail,
                            hasLod3Bounds,
                            lod3RelMin,
                            lod3RelMax};
                    }

                    if (vovol->getLOD() < 3 && hasLod3Bounds)
                    {
                        const std::array<float, 3> lod3LocalMinW = {
                            lod3RelMin[0] + refOrigin[0],
                            lod3RelMin[1] + refOrigin[1],
                            lod3RelMin[2] + refOrigin[2]};
                        const std::array<float, 3> lod3LocalMaxW = {
                            lod3RelMax[0] + refOrigin[0],
                            lod3RelMax[1] + refOrigin[1],
                            lod3RelMax[2] + refOrigin[2]};
                        for (int ax = 0; ax < 3; ++ax)
                        {
                            itBaseSlice->second.localMinE[ax] = std::min(itBaseSlice->second.localMinE[ax], lod3LocalMinW[ax]);
                            itBaseSlice->second.localMaxE[ax] = std::max(itBaseSlice->second.localMaxE[ax], lod3LocalMaxW[ax]);
                        }
                        itBaseSlice->second.localCenterOffset = {
                            0.5f * (itBaseSlice->second.localMinE[0] + itBaseSlice->second.localMaxE[0]) - refOrigin[0],
                            0.5f * (itBaseSlice->second.localMinE[1] + itBaseSlice->second.localMaxE[1]) - refOrigin[1],
                            0.5f * (itBaseSlice->second.localMinE[2] + itBaseSlice->second.localMaxE[2]) - refOrigin[2]};
                        itBaseSlice->second.hasCachedWorldBox = false;
                        const RenderedPbrWorldBox uBox = computeWorldBoxFromLocalExtents(
                            itBaseSlice->second.localMinE,
                            itBaseSlice->second.localMaxE,
                            faceModelMat ? &faceModelMat->mMatrix[0][0] : nullptr);
                        dOut.hasLocalCenter = true;
                        dOut.localCenter = itBaseSlice->second.localCenterOffset;
                        dOut.worldHalfExtents = {
                            0.5f * std::fabs(uBox.maxW[0] - uBox.minW[0]),
                            0.5f * std::fabs(uBox.maxW[1] - uBox.minW[1]),
                            0.5f * std::fabs(uBox.maxW[2] - uBox.minW[2])};
                        sanitizeAndPadSceneDrawCullBounds(dOut, false);
                    }

                    const bool hasRequiredLod3 =
                        ((lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) != 0u) &&
                        (!vovol->isMesh() || (curVol->isMeshAssetLoaded() && actualVolLod == 3));
                    if (!hasRequiredLod3)
                    {
                        markObjMultiLodIncomplete();
                    }
                    if (lodEntry.availLodMask != 0u)
                    {
                        sSliceKeyToMultiLodMap[lastAppendedStaticSliceKey] = CachedSliceMultiLodRecord{
                            sStaticArenaGeneration,
                            dOut.baseVertex,
                            dOut.firstIndex,
                            dOut.indexCount,
                            lodEntry,
                            lodVertexCount};
                        pMetaOut.lodEntry = lodEntry;
                        pMetaOut.volumeObjKey64 = objKey64;
                        // Keep the draw's active static span synchronized with camera-distance LOD so
                        // non-persistent crowd fallback, planar mirrors, projector shadows, and DXR BLASes
                        // match the main GPU scene's smooth LOD instead of staying stuck at coarse LOD 0.
                        if ((lodEntry.sceneFlags & firedodo_d3d12_gpu_scene::kSceneLodFlagMultiLodActive) != 0u)
                        {
                            const auto& wm = dOut.worldMatrixCamRel;
                            float cCamRel[3] = {wm[3], wm[7], wm[11]};
                            if (dOut.hasLocalCenter)
                            {
                                cCamRel[0] += wm[0] * dOut.localCenter[0] + wm[1] * dOut.localCenter[1] + wm[2] * dOut.localCenter[2];
                                cCamRel[1] += wm[4] * dOut.localCenter[0] + wm[5] * dOut.localCenter[1] + wm[6] * dOut.localCenter[2];
                                cCamRel[2] += wm[8] * dOut.localCenter[0] + wm[9] * dOut.localCenter[1] + wm[10] * dOut.localCenter[2];
                            }
                            const U32 selLod = firedodo_d3d12_gpu_scene::selectGpuLodIndexCamRel(
                                lodEntry, cCamRel, dOut.worldHalfExtents.data(), LLVOVolume::sLODFactor);
                            if (selLod < 4u &&
                                (lodEntry.availLodMask & (1u << selLod)) != 0u &&
                                lodEntry.lodIndexCount[selLod] >= 3u)
                            {
                                const bool lodSwitched =
                                    (dOut.firstIndex != lodEntry.lodFirstIndex[selLod]) ||
                                    (dOut.indexCount != lodEntry.lodIndexCount[selLod]) ||
                                    (dOut.baseVertex != lodEntry.lodBaseVertex[selLod]);
                                dOut.firstIndex = lodEntry.lodFirstIndex[selLod];
                                dOut.indexCount = lodEntry.lodIndexCount[selLod];
                                dOut.baseVertex = lodEntry.lodBaseVertex[selLod];
                                if (lodVertexCount[selLod] >= 3u)
                                {
                                    dOut.dxrSliceVertexCount = lodVertexCount[selLod];
                                }
                                if (lodSwitched)
                                {
                                    dOut.shadowIndexCount = 0u;
                                    dOut.shadowFirstIndex = 0u;
                                }
                            }
                        }
                        if (hasRequiredLod3 && objMultiLodComplete)
                        {
                            ++objMultiLodCoveredFaceCount;
                            objMultiLodCombinedMask |= lodEntry.availLodMask;
                            if (faceIdx < 64u)
                            {
                                objMultiLodCoveredTeMask |= (1ull << faceIdx);
                            }
                        }
                    }
                }
                else if (objMultiLodComplete)
                {
                    markObjMultiLodIncomplete();
                }
            }
            else if (objMultiLodComplete && !cacheSliceOnly)
            {
                markObjMultiLodIncomplete();
            }
            if (targetRiggedFd != nullptr)
            {
                populateFastRiggedFaceTemplate(
                    *targetRiggedFd,
                    drawsBeforeTreeCheck,
                    sanitizeLiveFetchedGltfMat(synthInfo->mGLTFMaterial.get()),
                    faceTex,
                    synthInfo->mNormalMap.get(),
                    synthInfo->mSpecularMap.get(),
                    synthInfo->mSkinInfo.get(),
                    vb,
                    vStart,
                    vEnd,
                    isFaceIntentionallyHidden(obj, face, fi));
            }
            if (pcode == LL_PCODE_LEGACY_TREE && !sBakeRedirect.active && mergedDraws.size() > drawsBeforeTreeCheck)
            {
                emittedClassicTreeDrawForObj = true;
            }
            sBakeRedirect.active = savedFaceBakeActive;
            sBakeRedirect.suppressMainScene = savedFaceSuppressMain;
            // Reset all strong LLPointer / raw matrix fields immediately so dead avatars/volumes/VBOs/textures
            // are never retained by thread_local sReusableSynthInfo across frames or teleports.
            synthInfo->mVertexBuffer = nullptr;
            synthInfo->mTexture = nullptr;
            synthInfo->mSpecularMap = nullptr;
            synthInfo->mNormalMap = nullptr;
            synthInfo->mTextureList.clear();
            synthInfo->mMaterial = nullptr;
            synthInfo->mGLTFMaterial = nullptr;
            synthInfo->mAvatar = nullptr;
            synthInfo->mSkinInfo = nullptr;
            synthInfo->mModelMatrix = nullptr;
            synthInfo->mTextureMatrix = nullptr;
            synthInfo->mNormalMapMatrix = nullptr;
            synthInfo->mSpecularMapMatrix = nullptr;
            synthInfo->mMaterialID.setNull();
            synthInfo->mFiredodoOwnerID.setNull();
            synthInfo->mFiredodoFaceMask = 0u;
            synthInfo->mEnvIntensity = 0.0f;
            const std::uint64_t faceSliceKey = lastAppendedStaticSliceKey;
            if (cacheSliceOnly)
            {
                if (needRefreshMeshSliceKeys && faceSliceKey != 0u && staticVboSliceCache.find(faceSliceKey) != staticVboSliceCache.end())
                {
                    sCurrentMeshSliceKeys.push_back(faceSliceKey);
                }
                continue;
            }
            // A range can be marked handled in the main view even when its
            // attachment's bake draw was deferred. Check the bake's own emissions.
            if (sBakeRedirect.active ? !isBakeVbRangeEmitted(vb, vStart, vEnd) : !isVbRangeRendered(vb, vStart, vEnd))
            {
                allRenderableFacesRendered = false;
            }
            else
            {
                anyFacePresentThisFrame = true;
                if (needRefreshMeshSliceKeys && isMeshLodLoaded && faceSliceKey != 0u && staticVboSliceCache.find(faceSliceKey) != staticVboSliceCache.end())
                {
                    sCurrentMeshSliceKeys.push_back(faceSliceKey);
                }
                else if (needRefreshMeshSliceKeys && isMeshLodLoaded)
                {
                    allFacesRecordedInMeshSliceKeys = false;
                }
            }
        }
        if (objCandidateForMultiLodOwnership)
        {
            if (objMultiLodComplete &&
                objMultiLodCoveredFaceCount > 0u &&
                !sFrameIncompleteMultiLodVols.contains(objKey64) &&
                vovol->isMesh())
            {
                LLVolume* curVolChk = vovol->getVolume();
                LLVolumeMgr* volMgrChk = LLPrimitive::getVolumeManager();
                LLVolume* lod3VolChk = (curVolChk && volMgrChk)
                    ? volMgrChk->refVolume(curVolChk->getParams(), 3)
                    : nullptr;
                if (!lod3VolChk || !lod3VolChk->isMeshAssetLoaded())
                {
                    markObjMultiLodIncomplete();
                }
                else
                {
                    const S32 lod3NumFaces = lod3VolChk->getNumVolumeFaces();
                    if (lod3NumFaces <= 0 || lod3NumFaces > 64)
                    {
                        markObjMultiLodIncomplete();
                    }
                    else
                    {
                        for (S32 l3fi = 0; l3fi < lod3NumFaces; ++l3fi)
                        {
                            const std::uint64_t fBit = (1ull << static_cast<U32>(l3fi));
                            if ((objMultiLodCoveredTeMask & fBit) != 0u ||
                                (objIntentionallyHiddenTeMask & fBit) != 0u)
                            {
                                continue;
                            }
                            const LLVolumeFace& l3vf = lod3VolChk->peekVolumeFace(l3fi);
                            if (l3vf.mNumVertices < 3 || l3vf.mNumIndices < 3 ||
                                (!l3vf.isPacked() && (l3vf.mPositions == nullptr || l3vf.mIndices == nullptr)))
                            {
                                continue;
                            }
                            const LLTextureEntry* l3Te = obj->getTE(static_cast<U8>(l3fi));
                            const LLGLTFMaterial* l3Gltf = l3Te
                                ? sanitizeLiveGltfMat(
                                      l3Te->getGLTFRenderMaterial()
                                          ? l3Te->getGLTFRenderMaterial()
                                          : l3Te->getGLTFMaterial())
                                : nullptr;
                            bool l3IntentionallyHidden = false;
                            if (l3Gltf != nullptr)
                            {
                                l3IntentionallyHidden =
                                    (l3Gltf->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_BLEND &&
                                     l3Gltf->mBaseColor.mV[3] < 0.004f);
                            }
                            else if (l3Te != nullptr)
                            {
                                l3IntentionallyHidden = (l3Te->getColor().mV[3] < 0.004f);
                            }
                            if (!l3IntentionallyHidden)
                            {
                                markObjMultiLodIncomplete();
                                break;
                            }
                        }
                    }
                }
                if (lod3VolChk && volMgrChk)
                {
                    volMgrChk->unrefVolume(lod3VolChk);
                }
            }

            if (objMultiLodComplete &&
                objMultiLodCoveredFaceCount > 0u &&
                ((objMultiLodCombinedMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) != 0u) &&
                !sFrameIncompleteMultiLodVols.contains(objKey64))
            {
                firedodo_d3d12_gpu_scene::notePersistentVolumeMultiLodResident(
                    objKey64, objMultiLodCombinedMask);
            }
            else
            {
                firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(objKey64);
            }
        }
        if (emittedClassicTreeDrawForObj)
        {
            ++sFrameClassicLindenTreesCount;
        }
        for (const DeferredPartialRiggedVbMark& m : sPartialRiggedDeferredVbMarks)
        {
            markVbRangeRendered(m.vb, m.vStart, m.vEnd);
        }
        sPartialRiggedDeferredVbMarks.clear();
        auto computeRiggedDupVbAndRegisterVboSerials = [&](
            const std::vector<CachedRiggedObjFaceDesc>& facesVec,
            const std::vector<CachedRiggedLiveFaceStamp>& stampsVec) -> bool {
            bool hasDupVb = false;
            for (std::size_t i = 0u; i < facesVec.size() && !hasDupVb; ++i)
            {
                const std::size_t idxI = static_cast<std::size_t>(facesVec[i].faceIndex);
                const LLVertexBuffer* vbI = (idxI < stampsVec.size()) ? stampsVec[idxI].vb : nullptr;
                for (std::size_t j = i + 1u; j < facesVec.size(); ++j)
                {
                    const std::size_t idxJ = static_cast<std::size_t>(facesVec[j].faceIndex);
                    const LLVertexBuffer* vbJ = (idxJ < stampsVec.size()) ? stampsVec[idxJ].vb : nullptr;
                    if (vbI != nullptr && vbI == vbJ &&
                        facesVec[i].vStart <= facesVec[j].vEnd &&
                        facesVec[j].vStart <= facesVec[i].vEnd)
                    {
                        hasDupVb = true;
                        break;
                    }
                }
            }
            for (const CachedRiggedLiveFaceStamp& fs : stampsVec)
            {
                if (fs.expectedVbSerial != 0u)
                {
                    auto& vec = sVboSerialToRiggedObjKeys[fs.expectedVbSerial];
                    if (std::find(vec.begin(), vec.end(), objKey64) == vec.end())
                    {
                        vec.push_back(objKey64);
                    }
                }
            }
            return hasDupVb;
        };
        if (partialRiggedReplayRec != nullptr)
        {
            bool anyFaceFastTemplateReady = false;
            bool allFacesFastTemplateReady = !partialRiggedReplayRec->faces.empty();
            for (const CachedRiggedObjFaceDesc& rfd : partialRiggedReplayRec->faces)
            {
                if (rfd.hasFastGpuTemplate)
                {
                    anyFaceFastTemplateReady = true;
                }
                else
                {
                    allFacesFastTemplateReady = false;
                }
            }
            if (recordRiggedObjFaces &&
                anyFaceFastTemplateReady &&
                partialRiggedReplayRec->liveFaceStamps.size() == static_cast<std::size_t>(numFaces))
            {
                const U8 finalNumTes = obj->getNumTEs();
                bool finalCacheable = true;
                for (S32 fi = 0; fi < numFaces; ++fi)
                {
                    const bool wasHandledByFastReplay =
                        (static_cast<std::size_t>(fi) < sPartialRiggedHandledFaceFlags.size() &&
                         sPartialRiggedHandledFaceFlags[static_cast<std::size_t>(fi)] != 0u);
                    if (wasHandledByFastReplay)
                    {
                        continue;
                    }
                    CachedRiggedLiveFaceStamp fs = captureLiveRiggedFaceStamp(
                        obj, vovol, drawable->getFace(fi), fi, finalNumTes, true, finalCacheable);
                    if (!finalCacheable)
                    {
                        break;
                    }
                    partialRiggedReplayRec->liveFaceStamps[static_cast<std::size_t>(fi)] = fs;
                }
                if (finalCacheable)
                {
                    for (S32 fi = 0; fi < numFaces; ++fi)
                    {
                        CachedRiggedLiveFaceStamp& fs = partialRiggedReplayRec->liveFaceStamps[static_cast<std::size_t>(fi)];
                        fs.sameGmStampAsPrev = false;
                        if (fi > 0 && fs.rawGltfRenderMat != nullptr)
                        {
                            const CachedRiggedLiveFaceStamp& prevFs =
                                partialRiggedReplayRec->liveFaceStamps[static_cast<std::size_t>(fi - 1)];
                            fs.sameGmStampAsPrev =
                                (fs.rawGltfRenderMat == prevFs.rawGltfRenderMat &&
                                 fs.gmBaseColor == prevFs.gmBaseColor &&
                                 fs.gmAlphaCutoff == prevFs.gmAlphaCutoff &&
                                 fs.gmAlphaMode == prevFs.gmAlphaMode &&
                                 fs.gmTexIdLo == prevFs.gmTexIdLo);
                        }
                    }
                    const bool hasDupVb = computeRiggedDupVbAndRegisterVboSerials(
                        partialRiggedReplayRec->faces, partialRiggedReplayRec->liveFaceStamps);
                    partialRiggedReplayRec->lastUsedFrame = frameNum;
                    partialRiggedReplayRec->lastTexCheckCommitSerial =
                        nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
                    partialRiggedReplayRec->cachedNumTes = finalNumTes;
                    partialRiggedReplayRec->hasDuplicateVbRanges = hasDupVb;
                    partialRiggedReplayRec->allFacesFastTemplateReady = allFacesFastTemplateReady;
                    partialRiggedReplayRec->verifiedGltfEpoch = liveGltfMatMutationEpoch();
                }
                else
                {
                    sCachedRiggedObjectFaces.erase(objKey64);
                }
            }
            else
            {
                sCachedRiggedObjectFaces.erase(objKey64);
            }
        }
        else if (recordRiggedObjFaces)
        {
            bool storedRiggedRecord = false;
            if (anyRenderableFace &&
                anyFacePresentThisFrame &&
                !sRecordingRiggedFaces.empty())
            {
                bool anyFaceFastTemplateReady = false;
                bool allFacesFastTemplateReady = true;
                for (const CachedRiggedObjFaceDesc& rfd : sRecordingRiggedFaces)
                {
                    if (rfd.hasFastGpuTemplate)
                    {
                        anyFaceFastTemplateReady = true;
                    }
                    else
                    {
                        allFacesFastTemplateReady = false;
                    }
                }
                if (anyFaceFastTemplateReady)
                {
                    // Refresh liveFaceStamps AFTER updateTEMaterialTextures() in the face loop above so any newly
                    // populated GLTF render material pointers match on the very next frame!
                    const U8 finalNumTes = obj->getNumTEs();
                    bool finalCacheable = true;
                    sRecordingLiveFaceStamps.clear();
                    sRecordingLiveFaceStamps.reserve(static_cast<std::size_t>(numFaces));
                    for (S32 fi = 0; fi < numFaces; ++fi)
                    {
                        CachedRiggedLiveFaceStamp fs = captureLiveRiggedFaceStamp(
                            obj, vovol, drawable->getFace(fi), fi, finalNumTes, true, finalCacheable);
                        if (!finalCacheable)
                        {
                            break;
                        }
                        if (!sRecordingLiveFaceStamps.empty() && fs.rawGltfRenderMat != nullptr)
                        {
                            const CachedRiggedLiveFaceStamp& prevFs = sRecordingLiveFaceStamps.back();
                            fs.sameGmStampAsPrev =
                                (fs.rawGltfRenderMat == prevFs.rawGltfRenderMat &&
                                 fs.gmBaseColor == prevFs.gmBaseColor &&
                                 fs.gmAlphaCutoff == prevFs.gmAlphaCutoff &&
                                 fs.gmAlphaMode == prevFs.gmAlphaMode &&
                                 fs.gmTexIdLo == prevFs.gmTexIdLo);
                        }
                        sRecordingLiveFaceStamps.push_back(fs);
                    }
                    if (finalCacheable && sRecordingLiveFaceStamps.size() == static_cast<std::size_t>(numFaces))
                    {
                        const bool hasDupVb = computeRiggedDupVbAndRegisterVboSerials(
                            sRecordingRiggedFaces, sRecordingLiveFaceStamps);
                        sCachedRiggedObjectFaces[objKey64] = CachedRiggedObjReplayRecord{
                            obj->getID(),
                            obj,
                            drawable,
                            effRigAv,
                            frameNum,
                            nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                            numFaces,
                            finalNumTes,
                            hasDupVb,
                            allFacesFastTemplateReady,
                            liveGltfMatMutationEpoch(),
                            sRecordingLiveFaceStamps,
                            sRecordingRiggedFaces};
                        storedRiggedRecord = true;
                    }
                }
            }
            if (!storedRiggedRecord && !sCachedRiggedObjectFaces.empty())
            {
                sCachedRiggedObjectFaces.erase(objKey64);
            }
        }
        if (isNearbyStaticMesh)
        {
            auto queueRetiredReplacedObjSlices = [&](const std::vector<std::uint64_t>* keepKeys) {
                auto itPrev = lastObjectSliceKeys.find(objKey64);
                if (itPrev == lastObjectSliceKeys.end() || itPrev->second.sliceKeys.empty())
                {
                    return;
                }
                std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                for (std::uint64_t oldKey : itPrev->second.sliceKeys)
                {
                    if (oldKey == 0u) continue;
                    if (keepKeys &&
                        std::find(keepKeys->begin(), keepKeys->end(), oldKey) != keepKeys->end())
                    {
                        continue;
                    }
                    auto itDead = staticVboSliceCache.find(oldKey);
                    if (itDead != staticVboSliceCache.end() && itDead->second.lastUsedFrame < frameNum)
                    {
                        sPendingRetiredStaticSliceKeys.push_back(oldKey);
                    }
                }
            };
            if (needRefreshMeshSliceKeys &&
                isMeshLodLoaded &&
                allRenderableFacesRendered &&
                allFacesRecordedInMeshSliceKeys &&
                anyFacePresentThisFrame &&
                !sCurrentMeshSliceKeys.empty())
            {
                queueRetiredReplacedObjSlices(&sCurrentMeshSliceKeys);
                lastObjectSliceKeys[objKey64] = CachedObjectSliceRecord{obj->getID(), sCurrentMeshSliceKeys, curObjVboStampHash};
                invalidateDrawableStampForObjKey64(objKey64);
            }
            else if (!anyRenderableFace && isMeshLodLoaded)
            {
                queueRetiredReplacedObjSlices(nullptr);
                lastObjectSliceKeys.erase(objKey64);
                invalidateDrawableStampForObjKey64(objKey64);
                markObjKey64Rendered(objKey64);
                return;
            }
            else if (!anyFacePresentThisFrame && !isObjKey64Rendered(objKey64))
            {
                const LLUUID curObjUuid = obj->getID();
                if (replayCachedObjectSlices(
                        objLocalId,
                        objKey64,
                        modelMat,
                        nullptr,
                        &curObjUuid,
                        isUnriggedAttachmentObj,
                        isDrawableMovingShadowState(drawable)))
                {
                    return;
                }
            }
        }
        if (sBakeRedirect.active &&
            !allRenderableFacesRendered &&
            vovol != nullptr &&
            ((vovol->isMesh() || isRiggedVol || isUnriggedAttachmentObj) || isFlexibleAttachmentObj))
        {
            sBakeRedirect.hasIncompleteBake = true;
            noteFirstBakeIncompleteSubReason("face-unrendered");
        }
        if ((anyRenderableFace && allRenderableFacesRendered) ||
            (!anyRenderableFace && !isRiggedVol))
        {
            markObjKey64Rendered(objKey64);
        }
    }

    void SceneGBufferRecorder::runStep2aStaticAndRiggedMaps()
    {
        auto& texResolver = *texResolverPtr;
        (void)texResolver;
    tSubAfterProbes = subPhaseNow();
    static thread_local std::vector<LLSpatialGroup*> sFrameAlphaGroups;
    sFrameAlphaGroups.clear();
    if (sFrameAlphaGroups.capacity() < 1024u)
    {
        sFrameAlphaGroups.reserve(1024u);
    }
    // The completed cull result has its own viewer-frame lifetime. The main
    // projection can fall back independently without changing the group source.
    const auto* publishedGroups = currentFinalWorldGroups(frameNum, camera_projection, final_world_groups);
    completedCull = publishedGroups ? publishedGroups->worldClassicInputs : nullptr;
    beaconInput = completedCull ? completedCull->getWorldBeaconFaces(frameNum) : nullptr;
    snapshotGroups = final_world_groups && final_world_groups->snapshot &&
        (!camera_projection || !camera_projection->mainWorld) && firedodoCanUseSnapshotFinalGroups()
        ? final_world_groups->snapshot : nullptr;
    // The draw inputs describe the actual current tile independently of the offered group spans.
    const auto* snapshotDrawInput = snapshotGroups ? &snapshotGroups->drawInputs : nullptr;
    currentSnapshotCull = snapshotDrawInput &&
        snapshotGroups->capture != 0u && snapshotDrawInput->capture == snapshotGroups->capture &&
        snapshotDrawInput->viewerFrame == frameNum ? snapshotDrawInput->result : nullptr;
    snapshotDrawCull = currentSnapshotCull && !snapshotDrawInput->forceLegacy ? currentSnapshotCull : nullptr;
    snapshotDrawProof = snapshotDrawInput ? snapshotDrawInput->proof : nullptr;
    auto* const drawLookupCull = completedCull ? completedCull : snapshotDrawCull;
    if (snapshotDrawProof)
    {
        *snapshotDrawProof = {};
        snapshotDrawProof->capture = snapshotGroups->capture;
        snapshotDrawProof->viewerFrame = frameNum;
    }
    const auto readSnapshotOrAmbientFlat = [&](U32 pass, SnapshotDrawInput input) {
        const auto range = snapshotDrawCull
            ? std::pair{snapshotDrawCull->beginRenderMap(pass), snapshotDrawCull->endRenderMap(pass)}
            : std::pair{gPipeline.beginRenderMap(pass), gPipeline.endRenderMap(pass)};
        if (snapshotDrawProof)
        {
            const std::size_t entries = range.first == range.second ? 0u : static_cast<std::size_t>(range.second - range.first);
            auto* const receipt = noteSnapshotDrawRange(input, entries);
            const auto* const watched = snapshotDrawInput->watched;
            if (watched)
            {
                for (auto it = range.first; it != range.second; ++it)
                {
                    const auto* const info = *it;
                    if (!info || info->mVertexBuffer.isNull() || info->mCount < 3u) continue;
                    for (S32 i = 0; i < watched->getNumFaces(); ++i)
                    {
                        const auto* const face = watched->getFace(i);
                        if (face && face->getVertexBuffer() == info->mVertexBuffer.get() && face->getGeomCount() > 0u &&
                            face->getGeomStart() >= info->mStart &&
                            face->getGeomStart() + face->getGeomCount() - 1u <= info->mEnd)
                        {
                            ++receipt->watchedEntries;
                            break;
                        }
                    }
                }
            }
        }
        return range;
    };
    const auto snapshotMaterialPass = [](U32 pass) {
        return pass == LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK || pass == LLRenderPass::PASS_GLTF_PBR_RIGGED ||
            pass == LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED ? SnapshotDrawInput::Gltf : SnapshotDrawInput::Classic;
    };
    auto* const worldAlphaInputResult = completedCull;
    auto* const riggedHighlightProof = completedCull ? sRiggedAlphaHighlightProof : nullptr;
    if (riggedHighlightProof)
    {
        riggedHighlightProof->sample = {};
        riggedHighlightProof->sample.viewerFrame = frameNum;
    }
    const auto watchesRiggedHighlight = [&](const LLDrawInfo* info) {
        return riggedHighlightProof && info && riggedHighlightProof->skin && riggedHighlightProof->avatar &&
            info->mSkinInfo.get() == riggedHighlightProof->skin && info->mAvatar.get() == riggedHighlightProof->avatar;
    };
    using WorldDrawInputKind = FiredodoWorldDrawInputKind;
    drawInputProof = sWorldDrawInputProof;
    if (drawInputProof)
    {
        using Authority = FiredodoWorldDrawInputAuthority;
        *drawInputProof = {};
        drawInputProof->viewerFrame = frameNum;
        if (completedCull)
        {
            drawInputProof->authority = Authority::Completed;
        }
        else if (!final_world_groups)
        {
            drawInputProof->authority = Authority::CompatibilityNoCarrier;
        }
        else if (final_world_groups->viewerFrame != frameNum)
        {
            drawInputProof->authority = Authority::CompatibilityStale;
        }
        else
        {
            drawInputProof->authority = Authority::CompatibilityIneligible;
        }
    }
    const auto readLegacyWorldDrawRange = [&](WorldDrawInputKind kind, U32 pass) {
        if (drawInputProof)
        {
            ++drawInputProof->legacyRanges[static_cast<std::size_t>(kind)];
        }
        return completedCull ? std::pair{completedCull->beginRenderMap(pass), completedCull->endRenderMap(pass)} :
            readSnapshotOrAmbientFlat(pass, kind == WorldDrawInputKind::Opaque ? SnapshotDrawInput::Opaque :
                kind == WorldDrawInputKind::Invisible ? SnapshotDrawInput::Invisible : SnapshotDrawInput::Glow);
    };
    const auto noteNativeWorldDrawRead = [&](WorldDrawInputKind kind) {
        if (drawInputProof)
        {
            ++drawInputProof->nativeReads[static_cast<std::size_t>(kind)];
        }
    };
    alphaGroups = {};
    nativeWorldAlphaReady = worldAlphaInputResult &&
        worldAlphaInputResult->getNativeWorldAlphaGroups(frameNum, alphaGroups);
    if (!nativeWorldAlphaReady)
    {
        alphaGroups = readSnapshotOrAmbientAlpha(WorldAlphaKind::Unrigged, SnapshotDrawInput::Alpha);
    }
    hadRawWorldAlphaGroups = !alphaGroups.empty();
    for (LLSpatialGroup* group : alphaGroups)
    {
        if (group && !group->isDead())
        {
            sFrameAlphaGroups.push_back(group);
        }
    }
    if (worldAlphaInputResult)
    {
        firedodoRecordWorldAlphaInputConsumption(*worldAlphaInputResult, frameNum, alphaGroups, sFrameAlphaGroups.size());
    }
    using RiggedAlphaConsumer = LLCullResult::RiggedAlphaConsumer;
    LLCullResult::WorldAlphaGroups ownedRiggedAlphaGroups;
    const bool nativeWorldRiggedAlphaReady = worldAlphaInputResult &&
        worldAlphaInputResult->getNativeWorldAlphaGroups(frameNum, ownedRiggedAlphaGroups, WorldAlphaKind::Rigged);
    auto* const riggedAlphaProof = worldAlphaInputResult ?
        worldAlphaInputResult->getWorldAlphaInputProfile(frameNum, WorldAlphaKind::Rigged) : nullptr;
    const auto riggedAlphaGroupsFor = [&](RiggedAlphaConsumer consumer) {
        if (riggedAlphaProof)
        {
            ++riggedAlphaProof->riggedStageReads[static_cast<std::size_t>(consumer)];
        }
        return nativeWorldRiggedAlphaReady ? ownedRiggedAlphaGroups :
            readSnapshotOrAmbientAlpha(WorldAlphaKind::Rigged, SnapshotDrawInput::RiggedAlpha);
    };
    const auto noteRiggedAlphaLiveGroup = [&](RiggedAlphaConsumer consumer) {
        if (riggedAlphaProof)
        {
            ++riggedAlphaProof->riggedStageLiveGroups[static_cast<std::size_t>(consumer)];
        }
    };
    using GroupPass = LLSpatialGroup::NativeGroupPass;
    using GroupPassSource = FiredodoWorldGroupPassProbe::Source;
    static_assert(static_cast<std::size_t>(GroupPass::Count) == FiredodoWorldGroupPassProbe::passCount);
    constexpr std::array glowGroupPasses{GroupPass::Glow, GroupPass::GlowRigged,
                                         GroupPass::GltfGlow, GroupPass::GltfGlowRigged};
    static_assert(glowGroupPasses.size() == LLCullResult::WORLD_GLOW_PASSES.size());
    static const bool forceLegacyGroupPasses = [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_WORLD_GROUP_PASSES");
        return value && std::strcmp(value, "1") == 0;
    }();
    const bool forceLegacyGroupPass = forceLegacyGroupPasses || (groupPassProbe && groupPassProbe->forceLegacy);
    const bool useNativeGroupPasses = nativeWorldAlphaReady && !showDebugAlpha && !forceLegacyGroupPass;
    if (groupPassSample)
    {
        if (showDebugAlpha)
        {
            groupPassSample->source = GroupPassSource::CompatibilityHighlight;
        }
        else if (nativeWorldAlphaReady)
        {
            groupPassSample->source = useNativeGroupPasses ? GroupPassSource::Native : GroupPassSource::LegacyForced;
        }
        else if (!final_world_groups)
        {
            groupPassSample->source = GroupPassSource::CompatibilityNoCarrier;
        }
        else if (final_world_groups->viewerFrame != frameNum)
        {
            groupPassSample->source = GroupPassSource::CompatibilityStale;
        }
        else
        {
            groupPassSample->source = completedCull ? GroupPassSource::CompatibilityUnready :
                GroupPassSource::CompatibilityIneligible;
        }
    }
    const auto groupPassProfile = [&](GroupPass slot) {
        return groupPassSample ? &groupPassSample->passes[static_cast<std::size_t>(slot)] : nullptr;
    };
    const bool hashGroupPassDraws = groupPassProbe && groupPassProbe->collectDigest;
    const auto* const watchedGroupPassDrawable = groupPassProbe && groupPassProbe->watched
        ? groupPassProbe->watched->mDrawable.get() : nullptr;
    const bool inspectGroupPassDraws = hashGroupPassDraws || watchedGroupPassDrawable;
    const auto readGroupPass = [useNativeGroupPasses](const LLSpatialGroup& group, GroupPass slot,
                                                     U32 legacyPass) -> const LLSpatialGroup::drawmap_elem_t* {
        if (useNativeGroupPasses) return group.getNativeGroupPassDraws(slot);
        const auto found = group.mDrawMap.find(legacyPass);
        return found == group.mDrawMap.end() ? nullptr : &found->second;
    };
    const auto observeGroupPassRange = [&](FiredodoWorldGroupPassProbe::Pass& stats,
                                          const LLSpatialGroup::drawmap_elem_t* draws) {
        if (useNativeGroupPasses) ++stats.nativeReads;
        else ++stats.legacyFinds;
        if (draws)
        {
            ++stats.presentGroups;
            stats.emptyGroups += draws->empty();
            stats.drawRows += static_cast<U32>(draws->size());
        }
        if (hashGroupPassDraws)
        {
            stats.orderedDigest = mixGltfHashU64(stats.orderedDigest, draws != nullptr);
            if (draws) stats.orderedDigest = mixGltfHashU64(stats.orderedDigest, draws->size());
        }
    };
    const auto observeGroupPassDraw = [&](FiredodoWorldGroupPassProbe::Pass& stats, const LLDrawInfo* info) {
        if (hashGroupPassDraws)
        {
            auto& digest = stats.orderedDigest;
            digest = mixGltfHashU64(digest, info != nullptr);
            if (info)
            {
                for (U32 value : {U32(info->mStart), U32(info->mEnd), info->mOffset, info->mCount})
                {
                    digest = mixGltfHashU64(digest, value);
                }
                for (U8 byte : info->mFiredodoOwnerID.mData) digest = mixGltfHashU64(digest, byte);
                for (U8 byte : info->mMaterialID.mData) digest = mixGltfHashU64(digest, byte);
            }
        }
        if (!watchedGroupPassDrawable || watchedGroupPassDrawable->isDead() || !info || info->mVertexBuffer.isNull())
        {
            return false;
        }
        for (S32 i = 0; i < watchedGroupPassDrawable->getNumFaces(); ++i)
        {
            const auto* const face = watchedGroupPassDrawable->getFace(i);
            if (face && face->getVertexBuffer() == info->mVertexBuffer.get() && face->getGeomCount() > 0u &&
                face->getGeomStart() >= info->mStart && face->getGeomStart() + face->getGeomCount() - 1u <= info->mEnd)
            {
                ++stats.watchedRows;
                return true;
            }
        }
        return false;
    };
    const auto groupPassNow = [&] {
        return groupPassSample ? ClubClock::now() : ClubClock::time_point{};
    };
    // Pre-mark VBO ranges from PASS_GLOW* and PASS_GLTF_GLOW* BEFORE Step 2a so neon signs, club strips,
    // and glowing attachments emit linear HDR bloom radiance even when batched primarily in opaque/alpha passes.
    {
        constexpr auto& glowPasses = LLCullResult::WORLD_GLOW_PASSES;
        const auto* worldGlowInputs = drawLookupCull ? drawLookupCull->getNativeWorldGlowInputs(frameNum) :
            firedodoGetNativeWorldGlowInputs(frameNum);
        auto* glowProfile = drawLookupCull ? drawLookupCull->getWorldGlowInputProfile(frameNum) :
            firedodoGetWorldGlowInputProfile(frameNum);
        if (worldGlowInputs) noteNativeWorldDrawRead(WorldDrawInputKind::Glow);
        for (std::size_t pass = 0; pass < glowPasses.size(); ++pass)
        {
            std::span<LLDrawInfo* const> entries;
            if (worldGlowInputs)
            {
                entries = std::span<LLDrawInfo* const>{(*worldGlowInputs)[pass]};
            }
            else
            {
                const auto [begin, end] = readLegacyWorldDrawRange(WorldDrawInputKind::Glow, glowPasses[pass]);
                entries = std::span<LLDrawInfo* const>{begin, end};
            }
            auto* passProfile = glowProfile ? &glowProfile->passes[pass] : nullptr;
            for (LLDrawInfo* glowInfo : entries)
            {
                if (glowInfo && glowInfo->mVertexBuffer.notNull())
                {
                    glowInfo->mHasGlow = true;
                    markVbRangeGlow(glowInfo->mVertexBuffer.get(), glowInfo->mStart, glowInfo->mEnd);
                    if (passProfile)
                    {
                        auto& digest = passProfile->orderedDigest;
                        const auto mixByte = [&digest](U8 value) { digest = (digest ^ value) * 1099511628211ULL; };
                        for (U32 value : {U32(glowInfo->mStart), U32(glowInfo->mEnd), glowInfo->mOffset, glowInfo->mCount})
                        {
                            for (U32 shift = 0; shift < 32u; shift += 8u)
                            {
                                mixByte(static_cast<U8>(value >> shift));
                            }
                        }
                        for (U8 byte : glowInfo->mFiredodoOwnerID.mData)
                        {
                            mixByte(byte);
                        }
                        for (U8 byte : glowInfo->mMaterialID.mData)
                        {
                            mixByte(byte);
                        }
                        ++passProfile->marks;
                    }
                }
            }
        }
        const auto groupGlowStart = groupPassNow();
        for (LLSpatialGroup* group : sFrameAlphaGroups)
        {
            for (std::size_t pass = 0; pass < glowPasses.size(); ++pass)
            {
                const auto slot = glowGroupPasses[pass];
                auto* const stats = groupPassProfile(slot);
                const auto* const draws = readGroupPass(*group, slot, glowPasses[pass]);
                if (stats) observeGroupPassRange(*stats, draws);
                if (!draws) continue;
                for (const auto& glowInfoPtr : *draws)
                {
                    LLDrawInfo* const glowInfo = glowInfoPtr.get();
                    const bool watched = inspectGroupPassDraws && observeGroupPassDraw(*stats, glowInfo);
                    if (glowInfo && glowInfo->mVertexBuffer.notNull())
                    {
                        glowInfo->mHasGlow = true;
                        markVbRangeGlow(glowInfo->mVertexBuffer.get(), glowInfo->mStart, glowInfo->mEnd);
                        if (stats)
                        {
                            ++stats->effects;
                            stats->watchedEffects += watched;
                        }
                    }
                }
            }
        }
        if (groupPassSample)
        {
            groupPassSample->glowMs = std::chrono::duration<F64, std::milli>(groupPassNow() - groupGlowStart).count();
        }
    }
    sWaterExclusionVerts.clear();
    sWaterExclusionIndices.clear();
    sWaterExclusionDraws.clear();
    cameraInsideWaterExclusion = false;
    LLCullResult::drawinfo_iterator nativeInvisibleBegin = nullptr;
    LLCullResult::drawinfo_iterator nativeInvisibleEnd = nullptr;
    const bool nativeInvisibleInputs = drawLookupCull ?
        drawLookupCull->getNativeWorldInvisibleInputs(frameNum, nativeInvisibleBegin, nativeInvisibleEnd) :
        firedodoGetNativeWorldInvisibleInputs(frameNum, nativeInvisibleBegin, nativeInvisibleEnd);
    if (nativeInvisibleInputs) noteNativeWorldDrawRead(WorldDrawInputKind::Invisible);
    const auto invisiblePassRange = [&](U32 pass) {
        if (pass == LLRenderPass::PASS_INVISIBLE)
        {
            return nativeInvisibleInputs ? std::pair{nativeInvisibleBegin, nativeInvisibleEnd} :
                readLegacyWorldDrawRange(WorldDrawInputKind::Invisible, pass);
        }
        return readSnapshotOrAmbientFlat(pass, SnapshotDrawInput::Hidden);
    };
    using WorldClassicInputKind = LLCullResult::WorldClassicInputKind;
    auto* const classicInputResult = publishedGroups && publishedGroups->viewerFrame == frameNum
        ? publishedGroups->worldClassicInputs : nullptr;
    constexpr auto classicPassCount = LLCullResult::WORLD_CLASSIC_INPUT_PASSES.size();
    const bool profileWorldClassicInputs = classicInputResult && classicInputResult->hasWorldClassicInputProfile();
    const auto hashWorldInputDraw = [](U64 digest, const LLDrawInfo* info) noexcept {
        digest = mixGltfHashU64(digest, info != nullptr);
        if (info)
        {
            digest = mixGltfHashU64(digest, info->mStart);
            digest = mixGltfHashU64(digest, info->mEnd);
            digest = mixGltfHashU64(digest, info->mCount);
            digest = mixGltfHashU64(digest, info->mOffset);
            digest = mixGltfHashU64(digest, info->mFiredodoFaceMask);
            for (U8 value : info->mFiredodoOwnerID.mData) digest = mixGltfHashU64(digest, value);
            for (U8 value : info->mMaterialID.mData) digest = mixGltfHashU64(digest, value);
            digest = mixGltfHashU64(digest, info->mAvatar ? info->mAvatar->getLocalID() : 0u);
        }
        return digest;
    };

    using HiddenHighlightStage = FiredodoWorldHiddenHighlightProof::Stage;
    auto* const hiddenHighlightProof = sWorldHiddenHighlightProof;
    if (hiddenHighlightProof)
    {
        hiddenHighlightProof->slots = {};
        hiddenHighlightProof->viewerFrame = frameNum;
        hiddenHighlightProof->highlight = showDebugAlpha;
        hiddenHighlightProof->rigged = showDebugAlpha && LLDrawPoolAlpha::sShowDebugAlphaRigged;
    }
    const auto visitHiddenHighlightInputs = [&](U32 pass, HiddenHighlightStage stage, const auto& visit) {
        constexpr auto firstHidden = static_cast<std::size_t>(WorldClassicInputKind::InvisibleRigged);
        constexpr auto lastHidden = static_cast<std::size_t>(WorldClassicInputKind::AlphaInvisibleRigged);
        static_assert(lastHidden - firstHidden + 1u == FiredodoWorldHiddenHighlightProof::slotCount);
        const auto index = LLCullResult::worldClassicInputIndexForPass(pass);
        const bool moved = index >= firstHidden && index <= lastHidden;
        auto* const receipt = hiddenHighlightProof && moved ?
            &hiddenHighlightProof->slots[index - firstHidden][static_cast<std::size_t>(stage)] : nullptr;
        const auto* const watched = receipt ? hiddenHighlightProof->watched[index - firstHidden] : nullptr;
        const auto visitDraw = [&](LLDrawInfo* info) {
            bool matches = false;
            if (receipt)
            {
                ++receipt->rows;
                receipt->orderedDigest = hashWorldInputDraw(receipt->orderedDigest, info);
                if (watched && info && info->mVertexBuffer.notNull())
                {
                    for (S32 i = 0; i < watched->getNumFaces(); ++i)
                    {
                        const auto* face = watched->getFace(i);
                        if (face && face->getVertexBuffer() == info->mVertexBuffer.get() && face->getGeomCount() > 0u &&
                            face->getGeomStart() >= info->mStart &&
                            face->getGeomStart() + face->getGeomCount() - 1u <= info->mEnd)
                        {
                            ++receipt->watchedRows;
                            matches = true;
                            break;
                        }
                    }
                }
            }
            visit(info, receipt, matches);
        };
        LLCullResult::WorldClassicInputs entries;
        if (moved && classicInputResult && classicInputResult->acquireNativeWorldClassicInput(
                frameNum, entries, static_cast<WorldClassicInputKind>(index)))
        {
            if (receipt) ++receipt->nativeRanges;
            for (const auto& info : entries) visitDraw(info.get());
        }
        else
        {
            const auto [begin, end] = invisiblePassRange(pass);
            if (receipt) ++receipt->legacyRanges;
            for (auto it = begin; it != end; ++it) visitDraw(*it);
        }
    };

    // Harvest POOL_WATEREXCLUSION batches from PASS_INVISIBLE (excluding already-hidden manual probe boxes)
    // and pre-mark all PASS_INVISIBLE* / PASS_ALPHA_INVISIBLE* VBO ranges hidden before Step 2a.
    {
        constexpr std::size_t kMaxWaterExclVerts = 32768u;
        constexpr std::size_t kMaxWaterExclIndices = 98304u;
        constexpr std::size_t kMaxWaterExclDraws = 256u;
        const auto [invisibleBegin, invisibleEnd] = invisiblePassRange(LLRenderPass::PASS_INVISIBLE);
        for (auto it = invisibleBegin, endIt = invisibleEnd;
             it != endIt;
             ++it)
        {
            LLDrawInfo* invInfo = *it;
            if (!invInfo || invInfo->mCount < 3 || !invInfo->mVertexBuffer.notNull()) continue;
            if (invInfo->mSkinInfo.notNull() || invInfo->mAvatar.notNull()) continue;
            LLVertexBuffer* vb = invInfo->mVertexBuffer.get();
            if (!vb || doesVbRangeOverlapHidden(vb, invInfo->mStart, invInfo->mEnd)) continue;
            if (!vb->hasDataType(LLVertexBuffer::TYPE_VERTEX)) continue;
            firedodoPinVboPreventColdCpuEvictionWithReason(vb, LLVertexBuffer::COLD_PIN_WATER_EXCLUSION);
            if (firedodoIsVboColdCpuEvicted(vb))
            {
                (void)firedodoRequestRebuildForColdEvictedVbo(vb);
                continue;
            }
            if (!vb->getMappedData() || !vb->getMappedIndices()) continue;
            const U32 vStart = invInfo->mStart;
            const U32 vEnd = invInfo->mEnd;
            const U32 numVertsTotal = vb->getNumVerts();
            const U32 numIdxTotal = vb->getNumIndices();
            if (vStart >= numVertsTotal || vEnd >= numVertsTotal || vEnd < vStart) continue;
            const U32 vCount = (vEnd - vStart) + 1u;
            const U32 iOffset = invInfo->mOffset;
            const U32 iCount = (static_cast<U32>(invInfo->mCount) / 3u) * 3u;
            const U32 idxType = vb->getIndicesType();
            const S32 idxStride = vb->getIndicesStride();
            const bool isIdx16 = (idxType == GL_UNSIGNED_SHORT && idxStride == 2);
            const bool isIdx32 = (idxType == GL_UNSIGNED_INT && idxStride == 4);
            if ((!isIdx16 && !isIdx32) || vCount < 3u || iCount < 3u ||
                static_cast<std::size_t>(iOffset) + static_cast<std::size_t>(iCount) > static_cast<std::size_t>(numIdxTotal))
            {
                continue;
            }
            if (sWaterExclusionDraws.size() >= kMaxWaterExclDraws ||
                sWaterExclusionVerts.size() + vCount > kMaxWaterExclVerts ||
                sWaterExclusionIndices.size() + iCount > kMaxWaterExclIndices)
            {
                continue;
            }
            const U8* dataPtr = vb->getMappedData();
            const auto* posBase = reinterpret_cast<const LLVector4a*>(dataPtr + vb->getOffset(LLVertexBuffer::TYPE_VERTEX));
            const U8* idxBytes = vb->getMappedIndices();
            const U16* idx16 = isIdx16 ? reinterpret_cast<const U16*>(idxBytes) : nullptr;
            const U32* idx32 = isIdx32 ? reinterpret_cast<const U32*>(idxBytes) : nullptr;
            const F32* mm = invInfo->mModelMatrix ? &invInfo->mModelMatrix->mMatrix[0][0] : nullptr;

            const U32 weBaseVert = static_cast<U32>(sWaterExclusionVerts.size());
            const U32 weFirstIdx = static_cast<U32>(sWaterExclusionIndices.size());
            float minLx = 1e30f, minLy = 1e30f, minLz = 1e30f;
            float maxLx = -1e30f, maxLy = -1e30f, maxLz = -1e30f;
            float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
            float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
            bool validVerts = true;
            for (U32 vi = 0u; vi < vCount; ++vi)
            {
                const F32* p = posBase[vStart + vi].getF32ptr();
                if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]))
                {
                    validVerts = false;
                    break;
                }
                float lx = p[0], ly = p[1], lz = p[2];
                float wx = 0.0f, wy = 0.0f, wz = 0.0f;
                if (mm)
                {
                    wx = lx * mm[0] + ly * mm[4] + lz * mm[8] + (mm[12] - camOriginArr[0]);
                    wy = lx * mm[1] + ly * mm[5] + lz * mm[9] + (mm[13] - camOriginArr[1]);
                    wz = lx * mm[2] + ly * mm[6] + lz * mm[10] + (mm[14] - camOriginArr[2]);
                }
                else
                {
                    lx -= camOriginArr[0];
                    ly -= camOriginArr[1];
                    lz -= camOriginArr[2];
                    wx = lx;
                    wy = ly;
                    wz = lz;
                }
                minLx = std::min(minLx, lx); minLy = std::min(minLy, ly); minLz = std::min(minLz, lz);
                maxLx = std::max(maxLx, lx); maxLy = std::max(maxLy, ly); maxLz = std::max(maxLz, lz);
                minWx = std::min(minWx, wx); minWy = std::min(minWy, wy); minWz = std::min(minWz, wz);
                maxWx = std::max(maxWx, wx); maxWy = std::max(maxWy, wy); maxWz = std::max(maxWz, wz);
                D3D12NativeSceneVertex sv{};
                sv.position[0] = lx;
                sv.position[1] = ly;
                sv.position[2] = lz;
                sv.normal[2] = 1.0f;
                sv.color[0] = 255u; sv.color[1] = 255u; sv.color[2] = 255u; sv.color[3] = 255u;
                sWaterExclusionVerts.push_back(sv);
            }
            if (!validVerts)
            {
                sWaterExclusionVerts.resize(weBaseVert);
                continue;
            }
            for (U32 ii = 0u; ii + 2u < iCount; ii += 3u)
            {
                const U32 r0 = idx16 ? static_cast<U32>(idx16[iOffset + ii + 0u]) : idx32[iOffset + ii + 0u];
                const U32 r1 = idx16 ? static_cast<U32>(idx16[iOffset + ii + 1u]) : idx32[iOffset + ii + 1u];
                const U32 r2 = idx16 ? static_cast<U32>(idx16[iOffset + ii + 2u]) : idx32[iOffset + ii + 2u];
                if (r0 >= vStart && r1 >= vStart && r2 >= vStart)
                {
                    const U32 i0 = r0 - vStart;
                    const U32 i1 = r1 - vStart;
                    const U32 i2 = r2 - vStart;
                    if (i0 < vCount && i1 < vCount && i2 < vCount)
                    {
                        sWaterExclusionIndices.push_back(i0);
                        sWaterExclusionIndices.push_back(i1);
                        sWaterExclusionIndices.push_back(i2);
                    }
                }
            }
            const U32 weIdxCount = static_cast<U32>(sWaterExclusionIndices.size()) - weFirstIdx;
            if (weIdxCount < 3u)
            {
                sWaterExclusionVerts.resize(weBaseVert);
                sWaterExclusionIndices.resize(weFirstIdx);
                continue;
            }
            D3D12NativeMeshDrawItem weDraw{};
            weDraw.firstIndex = weFirstIdx;
            weDraw.indexCount = weIdxCount;
            weDraw.baseVertex = static_cast<S32>(weBaseVert);
            weDraw.isWaterExclusion = true;
            weDraw.hasLocalCenter = true;
            weDraw.localCenter = {
                0.5f * (minLx + maxLx),
                0.5f * (minLy + maxLy),
                0.5f * (minLz + maxLz)};
            weDraw.worldHalfExtents = {
                std::max(0.05f, 0.5f * (maxWx - minWx)),
                std::max(0.05f, 0.5f * (maxWy - minWy)),
                std::max(0.05f, 0.5f * (maxWz - minWz))};
            if (mm)
            {
                weDraw.worldMatrixCamRel = {
                    mm[0], mm[4], mm[8],  mm[12] - camOriginArr[0],
                    mm[1], mm[5], mm[9],  mm[13] - camOriginArr[1],
                    mm[2], mm[6], mm[10], mm[14] - camOriginArr[2],
                    0.0f,  0.0f,  0.0f,   1.0f};
            }
            else
            {
                weDraw.worldMatrixCamRel = {
                    1.0f, 0.0f, 0.0f, 0.0f,
                    0.0f, 1.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 1.0f, 0.0f,
                    0.0f, 0.0f, 0.0f, 1.0f};
            }
            sanitizeAndPadSceneDrawCullBounds(weDraw, false);
            sWaterExclusionDraws.push_back(weDraw);

            if (!cameraInsideWaterExclusion &&
                camOriginArr[2] < cameraWaterHeight + 0.15f &&
                0.0f >= minWx - 0.05f && 0.0f <= maxWx + 0.05f &&
                0.0f >= minWy - 0.05f && 0.0f <= maxWy + 0.05f &&
                0.0f >= minWz - 0.15f && 0.0f <= maxWz + 0.45f)
            {
                auto evalWorldRelPos = [&](U32 localVi) noexcept -> std::array<float, 3> {
                    const auto& vp = sWaterExclusionVerts[weBaseVert + localVi].position;
                    if (!mm) return {vp[0], vp[1], vp[2]};
                    return {
                        vp[0] * mm[0] + vp[1] * mm[4] + vp[2] * mm[8] + (mm[12] - camOriginArr[0]),
                        vp[0] * mm[1] + vp[1] * mm[5] + vp[2] * mm[9] + (mm[13] - camOriginArr[1]),
                        vp[0] * mm[2] + vp[1] * mm[6] + vp[2] * mm[10] + (mm[14] - camOriginArr[2])};
                };
                constexpr float kRayX = 1.37e-4f;
                constexpr float kRayY = 2.91e-4f;
                U32 crossingsAbove = 0u;
                bool hasFloorBelow = false;
                for (U32 ti = 0u; ti + 2u < weIdxCount; ti += 3u)
                {
                    const auto a = evalWorldRelPos(sWaterExclusionIndices[weFirstIdx + ti + 0u]);
                    const auto b = evalWorldRelPos(sWaterExclusionIndices[weFirstIdx + ti + 1u]);
                    const auto c = evalWorldRelPos(sWaterExclusionIndices[weFirstIdx + ti + 2u]);
                    const float area2 = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
                    if (std::fabs(area2) <= 1e-8f) continue;
                    const float invArea2 = 1.0f / area2;
                    const float w0 = ((b[0] - kRayX) * (c[1] - kRayY) - (b[1] - kRayY) * (c[0] - kRayX)) * invArea2;
                    const float w1 = ((c[0] - kRayX) * (a[1] - kRayY) - (c[1] - kRayY) * (a[0] - kRayX)) * invArea2;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f)
                    {
                        const float zHit = w0 * a[2] + w1 * b[2] + w2 * c[2];
                        if (zHit > 0.0f)
                        {
                            ++crossingsAbove;
                        }
                        else if (zHit >= -12.0f)
                        {
                            hasFloorBelow = true;
                        }
                    }
                }
                const float relWaterZ = cameraWaterHeight - camOriginArr[2];
                if ((crossingsAbove & 1u) == 1u ||
                    (hasFloorBelow && maxWz >= relWaterZ - 0.35f))
                {
                    cameraInsideWaterExclusion = true;
                }
            }
        }
        sFrameCameraInsideWaterExclusion = cameraInsideWaterExclusion;
        if (cameraInsideWaterExclusion)
        {
            for (auto& we : sFrameRegionWaterEntries)
            {
                we.waterLevelAndFlags[3] = 0.0f;
            }
        }

        static constexpr U32 kInvisiblePassTypes[] = {
            LLRenderPass::PASS_INVISIBLE,
            LLRenderPass::PASS_INVISIBLE_RIGGED,
            LLRenderPass::PASS_INVISI_SHINY,
            LLRenderPass::PASS_INVISI_SHINY_RIGGED,
            LLRenderPass::PASS_ALPHA_INVISIBLE,
            LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED
        };
        if (!showDebugAlpha)
        {
            for (U32 invPass : kInvisiblePassTypes)
            {
                const auto classicPassIndex = LLCullResult::worldClassicInputIndexForPass(invPass);
                const auto classicKind = static_cast<WorldClassicInputKind>(classicPassIndex);
                const bool hasClassicInput = classicInputResult && classicPassIndex < classicPassCount;
                auto* const proof = hasClassicInput && profileWorldClassicInputs
                    ? classicInputResult->getWorldClassicInputProfile(frameNum, classicKind) : nullptr;
                const auto hideDraw = [&](const LLDrawInfo* invInfo) {
                    if (proof)
                    {
                        ++proof->entries;
                        proof->orderedDigest = hashWorldInputDraw(proof->orderedDigest, invInfo);
                    }
                    if (invInfo && invInfo->mVertexBuffer.notNull())
                    {
                        markVbRangeRendered(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                        const bool hidden = markVbRangeHidden(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                        if (proof && hidden)
                        {
                            ++proof->hiddenRanges;
                            proof->hiddenDigest = hashWorldInputDraw(proof->hiddenDigest, invInfo);
                        }
                    }
                };
                LLCullResult::WorldClassicInputs hiddenInputs;
                if (hasClassicInput && classicInputResult->acquireNativeWorldClassicInput(frameNum, hiddenInputs, classicKind))
                {
                    for (const auto& info : hiddenInputs)
                    {
                        hideDraw(info.get());
                    }
                }
                else
                {
                    const auto [begin, end] = invisiblePassRange(invPass);
                    for (auto it = begin; it != end; ++it)
                    {
                        hideDraw(*it);
                    }
                }
            }
            for (LLSpatialGroup* group : sFrameAlphaGroups)
            {
                auto invIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_INVISIBLE);
                if (invIt != group->mDrawMap.end())
                {
                    for (const auto& invInfo : invIt->second)
                    {
                        if (invInfo.notNull() && invInfo->mVertexBuffer.notNull())
                        {
                            markVbRangeRendered(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                            markVbRangeHidden(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                        }
                    }
                }
            }
        }
    }
    tSubAfterWaterGlow = subPhaseNow();

    const auto& sunShadowCutoverSt = nativeCutoverState();
    sunShadowSweepActive = (renderShadowDetailSceneSetting() > 0) &&
        (renderShadowDetailSceneSetting() > 0) &&
        (sunShadowCutoverSt.directPresentShadowDepthD3D12 != nullptr &&
         sunShadowCutoverSt.directPresentShadowPso != nullptr);
    // Somebody asks where the roofs are, also those out of view: the rain, the light under the clouds or the fog.
    static LLCachedControl<bool> volumetricFogCtrl(gSavedSettings, "RenderVolumetricFog", false);
    static LLCachedControl<F32> volumetricFogDensityCtrl(gSavedSettings, "RenderVolumetricFogDensity", 0.75f);
    static LLCachedControl<bool> indoorDustCtrl(gSavedSettings, "RenderIndoorDust", true);
    static LLCachedControl<F32> indoorDustIntensityCtrl(gSavedSettings, "RenderIndoorDustIntensity", 0.75f);
    const auto roofWeather = firedodo_weather::readGlobalWeatherSnapshot();
    const bool fogWantsRoofs =
        roofWeather.hasWeatherFog() ||
        (((volumetricFogCtrl && volumetricFogDensityCtrl > 1e-3f) ||
          (indoorDustCtrl && indoorDustIntensityCtrl > 1e-3f) ||
          roofWeather.hasAnyVolFogFeature()) &&
         !::firedodoQueryCurrentFramePtReplaceIndirectActive());
    roofsWanted = roofWeather.shelterOcclusionEnabled &&
        (fogWantsRoofs || roofWeather.hasOvercastLight() ||
         roofWeather.hasPrecipitation() || roofWeather.hasSurfaceWeather() || roofWeather.hasAtmoFx());
    sunShadowToLight = {0.0f, 0.0f, 1.0f};
    if (sunShadowSweepActive && LLEnvironment::instanceExists())
    {
        LLEnvironment& env = LLEnvironment::instance();
        LLSettingsSky::ptr_t psky = env.getCurrentSky();
        const LLVector3 ld = psky ? psky->getLightDirection() : env.getLightDirection();
        float lx = ld.mV[0];
        float ly = ld.mV[1];
        float lz = ld.mV[2];
        if (!std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(lz) || lz <= 0.01f)
        {
            const LLVector3 sunD = psky ? psky->getSunDirection() : env.getSunDirection();
            const LLVector3 moonD = psky ? psky->getMoonDirection() : env.getMoonDirection();
            if (sunD.mV[2] >= moonD.mV[2] && sunD.mV[2] > 0.01f)
            {
                lx = sunD.mV[0];
                ly = sunD.mV[1];
                lz = sunD.mV[2];
            }
            else if (moonD.mV[2] > 0.01f)
            {
                lx = moonD.mV[0];
                ly = moonD.mV[1];
                lz = moonD.mV[2];
            }
        }
        const float lLenSq = lx * lx + ly * ly + lz * lz;
        if (std::isfinite(lLenSq) && lLenSq > 1e-4f && lz > 0.01f)
        {
            const float invL = 1.0f / std::sqrt(lLenSq);
            sunShadowToLight = {lx * invL, ly * invL, lz * invL};
        }
        else
        {
            sunShadowSweepActive = false;
        }
    }
    else
    {
        sunShadowSweepActive = false;
    }

    step2aAvatarSample.reset();
    {
        firedodo_d3d12_scene::SceneCrowdPrepassContext crowdCtx;
        crowdCtx.cam = cam;
        crowdCtx.orig = orig;
        crowdCtx.up = up;
        crowdCtx.zFar = zFar;
        crowdCtx.camOriginArr = camOriginArr;
        crowdCtx.camFwdArr = camFwdArr;
        crowdCtx.camUpArr = camUpArr;
        crowdCtx.frameNum = frameNum;
        crowdCtx.riggedBindProbe = riggedBindProbe;
        crowdCtx.profileClubScene = profileClubScene;
        crowdCtx.useOwnerFaceBindingStamp = useOwnerFaceBindingStamp;
        crowdCtx.ownerFaceBindingProbe = ownerFaceBindingProbe;
        crowdCtx.profileStep2aAvatars = profileStep2aAvatars;
        crowdCtx.sample2bAvClock = sample2bAvClock;
        crowdCtx.profileStep2aSubPhases = profileStep2aSubPhases;
        crowdCtx.frameCameraTeleportCut32m = frameCameraTeleportCut32m;
        crowdCtx.asyncRiggedPackAllowedForRemote = asyncRiggedPackAllowedForRemote;
        crowdCtx.planarMirrorActive = planarMirrorActive;
        crowdCtx.sunShadowSweepActive = sunShadowSweepActive;
        crowdCtx.sunShadowToLight = sunShadowToLight;
        crowdCtx.curSceneElapsedSec = curSceneElapsedSec;
        crowdCtx.inInitialWarmupWindow = inInitialWarmupWindow;
        crowdCtx.rezThresholdProbe = sAvatarRezThresholdProbe;
        crowdCtx.texResolver = &texResolver;
        crowdCtx.step2aAvatarSample = &step2aAvatarSample;
        crowdCtx.active3DCrowdCountThisFrame = &sActive3DCrowdCountThisFrame;
        crowdCtx.frameWorldMutSkipped = &frameWorldMutSkipped;
        crowdCtx.frameAvatarWakesDeferred = &frameAvatarWakesDeferred;
        crowdCtx.frameOwnerHierarchyMode = &frameOwnerHierarchyMode;
        crowdCtx.tSubBeforeRoster = &tSubBeforeRoster;
        crowdCtx.tSubBeforeOwner = &tSubBeforeOwner;
        crowdCtx.tOwnerHierarchy = &tOwnerHierarchy;
        crowdCtx.tOwnerObjectList = &tOwnerObjectList;
        crowdCtx.tOwnerBridge = &tOwnerBridge;
        crowdCtx.clubAttachmentOwners = &clubAttachmentOwners;
        crowdCtx.clubOwnerFaceValidation = &clubOwnerFaceValidation;
        crowdCtx.riggedSliceCache = &sRiggedSliceCache;
        crowdCtx.riggedOwnerSliceKeys = &sRiggedOwnerSliceKeys;
        crowdCtx.riggedArrivalBurstFrames = &sRiggedArrivalBurstFrames;
        crowdCtx.riggedBindArenaGeneration = &sRiggedBindArenaGeneration;
        crowdCtx.frameAdmittedUploadAvatarIds = &sFrameAdmittedUploadAvatarIds;
        crowdCtx.canAdmitRiggedBatchCommit = [this](const LLVOAvatar* av, U32 bv, U32 bi, U32 ev, U32 ei, U64 eb) noexcept -> bool { return canAdmitRiggedBatchCommit(av, bv, bi, ev, ei, eb); };
        firedodo_d3d12_scene::runSceneCrowdAndOwnerPrepass(crowdCtx);
    }
    avatarProfile = step2aAvatarSample ? &(*step2aAvatarSample) : nullptr;
    auto& crowdTls = firedodo_d3d12_scene::sceneCrowdPrepassTlsState();
    auto& sAttachmentBranches = crowdTls.attachmentBranches;
    auto& sFrameAvatarAttachmentRanges = crowdTls.frameAvatarAttachmentRanges;
    auto& sFrameActiveAvatarAttachmentPoints = crowdTls.frameActiveAvatarAttachmentPoints;
    auto& sOwnerTableGeneration = crowdTls.ownerTableGeneration;
    // Round 29: before any attachment is harvested, unrigged attachments of avatars that re-skin
    // every few frames take the world matrix of the avatar's last refresh. record() restores them.
    firedodo_d3d12_scene::holdUnriggedAttachmentPoses(frameNum, sFrameAvatarAttachmentRanges,
                                                      sFrameActiveAvatarAttachmentPoints);

    tSubAfterOwner = subPhaseNow();
    tOwnerEnd = clubNow();
    // Wave C (4.2A): When Ctrl+Alt+T (LLDrawPoolAlpha::sShowDebugAlpha) is active, emit PASS_INVISIBLE*,
    // POOL_WATEREXCLUSION, and PASS_ALPHA_INVISIBLE* batches (excluding manual reflection-probe proxy spheres
    // already in hiddenVbIntervals and muted/invisible avatars) as bright red debug-alpha draws before marking hidden.
    if (showDebugAlpha)
    {
        struct DebugInvPassEntry
        {
            U32 passType;
            bool isRigged;
        };
        static constexpr DebugInvPassEntry kDebugInvisiblePasses[] = {
            {LLRenderPass::PASS_INVISIBLE, false},
            {LLRenderPass::PASS_INVISI_SHINY, false},
            {LLRenderPass::PASS_ALPHA_INVISIBLE, false},
            {LLRenderPass::PASS_INVISIBLE_RIGGED, true},
            {LLRenderPass::PASS_INVISI_SHINY_RIGGED, true},
            {LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED, true}
        };
        activeHarvestDebugInvisibleRed = true;
        for (const auto& invEntry : kDebugInvisiblePasses)
        {
            if (invEntry.isRigged && !LLDrawPoolAlpha::sShowDebugAlphaRigged) continue;
            activeHarvestPassType = invEntry.passType;
            visitHiddenHighlightInputs(invEntry.passType, HiddenHighlightStage::Red,
                [&](LLDrawInfo* invInfo, auto* receipt, bool watched) {
                    if (invEntry.passType == LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED && watchesRiggedHighlight(invInfo))
                    {
                        ++riggedHighlightProof->sample.flatSources;
                    }
                    if (!invInfo || invInfo->mCount < 3 || !invInfo->mVertexBuffer.notNull()) return;
                    LLVertexBuffer* vb = invInfo->mVertexBuffer.get();
                    if (doesVbRangeOverlapHidden(vb, invInfo->mStart, invInfo->mEnd)) return;
                    const auto firstDraw = receipt ? mergedDraws.size() : 0u;
                    appendDrawInfoBatch(invInfo, invEntry.isRigged, 2u, nullptr, nullptr,
                        LLDrawPool::POOL_ALPHA, 0u, -1.0f, invEntry.passType);
                    if (!receipt) return;
                    for (auto drawIndex = firstDraw; drawIndex < mergedDraws.size(); ++drawIndex)
                    {
                        const auto& draw = mergedDraws[drawIndex];
                        if (draw.indexCount == 0u || (draw.materialFlags & kMatFlagDebugAlphaRed) == 0u) continue;
                        ++receipt->effects;
                        receipt->effectDigest = hashWorldInputDraw(receipt->effectDigest, invInfo);
                        receipt->effectDigest = mixGltfHashU64(receipt->effectDigest, draw.indexCount);
                        receipt->effectDigest = mixGltfHashU64(receipt->effectDigest, draw.alphaWaterPassMask);
                        if (watched)
                        {
                            ++receipt->watchedEffects;
                            if (invInfo->mSkinInfo.notNull() && invInfo->mAvatar.notNull() &&
                                draw.riggedAvatarId == invInfo->mAvatar->getLocalID() &&
                                (draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                            {
                                ++receipt->watchedSkinnedEffects;
                            }
                        }
                    }
                });
        }
        activeHarvestPassType = LLRenderPass::PASS_ALPHA_INVISIBLE;
        for (LLSpatialGroup* group : sFrameAlphaGroups)
        {
            if (!group || group->isDead()) continue;
            const auto* part = group->getSpatialPartition();
            if (part &&
                (part->mPartitionType == LLViewerRegion::PARTITION_PARTICLE ||
                 part->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE))
            {
                continue;
            }
            auto invIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_INVISIBLE);
            if (invIt == group->mDrawMap.end()) continue;
            for (const auto& invInfo : invIt->second)
            {
                if (invInfo.isNull() || invInfo->mCount < 3 || !invInfo->mVertexBuffer.notNull()) continue;
                LLVertexBuffer* vb = invInfo->mVertexBuffer.get();
                if (doesVbRangeOverlapHidden(vb, invInfo->mStart, invInfo->mEnd)) continue;
                appendDrawInfoBatch(invInfo.get(), false, 2u, nullptr, nullptr, LLDrawPool::POOL_ALPHA, 0u, -1.0f, LLRenderPass::PASS_ALPHA_INVISIBLE);
            }
        }
        if (LLDrawPoolAlpha::sShowDebugAlphaRigged)
        {
            activeHarvestPassType = LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED;
            for (LLSpatialGroup* group : riggedAlphaGroupsFor(RiggedAlphaConsumer::Highlight))
            {
                if (!group || group->isDead()) continue;
                noteRiggedAlphaLiveGroup(RiggedAlphaConsumer::Highlight);
                auto invRiggedIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED);
                if (invRiggedIt == group->mDrawMap.end()) continue;
                for (const auto& invInfo : invRiggedIt->second)
                {
                    const bool watched = watchesRiggedHighlight(invInfo.get());
                    if (watched)
                    {
                        auto& sample = riggedHighlightProof->sample;
                        ++sample.groupSources;
                        sample.group = group;
                        sample.hiddenSource = invInfo.get();
                    }
                    if (invInfo.isNull() || invInfo->mCount < 3 || !invInfo->mVertexBuffer.notNull()) continue;
                    LLVertexBuffer* vb = invInfo->mVertexBuffer.get();
                    if (doesVbRangeOverlapHidden(vb, invInfo->mStart, invInfo->mEnd)) continue;
                    const std::size_t firstPacket = mergedDraws.size();
                    appendDrawInfoBatch(invInfo.get(), true, 2u, nullptr, nullptr, LLDrawPool::POOL_ALPHA, 0u, -1.0f, LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED);
                    if (watched)
                    {
                        auto& sample = riggedHighlightProof->sample;
                        for (std::size_t packet = firstPacket; packet < mergedDraws.size(); ++packet)
                        {
                            const auto& draw = mergedDraws[packet];
                            ++sample.packets;
                            sample.emittedIndices += draw.indexCount;
                            sample.depthEligiblePackets += draw.allowPreWaterBodyDepthWrite;
                            sample.waterPassMask |= draw.alphaWaterPassMask;
                            sample.skinnedRedPackets += draw.debugAlphaMode == 1u && draw.pipelineKind == 2u &&
                                draw.riggedAvatarId == riggedHighlightProof->avatar->getLocalID() && draw.indexCount >= 3u;
                            if ((draw.materialFlags & kFiredodoGpuSkinnedArenaFlag) != 0u)
                            {
                                ++sample.gpuSkinPackets;
                                sample.gpuPoseRevision = draw.dxrSliceRevision;
                                sample.worldCenterValid = draw.hasLocalCenter;
                                sample.worldCenter = draw.localCenter;
                            }
                        }
                    }
                }
            }
        }
        activeHarvestPassType = 0u;
        activeHarvestDebugInvisibleRed = false;

        for (const auto& invEntry : kDebugInvisiblePasses)
        {
            visitHiddenHighlightInputs(invEntry.passType, HiddenHighlightStage::Mark,
                [&](LLDrawInfo* invInfo, auto* receipt, bool watched) {
                    if (!invInfo || !invInfo->mVertexBuffer.notNull()) return;
                    markVbRangeRendered(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                    const bool hidden = markVbRangeHidden(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                    if (receipt && hidden)
                    {
                        ++receipt->effects;
                        receipt->effectDigest = hashWorldInputDraw(receipt->effectDigest, invInfo);
                        receipt->watchedEffects += static_cast<U32>(watched);
                    }
                });
        }
        for (LLSpatialGroup* group : sFrameAlphaGroups)
        {
            auto invIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_INVISIBLE);
            if (invIt != group->mDrawMap.end())
            {
                for (const auto& invInfo : invIt->second)
                {
                    if (invInfo.notNull() && invInfo->mVertexBuffer.notNull())
                    {
                        markVbRangeRendered(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                        markVbRangeHidden(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                    }
                }
            }
        }
    }

    static constexpr U32 kRiggedHarvestPassTypes[] = {
        LLRenderPass::PASS_GLTF_PBR_RIGGED,
        LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED,
        LLRenderPass::PASS_SIMPLE_RIGGED,
        LLRenderPass::PASS_FULLBRIGHT_RIGGED,
        LLRenderPass::PASS_SHINY_RIGGED,
        LLRenderPass::PASS_BUMP_RIGGED,
        LLRenderPass::PASS_MATERIAL_RIGGED,
        LLRenderPass::PASS_MATERIAL_ALPHA_RIGGED,
        LLRenderPass::PASS_MATERIAL_ALPHA_MASK_RIGGED,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE_RIGGED,
        LLRenderPass::PASS_SPECMAP_RIGGED,
        LLRenderPass::PASS_SPECMAP_BLEND_RIGGED,
        LLRenderPass::PASS_SPECMAP_MASK_RIGGED,
        LLRenderPass::PASS_SPECMAP_EMISSIVE_RIGGED,
        LLRenderPass::PASS_NORMMAP_RIGGED,
        LLRenderPass::PASS_NORMMAP_BLEND_RIGGED,
        LLRenderPass::PASS_NORMMAP_MASK_RIGGED,
        LLRenderPass::PASS_NORMMAP_EMISSIVE_RIGGED,
        LLRenderPass::PASS_NORMSPEC_RIGGED,
        LLRenderPass::PASS_NORMSPEC_BLEND_RIGGED,
        LLRenderPass::PASS_NORMSPEC_MASK_RIGGED,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE_RIGGED,
        LLRenderPass::PASS_ALPHA_MASK_RIGGED,
        LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED,
        LLRenderPass::PASS_FULLBRIGHT_SHINY_RIGGED
    };
    static constexpr U32 kStaticHarvestPassTypes[] = {
        LLRenderPass::PASS_GLTF_PBR,
        LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK,
        LLRenderPass::PASS_SIMPLE,
        LLRenderPass::PASS_ALPHA_MASK,
        LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK,
        LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        LLRenderPass::PASS_FULLBRIGHT,
        LLRenderPass::PASS_SHINY,
        LLRenderPass::PASS_BUMP,
        LLRenderPass::PASS_MATERIAL,
        LLRenderPass::PASS_MATERIAL_ALPHA,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
        LLRenderPass::PASS_SPECMAP,
        LLRenderPass::PASS_SPECMAP_BLEND,
        LLRenderPass::PASS_SPECMAP_MASK,
        LLRenderPass::PASS_SPECMAP_EMISSIVE,
        LLRenderPass::PASS_NORMMAP,
        LLRenderPass::PASS_NORMMAP_BLEND,
        LLRenderPass::PASS_NORMMAP_MASK,
        LLRenderPass::PASS_NORMMAP_EMISSIVE,
        LLRenderPass::PASS_NORMSPEC,
        LLRenderPass::PASS_NORMSPEC_BLEND,
        LLRenderPass::PASS_NORMSPEC_MASK,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE,
        LLRenderPass::PASS_FULLBRIGHT_SHINY,
        LLRenderPass::PASS_GRASS
    };
    auto classifyPassDrawMode = [](U32 passType) -> U32 {
        switch (passType)
        {
            case LLRenderPass::PASS_GRASS:
            case LLRenderPass::PASS_MATERIAL_ALPHA_MASK:
            case LLRenderPass::PASS_MATERIAL_ALPHA_MASK_RIGGED:
            case LLRenderPass::PASS_SPECMAP_MASK:
            case LLRenderPass::PASS_SPECMAP_MASK_RIGGED:
            case LLRenderPass::PASS_NORMMAP_MASK:
            case LLRenderPass::PASS_NORMMAP_MASK_RIGGED:
            case LLRenderPass::PASS_NORMSPEC_MASK:
            case LLRenderPass::PASS_NORMSPEC_MASK_RIGGED:
            case LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK:
            case LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED:
            case LLRenderPass::PASS_ALPHA_MASK:
            case LLRenderPass::PASS_ALPHA_MASK_RIGGED:
            case LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK:
            case LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED:
                return 1u;
            case LLRenderPass::PASS_ALPHA:
            case LLRenderPass::PASS_ALPHA_RIGGED:
            case LLRenderPass::PASS_MATERIAL_ALPHA:
            case LLRenderPass::PASS_MATERIAL_ALPHA_RIGGED:
            case LLRenderPass::PASS_SPECMAP_BLEND:
            case LLRenderPass::PASS_SPECMAP_BLEND_RIGGED:
            case LLRenderPass::PASS_NORMMAP_BLEND:
            case LLRenderPass::PASS_NORMMAP_BLEND_RIGGED:
            case LLRenderPass::PASS_NORMSPEC_BLEND:
            case LLRenderPass::PASS_NORMSPEC_BLEND_RIGGED:
                return 2u;
            default:
                return 0u;
        }
    };
    struct PendingStaticDraw
    {
        LLDrawInfo* info = nullptr;
        std::uintptr_t vbAddr = 0u;
        std::uintptr_t mmAddr = 0u;
        U32 passDrawMode = 0u;
        U32 passPoolType = 0u;
        float distSq = 0.0f;
        U32 passType = 0u;
        U32 vStart = 0u;
        U32 iOffset = 0u;
        bool isPbr = false;
        U32 alphaGroupOrder = 0u;
        U32 opaqueMapOrder = 0u;
        U32 seqOrder = 0u;
        bool isParticleDraw = false;
        bool hasStableAlphaAnchor = false;
        std::array<float, 3> stableAlphaAnchorWorld{0.0f, 0.0f, 0.0f};
        std::uint16_t ownerDecisionIdx = 0u;
        U32 particleGroupId = 0u;
        std::uint64_t spatialGroupKey = 0u;
        bool isAttachmentDraw = false;
        bool isFlexibleDraw = false;
    };
    auto comparePendingStaticDrawsDeterministic = [](const PendingStaticDraw& a, const PendingStaticDraw& b) noexcept -> bool {
        if (a.passType == LLRenderPass::PASS_ALPHA && b.passType == LLRenderPass::PASS_ALPHA)
        {
            const bool aRanked = (a.alphaGroupOrder != 0u);
            const bool bRanked = (b.alphaGroupOrder != 0u);
            if (aRanked != bRanked)
            {
                return aRanked;
            }
            if (aRanked && a.alphaGroupOrder != b.alphaGroupOrder)
            {
                return a.alphaGroupOrder < b.alphaGroupOrder;
            }
        }
        if (a.isPbr != b.isPbr)
        {
            return a.isPbr;
        }
        if (a.distSq != b.distSq)
        {
            return a.distSq < b.distSq;
        }
        if (a.passType != b.passType)
        {
            return a.passType < b.passType;
        }
        if (a.vbAddr != b.vbAddr)
        {
            return a.vbAddr < b.vbAddr;
        }
        if (a.vStart != b.vStart)
        {
            return a.vStart < b.vStart;
        }
        if (a.iOffset != b.iOffset)
        {
            return a.iOffset < b.iOffset;
        }
        if (a.mmAddr != b.mmAddr)
        {
            return a.mmAddr < b.mmAddr;
        }
        return a.seqOrder < b.seqOrder;
    };
    static thread_local std::vector<PendingStaticDraw> sPendingStaticDraws;
    sPendingStaticDraws.clear();
    if (sPendingStaticDraws.capacity() < 8192u)
    {
        sPendingStaticDraws.reserve(8192u);
    }
    sFas18Telemetry.particleDrawsEmittedLastFrame.store(0u, std::memory_order_relaxed);
    const bool opaqueMapOrderEnabled = pbrOpaqueMapOrderEnabled();

    frameRetainedGroupHits = 0u;
    frameRetainedDrawsEmitted = 0u;
    U32 frameRetainedStampedDrawables = 0u;
    frameRetainedStampedGroupsCount = 0u;
    frameRetainedStampedGroupsHash = 0u;
    static const bool forceLegacyFinalWorldGroups = profileFinalWorldGroups && [] {
        const char* value = std::getenv("FIREDODO_D3D12_TEST_LEGACY_FINAL_WORLD_GROUPS");
        return value && std::strcmp(value, "1") == 0;
    }();
    observeFinalWorldGroups = profileFinalWorldGroups && publishedGroups;
    const auto* snapshotCandidate = snapshotGroups ? snapshotGroups->completed : nullptr;
    const bool currentSnapshotCandidate = snapshotCandidate && snapshotGroups->capture != 0 &&
        snapshotCandidate->capture == snapshotGroups->capture && snapshotCandidate->viewerFrame == frameNum;
    const bool useSnapshotGroups = currentSnapshotCandidate && !snapshotGroups->forceLegacy;
    finalGroups = useSnapshotGroups
        ? FiredodoSelectedFinalWorldGroups{snapshotCandidate->visible, snapshotCandidate->drawable,
                                         FiredodoFinalWorldGroupsSource::Explicit}
        : firedodoSelectFinalWorldGroups(frameNum, publishedGroups, observeFinalWorldGroups && forceLegacyFinalWorldGroups);
    const bool hasFinalWorldGroups = finalGroups.source != FiredodoFinalWorldGroupsSource::Unavailable;
    snapshotGroupRoute = snapshotGroups ? snapshotGroups->proof : nullptr;
    if (snapshotGroupRoute)
    {
        snapshotGroupRoute->capture = snapshotGroups->capture;
        snapshotGroupRoute->offeredCapture = snapshotCandidate ? snapshotCandidate->capture : 0;
        snapshotGroupRoute->staleRejected = snapshotCandidate && !currentSnapshotCandidate;
    }
    auto* const finalGroupsRoute = observeFinalWorldGroups ? &sFinalWorldGroupsRoute :
        snapshotGroupRoute ? &snapshotGroupRoute->groups : nullptr;
    if (finalGroupsRoute)
    {
        *finalGroupsRoute = {};
        finalGroupsRoute->viewerFrame = frameNum;
        finalGroupsRoute->explicitReads = finalGroups.source == FiredodoFinalWorldGroupsSource::Explicit ? 1u : 0u;
        finalGroupsRoute->legacyReads = observeFinalWorldGroups
            ? (finalGroupsRoute->explicitReads == 0u ? 1u : 0u)
            : (finalGroups.source == FiredodoFinalWorldGroupsSource::Legacy ? 1u : 0u);
        finalGroupsRoute->visibleGroups = finalGroups.visible.size();
        finalGroupsRoute->drawableGroups = finalGroups.drawable.size();
        finalGroupsRoute->orderedDigest = firedodoDigestFinalWorldGroups(finalGroups);
    }
    const auto noteFinalGroupStage = [finalGroupsRoute](FiredodoFinalWorldGroupsStage stage) {
        if (finalGroupsRoute)
        {
            ++finalGroupsRoute->stageReads[static_cast<std::size_t>(stage)];
        }
    };
    const auto noteFinalGroupVisit = [finalGroupsRoute](FiredodoFinalWorldGroupsStage stage,
                                                       bool visible, LLSpatialGroup* group) {
        if (finalGroupsRoute)
        {
            const auto index = static_cast<std::size_t>(stage);
            ++(visible ? finalGroupsRoute->visibleGroupVisits : finalGroupsRoute->drawableGroupVisits)[index];
            if (group && group == sFinalWorldGroupWitness && !group->isDead())
            {
                ++finalGroupsRoute->watchedGroupVisits[index];
            }
        }
    };
    const bool movingInteractiveView = profileWorldCamera && !gHeadlessClient && gPipeline.mRT == &gPipeline.mMainRT &&
        !LLPipeline::sShadowRender && !LLPipeline::sReflectionRender && !LLPipeline::sRenderingHUDs &&
        !LLPipeline::sImpostorRender && !gPipeline.mHeroProbeManager.isRenderingPlanarMirror() &&
        texResolver.isCameraMovingForBudget;
    const bool allowWarmupPollBurst = inInitialWarmupWindow && !movingInteractiveView;
    struct ActiveRetainedGroupRef
    {
        const LLSpatialGroup* sg = nullptr;
        RetainedSpatialGroupCacheEntry* entryPtr = nullptr;
        float groupDistSq = 0.0f;
        bool checkSubPixelDraws = false;
    };
    // Step 2a only appends draws and UV pairs until group capture has finished.
    // Indices survive vector growth and rejected candidates never copy a full draw packet.
    struct CapturedCandidateDrawItem
    {
        std::size_t drawIndex;
        std::uint64_t velKey;
        std::uint64_t drawKey;
    };
    static thread_local std::unordered_map<const LLDrawInfo*, std::vector<CapturedCandidateDrawItem>> sCapturedCandidateDraws;
    static thread_local std::vector<ActiveRetainedGroupRef> sActiveRetainedGroups;
    static thread_local std::vector<LLSpatialGroup*> sCandidateGroupsToRetain;
    sRetainedHandledDrawInfos.clear();
    sRetainedStampedGroupsThisFrame.clear();
    sRetainedStampedGroupListThisFrame.clear();
    sRetainedOpaqueMapOrder.clear();
    sCandidateRetainDrawInfos.clear();
    sCapturedCandidateDraws.clear();
    sActiveRetainedGroups.clear();
    sCandidateGroupsToRetain.clear();
    constexpr U32 kMaxLiveRetainedGroupCapturesPerFrame = 64u;
    const U32 effectiveMaxLiveRetainedGroupCaptures =
        texResolver.isCameraMovingForBudget ? 24u : kMaxLiveRetainedGroupCapturesPerFrame;
    const U32 maxCaptureCandidates = gHeadlessClient ? 128u : effectiveMaxLiveRetainedGroupCaptures;
    const auto isProbeProxy = [](const LLViewerObject* obj) {
        return (obj->mReflectionProbe.notNull() || obj->isReflectionProbe()) &&
            !isSinglePrimAuthoredMirrorSurface(obj);
    };
    const auto probeGeometryIsSuppressed = [&](LLDrawable* drawable, std::uint64_t objKey) {
        if (!isObjKey64Rendered(objKey)) return false;
        for (S32 i = 0; i < drawable->getNumFaces(); ++i)
        {
            LLFace* face = drawable->getFace(i);
            if (!face || !face->getVertexBuffer() || !face->getGeomCount()) continue;
            const U32 first = face->getGeomStart();
            const auto pastLast = static_cast<std::uint64_t>(first) + face->getGeomCount();
            const S32* head = hiddenVbIntervalHeads.findPtr(face->getVertexBuffer());
            bool covered = false;
            for (S32 idx = head ? *head : -1; idx >= 0; idx = hiddenVbIntervalNodes[idx].nextIdx)
            {
                const auto& range = hiddenVbIntervalNodes[idx];
                if (range.vStart <= first && pastLast <= static_cast<std::uint64_t>(range.vEnd) + 1u)
                {
                    covered = true;
                    break;
                }
            }
            if (!covered) return false;
        }
        return true;
    };
    const auto retainedDrawablesAreCurrent = [&](LLSpatialGroup* sg, const RetainedSpatialGroupCacheEntry& entry) {
        std::size_t n = 0u;
        // The current group owns the octree entries. Compare each live pointer before
        // inspecting its state, even when the cached group epoch still matches.
        for (auto it = sg->getDataBegin(), end = sg->getDataEnd(); it != end; ++it)
        {
            if (!(*it)->hasDrawable()) continue;
            if (n == entry.drawableStamps.size()) return false;
            const auto& ds = entry.drawableStamps[n++];
            LLDrawable* drawable = static_cast<LLDrawable*>((*it)->getDrawable());
            if (!drawable || drawable != ds.drawable || drawable->isDead() ||
                drawable->getSpatialGroup() != sg || drawable->isActive() ||
                drawable->getState() != ds.drawableState || drawable->getNumFaces() != ds.numFaces)
            {
                return false;
            }
            LLViewerObject* obj = drawable->getVObj();
            if (!obj || obj != ds.vobj || obj->isDead() || obj->isAttachment()) return false;
            const LLVOVolume* vov = fastAsVolume(obj);
            const F32 curVolDetail = (vov != nullptr && vov->getVolume() != nullptr) ? vov->getVolume()->getDetail() : -1.0f;
            if ((vov != nullptr && vov->mTextureAnimp != nullptr) != ds.hadTextureAnim ||
                curVolDetail != ds.volumeDetail ||
                (vov != nullptr && vov->isMesh() &&
                 (!vov->isMeshAtTargetLod() || vov->hasStaleMeshFaceGeometry())) ||
                isProbeProxy(obj) != ds.pickTemplate.isReflectionProbe ||
                (ds.pickTemplate.isReflectionProbe && !probeGeometryIsSuppressed(drawable, makeObjKey64(obj))))
            {
                return false;
            }
        }
        return n == entry.drawableStamps.size();
    };
    auto getOrInitRetainedTexMatSide = [&](const LLSpatialGroup* sgPtr,
                                           const RetainedSpatialGroupCacheEntry& retEntry) -> RetainedGroupTexMatSideEntry& {
        RetainedGroupTexMatSideEntry& side = sRetainedGroupTexMatCache[sgPtr];
        const std::size_t tmplCount = retEntry.templateDraws.size();
        const std::uint64_t firstKey = tmplCount > 0u ? retEntry.templateDraws[0].drawKey : 0u;
        if (side.arenaGeneration != retEntry.arenaGeneration ||
            side.templateCount != tmplCount ||
            side.firstDrawKey != firstKey)
        {
            side.arenaGeneration = retEntry.arenaGeneration;
            side.templateCount = tmplCount;
            side.firstDrawKey = firstKey;
            side.templateStates.clear();
            side.drawHints.clear();
        }
        return side;
    };
    auto isRetainedTexMatAliveHinted = [](
        const std::vector<RetainedSpatialGroupDrawableStamp>& stamps,
        const LLMatrix4* candTexMat,
        std::uint32_t& ioHintDrawableIdx,
        std::int32_t& ioHintFaceIdx) noexcept -> bool {
        if (!candTexMat)
        {
            return true;
        }
        if (ioHintDrawableIdx < stamps.size() && ioHintFaceIdx >= 0)
        {
            const RetainedSpatialGroupDrawableStamp& ds = stamps[ioHintDrawableIdx];
            if (ds.drawable && !ds.drawable->isDead() && ioHintFaceIdx < ds.drawable->getNumFaces())
            {
                const LLFace* f = ds.drawable->getFace(ioHintFaceIdx);
                if (f && f->mTextureMatrix == candTexMat)
                {
                    return true;
                }
            }
        }
        for (std::size_t diIdx = 0u; diIdx < stamps.size(); ++diIdx)
        {
            const RetainedSpatialGroupDrawableStamp& ds = stamps[diIdx];
            if (!ds.drawable || ds.drawable->isDead())
            {
                continue;
            }
            const S32 nf = ds.drawable->getNumFaces();
            for (S32 fi = 0; fi < nf; ++fi)
            {
                const LLFace* f = ds.drawable->getFace(fi);
                if (f && f->mTextureMatrix == candTexMat)
                {
                    ioHintDrawableIdx = static_cast<std::uint32_t>(diIdx);
                    ioHintFaceIdx = fi;
                    return true;
                }
            }
        }
        ioHintDrawableIdx = 0xFFFFFFFFu;
        ioHintFaceIdx = -1;
        return false;
    };

    auto isInvisibleRetainedPass = [](U32 pType) noexcept -> bool {
        switch (pType)
        {
            case LLRenderPass::PASS_INVISIBLE:
            case LLRenderPass::PASS_INVISI_SHINY:
            case LLRenderPass::PASS_ALPHA_INVISIBLE:
                return true;
            default:
                return false;
        }
    };
    auto isAuxiliaryIgnoredRetainedPass = [&](U32 pType) noexcept -> bool {
        switch (pType)
        {
            case LLRenderPass::PASS_GLOW:
            case LLRenderPass::PASS_GLTF_GLOW:
            case LLRenderPass::PASS_POST_BUMP:
            case LLRenderPass::PASS_INVISIBLE:
            case LLRenderPass::PASS_INVISI_SHINY:
            case LLRenderPass::PASS_ALPHA_INVISIBLE:
                return true;
            default:
                return false;
        }
    };
    auto isSupportedRetainedVolumePass = [](U32 pType) noexcept -> bool {
        switch (pType)
        {
            case LLRenderPass::PASS_ALPHA:
            case LLRenderPass::PASS_GLTF_PBR:
            case LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK:
            case LLRenderPass::PASS_SIMPLE:
            case LLRenderPass::PASS_ALPHA_MASK:
            case LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK:
            case LLRenderPass::PASS_MATERIAL_ALPHA_MASK:
            case LLRenderPass::PASS_FULLBRIGHT:
            case LLRenderPass::PASS_SHINY:
            case LLRenderPass::PASS_BUMP:
            case LLRenderPass::PASS_MATERIAL:
            case LLRenderPass::PASS_MATERIAL_ALPHA:
            case LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE:
            case LLRenderPass::PASS_SPECMAP:
            case LLRenderPass::PASS_SPECMAP_BLEND:
            case LLRenderPass::PASS_SPECMAP_MASK:
            case LLRenderPass::PASS_SPECMAP_EMISSIVE:
            case LLRenderPass::PASS_NORMMAP:
            case LLRenderPass::PASS_NORMMAP_BLEND:
            case LLRenderPass::PASS_NORMMAP_MASK:
            case LLRenderPass::PASS_NORMMAP_EMISSIVE:
            case LLRenderPass::PASS_NORMSPEC:
            case LLRenderPass::PASS_NORMSPEC_BLEND:
            case LLRenderPass::PASS_NORMSPEC_MASK:
            case LLRenderPass::PASS_NORMSPEC_EMISSIVE:
            case LLRenderPass::PASS_FULLBRIGHT_SHINY:
            case LLRenderPass::PASS_GLOW:
            case LLRenderPass::PASS_GLTF_GLOW:
            case LLRenderPass::PASS_POST_BUMP:
            case LLRenderPass::PASS_INVISIBLE:
            case LLRenderPass::PASS_INVISI_SHINY:
            case LLRenderPass::PASS_ALPHA_INVISIBLE:
                return true;
            default:
                return false;
        }
    };

    tRetainedValidation = step2aInputsNow();
    tSubRetValStart = subPhaseNow();
    validateRetainedGroups =
        hasFinalWorldGroups && !showDebugAlpha && tracedPbrFace == nullptr && !traceWorldTextureDemand;
    static constexpr U32 kRetainedRenderTypeCheckPasses[] = {
        LLRenderPass::PASS_ALPHA,
        LLRenderPass::PASS_GLTF_PBR,
        LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK,
        LLRenderPass::PASS_SIMPLE,
        LLRenderPass::PASS_ALPHA_MASK,
        LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK,
        LLRenderPass::PASS_MATERIAL_ALPHA_MASK,
        LLRenderPass::PASS_FULLBRIGHT,
        LLRenderPass::PASS_SHINY,
        LLRenderPass::PASS_BUMP,
        LLRenderPass::PASS_MATERIAL,
        LLRenderPass::PASS_MATERIAL_ALPHA,
        LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE,
        LLRenderPass::PASS_SPECMAP,
        LLRenderPass::PASS_SPECMAP_BLEND,
        LLRenderPass::PASS_SPECMAP_MASK,
        LLRenderPass::PASS_SPECMAP_EMISSIVE,
        LLRenderPass::PASS_NORMMAP,
        LLRenderPass::PASS_NORMMAP_BLEND,
        LLRenderPass::PASS_NORMMAP_MASK,
        LLRenderPass::PASS_NORMMAP_EMISSIVE,
        LLRenderPass::PASS_NORMSPEC,
        LLRenderPass::PASS_NORMSPEC_BLEND,
        LLRenderPass::PASS_NORMSPEC_MASK,
        LLRenderPass::PASS_NORMSPEC_EMISSIVE,
        LLRenderPass::PASS_FULLBRIGHT_SHINY,
    };
    U32 curRetainedRenderTypeMask = 0u;
    if (validateRetainedGroups)
    {
        for (std::size_t rpi = 0u; rpi < std::size(kRetainedRenderTypeCheckPasses); ++rpi)
        {
            if (gPipeline.hasRenderType(kRetainedRenderTypeCheckPasses[rpi]))
            {
                curRetainedRenderTypeMask |= (1u << rpi);
            }
        }
    }
    std::uint64_t curWorldMediaKey64 = 0u;
    if (selectedWorldMedia.notNull())
    {
        std::uint64_t mLo = 0u, mHi = 0u;
        std::memcpy(&mLo, selectedWorldMedia.mData, 8u);
        std::memcpy(&mHi, selectedWorldMedia.mData + 8u, 8u);
        curWorldMediaKey64 = (mLo ^ (mHi * 1099511628211ULL));
        if (curWorldMediaKey64 == 0u) curWorldMediaKey64 = 1u;
    }
    if (validateRetainedGroups)
    {
        noteFinalGroupStage(FiredodoFinalWorldGroupsStage::Retained);
        const auto& stRetCheck = nativeCutoverState();
        const U32 curRetWorldTexCommitEpoch = stRetCheck.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
        const U64 curWorldTexEvictionEpoch = stRetCheck.worldGpuBudgetEvictionsTotal;
        const std::uint64_t curLiveGltfEpoch = liveGltfMatMutationEpoch();
        const uint64_t curStep2aGlobalVboEpoch = firedodoGetGlobalVboEpoch();
        const bool frameHasHiddenIntervals = !hiddenVbIntervalNodes.empty();
        const bool frameHasGlowIntervals = !glowVbIntervalNodes.empty();
        auto retainedGroupTemplateDrawsAreLive = [&](const RetainedSpatialGroupCacheEntry& retEnt) noexcept -> bool {
            for (const RetainedSpatialGroupTemplateDraw& td : retEnt.templateDraws)
            {
                if (!td.drawTemplate.useStaticArena)
                {
                    continue;
                }
                if (td.sliceCacheKey == 0u)
                {
                    return false;
                }
                const auto itSl = staticVboSliceCache.find(td.sliceCacheKey);
                if (itSl == staticVboSliceCache.end())
                {
                    return false;
                }
                const StaticVboSlice& sl = itSl->second;
                if (sl.arenaGeneration != sStaticArenaGeneration ||
                    sl.dxrRangeRevision != td.drawTemplate.dxrSliceRevision ||
                    sl.arenaBaseVert != td.drawTemplate.baseVertex ||
                    td.drawTemplate.firstIndex < sl.arenaFirstIdx)
                {
                    return false;
                }
                const std::uint64_t relIdx =
                    static_cast<std::uint64_t>(td.drawTemplate.firstIndex - sl.arenaFirstIdx);
                if (relIdx + static_cast<std::uint64_t>(td.drawTemplate.indexCount) >
                    static_cast<std::uint64_t>(sl.emittedIndexCount))
                {
                    return false;
                }
                if (td.drawTemplate.shadowIndexCount > 0u &&
                    (sl.arenaShadowIdxCount != td.drawTemplate.shadowIndexCount ||
                     sl.arenaShadowFirstIdx != td.drawTemplate.shadowFirstIndex))
                {
                    return false;
                }
            }
            return true;
        };
        bool retRebuiltTexKeyTable = false;
        auto isRetainedSlotUnchangedAndFull = [&](U32 cachedSlot, U64 expectedKey, U32 targetExt, bool isNorm) noexcept -> bool {
            if (expectedKey == 0u) return true;
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
            if (wi >= kDirectNativeWorldTexSlotCount) return false;
            if (stRetCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey) return false;
            if (!isNorm && stRetCheck.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)) return false;
            const U32 srcExt = stRetCheck.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
            return srcExt > 0u && srcExt >= targetExt;
        };
        auto computeTemplatePendingAndMinGoal = [&](
            const std::vector<RetainedSpatialGroupTemplateDraw>& tds,
            bool& outHasPendingTexSlot,
            U32& outMinTexturedGoalDim) noexcept {
            outHasPendingTexSlot = false;
            bool anyTexturedDraw = false;
            U32 minGoal = kDirectNativeWorldTexDim;
            for (const RetainedSpatialGroupTemplateDraw& td : tds)
            {
                const bool hasAnyTexKey =
                    (td.primaryKey != 0u) || (td.normalKey != 0u) || (td.ormKey != 0u) || (td.emissiveKey != 0u);
                if (hasAnyTexKey)
                {
                    anyTexturedDraw = true;
                    if (td.screenGoalDim < minGoal)
                    {
                        minGoal = td.screenGoalDim;
                    }
                    if (!outHasPendingTexSlot)
                    {
                        if (!isRetainedSlotUnchangedAndFull(td.drawTemplate.textureSlot, td.primaryKey, td.primTargetExt, false) ||
                            !isRetainedSlotUnchangedAndFull(td.drawTemplate.normalTextureSlot, td.normalKey, td.normTargetExt, true) ||
                            !isRetainedSlotUnchangedAndFull(td.drawTemplate.ormTextureSlot, td.ormKey, td.ormTargetExt, false) ||
                            !isRetainedSlotUnchangedAndFull(td.drawTemplate.emissiveTextureSlot, td.emissiveKey, td.emTargetExt, false))
                        {
                            outHasPendingTexSlot = true;
                        }
                    }
                }
            }
            outMinTexturedGoalDim = anyTexturedDraw ? minGoal : kDirectNativeWorldTexDim;
        };

        struct RetainedGoalUpgradeWork
        {
            LLSpatialGroup* sg = nullptr;
            const LLDrawInfo* info = nullptr;
            U32 curGoal = 0u;
            U32 oldScreenGoalDim = 0u;
            U32 roleMask = 0u;
            bool isPbrMatDraw = false;
            bool requiresPrimaryAlpha = false;
            bool isMultiTex = false;
            U32 subBatchCount = 0u;
            std::array<LLViewerTexture*, kMaxFastDrawSubBatches> subTexPtrs{};
            std::array<U32, kMaxFastDrawSubBatches> subCurSlots{};
            std::array<U32, kMaxFastDrawSubBatches> subOldExts{};
            LLViewerTexture* primaryTex = nullptr;
            U32 primCurSlot = 0u;
            U32 oldPrimTargetExt = 0u;
            LLViewerTexture* normalTex = nullptr;
            U32 normCurSlot = 0u;
            U32 oldNormTargetExt = 0u;
            LLViewerTexture* ormTex = nullptr;
            U32 ormCurSlot = 0u;
            U32 oldOrmTargetExt = 0u;
            LLViewerTexture* emissiveTex = nullptr;
            U32 emCurSlot = 0u;
            U32 oldEmTargetExt = 0u;
        };
        static thread_local std::vector<RetainedGoalUpgradeWork> sRetainedGoalUpgrades;
        sRetainedGoalUpgrades.clear();
        auto checkRetainedSlotStillFull = [&](U32 cachedSlot, U64 expectedKey, U32 targetExt, bool isNorm) noexcept -> bool {
            if (expectedKey == 0u) return true;
            U32 resolved = 0u;
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
            if (wi < kDirectNativeWorldTexSlotCount &&
                stRetCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == expectedKey &&
                (isNorm || stRetCheck.directPresentWorldTexFormat[wi] != static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)))
            {
                resolved = cachedSlot;
            }
            else
            {
                if (!retRebuiltTexKeyTable)
                {
                    sRoWorldTexKeyToSlot.rebuildIfNeeded(stRetCheck);
                    retRebuiltTexKeyTable = true;
                }
                resolved = sRoWorldTexKeyToSlot.findSrvSlot(stRetCheck, expectedKey, isNorm);
            }
            const U32 wiRes = firedodoWorldTexSrvSlotToPoolIdx(resolved);
            if (wiRes >= kDirectNativeWorldTexSlotCount) return false;
            const U32 srcExt = stRetCheck.directPresentWorldTexSrcExtentAtomic[wiRes].load(std::memory_order_acquire);
            return srcExt > 0u && srcExt >= targetExt;
        };
        auto doesRetGlowOverlap = [&](const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept -> bool {
            if (!vb) return false;
            const S32* headPtr = glowVbIntervalHeads.findPtr(vb);
            for (S32 idx = headPtr ? *headPtr : -1;
                 idx >= 0;
                 idx = glowVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
            {
                const auto& iv = glowVbIntervalNodes[static_cast<std::size_t>(idx)];
                if (vStart <= iv.vEnd && vEnd >= iv.vStart)
                {
                    return true;
                }
            }
            return false;
        };

        auto resolveRetainedSrvSlotInl = [&](U32 cachedSlot, U64 expectedKey, U32 fallbackSlot, bool isNorm) noexcept -> U32 {
            if (expectedKey == 0u)
            {
                return firedodoIsWorldTexSrvSlot(cachedSlot) ? fallbackSlot : cachedSlot;
            }
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
            if (wi < kDirectNativeWorldTexSlotCount &&
                stRetCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) == expectedKey &&
                (isNorm || stRetCheck.directPresentWorldTexFormat[wi] != static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)))
            {
                return cachedSlot;
            }
            if (!retRebuiltTexKeyTable)
            {
                sRoWorldTexKeyToSlot.rebuildIfNeeded(stRetCheck);
                retRebuiltTexKeyTable = true;
            }
            const U32 found = sRoWorldTexKeyToSlot.findSrvSlot(stRetCheck, expectedKey, isNorm);
            return (found != 0u) ? found : fallbackSlot;
        };
        auto queueGroupToRetain = [&](LLSpatialGroup* candSg) {
            if (sCandidateGroupsToRetain.size() >= maxCaptureCandidates || !candSg) return;
            if (!sRetainedGroupRejectCooldown.empty())
            {
                auto itRj = sRetainedGroupRejectCooldown.find(candSg);
                if (itRj != sRetainedGroupRejectCooldown.end() &&
                    itRj->second.arenaGen == sStaticArenaGeneration &&
                    itRj->second.drawMapBuckets == static_cast<U32>(candSg->mDrawMap.size()) &&
                    itRj->second.octreeElements == candSg->getElementCount() &&
                    frameNum < itRj->second.retryAfterFrame)
                {
                    return;
                }
            }
            bool hasPrimarySupportedPass = false;
            for (const auto& dmCand : candSg->mDrawMap)
            {
                if (!isSupportedRetainedVolumePass(dmCand.first))
                {
                    return;
                }
                if (!isAuxiliaryIgnoredRetainedPass(dmCand.first))
                {
                    if (!gPipeline.hasRenderType(dmCand.first))
                    {
                        return;
                    }
                    hasPrimarySupportedPass = true;
                }
            }
            if (!hasPrimarySupportedPass) return;
            sCandidateGroupsToRetain.push_back(candSg);
            for (const auto& dmCand : candSg->mDrawMap)
            {
                if (isAuxiliaryIgnoredRetainedPass(dmCand.first))
                {
                    continue;
                }
                for (const auto& candDiPtr : dmCand.second)
                {
                    if (candDiPtr)
                    {
                        sCandidateRetainDrawInfos.insert(candDiPtr.get());
                    }
                }
            }
        };

        {
            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
            if (sRetainedSpatialGroupCache.empty() && !sRetainedGroupTexMatCache.empty())
            {
                sRetainedGroupTexMatCache.clear();
            }
            else if (sRetainedGroupTexMatCache.size() > sRetainedSpatialGroupCache.size() + 64u)
            {
                for (auto itSide = sRetainedGroupTexMatCache.begin(); itSide != sRetainedGroupTexMatCache.end();)
                {
                    if (sRetainedSpatialGroupCache.find(itSide->first) == sRetainedSpatialGroupCache.end())
                    {
                        itSide = sRetainedGroupTexMatCache.erase(itSide);
                    }
                    else
                    {
                        ++itSide;
                    }
                }
            }
            if (!sInvalidatedSpatialGroupsSinceLastFrame.empty())
            {
                if (!sStep2bFastReplayCache.empty())
                {
                    (void)firedodoStep2bFastReplayEraseBySgs(
                        sStep2bFastReplayCache, sInvalidatedSpatialGroupsSinceLastFrame);
                }
                for (const LLSpatialGroup* lateInvSg : sInvalidatedSpatialGroupsSinceLastFrame)
                {
                    sLastFrameInvalidatedSpatialGroups.push_back(lateInvSg);
                    sRetainedSpatialGroupCache.erase(lateInvSg);
                    sRetainedGroupTexMatCache.erase(lateInvSg);
                    sRetainedGroupRejectCooldown.erase(lateInvSg);
                }
                sInvalidatedSpatialGroupsSinceLastFrame.clear();
            }
            if (!sPendingInvalidatedVboSerials.empty())
            {
                bool anyRetainedOrStep2bVboInv = false;
                for (const PendingInvalidatedVboSerial& lateInv : sPendingInvalidatedVboSerials)
                {
                    invalidateRiggedObjectFacesForVbo(lateInv.vboSerial);
                    auto itRV = sVboSerialToRetainedSgs.find(lateInv.vboSerial);
                    if (itRV != sVboSerialToRetainedSgs.end())
                    {
                        for (const LLSpatialGroup* sgPtr : itRV->second)
                        {
                            if (sRetainedSpatialGroupCache.erase(sgPtr) > 0u)
                            {
                                anyRetainedOrStep2bVboInv = true;
                            }
                            sRetainedGroupTexMatCache.erase(sgPtr);
                            sRetainedGroupRejectCooldown.erase(sgPtr);
                        }
                        if (lateInv.newEpochOrZero == 0u)
                        {
                            sVboSerialToRetainedSgs.erase(itRV);
                        }
                    }
                    if (!sVboSerialToSliceKeys.empty() && !staticVboSliceCache.empty())
                    {
                        auto itVs = sVboSerialToSliceKeys.find(lateInv.vboSerial);
                        if (itVs != sVboSerialToSliceKeys.end())
                        {
                            std::vector<std::uint64_t>& keysVec = itVs->second;
                            std::size_t keepWrite = 0u;
                            for (std::uint64_t sKey : keysVec)
                            {
                                auto itDead = staticVboSliceCache.find(sKey);
                                if (itDead == staticVboSliceCache.end())
                                {
                                    continue;
                                }
                                if (lateInv.newEpochOrZero == 0u || itDead->second.vboEpoch != lateInv.newEpochOrZero)
                                {
                                    if (itDead->second.arenaGeneration == sStaticArenaGeneration)
                                    {
                                        retireStaticArenaRawSpan(
                                            itDead->second.arenaBaseVert,
                                            itDead->second.vCount,
                                            itDead->second.arenaFirstIdx,
                                            itDead->second.emittedIndexCount,
                                            frameNum);
                                        if (itDead->second.arenaShadowIdxCount >= 3u)
                                        {
                                            retireStaticArenaRawSpan(
                                                -1,
                                                0u,
                                                itDead->second.arenaShadowFirstIdx,
                                                itDead->second.arenaShadowIdxCount,
                                                frameNum);
                                            itDead->second.arenaShadowFirstIdx = 0u;
                                            itDead->second.arenaShadowIdxCount = 0u;
                                        }
                                    }
                                    if (itDead->second.volumeObjKey64 != 0u)
                                    {
                                        firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(itDead->second.volumeObjKey64);
                                        firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(itDead->second.volumeObjKey64);
                                    }
                                    sSliceKeyToMultiLodMap.erase(itDead->first);
                                    retainSliceBuffersIfQueuedThisFrame(itDead->second);
                                    releaseStaticSliceHeapBytes(itDead->second);
                                    staticVboSliceCache.erase(itDead);
                                }
                                else
                                {
                                    keysVec[keepWrite++] = sKey;
                                }
                            }
                            if (lateInv.newEpochOrZero == 0u || keepWrite == 0u)
                            {
                                sVboSerialToSliceKeys.erase(itVs);
                            }
                            else
                            {
                                keysVec.resize(keepWrite);
                            }
                        }
                    }
                }
                if (!sStep2bFastReplayCache.empty())
                {
                    if (firedodoStep2bFastReplayEraseByVbos(
                            sStep2bFastReplayCache, sPendingInvalidatedVboSerials) > 0u)
                    {
                        anyRetainedOrStep2bVboInv = true;
                    }
                }
                if (anyRetainedOrStep2bVboInv)
                {
                    firedodo_step2a_cache::noteLateVboInvalidation();
                }
                retireInvalidatedRiggedVboSerials(sPendingInvalidatedVboSerials);
                sPendingInvalidatedVboSerials.clear();
            }
            const std::uint64_t curStep2aStaticArenaRetireSerial = sStaticArenaRetireSerial;
            const U64 curStep2aStaticArenaRetiredSig = firedodo_step2a_cache::makeStaticArenaRetiredSig(
                sStaticArenaDeadVerts,
                sStaticArenaDeadIndices,
                sStaticArenaRetiredVertSpans.size(),
                sStaticArenaRetiredIdxSpans.size());
            for (LLSpatialGroup* sg : finalGroups.visible)
            {
                noteFinalGroupVisit(FiredodoFinalWorldGroupsStage::Retained, true, sg);
                if (!sg || sg->isDead() || sg->isHUDGroup())
                {
                    continue;
                }
                if ((LLPipeline::sUseOcclusion && sg->isOcclusionState(LLSpatialGroup::OCCLUDED)) ||
                    (LLPipeline::RenderAutoHideSurfaceAreaLimit > 0.f &&
                     sg->mSurfaceArea > LLPipeline::RenderAutoHideSurfaceAreaLimit * llmax(sg->mObjectBoxSize, 10.f)))
                {
                    continue;
                }
                LLSpatialPartition* part = sg->getSpatialPartition();
                if (!part || part->mPartitionType != LLViewerRegion::PARTITION_VOLUME || part->asBridge() != nullptr)
                {
                    continue;
                }
                if (sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY |
                                 LLSpatialGroup::NEW_DRAWINFO) ||
                    sg->mDrawMap.empty())
                {
                    continue;
                }

                auto itRet = sRetainedSpatialGroupCache.find(sg);
                if (itRet == sRetainedSpatialGroupCache.end() ||
                    itRet->second.arenaGeneration != sStaticArenaGeneration)
                {
                    if (itRet != sRetainedSpatialGroupCache.end())
                    {
                        sRetainedSpatialGroupCache.erase(itRet);
                        sRetainedGroupTexMatCache.erase(sg);
                    }
                    queueGroupToRetain(sg);
                    continue;
                }

                RetainedSpatialGroupCacheEntry& entry = itRet->second;
                bool groupValid = !entry.draws.empty() && !entry.templateDraws.empty() &&
                    retainedDrawablesAreCurrent(sg, entry);
                const std::size_t prevUpgradeCount = sRetainedGoalUpgrades.size();

                float groupDistSq = sg->mDistance * sg->mDistance;
                if (const LLVector4a* gb = sg->getBounds())
                {
                    const F32* bc = gb[0].getF32ptr();
                    if (bc && std::isfinite(bc[0]) && std::isfinite(bc[1]) && std::isfinite(bc[2]))
                    {
                        const float gdx = bc[0] - camOriginArr[0];
                        const float gdy = bc[1] - camOriginArr[1];
                        const float gdz = bc[2] - camOriginArr[2];
                        groupDistSq = gdx * gdx + gdy * gdy + gdz * gdz;
                    }
                }

                const U32 liveDrawMapBuckets = static_cast<U32>(sg->mDrawMap.size());
                const U32 liveOctreeElements = sg->getElementCount();
                bool groupHasHiddenIntervals = false;
                bool groupHasGlowIntervals = false;
                if (groupValid && entry.epochSnap.valid &&
                    (frameHasHiddenIntervals || frameHasGlowIntervals || entry.hasAnyExpectedGlowOverlap))
                {
                    bool anyGroupVbHasHidden = false;
                    bool anyGroupVbHasGlow = false;
                    if (!entry.uniqueVbs.empty())
                    {
                        for (const RetainedUniqueVbRef& uvb : entry.uniqueVbs)
                        {
                            if (!uvb.vb) continue;
                            if (frameHasHiddenIntervals && !anyGroupVbHasHidden &&
                                hiddenVbIntervalHeads.findPtr(uvb.vb) != nullptr)
                            {
                                anyGroupVbHasHidden = true;
                            }
                            if (frameHasGlowIntervals && !anyGroupVbHasGlow &&
                                glowVbIntervalHeads.findPtr(uvb.vb) != nullptr)
                            {
                                anyGroupVbHasGlow = true;
                            }
                            if ((!frameHasHiddenIntervals || anyGroupVbHasHidden) &&
                                (!frameHasGlowIntervals || anyGroupVbHasGlow))
                            {
                                break;
                            }
                        }
                    }
                    else
                    {
                        anyGroupVbHasHidden = frameHasHiddenIntervals;
                        anyGroupVbHasGlow = frameHasGlowIntervals;
                    }
                    if (anyGroupVbHasHidden || anyGroupVbHasGlow || entry.hasAnyExpectedGlowOverlap)
                    {
                        for (const RetainedSpatialGroupDrawEntry& rd : entry.draws)
                        {
                            if (!groupHasHiddenIntervals && anyGroupVbHasHidden &&
                                doesVbRangeOverlapHidden(rd.vb, rd.vStart, rd.vEnd))
                            {
                                groupHasHiddenIntervals = true;
                            }
                            if (!groupHasGlowIntervals && (anyGroupVbHasGlow || rd.expectedGlowOverlap))
                            {
                                const bool liveGlowOverlap = anyGroupVbHasGlow &&
                                    doesRetGlowOverlap(rd.vb, rd.vStart, rd.vEnd);
                                if (liveGlowOverlap != rd.expectedGlowOverlap)
                                {
                                    groupHasGlowIntervals = true;
                                }
                            }
                            if ((groupHasHiddenIntervals || !anyGroupVbHasHidden) &&
                                (groupHasGlowIntervals || (!anyGroupVbHasGlow && !entry.hasAnyExpectedGlowOverlap)))
                            {
                                break;
                            }
                        }
                    }
                }
                const bool texCommitChanged =
                    (entry.epochSnap.worldTexCommitEpoch != curRetWorldTexCommitEpoch);
                const bool texEvictionChanged =
                    (entry.epochSnap.worldTexEvictionEpoch != curWorldTexEvictionEpoch);
                const bool hasPendingSlotOrGoal =
                    entry.epochSnap.hasPendingTextureSlot || entry.epochSnap.hasPendingGoalUpgrade;
                bool groupTexSlotChanged = false;
                const bool needGroupTexVerify =
                    groupValid &&
                    entry.epochSnap.valid &&
                    !groupHasHiddenIntervals &&
                    !groupHasGlowIntervals &&
                    ((texCommitChanged && !hasPendingSlotOrGoal) || texEvictionChanged);
                if (needGroupTexVerify)
                {
                    if (!hasPendingSlotOrGoal)
                    {
                        for (const RetainedSpatialGroupUniqueTexRef& ut : entry.uniqueTexRefs)
                        {
                            if (!isRetainedSlotUnchangedAndFull(ut.srvSlot, ut.key, ut.targetExt, ut.isNormal))
                            {
                                groupTexSlotChanged = true;
                                break;
                            }
                        }
                    }
                    else
                    {
                        auto isResidentSlotStillValid = [&](U32 cachedSlot, U64 expectedKey, bool isNorm) noexcept -> bool {
                            if (expectedKey == 0u || !firedodoIsWorldTexSrvSlot(cachedSlot))
                            {
                                return true;
                            }
                            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                            if (wi >= kDirectNativeWorldTexSlotCount) return false;
                            if (stRetCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey) return false;
                            if (!isNorm && stRetCheck.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)) return false;
                            return true;
                        };
                        for (const RetainedSpatialGroupUniqueTexRef& ut : entry.uniqueTexRefs)
                        {
                            if (!isResidentSlotStillValid(ut.srvSlot, ut.key, ut.isNormal))
                            {
                                groupTexSlotChanged = true;
                                break;
                            }
                        }
                    }
                    groupTexSlotChanged = groupTexSlotChanged || entry.solidTextureShowsHole();
                }
                const firedodo_step2a_cache::RetainedGroupEpochLiveState liveEpoch{
                    sStaticArenaGeneration,
                    curRetWorldTexCommitEpoch,
                    sOwnerTableGeneration,
                    curLiveGltfEpoch,
                    curWorldMediaKey64,
                    0u,
                    liveDrawMapBuckets,
                    liveOctreeElements,
                    frameNum,
                    groupHasHiddenIntervals,
                    groupHasGlowIntervals,
                    entry.hasAnyGltfOrLegacyMat,
                    curWorldTexEvictionEpoch,
                    groupDistSq,
                    kDirectNativeWorldTexDim,
                    groupTexSlotChanged};
                const U32 groupFastEpochCadence =
                    48u + (static_cast<U32>(reinterpret_cast<std::uintptr_t>(sg) >> 6u) & 15u);
                const bool step2aStaticArenaRetiredChanged =
                    (entry.validatedStaticArenaRetireSerial != curStep2aStaticArenaRetireSerial) ||
                    (entry.validatedStaticArenaRetiredSig != curStep2aStaticArenaRetiredSig);
                const bool step2aGlobalVboOrArenaChanged =
                    (entry.validatedGlobalVboEpoch != curStep2aGlobalVboEpoch) ||
                    step2aStaticArenaRetiredChanged;
                const bool useFastEpochPath = groupValid &&
                    (entry.cachedRenderTypeMask == curRetainedRenderTypeMask) &&
                    firedodo_step2a_cache::canUseRetainedGroupEpochFastPath(entry.epochSnap, liveEpoch, groupFastEpochCadence);

                if (useFastEpochPath)
                {
                    if (groupValid && step2aGlobalVboOrArenaChanged && !entry.uniqueVbs.empty())
                    {
                        for (const RetainedUniqueVbRef& uvb : entry.uniqueVbs)
                        {
                            uint64_t liveVbSerial = 0u;
                            uint32_t liveVbEpoch = 0u;
                            queryVboSerialAndEpochCached(uvb.vb, liveVbSerial, liveVbEpoch);
                            if (liveVbSerial != uvb.vboSerial || liveVbEpoch != uvb.vboEpoch)
                            {
                                groupValid = false;
                                break;
                            }
                        }
                    }
                    if (groupValid)
                    {
                        RetainedGroupTexMatSideEntry* fastTexMatSide = nullptr;
                        for (std::size_t rdIdx = 0u; rdIdx < entry.draws.size(); ++rdIdx)
                        {
                            const RetainedSpatialGroupDrawEntry& rd = entry.draws[rdIdx];
                            LLDrawInfo* di = rd.info;
                            if (!di ||
                                di->mVertexBuffer.get() != rd.vb ||
                                di->mModelMatrix != entry.expectedModelMat ||
                                di->mSkinInfo.notNull() ||
                                di->mAvatar.notNull() ||
                                di->mStart != rd.vStart ||
                                di->mEnd != rd.vEnd ||
                                di->mOffset != rd.iOffset ||
                                ((static_cast<U32>(di->mCount) / 3u) * 3u) != rd.trimmedICount ||
                                di->mGLTFMaterial.get() != rd.expectedGltfMat ||
                                di->mMaterial.get() != rd.expectedLegacyMat ||
                                di->mBump != rd.expectedBump ||
                                di->mShiny != rd.expectedShiny ||
                                di->mFullbright != rd.expectedFullbright ||
                                di->mHasGlow != rd.expectedHasGlow ||
                                static_cast<std::uint8_t>(di->mBlendFuncSrc) != rd.expectedBlendFuncSrc ||
                                static_cast<std::uint8_t>(di->mBlendFuncDst) != rd.expectedBlendFuncDst ||
                                di->mAlphaMaskCutoff != rd.expectedAlphaMaskCutoff)
                            {
                                groupValid = false;
                                break;
                            }
                            if (di->mTextureMatrix != nullptr)
                            {
                                if (!fastTexMatSide)
                                {
                                    fastTexMatSide = &getOrInitRetainedTexMatSide(sg, entry);
                                    if (fastTexMatSide->drawHints.size() != entry.draws.size())
                                    {
                                        fastTexMatSide->drawHints.assign(entry.draws.size(), {0xFFFFFFFFu, -1});
                                    }
                                }
                                auto& dHint = fastTexMatSide->drawHints[rdIdx];
                                if (!isRetainedTexMatAliveHinted(
                                        entry.drawableStamps, di->mTextureMatrix, dHint.first, dHint.second))
                                {
                                    groupValid = false;
                                    break;
                                }
                            }
                            const LLViewerTexture* fastPrimTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mBaseColorTexture.get()
                                : (di->mTexture.get()
                                       ? di->mTexture.get()
                                       : (!di->mTextureList.empty() ? di->mTextureList[0].get() : nullptr));
                            const LLViewerTexture* fastNormTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mNormalTexture.get()
                                : di->mNormalMap.get();
                            const LLViewerTexture* fastOrmTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mMetallicRoughnessTexture.get()
                                : di->mSpecularMap.get();
                            const LLViewerTexture* fastEmTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mEmissiveTexture.get()
                                : nullptr;
                            if (fastPrimTex != rd.expectedPrimTex ||
                                fastNormTex != rd.expectedNormTex ||
                                fastOrmTex != rd.expectedOrmTex ||
                                fastEmTex != rd.expectedEmTex)
                            {
                                groupValid = false;
                                break;
                            }
                            if (step2aGlobalVboOrArenaChanged || di->mTextureList.size() > 1u)
                            {
                                if (step2aGlobalVboOrArenaChanged && entry.uniqueVbs.empty())
                                {
                                    uint64_t liveVbSerial = 0u;
                                    uint32_t liveVbEpoch = 0u;
                                    queryVboSerialAndEpochCached(rd.vb, liveVbSerial, liveVbEpoch);
                                    if (liveVbSerial != rd.vboSerial || liveVbEpoch != rd.vboEpoch)
                                    {
                                        groupValid = false;
                                        break;
                                    }
                                }
                                if (step2aStaticArenaRetiredChanged || di->mTextureList.size() > 1u)
                                {
                                    const FastDrawInfoSliceDesc* desc = findFastDrawInfoDescLockFree(di);
                                    if (!staticArenaDescIsLive(desc) ||
                                        desc->warmupPending ||
                                        desc->arenaGeneration != sStaticArenaGeneration ||
                                        desc->vb != rd.vb ||
                                        desc->vboSerial != rd.vboSerial ||
                                        desc->vboEpoch != rd.vboEpoch)
                                    {
                                        groupValid = false;
                                        break;
                                    }
                                    if (di->mTextureList.size() > 1u && desc->hasMultiTexSubBatches)
                                    {
                                        if (di->mTextureList.size() > 32u ||
                                            static_cast<U32>(di->mTextureList.size()) != desc->numTextureListExpected ||
                                            desc->subBatchCount == 0u ||
                                            desc->subBatchCount > kMaxFastDrawSubBatches)
                                        {
                                            groupValid = false;
                                            break;
                                        }
                                        for (U32 si = 0u; si < desc->subBatchCount; ++si)
                                        {
                                            const FastDrawSubBatchDesc& fsub = desc->subBatches[si];
                                            const LLViewerTexture* subTex = (fsub.textureListIndex < di->mTextureList.size())
                                                ? di->mTextureList[fsub.textureListIndex].get()
                                                : nullptr;
                                            if (!subTex) subTex = fastPrimTex;
                                            if (subTex != fsub.texPtr)
                                            {
                                                groupValid = false;
                                                break;
                                            }
                                        }
                                        if (!groupValid) break;
                                    }
                                }
                            }
                            if (rd.hasMatStateHash)
                            {
                                if (di->mGLTFMaterial.notNull() &&
                                    firedodoIsFailedFetchedGltfMaterial(di->mGLTFMaterial.get()))
                                {
                                    bumpLiveGltfMatMutationEpoch();
                                    groupValid = false;
                                    break;
                                }
                                // Always validate live material scalar/state hash on draws that carry
                                // a glTF/legacy material (uses per-frame 2048-slot sMainMatHashCache)
                                // so in-place LLFetchedGLTFMaterial scalar edits invalidate on Frame 1.
                                if (computeFastDrawMatStateHash(di) != rd.gltfStateHash)
                                {
                                    if (di->mGLTFMaterial.notNull())
                                    {
                                        bumpLiveGltfMatMutationEpoch();
                                    }
                                    groupValid = false;
                                    break;
                                }
                            }
                        }
                    }
                    if (groupValid && step2aStaticArenaRetiredChanged && !retainedGroupTemplateDrawsAreLive(entry))
                    {
                        groupValid = false;
                    }
                    if (groupValid)
                    {
                        entry.validatedGlobalVboEpoch = curStep2aGlobalVboEpoch;
                        entry.validatedStaticArenaRetireSerial = curStep2aStaticArenaRetireSerial;
                        entry.validatedStaticArenaRetiredSig = curStep2aStaticArenaRetiredSig;
                        if (needGroupTexVerify)
                        {
                            if (!hasPendingSlotOrGoal)
                            {
                                entry.cachedTexCommitEpoch = curRetWorldTexCommitEpoch;
                                entry.epochSnap.worldTexCommitEpoch = curRetWorldTexCommitEpoch;
                            }
                            entry.epochSnap.worldTexEvictionEpoch = curWorldTexEvictionEpoch;
                        }
                        ++frameRetainedFastEpochHits;
                    }
                }
                else
                {
                    bool groupHitGlobalUpgradeCap = false;
                    std::size_t actualDrawCount = 0u;
                    if (groupValid)
                    {
                        for (const auto& dmPair : sg->mDrawMap)
                        {
                            if (!isSupportedRetainedVolumePass(dmPair.first))
                            {
                                groupValid = false;
                                break;
                            }
                            if (isAuxiliaryIgnoredRetainedPass(dmPair.first))
                            {
                                continue;
                            }
                            if (!gPipeline.hasRenderType(dmPair.first))
                            {
                                groupValid = false;
                                break;
                            }
                            actualDrawCount += dmPair.second.size();
                        }
                        if (actualDrawCount != entry.expectedNonAlphaDrawCount ||
                            actualDrawCount != entry.draws.size())
                        {
                            groupValid = false;
                        }
                    }

                    if (groupValid)
                    {
                        bool queuedGroupUpgrade = false;
                        bool hitGlobalUpgradeCap = false;
                        U32 maxQueuedGoalThisGroup = entry.highestQueuedGoalDim;
                        const bool groupCanQueueUpgradeNow =
                            (frameNum >= entry.lastGoalUpgradeFrame + 8u);
                        RetainedGroupTexMatSideEntry* slowTexMatSide = nullptr;
                        for (std::size_t rdIdx = 0u; rdIdx < entry.draws.size(); ++rdIdx)
                        {
                            const RetainedSpatialGroupDrawEntry& rd = entry.draws[rdIdx];
                            LLDrawInfo* di = rd.info;
                            if (!di ||
                                di->mVertexBuffer.get() != rd.vb ||
                                di->mModelMatrix != entry.expectedModelMat ||
                                di->mSkinInfo.notNull() ||
                                di->mAvatar.notNull() ||
                                di->mStart != rd.vStart ||
                                di->mEnd != rd.vEnd ||
                                di->mOffset != rd.iOffset ||
                                ((static_cast<U32>(di->mCount) / 3u) * 3u) != rd.trimmedICount ||
                                doesVbRangeOverlapHidden(rd.vb, rd.vStart, rd.vEnd) ||
                                sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(di, 0u, 0u) != 0u)
                            {
                                groupValid = false;
                                break;
                            }
                            if (di->mTextureMatrix != nullptr)
                            {
                                if (!slowTexMatSide)
                                {
                                    slowTexMatSide = &getOrInitRetainedTexMatSide(sg, entry);
                                    if (slowTexMatSide->drawHints.size() != entry.draws.size())
                                    {
                                        slowTexMatSide->drawHints.assign(entry.draws.size(), {0xFFFFFFFFu, -1});
                                    }
                                }
                                auto& dHint = slowTexMatSide->drawHints[rdIdx];
                                if (!isRetainedTexMatAliveHinted(
                                        entry.drawableStamps, di->mTextureMatrix, dHint.first, dHint.second))
                                {
                                    groupValid = false;
                                    break;
                                }
                            }
                            if (step2aGlobalVboOrArenaChanged)
                            {
                                uint64_t liveVbSerial = 0u;
                                uint32_t liveVbEpoch = 0u;
                                queryVboSerialAndEpochCached(rd.vb, liveVbSerial, liveVbEpoch);
                                if (liveVbSerial != rd.vboSerial || liveVbEpoch != rd.vboEpoch)
                                {
                                    groupValid = false;
                                    break;
                                }
                            }
                            const FastDrawInfoSliceDesc* desc = findFastDrawInfoDescLockFree(di);
                            if (!staticArenaDescIsLive(desc) ||
                                desc->warmupPending ||
                                desc->arenaGeneration != sStaticArenaGeneration ||
                                desc->vb != rd.vb ||
                                desc->vboSerial != rd.vboSerial ||
                                desc->vboEpoch != rd.vboEpoch ||
                                desc->vStart != rd.vStart ||
                                desc->vEnd != rd.vEnd ||
                                desc->iOffset != rd.iOffset ||
                                desc->iCount != rd.trimmedICount ||
                                desc->passDrawMode != rd.passDrawMode ||
                                desc->passPoolType != rd.passPoolType ||
                                desc->gltfMatPtr != di->mGLTFMaterial.get() ||
                                desc->legacyMatPtr != di->mMaterial.get() ||
                                desc->bump != di->mBump ||
                                desc->shiny != di->mShiny ||
                                desc->fullbright != di->mFullbright ||
                                desc->hasGlow != (di->mHasGlow || doesRetGlowOverlap(rd.vb, rd.vStart, rd.vEnd)) ||
                                desc->blendFuncSrc != static_cast<std::uint8_t>(di->mBlendFuncSrc) ||
                                desc->blendFuncDst != static_cast<std::uint8_t>(di->mBlendFuncDst) ||
                                desc->infoAlphaMaskCutoff != di->mAlphaMaskCutoff)
                            {
                                groupValid = false;
                                break;
                            }
                            LLViewerTexture* curPrimTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mBaseColorTexture.get()
                                : (di->mTexture.get()
                                       ? di->mTexture.get()
                                       : (!di->mTextureList.empty() ? di->mTextureList[0].get() : nullptr));
                            LLViewerTexture* curNormTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mNormalTexture.get()
                                : di->mNormalMap.get();
                            LLViewerTexture* curOrmTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mMetallicRoughnessTexture.get()
                                : di->mSpecularMap.get();
                            LLViewerTexture* curEmTex = di->mGLTFMaterial.notNull()
                                ? di->mGLTFMaterial->mEmissiveTexture.get()
                                : nullptr;
                            if ((di->mGLTFMaterial.notNull() && firedodoIsFailedFetchedGltfMaterial(di->mGLTFMaterial.get())) ||
                                curPrimTex != desc->primaryTexPtr ||
                                curNormTex != desc->normalTexPtr ||
                                curOrmTex != desc->ormTexPtr ||
                                curEmTex != desc->emissiveTexPtr ||
                                isSelectedWorldMedia(curPrimTex))
                            {
                                groupValid = false;
                                break;
                            }
                            if ((di->mGLTFMaterial.notNull() || di->mMaterial.notNull()) &&
                                computeFastDrawMatStateHash(di) != desc->gltfStateHash)
                            {
                                if (di->mGLTFMaterial.notNull())
                                {
                                    bumpLiveGltfMatMutationEpoch();
                                }
                                groupValid = false;
                                break;
                            }
                            const bool drawMaskOrFol =
                                (rd.passType == LLRenderPass::PASS_ALPHA_MASK ||
                                 rd.passType == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK ||
                                 rd.passDrawMode == 1u ||
                                 desc->canAutoPromoteMask);
                            const U32 curGoal = computeScreenCoverageGoalDim(
                                groupDistSq, std::max(0.15f, desc->worldRadius), kDirectNativeWorldTexDim, drawMaskOrFol, false);
                            firedodo_step2a_cache::RetainedScreenGoalDecision goalDec{};
                            if (desc->hasMultiTexSubBatches)
                            {
                                if (di->mTextureList.size() > 32u ||
                                    static_cast<U32>(di->mTextureList.size()) != desc->numTextureListExpected ||
                                    desc->subBatchCount == 0u ||
                                    desc->subBatchCount > kMaxFastDrawSubBatches)
                                {
                                    groupValid = false;
                                    break;
                                }
                                std::array<std::uint64_t, kMaxFastDrawSubBatches> subKeys{};
                                std::array<std::uint32_t, kMaxFastDrawSubBatches> subExts{};
                                for (U32 si = 0u; si < desc->subBatchCount; ++si)
                                {
                                    const FastDrawSubBatchDesc& fsub = desc->subBatches[si];
                                    LLViewerTexture* subTex = (fsub.textureListIndex < di->mTextureList.size())
                                        ? di->mTextureList[fsub.textureListIndex].get()
                                        : nullptr;
                                    if (!subTex) subTex = curPrimTex;
                                    if (subTex != fsub.texPtr || isSelectedWorldMedia(subTex))
                                    {
                                        groupValid = false;
                                        break;
                                    }
                                    subKeys[si] = fsub.texKey;
                                    subExts[si] = fsub.texTargetExt;
                                }
                                if (!groupValid) break;
                                goalDec = firedodo_step2a_cache::evaluateRetainedMultiSubScreenGoalEscalation(
                                    curGoal,
                                    desc->screenGoalDim,
                                    subKeys.data(),
                                    subExts.data(),
                                    desc->subBatchCount,
                                    desc->normalKey,
                                    desc->normalTargetExt,
                                    desc->ormKey,
                                    desc->ormTargetExt,
                                    desc->emissiveKey,
                                    desc->emissiveTargetExt);
                            }
                            else
                            {
                                goalDec = firedodo_step2a_cache::evaluateRetainedScreenGoalEscalation(
                                    curGoal,
                                    desc->screenGoalDim,
                                    desc->texKey,
                                    desc->texTargetExt,
                                    desc->normalKey,
                                    desc->normalTargetExt,
                                    desc->ormKey,
                                    desc->ormTargetExt,
                                    desc->emissiveKey,
                                    desc->emissiveTargetExt);
                            }
                            if (goalDec.needsTextureUpgrade)
                            {
                                // Decouple screenGoalDim escalation from geometry-packet cache eviction:
                                // keep the spatial group retained and upgrade texture demand asynchronously.
                                ++frameRetainedGoalKept;
                                for (RetainedSpatialGroupTemplateDraw& td : entry.templateDraws)
                                {
                                    if (td.info == di)
                                    {
                                        td.screenGoalDim = std::max(td.screenGoalDim, goalDec.nextScreenGoalDim);
                                        td.primaryMinVsize = std::max(td.primaryMinVsize, goalDec.nextMinVsize);
                                        td.secondaryMinVsize = std::max(td.secondaryMinVsize, goalDec.nextMinVsize);
                                    }
                                }
                                if (curGoal > entry.highestQueuedGoalDim || groupCanQueueUpgradeNow)
                                {
                                    if (sRetainedGoalUpgrades.size() < 64u)
                                    {
                                        RetainedGoalUpgradeWork work{};
                                        work.sg = sg;
                                        work.info = di;
                                        work.curGoal = curGoal;
                                        work.oldScreenGoalDim = desc->screenGoalDim;
                                        work.roleMask = goalDec.upgradedRoleMask;
                                        work.isPbrMatDraw = desc->isPbrMatDraw;
                                        work.requiresPrimaryAlpha =
                                            desc->requiresPrimaryAlpha || desc->canPromoteBlinnAlpha || desc->canAutoPromoteMask;
                                        work.isMultiTex = desc->hasMultiTexSubBatches;
                                        work.subBatchCount = desc->subBatchCount;
                                        if (desc->hasMultiTexSubBatches)
                                        {
                                            for (U32 si = 0u; si < desc->subBatchCount && si < kMaxFastDrawSubBatches; ++si)
                                            {
                                                work.subTexPtrs[si] = const_cast<LLViewerTexture*>(desc->subBatches[si].texPtr);
                                                work.subCurSlots[si] = desc->subBatches[si].texSlot;
                                                work.subOldExts[si] = desc->subBatches[si].texTargetExt;
                                            }
                                        }
                                        work.primaryTex = curPrimTex;
                                        work.primCurSlot = desc->texSlot;
                                        work.oldPrimTargetExt = desc->texTargetExt;
                                        work.normalTex = curNormTex;
                                        work.normCurSlot = desc->normalSlot;
                                        work.oldNormTargetExt = desc->normalTargetExt;
                                        work.ormTex = curOrmTex;
                                        work.ormCurSlot = desc->ormSlot;
                                        work.oldOrmTargetExt = desc->ormTargetExt;
                                        work.emissiveTex = curEmTex;
                                        work.emCurSlot = desc->emissiveSlot;
                                        work.oldEmTargetExt = desc->emissiveTargetExt;
                                        sRetainedGoalUpgrades.push_back(work);
                                        queuedGroupUpgrade = true;
                                        maxQueuedGoalThisGroup = std::max(maxQueuedGoalThisGroup, curGoal);
                                    }
                                    else
                                    {
                                        hitGlobalUpgradeCap = true;
                                        groupHitGlobalUpgradeCap = true;
                                    }
                                }
                                else
                                {
                                    groupHitGlobalUpgradeCap = true;
                                }
                            }
                        }
                        if (groupValid && queuedGroupUpgrade && !hitGlobalUpgradeCap)
                        {
                            entry.lastGoalUpgradeFrame = frameNum;
                            entry.highestQueuedGoalDim = maxQueuedGoalThisGroup;
                        }
                    }

                    if (groupValid &&
                        (entry.cachedTexCommitEpoch != curRetWorldTexCommitEpoch ||
                         groupTexSlotChanged ||
                         ((groupHasHiddenIntervals || groupHasGlowIntervals) && texEvictionChanged)))
                    {
                        // Patch template SRV slots in-place when world texture epoch changes without evicting the group.
                        for (RetainedSpatialGroupTemplateDraw& td : entry.templateDraws)
                        {
                            const U32 primFb = (td.isPbrMatDraw && td.primaryTex == nullptr) ? 0u : 2u;
                            const U32 newPrim = (td.primaryKey != 0u)
                                ? resolveRetainedSrvSlotInl(td.drawTemplate.textureSlot, td.primaryKey, primFb, false)
                                : td.drawTemplate.textureSlot;
                            const U32 newNorm = (td.normalKey != 0u)
                                ? resolveRetainedSrvSlotInl(td.drawTemplate.normalTextureSlot, td.normalKey, 0u, true)
                                : td.drawTemplate.normalTextureSlot;
                            const U32 newOrm = (td.ormKey != 0u)
                                ? resolveRetainedSrvSlotInl(td.drawTemplate.ormTextureSlot, td.ormKey, 0u, false)
                                : td.drawTemplate.ormTextureSlot;
                            const U32 newEm = (td.emissiveKey != 0u)
                                ? resolveRetainedSrvSlotInl(td.drawTemplate.emissiveTextureSlot, td.emissiveKey, 0u, false)
                                : td.drawTemplate.emissiveTextureSlot;
                            const bool maskOrAlphaMissing =
                                td.primaryKey != 0u && (newPrim == 2u || newPrim == 0u) &&
                                (td.drawTemplate.pipelineKind == 1u || td.drawTemplate.pipelineKind == 2u);
                            const bool primPromotedFromFallbackNeedsAlphaEval =
                                td.primaryKey != 0u &&
                                !firedodoIsWorldTexSrvSlot(td.drawTemplate.textureSlot) &&
                                firedodoIsWorldTexSrvSlot(newPrim) &&
                                (td.canAutoPromoteMask || td.canPromoteBlinnAlpha || td.canDemoteOpaqueBc1Alpha);
                            auto isPatchedSlotUsable = [&](U32 oldSlot, U32 newSlot, U64 key, bool isNorm) noexcept -> bool {
                                if (key == 0u) return true;
                                if (firedodoIsWorldTexSrvSlot(newSlot))
                                {
                                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(newSlot);
                                    if (wi >= kDirectNativeWorldTexSlotCount) return false;
                                    if (stRetCheck.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != key) return false;
                                    if (!isNorm && stRetCheck.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)) return false;
                                    return stRetCheck.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire) > 0u;
                                }
                                return !firedodoIsWorldTexSrvSlot(oldSlot);
                            };
                            if (maskOrAlphaMissing ||
                                primPromotedFromFallbackNeedsAlphaEval ||
                                !isPatchedSlotUsable(td.drawTemplate.textureSlot, newPrim, td.primaryKey, false) ||
                                !isPatchedSlotUsable(td.drawTemplate.normalTextureSlot, newNorm, td.normalKey, true) ||
                                !isPatchedSlotUsable(td.drawTemplate.ormTextureSlot, newOrm, td.ormKey, false) ||
                                !isPatchedSlotUsable(td.drawTemplate.emissiveTextureSlot, newEm, td.emissiveKey, false))
                            {
                                groupValid = false;
                                break;
                            }
                            td.drawTemplate.textureSlot = newPrim;
                            td.drawTemplate.normalTextureSlot = newNorm;
                            td.drawTemplate.ormTextureSlot = newOrm;
                            td.drawTemplate.emissiveTextureSlot = newEm;
                            td.drawTemplate.materialFlags &= ~(1u | 2u | 4u | 8u);
                            if (newNorm != 0u) td.drawTemplate.materialFlags |= 1u;
                            if (td.isPbrMatDraw)
                            {
                                if (newOrm != 0u) td.drawTemplate.materialFlags |= 2u;
                                if (newEm != 0u) td.drawTemplate.materialFlags |= 4u;
                            }
                            else if (newOrm != 0u)
                            {
                                td.drawTemplate.materialFlags |= 8u;
                            }
                        }
                        if (groupValid)
                        {
                            // A draw that has turned out to have holes gets its own kind back when the group is made anew.
                            entry.noteSolidTextures();
                            groupValid = !entry.solidTextureShowsHole();
                        }
                        if (groupValid)
                        {
                            for (RetainedSpatialGroupUniqueTexRef& ut : entry.uniqueTexRefs)
                            {
                                if (ut.key != 0u)
                                {
                                    ut.srvSlot = resolveRetainedSrvSlotInl(ut.srvSlot, ut.key, ut.srvSlot, ut.isNormal);
                                }
                            }
                            entry.cachedTexCommitEpoch = curRetWorldTexCommitEpoch;
                        }
                    }

                    if (groupValid && !retainedGroupTemplateDrawsAreLive(entry))
                    {
                        groupValid = false;
                    }
                    if (groupValid)
                    {
                        entry.validatedGlobalVboEpoch = curStep2aGlobalVboEpoch;
                        entry.validatedStaticArenaRetireSerial = curStep2aStaticArenaRetireSerial;
                        entry.validatedStaticArenaRetiredSig = curStep2aStaticArenaRetiredSig;
                        bool anyExpGlowOverlap = false;
                        for (RetainedSpatialGroupDrawEntry& rdGlow : entry.draws)
                        {
                            rdGlow.expectedGlowOverlap = frameHasGlowIntervals &&
                                doesRetGlowOverlap(rdGlow.vb, rdGlow.vStart, rdGlow.vEnd);
                            if (rdGlow.expectedGlowOverlap)
                            {
                                anyExpGlowOverlap = true;
                            }
                        }
                        entry.hasAnyExpectedGlowOverlap = anyExpGlowOverlap;
                        bool groupHasPendingTexSlot = false;
                        U32 groupMinTexturedGoalDim = kDirectNativeWorldTexDim;
                        computeTemplatePendingAndMinGoal(
                            entry.templateDraws, groupHasPendingTexSlot, groupMinTexturedGoalDim);
                        entry.cachedRenderTypeMask = curRetainedRenderTypeMask;
                        entry.epochSnap.arenaGeneration = sStaticArenaGeneration;
                        entry.epochSnap.worldTexCommitEpoch = entry.cachedTexCommitEpoch;
                        entry.epochSnap.ownerTableGeneration = sOwnerTableGeneration;
                        entry.epochSnap.gltfMatMutationEpoch = curLiveGltfEpoch;
                        entry.epochSnap.worldMediaKey = curWorldMediaKey64;
                        entry.epochSnap.failedGltfCount = 0u;
                        entry.epochSnap.expectedDrawMapBuckets = liveDrawMapBuckets;
                        entry.epochSnap.expectedOctreeElements = liveOctreeElements;
                        entry.epochSnap.lastFullValidationFrame = frameNum;
                        entry.epochSnap.valid = true;
                        entry.epochSnap.worldTexEvictionEpoch = curWorldTexEvictionEpoch;
                        entry.epochSnap.lastValidatedGroupDistSq = groupDistSq;
                        entry.epochSnap.maxTemplateScreenGoalDim = groupMinTexturedGoalDim;
                        entry.epochSnap.hasAttachmentOwnedFaces = false;
                        entry.epochSnap.hasPendingTextureSlot = groupHasPendingTexSlot;
                        entry.epochSnap.hasPendingGoalUpgrade = groupHitGlobalUpgradeCap;
                    }
                }

                if (!groupValid)
                {
                    sRetainedGoalUpgrades.resize(prevUpgradeCount);
                    sRetainedSpatialGroupCache.erase(itRet);
                    sRetainedGroupTexMatCache.erase(sg);
                    queueGroupToRetain(sg);
                    continue;
                }

                entry.lastUsedFrame = frameNum;
                for (const RetainedSpatialGroupDrawEntry& rd : entry.draws)
                {
                    sRetainedHandledDrawInfos.insert(rd.info);
                }
                if (!sRetainedStampedGroupsThisFrame.contains(sg))
                {
                    sRetainedStampedGroupsThisFrame.insert(sg);
                    sRetainedStampedGroupListThisFrame.push_back(sg);
                    ++frameRetainedStampedGroupsCount;
                    frameRetainedStampedGroupsHash ^= firedodo_step2a_cache::mixRetainedStampedGroupPtrHash(
                        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(sg)));
                }
                const bool checkSubPixel =
                    !gSnapshot && !gCubeSnapshot &&
                    (LLViewerCamera::sCurCameraID == LLViewerCamera::CAMERA_WORLD) &&
                    ((sg->mDistance + sg->mRadius > 32.0f) || (groupDistSq > 32.0f * 32.0f));
                sActiveRetainedGroups.push_back(ActiveRetainedGroupRef{sg, &entry, groupDistSq, checkSubPixel});
            }
            sRetainedSceneDiag.retainedGroupCacheEntries.store(
                static_cast<std::uint32_t>(sRetainedSpatialGroupCache.size()),
                std::memory_order_relaxed);
        }

        // Process deferred retained-group texture screen-goal upgrades OUTSIDE sRetainedSpatialGroupMutex.
        if (!sRetainedGoalUpgrades.empty())
        {
            const U32 savedGoalDim = texResolverPtr->activeDrawScreenGoalDim;
            const U32 commitEpochNow = stRetCheck.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
            auto capTexTarget = [](LLViewerTexture* tex, U32 goalDim) noexcept -> U32 {
                if (!tex) return 0u;
                const U32 fullExt = static_cast<U32>(std::max<S32>(tex->getFullWidth(), tex->getFullHeight()));
                return (fullExt > 0u) ? std::min<U32>(goalDim, fullExt) : goalDim;
            };
            auto achievedTexExt = [&](U32 slot, LLViewerTexture* tex, U32 oldExt, U32 goalDim) noexcept -> U32 {
                if (!tex) return 0u;
                const U32 wantExt = capTexTarget(tex, goalDim);
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(slot);
                if (wi < kDirectNativeWorldTexSlotCount)
                {
                    const U32 srcExt = stRetCheck.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                    if (srcExt > 0u)
                    {
                        return std::max<U32>(oldExt, std::min<U32>(wantExt, srcExt));
                    }
                }
                return oldExt;
            };
            auto applyRetainedPrimaryAlphaPromotion = [&](
                RetainedSpatialGroupTemplateDraw& td,
                U32 newPrimSlot,
                LLViewerTexture* primTex) {
                if (!td.isPbrMatDraw && td.basePipelineKind == 0u &&
                    (td.canAutoPromoteMask || td.canPromoteBlinnAlpha) &&
                    firedodoIsWorldTexSrvSlot(newPrimSlot))
                {
                    U32 nextKind = td.basePipelineKind;
                    float nextCutoff = td.baseAlphaCutoff;
                    if (td.canAutoPromoteMask && texSlotIsMasked(newPrimSlot))
                    {
                        nextKind = 1u;
                        nextCutoff = std::clamp(td.autoMaskCutoff, 0.02f, 0.99f);
                        td.isMaskOrFoliage = true;
                    }
                    else if (td.canPromoteBlinnAlpha && texSlotHasAlphaChannel(newPrimSlot, primTex))
                    {
                        nextKind = 2u;
                        nextCutoff = td.blendIgnoresSrcAlpha ? 0.0f : 0.01f;
                    }
                    td.drawTemplate.pipelineKind = nextKind;
                    td.drawTemplate.texCoordScaleBias[2] = nextCutoff;
                    td.drawTemplate.texCoordScaleBias[3] = (nextKind == 2u) ? 1.0f : 0.0f;
                }
                else if (td.basePipelineKind != 0u && td.canDemoteOpaqueBc1Alpha &&
                         firedodoIsWorldTexSrvSlot(newPrimSlot))
                {
                    const bool solid = alphaDrawIsSolid(td.basePipelineKind, td.baseAlphaCutoff, newPrimSlot, primTex);
                    td.drawTemplate.pipelineKind = solid ? 0u : td.basePipelineKind;
                    td.drawTemplate.texCoordScaleBias[2] = solid ? 0.0f : td.baseAlphaCutoff;
                    td.drawTemplate.texCoordScaleBias[3] = (td.drawTemplate.pipelineKind == 2u) ? 1.0f : 0.0f;
                }
            };
            auto syncRetainedUniqueTexRef = [&](
                std::vector<RetainedSpatialGroupUniqueTexRef>& urefs,
                const LLViewerTexture* texPtr,
                U32 newSlot,
                U32 achievedExt,
                bool isNorm) noexcept {
                if (!texPtr) return;
                for (RetainedSpatialGroupUniqueTexRef& ut : urefs)
                {
                    if (ut.tex == texPtr && ut.isNormal == isNorm)
                    {
                        ut.srvSlot = newSlot;
                        if (achievedExt > ut.targetExt) ut.targetExt = achievedExt;
                    }
                }
            };
            const auto tRetainedGoalStart = std::chrono::steady_clock::now();
            const bool enforceRetGoalBudget =
                !allowWarmupPollBurst && !gSnapshot && !gCubeSnapshot && !gHeadlessClient;
            const U32 maxRetGoalWorks = enforceRetGoalBudget
                ? (texResolverPtr->isCameraMovingForBudget ? 8u : 32u)
                : static_cast<U32>(sRetainedGoalUpgrades.size());
            const double maxRetGoalWallMs = texResolverPtr->isCameraMovingForBudget ? 0.35 : 0.75;
            U32 retGoalProcessed = 0u;
            bool retGoalBudgetExhausted = false;
            for (const RetainedGoalUpgradeWork& work : sRetainedGoalUpgrades)
            {
                if (enforceRetGoalBudget && !retGoalBudgetExhausted)
                {
                    if (retGoalProcessed >= maxRetGoalWorks ||
                        (retGoalProcessed > 0u &&
                         std::chrono::duration<double, std::milli>(
                             std::chrono::steady_clock::now() - tRetainedGoalStart).count() >= maxRetGoalWallMs))
                    {
                        retGoalBudgetExhausted = true;
                    }
                }
                if (retGoalBudgetExhausted)
                {
                    if (work.sg != nullptr)
                    {
                        std::lock_guard<std::mutex> rgPatchLock(sRetainedSpatialGroupMutex);
                        if (auto itPatch = sRetainedSpatialGroupCache.find(work.sg);
                            itPatch != sRetainedSpatialGroupCache.end())
                        {
                            itPatch->second.epochSnap.hasPendingGoalUpgrade = true;
                        }
                    }
                    continue;
                }
                ++retGoalProcessed;
                texResolverPtr->activeDrawScreenGoalDim = work.curGoal;
                const float goalVsize = static_cast<float>(work.curGoal) * static_cast<float>(work.curGoal);
                U32 newNormSlot = work.normCurSlot;
                U32 newOrmSlot = work.ormCurSlot;
                U32 newEmSlot = work.emCurSlot;
                bool allRolesAchieved = true;
                U32 achievedNormExt = work.oldNormTargetExt;
                U32 achievedOrmExt = work.oldOrmTargetExt;
                U32 achievedEmExt = work.oldEmTargetExt;
                if ((work.roleMask & 2u) != 0u && work.normalTex != nullptr)
                {
                    refreshWorldTextureStats(work.normalTex, goalVsize, work.normCurSlot, true);
                    newNormSlot = resolveWorldTextureSrvSlot(work.normalTex, 0u, false, work.curGoal, true, false);
                    achievedNormExt = achievedTexExt(newNormSlot, work.normalTex, work.oldNormTargetExt, work.curGoal);
                    if (achievedNormExt < capTexTarget(work.normalTex, work.curGoal)) allRolesAchieved = false;
                }
                if ((work.roleMask & 4u) != 0u && work.ormTex != nullptr)
                {
                    refreshWorldTextureStats(work.ormTex, goalVsize, work.ormCurSlot, false);
                    newOrmSlot = resolveWorldTextureSrvSlot(work.ormTex, 0u, false, work.curGoal, false, false);
                    achievedOrmExt = achievedTexExt(newOrmSlot, work.ormTex, work.oldOrmTargetExt, work.curGoal);
                    if (achievedOrmExt < capTexTarget(work.ormTex, work.curGoal)) allRolesAchieved = false;
                }
                if ((work.roleMask & 8u) != 0u && work.emissiveTex != nullptr)
                {
                    refreshWorldTextureStats(work.emissiveTex, goalVsize, work.emCurSlot, false);
                    newEmSlot = resolveWorldTextureSrvSlot(work.emissiveTex, 0u, false, work.curGoal, false, false);
                    achievedEmExt = achievedTexExt(newEmSlot, work.emissiveTex, work.oldEmTargetExt, work.curGoal);
                    if (achievedEmExt < capTexTarget(work.emissiveTex, work.curGoal)) allRolesAchieved = false;
                }
                bool anySlotOrExtChanged =
                    (newNormSlot != work.normCurSlot) ||
                    (newOrmSlot != work.ormCurSlot) ||
                    (newEmSlot != work.emCurSlot) ||
                    (achievedNormExt != work.oldNormTargetExt) ||
                    (achievedOrmExt != work.oldOrmTargetExt) ||
                    (achievedEmExt != work.oldEmTargetExt);
                if (work.isMultiTex)
                {
                    std::array<U32, kMaxFastDrawSubBatches> newSubSlots = work.subCurSlots;
                    std::array<U32, kMaxFastDrawSubBatches> newSubExts = work.subOldExts;
                    for (U32 si = 0u; si < work.subBatchCount && si < kMaxFastDrawSubBatches; ++si)
                    {
                        LLViewerTexture* stex = work.subTexPtrs[si];
                        if ((work.roleMask & 1u) != 0u && stex != nullptr)
                        {
                            refreshWorldTextureStats(stex, goalVsize, work.subCurSlots[si], false);
                            newSubSlots[si] = resolveWorldTextureSrvSlot(
                                stex, 2u, false, work.curGoal, false, work.requiresPrimaryAlpha);
                            newSubExts[si] = achievedTexExt(newSubSlots[si], stex, work.subOldExts[si], work.curGoal);
                            if (newSubExts[si] < capTexTarget(stex, work.curGoal)) allRolesAchieved = false;
                            if (newSubSlots[si] != work.subCurSlots[si] || newSubExts[si] != work.subOldExts[si])
                            {
                                anySlotOrExtChanged = true;
                            }
                        }
                    }
                    const U32 nextDescScreenGoal = allRolesAchieved ? work.curGoal : work.oldScreenGoalDim;
                    updateFastDrawInfoDescMultiTexWarmupSlots(
                        work.info,
                        newSubSlots.data(),
                        newSubExts.data(),
                        work.subBatchCount,
                        newNormSlot,
                        newOrmSlot,
                        newEmSlot,
                        nextDescScreenGoal,
                        achievedNormExt,
                        achievedOrmExt,
                        commitEpochNow,
                        frameNum,
                        false,
                        frameNum);
                    if ((anySlotOrExtChanged || !allRolesAchieved) && work.sg != nullptr)
                    {
                        std::lock_guard<std::mutex> rgPatchLock(sRetainedSpatialGroupMutex);
                        auto itPatch = sRetainedSpatialGroupCache.find(work.sg);
                        if (itPatch != sRetainedSpatialGroupCache.end())
                        {
                            if (anySlotOrExtChanged)
                            {
                                for (RetainedSpatialGroupTemplateDraw& td : itPatch->second.templateDraws)
                                {
                                    if (td.info != work.info) continue;
                                    for (U32 si = 0u; si < work.subBatchCount && si < kMaxFastDrawSubBatches; ++si)
                                    {
                                        if (td.primaryTex == work.subTexPtrs[si])
                                        {
                                            const bool subUpdated =
                                                (newSubSlots[si] != td.drawTemplate.textureSlot) ||
                                                (newSubExts[si] > td.primTargetExt);
                                            td.drawTemplate.textureSlot = newSubSlots[si];
                                            td.primTargetExt = std::max(td.primTargetExt, newSubExts[si]);
                                            if (subUpdated)
                                            {
                                                applyRetainedPrimaryAlphaPromotion(td, newSubSlots[si], work.subTexPtrs[si]);
                                            }
                                            break;
                                        }
                                    }
                                    td.drawTemplate.normalTextureSlot = newNormSlot;
                                    td.drawTemplate.ormTextureSlot = newOrmSlot;
                                    td.drawTemplate.emissiveTextureSlot = newEmSlot;
                                    td.normTargetExt = std::max(td.normTargetExt, achievedNormExt);
                                    td.ormTargetExt = std::max(td.ormTargetExt, achievedOrmExt);
                                    td.emTargetExt = std::max(td.emTargetExt, achievedEmExt);
                                    td.drawTemplate.materialFlags &= ~(1u | 2u | 4u | 8u);
                                    if (newNormSlot != 0u) td.drawTemplate.materialFlags |= 1u;
                                    if (td.isPbrMatDraw)
                                    {
                                        if (newOrmSlot != 0u) td.drawTemplate.materialFlags |= 2u;
                                        if (newEmSlot != 0u) td.drawTemplate.materialFlags |= 4u;
                                    }
                                    else if (newOrmSlot != 0u)
                                    {
                                        td.drawTemplate.materialFlags |= 8u;
                                    }
                                }
                                itPatch->second.noteSolidTextures();
                                for (U32 si = 0u; si < work.subBatchCount && si < kMaxFastDrawSubBatches; ++si)
                                {
                                    syncRetainedUniqueTexRef(
                                        itPatch->second.uniqueTexRefs,
                                        work.subTexPtrs[si],
                                        newSubSlots[si],
                                        newSubExts[si],
                                        false);
                                }
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.normalTex, newNormSlot, achievedNormExt, true);
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.ormTex, newOrmSlot, achievedOrmExt, false);
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.emissiveTex, newEmSlot, achievedEmExt, false);
                                bool patchPendingSlot = false;
                                U32 patchMinGoal = kDirectNativeWorldTexDim;
                                computeTemplatePendingAndMinGoal(
                                    itPatch->second.templateDraws, patchPendingSlot, patchMinGoal);
                                itPatch->second.epochSnap.hasPendingTextureSlot = patchPendingSlot;
                                itPatch->second.epochSnap.maxTemplateScreenGoalDim = patchMinGoal;
                            }
                            if (!allRolesAchieved)
                            {
                                itPatch->second.epochSnap.hasPendingGoalUpgrade = true;
                            }
                        }
                    }
                }
                else
                {
                    U32 newPrimSlot = work.primCurSlot;
                    U32 achievedPrimExt = work.oldPrimTargetExt;
                    const U32 primFb = (work.isPbrMatDraw && work.primaryTex == nullptr) ? 0u : 2u;
                    if ((work.roleMask & 1u) != 0u && work.primaryTex != nullptr)
                    {
                        refreshWorldTextureStats(work.primaryTex, goalVsize, work.primCurSlot, false);
                        newPrimSlot = resolveWorldTextureSrvSlot(
                            work.primaryTex, primFb, false, work.curGoal, false, work.requiresPrimaryAlpha);
                        achievedPrimExt = achievedTexExt(newPrimSlot, work.primaryTex, work.oldPrimTargetExt, work.curGoal);
                        if (achievedPrimExt < capTexTarget(work.primaryTex, work.curGoal)) allRolesAchieved = false;
                        if (newPrimSlot != work.primCurSlot || achievedPrimExt != work.oldPrimTargetExt)
                        {
                            anySlotOrExtChanged = true;
                        }
                    }
                    const U32 nextDescScreenGoal = allRolesAchieved ? work.curGoal : work.oldScreenGoalDim;
                    updateFastDrawInfoDescWarmupSlots(
                        work.info,
                        newPrimSlot,
                        newNormSlot,
                        newOrmSlot,
                        newEmSlot,
                        nextDescScreenGoal,
                        achievedPrimExt,
                        achievedNormExt,
                        achievedOrmExt,
                        achievedEmExt,
                        commitEpochNow,
                        frameNum,
                        false,
                        frameNum);
                    if ((anySlotOrExtChanged || !allRolesAchieved) && work.sg != nullptr)
                    {
                        std::lock_guard<std::mutex> rgPatchLock(sRetainedSpatialGroupMutex);
                        auto itPatch = sRetainedSpatialGroupCache.find(work.sg);
                        if (itPatch != sRetainedSpatialGroupCache.end())
                        {
                            if (anySlotOrExtChanged)
                            {
                                for (RetainedSpatialGroupTemplateDraw& td : itPatch->second.templateDraws)
                                {
                                    if (td.info != work.info) continue;
                                    const bool primUpdated =
                                        (newPrimSlot != td.drawTemplate.textureSlot) ||
                                        (achievedPrimExt > td.primTargetExt);
                                    td.drawTemplate.textureSlot = newPrimSlot;
                                    td.drawTemplate.normalTextureSlot = newNormSlot;
                                    td.drawTemplate.ormTextureSlot = newOrmSlot;
                                    td.drawTemplate.emissiveTextureSlot = newEmSlot;
                                    td.primTargetExt = std::max(td.primTargetExt, achievedPrimExt);
                                    td.normTargetExt = std::max(td.normTargetExt, achievedNormExt);
                                    td.ormTargetExt = std::max(td.ormTargetExt, achievedOrmExt);
                                    td.emTargetExt = std::max(td.emTargetExt, achievedEmExt);
                                    if (primUpdated)
                                    {
                                        applyRetainedPrimaryAlphaPromotion(td, newPrimSlot, work.primaryTex);
                                    }
                                    td.drawTemplate.materialFlags &= ~(1u | 2u | 4u | 8u);
                                    if (newNormSlot != 0u) td.drawTemplate.materialFlags |= 1u;
                                    if (td.isPbrMatDraw)
                                    {
                                        if (newOrmSlot != 0u) td.drawTemplate.materialFlags |= 2u;
                                        if (newEmSlot != 0u) td.drawTemplate.materialFlags |= 4u;
                                    }
                                    else if (newOrmSlot != 0u)
                                    {
                                        td.drawTemplate.materialFlags |= 8u;
                                    }
                                }
                                itPatch->second.noteSolidTextures();
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.primaryTex, newPrimSlot, achievedPrimExt, false);
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.normalTex, newNormSlot, achievedNormExt, true);
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.ormTex, newOrmSlot, achievedOrmExt, false);
                                syncRetainedUniqueTexRef(itPatch->second.uniqueTexRefs, work.emissiveTex, newEmSlot, achievedEmExt, false);
                                bool patchPendingSlot = false;
                                U32 patchMinGoal = kDirectNativeWorldTexDim;
                                computeTemplatePendingAndMinGoal(
                                    itPatch->second.templateDraws, patchPendingSlot, patchMinGoal);
                                itPatch->second.epochSnap.hasPendingTextureSlot = patchPendingSlot;
                                itPatch->second.epochSnap.maxTemplateScreenGoalDim = patchMinGoal;
                            }
                            if (!allRolesAchieved)
                            {
                                itPatch->second.epochSnap.hasPendingGoalUpgrade = true;
                            }
                        }
                    }
                }
            }
            texResolverPtr->activeDrawScreenGoalDim = savedGoalDim;
        }
    }
    tSubRetValEnd = subPhaseNow();

    {
        static thread_local FiredodoFlatStampSet<const LLSpatialGroup*, 8192u> sVisitedMovingGroups;
        sVisitedMovingGroups.clear();
        auto recordMovingDrawableMats = [&](const LLDrawable* dr) {
            // R106: Only active drawables own a dedicated transform matrix; static-region animated
            // trees/foliage share region->mRenderMatrix and are classified per-draw so we never
            // poison sFrameMovingMatPtrs with the region matrix.
            if (dr && dr->isActive() && isDrawableMovingShadowState(dr))
            {
                sFrameMovingMatPtrs.insert(&dr->getRenderMatrix().mMatrix[0][0]);
                sFrameMovingMatPtrs.insert(&dr->getWorldMatrix().mMatrix[0][0]);
            }
        };
        auto collectFromGroup = [&](LLSpatialGroup* g) {
            if (!g || g->isDead() || sVisitedMovingGroups.contains(g)) return;
            sVisitedMovingGroups.insert(g);
            if (sRetainedStampedGroupsThisFrame.contains(g)) return;
            if (LLSpatialPartition* part = g->getSpatialPartition())
            {
                if (LLSpatialBridge* br = part->asBridge())
                {
                    recordMovingDrawableMats(br);
                    recordMovingDrawableMats(br->mDrawable);
                    LLViewerObject* brObj = (br->mDrawable != nullptr) ? br->mDrawable->getVObj() : nullptr;
                    if (brObj && !brObj->isDead() && brObj->isAttachment())
                    {
                        return;
                    }
                }
            }
            for (LLSpatialGroup::element_iter ej = g->getDataBegin(), ejEnd = g->getDataEnd(); ej != ejEnd; ++ej)
            {
                if ((*ej)->hasDrawable())
                {
                    recordMovingDrawableMats(static_cast<LLDrawable*>((*ej)->getDrawable()));
                }
            }
        };
        auto collectMovingFromGroups = [&](std::span<LLSpatialGroup* const> groups, bool visible) {
            for (LLSpatialGroup* group : groups)
            {
                noteFinalGroupVisit(FiredodoFinalWorldGroupsStage::Moving, visible, group);
                collectFromGroup(group);
            }
        };
        if (hasFinalWorldGroups)
        {
            noteFinalGroupStage(FiredodoFinalWorldGroupsStage::Moving);
            collectMovingFromGroups(finalGroups.drawable, false);
            collectMovingFromGroups(finalGroups.visible, true);
        }
        for (LLSpatialGroup* g : sFrameAlphaGroups)
        {
            collectFromGroup(g);
        }
    }

    using WorldClassicInputStage = LLCullResult::WorldClassicInputStage;
    std::array<LLCullResult::WorldClassicInputRoute*, classicPassCount> classicInputProofs{};
    if (profileWorldClassicInputs)
    {
        for (std::size_t i = 0; i < classicPassCount; ++i)
        {
            classicInputProofs[i] = classicInputResult->getWorldClassicInputProfile(
                frameNum, static_cast<WorldClassicInputKind>(i));
        }
    }
    const auto getClassicInputProof = [&](std::size_t passIndex) {
        return passIndex < classicPassCount ? classicInputProofs[passIndex] : nullptr;
    };
    constexpr auto emissionStageIndex = static_cast<std::size_t>(WorldClassicInputStage::Emission);
    const bool profileWorldStaticInputs = profileWorldClassicInputs &&
        std::any_of(std::begin(kStaticHarvestPassTypes), std::end(kStaticHarvestPassTypes), [&](U32 passType) {
            return getClassicInputProof(LLCullResult::worldClassicInputIndexForPass(passType)) != nullptr;
        });
    const auto isClassicEmbossPass = [](U32 passType) noexcept {
        switch (passType)
        {
            case LLRenderPass::PASS_SHINY:
            case LLRenderPass::PASS_SHINY_RIGGED:
            case LLRenderPass::PASS_FULLBRIGHT_SHINY:
            case LLRenderPass::PASS_FULLBRIGHT_SHINY_RIGGED:
            case LLRenderPass::PASS_BUMP:
            case LLRenderPass::PASS_BUMP_RIGGED:
                return true;
            default:
                return false;
        }
    };
    const auto isBlinnMaterialInput = [](std::size_t passIndex) noexcept {
        return passIndex >= static_cast<std::size_t>(WorldClassicInputKind::Material) &&
            passIndex <= static_cast<std::size_t>(WorldClassicInputKind::NormspecEmissiveRigged);
    };
    const auto hashClassicInputDraw = [&](U64 digest, const LLDrawInfo* info, U32 passType) noexcept {
        digest = hashWorldInputDraw(digest, info);
        if (info && classifyPassDrawMode(passType) == 1u)
        {
            digest = mixGltfHashU64(digest, info->mFullbright);
            digest = mixGltfHashU64(digest, info->mDiffuseAlphaMode);
            digest = mixGltfHashF32(digest, info->mAlphaMaskCutoff);
        }
        if (info && isClassicEmbossPass(passType))
        {
            digest = mixGltfHashU64(digest, info->mFullbright);
            digest = mixGltfHashU64(digest, info->mShiny);
            digest = mixGltfHashU64(digest, info->mBump);
            digest = mixGltfHashF32(digest, info->mEnvIntensity);
            for (F32 value : info->mSpecColor.mV) digest = mixGltfHashF32(digest, value);
            constexpr U32 normalAndTangent = LLVertexBuffer::MAP_NORMAL | LLVertexBuffer::MAP_TANGENT;
            const U32 streams = info->mVertexBuffer ? info->mVertexBuffer->getTypeMask() & normalAndTangent : 0u;
            digest = mixGltfHashU64(digest, streams);
        }
        if (info && isBlinnMaterialInput(LLCullResult::worldClassicInputIndexForPass(passType)))
        {
            digest = mixGltfHashU64(digest, info->mShaderMask);
            digest = mixGltfHashU64(digest, info->mDiffuseAlphaMode);
            digest = mixGltfHashF32(digest, info->mAlphaMaskCutoff);
            digest = mixGltfHashF32(digest, info->mEnvIntensity);
            digest = mixGltfHashU64(digest, info->mNormalMap.notNull());
            digest = mixGltfHashU64(digest, info->mSpecularMap.notNull());
            for (F32 value : info->mSpecColor.mV) digest = mixGltfHashF32(digest, value);
            if (info->mMaterial)
            {
                for (U8 value : info->mMaterial->getNormalID().mData) digest = mixGltfHashU64(digest, value);
                for (U8 value : info->mMaterial->getSpecularID().mData) digest = mixGltfHashU64(digest, value);
            }
        }
        return digest;
    };
    const auto noteWorldInputAppends = [&](U32 passType, const LLDrawInfo* info, std::size_t firstDraw) {
        if (firstDraw == mergedDraws.size()) return;
        const auto classicPassIndex = LLCullResult::worldClassicInputIndexForPass(passType);
        if (!getClassicInputProof(classicPassIndex)) return;
        const U64 inputDigest = hashClassicInputDraw(14695981039346656037ULL, info, passType);
        const bool recordClassicMaterial = isClassicEmbossPass(passType) || isBlinnMaterialInput(classicPassIndex) ||
            passType == LLRenderPass::PASS_GRASS;
        for (auto i = firstDraw; i < mergedDraws.size(); ++i)
        {
            const auto& draw = mergedDraws[i];
            U64 packetDigest = mixGltfHashU64(mixGltfHashU64(inputDigest, draw.pipelineKind), draw.indexCount);
            if (recordClassicMaterial)
            {
                packetDigest = mixGltfHashU64(packetDigest, draw.materialFlags);
                for (F32 value : draw.materialParams) packetDigest = mixGltfHashF32(packetDigest, value);
            }
            classicInputResult->recordWorldClassicEmittedDraw(
                frameNum, info, packetDigest, static_cast<WorldClassicInputKind>(classicPassIndex));
        }
    };

    tLegacyMapScan = step2aInputsNow();
    tSubStaticScanStart = subPhaseNow();
    legacyMapEntries = 0;
    legacyMapRetainedEntries = 0;
    LLCullResult::drawinfo_iterator worldOpaqueInputBegin = nullptr;
    LLCullResult::drawinfo_iterator worldOpaqueInputEnd = nullptr;
    for (U32 passType : kStaticHarvestPassTypes)
    {
        const U32 passDrawMode = classifyPassDrawMode(passType);
        const U32 passPoolType =
            (passType == LLRenderPass::PASS_GRASS) ? static_cast<U32>(LLDrawPool::POOL_GRASS) : 0u;
        const bool opaquePass = passType == LLRenderPass::PASS_GLTF_PBR;
        const auto classicPassIndex = LLCullResult::worldClassicInputIndexForPass(passType);
        auto* const classicInputProof = getClassicInputProof(classicPassIndex);
        const bool rankOpaqueMap = opaqueMapOrderEnabled && opaquePass;
        U64 opaqueMapOrdinal = 0u;
        LLCullResult::drawinfo_iterator it = nullptr;
        LLCullResult::drawinfo_iterator endIt = nullptr;
        const bool nativeWorldOpaqueInputs = opaquePass && (drawLookupCull ?
            drawLookupCull->getNativeWorldOpaqueInputs(frameNum, it, endIt) :
            firedodoGetNativeWorldOpaqueInputs(frameNum, it, endIt));
        if (nativeWorldOpaqueInputs) noteNativeWorldDrawRead(WorldDrawInputKind::Opaque);
        LLCullResult::WorldClassicInputs classicInputs;
        const bool nativeWorldClassicInput = classicPassIndex < classicPassCount && classicInputResult &&
            classicInputResult->acquireNativeWorldClassicInput(
                frameNum, classicInputs, static_cast<WorldClassicInputKind>(classicPassIndex));
        const bool nativeWorldInputs = nativeWorldOpaqueInputs || nativeWorldClassicInput;
        if (!nativeWorldInputs)
        {
            if (opaquePass)
            {
                const auto [legacyBegin, legacyEnd] = readLegacyWorldDrawRange(WorldDrawInputKind::Opaque, passType);
                it = legacyBegin;
                endIt = legacyEnd;
            }
            else
            {
                const auto [begin, end] = readSnapshotOrAmbientFlat(passType, snapshotMaterialPass(passType));
                it = begin;
                endIt = end;
            }
        }
        if (classicInputProof) ++classicInputProof->stageReads[emissionStageIndex];
        if (profileStep2aInputs)
        {
            if (opaquePass)
            {
                worldOpaqueInputBegin = it;
                worldOpaqueInputEnd = endIt;
            }
            if (!nativeWorldInputs && it != endIt)
            {
                legacyMapEntries += static_cast<std::size_t>(endIt - it);
            }
        }
        const auto collectStaticDraw = [&](LLDrawInfo* info) {
            // Count map entries before visibility and draw admission can remove them.
            if (rankOpaqueMap) ++opaqueMapOrdinal;
            if (classicInputProof)
            {
                ++classicInputProof->entries;
                classicInputProof->orderedDigest = hashClassicInputDraw(classicInputProof->orderedDigest, info, passType);
            }
            if (info && sRetainedHandledDrawInfos.contains(info))
            {
                if (profileStep2aInputs && !nativeWorldInputs) ++legacyMapRetainedEntries;
                if (rankOpaqueMap && opaqueMapOrdinal <= std::numeric_limits<U32>::max() &&
                    info->mSkinInfo.isNull() && info->mGLTFMaterial.notNull() &&
                    info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE)
                {
                    sRetainedOpaqueMapOrder.set(info, static_cast<U32>(opaqueMapOrdinal));
                }
                return;
            }
            if (info && info->mCount >= 3u && info->mVertexBuffer.notNull() &&
                info->mEnd >= info->mStart &&
                !isVbRangeRendered(info->mVertexBuffer.get(), info->mStart, info->mEnd))
            {
                LLVertexBuffer* vbPtr = info->mVertexBuffer.get();
                const std::uint16_t ownerDecIdx = sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(info, 0u, 0u);
                if (ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
                {
                    const auto& dec = sRoFrameAvatarDecisions[ownerDecIdx];
                    if (!dec.isSelf && dec.isBakingImpostorThisFrame && !dec.isInvisible && !dec.isJellyDoll && !dec.isCloudUnready)
                    {
                        sRoFrameAvatarBakeReplays[ownerDecIdx].push_back(
                            BakedStep2aReplayDraw{info, passType, passDrawMode, passPoolType, false});
                    }
                    if ((!dec.isSelf && (dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready || dec.suppress3DInMainView)) ||
                        (dec.isSelf && !retainMouselookHiddenSelfDraws && isSelfDrawInfoHiddenInMouselook(info, 0u)))
                    {
                        markVbRangeRendered(vbPtr, info->mStart, info->mEnd);
                        return;
                    }
                }
                const U32 opaqueMapOrder =
                    rankOpaqueMap && opaqueMapOrdinal <= std::numeric_limits<U32>::max() &&
                    info->mSkinInfo.isNull() && info->mGLTFMaterial.notNull() &&
                    info->mGLTFMaterial->mAlphaMode == LLGLTFMaterial::ALPHA_MODE_OPAQUE
                        ? static_cast<U32>(opaqueMapOrdinal)
                        : 0u;
                const float rawDistSq = computeDrawInfoCamDistSq(info, camOriginArr);
                sPendingStaticDraws.push_back(
                    PendingStaticDraw{
                        info,
                        reinterpret_cast<std::uintptr_t>(vbPtr),
                        reinterpret_cast<std::uintptr_t>(info->mModelMatrix),
                        passDrawMode,
                        passPoolType,
                        std::isfinite(rawDistSq) ? rawDistSq : 0.0f,
                        passType,
                        static_cast<U32>(info->mStart),
                        info->mOffset,
                        info->mGLTFMaterial.notNull(),
                        0u,
                        opaqueMapOrder,
                        static_cast<U32>(sPendingStaticDraws.size()),
                        false,
                        false,
                        {0.0f, 0.0f, 0.0f},
                        ownerDecIdx,
                        0u,
                        0u});
            }
        };
        if (nativeWorldClassicInput)
        {
            for (const auto& ownedDraw : classicInputs)
            {
                collectStaticDraw(ownedDraw.get());
            }
        }
        else
        {
            for (; it != endIt; ++it)
            {
                collectStaticDraw(*it);
            }
        }
        if (classicInputProof)
        {
            classicInputProof->stageEntries[emissionStageIndex] = classicInputProof->entries;
            classicInputProof->stageDigests[emissionStageIndex] = classicInputProof->orderedDigest;
        }
    }

    tSubStaticScanEnd = subPhaseNow();
    tRetainedEmit = step2aInputsNow();
    tSubRetEmitStart = subPhaseNow();
    // P2.2: Emit retained clean static PARTITION_VOLUME LLSpatialGroup draws directly from pre-built templates
    // (skipping per-frame RenderMap distance queries, PendingStaticDraw sort, worker-chunk dispatch, and matrix rebuilds).
    emitRetainedGroups = !sActiveRetainedGroups.empty();
    if (emitRetainedGroups)
    {
        if (sActiveRetainedGroups.size() > 1u)
        {
            std::sort(
                sActiveRetainedGroups.begin(),
                sActiveRetainedGroups.end(),
                [](const ActiveRetainedGroupRef& a, const ActiveRetainedGroupRef& b) noexcept {
                    if (a.groupDistSq != b.groupDistSq) return a.groupDistSq < b.groupDistSq;
                    return reinterpret_cast<std::uintptr_t>(a.sg) < reinterpret_cast<std::uintptr_t>(b.sg);
                });
        }
        const F32 retainedPixelAngleSq = LLDrawable::sCurPixelAngle * LLDrawable::sCurPixelAngle;
        U32 retainedAlphaOrderCounter = 0u;

        std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
        for (const ActiveRetainedGroupRef& ag : sActiveRetainedGroups)
        {
            if (!ag.entryPtr) continue;
            RetainedSpatialGroupCacheEntry& entry = *ag.entryPtr;
            ++frameRetainedGroupHits;
            for (const RetainedSpatialGroupDrawableStamp& ds : entry.drawableStamps)
            {
                // The probe pass handles proxy geometry and picking independently.
                if (ds.pickTemplate.isReflectionProbe) continue;
                if (ds.objKey64 != 0u)
                {
                    markObjKey64Rendered(ds.objKey64);
                }
                renderedDrawables.insert(ds.drawable);
                ++frameRetainedStampedDrawables;
            }
            for (const RetainedInvisibleVbMark& ivm : entry.invisibleVbMarks)
            {
                if (ivm.vb)
                {
                    markVbRangeRendered(ivm.vb, ivm.vStart, ivm.vEnd, 0u);
                }
            }
            const F32* mm = entry.expectedModelMat ? &entry.expectedModelMat->mMatrix[0][0] : nullptr;
            const bool retDynamicCaster = (mm != nullptr && sFrameMovingMatPtrs.contains(mm));
            RetainedGroupTexMatSideEntry* texMatSide = nullptr;

            bool sliceAlreadyRendered = false;
            bool anySubPushedForSlice = false;
            bool anyDrawEmittedInGroup = false;
            bool allRetainedGroupDrawsHaveMultiLod =
                persistentGpuSceneWant && !entry.templateDraws.empty();
            const std::uint32_t retGroupSalt = static_cast<std::uint32_t>(
                reinterpret_cast<std::uintptr_t>(ag.sg) >> 6u);
            const bool refreshSettledGroupTexStats =
                entry.epochSnap.hasPendingTextureSlot ||
                (((frameNum + retGroupSalt) & 7u) == 0u);
            for (std::size_t tdIdx = 0u; tdIdx < entry.templateDraws.size(); ++tdIdx)
            {
                RetainedSpatialGroupTemplateDraw& td = entry.templateDraws[tdIdx];
                if (td.firstSubOfSlice)
                {
                    anySubPushedForSlice = false;
                    sliceAlreadyRendered =
                        isVbRangeRendered(td.vb, td.vStart, td.vEnd) ||
                        renderedDrawKeys.contains(td.drawKey);
                }
                if (sliceAlreadyRendered)
                {
                    continue;
                }
                if (ag.checkSubPixelDraws && !td.exemptSubPixelCull &&
                    firedodoShouldCullDistantSubPixelDrawInfo(td.info, camOriginArr.data(), retainedPixelAngleSq))
                {
                    // Round 9.1: Keep live in-frustum sub-pixel-culled retained draws from starving
                    // staticVboSliceCache::lastUsedFrame and prematurely triggering cold-VBO rebuilds.
                    if (td.isLastSubOfSlice && (((frameNum + static_cast<U32>(td.sliceCacheKey)) & 63u) == 0u))
                    {
                        auto itSubCulledSlice = staticVboSliceCache.find(td.sliceCacheKey);
                        if (itSubCulledSlice != staticVboSliceCache.end() &&
                            itSubCulledSlice->second.arenaGeneration == sStaticArenaGeneration)
                        {
                            itSubCulledSlice->second.lastUsedFrame = frameNum;
                        }
                    }
                    continue;
                }
                if (mergedDraws.size() + 1u > kMaxDirectNativeSceneDraws ||
                    staticDrawsEmitted + 1u > kMaxDirectNativeStaticDraws ||
                    staticVertsEmitted + (anySubPushedForSlice ? 0u : td.vCount) > kMaxDirectNativeStaticVertices ||
                    staticIndicesEmitted + td.drawTemplate.indexCount > kMaxDirectNativeStaticIndices)
                {
                    continue;
                }

                const bool maybeHasTexMat =
                    (td.info != nullptr && td.info->mTextureMatrix != nullptr) ||
                    td.drawTemplate.hasTexMatrix2x3 ||
                    (td.drawTemplate.materialFlags & kPbrAuthoredTextureAnimation) != 0u;
                if (maybeHasTexMat)
                {
                    if (!texMatSide)
                    {
                        texMatSide = &getOrInitRetainedTexMatSide(ag.sg, entry);
                        if (texMatSide->templateStates.size() != entry.templateDraws.size())
                        {
                            texMatSide->templateStates.assign(
                                entry.templateDraws.size(),
                                firedodo_step2a_cache::RetainedDrawTexMatCacheState{});
                        }
                    }
                    auto& tmState = texMatSide->templateStates[tdIdx];
                    const F32* curRetTexMat = nullptr;
                    if (td.info != nullptr && td.info->mTextureMatrix != nullptr &&
                        isRetainedTexMatAliveHinted(
                            entry.drawableStamps,
                            td.info->mTextureMatrix,
                            tmState.hintDrawableIdx,
                            tmState.hintFaceIdx))
                    {
                        curRetTexMat = &td.info->mTextureMatrix->mMatrix[0][0];
                    }
                    if (firedodo_step2a_cache::refreshRetainedDrawTexMatrixIfChanged(
                            curRetTexMat,
                            td.hasGltfBaseUvXform,
                            td.gltfBaseUvParams,
                            tmState,
                            td.drawTemplate.texMatrix2x3,
                            td.drawTemplate.hasTexMatrix2x3,
                            td.drawTemplate.materialFlags,
                            kPbrAuthoredTextureAnimation,
                            kMatFlagHasTexMatrix2x3))
                    {
                        ++frameRetainedTexMatRefreshes;
                    }
                    if (curRetTexMat != nullptr && td.vb != nullptr)
                    {
                        firedodoPinVboPreventColdCpuEviction(td.vb);
                    }
                }
                firedodo_d3d12_cutover::D3D12NativeMeshDrawItem d = td.drawTemplate;
                d.worldMatrixCamRel[3] = td.worldTranslation[0] - camOriginArr[0];
                d.worldMatrixCamRel[7] = td.worldTranslation[1] - camOriginArr[1];
                d.worldMatrixCamRel[11] = td.worldTranslation[2] - camOriginArr[2];
                d.isPlanarMirrorReceiver = false;
                d.materialFlags &= ~kMatFlagPlanarMirrorReceiver;
                const bool retAnimTexCaster =
                    (td.info != nullptr && td.info->mTextureMatrix != nullptr) ||
                    ((d.materialFlags & kPbrAuthoredTextureAnimation) != 0u);
                d.isDynamicShadowCaster = retDynamicCaster || d.isDynamicShadowCaster || retAnimTexCaster;
                if (td.rankAlphaDraw)
                {
                    ++retainedAlphaOrderCounter;
                    d.alphaGroupOrder = retainedAlphaOrderCounter;
                }
                if (td.passType == LLRenderPass::PASS_GLTF_PBR &&
                    d.pipelineKind == 0u &&
                    (d.materialFlags & (32u | 128u)) == 32u &&
                    !d.isWater &&
                    !d.isTerrain)
                {
                    if (const U32* ordPtr = sRetainedOpaqueMapOrder.findPtr(td.info))
                    {
                        d.opaqueMapOrder = *ordPtr;
                    }
                }
                if (td.hasPbrRoleUvPair && d.pipelineKind <= 2u && (d.materialFlags & 32u) != 0u &&
                    mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                {
                    mergedPbrRoleUvPairs.push_back(td.pbrRoleUvPair);
                    d.pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                }

                const auto firstDraw = profileWorldStaticInputs ? mergedDraws.size() : 0u;
                sPendingExactWorldTrans = {
                    td.worldTranslation[0],
                    td.worldTranslation[1],
                    td.worldTranslation[2]};
                sPendingExactWorldTransValid = true;
                sPendingMultiLodSliceKey = (d.opaqueDoubleSidedOrMirrored || d.isDynamicShadowCaster)
                    ? 0u
                    : td.sliceCacheKey;
                if (allRetainedGroupDrawsHaveMultiLod)
                {
                    const auto itLod = (sPendingMultiLodSliceKey != 0u)
                        ? sSliceKeyToMultiLodMap.find(sPendingMultiLodSliceKey)
                        : sSliceKeyToMultiLodMap.end();
                    if (d.opaqueDoubleSidedOrMirrored ||
                        d.isDynamicShadowCaster ||
                        itLod == sSliceKeyToMultiLodMap.end() ||
                        itLod->second.arenaGen != sStaticArenaGeneration ||
                        (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u ||
                        itLod->second.baseSliceBaseVertex != d.baseVertex ||
                        itLod->second.baseSliceFirstIndex != d.firstIndex ||
                        itLod->second.baseSliceIndexCount != d.indexCount)
                    {
                        allRetainedGroupDrawsHaveMultiLod = false;
                    }
                }
                pushMergedDraw(d, td.velKey, td.isFastFoliageCard, /*alreadySanitized=*/true);
                if (profileWorldStaticInputs) noteWorldInputAppends(td.passType, td.info, firstDraw);
                anySubPushedForSlice = true;
                anyDrawEmittedInGroup = true;
                ++staticArenaDrawsEmittedThisFrame;
                ++staticDrawsEmitted;
                ++frameRetainedDrawsEmitted;
                staticIndicesEmitted += d.indexCount;
                if (d.isWater) ++waterDrawsEmitted;

                if (td.isLastSubOfSlice && anySubPushedForSlice)
                {
                    staticVertsEmitted += td.vCount;
                    renderedDrawKeys.insert(td.drawKey);
                    markVbRangeRendered(td.vb, td.vStart, td.vEnd, td.sliceCacheKey);
                    if (((frameNum + static_cast<U32>(td.sliceCacheKey)) & 15u) == 0u)
                    {
                        auto itSlice = staticVboSliceCache.find(td.sliceCacheKey);
                        if (itSlice != staticVboSliceCache.end())
                        {
                            itSlice->second.lastUsedFrame = frameNum;
                            if (td.vb != nullptr &&
                                (td.info == nullptr || td.info->mTextureMatrix == nullptr) &&
                                itSlice->second.arenaGeneration == sStaticArenaGeneration &&
                                frameNum >= itSlice->second.lastMutatedFrame + 180u)
                            {
                                firedodoNoteVboGpuArenaResident(td.vb, frameNum);
                            }
                        }
                    }
                }
            }
            if (persistentGpuSceneWant && (!anyDrawEmittedInGroup || !allRetainedGroupDrawsHaveMultiLod))
            {
                for (const RetainedSpatialGroupDrawableStamp& ds : entry.drawableStamps)
                {
                    if (!ds.pickTemplate.isReflectionProbe && ds.objKey64 != 0u &&
                        firedodo_d3d12_gpu_scene::isVolumeOwnedWithResidentLods(ds.objKey64))
                    {
                        firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(ds.objKey64);
                    }
                }
            }
            if (anyDrawEmittedInGroup && !entry.uniqueTexRefs.empty())
            {
                const U32 savedStatsScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
                for (const RetainedSpatialGroupUniqueTexRef& ut : entry.uniqueTexRefs)
                {
                    if (firedodoIsWorldTexSrvSlot(ut.srvSlot))
                    {
                        harvestedTextureKeys.note(ut.srvSlot, ut.key);
                    }
                    if (refreshSettledGroupTexStats)
                    {
                        texResolverPtr->activeDrawScreenGoalDim = ut.screenGoalDim;
                        refreshReplayedWorldTextureStats(ut.tex, ut.minVsize, ut.srvSlot, ut.isNormal);
                        if (ut.needsAlphaOrMaskBoost && ut.tex != nullptr)
                        {
                            markAndBoostVisibleAlphaOrMaskTex(ut.tex, ut.key, ut.srvSlot);
                        }
                    }
                }
                texResolverPtr->activeDrawScreenGoalDim = savedStatsScreenGoal;
            }
        }
    }
    tSubRetEmitEnd = subPhaseNow();
    tRetainedEmitEnd = step2aInputsNow();

    opaqueRoute = {};
    profileWorldOpaqueInput = profileStep2aInputs && readWorldOpaqueInputRoute();
    worldOpaqueInputEntries = 0;
    worldOpaqueInputDigest = 14695981039346656037ULL;
    if (profileWorldOpaqueInput)
    {
        // Capture values before later renderer stages and after the recorded timing intervals.
        const auto mixByte = [&](U8 value) {
            worldOpaqueInputDigest = (worldOpaqueInputDigest ^ value) * 1099511628211ULL;
        };
        const auto mixWord = [&mixByte](U64 value) {
            for (U32 shift = 0; shift < 64; shift += 8)
            {
                mixByte(static_cast<U8>(value >> shift));
            }
        };
        const auto mixUUID = [&mixByte](const LLUUID& id) {
            for (U8 byte : id.mData)
            {
                mixByte(byte);
            }
        };
        for (auto it = worldOpaqueInputBegin; it != worldOpaqueInputEnd; ++it)
        {
            ++worldOpaqueInputEntries;
            const LLDrawInfo* info = *it;
            mixByte(info != nullptr);
            if (info)
            {
                mixWord(info->mStart);
                mixWord(info->mEnd);
                mixWord(info->mCount);
                mixWord(info->mOffset);
                mixUUID(info->mMaterialID);
                mixUUID(info->mFiredodoOwnerID);
                mixWord(info->mFiredodoFaceMask);
                mixUUID(info->mTexture.notNull() ? info->mTexture->getID() : LLUUID::null);
            }
        }
    }
    const U32 nonAlphaPendingCount = static_cast<U32>(sPendingStaticDraws.size());
    const bool alphaGroupOrderTrial = alphaGroupOrderTrialEnabled();
    U32 particleSpatialGroupsSortedCount = 0u;
    auto* const alphaPassProfile = groupPassProfile(GroupPass::Alpha);
    const auto alphaGroupStart = groupPassNow();
    for (LLSpatialGroup* group : sFrameAlphaGroups)
    {
        const auto* const draws = readGroupPass(*group, GroupPass::Alpha, LLRenderPass::PASS_ALPHA);
        if (alphaPassProfile) observeGroupPassRange(*alphaPassProfile, draws);
        if (!draws) continue;
        LLSpatialPartition* partition = group->getSpatialPartition();
        const bool isParticleGroup = partition &&
            (partition->mPartitionType == LLViewerRegion::PARTITION_PARTICLE ||
             partition->mPartitionType == LLViewerRegion::PARTITION_HUD_PARTICLE);
        bool isAttachmentBridgeGroup = false;
        bool isFlexibleBridgeGroup = false;
        if (partition != nullptr)
        {
            if (LLSpatialBridge* alphaBr = partition->asBridge())
            {
                LLViewerObject* brObj = (alphaBr->mDrawable != nullptr) ? alphaBr->mDrawable->getVObj() : nullptr;
                if (brObj && !brObj->isDead() && brObj->isAttachment() && !brObj->isHUDAttachment())
                {
                    isAttachmentBridgeGroup = true;
                }
                for (auto eIt = group->getDataBegin(), eEnd = group->getDataEnd(); eIt != eEnd; ++eIt)
                {
                    const LLViewerOctreeEntry* octE = eIt->get();
                    LLDrawable* ed = octE ? static_cast<LLDrawable*>(octE->getDrawable()) : nullptr;
                    LLVOVolume* ev = (ed && !ed->isDead()) ? ed->getVOVolume() : nullptr;
                    if (ev && ev->isFlexibleFast())
                    {
                        isFlexibleBridgeGroup = true;
                        break;
                    }
                }
            }
        }
        const bool rankAlphaGroup =
            (alphaGroupOrderTrial && partition && partition->mRenderByGroup) || isParticleGroup;
        U32 curParticleGroupId = 0u;
        std::uint64_t curSpatialGroupKey = 0u;
        bool groupHasContinuousBoundsCenter = false;
        std::array<float, 3> groupContinuousBoundsCenter{0.0f, 0.0f, 0.0f};
        if (isParticleGroup)
        {
            ++particleSpatialGroupsSortedCount;
            curParticleGroupId = particleSpatialGroupsSortedCount;
            curSpatialGroupKey = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(group));
            if (const LLVector4a* gb = group->getBounds())
            {
                const F32* bc = gb[0].getF32ptr();
                if (bc && std::isfinite(bc[0]) && std::isfinite(bc[1]) && std::isfinite(bc[2]))
                {
                    groupHasContinuousBoundsCenter = true;
                    groupContinuousBoundsCenter = {bc[0], bc[1], bc[2]};
                }
            }
        }
        bool groupHasOctreeCenter = false;
        std::array<float, 3> groupOctreeCenter{0.0f, 0.0f, 0.0f};
        if (const auto* octNode = group->getOctreeNode())
        {
            const F32* oc = octNode->getCenter().getF32ptr();
            if (std::isfinite(oc[0]) && std::isfinite(oc[1]) && std::isfinite(oc[2]))
            {
                groupHasOctreeCenter = true;
                groupOctreeCenter = {oc[0], oc[1], oc[2]};
            }
        }
        for (const auto& infoPtr : *draws)
        {
            LLDrawInfo* info = infoPtr.get();
            const bool watched = inspectGroupPassDraws && observeGroupPassDraw(*alphaPassProfile, info);
            if (info && sRetainedHandledDrawInfos.contains(info))
            {
                continue;
            }
            if (info && info->mCount >= 3u && info->mVertexBuffer.notNull() &&
                info->mEnd >= info->mStart &&
                !isVbRangeRendered(info->mVertexBuffer.get(), info->mStart, info->mEnd))
            {
                LLVertexBuffer* vbPtr = info->mVertexBuffer.get();
                const std::uint16_t ownerDecIdx = isParticleGroup
                    ? 0u
                    : sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(info, 0u, 0u);
                if (ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
                {
                    const auto& dec = sRoFrameAvatarDecisions[ownerDecIdx];
                    if (!dec.isSelf && dec.isBakingImpostorThisFrame && !dec.isInvisible && !dec.isJellyDoll && !dec.isCloudUnready)
                    {
                        sRoFrameAvatarBakeReplays[ownerDecIdx].push_back(
                            BakedStep2aReplayDraw{info, LLRenderPass::PASS_ALPHA, 2u, LLDrawPool::POOL_ALPHA, false});
                    }
                    if ((!dec.isSelf && (dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready || dec.suppress3DInMainView)) ||
                        (dec.isSelf && !retainMouselookHiddenSelfDraws && isSelfDrawInfoHiddenInMouselook(info, 0u)))
                    {
                        markVbRangeRendered(vbPtr, info->mStart, info->mEnd);
                        continue;
                    }
                }
                const bool rankThisDraw = (rankAlphaGroup || info->mFullbright) && !info->mAvatar.notNull();
                const U32 alphaGroupOrder = rankThisDraw
                    ? (static_cast<U32>(sPendingStaticDraws.size()) - nonAlphaPendingCount) + 1u
                    : 0u;
                const bool useStableCellAnchor =
                    (isParticleGroup || info->mFullbright) &&
                    info->mModelMatrix == nullptr &&
                    !info->mAvatar.notNull();
                bool hasStableAnchor = false;
                std::array<float, 3> stableAnchorWorld{0.0f, 0.0f, 0.0f};
                float rawAlphaDistSq = 0.0f;
                if (isParticleGroup && groupHasContinuousBoundsCenter)
                {
                    // PART-RC3: Anchor particle sort to continuous group->mBounds[0] center instead of 8-32m jumping octree cell center!
                    hasStableAnchor = (info->mModelMatrix == nullptr && !info->mAvatar.notNull());
                    stableAnchorWorld = groupContinuousBoundsCenter;
                    const float dx = groupContinuousBoundsCenter[0] - camOriginArr[0];
                    const float dy = groupContinuousBoundsCenter[1] - camOriginArr[1];
                    const float dz = groupContinuousBoundsCenter[2] - camOriginArr[2];
                    rawAlphaDistSq = dx * dx + dy * dy + dz * dz;
                }
                else if (useStableCellAnchor && groupHasOctreeCenter)
                {
                    hasStableAnchor = true;
                    stableAnchorWorld = groupOctreeCenter;
                    const float dx = groupOctreeCenter[0] - camOriginArr[0];
                    const float dy = groupOctreeCenter[1] - camOriginArr[1];
                    const float dz = groupOctreeCenter[2] - camOriginArr[2];
                    rawAlphaDistSq = dx * dx + dy * dy + dz * dz;
                }
                else
                {
                    const bool savedParticleFlag = texResolverPtr->activeDrawIsParticle;
                    if (isParticleGroup) texResolverPtr->activeDrawIsParticle = true;
                    rawAlphaDistSq = computeDrawInfoCamDistSq(info, camOriginArr);
                    texResolverPtr->activeDrawIsParticle = savedParticleFlag;
                    if (useStableCellAnchor &&
                        !isParticleGroup &&
                        !firedodoIsVboColdCpuEvicted(vbPtr) &&
                        vbPtr->getMappedData() != nullptr &&
                        static_cast<U32>(info->mStart) < vbPtr->getNumVerts())
                    {
                        const LLVector4a* posBase = reinterpret_cast<const LLVector4a*>(vbPtr->getMappedData());
                        const F32* p0 = posBase[info->mStart].getF32ptr();
                        if (p0 && std::isfinite(p0[0]) && std::isfinite(p0[1]) && std::isfinite(p0[2]))
                        {
                            constexpr float kCellMeters = 16.0f;
                            constexpr float kInvCellMeters = 1.0f / kCellMeters;
                            hasStableAnchor = true;
                            stableAnchorWorld = {
                                (std::floor(p0[0] * kInvCellMeters) + 0.5f) * kCellMeters,
                                (std::floor(p0[1] * kInvCellMeters) + 0.5f) * kCellMeters,
                                (std::floor(p0[2] * kInvCellMeters) + 0.5f) * kCellMeters};
                        }
                    }
                }
                sPendingStaticDraws.push_back(
                    PendingStaticDraw{
                        info,
                        reinterpret_cast<std::uintptr_t>(vbPtr),
                        reinterpret_cast<std::uintptr_t>(info->mModelMatrix),
                        2u,
                        static_cast<U32>(LLDrawPool::POOL_ALPHA),
                        std::isfinite(rawAlphaDistSq) ? rawAlphaDistSq : 0.0f,
                        LLRenderPass::PASS_ALPHA,
                        static_cast<U32>(info->mStart),
                        info->mOffset,
                        info->mGLTFMaterial.notNull(),
                        alphaGroupOrder,
                        0u,
                        static_cast<U32>(sPendingStaticDraws.size()),
                        isParticleGroup,
                        hasStableAnchor,
                        stableAnchorWorld,
                        ownerDecIdx,
                        curParticleGroupId,
                        curSpatialGroupKey,
                        !isParticleGroup && (isAttachmentBridgeGroup || ownerDecIdx != 0u),
                        !isParticleGroup && isFlexibleBridgeGroup});
                if (alphaPassProfile)
                {
                    ++alphaPassProfile->effects;
                    alphaPassProfile->watchedEffects += watched;
                }
            }
        }
    }
    if (groupPassSample)
    {
        groupPassSample->alphaMs = std::chrono::duration<F64, std::milli>(groupPassNow() - alphaGroupStart).count();
        groupPassSample->complete = true;
    }
    sFas18Telemetry.particleSpatialGroupsSortedLastFrame.store(
        particleSpatialGroupsSortedCount, std::memory_order_relaxed);
    tStep2aCandidates = std::chrono::steady_clock::now();
    // Order compact indices and preserve opaque-before-alpha admission.
    static thread_local std::vector<U32> sPendingStaticDrawOrder;
    sPendingStaticDrawOrder.resize(sPendingStaticDraws.size());
    for (U32 i = 0u; i < sPendingStaticDrawOrder.size(); ++i)
    {
        sPendingStaticDrawOrder[i] = i;
    }
    const PendingStaticDraw* const pendingDraws = sPendingStaticDraws.data();
    const std::size_t opaqueSplitIdx = std::min<std::size_t>(nonAlphaPendingCount, sPendingStaticDrawOrder.size());
    auto cmpPendingIdx = [pendingDraws, &comparePendingStaticDrawsDeterministic](U32 a, U32 b) noexcept {
        return comparePendingStaticDrawsDeterministic(pendingDraws[a], pendingDraws[b]);
    };
    if (opaqueSplitIdx > 1u)
    {
        std::sort(sPendingStaticDrawOrder.begin(), sPendingStaticDrawOrder.begin() + opaqueSplitIdx, cmpPendingIdx);
    }
    if (sPendingStaticDrawOrder.size() > opaqueSplitIdx + 1u)
    {
        std::sort(sPendingStaticDrawOrder.begin() + opaqueSplitIdx, sPendingStaticDrawOrder.end(), cmpPendingIdx);
    }
    const U32* const pendingOrder = sPendingStaticDrawOrder.data();

    tStep2aSorted = std::chrono::steady_clock::now();
    // The candidate scan has already finished. Sample the resolution of this
    // same slow moving frame, with a cooldown on the per-draw clocks.
    static thread_local U32 lastMotionDetailFrame = 0u;
    const bool sampleSlowMovingView = movingInteractiveView && frameNum - lastMotionDetailFrame >= 12u &&
        (sPrevStep2aWasSlow || tStep2aCandidates - tStep2aStart >= std::chrono::milliseconds(4));
    if (profileStep2a || periodicSampleFrame || sampleSlowMovingView)
    {
        if (movingInteractiveView) lastMotionDetailFrame = frameNum;
        step2aResolutionProfile.enabled = true;
        step2aResolutionProfile.pendingDraws = static_cast<U32>(sPendingStaticDraws.size());
        activeStep2aProfile = &step2aResolutionProfile;
    }
    auto applyStableAlphaAnchorToDraw = [&](D3D12NativeMeshDrawItem& d, const PendingStaticDraw& item) noexcept {
        if (!item.hasStableAlphaAnchor || item.info == nullptr || item.info->mModelMatrix != nullptr)
        {
            return;
        }
        if (d.pipelineKind != 2u || (d.materialFlags & 128u) != 0u)
        {
            return;
        }
        const float newLcX = (item.stableAlphaAnchorWorld[0] - camOriginArr[0]) - d.worldMatrixCamRel[3];
        const float newLcY = (item.stableAlphaAnchorWorld[1] - camOriginArr[1]) - d.worldMatrixCamRel[7];
        const float newLcZ = (item.stableAlphaAnchorWorld[2] - camOriginArr[2]) - d.worldMatrixCamRel[11];
        const float shiftX = std::fabs(d.localCenter[0] - newLcX);
        const float shiftY = std::fabs(d.localCenter[1] - newLcY);
        const float shiftZ = std::fabs(d.localCenter[2] - newLcZ);
        if (std::isfinite(shiftX) && std::isfinite(shiftY) && std::isfinite(shiftZ) &&
            shiftX < 64.0f && shiftY < 64.0f && shiftZ < 64.0f)
        {
            d.hasLocalCenter = true;
            d.localCenter = {newLcX, newLcY, newLcZ};
            d.worldHalfExtents[0] += shiftX;
            d.worldHalfExtents[1] += shiftY;
            d.worldHalfExtents[2] += shiftZ;
        }
    };

    auto recordCapturedCandidateDraw = [&](const LLDrawInfo* diKey,
                                           std::size_t drawIndex,
                                           std::uint64_t velKey,
                                           std::uint64_t dKey) {
        if (sCandidateGroupsToRetain.empty() || !diKey || !sCandidateRetainDrawInfos.contains(diKey))
        {
            return;
        }
        sCapturedCandidateDraws[diKey].push_back({drawIndex, velKey, dKey});
    };

    // Slow draw resolution is only known after the item loop. Keep measurements of
    // the first 256 fallbacks even on frames that missed the periodic detail sampler.
    // Retained draws and successful worker hits pay no extra per-draw clocks here.
    constexpr U32 kFallbackDetailLimit = 256u;
    resetStep2aMeshStages();
    setStep2aArenaReserveHint(0u, 0u);
    D3D12Step2aResolutionProfile fallbackDetail{};
    double workerSetupMs = 0.0;
    auto executeSequentialStep2aItem = [&](const PendingStaticDraw& item) {
        if (step2aResolutionProfile.sequentialDraws == 0u && sPendingStaticDraws.size() >= 4u)
        {
            // Bound the lookahead even when a busy region has many cached worker hits.
            U64 vertices = 0u, indices = 0u;
            const auto count = std::min<std::size_t>(sPendingStaticDraws.size(), 256u);
            for (std::size_t n = 0; n < count; ++n)
            {
                const auto* info = sPendingStaticDraws[pendingOrder[n]].info;
                if (!info || info->mEnd < info->mStart) continue;
                vertices += static_cast<U64>(info->mEnd) - info->mStart + 1u;
                indices += info->mCount;
            }
            setStep2aArenaReserveHint(vertices, indices);
        }
        ++step2aResolutionProfile.sequentialDraws;
        struct RestoreDetail
        {
            D3D12Step2aResolutionProfile*& active;
            D3D12Step2aResolutionProfile* previous;
            ~RestoreDetail() { active = previous; }
        } restore{activeStep2aProfile, activeStep2aProfile};
        if (!activeStep2aProfile && fallbackDetail.sequentialDraws < kFallbackDetailLimit)
        {
            ++fallbackDetail.sequentialDraws;
            activeStep2aProfile = &fallbackDetail;
        }
        const Step2aCpuScope sequentialDraw(activeStep2aProfile ? &activeStep2aProfile->sequentialDrawMs : nullptr);
        activeHarvestAvatarDecIdx = item.ownerDecisionIdx;
        activeHarvestIsAttachment = item.isAttachmentDraw;
        activeHarvestIsFlexible = item.isFlexibleDraw;
        activeHarvestParticleGroupId = item.particleGroupId;
        activeHarvestParticleSpatialGroupKey = item.spatialGroupKey;
        const bool captureSeqCand = !sCandidateGroupsToRetain.empty() && item.info && sCandidateRetainDrawInfos.contains(item.info);
        if (item.passType != LLRenderPass::PASS_ALPHA)
        {
            activeHarvestPassType = item.passType;
            activeHarvestIsParticle = item.isParticleDraw;
            const std::size_t firstDraw = mergedDraws.size();
            appendDrawInfoBatch(item.info, false, item.passDrawMode, nullptr, nullptr, item.passPoolType, 0u, item.distSq);
            if (profileWorldStaticInputs) noteWorldInputAppends(item.passType, item.info, firstDraw);
            activeHarvestIsParticle = false;
            if (item.opaqueMapOrder != 0u)
            {
                for (std::size_t i = firstDraw; i < mergedDraws.size(); ++i)
                {
                    auto& draw = mergedDraws[i];
                    if (draw.pipelineKind == 0u && (draw.materialFlags & (32u | 128u)) == 32u && !draw.isWater && !draw.isTerrain)
                    {
                        draw.opaqueMapOrder = item.opaqueMapOrder;
                    }
                }
            }
            if (captureSeqCand)
            {
                for (std::size_t i = firstDraw; i < mergedDraws.size(); ++i)
                {
                    const std::uint64_t vk = (i < mergedDrawVelocityKeys.size()) ? mergedDrawVelocityKeys[i] : 0u;
                    recordCapturedCandidateDraw(item.info, i, vk, 0u);
                }
            }
        }
        else
        {
            activeHarvestPassType = 0u;
            if (!item.info || !item.info->mVertexBuffer.notNull() ||
                isVbRangeRendered(item.info->mVertexBuffer.get(), item.info->mStart, item.info->mEnd))
            {
                activeHarvestParticleGroupId = 0u;
                activeHarvestParticleSpatialGroupKey = 0u;
                activeHarvestAvatarDecIdx = 0u;
                activeHarvestIsAttachment = false;
                activeHarvestIsFlexible = false;
                return;
            }
            activeHarvestIsParticle = item.isParticleDraw;
            const std::size_t firstDraw = mergedDraws.size();
            appendDrawInfoBatch(item.info, false, 2u, nullptr, nullptr, LLDrawPool::POOL_ALPHA, 0u, item.distSq);
            activeHarvestIsParticle = false;
            for (std::size_t i = firstDraw; i < mergedDraws.size(); ++i)
            {
                auto& draw = mergedDraws[i];
                if (draw.pipelineKind == 2u && (draw.materialFlags & 128u) == 0u)
                {
                    if (item.alphaGroupOrder != 0u)
                    {
                        draw.alphaGroupOrder = item.alphaGroupOrder;
                    }
                    applyStableAlphaAnchorToDraw(draw, item);
                }
                if (captureSeqCand)
                {
                    const std::uint64_t vk = (i < mergedDrawVelocityKeys.size()) ? mergedDrawVelocityKeys[i] : 0u;
                    recordCapturedCandidateDraw(item.info, i, vk, 0u);
                }
            }
        }
        activeHarvestParticleGroupId = 0u;
        activeHarvestParticleSpatialGroupKey = 0u;
        activeHarvestAvatarDecIdx = 0u;
        activeHarvestIsAttachment = false;
        activeHarvestIsFlexible = false;
    };

    if (sPendingStaticDraws.size() >= 64u && !showDebugAlpha && tracedPbrFace == nullptr && !traceWorldTextureDemand)
    {
        struct Step2aMultiSubDraw
        {
            D3D12NativeMeshDrawItem draw{};
            std::uint64_t velocityKey = 0u;
            LLViewerTexture* tex = nullptr;
            U64 texKey = 0u;
            U32 texSlot = 2u;
            U32 prevTexTargetExt = 0u;
            U32 basePipelineKind = 0u;
            float baseAlphaCutoff = 0.0f;
            bool skipSubDraw = false;
            bool workerMarkedAlphaMask = false;
        };
        struct Step2aResolvedEntry
        {
            bool fastHit = false;
            bool isMultiTexHit = false;
            bool skipDrawEmission = false;
            bool needsLightweightTexPoll = false;
            bool screenGoalEscalated = false;
            bool hasFallbackOrMissingTexSlot = false;
            bool promotedOrReadyTexSlot = false;
            bool slotChangedSinceDesc = false;
            bool workerMarkedAlphaMask = false;
            bool requiresPrimaryAlpha = false;
            bool isPbrMatDraw = false;
            bool canPromoteBlinnAlpha = false;
            bool canAutoPromoteMask = false;
            bool canDemoteOpaqueBc1Alpha = false;
            bool geomFurShell = false;
            firedodo_d3d12_fur_shell_class::FurShellTier geomFurShellTier =
                firedodo_d3d12_fur_shell_class::FurShellTier::FineKnit;
            std::shared_ptr<const firedodo_d3d12_fur_shell_class::FurShellCollapseData> furShellCollapse;
            float autoMaskCutoff = 0.5f;
            U32 basePipelineKind = 0u;
            float baseAlphaCutoff = 0.0f;
            U32 multiSubOffset = 0u;
            U32 multiSubCount = 0u;
            U32 totalSubIndexCount = 0u;
            LLVertexBuffer* vb = nullptr;
            U16 vStart = 0u;
            U16 vEnd = 0u;
            U32 vCount = 0u;
            U32 screenGoalDim = 1024u;
            U32 prevScreenGoalDim = 0u;
            U32 prevTexTargetExt = 0u;
            U32 prevNormTargetExt = 0u;
            U32 prevOrmTargetExt = 0u;
            U32 prevEmTargetExt = 0u;
            std::uint64_t drawKey = 0u;
            std::uint64_t sliceCacheKey = 0u;
            std::uint64_t velocityKey = 0u;
            U32 texSlot = 0u;
            U32 normalSlot = 0u;
            U32 ormSlot = 0u;
            U32 emissiveSlot = 0u;
            U64 texKey = 0u;
            U64 normalKey = 0u;
            U64 ormKey = 0u;
            U64 emissiveKey = 0u;
            LLViewerTexture* primaryTex = nullptr;
            LLViewerTexture* normalTex = nullptr;
            LLViewerTexture* ormTex = nullptr;
            LLViewerTexture* emissiveTex = nullptr;
            float primaryMinVsize = 0.0f;
            float secondaryMinVsize = 0.0f;
            bool hasPbrRoleUvPair = false;
            PbrRoleUvPair pbrRoleUvPair{};
            std::uint16_t ownerDecisionIdx = 0u;
            std::array<float, 3> exactWorldTrans{};
            D3D12NativeMeshDrawItem draw{};
        };
        struct WorkerHarvestChunk
        {
            std::vector<Step2aResolvedEntry> entries;
            std::vector<Step2aMultiSubDraw> multiSubDraws;
            std::array<DirectMatHashSlot, 256u> matHashCache{};
            U32 workerVisibleAlphaMarked = 0u;
        };
        static thread_local std::vector<WorkerHarvestChunk> sStep2aWorkerChunks;
        constexpr std::size_t kStep2aChunkSize = 64u;
        const std::size_t pendingCount = sPendingStaticDraws.size();
        const std::size_t chunkCount = (pendingCount + kStep2aChunkSize - 1u) / kStep2aChunkSize;
        if (sStep2aWorkerChunks.size() < chunkCount)
        {
            sStep2aWorkerChunks.resize(chunkCount);
        }
        WorkerHarvestChunk* const chunksPtr = sStep2aWorkerChunks.data();
        const auto* const mainHiddenHeadsPtr = &hiddenVbIntervalHeads;
        const auto* const mainHiddenNodesPtr = &hiddenVbIntervalNodes;
        const auto* const mainGlowHeadsPtr = &glowVbIntervalHeads;
        const auto* const mainGlowNodesPtr = &glowVbIntervalNodes;
        const auto& roSliceCache = staticVboSliceCache;
        const auto& roAttOwners = sRoFrameAttachmentOwners;
        const auto& roMovingMatPtrs = sFrameMovingMatPtrs;
        const std::uint64_t curStaticArenaGen = sStaticArenaGeneration;
        const auto& stShared = nativeCutoverState();
        const U32 curStep2aWorldTexCommitEpoch = stShared.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
        const F32* const* const roRegionMatsPtr = sStaticRegionRenderMatPtrs.data();
        const std::size_t roRegionMatsCount = sStaticRegionRenderMatPtrs.size();
        sRoWorldTexKeyToSlot.rebuildIfNeeded(stShared);
        const auto& roTexKeyToSlot = sRoWorldTexKeyToSlot;
        const U32 warmupPollInterval = allowWarmupPollBurst ? 4u : 8u;

        auto doesMainHiddenOverlap = [mainHiddenHeadsPtr, mainHiddenNodesPtr](
            const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept -> bool {
            if (mainHiddenNodesPtr->empty() || !vb) return false;
            const S32* headPtr = mainHiddenHeadsPtr->findPtr(vb);
            for (S32 idx = headPtr ? *headPtr : -1;
                 idx >= 0;
                 idx = (*mainHiddenNodesPtr)[static_cast<std::size_t>(idx)].nextIdx)
            {
                const auto& iv = (*mainHiddenNodesPtr)[static_cast<std::size_t>(idx)];
                if (vStart <= iv.vEnd && vEnd >= iv.vStart)
                {
                    return true;
                }
            }
            return false;
        };
        auto doesMainGlowOverlap = [mainGlowHeadsPtr, mainGlowNodesPtr](
            const LLVertexBuffer* vb, U32 vStart, U32 vEnd) noexcept -> bool {
            if (mainGlowNodesPtr->empty() || !vb) return false;
            const S32* headPtr = mainGlowHeadsPtr->findPtr(vb);
            for (S32 idx = headPtr ? *headPtr : -1;
                 idx >= 0;
                 idx = (*mainGlowNodesPtr)[static_cast<std::size_t>(idx)].nextIdx)
            {
                const auto& iv = (*mainGlowNodesPtr)[static_cast<std::size_t>(idx)];
                if (vStart <= iv.vEnd && vEnd >= iv.vStart)
                {
                    return true;
                }
            }
            return false;
        };

        auto resolveStep2aDescSlotLockFree = [&stShared, &roTexKeyToSlot](
            U32 cachedSlot,
            U64 expectedKey,
            U32 targetExt,
            U32 fallbackSlot,
            bool isNormalRole,
            U32& outResolvedSlot,
            bool& outIsFull) noexcept {
            if (expectedKey == 0u)
            {
                outResolvedSlot = firedodoIsWorldTexSrvSlot(cachedSlot) ? fallbackSlot : cachedSlot;
                outIsFull = true;
                return;
            }
            U32 resolvedSlot = fallbackSlot;
            const U32 wiCached = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
            if (wiCached < kDirectNativeWorldTexSlotCount &&
                stShared.directPresentWorldTexKeyAtomic[wiCached].load(std::memory_order_acquire) == expectedKey &&
                (isNormalRole ||
                 stShared.directPresentWorldTexFormat[wiCached] != static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)))
            {
                resolvedSlot = cachedSlot;
            }
            else
            {
                const U32 foundSlot = roTexKeyToSlot.findSrvSlot(stShared, expectedKey, isNormalRole);
                if (foundSlot != 0u)
                {
                    resolvedSlot = foundSlot;
                }
            }
            outResolvedSlot = resolvedSlot;
            const U32 wiRes = firedodoWorldTexSrvSlotToPoolIdx(resolvedSlot);
            if (wiRes < kDirectNativeWorldTexSlotCount)
            {
                const U32 srcExt = stShared.directPresentWorldTexSrcExtentAtomic[wiRes].load(std::memory_order_acquire);
                outIsFull = (srcExt > 0u && srcExt >= targetExt);
            }
            else
            {
                outIsFull = false;
            }
        };

        auto buildSliceWorldMatAndExtents = [&](
            const LLMatrix4* modelMatPtr,
            bool usesModelOrigin,
            const std::array<float, 3>& refOrigin,
            const std::array<float, 3>& lMin,
            const std::array<float, 3>& lMax,
            std::array<float, 16>& outWorldMatCamRel,
            std::array<float, 3>& outHalfExtents,
            bool& outPositiveDet,
            U64& outWorldTransformHash,
            std::array<float, 3>& outExactWorldTrans) noexcept {
            outPositiveDet = true;
            const F32* mm = modelMatPtr ? &modelMatPtr->mMatrix[0][0] : nullptr;
            outWorldTransformHash = computeStaticWorldTransformHashFromSliceMm(mm, usesModelOrigin, refOrigin);
            if (mm)
            {
                outWorldMatCamRel = {
                    mm[0], mm[4], mm[8],  mm[12] - camOriginArr[0],
                    mm[1], mm[5], mm[9],  mm[13] - camOriginArr[1],
                    mm[2], mm[6], mm[10], mm[14] - camOriginArr[2],
                    0.0f,  0.0f,  0.0f,   1.0f};
                if (!usesModelOrigin)
                {
                    outExactWorldTrans = {
                        mm[0] * refOrigin[0] + mm[4] * refOrigin[1] + mm[8] * refOrigin[2] + mm[12],
                        mm[1] * refOrigin[0] + mm[5] * refOrigin[1] + mm[9] * refOrigin[2] + mm[13],
                        mm[2] * refOrigin[0] + mm[6] * refOrigin[1] + mm[10] * refOrigin[2] + mm[14]};
                    outWorldMatCamRel[3] =
                        outWorldMatCamRel[0] * refOrigin[0] +
                        outWorldMatCamRel[1] * refOrigin[1] +
                        outWorldMatCamRel[2] * refOrigin[2] +
                        outWorldMatCamRel[3];
                    outWorldMatCamRel[7] =
                        outWorldMatCamRel[4] * refOrigin[0] +
                        outWorldMatCamRel[5] * refOrigin[1] +
                        outWorldMatCamRel[6] * refOrigin[2] +
                        outWorldMatCamRel[7];
                    outWorldMatCamRel[11] =
                        outWorldMatCamRel[8] * refOrigin[0] +
                        outWorldMatCamRel[9] * refOrigin[1] +
                        outWorldMatCamRel[10] * refOrigin[2] +
                        outWorldMatCamRel[11];
                }
                else
                {
                    outExactWorldTrans = {mm[12], mm[13], mm[14]};
                }
                const float det3x3 =
                    mm[0] * (mm[5] * mm[10] - mm[6] * mm[9]) -
                    mm[1] * (mm[4] * mm[10] - mm[6] * mm[8]) +
                    mm[2] * (mm[4] * mm[9] - mm[5] * mm[8]);
                outPositiveDet = std::isfinite(det3x3) && det3x3 > 0.0f;
            }
            else
            {
                outExactWorldTrans = refOrigin;
                outWorldMatCamRel = {
                    1.0f, 0.0f, 0.0f, refOrigin[0] - camOriginArr[0],
                    0.0f, 1.0f, 0.0f, refOrigin[1] - camOriginArr[1],
                    0.0f, 0.0f, 1.0f, refOrigin[2] - camOriginArr[2],
                    0.0f, 0.0f, 0.0f, 1.0f};
            }
            const RenderedPbrWorldBox wb = computeWorldBoxFromLocalExtents(lMin, lMax, mm);
            outHalfExtents = {
                0.5f * std::fabs(wb.maxW[0] - wb.minW[0]),
                0.5f * std::fabs(wb.maxW[1] - wb.minW[1]),
                0.5f * std::fabs(wb.maxW[2] - wb.minW[2])};
        };

        static thread_local std::vector<FrameVboStampPair> sPendingStaticVboStamps;
        sPendingStaticVboStamps.resize(pendingCount);
        LLVertexBuffer* prevStampVb = nullptr;
        FrameVboStampPair prevStampVal{};
        for (std::size_t pi = 0u; pi < pendingCount; ++pi)
        {
            const PendingStaticDraw& item = pendingDraws[pendingOrder[pi]];
            LLVertexBuffer* pVb = (item.info && !item.isParticleDraw) ? item.info->mVertexBuffer.get() : nullptr;
            FrameVboStampPair& stp = sPendingStaticVboStamps[pi];
            if (!pVb)
            {
                stp.serial = 0u;
                stp.epoch = 0u;
            }
            else if (pVb == prevStampVb)
            {
                stp = prevStampVal;
            }
            else
            {
                stp.serial = 0u;
                stp.epoch = 0u;
                queryVboSerialAndEpochCached(pVb, stp.serial, stp.epoch);
                prevStampVb = pVb;
                prevStampVal = stp;
            }
        }
        const FrameVboStampPair* const pendingVboStampsPtr = sPendingStaticVboStamps.data();

        const auto workerStart = Step2aCpuScope::Clock::now();
        workerSetupMs = std::chrono::duration<double, std::milli>(workerStart - tStep2aSorted).count();
        sD3D12MultiCoreWorkerCount = FiredodoD3D12MultiCorePool::instance().workerCount();
        FiredodoD3D12MultiCorePool::instance().parallelFor(
            chunkCount,
            [&, pendingVboStampsPtr](std::size_t chunkIdx) {
                const std::size_t startIdx = chunkIdx * kStep2aChunkSize;
                const std::size_t endIdx = std::min<std::size_t>(pendingCount, startIdx + kStep2aChunkSize);
                const std::size_t localCount = endIdx - startIdx;
                WorkerHarvestChunk& chunk = chunksPtr[chunkIdx];
                if (chunk.entries.size() != localCount)
                {
                    chunk.entries.resize(localCount);
                }
                chunk.multiSubDraws.clear();
                chunk.workerVisibleAlphaMarked = 0u;

                for (std::size_t li = 0u; li < localCount; ++li)
                {
                    const std::size_t globalIdx = startIdx + li;
                    const PendingStaticDraw& item = pendingDraws[pendingOrder[globalIdx]];
                    Step2aResolvedEntry& out = chunk.entries[li];
                    out.fastHit = false;
                    LLDrawInfo* info = item.info;
                    if (!info ||
                        item.isParticleDraw ||
                        item.isFlexibleDraw ||
                        info->mCount < 3u ||
                        !info->mVertexBuffer.notNull() ||
                        info->mSkinInfo.notNull() ||
                        info->mAvatar.notNull() ||
                        info->mTextureList.size() > kMaxFastDrawSubBatches)
                    {
                        continue;
                    }
                    LLVertexBuffer* vb = info->mVertexBuffer.get();
                    if (!vb || !vb->hasDataType(LLVertexBuffer::TYPE_VERTEX))
                    {
                        continue;
                    }
                    const bool vbColdEvicted = firedodoIsVboColdCpuEvicted(vb);
                    if (!vbColdEvicted && (!vb->getMappedData() || !vb->getMappedIndices()))
                    {
                        continue;
                    }
                    const U32 vStart = info->mStart;
                    const U32 vEnd = info->mEnd;
                    const U32 numVertsTotal = vb->getNumVerts();
                    const U32 numIdxTotal = vb->getNumIndices();
                    if (vStart >= numVertsTotal || vEnd >= numVertsTotal || vEnd < vStart)
                    {
                        continue;
                    }
                    const U32 vCount = (vEnd - vStart) + 1u;
                    const U32 iOffset = info->mOffset;
                    const U32 trimmedICount = (static_cast<U32>(info->mCount) / 3u) * 3u;
                    if (vCount < 3u || vCount > 65536u || trimmedICount < 3u ||
                        static_cast<std::size_t>(iOffset) + static_cast<std::size_t>(trimmedICount) > static_cast<std::size_t>(numIdxTotal))
                    {
                        continue;
                    }

                    const FrameVboStampPair& preStamp = pendingVboStampsPtr[globalIdx];
                    const uint64_t curVboSerial = preStamp.serial;
                    const uint32_t curVboEpoch = preStamp.epoch;
                    if (curVboSerial == 0u)
                    {
                        continue;
                    }

                    const U32 effPassDrawMode = (item.passType == LLRenderPass::PASS_ALPHA) ? 2u : item.passDrawMode;
                    const U32 effPassPoolType = (item.passType == LLRenderPass::PASS_ALPHA)
                        ? static_cast<U32>(LLDrawPool::POOL_ALPHA)
                        : item.passPoolType;
                    const F32* texMat = info->mTextureMatrix ? &info->mTextureMatrix->mMatrix[0][0] : nullptr;
                    if (texMat != nullptr)
                    {
                        firedodoPinVboPreventColdCpuEviction(vb);
                        if (vbColdEvicted)
                        {
                            continue;
                        }
                    }
                    LLViewerTexture* curPrimTex = info->mGLTFMaterial.notNull()
                        ? info->mGLTFMaterial->mBaseColorTexture.get()
                        : (info->mTexture.get()
                               ? info->mTexture.get()
                               : (!info->mTextureList.empty() ? info->mTextureList[0].get() : nullptr));
                    LLViewerTexture* curNormTex = info->mGLTFMaterial.notNull()
                        ? info->mGLTFMaterial->mNormalTexture.get()
                        : info->mNormalMap.get();
                    LLViewerTexture* curOrmTex = info->mGLTFMaterial.notNull()
                        ? info->mGLTFMaterial->mMetallicRoughnessTexture.get()
                        : info->mSpecularMap.get();
                    LLViewerTexture* curEmTex = info->mGLTFMaterial.notNull()
                        ? info->mGLTFMaterial->mEmissiveTexture.get()
                        : nullptr;

                    const bool clipped = doesMainHiddenOverlap(vb, vStart, vEnd);
                    // Fast draw descriptors describe uncut indices. A clipped legacy slice can
                    // still be replayed below if its arena data matches this frame's intervals.
                    const FastDrawInfoSliceDesc* desc = clipped ? nullptr : findFastDrawInfoDescLockFree(info);
                    if (!staticArenaDescIsLive(desc)) desc = nullptr;
                    if (info->mTextureList.size() > 1u)
                    {
                        const U32 curNumTexList = static_cast<U32>(std::min<std::size_t>(info->mTextureList.size(), 32u));
                        if (desc &&
                            desc->hasMultiTexSubBatches &&
                            desc->subBatchCount > 0u &&
                            desc->subBatchCount <= kMaxFastDrawSubBatches &&
                            desc->numTextureListExpected == curNumTexList &&
                            (vb->getTypeMask() & LLVertexBuffer::MAP_TEXTURE_INDEX) != 0u &&
                            info->mGLTFMaterial.isNull() &&
                            desc->arenaGeneration == curStaticArenaGen &&
                            desc->vb == vb &&
                            desc->vboSerial == curVboSerial &&
                            desc->vboEpoch == curVboEpoch &&
                            desc->vStart == info->mStart &&
                            desc->vEnd == info->mEnd &&
                            desc->iOffset == iOffset &&
                            desc->iCount == trimmedICount &&
                            desc->passDrawMode == effPassDrawMode &&
                            desc->passPoolType == effPassPoolType &&
                            desc->gltfMatPtr == nullptr &&
                            desc->legacyMatPtr == info->mMaterial.get() &&
                            desc->bump == info->mBump &&
                            desc->shiny == info->mShiny &&
                            desc->fullbright == info->mFullbright &&
                            desc->hasGlow == (info->mHasGlow || doesMainGlowOverlap(vb, vStart, vEnd)) &&
                            desc->blendFuncSrc == static_cast<std::uint8_t>(info->mBlendFuncSrc) &&
                            desc->blendFuncDst == static_cast<std::uint8_t>(info->mBlendFuncDst) &&
                            desc->infoAlphaMaskCutoff == info->mAlphaMaskCutoff &&
                            desc->primaryTexPtr == curPrimTex &&
                            desc->normalTexPtr == curNormTex &&
                            desc->ormTexPtr == curOrmTex &&
                            computeFastDrawMatStateHashWithCache(
                                info, chunk.matHashCache.data(), chunk.matHashCache.size() - 1u) == desc->gltfStateHash)
                        {
                            const bool epochUnchangedFullM =
                                (desc->texSlotCommitEpoch == curStep2aWorldTexCommitEpoch) && !desc->warmupPending;
                            U32 resNormM = desc->normalSlot, resOrmM = desc->ormSlot, resEmM = desc->emissiveSlot;
                            bool normFullM = true, ormFullM = true, emFullM = true;
                            if (!epochUnchangedFullM)
                            {
                                resNormM = 0u; resOrmM = 0u; resEmM = 0u;
                                normFullM = false; ormFullM = false; emFullM = false;
                                resolveStep2aDescSlotLockFree(
                                    desc->normalSlot, desc->normalKey, desc->normalTargetExt, 0u, true, resNormM, normFullM);
                                resolveStep2aDescSlotLockFree(
                                    desc->ormSlot, desc->ormKey, desc->ormTargetExt, 0u, false, resOrmM, ormFullM);
                                resolveStep2aDescSlotLockFree(
                                    desc->emissiveSlot, desc->emissiveKey, desc->emissiveTargetExt, 0u, false, resEmM, emFullM);
                            }
                            const std::array<float, 6> multiGpuTexMat = (texMat != nullptr)
                                ? extractGpuTexMatrix2x3(
                                      texMat,
                                      desc->hasGltfBaseUvXform,
                                      desc->gltfBaseUvParams[0],
                                      desc->gltfBaseUvParams[1],
                                      desc->gltfBaseUvParams[2],
                                      desc->gltfBaseUvParams[3],
                                      desc->gltfBaseUvParams[4])
                                : std::array<float, 6>{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
                            const bool multiHasGpuTexMat =
                                (texMat != nullptr) && !firedodoIsIdentityTexMatrix2x3(multiGpuTexMat);
                            U32 multiMatFlags = desc->baseMatFlags & ~(1u | 2u | 4u | 8u | kPbrAuthoredTextureAnimation | kMatFlagHasTexMatrix2x3);
                            if (texMat != nullptr) multiMatFlags |= kPbrAuthoredTextureAnimation;
                            if (multiHasGpuTexMat) multiMatFlags |= kMatFlagHasTexMatrix2x3;
                            if (resNormM != 0u) multiMatFlags |= 1u;
                            if (resOrmM != 0u) multiMatFlags |= 8u;

                            bool allSubsValid = true;
                            bool allSubsFull = true;
                            bool anySubFallbackSlot = false;
                            bool anySubSlotChanged = false;
                            bool anySubGoalEscalated = false;
                            std::array<float, 16> worldMatCamRel{};
                            std::array<float, 3> halfExtents{};
                            std::array<float, 3> exactWorldTrans{};
                            bool positiveDet = true;
                            U64 fastWorldTransformHash = 0u;
                            buildSliceWorldMatAndExtents(
                                info->mModelMatrix,
                                desc->usesModelOrigin,
                                desc->refOrigin,
                                desc->localMinE,
                                desc->localMaxE,
                                worldMatCamRel,
                                halfExtents,
                                positiveDet,
                                fastWorldTransformHash,
                                exactWorldTrans);
                            const F32* mmRaw = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
                            const bool fastDynCaster =
                                (mmRaw != nullptr && roMovingMatPtrs.contains(mmRaw)) ||
                                (info->mTextureMatrix != nullptr) ||
                                (effPassPoolType == LLDrawPool::POOL_TREE);
                            const float curWorldRad = (info->mModelMatrix == nullptr && desc->worldRadius > 0.0f)
                                ? desc->worldRadius
                                : std::max(0.15f, std::sqrt(
                                      halfExtents[0] * halfExtents[0] +
                                      halfExtents[1] * halfExtents[1] +
                                      halfExtents[2] * halfExtents[2]));
                            const bool multiMaskOrFol =
                                (effPassDrawMode == 1u) ||
                                (item.passType == LLRenderPass::PASS_ALPHA_MASK) ||
                                (item.passType == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK) ||
                                (effPassPoolType == LLDrawPool::POOL_TREE) ||
                                (effPassPoolType == LLDrawPool::POOL_GRASS) ||
                                desc->canAutoPromoteMask;
                            const U32 curScreenGoal = computeScreenCoverageGoalDim(
                                item.distSq, curWorldRad, kDirectNativeWorldTexDim, multiMaskOrFol, false);
                            const U32 subOffset = static_cast<U32>(chunk.multiSubDraws.size());
                            U32 subAdded = 0u;
                            U32 totalSubIdx = 0u;
                            for (U32 si = 0u; si < desc->subBatchCount; ++si)
                            {
                                const FastDrawSubBatchDesc& fsub = desc->subBatches[si];
                                LLViewerTexture* curSubTex = (fsub.textureListIndex < info->mTextureList.size())
                                    ? info->mTextureList[fsub.textureListIndex].get()
                                    : nullptr;
                                if (!curSubTex)
                                {
                                    curSubTex = curPrimTex;
                                }
                                if (curSubTex != fsub.texPtr || isSelectedWorldMedia(curSubTex))
                                {
                                    allSubsValid = false;
                                    break;
                                }
                                U32 resSubSlot = fsub.texSlot;
                                bool sbFull = true;
                                if (!epochUnchangedFullM)
                                {
                                    resSubSlot = 2u;
                                    sbFull = false;
                                    resolveStep2aDescSlotLockFree(
                                        fsub.texSlot, fsub.texKey, fsub.texTargetExt, 2u, false, resSubSlot, sbFull);
                                }
                                if (resSubSlot != fsub.texSlot)
                                {
                                    anySubSlotChanged = true;
                                }
                                allSubsFull = allSubsFull && sbFull;
                                if (fsub.texKey != 0u && !firedodoIsWorldTexSrvSlot(resSubSlot))
                                {
                                    anySubFallbackSlot = true;
                                }
                                if (curScreenGoal > desc->screenGoalDim &&
                                    fsub.texKey != 0u &&
                                    fsub.texTargetExt < curScreenGoal)
                                {
                                    anySubGoalEscalated = true;
                                }
                                U32 effSubKind = fsub.basePipelineKind;
                                float effSubCutoff = fsub.baseAlphaCutoff;
                                const bool subIsMasked = texSlotIsMaskedByKey(resSubSlot, fsub.texKey);
                                if (effSubKind == 0u && desc->canAutoPromoteMask && subIsMasked)
                                {
                                    effSubKind = 1u;
                                    effSubCutoff = std::clamp(desc->autoMaskCutoff, 0.02f, 0.99f);
                                }
                                else if (effSubKind == 0u &&
                                         desc->canPromoteBlinnAlpha &&
                                         texSlotHasAlphaChannelByKey(resSubSlot, fsub.texKey, curSubTex))
                                {
                                    effSubKind = 2u;
                                    effSubCutoff = 0.01f;
                                }
                                else if (desc->canDemoteOpaqueBc1Alpha &&
                                         alphaDrawIsSolidByKey(effSubKind, effSubCutoff, resSubSlot, fsub.texKey, curSubTex))
                                {
                                    effSubKind = 0u;
                                    effSubCutoff = 0.0f;
                                }
                                const bool subBlendIgnoresSrcAlpha =
                                    (desc->blendMode == kFiredodoBlendAdditiveOneOne ||
                                     desc->blendMode == kFiredodoBlendModulateDestColor);
                                if (effSubKind == 2u && subBlendIgnoresSrcAlpha)
                                {
                                    effSubCutoff = 0.0f;
                                }
                                bool subMarkedAlphaMask = false;
                                if (effSubKind == 1u || effSubKind == 2u ||
                                    effPassPoolType == LLDrawPool::POOL_TREE ||
                                    effPassPoolType == LLDrawPool::POOL_GRASS ||
                                    desc->canAutoPromoteMask || desc->canPromoteBlinnAlpha)
                                {
                                    chunk.workerVisibleAlphaMarked +=
                                        markDualKeyVisibleAlphaOrMask(curSubTex, fsub.texKey, frameNum);
                                    subMarkedAlphaMask = true;
                                }
                                const bool skipSubDraw =
                                    (effSubKind != 0u && !subBlendIgnoresSrcAlpha && texSlotIsFullyTransparentByKey(resSubSlot, fsub.texKey)) ||
                                    (fsub.texKey != 0u &&
                                     (resSubSlot == 2u || resSubSlot == 0u) &&
                                     (effSubKind == 1u ||
                                      effSubKind == 2u ||
                                      effPassPoolType == LLDrawPool::POOL_TREE ||
                                      effPassPoolType == LLDrawPool::POOL_GRASS));

                                const RenderedPbrWorldBox sbWb = computeWorldBoxFromLocalExtents(
                                    fsub.subMinE, fsub.subMaxE, mmRaw);
                                const std::array<float, 3> sbHalfExt = {
                                    0.5f * std::fabs(sbWb.maxW[0] - sbWb.minW[0]),
                                    0.5f * std::fabs(sbWb.maxW[1] - sbWb.minW[1]),
                                    0.5f * std::fabs(sbWb.maxW[2] - sbWb.minW[2])};
                                Step2aMultiSubDraw msd{};
                                msd.tex = curSubTex;
                                msd.texKey = fsub.texKey;
                                msd.texSlot = resSubSlot;
                                msd.prevTexTargetExt = fsub.texTargetExt;
                                msd.basePipelineKind = fsub.basePipelineKind;
                                msd.baseAlphaCutoff = fsub.baseAlphaCutoff;
                                msd.skipSubDraw = skipSubDraw;
                                msd.workerMarkedAlphaMask = subMarkedAlphaMask;
                                msd.velocityKey = (desc->velocityBaseKey64 != 0u)
                                    ? makeDrawVelocityKey(desc->velocityBaseKey64, 0u, fsub.textureListIndex + 1u)
                                    : 0u;
                                D3D12NativeMeshDrawItem& d = msd.draw;
                                d.drawId = desc->localObjId;
                                d.firstIndex = desc->arenaFirstIdx + fsub.firstIndexInSlice;
                                d.indexCount = fsub.indexCount;
                                d.baseVertex = desc->arenaBaseVert;
                                d.opaqueDoubleSidedOrMirrored =
                                    firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                                        desc->doubleSidedMaterialOrTree || (effPassPoolType == LLDrawPool::POOL_TREE),
                                        positiveDet,
                                        false);
                                d.dxrSliceSourceVbo = desc->vboSerial;
                                d.dxrSliceRevision = desc->dxrRangeRevision;
                                d.dxrSliceVertexCount = desc->vCount;
                                d.textureSlot = resSubSlot;
                                d.normalTextureSlot = resNormM;
                                d.ormTextureSlot = resOrmM;
                                d.emissiveTextureSlot = resEmM;
                                d.materialFlags = multiMatFlags;
                                d.pipelineKind = effSubKind;
                                d.blendMode = (effSubKind == 2u) ? desc->blendMode : 0u;
                                d.isAttachment = item.isAttachmentDraw || (item.ownerDecisionIdx != 0u) || (desc->ownerAvatarLocalId != 0u);
                                d.isWater = (effSubKind == 3u);
                                d.useStaticArena = true;
                                d.isDynamicShadowCaster = fastDynCaster;
                                d.staticWorldTransformHash = fastWorldTransformHash;
                                d.hasLocalCenter = true;
                                d.localCenter = fsub.localCenterOffset;
                                d.worldHalfExtents = sbHalfExt;
                                d.worldMatrixCamRel = worldMatCamRel;
                                d.baseColor = desc->baseColor;
                                d.materialParams = desc->materialParams;
                                d.pbrEmissiveRgb = desc->pbrEmissiveRgb;
                                d.texCoordScaleBias = {
                                    desc->texCoordScaleBias[0],
                                    desc->texCoordScaleBias[1],
                                    effSubCutoff,
                                    (effSubKind == 2u) ? 1.0f : 0.0f};
                                d.texMatrix2x3 = multiGpuTexMat;
                                d.hasTexMatrix2x3 = multiHasGpuTexMat;
                                if (item.passType != LLRenderPass::PASS_ALPHA &&
                                    item.opaqueMapOrder != 0u &&
                                    d.pipelineKind == 0u &&
                                    (d.materialFlags & (32u | 128u)) == 32u &&
                                    !d.isWater &&
                                    !d.isTerrain)
                                {
                                    d.opaqueMapOrder = item.opaqueMapOrder;
                                }
                                else if (item.passType == LLRenderPass::PASS_ALPHA &&
                                         d.pipelineKind == 2u &&
                                         (d.materialFlags & 128u) == 0u)
                                {
                                    if (item.alphaGroupOrder != 0u)
                                    {
                                        d.alphaGroupOrder = item.alphaGroupOrder;
                                    }
                                    applyStableAlphaAnchorToDraw(d, item);
                                }
                                const bool isWorkerMultiFoliageCard =
                                    (item.passType == LLRenderPass::PASS_GRASS) ||
                                    (item.passPoolType == LLDrawPool::POOL_TREE) ||
                                    (item.passPoolType == LLDrawPool::POOL_GRASS);
                                firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                                    desc->geomFurShell,
                                    desc->geomFurShellTier,
                                    d.pipelineKind,
                                    (d.materialFlags & 32u) != 0u,
                                    d.materialParams[0],
                                    d.materialParams[1],
                                    d.materialParams[2],
                                    d.isWater,
                                    d.isTerrain,
                                    d.isParticle,
                                    isWorkerMultiFoliageCard,
                                    (d.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                                    (d.materialFlags & kMatFlagUnlitFullbright) != 0u,
                                    d.isFurShell,
                                    d.furShellTier);
                                d.furShellCollapse = d.isFurShell ? desc->furShellCollapse : nullptr;
                                d.furShellMultiTexSubDraw = (d.furShellCollapse != nullptr);
                                sanitizeAndPadSceneDrawCullBounds(d, isWorkerMultiFoliageCard);
                                chunk.multiSubDraws.push_back(msd);
                                ++subAdded;
                                if (!skipSubDraw)
                                {
                                    totalSubIdx += fsub.indexCount;
                                }
                            }
                            if (allSubsValid && subAdded > 0u)
                            {
                                const bool goalEscalated = anySubGoalEscalated ||
                                    ((curScreenGoal > desc->screenGoalDim) &&
                                     ((desc->normalKey != 0u && desc->normalTargetExt < curScreenGoal) ||
                                      (desc->ormKey != 0u && desc->ormTargetExt < curScreenGoal)));
                                const bool anyMissingMultiSlot = anySubFallbackSlot ||
                                    (desc->normalKey != 0u && !firedodoIsWorldTexSrvSlot(resNormM)) ||
                                    (desc->ormKey != 0u && !firedodoIsWorldTexSrvSlot(resOrmM)) ||
                                    (desc->emissiveKey != 0u && !firedodoIsWorldTexSrvSlot(resEmM));
                                const bool multiSlotChanged = anySubSlotChanged ||
                                    (resNormM != desc->normalSlot) ||
                                    (resOrmM != desc->ormSlot) ||
                                    (resEmM != desc->emissiveSlot);
                                const bool multiCommitEpochAdvanced =
                                    (desc->texSlotCommitEpoch != curStep2aWorldTexCommitEpoch);
                                const bool allMultiAtTarget = (allSubsFull && normFullM && ormFullM && emFullM);
                                firedodo_step2a_cache::PostCandTexPollInput pollInM{};
                                pollInM.frameNum = frameNum;
                                pollInM.lastTexPollFrame = desc->lastTexPollFrame;
                                pollInM.baseWarmupPollInterval = warmupPollInterval;
                                pollInM.residentPollsIssuedThisFrame = 0u;
                                pollInM.maxResidentPollsPerFrame = 64u;
                                pollInM.goalEscalated = goalEscalated;
                                pollInM.hasFallbackOrMissingSlot = anyMissingMultiSlot;
                                pollInM.warmupPending = desc->warmupPending;
                                pollInM.allSlotsAtTarget = allMultiAtTarget;
                                pollInM.worldTexCommitEpochAdvanced = multiCommitEpochAdvanced;
                                pollInM.promotedFromFallbackOrChangedSlot = multiSlotChanged;
                                const bool needsLightPoll =
                                    firedodo_step2a_cache::shouldRunPostCandLightweightTexPoll(pollInM);
                                out.fastHit = true;
                                out.isMultiTexHit = true;
                                out.multiSubOffset = subOffset;
                                out.multiSubCount = subAdded;
                                out.totalSubIndexCount = totalSubIdx;
                                out.needsLightweightTexPoll = needsLightPoll;
                                out.screenGoalEscalated = goalEscalated;
                                out.hasFallbackOrMissingTexSlot = anyMissingMultiSlot;
                                out.promotedOrReadyTexSlot = multiSlotChanged ||
                                    (desc->warmupPending && allMultiAtTarget && multiCommitEpochAdvanced);
                                out.slotChangedSinceDesc = multiSlotChanged;
                                out.exactWorldTrans = exactWorldTrans;
                                out.requiresPrimaryAlpha = desc->requiresPrimaryAlpha;
                                out.isPbrMatDraw = false;
                                out.canPromoteBlinnAlpha = desc->canPromoteBlinnAlpha;
                                out.canAutoPromoteMask = desc->canAutoPromoteMask;
                                out.canDemoteOpaqueBc1Alpha = desc->canDemoteOpaqueBc1Alpha;
                                out.geomFurShell = desc->geomFurShell;
                                out.geomFurShellTier = desc->geomFurShellTier;
                                out.furShellCollapse = desc->furShellCollapse;
                                out.autoMaskCutoff = desc->autoMaskCutoff;
                                out.screenGoalDim = std::max<U32>(desc->screenGoalDim, curScreenGoal);
                                out.prevScreenGoalDim = desc->screenGoalDim;
                                out.prevNormTargetExt = desc->normalTargetExt;
                                out.prevOrmTargetExt = desc->ormTargetExt;
                                out.vb = vb;
                                out.vStart = info->mStart;
                                out.vEnd = info->mEnd;
                                out.vCount = vCount;
                                out.drawKey = computeDrawCallKey(
                                    vb, vStart, vEnd, iOffset, trimmedICount, false, nullptr, info->mModelMatrix);
                                out.sliceCacheKey = desc->sliceCacheKey;
                                out.normalSlot = resNormM;
                                out.ormSlot = resOrmM;
                                out.emissiveSlot = resEmM;
                                out.normalKey = desc->normalKey;
                                out.ormKey = desc->ormKey;
                                out.emissiveKey = desc->emissiveKey;
                                out.normalTex = curNormTex;
                                out.ormTex = curOrmTex;
                                out.emissiveTex = nullptr;
                                out.primaryMinVsize = desc->primaryMinVsize;
                                out.secondaryMinVsize = desc->secondaryMinVsize;
                                out.ownerDecisionIdx = (item.ownerDecisionIdx != 0u)
                                    ? item.ownerDecisionIdx
                                    : ((desc->ownerAvatarLocalId != 0u) ? roAttOwners.findByAvatarLocalId(desc->ownerAvatarLocalId) : 0u);
                                continue;
                            }
                            chunk.multiSubDraws.resize(subOffset);
                        }
                        continue;
                    }

                    const bool singleMatHashMatch =
                        desc != nullptr &&
                        computeFastDrawMatStateHashWithCache(
                            info, chunk.matHashCache.data(), chunk.matHashCache.size() - 1u) == desc->gltfStateHash;
                    if (desc && !singleMatHashMatch &&
                        desc->gltfMatPtr == info->mGLTFMaterial.get() &&
                        info->mGLTFMaterial.notNull())
                    {
                        bumpLiveGltfMatMutationEpoch();
                    }
                    if (desc &&
                        !desc->hasMultiTexSubBatches &&
                        desc->arenaGeneration == curStaticArenaGen &&
                        desc->vb == vb &&
                        desc->vboSerial == curVboSerial &&
                        desc->vboEpoch == curVboEpoch &&
                        desc->vStart == info->mStart &&
                        desc->vEnd == info->mEnd &&
                        desc->iOffset == iOffset &&
                        desc->iCount == trimmedICount &&
                        desc->passDrawMode == effPassDrawMode &&
                        desc->passPoolType == effPassPoolType &&
                        desc->gltfMatPtr == info->mGLTFMaterial.get() &&
                        !(info->mGLTFMaterial.notNull() && firedodoIsFailedFetchedGltfMaterial(info->mGLTFMaterial.get())) &&
                        desc->legacyMatPtr == info->mMaterial.get() &&
                        desc->bump == info->mBump &&
                        desc->shiny == info->mShiny &&
                        desc->fullbright == info->mFullbright &&
                        desc->hasGlow == (info->mHasGlow || doesMainGlowOverlap(vb, vStart, vEnd)) &&
                        desc->blendFuncSrc == static_cast<std::uint8_t>(info->mBlendFuncSrc) &&
                        desc->blendFuncDst == static_cast<std::uint8_t>(info->mBlendFuncDst) &&
                        desc->infoAlphaMaskCutoff == info->mAlphaMaskCutoff &&
                        desc->primaryTexPtr == curPrimTex &&
                        desc->normalTexPtr == curNormTex &&
                        desc->ormTexPtr == curOrmTex &&
                        desc->emissiveTexPtr == curEmTex &&
                        !isSelectedWorldMedia(curPrimTex) &&
                        singleMatHashMatch)
                    {
                        const U32 primFallback = (desc->isPbrMatDraw && curPrimTex == nullptr) ? 0u : 2u;
                        const bool epochUnchangedFull =
                            (desc->texSlotCommitEpoch == curStep2aWorldTexCommitEpoch) && !desc->warmupPending;
                        U32 resPrimSlot = desc->texSlot, resNormSlot = desc->normalSlot, resOrmSlot = desc->ormSlot, resEmSlot = desc->emissiveSlot;
                        bool primFull = true, normFull = true, ormFull = true, emFull = true;
                        if (!epochUnchangedFull)
                        {
                            resPrimSlot = primFallback; resNormSlot = 0u; resOrmSlot = 0u; resEmSlot = 0u;
                            primFull = false; normFull = false; ormFull = false; emFull = false;
                            resolveStep2aDescSlotLockFree(
                                desc->texSlot, desc->texKey, desc->texTargetExt, primFallback, false, resPrimSlot, primFull);
                            resolveStep2aDescSlotLockFree(
                                desc->normalSlot, desc->normalKey, desc->normalTargetExt, 0u, true, resNormSlot, normFull);
                            resolveStep2aDescSlotLockFree(
                                desc->ormSlot, desc->ormKey, desc->ormTargetExt, 0u, false, resOrmSlot, ormFull);
                            resolveStep2aDescSlotLockFree(
                                desc->emissiveSlot, desc->emissiveKey, desc->emissiveTargetExt, 0u, false, resEmSlot, emFull);
                        }

                        std::array<float, 16> worldMatCamRel{};
                        std::array<float, 3> halfExtents{};
                        std::array<float, 3> exactWorldTrans{};
                        bool positiveDet = true;
                        U64 fastWorldTransformHash = 0u;
                        buildSliceWorldMatAndExtents(
                            info->mModelMatrix,
                            desc->usesModelOrigin,
                            desc->refOrigin,
                            desc->localMinE,
                            desc->localMaxE,
                            worldMatCamRel,
                            halfExtents,
                            positiveDet,
                            fastWorldTransformHash,
                            exactWorldTrans);
                        const F32* mmRawSingle = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
                        const bool fastDynCasterSingle =
                            (mmRawSingle != nullptr && roMovingMatPtrs.contains(mmRawSingle)) ||
                            (info->mTextureMatrix != nullptr) ||
                            (effPassPoolType == LLDrawPool::POOL_TREE);
                        const float curWorldRad = (info->mModelMatrix == nullptr && desc->worldRadius > 0.0f)
                            ? desc->worldRadius
                            : std::max(0.15f, std::sqrt(
                                  halfExtents[0] * halfExtents[0] +
                                  halfExtents[1] * halfExtents[1] +
                                  halfExtents[2] * halfExtents[2]));
                        const bool singleMaskOrFol =
                            (effPassDrawMode == 1u) ||
                            (item.passType == LLRenderPass::PASS_ALPHA_MASK) ||
                            (item.passType == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK) ||
                            (effPassPoolType == LLDrawPool::POOL_TREE) ||
                            (effPassPoolType == LLDrawPool::POOL_GRASS) ||
                            desc->canAutoPromoteMask;
                        const U32 curScreenGoal = computeScreenCoverageGoalDim(
                            item.distSq, curWorldRad, kDirectNativeWorldTexDim, singleMaskOrFol, false);
                        auto texBelowGoalAndFull = [](const LLViewerTexture* tPtr, U32 curTargetExt, U32 goalDim) noexcept -> bool {
                            if (curTargetExt >= goalDim) return false;
                            if (!tPtr) return true;
                            const S32 fullDim = std::max(tPtr->getFullWidth(), tPtr->getFullHeight());
                            return (fullDim <= 0) || (curTargetExt < static_cast<U32>(fullDim));
                        };
                        const bool goalEscalated = (curScreenGoal > desc->screenGoalDim) &&
                            ((desc->texKey != 0u && texBelowGoalAndFull(curPrimTex, desc->texTargetExt, curScreenGoal)) ||
                             (desc->normalKey != 0u && texBelowGoalAndFull(curNormTex, desc->normalTargetExt, curScreenGoal)) ||
                             (desc->ormKey != 0u && texBelowGoalAndFull(curOrmTex, desc->ormTargetExt, curScreenGoal)) ||
                             (desc->emissiveKey != 0u && texBelowGoalAndFull(curEmTex, desc->emissiveTargetExt, curScreenGoal)));
                        const bool anyMissingSingleSlot =
                            (desc->texKey != 0u && !firedodoIsWorldTexSrvSlot(resPrimSlot)) ||
                            (desc->normalKey != 0u && !firedodoIsWorldTexSrvSlot(resNormSlot)) ||
                            (desc->ormKey != 0u && !firedodoIsWorldTexSrvSlot(resOrmSlot)) ||
                            (desc->emissiveKey != 0u && !firedodoIsWorldTexSrvSlot(resEmSlot));
                        const bool singleSlotChanged =
                            (resPrimSlot != desc->texSlot) ||
                            (resNormSlot != desc->normalSlot) ||
                            (resOrmSlot != desc->ormSlot) ||
                            (resEmSlot != desc->emissiveSlot);
                        const bool singleCommitEpochAdvanced =
                            (desc->texSlotCommitEpoch != curStep2aWorldTexCommitEpoch);
                        const bool allSingleAtTarget = (primFull && normFull && ormFull && emFull);
                        firedodo_step2a_cache::PostCandTexPollInput pollInS{};
                        pollInS.frameNum = frameNum;
                        pollInS.lastTexPollFrame = desc->lastTexPollFrame;
                        pollInS.baseWarmupPollInterval = warmupPollInterval;
                        pollInS.residentPollsIssuedThisFrame = 0u;
                        pollInS.maxResidentPollsPerFrame = 64u;
                        pollInS.goalEscalated = goalEscalated;
                        pollInS.hasFallbackOrMissingSlot = anyMissingSingleSlot;
                        pollInS.warmupPending = desc->warmupPending;
                        pollInS.allSlotsAtTarget = allSingleAtTarget;
                        pollInS.worldTexCommitEpochAdvanced = singleCommitEpochAdvanced;
                        pollInS.promotedFromFallbackOrChangedSlot = singleSlotChanged;
                        const bool needsLightPoll =
                            firedodo_step2a_cache::shouldRunPostCandLightweightTexPoll(pollInS);

                        const std::array<float, 6> singleGpuTexMat = (texMat != nullptr)
                            ? extractGpuTexMatrix2x3(
                                  texMat,
                                  desc->hasGltfBaseUvXform,
                                  desc->gltfBaseUvParams[0],
                                  desc->gltfBaseUvParams[1],
                                  desc->gltfBaseUvParams[2],
                                  desc->gltfBaseUvParams[3],
                                  desc->gltfBaseUvParams[4])
                            : std::array<float, 6>{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
                        const bool singleHasGpuTexMat =
                            (texMat != nullptr) && !firedodoIsIdentityTexMatrix2x3(singleGpuTexMat);
                        U32 matFlags = desc->baseMatFlags & ~(1u | 2u | 4u | 8u | kPbrAuthoredTextureAnimation | kMatFlagHasTexMatrix2x3);
                        if (texMat != nullptr) matFlags |= kPbrAuthoredTextureAnimation;
                        if (singleHasGpuTexMat) matFlags |= kMatFlagHasTexMatrix2x3;
                        if (resNormSlot != 0u) matFlags |= 1u;
                        if (desc->isPbrMatDraw)
                        {
                            if (resOrmSlot != 0u) matFlags |= 2u;
                            if (resEmSlot != 0u) matFlags |= 4u;
                        }
                        else
                        {
                            if (resOrmSlot != 0u) matFlags |= 8u;
                        }
                        if (desc->checkSingleSidedDet && positiveDet)
                        {
                            matFlags |= kPbrSingleSidedBlend;
                        }

                        U32 effKind = desc->basePipelineKind;
                        float effCutoff = desc->baseAlphaCutoff;
                        const bool primIsMasked = texSlotIsMaskedByKey(resPrimSlot, desc->texKey);
                        if (effKind == 0u && desc->canAutoPromoteMask && primIsMasked)
                        {
                            effKind = 1u;
                            effCutoff = std::clamp(desc->autoMaskCutoff, 0.02f, 0.99f);
                        }
                        else if (effKind == 0u &&
                                 desc->canPromoteBlinnAlpha &&
                                 texSlotHasAlphaChannelByKey(resPrimSlot, desc->texKey, curPrimTex))
                        {
                            effKind = 2u;
                            effCutoff = 0.01f;
                        }
                        else if (desc->canDemoteOpaqueBc1Alpha &&
                                 alphaDrawIsSolidByKey(effKind, effCutoff, resPrimSlot, desc->texKey, curPrimTex))
                        {
                            effKind = 0u;
                            effCutoff = 0.0f;
                        }

                        const bool primBlendIgnoresSrcAlpha =
                            (desc->blendMode == kFiredodoBlendAdditiveOneOne ||
                             desc->blendMode == kFiredodoBlendModulateDestColor);
                        if (effKind == 2u && primBlendIgnoresSrcAlpha)
                        {
                            effCutoff = 0.0f;
                        }
                        bool singleMarkedAlphaMask = false;
                        if (effKind == 1u || effKind == 2u ||
                            effPassPoolType == LLDrawPool::POOL_TREE ||
                            effPassPoolType == LLDrawPool::POOL_GRASS ||
                            desc->canAutoPromoteMask || desc->canPromoteBlinnAlpha)
                        {
                            chunk.workerVisibleAlphaMarked +=
                                markDualKeyVisibleAlphaOrMask(curPrimTex, desc->texKey, frameNum);
                            singleMarkedAlphaMask = true;
                        }
                        const bool skipDrawEmission =
                            (!desc->isPbrMatDraw &&
                             (effKind != 0u || desc->canAutoPromoteMask) &&
                             isBuiltInInvisibleTexture(curPrimTex)) ||
                            (!desc->isPbrMatDraw &&
                             effKind != 0u &&
                             !primBlendIgnoresSrcAlpha &&
                             texSlotIsFullyTransparentByKey(resPrimSlot, desc->texKey)) ||
                            (desc->texKey != 0u &&
                             (resPrimSlot == 2u || resPrimSlot == 0u) &&
                             ((effKind == 1u && (!desc->isPbrMatDraw || curPrimTex != nullptr)) ||
                              effKind == 2u ||
                              effPassPoolType == LLDrawPool::POOL_TREE ||
                              effPassPoolType == LLDrawPool::POOL_GRASS));

                        out.fastHit = true;
                        out.isMultiTexHit = false;
                        out.skipDrawEmission = skipDrawEmission;
                        out.needsLightweightTexPoll = needsLightPoll;
                        out.screenGoalEscalated = goalEscalated;
                        out.hasFallbackOrMissingTexSlot = anyMissingSingleSlot;
                        out.promotedOrReadyTexSlot = singleSlotChanged ||
                            (desc->warmupPending && allSingleAtTarget && singleCommitEpochAdvanced);
                        out.slotChangedSinceDesc = singleSlotChanged;
                        out.workerMarkedAlphaMask = singleMarkedAlphaMask;
                        out.exactWorldTrans = exactWorldTrans;
                        out.requiresPrimaryAlpha = desc->requiresPrimaryAlpha;
                        out.isPbrMatDraw = desc->isPbrMatDraw;
                        out.canPromoteBlinnAlpha = desc->canPromoteBlinnAlpha;
                        out.canAutoPromoteMask = desc->canAutoPromoteMask;
                        out.canDemoteOpaqueBc1Alpha = desc->canDemoteOpaqueBc1Alpha;
                        out.geomFurShell = desc->geomFurShell;
                        out.geomFurShellTier = desc->geomFurShellTier;
                        out.furShellCollapse = desc->furShellCollapse;
                        out.autoMaskCutoff = desc->autoMaskCutoff;
                        out.basePipelineKind = desc->basePipelineKind;
                        out.baseAlphaCutoff = desc->baseAlphaCutoff;
                        out.screenGoalDim = std::max<U32>(desc->screenGoalDim, curScreenGoal);
                        out.prevScreenGoalDim = desc->screenGoalDim;
                        out.prevTexTargetExt = desc->texTargetExt;
                        out.prevNormTargetExt = desc->normalTargetExt;
                        out.prevOrmTargetExt = desc->ormTargetExt;
                        out.prevEmTargetExt = desc->emissiveTargetExt;
                        out.vb = vb;
                        out.vStart = info->mStart;
                        out.vEnd = info->mEnd;
                        out.vCount = vCount;
                        out.drawKey = computeDrawCallKey(
                            vb, vStart, vEnd, iOffset, trimmedICount, false, nullptr, info->mModelMatrix);
                        out.sliceCacheKey = desc->sliceCacheKey;
                        out.velocityKey = desc->velocityKey;
                        out.texSlot = resPrimSlot;
                        out.normalSlot = resNormSlot;
                        out.ormSlot = resOrmSlot;
                        out.emissiveSlot = resEmSlot;
                        out.texKey = desc->texKey;
                        out.normalKey = desc->normalKey;
                        out.ormKey = desc->ormKey;
                        out.emissiveKey = desc->emissiveKey;
                        out.primaryTex = curPrimTex;
                        out.normalTex = curNormTex;
                        out.ormTex = curOrmTex;
                        out.emissiveTex = curEmTex;
                        out.primaryMinVsize = desc->primaryMinVsize;
                        out.secondaryMinVsize = desc->secondaryMinVsize;
                        out.hasPbrRoleUvPair = desc->hasPbrRoleUvPair && effKind <= 2u && (matFlags & 32u) != 0u;
                        out.pbrRoleUvPair = desc->pbrRoleUvPair;
                        out.ownerDecisionIdx = (item.ownerDecisionIdx != 0u)
                            ? item.ownerDecisionIdx
                            : ((desc->ownerAvatarLocalId != 0u) ? roAttOwners.findByAvatarLocalId(desc->ownerAvatarLocalId) : 0u);

                        out.draw = D3D12NativeMeshDrawItem{};
                        D3D12NativeMeshDrawItem& d = out.draw;
                        d.drawId = desc->localObjId;
                        d.firstIndex = desc->arenaFirstIdx;
                        d.indexCount = desc->emittedIndexCount;
                        d.baseVertex = desc->arenaBaseVert;
                        d.opaqueDoubleSidedOrMirrored =
                            firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                                desc->doubleSidedMaterialOrTree || (effPassPoolType == LLDrawPool::POOL_TREE),
                                positiveDet,
                                false);
                        d.dxrSliceSourceVbo = desc->vboSerial;
                        d.dxrSliceRevision = desc->dxrRangeRevision;
                        d.dxrSliceVertexCount = desc->vCount;
                        d.textureSlot = resPrimSlot;
                        d.normalTextureSlot = resNormSlot;
                        d.ormTextureSlot = resOrmSlot;
                        d.emissiveTextureSlot = resEmSlot;
                        d.materialFlags = matFlags;
                        d.pipelineKind = effKind;
                        d.blendMode = (effKind == 2u) ? desc->blendMode : 0u;
                        d.isAttachment = item.isAttachmentDraw || (out.ownerDecisionIdx != 0u) || (desc->ownerAvatarLocalId != 0u);
                        d.isWater = (effKind == 3u);
                        d.useStaticArena = true;
                        d.isDynamicShadowCaster = fastDynCasterSingle;
                        d.staticWorldTransformHash = fastWorldTransformHash;
                        d.hasLocalCenter = true;
                        d.localCenter = desc->localCenterOffset;
                        d.worldHalfExtents = halfExtents;
                        d.worldMatrixCamRel = worldMatCamRel;
                        d.baseColor = desc->baseColor;
                        d.materialParams = desc->materialParams;
                        if (desc->isPbrMatDraw && resEmSlot != 0u && info->mGLTFMaterial.notNull())
                        {
                            const float emLuma = std::max({
                                std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[0]) ? info->mGLTFMaterial->mEmissiveColor.mV[0] : 0.0f,
                                std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[1]) ? info->mGLTFMaterial->mEmissiveColor.mV[1] : 0.0f,
                                std::isfinite(info->mGLTFMaterial->mEmissiveColor.mV[2]) ? info->mGLTFMaterial->mEmissiveColor.mV[2] : 0.0f});
                            d.materialParams[2] = std::clamp(emLuma, 0.0f, 64.0f);
                        }
                        d.pbrEmissiveRgb = desc->pbrEmissiveRgb;
                        d.texCoordScaleBias = {
                            desc->texCoordScaleBias[0],
                            desc->texCoordScaleBias[1],
                            effCutoff,
                            (effKind == 2u) ? 1.0f : 0.0f};
                        d.texMatrix2x3 = singleGpuTexMat;
                        d.hasTexMatrix2x3 = singleHasGpuTexMat;
                        if (item.passType != LLRenderPass::PASS_ALPHA &&
                            item.opaqueMapOrder != 0u &&
                            d.pipelineKind == 0u &&
                            (d.materialFlags & (32u | 128u)) == 32u &&
                            !d.isWater &&
                            !d.isTerrain)
                        {
                            d.opaqueMapOrder = item.opaqueMapOrder;
                        }
                        else if (item.passType == LLRenderPass::PASS_ALPHA &&
                                 d.pipelineKind == 2u &&
                                 (d.materialFlags & 128u) == 0u)
                        {
                            if (item.alphaGroupOrder != 0u)
                            {
                                d.alphaGroupOrder = item.alphaGroupOrder;
                            }
                            applyStableAlphaAnchorToDraw(d, item);
                        }
                        const bool isWorkerSingleFoliageCard =
                            (item.passType == LLRenderPass::PASS_GRASS) ||
                            (item.passPoolType == LLDrawPool::POOL_TREE) ||
                            (item.passPoolType == LLDrawPool::POOL_GRASS);
                        firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                            desc->geomFurShell,
                            desc->geomFurShellTier,
                            d.pipelineKind,
                            (d.materialFlags & 32u) != 0u,
                            d.materialParams[0],
                            d.materialParams[1],
                            d.materialParams[2],
                            d.isWater,
                            d.isTerrain,
                            d.isParticle,
                            isWorkerSingleFoliageCard,
                            (d.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                            (d.materialFlags & kMatFlagUnlitFullbright) != 0u,
                            d.isFurShell,
                            d.furShellTier);
                        d.furShellCollapse = d.isFurShell ? desc->furShellCollapse : nullptr;
                        sanitizeAndPadSceneDrawCullBounds(d, isWorkerSingleFoliageCard);
                        continue;
                    }

                    // Read-only staticVboSliceCache fast-path for newly rebuilt plain legacy LLDrawInfos
                    if (desc == nullptr &&
                        info->mGLTFMaterial.isNull() &&
                        info->mMaterial.isNull() &&
                        texMat == nullptr &&
                        !info->mFullbright &&
                        !info->mHasGlow &&
                        info->mShiny == 0u &&
                        info->mSpecColor.mV[3] <= 0.01f &&
                        curNormTex == nullptr &&
                        curOrmTex == nullptr &&
                        effPassDrawMode == 0u &&
                        effPassPoolType != LLDrawPool::POOL_ALPHA &&
                        curPrimTex != nullptr &&
                        !isSelectedWorldMedia(curPrimTex) &&
                        !isBuiltInInvisibleTexture(curPrimTex))
                    {
                        const std::uint64_t roKey = computeStaticVboSliceKey(
                            vb, curVboSerial, curVboEpoch, info->mStart, vCount, iOffset, trimmedICount, 0u, 0u, clipped ? 16u : 0u);
                        const auto itRO = roSliceCache.find(roKey);
                        if (itRO != roSliceCache.end())
                        {
                            const StaticVboSlice& s = itRO->second;
                            if (clipped)
                            {
                                const S32* head = mainHiddenHeadsPtr->findPtr(vb);
                                if (!head || s.contentHash != clippedStaticSliceHash(
                                        curVboSerial, curVboEpoch, vStart, vEnd, iOffset, trimmedICount,
                                        *mainHiddenNodesPtr, *head))
                                {
                                    continue;
                                }
                            }
                            const U64 expectedPrimKey = (curPrimTex->getNativeCopyTextureResource() != 0u)
                                ? curPrimTex->getNativeCopyTextureResource()
                                : static_cast<U64>(reinterpret_cast<std::uintptr_t>(curPrimTex));
                            const U32 fullExt = static_cast<U32>(std::max<S32>(curPrimTex->getFullWidth(), curPrimTex->getFullHeight()));
                            const U32 primTargetExt = (fullExt > 0u) ? std::min<U32>(1024u, fullExt) : 1024u;
                            U32 roSlot = 2u;
                            bool roFull = false;
                            if (s.arenaGeneration == curStaticArenaGen &&
                                s.emittedIndexCount >= 3u &&
                                !s.isPbrSurface &&
                                s.basePipelineKind == 0u &&
                                s.cachedUvXformHash == 0u &&
                                !s.cachedIsFullyTransparent &&
                                s.maxVertAlpha >= 250u &&
                                s.vboSerial == curVboSerial &&
                                s.vboEpoch == curVboEpoch &&
                                (vbColdEvicted ||
                                 (s.mappedVertsPtr == vb->getMappedData() &&
                                  s.mappedIdxPtr == vb->getMappedIndices())) &&
                                s.vStart == info->mStart &&
                                s.vEnd == info->mEnd &&
                                s.iOffset == iOffset &&
                                s.iCount == trimmedICount &&
                                s.cachedNormalTexSlot == 0u &&
                                s.cachedOrmTexSlot == 0u &&
                                s.cachedEmissiveTexSlot == 0u &&
                                s.cachedPrimaryTex.key == expectedPrimKey)
                            {
                                resolveStep2aDescSlotLockFree(
                                    s.cachedTexSlot, expectedPrimKey, primTargetExt, 2u, false, roSlot, roFull);
                            }
                            if (roFull && firedodoIsWorldTexSrvSlot(roSlot))
                            {
                                std::array<float, 16> worldMatCamRel{};
                                std::array<float, 3> halfExtents{};
                                std::array<float, 3> roExactWorldTrans{};
                                bool positiveDet = true;
                                U64 roWorldTransformHash = 0u;
                                buildSliceWorldMatAndExtents(
                                    info->mModelMatrix,
                                    s.usesModelOrigin,
                                    s.refOrigin,
                                    s.localMinE,
                                    s.localMaxE,
                                    worldMatCamRel,
                                    halfExtents,
                                    positiveDet,
                                    roWorldTransformHash,
                                    roExactWorldTrans);
                                const F32* mmRawRo = info->mModelMatrix ? &info->mModelMatrix->mMatrix[0][0] : nullptr;
                                const bool roDynCaster =
                                    (mmRawRo != nullptr && roMovingMatPtrs.contains(mmRawRo)) ||
                                    (info->mTextureMatrix != nullptr) ||
                                    (effPassPoolType == LLDrawPool::POOL_TREE);
                                bool roIsStaticRegMat = false;
                                if (info->mModelMatrix != nullptr)
                                {
                                    const F32* curMmPtr = &info->mModelMatrix->mMatrix[0][0];
                                    for (std::size_t rmi = 0u; rmi < roRegionMatsCount; ++rmi)
                                    {
                                        if (roRegionMatsPtr[rmi] == curMmPtr)
                                        {
                                            roIsStaticRegMat = true;
                                            break;
                                        }
                                    }
                                }
                                const std::uint64_t velBaseId = (info->mModelMatrix != nullptr && !roIsStaticRegMat)
                                    ? computeStaticVboSliceKey(
                                          nullptr, curVboSerial, 0u, vStart, vCount, iOffset, trimmedICount, 0u)
                                    : 0u;
                                const float roWorldRad = std::max(0.15f, std::sqrt(
                                    halfExtents[0] * halfExtents[0] +
                                    halfExtents[1] * halfExtents[1] +
                                    halfExtents[2] * halfExtents[2]));
                                const bool roMaskOrFol =
                                    (effPassDrawMode == 1u) ||
                                    (item.passType == LLRenderPass::PASS_ALPHA_MASK) ||
                                    (item.passType == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK) ||
                                    (effPassPoolType == LLDrawPool::POOL_TREE) ||
                                    (effPassPoolType == LLDrawPool::POOL_GRASS) ||
                                    s.canAutoPromoteMask;
                                const U32 roScreenGoal = computeScreenCoverageGoalDim(
                                    item.distSq, roWorldRad, kDirectNativeWorldTexDim, roMaskOrFol, false);
                                U32 roKind = 0u;
                                float roCutoff = 0.0f;
                                const bool roMasked = texSlotIsMaskedByKey(roSlot, expectedPrimKey);
                                if (s.canAutoPromoteMask && roMasked)
                                {
                                    roKind = 1u;
                                    roCutoff = std::clamp(s.autoMaskCutoff, 0.02f, 0.99f);
                                }
                                else if (s.canPromoteBlinnAlpha &&
                                         texSlotHasAlphaChannelByKey(roSlot, expectedPrimKey, curPrimTex))
                                {
                                    roKind = 2u;
                                    roCutoff = 0.01f;
                                }
                                bool roMarkedAlphaMask = false;
                                if (roKind == 1u || roKind == 2u || s.canAutoPromoteMask || s.canPromoteBlinnAlpha)
                                {
                                    chunk.workerVisibleAlphaMarked +=
                                        markDualKeyVisibleAlphaOrMask(curPrimTex, expectedPrimKey, frameNum);
                                    roMarkedAlphaMask = true;
                                }
                                out.fastHit = true;
                                out.isMultiTexHit = false;
                                out.needsLightweightTexPoll = false;
                                out.screenGoalEscalated = false;
                                out.hasFallbackOrMissingTexSlot = false;
                                out.promotedOrReadyTexSlot = false;
                                out.slotChangedSinceDesc = false;
                                out.workerMarkedAlphaMask = roMarkedAlphaMask;
                                out.exactWorldTrans = roExactWorldTrans;
                                out.requiresPrimaryAlpha = false;
                                out.isPbrMatDraw = false;
                                out.skipDrawEmission =
                                    (roKind != 0u && texSlotIsFullyTransparentByKey(roSlot, expectedPrimKey));
                                out.canPromoteBlinnAlpha = s.canPromoteBlinnAlpha;
                                out.canAutoPromoteMask = s.canAutoPromoteMask;
                                out.canDemoteOpaqueBc1Alpha = s.canDemoteOpaqueBc1Alpha;
                                out.geomFurShell = s.cachedGeomFurShell;
                                out.geomFurShellTier = s.cachedGeomFurShellTier;
                                out.furShellCollapse = s.cachedFurShellCollapse;
                                out.autoMaskCutoff = s.autoMaskCutoff;
                                out.basePipelineKind = 0u;
                                out.baseAlphaCutoff = 0.0f;
                                out.screenGoalDim = roScreenGoal;
                                out.vb = vb;
                                out.vStart = info->mStart;
                                out.vEnd = info->mEnd;
                                out.vCount = vCount;
                                out.drawKey = computeDrawCallKey(
                                    vb, vStart, vEnd, iOffset, trimmedICount, false, nullptr, info->mModelMatrix);
                                out.sliceCacheKey = roKey;
                                out.velocityKey = (velBaseId != 0u) ? makeDrawVelocityKey(velBaseId, 0u, 0u) : 0u;
                                out.texSlot = roSlot;
                                out.normalSlot = 0u;
                                out.ormSlot = 0u;
                                out.emissiveSlot = 0u;
                                out.texKey = expectedPrimKey;
                                out.normalKey = 0u;
                                out.ormKey = 0u;
                                out.emissiveKey = 0u;
                                out.primaryTex = curPrimTex;
                                out.normalTex = nullptr;
                                out.ormTex = nullptr;
                                out.emissiveTex = nullptr;
                                out.primaryMinVsize = static_cast<float>(roScreenGoal) * static_cast<float>(roScreenGoal);
                                out.secondaryMinVsize = 0.0f;
                                out.hasPbrRoleUvPair = false;
                                out.ownerDecisionIdx = (item.ownerDecisionIdx != 0u)
                                    ? item.ownerDecisionIdx
                                    : ((s.ownerAvatarLocalId != 0u) ? roAttOwners.findByAvatarLocalId(s.ownerAvatarLocalId) : 0u);

                                out.draw = D3D12NativeMeshDrawItem{};
                                D3D12NativeMeshDrawItem& d = out.draw;
                                d.drawId = 0u;
                                d.firstIndex = s.arenaFirstIdx;
                                d.indexCount = s.emittedIndexCount;
                                d.baseVertex = s.arenaBaseVert;
                                d.opaqueDoubleSidedOrMirrored =
                                    firedodo_d3d12_shadow_opt::isOpaqueDrawDoubleSidedOrMirrored(
                                        s.doubleSidedMaterialOrTree || (effPassPoolType == LLDrawPool::POOL_TREE),
                                        positiveDet,
                                        false);
                                d.dxrSliceSourceVbo = s.vboSerial;
                                d.dxrSliceRevision = s.dxrRangeRevision;
                                d.dxrSliceVertexCount = s.vCount;
                                d.textureSlot = roSlot;
                                d.pipelineKind = roKind;
                                d.isAttachment = item.isAttachmentDraw || (out.ownerDecisionIdx != 0u) || (s.ownerAvatarLocalId != 0u);
                                d.useStaticArena = true;
                                d.isDynamicShadowCaster = roDynCaster;
                                d.staticWorldTransformHash = roWorldTransformHash;
                                d.hasLocalCenter = true;
                                d.localCenter = s.localCenterOffset;
                                d.worldHalfExtents = halfExtents;
                                d.worldMatrixCamRel = worldMatCamRel;
                                d.baseColor = s.cachedBaseColor;
                                d.materialParams = s.cachedMaterialParams;
                                d.texCoordScaleBias = {1.0f, 1.0f, roCutoff, (roKind == 2u) ? 1.0f : 0.0f};
                                const bool isWorkerRoFoliageCard =
                                    (item.passType == LLRenderPass::PASS_GRASS) ||
                                    (item.passPoolType == LLDrawPool::POOL_TREE) ||
                                    (item.passPoolType == LLDrawPool::POOL_GRASS);
                                firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                                    s.cachedGeomFurShell,
                                    s.cachedGeomFurShellTier,
                                    d.pipelineKind,
                                    false,
                                    d.materialParams[0],
                                    d.materialParams[1],
                                    d.materialParams[2],
                                    d.isWater,
                                    d.isTerrain,
                                    d.isParticle,
                                    isWorkerRoFoliageCard,
                                    (d.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                                    (d.materialFlags & kMatFlagUnlitFullbright) != 0u,
                                    d.isFurShell,
                                    d.furShellTier);
                                d.furShellCollapse = d.isFurShell ? s.cachedFurShellCollapse : nullptr;
                                sanitizeAndPadSceneDrawCullBounds(d, isWorkerRoFoliageCard);
                                continue;
                            }
                        }
                    }
                }
            });
        step2aResolutionProfile.workerChunks = static_cast<U32>(chunkCount);
        step2aResolutionProfile.workerJoinMs = std::chrono::duration<double, std::milli>(
            Step2aCpuScope::Clock::now() - workerStart).count();

        static thread_local std::array<Step2aPollQuota, 4> movingTexturePolls{};
        std::array<Step2aPollQuota, 4> otherTexturePolls{};
        if (regionChangedOrUnloaded) movingTexturePolls = {};
        auto& [residentPolls, missingPolls, escalatedPolls, promotedPolls] =
            movingInteractiveView ? movingTexturePolls : otherTexturePolls;
        const bool movingPollLimits = texResolver.isCameraMovingForBudget && !allowWarmupPollBurst;
        const U32 residentLimit = movingPollLimits ? 16u : 64u;
        const U32 escalatedLimit = movingPollLimits ? 12u : 64u;
        const U32 promotedLimit = movingPollLimits ? 48u : 128u;
        // Live world texture slots are already resolved lock-free by the worker into r.draw; cap
        // stationary descriptor-refresh bursts so mip-shrink/streaming waves drain smoothly across
        // 4-6 frames instead of stacking 1,300+ synchronous polls & shard mutex locks in one frame.
        constexpr U32 kStationarySlotChangedPollLimit = 192u;
        U32 stationarySlotChangedPollsIssued = 0u;
        const auto admitPostCandidatePoll = [&](const Step2aResolvedEntry& r) {
            if (!r.needsLightweightTexPoll) return false;
            // Keep the existing near-first warmup and capture behavior. In an
            // interactive moving view charge exactly one class even if flags overlap.
            const bool urgent = r.screenGoalEscalated || r.promotedOrReadyTexSlot || r.hasFallbackOrMissingTexSlot;
            if (allowWarmupPollBurst && urgent) return true;
            if (movingInteractiveView)
            {
                if (r.slotChangedSinceDesc) return promotedPolls.take(promotedLimit);
                if (r.screenGoalEscalated) return escalatedPolls.take(escalatedLimit);
                if (r.promotedOrReadyTexSlot) return promotedPolls.take(promotedLimit);
                if (r.hasFallbackOrMissingTexSlot) return missingPolls.take(64u);
                return residentPolls.take(residentLimit);
            }
            const bool slotChangedAllowed =
                r.slotChangedSinceDesc && (stationarySlotChangedPollsIssued < kStationarySlotChangedPollLimit);
            const bool allowed =
                residentPolls.issued < residentLimit ||
                (r.screenGoalEscalated && escalatedPolls.issued < escalatedLimit) ||
                (r.promotedOrReadyTexSlot && (slotChangedAllowed || promotedPolls.issued < promotedLimit)) ||
                (r.hasFallbackOrMissingTexSlot && missingPolls.issued < 64u);
            if (!allowed) return false;
            if (r.screenGoalEscalated) ++escalatedPolls.issued;
            else if (r.promotedOrReadyTexSlot)
            {
                if (slotChangedAllowed) ++stationarySlotChangedPollsIssued;
                else ++promotedPolls.issued;
            }
            else if (r.hasFallbackOrMissingTexSlot) ++missingPolls.issued;
            else ++residentPolls.issued;
            return true;
        };
        for (std::size_t chunkIdx = 0u; chunkIdx < chunkCount; ++chunkIdx)
        {
            const std::size_t startIdx = chunkIdx * kStep2aChunkSize;
            WorkerHarvestChunk& chunk = chunksPtr[chunkIdx];
            sFrameVisibleAlphaMaskMarkedCount += chunk.workerVisibleAlphaMarked;
            const std::size_t localCount = chunk.entries.size();
            for (std::size_t li = 0u; li < localCount; ++li)
            {
                Step2aResolvedEntry& r = chunk.entries[li];
                const PendingStaticDraw& item = pendingDraws[pendingOrder[startIdx + li]];
                if (!r.fastHit)
                {
                    executeSequentialStep2aItem(item);
                    continue;
                }
                if (activeStep2aProfile) ++activeStep2aProfile->workerHits;
                const std::uint16_t effOwnerDecIdx =
                    (item.ownerDecisionIdx != 0u) ? item.ownerDecisionIdx : r.ownerDecisionIdx;
                const bool savedWorkerHideInMainView = activeHarvestHideInMainCameraView;
                struct ScopedWorkerHideInMainViewReset
                {
                    bool& flag;
                    bool prev;
                    ~ScopedWorkerHideInMainViewReset() noexcept { flag = prev; }
                } scopedWorkerHideReset{activeHarvestHideInMainCameraView, savedWorkerHideInMainView};
                if (effOwnerDecIdx != 0u && effOwnerDecIdx < sRoFrameAvatarDecisions.size())
                {
                    const auto& dec = sRoFrameAvatarDecisions[effOwnerDecIdx];
                    if (dec.avLocalId != 0u && item.info != nullptr)
                    {
                        updateFastDrawInfoDescOwnerIfZero(item.info, dec.avLocalId);
                    }
                    if (item.ownerDecisionIdx == 0u &&
                        !dec.isSelf &&
                        dec.isBakingImpostorThisFrame &&
                        !dec.isInvisible &&
                        !dec.isJellyDoll &&
                        !dec.isCloudUnready &&
                        item.info != nullptr)
                    {
                        sRoFrameAvatarBakeReplays[effOwnerDecIdx].push_back(
                            BakedStep2aReplayDraw{item.info, item.passType, item.passDrawMode, item.passPoolType, false});
                    }
                    const bool isHiddenSelfWorkerItem =
                        dec.isSelf && isSelfDrawInfoHiddenInMouselook(item.info, 0u);
                    if ((!dec.isSelf && (dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready || dec.suppress3DInMainView)) ||
                        (isHiddenSelfWorkerItem && !retainMouselookHiddenSelfDraws))
                    {
                        markVbRangeRendered(r.vb, r.vStart, r.vEnd, r.sliceCacheKey);
                        continue;
                    }
                    if (isHiddenSelfWorkerItem)
                    {
                        activeHarvestHideInMainCameraView = true;
                    }
                }
                const U32 neededDraws = r.isMultiTexHit ? r.multiSubCount : 1u;
                const U32 neededIndices = r.isMultiTexHit ? r.totalSubIndexCount : r.draw.indexCount;
                if (mergedDraws.size() + neededDraws > kMaxDirectNativeSceneDraws ||
                    staticDrawsEmitted + neededDraws > kMaxDirectNativeStaticDraws ||
                    staticVertsEmitted + r.vCount > kMaxDirectNativeStaticVertices ||
                    staticIndicesEmitted + neededIndices > kMaxDirectNativeStaticIndices)
                {
                    continue;
                }
                if ((staticVertsEmitted + r.vCount > (kMaxDirectNativeStaticVertices - 65536u) ||
                     staticDrawsEmitted >= (kMaxDirectNativeStaticDraws - 512u)) &&
                    item.distSq > (zFar * zFar * 1.25f))
                {
                    continue;
                }
                if (isVbRangeRendered(r.vb, r.vStart, r.vEnd) || renderedDrawKeys.contains(r.drawKey))
                {
                    continue;
                }
                auto isTexPermanentlyMissing = [](LLViewerTexture* tPtr) noexcept -> bool {
                    if (!tPtr) return false;
                    return (tPtr->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                            tPtr->getType() == LLViewerTexture::LOD_TEXTURE) &&
                           static_cast<const LLViewerFetchedTexture*>(tPtr)->isMissingAsset();
                };
                auto computeTexTargetExtForGoal = [&](LLViewerTexture* tPtr, U32 goalDim, bool isPbrMat) noexcept -> U32 {
                    if (!tPtr || isTexPermanentlyMissing(tPtr)) return 0u;
                    const U32 maxD = isPbrMat
                        ? nativePbrTextureEffectiveGoalDim(tPtr, goalDim)
                        : std::min<U32>(kDirectNativeWorldTexDim, goalDim);
                    const U32 fullE = static_cast<U32>(std::max<S32>(tPtr->getFullWidth(), tPtr->getFullHeight()));
                    return (fullE > 0u) ? std::min<U32>(maxD, fullE) : maxD;
                };
                auto computeEffectiveTexTargetExtForGoal = [&](U32 sIdx, LLViewerTexture* tPtr, U32 goalDim, bool isPbrMat) noexcept -> U32 {
                    if (!tPtr || isTexPermanentlyMissing(tPtr)) return 0u;
                    U32 effGoal = goalDim;
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(sIdx);
                    if (wi < kDirectNativeWorldTexSlotCount)
                    {
                        const U32 srcE = nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                        if (srcE > 0u)
                        {
                            const U32 fbGoal = SceneWorldTexResolver::applyGpuMipFeedbackGoalAdjustment(
                                goalDim, kDirectNativeWorldTexDim, wi, srcE, true);
                            if (fbGoal < effGoal)
                            {
                                effGoal = fbGoal;
                            }
                        }
                    }
                    return computeTexTargetExtForGoal(tPtr, effGoal, isPbrMat);
                };
                auto isSlotAtTargetExt = [&](U32 sIdx, LLViewerTexture* tPtr, U32 tgtE) noexcept -> bool {
                    if (!tPtr || isTexPermanentlyMissing(tPtr)) return true;
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(sIdx);
                    if (wi >= kDirectNativeWorldTexSlotCount) return false;
                    const U32 srcE = nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed);
                    return srcE > 0u && srcE >= tgtE;
                };
                auto wasTexKeyGoalDeferredByBudget = [&](U64 tKey, U32 goalDim) noexcept -> bool {
                    return SceneWorldTexResolver::isPersistTexKeyGoalBelow(tKey, goalDim);
                };
                const U32 effItemPoolType = (item.passType == LLRenderPass::PASS_ALPHA)
                    ? static_cast<U32>(LLDrawPool::POOL_ALPHA)
                    : item.passPoolType;
                const bool itemUsesMaskOrFoliageQuota =
                    (item.passDrawMode == 1u) ||
                    (item.passType == LLRenderPass::PASS_ALPHA_MASK) ||
                    (item.passType == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK) ||
                    (effItemPoolType == LLDrawPool::POOL_TREE) ||
                    (effItemPoolType == LLDrawPool::POOL_GRASS) ||
                    r.canAutoPromoteMask;
                if (r.isMultiTexHit)
                {
                    const bool runMultiPollNow = admitPostCandidatePoll(r);
                    if (runMultiPollNow)
                    {
                        const U32 savedScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
                        const bool savedMaskFoliage = texResolverPtr->activeDrawIsAlphaMaskOrFoliage;
                        const bool savedParticleFlag = texResolverPtr->activeDrawIsParticle;
                        texResolverPtr->activeDrawScreenGoalDim = r.screenGoalDim;
                        texResolverPtr->activeDrawIsAlphaMaskOrFoliage = itemUsesMaskOrFoliageQuota;
                        texResolverPtr->activeDrawIsParticle = item.isParticleDraw;
                        const U32 newNormSlot = (r.normalTex != nullptr)
                            ? resolveWorldTextureSrvSlot(r.normalTex, 0u, false, r.screenGoalDim, true, false)
                            : 0u;
                        const U32 newOrmSlot = (r.ormTex != nullptr)
                            ? resolveWorldTextureSrvSlot(r.ormTex, 0u, false, r.screenGoalDim, false, false)
                            : 0u;
                        std::array<U32, kMaxFastDrawSubBatches> newSubSlots{};
                        std::array<U32, kMaxFastDrawSubBatches> newSubTgtExts{};
                        const bool normDeferredM = wasTexKeyGoalDeferredByBudget(r.normalKey, r.screenGoalDim);
                        const bool ormDeferredM  = wasTexKeyGoalDeferredByBudget(r.ormKey, r.screenGoalDim);
                        const U32 normEffTgtM = computeEffectiveTexTargetExtForGoal(newNormSlot, r.normalTex, r.screenGoalDim, false);
                        const U32 ormEffTgtM  = computeEffectiveTexTargetExtForGoal(newOrmSlot, r.ormTex, r.screenGoalDim, false);
                        bool allSubsAtTarget =
                            isSlotAtTargetExt(newNormSlot, r.normalTex, normEffTgtM) &&
                            isSlotAtTargetExt(newOrmSlot, r.ormTex, ormEffTgtM);
                        bool anySubGoalDeferred = normDeferredM || ormDeferredM;
                        U32 updatedTotalSubIdx = 0u;
                        for (U32 si = 0u; si < r.multiSubCount; ++si)
                        {
                            Step2aMultiSubDraw& msd = chunk.multiSubDraws[r.multiSubOffset + si];
                            const bool wantSubAlpha = r.requiresPrimaryAlpha || r.canPromoteBlinnAlpha || r.canAutoPromoteMask;
                            const U32 sSlot = (msd.tex != nullptr)
                                ? resolveWorldTextureSrvSlot(msd.tex, 2u, false, r.screenGoalDim, false, wantSubAlpha)
                                : msd.texSlot;
                            newSubSlots[si] = sSlot;
                            const bool subDeferred = wasTexKeyGoalDeferredByBudget(msd.texKey, r.screenGoalDim);
                            anySubGoalDeferred = anySubGoalDeferred || subDeferred;
                            const U32 subEffTgt = computeEffectiveTexTargetExtForGoal(sSlot, msd.tex, r.screenGoalDim, false);
                            newSubTgtExts[si] = subDeferred ? msd.prevTexTargetExt : subEffTgt;
                            allSubsAtTarget = allSubsAtTarget && isSlotAtTargetExt(sSlot, msd.tex, subEffTgt);

                            U32 effSubKind = msd.basePipelineKind;
                            float effSubCutoff = msd.baseAlphaCutoff;
                            const bool subMasked = texSlotIsMasked(sSlot);
                            if (effSubKind == 0u && r.canAutoPromoteMask && subMasked)
                            {
                                effSubKind = 1u;
                                effSubCutoff = std::clamp(r.autoMaskCutoff, 0.02f, 0.99f);
                            }
                            else if (effSubKind == 0u &&
                                     r.canPromoteBlinnAlpha &&
                                     texSlotHasAlphaChannel(sSlot, msd.tex))
                            {
                                effSubKind = 2u;
                                effSubCutoff = 0.01f;
                            }
                            else if (r.canDemoteOpaqueBc1Alpha &&
                                     alphaDrawIsSolid(effSubKind, effSubCutoff, sSlot, msd.tex))
                            {
                                effSubKind = 0u;
                                effSubCutoff = 0.0f;
                            }
                            msd.texSlot = sSlot;
                            msd.skipSubDraw =
                                (effSubKind != 0u && texSlotIsFullyTransparent(sSlot)) ||
                                (msd.tex != nullptr &&
                                 (sSlot == 2u || sSlot == 0u) &&
                                 (effSubKind == 1u ||
                                  effSubKind == 2u ||
                                  effItemPoolType == LLDrawPool::POOL_TREE ||
                                  effItemPoolType == LLDrawPool::POOL_GRASS));
                            msd.draw.textureSlot = sSlot;
                            msd.draw.normalTextureSlot = newNormSlot;
                            msd.draw.ormTextureSlot = newOrmSlot;
                            msd.draw.materialFlags &= ~(1u | 2u | 4u | 8u);
                            if (newNormSlot != 0u) msd.draw.materialFlags |= 1u;
                            if (newOrmSlot != 0u) msd.draw.materialFlags |= 8u;
                            msd.draw.pipelineKind = effSubKind;
                            msd.draw.isWater = (effSubKind == 3u);
                            msd.draw.texCoordScaleBias[2] = effSubCutoff;
                            msd.draw.texCoordScaleBias[3] = (effSubKind == 2u) ? 1.0f : 0.0f;
                            firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                                r.geomFurShell,
                                r.geomFurShellTier,
                                msd.draw.pipelineKind,
                                (msd.draw.materialFlags & 32u) != 0u,
                                msd.draw.materialParams[0],
                                msd.draw.materialParams[1],
                                msd.draw.materialParams[2],
                                msd.draw.isWater,
                                msd.draw.isTerrain,
                                msd.draw.isParticle,
                                (item.passType == LLRenderPass::PASS_GRASS) ||
                                    (effItemPoolType == LLDrawPool::POOL_TREE) ||
                                    (effItemPoolType == LLDrawPool::POOL_GRASS),
                                (msd.draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                                (msd.draw.materialFlags & kMatFlagUnlitFullbright) != 0u,
                                msd.draw.isFurShell,
                                msd.draw.furShellTier);
                            msd.draw.furShellCollapse = msd.draw.isFurShell ? r.furShellCollapse : nullptr;
                            msd.draw.furShellMultiTexSubDraw = (msd.draw.furShellCollapse != nullptr);
                            if (!msd.skipSubDraw)
                            {
                                updatedTotalSubIdx += msd.draw.indexCount;
                            }
                        }
                        texResolverPtr->activeDrawScreenGoalDim = savedScreenGoal;
                        texResolverPtr->activeDrawIsAlphaMaskOrFoliage = savedMaskFoliage;
                        texResolverPtr->activeDrawIsParticle = savedParticleFlag;
                        r.normalSlot = newNormSlot;
                        r.ormSlot = newOrmSlot;
                        r.totalSubIndexCount = updatedTotalSubIdx;
                        const U32 normTgtExt = normDeferredM ? r.prevNormTargetExt : normEffTgtM;
                        const U32 ormTgtExt  = ormDeferredM ? r.prevOrmTargetExt : ormEffTgtM;
                        const float goalVsize = static_cast<float>(r.screenGoalDim) * static_cast<float>(r.screenGoalDim);
                        r.primaryMinVsize = std::max(r.primaryMinVsize, goalVsize);
                        r.secondaryMinVsize = std::max(r.secondaryMinVsize, goalVsize);
                        const U32 persistedMultiGoalDim = anySubGoalDeferred ? r.prevScreenGoalDim : r.screenGoalDim;
                        updateFastDrawInfoDescMultiTexWarmupSlots(
                            item.info,
                            newSubSlots.data(),
                            newSubTgtExts.data(),
                            r.multiSubCount,
                            newNormSlot,
                            newOrmSlot,
                            0u,
                            persistedMultiGoalDim,
                            normTgtExt,
                            ormTgtExt,
                            nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                            frameNum,
                            !allSubsAtTarget || anySubGoalDeferred,
                            frameNum);
                    }

                    // R145: Match RetainedGroups' 1-in-8 settled texture-stats cadence for worker hits
                    // while always calling harvestedTextureKeys.note() every frame for VRAM safety.
                    const bool refreshSettledMultiTexStats =
                        runMultiPollNow ||
                        r.needsLightweightTexPoll ||
                        (((frameNum + static_cast<U32>(r.sliceCacheKey)) & 7u) == 0u);
                    const U32 savedStatsScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
                    texResolverPtr->activeDrawScreenGoalDim = r.screenGoalDim;
                    if (r.normalKey != 0u)
                    {
                        if (firedodoIsWorldTexSrvSlot(r.normalSlot))
                        {
                            harvestedTextureKeys.note(r.normalSlot, r.normalKey);
                        }
                        if (runMultiPollNow)
                        {
                            refreshWorldTextureStats(r.normalTex, r.secondaryMinVsize, r.normalSlot, true);
                        }
                        else if (refreshSettledMultiTexStats)
                        {
                            refreshReplayedWorldTextureStats(r.normalTex, r.secondaryMinVsize, r.normalSlot, true);
                        }
                    }
                    if (r.ormKey != 0u)
                    {
                        if (firedodoIsWorldTexSrvSlot(r.ormSlot))
                        {
                            harvestedTextureKeys.note(r.ormSlot, r.ormKey);
                        }
                        if (runMultiPollNow)
                        {
                            refreshWorldTextureStats(r.ormTex, r.secondaryMinVsize, r.ormSlot);
                        }
                        else if (refreshSettledMultiTexStats)
                        {
                            refreshReplayedWorldTextureStats(r.ormTex, r.secondaryMinVsize, r.ormSlot);
                        }
                    }
                    const bool isFastFoliageCard =
                        (item.passType == LLRenderPass::PASS_GRASS) ||
                        (item.passPoolType == LLDrawPool::POOL_TREE) ||
                        (item.passPoolType == LLDrawPool::POOL_GRASS);
                    bool anyMultiSubEmitted = false;
                    bool anyMultiSubSkipped = false;
                    activeHarvestAvatarDecIdx = effOwnerDecIdx;
                    for (U32 si = 0u; si < r.multiSubCount; ++si)
                    {
                        Step2aMultiSubDraw& msd = chunk.multiSubDraws[r.multiSubOffset + si];
                        if (msd.texKey != 0u)
                        {
                            if (firedodoIsWorldTexSrvSlot(msd.texSlot))
                            {
                                harvestedTextureKeys.note(msd.texSlot, msd.texKey);
                            }
                            if (runMultiPollNow)
                            {
                                refreshWorldTextureStats(msd.tex, r.primaryMinVsize, msd.texSlot);
                            }
                            else if (refreshSettledMultiTexStats)
                            {
                                refreshReplayedWorldTextureStats(msd.tex, r.primaryMinVsize, msd.texSlot);
                            }
                        }
                        if (msd.tex != nullptr &&
                            (msd.draw.pipelineKind == 1u || msd.draw.pipelineKind == 2u || isFastFoliageCard ||
                             r.canAutoPromoteMask || r.canPromoteBlinnAlpha) &&
                            (!msd.workerMarkedAlphaMask || msd.texSlot == 0u || msd.texSlot == 2u))
                        {
                            markAndBoostVisibleAlphaOrMaskTex(msd.tex, msd.texKey, msd.texSlot);
                        }
                        if (msd.skipSubDraw)
                        {
                            anyMultiSubSkipped = true;
                            continue;
                        }
                        const auto firstDraw = profileWorldStaticInputs ? mergedDraws.size() : 0u;
                        {
                            sPendingExactWorldTrans = r.exactWorldTrans;
                            sPendingExactWorldTransValid = true;
                            sPendingMultiLodSliceKey = r.sliceCacheKey;
                        }
                        pushMergedDraw(msd.draw, msd.velocityKey, isFastFoliageCard, !runMultiPollNow);
                        if (profileWorldStaticInputs) noteWorldInputAppends(item.passType, item.info, firstDraw);
                        recordCapturedCandidateDraw(item.info, mergedDraws.size() - 1u, msd.velocityKey, r.drawKey);
                        ++staticArenaDrawsEmittedThisFrame;
                        if (msd.draw.isWater)
                        {
                            ++waterDrawsEmitted;
                        }
                        staticIndicesEmitted += msd.draw.indexCount;
                        ++staticDrawsEmitted;
                        anyMultiSubEmitted = true;
                    }
                    activeHarvestAvatarDecIdx = 0u;
                    texResolverPtr->activeDrawScreenGoalDim = savedStatsScreenGoal;
                    if (anyMultiSubEmitted)
                    {
                        staticVertsEmitted += r.vCount;
                        if (!anyMultiSubSkipped)
                        {
                            renderedDrawKeys.insert(r.drawKey);
                            markVbRangeRendered(r.vb, r.vStart, r.vEnd, r.sliceCacheKey);
                        }
                        else
                        {
                            markVbRangeRendered(r.vb, r.vStart, r.vEnd, 0u);
                        }
                    }
                    else if (anyMultiSubSkipped)
                    {
                        markVbRangeRendered(r.vb, r.vStart, r.vEnd, 0u);
                    }
                    if (((frameNum + static_cast<U32>(r.sliceCacheKey)) & 15u) == 0u)
                    {
                        auto itSlice = staticVboSliceCache.find(r.sliceCacheKey);
                        if (itSlice != staticVboSliceCache.end())
                        {
                            itSlice->second.lastUsedFrame = frameNum;
                            if (r.vb != nullptr &&
                                (item.info == nullptr || item.info->mTextureMatrix == nullptr) &&
                                itSlice->second.arenaGeneration == sStaticArenaGeneration &&
                                frameNum >= itSlice->second.lastMutatedFrame + 180u)
                            {
                                firedodoNoteVboGpuArenaResident(r.vb, frameNum);
                            }
                        }
                    }
                    continue;
                }
                const bool runSinglePollNow = admitPostCandidatePoll(r);
                if (runSinglePollNow)
                {
                    const U32 savedScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
                    const bool savedMaskFoliage = texResolverPtr->activeDrawIsAlphaMaskOrFoliage;
                    const bool savedParticleFlag = texResolverPtr->activeDrawIsParticle;
                    texResolverPtr->activeDrawScreenGoalDim = r.screenGoalDim;
                    texResolverPtr->activeDrawIsAlphaMaskOrFoliage = itemUsesMaskOrFoliageQuota;
                    texResolverPtr->activeDrawIsParticle = item.isParticleDraw;
                    const U32 primFallback = (r.isPbrMatDraw && r.primaryTex == nullptr) ? 0u : 2u;
                    const bool wantPrimAlpha = r.requiresPrimaryAlpha || r.canPromoteBlinnAlpha || r.canAutoPromoteMask;
                    const U32 newPrimSlot = (r.primaryTex != nullptr)
                        ? resolveWorldTextureSrvSlot(
                              r.primaryTex, primFallback, false, r.screenGoalDim, false, wantPrimAlpha)
                        : r.texSlot;
                    const U32 newNormSlot = (r.normalTex != nullptr)
                        ? resolveWorldTextureSrvSlot(r.normalTex, 0u, false, r.screenGoalDim, true, false)
                        : 0u;
                    const U32 newOrmSlot = (r.ormTex != nullptr)
                        ? resolveWorldTextureSrvSlot(r.ormTex, 0u, false, r.screenGoalDim, false, false)
                        : 0u;
                    const U32 newEmSlot = (r.emissiveTex != nullptr)
                        ? resolveWorldTextureSrvSlot(r.emissiveTex, 0u, false, r.screenGoalDim, false, false)
                        : 0u;
                    texResolverPtr->activeDrawScreenGoalDim = savedScreenGoal;
                    texResolverPtr->activeDrawIsAlphaMaskOrFoliage = savedMaskFoliage;
                    texResolverPtr->activeDrawIsParticle = savedParticleFlag;

                    U32 effKind = r.basePipelineKind;
                    float effCutoff = r.baseAlphaCutoff;
                    const bool primMasked = texSlotIsMasked(newPrimSlot);
                    if (effKind == 0u && r.canAutoPromoteMask && primMasked)
                    {
                        effKind = 1u;
                        effCutoff = std::clamp(r.autoMaskCutoff, 0.02f, 0.99f);
                    }
                    else if (effKind == 0u &&
                             r.canPromoteBlinnAlpha &&
                             texSlotHasAlphaChannel(newPrimSlot, r.primaryTex))
                    {
                        effKind = 2u;
                        effCutoff = 0.01f;
                    }
                    else if (r.canDemoteOpaqueBc1Alpha &&
                             alphaDrawIsSolid(effKind, effCutoff, newPrimSlot, r.primaryTex))
                    {
                        effKind = 0u;
                        effCutoff = 0.0f;
                    }

                    r.texSlot = newPrimSlot;
                    r.normalSlot = newNormSlot;
                    r.ormSlot = newOrmSlot;
                    r.emissiveSlot = newEmSlot;
                    r.skipDrawEmission =
                        (!r.isPbrMatDraw && effKind != 0u && texSlotIsFullyTransparent(newPrimSlot)) ||
                        (r.primaryTex != nullptr &&
                         (newPrimSlot == 2u || newPrimSlot == 0u) &&
                         (effKind == 1u ||
                          effKind == 2u ||
                          effItemPoolType == LLDrawPool::POOL_TREE ||
                          effItemPoolType == LLDrawPool::POOL_GRASS));
                    r.draw.textureSlot = newPrimSlot;
                    r.draw.normalTextureSlot = newNormSlot;
                    r.draw.ormTextureSlot = newOrmSlot;
                    r.draw.emissiveTextureSlot = newEmSlot;
                    r.draw.materialFlags &= ~(1u | 2u | 4u | 8u);
                    if (newNormSlot != 0u) r.draw.materialFlags |= 1u;
                    if (r.isPbrMatDraw)
                    {
                        if (newOrmSlot != 0u) r.draw.materialFlags |= 2u;
                        if (newEmSlot != 0u) r.draw.materialFlags |= 4u;
                        if (newEmSlot != 0u && item.info && item.info->mGLTFMaterial.notNull())
                        {
                            const float emLuma = std::max({
                                std::isfinite(item.info->mGLTFMaterial->mEmissiveColor.mV[0]) ? item.info->mGLTFMaterial->mEmissiveColor.mV[0] : 0.0f,
                                std::isfinite(item.info->mGLTFMaterial->mEmissiveColor.mV[1]) ? item.info->mGLTFMaterial->mEmissiveColor.mV[1] : 0.0f,
                                std::isfinite(item.info->mGLTFMaterial->mEmissiveColor.mV[2]) ? item.info->mGLTFMaterial->mEmissiveColor.mV[2] : 0.0f});
                            r.draw.materialParams[2] = std::clamp(emLuma, 0.0f, 64.0f);
                        }
                    }
                    else if (newOrmSlot != 0u)
                    {
                        r.draw.materialFlags |= 8u;
                    }
                    r.draw.pipelineKind = effKind;
                    r.draw.isWater = (effKind == 3u);
                    r.draw.texCoordScaleBias[2] = effCutoff;
                    r.draw.texCoordScaleBias[3] = (effKind == 2u) ? 1.0f : 0.0f;
                    firedodo_d3d12_fur_shell_class::resolveStaticCachedFurShell(
                        r.geomFurShell,
                        r.geomFurShellTier,
                        r.draw.pipelineKind,
                        (r.draw.materialFlags & 32u) != 0u,
                        r.draw.materialParams[0],
                        r.draw.materialParams[1],
                        r.draw.materialParams[2],
                        r.draw.isWater,
                        r.draw.isTerrain,
                        r.draw.isParticle,
                        (item.passType == LLRenderPass::PASS_GRASS) ||
                            (effItemPoolType == LLDrawPool::POOL_TREE) ||
                            (effItemPoolType == LLDrawPool::POOL_GRASS),
                        (r.draw.materialFlags & kMatFlagPlanarMirrorReceiver) != 0u,
                        (r.draw.materialFlags & kMatFlagUnlitFullbright) != 0u,
                        r.draw.isFurShell,
                        r.draw.furShellTier);
                    r.draw.furShellCollapse = r.draw.isFurShell ? r.furShellCollapse : nullptr;

                    const U32 secFbGoalDim = texResolverPtr->computeSecondaryGoalDimFromPrimaryFeedback(
                        r.primaryTex, newPrimSlot, r.screenGoalDim, !itemUsesMaskOrFoliageQuota);
                    const bool primDeferred = wasTexKeyGoalDeferredByBudget(r.texKey, r.screenGoalDim);
                    const bool normDeferred = wasTexKeyGoalDeferredByBudget(r.normalKey, secFbGoalDim);
                    const bool ormDeferred  = wasTexKeyGoalDeferredByBudget(r.ormKey, secFbGoalDim);
                    const bool emDeferred   = wasTexKeyGoalDeferredByBudget(r.emissiveKey, secFbGoalDim);
                    const bool anyGoalDeferred = primDeferred || normDeferred || ormDeferred || emDeferred;
                    const U32 primEffTgt = computeEffectiveTexTargetExtForGoal(newPrimSlot, r.primaryTex, r.screenGoalDim, r.isPbrMatDraw);
                    const U32 normEffTgt = computeEffectiveTexTargetExtForGoal(newNormSlot, r.normalTex, secFbGoalDim, r.isPbrMatDraw);
                    const U32 ormEffTgt  = computeEffectiveTexTargetExtForGoal(newOrmSlot, r.ormTex, secFbGoalDim, r.isPbrMatDraw);
                    const U32 emEffTgt   = computeEffectiveTexTargetExtForGoal(newEmSlot, r.emissiveTex, secFbGoalDim, r.isPbrMatDraw);
                    const U32 primTgtExt = primDeferred ? r.prevTexTargetExt : primEffTgt;
                    const U32 normTgtExt = normDeferred ? r.prevNormTargetExt : normEffTgt;
                    const U32 ormTgtExt  = ormDeferred ? r.prevOrmTargetExt : ormEffTgt;
                    const U32 emTgtExt   = emDeferred ? r.prevEmTargetExt : emEffTgt;
                    if (primTgtExt > 0u)
                    {
                        r.primaryMinVsize = std::max(r.primaryMinVsize, static_cast<float>(primTgtExt) * static_cast<float>(primTgtExt));
                    }
                    const float secGoalVsize = static_cast<float>(secFbGoalDim) * static_cast<float>(secFbGoalDim);
                    r.secondaryMinVsize = secGoalVsize;
                    const bool warmupStillPending =
                        anyGoalDeferred ||
                        !(isSlotAtTargetExt(newPrimSlot, r.primaryTex, primEffTgt) &&
                          isSlotAtTargetExt(newNormSlot, r.normalTex, normEffTgt) &&
                          isSlotAtTargetExt(newOrmSlot, r.ormTex, ormEffTgt) &&
                          isSlotAtTargetExt(newEmSlot, r.emissiveTex, emEffTgt));
                    const U32 persistedGoalDim = anyGoalDeferred ? r.prevScreenGoalDim : r.screenGoalDim;
                    updateFastDrawInfoDescWarmupSlots(
                        item.info,
                        newPrimSlot,
                        newNormSlot,
                        newOrmSlot,
                        newEmSlot,
                        persistedGoalDim,
                        primTgtExt,
                        normTgtExt,
                        ormTgtExt,
                        emTgtExt,
                        nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire),
                        frameNum,
                        warmupStillPending,
                        frameNum);
                }

                // R145: Match RetainedGroups' 1-in-8 settled texture-stats cadence for single-tex
                // worker hits while always noting harvestedTextureKeys every frame for VRAM safety.
                const bool refreshSettledSingleTexStats =
                    runSinglePollNow ||
                    r.needsLightweightTexPoll ||
                    (((frameNum + static_cast<U32>(r.sliceCacheKey)) & 7u) == 0u);
                const U32 savedStatsScreenGoal = texResolverPtr->activeDrawScreenGoalDim;
                texResolverPtr->activeDrawScreenGoalDim = r.screenGoalDim;
                if (r.texKey != 0u)
                {
                    if (firedodoIsWorldTexSrvSlot(r.texSlot))
                    {
                        harvestedTextureKeys.note(r.texSlot, r.texKey);
                    }
                    if (runSinglePollNow)
                    {
                        refreshWorldTextureStats(r.primaryTex, r.primaryMinVsize, r.texSlot);
                    }
                    else if (refreshSettledSingleTexStats)
                    {
                        refreshReplayedWorldTextureStats(r.primaryTex, r.primaryMinVsize, r.texSlot);
                    }
                }
                if (refreshSettledSingleTexStats && (r.normalKey != 0u || r.ormKey != 0u || r.emissiveKey != 0u))
                {
                    const U32 secReplayGoalDim = texResolverPtr->computeSecondaryGoalDimFromPrimaryFeedback(
                        r.primaryTex, r.texSlot, r.screenGoalDim, !itemUsesMaskOrFoliageQuota);
                    texResolverPtr->activeDrawScreenGoalDim = secReplayGoalDim;
                }
                if (r.normalKey != 0u)
                {
                    if (firedodoIsWorldTexSrvSlot(r.normalSlot))
                    {
                        harvestedTextureKeys.note(r.normalSlot, r.normalKey);
                    }
                    if (runSinglePollNow)
                    {
                        refreshWorldTextureStats(r.normalTex, r.secondaryMinVsize, r.normalSlot, true);
                    }
                    else if (refreshSettledSingleTexStats)
                    {
                        refreshReplayedWorldTextureStats(r.normalTex, r.secondaryMinVsize, r.normalSlot, true);
                    }
                }
                if (r.ormKey != 0u)
                {
                    if (firedodoIsWorldTexSrvSlot(r.ormSlot))
                    {
                        harvestedTextureKeys.note(r.ormSlot, r.ormKey);
                    }
                    if (runSinglePollNow)
                    {
                        refreshWorldTextureStats(r.ormTex, r.secondaryMinVsize, r.ormSlot);
                    }
                    else if (refreshSettledSingleTexStats)
                    {
                        refreshReplayedWorldTextureStats(r.ormTex, r.secondaryMinVsize, r.ormSlot);
                    }
                }
                if (r.emissiveKey != 0u)
                {
                    if (firedodoIsWorldTexSrvSlot(r.emissiveSlot))
                    {
                        harvestedTextureKeys.note(r.emissiveSlot, r.emissiveKey);
                    }
                    if (runSinglePollNow)
                    {
                        refreshWorldTextureStats(r.emissiveTex, r.secondaryMinVsize, r.emissiveSlot);
                    }
                    else if (refreshSettledSingleTexStats)
                    {
                        refreshReplayedWorldTextureStats(r.emissiveTex, r.secondaryMinVsize, r.emissiveSlot);
                    }
                }
                texResolverPtr->activeDrawScreenGoalDim = savedStatsScreenGoal;

                if (r.primaryTex != nullptr &&
                    (r.draw.pipelineKind == 1u || r.draw.pipelineKind == 2u ||
                     effItemPoolType == LLDrawPool::POOL_TREE ||
                     effItemPoolType == LLDrawPool::POOL_GRASS ||
                     r.canAutoPromoteMask || r.canPromoteBlinnAlpha) &&
                    (!r.workerMarkedAlphaMask || r.texSlot == 0u || r.texSlot == 2u))
                {
                    markAndBoostVisibleAlphaOrMaskTex(r.primaryTex, r.texKey, r.texSlot);
                }
                if (r.skipDrawEmission)
                {
                    markVbRangeRendered(r.vb, r.vStart, r.vEnd, 0u);
                    continue;
                }

                if (r.hasPbrRoleUvPair && mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                {
                    mergedPbrRoleUvPairs.push_back(r.pbrRoleUvPair);
                    r.draw.pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                }
                const bool isFastFoliageCard =
                    (item.passType == LLRenderPass::PASS_GRASS) ||
                    (item.passPoolType == LLDrawPool::POOL_TREE) ||
                    (item.passPoolType == LLDrawPool::POOL_GRASS);
                activeHarvestAvatarDecIdx = effOwnerDecIdx;
                const auto firstDraw = profileWorldStaticInputs ? mergedDraws.size() : 0u;
                {
                    sPendingExactWorldTrans = r.exactWorldTrans;
                    sPendingExactWorldTransValid = true;
                    sPendingMultiLodSliceKey = r.sliceCacheKey;
                }
                pushMergedDraw(r.draw, r.velocityKey, isFastFoliageCard, !runSinglePollNow);
                if (profileWorldStaticInputs) noteWorldInputAppends(item.passType, item.info, firstDraw);
                recordCapturedCandidateDraw(item.info, mergedDraws.size() - 1u, r.velocityKey, r.drawKey);
                activeHarvestAvatarDecIdx = 0u;
                ++staticArenaDrawsEmittedThisFrame;
                if (r.draw.isWater)
                {
                    ++waterDrawsEmitted;
                }
                staticVertsEmitted += r.vCount;
                staticIndicesEmitted += r.draw.indexCount;
                ++staticDrawsEmitted;
                renderedDrawKeys.insert(r.drawKey);
                markVbRangeRendered(r.vb, r.vStart, r.vEnd, r.sliceCacheKey);
                if (((frameNum + static_cast<U32>(r.sliceCacheKey)) & 15u) == 0u)
                {
                    auto itSlice = staticVboSliceCache.find(r.sliceCacheKey);
                    if (itSlice != staticVboSliceCache.end())
                    {
                        itSlice->second.lastUsedFrame = frameNum;
                        if (r.vb != nullptr &&
                            (item.info == nullptr || item.info->mTextureMatrix == nullptr) &&
                            itSlice->second.arenaGeneration == sStaticArenaGeneration &&
                            frameNum >= itSlice->second.lastMutatedFrame + 180u)
                        {
                            firedodoNoteVboGpuArenaResident(r.vb, frameNum);
                        }
                    }
                }
            }
        }
        if (movingInteractiveView)
        {
            for (auto& quota : movingTexturePolls) quota.nextFrame();
        }
    }
    else
    {
        for (const U32 drawIndex : sPendingStaticDrawOrder)
        {
            executeSequentialStep2aItem(pendingDraws[drawIndex]);
        }
    }
    activeHarvestPassType = 0u;
    activeStep2aProfile = nullptr;
    setStep2aArenaReserveHint(0u, 0u);
    tStep2aResolved = std::chrono::steady_clock::now();
    const double resolutionMs = std::chrono::duration<double, std::milli>(tStep2aResolved - tStep2aSorted).count();
    static thread_local U32 lastResolutionWarning = 0;
    if (resolutionMs >= 6.0 && (lastResolutionWarning == 0 || frameNum - lastResolutionWarning >= 30u))
    {
        lastResolutionWarning = frameNum;
        const auto& detail = step2aResolutionProfile.enabled ? step2aResolutionProfile : fallbackDetail;
        LL_INFOS("Firedodo") << "D3D12Step2aResolutionSlow frame=" << frameNum
            << " resolutionMs=" << resolutionMs << " pending=" << sPendingStaticDraws.size()
            << " workerSetupMs=" << workerSetupMs << " parallelForMs=" << step2aResolutionProfile.workerJoinMs
            << " mainAfterWorkerMs=" << std::max(0.0, resolutionMs - workerSetupMs - step2aResolutionProfile.workerJoinMs)
            << " fallbacks=" << step2aResolutionProfile.sequentialDraws << " timedFallbacks=" << detail.sequentialDraws
            << " fallbackMs=" << detail.sequentialDrawMs << " textureResolveMs=" << detail.textureResolveMs
            << " rawAdmissionMs=" << detail.rawAdmissionMs << " sliceBuildMs=" << detail.staticSliceBuildMs
            << " slicesBuilt=" << detail.staticSlicesBuilt << " moving=" << static_cast<int>(movingInteractiveView)
            << " snapshot=" << static_cast<int>(gSnapshot || gCubeSnapshot)
            << step2aMeshStagesLog() << LL_ENDL;
    }

    agentRegionNow = gAgent.getRegion();
    curPickRegionHandle = agentRegionNow ? agentRegionNow->getHandle() : 0u;
    curPickVolEpoch = sStaticWorldVolumeOctreeEpoch.load(std::memory_order_acquire);
    pickCamDx = camOriginArr[0] - sLastPickCamOrigin[0];
    pickCamDy = camOriginArr[1] - sLastPickCamOrigin[1];
    pickCamDz = camOriginArr[2] - sLastPickCamOrigin[2];
    pickCamMoveSq = pickCamDx * pickCamDx + pickCamDy * pickCamDy + pickCamDz * pickCamDz;
    const float pickCamFwdDot =
        camFwdArr[0] * sLastPickCamFwd[0] +
        camFwdArr[1] * sLastPickCamFwd[1] +
        camFwdArr[2] * sLastPickCamFwd[2];
    const bool hasActiveSelection =
        LLSelectMgr::instanceExists() &&
        LLSelectMgr::getInstance()->getSelection().notNull() &&
        !LLSelectMgr::getInstance()->getSelection()->isEmpty();
    const bool inBuildOrMousePick =
        (LLToolMgr::instanceExists() && LLToolMgr::getInstance()->inBuildMode()) ||
        (gViewerWindow != nullptr && gViewerWindow->getActive() &&
         (gViewerWindow->getLeftMouseDown() ||
          gViewerWindow->getRightMouseDown() ||
          gViewerWindow->getMiddleMouseDown() ||
          gViewerWindow->getCurrentMouseDX() != 0 ||
          gViewerWindow->getCurrentMouseDY() != 0));
    const bool pickCameraActive =
        !std::isfinite(pickCamMoveSq) || pickCamMoveSq > 0.01f ||
        !std::isfinite(pickCamFwdDot) || pickCamFwdDot < 0.999f;
    const U32 pickRebuildCadence = (hasActiveSelection || inBuildOrMousePick) ? 4u : pickCameraActive ? 16u : 32u;
    rebuildPickablesThisFrame =
        gHeadlessClient ||
        regionChangedOrUnloaded ||
        nativeCutoverState().pickableObjects.empty() ||
        sLastPickFrame == 0u ||
        frameNum < sLastPickFrame ||
        sLastPickRegionHandle != curPickRegionHandle ||
        ((sLastPickVolEpoch != curPickVolEpoch) && (frameNum - sLastPickFrame) >= 4u) ||
        std::fabs(camZoomFactorSq - sLastPickZoomSq) > 1.0e-4f ||
        !std::isfinite(pickCamMoveSq) ||
        pickCamMoveSq > 4.0f ||
        (frameNum - sLastPickFrame) >= pickRebuildCadence;
    recorded.clear();
    if (rebuildPickablesThisFrame)
    {
        recorded.reserve(8192u);
        sRecordedPickableObjs.clear();
    }
    pickMaxDistSq = 9216.0f * camZoomFactorSq;
    // O(1) per-drawable stamp over visible octree spatial groups harvested in Step 2a:
    // clean batched LL_PCODE_VOLUMEs are marked rendered immediately without scanning gObjectList,
    // while any dirty/rebuilding/animated visible volumes are queued into sStep2aDirtyVisibleVolumes for Step 2b.
    visiblePipelineDrawableCount = 0u;
    {
        static thread_local FiredodoFlatStampSet<const LLDrawable*, 32768u> sVisitedVisibleDrawables;
        static thread_local FiredodoFlatStampSet<const LLSpatialGroup*, 8192u> sStampedAlphaGroups;
        sVisitedVisibleDrawables.clear();
        sStampedAlphaGroups.clear();
        const LLVertexBuffer* lastStampChkVb = nullptr;
        std::uint64_t lastStampChkSer = 0u;
        std::uint32_t lastStampChkEp = 0u;
        auto stampVisibleDrawableVolume = [&](LLDrawable* d) {
            if (!d || d->isDead())
            {
                return;
            }
            ++visiblePipelineDrawableCount;
            if (renderedDrawables.contains(d) || sVisitedVisibleDrawables.contains(d))
            {
                return;
            }
            sVisitedVisibleDrawables.insert(d);
            LLViewerObject* vobj = d->getVObj();
            if (!vobj || vobj->isDead() || vobj->isHUDAttachment()) return;
            const bool isWorldAttachment = vobj->isAttachment();
            if (isWorldAttachment)
            {
                return;
            }
            if (vobj->getPCode() != LL_PCODE_VOLUME) return;
            if ((vobj->mReflectionProbe.notNull() || vobj->isReflectionProbe()) &&
                !isSinglePrimAuthoredMirrorSurface(vobj))
            {
                return;
            }
            const U32 objLocalId = static_cast<U32>(vobj->getLocalID());
            const std::uint64_t objKey64 = makeObjKey64(vobj);
            if (objKey64 != 0u && isObjKey64Rendered(objKey64)) return;
            LLVOVolume* vov = fastAsVolume(vobj);
            LLSpatialGroup* dSgEarly = d->getSpatialGroup();
            const bool dSgDirtyOrUnbuilt =
                dSgEarly == nullptr ||
                dSgEarly->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) ||
                dSgEarly->mDrawMap.empty();
            const bool dNewAndUnbatched =
                dSgDirtyOrUnbuilt &&
                (d->isNew() || d->isState(LLDrawable::REBUILD_ALL));
            if ((dNewAndUnbatched ||
                 d->isState(LLDrawable::ANIMATED_CHILD) ||
                 (vov && (vov->isRiggedMesh() || vov->isAnimatedObject() || vov->mTextureAnimp != nullptr))))
            {
                sStep2aDirtyVisibleVolumes.push_back(vobj);
                return;
            }
            const S32 numF = d->getNumFaces();
            if (numF <= 0)
            {
                sStep2aDirtyVisibleVolumes.push_back(vobj);
                return;
            }
            const std::size_t stampCacheIdx =
                static_cast<std::size_t>((objKey64 * 11400714819323198485ULL) >> 50u) & 16383u;
            CachedDrawableStampEntry& stampSlot = sDrawableStampCache[stampCacheIdx];
            const U32 curDrawableState = d->getState();
            auto verifyOrUnownStep2aStampedMultiLod = [&]() noexcept {
                if (!persistentGpuSceneWant || objKey64 == 0u ||
                    !firedodo_d3d12_gpu_scene::isVolumeOwnedWithResidentLods(objKey64))
                {
                    return;
                }
                bool allFacesHaveLod3 =
                    (numF > 0) &&
                    (!vov || !vov->isMesh() ||
                     (vov->isMeshAtTargetLod() && !vov->hasStaleMeshFaceGeometry()));
                for (S32 fi = 0; allFacesHaveLod3 && fi < numF; ++fi)
                {
                    LLFace* f = d->getFace(fi);
                    if (!f || !f->hasGeometry())
                    {
                        continue;
                    }
                    const U32 fPool = f->getPoolType();
                    if (fPool == LLDrawPool::POOL_WATER || fPool == LLDrawPool::POOL_WL_SKY)
                    {
                        continue;
                    }
                    if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER)
                    {
                        allFacesHaveLod3 = false;
                        break;
                    }
                    LLVertexBuffer* fVb = f->getVertexBuffer();
                    const U32 fVCount = f->getGeomCount();
                    if (!fVb || fVCount < 3u)
                    {
                        allFacesHaveLod3 = false;
                        break;
                    }
                    const U32 fVStart = f->getGeomStart();
                    const std::uint64_t exactKey = findExactRenderedVbSliceKey(
                        fVb, fVStart, fVStart + fVCount - 1u);
                    const auto itLod = (exactKey != 0u)
                        ? sSliceKeyToMultiLodMap.find(exactKey)
                        : sSliceKeyToMultiLodMap.end();
                    if (itLod == sSliceKeyToMultiLodMap.end() ||
                        itLod->second.arenaGen != sStaticArenaGeneration ||
                        (itLod->second.lodEntry.availLodMask & firedodo_d3d12_gpu_scene::kRequiredOwnedLodMask) == 0u)
                    {
                        allFacesHaveLod3 = false;
                        break;
                    }
                }
                if (!allFacesHaveLod3)
                {
                    firedodo_d3d12_gpu_scene::unownPersistentVolumeLod(objKey64);
                    firedodo_d3d12_gpu_scene::markPersistentVolumeLodDirty(objKey64);
                }
            };
            bool stampSlotMatched = false;
            bool hasTexAnimFace = false;
            const U64 curDrawableFaceBindingStamp = d->getOwnerFaceBindingStamp();
            auto storeStampSlotSingleVbSpan = [&](
                const LLVertexBuffer* spanVb,
                U32 spanMinStart,
                U32 spanMaxEnd,
                bool spanMultiVb) noexcept
            {
                if (!spanMultiVb && spanVb != nullptr && curDrawableFaceBindingStamp != 0u &&
                    spanMinStart <= spanMaxEnd)
                {
                    if (spanVb != lastStampChkVb)
                    {
                        lastStampChkVb = spanVb;
                        queryVboSerialAndEpochCached(lastStampChkVb, lastStampChkSer, lastStampChkEp);
                    }
                    stampSlot.faceBindingStamp = curDrawableFaceBindingStamp;
                    stampSlot.singleVb = spanVb;
                    stampSlot.singleVbSerial = lastStampChkSer;
                    stampSlot.singleVbEpoch = lastStampChkEp;
                    stampSlot.singleVbMinStart = spanMinStart;
                    stampSlot.singleVbMaxEnd = spanMaxEnd;
                    stampSlot.singleVbValid = 1u;
                }
                else
                {
                    stampSlot.singleVbValid = 0u;
                    stampSlot.singleVb = nullptr;
                }
            };
            if (objKey64 != 0u &&
                !d->isActive() &&
                !dNewAndUnbatched &&
                stampSlot.generation == sDrawableStampCacheGen &&
                stampSlot.objKey64 == objKey64 &&
                stampSlot.drawable == d &&
                stampSlot.drawableState == curDrawableState &&
                stampSlot.numFaces == numF)
            {
                stampSlotMatched = true;
                bool fastHitAllRendered = true;
                bool fastHitAnyFace = false;
                // R145: O(1) single-VBO span fast path (matches ownerAvatarPrimVbSummaries):
                // isVbRangeRendered() is checked FIRST so singleVb is guaranteed live this frame
                // before querying its cached serial/epoch. Periodic 1-in-32 full verify stays active.
                bool fastSingleVbHit = false;
                if (!dSgDirtyOrUnbuilt &&
                    stampSlot.singleVbValid != 0u &&
                    stampSlot.singleVb != nullptr &&
                    curDrawableFaceBindingStamp != 0u &&
                    stampSlot.faceBindingStamp == curDrawableFaceBindingStamp &&
                    (((frameNum + objLocalId) & 31u) != 0u) &&
                    isVbRangeRendered(stampSlot.singleVb, stampSlot.singleVbMinStart, stampSlot.singleVbMaxEnd))
                {
                    if (stampSlot.singleVb != lastStampChkVb)
                    {
                        lastStampChkVb = stampSlot.singleVb;
                        queryVboSerialAndEpochCached(lastStampChkVb, lastStampChkSer, lastStampChkEp);
                    }
                    fastSingleVbHit =
                        (lastStampChkSer == stampSlot.singleVbSerial &&
                         lastStampChkEp == stampSlot.singleVbEpoch);
                }
                if (fastSingleVbHit)
                {
                    fastHitAnyFace = true;
                    fastHitAllRendered = true;
                }
                else
                {
                    const LLVertexBuffer* hitSingleVb = nullptr;
                    U32 hitMinStart = UINT32_MAX;
                    U32 hitMaxEnd = 0u;
                    bool hitMultiVb = false;
                    for (S32 fi = 0; fi < numF; ++fi)
                    {
                        LLFace* f = d->getFace(fi);
                        if (!f || !f->hasGeometry()) continue;
                        const U32 fPool = f->getPoolType();
                        if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                            fPool == LLDrawPool::POOL_WATER ||
                            fPool == LLDrawPool::POOL_WL_SKY)
                        {
                            continue;
                        }
                        LLVertexBuffer* fVb = f->getVertexBuffer();
                        const U32 fVCount = f->getGeomCount();
                        if (!fVb || fVCount < 3u)
                        {
                            fastHitAllRendered = false;
                            break;
                        }
                        fastHitAnyFace = true;
                        const U32 fVStart = f->getGeomStart();
                        const U32 fVEnd = fVStart + fVCount - 1u;
                        if (f->isState(LLFace::TEXTURE_ANIM))
                        {
                            hasTexAnimFace = true;
                            fastHitAllRendered = false;
                            break;
                        }
                        if (!isVbRangeRendered(fVb, fVStart, fVEnd))
                        {
                            fastHitAllRendered = false;
                            break;
                        }
                        if (!hitMultiVb)
                        {
                            if (hitSingleVb == nullptr)
                            {
                                hitSingleVb = fVb;
                            }
                            else if (hitSingleVb != fVb)
                            {
                                hitMultiVb = true;
                            }
                            if (!hitMultiVb)
                            {
                                if (fVStart < hitMinStart) hitMinStart = fVStart;
                                if (fVEnd > hitMaxEnd) hitMaxEnd = fVEnd;
                            }
                        }
                    }
                    if (fastHitAnyFace && fastHitAllRendered)
                    {
                        storeStampSlotSingleVbSpan(hitSingleVb, hitMinStart, hitMaxEnd, hitMultiVb);
                    }
                }
                if (fastHitAnyFace && fastHitAllRendered)
                {
                    if (stampSlot.verifiedMultiLodArenaGen != sStaticArenaGeneration ||
                        (((frameNum + objLocalId) & 15u) == 0u))
                    {
                        verifyOrUnownStep2aStampedMultiLod();
                        stampSlot.verifiedMultiLodArenaGen = sStaticArenaGeneration;
                    }
                    markObjKey64Rendered(objKey64);
                    renderedDrawables.insert(d);
                    tryPushPickableObjectRecord(vobj);
                    return;
                }
            }
            bool anyRenderableFace = false;
            bool allFacesRendered = true;
            std::uint64_t quickFaceStamp = 14695981039346656037ULL;
            const LLVertexBuffer* slowSingleVb = nullptr;
            U32 slowMinStart = UINT32_MAX;
            U32 slowMaxEnd = 0u;
            bool slowMultiVb = false;
            if (!stampSlotMatched)
            {
                for (S32 fi = 0; fi < numF; ++fi)
                {
                    LLFace* f = d->getFace(fi);
                    if (!f || !f->hasGeometry()) continue;
                    const U32 fPool = f->getPoolType();
                    if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                        fPool == LLDrawPool::POOL_WATER ||
                        fPool == LLDrawPool::POOL_WL_SKY)
                    {
                        continue;
                    }
                    LLVertexBuffer* fVb = f->getVertexBuffer();
                    const U32 fVCount = f->getGeomCount();
                    if (!fVb || fVCount < 3u)
                    {
                        allFacesRendered = false;
                        break;
                    }
                    anyRenderableFace = true;
                    const U32 fVStart = f->getGeomStart();
                    const U32 fVEnd = fVStart + fVCount - 1u;
                    if (f->isState(LLFace::TEXTURE_ANIM))
                    {
                        hasTexAnimFace = true;
                        allFacesRendered = false;
                        break;
                    }
                    if (!isVbRangeRendered(fVb, fVStart, fVEnd))
                    {
                        allFacesRendered = false;
                        break;
                    }
                    if (!slowMultiVb)
                    {
                        if (slowSingleVb == nullptr)
                        {
                            slowSingleVb = fVb;
                        }
                        else if (slowSingleVb != fVb)
                        {
                            slowMultiVb = true;
                        }
                        if (!slowMultiVb)
                        {
                            if (fVStart < slowMinStart) slowMinStart = fVStart;
                            if (fVEnd > slowMaxEnd) slowMaxEnd = fVEnd;
                        }
                    }
                    quickFaceStamp = (quickFaceStamp ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(fVb))) * 1099511628211ULL;
                    quickFaceStamp = (quickFaceStamp ^ ((static_cast<std::uint64_t>(fVStart) << 32u) | static_cast<std::uint64_t>(fVCount))) * 1099511628211ULL;
                }
            }
            else
            {
                allFacesRendered = false;
            }
            if (anyRenderableFace && allFacesRendered)
            {
                if (objKey64 != 0u)
                {
                    verifyOrUnownStep2aStampedMultiLod();
                    markObjKey64Rendered(objKey64);
                }
                renderedDrawables.insert(d);
                const LLVector3 dp = vobj->getPositionAgent() - orig;
                const float dpSq = dp.magVecSquared();
                if (objLocalId != 0u)
                {
                    tryPushPickableObjectRecord(vobj);
                }
                if (objKey64 != 0u && dpSq <= (6400.0f * camZoomFactorSq))
                {
                    if (stampSlot.generation == sDrawableStampCacheGen &&
                        stampSlot.objKey64 == objKey64 &&
                        stampSlot.drawable == d &&
                        stampSlot.quickFaceStamp == quickFaceStamp)
                    {
                        stampSlot.drawableState = curDrawableState;
                        stampSlot.numFaces = numF;
                        storeStampSlotSingleVbSpan(slowSingleVb, slowMinStart, slowMaxEnd, slowMultiVb);
                        return;
                    }
                    auto itObjSlices = lastObjectSliceKeys.find(objKey64);
                    // Compute the canonical 8-field Step-2bOct stamp hash so Step-2bOct never
                    // spuriously mismatches records written by Step-2a stamping.
                    std::uint64_t canonicalVboStamp = 14695981039346656037ULL;
                    auto mixCanStamp = [&](std::uint64_t v) noexcept {
                        canonicalVboStamp ^= v;
                        canonicalVboStamp *= 1099511628211ULL;
                    };
                    for (S32 fi = 0; fi < numF; ++fi)
                    {
                        LLFace* f = d->getFace(fi);
                        if (!f || !f->hasGeometry()) continue;
                        const U32 fPool = f->getPoolType();
                        if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                            fPool == LLDrawPool::POOL_WATER ||
                            fPool == LLDrawPool::POOL_WL_SKY)
                        {
                            continue;
                        }
                        LLVertexBuffer* fVb = f->getVertexBuffer();
                        uint64_t vbSerial = 0u;
                        uint32_t vbEpoch = 0u;
                        if (fVb)
                        {
                            queryVboSerialAndEpochCached(fVb, vbSerial, vbEpoch);
                        }
                        mixCanStamp(static_cast<std::uint64_t>(static_cast<U32>(fi)));
                        mixCanStamp(vbSerial);
                        mixCanStamp(static_cast<std::uint64_t>(vbEpoch));
                        mixCanStamp((static_cast<std::uint64_t>(f->getGeomStart()) << 32u) | static_cast<std::uint64_t>(f->getGeomCount()));
                        mixCanStamp((static_cast<std::uint64_t>(static_cast<U32>(std::max<S32>(0, f->getIndicesStart()))) << 32u) |
                                    static_cast<std::uint64_t>(f->getIndicesCount()));
                        const LLTextureEntry* fTe = f->getTextureEntry();
                        const LLGLTFMaterial* fGltf = fTe
                            ? (fTe->getGLTFRenderMaterial() ? fTe->getGLTFRenderMaterial() : fTe->getGLTFMaterial())
                            : nullptr;
                        mixCanStamp(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(f->getTexture())));
                        mixCanStamp(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(fGltf)));
                        mixCanStamp(lookupMemoizedGltfMatHash(fGltf));
                    }
                    if (itObjSlices == lastObjectSliceKeys.end() ||
                        itObjSlices->second.vboStampHash != canonicalVboStamp ||
                        itObjSlices->second.objectId != vobj->getID())
                    {
                        std::vector<std::uint64_t> sliceKeys;
                        sliceKeys.reserve(static_cast<std::size_t>(numF));
                        for (S32 fi = 0; fi < numF; ++fi)
                        {
                            LLFace* f = d->getFace(fi);
                            if (f && f->getVertexBuffer() && f->getGeomCount() >= 3u)
                            {
                                const std::uint64_t k = findExactRenderedVbSliceKey(
                                    f->getVertexBuffer(),
                                    f->getGeomStart(),
                                    f->getGeomStart() + f->getGeomCount() - 1u);
                                if (k != 0u)
                                {
                                    sliceKeys.push_back(k);
                                }
                            }
                        }
                        if (!sliceKeys.empty() &&
                            (!vov || (vov->isMeshAtTargetLod() && !vov->hasStaleMeshFaceGeometry())))
                        {
                            lastObjectSliceKeys[objKey64] = CachedObjectSliceRecord{
                                vobj->getID(),
                                std::move(sliceKeys),
                                canonicalVboStamp};
                            stampSlot.drawable = d;
                            stampSlot.objKey64 = objKey64;
                            stampSlot.generation = sDrawableStampCacheGen;
                            stampSlot.quickFaceStamp = quickFaceStamp;
                            stampSlot.drawableState = curDrawableState;
                            stampSlot.numFaces = numF;
                            stampSlot.verifiedMultiLodArenaGen = sStaticArenaGeneration;
                            storeStampSlotSingleVbSpan(slowSingleVb, slowMinStart, slowMaxEnd, slowMultiVb);
                        }
                    }
                    else
                    {
                        stampSlot.drawable = d;
                        stampSlot.objKey64 = objKey64;
                        stampSlot.generation = sDrawableStampCacheGen;
                        stampSlot.quickFaceStamp = quickFaceStamp;
                        stampSlot.drawableState = curDrawableState;
                        stampSlot.numFaces = numF;
                        stampSlot.verifiedMultiLodArenaGen = sStaticArenaGeneration;
                        storeStampSlotSingleVbSpan(slowSingleVb, slowMinStart, slowMaxEnd, slowMultiVb);
                    }
                }
            }
            else if (!isWorldAttachment)
            {
                LLSpatialGroup* dSg = d->getSpatialGroup();
                const bool sgActuallyDirtyOrUnbuilt =
                    hasTexAnimFace ||
                    d->isActive() ||
                    dSg == nullptr ||
                    dSg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY | LLSpatialGroup::NEW_DRAWINFO) ||
                    dSg->mDrawMap.empty();
                if (sgActuallyDirtyOrUnbuilt)
                {
                    sStep2aDirtyVisibleVolumes.push_back(vobj);
                }
                else
                {
                    if (objKey64 != 0u)
                    {
                        markObjKey64Rendered(objKey64);
                    }
                    renderedDrawables.insert(d);
                }
            }
        };

        if (!sActiveRetainedGroups.empty())
        {
            visiblePipelineDrawableCount += frameRetainedStampedDrawables;
            if (rebuildPickablesThisFrame && recorded.size() < kMaxPickableRecordsPerFrame)
            {
                std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
                for (const ActiveRetainedGroupRef& ag : sActiveRetainedGroups)
                {
                    if (!ag.entryPtr) continue;
                    for (const RetainedSpatialGroupDrawableStamp& ds : ag.entryPtr->drawableStamps)
                    {
                        if (ds.pickTemplate.drawId != 0u &&
                            !sRecordedPickableObjs.contains(ds.vobj))
                        {
                            const float dx = ds.posAgent[0] - orig.mV[0];
                            const float dy = ds.posAgent[1] - orig.mV[1];
                            const float dz = ds.posAgent[2] - orig.mV[2];
                            if ((dx * dx + dy * dy + dz * dz) <= pickMaxDistSq)
                            {
                                sRecordedPickableObjs.insert(ds.vobj);
                                D3D12PickableObjectRecord rec = ds.pickTemplate;
                                rec.centerCamRel = {dx, dy, dz};
                                rec.canSelect = ds.pickTemplate.canSelect && (ds.vobj->getRegion() == agentRegionNow);
                                recorded.push_back(rec);
                                if (recorded.size() >= kMaxPickableRecordsPerFrame)
                                {
                                    break;
                                }
                            }
                        }
                    }
                    if (recorded.size() >= kMaxPickableRecordsPerFrame)
                    {
                        break;
                    }
                }
            }
        }

        if (hasFinalWorldGroups)
        {
            noteFinalGroupStage(FiredodoFinalWorldGroupsStage::Stamp);
            auto stampGroupsRange = [&](std::span<LLSpatialGroup* const> groups, bool visible) {
                for (LLSpatialGroup* g : groups)
                {
                    noteFinalGroupVisit(FiredodoFinalWorldGroupsStage::Stamp, visible, g);
                    if (!g || g->isDead() || sRetainedStampedGroupsThisFrame.contains(g) ||
                        sStampedAlphaGroups.contains(g))
                    {
                        continue;
                    }
                    sStampedAlphaGroups.insert(g);
                    if (LLSpatialPartition* gPart = g->getSpatialPartition())
                    {
                        if (LLSpatialBridge* gBr = gPart->asBridge())
                        {
                            LLViewerObject* brObj = (gBr->mDrawable != nullptr) ? gBr->mDrawable->getVObj() : nullptr;
                            if (brObj && !brObj->isDead() && brObj->isAttachment())
                            {
                                visiblePipelineDrawableCount += g->getElementCount();
                                continue;
                            }
                        }
                    }
                    for (LLSpatialGroup::element_iter ej = g->getDataBegin(), ejEnd = g->getDataEnd(); ej != ejEnd; ++ej)
                    {
                        if ((*ej)->hasDrawable())
                        {
                            stampVisibleDrawableVolume(static_cast<LLDrawable*>((*ej)->getDrawable()));
                        }
                    }
                }
            };
            stampGroupsRange(finalGroups.drawable, false);
            stampGroupsRange(finalGroups.visible, true);
        }
        else
        {
            using StampDrawableFnType = decltype(stampVisibleDrawableVolume);
            static thread_local StampDrawableFnType* sTlsStampDrawableFn = nullptr;
            ScopedResetSlotPtr<StampDrawableFnType> scopedStampFn{sTlsStampDrawableFn};
            sTlsStampDrawableFn = &stampVisibleDrawableVolume;
            gPipeline.forAllVisibleDrawables([](LLDrawable* d) {
                if (sTlsStampDrawableFn)
                {
                    (*sTlsStampDrawableFn)(d);
                }
            });
        }
        for (LLSpatialGroup* group : sFrameAlphaGroups)
        {
            if (group->isEmpty() || sStampedAlphaGroups.contains(group) || sRetainedStampedGroupsThisFrame.contains(group))
            {
                continue;
            }
            sStampedAlphaGroups.insert(group);
            // Round 49: skip avatar attachment bridge groups just like stampGroupsRange above,
            // avoiding thousands of wasted stampVisibleDrawableVolume() calls in club crowds.
            if (LLSpatialPartition* gPart = group->getSpatialPartition())
            {
                if (LLSpatialBridge* gBr = gPart->asBridge())
                {
                    LLViewerObject* brObj = (gBr->mDrawable != nullptr) ? gBr->mDrawable->getVObj() : nullptr;
                    if (brObj && !brObj->isDead() && brObj->isAttachment())
                    {
                        visiblePipelineDrawableCount += group->getElementCount();
                        continue;
                    }
                }
            }
            for (auto entryIt = group->getDataBegin(), entryEnd = group->getDataEnd();
                 entryIt != entryEnd;
                 ++entryIt)
            {
                const LLViewerOctreeEntry* octEntry = entryIt->get();
                if (octEntry)
                {
                    stampVisibleDrawableVolume(static_cast<LLDrawable*>(octEntry->getDrawable()));
                }
            }
        }

        if (!sCandidateGroupsToRetain.empty() && !showDebugAlpha && tracedPbrFace == nullptr && !traceWorldTextureDemand)
        {
            const auto& stRetCapture = nativeCutoverState();
            const U64 curRetCaptureTexEpoch =
                stRetCapture.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
            const U64 curRetCaptureEvictionEpoch = stRetCapture.worldGpuBudgetEvictionsTotal;
            auto isCapturedSlotFull = [&](U32 cachedSlot, U64 expectedKey, U32 targetExt, bool isNorm) noexcept -> bool {
                if (expectedKey == 0u) return true;
                const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(cachedSlot);
                if (wi >= kDirectNativeWorldTexSlotCount) return false;
                if (stRetCapture.directPresentWorldTexKeyAtomic[wi].load(std::memory_order_acquire) != expectedKey) return false;
                if (!isNorm && stRetCapture.directPresentWorldTexFormat[wi] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM)) return false;
                const U32 srcExt = stRetCapture.directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_acquire);
                return srcExt > 0u && srcExt >= targetExt;
            };
            std::lock_guard<std::mutex> rgLock(sRetainedSpatialGroupMutex);
            if (((frameNum & 63u) == 0u) && sRetainedSpatialGroupCache.size() > 1024u)
            {
                for (auto itPr = sRetainedSpatialGroupCache.begin(); itPr != sRetainedSpatialGroupCache.end();)
                {
                    if (frameNum > itPr->second.lastUsedFrame + 1800u)
                    {
                        sRetainedGroupTexMatCache.erase(itPr->first);
                        sRetainedGroupRejectCooldown.erase(itPr->first);
                        itPr = sRetainedSpatialGroupCache.erase(itPr);
                    }
                    else
                    {
                        ++itPr;
                    }
                }
            }
            if (((frameNum & 63u) == 0u) && sRetainedGroupRejectCooldown.size() > 1024u)
            {
                for (auto itRj = sRetainedGroupRejectCooldown.begin(); itRj != sRetainedGroupRejectCooldown.end();)
                {
                    if (frameNum >= itRj->second.retryAfterFrame)
                    {
                        itRj = sRetainedGroupRejectCooldown.erase(itRj);
                    }
                    else
                    {
                        ++itRj;
                    }
                }
            }
            static thread_local FiredodoFlatStampSet<std::uint64_t, 512u> sRetCaptureVboSerialSet;
            static thread_local FiredodoFlatStampMap<std::uint64_t, U32, 1024u> sRetCaptureUniqueTexIdx;
            U32 capturedGroupsThisFrame = 0u;
            auto recordRetainedGroupReject = [&](const LLSpatialGroup* rejSg, bool isStructural) {
                const U32 dmBuckets = static_cast<U32>(rejSg->mDrawMap.size());
                const U32 octElems = rejSg->getElementCount();
                auto itPrev = sRetainedGroupRejectCooldown.find(rejSg);
                U32 nextStreak = 1u;
                if (itPrev != sRetainedGroupRejectCooldown.end() &&
                    itPrev->second.arenaGen == sStaticArenaGeneration &&
                    itPrev->second.drawMapBuckets == dmBuckets &&
                    itPrev->second.octreeElements == octElems)
                {
                    nextStreak = std::min<U32>(itPrev->second.rejectStreak + 1u, 4u);
                }
                const U32 baseDelay = isStructural ? 64u : 16u;
                const U32 delayFrames = std::min<U32>(baseDelay << (nextStreak - 1u), 128u);
                sRetainedGroupRejectCooldown[rejSg] = RetainedGroupRejectCooldown{
                    sStaticArenaGeneration,
                    dmBuckets,
                    octElems,
                    frameNum + delayFrames,
                    nextStreak};
            };
            for (LLSpatialGroup* sg : sCandidateGroupsToRetain)
            {
                if (!gHeadlessClient && capturedGroupsThisFrame >= effectiveMaxLiveRetainedGroupCaptures)
                {
                    break;
                }
                if (!sg || sg->isDead() || sg->isHUDGroup() ||
                    sg->hasState(LLSpatialGroup::GEOM_DIRTY | LLSpatialGroup::MESH_DIRTY |
                                 LLSpatialGroup::NEW_DRAWINFO) ||
                    sg->mDrawMap.empty())
                {
                    continue;
                }
                LLSpatialPartition* part = sg->getSpatialPartition();
                if (!part || part->mPartitionType != LLViewerRegion::PARTITION_VOLUME || part->asBridge() != nullptr)
                {
                    recordRetainedGroupReject(sg, true);
                    continue;
                }
                sRetCaptureVboSerialSet.clear();
                RetainedSpatialGroupCacheEntry newEntry{};
                newEntry.arenaGeneration = sStaticArenaGeneration;
                newEntry.cachedTexCommitEpoch = curRetCaptureTexEpoch;
                newEntry.lastUsedFrame = frameNum;
                newEntry.regionPtr = part->mRegionp;
                newEntry.worldRadius = std::max(0.25f, sg->mRadius);
                const bool groupAllowAlphaOrder = alphaGroupOrderTrial && part->mRenderByGroup;
                bool canRetain = true;
                bool structuralReject = false;
                bool hasModelMatInit = false;
                for (const auto& dmPair : sg->mDrawMap)
                {
                    const U32 pType = dmPair.first;
                    if (!isSupportedRetainedVolumePass(pType))
                    {
                        canRetain = false;
                        structuralReject = true;
                        break;
                    }
                    if (isAuxiliaryIgnoredRetainedPass(pType))
                    {
                        if (isInvisibleRetainedPass(pType))
                        {
                            for (const auto& invisDiPtr : dmPair.second)
                            {
                                const LLDrawInfo* idi = invisDiPtr.get();
                                if (!idi || !idi->mVertexBuffer.notNull() || idi->mEnd < idi->mStart)
                                {
                                    continue;
                                }
                                const LLVertexBuffer* ivb = idi->mVertexBuffer.get();
                                std::uint64_t ivSerial = 0u;
                                std::uint32_t ivEpoch = 0u;
                                queryVboSerialAndEpochCached(ivb, ivSerial, ivEpoch);
                                newEntry.invisibleVbMarks.push_back(
                                    RetainedInvisibleVbMark{ivb, idi->mStart, idi->mEnd, ivSerial, ivEpoch});
                                if (ivSerial != 0u)
                                {
                                    const bool seenIv = (newEntry.vboSerials.size() < 256u)
                                        ? sRetCaptureVboSerialSet.contains(ivSerial)
                                        : (std::find(newEntry.vboSerials.begin(), newEntry.vboSerials.end(), ivSerial) != newEntry.vboSerials.end());
                                    if (!seenIv)
                                    {
                                        if (newEntry.vboSerials.size() < 256u)
                                        {
                                            sRetCaptureVboSerialSet.insert(ivSerial);
                                        }
                                        newEntry.vboSerials.push_back(ivSerial);
                                    }
                                }
                            }
                        }
                        continue;
                    }
                    if (!gPipeline.hasRenderType(pType))
                    {
                        canRetain = false;
                        structuralReject = true;
                        break;
                    }
                    const U32 pDrawMode = classifyPassDrawMode(pType);
                    const U32 pPoolType = (pType == LLRenderPass::PASS_ALPHA)
                        ? static_cast<U32>(LLDrawPool::POOL_ALPHA)
                        : ((pType == LLRenderPass::PASS_GRASS) ? static_cast<U32>(LLDrawPool::POOL_GRASS) : 0u);
                    for (const auto& diPtr : dmPair.second)
                    {
                        LLDrawInfo* di = diPtr.get();
                        if (!di || di->mCount < 3u || !di->mVertexBuffer.notNull() ||
                            di->mEnd < di->mStart ||
                            di->mSkinInfo.notNull() || di->mAvatar.notNull())
                        {
                            canRetain = false;
                            structuralReject = true;
                            break;
                        }
                        if (!hasModelMatInit)
                        {
                            newEntry.expectedModelMat = di->mModelMatrix;
                            hasModelMatInit = true;
                        }
                        else if (di->mModelMatrix != newEntry.expectedModelMat)
                        {
                            canRetain = false;
                            structuralReject = true;
                            break;
                        }
                        LLVertexBuffer* vb = di->mVertexBuffer.get();
                        if (doesVbRangeOverlapHidden(vb, di->mStart, di->mEnd) ||
                            sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(di, 0u, 0u) != 0u)
                        {
                            canRetain = false;
                            structuralReject = true;
                            break;
                        }
                        const FastDrawInfoSliceDesc* desc = findFastDrawInfoDescLockFree(di);
                        const U32 trimmedI = (static_cast<U32>(di->mCount) / 3u) * 3u;
                        auto itCap = sCapturedCandidateDraws.find(di);
                        uint64_t liveVbSerial = 0u;
                        uint32_t liveVbEpoch = 0u;
                        queryVboSerialAndEpochCached(vb, liveVbSerial, liveVbEpoch);
                        if (!staticArenaDescIsLive(desc) ||
                            desc->warmupPending ||
                            desc->arenaGeneration != sStaticArenaGeneration ||
                            desc->vb != vb ||
                            desc->vboSerial != liveVbSerial ||
                            desc->vboEpoch != liveVbEpoch ||
                            desc->vStart != di->mStart ||
                            desc->vEnd != di->mEnd ||
                            desc->iOffset != di->mOffset ||
                            desc->iCount != trimmedI ||
                            desc->passDrawMode != pDrawMode ||
                            desc->passPoolType != pPoolType ||
                            itCap == sCapturedCandidateDraws.end() ||
                            itCap->second.empty())
                        {
                            canRetain = false;
                            break;
                        }
                        bool allCapsStaticArena = true;
                        bool anyCapSwitchedMultiLod = false;
                        const CachedSliceMultiLodRecord* capMultiLodRec = nullptr;
                        if (!desc->hasMultiTexSubBatches && desc->sliceCacheKey != 0u)
                        {
                            const auto itLod = sSliceKeyToMultiLodMap.find(desc->sliceCacheKey);
                            if (itLod != sSliceKeyToMultiLodMap.end() &&
                                itLod->second.arenaGen == sStaticArenaGeneration &&
                                itLod->second.baseSliceBaseVertex == desc->arenaBaseVert &&
                                itLod->second.baseSliceFirstIndex == desc->arenaFirstIdx &&
                                itLod->second.baseSliceIndexCount == desc->emittedIndexCount)
                            {
                                capMultiLodRec = &itLod->second;
                            }
                        }
                        for (const CapturedCandidateDrawItem& capChk : itCap->second)
                        {
                            const auto& capDraw = mergedDraws[capChk.drawIndex];
                            const bool inBaseSlice =
                                capDraw.useStaticArena &&
                                capDraw.baseVertex == desc->arenaBaseVert &&
                                capDraw.dxrSliceRevision == desc->dxrRangeRevision &&
                                capDraw.firstIndex >= desc->arenaFirstIdx &&
                                (static_cast<std::uint64_t>(capDraw.firstIndex - desc->arenaFirstIdx) +
                                 static_cast<std::uint64_t>(capDraw.indexCount)) <=
                                    static_cast<std::uint64_t>(desc->emittedIndexCount);
                            if (!inBaseSlice ||
                                (capMultiLodRec != nullptr &&
                                 (capDraw.firstIndex != desc->arenaFirstIdx ||
                                  capDraw.indexCount != desc->emittedIndexCount)))
                            {
                                bool matchesOwnedLod = false;
                                if (capMultiLodRec != nullptr &&
                                    capDraw.useStaticArena &&
                                    capDraw.dxrSliceRevision == desc->dxrRangeRevision)
                                {
                                    for (U32 li = 0u; li < 4u; ++li)
                                    {
                                        if ((capMultiLodRec->lodEntry.availLodMask & (1u << li)) != 0u &&
                                            capMultiLodRec->lodEntry.lodIndexCount[li] >= 3u &&
                                            capDraw.firstIndex == capMultiLodRec->lodEntry.lodFirstIndex[li] &&
                                            capDraw.indexCount == capMultiLodRec->lodEntry.lodIndexCount[li] &&
                                            capDraw.baseVertex == capMultiLodRec->lodEntry.lodBaseVertex[li])
                                        {
                                            matchesOwnedLod = true;
                                            anyCapSwitchedMultiLod = true;
                                            break;
                                        }
                                    }
                                }
                                if (!matchesOwnedLod)
                                {
                                    allCapsStaticArena = false;
                                    break;
                                }
                            }
                        }
                        if (!allCapsStaticArena)
                        {
                            canRetain = false;
                            break;
                        }
                        const bool exemptSubPixel =
                            di->mFullbright ||
                            di->mHasGlow ||
                            di->mDiffuseAlphaMode == LLMaterial::DIFFUSE_ALPHA_MODE_EMISSIVE ||
                            di->mBlendFuncDst == LLRender::BF_ONE ||
                            di->mBlendFuncSrc == LLRender::BF_ONE ||
                            di->mBlendFuncSrc == LLRender::BF_DEST_COLOR ||
                            di->mBlendFuncDst == LLRender::BF_SOURCE_COLOR ||
                            (di->mGLTFMaterial.notNull() &&
                             (di->mGLTFMaterial->mEmissiveColor.mV[0] > 0.01f ||
                              di->mGLTFMaterial->mEmissiveColor.mV[1] > 0.01f ||
                              di->mGLTFMaterial->mEmissiveColor.mV[2] > 0.01f ||
                              di->mGLTFMaterial->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull()));
                        RetainedSpatialGroupDrawEntry rd{};
                        rd.info = di;
                        rd.vb = vb;
                        rd.vboSerial = desc->vboSerial;
                        rd.vboEpoch = desc->vboEpoch;
                        rd.passType = pType;
                        rd.passDrawMode = pDrawMode;
                        rd.passPoolType = pPoolType;
                        rd.vStart = di->mStart;
                        rd.vEnd = di->mEnd;
                        rd.vCount = (di->mEnd - di->mStart) + 1u;
                        rd.iOffset = di->mOffset;
                        rd.trimmedICount = trimmedI;
                        rd.hasMatStateHash = (di->mGLTFMaterial.notNull() || di->mMaterial.notNull());
                        rd.gltfStateHash = rd.hasMatStateHash ? desc->gltfStateHash : 0u;
                        rd.expectedPrimTex = di->mGLTFMaterial.notNull()
                            ? di->mGLTFMaterial->mBaseColorTexture.get()
                            : (di->mTexture.get()
                                   ? di->mTexture.get()
                                   : (!di->mTextureList.empty() ? di->mTextureList[0].get() : nullptr));
                        rd.expectedNormTex = di->mGLTFMaterial.notNull()
                            ? di->mGLTFMaterial->mNormalTexture.get()
                            : di->mNormalMap.get();
                        rd.expectedOrmTex = di->mGLTFMaterial.notNull()
                            ? di->mGLTFMaterial->mMetallicRoughnessTexture.get()
                            : di->mSpecularMap.get();
                        rd.expectedEmTex = di->mGLTFMaterial.notNull()
                            ? di->mGLTFMaterial->mEmissiveTexture.get()
                            : nullptr;
                        rd.expectedGltfMat = di->mGLTFMaterial.get();
                        rd.expectedLegacyMat = di->mMaterial.get();
                        rd.expectedBump = di->mBump;
                        rd.expectedShiny = di->mShiny;
                        rd.expectedBlendFuncSrc = static_cast<std::uint8_t>(di->mBlendFuncSrc);
                        rd.expectedBlendFuncDst = static_cast<std::uint8_t>(di->mBlendFuncDst);
                        rd.expectedAlphaMaskCutoff = di->mAlphaMaskCutoff;
                        rd.expectedFullbright = di->mFullbright;
                        rd.expectedHasGlow = di->mHasGlow;
                        bool drawGlowOverlap = false;
                        if (!glowVbIntervalNodes.empty() && vb != nullptr)
                        {
                            const S32* gHeadPtr = glowVbIntervalHeads.findPtr(vb);
                            for (S32 gIdx = gHeadPtr ? *gHeadPtr : -1;
                                 gIdx >= 0;
                                 gIdx = glowVbIntervalNodes[static_cast<std::size_t>(gIdx)].nextIdx)
                            {
                                const auto& giv = glowVbIntervalNodes[static_cast<std::size_t>(gIdx)];
                                if (di->mStart <= giv.vEnd && di->mEnd >= giv.vStart)
                                {
                                    drawGlowOverlap = true;
                                    break;
                                }
                            }
                        }
                        rd.expectedGlowOverlap = drawGlowOverlap;
                        if (drawGlowOverlap)
                        {
                            newEntry.hasAnyExpectedGlowOverlap = true;
                        }
                        if (rd.hasMatStateHash)
                        {
                            newEntry.hasAnyGltfOrLegacyMat = true;
                        }
                        rd.isPbrPass = (pType == LLRenderPass::PASS_GLTF_PBR || pType == LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK);
                        rd.exemptSubPixelCull = exemptSubPixel;
                        newEntry.draws.push_back(rd);
                        if (desc->vboSerial != 0u)
                        {
                            const bool seenDv = (newEntry.vboSerials.size() < 256u)
                                ? sRetCaptureVboSerialSet.contains(desc->vboSerial)
                                : (std::find(newEntry.vboSerials.begin(), newEntry.vboSerials.end(), desc->vboSerial) != newEntry.vboSerials.end());
                            if (!seenDv)
                            {
                                if (newEntry.vboSerials.size() < 256u)
                                {
                                    sRetCaptureVboSerialSet.insert(desc->vboSerial);
                                }
                                newEntry.vboSerials.push_back(desc->vboSerial);
                            }
                        }
                        ++newEntry.expectedNonAlphaDrawCount;

                        const auto& capVec = itCap->second;
                        const bool matchMultiSubs =
                            desc->hasMultiTexSubBatches && (desc->subBatchCount > 0u);
                        const F32* retMm = di->mModelMatrix ? &di->mModelMatrix->mMatrix[0][0] : nullptr;
                        std::array<float, 3> exactRetWorldTrans{};
                        if (retMm && !desc->usesModelOrigin)
                        {
                            exactRetWorldTrans = {
                                retMm[0] * desc->refOrigin[0] + retMm[4] * desc->refOrigin[1] + retMm[8] * desc->refOrigin[2] + retMm[12],
                                retMm[1] * desc->refOrigin[0] + retMm[5] * desc->refOrigin[1] + retMm[9] * desc->refOrigin[2] + retMm[13],
                                retMm[2] * desc->refOrigin[0] + retMm[6] * desc->refOrigin[1] + retMm[10] * desc->refOrigin[2] + retMm[14]};
                        }
                        else if (retMm)
                        {
                            exactRetWorldTrans = {retMm[12], retMm[13], retMm[14]};
                        }
                        else
                        {
                            exactRetWorldTrans = desc->refOrigin;
                        }
                        for (std::size_t ci = 0u; ci < capVec.size(); ++ci)
                        {
                            const CapturedCandidateDrawItem& cap = capVec[ci];
                            RetainedSpatialGroupTemplateDraw td{};
                            const auto& sourceDraw = mergedDraws[cap.drawIndex];
                            td.drawTemplate = sourceDraw;
                            if (anyCapSwitchedMultiLod && !matchMultiSubs)
                            {
                                // pushMergedDraw already switched mergedDraws[cap.drawIndex] to the
                                // active camera-distance LOD; restore the canonical base static-arena
                                // slice onto td.drawTemplate so retained replay computes the exact same
                                // stable persistentKey64, re-evaluates selectGpuLodIndexCamRel cleanly,
                                // passes retainedGroupTemplateDrawsAreLive, and survives arena compaction.
                                td.drawTemplate.baseVertex = desc->arenaBaseVert;
                                td.drawTemplate.firstIndex = desc->arenaFirstIdx;
                                td.drawTemplate.indexCount = desc->emittedIndexCount;
                                td.drawTemplate.dxrSliceVertexCount = desc->vCount;
                                td.drawTemplate.shadowFirstIndex = 0u;
                                td.drawTemplate.shadowIndexCount = 0u;
                                const auto itBaseSl = staticVboSliceCache.find(desc->sliceCacheKey);
                                if (itBaseSl != staticVboSliceCache.end() &&
                                    itBaseSl->second.arenaGeneration == sStaticArenaGeneration &&
                                    itBaseSl->second.arenaBaseVert == desc->arenaBaseVert &&
                                    itBaseSl->second.arenaFirstIdx == desc->arenaFirstIdx)
                                {
                                    td.drawTemplate.dxrSliceVertexCount = itBaseSl->second.vCount;
                                    td.drawTemplate.shadowFirstIndex = itBaseSl->second.arenaShadowFirstIdx;
                                    td.drawTemplate.shadowIndexCount = itBaseSl->second.arenaShadowIdxCount;
                                }
                            }
                            td.drawTemplate.pbrRoleUvIndex = 0u;
                            td.drawTemplate.opaqueMapOrder = 0u;
                            td.drawTemplate.isPlanarMirrorReceiver = false;
                            td.drawTemplate.materialFlags &= ~kMatFlagPlanarMirrorReceiver;
                            td.worldTranslation[0] = exactRetWorldTrans[0];
                            td.worldTranslation[1] = exactRetWorldTrans[1];
                            td.worldTranslation[2] = exactRetWorldTrans[2];
                            td.drawKey = (cap.drawKey != 0u)
                                ? cap.drawKey
                                : computeDrawCallKey(vb, di->mStart, di->mEnd, di->mOffset, trimmedI, false, nullptr, newEntry.expectedModelMat);
                            td.velKey = cap.velKey;
                            td.sliceCacheKey = desc->sliceCacheKey;
                            td.vb = vb;
                            td.info = di;
                            td.vStart = di->mStart;
                            td.vEnd = di->mEnd;
                            td.vCount = rd.vCount;
                            td.passType = pType;
                            td.screenGoalDim = desc->screenGoalDim;
                            td.normTargetExt = desc->normalTargetExt;
                            td.ormTargetExt = desc->ormTargetExt;
                            td.emTargetExt = desc->emissiveTargetExt;
                            td.normalTex = const_cast<LLViewerTexture*>(desc->normalTexPtr);
                            td.normalKey = desc->normalKey;
                            td.ormTex = const_cast<LLViewerTexture*>(desc->ormTexPtr);
                            td.ormKey = desc->ormKey;
                            td.emissiveTex = const_cast<LLViewerTexture*>(desc->emissiveTexPtr);
                            td.emissiveKey = desc->emissiveKey;
                            td.primaryMinVsize = desc->primaryMinVsize;
                            td.secondaryMinVsize = desc->secondaryMinVsize;
                            td.worldRadius = std::max(0.15f, desc->worldRadius);
                            td.isPbrMatDraw = desc->isPbrMatDraw;
                            td.canAutoPromoteMask = desc->canAutoPromoteMask;
                            td.canPromoteBlinnAlpha = desc->canPromoteBlinnAlpha;
                            td.canDemoteOpaqueBc1Alpha = desc->canDemoteOpaqueBc1Alpha;
                            td.blendIgnoresSrcAlpha =
                                (desc->blendMode == kFiredodoBlendAdditiveOneOne ||
                                 desc->blendMode == kFiredodoBlendModulateDestColor);
                            td.autoMaskCutoff = desc->autoMaskCutoff;
                            td.basePipelineKind = desc->basePipelineKind;
                            td.baseAlphaCutoff = desc->baseAlphaCutoff;
                            if (matchMultiSubs)
                            {
                                bool foundSub = false;
                                for (U32 si = 0u; si < desc->subBatchCount; ++si)
                                {
                                    const FastDrawSubBatchDesc& fsub = desc->subBatches[si];
                                    if (sourceDraw.firstIndex == desc->arenaFirstIdx + fsub.firstIndexInSlice &&
                                        sourceDraw.indexCount == fsub.indexCount)
                                    {
                                        td.primaryTex = const_cast<LLViewerTexture*>(fsub.texPtr);
                                        td.primaryKey = fsub.texKey;
                                        td.primTargetExt = fsub.texTargetExt;
                                        td.basePipelineKind = fsub.basePipelineKind;
                                        td.baseAlphaCutoff = fsub.baseAlphaCutoff;
                                        foundSub = true;
                                        break;
                                    }
                                }
                                if (!foundSub)
                                {
                                    td.primaryTex = const_cast<LLViewerTexture*>(desc->primaryTexPtr);
                                    td.primaryKey = desc->texKey;
                                    td.primTargetExt = desc->texTargetExt;
                                }
                            }
                            else
                            {
                                td.primaryTex = const_cast<LLViewerTexture*>(desc->primaryTexPtr);
                                td.primaryKey = desc->texKey;
                                td.primTargetExt = desc->texTargetExt;
                            }
                            td.exemptSubPixelCull = exemptSubPixel;
                            td.firstSubOfSlice = (ci == 0u);
                            td.isLastSubOfSlice = (ci + 1u == capVec.size());
                            td.isMaskOrFoliage =
                                (pType == LLRenderPass::PASS_GRASS ||
                                 pType == LLRenderPass::PASS_ALPHA_MASK ||
                                 pType == LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK ||
                                 pDrawMode == 1u ||
                                 td.drawTemplate.pipelineKind == 1u ||
                                 desc->canAutoPromoteMask);
                            td.isFastFoliageCard = (pType == LLRenderPass::PASS_GRASS);
                            td.rankAlphaDraw =
                                (pType == LLRenderPass::PASS_ALPHA) &&
                                (groupAllowAlphaOrder || di->mFullbright);
                            if (sourceDraw.pbrRoleUvIndex > 0u && sourceDraw.pbrRoleUvIndex <= mergedPbrRoleUvPairs.size())
                            {
                                td.hasPbrRoleUvPair = true;
                                td.pbrRoleUvPair = mergedPbrRoleUvPairs[sourceDraw.pbrRoleUvIndex - 1u];
                            }
                            td.hasGltfBaseUvXform = desc->hasGltfBaseUvXform;
                            std::memcpy(td.gltfBaseUvParams, desc->gltfBaseUvParams.data(), sizeof(td.gltfBaseUvParams));
                            newEntry.templateDraws.push_back(std::move(td));
                        }
                    }
                    if (!canRetain) break;
                }
                if (!canRetain || newEntry.draws.empty() || newEntry.templateDraws.empty())
                {
                    recordRetainedGroupReject(sg, structuralReject);
                    continue;
                }
                for (auto eIt = sg->getDataBegin(), eEnd = sg->getDataEnd(); eIt != eEnd; ++eIt)
                {
                    if (!(*eIt)->hasDrawable()) continue;
                    LLDrawable* d = static_cast<LLDrawable*>((*eIt)->getDrawable());
                    if (!d || d->isDead() || d->isSpatialBridge() || d->isActive() ||
                        d->isState(LLDrawable::ANIMATED_CHILD))
                    {
                        canRetain = false;
                        break;
                    }
                    LLViewerObject* vobj = d->getVObj();
                    if (!vobj || vobj->isDead() || vobj->isHUDAttachment() || vobj->isAttachment() ||
                        vobj->getPCode() != LL_PCODE_VOLUME)
                    {
                        canRetain = false;
                        break;
                    }
                    LLVOVolume* vov = fastAsVolume(vobj);
                    const S32 numF = d->getNumFaces();
                    const std::uint64_t objKey64 = makeObjKey64(vobj);
                    const bool proxy = isProbeProxy(vobj);
                    if ((proxy ? !probeGeometryIsSuppressed(d, objKey64) : numF <= 0) ||
                        (vov && (vov->isRiggedMesh() || vov->isAnimatedObject() ||
                                 (vov->isMesh() && (!vov->isMeshAtTargetLod() || vov->hasStaleMeshFaceGeometry())))))
                    {
                        canRetain = false;
                        break;
                    }
                    LLVector3 centerAgent = vobj->getPositionAgent();
                    std::array<float, 3> halfExt{0.5f, 0.5f, 0.5f};
                    bool hasTightExt = false;
                    if (const LLVector4a* ext = d->getSpatialExtents())
                    {
                        const F32* eMin = ext[0].getF32ptr();
                        const F32* eMax = ext[1].getF32ptr();
                        if (eMin && eMax &&
                            std::isfinite(eMin[0]) && std::isfinite(eMin[1]) && std::isfinite(eMin[2]) &&
                            std::isfinite(eMax[0]) && std::isfinite(eMax[1]) && std::isfinite(eMax[2]) &&
                            (eMax[0] >= eMin[0] && eMax[1] >= eMin[1] && eMax[2] >= eMin[2]) &&
                            (eMax[0] > eMin[0] || eMax[1] > eMin[1] || eMax[2] > eMin[2]))
                        {
                            centerAgent.setVec(
                                0.5f * (eMin[0] + eMax[0]),
                                0.5f * (eMin[1] + eMax[1]),
                                0.5f * (eMin[2] + eMax[2]));
                            halfExt = {
                                std::max(0.05f, 0.5f * (eMax[0] - eMin[0])),
                                std::max(0.05f, 0.5f * (eMax[1] - eMin[1])),
                                std::max(0.05f, 0.5f * (eMax[2] - eMin[2]))};
                            hasTightExt = true;
                        }
                    }
                    if (!hasTightExt)
                    {
                        const LLVector3 s = vobj->getScale();
                        halfExt = {
                            std::max(0.05f, 0.5f * std::fabs(s.mV[0])),
                            std::max(0.05f, 0.5f * std::fabs(s.mV[1])),
                            std::max(0.05f, 0.5f * std::fabs(s.mV[2]))};
                    }
                    const float halfDiag = std::sqrt(
                        halfExt[0] * halfExt[0] + halfExt[1] * halfExt[1] + halfExt[2] * halfExt[2]);
                    LLViewerRegion* objReg = vobj->getRegion();
                    RetainedSpatialGroupDrawableStamp ds{};
                    ds.drawable = d;
                    ds.vobj = vobj;
                    ds.drawableState = d->getState();
                    ds.numFaces = numF;
                    ds.hadTextureAnim = (vov != nullptr && vov->mTextureAnimp != nullptr);
                    ds.volumeDetail = (vov != nullptr && vov->getVolume() != nullptr) ? vov->getVolume()->getDetail() : -1.0f;
                    ds.objKey64 = objKey64;
                    ds.posAgent[0] = centerAgent.mV[0];
                    ds.posAgent[1] = centerAgent.mV[1];
                    ds.posAgent[2] = centerAgent.mV[2];
                    ds.pickTemplate.drawId = proxy ? 0u : static_cast<U32>(vobj->getLocalID());
                    ds.pickTemplate.radius = std::max(0.25f, std::isfinite(halfDiag) ? halfDiag : 0.5f);
                    ds.pickTemplate.objectUuid = vobj->getID();
                    ds.pickTemplate.regionKey = reinterpret_cast<std::uintptr_t>(objReg);
                    ds.pickTemplate.regionHandle = objReg ? objReg->getHandle() : 0u;
                    ds.pickTemplate.halfExtents = halfExt;
                    ds.pickTemplate.canSelect =
                        vobj->mbCanSelect && (vobj->getClickAction() != CLICK_ACTION_IGNORE);
                    ds.pickTemplate.isAvatar = false;
                    ds.pickTemplate.isReflectionProbe = proxy;
                    newEntry.drawableStamps.push_back(ds);
                }
                if (canRetain)
                {
                    float capGroupDistSq = sg->mDistance * sg->mDistance;
                    if (const LLVector4a* gb = sg->getBounds())
                    {
                        const F32* bc = gb[0].getF32ptr();
                        if (bc && std::isfinite(bc[0]) && std::isfinite(bc[1]) && std::isfinite(bc[2]))
                        {
                            const float gdx = bc[0] - camOriginArr[0];
                            const float gdy = bc[1] - camOriginArr[1];
                            const float gdz = bc[2] - camOriginArr[2];
                            capGroupDistSq = gdx * gdx + gdy * gdy + gdz * gdz;
                        }
                    }
                    bool capHasPendingTexSlot = false;
                    bool capAnyTexturedDraw = false;
                    U32 capMinTexturedGoalDim = kDirectNativeWorldTexDim;
                    sRetCaptureUniqueTexIdx.clear();
                    auto addUniqueTexRef = [&](
                        LLViewerTexture* tex,
                        U64 key,
                        U32 srvSlot,
                        U32 targetExt,
                        U32 screenGoalDim,
                        F32 minVsize,
                        bool isNormal,
                        bool needsBoost) {
                        if (key == 0u) return;
                        auto mergeUniqueTexRef = [&](RetainedSpatialGroupUniqueTexRef& ut) noexcept {
                            if (!ut.tex && tex) ut.tex = tex;
                            if (targetExt > ut.targetExt) ut.targetExt = targetExt;
                            if (screenGoalDim > ut.screenGoalDim) ut.screenGoalDim = screenGoalDim;
                            if (minVsize > ut.minVsize) ut.minVsize = minVsize;
                            ut.needsAlphaOrMaskBoost = ut.needsAlphaOrMaskBoost || needsBoost;
                        };
                        const std::uint64_t refKey =
                            key ^
                            (static_cast<std::uint64_t>(srvSlot) * 0x9e3779b97f4a7c15ULL) ^
                            (isNormal ? 0xff51afd7ed558ccdULL : 0u);
                        if (const U32* cachedIdx = sRetCaptureUniqueTexIdx.findPtr(refKey))
                        {
                            const std::size_t idx = static_cast<std::size_t>(*cachedIdx);
                            if (idx < newEntry.uniqueTexRefs.size())
                            {
                                RetainedSpatialGroupUniqueTexRef& ut = newEntry.uniqueTexRefs[idx];
                                if (ut.srvSlot == srvSlot && ut.key == key && ut.isNormal == isNormal)
                                {
                                    mergeUniqueTexRef(ut);
                                    return;
                                }
                            }
                            for (RetainedSpatialGroupUniqueTexRef& ut : newEntry.uniqueTexRefs)
                            {
                                if (ut.srvSlot == srvSlot && ut.key == key && ut.isNormal == isNormal)
                                {
                                    mergeUniqueTexRef(ut);
                                    return;
                                }
                            }
                        }
                        else if (newEntry.uniqueTexRefs.size() >= 512u)
                        {
                            for (RetainedSpatialGroupUniqueTexRef& ut : newEntry.uniqueTexRefs)
                            {
                                if (ut.srvSlot == srvSlot && ut.key == key && ut.isNormal == isNormal)
                                {
                                    mergeUniqueTexRef(ut);
                                    return;
                                }
                            }
                        }
                        const U32 newIdx = static_cast<U32>(newEntry.uniqueTexRefs.size());
                        if (newIdx < 512u && !sRetCaptureUniqueTexIdx.findPtr(refKey))
                        {
                            sRetCaptureUniqueTexIdx.set(refKey, newIdx);
                        }
                        RetainedSpatialGroupUniqueTexRef ut{};
                        ut.tex = tex;
                        ut.key = key;
                        ut.srvSlot = srvSlot;
                        ut.targetExt = targetExt;
                        ut.screenGoalDim = screenGoalDim;
                        ut.minVsize = minVsize;
                        ut.isNormal = isNormal;
                        ut.needsAlphaOrMaskBoost = needsBoost;
                        newEntry.uniqueTexRefs.push_back(ut);
                    };
                    for (const RetainedSpatialGroupTemplateDraw& td : newEntry.templateDraws)
                    {
                        const bool hasAnyTexKey =
                            (td.primaryKey != 0u) || (td.normalKey != 0u) || (td.ormKey != 0u) || (td.emissiveKey != 0u);
                        if (hasAnyTexKey)
                        {
                            capAnyTexturedDraw = true;
                            if (td.screenGoalDim < capMinTexturedGoalDim)
                            {
                                capMinTexturedGoalDim = td.screenGoalDim;
                            }
                            if (!capHasPendingTexSlot)
                            {
                                if (!isCapturedSlotFull(td.drawTemplate.textureSlot, td.primaryKey, td.primTargetExt, false) ||
                                    !isCapturedSlotFull(td.drawTemplate.normalTextureSlot, td.normalKey, td.normTargetExt, true) ||
                                    !isCapturedSlotFull(td.drawTemplate.ormTextureSlot, td.ormKey, td.ormTargetExt, false) ||
                                    !isCapturedSlotFull(td.drawTemplate.emissiveTextureSlot, td.emissiveKey, td.emTargetExt, false))
                                {
                                    capHasPendingTexSlot = true;
                                }
                            }
                            const bool primaryNeedsBoost =
                                (td.primaryTex != nullptr) &&
                                (td.drawTemplate.pipelineKind == 1u ||
                                 td.drawTemplate.pipelineKind == 2u ||
                                 td.canAutoPromoteMask ||
                                 td.canPromoteBlinnAlpha);
                            addUniqueTexRef(td.primaryTex, td.primaryKey, td.drawTemplate.textureSlot, td.primTargetExt, td.screenGoalDim, td.primaryMinVsize, false, primaryNeedsBoost);
                            addUniqueTexRef(td.normalTex, td.normalKey, td.drawTemplate.normalTextureSlot, td.normTargetExt, td.screenGoalDim, td.secondaryMinVsize, true, false);
                            addUniqueTexRef(td.ormTex, td.ormKey, td.drawTemplate.ormTextureSlot, td.ormTargetExt, td.screenGoalDim, td.secondaryMinVsize, false, false);
                            addUniqueTexRef(td.emissiveTex, td.emissiveKey, td.drawTemplate.emissiveTextureSlot, td.emTargetExt, td.screenGoalDim, td.secondaryMinVsize, false, false);
                        }
                    }
                    newEntry.noteSolidTextures();
                    newEntry.validatedGlobalVboEpoch = firedodoGetGlobalVboEpoch();
                    newEntry.validatedStaticArenaRetireSerial = sStaticArenaRetireSerial;
                    newEntry.validatedStaticArenaRetiredSig = firedodo_step2a_cache::makeStaticArenaRetiredSig(
                        sStaticArenaDeadVerts,
                        sStaticArenaDeadIndices,
                        sStaticArenaRetiredVertSpans.size(),
                        sStaticArenaRetiredIdxSpans.size());
                    newEntry.cachedRenderTypeMask = curRetainedRenderTypeMask;
                    newEntry.epochSnap.arenaGeneration = sStaticArenaGeneration;
                    newEntry.epochSnap.worldTexCommitEpoch = curRetCaptureTexEpoch;
                    newEntry.epochSnap.ownerTableGeneration = sOwnerTableGeneration;
                    newEntry.epochSnap.gltfMatMutationEpoch = liveGltfMatMutationEpoch();
                    newEntry.epochSnap.worldMediaKey = curWorldMediaKey64;
                    newEntry.epochSnap.failedGltfCount = 0u;
                    newEntry.epochSnap.expectedDrawMapBuckets = static_cast<U32>(sg->mDrawMap.size());
                    newEntry.epochSnap.expectedOctreeElements = sg->getElementCount();
                    newEntry.epochSnap.lastFullValidationFrame = frameNum;
                    newEntry.epochSnap.valid = true;
                    newEntry.epochSnap.worldTexEvictionEpoch = curRetCaptureEvictionEpoch;
                    newEntry.epochSnap.lastValidatedGroupDistSq = capGroupDistSq;
                    newEntry.epochSnap.maxTemplateScreenGoalDim = capAnyTexturedDraw ? capMinTexturedGoalDim : kDirectNativeWorldTexDim;
                    newEntry.epochSnap.hasAttachmentOwnedFaces = false;
                    newEntry.epochSnap.hasPendingTextureSlot = capHasPendingTexSlot;
                    newEntry.epochSnap.hasPendingGoalUpgrade = false;
                    for (const RetainedSpatialGroupDrawEntry& rdTrack : newEntry.draws)
                    {
                        firedodoMarkVboTrackedForRetainedCache(rdTrack.vb);
                        if (rdTrack.vb != nullptr)
                        {
                            bool foundUniqueVb = false;
                            for (const RetainedUniqueVbRef& uvb : newEntry.uniqueVbs)
                            {
                                if (uvb.vb == rdTrack.vb)
                                {
                                    foundUniqueVb = true;
                                    break;
                                }
                            }
                            if (!foundUniqueVb)
                            {
                                newEntry.uniqueVbs.push_back(RetainedUniqueVbRef{
                                    rdTrack.vb,
                                    rdTrack.vboSerial,
                                    rdTrack.vboEpoch});
                            }
                        }
                    }
                    for (const RetainedInvisibleVbMark& ivmTrack : newEntry.invisibleVbMarks)
                    {
                        firedodoMarkVboTrackedForRetainedCache(ivmTrack.vb);
                    }
                    for (std::uint64_t regSer : newEntry.vboSerials)
                    {
                        auto& sgVec = sVboSerialToRetainedSgs[regSer];
                        if (sgVec.empty() ||
                            (sgVec.back() != sg && std::find(sgVec.begin(), sgVec.end(), sg) == sgVec.end()))
                        {
                            sgVec.push_back(sg);
                        }
                    }
                    sRetainedGroupTexMatCache.erase(sg);
                    sRetainedGroupRejectCooldown.erase(sg);
                    sRetainedSpatialGroupCache[sg] = std::move(newEntry);
                    ++capturedGroupsThisFrame;
                }
                else
                {
                    recordRetainedGroupReject(sg, true);
                }
            }
            frameStep2aRetainedCaptures = capturedGroupsThisFrame;
            sRetainedSceneDiag.retainedGroupCacheEntries.store(
                static_cast<std::uint32_t>(sRetainedSpatialGroupCache.size()),
                std::memory_order_relaxed);
        }
        sRetainedSceneDiag.retainedGroupHitsLastFrame.store(frameRetainedGroupHits, std::memory_order_relaxed);
        sRetainedSceneDiag.retainedDrawsEmittedLastFrame.store(frameRetainedDrawsEmitted, std::memory_order_relaxed);
        sRetainedSceneDiag.retainedStampedDrawablesLastFrame.store(frameRetainedStampedDrawables, std::memory_order_relaxed);
    }

    // 2A-Fallback / Step 2bAv: Harvest rigged avatar passes & bone-palette prep outside Step 2a's clock,
    // and mark completed attachment objects so Step 2bAv skips redundant object/face re-walks.
    needEmittedRiggedOutlineSlices =
        (beaconInput && beaconInput->ready && !beaconInput->faces.empty()) || !gPipeline.mHighlightFaces.empty() ||
        (LLSelectMgr::instanceExists() &&
         LLSelectMgr::getInstance()->getSelection().notNull() &&
         !LLSelectMgr::getInstance()->getSelection()->isEmpty());
    tStep2aEnd = std::chrono::steady_clock::now();

    const auto visitRiggedInput = [&](U32 passType, WorldClassicInputStage stage, auto&& visit) {
        const auto classicPassIndex = LLCullResult::worldClassicInputIndexForPass(passType);
        LLCullResult::WorldClassicInputs classicInputs;
        const bool nativeClassic = classicPassIndex < classicPassCount && classicInputResult &&
            classicInputResult->acquireNativeWorldClassicInput(
                frameNum, classicInputs, static_cast<WorldClassicInputKind>(classicPassIndex));
        auto* const proof = getClassicInputProof(classicPassIndex);
        const auto stageIndex = static_cast<std::size_t>(stage);
        if (proof) ++proof->stageReads[stageIndex];
        const auto visitDraw = [&](LLDrawInfo* info) {
            if (proof)
            {
                ++proof->stageEntries[stageIndex];
                auto& digest = proof->stageDigests[stageIndex];
                digest = hashClassicInputDraw(digest, info, passType);
            }
            visit(info);
        };
        if (nativeClassic)
        {
            for (const auto& info : classicInputs)
            {
                visitDraw(info.get());
            }
        }
        else
        {
            const auto [begin, endIt] = readSnapshotOrAmbientFlat(passType, snapshotMaterialPass(passType));
            auto it = begin;
            for (; it != endIt; ++it)
            {
                visitDraw(*it);
            }
        }
        if (proof && stage == WorldClassicInputStage::Emission)
        {
            proof->entries = proof->stageEntries[stageIndex];
            proof->orderedDigest = proof->stageDigests[stageIndex];
        }
    };

    struct QueuedRiggedMapDraw
    {
        LLDrawInfo* info = nullptr;
        U32 passType = 0u;
        U32 passDrawMode = 0u;
        std::uint16_t ownerDecIdx = 0u;
    };
    static thread_local std::vector<QueuedRiggedMapDraw> sQueuedRiggedMapDraws;
    sQueuedRiggedMapDraws.clear();
    const bool fuseRiggedMapPasses = (sRoFrameAvatarDecisions.size() > 1u) && !profileWorldClassicInputs;

    if (sRoFrameAvatarDecisions.size() > 1u)
    {
        static constexpr U32 kRiggedPrepPasses[] = {
            LLRenderPass::PASS_GLTF_PBR_RIGGED,
            LLRenderPass::PASS_GLTF_PBR_ALPHA_MASK_RIGGED,
            LLRenderPass::PASS_SIMPLE_RIGGED,
            LLRenderPass::PASS_FULLBRIGHT_RIGGED,
            LLRenderPass::PASS_SHINY_RIGGED,
            LLRenderPass::PASS_BUMP_RIGGED,
            LLRenderPass::PASS_MATERIAL_RIGGED,
            LLRenderPass::PASS_MATERIAL_ALPHA_RIGGED,
            LLRenderPass::PASS_MATERIAL_ALPHA_MASK_RIGGED,
            LLRenderPass::PASS_MATERIAL_ALPHA_EMISSIVE_RIGGED,
            LLRenderPass::PASS_SPECMAP_RIGGED,
            LLRenderPass::PASS_SPECMAP_BLEND_RIGGED,
            LLRenderPass::PASS_SPECMAP_MASK_RIGGED,
            LLRenderPass::PASS_SPECMAP_EMISSIVE_RIGGED,
            LLRenderPass::PASS_NORMMAP_RIGGED,
            LLRenderPass::PASS_NORMMAP_BLEND_RIGGED,
            LLRenderPass::PASS_NORMMAP_MASK_RIGGED,
            LLRenderPass::PASS_NORMMAP_EMISSIVE_RIGGED,
            LLRenderPass::PASS_NORMSPEC_RIGGED,
            LLRenderPass::PASS_NORMSPEC_BLEND_RIGGED,
            LLRenderPass::PASS_NORMSPEC_MASK_RIGGED,
            LLRenderPass::PASS_NORMSPEC_EMISSIVE_RIGGED,
            LLRenderPass::PASS_ALPHA_MASK_RIGGED,
            LLRenderPass::PASS_FULLBRIGHT_ALPHA_MASK_RIGGED,
            LLRenderPass::PASS_FULLBRIGHT_SHINY_RIGGED
        };
        static const bool sTestEagerSkinPack = []() noexcept -> bool {
            const char* value = std::getenv("FIREDODO_D3D12_TEST_EAGER_SKIN_PALETTE_PACK");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        static thread_local FiredodoFlatStampSet<const LLVOAvatar*, 256u> sUpdatedRiggedSkeletonAvs;
        sUpdatedRiggedSkeletonAvs.clear();
        U32 totalPrepackedBoneFloats = 0u;
        struct PreppedSkinPalJob
        {
            FrameAvatarSkinPaletteEntry* entry = nullptr;
            LLVOAvatar* avPtr = nullptr;
        };
        struct PendingParallelSkinBuild
        {
            FrameAvatarSkinPaletteEntry* entry = nullptr;
            LLVOAvatar* avPtr = nullptr;
            LLVOAvatar::MatrixPaletteCache* mpc = nullptr;
            U64 skinHash = 0u;
            U32 jointCount = 0u;
        };
        static thread_local std::vector<PreppedSkinPalJob> sPreppedSkinPalEntries;
        sPreppedSkinPalEntries.clear();
        sPreppedSkinPalEntries.reserve(256u);
        static thread_local std::vector<PendingParallelSkinBuild> sPendingParallelSkinBuilds;
        sPendingParallelSkinBuilds.clear();
        sPendingParallelSkinBuilds.reserve(256u);
        auto findPendingParallelMpc = [&](const LLVOAvatar* avPtr, U64 skinHash) noexcept -> const PendingParallelSkinBuild* {
            if (!avPtr || skinHash == 0u) return nullptr;
            for (const PendingParallelSkinBuild& b : sPendingParallelSkinBuilds)
            {
                if (b.avPtr == avPtr && b.skinHash == skinHash)
                {
                    return &b;
                }
            }
            return nullptr;
        };
        auto ensureAvatarSkeletonWorldMatsCleanMainThread = [&](LLVOAvatar* avPtr, const LLMeshSkinInfo* skinInfoPtr) noexcept {
            if (!avPtr) return;
            if (!sUpdatedRiggedSkeletonAvs.contains(avPtr))
            {
                sUpdatedRiggedSkeletonAvs.insert(avPtr);
                if (avPtr->mRoot && (avPtr->mRoot->mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
                {
                    avPtr->mRoot->updateWorldMatrixParent();
                }
                const auto& skel = avPtr->getSkeleton();
                for (LLJoint* j : skel)
                {
                    if (j && (j->mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
                    {
                        j->updateWorldMatrixParent();
                    }
                }
                if (avPtr->mCollisionVolumes)
                {
                    for (S32 ci = 0; ci < avPtr->mNumCollisionVolumes; ++ci)
                    {
                        if ((avPtr->mCollisionVolumes[ci].mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
                        {
                            avPtr->mCollisionVolumes[ci].updateWorldMatrixParent();
                        }
                    }
                }
            }
            if (skinInfoPtr && skinInfoPtr->mJointNumsInitialized && !skinInfoPtr->mJointNums.empty())
            {
                const std::size_t skelCount = avPtr->getSkeletonJointCount();
                for (S32 jNum : skinInfoPtr->mJointNums)
                {
                    if (jNum >= 0 && static_cast<std::size_t>(jNum) < skelCount)
                    {
                        if (LLJoint* j = avPtr->getSkeletonJoint(jNum);
                            j && (j->mDirtyFlags & LLJoint::MATRIX_DIRTY) != 0)
                        {
                            j->updateWorldMatrixParent();
                        }
                    }
                }
            }
        };
        auto queueSkinPalForParallelPrep = [&](const LLDrawInfo* info, std::uint16_t preResolvedDecIdx = 0u, bool hasPreResolved = false) {
            if (!info || !info->mSkinInfo.notNull()) return;
            std::uint16_t decIdx = hasPreResolved
                ? preResolvedDecIdx
                : sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(info, 0u, 0u);
            LLVOAvatar* avPtr = info->mAvatar.get();
            if (decIdx == 0u && avPtr != nullptr)
            {
                decIdx = sRoFrameAttachmentOwners.findByAvatar(avPtr);
            }
            if (!avPtr && decIdx != 0u && decIdx < sRoFrameAvatarDecisions.size())
            {
                avPtr = sRoFrameAvatarDecisions[decIdx].avatarp;
            }
            if (!avPtr || avPtr->isDead()) return;
            if (decIdx != 0u && decIdx < sRoFrameAvatarDecisions.size())
            {
                const auto& dec = sRoFrameAvatarDecisions[decIdx];
                if (!dec.isSelf &&
                    (dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready ||
                     (dec.suppress3DInMainView && !dec.isBakingImpostorThisFrame)))
                {
                    return;
                }
            }
            const LLMeshSkinInfo* skinInfoPtr = info->mSkinInfo.get();
            bool existed = false;
            FrameAvatarSkinPaletteEntry* entry = sFrameAvatarSkinPaletteCache.findOrInsert(avPtr, skinInfoPtr, existed);
            if (!entry || existed) return;
            // Round 28c: the avatar's skin cadence from the crowd prepass, so the palette is fresh on
            // exactly the frames its parts re-skin. Impostor bakes need the current pose.
            namespace skin = firedodo_d3d12_avatar_skin_cadence;
            bool allowPrepRefresh = true;
            if (decIdx != 0u && decIdx < sRoFrameAvatarDecisions.size())
            {
                const auto& dec = sRoFrameAvatarDecisions[decIdx];
                allowPrepRefresh = dec.isBakingImpostorThisFrame ||
                    skin::refreshesThisFrame(dec.skinCadence, frameNum, dec.skinStagger);
            }
            else if (!avPtr->isSelf())
            {
                LLVector3 avPos = avPtr->getRenderPosition();
                if (!avPos.isFinite()) avPos = avPtr->getPositionAgent();
                const float dx = avPos.mV[0] - camOriginArr[0];
                const float dy = avPos.mV[1] - camOriginArr[1];
                const float dz = avPos.mV[2] - camOriginArr[2];
                skin::Input skinIn;
                skinIn.forceFullRate = skin::fullRateSkinningRequested();
                skinIn.near3D = avPtr->isD3D12Near3D();
                skinIn.distSq = dx * dx + dy * dy + dz * dz;
                skinIn.throttleFrames = skin::fallbackThrottleFrames(skinIn.distSq);
                skinIn.active3DCrowd = sActive3DCrowdCountThisFrame;
                skinIn.decisionCount = sRoFrameAvatarDecisions.size();
                U32 fallbackCadence = skin::cadence(skinIn);
                if (avPtr->isControlAvatar())
                {
                    LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(avPtr);
                    LLVOAvatar* ctrlOwner = ctrlAv ? ctrlAv->getAttachedAvatar() : nullptr;
                    skin::AnimeshCadenceInput animIn{};
                    animIn.isControlAvatar = true;
                    animIn.isAttachedToAvatar = (ctrlOwner != nullptr);
                    animIn.attachedOwnerIsSelf = (ctrlOwner != nullptr && ctrlOwner->isSelf());
                    animIn.distSq = skinIn.distSq;
                    fallbackCadence = skin::resolveAnimeshSkinCadence(animIn, fallbackCadence);
                }
                allowPrepRefresh = skin::refreshesThisFrame(
                    fallbackCadence, frameNum,
                    skin::avatarStagger(reinterpret_cast<std::uintptr_t>(avPtr), static_cast<U32>(avPtr->getLocalID())));
            }
            const U32 meshJointCount = LLSkinningUtil::getMeshJointCount(skinInfoPtr);
            const U32* lastLiveFrm = sAvatarLastLiveRiggedFrame.findPtr(avPtr);
            const bool hasRecentLivePose =
                (lastLiveFrm != nullptr && *lastLiveFrm < frameNum && (frameNum - *lastLiveFrm) <= 4u);
            if (!allowPrepRefresh && hasRecentLivePose &&
                meshJointCount > 0u &&
                findPendingParallelMpc(avPtr, skinInfoPtr->mHash) == nullptr)
            {
                auto itCachedMpc = avPtr->mMatrixPaletteCache.find(skinInfoPtr->mHash);
                if (itCachedMpc != avPtr->mMatrixPaletteCache.end() &&
                    itCachedMpc->second.mMatrixPalette.size() == meshJointCount)
                {
                    entry->palettePtr = itCachedMpc->second.mMatrixPalette.data();
                    entry->paletteJointCount = static_cast<U32>(itCachedMpc->second.mMatrixPalette.size());
                    entry->skinHash = skinInfoPtr->mHash;
                    seedSkinPaletteHistoryBoundsMainThread(*entry, avPtr);
                    if (sBakeRedirect.active ||
                        !tryReuseUnchangedThrottledSkinPaletteMainThread(*entry, avPtr))
                    {
                        // Worker threads in Phase 2 read avPtr->mRoot and skJoint->getWorldMatrix().
                        // LLJoint::updateWorldMatrix() is non-thread-safe and clears mDirtyFlags=0
                        // even on a data race, leaving corrupted joint matrices stuck across frames.
                        ensureAvatarSkeletonWorldMatsCleanMainThread(avPtr, skinInfoPtr);
                        entry->prepackedRowsOffset = totalPrepackedBoneFloats;
                        entry->prepackedRowsFloatCount = entry->paletteJointCount * 12u;
                        totalPrepackedBoneFloats += entry->prepackedRowsFloatCount;
                        sPreppedSkinPalEntries.push_back(PreppedSkinPalJob{entry, avPtr});
                    }
                    return;
                }
            }
            ensureAvatarSkeletonWorldMatsCleanMainThread(avPtr, skinInfoPtr);
            if (skinInfoPtr->mHash != 0u && meshJointCount > 0u)
            {
                if (const PendingParallelSkinBuild* pendingBuild = findPendingParallelMpc(avPtr, skinInfoPtr->mHash))
                {
                    if (pendingBuild->jointCount == meshJointCount && pendingBuild->mpc != nullptr)
                    {
                        entry->palettePtr = pendingBuild->mpc->mMatrixPalette.data();
                        entry->paletteJointCount = meshJointCount;
                        entry->needsParallelSkinPaletteBuild = false;
                        entry->skinHash = skinInfoPtr->mHash;
                        seedSkinPaletteHistoryBoundsMainThread(*entry, avPtr);
                        entry->prepackedRowsOffset = totalPrepackedBoneFloats;
                        entry->prepackedRowsFloatCount = entry->paletteJointCount * 12u;
                        totalPrepackedBoneFloats += entry->prepackedRowsFloatCount;
                        sPreppedSkinPalEntries.push_back(PreppedSkinPalJob{entry, avPtr});
                    }
                    return;
                }
            }
            bool canParallelSkin =
                !sTestEagerSkinPack &&
                skinInfoPtr->mHash != 0u &&
                meshJointCount > 0u &&
                skinInfoPtr->mJointNumsInitialized &&
                skinInfoPtr->mInvBindMatrix.size() >= meshJointCount &&
                skinInfoPtr->mJointNums.size() >= meshJointCount;
            if (canParallelSkin)
            {
                const S32 numColEnd = avPtr->mCollisionVolumes
                    ? (avPtr->mNumBones + avPtr->mNumCollisionVolumes)
                    : avPtr->mNumBones;
                const S32* jNums = skinInfoPtr->mJointNums.data();
                for (U32 ji = 0u; ji < meshJointCount; ++ji)
                {
                    if (jNums[ji] >= numColEnd)
                    {
                        canParallelSkin = false;
                        break;
                    }
                }
            }
            if (canParallelSkin)
            {
                auto& mpc = avPtr->mMatrixPaletteCache[skinInfoPtr->mHash];
                if (mpc.mFrame == gFrameCount && mpc.mMatrixPalette.size() == meshJointCount)
                {
                    entry->palettePtr = mpc.mMatrixPalette.data();
                    entry->paletteJointCount = meshJointCount;
                    entry->needsParallelSkinPaletteBuild = false;
                    entry->skinHash = skinInfoPtr->mHash;
                    seedSkinPaletteHistoryBoundsMainThread(*entry, avPtr);
                    entry->prepackedRowsOffset = totalPrepackedBoneFloats;
                    entry->prepackedRowsFloatCount = entry->paletteJointCount * 12u;
                    totalPrepackedBoneFloats += entry->prepackedRowsFloatCount;
                    sPreppedSkinPalEntries.push_back(PreppedSkinPalJob{entry, avPtr});
                    return;
                }
                if (mpc.mGLMp.empty())
                {
                    // Defer mpc.mFrame = gFrameCount until Phase 1 finishes writing mpc.mMatrixPalette
                    // so sibling attachments sharing (avPtr, mHash) never read uninitialized/torn
                    // bone matrices concurrently with initSkinningMatrixPalette().
                    mpc.mMatrixPalette.resize(meshJointCount);
                    entry->mutablePaletteOut = mpc.mMatrixPalette.data();
                    entry->palettePtr = mpc.mMatrixPalette.data();
                    entry->paletteJointCount = meshJointCount;
                    entry->needsParallelSkinPaletteBuild = true;
                    entry->skinHash = skinInfoPtr->mHash;
                    seedSkinPaletteHistoryBoundsMainThread(*entry, avPtr);
                    entry->prepackedRowsOffset = totalPrepackedBoneFloats;
                    entry->prepackedRowsFloatCount = entry->paletteJointCount * 12u;
                    totalPrepackedBoneFloats += entry->prepackedRowsFloatCount;
                    sPendingParallelSkinBuilds.push_back(PendingParallelSkinBuild{
                        entry, avPtr, &mpc, skinInfoPtr->mHash, meshJointCount});
                    sPreppedSkinPalEntries.push_back(PreppedSkinPalJob{entry, avPtr});
                    return;
                }
            }
            const auto& palette = avPtr->updateSkinInfoCanonicalMatrixPalette(skinInfoPtr);
            if (palette.empty())
            {
                entry->palettePtr = nullptr;
                entry->paletteJointCount = 0u;
                return;
            }
            entry->palettePtr = palette.data();
            entry->paletteJointCount = static_cast<U32>(palette.size());
            entry->skinHash = skinInfoPtr->mHash;
            seedSkinPaletteHistoryBoundsMainThread(*entry, avPtr);
            entry->prepackedRowsOffset = totalPrepackedBoneFloats;
            entry->prepackedRowsFloatCount = entry->paletteJointCount * 12u;
            totalPrepackedBoneFloats += entry->prepackedRowsFloatCount;
            sPreppedSkinPalEntries.push_back(PreppedSkinPalJob{entry, avPtr});
        };
        for (U32 rPass : kRiggedPrepPasses)
        {
            const U32 rPassDrawMode = fuseRiggedMapPasses ? classifyPassDrawMode(rPass) : 0u;
            visitRiggedInput(rPass, WorldClassicInputStage::Palette, [&](LLDrawInfo* rInfo) {
                if (!rInfo) return;
                if (fuseRiggedMapPasses)
                {
                    const std::uint16_t ownerDecIdx = sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(rInfo, 0u, 0u);
                    sQueuedRiggedMapDraws.push_back(QueuedRiggedMapDraw{rInfo, rPass, rPassDrawMode, ownerDecIdx});
                    queueSkinPalForParallelPrep(rInfo, ownerDecIdx, true);
                }
                else
                {
                    queueSkinPalForParallelPrep(rInfo);
                }
            });
        }
        for (LLSpatialGroup* group : riggedAlphaGroupsFor(RiggedAlphaConsumer::PalettePrep))
        {
            if (!group || group->isDead()) continue;
            noteRiggedAlphaLiveGroup(RiggedAlphaConsumer::PalettePrep);
            auto alphaRiggedIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_RIGGED);
            if (alphaRiggedIt != group->mDrawMap.end())
            {
                for (const auto& infoPtr : alphaRiggedIt->second)
                {
                    queueSkinPalForParallelPrep(infoPtr.get());
                }
            }
            if (showDebugAlpha && LLDrawPoolAlpha::sShowDebugAlphaRigged)
            {
                auto invAlphaRiggedIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED);
                if (invAlphaRiggedIt != group->mDrawMap.end())
                {
                    for (const auto& infoPtr : invAlphaRiggedIt->second)
                    {
                        if (watchesRiggedHighlight(infoPtr.get()))
                        {
                            ++riggedHighlightProof->sample.paletteSources;
                            riggedHighlightProof->sample.paletteSource = infoPtr.get();
                        }
                        queueSkinPalForParallelPrep(infoPtr.get());
                    }
                }
            }
        }
        if (showDebugAlpha && LLDrawPoolAlpha::sShowDebugAlphaRigged)
        {
            static constexpr U32 kDebugRiggedInvPasses[] = {
                LLRenderPass::PASS_INVISIBLE_RIGGED,
                LLRenderPass::PASS_INVISI_SHINY_RIGGED,
                LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED
            };
            for (U32 invRPass : kDebugRiggedInvPasses)
            {
                visitHiddenHighlightInputs(invRPass, HiddenHighlightStage::Palette,
                    [&](LLDrawInfo* info, auto* receipt, bool watched) {
                        const auto before = receipt ? sPreppedSkinPalEntries.size() : 0u;
                        queueSkinPalForParallelPrep(info);
                        if (receipt && sPreppedSkinPalEntries.size() > before)
                        {
                            ++receipt->effects;
                            receipt->effectDigest = hashWorldInputDraw(receipt->effectDigest, info);
                            receipt->watchedEffects += static_cast<U32>(watched);
                        }
                    });
            }
        }
        sFramePrepackedBoneRows.resize(totalPrepackedBoneFloats);
        float* const prepackedBoneRowsPtr = (totalPrepackedBoneFloats > 0u) ? sFramePrepackedBoneRows.data() : nullptr;
        // Phase 1: build every unique pending (avPtr, skinHash) matrix palette with no concurrent readers.
        auto runBuildSkinPalJob = [](const PendingParallelSkinBuild& build) noexcept {
            if (!build.entry || !build.avPtr) return;
            FrameAvatarSkinPaletteEntry& e = *build.entry;
            if (e.needsParallelSkinPaletteBuild && e.mutablePaletteOut && e.skinInfoPtr && e.paletteJointCount > 0u)
            {
                LLSkinningUtil::initSkinningMatrixPalette(
                    e.mutablePaletteOut,
                    static_cast<S32>(e.paletteJointCount),
                    e.skinInfoPtr,
                    build.avPtr);
            }
        };
        const std::size_t pendingBuildCount = sPendingParallelSkinBuilds.size();
        if (pendingBuildCount >= 4u)
        {
            const PendingParallelSkinBuild* const buildJobsPtr = sPendingParallelSkinBuilds.data();
            sD3D12MultiCoreWorkerCount = FiredodoD3D12MultiCorePool::instance().workerCount();
            FiredodoD3D12MultiCorePool::instance().parallelFor(
                pendingBuildCount,
                [&runBuildSkinPalJob, buildJobsPtr](std::size_t bi) {
                    runBuildSkinPalJob(buildJobsPtr[bi]);
                });
        }
        else
        {
            for (const PendingParallelSkinBuild& build : sPendingParallelSkinBuilds)
            {
                runBuildSkinPalJob(build);
            }
        }
        for (const PendingParallelSkinBuild& build : sPendingParallelSkinBuilds)
        {
            if (build.mpc)
            {
                build.mpc->mFrame = gFrameCount;
            }
            if (build.entry)
            {
                build.entry->needsParallelSkinPaletteBuild = false;
            }
        }
        // Phase 2: all matrix palettes and avatar joint world matrices are immutable; hash/bounds/pack in parallel.
        auto runPrepSkinPalJob = [this, prepackedBoneRowsPtr](const PreppedSkinPalJob& job) noexcept {
            if (!job.entry || !job.avPtr) return;
            FrameAvatarSkinPaletteEntry& e = *job.entry;
            computeSkinPalettePoseAndBoundsWorkerSafe(e, job.avPtr);
            if (prepackedBoneRowsPtr && e.palettePtr && e.paletteJointCount > 0u &&
                e.prepackedRowsFloatCount == e.paletteJointCount * 12u)
            {
                float* dstRows = prepackedBoneRowsPtr + e.prepackedRowsOffset;
                for (U32 ji = 0u; ji < e.paletteJointCount; ++ji)
                {
                    const F32* m = e.palettePtr[ji].getF32ptr();
                    float* r = dstRows + static_cast<std::size_t>(ji) * 12u;
                    const bool finiteMat =
                        std::isfinite(m[0]) && std::isfinite(m[1]) && std::isfinite(m[2]) &&
                        std::isfinite(m[4]) && std::isfinite(m[5]) && std::isfinite(m[6]) &&
                        std::isfinite(m[8]) && std::isfinite(m[9]) && std::isfinite(m[10]) &&
                        std::isfinite(m[12]) && std::isfinite(m[13]) && std::isfinite(m[14]);
                    if (finiteMat)
                    {
                        r[0] = m[0];  r[1] = m[4];  r[2] = m[8];   r[3] = m[12];
                        r[4] = m[1];  r[5] = m[5];  r[6] = m[9];   r[7] = m[13];
                        r[8] = m[2];  r[9] = m[6];  r[10] = m[10]; r[11] = m[14];
                    }
                    else
                    {
                        r[0] = 1.0f; r[1] = 0.0f; r[2] = 0.0f; r[3] = 0.0f;
                        r[4] = 0.0f; r[5] = 1.0f; r[6] = 0.0f; r[7] = 0.0f;
                        r[8] = 0.0f; r[9] = 0.0f; r[10] = 1.0f; r[11] = 0.0f;
                    }
                }
                e.hasPrepackedRows = true;
            }
        };
        const std::size_t prepPalCount = sPreppedSkinPalEntries.size();
        if (prepPalCount >= 4u)
        {
            const PreppedSkinPalJob* const palJobsPtr = sPreppedSkinPalEntries.data();
            sD3D12MultiCoreWorkerCount = FiredodoD3D12MultiCorePool::instance().workerCount();
            FiredodoD3D12MultiCorePool::instance().parallelFor(
                prepPalCount,
                [&runPrepSkinPalJob, palJobsPtr](std::size_t pi) {
                    runPrepSkinPalJob(palJobsPtr[pi]);
                });
        }
        else
        {
            for (const PreppedSkinPalJob& job : sPreppedSkinPalEntries)
            {
                runPrepSkinPalJob(job);
            }
        }
        for (const PreppedSkinPalJob& job : sPreppedSkinPalEntries)
        {
            if (job.entry)
            {
                finalizeSkinPaletteHistoryMainThread(*job.entry);
            }
        }
    }

    const auto tRiggedMapPalEnd = clubNow();

    struct Step2bAvHarvestedAttOwnerEntry
    {
        LLUUID attUuid;
        LLViewerObject* directObj = nullptr;
        std::uint64_t objKey64 = 0u;
    };
    static thread_local std::vector<Step2bAvHarvestedAttOwnerEntry> sStep2bAvHarvestedAttOwners;
    sStep2bAvHarvestedAttOwners.clear();
    sStep2bAvSeenOwnerHashes.clear();
    auto noteHarvestedRiggedOwner = [&](const LLDrawInfo* rInfo) {
        if (!sBakeRedirect.active && rInfo && rInfo->mFiredodoOwnerID.notNull())
        {
            std::uint64_t lo = 0u;
            std::uint64_t hi = 0u;
            std::memcpy(&lo, rInfo->mFiredodoOwnerID.mData, 8u);
            std::memcpy(&hi, rInfo->mFiredodoOwnerID.mData + 8u, 8u);
            const std::uint64_t h = (lo ^ (hi * 0x9E3779B97F4A7C15ULL)) | 1ULL;
            if (!sStep2bAvSeenOwnerHashes.contains(h))
            {
                sStep2bAvSeenOwnerHashes.insert(h);
                LLViewerObject* directObj = sRoFrameAttachmentOwners.findObjectByUuid(rInfo->mFiredodoOwnerID);
                if (!directObj && rInfo->mAvatar.notNull() && rInfo->mAvatar->getID() == rInfo->mFiredodoOwnerID)
                {
                    directObj = rInfo->mAvatar.get();
                }
                const std::uint64_t directObjKey64 =
                    (directObj && !directObj->isDead()) ? makeObjKey64(directObj) : 0u;
                if (directObjKey64 != 0u && isObjKey64Rendered(directObjKey64))
                {
                    return;
                }
                sStep2bAvHarvestedAttOwners.push_back(Step2bAvHarvestedAttOwnerEntry{
                    rInfo->mFiredodoOwnerID,
                    directObj,
                    directObjKey64});
            }
        }
    };

    if (asyncRiggedPackAllowedForRemote &&
        firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasAnyActiveTransitionOrBatch())
    {
        auto& asyncPackerStep2b = firedodo_rigged_async_pack::RiggedAsyncPacker::instance();
        // Bug 1A & Bug 2A fix:
        // - For PendingDiscovery avatars (whose Step-2a unrigged draws were already suppressed pre-Step-2a),
        //   temporarily open Step-2bAv rigged discovery ONLY while marking them deferred this frame so
        //   lockstep compaction strips any Step-2bAv draws and keeps ONLY their complete 2D impostor.
        // - For hasPendingBatch avatars (belt-and-suspenders), keep them held on their 2D impostor AND
        //   call markAvatarDeferredThisFrame() — NEVER overwrite impRec.wasImpostorMode = true!
        for (std::size_t di = 1u; di < sRoFrameAvatarDecisions.size(); ++di)
        {
            auto& dec = sRoFrameAvatarDecisions[di];
            if (dec.isSelf || dec.isJellyDoll || dec.isInvisible || dec.isCloudUnready ||
                dec.avLocalId == 0u || (dec.avatarp && dec.avatarp->isControlAvatar()))
            {
                continue;
            }
            const auto phase = asyncPackerStep2b.transitionPhase(
                dec.avLocalId, sRiggedBindArenaGeneration, frameNum);
            if (phase == firedodo_rigged_async_pack::ImpostorTransitionPhase::PendingDiscovery &&
                dec.suppress3DInMainView &&
                ((dec.emitImpostorBillboard && dec.hasValidGpuImpostor) ||
                 (dec.useAnimatedProxy && dec.proxyDiscoveryHold)))
            {
                dec.suppress3DInMainView = false;
                asyncPackerStep2b.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                continue;
            }
            if (!dec.suppress3DInMainView &&
                (dec.hasValidGpuImpostor || dec.hasReadyAnimatedProxy) &&
                firedodo_rigged_async_pack::RiggedAsyncPacker::instance().hasPendingBatch(
                    dec.avLocalId, sRiggedBindArenaGeneration, frameNum))
            {
                if (hasPreviousMainAvatarMesh(dec, frameNum))
                {
                    noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-pack-pending");
                    dec.suppress3DInMainView = true;
                    dec.ditherCoverage3D = 0u;
                    asyncPackerStep2b.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                    continue;
                }
                if (dec.hasReadyAnimatedProxy)
                {
                    noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-pack-pending");
                    dec.useAnimatedProxy = true;
                    dec.proxyDiscoveryHold = false;
                    dec.proxyCrossfadeActive = false;
                    dec.suppress3DInMainView = true;
                    dec.emitImpostorBillboard = false;
                    dec.ditherCoverage3D = 0u;
                    dec.ditherCoverageImpostor = 0u;
                    resetAvatarProxyCrossfadeState(dec.uuidLo, dec.uuidHi, 0u);
                    asyncPackerStep2b.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                    continue;
                }
                CrowdAvatarImpostorRecord& impRec = sCrowdImpostorTracker.findOrCreate(dec.uuidLo, dec.uuidHi);
                if (impRec.activeSlot < kFiredodoAvatarImpostorMaxSlots &&
                    impRec.activeEpoch != 0u &&
                    firedodoQueryD3D12AvatarImpostorSlotValid(impRec.activeSlot, impRec.activeEpoch))
                {
                    noteAvatarRepresentationReason(static_cast<U32>(di), frameNum, "rig-pack-pending");
                    dec.impostorAtlasSlot = impRec.activeSlot;
                    dec.impostorAtlasEpoch = impRec.activeEpoch;
                    dec.suppress3DInMainView = true;
                    dec.emitImpostorBillboard = true;
                    dec.ditherCoverage3D = 0u;
                    dec.ditherCoverageImpostor = 255u;
                    asyncPackerStep2b.markAvatarDeferredThisFrame(dec.avLocalId, frameNum);
                }
            }
        }
    }

    if ((frameNum & 63u) == 0u || sFastRiggedMapDraws.size() > 32768u)
    {
        for (auto itRm = sFastRiggedMapDraws.begin(); itRm != sFastRiggedMapDraws.end();)
        {
            if (itRm->second.riggedBindArenaGen != sRiggedBindArenaGeneration ||
                frameNum < itRm->second.lastUsedFrame ||
                (frameNum - itRm->second.lastUsedFrame) > 120u)
            {
                itRm = sFastRiggedMapDraws.erase(itRm);
            }
            else
            {
                ++itRm;
            }
        }
    }
    struct FastRiggedMapSkipEntry
    {
        const LLVertexBuffer* vb = nullptr;
        uint64_t vboSerial = 0u;
        uint32_t vboEpoch = 0u;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        U32 passType = 0u;
        const void* gltfMat = nullptr;
        const LLViewerTexture* primTex = nullptr;
        U64 primTexKey = 0u;
        U32 commitSerial = 0u;
        U32 expireFrame = 0u;
        bool waitForPrimTexResident = false;
    };
    static thread_local std::unordered_map<const LLDrawInfo*, FastRiggedMapSkipEntry> sFastRiggedMapSkipDraws;
    static thread_local std::unordered_map<const LLDrawInfo*, firedodo_step2a_cache::RiggedMapDropBackoffEntry>
        sFastRiggedMapDropBackoff;
    static thread_local std::uint64_t sLastFastRiggedSkipArenaGen = 0u;
    static thread_local std::uint64_t sLastFastRiggedDropArenaGen = 0u;
    static thread_local std::uint64_t sLastFastRiggedDropEraseEpoch = 0u;
    if (sLastFastRiggedSkipArenaGen != sRiggedBindArenaGeneration)
    {
        sFastRiggedMapSkipDraws.clear();
        sLastFastRiggedSkipArenaGen = sRiggedBindArenaGeneration;
    }
    if (sLastFastRiggedDropArenaGen != sRiggedBindArenaGeneration ||
        sLastFastRiggedDropEraseEpoch != sRiggedSliceEraseEpoch)
    {
        sFastRiggedMapDropBackoff.clear();
        sLastFastRiggedDropArenaGen = sRiggedBindArenaGeneration;
        sLastFastRiggedDropEraseEpoch = sRiggedSliceEraseEpoch;
    }
    if ((frameNum & 63u) == 0u || sFastRiggedMapSkipDraws.size() > 16384u)
    {
        for (auto itSk = sFastRiggedMapSkipDraws.begin(); itSk != sFastRiggedMapSkipDraws.end();)
        {
            if (frameNum >= itSk->second.expireFrame || frameNum + 120u < itSk->second.expireFrame)
            {
                itSk = sFastRiggedMapSkipDraws.erase(itSk);
            }
            else
            {
                ++itSk;
            }
        }
    }
    if ((frameNum & 63u) == 0u || sFastRiggedMapDropBackoff.size() > 4096u)
    {
        for (auto itBk = sFastRiggedMapDropBackoff.begin(); itBk != sFastRiggedMapDropBackoff.end();)
        {
            if (frameNum >= itBk->second.retryFrame || frameNum + 60u < itBk->second.retryFrame)
            {
                itBk = sFastRiggedMapDropBackoff.erase(itBk);
            }
            else
            {
                ++itBk;
            }
        }
    }
    struct RiggedMapMissBreakdown
    {
        U32 hits = 0u;
        U32 skipHits = 0u;
        U32 dropBackoffHits = 0u;
        U32 missGate = 0u;
        U32 missUncached = 0u;
        U32 missKey = 0u;
        U32 missMat = 0u;
        U32 missPal = 0u;
        U32 missSlice = 0u;
        U32 missBounds = 0u;
        U32 missTex = 0u;
        U32 missPromo = 0u;
        U32 capSubGt8 = 0u;
        U32 capNoArena = 0u;
        U32 capUnready = 0u;
        U32 capDrop = 0u;
        U32 capOther = 0u;
    } mapMissStats{}, selfMapMissStats{};
    const U32 curMapTexCommitSerial =
        nativeCutoverState().worldTexCommitSerialAtomic.load(std::memory_order_acquire);
    const std::uint64_t curMapLiveGltfEpoch = liveGltfMatMutationEpoch();
    bool mapRebuiltTexKeyTable = false;
    const LLVOAvatar* lastMapTouchedAv = nullptr;
    U32 lastMapTouchedAvId = 0u;
    static thread_local FiredodoFlatStampSet<std::uint16_t, 512u> sRiggedMapTouchedAvDecSet;
    static thread_local std::vector<std::uint16_t> sRiggedMapTouchedAvDecList;
    sRiggedMapTouchedAvDecSet.clear();
    sRiggedMapTouchedAvDecList.clear();
    auto noteRiggedMapTouchedAvDec = [&](std::uint16_t ownerDecIdx) noexcept {
        if (ownerDecIdx != 0u &&
            ownerDecIdx < sRoFrameAvatarDecisions.size() &&
            !sRiggedMapTouchedAvDecSet.contains(ownerDecIdx))
        {
            sRiggedMapTouchedAvDecSet.insert(ownerDecIdx);
            sRiggedMapTouchedAvDecList.push_back(ownerDecIdx);
        }
    };
    const std::array<float, 16> riggedMapWorldMatCamRel{
        1.0f, 0.0f, 0.0f, -camOriginArr[0],
        0.0f, 1.0f, 0.0f, -camOriginArr[1],
        0.0f, 0.0f, 1.0f, -camOriginArr[2],
        0.0f, 0.0f, 0.0f,  1.0f};
    const bool mapHasHiddenIntervals = !hiddenVbIntervalNodes.empty();
    const bool mapHasGlowIntervals = !glowVbIntervalNodes.empty();
    auto computeMapHiddenVbHash = [&](const LLVertexBuffer* vbChk, U32 vS, U32 vE) noexcept -> std::uint64_t {
        if (!mapHasHiddenIntervals || !vbChk) return 0u;
        const S32* headPtr = hiddenVbIntervalHeads.findPtr(vbChk);
        if (!headPtr) return 0u;
        bool anyOverlap = false;
        std::uint64_t hv = 14695981039346656037ULL;
        for (S32 idx = *headPtr;
             idx >= 0;
             idx = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& hiv = hiddenVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (vS <= hiv.vEnd && vE >= hiv.vStart)
            {
                anyOverlap = true;
                hv = (hv ^ static_cast<std::uint64_t>(hiv.vStart)) * 1099511628211ULL;
                hv = (hv ^ static_cast<std::uint64_t>(hiv.vEnd)) * 1099511628211ULL;
            }
        }
        return anyOverlap ? hv : 0u;
    };
    auto doesMapGlowOverlap = [&](const LLVertexBuffer* vbChk, U32 vS, U32 vE) noexcept -> bool {
        if (!mapHasGlowIntervals || !vbChk) return false;
        const S32* headPtr = glowVbIntervalHeads.findPtr(vbChk);
        for (S32 idx = headPtr ? *headPtr : -1;
             idx >= 0;
             idx = glowVbIntervalNodes[static_cast<std::size_t>(idx)].nextIdx)
        {
            const auto& iv = glowVbIntervalNodes[static_cast<std::size_t>(idx)];
            if (vS <= iv.vEnd && vE >= iv.vStart) return true;
        }
        return false;
    };
    auto rebuildMapWorldTexKeyToSlotBudgeted = [&](
        const firedodo_d3d12_cutover::FiredodoD3D12NativeCutoverState& st,
        U32 maxRebuildsPerFrame) noexcept {
        const U32 curSerial = st.worldTexCommitSerialAtomic.load(std::memory_order_acquire);
        if (sRoWorldTexKeyToSlot.initialized && sRoWorldTexKeyToSlot.builtCommitSerial == curSerial)
        {
            return;
        }
        static thread_local U32 sMapBudgetFrame = 0xFFFFFFFFu;
        static thread_local U32 sMapRebuildsInFrame = 0u;
        if (sMapBudgetFrame != frameNum)
        {
            sMapBudgetFrame = frameNum;
            sMapRebuildsInFrame = 0u;
        }
        if (sRoWorldTexKeyToSlot.initialized && sMapRebuildsInFrame >= maxRebuildsPerFrame)
        {
            return;
        }
        ++sMapRebuildsInFrame;
        sRoWorldTexKeyToSlot.rebuildIfNeeded(st);
    };
    // Round 143: Micro-cache last (avatar, skinInfo) -> FrameAvatarSkinPaletteEntry* across
    // consecutive rigged-map draws (sFrameAvatarSkinPaletteCache is a fixed-size per-frame array
    // so entry pointers remain stable for the entire frame).
    const LLVOAvatar* lastMapPalAv = nullptr;
    const LLMeshSkinInfo* lastMapPalSkin = nullptr;
    FrameAvatarSkinPaletteEntry* lastMapPalEntry = nullptr;
    auto tryReplayOrCaptureRiggedMapDraw = [&](
        LLDrawInfo* rInfo,
        U32 passType,
        U32 passDrawMode,
        U32 poolType,
        std::uint16_t ownerDecIdx) -> bool {
        if (sBakeRedirect.active ||
            showDebugAlpha ||
            tracedPbrFace != nullptr ||
            !rInfo ||
            !rInfo->mVertexBuffer.notNull() ||
            !rInfo->mSkinInfo.notNull() ||
            rInfo->mTextureMatrix != nullptr ||
            rInfo->mTextureList.size() > 8u ||
            rInfo->mEnd < rInfo->mStart ||
            rInfo->mCount < 3u)
        {
            return false;
        }
        LLVOAvatar* effAv = rInfo->mAvatar.get();
        if (!effAv && ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
        {
            effAv = sRoFrameAvatarDecisions[ownerDecIdx].avatarp;
        }
        if (!effAv || effAv->isDead())
        {
            return false;
        }
        const bool isPendingAsyncTransition =
            ownerDecIdx != 0u &&
            ownerDecIdx < sRoFrameAvatarDecisions.size() &&
            !sRoFrameAvatarDecisions[ownerDecIdx].isSelf &&
            (sRoFrameAvatarDecisions[ownerDecIdx].emitImpostorBillboard ||
             (sRoFrameAvatarDecisions[ownerDecIdx].useAnimatedProxy &&
              sRoFrameAvatarDecisions[ownerDecIdx].proxyDiscoveryHold)) &&
            sRoFrameAvatarDecisions[ownerDecIdx].ditherCoverage3D == 0u;
        if (isPendingAsyncTransition)
        {
            sFastRiggedMapSkipDraws.erase(rInfo);
            return false;
        }
        const bool isSelfMapOwner = effAv->isSelf();
        const LLVertexBuffer* vb = rInfo->mVertexBuffer.get();
        if (failedGltfGroupsProbe != nullptr &&
            rInfo->mGLTFMaterial.notNull() &&
            firedodoIsFailedFetchedGltfMaterial(rInfo->mGLTFMaterial.get()))
        {
            ++mapMissStats.missGate;
            if (isSelfMapOwner) ++selfMapMissStats.missGate;
            return false;
        }
        // Round 49: snapshot per-draw glow-overlap & hidden-interval hash instead of permanently
        // banning rigged draws sharing a VBO with alpha-cuts or glow faces from sFastRiggedMapDraws.
        const std::uint64_t curHiddenHash = computeMapHiddenVbHash(vb, rInfo->mStart, rInfo->mEnd);
        const bool curGlowOverlap = doesMapGlowOverlap(vb, rInfo->mStart, rInfo->mEnd);
        uint64_t liveVbSerial = 0u;
        uint32_t liveVbEpoch = 0u;
        queryVboSerialAndEpochCached(vb, liveVbSerial, liveVbEpoch);
        const LLViewerTexture* curPrimTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mBaseColorTexture.get()
            : (rInfo->mTexture.get()
                   ? rInfo->mTexture.get()
                   : (!rInfo->mTextureList.empty() ? rInfo->mTextureList[0].get() : nullptr));
        // Round 48: sFastRiggedMapDraws and sFastRiggedMapSkipDraws are strictly disjoint (capturing
        // into either erases the other). Probe the ~90% hot hit map FIRST so hits never pay an extra
        // unordered_map miss in sFastRiggedMapSkipDraws (~5,750 wasted hash lookups/frame in clubs).
        const auto itMap = sFastRiggedMapDraws.find(rInfo);
        if (itMap == sFastRiggedMapDraws.end())
        {
            if (!effAv->isSelf())
            {
                auto itSk = sFastRiggedMapSkipDraws.find(rInfo);
                if (itSk != sFastRiggedMapSkipDraws.end())
                {
                    FastRiggedMapSkipEntry& sk = itSk->second;
                    bool skipTexStillUnready = true;
                    if (sk.waitForPrimTexResident && sk.commitSerial != curMapTexCommitSerial)
                    {
                        auto& stSkipChk = nativeCutoverState();
                        U32 foundSkipSlot = sRoWorldTexKeyToSlot.findSrvSlot(stSkipChk, sk.primTexKey, false);
                        if (!firedodoIsWorldTexSrvSlot(foundSkipSlot) && !mapRebuiltTexKeyTable)
                        {
                            rebuildMapWorldTexKeyToSlotBudgeted(stSkipChk, 2u);
                            mapRebuiltTexKeyTable = true;
                            foundSkipSlot = sRoWorldTexKeyToSlot.findSrvSlot(stSkipChk, sk.primTexKey, false);
                        }
                        if (firedodoIsWorldTexSrvSlot(foundSkipSlot))
                        {
                            skipTexStillUnready = false;
                        }
                        else
                        {
                            sk.commitSerial = curMapTexCommitSerial;
                        }
                    }
                    if (frameNum < sk.expireFrame &&
                        skipTexStillUnready &&
                        curHiddenHash == 0u &&
                        !curGlowOverlap &&
                        sk.vb == vb &&
                        sk.vboSerial == liveVbSerial &&
                        sk.vboEpoch == liveVbEpoch &&
                        sk.vStart == rInfo->mStart &&
                        sk.vEnd == rInfo->mEnd &&
                        sk.passType == passType &&
                        sk.gltfMat == rInfo->mGLTFMaterial.get() &&
                        sk.primTex == curPrimTex)
                    {
                        markVbRangeRendered(vb, rInfo->mStart, rInfo->mEnd, 0u);
                        ++mapMissStats.skipHits;
                        return true;
                    }
                    sFastRiggedMapSkipDraws.erase(itSk);
                }
                if (!sFastRiggedMapDropBackoff.empty())
                {
                    auto itBk = sFastRiggedMapDropBackoff.find(rInfo);
                    if (itBk != sFastRiggedMapDropBackoff.end())
                    {
                        if (firedodo_step2a_cache::isRiggedMapDropBackoffActive(
                                itBk->second, frameNum, sRiggedBindArenaGeneration, sRiggedSliceEraseEpoch,
                                vb, rInfo->mStart, rInfo->mEnd))
                        {
                            markVbRangeRendered(vb, rInfo->mStart, rInfo->mEnd, 0u);
                            ++mapMissStats.dropBackoffHits;
                            return true;
                        }
                        sFastRiggedMapDropBackoff.erase(itBk);
                    }
                }
            }
            ++mapMissStats.missUncached;
            if (isSelfMapOwner) ++selfMapMissStats.missUncached;
            return false;
        }
        FastRiggedMapDrawEntry& entry = itMap->second;
        bool texListMatches = (entry.texListCount == static_cast<U32>(rInfo->mTextureList.size()));
        if (texListMatches && entry.texListCount > 1u)
        {
            for (U32 ti = 0u; ti < entry.texListCount; ++ti)
            {
                if (entry.texListPtrs[ti] != rInfo->mTextureList[ti].get())
                {
                    texListMatches = false;
                    break;
                }
            }
        }
        const LLViewerTexture* curNormTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mNormalTexture.get()
            : rInfo->mNormalMap.get();
        const LLViewerTexture* curOrmTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mMetallicRoughnessTexture.get()
            : rInfo->mSpecularMap.get();
        const LLViewerTexture* curEmTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mEmissiveTexture.get()
            : nullptr;
        const LLMeshSkinInfo* liveSkin = rInfo->mSkinInfo.get();
        if (!texListMatches ||
            entry.riggedBindArenaGen != sRiggedBindArenaGeneration ||
            entry.subCount == 0u || entry.subCount > 8u ||
            entry.vb != vb ||
            entry.vboSerial != liveVbSerial ||
            entry.vboEpoch != liveVbEpoch ||
            entry.vStart != rInfo->mStart ||
            entry.vEnd != rInfo->mEnd ||
            entry.iOffset != rInfo->mOffset ||
            entry.iCount != rInfo->mCount ||
            entry.passType != passType ||
            entry.passDrawMode != passDrawMode ||
            entry.poolType != poolType ||
            entry.skinInfo != liveSkin ||
            entry.skinHash != liveSkin->mHash ||
            entry.avatarPtr != effAv ||
            entry.modelMatrix != rInfo->mModelMatrix ||
            entry.gltfMat != rInfo->mGLTFMaterial.get() ||
            entry.legacyMat != rInfo->mMaterial.get() ||
            entry.primTex != curPrimTex ||
            entry.normTex != curNormTex ||
            entry.ormTex != curOrmTex ||
            entry.emTex != curEmTex ||
            entry.bump != rInfo->mBump ||
            entry.shiny != rInfo->mShiny ||
            entry.fullbright != rInfo->mFullbright ||
            entry.hasGlow != rInfo->mHasGlow ||
            entry.blendFuncSrc != static_cast<std::uint8_t>(rInfo->mBlendFuncSrc) ||
            entry.blendFuncDst != static_cast<std::uint8_t>(rInfo->mBlendFuncDst) ||
            entry.alphaMaskCutoff != rInfo->mAlphaMaskCutoff ||
            entry.envIntensity != rInfo->mEnvIntensity ||
            std::memcmp(entry.specColor.mV, rInfo->mSpecColor.mV, sizeof(entry.specColor.mV)) != 0)
        {
            ++mapMissStats.missKey;
            if (isSelfMapOwner) ++selfMapMissStats.missKey;
            return false;
        }
        if (entry.expectedGlowOverlap != curGlowOverlap ||
            entry.expectedHiddenHash != curHiddenHash)
        {
            ++mapMissStats.missGate;
            if (isSelfMapOwner) ++selfMapMissStats.missGate;
            return false;
        }
        const bool canSkipPureGltfMatHash =
            entry.hasMatStateHash &&
            rInfo->mMaterial.isNull() &&
            rInfo->mGLTFMaterial.notNull() &&
            entry.lastGltfMatEpoch == curMapLiveGltfEpoch;
        if (entry.hasMatStateHash && !canSkipPureGltfMatHash)
        {
            const std::uint64_t failedGltfTag =
                (rInfo->mGLTFMaterial.notNull() && firedodoIsFailedFetchedGltfMaterial(rInfo->mGLTFMaterial.get()))
                    ? 0x5A5A5A5A5A5A5A5AULL
                    : 0ULL;
            if ((computeFastDrawMatStateHash(rInfo) ^ failedGltfTag) != entry.gltfStateHash)
            {
                ++mapMissStats.missMat;
                if (isSelfMapOwner) ++selfMapMissStats.missMat;
                return false;
            }
            if (rInfo->mMaterial.isNull() && rInfo->mGLTFMaterial.notNull())
            {
                entry.lastGltfMatEpoch = curMapLiveGltfEpoch;
            }
        }
        FrameAvatarSkinPaletteEntry* palEntry =
            (lastMapPalEntry != nullptr &&
             lastMapPalAv == effAv &&
             lastMapPalSkin == liveSkin &&
             lastMapPalEntry->gen == sFrameAvatarSkinPaletteCache.curGen &&
             lastMapPalEntry->avatarPtr == effAv &&
             lastMapPalEntry->skinInfoPtr == liveSkin &&
             lastMapPalEntry->palettePtr != nullptr &&
             lastMapPalEntry->paletteJointCount > 0u)
                ? lastMapPalEntry
                : resolveFrameAvatarSkinPalette(effAv, liveSkin);
        if (!palEntry || !palEntry->palettePtr || palEntry->paletteJointCount == 0u)
        {
            ++mapMissStats.missPal;
            if (isSelfMapOwner) ++selfMapMissStats.missPal;
            return false;
        }
        lastMapPalAv = effAv;
        lastMapPalSkin = liveSkin;
        lastMapPalEntry = palEntry;
        const U32 effAvLocalId = static_cast<U32>(effAv->getLocalID());
        const bool isSelfAv = effAv->isSelf();
        const bool isPbrMapDraw = (rInfo->mGLTFMaterial.notNull());
        // Round 143: Reuse precomputed decision distSq instead of calling effAv->getPositionAgent()
        // + 3D subtraction 1,400+ times/frame in clubs.
        const float mapReplayDistSq = [&]() noexcept -> float {
            if (ownerDecIdx != 0u &&
                ownerDecIdx < sRoFrameAvatarDecisions.size() &&
                sRoFrameAvatarDecisions[ownerDecIdx].avatarp == effAv)
            {
                const float d2 = sRoFrameAvatarDecisions[ownerDecIdx].distSq;
                if (std::isfinite(d2) && d2 >= 0.0f) return d2;
            }
            const LLVector3 p = effAv->getPositionAgent();
            const float dx = p.mV[0] - camOriginArr[0];
            const float dy = p.mV[1] - camOriginArr[1];
            const float dz = p.mV[2] - camOriginArr[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            return std::isfinite(d2) ? d2 : 0.0f;
        }();
        const std::uint8_t mapReplayOwnerBit = sBakeRedirect.active
            ? firedodo_d3d12_cutover::kWorldTexOwnerBitImpostorBake
            : (isSelfAv
                   ? firedodo_d3d12_cutover::kWorldTexOwnerBitSelfAvatar
                   : firedodo_d3d12_cutover::kWorldTexOwnerBitOtherAvatar);
        const U32 mapReplayGoalDim = firedodo_d3d12_cutover::firedodoComputeFastReplayAvatarGoalDim(
            isSelfAv, sBakeRedirect.active, mapReplayDistSq);
        auto& stMapReplayDemand = nativeCutoverState();
        const bool pollMapShrunkUpgrade = (((frameNum + effAvLocalId) & 31u) == 0u);
        // Round 28: generated avatar LODs (see GeneratedLodReplay).
        const GeneratedLodReplay genLod(effAv, effAvLocalId, ownerDecIdx, frameNum, sBakeRedirect.active);
        auto verifyOrRelocateMapSlot = [&](U32& slot, U64 expectedKey, bool isNorm) noexcept -> bool {
            if (firedodoIsWorldTexSrvSlot(slot) && !cachedWorldTextureSlotMatchesKey(slot, expectedKey, isNorm))
            {
                if (expectedKey == 0u) return false;
                auto& stMapReloc = nativeCutoverState();
                U32 relocated = sRoWorldTexKeyToSlot.findSrvSlot(stMapReloc, expectedKey, isNorm);
                if (!firedodoIsWorldTexSrvSlot(relocated) && !mapRebuiltTexKeyTable)
                {
                    rebuildMapWorldTexKeyToSlotBudgeted(stMapReloc, 2u);
                    mapRebuiltTexKeyTable = true;
                    relocated = sRoWorldTexKeyToSlot.findSrvSlot(stMapReloc, expectedKey, isNorm);
                }
                if (!firedodoIsWorldTexSrvSlot(relocated)) return false;
                slot = relocated;
            }
            return true;
        };
        const bool texCommitChanged = (curMapTexCommitSerial != entry.lastTexCheckCommitSerial);
        for (U32 si = 0u; si < entry.subCount; ++si)
        {
            CachedRiggedSubDrawTemplate& subTpl = entry.subs[si];
            D3D12CachedRiggedSlice* rSlicePtr =
                (subTpl.cachedSlicePtr != nullptr && subTpl.cachedSliceEraseEpoch == sRiggedSliceEraseEpoch)
                    ? subTpl.cachedSlicePtr
                    : nullptr;
            if (!rSlicePtr)
            {
                auto itSl = sRiggedSliceCache.find(subTpl.riggedSliceKey);
                if (itSl != sRiggedSliceCache.end())
                {
                    rSlicePtr = &itSl->second;
                    subTpl.cachedSlicePtr = rSlicePtr;
                    subTpl.cachedSliceEraseEpoch = sRiggedSliceEraseEpoch;
                }
            }
            if (!rSlicePtr)
            {
                ++mapMissStats.missSlice;
                if (isSelfMapOwner) ++selfMapMissStats.missSlice;
                return false;
            }
            D3D12CachedRiggedSlice& rSlice = *rSlicePtr;
            D3D12NativeMeshDrawItem& tpl = subTpl.fastTemplateDraw;
            if (!rSlice.hasValidBounds)
            {
                ++mapMissStats.missBounds;
                if (isSelfMapOwner) ++selfMapMissStats.missBounds;
                return false;
            }
            if (rSlice.riggedArenaGeneration != sRiggedBindArenaGeneration ||
                rSlice.skinnedArenaGeneration != sRiggedBindArenaGeneration ||
                rSlice.persistentSkinnedVertCount != rSlice.vCount ||
                rSlice.emittedIndexCount != subTpl.capturedSliceEmittedIndexCount ||
                rSlice.hiddenVertsHash != curHiddenHash ||
                static_cast<std::uint64_t>(subTpl.firstIndexInSlice) + tpl.indexCount > rSlice.emittedIndexCount ||
                (rSlice.riggedArenaFirstIdx + subTpl.firstIndexInSlice) != tpl.firstIndex ||
                genLod.needsHarvest(rSlice))
            {
                ++mapMissStats.missSlice;
                if (isSelfMapOwner) ++selfMapMissStats.missSlice;
                return false;
            }
            if (!verifyOrRelocateMapSlot(tpl.textureSlot, subTpl.expectedPrimKey, false) ||
                !verifyOrRelocateMapSlot(tpl.normalTextureSlot, subTpl.expectedNormKey, true) ||
                !verifyOrRelocateMapSlot(tpl.ormTextureSlot, subTpl.expectedOrmKey, false) ||
                !verifyOrRelocateMapSlot(tpl.emissiveTextureSlot, subTpl.expectedEmKey, false))
            {
                ++mapMissStats.missTex;
                if (isSelfMapOwner) ++selfMapMissStats.missTex;
                return false;
            }
            if (texCommitChanged || pollMapShrunkUpgrade)
            {
                auto needsMapShrunkUpgrade = [&](U32 slot, U32 observedExt) noexcept -> bool {
                    if (!firedodoIsWorldTexSrvSlot(slot) || observedExt <= 64u) return false;
                    const U32 curExt = readWorldTexSlotSrcExtent(slot);
                    const U32 wantExt = std::min<U32>(observedExt, mapReplayGoalDim);
                    return curExt > 0u && curExt < wantExt;
                };
                if (needsMapShrunkUpgrade(tpl.textureSlot, subTpl.observedPrimExtent) ||
                    needsMapShrunkUpgrade(tpl.normalTextureSlot, subTpl.observedNormExtent) ||
                    needsMapShrunkUpgrade(tpl.ormTextureSlot, subTpl.observedOrmExtent) ||
                    needsMapShrunkUpgrade(tpl.emissiveTextureSlot, subTpl.observedEmExtent))
                {
                    ++mapMissStats.missPromo;
                    if (isSelfMapOwner) ++selfMapMissStats.missPromo;
                    return false;
                }
            }
            if (!subTpl.allTexAtFullRes && texCommitChanged)
            {
                const U32 curPrimExt = readWorldTexSlotSrcExtent(tpl.textureSlot);
                const U32 curNormExt = readWorldTexSlotSrcExtent(tpl.normalTextureSlot);
                const U32 curOrmExt = readWorldTexSlotSrcExtent(tpl.ormTextureSlot);
                const U32 curEmExt = readWorldTexSlotSrcExtent(tpl.emissiveTextureSlot);
                if ((curPrimExt > subTpl.observedPrimExtent && subTpl.observedPrimExtent < 128u) ||
                    (curNormExt > subTpl.observedNormExtent && subTpl.observedNormExtent < 64u) ||
                    (curOrmExt > subTpl.observedOrmExtent && subTpl.observedOrmExtent < 64u) ||
                    (curEmExt > subTpl.observedEmExtent && subTpl.observedEmExtent < 64u))
                {
                    ++mapMissStats.missPromo;
                    if (isSelfMapOwner) ++selfMapMissStats.missPromo;
                    return false;
                }
                const LLViewerTexture* subPrimTex =
                    (entry.texListCount > 1u && entry.subTexListIdx[si] < entry.texListCount)
                        ? entry.texListPtrs[entry.subTexListIdx[si]]
                        : curPrimTex;
                if (!firedodoIsWorldTexSrvSlot(tpl.textureSlot))
                {
                    if (entry.texListCount > 1u)
                    {
                        auto& stMapCheck = nativeCutoverState();
                        for (U32 ti = 0u; ti < entry.texListCount; ++ti)
                        {
                            const LLViewerTexture* listTex = entry.texListPtrs[ti];
                            if (!listTex) continue;
                            const U64 listTexKey = worldTextureKeyForTex(listTex);
                            if (listTexKey == 0u) continue;
                            U32 foundListSlot = sRoWorldTexKeyToSlot.findSrvSlot(stMapCheck, listTexKey, false);
                            if (!firedodoIsWorldTexSrvSlot(foundListSlot) && !mapRebuiltTexKeyTable)
                            {
                                rebuildMapWorldTexKeyToSlotBudgeted(stMapCheck, 2u);
                                mapRebuiltTexKeyTable = true;
                                foundListSlot = sRoWorldTexKeyToSlot.findSrvSlot(stMapCheck, listTexKey, false);
                            }
                            if (firedodoIsWorldTexSrvSlot(foundListSlot))
                            {
                                ++mapMissStats.missPromo;
                                if (isSelfMapOwner) ++selfMapMissStats.missPromo;
                                return false;
                            }
                        }
                    }
                    else if (curPrimTex != nullptr && worldTextureKeyForTex(curPrimTex) != 0u)
                    {
                        auto& stMapCheck = nativeCutoverState();
                        const U64 primTexKey = worldTextureKeyForTex(curPrimTex);
                        U32 foundPrimSlot = sRoWorldTexKeyToSlot.findSrvSlot(stMapCheck, primTexKey, false);
                        if (!firedodoIsWorldTexSrvSlot(foundPrimSlot) && !mapRebuiltTexKeyTable)
                        {
                            rebuildMapWorldTexKeyToSlotBudgeted(stMapCheck, 2u);
                            mapRebuiltTexKeyTable = true;
                            foundPrimSlot = sRoWorldTexKeyToSlot.findSrvSlot(stMapCheck, primTexKey, false);
                        }
                        if (firedodoIsWorldTexSrvSlot(foundPrimSlot))
                        {
                            ++mapMissStats.missPromo;
                            if (isSelfMapOwner) ++selfMapMissStats.missPromo;
                            return false;
                        }
                    }
                }
                if (curPrimExt > subTpl.observedPrimExtent) subTpl.observedPrimExtent = curPrimExt;
                if (curNormExt > subTpl.observedNormExtent) subTpl.observedNormExtent = curNormExt;
                if (curOrmExt > subTpl.observedOrmExtent) subTpl.observedOrmExtent = curOrmExt;
                if (curEmExt > subTpl.observedEmExtent) subTpl.observedEmExtent = curEmExt;
                subTpl.allTexAtFullRes =
                    (entry.texListCount <= 1u || entry.subTexListIdx[si] < entry.texListCount) &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.textureSlot, subPrimTex, isPbrMapDraw) &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.normalTextureSlot, curNormTex, isPbrMapDraw) &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.ormTextureSlot, curOrmTex, isPbrMapDraw) &&
                    isRiggedTemplateTexSlotAtFullRes(tpl.emissiveTextureSlot, curEmTex, isPbrMapDraw);
            }
        }
        if (texCommitChanged)
        {
            entry.lastTexCheckCommitSerial = curMapTexCommitSerial;
        }
        entry.lastUsedFrame = frameNum;

        if (isSelfAv)
        {
            if (entry.texListCount > 1u)
            {
                for (U32 ti = 0u; ti < entry.texListCount; ++ti)
                {
                    noteAndBoostSelfAvatarTex(const_cast<LLViewerTexture*>(entry.texListPtrs[ti]));
                }
            }
            else
            {
                noteAndBoostSelfAvatarTex(const_cast<LLViewerTexture*>(curPrimTex));
            }
            noteAndBoostSelfAvatarTex(const_cast<LLViewerTexture*>(curNormTex));
            noteAndBoostSelfAvatarTex(const_cast<LLViewerTexture*>(curOrmTex));
            noteAndBoostSelfAvatarTex(const_cast<LLViewerTexture*>(curEmTex));
        }

        const bool hasDec = (ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size());
        const U32 crowdRankVal = hasDec ? sRoFrameAvatarDecisions[ownerDecIdx].crowdRank : 0u;
        // Round 28c: the owner's skin cadence from the crowd prepass (see drawinfo batch). Without a
        // decision: full rate, as before.
        const U32 effSkinCadence = (hasDec && !isSelfAv) ? sRoFrameAvatarDecisions[ownerDecIdx].skinCadence : 1u;
        const U32 avatarStagger = hasDec
            ? sRoFrameAvatarDecisions[ownerDecIdx].skinStagger
            : firedodo_d3d12_avatar_skin_cadence::avatarStagger(reinterpret_cast<std::uintptr_t>(effAv), effAvLocalId);
        const bool allowPoseRefreshThisFrame =
            firedodo_d3d12_avatar_skin_cadence::refreshesThisFrame(effSkinCadence, frameNum, avatarStagger);
        const bool allowPrevVelocityPalette = effSkinCadence <= 1u;
        const bool crowdRankSuppressShadow =
            hasDec && !isSelfAv && sActive3DCrowdCountThisFrame >= 8u && crowdRankVal >= 6u;

        const LLMatrix4a* skinPalPtr = palEntry->palettePtr;
        const U32 skinPalCount = palEntry->paletteJointCount;
        std::uint64_t fullPalHash = palEntry->palettePoseHash;
        if (fullPalHash == 0u)
        {
            fullPalHash = 14695981039346656037ULL;
            for (U32 bi = 0u; bi < skinPalCount; ++bi)
            {
                fullPalHash = hashQuantizedBoneMatrix3x4(fullPalHash, skinPalPtr[bi].getF32ptr());
            }
            if (fullPalHash == 0u) fullPalHash = 1ULL;
        }
        auto refreshMapSliceBoundsAndPose = [&](D3D12CachedRiggedSlice& targetSlice) noexcept -> std::uint64_t {
            if (!allowPoseRefreshThisFrame &&
                targetSlice.hasValidBounds &&
                targetSlice.skinPaletteHash != 0u &&
                targetSlice.lastGpuSkinnedPoseHash != 0u)
            {
                return targetSlice.skinPaletteHash;
            }
            std::uint64_t computedSliceHash = fullPalHash;
            if (fullPalHash != 0u &&
                targetSlice.lastVerifiedFullPalHash == fullPalHash &&
                targetSlice.hasValidBounds &&
                targetSlice.skinPaletteHash != 0u)
            {
                computedSliceHash = targetSlice.skinPaletteHash;
            }
            else if (!targetSlice.jointBindBoxes.empty())
            {
                std::uint64_t wh = 14695981039346656037ULL;
                const std::uint32_t* preHashes =
                    (palEntry->jointQuantHashCount > 0u) ? palEntry->jointQuantHashes32.data() : nullptr;
                const U32 preHashCount = preHashes ? palEntry->jointQuantHashCount : 0u;
                for (const auto& jb : targetSlice.jointBindBoxes)
                {
                    if (jb.jointIdx < skinPalCount)
                    {
                        const U32 jIdx = jb.jointIdx;
                        wh = (wh ^ static_cast<std::uint64_t>(jIdx)) * 1099511628211ULL;
                        if (jIdx < preHashCount)
                        {
                            wh = (wh ^ static_cast<std::uint64_t>(preHashes[jIdx])) * 1099511628211ULL;
                        }
                        else
                        {
                            wh = hashQuantizedBoneMatrix3x4(wh, skinPalPtr[jIdx].getF32ptr());
                        }
                    }
                }
                computedSliceHash = (wh != 0u) ? wh : 1ULL;
                targetSlice.lastVerifiedFullPalHash = fullPalHash;
            }
            else
            {
                targetSlice.lastVerifiedFullPalHash = fullPalHash;
            }
            if (allowPoseRefreshThisFrame && targetSlice.skinPaletteHash != computedSliceHash)
            {
                float minWx = 1e30f, minWy = 1e30f, minWz = 1e30f;
                float maxWx = -1e30f, maxWy = -1e30f, maxWz = -1e30f;
                for (const auto& jb : targetSlice.jointBindBoxes)
                {
                    const U32 jIdx = std::min<U32>(jb.jointIdx, skinPalCount - 1u);
                    const F32* m = skinPalPtr[jIdx].getF32ptr();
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
                if (minWx <= maxWx && minWy <= maxWy && minWz <= maxWz)
                {
                    const float refCx = 0.5f * (minWx + maxWx);
                    const float refCy = 0.5f * (minWy + maxWy);
                    const float refCz = 0.5f * (minWz + maxWz);
                    if (palEntry->hasJointWorldBBox)
                    {
                        unionRiggedEnvelopePoint(
                            palEntry->jointWorldMin[0], palEntry->jointWorldMin[1], palEntry->jointWorldMin[2],
                            refCx, refCy, refCz, 144.0f, 0.0f, 0.0f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                        unionRiggedEnvelopePoint(
                            palEntry->jointWorldMax[0], palEntry->jointWorldMax[1], palEntry->jointWorldMax[2],
                            refCx, refCy, refCz, 144.0f, 0.0f, 0.0f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                    }
                    if (palEntry->hasPelvisWorld)
                    {
                        unionRiggedEnvelopePoint(
                            palEntry->pelvisWorld[0], palEntry->pelvisWorld[1], palEntry->pelvisWorld[2],
                            refCx, refCy, refCz, 144.0f, 0.20f, 0.25f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                    }
                    if (palEntry->hasRootWorld)
                    {
                        unionRiggedEnvelopePoint(
                            palEntry->rootWorld[0], palEntry->rootWorld[1], palEntry->rootWorld[2],
                            refCx, refCy, refCz, 144.0f, 0.20f, 0.25f, minWx, minWy, minWz, maxWx, maxWy, maxWz);
                    }
                    targetSlice.hasValidBounds = finalizeConservativeRiggedAabb(
                        minWx, minWy, minWz, maxWx, maxWy, maxWz, targetSlice.worldCenter, targetSlice.worldHalfExtents);
                }
                targetSlice.skinPaletteHash = computedSliceHash;
                targetSlice.lastSkinFrame = frameNum;
            }
            return computedSliceHash;
        };

        D3D12CachedRiggedSlice* lastSlice = nullptr;
        U32 lastOutBaseV = 0u;
        U32 directEmittedCount = 0u;
        for (U32 si = 0u; si < entry.subCount; ++si)
        {
            const CachedRiggedSubDrawTemplate& subTpl = entry.subs[si];
            D3D12CachedRiggedSlice& rSlice = *(subTpl.cachedSlicePtr);
            const auto& tpl = subTpl.fastTemplateDraw;
            rSlice.lastUsedFrame = frameNum;
            if (subTpl.riggedSliceKey != 0u)
            {
                rSlice.lastLive3DFrame = frameNum;
            }
            touchWorldTexSlotFrame(tpl.textureSlot);
            firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                stMapReplayDemand, tpl.textureSlot, mapReplayOwnerBit, mapReplayGoalDim);
            if (subTpl.expectedPrimKey != 0u) harvestedTextureKeys.note(tpl.textureSlot, subTpl.expectedPrimKey);
            if (tpl.normalTextureSlot != 0u)
            {
                touchWorldTexSlotFrame(tpl.normalTextureSlot);
                firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                    stMapReplayDemand, tpl.normalTextureSlot, mapReplayOwnerBit, mapReplayGoalDim);
                if (subTpl.expectedNormKey != 0u) harvestedTextureKeys.note(tpl.normalTextureSlot, subTpl.expectedNormKey);
            }
            if (tpl.ormTextureSlot != 0u)
            {
                touchWorldTexSlotFrame(tpl.ormTextureSlot);
                firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                    stMapReplayDemand, tpl.ormTextureSlot, mapReplayOwnerBit, mapReplayGoalDim);
                if (subTpl.expectedOrmKey != 0u) harvestedTextureKeys.note(tpl.ormTextureSlot, subTpl.expectedOrmKey);
            }
            if (tpl.emissiveTextureSlot != 0u)
            {
                touchWorldTexSlotFrame(tpl.emissiveTextureSlot);
                firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                    stMapReplayDemand, tpl.emissiveTextureSlot, mapReplayOwnerBit, mapReplayGoalDim);
                if (subTpl.expectedEmKey != 0u) harvestedTextureKeys.note(tpl.emissiveTextureSlot, subTpl.expectedEmKey);
            }

            U32 outSkinnedBaseVert = lastOutBaseV;
            if (&rSlice != lastSlice)
            {
                const std::uint64_t slicePalHash = refreshMapSliceBoundsAndPose(rSlice);
                outSkinnedBaseVert = dispatchOrReuseGpuSkinnedSlice(
                    rSlice,
                    rSlice.vCount,
                    allowPoseRefreshThisFrame,
                    allowPrevVelocityPalette,
                    slicePalHash,
                    fullPalHash,
                    palEntry,
                    skinPalPtr,
                    skinPalCount,
                    effAv,
                    liveSkin,
                    liveSkin->mHash,
                    (tpl.drawId != 0u) ? tpl.drawId : effAvLocalId);
                lastSlice = &rSlice;
                lastOutBaseV = outSkinnedBaseVert;
                genLod.noteReplayed(rSlice, subTpl.riggedSliceKey);
            }

            const bool noShad = crowdRankSuppressShadow ||
                (rSlice.geomMaxHalfExtent > 0.0f && rSlice.geomMaxHalfExtent < 0.09f);
            const S32 emittedBaseV = static_cast<S32>(outSkinnedBaseVert);
            if (tpl.pipelineKind != 2u && !tpl.hasTexMatrix2x3)
            {
                firedodo_d3d12_gpu_scene::FiredodoCpuDrawPersistentMeta rMeta{};
                rMeta.isStaticPersistable = false;
                rMeta.hasExactWorldTranslation = true;
                stagedPersistentMeta.emplace_back(rMeta);
                sPendingExactWorldTransValid = false;
                sPendingMultiLodSliceKey = 0u;
                sPendingVolObjKey64 = 0u;
                mergedDraws.emplace_back(tpl);
                mergedDrawVelocityKeys.push_back(0u);
                D3D12NativeMeshDrawItem& draw = mergedDraws.back();
                draw.baseVertex = emittedBaseV;
                draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                draw.hasLocalCenter = rSlice.hasValidBounds;
                draw.localCenter = rSlice.worldCenter;
                draw.worldHalfExtents = rSlice.worldHalfExtents;
                draw.worldMatrixCamRel = riggedMapWorldMatCamRel;
                draw.riggedAvatarId = effAvLocalId;
                draw.materialFlags = (draw.materialFlags | 128u) & ~kSceneRiggedNoShadowFlag;
                if (noShad) draw.materialFlags |= kSceneRiggedNoShadowFlag;
                draw.isDynamicShadowCaster = true;
                draw.hideInMainCameraView = activeHarvestHideInMainCameraView;
                std::uint16_t mapDitherDecIdx = activeHarvestAvatarDecIdx;
                if (mapDitherDecIdx == 0u && effAvLocalId != 0u)
                {
                    mapDitherDecIdx = sRoFrameAttachmentOwners.findByAvatarLocalId(effAvLocalId);
                }
                draw.ditherCoverage255 =
                    (mapDitherDecIdx > 0u && mapDitherDecIdx < sRoFrameAvatarDecisions.size())
                        ? sRoFrameAvatarDecisions[mapDitherDecIdx].ditherCoverage3D
                        : 255u;
                draw.invertBayerDither = 0u;
                const bool hasMapDec = (mapDitherDecIdx > 0u && mapDitherDecIdx < sRoFrameAvatarDecisions.size());
                draw.ownerBodyIsBaked = hasMapDec && sRoFrameAvatarDecisions[mapDitherDecIdx].bodyIsBaked;
                if (hasMapDec && draw.isEyeCorneaOverlayCandidate)
                {
                    sRoFrameAvatarDecisions[mapDitherDecIdx].observedEyeCorneaOverlayThisFrame = true;
                }
                draw.ownerHasEyeCorneaOverlay = hasMapDec &&
                    (sRoFrameAvatarDecisions[mapDitherDecIdx].hasEyeCorneaOverlay ||
                     sRoFrameAvatarDecisions[mapDitherDecIdx].observedEyeCorneaOverlayThisFrame);
                if (subTpl.hasRoleUvPair && draw.pipelineKind <= 2u && (draw.materialFlags & 32u) != 0u &&
                    mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                {
                    mergedPbrRoleUvPairs.push_back(subTpl.roleUvPair);
                    draw.pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                }
                ++directEmittedCount;
            }
            else
            {
                D3D12NativeMeshDrawItem draw = tpl;
                draw.baseVertex = emittedBaseV;
                draw.dxrSliceRevision = (rSlice.lastGpuSkinnedPoseHash != 0u) ? rSlice.lastGpuSkinnedPoseHash : 1ull;
                draw.usePreviousSkinnedPosition = rSlice.usePreviousSkinnedPosition;
                draw.hasLocalCenter = rSlice.hasValidBounds;
                draw.localCenter = rSlice.worldCenter;
                draw.worldHalfExtents = rSlice.worldHalfExtents;
                draw.worldMatrixCamRel = riggedMapWorldMatCamRel;
                if (noShad) draw.materialFlags |= kSceneRiggedNoShadowFlag;
                else draw.materialFlags &= ~kSceneRiggedNoShadowFlag;
                if (subTpl.hasRoleUvPair && draw.pipelineKind <= 2u && (draw.materialFlags & 32u) != 0u &&
                    mergedPbrRoleUvPairs.size() < kMaxPbrRoleUvPairs)
                {
                    mergedPbrRoleUvPairs.push_back(subTpl.roleUvPair);
                    draw.pbrRoleUvIndex = static_cast<U32>(mergedPbrRoleUvPairs.size());
                }
                populateRiggedDrawMetadata(draw, effAv, effAvLocalId);
                pushMergedDraw(draw, 0u, false, true);
            }
            ++riggedArenaDrawsEmittedThisFrame;
            if (needEmittedRiggedOutlineSlices)
            {
                sFrameEmittedRiggedSlices.push_back(EmittedRiggedOutlineSlice{
                    vb,
                    rInfo->mStart,
                    rInfo->mOffset,
                    effAvLocalId,
                    emittedBaseV,
                    tpl.firstIndex,
                    tpl.indexCount});
            }
        }
        if (directEmittedCount > 0u && hasDec)
        {
            sRoFrameAvatarDecisions[ownerDecIdx].emitted3DDrawCount += directEmittedCount;
        }
        markVbRangeRendered(vb, rInfo->mStart, rInfo->mEnd, 0u);
        if (effAvLocalId != 0u && effAvLocalId != lastMapTouchedAvId)
        {
            sFrameAdmittedUploadAvatarIds.insert(effAvLocalId);
            lastMapTouchedAvId = effAvLocalId;
        }
        if (effAv != lastMapTouchedAv)
        {
            sAvatarLastLiveRiggedFrame.set(effAv, frameNum);
            lastMapTouchedAv = effAv;
        }
        ++mapMissStats.hits;
        if (isSelfMapOwner) ++selfMapMissStats.hits;
        return true;
    };
    auto tryCaptureRiggedMapDraw = [&](
        LLDrawInfo* rInfo,
        U32 passType,
        U32 passDrawMode,
        U32 poolType,
        std::uint16_t ownerDecIdx,
        std::size_t drawsBefore) {
        if (sBakeRedirect.active ||
            showDebugAlpha ||
            tracedPbrFace != nullptr ||
            !rInfo ||
            !rInfo->mVertexBuffer.notNull() ||
            !rInfo->mSkinInfo.notNull() ||
            rInfo->mTextureMatrix != nullptr ||
            rInfo->mTextureList.size() > 8u ||
            rInfo->mEnd < rInfo->mStart ||
            rInfo->mCount < 3u)
        {
            return;
        }
        LLVOAvatar* effAv = rInfo->mAvatar.get();
        if (!effAv && ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
        {
            effAv = sRoFrameAvatarDecisions[ownerDecIdx].avatarp;
        }
        if (!effAv || effAv->isDead())
        {
            return;
        }
        const LLVertexBuffer* vb = rInfo->mVertexBuffer.get();
        const LLViewerTexture* curPrimTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mBaseColorTexture.get()
            : (rInfo->mTexture.get()
                   ? rInfo->mTexture.get()
                   : (!rInfo->mTextureList.empty() ? rInfo->mTextureList[0].get() : nullptr));
        if (mergedDraws.size() <= drawsBefore)
        {
            sFastRiggedMapDraws.erase(rInfo);
            // Round 10: Never cache transient arena-exhaustion / upload-budget drops of non-self
            // rigged mesh attachments into a 12-45 frame sFastRiggedMapSkipDraws blackout.
            if (sLastRiggedDrawDroppedByArenaOrBudget)
            {
                ++mapMissStats.capDrop;
                sFastRiggedMapSkipDraws.erase(rInfo);
                if (sLastRiggedDrawDroppedByArenaFull && !effAv->isSelf())
                {
                    sFastRiggedMapDropBackoff[rInfo] = firedodo_step2a_cache::RiggedMapDropBackoffEntry{
                        vb,
                        rInfo->mStart,
                        rInfo->mEnd,
                        firedodo_step2a_cache::computeRiggedMapDropBackoffRetryFrame(
                            frameNum, reinterpret_cast<std::uintptr_t>(rInfo)),
                        sRiggedBindArenaGeneration,
                        sRiggedSliceEraseEpoch};
                }
                else if (!sFastRiggedMapDropBackoff.empty())
                {
                    sFastRiggedMapDropBackoff.erase(rInfo);
                }
                return;
            }
            const std::uint64_t skipHiddenHash = computeMapHiddenVbHash(vb, rInfo->mStart, rInfo->mEnd);
            const bool skipGlowOverlap = doesMapGlowOverlap(vb, rInfo->mStart, rInfo->mEnd);
            // Round 142: Never poison sFastRiggedMapSkipDraws (30-45f blackout) for avatars in
            // suppression, Animated Proxy discovery/fallback, or active RiggedAsyncPacker deferral.
            const bool ownerInTransientSkipState =
                (ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size()) &&
                (sRoFrameAvatarDecisions[ownerDecIdx].suppress3DInMainView ||
                 sRoFrameAvatarDecisions[ownerDecIdx].useAnimatedProxy ||
                 sRoFrameAvatarDecisions[ownerDecIdx].proxyDiscoveryHold ||
                 sRoFrameAvatarDecisions[ownerDecIdx].emitImpostorBillboard ||
                 sRoFrameAvatarDecisions[ownerDecIdx].deferredAsyncRigUpload);
            if (!effAv->isSelf() &&
                !ownerInTransientSkipState &&
                skipHiddenHash == 0u &&
                !skipGlowOverlap &&
                isVbRangeRendered(vb, rInfo->mStart, rInfo->mEnd))
            {
                FastRiggedMapSkipEntry sk{};
                sk.vb = vb;
                queryVboSerialAndEpochCached(vb, sk.vboSerial, sk.vboEpoch);
                sk.vStart = rInfo->mStart;
                sk.vEnd = rInfo->mEnd;
                sk.passType = passType;
                sk.gltfMat = rInfo->mGLTFMaterial.get();
                sk.primTex = curPrimTex;
                sk.commitSerial = curMapTexCommitSerial;
                if (curPrimTex != nullptr)
                {
                    const LLUUID& tid = curPrimTex->getID();
                    if (tid != IMG_INVISIBLE &&
                        tid != IMG_DEFAULT &&
                        tid != IMG_WHITE &&
                        tid != IMG_DEFAULT_AVATAR)
                    {
                        const U64 pKey = worldTextureKeyForTex(curPrimTex);
                        if (pKey != 0u)
                        {
                            const U32 curSlot = sRoWorldTexKeyToSlot.findSrvSlot(nativeCutoverState(), pKey, false);
                            if (!firedodoIsWorldTexSrvSlot(curSlot))
                            {
                                sk.primTexKey = pKey;
                                sk.waitForPrimTexResident = true;
                            }
                        }
                    }
                }
                const U32 ttlBase = sk.waitForPrimTexResident ? 12u : 30u;
                sk.expireFrame = frameNum + ttlBase + (static_cast<U32>(reinterpret_cast<std::uintptr_t>(rInfo) >> 4u) & 15u);
                sFastRiggedMapSkipDraws[rInfo] = sk;
            }
            return;
        }
        sFastRiggedMapSkipDraws.erase(rInfo);
        if (!sFastRiggedMapDropBackoff.empty())
        {
            sFastRiggedMapDropBackoff.erase(rInfo);
        }
        const std::size_t emittedCount = mergedDraws.size() - drawsBefore;
        if (emittedCount == 0u || emittedCount > 8u)
        {
            if (emittedCount > 8u) ++mapMissStats.capSubGt8;
            return;
        }
        if (failedGltfGroupsProbe != nullptr &&
            rInfo->mGLTFMaterial.notNull() &&
            firedodoIsFailedFetchedGltfMaterial(rInfo->mGLTFMaterial.get()))
        {
            ++mapMissStats.capOther;
            return;
        }
        const std::uint64_t capHiddenHash = computeMapHiddenVbHash(vb, rInfo->mStart, rInfo->mEnd);
        const bool capGlowOverlap = doesMapGlowOverlap(vb, rInfo->mStart, rInfo->mEnd);
        const LLViewerTexture* curNormTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mNormalTexture.get()
            : rInfo->mNormalMap.get();
        const LLViewerTexture* curOrmTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mMetallicRoughnessTexture.get()
            : rInfo->mSpecularMap.get();
        const LLViewerTexture* curEmTex = rInfo->mGLTFMaterial.notNull()
            ? rInfo->mGLTFMaterial->mEmissiveTexture.get()
            : nullptr;
        const bool isPbrMapDraw = (rInfo->mGLTFMaterial.notNull());
        FastRiggedMapDrawEntry cap{};
        cap.vb = vb;
        queryVboSerialAndEpochCached(vb, cap.vboSerial, cap.vboEpoch);
        cap.vStart = rInfo->mStart;
        cap.vEnd = rInfo->mEnd;
        cap.iOffset = rInfo->mOffset;
        cap.iCount = rInfo->mCount;
        cap.passType = passType;
        cap.passDrawMode = passDrawMode;
        cap.poolType = poolType;
        cap.skinInfo = rInfo->mSkinInfo.get();
        cap.skinHash = rInfo->mSkinInfo->mHash;
        cap.avatarPtr = effAv;
        cap.modelMatrix = rInfo->mModelMatrix;
        cap.gltfMat = rInfo->mGLTFMaterial.get();
        cap.legacyMat = rInfo->mMaterial.get();
        cap.primTex = curPrimTex;
        cap.normTex = curNormTex;
        cap.ormTex = curOrmTex;
        cap.emTex = curEmTex;
        cap.bump = rInfo->mBump;
        cap.shiny = rInfo->mShiny;
        cap.blendFuncSrc = static_cast<std::uint8_t>(rInfo->mBlendFuncSrc);
        cap.blendFuncDst = static_cast<std::uint8_t>(rInfo->mBlendFuncDst);
        cap.alphaMaskCutoff = rInfo->mAlphaMaskCutoff;
        cap.envIntensity = rInfo->mEnvIntensity;
        cap.specColor = rInfo->mSpecColor;
        cap.fullbright = rInfo->mFullbright;
        cap.hasGlow = rInfo->mHasGlow;
        cap.expectedGlowOverlap = capGlowOverlap;
        cap.expectedHiddenHash = capHiddenHash;
        cap.lastGltfMatEpoch = (rInfo->mMaterial.isNull() && rInfo->mGLTFMaterial.notNull())
            ? curMapLiveGltfEpoch
            : 0u;
        const std::uint64_t capFailedGltfTag =
            (rInfo->mGLTFMaterial.notNull() && firedodoIsFailedFetchedGltfMaterial(rInfo->mGLTFMaterial.get()))
                ? 0x5A5A5A5A5A5A5A5AULL
                : 0ULL;
        cap.hasMatStateHash = (rInfo->mGLTFMaterial.notNull() || rInfo->mMaterial.notNull());
        cap.gltfStateHash = cap.hasMatStateHash ? (computeFastDrawMatStateHash(rInfo) ^ capFailedGltfTag) : 0u;
        cap.riggedBindArenaGen = sRiggedBindArenaGeneration;
        cap.lastUsedFrame = frameNum;
        cap.lastTexCheckCommitSerial = curMapTexCommitSerial;
        cap.subCount = static_cast<U32>(emittedCount);
        cap.texListCount = static_cast<U32>(rInfo->mTextureList.size());
        std::array<U64, 8u> texListKeys{};
        for (U32 ti = 0u; ti < cap.texListCount && ti < 8u; ++ti)
        {
            cap.texListPtrs[ti] = rInfo->mTextureList[ti].get();
            texListKeys[ti] = cap.texListPtrs[ti] ? worldTextureKeyForTex(cap.texListPtrs[ti]) : 0u;
        }
        auto isUnreadyFallbackRealMapTex = [&](const LLViewerTexture* tex, U32 slot) noexcept -> bool {
            if (!tex ||
                tex->getID().isNull() ||
                tex->getID() == IMG_DEFAULT ||
                tex->getID() == IMG_WHITE ||
                tex->getID() == IMG_DEFAULT_AVATAR ||
                tex->getID() == IMG_INVISIBLE ||
                worldTextureKeyForTex(tex) == 0u)
            {
                return false;
            }
            if (tex->getType() == LLViewerTexture::FETCHED_TEXTURE ||
                tex->getType() == LLViewerTexture::LOD_TEXTURE)
            {
                if (static_cast<const LLViewerFetchedTexture*>(tex)->isMissingAsset())
                {
                    return false;
                }
            }
            else
            {
                return false;
            }
            return !firedodoIsWorldTexSrvSlot(slot);
        };
        for (std::size_t si = 0u; si < emittedCount; ++si)
        {
            const D3D12NativeMeshDrawItem& emitted = mergedDraws[drawsBefore + si];
            if ((emitted.materialFlags & kFiredodoGpuSkinnedArenaFlag) == 0u ||
                emitted.dxrSliceSourceVbo == 0u ||
                emitted.hasTexMatrix2x3)
            {
                ++mapMissStats.capNoArena;
                return;
            }
            auto itSl = sRiggedSliceCache.find(emitted.dxrSliceSourceVbo);
            if (itSl == sRiggedSliceCache.end())
            {
                ++mapMissStats.capNoArena;
                return;
            }
            const D3D12CachedRiggedSlice& sliceRef = itSl->second;
            if (!sliceRef.hasValidBounds ||
                sliceRef.riggedArenaGeneration != sRiggedBindArenaGeneration ||
                sliceRef.skinnedArenaGeneration != sRiggedBindArenaGeneration ||
                sliceRef.persistentSkinnedVertCount != sliceRef.vCount ||
                sliceRef.hiddenVertsHash != capHiddenHash ||
                emitted.firstIndex < sliceRef.riggedArenaFirstIdx ||
                static_cast<std::uint64_t>(emitted.firstIndex - sliceRef.riggedArenaFirstIdx) + emitted.indexCount >
                    sliceRef.emittedIndexCount)
            {
                ++mapMissStats.capNoArena;
                return;
            }
            // Never trap opaque or alpha rigged draws (especially evicted animesh/avatar surfaces)
            // on a non-world fallback slot in sFastRiggedMapDraws, because fast-replay skips
            // resolveWorldTextureSrvSlot() and would leave the surface grey forever if the initial
            // frame hit a warm-load or cold-resolve budget cap.
            bool primFallbackUnready = sliceRef.usedUnreadyTexFallback;
            if (!primFallbackUnready)
            {
                if (cap.texListCount > 1u)
                {
                    if (!firedodoIsWorldTexSrvSlot(emitted.textureSlot))
                    {
                        auto& stMapCap = nativeCutoverState();
                        for (U32 ti = 0u; ti < cap.texListCount && ti < 8u; ++ti)
                        {
                            if (isUnreadyFallbackRealMapTex(cap.texListPtrs[ti], emitted.textureSlot) &&
                                texListKeys[ti] != 0u &&
                                !firedodoIsWorldTexSrvSlot(
                                    sRoWorldTexKeyToSlot.findSrvSlot(stMapCap, texListKeys[ti], false)))
                            {
                                primFallbackUnready = true;
                                break;
                            }
                        }
                    }
                }
                else
                {
                    primFallbackUnready = isUnreadyFallbackRealMapTex(curPrimTex, emitted.textureSlot);
                }
            }
            const bool secFallbackUnready =
                isUnreadyFallbackRealMapTex(curNormTex, emitted.normalTextureSlot) ||
                isUnreadyFallbackRealMapTex(curOrmTex, emitted.ormTextureSlot) ||
                isUnreadyFallbackRealMapTex(curEmTex, emitted.emissiveTextureSlot);
            if (primFallbackUnready || secFallbackUnready)
            {
                sFastRiggedMapDraws.erase(rInfo);
                ++mapMissStats.capUnready;
                return;
            }
            CachedRiggedSubDrawTemplate& subTpl = cap.subs[si];
            subTpl = CachedRiggedSubDrawTemplate{};
            subTpl.fastTemplateDraw = emitted;
            subTpl.fastTemplateDraw.pbrRoleUvIndex = 0u;
            subTpl.fastTemplateDraw.opaqueMapOrder = 0u;
            subTpl.fastTemplateDraw.isPlanarMirrorReceiver = false;
            subTpl.fastTemplateDraw.hideInMainCameraView = false;
            subTpl.fastTemplateDraw.materialFlags &= ~kMatFlagPlanarMirrorReceiver;
            if (emitted.pbrRoleUvIndex != 0u && emitted.pbrRoleUvIndex <= mergedPbrRoleUvPairs.size())
            {
                subTpl.hasRoleUvPair = true;
                subTpl.roleUvPair = mergedPbrRoleUvPairs[emitted.pbrRoleUvIndex - 1u];
            }
            subTpl.expectedPrimKey = captureRiggedSlotExpectedKey(emitted.textureSlot);
            subTpl.expectedNormKey = captureRiggedSlotExpectedKey(emitted.normalTextureSlot);
            subTpl.expectedOrmKey = captureRiggedSlotExpectedKey(emitted.ormTextureSlot);
            subTpl.expectedEmKey = captureRiggedSlotExpectedKey(emitted.emissiveTextureSlot);
            if ((firedodoIsWorldTexSrvSlot(emitted.textureSlot) && subTpl.expectedPrimKey == 0u) ||
                (firedodoIsWorldTexSrvSlot(emitted.normalTextureSlot) && subTpl.expectedNormKey == 0u) ||
                (firedodoIsWorldTexSrvSlot(emitted.ormTextureSlot) && subTpl.expectedOrmKey == 0u) ||
                (firedodoIsWorldTexSrvSlot(emitted.emissiveTextureSlot) && subTpl.expectedEmKey == 0u))
            {
                ++mapMissStats.capOther;
                return;
            }
            subTpl.riggedSliceKey = emitted.dxrSliceSourceVbo;
            subTpl.cachedSlicePtr = &itSl->second;
            subTpl.cachedSliceEraseEpoch = sRiggedSliceEraseEpoch;
            subTpl.firstIndexInSlice = emitted.firstIndex - sliceRef.riggedArenaFirstIdx;
            subTpl.capturedSliceEmittedIndexCount = sliceRef.emittedIndexCount;
            subTpl.observedPrimExtent = readWorldTexSlotSrcExtent(emitted.textureSlot);
            subTpl.observedNormExtent = readWorldTexSlotSrcExtent(emitted.normalTextureSlot);
            subTpl.observedOrmExtent = readWorldTexSlotSrcExtent(emitted.ormTextureSlot);
            subTpl.observedEmExtent = readWorldTexSlotSrcExtent(emitted.emissiveTextureSlot);
            std::uint8_t matchedTexIdx = 0xFFu;
            if (cap.texListCount > 1u && subTpl.expectedPrimKey != 0u)
            {
                for (U32 ti = 0u; ti < cap.texListCount && ti < 8u; ++ti)
                {
                    if (texListKeys[ti] == subTpl.expectedPrimKey)
                    {
                        matchedTexIdx = static_cast<std::uint8_t>(ti);
                        break;
                    }
                }
            }
            cap.subTexListIdx[si] = matchedTexIdx;
            const LLViewerTexture* subPrimTex =
                (cap.texListCount > 1u && matchedTexIdx < cap.texListCount)
                    ? cap.texListPtrs[matchedTexIdx]
                    : curPrimTex;
            subTpl.allTexAtFullRes =
                !sliceRef.usedUnreadyTexFallback &&
                (cap.texListCount <= 1u || matchedTexIdx < cap.texListCount) &&
                isRiggedTemplateTexSlotAtFullRes(emitted.textureSlot, subPrimTex, isPbrMapDraw) &&
                isRiggedTemplateTexSlotAtFullRes(emitted.normalTextureSlot, curNormTex, isPbrMapDraw) &&
                isRiggedTemplateTexSlotAtFullRes(emitted.ormTextureSlot, curOrmTex, isPbrMapDraw) &&
                isRiggedTemplateTexSlotAtFullRes(emitted.emissiveTextureSlot, curEmTex, isPbrMapDraw);
        }
        sFastRiggedMapDraws[rInfo] = cap;
    };

    auto emitRiggedMapPassDraw = [&](LLDrawInfo* rInfo, U32 passType, U32 passDrawMode, std::uint16_t ownerDecIdx, bool captureAppends) {
        if (!rInfo) return;
        float ownerDistSq = -1.0f;
        const bool savedRigMapHideInMainView = activeHarvestHideInMainCameraView;
        struct ScopedRigMapHideInMainViewReset
        {
            bool& flag;
            bool prev;
            ~ScopedRigMapHideInMainViewReset() noexcept { flag = prev; }
        } scopedRigMapHideReset{activeHarvestHideInMainCameraView, savedRigMapHideInMainView};
        if (ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
        {
            const auto& dec = sRoFrameAvatarDecisions[ownerDecIdx];
            ownerDistSq = dec.distSq;
            if (!dec.isSelf && dec.isBakingImpostorThisFrame && !dec.isInvisible && !dec.isJellyDoll && !dec.isCloudUnready)
            {
                sRoFrameAvatarBakeReplays[ownerDecIdx].push_back(
                    BakedStep2aReplayDraw{rInfo, passType, passDrawMode, 0u, true});
            }
            const bool isHiddenSelfRigDraw =
                dec.isSelf && !sBakeRedirect.active && isSelfDrawInfoHiddenInMouselook(rInfo, 0u);
            if ((!dec.isSelf && (dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready || dec.suppress3DInMainView)) ||
                (isHiddenSelfRigDraw && !retainMouselookHiddenSelfDraws))
            {
                if (rInfo->mVertexBuffer.notNull())
                {
                    markVbRangeRendered(rInfo->mVertexBuffer.get(), rInfo->mStart, rInfo->mEnd);
                }
                return;
            }
            if (isHiddenSelfRigDraw)
            {
                activeHarvestHideInMainCameraView = true;
            }
        }
        activeHarvestPassType = passType;
        activeHarvestAvatarDecIdx = ownerDecIdx;
        const auto firstDraw = mergedDraws.size();
        if (!tryReplayOrCaptureRiggedMapDraw(rInfo, passType, passDrawMode, 0u, ownerDecIdx))
        {
            sLastRiggedDrawDroppedByArenaOrBudget = false;
            sLastRiggedDrawDroppedByArenaFull = false;
            appendDrawInfoBatch(rInfo, true, passDrawMode, nullptr, nullptr, 0u, 0u, ownerDistSq, passType);
            tryCaptureRiggedMapDraw(rInfo, passType, passDrawMode, 0u, ownerDecIdx, firstDraw);
        }
        if (captureAppends) noteWorldInputAppends(passType, rInfo, firstDraw);
        noteHarvestedRiggedOwner(rInfo);
        noteRiggedMapTouchedAvDec(ownerDecIdx);
        activeHarvestAvatarDecIdx = 0u;
    };
    if (fuseRiggedMapPasses)
    {
        for (const QueuedRiggedMapDraw& qd : sQueuedRiggedMapDraws)
        {
            emitRiggedMapPassDraw(qd.info, qd.passType, qd.passDrawMode, qd.ownerDecIdx, false);
        }
        activeHarvestPassType = 0u;
    }
    else
    {
        for (U32 passType : kRiggedHarvestPassTypes)
        {
            const U32 passDrawMode = classifyPassDrawMode(passType);
            const bool captureAppends =
                getClassicInputProof(LLCullResult::worldClassicInputIndexForPass(passType));
            visitRiggedInput(passType, WorldClassicInputStage::Emission, [&](LLDrawInfo* rInfo) {
                if (!rInfo) return;
                const std::uint16_t ownerDecIdx = sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(rInfo, 0u, 0u);
                emitRiggedMapPassDraw(rInfo, passType, passDrawMode, ownerDecIdx, captureAppends);
            });
            activeHarvestPassType = 0u;
        }
    }

    const auto riggedEmissionGroups = riggedAlphaGroupsFor(RiggedAlphaConsumer::Emission);
    for (LLSpatialGroup* group : riggedEmissionGroups)
    {
        if (!group || group->isDead()) continue;
        noteRiggedAlphaLiveGroup(RiggedAlphaConsumer::Emission);
        auto invRiggedIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_INVISIBLE_RIGGED);
        if (invRiggedIt != group->mDrawMap.end())
        {
            for (const auto& invInfo : invRiggedIt->second)
            {
                if (invInfo.notNull() && invInfo->mVertexBuffer.notNull())
                {
                    markVbRangeRendered(invInfo->mVertexBuffer.get(), invInfo->mStart, invInfo->mEnd);
                }
            }
        }
        auto alphaRiggedIt = group->mDrawMap.find(LLRenderPass::PASS_ALPHA_RIGGED);
        if (alphaRiggedIt == group->mDrawMap.end()) continue;
        for (const auto& infoPtr : alphaRiggedIt->second)
        {
            LLDrawInfo* rInfo = infoPtr.get();
            if (!rInfo) continue;
            const std::uint16_t ownerDecIdx = sRoFrameAttachmentOwners.resolveDrawInfoOwnerDecisionIdx(rInfo, 0u, 0u);
            float ownerDistSq = -1.0f;
            const bool savedAlphaRigHideInMainView = activeHarvestHideInMainCameraView;
            struct ScopedAlphaRigHideInMainViewReset
            {
                bool& flag;
                bool prev;
                ~ScopedAlphaRigHideInMainViewReset() noexcept { flag = prev; }
            } scopedAlphaRigHideReset{activeHarvestHideInMainCameraView, savedAlphaRigHideInMainView};
            if (ownerDecIdx != 0u && ownerDecIdx < sRoFrameAvatarDecisions.size())
            {
                const auto& dec = sRoFrameAvatarDecisions[ownerDecIdx];
                ownerDistSq = dec.distSq;
                if (!dec.isSelf && dec.isBakingImpostorThisFrame && !dec.isInvisible && !dec.isJellyDoll && !dec.isCloudUnready)
                {
                    sRoFrameAvatarBakeReplays[ownerDecIdx].push_back(
                        BakedStep2aReplayDraw{rInfo, LLRenderPass::PASS_ALPHA_RIGGED, 2u, LLDrawPool::POOL_ALPHA, true});
                }
                const bool isHiddenSelfAlphaRigDraw =
                    dec.isSelf && !sBakeRedirect.active && isSelfDrawInfoHiddenInMouselook(rInfo, 0u);
                if ((!dec.isSelf && (dec.isInvisible || dec.isJellyDoll || dec.isCloudUnready || dec.suppress3DInMainView)) ||
                    (isHiddenSelfAlphaRigDraw && !retainMouselookHiddenSelfDraws))
                {
                    if (rInfo->mVertexBuffer.notNull())
                    {
                        markVbRangeRendered(rInfo->mVertexBuffer.get(), rInfo->mStart, rInfo->mEnd);
                    }
                    continue;
                }
                if (isHiddenSelfAlphaRigDraw)
                {
                    activeHarvestHideInMainCameraView = true;
                }
            }
            activeHarvestAvatarDecIdx = ownerDecIdx;
            const auto drawsBefore = mergedDraws.size();
            if (!tryReplayOrCaptureRiggedMapDraw(rInfo, LLRenderPass::PASS_ALPHA_RIGGED, 2u, LLDrawPool::POOL_ALPHA, ownerDecIdx))
            {
                sLastRiggedDrawDroppedByArenaOrBudget = false;
                sLastRiggedDrawDroppedByArenaFull = false;
                appendDrawInfoBatch(rInfo, true, 2u, nullptr, nullptr, LLDrawPool::POOL_ALPHA, 0u, ownerDistSq);
                tryCaptureRiggedMapDraw(rInfo, LLRenderPass::PASS_ALPHA_RIGGED, 2u, LLDrawPool::POOL_ALPHA, ownerDecIdx, drawsBefore);
            }
            if (riggedAlphaProof && mergedDraws.size() > drawsBefore)
            {
                riggedAlphaProof->riggedEmittedDraws += mergedDraws.size() - drawsBefore;
                worldAlphaInputResult->recordWorldRiggedAlphaEmittedDraw(frameNum, rInfo);
            }
            noteHarvestedRiggedOwner(rInfo);
            noteRiggedMapTouchedAvDec(ownerDecIdx);
            activeHarvestAvatarDecIdx = 0u;
        }
    }

    if (riggedAlphaProof)
    {
        firedodoRecordWorldAlphaInputConsumption(*worldAlphaInputResult, frameNum, riggedEmissionGroups,
            riggedAlphaProof->riggedStageLiveGroups[static_cast<std::size_t>(RiggedAlphaConsumer::Emission)],
            WorldAlphaKind::Rigged);
    }

    const auto tRiggedMapEmitEnd = clubNow();
    U32 mapMarkedAttPrims = 0u;
    U32 mapFullyMarkedAvatars = 0u;
    if (!sBakeRedirect.active && !showDebugAlpha && tracedPbrFace == nullptr && !sRiggedMapTouchedAvDecList.empty())
    {
        auto& ownerPrimSummaries = crowdTls.ownerAvatarPrimVbSummaries;
        const auto& ownerPrimSummaryComplete = crowdTls.ownerAvatarPrimSummaryComplete;
        const LLVertexBuffer* lastChkVb = nullptr;
        std::uint64_t lastChkSer = 0u;
        std::uint32_t lastChkEp = 0u;
        for (const std::uint16_t decIdx : sRiggedMapTouchedAvDecList)
        {
            if (decIdx == 0u || decIdx >= sRoFrameAvatarDecisions.size() || decIdx >= ownerPrimSummaries.size())
            {
                continue;
            }
            auto& dec = sRoFrameAvatarDecisions[decIdx];
            if ((dec.isSelf && selfInMouselookMainView) || dec.isBakingImpostorThisFrame)
            {
                continue;
            }
            auto& primSummaries = ownerPrimSummaries[decIdx];
            // Round 147: Non-mouselook self avatar has no first-person hidden attachment points, so
            // it can also qualify for allAttachmentsMarkedRendered once every prim summary is covered.
            bool allPrimsHandled =
                !(dec.isSelf && selfInMouselookMainView) &&
                decIdx < ownerPrimSummaryComplete.size() &&
                ownerPrimSummaryComplete[decIdx] != 0u &&
                !primSummaries.empty();
            for (auto& s : primSummaries)
            {
                if (s.objKey64 != 0u && isObjKey64Rendered(s.objKey64))
                {
                    continue;
                }
                if (!s.obj || s.obj->isDead() || !s.drawable ||
                    s.obj->mDrawable.get() != s.drawable || s.drawable->isDead())
                {
                    allPrimsHandled = false;
                    continue;
                }
                if (s.drawable->isState(LLDrawable::FORCE_INVISIBLE))
                {
                    continue;
                }
                if (s.objKey64 == 0u)
                {
                    allPrimsHandled = false;
                    continue;
                }
                // Round 51/147:
                // - (singleVb == nullptr && minVStart == 0u && maxVEnd == 1u): provably zero-geometry /
                //   null-VBO-only helper prim at faceBindingStamp (adding a face or assigning any VBO
                //   bumps ownerFaceBindingStamp). Mark rendered in O(1) without clearing allPrimsHandled.
                // - (singleVb == nullptr && minVStart == UINT32_MAX): known multi-VB prim at stamp;
                //   skip re-scanning faces every frame while leaving allPrimsHandled=false conservatively.
                const U64 curBindingStamp = s.drawable->getOwnerFaceBindingStamp();
                if (s.singleVb == nullptr && s.minVStart == 0u && s.maxVEnd == 1u && curBindingStamp == s.faceBindingStamp)
                {
                    markObjKey64Rendered(s.objKey64);
                    ++mapMarkedAttPrims;
                    continue;
                }
                if (s.singleVb == nullptr && s.minVStart == UINT32_MAX && curBindingStamp == s.faceBindingStamp)
                {
                    allPrimsHandled = false;
                    continue;
                }
                bool summaryValid =
                    (s.singleVb != nullptr) &&
                    (curBindingStamp == s.faceBindingStamp);
                if (summaryValid)
                {
                    if (s.singleVb != lastChkVb)
                    {
                        lastChkVb = s.singleVb;
                        queryVboSerialAndEpochCached(lastChkVb, lastChkSer, lastChkEp);
                    }
                    summaryValid = (lastChkSer == s.vboSerial && lastChkEp == s.vboEpoch);
                }
                if (!summaryValid)
                {
                    // Lazily refresh this prim's single-VBO span after a VBO re-batch or face-binding update.
                    const LLVertexBuffer* newVb = nullptr;
                    U32 newMin = UINT32_MAX;
                    U32 newMax = 0u;
                    bool multiVb = false;
                    bool anyNonNullVbFace = false;
                    for (const LLFace* f : s.drawable->getFaces())
                    {
                        if (!f) continue;
                        const U32 fPool = f->getPoolType();
                        if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                            fPool == LLDrawPool::POOL_WATER ||
                            fPool == LLDrawPool::POOL_WL_SKY)
                        {
                            continue;
                        }
                        const LLVertexBuffer* fVb = f->getVertexBuffer();
                        if (fVb != nullptr)
                        {
                            anyNonNullVbFace = true;
                        }
                        if (!f->hasGeometry()) continue;
                        const U32 fVCount = f->getGeomCount();
                        if (!fVb || fVCount < 3u || f->getIndicesCount() < 3u)
                        {
                            continue;
                        }
                        const U32 fStart = f->getGeomStart();
                        const U32 fEnd = fStart + fVCount - 1u;
                        if (newVb == nullptr)
                        {
                            newVb = fVb;
                            newMin = fStart;
                            newMax = fEnd;
                        }
                        else if (newVb == fVb)
                        {
                            if (fStart < newMin) newMin = fStart;
                            if (fEnd > newMax) newMax = fEnd;
                        }
                        else
                        {
                            multiVb = true;
                            break;
                        }
                    }
                    s.faceBindingStamp = s.drawable->getOwnerFaceBindingStamp();
                    if (!multiVb && newVb != nullptr && newMin <= newMax)
                    {
                        s.singleVb = newVb;
                        s.minVStart = newMin;
                        s.maxVEnd = newMax;
                        if (newVb != lastChkVb)
                        {
                            lastChkVb = newVb;
                            queryVboSerialAndEpochCached(lastChkVb, lastChkSer, lastChkEp);
                        }
                        s.vboSerial = lastChkSer;
                        s.vboEpoch = lastChkEp;
                        summaryValid = true;
                    }
                    else if (!multiVb && newVb == nullptr && !anyNonNullVbFace)
                    {
                        s.singleVb = nullptr;
                        s.minVStart = 0u;
                        s.maxVEnd = 1u;
                        s.vboSerial = 0u;
                        s.vboEpoch = 0u;
                        markObjKey64Rendered(s.objKey64);
                        ++mapMarkedAttPrims;
                        continue;
                    }
                    else
                    {
                        s.singleVb = nullptr;
                        s.minVStart = UINT32_MAX;
                        s.maxVEnd = 0u;
                        s.vboSerial = 0u;
                        s.vboEpoch = 0u;
                    }
                }
                if (summaryValid && isVbRangeRendered(s.singleVb, s.minVStart, s.maxVEnd))
                {
                    markObjKey64Rendered(s.objKey64);
                    ++mapMarkedAttPrims;
                }
                else
                {
                    allPrimsHandled = false;
                }
            }
            if (allPrimsHandled)
            {
                dec.allAttachmentsMarkedRendered = true;
                ++mapFullyMarkedAvatars;
            }
        }
    }
    if (!sStep2bAvHarvestedAttOwners.empty() && !sBakeRedirect.active)
    {
        for (const Step2bAvHarvestedAttOwnerEntry& entry : sStep2bAvHarvestedAttOwners)
        {
            if (entry.objKey64 != 0u && isObjKey64Rendered(entry.objKey64))
            {
                continue;
            }
            LLViewerObject* attObj = entry.directObj;
            if (!attObj)
            {
                attObj = gObjectList.findObject(entry.attUuid);
            }
            if (!attObj || attObj->isDead() || attObj->mDrawable.isNull() || attObj->mDrawable->isDead())
            {
                continue;
            }
            const std::uint64_t attObjKey64 = (entry.objKey64 != 0u) ? entry.objKey64 : makeObjKey64(attObj);
            if (attObjKey64 == 0u || isObjKey64Rendered(attObjKey64))
            {
                continue;
            }
            LLDrawable* attDrw = attObj->mDrawable.get();
            const S32 nf = attDrw->getNumFaces();
            bool allFacesRendered = (nf > 0);
            for (S32 fi = 0; fi < nf; ++fi)
            {
                LLFace* f = attDrw->getFace(fi);
                if (!f || !f->hasGeometry()) continue;
                const U32 fPool = f->getPoolType();
                if (fPool == LLDrawPool::POOL_ALPHA_PRE_WATER ||
                    fPool == LLDrawPool::POOL_WATER ||
                    fPool == LLDrawPool::POOL_WL_SKY ||
                    isFaceIntentionallyHidden(attObj, f, fi))
                {
                    continue;
                }
                LLVertexBuffer* fVb = f->getVertexBuffer();
                if (!fVb || f->getGeomCount() == 0u ||
                    !isVbRangeRendered(fVb, f->getGeomStart(), f->getGeomStart() + f->getGeomCount() - 1u))
                {
                    allFacesRendered = false;
                    break;
                }
            }
            if (allFacesRendered)
            {
                markObjKey64Rendered(attObjKey64);
            }
        }
    }
    tRiggedMapEnd = clubNow();
    sSelfRiggedMapStatsFrame = frameNum;
    sSelfRiggedMapStats = {
        selfMapMissStats.hits,
        selfMapMissStats.missGate,
        selfMapMissStats.missUncached,
        selfMapMissStats.missKey,
        selfMapMissStats.missMat,
        selfMapMissStats.missPal,
        selfMapMissStats.missSlice,
        selfMapMissStats.missBounds,
        selfMapMissStats.missTex,
        selfMapMissStats.missPromo};
    if (!gHeadlessClient && sRoFrameAvatarDecisions.size() > 8u)
    {
        const U32 mapMissTotal =
            mapMissStats.missGate + mapMissStats.missUncached + mapMissStats.missKey +
            mapMissStats.missMat + mapMissStats.missPal + mapMissStats.missSlice +
            mapMissStats.missBounds + mapMissStats.missTex + mapMissStats.missPromo;
        static U32 sLastMapMissLogFrame = 0u;
        if (mapMissTotal >= 20u &&
            (sLastMapMissLogFrame == 0u || frameNum >= sLastMapMissLogFrame + 180u))
        {
            sLastMapMissLogFrame = frameNum;
            const double mapPalMs =
                std::chrono::duration<double, std::milli>(tRiggedMapPalEnd - tStep2aEnd).count();
            const double mapEmitMs =
                std::chrono::duration<double, std::milli>(tRiggedMapEmitEnd - tRiggedMapPalEnd).count();
            const double mapOwnMs =
                std::chrono::duration<double, std::milli>(tRiggedMapEnd - tRiggedMapEmitEnd).count();
            LL_INFOS("Firedodo")
                << "[D3D12RiggedMapMiss] fr=" << frameNum
                << " hits=" << mapMissStats.hits
                << " skipHits=" << mapMissStats.skipHits
                << " missTot=" << mapMissTotal
                << " (gate=" << mapMissStats.missGate
                << ",unc=" << mapMissStats.missUncached
                << ",key=" << mapMissStats.missKey
                << ",mat=" << mapMissStats.missMat
                << ",pal=" << mapMissStats.missPal
                << ",slc=" << mapMissStats.missSlice
                << ",bnd=" << mapMissStats.missBounds
                << ",tex=" << mapMissStats.missTex
                << ",pro=" << mapMissStats.missPromo << ")"
                << " mapSub(pal=" << mapPalMs
                << ",emit=" << mapEmitMs
                << ",own=" << mapOwnMs
                << ",marked=" << mapMarkedAttPrims
                << ",fullAv=" << mapFullyMarkedAvatars
                << ",cache=" << sFastRiggedMapDraws.size()
                << ",skipCache=" << sFastRiggedMapSkipDraws.size() << ")"
                << " capRej(subGt8=" << mapMissStats.capSubGt8
                << ",noArn=" << mapMissStats.capNoArena
                << ",unr=" << mapMissStats.capUnready
                << ",drop=" << mapMissStats.capDrop
                << ",dropBk=" << mapMissStats.dropBackoffHits
                << ",oth=" << mapMissStats.capOther << ")"
                << LL_ENDL;
        }
    }
    }
} // namespace firedodo_d3d12_scene
