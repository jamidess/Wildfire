// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_uniforms.h"
#include <cstring>

namespace firedodo_native
{
// Fields consumed by the non-HDRI skyV/skyF path. Uniforms that are declared
// but unused by that permutation (distance_multiplier and cube_snapshot), and
// HDRI-only fields, are deliberately not required. One float4 per field keeps
// the CPU/HLSL layout explicit; captured integer uniforms are transported as
// their exact numeric float value and interpreted by the shader as scalars.
inline constexpr const char* skyHazeConstantNames[]={
    "camPosLocal","lightnorm","sunlight_color","moonlight_color","sun_up_factor",
    "ambient_color","blue_horizon","blue_density","haze_horizon","haze_density",
    "cloud_shadow","density_multiplier","max_y","glow","sun_moon_glow_factor",
    "moisture_level","droplet_radius","ice_level"
};

struct alignas(16) SkyHazeConstants
{
    std::array<std::array<float,4>,18> fields={};
};

static_assert(sizeof(SkyHazeConstants)==18*16,"sky haze constant packing");
static_assert(sizeof(skyHazeConstantNames)/sizeof(skyHazeConstantNames[0])==sizeof(SkyHazeConstants)/16,
    "sky haze field names match packet slots");

// Transactional: failure clears the destination so an earlier frame can never
// be reused after a rejected capture.
inline bool packSkyHazeConstants(const SkyUniformSnapshot& snapshot,SkyHazeConstants& output)
{
    output={};
    if(!snapshot.validEncoding()) return false;
    SkyHazeConstants packed;
    for(unsigned n=0;n<packed.fields.size();++n) {
        bool found=false;
        for(unsigned s=0;s<snapshot.fields.size();++s) {
            if(std::strcmp(skyHazeConstantNames[n],skyUniformDefinitions[s].name)!=0) continue;
            const auto& definition=skyUniformDefinitions[s];
            const auto& value=snapshot.fields[s];
            const unsigned count=skyUniformComponents(definition.type);
            if(value.status!=SkyUniformStatus::Captured ||
                (definition.type!=SkyUniformType::Scalar && definition.type!=SkyUniformType::Vector3 &&
                 definition.type!=SkyUniformType::Integer) || (count!=1 && count!=3)) return false;
            for(unsigned c=0;c<count;++c) packed.fields[n][c]=value.values[c];
            found=true; break;
        }
        if(!found) return false;
    }
    output=packed; return true;
}
}
