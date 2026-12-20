// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_upload_test.h"
#include "../firedodo_native_cloud_shaders.h"
namespace firedodo_native_test
{
inline std::array<float,4> skySampleReference(const SkyTextureSnapshot& s,float u,float v,float lod)
{
    const auto fetch=[&](unsigned level,int x,int y) {
        const auto& m=s.mips[level];
        const auto address=[](int p,int n,SkyTextureWrap wrap) {
            return wrap==SkyTextureWrap::Repeat ? (p%n+n)%n : std::max(0,std::min(n-1,p));
        };
        x=address(x,static_cast<int>(m.width),s.u); y=address(y,static_cast<int>(m.height),s.v);
        std::array<float,4> value={};
        const auto at=(std::size_t(y)*m.width+static_cast<unsigned>(x))*4;
        for(unsigned c=0;c<4;++c) {
            if(s.format==SkyTextureFormat::LinearRGBA32F) std::memcpy(&value[c],m.bytes.data()+(at+c)*4,4);
            else {
                value[c]=m.bytes[at+c]/255.f;
                if(c<3 && s.format==SkyTextureFormat::SRGBA8)
                    value[c]=value[c]<=.04045f ? value[c]/12.92f : std::pow((value[c]+.055f)/1.055f,2.4f);
            }
        }
        return value;
    };
    const auto levelSample=[&](unsigned level) {
        const auto& m=s.mips[level];
        if(s.filter==SkyTextureFilter::Point) return fetch(level,static_cast<int>(std::floor(u*m.width)),static_cast<int>(std::floor(v*m.height)));
        const float x=u*m.width-.5f,y=v*m.height-.5f;
        const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
        const float fx=x-ix,fy=y-iy;
        auto a=fetch(level,ix,iy),b=fetch(level,ix+1,iy),c=fetch(level,ix,iy+1),d=fetch(level,ix+1,iy+1);
        for(unsigned k=0;k<4;++k) a[k]=(a[k]*(1-fx)+b[k]*fx)*(1-fy)+(c[k]*(1-fx)+d[k]*fx)*fy;
        return a;
    };
    lod=s.filter==SkyTextureFilter::Trilinear ? std::max(0.f,std::min(static_cast<float>(s.mips.size()-1),lod)) : 0.f;
    const auto lo=static_cast<unsigned>(std::floor(lod)),hi=std::min(lo+1,static_cast<unsigned>(s.mips.size()-1));
    auto a=levelSample(lo),b=levelSample(hi); const float fraction=lod-lo;
    for(unsigned c=0;c<4;++c) a[c]=a[c]*(1-fraction)+b[c]*fraction;
    return a;
}
// Independent scalar cloud reference for a fixed set of post-vertex varyings.
inline std::array<float,4> cloudSampleReference(const SkyTextureSnapshot& current,const SkyTextureSnapshot& next,
    float u,float v,float lod,float blend)
{
    const auto noise=[&](float x,float y) {
        return skySampleReference(current,x,y,lod)[0]*(1-blend)+skySampleReference(next,x,y,lod)[0]*blend;
    };
    const float u2=u+.0125f,v2=v+.025f,u3=u*16,v3=v*16,u4=u2*16,v4=v2*16;
    const double dx=noise(u/8,v/8)*.075,dy=noise((u3+u)/16,(v3+v)/16)*.075;
    const double dz=noise((u+u3)/4,(v+v3)/4)*.075,dw=noise((u4+u2)/8,(v4+v2)/8)*.075;
    const double dv=std::min(1.0,(2*dx+2*dy+dz+dw)*4);
    const double density=.2*(1-dv*dv);
    const double visible=noise(u+.125f+static_cast<float>(dx*.2),v-.25f+static_cast<float>(dy*.2))-.5
        +(noise(u3-.375f,v3+.5f)-.5)*.3;
    const double a=std::min(1.0,std::max(0.0,visible+density)*6);
    const double shadow=std::min(1.0,std::max(0.0,noise(u2+.125f,v2-.25f)-.5+density)*1.5);
    const double sunlight[3]={1.1,.4,-.1},ambient[3]={.1,.2,.3}; std::array<float,4> result={};
    for(unsigned c=0;c<3;++c) result[c]=static_cast<float>(2*std::clamp(sunlight[c]*(1-shadow)*(1-shadow)+ambient[c],0.0,1.0));
    result[3]=static_cast<float>(std::clamp((2*a*a-a*a*a*a)*.65,0.0,1.0)); return result;
}
inline void testSkySampling(ID3D12Device* device,ID3D12CommandQueue* queue,const SkyTextureSnapshot& source,unsigned fault=0,
    const SkyTextureSnapshot* next=nullptr,float blend=0)
{
    SkyTextureUpload upload; require(SUCCEEDED(upload.create(device,source)),"sampling upload");
    SkyTextureUpload nextUpload;
    if(next) require(SUCCEEDED(nextUpload.create(device,*next)),"second cloud sampling upload");
    const char* hlsl=R"(
Texture2D<float4> tex:register(t0); SamplerState samp:register(s0);
RWStructuredBuffer<float4> output:register(u0);
cbuffer Probe:register(b0) { float2 uv; float lod; uint index; };
[numthreads(1,1,1)] void cs() { output[index]=tex.SampleLevel(samp,uv,lod); }
)";
    std::string cloudCode;
    if(next) cloudCode=std::string(cloudArithmeticHlsl)+cloudSampledHlsl+R"(
RWStructuredBuffer<float4> output:register(u0);
cbuffer Probe:register(b0) { float2 uv; float lod; uint index; };
[numthreads(1,1,1)] void cs() {
    float2 uv2=uv+float2(0.0125,0.025);
    output[index]=cloudSampledFragment(uv,uv2,uv*16,uv2*16,
        float3(.125,-.25,.6),float3(-.375,.5,.3),1,.1,)"+std::to_string(blend)+R"(,
        .2,.65,float3(1.1,.4,-.1),float3(.1,.2,.3),lod);
})";
    auto shader=compile(next?cloudCode.c_str():hlsl,"cs","cs_5_0");
    D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,next?2u:1u,0,0,0};
    D3D12_ROOT_PARAMETER params[3]={};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[0].DescriptorTable={1,&range};
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[2].Constants.Num32BitValues=4;
    D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=upload.sampler.Filter;
    sampler.AddressU=upload.sampler.AddressU; sampler.AddressV=upload.sampler.AddressV; sampler.AddressW=upload.sampler.AddressW;
    sampler.MaxAnisotropy=1; sampler.ComparisonFunc=upload.sampler.ComparisonFunc;
    sampler.MinLOD=upload.sampler.MinLOD; sampler.MaxLOD=upload.sampler.MaxLOD;
    if(fault==1) sampler.AddressU=sampler.AddressU==D3D12_TEXTURE_ADDRESS_MODE_WRAP ? D3D12_TEXTURE_ADDRESS_MODE_CLAMP : D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    if(fault==2) sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
    if(fault==3) sampler.MaxLOD=0;
    D3D12_STATIC_SAMPLER_DESC samplers[2]={sampler,sampler};
    if(next) {
        samplers[1].ShaderRegister=1; samplers[1].Filter=nextUpload.sampler.Filter;
        samplers[1].AddressU=nextUpload.sampler.AddressU; samplers[1].AddressV=nextUpload.sampler.AddressV;
        samplers[1].MinLOD=nextUpload.sampler.MinLOD; samplers[1].MaxLOD=nextUpload.sampler.MaxLOD;
    }
    D3D12_ROOT_SIGNATURE_DESC rootDesc={3,params,next?2u:1u,samplers,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"sampling root serialize");
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"sampling root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get(); pd.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
    Com<ID3D12PipelineState> pso; require(SUCCEEDED(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pso))),"sampling PSO");
    D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors=next?2u:1u; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Com<ID3D12DescriptorHeap> descriptors; require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors))),"sampling heap");
    device->CreateShaderResourceView(upload.texture.Get(),&upload.srv,descriptors->GetCPUDescriptorHandleForHeapStart());
    if(next) {
        auto handle=descriptors->GetCPUDescriptorHandleForHeapStart();
        handle.ptr+=device->GetDescriptorHandleIncrementSize(hd.Type);
        device->CreateShaderResourceView(nextUpload.texture.Get(),&nextUpload.srv,handle);
    }
    const std::array<std::array<float,3>,8> probes={{{.125f,.375f,0},{.5f,.5f,.5f},{-.25f,1.25f,0},{1.25f,-.25f,1.5f},
        {.375f,.625f,99},{.375f,.625f,-3},{0,1,.75f},{.75f,.25f,1}}};
    D3D12_RESOURCE_DESC bd={}; bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width=probes.size()*16;
    bd.Height=bd.DepthOrArraySize=bd.MipLevels=1; bd.SampleDesc.Count=1; bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; bd.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    Com<ID3D12Resource> output,readback;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&output))),"sampling output");
    heap.Type=D3D12_HEAP_TYPE_READBACK; bd.Flags=D3D12_RESOURCE_FLAG_NONE;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))),"sampling readback");
    Com<ID3D12CommandAllocator> alloc; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc))),"sampling allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),pso.Get(),IID_PPV_ARGS(&list))),"sampling list");
    require(upload.record(list.Get()),"sampling copies");
    if(next) require(nextUpload.record(list.Get()),"second cloud sampling copies");
    ID3D12DescriptorHeap* heaps[]={descriptors.Get()}; list->SetDescriptorHeaps(1,heaps);
    list->SetComputeRootSignature(root.Get()); list->SetComputeRootDescriptorTable(0,descriptors->GetGPUDescriptorHandleForHeapStart());
    list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress());
    for(unsigned i=0;i<probes.size();++i) {
        struct Constants { float u,v,lod; unsigned index; } constants={probes[i][0],probes[i][1],probes[i][2],i};
        list->SetComputeRoot32BitConstants(2,4,&constants,0); list->Dispatch(1,1,1);
    }
    transition(list.Get(),output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(readback.Get(),output.Get()); require(SUCCEEDED(list->Close()),"sampling close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"sampling fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"sampling event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"sampling signal");
    require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"sampling wait"); CloseHandle(event);
    void* mapped=nullptr; D3D12_RANGE readRange={0,static_cast<SIZE_T>(bd.Width)};
    require(SUCCEEDED(readback->Map(0,&readRange,&mapped)),"sampling map");
    unsigned mismatches=0;
    for(unsigned i=0;i<probes.size();++i) {
        const auto expected=next ? cloudSampleReference(source,*next,probes[i][0],probes[i][1],probes[i][2],blend)
            : skySampleReference(source,probes[i][0],probes[i][1],probes[i][2]);
        const auto* actual=static_cast<const float*>(mapped)+i*4;
        for(unsigned c=0;c<4;++c) if(!std::isfinite(actual[c]) || std::abs(actual[c]-expected[c])>=.003f) ++mismatches;
    }
    D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
    require(fault ? mismatches>0 : mismatches==0,"sampling CPU oracle detects wrong wrap/filter/LOD and accepts correct state");
}
inline void runSkySampling(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    for(unsigned format=0;format<3;++format) for(unsigned filter=0;filter<3;++filter) for(unsigned wrap=0;wrap<4;++wrap) {
        SkyTextureSnapshot s; s.resource=1; s.revision=1; s.format=static_cast<SkyTextureFormat>(format);
        s.filter=static_cast<SkyTextureFilter>(filter); s.u=static_cast<SkyTextureWrap>(wrap&1); s.v=static_cast<SkyTextureWrap>(wrap>>1); s.lastMip=1;
        for(unsigned level=0;level<2;++level) {
            SkyTextureMip mip; mip.width=4u>>level; mip.height=8u>>level; mip.bytes.resize(mip.width*mip.height*(format==2?16u:4u));
            for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x) for(unsigned c=0;c<4;++c) {
                const auto at=(y*mip.width+x)*4+c;
                const unsigned value=16+x*27+y*11+c*19+level*43;
                if(format==2) { const float f=static_cast<float>(value)/32.f; std::memcpy(mip.bytes.data()+at*4,&f,4); }
                else mip.bytes[at]=static_cast<std::uint8_t>(value);
            }
            s.mips.push_back(std::move(mip));
        }
        testSkySampling(device,queue,s);
        if(format==0 && filter==2 && wrap==0) {
            auto next=s; next.filter=SkyTextureFilter::Linear; next.u=SkyTextureWrap::Repeat;
            for(auto& m:next.mips) for(auto& byte:m.bytes) byte=static_cast<std::uint8_t>(255-byte);
            for(float blend:{0.f,.35f,1.f}) testSkySampling(device,queue,s,0,&next,blend);
            std::cout<<"[PASS] Native sampled cloud fragment: two textures/samplers, UV disturbance/offsets, blend endpoints/interior, 24 CPU probes"<<std::endl;
        }
        if(filter==2 && wrap==0) for(unsigned fault=1;fault<=3;++fault) testSkySampling(device,queue,s,fault);
    }
    std::cout<<"[PASS] Native sky shader sampling: 36 format/filter/wrap cases, 288 CPU-reference probes, 9 negative controls"<<std::endl;
}
}
