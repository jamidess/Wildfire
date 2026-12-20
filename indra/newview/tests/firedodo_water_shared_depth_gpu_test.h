// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <dxgi1_4.h>
#include "../firedodo_native_water_explicit_sample.h"
#include "../firedodo_native_water_scene_resources.h"

// Uses the production private depth probe and upload classes, with independently
// authored fixture packets. Not an actual viewer native-original observation.
static std::vector<firedodo_native::WaterDepthSamples> sharedDepthNativeBatchFixture(unsigned width,unsigned height,
    const std::vector<float>& uploaded,const std::vector<firedodo_native::WaterDepthInputs>& inputs)
{
    using namespace firedodo_native;
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"shared depth hardware device");
    ComPtr<IDXGIFactory4> factory;ComPtr<IDXGIAdapter1> adapter;DXGI_ADAPTER_DESC1 adapterDesc{};
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->EnumAdapterByLuid(device->GetAdapterLuid(),IID_PPV_ARGS(&adapter))) &&
        SUCCEEDED(adapter->GetDesc1(&adapterDesc)),"shared depth actual adapter identity");
    char adapterName[256]{};require(WideCharToMultiByte(CP_UTF8,0,adapterDesc.Description,-1,adapterName,sizeof(adapterName),nullptr,nullptr)>0,
        "shared depth adapter UTF8 description");
    std::cout<<"[OBSERVE] SharedDepthNativeAdapter name="<<adapterName<<" vendor="<<adapterDesc.VendorId
        <<" device="<<adapterDesc.DeviceId<<" software="<<bool(adapterDesc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)<<'\n';
    ComPtr<ID3D12CommandQueue> queue;D3D12_COMMAND_QUEUE_DESC q={};q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"shared depth direct queue");
    WaterFloatTextureUpload source;
    require(SUCCEEDED(source.create(device.Get(),width,height,uploaded,1)),"shared depth exact shader-normalized GL upload");
    ComPtr<ID3D12DescriptorHeap> textures,samplers;
    D3D12_DESCRIPTOR_HEAP_DESC heap={};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=4;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&textures))),"shared depth SRV heap");
    auto srv=textures->GetCPUDescriptorHandleForHeapStart();srv.ptr+=3*device->GetDescriptorHandleIncrementSize(heap.Type);
    device->CreateShaderResourceView(source.texture.Get(),&source.srv,srv);
    heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER;heap.NumDescriptors=6;
    require(SUCCEEDED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&samplers))),"shared depth sampler heap");
    auto sampler=samplers->GetCPUDescriptorHandleForHeapStart();sampler.ptr+=5*device->GetDescriptorHandleIncrementSize(heap.Type);
    D3D12_SAMPLER_DESC desc={};desc.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;desc.AddressU=desc.AddressV=desc.AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    desc.MaxAnisotropy=1;desc.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;desc.MaxLOD=D3D12_FLOAT32_MAX;
    device->CreateSampler(&desc,sampler);
    WaterExplicitSampleProbe probe;CloudCommandContext commands;
    require(SUCCEEDED(probe.create(device.Get(),true)) && SUCCEEDED(commands.create(device.Get(),queue.Get())),"shared depth probe/command ownership");
    require(!inputs.empty() && inputs.size()<=WaterExplicitSampleProbe::maximumPoints,"bounded shared depth fixture batch");
    std::vector<WaterDepthSamples> output(inputs.size()),previous;
    for(unsigned repeat=0;repeat<2;++repeat){
        require(SUCCEEDED(commands.begin(probe.pipeline())),"shared depth command begin");
        if(!repeat)require(source.record(commands.list()),"shared depth source upload records before samples");
        require(probe.record(commands.list(),textures.Get(),samplers.Get(),inputs,width,height),"shared exact literal batch inputs");
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)) && !commands.poisoned(),"shared depth retired fence before CPU mapping");
        for(unsigned point=0;point<inputs.size();++point){
            require(SUCCEEDED(probe.copy(point,output[point])) && validWaterDepthSamples(output[point]),"shared depth valid native sparse readback");
            for(unsigned i=0;i<3;++i){const float expected=uploaded[std::size_t(inputs[point][i][3])*width+unsigned(inputs[point][i][2])];
                require(std::memcmp(&output[point][i][1],&expected,sizeof(float))==0,
                    "native Load exact independently addressed owned texel, sample may select differently");}
        }
        if(repeat)require(std::memcmp(output.data(),previous.data(),output.size()*sizeof(WaterDepthSamples))==0,
            "retired batch probe reuse exact all sample lanes");
        previous=output;
    }
    return output;
}
// Preserve the older away-from-boundary fixture's strict sample==fetch contract.
static firedodo_native::WaterDepthSamples sharedDepthNativeFixture(unsigned width,unsigned height,
    const std::vector<float>& uploaded,const firedodo_native::WaterDepthInputs& inputs)
{
    const auto output=sharedDepthNativeBatchFixture(width,height,uploaded,{inputs})[0];
    for(unsigned i=0;i<3;++i)require(std::memcmp(&output[i][0],&output[i][1],sizeof(float))==0,
        "native point sample/Load exact independently addressed owned texel");
    return output;
}
