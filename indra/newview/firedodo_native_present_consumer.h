// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// One immutable native D3D12 SDR presentation generation.
//
// This owner records a later DIRECT-list consumer of a resolved RGBA16F scene.
// It performs the same explicit SDR mapping used by the native preview and
// leaves both the source and private RGBA8 target in COPY_SOURCE.  The caller
// owns queue ordering and must retain this object until final retirement.
#pragma once
#include "firedodo_native_frame.h"
#include "firedodo_native_exposure_scene.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>

namespace firedodo_native
{
enum class SdrTransfer : unsigned
{
    PbrNeutralSrgb,
    ViewerLegacyNoPost,
    CapturedLegacySky,
    DiagnosticReinhard,
    AcesHillSrgb,
    LinearSrgb,
    AgxPunchySrgb
};

struct SdrToneMapConfig
{
    SdrTransfer transfer=SdrTransfer::PbrNeutralSrgb;
    float legacyGamma=1.f;
    // Actual RenderExposure clamp and sky tonemap mix. Automatic exposure
    // remains a separate native GPU/history stage; it is not fabricated here.
    float manualExposure=1.f;
    float tonemapMix=1.f;
    bool valid() const
    {
        return static_cast<unsigned>(transfer)<=
            static_cast<unsigned>(SdrTransfer::AgxPunchySrgb) &&
            std::isfinite(legacyGamma) && legacyGamma>=.01f && legacyGamma<=8.f &&
            std::isfinite(manualExposure) && manualExposure>=.5f && manualExposure<=4.f &&
            std::isfinite(tonemapMix) && tonemapMix>=0.f && tonemapMix<=1.f;
    }
};

class SdrPresentConsumer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDeviceIdentity;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12DescriptorHeap> mRtv,mView;
    Com<ID3D12Resource> mTarget;
    Com<ID3D12Resource> mExposure;
    Com<ID3D12CommandAllocator> mAllocator;
    Com<ID3D12GraphicsCommandList> mList;
    Extent mExtent{};
    D3D12_RESOURCE_STATES mTargetBefore=D3D12_RESOURCE_STATE_RENDER_TARGET;
    D3D12_RESOURCE_STATES mTargetAfter=D3D12_RESOURCE_STATE_COPY_SOURCE;
    SdrToneMapConfig mToneMap{};
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    SdrPresentConsumer()=default;
    SdrPresentConsumer(const SdrPresentConsumer&)=delete;
    SdrPresentConsumer& operator=(const SdrPresentConsumer&)=delete;

