// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_material_source.h"
#include "firedodo_native_impostor_geometry_metadata.h"
#include "firedodo_native_pbr_mesh_pipeline.h"
#include "firedodo_native_legacy_material_pipeline.h"
#include "firedodo_native_impostor_fullbright_post_pipeline.h"
#include "firedodo_native_impostor_alpha_post_pipeline.h"
#include "firedodo_native_impostor_material_alpha_pipeline.h"

namespace firedodo_native
{
inline const std::string& nativeImpostorMaterialSimpleShader()
{
    static const std::string shader=std::string("#define ps firedodoCanonicalSimplePS\n")+legacyGrassShader(false)+R"(
#undef ps
struct MaterialSimpleOutput {
    float4 diffuse:SV_Target0;float4 specular:SV_Target1;float4 normal:SV_Target2;
    float4 emissive:SV_Target3;float4 geometry:SV_Target4;
};
MaterialSimpleOutput ps(VSOut input,uint primitive:SV_PrimitiveID) {
    PSOut canonical=firedodoCanonicalSimplePS(input);MaterialSimpleOutput output;
    output.diffuse=canonical.diffuse;output.specular=canonical.specular;output.normal=canonical.normal;output.emissive=0;
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));uint base=(uint)alphaData.w;uint triangleId=base+primitive;
    bool valid=all(isfinite(gradient))&&isfinite(input.position.z)&&input.position.z>=0&&input.position.z<=1&&base>=1&&triangleId>=base&&triangleId<=16777216;
    output.geometry=valid?float4(gradient,(float)triangleId,1):float4(0,0,0,0);return output;
}
)";
    return shader;
}
inline std::string nativeImpostorMaterialAvatarShader(ImpostorSourceSamplingPolicy policy)
{
    const std::string canonical=policy==ImpostorSourceSamplingPolicy::CanonicalReference?std::string(nativeAvatarShader()):
        impostorSourceSamplingShader(std::string(nativeAvatarShader()),policy);
    return std::string("#define ps firedodoCanonicalAvatarPS\n")+canonical+R"(
#undef ps
struct MaterialAvatarOutput {
    float4 diffuse:SV_Target0;float4 specular:SV_Target1;float4 normal:SV_Target2;
    float4 emissive:SV_Target3;float4 geometry:SV_Target4;
};
MaterialAvatarOutput ps(VOut input) {
    POut canonical=firedodoCanonicalAvatarPS(input);MaterialAvatarOutput output;
    output.diffuse=canonical.diffuse;output.specular=canonical.specular;output.normal=canonical.normal;
    output.emissive=0;output.geometry=0;return output;
}
)";
}
inline const std::string& nativeImpostorMaterialPbrShader()
{
    static const std::string shader=std::string("#define ps firedodoCanonicalPbrPS\n")+pbrMeshShader()+R"(
#undef ps
struct MaterialPbrOutput {
    float4 diffuse:SV_Target0;float4 specular:SV_Target1;float4 normal:SV_Target2;
    float4 emissive:SV_Target3;float4 geometry:SV_Target4;
};
MaterialPbrOutput ps(VSOut input,bool front:SV_IsFrontFace,uint primitive:SV_PrimitiveID) {
    PSOut canonical=firedodoCanonicalPbrPS(input,front);MaterialPbrOutput output;
    output.diffuse=canonical.diffuse;output.specular=canonical.specular;output.normal=canonical.normal;output.emissive=canonical.emissive;
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));uint base=(uint)skinData.z;uint triangleId=base+primitive;
    bool valid=all(isfinite(gradient))&&isfinite(input.position.z)&&input.position.z>=0&&input.position.z<=1&&base>=1&&triangleId>=base&&triangleId<=16777216;
    output.geometry=valid?float4(gradient,(float)triangleId,1):float4(0,0,0,0);return output;
}
)";
    return shader;
}

