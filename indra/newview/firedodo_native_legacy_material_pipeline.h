// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_legacy_material.h"
#include "firedodo_native_terrain_pipeline.h"

// Portions translated from Second Life Viewer materialV.glsl/materialF.glsl,
// Copyright Linden Research, Inc., under LGPL 2.1; see the viewer license.
namespace firedodo_native
{
// Ports class1/deferred/materialV and the non-blended class3/materialF branch.
// UV sets arrive with independent LLFace transforms already baked; stock's
// active texture_matrix0 is applied to each without the PBR KHR conversion.
inline const char* legacyMaterialShader()
{
    return R"(
cbuffer LegacyMaterialConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; row_major float4x4 textureMatrix;
    float4 specularColor; float4 factors; float4 flags;
    uint4 samplerIndices; uint4 textureSwizzles[3]; float4 skinData;
};
Texture2D diffuseMap:register(t0); Texture2D normalMap:register(t1); Texture2D specularMap:register(t2);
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
float4 legacySwizzle(float4 value,uint role) {
    uint4 selectors=textureSwizzles[role];
    return float4(swizzleComponent(value,selectors.x),swizzleComponent(value,selectors.y),
        swizzleComponent(value,selectors.z),swizzleComponent(value,selectors.w));
}
struct VSIn { float3 position:POSITION; float3 normal:NORMAL;
    float2 diffuseUv:TEXCOORD0; float2 normalUv:TEXCOORD1; float2 specularUv:TEXCOORD2;
    float4 color:COLOR0; float4 tangent:TANGENT; float4 weights:BLENDWEIGHT0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float3 tangent:TANGENT;
    nointerpolation float tangentSign:TEXCOORD4; float4 color:COLOR0;
    float2 diffuseUv:TEXCOORD0; float2 normalUv:TEXCOORD1; float2 specularUv:TEXCOORD2; };
VSOut vs(VSIn input) {
    VSOut output; output.tangent=0; output.tangentSign=1;
    if(skinData.x>.5) {
        float4x4 eyeTransform=mul(modelView,objectSkin(input.weights));
        float3 eye=mul(eyeTransform,float4(input.position,1)).xyz;
        output.position=mul(modelViewProjection,float4(eye,1));
        output.normal=normalize(mul(eyeTransform,float4(input.position+input.normal,1)).xyz-eye);
        if(flags.x>.5) {
            output.tangent=normalize(mul(eyeTransform,float4(input.position+input.tangent.xyz,1)).xyz-eye);
            output.tangentSign=input.tangent.w;
        }
    } else {
        output.position=mul(modelViewProjection,float4(input.position,1));
        output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
        if(flags.x>.5) {
            output.tangent=normalize(mul(normalTransform,float4(input.tangent.xyz,0)));
            output.tangentSign=input.tangent.w;
        }
    }
    output.diffuseUv=mul(textureMatrix,float4(input.diffuseUv,0,1)).xy;
    output.normalUv=0; output.specularUv=0;
    if(flags.x>.5) output.normalUv=mul(textureMatrix,float4(input.normalUv,0,1)).xy;
    if(flags.y>.5) output.specularUv=mul(textureMatrix,float4(input.specularUv,0,1)).xy;
    output.color=input.color; return output;
}
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float4 emissive:SV_Target3; };
PSOut ps(VSOut input) {
    PSOut output;
    float4 diffuse=legacySwizzle(diffuseMap.Sample(materialSamplers[samplerIndices.x],input.diffuseUv),0);
    diffuse.rgb*=input.color.rgb;
    if(flags.z==2 && diffuse.a<factors.y-1.0/512.0) discard;
    float emissive=factors.z;
    if(flags.z==3) emissive=max(diffuse.a,emissive);
    float glossiness=specularColor.a;
    float3 normal;
    if(flags.x>.5) {
        float4 sampledNormal=legacySwizzle(normalMap.Sample(materialSamplers[samplerIndices.y],input.normalUv),1);
        glossiness*=sampledNormal.a;
        float3 tangentNormal=sampledNormal.xyz*2-1;
        float3 binormal=input.tangentSign*cross(input.normal,input.tangent);
        normal=normalize(tangentNormal.x*input.tangent+tangentNormal.y*binormal+tangentNormal.z*input.normal);
    } else normal=normalize(input.normal);
    float4 specular=float4(specularColor.rgb,1);
    if(flags.y>.5) {
        specular=legacySwizzle(specularMap.Sample(materialSamplers[samplerIndices.z],input.specularUv),2);
        specular.rgb*=specularColor.rgb;
    }
    float f=sqrt(8*normal.z+8);
    output.diffuse=max(float4(diffuse.rgb,emissive),0);
    output.specular=max(float4(specular.rgb,glossiness),0);
    output.normal=float4(normal.xy/f+.5,factors.x*specular.a,.34);
    output.emissive=0; return output;
}
)";
}

struct LegacyMaterialDrawConstants
{
    static constexpr unsigned words=92;
    static constexpr std::uint32_t stride=512;
    static_assert(words*sizeof(float)<=stride,"Legacy material constants must fit their CBV stride");
    std::array<float,words> data{};
    LegacyMaterialDrawConstants(const GrassDrawMatrices& matrices,const LegacyMaterialDraw& draw)
    {
        std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
        std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
        std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
        std::copy(draw.textureMatrix.begin(),draw.textureMatrix.end(),data.begin()+44);
        std::copy(draw.material.specularColor.begin(),draw.material.specularColor.end(),data.begin()+60);
        data[64]=draw.material.envIntensity; data[65]=draw.material.minimumAlpha;
        data[66]=draw.material.emissiveBrightness;
        data[68]=draw.material.hasNormalMap?1.f:0.f; data[69]=draw.material.hasSpecularMap?1.f:0.f;
        data[70]=static_cast<float>(draw.material.alphaMode);
        std::memcpy(data.data()+72,draw.samplerIndices.data(),sizeof(draw.samplerIndices));
        std::array<std::uint32_t,12> swizzles{};
        for(unsigned role=0;role<3;++role) for(unsigned channel=0;channel<4;++channel) {
            const auto selector=draw.material.textureSwizzles[role][channel];
            swizzles[role*4+channel]=selector==0?4:selector==1?5:selector-6403; }
        std::memcpy(data.data()+76,swizzles.data(),sizeof(swizzles));
        data[88]=draw.skinned?1.f:0.f; data[89]=static_cast<float>(matrices.skin.joints.size());
    }
};

class LegacyMaterialGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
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
        const char* shader=legacyMaterialShader();
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-legacy-material",nullptr,nullptr,"vs","vs_5_1",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error); if(FAILED(hr)) return fail(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-legacy-material",nullptr,nullptr,"ps","ps_5_1",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error); if(FAILED(hr)) return fail(hr);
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
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)+sizeof(std::array<float,2>)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)+2*sizeof(std::array<float,2>)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; state.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        state.InputLayout={input,8}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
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
