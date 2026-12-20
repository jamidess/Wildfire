// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_native_tree_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_terrain_deferred_scene.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_cloud_scene.h"

#include <array>
#include <cmath>

namespace firedodo_native_test
{
inline void runTreeMatrixContract()
{
    using namespace firedodo_native;
    const std::array<float,9> gl{{1,4,7, 2,5,8, 3,6,9}};
    const auto normal=treeNormalFromOpenGL(gl);
    require(normal==std::array<float,12>{{1,2,3,0, 4,5,6,0, 7,8,9,0}},
        "tree OpenGL mat3 uniform to row-major float3x4 conversion");
    std::cout<<"[PASS] Native tree matrix contract: exact GL normal uniform layout"<<std::endl;
}

inline TreeSnapshot treeRasterFixture()
{
    using namespace firedodo_native;
    std::array<TreeVertex,4> vertices;
    vertices[0].position={-1.f,-1.f,.5f}; vertices[0].normal={0,0,1}; vertices[0].uv={0,1};
    vertices[1].position={-1.f, 1.f,.5f}; vertices[1].normal={0,0,1}; vertices[1].uv={0,0};
    vertices[2].position={ 1.f,-1.f,.5f}; vertices[2].normal={0,0,1}; vertices[2].uv={1,1};
    vertices[3].position={ 1.f, 1.f,.5f}; vertices[3].normal={0,0,1}; vertices[3].uv={1,0};
    // This ordering is counter-clockwise in the render target and therefore
    // certifies the live pipeline's explicit OpenGL-compatible front face.
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    TreeIdentity identity{311,7,19,23};
    TreeDrawSource draw; draw.resource=401; draw.revision=409; draw.vertices=vertices.data();
    draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
    for(unsigned diagonal=0;diagonal<4;++diagonal)
        draw.model[diagonal*5]=draw.previousModel[diagonal*5]=1.f;
    TreeGeometrySnapshot geometry;
    require(geometry.capture(identity,&draw,1)==TreeCheck::Ready,"tree raster geometry fixture");
    SkyTextureSnapshot texture; texture.resource=501; texture.role=SkyTextureRole::Environment;
    texture.format=SkyTextureFormat::SRGBA8; texture.u=texture.v=SkyTextureWrap::Clamp;
    texture.filter=SkyTextureFilter::Point;
    // Left texel must be discarded; right texel proves sRGB sampling rather
    // than treating the source bytes as already-linear values.
    texture.mips={{2,1,{255,0,255,63, 128,64,32,255}}};
    texture.revision=skyTextureContentRevision(texture);
    TreeMaterialState material; TreeSnapshot snapshot;
    require(snapshot.capture(identity,material,texture,geometry)==TreeCheck::Ready,
        "tree raster complete fixture");
    return snapshot;
}

inline float treeSrgbDecode(float value)
{
    return value<=.04045f ? value/12.92f : std::pow((value+.055f)/1.055f,2.4f);
}

inline void runTreePipeline(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=16,height=16,targets=3;
    const auto source=treeRasterFixture(); TreeResourceSet resources;
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    TreeGraphicsPipeline pipeline; std::string diagnostics;
    require(SUCCEEDED(resources.create(device,source)) &&
        SUCCEEDED(pipeline.create(device,config,&diagnostics)),"tree raster resources and pipeline");

    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC colorDesc={}; colorDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    colorDesc.Width=width; colorDesc.Height=height; colorDesc.DepthOrArraySize=colorDesc.MipLevels=1;
    colorDesc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; colorDesc.SampleDesc.Count=1;
    colorDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    std::array<Com<ID3D12Resource>,targets> colors;
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors=targets; Com<ID3D12DescriptorHeap> rtvHeap;
    require(SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtvHeap))),
        "tree raster RTV heap");
    auto rtv=rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const auto rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,targets> handles;
    for(unsigned index=0;index<targets;++index)
    {
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&colorDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&colors[index]))),
            "tree raster target");
        handles[index]=rtv; device->CreateRenderTargetView(colors[index].Get(),nullptr,rtv);
        rtv.ptr+=rtvStep;
    }
    D3D12_RESOURCE_DESC depthDesc=colorDesc; depthDesc.Format=DXGI_FORMAT_R32_TYPELESS;
    depthDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE depthClear={}; depthClear.Format=DXGI_FORMAT_D32_FLOAT;
    depthClear.DepthStencil.Depth=1.f;
    Com<ID3D12Resource> depth;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&depthDesc,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,&depthClear,IID_PPV_ARGS(&depth))),"tree raster depth");
    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc={}; dsvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    dsvDesc.NumDescriptors=1; Com<ID3D12DescriptorHeap> dsvHeap;
    require(SUCCEEDED(device->CreateDescriptorHeap(&dsvDesc,IID_PPV_ARGS(&dsvHeap))),
        "tree raster DSV heap");
    const auto dsv=dsvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D32_FLOAT;
    depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(depth.Get(),&depthView,dsv);

    std::array<Readback,targets> readbacks;
    for(unsigned index=0;index<targets;++index) readbacks[index].create(device,colors[index].Get());
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
        IID_PPV_ARGS(&allocator))) && SUCCEEDED(device->CreateCommandList(0,
        D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),
        "tree raster commands");
    require(resources.recordUploads(list.Get()),"tree raster texture upload and IA state");
    const float clear[4]={-2.f,-2.f,-2.f,-2.f};
    for(const auto handle:handles) list->ClearRenderTargetView(handle,clear,0,nullptr);
    list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
    D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
    D3D12_RECT scissor={0,0,width,height}; list->RSSetViewports(1,&viewport);
    list->RSSetScissorRects(1,&scissor); list->OMSetRenderTargets(targets,handles.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(pipeline.root()); list->SetPipelineState(pipeline.pipeline());
    ID3D12DescriptorHeap* heaps[]={resources.srvHeap(),resources.samplerHeap()};
    list->SetDescriptorHeaps(2,heaps);
    std::array<float,TreeGraphicsPipeline::constantWords> constants{};
    for(unsigned diagonal=0;diagonal<4;++diagonal)
    {
        constants[diagonal*5]=1.f;
        constants[16+diagonal*5]=1.f;
    }
    constants[32]=constants[37]=constants[42]=1.f;
    constants[44]=1.f; constants[49]=1.f; constants[52]=source.material().alphaCutoff;
    list->SetGraphicsRoot32BitConstants(TreeGraphicsPipeline::constantRoot,
        static_cast<UINT>(constants.size()),constants.data(),0);
    list->SetGraphicsRootDescriptorTable(TreeGraphicsPipeline::textureRoot,
        resources.srvHeap()->GetGPUDescriptorHandleForHeapStart());
    list->SetGraphicsRootDescriptorTable(TreeGraphicsPipeline::samplerRoot,
        resources.samplerHeap()->GetGPUDescriptorHandleForHeapStart());
    for(const auto& draw:resources.draws())
        list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
    for(unsigned index=0;index<targets;++index)
    {
        transition(list.Get(),colors[index].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        readbacks[index].copy(list.Get(),colors[index].Get());
    }
    require(SUCCEEDED(list->Close()),"tree raster command close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "tree raster fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"tree raster event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) &&
        SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
        WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"tree raster completion");
    CloseHandle(event); resources.retireUploads();

    for(unsigned target=0;target<targets;++target)
    {
        const auto discarded=readbacks[target].pixel<TerrainFloatPixel>(width/4,height/2);
        for(float value:discarded.value)
            require(value==-2.f,"tree alpha cutoff leaves every MRT unchanged");
    }
    const std::array<std::array<float,4>,targets> expected{{
        {{treeSrgbDecode(128.f/255.f),treeSrgbDecode(64.f/255.f),treeSrgbDecode(32.f/255.f),0.f}},
        {{0.f,0.f,0.f,0.f}},{{.5f,.5f,0.f,.34f}}}};
    for(unsigned target=0;target<targets;++target)
    {
        const auto actual=readbacks[target].pixel<TerrainFloatPixel>(3*width/4,height/2);
        for(unsigned channel=0;channel<4;++channel)
            require(std::isfinite(actual.value[channel]) &&
                std::abs(actual.value[channel]-expected[target][channel])<.0015f,
                "tree sRGB sample and exact deferred MRT oracle");
    }
    require(!resources.stagingHeld(),"tree texture staging retires only after completion");
    std::cout<<"[PASS] Native tree raster: owned indexed draw, sRGB texture, alpha cutoff and three MRT outputs"
        <<std::endl;
}

inline void runTreeRenderer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    const auto source=treeRasterFixture();
    TreeFrameView view; view.width=view.height=16;
    TreeDrawMatrices matrices;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
    {
        matrices.modelViewProjection[diagonal*5]=1.f;
        matrices.modelView[diagonal*5]=1.f;
    }
    matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1.f;
    view.matrices.push_back(matrices);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    TreeRenderer renderer; std::string diagnostics;
    require(SUCCEEDED(renderer.create(device,queue,config,source,&diagnostics)),
        "persistent tree renderer creation");
    for(unsigned generation=0;generation<2;++generation)
    {
        require(SUCCEEDED(renderer.record(source,view)),"persistent tree renderer record");
        TerrainOutputSnapshot output;
        if(!generation)
            require(SUCCEEDED(renderer.snapshot(output)),
                "persistent tree renderer deep output snapshot");
        CloudReadback diffuse;
        require(SUCCEEDED(diffuse.create(device,renderer.output(0),view.width,view.height)) &&
            SUCCEEDED(diffuse.record(renderer.readbackCommands(),renderer.output(0))),
            "persistent tree renderer readback");
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
            "persistent tree renderer submit and retirement");
        CloudReadbackStats stats;
        require(SUCCEEDED(diffuse.inspect(stats)) && stats.valid(),
            "persistent tree renderer finite nonempty output");
        if(!generation)
        {
            Frame frame; frame.number=source.identity().frame; frame.reset=Reset::FirstFrame;
            frame.preExposure=1.f;
            const Extent extent={view.width,view.height};
            TerrainSceneInput rejectedCoverage;
            require(!rejectedCoverage.bind(output,frame,extent,0) &&
                !rejectedCoverage.bind(output,frame,extent,knownCoverage+1),
                "tree scene input rejects empty and unknown coverage transactionally");
            TerrainSceneFrameOwner owner; TerrainSceneInput input;
            require(owner.adopt(std::move(output),frame,extent,input,Opaque|Alpha) &&
                input.coverage()==(Opaque|Alpha),
                "tree output adopts into Opaque|Alpha scene-owned G-buffer generation");
            AdmissionInput treeAdmission; treeAdmission.frame=frame.number;
            treeAdmission.config={{view.width,view.height},{view.width,view.height}};
            treeAdmission.supported=Sky;
            auto staleTreeAdmission=treeAdmission; ++staleTreeAdmission.frame;
            require(!input.apply(staleTreeAdmission) &&
                staleTreeAdmission.supported==Sky && input.apply(treeAdmission) &&
                treeAdmission.supported==(Sky|Opaque|Alpha),
                "tree scene contributes exact frame-bound Opaque|Alpha coverage");
            CloudCommandContext commands;
            require(SUCCEEDED(commands.create(device,queue)) && SUCCEEDED(commands.begin()),
                "tree lighting command context");
            TerrainDeferredSceneFrame scene;
            require(SUCCEEDED(scene.record(device,commands.list(),input)) &&
                scene.coverage()==(Opaque|Alpha),
                "tree scene-owned shader-readable G-buffer preserves coverage");
            TerrainLightingParameters parameters;
            parameters.lightDirection={{0.f,0.f,1.f}};
            parameters.sunlight={{1.f,.8f,.6f}};
            parameters.ambient={{.1f,.1f,.1f}};
            TerrainSunShadowSnapshot sunShadow;
            sunShadow.extent=extent;
            sunShadow.texels.assign(std::size_t(extent.width)*extent.height,.75f);
            TerrainAmbientOcclusionSnapshot ambientOcclusion;
            ambientOcclusion.extent=extent;
            ambientOcclusion.texels.assign(std::size_t(extent.width)*extent.height,.8f);
            TerrainPointLightSnapshot pointLights;
            TerrainPointLight pointLight;
            pointLight.positionEye={{0.f,0.f,1.f}};
            pointLight.radius=10.f;
            pointLight.colorLinear={{.25f,.125f,.0625f}};
            pointLight.falloff=.5f;
            pointLights.lights.push_back(pointLight);
            TerrainSpotLightSnapshot spotLights;
            TerrainSpotLight spotLight;
            spotLight.positionEye={{0.f,0.f,1.f}};
            spotLight.radius=10.f;
            spotLight.colorLinear={{.125f,.25f,.0625f}};
            spotLight.falloff=.5f;
            spotLight.ambiance=.1f;
            spotLight.projectorParameters={{1.f,9.f,0.f,-1.f}};
            spotLights.lights.push_back(spotLight);
            spotLights.projector.resource=601;
            spotLights.projector.role=SkyTextureRole::Environment;
            spotLights.projector.format=SkyTextureFormat::SRGBA8;
            spotLights.projector.u=spotLights.projector.v=SkyTextureWrap::Clamp;
            spotLights.projector.filter=SkyTextureFilter::Point;
            spotLights.projector.mips={{1,1,{255,255,255,255}}};
            spotLights.projector.revision=skyTextureContentRevision(spotLights.projector);
            TerrainLightingDiagnosticFrame lighting; std::string lightingDiagnostics;
            require(SUCCEEDED(lighting.record(device,commands.list(),scene,parameters,
                &lightingDiagnostics,&sunShadow,&ambientOcclusion,&pointLights,
                &spotLights)) && lighting.coverage()==(Opaque|Alpha),
                "tree deferred same-frame shadow, SSAO and local lighting preserves coverage");
            TerrainLitSceneInput litInput;
            require(litInput.bind(lighting,scene) && litInput.valid() &&
                litInput.coverage()==(Opaque|Alpha),
                "lit tree color and depth bind as one Opaque|Alpha generation");
            TerrainLitSceneInput secondLitInput;
            require(secondLitInput.bind(lighting,scene),
                "second ordered tree layer view binds the same owned generation");
            TerrainLitSceneInput thirdLitInput,fourthLitInput,fifthLitInput,sixthLitInput,seventhLitInput,eighthLitInput,ninthLitInput,overflowLitInput;
            require(thirdLitInput.bind(lighting,scene) &&
                fourthLitInput.bind(lighting,scene) &&
                fifthLitInput.bind(lighting,scene) &&
                sixthLitInput.bind(lighting,scene) &&
                seventhLitInput.bind(lighting,scene) &&
                eighthLitInput.bind(lighting,scene) &&
                ninthLitInput.bind(lighting,scene) &&
                overflowLitInput.bind(lighting,scene),
                "bounded multi-texture tree layer views bind the same owned generation");
            LitSceneLayerSet layerSet;
            require(layerSet.add(litInput) && !layerSet.add(litInput) &&
                layerSet.add(secondLitInput) && layerSet.add(thirdLitInput) &&
                layerSet.add(fourthLitInput) && layerSet.add(fifthLitInput) &&
                layerSet.add(sixthLitInput) && layerSet.add(seventhLitInput) && layerSet.add(eighthLitInput) &&
                layerSet.add(ninthLitInput) &&
                !layerSet.add(overflowLitInput) &&
                layerSet.valid() && layerSet.count()==LitSceneLayerSet::capacity &&
                layerSet.coverage()==(Opaque|Alpha),
                "ordered geometry layer set fills its bounded capacity, rejects overflow and unions exact coverage");
            AdmissionInput litAdmission; litAdmission.frame=frame.number;
            litAdmission.config={{view.width,view.height},{view.width,view.height}};
            require(litInput.apply(litAdmission) &&
                litAdmission.supported==(Opaque|Alpha),
                "lit tree generation preserves exact admission coverage");
            AdmissionInput layeredAdmission; layeredAdmission.frame=frame.number;
            layeredAdmission.config=litAdmission.config; layeredAdmission.supported=Sky;
            require(layerSet.apply(layeredAdmission) &&
                layeredAdmission.supported==(Sky|Opaque|Alpha),
                "ordered geometry layer set contributes union admission coverage");
            Targets composed;
            require(SUCCEEDED(composed.create(device,litAdmission.config)),
                "lit tree scene destination allocation");
            TerrainLitSceneComposer composer;
            const float clear[4]={.03125f,.0625f,.125f,1.f};
            require(SUCCEEDED(composer.create(device)) &&
                SUCCEEDED(composer.record(commands.list(),litInput,composed.color.Get(),
                    composed.depth.Get(),view.width,view.height,clear)) &&
                composer.recorded(),
                "lit tree scene composes sparse color and exact depth once");
            Targets occluded;
            require(SUCCEEDED(occluded.create(device,litAdmission.config)),
                "depth-occluded tree scene destination allocation");
            D3D12_DESCRIPTOR_HEAP_DESC viewHeap={};
            viewHeap.NumDescriptors=1; viewHeap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> occludedRtv,occludedDsv;
            require(SUCCEEDED(device->CreateDescriptorHeap(&viewHeap,
                    IID_PPV_ARGS(&occludedRtv))),
                "depth-occluded tree scene RTV");
            viewHeap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            require(SUCCEEDED(device->CreateDescriptorHeap(&viewHeap,
                    IID_PPV_ARGS(&occludedDsv))),
                "depth-occluded tree scene DSV");
            device->CreateRenderTargetView(occluded.color.Get(),nullptr,
                occludedRtv->GetCPUDescriptorHandleForHeapStart());
            D3D12_DEPTH_STENCIL_VIEW_DESC depthView={};
            depthView.Format=DXGI_FORMAT_D32_FLOAT;
            depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(occluded.depth.Get(),&depthView,
                occludedDsv->GetCPUDescriptorHandleForHeapStart());
            commands.list()->ClearRenderTargetView(
                occludedRtv->GetCPUDescriptorHandleForHeapStart(),clear,0,nullptr);
            commands.list()->ClearDepthStencilView(
                occludedDsv->GetCPUDescriptorHandleForHeapStart(),
                D3D12_CLEAR_FLAG_DEPTH,.25f,0,0,nullptr);
            TerrainLitSceneComposer occlusionComposer;
            require(SUCCEEDED(occlusionComposer.create(device)) &&
                SUCCEEDED(occlusionComposer.record(commands.list(),litInput,
                    occluded.color.Get(),occluded.depth.Get(),view.width,view.height)),
                "nearer scene depth rejects the farther lit tree layer");
            CloudSceneRing layeredScene;
            const auto layeredFence=reinterpret_cast<Id>(commands.fence());
            require(SUCCEEDED(layeredScene.create(device,litAdmission.config,1,
                    0x545245454c415952ull,layeredFence)),
                "ordered geometry whole-scene owner allocation");
            CopySceneResolver layeredResolver;
            Ticket layeredTicket;
            require(SUCCEEDED(layeredScene.recordResolved(0,commands.list(),layerSet,
                    layeredResolver,commands.recordingValue(),layeredTicket)) &&
                layeredScene.finalColor(layeredTicket) && layeredScene.depth(layeredTicket),
                "four ordered lit geometry layers record through Scene Resolve Compose");
            const auto transition=[](ID3D12GraphicsCommandList* list,
                ID3D12Resource* resource,D3D12_RESOURCE_STATES before,
                D3D12_RESOURCE_STATES after) {
                D3D12_RESOURCE_BARRIER barrier={};
                barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    before,after};
                list->ResourceBarrier(1,&barrier);
            };
            transition(commands.list(),composed.color.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(commands.list(),composed.depth.Get(),
                D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(commands.list(),occluded.color.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(commands.list(),occluded.depth.Get(),
                D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
            constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transition(commands.list(),scene.depth(),shaderRead,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            transition(commands.list(),layeredScene.depth(layeredTicket),
                D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
            CloudReadback lit,composedColor,sourceDepth,composedDepth;
            CloudReadback occludedColor,occludedDepth;
            CloudReadback layeredColor,layeredDepth;
            require(SUCCEEDED(lit.create(device,lighting.color(),view.width,view.height)) &&
                SUCCEEDED(lit.record(commands.list(),lighting.color())) &&
                SUCCEEDED(composedColor.create(device,composed.color.Get(),view.width,view.height)) &&
                SUCCEEDED(composedColor.record(commands.list(),composed.color.Get())) &&
                SUCCEEDED(sourceDepth.create(device,scene.depth(),view.width,view.height)) &&
                SUCCEEDED(sourceDepth.record(commands.list(),scene.depth())) &&
                SUCCEEDED(composedDepth.create(device,composed.depth.Get(),view.width,view.height)) &&
                SUCCEEDED(composedDepth.record(commands.list(),composed.depth.Get())) &&
                SUCCEEDED(occludedColor.create(device,occluded.color.Get(),view.width,view.height)) &&
                SUCCEEDED(occludedColor.record(commands.list(),occluded.color.Get())) &&
                SUCCEEDED(occludedDepth.create(device,occluded.depth.Get(),view.width,view.height)) &&
                SUCCEEDED(occludedDepth.record(commands.list(),occluded.depth.Get())) &&
                SUCCEEDED(layeredColor.create(device,layeredScene.finalColor(layeredTicket),
                    view.width,view.height)) &&
                SUCCEEDED(layeredColor.record(commands.list(),
                    layeredScene.finalColor(layeredTicket))) &&
                SUCCEEDED(layeredDepth.create(device,layeredScene.depth(layeredTicket),
                    view.width,view.height)) &&
                SUCCEEDED(layeredDepth.record(commands.list(),
                    layeredScene.depth(layeredTicket))) &&
                SUCCEEDED(layeredScene.seal(layeredTicket,commands.recordingValue())) &&
                SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),
                "tree lighting/composition submission and retirement");
            CloudReadbackStats litStats;
            require(SUCCEEDED(lit.inspect(litStats)) && litStats.valid(),
                "tree lighting finite nonempty HDR output");
            std::vector<float> litPixels,composedPixels,sourceDepthValues,composedDepthValues;
            require(SUCCEEDED(lit.copyRgba32f(litPixels)) &&
                SUCCEEDED(composedColor.copyRgba32f(composedPixels)) &&
                SUCCEEDED(sourceDepth.copyR32f(sourceDepthValues)) &&
                SUCCEEDED(composedDepth.copyR32f(composedDepthValues)) &&
                sourceDepthValues==composedDepthValues,
                "tree composition preserves exact Viewer depth");
            bool exact=true; bool sawTree=false; bool sawClear=false;
            for(std::size_t pixel=0;exact && pixel<sourceDepthValues.size();++pixel)
            {
                const bool covered=sourceDepthValues[pixel]<1.f;
                sawTree|=covered; sawClear|=!covered;
                for(unsigned channel=0;channel<4;++channel)
                {
                    const float expected=covered?litPixels[pixel*4+channel]:clear[channel];
                    if(composedPixels[pixel*4+channel]!=expected) exact=false;
                }
            }
            require(exact && sawTree && sawClear,
                "tree composition preserves exact lit texels and untouched clear background");
            std::vector<float> occludedPixels,occludedDepthValues;
            require(SUCCEEDED(occludedColor.copyRgba32f(occludedPixels)) &&
                SUCCEEDED(occludedDepth.copyR32f(occludedDepthValues)),
                "depth-occluded tree scene readback");
            bool preserved=occludedDepthValues.size()==sourceDepthValues.size();
            for(std::size_t pixel=0;preserved && pixel<occludedDepthValues.size();++pixel)
            {
                preserved=occludedDepthValues[pixel]==.25f;
                for(unsigned channel=0;preserved && channel<4;++channel)
                    preserved=occludedPixels[pixel*4+channel]==clear[channel];
            }
            require(preserved,
                "nearer scene color/depth remain exact under a farther tree layer");
            std::vector<float> layeredPixels,layeredDepthValues;
            bool layeredExact=SUCCEEDED(layeredColor.copyRgba32f(layeredPixels)) &&
                SUCCEEDED(layeredDepth.copyR32f(layeredDepthValues)) &&
                layeredDepthValues==sourceDepthValues && layeredPixels.size()==litPixels.size();
            const float sceneClear[4]={0.f,0.f,0.f,1.f};
            for(std::size_t pixel=0;layeredExact && pixel<sourceDepthValues.size();++pixel)
                for(unsigned channel=0;layeredExact && channel<4;++channel)
                {
                    const float expected=sourceDepthValues[pixel]<1.f?
                        litPixels[pixel*4+channel]:sceneClear[channel];
                    layeredExact=layeredPixels[pixel*4+channel]==expected;
                }
            require(layeredExact &&
                SUCCEEDED(layeredScene.retire(layeredFence,commands.submitted())) &&
                !layeredScene.finalColor(layeredTicket),
                "four ordered geometry layers preserve exact nearest color/depth and retire ownership");
        }
    }
    require(renderer.resourceBuilds()==1 && renderer.targetGenerations()==1 && !renderer.poisoned(),
        "persistent tree renderer reuses exact content and target owners");
    std::cout<<"[PASS] Persistent native tree renderer: exact draw matrices, resource/target reuse, Opaque|Alpha scene ownership, lighting and sparse composition"
        <<std::endl;
}
}
