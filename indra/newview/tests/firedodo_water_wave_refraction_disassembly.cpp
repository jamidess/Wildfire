// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline current-compiler evidence, not a GPU equivalence proof.
#define NOMINMAX
#include <windows.h>
#include <d3d11shader.h>
#include <iostream>
#include "../firedodo_native_water_pipeline.h"
#pragma comment(lib,"d3dcompiler.lib")
int main(int argc,char** argv){
    if(argc!=2)return 1;
    const bool observer=std::strcmp(argv[1],"observer")==0 || std::strcmp(argv[1],"observer-tail")==0;
    if(!observer && std::strcmp(argv[1],"original")!=0)return 1;
    std::string gs,ps;
    const bool valid=observer?firedodo_native::waterOriginalWaveRefractionSource(firedodo_native::nativeWaterShader(),gs,ps,
        std::strcmp(argv[1],"observer-tail")==0):
        firedodo_native::waterOriginalWaveUvSource(firedodo_native::nativeWaterShader(),gs,ps,true);
    if(!valid)return 1;
    const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_ACTIVE","1"},
        {"WATER_FRAGMENT_REFRACTION_EXPORT","0"},{"WATER_REFRACTION",observer?"1":nullptr},{nullptr,nullptr}};
    // Undefined WATER_REFRACTION is essential: its shader uses #ifdef, not #if.
    D3D_SHADER_MACRO original[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_ACTIVE","1"},{nullptr,nullptr}};
    Microsoft::WRL::ComPtr<ID3DBlob> code,errors,assembly;
    HRESULT hr=D3DCompile(ps.data(),ps.size(),"wave-refraction-offline",observer?macros:original,nullptr,"ps","ps_5_0",
        D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors);
    if(FAILED(hr)){if(errors)std::cerr<<static_cast<const char*>(errors->GetBufferPointer());return 1;}
    if(FAILED(D3DDisassemble(code->GetBufferPointer(),code->GetBufferSize(),D3D_DISASM_ENABLE_INSTRUCTION_NUMBERING,
        nullptr,&assembly)))return 1;
    std::cout<<"WaveRefractionDXBC mode="<<argv[1]<<" bytes="<<code->GetBufferSize()<<" strictness=1 deviceCreated=0 gpuSubmitted=0\n";
    std::cout.write(static_cast<const char*>(assembly->GetBufferPointer()),assembly->GetBufferSize()-1);
    std::cout<<"WaveRefractionDXBCEnd complete=1\n";
}
