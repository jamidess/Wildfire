// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_legacy_material_pipeline.h"

#include <mutex>

// Portions translated from Second Life Viewer deferred/bumpV.glsl/bumpF.glsl,
// Copyright Linden Research, Inc., under LGPL 2.1; see the viewer license.
namespace firedodo_native
{
// LegacyMaterialSnapshot, resources and DrawConstants are owned containers
// only. BUMP has its own shader: both images use UV0, texture alpha is tested
// before tinting, and the tangent basis is built at each vertex then interpolated.
inline const char* bumpShader()
{
    return R"(
cbuffer BumpConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; row_major float4x4 textureMatrix;
    float4 specularColor; float4 factors; float4 flags;
    uint4 samplerIndices; uint4 textureSwizzles[3]; float4 skinData;
};
Texture2D diffuseMap:register(t0); Texture2D bumpMap:register(t1);
StructuredBuffer<float4> skinRows:register(t3);
SamplerState materialSamplers[512]:register(s0);
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint influence=0;influence<4;++influence) {
        if(weights[influence]==0) continue;
        uint at=joints[influence]*3;
        row0+=skinRows[at]*weights[influence]; row1+=skinRows[at+1]*weights[influence];
        row2+=skinRows[at+2]*weights[influence];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
float swizzleComponent(float4 value,uint selector) {
    if(selector<4) return value[selector]; return selector==4?0:1;
}
float4 bumpSwizzle(float4 value,uint role) {
    uint4 selectors=textureSwizzles[role];
    return float4(swizzleComponent(value,selectors.x),swizzleComponent(value,selectors.y),
        swizzleComponent(value,selectors.z),swizzleComponent(value,selectors.w));
}
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 tangent:TANGENT; float4 weights:BLENDWEIGHT0; };
struct VSOut { float4 position:SV_Position; float2 uv:TEXCOORD0;
    float3 mat0:TEXCOORD1; float3 mat1:TEXCOORD2; float3 mat2:TEXCOORD3; float4 color:COLOR0; };
VSOut vs(VSIn input) {
    VSOut output; float3 normal,tangent;
    if(skinData.x>.5) {
        float4x4 eyeTransform=mul(modelView,objectSkin(input.weights));
        float3 eye=mul(eyeTransform,float4(input.position,1)).xyz;
        output.position=mul(modelViewProjection,float4(eye,1));
        normal=normalize(mul(eyeTransform,float4(input.position+input.normal,1)).xyz-eye);
        tangent=normalize(mul(eyeTransform,float4(input.position+input.tangent.xyz,1)).xyz-eye);
    } else {
        output.position=mul(modelViewProjection,float4(input.position,1));
        normal=normalize(mul(normalTransform,float4(input.normal,0)));
        tangent=normalize(mul(normalTransform,float4(input.tangent.xyz,0)));
    }
    float3 binormal=cross(normal,tangent)*input.tangent.w;
    output.mat0=float3(tangent.x,binormal.x,normal.x);
    output.mat1=float3(tangent.y,binormal.y,normal.y);
    output.mat2=float3(tangent.z,binormal.z,normal.z);
    output.uv=mul(textureMatrix,float4(input.uv,0,1)).xy;
    output.color=input.color; return output;
}
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float4 emissive:SV_Target3; };
PSOut ps(VSOut input) {
    PSOut output;
    float4 diffuse=bumpSwizzle(diffuseMap.Sample(materialSamplers[samplerIndices.x],input.uv),0);
    if(diffuse.a<factors.y) discard;
    diffuse*=input.color;
    float3 tangentNormal=bumpSwizzle(bumpMap.Sample(materialSamplers[samplerIndices.y],input.uv),1).rgb*2-1;
    float3 normal=normalize(float3(dot(tangentNormal,input.mat0),dot(tangentNormal,input.mat1),
        dot(tangentNormal,input.mat2)));
    float f=sqrt(8*normal.z+8);
    output.diffuse=float4(diffuse.rgb,0);
    output.specular=input.color.aaaa;
    output.normal=float4(normal.xy/f+.5,input.color.a,.34);
    output.emissive=0; return output;
}
)";
}

