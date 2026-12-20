// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define FIREDODO_WATER_DEPTH_UV_ONLY_TEST
#include <windows.h>
#include <d3d12sdklayers.h>
#include <cstdlib>
#include <iostream>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool ok,const char* message) {
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_water_pipeline_test.h"
int main() {
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug layer available"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware device");
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info)),"debug info queue");
    D3D12_COMMAND_QUEUE_DESC q{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"queue");
    firedodo_native_test::runWaterRenderer(device.Get(),queue.Get());
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> data(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"debug message read");
        require(message->Severity!=D3D12_MESSAGE_SEVERITY_ERROR && message->Severity!=D3D12_MESSAGE_SEVERITY_CORRUPTION,
            message->pDescription);
    }
    std::cout<<"[PASS] Focused native guard UV GPU fixture and resource regressions; no D3D12 debug-layer errors\n";
}
