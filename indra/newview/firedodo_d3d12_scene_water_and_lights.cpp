// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_scene_water_and_lights.cpp
 * @brief Water mesh/fog, edit gizmo handles, EEP sky params, and punctual lights pass (M4b).
 */

#include "llviewerprecompiledheaders.h"
#include "firedodo_d3d12_scene_water_and_lights_internal.h"
#include "firedodo_d3d12_scene_drawinfo_cache_internal.h"
#include "firedodo_d3d12_scene_rigged_helpers_internal.h"
#include "firedodo_weather_director.h"
#include "llagent.h"
#include "llsurface.h"
#include "llviewerregion.h"
#include "llwind.h"
#include "llenvironment.h"

extern void firedodoPublishDxrActivePunctualLightCount(std::uint32_t activeCount) noexcept;
extern void firedodoPublishDxrLightSlotSpan(std::uint32_t slotSpan) noexcept;
#include "llframetimer.h"
#include "llmaniprotate.h"
#include "llmanipscale.h"
#include "llmaniptranslate.h"
#include "llselectmgr.h"
#include "llsettingssky.h"
#include "llsettingswater.h"
#include "llsky.h"
#include "lltoolcomp.h"
#include "lltoolmgr.h"
#include "llviewercontrol.h"
#include "llviewerobjectlist.h"
#include "llviewertexturelist.h"
#include "llviewerwindow.h"
#include "llvosky.h"
#include "llvovolume.h"
#include "llworld.h"
#include "pipeline.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

extern bool gSnapshot;

namespace firedodo_d3d12_scene
{
    void firedodoSceneHarvestWaterSkyAndLights(
        const SceneWaterSkyLightsInput& in,
        SceneWaterSkyLightsOutput& out)
    {
        using namespace firedodo_d3d12_cutover;
        const U32 width = in.width;
        const U32 height = in.height;
        const float zFar = in.zFar;
        const float aspect = in.aspect;
        const U32 frameNum = in.frameNum;
        const auto& camOriginArr = in.camOriginArr;
        const LLVector3& up = in.up;
        const auto& viewProjMat = in.viewProjMat;
        const float waterHeight = in.waterHeight;
        const float cameraWaterHeight = in.cameraWaterHeight;
        const bool cameraInsideWaterExclusion = in.cameraInsideWaterExclusion;
        const bool regionChangedOrUnloaded = in.regionChangedOrUnloaded;
        const std::uint64_t sStaticArenaGeneration = in.staticArenaGeneration;
        const auto* completedEep = in.completedEep;
        auto* const skyTextureProof = in.skyTextureProof;
        const FiredodoWorldLightInput* light_input = in.lightInput;
        auto& mergedVerts = in.mergedVerts;
        auto& mergedIndices = in.mergedIndices;
        auto& mergedDraws = in.mergedDraws;
        U32& waterDrawsEmitted = in.waterDrawsEmitted;
        const auto& sActiveRegionWaterSpans = in.activeRegionWaterSpans;
        const auto& sFrameRegionWaterEntries = in.frameRegionWaterEntries;
        U32& sFrameWaterRegionDiscontinuitiesCount = in.frameWaterRegionDiscontinuitiesCount;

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

    // 3. Evaluate EEP Water Fog (every frame, unclamped #357 UW-2/UW-5) & Append 3D Water Surface Mesh
    static thread_local LLUUID sCachedWaterNormalAssetId;
    static thread_local U32 sCachedWaterNormalSlot = 3u;
    static thread_local U64 sCachedWaterNormalKey = 0u;
    static thread_local std::array<float, 4> sCachedWaterFogColor = {0.04f, 0.22f, 0.34f, 0.86f};
    static thread_local float sCachedWaterFogDensity = 0.0625f;
    const float cameraRelativeWaterDepth = cameraWaterHeight - camOriginArr[2];
    const bool isCamUnderwaterNow = cameraRelativeWaterDepth > 0.0f && !cameraInsideWaterExclusion;
    auto srgbToLinearWaterCh = [](float v) noexcept -> float {
        const float c = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
        return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    std::array<float, 3> frameWaterFogColorLinear = {0.003f, 0.045f, 0.095f};
    float frameWaterFogDensity = 0.0625f;
    float frameWaterFogDensityAbove = 0.0625f;
    float frameUnderWaterFogMod = 0.25f;
    std::array<float, 4> frameWaterWaveDirs = {1.05f, -0.42f, 1.11f, -1.16f};
    std::array<float, 4> frameWaterNormalAndFresnel = {2.0f, 2.0f, 0.40f, 0.50f};
    std::array<float, 4> frameWaterRefractAndBlur = {2.0f, 0.03f, 0.20f, 0.04f};
    const float frameWaterDepthDarkeningE0 = std::max(cameraRelativeWaterDepth, 0.0f);
    const std::array<float, 2> frameWaterDepthDarkening = {
        frameWaterDepthDarkeningE0,
        -cameraRelativeWaterDepth};
    {
        std::array<float, 4> waterFogColorSrgb = {0.04f, 0.22f, 0.34f, 0.94f};
        LLUUID wantWaterNormId;
        if (LLEnvironment::instanceExists())
        {
            LLSettingsWater::ptr_t pwater = LLEnvironment::instance().getCurrentWater();
            if (pwater)
            {
                const LLColor3 fogCol = pwater->getWaterFogColor();
                const float rSrgb = std::isfinite(fogCol.mV[0]) ? std::clamp(fogCol.mV[0], 0.0f, 1.0f) : 0.04f;
                const float gSrgb = std::isfinite(fogCol.mV[1]) ? std::clamp(fogCol.mV[1], 0.0f, 1.0f) : 0.22f;
                const float bSrgb = std::isfinite(fogCol.mV[2]) ? std::clamp(fogCol.mV[2], 0.0f, 1.0f) : 0.34f;
                waterFogColorSrgb = {rSrgb, gSrgb, bSrgb, 0.94f};
                frameWaterFogColorLinear = {
                    srgbToLinearWaterCh(rSrgb),
                    srgbToLinearWaterCh(gSrgb),
                    srgbToLinearWaterCh(bSrgb)};
                const F32 rawModDens = pwater->getModifiedWaterFogDensity(isCamUnderwaterNow);
                const F32 rawAboveDens = pwater->getModifiedWaterFogDensity(false);
                const F32 rawFogMod = pwater->getFogMod();
                frameWaterFogDensity = std::isfinite(rawModDens) ? std::max(0.0f, rawModDens) : 0.0625f;
                frameWaterFogDensityAbove = std::isfinite(rawAboveDens) ? std::max(0.0f, rawAboveDens) : 0.0625f;
                frameUnderWaterFogMod = std::isfinite(rawFogMod) ? std::max(0.0f, rawFogMod) : 0.25f;
                // R80 (A10): Capture full EEP LLSettingsWater wave, normal scale, Fresnel, refraction & blur parameters.
                const LLVector2 w1 = pwater->getWave1Dir();
                const LLVector2 w2 = pwater->getWave2Dir();
                const LLVector3 ns = pwater->getNormalScale();
                const F32 fScale = pwater->getFresnelScale();
                const F32 fOff = pwater->getFresnelOffset();
                const F32 sAbove = pwater->getScaleAbove();
                const F32 sBelow = pwater->getScaleBelow();
                const F32 bMult = pwater->getBlurMultiplier();
                frameWaterWaveDirs = {
                    std::isfinite(w1.mV[0]) ? std::clamp(w1.mV[0], -20.0f, 20.0f) : 1.05f,
                    std::isfinite(w1.mV[1]) ? std::clamp(w1.mV[1], -20.0f, 20.0f) : -0.42f,
                    std::isfinite(w2.mV[0]) ? std::clamp(w2.mV[0], -20.0f, 20.0f) : 1.11f,
                    std::isfinite(w2.mV[1]) ? std::clamp(w2.mV[1], -20.0f, 20.0f) : -1.16f};
                frameWaterNormalAndFresnel = {
                    std::isfinite(ns.mV[0]) ? std::clamp(ns.mV[0], 0.05f, 10.0f) : 2.0f,
                    std::isfinite(ns.mV[1]) ? std::clamp(ns.mV[1], 0.05f, 10.0f) : 2.0f,
                    std::isfinite(fScale) ? std::clamp(fScale, 0.0f, 1.0f) : 0.40f,
                    std::isfinite(fOff) ? std::clamp(fOff, 0.0f, 1.0f) : 0.50f};
                frameWaterRefractAndBlur = {
                    std::isfinite(ns.mV[2]) ? std::clamp(ns.mV[2], 0.05f, 10.0f) : 2.0f,
                    std::isfinite(sAbove) ? std::clamp(sAbove, 0.0f, 1.0f) : 0.03f,
                    std::isfinite(sBelow) ? std::clamp(sBelow, 0.0f, 1.0f) : 0.20f,
                    std::isfinite(bMult) ? std::clamp(bMult, -0.5f, 0.5f) : 0.04f};
                wantWaterNormId = pwater->getNormalMapID();
            }
            if (wantWaterNormId.isNull())
            {
                wantWaterNormId = LLSettingsWater::GetDefaultWaterNormalAssetId();
            }
        }
        bool needWaterNormResolve =
            wantWaterNormId != sCachedWaterNormalAssetId ||
            !firedodoIsWorldTexSrvSlot(sCachedWaterNormalSlot) ||
            !cachedWorldTextureSlotMatchesKey(sCachedWaterNormalSlot, sCachedWaterNormalKey);
        if (!needWaterNormResolve)
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(sCachedWaterNormalSlot);
            if (wi < kDirectNativeWorldTexSlotCount &&
                nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) < 256u)
            {
                needWaterNormResolve = true;
            }
        }
        if (needWaterNormResolve)
        {
            U32 waterNormalTexSlot = 3u;
            U64 waterNormalExpectedKey = 0u;
            if (wantWaterNormId.notNull())
            {
                if (LLViewerFetchedTexture* waterNormTex = LLViewerTextureManager::getFetchedTexture(
                        wantWaterNormId,
                        FTT_DEFAULT,
                        TRUE,
                        LLGLTexture::BOOST_HIGH,
                        LLViewerTexture::LOD_TEXTURE))
                {
                    if (waterNormTex->getID() != IMG_DEFAULT && waterNormTex->getBoostLevel() < LLGLTexture::BOOST_HIGH)
                    {
                        waterNormTex->setBoostLevel(LLGLTexture::BOOST_HIGH);
                    }
                    waterNormTex->addTextureStats(1024.0f * 1024.0f);
                    waterNormalExpectedKey = worldTextureKeyForTex(waterNormTex);
                    waterNormalTexSlot = resolveWorldTextureSrvSlot(waterNormTex, 3u, true, 0u, true);
                }
            }
            sCachedWaterNormalAssetId = wantWaterNormId;
            sCachedWaterNormalSlot = waterNormalTexSlot;
            sCachedWaterNormalKey = waterNormalExpectedKey;
        }
        else if (firedodoIsWorldTexSrvSlot(sCachedWaterNormalSlot))
        {
            touchWorldTexSlotFrame(sCachedWaterNormalSlot);
        }
        sCachedWaterFogColor = waterFogColorSrgb;
        sCachedWaterFogDensity = frameWaterFogDensity;
    }
    {
        auto& stWater = nativeCutoverState();
        stWater.waterHeight = waterHeight;
        stWater.eepWaterFogColorAndDensity = {
            sCachedWaterFogColor[0],
            sCachedWaterFogColor[1],
            sCachedWaterFogColor[2],
            sCachedWaterFogDensity};

        // Region Water 9C Step 3: Lazily stage 256x256 terrain heightfield for GPU SRV 8255u shallow-wave damping.
        static thread_local LLViewerRegion* sLastWaterTerrainRegion = nullptr;
        static thread_local U32 sLastWaterTerrainFrame = 0u;
        LLViewerRegion* curReg = gAgent.getRegion();
        if (curReg)
        {
            const LLVector3 regOrig = curReg->getOriginAgent();
            const float regW = std::max(curReg->getWidth(), 16.0f);
            const bool originMoved =
                std::fabs(regOrig.mV[VX] - stWater.waterTerrainRegionOriginXY[0]) > 0.5f ||
                std::fabs(regOrig.mV[VY] - stWater.waterTerrainRegionOriginXY[1]) > 0.5f ||
                std::fabs(regW - stWater.waterTerrainRegionSizeM) > 0.5f;
            if (curReg != sLastWaterTerrainRegion || regionChangedOrUnloaded || originMoved ||
                stWater.waterTerrainHeightsCpu.size() != 65536u ||
                (frameNum - sLastWaterTerrainFrame) >= 90u)
            {
                LLSurface& land = curReg->getLand();
                const S32 grids = land.getGridsPerEdge();
                if (grids >= 2)
                {
                    stWater.waterTerrainHeightsCpu.resize(65536u);
                    const float inv255 = 1.0f / 255.0f;
                    for (U32 ty = 0u; ty < 256u; ++ty)
                    {
                        const float ry = static_cast<float>(ty) * inv255 * (regW - 1.0f);
                        const U32 rowOff = ty * 256u;
                        for (U32 tx = 0u; tx < 256u; ++tx)
                        {
                            const float rx = static_cast<float>(tx) * inv255 * (regW - 1.0f);
                            const float h = land.resolveHeightRegion(rx, ry);
                            stWater.waterTerrainHeightsCpu[rowOff + tx] = std::isfinite(h) ? h : 0.0f;
                        }
                    }
                    stWater.waterTerrainRegionOriginXY = {regOrig.mV[VX], regOrig.mV[VY]};
                    stWater.waterTerrainRegionSizeM = regW;
                    ++stWater.waterTerrainCpuGen;
                    sLastWaterTerrainRegion = curReg;
                    sLastWaterTerrainFrame = frameNum;
                }
            }
        }
    }

    U32 waterDiscontinuitiesThisFrame = 0u;
    for (const auto& rwe : sFrameRegionWaterEntries)
    {
        if (rwe.waterLevelAndFlags[2] > 0.5f &&
            std::fabs(rwe.waterLevelAndFlags[0] - waterHeight) > 0.02f)
        {
            ++waterDiscontinuitiesThisFrame;
        }
    }
    sFrameWaterRegionDiscontinuitiesCount = waterDiscontinuitiesThisFrame;

