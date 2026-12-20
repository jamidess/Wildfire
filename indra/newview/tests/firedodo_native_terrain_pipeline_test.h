// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_resources_test.h"
#include "../firedodo_native_terrain_renderer.h"
#include "../firedodo_native_terrain_deferred_scene.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_terrain_compose.h"
#include "../firedodo_native_terrain_scene.h"
#include "../firedodo_native_cloud_scene.h"
#include "firedodo_native_terrain_material_pools_test.h"

#include <array>
#include <cmath>
#include <limits>

namespace firedodo_native_test
{
struct TerrainFloatPixel { float value[4]; };
struct TerrainBytePixel { std::uint8_t value[4]; };
struct TerrainWordPixel { std::uint16_t value[4]; };

inline TerrainSnapshot terrainRasterFixture(std::uint8_t red=255)
{
    TerrainSnapshot snapshot;
    TerrainMaterialState material;
    material.objectPlaneS={0.f,0.f,0.f,0.f};
    material.objectPlaneT={0.f,0.f,0.f,0.f};
    std::array<TerrainTexture,5> textures;
    const TerrainTextureRole roles[]={TerrainTextureRole::LegacyDetail0,TerrainTextureRole::LegacyDetail1,
        TerrainTextureRole::LegacyDetail2,TerrainTextureRole::LegacyDetail3,TerrainTextureRole::AlphaRamp};
    const std::uint8_t colors[4][4]={{red,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255}};
    for(unsigned index=0;index<textures.size();++index)
    {
        auto& texture=textures[index]; texture.resource=300+index; texture.role=roles[index];
        texture.u=texture.v=index==4?TerrainTextureWrap::Clamp:TerrainTextureWrap::Repeat;
        texture.filter=TerrainTextureFilter::Linear;
        TerrainTextureMip mip;
        if(index<4)
        {
            mip.width=mip.height=1; mip.bytes.assign(colors[index],colors[index]+4);
        }
        else
        {
            mip.width=2; mip.height=1; mip.bytes={64,0,0,0,192,0,0,0};
            texture.swizzle={{TerrainTextureComponent::Zero,TerrainTextureComponent::Zero,
                TerrainTextureComponent::Zero,TerrainTextureComponent::Red}};
        }
        texture.mips.push_back(std::move(mip)); texture.revision=terrainTextureContentRevision(texture);
    }
    std::array<TerrainVertex,4> vertices;
    vertices[0].position={-1.f,-1.f,.5f}; vertices[1].position={-1.f,1.f,.5f};
    vertices[2].position={1.f,-1.f,.5f}; vertices[3].position={1.f,1.f,.5f};
    for(auto& vertex:vertices) vertex.uv1={1.5f,.5f};
    const std::array<std::uint32_t,6> indices{{0,1,2,2,1,3}};
    TerrainDrawSource draw; draw.resource=401; draw.revision=409; draw.vertices=vertices.data();
    draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
    draw.selectedIndexCount=static_cast<std::uint32_t>(indices.size());
    require(snapshot.capture({211,17,19,23},material,textures.data(),textures.size(),&draw,1)
        ==TerrainCheck::Ready,"terrain raster fixture");
    return snapshot;
}

inline void runTerrainRaster(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    constexpr unsigned width=16,height=16,targets=3;
    auto source=terrainRasterFixture(); TerrainResourceSet resources;
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::FloatDiagnostic;
    TerrainGraphicsPipeline pipeline;
    require(SUCCEEDED(resources.create(device,source)) && SUCCEEDED(pipeline.create(device,config)),
        "terrain raster resources and pipeline");

    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC colorDesc={}; colorDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    colorDesc.Width=width; colorDesc.Height=height; colorDesc.DepthOrArraySize=colorDesc.MipLevels=1;
    colorDesc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; colorDesc.SampleDesc.Count=1;
    colorDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    std::array<Com<ID3D12Resource>,targets> colors;
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors=targets; Com<ID3D12DescriptorHeap> rtvHeap;
    require(SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtvHeap))),"terrain raster RTV heap");
    auto rtv=rtvHeap->GetCPUDescriptorHandleForHeapStart();
    const auto rtvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,targets> handles;
    for(unsigned index=0;index<targets;++index)
    {
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&colorDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&colors[index]))),"terrain raster target");
        handles[index]=rtv; device->CreateRenderTargetView(colors[index].Get(),nullptr,rtv); rtv.ptr+=rtvStep;
    }
    D3D12_RESOURCE_DESC depthDesc=colorDesc; depthDesc.Format=DXGI_FORMAT_R32_TYPELESS;
    depthDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE depthClear={}; depthClear.Format=DXGI_FORMAT_D32_FLOAT; depthClear.DepthStencil.Depth=1.f;
    Com<ID3D12Resource> depth;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&depthDesc,
        D3D12_RESOURCE_STATE_DEPTH_WRITE,&depthClear,IID_PPV_ARGS(&depth))),"terrain raster depth");
    D3D12_DESCRIPTOR_HEAP_DESC dsvDesc={}; dsvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; dsvDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> dsvHeap;
    require(SUCCEEDED(device->CreateDescriptorHeap(&dsvDesc,IID_PPV_ARGS(&dsvHeap))),"terrain raster DSV heap");
    const auto dsv=dsvHeap->GetCPUDescriptorHandleForHeapStart();
    D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=DXGI_FORMAT_D32_FLOAT;
    depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(depth.Get(),&depthView,dsv);

    std::array<Readback,targets> readbacks;
    for(unsigned index=0;index<targets;++index) readbacks[index].create(device,colors[index].Get());
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))
        && SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,
            IID_PPV_ARGS(&list))),"terrain raster commands");
    require(resources.recordUploads(list.Get()),"terrain raster texture uploads");
    const float clear[4]={-2.f,-2.f,-2.f,-2.f};
    for(const auto handle:handles) list->ClearRenderTargetView(handle,clear,0,nullptr);
    list->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
    D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
    D3D12_RECT scissor={0,0,width,height}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
    list->OMSetRenderTargets(targets,handles.data(),FALSE,&dsv);
    list->SetGraphicsRootSignature(pipeline.root()); list->SetPipelineState(pipeline.pipeline());
    ID3D12DescriptorHeap* descriptorHeaps[]={resources.srvHeap(),resources.samplerHeap()};
    list->SetDescriptorHeaps(2,descriptorHeaps);
    std::array<float,TerrainGraphicsPipeline::constantWords> constants{};
    for(unsigned matrix=0;matrix<3;++matrix) for(unsigned diagonal=0;diagonal<4;++diagonal)
        constants[matrix*16+diagonal*5]=1.f;
    std::copy(source.material().objectPlaneS.begin(),source.material().objectPlaneS.end(),constants.begin()+48);
    std::copy(source.material().objectPlaneT.begin(),source.material().objectPlaneT.end(),constants.begin()+52);
    list->SetGraphicsRoot32BitConstants(TerrainGraphicsPipeline::constantRoot,
        static_cast<UINT>(constants.size()),constants.data(),0);
    list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::textureRoot,
        resources.srvHeap()->GetGPUDescriptorHandleForHeapStart());
    list->SetGraphicsRootDescriptorTable(TerrainGraphicsPipeline::samplerRoot,
        resources.samplerHeap()->GetGPUDescriptorHandleForHeapStart());
    for(const auto& draw:resources.draws()) list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
    for(unsigned index=0;index<targets;++index)
    {
        transition(list.Get(),colors[index].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        readbacks[index].copy(list.Get(),colors[index].Get());
    }
    require(SUCCEEDED(list->Close()),"terrain raster command close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),
        "terrain raster fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"terrain raster event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event))
        && WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"terrain raster completion"); CloseHandle(event);

    const float a1=192.f/255.f,a2=64.f/255.f,af=128.f/255.f;
    const std::array<float,4> low{{1.f-a2,1.f-a2,1.f,1.f}};
    const std::array<float,4> high{{a1,1.f-a1,0.f,1.f}};
    std::array<float,4> expectedDiffuse{};
    for(unsigned channel=0;channel<4;++channel) expectedDiffuse[channel]=low[channel]*(1.f-af)+high[channel]*af;
    expectedDiffuse[3]=0.f;
    const std::array<std::array<float,4>,targets> expected{{expectedDiffuse,
        {{0.f,0.f,0.f,-1.f}},{{.5f,.5f,0.f,.34f}}}};
    for(unsigned target=0;target<targets;++target)
    {
        const auto actual=readbacks[target].pixel<TerrainFloatPixel>(width/2,height/2);
        for(unsigned channel=0;channel<4;++channel)
            require(std::isfinite(actual.value[channel])
                && std::abs(actual.value[channel]-expected[target][channel])<.00001f,
                "terrain raster nested alpha blend and MRT oracle");
    }
    require(std::abs(expectedDiffuse[0]-expectedDiffuse[1])>.1f
        && std::abs(expectedDiffuse[0]-expectedDiffuse[2])>.1f,"terrain raster oracle is discriminating");
    std::cout<<"[PASS] Native terrain raster: indexed full-screen draw, five sampled textures, nested alpha ramp and three exact MRT outputs"<<std::endl;
}

