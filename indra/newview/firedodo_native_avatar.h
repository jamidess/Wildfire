// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include <algorithm>
#include <utility>

namespace firedodo_native
{
struct AvatarVertex
{
    std::array<float,3> position{},normal{};
    std::array<float,2> uv{};
    float weight=0;
    std::array<float,4> clothing{};
};
enum class AvatarDrawScope { MainOpaque, ImpostorGeneration };

// Indexed GL blend state is admitted only for explicit native impostor
// generation. Each MRT uses its own shader output alpha; sampled texture alpha
// cannot substitute for diffuse/specular0 or encoded-normal flag alpha .34.
struct AvatarBlendTargetState
{
    bool enabled=false;
    std::uint32_t sourceRgb=1,destinationRgb=0,sourceAlpha=1,destinationAlpha=0;
    std::uint32_t equationRgb=0x8006,equationAlpha=0x8006;
    static bool validFactor(std::uint32_t value) {
        return value<=1 || (value>=0x0300 && value<=0x0308) || (value>=0x8001 && value<=0x8004);
    }
    static bool validEquation(std::uint32_t value) {
        return value==0x8006 || value==0x8007 || value==0x8008 || value==0x800A || value==0x800B;
    }
    bool valid() const {
        return validFactor(sourceRgb) && validFactor(destinationRgb) &&
            validFactor(sourceAlpha) && validFactor(destinationAlpha) &&
            validEquation(equationRgb) && validEquation(equationAlpha);
    }
    friend bool operator==(const AvatarBlendTargetState& a,const AvatarBlendTargetState& b) {
        return a.enabled==b.enabled && a.sourceRgb==b.sourceRgb && a.destinationRgb==b.destinationRgb &&
            a.sourceAlpha==b.sourceAlpha && a.destinationAlpha==b.destinationAlpha &&
            a.equationRgb==b.equationRgb && a.equationAlpha==b.equationAlpha;
    }
};
struct AvatarDrawState
{
    bool depthTest=true,depthWrite=true,cullEnabled=true,blendEnabled=false;
    AvatarDrawScope scope=AvatarDrawScope::MainOpaque;
    bool transparentBody=false;
    std::array<AvatarBlendTargetState,4> blends{};
    // Owned GL_BLEND_COLOR in this stage's admitted finite [0,1] domain. A
    // translated OM vector is obtained from avatarNativeBlendConstant; RGB
    // CONSTANT_ALPHA needs alpha replication.
    std::array<float,4> blendConstant{};
    std::uint32_t depthFunction=0x0203,cullFace=0x0405,frontFace=0x0901;
    std::array<std::uint8_t,4> colorWriteMasks{{15,15,15,15}};
    std::array<std::uint32_t,4> textureSwizzle{{6403,6404,6405,6406}};
    float minimumAlpha=.2f;
    bool valid() const {
        if((scope!=AvatarDrawScope::MainOpaque && scope!=AvatarDrawScope::ImpostorGeneration) ||
            depthFunction<0x0200 || depthFunction>0x0207 ||
            (cullFace!=0x0404 && cullFace!=0x0405) ||
            (frontFace!=0x0900 && frontFace!=0x0901) ||
            !std::isfinite(minimumAlpha) || minimumAlpha<0 || minimumAlpha>1) return false;
        bool anyBlend=false,colorConstant=false,alphaConstant=false;
        for(const auto& blend:blends) {
            if(!blend.valid()) return false;
            anyBlend|=blend.enabled;
            // MIN/MAX ignore both blend factors in GL and D3D.
            if(blend.enabled && blend.equationRgb!=0x8007 && blend.equationRgb!=0x8008)
                for(auto factor:{blend.sourceRgb,blend.destinationRgb}) {
                    colorConstant|=factor==0x8001 || factor==0x8002;
                    alphaConstant|=factor==0x8003 || factor==0x8004;
                }
        }
        if(blendEnabled!=anyBlend ||
           (scope==AvatarDrawScope::MainOpaque && (blendEnabled || transparentBody))) return false;
        for(float component:blendConstant)
            if(!std::isfinite(component) || component<0 || component>1) return false;
        // One OM blend vector cannot simultaneously express two unequal RGB
        // GL constants (CONSTANT_COLOR and CONSTANT_ALPHA) across MRTs.
        if(colorConstant && alphaConstant)
            for(unsigned lane=0;lane<3;++lane) if(blendConstant[lane]!=blendConstant[3]) return false;
        for(auto mask:colorWriteMasks) if(mask>15) return false;
        for(auto value:textureSwizzle)
            if(value!=0 && value!=1 && (value<6403 || value>6406)) return false;
        return true;
    }
};
inline std::array<float,4> avatarNativeBlendConstant(const AvatarDrawState& state)
{
    auto result=state.blendConstant;
    for(const auto& blend:state.blends)
        if(blend.enabled && blend.equationRgb!=0x8007 && blend.equationRgb!=0x8008 &&
           (blend.sourceRgb==0x8003 || blend.sourceRgb==0x8004 ||
            blend.destinationRgb==0x8003 || blend.destinationRgb==0x8004)) {
            for(unsigned lane=0;lane<3;++lane) result[lane]=state.blendConstant[3];
            break;
        }
    return result;
}
inline bool validAvatarWeight(float weight)
{
    // Authored terminal joint14 is an exact endpoint, not an interpolation
    // requiring a nonexistent adjacent row45. Fractional indices0..13 retain
    // the original two-joint blend; no clamping or renormalization is added.
    return std::isfinite(weight) && weight>=0 && weight<=14.f;
}
inline bool normalizeAvatarVector(std::array<float,3>& normal)
{
    const float squared=normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2];
    if(!std::isfinite(squared) || squared<=0) return false;
    const float length=std::sqrt(squared);
    for(float& value:normal) { value/=length; if(!std::isfinite(value)) return false; }
    return true;
}
struct AvatarDrawMatrices
{
    std::array<float,16> modelViewProjection{};
    // Owned source-only raw GL clip-Z row. The ordinary native MVP remains
    // authoritative; this observation enables a separately bounded raster
    // variant without reconstructing rounded GL words from native row Z.
    std::array<float,4> sourceProjectionGLZ{};
    bool hasSourceProjectionGLZ=false;
    std::uint32_t sourceRasterSubpixelBits=0;
    std::array<float,12> normalTransform{};
    std::array<float,16> textureMatrix{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    bool body=false,cloth=false;
    // Raw linked vec4 matrixPalette[45]: axis banks at 0,15,30.
    // These rows already transform to eye space; never apply modelView again.
    std::array<std::array<float,4>,45> palette{};
    std::array<float,4> wind{},sine{},gravity{};
    bool valid() const {
        if(cloth && !body) return false;
        for(float value:modelViewProjection) if(!std::isfinite(value)) return false;
        if(hasSourceProjectionGLZ)
            for(float value:sourceProjectionGLZ) if(!std::isfinite(value)) return false;
        for(float value:normalTransform) if(!std::isfinite(value)) return false;
        for(float value:textureMatrix) if(!std::isfinite(value)) return false;
        for(const auto& row:palette) for(float value:row) if(!std::isfinite(value)) return false;
        for(float value:wind) if(!std::isfinite(value)) return false;
        for(float value:sine) if(!std::isfinite(value)) return false;
        for(float value:gravity) if(!std::isfinite(value)) return false;
        return true;
    }
};
struct AvatarFrameView
{
    std::uint32_t width=0,height=0;
    std::array<float,4> clear{};
    std::vector<AvatarDrawMatrices> matrices;
    bool valid(std::size_t count) const {
        if(!width || !height || width>4096 || height>4096 || !count || matrices.size()!=count) return false;
        for(float value:clear) if(!std::isfinite(value)) return false;
        for(const auto& value:matrices) if(!value.valid()) return false;
        return true;
    }
};
// Validate without replacing any source field. The source normalizes
// twice (once after skin/rigid transform, then after active cloth deformation).
// A collapsed/nonfinite normal is undefined GLSL input and fails before GPU
// allocation/commands. Finite clip W=0 and behind-camera vertices remain valid.
// Optional output is the finite position used by modelViewProjection: body
// source-eye XYZ (rigid local XYZ). Publish only after all original checks pass.
inline bool validAvatarTransformedVertex(const AvatarVertex& vertex,const AvatarDrawMatrices& pose,
    std::array<float,3>* transformedPosition=nullptr)
{
    std::array<std::array<float,4>,3> rows{};
    std::array<float,3> normal{},position=vertex.position;
    const auto dot3=[](const std::array<float,3>& a,const std::array<float,4>& b) {
        return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
    };
    if(pose.body) {
        if(!validAvatarWeight(vertex.weight)) return false;
        const auto index=static_cast<unsigned>(std::floor(vertex.weight));
        const float weight=vertex.weight-std::floor(vertex.weight);
        for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<4;++lane)
            rows[row][lane]=index==14?pose.palette[index+row*15][lane]:
                pose.palette[index+row*15][lane]+
                weight*(pose.palette[index+row*15+1][lane]-pose.palette[index+row*15][lane]);
        for(unsigned row=0;row<3;++row) normal[row]=dot3(vertex.normal,rows[row]);
    } else {
        for(unsigned row=0;row<3;++row) {
            std::copy_n(pose.normalTransform.begin()+row*4,4,rows[row].begin());
            normal[row]=dot3(vertex.normal,rows[row]);
        }
    }
    if(!normalizeAvatarVector(normal)) return false;
    if(pose.body && pose.cloth) {
        const float windDot=dot3(normal,pose.wind),eyeZ=dot3(position,rows[2])+rows[2][3];
        const float windOffset=(windDot*2+1)*pose.wind[3];
        const float initial=windDot+eyeZ*.015f;
        float x=(initial*pose.sine[0]+pose.sine[3])*.159154943f;
        float z=(initial*pose.sine[2]+pose.sine[3])*.159154943f-1.5707963f;
        x=(x-std::floor(x))*6.28318530f-3.141592f;
        z=(z-std::floor(z))*6.28318530f-3.141592f;
        const auto wave=[](float value) {
            const float square=value*value;
            float result=-square*.00018542f+.0083143f;
            result=result*-square+.166666f; result=result*-square+1;
            return result*value;
        };
        float sx=wave(x)*pose.wind[3]+windOffset,sz=wave(z)*pose.wind[3]+windOffset;
        sx+=(std::min)(dot3(normal,pose.gravity),.2f)*1.5f;
        sx=(std::max)(sx*vertex.clothing[3],-1.f);
        sz=(std::max)(sz*vertex.clothing[3],-1.f);
        if(!std::isfinite(sx) || !std::isfinite(sz)) return false;
        for(unsigned lane=0;lane<3;++lane) {
            position[lane]+=vertex.clothing[lane]*sx;
            normal[lane]+=(pose.wind[lane]*sz+normal[lane])*2;
        }
        if(!normalizeAvatarVector(normal)) return false;
    }
    std::array<float,4> projectedPosition{{position[0],position[1],position[2],1}};
    if(pose.body) for(unsigned row=0;row<3;++row)
        projectedPosition[row]=dot3(position,rows[row])+rows[row][3];
    for(float value:projectedPosition) if(!std::isfinite(value)) return false;
    for(unsigned row=0;row<4;++row) {
        float value=0; for(unsigned lane=0;lane<4;++lane)
            value+=pose.modelViewProjection[row*4+lane]*projectedPosition[lane];
        if(!std::isfinite(value)) return false;
    }
    if(transformedPosition) std::copy_n(projectedPosition.begin(),3,transformedPosition->begin());
    return true;
}
struct AvatarDrawSource
{
    Id resource=0,revision=0;
    const AvatarVertex* vertices=nullptr;
    std::size_t vertexCount=0;
    const std::uint32_t* indices=nullptr;
    std::size_t indexCount=0;
    const SkyTextureSnapshot* texture=nullptr;
    AvatarDrawState state;
    bool body=false;
};
struct AvatarDraw
{
    Id resource=0,revision=0;
    std::uint32_t firstVertex=0,vertexCount=0,firstIndex=0,indexCount=0;
    std::uint32_t textureIndex=0,samplerIndex=0;
    bool body=false;
};
inline bool sameAvatarTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
        a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip ||
        a.mips.size()!=b.mips.size()) return false;
    for(std::size_t at=0;at<a.mips.size();++at)
        if(a.mips[at].width!=b.mips[at].width || a.mips[at].height!=b.mips[at].height ||
            a.mips[at].bytes!=b.mips[at].bytes) return false;
    return true;
}
inline bool sameAvatarSampler(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    return a.u==b.u && a.v==b.v && a.filter==b.filter &&
        (!skyTextureUsesMips(a.filter) || a.mips.size()==b.mips.size());
}
inline bool sameAvatarPipelineState(const AvatarDrawState& a,const AvatarDrawState& b)
{
    return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite && a.depthFunction==b.depthFunction &&
        a.cullEnabled==b.cullEnabled && a.cullFace==b.cullFace && a.frontFace==b.frontFace &&
        a.scope==b.scope && a.blendEnabled==b.blendEnabled && a.blends==b.blends && a.colorWriteMasks==b.colorWriteMasks;
}
inline bool sameAvatarDrawState(const AvatarDrawState& a,const AvatarDrawState& b)
{
    return sameAvatarPipelineState(a,b) && a.textureSwizzle==b.textureSwizzle &&
        a.minimumAlpha==b.minimumAlpha && a.transparentBody==b.transparentBody && a.blendConstant==b.blendConstant;
}
class AvatarSnapshot
{
    GrassIdentity mIdentity;
    std::vector<AvatarVertex> mVertices;
    std::vector<std::uint32_t> mIndices;
    std::vector<AvatarDraw> mDraws;
    std::vector<AvatarDrawState> mStates;
    std::vector<SkyTextureSnapshot> mTextures;
    std::vector<std::uint32_t> mSamplerTextureIndices;
    std::uint64_t mTextureBytes=0;
public:
    static constexpr std::size_t maxDraws=GrassSnapshot::maxDraws;
    static constexpr std::size_t maxVertices=GrassSnapshot::maxVertices;
    static constexpr std::size_t maxIndices=GrassSnapshot::maxIndices;
    static constexpr std::size_t maxTextures=GrassSnapshot::maxCaptureTextures;
    static constexpr std::size_t maxSamplers=512;
    static constexpr std::uint64_t maxTextureBytes=512ull*1024*1024;
    void clear() {
        mIdentity={}; mVertices.clear(); mIndices.clear(); mDraws.clear(); mStates.clear();
        mTextures.clear(); mSamplerTextureIndices.clear(); mTextureBytes=0;
    }
    bool ready() const {
        return mIdentity.valid() && !mVertices.empty() && !mIndices.empty() && !mDraws.empty() &&
            mDraws.size()==mStates.size() && !mTextures.empty() && !mSamplerTextureIndices.empty();
    }
    const GrassIdentity& identity() const { return mIdentity; }
    const std::vector<AvatarVertex>& vertices() const { return mVertices; }
    const std::vector<std::uint32_t>& indices() const { return mIndices; }
    const std::vector<AvatarDraw>& draws() const { return mDraws; }
    const std::vector<AvatarDrawState>& states() const { return mStates; }
    const std::vector<SkyTextureSnapshot>& textures() const { return mTextures; }
    const std::vector<std::uint32_t>& samplerTextureIndices() const { return mSamplerTextureIndices; }
    std::uint64_t textureBytes() const { return ready()?mTextureBytes:0; }
    GrassCheck capture(const GrassIdentity& identity,const AvatarDrawSource* sources,
        std::size_t count,GrassCaptureDiagnostic* diagnostic=nullptr)
    {
        clear(); if(diagnostic) *diagnostic={};
        if(!identity.valid()) return GrassCheck::InvalidIdentity;
        if(!sources || !count) return GrassCheck::Missing;
        if(count>maxDraws) return GrassCheck::Limit;
        std::size_t totalVertices=0,totalIndices=0; bool bodySeen=false;
        for(std::size_t at=0;at<count;++at) {
            const auto& source=sources[at];
            const auto invalid=[&](const char* attribute,std::size_t element=0,
                std::size_t component=0,float value=0) {
                if(diagnostic) *diagnostic={at,element,component,attribute,value};
                return GrassCheck::InvalidData;
            };
            const auto finite=[&](const auto& values,const char* attribute,std::size_t element) {
                for(std::size_t lane=0;lane<values.size();++lane)
                    if(!std::isfinite(values[lane])) {
                        invalid(attribute,element,lane,values[lane]); return false;
                    }
                return true;
            };
            if(!source.resource || !source.revision || !source.vertices || !source.indices ||
                !source.vertexCount || !source.indexCount || !source.texture) return GrassCheck::Missing;
            if(source.indexCount%3) return invalid("avatar-triangle-index-count");
            if(!source.state.valid() || (source.state.transparentBody && !source.body)) return invalid("avatar-state");
            if(bodySeen && !source.body) return invalid("avatar-rigid-after-body");
            bodySeen|=source.body;
            if(source.vertexCount>maxVertices-totalVertices || source.indexCount>maxIndices-totalIndices)
                return GrassCheck::Limit;
            const auto textureCheck=source.texture->validate();
            if(textureCheck==SkyTextureCheck::Missing) return GrassCheck::Missing;
            if(textureCheck==SkyTextureCheck::Limit) return GrassCheck::Limit;
            if(textureCheck==SkyTextureCheck::InvalidIdentity) return GrassCheck::InvalidIdentity;
            if(textureCheck!=SkyTextureCheck::Ready || source.texture->role!=SkyTextureRole::Environment)
                return GrassCheck::Unsupported;
            for(std::size_t vertex=0;vertex<source.vertexCount;++vertex) {
                const auto& value=source.vertices[vertex];
                if(!finite(value.position,"position",vertex) || !finite(value.normal,"normal",vertex) ||
                    !finite(value.uv,"uv",vertex) || !finite(value.clothing,"clothing",vertex) ||
                    !std::isfinite(value.weight)) return invalid("avatar-vertex",vertex);
                if(source.body && !validAvatarWeight(value.weight))
                    return invalid("avatar-adjacent-weight",vertex,0,value.weight);
                auto normal=value.normal;
                if(!normalizeAvatarVector(normal)) return invalid("avatar-zero-or-overflow-normal",vertex);
            }
            for(std::size_t corner=0;corner<source.indexCount;++corner)
                if(source.indices[corner]>=source.vertexCount)
                    return invalid("index",corner,0,static_cast<float>(source.indices[corner]));
            totalVertices+=source.vertexCount; totalIndices+=source.indexCount;
        }
        try {
            AvatarSnapshot candidate;
            candidate.mVertices.reserve(totalVertices); candidate.mIndices.reserve(totalIndices);
            candidate.mDraws.reserve(count); candidate.mStates.reserve(count);
            for(std::size_t at=0;at<count;++at) {
                const auto& source=sources[at]; AvatarDraw draw;
                draw.resource=source.resource; draw.revision=source.revision; draw.body=source.body;
                draw.firstVertex=static_cast<std::uint32_t>(candidate.mVertices.size());
                draw.vertexCount=static_cast<std::uint32_t>(source.vertexCount);
                draw.firstIndex=static_cast<std::uint32_t>(candidate.mIndices.size());
                draw.indexCount=static_cast<std::uint32_t>(source.indexCount);
                const auto& texture=*source.texture; std::size_t image=0;
                for(;image<candidate.mTextures.size();++image)
                    if(sameAvatarTexture(texture,candidate.mTextures[image])) break;
                if(image==candidate.mTextures.size()) {
                    if(image>=maxTextures) return GrassCheck::Limit;
                    for(const auto& mip:texture.mips) {
                        if(mip.bytes.size()>maxTextureBytes-candidate.mTextureBytes) return GrassCheck::Limit;
                        candidate.mTextureBytes+=mip.bytes.size();
                    }
                    candidate.mTextures.push_back(texture);
                }
                draw.textureIndex=static_cast<std::uint32_t>(image); std::size_t sampler=0;
                for(;sampler<candidate.mSamplerTextureIndices.size();++sampler)
                    if(sameAvatarSampler(texture,candidate.mTextures[candidate.mSamplerTextureIndices[sampler]])) break;
                if(sampler==candidate.mSamplerTextureIndices.size()) {
                    if(sampler>=maxSamplers) return GrassCheck::Limit;
                    candidate.mSamplerTextureIndices.push_back(static_cast<std::uint32_t>(image));
                }
                draw.samplerIndex=static_cast<std::uint32_t>(sampler);
                candidate.mVertices.insert(candidate.mVertices.end(),source.vertices,source.vertices+source.vertexCount);
                for(std::size_t corner=0;corner<source.indexCount;++corner)
                    candidate.mIndices.push_back(draw.firstVertex+source.indices[corner]);
                candidate.mDraws.push_back(draw); candidate.mStates.push_back(source.state);
            }
            candidate.mIdentity=identity; *this=std::move(candidate); return GrassCheck::Ready;
        }
        catch(...) { return GrassCheck::Limit; }
    }
};
inline GrassCheck compactAvatarIndexedVertices(std::vector<AvatarVertex>& vertices,
    std::vector<std::uint32_t>& indices)
{
    if(vertices.empty() || indices.empty()) return GrassCheck::Missing;
    if(vertices.size()>AvatarSnapshot::maxVertices || indices.size()>AvatarSnapshot::maxIndices) return GrassCheck::Limit;
    if(indices.size()%3) return GrassCheck::InvalidData;
    for(auto index:indices) if(index>=vertices.size()) return GrassCheck::InvalidData;
    try {
        std::vector<std::uint32_t> remap(vertices.size(),(std::numeric_limits<std::uint32_t>::max)());
        std::vector<AvatarVertex> compact; std::vector<std::uint32_t> rewritten;
        compact.reserve((std::min)(vertices.size(),indices.size())); rewritten.reserve(indices.size());
        for(auto index:indices) {
            auto& mapped=remap[index];
            if(mapped==(std::numeric_limits<std::uint32_t>::max)()) {
                mapped=static_cast<std::uint32_t>(compact.size()); compact.push_back(vertices[index]);
            }
            rewritten.push_back(mapped);
        }
        vertices=std::move(compact); indices=std::move(rewritten); return GrassCheck::Ready;
    }
    catch(...) { return GrassCheck::Limit; }
}
}
