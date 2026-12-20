// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_scene_test.h"
namespace firedodo_native_test
{
// Test-only synchronous structured-buffer compute runner. t0=input, u0=output;
// shader dispatch width equals input count, one thread per group.
template<class Input,class Output>
std::vector<Output> computeFixture(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::string& shader,const std::vector<Input>& inputs)
{
    require(!inputs.empty() && inputs.size()<65536,"bounded compute fixture");
    auto code=compile(shader.c_str(),"cs","cs_5_0");
    D3D12_ROOT_PARAMETER parameters[2]={}; parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC rd={2,parameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Com<ID3DBlob> blob,error; Com<ID3D12RootSignature> root;
    require(SUCCEEDED(D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&blob,&error)),"compute root serialize");
    require(SUCCEEDED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root))),"compute root");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get(); pd.CS={code->GetBufferPointer(),code->GetBufferSize()};
    Com<ID3D12PipelineState> pso; require(SUCCEEDED(device->CreateComputePipelineState(&pd,IID_PPV_ARGS(&pso))),"compute PSO");
    const auto buffer=[&](UINT64 bytes,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state,D3D12_RESOURCE_FLAGS flags) {
        Com<ID3D12Resource> result; D3D12_HEAP_PROPERTIES heap={}; heap.Type=type;
        D3D12_RESOURCE_DESC d={}; d.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; d.Width=bytes;
        d.Height=d.DepthOrArraySize=d.MipLevels=1; d.SampleDesc.Count=1; d.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags=flags;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,state,nullptr,IID_PPV_ARGS(&result))),"compute buffer"); return result;
    };
    const auto bytes=inputs.size()*sizeof(Output);
    auto input=buffer(inputs.size()*sizeof(Input),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_RESOURCE_FLAG_NONE);
    auto output=buffer(bytes,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    auto readback=buffer(bytes,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_FLAG_NONE);
    void* mapped=nullptr; D3D12_RANGE empty={0,0}; require(SUCCEEDED(input->Map(0,&empty,&mapped)),"compute input map");
    std::memcpy(mapped,inputs.data(),inputs.size()*sizeof(Input)); input->Unmap(0,nullptr);
    Com<ID3D12CommandAllocator> alloc; Com<ID3D12GraphicsCommandList> list;
    require(SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc))),"compute allocator");
    require(SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),pso.Get(),IID_PPV_ARGS(&list))),"compute list");
    list->SetComputeRootSignature(root.Get()); list->SetComputeRootShaderResourceView(0,input->GetGPUVirtualAddress());
    list->SetComputeRootUnorderedAccessView(1,output->GetGPUVirtualAddress()); list->Dispatch(static_cast<UINT>(inputs.size()),1,1);
    transition(list.Get(),output.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyResource(readback.Get(),output.Get()); require(SUCCEEDED(list->Close()),"compute close");
    ID3D12CommandList* lists[]={list.Get()}; queue->ExecuteCommandLists(1,lists);
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"compute fence");
    HANDLE event=CreateEvent(nullptr,FALSE,FALSE,nullptr); require(event!=nullptr,"compute event");
    require(SUCCEEDED(queue->Signal(fence.Get(),1)) && SUCCEEDED(fence->SetEventOnCompletion(1,event)),"compute signal");
    require(WaitForSingleObject(event,30000)==WAIT_OBJECT_0,"compute wait"); CloseHandle(event);
    D3D12_RANGE read={0,bytes}; require(SUCCEEDED(readback->Map(0,&read,&mapped)),"compute output map");
    std::vector<Output> result(inputs.size()); std::memcpy(result.data(),mapped,bytes); readback->Unmap(0,&empty); return result;
}
}
