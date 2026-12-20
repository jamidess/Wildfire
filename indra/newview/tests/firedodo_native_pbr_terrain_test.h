// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_terrain_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "firedodo_native_terrain_material_pools_test.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace firedodo_native_test
{
using PbrVec2=std::array<float,2>;
using PbrVec3=std::array<float,3>;
using PbrVec4=std::array<float,4>;
inline PbrVec3 pbrNormalize(PbrVec3 value)
{
    float square=0; for(float v:value) square+=v*v;
    const float magnitude=std::sqrt(square);
    for(float& v:value) v/=magnitude;
    return value;
}
inline PbrVec3 pbrCross(const PbrVec3& a,const PbrVec3& b)
    { return {{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}}; }
inline float pbrDecode(float value)
    { return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f); }
inline float pbrSign(float value) { return value>0?1.f:(value<0?-1.f:0.f); }

// This oracle transcribes the source GLSL. It deliberately does not call
// production HLSL constants, texture-transform helpers or normal converters.
inline PbrVec4 pbrTextureSample(const firedodo_native::TerrainTexture& texture,PbrVec2 uv)
{
    using namespace firedodo_native;
    const auto& mip=texture.mips[0];
    const auto at=[&](int x,int y)
    {
        const auto address=[](int value,unsigned extent,TerrainTextureWrap wrap)
        {
            if(wrap==TerrainTextureWrap::Clamp) return std::max(0,std::min(value,static_cast<int>(extent)-1));
            const int modulus=static_cast<int>(extent);
            return ((value%modulus)+modulus)%modulus;
        };
        x=address(x,mip.width,texture.u); y=address(y,mip.height,texture.v);
        const std::size_t pixel=std::size_t(y)*mip.width+static_cast<unsigned>(x);
        PbrVec4 raw{};
        for(unsigned c=0;c<4;++c)
            if(texture.format==TerrainTextureFormat::LinearRGBA32F)
                std::memcpy(&raw[c],mip.bytes.data()+pixel*16+c*4,4);
            else raw[c]=mip.bytes[pixel*4+c]/255.f;
        if(texture.format==TerrainTextureFormat::SRGBA8)
            for(unsigned c=0;c<3;++c) raw[c]=pbrDecode(raw[c]);
        PbrVec4 result{};
        for(unsigned c=0;c<4;++c)
        {
            const auto component=texture.swizzle[c];
            result[c]=component==TerrainTextureComponent::Zero?0.f:
                (component==TerrainTextureComponent::One?1.f:raw[static_cast<unsigned>(component)]);
        }
        return result;
    };
    if(texture.filter==TerrainTextureFilter::Point)
        return at(static_cast<int>(std::floor(uv[0]*mip.width)),static_cast<int>(std::floor(uv[1]*mip.height)));
    const float u=uv[0]*mip.width-.5f,v=uv[1]*mip.height-.5f;
    const int x=static_cast<int>(std::floor(u)),y=static_cast<int>(std::floor(v));
    const float fx=u-x,fy=v-y;
    const auto a=at(x,y),b=at(x+1,y),c=at(x,y+1),d=at(x+1,y+1);
    PbrVec4 result{};
    for(unsigned channel=0;channel<4;++channel)
        result[channel]=((1-fx)*a[channel]+fx*b[channel])*(1-fy)+((1-fx)*c[channel]+fx*d[channel])*fy;
    return result;
}

