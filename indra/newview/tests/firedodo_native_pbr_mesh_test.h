// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_pbr_mesh_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_grass_renderer.h"
#include <algorithm>
#include <array>
#include <memory>

namespace firedodo_native_test
{
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using MeshV2=std::array<float,2>;
using MeshV3=std::array<float,3>;
using MeshV4=std::array<float,4>;
inline MeshV3 meshUnit(MeshV3 value)
{
    float length=0; for(float x:value) length+=x*x; length=std::sqrt(length);
    for(float& x:value) x/=length; return value;
}
inline MeshV3 meshCross(const MeshV3& a,const MeshV3& b)
    { return {{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}}; }
inline float meshSign(float x) { return x>0?1.f:(x<0?-1.f:0.f); }
inline float meshLinear(float x) { return x<=.04045f?x/12.92f:std::pow((x+.055f)/1.055f,2.4f); }
inline GrassDrawMatrices meshMatrices()
{
    GrassDrawMatrices result;
    for(unsigned d=0;d<4;++d) result.modelViewProjection[d*5]=result.modelView[d*5]=1;
    for(unsigned d=0;d<3;++d) result.normalTransform[d*5]=1;
    return result;
}
struct PbrMeshFixture
{
    std::array<PbrMeshVertex,4> vertices;
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,4> textures;
    PbrMeshMaterial material;
    std::array<float,16> animation{{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}};
    PbrMeshDrawSource source(Id resource=1901) const
    {
        PbrMeshDrawSource result; result.resource=resource; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size();
        result.material=material; result.textureMatrix=animation;
        for(unsigned role=0;role<4;++role) result.textures[role]=&textures[role];
        return result;
    }
    PbrMeshSnapshot capture(Id frame=1801) const
    {
        auto draw=source(); PbrMeshSnapshot result;
        require(result.capture({frame,1,1871,1},&draw,1)==GrassCheck::Ready,"owned PBR mesh fixture capture");
        return result;
    }
};
inline PbrMeshFixture meshFixture()
{
    PbrMeshFixture result;
    const std::array<MeshV3,4> positions{{{{-1,-1,.4f}},{{-1,1,.4f}},{{1,-1,.4f}},{{1,1,.4f}}}};
    const std::array<MeshV2,4> uvs{{{{0,0}},{{0,1}},{{1,0}},{{1,1}}}};
    for(unsigned n=0;n<4;++n)
    {
        auto& v=result.vertices[n]; v.position=positions[n]; v.normal={{0,0,1}};
        v.tangent={{1,0,0,1}}; v.uv=uvs[n]; v.color={{153,204,89,211}};
        auto& texture=result.textures[n]; texture.resource=1951+n; texture.role=SkyTextureRole::Environment;
        texture.filter=SkyTextureFilter::Point; texture.u=texture.v=SkyTextureWrap::Repeat;
        SkyTextureMip mip; mip.width=mip.height=4; mip.bytes.resize(4*4*4);
        for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x)
        {
            const std::array<std::uint8_t,4> value=n==1?
                std::array<std::uint8_t,4>{{static_cast<std::uint8_t>(144+7*x),static_cast<std::uint8_t>(96+9*y),232,255}}:
                std::array<std::uint8_t,4>{{static_cast<std::uint8_t>(32+35*x+9*n),
                    static_cast<std::uint8_t>(40+39*y+5*n),static_cast<std::uint8_t>(64+15*x+17*y+3*n),173}};
            std::copy(value.begin(),value.end(),mip.bytes.begin()+(y*4+x)*4);
        }
        texture.mips.push_back(std::move(mip)); texture.revision=skyTextureContentRevision(texture);
    }
    result.material.metallicFactor=.37f; result.material.roughnessFactor=.63f;
    result.material.emissiveColor={{3.5f,.75f,1.4f}};
    return result;
}
// Independent scalar transcription of class1/deferred/textureUtilV.glsl.
// Every role has its own KHR transform; SL animation precedes the y=1-y
// conversion. No native shader/material transform helper is used.
inline MeshV2 meshRoleUv(const PbrMeshFixture& fixture,unsigned role,MeshV2 uv)
{
    const auto& a=fixture.animation;
    const float u=a[0]*uv[0]+a[1]*uv[1]+a[3],v=1-(a[4]*uv[0]+a[5]*uv[1]+a[7]);
    const auto& k=fixture.material.textureTransforms[role];
    const float x=u*k[0],y=v*k[1],c=std::cos(k[2]),s=std::sin(k[2]);
    return {{c*x+s*y+k[4],1-(-s*x+c*y+k[5])}};
}
inline MeshV4 meshSample(const SkyTextureSnapshot& texture,MeshV2 uv)
{
    const auto& mip=texture.mips[0];
    const auto address=[](int value,unsigned extent,SkyTextureWrap wrap)
    {
        const int e=static_cast<int>(extent);
        if(wrap==SkyTextureWrap::Clamp) return std::max(0,std::min(value,e-1));
        if(wrap==SkyTextureWrap::Mirror)
        {
            int m=value%(2*e); if(m<0) m+=2*e; return m<e?m:2*e-1-m;
        }
        return ((value%e)+e)%e;
    };
    const auto at=[&](int x,int y)
    {
        const auto pixel=static_cast<unsigned>(address(y,mip.height,texture.v))*mip.width+
            static_cast<unsigned>(address(x,mip.width,texture.u));
        MeshV4 value{};
        for(unsigned c=0;c<4;++c)
            if(texture.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(&value[c],mip.bytes.data()+pixel*16+c*4,4);
            else value[c]=mip.bytes[pixel*4+c]/255.f;
        if(texture.format==SkyTextureFormat::SRGBA8) for(unsigned c=0;c<3;++c) value[c]=meshLinear(value[c]);
        return value;
    };
    if(texture.filter==SkyTextureFilter::Point)
        return at(static_cast<int>(std::floor(uv[0]*mip.width)),static_cast<int>(std::floor(uv[1]*mip.height)));
    const float x=uv[0]*mip.width-.5f,y=uv[1]*mip.height-.5f;
    const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
    const float fx=x-ix,fy=y-iy;
    const auto a=at(ix,iy),b=at(ix+1,iy),c=at(ix,iy+1),d=at(ix+1,iy+1); MeshV4 value{};
    for(unsigned n=0;n<4;++n) value[n]=((1-fx)*a[n]+fx*b[n])*(1-fy)+((1-fx)*c[n]+fx*d[n])*fy;
    return value;
}
struct MeshOracle { std::array<MeshV4,4> planes{}; bool discarded=false; };
inline MeshOracle meshOracle(const PbrMeshFixture& fixture,const GrassDrawMatrices& matrices,
    MeshV2 uv,bool front=true,float flatSign=1)
{
    const auto roleSample=[&](unsigned role)
    {
        const auto raw=meshSample(fixture.textures[role],meshRoleUv(fixture,role,uv)); MeshV4 result{};
        for(unsigned c=0;c<4;++c)
        {
            const auto selector=fixture.material.textureSwizzles[role][c];
            result[c]=selector==0?0.f:(selector==1?1.f:raw[selector-6403]);
        }
        return result;
    };
    const auto base=roleSample(0),bump=roleSample(1),orm=roleSample(2),glow=roleSample(3);
    const auto transform=[&](const MeshV3& v)
    {
        MeshV3 result{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) result[r]+=matrices.normalTransform[r*4+c]*v[c];
        return result;
    };
    const auto n=meshUnit(transform(fixture.vertices[0].normal));
    const auto t=transform({{fixture.vertices[0].tangent[0],fixture.vertices[0].tangent[1],fixture.vertices[0].tangent[2]}});
    auto b=meshCross(n,t); for(float& x:b) x*=fixture.vertices[0].tangent[3];
    const auto& k=fixture.material.textureTransforms[1];
    float wx=std::cos(k[2])*meshSign(k[0]),wy=std::sin(k[2])*meshSign(k[1]);
    const auto& a=fixture.animation;
    const float ax=a[0]*wx+a[1]*wy,ay=a[4]*wx+a[5]*wy;
    wx=ax+1-std::fabs(meshSign(meshSign(ax)+.5f*meshSign(ay))); wy=ay;
    const float wlength=std::sqrt(wx*wx+wy*wy); wx/=wlength; wy=-wy/wlength;
    MeshV3 tangent{}; for(unsigned c=0;c<3;++c) tangent[c]=wx*t[c]+wy*b[c]; tangent=meshUnit(tangent);
    b=meshCross(n,tangent); for(float& x:b) x*=flatSign*meshSign(k[0])*meshSign(k[1]);
    MeshV3 normal{}; for(unsigned c=0;c<3;++c) normal[c]=(2*bump[0]-1)*tangent[c]+(2*bump[1]-1)*b[c]+(2*bump[2]-1)*n[c];
    normal=meshUnit(normal); if(!front) for(float& x:normal) x=-x;
    MeshOracle result; result.discarded=base[3]*(fixture.vertices[0].color[3]/255.f)<fixture.material.minimumAlpha;
    for(unsigned c=0;c<3;++c)
    {
        result.planes[0][c]=std::max(0.f,meshLinear(base[c])*fixture.vertices[0].color[c]/255.f);
        result.planes[1][c]=std::max(0.f,orm[c]*(c==1?fixture.material.roughnessFactor:(c==2?fixture.material.metallicFactor:1)));
        result.planes[3][c]=fixture.material.emissiveEnabled?std::max(0.f,meshLinear(glow[c])*fixture.material.emissiveColor[c]):0;
    }
    const float f=std::sqrt(8*normal[2]+8); result.planes[2]={{normal[0]/f+.5f,normal[1]/f+.5f,0,.67f}};
    return result;
}
struct MeshReads
{
    std::array<CloudReadback,4> planes; CloudReadback depth;
    void record(ID3D12Device* device,PbrMeshRenderer& renderer,unsigned width=16,unsigned height=16)
    {
        for(unsigned n=0;n<4;++n) require(SUCCEEDED(planes[n].create(device,renderer.output(n),width,height)) &&
            SUCCEEDED(planes[n].record(renderer.readbackCommands(),renderer.output(n))),"PBR mesh four owned MRT readbacks");
        require(SUCCEEDED(depth.create(device,renderer.depthOutput(),width,height)) &&
            SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"PBR mesh owned depth readback");
    }
    void compare(const MeshOracle& oracle,unsigned x,unsigned y,float expectedDepth,
        CloudTargetLayout layout,const char* label)
    {
        for(unsigned n=0;n<4;++n)
        {
            MeshV4 actual{}; require(SUCCEEDED(planes[n].copyRgbaPixel(x,y,actual)),"PBR mesh sampled MRT");
            for(unsigned c=0;c<4;++c)
            {
                float expected=oracle.discarded?0:oracle.planes[n][c];
                if(layout==CloudTargetLayout::ViewerHDR && n<2) expected=std::round(std::max(0.f,std::min(expected,1.f))*255)/255.f;
                const float tolerance=layout==CloudTargetLayout::ViewerHDR?(n<2?.0041f:(n==2?.00006f:.002f)):.0012f;
                if(std::fabs(actual[c]-expected)>=tolerance) std::cerr<<"PBR mesh oracle "<<label<<" plane="<<n<<" channel="<<c<<" pixel="<<x<<","<<y<<" actual="<<actual[c]<<" expected="<<expected<<std::endl;
                require(std::isfinite(actual[c]) && std::fabs(actual[c]-expected)<tolerance,"PBR mesh MRT matches independent GLSL oracle");
            }
        }
        float z=0; require(SUCCEEDED(depth.copyR32fPixel(x,y,z)),"PBR mesh depth readback");
        // Scaled coverage is snapped to the GPU's subpixel raster grid before
        // depth interpolation; constant-depth ownership is checked exactly below.
        if(std::fabs(z-expectedDepth)>=.00001f) std::cerr<<"PBR mesh depth "<<label<<" pixel="<<x<<","<<y<<" actual="<<z<<" expected="<<expectedDepth<<std::endl;
        require(std::fabs(z-expectedDepth)<.00001f,"PBR mesh interpolated depth matches raster precision");
    }
};
inline TerrainPipelineConfig meshConfig(CloudTargetLayout layout=CloudTargetLayout::FloatDiagnostic)
    { TerrainPipelineConfig result; result.layout=layout; result.emissive=true; return result; }
inline GrassFrameView meshView(std::size_t count=1)
    { GrassFrameView result; result.width=result.height=16; result.matrices.assign(count,meshMatrices()); return result; }
inline void runPbrMeshIndexedCompaction(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=meshFixture(); fixture.vertices[1].tangent[3]=-1;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    std::vector<PbrMeshVertex> vertices(9);
    for(unsigned n=0;n<vertices.size();++n)
    {
        vertices[n].position={{float(n),float(n),float(n)}};
        vertices[n].normal=n%2?MeshV3{{0,0,0}}:MeshV3{{nan,0,0}};
        vertices[n].tangent=n%2?MeshV4{{nan,0,0,0}}:MeshV4{{0,0,0,1}};
    }
    const std::array<unsigned,4> originalSlots{{1,4,7,5}};
    for(unsigned n=0;n<4;++n) vertices[originalSlots[n]]=fixture.vertices[n];
    // The indexed draw only references four valid vertices within a broad GL
    // range containing unrelated invalid attributes. Both triangles end at
    // source slot 4, whose handedness differs from the other corners.
    std::vector<std::uint32_t> indices{1,7,4,7,5,4};
    auto source=fixture.source(); source.vertices=vertices.data(); source.vertexCount=vertices.size();
    source.indices=indices.data(); source.indexCount=indices.size(); PbrMeshSnapshot packet;
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::InvalidData,
        "uncompacted PBR range demonstrably contains invalid unrelated normals/tangents");
    const auto originalVertices=vertices; const auto originalIndices=indices;
    require(compactPbrMeshIndexedVertices(vertices,indices)==GrassCheck::Ready && vertices.size()==4 &&
        indices==std::vector<std::uint32_t>({0,1,2,1,3,2}),"PBR indexed compaction removes all unreferenced holes and remaps by first appearance");
    const std::array<unsigned,4> firstAppearance{{1,7,4,5}};
    for(unsigned n=0;n<4;++n)
        require(std::memcmp(&vertices[n],&originalVertices[firstAppearance[n]],sizeof(PbrMeshVertex))==0,
            "PBR indexed compaction preserves every used vertex attribute byte-for-byte");
    for(std::size_t corner=0;corner<indices.size();++corner)
        require(std::memcmp(&vertices[indices[corner]],&originalVertices[originalIndices[corner]],sizeof(PbrMeshVertex))==0,
            "PBR indexed compaction preserves triangle order, winding and each original last provoking corner");
    source.vertices=vertices.data(); source.vertexCount=vertices.size(); source.indices=indices.data(); source.indexCount=indices.size();
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::Ready,"compact PBR range captures strictly without repairing used vertices");
    PbrMeshRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)) && SUCCEEDED(renderer.record(packet,meshView())),
        "compacted PBR range reaches real native rasterizer");
    MeshReads reads; reads.record(device,renderer); packet.clear(); vertices.clear(); indices.clear();
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"compacted PBR owned geometry retirement");
    reads.compare(meshOracle(fixture,meshMatrices(),{{.53125f,.46875f}},true,-1),8,8,.4f,
        CloudTargetLayout::FloatDiagnostic,"compacted original GL provoking tangent sign");

    vertices=originalVertices; indices=originalIndices; indices[4]=99;
    const auto badIndices=indices; GrassCaptureDiagnostic diagnostic;
    require(compactPbrMeshIndexedVertices(vertices,indices,&diagnostic)==GrassCheck::InvalidData &&
        diagnostic.element==4 && std::string(diagnostic.attribute)=="index" && indices==badIndices &&
        vertices.size()==originalVertices.size() && std::memcmp(vertices.data(),originalVertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
        "PBR bad index rejects before committing any remap or geometry change");
    indices={1,7}; const auto incomplete=indices;
    require(compactPbrMeshIndexedVertices(vertices,indices)==GrassCheck::InvalidData && indices==incomplete &&
        std::memcmp(vertices.data(),originalVertices.data(),vertices.size()*sizeof(PbrMeshVertex))==0,
        "PBR incomplete triangle rejects atomically");
    for(unsigned invalidAttribute=0;invalidAttribute<4;++invalidAttribute)
    {
        vertices=originalVertices; indices=originalIndices;
        if(invalidAttribute==0) vertices[1].normal={{0,0,0}};
        if(invalidAttribute==1) vertices[1].normal={{nan,0,0}};
        if(invalidAttribute==2) vertices[1].tangent={{0,0,0,1}};
        if(invalidAttribute==3) vertices[1].tangent={{nan,0,0,1}};
        const auto usedInvalid=vertices[1];
        require(compactPbrMeshIndexedVertices(vertices,indices)==GrassCheck::Ready &&
            std::memcmp(&vertices[0],&usedInvalid,sizeof(PbrMeshVertex))==0,
            "PBR compaction never repairs invalid attributes of an actually referenced vertex");
        source.vertices=vertices.data(); source.vertexCount=vertices.size(); source.indices=indices.data(); source.indexCount=indices.size();
        require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),
            "PBR strict packet rejects referenced zero/NaN normal or tangent after unused vertices removed");
    }
    std::cout<<"[PASS] Static PBR indexed compaction: unused zero/NaN attributes removed, used vertex bytes/triangle order/GL last corner preserved on GPU, bad indices atomic and no used-vertex repair"<<std::endl;
}
inline void runPbrMeshValidation(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=meshFixture(); auto source=fixture.source(); PbrMeshSnapshot packet;
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::Ready,"valid static PBR capture");
    source.textures[3]=nullptr;
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::Missing && !packet.ready(),"missing emissive texture rejects atomically");
    source=fixture.source(); fixture.vertices[0].tangent[1]=std::numeric_limits<float>::quiet_NaN();
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),"nonfinite tangent rejects atomically");
    fixture=meshFixture(); source=fixture.source(); fixture.indices[0]=99;
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),"out of range index rejects atomically");
    fixture=meshFixture(); source=fixture.source(); source.material.textureTransforms[2][4]=std::numeric_limits<float>::infinity();
    require(packet.capture({1801,1,1871,1},&source,1)==GrassCheck::InvalidData && !packet.ready(),"nonfinite ORM transform rejects atomically");
    fixture=meshFixture(); packet=fixture.capture(); PbrMeshRenderer renderer;
    auto invalid=meshConfig(); invalid.emissive=false;
    require(renderer.create(device,queue,invalid,packet)==E_INVALIDARG,"static PBR requires four-MRT layout");
    require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)),"valid static PBR renderer");
    auto view=meshView(); view.matrices.clear();
    require(renderer.record(packet,view)==E_INVALIDARG,"missing draw matrices reject");
    view=meshView(); view.matrices[0].normalTransform[0]=std::numeric_limits<float>::quiet_NaN();
    require(renderer.record(packet,view)==E_INVALIDARG,"nonfinite draw normal matrix rejects");
    view=meshView(); view.matrices[0].skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}}};
    require(renderer.record(packet,view)==E_INVALIDARG,"static PBR draw rejects mismatched rigged palette without dropping skin");
    PbrMeshSnapshot missing; require(renderer.record(missing,meshView())==E_INVALIDARG,"empty packet rejects");
    std::cout<<"[PASS] Static PBR mesh validation: owned packet, exact matrices, finite transforms/geometry, all four textures and four-MRT layout"<<std::endl;
}
inline void runPbrMeshRaster(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto run=[&](const PbrMeshFixture& fixture,const char* label,GrassDrawMatrices matrix=meshMatrices(),
        CloudTargetLayout layout=CloudTargetLayout::FloatDiagnostic,bool front=true,float flatSign=1,bool culled=false)
    {
        auto packet=fixture.capture(); PbrMeshRenderer renderer; std::string diagnostics;
        const auto hr=renderer.create(device,queue,meshConfig(layout),packet,&diagnostics);
        if(FAILED(hr)) std::cerr<<diagnostics<<std::endl;
        require(SUCCEEDED(hr),"static PBR mesh raster PSO");
        auto view=meshView(); view.matrices[0]=matrix;
        require(SUCCEEDED(renderer.record(packet,view)),"static PBR mesh raster recording");
        MeshReads reads; reads.record(device,renderer); packet.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"static PBR mesh raster retirement");
        for(const auto pixel:std::array<std::array<unsigned,2>,4>{{{{4,5}},{{6,8}},{{9,6}},{{11,10}}}})
        {
            const float clipX=(pixel[0]+.5f)/8-1,clipY=1-(pixel[1]+.5f)/8;
            const float x=(clipX-matrix.modelViewProjection[3])/matrix.modelViewProjection[0];
            const float y=(clipY-matrix.modelViewProjection[7])/matrix.modelViewProjection[5];
            auto oracle=meshOracle(fixture,matrix,{{(x+1)*.5f,(y+1)*.5f}},front,flatSign);
            oracle.discarded=oracle.discarded || culled;
            const float z=oracle.discarded?1:matrix.modelViewProjection[8]*x+matrix.modelViewProjection[9]*y+
                matrix.modelViewProjection[10]*fixture.vertices[0].position[2]+matrix.modelViewProjection[11];
            reads.compare(oracle,pixel[0],pixel[1],z,layout,label);
        }
    };
    auto fixture=meshFixture(); run(fixture,"default material");
    fixture.material.textureTransforms[0]={{.8f,1.4f,.25f,0,.2f,-.15f,0,0}};
    fixture.material.textureTransforms[1]={{-1.2f,.7f,-.45f,0,-.2f,.15f,0,0}};
    fixture.material.textureTransforms[2]={{.6f,-1.1f,.6f,0,.35f,.05f,0,0}};
    fixture.material.textureTransforms[3]={{1.3f,.9f,-.2f,0,-.1f,.3f,0,0}};
    fixture.animation={{.82f,-.34f,0,.12f, .29f,1.17f,0,-.21f, 0,0,1,0, 0,0,0,1}};
    auto matrix=meshMatrices(); matrix.normalTransform={{1.7f,.2f,.35f,0, .1f,.6f,.15f,0, .25f,.1f,1.2f,0}};
    run(fixture,"per-role KHR + SL animation and nonuniform tangent basis",matrix);
    for(const auto layout:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR})
    {
        auto srgb=fixture; srgb.textures[0].format=srgb.textures[3].format=SkyTextureFormat::SRGBA8;
        srgb.textures[0].filter=srgb.textures[3].filter=SkyTextureFilter::Linear;
        run(srgb,"hardware sRGB sampling plus GLSL explicit linear conversion",matrix,layout);
    }
    auto hdr=fixture; hdr.textures[3].format=SkyTextureFormat::LinearRGBA32F;
    const MeshV4 value{{1.2f,.5f,-.2f,1}};
    hdr.textures[3].mips[0]={1,1,std::vector<std::uint8_t>(sizeof(value))};
    std::memcpy(hdr.textures[3].mips[0].bytes.data(),value.data(),sizeof(value));
    run(hdr,"float emissive HDR and negative clamp",matrix);
    auto swizzled=fixture; swizzled.material.textureSwizzles[0]={{6405,6404,6403,1}};
    swizzled.material.textureSwizzles[2]={{1,6405,6404,0}};
    swizzled.material.textureSwizzles[3]={{6404,0,6403,1}};
    run(swizzled,"effective GL per-role swizzle and zero/one channels",matrix);
    swizzled.textures[0].format=SkyTextureFormat::SRGBA8;
    run(swizzled,"swizzle occurs after hardware format decoding",matrix);
    auto dataSrgb=fixture; dataSrgb.textures[1].format=dataSrgb.textures[2].format=SkyTextureFormat::SRGBA8;
    run(dataSrgb,"actual captured normal and ORM format interpreted independently",matrix);
    auto unlitEmission=fixture; unlitEmission.material.emissiveEnabled=false;
    run(unlitEmission,"compiled no-emissive permutation writes zero with bright bound fallback",matrix);
    auto depthMatrix=meshMatrices(); depthMatrix.modelViewProjection={{.7f,0,0,-.05f, 0,.7f,0,.03f, .05f,.07f,.8f,.12f, 0,0,0,1}};
    run(meshFixture(),"static transformed coverage and interpolated clip depth",depthMatrix);
    auto flat=meshFixture(); flat.vertices[1].tangent[3]=-1;
    run(flat,"OpenGL last provoking flat tangent sign",meshMatrices(),CloudTargetLayout::FloatDiagnostic,true,-1);
    auto back=meshFixture(); std::swap(back.indices[0],back.indices[1]); std::swap(back.indices[3],back.indices[4]);
    back.material.doubleSided=true; run(back,"double-sided backface normal reversal",meshMatrices(),CloudTargetLayout::FloatDiagnostic,false);
    back.material.doubleSided=false; run(back,"single-sided backface culling",meshMatrices(),CloudTargetLayout::FloatDiagnostic,false,1,true);
    auto alpha=meshFixture(); const float edge=(173.f/255)*(211.f/255);
    alpha.material.minimumAlpha=edge; run(alpha,"alpha comparison equality survives");
    alpha.material.minimumAlpha=std::nextafter(edge,1.f); run(alpha,"alpha comparison just above discards");
    alpha.material.minimumAlpha=-1; run(alpha,"opaque signed minimum alpha preserved");
    alpha.material.minimumAlpha=1.25f; run(alpha,"finite raw alpha above one remains a discard");
    std::cout<<"[PASS] Static PBR mesh raster: independent GLSL four-MRT oracle, per-role KHR/SL transforms, negative scale/rotation, sRGB formats, HDR emissive, nonuniform matrices, front/back, flat sign and exact alpha/depth"<<std::endl;
}
inline PbrMeshSnapshot meshPair(const PbrMeshFixture& first,const PbrMeshFixture& second)
{
    const std::array<PbrMeshDrawSource,2> draws{{first.source(1901),second.source(1903)}};
    PbrMeshSnapshot packet;
    require(packet.capture({1801,1,1871,1},draws.data(),draws.size())==GrassCheck::Ready,"ordered two-material static PBR packet");
    return packet;
}
inline void runPbrMeshCacheAndDepth(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto first=meshFixture(),second=meshFixture(); second.material.metallicFactor=.81f;
    second.material.textureTransforms[0][4]=.34f;
    auto packet=meshPair(first,second); PbrMeshRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)),"PBR mesh cached renderer");
    const auto run=[&](PbrMeshSnapshot source,const PbrMeshFixture& expected,const GrassFrameView& view,
        unsigned builds,float depth)
    {
        require(SUCCEEDED(renderer.record(source,view)),"PBR mesh cached ordered record");
        MeshReads reads; reads.record(device,renderer); source.clear();
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"PBR mesh cached retirement");
        require(renderer.resourceBuilds()==builds,"PBR mesh expected resource cache invalidation");
        reads.compare(meshOracle(expected,view.matrices[0],{{.53125f,.46875f}}),8,8,depth,
            CloudTargetLayout::FloatDiagnostic,"ordered/cached material");
    };
    auto view=meshView(2); run(packet,second,view,1,.4f); run(packet,second,view,1,.4f);
    second.textures[0].mips[0].bytes[0]^=79; // Deliberately keep producer revision fixed.
    second.textures[0].mips[0].bytes[(1*4+3)*4]=245;
    run(meshPair(first,second),second,view,2,.4f);
    second.material.roughnessFactor=.24f; run(meshPair(first,second),second,view,3,.4f);
    second.animation[3]=-.23f; run(meshPair(first,second),second,view,4,.4f);
    view.matrices[1].modelViewProjection[11]=.2f; run(meshPair(first,second),first,view,4,.4f);
    view.matrices[1].modelViewProjection[11]=-.1f; run(meshPair(first,second),second,view,4,.3f);
    view=meshView(2); run(meshPair(second,first),first,view,5,.4f);
    std::cout<<"[PASS] Static PBR mesh cache/depth: content changes without revision, material/animation changes, matrix-only reuse, equal-depth draw order and nearer/farther materials"<<std::endl;
}
inline void runPbrMeshSharedMaterialLimit(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=meshFixture(); std::vector<PbrMeshDrawSource> draws(PbrMeshSnapshot::maxDraws);
    for(std::size_t n=0;n<draws.size();++n) draws[n]=fixture.source(2201+n);
    fixture.material.roughnessFactor=.17f; draws.back().material=fixture.material;
    PbrMeshSnapshot packet;
    require(packet.capture({1801,1,1871,1},draws.data(),draws.size())==GrassCheck::Ready &&
        packet.draws().size()==PbrMeshSnapshot::maxDraws && packet.textures().size()==4,
        "PBR maximum draw count owns shared four textures once and preserves last material");
    PbrMeshRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)) &&
        SUCCEEDED(renderer.record(packet,meshView(draws.size()))),"PBR max draws fit GPU sampler heap by deduplicating texture samplers");
    MeshReads reads; reads.record(device,renderer); packet.clear(); draws.clear();
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"PBR max draw generation retirement");
    reads.compare(meshOracle(fixture,meshMatrices(),{{.53125f,.46875f}}),8,8,.4f,CloudTargetLayout::FloatDiagnostic,"maximum shared-material draw limit");
    std::cout<<"[PASS] Static PBR mesh material limits: 2048 ordered draws share four owned texture/sampler states within D3D12 heap limits"<<std::endl;
}
inline void runPbrMeshLifetime(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto fixture=std::make_unique<PbrMeshFixture>(meshFixture()); const auto expected=*fixture;
    auto packet=fixture->capture(); PbrMeshRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,meshConfig(),packet)),"PBR lifetime renderer");
    require(SUCCEEDED(renderer.record(packet,meshView())),"PBR lifetime record");
    TerrainOutputSnapshot owned;
    require(SUCCEEDED(renderer.snapshot(owned)) && owned.ready() && owned.count()==5,"PBR lifetime owned four-MRT + depth snapshot");
    MeshReads reads; reads.record(device,renderer); packet.clear(); fixture.reset();
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate))),"PBR lifetime real queue gate");
    require(SUCCEEDED(queue->Wait(gate.Get(),1)) && SUCCEEDED(renderer.submit()),"PBR lifetime submit behind unsignalled queue gate");
    require(renderer.ready()==E_PENDING,"PBR lifetime reports actual unfinished GPU work");
    require(renderer.record(expected.capture(1803),meshView())==E_PENDING && renderer.resourceBuilds()==1,
        "PBR lifetime prevents in-flight resource/constant replacement");
    require(SUCCEEDED(gate->Signal(1)) && SUCCEEDED(renderer.wait(30000)),"PBR lifetime delayed producer retirement");
    reads.compare(meshOracle(expected,meshMatrices(),{{.53125f,.46875f}}),8,8,.4f,CloudTargetLayout::FloatDiagnostic,"destroyed producer data");
    auto changed=expected; changed.material.metallicFactor=.04f;
    require(SUCCEEDED(renderer.record(changed.capture(1805),meshView())) && SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
        "PBR lifetime overwrites renderer generation after retirement");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),"PBR lifetime delayed consumer commands");
    CloudReadback retainedOrm;
    require(SUCCEEDED(retainedOrm.create(device,owned.resource(1),16,16)) && SUCCEEDED(retainedOrm.record(list.Get(),owned.resource(1))) &&
        SUCCEEDED(list->Close()),"PBR lifetime delayed consumer copied owned generation");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"PBR delayed consumer fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"PBR delayed consumer event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
        WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"PBR delayed consumer retired"); CloseHandle(event);
    MeshV4 actual{}; require(SUCCEEDED(retainedOrm.copyRgbaPixel(8,8,actual)),"PBR retained ORM readback");
    const auto oracle=meshOracle(expected,meshMatrices(),{{.53125f,.46875f}});
    for(unsigned c=0;c<4;++c) require(std::fabs(actual[c]-oracle.planes[1][c])<.00002f,"PBR snapshot retains earlier material after producer overwrite");
    std::cout<<"[PASS] Static PBR mesh lifetime: destroyed caller packet, real unsignalled queue gate, blocked in-flight replacement and delayed consumer of retained prior generation"<<std::endl;
}
inline TerrainPbrLightingSnapshot meshBlackProbeLighting(Id frame)
{
    TerrainPbrLightingSnapshot result; result.frame=frame;
    result.inverseProjection[10]=-2; result.inverseProjection[14]=-.5f;
    result.brdf.resource=2099; result.brdf.filter=SkyTextureFilter::Point;
    result.brdf.u=result.brdf.v=SkyTextureWrap::Mirror;
    result.brdf.mips={{1,1,{166,20,0,255}}}; result.brdf.revision=skyTextureContentRevision(result.brdf);
    for(auto* cube:{&result.radiance,&result.irradiance})
    {
        WaterProbeMip mip; mip.width=mip.height=2; mip.rgba.assign(2*2*6*4,0);
        for(unsigned pixel=0;pixel<24;++pixel) mip.rgba[pixel*4+3]=1;
        require(cube->capture(frame,1,cube==&result.radiance?2101:2103,1,{std::move(mip)})==WaterProbeCheck::Ready,
            "PBR mesh integration owns six-face black default probe");
    }
    require(result.validFor(frame),"PBR mesh integration BRDF/cube ownership contract");
    return result;
}
inline void meshBarrier(ID3D12GraphicsCommandList* list,ID3D12Resource* texture,
    D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to)
{
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={texture,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to}; list->ResourceBarrier(1,&barrier);
}
inline void runPbrMeshSceneIntegration(ID3D12Device* device,ID3D12CommandQueue* queue,
    PbrMeshMode mode=PbrMeshMode::Opaque,bool skinned=false)
{
    constexpr unsigned width=16,height=16;
    auto fixture=meshFixture();
    const bool masked=mode==PbrMeshMode::AlphaMask;
    if(masked)
    {
        fixture.material.minimumAlpha=(173.f/255)*(211.f/255);
        for(unsigned y=0;y<4;++y) for(unsigned x=0;x<2;++x)
            fixture.textures[0].mips[0].bytes[(y*4+x)*4+3]=0;
    }
    if(skinned) for(auto& vertex:fixture.vertices) vertex.weights={{.25f,1.5f,109,900}};
    auto source=fixture.source(); source.skinned=skinned;
    PbrMeshSnapshot packet;
    require(packet.capture({1801,1,1871,1},&source,1,nullptr,mode)==GrassCheck::Ready,
        "PBR integration packet preserves exact opaque/mask pass and rigging");
    auto producerView=meshView();
    if(skinned) producerView.matrices[0].skin.joints={{{1,0,0,0,0,1,0,0,0,0,1,0}},{{1,0,0,0,0,1,0,0,0,0,1,0}}};
    PbrMeshRenderer producer;
    require(SUCCEEDED(producer.create(device,queue,meshConfig(CloudTargetLayout::ViewerHDR),packet)) &&
        SUCCEEDED(producer.record(packet,producerView)),"PBR mesh scene typed producer");
    TerrainOutputSnapshot pbrOutput; require(SUCCEEDED(producer.snapshot(pbrOutput)),"PBR mesh owned scene material attachments");
    MeshReads materialReads; materialReads.record(device,producer);
    CloudReadback originalEmission;
    require(SUCCEEDED(originalEmission.create(device,producer.output(3),width,height)) &&
        SUCCEEDED(originalEmission.record(producer.readbackCommands(),producer.output(3))),"PBR mesh scene original emission readback");
    packet.clear(); require(SUCCEEDED(producer.submit()) && SUCCEEDED(producer.wait(30000)),"PBR scene material generation retired");
    for(unsigned x:{4u,12u})
    {
        const auto oracle=meshOracle(fixture,meshMatrices(),{{(x+.5f)/16,.46875f}});
        materialReads.compare(oracle,x,8,oracle.discarded?1.f:.4f,CloudTargetLayout::ViewerHDR,
            "PBR opaque/mask scene source attachments and depth");
    }
    Frame frame; frame.number=1801; frame.reset=Reset::FirstFrame;
    TerrainSceneFrameOwner pbrOwner; TerrainSceneInput pbrInput;
    const std::uint32_t coverage=Opaque|Pbr|(masked?Alpha:0u);
    require(pbrOwner.adopt(std::move(pbrOutput),frame,{width,height},pbrInput,coverage),"PBR mesh scene adoption retains exact PBR coverage and four attachments");
    const auto run=[&](float simpleDepth,bool pbrLast,bool pbrWins)
    {
        std::array<GrassVertex,4> vertices;
        for(unsigned n=0;n<4;++n)
        {
            vertices[n].position=fixture.vertices[n].position; vertices[n].position[2]=simpleDepth;
            vertices[n].normal={{0,0,1}}; vertices[n].uv=fixture.vertices[n].uv; vertices[n].color={{255,255,255,255}};
        }
        GrassDrawSource draw; draw.resource=2111; draw.revision=1; draw.vertices=vertices.data(); draw.vertexCount=vertices.size();
        draw.indices=fixture.indices.data(); draw.indexCount=fixture.indices.size(); draw.texture=&fixture.textures[0];
        GrassSnapshot simplePacket; require(simplePacket.capture({frame.number,1,2113,1},&draw,1)==GrassCheck::Ready,"PBR integration adjacent Simple packet");
        GrassRenderer simpleProducer; auto simpleConfig=meshConfig(CloudTargetLayout::ViewerHDR); simpleConfig.emissive=false;
        require(SUCCEEDED(simpleProducer.create(device,queue,simpleConfig,simplePacket,nullptr,TexturedMeshMode::OpaqueSimple)) &&
            SUCCEEDED(simpleProducer.record(simplePacket,meshView())),"PBR integration adjacent Simple native producer");
        TerrainOutputSnapshot simpleOutput;
        require(SUCCEEDED(simpleProducer.snapshot(simpleOutput)) && SUCCEEDED(simpleProducer.submit()) &&
            SUCCEEDED(simpleProducer.wait(30000)),"PBR integration adjacent Simple owned output retirement");
        TerrainSceneFrameOwner simpleOwner; TerrainSceneInput simpleInput;
        require(simpleOwner.adopt(std::move(simpleOutput),frame,{width,height},simpleInput,Opaque),"PBR integration Simple coverage adoption");
        CloudCommandContext commands;
        require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),"PBR integration private native command generation");
        TerrainDeferredSceneFrame pbrScene,simpleScene;
        require(SUCCEEDED(pbrScene.record(device,commands.list(),pbrInput)) && pbrScene.emissive() &&
            SUCCEEDED(simpleScene.record(device,commands.list(),simpleInput)) && !simpleScene.emissive(),"PBR integration exact optional emissive/depth scene ABI");
        auto lightingPacket=meshBlackProbeLighting(frame.number);
        TerrainLightingParameters parameters; parameters.sunlight={{0,0,0}}; parameters.ambient={{0,0,0}};
        parameters.preExposure=1.25f;
        TerrainLightingDiagnosticFrame pbrLight,simpleLight;
        require(SUCCEEDED(pbrLight.record(device,commands.list(),pbrScene,parameters,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,&lightingPacket)) &&
            SUCCEEDED(simpleLight.record(device,commands.list(),simpleScene,parameters)),"PBR integration shared lighting accepts actual PBR mesh material flag and owned LUT/cubes");
        TerrainLitSceneInput pbrLayer,simpleLayer;
        require(pbrLayer.bind(pbrLight,pbrScene) && simpleLayer.bind(simpleLight,simpleScene),"PBR integration lit layers pair exact frame/color/depth");
        LitSceneLayerSet layers;
        require((pbrLast?(layers.add(simpleLayer)&&layers.add(pbrLayer)):(layers.add(pbrLayer)&&layers.add(simpleLayer))) &&
            layers.valid() && layers.count()==2 && layers.coverage()==(Opaque|coverage),"PBR integration ordered scene layer admission coverage union");
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=width; desc.Height=height; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        Com<ID3D12Resource> destination,depth;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&destination))),"PBR integration HDR destination");
        desc.Format=DXGI_FORMAT_R32_TYPELESS; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            &clear,IID_PPV_ARGS(&depth))),"PBR integration native shared depth destination");
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
        Com<ID3D12DescriptorHeap> rtvs,dsvs;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtvs))),"PBR integration clear RTV");
        hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&dsvs))),"PBR integration clear DSV");
        device->CreateRenderTargetView(destination.Get(),nullptr,rtvs->GetCPUDescriptorHandleForHeapStart());
        D3D12_DEPTH_STENCIL_VIEW_DESC dd={}; dd.Format=DXGI_FORMAT_D32_FLOAT; dd.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
        device->CreateDepthStencilView(depth.Get(),&dd,dsvs->GetCPUDescriptorHandleForHeapStart());
        const float background[4]={.02f,.04f,.08f,1};
        commands.list()->ClearRenderTargetView(rtvs->GetCPUDescriptorHandleForHeapStart(),background,0,nullptr);
        commands.list()->ClearDepthStencilView(dsvs->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        std::array<TerrainLitSceneComposer,2> composers;
        for(unsigned n=0;n<2;++n)
            require(SUCCEEDED(composers[n].create(device)) && SUCCEEDED(composers[n].record(commands.list(),*layers.layer(n),
                destination.Get(),depth.Get(),width,height)),"PBR integration native exact depth composition");
        meshBarrier(commands.list(),destination.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        meshBarrier(commands.list(),depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        CloudReadback colorRead,depthRead,litRead;
        require(SUCCEEDED(colorRead.create(device,destination.Get(),width,height)) && SUCCEEDED(colorRead.record(commands.list(),destination.Get())) &&
            SUCCEEDED(depthRead.create(device,depth.Get(),width,height)) && SUCCEEDED(depthRead.record(commands.list(),depth.Get())) &&
            SUCCEEDED(litRead.create(device,pbrLight.color(),width,height)) && SUCCEEDED(litRead.record(commands.list(),pbrLight.color())),"PBR integration composed and lit depth/color readbacks");
        lightingPacket={};
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"PBR integration shared lighting/composition retirement");
        for(unsigned x:{4u,12u})
        {
            const bool hole=masked && x==4;
            const bool wins=pbrWins && !hole;
            MeshV4 original{},lit{},composed{};
            require(SUCCEEDED(originalEmission.copyRgbaPixel(x,8,original)) && SUCCEEDED(litRead.copyRgbaPixel(x,8,lit)) &&
                SUCCEEDED(colorRead.copyRgbaPixel(x,8,composed)),"PBR integration emission and color samples");
            for(unsigned c=0;c<3;++c)
            {
                require(std::fabs(lit[c]-original[c]*parameters.preExposure)<.003f,"PBR material flag selects shared PBR lighting branch and preserves HDR emissive");
                require(std::fabs(composed[c]-(wins?lit[c]:0))<.003f,"PBR opaque/mask material and emissive survive ordered depth composition with Simple");
            }
            float z=0; require(SUCCEEDED(depthRead.copyR32fPixel(x,8,z)) && z==(wins?.4f:simpleDepth),
                "PBR composed depth honors material holes, nearer objects and equal-depth order");
        }
    };
    run(.6f,true,true); run(.25f,true,false); run(.4f,true,true); run(.4f,false,false);
    std::cout<<"[PASS] "<<(skinned?"Rigged":"Static")<<(masked?" alpha-mask":" opaque")
        <<" PBR scene integration: four owned material attachments, PBR lighting/default LUT+cubes, HDR emissive, material/depth holes, Simple occlusion, equal-depth order and exact coverage"<<std::endl;
}
}
