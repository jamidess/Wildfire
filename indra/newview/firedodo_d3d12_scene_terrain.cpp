// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_terrain.cpp
 * @brief Multi-region 3D terrain heightfield & water-span harvest pass (M4b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_terrain_internal.h"
#include "firedodo_d3d12_scene_material_and_trace_internal.h"
#include "llagent.h"
#include "llfetchedgltfmaterial.h"
#include "llgltfmateriallist.h"
#include "llsurface.h"
#include "llviewercontrol.h"
#include "llviewerregion.h"
#include "llviewertexturelist.h"
#include "llvlcomposition.h"
#include "llworld.h"
#include "pipeline.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace firedodo_d3d12_scene
{
    void firedodoSceneHarvestTerrainAndWaterSpans(
        const SceneTerrainPassInput& in,
        SceneTerrainPassOutput& out)
    {
        using namespace firedodo_d3d12_cutover;
        const auto& camOriginArr = in.camOriginArr;
        const float zFar = in.zFar;
        const U32 frameNum = in.frameNum;
        const std::uint64_t sStaticArenaGeneration = in.staticArenaGeneration;
        const auto& identityCamRelMatrix = in.identityCamRelMatrix;
        auto& mergedVerts = in.mergedVerts;
        auto& mergedIndices = in.mergedIndices;
        U32& staticArenaDrawsEmittedThisFrame = in.staticArenaDrawsEmittedThisFrame;
        float& cameraWaterHeight = in.cameraWaterHeight;
        auto& sFrameRegionWaterEntries = in.frameRegionWaterEntries;
        float& sFrameHomeWaterZ = in.frameHomeWaterZ;
        bool& sFrameCameraInsideWaterExclusion = in.frameCameraInsideWaterExclusion;
        auto& sStaticRegionRenderMatPtrs = in.staticRegionRenderMatPtrs;

        auto allocStaticArenaRawSpan = [&](
            const D3D12NativeSceneVertex* srcVerts, U32 wantVerts,
            const U32* srcIndices, U32 wantIndices,
            S32& outBaseVert, U32& outFirstIdx) -> bool {
            return in.cb.allocStaticArenaRawSpan(
                in.cb.ctx, srcVerts, wantVerts, srcIndices, wantIndices, outBaseVert, outFirstIdx);
        };
        auto retireStaticArenaRawSpan = [&](
            S32 baseVert, U32 vertCount, U32 firstIdx, U32 idxCount, U32 retiredAtFrame) noexcept {
            in.cb.retireStaticArenaRawSpan(
                in.cb.ctx, baseVert, vertCount, firstIdx, idxCount, retiredAtFrame);
        };
        auto cachedWorldTextureSlotMatchesKey = [&](
            U32 slot, U64 expectedKey, bool isNormalRole = false) noexcept -> bool {
            return in.cb.cachedWorldTextureSlotMatchesKey(in.cb.ctx, slot, expectedKey, isNormalRole);
        };
        auto resolveWorldTextureSrvSlot = [&](
            LLViewerTexture* tex,
            U32 fallbackSlot,
            bool isPriorityAvatarTex = false,
            U32 qualityGoalDim = 0u,
            bool isGltfNormal = false,
            bool requiresAlphaChannel = false) -> U32 {
            return in.cb.resolveWorldTextureSrvSlot(
                in.cb.ctx, tex, fallbackSlot, isPriorityAvatarTex,
                qualityGoalDim, isGltfNormal, requiresAlphaChannel);
        };
        auto pushMergedDraw = [&](
            const D3D12NativeMeshDrawItem& srcDraw,
            std::uint64_t velocityKey,
            bool isFoliageCard = false,
            bool alreadySanitized = false) {
            in.cb.pushMergedDraw(in.cb.ctx, srcDraw, velocityKey, isFoliageCard, alreadySanitized);
        };

    // 1. Harvest Multi-Region 3D Terrain Heightfields (Smooth 4-Layer Classic + glTF PBR Splatting) + Water Spans
    if (LLWorld::instanceExists())
    {
        for (LLViewerRegion* reg : LLWorld::getInstance()->getRegionList())
        {
            if (reg)
            {
                reg->updateRenderMatrix();
            }
        }
    }
    LLViewerRegion* region = gAgent.getRegion();
    out.region = region;
    float& waterHeight = out.waterHeight;
    waterHeight = region ? region->getLand().getWaterHeight() : 20.0f;
    std::size_t& staticVertsEmitted = out.staticVertsEmitted;
    staticVertsEmitted = 0u;
    std::size_t& staticIndicesEmitted = out.staticIndicesEmitted;
    staticIndicesEmitted = 0u;

    auto& sActiveRegionWaterSpans = in.activeRegionWaterSpans;
    auto& sFrameTerrainRegions = in.frameTerrainRegions;
    sActiveRegionWaterSpans.clear();
    sFrameTerrainRegions.clear();

    {
        struct CandidateTerrainRegion
        {
            LLViewerRegion* reg = nullptr;
            float distSq2D = 0.0f;
            U64 handle = 0u;
        };
        static thread_local std::vector<CandidateTerrainRegion> sCandidateRegions;
        sCandidateRegions.clear();

        const float maxTerrRegionDist = std::clamp(zFar + 192.0f, 384.0f, 1536.0f);
        const float maxTerrRegionDistSq = maxTerrRegionDist * maxTerrRegionDist;

        auto pushCandidateRegion = [&](LLViewerRegion* r, bool forceHome) {
            if (!r) return;
            for (const auto& existing : sCandidateRegions)
            {
                if (existing.reg == r) return;
            }
            const LLVector3 rOrig = r->getOriginAgent();
            const float rw = std::max(256.0f, r->getWidth());
            if (!std::isfinite(rOrig.mV[0]) || !std::isfinite(rOrig.mV[1])) return;
            const float clampedX = std::clamp(camOriginArr[0], rOrig.mV[0], rOrig.mV[0] + rw);
            const float clampedY = std::clamp(camOriginArr[1], rOrig.mV[1], rOrig.mV[1] + rw);
            const float dx = camOriginArr[0] - clampedX;
            const float dy = camOriginArr[1] - clampedY;
            const float dSq = dx * dx + dy * dy;
            if (!forceHome && (!std::isfinite(dSq) || dSq > maxTerrRegionDistSq))
            {
                return;
            }
            sCandidateRegions.push_back(CandidateTerrainRegion{
                r,
                forceHome ? -1.0f : dSq,
                r->getHandle()});
        };

        if (region)
        {
            pushCandidateRegion(region, true);
        }
        if (LLWorld::instanceExists())
        {
            for (LLViewerRegion* r : LLWorld::getInstance()->getRegionList())
            {
                pushCandidateRegion(r, false);
            }
        }
        if (sCandidateRegions.size() > 1u)
        {
            std::sort(
                sCandidateRegions.begin() + (region ? 1 : 0),
                sCandidateRegions.end(),
                [](const CandidateTerrainRegion& a, const CandidateTerrainRegion& b) {
                    if (std::fabs(a.distSq2D - b.distSq2D) > 1e-2f)
                    {
                        return a.distSq2D < b.distSq2D;
                    }
                    return a.handle < b.handle;
                });
        }
        if (sCandidateRegions.size() > firedodo_d3d12_cutover::kFiredodoMaxTerrainRegions)
        {
            sCandidateRegions.resize(firedodo_d3d12_cutover::kFiredodoMaxTerrainRegions);
        }
        if (!region && !sCandidateRegions.empty())
        {
            waterHeight = sCandidateRegions[0].reg->getLand().getWaterHeight();
        }
        sFrameHomeWaterZ = waterHeight;
        sFrameCameraInsideWaterExclusion = false;
        sFrameRegionWaterEntries.clear();
        sFrameRegionWaterEntries.reserve(firedodo_d3d12_cutover::kFiredodoMaxWaterRegions);
        auto appendRegionWaterEntry = [&](LLViewerRegion* wr) {
            if (!wr || sFrameRegionWaterEntries.size() >= firedodo_d3d12_cutover::kFiredodoMaxWaterRegions)
            {
                return;
            }
            const LLVector3 wOrig = wr->getOriginAgent();
            const float wWidth = std::max(256.0f, wr->getWidth());
            if (!std::isfinite(wOrig.mV[0]) || !std::isfinite(wOrig.mV[1]))
            {
                return;
            }
            for (const auto& existing : sFrameRegionWaterEntries)
            {
                if (std::fabs(existing.regionOriginAndSize[0] - wOrig.mV[0]) < 0.5f &&
                    std::fabs(existing.regionOriginAndSize[1] - wOrig.mV[1]) < 0.5f)
                {
                    return;
                }
            }
            const float wh = std::isfinite(wr->getWaterHeight()) ? wr->getWaterHeight() : wr->getLand().getWaterHeight();
            firedodo_d3d12_cutover::FiredodoGpuRegionWaterEntry we{};
            we.regionOriginAndSize[0] = wOrig.mV[0];
            we.regionOriginAndSize[1] = wOrig.mV[1];
            we.regionOriginAndSize[2] = wWidth;
            we.regionOriginAndSize[3] = wWidth;
            we.waterLevelAndFlags[0] = wh;
            we.waterLevelAndFlags[1] = wh - camOriginArr[2];
            we.waterLevelAndFlags[2] = 1.0f;
            we.waterLevelAndFlags[3] = (camOriginArr[2] < wh) ? 1.0f : 0.0f;
            sFrameRegionWaterEntries.push_back(we);
        };
        for (const auto& cr : sCandidateRegions)
        {
            appendRegionWaterEntry(cr.reg);
        }
        if (LLWorld::instanceExists())
        {
            for (LLViewerRegion* wr : LLWorld::getInstance()->getRegionList())
            {
                if (!wr) continue;
                sStaticRegionRenderMatPtrs.push_back(&wr->mRenderMatrix.mMatrix[0][0]);
                appendRegionWaterEntry(wr);
            }
        }
        if (sFrameRegionWaterEntries.empty())
        {
            const auto& prevEntries = nativeCutoverState().regionWaterEntries;
            const bool hadProofInjectedEntries =
                !prevEntries.empty() &&
                !(prevEntries.size() == 1u && std::fabs(prevEntries[0].waterLevelAndFlags[2] - 0.75f) < 1e-4f);
            if (hadProofInjectedEntries)
            {
                const std::size_t nCopy = std::min<std::size_t>(
                    prevEntries.size(),
                    firedodo_d3d12_cutover::kFiredodoMaxWaterRegions);
                sFrameRegionWaterEntries.assign(prevEntries.begin(), prevEntries.begin() + nCopy);
                for (auto& we : sFrameRegionWaterEntries)
                {
                    const float wh = we.waterLevelAndFlags[0];
                    we.waterLevelAndFlags[1] = wh - camOriginArr[2];
                    if (we.waterLevelAndFlags[2] <= 0.5f)
                    {
                        we.waterLevelAndFlags[2] = 1.0f;
                    }
                    we.waterLevelAndFlags[3] = (camOriginArr[2] < wh) ? 1.0f : 0.0f;
                }
                sFrameHomeWaterZ = sFrameRegionWaterEntries[0].waterLevelAndFlags[0];
            }
            else
            {
                firedodo_d3d12_cutover::FiredodoGpuRegionWaterEntry fb{};
                fb.regionOriginAndSize[0] = -4096.0f;
                fb.regionOriginAndSize[1] = -4096.0f;
                fb.regionOriginAndSize[2] = 8192.0f;
                fb.regionOriginAndSize[3] = 8192.0f;
                fb.waterLevelAndFlags[0] = waterHeight;
                fb.waterLevelAndFlags[1] = waterHeight - camOriginArr[2];
                fb.waterLevelAndFlags[2] = 0.75f;
                fb.waterLevelAndFlags[3] = (camOriginArr[2] < waterHeight) ? 1.0f : 0.0f;
                sFrameRegionWaterEntries.push_back(fb);
            }
        }

        // A detached camera can cross a region boundary before the agent does.
        // Use the camera's surface for the frame medium and alpha classification.
        cameraWaterHeight = firedodoResolveAgentRegionWaterHeight(
            sFrameRegionWaterEntries, camOriginArr[0], camOriginArr[1], sFrameHomeWaterZ);

        auto hasLoadedRegionAtWorldXY = [](float wx, float wy) noexcept -> bool {
            if (!LLWorld::instanceExists()) return false;
            for (LLViewerRegion* r : LLWorld::getInstance()->getRegionList())
            {
                if (!r) continue;
                const LLVector3 o = r->getOriginAgent();
                const float rw = std::max(256.0f, r->getWidth());
                if (wx >= o.mV[0] && wx < o.mV[0] + rw &&
                    wy >= o.mV[1] && wy < o.mV[1] + rw)
                {
                    return true;
                }
            }
            return false;
        };

        // Continuous global-coordinate 2D multi-octave Perlin/value noise in [-0.5, +0.5]
        // matching LLVLComposition height-transition organic modulation with zero seam at sim borders.
        auto hashGrid2D = [](std::int32_t ix, std::int32_t iy) noexcept -> float {
            std::uint32_t h = static_cast<std::uint32_t>(ix) * 374761393u +
                              static_cast<std::uint32_t>(iy) * 668265263u;
            h = (h ^ (h >> 13u)) * 1274126177u;
            h ^= (h >> 16u);
            return static_cast<float>(h & 0x00FFFFFFu) * (1.0f / 16777215.0f);
        };
        auto valueNoise2D = [&](float x, float y) noexcept -> float {
            const float fx = std::floor(x);
            const float fy = std::floor(y);
            const std::int32_t ix = static_cast<std::int32_t>(fx);
            const std::int32_t iy = static_cast<std::int32_t>(fy);
            const float tx = x - fx;
            const float ty = y - fy;
            const float ux = tx * tx * tx * (tx * (tx * 6.0f - 15.0f) + 10.0f);
            const float uy = ty * ty * ty * (ty * (ty * 6.0f - 15.0f) + 10.0f);
            const float n00 = hashGrid2D(ix, iy);
            const float n10 = hashGrid2D(ix + 1, iy);
            const float n01 = hashGrid2D(ix, iy + 1);
            const float n11 = hashGrid2D(ix + 1, iy + 1);
            const float nx0 = n00 + (n10 - n00) * ux;
            const float nx1 = n01 + (n11 - n01) * ux;
            return (nx0 + (nx1 - nx0) * uy) - 0.5f;
        };
        auto sampleTerrainSplatNoise = [&](float wx, float wy) noexcept -> float {
            const float oct0 = valueNoise2D(wx * (1.0f / 28.0f), wy * (1.0f / 28.0f)) * 0.60f;
            const float oct1 = valueNoise2D(wx * (1.0f / 9.5f) + 17.3f, wy * (1.0f / 9.5f) - 11.7f) * 0.28f;
            const float oct2 = valueNoise2D(wx * (1.0f / 3.2f) - 31.1f, wy * (1.0f / 3.2f) + 23.9f) * 0.12f;
            return oct0 + oct1 + oct2;
        };

        struct CachedRegionTerrainState
        {
            U64 regionHandle = 0u;
            U32 lastSeenFrame = 0u;
            U32 lastMatFrame = 0u;
            std::uint64_t cachedCompAssetHash = 0u;
            bool hasRealTex = false;
            bool anyLayerPbr = false;
            std::array<U32, 4> detailSlots = {1u, 1u, 1u, 1u};
            std::array<U32, 4> detailNormalSlots = {0u, 0u, 0u, 0u};
            std::array<U32, 4> detailOrmSlots = {0u, 0u, 0u, 0u};
            std::array<U32, 4> detailEmissiveSlots = {0u, 0u, 0u, 0u};
            std::array<U64, 4> detailExpectedKeys{};
            std::array<U64, 4> detailNormalExpectedKeys{};
            std::array<U64, 4> detailOrmExpectedKeys{};
            std::array<U64, 4> detailEmissiveExpectedKeys{};
            std::array<U32, 4> detailMatFlags = {0u, 0u, 0u, 0u};
            std::array<bool, 4> layerIsPbr = {false, false, false, false};
            std::array<float, 4> layerNormalScales = {1.0f, 1.0f, 1.0f, 1.0f};
            std::array<std::array<float, 4>, 4> layerUvScaleOffsets = {{
                {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
                {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
                {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
                {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f}}};
            std::array<std::array<float, 2>, 4> detailTexScales = {{
                {1.0f, 1.0f},
                {1.0f, 1.0f},
                {1.0f, 1.0f},
                {1.0f, 1.0f}}};
            std::array<std::array<float, 4>, 4> detailBaseColors = {{
                {1.0f, 1.0f, 1.0f, 1.0f},
                {1.0f, 1.0f, 1.0f, 1.0f},
                {1.0f, 1.0f, 1.0f, 1.0f},
                {1.0f, 1.0f, 1.0f, 1.0f}}};
            std::array<std::array<float, 4>, 4> detailMatParams = {{
                {0.88f, 0.0f, 0.0f, 0.0f},
                {0.88f, 0.0f, 0.0f, 0.0f},
                {0.88f, 0.0f, 0.0f, 0.0f},
                {0.88f, 0.0f, 0.0f, 0.0f}}};
            std::array<std::array<float, 4>, 4> detailEmissiveRgbs{};
            U32 firstLoadedDetailSlot = 1u;

            bool hasCachedMesh = false;
            float lastOrigX = -1.0e9f;
            float lastOrigY = -1.0e9f;
            float lastGridStep = -1.0f;
            std::uint8_t lastNeighborMask = 0xFFu;
            bool lastMeshHasRealTex = false;
            U32 lastStampCheckFrame = 0u;
            std::uint64_t lastHeightAndCompStamp = 0u;
            bool hasBrushProbeCell = false;
            float lastBrushBaseX = 0.0f;
            float lastBrushBaseY = 0.0f;
            std::uint64_t lastBrushProbeStamp = 0u;
            std::vector<D3D12NativeSceneVertex> cachedVerts;
            std::vector<U32> cachedIndices;
            std::uint64_t arenaGeneration = 0u;
            S32 arenaBaseVert = 0;
            U32 arenaVertCount = 0u;
            U32 arenaFirstIdx = 0u;
            U32 arenaIdxCount = 0u;
        };
        static thread_local std::vector<CachedRegionTerrainState> sPerRegionTerrainCache;

        const float rawPbrScale = gSavedSettings.controlExists("RenderTerrainPBRScale")
            ? gSavedSettings.getF32("RenderTerrainPBRScale")
            : 2.0f;
        const float pbrDetailScale = 1.0f / std::max(0.05f, (rawPbrScale > 0.01f) ? rawPbrScale : 2.0f);
        const LLUUID (&defaultTerrIds)[LLVLComposition::ASSET_COUNT] = LLVLComposition::getDefaultTextures();

        auto fetchAndBoostTerrainTex = [](const LLUUID& tid, float statPixels) -> LLViewerFetchedTexture* {
            if (tid.isNull())
            {
                return nullptr;
            }
            LLViewerFetchedTexture* ft = LLViewerTextureManager::getFetchedTexture(
                tid,
                FTT_DEFAULT,
                TRUE,
                LLGLTexture::BOOST_TERRAIN,
                LLViewerTexture::LOD_TEXTURE);
            if (ft)
            {
                if (ft->getID() != IMG_DEFAULT && ft->getBoostLevel() < LLGLTexture::BOOST_TERRAIN)
                {
                    ft->setBoostLevel(LLGLTexture::BOOST_TERRAIN);
                }
                ft->addTextureStats(statPixels);
            }
            return ft;
        };
        auto isSlotFullRes = [](U32 s, LLViewerTexture* texObj) -> bool {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(s);
            if (wi >= kDirectNativeWorldTexSlotCount) return false;
            const U32 fullExt = texObj
                ? static_cast<U32>(std::max<S32>(texObj->getFullWidth(), texObj->getFullHeight()))
                : 0u;
            const U32 targetExt = (fullExt > 0u)
                ? std::min<U32>(kDirectNativeWorldTexDim, fullExt)
                : 1024u;
            return nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) >= targetExt;
        };

        sFrameTerrainRegions.reserve(sCandidateRegions.size());
        sActiveRegionWaterSpans.reserve(sCandidateRegions.size());

        for (std::size_t regOrder = 0u; regOrder < sCandidateRegions.size(); ++regOrder)
        {
            LLViewerRegion* curReg = sCandidateRegions[regOrder].reg;
            if (!curReg) continue;
            const U64 curHandle = sCandidateRegions[regOrder].handle;
            const float curDist2D = (sCandidateRegions[regOrder].distSq2D > 0.0f)
                ? std::sqrt(sCandidateRegions[regOrder].distSq2D)
                : 0.0f;
            LLSurface& land = curReg->getLand();
            const float regWaterH = land.getWaterHeight();
            const LLVector3 regOrigin = curReg->getOriginAgent();
            const float regW = std::max(256.0f, curReg->getWidth());
            LLVLComposition* comp = curReg->getComposition();

            sActiveRegionWaterSpans.push_back(ActiveRegionWaterSpan{
                regOrigin.mV[0],
                regOrigin.mV[1],
                regW,
                regWaterH});

            CachedRegionTerrainState* rState = nullptr;
            for (auto& entry : sPerRegionTerrainCache)
            {
                if (entry.regionHandle == curHandle)
                {
                    rState = &entry;
                    break;
                }
            }
            if (!rState)
            {
                sPerRegionTerrainCache.emplace_back();
                rState = &sPerRegionTerrainCache.back();
                rState->regionHandle = curHandle;
            }
            rState->lastSeenFrame = frameNum;

            std::uint64_t curCompAssetHash = 14695981039346656037ULL;
            if (comp)
            {
                for (S32 d = 0; d < LLVLComposition::ASSET_COUNT; ++d)
                {
                    const LLUUID aid = comp->getDetailAssetID(d);
                    curCompAssetHash = (curCompAssetHash ^ aid.getDigest64()) * 1099511628211ULL;
                    const LLGLTFMaterial* mov = comp->getMaterialOverride(d);
                    curCompAssetHash = (curCompAssetHash ^ static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mov))) * 1099511628211ULL;
                }
                const U32 pbrScaleBits = static_cast<U32>(std::lround(pbrDetailScale * 4096.0f));
                curCompAssetHash = (curCompAssetHash ^ pbrScaleBits) * 1099511628211ULL;
            }

            auto regionTexKeysMatch = [&]() noexcept -> bool {
                for (std::size_t di = 0u; di < 4u; ++di)
                {
                    if (!cachedWorldTextureSlotMatchesKey(rState->detailSlots[di], rState->detailExpectedKeys[di], false) ||
                        !cachedWorldTextureSlotMatchesKey(rState->detailNormalSlots[di], rState->detailNormalExpectedKeys[di], true) ||
                        !cachedWorldTextureSlotMatchesKey(rState->detailOrmSlots[di], rState->detailOrmExpectedKeys[di], false) ||
                        !cachedWorldTextureSlotMatchesKey(rState->detailEmissiveSlots[di], rState->detailEmissiveExpectedKeys[di], false))
                    {
                        return false;
                    }
                }
                return true;
            };

            const bool reuseRegMat =
                (comp != nullptr) &&
                rState->hasRealTex &&
                (rState->cachedCompAssetHash == curCompAssetHash) &&
                regionTexKeysMatch() &&
                ((frameNum - rState->lastMatFrame) < 16u);
            if (reuseRegMat)
            {
                auto& stTerrDemand = nativeCutoverState();
                for (std::size_t di = 0u; di < 4u; ++di)
                {
                    touchWorldTexSlotFrame(rState->detailSlots[di]);
                    touchWorldTexSlotFrame(rState->detailNormalSlots[di]);
                    touchWorldTexSlotFrame(rState->detailOrmSlots[di]);
                    touchWorldTexSlotFrame(rState->detailEmissiveSlots[di]);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stTerrDemand, rState->detailSlots[di], firedodo_d3d12_cutover::kWorldTexOwnerBitTerrain, kDirectNativeWorldTexDim);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stTerrDemand, rState->detailNormalSlots[di], firedodo_d3d12_cutover::kWorldTexOwnerBitTerrain, kDirectNativeWorldTexDim);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stTerrDemand, rState->detailOrmSlots[di], firedodo_d3d12_cutover::kWorldTexOwnerBitTerrain, kDirectNativeWorldTexDim);
                    firedodo_d3d12_cutover::noteWorldTexSrvSlotDemand(
                        stTerrDemand, rState->detailEmissiveSlots[di], firedodo_d3d12_cutover::kWorldTexOwnerBitTerrain, kDirectNativeWorldTexDim);
                }
            }
            else if (comp)
            {
                comp->boost();
                const float statPixels = (curDist2D <= 192.0f) ? (2048.0f * 2048.0f) : (1024.0f * 1024.0f);
                std::array<U32, 4> detailSlots = {1u, 1u, 1u, 1u};
                std::array<U32, 4> detailNormalSlots = {0u, 0u, 0u, 0u};
                std::array<U32, 4> detailOrmSlots = {0u, 0u, 0u, 0u};
                std::array<U32, 4> detailEmissiveSlots = {0u, 0u, 0u, 0u};
                std::array<U64, 4> detailExpectedKeys{};
                std::array<U64, 4> detailNormalExpectedKeys{};
                std::array<U64, 4> detailOrmExpectedKeys{};
                std::array<U64, 4> detailEmissiveExpectedKeys{};
                std::array<U32, 4> detailMatFlags = {0u, 0u, 0u, 0u};
                std::array<bool, 4> layerIsPbr = {false, false, false, false};
                std::array<float, 4> layerNormalScales = {1.0f, 1.0f, 1.0f, 1.0f};
                std::array<std::array<float, 4>, 4> layerUvScaleOffsets = {{
                    {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
                    {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
                    {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
                    {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f}}};
                std::array<std::array<float, 2>, 4> detailTexScales = {{
                    {1.0f, 1.0f},
                    {1.0f, 1.0f},
                    {1.0f, 1.0f},
                    {1.0f, 1.0f}}};
                std::array<std::array<float, 4>, 4> detailBaseColors = {{
                    {1.0f, 1.0f, 1.0f, 1.0f},
                    {1.0f, 1.0f, 1.0f, 1.0f},
                    {1.0f, 1.0f, 1.0f, 1.0f},
                    {1.0f, 1.0f, 1.0f, 1.0f}}};
                std::array<std::array<float, 4>, 4> detailMatParams = {{
                    {0.88f, 0.0f, 0.0f, 0.0f},
                    {0.88f, 0.0f, 0.0f, 0.0f},
                    {0.88f, 0.0f, 0.0f, 0.0f},
                    {0.88f, 0.0f, 0.0f, 0.0f}}};
                std::array<std::array<float, 4>, 4> detailEmissiveRgbs{};
                U32 firstLoadedDetailSlot = 1u;
                U64 firstLoadedDetailExpectedKey = 0u;
                bool allTerrSlotsFullRes = true;
                bool anyLayerPbr = false;

                for (S32 d = 0; d < LLVLComposition::ASSET_COUNT; ++d)
                {
                    const std::size_t di = static_cast<std::size_t>(d);
                    LLUUID detailId = comp->getDetailAssetID(d);
                    const bool usingDefaultLegacyTerrainTex = detailId.isNull();
                    if (usingDefaultLegacyTerrainTex)
                    {
                        detailId = defaultTerrIds[d];
                    }
                    LLViewerTexture* detailTex = nullptr;
                    LLViewerTexture* normTex = nullptr;
                    LLViewerTexture* ormTex = nullptr;
                    LLViewerTexture* emissTex = nullptr;
                    if (detailId.notNull())
                    {
                        const LLGLTFMaterial* matOv = comp->getMaterialOverride(d);
                        LLFetchedGLTFMaterial* fetchedMat =
                            usingDefaultLegacyTerrainTex ? nullptr : gGLTFMaterialList.getMaterial(detailId);
                        const bool fetchedMatValid =
                            fetchedMat != nullptr &&
                            fetchedMat->isLoaded() &&
                            !firedodoIsFailedFetchedGltfMaterial(fetchedMat);
                        const bool hasGltfTexIds = fetchedMatValid && (
                            fetchedMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR].notNull() ||
                            fetchedMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL].notNull() ||
                            fetchedMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull() ||
                            fetchedMat->mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull());
                        const bool hasNonDefaultGltfMaterial =
                            fetchedMatValid &&
                            (hasGltfTexIds || (static_cast<const LLGLTFMaterial&>(*fetchedMat) != LLGLTFMaterial::sDefault));
                        if (hasNonDefaultGltfMaterial || matOv != nullptr)
                        {
                            LLGLTFMaterial mergedMat = fetchedMatValid ? static_cast<const LLGLTFMaterial&>(*fetchedMat) : LLGLTFMaterial();
                            if (matOv)
                            {
                                mergedMat.applyOverride(*matOv);
                            }
                            layerIsPbr[di] = true;
                            anyLayerPbr = true;
                            detailMatFlags[di] |= 32u;
                            if (mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_OCCLUSION].notNull())
                            {
                                detailMatFlags[di] |= 64u;
                            }
                            if (mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS].notNull() ||
                                (fetchedMatValid && fetchedMat->mMetallicRoughnessTexture.notNull()))
                            {
                                detailMatFlags[di] |= 4096u;
                            }
                            const auto& baseTf = mergedMat.mTextureTransform[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR];
                            const float tfScaleU = (std::fabs(baseTf.mScale.mV[0]) > 1e-4f) ? baseTf.mScale.mV[0] : 1.0f;
                            const float tfScaleV = (std::fabs(baseTf.mScale.mV[1]) > 1e-4f) ? baseTf.mScale.mV[1] : 1.0f;
                            const float tfOffU = std::isfinite(baseTf.mOffset.mV[0]) ? baseTf.mOffset.mV[0] : 0.0f;
                            const float tfOffV = std::isfinite(baseTf.mOffset.mV[1]) ? baseTf.mOffset.mV[1] : 0.0f;
                            layerUvScaleOffsets[di] = {
                                pbrDetailScale * tfScaleU,
                                pbrDetailScale * tfScaleV,
                                tfOffU,
                                tfOffV};
                            detailTexScales[di] = {
                                16.0f * pbrDetailScale * tfScaleU,
                                16.0f * pbrDetailScale * tfScaleV};
                            detailBaseColors[di] = {
                                std::isfinite(mergedMat.mBaseColor.mV[0]) ? std::clamp(mergedMat.mBaseColor.mV[0], 0.0f, 64.0f) : 1.0f,
                                std::isfinite(mergedMat.mBaseColor.mV[1]) ? std::clamp(mergedMat.mBaseColor.mV[1], 0.0f, 64.0f) : 1.0f,
                                std::isfinite(mergedMat.mBaseColor.mV[2]) ? std::clamp(mergedMat.mBaseColor.mV[2], 0.0f, 64.0f) : 1.0f,
                                1.0f};
                            layerNormalScales[di] = 1.0f;
                            const float emR = std::isfinite(mergedMat.mEmissiveColor.mV[0]) ? std::clamp(mergedMat.mEmissiveColor.mV[0], 0.0f, 64.0f) : 0.0f;
                            const float emG = std::isfinite(mergedMat.mEmissiveColor.mV[1]) ? std::clamp(mergedMat.mEmissiveColor.mV[1], 0.0f, 64.0f) : 0.0f;
                            const float emB = std::isfinite(mergedMat.mEmissiveColor.mV[2]) ? std::clamp(mergedMat.mEmissiveColor.mV[2], 0.0f, 64.0f) : 0.0f;
                            const float emLum = std::max({emR, emG, emB});
                            const bool hasTerrEmTex = mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE].notNull() ||
                                (fetchedMatValid && fetchedMat->mEmissiveTexture.notNull());
                            detailMatParams[di] = {
                                std::clamp(mergedMat.mRoughnessFactor, 0.04f, 1.0f),
                                std::clamp(mergedMat.mMetallicFactor, 0.0f, 1.0f),
                                std::clamp(emLum, 0.0f, 64.0f),
                                0.0f};
                            if (emLum > 0.0f || hasTerrEmTex)
                            {
                                detailEmissiveRgbs[di] = {emR, emG, emB, hasTerrEmTex ? 2.0f : 1.0f};
                            }
                            detailTex = (fetchedMatValid && fetchedMat->mBaseColorTexture.notNull())
                                ? fetchedMat->mBaseColorTexture.get()
                                : fetchAndBoostTerrainTex(mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_BASE_COLOR], statPixels);
                            if (detailTex) detailTex->addTextureStats(statPixels);
                            normTex = (fetchedMatValid && fetchedMat->mNormalTexture.notNull())
                                ? fetchedMat->mNormalTexture.get()
                                : fetchAndBoostTerrainTex(mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_NORMAL], statPixels);
                            if (normTex) normTex->addTextureStats(statPixels);
                            ormTex = (fetchedMatValid && fetchedMat->mMetallicRoughnessTexture.notNull())
                                ? fetchedMat->mMetallicRoughnessTexture.get()
                                : fetchAndBoostTerrainTex(mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_METALLIC_ROUGHNESS], statPixels);
                            if (ormTex) ormTex->addTextureStats(statPixels);
                            emissTex = (fetchedMatValid && fetchedMat->mEmissiveTexture.notNull())
                                ? fetchedMat->mEmissiveTexture.get()
                                : fetchAndBoostTerrainTex(mergedMat.mTextureId[LLGLTFMaterial::GLTF_TEXTURE_INFO_EMISSIVE], statPixels);
                            if (emissTex) emissTex->addTextureStats(statPixels);
                        }
                        if (!detailTex)
                        {
                            detailTex = fetchAndBoostTerrainTex(detailId, statPixels);
                        }
                    }
                    const bool priorityTerrUpload = (curDist2D <= 256.0f);
                    U32 slot = resolveWorldTextureSrvSlot(detailTex, 1u, priorityTerrUpload);
                    if (!firedodoIsWorldTexSrvSlot(slot) && defaultTerrIds[d].notNull() && defaultTerrIds[d] != detailId)
                    {
                        if (LLViewerTexture* fallbackTerrTex = fetchAndBoostTerrainTex(defaultTerrIds[d], statPixels))
                        {
                            slot = resolveWorldTextureSrvSlot(fallbackTerrTex, 1u, priorityTerrUpload);
                            detailTex = fallbackTerrTex;
                        }
                    }
                    detailSlots[di] = slot;
                    detailExpectedKeys[di] = worldTextureKeyForTex(detailTex);
                    if (!isSlotFullRes(slot, detailTex))
                    {
                        allTerrSlotsFullRes = false;
                    }
                    if (normTex)
                    {
                        detailNormalExpectedKeys[di] = worldTextureKeyForTex(normTex);
                        const U32 ns = resolveWorldTextureSrvSlot(normTex, 0u, priorityTerrUpload, 0u, true);
                        if (firedodoIsWorldTexSrvSlot(ns))
                        {
                            detailNormalSlots[di] = ns;
                            detailMatFlags[di] |= 1u;
                            if (!isSlotFullRes(ns, normTex)) allTerrSlotsFullRes = false;
                        }
                        else
                        {
                            allTerrSlotsFullRes = false;
                        }
                    }
                    if (ormTex)
                    {
                        detailOrmExpectedKeys[di] = worldTextureKeyForTex(ormTex);
                        const U32 os = resolveWorldTextureSrvSlot(ormTex, 0u, priorityTerrUpload);
                        if (firedodoIsWorldTexSrvSlot(os))
                        {
                            detailOrmSlots[di] = os;
                            detailMatFlags[di] |= 2u;
                            if (!isSlotFullRes(os, ormTex)) allTerrSlotsFullRes = false;
                        }
                        else
                        {
                            allTerrSlotsFullRes = false;
                        }
                    }
                    if (emissTex)
                    {
                        detailEmissiveExpectedKeys[di] = worldTextureKeyForTex(emissTex);
                        const U32 es = resolveWorldTextureSrvSlot(emissTex, 0u, priorityTerrUpload);
                        if (firedodoIsWorldTexSrvSlot(es))
                        {
                            detailEmissiveSlots[di] = es;
                            detailMatFlags[di] |= 4u;
                        }
                    }
                    if (firstLoadedDetailSlot == 1u && firedodoIsWorldTexSrvSlot(slot))
                    {
                        firstLoadedDetailSlot = slot;
                        firstLoadedDetailExpectedKey = detailExpectedKeys[di];
                    }
                }
                if (firedodoIsWorldTexSrvSlot(firstLoadedDetailSlot))
                {
                    for (std::size_t di = 0u; di < detailSlots.size(); ++di)
                    {
                        if (!firedodoIsWorldTexSrvSlot(detailSlots[di]))
                        {
                            detailSlots[di] = firstLoadedDetailSlot;
                            detailExpectedKeys[di] = firstLoadedDetailExpectedKey;
                        }
                    }
                }
                rState->lastMatFrame = frameNum;
                rState->cachedCompAssetHash = curCompAssetHash;
                rState->hasRealTex = firedodoIsWorldTexSrvSlot(firstLoadedDetailSlot) && allTerrSlotsFullRes;
                rState->anyLayerPbr = anyLayerPbr;
                rState->detailSlots = detailSlots;
                rState->detailExpectedKeys = detailExpectedKeys;
                rState->detailNormalSlots = detailNormalSlots;
                rState->detailNormalExpectedKeys = detailNormalExpectedKeys;
                rState->detailOrmSlots = detailOrmSlots;
                rState->detailOrmExpectedKeys = detailOrmExpectedKeys;
                rState->detailEmissiveSlots = detailEmissiveSlots;
                rState->detailEmissiveExpectedKeys = detailEmissiveExpectedKeys;
                rState->detailMatFlags = detailMatFlags;
                rState->layerIsPbr = layerIsPbr;
                rState->layerNormalScales = layerNormalScales;
                rState->layerUvScaleOffsets = layerUvScaleOffsets;
                rState->detailTexScales = detailTexScales;
                rState->detailBaseColors = detailBaseColors;
                rState->detailMatParams = detailMatParams;
                rState->detailEmissiveRgbs = detailEmissiveRgbs;
                rState->firstLoadedDetailSlot = firstLoadedDetailSlot;
            }

            const bool hasRealTerrainDetailTex = firedodoIsWorldTexSrvSlot(rState->firstLoadedDetailSlot);

            firedodo_d3d12_cutover::FiredodoGpuTerrainRegionMaterial gpuRegMat{};
            for (std::size_t di = 0u; di < 4u; ++di)
            {
                const U32 albSlot = firedodoIsWorldTexSrvSlot(rState->detailSlots[di]) ? rState->detailSlots[di] : 1u;
                const bool hasNorm = firedodoIsWorldTexSrvSlot(rState->detailNormalSlots[di]);
                const bool hasOrm = firedodoIsWorldTexSrvSlot(rState->detailOrmSlots[di]);
                std::uint32_t lFlags = 0u;
                if (rState->layerIsPbr[di])
                {
                    lFlags |= firedodo_d3d12_cutover::kFiredodoTerrainLayerFlagGltfPbr;
                }
                if (hasNorm)
                {
                    lFlags |= firedodo_d3d12_cutover::kFiredodoTerrainLayerFlagHasNormal;
                    const U32 wiN = firedodoWorldTexSrvSlotToPoolIdx(rState->detailNormalSlots[di]);
                    if (wiN < kDirectNativeWorldTexSlotCount &&
                        nativeCutoverState().directPresentWorldTexFormat[wiN] == static_cast<std::uint16_t>(DXGI_FORMAT_BC5_UNORM))
                    {
                        lFlags |= firedodo_d3d12_cutover::kFiredodoTerrainLayerFlagNormalIsBc5;
                    }
                }
                if (hasOrm)
                {
                    lFlags |= firedodo_d3d12_cutover::kFiredodoTerrainLayerFlagHasOrm;
                }
                gpuRegMat.albedoSrvSlots[di] = albSlot;
                gpuRegMat.normalSrvSlots[di] = hasNorm ? rState->detailNormalSlots[di] : 3u;
                gpuRegMat.ormSrvSlots[di] = hasOrm ? rState->detailOrmSlots[di] : 4u;
                gpuRegMat.layerFlags[di] = lFlags;
                for (std::size_t k = 0u; k < 4u; ++k)
                {
                    gpuRegMat.uvScaleOffset[di][k] = rState->layerUvScaleOffsets[di][k];
                    gpuRegMat.baseColorFactor[di][k] = rState->detailBaseColors[di][k];
                }
                gpuRegMat.roughnessFactors[di] = rState->detailMatParams[di][0];
                gpuRegMat.metallicFactors[di] = rState->detailMatParams[di][1];
                gpuRegMat.normalScales[di] = rState->layerNormalScales[di];
            }
            gpuRegMat.regionParams[0] = regOrigin.mV[0];
            gpuRegMat.regionParams[1] = regOrigin.mV[1];
            gpuRegMat.regionParams[2] = hasRealTerrainDetailTex ? 1.0f : 0.0f;
            gpuRegMat.regionParams[3] = rState->anyLayerPbr ? 1.0f : 0.0f;

            const std::uint8_t terrainRegIdx = static_cast<std::uint8_t>(sFrameTerrainRegions.size());
            sFrameTerrainRegions.push_back(gpuRegMat);

            const float gridStep = (curDist2D <= 160.0f) ? 1.0f : ((curDist2D <= 384.0f) ? 2.0f : 4.0f);
            const bool isHomeRegion = (regOrder == 0u);
            const bool hasWest = hasLoadedRegionAtWorldXY(regOrigin.mV[0] - 8.0f, regOrigin.mV[1] + 128.0f);
            const bool hasEast = hasLoadedRegionAtWorldXY(regOrigin.mV[0] + regW + 8.0f, regOrigin.mV[1] + 128.0f);
            const bool hasSouth = hasLoadedRegionAtWorldXY(regOrigin.mV[0] + 128.0f, regOrigin.mV[1] - 8.0f);
            const bool hasNorth = hasLoadedRegionAtWorldXY(regOrigin.mV[0] + 128.0f, regOrigin.mV[1] + regW + 8.0f);
            const std::uint8_t neighborMask =
                (hasWest ? 1u : 0u) |
                (hasEast ? 2u : 0u) |
                (hasSouth ? 4u : 0u) |
                (hasNorth ? 8u : 0u) |
                (isHomeRegion ? 16u : 0u);

            auto sampleRegionHeightWorld = [&](float wx, float wy) noexcept -> float {
                const float lx = wx - regOrigin.mV[0];
                const float ly = wy - regOrigin.mV[1];
                if ((lx < 0.0f || lx > regW - 1.0f || ly < 0.0f || ly > regW - 1.0f) && LLWorld::instanceExists())
                {
                    const float worldHz = LLWorld::getInstance()->resolveLandHeightAgent(LLVector3(wx, wy, 0.0f));
                    if (std::isfinite(worldHz) && worldHz > -1000.0f)
                    {
                        return worldHz;
                    }
                }
                const float rx = std::clamp(lx, 0.0f, regW - 1.0f);
                const float ry = std::clamp(ly, 0.0f, regW - 1.0f);
                const float hz = land.resolveHeightRegion(rx, ry);
                return std::isfinite(hz) ? hz : regWaterH;
            };

            auto computeTerrainStamp = [&]() noexcept -> std::uint64_t {
                std::uint64_t h = 14695981039346656037ULL;
                auto mixFloat = [&](float v) noexcept {
                    const std::int64_t q = std::isfinite(v) ? static_cast<std::int64_t>(std::llround(v * 256.0f)) : 0;
                    h = (h ^ static_cast<std::uint64_t>(q)) * 1099511628211ULL;
                };
                mixFloat(land.getMinZ());
                mixFloat(land.getMaxZ());
                mixFloat(regWaterH);
                if (comp)
                {
                    for (S32 c = 0; c < 4; ++c)
                    {
                        mixFloat(comp->getStartHeight(c));
                        mixFloat(comp->getHeightRange(c));
                    }
                }
                // 17x17 region-fixed patch grid across the entire region (camera-independent)
                // catches any patch height edit without triggering spurious rebuilds while walking.
                const float patchStep = (regW - 1.0f) * (1.0f / 16.0f);
                for (U32 py = 0u; py <= 16u; ++py)
                {
                    const float ry = std::clamp(static_cast<float>(py) * patchStep, 0.0f, regW - 1.0f);
                    for (U32 px = 0u; px <= 16u; ++px)
                    {
                        const float rx = std::clamp(static_cast<float>(px) * patchStep, 0.0f, regW - 1.0f);
                        mixFloat(land.resolveHeightRegion(rx, ry));
                    }
                }
                return h;
            };
            auto computeTerrainLocalBrushStamp = [&](float& outBaseX, float& outBaseY) noexcept -> std::uint64_t {
                const float localCamX = std::clamp(camOriginArr[0] - regOrigin.mV[0], 0.0f, regW - 1.0f);
                const float localCamY = std::clamp(camOriginArr[1] - regOrigin.mV[1], 0.0f, regW - 1.0f);
                outBaseX = std::floor(localCamX * 0.25f) * 4.0f;
                outBaseY = std::floor(localCamY * 0.25f) * 4.0f;
                std::uint64_t h = 14695981039346656037ULL;
                for (int dy = -4; dy <= 4; ++dy)
                {
                    const float sy = std::clamp(outBaseY + static_cast<float>(dy) * 4.0f, 0.0f, regW - 1.0f);
                    for (int dx = -4; dx <= 4; ++dx)
                    {
                        const float sx = std::clamp(outBaseX + static_cast<float>(dx) * 4.0f, 0.0f, regW - 1.0f);
                        const float hz = land.resolveHeightRegion(sx, sy);
                        const std::int64_t q = std::isfinite(hz) ? static_cast<std::int64_t>(std::llround(hz * 256.0f)) : 0;
                        h = (h ^ static_cast<std::uint64_t>(q)) * 1099511628211ULL;
                    }
                }
                return h;
            };

            const U32 stampCheckInterval = (curDist2D <= 256.0f) ? 8u : 16u;
            bool needRegMeshRebuild =
                !rState->hasCachedMesh ||
                (rState->arenaGeneration != sStaticArenaGeneration && rState->cachedVerts.empty()) ||
                std::fabs(regOrigin.mV[0] - rState->lastOrigX) > 1e-2f ||
                std::fabs(regOrigin.mV[1] - rState->lastOrigY) > 1e-2f ||
                std::fabs(gridStep - rState->lastGridStep) > 1e-3f ||
                neighborMask != rState->lastNeighborMask ||
                hasRealTerrainDetailTex != rState->lastMeshHasRealTex;
            if (!needRegMeshRebuild && (frameNum - rState->lastStampCheckFrame) >= stampCheckInterval)
            {
                const std::uint64_t curStamp = computeTerrainStamp();
                rState->lastStampCheckFrame = frameNum;
                if (curStamp != rState->lastHeightAndCompStamp)
                {
                    needRegMeshRebuild = true;
                }
                else if (curDist2D <= 80.0f)
                {
                    // Fine 4m brush probe around camera for instant live terraforming:
                    // only trigger a full terrain rebuild if heights change AT THE SAME 4m cell;
                    // walking into a new 4m cell simply re-anchors the probe without rebuilding!
                    float curBrushBaseX = 0.0f;
                    float curBrushBaseY = 0.0f;
                    const std::uint64_t curBrushStamp = computeTerrainLocalBrushStamp(curBrushBaseX, curBrushBaseY);
                    const bool sameBrushCell =
                        rState->hasBrushProbeCell &&
                        std::fabs(curBrushBaseX - rState->lastBrushBaseX) <= 0.5f &&
                        std::fabs(curBrushBaseY - rState->lastBrushBaseY) <= 0.5f;
                    if (sameBrushCell && curBrushStamp != rState->lastBrushProbeStamp)
                    {
                        needRegMeshRebuild = true;
                    }
                    rState->hasBrushProbeCell = true;
                    rState->lastBrushBaseX = curBrushBaseX;
                    rState->lastBrushBaseY = curBrushBaseY;
                    rState->lastBrushProbeStamp = curBrushStamp;
                }
                else
                {
                    rState->hasBrushProbeCell = false;
                }
            }

            if (needRegMeshRebuild)
            {
                if (rState->arenaGeneration == sStaticArenaGeneration)
                {
                    retireStaticArenaRawSpan(
                        rState->arenaBaseVert,
                        rState->arenaVertCount,
                        rState->arenaFirstIdx,
                        rState->arenaIdxCount,
                        frameNum);
                }

                const float sh00 = comp ? comp->getStartHeight(LLVLComposition::SOUTHWEST) : 10.0f;
                const float sh10 = comp ? comp->getStartHeight(LLVLComposition::SOUTHEAST) : 10.0f;
                const float sh01 = comp ? comp->getStartHeight(LLVLComposition::NORTHWEST) : 10.0f;
                const float sh11 = comp ? comp->getStartHeight(LLVLComposition::NORTHEAST) : 10.0f;
                const float hr00 = comp ? comp->getHeightRange(LLVLComposition::SOUTHWEST) : 60.0f;
                const float hr10 = comp ? comp->getHeightRange(LLVLComposition::SOUTHEAST) : 60.0f;
                const float hr01 = comp ? comp->getHeightRange(LLVLComposition::NORTHWEST) : 60.0f;
                const float hr11 = comp ? comp->getHeightRange(LLVLComposition::NORTHEAST) : 60.0f;

                static thread_local std::vector<float> sAxisX;
                static thread_local std::vector<float> sAxisY;
                sAxisX.clear();
                sAxisY.clear();

                constexpr float kVoidSkirtSpan = 256.0f;
                constexpr float kVoidSkirtStep = 16.0f;
                const U32 voidSteps = static_cast<U32>(std::lround(kVoidSkirtSpan / kVoidSkirtStep));
                const U32 regSteps = static_cast<U32>(std::lround(regW / gridStep));

                if (isHomeRegion && !hasWest)
                {
                    for (U32 i = 0u; i < voidSteps; ++i)
                    {
                        sAxisX.push_back(-kVoidSkirtSpan + static_cast<float>(i) * kVoidSkirtStep);
                    }
                }
                for (U32 i = 0u; i <= regSteps; ++i)
                {
                    sAxisX.push_back(std::min(regW, static_cast<float>(i) * gridStep));
                }
                if (isHomeRegion && !hasEast)
                {
                    for (U32 i = 1u; i <= voidSteps; ++i)
                    {
                        sAxisX.push_back(regW + static_cast<float>(i) * kVoidSkirtStep);
                    }
                }

                if (isHomeRegion && !hasSouth)
                {
                    for (U32 i = 0u; i < voidSteps; ++i)
                    {
                        sAxisY.push_back(-kVoidSkirtSpan + static_cast<float>(i) * kVoidSkirtStep);
                    }
                }
                for (U32 i = 0u; i <= regSteps; ++i)
                {
                    sAxisY.push_back(std::min(regW, static_cast<float>(i) * gridStep));
                }
                if (isHomeRegion && !hasNorth)
                {
                    for (U32 i = 1u; i <= voidSteps; ++i)
                    {
                        sAxisY.push_back(regW + static_cast<float>(i) * kVoidSkirtStep);
                    }
                }

                const U32 nxCount = static_cast<U32>(sAxisX.size());
                const U32 nyCount = static_cast<U32>(sAxisY.size());
                const U32 padNx = nxCount + 2u;
                const U32 padNy = nyCount + 2u;

                static thread_local std::vector<float> sPadX;
                static thread_local std::vector<float> sPadY;
                static thread_local std::vector<float> sPadH;
                sPadX.resize(padNx);
                sPadY.resize(padNy);
                sPadX[0] = sAxisX.front() - gridStep;
                for (U32 i = 0u; i < nxCount; ++i) sPadX[i + 1u] = sAxisX[i];
                sPadX[nxCount + 1u] = sAxisX.back() + gridStep;

                sPadY[0] = sAxisY.front() - gridStep;
                for (U32 i = 0u; i < nyCount; ++i) sPadY[i + 1u] = sAxisY[i];
                sPadY[nyCount + 1u] = sAxisY.back() + gridStep;

                sPadH.resize(static_cast<std::size_t>(padNx) * padNy);
                for (U32 py = 0u; py < padNy; ++py)
                {
                    const float wy = regOrigin.mV[1] + sPadY[py];
                    for (U32 px = 0u; px < padNx; ++px)
                    {
                        const float wx = regOrigin.mV[0] + sPadX[px];
                        sPadH[py * padNx + px] = sampleRegionHeightWorld(wx, wy);
                    }
                }

                rState->cachedVerts.clear();
                rState->cachedVerts.reserve(static_cast<std::size_t>(nxCount) * nyCount + 2u * (nxCount + nyCount));

                for (U32 gy = 0u; gy < nyCount; ++gy)
                {
                    const float localY = sAxisY[gy];
                    const float wy = regOrigin.mV[1] + localY;
                    const U32 py = gy + 1u;
                    const float invDySpan = 1.0f / std::max(1.0f, sPadY[py + 1u] - sPadY[py - 1u]);
                    for (U32 gx = 0u; gx < nxCount; ++gx)
                    {
                        const float localX = sAxisX[gx];
                        const float wx = regOrigin.mV[0] + localX;
                        const U32 px = gx + 1u;
                        const float invDxSpan = 1.0f / std::max(1.0f, sPadX[px + 1u] - sPadX[px - 1u]);
                        const U32 pCenter = py * padNx + px;
                        const float wz = sPadH[pCenter];
                        const float hL = sPadH[pCenter - 1u];
                        const float hR = sPadH[pCenter + 1u];
                        const float hD = sPadH[pCenter - padNx];
                        const float hU = sPadH[pCenter + padNx];

                        float nx = (hL - hR) * invDxSpan;
                        float ny = (hD - hU) * invDySpan;
                        float nz = 1.0f;
                        const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
                        nx *= invLen;
                        ny *= invLen;
                        nz *= invLen;

                        const float slopeFactor = std::clamp(1.0f - nz, 0.0f, 1.0f);
                        const float uReg = std::clamp(localX / regW, 0.0f, 1.0f);
                        const float vReg = std::clamp(localY / regW, 0.0f, 1.0f);
                        const float startH =
                            (1.0f - uReg) * (1.0f - vReg) * sh00 +
                            uReg * (1.0f - vReg) * sh10 +
                            (1.0f - uReg) * vReg * sh01 +
                            uReg * vReg * sh11;
                        const float rangeH = std::max(
                            1.0f,
                            (1.0f - uReg) * (1.0f - vReg) * hr00 +
                            uReg * (1.0f - vReg) * hr10 +
                            (1.0f - uReg) * vReg * hr01 +
                            uReg * vReg * hr11);

                        const float noiseMod = sampleTerrainSplatNoise(wx, wy) * 0.72f;
                        const float layerF = std::clamp(
                            ((wz - startH) * 3.0f / rangeH) + noiseMod + slopeFactor * 1.55f,
                            0.0f,
                            3.0f);

                        D3D12NativeSceneVertex tv{};
                        tv.position[0] = localX;
                        tv.position[1] = localY;
                        tv.position[2] = wz;
                        tv.normal[0] = nx;
                        tv.normal[1] = ny;
                        tv.normal[2] = nz;
                        tv.uv[0] = wx * (1.0f / 16.0f);
                        tv.uv[1] = wy * (1.0f / 16.0f);

                        if (hasRealTerrainDetailTex)
                        {
                            const int seg = std::clamp(static_cast<int>(std::floor(layerF)), 0, 2);
                            const float frac = std::clamp(layerF - static_cast<float>(seg), 0.0f, 1.0f);
                            const float smoothT = frac * frac * (3.0f - 2.0f * frac);
                            float fw[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                            fw[seg] = 1.0f - smoothT;
                            fw[seg + 1] = smoothT;

                            int qw[4] = {
                                std::clamp(static_cast<int>(std::lround(fw[0] * 255.0f)), 0, 255),
                                std::clamp(static_cast<int>(std::lround(fw[1] * 255.0f)), 0, 255),
                                std::clamp(static_cast<int>(std::lround(fw[2] * 255.0f)), 0, 255),
                                std::clamp(static_cast<int>(std::lround(fw[3] * 255.0f)), 0, 255)};
                            const int qDiff = 255 - (qw[0] + qw[1] + qw[2] + qw[3]);
                            int domIdx = 0;
                            for (int ci = 1; ci < 4; ++ci)
                            {
                                if (qw[ci] > qw[domIdx]) domIdx = ci;
                            }
                            qw[domIdx] = std::clamp(qw[domIdx] + qDiff, 0, 255);

                            tv.color[0] = static_cast<std::uint8_t>(qw[0]);
                            tv.color[1] = static_cast<std::uint8_t>(qw[1]);
                            tv.color[2] = static_cast<std::uint8_t>(qw[2]);
                            tv.color[3] = static_cast<std::uint8_t>(qw[3]);
                        }
                        else
                        {
                            const float beachBlend = std::clamp((wz - (regWaterH - 1.0f)) / 5.5f, 0.0f, 1.0f);
                            const float sandR = 0.76f, sandG = 0.69f, sandB = 0.52f;
                            const float grassR = 0.36f, grassG = 0.55f, grassB = 0.28f;
                            const float rockR = 0.46f, rockG = 0.44f, rockB = 0.41f;
                            float rCol = sandR + (grassR - sandR) * beachBlend;
                            float gCol = sandG + (grassG - sandG) * beachBlend;
                            float bCol = sandB + (grassB - sandB) * beachBlend;
                            const float rockMix = std::min(1.0f, slopeFactor * 2.2f);
                            rCol += (rockR - rCol) * rockMix;
                            gCol += (rockG - gCol) * rockMix;
                            bCol += (rockB - bCol) * rockMix;
                            tv.color[0] = static_cast<std::uint8_t>(std::clamp(rCol * 255.0f, 0.0f, 255.0f));
                            tv.color[1] = static_cast<std::uint8_t>(std::clamp(gCol * 255.0f, 0.0f, 255.0f));
                            tv.color[2] = static_cast<std::uint8_t>(std::clamp(bCol * 255.0f, 0.0f, 255.0f));
                            tv.color[3] = 255u;
                        }
                        rState->cachedVerts.push_back(tv);
                    }
                }
                std::vector<float>().swap(sPadH);

                rState->cachedIndices.clear();
                rState->cachedIndices.reserve(
                    static_cast<std::size_t>(nxCount - 1u) * (nyCount - 1u) * 6u + 12u * (nxCount + nyCount));
                for (U32 gy = 0u; gy + 1u < nyCount; ++gy)
                {
                    for (U32 gx = 0u; gx + 1u < nxCount; ++gx)
                    {
                        const U32 i00 = gy * nxCount + gx;
                        const U32 i10 = i00 + 1u;
                        const U32 i01 = (gy + 1u) * nxCount + gx;
                        const U32 i11 = i01 + 1u;
                        rState->cachedIndices.push_back(i00);
                        rState->cachedIndices.push_back(i10);
                        rState->cachedIndices.push_back(i11);
                        rState->cachedIndices.push_back(i00);
                        rState->cachedIndices.push_back(i11);
                        rState->cachedIndices.push_back(i01);
                    }
                }

                // Add a 0.65m downward edge skirt along perimeter posts to prevent LOD T-junction cracks between neighbor sims.
                auto appendEdgeSkirt = [&](U32 count, auto getGridIndexFn, bool reverseWinding) {
                    if (count < 2u) return;
                    const U32 skirtBase = static_cast<U32>(rState->cachedVerts.size());
                    for (U32 k = 0u; k < count; ++k)
                    {
                        D3D12NativeSceneVertex sv = rState->cachedVerts[getGridIndexFn(k)];
                        sv.position[2] -= 0.65f;
                        rState->cachedVerts.push_back(sv);
                    }
                    for (U32 k = 0u; k + 1u < count; ++k)
                    {
                        const U32 t0 = getGridIndexFn(k);
                        const U32 t1 = getGridIndexFn(k + 1u);
                        const U32 b0 = skirtBase + k;
                        const U32 b1 = skirtBase + k + 1u;
                        if (!reverseWinding)
                        {
                            rState->cachedIndices.push_back(t0);
                            rState->cachedIndices.push_back(b0);
                            rState->cachedIndices.push_back(b1);
                            rState->cachedIndices.push_back(t0);
                            rState->cachedIndices.push_back(b1);
                            rState->cachedIndices.push_back(t1);
                        }
                        else
                        {
                            rState->cachedIndices.push_back(t0);
                            rState->cachedIndices.push_back(b1);
                            rState->cachedIndices.push_back(b0);
                            rState->cachedIndices.push_back(t0);
                            rState->cachedIndices.push_back(t1);
                            rState->cachedIndices.push_back(b1);
                        }
                    }
                };
                appendEdgeSkirt(nxCount, [&](U32 k) { return k; }, false);
                appendEdgeSkirt(nxCount, [&](U32 k) { return (nyCount - 1u) * nxCount + k; }, true);
                appendEdgeSkirt(nyCount, [&](U32 k) { return k * nxCount; }, true);
                appendEdgeSkirt(nyCount, [&](U32 k) { return k * nxCount + (nxCount - 1u); }, false);

                rState->lastOrigX = regOrigin.mV[0];
                rState->lastOrigY = regOrigin.mV[1];
                rState->lastGridStep = gridStep;
                rState->lastNeighborMask = neighborMask;
                rState->lastMeshHasRealTex = hasRealTerrainDetailTex;
                rState->lastStampCheckFrame = frameNum;
                rState->lastHeightAndCompStamp = computeTerrainStamp();
                if (curDist2D <= 80.0f)
                {
                    rState->lastBrushProbeStamp = computeTerrainLocalBrushStamp(
                        rState->lastBrushBaseX, rState->lastBrushBaseY);
                    rState->hasBrushProbeCell = true;
                }
                else
                {
                    rState->hasBrushProbeCell = false;
                }
                rState->hasCachedMesh = true;
                rState->arenaVertCount = static_cast<U32>(rState->cachedVerts.size());
                rState->arenaIdxCount = static_cast<U32>(rState->cachedIndices.size());
                rState->arenaGeneration = 0u;
            }

            bool terrInStaticArena = (rState->arenaGeneration == sStaticArenaGeneration);
            if (!terrInStaticArena &&
                !rState->cachedVerts.empty() &&
                rState->cachedIndices.size() >= 3u)
            {
                S32 allocTerrBaseVert = 0;
                U32 allocTerrFirstIdx = 0u;
                if (allocStaticArenaRawSpan(
                        rState->cachedVerts.data(),
                        static_cast<U32>(rState->cachedVerts.size()),
                        rState->cachedIndices.data(),
                        static_cast<U32>(rState->cachedIndices.size()),
                        allocTerrBaseVert,
                        allocTerrFirstIdx))
                {
                    rState->arenaBaseVert = allocTerrBaseVert;
                    rState->arenaVertCount = static_cast<U32>(rState->cachedVerts.size());
                    rState->arenaFirstIdx = allocTerrFirstIdx;
                    rState->arenaIdxCount = static_cast<U32>(rState->cachedIndices.size());
                    std::vector<D3D12NativeSceneVertex>().swap(rState->cachedVerts);
                    std::vector<U32>().swap(rState->cachedIndices);
                    rState->arenaGeneration = sStaticArenaGeneration;
                    terrInStaticArena = true;
                }
            }

            U32 outTerrFirstIdx = 0u;
            U32 outTerrIdxCount = 0u;
            S32 outTerrBaseVert = 0;
            if (terrInStaticArena)
            {
                outTerrFirstIdx = rState->arenaFirstIdx;
                outTerrIdxCount = rState->arenaIdxCount;
                outTerrBaseVert = rState->arenaBaseVert;
            }
            else if (!rState->cachedVerts.empty() &&
                     rState->cachedIndices.size() >= 3u &&
                     mergedVerts.size() + rState->cachedVerts.size() <= kMaxDirectNativeSceneVertices &&
                     mergedIndices.size() + rState->cachedIndices.size() <= kMaxDirectNativeSceneIndices)
            {
                outTerrBaseVert = static_cast<S32>(mergedVerts.size());
                outTerrFirstIdx = static_cast<U32>(mergedIndices.size());
                outTerrIdxCount = static_cast<U32>(rState->cachedIndices.size());
                mergedVerts.insert(mergedVerts.end(), rState->cachedVerts.begin(), rState->cachedVerts.end());
                mergedIndices.insert(mergedIndices.end(), rState->cachedIndices.begin(), rState->cachedIndices.end());
            }

            if (outTerrIdxCount >= 3u)
            {
                std::array<float, 16> terrWorldMatCamRel = identityCamRelMatrix;
                terrWorldMatCamRel[3] = regOrigin.mV[0] - camOriginArr[0];
                terrWorldMatCamRel[7] = regOrigin.mV[1] - camOriginArr[1];
                terrWorldMatCamRel[11] = -camOriginArr[2];

                constexpr std::size_t kFallbackLayer = 1u;
                D3D12NativeMeshDrawItem terrDraw{};
                terrDraw.drawId = 0u;
                terrDraw.firstIndex = outTerrFirstIdx;
                terrDraw.indexCount = outTerrIdxCount;
                terrDraw.baseVertex = outTerrBaseVert;
                terrDraw.textureSlot = rState->detailSlots[kFallbackLayer];
                terrDraw.normalTextureSlot = rState->detailNormalSlots[kFallbackLayer];
                terrDraw.ormTextureSlot = rState->detailOrmSlots[kFallbackLayer];
                terrDraw.emissiveTextureSlot = rState->detailEmissiveSlots[kFallbackLayer];
                terrDraw.materialFlags = rState->detailMatFlags[kFallbackLayer] | 2048u;
                terrDraw.pipelineKind = 0u;
                terrDraw.terrainRegionIndex = terrainRegIdx;
                terrDraw.isTerrain = true;
                terrDraw.useStaticArena = terrInStaticArena;
                // R84 (DXR 6.1): Provide static BLAS slice vertex count, terraforming revision, and
                // region bounding center/extents so terrain enters DXR TLAS reflections & indirect GI.
                terrDraw.dxrSliceVertexCount = terrInStaticArena ? rState->arenaVertCount : 0u;
                terrDraw.dxrSliceRevision =
                    static_cast<U32>((rState->lastHeightAndCompStamp ^ (rState->lastHeightAndCompStamp >> 32u)) & 0xFFFFFFFFu) | 1u;
                const float halfRegSpan = std::max(64.0f, regW * 0.5f);
                terrDraw.hasLocalCenter = true;
                terrDraw.localCenter = {halfRegSpan, halfRegSpan, 20.0f};
                terrDraw.worldHalfExtents = {halfRegSpan, halfRegSpan, 64.0f};
                terrDraw.staticWorldTransformHash = 0u;
                terrDraw.worldMatrixCamRel = terrWorldMatCamRel;
                terrDraw.baseColor = rState->detailBaseColors[kFallbackLayer];
                terrDraw.materialParams = rState->detailMatParams[kFallbackLayer];
                terrDraw.pbrEmissiveRgb = rState->detailEmissiveRgbs[kFallbackLayer];
                terrDraw.texCoordScaleBias = {
                    rState->detailTexScales[kFallbackLayer][0],
                    rState->detailTexScales[kFallbackLayer][1],
                    0.0f,
                    0.0f};
                pushMergedDraw(terrDraw, 0u);
                if (terrDraw.useStaticArena)
                {
                    ++staticArenaDrawsEmittedThisFrame;
                }
                staticVertsEmitted += rState->arenaVertCount;
                staticIndicesEmitted += outTerrIdxCount;
            }
        }

        // Prune stale region caches for disconnected distant sims (> 300 frames unseen).
        if (!sPerRegionTerrainCache.empty())
        {
            std::size_t writeIdx = 0u;
            for (std::size_t ri = 0u; ri < sPerRegionTerrainCache.size(); ++ri)
            {
                auto& entry = sPerRegionTerrainCache[ri];
                if (frameNum > entry.lastSeenFrame + 300u)
                {
                    if (entry.arenaGeneration == sStaticArenaGeneration)
                    {
                        retireStaticArenaRawSpan(
                            entry.arenaBaseVert,
                            entry.arenaVertCount,
                            entry.arenaFirstIdx,
                            entry.arenaIdxCount,
                            frameNum);
                    }
                    continue;
                }
                if (writeIdx != ri)
                {
                    sPerRegionTerrainCache[writeIdx] = std::move(entry);
                }
                ++writeIdx;
            }
            sPerRegionTerrainCache.resize(writeIdx);
        }
    }
    }
} // namespace firedodo_d3d12_scene
