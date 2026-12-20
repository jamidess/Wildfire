// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_sampler.h"
#include "firedodo_native_sky_star_raster.h"
#include "firedodo_native_cloud_pipeline.h"
#include "firedodo_native_sky_texture.h"
#include <cmath>

namespace firedodo_native
{
inline D3D12_STATIC_SAMPLER_DESC makeSkyStarStaticSampler(const D3D12_SAMPLER_DESC& source)
{
    D3D12_STATIC_SAMPLER_DESC sampler={};
    sampler.Filter=source.Filter; sampler.AddressU=source.AddressU; sampler.AddressV=source.AddressV;
    sampler.AddressW=source.AddressW; sampler.MipLODBias=source.MipLODBias;
    sampler.MaxAnisotropy=source.MaxAnisotropy; sampler.ComparisonFunc=source.ComparisonFunc;
    sampler.BorderColor=D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
    sampler.MinLOD=source.MinLOD; sampler.MaxLOD=source.MaxLOD;
    sampler.ShaderRegister=0; sampler.RegisterSpace=0; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    return sampler;
}

inline D3D12_STATIC_SAMPLER_DESC makeSkyStarStaticSampler(const SkyTextureSnapshot& source)
{
    D3D12_SAMPLER_DESC sampler={};
    sampler.Filter=skyTextureNativeFilter(source.filter);
    const auto address=[](SkyTextureWrap wrap) {
        return wrap==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
            wrap==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    };
    sampler.AddressU=address(source.u); sampler.AddressV=address(source.v);
    sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sampler.MaxAnisotropy=1;
    sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    sampler.MaxLOD=skyTextureNativeMaxLOD(source.filter,source.mips.size());
    return makeSkyStarStaticSampler(sampler);
}

struct SkyStarPipelineConfig
{
    CloudTargetLayout layout=CloudTargetLayout::ViewerHDR;
    bool emissive=false,blend=true,additive=false,depth=true,writeDepth=false,colorOnly=false;
    bool preserveEmissiveAlpha=false;
    unsigned targets() const { return colorOnly?1:emissive?4:3; }
    DXGI_FORMAT format(unsigned n) const
    {
        if(n>=targets()) return DXGI_FORMAT_UNKNOWN;
        if(layout==CloudTargetLayout::FloatDiagnostic) return DXGI_FORMAT_R32G32B32A32_FLOAT;
        if(n==2) return layout==CloudTargetLayout::ViewerHDR?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R10G10B10A2_UNORM;
        if(n==3 && layout==CloudTargetLayout::ViewerHDR) return DXGI_FORMAT_R16G16B16A16_FLOAT;
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    bool valid() const
    {
        return static_cast<unsigned>(layout)<=static_cast<unsigned>(CloudTargetLayout::ViewerLDR) &&
            (!additive || blend) &&
            (!colorOnly || (!emissive && layout==CloudTargetLayout::FloatDiagnostic)) &&
            (!preserveEmissiveAlpha || (emissive && layout==CloudTargetLayout::ViewerHDR));
    }
};

// Immutable root signature and PSO.  It owns no frame resources, queue or
// waits, and may be retained across every compatible star draw.
class SkyStarGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    SkyStarPipelineConfig mConfig;
public:
    static constexpr unsigned matrixRoot=0,parameterRoot=1,textureRoot=2;
    SkyStarGraphicsPipeline()=default;
    SkyStarGraphicsPipeline(const SkyStarGraphicsPipeline&)=delete;
    SkyStarGraphicsPipeline& operator=(const SkyStarGraphicsPipeline&)=delete;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    const SkyStarPipelineConfig& config() const { return mConfig; }
    HRESULT create(ID3D12Device* device,const SkyStarPipelineConfig& config,
        const D3D12_STATIC_SAMPLER_DESC& sampler,std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mPipeline) return E_UNEXPECTED;
        if(!device || !config.valid() || sampler.ShaderRegister!=0 || sampler.RegisterSpace!=0 ||
            sampler.ShaderVisibility!=D3D12_SHADER_VISIBILITY_PIXEL ||
            (sampler.Filter!=D3D12_FILTER_MIN_MAG_MIP_POINT &&
             sampler.Filter!=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT &&
             sampler.Filter!=D3D12_FILTER_MIN_MAG_MIP_LINEAR && sampler.Filter!=D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR) ||
            (sampler.AddressU!=D3D12_TEXTURE_ADDRESS_MODE_WRAP && sampler.AddressU!=D3D12_TEXTURE_ADDRESS_MODE_CLAMP) ||
            (sampler.AddressV!=D3D12_TEXTURE_ADDRESS_MODE_WRAP && sampler.AddressV!=D3D12_TEXTURE_ADDRESS_MODE_CLAMP) ||
            sampler.AddressW!=D3D12_TEXTURE_ADDRESS_MODE_CLAMP || sampler.MaxAnisotropy!=1 ||
            sampler.ComparisonFunc!=D3D12_COMPARISON_FUNC_ALWAYS || sampler.MinLOD!=0 || sampler.MipLODBias!=0 ||
            !std::isfinite(sampler.MaxLOD) || sampler.MaxLOD<0 || sampler.MaxLOD>13) return E_INVALIDARG;
        const auto shader=skyStarRasterShader(config.emissive,config.colorOnly);
        Com<ID3DBlob> vs,ps,error,serialized;
        auto report=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; };
        HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-sky-star",nullptr,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error);
        if(FAILED(hr)) return report(hr); error.Reset();
        hr=D3DCompile(shader.data(),shader.size(),"native-sky-star",nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error);
        if(FAILED(hr)) return report(hr);
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        D3D12_ROOT_PARAMETER roots[3]={};
        roots[matrixRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[matrixRoot].Constants={0,0,32}; roots[matrixRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        roots[parameterRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[parameterRoot].Constants={1,0,4}; roots[parameterRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&range}; roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd={3,roots,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
        pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pd.InputLayout={layout,3}; pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1;
        pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable=TRUE; pd.NumRenderTargets=config.targets(); pd.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned n=0;n<pd.NumRenderTargets;++n) {
            pd.RTVFormats[n]=config.format(n); auto& blend=pd.BlendState.RenderTarget[n];
            blend.RenderTargetWriteMask=n==3 && config.layout!=CloudTargetLayout::FloatDiagnostic &&
                !config.preserveEmissiveAlpha?7:D3D12_COLOR_WRITE_ENABLE_ALL;
            blend.BlendEnable=config.blend; blend.SrcBlend=D3D12_BLEND_SRC_ALPHA;
            blend.SrcBlendAlpha=config.preserveEmissiveAlpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA;
            blend.DestBlend=config.additive?D3D12_BLEND_ONE:D3D12_BLEND_INV_SRC_ALPHA;
            blend.DestBlendAlpha=config.preserveEmissiveAlpha?D3D12_BLEND_INV_SRC_ALPHA:
                (config.additive?D3D12_BLEND_ONE:D3D12_BLEND_INV_SRC_ALPHA);
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        }
        if(config.depth) {
            pd.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; pd.DepthStencilState.DepthEnable=TRUE;
            pd.DepthStencilState.DepthWriteMask=config.writeDepth?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        }
        Com<ID3D12PipelineState> pipeline; hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline));
        if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline); mConfig=config; return S_OK;
    }
};
}