inline const std::string& nativeImpostorMaterialLegacyShader()
{
    static const std::string shader=std::string("#define ps firedodoCanonicalLegacyPS\n")+legacyMaterialShader()+R"(
#undef ps
struct MaterialLegacyOutput {
    float4 diffuse:SV_Target0;float4 specular:SV_Target1;float4 normal:SV_Target2;
    float4 emissive:SV_Target3;float4 geometry:SV_Target4;
};
MaterialLegacyOutput ps(VSOut input,uint primitive:SV_PrimitiveID) {
    PSOut canonical=firedodoCanonicalLegacyPS(input);MaterialLegacyOutput output;
    output.diffuse=canonical.diffuse;output.specular=canonical.specular;output.normal=canonical.normal;output.emissive=0;
    float2 gradient=float2(ddx_fine(input.position.z),ddy_fine(input.position.z));uint base=(uint)skinData.z;uint triangleId=base+primitive;
    bool valid=all(isfinite(gradient))&&isfinite(input.position.z)&&input.position.z>=0&&input.position.z<=1&&base>=1&&triangleId>=base&&triangleId<=16777216;
    output.geometry=valid?float4(gradient,(float)triangleId,1):float4(0,0,0,0);return output;
}
)";
    return shader;
}

// Only this source profile adds metadata as MRT4 and shares the impostor D24.
// The ordinary LegacyMaterialGraphicsPipeline keeps its original D32/MRT ABI.
class ImpostorMaterialLegacyPipeline
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::vector<Com<ID3D12PipelineState>> mPipelines;
    Com<ID3DBlob> mPixel;
public:
    ID3D12RootSignature* root() const {return mRoot.Get();}
    ID3D12PipelineState* pipeline(std::size_t draw) const {return draw<mPipelines.size()?mPipelines[draw].Get():nullptr;}
    ID3DBlob* pixelShaderBytecode() const {return mPixel.Get();}
    const std::string& pixelShaderSource() const {return nativeImpostorMaterialLegacyShader();}
    HRESULT create(ID3D12Device* device,const LegacyMaterialSnapshot& source,const std::vector<ImpostorMaterialLegacyDraw>& proofs,
        std::string* diagnostic=nullptr)
    {
        if(diagnostic)diagnostic->clear();if(mRoot)return E_UNEXPECTED;
        if(!device || !source.ready() || source.draws().size()!=proofs.size())return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto report=[&](HRESULT hr){if(FAILED(hr)&&diagnostic&&error)diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return hr;};
        const auto& shader=nativeImpostorMaterialLegacyShader();
        HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-impostor-material-legacy",nullptr,nullptr,"vs","vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr))return report(hr);
        error.Reset();hr=D3DCompile(shader.data(),shader.size(),"native-impostor-material-legacy",nullptr,nullptr,"ps","ps_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);if(FAILED(hr))return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,3,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,512,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;roots[0].Descriptor={0,0};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at){roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at+1].DescriptorTable={1,&ranges[at]};roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[3].Descriptor={3,0};roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        const D3D12_ROOT_SIGNATURE_DESC description={4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();hr=D3D12SerializeRootSignature(&description,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr))return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)+sizeof(std::array<float,2>)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,uv)+2*sizeof(std::array<float,2>)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(LegacyMaterialVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
        for(const auto& proof:proofs) {
            const auto& captured=proof.state;if(!captured.valid())return E_INVALIDARG;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={};state.pRootSignature=mRoot.Get();state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            state.InputLayout={input,8};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            state.RasterizerState.FrontCounterClockwise=captured.frontFace!=0x0901?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;state.NumRenderTargets=5;
            for(unsigned plane=0;plane<5;++plane){auto& blend=state.BlendState.RenderTarget[plane];blend.BlendEnable=FALSE;blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;state.RTVFormats[plane]=plane<4?config.format(plane):impostorGeometryMetadataFormat;}
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;state.DepthStencilState.DepthEnable=TRUE;state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            Com<ID3D12PipelineState> pipeline;hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));if(FAILED(hr))return hr;mPipelines.push_back(std::move(pipeline));
        }
        mPixel=pixel;return S_OK;
    }
};

