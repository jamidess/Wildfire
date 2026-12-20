// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_state.h"
#include "firedodo_native_sky_texture.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace firedodo_native
{
enum class SkyBodyKind : std::uint8_t { Sun, Moon };

struct SkyBodySource
{
    SkyBodyKind kind=SkyBodyKind::Sun;
    std::array<SkyVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{};
    bool valid() const
    {
        if(indices!=std::array<std::uint32_t,6>{0,2,1,1,2,3}) return false;
        for(const auto& vertex:vertices)
        {
            for(float value:vertex.position) if(!std::isfinite(value)) return false;
            for(float value:vertex.uv) if(!std::isfinite(value)) return false;
            for(float value:vertex.color) if(!std::isfinite(value)) return false;
        }
        return true;
    }
};

struct SkyBodyGeometry
{
    SkyGeometryIdentity identity{};
    SkyBodyKind kind=SkyBodyKind::Sun;
    std::array<SkyVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{};
    bool ready=false;

    bool valid() const
    {
        if(!ready || !identity.frame || !identity.epoch || !identity.resource || !identity.revision ||
            indices!=std::array<std::uint32_t,6>{0,2,1,1,2,3}) return false;
        for(const auto& vertex:vertices)
        {
            for(float value:vertex.position) if(!std::isfinite(value)) return false;
            for(float value:vertex.uv) if(!std::isfinite(value)) return false;
            for(float value:vertex.color) if(!std::isfinite(value)) return false;
        }
        return true;
    }
    bool readyFor(const SkyGeometryIdentity& requested,SkyBodyKind requestedKind) const
    {
        return valid() && kind==requestedKind && identity.frame==requested.frame &&
            identity.epoch==requested.epoch && identity.resource==requested.resource &&
            identity.revision==requested.revision;
    }
};

inline bool captureSkyBodyGeometry(const SkyBodySource& source,const SkyGeometryIdentity& identity,
    SkyBodyGeometry& output)
{
    output={};
    if(!source.valid() || !identity.frame || !identity.epoch || !identity.resource || !identity.revision)
        return false;
    output.identity=identity; output.kind=source.kind; output.vertices=source.vertices;
    output.indices=source.indices; output.ready=true; return true;
}

// Exact effective inputs consumed by deferred/sunDisc*.glsl or moon*.glsl.
// The producer normalizes the viewer's fallback texture selection: current is
// always the actually bound diffuseMap, while next exists only for a distinct
// sun altDiffuseMap. The production moon shader has no second sampler.
struct SkyBodyState
{
    SkyGeometryIdentity identity{};
    SkyBodyKind kind=SkyBodyKind::Sun;
    SkyClipTransform clip{},texture{};
    Extent viewport{};
    std::array<float,3> moonDirection{};
    float blendFactor=0,moonBrightness=1;
    std::uint64_t currentResource=0,currentRevision=0,nextResource=0,nextRevision=0;
    bool mainView=false,hdri=false,reflection=false,shaderReady=false,draw=false;
    bool currentReady=false,nextReady=false;

    bool validFor(const SkyBodyGeometry& geometry) const
    {
        bool finite=std::isfinite(blendFactor) && std::isfinite(moonBrightness);
        for(float value:moonDirection) finite=finite && std::isfinite(value);
        if(!geometry.readyFor(identity,kind) || !viewport.valid() || !clip.finite() ||
            !texture.finite() || !finite || !mainView || hdri || reflection || !shaderReady ||
            !draw || !currentReady || !currentResource || !currentRevision) return false;
        if(kind==SkyBodyKind::Sun)
            return blendFactor>=0 && blendFactor<=1 &&
                (nextReady ? nextResource && nextRevision : !nextResource && !nextRevision) &&
                (nextReady || blendFactor==0);
        return !nextReady && !nextResource && !nextRevision && blendFactor==0 && moonBrightness>=0;
    }
};

struct SkyBodyDrawInput
{
    SkyBodyState state{};
    const SkyBodyGeometry* geometry=nullptr;
    const SkyTextureSnapshot* current=nullptr;
    const SkyTextureSnapshot* next=nullptr;

    bool valid() const
    {
        if(!geometry || !current || !state.validFor(*geometry) ||
            current->validate()!=SkyTextureCheck::Ready ||
            current->resource!=state.currentResource || current->revision!=state.currentRevision) return false;
        const auto currentRole=state.kind==SkyBodyKind::Sun ? SkyTextureRole::SunCurrent : SkyTextureRole::Moon;
        if(current->role!=currentRole) return false;
        if(state.kind==SkyBodyKind::Moon) return !next;
        if(!state.nextReady) return !next;
        return next && next->role==SkyTextureRole::SunNext &&
            next->validate()==SkyTextureCheck::Ready && next->resource==state.nextResource &&
            next->revision==state.nextRevision;
    }
};

inline std::array<float,4> skyBodyClip(const SkyBodyState& state,const SkyVertex& vertex)
{
    auto position=std::array<float,4>{vertex.position[0],vertex.position[1],vertex.position[2],1};
    if(state.kind==SkyBodyKind::Sun) position[2]-=50.f;
    std::array<float,4> clip{};
    for(unsigned row=0;row<4;++row)
        for(unsigned column=0;column<4;++column)
            clip[row]+=state.clip.values[row*4+column]*position[column];
    clip[2]=clip[3]*(state.kind==SkyBodyKind::Sun ? .999999f : .999991f);
    return clip;
}

inline std::array<float,2> skyBodyUv(const SkyBodyState& state,const SkyVertex& vertex)
{
    const std::array<float,4> value={vertex.uv[0],vertex.uv[1],0,1};
    std::array<float,4> transformed{};
    for(unsigned row=0;row<4;++row)
        for(unsigned column=0;column<4;++column)
            transformed[row]+=state.texture.values[row*4+column]*value[column];
    return {transformed[0],transformed[1]};
}

inline std::array<float,4> skySunFragment(const SkyBodyState& state,
    const std::array<float,4>& current,const std::array<float,4>& next)
{
    std::array<float,4> output{};
    for(unsigned n=0;n<4;++n) output[n]=current[n]+(next[n]-current[n])*state.blendFactor;
    return output;
}

struct SkyMoonFragment
{
    std::array<float,4> color{};
    bool discarded=false;
};

inline SkyMoonFragment skyMoonFragment(const SkyBodyState& state,const std::array<float,4>& sample)
{
    if(sample[3]<=2.f/255.f) return {{},true};
    const float z=state.moonDirection[2];
    const float fade=z>0 ? std::clamp(z*z*4.f,0.f,1.f) : 1.f;
    return {{{sample[0]*state.moonBrightness,sample[1]*state.moonBrightness,
        sample[2]*state.moonBrightness,sample[3]*fade}},false};
}
}
