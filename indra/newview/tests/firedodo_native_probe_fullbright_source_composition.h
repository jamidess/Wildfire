// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_probe_fullbright_scene.h"
namespace fullbright_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
namespace local=local_source_test;
namespace material=material_source_test;
namespace opaque=opaque_source_test;
static unsigned checks=0;
static void need(bool value,const char* label){++checks;::require(value,label);}
static constexpr std::array<const char*,12> cases{{"baseline","base","mask","both","far","tie","equality","tinted-mask",
    "swizzle","animation","unblended-alpha","post-only"}};
static constexpr std::array<const char*,6> roles{{"diffuse","specular","normal","emissive","depth","hdr"}};
struct Input
{
    std::array<FullbrightVertex,4> vertices{};
    std::array<std::uint32_t,12> indices{{0,1,2,2,1,3,0,2,1,2,3,1}};
    SkyTextureSnapshot texture;
    FullbrightDrawState state;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    FullbrightDrawSource source(Id resource) const
    {FullbrightDrawSource draw;draw.resource=resource;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=4;
        draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&texture;draw.state=state;draw.textureMatrix=animation;return draw;}
};
static Input input(bool mask,float depth,unsigned control=0)
{
    Input result;result.state.alphaMask=mask;result.state.minimumAlpha=mask?.5f:0;
    result.state.colorWriteMask=7;result.state.blendEnabled=false;
    const std::array<std::array<float,2>,4> corners{{{{-1,-1}},{{-1,1}},{{1,-1}},{{1,1}}}};
    for(unsigned at=0;at<4;++at)
    {auto& v=result.vertices[at];v.position={{corners[at][0],corners[at][1],depth}};
        v.uv={{(corners[at][0]+1)*.5f,(corners[at][1]+1)*.5f}};
        v.color={{204,153,230,control==2?std::uint8_t(1):control==5?std::uint8_t(128):std::uint8_t(255)}};}
    result.texture=transport_test::compositionTexture(mask?91002:91001,{{230,90,50,255}});
    result.texture.format=SkyTextureFormat::LinearRGBA32F;
    const std::array<std::array<float,4>,2> pixels{{mask?std::array<float,4>{{.7f,.2f,.9f,control==1||control==2?.5f:0.f}}:
        std::array<float,4>{{.9f,.3f,.1f,1.f}},mask?std::array<float,4>{{.2f,.8f,.4f,1.f}}:
        std::array<float,4>{{.1f,.5f,.8f,1.f}}}};
    auto& mip=result.texture.mips[0];mip.width=2;mip.height=1;mip.bytes.resize(sizeof(pixels));
    std::memcpy(mip.bytes.data(),pixels.data(),sizeof(pixels));
    result.texture.revision=skyTextureContentRevision(result.texture);
    if(control==3)result.state.textureSwizzle={{6405,6404,6403,6406}};
    if(control==4){result.animation[0]=-1;result.animation[3]=1;}
    return result;
}
static ProbeFullbrightSceneBatch batch(bool mask,float depth,Id frame,unsigned size=64,unsigned control=0)
{
    const auto original=input(mask,depth,control);const auto source=original.source(mask?91102:91101);
    ProbeFullbrightSceneBatch result;result.alphaMask=mask;result.observed=true;
    need(result.geometry.capture({frame,1,91200+(mask?1u:0u),1},&source,1)==GrassCheck::Ready,
        "fullbright original raw alpha, authored tint, animation and point texture deep owned");
    result.view=opaque::quadView(size);return result;
}
static std::vector<ProbeFullbrightSceneBatch> emptyBatches()
{return {{false,true,{},{}},{true,true,{},{}}};}
static TerrainPbrLightingSnapshot lightingInput(Id frame)
{
    auto pbr=local::material::pbrLightingFixture(frame);pbr.probesEnabled=false;pbr.class2CpuSky=false;
    pbr.radiance.clear();pbr.irradiance.clear();pbr.legacyLightFunc=pbr.brdf;
    auto& lookup=pbr.legacyLightFunc;lookup.resource=91300;lookup.format=SkyTextureFormat::LinearRGBA32F;
    lookup.u=lookup.v=SkyTextureWrap::Clamp;lookup.filter=SkyTextureFilter::Point;lookup.lastMip=0;
    lookup.mips[0].width=lookup.mips[0].height=1;lookup.mips[0].bytes.resize(16);
    const std::array<float,4> value{{.5f,.5f,.5f,1}};std::memcpy(lookup.mips[0].bytes.data(),value.data(),16);
    lookup.revision=skyTextureContentRevision(lookup);
    need(pbr.validFor(frame)&&pbr.hasLegacyLightFunc(),"component lighting owns analytic lookup assets and explicitly no probe images");return pbr;
}
static void composition(pf::GPU& gpu,const std::filesystem::path& output)
{
    struct Owner {ProbePbrGeometryFrame geometry;TerrainLightingDiagnosticFrame lighting;ProbeFullbrightSceneFrame fullbright;};
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),
        "native fullbright composition uses actual caller direct list");
    std::array<std::unique_ptr<Owner>,cases.size()> owners;
    std::array<std::array<local::Read,6>,cases.size()> reads;
    std::array<std::array<local::Read,6>,2> pre;
    const std::array<unsigned,5> resourceIndices{{0,1,2,4,3}};
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)
    {
        Frame frame;frame.number=92000+ordinal;frame.reset=Reset::FirstFrame;
        std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
        ProbeLegacyGeometryBatch legacy;legacy.observed=true;const bool postOnly=ordinal==11;
        if(!postOnly)legacy=material::legacyBatch(LegacyMaterialAlphaMode::Emissive,.6f,frame.number,64,false);
        owners[ordinal]=std::make_unique<Owner>();auto& owner=*owners[ordinal];std::string diagnostic;
        auto hr=owner.geometry.recordMaterialScene(gpu.device.Get(),commands.list(),pbr,simple,legacy,frame,{64,64},&diagnostic,postOnly);
        if(FAILED(hr))std::cerr<<"fullbright geometry "<<cases[ordinal]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr),"real native material geometry establishes shared depth before source lighting");
        auto light=lightingInput(frame.number);TerrainLightingParameters parameters;
        parameters.sunlight={{.4f,.5f,.65f}};parameters.ambient={{.2f,.15f,.1f}};parameters.preExposure=1;
        hr=owner.lighting.record(gpu.device.Get(),commands.list(),owner.geometry.deferred(),parameters,&diagnostic,
            nullptr,nullptr,nullptr,nullptr,nullptr,&light,true);
        if(FAILED(hr))std::cerr<<"fullbright lighting "<<cases[ordinal]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr),"actual material lighting produces HDR before ordinary/mask fullbright stage");
        if(ordinal==0||postOnly)for(unsigned role=0;role<roles.size();++role)
        {
            const auto plane=role==5?owner.lighting.color():owner.geometry.deferred().resource(resourceIndices[role]);
            pre[postOnly?1:0][role].record(gpu.device.Get(),commands.list(),plane,role==5?D3D12_RESOURCE_STATE_COPY_SOURCE:local::shaderRead);
        }
        auto fullbright=emptyBatches();const bool tied=ordinal==5;
        if(ordinal==1||ordinal==3||ordinal==4||tied||ordinal>=8)
            fullbright[0]=batch(false,ordinal==4?.8f:tied?.6f:.5f,frame.number,64,ordinal==8?3u:ordinal==9?4u:ordinal==10?5u:0u);
        if(ordinal==2||ordinal==3||ordinal==4||tied||ordinal==6||ordinal==7||postOnly)
            fullbright[1]=batch(true,ordinal==4?.9f:tied?.6f:.4f,frame.number,64,ordinal==6?1u:ordinal==7?2u:0u);
        hr=owner.fullbright.create(gpu.device.Get(),fullbright,frame,{64,64},&diagnostic);
        if(FAILED(hr))std::cerr<<"fullbright create "<<cases[ordinal]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr),"native fullbright source boundary owns actual original ordinary and mask families");
        fullbright.clear();pbr.clear();simple.clear();legacy={};light={};
        hr=owner.fullbright.record(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),&diagnostic);
        if(FAILED(hr))std::cerr<<"fullbright record "<<cases[ordinal]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr),"source fullbright wrapper preserves authoritative HDR/depth resource-state contracts");
        for(unsigned role=0;role<roles.size();++role)
        {
            const auto plane=role==5?owner.lighting.color():owner.geometry.deferred().resource(resourceIndices[role]);
            reads[ordinal][role].record(gpu.device.Get(),commands.list(),plane,role==5?D3D12_RESOURCE_STATE_COPY_SOURCE:local::shaderRead);
        }
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native fullbright and material owners retire before original raw reads");
    const std::array<unsigned,6> pixelBytes{{4,4,8,8,4,8}};
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)for(unsigned role=0;role<roles.size();++role)
    {const auto raw=reads[ordinal][role].read();need(raw.size()==std::size_t(64)*64*pixelBytes[role],"complete fullbright raw plane preserved");
        pf::writeFile(output/(std::string("composition-")+cases[ordinal]+"-"+roles[role]+".bin"),raw);}
    for(unsigned scene=0;scene<2;++scene)for(unsigned role=0;role<roles.size();++role)
        pf::writeFile(output/(std::string("pre-")+(scene?"empty":"material")+"-"+roles[role]+".bin"),pre[scene][role].read());
}
}
