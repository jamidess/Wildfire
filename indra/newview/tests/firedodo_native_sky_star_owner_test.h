// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_sky_star_renderer.h"
#include "../firedodo_native_sky_star_frame.h"
#include "../firedodo_native_cloud_snapshot.h"
#include "../firedodo_native_cloud_scene.h"
#include "../firedodo_native_cloud_readback.h"
#include <d3d11shader.h>
#include <limits>

namespace firedodo_native_test
{
inline void runSkyStarShaderContract()
{
    using namespace firedodo_native;
    for(bool emissive:{false,true}) {
        const auto shader=skyStarRasterShader(emissive,false);
        for(bool pixel:{false,true}) {
            auto code=compile(shader.c_str(),pixel?"ps":"vs",pixel?"ps_5_0":"vs_5_0");
            Com<ID3D11ShaderReflection> reflected;
            require(SUCCEEDED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&reflected))),
                "star shader reflection");
            auto binding=[&](const char* name,D3D_SHADER_INPUT_TYPE type,UINT slot) {
                D3D11_SHADER_INPUT_BIND_DESC desc={};
                require(SUCCEEDED(reflected->GetResourceBindingDescByName(name,&desc)) && desc.Type==type &&
                    desc.BindPoint==slot && desc.BindCount==1,"star shader resource ABI");
            };
            if(pixel) {
                binding("StarParameters",D3D_SIT_CBUFFER,1); binding("diffuseMap",D3D_SIT_TEXTURE,0);
                binding("diffuseSampler",D3D_SIT_SAMPLER,0);
                D3D11_SHADER_DESC desc={}; require(SUCCEEDED(reflected->GetDesc(&desc)) &&
                    desc.OutputParameters==(emissive?4u:3u),"star deferred output count");
            } else {
                binding("StarMatrices",D3D_SIT_CBUFFER,0); binding("StarParameters",D3D_SIT_CBUFFER,1);
                auto* clip=reflected->GetConstantBufferByName("StarMatrices")->GetVariableByName("clip");
                D3D11_SHADER_TYPE_DESC type={}; require(SUCCEEDED(clip->GetType()->GetDesc(&type)) &&
                    type.Class==D3D_SVC_MATRIX_ROWS && type.Rows==4 && type.Columns==4,
                    "star row-major matrix ABI");
            }
        }
    }
    const auto diagnostic=skyStarRasterShader(false,true);
    auto code=compile(diagnostic.c_str(),"ps","ps_5_0"); Com<ID3D11ShaderReflection> reflected;
    require(SUCCEEDED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&reflected))),
        "star diagnostic shader reflection");
    D3D11_SHADER_DESC desc={}; require(SUCCEEDED(reflected->GetDesc(&desc)) && desc.OutputParameters==1,
        "star diagnostic output count");
    std::cout<<"[PASS] Native star shader ABI: b0/b1, t0/s0, three/four deferred targets and one diagnostic target"<<std::endl;
}

