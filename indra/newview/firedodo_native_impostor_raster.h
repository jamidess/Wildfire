// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_avatar.h"
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace firedodo_native
{
enum class ImpostorAvatarRasterMode : std::uint32_t { Disabled=0,ViewportSnap=1,DepthOnly=2,DepthOnlyMirrored=3 };
struct ImpostorAvatarRasterSelection
{
    ImpostorAvatarRasterMode mode=ImpostorAvatarRasterMode::Disabled;
    std::uint32_t viewport=0;
    float constantFlag() const {
        return mode==ImpostorAvatarRasterMode::DepthOnlyMirrored?-2.f:
            mode==ImpostorAvatarRasterMode::DepthOnly?-1.f:
            mode==ImpostorAvatarRasterMode::ViewportSnap?static_cast<float>(viewport):0.f;
    }
};

// One reserved CB float carries two ten-bit integer extents. All admitted
// values are below 2^20 and therefore exactly representable in binary32.
// Zero disables this source-only raster adjustment; an ineligible source
// continues through its original shader without rejecting its rendering.
inline float packImpostorAvatarRasterViewport(std::uint32_t width,std::uint32_t height)
{
    if(!width || width>512 || !height || height>512) return 0;
    return static_cast<float>(width | (height<<10));
}

inline bool decodeImpostorAvatarRasterViewport(float packed,std::uint32_t& width,std::uint32_t& height)
{
    width=height=0;
    constexpr std::uint32_t maximum=512u | (512u<<10);
    if(!std::isfinite(packed) || packed<=0 || packed>static_cast<float>(maximum) || std::floor(packed)!=packed)
        return false;
    const auto value=static_cast<std::uint32_t>(packed);
    const auto w=value&1023u,h=value>>10;
    if(!w || w>512 || !h || h>512) return false;
    width=w; height=h; return true;
}

// Require a lossless forward correspondence, never a reconstructed GL row.
// Unknown precision disables only this optional path, not ordinary rendering.
inline bool validImpostorAvatarRasterProjection(const AvatarDrawMatrices& pose)
{
    if(!pose.hasSourceProjectionGLZ || pose.sourceRasterSubpixelBits!=8) return false;
    for(unsigned lane=0;lane<4;++lane) {
        const auto original=pose.sourceProjectionGLZ[lane],w=pose.modelViewProjection[12+lane];
        if(!std::isfinite(original) || !std::isfinite(w)) return false;
        const float converted=.5f*(original+w);
        if(!std::isfinite(converted) || std::memcmp(&converted,&pose.modelViewProjection[8+lane],sizeof(float))!=0)
            return false;
    }
    return true;
}

// This geometry-only overload also validates versioned diagnostic witnesses,
// which deliberately own no material/texture image. No input is repaired.
inline ImpostorAvatarRasterSelection selectImpostorAvatarRaster(const std::vector<AvatarVertex>& vertices,
    const std::vector<AvatarDraw>& draws,const std::vector<AvatarDrawState>& states,
    const std::vector<AvatarDrawMatrices>& matrices,const std::vector<std::uint32_t>& indices,
    std::uint32_t width,std::uint32_t height)
{
    const auto packed=packImpostorAvatarRasterViewport(width,height);
    if(!packed || draws.empty() || draws.size()!=states.size() || draws.size()!=matrices.size() ||
       draws.size()>AvatarSnapshot::maxDraws || vertices.empty() || vertices.size()>AvatarSnapshot::maxVertices)
        return {};
    // Cheap main/mixed/missing-metadata exit precedes palettes and all vertices.
    for(const auto& state:states) if(state.scope!=AvatarDrawScope::ImpostorGeneration) return {};
    for(const auto& pose:matrices) if(!validImpostorAvatarRasterProjection(pose)) return {};
    if(indices.empty() || indices.size()>AvatarSnapshot::maxIndices) return {};
    std::size_t nextIndex=0;
    for(const auto& draw:draws) {
        if(draw.firstIndex!=nextIndex || nextIndex>indices.size() || draw.indexCount>indices.size()-nextIndex)
            return {};
        const auto endIndex=nextIndex+draw.indexCount;
        const std::uint64_t endVertex=std::uint64_t(draw.firstVertex)+draw.vertexCount;
        for(std::size_t index=nextIndex;index<endIndex;++index)
            if(indices[index]<draw.firstVertex || indices[index]>=endVertex) return {};
        nextIndex=endIndex;
    }
    if(nextIndex!=indices.size()) return {};
    const double xLimit=1.0-2.0/static_cast<double>(width);
    const double yLimit=1.0-2.0/static_cast<double>(height);
    if(xLimit<0 || yLimit<0) return {};
    bool snap=true;
    std::size_t nextVertex=0;
    for(std::size_t at=0;at<draws.size();++at) {
        const auto& draw=draws[at]; const auto& state=states[at]; const auto& pose=matrices[at];
        if(!state.valid() || !pose.valid() || pose.body!=draw.body || !draw.resource || !draw.revision ||
           !draw.vertexCount || !draw.indexCount || draw.indexCount%3 || draw.firstVertex!=nextVertex ||
           nextVertex>vertices.size() || draw.vertexCount>vertices.size()-nextVertex) return {};
        const auto endVertex=nextVertex+draw.vertexCount;
        for(std::size_t vertex=nextVertex;vertex<endVertex;++vertex) {
            std::array<float,3> position{};
            if(!validAvatarTransformedVertex(vertices[vertex],pose,&position)) return {};
            std::array<float,4> clip{};
            const std::array<float,4> homogeneous{{position[0],position[1],position[2],1}};
            for(unsigned row=0;row<4;++row) {
                for(unsigned lane=0;lane<4;++lane) clip[row]+=pose.modelViewProjection[row*4+lane]*homogeneous[lane];
                if(!std::isfinite(clip[row])) return {};
            }
            const double w=clip[3];
            // Keep the original positive-W and relative-Z safety guards. XY
            // clipping disables snapping, while owned GL-Z can still be
            // converted after the canonical VS without moving clip X/Y/W.
            if(w<=0 || static_cast<double>(clip[2])<1e-5*w || static_cast<double>(clip[2])>(1.0-1e-5)*w)
                return {};
            if(std::fabs(static_cast<double>(clip[0]))>xLimit*w ||
               std::fabs(static_cast<double>(clip[1]))>yLimit*w) snap=false;
        }
        nextVertex=endVertex;
    }
    if(nextVertex!=vertices.size()) return {};
    return snap?ImpostorAvatarRasterSelection{ImpostorAvatarRasterMode::ViewportSnap,static_cast<std::uint32_t>(packed)}:
        ImpostorAvatarRasterSelection{ImpostorAvatarRasterMode::DepthOnly,0};
}

inline ImpostorAvatarRasterSelection selectImpostorAvatarRaster(const AvatarSnapshot& source,const AvatarFrameView& view)
{
    if(!source.ready() || source.states().size()!=source.draws().size()) return {};
    for(const auto& state:source.states()) if(state.scope!=AvatarDrawScope::ImpostorGeneration) return {};
    if(!view.valid(source.draws().size())) return {};
    for(const auto& draw:source.draws())
        if(draw.textureIndex>=source.textures().size() || draw.samplerIndex>=source.samplerTextureIndices().size()) return {};
    return selectImpostorAvatarRaster(source.vertices(),source.draws(),source.states(),view.matrices,
        source.indices(),view.width,view.height);
}

// Current source producers restore the GL horizontal-edge convention with a
// late Y reflection and an owned GPU row-normalization pass. Versioned older
// witnesses continue to use the unchanged selector above.
inline ImpostorAvatarRasterSelection selectImpostorAvatarSourceRaster(const std::vector<AvatarVertex>& vertices,
    const std::vector<AvatarDraw>& draws,const std::vector<AvatarDrawState>& states,
    const std::vector<AvatarDrawMatrices>& matrices,const std::vector<std::uint32_t>& indices,
    std::uint32_t width,std::uint32_t height)
{
    auto selected=selectImpostorAvatarRaster(vertices,draws,states,matrices,indices,width,height);
    if(selected.mode==ImpostorAvatarRasterMode::DepthOnly) selected.mode=ImpostorAvatarRasterMode::DepthOnlyMirrored;
    return selected;
}
inline ImpostorAvatarRasterSelection selectImpostorAvatarSourceRaster(const AvatarSnapshot& source,const AvatarFrameView& view)
{
    auto selected=selectImpostorAvatarRaster(source,view);
    if(selected.mode==ImpostorAvatarRasterMode::DepthOnly) selected.mode=ImpostorAvatarRasterMode::DepthOnlyMirrored;
    return selected;
}

// Legacy v1/v2 witnesses and sampling admission retain the original snap-only
// meaning. A depth-only selection never becomes a packed viewport.
inline float impostorAvatarRasterViewport(const std::vector<AvatarVertex>& vertices,
    const std::vector<AvatarDraw>& draws,const std::vector<AvatarDrawState>& states,
    const std::vector<AvatarDrawMatrices>& matrices,const std::vector<std::uint32_t>& indices,
    std::uint32_t width,std::uint32_t height)
{
    return static_cast<float>(selectImpostorAvatarRaster(vertices,draws,states,matrices,indices,width,height).viewport);
}
inline float impostorAvatarRasterViewport(const AvatarSnapshot& source,const AvatarFrameView& view)
{ return static_cast<float>(selectImpostorAvatarRaster(source,view).viewport); }

// Always restore the original native words before considering the optional
// source variant. All other constants, including material and palette, survive.
template<std::size_t N>
inline void applyImpostorAvatarRasterConstants(const AvatarDrawMatrices& pose,float packed,std::array<float,N>& data)
{
    static_assert(N>=40,"avatar raster constants require original MVP and reserved drawData.w");
    std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),data.begin());
    data[39]=0;
    std::uint32_t width=0,height=0;
    if(!decodeImpostorAvatarRasterViewport(packed,width,height) || !validImpostorAvatarRasterProjection(pose)) return;
    std::copy(pose.sourceProjectionGLZ.begin(),pose.sourceProjectionGLZ.end(),data.begin()+8);
    data[39]=packed;
}