// Source-only PSO. The ordinary PbrMeshGraphicsPipeline retains its D32 and
// four-MRT contract. Here metadata is a fifth target sharing source D24.
class ImpostorMaterialPbrPipeline
{
    template<class T>using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::vector<Com<ID3D12PipelineState>> mPipelines;
    Com<ID3DBlob> mPixel;
public:
    ID3D12RootSignature* root() const {return mRoot.Get();}
    ID3D12PipelineState* pipeline(std::size_t draw) const {return draw<mPipelines.size()?mPipelines[draw].Get():nullptr;}
    ID3DBlob* pixelShaderBytecode() const {return mPixel.Get();}
    const std::string& pixelShaderSource() const {return nativeImpostorMaterialPbrShader();}
    HRESULT create(ID3D12Device* device,const PbrMeshSnapshot& source,const std::vector<ImpostorMaterialPbrDraw>& proofs,
        std::string* diagnostic=nullptr)
    {
        if(diagnostic)diagnostic->clear();if(mRoot)return E_UNEXPECTED;
        if(!device || !source.ready() || source.draws().size()!=proofs.size())return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto report=[&](HRESULT hr){if(FAILED(hr)&&diagnostic&&error)diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return hr;};
        const auto& shader=nativeImpostorMaterialPbrShader();
        HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-impostor-material-pbr",nullptr,nullptr,"vs","vs_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr))return report(hr);
        error.Reset();hr=D3DCompile(shader.data(),shader.size(),"native-impostor-material-pbr",nullptr,nullptr,"ps","ps_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);if(FAILED(hr))return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,512,0,0,0}};
        D3D12_ROOT_PARAMETER roots[4]={};roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;roots[0].Descriptor={0,0};roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at){roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at+1].DescriptorTable={1,&ranges[at]};roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;}
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;roots[3].Descriptor={4,0};roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        const D3D12_ROOT_SIGNATURE_DESC description={4,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();hr=D3D12SerializeRootSignature(&description,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr))return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr))return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(PbrMeshVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TANGENT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,tangent)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(PbrMeshVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
        for(const auto& proof:proofs) {
            const auto& captured=proof.state;if(!captured.valid())return E_INVALIDARG;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={};state.pRootSignature=mRoot.Get();state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            state.InputLayout={input,6};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            state.RasterizerState.FrontCounterClockwise=captured.frontFace!=0x0901?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;state.NumRenderTargets=5;
            for(unsigned plane=0;plane<5;++plane){auto& blend=state.BlendState.RenderTarget[plane];blend.BlendEnable=FALSE;blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;state.RTVFormats[plane]=plane<4?config.format(plane):impostorGeometryMetadataFormat;}
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;state.DepthStencilState.DepthEnable=TRUE;state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            Com<ID3D12PipelineState> pipeline;hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));if(FAILED(hr))return hr;mPipelines.push_back(std::move(pipeline));
        }
        mPixel=pixel;return S_OK;
    }
};

// The SIMPLE and avatar source-only PSOs below reuse their established root,
// vertex, blend and raster contracts, adding emissive0 and moving metadata4.
class ImpostorMaterialSimplePipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    std::vector<Com<ID3D12PipelineState>> mPipelines;
    std::string mShader;
    Com<ID3DBlob> mPixel;
