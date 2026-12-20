// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_state.h"
#include "firedodo_native_sky_texture.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace firedodo_native
{
// Exact bounded state consumed by deferred/starsV.glsl and starsF.glsl.
// Texture pixels and ownership are a later contract; bloomReady only records
// that the producer selected a usable diffuse source at this draw boundary.
struct SkyStarState
{
    SkyGeometryIdentity identity{};
    SkyClipTransform clip{};
    SkyClipTransform texture{};
    Extent viewport{};
    float blendFactor=0;
    float sourceAlpha=0;
    float customAlpha=0;
    float time=0;
    std::uint64_t bloomResource=0;
    std::uint64_t bloomRevision=0;
    bool mainView=false;
    bool hdri=false;
    bool reflection=false;
    bool shaderReady=false;
    bool bloomReady=false;

    bool validFor(const SkyGeometry& geometry) const
    {
        const bool finite=std::isfinite(blendFactor) && std::isfinite(sourceAlpha) &&
            std::isfinite(customAlpha) && std::isfinite(time);
        const bool effective=reflection ? customAlpha==1.f : customAlpha==sourceAlpha;
        return geometry.kind()==SkyGeometryKind::Stars &&
            geometry.readyFor(identity.frame,identity.epoch,identity.resource,identity.revision) &&
            viewport.valid() && clip.finite() && texture.finite() && finite &&
            blendFactor>=0.f && blendFactor<=1.f && sourceAlpha>=.001f && sourceAlpha<=1.f &&
            customAlpha>=0.f && customAlpha<=1.f && time>=0.f && effective &&
            mainView && !hdri && shaderReady && bloomReady;
    }
};

// The production deferred star shader exposes one sampler2D and currently
// samples that same diffuseMap for both sides of blend_factor. Consequently
// this contract owns the one texture that was actually visible through unit 0;
// it does not invent a second sampled resource or claim that blending occurred.
struct SkyStarDrawInput
{
    SkyStarState state{};
    const SkyGeometry* geometry=nullptr;
    const SkyTextureSnapshot* bloom=nullptr;

    bool valid() const
    {
        return geometry && bloom && state.validFor(*geometry) &&
            bloom->role==SkyTextureRole::StarBloom &&
            bloom->validate()==SkyTextureCheck::Ready &&
            bloom->resource==state.bloomResource && bloom->revision==state.bloomRevision;
    }
};

inline std::array<float,4> skyStarMultiply(const SkyClipTransform& matrix,
    const std::array<float,4>& value)
{
    std::array<float,4> out{};
    for(unsigned row=0;row<4;++row)
        for(unsigned column=0;column<4;++column)
            out[row]+=matrix.values[row*4+column]*value[column];
    return out;
}

inline std::array<float,4> skyStarClip(const SkyStarState& state,const SkyVertex& vertex)
{
    auto clip=skyStarMultiply(state.clip,
        {vertex.position[0],vertex.position[1],vertex.position[2],1.f});
    clip[2]=clip[3];
    return clip;
}

inline std::array<float,2> skyStarUv(const SkyStarState& state,const SkyVertex& vertex)
{
    const auto transformed=skyStarMultiply(state.texture,{vertex.uv[0],vertex.uv[1],0.f,1.f});
    return {transformed[0],transformed[1]};
}

inline float skyStarTwinkle(const SkyStarState& state,const SkyVertex& vertex)
{
    const float t=state.time-1.25f*std::floor(state.time/1.25f);
    const float value=(vertex.position[0]+vertex.position[1])*t;
    return value-std::floor(value);
}

inline float skyStarSmoothstep(float edge0,float edge1,float value)
{
    const float t=std::clamp((value-edge0)/(edge1-edge0),0.f,1.f);
    return t*t*(3.f-2.f*t);
}

inline std::array<float,4> skyStarFragment(const SkyStarState& state,
    const SkyVertex& vertex,const std::array<float,4>& diffuseSample)
{
    return {diffuseSample[0]*vertex.color[0],diffuseSample[1]*vertex.color[1],
        diffuseSample[2]*vertex.color[2],
        diffuseSample[3]*skyStarSmoothstep(0.f,.9f,state.customAlpha)*32.f*
            skyStarTwinkle(state,vertex)};
}
}
