// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d11shader.h>
namespace firedodo_native_test {
inline void runWaveRefractionSignatures(){
    using Microsoft::WRL::ComPtr;
    std::string originalGs,originalPs,observerGs,observerPs;
    require(firedodo_native::waterOriginalWaveUvSource(firedodo_native::nativeWaterShader(),originalGs,originalPs,true) &&
        firedodo_native::waterOriginalWaveRefractionSource(firedodo_native::nativeWaterShader(),observerGs,observerPs),
        "signature paired source");
    const D3D_SHADER_MACRO original[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_ACTIVE","1"},
        {"WATER_FRAGMENT_WAVE_SNAP_IDENTITY","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO observer[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_FRAGMENT_WAVE_ACTIVE","1"},
        {"WATER_FRAGMENT_WAVE_SNAP_IDENTITY","1"},{"WATER_FRAGMENT_REFRACTION_EXPORT","1"},{nullptr,nullptr}};
    unsigned checked=0;
    for(unsigned kind=0;kind<2;++kind){
        ComPtr<ID3DBlob> code[2],errors;
        ComPtr<ID3D11ShaderReflection> reflection[2];
        D3D11_SHADER_DESC desc[2]{};
        for(unsigned version=0;version<2;++version){
            const auto& source=kind==0?(version?observerPs:originalPs):(version?observerGs:originalGs);
            const HRESULT hr=D3DCompile(source.data(),source.size(),"refraction-signature-control",version?observer:original,
                nullptr,kind==0?"ps":"waveGeometry",kind==0?"ps_5_0":"gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,
                &code[version],&errors);
            if(FAILED(hr) && errors)std::cerr<<static_cast<const char*>(errors->GetBufferPointer());
            require(SUCCEEDED(hr) && SUCCEEDED(D3DReflect(code[version]->GetBufferPointer(),code[version]->GetBufferSize(),
                IID_PPV_ARGS(&reflection[version]))) && SUCCEEDED(reflection[version]->GetDesc(&desc[version])),"signature compile/reflection");
        }
        const auto count=kind==0?desc[0].InputParameters:desc[0].OutputParameters;
        require(count==(kind==0?desc[1].InputParameters:desc[1].OutputParameters),"observer does not extend shader signature");
        for(unsigned index=0;index<count;++index){D3D11_SIGNATURE_PARAMETER_DESC a{},b{};
            require(SUCCEEDED(kind==0?reflection[0]->GetInputParameterDesc(index,&a):reflection[0]->GetOutputParameterDesc(index,&a)) &&
                SUCCEEDED(kind==0?reflection[1]->GetInputParameterDesc(index,&b):reflection[1]->GetOutputParameterDesc(index,&b)),
                "signature parameters readable");
            require(std::strcmp(a.SemanticName,b.SemanticName)==0 && a.SemanticIndex==b.SemanticIndex && a.Register==b.Register &&
                a.SystemValueType==b.SystemValueType && a.ComponentType==b.ComponentType && a.Mask==b.Mask &&
                a.Stream==b.Stream && a.MinPrecision==b.MinPrecision,"observer keeps original semantic/register/component packing");
            ++checked;
        }
    }
    for(unsigned inactive=0;inactive<2;++inactive){
        const D3D_SHADER_MACRO off[]={{"WATER_TERMS","1"},{"WATER_FRAGMENT_WAVE_SNAP_IDENTITY","1"},
            {"WATER_FRAGMENT_WAVE_INACTIVE",inactive?"1":"0"},{"WATER_FRAGMENT_REFRACTION_EXPORT","0"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> a,b,errors;
        require(SUCCEEDED(D3DCompile(originalGs.data(),originalGs.size(),"export-off-gs-control",off,nullptr,
            "waveGeometry","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&a,&errors)) &&
            SUCCEEDED(D3DCompile(observerGs.data(),observerGs.size(),"export-off-gs-control",off,nullptr,
            "waveGeometry","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&b,&errors)),"export-off GS pair compile");
        require(a->GetBufferSize()==b->GetBufferSize() && std::memcmp(a->GetBufferPointer(),b->GetBufferPointer(),a->GetBufferSize())==0,
            "both export-off GS blobs exactly match the actual delta reference");
    }
    std::cout<<"[PASS] OriginalWaveRefractionSignature parameters="<<checked
        <<" gsOutputAndPsInputExact=1 extraVaryings=0 packedEligibility=1 exportOffGsBytecodeExact=2 arithmeticAgreementUnproven=1 productionAccepted=0\n";
}
}
