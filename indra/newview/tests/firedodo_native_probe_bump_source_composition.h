// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_probe_bump_geometry.h"
#include "../firedodo_native_probe_post_bump_scene.h"
namespace bump_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;namespace local=local_source_test;namespace material=material_source_test;
namespace bright=fullbright_source_test;namespace shiny=shiny_source_test;namespace opaque=opaque_source_test;
static unsigned checks=0;static void need(bool value,const char* message){++checks;::require(value,message);}
static constexpr std::array<const char*,16> cases{{"baseline","bump","flat-normal","ignored-uv12","raw-alpha-equality","normal-swizzle",
    "emboss","emboss-uv1-loss","emboss-image-swap","offset-near","offset-far","offset-slope","interleave","grouped-control","mask-override","identity-rigged"}};
static constexpr std::array<const char*,6> roles{{"diffuse","specular","normal","emissive","depth","hdr"}};
static constexpr float syntheticDepthUnit=1.f/16777215.f;
static material::LegacyInput bumpInput(float depth,unsigned control=0)
{
    auto result=material::legacyInput(LegacyMaterialAlphaMode::Opaque,depth,false);
    result.material.hasNormalMap=true;result.material.hasSpecularMap=false;result.material.emissiveBrightness=0;
    result.material.minimumAlpha=control==3?.5f:0;result.material.alphaMode=control==3?LegacyMaterialAlphaMode::AlphaMask:LegacyMaterialAlphaMode::Opaque;
    result.textures[0]=transport_test::compositionTexture(100101,{{180,100,210,255}});
    result.textures[0].format=SkyTextureFormat::LinearRGBA32F;
    const std::array<std::array<float,4>,2> diffuse{{{{.7f,.3f,.8f,.5f}},{{.2f,.8f,.4f,control==3?.499f:1.f}}}};
    result.textures[0].mips[0]={2,1,{}};result.textures[0].mips[0].bytes.resize(sizeof(diffuse));
    std::memcpy(result.textures[0].mips[0].bytes.data(),diffuse.data(),sizeof(diffuse));
    result.textures[1]=transport_test::compositionTexture(100102,{{128,128,255,255}});
    result.textures[1].format=SkyTextureFormat::LinearRGBA32F;
    const std::array<std::array<float,4>,2> normals{{control==1?std::array<float,4>{{.5f,.5f,1,1}}:std::array<float,4>{{.7f,.3f,.9f,1}},
        control==1?std::array<float,4>{{.5f,.5f,1,1}}:std::array<float,4>{{.3f,.6f,.95f,1}}}};
    result.textures[1].mips[0]={2,1,{}};result.textures[1].mips[0].bytes.resize(sizeof(normals));
    std::memcpy(result.textures[1].mips[0].bytes.data(),normals.data(),sizeof(normals));
    for(auto& texture:result.textures)texture.revision=skyTextureContentRevision(texture);
    for(auto& vertex:result.vertices)
    {vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,1}};vertex.color={{204,153,230,control==3?std::uint8_t(64):std::uint8_t(128)}};
        vertex.weights={{.25f,.25f,.25f,.25f}};if(control==2){vertex.uv[1]={{7,13}};vertex.uv[2]={{-11,17}};}}
    if(control==4)result.material.textureSwizzles[1]={{6405,6404,6403,6406}};
    return result;
}
static ProbeBumpGeometryBatch bumpBatch(float depth,Id frame,unsigned control=0,unsigned size=64,bool rigged=false)
{
    const auto input=bumpInput(depth,control);auto draw=input.source(100110);draw.textures[2]=draw.textures[0];draw.skinned=rigged;
    ProbeBumpGeometryBatch result;result.observed=true;result.view=opaque::quadView(size);
    if(rigged)result.view.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    need(result.geometry.capture({frame,1,100111,1},&draw,1)==GrassCheck::Ready&&validBumpSnapshot(result.geometry),
        "original deferred BUMP owns dedicated two-map material bytes and raw UV0/tangent/alpha");return result;
}
struct PostInput
{
    std::array<PostBumpVertex,4> vertices{};std::array<std::uint32_t,12> indices{{0,1,2,2,1,3,0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,2> textures;PostBumpDrawState state;bool skinned=false;
    PostBumpDrawSource source(Id serial) const
    {PostBumpDrawSource draw;draw.resource=serial;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=4;
        draw.indices=indices.data();draw.indexCount=indices.size();draw.textures={{&textures[0],&textures[1]}};draw.state=state;draw.skinned=skinned;return draw;}
};
static PostInput postInput(float depth,unsigned control=0,bool rigged=false)
{
    PostInput result;result.state.polygonOffsetDepthUnit=syntheticDepthUnit;result.skinned=rigged;
    const auto quad=bright::input(false,depth);
    for(unsigned corner=0;corner<4;++corner)
    {auto& vertex=result.vertices[corner];vertex.position=quad.vertices[corner].position;vertex.uv0=quad.vertices[corner].uv;
        vertex.uv1={{1-vertex.uv0[0],vertex.uv0[1]}};vertex.weights={{.25f,.25f,.25f,.25f}};
        if(control==1)vertex.uv1=vertex.uv0;if(control==5)vertex.position[2]+=.02f*vertex.position[0];}
    for(unsigned role=0;role<2;++role)
    {auto& texture=result.textures[role];texture=transport_test::compositionTexture(100200+role,{{0,0,0,255}});texture.format=SkyTextureFormat::LinearRGBA32F;
        const std::array<std::array<float,4>,2> pixels{{{{.2f,.4f,.6f,role?.1f:.3f}},{{.7f,.5f,.3f,role?.6f:.8f}}}};
        texture.mips[0]={2,1,{}};texture.mips[0].bytes.resize(sizeof(pixels));std::memcpy(texture.mips[0].bytes.data(),pixels.data(),sizeof(pixels));
        if(control==6||control==7)
        {const std::array<float,4> value{{.2f,.4f,.6f,role?.5f:control==6?.75f:.25f}};
            texture.mips[0]={1,1,{}};texture.mips[0].bytes.resize(sizeof(value));std::memcpy(texture.mips[0].bytes.data(),value.data(),sizeof(value));}
        texture.revision=skyTextureContentRevision(texture);}
    if(control==2)std::swap(result.textures[0],result.textures[1]);return result;
}
static ProbePostBumpSceneBatch postBatch(float depth,Id frame,unsigned control=0,unsigned size=64)
{
    const auto input=postInput(depth,control);const auto source=input.source(100210);
    ProbePostBumpSceneBatch result;result.observed=true;result.view=opaque::quadView(size);
    need(result.geometry.capture({frame,1,100211,1},&source,1)==GrassCheck::Ready,
        "original POST_BUMP owns both image/UV streams and explicit synthetic depth-offset coefficient");return result;
}
static ProbeFullbrightShinySceneBatch interleavedShiny(Id frame)
{
    std::array<shiny::Input,2> assets{{shiny::input(.5f,64),shiny::input(.5f,128,4)}};
    for(auto& vertex:assets[1].vertices)vertex.color={{130,230,70,128}};
    const std::array<FullbrightShinyDrawSource,2> draws{{assets[0].source(100300),assets[1].source(100301)}};
    ProbeFullbrightShinySceneBatch result;result.observed=true;result.environmentTransform={{1,0,0,0,1,0,0,0,1}};
    result.view=opaque::quadView(64);result.view.matrices.push_back(result.view.matrices[0]);
    result.view.matrices[1].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    need(result.geometry.capture({frame,1,100302,1},draws.data(),draws.size())==GrassCheck::Ready,
        "interleave control owns distinct static and identity-rigged shiny draws");return result;
}
static ProbePostBumpSceneBatch interleavedPost(Id frame)
{
    const std::array<PostInput,2> assets{{postInput(.5f,6),postInput(.5f,7,true)}};
    const std::array<PostBumpDrawSource,2> draws{{assets[0].source(100310),assets[1].source(100311)}};
    ProbePostBumpSceneBatch result;result.observed=true;result.view=opaque::quadView(64);result.view.matrices.push_back(result.view.matrices[0]);
    result.view.matrices[1].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    need(result.geometry.capture({frame,1,100312,1},draws.data(),draws.size())==GrassCheck::Ready,
        "interleave POST factors1.5/static and0.5/rigged retain original physical phase order");return result;
}
static void composition(pf::GPU& gpu,const std::filesystem::path& output)
{
    struct Owner
    {ProbePbrGeometryFrame geometry;TerrainLightingDiagnosticFrame lighting;ProbeBumpPostSceneFrame post;
        std::shared_ptr<NativeSpatialProbeResources> probes;FullbrightSceneRecorder groupedBase;FullbrightShinySceneRecorder groupedShiny;PostBumpSceneRecorder groupedPost;};
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,3> producers;const auto publications=shiny::seeds(gpu,producers);
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),"bump component caller direct list");
    std::array<std::unique_ptr<Owner>,cases.size()> owners;std::array<std::array<local::Read,6>,cases.size()> reads;
    std::array<local::Read,6> riggedEndpoint;const std::array<unsigned,5> indices{{0,1,2,4,3}};
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)
    {
        Frame frame;frame.number=100400+ordinal;frame.reset=Reset::FirstFrame;owners[ordinal]=std::make_unique<Owner>();auto& owner=*owners[ordinal];std::string diagnostic;
        std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
        const auto legacy=material::legacyBatch(LegacyMaterialAlphaMode::Emissive,.8f,frame.number,64,false);
        ProbeBumpGeometryBatch bump;bump.observed=true;
        if(ordinal)bump=bumpBatch(.5f,frame.number,ordinal==2?1u:ordinal==3?2u:ordinal==4?3u:ordinal==5?4u:0u,64,ordinal==15);
        auto hr=owner.geometry.recordBumpScene(gpu.device.Get(),commands.list(),pbr,simple,legacy,bump,frame,{64,64},&diagnostic);
        if(FAILED(hr))std::cerr<<cases[ordinal]<<" geometry: "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr),"dedicated deferred BUMP enters shared original material/depth scene");
        auto light=bright::lightingInput(frame.number);TerrainLightingParameters parameters;parameters.sunlight={{.4f,.5f,.65f}};parameters.ambient={{.2f,.15f,.1f}};parameters.preExposure=1;
        hr=owner.lighting.record(gpu.device.Get(),commands.list(),owner.geometry.deferred(),parameters,&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,&light,true);
        need(SUCCEEDED(hr),"actual shared material lighting precedes source emboss and shiny");
        owner.probes=std::make_shared<NativeSpatialProbeResources>();const auto selector=shiny::volume(frame.number,false);
        need(SUCCEEDED(owner.probes->create(gpu.device.Get(),gpu.queue.Get(),selector,publications))&&owner.probes->record(commands.list(),gpu.queue.Get()),"post sequence owns completed native spatial reflection images");
        auto reflection=bright::lightingInput(frame.number);reflection.probesEnabled=true;reflection.environmentTransform=selector.environmentTransform();reflection.maxProbeLod=5;
        reflection.radianceScale=selector.volume().influences()[0].parameters[1];reflection.irradianceScale=selector.volume().influences()[0].parameters[0];
        auto fullbright=bright::emptyBatches();fullbright[0]=bright::batch(false,.7f,frame.number);if(ordinal==14)fullbright[1]=bright::batch(true,.5f,frame.number);
        ProbeFullbrightShinySceneBatch shinyBatch;shinyBatch.observed=true;ProbePostBumpSceneBatch post;post.observed=true;
        if(ordinal>=12&&ordinal<=14){shinyBatch=interleavedShiny(frame.number);post=interleavedPost(frame.number);}
        else if(ordinal>=6&&ordinal<=11)post=postBatch(ordinal==9?(std::nextafter)(.5f,1.f):ordinal==10?.5f+4*syntheticDepthUnit:.5f,
            frame.number,ordinal==7?1u:ordinal==8?2u:ordinal==11?5u:0u);
        const auto binding=owner.probes->binding(reflection.radianceScale,reflection.irradianceScale);
        if(ordinal==13)
        {
            need(SUCCEEDED(owner.groupedBase.create(gpu.device.Get(),fullbright[0].geometry,fullbright[0].view,&diagnostic))&&
                SUCCEEDED(owner.groupedShiny.create(gpu.device.Get(),shinyBatch.geometry,shinyBatch.view,&diagnostic,&reflection,nullptr,nullptr,binding,commands.list()))&&
                SUCCEEDED(owner.groupedPost.create(gpu.device.Get(),post.geometry,post.view,&diagnostic)),"wrong grouped control still uses original canonical native shader/input recorders");
            reflection_probe_source_detail::transition(commands.list(),owner.lighting.color(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
            reflection_probe_source_detail::transition(commands.list(),owner.geometry.deferred().resource(3),local::shaderRead,D3D12_RESOURCE_STATE_DEPTH_WRITE);
            need(SUCCEEDED(owner.groupedBase.record(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),64,64))&&
                SUCCEEDED(owner.groupedShiny.record(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),64,64)),"grouped negative draws static and weighted shiny before both emboss phases");
            for(unsigned role=0;role<roles.size();++role)riggedEndpoint[role].record(gpu.device.Get(),commands.list(),role==5?owner.lighting.color():owner.geometry.deferred().resource(indices[role]),
                role==5?D3D12_RESOURCE_STATE_RENDER_TARGET:role==4?D3D12_RESOURCE_STATE_DEPTH_WRITE:local::shaderRead);
            need(SUCCEEDED(owner.groupedPost.record(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),64,64)),"wrong grouped control records actual static then weighted emboss last");
            reflection_probe_source_detail::transition(commands.list(),owner.geometry.deferred().resource(3),D3D12_RESOURCE_STATE_DEPTH_WRITE,local::shaderRead);
            reflection_probe_source_detail::transition(commands.list(),owner.lighting.color(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        }
        else
        {
            hr=owner.post.create(gpu.device.Get(),commands.list(),fullbright,shinyBatch,post,frame,{64,64},reflection,binding,&diagnostic);
            if(FAILED(hr))std::cerr<<cases[ordinal]<<" post create: "<<diagnostic<<std::endl;
            need(SUCCEEDED(hr),"combined source post owner retains true static/weighted interleave and original source states");
            hr=owner.post.record(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),&diagnostic);
            if(FAILED(hr))std::cerr<<cases[ordinal]<<" post record: "<<diagnostic<<std::endl;
            need(SUCCEEDED(hr),"source post sequence preserves authoritative shared targets without clears");
        }
        for(unsigned role=0;role<roles.size();++role)reads[ordinal][role].record(gpu.device.Get(),commands.list(),role==5?owner.lighting.color():owner.geometry.deferred().resource(indices[role]),
            role==5?D3D12_RESOURCE_STATE_COPY_SOURCE:local::shaderRead);
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"bump original data and native feedback owners retire before reads");
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)for(unsigned role=0;role<roles.size();++role)
        pf::writeFile(output/(std::string("composition-")+cases[ordinal]+"-"+roles[role]+".bin"),reads[ordinal][role].read());
    for(unsigned role=0;role<roles.size();++role)pf::writeFile(output/(std::string("pre-rigged-shiny-")+roles[role]+".bin"),riggedEndpoint[role].read());
}
}
