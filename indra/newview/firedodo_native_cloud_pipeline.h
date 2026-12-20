// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_raster.h"
#include "firedodo_native_sky_geometry.h"
#include "firedodo_native_shader_cache.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstddef>

namespace firedodo_native
{
enum class CloudTargetLayout { FloatDiagnostic, ViewerHDR, ViewerLDR };
struct CloudPipelineConfig
{
    CloudTargetLayout layout=CloudTargetLayout::ViewerHDR;
    bool emissive=false,blend=true,depth=true,writeDepth=true;
    bool colorOnly=false,fixedLod=false; // Explicit diagnostic variants.
    // Private typed-scene producers need the fragment coverage after their
    // draw has retired so the later whole-scene owner can reproduce the
    // viewer's ordered alpha/additive composition.  The normal deferred
    // diagnostic keeps the viewer-compatible RGB-only emissive attachment.
    bool preserveEmissiveAlpha=false;
    unsigned targets() const { return colorOnly?1:emissive?4:3; }
    DXGI_FORMAT format(unsigned n) const {
        if(n>=targets()) return DXGI_FORMAT_UNKNOWN;
        if(layout==CloudTargetLayout::FloatDiagnostic) return DXGI_FORMAT_R32G32B32A32_FLOAT;
        if(n==2) return layout==CloudTargetLayout::ViewerHDR?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R10G10B10A2_UNORM;
        if(n==3 && layout==CloudTargetLayout::ViewerHDR) return DXGI_FORMAT_R16G16B16A16_FLOAT;
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    bool valid() const {
        return static_cast<unsigned>(layout)<=static_cast<unsigned>(CloudTargetLayout::ViewerLDR) &&
            (!colorOnly || (!emissive && layout==CloudTargetLayout::FloatDiagnostic)) &&
            (!preserveEmissiveAlpha || (emissive && layout==CloudTargetLayout::ViewerHDR));
    }
};
// Immutable GPU pipeline owner. No viewer globals, replay input, command queue,
// waits or readback. Caller retains this owner through all submitted consumers.
class CloudGraphicsPipeline
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    CloudPipelineConfig mConfig;
public:
    static constexpr unsigned textureRoot=0,transformRoot=1,parameterRoot=2;
    CloudGraphicsPipeline()=default;
    CloudGraphicsPipeline(const CloudGraphicsPipeline&)=delete;
    CloudGraphicsPipeline& operator=(const CloudGraphicsPipeline&)=delete;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    const CloudPipelineConfig& config() const { return mConfig; }
    HRESULT create(ID3D12Device* device,const CloudPipelineConfig& config,
        const D3D12_STATIC_SAMPLER_DESC (&samplers)[2],std::string* diagnostics=nullptr)
    {
        if(diagnostics) diagnostics->clear();
        if(mPipeline) return E_UNEXPECTED;
        if(!device || !config.valid()) return E_INVALIDARG;
        for(unsigned n=0;n<2;++n) {
            const auto& s=samplers[n];
            if(s.ShaderRegister!=n || s.RegisterSpace!=0 || s.ShaderVisibility!=D3D12_SHADER_VISIBILITY_ALL ||
                (s.Filter!=D3D12_FILTER_MIN_MAG_MIP_POINT && s.Filter!=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT && s.Filter!=D3D12_FILTER_MIN_MAG_MIP_LINEAR && s.Filter!=D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR) ||
                (s.AddressU!=D3D12_TEXTURE_ADDRESS_MODE_WRAP && s.AddressU!=D3D12_TEXTURE_ADDRESS_MODE_CLAMP) ||
                (s.AddressV!=D3D12_TEXTURE_ADDRESS_MODE_WRAP && s.AddressV!=D3D12_TEXTURE_ADDRESS_MODE_CLAMP) ||
                s.AddressW!=D3D12_TEXTURE_ADDRESS_MODE_CLAMP || s.MaxAnisotropy!=1 || s.ComparisonFunc!=D3D12_COMPARISON_FUNC_ALWAYS ||
                s.MinLOD!=0 || s.MipLODBias!=0 || !std::isfinite(s.MaxLOD) || s.MaxLOD<0 || s.MaxLOD>13) return E_INVALIDARG;
        }
        auto shader=cloudRasterShader(config.emissive,config.colorOnly);
        if(config.fixedLod) shader.erase(0,std::strlen("#define CLOUD_IMPLICIT_LOD\n"));
        Com<ID3DBlob> vs,ps,error,serialized;
        auto report=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error) diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize()); return hr; };
        HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-cloud",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error);
        if(FAILED(hr)) return report(hr);
        error.Reset();
        hr=D3DCompile(shader.data(),shader.size(),"native-cloud",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error);
        if(FAILED(hr)) return report(hr);
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,0,0,0};
        D3D12_ROOT_PARAMETER parameters[3]={};
        parameters[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; parameters[textureRoot].DescriptorTable={1,&range};
        parameters[transformRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[transformRoot].Constants.Num32BitValues=16; parameters[transformRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        parameters[parameterRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; parameters[parameterRoot].Descriptor.ShaderRegister=2;
        D3D12_ROOT_SIGNATURE_DESC rd={3,parameters,2,samplers,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rd,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)); if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd={}; pd.pRootSignature=root.Get();
        pd.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; pd.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pd.SampleMask=UINT_MAX; pd.SampleDesc.Count=1; pd.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; pd.RasterizerState.DepthClipEnable=TRUE;
        pd.NumRenderTargets=config.targets(); pd.BlendState.IndependentBlendEnable=TRUE;
        for(unsigned n=0;n<pd.NumRenderTargets;++n) {
            pd.RTVFormats[n]=config.format(n); auto& blend=pd.BlendState.RenderTarget[n];
            blend.RenderTargetWriteMask=n==3 && config.layout!=CloudTargetLayout::FloatDiagnostic &&
                !config.preserveEmissiveAlpha?7:D3D12_COLOR_WRITE_ENABLE_ALL;
            blend.BlendEnable=config.blend; blend.SrcBlend=D3D12_BLEND_SRC_ALPHA;
            blend.SrcBlendAlpha=config.preserveEmissiveAlpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA;
            blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        }
        if(config.depth) {
            pd.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; pd.DepthStencilState.DepthEnable=TRUE;
            pd.DepthStencilState.DepthWriteMask=config.writeDepth?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
            pd.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        }
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(SkyVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        pd.InputLayout={layout,2}; Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&pd,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline); mConfig=config; return S_OK;
    }
};
}
