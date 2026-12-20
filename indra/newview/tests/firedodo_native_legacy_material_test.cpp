// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <cstdlib>
#include <iostream>
#include <vector>
#include <cmath>
#include <cstring>
#include <limits>
static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_capture_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
#include "firedodo_native_legacy_material_budget_test.h"
using namespace firedodo_native_test;
int main()
{
    runLegacyMaterialDrawCapture();
    runLegacyMaterialBudgetBoundaries();
    Com<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"legacy material debug layer required");
    debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"legacy material DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
        IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n)
    {
        DXGI_ADAPTER_DESC1 desc={}; adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) break;
        adapter.Reset();
    }
    require(device!=nullptr,"legacy material hardware D3D12 device required");
    Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"legacy material debug queue required");
    D3D12_COMMAND_QUEUE_DESC queueDesc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"legacy material direct queue");
    runLegacyMaterialValidation(device.Get(),queue.Get());
    runLegacyMaterialRecovery();
    runLegacyMaterialRaster(device.Get(),queue.Get());
    runLegacyMaterialCacheAndPose(device.Get(),queue.Get());
    runLegacyMaterialLifetime(device.Get(),queue.Get());
    runLegacyMaterialSharedLimit(device.Get(),queue.Get());
    runLegacyMaterialDistinctTextures(device.Get(),queue.Get());
    runLegacyMaterialLighting(device.Get(),queue.Get());
    for(UINT64 n=0;n<messages->GetNumStoredMessages();++n)
    {
        SIZE_T bytes=0; messages->GetMessage(n,nullptr,&bytes); std::vector<unsigned char> storage(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(n,message,&bytes)),"legacy material debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)
            { std::cerr<<message->pDescription<<std::endl; require(false,"legacy material D3D12 debug error"); }
    }
    std::cout<<"[PASS] Legacy material D3D12 debug layer: no errors/corruption"<<std::endl;
}
