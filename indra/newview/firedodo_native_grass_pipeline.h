// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_grass.h"
#include "firedodo_native_grass_orientation.h"
#include "firedodo_native_terrain_pipeline.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstring>
#include <string>

namespace firedodo_native
{
inline const char* legacyGrassShader(bool emissive)
{
    return emissive ? R"(
cbuffer GrassConstants:register(b0) { row_major float4x4 modelViewProjection;
    row_major float4x4 modelView; row_major float3x4 normalTransform;
    float4 textureRow0; float4 textureRow1; float4 alphaData; };
Texture2D diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
StructuredBuffer<float4> skinRows:register(t1);
float4x4 objectSkin(float4 packed) {
    float4 w=frac(packed); w/=dot(w,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,alphaData.z-1);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint influence=0;influence<4;++influence) {
        if(w[influence]==0) continue;
        uint base=joints[influence]*3;
        row0+=skinRows[base]*w[influence];
        row1+=skinRows[base+1]*w[influence];
        row2+=skinRows[base+2]*w[influence];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
              float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0;
               float4 color:COLOR0; };
VSOut vs(VSIn input) { VSOut output; float4 p=float4(input.position,1);
#ifdef FIREDODO_MESH_SKINNING
    if(alphaData.y>0) {
        float4x4 skin=objectSkin(input.weights);
        float4 eye=mul(modelView,mul(skin,p));
        output.position=mul(modelViewProjection,eye);
        float4 endpoint=mul(modelView,mul(skin,float4(input.position+input.normal,1)));
        output.normal=normalize(endpoint.xyz-eye.xyz);
    } else
#endif
    {
        output.position=mul(modelViewProjection,p);
        output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
    }
    float4 t=float4(input.uv,0,1); output.uv=float2(dot(textureRow0,t),dot(textureRow1,t));
    output.color=input.color; return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
               float4 normal:SV_Target2; float4 emissive:SV_Target3; };
PSOut ps(VSOut input) { PSOut output;
    float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*input.color;
#ifdef FIREDODO_OPAQUE_SIMPLE
    output.specular=input.color.aaaa; float environment=input.color.a;
#else
    clip(color.a-alphaData.x); output.specular=0; float environment=0;
#endif
    float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.diffuse=float4(max(color.rgb,0),0);
    output.normal=float4(n.xy/f+.5,environment,.34); output.emissive=0; return output; }
)" : R"(
cbuffer GrassConstants:register(b0) { row_major float4x4 modelViewProjection;
    row_major float4x4 modelView; row_major float3x4 normalTransform;
    float4 textureRow0; float4 textureRow1; float4 alphaData; };
Texture2D diffuseMap:register(t0); SamplerState diffuseSampler:register(s0);
StructuredBuffer<float4> skinRows:register(t1);
float4x4 objectSkin(float4 packed) {
    float4 w=frac(packed); w/=dot(w,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,alphaData.z-1);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint influence=0;influence<4;++influence) {
        if(w[influence]==0) continue;
        uint base=joints[influence]*3;
        row0+=skinRows[base]*w[influence];
        row1+=skinRows[base+1]*w[influence];
        row2+=skinRows[base+2]*w[influence];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
              float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0;
               float4 color:COLOR0; };
VSOut vs(VSIn input) { VSOut output; float4 p=float4(input.position,1);
#ifdef FIREDODO_MESH_SKINNING
    if(alphaData.y>0) {
        float4x4 skin=objectSkin(input.weights);
        float4 eye=mul(modelView,mul(skin,p));
        output.position=mul(modelViewProjection,eye);
        float4 endpoint=mul(modelView,mul(skin,float4(input.position+input.normal,1)));
        output.normal=normalize(endpoint.xyz-eye.xyz);
    } else
#endif
    {
        output.position=mul(modelViewProjection,p);
        output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
    }
    float4 t=float4(input.uv,0,1); output.uv=float2(dot(textureRow0,t),dot(textureRow1,t));
    output.color=input.color; return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1; float4 normal:SV_Target2; };
PSOut ps(VSOut input) { PSOut output;
    float4 color=diffuseMap.Sample(diffuseSampler,input.uv)*input.color;
#ifdef FIREDODO_OPAQUE_SIMPLE
    output.specular=input.color.aaaa; float environment=input.color.a;
#else
    clip(color.a-alphaData.x); output.specular=0; float environment=0;
#endif
    float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.diffuse=float4(max(color.rgb,0),0);
    output.normal=float4(n.xy/f+.5,environment,.34); return output; }
)";
}

class GrassGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    TerrainPipelineConfig mConfig;
public:
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2,skinRoot=3,constantWords=56;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        std::string* diagnostics=nullptr,TexturedMeshMode mode=TexturedMeshMode::GrassMask,bool mirroredRaster=false)
    {
        if(diagnostics) diagnostics->clear();
        if(mPipeline) return E_UNEXPECTED;
        if(!device || !config.valid() || !validTexturedMeshMode(mode) ||
            (mirroredRaster && !grassNativeMirroredRaster(mode))) return E_INVALIDARG;
        const char* shader=legacyGrassShader(config.emissive);
        const D3D_SHADER_MACRO simpleDefines[]={{"FIREDODO_OPAQUE_SIMPLE","1"},
            {"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO maskDefines[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
        const auto* defines=mode==TexturedMeshMode::OpaqueSimple?simpleDefines:
            (mode==TexturedMeshMode::AlphaMask?maskDefines:nullptr);
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto report=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr; };
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-textured-mesh",defines,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return report(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-textured-mesh",defines,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};
        roots[constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[constantRoot].Constants={0,0,constantWords};
        roots[constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&ranges[0]};
        roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[samplerRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[samplerRoot].DescriptorTable={1,&ranges[1]};
        roots[samplerRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[skinRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        roots[skinRoot].Descriptor={1,0};
        roots[skinRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={4,roots,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,
            &serialized,&error); if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=createCachedRootSignature(device,0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            &root); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.InputLayout={input,5}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;
        state.RasterizerState.FrontCounterClockwise=grassRasterFrontCounterClockwise(mirroredRaster)?TRUE:FALSE;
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
        hr=createCachedGraphicsPipelineState(device,state,&pipeline);
        if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline); mConfig=config; return S_OK;
    }
};
}
