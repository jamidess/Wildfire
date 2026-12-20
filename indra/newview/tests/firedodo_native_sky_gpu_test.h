// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_sky_source.h"
#include "../firedodo_native_sky_state.h"
#include <cstddef>

namespace firedodo_native_test
{
inline void runSkyGeometry(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // Synthetic geometry through the production CPU-source/packet contract.
    // This validates upload/layout/topology, NOT viewer sky shading or captures.
    const char* shader=R"(
struct V { float3 p:POSITION; float2 uv:TEXCOORD0; float4 color:COLOR0; };
struct P { float4 p:SV_Position; float2 uv:TEXCOORD0; float4 color:COLOR0; };
cbuffer Camera : register(b0) { row_major float4x4 clip; };
P vs(V i) { P o; o.p=mul(clip,float4(i.p,1)); o.uv=i.uv; o.color=i.color; return o; }
struct O { float4 color:SV_Target0; float depth:SV_Target1; };
O ps(P i) { O o; o.color=float4(i.uv,i.color.b,i.color.a); o.depth=i.p.z; return o; }
)";
    auto vs=compile(shader,"vs","vs_5_0"),ps=compile(shader,"ps","ps_5_0");
    D3D12_ROOT_SIGNATURE_DESC rootDesc={};
    D3D12_ROOT_PARAMETER camera={}; camera.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    camera.Constants.Num32BitValues=16; camera.ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    rootDesc.NumParameters=1; rootDesc.pParameters=&camera;
    rootDesc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    Com<ID3DBlob> blob,error;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"sky root serialize");
    Com<ID3D12RootSignature> root;
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"sky root");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=root.Get();
    desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    desc.InputLayout={layout,3}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
    desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable=TRUE;
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.BlendState.RenderTarget[1].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.NumRenderTargets=2; desc.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.RTVFormats[1]=DXGI_FORMAT_R32_FLOAT;
    Com<ID3D12PipelineState> pso;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pso))),"sky geometry PSO");
    const auto vertex=[](float x,float y,float u,float v,float blue) {
        SkyVertex out; out.position[0]=x/64.f-1; out.position[1]=1-y/32.f; out.position[2]=.5f;
        out.uv[0]=u; out.uv[1]=v; out.color[2]=blue; out.color[3]=128.f/255.f; return out;
    };
    const SkyVertex dome[]={vertex(8,8,0,0,.25f),vertex(56,8,1,0,.25f),
        vertex(8,56,0,1,.25f),vertex(56,56,1,1,.25f)};
    // Scrambled vertex storage exercises actual index addressing.
    const unsigned remap[]={2,0,3,1};
    const unsigned indices[]={1,0,3,2,2}; // last degenerate retained
    SkyGeometrySource source;
    require(copySkyDome(source,4,5,[&](unsigned i) { return dome[remap[i]]; },
        [&](unsigned i) { return indices[i]; })==SkyGeometryResult::Ready,"sky fixture strip source");
    SkyGeometry strip;
    require(source.snapshot({1,1,1,1},strip)==SkyGeometryResult::Ready,"sky strip snapshot");
    const SkyVertex stars[]={vertex(72,8,0,0,.75f),vertex(120,8,1,0,.75f),vertex(72,56,0,1,.75f),
        vertex(72,56,0,1,.75f),vertex(120,8,1,0,.75f),vertex(120,56,1,1,.75f)};
    require(copySkyStars(source,9,7,[&](unsigned i) { require(i<6,"star trailing vertex not read"); return stars[i]; })
        ==SkyGeometryResult::Ready,"sky fixture star source");
    SkyGeometry star;
    require(source.snapshot({1,1,2,1},star)==SkyGeometryResult::Ready,"sky star snapshot");
    source={}; // packets survive producer invalidation
    require(strip.readyFor(1,1,1,1) && star.readyFor(1,1,2,1),"sky upload identity");

    // Projection captured from NativeSkyDraw on 2026-09-24. LLGLSquashToFarClip
    // sets row 2 to row 3 * 0.99999: singular, but deliberately valid for sky.
    const std::array<float,16> capturedProjection={.891954303f,0,0,0, 0,1.7320509f,0,0,
        0,0,-.999989986f,-1, 0,0,0,0};
    for(unsigned mode=0;mode<7;++mode) {
        SkyDrawState state; state.identity={1,1,1,1}; state.viewport={128,64};
        const bool affine=mode==3 || mode==4;
        if(affine) {
            state.clip.values[0]=.5f; state.clip.values[5]=.5f;
            state.clip.values[3]=.125f; state.clip.values[7]=-.125f;
        }
        auto stripVertices=strip.vertices(),starVertices=star.vertices();
        if(mode>=5) {
            state.clip=SkyClipTransform::fromOpenGL(capturedProjection);
            // Controlled eye-space fixtures: x/y project to the original rectangles.
            // This tests the real projection, not the full captured model-view/scene.
            for(auto* vertices:{&stripVertices,&starVertices}) for(auto& v:*vertices) {
                v.position[0]*=2.f/capturedProjection[0];
                v.position[1]*=2.f/capturedProjection[5];
                v.position[2]=-2.f;
            }
        }
        require(state.validFor(strip) && state.diagnosticRasterSupported(),"sky transform/state admission");
        auto constants=state.clip.values;
        if(mode==6) { // deliberately skip the GL [-w,w] -> D3D [0,w] conversion
            constants[10]=capturedProjection[10]; constants[11]=0;
        }
        if(mode==4) { // intentional row/column error must be caught by image comparison
            for(unsigned r=0;r<4;++r) for(unsigned c=r+1;c<4;++c) std::swap(constants[r*4+c],constants[c*4+r]);
        }
        Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),"sky allocator");
        require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pso.Get(),IID_PPV_ARGS(&list))),"sky list");
        std::vector<Com<ID3D12Resource>> uploads;
        const auto upload=[&](const void* data,UINT bytes,D3D12_RESOURCE_STATES state) {
            D3D12_RESOURCE_DESC bd={}; bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width=bytes;
            bd.Height=bd.DepthOrArraySize=bd.MipLevels=1; bd.SampleDesc.Count=1; bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            Com<ID3D12Resource> staging,gpu;
            require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,IID_PPV_ARGS(&staging))),"sky upload staging");
            void* mapped=nullptr; D3D12_RANGE noRead={0,0};
            require(SUCCEEDED(staging->Map(0,&noRead,&mapped)),"sky upload map");
            std::memcpy(mapped,data,bytes); D3D12_RANGE written={0,bytes}; staging->Unmap(0,&written);
            heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COPY_DEST,
                nullptr,IID_PPV_ARGS(&gpu))),"sky default buffer");
            list->CopyBufferRegion(gpu.Get(),0,staging.Get(),0,bytes);
            transition(list.Get(),gpu.Get(),D3D12_RESOURCE_STATE_COPY_DEST,state);
            uploads.push_back(staging); return gpu;
        };
        const UINT stripBytes=static_cast<UINT>(strip.vertices().size()*sizeof(SkyVertex));
        const UINT starBytes=static_cast<UINT>(star.vertices().size()*sizeof(SkyVertex));
        const UINT indexBytes=static_cast<UINT>(strip.indices().size()*sizeof(std::uint32_t));
        auto stripBuffer=upload(stripVertices.data(),stripBytes,D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        auto starBuffer=upload(starVertices.data(),starBytes,D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        auto indexBuffer=upload(strip.indices().data(),indexBytes,D3D12_RESOURCE_STATE_INDEX_BUFFER);
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC td={}; td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width=128; td.Height=64;
        td.DepthOrArraySize=td.MipLevels=1; td.Format=DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count=1;
        td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        Com<ID3D12Resource> target;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&target))),"sky render target");
        Com<ID3D12Resource> depthTarget; td.Format=DXGI_FORMAT_R32_FLOAT;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&depthTarget))),"sky depth probe target");
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=2;
        Com<ID3D12DescriptorHeap> rtv;
        require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"sky RTV heap");
        const auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,handle);
        auto depthHandle=handle; depthHandle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        device->CreateRenderTargetView(depthTarget.Get(),nullptr,depthHandle);
        const float clear[4]={0,0,0,0}; list->ClearRenderTargetView(handle,clear,0,nullptr);
        list->ClearRenderTargetView(depthHandle,clear,0,nullptr);
        list->OMSetRenderTargets(2,&handle,TRUE,nullptr); list->SetGraphicsRootSignature(root.Get());
        list->SetGraphicsRoot32BitConstants(0,16,constants.data(),0);
        D3D12_VIEWPORT viewport={0,0,128,64,0,1}; D3D12_RECT scissor={0,0,128,64};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        D3D12_VERTEX_BUFFER_VIEW vb={stripBuffer->GetGPUVirtualAddress(),stripBytes,sizeof(SkyVertex)};
        D3D12_INDEX_BUFFER_VIEW ib={indexBuffer->GetGPUVirtualAddress(),indexBytes,DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(&ib);
        list->IASetPrimitiveTopology(mode==1 ? D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawIndexedInstanced(static_cast<UINT>(strip.indices().size()),1,0,0,0);
        vb={starBuffer->GetGPUVirtualAddress(),starBytes,sizeof(SkyVertex)};
        state.identity.resource=2;
        require(state.validFor(star),"star state identity");
        list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(mode==2 ? 3 : static_cast<UINT>(star.vertices().size()),1,0,0);
        transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        Readback read; read.create(device,target.Get()); read.copy(list.Get(),target.Get());
        transition(list.Get(),depthTarget.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        Readback depthRead; depthRead.create(device,depthTarget.Get()); depthRead.copy(list.Get(),depthTarget.Get());
        require(SUCCEEDED(list->Close()),"sky list close");
        // Test-only synchronous queue scope; all resources survive its final fence.
        Com<ID3D12Fence> fence;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"sky final fence");
        HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"sky fence event");
        ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"sky final signal");
        require(WaitForSingleObject(event,5000)==WAIT_OBJECT_0 && fence->GetCompletedValue()==1,"sky final retirement");
        CloseHandle(event);
        void* pixels=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(read.bytes)};
        require(SUCCEEDED(read.buffer->Map(0,&range,&pixels)),"sky result map");
        void* depthPixels=nullptr; D3D12_RANGE depthRange={0,static_cast<SIZE_T>(depthRead.bytes)};
        require(SUCCEEDED(depthRead.buffer->Map(0,&depthRange,&depthPixels)),"sky depth probe map");
        unsigned mismatches=0;
        for(unsigned y=0;y<64;++y) for(unsigned x=0;x<128;++x) {
            const auto* pixel=static_cast<const unsigned char*>(pixels)+read.footprint.Offset+y*read.footprint.Footprint.RowPitch+x*4;
            const float scale=affine ? .5f : 1.f;
            const float sourceX=affine ? (static_cast<float>(x)+.5f-40.f)/scale : static_cast<float>(x)+.5f;
            const float sourceY=affine ? (static_cast<float>(y)+.5f-20.f)/scale : static_cast<float>(y)+.5f;
            const bool left=sourceX>=8 && sourceX<56, right=sourceX>=72 && sourceX<120;
            float expected[4]={};
            if((left||right) && sourceY>=8 && sourceY<56) {
                expected[0]=(sourceX-(left?8.f:72.f))/48.f;
                expected[1]=(sourceY-8.f)/48.f;
                expected[2]=left?.25f:.75f; expected[3]=128.f/255.f;
            }
            bool mismatch=false;
            for(unsigned c=0;c<4;++c) mismatch|=std::fabs(static_cast<float>(pixel[c])-expected[c]*255.f)>1.1f;
            float actualDepth=0;
            std::memcpy(&actualDepth,static_cast<const unsigned char*>(depthPixels)+depthRead.footprint.Offset
                +y*depthRead.footprint.Footprint.RowPitch+x*sizeof(float),sizeof(float));
            const float expectedDepth=expected[3]==0 ? 0.f : mode>=5 ? .5f*(1.f-capturedProjection[10]) : .5f;
            mismatch|=!std::isfinite(actualDepth) || std::fabs(actualDepth-expectedDepth)>1.e-6f;
            mismatches+=mismatch;
        }
        D3D12_RANGE noWrite={0,0}; read.buffer->Unmap(0,&noWrite);
        depthRead.buffer->Unmap(0,&noWrite);
        require((mode==0 || mode==3 || mode==5) ? mismatches==0 : mismatches>500,"sky color/depth comparison and topology/range/matrix/depth negative controls");
    }
    std::cout<<"[PASS] Native sky GPU: upload, UV/color, transforms, captured far-clip projection, float depth and four negative controls"<<std::endl;
}
}