struct PbrTerrainFixture
{
    firedodo_native::TerrainMaterialState material;
    std::vector<firedodo_native::TerrainTexture> textures;
    std::array<firedodo_native::TerrainVertex,4> vertices{};
    firedodo_native::TerrainSnapshot capture(firedodo_native::Id frame=1409) const
    {
        using namespace firedodo_native;
        const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
        TerrainDrawSource draw; draw.resource=1411; draw.revision=1;
        draw.vertices=vertices.data(); draw.vertexCount=vertices.size(); draw.indices=indices.data();
        draw.indexCount=indices.size(); draw.selectedIndexCount=static_cast<std::uint32_t>(indices.size());
        TerrainSnapshot result;
        require(result.capture({frame,1,1423,1},material,textures.data(),textures.size(),&draw,1)==TerrainCheck::Ready,
            "PBR terrain fixture captures owned geometry/material/textures");
        return result;
    }
    const firedodo_native::TerrainTexture& texture(firedodo_native::TerrainTextureRole role) const
    {
        for(const auto& value:textures) if(value.role==role) return value;
        require(false,"PBR oracle required role exists"); return textures[0];
    }
    firedodo_native::TerrainTexture& texture(firedodo_native::TerrainTextureRole role)
        { return const_cast<firedodo_native::TerrainTexture&>(static_cast<const PbrTerrainFixture&>(*this).texture(role)); }
};

inline PbrTerrainFixture pbrTerrainFixture(std::int32_t detail=0,bool paint=false)
{
    using namespace firedodo_native;
    PbrTerrainFixture result; result.material.mode=TerrainMode::PbrMaterials;
    result.material.pbrDetailMode=detail; result.material.pbrPlanarSampleCount=1;
    result.material.paint=paint?TerrainPaintMode::PaintMap:TerrainPaintMode::HeightBlend;
    result.material.pbrDetailScale=1; result.material.regionScale=2;
    result.vertices[0].position={{-1,-1,.4f}}; result.vertices[1].position={{-1,1,.4f}};
    result.vertices[2].position={{1,-1,.4f}}; result.vertices[3].position={{1,1,.4f}};
    for(auto& vertex:result.vertices) { vertex.uv1={{1.5f,.5f}}; vertex.normal={{0,0,1}}; }
    const auto add=[&](TerrainTextureRole role,std::array<std::uint8_t,4> rgba)
    {
        TerrainTexture texture; texture.resource=1433+static_cast<unsigned>(role);
        texture.role=role; texture.format=TerrainTextureFormat::LinearRGBA8;
        texture.filter=TerrainTextureFilter::Point; texture.mips={{1,1,{rgba.begin(),rgba.end()}}};
        texture.revision=terrainTextureContentRevision(texture); result.textures.push_back(std::move(texture));
    };
    const std::array<std::array<std::uint8_t,4>,4> colors{{
        {{128,64,255,255}},{{255,128,64,255}},{{64,255,128,255}},{{32,96,160,255}}}};
    for(unsigned slot=0;slot<4;++slot)
    {
        auto& state=result.material.slots[slot]; state.baseColor={{.8f,.6f,.2f+.15f*slot,1}};
        state.metallic=.2f+.15f*slot; state.roughness=.3f+.1f*slot;
        state.emissive={{1.25f,.75f,.5f}};
        add(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::BaseColor0)+slot),colors[slot]);
        if(detail>=-3) add(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::MetalRough0)+slot),
            {{static_cast<std::uint8_t>(128+slot*16),static_cast<std::uint8_t>(192-slot*16),static_cast<std::uint8_t>(64+slot*32),255}});
        if(detail>=-2) add(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::Normal0)+slot),
            {{static_cast<std::uint8_t>(160+slot*8),static_cast<std::uint8_t>(96+slot*8),240,255}});
        if(detail==0) add(static_cast<TerrainTextureRole>(static_cast<unsigned>(TerrainTextureRole::Emissive0)+slot),
            {{static_cast<std::uint8_t>(64+slot*16),128,192,255}});
    }
    const auto blendRole=paint?TerrainTextureRole::PaintMap:TerrainTextureRole::AlphaRamp;
    add(blendRole,paint?std::array<std::uint8_t,4>{{64,128,32,255}}:std::array<std::uint8_t,4>{{0,0,0,255}});
    auto& blend=result.textures.back(); blend.u=blend.v=TerrainTextureWrap::Clamp;
    if(!paint) { blend.filter=TerrainTextureFilter::Linear; blend.mips={{2,1,{0,0,0,64,0,0,0,192}}}; }
    blend.revision=terrainTextureContentRevision(blend);
    // Producer role order is intentionally noncanonical.
    std::reverse(result.textures.begin(),result.textures.end());
    return result;
}

