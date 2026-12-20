// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_sky_body_pipeline.h"
#include "../firedodo_native_sky_body_frame.h"
#include "../firedodo_native_sky_body_resources.h"
#include "../firedodo_native_sky_body_renderer.h"
#include "../firedodo_native_cloud_snapshot.h"
#include "../firedodo_native_cloud_scene.h"
#include "../firedodo_native_cloud_readback.h"
#include <d3d11shader.h>
#include <limits>

namespace firedodo_native_test
{
inline void runSkyBodyShaderContract()
{
    using namespace firedodo_native;
    unsigned variants=0;
    for(auto kind:{SkyBodyKind::Sun,SkyBodyKind::Moon})
        for(bool emissive:{false,true}) {
            const auto shader=skyBodyRasterShader(kind,emissive,false);
            for(bool pixel:{false,true}) {
                auto code=compile(shader.c_str(),pixel?"ps":"vs",pixel?"ps_5_0":"vs_5_0");
                Com<ID3D11ShaderReflection> reflected;
                require(SUCCEEDED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&reflected))),
                    "body shader reflection");
                auto binding=[&](const char* name,D3D_SHADER_INPUT_TYPE type,UINT slot) {
                    D3D11_SHADER_INPUT_BIND_DESC desc={};
                    require(SUCCEEDED(reflected->GetResourceBindingDescByName(name,&desc)) && desc.Type==type &&
                        desc.BindPoint==slot && desc.BindCount==1,"body shader resource ABI");
                };
                if(pixel) {
                    binding("BodyParameters",D3D_SIT_CBUFFER,1); binding("currentMap",D3D_SIT_TEXTURE,0);
                    binding("bodySampler",D3D_SIT_SAMPLER,0);
                    if(kind==SkyBodyKind::Sun) { binding("nextMap",D3D_SIT_TEXTURE,1);
                        binding("nextSampler",D3D_SIT_SAMPLER,1); }
                    D3D11_SHADER_DESC desc={}; require(SUCCEEDED(reflected->GetDesc(&desc)) &&
                        desc.OutputParameters==(emissive?4u:3u),"body deferred output count");
                } else {
                    binding("BodyMatrices",D3D_SIT_CBUFFER,0);
                    auto* clip=reflected->GetConstantBufferByName("BodyMatrices")->GetVariableByName("clip");
                    D3D11_SHADER_TYPE_DESC type={}; require(SUCCEEDED(clip->GetType()->GetDesc(&type)) &&
                        type.Class==D3D_SVC_MATRIX_ROWS && type.Rows==4 && type.Columns==4,
                        "body row-major matrix ABI");
                }
            }
            ++variants;
        }
    for(auto kind:{SkyBodyKind::Sun,SkyBodyKind::Moon}) {
        const auto diagnostic=skyBodyRasterShader(kind,false,true);
        auto code=compile(diagnostic.c_str(),"ps","ps_5_0"); Com<ID3D11ShaderReflection> reflected;
        require(SUCCEEDED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&reflected))),
            "body diagnostic reflection");
        D3D11_SHADER_DESC desc={}; require(SUCCEEDED(reflected->GetDesc(&desc)) && desc.OutputParameters==1,
            "body diagnostic output count");
    }
    std::cout<<"[PASS] Native sun/moon shader ABI: "<<variants
        <<" typed deferred variants, b0/b1, t0/t1/s0 and one diagnostic target"<<std::endl;
}

