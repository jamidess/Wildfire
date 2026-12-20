// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_bloom.h"
#include "firedodo_native_present_consumer.h"
#include "firedodo_native_scene_post_recording.h"
#include "firedodo_native_sky_upload.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <string>
#include <memory>

namespace firedodo_native
{
// One captured native glow generation. The source enters and leaves in
// RENDER_TARGET; depth is never bound or changed. The caller retains this
// owner through the scene and presentation submission fences. Bloom is SDR:
// the presentation consumer adds it after tone mapping the resolved scene.
class BloomSceneRecorder final : public ScenePostRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    enum Target : unsigned { Sdr=0,Extract=1,Blur0=2,Blur1=3,TargetCount=4 };
    Com<IUnknown> mDeviceIdentity;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,3> mPipelines;
    Com<ID3D12DescriptorHeap> mSrv,mRtv,mSampler;
    std::array<Com<ID3D12Resource>,TargetCount> mTargets;
    SkyTextureUpload mNoise;
    std::shared_ptr<ExposureSceneRecorder> mExposure;
    BloomParameters mParameters{};
    SdrToneMapConfig mTone{};
    Id mFrame=0;
    Extent mExtent{},mGlowExtent{};
    UINT mSrvStride=0,mRtvStride=0;
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12DeviceChild* child) const
    {
        if(!child || !mDeviceIdentity) return false;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return SUCCEEDED(child->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDeviceIdentity.Get();
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(unsigned index) const
    {
        auto handle=mRtv->GetCPUDescriptorHandleForHeapStart();
        handle.ptr+=std::size_t(index)*mRtvStride; return handle;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned index) const
    {
        auto handle=mSrv->GetGPUDescriptorHandleForHeapStart();
        handle.ptr+=std::size_t(index)*mSrvStride; return handle;
    }
    struct Constants
    {
        unsigned width,height,transfer; float gamma;
        float minimum,maximum,warmth,strength;
        float lum[3]; unsigned noise;
        float warmthWeights[3],delta;
        float axis[2],manualExposure,tonemapMix;
        unsigned hasExposure,padding[3];
    };
    void draw(ID3D12GraphicsCommandList* list,unsigned pipeline,unsigned source,
        unsigned target,Extent extent,const Constants& constants)
    {
        const D3D12_VIEWPORT viewport={0,0,float(extent.width),float(extent.height),0,1};
        const D3D12_RECT scissor={0,0,LONG(extent.width),LONG(extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        const auto targetView=rtv(target);
        const float clear[4]={}; list->ClearRenderTargetView(targetView,clear,0,nullptr);
        list->OMSetRenderTargets(1,&targetView,FALSE,nullptr);
        list->SetPipelineState(mPipelines[pipeline].Get());
        list->SetGraphicsRootDescriptorTable(0,srv(source));
        list->SetGraphicsRoot32BitConstants(2,24,&constants,0);
        list->DrawInstanced(3,1,0,0);
    }
public:
    BloomSceneRecorder()=default;
    BloomSceneRecorder(const BloomSceneRecorder&)=delete;
    BloomSceneRecorder& operator=(const BloomSceneRecorder&)=delete;

    HRESULT create(ID3D12Device* device,Id frame,Extent extent,BloomParameters parameters,
        SdrToneMapConfig tone={},const SkyTextureSnapshot* noise=nullptr,
        std::string* diagnostics=nullptr,std::shared_ptr<ExposureSceneRecorder> exposure={})
    {
        if(mDeviceIdentity) return E_UNEXPECTED;
        if(!device || !frame || !extent.valid() ||
           std::uint64_t(extent.width)*extent.height>BloomParameters::maxScenePixels ||
           !parameters.valid() || !tone.valid()) return E_INVALIDARG;
        if(exposure && (!exposure->ready() || exposure->recorded() || !exposure->matchesDevice(device) ||
           exposure->frame()!=frame || exposure->extent().width!=extent.width || exposure->extent().height!=extent.height))
            return E_INVALIDARG;
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        if(!parameters.enabled)
        {
            mDeviceIdentity=std::move(identity); mFrame=frame; mExtent=extent;
            mParameters=parameters; mTone=tone; mGlowExtent=parameters.glowExtent();
            mExposure=std::move(exposure); return S_OK;
        }
        if(parameters.noise && (!noise || noise->validate()!=SkyTextureCheck::Ready ||
           noise->format!=SkyTextureFormat::LinearRGBA32F || noise->mips.size()!=1 ||
           noise->mips[0].width!=128 || noise->mips[0].height!=128 ||
           noise->filter!=SkyTextureFilter::Point)) return E_INVALIDARG;
        if(parameters.noise)
            for(std::size_t at=0;at<noise->mips[0].bytes.size();at+=4*sizeof(float))
                for(unsigned channel=0;channel<3;++channel)
                {
                    float value=0.f;
                    std::memcpy(&value,noise->mips[0].bytes.data()+at+channel*sizeof(float),sizeof(float));
                    // mTrueNoiseMap contains signed unit noise. This also
                    // prevents caller data overflowing the half HDR target.
                    if(std::abs(value)>1.f) return E_INVALIDARG;
                }
        static const char shader[]=R"(
Texture2D<float4> image:register(t0);
Texture2D<float4> noiseImage:register(t1);
Texture2D<float> exposureMap:register(t2);
SamplerState linearSampler:register(s0);
SamplerState noiseSampler:register(s1);
cbuffer Settings:register(b0) {
    uint2 outputSize; uint transfer; float legacyGamma;
    float minimum; float maximum; float warmthAmount; float strength;
    float3 lumWeights; uint hasNoise;
    float3 warmthWeights; float delta;
    float2 axis; float manualExposure; float tonemapMix;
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
float3 acesInput(float3 c) {
    return float3(.59719*c.r+.35458*c.g+.04823*c.b,
        .07600*c.r+.90834*c.g+.01566*c.b,
        .02840*c.r+.13383*c.g+.83777*c.b);
}
float3 acesOutput(float3 c) {
    return float3(1.60475*c.r-.53108*c.g-.07367*c.b,
        -.10208*c.r+1.10813*c.g-.00605*c.b,
        -.00327*c.r-.07276*c.g+1.07602*c.b);
}
float3 neutral(float3 c) {
    const float start=.8-.04;
    float x=min(c.r,min(c.g,c.b));
    float offset=x<.08?x-6.25*x*x:.04;
    c-=offset;
    float peak=max(c.r,max(c.g,c.b));
    if(peak<start) return c;
    float d=1-start;
    float newPeak=1-d*d/(peak+d-start);
    c*=newPeak/peak;
    float g=1-1/(.15*(peak-newPeak)+1);
    return lerp(c,newPeak.xxx,g);
}
float4 tone(float4 p:SV_Position):SV_Target {
    float4 source=image.Load(int3(uint2(p.xy),0));
    float3 c=max(source.rgb,0);
    float automaticExposure=hasExposure!=0?exposureMap.Load(int3(0,0,0)):1;
    if(transfer==1) {
        c=linearToSrgb(c);
        c=1-pow(1-saturate(c),legacyGamma);
    } else if(transfer==2) c=saturate(c);
    else if(transfer==3) c=pow(c/(1+c),1.0/2.2);
    else if(transfer==5) c=linearToSrgb(c);
    else if(transfer==4) {
        float3 exposed=c*(manualExposure*automaticExposure);
        float3 fit=acesInput(exposed);
        fit=(fit*(fit+.0245786)-.000090537)/(fit*(.983729*fit+.4329510)+.238081);
        c=linearToSrgb(saturate(lerp(exposed,saturate(acesOutput(fit)),tonemapMix)));
    } else {
        float3 exposed=c*(manualExposure*automaticExposure);
        c=linearToSrgb(saturate(lerp(exposed,neutral(exposed),tonemapMix)));
    }
    return float4(saturate(c),source.a);
}
float4 extract(float4 p:SV_Position):SV_Target {
    float2 uv=p.xy/float2(outputSize);
    float4 c=image.SampleLevel(linearSampler,uv,0);
    float luminance=smoothstep(minimum,minimum+1,dot(c.rgb,lumWeights));
    float warmth=smoothstep(minimum,minimum+1,
        max(c.r*warmthWeights.r,max(c.g*warmthWeights.g,c.b*warmthWeights.b)));
    if(hasNoise!=0) {
        // Captured GL texture rows begin at v=0; native render targets begin
        // at the top of the scene. Keep the actual signed noise orientation.
        float2 noiseUv=float2(uv.x,1-uv.y)*(float2(outputSize)/128.0);
        c.rgb=max(c.rgb+noiseImage.SampleLevel(noiseSampler,noiseUv,0).rgb/64.0,0);
    }
    return float4(c.rgb,max(c.a,lerp(luminance,warmth,warmthAmount)*maximum));
}
float4 blur(float4 p:SV_Position):SV_Target {
    float2 uv=p.xy/float2(outputSize);
    const float weights[8]={.25,.5,.8,1.,1.,.8,.5,.25};
    float4 c=0;
    [unroll] for(int i=0;i<8;++i)
        c+=weights[i]*image.SampleLevel(linearSampler,uv+axis*delta*(float(i)-3.5),0);
    return max(float4(c.rgb*strength,c.a),0);
}
)";
        Com<ID3DBlob> vs,signature,error;
        std::array<Com<ID3DBlob>,3> ps;
        const auto compile=[&](const char* entry,const char* profile,Com<ID3DBlob>& blob) {
            error.Reset();
            const HRESULT result=D3DCompile(shader,sizeof(shader)-1,"native-bloom",nullptr,nullptr,
                entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
            if(FAILED(result) && diagnostics && error)
                diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return result;
        };
        hr=compile("vs","vs_5_0",vs); if(FAILED(hr)) return hr;
        const char* entries[]={"tone","extract","blur"};
        for(unsigned i=0;i<3;++i) { hr=compile(entries[i],"ps_5_0",ps[i]); if(FAILED(hr)) return hr; }
        D3D12_DESCRIPTOR_RANGE ranges[4]={};
        ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0};
        ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,1,0,0};
        ranges[2]={D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,1,0,0};
        ranges[3]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,2,0,0};
        D3D12_ROOT_PARAMETER rootParameters[5]={};
        for(unsigned i=0;i<2;++i)
        {
            rootParameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParameters[i].DescriptorTable={1,&ranges[i]};
            rootParameters[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        rootParameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rootParameters[2].Constants={0,0,24};
        rootParameters[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        rootParameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rootParameters[3].DescriptorTable={1,&ranges[2]};
        rootParameters[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        rootParameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rootParameters[4].DescriptorTable={1,&ranges[3]};
        rootParameters[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC linear={};
        linear.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        linear.AddressU=linear.AddressV=linear.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        linear.MaxAnisotropy=1; linear.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        linear.MaxLOD=D3D12_FLOAT32_MAX; linear.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={5,rootParameters,1,&linear,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error);
        if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),
            IID_PPV_ARGS(&root)); if(FAILED(hr)) return hr;
        std::array<Com<ID3D12PipelineState>,3> pipelines;
        const auto glowFormat=parameters.hdr?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
        for(unsigned i=0;i<3;++i)
        {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={};
            desc.pRootSignature=root.Get();
            desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()};
            desc.PS={ps[i]->GetBufferPointer(),ps[i]->GetBufferSize()};
            desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
            desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
            desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            desc.RasterizerState.DepthClipEnable=TRUE;
            auto& blend=desc.BlendState.RenderTarget[0];
            blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
            blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
            blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
            blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
            if(i==1)
            {
                blend.BlendEnable=TRUE;
                blend.SrcBlend=D3D12_BLEND_SRC_ALPHA; blend.DestBlend=D3D12_BLEND_ONE;
                blend.SrcBlendAlpha=D3D12_BLEND_SRC_ALPHA; blend.DestBlendAlpha=D3D12_BLEND_ONE;
            }
            desc.NumRenderTargets=1;
            desc.RTVFormats[0]=i==0?DXGI_FORMAT_R16G16B16A16_FLOAT:glowFormat;
            hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipelines[i]));
            if(FAILED(hr)) return hr;
        }
        Com<ID3D12DescriptorHeap> srvHeap,rtvHeap,samplerHeap;
        D3D12_DESCRIPTOR_HEAP_DESC heap={};
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=7;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srvHeap)); if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors=4;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtvHeap)); if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; heap.NumDescriptors=1;
        heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&samplerHeap)); if(FAILED(hr)) return hr;
        SkyTextureUpload ownedNoise;
        if(parameters.noise)
        {
            hr=ownedNoise.create(device,*noise); if(FAILED(hr)) return hr;
            device->CreateSampler(&ownedNoise.sampler,samplerHeap->GetCPUDescriptorHandleForHeapStart());
        }
        else
        {
            D3D12_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
            sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_WRAP;
            sampler.MaxAnisotropy=1; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
            device->CreateSampler(&sampler,samplerHeap->GetCPUDescriptorHandleForHeapStart());
        }
        const UINT srvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const UINT rtvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_SHADER_RESOURCE_VIEW_DESC view={};
        view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels=1;
        // Typed source/null views are fully initialized before recording.
        device->CreateShaderResourceView(nullptr,&view,srvHeap->GetCPUDescriptorHandleForHeapStart());
        auto noiseView=srvHeap->GetCPUDescriptorHandleForHeapStart(); noiseView.ptr+=srvStride;
        auto noiseDesc=ownedNoise.srv;
        if(!parameters.noise) { noiseDesc=view; noiseDesc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; }
        device->CreateShaderResourceView(ownedNoise.texture.Get(),&noiseDesc,noiseView);
        auto exposureHandle=srvHeap->GetCPUDescriptorHandleForHeapStart(); exposureHandle.ptr+=SIZE_T(6)*srvStride;
        auto exposureView=view; exposureView.Format=DXGI_FORMAT_R16_FLOAT;
        device->CreateShaderResourceView(exposure?exposure->exposure():nullptr,&exposureView,exposureHandle);
        const Extent glowExtent=parameters.glowExtent();
        D3D12_HEAP_PROPERTIES properties={}; properties.Type=D3D12_HEAP_TYPE_DEFAULT;
        std::array<Com<ID3D12Resource>,TargetCount> targets;
        for(unsigned i=0;i<TargetCount;++i)
        {
            const Extent size=i==0?extent:glowExtent;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=size.width; desc.Height=size.height;
            desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
            desc.Format=i==0?DXGI_FORMAT_R16G16B16A16_FLOAT:glowFormat;
            desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
            hr=device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&targets[i]));
            if(FAILED(hr)) return hr;
            auto rtvHandle=rtvHeap->GetCPUDescriptorHandleForHeapStart();
            rtvHandle.ptr+=std::size_t(i)*rtvStride;
            device->CreateRenderTargetView(targets[i].Get(),nullptr,rtvHandle);
            auto srvHandle=srvHeap->GetCPUDescriptorHandleForHeapStart();
            srvHandle.ptr+=std::size_t(i+2)*srvStride;
            view.Format=desc.Format; device->CreateShaderResourceView(targets[i].Get(),&view,srvHandle);
        }
        mDeviceIdentity=std::move(identity); mRoot=std::move(root); mPipelines=std::move(pipelines);
        mSrv=std::move(srvHeap); mRtv=std::move(rtvHeap); mSampler=std::move(samplerHeap);
        mTargets=std::move(targets); mNoise=std::move(ownedNoise);
        mFrame=frame; mExtent=extent; mGlowExtent=glowExtent; mParameters=parameters; mTone=tone;
        mExposure=std::move(exposure);
        mSrvStride=srvStride; mRtvStride=rtvStride; return S_OK;
    }

    bool ready() const override
    {
        return mDeviceIdentity && mFrame && mExtent.valid() &&
            (!mParameters.enabled || (mRoot && mSrv && mRtv && mSampler &&
             mTargets[Sdr] && mTargets[Extract] && mTargets[Blur0] && mTargets[Blur1] &&
             mPipelines[0] && mPipelines[1] && mPipelines[2]));
    }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override
    {
        Com<IUnknown> identity;
        return device && mDeviceIdentity && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDeviceIdentity.Get();
    }
    Id frame() const override { return mFrame; }
    Extent extent() const override { return mExtent; }
    Extent glowExtent() const { return mGlowExtent; }
    BloomParameters parameters() const { return mParameters; }
    ID3D12Resource* finalBloom() const { return mParameters.enabled?mTargets[Blur1].Get():nullptr; }
    const ExposureSceneRecorder* exposureRecorder() const { return mExposure.get(); }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* source,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override
    {
        if(!ready() || mRecorded || !list || !source || !depth ||
           list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !sameDevice(list) ||
           !sameDevice(source) || !sameDevice(depth) || width!=mExtent.width || height!=mExtent.height)
            return E_INVALIDARG;
        const auto sourceDesc=source->GetDesc(),depthDesc=depth->GetDesc();
        if(sourceDesc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
           sourceDesc.Width!=width || sourceDesc.Height!=height ||
           sourceDesc.DepthOrArraySize!=1 || sourceDesc.MipLevels!=1 || sourceDesc.SampleDesc.Count!=1 ||
           sourceDesc.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT ||
           !(sourceDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
           (sourceDesc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
           depthDesc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
           depthDesc.Width!=width || depthDesc.Height!=height || depthDesc.DepthOrArraySize!=1 ||
           depthDesc.MipLevels!=1 || depthDesc.SampleDesc.Count!=1 ||
           (depthDesc.Format!=DXGI_FORMAT_D32_FLOAT && depthDesc.Format!=DXGI_FORMAT_R32_TYPELESS) ||
           !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        for(const auto& target:mTargets) if(target.Get()==source || target.Get()==depth) return E_INVALIDARG;
        if(mExposure)
        {
            const auto check=mExposure->preflight(source,depth,width,height);
            if(FAILED(check)) return check;
        }
        if(mExposure)
        {
            const auto result=mExposure->record(list,source,depth,width,height);
            if(FAILED(result)) return result;
        }
        if(!mParameters.enabled) { mRecorded=true; return S_OK; }
        Com<ID3D12Device> device; HRESULT hr=source->GetDevice(IID_PPV_ARGS(&device));
        if(FAILED(hr)) return hr;
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=sourceDesc.Format;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(source,&view,mSrv->GetCPUDescriptorHandleForHeapStart());
        if(mParameters.noise && !mNoise.record(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={mSrv.Get(),mSampler.Get()};
        list->SetDescriptorHeaps(2,heaps); list->SetGraphicsRootSignature(mRoot.Get());
        list->SetGraphicsRootDescriptorTable(1,srv(1));
        list->SetGraphicsRootDescriptorTable(3,mSampler->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootDescriptorTable(4,srv(6));
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        static_assert(sizeof(Constants)==24*sizeof(unsigned),"Bloom settings must be twenty-four DWORDs");
        Constants constants={width,height,static_cast<unsigned>(mTone.transfer),mTone.legacyGamma,
            BloomParameters::minLuminance,mParameters.maxExtractAlpha,mParameters.warmthAmount,
            mParameters.strength,{mParameters.lumWeights[0],mParameters.lumWeights[1],mParameters.lumWeights[2]},
            mParameters.noise?1u:0u,{mParameters.warmthWeights[0],mParameters.warmthWeights[1],mParameters.warmthWeights[2]},
            mParameters.delta(),{0.f,0.f},mTone.manualExposure,mTone.tonemapMix,
            mExposure?1u:0u,{0,0,0}};
        transition(list,source,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        draw(list,0,0,Sdr,mExtent,constants);
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,mTargets[Sdr].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        constants.width=mGlowExtent.width; constants.height=mGlowExtent.height;
        draw(list,1,Sdr+2,Extract,mGlowExtent,constants);
        transition(list,mTargets[Extract].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        for(unsigned pass=0;pass<mParameters.passCount();++pass)
        {
            const unsigned target=pass%2?Blur1:Blur0;
            const unsigned previous=pass==0?Extract:(pass%2?Blur0:Blur1);
            if(pass>=2)
                transition(list,mTargets[target].Get(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                    D3D12_RESOURCE_STATE_RENDER_TARGET);
            constants.axis[0]=pass%2?0.f:1.f; constants.axis[1]=pass%2?1.f:0.f;
            draw(list,2,previous+2,target,mGlowExtent,constants);
            transition(list,mTargets[target].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
        if(!mParameters.passCount())
        {
            const float clear[4]={}; list->ClearRenderTargetView(rtv(Blur1),clear,0,nullptr);
            transition(list,mTargets[Blur1].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        }
        mRecorded=true; return S_OK;
    }
};
}
