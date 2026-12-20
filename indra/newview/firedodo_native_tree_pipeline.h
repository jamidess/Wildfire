// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_tree.h"
#include "firedodo_native_terrain_pipeline.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstring>
#include <string>

namespace firedodo_native
{
inline const char* legacyTreeShader(bool emissive)
{
    return emissive ? R"(
cbuffer TreeConstants : register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; float4 textureRow0; float4 textureRow1;
    float4 alphaData;
};
Texture2D diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
VSOut vs(VSIn input) { VSOut output; float4 p=float4(input.position,1);
    output.position=mul(modelViewProjection,p);
    output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
    float4 t=float4(input.uv,0,1); output.uv=float2(dot(textureRow0,t),dot(textureRow1,t));
    return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
               float4 normal:SV_Target2; float4 emissive:SV_Target3; };
PSOut ps(VSOut input) { PSOut output; float4 color=diffuseMap.Sample(diffuseSampler,input.uv);
    clip(color.a-alphaData.x); float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.diffuse=float4(max(color.rgb,0),0); output.specular=0;
    output.normal=float4(n.xy/f+.5,0,.34); output.emissive=0; return output; }
)" : R"(
cbuffer TreeConstants : register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; float4 textureRow0; float4 textureRow1;
    float4 alphaData;
};
Texture2D diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
VSOut vs(VSIn input) { VSOut output; float4 p=float4(input.position,1);
    output.position=mul(modelViewProjection,p);
    output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
    float4 t=float4(input.uv,0,1); output.uv=float2(dot(textureRow0,t),dot(textureRow1,t));
    return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1; float4 normal:SV_Target2; };
PSOut ps(VSOut input) { PSOut output; float4 color=diffuseMap.Sample(diffuseSampler,input.uv);
    clip(color.a-alphaData.x); float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.diffuse=float4(max(color.rgb,0),0); output.specular=0;
    output.normal=float4(n.xy/f+.5,0,.34); return output; }
)";
}

class TreeGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    TerrainPipelineConfig mConfig;
public:
    // 16 MVP + 16 MV + 12 normal + 8 texture rows + 4 alpha = 56 DWORDs.
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2,constantWords=56;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    const TerrainPipelineConfig& config() const { return mConfig; }
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
                   std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mPipeline) return E_UNEXPECTED;
        if(!device || !config.valid()) return E_INVALIDARG;
        const char* shader=legacyTreeShader(config.emissive);
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto report=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr; };
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-tree",nullptr,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return report(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-tree",nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[constantRoot].Constants={0,0,constantWords};
        roots[constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&ranges[0]};
        roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[samplerRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[samplerRoot].DescriptorTable={1,&ranges[1]};
        roots[samplerRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        // The cutoff occupies the last vector and must also be visible to PS.
        roots[constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={3,roots,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,
            &serialized,&error); if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root)); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(TreeVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(TreeVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(TreeVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.InputLayout={input,3}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        // The deferred pool enters with GL_CULL_FACE enabled and the default
        // CCW/OpenGL front face.  The captured clip transform already carries
        // the viewer's render-target orientation, so preserve CCW explicitly
        // instead of applying D3D's default clockwise convention a second time.
        // This is material for LLVOTree leaves, which contain coplanar inverse
        // winding/normal copies for their two visible sides.
        state.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;
        state.RasterizerState.FrontCounterClockwise=TRUE;
        state.RasterizerState.DepthClipEnable=TRUE; state.NumRenderTargets=config.targets();
        for(unsigned index=0;index<state.NumRenderTargets;++index)
        {
            state.RTVFormats[index]=config.format(index);
            state.BlendState.RenderTarget[index].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        }
        state.DSVFormat=DXGI_FORMAT_D32_FLOAT; state.DepthStencilState.DepthEnable=TRUE;
        state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));
        if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline); mConfig=config; return S_OK;
    }
};
}