inline void runSkyBodyPipelineOwner(ID3D12Device* device)
{
    using namespace firedodo_native;
    SkyTextureSnapshot texture; texture.role=SkyTextureRole::SunCurrent;
    texture.filter=SkyTextureFilter::Trilinear; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.mips.resize(6);
    const D3D12_STATIC_SAMPLER_DESC samplers[2]={makeSkyBodyStaticSampler(texture,0),makeSkyBodyStaticSampler(texture,1)};
    unsigned variants=0;
    for(auto kind:{SkyBodyKind::Sun,SkyBodyKind::Moon})
        for(auto layout:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR,CloudTargetLayout::ViewerLDR})
            for(bool emissive:{false,true}) {
                SkyBodyPipelineConfig config; config.kind=kind; config.layout=layout; config.emissive=emissive;
                SkyBodyGraphicsPipeline owner;
                require(owner.create(nullptr,config,samplers)==E_INVALIDARG && !owner.pipeline(),
                    "body pipeline null device rejection");
                auto invalid=config; invalid.kind=static_cast<SkyBodyKind>(99);
                require(owner.create(device,invalid,samplers)==E_INVALIDARG,"body pipeline kind rejection");
                invalid=config; invalid.layout=static_cast<CloudTargetLayout>(99);
                require(owner.create(device,invalid,samplers)==E_INVALIDARG,"body pipeline layout rejection");
                invalid=config; invalid.depth=false; invalid.writeDepth=true;
                require(owner.create(device,invalid,samplers)==E_INVALIDARG,"body depth contradiction rejection");
                invalid=config; invalid.colorOnly=true; invalid.emissive=true;
                require(owner.create(device,invalid,samplers)==E_INVALIDARG,"body diagnostic contradiction rejection");
                for(unsigned fault=0;fault<5;++fault) {
                    D3D12_STATIC_SAMPLER_DESC changed[2]={samplers[0],samplers[1]};
                    if(fault==0) changed[0].ShaderRegister=1;
                    if(fault==1) changed[1].MaxLOD=std::numeric_limits<float>::quiet_NaN();
                    if(fault==2) changed[0].Filter=D3D12_FILTER_ANISOTROPIC;
                    if(fault==3) changed[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
                    if(fault==4) changed[0].AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP;
                    require(owner.create(device,config,changed)==E_INVALIDARG && !owner.pipeline(),
                        "body sampler rejection is transactional");
                }
                std::string diagnostic; const HRESULT hr=owner.create(device,config,samplers,&diagnostic);
                if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
                require(SUCCEEDED(hr) && owner.root() && owner.pipeline(),"body complete pipeline creation");
                auto* root=owner.root(); auto* pipeline=owner.pipeline();
                require(owner.create(device,config,samplers)==E_UNEXPECTED && owner.root()==root && owner.pipeline()==pipeline,
                    "body immutable pipeline recreation guard");
                require(owner.config().targets()==(emissive?4u:3u) &&
                    owner.config().format(owner.config().targets())==DXGI_FORMAT_UNKNOWN,"body target bounds");
                ++variants;
            }
    std::cout<<"[PASS] Native sun/moon pipeline owner: "<<variants
        <<" typed output variants, alpha/depth config and immutable transactional creation"<<std::endl;
}

inline SkyTextureSnapshot bodyOwnerTexture(SkyTextureRole role,std::uint64_t resource)
{
    using namespace firedodo_native;
    SkyTextureSnapshot texture; texture.resource=resource; texture.revision=resource+1; texture.role=role;
    texture.u=texture.v=SkyTextureWrap::Clamp; texture.filter=SkyTextureFilter::Trilinear; texture.lastMip=1;
    for(unsigned level=0;level<2;++level) {
        SkyTextureMip mip; mip.width=mip.height=4>>level;
        mip.bytes.resize(std::size_t(mip.width)*mip.height*4,static_cast<unsigned char>(31+level));
        texture.mips.push_back(std::move(mip));
    }
    return texture;
}

