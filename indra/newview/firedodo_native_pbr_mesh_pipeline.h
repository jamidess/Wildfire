// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_pbr_mesh.h"
#include "firedodo_native_terrain_pipeline.h"

namespace firedodo_native
{
// Port of class1/deferred/pbropaqueV/F and textureUtilV. The original packed
// vertex color already includes baseColorFactor; applying it again is incorrect.
inline const char* pbrMeshShader()
{
    return R"(
cbuffer PbrMeshConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; row_major float4x4 textureMatrix;
    float4 textureTransforms[8]; float4 factors; float4 emissiveFactor;
    uint4 samplerIndices; uint4 textureSwizzles[4]; float4 skinData;
};
Texture2D baseMap:register(t0); Texture2D normalMap:register(t1);
Texture2D ormMap:register(t2); Texture2D emissiveMap:register(t3);
StructuredBuffer<float4> skinRows:register(t4);
SamplerState materialSamplers[512]:register(s0);
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    // Positive influences were checked against the captured palette. Clamp
    // still matches objectSkinV's global joint limit for every submitted lane.
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint influence=0;influence<4;++influence) {
        if(weights[influence]==0) continue;
        uint at=joints[influence]*3;
        row0+=skinRows[at]*weights[influence];
        row1+=skinRows[at+1]*weights[influence];
        row2+=skinRows[at+2]*weights[influence];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
float2 meshUv(float2 uv,uint role) {
    float2 animated=mul(textureMatrix,float4(uv,0,1)).xy;
    animated.y=1-animated.y;
    float4 transform=textureTransforms[role*2];
    float2 scaled=animated*transform.xy;
    float c=cos(transform.z),s=sin(transform.z);
    float2 result=float2(c*scaled.x+s*scaled.y,-s*scaled.x+c*scaled.y)+textureTransforms[role*2+1].xy;
    result.y=1-result.y; return result;
}
float4 meshTangent(float4 tangent,float3 normal) {
    float4 transform=textureTransforms[2];
    float rotation=-transform.z;
    float2 weights=float2(cos(rotation),-sin(rotation))*sign(transform.xy);
    weights=mul((float2x2)textureMatrix,weights);
    weights.x+=1-abs(sign(sign(weights.x)+.5*sign(weights.y)));
    weights=normalize(weights); weights.y=-weights.y;
    float3 binormal=tangent.w*cross(normal,tangent.xyz);
    return float4(weights.x*tangent.xyz+weights.y*binormal,tangent.w*sign(transform.x)*sign(transform.y));
}
float swizzleComponent(float4 value,uint selector) {
    if(selector<4) return value[selector]; return selector==4?0:1;
}
float4 meshSwizzle(float4 value,uint role) {
    uint4 selectors=textureSwizzles[role];
    return float4(swizzleComponent(value,selectors.x),swizzleComponent(value,selectors.y),
        swizzleComponent(value,selectors.z),swizzleComponent(value,selectors.w));
}
float3 meshSrgbToLinear(float3 value) {
    float3 low=value/12.92,high=pow((value+.055)/1.055,2.4);
    return float3(value.x<=.04045?low.x:high.x,value.y<=.04045?low.y:high.y,
        value.z<=.04045?low.z:high.z);
}
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 tangent:TANGENT; float4 weights:BLENDWEIGHT0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float3 tangent:TANGENT;
    nointerpolation float tangentSign:TEXCOORD4; float4 color:COLOR0;
    float2 baseUv:TEXCOORD0; float2 normalUv:TEXCOORD1; float2 ormUv:TEXCOORD2; float2 emissiveUv:TEXCOORD3; };