inline TerrainDrawMatrices terrainIdentityMatrices()
{
    TerrainDrawMatrices output;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
    {
        output.modelViewProjection[diagonal*5]=1.f;
        output.modelView[diagonal*5]=1.f;
        output.normalTransform[diagonal*5]=1.f;
    }
    return output;
}

inline void runTerrainMatrixContract()
{
    const std::array<float,16> gl{{1,2,3,4, 5,6,7,8, 9,10,11,12, 13,14,15,16}};
    const auto matrix=terrainMatrixFromOpenGL(gl);
    require(matrix==std::array<float,16>{{1,5,9,13, 2,6,10,14, 3,7,11,15, 4,8,12,16}},
        "terrain OpenGL column-major to HLSL row-major conversion");
    const auto clip=terrainClipFromOpenGL(gl);
    require(clip[8]==3.5f && clip[9]==7.5f && clip[10]==11.5f && clip[11]==15.5f
        && clip[12]==4.f && clip[15]==16.f,"terrain OpenGL to D3D clip-depth conversion");
    TerrainFrameView view; view.width=view.height=16; view.matrices.push_back(terrainIdentityMatrices());
    require(view.valid(1) && !view.valid(2),"terrain per-draw matrix cardinality");
    view.matrices[0].normalTransform[0]=std::numeric_limits<float>::quiet_NaN();
    require(!view.valid(1),"terrain nonfinite matrix rejection");
    std::cout<<"[PASS] Native terrain matrix contract: GL transpose, D3D clip depth, cardinality and finite validation"<<std::endl;
}

inline void runTerrainParityContract()
{
    using namespace firedodo_native;
    std::vector<float> reference(4*4),actual(4*4),coverage(4*4);
    for(unsigned pixel=1;pixel<3;++pixel)
    {
        coverage[pixel*4+3]=.34f;
        for(unsigned component=0;component<4;++component)
            reference[pixel*4+component]=actual[pixel*4+component]=float(pixel+component)/16.f;
    }
    TerrainPlaneParity stats;
    require(compareTerrainPlane(reference,actual,coverage,2,2,0,stats) && stats.matches()
        && stats.coveredPixels==2 && stats.pixels==4,"terrain masked parity equality");
    actual[2*4+1]+=.01f;
    require(compareTerrainPlane(reference,actual,coverage,2,2,.001f,stats)
        && stats.mismatchedPixels==1 && stats.maximumError>.009f,
        "terrain masked parity mismatch attribution");
    require(stats.withinRasterEdgeBudget(1,.5,.02f)
        && !stats.withinRasterEdgeBudget(0,.5,.02f)
        && !stats.withinRasterEdgeBudget(1,.4,.02f)
        && !stats.withinRasterEdgeBudget(1,.5,.005f),
        "terrain parity raster-edge budget enforces count, fraction and magnitude");
    std::vector<float> expectedDepth(4,.75f),actualDepth=expectedDepth;
    actualDepth[2]+=.000001f;
    require(compareTerrainDepth(expectedDepth,actualDepth,coverage,2,2,.000002f,stats)
        && stats.matches() && stats.coveredPixels==2,
        "terrain scalar depth parity uses exact color-change coverage");
    actualDepth[2]+=.00001f;
    require(compareTerrainDepth(expectedDepth,actualDepth,coverage,2,2,.000002f,stats)
        && stats.mismatchedPixels==1 && stats.maximumError>.00001f,
        "terrain scalar depth parity attributes out-of-tolerance samples");
    constexpr float depthCode=1.f/16777215.f;
    expectedDepth.assign(4,0.f); actualDepth=expectedDepth;
    actualDepth[1]=4.f*depthCode; actualDepth[2]=300.f*depthCode;
    TerrainDepthCodeDistribution distribution;
    require(terrainDepthCodeDistribution(expectedDepth,actualDepth,coverage,2,2,distribution)
        && distribution.coveredPixels==2 && distribution.above[0]==2
        && distribution.above[2]==1 && distribution.above[7]==1
        && distribution.above[8]==0 && distribution.maximumCodes==300
        && std::abs(distribution.meanCodes-152)<.01,
        "terrain depth code distribution separates interior and raster-edge errors");
    actual[2*4+1]=reference[2*4+1]; reference[0]=1.f;
    require(compareTerrainPlane(reference,actual,coverage,2,2,0,stats) && stats.matches(),
        "terrain parity ignores pixels outside native coverage");
    coverage[7]=std::numeric_limits<float>::quiet_NaN();
    require(!compareTerrainPlane(reference,actual,coverage,2,2,0,stats),
        "terrain parity rejects nonfinite coverage");

    std::array<std::vector<float>,3> before,after;
    for(unsigned plane=0;plane<3;++plane)
    {
        before[plane].assign(16,0.f);
        after[plane]=before[plane];
    }
    after[0][4]=.5f;
    after[2][11]=1.f;
    require(buildTerrainChangeMask(before,after,2,2,coverage)
        && coverage[7]==1.f && coverage[11]==1.f && coverage[3]==0.f && coverage[15]==0.f,
        "terrain parity change mask unions all OpenGL MRT writes");
    std::vector<float> solidCoverage(5*5*4,0.f),interior;
    for(unsigned pixel=0;pixel<25;++pixel) solidCoverage[pixel*4+3]=1.f;
    require(erodeTerrainCoverageMask(solidCoverage,5,5,interior),
        "terrain parity coverage erosion succeeds");
    unsigned interiorPixels=0;
    for(unsigned pixel=0;pixel<25;++pixel) interiorPixels+=interior[pixel*4+3]!=0;
    require(interiorPixels==9 && interior[(2*5+2)*4+3]==1.f,
        "terrain parity coverage erosion removes one-pixel boundary");
    solidCoverage[(2*5+2)*4+3]=0.f;
    require(erodeTerrainCoverageMask(solidCoverage,5,5,interior),
        "terrain parity coverage erosion accepts an interior hole");
    interiorPixels=0;
    for(unsigned pixel=0;pixel<25;++pixel) interiorPixels+=interior[pixel*4+3]!=0;
    require(interiorPixels==0,"terrain parity coverage erosion removes alpha-cutout boundary");
    before[1][0]=std::numeric_limits<float>::quiet_NaN();
    require(!buildTerrainChangeMask(before,after,2,2,coverage),
        "terrain parity change mask rejects nonfinite MRT values");
    std::cout<<"[PASS] Native terrain parity contract: exact coverage mask, mismatch attribution and finite rejection"<<std::endl;
}

