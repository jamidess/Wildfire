// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Included after the transport harness defines probe_filter_test::GPU and
// includes local_source_test::Read. These are native G-buffer controls only;
// they do not execute a viewer capture or certify complete scene coverage.
#pragma once

#include "../firedodo_native_probe_pbr_geometry.h"
#include "../firedodo_native_cloud_commands.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace transport_test
{
static firedodo_native::SkyTextureSnapshot compositionTexture(firedodo_native::Id resource,
    const std::array<std::uint8_t,4>& color,bool alphaSplit=false)
{
    using namespace firedodo_native;
    SkyTextureSnapshot texture;texture.resource=resource;texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::LinearRGBA8;texture.filter=SkyTextureFilter::Point;
    texture.u=texture.v=SkyTextureWrap::Clamp;
    SkyTextureMip mip;mip.width=alphaSplit?2u:1u;mip.height=1;mip.bytes.resize(mip.width*4);
    for(unsigned x=0;x<mip.width;++x)for(unsigned component=0;component<4;++component)
        mip.bytes[x*4+component]=static_cast<std::uint8_t>(
            alphaSplit && component==3?(x?255u:0u):color[component]);
    texture.mips.push_back(std::move(mip));texture.revision=skyTextureContentRevision(texture);
    local_source_test::need(texture.validate()==SkyTextureCheck::Ready,"composition texture owns exact point-filtered pixels");
    return texture;
}

static firedodo_native::ProbePbrGeometryBatch compositionBatch(firedodo_native::PbrMeshMode mode,
    float depth,firedodo_native::Id frame)
{
    using namespace firedodo_native;
    const bool mask=mode==PbrMeshMode::AlphaMask;
    std::array<PbrMeshVertex,4> vertices{};
    const std::array<std::array<float,2>,4> corners{{{{-1,-1}},{{-1,1}},{{1,-1}},{{1,1}}}};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    for(unsigned index=0;index<vertices.size();++index)
    {
        auto& vertex=vertices[index];vertex.position={{corners[index][0],corners[index][1],depth}};
        vertex.normal={{0,0,1}};vertex.tangent={{1,0,0,1}};vertex.color={{255,255,255,255}};
        vertex.uv={{(corners[index][0]+1)*.5f,(corners[index][1]+1)*.5f}};
    }
    // Each material changes diffuse, ORM, encoded normal R/G and emissive.
    // The original normal output always has B=0 and A=.67; all other MRT
    // alpha components are zero. Keep those production shader semantics.
    const std::array<std::array<std::uint8_t,4>,4> opaqueColors{{
        {{100,160,220,255}},{{150,120,250,255}},{{80,170,200,255}},{{70,130,190,255}}}};
    const std::array<std::array<std::uint8_t,4>,4> maskColors{{
        {{220,80,50,255}},{{100,180,230,255}},{{210,90,110,255}},{{200,80,140,255}}}};
    std::array<SkyTextureSnapshot,4> textures;
    const Id resource=mask?55300u:55200u;
    for(unsigned role=0;role<textures.size();++role)
        textures[role]=compositionTexture(resource+role,(mask?maskColors:opaqueColors)[role],mask && role==0);
    PbrMeshDrawSource draw;draw.resource=resource+10;draw.revision=1;
    draw.vertices=vertices.data();draw.vertexCount=vertices.size();draw.indices=indices.data();draw.indexCount=indices.size();
    for(unsigned role=0;role<textures.size();++role)draw.textures[role]=&textures[role];
    draw.material.doubleSided=true;draw.material.minimumAlpha=mask?.5f:-1.f;
    draw.material.roughnessFactor=mask?.45f:.8f;draw.material.metallicFactor=mask?.75f:.25f;
    draw.material.emissiveColor=mask?std::array<float,3>{{.6f,1.8f,.9f}}:
        std::array<float,3>{{1.5f,.8f,1.2f}};
    ProbePbrGeometryBatch batch;batch.mode=mode;batch.observed=true;
    local_source_test::need(batch.geometry.capture({frame,1,resource+20,1},&draw,1,nullptr,mode)==GrassCheck::Ready,
        "composition owns original opaque or alpha-mask quad and all four material assets");
    batch.view.width=batch.view.height=64;
    GrassDrawMatrices matrices;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
        matrices.modelViewProjection[diagonal*5]=matrices.modelView[diagonal*5]=1;
    for(unsigned diagonal=0;diagonal<3;++diagonal)matrices.normalTransform[diagonal*5]=1;
    batch.view.matrices.push_back(std::move(matrices));return batch;
}

inline void composition(probe_filter_test::GPU& gpu,const std::filesystem::path& output)
{
    using namespace firedodo_native;
    constexpr unsigned size=64;
    const std::array<const char*,4> cases{{"opaque","mask","near","far"}};
    const std::array<const char*,5> names{{"diffuse","specular","normal","emissive","depth"}};
    const std::array<unsigned,5> resourceIndices{{0,1,2,4,3}};
    const std::array<unsigned,5> pixelBytes{{4,4,8,8,4}};
    const std::array<DXGI_FORMAT,5> formats{{DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_TYPELESS}};
    local_source_test::need(std::filesystem::is_directory(output),"composition output directory already owned by transport harness");
    for(const char* name:cases)for(const char* plane:names)
        local_source_test::need(!std::filesystem::exists(output/(std::string("composition-")+name+"-"+plane+".bin")),
            "composition evidence files are create-only");

    CloudCommandContext commands;
    local_source_test::need(SUCCEEDED(commands.create(gpu.device.Get(),gpu.queue.Get())) && SUCCEEDED(commands.begin()),
        "composition uses actual caller hardware direct queue");
    // Keep every geometry, upload, descriptor set and readback alive until this
    // context's authoritative submission fence has completed all four cases.
    std::array<std::unique_ptr<ProbePbrGeometryFrame>,4> owners;
    std::array<std::array<local_source_test::Read,5>,4> reads;
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)
    {
        Frame frame;frame.number=56000+ordinal;frame.reset=Reset::FirstFrame;
        std::vector<ProbePbrGeometryBatch> batches(2);
        batches[0].mode=PbrMeshMode::Opaque;batches[1].mode=PbrMeshMode::AlphaMask;
        batches[0].observed=batches[1].observed=true;
        if(ordinal!=1)batches[0]=compositionBatch(PbrMeshMode::Opaque,.6f,frame.number);
        if(ordinal!=0)batches[1]=compositionBatch(PbrMeshMode::AlphaMask,ordinal==3?.8f:.3f,frame.number);
        owners[ordinal]=std::make_unique<ProbePbrGeometryFrame>();
        std::string diagnostic;
        const HRESULT result=owners[ordinal]->recordBatches(gpu.device.Get(),commands.list(),batches,frame,{size,size},&diagnostic);
        if(FAILED(result))std::cerr<<"composition "<<cases[ordinal]<<": "<<diagnostic<<std::endl;
        local_source_test::need(SUCCEEDED(result) && owners[ordinal]->recorded() &&
            owners[ordinal]->batches().size()==2,"real ordered opaque/mask composition recorded once");
        // Drop the caller's copies before execution. The recorded frame keeps
        // its own CPU snapshots, transforms and every native draw dependency.
        batches.clear();
        local_source_test::need(owners[ordinal]->source().ready() && owners[ordinal]->view().valid(1),
            "composition frame retains geometry and view after caller batches are released");
        for(unsigned plane=0;plane<names.size();++plane)
        {
            auto* resource=owners[ordinal]->deferred().resource(resourceIndices[plane]);
            local_source_test::need(resource!=nullptr,"composition exposes every deferred plane and shared depth");
            const auto desc=resource->GetDesc();
            local_source_test::need(desc.Width==size && desc.Height==size && desc.Format==formats[plane],
                "composition retains exact ViewerHDR and D32 plane formats");
            reads[ordinal][plane].record(gpu.device.Get(),commands.list(),resource,local_source_test::shaderRead);
        }
    }
    local_source_test::need(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),
        "all composition geometry and full-plane evidence retire before CPU read");
    for(unsigned ordinal=0;ordinal<cases.size();++ordinal)for(unsigned plane=0;plane<names.size();++plane)
    {
        const auto pixels=reads[ordinal][plane].read();
        local_source_test::need(pixels.size()==std::size_t(size)*size*pixelBytes[plane],
            "composition saves complete tightly packed original typed pixels");
        probe_filter_test::writeFile(output/(std::string("composition-")+cases[ordinal]+"-"+names[plane]+".bin"),pixels);
    }
}
}
