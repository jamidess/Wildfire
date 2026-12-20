// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "llviewercamera.h"
#include "llgl.h"
#include "llrender.h"
#include "m4math.h"
#include "noise.h"
#include "v4math.h"
#include <array>
#include <algorithm>

extern F32 CLOTHING_GRAVITY_EFFECT;

struct FiredodoAvatarClothInputs
{
    std::array<F32,4> wind{},sine{},gravity{};
};

// Share the exact CPU inputs used by the body upload and source-bound proof.
// Disabled explicit sources use zero inputs instead of earlier avatar uniforms.
inline FiredodoAvatarClothInputs firedodoBuildAvatarClothInputs(const LLVector4& avatarWind,
    F32 ripplePhase,bool enabled,F32 gravityEffect)
{
    FiredodoAvatarClothInputs result;
    if(!enabled) return result;
    LLMatrix4 rotation;
    LLViewerCamera::getInstance()->getMatrixToLocal(rotation);
    rotation*=LLMatrix4(OGL_TO_CFR_ROTATION);
    LLVector4 wind;
    wind.setVec(avatarWind); wind.mV[VW]=0;
    wind=wind*rotation; wind.mV[VW]=avatarWind.mV[VW];
    const F32 phase=-ripplePhase;
    const F32 frequency=7.f+(noise1(ripplePhase)*2.f);
    const LLVector4 sine(frequency,frequency,frequency,phase);
    LLVector4 gravity(0.f,0.f,-gravityEffect,0.f);
    gravity=gravity*rotation;
    std::copy_n(wind.mV,4,result.wind.begin());
    std::copy_n(sine.mV,4,result.sine.begin());
    std::copy_n(gravity.mV,4,result.gravity.begin());
    return result;
}