inline void runTerrainRenderer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    auto source=terrainRasterFixture(); TerrainPipelineConfig config;
    auto combined=source;
    require(combined.appendCompatible(source)==TerrainCheck::Ready &&
        combined.draws().size()==source.draws().size()*2 &&
        combined.vertices().size()==source.vertices().size()*2 &&
        combined.indices().size()==source.indices().size()*2 &&
        combined.draws()[1].firstIndex==static_cast<std::uint32_t>(source.indices().size()) &&
        combined.indices()[source.indices().size()]==
            static_cast<std::uint32_t>(source.vertices().size())+source.indices()[0],
        "frame-wide compatible terrain-pool accumulation");
    const auto incompatible=terrainRasterFixture(128);
    require(combined.appendCompatible(incompatible)==TerrainCheck::Unsupported &&
        combined.draws().size()==source.draws().size()*2,
        "terrain-pool accumulation rejects incompatible sampled resources transactionally");
    config.layout=CloudTargetLayout::FloatDiagnostic; TerrainRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source)),"persistent terrain renderer create");
    TerrainFrameView invalid; invalid.width=invalid.height=16;
    require(renderer.record(source,invalid)==E_INVALIDARG && !renderer.poisoned(),
        "terrain renderer rejects missing per-draw matrices before recording");
    TerrainFrameView view; view.width=view.height=16; view.clear={{-2.f,-2.f,-2.f,-2.f}};
    view.matrices.push_back(terrainIdentityMatrices());
    require(SUCCEEDED(renderer.record(source,view)) && renderer.readbackCommands() && renderer.output(0)
        && renderer.depthOutput() && renderer.depthOutput()->GetDesc().Format==DXGI_FORMAT_R32_TYPELESS,
        "terrain renderer first record");
    TerrainOutputSnapshot snapshot;
    require(SUCCEEDED(renderer.snapshot(snapshot)) && snapshot.ready() && snapshot.count()==4
        && snapshot.width()==view.width && snapshot.height()==view.height
        && snapshot.resource(0)!=renderer.output(0) && snapshot.depth()!=renderer.depthOutput()
        && snapshot.resource(0)->GetDesc().Format==DXGI_FORMAT_R32G32B32A32_FLOAT
        && snapshot.depth()->GetDesc().Format==DXGI_FORMAT_R32_TYPELESS,
        "terrain renderer deep-owned typed output snapshot");
    require(renderer.snapshot(snapshot)==E_UNEXPECTED,
        "terrain renderer rejects overwrite of an owned output snapshot");
    std::array<Readback,3> readbacks;
    for(unsigned index=0;index<3;++index)
    {
        readbacks[index].create(device,renderer.output(index));
        readbacks[index].copy(renderer.readbackCommands(),renderer.output(index));
    }
    CloudReadback depthReadback;
    require(SUCCEEDED(depthReadback.create(device,renderer.depthOutput(),view.width,view.height))
        && SUCCEEDED(depthReadback.record(renderer.readbackCommands(),renderer.depthOutput())),
        "terrain renderer typed depth readback");
    Readback snapshotDiffuse; snapshotDiffuse.create(device,snapshot.resource(0));
    snapshotDiffuse.copy(renderer.readbackCommands(),snapshot.resource(0));
    CloudReadback snapshotDepth;
    require(SUCCEEDED(snapshotDepth.create(device,snapshot.depth(),view.width,view.height))
        && SUCCEEDED(snapshotDepth.record(renderer.readbackCommands(),snapshot.depth())),
        "terrain snapshot typed depth readback");
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"terrain renderer first retirement");
    std::vector<float> depthPixels;
    require(SUCCEEDED(depthReadback.copyR32f(depthPixels)) &&
        depthPixels.size()==std::size_t(view.width)*view.height &&
        std::all_of(depthPixels.begin(),depthPixels.end(),[](float value) { return value==.5f; }),
        "terrain renderer exports exact scalar D32 readback");
    const auto diffuse=readbacks[0].pixel<TerrainFloatPixel>(8,8);
    const auto specular=readbacks[1].pixel<TerrainFloatPixel>(8,8);
    const auto normal=readbacks[2].pixel<TerrainFloatPixel>(8,8);
    require(diffuse.value[0]>diffuse.value[1] && diffuse.value[0]>diffuse.value[2]
        && diffuse.value[3]==0 && specular.value[3]==-1
        && std::abs(normal.value[0]-.5f)<.00001f && std::abs(normal.value[3]-.34f)<.00001f,
        "terrain renderer retained output readback");
    CloudReadbackStats depthStats;
    require(SUCCEEDED(depthReadback.inspect(depthStats)) && depthStats.finite
        && depthStats.pixels==std::uint64_t(view.width)*view.height
        && depthStats.nonzeroPixels==depthStats.pixels
        && std::abs(depthStats.minimum-.5f)<.00001f && std::abs(depthStats.maximum-.5f)<.00001f,
        "terrain renderer retained exact D32 depth output");
    const auto copiedDiffuse=snapshotDiffuse.pixel<TerrainFloatPixel>(8,8);
    std::vector<float> copiedDepth;
    require(copiedDiffuse.value[0]==diffuse.value[0] && copiedDiffuse.value[1]==diffuse.value[1]
        && SUCCEEDED(snapshotDepth.copyR32f(copiedDepth)) && copiedDepth.size()==depthPixels.size()
        && copiedDepth[8*view.width+8]==depthPixels[8*view.width+8],
        "terrain snapshot owns exact diffuse and depth copies after producer retirement");
    TerrainOutputSnapshot moved=std::move(snapshot);
    require(!snapshot.ready() && moved.ready() && moved.count()==4 && moved.depth(),
        "terrain snapshot move transfers ownership transactionally");
    const Frame sceneFrame{2,1,Reset::None,0,0,1}; TerrainSceneInput rejectedLayout;
    require(!rejectedLayout.bind(moved,sceneFrame,{view.width,view.height}) && moved.ready(),
        "terrain scene rejects diagnostic attachments transactionally");
    require(renderer.resourceBuilds()==1 && renderer.targetGenerations()==1,
        "terrain renderer initial resource generations");
    require(SUCCEEDED(renderer.record(source,view)) && SUCCEEDED(renderer.submit())
        && SUCCEEDED(renderer.wait(30000)) && renderer.resourceBuilds()==1
        && renderer.targetGenerations()==1,"terrain renderer unchanged frame reuse");
    view.width=17; view.height=15;
    require(SUCCEEDED(renderer.record(source,view)) && SUCCEEDED(renderer.submit())
        && SUCCEEDED(renderer.wait(30000)) && renderer.resourceBuilds()==1
        && renderer.targetGenerations()==2,"terrain renderer target-only resize");
    const auto changed=terrainRasterFixture(128);
    require(SUCCEEDED(renderer.record(changed,view)) && SUCCEEDED(renderer.submit())
        && SUCCEEDED(renderer.wait(30000)) && renderer.resourceBuilds()==2
        && renderer.targetGenerations()==2,"terrain renderer content refresh without target rebuild");
    TerrainPipelineConfig sceneConfig; TerrainRenderer sceneRenderer;
    require(SUCCEEDED(sceneRenderer.create(device,queue,sceneConfig,source))
        && SUCCEEDED(sceneRenderer.record(source,view)),"terrain scene ViewerHDR producer");
    TerrainOutputSnapshot sceneSnapshot;
    require(SUCCEEDED(sceneRenderer.snapshot(sceneSnapshot)) && SUCCEEDED(sceneRenderer.submit())
        && SUCCEEDED(sceneRenderer.wait(30000)),"terrain scene ViewerHDR snapshot retirement");
    TerrainSceneInput rejectedExtent,rejectedFrame;
    require(!rejectedExtent.bind(sceneSnapshot,sceneFrame,{view.width+1,view.height})
        && !rejectedFrame.bind(sceneSnapshot,Frame{}, {view.width,view.height}) && sceneSnapshot.ready(),
        "terrain scene rejects stale extent and invalid frame transactionally");
    TerrainSceneFrameOwner sceneOwner; TerrainSceneInput sceneInput;
    require(sceneOwner.adopt(std::move(sceneSnapshot),sceneFrame,{view.width,view.height},sceneInput)
        && sceneOwner.owned() && !sceneSnapshot.ready() && sceneInput.valid()
        && sceneInput.coverage()==Terrain && sceneInput.frame().number==sceneFrame.number
        && sceneInput.diffuse() && sceneInput.specular() && sceneInput.normal() && sceneInput.depth(),
        "terrain scene owner adopts exact ViewerHDR deferred attachments");
    AdmissionInput terrainAdmission; terrainAdmission.frame=sceneFrame.number;
    terrainAdmission.config={{view.width,view.height},{view.width,view.height}};
    terrainAdmission.supported=Sky;
    auto staleAdmission=terrainAdmission; staleAdmission.frame++;
    require(!sceneInput.apply(staleAdmission) && staleAdmission.supported==Sky
        && sceneInput.apply(terrainAdmission) && terrainAdmission.supported==(Sky|Terrain),
        "terrain scene contributes only exact frame-bound Terrain coverage");
    CloudCommandContext sceneCommands;
    require(SUCCEEDED(sceneCommands.create(device,queue)) && SUCCEEDED(sceneCommands.begin()),
        "terrain deferred scene command context");
    TerrainDeferredSceneFrame deferredScene;
    require(SUCCEEDED(deferredScene.record(device,sceneCommands.list(),sceneInput))
        && deferredScene.valid() && deferredScene.coverage()==Terrain
        && deferredScene.frame().number==sceneFrame.number
        && deferredScene.extent().width==view.width && deferredScene.extent().height==view.height
        && deferredScene.srvHeap() && deferredScene.srv(0).ptr && deferredScene.srv(3).ptr
        && deferredScene.resource(0)->GetDesc().Format==DXGI_FORMAT_R8G8B8A8_UNORM
        && deferredScene.resource(1)->GetDesc().Format==DXGI_FORMAT_R8G8B8A8_UNORM
        && deferredScene.resource(2)->GetDesc().Format==DXGI_FORMAT_R16G16B16A16_UNORM
        && deferredScene.depth()->GetDesc().Format==DXGI_FORMAT_R32_TYPELESS,
        "terrain deferred scene owns exact shader-readable G-buffer generation");
    require(deferredScene.record(device,sceneCommands.list(),sceneInput)==E_UNEXPECTED,
        "terrain deferred scene generation is immutable");
    TerrainLightingParameters lightingParameters;
    lightingParameters.lightDirection={{0.f,0.f,1.f}};
    lightingParameters.sunlight={{1.f,.5f,.25f}};
    lightingParameters.ambient={{.1f,.2f,.3f}};
    lightingParameters.lightNorm={{0.f,.5f,.8660254f}};
    lightingParameters.blueDensity={{.1f,.2f,.3f}};
    lightingParameters.skyAmbientScale=.8f;
    lightingParameters.skySunlightScale=1.2f;
    lightingParameters.cloudShadow=.25f;
    lightingParameters.hazeDensity=.15f;
    lightingParameters.densityMultiplier=.02f;
    lightingParameters.maxY=10.f;
    lightingParameters.preExposure=1.25f;
    TerrainSunShadowSnapshot sunShadow;
    sunShadow.extent={view.width,view.height};
    sunShadow.texels.assign(std::size_t(view.width)*view.height,1.f);
    const auto shadowOffset=std::size_t(view.height/2)*view.width+view.width/2;
    sunShadow.texels[shadowOffset]=.25f;
    TerrainAmbientOcclusionSnapshot ambientOcclusion;
    ambientOcclusion.extent={view.width,view.height};
    ambientOcclusion.texels.assign(std::size_t(view.width)*view.height,1.f);
    ambientOcclusion.texels[shadowOffset]=.4f;
    TerrainPointLightSnapshot pointLights;
    const auto centerEye=reconstructTerrainEyePosition(view.width/2,view.height/2,
        {view.width,view.height},.5f,pointLights.inverseProjection);
    TerrainPointLight pointLight;
    pointLight.positionEye={{centerEye[0],centerEye[1],centerEye[2]+.25f}};
    pointLight.radius=1.f;
    pointLight.colorLinear={{.4f,.2f,.1f}};
    pointLight.falloff=.5f;
    pointLights.lights.push_back(pointLight);
    TerrainSpotLightSnapshot spotLights;
    spotLights.inverseProjection=pointLights.inverseProjection;
    TerrainSpotLight spotLight;
    spotLight.positionEye={{centerEye[0],centerEye[1],centerEye[2]+.3f}};
    spotLight.radius=1.25f;
    spotLight.colorLinear={{.15f,.3f,.45f}};
    spotLight.falloff=.25f;
    spotLight.projection={{1,0,0,0, 0,1,0,0, 0,0,1,0, .5f,.5f,0,1}};
    spotLight.projectorNormalEye={{0.f,0.f,-1.f}};
    spotLight.ambiance=0.f;
    spotLight.projectorParameters={{0.f,1.f,1.f,.1f}};
    spotLights.lights.push_back(spotLight);
    spotLights.shadowChannel=2;
    spotLights.projector.resource=41;
    spotLights.projector.role=SkyTextureRole::Environment;
    spotLights.projector.format=SkyTextureFormat::LinearRGBA8;
    spotLights.projector.u=SkyTextureWrap::Clamp;
    spotLights.projector.v=SkyTextureWrap::Clamp;
    spotLights.projector.filter=SkyTextureFilter::Trilinear;
    spotLights.projector.lastMip=1;
    for(unsigned level=0;level<2;++level)
    {
        SkyTextureMip mip; mip.width=4u>>level; mip.height=4u>>level;
        mip.bytes.resize(std::size_t(mip.width)*mip.height*4);
        for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x)
        {
            const auto at=(std::size_t(y)*mip.width+x)*4;
            mip.bytes[at]=static_cast<std::uint8_t>(96+x*24+level*15);
            mip.bytes[at+1]=static_cast<std::uint8_t>(72+y*31+level*11);
            mip.bytes[at+2]=static_cast<std::uint8_t>(48+(x+y)*17+level*9);
            mip.bytes[at+3]=static_cast<std::uint8_t>(160+x*7+y*5);
        }
        spotLights.projector.mips.push_back(std::move(mip));
    }
    spotLights.projector.revision=skyTextureContentRevision(spotLights.projector);
    TerrainSpotShadowSnapshot spotShadow;
    spotShadow.extent={view.width,view.height};
    spotShadow.texels.assign(std::size_t(view.width)*view.height,.7f);
    spotShadow.texels[shadowOffset]=.2f;
    TerrainLightingDiagnosticFrame lighting;
    std::string lightingDiagnostics;
    const auto lightingRecorded=SUCCEEDED(lighting.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,&lightingDiagnostics,&sunShadow,&ambientOcclusion,&pointLights,
        &spotLights,&spotShadow));
    const std::string lightingRecordMessage=
        std::string("terrain private diagnostic lighting consumes exact deferred generation: ")+
        lightingDiagnostics;
    require(lightingRecorded &&
        lightingDiagnostics.empty()
        && lighting.valid() && lighting.coverage()==Terrain
        && lighting.frame().number==sceneFrame.number
        && lighting.extent().width==view.width && lighting.extent().height==view.height
        && lighting.color() &&
        lighting.color()->GetDesc().Format==DXGI_FORMAT_R16G16B16A16_FLOAT,
        lightingRecordMessage.c_str());
    require(lighting.record(device,sceneCommands.list(),deferredScene,lightingParameters)
        ==E_UNEXPECTED,"terrain diagnostic lighting generation is immutable");
    auto invalidLighting=lightingParameters; invalidLighting.preExposure=0;
    TerrainLightingDiagnosticFrame rejectedLighting;
    require(rejectedLighting.record(device,sceneCommands.list(),deferredScene,invalidLighting)
        ==E_INVALIDARG,"terrain diagnostic lighting rejects invalid packet transactionally");
    auto invalidShadow=sunShadow; invalidShadow.extent.width++;
    TerrainLightingDiagnosticFrame rejectedShadow;
    require(rejectedShadow.record(device,sceneCommands.list(),deferredScene,lightingParameters,
        nullptr,&invalidShadow)==E_INVALIDARG,
        "terrain diagnostic lighting rejects mismatched sun-shadow extent transactionally");
    auto invalidAmbientOcclusion=ambientOcclusion; invalidAmbientOcclusion.texels.pop_back();
    TerrainLightingDiagnosticFrame rejectedAmbientOcclusion;
    require(rejectedAmbientOcclusion.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,nullptr,&sunShadow,&invalidAmbientOcclusion)==E_INVALIDARG,
        "terrain diagnostic lighting rejects mismatched SSAO cardinality transactionally");
    auto invalidPointLights=pointLights; invalidPointLights.lights[0].radius=0.f;
    TerrainLightingDiagnosticFrame rejectedPointLights;
    require(rejectedPointLights.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,nullptr,&sunShadow,&ambientOcclusion,&invalidPointLights)==E_INVALIDARG,
        "terrain diagnostic lighting rejects invalid point-light packet transactionally");
    auto invalidSpotLights=spotLights;
    invalidSpotLights.lights[0].projection[7]=std::numeric_limits<float>::quiet_NaN();
    TerrainLightingDiagnosticFrame rejectedSpotLights;
    require(rejectedSpotLights.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,nullptr,&sunShadow,&ambientOcclusion,&pointLights,
        &invalidSpotLights,&spotShadow)==E_INVALIDARG,
        "terrain diagnostic lighting rejects invalid spotlight packet transactionally");
    auto missingSpotProjector=spotLights; missingSpotProjector.projector.revision=0;
    TerrainLightingDiagnosticFrame rejectedMissingSpotProjector;
    require(rejectedMissingSpotProjector.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,nullptr,&sunShadow,&ambientOcclusion,&pointLights,
        &missingSpotProjector,&spotShadow)==E_INVALIDARG,
        "terrain diagnostic lighting rejects unowned spotlight projector transactionally");
    TerrainLightingDiagnosticFrame rejectedMissingSpotShadow;
    require(rejectedMissingSpotShadow.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,nullptr,&sunShadow,&ambientOcclusion,&pointLights,
        &spotLights)==E_INVALIDARG,
        "terrain diagnostic lighting rejects missing projector-shadow plane transactionally");
    auto invalidSpotShadow=spotShadow; invalidSpotShadow.texels.pop_back();
    TerrainLightingDiagnosticFrame rejectedSpotShadow;
    require(rejectedSpotShadow.record(device,sceneCommands.list(),deferredScene,
        lightingParameters,nullptr,&sunShadow,&ambientOcclusion,&pointLights,
        &spotLights,&invalidSpotShadow)==E_INVALIDARG,
        "terrain diagnostic lighting rejects mismatched projector-shadow cardinality transactionally");
    auto invalidDirection=lightingParameters; invalidDirection.lightDirection={{0.f,0.f,2.f}};
    auto invalidSunlight=lightingParameters; invalidSunlight.sunlight[1]=-1.f;
    auto invalidAmbient=lightingParameters;
    invalidAmbient.ambient[0]=std::numeric_limits<float>::quiet_NaN();
    auto invalidAtmosphere=lightingParameters; invalidAtmosphere.cloudShadow=2.f;
    require(!invalidDirection.valid() && !invalidSunlight.valid() && !invalidAmbient.valid()
        && !invalidAtmosphere.valid(),
        "terrain diagnostic lighting packet rejects non-unit, non-finite and invalid atmosphere state");
    TerrainLitSceneInput litSceneInput;
    require(litSceneInput.bind(lighting,deferredScene) && litSceneInput.valid()
        && litSceneInput.coverage()==Terrain && litSceneInput.color()==lighting.color()
        && litSceneInput.depth()==deferredScene.depth(),
        "lit terrain scene input binds exact matching color/depth generation");
    TerrainLitSceneInput duplicateLitSceneInput;
    require(duplicateLitSceneInput.bind(lighting,deferredScene)
        && !duplicateLitSceneInput.bind(lighting,deferredScene),
        "lit terrain scene input rejects ownership rebinding transactionally");
    LitSceneLayerSet wholeSceneGeometry;
    require(wholeSceneGeometry.add(litSceneInput) &&
        wholeSceneGeometry.add(duplicateLitSceneInput) && wholeSceneGeometry.valid() &&
        wholeSceneGeometry.count()==2 && wholeSceneGeometry.coverage()==Terrain,
        "whole-scene ordered geometry set accepts two independent lit views");
    AdmissionInput litAdmission; litAdmission.frame=sceneFrame.number;
    litAdmission.config={{view.width,view.height},{view.width,view.height}};
    litAdmission.supported=Sky;
    auto staleLitAdmission=litAdmission; ++staleLitAdmission.frame;
    require(!litSceneInput.apply(staleLitAdmission) && staleLitAdmission.supported==Sky
        && litSceneInput.apply(litAdmission) && litAdmission.supported==(Sky|Terrain),
        "lit terrain contributes exact frame-bound Terrain scene coverage");
    Targets composedTargets;
    const Config composedConfig{{view.width,view.height},{view.width,view.height}};
    require(SUCCEEDED(composedTargets.create(device,composedConfig)),
        "lit terrain scene destination allocation");
    D3D12_DESCRIPTOR_HEAP_DESC composeViewDesc={};
    composeViewDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; composeViewDesc.NumDescriptors=1;
    Com<ID3D12DescriptorHeap> composeRtv;
    require(SUCCEEDED(device->CreateDescriptorHeap(&composeViewDesc,IID_PPV_ARGS(&composeRtv))),
        "lit terrain scene destination RTV");
    device->CreateRenderTargetView(composedTargets.color.Get(),nullptr,
        composeRtv->GetCPUDescriptorHandleForHeapStart());
    composeViewDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
    Com<ID3D12DescriptorHeap> composeDsv;
    require(SUCCEEDED(device->CreateDescriptorHeap(&composeViewDesc,IID_PPV_ARGS(&composeDsv))),
        "lit terrain scene destination DSV");
    D3D12_DEPTH_STENCIL_VIEW_DESC composeDepthView={};
    composeDepthView.Format=DXGI_FORMAT_D32_FLOAT;
    composeDepthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(composedTargets.depth.Get(),&composeDepthView,
        composeDsv->GetCPUDescriptorHandleForHeapStart());
    const float diagnosticSky[4]={.03125f,.0625f,.125f,1.f};
    sceneCommands.list()->ClearRenderTargetView(
        composeRtv->GetCPUDescriptorHandleForHeapStart(),diagnosticSky,0,nullptr);
    sceneCommands.list()->ClearDepthStencilView(
        composeDsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,1.f,0,0,nullptr);
    TerrainLitSceneComposer litComposer;
    require(SUCCEEDED(litComposer.create(device))
        && SUCCEEDED(litComposer.record(sceneCommands.list(),litSceneInput,
            composedTargets.color.Get(),composedTargets.depth.Get(),view.width,view.height))
        && litComposer.recorded()
        && litComposer.record(sceneCommands.list(),litSceneInput,composedTargets.color.Get(),
            composedTargets.depth.Get(),view.width,view.height)==E_UNEXPECTED,
        "lit terrain scene composes color and exact depth once");
    transition(sceneCommands.list(),composedTargets.color.Get(),
        D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(sceneCommands.list(),composedTargets.depth.Get(),
        D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);

    // Feed the certified terrain compositor through the production whole-scene
    // Scene -> Resolve -> Compose owner.  The typed special source is an owned
    // snapshot of this deterministic fixture; terrain then restores the exact
    // same-frame lit color and depth before the reference resolve.
    transition(sceneCommands.list(),composedTargets.resolved.Get(),
        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(sceneCommands.list(),composedTargets.finalColor.Get(),
        D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
    ID3D12Resource* wholeSceneSources[]={lighting.color(),composedTargets.resolved.Get(),
        composedTargets.finalColor.Get(),composedTargets.color.Get()};
    CloudOutputSnapshot wholeSceneSky;
    require(SUCCEEDED(wholeSceneSky.create(device,wholeSceneSources,4))
        && SUCCEEDED(wholeSceneSky.record(sceneCommands.list(),wholeSceneSources,4)),
        "whole-scene terrain sky snapshot ownership");
    const Frame wholeSceneFrame{sceneFrame.number,0,Reset::FirstFrame,0,0,1};
    SpecialSceneInput wholeSceneInput(wholeSceneFrame,{view.width,view.height});
    require(wholeSceneInput.add(SpecialSourceKind::SkyHaze,wholeSceneSky,sceneFrame.number,
            {view.width,view.height}) && wholeSceneInput.coverage()==Sky,
        "whole-scene terrain typed sky admission");
    CloudSceneRing wholeScene;
    const auto wholeSceneFence=reinterpret_cast<Id>(sceneCommands.fence());
    require(SUCCEEDED(wholeScene.create(device,composedConfig,1,0x5445525241494eull,
            wholeSceneFence)),"whole-scene terrain ring allocation");
    CopySceneResolver wholeSceneResolver;
    Ticket wholeSceneTicket;
    const HRESULT wholeSceneHr=wholeScene.recordResolved(0,sceneCommands.list(),wholeSceneInput,
        wholeSceneGeometry,wholeSceneResolver,sceneCommands.recordingValue(),wholeSceneTicket);
    if(FAILED(wholeSceneHr)) std::cerr<<"Whole-scene terrain record failed hr=0x"<<std::hex
        <<static_cast<unsigned>(wholeSceneHr)<<std::dec<<" poisoned="<<wholeScene.poisoned()
        <<" input="<<wholeSceneInput.valid()<<" geometry="<<wholeSceneGeometry.valid()
        <<" frame="<<wholeSceneFrame.valid()<<" reservation="<<sceneCommands.recordingValue()
        <<std::endl;
    require(SUCCEEDED(wholeSceneHr)
        && wholeSceneTicket.owner && wholeSceneTicket.epoch && wholeSceneTicket.generation
        && wholeScene.finalColor(wholeSceneTicket)
        && wholeScene.depth(wholeSceneTicket),
        "whole-scene Sky|Terrain resolve recording");
    CloudSceneRing decodedWholeScene;
    require(SUCCEEDED(decodedWholeScene.create(device,composedConfig,1,
            0x5445525241494c53ull,wholeSceneFence)),
        "legacy-sky plus linear-terrain ring allocation");
    CopySceneResolver decodedWholeSceneResolver;
    Ticket decodedWholeSceneTicket;
    const CloudOutputSnapshot* decodedLayers[]={&wholeSceneSky};
    const SpecialSourceKind decodedKinds[]={SpecialSourceKind::SkyHaze};
    require(SUCCEEDED(decodedWholeScene.recordResolvedTyped(0,sceneCommands.list(),
            decodedLayers,decodedKinds,1,wholeSceneFrame,wholeSceneGeometry,
            decodedWholeSceneResolver,sceneCommands.recordingValue(),
            decodedWholeSceneTicket,true))
        && decodedWholeScene.finalColor(decodedWholeSceneTicket)
        && decodedWholeScene.depth(decodedWholeSceneTicket),
        "legacy sky is decoded before two ordered linear geometry layers overlay the same scene");
    CloudSceneRing terrainOnlyScene;
    require(SUCCEEDED(terrainOnlyScene.create(device,composedConfig,1,
            0x5445525241494f4eull,wholeSceneFence)),
        "terrain-only whole-scene ring allocation");
    CopySceneResolver terrainOnlyResolver;
    Ticket terrainOnlyTicket;
    const HRESULT terrainOnlyHr=terrainOnlyScene.recordResolved(0,sceneCommands.list(),litSceneInput,
        wholeSceneFrame,terrainOnlyResolver,sceneCommands.recordingValue(),terrainOnlyTicket);
    if(FAILED(terrainOnlyHr)) std::cerr<<"Terrain-only scene record failed hr=0x"<<std::hex
        <<static_cast<unsigned>(terrainOnlyHr)<<std::dec
        <<" poisoned="<<terrainOnlyScene.poisoned()<<" terrain="<<litSceneInput.valid()
        <<" frame="<<litSceneInput.frame().valid()
        <<" reservation="<<sceneCommands.recordingValue()<<std::endl;
    require(SUCCEEDED(terrainOnlyHr)
        && terrainOnlyScene.finalColor(terrainOnlyTicket)
        && terrainOnlyScene.depth(terrainOnlyTicket),
        "terrain-only Scene -> Resolve -> FinalColor recording");
    CloudReadback wholeSceneColor,wholeSceneDepth;
    require(SUCCEEDED(wholeSceneColor.create(device,wholeScene.finalColor(wholeSceneTicket),
            view.width,view.height))
        && SUCCEEDED(wholeSceneColor.record(sceneCommands.list(),
            wholeScene.finalColor(wholeSceneTicket))),
        "whole-scene resolved color readback record");
    CloudReadback decodedWholeSceneColor,decodedWholeSceneDepth;
    require(SUCCEEDED(decodedWholeSceneColor.create(device,
            decodedWholeScene.finalColor(decodedWholeSceneTicket),view.width,view.height))
        && SUCCEEDED(decodedWholeSceneColor.record(sceneCommands.list(),
            decodedWholeScene.finalColor(decodedWholeSceneTicket))),
        "legacy-sky plus linear-terrain color readback record");
    CloudReadback terrainOnlyColor,terrainOnlyDepth;
    require(SUCCEEDED(terrainOnlyColor.create(device,
            terrainOnlyScene.finalColor(terrainOnlyTicket),view.width,view.height))
        && SUCCEEDED(terrainOnlyColor.record(sceneCommands.list(),
            terrainOnlyScene.finalColor(terrainOnlyTicket))),
        "terrain-only resolved color readback record");
    transition(sceneCommands.list(),wholeScene.depth(wholeSceneTicket),
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(wholeSceneDepth.create(device,wholeScene.depth(wholeSceneTicket),
            view.width,view.height))
        && SUCCEEDED(wholeSceneDepth.record(sceneCommands.list(),wholeScene.depth(wholeSceneTicket)))
        && SUCCEEDED(wholeScene.seal(wholeSceneTicket,sceneCommands.recordingValue())),
        "whole-scene resolved depth readback and seal");
    transition(sceneCommands.list(),decodedWholeScene.depth(decodedWholeSceneTicket),
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(decodedWholeSceneDepth.create(device,
            decodedWholeScene.depth(decodedWholeSceneTicket),view.width,view.height))
        && SUCCEEDED(decodedWholeSceneDepth.record(sceneCommands.list(),
            decodedWholeScene.depth(decodedWholeSceneTicket)))
        && SUCCEEDED(decodedWholeScene.seal(decodedWholeSceneTicket,
            sceneCommands.recordingValue())),
        "legacy-sky plus linear-terrain depth readback and seal");
    transition(sceneCommands.list(),terrainOnlyScene.depth(terrainOnlyTicket),
        D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(terrainOnlyDepth.create(device,terrainOnlyScene.depth(terrainOnlyTicket),
            view.width,view.height))
        && SUCCEEDED(terrainOnlyDepth.record(sceneCommands.list(),
            terrainOnlyScene.depth(terrainOnlyTicket)))
        && SUCCEEDED(terrainOnlyScene.seal(terrainOnlyTicket,
            sceneCommands.recordingValue())),
        "terrain-only resolved depth readback and seal");
    CloudReadback composedColor,composedDepth;
    require(SUCCEEDED(composedColor.create(device,composedTargets.color.Get(),view.width,view.height))
        && SUCCEEDED(composedColor.record(sceneCommands.list(),composedTargets.color.Get()))
        && SUCCEEDED(composedDepth.create(device,composedTargets.depth.Get(),view.width,view.height))
        && SUCCEEDED(composedDepth.record(sceneCommands.list(),composedTargets.depth.Get())),
        "lit terrain scene color/depth readback record");
    CloudReadback lightingReadback;
    require(SUCCEEDED(lightingReadback.create(device,lighting.color(),view.width,view.height))
        && SUCCEEDED(lightingReadback.record(sceneCommands.list(),lighting.color())),
        "terrain diagnostic lighting readback record");
    constexpr auto terrainShaderRead=static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    std::array<Readback,3> sceneReadbacks;
    for(unsigned index=0;index<3;++index)
    {
        sceneReadbacks[index].create(device,deferredScene.resource(index));
        transition(sceneCommands.list(),deferredScene.resource(index),terrainShaderRead,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        sceneReadbacks[index].copy(sceneCommands.list(),deferredScene.resource(index));
    }
    CloudReadback sceneDepth;
    require(SUCCEEDED(sceneDepth.create(device,deferredScene.depth(),view.width,view.height)),
        "terrain deferred scene depth readback allocation");
    transition(sceneCommands.list(),deferredScene.depth(),terrainShaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(sceneDepth.record(sceneCommands.list(),deferredScene.depth())),
        "terrain deferred scene depth readback record");
    require(SUCCEEDED(sceneCommands.submit()) && SUCCEEDED(sceneCommands.wait(30000)),
        "terrain deferred scene copy retirement");
    const auto sceneDiffuse=sceneReadbacks[0].pixel<TerrainBytePixel>(view.width/2,view.height/2);
    const auto sceneSpecular=sceneReadbacks[1].pixel<TerrainBytePixel>(view.width/2,view.height/2);
    const auto sceneNormal=sceneReadbacks[2].pixel<TerrainWordPixel>(view.width/2,view.height/2);
    std::vector<float> sceneDepthValues;
    std::vector<float> litPixels;
    std::vector<float> composedPixels,composedDepthValues;
    std::vector<float> wholeScenePixels,wholeSceneDepthValues;
    std::vector<float> decodedWholeScenePixels,decodedWholeSceneDepthValues;
    std::vector<float> terrainOnlyPixels,terrainOnlyDepthValues;
    const std::array<float,4> oracleDiffuse{{sceneDiffuse.value[0]/255.f,
        sceneDiffuse.value[1]/255.f,sceneDiffuse.value[2]/255.f,sceneDiffuse.value[3]/255.f}};
    const std::array<float,4> oracleNormal{{sceneNormal.value[0]/65535.f,
        sceneNormal.value[1]/65535.f,sceneNormal.value[2]/65535.f,sceneNormal.value[3]/65535.f}};
    const auto lightingOracle=shadeTerrainLightingDiagnostic(oracleDiffuse,oracleNormal,.5f,
        lightingParameters,.25f,.4f,&pointLights,view.width/2,view.height/2,
        {view.width,view.height},&spotLights,&spotShadow);
    require(sceneDiffuse.value[0]>sceneDiffuse.value[1] && sceneDiffuse.value[0]>sceneDiffuse.value[2]
        && sceneDiffuse.value[3]==0
        && std::all_of(std::begin(sceneSpecular.value),std::end(sceneSpecular.value),
            [](std::uint8_t value) { return value==0; })
        && sceneNormal.value[0]>32000 && sceneNormal.value[0]<33500
        && sceneNormal.value[1]>32000 && sceneNormal.value[1]<33500
        && sceneNormal.value[2]==0 && sceneNormal.value[3]>21000 && sceneNormal.value[3]<23500
        && SUCCEEDED(sceneDepth.copyR32f(sceneDepthValues))
        && sceneDepthValues[std::size_t(view.height/2)*view.width+view.width/2]==.5f
        && SUCCEEDED(lightingReadback.copyRgba32f(litPixels))
        && litPixels.size()==std::size_t(view.width)*view.height*4
        && SUCCEEDED(composedColor.copyRgba32f(composedPixels))
        && SUCCEEDED(composedDepth.copyR32f(composedDepthValues))
        && SUCCEEDED(wholeSceneColor.copyRgba32f(wholeScenePixels))
        && SUCCEEDED(wholeSceneDepth.copyR32f(wholeSceneDepthValues))
        && SUCCEEDED(decodedWholeSceneColor.copyRgba32f(decodedWholeScenePixels))
        && SUCCEEDED(decodedWholeSceneDepth.copyR32f(decodedWholeSceneDepthValues))
        && SUCCEEDED(terrainOnlyColor.copyRgba32f(terrainOnlyPixels))
        && SUCCEEDED(terrainOnlyDepth.copyR32f(terrainOnlyDepthValues)),
        "terrain deferred scene preserves exact G-buffer payload and D32 depth");
    const auto litOffset=(std::size_t(view.height/2)*view.width+view.width/2)*4;
    require(std::abs(litPixels[litOffset]-lightingOracle[0])<.002f
        && std::abs(litPixels[litOffset+1]-lightingOracle[1])<.002f
        && std::abs(litPixels[litOffset+2]-lightingOracle[2])<.002f
        && litPixels[litOffset+3]==1.f,
        "terrain diagnostic lighting matches independent atmospheric legacy oracle");
    require(composedPixels.size()==litPixels.size()
        && composedDepthValues.size()==sceneDepthValues.size()
        && std::abs(composedPixels[litOffset]-litPixels[litOffset])<.00001f
        && std::abs(composedPixels[litOffset+1]-litPixels[litOffset+1])<.00001f
        && std::abs(composedPixels[litOffset+2]-litPixels[litOffset+2])<.00001f
        && composedPixels[litOffset+3]==1.f
        && composedDepthValues[shadowOffset]==sceneDepthValues[shadowOffset],
        "lit terrain scene preserves exact HDR lighting and Viewer depth");
    require(wholeScenePixels==composedPixels && wholeSceneDepthValues==composedDepthValues
        && SUCCEEDED(wholeScene.retire(wholeSceneFence,sceneCommands.submitted()))
        && !wholeScene.finalColor(wholeSceneTicket),
        "whole-scene reference resolve preserves exact sky plus ordered geometry color/depth and retires ownership");
    bool decodedWholeSceneExact=decodedWholeScenePixels.size()==litPixels.size()
        && decodedWholeSceneDepthValues==sceneDepthValues;
    const auto srgbToLinear=[](float value)
    { return value<=.04045f ? value/12.92f : std::pow((value+.055f)/1.055f,2.4f); };
    for(std::size_t pixel=0;decodedWholeSceneExact && pixel<sceneDepthValues.size();++pixel)
        for(unsigned component=0;component<4;++component)
        {
            float expected=1.f;
            if(sceneDepthValues[pixel]<1.f) expected=litPixels[pixel*4+component];
            else if(component<3) expected=srgbToLinear(diagnosticSky[component]);
            if(std::abs(decodedWholeScenePixels[pixel*4+component]-expected)>.00001f)
                decodedWholeSceneExact=false;
        }
    require(decodedWholeSceneExact
        && SUCCEEDED(decodedWholeScene.retire(wholeSceneFence,sceneCommands.submitted()))
        && !decodedWholeScene.finalColor(decodedWholeSceneTicket),
        "legacy sky decode leaves linear terrain and exact terrain depth unchanged");
    bool terrainOnlyExact=terrainOnlyPixels.size()==litPixels.size()
        && terrainOnlyDepthValues==sceneDepthValues;
    if(!terrainOnlyExact) std::cerr<<"Terrain-only shape/depth mismatch color="
        <<terrainOnlyPixels.size()<<'/'<<litPixels.size()<<" depth="
        <<terrainOnlyDepthValues.size()<<'/'<<sceneDepthValues.size()
        <<" exact="<<(terrainOnlyDepthValues==sceneDepthValues)<<std::endl;
    for(std::size_t pixel=0;terrainOnlyExact && pixel<sceneDepthValues.size();++pixel)
        for(unsigned component=0;component<4;++component)
        {
            const float expected=sceneDepthValues[pixel]<1.f?
                litPixels[pixel*4+component]:(component==3?1.f:0.f);
            if(terrainOnlyPixels[pixel*4+component]!=expected)
            {
                std::cerr<<"Terrain-only mismatch pixel="<<pixel<<" component="<<component
                    <<" depth="<<sceneDepthValues[pixel]<<" expected="<<expected
                    <<" actual="<<terrainOnlyPixels[pixel*4+component]<<std::endl;
                terrainOnlyExact=false;
            }
        }
    const HRESULT terrainOnlyRetire=terrainOnlyScene.retire(wholeSceneFence,
        sceneCommands.submitted());
    if(!terrainOnlyExact || FAILED(terrainOnlyRetire) ||
       terrainOnlyScene.finalColor(terrainOnlyTicket))
        std::cerr<<"Terrain-only retirement exact="<<terrainOnlyExact<<" hr=0x"<<std::hex
            <<static_cast<unsigned>(terrainOnlyRetire)<<std::dec<<" submitted="
            <<sceneCommands.submitted()<<" final="
            <<static_cast<const void*>(terrainOnlyScene.finalColor(terrainOnlyTicket))<<std::endl;
    require(terrainOnlyExact && SUCCEEDED(terrainOnlyRetire)
        && !terrainOnlyScene.finalColor(terrainOnlyTicket),
        "terrain-only reference resolve preserves exact lit color/depth and black background");
    // Real scenes need not contain both visible terrain and sky pixels. Render
    // a fully black terrain surface and then move the same owned geometry wholly
    // outside the viewport; both must retain valid native scene generations.
    auto blackTextures=source.textures();
    for(auto& texture:blackTextures)
    {
        if(texture.role==TerrainTextureRole::AlphaRamp) continue;
        for(auto& mip:texture.mips)
            for(std::size_t at=0;at<mip.bytes.size();at+=4)
                mip.bytes[at]=mip.bytes[at+1]=mip.bytes[at+2]=0;
        texture.revision=terrainTextureContentRevision(texture);
    }
    TerrainDrawSource blackDraw;
    blackDraw.resource=701; blackDraw.revision=703;
    blackDraw.vertices=source.vertices().data(); blackDraw.vertexCount=source.vertices().size();
    blackDraw.indices=source.indices().data(); blackDraw.indexCount=source.indices().size();
    blackDraw.selectedIndexCount=static_cast<std::uint32_t>(source.indices().size());
    for(unsigned hidden=0;hidden<2;++hidden)
    {
        TerrainSnapshot blackSource;
        require(blackSource.capture({711+hidden,713,717,719},source.material(),blackTextures.data(),
            blackTextures.size(),&blackDraw,1)==TerrainCheck::Ready,
            "black/offscreen terrain owns a valid geometry and texture packet");
        TerrainPipelineConfig blackConfig; blackConfig.layout=CloudTargetLayout::ViewerHDR;
        TerrainRenderer blackRenderer;
        TerrainFrameView blackView; blackView.width=blackView.height=8;
        blackView.matrices.push_back(terrainIdentityMatrices());
        if(hidden) blackView.matrices[0].modelViewProjection[3]=4.f;
        TerrainOutputSnapshot blackOutput;
        CloudReadback blackDiffuse;
        require(SUCCEEDED(blackRenderer.create(device,queue,blackConfig,blackSource)) &&
            SUCCEEDED(blackRenderer.record(blackSource,blackView)) &&
            SUCCEEDED(blackRenderer.snapshot(blackOutput)) &&
            SUCCEEDED(blackDiffuse.create(device,blackRenderer.output(0),8,8)) &&
            SUCCEEDED(blackDiffuse.record(blackRenderer.readbackCommands(),blackRenderer.output(0))) &&
            SUCCEEDED(blackRenderer.submit()) && SUCCEEDED(blackRenderer.wait(30000)),
            "black/offscreen terrain GPU output snapshot retires");
        CloudReadbackStats blackDiffuseStats;
        require(SUCCEEDED(blackDiffuse.inspect(blackDiffuseStats)) &&
            blackDiffuseStats.finite && blackDiffuseStats.pixels==64 && !blackDiffuseStats.nonzeroPixels,
            "black/offscreen terrain has a finite empty diffuse attachment");
        Frame blackFrame; blackFrame.number=711+hidden; blackFrame.reset=Reset::FirstFrame;
        TerrainSceneFrameOwner blackOwner;
        TerrainSceneInput blackInput;
        CloudCommandContext blackCommands;
        TerrainDeferredSceneFrame blackScene;
        TerrainLightingDiagnosticFrame blackLighting;
        TerrainLightingParameters blackParameters;
        TerrainLitSceneInput blackLitInput;
        Targets blackTargets;
        TerrainLitSceneComposer blackComposer;
        require(blackOwner.adopt(std::move(blackOutput),blackFrame,{8,8},blackInput) &&
            SUCCEEDED(blackCommands.create(device,queue)) && SUCCEEDED(blackCommands.begin()) &&
            SUCCEEDED(blackScene.record(device,blackCommands.list(),blackInput)) &&
            SUCCEEDED(blackLighting.record(device,blackCommands.list(),blackScene,blackParameters)) &&
            blackLitInput.bind(blackLighting,blackScene) && blackLitInput.coverage()==Terrain &&
            SUCCEEDED(blackTargets.create(device,{{8,8},{8,8}})) &&
            SUCCEEDED(blackComposer.create(device)),
            "black/offscreen terrain keeps frame-bound typed lighting and coverage");
        const float emptySceneSky[4]={.125f,.25f,.5f,1.f};
        require(SUCCEEDED(blackComposer.record(blackCommands.list(),blackLitInput,
            blackTargets.color.Get(),blackTargets.depth.Get(),8,8,emptySceneSky)),
            "black/offscreen native scene composition records");
        transition(blackCommands.list(),blackTargets.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(blackCommands.list(),blackTargets.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        CloudReadback emptyColor,emptyDepth;
        require(SUCCEEDED(emptyColor.create(device,blackTargets.color.Get(),8,8)) &&
            SUCCEEDED(emptyColor.record(blackCommands.list(),blackTargets.color.Get())) &&
            SUCCEEDED(emptyDepth.create(device,blackTargets.depth.Get(),8,8)) &&
            SUCCEEDED(emptyDepth.record(blackCommands.list(),blackTargets.depth.Get())) &&
            SUCCEEDED(blackCommands.submit()) && SUCCEEDED(blackCommands.wait(30000)),
            "black/offscreen native scene composition retires");
        std::vector<float> emptyColors,emptyDepths;
        require(SUCCEEDED(emptyColor.copyRgba32f(emptyColors)) &&
            SUCCEEDED(emptyDepth.copyR32f(emptyDepths)) && emptyColors.size()==256 && emptyDepths.size()==64,
            "black/offscreen native scene readback cardinality");
        for(std::size_t pixel=0;pixel<emptyDepths.size();++pixel)
        {
            require(emptyDepths[pixel]==(hidden?1.f:.5f),
                "wholly foreground/background native scene retains exact depth");
            for(unsigned component=0;component<4;++component)
                require(emptyColors[pixel*4+component]==(hidden?emptySceneSky[component]:
                    (component==3?1.f:0.f)),
                    "wholly foreground/background native scene retains exact black/sky color");
        }
    }
    std::cout<<"[PASS] Native scene content: black diffuse, wholly foreground and wholly offscreen geometry retain exact typed color/depth"<<std::endl;
    std::cout<<"[PASS] Persistent native terrain renderer: exact draw matrices, retained color/depth outputs, frame reuse, resize and content refresh"<<std::endl;
    std::cout<<"[PASS] Native terrain diagnostic lighting: atmospheric sun/ambient, exact R32 sun/projector shadows and SSAO, bounded diffuse point and sampled projector lights, normal/depth reconstruction and frame ownership"<<std::endl;
    std::cout<<"[PASS] Native scene terrain composition: exact frame-bound HDR color and D32 depth with Sky|Terrain coverage"<<std::endl;
    std::cout<<"[PASS] Native whole-scene terrain resolve: exact Sky|Terrain color/depth through Scene -> Resolve -> Compose retirement"<<std::endl;
    std::cout<<"[PASS] Native terrain-only scene resolve: exact Terrain color/depth and cleared background through Scene -> Resolve -> FinalColor"<<std::endl;
}

inline void runTerrainPipeline(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    for(unsigned layout=0;layout<3;++layout) for(unsigned emissive=0;emissive<2;++emissive)
    {
        TerrainPipelineConfig config; config.layout=static_cast<CloudTargetLayout>(layout);
        config.emissive=emissive!=0; TerrainGraphicsPipeline pipeline; std::string diagnostic;
        require(SUCCEEDED(pipeline.create(device,config,&diagnostic)) && pipeline.root() && pipeline.pipeline()
            && pipeline.config().targets()==(emissive?4u:3u),"native terrain typed pipeline creation");
        require(pipeline.create(device,config)==E_UNEXPECTED,"native terrain pipeline is immutable");
    }
    TerrainPipelineConfig invalid; invalid.layout=static_cast<CloudTargetLayout>(99);
    TerrainGraphicsPipeline rejected;
    require(rejected.create(device,invalid)==E_INVALIDARG && !rejected.root() && !rejected.pipeline(),
        "native terrain invalid target layout rejected transactionally");
    require(TerrainGraphicsPipeline::constantWords==56 && TerrainGraphicsPipeline::constantRoot==0
        && TerrainGraphicsPipeline::textureRoot==1 && TerrainGraphicsPipeline::samplerRoot==2,
        "native terrain root ABI");
    std::cout<<"[PASS] Native terrain shader/pipeline: six typed MRT variants, b0, t0-t4, s0-s4 and immutable PSOs"<<std::endl;
    runTerrainMatrixContract();
    runTerrainParityContract();
    runTerrainRaster(device,queue);
    runTerrainRenderer(device,queue);
    runTerrainMaterialPools(device,queue);
}
}