    if (waterDrawsEmitted == 0u)
    {
        constexpr U32 kWaterGrid = 9u;
        const U32 waterNormalTexSlot = sCachedWaterNormalSlot;
        const std::array<float, 4> waterFogColor = sCachedWaterFogColor;
        const float waterFogDensity = sCachedWaterFogDensity;

        auto emitExactWaterRectPatch = [&](float minX, float minY, float spanX, float spanY, float patchWaterH, U32 gridN) {
            if (spanX <= 1.0f || spanY <= 1.0f || gridN < 2u) return;
            const U32 rwVertCount = gridN * gridN;
            const U32 rwIdxCount = (gridN - 1u) * (gridN - 1u) * 6u;
            if (mergedVerts.size() + rwVertCount > kMaxDirectNativeSceneVertices ||
                mergedIndices.size() + rwIdxCount > kMaxDirectNativeSceneIndices ||
                mergedDraws.size() >= kMaxDirectNativeSceneDraws)
            {
                return;
            }
            const U32 rwBaseVert = static_cast<U32>(mergedVerts.size());
            const U32 rwFirstIdx = static_cast<U32>(mergedIndices.size());
            const float rwCenterX = minX + 0.5f * spanX;
            const float rwCenterY = minY + 0.5f * spanY;
            const float rwStepX = spanX / static_cast<float>(gridN - 1u);
            const float rwStepY = spanY / static_cast<float>(gridN - 1u);
            for (U32 wyIdx = 0u; wyIdx < gridN; ++wyIdx)
            {
                for (U32 wxIdx = 0u; wxIdx < gridN; ++wxIdx)
                {
                    const float lx = (minX + static_cast<float>(wxIdx) * rwStepX) - rwCenterX;
                    const float ly = (minY + static_cast<float>(wyIdx) * rwStepY) - rwCenterY;
                    D3D12NativeSceneVertex wv{};
                    wv.position[0] = lx;
                    wv.position[1] = ly;
                    wv.position[2] = 0.0f;
                    wv.normal[2] = 1.0f;
                    wv.uv[0] = (rwCenterX + lx) * 0.0625f;
                    wv.uv[1] = (rwCenterY + ly) * 0.0625f;
                    wv.color[0] = 20u; wv.color[1] = 87u; wv.color[2] = 133u; wv.color[3] = 215u;
                    mergedVerts.push_back(wv);
                }
            }
            for (U32 wyIdx = 0u; wyIdx + 1u < gridN; ++wyIdx)
            {
                for (U32 wxIdx = 0u; wxIdx + 1u < gridN; ++wxIdx)
                {
                    const U32 i00 = wyIdx * gridN + wxIdx;
                    const U32 i10 = i00 + 1u;
                    const U32 i01 = (wyIdx + 1u) * gridN + wxIdx;
                    const U32 i11 = i01 + 1u;
                    mergedIndices.push_back(i00); mergedIndices.push_back(i10); mergedIndices.push_back(i11);
                    mergedIndices.push_back(i00); mergedIndices.push_back(i11); mergedIndices.push_back(i01);
                }
            }
            D3D12NativeMeshDrawItem rwDraw{};
            rwDraw.firstIndex = rwFirstIdx;
            rwDraw.indexCount = rwIdxCount;
            rwDraw.baseVertex = static_cast<S32>(rwBaseVert);
            rwDraw.textureSlot = waterNormalTexSlot;
            rwDraw.normalTextureSlot = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? waterNormalTexSlot : 0u;
            rwDraw.materialFlags = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? 1u : 0u;
            rwDraw.pipelineKind = 3u;
            rwDraw.isWater = true;
            rwDraw.hasLocalCenter = true;
            rwDraw.localCenter = {0.0f, 0.0f, 0.0f};
            rwDraw.worldHalfExtents = {0.5f * spanX, 0.5f * spanY, 0.5f};
            rwDraw.worldMatrixCamRel = {
                1.0f, 0.0f, 0.0f, rwCenterX - camOriginArr[0],
                0.0f, 1.0f, 0.0f, rwCenterY - camOriginArr[1],
                0.0f, 0.0f, 1.0f, patchWaterH - camOriginArr[2],
                0.0f, 0.0f, 0.0f, 1.0f};
            rwDraw.baseColor = waterFogColor;
            rwDraw.materialParams = {0.06f, 0.02f, waterFogDensity, patchWaterH};
            pushMergedDraw(rwDraw, 0u);
            ++waterDrawsEmitted;
        };

        if (waterDiscontinuitiesThisFrame > 0u && !sFrameRegionWaterEntries.empty())
        {
            // Section 9D: Neighbor regions have different water heights -> disable dense geometric waves
            // to guarantee zero vertical step tears across region boundaries.
            {
                auto& stWaterDisc = nativeCutoverState();
                stWaterDisc.denseWaterGridActive = false;
                stWaterDisc.denseWaterHalfExtentM = 0.0f;
            }
            // Multi-height regions present: emit exact non-overlapping per-region water patches
            // (zero cross-region Z interpolation, zero flooding of lower-water neighbor regions)
            // plus non-overlapping 256m void-ocean cells outside loaded regions.
            for (const auto& rwe : sFrameRegionWaterEntries)
            {
                if (rwe.waterLevelAndFlags[2] <= 0.5f) continue;
                emitExactWaterRectPatch(
                    rwe.regionOriginAndSize[0],
                    rwe.regionOriginAndSize[1],
                    rwe.regionOriginAndSize[2],
                    rwe.regionOriginAndSize[3],
                    rwe.waterLevelAndFlags[0],
                    kWaterGrid);
            }
            const float voidRadius = std::clamp(std::max(zFar + 256.0f, 768.0f), 512.0f, 2048.0f);
            const S32 minCellX = static_cast<S32>(std::floor((camOriginArr[0] - voidRadius) / 256.0f));
            const S32 maxCellX = static_cast<S32>(std::floor((camOriginArr[0] + voidRadius) / 256.0f));
            const S32 minCellY = static_cast<S32>(std::floor((camOriginArr[1] - voidRadius) / 256.0f));
            const S32 maxCellY = static_cast<S32>(std::floor((camOriginArr[1] + voidRadius) / 256.0f));
            for (S32 cy = minCellY; cy <= maxCellY; ++cy)
            {
                for (S32 cx = minCellX; cx <= maxCellX; ++cx)
                {
                    const float cMinX = static_cast<float>(cx) * 256.0f;
                    const float cMinY = static_cast<float>(cy) * 256.0f;
                    const float cMaxX = cMinX + 256.0f;
                    const float cMaxY = cMinY + 256.0f;
                    bool overlapsLoadedRegion = false;
                    for (const auto& rwe : sFrameRegionWaterEntries)
                    {
                        if (rwe.waterLevelAndFlags[2] <= 0.5f) continue;
                        const float rMinX = rwe.regionOriginAndSize[0];
                        const float rMinY = rwe.regionOriginAndSize[1];
                        const float rMaxX = rMinX + rwe.regionOriginAndSize[2];
                        const float rMaxY = rMinY + rwe.regionOriginAndSize[3];
                        if (cMinX < rMaxX - 0.5f && cMaxX > rMinX + 0.5f &&
                            cMinY < rMaxY - 0.5f && cMaxY > rMinY + 0.5f)
                        {
                            overlapsLoadedRegion = true;
                            break;
                        }
                    }
                    if (!overlapsLoadedRegion)
                    {
                        emitExactWaterRectPatch(cMinX, cMinY, 256.0f, 256.0f, waterHeight, 2u);
                    }
                }
            }
        }
        else
        {
            // Flat water plane has zero vertex wave displacement (waves are computed per-pixel in PSWaterMain);
            // a 9x9 grid (81 vertices, 384 indices) covering the camera & active same-level neighbor regions keeps PCIe upload minimal.
            const float kWaterOrigStep = std::max(4.0f, std::ceil(zFar / 24.0f));
            float maxNeighborWaterHalfSpan = 32.0f * kWaterOrigStep;
            for (const auto& rws : sActiveRegionWaterSpans)
            {
                if (std::fabs(rws.waterH - waterHeight) <= 0.02f)
                {
                    const float rwsMaxX = rws.origX + rws.width;
                    const float rwsMaxY = rws.origY + rws.width;
                    maxNeighborWaterHalfSpan = std::max({
                        maxNeighborWaterHalfSpan,
                        std::fabs(rws.origX - camOriginArr[0]) + 192.0f,
                        std::fabs(rwsMaxX - camOriginArr[0]) + 192.0f,
                        std::fabs(rws.origY - camOriginArr[1]) + 192.0f,
                        std::fabs(rwsMaxY - camOriginArr[1]) + 192.0f});
                }
            }
            const float kWaterHalfSpan = std::min(maxNeighborWaterHalfSpan, 4096.0f);
            const float kWaterStep = (2.0f * kWaterHalfSpan) / static_cast<float>(kWaterGrid - 1u);
            if (mergedVerts.size() + (kWaterGrid * kWaterGrid) <= kMaxDirectNativeSceneVertices &&
                mergedIndices.size() + ((kWaterGrid - 1u) * (kWaterGrid - 1u) * 6u) <= kMaxDirectNativeSceneIndices)
            {
                const U32 waterBaseVert = static_cast<U32>(mergedVerts.size());
                const U32 waterFirstIdx = static_cast<U32>(mergedIndices.size());
                const float snapWaterX = std::floor(camOriginArr[0] / kWaterOrigStep) * kWaterOrigStep;
                const float snapWaterY = std::floor(camOriginArr[1] / kWaterOrigStep) * kWaterOrigStep;

                static thread_local bool sHasCachedWaterGrid = false;
                static thread_local float sCachedWaterSnapX = -1e30f;
                static thread_local float sCachedWaterSnapY = -1e30f;
                static thread_local float sCachedWaterStep = 0.0f;
                static thread_local std::vector<D3D12NativeSceneVertex> sCachedWaterVerts;
                static thread_local std::vector<U32> sCachedWaterIndices;
                static thread_local std::uint64_t sWaterArenaGeneration = 0u;
                static thread_local S32 sWaterArenaBaseVert = 0;
                static thread_local U32 sWaterArenaFirstIdx = 0u;
                static thread_local U32 sWaterArenaIdxCount = 0u;

                if (!sHasCachedWaterGrid ||
                    std::fabs(snapWaterX - sCachedWaterSnapX) > 1e-3f ||
                    std::fabs(snapWaterY - sCachedWaterSnapY) > 1e-3f ||
                    std::fabs(kWaterStep - sCachedWaterStep) > 1e-3f ||
                    (sWaterArenaGeneration != sStaticArenaGeneration && sCachedWaterVerts.empty()))
                {
                    if (sWaterArenaGeneration == sStaticArenaGeneration)
                    {
                        retireStaticArenaRawSpan(
                            sWaterArenaBaseVert, kWaterGrid * kWaterGrid,
                            sWaterArenaFirstIdx, sWaterArenaIdxCount, frameNum);
                    }
                    sCachedWaterVerts.clear();
                    sCachedWaterVerts.reserve(kWaterGrid * kWaterGrid);
                    for (U32 wyIdx = 0u; wyIdx < kWaterGrid; ++wyIdx)
                    {
                        for (U32 wxIdx = 0u; wxIdx < kWaterGrid; ++wxIdx)
                        {
                            const float localWx = -kWaterHalfSpan + static_cast<float>(wxIdx) * kWaterStep;
                            const float localWy = -kWaterHalfSpan + static_cast<float>(wyIdx) * kWaterStep;
                            const float wx = snapWaterX + localWx;
                            const float wy = snapWaterY + localWy;
                            D3D12NativeSceneVertex wv{};
                            wv.position[0] = localWx;
                            wv.position[1] = localWy;
                            wv.position[2] = 0.0f;
                            wv.normal[0] = 0.0f;
                            wv.normal[1] = 0.0f;
                            wv.normal[2] = 1.0f;
                            wv.uv[0] = wx * 0.0625f;
                            wv.uv[1] = wy * 0.0625f;
                            wv.color[0] = 20u;
                            wv.color[1] = 87u;
                            wv.color[2] = 133u;
                            wv.color[3] = 215u;
                            sCachedWaterVerts.push_back(wv);
                        }
                    }
                    if (sCachedWaterIndices.empty())
                    {
                        sCachedWaterIndices.reserve((kWaterGrid - 1u) * (kWaterGrid - 1u) * 6u);
                        for (U32 wyIdx = 0u; wyIdx + 1u < kWaterGrid; ++wyIdx)
                        {
                            for (U32 wxIdx = 0u; wxIdx + 1u < kWaterGrid; ++wxIdx)
                            {
                                const U32 i00 = wyIdx * kWaterGrid + wxIdx;
                                const U32 i10 = i00 + 1u;
                                const U32 i01 = (wyIdx + 1u) * kWaterGrid + wxIdx;
                                const U32 i11 = i01 + 1u;
                                sCachedWaterIndices.push_back(i00);
                                sCachedWaterIndices.push_back(i10);
                                sCachedWaterIndices.push_back(i11);
                                sCachedWaterIndices.push_back(i00);
                                sCachedWaterIndices.push_back(i11);
                                sCachedWaterIndices.push_back(i01);
                            }
                        }
                    }
                    sCachedWaterSnapX = snapWaterX;
                    sCachedWaterSnapY = snapWaterY;
                    sCachedWaterStep = kWaterStep;
                    sHasCachedWaterGrid = true;
                    sWaterArenaGeneration = 0u;
                    sWaterArenaIdxCount = static_cast<U32>(sCachedWaterIndices.size());
                }
                bool waterInStaticArena = (sWaterArenaGeneration == sStaticArenaGeneration);
                if (!waterInStaticArena &&
                    allocStaticArenaRawSpan(
                        sCachedWaterVerts.data(), static_cast<U32>(sCachedWaterVerts.size()),
                        sCachedWaterIndices.data(), static_cast<U32>(sCachedWaterIndices.size()),
                        sWaterArenaBaseVert, sWaterArenaFirstIdx))
                {
                    // The arena allocator records copy spans for both recycled and
                    // appended data, including when other geometry was staged first.
                    sWaterArenaGeneration = sStaticArenaGeneration;
                    waterInStaticArena = true;
                    std::vector<D3D12NativeSceneVertex>().swap(sCachedWaterVerts);
                    std::vector<U32>().swap(sCachedWaterIndices);
                }
                S32 outWaterBaseVert = 0;
                U32 outWaterFirstIdx = 0u;
                U32 outWaterIdxCount = 0u;
                if (waterInStaticArena)
                {
                    outWaterBaseVert = sWaterArenaBaseVert;
                    outWaterFirstIdx = sWaterArenaFirstIdx;
                    outWaterIdxCount = sWaterArenaIdxCount;
                }
                else
                {
                    outWaterBaseVert = static_cast<S32>(waterBaseVert);
                    outWaterFirstIdx = waterFirstIdx;
                    outWaterIdxCount = static_cast<U32>(sCachedWaterIndices.size());
                    mergedVerts.insert(mergedVerts.end(), sCachedWaterVerts.begin(), sCachedWaterVerts.end());
                    mergedIndices.insert(mergedIndices.end(), sCachedWaterIndices.begin(), sCachedWaterIndices.end());
                }

                D3D12NativeMeshDrawItem waterDraw{};
                waterDraw.drawId = 0u;
                waterDraw.firstIndex = outWaterFirstIdx;
                waterDraw.indexCount = outWaterIdxCount;
                waterDraw.baseVertex = outWaterBaseVert;
                waterDraw.textureSlot = waterNormalTexSlot;
                waterDraw.normalTextureSlot = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? waterNormalTexSlot : 0u;
                waterDraw.materialFlags = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? 1u : 0u;
                waterDraw.pipelineKind = 3u;
                waterDraw.isWater = true;
                waterDraw.useStaticArena = waterInStaticArena;
                waterDraw.worldMatrixCamRel = {
                    1.0f, 0.0f, 0.0f, snapWaterX - camOriginArr[0],
                    0.0f, 1.0f, 0.0f, snapWaterY - camOriginArr[1],
                    0.0f, 0.0f, 1.0f, waterHeight - camOriginArr[2],
                    0.0f, 0.0f, 0.0f, 1.0f};
                waterDraw.baseColor = waterFogColor;
                waterDraw.materialParams = {0.06f, 0.02f, waterFogDensity, waterHeight};
                pushMergedDraw(waterDraw, 0u);
                ++waterDrawsEmitted;
            }

            // Region Water 9C Step 2 & 9D: Dense camera-following 161x161 (~1m spacing, +/-80m, 25,921 verts)
            // geometric wave grid uploaded ONCE to static GPU arena and translated in exact integer 1m steps.
            const auto weatherWaterSnap = firedodo_weather::readGlobalWeatherSnapshot();
            const bool wantDenseWaves =
                (weatherWaterSnap.active || weatherWaterSnap.enhancedEepActive) &&
                (weatherWaterSnap.waterWaveStrength > 1e-3f) &&
                (weatherWaterSnap.waterGeoWaveScale > 1e-3f);
            auto& stWaterDense = nativeCutoverState();
            if (wantDenseWaves)
            {
                constexpr U32 kDenseGrid = 161u; // 161x161 = 25,921 vertices, exact 1.0m spacing
                constexpr float kDenseHalfExtentM = 80.0f;
                const U32 kDenseVertCount = kDenseGrid * kDenseGrid;
                const U32 kDenseIdxCount = (kDenseGrid - 1u) * (kDenseGrid - 1u) * 6u;
                const float denseSnapX = std::floor(camOriginArr[0]);
                const float denseSnapY = std::floor(camOriginArr[1]);

                static thread_local std::uint64_t sDenseArenaGen = 0u;
                static thread_local S32 sDenseArenaBaseVert = 0;
                static thread_local U32 sDenseArenaFirstIdx = 0u;
                static thread_local U32 sDenseArenaIdxCount = 0u;

                bool denseInArena = (sDenseArenaGen == sStaticArenaGeneration && sDenseArenaIdxCount == kDenseIdxCount);
                if (!denseInArena)
                {
                    std::vector<D3D12NativeSceneVertex> denseVerts;
                    std::vector<U32> denseIndices;
                    denseVerts.reserve(kDenseVertCount);
                    denseIndices.reserve(kDenseIdxCount);
                    for (U32 wy = 0u; wy < kDenseGrid; ++wy)
                    {
                        const float ly = -kDenseHalfExtentM + static_cast<float>(wy);
                        for (U32 wx = 0u; wx < kDenseGrid; ++wx)
                        {
                            const float lx = -kDenseHalfExtentM + static_cast<float>(wx);
                            D3D12NativeSceneVertex dv{};
                            dv.position[0] = lx;
                            dv.position[1] = ly;
                            dv.position[2] = 0.0f;
                            dv.normal[0] = 0.0f;
                            dv.normal[1] = 0.0f;
                            dv.normal[2] = 1.0f;
                            dv.uv[0] = lx * 0.0625f;
                            dv.uv[1] = ly * 0.0625f;
                            dv.color[0] = 20u; dv.color[1] = 87u; dv.color[2] = 133u; dv.color[3] = 215u;
                            denseVerts.push_back(dv);
                        }
                    }
                    for (U32 wy = 0u; wy + 1u < kDenseGrid; ++wy)
                    {
                        for (U32 wx = 0u; wx + 1u < kDenseGrid; ++wx)
                        {
                            const U32 i00 = wy * kDenseGrid + wx;
                            const U32 i10 = i00 + 1u;
                            const U32 i01 = (wy + 1u) * kDenseGrid + wx;
                            const U32 i11 = i01 + 1u;
                            denseIndices.push_back(i00); denseIndices.push_back(i10); denseIndices.push_back(i11);
                            denseIndices.push_back(i00); denseIndices.push_back(i11); denseIndices.push_back(i01);
                        }
                    }
                    if (allocStaticArenaRawSpan(
                            denseVerts.data(), kDenseVertCount,
                            denseIndices.data(), kDenseIdxCount,
                            sDenseArenaBaseVert, sDenseArenaFirstIdx))
                    {
                        sDenseArenaGen = sStaticArenaGeneration;
                        sDenseArenaIdxCount = kDenseIdxCount;
                        denseInArena = true;
                    }
                }

                if (denseInArena && mergedDraws.size() < kMaxDirectNativeSceneDraws)
                {
                    D3D12NativeMeshDrawItem denseDraw{};
                    denseDraw.drawId = 0u;
                    denseDraw.firstIndex = sDenseArenaFirstIdx;
                    denseDraw.indexCount = sDenseArenaIdxCount;
                    denseDraw.baseVertex = sDenseArenaBaseVert;
                    denseDraw.textureSlot = waterNormalTexSlot;
                    denseDraw.normalTextureSlot = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? waterNormalTexSlot : 0u;
                    denseDraw.materialFlags = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? 1u : 0u;
                    denseDraw.pipelineKind = 3u;
                    denseDraw.isWater = true;
                    denseDraw.useStaticArena = true;
                    denseDraw.hasLocalCenter = true;
                    denseDraw.localCenter = {0.0f, 0.0f, 0.0f};
                    denseDraw.worldHalfExtents = {kDenseHalfExtentM, kDenseHalfExtentM, 1.0f};
                    denseDraw.worldMatrixCamRel = {
                        1.0f, 0.0f, 0.0f, denseSnapX - camOriginArr[0],
                        0.0f, 1.0f, 0.0f, denseSnapY - camOriginArr[1],
                        0.0f, 0.0f, 1.0f, waterHeight - camOriginArr[2],
                        0.0f, 0.0f, 0.0f, 1.0f};
                    denseDraw.baseColor = waterFogColor;
                    // materialParams[0] = 1.0f tags this draw as the dense geometric wave grid in VS & PS!
                    denseDraw.materialParams = {1.0f, 0.02f, waterFogDensity, waterHeight};
                    pushMergedDraw(denseDraw, 0u);
                    ++waterDrawsEmitted;

                    stWaterDense.denseWaterAnchorXY = {denseSnapX, denseSnapY};
                    stWaterDense.denseWaterHalfExtentM = kDenseHalfExtentM;
                    stWaterDense.denseWaterGridActive = true;
                }
                else
                {
                    stWaterDense.denseWaterGridActive = false;
                    stWaterDense.denseWaterHalfExtentM = 0.0f;
                }
            }
            else
            {
                stWaterDense.denseWaterGridActive = false;
                stWaterDense.denseWaterHalfExtentM = 0.0f;
            }
        }
    }