inline SkyBodySample bodyOwnerSample(SkyBodyKind kind,bool alternate)
{
    using namespace firedodo_native;
    SkyBodySample sample; sample.frame=23; sample.geometryRevision=29; sample.geometry.kind=kind;
    sample.geometry.indices={0,2,1,1,2,3};
    static constexpr float positions[4][2]={{-.5f,.5f},{-.5f,-.5f},{.5f,.5f},{.5f,-.5f}};
    static constexpr float uv[4][2]={{0,0},{0,1},{1,0},{1,1}};
    for(unsigned n=0;n<4;++n) {
        sample.geometry.vertices[n].position[0]=positions[n][0];
        sample.geometry.vertices[n].position[1]=positions[n][1];
        sample.geometry.vertices[n].uv[0]=uv[n][0]; sample.geometry.vertices[n].uv[1]=uv[n][1];
    }
    sample.clipGL={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; sample.textureGL=sample.clipGL;
    sample.current=bodyOwnerTexture(kind==SkyBodyKind::Sun?SkyTextureRole::SunCurrent:SkyTextureRole::Moon,41);
    sample.currentCheck=SkyTextureCheck::Ready; sample.blendFactor=alternate?.25f:0;
    if(alternate) { sample.next=bodyOwnerTexture(SkyTextureRole::SunNext,47); sample.nextCheck=SkyTextureCheck::Ready; }
    sample.moonBrightness=.6f; sample.moonDirection={0,0,.25f};
    sample.mainView=sample.shaderReady=sample.draw=true; return sample;
}

inline void runSkyBodyFrameSnapshot()
{
    using namespace firedodo_native;
    for(auto kind:{SkyBodyKind::Sun,SkyBodyKind::Moon}) {
        auto sample=bodyOwnerSample(kind,kind==SkyBodyKind::Sun);
        require(sample.complete(),"body frame complete capture fixture");
        SkyBodyFrameSnapshot snapshot;
        require(makeSkyBodyFrame(sample,{11,13,64,48},snapshot)==S_OK && snapshot.drawInput().valid() &&
            snapshot.state.identity.frame==23 && snapshot.state.viewport.width==64 &&
            snapshot.state.viewport.height==48 && snapshot.state.kind==kind,
            "body frame owns valid draw input");
        const auto byte=snapshot.current.mips[0].bytes[0];
        sample.geometry.vertices[0].position[0]=99; sample.current->mips[0].bytes[0]^=1;
        require(snapshot.geometry.vertices[0].position[0]!=99 && snapshot.current.mips[0].bytes[0]==byte,
            "body frame owns capture memory");
    }
    std::optional<SkyBodyFrameSnapshot> optional=SkyBodyFrameSnapshot{};
    require(makeOptionalSkyBodyFrame(nullptr,{0,0,64,48},optional)==S_FALSE && !optional,
        "absent optional body is a successful omission");
    auto invalid=bodyOwnerSample(SkyBodyKind::Sun,false); invalid.current.reset();
    SkyBodyFrameSnapshot output;
    require(makeSkyBodyFrame(invalid,{0,0,64,48},output)==E_INVALIDARG && !output.drawInput().valid(),
        "incomplete textured body cannot publish");
    auto valid=bodyOwnerSample(SkyBodyKind::Moon,false);
    require(makeSkyBodyFrame(valid,{0,0,0,48},output)==E_INVALIDARG,
        "body frame rejects invalid viewport");
    std::cout<<"[PASS] Native sun/moon frame snapshot: deep-owned transforms, indexed geometry, textures and explicit absent-disc omission"<<std::endl;
}

inline void runSkyBodyResourceOwners(ID3D12Device* device)
{
    using namespace firedodo_native;
    auto sample=bodyOwnerSample(SkyBodyKind::Sun,true); SkyBodyFrameSnapshot frame;
    require(makeSkyBodyFrame(sample,{0,0,64,48},frame)==S_OK,"body resource frame fixture");
    auto input=frame.drawInput(); SkyBodyTextures textures; SkyBodyGeometryBuffer geometry;
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "body resource fence");
    require(textures.prepare(nullptr,input)==E_INVALIDARG && geometry.prepare(nullptr,frame.geometry)==E_INVALIDARG,
        "body resource null device rejection");
    require(SUCCEEDED(textures.prepare(device,input)) && textures.uploads()==2 && textures.heapBuilds()==1 &&
        textures.alternate() && textures.sampler(0) && textures.sampler(1),"body two-texture resource creation");
    require(SUCCEEDED(geometry.prepare(device,frame.geometry)) && geometry.uploads()==1,
        "body indexed geometry creation");
    D3D12_STATIC_SAMPLER_DESC samplers[2]={makeSkyBodyStaticSampler(frame.current,0),makeSkyBodyStaticSampler(*frame.next,1)};
    SkyBodyPipelineConfig config; config.kind=SkyBodyKind::Sun; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.blend=false; config.depth=false; config.writeDepth=false;
    SkyBodyGraphicsPipeline pipeline; require(SUCCEEDED(pipeline.create(device,config,samplers)),"body resource pipeline");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.pipeline(),IID_PPV_ARGS(&list))),
        "body resource command objects");
    list->SetGraphicsRootSignature(pipeline.root());
    require(SUCCEEDED(textures.reserve(fence.Get(),1)) && SUCCEEDED(geometry.reserve(fence.Get(),1)) &&
        textures.prepare(device,input)==E_PENDING && geometry.prepare(device,frame.geometry)==E_PENDING,
        "body pending ownership guard");
    require(SUCCEEDED(textures.record(list.Get())) && SUCCEEDED(geometry.record(list.Get())) &&
        SUCCEEDED(geometry.draw(list.Get())) && textures.record(list.Get())==E_UNEXPECTED,
        "body resources record indexed draw once");
    require(SUCCEEDED(list->Close()) && textures.retire()==E_PENDING && geometry.retire()==E_PENDING &&
        SUCCEEDED(fence->Signal(1)) && SUCCEEDED(textures.retire()) && SUCCEEDED(geometry.retire()),
        "body resource fence retirement");
    require(SUCCEEDED(textures.prepare(device,input)) && textures.uploads()==2 && textures.heapBuilds()==1 &&
        SUCCEEDED(geometry.prepare(device,frame.geometry)) && geometry.uploads()==1,
        "body unchanged resources reuse GPU ownership");
    auto single=bodyOwnerSample(SkyBodyKind::Sun,false); SkyBodyFrameSnapshot singleFrame;
    require(makeSkyBodyFrame(single,{0,0,64,48},singleFrame)==S_OK &&
        SUCCEEDED(textures.prepare(device,singleFrame.drawInput())) && !textures.alternate() && textures.uploads()==2,
        "single-texture sun aliases t1 without duplicate upload");
    auto changed=singleFrame.geometry; changed.vertices[0].position[0]+=.125f;
    require(!sameSkyBodyGeometry(singleFrame.geometry,changed) && SUCCEEDED(geometry.prepare(device,changed)) &&
        geometry.uploads()==2,"body geometry mutation refresh");
    auto invalid=singleFrame; invalid.current.role=SkyTextureRole::Moon;
    require(textures.prepare(device,invalid.drawInput())==E_INVALIDARG && !textures.sampler(0),
        "body invalid role clears publication without destroying cache");
    std::cout<<"[PASS] Native sun/moon resource owners: persistent two-SRV/dual-sampler heap, aliasing, indexed quad, mutation and fence guards"<<std::endl;
}

