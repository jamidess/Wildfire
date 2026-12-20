// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_avatar.h"
#include "firedodo_native_lighting_parameters.h"

#include <algorithm>
#include <utility>

namespace firedodo_native
{
enum class AlphaBlendCullMode { None, Back, Front };

// Actual forward-alpha hardware light uniforms, owned by each captured draw.
// Slot zero is retained for layout parity; the stock shader evaluates 1..7.
struct AlphaBlendLights
{
    std::array<std::array<float,4>,8> position{},direction{},attenuation{},diffuse{};
    bool valid() const
    {
        for(const auto* fields:{&position,&direction,&attenuation,&diffuse})
            for(const auto& light:*fields)
                for(float value:light) if(!std::isfinite(value)) return false;
        return true;
    }
};

// Values for blend factors, equations and depth comparison are the actual
// linked OpenGL draw state. They are translated explicitly by the recorder;
// no OpenGL object, framebuffer color or deferred color image is retained.
// System-avatar alpha uses the linked axis-banked45 rows, not object110 skin.
// Rows already transform to eye space. No cloth controls are active in alphaV.
struct AlphaBlendAvatarSkin
{
    bool enabled=false;
    std::array<std::array<float,4>,45> palette{};
    bool valid() const
    {
        if(enabled) for(const auto& row:palette)
            for(float value:row) if(!std::isfinite(value)) return false;
        return true;
    }
};

struct AlphaBlendDrawState
{
    float minimumAlpha=.004f;
    // Actual linked alphaV near_clip offset for directional-shadow jitter.
    float nearClip=0.f;
    bool fullbright=false;
    AlphaBlendAvatarSkin avatarSkin;
    std::uint8_t colorWriteMask=15;
    bool particle=false,useLitParticles=false,hasLocalLights=false;
    AlphaBlendLights localLights;
    std::array<float,4> waterPlane{};
    float waterSign=1.f;
    bool depthWrite=false;
    bool depthTest=true;
    std::uint32_t depthFunction=0x0203; // LEQUAL
    AlphaBlendCullMode cullMode=AlphaBlendCullMode::Back;
    bool blendEnabled=true;
    std::uint32_t blendSource=0x0302,blendDestination=0x0303;
    std::uint32_t alphaBlendSource=0,alphaBlendDestination=0x0303;
    std::uint32_t blendEquationRgb=0x8006,blendEquationAlpha=0x8006;
    std::array<std::uint32_t,4> textureSwizzle{{6403,6404,6405,6406}};

    static bool validFactor(std::uint32_t value)
    { return value<=1 || (value>=0x0300 && value<=0x0308); }
    static bool validEquation(std::uint32_t value)
    { return value==0x8006 || value==0x8007 || value==0x8008 ||
        value==0x800A || value==0x800B; }
    bool valid() const
    {
        if(!std::isfinite(minimumAlpha) || minimumAlpha<0 || minimumAlpha>1 ||
           !std::isfinite(nearClip) || nearClip<0 ||
           !std::isfinite(waterSign) || waterSign==0 ||
           static_cast<unsigned>(cullMode)>static_cast<unsigned>(AlphaBlendCullMode::Front) ||
           depthFunction<0x0200 || depthFunction>0x0207 ||
           !validFactor(blendSource) || !validFactor(blendDestination) ||
           !validFactor(alphaBlendSource) || !validFactor(alphaBlendDestination) ||
           !validEquation(blendEquationRgb) || !validEquation(blendEquationAlpha) ||
           colorWriteMask>15 || !avatarSkin.valid() ||
           (avatarSkin.enabled && (fullbright || particle || useLitParticles)) ||
           (hasLocalLights && !localLights.valid())) return false;
        for(float value:waterPlane) if(!std::isfinite(value)) return false;
        for(auto value:textureSwizzle)
            if(value!=0 && value!=1 && (value<6403 || value>6406)) return false;
        return true;
    }
};

// The additional linked atmospheric uniforms needed by forward alpha's
// calcAtmosphericVars/applySkyAndWaterFog. Passing no packet explicitly uses
// bounded atmospheric sunlight/ambient lighting without distance/water fog.
struct AlphaBlendAtmosphereParameters
{
    std::array<float,3> blueHorizon{};
    float hazeHorizon=0.f,distanceMultiplier=0.f;
    std::array<float,3> glow{{1.f,0.f,-1.f}};
    float sunMoonGlowFactor=1.f,skyHdrScale=1.f;
    std::array<float,4> waterFogColor{};
    float waterFogDensity=0.f,waterFogKS=1.f;
    bool valid() const
    {
        for(float value:blueHorizon)
            if(!std::isfinite(value) || value<0 || value>64.f) return false;
        for(float value:glow) if(!std::isfinite(value) || std::abs(value)>100000.f) return false;
        for(float value:waterFogColor)
            if(!std::isfinite(value) || value<0 || value>64.f) return false;
        return std::isfinite(hazeHorizon) && hazeHorizon>=0 && hazeHorizon<=64.f &&
            std::isfinite(distanceMultiplier) && distanceMultiplier>=0 && distanceMultiplier<=100000.f &&
            std::isfinite(sunMoonGlowFactor) && sunMoonGlowFactor>=0 && sunMoonGlowFactor<=100000.f &&
            std::isfinite(skyHdrScale) && skyHdrScale>=0 && skyHdrScale<=64.f &&
            std::isfinite(waterFogDensity) && waterFogDensity>=0 && waterFogDensity<=100000.f &&
            std::isfinite(waterFogKS) && waterFogKS>=0 && waterFogKS<=100000.f;
    }
};

struct AlphaBlendDrawSource
{
    GrassDrawSource geometry;
    AlphaBlendDrawState state;
};

// A single static/rigged simple/fullbright sorted alpha generation. GrassSnapshot
// supplies its strict, deep-owned texture/vertex/index representation, while
// this wrapper retains all transparency and water/depth semantics separately.
// Draws are never regrouped by texture or distance.
class AlphaBlendSnapshot
{
    GrassSnapshot mGeometry;
    std::vector<AlphaBlendDrawState> mStates;
    std::uint64_t mTextureBytes=0;
public:
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    static constexpr std::size_t maxDraws=GrassSnapshot::maxDraws;
    static constexpr std::size_t maxTextures=GrassSnapshot::maxTextures;
    static constexpr std::size_t maxVertices=GrassSnapshot::maxVertices;
    static constexpr std::size_t maxIndices=GrassSnapshot::maxIndices;

