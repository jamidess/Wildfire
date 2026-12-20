// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>

// Private counterfactual shader helper only. No normal renderer activation.
// Original-color admission and restoration gates are mandatory for any use.
namespace firedodo_native {
inline std::string waterNormalQuadGradientShader() {
    return R"HLSL(
struct WaterQuadGradient { float4 value; float valid; };
WaterQuadGradient waterQuadGradient(float2 q,float reciprocalW,float2 pixel,float extentY) {
    // All derivatives are unconditional, before any validity/parity branch.
    float2 dx=ddx_fine(q),dy=ddy_fine(q);
    float dw=ddy_fine(reciprocalW);
    float nativeTop=floor(pixel.y*.5)*2+.5;
    float logicalY=extentY-pixel.y;
    float logicalBottom=floor(logicalY*.5)*2+.5;
    float desiredTop=extentY-logicalBottom-1;
    precise float a=reciprocalW+dw*(nativeTop-pixel.y);
    precise float b=a+dw;
    precise float c=reciprocalW+dw*(desiredTop-pixel.y);
    precise float d=c+dw;
    bool valid=isfinite(extentY) && extentY>=1 && extentY<=16384 && extentY==floor(extentY)
        && all(isfinite(pixel)) && isfinite(reciprocalW) && reciprocalW>0 && isfinite(dw)
        && all(isfinite(float4(a,b,c,d))) && min(min(a,b),min(c,d))>0
        && all(isfinite(float4(dx,dy)));
    WaterQuadGradient r; r.value=float4(dx,-dy); r.valid=valid?1:0;
#ifndef WATER_QUAD_REPHASE_NATIVE_FINE
    if(valid && desiredTop!=nativeTop) {
        // For q=N/D with linear N,D, one-pixel delta has a constant numerator.
        // Divide first to avoid product underflow; this is a candidate graph.
        precise float ratio0=a/c,ratio1=b/d;
        precise float ratio=ratio0*ratio1;
        precise float2 corrected=dy*ratio;
        if(isfinite(ratio) && all(isfinite(corrected))) r.value=float4(dx,-corrected);
        else r.valid=0;
    }
#endif
    return r;
}
)HLSL";
}
}