inline void runSkyStarPipelineOwner(ID3D12Device* device)
{
    using namespace firedodo_native;
    D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU=sampler.AddressV=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sampler.MaxAnisotropy=1;
    sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; sampler.MaxLOD=5;
    sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    unsigned variants=0;
    for(auto layout:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR,CloudTargetLayout::ViewerLDR})
        for(bool emissive:{false,true}) {
            SkyStarPipelineConfig config; config.layout=layout; config.emissive=emissive;
            SkyStarGraphicsPipeline owner;
            require(owner.create(nullptr,config,sampler)==E_INVALIDARG && !owner.pipeline(),
                "star pipeline null device rejection");
            auto invalid=config; invalid.layout=static_cast<CloudTargetLayout>(99);
            require(owner.create(device,invalid,sampler)==E_INVALIDARG,"star pipeline layout rejection");
            invalid=config; invalid.colorOnly=true; invalid.emissive=true;
            require(owner.create(device,invalid,sampler)==E_INVALIDARG,"star contradictory diagnostic rejection");
            invalid=config; invalid.blend=false; invalid.additive=true;
            require(owner.create(device,invalid,sampler)==E_INVALIDARG,"star contradictory blend rejection");
            for(unsigned fault=0;fault<5;++fault) {
                auto changed=sampler;
                if(fault==0) changed.ShaderRegister=1;
                if(fault==1) changed.MaxLOD=std::numeric_limits<float>::quiet_NaN();
                if(fault==2) changed.Filter=D3D12_FILTER_ANISOTROPIC;
                if(fault==3) changed.ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
                if(fault==4) changed.AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP;
                require(owner.create(device,config,changed)==E_INVALIDARG && !owner.pipeline(),
                    "star pipeline sampler rejection is transactional");
            }
            std::string diagnostic; const HRESULT hr=owner.create(device,config,sampler,&diagnostic);
            if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
            require(SUCCEEDED(hr) && owner.root() && owner.pipeline(),"star complete pipeline creation");
            auto* root=owner.root(); auto* pipeline=owner.pipeline();
            require(owner.create(device,config,sampler)==E_UNEXPECTED && owner.root()==root && owner.pipeline()==pipeline,
                "star immutable pipeline recreation guard");
            require(owner.config().targets()==(emissive?4u:3u) &&
                owner.config().format(owner.config().targets())==DXGI_FORMAT_UNKNOWN,"star target bounds");
            ++variants;
        }
    std::cout<<"[PASS] Native star pipeline owner: "<<variants
        <<" output variants, sampler/config rejection and immutable transactional creation"<<std::endl;
}

inline SkyTextureSnapshot starOwnerTexture()
{
    SkyTextureSnapshot texture; texture.resource=17; texture.revision=19;
    texture.role=SkyTextureRole::StarBloom; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.filter=SkyTextureFilter::Trilinear; texture.lastMip=2;
    for(unsigned level=0;level<3;++level) {
        SkyTextureMip mip; mip.width=mip.height=8>>level;
        mip.bytes.resize(std::size_t(mip.width)*mip.height*4);
        for(std::size_t at=0;at<mip.bytes.size();at+=4) {
            mip.bytes[at]=static_cast<unsigned char>(31+level); mip.bytes[at+1]=static_cast<unsigned char>(71+level);
            mip.bytes[at+2]=static_cast<unsigned char>(113+level); mip.bytes[at+3]=static_cast<unsigned char>(191-level);
        }
        texture.mips.push_back(std::move(mip));
    }
    return texture;
}

inline SkyGeometry starOwnerGeometry(float offset=0)
{
    const auto vertex=[&](float x,float y,float u,float v) { SkyVertex out;
        out.position[0]=x+offset; out.position[1]=y; out.uv[0]=u; out.uv[1]=v;
        out.color[0]=.2f; out.color[1]=.4f; out.color[2]=.8f; return out; };
    std::vector<SkyVertex> vertices={vertex(-.5f,.5f,0,0),vertex(.5f,.5f,1,0),vertex(-.5f,-.5f,0,1),
        vertex(-.5f,-.5f,0,1),vertex(.5f,.5f,1,0),vertex(.5f,-.5f,1,1)};
    SkyGeometry geometry; require(geometry.capture({7,11,13,17},SkyGeometryKind::Stars,vertices,{})==SkyGeometryResult::Ready,
        "star owner geometry fixture"); return geometry;
}

