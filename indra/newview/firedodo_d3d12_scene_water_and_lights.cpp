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
#include "firedodo_weather_audio.h"
#include "firedodo_d3d12_weather_snow_trails.h"
#include "llagent.h"
#include "llcharacter.h"
#include "llcontrolavatar.h"
#include "llmodel.h"
#include "llsurface.h"
#include "llviewerregion.h"
#include "llvoavatar.h"
#include "llvoavatarself.h"
#include "llwind.h"
#include "llenvironment.h"

extern void firedodoPublishDxrActivePunctualLightCount(std::uint32_t activeCount) noexcept;
extern void firedodoPublishDxrLightSlotSpan(std::uint32_t slotSpan) noexcept;
namespace firedodo_d3d12_cutover
{
    void firedodoPublishWaterWakeStampsPacked(const float* packed12, std::uint32_t count, std::uint64_t regionHandle) noexcept;
    void firedodoPublishWaterAvatarNoFoamPacked(const float* packed4, std::uint32_t count, std::uint64_t regionHandle) noexcept;
}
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
#include <unordered_map>
#include <vector>

extern bool gSnapshot;

namespace firedodo_d3d12_scene
{
    namespace
    {
        // Keeps the maps of the land around the camera up to date, a few rows for each picture. Only when nothing is
        // known of the land here, as after a teleport, a whole map is made at once.
        void surveySeaLand(
            std::array<firedodo_d3d12_cutover::SeaLandMap, 2>& land, float camX, float camY, float waterZ, U32 frameNum)
        {
            using namespace firedodo_d3d12_cutover;
            struct Work
            {
                std::shared_ptr<std::vector<float>> heights; // none = nothing to do
                std::array<double, 2> corner{};
                int row = 0;
            };
            static thread_local std::array<Work, 2> sWork;
            constexpr std::array<int, 2> kRowsPerPicture = {24, 8};
            constexpr std::array<U32, 2> kPicturesBetween = {90u, 360u};
            constexpr std::size_t kHeights = static_cast<std::size_t>(kSeaLandTexels * kSeaLandTexels);

            if (!LLWorld::instanceExists())
            {
                return;
            }
            const auto& regions = LLWorld::getInstance()->getRegionList();
            const U32 regionCount = static_cast<U32>(regions.size());
            const LLVector3d agentOrigin = gAgent.getPosGlobalFromAgent(LLVector3(0.f, 0.f, 0.f));
            const std::array<double, 2> origin = {agentOrigin.mdV[VX], agentOrigin.mdV[VY]};
            const std::array<double, 2> camera = {origin[0] + camX, origin[1] + camY};

            const auto surveyRows = [&](std::size_t m, const std::array<double, 2>& corner, int from, int to, std::vector<float>& heights) {
                const double texel = static_cast<double>(kSeaLandSpanM[m]) / kSeaLandTexels;
                // The far map keeps the highest of four places in a square, so that no wave washes over a narrow strip of land.
                const int places = (m == 0u) ? 1 : 2;
                std::fill(heights.begin() + from * kSeaLandTexels, heights.begin() + to * kSeaLandTexels, waterZ - 20.0f);
                for (LLViewerRegion* region : regions)
                {
                    if (!region || region->getLand().getGridsPerEdge() < 2)
                    {
                        continue;
                    }
                    const LLSurface& surface = region->getLand();
                    const LLVector3d at = region->getOriginGlobal();
                    const double width = std::max(static_cast<double>(region->getWidth()), 16.0);
                    const auto texelAt = [&](double global, int axis) {
                        return std::clamp(static_cast<int>(std::floor((global - corner[axis]) / texel)), 0, kSeaLandTexels - 1);
                    };
                    if (at.mdV[VX] >= corner[0] + kSeaLandSpanM[m] || at.mdV[VX] + width <= corner[0])
                    {
                        continue;
                    }
                    const int firstColumn = texelAt(at.mdV[VX], 0), lastColumn = texelAt(at.mdV[VX] + width, 0);
                    for (int row = from; row < to; ++row)
                    {
                        for (int place = 0; place < places * places; ++place)
                        {
                            const double y = corner[1] + (row + (0.5 + place / places) / places) * texel - at.mdV[VY];
                            if (y < 0.0 || y >= width)
                            {
                                continue;
                            }
                            float* line = heights.data() + static_cast<std::size_t>(row) * kSeaLandTexels;
                            for (int column = firstColumn; column <= lastColumn; ++column)
                            {
                                const double x = corner[0] + (column + (0.5 + place % places) / places) * texel - at.mdV[VX];
                                if (x >= 0.0 && x < width)
                                {
                                    const float height = surface.resolveHeightRegion(static_cast<F32>(x), static_cast<F32>(y));
                                    line[column] = std::isfinite(height) ? std::max(line[column], height) : line[column];
                                }
                            }
                        }
                    }
                }
            };
            for (std::size_t m = 0u; m < land.size(); ++m)
            {
                SeaLandMap& map = land[m];
                Work& work = sWork[m];
                const double span = kSeaLandSpanM[m], hop = kSeaLandHopM[m];
                std::array<double, 2> wanted{};
                bool lost = !map.heights;
                bool old = map.regions != regionCount || frameNum - map.madeAtFrame >= kPicturesBetween[m];
                for (std::size_t a = 0u; a < 2u; ++a)
                {
                    wanted[a] = std::floor((camera[a] - 0.5 * span) / hop) * hop;
                    const double off = std::fabs(wanted[a] - map.cornerGlobal[a]);
                    lost = lost || off > 0.25 * span;
                    old = old || off > 0.5;
                }
                if (lost || (old && !work.heights))
                {
                    work.heights = std::make_shared<std::vector<float>>(kHeights);
                    work.corner = wanted;
                    work.row = 0;
                }
                if (work.heights)
                {
                    const int to = lost ? kSeaLandTexels : std::min(work.row + kRowsPerPicture[m], kSeaLandTexels);
                    surveyRows(m, work.corner, work.row, to, *work.heights);
                    work.row = to;
                    if (to == kSeaLandTexels)
                    {
                        map.cornerGlobal = work.corner;
                        map.heights = std::move(work.heights);
                        map.madeAtFrame = frameNum;
                        map.regions = regionCount;
                        ++map.version;
                    }
                }
                map.corner = {
                    static_cast<float>(map.cornerGlobal[0] - origin[0]), static_cast<float>(map.cornerGlobal[1] - origin[1])};
            }
        }
    } // namespace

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
        static thread_local U32 sCachedWaterNormalFullExtent = 0u;
        if (wantWaterNormId != sCachedWaterNormalAssetId)
        {
            sCachedWaterNormalFullExtent = 0u;
        }
        bool needWaterNormResolve =
            wantWaterNormId != sCachedWaterNormalAssetId ||
            !firedodoIsWorldTexSrvSlot(sCachedWaterNormalSlot) ||
            !cachedWorldTextureSlotMatchesKey(sCachedWaterNormalSlot, sCachedWaterNormalKey);
        if (!needWaterNormResolve)
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(sCachedWaterNormalSlot);
            const U32 targetWaterExtent = (sCachedWaterNormalFullExtent >= 64u)
                ? std::min<U32>(sCachedWaterNormalFullExtent, 1024u)
                : 1024u;
            if (wi < kDirectNativeWorldTexSlotCount &&
                nativeCutoverState().directPresentWorldTexSrcExtentAtomic[wi].load(std::memory_order_relaxed) < targetWaterExtent &&
                ((frameNum & 3u) == 0u))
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
                    const U32 fullExt = static_cast<U32>(std::max<S32>(waterNormTex->getFullWidth(), waterNormTex->getFullHeight()));
                    if (fullExt >= 64u && (waterNormTex->getDiscardLevel() == 0 || !waterNormTex->isFetching() || fullExt >= 512u))
                    {
                        sCachedWaterNormalFullExtent = std::max<U32>(sCachedWaterNormalFullExtent, fullExt);
                    }
                    waterNormTex->addTextureStats(1024.0f * 1024.0f);
                    waterNormalExpectedKey = worldTextureKeyForTex(waterNormTex);
                    firedodo_d3d12_cutover::noteWorldTexBc7MaterialQuality(waterNormalExpectedKey);
                    firedodo_d3d12_cutover::noteWorldTexLinearData(waterNormalExpectedKey);
                    waterNormalTexSlot = resolveWorldTextureSrvSlot(waterNormTex, 3u, true, 1024u, true);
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
        stWater.seaSurface.moves = false;
        stWater.eepWaterFogColorAndDensity = {
            sCachedWaterFogColor[0],
            sCachedWaterFogColor[1],
            sCachedWaterFogColor[2],
            sCachedWaterFogDensity};

        const auto weatherNow = firedodo_weather::readGlobalWeatherSnapshot();
        if (weatherNow.hasEnhancedWater())
        {
            surveySeaLand(stWater.seaSurface.land, camOriginArr[0], camOriginArr[1], waterHeight, frameNum);
        }
        else if (stWater.seaSurface.land[0].heights || stWater.seaSurface.land[1].heights)
        {
            // Nobody asks without the waves of the weather, and what is known here grows old.
            stWater.seaSurface.land[0].heights.reset();
            stWater.seaSurface.land[1].heights.reset();
        }

