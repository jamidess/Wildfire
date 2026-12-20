// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Original, synthetic geometry/material assets only; no GL or rendered image.
namespace material_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
namespace local=local_source_test;
namespace opaque=opaque_source_test;
static unsigned checks=0;
static void need(bool value,const char* message){++checks;::require(value,message);}
static constexpr std::array<const char*,12> cases{{"simple-opaque","legacy-opaque","legacy-mask","legacy-emissive",
    "pbr-opaque","pbr-mask","simple-mask","mixed","tie","legacy-no-normal","legacy-no-specular","legacy-shared-uv"}};
static constexpr std::array<const char*,5> roles{{"diffuse","specular","normal","emissive","depth"}};
struct LegacyInput
{
    std::array<LegacyMaterialVertex,4> vertices{};
    std::array<std::uint32_t,12> indices{{0,1,2,2,1,3,0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,3> textures;
    LegacyMaterialMaterial material;
    LegacyMaterialDrawSource source(Id serial) const
    {
        LegacyMaterialDrawSource draw;draw.resource=serial;draw.revision=1;draw.vertices=vertices.data();
        draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();draw.material=material;
        for(unsigned role=0;role<3;++role)draw.textures[role]=&textures[role];return draw;
    }
};
static LegacyInput legacyInput(LegacyMaterialAlphaMode mode,float depth,bool partial=true)
{
    LegacyInput result;
    result.material.alphaMode=mode;result.material.hasNormalMap=result.material.hasSpecularMap=true;
    result.material.specularColor={{.7f,.5f,.9f,.8f}};result.material.envIntensity=.6f;
    result.material.minimumAlpha=.5f;result.material.emissiveBrightness=.17f;
    const float left=partial&&mode==LegacyMaterialAlphaMode::Opaque?-.75f:-1.f;
    const float bottom=partial&&mode==LegacyMaterialAlphaMode::Emissive?.5f:-1.f;
    const std::array<std::array<float,2>,4> corners{{{{left,bottom}},{{left,1}},{{1,bottom}},{{1,1}}}};
    for(unsigned at=0;at<4;++at)
    {
        auto& v=result.vertices[at];v.position={{corners[at][0],corners[at][1],depth}};
        v.normal={{.1f,.2f,.97f}};v.tangent={{1,0,0,1}};v.color={{220,240,200,255}};
        const float u=(corners[at][0]+1)*.5f, t=(corners[at][1]+1)*.5f;
        v.uv={{{{u,t}},{{1-u,t}},{{t,u}}}};
    }
    result.textures[0]=transport_test::compositionTexture(81001,{{180,100,210,190}});
    if(mode==LegacyMaterialAlphaMode::AlphaMask)
        result.textures[0].mips[0]={4,1,{180,100,210,0,180,100,210,255,180,100,210,255,180,100,210,255}};
    result.textures[1]=transport_test::compositionTexture(81002,{{128,128,255,64}});
    result.textures[1].mips[0]={2,1,{128,128,255,64,200,128,230,192}};
    result.textures[2]=transport_test::compositionTexture(81003,{{80,140,210,80}});
    result.textures[2].mips[0]={2,1,{80,140,210,80,220,50,30,230}};
    for(auto& texture:result.textures)texture.revision=skyTextureContentRevision(texture);
    return result;
}
static ProbeLegacyGeometryBatch legacyBatch(LegacyMaterialAlphaMode mode,float depth,Id frame,unsigned size=64,
    bool partial=true,unsigned control=0)
{
    auto input=legacyInput(mode,depth,partial);
    if(control==1)input.material.hasNormalMap=false;
    if(control==2)input.material.hasSpecularMap=false;
    if(control==3)for(auto& vertex:input.vertices)vertex.uv[1]=vertex.uv[2]=vertex.uv[0];
    auto source=input.source(81100+static_cast<unsigned>(mode));ProbeLegacyGeometryBatch result;result.observed=true;
    need(result.geometry.capture({frame,1,81200+control,1},&source,1)==GrassCheck::Ready,
        "legacy material input owns all original independent UVs and point-map images");
    result.view=opaque::quadView(size);return result;
}
static void appendLegacy(ProbeLegacyGeometryBatch& output,const std::vector<ProbeLegacyGeometryBatch>& batches,Id frame)
{
    std::vector<LegacyMaterialDrawSource> sources;GrassFrameView view;
    for(const auto& batch:batches)
    {
        for(std::size_t at=0;at<batch.geometry.draws().size();++at)
        {
            const auto& draw=batch.geometry.draws()[at];LegacyMaterialDrawSource source;
            source.resource=draw.resource;source.revision=draw.revision;
            source.vertices=batch.geometry.vertices().data()+draw.firstVertex;source.vertexCount=draw.vertexCount;
            source.indices=batch.geometry.indices().data()+draw.firstIndex;source.indexCount=draw.indexCount;
            source.model=draw.model;source.textureMatrix=draw.textureMatrix;source.material=draw.material;source.skinned=draw.skinned;
            for(unsigned role=0;role<3;++role)source.textures[role]=&batch.geometry.textures()[draw.textureIndices[role]];
            sources.push_back(source);view.matrices.push_back(batch.view.matrices[at]);
        }
        view.width=batch.view.width;view.height=batch.view.height;view.clear=batch.view.clear;
    }
    output.observed=true;
    need(output.geometry.capture({frame,1,81300,1},sources.data(),sources.size())==GrassCheck::Ready,
        "aggregate legacy snapshot preserves original static variant order");output.view=std::move(view);
}
static ProbePbrGeometryBatch pbrPartial(float depth,Id frame)
{
    auto result=opaque::pbrQuad(PbrMeshMode::Opaque,depth,frame,false);
    auto input=firedodo_native_test::meshFixture();
    for(unsigned at=0;at<4;++at){input.vertices[at]=result.geometry.vertices()[at];
        if(input.vertices[at].position[0]<0)input.vertices[at].position[0]=-.25f;}
    for(unsigned role=0;role<4;++role)input.textures[role]=result.geometry.textures()[role];
    auto source=input.source();source.material=result.geometry.draws()[0].material;
    need(result.geometry.capture({frame,1,81400,1},&source,1,nullptr,PbrMeshMode::Opaque)==GrassCheck::Ready,
        "PBR opaque source retains independent partial coverage");return result;
}
static void composition(pf::GPU& gpu,const std::filesystem::path& output)
{
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&
        SUCCEEDED(commands.begin()),"material composition uses direct caller command list");
    std::array<std::unique_ptr<ProbePbrGeometryFrame>,cases.size()> owners;
    std::array<std::array<local::Read,5>,cases.size()> reads;
    const std::array<unsigned,5> resourceIndices{{0,1,2,4,3}},pixelBytes{{4,4,8,8,4}};
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)
    {
        Frame frame;frame.number=82000+ordinal;frame.reset=Reset::FirstFrame;
        std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
        ProbeLegacyGeometryBatch legacy;legacy.observed=true;
        const bool mixed=ordinal==7||ordinal==8,tied=ordinal==8;
        if(ordinal==0||mixed)simple[0]=opaque::simpleQuad(TexturedMeshMode::OpaqueSimple,tied?.5f:.9f,frame.number);
        std::vector<ProbeLegacyGeometryBatch> material;
        if(ordinal==1||ordinal>=9||mixed)material.push_back(legacyBatch(LegacyMaterialAlphaMode::Opaque,
            tied?.5f:.8f,frame.number,64,true,ordinal>=9?ordinal-8:0));
        if(ordinal==2||mixed)material.push_back(legacyBatch(LegacyMaterialAlphaMode::AlphaMask,tied?.5f:.7f,frame.number));
        if(ordinal==3||mixed)material.push_back(legacyBatch(LegacyMaterialAlphaMode::Emissive,tied?.5f:.45f,frame.number));
        if(!material.empty())appendLegacy(legacy,material,frame.number);
        if(ordinal==4||mixed)pbr[0]=pbrPartial(.5f,frame.number);
        if(ordinal==5||mixed)pbr[1]=opaque::pbrQuad(PbrMeshMode::AlphaMask,tied?.5f:.4f,frame.number,false);
        if(ordinal==6||mixed)simple[1]=opaque::simpleQuad(TexturedMeshMode::AlphaMask,tied?.5f:.3f,frame.number);
        owners[ordinal]=std::make_unique<ProbePbrGeometryFrame>();std::string diagnostic;
        const auto hr=owners[ordinal]->recordMaterialScene(gpu.device.Get(),commands.list(),pbr,simple,legacy,frame,{64,64},&diagnostic);
        if(FAILED(hr))std::cerr<<cases[ordinal]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr)&&owners[ordinal]->recorded(),"SIMPLE, all legacy variants and PBR share actual native MRT/depth");
        pbr.clear();simple.clear();legacy={};material.clear();
        for(unsigned role=0;role<roles.size();++role)reads[ordinal][role].record(gpu.device.Get(),commands.list(),
            owners[ordinal]->deferred().resource(resourceIndices[role]),local::shaderRead);
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all material owners retire before raw evidence access");
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)for(unsigned role=0;role<roles.size();++role)
    {auto bytes=reads[ordinal][role].read();need(bytes.size()==std::size_t(64)*64*pixelBytes[role],"complete material native planes");
        pf::writeFile(output/(std::string("composition-")+cases[ordinal]+"-"+roles[role]+".bin"),bytes);}
}
}
