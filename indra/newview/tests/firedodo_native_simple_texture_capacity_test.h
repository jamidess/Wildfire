// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_simple.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_cloud_readback.h"

#include <array>
#include <vector>
#include <cstring>
#include <cmath>
#include <iostream>

namespace firedodo_native_test
{
struct SimpleTextureCapacityFixture
{
    std::array<firedodo_native::GrassVertex,4> vertices{};
    std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::vector<firedodo_native::SkyTextureSnapshot> textures;

    explicit SimpleTextureCapacityFixture(std::size_t count):textures(count)
    {
        using namespace firedodo_native;
        const std::array<std::array<float,3>,4> positions{{
            {{-1,-1,.5f}},{{-1,1,.5f}},{{1,-1,.5f}},{{1,1,.5f}}}};
        for(unsigned n=0;n<vertices.size();++n)
        {
            vertices[n].position=positions[n]; vertices[n].normal={{0,0,1}};
            vertices[n].uv={{.5f,.5f}}; vertices[n].color={{255,255,255,255}};
        }
        for(std::size_t n=0;n<count;++n)
        {
            auto& texture=textures[n]; texture.resource=56001+n;
            texture.role=SkyTextureRole::Environment; texture.format=SkyTextureFormat::LinearRGBA32F;
            texture.filter=SkyTextureFilter::Point; texture.u=texture.v=SkyTextureWrap::Clamp;
            std::array<float,4> rgba{{.0625f,.125f,.25f,0}};
            if(n==0) rgba={{.125f,.25f,.375f,0}};
            if(n==512) rgba={{.75f,.5f,.25f,0}};
            if(n+1==GrassSnapshot::maxCaptureTextures) rgba={{.25f,.75f,.5f,0}};
            texture.mips={{1,1,std::vector<std::uint8_t>(sizeof(rgba))}};
            std::memcpy(texture.mips[0].bytes.data(),rgba.data(),sizeof(rgba));
            texture.revision=skyTextureContentRevision(texture);
        }
    }
    std::vector<firedodo_native::GrassDrawSource> sources() const
    {
        std::vector<firedodo_native::GrassDrawSource> output(textures.size());
        for(std::size_t n=0;n<output.size();++n)
        {
            auto& draw=output[n]; draw.resource=59001+n; draw.revision=1;
            draw.vertices=vertices.data(); draw.vertexCount=vertices.size();
            draw.indices=indices.data(); draw.indexCount=indices.size(); draw.texture=&textures[n];
        }
        return output;
    }
};

inline void runSimpleTextureCapacityCpu()
{
    using namespace firedodo_native;
    require(GrassSnapshot::maxTextures==512 && GrassSnapshot::maxCaptureTextures==2048 &&
        SimpleTextureCaptureLimits::maxTextures==GrassSnapshot::maxCaptureTextures,
        "Simple opt-in capacity preserves default grass/alpha texture bound");
    SimpleTextureCapacityFixture input(GrassSnapshot::maxCaptureTextures+1);
    auto sources=input.sources(); GrassSnapshot packet;
    const GrassIdentity identity{60001,1,60003,1};
    require(packet.capture(identity,sources.data(),GrassSnapshot::maxTextures)==GrassCheck::Ready &&
        packet.textures().size()==GrassSnapshot::maxTextures,"default palette admits exactly 512 unique textures");
    require(packet.capture(identity,sources.data(),513)==GrassCheck::Limit && !packet.ready() &&
        packet.draws().empty() && packet.textures().empty() && packet.vertices().empty() && packet.indices().empty(),
        "default palette rejects 513 textures atomically without lifting other passes");
    require(packet.capture(identity,sources.data(),513,nullptr,SimpleTextureCaptureLimits::maxTextures,
        SimpleTextureCaptureLimits::maxTextureBytes)==GrassCheck::Ready && packet.textures().size()==513,
        "explicit Simple policy admits the first texture beyond the old bound");
    require(packet.capture(identity,sources.data(),GrassSnapshot::maxCaptureTextures,nullptr,
        SimpleTextureCaptureLimits::maxTextures,SimpleTextureCaptureLimits::maxTextureBytes)==GrassCheck::Ready &&
        packet.draws().size()==2048 && packet.textures().size()==2048,
        "explicit Simple palette admits exact bounded draw and texture capacity");
    for(std::size_t n=0;n<packet.draws().size();++n)
        require(packet.draws()[n].textureIndex==n && packet.textures()[n].resource==input.textures[n].resource &&
            packet.textures()[n].mips[0].bytes==input.textures[n].mips[0].bytes,
            "all bounded Simple palette identities and owned bytes remain in draw order");
    auto owned=packet;
    input.textures[512].mips[0].bytes.assign(16,0); input.vertices[0].position={{9,9,9}};
    require(owned.vertices()[0].position==std::array<float,3>{{-1,-1,.5f}} &&
        owned.textures()[512].mips[0].bytes!=input.textures[512].mips[0].bytes,
        "large Simple palette owns geometry and texture bytes independently of caller mutations");
    require(packet.capture(identity,sources.data(),GrassSnapshot::maxDraws+1,nullptr,
        SimpleTextureCaptureLimits::maxTextures,SimpleTextureCaptureLimits::maxTextureBytes)==GrassCheck::Limit &&
        !packet.ready() && packet.draws().empty() && packet.textures().empty(),
        "explicit texture policy retains atomic rejection above 2048 draws");

    SimpleTextureCapacityFixture budgetFixture(2); auto budgetSources=budgetFixture.sources();
    require(packet.capture(identity,budgetSources.data(),2,nullptr,2,32)==GrassCheck::Ready &&
        packet.textures().size()==2,"exact 32-byte texture budget admits two owned 1x1 float textures");
    budgetSources.push_back(budgetSources[0]);
    require(packet.capture(identity,budgetSources.data(),3,nullptr,2,32)==GrassCheck::Ready &&
        packet.draws().size()==3 && packet.textures().size()==2 && packet.draws()[2].textureIndex==0,
        "repeated texture identity consumes neither another palette slot nor duplicate byte budget");
    require(packet.capture(identity,budgetSources.data(),3,nullptr,2,31)==GrassCheck::Limit &&
        !packet.ready() && packet.draws().empty() && packet.textures().empty() && packet.vertices().empty(),
        "one-byte-insufficient aggregate texture budget clears the previous snapshot atomically");
    require(packet.capture(identity,budgetSources.data(),2,nullptr,1,32)==GrassCheck::Limit && !packet.ready(),
        "explicit lower palette limit still rejects the next unique image atomically");
    std::cout<<"[PASS] Simple texture capacity CPU: default 512 unchanged, explicit 513/2048 owned palettes, exact unique-byte budget, deduplication and atomic limits"<<std::endl;
}

inline void runSimpleTextureCapacityGpu(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    SimpleTextureCapacityFixture input(GrassSnapshot::maxCaptureTextures);
    auto sources=input.sources(); GrassSnapshot initial;
    require(initial.capture({60101,1,60103,1},sources.data(),sources.size(),nullptr,
        SimpleTextureCaptureLimits::maxTextures,SimpleTextureCaptureLimits::maxTextureBytes)==GrassCheck::Ready,
        "GPU Simple packet owns 2048 independent tiny texture resources");
    GrassFrameView view; view.width=24; view.height=16;
    for(std::size_t n=0;n<sources.size();++n)
    {
        GrassDrawMatrices matrices;
        for(unsigned d=0;d<4;++d) matrices.modelViewProjection[d*5]=matrices.modelView[d*5]=1;
        matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1;
        matrices.modelViewProjection[3]=5; // Other valid draw resources are clipped offscreen.
        if(n==0 || n==512 || n+1==GrassSnapshot::maxCaptureTextures)
        {
            const unsigned stripe=n==0?0:n==512?1:2;
            matrices.modelViewProjection[0]=1.f/3;
            matrices.modelViewProjection[3]=static_cast<float>(stripe)*2.f/3-2.f/3;
            matrices.modelViewProjection[11]=static_cast<float>(stripe)*.25f-.25f;
        }
        view.matrices.push_back(std::move(matrices));
    }
    GrassRenderer renderer; TerrainPipelineConfig config; std::string diagnostic;
    config.colorFormat=DXGI_FORMAT_R32G32B32A32_FLOAT; // Isolate descriptor indexing from G-buffer UNORM quantization.
    const auto created=renderer.create(device,queue,config,initial,&diagnostic,TexturedMeshMode::OpaqueSimple);
    if(FAILED(created)) std::cerr<<diagnostic<<std::endl;
    require(SUCCEEDED(created),"2048-texture Simple native resource and descriptor heap creation");
    auto recordingPacket=initial;
    sources.clear(); sources.shrink_to_fit(); input.textures.clear(); input.textures.shrink_to_fit();
    input.vertices={}; input.indices={}; initial.clear();
    require(SUCCEEDED(renderer.record(recordingPacket,view)),
        "large Simple resource palette records after original producer destruction");
    recordingPacket.clear(); view={}; // Command recording owns all submitted constants/resources.
    CloudReadback color,depth;
    require(SUCCEEDED(color.create(device,renderer.output(0),24,16)) &&
        SUCCEEDED(color.record(renderer.readbackCommands(),renderer.output(0))) &&
        SUCCEEDED(depth.create(device,renderer.depthOutput(),24,16)) &&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())) &&
        SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
        "large Simple native color/depth consumer fence retires before release");
    const std::array<std::array<float,3>,3> expected{{
        {{.125f,.25f,.375f}},{{.75f,.5f,.25f}},{{.25f,.75f,.5f}}}};
    for(unsigned y:{3u,12u}) for(unsigned stripe=0;stripe<3;++stripe)
    {
        std::array<float,4> rgba{}; float z=0; const unsigned x=4+stripe*8;
        require(SUCCEEDED(color.copyRgbaPixel(x,y,rgba)) && SUCCEEDED(depth.copyR32fPixel(x,y,z)),
            "first, 513th and 2048th Simple texture pixels available");
        for(unsigned c=0;c<3;++c)
            require(std::isfinite(rgba[c]) && std::fabs(rgba[c]-expected[stripe][c])<.00001f,
                "native Simple sampler/SRV indexing above 511 preserves exact independent RGB");
        require(rgba[3]==0 && z==.25f+static_cast<float>(stripe)*.25f,
            "upper texture palette draws retain opaque-alpha behavior and distinct exact native depth");
    }
    require(renderer.resourceBuilds()==1,"large Simple palette uses the single owned resource generation");
    std::cout<<"[PASS] Simple texture capacity GPU: 2048 actual uploads, first/513th/2048th RGB and native depth after caller destruction"<<std::endl;
}
}