        // Harvest standing/swimming avatars near the waterline so PSWaterMain suppresses shoreline contact foam around avatars.
        {
            const U64 curAvRegionHandle = (gAgent.getRegion() ? gAgent.getRegion()->getHandle() : 0u);
            if (weatherNow.hasEnhancedWater() || weatherNow.active || weatherNow.enhancedEepActive)
            {
                struct AvatarNoFoamCand
                {
                    float distSq = 0.0f;
                    std::array<float, 4> packed{};
                };
                std::vector<AvatarNoFoamCand> avCands;
                avCands.reserve(16u);
                const float maxAvDistSq = 145.0f * 145.0f;
                for (LLCharacter* charp : LLCharacter::sInstances)
                {
                    LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(charp);
                    if (!av || av->isDead() || av->isSitting())
                    {
                        continue;
                    }
                    const LLVector3 avPos = av->getRenderPosition();
                    if (!std::isfinite(avPos.mV[VX]) || !std::isfinite(avPos.mV[VY]) || !std::isfinite(avPos.mV[VZ]))
                    {
                        continue;
                    }
                    if ((avPos.mV[VZ] - 0.35f) > (waterHeight + 0.25f) || (avPos.mV[VZ] + 1.85f) < (waterHeight - 0.25f))
                    {
                        continue;
                    }
                    const float dxCam = avPos.mV[VX] - camOriginArr[0];
                    const float dyCam = avPos.mV[VY] - camOriginArr[1];
                    const float dSq = dxCam * dxCam + dyCam * dyCam;
                    if (dSq > maxAvDistSq)
                    {
                        continue;
                    }
                    avCands.push_back({dSq + (av->isSelf() ? -1e6f : 0.0f), {avPos.mV[VX], avPos.mV[VY], 1.0f, 1.0f}});
                }
                if (avCands.size() > 16u)
                {
                    std::partial_sort(
                        avCands.begin(), avCands.begin() + 16u, avCands.end(),
                        [](const AvatarNoFoamCand& a, const AvatarNoFoamCand& b) { return a.distSq < b.distSq; });
                    avCands.resize(16u);
                }
                std::array<std::array<float, 4>, 16> avPacked{};
                for (std::size_t i = 0u; i < avCands.size(); ++i)
                {
                    avPacked[i] = avCands[i].packed;
                }
                firedodoPublishWaterAvatarNoFoamPacked(
                    avCands.empty() ? nullptr : avPacked[0].data(),
                    static_cast<U32>(avCands.size()),
                    curAvRegionHandle);
            }
            else
            {
                firedodoPublishWaterAvatarNoFoamPacked(nullptr, 0u, 0u);
            }
        }

        // Boat, watercraft, and swimmer wake harvest for CSOceanFoamSim (SRV 8193u near 160m map).
        if (weatherNow.hasWaterWakes())
        {
            struct PrevWakePt
            {
                std::array<float, 3> pos{0.0f, 0.0f, 0.0f};
                U32 lastFrame = 0u;
                double timeSec = 0.0;
            };
            static thread_local std::unordered_map<std::uint64_t, PrevWakePt> sPrevWakePtMap;
            const double nowSec = LLTimer::getElapsedSeconds();
            const U64 curRegionHandle = (gAgent.getRegion() ? gAgent.getRegion()->getHandle() : 0u);
            auto hashUuid = [](const LLUUID& id) noexcept -> std::uint64_t {
                std::uint64_t lo = 0u, hi = 0u;
                std::memcpy(&lo, id.mData, sizeof(std::uint64_t));
                std::memcpy(&hi, id.mData + 8u, sizeof(std::uint64_t));
                return lo ^ (hi * 0x9E3779B97F4A7C15ull);
            };
            if (sPrevWakePtMap.size() > 512u)
            {
                for (auto it = sPrevWakePtMap.begin(); it != sPrevWakePtMap.end(); )
                {
                    if ((frameNum - it->second.lastFrame) > 60u) it = sPrevWakePtMap.erase(it);
                    else ++it;
                }
            }
            static constexpr std::size_t kMaxWaterWakeStamps = 32u;
            struct WakeCand
            {
                float distSq = 0.0f;
                std::array<float, 12> packed{};
            };
            std::vector<WakeCand> cands;
            cands.reserve(kMaxWaterWakeStamps);
            std::vector<LLUUID> seenRoots;
            seenRoots.reserve(16u);
            const float maxWakeDistSq = 88.0f * 88.0f;

            auto emitTrackedWake = [&](const LLUUID& id, float cx, float cy, float cz,
                                       float fallbackFwdX, float fallbackFwdY,
                                       float halfW, float halfL, float kindBoat, float minSpeed, float prioBias) {
                const float dxCam = cx - camOriginArr[0];
                const float dyCam = cy - camOriginArr[1];
                const float dSq = dxCam * dxCam + dyCam * dyCam;
                if (dSq > maxWakeDistSq)
                {
                    return;
                }
                const std::uint64_t key = hashUuid(id);
                float px = cx, py = cy, pz = cz;
                float dtStep = 0.016f;
                bool hadPrev = false;
                auto it = sPrevWakePtMap.find(key);
                if (it != sPrevWakePtMap.end() && (frameNum - it->second.lastFrame) <= 6u)
                {
                    const float stepX = cx - it->second.pos[0];
                    const float stepY = cy - it->second.pos[1];
                    const double elapsed = nowSec - it->second.timeSec;
                    if (elapsed > 0.001 && elapsed < 0.5 && (stepX * stepX + stepY * stepY) <= (4.0f * 4.0f))
                    {
                        px = it->second.pos[0];
                        py = it->second.pos[1];
                        pz = it->second.pos[2];
                        dtStep = static_cast<float>(elapsed);
                        hadPrev = true;
                    }
                }
                sPrevWakePtMap[key] = {{cx, cy, cz}, frameNum, nowSec};
                if (!hadPrev)
                {
                    return;
                }
                const float vx = (cx - px) / dtStep;
                const float vy = (cy - py) / dtStep;
                const float vz = (cz - pz) / dtStep;
                const float speedXY = std::sqrt(vx * vx + vy * vy);
                const float maxAbsVz = (kindBoat > 0.5f) ? 8.0f : 2.5f;
                if (!std::isfinite(speedXY) || speedXY < minSpeed || std::fabs(vz) > maxAbsVz)
                {
                    return;
                }
                float fwdX = (speedXY > 0.25f) ? (vx / speedXY) : fallbackFwdX;
                float fwdY = (speedXY > 0.25f) ? (vy / speedXY) : fallbackFwdY;
                const float fl = std::sqrt(fwdX * fwdX + fwdY * fwdY);
                if (fl > 1e-3f) { fwdX /= fl; fwdY /= fl; }
                else { fwdX = 1.0f; fwdY = 0.0f; }

                // Pack downward landing/slam intensity [0..1] in sizeStrength.w for GPU bow/splash spray.
                const float impact01 = (kindBoat > 0.5f)
                    ? std::clamp((-vz - 0.15f) / 1.8f, 0.0f, 1.0f)
                    : std::clamp((-vz - 0.10f) / 1.2f, 0.0f, 1.0f);
                std::array<float, 12> s{px, py, cx, cy, fwdX, fwdY, speedXY, kindBoat, halfW, halfL, 1.0f, impact01};
                cands.push_back({dSq + prioBias, s});
            };

            auto considerBoatRoot = [&](LLViewerObject* rootObj, bool isSelfBoat) {
                if (!rootObj || rootObj->isDead() || !rootObj->isRoot() || rootObj->isAvatar() || rootObj->isAttachment())
                {
                    return;
                }
                const LLUUID rid = rootObj->getID();
                if (std::find(seenRoots.begin(), seenRoots.end(), rid) != seenRoots.end())
                {
                    return;
                }
                const LLVector3 vp = rootObj->getPositionAgent();
                if (!std::isfinite(vp.mV[VX]) || !std::isfinite(vp.mV[VY]) || !std::isfinite(vp.mV[VZ]))
                {
                    return;
                }
                const LLVector3 scale = rootObj->getScale();
                const float minHalfZ = std::max(0.25f, scale.mV[VZ] * 0.5f);
                // Check bounding box crossing waterline (generous for linked boat hulls whose root may sit slightly high)
                if ((vp.mV[VZ] - std::max(minHalfZ, 1.2f)) > (waterHeight + 0.15f) ||
                    (vp.mV[VZ] + std::max(minHalfZ, 1.8f)) < (waterHeight - 0.15f))
                {
                    return;
                }
                const LLVector3 vel = rootObj->getVelocity();
                const float vSq = vel.mV[VX] * vel.mV[VX] + vel.mV[VY] * vel.mV[VY];
                const bool hasTracker = (sPrevWakePtMap.find(hashUuid(rid)) != sPrevWakePtMap.end());
                if (!isSelfBoat && !hasTracker && vSq < (0.35f * 0.35f))
                {
                    // Still seed tracking for nearby moving boats via delta position next frame
                    if (std::fabs(vp.mV[VX] - camOriginArr[0]) > 48.0f || std::fabs(vp.mV[VY] - camOriginArr[1]) > 48.0f)
                    {
                        return;
                    }
                }
                const LLVector3 fwd3 = LLVector3::x_axis * rootObj->getRotation();
                const float sx = std::max(scale.mV[VX], 0.5f);
                const float sy = std::max(scale.mV[VY], 0.5f);
                const float halfW = std::clamp(std::min(sx, sy) * 0.5f, 0.35f, 6.0f);
                const float halfL = std::clamp(std::max(sx, sy) * 0.5f, 0.50f, 18.0f);
                seenRoots.push_back(rid);
                emitTrackedWake(rid, vp.mV[VX], vp.mV[VY], vp.mV[VZ], fwd3.mV[VX], fwd3.mV[VY], halfW, halfL, 1.0f, 0.35f, isSelfBoat ? -1e6f : 0.0f);
            };

            for (LLCharacter* charp : LLCharacter::sInstances)
            {
                LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(charp);
                if (!av || av->isDead())
                {
                    continue;
                }
                if (av->isSitting())
                {
                    if (LLViewerObject* seatRoot = av->getRootEdit())
                    {
                        considerBoatRoot(seatRoot, av->isSelf());
                    }
                    continue;
                }
                const LLVector3 avPos = av->getRenderPosition();
                if (!std::isfinite(avPos.mV[VX]) || !std::isfinite(avPos.mV[VY]) || !std::isfinite(avPos.mV[VZ]))
                {
                    continue;
                }
                if ((avPos.mV[VZ] - 0.35f) > (waterHeight + 0.15f) || (avPos.mV[VZ] + 1.85f) < (waterHeight - 0.15f))
                {
                    continue;
                }
                const LLVector3 avFwd3 = LLVector3::x_axis * av->getRenderRotation();
                emitTrackedWake(av->getID(), avPos.mV[VX], avPos.mV[VY], avPos.mV[VZ], avFwd3.mV[VX], avFwd3.mV[VY], 0.32f, 0.35f, 0.0f, 0.15f, av->isSelf() ? -1e6f : 0.0f);
            }

            // Also scan nearby physical moving root objects (unmanned/drifting boats, buoys)
            const S32 numObjs = std::min<S32>(gObjectList.getNumObjects(), 4096);
            for (S32 oi = 0; oi < numObjs && seenRoots.size() < 48u; ++oi)
            {
                LLViewerObject* obj = gObjectList.getObject(oi);
                if (!obj || obj->isDead() || !obj->isRoot() || !obj->flagUsePhysics() ||
                    obj->isAvatar() || obj->isAttachment())
                {
                    continue;
                }
                considerBoatRoot(obj, false);
            }

            if (cands.size() > kMaxWaterWakeStamps)
            {
                std::partial_sort(
                    cands.begin(), cands.begin() + kMaxWaterWakeStamps, cands.end(),
                    [](const WakeCand& a, const WakeCand& b) { return a.distSq < b.distSq; });
                cands.resize(kMaxWaterWakeStamps);
            }
            std::array<std::array<float, 12>, kMaxWaterWakeStamps> stamps{};
            for (std::size_t i = 0u; i < cands.size(); ++i)
            {
                stamps[i] = cands[i].packed;
            }
            firedodoPublishWaterWakeStampsPacked(
                cands.empty() ? nullptr : stamps[0].data(),
                static_cast<U32>(cands.size()),
                curRegionHandle);
        }
        else
        {
            firedodoPublishWaterWakeStampsPacked(nullptr, 0u, 0u);
        }