inline void runSkyStarFrameSnapshot()
{
    using namespace firedodo_native;
    auto sourceGeometry=starOwnerGeometry();
    SkyStarSample sample; sample.frame=7; sample.geometryRevision=17;
    sample.geometry.kind=SkyGeometryKind::Stars; sample.geometry.vertices=sourceGeometry.vertices();
    sample.bloom=starOwnerTexture(); sample.textureCheck=SkyTextureCheck::Ready;
    sample.clipGL={1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    sample.textureGL=sample.clipGL;
    sample.sourceAlpha=sample.customAlpha=.6f; sample.time=2.25f;
    sample.mainView=sample.shaderReady=true;
    require(sample.complete(),"star frame complete capture fixture");
    SkyStarFrameSnapshot snapshot;
    require(makeSkyStarFrame(sample,{11,13,64,48},snapshot)==S_OK && snapshot.drawInput().valid() &&
        snapshot.state.identity.frame==7 && snapshot.state.identity.epoch==1 &&
        snapshot.state.viewport.width==64 && snapshot.state.viewport.height==48 &&
        snapshot.geometry.vertices().size()==6,"star frame owns valid draw input");
    const auto originalByte=snapshot.bloom.mips[0].bytes[0];
    sample.geometry.vertices[0].position[0]=99; sample.bloom->mips[0].bytes[0]^=1;
    require(snapshot.geometry.vertices()[0].position[0]!=99 &&
        snapshot.bloom.mips[0].bytes[0]==originalByte,"star frame owns capture memory");
    auto invalid=sample; invalid.mainView=false; SkyStarFrameSnapshot untouched=snapshot;
    require(makeSkyStarFrame(invalid,{0,0,64,48},untouched)==E_INVALIDARG &&
        !untouched.drawInput().valid(),"star frame rejection clears output");
    require(makeSkyStarFrame(sample,{0,0,0,48},untouched)==E_INVALIDARG,
        "star frame rejects invalid viewport");
    std::cout<<"[PASS] Native star frame snapshot: exact GL transforms, owned geometry/texture and transactional validation"<<std::endl;
}

inline void runSkyStarResourceOwners(ID3D12Device* device)
{
    using namespace firedodo_native;
    auto texture=starOwnerTexture(); auto geometry=starOwnerGeometry();
    require(texture.validate()==SkyTextureCheck::Ready,"star owner texture fixture");
    SkyStarTexture textureOwner; SkyStarGeometryBuffer geometryOwner;
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "star resource fence");
    require(textureOwner.prepare(nullptr,texture)==E_INVALIDARG &&
        geometryOwner.prepare(nullptr,geometry)==E_INVALIDARG,"star resource null device rejection");
    require(SUCCEEDED(textureOwner.prepare(device,texture)) && textureOwner.uploads()==1 &&
        textureOwner.heapBuilds()==1 && textureOwner.stagingHeld() && textureOwner.sampler(),
        "star initial texture resource");
    require(SUCCEEDED(geometryOwner.prepare(device,geometry)) && geometryOwner.uploads()==1 && geometryOwner.vertices()==6,
        "star initial geometry resource");
    const auto sampler=makeSkyStarStaticSampler(*textureOwner.sampler());
    SkyStarPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.blend=false; config.depth=false;
    SkyStarGraphicsPipeline pipeline; require(SUCCEEDED(pipeline.create(device,config,sampler)),"star resource test pipeline");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
        SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.pipeline(),IID_PPV_ARGS(&list))),
        "star resource command objects");
    list->SetGraphicsRootSignature(pipeline.root());
    require(textureOwner.reserve(nullptr,1)==E_INVALIDARG && geometryOwner.reserve(fence.Get(),0)==E_INVALIDARG &&
        SUCCEEDED(textureOwner.reserve(fence.Get(),1)) && SUCCEEDED(geometryOwner.reserve(fence.Get(),1)),
        "star resource reservations");
    require(textureOwner.prepare(device,texture)==E_PENDING && geometryOwner.prepare(device,geometry)==E_PENDING,
        "star pending resources immutable");
    require(SUCCEEDED(textureOwner.record(list.Get())) && SUCCEEDED(geometryOwner.record(list.Get())) &&
        SUCCEEDED(geometryOwner.draw(list.Get())) &&
        textureOwner.record(list.Get())==E_UNEXPECTED && geometryOwner.record(list.Get())==E_UNEXPECTED,
        "star resources record once");
    require(SUCCEEDED(list->Close()) && textureOwner.retire()==E_PENDING && geometryOwner.retire()==E_PENDING,
        "star resources await reserved retirement");
    require(SUCCEEDED(fence->Signal(1)) && SUCCEEDED(textureOwner.retire()) && SUCCEEDED(geometryOwner.retire()) &&
        !textureOwner.stagingHeld(),"star resource retirement releases upload staging");
    require(SUCCEEDED(textureOwner.prepare(device,texture)) && textureOwner.uploads()==1 && textureOwner.heapBuilds()==1 &&
        SUCCEEDED(geometryOwner.prepare(device,geometry)) && geometryOwner.uploads()==1,
        "star unchanged resources reuse GPU ownership");
    auto changedTexture=texture; ++changedTexture.revision; changedTexture.mips[0].bytes[0]^=1;
    auto changedGeometry=starOwnerGeometry(.125f);
    require(!sameSkyStarTexture(texture,changedTexture) &&
        !sameSkyStarGeometry(geometry.vertices(),changedGeometry.vertices()),"star mutations detected");
    require(SUCCEEDED(textureOwner.prepare(device,changedTexture)) && textureOwner.uploads()==2 &&
        SUCCEEDED(geometryOwner.prepare(device,changedGeometry)) && geometryOwner.uploads()==2,
        "star changed resources refresh selectively");
    auto invalidTexture=texture; invalidTexture.role=SkyTextureRole::Halo;
    SkyGeometry invalidGeometry;
    require(textureOwner.prepare(device,invalidTexture)==E_INVALIDARG && !textureOwner.sampler() &&
        geometryOwner.prepare(device,invalidGeometry)==E_INVALIDARG && geometryOwner.vertices()==6,
        "star invalid prepare clears publication without destroying cache");
    std::cout<<"[PASS] Native star resource owners: persistent one-SRV heap and triangle vertex buffer, mutation refresh, fence guards and transactional publication"<<std::endl;
}

