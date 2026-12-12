/**
 * @file llsky.cpp
 * @brief IndraWorld sky class
 *
 * $LicenseInfo:firstyear=2000&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

//  Ideas:
//      -haze should be controlled by global query from sims
//      -need secondary optical effects on sun (flare)
//      -stars should be brought down from sims
//      -star intensity should be driven by global ambient level from sims,
//       so that eclipses, etc can be easily done.
//

#include "llviewerprecompiledheaders.h"

#include "llsky.h"
#include "firedodo_emboss_direction.h"
#include "firedodo_sky_beacon_probe.h"

// linden library includes
#include "llerror.h"
#include "llframetimer.h"
#include "llmath.h"
#include "math.h"
#include "v4color.h"

#include "llviewerobjectlist.h"
#include "llviewerobject.h"
#include "llviewercamera.h"
#include "pipeline.h"
#include "lldrawpool.h"

#include "llvosky.h"
#include "llcubemap.h"
#include "llviewercontrol.h"
#include "llenvironment.h"
#include "llvoavatarself.h"
#include "llvowlsky.h"

#include <utility>

F32 azimuth_from_vector(const LLVector3 &v);
F32 elevation_from_vector(const LLVector3 &v);

LLSky gSky;

namespace
{
thread_local FiredodoSkyBeaconProof* sSkyBeaconProof = nullptr;
thread_local FiredodoEmbossDirectionProof* sEmbossDirectionProof = nullptr;
FiredodoEmbossDirections sEmbossDirections;
}

LLVector3 firedodoNudgeEmbossSun(const LLVector3& sun_dir_cfr) noexcept
{
    // Keep the relief visible on upward faces around noon.
    F32 sunDot = llmax(0.f, sun_dir_cfr.mV[VZ]);
    sunDot *= sunDot;
    const LLVector3 adjustedDir = (sun_dir_cfr + LLVector3(0.f, -0.70711f, 0.70711f)) * 0.5f;
    LLVector3 nudged = adjustedDir * sunDot + sun_dir_cfr * (1.0f - sunDot);
    nudged.normalize();
    return nudged;
}

void firedodoResetEmbossDirections() noexcept
{
    sEmbossDirections = {};
}

void firedodoPublishEmbossSun(const LLVector3& nudged) noexcept
{
    sEmbossDirections.nudgedSun = nudged;
}

void firedodoPublishEmbossMoon(const LLVector3& raw) noexcept
{
    sEmbossDirections.rawMoon = raw;
}

LLVector3 firedodoReadEmbossLightDirection(const LLFace* face, FiredodoEmbossDirectionProof*& observed) noexcept
{
    auto* const proof = sEmbossDirectionProof;
    observed = proof && (!proof->watchedFace || proof->watchedFace == face) ? proof : nullptr;
#if LL_WINDOWS
    extern bool firedodoIsNativeD3D12FullCutoverActive() noexcept;
    extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
    const bool useNative = (!proof || !proof->forceLegacy) &&
        firedodoIsNativeD3D12FullCutoverActive() && firedodoIsNativeD3D12ZeroGlModeActive();
#else
    constexpr bool useNative = false;
#endif
    const auto& directions = useNative ? sEmbossDirections : FiredodoEmbossDirections{
        gSky.mVOSkyp->mBumpSunDir, gSky.mVOSkyp->getMoon().getDirection()};
    const LLVector3 primary = directions.primary();
    if (observed)
    {
        if (useNative) ++observed->nativeReads;
        else ++observed->legacyReads;
        observed->directions = directions;
        observed->primary = primary;
    }
    return primary;
}

FiredodoEmbossDirectionProof* firedodoExchangeEmbossDirectionProofForTest(FiredodoEmbossDirectionProof* proof) noexcept
{
    return std::exchange(sEmbossDirectionProof, proof);
}

FiredodoEmbossDirections firedodoExchangeEmbossDirectionsForTest(const FiredodoEmbossDirections& directions) noexcept
{
    return std::exchange(sEmbossDirections, directions);
}

FiredodoSkyBeaconProof* firedodoExchangeSkyBeaconProofForTest(FiredodoSkyBeaconProof* proof) noexcept
{
    return std::exchange(sSkyBeaconProof, proof);
}

// ---------------- LLSky ----------------
//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

LLSky::LLSky()
{
    // Set initial clear color to black
    // Set fog color
    mFogColor.mV[VRED] = mFogColor.mV[VGREEN] = mFogColor.mV[VBLUE] = 0.5f;
    mFogColor.mV[VALPHA] = 0.0f;

    mLightingGeneration = 0;
    mUpdatedThisFrame = true;
}


LLSky::~LLSky()
{
}

void LLSky::cleanup()
{
    mVOSkyp = NULL;
    firedodoResetEmbossDirections();
    mVOWLSkyp = NULL;
}

void LLSky::destroyGL()
{
    if (!mVOSkyp.isNull() && mVOSkyp->getCubeMap())
    {
        mVOSkyp->cleanupGL();
    }
    if (mVOWLSkyp.notNull())
    {
        mVOWLSkyp->cleanupGL();
    }
}

void LLSky::restoreGL()
{
    if (mVOSkyp)
    {
        mVOSkyp->restoreGL();
    }
    if (mVOWLSkyp)
    {
        mVOWLSkyp->restoreGL();
    }
}

void LLSky::resetVertexBuffers()
{
    if (gSky.mVOSkyp.notNull())
    {
        gPipeline.resetVertexBuffers(gSky.mVOSkyp->mDrawable);
        gPipeline.markRebuild(gSky.mVOSkyp->mDrawable, LLDrawable::REBUILD_ALL);
    }
    if (gSky.mVOWLSkyp.notNull())
    {
        gSky.mVOWLSkyp->resetVertexBuffers();
        gPipeline.resetVertexBuffers(gSky.mVOWLSkyp->mDrawable);
        gPipeline.markRebuild(gSky.mVOWLSkyp->mDrawable, LLDrawable::REBUILD_ALL);
    }
}

void LLSky::setSunScale(F32 sun_scale)
{
    if(mVOSkyp.notNull())
    {
        mVOSkyp->setSunScale(sun_scale);
    }
}

void LLSky::setMoonScale(F32 moon_scale)
{
    if(mVOSkyp.notNull())
    {
        mVOSkyp->setMoonScale(moon_scale);
    }
}

void LLSky::setSunTextures(const LLUUID& sun_texture, const LLUUID& sun_texture_next)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setSunTextures(sun_texture, sun_texture_next);
    }
}

void LLSky::setMoonTextures(const LLUUID& moon_texture, const LLUUID& moon_texture_next)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setMoonTextures(moon_texture, moon_texture_next);
    }
}

void LLSky::setCloudNoiseTextures(const LLUUID& cloud_noise_texture, const LLUUID& cloud_noise_texture_next)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setCloudNoiseTextures(cloud_noise_texture, cloud_noise_texture_next);
    }
}

void LLSky::setBloomTextures(const LLUUID& bloom_texture, const LLUUID& bloom_texture_next)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setBloomTextures(bloom_texture, bloom_texture_next);
    }
}

void LLSky::setSunAndMoonDirectionsCFR(const LLVector3 &sun_direction, const LLVector3 &moon_direction)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setSunAndMoonDirectionsCFR(sun_direction, moon_direction);
    }
}

void LLSky::setSunDirectionCFR(const LLVector3 &sun_direction)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setSunDirectionCFR(sun_direction);
    }
}

void LLSky::setMoonDirectionCFR(const LLVector3 &moon_direction)
{
    if(mVOSkyp.notNull()) {
        mVOSkyp->setMoonDirectionCFR(moon_direction);
    }
}

//////////////////////////////////////////////////////////////////////
// Public Methods
//////////////////////////////////////////////////////////////////////

void LLSky::init()
{
    mVOWLSkyp = static_cast<LLVOWLSky*>(gObjectList.createObjectViewer(LLViewerObject::LL_VO_WL_SKY, NULL));
    mVOWLSkyp->init();
    gPipeline.createObject(mVOWLSkyp.get());

    mVOSkyp = (LLVOSky *)gObjectList.createObjectViewer(LLViewerObject::LL_VO_SKY, NULL);
    firedodoResetEmbossDirections();
    mVOSkyp->init();
    gPipeline.createObject(mVOSkyp.get());

    gSky.setFogRatio(gSavedSettings.getF32("RenderFogRatio"));

    mUpdatedThisFrame = true;
}


void LLSky::setCloudDensityAtAgent(F32 cloud_density)
{
    if (mVOSkyp)
    {
        mVOSkyp->setCloudDensity(cloud_density);
    }
}


void LLSky::setWind(const LLVector3& average_wind)
{
    if (mVOSkyp)
    {
        mVOSkyp->setWind(average_wind);
    }
}

void LLSky::addSunMoonBeacons()
{
    auto* const proof = sSkyBeaconProof;
    if (proof)
    {
        ++proof->calls;
        proof->viewerFrame = LLFrameTimer::getFrameCount();
    }
    if (!gAgentAvatarp) return;

    static LLUICachedControl<bool> show_sun_beacon("sunbeacon", false);
    static LLUICachedControl<bool> show_moon_beacon("moonbeacon", false);

    const bool showSun = show_sun_beacon;
    const bool showMoon = show_moon_beacon;
#if LL_WINDOWS
    extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
    const bool nativeUi = firedodoIsNativeD3D12UiPassScopeActive();
#else
    constexpr bool nativeUi = false;
#endif
    if (proof)
    {
        proof->nativeUi = nativeUi;
        proof->requestedMask = (showSun ? 1u : 0u) | (showMoon ? 2u : 0u);
    }
    if (!showSun && !showMoon) return;

    const bool useEffectiveEep = nativeUi && (!proof || !proof->forceLegacy);
    LLSettingsSky::ptr_t sky;
    if (useEffectiveEep)
    {
        if (!LLEnvironment::instanceExists()) return;
        sky = LLEnvironment::instance().getCurrentSky();
        if (!sky) return;
    }
    else if (!mVOSkyp) return;

    const LLVector3 origin = gAgentAvatarp->getPositionAgent();
    const auto emit = [&](std::size_t index, const LLVector3& direction, const LLColor4& color) {
        auto* body = proof ? &proof->bodies[index] : nullptr;
        if (body)
        {
            proof->source = useEffectiveEep ? FiredodoSkyBeaconSource::EffectiveEep : FiredodoSkyBeaconSource::LegacySky;
            if (useEffectiveEep) ++proof->effectiveReads;
            else ++proof->legacyReads;
            body->origin = {origin.mV[VX], origin.mV[VY], origin.mV[VZ]};
            body->direction = {direction.mV[VX], direction.mV[VY], direction.mV[VZ]};
        }
        renderSunMoonBeacons(origin, direction, color, body);
    };
    if (showSun)
        emit(0u, useEffectiveEep ? sky->getSunDirection() : mVOSkyp->getSun().getDirection(), LLColor4(1.f, 0.5f, 0.f, 0.5f));
    if (showMoon)
        emit(1u, useEffectiveEep ? sky->getMoonDirection() : mVOSkyp->getMoon().getDirection(), LLColor4(1.f, 0.f, 0.8f, 0.5f));
}

//////////////////////////////////////////////////////////////////////
// Private Methods
//////////////////////////////////////////////////////////////////////


LLColor4 LLSky::getSkyFogColor() const
{
    if (mVOSkyp)
    {
        return mVOSkyp->getSkyFogColor();
    }

    return LLColor4(1.f, 1.f, 1.f, 1.f);
}

void LLSky::updateFog(const F32 distance)
{
    if (mVOSkyp)
    {
        mVOSkyp->updateFog(distance);
    }
}

void LLSky::updateCull()
{
    // *TODO: do culling for wl sky properly -Brad
}

void LLSky::updateSky()
{
    if (!gPipeline.hasRenderType(LLPipeline::RENDER_TYPE_SKY))
    {
        return;
    }
    if (mVOSkyp)
    {
        mVOSkyp->updateSky();
    }
}


void LLSky::setFogRatio(const F32 fog_ratio)
{
    if (mVOSkyp)
    {
        mVOSkyp->setFogRatio(fog_ratio);
    }
}


F32 LLSky::getFogRatio() const
{
    if (mVOSkyp)
    {
        return mVOSkyp->getFogRatio();
    }
    else
    {
        return 0.f;
    }
}


// Returns angle (DEGREES) between the horizontal plane and "v",
// where the angle is negative when v.mV[VZ] < 0.0f
F32 elevation_from_vector(const LLVector3 &v)
{
    F32 elevation = 0.0f;
    F32 xy_component = (F32) sqrt(v.mV[VX] * v.mV[VX] + v.mV[VY] * v.mV[VY]);
    if (xy_component != 0.0f)
    {
        elevation = RAD_TO_DEG * (F32) atan(v.mV[VZ]/xy_component);
    }
    else
    {
        if (v.mV[VZ] > 0.f)
        {
            elevation = 90.f;
        }
        else
        {
            elevation = -90.f;
        }
    }
    return elevation;
}