template<std::size_t N>
inline void applyImpostorAvatarRasterConstants(const AvatarDrawMatrices& pose,
    const ImpostorAvatarRasterSelection& selected,std::array<float,N>& data)
{
    // The legacy float API retains its snap-only contract. Only the typed,
    // versioned selection can request late depth conversion without XY snap.
    const auto viewport=selected.mode==ImpostorAvatarRasterMode::ViewportSnap?
        static_cast<float>(selected.viewport):0.f;
    applyImpostorAvatarRasterConstants(pose,viewport,data);
    if((selected.mode!=ImpostorAvatarRasterMode::DepthOnly && selected.mode!=ImpostorAvatarRasterMode::DepthOnlyMirrored) || selected.viewport ||
       !validImpostorAvatarRasterProjection(pose)) return;
    std::copy(pose.sourceProjectionGLZ.begin(),pose.sourceProjectionGLZ.end(),data.begin()+8);
    data[39]=selected.constantFlag();
}

// This HLSL is shared with the independent indexed diagnostic. It preserves
// clip Z/W and every non-position varying. The lower-left viewport arithmetic
// and precise operation order are the mode3 candidate verified by that test.
inline const char* nativeImpostorRasterPositionShader()
{
    return R"(
float4 firedodoImpostorRasterPosition(float4 clip,uint packedViewport) {
    uint width=packedViewport&1023u; uint height=packedViewport>>10u;
    if(width<1u || width>512u || height<1u || height>512u || !all(isfinite(clip)) || clip.w<=0) return clip;
    precise float nx=clip.x/clip.w; precise float ny=clip.y/clip.w;
    precise float x0=nx*.5; precise float x1=x0+.5; precise float x2=x1*width;
    precise float y0=ny*.5; precise float y1=y0+.5; precise float y2=y1*height;
    precise float x3=x2*256; precise float y3=y2*256;
    precise float sx=round(x3)/256; precise float sy=round(y3)/256;
    precise float x4=sx/(width*.5); precise float y4=sy/(height*.5);
    precise float x5=x4-1; precise float y5=y4-1;
    precise float cx=x5*clip.w; precise float cy=y5*clip.w;
    clip.x=cx; clip.y=cy;
    return clip;
}
)";
}