inline void runSkyStarRenderer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    auto bloom=starOwnerTexture(); auto geometry=starOwnerGeometry();
    SkyStarState state; state.identity={7,11,13,17}; state.viewport={64,48};
    state.sourceAlpha=state.customAlpha=.6f; state.time=2.25f;
    state.bloomResource=bloom.resource; state.bloomRevision=bloom.revision;
    state.mainView=state.shaderReady=state.bloomReady=true;
    SkyStarDrawInput input{state,&geometry,&bloom}; require(input.valid(),"star renderer input fixture");
    SkyStarPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    config.colorOnly=true; config.blend=false; config.depth=false;
    SkyStarRenderer renderer; std::string diagnostics;
    require(renderer.create(nullptr,queue,config,bloom)==E_INVALIDARG,"star renderer null device rejection");
    const HRESULT created=renderer.create(device,queue,config,bloom,&diagnostics);
    if(FAILED(created)) std::cerr<<diagnostics<<std::endl;
    require(SUCCEEDED(created) && renderer.create(device,queue,config,bloom)==E_UNEXPECTED,
        "star renderer immutable creation");
    auto render=[&](const SkyStarDrawInput& draw) {
        require(SUCCEEDED(renderer.record(draw)),"star renderer record");
        require(renderer.output(0) && !renderer.output(1) && renderer.readbackCommands(),"star renderer bounded output");
        Readback read; read.create(device,renderer.output(0)); read.copy(renderer.readbackCommands(),renderer.output(0));
        require(SUCCEEDED(renderer.submit()) && renderer.record(draw)==E_PENDING && SUCCEEDED(renderer.wait()),
            "star renderer explicit submit and retirement");
        std::vector<std::array<float,4>> image(draw.state.viewport.width*draw.state.viewport.height);
        for(unsigned y=0;y<draw.state.viewport.height;++y) for(unsigned x=0;x<draw.state.viewport.width;++x)
            image[y*draw.state.viewport.width+x]=read.pixel<std::array<float,4>>(x,y);
        return image;
    };
    const auto first=render(input); unsigned lit=0;
    for(const auto& pixel:first) lit+=std::abs(pixel[0])+std::abs(pixel[1])+std::abs(pixel[2])+std::abs(pixel[3])>1e-6f;
    require(lit>0 && renderer.textureUploads()==1 && renderer.geometryUploads()==1 && renderer.targetGenerations()==1,
        "star renderer first persistent image");
    state.time+=.31f; input.state=state; const auto second=render(input); unsigned changed=0;
    for(std::size_t n=0;n<first.size();++n) changed+=std::abs(first[n][3]-second[n][3])>1e-5f;
    require(changed>0 && renderer.textureUploads()==1 && renderer.geometryUploads()==1 && renderer.targetGenerations()==1,
        "star renderer reuses resources and responds to time");
    state.viewport={71,53}; input.state=state; const auto resized=render(input);
    require(resized.size()==71u*53u && renderer.targetGenerations()==2 &&
        renderer.textureUploads()==1 && renderer.geometryUploads()==1,"star renderer resize only rebuilds targets");
    auto changedBloom=bloom; ++changedBloom.revision; changedBloom.mips[0].bytes[0]^=1;
    state.bloomRevision=changedBloom.revision; input={state,&geometry,&changedBloom};
    render(input); require(renderer.textureUploads()==2 && renderer.geometryUploads()==1,
        "star renderer texture mutation refresh");
    auto incompatible=changedBloom; incompatible.filter=SkyTextureFilter::Linear;
    ++incompatible.revision; state.bloomRevision=incompatible.revision; input={state,&geometry,&incompatible};
    require(renderer.record(input)==E_INVALIDARG && !renderer.poisoned(),
        "star renderer rejects immutable sampler mutation before recording");
    std::cout<<"[PASS] Persistent native star renderer: exact owned input, time response, PSO/resource reuse, resize and fence retirement; lit="
        <<lit<<" time-negative="<<changed<<std::endl;
}

