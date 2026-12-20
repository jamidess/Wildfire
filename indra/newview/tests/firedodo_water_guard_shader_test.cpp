// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_native_water_pipeline.h"
#include <iostream>
#pragma comment(lib,"d3dcompiler.lib")
#pragma comment(lib,"d3d12.lib")
int main()
{
    using namespace firedodo_native;
    const D3D_SHADER_MACRO base[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO water[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GUARD_CONTROL","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO warp[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GUARD_CONTROL","1"},{"WATER_WARP_GUARD_CONTROL","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO uv[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GUARD_CONTROL","1"},{"WATER_DEPTH_UV_GUARD_CONTROL","1"},{nullptr,nullptr}};
    const std::string source=nativeWaterShader();
    // Restore the pre-control expression for a baseline compiler oracle.
    // Guard-only branches are preprocessed out in both baseline variants.
    auto prior=source;
    const std::string alias="                float decisionWarpZ=refPosition.z;\n";
    const auto at=prior.find(alias);
    if(at==std::string::npos) return 1;
    prior.erase(at,alias.size());
    for(std::size_t pos=0;(pos=prior.find("decisionWarpZ",pos))!=std::string::npos;) {
        prior.replace(pos,13,"refPosition.z"); pos+=13;
    }
    const auto compile=[](const std::string& text,const D3D_SHADER_MACRO* defines,bool vertex,
        Microsoft::WRL::ComPtr<ID3DBlob>& result) {
        Microsoft::WRL::ComPtr<ID3DBlob> error;
        const HRESULT hr=D3DCompile(text.data(),text.size(),"guard-compile",defines,nullptr,
            vertex?"vs":"ps",vertex?"vs_5_0":"ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
        if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        return SUCCEEDED(hr);
    };
    const auto equal=[](ID3DBlob* a,ID3DBlob* b) {
        return a->GetBufferSize()==b->GetBufferSize() &&
            std::memcmp(a->GetBufferPointer(),b->GetBufferPointer(),a->GetBufferSize())==0;
    };
    for(const D3D_SHADER_MACRO* defines:{static_cast<const D3D_SHADER_MACRO*>(nullptr),base}) {
        Microsoft::WRL::ComPtr<ID3DBlob> original,current;
        if(!compile(prior,defines,false,original) || !compile(source,defines,false,current) ||
           !equal(original.Get(),current.Get())) return 2;
    }
    Microsoft::WRL::ComPtr<ID3DBlob> baselineVs;
    if(!compile(source,base,true,baselineVs)) return 3;
    for(const D3D_SHADER_MACRO* defines:{water,warp,uv}) {
        Microsoft::WRL::ComPtr<ID3DBlob> observedVs,pixel;
        if(!compile(source,defines,true,observedVs) || !compile(source,defines,false,pixel) ||
           !equal(baselineVs.Get(),observedVs.Get())) return 4;
    }
    std::cout<<"[PASS] Water-Z/warp-Z/UV guard PS variants compile, baseline VS is identical, ordinary/term PS bytecode unchanged\n";
    return 0;
}
