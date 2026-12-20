// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_simple.h"

namespace firedodo_native
{
// A material pool aggregates 24 passes, so its scene bounds are larger than
// a single Simple/PBR pass. Texture data and sampler descriptors have separate
// budgets: many distinct images share exactly the same sampler interpretation.
struct LegacyMaterialLimits
{
    static constexpr std::size_t maxDraws=4096,maxVertices=4194304,maxIndices=12582912,maxTextures=2048;
    static constexpr std::size_t maxSamplers=512;
    static constexpr std::uint64_t maxTextureBytes=2048ull*1024*1024;
};

inline bool legacyMaterialTextureBytesFit(std::uint64_t owned,std::uint64_t incoming)
{
    return owned<=LegacyMaterialLimits::maxTextureBytes &&
        incoming<=LegacyMaterialLimits::maxTextureBytes-owned;
}

enum class LegacyMaterialAlphaMode { Opaque=0, AlphaMask=2, Emissive=3 };

struct LegacyMaterialVertex
{
    std::array<float,3> position{},normal{};
    // LLFace separately bakes diffuse, normal and specular texture coordinates.
    std::array<std::array<float,2>,3> uv{};
    std::array<std::uint8_t,4> color{};
    std::array<float,4> tangent{},weights{};
};

struct LegacyMaterialMaterial
{
    std::array<std::array<std::uint32_t,4>,3> textureSwizzles{{
        {{6403,6404,6405,6406}},{{6403,6404,6405,6406}},{{6403,6404,6405,6406}}}};
    std::array<float,4> specularColor{};
    float envIntensity=0,minimumAlpha=0,emissiveBrightness=0;
    bool hasNormalMap=false,hasSpecularMap=false;
    LegacyMaterialAlphaMode alphaMode=LegacyMaterialAlphaMode::Opaque;
};

struct LegacyMaterialDrawSource
{
    Id resource=0,revision=0;
    const LegacyMaterialVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    std::array<float,16> model{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    std::array<float,16> textureMatrix{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    LegacyMaterialMaterial material;
    // Diffuse, tangent normal and specular use their actual effective GL
    // texture interpretation. Legacy RGB decoding remains in deferred lighting;
    // the geometry shader adds no independent color-space conversion.
    std::array<const SkyTextureSnapshot*,3> textures{};
    bool skinned=false;
};

struct LegacyMaterialDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::array<std::uint32_t,3> textureIndices{},samplerIndices{};
    std::array<float,16> model{},textureMatrix{};
    LegacyMaterialMaterial material;
    bool skinned=false;
};

// Relative order of the actual 12 static then 12 rigged material passes.
// A bounded source preserves this order, including same-depth winners.
inline unsigned probeLegacySourcePass(const LegacyMaterialDraw& draw)
{
    const auto& material=draw.material;
    const unsigned alpha=material.alphaMode==LegacyMaterialAlphaMode::Opaque?0u:
        (material.alphaMode==LegacyMaterialAlphaMode::AlphaMask?1u:2u);
    return (draw.skinned?12u:0u)+(material.hasNormalMap?6u:0u)+(material.hasSpecularMap?3u:0u)+alpha;
}
inline bool probeLegacySourceOrder(const std::vector<LegacyMaterialDraw>& draws)
{
    unsigned prior=0;
    for(const auto& draw:draws)
    {
        const auto mode=draw.material.alphaMode;
        if(mode!=LegacyMaterialAlphaMode::Opaque && mode!=LegacyMaterialAlphaMode::AlphaMask &&
            mode!=LegacyMaterialAlphaMode::Emissive)return false;
        const unsigned pass=probeLegacySourcePass(draw);
        if(pass<prior)return false;prior=pass;
    }
    return true;
}

inline bool sameLegacyMaterialTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{ return samePbrMeshTexture(a,b); }

// Match SkyTextureUpload's D3D12 sampler, including its explicit maximum LOD.
// Nonmipmapped filters expose LOD zero regardless of captured chain length.
inline bool sameLegacyMaterialSampler(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    return a.filter==b.filter && a.u==b.u && a.v==b.v &&
        (!skyTextureUsesMips(a.filter) || a.mips.size()==b.mips.size());
}

inline bool sameLegacyMaterialMaterial(const LegacyMaterialMaterial& a,const LegacyMaterialMaterial& b)
{
    return a.textureSwizzles==b.textureSwizzles && a.specularColor==b.specularColor &&
        a.envIntensity==b.envIntensity && a.minimumAlpha==b.minimumAlpha &&
        a.emissiveBrightness==b.emissiveBrightness && a.hasNormalMap==b.hasNormalMap &&
        a.hasSpecularMap==b.hasSpecularMap && a.alphaMode==b.alphaMode;
}

inline GrassCheck compactLegacyMaterialIndexedVertices(std::vector<LegacyMaterialVertex>& vertices,
    std::vector<std::uint32_t>& indices,GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>LegacyMaterialLimits::maxVertices || indices.size()>LegacyMaterialLimits::maxIndices)
        return GrassCheck::Limit;
    const auto invalid=[&](const char* attribute,std::size_t element,float value) {
        if(diagnostic) *diagnostic={0,element,0,attribute,value}; return GrassCheck::InvalidData; };
    if(indices.size()%3) return invalid("triangle-index-count",0,static_cast<float>(indices.size()));
    for(std::size_t i=0;i<indices.size();++i)
        if(indices[i]>=vertices.size()) return invalid("index",i,static_cast<float>(indices[i]));
    try
    {
        std::vector<std::uint32_t> mapping(vertices.size(),UINT32_MAX),compactedIndices;
        std::vector<LegacyMaterialVertex> compactedVertices;
        compactedVertices.reserve(std::min(vertices.size(),indices.size())); compactedIndices.reserve(indices.size());
        for(const auto index:indices)
        {
            if(mapping[index]==UINT32_MAX)
            {
                mapping[index]=static_cast<std::uint32_t>(compactedVertices.size());
                compactedVertices.push_back(vertices[index]);
            }
            compactedIndices.push_back(mapping[index]);
        }
        vertices=std::move(compactedVertices); indices=std::move(compactedIndices);
    }
    catch(...) { return GrassCheck::Limit; }
    return GrassCheck::Ready;
}

// Immutable, deep-owned LLDrawPoolMaterials deferred packet. Per-draw variants
// preserve stock pass order; none of these variants is the blended alpha pass.
class LegacyMaterialSnapshot
{
    GrassIdentity mIdentity;
    std::vector<LegacyMaterialVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<LegacyMaterialDraw> mDraws;
    std::vector<SkyTextureSnapshot> mTextures;
    std::vector<std::uint32_t> mSamplerTextureIndices;
public:
    static constexpr std::size_t maxDraws=LegacyMaterialLimits::maxDraws,maxVertices=LegacyMaterialLimits::maxVertices,
        maxIndices=LegacyMaterialLimits::maxIndices,maxTextures=LegacyMaterialLimits::maxTextures,
        maxSamplers=LegacyMaterialLimits::maxSamplers;
    static constexpr std::uint64_t maxTextureBytes=LegacyMaterialLimits::maxTextureBytes;
    void clear() { mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear(); mTextures.clear();
        mSamplerTextureIndices.clear(); }
    bool ready() const { return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() &&
        !mDraws.empty() && !mTextures.empty() && !mSamplerTextureIndices.empty(); }
    const GrassIdentity& identity() const { return mIdentity; }
    const std::vector<LegacyMaterialVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<LegacyMaterialDraw>& draws() const { return mDraws; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
    const std::vector<std::uint32_t>& samplerTextureIndices() const { return mSamplerTextureIndices; }
    bool hasAlphaMask() const { for(const auto& draw:mDraws)
        if(draw.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask) return true; return false; }

    GrassCheck capture(const GrassIdentity& identity,const LegacyMaterialDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) {
            if(diagnostic) *diagnostic={0,count,0,"draw-limit",static_cast<float>(count)};
            return GrassCheck::Limit;
        }
        try
        {
            LegacyMaterialSnapshot candidate;
            std::uint64_t textureBytes=0;
            std::unordered_set<const SkyTextureSnapshot*> validated;
            std::unordered_map<const SkyTextureSnapshot*,std::uint32_t> texturePointers;
            std::vector<std::uint32_t> textureSamplerIndices;
            for(std::size_t at=0;at<count;++at)
            {
                const auto& source=sources[at];
                const auto invalid=[&](const char* attribute,std::size_t element,std::size_t component,float value) {
                    if(diagnostic) *diagnostic={at,element,component,attribute,value}; return GrassCheck::InvalidData; };
                const auto limited=[&](const char* attribute,std::uint64_t value) {
                    if(diagnostic) *diagnostic={at,0,0,attribute,static_cast<float>(value)}; return GrassCheck::Limit; };
                const auto finite=[&](const auto& values,const char* attribute,std::size_t element) {
                    for(std::size_t component=0;component<values.size();++component)
                        if(!std::isfinite(values[component])) {
                            invalid(attribute,element,component,values[component]); return false; }
                    return true; };
                if(!source.resource || !source.revision || !source.vertices || !source.indices ||
                    !source.vertexCount || !source.indexCount) return GrassCheck::Missing;
                if(source.vertexCount>maxVertices) return limited("source-vertex-limit",source.vertexCount);
                if(source.indexCount>maxIndices-candidate.mIndices.size())
                    return limited("aggregate-index-limit",source.indexCount);
                if(!finite(source.model,"model",0) || !finite(source.textureMatrix,"texture-matrix",0) ||
                    !finite(source.material.specularColor,"specular-color",0)) return GrassCheck::InvalidData;
                const std::array<float,3> factors{{source.material.envIntensity,source.material.minimumAlpha,
                    source.material.emissiveBrightness}};
                if(!finite(factors,"material-factors",0)) return GrassCheck::InvalidData;
                const auto alpha=source.material.alphaMode;
                if(alpha!=LegacyMaterialAlphaMode::Opaque && alpha!=LegacyMaterialAlphaMode::AlphaMask &&
                    alpha!=LegacyMaterialAlphaMode::Emissive) return GrassCheck::Unsupported;
                for(unsigned role=0;role<3;++role)
                {
                    if(!source.textures[role]) return GrassCheck::Missing;
                    if(!validated.count(source.textures[role]))
                    {
                        const auto check=source.textures[role]->validate();
                        if(check==SkyTextureCheck::Missing) return GrassCheck::Missing;
                        if(check==SkyTextureCheck::Limit) return GrassCheck::Limit;
                        if(check==SkyTextureCheck::InvalidIdentity) return GrassCheck::InvalidIdentity;
                        if(check!=SkyTextureCheck::Ready || source.textures[role]->role!=SkyTextureRole::Environment)
                            return GrassCheck::Unsupported;
                        validated.insert(source.textures[role]);
                    }
                    const bool used=role==0 || (role==1?source.material.hasNormalMap:source.material.hasSpecularMap);
                    if(used) for(unsigned component=0;component<4;++component)
                    {
                        const auto selector=source.material.textureSwizzles[role][component];
                        if(selector!=0 && selector!=1 && (selector<6403 || selector>6406))
                            return invalid("texture-swizzle",role,component,static_cast<float>(selector));
                    }
                }
                std::vector<LegacyMaterialVertex> vertices(source.vertices,source.vertices+source.vertexCount);
                std::vector<std::uint32_t> indices(source.indices,source.indices+source.indexCount);
                auto check=compactLegacyMaterialIndexedVertices(vertices,indices,diagnostic);
                if(check!=GrassCheck::Ready) { if(diagnostic) diagnostic->sourceDraw=at; return check; }
                if(vertices.size()>maxVertices-candidate.mVertices.size())
                    return limited("aggregate-vertex-limit",vertices.size());
                for(std::size_t vertex=0;vertex<vertices.size();++vertex)
                {
                    const auto& input=vertices[vertex];
                    if(!finite(input.position,"position",vertex) || !finite(input.normal,"normal",vertex))
                        return GrassCheck::InvalidData;
                    if(input.normal[0]==0 && input.normal[1]==0 && input.normal[2]==0)
                        return invalid("zero-normal",vertex,0,0);
                    for(unsigned role=0;role<3;++role)
                        if((role==0 || (role==1?source.material.hasNormalMap:source.material.hasSpecularMap)) &&
                            !finite(input.uv[role],role==0?"uv-diffuse":role==1?"uv-normal":"uv-specular",vertex))
                            return GrassCheck::InvalidData;
                    if(source.material.hasNormalMap)
                    {
                        if(!finite(input.tangent,"tangent",vertex)) return GrassCheck::InvalidData;
                        if(input.tangent[0]==0 && input.tangent[1]==0 && input.tangent[2]==0)
                            return invalid("zero-tangent",vertex,0,0);
                    }
                    if(source.skinned && (!finite(input.weights,"weights",vertex) ||
                        !validSkinWeights(input.weights,SkinPalette::maxJoints)))
                        return invalid("skin-weights",vertex,0,input.weights[0]);
                }
                LegacyMaterialDraw draw;
                draw.resource=source.resource; draw.revision=source.revision;
                draw.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                draw.vertexCount=static_cast<std::uint32_t>(vertices.size());
                draw.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                draw.indexCount=static_cast<std::uint32_t>(indices.size());
                draw.model=source.model; draw.textureMatrix=source.textureMatrix;
                draw.material=source.material; draw.skinned=source.skinned;
                for(unsigned role=0;role<3;++role)
                {
                    const auto pointer=texturePointers.find(source.textures[role]);
                    if(pointer!=texturePointers.end()) { draw.textureIndices[role]=pointer->second; continue; }
                    std::size_t texture=0;
                    for(;texture<candidate.mTextures.size();++texture)
                        if(sameLegacyMaterialTexture(candidate.mTextures[texture],*source.textures[role])) break;
                    if(texture==candidate.mTextures.size()) {
                        if(texture>=maxTextures) return limited("texture-count-limit",texture+1);
                        std::uint64_t bytes=0;
                        for(const auto& mip:source.textures[role]->mips) bytes+=mip.bytes.size();
                        if(!legacyMaterialTextureBytesFit(textureBytes,bytes))
                            return limited("aggregate-texture-byte-limit",bytes);
                        textureBytes+=bytes;
                        candidate.mTextures.push_back(*source.textures[role]);
                        std::size_t sampler=0;
                        for(;sampler<candidate.mSamplerTextureIndices.size();++sampler)
                            if(sameLegacyMaterialSampler(candidate.mTextures[candidate.mSamplerTextureIndices[sampler]],
                                *source.textures[role])) break;
                        if(sampler==candidate.mSamplerTextureIndices.size())
                        {
                            if(sampler>=maxSamplers) return limited("sampler-count-limit",sampler+1);
                            candidate.mSamplerTextureIndices.push_back(static_cast<std::uint32_t>(texture));
                        }
                        textureSamplerIndices.push_back(static_cast<std::uint32_t>(sampler));
                    }
                    draw.textureIndices[role]=static_cast<std::uint32_t>(texture);
                    texturePointers.emplace(source.textures[role],draw.textureIndices[role]);
                }
                for(unsigned role=0;role<3;++role)
                    draw.samplerIndices[role]=textureSamplerIndices[draw.textureIndices[role]];
                candidate.mVertices.insert(candidate.mVertices.end(),vertices.begin(),vertices.end());
                for(const auto index:indices) candidate.mIndices.push_back(draw.firstVertex+index);
                candidate.mDraws.push_back(draw);
            }
            candidate.mIdentity=identity; *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};

struct LegacyMaterialUVRecoveryStats
{
    std::array<SimpleUVRecoveryStats,3> roles{};
    std::size_t repairedVertices=0,repairedComponents=0,neighborComponents=0,zeroFallbackComponents=0;
};

inline GrassCheck recoverLegacyMaterialInvalidUVs(std::vector<LegacyMaterialVertex>& vertices,
    const std::vector<std::uint32_t>& indices,const LegacyMaterialMaterial& material,
    LegacyMaterialUVRecoveryStats* recovery=nullptr,GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(recovery) *recovery={}; if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>LegacyMaterialSnapshot::maxVertices || indices.size()>LegacyMaterialSnapshot::maxIndices)
        return GrassCheck::Limit;
    try
    {
        auto candidate=vertices; LegacyMaterialUVRecoveryStats stats;
        std::vector<bool> changed(vertices.size(),false);
        std::vector<GrassVertex> roleVertices(vertices.size());
        for(unsigned role=0;role<3;++role)
        {
            if(role && !(role==1?material.hasNormalMap:material.hasSpecularMap)) continue;
            for(std::size_t vertex=0;vertex<vertices.size();++vertex) {
                roleVertices[vertex].position=vertices[vertex].position; roleVertices[vertex].uv=vertices[vertex].uv[role]; }
            const auto check=recoverSimpleInvalidUVs(roleVertices,indices,stats.roles[role],diagnostic);
            if(check!=GrassCheck::Ready) return check;
            for(std::size_t vertex=0;vertex<vertices.size();++vertex)
            {
                for(unsigned component=0;component<2;++component)
                    if(!std::isfinite(vertices[vertex].uv[role][component])) changed[vertex]=true;
                candidate[vertex].uv[role]=roleVertices[vertex].uv;
            }
            stats.repairedComponents+=stats.roles[role].repairedComponents;
            stats.neighborComponents+=stats.roles[role].neighborComponents;
            stats.zeroFallbackComponents+=stats.roles[role].zeroFallbackComponents;
        }
        for(const bool value:changed) if(value) ++stats.repairedVertices;
        vertices=std::move(candidate); if(recovery) *recovery=stats;
        return GrassCheck::Ready;
    }
    catch(...) { return GrassCheck::Limit; }
}

using LegacyMaterialFrameRecovery=PbrMeshFrameRecovery;

// Recover source frames with the established PBR geometry policy, using the
// normal map's own UV set. Inactive tangent/UV attributes remain byte-for-byte.
inline GrassCheck recoverLegacyMaterialInvalidFrames(std::vector<LegacyMaterialVertex>& vertices,
    const std::vector<std::uint32_t>& indices,const LegacyMaterialMaterial& material,
    LegacyMaterialFrameRecovery* recovery=nullptr,GrassCaptureDiagnostic* diagnostic=nullptr)
{
    if(recovery) *recovery={}; if(diagnostic) *diagnostic={};
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>LegacyMaterialSnapshot::maxVertices || indices.size()>LegacyMaterialSnapshot::maxIndices)
        return GrassCheck::Limit;
    try
    {
        std::vector<PbrMeshVertex> candidate(vertices.size());
        for(std::size_t vertex=0;vertex<vertices.size();++vertex)
        {
            candidate[vertex].position=vertices[vertex].position; candidate[vertex].normal=vertices[vertex].normal;
            if(material.hasNormalMap) { candidate[vertex].uv=vertices[vertex].uv[1]; candidate[vertex].tangent=vertices[vertex].tangent; }
        }
        LegacyMaterialFrameRecovery stats;
        const auto check=material.hasNormalMap?recoverPbrMeshInvalidFrames(candidate,indices,&stats,diagnostic):
            recoverPbrMeshInvalidNormals(candidate,indices,&stats.normals,diagnostic);
        if(check!=GrassCheck::Ready) return check;
        for(std::size_t vertex=0;vertex<vertices.size();++vertex)
        {
            vertices[vertex].normal=candidate[vertex].normal;
            if(material.hasNormalMap) vertices[vertex].tangent=candidate[vertex].tangent;
        }
        if(recovery) *recovery=stats; return GrassCheck::Ready;
    }
    catch(...) { return GrassCheck::Limit; }
}
}
