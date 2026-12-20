// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded pre-resolve colour preparation for native D3D12 scenes.
#pragma once
#include "firedodo_native_frame.h"
#include "firedodo_native_shader_cache.h"
#include <array>
#include <cmath>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace firedodo_native
{
enum class SceneColorPreparation : unsigned
{
    Clamp,
    LegacySkyGBuffer
};

class SceneColorPreprocessor
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned capacity=3;
    Com<IUnknown> mDeviceIdentity;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mSrv,mRtv;
    std::array<Com<ID3D12Resource>,capacity> mTargets;
    Extent mExtent{};
    SceneColorPreparation mPreparation=SceneColorPreparation::Clamp;
    float mSkyHdrScale=1.f;
    unsigned mSrvStride=0,mRtvStride=0;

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
        if(!resource || !mDeviceIdentity) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return SUCCEEDED(resource->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDeviceIdentity.Get();
    }
public:
    HRESULT create(ID3D12Device* device,Extent extent,
        SceneColorPreparation preparation=SceneColorPreparation::Clamp,
        float skyHdrScale=1.f)
    {
        if(!device || !extent.valid() || mRoot || mTargets[0] ||
           static_cast<unsigned>(preparation)>
               static_cast<unsigned>(SceneColorPreparation::LegacySkyGBuffer) ||
           !std::isfinite(skyHdrScale) || skyHdrScale<0.f || skyHdrScale>17.6f)
            return E_INVALIDARG;
        static const char shader[]=R"(
Texture2D<float4> image:register(t0);
cbuffer Preparation:register(b0) { uint preparation; float skyHdrScale; };
struct V { float4 position:SV_Position; };
V vs(uint id:SV_VertexID) {
    float2 p[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    V o; o.position=float4(p[id],0,1); return o;
}
float4 ps(float4 p:SV_Position):SV_Target {
    uint2 at=uint2(p.xy); float4 c=image.Load(int3(at,0));
    if(preparation==1) {
        c.rgb=max(c.rgb,0);
        float3 low=c.rgb/12.92;
        float3 high=pow((c.rgb+0.055)/1.055,2.4);
        c.rgb=float3(c.r<=0.04045?low.r:high.r,
            c.g<=0.04045?low.g:high.g,c.b<=0.04045?low.b:high.b)*skyHdrScale;
        // softenLightF applies clampHDRRange after its classic final_scale.
        c.rgb=float3(isinf(c.r)?1:c.r,isinf(c.g)?1:c.g,isinf(c.b)?1:c.b);
        c.rgb=float3(isnan(c.r)?0:c.r,isnan(c.g)?0:c.g,isnan(c.b)?0:c.b);
        c.rgb=clamp(c.rgb,0,11.2);
        return c;
    }
    return float4(saturate(c.rgb),c.a);
})";
        Com<ID3DBlob> vs,ps,error,signature;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,"native-scene-preprocess",nullptr,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error);
        if(FAILED(hr)) return hr;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,"native-scene-preprocess",nullptr,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error);
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        D3D12_ROOT_PARAMETER parameters[2]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable={1,&range};
        parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants={0,0,2};
        parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={2,parameters,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),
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
        pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipeline.NumRenderTargets=1; pipeline.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Com<ID3D12PipelineState> pso;
        hr=device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&pso));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.NumDescriptors=capacity; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> srv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srv));
        if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv));
        if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES properties={}; properties.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=extent.width; desc.Height=extent.height; desc.DepthOrArraySize=1;
        desc.MipLevels=1; desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        std::array<Com<ID3D12Resource>,capacity> targets;
        const unsigned rtvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        for(unsigned n=0;n<capacity;++n) {
            hr=device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&targets[n]));
            if(FAILED(hr)) return hr;
            auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=std::size_t(n)*rtvStride;
            device->CreateRenderTargetView(targets[n].Get(),nullptr,handle);
        }
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        mDeviceIdentity=std::move(identity); mRoot=std::move(root); mPipeline=std::move(pso);
        mSrv=std::move(srv); mRtv=std::move(rtv); mTargets=std::move(targets); mExtent=extent;
        mPreparation=preparation; mSkyHdrScale=skyHdrScale;
        mSrvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        mRtvStride=rtvStride; return S_OK;
    }

    HRESULT recordBefore(ID3D12GraphicsCommandList* list,ID3D12Resource* source,
        Id reservation,ID3D12Resource*& prepared)
    {
        prepared=nullptr;
        if(!mRoot || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           !reservation || reservation==invalidCompletion || !sameDevice(source)) return E_INVALIDARG;
        const auto desc=source->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=mExtent.width ||
           desc.Height!=mExtent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
           desc.SampleDesc.Count!=1 || desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT) return E_INVALIDARG;
        const unsigned slot=static_cast<unsigned>((reservation-1)%capacity);
        Com<ID3D12Device> device; HRESULT hr=source->GetDevice(IID_PPV_ARGS(&device));
        if(FAILED(hr)) return hr;
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels=1;
        auto cpu=mSrv->GetCPUDescriptorHandleForHeapStart(); cpu.ptr+=std::size_t(slot)*mSrvStride;
        device->CreateShaderResourceView(source,&view,cpu);
        transition(list,source,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetPipelineState(mPipeline.Get()); list->SetGraphicsRootSignature(mRoot.Get());
        auto gpu=mSrv->GetGPUDescriptorHandleForHeapStart(); gpu.ptr+=std::uint64_t(slot)*mSrvStride;
        list->SetGraphicsRootDescriptorTable(0,gpu);
        struct Constants { unsigned preparation; float skyHdrScale; } constants={
            static_cast<unsigned>(mPreparation),mSkyHdrScale};
        static_assert(sizeof(Constants)==8,"scene preparation constants must be two DWORDs");
        list->SetGraphicsRoot32BitConstants(1,2,&constants,0);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(mExtent.width),static_cast<float>(mExtent.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(mExtent.width),static_cast<LONG>(mExtent.height)};
        auto target=mRtv->GetCPUDescriptorHandleForHeapStart(); target.ptr+=std::size_t(slot)*mRtvStride;
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&target,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        transition(list,mTargets[slot].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        prepared=mTargets[slot].Get(); return S_OK;
    }

    HRESULT recordAfter(ID3D12GraphicsCommandList* list,Id reservation,ID3D12Resource* prepared)
    {
        if(!mRoot || !list || !reservation || reservation==invalidCompletion) return E_INVALIDARG;
        const unsigned slot=static_cast<unsigned>((reservation-1)%capacity);
        if(prepared!=mTargets[slot].Get()) return E_INVALIDARG;
        transition(list,prepared,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_RENDER_TARGET);
        return S_OK;
    }

    SceneColorPreparation preparation() const { return mPreparation; }
    float skyHdrScale() const { return mSkyHdrScale; }
};
}
