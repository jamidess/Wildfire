// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water_probe.h"
#include "firedodo_native_sky_texture.h"

namespace firedodo_native
{
// Original CPU-uploaded environmentMap, rather than a rendered reflection
// probe. Faces retain GL order (+X,-X,+Y,-Y,+Z,-Z) and row orientation. The
// float carrier is lossless byte/255: decoding sRGB must follow cube filtering.
inline bool validClass2CpuSky(const WaterProbeSnapshot& cube,Id frame)
{
    if(!frame || !cube.ready() || cube.frame()!=frame || cube.arrayCubes()!=1 ||
       cube.mips().size()!=1 || cube.mips()[0].width!=64 || cube.mips()[0].height!=64 ||
       cube.mips()[0].rgba.size()!=6u*64u*64u*4u) return false;
    for(float value:cube.mips()[0].rgba)
        if(!std::isfinite(value) || value<0 || value>1 ||
           value!=std::round(value*255.f)/255.f) return false;
    return true;
}

// Shared class2 reflectionProbeF equations. These deliberately do not clamp
// ambiance: the stock sky setting admits 0..10 and mix can extrapolate.
inline const char* class2CpuSkyShaderFunctions()
{
    return R"(
float3 nativeClass2Ambient(float3 ambientLight,float ambiance) {
    return lerp(ambientLight,(ambiance*.25).xxx,ambiance);
}
float3 nativeClass2Direction(float3 direction,float3 row0,float3 row1,float3 row2) {
    return float3(dot(row0,direction),dot(row1,direction),dot(row2,direction));
}
)";
}
}
