// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_legacy_material.h"
#include "firedodo_native_alpha_blend.h"
#include "firedodo_native_pbr_lighting.h"

namespace firedodo_native
{
// Forward material BLEND has no alpha-mask enum or discard threshold. Reuse
// the legacy vertex streams and texture interpretation, not its G-buffer.
struct LegacyAlphaMaterial
{
    std::array<std::array<std::uint32_t,4>,3> textureSwizzles{{
        {{6403,6404,6405,6406}},{{6403,6404,6405,6406}},{{6403,6404,6405,6406}}}};
    std::array<float,4> specularColor{};
    float envIntensity=0,emissiveBrightness=0;
    bool hasNormalMap=false,hasSpecularMap=false;
};

// The active forward shader's hardware light packet, not deferred projector
// lights. Index zero is directional; materialF evaluates indices one to seven.
struct LegacyAlphaLights
{
    std::array<std::array<float,4>,8> position{},direction{},attenuation{},diffuse{};
    bool valid() const
    {
        for(const auto* group:{&position,&direction,&attenuation,&diffuse})
            for(const auto& light:*group) for(float value:light)
                if(!std::isfinite(value)) return false;
        return true;
    }
};

struct LegacyAlphaDrawSource
{
    Id resource=0,revision=0;
    const LegacyMaterialVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::array<float,16> textureMatrix{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    LegacyAlphaMaterial material;
    std::array<const SkyTextureSnapshot*,3> textures{};
    bool skinned=false;
    bool hasLights=false;
    LegacyAlphaLights lights;
    AlphaBlendDrawState state;
};

struct LegacyAlphaDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::array<std::uint32_t,3> textureIndices{},samplerIndices{};
    std::array<float,16> textureMatrix{};
    LegacyAlphaMaterial material;
    bool skinned=false;
    bool hasLights=false;
    LegacyAlphaLights lights;
    AlphaBlendDrawState state;
};

class LegacyAlphaSnapshot
{
    GrassIdentity mIdentity;
    std::vector<LegacyMaterialVertex> mVertices;
    std::vector<std::uint32_t> mIndices,mSamplerTextures;
    std::vector<LegacyAlphaDraw> mDraws;
    std::vector<SkyTextureSnapshot> mTextures;
    std::uint64_t mTextureBytes=0;
public:
    static constexpr std::size_t maxDraws=2048,maxVertices=1048576,maxIndices=3145728,
        maxTextures=2048,maxSamplers=512;
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    void clear() { mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear();
        mTextures.clear(); mSamplerTextures.clear(); mTextureBytes=0; }
    bool ready() const { return mIdentity.valid() && !mDraws.empty() && !mTextures.empty(); }
    const GrassIdentity& identity() const { return mIdentity; }
    const std::vector<LegacyMaterialVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<LegacyAlphaDraw>& draws() const { return mDraws; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
    const std::vector<std::uint32_t>& samplerTextureIndices() const { return mSamplerTextures; }
    std::uint64_t textureBytes() const { return mTextureBytes; }

    GrassCheck capture(const GrassIdentity& identity,const LegacyAlphaDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        try
        {
            LegacyAlphaSnapshot candidate;
            std::vector<std::uint32_t> samplerIndices;
            for(std::size_t at=0;at<count;++at)
            {
                const auto& source=sources[at];
                const auto bad=[&](const char* attribute,std::size_t element,std::size_t component,float value) {
                    if(diagnostic) *diagnostic={at,element,component,attribute,value}; return GrassCheck::InvalidData; };
                const auto finite=[&](const auto& values,const char* attribute,std::size_t element) {
                    for(std::size_t c=0;c<values.size();++c) if(!std::isfinite(values[c])) {
                        bad(attribute,element,c,values[c]); return false; } return true; };
                if(!source.resource || !source.revision || !source.vertices || !source.vertexCount ||
                    !source.indices || !source.indexCount || !source.textures[0]) return GrassCheck::Missing;
                if(source.vertexCount>maxVertices || source.indexCount>maxIndices-candidate.mIndices.size())
                    return GrassCheck::Limit;
                if(!source.state.valid()) return bad("legacy-alpha-state",0,0,source.state.waterSign);
                if(source.hasLights && !source.lights.valid()) return bad("legacy-alpha-lights",0,0,0);
                if(!finite(source.textureMatrix,"texture-matrix",0) ||
                    !finite(source.material.specularColor,"specular-color",0) ||
                    !std::isfinite(source.material.envIntensity) || !std::isfinite(source.material.emissiveBrightness))
                    return GrassCheck::InvalidData;
                std::vector<LegacyMaterialVertex> vertices(source.vertices,source.vertices+source.vertexCount);
                std::vector<std::uint32_t> indices(source.indices,source.indices+source.indexCount);
                const auto compact=compactLegacyMaterialIndexedVertices(vertices,indices,diagnostic);
                if(compact!=GrassCheck::Ready) { if(diagnostic) diagnostic->sourceDraw=at; return compact; }
                if(vertices.size()>maxVertices-candidate.mVertices.size()) return GrassCheck::Limit;
                for(std::size_t vertex=0;vertex<vertices.size();++vertex)
                {
                    const auto& input=vertices[vertex];
                    if(!finite(input.position,"position",vertex) || !finite(input.normal,"normal",vertex))
                        return GrassCheck::InvalidData;
                    if(input.normal[0]==0 && input.normal[1]==0 && input.normal[2]==0)
                        return bad("zero-normal",vertex,0,0);
                    for(unsigned role=0;role<3;++role) if(role==0 ||
                        (role==1?source.material.hasNormalMap:source.material.hasSpecularMap))
                        if(!finite(input.uv[role],"legacy-alpha-uv",vertex)) return GrassCheck::InvalidData;
                    if(source.material.hasNormalMap && (!finite(input.tangent,"tangent",vertex) ||
                        (input.tangent[0]==0 && input.tangent[1]==0 && input.tangent[2]==0)))
                        return bad("legacy-alpha-tangent",vertex,0,input.tangent[0]);
                    if(source.skinned && !validSkinWeights(input.weights,SkinPalette::maxJoints))
                        return bad("legacy-alpha-weights",vertex,0,input.weights[0]);
                }
                LegacyAlphaDraw draw; draw.resource=source.resource; draw.revision=source.revision;
                draw.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                draw.vertexCount=static_cast<std::uint32_t>(vertices.size());
                draw.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                draw.indexCount=static_cast<std::uint32_t>(indices.size());
                draw.textureMatrix=source.textureMatrix; draw.material=source.material;
                draw.skinned=source.skinned; draw.state=source.state;
                draw.hasLights=source.hasLights; if(source.hasLights) draw.lights=source.lights;
                for(unsigned role=0;role<3;++role)
                {
                    const bool used=role==0 || (role==1?source.material.hasNormalMap:source.material.hasSpecularMap);
                    if(used) for(auto selector:source.material.textureSwizzles[role])
                        if(selector!=0 && selector!=1 && (selector<6403 || selector>6406))
                            return bad("legacy-alpha-swizzle",role,0,static_cast<float>(selector));
                    const auto* texture=used?source.textures[role]:source.textures[0];
                    if(!texture) return GrassCheck::Missing;
                    const auto valid=texture->validate();
                    if(valid!=SkyTextureCheck::Ready || texture->role!=SkyTextureRole::Environment)
                        return valid==SkyTextureCheck::Limit?GrassCheck::Limit:GrassCheck::Unsupported;
                    std::size_t index=0;
                    for(;index<candidate.mTextures.size();++index)
                        if(sameLegacyMaterialTexture(candidate.mTextures[index],*texture)) break;
                    if(index==candidate.mTextures.size())
                    {
                        if(index>=maxTextures) return GrassCheck::Limit;
                        std::uint64_t bytes=0; for(const auto& mip:texture->mips) bytes+=mip.bytes.size();
                        if(bytes>maxTextureBytes-candidate.mTextureBytes) return GrassCheck::Limit;
                        candidate.mTextureBytes+=bytes; candidate.mTextures.push_back(*texture);
                        std::size_t sampler=0;
                        for(;sampler<candidate.mSamplerTextures.size();++sampler)
                            if(sameLegacyMaterialSampler(candidate.mTextures[candidate.mSamplerTextures[sampler]],*texture)) break;
                        if(sampler==candidate.mSamplerTextures.size()) {
                            if(sampler>=maxSamplers) return GrassCheck::Limit;
                            candidate.mSamplerTextures.push_back(static_cast<std::uint32_t>(index)); }
                        samplerIndices.push_back(static_cast<std::uint32_t>(sampler));
                    }
                    draw.textureIndices[role]=static_cast<std::uint32_t>(index);
                    draw.samplerIndices[role]=samplerIndices[index];
                }
                candidate.mVertices.insert(candidate.mVertices.end(),vertices.begin(),vertices.end());
                for(auto index:indices) candidate.mIndices.push_back(draw.firstVertex+index);
                candidate.mDraws.push_back(draw);
            }
            candidate.mIdentity=identity; *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};
}