// Compile this as an independent GS. Inlining the late conversion into the
// canonical VS changes upstream floating-point code generation and is not the
// verified candidate. Flag zero copies every input varying without arithmetic.
inline std::string nativeImpostorAvatarRasterGeometryShader(bool points=false)
{
    std::string result=R"(
cbuffer AvatarRasterConstants:register(b0) { float4 drawData:packoffset(c9); };
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
)";
    result+=nativeImpostorRasterPositionShader();
    result+=R"(
VOut firedodoImpostorRasterVertex(VOut input) {
    VOut output=input;
    if(drawData.w==-1) {
        precise float sum=output.position.z+output.position.w;
        precise float z=sum*.5;
        output.position.z=z;
    } else if(drawData.w>0 && drawData.w<=524800 && floor(drawData.w)==drawData.w) {
        uint packedViewport=(uint)drawData.w;
        uint width=packedViewport&1023u; uint height=packedViewport>>10u;
        if(width>=1u && width<=512u && height>=1u && height<=512u) {
            precise float sum=output.position.z+output.position.w;
            precise float z=sum*.5;
            output.position.z=z;
            output.position=firedodoImpostorRasterPosition(output.position,packedViewport);
        }
    }
    return output;
}
)";
    if(points) result+=R"(
[maxvertexcount(1)] void gs(point VOut input[1],inout PointStream<VOut> stream) {
    stream.Append(firedodoImpostorRasterVertex(input[0]));
}
)";
    else result+=R"(
