// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_sky_replay.h"
#include <fstream>
#include <cstddef>
#include "firedodo_native_sky_upload_test.h"
#include "firedodo_native_sky_sampling_test.h"
#include "firedodo_native_cloud_vertex_test.h"
#include "firedodo_native_sky_haze_test.h"

namespace firedodo_native_test
{
struct SkyReferenceVertex { std::array<double,4> p; double u=0,v=0; };
inline void runSkyReplay(ID3D12Device* device,ID3D12CommandQueue* queue,const char* path)
{
    std::ifstream input(path); SkyReplay fixture;
    require(input && readSkyReplay(input,fixture),"validated same-draw sky replay input");
    if(fixture.sample.parameters.pass!=SkyDomePass::Clouds && fixture.sample.effectiveUniforms)
        testCapturedSkyHazeVertices(device,queue,*fixture.sample.effectiveUniforms,fixture.dome);
    if(fixture.sample.parameters.pass==SkyDomePass::Clouds && fixture.sample.effectiveUniforms)
        testCapturedCloudVertices(device,queue,*fixture.sample.effectiveUniforms,fixture.dome);
    unsigned textures=0;
    for(const auto& texture:fixture.sample.textures) if(texture) { testSkyUpload(device,queue,*texture); testSkySampling(device,queue,*texture); ++textures; }
    std::cout<<"[PASS] Captured sky texture GPU byte validation: "<<textures<<" textures"<<std::endl;
    if(fixture.sample.textures[3] && fixture.sample.textures[4]) {
        for(float blend:{0.f,.35f,1.f})
            testSkySampling(device,queue,*fixture.sample.textures[3],0,&*fixture.sample.textures[4],blend);
        std::cout<<"[PASS] Captured cloud texture pair: sampled fragment, 24 probes with synthetic post-vertex inputs"<<std::endl;
    }
    const unsigned width=256,height=static_cast<unsigned>(std::max(1,std::min(512,
        static_cast<int>(256.0*fixture.viewport[3]/fixture.viewport[2]+.5))));
    struct Probe { unsigned x,y; std::array<double,4> expected={}; bool edge=false; };
    std::vector<Probe> probes;
    for(unsigned y=0;y<7;++y) for(unsigned x=0;x<11;++x)
        probes.push_back({(2*x+1)*width/22,(2*y+1)*height/14,{0,0,0,0},false});
    // Independent double-precision GL reference: separate matrix products,
    // homogeneous six-plane clipping, then perspective-correct interpolation.
    const auto multiply=[](const std::array<float,16>& m,const std::array<double,4>& p) {
        std::array<double,4> result={};
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r]+=m[c*4+r]*p[c];
        return result;
    };
    const auto distance=[](const SkyReferenceVertex& v,unsigned plane) {
        return v.p[3]+(plane%2 ? -v.p[plane/2] : v.p[plane/2]);
    };
    for(const auto& segment:fixture.dome) {
        std::vector<SkyReferenceVertex> transformed;
        for(const auto& v:segment.vertices) transformed.push_back({multiply(fixture.sample.projection,
            multiply(fixture.sample.modelView,{v.position[0],v.position[1],v.position[2],1})),v.uv[0],v.uv[1]});
        for(std::size_t i=2;i<segment.indices.size();++i) {
            std::vector<SkyReferenceVertex> polygon={transformed[segment.indices[i-2]],transformed[segment.indices[i-1]],transformed[segment.indices[i]]};
            for(unsigned plane=0;plane<6 && !polygon.empty();++plane) {
                std::vector<SkyReferenceVertex> next;
                auto previous=polygon.back(); double a=distance(previous,plane);
                for(const auto& current:polygon) {
                    const double b=distance(current,plane);
                    if((a>=0)!=(b>=0)) {
                        const double t=a/(a-b); SkyReferenceVertex cut;
                        for(unsigned c=0;c<4;++c) cut.p[c]=previous.p[c]+t*(current.p[c]-previous.p[c]);
                        cut.u=previous.u+t*(current.u-previous.u); cut.v=previous.v+t*(current.v-previous.v);
                        next.push_back(cut);
                    }
                    if(b>=0) next.push_back(current);
                    previous=current; a=b;
                }
                polygon=std::move(next);
            }
            for(std::size_t t=2;t<polygon.size();++t) {
                const SkyReferenceVertex vertices[]={polygon[0],polygon[t-1],polygon[t]};
                double x[3],y[3]; bool valid=true;
                for(unsigned v=0;v<3;++v) {
                    if(vertices[v].p[3]<=1e-12) { valid=false; break; }
                    x[v]=(vertices[v].p[0]/vertices[v].p[3]+1)*width*.5;
                    y[v]=(1-vertices[v].p[1]/vertices[v].p[3])*height*.5;
                }
                if(!valid) continue;
                const double det=(y[1]-y[2])*(x[0]-x[2])+(x[2]-x[1])*(y[0]-y[2]);
                if(std::fabs(det)<1e-10) continue;
                for(auto& probe:probes) {
                    const double px=probe.x+.5,py=probe.y+.5;
                    double w[3]; w[0]=((y[1]-y[2])*(px-x[2])+(x[2]-x[1])*(py-y[2]))/det;
                    w[1]=((y[2]-y[0])*(px-x[2])+(x[0]-x[2])*(py-y[2]))/det; w[2]=1-w[0]-w[1];
                    if(w[0]<0 || w[1]<0 || w[2]<0) continue;
                    double reciprocal=0,u=0,v=0,z=0;
                    for(unsigned j=0;j<3;++j) {
                        const double weight=w[j]/vertices[j].p[3]; reciprocal+=weight;
                        u+=weight*vertices[j].u; v+=weight*vertices[j].v; z+=weight*vertices[j].p[2];
                    }
                    probe.expected={u/reciprocal,v/reciprocal,.5*z+.5,1};
                    probe.edge=std::min(w[0],std::min(w[1],w[2]))<1e-5;
                }
            }
        }
    }
    unsigned covered=0;
    for(const auto& p:probes) covered+=!p.edge && p.expected[3]>0;
    require(covered>=10,"captured sky has enough independently covered probes");
    const char* shader=R"(
cbuffer Matrices:register(b0) { row_major float4x4 modelView; row_major float4x4 projection; float skipDepth; };
struct V { float3 p:POSITION; float2 uv:TEXCOORD0; };
struct P { float4 p:SV_Position; float2 uv:TEXCOORD0; };
P vs(V i) { P o; o.p=mul(projection,mul(modelView,float4(i.p,1))); if(skipDepth==0) o.p.z=.5*o.p.z+.5*o.p.w; o.uv=i.uv; return o; }
float4 ps(P i):SV_Target { return float4(i.uv,i.p.z,1); }
)";
    auto vs=compile(shader,"vs","vs_5_0"),ps=compile(shader,"ps","ps_5_0");
    D3D12_ROOT_PARAMETER param={}; param.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    param.Constants.Num32BitValues=33; param.ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC rd={}; rd.NumParameters=1; rd.pParameters=&param;
    rd.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    Com<ID3DBlob> blob,error; require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"replay root serialize");
    Com<ID3D12RootSignature> root;
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"replay root");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
    pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
    pd.InputLayout={layout,2}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
    pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable=TRUE; pd.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; pd.NumRenderTargets=1; pd.RTVFormats[0]=DXGI_FORMAT_R32G32B32A32_FLOAT;
    Com<ID3D12PipelineState> pso; require(SUCCEEDED(device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pso))),"replay PSO");
    for(unsigned mode=0;mode<3;++mode) {
        Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
        require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),"replay allocator");
        require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pso.Get(),IID_PPV_ARGS(&list))),"replay list");
        std::vector<Com<ID3D12Resource>> resources;
        const auto upload=[&](const void* data,UINT bytes) {
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
            desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Com<ID3D12Resource> buffer;
            require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer))),"replay upload");
            void* mapped=nullptr; D3D12_RANGE noRead={0,0}; require(SUCCEEDED(buffer->Map(0,&noRead,&mapped)),"replay upload map");
            std::memcpy(mapped,data,bytes); D3D12_RANGE written={0,bytes}; buffer->Unmap(0,&written);
            resources.push_back(buffer); return buffer;
        };
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC td={}; td.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; td.Width=width; td.Height=height;
        td.DepthOrArraySize=td.MipLevels=1; td.Format=pd.RTVFormats[0]; td.SampleDesc.Count=1; td.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        Com<ID3D12Resource> target;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&td,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target))),"replay target");
        D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=1;
        Com<ID3D12DescriptorHeap> rtv; require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&rtv))),"replay RTV");
        const auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,handle);
        const float clear[4]={}; list->ClearRenderTargetView(handle,clear,0,nullptr); list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        list->SetGraphicsRootSignature(root.Get());
        std::array<float,33> constants={};
        for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) {
            constants[r*4+c]=fixture.sample.modelView[mode==1 ? r*4+c : c*4+r];
            constants[16+r*4+c]=fixture.sample.projection[c*4+r];
        }
        constants[32]=mode==2?1.f:0.f; list->SetGraphicsRoot32BitConstants(0,33,constants.data(),0);
        D3D12_VIEWPORT vp={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&vp); list->RSSetScissorRects(1,&scissor); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        for(const auto& segment:fixture.dome) {
            const UINT vbBytes=static_cast<UINT>(segment.vertices.size()*sizeof(SkyVertex)),ibBytes=static_cast<UINT>(segment.indices.size()*4);
            auto vb=upload(segment.vertices.data(),vbBytes),ib=upload(segment.indices.data(),ibBytes);
            D3D12_VERTEX_BUFFER_VIEW view={vb->GetGPUVirtualAddress(),vbBytes,sizeof(SkyVertex)};
            D3D12_INDEX_BUFFER_VIEW index={ib->GetGPUVirtualAddress(),ibBytes,DXGI_FORMAT_R32_UINT};
            list->IASetVertexBuffers(0,1,&view); list->IASetIndexBuffer(&index);
            list->DrawIndexedInstanced(static_cast<UINT>(segment.indices.size()),1,0,0,0);
        }
        transition(list.Get(),target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        Readback read; read.create(device,target.Get()); read.copy(list.Get(),target.Get());
        require(SUCCEEDED(list->Close()),"replay close");
        Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"replay fence");
        HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"replay event");
        ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"replay signal");
        require(WaitForSingleObject(event,5000)==WAIT_OBJECT_0 && fence->GetCompletedValue()==1,"replay retirement"); CloseHandle(event);
        unsigned checked=0,mismatches=0;
        for(const auto& probe:probes) if(!probe.edge) {
            const auto actual=read.pixel<std::array<float,4>>(probe.x,probe.y); bool mismatch=false;
            for(unsigned c=0;c<4;++c) mismatch|=!std::isfinite(actual[c]) || std::fabs(actual[c]-probe.expected[c])>(c<2?.002:1e-6);
            ++checked; mismatches+=mismatch;
        }
        std::cout<<"  Sky replay mode="<<mode<<" frame="<<fixture.sample.frame<<" probes="<<checked<<" covered="<<covered<<" mismatches="<<mismatches<<std::endl;
        require(mode==0 ? mismatches==0 : mismatches>=10,"captured dome CPU/GPU comparison and negative controls");
    }
    std::cout<<"[PASS] Captured sky replay: actual dome/model-view/projection, clipped CPU UV/depth reference, transpose/depth negative controls"<<std::endl;
}
}
