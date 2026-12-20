// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define FIREDODO_WATER_ORIGINAL_VIEWPORT_TEST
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
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug layer available"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware device");
    Microsoft::WRL::ComPtr<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info)),"debug info queue");
    std::string result="dirty"; unsigned rejected=0;
    require(!waterOriginalViewportSource(nullptr,result) && result.empty(),"null original source fails closed"); ++rejected;
    const std::string original=nativeWaterShader();
    for(const char* marker:{"cbuffer WaterConstants:register(b0)","cbuffer WaterLightingConstants:register(b1)",
        "struct VSOut {","VSOut vs("}) {
        auto missing=original; const auto at=missing.find(marker); require(at!=std::string::npos,"unique source anchor");
        missing.erase(at,std::strlen(marker));
        require(!waterOriginalViewportSource(missing.c_str(),result) && result.empty(),"missing source anchor rejected"); ++rejected;
        require(!waterOriginalViewportSource((original+marker).c_str(),result) && result.empty(),"duplicate source anchor rejected"); ++rejected;
    }
    require(waterOriginalViewportSource(original.c_str(),result) && result.find("#define")==std::string::npos &&
        result.find("register(b3)")==std::string::npos && result.find("p.xy=recovered*p.w;")!=std::string::npos,
        "original GS source: no observer defines, no root extension, only XY changed");
    TerrainPipelineConfig config; config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    WaterGraphicsPipeline pipeline;
    require(SUCCEEDED(pipeline.create(device.Get(),config,nullptr,true)),"original terms pipeline");
    auto* root=pipeline.root(); auto* raster=pipeline.pipeline();
    const auto vs=pipeline.vertexBytecode(),ps=pipeline.pixelBytecode();
    require(SUCCEEDED(pipeline.createOriginalViewportStages(device.Get(),&result)) && pipeline.originalViewportIdentity() &&
        root==pipeline.root() && raster==pipeline.pipeline() && vs.pShaderBytecode==pipeline.vertexBytecode().pShaderBytecode &&
        ps.pShaderBytecode==pipeline.pixelBytecode().pShaderBytecode,"original cached VS/PS/root/raster retained");
    require(pipeline.originalViewportPipeline(WaterOriginalViewportStage::PassThrough) &&
        pipeline.originalViewportPipeline(WaterOriginalViewportStage::ViewportGate) &&
        !pipeline.originalViewportPipeline(WaterOriginalViewportStage::None) &&
        !validWaterOriginalViewportStage(static_cast<WaterOriginalViewportStage>(99)),"separate private stage selectors");
    WaterGraphicsPipeline observer;
    require(SUCCEEDED(observer.create(device.Get(),config,nullptr,true,false,false,false,false,false,false,false,false,false,false,
        true,false,false,false,true)) && FAILED(observer.createOriginalViewportStages(device.Get())),
        "interpolation observer cannot enter original viewport factory");
    WaterGraphicsPipeline waves,ordinary;
    require(SUCCEEDED(waves.create(device.Get(),config,nullptr,true,true)) &&
        FAILED(waves.createOriginalViewportStages(device.Get())) &&
        SUCCEEDED(ordinary.create(device.Get(),config)) && FAILED(ordinary.createOriginalViewportStages(device.Get())),
        "wave observer and ordinary nonterm pipeline excluded from original viewport factory");
    D3D12_COMMAND_QUEUE_DESC q{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"queue");
    firedodo_native_test::runWaterRenderer(device.Get(),queue.Get());
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"read debug message");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; return 1;
        }
    }
    std::cout<<"[PASS] Original viewport: "<<rejected<<" source negatives, ten GPU fixtures, no debug-layer errors; diagnostic only\n";
}
