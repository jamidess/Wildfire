// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_legacy_material_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include <algorithm>
#include <array>
#include <memory>

namespace firedodo_native_test
{
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using LegacyV2=std::array<float,2>;
using LegacyV3=std::array<float,3>;
using LegacyV4=std::array<float,4>;
using LegacyJoint=std::array<float,12>;
inline LegacyV3 legacyUnit(LegacyV3 v)
{
    float length=0; for(float x:v) length+=x*x; length=std::sqrt(length);
    for(float& x:v) x/=length; return v;
}
inline LegacyV3 legacyCross(const LegacyV3& a,const LegacyV3& b)
    { return {{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}}; }
inline GrassDrawMatrices legacyMatrices()
{
    GrassDrawMatrices result;
    for(unsigned d=0;d<4;++d) result.modelViewProjection[d*5]=result.modelView[d*5]=1;
    for(unsigned d=0;d<3;++d) result.normalTransform[d*5]=1;
    return result;
}
inline LegacyJoint legacyJointIdentity() { return {{1,0,0,0,0,1,0,0,0,0,1,0}}; }
inline GrassFrameView legacyView(std::size_t draws=1)
    { GrassFrameView result; result.width=result.height=16; result.matrices.assign(draws,legacyMatrices()); return result; }
inline TerrainPipelineConfig legacyConfig(CloudTargetLayout layout=CloudTargetLayout::FloatDiagnostic)
    { TerrainPipelineConfig result; result.layout=layout; result.emissive=true; return result; }
struct LegacyFixture
{
    std::array<LegacyMaterialVertex,4> vertices;
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,3> textures;
    LegacyMaterialMaterial material;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    LegacyMaterialDrawSource source(Id id=3201,bool skinned=false) const
    {
        LegacyMaterialDrawSource result; result.resource=id; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size();
        result.material=material; result.textureMatrix=animation; result.skinned=skinned;
        for(unsigned role=0;role<3;++role) result.textures[role]=&textures[role];
        return result;
    }
    LegacyMaterialSnapshot capture(Id frame=3101,bool skinned=false) const
    {
        auto draw=source(3201,skinned); LegacyMaterialSnapshot packet;
        require(packet.capture({frame,1,3301,1},&draw,1)==GrassCheck::Ready,"legacy owned fixture capture");
        return packet;
    }
};
inline LegacyFixture legacyFixture()
{
    LegacyFixture result;
    const std::array<LegacyV3,4> positions{{{{-1,-1,.4f}},{{-1,1,.4f}},{{1,-1,.4f}},{{1,1,.4f}}}};
    const std::array<LegacyV2,4> uv{{{{0,0}},{{0,1}},{{1,0}},{{1,1}}}};
    for(unsigned n=0;n<4;++n)
    {
        auto& v=result.vertices[n]; v.position=positions[n]; v.normal={{.1f,.15f,.98f}};
        v.tangent={{.95f,-.2f,.05f,n==1?-1.f:1.f}};
        v.color={{153,204,89,0}}; // Texture-only mask must retain zero-vertex-alpha faces.
        v.uv[0]=uv[n]; v.uv[1]={{.13f+.63f*uv[n][0],-.17f+.79f*uv[n][1]}};
        v.uv[2]={{.21f+.49f*uv[n][1],.07f+.67f*uv[n][0]}};
        v.weights={{.25f,1.5f,109,900}};
    }
    for(unsigned role=0;role<3;++role)
    {
        auto& t=result.textures[role]; t.resource=3401+role; t.role=SkyTextureRole::Environment;
        t.format=SkyTextureFormat::LinearRGBA8; t.filter=SkyTextureFilter::Point;
        t.u=t.v=SkyTextureWrap::Repeat; SkyTextureMip mip; mip.width=mip.height=4; mip.bytes.resize(64);
        for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x)
        {
            const std::array<std::uint8_t,4> values=role==1?
                std::array<std::uint8_t,4>{{static_cast<std::uint8_t>(134+13*x),static_cast<std::uint8_t>(84+21*y),235,static_cast<std::uint8_t>(73+19*x+23*y)}}:
                std::array<std::uint8_t,4>{{static_cast<std::uint8_t>(32+35*x+17*role),static_cast<std::uint8_t>(40+39*y+7*role),
                    static_cast<std::uint8_t>(61+17*x+11*y+9*role),static_cast<std::uint8_t>(32+55*x+15*y)}};
            std::copy(values.begin(),values.end(),mip.bytes.begin()+(y*4+x)*4);
        }
        t.mips.push_back(std::move(mip)); t.revision=skyTextureContentRevision(t);
    }
    result.material.hasNormalMap=result.material.hasSpecularMap=true;
    result.material.specularColor={{.7f,.4f,.9f,.68f}};
    result.material.envIntensity=.37f; result.material.emissiveBrightness=.23f;
    result.material.minimumAlpha=.43f;
    return result;
}
inline LegacyV4 legacyMultiply(const std::array<float,16>& matrix,const LegacyV4& value)
{
    LegacyV4 result{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r]+=matrix[r*4+c]*value[c];
    return result;
}
struct LegacyVertexOracle
{
    std::array<LegacyV4,4> clips{};
    std::array<LegacyV3,4> normals{},tangents{};
    LegacyV3 normal{},tangent{};
};
// Independent objectSkinV and materialV transcription. Matrix association and
// transformed endpoints are observable, especially at large region origins.
inline LegacyVertexOracle legacyVertexOracle(const LegacyFixture& fixture,const GrassDrawMatrices& matrix,bool skinned)
{
    LegacyVertexOracle result;
    std::array<float,16> affine=matrix.modelView;
    if(skinned)
    {
        LegacyJoint weighted{}; float total=0;
        for(float packed:fixture.vertices[0].weights) total+=packed-std::floor(packed);
        for(float packed:fixture.vertices[0].weights)
        {
            const float influence=(packed-std::floor(packed))/total;
            if(influence==0) continue;
            const auto joint=static_cast<std::size_t>(std::max(0.f,std::min(109.f,std::floor(packed))));
            require(joint<matrix.skin.joints.size(),"legacy oracle weighted joint exists");
            for(unsigned c=0;c<12;++c) weighted[c]+=matrix.skin.joints[joint][c]*influence;
        }
        const std::array<float,16> skin{{weighted[0],weighted[1],weighted[2],weighted[3],weighted[4],weighted[5],weighted[6],weighted[7],
            weighted[8],weighted[9],weighted[10],weighted[11],0,0,0,1}};
        affine={}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) for(unsigned k=0;k<4;++k)
            affine[r*4+c]+=matrix.modelView[r*4+k]*skin[k*4+c];
    }
    for(unsigned n=0;n<4;++n)
    {
        const auto& p=fixture.vertices[n].position;
        const auto eye=skinned?legacyMultiply(affine,{{p[0],p[1],p[2],1}}):LegacyV4{{p[0],p[1],p[2],1}};
        result.clips[n]=legacyMultiply(matrix.modelViewProjection,eye);
        require(result.clips[n][3]==1,"legacy oracle fixtures use affine projection");
    }
    const auto transform=[&](LegacyV3 v,unsigned vertex)
    {
        LegacyV3 out{};
        if(skinned)
        {
            const auto& p=fixture.vertices[vertex].position;
            const auto origin=legacyMultiply(affine,{{p[0],p[1],p[2],1}});
            const auto endpoint=legacyMultiply(affine,{{p[0]+v[0],p[1]+v[1],p[2]+v[2],1}});
            for(unsigned c=0;c<3;++c) out[c]=endpoint[c]-origin[c];
        }
        else for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) out[r]+=matrix.normalTransform[r*4+c]*v[c];
        return legacyUnit(out);
    };
    for(unsigned vertex=0;vertex<4;++vertex)
    {
        result.normals[vertex]=transform(fixture.vertices[vertex].normal,vertex);
        result.tangents[vertex]=transform({{fixture.vertices[vertex].tangent[0],fixture.vertices[vertex].tangent[1],
            fixture.vertices[vertex].tangent[2]}},vertex);
    }
    result.normal=result.normals[0]; result.tangent=result.tangents[0];
    return result;
}
inline std::pair<LegacyV2,float> legacyPixelCoordinates(const LegacyVertexOracle& oracle,unsigned x,unsigned y)
{
    const auto& a=oracle.clips[0]; const auto& b=oracle.clips[2]; const auto& c=oracle.clips[1];
    const float px=(x+.5f)/8-1,py=1-(y+.5f)/8;
    const float bx=b[0]-a[0],by=b[1]-a[1],cx=c[0]-a[0],cy=c[1]-a[1];
    const float det=bx*cy-by*cx;
    const float u=((px-a[0])*cy-(py-a[1])*cx)/det,v=(bx*(py-a[1])-by*(px-a[0]))/det;
    require(u>0 && u<1 && v>0 && v<1,"legacy oracle pixel inside quad");
    return {{{u,v}},a[2]+u*(b[2]-a[2])+v*(c[2]-a[2])};
}
inline LegacyV2 legacyRoleUv(const LegacyFixture& fixture,unsigned role,LegacyV2 uv)
{
    const auto& a=fixture.vertices[0].uv[role]; const auto& b=fixture.vertices[2].uv[role]; const auto& c=fixture.vertices[1].uv[role];
    const float u=a[0]+uv[0]*(b[0]-a[0])+uv[1]*(c[0]-a[0]),v=a[1]+uv[0]*(b[1]-a[1])+uv[1]*(c[1]-a[1]);
    const auto& m=fixture.animation; return {{m[0]*u+m[1]*v+m[3],m[4]*u+m[5]*v+m[7]}};
}
inline LegacyV4 legacySample(const SkyTextureSnapshot& texture,LegacyV2 uv,float lod=0)
{
    const auto wrap=[](int value,unsigned size,SkyTextureWrap mode)
    {
        const int s=static_cast<int>(size);
        if(mode==SkyTextureWrap::Clamp) return std::max(0,std::min(s-1,value));
        if(mode==SkyTextureWrap::Mirror) { int m=value%(2*s); if(m<0) m+=2*s; return m<s?m:2*s-1-m; }
        return ((value%s)+s)%s;
    };
    const auto sampleMip=[&](unsigned level)
    {
        const auto& mip=texture.mips[level];
        const auto texel=[&](int x,int y)
        {
            const auto pixel=wrap(y,mip.height,texture.v)*mip.width+wrap(x,mip.width,texture.u);
            LegacyV4 out{};
            for(unsigned c=0;c<4;++c)
                if(texture.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(&out[c],mip.bytes.data()+pixel*16+c*4,4);
                else out[c]=mip.bytes[pixel*4+c]/255.f;
            if(texture.format==SkyTextureFormat::SRGBA8)
                for(unsigned c=0;c<3;++c) out[c]=out[c]<=.04045f?out[c]/12.92f:std::pow((out[c]+.055f)/1.055f,2.4f);
            return out;
        };
        if(texture.filter==SkyTextureFilter::Point)
            return texel(static_cast<int>(std::floor(uv[0]*mip.width)),static_cast<int>(std::floor(uv[1]*mip.height)));
        const float x=uv[0]*mip.width-.5f,y=uv[1]*mip.height-.5f;
        const auto ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
        const float fx=x-ix,fy=y-iy;
        const auto a=texel(ix,iy),b=texel(ix+1,iy),c=texel(ix,iy+1),d=texel(ix+1,iy+1); LegacyV4 out{};
        for(unsigned channel=0;channel<4;++channel)
            out[channel]=((1-fx)*a[channel]+fx*b[channel])*(1-fy)+((1-fx)*c[channel]+fx*d[channel])*fy;
        return out;
    };
    if(texture.filter!=SkyTextureFilter::Trilinear) return sampleMip(0);
    const float bounded=std::max(0.f,std::min(lod,static_cast<float>(texture.mips.size()-1)));
    const auto low=static_cast<unsigned>(std::floor(bounded)),high=static_cast<unsigned>(std::ceil(bounded));
    const float blend=bounded-low; const auto a=sampleMip(low),b=sampleMip(high); LegacyV4 out{};
    for(unsigned c=0;c<4;++c) out[c]=a[c]*(1-blend)+b[c]*blend;
    return out;
}
struct LegacyOracle { std::array<LegacyV4,4> planes{}; bool discarded=false; };
// Independent class3/deferred/materialF.glsl G-buffer equations. Texture and
// vertex alpha deliberately differ. Legacy RGB remains encoded until lighting.
inline LegacyOracle legacyOracle(const LegacyFixture& f,const LegacyVertexOracle& vertex,LegacyV2 uv,float sign=-1,float lod=0)
{
    const auto sample=[&](unsigned role)
    {
        const auto raw=legacySample(f.textures[role],legacyRoleUv(f,role,uv),lod); LegacyV4 out{};
        for(unsigned c=0;c<4;++c) { const auto selector=f.material.textureSwizzles[role][c];
            out[c]=selector==0?0.f:(selector==1?1.f:raw[selector-6403]); }
        return out;
    };
    const auto diffuse=sample(0),normal=sample(1),specular=sample(2); LegacyOracle result;
    result.discarded=f.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask && diffuse[3]<f.material.minimumAlpha-1.f/512;
    const float emissive=f.material.alphaMode==LegacyMaterialAlphaMode::Emissive?
        std::max(diffuse[3],f.material.emissiveBrightness):f.material.emissiveBrightness;
    const std::array<unsigned,3> corners=uv[0]+uv[1]<=1?std::array<unsigned,3>{{0,2,1}}:std::array<unsigned,3>{{2,3,1}};
    const std::array<float,3> weights=uv[0]+uv[1]<=1?std::array<float,3>{{1-uv[0]-uv[1],uv[0],uv[1]}}:
        std::array<float,3>{{1-uv[1],uv[0]+uv[1]-1,1-uv[0]}};
    LegacyV3 interpolatedN{},interpolatedT{};
    for(unsigned corner=0;corner<3;++corner) for(unsigned c=0;c<3;++c)
    {
        interpolatedN[c]+=weights[corner]*vertex.normals[corners[corner]][c];
        interpolatedT[c]+=weights[corner]*vertex.tangents[corners[corner]][c];
    }
    float gloss=f.material.specularColor[3]; LegacyV3 n=legacyUnit(interpolatedN);
    if(f.material.hasNormalMap)
    {
        auto b=legacyCross(interpolatedN,interpolatedT); for(float& x:b) x*=sign;
        for(unsigned c=0;c<3;++c) n[c]=(2*normal[0]-1)*interpolatedT[c]+(2*normal[1]-1)*b[c]+(2*normal[2]-1)*interpolatedN[c];
        n=legacyUnit(n); gloss*=normal[3];
    }
    for(unsigned c=0;c<3;++c)
    {
        result.planes[0][c]=std::max(0.f,diffuse[c]*f.vertices[0].color[c]/255.f);
        result.planes[1][c]=std::max(0.f,f.material.specularColor[c]*(f.material.hasSpecularMap?specular[c]:1.f));
    }
    result.planes[0][3]=std::max(0.f,emissive); result.planes[1][3]=std::max(0.f,gloss);
    const float k=std::sqrt(8*n[2]+8);
    result.planes[2]={{n[0]/k+.5f,n[1]/k+.5f,f.material.envIntensity*(f.material.hasSpecularMap?specular[3]:1.f),.34f}};
    return result;
}
struct LegacyReads
{
    std::array<CloudReadback,4> planes; CloudReadback depth;
    void record(ID3D12Device* device,LegacyMaterialRenderer& renderer,unsigned width=16,unsigned height=16)
    {
        for(unsigned n=0;n<4;++n) require(SUCCEEDED(planes[n].create(device,renderer.output(n),width,height)) &&
            SUCCEEDED(planes[n].record(renderer.readbackCommands(),renderer.output(n))),"legacy owned MRT readback");
        require(SUCCEEDED(depth.create(device,renderer.depthOutput(),width,height)) &&
            SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"legacy owned depth readback");
    }
    void compare(const LegacyOracle& expected,unsigned x,unsigned y,float z,CloudTargetLayout layout,const char* label)
    {
        for(unsigned p=0;p<4;++p)
        {
            LegacyV4 actual{}; require(SUCCEEDED(planes[p].copyRgbaPixel(x,y,actual)),"legacy MRT pixel");
            for(unsigned c=0;c<4;++c)
            {
                float value=expected.discarded?0:expected.planes[p][c];
                if(layout==CloudTargetLayout::ViewerHDR && p<2) value=std::round(std::max(0.f,std::min(value,1.f))*255)/255.f;
                const float epsilon=layout==CloudTargetLayout::ViewerHDR?(p<2?.0041f:(p==2?.00006f:.002f)):.0012f;
                if(std::fabs(actual[c]-value)>=epsilon) std::cerr<<label<<" p="<<p<<" c="<<c<<" pixel="<<x<<","<<y<<" actual="<<actual[c]<<" expected="<<value<<std::endl;
                require(std::isfinite(actual[c]) && std::fabs(actual[c]-value)<epsilon,"legacy MRT independent GLSL oracle");
            }
        }
        float actual=0; require(SUCCEEDED(depth.copyR32fPixel(x,y,actual)),"legacy depth pixel");
        const float expectedDepth=expected.discarded?1:z;
        if(std::fabs(actual-expectedDepth)>=.00002f) std::cerr<<label<<" depth="<<actual<<" expected="<<expectedDepth<<std::endl;
        require(std::fabs(actual-expectedDepth)<.00002f,"legacy native depth agrees with independent raster oracle");
    }
};
inline GrassDrawMatrices legacyRiggedMatrices()
{
    auto m=legacyMatrices(); m.modelView={{.91f,.07f,.04f,.015f,-.04f,.95f,.06f,-.025f,.05f,-.03f,.84f,.045f,0,0,0,1}};
    m.normalTransform={{4,0,0,0,0,.02f,0,0,0,0,.1f,0}};
    m.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,.9f,.025f,0,0,0,1}};
    m.skin.joints={{{.86f,.06f,.11f,-.03f,-.05f,.84f,.04f,.02f,.07f,-.035f,1.03f,.015f}},
        {{.91f,-.025f,-.075f,.04f,.03f,.88f,.08f,-.015f,-.04f,.025f,.96f,-.025f}}};
    return m;
}
inline void runLegacyMaterialValidation(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=legacyFixture(); auto source=fixture.source(); LegacyMaterialSnapshot packet; GrassCaptureDiagnostic diagnostic;
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Ready,"legacy strict valid packet");
    for(unsigned role=0;role<3;++role)
    {
        source=fixture.source(); source.textures[role]=nullptr;
        require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Missing && !packet.ready(),"legacy missing role texture rejects atomically");
        fixture=legacyFixture(); fixture.vertices[1].uv[role][0]=std::numeric_limits<float>::quiet_NaN(); source=fixture.source();
        require(packet.capture({3101,1,3301,1},&source,1,&diagnostic)==GrassCheck::InvalidData && !packet.ready(),"legacy referenced role UV nonfinite rejects strictly");
        fixture=legacyFixture(); fixture.textures[role].format=static_cast<SkyTextureFormat>(99); source=fixture.source();
        require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Unsupported && !packet.ready(),"legacy unsupported effective role format rejected");
        fixture=legacyFixture();
    }
    for(unsigned attribute=0;attribute<6;++attribute)
    {
        fixture=legacyFixture(); source=fixture.source(); const float nan=std::numeric_limits<float>::quiet_NaN();
        if(attribute==0) fixture.vertices[0].position[0]=nan;
        if(attribute==1) fixture.vertices[0].normal[0]=nan;
        if(attribute==2) fixture.vertices[0].tangent[0]=nan;
        if(attribute==3) source.material.specularColor[2]=nan;
        if(attribute==4) source.material.envIntensity=nan;
        if(attribute==5) source.textureMatrix[0]=nan;
        require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),"legacy nonfinite geometry/material/matrix rejects atomically");
    }
    fixture=legacyFixture(); source=fixture.source(); source.material.alphaMode=static_cast<LegacyMaterialAlphaMode>(99);
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Unsupported,"legacy unknown alpha variant rejected");
    source=fixture.source(); fixture.indices[0]=99;
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::InvalidData,"legacy bad index rejected");
    fixture=legacyFixture(); packet=fixture.capture(); LegacyMaterialRenderer renderer;
    auto config=legacyConfig(); config.emissive=false;
    require(renderer.create(device,queue,config,packet)==E_INVALIDARG,"legacy exact four attachments required");
    require(SUCCEEDED(renderer.create(device,queue,legacyConfig(),packet)),"legacy strict renderer create");
    auto view=legacyView(); view.matrices.clear(); require(renderer.record(packet,view)==E_INVALIDARG,"legacy matrices count exact");
    view=legacyView(); view.matrices[0].skin.joints={legacyJointIdentity()};
    require(renderer.record(packet,view)==E_INVALIDARG,"legacy static draw refuses rigged palette");
    packet=fixture.capture(3101,true); view=legacyView(); require(renderer.record(packet,view)==E_INVALIDARG,"legacy rigged draw refuses no palette");
    view.matrices[0].skin.joints={legacyJointIdentity()}; require(renderer.record(packet,view)==E_INVALIDARG,"legacy weighted joint absent rejected");
    view.matrices[0]=legacyRiggedMatrices(); view.matrices[0].skin.joints[0][1]=std::numeric_limits<float>::infinity();
    require(renderer.record(packet,view)==E_INVALIDARG,"legacy nonfinite pose rejected");
    fixture.vertices[0].weights={{0,1,2,109}}; source=fixture.source(3201,true);
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::InvalidData,"legacy rigged zero influence sum rejected");
    std::cout<<"[PASS] Legacy material strict validation: owned roles, used UV/frames, encoded texture ABI, finite factors, indexed geometry and static/rigged palettes"<<std::endl;
}
inline void runLegacyMaterialRecovery()
{
    const float nan=std::numeric_limits<float>::quiet_NaN();
    auto fixture=legacyFixture();
    std::vector<LegacyMaterialVertex> vertices(fixture.vertices.begin(),fixture.vertices.end());
    const std::vector<std::uint32_t> indices(fixture.indices.begin(),fixture.indices.end());
    vertices[0].uv[0][0]=nan; vertices[1].uv[1][1]=nan;
    for(auto& vertex:vertices) vertex.uv[2]={{nan,nan}};
    const auto before=vertices; LegacyMaterialUVRecoveryStats recovery; GrassCaptureDiagnostic diagnostic;
    require(recoverLegacyMaterialInvalidUVs(vertices,indices,fixture.material,&recovery,&diagnostic)==GrassCheck::Ready,
        "legacy explicit UV recovery runs before strict capture");
    auto expected=before;
    expected[0].uv[0][0]=.5f;
    expected[1].uv[1][1]=static_cast<float>((static_cast<double>(before[0].uv[1][1])+
        2*static_cast<double>(before[2].uv[1][1])+static_cast<double>(before[3].uv[1][1]))/4);
    for(auto& vertex:expected) vertex.uv[2]={{0,0}};
    require(std::memcmp(vertices.data(),expected.data(),vertices.size()*sizeof(LegacyMaterialVertex))==0 &&
        recovery.repairedVertices==4 && recovery.repairedComponents==10 && recovery.neighborComponents==2 &&
        recovery.zeroFallbackComponents==8 && recovery.roles[0].repairedComponents==1 &&
        recovery.roles[1].repairedComponents==1 && recovery.roles[2].zeroFallbackComponents==8,
        "legacy UV repair uses original incident neighbors independently by role, then explicit zero; all other bytes exact");
    vertices=before; auto disabled=fixture.material; disabled.hasNormalMap=disabled.hasSpecularMap=false;
    require(recoverLegacyMaterialInvalidUVs(vertices,indices,disabled,&recovery)==GrassCheck::Ready &&
        recovery.repairedComponents==1 && recovery.roles[1].repairedComponents==0 && recovery.roles[2].repairedComponents==0,
        "legacy inactive UV sets are never repaired or inspected");
    auto inactiveExpected=before; inactiveExpected[0].uv[0][0]=.5f;
    require(std::memcmp(vertices.data(),inactiveExpected.data(),vertices.size()*sizeof(LegacyMaterialVertex))==0,
        "legacy unused UV NaNs remain byte-exact after active diffuse repair");
    vertices=before; const auto bad=vertices;
    require(recoverLegacyMaterialInvalidUVs(vertices,{0,2,99},fixture.material,&recovery)==GrassCheck::InvalidData &&
        std::memcmp(vertices.data(),bad.data(),vertices.size()*sizeof(LegacyMaterialVertex))==0,
        "legacy late-role repair cannot commit when topology invalid");
    vertices=before; vertices[2].position[0]=nan; const auto badPosition=vertices;
    require(recoverLegacyMaterialInvalidUVs(vertices,indices,fixture.material)==GrassCheck::InvalidData &&
        std::memcmp(vertices.data(),badPosition.data(),vertices.size()*sizeof(LegacyMaterialVertex))==0,
        "legacy UV repair rejects positions without any partial role mutation");

    auto source=fixture.source(); source.material=disabled;
    fixture.vertices[0].uv[1]={{nan,nan}}; fixture.vertices[0].uv[2]={{nan,nan}}; fixture.vertices[0].tangent={{nan,nan,nan,nan}};
    fixture.vertices[0].weights={{nan,nan,nan,nan}}; LegacyMaterialSnapshot packet;
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Ready,
        "legacy static shader admits undefined attributes that its active permutation never reads");
    source.material.hasNormalMap=true;
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),
        "enabling role makes its previously unused nonfinite attributes strict again");

    fixture=legacyFixture(); vertices.assign(fixture.vertices.begin(),fixture.vertices.end());
    LegacyMaterialVertex unused; unused.position={{nan,nan,nan}}; unused.normal={{0,0,0}};
    vertices.insert(vertices.begin()+2,unused);
    const std::vector<std::uint32_t> broadIndices{0,3,1,3,4,1};
    source=fixture.source(); source.vertices=vertices.data(); source.vertexCount=vertices.size();
    source.indices=broadIndices.data(); source.indexCount=broadIndices.size();
    const auto producer=vertices;
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Ready && packet.vertices().size()==4 &&
        packet.indices()==std::vector<std::uint32_t>({0,1,2,1,3,2}) &&
        std::memcmp(&packet.vertices()[2],&fixture.vertices[1],sizeof(LegacyMaterialVertex))==0 &&
        std::memcmp(vertices.data(),producer.data(),vertices.size()*sizeof(LegacyMaterialVertex))==0,
        "legacy snapshot compacts unreferenced poisoned range, preserves GL last corner and leaves caller storage untouched");
    source=fixture.source(); source.vertexCount=LegacyMaterialSnapshot::maxVertices+1;
    require(packet.capture({3101,1,3301,1},&source,1)==GrassCheck::Limit && !packet.ready(),"legacy range limit rejects before reading caller storage");
    source=fixture.source();
    require(packet.capture({3101,1,3301,1},&source,LegacyMaterialSnapshot::maxDraws+1)==GrassCheck::Limit && !packet.ready(),
        "legacy draw limit rejects before reading past caller array");
    std::cout<<"[PASS] Legacy material recovery/compaction: per-role original-neighbor UV policy, inactive attribute preservation, atomic failures, unreferenced poisoned holes and caller/last-corner ownership"<<std::endl;
}
inline void runLegacyMaterialRaster(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto run=[&](const LegacyFixture& fixture,const GrassDrawMatrices& matrix,bool skinned,CloudTargetLayout layout,const char* label)
    {
        auto packet=fixture.capture(3101,skinned); LegacyMaterialRenderer renderer; auto view=legacyView(); view.matrices[0]=matrix;
        std::string diagnostic;
        HRESULT hr=renderer.create(device,queue,legacyConfig(layout),packet,&diagnostic);
        if(FAILED(hr)) std::cerr<<"legacy pipeline: "<<diagnostic<<" hr="<<std::hex<<hr<<std::dec<<std::endl;
        require(SUCCEEDED(hr) && SUCCEEDED(renderer.record(packet,view)),"legacy scalar raster record");
        LegacyReads reads; reads.record(device,renderer); packet.clear(); view={};
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"legacy scalar raster retires owned inputs");
        const auto vertex=legacyVertexOracle(fixture,matrix,skinned);
        for(const auto pixel:{std::array<unsigned,2>{{4,8}},std::array<unsigned,2>{{6,7}},std::array<unsigned,2>{{9,10}},std::array<unsigned,2>{{12,8}}})
        {
            const auto sample=legacyPixelCoordinates(vertex,pixel[0],pixel[1]);
            reads.compare(legacyOracle(fixture,vertex,sample.first),pixel[0],pixel[1],sample.second,layout,label);
        }
    };
    for(bool skinned:{false,true}) for(unsigned maps=0;maps<4;++maps)
        for(const auto mode:{LegacyMaterialAlphaMode::Opaque,LegacyMaterialAlphaMode::AlphaMask,LegacyMaterialAlphaMode::Emissive})
    {
        auto fixture=legacyFixture(); fixture.material.hasNormalMap=(maps&1)!=0; fixture.material.hasSpecularMap=(maps&2)!=0;
        fixture.material.alphaMode=mode; fixture.animation={{.83f,-.11f,0,.055f,.12f,1.03f,0,-.075f,0,0,1,0,0,0,0,1}};
        run(fixture,skinned?legacyRiggedMatrices():legacyMatrices(),skinned,CloudTargetLayout::FloatDiagnostic,"24 static/rigged material permutations");
    }
    auto fullbright=legacyFixture(); fullbright.material.emissiveBrightness=1;
    run(fullbright,legacyMatrices(),false,CloudTargetLayout::ViewerHDR,"legacy fullbright exact HDR encoding");
    auto swizzle=legacyFixture(); swizzle.material.textureSwizzles[0]={{6405,6404,6403,1}};
    swizzle.material.textureSwizzles[1]={{6404,6403,1,6406}};
    swizzle.material.textureSwizzles[2]={{1,6405,0,6404}};
    run(swizzle,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"legacy effective role swizzles and zero/one");
    for(unsigned role=0;role<3;++role)
    {
        auto effective=legacyFixture(); effective.textures[role].format=SkyTextureFormat::SRGBA8;
        run(effective,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"actual effective per-role sRGB interpretation");
    }
    auto hdr=legacyFixture(); const LegacyV4 value{{1.5f,-.2f,.8f,.67f}};
    hdr.textures[2].format=SkyTextureFormat::LinearRGBA32F;
    hdr.textures[2].mips[0]={1,1,std::vector<std::uint8_t>(16)};
    std::memcpy(hdr.textures[2].mips[0].bytes.data(),value.data(),16);
    run(hdr,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"effective float specular HDR and negative output clamp");
    auto varying=legacyFixture();
    varying.vertices[1].normal={{.8f,.15f,.4f}}; varying.vertices[2].normal={{-.3f,.7f,.6f}};
    varying.vertices[3].normal={{.4f,-.3f,.8f}};
    varying.vertices[1].tangent={{.4f,.9f,-.15f,-1}}; varying.vertices[2].tangent={{.7f,-.5f,.3f,1}};
    run(varying,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"legacy uses interpolated TBN without premature PS normalization");
    varying.material.hasNormalMap=false;
    run(varying,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"legacy no-normal-map normalizes interpolated surface normal");
    auto equality=legacyFixture(); equality.material.alphaMode=LegacyMaterialAlphaMode::AlphaMask;
    for(auto& byte:equality.textures[0].mips[0].bytes) byte=128;
    const float alpha=128.f/255; equality.material.minimumAlpha=alpha+1.f/512;
    run(equality,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"legacy biased alpha comparison equality retained");
    equality.material.minimumAlpha=std::nextafter(equality.material.minimumAlpha,1.f);
    run(equality,legacyMatrices(),false,CloudTargetLayout::FloatDiagnostic,"legacy biased alpha next representable threshold discards");
    auto cancellation=legacyMatrices(); auto joint=legacyJointIdentity(); constexpr float origin=16777216.f;
    joint[3]=joint[7]=joint[11]=origin; cancellation.modelView[3]=cancellation.modelView[7]=cancellation.modelView[11]=-origin;
    cancellation.skin.joints={joint,joint};
    run(legacyFixture(),cancellation,true,CloudTargetLayout::FloatDiagnostic,"legacy matrix-first large-origin skin association");
    std::cout<<"[PASS] Legacy material raster: 24 static/rigged variants, independent scalar three-UV/shared-animation and four-MRT/depth oracle, raw RGB, gloss/env alpha, texture-only biased mask, emissive/fullbright, swizzles and GL last corner"<<std::endl;
}
inline LegacyMaterialSnapshot legacyPair(const LegacyFixture& a,const LegacyFixture& b,bool secondSkinned=false)
{
    const std::array<LegacyMaterialDrawSource,2> draws{{a.source(3201),b.source(3202,secondSkinned)}};
    LegacyMaterialSnapshot packet;
    require(packet.capture({3101,1,3301,1},draws.data(),draws.size())==GrassCheck::Ready,"legacy ordered pair capture"); return packet;
}
inline void runLegacyMaterialCacheAndPose(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto first=legacyFixture(),second=legacyFixture(); second.material.specularColor[0]=.19f;
    auto packet=legacyPair(first,second); LegacyMaterialRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,legacyConfig(),packet)),"legacy cache renderer");
    const auto run=[&](LegacyMaterialSnapshot input,const LegacyFixture& expected,const GrassFrameView& view,unsigned builds,float z,const char* label)
    {
        require(SUCCEEDED(renderer.record(input,view)),"legacy cached record"); LegacyReads reads; reads.record(device,renderer); input.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"legacy cached retirement");
        require(renderer.resourceBuilds()==builds,"legacy content cache generation");
        reads.compare(legacyOracle(expected,legacyVertexOracle(expected,legacyMatrices(),false),{{.53125f,.46875f}}),8,8,z,
            CloudTargetLayout::FloatDiagnostic,label);
    };
    auto view=legacyView(2); run(packet,second,view,1,.4f,"equal depth last material wins"); run(packet,second,view,1,.4f,"equal source reused");
    // Keep the texture's declared revision unchanged on purpose.
    second.textures[0].mips[0].bytes[(1*4+2)*4]=245;
    run(legacyPair(first,second),second,view,2,.4f,"same-id/revision pixel mutation rebuilds");
    second.material.envIntensity=.81f; run(legacyPair(first,second),second,view,3,.4f,"material content mutation rebuilds");
    second.animation[3]=.13f; run(legacyPair(first,second),second,view,4,.4f,"texture matrix content mutation rebuilds");
    view.matrices[1].modelViewProjection[11]=.2f; run(legacyPair(first,second),first,view,4,.4f,"farther geometry preserves first material");
    view.matrices[1].modelViewProjection[11]=-.1f; run(legacyPair(first,second),second,view,4,.3f,"nearer geometry overwrites");
    packet=legacyPair(first,second,true); view=legacyView(2); view.matrices[1].skin.joints={legacyJointIdentity(),legacyJointIdentity()};
    run(packet,second,view,5,.4f,"mixed static and rigged per-draw shader branch");
    for(auto& joint:view.matrices[1].skin.joints) joint[11]=-.2f;
    run(packet,second,view,5,.2f,"pose-only upload reuses immutable geometry/material resources");
    std::cout<<"[PASS] Legacy material cache/depth/pose: equal-depth order, same-id pixel and factor/animation invalidation, per-draw static/rigged branch, pose-only reuse and nearer/farther ownership"<<std::endl;
}
inline void runLegacyMaterialLifetime(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=std::make_unique<LegacyFixture>(legacyFixture()); const auto expected=*fixture; auto packet=fixture->capture();
    LegacyMaterialRenderer renderer; require(SUCCEEDED(renderer.create(device,queue,legacyConfig(),packet)) &&
        SUCCEEDED(renderer.record(packet,legacyView())),"legacy lifetime record");
    auto mutation=expected; mutation.material.envIntensity=.8f;
    require(renderer.record(mutation.capture(3103),legacyView())==E_UNEXPECTED && renderer.resourceBuilds()==1,
        "legacy unsubmitted command list refuses replacement before authoritative fence validation");
    TerrainOutputSnapshot owned; require(SUCCEEDED(renderer.snapshot(owned)) && owned.ready() && owned.count()==5,
        "legacy output deep snapshot owns four MRT and depth");
    LegacyReads reads; reads.record(device,renderer); packet.clear(); fixture.reset();
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"legacy queue gate");
    require(SUCCEEDED(queue->Wait(gate.Get(),1)) && SUCCEEDED(renderer.submit()),"legacy submit behind real unsignalled gate");
    require(renderer.ready()==E_PENDING && renderer.record(mutation.capture(3103),legacyView())==E_PENDING && renderer.resourceBuilds()==1,
        "legacy pending GPU work prevents resource/constant/pose overwrite");
    require(SUCCEEDED(gate->Signal(1)) && SUCCEEDED(renderer.wait(30000)),"legacy gated producer retirement");
    reads.compare(legacyOracle(expected,legacyVertexOracle(expected,legacyMatrices(),false),{{.53125f,.46875f}}),8,8,.4f,
        CloudTargetLayout::FloatDiagnostic,"caller destroyed before GPU execution");
    require(SUCCEEDED(renderer.record(mutation.capture(3103),legacyView())) && SUCCEEDED(renderer.submit()) &&
        SUCCEEDED(renderer.wait(30000)),"legacy new producer generation after retirement");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),"legacy delayed consumer commands");
    CloudReadback retained;
    require(SUCCEEDED(retained.create(device,owned.resource(2),16,16)) && SUCCEEDED(retained.record(list.Get(),owned.resource(2))) &&
        SUCCEEDED(list->Close()),"legacy delayed consumer reads old normal/environment generation");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists); Com<ID3D12Fence> fence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"legacy consumer fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"legacy consumer event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
        WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"legacy delayed consumer retirement"); CloseHandle(event);
    LegacyV4 actual{}; require(SUCCEEDED(retained.copyRgbaPixel(8,8,actual)),"legacy retained snapshot pixel");
    const auto oracle=legacyOracle(expected,legacyVertexOracle(expected,legacyMatrices(),false),{{.53125f,.46875f}});
    for(unsigned c=0;c<4;++c) require(std::fabs(actual[c]-oracle.planes[2][c])<.0001f,"legacy old snapshot survives producer overwrite");
    std::cout<<"[PASS] Legacy material lifetime: destroyed caller, unsubmitted refusal, real gated GPU fence, blocked mutation and delayed consumer of retained prior generation"<<std::endl;
}
inline void runLegacyMaterialSharedLimit(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=legacyFixture(); std::vector<LegacyMaterialDrawSource> draws(LegacyMaterialSnapshot::maxDraws);
    for(std::size_t n=0;n<draws.size();++n) draws[n]=fixture.source(3501+n);
    fixture.material.envIntensity=.61f; draws.back().material=fixture.material; LegacyMaterialSnapshot packet;
    require(packet.capture({3101,1,3301,1},draws.data(),draws.size())==GrassCheck::Ready && packet.textures().size()==3,
        "legacy maximum draw count owns three shared role textures once");
    LegacyMaterialRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,legacyConfig(),packet)) && SUCCEEDED(renderer.record(packet,legacyView(draws.size()))),
        "legacy shared samplers stay within 2048-entry D3D12 sampler heap");
    LegacyReads reads; reads.record(device,renderer); packet.clear(); draws.clear();
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"legacy maximum draw raster retirement");
    reads.compare(legacyOracle(fixture,legacyVertexOracle(fixture,legacyMatrices(),false),{{.53125f,.46875f}}),8,8,.4f,
        CloudTargetLayout::FloatDiagnostic,"maximum shared material last draw");
    std::cout<<"[PASS] Legacy material 4096-draw limit: deep-owned shared three-texture material and bounded sampler heap"<<std::endl;
}
}
