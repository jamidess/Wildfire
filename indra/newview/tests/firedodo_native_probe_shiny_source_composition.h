// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_probe_fullbright_shiny_scene.h"
namespace shiny_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
namespace bank=spatial_bank_test;
namespace local=local_source_test;
namespace bright=fullbright_source_test;
namespace material=material_source_test;
namespace opaque=opaque_source_test;
static unsigned checks=0;
static void need(bool value,const char* message){++checks;::require(value,message);}
static constexpr std::array<const char*,12> cases{{"baseline","shiny","zero-radiance","strength-low","strength-full",
    "texture-alpha-zero","swizzle","animation","far","mask-near","mask-tie","identity-rigged"}};
static constexpr std::array<const char*,6> roles{{"diffuse","specular","normal","emissive","depth","hdr"}};
struct Input
{
    std::array<GrassVertex,4> vertices{};
    std::array<std::uint32_t,12> indices{{0,1,2,2,1,3,0,2,1,2,3,1}};
    SkyTextureSnapshot texture;FullbrightShinyDrawState state;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    bool skinned=false;
    FullbrightShinyDrawSource source(Id resource) const
    {FullbrightShinyDrawSource draw;auto& geometry=draw.geometry;geometry.resource=resource;geometry.revision=1;
        geometry.vertices=vertices.data();geometry.vertexCount=4;geometry.indices=indices.data();geometry.indexCount=indices.size();
        geometry.texture=&texture;geometry.textureMatrix=animation;geometry.skinned=skinned;draw.state=state;return draw;}
};
static Input input(float depth,std::uint8_t strength=128,unsigned control=0)
{
    const auto authored=bright::input(false,depth);Input result;result.texture=authored.texture;
    result.state.colorWriteMask=7;result.state.blendEnabled=true;
    for(unsigned corner=0;corner<4;++corner)
    {auto& vertex=result.vertices[corner];vertex.position=authored.vertices[corner].position;vertex.normal={{0,0,1}};
        vertex.uv=authored.vertices[corner].uv;vertex.color=authored.vertices[corner].color;vertex.color[3]=strength;
        vertex.weights={{.25f,.25f,.25f,.25f}};}
    if(control==1)
    {for(std::size_t at=12;at<result.texture.mips[0].bytes.size();at+=16){const float zero=0;std::memcpy(result.texture.mips[0].bytes.data()+at,&zero,4);}
        result.texture.revision=skyTextureContentRevision(result.texture);}
    if(control==2)result.state.textureSwizzle={{6405,6404,6403,6406}};
    if(control==3){result.animation[0]=-1;result.animation[3]=1;}
    if(control==4)result.skinned=true;
    return result;
}
static ProbeFullbrightShinySceneBatch batch(float depth,Id frame,std::uint8_t strength=128,unsigned control=0,unsigned size=64)
{
    const auto authored=input(depth,strength,control);const auto draw=authored.source(95100+control);
    ProbeFullbrightShinySceneBatch result;result.observed=true;result.view=opaque::quadView(size);
    result.environmentTransform={{1,0,0,0,1,0,0,0,1}};
    if(authored.skinned)result.view.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    need(result.geometry.capture({frame,1,95200+control,1},&draw,1)==GrassCheck::Ready,
        "fullbright shiny retains original normal, authored strength, swizzle, UV animation and diffuse-alpha bytes");return result;
}
static SpatialProbeVolumeSnapshot volume(Id frame,bool zeroRadiance)
{
    WaterProbeInfluence global;global.sphere={{0,0,0,4096}};global.parameters={{1,zeroRadiance?0.f:1.f,1,0}};global.index={{0,-1,0,0}};
    WaterProbeInfluence local;local.sphere={{0,0,.5f,16}};local.parameters={{1,zeroRadiance?0.f:1.f,.03f,0}};
    local.index={{17,0,1,1}};local.neighbors={2};
    WaterProbeInfluence neighbor;neighbor.sphere={{0,0,.5f,16}};neighbor.parameters={{1,zeroRadiance?0.f:.7f,.03f,0}};
    neighbor.index={{4,-1,0,1}};
    std::array<std::int32_t,256> buckets;buckets.fill(1);WaterProbeVolumeSnapshot observation;
    need(observation.capture(frame,31,95300,258,{global,local,neighbor},buckets)==WaterProbeVolumeCheck::Ready,
        "source shiny control preserves exact native sparse selector and coherent reflection-loss scales");
    SpatialProbeVolumeSnapshot result;need(result.capture(frame,31,3,std::move(observation))==SpatialProbeCheck::Ready,
        "native shiny spatial control owns original selector bytes");return result;
}
static std::vector<NativeSpatialProbeElement> seeds(pf::GPU& gpu,
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,3>& producers)
{
    auto shader=std::make_shared<pf::ProducerPipeline>(gpu.device.Get());std::vector<NativeSpatialProbeElement> result(3);
    const std::array<unsigned,3> cubes{{0,17,4}};ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;
    for(unsigned at=0;at<3;++at)
    {producers[at]=std::make_unique<ReflectionProbeGpuProducer>();ReflectionProbeUpdateIdentity identity{900,901,60+at,96000+at,0,0};
        need(SUCCEEDED(producers[at]->create(gpu.device.Get(),gpu.queue.Get(),identity,config)),"real native reflected environment producer");
        const auto publication=bank::produce(*producers[at],gpu.device.Get(),shader,1,1+at*5);
        result[at]={cubes[at],publication.witness->identity,publication};}
    return result;
}
static void composition(pf::GPU& gpu,const std::filesystem::path& output)
{
    struct Owner
    {ProbePbrGeometryFrame geometry;TerrainLightingDiagnosticFrame lighting;ProbeFullbrightSceneFrame fullbright;
        ProbeFullbrightShinySceneFrame shiny;std::shared_ptr<NativeSpatialProbeResources> probes;};
    std::array<std::unique_ptr<ReflectionProbeGpuProducer>,3> producers;const auto publications=seeds(gpu,producers);
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),
        "actual source-shiny composition owns one native caller list");
    std::array<std::unique_ptr<Owner>,cases.size()> owners;std::array<std::array<local::Read,6>,cases.size()> reads;
    std::array<local::Read,6> pre;const std::array<unsigned,5> indices{{0,1,2,4,3}};
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)
    {
        Frame frame;frame.number=97000+ordinal;frame.reset=Reset::FirstFrame;
        owners[ordinal]=std::make_unique<Owner>();auto& owner=*owners[ordinal];std::string diagnostic;
        std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
        const auto legacy=material::legacyBatch(LegacyMaterialAlphaMode::Emissive,.6f,frame.number,64,false);
        auto hr=owner.geometry.recordMaterialScene(gpu.device.Get(),commands.list(),pbr,simple,legacy,frame,{64,64},&diagnostic);
        need(SUCCEEDED(hr),"original material G-buffer and shared D32 precede native shiny source");
        auto light=bright::lightingInput(frame.number);TerrainLightingParameters parameters;
        parameters.sunlight={{.4f,.5f,.65f}};parameters.ambient={{.2f,.15f,.1f}};parameters.preExposure=1;
        hr=owner.lighting.record(gpu.device.Get(),commands.list(),owner.geometry.deferred(),parameters,&diagnostic,
            nullptr,nullptr,nullptr,nullptr,nullptr,&light,true);
        need(SUCCEEDED(hr),"real material lighting creates source HDR before fullbright base/shiny/mask order");
        auto fullbright=bright::emptyBatches();fullbright[0]=bright::batch(false,.5f,frame.number);
        if(ordinal==9||ordinal==10)fullbright[1]=bright::batch(true,ordinal==10?.5f:.4f,frame.number);
        need(SUCCEEDED(owner.fullbright.create(gpu.device.Get(),fullbright,frame,{64,64},&diagnostic))&&
            SUCCEEDED(owner.fullbright.recordFamily(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),0,&diagnostic)),
            "original ordinary fullbright source family records first at equal shiny depth");
        if(!ordinal)for(unsigned role=0;role<roles.size();++role)
            pre[role].record(gpu.device.Get(),commands.list(),role==5?owner.lighting.color():owner.geometry.deferred().resource(indices[role]),
                role==5?D3D12_RESOURCE_STATE_COPY_SOURCE:local::shaderRead);
        owner.probes=std::make_shared<NativeSpatialProbeResources>();const auto selector=volume(frame.number,ordinal==2);
        need(SUCCEEDED(owner.probes->create(gpu.device.Get(),gpu.queue.Get(),selector,publications))&&
            owner.probes->record(commands.list(),gpu.queue.Get()),"only completed native probe images populate shiny reflection bindings");
        auto reflection=bright::lightingInput(frame.number);reflection.probesEnabled=true;
        reflection.environmentTransform=selector.environmentTransform();reflection.maxProbeLod=5;
        reflection.radianceScale=selector.volume().influences()[0].parameters[1];
        reflection.irradianceScale=selector.volume().influences()[0].parameters[0];
        reflection.defaultProbeCenterEye={{0,0,0}};reflection.defaultProbeRadius=4096;
        ProbeFullbrightShinySceneBatch shiny;shiny.observed=true;
        if(ordinal)shiny=batch(ordinal==8?.8f:.5f,frame.number,ordinal==2||ordinal==4?std::uint8_t(255):ordinal==3?std::uint8_t(64):std::uint8_t(128),
            ordinal==5?1u:ordinal==6?2u:ordinal==7?3u:ordinal==11?4u:0u);
        hr=owner.shiny.create(gpu.device.Get(),commands.list(),shiny,frame,{64,64},reflection,
            owner.probes->binding(reflection.radianceScale,reflection.irradianceScale),&diagnostic);
        if(FAILED(hr))std::cerr<<cases[ordinal]<<" shiny create: "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr),"typed shiny source owns same-list native spatial reflection provider");
        shiny={};reflection={};fullbright.clear();
        hr=owner.shiny.record(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),&diagnostic);
        if(FAILED(hr))std::cerr<<cases[ordinal]<<" shiny record: "<<diagnostic<<std::endl;
        need(SUCCEEDED(hr)&&SUCCEEDED(owner.fullbright.recordFamily(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3),1,&diagnostic)),
            "native shiny executes between original ordinary base and mask with shared state restoration");
        for(unsigned role=0;role<roles.size();++role)
            reads[ordinal][role].record(gpu.device.Get(),commands.list(),role==5?owner.lighting.color():owner.geometry.deferred().resource(indices[role]),
                role==5?D3D12_RESOURCE_STATE_COPY_SOURCE:local::shaderRead);
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"shiny material/native-provider owners retire before evidence reads");
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)for(unsigned role=0;role<roles.size();++role)
        pf::writeFile(output/(std::string("composition-")+cases[ordinal]+"-"+roles[role]+".bin"),reads[ordinal][role].read());
    for(unsigned role=0;role<roles.size();++role)pf::writeFile(output/(std::string("pre-base-")+roles[role]+".bin"),pre[role].read());
}
}
