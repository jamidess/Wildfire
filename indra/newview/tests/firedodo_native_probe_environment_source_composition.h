// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_probe_environment.h"
#include "../firedodo_native_probe_environment_sky.h"
namespace environment_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;namespace local=local_source_test;namespace opaque=opaque_source_test;
namespace material=material_source_test;namespace bright=fullbright_source_test;
static unsigned checks=0;static void need(bool value,const char* message){++checks;::require(value,message);}
static constexpr std::array<const char*,16> cases{{"sky-only","sky-depth-reset","simple","terrain-legacy","terrain-pbr","grass","tree",
    "terrain-grass-tree","opaque-before-terrain","opaque-before-grass","pbr-mask","pbr-mask-after-grass",
    "tree-after-pbr-mask","simple-mask","simple-mask-after-tree","opaque-front"}};
static constexpr std::array<const char*,6> roles{{"diffuse","specular","normal","emissive","depth","hdr"}};
static std::array<float,16> identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static SkyUniformSnapshot skyUniforms()
{
    return captureSkyUniforms([](const SkyUniformDefinition& definition,std::array<float,9>& value){
        const std::string name=definition.name;
        if(name=="lightnorm")value={0,.8f,.6f};
        else if(name=="sunlight_color"||name=="moonlight_color")value={.4f,.36f,.32f};
        else if(name=="ambient_color")value={.15f,.18f,.22f};
        else if(name=="blue_horizon")value={.07f,.10f,.14f};
        else if(name=="blue_density")value={.01f,.015f,.025f};
        else if(name=="sun_up_factor"||name=="cube_snapshot")value[0]=1;
        else if(name=="haze_horizon")value[0]=.08f;
        else if(name=="haze_density")value[0]=.05f;
        else if(name=="density_multiplier")value[0]=.001f;
        else if(name=="distance_multiplier"||name=="sun_moon_glow_factor"||name=="sky_hdr_scale"||name=="cloud_scale")value[0]=1;
        else if(name=="max_y")value[0]=800;
        else if(name=="glow")value={.2f,.5f,-.5f};
        else if(name=="env_mat")value={1,0,0,0,1,0,0,0,1};
        return SkyUniformStatus::Captured;
    });
}
static SkyTextureSnapshot lookup(SkyTextureRole role,Id resource,std::array<float,4> pixel)
{
    auto result=transport_test::compositionTexture(resource,{{0,0,0,255}});result.role=role;result.format=SkyTextureFormat::LinearRGBA32F;
    result.mips[0]={1,1,{}};result.mips[0].bytes.resize(sizeof(pixel));std::memcpy(result.mips[0].bytes.data(),pixel.data(),sizeof(pixel));
    result.revision=skyTextureContentRevision(result);return result;
}
static ProbeEnvironmentBatch emptyEnvironment(const ReflectionProbeFaceObservation& observation)
{
    ProbeEnvironmentBatch result;result.observed=true;result.skyPolicy={observation.frame,observation.extent,1,0};
    for(auto& census:result.census)census={true,true,false,0,0};
    if(observation.phase==ReflectionProbeSourcePhase::Direct)
        result.census[static_cast<unsigned>(ProbeEnvironmentFamily::Clouds)]={false,true,true,0,0};
    return result;
}
static void setCensus(ProbeEnvironmentBatch& batch,ProbeEnvironmentFamily family,std::size_t draws)
{batch.census[static_cast<unsigned>(family)]={true,true,false,draws,draws};}
static void addSky(ProbeEnvironmentBatch& batch,const ReflectionProbeFaceObservation& observation,bool cube)
{
    ReflectionProbeSourceSkyDomeDraw dome;dome.sample.frame=observation.frame;dome.sample.geometryRevision=110001;
    dome.sample.modelView=observation.view;dome.sample.projection=observation.projection;
    for(unsigned column=0;column<4;++column)dome.sample.projection[column*4+2]=.99999f*dome.sample.projection[column*4+3];
    dome.sample.effectiveUniforms=skyUniforms();dome.sample.textures[1]=lookup(SkyTextureRole::Rainbow,110002,{{.01f,.02f,.03f,1}});
    dome.sample.textures[2]=lookup(SkyTextureRole::Halo,110003,{{.02f,.01f,.01f,1}});
    SkyGeometrySource geometry;geometry.vertices.resize(4);geometry.indices={0,1,2,3};
    const std::array<std::array<float,2>,4> corners{{{{-1,-1}},{{-1,1}},{{1,-1}},{{1,1}}}};
    for(unsigned corner=0;corner<4;++corner)
    {
        auto& vertex=geometry.vertices[corner];const float x=corners[corner][0]*(cube?30.f:1.f),y=corners[corner][1]*(cube?30.f:1.f),z=cube?-30.f:-.5f;
        const auto& view=observation.view;
        vertex.position[0]=view[0]*x+view[1]*y+view[2]*z;
        vertex.position[1]=view[4]*x+view[5]*y+view[6]*z;
        vertex.position[2]=view[8]*x+view[9]*y+view[10]*z;
        vertex.uv[0]=(corners[corner][0]+1)*.5f;vertex.uv[1]=(corners[corner][1]+1)*.5f;
    }
    dome.geometry.push_back(std::move(geometry));batch.skyDomes.push_back(std::move(dome));setCensus(batch,ProbeEnvironmentFamily::SkyDome,1);
}
static ReflectionProbeFaceObservation componentObservation(Id frame)
{
    ReflectionProbeUpdateConfig config;config.resolution=64;config.probeLevel=3;config.sourceDomain=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry;
    need(frame<=UINT_MAX,"component frame fits native producer fixture ordinal");
    auto result=pf::producerObservation(config,static_cast<unsigned>(frame),0,0);result.frame=frame;result.extent={64,64};result.origin={{0,0,0}};
    result.view=identity();result.projection=identity();result.projection[10]=2;result.projection[14]=-1;return result;
}
static std::array<std::array<float,3>,4> quadPositions(float depth)
{return {{{{-1,-1,depth}},{{-1,1,depth}},{{1,-1,depth}},{{1,1,depth}}}};}
static ReflectionProbeSourceTerrainBatch terrainBatch(Id frame,bool pbr,const std::vector<std::array<std::array<float,3>,4>>& positions,
    const std::vector<std::array<float,3>>& normals,const GrassFrameView& view)
{
    TerrainMaterialState state;state.mode=pbr?TerrainMode::PbrMaterials:TerrainMode::LegacyTextures;state.pbrDetailMode=-4;
    std::array<TerrainTexture,5> images;
    for(unsigned index=0;index<images.size();++index)
    {
        auto& texture=images[index];texture.resource=110100+index+(pbr?10:0);texture.role=index==4?TerrainTextureRole::AlphaRamp:
            static_cast<TerrainTextureRole>(unsigned(pbr?TerrainTextureRole::BaseColor0:TerrainTextureRole::LegacyDetail0)+index);
        texture.filter=TerrainTextureFilter::Point;texture.u=texture.v=TerrainTextureWrap::Clamp;
        const std::vector<std::uint8_t> pixel=index==4?std::vector<std::uint8_t>{0,0,0,255}:
            pbr?std::vector<std::uint8_t>{180,65,35,255}:std::vector<std::uint8_t>{40,160,210,255};
        texture.mips={{1,1,pixel}};texture.revision=terrainTextureContentRevision(texture);
    }
    std::vector<std::array<TerrainVertex,4>> vertices(positions.size());std::vector<TerrainDrawSource> draws(positions.size());
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned index=0;index<draws.size();++index)
    {
        for(unsigned corner=0;corner<4;++corner)
        {auto& vertex=vertices[index][corner];vertex.position=positions[index][corner];vertex.normal=normals[index];vertex.tangent={{1,0,0,1}};vertex.uv1={{.5f,.5f}};}
        auto& draw=draws[index];draw.resource=110120+index;draw.revision=1;draw.vertices=vertices[index].data();draw.vertexCount=4;
        draw.indices=indices.data();draw.indexCount=indices.size();draw.selectedIndexCount=static_cast<std::uint32_t>(indices.size());
    }
    ReflectionProbeSourceTerrainBatch result;
    need(result.snapshot.capture({frame,1,110130,1},state,images.data(),images.size(),draws.data(),draws.size())==TerrainCheck::Ready,"native world terrain owns original material images and every face");
    result.view.width=view.width;result.view.height=view.height;
    for(const auto& original:view.matrices)
    {TerrainDrawMatrices matrices;matrices.modelView=original.modelView;matrices.modelViewProjection=original.modelViewProjection;matrices.normalTransform=original.modelView;result.view.matrices.push_back(matrices);}
    return result;
}
static ProbeEnvironmentGrassBatch grassBatch(Id frame,const std::vector<std::array<std::array<float,3>,4>>& positions,
    const std::vector<std::array<float,3>>& normals,const GrassFrameView& view,bool allOpaque=false)
{
    const std::array<std::array<float,4>,2> pixels{{{{.7f,.2f,.4f,.5f}},{{.3f,.8f,.2f,allOpaque?1.f:.499f}}}};
    auto texture=lookup(SkyTextureRole::Environment,110200,{{0,0,0,1}});texture.mips[0]={2,1,{}};
    texture.mips[0].bytes.resize(sizeof(pixels));std::memcpy(texture.mips[0].bytes.data(),pixels.data(),sizeof(pixels));texture.revision=skyTextureContentRevision(texture);
    std::vector<std::array<GrassVertex,4>> vertices(positions.size());std::vector<GrassDrawSource> draws(positions.size());
    const std::array<std::uint32_t,12> indices{{0,2,1,2,3,1,0,1,2,2,1,3}};
    for(unsigned index=0;index<draws.size();++index)
    {
        for(unsigned corner=0;corner<4;++corner)
        {auto& vertex=vertices[index][corner];vertex.position=positions[index][corner];vertex.normal=normals[index];
            vertex.uv={{corner>=2?1.f:0.f,corner%2?1.f:0.f}};vertex.color={{255,255,255,255}};}
        auto& draw=draws[index];draw.resource=110210+index;draw.revision=1;draw.vertices=vertices[index].data();draw.vertexCount=4;
        draw.indices=indices.data();draw.indexCount=indices.size();draw.texture=&texture;draw.alphaCutoff=.5f;
    }
    ProbeEnvironmentGrassBatch result;result.view=view;
    need(result.geometry.capture({frame,1,110220,1},draws.data(),draws.size())==GrassCheck::Ready,"native grass retains raw cutoff equality and rejected texel without preflattening");return result;
}
static ProbeEnvironmentTreeBatch treeBatch(Id frame,const std::vector<std::array<std::array<float,3>,4>>& positions,
    const std::vector<std::array<float,3>>& normals,const GrassFrameView& view,bool allOpaque=false)
{
    const std::array<std::array<float,4>,2> pixels{{{{.2f,.4f,.8f,.5f}},{{.9f,.6f,.1f,allOpaque?1.f:.499f}}}};
    auto texture=lookup(SkyTextureRole::Environment,110300,{{0,0,0,1}});texture.mips[0]={1,2,{}};
    texture.mips[0].bytes.resize(sizeof(pixels));std::memcpy(texture.mips[0].bytes.data(),pixels.data(),sizeof(pixels));texture.revision=skyTextureContentRevision(texture);
    std::vector<std::array<TreeVertex,4>> vertices(positions.size());std::vector<TreeDrawSource> draws(positions.size());
    const std::array<std::uint32_t,12> indices{{0,2,1,2,3,1,0,1,2,2,1,3}};
    for(unsigned index=0;index<draws.size();++index)
    {
        for(unsigned corner=0;corner<4;++corner)
        {auto& vertex=vertices[index][corner];vertex.position=positions[index][corner];vertex.normal=normals[index];vertex.uv={{corner>=2?1.f:0.f,corner%2?1.f:0.f}};}
        auto& draw=draws[index];draw.resource=110310+index;draw.revision=1;draw.vertices=vertices[index].data();draw.vertexCount=4;
        draw.indices=indices.data();draw.indexCount=indices.size();draw.model=draw.previousModel=identity();
    }
    TreeGeometrySnapshot geometry;const TreeIdentity id{frame,1,110320,1};need(geometry.capture(id,draws.data(),draws.size())==TreeCheck::Ready,"native trees own independent original face geometry");
    ProbeEnvironmentTreeBatch result;need(result.geometry.capture(id,{},texture,geometry)==TreeCheck::Ready,"native trees own original cutoff image");
    result.view.width=view.width;result.view.height=view.height;
    for(const auto& original:view.matrices)
    {TreeDrawMatrices matrices;matrices.modelView=original.modelView;matrices.modelViewProjection=original.modelViewProjection;matrices.normalTransform=original.normalTransform;result.view.matrices.push_back(matrices);}
    return result;
}
static void composition(pf::GPU& gpu,const std::filesystem::path& output)
{
    struct Owner{ProbeEnvironmentSkyFrame sky;ProbePbrGeometryFrame geometry;TerrainLightingDiagnosticFrame lighting;};
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),"environment components record on one caller list");
    std::array<std::unique_ptr<Owner>,cases.size()> owners;std::array<std::array<local::Read,6>,cases.size()> reads;
    const std::array<unsigned,5> resourceIndices{{0,1,2,4,3}};
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)
    {
        Frame frame;frame.number=110400+ordinal;frame.reset=Reset::FirstFrame;const auto observation=componentObservation(frame.number);
        auto environment=emptyEnvironment(observation);addSky(environment,observation,false);
        auto view=opaque::quadView(64);const std::vector<std::array<float,3>> normal{{{0,0,1}}};
        const std::vector<std::array<std::array<float,3>,4>> positions{quadPositions(ordinal==15?.75f:.5f)};
        std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;opaque::emptyFamilies(pbr,simple);
        ProbeLegacyGeometryBatch legacy;legacy.observed=true;ProbeBumpGeometryBatch bump;bump.observed=true;
        if(ordinal)simple[0]=opaque::simpleQuad(TexturedMeshMode::OpaqueSimple,ordinal==1?(std::nextafter)(1.f,0.f):ordinal==8||ordinal==9?.5f:ordinal==15?.25f:.8f,frame.number);
        if(ordinal==3||ordinal==4||ordinal==7||ordinal==8||ordinal==15)
        {environment.terrain.push_back(terrainBatch(frame.number,ordinal==4,positions,normal,view));setCensus(environment,ProbeEnvironmentFamily::Terrain,1);}
        if(ordinal==5||ordinal==7||ordinal==9||ordinal==11||ordinal==15)
        {environment.grass.push_back(grassBatch(frame.number,positions,normal,view));setCensus(environment,ProbeEnvironmentFamily::Grass,1);}
        if(ordinal==6||ordinal==7||ordinal==12||ordinal==14||ordinal==15)
        {environment.trees.push_back(treeBatch(frame.number,positions,normal,view));setCensus(environment,ProbeEnvironmentFamily::Tree,1);}
        if(ordinal==8)pbr[0]=opaque::pbrQuad(PbrMeshMode::Opaque,.5f,frame.number,false);
        if(ordinal==10||ordinal==11||ordinal==12)pbr[1]=opaque::pbrQuad(PbrMeshMode::AlphaMask,.5f,frame.number,false);
        if(ordinal==13||ordinal==14)simple[1]=opaque::simpleQuad(TexturedMeshMode::AlphaMask,.5f,frame.number);
        owners[ordinal]=std::make_unique<Owner>();auto& owner=*owners[ordinal];std::string diagnostic;
        auto hr=owner.sky.record(gpu.device.Get(),commands.list(),environment,observation,&diagnostic);
        if(FAILED(hr))std::cerr<<cases[ordinal]<<" sky: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"original sky records before world on private sky D24");
        hr=owner.geometry.recordEnvironmentScene(gpu.device.Get(),commands.list(),pbr,simple,legacy,bump,environment,frame,{64,64},&diagnostic,true);
        if(FAILED(hr))std::cerr<<cases[ordinal]<<" world: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"objects and all three world families share one MRT generation and world depth");
        auto light=bright::lightingInput(frame.number);TerrainLightingParameters parameters;parameters.sunlight={{.4f,.5f,.65f}};parameters.ambient={{.2f,.15f,.1f}};parameters.preExposure=1;
        hr=owner.lighting.record(gpu.device.Get(),commands.list(),owner.geometry.deferred(),parameters,&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,&light,true);
        need(SUCCEEDED(hr),"exactly one shared material lighting pass follows all world families");
        hr=owner.sky.compose(commands.list(),owner.lighting.color(),owner.geometry.deferred().resource(3));
        if(FAILED(hr))std::cerr<<cases[ordinal]<<" combine: "<<diagnostic<<std::endl;need(SUCCEEDED(hr),"sky combines only through world depth1 and preserves covered HDR");
        for(unsigned role=0;role<roles.size();++role)reads[ordinal][role].record(gpu.device.Get(),commands.list(),role==5?owner.lighting.color():owner.geometry.deferred().resource(resourceIndices[role]),
            role==5?D3D12_RESOURCE_STATE_COPY_SOURCE:local::shaderRead);
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all coherent environment owners retire before original typed readback");
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)for(unsigned role=0;role<roles.size();++role)
        pf::writeFile(output/(std::string("composition-")+cases[ordinal]+"-"+roles[role]+".bin"),reads[ordinal][role].read());
}
}