inline PbrVec4 pbrOracleWeights(const PbrTerrainFixture& fixture,PbrVec3 position)
{
    using namespace firedodo_native;
    PbrVec4 weights{};
    if(fixture.material.paint==TerrainPaintMode::PaintMap)
    {
        const auto paint=pbrTextureSample(fixture.texture(TerrainTextureRole::PaintMap),
            {{position[0]/fixture.material.regionScale,position[1]/fixture.material.regionScale}});
        float sum=0; for(unsigned c=0;c<3;++c) { weights[c+1]=std::max(0.f,paint[c]); sum+=weights[c+1]; }
        for(unsigned c=1;c<4;++c) weights[c]/=std::max(1.f,sum);
        weights[0]=1-weights[1]-weights[2]-weights[3];
    }
    else
    {
        const auto uv=fixture.vertices[0].uv1;
        const auto& ramp=fixture.texture(TerrainTextureRole::AlphaRamp);
        const float a=pbrTextureSample(ramp,uv)[3];
        const float b=pbrTextureSample(ramp,{{uv[0]-2,uv[1]}})[3];
        const float f=pbrTextureSample(ramp,{{uv[0]-1,uv[1]}})[3];
        weights={{a*f,(1-a)*f,b*(1-f),(1-b)*(1-f)}};
        float sum=0; for(float& w:weights) { w=std::max(0.f,w-.1f); sum+=w; }
        for(float& w:weights) w/=sum;
    }
    return weights;
}
inline PbrVec2 pbrOracleTransform(PbrVec2 uv,const firedodo_native::TerrainMaterialSlot& slot,float detailScale)
{
    // GLSL constructor stores columns. Terrain flips y before and after
    // offset * clockwise-rotation * scale.
    const float x=uv[0]*slot.scale[0]*detailScale,y=-uv[1]*slot.scale[1]*detailScale;
    const float c=std::cos(slot.rotation),s=std::sin(slot.rotation);
    return {{c*x+s*y+slot.offset[0],s*x-c*y-slot.offset[1]}};
}
struct PbrTerrainOracle
{
    std::array<PbrVec4,4> planes{};
    bool discarded=false;
};
inline PbrTerrainOracle pbrTerrainOracle(const PbrTerrainFixture& fixture,PbrVec3 position,
    const firedodo_native::TerrainDrawMatrices& matrices)
{
    using namespace firedodo_native;
    const auto& material=fixture.material; const auto weights=pbrOracleWeights(fixture,position);
    const auto transformNormal=[&](PbrVec3 value)
    {
        PbrVec3 result{};
        for(unsigned row=0;row<3;++row) for(unsigned c=0;c<3;++c)
            result[row]+=matrices.normalTransform[row*4+c]*value[c];
        return result;
    };
    const auto rawNormal=transformNormal(fixture.vertices[0].normal);
    const auto n=pbrNormalize(rawNormal);
    const auto rawTangent=transformNormal({{fixture.vertices[0].tangent[0],fixture.vertices[0].tangent[1],fixture.vertices[0].tangent[2]}});
    const float vertexSign=fixture.vertices[0].tangent[3];
    auto b=pbrCross(rawNormal,rawTangent); for(float& v:b) v*=vertexSign;
    PbrVec4 mixedColor{},mixedOrm{}; PbrVec3 mixedNormal{},mixedEmissive{};
    float minimum=0,packedFactorBlue=0;
    for(unsigned slotIndex=0;slotIndex<4;++slotIndex)
    {
        if(weights[slotIndex]<=0) continue;
        const auto& slot=material.slots[slotIndex];
        const float sx=pbrSign(slot.scale[0]),sy=pbrSign(slot.scale[1]);
        // The fixed fixture triangulation ends both triangles at vertex 1;
        // OpenGL's default flat interpolation uses that last vertex. The
        // varying-sign case below has zero rotation so vertex tangents stay
        // constant while the flat bitangent sign is discriminating.
        const float tangentSign=fixture.vertices[1].tangent[3]*sx*sy;
        float tx=std::cos(slot.rotation)*sx,ty=-std::sin(slot.rotation)*sy;
        tx+=1-std::fabs(pbrSign(pbrSign(tx)+.5f*pbrSign(ty)));
        PbrVec3 tangent{}; for(unsigned c=0;c<3;++c) tangent[c]=tx*rawTangent[c]+ty*b[c];
        tangent=pbrNormalize(tangent);
        PbrVec3 axisWeights{{0,0,1}};
        if(material.pbrPlanarSampleCount==3)
        {
            float sum=0; for(unsigned axis=0;axis<3;++axis)
                { axisWeights[axis]=std::pow(std::fabs(fixture.vertices[0].normal[axis]),material.pbrTriplanarBlendFactor); sum+=axisWeights[axis]; }
            for(float& w:axisWeights) w=std::max(0.f,w/sum-.01f);
            sum=axisWeights[0]+axisWeights[1]+axisWeights[2]; for(float& w:axisWeights) w/=sum;
        }
        PbrVec4 color{},orm{}; PbrVec3 textureNormal{},emissive{};
        for(unsigned axis=0;axis<3;++axis)
        {
            if(axisWeights[axis]<=0) continue;
            const float sign=pbrSign(fixture.vertices[0].normal[axis]);
            PbrVec2 sourceUv;
            if(material.pbrPlanarSampleCount==1 || axis==2) sourceUv={{position[0],position[1]}};
            else if(axis==0) sourceUv={{sign>0?position[1]:-position[1],position[2]}};
            else sourceUv={{sign>0?-position[0]:position[0],position[2]}};
            const auto uv=material.pbrPlanarSampleCount==3 && axis==2 && sign<=0?
                PbrVec2{{0,0}}:pbrOracleTransform(sourceUv,slot,material.pbrDetailScale);
            const auto role=[&](TerrainTextureRole first)
                { return static_cast<TerrainTextureRole>(static_cast<unsigned>(first)+slotIndex); };
            auto sample=pbrTextureSample(fixture.texture(role(TerrainTextureRole::BaseColor0)),uv);
            for(unsigned c=0;c<4;++c)
                color[c]+=axisWeights[axis]*(c<3?pbrDecode(sample[c]):sample[c]);
            if(material.pbrDetailMode>=-3)
            {
                sample=pbrTextureSample(fixture.texture(role(TerrainTextureRole::MetalRough0)),uv);
                for(unsigned c=0;c<3;++c) orm[c]+=axisWeights[axis]*sample[c];
            }
            if(material.pbrDetailMode>=-2)
            {
                sample=pbrTextureSample(fixture.texture(role(TerrainTextureRole::Normal0)),uv);
                PbrVec3 nt{{sample[0]*2-1,sample[1]*2-1,sample[2]*2-1}};
                if(material.pbrPlanarSampleCount==3)
                {
                    // _t_normal_post_1: positive and zero signs preserve
                    // xy; a negative axis sign negates xy.
                    const float orientation=sign<0?-1.f:1.f;
                    nt[0]*=orientation; nt[1]*=orientation;
                    if(axis==0) { const auto x=nt[0]; nt[0]=-nt[1]*tangentSign; nt[1]=x*tangentSign; }
                    else if(axis==1) { nt[0]=-nt[0]; nt[1]=-nt[1]; }
                }
                for(unsigned c=0;c<3;++c) textureNormal[c]+=axisWeights[axis]*nt[c];
            }
            if(material.pbrDetailMode==0)
            {
                sample=pbrTextureSample(fixture.texture(role(TerrainTextureRole::Emissive0)),uv);
                for(unsigned c=0;c<3;++c) emissive[c]+=axisWeights[axis]*pbrDecode(sample[c]);
            }
        }
        for(unsigned c=0;c<4;++c) mixedColor[c]+=weights[slotIndex]*color[c]*slot.baseColor[c];
        if(material.pbrDetailMode>=-3)
        {
            mixedOrm[0]+=weights[slotIndex]*(material.pbrDetailMode>=-1?orm[0]:1.f);
            mixedOrm[1]+=weights[slotIndex]*orm[1]*slot.roughness;
            mixedOrm[2]+=weights[slotIndex]*orm[2]*slot.metallic;
        }
        else { mixedOrm[0]+=weights[slotIndex]; mixedOrm[1]+=weights[slotIndex]; }
        if(material.pbrDetailMode>=-2)
        {
            auto bitangent=pbrCross(n,tangent); for(float& v:bitangent) v*=tangentSign;
            PbrVec3 endpoint{}; for(unsigned c=0;c<3;++c)
                endpoint[c]=textureNormal[0]*tangent[c]+textureNormal[1]*bitangent[c]+textureNormal[2]*n[c];
            endpoint=pbrNormalize(endpoint);
            for(unsigned c=0;c<3;++c) mixedNormal[c]+=weights[slotIndex]*endpoint[c];
        }
        for(unsigned c=0;c<3;++c) mixedEmissive[c]+=weights[slotIndex]*emissive[c]*slot.emissive[c];
        minimum+=weights[slotIndex]*slot.minimumAlpha;
        packedFactorBlue+=weights[slotIndex]*slot.baseColor[2];
    }
    PbrTerrainOracle result; result.discarded=mixedColor[3]<minimum;
    const auto normal=material.pbrDetailMode>=-2?pbrNormalize(mixedNormal):n;
    const float f=std::sqrt(8*normal[2]+8);
    result.planes[0]={{std::max(0.f,mixedColor[0]),std::max(0.f,mixedColor[1]),std::max(0.f,mixedColor[2]),0}};
    result.planes[1]={{std::max(0.f,mixedOrm[0]),std::max(0.f,mixedOrm[1]),std::max(0.f,mixedOrm[2]),std::max(0.f,packedFactorBlue)}};
    result.planes[2]={{normal[0]/f+.5f,normal[1]/f+.5f,0,.67f}};
    result.planes[3]={{std::max(0.f,mixedEmissive[0]),std::max(0.f,mixedEmissive[1]),std::max(0.f,mixedEmissive[2]),0}};
    return result;
}