public:
    static constexpr unsigned samplingRoot=4;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline(std::size_t draw) const { return draw<mPipelines.size()?mPipelines[draw].Get():nullptr; }
    const std::string& pixelShaderSource() const { return mShader; }
    ID3DBlob* pixelShaderBytecode() const { return mPixel.Get(); }
    HRESULT create(ID3D12Device* device,const ImpostorMeshSourcePacket& source,std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();if(mRoot) return E_UNEXPECTED;
        if(!device || !source.valid()) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,maskPixel,error,serialized;
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr)&&diagnostic&&error) diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());return hr;
        };
        // Physical Y reflection already restores GL quad-row orientation, so
        // canonical implicit derivatives are authoritative. The dedicated b1
        // constant is reserved for this profile's source extent; alphaData.z
        // remains the real object palette size for all skinned invocations.
        mShader=std::string(nativeImpostorMaterialSimpleShader())+
            "\ncbuffer ImpostorMeshSourceSampling:register(b1) { float sourcePackedViewport; };\n";
        const D3D_SHADER_MACRO opaque[]={{"FIREDODO_OPAQUE_SIMPLE","1"},{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
        HRESULT hr=D3DCompile(mShader.data(),mShader.size(),"native-impostor-mesh-source",opaque,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);if(FAILED(hr)) return report(hr);
        error.Reset();hr=D3DCompile(mShader.data(),mShader.size(),"native-impostor-mesh-source",opaque,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);if(FAILED(hr)) return report(hr);
        const bool masked=std::any_of(source.draws.begin(),source.draws.end(),[](const ImpostorMeshSourceDraw& draw){return draw.family==ImpostorMeshSourceFamily::Mask;});
        if(masked) {
            const D3D_SHADER_MACRO mask[]={{"FIREDODO_MESH_SKINNING","1"},{nullptr,nullptr}};
            error.Reset();hr=D3DCompile(mShader.data(),mShader.size(),"native-impostor-mesh-mask-source",mask,nullptr,
                "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&maskPixel,&error);if(FAILED(hr)) return report(hr);
        }
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[5]={};
        roots[GrassGraphicsPipeline::constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[GrassGraphicsPipeline::constantRoot].Constants={0,0,GrassGraphicsPipeline::constantWords};
        roots[GrassGraphicsPipeline::constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at) {
            roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;roots[at+1].DescriptorTable={1,&ranges[at]};
            roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        roots[GrassGraphicsPipeline::skinRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        roots[GrassGraphicsPipeline::skinRoot].Descriptor={1,0};roots[GrassGraphicsPipeline::skinRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        roots[samplingRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;roots[samplingRoot].Constants={1,0,1};
        roots[samplingRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        static_assert(GrassGraphicsPipeline::constantWords+1+1+2+1<=64,"Mesh source root arguments remain within D3D12's64 DWORD bound");
        const D3D12_ROOT_SIGNATURE_DESC root={5,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        TerrainPipelineConfig config;config.layout=CloudTargetLayout::ViewerHDR;config.emissive=true;
        for(const auto& draw:source.draws) {
            const auto& captured=draw.state;auto* shader=draw.family==ImpostorMeshSourceFamily::Mask?maskPixel.Get():pixel.Get();
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={};state.pRootSignature=mRoot.Get();
            state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};state.PS={shader->GetBufferPointer(),shader->GetBufferSize()};
            state.InputLayout={layout,5};state.SampleMask=UINT_MAX;state.SampleDesc.Count=1;
            state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:(captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT);
            state.RasterizerState.FrontCounterClockwise=captured.frontFace!=0x0901?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;state.NumRenderTargets=5;
            for(unsigned plane=0;plane<5;++plane) {
                auto& blend=state.BlendState.RenderTarget[plane];blend.BlendEnable=FALSE;
                blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
                blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
                state.RTVFormats[plane]=plane<4?config.format(plane):impostorGeometryMetadataFormat;
            }
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;state.DepthStencilState.DepthEnable=TRUE;
            state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
            Com<ID3D12PipelineState> pipeline;hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));if(FAILED(hr)) return hr;
            mPipelines.push_back(std::move(pipeline));
        }
        mPixel=std::move(pixel);return S_OK;
    }
};


class ImpostorMaterialAvatarPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct Pipeline { AvatarDrawState state; Com<ID3D12PipelineState> value; };
    Com<ID3D12RootSignature> mRoot;
    std::vector<Pipeline> mPipelines;
    Com<ID3DBlob> mPixelShader;
    std::string mPixelShaderSource;
    ImpostorSourceSamplingPolicy mSamplingPolicy=ImpostorSourceSamplingPolicy::CanonicalReference;
    bool mSourceRasterGeometry=false;
public:
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ImpostorSourceSamplingPolicy samplingPolicy() const { return mSamplingPolicy; }
    const std::string& pixelShaderSource() const { return mPixelShaderSource; }
    ID3DBlob* pixelShaderBytecode() const { return mPixelShader.Get(); }
    bool sourceRasterGeometry() const { return mSourceRasterGeometry; }
    ID3D12PipelineState* pipeline(const AvatarDrawState& state) const {
        for(const auto& item:mPipelines) if(sameAvatarPipelineState(item.state,state)) return item.value.Get();
        return nullptr;
    }
    HRESULT create(ID3D12Device* device,const AvatarSnapshot& source,std::string* diagnostic=nullptr,
        ImpostorSourceSamplingPolicy requested=ImpostorSourceSamplingPolicy::Auto,float sourceRasterViewport=0.f,
        DXGI_FORMAT colorFormat=DXGI_FORMAT_UNKNOWN,bool mirroredSource=false)
    {
        if(diagnostic) diagnostic->clear();
        if(mRoot) return E_UNEXPECTED;
        if(!device || !AvatarGraphicsPipeline::validStates(source) || !validImpostorSourceSamplingPolicy(requested)) return E_INVALIDARG;
        TerrainPipelineConfig canonical; canonical.layout=CloudTargetLayout::ViewerHDR; canonical.emissive=true;
        canonical.colorFormat=colorFormat; if(!canonical.valid()) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,geometry,error,serialized;
        const bool sourceRaster=std::all_of(source.states().begin(),source.states().end(),
            [](const AvatarDrawState& state) { return state.scope==AvatarDrawScope::ImpostorGeneration; });
        std::uint32_t sourceWidth=0,sourceHeight=0;
        const bool mirrorViewportSnap=sourceRasterViewport>0.f &&
            decodeImpostorAvatarRasterViewport(sourceRasterViewport,sourceWidth,sourceHeight);
        if(mirroredSource && (!sourceRaster || (sourceRasterViewport!=0.f && !mirrorViewportSnap))) return E_INVALIDARG;
        const auto effective=selectImpostorSourceSamplingPolicy(requested,sourceRaster,sourceRasterViewport,mirroredSource);
        const auto shader=nativeImpostorMaterialAvatarShader(effective);
        const auto report=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostic && error)
                diagnostic->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        // Compile exactly the canonical vertex source independently of the
        // metadata pixel wrapper and the separately compiled geometry stage.
        const auto* canonicalVertex=nativeAvatarShader();
        HRESULT hr=D3DCompile(canonicalVertex,std::strlen(canonicalVertex),"native-system-avatar",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return report(hr);
        {
            struct PixelCache {
                struct Entry { ImpostorSourceSamplingPolicy policy=ImpostorSourceSamplingPolicy::CanonicalReference;
                    std::string source; Com<ID3DBlob> shader; };
                std::mutex mutex; std::array<Entry,2> entries;
            };
            static PixelCache cache;
            std::lock_guard<std::mutex> lock(cache.mutex);
            const auto slot=effective==ImpostorSourceSamplingPolicy::QuadBottomRowNativeV1?1u:0u;
            auto& entry=cache.entries[slot];
            if(entry.shader && entry.policy==effective && entry.source==shader) pixel=entry.shader;
            else {
                error.Reset(); hr=D3DCompile(shader.data(),shader.size(),"native-impostor-geometry-avatar",nullptr,nullptr,
                    "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return report(hr);
                entry.policy=effective; entry.source=shader; entry.shader=pixel;
            }
        }
        if(sourceRaster) {
            struct GeometryCache { std::mutex mutex; std::string source; Com<ID3DBlob> shader; };
            static GeometryCache cache;
            const auto geometrySource=mirroredSource?nativeImpostorMirroredAvatarRasterGeometryShader(false,mirrorViewportSnap):
                nativeImpostorAvatarRasterGeometryShader();
            std::lock_guard<std::mutex> lock(cache.mutex);
            if(cache.shader && cache.source==geometrySource) geometry=cache.shader;
            else {
                error.Reset(); hr=D3DCompile(geometrySource.data(),geometrySource.size(),"native-impostor-avatar-raster",
                    nullptr,nullptr,"gs","gs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&geometry,&error);
                if(FAILED(hr)) return report(hr);
                cache.source=geometrySource; cache.shader=geometry;
            }
        }
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                                        {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0}};
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[0].Descriptor={0,0};
        roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        for(unsigned at=0;at<2;++at) {
            roots[at+1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            roots[at+1].DescriptorTable={1,&ranges[at]}; roots[at+1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        const D3D12_ROOT_SIGNATURE_DESC root={3,roots,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&mRoot));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,weight)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,clothing)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& captured:source.states()) {
            if(pipeline(captured)) continue;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=mRoot.Get();
            state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
            if(geometry) state.GS={geometry->GetBufferPointer(),geometry->GetBufferSize()};
            state.InputLayout={input,5}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
            state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.DepthClipEnable=TRUE;
            state.RasterizerState.CullMode=!captured.cullEnabled?D3D12_CULL_MODE_NONE:
                captured.cullFace==0x0405?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
            state.RasterizerState.FrontCounterClockwise=(captured.frontFace==0x0901)!=mirroredSource?TRUE:FALSE;
            state.BlendState.IndependentBlendEnable=TRUE;
            for(unsigned plane=0;plane<4;++plane) {
                const auto& original=captured.blends[plane]; auto& blend=state.BlendState.RenderTarget[plane];
                blend.BlendEnable=original.enabled;
                blend.SrcBlend=AvatarGraphicsPipeline::blendFactor(original.sourceRgb,false);
                blend.DestBlend=AvatarGraphicsPipeline::blendFactor(original.destinationRgb,false);
                blend.SrcBlendAlpha=AvatarGraphicsPipeline::blendFactor(original.sourceAlpha,true);
                blend.DestBlendAlpha=AvatarGraphicsPipeline::blendFactor(original.destinationAlpha,true);
                blend.BlendOp=AvatarGraphicsPipeline::blendEquation(original.equationRgb);
                blend.BlendOpAlpha=AvatarGraphicsPipeline::blendEquation(original.equationAlpha);
                if(blend.BlendOp==D3D12_BLEND_OP_MIN || blend.BlendOp==D3D12_BLEND_OP_MAX)
                    blend.SrcBlend=blend.DestBlend=D3D12_BLEND_ONE;
                if(blend.BlendOpAlpha==D3D12_BLEND_OP_MIN || blend.BlendOpAlpha==D3D12_BLEND_OP_MAX)
                    blend.SrcBlendAlpha=blend.DestBlendAlpha=D3D12_BLEND_ONE;
                blend.RenderTargetWriteMask=captured.colorWriteMasks[plane]; state.RTVFormats[plane]=canonical.format(plane);
            }
            auto& metadata=state.BlendState.RenderTarget[4]; metadata.BlendEnable=FALSE;
            metadata.SrcBlend=metadata.SrcBlendAlpha=D3D12_BLEND_ONE;
            metadata.DestBlend=metadata.DestBlendAlpha=D3D12_BLEND_ZERO;
            metadata.BlendOp=metadata.BlendOpAlpha=D3D12_BLEND_OP_ADD;
            metadata.RenderTargetWriteMask=captured.depthTest && captured.depthWrite?D3D12_COLOR_WRITE_ENABLE_ALL:0;
            state.RTVFormats[4]=impostorGeometryMetadataFormat; state.NumRenderTargets=5;
            state.DepthStencilState.DepthEnable=captured.depthTest;
            state.DepthStencilState.DepthWriteMask=captured.depthTest && captured.depthWrite?
                D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            state.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(captured.depthFunction-0x0200+1);
            state.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT;
            Pipeline candidate; candidate.state=captured;
            hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&candidate.value)); if(FAILED(hr)) return hr;
            mPipelines.push_back(std::move(candidate));
        }
        mPixelShader=pixel; mPixelShaderSource=shader; mSamplingPolicy=effective; mSourceRasterGeometry=sourceRaster;
        return S_OK;
    }
};
}
