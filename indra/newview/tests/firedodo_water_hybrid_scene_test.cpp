// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Focused hardware regression for pre-water OpenGL + native water composition.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <vector>
static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_terrain_pipeline_test.h"
#include "../firedodo_native_water_scene_resources.h"
#include "../firedodo_native_resolved_scene_queue.h"
using namespace firedodo_native;
using namespace firedodo_native_test;

static void runHybrid(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    constexpr unsigned width=7,height=5;
    const Config config{{width,height},{width,height}};
    const Frame frame{211,0,Reset::FirstFrame,0,0,1};
    auto terrain=terrainRasterFixture(); TerrainRenderer renderer;
    TerrainFrameView view; view.width=width; view.height=height;
    view.matrices.push_back(terrainIdentityMatrices());
    TerrainOutputSnapshot snapshot;
    require(SUCCEEDED(renderer.create(device,queue,TerrainPipelineConfig{},terrain)) &&
        SUCCEEDED(renderer.record(terrain,view)) && SUCCEEDED(renderer.snapshot(snapshot)) &&
        SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait()),"terrain fixture retirement");
    TerrainSceneFrameOwner terrainOwner; TerrainSceneInput terrainInput;
    require(terrainOwner.adopt(std::move(snapshot),frame,config.render,terrainInput),"terrain fixture input");
    CloudCommandContext producer;
    require(SUCCEEDED(producer.create(device,queue)) && SUCCEEDED(producer.begin()),"hybrid fixture commands");
    TerrainDeferredSceneFrame deferred;
    TerrainLightingDiagnosticFrame lighting;
    TerrainLightingParameters lightingParameters;
    require(SUCCEEDED(deferred.record(device,producer.list(),terrainInput)) &&
        SUCCEEDED(lighting.record(device,producer.list(),deferred,lightingParameters)),"hybrid lit geometry fixture");
    TerrainLitSceneInput lit; LitSceneLayerSet geometry;
    require(lit.bind(lighting,deferred) && geometry.add(lit),"hybrid geometry input");

    std::vector<float> background(width*height*4),backgroundDepth(width*height);
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
        const auto pixel=y*width+x;
        background[pixel*4]=2.f+y*.125f;
        background[pixel*4+1]=x*.0625f;
        background[pixel*4+2]=.25f;
        // Captured alpha is deliberately zero: this is an opaque scene base.
        background[pixel*4+3]=0;
        backgroundDepth[pixel]=x==0?.125f+y*.015625f:.75f+y*.015625f;
    }
    WaterFloatTextureUpload colorUpload,depthUpload;
    require(SUCCEEDED(colorUpload.create(device,width,height,background,4)) &&
        SUCCEEDED(depthUpload.create(device,width,height,backgroundDepth,1)) &&
        colorUpload.record(producer.list()) && depthUpload.record(producer.list()),"bottom-left scene upload");
    Targets water;
    require(SUCCEEDED(water.create(device,config)),"synthetic native water targets");
    D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.NumDescriptors=1;
    heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    Com<ID3D12DescriptorHeap> rtv,dsv;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv))),"water RTV");
    heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&dsv))),"water DSV");
    const auto colorHandle=rtv->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(water.color.Get(),nullptr,colorHandle);
    D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D32_FLOAT;
    depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    const auto depthHandle=dsv->GetCPUDescriptorHandleForHeapStart();
    device->CreateDepthStencilView(water.depth.Get(),&depthView,depthHandle);
    const float clear[]={0,0,0,0},partial[]={.25f,.5f,1,.5f},full[]={.25f,.5f,1,1};
    const float negligible[]={60000,60000,60000,.00005f};
    producer.list()->ClearRenderTargetView(colorHandle,clear,0,nullptr);
    const D3D12_RECT partialRect={1,0,2,height},fullRect={2,0,width-1,height};
    producer.list()->ClearRenderTargetView(colorHandle,partial,1,&partialRect);
    producer.list()->ClearRenderTargetView(colorHandle,full,1,&fullRect);
    const D3D12_RECT negligibleRect={width-1,0,width,height};
    producer.list()->ClearRenderTargetView(colorHandle,negligible,1,&negligibleRect);
    producer.list()->ClearDepthStencilView(depthHandle,D3D12_CLEAR_FLAG_DEPTH,.375f,0,0,nullptr);
    transition(producer.list(),water.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(producer.list(),water.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12Resource* skySources[]={renderer.output(0),renderer.output(1),renderer.output(2),water.color.Get()};
    CloudOutputSnapshot sky;
    require(SUCCEEDED(sky.create(device,skySources,4)) && SUCCEEDED(sky.record(producer.list(),skySources,4)) &&
        SUCCEEDED(producer.submit()) && SUCCEEDED(producer.wait()),"hybrid fixture submission retires");
    SpecialSceneInput skyInput(frame,config.render);
    require(skyInput.add(SpecialSourceKind::SkyHaze,sky,frame.number,config.render),"hybrid sky fixture");
    WaterHybridSceneInput input;
    input.frame=frame.number; input.extent=config.render;
    input.color=colorUpload.texture; input.depth=depthUpload.texture; input.waterDepth=water.depth;
    require(input.matches(frame,config.render),"hybrid same-frame resource contract");

    const auto verify=[&](const std::vector<float>& colors,const std::vector<float>& depths) {
        require(colors.size()==width*height*4 && depths.size()==width*height,"hybrid readback dimensions");
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            const auto pixel=y*width+x,glPixel=(height-1-y)*width+x;
            const float alpha=x==0 || x==width-1?0.f:x==1?.5f:1.f;
            for(unsigned c=0;c<3;++c) {
                const float expected=background[glPixel*4+c]*(1-alpha)+full[c]*alpha;
                require(std::abs(colors[pixel*4+c]-expected)<.002f,"flipped background + water color before resolve");
            }
            const float expectedDepth=alpha>0?std::min(backgroundDepth[glPixel],.375f):backgroundDepth[glPixel];
            require(colors[pixel*4+3]==1 && depths[pixel]==expectedDepth,"excluded avatar and visible-water depth before resolve");
        }
    };

    // Exercise the production typed queue, including rejection before recording.
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue scene;
    require(SUCCEEDED(timeline.create(device,queue)) && SUCCEEDED(scene.create(device,timeline,resolver,config,1)),"hybrid scene queue");
    ResolvedSceneSubmission ticket;
    auto stale=input; ++stale.frame;
    require(scene.begin(skyInput,geometry,ticket,true,water.color.Get(),&stale)==E_INVALIDARG &&
        !ticket.owner && !scene.poisoned(),"stale hybrid rejected before slot mutation");
    auto wrongSize=input; ++wrongSize.extent.width;
    require(scene.begin(skyInput,geometry,ticket,true,water.color.Get(),&wrongSize)==E_INVALIDARG &&
        scene.begin(skyInput,geometry,ticket,true,nullptr,&input)==E_INVALIDARG && !scene.poisoned(),"hybrid extent and missing-water rejection");
    require(SUCCEEDED(scene.begin(skyInput,geometry,ticket,true,water.color.Get(),&input)) &&
        ticket.coverage==(Sky|Terrain|Water),"hybrid preserves native coverage accounting");
    ResolvedSceneRecording recording;
    require(SUCCEEDED(scene.recording(ticket,recording)),"hybrid recorded scene");
    CloudReadback colorRead,depthRead;
    require(SUCCEEDED(colorRead.create(device,recording.finalColor,width,height)) &&
        SUCCEEDED(depthRead.create(device,recording.depth,width,height)) &&
        SUCCEEDED(colorRead.record(recording.commands,recording.finalColor)),"resolved hybrid color readback");
    transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depthRead.record(recording.commands,recording.depth)),"resolved hybrid depth readback");
    transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    ResolvedSceneConsumer consumer;
    require(SUCCEEDED(scene.submitForConsumers(ticket,consumer)) && SUCCEEDED(scene.finishConsumers(consumer)) &&
        SUCCEEDED(scene.wait(ticket)),"hybrid scene and consumers retire");
    std::vector<float> colors,depths;
    require(SUCCEEDED(colorRead.copyRgba32f(colors)) && SUCCEEDED(depthRead.copyR32f(depths)),"hybrid resolved data");
    verify(colors,depths);
    require(SUCCEEDED(scene.release(ticket)) && SUCCEEDED(timeline.stopAndDrain()),"hybrid queue releases retired slot");
    std::cout<<"[PASS] Typed queue: flipped HDR background, avatar cutouts, shoreline alpha, water depth, stale rejection and retirement"<<std::endl;

    // Repeat the compositor with the same sources after retirement to catch
    // incorrect source-state restoration or descriptor reuse.
    Targets destination; WaterHybridSceneComposer composer; CloudCommandContext commands;
    require(SUCCEEDED(destination.create(device,config)) && SUCCEEDED(composer.create(device)) &&
        SUCCEEDED(commands.create(device,queue)),"hybrid compositor reuse fixture");
    for(unsigned repeat=0;repeat<2;++repeat) {
        CloudReadback directColor,directDepth;
        require(SUCCEEDED(directColor.create(device,destination.color.Get(),width,height)) &&
            SUCCEEDED(directDepth.create(device,destination.depth.Get(),width,height)),"hybrid direct readbacks");
        require(SUCCEEDED(commands.begin()),"hybrid repeat commands");
        require(composer.record(commands.list(),destination.color.Get(),input,destination.color.Get(),destination.depth.Get())==E_INVALIDARG &&
            !composer.recorded(),"hybrid source/destination alias rejected transactionally");
        require(SUCCEEDED(composer.record(commands.list(),water.color.Get(),input,destination.color.Get(),destination.depth.Get())) &&
            composer.record(commands.list(),water.color.Get(),input,destination.color.Get(),destination.depth.Get())==E_UNEXPECTED,"hybrid descriptors cannot be overwritten while recorded");
        transition(commands.list(),destination.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(commands.list(),destination.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(directColor.record(commands.list(),destination.color.Get())) &&
            SUCCEEDED(directDepth.record(commands.list(),destination.depth.Get())),"hybrid repeat copies");
        transition(commands.list(),destination.color.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(commands.list(),destination.depth.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait()) &&
            SUCCEEDED(directColor.copyRgba32f(colors)) && SUCCEEDED(directDepth.copyR32f(depths)),"hybrid repeat retires");
        verify(colors,depths); composer.recycle();
    }
    std::cout<<"[PASS] Compositor reuse: source states restored, aliases rejected and descriptors retained until retirement"<<std::endl;

    Submission nativeTimeline; CopySceneResolver nativeResolver; ResolvedSceneQueue nativeScene;
    require(SUCCEEDED(nativeTimeline.create(device,queue)) &&
        SUCCEEDED(nativeScene.create(device,nativeTimeline,nativeResolver,config,1)) &&
        SUCCEEDED(nativeScene.begin(skyInput,geometry,ticket,true,water.color.Get())) &&
        SUCCEEDED(nativeScene.recording(ticket,recording)),"native-only comparison recording");
    CloudReadback nativeDepth;
    require(SUCCEEDED(nativeDepth.create(device,recording.depth,width,height)),"native-only depth fixture");
    transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(nativeDepth.record(recording.commands,recording.depth)),"native-only depth copy");
    transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(nativeScene.submitForConsumers(ticket,consumer)) &&
        SUCCEEDED(nativeScene.finishConsumers(consumer)) && SUCCEEDED(nativeScene.wait(ticket)) &&
        SUCCEEDED(nativeDepth.copyR32f(depths)) && depths.front()==.5f &&
        SUCCEEDED(nativeScene.release(ticket)) && SUCCEEDED(nativeTimeline.stopAndDrain()),"native-only path retains native geometry depth");
    std::cout<<"[PASS] Native-only comparison retains the original scene composition"<<std::endl;
}

int main()
{
    Com<ID3D12Debug> debug;
    if(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
    else std::cout<<"[NOTE] D3D12 debug layer unavailable"<<std::endl;
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
           SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"D3D12 hardware required");
    Com<ID3D12InfoQueue> messages; device.As(&messages);
    D3D12_COMMAND_QUEUE_DESC queueDesc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"direct queue");
    runTerrainRenderer(device.Get(),queue.Get());
    runHybrid(device.Get(),queue.Get());
    if(messages) for(UINT64 n=0;n<messages->GetNumStoredMessages();++n) {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes);
        std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug error");
        }
    }
    if(messages) std::cout<<"[PASS] D3D12 debug layer: no errors/corruption"<<std::endl;
    return 0;
}
