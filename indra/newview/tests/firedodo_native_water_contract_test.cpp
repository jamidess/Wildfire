// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/** Standalone default native-water contract. No viewer, D3D11 or OpenGL. */
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstdlib>
#include <iostream>

static std::uint64_t checks=0;
static void require(bool condition,const char* message)
{
    ++checks;
    if(!condition)
    {
        std::cerr<<"FAIL: "<<message<<" checks="<<checks<<std::endl;
        std::exit(1);
    }
}

#include "firedodo_native_scene_test.h"
#include "firedodo_native_water_pipeline_test.h"

int main()
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory4> factory;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"hardware DXGI factory");
    ComPtr<IDXGIAdapter1> selected;
    DXGI_ADAPTER_DESC1 selectedDescription{};
    SIZE_T maximumVRAM=0;
    for(UINT index=0;;++index)
    {
        ComPtr<IDXGIAdapter1> adapter;
        const HRESULT enumeration=factory->EnumAdapters1(index,&adapter);
        if(enumeration==DXGI_ERROR_NOT_FOUND) break;
        require(SUCCEEDED(enumeration) && adapter!=nullptr,"hardware adapter enumeration");
        DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"hardware adapter description");
        if(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if(FAILED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,
            __uuidof(ID3D12Device),nullptr))) continue;
        if(!selected || description.DedicatedVideoMemory>maximumVRAM)
        {
            selected=adapter;
            selectedDescription=description;
            maximumVRAM=description.DedicatedVideoMemory;
        }
    }
    require(selected!=nullptr,"hardware D3D12 feature-level11.0 adapter required; WARP is not a substitute");
    ComPtr<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(selected.Get(),D3D_FEATURE_LEVEL_11_0,
        IID_PPV_ARGS(&device))),"hardware D3D12 device");
    D3D12_COMMAND_QUEUE_DESC description{};
    description.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),
        "native-water direct command queue");
    char adapterName[256]{};
    require(WideCharToMultiByte(CP_UTF8,0,selectedDescription.Description,-1,
        adapterName,sizeof(adapterName),nullptr,nullptr)>0,"adapter name conversion");
    std::cout<<"Hardware: "<<adapterName<<" vendor="<<selectedDescription.VendorId
        <<" luid="<<selectedDescription.AdapterLuid.LowPart<<":"
        <<selectedDescription.AdapterLuid.HighPart<<std::endl;
    firedodo_native_test::runWaterRenderer(device.Get(),queue.Get());
    std::cout<<"WATER_CONTRACT_PASS checks="<<checks<<std::endl;
    return 0;
}
