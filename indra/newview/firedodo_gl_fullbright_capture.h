// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_fullbright.h"
#include "firedodo_native_tree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
struct FullbrightTextureBatch
{
    std::uint32_t textureIndex=0;
    std::vector<FullbrightVertex> vertices;
    std::vector<std::uint32_t> indices;
};

// The flat indexed-texture lane is taken from GL's last provoking corner.
// Preserve raw corner order, all used attributes and contiguous texture runs;
// do not require the unused lanes of the other two corners to agree.
inline GrassCheck splitFullbrightTextureBatch(const std::vector<FullbrightVertex>& vertices,
    const std::vector<std::uint32_t>& indices,const std::vector<std::uint32_t>& textureIndices,
    std::size_t paletteSize,std::vector<FullbrightTextureBatch>& output)
{
    output.clear();
    if(vertices.empty() || indices.empty() || !paletteSize) return GrassCheck::Missing;
    if(vertices.size()>FullbrightSnapshot::maxVertices || indices.size()>FullbrightSnapshot::maxIndices ||
       paletteSize>FullbrightSnapshot::maxTextures) return GrassCheck::Limit;
    if(textureIndices.size()!=vertices.size() || indices.size()%3) return GrassCheck::InvalidData;
    try {
        std::vector<FullbrightTextureBatch> candidate;
        const auto unmapped=(std::numeric_limits<std::uint32_t>::max)();
        std::vector<std::uint32_t> remap(vertices.size(),unmapped);
        std::vector<std::uint32_t> touched; touched.reserve(vertices.size());
        std::size_t totalVertices=0;
        for(std::size_t triangle=0;triangle<indices.size();triangle+=3) {
            for(unsigned corner=0;corner<3;++corner)
                if(indices[triangle+corner]>=vertices.size()) return GrassCheck::InvalidData;
            const auto texture=textureIndices[indices[triangle+2]];
            if(texture>=paletteSize) return GrassCheck::InvalidData;
            if(candidate.empty() || candidate.back().textureIndex!=texture) {
                if(candidate.size()>=FullbrightSnapshot::maxDraws) return GrassCheck::Limit;
                for(auto index:touched) remap[index]=unmapped;
                touched.clear(); candidate.emplace_back(); candidate.back().textureIndex=texture;
            }
            auto& batch=candidate.back();
            for(unsigned corner=0;corner<3;++corner) {
                const auto index=indices[triangle+corner];
                if(remap[index]==unmapped) {
                    if(totalVertices>=FullbrightSnapshot::maxVertices) return GrassCheck::Limit;
                    remap[index]=static_cast<std::uint32_t>(batch.vertices.size());
                    batch.vertices.push_back(vertices[index]); touched.push_back(index); ++totalVertices;
                }
                batch.indices.push_back(remap[index]);
            }
        }
        output=std::move(candidate); return GrassCheck::Ready;
    }
    catch(...) { return GrassCheck::Limit; }
}