    GrassCheck capture(const GrassIdentity& identity,const AlphaBlendDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear();
        if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        std::vector<GrassDrawSource> geometry;
        std::vector<AlphaBlendDrawState> states;
        std::vector<const SkyTextureSnapshot*> textures;
        std::uint64_t bytes=0;
        geometry.reserve(count); states.reserve(count);
        for(std::size_t index=0;index<count;++index)
        {
            const auto& source=sources[index];
            if(!source.state.valid())
            {
                if(diagnostic) *diagnostic={index,0,0,"alpha-blend-state",source.state.minimumAlpha};
                return GrassCheck::InvalidData;
            }
            if(source.state.avatarSkin.enabled)
            {
                if(source.geometry.skinned)
                {
                    if(diagnostic) *diagnostic={index,0,0,"avatar-alpha-object-skin",0};
                    return GrassCheck::InvalidData;
                }
                if(!source.geometry.vertices || !source.geometry.vertexCount) return GrassCheck::Missing;
                if(source.geometry.vertexCount>maxVertices || source.geometry.indexCount>maxIndices)
                    return GrassCheck::Limit;
                for(std::size_t vertex=0;vertex<source.geometry.vertexCount;++vertex)
                {
                    const auto& input=source.geometry.vertices[vertex];
                    auto normal=input.normal;
                    if(!validAvatarWeight(input.weights[0]) || !normalizeAvatarVector(normal))
                    {
                        if(diagnostic) *diagnostic={index,vertex,0,"avatar-alpha-source-vertex",input.weights[0]};
                        return GrassCheck::InvalidData;
                    }
                }
            }
            if(source.geometry.texture)
            {
                const auto* texture=source.geometry.texture;
                const auto existing=std::find_if(textures.begin(),textures.end(),[&](const auto* prior)
                    { return prior->resource==texture->resource && prior->revision==texture->revision; });
                if(existing==textures.end())
                {
                    if(textures.size()>=maxTextures) return GrassCheck::Limit;
                    for(const auto& mip:texture->mips)
                    {
                        if(mip.bytes.size()>maxTextureBytes-bytes)
                        {
                            if(diagnostic) *diagnostic={index,0,0,"alpha-texture-budget",
                                static_cast<float>(mip.bytes.size())};
                            return GrassCheck::Limit;
                        }
                        bytes+=mip.bytes.size();
                    }
                    textures.push_back(texture);
                }
            }
            geometry.push_back(source.geometry); states.push_back(source.state);
        }
        GrassSnapshot candidate;
        const auto result=candidate.capture(identity,geometry.data(),geometry.size(),diagnostic);
        if(result!=GrassCheck::Ready) return result;
        mGeometry=std::move(candidate); mStates=std::move(states); mTextureBytes=bytes;
        return GrassCheck::Ready;
    }
    void clear() { mGeometry.clear(); mStates.clear(); mTextureBytes=0; }
    bool ready() const { return mGeometry.ready() && mStates.size()==mGeometry.draws().size(); }
    const GrassIdentity& identity() const { return mGeometry.identity(); }
    const GrassSnapshot& geometry() const { return mGeometry; }
    const std::vector<AlphaBlendDrawState>& states() const { return mStates; }
    std::uint64_t textureBytes() const { return mTextureBytes; }
};
}
