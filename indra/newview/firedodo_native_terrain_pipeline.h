// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain.h"
#include "firedodo_native_cloud_pipeline.h"
#include "firedodo_native_pbr_terrain_shader.h"

#include <d3dcompiler.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstring>
#include <string>

namespace firedodo_native
{
inline const char* legacyTerrainShader(bool emissive)
{
    return emissive ? R"(
cbuffer TerrainConstants : register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float4x4 normalTransform; float4 objectPlaneS; float4 objectPlaneT;
};
Texture2D detail0:register(t0); Texture2D detail1:register(t1); Texture2D detail2:register(t2);
Texture2D detail3:register(t3); Texture2D alphaRamp:register(t4);
SamplerState sampler0:register(s0); SamplerState sampler1:register(s1); SamplerState sampler2:register(s2);
SamplerState sampler3:register(s3); SamplerState alphaSampler:register(s4);
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float4 tangent:TANGENT;
              float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 detailUv:TEXCOORD0;
               float2 alpha1:TEXCOORD1; float2 alpha2:TEXCOORD2; float2 alphaFinal:TEXCOORD3; };
VSOut vs(VSIn input) { VSOut output; float4 p=float4(input.position,1);
    output.position=mul(modelViewProjection,p); output.normal=normalize(mul((float3x3)normalTransform,input.normal));
    output.detailUv=float2(dot(p,objectPlaneS),dot(p,objectPlaneT)); output.alpha1=input.uv1;
    output.alpha2=input.uv1-float2(2,0); output.alphaFinal=input.uv1-float2(1,0); return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
               float4 normal:SV_Target2; float4 emissive:SV_Target3; };
PSOut ps(VSOut input) { PSOut output;
    float4 c0=detail0.Sample(sampler0,input.detailUv),c1=detail1.Sample(sampler1,input.detailUv);
    float4 c2=detail2.Sample(sampler2,input.detailUv),c3=detail3.Sample(sampler3,input.detailUv);
    float a1=alphaRamp.Sample(alphaSampler,input.alpha1).a;
    float a2=alphaRamp.Sample(alphaSampler,input.alpha2).a;
    float af=alphaRamp.Sample(alphaSampler,input.alphaFinal).a;
    float4 color=lerp(lerp(c3,c2,a2),lerp(c1,c0,a1),af); color.a=0;
    float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.diffuse=max(color,0); output.specular=float4(0,0,0,-1);
    output.normal=float4(n.xy/f+.5,0,.34); output.emissive=0; return output; }
)" : R"(
cbuffer TerrainConstants : register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float4x4 normalTransform; float4 objectPlaneS; float4 objectPlaneT;
};
Texture2D detail0:register(t0); Texture2D detail1:register(t1); Texture2D detail2:register(t2);
Texture2D detail3:register(t3); Texture2D alphaRamp:register(t4);
SamplerState sampler0:register(s0); SamplerState sampler1:register(s1); SamplerState sampler2:register(s2);
SamplerState sampler3:register(s3); SamplerState alphaSampler:register(s4);
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float4 tangent:TANGENT;
              float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 detailUv:TEXCOORD0;
               float2 alpha1:TEXCOORD1; float2 alpha2:TEXCOORD2; float2 alphaFinal:TEXCOORD3; };
VSOut vs(VSIn input) { VSOut output; float4 p=float4(input.position,1);
    output.position=mul(modelViewProjection,p); output.normal=normalize(mul((float3x3)normalTransform,input.normal));
    output.detailUv=float2(dot(p,objectPlaneS),dot(p,objectPlaneT)); output.alpha1=input.uv1;
    output.alpha2=input.uv1-float2(2,0); output.alphaFinal=input.uv1-float2(1,0); return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1; float4 normal:SV_Target2; };
PSOut ps(VSOut input) { PSOut output;
    float4 c0=detail0.Sample(sampler0,input.detailUv),c1=detail1.Sample(sampler1,input.detailUv);
    float4 c2=detail2.Sample(sampler2,input.detailUv),c3=detail3.Sample(sampler3,input.detailUv);
    float a1=alphaRamp.Sample(alphaSampler,input.alpha1).a;
    float a2=alphaRamp.Sample(alphaSampler,input.alpha2).a;
    float af=alphaRamp.Sample(alphaSampler,input.alphaFinal).a;
    float4 color=lerp(lerp(c3,c2,a2),lerp(c1,c0,a1),af); color.a=0;
    float3 n=normalize(input.normal); float f=sqrt(8*n.z+8);
    output.diffuse=max(color,0); output.specular=float4(0,0,0,-1);
    output.normal=float4(n.xy/f+.5,0,.34); return output; }
)";
}

