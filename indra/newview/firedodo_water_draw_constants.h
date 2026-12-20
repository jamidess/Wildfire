// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water.h"

namespace firedodo_native
{
using WaterDrawConstants=std::array<float,60>;
using WaterReferenceDrawConstants=std::array<float,76>;
inline WaterDrawConstants waterDrawConstants(const WaterDrawMatrices& matrices,const WaterParameters& parameters,
    unsigned width,unsigned height,float inputMode)
{
    WaterDrawConstants constants{};
    std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),constants.begin());
    std::copy(matrices.modelView.begin(),matrices.modelView.end(),constants.begin()+16);
    std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),constants.begin()+32);
    constants[44]=parameters.waveDirection1[0]; constants[45]=parameters.waveDirection1[1];
    constants[46]=parameters.waveDirection2[0]; constants[47]=parameters.waveDirection2[1];
    constants[48]=parameters.phaseTime; constants[49]=parameters.blendFactor;
    constants[50]=static_cast<float>(width); constants[51]=static_cast<float>(height);
    constants[52]=inputMode;
    constants[53]=parameters.refScale; constants[54]=parameters.fresnelScale;
    constants[55]=parameters.fresnelOffset;
    constants[56]=parameters.normalScale[0]; constants[57]=parameters.normalScale[1];
    constants[58]=parameters.normalScale[2]; constants[59]=parameters.pbrFresnel?1.f:0.f;
    return constants;
}
inline bool packWaterReferenceDrawConstants(const WaterDrawMatrices& matrices,const WaterParameters& parameters,
    unsigned width,unsigned height,float inputMode,WaterReferenceDrawConstants& result)
{
    result={};
    if(!matrices.valid() || !matrices.validReferenceClip() || !parameters.valid() ||
       !width || !height || width>4096 || height>4096 || !std::isfinite(inputMode) || inputMode<2 || inputMode>10)
        return false;
    const auto baseline=waterDrawConstants(matrices,parameters,width,height,inputMode);
    std::copy(baseline.begin(),baseline.end(),result.begin());
    std::copy(matrices.glModelViewProjection.begin(),matrices.glModelViewProjection.end(),result.begin()+60);
    return true;
}
}
