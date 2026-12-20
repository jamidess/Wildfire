// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_cloud_shaders.h"
namespace firedodo_native_test
{
inline void runCloudArithmetic(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // Inputs represent post-interpolation/post-sampling values. This fixture
    // deliberately isolates fragment arithmetic, not texture/vertex parity.
    struct Input { float noise[4],visibleShadow[4],density[4],sun[4],ambient[4]; };
    std::vector<Input> inputs;
    for(unsigned i=0;i<32;++i) {
        Input p={}; p.noise[0]=.1f; p.noise[1]=.2f; p.noise[2]=.3f; p.noise[3]=.4f;
        p.visibleShadow[0]=static_cast<float>(i%4)*.25f;
        p.visibleShadow[1]=.7f; p.visibleShadow[2]=static_cast<float>((i/4)%4)*.25f;
        p.visibleShadow[3]=i%2 ? .15f : 0.f; // variance
        p.density[0]=.2f; p.density[1]=.6f; p.density[2]=.3f; p.density[3]=i%3 ? .65f : 0.f;
        p.sun[0]=1.1f; p.sun[1]=.4f; p.sun[2]=-.1f; p.sun[3]=i==0 ? 0.f : i==1 ? .0009f : i==2 ? .001f : 1.f;
        p.ambient[0]=.1f; p.ambient[1]=.2f; p.ambient[2]=.3f;
        inputs.push_back(p);
    }
    const std::string shader=std::string(cloudArithmeticHlsl)+R"(
cbuffer Inputs:register(b0) { float4 noise; float4 visibleShadow; float4 density; float4 sun; float4 ambient; uint index; };
RWStructuredBuffer<float4> result:register(u0);
[numthreads(1,1,1)] void cs() {
    if(cloudFragmentDiscard(sun.w)) { result[index]=float4(-7,-7,-7,-7); return; }
    result[index]=cloudFragmentColor(visibleShadow.xy,visibleShadow.z,
        cloudDisturbance(noise,visibleShadow.w,sun.w),density.x,density.y,density.z,density.w,sun.xyz,ambient.xyz);
})";
    auto code=compile(shader.c_str(),"cs","cs_5_0");
    D3D12_ROOT_PARAMETER parameters[2]={}; parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues=21; parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC rd={2,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"cloud arithmetic root serialize");
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"cloud arithmetic root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get(); pd.CS={code->GetBufferPointer(),code->GetBufferSize()};
    Com<ID3D12PipelineState> pso; require(SUCCEEDED(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pso))),"cloud arithmetic PSO");
    D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=inputs.size()*16;
    desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; Com<ID3D12Resource> output,readback;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&output))),"cloud arithmetic output");
    heap.Type=D3D12_HEAP_TYPE_READBACK; desc.Flags=D3D12_RESOURCE_FLAG_NONE;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&readback))),"cloud arithmetic readback");
    Com<ID3D12CommandAllocator> alloc; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc))),"cloud arithmetic allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),pso.Get(),IID_PPV_ARGS(&list))),"cloud arithmetic list");
    list->SetComputeRootSignature(root.Get()); list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress());
    for(unsigned i=0;i<inputs.size();++i) {
        list->SetComputeRoot32BitConstants(0,20,&inputs[i],0); list->SetComputeRoot32BitConstant(0,i,20); list->Dispatch(1,1,1);
    }
    transition(list.Get(),output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(readback.Get(),output.Get()); require(SUCCEEDED(list->Close()),"cloud arithmetic close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"cloud arithmetic fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"cloud arithmetic event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"cloud arithmetic signal");
    require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"cloud arithmetic wait"); CloseHandle(event);
    void* mapped=nullptr; D3D12_RANGE range={0,static_cast<SIZE_T>(desc.Width)};
    require(SUCCEEDED(readback->Map(0,&range,&mapped)),"cloud arithmetic map");
    for(unsigned i=0;i<inputs.size();++i) {
        const auto& p=inputs[i]; const auto* actual=static_cast<const float*>(mapped)+i*4;
        std::array<double,4> expected={-7,-7,-7,-7};
        if(p.sun[3]>=.001f) {
            const double disturbance=std::min(1.0,(2*p.noise[0]+2*p.noise[1]+p.noise[2]+p.noise[3])*4.0*p.visibleShadow[3]*(1.0-p.sun[3]/4.0));
            const double density=p.density[0]*(1-disturbance*disturbance);
            const double opacity=std::min(1.0,std::max(0.0,p.visibleShadow[0]-.5+(p.visibleShadow[1]-.5)*p.density[2]+density)*10*p.density[1]);
            expected[3]=std::clamp((2*opacity*opacity-std::pow(opacity,4))*p.density[3],0.0,1.0);
            const double shadow=std::min(1.0,std::max(0.0,p.visibleShadow[2]-.5+density)*2.5*p.density[1]);
            for(unsigned c=0;c<3;++c) expected[c]=2*std::clamp(p.sun[c]*std::pow(1-shadow,2)+p.ambient[c],0.0,1.0);
        }
        for(unsigned c=0;c<4;++c) require(std::isfinite(actual[c]) && std::abs(actual[c]-expected[c])<.00001,"cloud fragment arithmetic CPU reference");
    }
    D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
    std::cout<<"[PASS] Native cloud fragment arithmetic: 32 GPU/CPU cases, variance, opacity, shadow, color clamp, altitude and discard threshold"<<std::endl;
}
}
