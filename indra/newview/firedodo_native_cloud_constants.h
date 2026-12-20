// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_uniforms.h"
#include <cstring>

namespace firedodo_native
{
// One float4 per field gives an explicit CPU/HLSL packing contract.
inline constexpr const char* cloudConstantNames[]={
    "camPosLocal","lightnorm","sunlight_color","ambient_color",
    "blue_horizon","blue_density","glow","cloud_color",
    "haze_horizon","haze_density","density_multiplier","max_y",
    "sun_moon_glow_factor","cloud_shadow","cloud_scale",
    "cloud_pos_density1","cloud_pos_density2","cloud_variance","blend_factor"
};
struct alignas(16) CloudConstants
{
    std::array<std::array<float,4>,19> fields={};
};
static_assert(sizeof(CloudConstants)==19*16,"cloud constant packing");
static_assert(sizeof(cloudConstantNames)/sizeof(cloudConstantNames[0])==sizeof(CloudConstants)/16,"cloud field names match packet slots");
// Transactional: failure clears the destination, never reuses a stale frame.
inline bool packCloudConstants(const SkyUniformSnapshot& snapshot,CloudConstants& output)
{
    output={};
    if(!snapshot.validEncoding()) return false;
    CloudConstants packed;
    for(unsigned n=0;n<packed.fields.size();++n) {
        bool found=false;
        for(unsigned s=0;s<snapshot.fields.size();++s) {
            if(std::strcmp(cloudConstantNames[n],skyUniformDefinitions[s].name)!=0) continue;
            const auto& value=snapshot.fields[s];
            const unsigned count=skyUniformComponents(skyUniformDefinitions[s].type);
            if(value.status!=SkyUniformStatus::Captured || (count!=1 && count!=3)) return false;
            for(unsigned c=0;c<count;++c) packed.fields[n][c]=value.values[c];
            found=true; break;
        }
        if(!found) return false;
    }
    output=packed; return true;
}
}