    HRESULT create(ID3D12Device* device,Extent extent,SdrToneMapConfig toneMap={})
    {
        if(!device || !extent.valid() || !toneMap.valid() || mTarget || mList)
            return E_INVALIDARG;
        static const char shader[]=R"(
Texture2D<float4> image:register(t0);
Texture2D<float4> background:register(t1);
Texture2D<float4> bloom:register(t2);
Texture2D<float> exposureMap:register(t3);
SamplerState linearSampler:register(s0);
cbuffer Output:register(b0) {
    uint2 outputSize; uint transfer; float legacyGamma;
    uint hasBackground; uint hasBloom; float manualExposure; float tonemapMix;
    uint hasExposure; uint3 exposurePadding;
};
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(p[id],0,1);
}
float3 linearToSrgb(float3 c) {
    c=saturate(c);
    float3 low=c*12.92;
    float3 high=1.055*pow(c,1.0/2.4)-0.055;
    return float3(c.r<0.0031308?low.r:high.r,
        c.g<0.0031308?low.g:high.g,c.b<0.0031308?low.b:high.b);
}
float3 mulACESInput(float3 c) {
    return float3(
        0.59719 * c.r + 0.35458 * c.g + 0.04823 * c.b,
        0.07600 * c.r + 0.90834 * c.g + 0.01566 * c.b,
        0.02840 * c.r + 0.13383 * c.g + 0.83777 * c.b
    );
}
float3 mulACESOutput(float3 c) {
    return float3(
         1.60475 * c.r - 0.53108 * c.g - 0.07367 * c.b,
        -0.10208 * c.r + 1.10813 * c.g - 0.00605 * c.b,
        -0.00327 * c.r - 0.07276 * c.g + 1.07602 * c.b
    );
}
float3 rrtAndODTFit(float3 v) {
    float3 a = v * (v + 0.0245786) - 0.000090537;
    float3 b = v * (0.983729 * v + 0.4329510) + 0.238081;
    return a / b;
}
float3 toneMapACES_Hill(float3 color) {
    color = mulACESInput(color);
    color = rrtAndODTFit(color);
    color = mulACESOutput(color);
    return saturate(color);
}
float3 pbrNeutralToneMapping(float3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return color;
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return lerp(color, newPeak.xxx, g);
}
float3 agxPunchyToneMapping(float3 color) {
    float3 v=max(color,0.0)*1.30;
    float3 ins=float3(
        0.842479062253094*v.r+0.0784335999999992*v.g+0.0792237451477643*v.b,
        0.0423282422610123*v.r+0.878468636469772*v.g+0.0791661274605434*v.b,
        0.0423756549057051*v.r+0.0784336*v.g+0.879142973793104*v.b);
    ins=(clamp(log2(max(ins,1e-10)),-10.2,2.4)+10.2)/12.6;
    float3 x2=ins*ins, x4=x2*x2;
    float3 curv=15.5*x4*x2-40.14*x4*ins+31.96*x4-6.868*x2*ins+0.4298*x2+0.1191*ins-0.00232;
    float3 outC=float3(
         1.19687900512017*curv.r-0.0980208811401368*curv.g-0.0990297440797205*curv.b,
        -0.0528968517574562*curv.r+1.15190312990417*curv.g-0.0989611768448433*curv.b,
        -0.0529716355144438*curv.r-0.0980434501171241*curv.g+1.15107367264116*curv.b);
    float3 lin=pow(saturate(outC),1.45*2.2);
    float luma=dot(lin,float3(0.2126,0.7152,0.0722));
    float peak=max(lin.r,max(lin.g,lin.b));
    float satBoost=1.0+0.14*(1.0-smoothstep(0.55,0.98,peak));
    return saturate(lerp(luma.xxx,lin,satBoost));
}
float4 encoded(float3 color,float2 uv) {
    if(hasBloom!=0) color+=bloom.SampleLevel(linearSampler,uv,0).rgb;
    return float4(saturate(color),1);
}
float4 ps(float4 p:SV_Position):SV_Target {
    float2 uv=p.xy/float2(outputSize);
    float4 water=image.SampleLevel(linearSampler,uv,0);
    float3 c;
    if(hasBackground!=0) {
        float3 bg=max(background.SampleLevel(linearSampler,float2(uv.x,1.0-uv.y),0).rgb,0);
        c=lerp(bg,max(water.rgb,0),saturate(water.a));
    } else {
        c=max(water.rgb,0);
    }
    if(transfer==1) {
        c=linearToSrgb(c);
        c=1-pow(1-saturate(c),legacyGamma);
        return encoded(c,uv);
    }
    if(transfer==2) return encoded(c,uv);
    if(transfer==3) return encoded(pow(c/(1+c),1.0/2.2),uv);
    if(transfer==5) return encoded(linearToSrgb(c),uv);
    float automaticExposure=hasExposure!=0?exposureMap.Load(int3(0,0,0)):1;
    float3 exposed=c*(manualExposure*automaticExposure);
    if(transfer==6) {
        c=lerp(exposed,agxPunchyToneMapping(exposed),tonemapMix);
        c=linearToSrgb(saturate(c));
        return encoded(c,uv);
    }
    if(transfer==4) {
        c=lerp(exposed,toneMapACES_Hill(exposed),tonemapMix);
        c=linearToSrgb(saturate(c));
        return encoded(c,uv);
    }
    c=lerp(exposed,pbrNeutralToneMapping(exposed),tonemapMix);
    c=linearToSrgb(saturate(c));
    return encoded(c,uv);
})";
        Com<ID3DBlob> vs,ps,error,signature;
        HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vs,&error);
        if(FAILED(hr)) return hr;
        error.Reset();
        hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&ps,&error);
        if(FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_RANGE range={};
        range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV; range.NumDescriptors=4;
        D3D12_ROOT_PARAMETER parameters[2]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable={1,&range};
        parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants.Num32BitValues=12;
        parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samplerDesc={};
        samplerDesc.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplerDesc.AddressU=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplerDesc.AddressV=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplerDesc.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplerDesc.MipLODBias=0.0f;
        samplerDesc.MaxAnisotropy=1;
        samplerDesc.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        samplerDesc.BorderColor=D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
        samplerDesc.MinLOD=0.0f;
        samplerDesc.MaxLOD=D3D12_FLOAT32_MAX;
        samplerDesc.ShaderRegister=0;
        samplerDesc.RegisterSpace=0;
        samplerDesc.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC rootDesc={};
        rootDesc.NumParameters=2; rootDesc.pParameters=parameters;
        rootDesc.NumStaticSamplers=1; rootDesc.pStaticSamplers=&samplerDesc;
        rootDesc.Flags=D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),
            IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineDesc={};
        pipelineDesc.pRootSignature=root.Get();
        pipelineDesc.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
        pipelineDesc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        pipelineDesc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        pipelineDesc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        pipelineDesc.RasterizerState.DepthClipEnable=TRUE;
        pipelineDesc.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        pipelineDesc.SampleMask=UINT_MAX;
        pipelineDesc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pipelineDesc.NumRenderTargets=1;
        pipelineDesc.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;
        pipelineDesc.SampleDesc.Count=1;
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&pipelineDesc,IID_PPV_ARGS(&pipeline));
        if(FAILED(hr)) return hr;

        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={};
        heapDesc.NumDescriptors=1; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv));
        if(FAILED(hr)) return hr;
        heapDesc.NumDescriptors=4;
        heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> view;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&view));
        if(FAILED(hr)) return hr;

        D3D12_HEAP_PROPERTIES properties={}; properties.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC targetDesc={};
        targetDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        targetDesc.Width=extent.width; targetDesc.Height=extent.height;
        targetDesc.DepthOrArraySize=1; targetDesc.MipLevels=1;
        targetDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        targetDesc.SampleDesc.Count=1;
        targetDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        Com<ID3D12Resource> target;
        hr=device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&targetDesc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&target));
        if(FAILED(hr)) return hr;
        device->CreateRenderTargetView(target.Get(),nullptr,rtv->GetCPUDescriptorHandleForHeapStart());
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        hr=device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator));
        if(SUCCEEDED(hr)) hr=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
            allocator.Get(),pipeline.Get(),IID_PPV_ARGS(&list));
        if(SUCCEEDED(hr)) hr=list->Close();
        if(FAILED(hr)) return hr;
        Com<IUnknown> identity;
        hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        mDeviceIdentity=std::move(identity); mRoot=std::move(root);
        mPipeline=std::move(pipeline); mRtv=std::move(rtv); mView=std::move(view);
        mTarget=std::move(target); mAllocator=std::move(allocator); mList=std::move(list);
        mExtent=extent; mToneMap=toneMap;
        return S_OK;
    }

    // Bind one immutable swapchain-style backbuffer. The caller guarantees it
    // is in PRESENT before this list executes and retains the swapchain until
    // final retirement. The recorded list returns it to PRESENT.
    HRESULT createForPresent(ID3D12Device* device,ID3D12Resource* target,Extent extent,
        SdrToneMapConfig toneMap={})
    {
        if(!device || !target || !extent.valid() || mTarget || mList) return E_INVALIDARG;
        const auto desc=target->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
           desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM || desc.Width!=extent.width ||
           desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
           desc.SampleDesc.Count!=1 || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
            return E_INVALIDARG;
        Com<ID3D12Device> targetDevice;
        Com<IUnknown> expected,actual;
        HRESULT hr=target->GetDevice(IID_PPV_ARGS(&targetDevice));
        if(SUCCEEDED(hr)) hr=device->QueryInterface(IID_PPV_ARGS(&expected));
        if(SUCCEEDED(hr)) hr=targetDevice.As(&actual);
        if(FAILED(hr)) return hr;
        if(expected.Get()!=actual.Get()) return E_INVALIDARG;
        hr=create(device,extent,toneMap);
        if(FAILED(hr)) return hr;
        mTarget=target;
        device->CreateRenderTargetView(mTarget.Get(),nullptr,
            mRtv->GetCPUDescriptorHandleForHeapStart());
        mTargetBefore=D3D12_RESOURCE_STATE_PRESENT;
        mTargetAfter=D3D12_RESOURCE_STATE_PRESENT;
        return S_OK;
    }

    // Rebind this immutable pipeline/descriptor/command owner to a different
    // retired swapchain backbuffer. The caller must prove the preceding list
    // and Present have completed before releasing the old target. This method
    // deliberately cannot recycle private offscreen targets.
    HRESULT releasePresentTarget()
    {
        if(!mTarget || !mList || !mRecorded ||
           mTargetBefore!=D3D12_RESOURCE_STATE_PRESENT ||
           mTargetAfter!=D3D12_RESOURCE_STATE_PRESENT)
            return E_UNEXPECTED;
        mTarget.Reset();
        mExtent={};
        mRecorded=false;
        return S_OK;
    }

    HRESULT resetForPresent(ID3D12Device* device,ID3D12Resource* target,Extent extent)
    {
        if(!device || !target || !extent.valid() || mTarget || !mList || mRecorded ||
           mTargetBefore!=D3D12_RESOURCE_STATE_PRESENT ||
           mTargetAfter!=D3D12_RESOURCE_STATE_PRESENT)
            return E_INVALIDARG;
        const auto desc=target->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
           desc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM || desc.Width!=extent.width ||
           desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
           desc.SampleDesc.Count!=1 || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
            return E_INVALIDARG;
        Com<ID3D12Device> targetDevice;
        Com<IUnknown> expected,actual;
        HRESULT hr=target->GetDevice(IID_PPV_ARGS(&targetDevice));
        if(SUCCEEDED(hr)) hr=device->QueryInterface(IID_PPV_ARGS(&expected));
        if(SUCCEEDED(hr)) hr=targetDevice.As(&actual);
        if(FAILED(hr)) return hr;
        if(expected.Get()!=actual.Get() || expected.Get()!=mDeviceIdentity.Get()) return E_INVALIDARG;
        mTarget=target;
        mExtent=extent;
        device->CreateRenderTargetView(mTarget.Get(),nullptr,
            mRtv->GetCPUDescriptorHandleForHeapStart());
        return S_OK;
    }

    // Optional bloom enters/leaves PIXEL_SHADER_RESOURCE and is added in display
    // space after the SDR transfer. Its owner must survive consumer retirement.
    HRESULT record(ID3D12Resource* source,ID3D12Resource* background=nullptr,ID3D12Resource* bloom=nullptr,
        const ExposureSceneRecorder* exposure=nullptr,Id frame=0)
    {
        if(!source || !mTarget || !mList || mRecorded) return E_INVALIDARG;
        const auto desc=source->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
           desc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || !desc.Width || !desc.Height ||
           desc.DepthOrArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1)
            return E_INVALIDARG;
        Com<ID3D12Device> sourceDevice;
        Com<IUnknown> sourceIdentity;
        HRESULT hr=source->GetDevice(IID_PPV_ARGS(&sourceDevice));
        if(SUCCEEDED(hr)) hr=sourceDevice.As(&sourceIdentity);
        if(FAILED(hr)) return hr;
        if(sourceIdentity.Get()!=mDeviceIdentity.Get()) return E_INVALIDARG;
        if(exposure && (!exposure->ready() || !exposure->recorded() || !exposure->matchesDevice(sourceDevice.Get()) ||
           !frame || exposure->frame()!=frame || !exposure->exposure() || exposure->exposure()==source ||
           exposure->exposure()==background || exposure->exposure()==bloom || exposure->exposure()==mTarget.Get()))
            return E_INVALIDARG;
        if(bloom)
        {
            const auto bloomDesc=bloom->GetDesc();
            if(bloom==source || bloom==mTarget.Get() || bloomDesc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
               (bloomDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT && bloomDesc.Format!=DXGI_FORMAT_R8G8B8A8_UNORM) ||
               !bloomDesc.Width || !bloomDesc.Height || bloomDesc.DepthOrArraySize!=1 ||
               bloomDesc.MipLevels!=1 || bloomDesc.SampleDesc.Count!=1 ||
               (bloomDesc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return E_INVALIDARG;
            Com<ID3D12Device> bloomDevice; Com<IUnknown> bloomIdentity;
            hr=bloom->GetDevice(IID_PPV_ARGS(&bloomDevice));
            if(SUCCEEDED(hr)) hr=bloomDevice.As(&bloomIdentity);
            if(FAILED(hr)) return hr;
            if(bloomIdentity.Get()!=mDeviceIdentity.Get()) return E_INVALIDARG;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC viewDesc={};
        viewDesc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        viewDesc.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        viewDesc.Texture2D.MipLevels=1;
        viewDesc.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        auto srvHandle=mView->GetCPUDescriptorHandleForHeapStart();
        const auto srvStep=sourceDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        sourceDevice->CreateShaderResourceView(source,&viewDesc,srvHandle);
        srvHandle.ptr+=srvStep;
        if(background)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC bgDesc={};
            bgDesc.Format=background->GetDesc().Format;
            bgDesc.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            bgDesc.Texture2D.MipLevels=1;
            bgDesc.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            sourceDevice->CreateShaderResourceView(background,&bgDesc,srvHandle);
        }
        else
        {
            sourceDevice->CreateShaderResourceView(source,&viewDesc,srvHandle);
        }
        srvHandle.ptr+=srvStep;
        auto bloomView=viewDesc;
        if(bloom) bloomView.Format=bloom->GetDesc().Format;
        sourceDevice->CreateShaderResourceView(bloom?bloom:source,&bloomView,srvHandle);
        srvHandle.ptr+=srvStep;
        auto exposureView=viewDesc; exposureView.Format=DXGI_FORMAT_R16_FLOAT;
        sourceDevice->CreateShaderResourceView(exposure?exposure->exposure():nullptr,&exposureView,srvHandle);
        // Retain the exact immutable 1x1 output through this consumer's fence.
        mExposure=exposure?exposure->exposure():nullptr;
        hr=mAllocator->Reset();
        if(SUCCEEDED(hr)) hr=mList->Reset(mAllocator.Get(),mPipeline.Get());
        if(FAILED(hr)) return hr;
        transition(mList.Get(),source,D3D12_RESOURCE_STATE_COPY_SOURCE,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if(mTargetBefore!=D3D12_RESOURCE_STATE_RENDER_TARGET)
            transition(mList.Get(),mTarget.Get(),mTargetBefore,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        mList->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(mExtent.width),
            static_cast<float>(mExtent.height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(mExtent.width),
            static_cast<LONG>(mExtent.height)};
        mList->RSSetViewports(1,&viewport); mList->RSSetScissorRects(1,&scissor);
        mList->SetGraphicsRootSignature(mRoot.Get());
        ID3D12DescriptorHeap* heaps[]={mView.Get()};
        mList->SetDescriptorHeaps(1,heaps);
        mList->SetGraphicsRootDescriptorTable(0,mView->GetGPUDescriptorHandleForHeapStart());
        struct Constants
        {
            unsigned width,height,transfer;
            float legacyGamma;
            unsigned hasBackground;
            unsigned hasBloom;
            float manualExposure,tonemapMix;
            unsigned hasExposure,padding[3];
        } constants={mExtent.width,mExtent.height,
            static_cast<unsigned>(mToneMap.transfer),mToneMap.legacyGamma,
            background?1u:0u,bloom?1u:0u,mToneMap.manualExposure,mToneMap.tonemapMix,
            exposure?1u:0u,{0,0,0}};
        static_assert(sizeof(Constants)==48,"SDR presentation constants must be twelve DWORDs");
        mList->SetGraphicsRoot32BitConstants(1,12,&constants,0);
        mList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        mList->DrawInstanced(3,1,0,0);
        transition(mList.Get(),source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        if(mTargetAfter!=D3D12_RESOURCE_STATE_RENDER_TARGET)
            transition(mList.Get(),mTarget.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
                mTargetAfter);
        hr=mList->Close();
        if(SUCCEEDED(hr)) mRecorded=true;
        return hr;
    }
    ID3D12GraphicsCommandList* commands() const { return mRecorded?mList.Get():nullptr; }
    ID3D12Resource* target() const { return mRecorded?mTarget.Get():nullptr; }
    Extent extent() const { return mExtent; }
    SdrToneMapConfig toneMap() const { return mToneMap; }
};
}