inline void runPbrTerrainRaster(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=16,height=16;
    const auto run=[&](const PbrTerrainFixture& fixture,const char* label,
        TerrainDrawMatrices matrices=terrainPoolMatrices())
    {
        auto snapshot=fixture.capture(); TerrainPipelineConfig config;
        config.layout=CloudTargetLayout::FloatDiagnostic; config.emissive=true;
        TerrainRenderer renderer; std::string diagnostics;
        const HRESULT create=renderer.create(device,queue,config,snapshot,&diagnostics);
        if(FAILED(create)) std::cerr<<"PBR PSO "<<label<<": "<<diagnostics<<std::endl;
        require(SUCCEEDED(create),"PBR native raster pipeline creation");
        TerrainFrameView view; view.width=width; view.height=height; view.clear={{-2,-2,-2,-2}};
        view.matrices={matrices};
        require(SUCCEEDED(renderer.record(snapshot,view)),"PBR native raster commands");
        std::array<CloudReadback,4> reads; CloudReadback depth;
        for(unsigned target=0;target<reads.size();++target)
            require(SUCCEEDED(reads[target].create(device,renderer.output(target),width,height)) &&
                SUCCEEDED(reads[target].record(renderer.readbackCommands(),renderer.output(target))),"PBR four-MRT readback");
        require(SUCCEEDED(depth.create(device,renderer.depthOutput(),width,height)) &&
            SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"PBR depth readback");
        snapshot.clear(); // independent GPU storage must outlive caller data
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"PBR native raster retirement");
        for(const auto pixel:std::array<std::array<unsigned,2>,4>{{{{3,4}},{{6,7}},{{10,9}},{{12,12}}}})
        {
            const PbrVec3 position{{(pixel[0]+.5f)*2/width-1,1-(pixel[1]+.5f)*2/height,.4f}};
            const auto oracle=pbrTerrainOracle(fixture,position,matrices); float z=0;
            require(SUCCEEDED(depth.copyR32fPixel(pixel[0],pixel[1],z)),"PBR depth sample");
            for(unsigned target=0;target<reads.size();++target)
            {
                const bool hardwareSrgb=std::any_of(fixture.textures.begin(),fixture.textures.end(),
                    [](const auto& texture) { return texture.format==TerrainTextureFormat::SRGBA8; });
                // DXGI sRGB conversion is permitted approximation error;
                // the explicit GLSL/HLSL decode still uses the same oracle.
                const float tolerance=hardwareSrgb && (target==0 || target==3)?.001f:.00003f;
                PbrVec4 value{};
                require(SUCCEEDED(reads[target].copyRgbaPixel(pixel[0],pixel[1],value)),"PBR MRT sample");
                for(unsigned c=0;c<4;++c)
                {
                    const float expected=oracle.discarded?-2.f:oracle.planes[target][c];
                    if(std::fabs(value[c]-expected)>=tolerance)
                        std::cerr<<"PBR oracle "<<label<<" pixel="<<pixel[0]<<","<<pixel[1]
                            <<" target="<<target<<" c="<<c<<" actual="<<value[c]<<" expected="<<expected<<std::endl;
                    require(std::isfinite(value[c]) && std::fabs(value[c]-expected)<tolerance,
                        "PBR MRT matches independent GLSL material/blending/normal oracle");
                }
            }
            require(z==(oracle.discarded?1.f:.4f),"PBR alpha mask preserves exact depth or leaves untouched depth");
        }
    };
    for(std::int32_t detail=-4;detail<=0;++detail)
    {
        const auto fixture=pbrTerrainFixture(detail);
        run(fixture,"height blend detail tier");
    }
    run(pbrTerrainFixture(0,true),"paint map all four materials");
    auto provoking=pbrTerrainFixture(0,true);
    provoking.texture(TerrainTextureRole::PaintMap).mips[0].bytes={{0,0,0,255}};
    provoking.vertices[1].tangent[3]=-1;
    run(provoking,"GL last-provoking-vertex flat tangent sign preserved in both triangles");
    auto normalized=pbrTerrainFixture(0,true);
    auto& paint=normalized.texture(TerrainTextureRole::PaintMap);
    paint.format=TerrainTextureFormat::LinearRGBA32F; const PbrVec4 over{{2,.5f,-.25f,1}};
    paint.mips[0].bytes.resize(sizeof(over)); std::memcpy(paint.mips[0].bytes.data(),over.data(),sizeof(over));
    paint.revision=terrainTextureContentRevision(paint);
    run(normalized,"paint negative clamp and sum normalization");

    auto transformed=pbrTerrainFixture(0,true);
    transformed.texture(TerrainTextureRole::PaintMap).mips[0].bytes={{0,0,0,255}};
    transformed.material.pbrDetailScale=.5f;
    transformed.material.slots[0].scale={{-.75f,1.25f}};
    transformed.material.slots[0].offset={{.35f,-.25f}};
    transformed.material.slots[0].rotation=.35f;
    for(auto& vertex:transformed.vertices) vertex.tangent[3]=-1;
    for(const auto role:{TerrainTextureRole::BaseColor0,TerrainTextureRole::MetalRough0,
        TerrainTextureRole::Normal0,TerrainTextureRole::Emissive0})
    {
        auto& texture=transformed.texture(role); texture.mips[0].width=texture.mips[0].height=2;
        const auto first=texture.mips[0].bytes;
        texture.mips[0].bytes.clear();
        for(unsigned texel=0;texel<4;++texel)
        {
            auto rgba=first;
            for(unsigned c=0;c<3;++c) rgba[c]=static_cast<std::uint8_t>(32+((rgba[c]+texel*41)%192));
            texture.mips[0].bytes.insert(texture.mips[0].bytes.end(),rgba.begin(),rgba.end());
        }
        texture.revision=terrainTextureContentRevision(texture);
    }
    auto matrices=terrainPoolMatrices(); matrices.normalTransform={{0,-1,0,0, 1,0,0,0, 0,0,1,0, 0,0,0,1}};
    run(transformed,"raw KHR transform, detail scale, rotated eye basis and mirrored tangent",matrices);
    auto srgb=transformed;
    srgb.texture(TerrainTextureRole::BaseColor0).format=TerrainTextureFormat::SRGBA8;
    srgb.texture(TerrainTextureRole::Emissive0).format=TerrainTextureFormat::SRGBA8;
    run(srgb,"actual GL hardware sRGB sampling followed by explicit PBR shader decode",matrices);

    auto triplanar=transformed; triplanar.material.pbrPlanarSampleCount=3;
    triplanar.material.pbrTriplanarBlendFactor=2;
    for(auto& vertex:triplanar.vertices) { vertex.normal=pbrNormalize({{.6f,.3f,.8f}}); vertex.tangent={{1,0,0,-1}}; }
    run(triplanar,"weighted triplanar axes and distinct atlas samples");
    for(auto& vertex:triplanar.vertices) { vertex.normal=pbrNormalize({{-.6f,-.3f,-.8f}}); vertex.tangent={{1,0,0,-1}}; }
    run(triplanar,"negative triplanar axes, UV flips and tangent normal orientation");
    for(auto& vertex:triplanar.vertices) { vertex.normal=pbrNormalize({{.001f,.1f,1}}); vertex.tangent={{1,0,0,1}}; }
    triplanar.material.pbrTriplanarBlendFactor=4;
    run(triplanar,"triplanar threshold suppresses negligible axes");

    auto mask=pbrTerrainFixture(0,true);
    mask.texture(TerrainTextureRole::PaintMap).mips[0].bytes={{0,0,0,255}};
    mask.material.slots[0].baseColor[3]=.5f; mask.material.slots[0].minimumAlpha=.5f;
    run(mask,"exact alpha-factor cutoff edge kept");
    mask.material.slots[0].minimumAlpha=std::nextafter(.5f,1.f);
    run(mask,"one float step above cutoff rejects all MRT and depth writes");
    mask.material.slots[0].minimumAlpha=1.25f;
    run(mask,"raw viewer alpha cutoff above one remains fail-closed");
    std::cout<<"[PASS] Native PBR terrain raster: five detail tiers, height/paint weights, ORM/factors, normals, HDR emissive, KHR transforms, triplanar, actual sRGB formats and exact alpha/depth oracle"<<std::endl;
}