// The deferred BUMP packet borrows the existing owned material container, but
// never enables an ordinary material/specular/emissive shader permutation.
inline bool validBumpSnapshot(const LegacyMaterialSnapshot& source)
{
    if(!source.ready()) return false;
    for(const auto& draw:source.draws())
        if(!draw.material.hasNormalMap || draw.material.hasSpecularMap ||
            draw.material.emissiveBrightness!=0 || draw.material.minimumAlpha<0 || draw.material.minimumAlpha>1 ||
            draw.textureIndices[2]!=draw.textureIndices[0] || draw.samplerIndices[2]!=draw.samplerIndices[0] ||
            (draw.material.alphaMode!=LegacyMaterialAlphaMode::Opaque &&
             draw.material.alphaMode!=LegacyMaterialAlphaMode::AlphaMask)) return false;
    return true;
}

class BumpGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    static HRESULT shaderBytecode(Com<ID3DBlob>& vertex,Com<ID3DBlob>& pixel,Com<ID3DBlob>& error)
    {
        constexpr UINT flags1=D3DCOMPILE_ENABLE_STRICTNESS,flags2=0;
        const char* source=bumpShader();
        const std::size_t sourceLen=std::strlen(source);
        Com<ID3DBlob> compiledVertex,compiledPixel;
        HRESULT hr=D3DCompile(source,sourceLen,"native-deferred-bump",nullptr,nullptr,
            "vs","vs_5_1",flags1,flags2,&compiledVertex,&error); if(FAILED(hr)) return hr;
        error.Reset(); hr=D3DCompile(source,sourceLen,"native-deferred-bump",nullptr,nullptr,
            "ps","ps_5_1",flags1,flags2,&compiledPixel,&error); if(FAILED(hr)) return hr;
        vertex=std::move(compiledVertex); pixel=std::move(compiledPixel); return S_OK;
    }
public:
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2,skinRoot=3;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();
        static_assert(LegacyMaterialSnapshot::maxSamplers==512,"Legacy material HLSL sampler table must match its bound");
        if(mRoot) return E_UNEXPECTED;
        if(!device || !config.valid() || !config.emissive) return E_INVALIDARG;
        Com<ID3DBlob> vs,ps,error,serialized;
        const auto fail=[&](HRESULT hr) { if(FAILED(hr) && diagnostic && error)
            diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; };
        HRESULT hr=shaderBytecode(vs,ps,error); if(FAILED(hr)) return fail(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,512,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};
        roots[constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[constantRoot].Descriptor={0,0};
        roots[constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&ranges[0]}; roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[samplerRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[samplerRoot].DescriptorTable={1,&ranges[1]}; roots[samplerRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[skinRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        roots[skinRoot].Descriptor={3,0}; roots[skinRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return fail(hr);
        Com<ID3D12RootSignature> root;
        hr=createCachedRootSignature(device,0,serialized->GetBufferPointer(),serialized->GetBufferSize(),&root);
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.InputLayout={input,6}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.FrontCounterClockwise=TRUE;
        state.RasterizerState.DepthClipEnable=TRUE; state.NumRenderTargets=4;
        for(unsigned i=0;i<4;++i) { state.RTVFormats[i]=config.format(i);
            state.BlendState.RenderTarget[i].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; }
        state.DSVFormat=DXGI_FORMAT_D32_FLOAT; state.DepthStencilState.DepthEnable=TRUE;
        state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        Com<ID3D12PipelineState> pipeline;
        state.RasterizerState.CullMode=D3D12_CULL_MODE_BACK;
        hr=createCachedGraphicsPipelineState(device,state,&pipeline); if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline); return S_OK;
    }
};
}