VSOut vs(VSIn input) {
    VSOut output; float3 normal,tangent;
    if(skinData.x>.5) {
        float4x4 skin=objectSkin(input.weights);
        float4x4 eyeTransform=mul(modelView,skin);
        float3 eye=mul(eyeTransform,float4(input.position,1)).xyz;
        output.position=mul(modelViewProjection,float4(eye,1));
        normal=mul(eyeTransform,float4(input.position+input.normal,1)).xyz-eye;
        tangent=mul(eyeTransform,float4(input.position+input.tangent.xyz,1)).xyz-eye;
        normal=normalize(normal);
    } else {
        output.position=mul(modelViewProjection,float4(input.position,1));
        normal=normalize(mul(normalTransform,float4(input.normal,0)));
        tangent=mul(normalTransform,float4(input.tangent.xyz,0));
    }
    float4 transformed=meshTangent(float4(tangent,input.tangent.w),normal);
    output.normal=normal; output.tangent=normalize(transformed.xyz); output.tangentSign=transformed.w;
    output.color=input.color;
    output.baseUv=meshUv(input.uv,0); output.normalUv=meshUv(input.uv,1);
    output.ormUv=meshUv(input.uv,2); output.emissiveUv=meshUv(input.uv,3); return output;
}
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2; float4 emissive:SV_Target3; };
PSOut ps(VSOut input,bool front:SV_IsFrontFace) {
    PSOut output;
    float4 base=meshSwizzle(baseMap.Sample(materialSamplers[samplerIndices.x],input.baseUv),0);
    base.rgb=meshSrgbToLinear(base.rgb); base*=input.color;
    if(base.a<factors.z) discard;
    float3 tangentNormal=meshSwizzle(normalMap.Sample(materialSamplers[samplerIndices.y],input.normalUv),1).xyz*2-1;
    float3 binormal=input.tangentSign*cross(input.normal,input.tangent);
    float3 normal=normalize(tangentNormal.x*input.tangent+tangentNormal.y*binormal+tangentNormal.z*input.normal);
    normal*=front?1:-1;
    float3 orm=meshSwizzle(ormMap.Sample(materialSamplers[samplerIndices.z],input.ormUv),2).xyz;
    orm.g*=factors.y; orm.b*=factors.x;
    float3 emissive=0;
    if(factors.w>.5) emissive=emissiveFactor.xyz*meshSrgbToLinear(
        meshSwizzle(emissiveMap.Sample(materialSamplers[samplerIndices.w],input.emissiveUv),3).xyz);
    float f=sqrt(8*normal.z+8);
    output.diffuse=max(float4(base.rgb,0),0); output.specular=max(float4(orm,0),0);
    output.normal=float4(normal.xy/f+.5,0,.67); output.emissive=max(float4(emissive,0),0);
    return output;
}
)";
}

struct PbrMeshDrawConstants
{
    static constexpr unsigned words=124;
    static constexpr std::uint32_t stride=512;
    static_assert(words*sizeof(float)<=stride,"PBR draw constants must fit their CBV stride");
    std::array<float,words> data{};
    PbrMeshDrawConstants(const GrassDrawMatrices& matrices,const PbrMeshDraw& draw)
    {
        std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
        std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
        std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
        std::copy(draw.textureMatrix.begin(),draw.textureMatrix.end(),data.begin()+44);
        for(unsigned role=0;role<4;++role)
            std::copy(draw.material.textureTransforms[role].begin(),draw.material.textureTransforms[role].end(),
                data.begin()+60+role*8);
        data[92]=draw.material.metallicFactor; data[93]=draw.material.roughnessFactor;
        data[94]=draw.material.minimumAlpha;
        data[95]=draw.material.emissiveEnabled?1.f:0.f;
        std::copy(draw.material.emissiveColor.begin(),draw.material.emissiveColor.end(),data.begin()+96);
        std::memcpy(data.data()+100,draw.textureIndices.data(),sizeof(draw.textureIndices));
        std::array<std::uint32_t,16> swizzles{};
        for(unsigned role=0;role<4;++role) for(unsigned channel=0;channel<4;++channel)
        {
            const auto selector=draw.material.textureSwizzles[role][channel];
            swizzles[role*4+channel]=selector==0?4:selector==1?5:selector-6403;
        }
        std::memcpy(data.data()+104,swizzles.data(),sizeof(swizzles));
        data[120]=draw.skinned?1.f:0.f;
        data[121]=static_cast<float>(matrices.skin.joints.size());
    }
};

class PbrMeshGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,2> mPipelines;
public:
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2,skinRoot=3;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline(bool doubleSided=false) const { return mPipelines[doubleSided?1:0].Get(); }
    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();
        if(mRoot) return E_UNEXPECTED;
        if(!device || !config.valid() || !config.emissive) return E_INVALIDARG;
        Com<ID3DBlob> vs,ps,error,serialized;
        const auto fail=[&](HRESULT hr) { if(FAILED(hr) && diagnostic && error)
            diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; };
        const char* shader=pbrMeshShader();
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-pbr-mesh",nullptr,nullptr,"vs","vs_5_1",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error); if(FAILED(hr)) return fail(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-pbr-mesh",nullptr,nullptr,"ps","ps_5_1",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error); if(FAILED(hr)) return fail(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,512,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};
        roots[constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[constantRoot].Descriptor={0,0};
        roots[constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&ranges[0]}; roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[samplerRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[samplerRoot].DescriptorTable={1,&ranges[1]}; roots[samplerRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[skinRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        roots[skinRoot].Descriptor={4,0}; roots[skinRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return fail(hr);
        Com<ID3D12RootSignature> root;
        hr=createCachedRootSignature(device,0,serialized->GetBufferPointer(),serialized->GetBufferSize(),&root);
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(PbrMeshVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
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
        std::array<Com<ID3D12PipelineState>,2> pipelines;
        for(unsigned i=0;i<2;++i) { state.RasterizerState.CullMode=i?D3D12_CULL_MODE_NONE:D3D12_CULL_MODE_BACK;
            hr=createCachedGraphicsPipelineState(device,state,&pipelines[i]); if(FAILED(hr)) return hr; }
        mRoot=std::move(root); mPipelines=std::move(pipelines); return S_OK;
    }
};
}