[maxvertexcount(3)] void gs(triangle VOut input[3],inout TriangleStream<VOut> stream) {
    [unroll] for(uint vertex=0;vertex<3;++vertex) stream.Append(firedodoImpostorRasterVertex(input[vertex]));
    stream.RestartStrip();
}
)";
    return result;
}

inline std::string nativeImpostorMirroredAvatarRasterGeometryShader(bool points=false,bool mirrorViewportSnap=false)
{
    auto result=nativeImpostorAvatarRasterGeometryShader(points);
    const auto at=result.find("    if(drawData.w==-1)");
    const char* mirrored=R"(    if(drawData.w==-2) {
        precise float sum=output.position.z+output.position.w;
        precise float z=sum*.5;
        output.position.z=z;
        output.position.y=-output.position.y;
        return output;
    }
)";
    if(at!=std::string::npos) result.insert(at,mirrored);
    // Physical source orientation is independent of the admitted mode1 XY
    // snap/late-Z policy. Its guarded positive viewport path keeps every old
    // operation before the final reflection; the -2 path above already flips
    // once and returns. The default preserves the prior shader bytes exactly.
    if(mirrorViewportSnap) {
        const std::string snap="            output.position=firedodoImpostorRasterPosition(output.position,packedViewport);";
        const auto snapAt=result.find(snap);
        if(snapAt!=std::string::npos)
            result.insert(snapAt+snap.size(),"\n            output.position.y=-output.position.y;");
    }
    return result;
}
}
