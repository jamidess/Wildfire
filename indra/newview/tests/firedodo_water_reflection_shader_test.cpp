// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_water_pipeline.h"
#include <iostream>
#pragma comment(lib,"d3dcompiler.lib")
#pragma comment(lib,"d3d12.lib")
int main()
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3DBlob> baseline,observed,pixel,error;
    const D3D_SHADER_MACRO base[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO reflection[]={{"WATER_TERMS","1"},{"WATER_REFLECTION_STAGES","1"},{nullptr,nullptr}};
    const char* source=nativeWaterShader();
    for(unsigned stage=0;stage<3;++stage) {
        ID3DBlob** output=stage==0?baseline.GetAddressOf():stage==1?observed.GetAddressOf():pixel.GetAddressOf();
        error.Reset();
        const HRESULT hr=D3DCompile(source,std::strlen(source),"reflection-compile",stage?reflection:base,nullptr,
            stage==2?"ps":"vs",stage==2?"ps_5_0":"vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,output,&error);
        if(FAILED(hr)) { if(error) std::cerr<<static_cast<const char*>(error->GetBufferPointer()); return 1; }
    }
    if(baseline->GetBufferSize()!=observed->GetBufferSize() ||
       std::memcmp(baseline->GetBufferPointer(),observed->GetBufferPointer(),baseline->GetBufferSize())!=0) return 2;
    std::cout<<"[PASS] Reflection shader compiles and leaves baseline VS bytecode identical\n";
    return 0;
}