inline void runPbrTerrainMaterialPools(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=16,height=16;
    auto pbr=pbrTerrainFixture(0,true);
    pbr.texture(TerrainTextureRole::PaintMap).mips[0].bytes={{0,0,0,255}};
    for(auto& vertex:pbr.vertices) vertex.position[0]*=.5f;
    const auto aggregate=[&](const PbrTerrainFixture& fixture,bool pbrFirst=false,float legacyDepth=.6f)
    {
        auto nativePbr=fixture.capture(511); auto legacy=terrainPoolFixture(false,legacyDepth);
        auto result=pbrFirst?nativePbr:legacy;
        require(result.appendMaterialPools(pbrFirst?legacy:nativePbr)==TerrainCheck::Ready,
            "legacy/PBR terrain material pools share one owned native generation");
        nativePbr.clear(); legacy.clear();
        require(result.materialBatchCount()==2 && result.hasPbrMaterials() && result.requiresEmissive() &&
            result.draws()[0].materialBatch==0 && result.draws()[1].materialBatch==1,
            "mixed aggregate retains distinct mode/resource ownership after both producers disappear");
        return result;
    };
    auto initial=aggregate(pbr);
    const auto priorDraws=initial.draws().size(),priorBytes=initial.textureBytes();
    auto stale=pbr.capture(512);
    require(initial.appendMaterialPools(stale)==TerrainCheck::InvalidIdentity && initial.ready() &&
        initial.draws().size()==priorDraws && initial.textureBytes()==priorBytes,
        "mixed stale PBR append rejects atomically without dropping legacy or prior PBR");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    TerrainRenderer missingEmissive;
    require(missingEmissive.create(device,queue,config,initial)==E_INVALIDARG,
        "detail-zero PBR cannot silently drop its emissive attachment");
    config.emissive=true; TerrainRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,initial)),"mixed legacy/PBR native renderer creation");
    const auto run=[&](TerrainSnapshot source,const PbrTerrainFixture& expected,bool centerPbr,
        float centerDepth,bool outsideLegacy,unsigned builds)
    {
        TerrainFrameView view; view.width=width; view.height=height;
        view.matrices.assign(source.draws().size(),terrainPoolMatrices());
        require(SUCCEEDED(renderer.record(source,view)),"mixed terrain records exact mode PSOs and per-pool descriptors");
        std::array<CloudReadback,4> reads; CloudReadback depth;
        for(unsigned target=0;target<reads.size();++target)
            require(SUCCEEDED(reads[target].create(device,renderer.output(target),width,height)) &&
                SUCCEEDED(reads[target].record(renderer.readbackCommands(),renderer.output(target))),"mixed terrain four-plane readback");
        require(SUCCEEDED(depth.create(device,renderer.depthOutput(),width,height)) &&
            SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"mixed terrain depth readback");
        source.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"mixed terrain survives caller destruction until GPU retirement");
        const auto oracle=pbrTerrainOracle(expected,{{.0625f,-.0625f,centerDepth}},terrainPoolMatrices());
        for(unsigned target=0;target<reads.size();++target)
        {
            PbrVec4 center{},outside{};
            require(SUCCEEDED(reads[target].copyRgbaPixel(8,8,center)) &&
                SUCCEEDED(reads[target].copyRgbaPixel(2,8,outside)),"mixed terrain pool pixels");
            if(centerPbr) for(unsigned c=0;c<4;++c)
                require(std::fabs(center[c]-oracle.planes[target][c])<.00003f,
                    "near/equal-depth PBR uses its own color/ORM/normal/emissive material inputs");
            else if(target==0) require(center==PbrVec4{{1,0,0,0}},"later equal-depth legacy pool retains native draw order");
            if(outsideLegacy)
            {
                if(target==0) require(outside==PbrVec4{{1,0,0,0}},"outer legacy region remains visible beside nearer PBR pool");
                if(target==2) require(std::fabs(outside[3]-.34f)<.00001f,"legacy atmosphere flag remains distinct from PBR flag");
                if(target==3) require(outside==PbrVec4{{0,0,0,0}},"legacy pool emits zero emissive into shared fourth MRT");
            }
        }
        float z=0; require(SUCCEEDED(depth.copyR32fPixel(8,8,z)) && z==centerDepth,
            "mixed legacy/PBR generation has exact nearest/equal native depth");
        require(renderer.resourceBuilds()==builds && renderer.targetGenerations()==1,
            "mixed content cache checks every pool without rebuilding shared target generation");
    };
    initial.clear();
    run(aggregate(pbr),pbr,true,.4f,true,1);
    run(aggregate(pbr),pbr,true,.4f,true,1);
    auto changed=pbr; changed.material.slots[0].baseColor[0]=.4f;
    run(aggregate(changed),changed,true,.4f,true,2);
    changed.texture(TerrainTextureRole::Emissive0).mips[0].bytes[0]=192;
    run(aggregate(changed),changed,true,.4f,true,3);
    auto equal=pbr;
    for(auto& vertex:equal.vertices) { vertex.position[0]*=2; vertex.position[2]=.6f; }
    run(aggregate(equal),equal,true,.6f,false,4);
    run(aggregate(equal,true),equal,false,.6f,false,5);
    run(aggregate(pbr,true),pbr,true,.4f,true,6);
    std::cout<<"[PASS] Native mixed legacy/PBR terrain pools: owned all-region resources, depth/order, diffuse/ORM/normal/emissive, producer destruction, stale rejection and content cache refresh"<<std::endl;
}
}