inline void runSkyBodyRenderer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    auto sample=bodyOwnerSample(SkyBodyKind::Moon,false); SkyBodyFrameSnapshot frame;
    require(makeSkyBodyFrame(sample,{0,0,64,48},frame)==S_OK,"body renderer frame fixture");
    auto input=frame.drawInput(); SkyBodyPipelineConfig config; config.kind=SkyBodyKind::Moon;
    config.layout=CloudTargetLayout::FloatDiagnostic; config.colorOnly=true; config.blend=false;
    config.depth=false; config.writeDepth=false; SkyBodyRenderer renderer; std::string diagnostics;
    require(renderer.create(nullptr,queue,config,input)==E_INVALIDARG,"body renderer null device rejection");
    const HRESULT created=renderer.create(device,queue,config,input,&diagnostics); if(FAILED(created)) std::cerr<<diagnostics<<std::endl;
    require(SUCCEEDED(created) && renderer.create(device,queue,config,input)==E_UNEXPECTED,
        "body renderer immutable creation");
    auto render=[&](const SkyBodyDrawInput& draw) {
        require(SUCCEEDED(renderer.record(draw)),"body renderer record");
        require(renderer.output(0) && !renderer.output(1) && renderer.readbackCommands(),"body renderer bounded output");
        Readback read; read.create(device,renderer.output(0)); read.copy(renderer.readbackCommands(),renderer.output(0));
        require(SUCCEEDED(renderer.submit()) && renderer.record(draw)==E_PENDING && SUCCEEDED(renderer.wait()),
            "body renderer explicit submit and retirement");
        std::vector<std::array<float,4>> image(draw.state.viewport.width*draw.state.viewport.height);
        for(unsigned y=0;y<draw.state.viewport.height;++y) for(unsigned x=0;x<draw.state.viewport.width;++x)
            image[y*draw.state.viewport.width+x]=read.pixel<std::array<float,4>>(x,y);
        return image;
    };
    const auto first=render(input); unsigned lit=0; for(const auto& pixel:first)
        lit+=std::abs(pixel[0])+std::abs(pixel[1])+std::abs(pixel[2])+std::abs(pixel[3])>1e-6f;
    require(lit>0 && renderer.textureUploads()==1 && renderer.geometryUploads()==1 && renderer.targetGenerations()==1,
        "body renderer first persistent image");
    frame.state.moonBrightness=.9f; input=frame.drawInput(); const auto second=render(input); unsigned changed=0;
    for(std::size_t n=0;n<first.size();++n) changed+=std::abs(first[n][0]-second[n][0])>1e-5f;
    require(changed>0 && renderer.textureUploads()==1 && renderer.geometryUploads()==1 && renderer.targetGenerations()==1,
        "body renderer reuses resources and responds to brightness");
    frame.state.viewport={71,53}; input=frame.drawInput(); const auto resized=render(input);
    require(resized.size()==71u*53u && renderer.targetGenerations()==2 && renderer.textureUploads()==1 &&
        renderer.geometryUploads()==1,"body renderer resize only rebuilds targets");
    auto incompatible=frame; incompatible.current.filter=SkyTextureFilter::Linear; ++incompatible.current.revision;
    incompatible.state.currentRevision=incompatible.current.revision;
    require(renderer.record(incompatible.drawInput())==E_INVALIDARG && !renderer.poisoned(),
        "body renderer rejects immutable sampler mutation before recording");
    std::cout<<"[PASS] Persistent native sun/moon renderer: indexed draw, PSO/resource reuse, brightness, resize and fence retirement; lit="
        <<lit<<" brightness-negative="<<changed<<std::endl;
}

