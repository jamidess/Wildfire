// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_scene_test.h"
#include "../firedodo_native_sky_upload.h"
#include "../firedodo_native_terrain_resources.h"
#include "../firedodo_water_wave_probe.h"

namespace firedodo_native_test
{
// The scalar oracle folds normalized UVs into [0,1] before filtering. It does
// not use the native sampler mapping or its texel-address implementation.
inline float mirrorCoordinateReference(float coordinate)
{
    const float period=coordinate-2.f*std::floor(coordinate/2.f);
    return period<=1.f ? period : 2.f-period;
}
inline std::array<float,4> mirrorSampleReference(const SkyTextureSnapshot& texture,float u,float v)
{
    const auto fold=[](float coordinate,SkyTextureWrap wrap)
    {
        if(wrap==SkyTextureWrap::Mirror) return mirrorCoordinateReference(coordinate);
        if(wrap==SkyTextureWrap::Repeat) return coordinate-std::floor(coordinate);
        return std::clamp(coordinate,0.f,1.f);
    };
    const bool reversedU=texture.u==SkyTextureWrap::Mirror && u-2.f*std::floor(u/2.f)>1.f;
    const bool reversedV=texture.v==SkyTextureWrap::Mirror && v-2.f*std::floor(v/2.f)>1.f;
    u=fold(u,texture.u); v=fold(v,texture.v);
    const auto& mip=texture.mips[0];
    const auto fetch=[&](int x,int y)
    {
        const auto address=[](int at,int size,SkyTextureWrap wrap)
        {
            return wrap==SkyTextureWrap::Repeat ? (at%size+size)%size : std::clamp(at,0,size-1);
        };
        x=address(x,static_cast<int>(mip.width),texture.u);
        y=address(y,static_cast<int>(mip.height),texture.v);
        const auto pixel=(static_cast<std::size_t>(y)*mip.width+x)*4;
        std::array<float,4> result{};
        for(unsigned c=0;c<4;++c)
        {
            if(texture.format==SkyTextureFormat::LinearRGBA32F)
                std::memcpy(&result[c],mip.bytes.data()+(pixel+c)*4,4);
            else result[c]=mip.bytes[pixel+c]/255.f;
        }
        return result;
    };
    if(texture.filter==SkyTextureFilter::Point)
    {
        // At an exact texel boundary the mirrored interval is traversed
        // backwards, so its half-open endpoint belongs to the previous texel.
        const auto index=[](float pixel,bool reversed)
        {
            return static_cast<int>(reversed ? std::ceil(pixel)-1.f : std::floor(pixel));
        };
        return fetch(index(u*mip.width,reversedU),index(v*mip.height,reversedV));
    }
    const float x=u*mip.width-.5f,y=v*mip.height-.5f;
    const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
    const float fx=x-ix,fy=y-iy;
    auto a=fetch(ix,iy),b=fetch(ix+1,iy),c=fetch(ix,iy+1),d=fetch(ix+1,iy+1);
    for(unsigned channel=0;channel<4;++channel)
        a[channel]=(a[channel]*(1-fx)+b[channel]*fx)*(1-fy)
            +(c[channel]*(1-fx)+d[channel]*fx)*fy;
    return a;
}

inline void testMirrorSampling(ID3D12Device* device,ID3D12CommandQueue* queue,
    const SkyTextureSnapshot& source,unsigned substitutedAxis=0,
    D3D12_TEXTURE_ADDRESS_MODE substitute=D3D12_TEXTURE_ADDRESS_MODE_CLAMP)
{
    SkyTextureUpload upload;
    require(SUCCEEDED(upload.create(device,source)),"mirrored LUT texture upload");
    require((source.u!=SkyTextureWrap::Mirror || upload.sampler.AddressU==D3D12_TEXTURE_ADDRESS_MODE_MIRROR)
        && (source.v!=SkyTextureWrap::Mirror || upload.sampler.AddressV==D3D12_TEXTURE_ADDRESS_MODE_MIRROR),
        "owned mirrored sampler maps each axis to D3D12 MIRROR");
    const char* hlsl=R"(
Texture2D<float4> tex:register(t0); SamplerState samp:register(s0);
RWStructuredBuffer<float4> output:register(u0);
cbuffer Probe:register(b0) { float2 uv; uint index; };
[numthreads(1,1,1)] void cs() { output[index]=tex.SampleLevel(samp,uv,0); }
)";
    auto shader=compile(hlsl,"cs","cs_5_0");
    D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
    D3D12_ROOT_PARAMETER params[3]={};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[0].DescriptorTable={1,&range};
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; params[2].Constants.Num32BitValues=3;
    D3D12_STATIC_SAMPLER_DESC sampler={}; sampler.Filter=upload.sampler.Filter;
    sampler.AddressU=upload.sampler.AddressU; sampler.AddressV=upload.sampler.AddressV;
    sampler.AddressW=upload.sampler.AddressW; sampler.MaxAnisotropy=1;
    sampler.ComparisonFunc=upload.sampler.ComparisonFunc; sampler.MinLOD=0; sampler.MaxLOD=0;
    if(substitutedAxis==1) sampler.AddressU=substitute;
    if(substitutedAxis==2) sampler.AddressV=substitute;
    D3D12_ROOT_SIGNATURE_DESC rootDesc={3,params,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"mirrored LUT root serialization");
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"mirrored LUT root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get(); pd.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
    Com<ID3D12PipelineState> pso;
    require(SUCCEEDED(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pso))),"mirrored LUT sampling PSO");
    D3D12_DESCRIPTOR_HEAP_DESC hd={}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors=1; hd.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    Com<ID3D12DescriptorHeap> descriptors;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors))),"mirrored LUT descriptor heap");
    device->CreateShaderResourceView(upload.texture.Get(),&upload.srv,descriptors->GetCPUDescriptorHandleForHeapStart());
    // Include both sides of integer mirror seams, multiple periods, exact
    // seams, asymmetric interior UVs, and U/V-only out-of-range probes.
    const std::array<std::array<float,2>,32> probes={{{.125f,.375f},{.33f,.72f},{-.25f,.35f},{1.25f,.35f},
        {-.75f,.65f},{1.75f,.65f},{-1.25f,.25f},{2.25f,.25f},{-2.75f,.55f},{3.75f,.55f},
        {.35f,-.25f},{.35f,1.25f},{.65f,-1.25f},{.65f,2.25f},{-.99f,.41f},{-1.01f,.41f},
        {.99f,.41f},{1.01f,.41f},{1.99f,.41f},{2.01f,.41f},{.41f,-.99f},{.41f,-1.01f},
        {.41f,.99f},{.41f,1.01f},{.41f,1.99f},{.41f,2.01f},{0,1},{1,0},{-1,2},{2,-1},
        {-1.37f,2.63f},{2.63f,-1.37f}}};
    D3D12_RESOURCE_DESC bd={}; bd.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width=probes.size()*16;
    bd.Height=bd.DepthOrArraySize=bd.MipLevels=1; bd.SampleDesc.Count=1; bd.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    bd.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    Com<ID3D12Resource> output,readback;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
        nullptr,IID_PPV_ARGS(&output))),"mirrored LUT output");
    heap.Type=D3D12_HEAP_TYPE_READBACK; bd.Flags=D3D12_RESOURCE_FLAG_NONE;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&bd,D3D12_RESOURCE_STATE_COPY_DEST,
        nullptr,IID_PPV_ARGS(&readback))),"mirrored LUT readback");
    Com<ID3D12CommandAllocator> alloc; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc))),"mirrored LUT allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),pso.Get(),IID_PPV_ARGS(&list))),"mirrored LUT list");
    require(upload.record(list.Get()),"mirrored LUT copies");
    ID3D12DescriptorHeap* heaps[]={descriptors.Get()}; list->SetDescriptorHeaps(1,heaps);
    list->SetComputeRootSignature(root.Get()); list->SetComputeRootDescriptorTable(0,descriptors->GetGPUDescriptorHandleForHeapStart());
    list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress());
    for(unsigned index=0;index<probes.size();++index)
    {
        struct Constants { float u,v; unsigned index; } constants={probes[index][0],probes[index][1],index};
        list->SetComputeRoot32BitConstants(2,3,&constants,0); list->Dispatch(1,1,1);
    }
    transition(list.Get(),output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(readback.Get(),output.Get()); require(SUCCEEDED(list->Close()),"mirrored LUT list close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"mirrored LUT fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"mirrored LUT event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"mirrored LUT signal");
    require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"mirrored LUT wait"); CloseHandle(event);
    void* mapped=nullptr; D3D12_RANGE readRange={0,static_cast<SIZE_T>(bd.Width)};
    require(SUCCEEDED(readback->Map(0,&readRange,&mapped)),"mirrored LUT map");
    unsigned mismatches=0;
    for(unsigned index=0;index<probes.size();++index)
    {
        const auto expected=mirrorSampleReference(source,probes[index][0],probes[index][1]);
        if(source.filter==SkyTextureFilter::Point && !substitutedAxis)
        {
            WaterPointSample water;
            require(sampleWaterPoint(source,probes[index],water),"mirrored water point control accepts owned sampler");
            for(unsigned c=0;c<3;++c)
                require(std::abs(water.wave[c]-(expected[c]*2-1))<.00001f,
                    "mirrored water CPU point control matches independent UV oracle and GPU probes");
        }
        const auto* actual=static_cast<const float*>(mapped)+index*4;
        for(unsigned c=0;c<4;++c)
            if(!std::isfinite(actual[c]) || std::abs(actual[c]-expected[c])>=.003f)
            {
                if(!substitutedAxis && !mismatches)
                    std::cerr<<"Mirror mismatch: format="<<static_cast<unsigned>(source.format)
                        <<" filter="<<static_cast<unsigned>(source.filter)
                        <<" wraps="<<static_cast<unsigned>(source.u)<<","<<static_cast<unsigned>(source.v)
                        <<" UV="<<probes[index][0]<<","<<probes[index][1]
                        <<" channel="<<c<<" actual="<<actual[c]<<" expected="<<expected[c]<<std::endl;
                ++mismatches;
            }
    }
    D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
    require(substitutedAxis ? mismatches>0 : mismatches==0,
        "mirrored GPU samples match scalar UV oracle and reject Clamp/Repeat substitutions");
}