inline void runSkyStarScene(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    auto bloom=starOwnerTexture(); auto geometry=starOwnerGeometry();
    SkyStarState state; state.identity={7,11,13,17}; state.viewport={64,48};
    state.sourceAlpha=state.customAlpha=.6f; state.time=2.25f;
    state.bloomResource=bloom.resource; state.bloomRevision=bloom.revision;
    state.mainView=state.shaderReady=state.bloomReady=true;
    const SkyStarDrawInput input{state,&geometry,&bloom};
    require(input.valid(),"star scene input fixture");

    SkyStarPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    config.emissive=true; config.blend=true; config.additive=true;
    config.depth=true; config.writeDepth=false;
    config.preserveEmissiveAlpha=true;
    SkyStarRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,bloom)),"star scene production renderer");
    require(SUCCEEDED(renderer.record(input)),"star scene production record");
    ID3D12Resource* planes[4]={}; for(unsigned n=0;n<4;++n) planes[n]=renderer.output(n);
    CloudOutputSnapshot snapshot; require(SUCCEEDED(snapshot.create(device,planes,4)) &&
        SUCCEEDED(snapshot.record(renderer.readbackCommands(),planes,4)),"star scene owned MRT snapshot");
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait()),"star scene producer retirement");

    CloudCommandContext consumer; require(SUCCEEDED(consumer.create(device,queue)) &&
        SUCCEEDED(consumer.begin()),"star scene consumer commands");
    const Config sceneConfig{{64,48},{64,48}};
    CloudSceneFrame scene;
    const Id fenceIdentity=reinterpret_cast<Id>(consumer.fence());
    require(SUCCEEDED(scene.create(device,sceneConfig,reinterpret_cast<Id>(&scene),fenceIdentity)),
        "star scene owner");
    const Frame sceneFrame{7,0,Reset::FirstFrame};
    SpecialSceneInput special(sceneFrame,{64,48});
    require(special.add(SpecialSourceKind::SkyStar,snapshot,7,{64,48}) && special.valid() &&
        special.count()==1 && special.layer(0).kind==SpecialSourceKind::SkyStar,
        "star typed special-source admission");
    require(SUCCEEDED(scene.record(consumer.list(),special)),"star typed scene composition");
    CloudReadback sourceRead,finalRead;
    require(SUCCEEDED(sourceRead.create(device,snapshot.resource(3),64,48)) &&
        SUCCEEDED(sourceRead.record(consumer.list(),snapshot.resource(3))) &&
        SUCCEEDED(finalRead.create(device,scene.finalColor(),64,48)) &&
        SUCCEEDED(finalRead.record(consumer.list(),scene.finalColor())) &&
        SUCCEEDED(scene.seal(consumer.recordingValue())) && SUCCEEDED(consumer.submit()) &&
        SUCCEEDED(consumer.wait()) && SUCCEEDED(scene.retire(fenceIdentity,consumer.submitted())),
        "star scene submission and retirement");
    CloudReadbackStats sourceStats,finalStats;
    CloudAdditiveReadbackStats singleStats;
    const CloudReadback* singleSource[]={&sourceRead};
    const SpecialSourceKind singleKind[]={SpecialSourceKind::SkyStar};
    require(SUCCEEDED(sourceRead.inspect(sourceStats)) && SUCCEEDED(finalRead.inspect(finalStats)) &&
        sourceStats.valid() && finalStats.valid() && sourceStats.pixels==64u*48u &&
        finalStats.pixels==sourceStats.pixels &&
        SUCCEEDED(CloudReadback::inspectSpecialSceneRgb(singleSource,singleKind,1,finalRead,
            singleStats)) && singleStats.valid(),
        "star emissive survives typed scene composition exactly");

    SpecialSceneInput full(sceneFrame,{64,48});
    require(full.add(SpecialSourceKind::SkyHaze,snapshot,7,{64,48}) &&
        full.add(SpecialSourceKind::SkyStar,snapshot,7,{64,48}) &&
        full.add(SpecialSourceKind::SkyCloud,snapshot,7,{64,48}) && full.completeSky(),
        "complete typed sky source order");
    SpecialSceneInput reversed(sceneFrame,{64,48});
    require(reversed.add(SpecialSourceKind::SkyCloud,snapshot,7,{64,48}) &&
        !reversed.add(SpecialSourceKind::SkyStar,snapshot,7,{64,48}),
        "reversed star source order rejected");

    CloudCommandContext fullConsumer; require(SUCCEEDED(fullConsumer.create(device,queue)) &&
        SUCCEEDED(fullConsumer.begin()),"three-layer sky scene commands");
    CloudSceneFrame fullScene;
    const Id fullFenceIdentity=reinterpret_cast<Id>(fullConsumer.fence());
    require(SUCCEEDED(fullScene.create(device,sceneConfig,reinterpret_cast<Id>(&fullScene),fullFenceIdentity)) &&
        SUCCEEDED(fullScene.record(fullConsumer.list(),full)),"three-layer typed sky scene composition");
    std::array<CloudReadback,3> fullSources;
    CloudReadback fullResult;
    HRESULT fullHr=S_OK;
    for(auto& source:fullSources)
    {
        if(SUCCEEDED(fullHr)) fullHr=source.create(device,snapshot.resource(3),64,48);
        if(SUCCEEDED(fullHr)) fullHr=source.record(fullConsumer.list(),snapshot.resource(3));
    }
    if(SUCCEEDED(fullHr)) fullHr=fullResult.create(device,fullScene.finalColor(),64,48);
    if(SUCCEEDED(fullHr)) fullHr=fullResult.record(fullConsumer.list(),fullScene.finalColor());
    if(SUCCEEDED(fullHr)) fullHr=fullScene.seal(fullConsumer.recordingValue());
    if(SUCCEEDED(fullHr)) fullHr=fullConsumer.submit();
    if(SUCCEEDED(fullHr)) fullHr=fullConsumer.wait();
    if(SUCCEEDED(fullHr)) fullHr=fullScene.retire(fullFenceIdentity,fullConsumer.submitted());
    CloudAdditiveReadbackStats fullStats;
    const CloudReadback* fullSourcePointers[]={&fullSources[0],&fullSources[1],&fullSources[2]};
    const SpecialSourceKind fullKinds[]={SpecialSourceKind::SkyHaze,
        SpecialSourceKind::SkyStar,SpecialSourceKind::SkyCloud};
    const HRESULT fullInspect=CloudReadback::inspectSpecialSceneRgb(
        fullSourcePointers,fullKinds,3,fullResult,fullStats);
    require(SUCCEEDED(fullHr) && SUCCEEDED(fullInspect) && fullStats.valid(),
        "three-layer haze-star-cloud typed image");
    std::cout<<"[PASS] Native star scene: production alpha-add HDR MRT, owned snapshot, exact typed emissive composition and three-layer sky blend; hash=0x"
        <<std::hex<<sourceStats.hash<<std::dec<<" max3="<<fullStats.maximumError<<std::endl;
}
}