inline void runSkyBodyScene(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=64,height=48;
    constexpr Id frameNumber=19;
    auto sample=bodyOwnerSample(SkyBodyKind::Moon,false);
    SkyBodyFrameSnapshot frame;
    require(makeSkyBodyFrame(sample,{0,0,width,height},frame)==S_OK,
        "body scene frame fixture");
    const auto input=frame.drawInput();
    SkyBodyPipelineConfig config;
    config.kind=SkyBodyKind::Moon;
    config.layout=CloudTargetLayout::ViewerHDR;
    config.emissive=true;
    config.blend=true;
    config.depth=true;
    config.writeDepth=true;
    config.preserveEmissiveAlpha=true;
    SkyBodyRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,input)) &&
        SUCCEEDED(renderer.record(input)),"body scene production renderer");
    ID3D12Resource* planes[4]={};
    for(unsigned n=0;n<4;++n) planes[n]=renderer.output(n);
    CloudOutputSnapshot snapshot;
    require(SUCCEEDED(snapshot.create(device,planes,4)) &&
        SUCCEEDED(snapshot.record(renderer.readbackCommands(),planes,4)),
        "body scene owned MRT snapshot");
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait()),
        "body scene producer retirement");

    const Frame sceneFrame{frameNumber,0,Reset::FirstFrame};
    const Extent extent{width,height};
    const Config sceneConfig{extent,extent};
    const auto compose=[&](std::initializer_list<SpecialSourceKind> kinds,
        const char* label) {
        CloudCommandContext commands;
        require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),
            "body scene consumer commands");
        CloudSceneFrame scene;
        const Id fenceIdentity=reinterpret_cast<Id>(commands.fence());
        require(SUCCEEDED(scene.create(device,sceneConfig,
            reinterpret_cast<Id>(&scene),fenceIdentity)),"body scene owner");
        SpecialSceneInput special(sceneFrame,extent);
        for(const auto kind:kinds)
            require(special.add(kind,snapshot,frameNumber,extent),label);
        require(special.valid() && special.count()==kinds.size(),label);
        require(SUCCEEDED(scene.record(commands.list(),special)),label);
        std::array<CloudReadback,SpecialSceneInput::capacity> sourceReads;
        std::array<const CloudReadback*,SpecialSceneInput::capacity> sourcePointers{};
        unsigned sourceCount=0;
        for(;sourceCount<special.count();++sourceCount) {
            require(SUCCEEDED(sourceReads[sourceCount].create(device,snapshot.resource(3),width,height)) &&
                SUCCEEDED(sourceReads[sourceCount].record(commands.list(),snapshot.resource(3))),label);
            sourcePointers[sourceCount]=&sourceReads[sourceCount];
        }
        CloudReadback result;
        require(SUCCEEDED(result.create(device,scene.finalColor(),width,height)) &&
            SUCCEEDED(result.record(commands.list(),scene.finalColor())) &&
            SUCCEEDED(scene.seal(commands.recordingValue())) && SUCCEEDED(commands.submit()) &&
            SUCCEEDED(commands.wait()) &&
            SUCCEEDED(scene.retire(fenceIdentity,commands.submitted())),label);
        CloudAdditiveReadbackStats stats;
        require(SUCCEEDED(CloudReadback::inspectSpecialSceneRgb(sourcePointers.data(),
            kinds.begin(),sourceCount,result,stats)) && stats.valid(),label);
        return stats.maximumError;
    };

    const float optionalError=compose({SpecialSourceKind::SkyHaze,
        SpecialSourceKind::SkyMoon,SpecialSourceKind::SkyStar,
        SpecialSourceKind::SkyCloud},"textureless-sun four-layer scene");
    const float fullError=compose({SpecialSourceKind::SkyHaze,
        SpecialSourceKind::SkySun,SpecialSourceKind::SkyMoon,
        SpecialSourceKind::SkyStar,SpecialSourceKind::SkyCloud},
        "textured-sun five-layer scene");
    SpecialSceneInput reversed(sceneFrame,extent);
    require(reversed.add(SpecialSourceKind::SkyMoon,snapshot,frameNumber,extent) &&
        !reversed.add(SpecialSourceKind::SkySun,snapshot,frameNumber,extent),
        "body scene rejects reversed moon/sun order");
    std::cout<<"[PASS] Native sun/moon scene: ordered five-source composition and explicit textureless-sun omission; max4="
        <<optionalError<<" max5="<<fullError<<std::endl;
}
}