        // Weather Phase 5 + Stage 2C: Harvest ground-contacting avatar footprints, quadruped Animesh
        // animal paws/hooves, and physical/seated vehicle tracks for the GPU Snow Trail Map (SRV 8199u).
        {
            const auto snowSnap = firedodo_weather::readGlobalWeatherSnapshot();
            if (snowSnap.hasSnowTrails())
            {
                struct PrevTrailPt
                {
                    std::array<float, 3> pos{0.0f, 0.0f, 0.0f};
                    U32 lastFrame = 0u;
                };
                static thread_local std::unordered_map<std::uint64_t, PrevTrailPt> sPrevTrailPtMap;

                auto hashUuidWithSlot = [](const LLUUID& id, std::uint64_t slotSalt) noexcept -> std::uint64_t {
                    std::uint64_t lo = 0u, hi = 0u;
                    std::memcpy(&lo, id.mData, sizeof(std::uint64_t));
                    std::memcpy(&hi, id.mData + 8u, sizeof(std::uint64_t));
                    return (lo ^ (hi * 0x9E3779B97F4A7C15ull)) ^ (slotSalt * 0xBF58476D1CE4E5B9ull);
                };

                struct CandAv
                {
                    LLVOAvatar* av = nullptr;
                    float distSq = 0.0f;
                    bool isSelf = false;
                    bool isAnimesh = false;
                };
                struct CandVehicle
                {
                    LLViewerObject* root = nullptr;
                    float distSq = 0.0f;
                    bool isSelfDriven = false;
                };
                std::vector<CandAv> candidates;
                candidates.reserve(24u);
                std::vector<CandVehicle> vehCandidates;
                vehCandidates.reserve(8u);
                std::vector<LLUUID> seenVehIds;
                seenVehIds.reserve(8u);

                const bool allowVehAnimesh = snowSnap.vehicleAnimeshTracksEnabled;
                const float maxRadiusM = (snowSnap.snowTrailQuality >= 1u) ? 12.5f : 10.5f;
                const float maxRadiusSq = maxRadiusM * maxRadiusM;

                auto addVehicleCandidate = [&](LLViewerObject* rootObj, bool isSelfDriven) {
                    if (!rootObj || rootObj->isDead() || rootObj->isAvatar() || rootObj->isAttachment())
                    {
                        return;
                    }
                    const LLUUID rid = rootObj->getID();
                    for (const LLUUID& seen : seenVehIds)
                    {
                        if (seen == rid) return;
                    }
                    const LLVector3 vp = rootObj->getPositionAgent();
                    if (!std::isfinite(vp.mV[VX]) || !std::isfinite(vp.mV[VY]) || !std::isfinite(vp.mV[VZ]))
                    {
                        return;
                    }
                    const float dx = vp.mV[VX] - camOriginArr[0];
                    const float dy = vp.mV[VY] - camOriginArr[1];
                    const float dSq = dx * dx + dy * dy;
                    if (!isSelfDriven && dSq > maxRadiusSq)
                    {
                        return;
                    }
                    if (isSelfDriven && dSq > (maxRadiusM + 8.0f) * (maxRadiusM + 8.0f))
                    {
                        return;
                    }
                    seenVehIds.push_back(rid);
                    vehCandidates.push_back({rootObj, isSelfDriven ? -1.0f : dSq, isSelfDriven});
                };

                for (LLCharacter* charp : LLCharacter::sInstances)
                {
                    LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(charp);
                    if (!av || av->isDead() || av->mBelowWater)
                    {
                        continue;
                    }
                    const bool isAnimesh = av->isControlAvatar();
                    const bool isSelf = av->isSelf();
                    if (av->isSitting())
                    {
                        if (allowVehAnimesh)
                        {
                            if (LLViewerObject* seatRoot = av->getRootEdit())
                            {
                                addVehicleCandidate(seatRoot, isSelf);
                            }
                        }
                        continue;
                    }
                    if (isAnimesh && !allowVehAnimesh)
                    {
                        continue;
                    }
                    if (!isAnimesh && av->mInAir)
                    {
                        continue;
                    }
                    const LLVector3 avPos = av->getRenderPosition();
                    if (!std::isfinite(avPos.mV[VX]) || !std::isfinite(avPos.mV[VY]) || !std::isfinite(avPos.mV[VZ]))
                    {
                        continue;
                    }
                    const float dx = avPos.mV[VX] - camOriginArr[0];
                    const float dy = avPos.mV[VY] - camOriginArr[1];
                    const float dSq = dx * dx + dy * dy;
                    if (!isSelf && dSq > maxRadiusSq)
                    {
                        continue;
                    }
                    if (isSelf && dSq > (maxRadiusM + 8.0f) * (maxRadiusM + 8.0f))
                    {
                        continue;
                    }
                    candidates.push_back({av, isSelf ? -1.0f : dSq, isSelf, isAnimesh});
                }

                // Also pick up up to 4 driverless moving physical root objects (rolling carts/sleds/vehicles)
                if (allowVehAnimesh && vehCandidates.size() < 6u)
                {
                    const S32 numObjs = std::min<S32>(gObjectList.getNumObjects(), 4096);
                    for (S32 oi = 0; oi < numObjs && vehCandidates.size() < 8u; ++oi)
                    {
                        LLViewerObject* obj = gObjectList.getObject(oi);
                        if (!obj || obj->isDead() || !obj->isRoot() || !obj->flagUsePhysics() ||
                            obj->isAvatar() || obj->isAttachment())
                        {
                            continue;
                        }
                        const LLVector3 vel = obj->getVelocity();
                        const float horizVelSq = vel.mV[VX] * vel.mV[VX] + vel.mV[VY] * vel.mV[VY];
                        if (horizVelSq > 0.16f && std::fabs(vel.mV[VZ]) < 2.2f)
                        {
                            addVehicleCandidate(obj, false);
                        }
                    }
                }

                if (candidates.size() > 16u)
                {
                    std::partial_sort(
                        candidates.begin(), candidates.begin() + 16u, candidates.end(),
                        [](const CandAv& a, const CandAv& b) { return a.distSq < b.distSq; });
                    candidates.resize(16u);
                }
                if (vehCandidates.size() > 6u)
                {
                    std::partial_sort(
                        vehCandidates.begin(), vehCandidates.begin() + 6u, vehCandidates.end(),
                        [](const CandVehicle& a, const CandVehicle& b) { return a.distSq < b.distSq; });
                    vehCandidates.resize(6u);
                }

                std::array<FiredodoD3D12NativeCutoverState::SnowTrailStampCpu48, kDirectNativeMaxSnowTrailStamps> stamps{};
                U32 stampCount = 0u;
                const float snowDepthScale = std::clamp(snowSnap.snowDepthCm * (1.0f / 6.0f), 0.25f, 1.65f);

                auto trackPrevPos = [&](std::uint64_t ptKey, float cx, float cy, float cz,
                                        float maxStepM, float& outPx, float& outPy, float& outPz, bool& outHadPrev) {
                    outPx = cx;
                    outPy = cy;
                    outPz = cz;
                    outHadPrev = false;
                    auto it = sPrevTrailPtMap.find(ptKey);
                    if (it != sPrevTrailPtMap.end() && (frameNum - it->second.lastFrame) <= 6u)
                    {
                        const float dx = cx - it->second.pos[0];
                        const float dy = cy - it->second.pos[1];
                        if ((dx * dx + dy * dy) <= (maxStepM * maxStepM))
                        {
                            outPx = it->second.pos[0];
                            outPy = it->second.pos[1];
                            outPz = it->second.pos[2];
                            outHadPrev = true;
                        }
                    }
                    sPrevTrailPtMap[ptKey] = {{cx, cy, cz}, frameNum};
                };

                // 1. Emit avatar & Animesh animal/NPC footprints
                for (const CandAv& c : candidates)
                {
                    if (stampCount + 2u > kDirectNativeMaxSnowTrailStamps)
                    {
                        break;
                    }
                    LLVOAvatar* av = c.av;
                    const LLVector3 fallbackPos = av->getRenderPosition();
                    const LLVector3 avFwd3 = LLVector3::x_axis * av->getRenderRotation();
                    float fallbackFwdX = avFwd3.mV[VX];
                    float fallbackFwdY = avFwd3.mV[VY];
                    const float fbLen = std::sqrt(fallbackFwdX * fallbackFwdX + fallbackFwdY * fallbackFwdY);
                    if (fbLen > 1e-3f) { fallbackFwdX /= fbLen; fallbackFwdY /= fbLen; }
                    else { fallbackFwdX = 1.0f; fallbackFwdY = 0.0f; }

                    const LLUUID avId = av->getID();

                    struct LimbSample
                    {
                        LLVector3 pos;
                        LLJoint* refJoint = nullptr;
                        U32 slotIdx = 0u;
                        float halfW = 0.095f;
                        float halfL = 0.165f;
                        bool valid = false;
                    };
                    std::array<LimbSample, 4> limbs{};
                    U32 limbCount = 0u;

                    if (c.isAnimesh)
                    {
                        // Probe quadruped Bento limbs ONLY when an animated rigged mesh on this Animesh
                        // actually binds to mHindLimb* joints (every standard Bento skeleton defines
                        // mHindLimb4Left/Right even on humanoid biped Animesh!).
                        bool meshUsesHindLimb = false;
                        if (LLControlAvatar* ctrlAv = dynamic_cast<LLControlAvatar*>(av))
                        {
                            std::vector<LLVOVolume*> animVols;
                            ctrlAv->getAnimatedVolumes(animVols);
                            for (LLVOVolume* animVol : animVols)
                            {
                                if (!animVol) continue;
                                const LLMeshSkinInfo* skinInfo = animVol->getSkinInfo();
                                if (!skinInfo) continue;
                                for (const std::string& jName : skinInfo->mJointNames)
                                {
                                    if (jName.rfind("mHindLimb", 0) == 0)
                                    {
                                        meshUsesHindLimb = true;
                                        break;
                                    }
                                }
                                if (meshUsesHindLimb) break;
                            }
                        }
                        if (meshUsesHindLimb)
                        {
                            LLJoint* hindL = av->getJoint("mHindLimb4Left");
                            if (!hindL) hindL = av->getJoint("mHindLimb3Left");
                            LLJoint* hindR = av->getJoint("mHindLimb4Right");
                            if (!hindR) hindR = av->getJoint("mHindLimb3Right");
                            if (hindL != nullptr || hindR != nullptr)
                            {
                                LLJoint* frontL = av->getJoint("mHandLeft");
                                if (!frontL) frontL = av->getJoint("mWristLeft");
                                LLJoint* frontR = av->getJoint("mHandRight");
                                if (!frontR) frontR = av->getJoint("mWristRight");
                                LLJoint* quadJoints[4] = {hindL, hindR, frontL, frontR};
                                for (U32 qi = 0u; qi < 4u; ++qi)
                                {
                                    if (!quadJoints[qi]) continue;
                                    const LLVector3 jp = quadJoints[qi]->getWorldPosition();
                                    if (std::isfinite(jp.mV[VX]) && std::isfinite(jp.mV[VY]) && std::isfinite(jp.mV[VZ]))
                                    {
                                        limbs[limbCount++] = {jp, nullptr, qi, 0.072f, 0.105f, true};
                                    }
                                }
                            }
                        }
                    }

                    if (limbCount == 0u)
                    {
                        LLJoint* leftFoot = av->mFootLeftp ? av->mFootLeftp : av->mAnkleLeftp;
                        LLJoint* rightFoot = av->mFootRightp ? av->mFootRightp : av->mAnkleRightp;
                        if (leftFoot)
                        {
                            const LLVector3 lp = leftFoot->getWorldPosition();
                            if (std::isfinite(lp.mV[VX]) && std::isfinite(lp.mV[VY]) && std::isfinite(lp.mV[VZ]))
                            {
                                limbs[limbCount++] = {lp, av->mAnkleLeftp, 0u, 0.095f, 0.165f, true};
                            }
                        }
                        if (rightFoot)
                        {
                            const LLVector3 rp = rightFoot->getWorldPosition();
                            if (std::isfinite(rp.mV[VX]) && std::isfinite(rp.mV[VY]) && std::isfinite(rp.mV[VZ]))
                            {
                                limbs[limbCount++] = {rp, av->mAnkleRightp, 1u, 0.095f, 0.165f, true};
                            }
                        }
                    }

                    if (limbCount > 0u)
                    {
                        float minLimbZ = limbs[0].pos.mV[VZ];
                        for (U32 li = 1u; li < limbCount; ++li)
                        {
                            minLimbZ = std::min(minLimbZ, limbs[li].pos.mV[VZ]);
                        }
                        for (U32 li = 0u; li < limbCount && stampCount < kDirectNativeMaxSnowTrailStamps; ++li)
                        {
                            const auto& lm = limbs[li];
                            const float cx = lm.pos.mV[VX];
                            const float cy = lm.pos.mV[VY];
                            const float cz = lm.pos.mV[VZ];
                            const float liftDz = std::max(0.0f, cz - minLimbZ);
                            const float tLift = std::clamp((liftDz - 0.06f) / 0.22f, 0.0f, 1.0f);
                            const float contactW = 1.0f - (tLift * tLift * (3.0f - 2.0f * tLift));

                            float px = cx, py = cy, pz = cz;
                            bool hadPrev = false;
                            trackPrevPos(hashUuidWithSlot(avId, 1u + lm.slotIdx), cx, cy, cz, 2.2f, px, py, pz, hadPrev);
                            if (contactW <= 0.04f)
                            {
                                continue;
                            }

                            float fwdX = fallbackFwdX;
                            float fwdY = fallbackFwdY;
                            if (lm.refJoint)
                            {
                                const LLVector3 aPos = lm.refJoint->getWorldPosition();
                                const float ax = cx - aPos.mV[VX];
                                const float ay = cy - aPos.mV[VY];
                                const float aLen = std::sqrt(ax * ax + ay * ay);
                                if (std::isfinite(aLen) && aLen > 0.025f && aLen < 0.65f)
                                {
                                    fwdX = ax / aLen;
                                    fwdY = ay / aLen;
                                }
                            }
                            const float moveDx = cx - px;
                            const float moveDy = cy - py;
                            const float moveDist = std::sqrt(moveDx * moveDx + moveDy * moveDy);
                            if (moveDist > 0.03f && !lm.refJoint)
                            {
                                fwdX = moveDx / moveDist;
                                fwdY = moveDy / moveDist;
                            }
                            const float furrowAmt = std::clamp((moveDist - 0.045f) * 6.5f, 0.0f, 1.0f);

                            auto& dst = stamps[stampCount++];
                            dst.currAndPrevXY = {cx, cy, px, py};
                            dst.geomAndStrength = {
                                cz - 0.04f,
                                lm.halfW + 0.022f * furrowAmt,
                                contactW * std::clamp(0.78f + 0.22f * snowDepthScale, 0.55f, 1.0f),
                                std::clamp(0.85f + 0.35f * snowDepthScale + 0.25f * furrowAmt, 0.5f, 1.5f)};
                            dst.dirAndShape = {fwdX, fwdY, lm.halfL, furrowAmt};
                        }
                    }
                    else if (c.isAnimesh && stampCount < kDirectNativeMaxSnowTrailStamps)
                    {
                        // Non-standard Animesh creature fallback: stamp soft moving ground contact from bounding box
                        const LLBBox ab = av->getBoundingBoxAgent();
                        const LLVector3 ac = ab.getCenterAgent();
                        const LLVector3 aExt = ab.getExtentLocal();
                        const float cx = ac.mV[VX];
                        const float cy = ac.mV[VY];
                        const float cz = ac.mV[VZ] - 0.5f * std::max(aExt.mV[VZ], 0.2f);
                        float px = cx, py = cy, pz = cz;
                        bool hadPrev = false;
                        trackPrevPos(hashUuidWithSlot(avId, 9u), cx, cy, cz, 2.5f, px, py, pz, hadPrev);
                        const float mdx = cx - px;
                        const float mdy = cy - py;
                        const float mDist = std::sqrt(mdx * mdx + mdy * mdy);
                        if (hadPrev && mDist > 0.015f && std::fabs(cz - pz) < 0.22f)
                        {
                            const float halfR = std::clamp(std::min(aExt.mV[VX], aExt.mV[VY]) * 0.28f, 0.08f, 0.26f);
                            auto& dst = stamps[stampCount++];
                            dst.currAndPrevXY = {cx, cy, px, py};
                            dst.geomAndStrength = {cz, halfR, 0.85f, 1.10f};
                            dst.dirAndShape = {mdx / mDist, mdy / mDist, halfR * 1.25f, 1.0f};
                        }
                    }
                }

                // 2. Stage 2C: Emit vehicle wheel / sled tracks (cars, wagons, motorcycles, snowmobiles)
                if (allowVehAnimesh)
                {
                    for (const CandVehicle& vc : vehCandidates)
                    {
                        if (stampCount >= kDirectNativeMaxSnowTrailStamps)
                        {
                            break;
                        }
                        LLViewerObject* vObj = vc.root;
                        const LLBBox bbox = vObj->getBoundingBoxAgent();
                        const LLVector3 center = bbox.getCenterAgent();
                        const LLVector3 ext = bbox.getExtentLocal();
                        if (!std::isfinite(center.mV[VX]) || !std::isfinite(center.mV[VY]) || !std::isfinite(center.mV[VZ]))
                        {
                            continue;
                        }
                        const LLQuaternion rot = bbox.getRotation();
                        const LLVector3 ax = LLVector3::x_axis * rot;
                        const LLVector3 ay = LLVector3::y_axis * rot;
                        const LLVector3 az = LLVector3::z_axis * rot;
                        const float halfH = 0.5f * (
                            std::fabs(ax.mV[VZ]) * ext.mV[VX] +
                            std::fabs(ay.mV[VZ]) * ext.mV[VY] +
                            std::fabs(az.mV[VZ]) * ext.mV[VZ]);
                        const float bottomZ = center.mV[VZ] - halfH;
                        if (bottomZ < (waterHeight - 0.12f))
                        {
                            continue; // Boat / submarine below waterline
                        }

                        const LLVector3 vel = vObj->getVelocity();
                        if (std::fabs(vel.mV[VZ]) > 2.4f)
                        {
                            continue; // Climbing / diving aircraft or falling object
                        }

                        const LLUUID vid = vObj->getID();
                        float prevCx = center.mV[VX], prevCy = center.mV[VY], prevBz = bottomZ;
                        bool hadPrevVeh = false;
                        trackPrevPos(hashUuidWithSlot(vid, 100u), center.mV[VX], center.mV[VY], bottomZ, 5.0f, prevCx, prevCy, prevBz, hadPrevVeh);
                        const float mdx = center.mV[VX] - prevCx;
                        const float mdy = center.mV[VY] - prevCy;
                        const float moveDist = std::sqrt(mdx * mdx + mdy * mdy);
                        const float velHoriz = std::sqrt(vel.mV[VX] * vel.mV[VX] + vel.mV[VY] * vel.mV[VY]);
                        if (!hadPrevVeh || (moveDist < 0.012f && velHoriz < 0.15f))
                        {
                            continue;
                        }
                        if (std::fabs(bottomZ - prevBz) > 0.25f)
                        {
                            continue; // Airborne jump or vertical lift
                        }

                        float fwdX = (moveDist > 0.012f) ? (mdx / moveDist) : (vel.mV[VX] / std::max(velHoriz, 1e-3f));
                        float fwdY = (moveDist > 0.012f) ? (mdy / moveDist) : (vel.mV[VY] / std::max(velHoriz, 1e-3f));
                        const float rightX = -fwdY;
                        const float rightY = fwdX;
                        const LLVector3 right3(rightX, rightY, 0.0f);

                        // Compute true lateral width perpendicular to travel direction (independent of SL root-prim orientation)
                        const float projWidth =
                            std::fabs(ax * right3) * ext.mV[VX] +
                            std::fabs(ay * right3) * ext.mV[VY] +
                            std::fabs(az * right3) * ext.mV[VZ];
                        if (projWidth < 0.22f || projWidth > 4.4f)
                        {
                            continue; // Ignore tiny props or giant skyships/platforms
                        }

                        const float vehStrength = std::clamp(0.86f + 0.14f * snowDepthScale, 0.70f, 1.0f);
                        const float vehRimGain = std::clamp(1.05f + 0.30f * snowDepthScale, 0.85f, 1.55f);
                        if (projWidth >= 1.10f && (stampCount + 2u <= kDirectNativeMaxSnowTrailStamps))
                        {
                            // Wide vehicle (car, truck, wagon, ATV, sleigh): twin parallel tracks with raised center snow ridge
                            const float trackHalfSpan = std::clamp(projWidth * 0.36f, 0.42f, 1.35f);
                            const float tireHalfW = std::clamp(projWidth * 0.085f, 0.11f, 0.22f);
                            for (int side = -1; side <= 1; side += 2)
                            {
                                const float sx = center.mV[VX] + rightX * (trackHalfSpan * static_cast<float>(side));
                                const float sy = center.mV[VY] + rightY * (trackHalfSpan * static_cast<float>(side));
                                float psx = sx, psy = sy, psz = bottomZ;
                                bool hadSide = false;
                                trackPrevPos(hashUuidWithSlot(vid, side < 0 ? 101u : 102u), sx, sy, bottomZ, 5.0f, psx, psy, psz, hadSide);
                                auto& dst = stamps[stampCount++];
                                dst.currAndPrevXY = {sx, sy, psx, psy};
                                dst.geomAndStrength = {bottomZ, tireHalfW, vehStrength, vehRimGain};
                                dst.dirAndShape = {fwdX, fwdY, tireHalfW * 1.25f, 1.0f};
                            }
                        }
                        else
                        {
                            // Narrow vehicle (motorcycle, snowmobile, bicycle, sled): single centered track
                            const float trackHalfW = std::clamp(projWidth * 0.18f, 0.09f, 0.18f);
                            auto& dst = stamps[stampCount++];
                            dst.currAndPrevXY = {center.mV[VX], center.mV[VY], prevCx, prevCy};
                            dst.geomAndStrength = {bottomZ, trackHalfW, vehStrength, vehRimGain};
                            dst.dirAndShape = {fwdX, fwdY, trackHalfW * 1.25f, 1.0f};
                        }
                    }
                }

                // Prune stale trail point history periodically
                if ((frameNum & 63u) == 0u && sPrevTrailPtMap.size() > 64u)
                {
                    for (auto it = sPrevTrailPtMap.begin(); it != sPrevTrailPtMap.end(); )
                    {
                        if ((frameNum - it->second.lastFrame) > 180u)
                        {
                            it = sPrevTrailPtMap.erase(it);
                        }
                        else
                        {
                            ++it;
                        }
                    }
                }
                firedodoPublishWeatherSnowTrailStamps(stamps.data(), stampCount);
                if (isAgentAvatarValid() && !gAgentAvatarp->isDead())
                {
                    const LLVector3 avPos = gAgentAvatarp->getRenderPosition();
                    const bool finitePos =
                        std::isfinite(avPos.mV[VX]) && std::isfinite(avPos.mV[VY]) && std::isfinite(avPos.mV[VZ]);
                    firedodoPublishWeatherSnowTrailAnchor(avPos.mV[VX], avPos.mV[VY], avPos.mV[VZ], finitePos);
                }
                else
                {
                    firedodoPublishWeatherSnowTrailAnchor(0.0f, 0.0f, 0.0f, false);
                }
            }
            else
            {
                firedodoPublishWeatherSnowTrailStamps(nullptr, 0u);
                firedodoPublishWeatherSnowTrailAnchor(0.0f, 0.0f, 0.0f, false);
            }

            // Phase 5+ B1: Own-avatar snow/slush footstep crunch trigger (gait touchdown + gliding-AO fallback).
            if (snowSnap.hasSnowFootstepAudio() && isAgentAvatarValid() &&
                !gAgentAvatarp->isDead() && !gAgentAvatarp->isSitting() &&
                !gAgentAvatarp->mInAir && !gAgentAvatarp->mBelowWater)
            {
                struct SelfSnowStepTracker
                {
                    bool initialized = false;
                    bool footWasLifted[2]{false, false};
                    std::array<float, 2> prevRootXY{0.0f, 0.0f};
                    std::array<float, 2> lastStrideXY{0.0f, 0.0f};
                    double lastEvalSec = 0.0;
                    double lastFootStepSec[2]{-10.0, -10.0};
                    double lastAnyStepSec = -10.0;
                    int nextStrideFoot = 0;
                };
                static thread_local SelfSnowStepTracker sStepTrack{};

                const LLVector3 rootPos = gAgentAvatarp->getRenderPosition();
                if (std::isfinite(rootPos.mV[VX]) && std::isfinite(rootPos.mV[VY]) && std::isfinite(rootPos.mV[VZ]) &&
                    rootPos.mV[VZ] > waterHeight + 0.15f)
                {
                    const double nowSec = static_cast<double>(LLFrameTimer::getElapsedSeconds());
                    if (!sStepTrack.initialized || (nowSec - sStepTrack.lastEvalSec) > 0.75)
                    {
                        sStepTrack.initialized = true;
                        sStepTrack.footWasLifted[0] = false;
                        sStepTrack.footWasLifted[1] = false;
                        sStepTrack.prevRootXY = {rootPos.mV[VX], rootPos.mV[VY]};
                        sStepTrack.lastStrideXY = {rootPos.mV[VX], rootPos.mV[VY]};
                        sStepTrack.lastEvalSec = nowSec;
                    }
                    else
                    {
                        const float dt = std::max(1e-3f, static_cast<float>(nowSec - sStepTrack.lastEvalSec));
                        const float rdx = rootPos.mV[VX] - sStepTrack.prevRootXY[0];
                        const float rdy = rootPos.mV[VY] - sStepTrack.prevRootXY[1];
                        const float rDist = std::sqrt(rdx * rdx + rdy * rdy);
                        const float avSpeed = (rDist < 4.0f) ? (rDist / dt) : 0.0f;
                        sStepTrack.prevRootXY = {rootPos.mV[VX], rootPos.mV[VY]};
                        sStepTrack.lastEvalSec = nowSec;

                        const float frontWake = snowSnap.evalCoastalFrontSurfaceWakeAtXY(rootPos.mV[VX], rootPos.mV[VY]);
                        const float effSnowCov = snowSnap.snowCover * frontWake;
                        if (effSnowCov > 0.14f)
                        {
                            const float depthBoost = std::clamp(0.65f + snowSnap.snowDepthCm * 0.055f, 0.55f, 1.15f);
                            const float speedGain = std::clamp(0.45f + avSpeed * 0.16f, 0.45f, 1.0f);
                            const float stepIntensity = std::clamp(effSnowCov * depthBoost * speedGain, 0.15f, 1.0f);
                            const bool isSlush = !snowSnap.keepSnowActive && ((snowSnap.temperatureC >= 0.5f) ||
                                (snowSnap.wetness > 0.28f && snowSnap.rainIntensity > 0.04f));

                            LLJoint* feet[2] = {
                                gAgentAvatarp->mFootLeftp ? gAgentAvatarp->mFootLeftp : gAgentAvatarp->mAnkleLeftp,
                                gAgentAvatarp->mFootRightp ? gAgentAvatarp->mFootRightp : gAgentAvatarp->mAnkleRightp
                            };
                            bool triggeredThisFrame = false;
                            if (feet[0] && feet[1])
                            {
                                const LLVector3 fp0 = feet[0]->getWorldPosition();
                                const LLVector3 fp1 = feet[1]->getWorldPosition();
                                if (std::isfinite(fp0.mV[VZ]) && std::isfinite(fp1.mV[VZ]))
                                {
                                    const float minZ = std::min(fp0.mV[VZ], fp1.mV[VZ]);
                                    const float liftDz[2] = {
                                        std::max(0.0f, fp0.mV[VZ] - minZ),
                                        std::max(0.0f, fp1.mV[VZ] - minZ)
                                    };
                                    for (int fi = 0; fi < 2; ++fi)
                                    {
                                        if (liftDz[fi] > 0.045f)
                                        {
                                            sStepTrack.footWasLifted[fi] = true;
                                        }
                                        else if (sStepTrack.footWasLifted[fi] && liftDz[fi] <= 0.028f)
                                        {
                                            sStepTrack.footWasLifted[fi] = false;
                                            if (avSpeed > 0.25f &&
                                                (nowSec - sStepTrack.lastFootStepSec[fi]) >= 0.24 &&
                                                (nowSec - sStepTrack.lastAnyStepSec) >= 0.14)
                                            {
                                                sStepTrack.lastFootStepSec[fi] = nowSec;
                                                sStepTrack.lastAnyStepSec = nowSec;
                                                sStepTrack.lastStrideXY = {rootPos.mV[VX], rootPos.mV[VY]};
                                                sStepTrack.nextStrideFoot = 1 - fi;
                                                const float panR = (fi == 0) ? 0.42f : 0.58f;
                                                firedodo_weather::publishWeatherSnowFootstepEvent(stepIntensity, panR, isSlush);
                                                triggeredThisFrame = true;
                                            }
                                        }
                                    }
                                }
                            }

                            // Gliding-AO fallback: trigger natural alternating snow crunch when walking with minimal foot lift
                            if (!triggeredThisFrame && avSpeed > 0.42f && (nowSec - sStepTrack.lastAnyStepSec) >= 0.30)
                            {
                                const float sdx = rootPos.mV[VX] - sStepTrack.lastStrideXY[0];
                                const float sdy = rootPos.mV[VY] - sStepTrack.lastStrideXY[1];
                                const float strideDist = std::sqrt(sdx * sdx + sdy * sdy);
                                if (strideDist >= 0.62f && strideDist < 4.5f)
                                {
                                    const int fi = sStepTrack.nextStrideFoot;
                                    sStepTrack.nextStrideFoot = 1 - fi;
                                    sStepTrack.lastFootStepSec[fi] = nowSec;
                                    sStepTrack.lastAnyStepSec = nowSec;
                                    sStepTrack.lastStrideXY = {rootPos.mV[VX], rootPos.mV[VY]};
                                    const float panR = (fi == 0) ? 0.42f : 0.58f;
                                    firedodo_weather::publishWeatherSnowFootstepEvent(stepIntensity, panR, isSlush);
                                }
                            }
                        }
                    }
                }
            }

            // Phase 5+ B5: Harvest up to 8 nearest outdoor avatars' mouth positions & breath cadence for Cold Breath Vapor.
            if (snowSnap.hasColdBreath())
            {
                struct PrevBreathAv
                {
                    std::array<float, 2> xy{0.0f, 0.0f};
                    double lastSec = 0.0;
                    float lastWeatherTimeSec = 0.0f;
                    float smoothSpeed = 0.0f;
                    float accumPhase01 = -1.0f;
                    U32 lastFrame = 0u;
                };
                static thread_local std::unordered_map<std::uint64_t, PrevBreathAv> sPrevBreathMap;

                struct BreathCand
                {
                    LLVOAvatar* av = nullptr;
                    float distSq = 0.0f;
                    bool isSelf = false;
                };
                std::vector<BreathCand> bCands;
                bCands.reserve(16u);

                constexpr float kMaxBreathDistSq = 22.0f * 22.0f;
                for (LLCharacter* charp : LLCharacter::sInstances)
                {
                    LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(charp);
                    if (!av || av->isDead() || av->mBelowWater || av->isControlAvatar() || !av->mHeadp)
                    {
                        continue;
                    }
                    const LLVector3 hp = av->mHeadp->getWorldPosition();
                    if (!std::isfinite(hp.mV[VX]) || !std::isfinite(hp.mV[VY]) || !std::isfinite(hp.mV[VZ]))
                    {
                        continue;
                    }
                    if (hp.mV[VZ] < waterHeight + 0.12f)
                    {
                        continue;
                    }
                    const float dx = hp.mV[VX] - camOriginArr[0];
                    const float dy = hp.mV[VY] - camOriginArr[1];
                    const float dz = hp.mV[VZ] - camOriginArr[2];
                    const float dSq = dx * dx + dy * dy + dz * dz;
                    const bool isSelf = av->isSelf();
                    if (!isSelf && dSq > kMaxBreathDistSq)
                    {
                        continue;
                    }
                    bCands.push_back({av, isSelf ? -1.0f : dSq, isSelf});
                }

                std::sort(bCands.begin(), bCands.end(), [](const BreathCand& a, const BreathCand& b) noexcept {
                    return a.distSq < b.distSq;
                });

                std::array<WeatherBreathEmitterCpu32, kDirectNativeMaxWeatherBreathEmitters> bEmitters{};
                U32 bCount = 0u;
                const double nowSec = static_cast<double>(LLFrameTimer::getElapsedSeconds());
                for (const BreathCand& bc : bCands)
                {
                    if (bCount >= kDirectNativeMaxWeatherBreathEmitters)
                    {
                        break;
                    }
                    LLVOAvatar* av = bc.av;
                    const LLVector3 headPos = av->mHeadp->getWorldPosition();
                    const LLQuaternion headRot = av->mHeadp->getWorldRotation();
                    LLVector3 headFwd = LLVector3(1.0f, 0.0f, 0.0f) * headRot;
                    if (!headFwd.isFinite() || headFwd.normalize() < 1e-4f)
                    {
                        headFwd.setVec(1.0f, 0.0f, 0.0f);
                    }
                    // SL head joint mouth/nose exhale origin: +13.5cm forward, -2.5cm below head pivot (7.5cm below eye line)
                    const LLVector3 mouthPos = headPos + LLVector3(0.135f, 0.0f, -0.025f) * headRot;
                    if (!std::isfinite(mouthPos.mV[VX]) || !std::isfinite(mouthPos.mV[VY]) || !std::isfinite(mouthPos.mV[VZ]))
                    {
                        continue;
                    }

                    const LLUUID avId = av->getID();
                    std::uint64_t lo = 0u, hi = 0u;
                    std::memcpy(&lo, avId.mData, sizeof(std::uint64_t));
                    std::memcpy(&hi, avId.mData + 8u, sizeof(std::uint64_t));
                    const std::uint64_t key = lo ^ (hi * 0x9E3779B97F4A7C15ull);
                    auto& prev = sPrevBreathMap[key];
                    float speedMs = 0.0f;
                    if (prev.lastFrame != 0u && (nowSec - prev.lastSec) > 1e-3 && (nowSec - prev.lastSec) < 0.75)
                    {
                        const float dt = static_cast<float>(nowSec - prev.lastSec);
                        const float mdx = mouthPos.mV[VX] - prev.xy[0];
                        const float mdy = mouthPos.mV[VY] - prev.xy[1];
                        const float dist = std::sqrt(mdx * mdx + mdy * mdy);
                        const float rawSpd = (dist < 4.0f) ? (dist / dt) : 0.0f;
                        prev.smoothSpeed = prev.smoothSpeed * 0.85f + rawSpd * 0.15f;
                        speedMs = prev.smoothSpeed;
                    }
                    else
                    {
                        prev.smoothSpeed = 0.0f;
                    }
                    const float rateHz = std::clamp(0.25f + speedMs * 0.045f, 0.25f, 0.46f);
                    const float weatherDt =
                        (prev.lastFrame != 0u && snowSnap.weatherTimeSec >= prev.lastWeatherTimeSec)
                            ? std::clamp(snowSnap.weatherTimeSec - prev.lastWeatherTimeSec, 0.0f, 0.5f)
                            : 0.0f;
                    if (prev.accumPhase01 < 0.0f)
                    {
                        prev.accumPhase01 = static_cast<float>((key ^ (key >> 23u)) & 0xFFFFu) * (1.0f / 65536.0f);
                    }
                    else if (weatherDt > 0.0f)
                    {
                        prev.accumPhase01 = std::fmod(prev.accumPhase01 + rateHz * weatherDt, 1.0f);
                        if (prev.accumPhase01 < 0.0f) prev.accumPhase01 += 1.0f;
                    }
                    prev.xy = {mouthPos.mV[VX], mouthPos.mV[VY]};
                    prev.lastSec = nowSec;
                    prev.lastWeatherTimeSec = snowSnap.weatherTimeSec;
                    prev.lastFrame = frameNum;

                    auto& dst = bEmitters[bCount++];
                    dst.mouthPosAndRate = {mouthPos.mV[VX], mouthPos.mV[VY], mouthPos.mV[VZ], rateHz};
                    dst.fwdDirAndPhase = {headFwd.mV[VX], headFwd.mV[VY], headFwd.mV[VZ], prev.accumPhase01};
                }

                if ((frameNum & 127u) == 0u && sPrevBreathMap.size() > 32u)
                {
                    for (auto it = sPrevBreathMap.begin(); it != sPrevBreathMap.end(); )
                    {
                        if ((frameNum - it->second.lastFrame) > 240u) it = sPrevBreathMap.erase(it);
                        else ++it;
                    }
                }
                firedodoPublishWeatherBreathEmitters(bEmitters.data(), bCount);
            }
            else
            {
                firedodoPublishWeatherBreathEmitters(nullptr, 0u);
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
            // Section 9D: Neighbor regions have different water heights -> no water that moves (seaSurface.moves stays
            // false), so that nothing tears along the borders.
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
            // Flat water out to the horizon, 9x9 corners. The waves of the weather lie in grids of their own around the
            // camera (below), and the pixels of this one leave out the place where those are.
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

            // The surface that the waves of the weather move: three grids inside each other (firedodo_d3d12_water_grid.h),
            // uploaded once and drawn as one. The vertex shader puts them around the camera.
            SeaSurfaceFrame& seaSurface = nativeCutoverState().seaSurface;
            const auto weatherWaterSnap = firedodo_weather::readGlobalWeatherSnapshot();
            if (weatherWaterSnap.hasEnhancedWater() &&
                weatherWaterSnap.waterWaveStrength > 1e-3f && weatherWaterSnap.waterGeoWaveScale > 1e-3f)
            {
                static thread_local std::uint64_t sSeaArenaGen = 0u;
                static thread_local S32 sSeaArenaBaseVert = 0;
                static thread_local U32 sSeaArenaFirstIdx = 0u;
                static thread_local U32 sSeaArenaIdxCount = 0u;
                static thread_local U32 sSeaArenaTriedAt = 0u; // when there was no room for it
                if (sSeaArenaGen != sStaticArenaGeneration ||
                    (sSeaArenaIdxCount == 0u && frameNum - sSeaArenaTriedAt >= 120u))
                {
                    const SeaGridMesh mesh = buildSeaGridMesh();
                    std::vector<D3D12NativeSceneVertex> seaVerts(mesh.corners.size());
                    for (std::size_t i = 0u; i < mesh.corners.size(); ++i)
                    {
                        D3D12NativeSceneVertex& v = seaVerts[i];
                        v.position[0] = mesh.corners[i].xM;
                        v.position[1] = mesh.corners[i].yM;
                        v.uv[0] = mesh.corners[i].level;
                    }
                    sSeaArenaGen = sStaticArenaGeneration;
                    sSeaArenaTriedAt = frameNum;
                    sSeaArenaIdxCount = allocStaticArenaRawSpan(
                                            seaVerts.data(), static_cast<U32>(seaVerts.size()),
                                            mesh.indices.data(), static_cast<U32>(mesh.indices.size()),
                                            sSeaArenaBaseVert, sSeaArenaFirstIdx)
                        ? static_cast<U32>(mesh.indices.size())
                        : 0u;
                }
                if (sSeaArenaIdxCount > 0u && mergedDraws.size() < kMaxDirectNativeSceneDraws)
                {
                    const float anchorX = std::floor(camOriginArr[0]);
                    const float anchorY = std::floor(camOriginArr[1]);
                    constexpr float kReachM = kSeaGridHalfM + 2.0f * kSeaGridLevels.back().stepM;
                    D3D12NativeMeshDrawItem seaDraw{};
                    seaDraw.drawId = 0u;
                    seaDraw.firstIndex = sSeaArenaFirstIdx;
                    seaDraw.indexCount = sSeaArenaIdxCount;
                    seaDraw.baseVertex = sSeaArenaBaseVert;
                    seaDraw.textureSlot = waterNormalTexSlot;
                    seaDraw.normalTextureSlot = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? waterNormalTexSlot : 0u;
                    seaDraw.materialFlags = firedodoIsWorldTexSrvSlot(waterNormalTexSlot) ? 1u : 0u;
                    seaDraw.pipelineKind = 3u;
                    seaDraw.isWater = true;
                    seaDraw.useStaticArena = true;
                    seaDraw.hasLocalCenter = true;
                    seaDraw.localCenter = {0.0f, 0.0f, 0.0f};
                    seaDraw.worldHalfExtents = {kReachM, kReachM, 2.5f};
                    seaDraw.worldMatrixCamRel = {
                        1.0f, 0.0f, 0.0f, anchorX - camOriginArr[0],
                        0.0f, 1.0f, 0.0f, anchorY - camOriginArr[1],
                        0.0f, 0.0f, 1.0f, waterHeight - camOriginArr[2],
                        0.0f, 0.0f, 0.0f, 1.0f};
                    seaDraw.baseColor = waterFogColor;
                    // The first number tells the water shaders that these are the grids that move.
                    seaDraw.materialParams = {1.0f, 0.02f, waterFogDensity, waterHeight};
                    pushMergedDraw(seaDraw, 0u);
                    ++waterDrawsEmitted;
                    seaSurface.anchor = {anchorX, anchorY};
                    seaSurface.moves = true;
                }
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

            firedodo_weather::WeatherDaylight& daylight = out.weatherDaylight;
            if (weatherSnap.active && in.surfaceLight)
            {
                const auto& light = *in.surfaceLight;
                firedodo_weather::RegionLight region{};
                region.sunRgb = light.sunlight;
                region.ambientRgb = light.ambient;
                region.blueDensity = light.blueDensity;
                region.hazeDensity = light.hazeDensity;
                region.densityMultiplier = light.densityMultiplier;
                region.maxY = light.maxY;
                region.lightNormY = light.lightNorm[1];
                region.lightUp = light.lightDirection[2];
                region.cloudShadow = std::clamp(light.cloudShadow, 0.0f, 1.0f);
                region.sunScale = light.skySunlightScale;
                region.ambientScale = light.skyAmbientScale;
                region.probeAmbiance = skyProbeAmb;
                region.skyScale = std::max(skyHdrScale, 0.05f);
                region.sunUp = isSunUp;
                region.classic = light.classicMode > 0.5f;
                // There is less light down in the fog than up above it. The camera often looks down at the avatar from
                // above, and the ground must not get lighter because it does.
                float lightZ = camOriginArr[2];
                if (isAgentAvatarValid() && !gAgentAvatarp->isDead())
                {
                    const float avatarZ = gAgentAvatarp->getRenderPosition().mV[VZ];
                    if (std::isfinite(avatarZ))
                    {
                        lightZ = std::clamp(avatarZ, lightZ - 40.0f, lightZ);
                    }
                }
                daylight = firedodo_weather::weatherDaylight(
                    weatherSnap.cloudCoverage * weatherSnap.cloudBlendWeight,
                    weatherSnap.cloudDarkness,
                    weatherSnap.sunlightScale,
                    weatherSnap.snowCover,
                    firedodo_weather::fogAbove(
                        weatherSnap.fogExtinction, weatherSnap.fogBaseZ, weatherSnap.fogScaleHeight, lightZ),
                    region);
            }

            if (weatherSnap.active)
            {
                firedodo_weather::EepLightingBlendValues weatherBlend{};
                weatherBlend.ambientRgb = {ambR, ambG, ambB};
                weatherBlend.cloudRawRgb = {cldRawR, cldRawG, cldRawB};
                weatherBlend.cloudShadow = cloudShadow;
                weatherBlend.cloudScale = cldScale;
                weatherBlend.cloudDensity1 = cldDens1;
                firedodo_weather::applyWeatherToEepLighting(weatherSnap, weatherBlend);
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

            const auto underClouds = [&](const std::array<float, 3>& srgb, float up) noexcept {
                return firedodo_weather::skyColourUnder(daylight, srgb, up, skyHdrScale);
            };
            const auto zenSkySrgb = underClouds(
                evalStockSkySrgb2x(1.0f, std::clamp(sCachedSunDirection[2] * 0.45f, -1.0f, 1.0f), false), 1.0f);
            const auto horSkySrgb = underClouds(
                evalStockSkySrgb2x(firedodo_weather::kHorizonUp, 0.0f, false), firedodo_weather::kHorizonUp);
            const auto midSkySrgb = underClouds(evalStockSkySrgb2x(0.42f, 0.0f, false), 0.42f);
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
            const auto cloudSrgb = underClouds({
                std::clamp(cldRawR * cldIllumR, 0.0f, 5.0f),
                std::clamp(cldRawG * cldIllumG, 0.0f, 5.0f),
                std::clamp(cldRawB * cldIllumB, 0.0f, 5.0f)}, 0.60f);
            const float cldR = cloudSrgb[0];
            const float cldG = cloudSrgb[1];
            const float cldB = cloudSrgb[2];
            if (daylight.sun < 1.0f)
            {
                using firedodo_weather::daylight_detail::toLinear;
                using firedodo_weather::daylight_detail::toSrgb;
                directR = toSrgb(toLinear(directR) * daylight.sun);
                directG = toSrgb(toLinear(directG) * daylight.sun);
                directB = toSrgb(toLinear(directB) * daylight.sun);
            }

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
            const float greyUnderClouds = firedodo_weather::daylight_detail::luminance(daylight.onWhite);
            const float probeSkyNeutLin = firedodo_weather::daylight_detail::mix(
                srgbToLinearCh(probeSkyNeutSrgb[0]) * skyHdrScale,
                greyUnderClouds * firedodo_weather::overcastDome(0.42f), daylight.closed);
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
                if (!LLPipeline::sRenderAttachedLights) return;
                LLVOAvatar* av = vov->getAvatar();
                if (av && (av->isDead() || av->isVisuallyMuted() || av->isInMuteList() || av->isRlvSilhouette())) return;
            }
            const bool hasLiveDr = vov->mDrawable.notNull() && !vov->mDrawable->isDead();
            if (hasLiveDr && vov->mDrawable->isState(LLDrawable::FORCE_INVISIBLE)) return;

            const bool isSpot = vov->isLightSpotlight();
            const float rawRadius = vov->getLightRadius();
            // Match Firestorm OpenGL pipeline.cpp:16537 (s = volume->getLightRadius() * 1.5f) for both
            // omni point lights and spotlights so indoor club lights match Firestorm's reach and fill.
            const float radius = std::clamp(rawRadius * 1.5f, 0.05f, 64.0f);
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
            // Match Firestorm OpenGL pipeline.cpp:386,16581 (DEFERRED_LIGHT_FALLOFF = 0.5f).
            gl.colorLinearAndFalloff[3] = std::clamp(vov->getLightFalloff(0.5f), 0.0f, 4.0f);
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
        std::array<U32, kFiredodoPunctualLightMaskWords> slotChangedMask{};
        if (regionChangedOrUnloaded)
        {
            sPrevLightSlotKeys.fill(0u);
            sPrevLightSlotStateHashes.fill(0u);
            slotChangedMask.fill(0xFFFFFFFFu);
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
        // O(N) open-addressed lookup table for persistent slot assignment across up to 512 lights.
        static constexpr std::size_t kPrevSlotHashCap = 1024u;
        static constexpr std::size_t kPrevSlotHashMask = kPrevSlotHashCap - 1u;
        struct PrevSlotHashEntry
        {
            U64 key = 0u;
            U16 slot = 0xFFFFu;
        };
        std::array<PrevSlotHashEntry, kPrevSlotHashCap> prevHashTable{};
        for (std::size_t s = 0u; s < kFiredodoMaxPunctualLights; ++s)
        {
            const U64 pk = sPrevLightSlotKeys[s];
            if (pk == 0u) continue;
            std::size_t hIdx = static_cast<std::size_t>((pk ^ (pk >> 30u)) * 0xBF58476D1CE4E5B9ull) & kPrevSlotHashMask;
            for (std::size_t p = 0u; p < kPrevSlotHashCap; ++p)
            {
                auto& e = prevHashTable[(hIdx + p) & kPrevSlotHashMask];
                if (e.key == 0u)
                {
                    e.key = pk;
                    e.slot = static_cast<U16>(s);
                    break;
                }
            }
        }
        const std::size_t nBuilt = std::min<std::size_t>(sBuiltPriorityLights.size(), kFiredodoMaxPunctualLights);
        for (std::size_t ci = 0u; ci < nBuilt; ++ci)
        {
            const U64 key = sLightCands[ci].stableKey;
            if (key == 0u) continue;
            std::size_t hIdx = static_cast<std::size_t>((key ^ (key >> 30u)) * 0xBF58476D1CE4E5B9ull) & kPrevSlotHashMask;
            for (std::size_t p = 0u; p < kPrevSlotHashCap; ++p)
            {
                const auto& e = prevHashTable[(hIdx + p) & kPrevSlotHashMask];
                if (e.key == 0u) break;
                if (e.key == key && newSlotKeys[e.slot] == 0u)
                {
                    const std::size_t s = e.slot;
                    newSlotKeys[s] = key;
                    slottedLights[s] = sBuiltPriorityLights[ci];
                    newSlotStateHashes[s] = computeLightStateHash(slottedLights[s]);
                    candPlaced[ci] = true;
                    break;
                }
            }
        }
        std::size_t freeCursor = 0u;
        for (std::size_t ci = 0u; ci < nBuilt; ++ci)
        {
            if (candPlaced[ci]) continue;
            const U64 key = sLightCands[ci].stableKey;
            while (freeCursor < kFiredodoMaxPunctualLights && newSlotKeys[freeCursor] != 0u)
            {
                ++freeCursor;
            }
            if (freeCursor < kFiredodoMaxPunctualLights)
            {
                newSlotKeys[freeCursor] = key;
                slottedLights[freeCursor] = sBuiltPriorityLights[ci];
                newSlotStateHashes[freeCursor] = computeLightStateHash(slottedLights[freeCursor]);
                candPlaced[ci] = true;
                ++freeCursor;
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
