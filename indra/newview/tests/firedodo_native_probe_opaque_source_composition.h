// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Test-owned inputs and raw readbacks. No GL context or rendered input image.
namespace opaque_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
namespace local=local_source_test;
static unsigned checks=0;
static void need(bool value,const char* message){++checks;::require(value,message);}
static GrassFrameView quadView(unsigned size)
{
    GrassFrameView view;view.width=view.height=size;
    view.matrices.push_back(firedodo_native_test::meshMatrices());return view;
}
static SkyTextureSnapshot simpleImage(bool mask)
{
    auto texture=transport_test::compositionTexture(mask?70020:70010,
        mask?std::array<std::uint8_t,4>{{195,80,155,255}}:std::array<std::uint8_t,4>{{60,190,100,160}});
    if(mask)
    {
        // UV v=1 at the top of the D3D viewport; row zero is the bottom half.
        texture.mips[0]={1,2,{195,80,155,255,195,80,155,0}};
        texture.revision=skyTextureContentRevision(texture);
    }
    return texture;
}
static ProbeSimpleGeometryBatch simpleQuad(TexturedMeshMode mode,float depth,Id frame,unsigned size=64)
{
    const bool mask=mode==TexturedMeshMode::AlphaMask;
    std::array<GrassVertex,4> vertices{};
    const std::array<std::array<float,2>,4> corners{{{{-1,-1}},{{-1,1}},{{1,-1}},{{1,1}}}};
    // Include both winding orders; the SIMPLE pipeline culls one side and the
    // fixture does not couple its coverage proof to a front-face convention.
    const std::array<std::uint32_t,12> indices{{0,2,1,2,3,1,0,1,2,2,1,3}};
    for(unsigned index=0;index<vertices.size();++index)
    {
        auto& vertex=vertices[index];vertex.position={{corners[index][0],corners[index][1],depth}};
        vertex.normal=mask?std::array<float,3>{{.3f,-.2f,.93f}}:std::array<float,3>{{-.2f,.4f,.89f}};
        vertex.uv={{(corners[index][0]+1)*.5f,(corners[index][1]+1)*.5f}};
        vertex.color={{255,255,255,mask?std::uint8_t(255):std::uint8_t(160)}};
    }
    auto image=simpleImage(mask);GrassDrawSource draw;draw.resource=mask?70021:70011;draw.revision=1;
    draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();
    draw.texture=&image;draw.alphaCutoff=.5f;
    ProbeSimpleGeometryBatch result;result.mode=mode;result.observed=true;result.view=quadView(size);
    need(result.geometry.capture({frame,1,mask?70023u:70013u,1},&draw,1)==GrassCheck::Ready,
        "simple source owns original vertices, point image and winding triangles");
    return result;
}
static ProbePbrGeometryBatch pbrQuad(PbrMeshMode mode,float depth,Id frame,bool partial)
{
    auto result=transport_test::compositionBatch(mode,depth,frame);
    if(!partial)return result;
    auto fixture=firedodo_native_test::meshFixture();
    const auto& old=result.geometry;
    fixture.vertices={{old.vertices()[0],old.vertices()[1],old.vertices()[2],old.vertices()[3]}};
    for(auto& vertex:fixture.vertices)if(vertex.position[0]<0)vertex.position[0]=-.5f;
    for(unsigned role=0;role<4;++role)fixture.textures[role]=old.textures()[role];
    auto source=fixture.source();source.material.minimumAlpha=-1;source.material.doubleSided=true;
    source.material.emissiveColor={{1.5f,.8f,1.2f}};source.material.roughnessFactor=.8f;source.material.metallicFactor=.25f;
    need(result.geometry.capture({frame,1,70031,1},&source,1,nullptr,mode)==GrassCheck::Ready,
        "partial PBR opaque quad owns exact three-quarter viewport coverage");return result;
}
static void emptyFamilies(std::vector<ProbePbrGeometryBatch>& pbr,std::vector<ProbeSimpleGeometryBatch>& simple)
{
    pbr={{PbrMeshMode::Opaque,true,{},{}},{PbrMeshMode::AlphaMask,true,{},{}}};
    simple={{TexturedMeshMode::OpaqueSimple,true,{},{}},{TexturedMeshMode::AlphaMask,true,{},{}}};
}
static constexpr std::array<const char*,6> compositionCases{{"simple-opaque","pbr-opaque","pbr-mask","simple-mask","mixed","tie"}};
static constexpr std::array<const char*,5> roleNames{{"diffuse","specular","normal","emissive","depth"}};
static void composition(pf::GPU& gpu,const std::filesystem::path& output)
{
    const std::array<unsigned,5> resourceIndices{{0,1,2,4,3}};
    const std::array<unsigned,5> pixelBytes{{4,4,8,8,4}};
    CloudCommandContext commands;need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get()))&&SUCCEEDED(commands.begin()),
        "mixed composition records only on caller direct queue");
    std::array<std::unique_ptr<ProbePbrGeometryFrame>,6> owners;
    std::array<std::array<local::Read,5>,6> reads;
    for(unsigned ordinal=0;ordinal<compositionCases.size();++ordinal)
    {
        Frame frame;frame.number=71000+ordinal;frame.reset=Reset::FirstFrame;
        std::vector<ProbePbrGeometryBatch> pbr;std::vector<ProbeSimpleGeometryBatch> simple;emptyFamilies(pbr,simple);
        const bool tied=ordinal==5,mixed=ordinal>=4;
        if(ordinal==0||mixed)simple[0]=simpleQuad(TexturedMeshMode::OpaqueSimple,tied?.6f:.8f,frame.number);
        if(ordinal==1||mixed)pbr[0]=pbrQuad(PbrMeshMode::Opaque,.6f,frame.number,!tied);
        if(ordinal==2||mixed)pbr[1]=pbrQuad(PbrMeshMode::AlphaMask,tied?.6f:.4f,frame.number,false);
        if(ordinal==3||mixed)simple[1]=simpleQuad(TexturedMeshMode::AlphaMask,tied?.6f:.2f,frame.number);
        owners[ordinal]=std::make_unique<ProbePbrGeometryFrame>();std::string diagnostic;
        const auto result=owners[ordinal]->recordMixed(gpu.device.Get(),commands.list(),pbr,simple,frame,{64,64},&diagnostic);
        if(FAILED(result))std::cerr<<"mixed composition "<<compositionCases[ordinal]<<": "<<diagnostic<<std::endl;
        need(SUCCEEDED(result)&&owners[ordinal]->recorded(),"four physical families share one native depth and MRT scene");
        pbr.clear();simple.clear();
        need(owners[ordinal]->batches().size()==2&&owners[ordinal]->simpleBatches().size()==2,
            "recorded mixed owner retains observed empty and real source batches after caller release");
        for(unsigned role=0;role<roleNames.size();++role)
            reads[ordinal][role].record(gpu.device.Get(),commands.list(),owners[ordinal]->deferred().resource(resourceIndices[role]),local::shaderRead);
    }
    need(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"all mixed owners and readbacks retire before evidence read");
    for(unsigned ordinal=0;ordinal<compositionCases.size();++ordinal)for(unsigned role=0;role<roleNames.size();++role)
    {
        const auto pixels=reads[ordinal][role].read();need(pixels.size()==std::size_t(64)*64*pixelBytes[role],
            "all native material/depth pixels are tightly packed and preserved");
        pf::writeFile(output/(std::string("composition-")+compositionCases[ordinal]+"-"+roleNames[role]+".bin"),pixels);
    }
}
}
