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

namespace firedodo_native {
// Separate from the interpolation observer: retain the actual original VS,
// PS, root signature, constants and MRT ABI. No production enablement.
enum class WaterOriginalViewportStage { None,PassThrough,ViewportGate };
inline bool validWaterOriginalViewportStage(WaterOriginalViewportStage stage) {
    return stage==WaterOriginalViewportStage::None || stage==WaterOriginalViewportStage::PassThrough ||
        stage==WaterOriginalViewportStage::ViewportGate;
}
inline bool waterOriginalViewportSource(const char* actualShader,std::string& result) {
    result.clear(); if(!actualShader) return false;
    const std::string source=actualShader;
    const char* markers[]={"cbuffer WaterConstants:register(b0)","cbuffer WaterLightingConstants:register(b1)",
        "struct VSOut {","VSOut vs("};
    std::array<std::size_t,4> at{};
    for(unsigned i=0;i<at.size();++i) {
        at[i]=source.find(markers[i]);
        if(at[i]==std::string::npos || source.find(markers[i],at[i]+1)!=std::string::npos) return false;
    }
    if(!(at[0]<at[1] && at[1]<at[2] && at[2]<at[3])) return false;
    result=source.substr(at[0],at[1]-at[0])+source.substr(at[2],at[3]-at[2])+R"(
bool insideOriginalViewport(float4 p) {
    return all(isfinite(p)) && p.w>0 && all(abs(p.xy)<p.w) && p.z>0 && p.z<p.w;
}
float4 originalViewportPosition(float4 p) {
    precise float2 scale=sceneExtent*.5;
    precise float2 ndc=p.xy/p.w;
    precise float2 product=ndc*scale;
    precise float2 window=product+scale;
    precise float2 snapped=round(window*256)/256;
    precise float2 recovered=snapped/scale-1;
    p.xy=recovered*p.w; return p;
}
[maxvertexcount(3)] void passThrough(triangle VSOut values[3],inout TriangleStream<VSOut> stream) {
    for(uint v=0;v<3;++v) stream.Append(values[v]); stream.RestartStrip();
}
[maxvertexcount(3)] void gated(triangle VSOut values[3],inout TriangleStream<VSOut> stream) {
    // Whole primitive, actual homogeneous clip volume; clipped/invalid inputs
    // remain unchanged. No per-pixel choice, GL values or candidate fitting.
    bool admitted=insideOriginalViewport(values[0].position) &&
        insideOriginalViewport(values[1].position) && insideOriginalViewport(values[2].position);
    for(uint v=0;v<3;++v) { VSOut value=values[v];
        if(admitted) value.position=originalViewportPosition(value.position);
        stream.Append(value); } stream.RestartStrip();
}
)";
    return true;
}
class WaterOriginalViewportStages {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3DBlob> mVertex,mPixel;
    std::array<Com<ID3D12PipelineState>,2> mPipelines;
public:
    ID3D12PipelineState* pipeline(WaterOriginalViewportStage stage) const {
        return stage==WaterOriginalViewportStage::PassThrough?mPipelines[0].Get():
            stage==WaterOriginalViewportStage::ViewportGate?mPipelines[1].Get():nullptr;
    }
    bool identity(ID3D12RootSignature* root,ID3DBlob* vertex,ID3DBlob* pixel) const {
        return root && vertex && pixel && mPipelines[0] && mPipelines[1] &&
            mRoot.Get()==root && mVertex.Get()==vertex && mPixel.Get()==pixel;
    }
    HRESULT create(ID3D12Device* device,ID3DBlob* vertex,ID3DBlob* pixel,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& original,const char* actualShader,
        std::string* diagnostics=nullptr) {
        if(diagnostics) diagnostics->clear();
        if(!device || !vertex || !pixel || !original.pRootSignature || original.NumRenderTargets!=8 ||
            original.GS.BytecodeLength || original.VS.pShaderBytecode!=vertex->GetBufferPointer() ||
            original.VS.BytecodeLength!=vertex->GetBufferSize() ||
            original.PS.pShaderBytecode!=pixel->GetBufferPointer() ||
            original.PS.BytecodeLength!=pixel->GetBufferSize()) return E_INVALIDARG;
        if(mRoot) return identity(original.pRootSignature,vertex,pixel)?S_OK:E_UNEXPECTED;
        std::string shader; if(!waterOriginalViewportSource(actualShader,shader)) return E_INVALIDARG;
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        std::array<Com<ID3D12PipelineState>,2> pipelines;
        const char* entries[]={"passThrough","gated"};
        for(unsigned stage=0;stage<2;++stage) {
            Com<ID3DBlob> geometry,error;
            HRESULT hr=D3DCompile(shader.data(),shader.size(),"private-original-water-viewport",nullptr,nullptr,
                entries[stage],"gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&geometry,&error);
            if(FAILED(hr)) {
                if(diagnostics && error) diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
                return hr;
            }
            auto state=original; state.InputLayout={layout,3};
            state.GS={geometry->GetBufferPointer(),geometry->GetBufferSize()};
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipelines[stage])); if(FAILED(hr)) return hr;
        }
        mRoot=original.pRootSignature; mVertex=vertex; mPixel=pixel; mPipelines=std::move(pipelines); return S_OK;
    }
};
}
