// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace firedodo_native
{
// LL_MAX_JOINTS_PER_MESH_OBJECT, shared with objectSkinV.glsl's compile define.
struct SkinPalette
{
    static constexpr std::size_t maxJoints=110;
    // Three row-major float4 rows per affine joint; translation is row.w.
    std::vector<std::array<float,12>> joints;
    bool valid() const
    {
        if(joints.size()>maxJoints) return false;
        for(const auto& joint:joints)
            for(float value:joint) if(!std::isfinite(value)) return false;
        return true;
    }
};

// The viewer uploads GLSL mat3x4 columns with translation in their w lanes.
// Transpose only the rotation/scale block, retaining that translation.
inline std::array<float,12> skinJointFromOpenGL(const std::array<float,12>& gl)
{
    return {{gl[0],gl[4],gl[8],gl[3], gl[1],gl[5],gl[9],gl[7],
             gl[2],gl[6],gl[10],gl[11]}};
}

inline bool validSkinWeights(const std::array<float,4>& packed,std::size_t jointCount)
{
    if(!jointCount || jointCount>SkinPalette::maxJoints) return false;
    float sum=0;
    for(float value:packed)
    {
        if(!std::isfinite(value)) return false;
        const float index=std::floor(value),weight=value-index;
        // Match objectSkinV: fract is taken before the joint index is clamped
        // to the shader's global bound. Empty lanes need no palette entry.
        const float clamped=index<0?0:(index>=SkinPalette::maxJoints?
            static_cast<float>(SkinPalette::maxJoints-1):index);
        if(weight>0 && clamped>=static_cast<float>(jointCount)) return false;
        sum+=weight;
    }
    return sum>0 && std::isfinite(sum);
}
}