struct TerrainPipelineConfig
{
    CloudTargetLayout layout=CloudTargetLayout::ViewerHDR;
    bool emissive=false;
    // Optional linear target-zero precision for isolated color comparisons.
    DXGI_FORMAT colorFormat=DXGI_FORMAT_UNKNOWN;
    unsigned targets() const { return emissive?4:3; }
    bool valid() const { return static_cast<unsigned>(layout)<=static_cast<unsigned>(CloudTargetLayout::ViewerLDR) &&
        (colorFormat==DXGI_FORMAT_UNKNOWN || colorFormat==DXGI_FORMAT_R8G8B8A8_UNORM ||
         colorFormat==DXGI_FORMAT_R16G16B16A16_FLOAT || colorFormat==DXGI_FORMAT_R32G32B32A32_FLOAT); }
    DXGI_FORMAT format(unsigned index) const
    {
        if(index>=targets()) return DXGI_FORMAT_UNKNOWN;
        if(index==0 && colorFormat!=DXGI_FORMAT_UNKNOWN) return colorFormat;
        if(layout==CloudTargetLayout::FloatDiagnostic) return DXGI_FORMAT_R32G32B32A32_FLOAT;
        if(index==2) return layout==CloudTargetLayout::ViewerHDR ? DXGI_FORMAT_R16G16B16A16_UNORM
                                                                : DXGI_FORMAT_R10G10B10A2_UNORM;
        if(index==3 && layout==CloudTargetLayout::ViewerHDR) return DXGI_FORMAT_R16G16B16A16_FLOAT;
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
};

class TerrainGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    TerrainPipelineConfig mConfig;
    TerrainMode mMode=TerrainMode::LegacyTextures;
public:
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2,constantWords=56;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    const TerrainPipelineConfig& config() const { return mConfig; }
    TerrainMode mode() const { return mMode; }
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,std::string* diagnostics=nullptr,
        TerrainMode mode=TerrainMode::LegacyTextures)
    {
        if(diagnostics) diagnostics->clear();
        if(mPipeline) return E_UNEXPECTED;
        if(!device || !config.valid() || static_cast<unsigned>(mode)>1) return E_INVALIDARG;
        const bool pbr=mode==TerrainMode::PbrMaterials;
        const char* shader=pbr?pbrTerrainShader():legacyTerrainShader(config.emissive);
        const D3D_SHADER_MACRO defines[]={{"FIREDODO_PBR_TERRAIN_EMISSIVE","1"},{nullptr,nullptr}};
        const auto* macros=pbr && config.emissive?defines:nullptr;
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto report=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; };
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-terrain",macros,nullptr,"vs",pbr?"vs_5_1":"vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return report(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-terrain",macros,nullptr,"ps",pbr?"ps_5_1":"ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,pbr?17u:5u,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,pbr?17u:5u,0,0,0}};
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[constantRoot].ParameterType=pbr?D3D12_ROOT_PARAMETER_TYPE_CBV:D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        if(pbr) roots[constantRoot].Descriptor={0,0};
        else roots[constantRoot].Constants={0,0,constantWords};
        roots[constantRoot].ShaderVisibility=pbr?D3D12_SHADER_VISIBILITY_ALL:D3D12_SHADER_VISIBILITY_VERTEX;
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&ranges[0]}; roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[samplerRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[samplerRoot].DescriptorTable={1,&ranges[1]}; roots[samplerRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(TerrainVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(TerrainVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(TerrainVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(TerrainVertex,uv0)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(TerrainVertex,uv1)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.InputLayout={input,5}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        // The bridge preserves GL clip x/y; CCW GL terrain must report front
        // facing just like the existing native tree/simple conversions.
        state.RasterizerState.FrontCounterClockwise=pbr?TRUE:FALSE;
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
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline); mConfig=config; mMode=mode; return S_OK;
    }
};
}
