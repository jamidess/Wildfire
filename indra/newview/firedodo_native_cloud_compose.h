// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_snapshot.h"
#include "firedodo_native_shader_cache.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
// One-frame D3D12 consumer for an owned deferred-cloud snapshot. It adds the
// RGBA16F emissive plane to an RGBA16F native scene color target while keeping
// destination alpha untouched. Both resources must be retained by the caller
// until the command list retires. The source enters and leaves in COPY_SOURCE;
// the destination enters and leaves in RENDER_TARGET. No submission or wait.
class CloudEmissiveComposer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
public:
    static constexpr unsigned maxLayers=5;
    enum class Mode
    {
        AdditivePremultiplied,
        AlphaOverStraight,
        AlphaOverPremultiplied
    };
private:
    Com<IUnknown> mDevice;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mAdditivePipeline,mAlphaOverPipeline;
    Com<ID3D12DescriptorHeap> mSrv;
    Com<ID3D12DescriptorHeap> mRtv;
    unsigned mSrvStride=0,mRecorded=0;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12Resource* resource) const
    {
        if(!resource || !mDevice) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return SUCCEEDED(resource->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
public:
    CloudEmissiveComposer()=default;
    CloudEmissiveComposer(const CloudEmissiveComposer&)=delete;
    CloudEmissiveComposer& operator=(const CloudEmissiveComposer&)=delete;
    CloudEmissiveComposer(CloudEmissiveComposer&&)=default;
    CloudEmissiveComposer& operator=(CloudEmissiveComposer&&)=default;

    HRESULT create(ID3D12Device* device)
    {
        if(!device) return E_INVALIDARG;
        if(mAdditivePipeline || mAlphaOverPipeline) return E_UNEXPECTED;
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        const char shader[] = R"(
Texture2D<float4> sourceTexture : register(t0);
SamplerState sourceSampler : register(s0);
cbuffer Composition : register(b0) { uint premultiplyAlpha; };
struct V { float4 position:SV_Position; float2 uv:TEXCOORD0; };
V vs(uint id:SV_VertexID) {
    float2 uv=float2((id<<1)&2,id&2);
    V o; o.position=float4(uv*float2(2,-2)+float2(-1,1),0,1); o.uv=uv; return o;
}
float4 ps(V input):SV_Target {
    float4 color=sourceTexture.SampleLevel(sourceSampler,input.uv,0);
    if(premultiplyAlpha!=0) {
        color.a=saturate(color.a);
        color.rgb*=color.a;
    }
    return color;
}
)";
        Com<ID3DBlob> vs,ps,error,serialized;
        hr=D3DCompile(shader,sizeof(shader)-1,"native-cloud-emissive",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error);
        if(FAILED(hr)) return hr;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,"native-cloud-emissive",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        D3D12_ROOT_PARAMETER parameters[2]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable={1,&range};
        parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants={0,0,1};
        parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC sampler={};
        sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        sampler.MaxLOD=0; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={2,parameters,1,&sampler,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline={};
        pipeline.pRootSignature=root.Get();
        pipeline.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        pipeline.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pipeline.SampleMask=UINT_MAX; pipeline.SampleDesc.Count=1;
        pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipeline.RasterizerState.DepthClipEnable=TRUE;
        auto& blend=pipeline.BlendState.RenderTarget[0];
        blend.BlendEnable=TRUE;
        blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ONE;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
        blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED |
            D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE;
        pipeline.NumRenderTargets=1;
        pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Com<ID3D12PipelineState> additive,alphaOver;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&additive));
        if(FAILED(hr)) return hr;
        blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_INV_SRC_ALPHA;
        blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&alphaOver));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.NumDescriptors=maxLayers; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> srv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srv));
        if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv));
        if(FAILED(hr)) return hr;
        mDevice=std::move(identity); mRoot=std::move(root);
        mAdditivePipeline=std::move(additive); mAlphaOverPipeline=std::move(alphaOver);
        mSrv=std::move(srv); mRtv=std::move(rtv);
        mSrvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,const CloudOutputSnapshot& snapshot,
        ID3D12Resource* destination,unsigned width,unsigned height,
        Mode mode=Mode::AdditivePremultiplied)
    {
        if(!mAdditivePipeline || !mAlphaOverPipeline || mRecorded>=maxLayers)
            return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || snapshot.count()!=4 ||
            !destination || !width || !height || width>4096 || height>4096) return E_INVALIDARG;
        auto* source=snapshot.resource(3);
        if(!sameDevice(source) || !sameDevice(destination)) return E_INVALIDARG;
        const auto sourceDesc=source->GetDesc(),destinationDesc=destination->GetDesc();
        const auto valid=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D &&
                desc.Width==width && desc.Height==height && desc.DepthOrArraySize==1 &&
                desc.MipLevels==1 && desc.SampleDesc.Count==1 &&
                desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
        };
        if(!valid(sourceDesc) || !valid(destinationDesc) ||
            !(destinationDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return E_INVALIDARG;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv={};
        srv.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels=1;
        Com<ID3D12Device> device;
        HRESULT hr=source->GetDevice(IID_PPV_ARGS(&device));
        if(FAILED(hr)) return hr;
        auto srvCpu=mSrv->GetCPUDescriptorHandleForHeapStart();
        srvCpu.ptr+=std::size_t(mRecorded)*mSrvStride;
        device->CreateShaderResourceView(source,&srv,srvCpu);
        device->CreateRenderTargetView(destination,nullptr,mRtv->GetCPUDescriptorHandleForHeapStart());
        transition(list,source,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()};
        list->SetDescriptorHeaps(1,heaps);
        const bool alphaOver=mode!=Mode::AdditivePremultiplied;
        list->SetPipelineState(alphaOver?mAlphaOverPipeline.Get():mAdditivePipeline.Get());
        list->SetGraphicsRootSignature(mRoot.Get());
        auto srvGpu=mSrv->GetGPUDescriptorHandleForHeapStart();
        srvGpu.ptr+=std::uint64_t(mRecorded)*mSrvStride;
        list->SetGraphicsRootDescriptorTable(0,srvGpu);
        const unsigned premultiply=mode==Mode::AlphaOverStraight?1u:0u;
        list->SetGraphicsRoot32BitConstant(1,premultiply,0);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        ++mRecorded; return S_OK;
    }

    // The owner may recycle the descriptor heaps only after the command list
    // containing record() has retired on the GPU. Fence validation deliberately
    // belongs to that higher-level owner.
    HRESULT recycle()
    {
        if(!mAdditivePipeline || !mAlphaOverPipeline || !mRecorded) return E_UNEXPECTED;
        mRecorded=0; return S_OK;
    }
    bool recorded() const { return mRecorded!=0; }
};
}