    auto& uiRecorder = FiredodoD3D12UiBatchRecorder::instance();
    uiRecorder.beginUiFrame(
        std::max<U32>(1u, width),
        std::max<U32>(1u, height));
    // These triangles are the first batch so the presenter can draw just the handles under shared UI.
    U32& moveHandleTriangles = out.moveHandleTriangles;
    moveHandleTriangles = 0u;
    U32& rotateHandleTriangles = out.rotateHandleTriangles;
    rotateHandleTriangles = 0u;
    U32& scaleHandleTriangles = out.scaleHandleTriangles;
    scaleHandleTriangles = 0u;
    if (!gSnapshot && gViewerWindow &&
        gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
    {
        auto& selectMgr = LLSelectMgr::instance();
        const auto selection = selectMgr.getSelection();
        if (!selection->isEmpty() && selection->getSelectType() != SELECT_TYPE_HUD)
        {
            const auto* tool = LLToolMgr::instance().getCurrentTool();
            auto* translate = LLToolCompTranslate::instanceExists() ? LLToolCompTranslate::getInstance() : nullptr;
            auto* rotate = LLToolCompRotate::instanceExists() ? LLToolCompRotate::getInstance() : nullptr;
            auto* scale = LLToolCompScale::instanceExists() ? LLToolCompScale::getInstance() : nullptr;
            if (tool && (tool == translate || tool == rotate || tool == scale))
            {
                bool canMove = false;
                bool canModify = false;
                selectMgr.selectGetEditMoveLinksetPermissions(canMove, canModify);
                const F32 viewportScale[] = {
                    static_cast<F32>(width) / static_cast<F32>(std::max(1, gViewerWindow->getWindowWidthRaw())),
                    static_cast<F32>(height) / static_cast<F32>(std::max(1, gViewerWindow->getWindowHeightRaw())),
                    1.f};
                const LLRect viewport = gViewerWindow->getWorldViewRectRaw();
                const auto recordHandles = [&](const auto& vertices) -> U32 {
                    if (vertices.count != 0u && uiRecorder.recordUiBatch(LLRender::TRIANGLES, vertices.count,
                            vertices.positions.data(), nullptr, vertices.colors.data(), 0u, nullptr, viewportScale,
                            nullptr, false))
                    {
                        return vertices.count / 3u;
                    }
                    return 0u;
                };
                if (tool == scale)
                {
                    if (canModify)
                    {
                        if (auto* manip = dynamic_cast<LLManipScale*>(scale->getCurrentTool()))
                        {
                            scaleHandleTriangles = recordHandles(manip->collectNativeScaleHandles(viewport));
                        }
                    }
                }
                else if (canMove || selectMgr.isMovableAvatarSelected())
                {
                    if (tool == translate)
                    {
                        if (auto* manip = dynamic_cast<LLManipTranslate*>(translate->getCurrentTool()))
                        {
                            moveHandleTriangles = recordHandles(manip->collectNativeMoveHandles(viewport));
                        }
                    }
                    else if (auto* manip = dynamic_cast<LLManipRotate*>(rotate->getCurrentTool()))
                    {
                        rotateHandleTriangles = recordHandles(manip->collectNativeRotateHandles(viewport));
                    }
                }
            }
        }
    }
    out.tStep2cEnd = std::chrono::steady_clock::now();

    static thread_local U64 sCachedEepRegionHandle = 0u;
    static thread_local std::array<float, 3> sCachedSunDirection = {0.351123f, 0.451444f, 0.822632f};
    static thread_local std::array<float, 4> sCachedEepSunColorAndIntensity = {0.52f, 0.50f, 0.46f, 2.0f};
    static thread_local std::array<float, 4> sCachedEepAmbientColorAndProbeAmb = {0.44f, 0.46f, 0.50f, 0.0f};
    static thread_local std::array<float, 4> sCachedEepSkyZenithAndMoon = {0.24f, 0.34f, 0.58f, 0.0f};
    static thread_local std::array<float, 4> sCachedEepSkyHorizonAndHaze = {0.78f, 0.93f, 1.34f, 1.0f};
    static thread_local std::array<float, 4> sCachedEepCloudColorAndDensity = {1.15f, 1.20f, 1.28f, 0.27f};
    static thread_local std::array<float, 3> sCachedProbeLinearSun = {0.32f, 0.34f, 0.40f};
    static thread_local std::array<float, 3> sCachedProbeLinearAmb = {0.42f, 0.43f, 0.45f};
    static thread_local std::array<float, 3> sCachedProbeLinearSky = {0.75f, 0.84f, 1.12f};
    {
        const LLViewerRegion* curEepReg = gAgent.getRegion();
        const U64 curEepRegionHandle = curEepReg ? curEepReg->getHandle() : 0u;
        if (curEepRegionHandle != 0u && sCachedEepRegionHandle != 0u && curEepRegionHandle != sCachedEepRegionHandle)
        {
            // Reset thread-local fallback EEP lighting on region teleport so departed sim lighting
            // never persists if the new region's sky pointer is transiently unavailable.
            sCachedSunDirection = {0.351123f, 0.451444f, 0.822632f};
            sCachedEepSunColorAndIntensity = {0.52f, 0.50f, 0.46f, 2.0f};
            sCachedEepAmbientColorAndProbeAmb = {0.44f, 0.46f, 0.50f, 0.0f};
            sCachedEepSkyZenithAndMoon = {0.24f, 0.34f, 0.58f, 0.0f};
            sCachedEepSkyHorizonAndHaze = {0.78f, 0.93f, 1.34f, 1.0f};
            sCachedEepCloudColorAndDensity = {1.15f, 1.20f, 1.28f, 0.27f};
            sCachedProbeLinearSun = {0.32f, 0.34f, 0.40f};
            sCachedProbeLinearAmb = {0.42f, 0.43f, 0.45f};
            sCachedProbeLinearSky = {0.75f, 0.84f, 1.12f};
        }
        if (curEepRegionHandle != 0u)
        {
            sCachedEepRegionHandle = curEepRegionHandle;
        }
    }
    static thread_local LLUUID sCachedCloudNoiseAssetId;
    static thread_local const LLViewerTexture* sCachedCloudNoiseVoPtr = nullptr;
    static thread_local U32 sCachedCloudNoiseSlot = 0u;
    static thread_local U64 sCachedCloudNoiseKey = 0u;
    static thread_local LLUUID sCachedSunTexAssetId;
    static thread_local const LLViewerTexture* sCachedSunTexVoPtr = nullptr;
    static thread_local U32 sCachedSunTexSlot = 0u;
    static thread_local U64 sCachedSunTexKey = 0u;
    static thread_local LLUUID sCachedMoonTexAssetId;
    static thread_local const LLViewerTexture* sCachedMoonTexVoPtr = nullptr;
    static thread_local U32 sCachedMoonTexSlot = 0u;
    static thread_local U64 sCachedMoonTexKey = 0u;
    static thread_local std::array<float, 2> sCachedCloudScrollXY = {0.0f, 0.0f};
    static thread_local std::array<float, 4> sCachedCloudScaleCovDensVar = {0.42f, 0.27f, 1.0f, 0.0f};
    static thread_local std::array<float, 3> sCachedLinearCloudColorRGB = {0.78f, 0.84f, 0.94f};
    static thread_local std::array<float, 3> sCachedMoonDirection = {0.0f, -0.45f, 0.89f};
    static thread_local std::array<float, 2> sCachedMoonPhaseAndBrightness = {0.5f, 0.5f};
    static thread_local float sCachedStarBrightness = 0.0f;
    static thread_local std::array<float, 4> sCachedSunBillboardUpAndScale = {0.0f, 0.0f, 1.0f, 1.0f};
    static thread_local std::array<float, 4> sCachedMoonBillboardUpAndScale = {0.0f, 0.0f, 1.0f, 1.0f};

    FiredodoEepSkyParams& frameEepSkyParams = out.frameEepSkyParams;
    frameEepSkyParams = FiredodoEepSkyParams{};
    frameEepSkyParams.waterFogColorLinear = frameWaterFogColorLinear;
    frameEepSkyParams.waterFogDensity = frameWaterFogDensityAbove;
    frameEepSkyParams.waterFogDensityAbove = frameWaterFogDensityAbove;
    frameEepSkyParams.underWaterFogMod = frameUnderWaterFogMod;
    frameEepSkyParams.waterDepthDarkeningE0 = frameWaterDepthDarkeningE0;
    frameEepSkyParams.waterDepthDarkening = frameWaterDepthDarkening;
    frameEepSkyParams.cameraUnderwater = isCamUnderwaterNow ? 1u : 0u;
    frameEepSkyParams.waterWaveDirs = frameWaterWaveDirs;
    frameEepSkyParams.waterNormalAndFresnel = frameWaterNormalAndFresnel;
    frameEepSkyParams.waterRefractAndBlur = frameWaterRefractAndBlur;
    bool& frameEepSkyParamsReady = out.frameEepSkyParamsReady;
    frameEepSkyParamsReady = false;

    if (LLEnvironment::instanceExists())
    {
        LLEnvironment& env = LLEnvironment::instance();
        LLSettingsSky::ptr_t psky = env.getCurrentSky();
        LLVector3 lightDir = psky ? psky->getLightDirection() : env.getLightDirection();
        const bool isSunUp = psky ? psky->getIsSunUp() : env.getIsSunUp();
        const bool isMoonUp = psky ? psky->getIsMoonUp() : env.getIsMoonUp();
        float lx = lightDir.mV[0];
        float ly = lightDir.mV[1];
        float lz = lightDir.mV[2];
        if (!std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(lz) ||
            (lx * lx + ly * ly + lz * lz) < 1e-4f)
        {
            const LLVector3 fallbackSun = psky ? psky->getSunDirection() : env.getSunDirection();
            lx = fallbackSun.mV[0];
            ly = fallbackSun.mV[1];
            lz = fallbackSun.mV[2];
        }
        if (lz < 0.0f)
        {
            const LLVector3 sunD = psky ? psky->getSunDirection() : env.getSunDirection();
            const LLVector3 moonD = psky ? psky->getMoonDirection() : env.getMoonDirection();
            if (sunD.mV[2] >= moonD.mV[2] && sunD.mV[2] > 0.0f)
            {
                lx = sunD.mV[0];
                ly = sunD.mV[1];
                lz = sunD.mV[2];
            }
            else if (moonD.mV[2] > 0.0f)
            {
                lx = moonD.mV[0];
                ly = moonD.mV[1];
                lz = moonD.mV[2];
            }
            else
            {
                lz = std::max(lz, 0.08f);
            }
        }
        const float len = std::sqrt(lx * lx + ly * ly + lz * lz);
        if (len > 1e-4f && std::isfinite(len))
        {
            sCachedSunDirection = {lx / len, ly / len, lz / len};
        }
        else
        {
            sCachedSunDirection = {0.351123f, 0.451444f, 0.822632f};
        }

        // True unforced celestial light direction for skyV/cloudsV (may dip slightly near horizon)
        std::array<float, 3> rawSkyLightNorm = sCachedSunDirection;
        if (std::isfinite(lightDir.mV[0]) && std::isfinite(lightDir.mV[1]) && std::isfinite(lightDir.mV[2]))
        {
            const float rawLen = std::sqrt(
                lightDir.mV[0] * lightDir.mV[0] +
                lightDir.mV[1] * lightDir.mV[1] +
                lightDir.mV[2] * lightDir.mV[2]);
            if (rawLen > 1e-4f && std::isfinite(rawLen))
            {
                rawSkyLightNorm = {lightDir.mV[0] / rawLen, lightDir.mV[1] / rawLen, lightDir.mV[2] / rawLen};
            }
        }

        const float clampedLightNormY = std::max(1e-4f, env.getClampedLightNorm().mV[1]);
        frameEepSkyParams.waterFogKS = 1.0f / std::max(clampedLightNormY, 0.3f);

        // Phase 1 Local Weather Director update (strictly zero-cost no-op when Use Shared Environment is active).
        static thread_local double sLastWeatherUpdateElapsed = -1.0;
        const double nowWeatherElapsed = static_cast<double>(LLFrameTimer::getElapsedSeconds());
        const float weatherDtSec = (sLastWeatherUpdateElapsed >= 0.0)
            ? std::clamp(static_cast<float>(nowWeatherElapsed - sLastWeatherUpdateElapsed), 0.0f, 0.25f)
            : 0.0f;
        sLastWeatherUpdateElapsed = nowWeatherElapsed;
        float regionWindX = 1.0f;
        float regionWindY = 0.25f;
        if (LLViewerRegion* windRegionp = gAgent.getRegion())
        {
            const LLVector3 avgWind = windRegionp->mWind.getAverage();
            if (avgWind.isFinite())
            {
                regionWindX = avgWind.mV[0];
                regionWindY = avgWind.mV[1];
            }
        }
        const firedodo_weather::FiredodoWeatherFrameSnapshot weatherSnap =
            firedodo_weather::updateWeatherDirectorFromViewerSettings(
                weatherDtSec, regionWindX, regionWindY, waterHeight);

        if (psky)
        {
            static LLCachedControl<bool> shouldAutoAdjust(gSavedSettings, "RenderSkyAutoAdjustLegacy", false);
            static LLCachedControl<F32> autoAdjustAmbientScale(gSavedSettings, "RenderSkyAutoAdjustAmbientScale", 0.75f);
            static LLCachedControl<F32> autoAdjustHdrScale(gSavedSettings, "RenderSkyAutoAdjustHDRScale", 2.0f);
            static LLCachedControl<F32> autoAdjustBlueHorizonScale(gSavedSettings, "RenderSkyAutoAdjustBlueHorizonScale", 1.0f);
            static LLCachedControl<F32> autoAdjustBlueDensityScale(gSavedSettings, "RenderSkyAutoAdjustBlueDensityScale", 1.0f);
            static LLCachedControl<F32> autoAdjustSunColorScale(gSavedSettings, "RenderSkyAutoAdjustSunColorScale", 1.0f);
            static LLCachedControl<bool> hdrEnabledCtrl(gSavedSettings, "RenderHDREnabled", true);
            static LLCachedControl<F32> sunlightHdrScaleCtrl(gSavedSettings, "RenderHDRSkySunlightScale", 1.5f);
            static LLCachedControl<F32> sunlightSdrScaleCtrl(gSavedSettings, "RenderSkySunlightScale", 1.5f);

            auto sanitizeNonNeg = [](float v, float fallback = 0.0f) noexcept -> float {
                return std::isfinite(v) ? std::max(0.0f, v) : fallback;
            };
            auto srgbToLinearCh = [](float v) noexcept -> float {
                const float c = std::isfinite(v) ? std::max(0.0f, v) : 0.0f;
                return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
            };
            auto hslLightness3 = [](float r, float g, float b) noexcept -> float {
                return 0.5f * (std::min({r, g, b}) + std::max({r, g, b}));
            };

            const bool autoAdjust = static_cast<bool>(shouldAutoAdjust) && psky->canAutoAdjust();
            const float skyGamma = llclamp(psky->getGamma(), 0.01f, 8.0f);
            const float rawProbeAmb = psky->getReflectionProbeAmbiance();
            const float skyProbeAmb = std::clamp(psky->getReflectionProbeAmbiance(autoAdjust), 0.0f, 4.0f);
            const float skyHdrScale = (rawProbeAmb != 0.0f)
                ? (std::sqrt(skyGamma) * 2.0f)
                : (autoAdjust ? std::clamp(static_cast<float>(autoAdjustHdrScale), 0.1f, 8.0f) : 1.0f);

            const LLColor3 rawSun = psky->getSunlightColor();
            const LLColor3 rawMoon = psky->getMoonlightColor();
            const LLColor4 rawTotalAmb = psky->getTotalAmbient();
            const LLColor3 rawBlueDen = psky->getBlueDensity();
            const LLColor3 rawBlueHor = psky->getBlueHorizon();
            const LLColor3 rawCloudCol = psky->getCloudColor();
            const LLColor3 cloudPosDens1 = psky->getCloudPosDensity1();
            const LLColor3 cloudPosDens2 = psky->getCloudPosDensity2();
            const LLColor3 rawGlow = psky->getGlow();

            float sunR = sanitizeNonNeg(rawSun.mV[0]);
            float sunG = sanitizeNonNeg(rawSun.mV[1]);
            float sunB = sanitizeNonNeg(rawSun.mV[2]);
            float moonR = sanitizeNonNeg(rawMoon.mV[0]);
            float moonG = sanitizeNonNeg(rawMoon.mV[1]);
            float moonB = sanitizeNonNeg(rawMoon.mV[2]);
            float ambR = sanitizeNonNeg(rawTotalAmb.mV[0]);
            float ambG = sanitizeNonNeg(rawTotalAmb.mV[1]);
            float ambB = sanitizeNonNeg(rawTotalAmb.mV[2]);
            float bdR = sanitizeNonNeg(rawBlueDen.mV[0], 0.2448f);
            float bdG = sanitizeNonNeg(rawBlueDen.mV[1], 0.4487f);
            float bdB = sanitizeNonNeg(rawBlueDen.mV[2], 0.7600f);
            float bhR = sanitizeNonNeg(rawBlueHor.mV[0], 0.4955f);
            float bhG = sanitizeNonNeg(rawBlueHor.mV[1], 0.4955f);
            float bhB = sanitizeNonNeg(rawBlueHor.mV[2], 0.6400f);

            if (rawProbeAmb == 0.0f && autoAdjust)
            {
                const float aScale = std::max(0.0f, static_cast<float>(autoAdjustAmbientScale));
                const float bhScale = std::max(0.0f, static_cast<float>(autoAdjustBlueHorizonScale));
                const float bdScale = std::max(0.0f, static_cast<float>(autoAdjustBlueDensityScale));
                const float sScale = std::max(0.0f, static_cast<float>(autoAdjustSunColorScale));
                ambR *= aScale; ambG *= aScale; ambB *= aScale;
                bhR *= bhScale; bhG *= bhScale; bhB *= bhScale;
                bdR *= bdScale; bdG *= bdScale; bdB *= bdScale;
                sunR *= sScale; sunG *= sScale; sunB *= sScale;
            }

            // #357 EEP-2: Unclamped stock Firestorm 7.2.5 atmospheric parameter ranges!
            const float hazeDensity = std::clamp(sanitizeNonNeg(psky->getHazeDensity(), 0.70f), 0.0f, 5.0f);
            const float hazeHorizon = std::clamp(sanitizeNonNeg(psky->getHazeHorizon(), 0.19f), 0.0f, 5.0f);
            const float densityMult = std::clamp(sanitizeNonNeg(psky->getDensityMultiplier(), 0.00018f), 1e-7f, 2.0f);
            const float distanceMult = std::clamp(sanitizeNonNeg(psky->getDistanceMultiplier(), 0.8f), 1e-4f, 1000.0f);
            const float maxY = std::clamp(sanitizeNonNeg(psky->getMaxY(), 1605.0f), 0.0f, 10000.0f);
            float cloudShadow = std::clamp(sanitizeNonNeg(psky->getCloudShadow(), 0.0f), 0.0f, 1.0f);
            float cldScale = std::clamp(sanitizeNonNeg(psky->getCloudScale(), 0.42f), 0.001f, 8.0f);
            float cldDens1 = std::clamp(sanitizeNonNeg(cloudPosDens1.mV[2], 1.0f), 0.0f, 4.0f);
            float cldRawR = std::clamp(sanitizeNonNeg(rawCloudCol.mV[0], 0.41f), 0.0f, 1.0f);
            float cldRawG = std::clamp(sanitizeNonNeg(rawCloudCol.mV[1], 0.41f), 0.0f, 1.0f);
            float cldRawB = std::clamp(sanitizeNonNeg(rawCloudCol.mV[2], 0.41f), 0.0f, 1.0f);

            if (weatherSnap.active)
            {
                firedodo_weather::EepLightingBlendValues weatherBlend{};
                weatherBlend.sunRgb = {sunR, sunG, sunB};
                weatherBlend.moonRgb = {moonR, moonG, moonB};
                weatherBlend.ambientRgb = {ambR, ambG, ambB};
                weatherBlend.cloudRawRgb = {cldRawR, cldRawG, cldRawB};
                weatherBlend.cloudShadow = cloudShadow;
                weatherBlend.cloudScale = cldScale;
                weatherBlend.cloudDensity1 = cldDens1;
                firedodo_weather::applyWeatherToEepLighting(weatherSnap, weatherBlend);
                sunR = weatherBlend.sunRgb[0];
                sunG = weatherBlend.sunRgb[1];
                sunB = weatherBlend.sunRgb[2];
                moonR = weatherBlend.moonRgb[0];
                moonG = weatherBlend.moonRgb[1];
                moonB = weatherBlend.moonRgb[2];
                ambR = weatherBlend.ambientRgb[0];
                ambG = weatherBlend.ambientRgb[1];
                ambB = weatherBlend.ambientRgb[2];
                cldRawR = weatherBlend.cloudRawRgb[0];
                cldRawG = weatherBlend.cloudRawRgb[1];
                cldRawB = weatherBlend.cloudRawRgb[2];
                cloudShadow = weatherBlend.cloudShadow;
                cldScale = weatherBlend.cloudScale;
                cldDens1 = weatherBlend.cloudDensity1;
            }

            const float cloudLayerWeight = (cldDens1 > 0.001f)
                ? std::clamp(cldDens1, 0.25f, 1.0f)
                : 1.0f;
            const float cloudCoverage = std::clamp(cloudShadow * cloudLayerWeight, 0.0f, 1.0f);
            const float moonBrightness = std::clamp(sanitizeNonNeg(psky->getMoonBrightness(), 0.5f), 0.0f, 2.0f);
            const float sunMoonGlowFactor = std::isfinite(psky->getSunMoonGlowFactor())
                ? std::max(0.0f, psky->getSunMoonGlowFactor())
                : (isSunUp ? 1.0f : 0.0f);
            const float glowX = std::isfinite(rawGlow.mV[0]) ? std::clamp(rawGlow.mV[0], 0.2f, 40.0f) : 18.0f;
            const float glowY = std::isfinite(rawGlow.mV[1]) ? rawGlow.mV[1] : 0.001f;
            const float glowZ = std::isfinite(rawGlow.mV[2]) ? std::clamp(rawGlow.mV[2], -10.0f, 10.0f) : -0.48f;

            LLVector3 rawSunDir = psky->getSunDirection();
            if (!rawSunDir.isFinite() || rawSunDir.magVecSquared() < 1e-6f) rawSunDir = env.getSunDirection();
            if (rawSunDir.normalize() < 1e-4f) rawSunDir.setVec(0.351123f, 0.451444f, 0.822632f);

            LLVector3 rawMoonDir = psky->getMoonDirection();
            if (!rawMoonDir.isFinite() || rawMoonDir.magVecSquared() < 1e-6f) rawMoonDir = env.getMoonDirection();
            if (rawMoonDir.normalize() < 1e-4f) rawMoonDir.setVec(-0.351123f, -0.451444f, 0.822632f);
            sCachedMoonDirection = {rawMoonDir.mV[0], rawMoonDir.mV[1], rawMoonDir.mV[2]};

            // #357 EEP-5: Exact daytime star gate (0.0 when sun is up, smooth horizon fade at dusk/dawn)
            const float starHorizonFade = std::clamp(-rawSunDir.mV[2] * 4.0f, 0.0f, 1.0f);
            const float starBrightness = isSunUp
                ? 0.0f
                : std::clamp((sanitizeNonNeg(psky->getStarBrightness(), 0.0f) / 500.0f) * starHorizonFade, 0.0f, 2.0f);

            // Exact stock skyV.glsl (lines 104-165) + skyF.glsl (lines 114-115: color *= 2.0, clamp 0..5)
            auto evalStockSkySrgb2x = [&](float dirZ, float relPosLightDot, bool desaturateForProbe) noexcept -> std::array<float, 3> {
                float useBdR = bdR, useBdG = bdG, useBdB = bdB;
                float useBhR = bhR, useBhG = bhG, useBhB = bhB;
                float useSunR = isSunUp ? sunR : (moonR * 0.7f);
                float useSunG = isSunUp ? sunG : (moonG * 0.7f);
                float useSunB = isSunUp ? sunB : (moonB * 0.7f);
                float useAmbR = ambR, useAmbG = ambG, useAmbB = ambB;
                if (!isSunUp && !isMoonUp)
                {
                    useSunR = 0.0f; useSunG = 0.0f; useSunB = 0.0f;
                }
                if (desaturateForProbe)
                {
                    const float bdLum = hslLightness3(useBdR, useBdG, useBdB);
                    const float bhLum = hslLightness3(useBhR, useBhG, useBhB);
                    const float sunLum = hslLightness3(useSunR, useSunG, useSunB);
                    const float ambLum = hslLightness3(useAmbR, useAmbG, useAmbB) * 0.35f;
                    useBdR = useBdG = useBdB = bdLum;
                    useBhR = useBhG = useBhB = bhLum;
                    useSunR = useSunG = useSunB = sunLum;
                    useAmbR = useAmbG = useAmbB = ambLum;
                }

                const float laR = (useBdR + hazeDensity * 0.25f) * (densityMult * maxY);
                const float laG = (useBdG + hazeDensity * 0.25f) * (densityMult * maxY);
                const float laB = (useBdB + hazeDensity * 0.25f) * (densityMult * maxY);

                const float chR = std::max(1e-6f, std::fabs(useBdR) + std::fabs(hazeDensity));
                const float chG = std::max(1e-6f, std::fabs(useBdG) + std::fabs(hazeDensity));
                const float chB = std::max(1e-6f, std::fabs(useBdB) + std::fabs(hazeDensity));
                const float bwR = useBdR / chR, bwG = useBdG / chG, bwB = useBdB / chB;
                const float hwR = hazeDensity / chR, hwG = hazeDensity / chG, hwB = hazeDensity / chB;

                const float clampedDirZ = std::max(0.02f, dirZ);
                const float offAxis = 1.0f / std::max(1e-6f, clampedDirZ + clampedLightNormY);
                float slR = useSunR * std::exp(-std::clamp(laR * offAxis, 0.0f, 16.0f));
                float slG = useSunG * std::exp(-std::clamp(laG * offAxis, 0.0f, 16.0f));
                float slB = useSunB * std::exp(-std::clamp(laB * offAxis, 0.0f, 16.0f));

                const float relPosLen = std::min(32000.0f, maxY / clampedDirZ);
                const float densityDist = relPosLen * densityMult;
                const float transR = std::exp(-std::clamp(chR * densityDist, 0.0f, 20.0f));
                const float transG = std::exp(-std::clamp(chG * densityDist, 0.0f, 20.0f));
                const float transB = std::exp(-std::clamp(chB * densityDist, 0.0f, 20.0f));

                float hazeGlow = 0.0f;
                if (sunMoonGlowFactor >= 1.0f)
                {
                    const float hgAngle = std::max(0.001f, 1.0f - relPosLightDot) * glowX;
                    hazeGlow = sunMoonGlowFactor * (std::pow(hgAngle, glowZ) + 0.25f);
                }

                float colR = (useBhR * bwR * (slR + useAmbR) + (hazeHorizon * hwR) * (slR * hazeGlow + useAmbR)) * (1.0f - transR);
                float colG = (useBhG * bwG * (slG + useAmbG) + (hazeHorizon * hwG) * (slG * hazeGlow + useAmbG)) * (1.0f - transG);
                float colB = (useBhB * bwB * (slB + useAmbB) + (hazeHorizon * hwB) * (slB * hazeGlow + useAmbB)) * (1.0f - transB);

                const float ambBelowR = useAmbR + std::max(0.0f, 1.0f - useAmbR) * cloudShadow * 0.5f;
                const float ambBelowG = useAmbG + std::max(0.0f, 1.0f - useAmbG) * cloudShadow * 0.5f;
                const float ambBelowB = useAmbB + std::max(0.0f, 1.0f - useAmbB) * cloudShadow * 0.5f;
                const float slBelowScale = std::max(0.0f, 1.0f - cloudShadow);
                const float slbR = slR * slBelowScale, slbG = slG * slBelowScale, slbB = slB * slBelowScale;

                const float belowR = useBhR * bwR * (slbR + ambBelowR) + (hazeHorizon * hwR) * (slbR * hazeGlow + ambBelowR);
                const float belowG = useBhG * bwG * (slbG + ambBelowG) + (hazeHorizon * hwG) * (slbG * hazeGlow + ambBelowG);
                const float belowB = useBhB * bwB * (slbB + ambBelowB) + (hazeHorizon * hwB) * (slbB * hazeGlow + ambBelowB);

                const float blendBelowR = 1.0f - std::sqrt(std::sqrt(transR));
                const float blendBelowG = 1.0f - std::sqrt(std::sqrt(transG));
                const float blendBelowB = 1.0f - std::sqrt(std::sqrt(transB));

                colR += (belowR - colR) * blendBelowR;
                colG += (belowG - colG) * blendBelowG;
                colB += (belowB - colB) * blendBelowB;

                return {
                    std::clamp(colR * 2.0f, 0.0f, 5.0f),
                    std::clamp(colG * 2.0f, 0.0f, 5.0f),
                    std::clamp(colB * 2.0f, 0.0f, 5.0f)};
            };

            const auto zenSkySrgb = evalStockSkySrgb2x(1.0f, std::clamp(sCachedSunDirection[2] * 0.45f, -1.0f, 1.0f), false);
            const auto horSkySrgb = evalStockSkySrgb2x(0.025f, 0.0f, false);
            const auto midSkySrgb = evalStockSkySrgb2x(0.42f, 0.0f, false);
            const auto probeSkyNeutSrgb = evalStockSkySrgb2x(0.42f, 0.0f, true);

            // Direct surface sun/moonlight matching setupHWLights + atmosphericsFuncs.glsl
            float hwSunR = sunR, hwSunG = sunG, hwSunB = sunB;
            const float maxSunC = std::max({hwSunR, hwSunG, hwSunB});
            if (maxSunC > 1.0f) { hwSunR /= maxSunC; hwSunG /= maxSunC; hwSunB /= maxSunC; }
            float hwMoonR = moonR, hwMoonG = moonG, hwMoonB = moonB;
            const float maxMoonC = std::max({hwMoonR, hwMoonG, hwMoonB});
            if (maxMoonC > 1.0f) { hwMoonR /= maxMoonC; hwMoonG /= maxMoonC; hwMoonB /= maxMoonC; }

            const float attenSurfScale = (densityMult * maxY) / clampedLightNormY;
            const float attenR = std::exp(-std::clamp((bdR + hazeDensity * 0.25f) * attenSurfScale, 0.0f, 8.0f));
            const float attenG = std::exp(-std::clamp((bdG + hazeDensity * 0.25f) * attenSurfScale, 0.0f, 8.0f));
            const float attenB = std::exp(-std::clamp((bdB + hazeDensity * 0.25f) * attenSurfScale, 0.0f, 8.0f));

            float directR = 0.06f, directG = 0.07f, directB = 0.10f;
            if (isSunUp)
            {
                directR = hwSunR * attenR;
                directG = hwSunG * attenG;
                directB = hwSunB * attenB;
            }
            else if (isMoonUp)
            {
                const float mScale = 0.35f * moonBrightness;
                directR = hwMoonR * attenR * mScale;
                directG = hwMoonG * attenG * mScale;
                directB = hwMoonB * attenB * mScale;
            }

            float tmpAmbR = ambR + std::max(0.0f, 1.0f - ambR) * cloudShadow * 0.5f;
            float tmpAmbG = ambG + std::max(0.0f, 1.0f - ambG) * cloudShadow * 0.5f;
            float tmpAmbB = ambB + std::max(0.0f, 1.0f - ambB) * cloudShadow * 0.5f;
            const float surfAmbR = std::clamp(std::pow(std::max(1e-4f, tmpAmbR), 0.90f) * 0.57f * 1.5f, 0.02f, 1.50f);
            const float surfAmbG = std::clamp(std::pow(std::max(1e-4f, tmpAmbG), 0.90f) * 0.57f * 1.5f, 0.02f, 1.50f);
            const float surfAmbB = std::clamp(std::pow(std::max(1e-4f, tmpAmbB), 0.90f) * 0.57f * 1.5f, 0.02f, 1.50f);

            const float cldIllumR = (isSunUp ? (directR + ambR) : (directR + ambR * 0.65f)) * 2.0f;
            const float cldIllumG = (isSunUp ? (directG + ambG) : (directG + ambG * 0.65f)) * 2.0f;
            const float cldIllumB = (isSunUp ? (directB + ambB) : (directB + ambB * 0.65f)) * 2.0f;
            const float cldR = std::clamp(cldRawR * cldIllumR, 0.0f, 5.0f);
            const float cldG = std::clamp(cldRawG * cldIllumG, 0.0f, 5.0f);
            const float cldB = std::clamp(cldRawB * cldIllumB, 0.0f, 5.0f);

            const float fogStrength = std::clamp(hazeDensity * distanceMult * 0.90f, 0.0f, 5.0f);
            const float signedSkyHdrScale = isSunUp
                ? std::max(0.06f, skyHdrScale)
                : -std::max(0.06f, skyHdrScale);

            sCachedEepSunColorAndIntensity = {directR, directG, directB, signedSkyHdrScale};
            sCachedEepAmbientColorAndProbeAmb = {surfAmbR, surfAmbG, surfAmbB, skyProbeAmb};
            sCachedEepSkyZenithAndMoon = {zenSkySrgb[0], zenSkySrgb[1], zenSkySrgb[2], starBrightness};
            sCachedEepSkyHorizonAndHaze = {horSkySrgb[0], horSkySrgb[1], horSkySrgb[2], fogStrength};
            sCachedEepCloudColorAndDensity = {cldR, cldG, cldB, cloudCoverage};

            // Coherent linear HDR lighting inputs for CutoverProbeRuntime (R16G16B16A16_FLOAT local probe capture)
            const float sunScaleHdr = static_cast<bool>(hdrEnabledCtrl)
                ? std::max(0.1f, static_cast<float>(sunlightHdrScaleCtrl))
                : std::max(0.1f, static_cast<float>(sunlightSdrScaleCtrl));
            const float probeSkyNeutLin = srgbToLinearCh(probeSkyNeutSrgb[0]) * skyHdrScale;
            const float midSkyLinR = srgbToLinearCh(midSkySrgb[0]) * skyHdrScale;
            const float midSkyLinG = srgbToLinearCh(midSkySrgb[1]) * skyHdrScale;
            const float midSkyLinB = srgbToLinearCh(midSkySrgb[2]) * skyHdrScale;
            sCachedProbeLinearSky = {
                probeSkyNeutLin * 0.78f + midSkyLinR * 0.22f,
                probeSkyNeutLin * 0.78f + midSkyLinG * 0.22f,
                probeSkyNeutLin * 0.78f + midSkyLinB * 0.22f};
            sCachedProbeLinearSun = {
                srgbToLinearCh(directR) * sunScaleHdr * 0.48f,
                srgbToLinearCh(directG) * sunScaleHdr * 0.48f,
                srgbToLinearCh(directB) * sunScaleHdr * 0.48f};
            const float probeBounceAmb = std::max(0.02f, probeSkyNeutLin * 0.45f);
            sCachedProbeLinearAmb = {probeBounceAmb, probeBounceAmb, probeBounceAmb};

            const U64 currentEepRevision = env.getSkyLightingUniformRevision();
            const auto skyTextureSource = selectWorldEepSkyTextureSource(
                completedEep, currentEepRevision, skyTextureProof && skyTextureProof->forceLegacy);
            const bool useTypedSkyTextures = skyTextureSource == FiredodoWorldEepSkyTextureSource::Typed;
            if (skyTextureProof)
            {
                skyTextureProof->currentRevision = currentEepRevision;
                skyTextureProof->source = skyTextureSource;
            }

            auto resolveCachedSkyTexSlot = [&](
                LLViewerTexture* sourceTexture,
                const LLUUID& assetId,
                LLUUID& ioCachedAssetId,
                const LLViewerTexture*& ioCachedSource,
                U32& ioCachedSlot,
                U64& ioCachedKey,
                FiredodoWorldEepSkyTextureRoleProof* proof) {
                if (proof) proof->requestedId = assetId;
                if (!sourceTexture && assetId.isNull())
                {
                    ioCachedAssetId.setNull();
                    ioCachedSource = nullptr;
                    ioCachedSlot = 0u;
                    ioCachedKey = 0u;
                    return;
                }
                bool needResolve =
                    assetId != ioCachedAssetId ||
                    sourceTexture != ioCachedSource ||
                    ioCachedKey == 0u ||
                    !firedodoIsWorldTexSrvSlot(ioCachedSlot) ||
                    !cachedWorldTextureSlotMatchesKey(ioCachedSlot, ioCachedKey);
                if (!needResolve)
                {
                    const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(ioCachedSlot);
                    if (wi < kDirectNativeWorldTexSlotCount &&
                        nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) < 512u)
                    {
                        needResolve = true;
                    }
                }
                if (!needResolve)
                {
                    touchWorldTexSlotFrame(ioCachedSlot);
                    if (proof)
                    {
                        proof->selectedId = sourceTexture ? sourceTexture->getID() : assetId;
                        proof->slot = ioCachedSlot;
                        proof->key = ioCachedKey;
                    }
                    return;
                }
                LLViewerTexture* useTex = sourceTexture;
                if (!useTex && assetId.notNull())
                {
                    if (proof) proof->requestedFetch = true;
                    useTex = LLViewerTextureManager::getFetchedTexture(
                        assetId,
                        FTT_DEFAULT,
                        TRUE,
                        LLGLTexture::BOOST_HIGH,
                        LLViewerTexture::LOD_TEXTURE);
                }
                if (!useTex || useTex->getID().isNull())
                {
                    ioCachedAssetId = assetId;
                    ioCachedSource = sourceTexture;
                    ioCachedSlot = 0u;
                    ioCachedKey = 0u;
                    return;
                }
                if (auto* fetched = dynamic_cast<LLViewerFetchedTexture*>(useTex))
                {
                    if (fetched->getID() != IMG_DEFAULT && fetched->getBoostLevel() < LLGLTexture::BOOST_HIGH)
                    {
                        fetched->setBoostLevel(LLGLTexture::BOOST_HIGH);
                    }
                    fetched->addTextureStats(512.0f * 512.0f);
                }
                else
                {
                    useTex->addTextureStats(512.0f * 512.0f);
                }
                ioCachedKey = worldTextureKeyForTex(useTex);
                const U32 slot = resolveWorldTextureSrvSlot(useTex, 0u, true, 512u, false, true);
                ioCachedSlot = firedodoIsWorldTexSrvSlot(slot) ? slot : 0u;
                ioCachedAssetId = assetId;
                ioCachedSource = sourceTexture;
                if (proof)
                {
                    proof->selectedId = useTex->getID();
                    proof->slot = ioCachedSlot;
                    proof->key = ioCachedKey;
                }
            };

            // Auxiliary cameras still have the active EEP settings even when
            // they do not receive the completed main-camera packet.
            const bool useLegacySkyTextures = skyTextureSource == FiredodoWorldEepSkyTextureSource::ForcedLegacy;
            if (useLegacySkyTextures) firedodoPublishLegacyEepSkyTextures(*psky);
            LLVOSky* voSky = useLegacySkyTextures ? gSky.mVOSkyp.get() : nullptr;
            auto* cloudProof = skyTextureProof ? &skyTextureProof->roles[0] : nullptr;
            auto* sunProof = skyTextureProof ? &skyTextureProof->roles[1] : nullptr;
            auto* moonProof = skyTextureProof ? &skyTextureProof->roles[2] : nullptr;
            const auto findSkyTexture = [&](const LLUUID& id, LLViewerTexture* (LLVOSky::*legacyLookup)() const,
                                            FiredodoWorldEepSkyTextureRoleProof* proof) -> LLViewerTexture* {
                if (useLegacySkyTextures)
                {
                    if (!voSky) return nullptr;
                    if (proof) proof->legacyLookup = true;
                    return (voSky->*legacyLookup)();
                }
                auto* texture = id.notNull() ? gTextureList.findImage(id, TEX_LIST_STANDARD) : nullptr;
                if (proof) proof->registryHit = texture != nullptr;
                return texture;
            };

            LLUUID cloudNoiseId = useTypedSkyTextures ? completedEep->skyTextureIds[0] : psky->getCloudNoiseTextureId();
            if (cloudNoiseId.isNull())
            {
                cloudNoiseId = LLSettingsSky::GetDefaultCloudNoiseTextureId();
            }
            const LLUUID sunTexId = useTypedSkyTextures ? completedEep->skyTextureIds[1] : psky->getSunTextureId();
            const bool hasCustomSunTex =
                sunTexId.notNull() &&
                sunTexId != LLSettingsSky::GetDefaultSunTextureId() &&
                sunTexId != LLSettingsSky::GetBlankSunTextureId();
            const LLUUID moonTexId = useTypedSkyTextures ? completedEep->skyTextureIds[2] : psky->getMoonTextureId();
            const bool hasCustomMoonTex = moonTexId.notNull();

            resolveCachedSkyTexSlot(
                findSkyTexture(cloudNoiseId, &LLVOSky::getCloudNoiseTex, cloudProof),
                cloudNoiseId,
                sCachedCloudNoiseAssetId,
                sCachedCloudNoiseVoPtr,
                sCachedCloudNoiseSlot,
                sCachedCloudNoiseKey,
                cloudProof);
            if (hasCustomSunTex)
            {
                resolveCachedSkyTexSlot(
                    findSkyTexture(sunTexId, &LLVOSky::getSunTex, sunProof),
                    sunTexId,
                    sCachedSunTexAssetId,
                    sCachedSunTexVoPtr,
                    sCachedSunTexSlot,
                    sCachedSunTexKey,
                    sunProof);
            }
            else
            {
                if (sunProof) sunProof->requestedId = sunTexId;
                sCachedSunTexAssetId.setNull();
                sCachedSunTexVoPtr = nullptr;
                sCachedSunTexSlot = 0u;
                sCachedSunTexKey = 0u;
            }
            if (hasCustomMoonTex)
            {
                resolveCachedSkyTexSlot(
                    findSkyTexture(moonTexId, &LLVOSky::getMoonTex, moonProof),
                    moonTexId,
                    sCachedMoonTexAssetId,
                    sCachedMoonTexVoPtr,
                    sCachedMoonTexSlot,
                    sCachedMoonTexKey,
                    moonProof);
            }
            else
            {
                if (moonProof) moonProof->requestedId = moonTexId;
                sCachedMoonTexAssetId.setNull();
                sCachedMoonTexVoPtr = nullptr;
                sCachedMoonTexSlot = 0u;
                sCachedMoonTexKey = 0u;
            }

            // #357 EEP-3/4 & SL-13084: exact LLEnvironment::getCloudScrollDelta() (-X flipped, zero fake drift when paused/0)
            const LLVector2 envScrollDelta = env.getCloudScrollDelta();
            const float envScrollX = std::isfinite(envScrollDelta.mV[0]) ? std::fmod(-envScrollDelta.mV[0], 100.0f) : 0.0f;
            const float envScrollY = std::isfinite(envScrollDelta.mV[1]) ? std::fmod(envScrollDelta.mV[1], 100.0f) : 0.0f;
            sCachedCloudScrollXY = {envScrollX, envScrollY};

            const float cldDens2 = std::clamp(sanitizeNonNeg(cloudPosDens2.mV[2], 0.125f), 0.0f, 4.0f);
            const float cldVar = std::clamp(sanitizeNonNeg(psky->getCloudVariance(), 0.0f), 0.0f, 2.0f);
            sCachedCloudScaleCovDensVar = {cldScale, cloudShadow, cldDens1, cldVar};
            sCachedLinearCloudColorRGB = {
                std::clamp(srgbToLinearCh(cldR * 0.5f) * skyHdrScale * 2.0f, 0.0f, 16.0f),
                std::clamp(srgbToLinearCh(cldG * 0.5f) * skyHdrScale * 2.0f, 0.0f, 16.0f),
                std::clamp(srgbToLinearCh(cldB * 0.5f) * skyHdrScale * 2.0f, 0.0f, 16.0f)};

            const float sunMoonDot = std::clamp(rawSunDir * rawMoonDir, -1.0f, 1.0f);
            const float moonPhase01 = std::clamp(0.5f * (1.0f - sunMoonDot), 0.0f, 1.0f);
            sCachedMoonPhaseAndBrightness = {moonPhase01, moonBrightness};
            sCachedStarBrightness = starBrightness;

            auto computeCelestialUpAndScale = [](const LLVector3& dirUnit, const LLQuaternion& rot, float rawScale) -> std::array<float, 4> {
                LLVector3 up = rot.isFinite() ? (LLVector3(0.0f, 0.0f, 1.0f) * rot) : LLVector3(0.0f, 0.0f, 1.0f);
                up -= dirUnit * (up * dirUnit);
                if (!up.isFinite() || up.normalize() < 1e-4f)
                {
                    up = (std::fabs(dirUnit.mV[2]) < 0.92f) ? LLVector3(0.0f, 0.0f, 1.0f) : LLVector3(0.0f, 1.0f, 0.0f);
                    up -= dirUnit * (up * dirUnit);
                    up.normalize();
                }
                const float sc = std::isfinite(rawScale) ? std::clamp(rawScale, 0.05f, 16.0f) : 1.0f;
                return {up.mV[0], up.mV[1], up.mV[2], sc};
            };
            sCachedSunBillboardUpAndScale = computeCelestialUpAndScale(rawSunDir, psky->getSunRotation(), psky->getSunScale());
            sCachedMoonBillboardUpAndScale = computeCelestialUpAndScale(rawMoonDir, psky->getMoonRotation(), psky->getMoonScale());

            frameEepSkyParams.blueHorizon = {bhR, bhG, bhB};
            frameEepSkyParams.hazeHorizon = hazeHorizon;
            frameEepSkyParams.blueDensity = {bdR, bdG, bdB};
            frameEepSkyParams.hazeDensity = hazeDensity;
            frameEepSkyParams.sunlightColor = {
                std::clamp(sunR, 0.0f, 3.0f),
                std::clamp(sunG, 0.0f, 3.0f),
                std::clamp(sunB, 0.0f, 3.0f)};
            frameEepSkyParams.densityMultiplier = densityMult;
            frameEepSkyParams.moonlightColor = {
                std::clamp(moonR, 0.0f, 3.0f),
                std::clamp(moonG, 0.0f, 3.0f),
                std::clamp(moonB, 0.0f, 3.0f)};
            frameEepSkyParams.distanceMultiplier = distanceMult;
            frameEepSkyParams.totalAmbient = {ambR, ambG, ambB};
            frameEepSkyParams.maxY = maxY;
            frameEepSkyParams.glow = {glowX, glowY, glowZ, sunMoonGlowFactor};
            frameEepSkyParams.lightNorm = rawSkyLightNorm;
            frameEepSkyParams.sunMoonGlowFactor = sunMoonGlowFactor;
            frameEepSkyParams.cloudColor = {cldRawR, cldRawG, cldRawB};
            frameEepSkyParams.cloudShadow = cloudShadow;
            frameEepSkyParams.cloudPosDensity1 = {
                std::isfinite(cloudPosDens1.mV[0]) ? cloudPosDens1.mV[0] : 0.17f,
                std::isfinite(cloudPosDens1.mV[1]) ? cloudPosDens1.mV[1] : 0.45f,
                cldDens1,
                0.0f};
            frameEepSkyParams.cloudPosDensity2 = {
                std::isfinite(cloudPosDens2.mV[0]) ? cloudPosDens2.mV[0] : 0.50f,
                std::isfinite(cloudPosDens2.mV[1]) ? cloudPosDens2.mV[1] : 0.25f,
                cldDens2,
                0.0f};
            frameEepSkyParams.cloudScrollXY = sCachedCloudScrollXY;
            frameEepSkyParams.cloudScale = cldScale;
            frameEepSkyParams.cloudVariance = cldVar;
            frameEepSkyParams.starBrightness = starBrightness;
            frameEepSkyParams.isSunUp = isSunUp ? 1u : 0u;
            frameEepSkyParams.isMoonUp = isMoonUp ? 1u : 0u;
            frameEepSkyParams.hasCustomSunTex = hasCustomSunTex ? 1u : 0u;
            frameEepSkyParams.hasCustomMoonTex = hasCustomMoonTex ? 1u : 0u;
            frameEepSkyParamsReady = true;
        }
    }
    const float skyElapsedSec = static_cast<float>(std::fmod(LLFrameTimer::getElapsedSeconds(), 86400.0));
    const std::array<float, 2> frameCloudScrollXY = sCachedCloudScrollXY;
    const std::array<float, 2> frameStarBrightnessAndTime = {
        sCachedStarBrightness,
        skyElapsedSec};

