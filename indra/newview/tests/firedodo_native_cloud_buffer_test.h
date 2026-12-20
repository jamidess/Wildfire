// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
#include "../firedodo_native_cloud_buffer.h"
#include "../firedodo_native_cloud_raster.h"
#include "../firedodo_native_cloud_pipeline.h"
#include <d3d11shader.h>

namespace firedodo_native_test
{
inline void runCloudPipelineOwner(ID3D12Device* device)
{
    D3D12_STATIC_SAMPLER_DESC samplers[2]={};
    for(unsigned n=0;n<2;++n) {
        auto& s=samplers[n]; s.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=D3D12_TEXTURE_ADDRESS_MODE_WRAP; s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s.MaxAnisotropy=1; s.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; s.MaxLOD=3; s.ShaderRegister=n;
    }
    for(auto layout:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR,CloudTargetLayout::ViewerLDR}) for(bool emissive:{false,true}) {
        CloudGraphicsPipeline owner; CloudPipelineConfig config; config.layout=layout; config.emissive=emissive;
        require(owner.create(nullptr,config,samplers)==E_INVALIDARG && !owner.root() && !owner.pipeline(),"native cloud rejects null device transactionally");
        auto invalid=config; invalid.layout=static_cast<CloudTargetLayout>(99);
        require(owner.create(device,invalid,samplers)==E_INVALIDARG,"native cloud rejects unknown layout");
        invalid=config; invalid.colorOnly=true; invalid.emissive=true;
        require(owner.create(device,invalid,samplers)==E_INVALIDARG,"native cloud rejects contradictory output mode");
        for(unsigned fault=0;fault<4;++fault) {
            D3D12_STATIC_SAMPLER_DESC changed[2]={samplers[0],samplers[1]};
            if(fault==0) changed[1].ShaderRegister=0;
            if(fault==1) changed[0].MaxLOD=std::numeric_limits<float>::quiet_NaN();
            if(fault==2) changed[0].Filter=D3D12_FILTER_ANISOTROPIC;
            if(fault==3) changed[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
            require(owner.create(device,config,changed)==E_INVALIDARG && !owner.root() && !owner.pipeline(),"native cloud rejects unsupported sampler transactionally");
        }
        std::string diagnostic; const auto hr=owner.create(device,config,samplers,&diagnostic);
        if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
        require(SUCCEEDED(hr) && owner.root() && owner.pipeline(),"native cloud owner creates complete pipeline");
        auto* original=owner.pipeline(); auto* root=owner.root();
        require(owner.create(device,config,samplers)==E_UNEXPECTED && owner.pipeline()==original && owner.root()==root,"native cloud immutable owner rejects recreation");
        require(owner.config().targets()==(emissive?4u:3u) && owner.config().format(owner.config().targets())==DXGI_FORMAT_UNKNOWN,"native cloud target bounds");
    }
    std::cout<<"[PASS] Native cloud pipeline owner: six output variants, invalid device/layout/sampler rejection, transactional retry and immutable ownership"<<std::endl;
}
inline void runCloudShaderContract()
{
    for(bool emissive:{false,true}) {
        const auto shader=cloudRasterShader(emissive);
        for(bool pixel:{false,true}) {
            auto code=compile(shader.c_str(),pixel?"ps":"vs",pixel?"ps_5_0":"vs_5_0");
            Com<ID3D11ShaderReflection> reflected;
            require(SUCCEEDED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&reflected))),"native cloud shader reflection");
            auto binding=[&](const char* name,D3D_SHADER_INPUT_TYPE type,UINT slot) {
                D3D11_SHADER_INPUT_BIND_DESC desc={};
                require(SUCCEEDED(reflected->GetResourceBindingDescByName(name,&desc)) && desc.Type==type && desc.BindPoint==slot && desc.BindCount==1,"native cloud resource binding contract");
            };
            binding("CloudParameters",D3D_SIT_CBUFFER,2);
            auto* constants=reflected->GetConstantBufferByName("CloudParameters");
            D3D11_SHADER_BUFFER_DESC buffer={}; require(SUCCEEDED(constants->GetDesc(&buffer)) && buffer.Size==sizeof(CloudConstants),"native cloud CPU/HLSL constant size");
            auto* fields=constants->GetVariableByName("cloudFields"); D3D11_SHADER_VARIABLE_DESC variable={}; D3D11_SHADER_TYPE_DESC type={};
            require(SUCCEEDED(fields->GetDesc(&variable)) && variable.StartOffset==0 && variable.Size==sizeof(CloudConstants),"native cloud field array offset/size");
            require(SUCCEEDED(fields->GetType()->GetDesc(&type)) && type.Type==D3D_SVT_FLOAT && type.Rows==1 && type.Columns==4 && type.Elements==19,"native cloud float4 packing");
            if(pixel) {
                binding("cloudCurrent",D3D_SIT_TEXTURE,0); binding("cloudNext",D3D_SIT_TEXTURE,1);
                binding("cloudCurrentSampler",D3D_SIT_SAMPLER,0); binding("cloudNextSampler",D3D_SIT_SAMPLER,1);
                D3D11_SHADER_DESC desc={}; require(SUCCEEDED(reflected->GetDesc(&desc)) && desc.OutputParameters==4,"native cloud deferred output count");
                for(UINT n=0;n<4;++n) { D3D11_SIGNATURE_PARAMETER_DESC output={};
                    require(SUCCEEDED(reflected->GetOutputParameterDesc(n,&output)) && output.SystemValueType==D3D_NAME_TARGET && output.SemanticIndex==n && output.Mask==15,"native cloud deferred output routing ABI"); }
            } else {
                binding("Matrices",D3D_SIT_CBUFFER,0);
                auto* transform=reflected->GetConstantBufferByName("Matrices")->GetVariableByName("transform");
                require(SUCCEEDED(transform->GetType()->GetDesc(&type)) && type.Class==D3D_SVC_MATRIX_ROWS && type.Rows==4 && type.Columns==4,"native cloud row-major transform ABI");
            }
        }
    }
    std::cout<<"[PASS] Native cloud raster shader ABI: both deferred variants, b0/b2, 304-byte float4 packet, t0/t1/s0/s1 and four MRT outputs"<<std::endl;
}
inline void runCloudBufferReuse(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    // Parameter transport test, not temporal cloud image reconstruction.
    const char* shader=R"(
cbuffer Parameters:register(b2) { float4 fields[19]; };
RWStructuredBuffer<float4> result:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) { result[id.x]=fields[id.x]; }
)";
    auto code=compile(shader,"cs","cs_5_0");
    D3D12_ROOT_PARAMETER params[2]={}; params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[0].Descriptor.ShaderRegister=2; params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC rd={2,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"reusable cloud root serialize");
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"reusable cloud root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get(); pd.CS={code->GetBufferPointer(),code->GetBufferSize()};
    Com<ID3D12PipelineState> pso; require(SUCCEEDED(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pso))),"reusable cloud PSO");
    auto buffer=[&](D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state,D3D12_RESOURCE_FLAGS flags) {
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=type; D3D12_RESOURCE_DESC desc={};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=sizeof(CloudConstants);
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; desc.Flags=flags;
        Com<ID3D12Resource> resource;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&resource))),"reusable cloud output buffer");
        return resource;
    };
    auto output=buffer(D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    auto readback=buffer(D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_FLAG_NONE);
    CloudParameterBuffer parameters;
    SkyUniformSnapshot snapshot;
    require(parameters.update(snapshot)==E_UNEXPECTED && parameters.address()==0,"uncreated cloud buffer rejected");
    require(SUCCEEDED(parameters.create(device)) && parameters.create(device)==E_UNEXPECTED,"create cloud buffer only once");
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"cloud reuse fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"cloud reuse event");
    Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator))),"cloud reuse allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),pso.Get(),IID_PPV_ARGS(&list))),"cloud reuse list");
    require(SUCCEEDED(list->Close()),"cloud reuse initial close");
    D3D12_GPU_VIRTUAL_ADDRESS address=0; CloudConstants previous={}; unsigned staleDifferences=0;
    for(unsigned frame=1;frame<=36;++frame) {
        for(unsigned n=0;n<snapshot.fields.size();++n) {
            auto& field=snapshot.fields[n]; field={}; field.status=SkyUniformStatus::Captured;
            for(unsigned c=0;c<skyUniformComponents(skyUniformDefinitions[n].type);++c)
                field.values[c]=static_cast<float>(frame*100+n*3+c)*(frame%2?-1.f:1.f);
        }
        auto invalid=snapshot; invalid.fields[0]={};
        require(parameters.update(invalid)==E_INVALIDARG && parameters.address()==0,"invalid frame invalidates old binding");
        require(SUCCEEDED(parameters.update(snapshot)),"update reusable cloud parameters");
        if(frame==1) address=parameters.address();
        require(address && address==parameters.address() && address%256==0,"stable aligned GPU cloud address");
        require(parameters.reserve(fence.Get(),frame-1)==E_INVALIDARG,"reject already-completed retirement value");
        require(SUCCEEDED(parameters.reserve(fence.Get(),frame)),"reserve cloud packet until fence");
        require(parameters.update(invalid)==E_PENDING && parameters.update(snapshot)==E_PENDING,"pending cloud packet immutable");
        require(parameters.reserve(fence.Get(),frame+1)==E_PENDING,"pending cloud reservation immutable");
        require(SUCCEEDED(allocator->Reset()) && SUCCEEDED(list->Reset(allocator.Get(),pso.Get())),"reset retired cloud commands");
        if(frame>1) transition(list.Get(),output.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        list->SetComputeRootSignature(root.Get()); list->SetComputeRootConstantBufferView(0,parameters.address());
        list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress()); list->Dispatch(19,1,1);
        transition(list.Get(),output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(readback.Get(),output.Get()); require(SUCCEEDED(list->Close()),"close cloud reuse frame");
        ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
        require(SUCCEEDED(queue->Signal(fence.Get(),frame)) && SUCCEEDED(fence->SetEventOnCompletion(frame,event)),"cloud reuse signal");
        require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"cloud reuse wait");
        void* mapped=nullptr; D3D12_RANGE range={0,sizeof(CloudConstants)};
        require(SUCCEEDED(readback->Map(0,&range,&mapped)),"cloud reuse readback");
        CloudConstants expected; require(packCloudConstants(snapshot,expected),"cloud reuse expected packet");
        require(std::memcmp(mapped,&expected,sizeof(expected))==0,"every GPU constant byte matches current frame");
        if(frame>1 && std::memcmp(mapped,&previous,sizeof(previous))!=0) ++staleDifferences;
        previous=expected; D3D12_RANGE empty={0,0}; readback->Unmap(0,&empty);
    }
    CloseHandle(event); require(staleDifferences==35,"stale-frame negative control");
    std::cout<<"[PASS] Cloud parameter reuse: 36 submissions, one shader/PSO/buffer/address, 19 exact GPU slots, fence-guarded updates, invalid-frame and stale-frame controls"<<std::endl;
}
}
