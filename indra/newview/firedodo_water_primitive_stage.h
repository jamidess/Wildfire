// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace firedodo_native {
// Private interpolation observer only. Not a production setting or a renderer
// optimization. None keeps the original PSO/root and all existing gates.
enum class WaterPrimitiveStage { None,PassThrough,ViewportGate };
inline bool validWaterPrimitiveStage(WaterPrimitiveStage stage) {
    return stage==WaterPrimitiveStage::None || stage==WaterPrimitiveStage::PassThrough ||
        stage==WaterPrimitiveStage::ViewportGate;
}
class WaterPrimitiveStages {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,2> mPipelines;
public:
    static constexpr unsigned viewportRoot=5;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline(WaterPrimitiveStage stage) const {
        return stage==WaterPrimitiveStage::PassThrough?mPipelines[0].Get():
            stage==WaterPrimitiveStage::ViewportGate?mPipelines[1].Get():nullptr;
    }
    HRESULT create(ID3D12Device* device,ID3DBlob* serializedRoot,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& original,const std::string& actualShader,
        std::string* diagnostics=nullptr) {
        if(diagnostics) diagnostics->clear();
        if(!device || !serializedRoot || !original.VS.pShaderBytecode || !original.PS.pShaderBytecode ||
            original.NumRenderTargets!=8) return E_INVALIDARG;
        if(mRoot) return S_OK;
        const auto begin=actualShader.find("struct VSOut {"),end=actualShader.find("VSOut vs(",begin);
        if(begin==std::string::npos || end==std::string::npos || begin>=end) return E_INVALIDARG;
        const auto input=actualShader.substr(begin,end-begin);
        std::string output=input; output.replace(output.find("VSOut"),5,"GSOut");
        const auto close=output.rfind('}'); if(close==std::string::npos) return E_INVALIDARG;
        output.insert(close,"uint primitive:SV_PrimitiveID;\n");
        const std::string shader=input+output+R"(
cbuffer PrivateWaterViewport:register(b3) { float2 extent; };
GSOut exportVertex(VSOut value,uint primitive) {
    GSOut result; result.position=value.position; result.normal=value.normal;
    result.bigWave=value.bigWave; result.littleWave=value.littleWave;
    result.viewPosition=value.viewPosition; result.worldView=value.worldView;
    result.tangent=value.tangent; result.reference=value.reference;
    result.varyingLight=value.varyingLight;
    result.waveLinear0=value.waveLinear0; result.waveLinear1=value.waveLinear1;
    result.primitive=primitive; return result;
}
bool inside(float4 p) {
    return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;
}
float4 compensate(float4 p) {
    precise float2 scale=extent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    precise float2 snapped=round(window*256)/256;
    precise float2 recovered=snapped/scale-1;
    p.xy=recovered*p.w; return p;
}
[maxvertexcount(3)] void passThrough(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    for(uint v=0;v<3;++v) stream.Append(exportVertex(values[v],primitive)); stream.RestartStrip();
}
[maxvertexcount(3)] void gated(triangle VSOut values[3],uint primitive:SV_PrimitiveID,
    inout TriangleStream<GSOut> stream) {
    bool admitted=inside(values[0].position) && inside(values[1].position) && inside(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=compensate(value.position);
        stream.Append(exportVertex(value,primitive)); } stream.RestartStrip();
}
)";
        const D3D_SHADER_MACRO defines[]={{"WATER_REFERENCE_STAGES","1"},
            {"WATER_WAVE_INTERPOLATION","1"},{nullptr,nullptr}};
        Com<ID3D12RootSignatureDeserializer> deserializer;
        HRESULT hr=D3D12CreateRootSignatureDeserializer(serializedRoot->GetBufferPointer(),
            serializedRoot->GetBufferSize(),IID_PPV_ARGS(&deserializer)); if(FAILED(hr)) return hr;
        const auto* oldRoot=deserializer->GetRootSignatureDesc();
        if(oldRoot->NumParameters!=viewportRoot) return E_INVALIDARG;
        std::vector<D3D12_ROOT_PARAMETER> roots(oldRoot->pParameters,oldRoot->pParameters+oldRoot->NumParameters);
        D3D12_ROOT_PARAMETER viewport={}; viewport.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        viewport.Constants={3,0,2}; viewport.ShaderVisibility=D3D12_SHADER_VISIBILITY_GEOMETRY;
        roots.push_back(viewport); auto desc=*oldRoot; desc.NumParameters=static_cast<UINT>(roots.size()); desc.pParameters=roots.data();
        Com<ID3DBlob> serialized,error; Com<ID3D12RootSignature> root;
        const auto report=[&](HRESULT result) {
            if(FAILED(result) && diagnostics && error) diagnostics->assign(
                static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return result;
        };
        hr=D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error); if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        std::array<Com<ID3D12PipelineState>,2> pipelines;
        const char* entries[]={"passThrough","gated"};
        for(unsigned stage=0;stage<2;++stage) {
            Com<ID3DBlob> geometry; error.Reset();
            hr=D3DCompile(shader.data(),shader.size(),"private-water-primitive-stage",defines,nullptr,
                entries[stage],"gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&geometry,&error); if(FAILED(hr)) return report(hr);
            // Clone all raster formats/depth/blend state; no VS/PS recompile.
            auto state=original; state.pRootSignature=root.Get(); state.InputLayout={layout,3};
            state.GS={geometry->GetBufferPointer(),geometry->GetBufferSize()};
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipelines[stage])); if(FAILED(hr)) return hr;
        }
        mRoot=std::move(root); mPipelines=std::move(pipelines); return S_OK;
    }
};
} // namespace firedodo_native