inline void runMirrorSampling(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    static_assert(static_cast<unsigned>(SkyTextureWrap::Mirror)==2,"mirror preserves existing portable wrap values");
    for(unsigned format=0;format<2;++format) for(unsigned filter=0;filter<2;++filter)
    {
        SkyTextureSnapshot texture; texture.resource=1601;
        texture.format=format ? SkyTextureFormat::LinearRGBA32F : SkyTextureFormat::LinearRGBA8;
        texture.filter=filter ? SkyTextureFilter::Linear : SkyTextureFilter::Point;
        texture.u=texture.v=SkyTextureWrap::Mirror;
        SkyTextureMip mip; mip.width=mip.height=4; mip.bytes.resize(4*4*(format ? 16u : 4u));
        for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x) for(unsigned c=0;c<4;++c)
        {
            const auto at=(y*4+x)*4+c;
            if(format)
            {
                const float value=.05f+.13f*x+.037f*y+.019f*c;
                std::memcpy(mip.bytes.data()+at*4,&value,4);
            }
            else mip.bytes[at]=static_cast<std::uint8_t>(13+x*31+y*11+c*7);
        }
        texture.mips.push_back(std::move(mip)); texture.revision=skyTextureContentRevision(texture);
        require(texture.validate()==SkyTextureCheck::Ready,"portable mirrored LUT accepted");
        if(texture.filter==SkyTextureFilter::Point)
        {
            const std::array<std::array<float,2>,4> pointUvs={{{-.25f,.35f},{1.25f,.35f},{-.26f,.35f},{1.26f,.35f}}};
            const unsigned texelX[4]={0,2,1,2};
            for(unsigned index=0;index<pointUvs.size();++index)
            {
                WaterPointSample water;
                require(sampleWaterPoint(texture,pointUvs[index],water)
                    && water.texel[0]==texelX[index] && water.texel[1]==1,
                    "mirrored water point half-open negative/descending boundaries and nearby UVs");
            }
        }
        TerrainTexture terrain; terrain.resource=texture.resource;
        terrain.format=static_cast<TerrainTextureFormat>(texture.format);
        terrain.filter=static_cast<TerrainTextureFilter>(texture.filter);
        terrain.u=terrain.v=TerrainTextureWrap::Mirror;
        terrain.mips.push_back({4,4,texture.mips[0].bytes});
        terrain.revision=terrainTextureContentRevision(terrain);
        TerrainTextureUpload terrainUpload;
        require(terrain.validate()==TerrainCheck::Ready && SUCCEEDED(terrainUpload.create(device,terrain))
            && terrainUpload.sampler.AddressU==D3D12_TEXTURE_ADDRESS_MODE_MIRROR
            && terrainUpload.sampler.AddressV==D3D12_TEXTURE_ADDRESS_MODE_MIRROR,
            "owned mirrored terrain texture maps both axes to D3D12 MIRROR");
        auto clamp=texture; clamp.u=SkyTextureWrap::Clamp;
        require(skyTextureContentRevision(clamp)!=texture.revision,"mirror state changes content revision");
        auto invalid=texture; invalid.v=static_cast<SkyTextureWrap>(3);
        require(invalid.validate()==SkyTextureCheck::Unsupported,"unknown wrap after Mirror rejected");
        testMirrorSampling(device,queue,texture);
        for(unsigned axis=1;axis<=2;++axis)
            for(auto wrong:{D3D12_TEXTURE_ADDRESS_MODE_CLAMP,D3D12_TEXTURE_ADDRESS_MODE_WRAP})
                testMirrorSampling(device,queue,texture,axis,wrong);
        auto mixed=texture; mixed.v=SkyTextureWrap::Clamp; mixed.revision=skyTextureContentRevision(mixed);
        testMirrorSampling(device,queue,mixed);
        mixed=texture; mixed.u=SkyTextureWrap::Repeat; mixed.revision=skyTextureContentRevision(mixed);
        testMirrorSampling(device,queue,mixed);
    }
    std::cout<<"[PASS] Native mirrored LUT sampling: RGBA8/RGBA32F, Point/Linear, 12 wrap cases, 384 scalar UV probes, 16 Clamp/Repeat negative controls"<<std::endl;
    std::cout<<"[PASS] Mirrored water CPU point control: 192 independent UV/wave probes, eight exact boundary/nearby texel assertions"<<std::endl;
}
}
