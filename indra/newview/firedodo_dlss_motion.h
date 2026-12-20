// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
namespace firedodo_dlss
{
// Adding c to GL perspective[2][xy] moves the image by -c in NDC,
// hence -c/2 in texture UV. NGX receives that offset in input pixels.
inline std::array<float,2> projectionJitterToUV(float x,float y)
{
    return {-0.5f*x,-0.5f*y};
}
inline std::array<float,2> projectionJitterToPixels(float x,float y,unsigned w,unsigned h)
{
    const auto uv=projectionJitterToUV(x,y);
    return {uv[0]*w,uv[1]*h};
}
// velocityF.glsl stores current-minus-previous in normalized texture coordinates.
// Direct NGX SR expects previous-minus-current in input pixels (not Streamline's
// normalized-vector contract). The color/depth/motion copies share row ordering.
inline std::array<float,2> ngxScaleFromCurrentMinusPreviousUV(unsigned width,unsigned height)
{
    return {-static_cast<float>(width),-static_cast<float>(height)};
}
}