    // Wave B (3.1): Harvest up to 128 active local point lights & spotlights / 2D projector cookies
    static thread_local std::vector<FiredodoGpuPunctualLight> sFramePunctualLights;
    sFramePunctualLights.clear();
    const bool wantProjectorShadows = in.wantProjectorShadows;
    U32& frameProjShadowCount = out.frameProjShadowCount;
    frameProjShadowCount = 0u;
    auto& frameProjShadowVp = out.frameProjShadowVp;
    frameProjShadowVp = {};
    auto& frameProjShadowSphere = out.frameProjShadowSphere;
    frameProjShadowSphere = {};
    {
        auto* const lightProof = firedodoWorldLightHandoffProofForTest();
        if (lightProof)
        {
            lightProof->viewerFrame = frameNum;
            lightProof->source = FiredodoWorldLightInputSource::Direct;
        }
        struct PunctualLightCand
        {
            LLVOVolume* vov = nullptr;
            float cx = 0.0f;
            float cy = 0.0f;
            float cz = 0.0f;
            float radius = 1.0f;
            float linR = 0.0f;
            float linG = 0.0f;
            float linB = 0.0f;
            float priority = 0.0f;
            U32 localId = 0u;
            U64 stableKey = 0u;
            bool hasLiveDr = false;
        };
        static thread_local std::vector<PunctualLightCand> sLightCands;
        sLightCands.clear();
        static thread_local FiredodoFlatStampSet<const LLVOVolume*, 4096u> sVisitedLightVols;
        sVisitedLightVols.clear();

        auto makeLightClipPlane = [](float a, float b, float c, float d) noexcept -> std::array<float, 4> {
            const float invLen = 1.0f / std::max(1e-6f, std::sqrt(a * a + b * b + c * c));
            return {a * invLen, b * invLen, c * invLen, d * invLen};
        };
        const std::array<std::array<float, 4>, 5> lightFrustumPlanes = {
            makeLightClipPlane(viewProjMat[12], viewProjMat[13], viewProjMat[14], viewProjMat[15]),
            makeLightClipPlane(viewProjMat[12] + viewProjMat[0], viewProjMat[13] + viewProjMat[1], viewProjMat[14] + viewProjMat[2], viewProjMat[15] + viewProjMat[3]),
            makeLightClipPlane(viewProjMat[12] - viewProjMat[0], viewProjMat[13] - viewProjMat[1], viewProjMat[14] - viewProjMat[2], viewProjMat[15] - viewProjMat[3]),
            makeLightClipPlane(viewProjMat[12] + viewProjMat[4], viewProjMat[13] + viewProjMat[5], viewProjMat[14] + viewProjMat[6], viewProjMat[15] + viewProjMat[7]),
            makeLightClipPlane(viewProjMat[12] - viewProjMat[4], viewProjMat[13] - viewProjMat[5], viewProjMat[14] - viewProjMat[6], viewProjMat[15] - viewProjMat[7])};
        const float maxLightReach = std::min(zFar + 32.0f, 256.0f);

        auto considerLightVolume = [&](LLVOVolume* vov) {
            if (!vov || vov->isDead() || !vov->getIsLight() || vov->isHUDAttachment()) return;
            if (sVisitedLightVols.contains(vov)) return;
            sVisitedLightVols.insert(vov);
            if (vov->isAttachment())
            {
                LLVOAvatar* av = vov->getAvatar();
                if (av && (av->isDead() || av->isVisuallyMuted() || av->isInMuteList() || av->isRlvSilhouette() || !av->isVisible())) return;
            }
            const bool hasLiveDr = vov->mDrawable.notNull() && !vov->mDrawable->isDead();
            if (hasLiveDr && vov->mDrawable->isState(LLDrawable::FORCE_INVISIBLE)) return;

            const bool isSpot = vov->isLightSpotlight();
            const float rawRadius = vov->getLightRadius();
            const float radius = std::clamp(isSpot ? (rawRadius * 1.5f) : rawRadius, 0.05f, 64.0f);
            if (!std::isfinite(radius) || radius <= 0.05f) return;

            const LLColor3 linCol = vov->getLightLinearColor();
            const float lr = std::isfinite(linCol.mV[0]) ? std::max(0.0f, linCol.mV[0]) : 0.0f;
            const float lg = std::isfinite(linCol.mV[1]) ? std::max(0.0f, linCol.mV[1]) : 0.0f;
            const float lb = std::isfinite(linCol.mV[2]) ? std::max(0.0f, linCol.mV[2]) : 0.0f;
            const float maxLin = std::max({lr, lg, lb});
            if (maxLin <= 1e-3f) return;

            const LLVector3 lPos = hasLiveDr ? vov->getRenderPosition() : vov->getPositionAgent();
            if (!lPos.isFinite()) return;
            const float cx = lPos.mV[0] - camOriginArr[0];
            const float cy = lPos.mV[1] - camOriginArr[1];
            const float cz = lPos.mV[2] - camOriginArr[2];
            const float distSq = cx * cx + cy * cy + cz * cz;
            if (!std::isfinite(distSq)) return;
            const float dist = std::sqrt(distSq);
            if (dist - radius > maxLightReach) return;

            // Wildfire R154b + R159: Keep nearby 360-degree lights (32m or radius+4m) and for spotlights /
            // projectors test BOTH emitter origin AND beam midpoint against frustum planes so ceiling-mounted
            // stage projectors shining into view are never culled when rotating or pitching the camera.
            float effPriorityDist = dist;
            float bmX = cx;
            float bmY = cy;
            float bmZ = cz;
            bool hasBeamMid = false;
            if (isSpot)
            {
                const LLQuaternion spotQ = hasLiveDr ? vov->getRenderRotation() : vov->getRotationRegion();
                LLVector3 spotD = LLVector3(0.0f, 0.0f, -1.0f) * spotQ;
                if (spotD.normalize() > 1e-4f)
                {
                    const float midOff = radius * 0.55f;
                    bmX = cx + spotD.mV[0] * midOff;
                    bmY = cy + spotD.mV[1] * midOff;
                    bmZ = cz + spotD.mV[2] * midOff;
                    const float bmDist = std::sqrt(bmX * bmX + bmY * bmY + bmZ * bmZ);
                    if (std::isfinite(bmDist))
                    {
                        effPriorityDist = std::min(dist, bmDist);
                        hasBeamMid = true;
                    }
                }
            }
            if (effPriorityDist > std::max(radius + 4.0f, 32.0f))
            {
                bool emitterCulled = false;
                for (const auto& pl : lightFrustumPlanes)
                {
                    if (pl[0] * cx + pl[1] * cy + pl[2] * cz + pl[3] < -(radius + 4.0f))
                    {
                        emitterCulled = true;
                        break;
                    }
                }
                if (emitterCulled)
                {
                    if (!hasBeamMid)
                    {
                        return;
                    }
                    for (const auto& pl : lightFrustumPlanes)
                    {
                        if (pl[0] * bmX + pl[1] * bmY + pl[2] * bmZ + pl[3] < -(radius * 0.65f + 4.0f))
                        {
                            return;
                        }
                    }
                }
            }
            const float spotBoost = isSpot ? 1.45f : 1.0f;
            const float priority = (maxLin * radius * spotBoost) / std::max(effPriorityDist, 1.0f);
            U64 uuidLo = 0u, uuidHi = 0u;
            std::memcpy(&uuidLo, vov->getID().mData, sizeof(uuidLo));
            std::memcpy(&uuidHi, vov->getID().mData + sizeof(uuidLo), sizeof(uuidHi));
            U64 stableKey = uuidLo ^ (uuidHi * 0x9E3779B97F4A7C15ull);
            if (stableKey == 0u)
            {
                stableKey = static_cast<U64>(vov->getLocalID()) | 1ull;
            }
            sLightCands.push_back(PunctualLightCand{
                vov, cx, cy, cz, radius, lr, lg, lb, priority, static_cast<U32>(vov->getLocalID()), stableKey, hasLiveDr});
        };

        auto considerRegisteredDrawable = [&](LLDrawable* dr) {
            if (lightProof)
            {
                lightProof->consumedDigest = firedodoHashWorldLightDrawable(lightProof->consumedDigest, dr);
            }
            if (dr && !dr->isDead())
            {
                if (lightProof)
                {
                    ++lightProof->liveRegisteredVisits;
                }
                considerLightVolume(dr->getVOVolume());
            }
        };
        bool registeredInputEmpty = true;
        if (light_input && light_input->legacyForTest)
        {
            const auto legacyLights = firedodoLegacyWorldLightDrawablesForTest();
            registeredInputEmpty = legacyLights.empty();
            if (lightProof)
            {
                lightProof->source = FiredodoWorldLightInputSource::Legacy;
                lightProof->registeredEntries = static_cast<U32>(legacyLights.size());
            }
            for (LLDrawable* light : legacyLights)
            {
                considerRegisteredDrawable(light);
            }
        }
        else if (light_input)
        {
            registeredInputEmpty = light_input->registered.empty();
            if (lightProof)
            {
                lightProof->source = FiredodoWorldLightInputSource::Registered;
                lightProof->registeredEntries = static_cast<U32>(light_input->registered.size());
                ++lightProof->registeredReads;
            }
            for (const auto& light : light_input->registered)
            {
                considerRegisteredDrawable(light.get());
            }
        }
        if (lightProof)
        {
            lightProof->acceptedRegistered = static_cast<U32>(sLightCands.size());
        }
        // Fallback / supplement from cached gObjectList light scan using non-owning LLUUID + O(1) index hint (0 LLVolume shutdown leaks)
        struct CachedLightObjEntry
        {
            LLUUID id;
            S32 hintIdx = -1;
            const LLViewerObject* hintPtr = nullptr;
        };
        static thread_local std::vector<CachedLightObjEntry> sCachedLightObjIds;
        static thread_local U64 sLastLightScanFrame = 0u;
        static thread_local S32 sLastLightObjCount = 0;
        const S32 curObjCountForLights = gObjectList.getNumObjects();
        const U64 curLightFrameU64 = static_cast<U64>(LLFrameTimer::getFrameCount());
        const bool objListShrankForLights = (curObjCountForLights < sLastLightObjCount);
        const bool needFullLightRescan =
            sLastLightScanFrame == 0u ||
            regionChangedOrUnloaded ||
            (objListShrankForLights && (registeredInputEmpty || (curLightFrameU64 - sLastLightScanFrame) >= 120u)) ||
            (registeredInputEmpty && (curLightFrameU64 - sLastLightScanFrame) >= 60u) ||
            (curLightFrameU64 - sLastLightScanFrame) >= 600u;
        if (needFullLightRescan)
        {
            if (lightProof)
            {
                lightProof->fullObjectListScan = true;
            }
            sCachedLightObjIds.clear();
            for (S32 li = 0; li < curObjCountForLights; ++li)
            {
                LLViewerObject* obj = gObjectList.getObject(li);
                if (obj && !obj->isDead())
                {
                    if (LLVOVolume* vov = fastAsVolume(obj))
                    {
                        if (vov->getIsLight())
                        {
                            sCachedLightObjIds.push_back(CachedLightObjEntry{obj->getID(), li, obj});
                        }
                    }
                }
            }
            sLastLightScanFrame = curLightFrameU64;
            sLastLightObjCount = curObjCountForLights;
        }
        else if (curObjCountForLights > sLastLightObjCount && sLastLightObjCount >= 0)
        {
            if (lightProof)
            {
                lightProof->extendedObjectList = true;
            }
            for (S32 li = sLastLightObjCount; li < curObjCountForLights; ++li)
            {
                LLViewerObject* obj = gObjectList.getObject(li);
                if (obj && !obj->isDead())
                {
                    if (LLVOVolume* vov = fastAsVolume(obj))
                    {
                        if (vov->getIsLight())
                        {
                            sCachedLightObjIds.push_back(CachedLightObjEntry{obj->getID(), li, obj});
                        }
                    }
                }
            }
            sLastLightObjCount = curObjCountForLights;
        }
        else if (objListShrankForLights)
        {
            sLastLightObjCount = curObjCountForLights;
        }
        for (CachedLightObjEntry& le : sCachedLightObjIds)
        {
            LLViewerObject* obj = nullptr;
            if (le.hintIdx >= 0 && le.hintIdx < curObjCountForLights)
            {
                LLViewerObject* cand = gObjectList.getObject(le.hintIdx);
                if (cand != nullptr && cand->getID() == le.id)
                {
                    obj = cand;
                    le.hintPtr = cand;
                }
            }
            if (!obj)
            {
                obj = gObjectList.findObject(le.id);
                le.hintPtr = obj;
                if (!obj) le.hintIdx = -1;
            }
            if (obj && !obj->isDead())
            {
                considerLightVolume(fastAsVolume(obj));
            }
        }

        if (lightProof)
        {
            lightProof->acceptedObjectList = static_cast<U32>(sLightCands.size()) - lightProof->acceptedRegistered;
        }
        if (sLightCands.size() > kFiredodoMaxPunctualLights)
        {
            std::partial_sort(
                sLightCands.begin(),
                sLightCands.begin() + kFiredodoMaxPunctualLights,
                sLightCands.end(),
                [](const PunctualLightCand& a, const PunctualLightCand& b) noexcept {
                    if (std::fabs(a.priority - b.priority) > 1e-5f) return a.priority > b.priority;
                    return a.localId < b.localId;
                });
            sLightCands.resize(kFiredodoMaxPunctualLights);
        }
        else
        {
            std::sort(
                sLightCands.begin(),
                sLightCands.end(),
                [](const PunctualLightCand& a, const PunctualLightCand& b) noexcept {
                    if (std::fabs(a.priority - b.priority) > 1e-5f) return a.priority > b.priority;
                    return a.localId < b.localId;
                });
        }

        static thread_local std::vector<FiredodoGpuPunctualLight> sBuiltPriorityLights;
        sBuiltPriorityLights.clear();
        sBuiltPriorityLights.reserve(sLightCands.size());
        for (const PunctualLightCand& lc : sLightCands)
        {
            LLVOVolume* vov = lc.vov;
            FiredodoGpuPunctualLight gl{};
            gl.posCamRelAndRadius[0] = lc.cx;
            gl.posCamRelAndRadius[1] = lc.cy;
            gl.posCamRelAndRadius[2] = lc.cz;
            gl.posCamRelAndRadius[3] = lc.radius;
            gl.colorLinearAndFalloff[0] = lc.linR;
            gl.colorLinearAndFalloff[1] = lc.linG;
            gl.colorLinearAndFalloff[2] = lc.linB;
            gl.colorLinearAndFalloff[3] = std::clamp(vov->getLightFalloff(), 0.0f, 4.0f);
            gl.spotDirAndCosCutoff[0] = 0.0f;
            gl.spotDirAndCosCutoff[1] = 0.0f;
            gl.spotDirAndCosCutoff[2] = -1.0f;
            gl.spotDirAndCosCutoff[3] = -2.0f;
            gl.projParams[0] = 0.0f;
            gl.projParams[1] = 0.0f;
            gl.projParams[2] = 0.0f;
            // Wildfire R154c + R159f: Pack 8-bit emitter clearance (cm) into projParams[3] bits [8..15] so DXR
            // local shadow rays stop cleanly outside enclosing bulb prims, slender tall bollards/sconces, and
            // projector -Z front faces without erasing crisp shadows of surrounding furniture or architecture.
            const LLVector3 rawLightScale = vov->getScale();
            const float lsx = std::max(0.02f, std::isfinite(rawLightScale.mV[0]) ? rawLightScale.mV[0] : 0.25f);
            const float lsy = std::max(0.02f, std::isfinite(rawLightScale.mV[1]) ? rawLightScale.mV[1] : 0.25f);
            const float lsz = std::max(0.02f, std::isfinite(rawLightScale.mV[2]) ? rawLightScale.mV[2] : 0.25f);
            const float minLightScale = std::min({lsx, lsy, lsz});
            const float maxLightScale = std::max({lsx, lsy, lsz});
            const float pointClearM = (maxLightScale <= 0.70f)
                ? std::clamp(0.5f * std::sqrt(lsx * lsx + lsy * lsy + lsz * lsz) + 0.03f, 0.08f, 0.45f)
                : ((minLightScale <= 0.45f && maxLightScale <= 1.60f)
                    ? std::clamp(0.5f * maxLightScale + 0.04f, 0.12f, 0.55f)
                    : std::clamp(minLightScale * 0.35f + 0.04f, 0.08f, 0.22f));
            const U32 pointClearCm = std::clamp(static_cast<U32>(std::lround(pointClearM * 100.0f)), 8u, 200u);
            gl.projParams[3] = static_cast<float>(pointClearCm << 8u);

            if (vov->isLightSpotlight())
            {
                const LLVector3 spotParams = vov->getSpotLightParams();
                const float rawFov = spotParams.mV[0];
                if (std::isfinite(rawFov) && rawFov > 0.01f && rawFov < 3.13f)
                {
                    const float fov = std::clamp(rawFov, 0.03f, 3.05f);
                    const float focus = std::isfinite(spotParams.mV[1]) ? std::clamp(spotParams.mV[1], -32.0f, 32.0f) : 1.0f;
                    const float projAmb = std::isfinite(spotParams.mV[2]) ? std::clamp(spotParams.mV[2], 0.0f, 1.0f) : 0.0f;
                    const LLQuaternion lQuat = lc.hasLiveDr ? vov->getRenderRotation() : vov->getRotationRegion();
                    LLVector3 spotDir = LLVector3(0.0f, 0.0f, -1.0f) * lQuat;
                    LLVector3 spotRight = LLVector3(1.0f, 0.0f, 0.0f) * lQuat;
                    LLVector3 spotUp = LLVector3(0.0f, 1.0f, 0.0f) * lQuat;
                    if (spotDir.normalize() > 1e-4f && spotRight.normalize() > 1e-4f && spotUp.normalize() > 1e-4f)
                    {
                        const LLVector3 lScale = vov->getScale();
                        const float sx = std::max(0.02f, std::isfinite(lScale.mV[0]) ? lScale.mV[0] : 0.5f);
                        const float sy = std::max(0.02f, std::isfinite(lScale.mV[1]) ? lScale.mV[1] : 0.5f);
                        const float sz = std::max(0.02f, std::isfinite(lScale.mV[2]) ? lScale.mV[2] : 0.5f);
                        const float aspect = std::clamp(sx / sy, 0.1f, 10.0f);
                        const float tanHalfY = std::max(0.015f, std::tan(0.5f * fov));
                        const float tanHalfX = std::max(0.015f, tanHalfY * aspect);
                        const float tanDiag = std::sqrt(tanHalfX * tanHalfX + tanHalfY * tanHalfY);
                        const float cosOuter = std::clamp(1.0f / std::sqrt(1.0f + tanDiag * tanDiag), -0.98f, 0.9999f);

                        U32 cookieSlot = 0u;
                        const LLUUID& cookieId = vov->getLightTextureID();
                        if (cookieId.notNull())
                        {
                            LLViewerTexture* cookieTex = vov->getLightTexture();
                            if (!cookieTex || cookieTex->getID() != cookieId)
                            {
                                cookieTex = LLViewerTextureManager::getFetchedTexture(
                                    cookieId,
                                    FTT_DEFAULT,
                                    TRUE,
                                    LLGLTexture::BOOST_HIGH,
                                    LLViewerTexture::LOD_TEXTURE);
                            }
                            if (cookieTex)
                            {
                                if (auto* fetchedCookie = dynamic_cast<LLViewerFetchedTexture*>(cookieTex))
                                {
                                    if (fetchedCookie->getID() != IMG_DEFAULT && fetchedCookie->getBoostLevel() < LLGLTexture::BOOST_HIGH)
                                    {
                                        fetchedCookie->setBoostLevel(LLGLTexture::BOOST_HIGH);
                                    }
                                    fetchedCookie->addTextureStats(512.0f * 512.0f);
                                }
                                else
                                {
                                    cookieTex->addTextureStats(512.0f * 512.0f);
                                }
                                const U32 resCookie = resolveWorldTextureSrvSlot(cookieTex, 0u, true, 512u, false, true);
                                if (firedodoIsWorldTexSrvSlot(resCookie))
                                {
                                    cookieSlot = resCookie;
                                }
                            }
                        }

                        gl.spotDirAndCosCutoff[0] = spotDir.mV[0];
                        gl.spotDirAndCosCutoff[1] = spotDir.mV[1];
                        gl.spotDirAndCosCutoff[2] = spotDir.mV[2];
                        gl.spotDirAndCosCutoff[3] = cosOuter;
                        gl.projParams[0] = static_cast<float>(cookieSlot);
                        gl.projParams[1] = projAmb;
                        gl.projParams[2] = focus;

                        // Wildfire R154c + R159: Compute projector housing clearance past -Z emission face &
                        // enclosing moving-head spotlight fixtures (especially tiny nested child-prim emitters
                        // inside club stage cans/lenses) so neither DXR shadow rays nor Tier 1 projector shadow
                        // maps self-shadow the projector's own housing.
                        const bool isNestedChildEmitter = !vov->isRoot() && (std::max({sx, sy, sz}) < 0.30f);
                        const float minHousingClear = isNestedChildEmitter ? 0.48f : 0.32f;
                        const float projClearM = std::clamp(
                            std::max({sz * 0.5f + 0.22f, std::max(sx, sy) * 0.5f + 0.16f, minHousingClear}),
                            0.32f, 2.25f);
                        const U32 projClearCm = std::clamp(static_cast<U32>(std::lround(projClearM * 100.0f)), 32u, 225u);

                        // Match LLPipeline::setupSpotLight virtual apex for UV projection (r0, r1, r3), while
                        // pushing shadowNearClip (r2) cleanly past the spotlight housing so the fixture bezel /
                        // lens cannot fill the Tier 1 projector shadow map and extinguish the beam.
                        const float apexDist = (sy * 0.5f) / tanHalfY;
                        const float frontClearPastFace = std::max(0.05f, projClearM - sz * 0.5f);
                        const float nearClip = std::max(0.05f, apexDist + frontClearPastFace);
                        const float farClip = std::max(nearClip + 0.50f, lc.radius + apexDist - sz * 0.5f);
                        const float apexBack = apexDist - sz * 0.5f;
                        const float ox = lc.cx - spotDir.mV[0] * apexBack;
                        const float oy = lc.cy - spotDir.mV[1] * apexBack;
                        const float oz = lc.cz - spotDir.mV[2] * apexBack;

                        const float invTanX = 1.0f / tanHalfX;
                        const float invTanY = 1.0f / tanHalfY;
                        const float r0x = 0.5f * invTanX * spotRight.mV[0] + 0.5f * spotDir.mV[0];
                        const float r0y = 0.5f * invTanX * spotRight.mV[1] + 0.5f * spotDir.mV[1];
                        const float r0z = 0.5f * invTanX * spotRight.mV[2] + 0.5f * spotDir.mV[2];
                        const float r1x = 0.5f * invTanY * spotUp.mV[0] + 0.5f * spotDir.mV[0];
                        const float r1y = 0.5f * invTanY * spotUp.mV[1] + 0.5f * spotDir.mV[1];
                        const float r1z = 0.5f * invTanY * spotUp.mV[2] + 0.5f * spotDir.mV[2];
                        const float kZ = farClip / std::max(0.05f, farClip - nearClip);
                        const float r2x = kZ * spotDir.mV[0];
                        const float r2y = kZ * spotDir.mV[1];
                        const float r2z = kZ * spotDir.mV[2];
                        const float r3x = spotDir.mV[0];
                        const float r3y = spotDir.mV[1];
                        const float r3z = spotDir.mV[2];
                        const float oDotDir = ox * r3x + oy * r3y + oz * r3z;

                        gl.worldCamRelToProjUvClip[0]  = r0x; gl.worldCamRelToProjUvClip[1]  = r0y; gl.worldCamRelToProjUvClip[2]  = r0z; gl.worldCamRelToProjUvClip[3]  = -(r0x * ox + r0y * oy + r0z * oz);
                        gl.worldCamRelToProjUvClip[4]  = r1x; gl.worldCamRelToProjUvClip[5]  = r1y; gl.worldCamRelToProjUvClip[6]  = r1z; gl.worldCamRelToProjUvClip[7]  = -(r1x * ox + r1y * oy + r1z * oz);
                        gl.worldCamRelToProjUvClip[8]  = r2x; gl.worldCamRelToProjUvClip[9]  = r2y; gl.worldCamRelToProjUvClip[10] = r2z; gl.worldCamRelToProjUvClip[11] = -kZ * (oDotDir + nearClip);
                        gl.worldCamRelToProjUvClip[12] = r3x; gl.worldCamRelToProjUvClip[13] = r3y; gl.worldCamRelToProjUvClip[14] = r3z; gl.worldCamRelToProjUvClip[15] = -oDotDir;

                        // Wildfire R159: Always set projector bit 0 for valid SL spotlights so the rectangular
                        // projector frustum evaluates cleanly (using smooth cone fallback while cookieSlot == 0).
                        U32 projCode = 1u | (projClearCm << 8u);
                        if (wantProjectorShadows && frameProjShadowCount < kDirectNativeProjectorShadowSlotCount)
                        {
                            const U32 slotIdx = frameProjShadowCount++;
                            projCode |= ((slotIdx + 1u) << 1u);
                            auto& pvp = frameProjShadowVp[slotIdx];
                            const auto& u = gl.worldCamRelToProjUvClip;
                            for (U32 c = 0u; c < 4u; ++c)
                            {
                                pvp[0u + c]  = 2.0f * u[0u + c] - u[12u + c];
                                pvp[4u + c]  = 2.0f * u[4u + c] - u[12u + c];
                                pvp[8u + c]  = u[8u + c];
                                pvp[12u + c] = u[12u + c];
                            }
                            frameProjShadowSphere[slotIdx] = {
                                lc.cx, lc.cy, lc.cz, lc.radius + std::max({sx, sy, sz})};
                        }
                        gl.projParams[3] = static_cast<float>(projCode);
                    }
                }
            }
            sBuiltPriorityLights.push_back(gl);
        }

        // Wildfire R154b + R159: Persistent per-light slot assignment (keyed by LLUUID hash) AND
        // per-slot world transform/orientation state hashing so active club lights NEVER shuffle indices
        // when the camera rotates, while moving/rotating projectors (llTargetOmega / scripted heads)
        // immediately signal slotChangedMask so ReSTIR DI refreshes beam shadows with zero lag.
        static thread_local std::array<U64, kFiredodoMaxPunctualLights> sPrevLightSlotKeys{};
        static thread_local std::array<U64, kFiredodoMaxPunctualLights> sPrevLightSlotStateHashes{};
        std::array<U32, 4> slotChangedMask{0u, 0u, 0u, 0u};
        if (regionChangedOrUnloaded)
        {
            sPrevLightSlotKeys.fill(0u);
            sPrevLightSlotStateHashes.fill(0u);
            slotChangedMask = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
        }
        std::array<U64, kFiredodoMaxPunctualLights> newSlotKeys{};
        std::array<U64, kFiredodoMaxPunctualLights> newSlotStateHashes{};
        std::array<FiredodoGpuPunctualLight, kFiredodoMaxPunctualLights> slottedLights{};
        std::array<bool, kFiredodoMaxPunctualLights> candPlaced{};
        const auto computeLightStateHash = [&](const FiredodoGpuPunctualLight& gl) noexcept -> U64 {
            auto mix64 = [](U64 h, U64 v) noexcept -> U64 {
                h ^= v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
                return h;
            };
            auto qVal = [](double v, double scale) noexcept -> U64 {
                return std::isfinite(v) ? static_cast<U64>(static_cast<S64>(std::llround(v * scale))) : 0ull;
            };
            U64 h = 0xCBF29CE484222325ull;
            h = mix64(h, qVal(static_cast<double>(gl.posCamRelAndRadius[0]) + camOriginArr[0], 20.0));
            h = mix64(h, qVal(static_cast<double>(gl.posCamRelAndRadius[1]) + camOriginArr[1], 20.0));
            h = mix64(h, qVal(static_cast<double>(gl.posCamRelAndRadius[2]) + camOriginArr[2], 20.0));
            h = mix64(h, qVal(static_cast<double>(gl.posCamRelAndRadius[3]), 10.0));
            h = mix64(h, qVal(static_cast<double>(gl.spotDirAndCosCutoff[0]), 200.0));
            h = mix64(h, qVal(static_cast<double>(gl.spotDirAndCosCutoff[1]), 200.0));
            h = mix64(h, qVal(static_cast<double>(gl.spotDirAndCosCutoff[2]), 200.0));
            h = mix64(h, qVal(static_cast<double>(gl.spotDirAndCosCutoff[3]), 200.0));
            h = mix64(h, qVal(static_cast<double>(gl.projParams[0]), 1.0));
            h = mix64(h, qVal(static_cast<double>(gl.projParams[3]), 1.0));
            return (h != 0u) ? h : 1ull;
        };
        const std::size_t nBuilt = std::min<std::size_t>(sBuiltPriorityLights.size(), kFiredodoMaxPunctualLights);
        for (std::size_t ci = 0u; ci < nBuilt; ++ci)
        {
            const U64 key = sLightCands[ci].stableKey;
            for (std::size_t s = 0u; s < kFiredodoMaxPunctualLights; ++s)
            {
                if (sPrevLightSlotKeys[s] == key && newSlotKeys[s] == 0u)
                {
                    newSlotKeys[s] = key;
                    slottedLights[s] = sBuiltPriorityLights[ci];
                    newSlotStateHashes[s] = computeLightStateHash(slottedLights[s]);
                    candPlaced[ci] = true;
                    break;
                }
            }
        }
        for (std::size_t ci = 0u; ci < nBuilt; ++ci)
        {
            if (candPlaced[ci]) continue;
            const U64 key = sLightCands[ci].stableKey;
            for (std::size_t s = 0u; s < kFiredodoMaxPunctualLights; ++s)
            {
                if (newSlotKeys[s] == 0u)
                {
                    newSlotKeys[s] = key;
                    slottedLights[s] = sBuiltPriorityLights[ci];
                    newSlotStateHashes[s] = computeLightStateHash(slottedLights[s]);
                    candPlaced[ci] = true;
                    break;
                }
            }
        }
        std::size_t maxUsedPlus1 = 0u;
        for (std::size_t s = 0u; s < kFiredodoMaxPunctualLights; ++s)
        {
            if (newSlotKeys[s] != sPrevLightSlotKeys[s] ||
                newSlotStateHashes[s] != sPrevLightSlotStateHashes[s])
            {
                slotChangedMask[s >> 5u] |= (1u << (s & 31u));
            }
            if (newSlotKeys[s] != 0u)
            {
                maxUsedPlus1 = s + 1u;
            }
        }
        sPrevLightSlotKeys = newSlotKeys;
        sPrevLightSlotStateHashes = newSlotStateHashes;
        sFramePunctualLights.assign(slottedLights.begin(), slottedLights.begin() + maxUsedPlus1);
        ::firedodoPublishDxrActivePunctualLightCount(static_cast<U32>(nBuilt));
        ::firedodoPublishDxrLightSlotSpan(static_cast<U32>(maxUsedPlus1));
        out.punctualLightSlotChangedMask = slotChangedMask;

        if (lightProof)
        {
            lightProof->nativeLightCount = static_cast<U32>(nBuilt);
            lightProof->projectors = frameProjShadowCount;
        }
    }

