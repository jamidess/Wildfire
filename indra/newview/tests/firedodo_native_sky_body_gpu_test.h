// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_body.h"
#include "../firedodo_native_sky_body_raster.h"
#include "../firedodo_native_sky_upload.h"
#include "firedodo_native_scene_test.h"
#include <array>
#include <cstddef>

namespace firedodo_native_test
{
inline void runSkyBodyGpu(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    constexpr unsigned width=8,height=8,textureExtent=4;
    auto vs=compile(skyBodyRasterShader().c_str(),"vs","vs_5_0");
    auto ps=compile(skyBodyRasterShader().c_str(),"ps","ps_5_0");

    D3D12_DESCRIPTOR_RANGE range={}; range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors=2; range.BaseShaderRegister=0;
    D3D12_ROOT_PARAMETER roots[3]={};
    roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    roots[0].Constants.Num32BitValues=32; roots[0].Constants.ShaderRegister=0;
    roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    roots[1].Constants.Num32BitValues=4; roots[1].Constants.ShaderRegister=1;
    roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    roots[2].DescriptorTable.NumDescriptorRanges=1; roots[2].DescriptorTable.pDescriptorRanges=&range;
    roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD=D3D12_FLOAT32_MAX; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rootDesc={}; rootDesc.NumParameters=3; rootDesc.pParameters=roots;
    rootDesc.NumStaticSamplers=1; rootDesc.pStaticSamplers=&sampler;
    rootDesc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    Com<ID3DBlob> rootBlob,error;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,
        &rootBlob,&error)),"body root serialize");
    Com<ID3D12RootSignature> root;
    require(SUCCEEDED(device->CreateRootSignature(0,rootBlob->GetBufferPointer(),rootBlob->GetBufferSize(),
        IID_PPV_ARGS(&root))),"body root");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc={}; pipelineDesc.pRootSignature=root.Get();
    pipelineDesc.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
    pipelineDesc.PS={ps->GetBufferPointer(),ps->GetBufferSize()}; pipelineDesc.InputLayout={layout,3};
    pipelineDesc.SampleMask=UINT_MAX; pipelineDesc.SampleDesc.Count=1;
    pipelineDesc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    pipelineDesc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pipelineDesc.RasterizerState.DepthClipEnable=TRUE;
    pipelineDesc.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    pipelineDesc.BlendState.RenderTarget[1].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    pipelineDesc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipelineDesc.NumRenderTargets=2; pipelineDesc.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
    pipelineDesc.RTVFormats[1]=DXGI_FORMAT_R32_FLOAT;
    Com<ID3D12PipelineState> pipeline;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&pipelineDesc,IID_PPV_ARGS(&pipeline))),"body PSO");

    const auto vertex=[](float x,float y,float u,float v) { SkyVertex out;
        out.position[0]=x; out.position[1]=y; out.position[2]=50;
        out.uv[0]=u; out.uv[1]=v;
        for(float& channel:out.color) channel=1;
        return out; };
    SkyBodySource sunSource; sunSource.kind=SkyBodyKind::Sun;
    sunSource.vertices={vertex(-1,-1,0,1),vertex(-1,1,0,0),vertex(1,-1,1,1),vertex(1,1,1,0)};
    sunSource.indices={0,2,1,1,2,3};
    SkyBodySource moonSource=sunSource; moonSource.kind=SkyBodyKind::Moon;
    const SkyGeometryIdentity sunIdentity{73,5,7,11},moonIdentity{73,5,8,11};
    SkyBodyGeometry sunGeometry,moonGeometry;
    require(captureSkyBodyGeometry(sunSource,sunIdentity,sunGeometry) &&
        captureSkyBodyGeometry(moonSource,moonIdentity,moonGeometry),"body geometry snapshots");

    using Pixels=std::array<std::array<float,4>,textureExtent*textureExtent>;
    const auto texture=[&](SkyTextureRole role,std::uint64_t resource,float bias,bool transparent,
        Pixels& pixels) {
        SkyTextureSnapshot output; output.resource=resource; output.role=role;
        output.format=SkyTextureFormat::LinearRGBA32F; output.filter=SkyTextureFilter::Point;
        SkyTextureMip mip; mip.width=mip.height=textureExtent; mip.bytes.resize(textureExtent*textureExtent*16);
        for(unsigned y=0;y<textureExtent;++y) for(unsigned x=0;x<textureExtent;++x) {
            auto& pixel=pixels[y*textureExtent+x];
            pixel={bias+.07f*x,bias+.05f*y,bias+.02f*(x+y),.2f+.04f*(x+2*y)};
            if(transparent && x==1 && y==2) pixel[3]=1.f/255.f;
            std::memcpy(mip.bytes.data()+(y*textureExtent+x)*16,pixel.data(),16);
        }
        output.mips.push_back(std::move(mip)); output.revision=skyTextureContentRevision(output);
        require(output.validate()==SkyTextureCheck::Ready,"body texture fixture"); return output;
    };
    Pixels currentPixels{},nextPixels{},moonPixels{};
    auto current=texture(SkyTextureRole::SunCurrent,13,.1f,false,currentPixels);
    auto next=texture(SkyTextureRole::SunNext,17,.45f,false,nextPixels);
    auto moon=texture(SkyTextureRole::Moon,19,.2f,true,moonPixels);
    SkyBodyState sunState; sunState.identity=sunIdentity; sunState.viewport={width,height};
    sunState.kind=SkyBodyKind::Sun; sunState.blendFactor=.25f;
    sunState.currentResource=current.resource; sunState.currentRevision=current.revision;
    sunState.nextResource=next.resource; sunState.nextRevision=next.revision;
    sunState.mainView=sunState.shaderReady=sunState.draw=sunState.currentReady=sunState.nextReady=true;
    SkyBodyDrawInput sunInput{sunState,&sunGeometry,&current,&next};
    SkyBodyState moonState; moonState.identity=moonIdentity; moonState.viewport={width,height};
    moonState.kind=SkyBodyKind::Moon; moonState.moonBrightness=.6f; moonState.moonDirection={0,0,.25f};
    moonState.currentResource=moon.resource; moonState.currentRevision=moon.revision;
    moonState.mainView=moonState.shaderReady=moonState.draw=moonState.currentReady=true;
    SkyBodyDrawInput moonInput{moonState,&moonGeometry,&moon,nullptr};
    require(sunInput.valid() && moonInput.valid(),"body GPU complete inputs");

    SkyTextureUpload currentUpload,nextUpload,moonUpload;
    require(SUCCEEDED(currentUpload.create(device,current)) && SUCCEEDED(nextUpload.create(device,next)) &&
        SUCCEEDED(moonUpload.create(device,moon)),"body texture uploads");
    D3D12_DESCRIPTOR_HEAP_DESC srvDesc={}; srvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors=4; srvDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Com<ID3D12DescriptorHeap> srv;
    require(SUCCEEDED(device->CreateDescriptorHeap(&srvDesc,IID_PPV_ARGS(&srv))),"body SRV heap");
    const auto descriptorSize=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    auto cpu=srv->GetCPUDescriptorHandleForHeapStart();
    device->CreateShaderResourceView(currentUpload.texture.Get(),&currentUpload.srv,cpu); cpu.ptr+=descriptorSize;
    device->CreateShaderResourceView(nextUpload.texture.Get(),&nextUpload.srv,cpu); cpu.ptr+=descriptorSize;
    device->CreateShaderResourceView(moonUpload.texture.Get(),&moonUpload.srv,cpu); cpu.ptr+=descriptorSize;
    device->CreateShaderResourceView(moonUpload.texture.Get(),&moonUpload.srv,cpu);

    const auto buffer=[&](const void* data,UINT64 bytes) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; Com<ID3D12Resource> output;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&output))),"body buffer");
        void* mapped=nullptr; D3D12_RANGE empty={0,0}; require(SUCCEEDED(output->Map(0,&empty,&mapped)),"body buffer map");
        std::memcpy(mapped,data,static_cast<std::size_t>(bytes)); output->Unmap(0,nullptr); return output;
    };
    const auto vertexBuffer=buffer(sunSource.vertices.data(),sizeof(sunSource.vertices));
    const auto indexBuffer=buffer(sunSource.indices.data(),sizeof(sunSource.indices));

    const auto execute=[&](ID3D12GraphicsCommandList* list,const char* scope) {
        require(SUCCEEDED(list->Close()),scope); Com<ID3D12Fence> fence;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"body fence");
        HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"body event");
        ID3D12CommandList* lists[]={list}; queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)) &&
            WaitForSingleObject(event,5000)==WAIT_OBJECT_0,"body retirement"); CloseHandle(event);
    };
    {
        Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))),
            "body upload commands");
        require(currentUpload.record(list.Get()) && nextUpload.record(list.Get()) && moonUpload.record(list.Get()),
            "body upload recording"); execute(list.Get(),"body upload close");
    }

    D3D12_HEAP_PROPERTIES defaultHeap={}; defaultHeap.Type=D3D12_HEAP_TYPE_DEFAULT;
    const auto target=[&](DXGI_FORMAT format) { D3D12_RESOURCE_DESC desc={};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=width; desc.Height=height;
        desc.DepthOrArraySize=desc.MipLevels=1; desc.Format=format; desc.SampleDesc.Count=1;
        desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET; Com<ID3D12Resource> output;
        require(SUCCEEDED(device->CreateCommittedResource(&defaultHeap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&output))),"body target"); return output; };
    auto colorTarget=target(DXGI_FORMAT_R32G32B32A32_FLOAT),depthTarget=target(DXGI_FORMAT_R32_FLOAT);
    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; rtvDesc.NumDescriptors=2;
    Com<ID3D12DescriptorHeap> rtv; require(SUCCEEDED(device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtv))),"body RTV heap");
    auto colorHandle=rtv->GetCPUDescriptorHandleForHeapStart(); auto depthHandle=colorHandle;
    depthHandle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    device->CreateRenderTargetView(colorTarget.Get(),nullptr,colorHandle);
    device->CreateRenderTargetView(depthTarget.Get(),nullptr,depthHandle);

    struct Result { std::array<std::array<float,4>,width*height> color{}; std::array<float,width*height> depth{}; };
    const auto render=[&](const SkyBodyState& state,unsigned descriptorBase) {
        Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))) &&
            SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pipeline.Get(),IID_PPV_ARGS(&list))),
            "body draw commands");
        const float clearColor[4]={.125f,.25f,.375f,.5f},clearDepth[4]={0,0,0,0};
        list->ClearRenderTargetView(colorHandle,clearColor,0,nullptr); list->ClearRenderTargetView(depthHandle,clearDepth,0,nullptr);
        D3D12_CPU_DESCRIPTOR_HANDLE handles[]={colorHandle,depthHandle}; list->OMSetRenderTargets(2,handles,FALSE,nullptr);
        list->SetGraphicsRootSignature(root.Get()); ID3D12DescriptorHeap* heaps[]={srv.Get()}; list->SetDescriptorHeaps(1,heaps);
        std::array<float,32> matrices{}; std::copy(state.clip.values.begin(),state.clip.values.end(),matrices.begin());
        std::copy(state.texture.values.begin(),state.texture.values.end(),matrices.begin()+16);
        std::array<std::uint32_t,4> parameters={state.kind==SkyBodyKind::Sun?0u:1u,0,0,0};
        std::memcpy(&parameters[1],&state.blendFactor,4); std::memcpy(&parameters[2],&state.moonBrightness,4);
        std::memcpy(&parameters[3],&state.moonDirection[2],4);
        list->SetGraphicsRoot32BitConstants(0,32,matrices.data(),0);
        list->SetGraphicsRoot32BitConstants(1,4,parameters.data(),0);
        auto gpu=srv->GetGPUDescriptorHandleForHeapStart(); gpu.ptr+=UINT64(descriptorBase)*descriptorSize;
        list->SetGraphicsRootDescriptorTable(2,gpu);
        D3D12_VIEWPORT viewport={0,0,float(width),float(height),0,1}; D3D12_RECT scissor={0,0,LONG(width),LONG(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        D3D12_VERTEX_BUFFER_VIEW vb={vertexBuffer->GetGPUVirtualAddress(),sizeof(sunSource.vertices),sizeof(SkyVertex)};
        D3D12_INDEX_BUFFER_VIEW ib={indexBuffer->GetGPUVirtualAddress(),sizeof(sunSource.indices),DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(&ib);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawIndexedInstanced(6,1,0,0,0);
        transition(list.Get(),colorTarget.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        transition(list.Get(),depthTarget.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        Readback colorRead,depthRead; colorRead.create(device,colorTarget.Get()); depthRead.create(device,depthTarget.Get());
        colorRead.copy(list.Get(),colorTarget.Get()); depthRead.copy(list.Get(),depthTarget.Get());
        transition(list.Get(),colorTarget.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list.Get(),depthTarget.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        execute(list.Get(),"body draw close"); Result result;
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            result.color[y*width+x]=colorRead.pixel<std::array<float,4>>(x,y);
            result.depth[y*width+x]=depthRead.pixel<float>(x,y);
        }
        return result;
    };

    const auto sunResult=render(sunState,0),moonResult=render(moonState,2);
    unsigned sunMismatch=0,moonMismatch=0,discarded=0;
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
        const unsigned tx=std::min(textureExtent-1,(x*textureExtent)/width);
        const unsigned ty=std::min(textureExtent-1,(y*textureExtent)/height);
        const auto& a=currentPixels[ty*textureExtent+tx]; const auto& b=nextPixels[ty*textureExtent+tx];
        const auto& m=moonPixels[ty*textureExtent+tx];
        for(unsigned c=0;c<4;++c) {
            const float expected=a[c]+(b[c]-a[c])*sunState.blendFactor;
            sunMismatch+=std::abs(sunResult.color[y*width+x][c]-expected)>2e-5f;
        }
        sunMismatch+=std::abs(sunResult.depth[y*width+x]-.999999f)>2e-6f;
        const bool discard=m[3]<=2.f/255.f; discarded+=discard;
        const std::array<float,4> expectedMoon=discard ? std::array<float,4>{.125f,.25f,.375f,.5f} :
            std::array<float,4>{m[0]*moonState.moonBrightness,m[1]*moonState.moonBrightness,
                m[2]*moonState.moonBrightness,m[3]*.25f};
        for(unsigned c=0;c<4;++c) moonMismatch+=std::abs(moonResult.color[y*width+x][c]-expectedMoon[c])>2e-5f;
        const float expectedDepth=discard?0.f:.999991f;
        moonMismatch+=std::abs(moonResult.depth[y*width+x]-expectedDepth)>2e-6f;
    }
    require(!sunMismatch && !moonMismatch && discarded==4,
        "sun/moon D3D raster matches exact CPU texture, blend, discard, brightness, fade and depth oracle");
    std::cout<<"[PASS] Native sun/moon GPU: indexed quad, two-texture sun blend, moon brightness/discard/horizon fade and distinct far depth; discarded="
        <<discarded<<std::endl;
}
}