// Observe actual ordinary fullbrightV/F, with HAS_ALPHA_MASK only for the mask
// pool. Main-view IS_ALPHA is absent: no atmosphere, water fog or lighting
// inputs are consumed here. The caller owns selected images and skin palettes.
template<class Api>
bool captureFullbrightDrawState(Api& api,std::uint32_t program,FullbrightDrawState& state,
    GrassDrawMatrices& matrices,std::array<float,16>& textureMatrix,std::size_t paletteSize,
    std::vector<std::uint32_t>& textures,std::vector<std::uint32_t>& samplers,
    std::string& diagnostic,bool skinned=false,bool alphaMask=false,bool hasClipControl=false)
{
    state={}; matrices={}; textureMatrix={}; textures.clear(); samplers.clear(); diagnostic.clear();
    if(!program || !paletteSize || paletteSize>FullbrightSnapshot::maxTextures)
        { diagnostic="program-or-fullbright-texture-palette"; return false; }
    if(!api.glGetUniformLocation || !api.glGetUniformfv || !api.glGetUniformiv ||
       !api.glGetIntegerv || !api.glGetIntegeri_v || !api.glGetDoublev ||
       !api.glGetBooleanv || !api.glGetBooleani_v || !api.glIsEnabled || !api.glIsEnabledi ||
       !api.glActiveTexture || !api.glGetError)
        { diagnostic="missing-fullbright-state-entry-point"; return false; }
    const auto integer=[&](std::uint32_t name)
        { int value=0; api.glGetIntegerv(name,&value); return value; };
    const auto indexed=[&](std::uint32_t name)
        { int value=0; api.glGetIntegeri_v(name,0,&value); return value; };
    const auto current=integer(0x8b8d);
    if(api.glGetError()!=0 || current<0 || static_cast<std::uint32_t>(current)!=program)
        { diagnostic="fullbright-current-program"; return false; }
    const auto uniform=[&](const char* name,float* values,std::size_t count,bool required=true)
    {
        const auto location=api.glGetUniformLocation(program,name);
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-location-query:")+name; return false; }
        if(location<0) { if(required) diagnostic=std::string("missing-uniform:")+name; return !required; }
        std::array<float,16> observed{}; api.glGetUniformfv(program,location,observed.data());
        if(api.glGetError()!=0) { diagnostic=std::string("uniform-query:")+name; return false; }
        for(std::size_t at=0;at<count;++at) if(!std::isfinite(observed[at]))
            { diagnostic=std::string("nonfinite-uniform:")+name; return false; }
        std::copy_n(observed.begin(),count,values); return true;
    };
    std::array<float,16> clip{},modelView{},animation{};
    float mirror=0,planar=0;
    FullbrightDrawState captured; captured.alphaMask=alphaMask;
    if(!uniform(skinned?"projection_matrix":"modelview_projection_matrix",clip.data(),16) ||
       !uniform("modelview_matrix",modelView.data(),16) ||
       !uniform("texture_matrix0",animation.data(),16) ||
       (alphaMask && !uniform("minimum_alpha",&captured.minimumAlpha,1)) ||
       !uniform("mirror_flag",&mirror,1,false) || !uniform("has_planar_mirror",&planar,1,false)) return false;
    if(mirror>0 || planar!=0) { diagnostic="unsupported-fullbright-mirror-clip"; return false; }
    GrassDrawMatrices transform;
    transform.modelViewProjection=treeClipFromOpenGL(clip);
    transform.modelView=treeMatrixFromOpenGL(modelView);
    // Fullbright does not read normals. Keep the shared matrix container valid
    // without querying or repairing any unused source normal stream.
    transform.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
    const auto capturedAnimation=treeMatrixFromOpenGL(animation);
    if(!transform.valid()) { diagnostic="nonfinite-fullbright-matrices"; return false; }
    for(float value:capturedAnimation) if(!std::isfinite(value))
        { diagnostic="nonfinite-fullbright-animation"; return false; }

    captured.depthTest=api.glIsEnabled(0xb71)!=0;
    unsigned char write=0; api.glGetBooleanv(0xb72,&write); captured.depthWrite=write!=0;
    captured.depthFunction=static_cast<std::uint32_t>(integer(0xb74));
    captured.cullEnabled=api.glIsEnabled(0xb44)!=0;
    captured.cullFace=static_cast<std::uint32_t>(integer(0xb45));
    captured.frontFace=static_cast<std::uint32_t>(integer(0xb46));
    captured.blendEnabled=api.glIsEnabledi(0xbe2,0)!=0;
    captured.blendSource=static_cast<std::uint32_t>(indexed(0x80c9));
    captured.blendDestination=static_cast<std::uint32_t>(indexed(0x80c8));
    captured.alphaBlendSource=static_cast<std::uint32_t>(indexed(0x80cb));
    captured.alphaBlendDestination=static_cast<std::uint32_t>(indexed(0x80ca));
    captured.blendEquationRgb=static_cast<std::uint32_t>(indexed(0x8009));
    captured.blendEquationAlpha=static_cast<std::uint32_t>(indexed(0x883d));
    std::array<unsigned char,4> mask{}; api.glGetBooleani_v(0xc23,0,mask.data()); captured.colorWriteMask=0;
    for(unsigned at=0;at<4;++at) if(mask[at]) captured.colorWriteMask|=static_cast<std::uint8_t>(1u<<at);
    double range[2]={}; api.glGetDoublev(0xb70,range);
    if(range[0]!=0 || range[1]!=1 || (hasClipControl &&
       (integer(0x935c)!=0x8ca1 || integer(0x935d)!=0x935e)))
        { diagnostic="unsupported-fullbright-depth-range-or-clip-control"; return false; }
    if(integer(0x8e4f)!=0x8e4e) { diagnostic="unsupported-fullbright-provoking-vertex"; return false; }
    if(api.glIsEnabled(0x864f) || api.glIsEnabled(0x8c89))
        { diagnostic="unsupported-fullbright-depth-clamp-or-rasterizer-discard"; return false; }
    for(unsigned plane=0;plane<8;++plane) if(api.glIsEnabled(0x3000+plane))
        { diagnostic="unsupported-fullbright-user-clip-distance"; return false; }
    const bool stencil=api.glIsEnabled(0xb90)!=0,offset=api.glIsEnabled(0x8037)!=0;
    int polygon[2]={}; api.glGetIntegerv(0xb40,polygon); if(integer(0x9126)&1) polygon[1]=polygon[0];
    bool clipped=false;
    if(api.glIsEnabledi(0xc11,0)) {
        std::array<int,4> viewport{},box{};
        api.glGetIntegerv(0xba2,viewport.data()); api.glGetIntegerv(0xc10,box.data());
        clipped=viewport[2]<=0 || viewport[3]<=0 || box[2]<0 || box[3]<0 ||
            std::int64_t(box[0])>viewport[0] || std::int64_t(box[1])>viewport[1] ||
            std::int64_t(box[0])+box[2]<std::int64_t(viewport[0])+viewport[2] ||
            std::int64_t(box[1])+box[3]<std::int64_t(viewport[1])+viewport[3];
    }
    if(api.glGetError()!=0) { diagnostic="fullbright-raster-query"; return false; }
    if(stencil) { diagnostic="unsupported-fullbright-stencil"; return false; }
    if(offset) { diagnostic="unsupported-fullbright-polygon-offset"; return false; }
    if(polygon[0]!=0x1b02 || polygon[1]!=0x1b02) { diagnostic="unsupported-fullbright-polygon-mode"; return false; }
    if(clipped) { diagnostic="unsupported-fullbright-scissor"; return false; }
    if(!captured.valid()) { diagnostic="unsupported-fullbright-draw-state"; return false; }

    constexpr std::uint32_t texture0=0x84c0;
    const auto original=integer(0x84e0),maxUnits=integer(0x8b4d);
    if(api.glGetError()!=0 || original<static_cast<int>(texture0) || maxUnits<=0 ||
       static_cast<std::uint32_t>(original)-texture0>=static_cast<std::uint32_t>(maxUnits))
        { diagnostic="fullbright-texture-unit-query"; return false; }
    struct RestoreActive { Api& api; std::uint32_t original; bool restored=false;
        ~RestoreActive() { if(!restored) api.glActiveTexture(original); }
        void restore() { api.glActiveTexture(original); restored=true; } } restore{api,static_cast<std::uint32_t>(original)};
    const auto diffuse=api.glGetUniformLocation(program,"diffuseMap");
    if(api.glGetError()!=0) { diagnostic="fullbright-diffuse-sampler-location"; return false; }
    if(diffuse>=0 && paletteSize!=1) { diagnostic="nonindexed-fullbright-texture-palette"; return false; }
    std::vector<std::uint32_t> capturedTextures(paletteSize),capturedSamplers(paletteSize);
    for(std::size_t at=0;at<paletteSize;++at) {
        const auto name=diffuse>=0?std::string("diffuseMap"):std::string("tex")+std::to_string(at);
        const auto location=diffuse>=0?diffuse:api.glGetUniformLocation(program,name.c_str());
        int unit=-1; if(location>=0) api.glGetUniformiv(program,location,&unit);
        if(api.glGetError()!=0 || location<0 || unit<0 || unit>=maxUnits)
            { diagnostic="fullbright-sampler-unit:"+name; return false; }
        api.glActiveTexture(texture0+static_cast<std::uint32_t>(unit));
        const auto image=integer(0x8069),sampler=integer(0x8919);
        if(api.glGetError()!=0 || image<0 || sampler<0)
            { diagnostic="effective-fullbright-texture-binding:"+name; return false; }
        capturedTextures[at]=static_cast<std::uint32_t>(image); capturedSamplers[at]=static_cast<std::uint32_t>(sampler);
    }
    restore.restore(); if(api.glGetError()!=0) { diagnostic="fullbright-active-unit-restore"; return false; }
    state=std::move(captured); matrices=std::move(transform); textureMatrix=capturedAnimation;
    textures=std::move(capturedTextures); samplers=std::move(capturedSamplers); return true;
}
}
