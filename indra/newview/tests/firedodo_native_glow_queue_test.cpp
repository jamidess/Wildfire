// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <utility>
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_bloom_scene.h"
#define FIREDODO_GLOW_TEST_HELPERS_ONLY
#include "firedodo_native_glow_test.cpp"

static std::unique_ptr<OrderedAlphaSceneRecording> orderedGlow(ID3D12Device* device,Id frameNumber)
{
    glow_test::Glow front,back; front.base=texture(21001,{{0,0,0,.4f}}); back.base=texture(21002,{{0,0,0,.7f}});
    auto glowPacket=glow_test::capture({front,back});
    std::vector<GlowDrawSource> gs{front.source(21101),back.source(21102)};
    require(glowPacket.capture({frameNumber,1,21100,1},gs.data(),gs.size())==GrassCheck::Ready,"queue frame-bound glow bank");
    auto glow=std::make_unique<GlowSceneRecorder>();
    require(SUCCEEDED(glow->create(device,glowPacket,glow_test::camera({front,back}))),"queue glow bank owner");
    std::array<SkyTextureSnapshot,2> images{{texture(21201,{{1,0,0,.25f}}),texture(21202,{{0,0,1,.5f}})}};
    std::array<AlphaBlendDrawSource,2> sources{};
    for(unsigned n=0;n<2;++n)
    {
        sources[n].geometry=front.source(21301+n).geometry; sources[n].geometry.texture=&images[n];
        for(auto& v:front.vertices) v.color={{255,255,255,255}};
        sources[n].state.minimumAlpha=0; sources[n].state.fullbright=true;
        sources[n].state.cullMode=AlphaBlendCullMode::None; sources[n].state.depthWrite=false;
    }
    AlphaBlendSnapshot packet; require(packet.capture({frameNumber,1,21300,1},sources.data(),sources.size())==GrassCheck::Ready,"queue frame-bound alpha bank");
    auto simple=std::make_unique<AlphaBlendSceneRecorder>();
    require(SUCCEEDED(simple->create(device,packet,glow_test::camera({front,back}),TerrainLightingParameters{})),"queue alpha bank owner");
    auto ordered=std::make_unique<OrderedAlphaSceneRecording>();
    require(ordered->append(std::move(simple),nullptr,{
        {AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::Glow,0,1},
        {AlphaShaderFamily::Simple,1,1},{AlphaShaderFamily::Glow,1,1}},nullptr,std::move(glow)),
        "queue alpha/glow sorted groups reuse bank descriptors");
    return ordered;
}
static std::unique_ptr<GlowSceneRecorder> opaqueGlowBank(ID3D12Device* device,Id frameNumber,unsigned width=extent)
{
    glow_test::Glow simple,pbr,hidden;
    simple.base=texture(21901,{{0,0,0,.8f}}); simple.state.colorWriteMask=8;
    simple.state.raster.blendSource=1; simple.state.polygonOffsetFill=true;
    simple.state.polygonOffsetDepthUnit=0x1p-23f;
    simple.state.polygonOffsetFactor=-1; simple.state.polygonOffsetUnits=-1;
    pbr.state.pbr=true; pbr.state.colorWriteMask=8; pbr.state.raster.blendEnabled=false;
    pbr.state.minimumAlpha=-1;
    for(auto& vertex:pbr.vertices) vertex.position[1]=(vertex.position[1]-1)*.5f;
    // The stock PBR pool has blending disabled and replaces alpha; the later
    // Simple pool adds. Preserve that observed order instead of summing PBR.
    hidden=simple; hidden.base=texture(21902,{{0,0,0,1}});
    for(auto& vertex:hidden.vertices) vertex.position[2]=.95f;
    std::vector<glow_test::Glow> draws{pbr,simple,hidden};
    std::vector<GlowDrawSource> sources;
    for(unsigned n=0;n<draws.size();++n) sources.push_back(draws[n].source(21910+n));
    GlowSnapshot packet;
    require(packet.capture({frameNumber,1,21920,1},sources.data(),sources.size())==GrassCheck::Ready,"opaque glow bank owns actual PBR/static additive states");
    auto camera=glow_test::camera(draws); camera.width=width;
    auto result=std::make_unique<GlowSceneRecorder>();
    require(SUCCEEDED(result->create(device,packet,camera)),"opaque glow frame/device/extent bank"); return result;
}
static std::unique_ptr<AlphaBlendSceneRecorder> preWaterBank(ID3D12Device* device,Id frameNumber)
{
    glow_test::Glow quad; for(auto& vertex:quad.vertices) vertex.color={{255,255,255,255}};
    quad.base=texture(21930,{{0,1,0,.25f}});
    AlphaBlendDrawSource source; source.geometry=quad.source(21931).geometry;
    source.state.minimumAlpha=0; source.state.fullbright=true;
    source.state.cullMode=AlphaBlendCullMode::None; source.state.depthWrite=false;
    AlphaBlendSnapshot packet;
    require(packet.capture({frameNumber,1,21932,1},&source,1)==GrassCheck::Ready,"pre-water native alpha bank");
    auto result=std::make_unique<AlphaBlendSceneRecorder>();
    require(SUCCEEDED(result->create(device,packet,glow_test::camera({quad}),TerrainLightingParameters{})),"pre-water alpha owner"); return result;
}
static void sceneQueue(ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign,bool earlyGlow=false)
{
    constexpr Id frameNumber=22001; std::string diagnostic;
    glow_test::Glow opaque; for(auto& vertex:opaque.vertices) { vertex.position[2]=.9f; vertex.color={{255,255,255,255}}; }
    opaque.base=texture(22003,{{0,0,0,1}}); auto opaqueSource=opaque.source(22005).geometry;
    GrassSnapshot opaquePacket; require(opaquePacket.capture({frameNumber,1,22009,1},&opaqueSource,1)==GrassCheck::Ready,"native opaque packet");
    TerrainPipelineConfig nativeConfig; nativeConfig.layout=CloudTargetLayout::ViewerHDR;
    GrassRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,nativeConfig,opaquePacket,&diagnostic,TexturedMeshMode::OpaqueSimple))&&
        SUCCEEDED(renderer.record(opaquePacket,glow_test::camera({opaque}))),"native opaque producer");
    TerrainOutputSnapshot opaqueOutput;
    require(SUCCEEDED(renderer.snapshot(opaqueOutput))&&SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"native opaque producer fence");
    Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner opaqueOwner; TerrainSceneInput opaqueInput;
    require(opaqueOwner.adopt(std::move(opaqueOutput),frame,{extent,extent},opaqueInput,Opaque),"owned native opaque frame");
    CloudCommandContext prep; require(SUCCEEDED(prep.create(device,queue))&&SUCCEEDED(prep.begin()),"scene source preparation");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lighting;
    require(SUCCEEDED(deferred.record(device,prep.list(),opaqueInput))&&
        SUCCEEDED(lighting.record(device,prep.list(),deferred,TerrainLightingParameters{},&diagnostic)),"native opaque lighting");
    TerrainLitSceneInput litInput; LitSceneLayerSet geometry;
    require(litInput.bind(lighting,deferred)&&geometry.add(litInput),"native scene typed geometry");
    std::array<Target,4> skyTargets; std::array<ID3D12Resource*,4> skyPlanes{};
    for(unsigned n=0;n<4;++n) { skyTargets[n].create(device); skyTargets[n].clear(prep.list(),{{0,0,0,0}},false);
        skyTargets[n].forReadback(prep.list()); skyPlanes[n]=skyTargets[n].color.Get(); }
    CloudOutputSnapshot sky;
    require(SUCCEEDED(sky.create(device,skyPlanes.data(),4))&&SUCCEEDED(sky.record(prep.list(),skyPlanes.data(),4)),"owned zero-alpha sky");
    SpecialSceneInput special(frame,{extent,extent});
    require(special.add(SpecialSourceKind::SkyHaze,sky,frame.number,{extent,extent}),"typed sky");
    Target water; water.create(device);
    water.clear(prep.list(),earlyGlow?V4{{0,0,0,0}}:V4{{.25f,.5f,.75f,.5f}},false);
    if(earlyGlow)
    {
        const D3D12_RECT right={extent/2,0,extent,extent}; const V4 waterColor{{.25f,.5f,.75f,.5f}};
        prep.list()->ClearRenderTargetView(water.rtv->GetCPUDescriptorHandleForHeapStart(),waterColor.data(),1,&right);
    }
    water.forReadback(prep.list());
    require(SUCCEEDED(prep.submit())&&SUCCEEDED(prep.wait(30000)),"native geometry/sky/water source fence");
    auto ordered=orderedGlow(device,frameNumber); auto wrongAlpha=orderedGlow(device,frameNumber+1);
    auto opaqueGlow=earlyGlow?opaqueGlowBank(device,frameNumber):nullptr;
    auto preWater=earlyGlow?preWaterBank(device,frameNumber):nullptr;
    BloomParameters parameters; parameters.enabled=false; parameters.noise=false;
    BloomSceneRecorder bloom,wrongFrame,wrongExtent,wrongDevice;
    require(SUCCEEDED(bloom.create(device,frameNumber,{extent,extent},parameters))&&
        SUCCEEDED(wrongFrame.create(device,frameNumber+1,{extent,extent},parameters))&&
        SUCCEEDED(wrongExtent.create(device,frameNumber,{extent+1,extent},parameters))&&
        SUCCEEDED(wrongDevice.create(foreign,frameNumber,{extent,extent},parameters)),"valid postprocess mismatch controls");
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue scene;
    require(SUCCEEDED(timeline.create(device,queue))&&SUCCEEDED(scene.create(device,timeline,resolver,{{extent,extent},{extent,extent}},1)),"actual submission-backed native scene");
    ResolvedSceneSubmission ticket;
    if(earlyGlow)
    {
        auto badFrame=opaqueGlowBank(device,frameNumber+1),badExtent=opaqueGlowBank(device,frameNumber,extent+1);
        auto badDevice=opaqueGlowBank(foreign,frameNumber),used=opaqueGlowBank(device,frameNumber); GlowSceneRecorder notReady;
        Target priorTarget; priorTarget.create(device); CloudCommandContext priorCommands;
        require(SUCCEEDED(priorCommands.create(device,queue))&&SUCCEEDED(priorCommands.begin()),"recorded opaque glow admission control context");
        priorTarget.clear(priorCommands.list(),{{0,0,0,0}},false);
        require(SUCCEEDED(used->record(priorCommands.list(),priorTarget.color.Get(),priorTarget.depth.Get(),extent,extent))&&
            SUCCEEDED(priorCommands.submit())&&SUCCEEDED(priorCommands.wait(30000)),"opaque glow control already consumed actual generation");
        for(auto* invalid:{badFrame.get(),badExtent.get(),badDevice.get(),&notReady})
            require(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,preWater.get(),ordered.get(),&bloom,invalid)==E_INVALIDARG&&
                !scene.poisoned()&&scene.inFlight()==0&&!preWater->recorded()&&!ordered->recorded()&&!bloom.recorded()&&!opaqueGlow->recorded(),
                "opaque glow mismatched frame/extent/device or unready rejects all commands before valid retry");
        require(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,preWater.get(),ordered.get(),&bloom,used.get())==E_INVALIDARG&&
            !scene.poisoned()&&scene.inFlight()==0&&!opaqueGlow->recorded()&&!preWater->recorded()&&!ordered->recorded()&&!bloom.recorded(),
            "already recorded opaque glow rejects reuse before any new stage records");
        for(auto* alias:std::array<AlphaSceneRecording*,2>{{preWater.get(),ordered.get()}})
            require(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,preWater.get(),ordered.get(),&bloom,alias)==E_INVALIDARG&&
                scene.inFlight()==0&&!alias->recorded(),"opaque glow cannot alias either alpha stage");
        require(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,preWater.get(),ordered.get(),nullptr,opaqueGlow.get())==E_INVALIDARG&&
            scene.inFlight()==0&&!opaqueGlow->recorded(),"opaque glow requires postprocess alpha ownership contract");
    }
    for(auto* invalid:{&wrongFrame,&wrongExtent,&wrongDevice})
    {
        require(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,nullptr,ordered.get(),invalid)==E_INVALIDARG&&
            !scene.poisoned()&&scene.inFlight()==0&&!ordered->recorded()&&!invalid->recorded(),
            "wrong frame/extent/device postprocessor rejects before commands or alpha mutate");
    }
    require(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,nullptr,wrongAlpha.get(),&bloom)==E_INVALIDARG&&
        !bloom.recorded()&&!wrongAlpha->recorded()&&scene.inFlight()==0,"wrong alpha frame rejects before postprocess commands");
    require(SUCCEEDED(scene.begin(special,geometry,ticket,false,water.color.Get(),nullptr,preWater.get(),ordered.get(),&bloom,opaqueGlow.get())),
        "valid typed native scene retries after all rejected admissions");
    require(ticket.coverage==(Sky|Opaque|Water|Alpha)&&ordered->recorded()&&bloom.recorded(),"exact native coverage and same-generation postprocess");
    ResolvedSceneRecording recording; require(SUCCEEDED(scene.recording(ticket,recording))&&recording.valid(),"resolved native resources");
    D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={recording.depth,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
    recording.commands->ResourceBarrier(1,&barrier); CloudReadback rgb,depth;
    require(SUCCEEDED(rgb.create(device,recording.finalColor,extent,extent))&&SUCCEEDED(rgb.record(recording.commands,recording.finalColor))&&
        SUCCEEDED(depth.create(device,recording.depth,extent,extent))&&SUCCEEDED(depth.record(recording.commands,recording.depth)),"resolved color/depth after glow readback");
    std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); recording.commands->ResourceBarrier(1,&barrier);
    require(SUCCEEDED(scene.submit(ticket))&&SUCCEEDED(scene.wait(ticket,30000)),"native final scene consumer fence");
    const float expectedAlpha=.4f*(128.f/255)*.5f+.7f*(128.f/255);
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
    {
        V4 pixel{}; float z=0; require(SUCCEEDED(rgb.copyRgbaPixel(x,y,pixel))&&SUCCEEDED(depth.copyR32fPixel(x,y,z)),"scene pixel decode");
        const bool uncovered=earlyGlow&&x<extent/2;
        close(pixel[0],uncovered?.125f:.21875f,"pre-water/water RGB followed by alpha red then alpha blue, opaque glow leaves RGB untouched");
        close(pixel[1],uncovered?.09375f:.1875f,"native RGB surviving alpha-only opaque and sorted glow");
        close(pixel[2],uncovered?.5f:.78125f,"native RGB followed by final alpha blue");
        // PBR covers only the bottom half. The top-left Simple-only region
        // exposes a missing early zero seed instead of hiding it under PBR's
        // disabled-blend alpha replacement.
        const float opaqueEnergy=((y>=extent/2?linear(.8f):0)+.8f)*(128.f/255);
        close(pixel[3],expectedAlpha+(uncovered?opaqueEnergy*.75f*.75f*.5f:0),
            "opaque seed before PBR replacement/static addition, pre/post alpha suppression, covered water clears only covered glow and hidden glow fails depth");
        close(z,.9f,"glow reset, read-only alpha and disabled bloom preserve native opaque depth",.000001f);
    }
    require(SUCCEEDED(scene.release(ticket))&&scene.inFlight()==0,"scene owner release follows authoritative fence");
    std::cout<<"[PASS] Actual ResolvedSceneQueue/CloudSceneRing: "<<(earlyGlow?
        "geometry -> alpha seed -> PBR replacement/Simple additive opaque glow -> pre-water alpha -> partial water clear -> sorted alpha/glow -> disabled bloom":
        "water -> native alpha seed zero -> Alpha/Glow group tape -> disabled bloom")
        <<" -> resolve; exact coverage/depth/RGB and suppression, admission before commands and valid retry"<<std::endl;
}

int main()
{
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i)
    {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"hardware GPU"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"debug messages");
    D3D12_COMMAND_QUEUE_DESC qd={}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue))),"GPU queue");
    Com<IDXGIFactory4> foreignFactory; Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&foreignFactory)))&&SUCCEEDED(foreignFactory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"distinct canonical device admission control");
    sceneQueue(device.Get(),queue.Get(),foreign.Get());
    sceneQueue(device.Get(),queue.Get(),foreign.Get(),true);
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i)
    {
        SIZE_T size=0; messages->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); require(SUCCEEDED(messages->GetMessage(i,message,&size)),"debug read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug error/corruption"); }
    }
    std::cout<<"[PASS] Native glow scene integration D3D12 debug: no errors/corruption"<<std::endl;
}