        out.frameCloudScrollXY = frameCloudScrollXY;
        out.frameStarBrightnessAndTime = frameStarBrightnessAndTime;
        out.sunDirection = sCachedSunDirection;
        out.eepSunColorAndIntensity = sCachedEepSunColorAndIntensity;
        out.eepAmbientColorAndProbeAmb = sCachedEepAmbientColorAndProbeAmb;
        out.eepSkyZenithAndMoon = sCachedEepSkyZenithAndMoon;
        out.eepSkyHorizonAndHaze = sCachedEepSkyHorizonAndHaze;
        out.eepCloudColorAndDensity = sCachedEepCloudColorAndDensity;
        out.cloudNoiseSlot = sCachedCloudNoiseSlot;
        out.sunTexSlot = sCachedSunTexSlot;
        out.moonTexSlot = sCachedMoonTexSlot;
        out.cloudScaleCovDensVar = sCachedCloudScaleCovDensVar;
        out.linearCloudColorRGB = sCachedLinearCloudColorRGB;
        out.moonDirection = sCachedMoonDirection;
        out.moonPhaseAndBrightness = sCachedMoonPhaseAndBrightness;
        out.sunBillboardUpAndScale = sCachedSunBillboardUpAndScale;
        out.moonBillboardUpAndScale = sCachedMoonBillboardUpAndScale;
        out.probeLinearSun = sCachedProbeLinearSun;
        out.probeLinearAmb = sCachedProbeLinearAmb;
        out.probeLinearSky = sCachedProbeLinearSky;
        out.waterFogColor = sCachedWaterFogColor;
        out.punctualLights = &sFramePunctualLights;
    }
} // namespace firedodo_d3d12_scene
