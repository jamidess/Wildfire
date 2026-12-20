// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_exposure.h"
#include "firedodo_native_scene_post_recording.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <string>

namespace firedodo_native
{
// One owned NoFade exposure generation on the caller's DIRECT list. Native HDR
// and current scene D32 are bit-preserved; only HDR changes state temporarily.
// Caller retains this owner until the final presentation fence retires.
class ExposureSceneRecorder final : public ScenePostRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned sceneDescriptors=19,mipCount=9,exposureDescriptor=28,nullMipDescriptor=29;
    static constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    Com<IUnknown> mDeviceIdentity;
    Com<ID3D12RootSignature> mRoot;
    std::array<Com<ID3D12PipelineState>,3> mPipelines;
    Com<ID3D12DescriptorHeap> mSrv,mRtv;
    Com<ID3D12Resource> mLuminance,mExposure,mSource,mDepth;
    std::array<Com<ID3D12Resource>,exposureMaxLayers> mNormals,mDepths;
    ExposureParameters mParameters{};
    Id mFrame=0;
    Extent mExtent{};
    unsigned mLayerCount=0;
    UINT mSrvStride=0,mRtvStride=0;
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after,UINT subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,subresource,before,after}; list->ResourceBarrier(1,&barrier);
    }
    bool sameDevice(ID3D12DeviceChild* child) const
    {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return child && mDeviceIdentity && SUCCEEDED(child->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDeviceIdentity.Get();
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(unsigned index) const
    {
        auto h=mRtv->GetCPUDescriptorHandleForHeapStart(); h.ptr+=SIZE_T(index)*mRtvStride; return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned index) const
    {
        auto h=mSrv->GetGPUDescriptorHandleForHeapStart(); h.ptr+=UINT64(index)*mSrvStride; return h;
    }
    struct Constants
    {
        unsigned sourceWidth,sourceHeight,layerCount,outputWidth;
        float coefficient,exposureMin,exposureMax,diffuseScale;
    };
    void draw(ID3D12GraphicsCommandList* list,unsigned pipeline,unsigned descriptor,
        unsigned target,unsigned width,const Constants& constants)
    {
        const D3D12_VIEWPORT viewport={0,0,float(width),float(width),0,1};
        const D3D12_RECT scissor={0,0,LONG(width),LONG(width)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        const auto view=rtv(target); list->OMSetRenderTargets(1,&view,FALSE,nullptr);
        list->SetPipelineState(mPipelines[pipeline].Get());
        list->SetGraphicsRootDescriptorTable(1,srv(descriptor));
        list->SetGraphicsRoot32BitConstants(2,8,&constants,0);
        list->DrawInstanced(3,1,0,0);
    }
public:
    ExposureSceneRecorder()=default;
    ExposureSceneRecorder(const ExposureSceneRecorder&)=delete;
    ExposureSceneRecorder& operator=(const ExposureSceneRecorder&)=delete;

    HRESULT create(ID3D12Device* device,Id frame,Extent extent,ExposureParameters parameters,
        const ExposureLayerSource* layers,std::size_t count,std::string* diagnostics=nullptr)
    {
        if(mDeviceIdentity) return E_UNEXPECTED;
        if(!device || !frame || !extent.valid() || !parameters.valid() || count>exposureMaxLayers ||
           (count && !layers)) return E_INVALIDARG;
        Com<IUnknown> identity; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        std::array<Com<ID3D12Resource>,exposureMaxLayers> normals,depths;
        for(std::size_t i=0;i<count;++i)
        {
            if(!layers[i].normal || !layers[i].depth || layers[i].normal==layers[i].depth) return E_INVALIDARG;
            for(unsigned channel=0;channel<2;++channel)
            {
                auto* resource=channel?layers[i].depth:layers[i].normal;
                const auto desc=resource->GetDesc();
                if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=extent.width ||
                   desc.Height!=extent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
                   desc.SampleDesc.Count!=1 || (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
                   (channel?desc.Format!=DXGI_FORMAT_R32_TYPELESS:
                    (desc.Format!=DXGI_FORMAT_R16G16B16A16_UNORM && desc.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT)))
                    return E_INVALIDARG;
                Com<ID3D12Device> owner; Com<IUnknown> actual;
                hr=resource->GetDevice(IID_PPV_ARGS(&owner)); if(SUCCEEDED(hr)) hr=owner.As(&actual);
                if(FAILED(hr)) return hr; if(actual.Get()!=identity.Get()) return E_INVALIDARG;
            }
            normals[i]=layers[i].normal; depths[i]=layers[i].depth;
        }
        static const char shader[]=R"(
Texture2D<float4> scene:register(t0);
Texture2D<float4> normals[9]:register(t1);
Texture2D<float> depths[9]:register(t10);
Texture2D<float> previousMip:register(t19);
cbuffer Settings:register(b0) {
    uint2 sourceSize; uint layerCount; uint outputWidth;
    float coefficient; float exposureMin; float exposureMax; float diffuseScale;
};
float4 vs(uint id:SV_VertexID):SV_Position {
    float2 p[3]={float2(-1,-1),float2(-1,3),float2(3,-1)};
    return float4(p[id],0,1);
}
float luminance(float4 p:SV_Position):SV_Target {
    float2 nativeUv=p.xy/256.0;
    float2 glUv=float2(nativeUv.x,1-nativeUv.y)*.6+.2;
    glUv.y-=.1;
    float2 sampledUv=float2(glUv.x,1-glUv.y);
    uint2 pixel=min(uint2(sampledUv*sourceSize),sourceSize-1);
    float flag=0,selectedDepth=1;
    [unroll] for(uint i=0;i<9;++i) {
        if(i<layerCount) {
            float depth=depths[i].Load(int3(pixel,0));
            if(depth<1 && depth<=selectedDepth) {
                selectedDepth=depth; flag=normals[i].Load(int3(pixel,0)).w;
            }
        }
    }
    float3 c=scene.Load(int3(pixel,0)).rgb;
    if(!(abs(flag-1)<.1) && !(abs(flag)<.1)) c*=diffuseScale;
    // Stock previous-frame display glow is explicitly zero for this reset.
    return max(dot(c,float3(.2126,.7152,.0722)),0);
}
float downsample(float4 p:SV_Position):SV_Target {
    uint2 pixel=uint2(p.xy)*2;
    return (previousMip.Load(int3(pixel,0))+previousMip.Load(int3(pixel+uint2(1,0),0))+
        previousMip.Load(int3(pixel+uint2(0,1),0))+previousMip.Load(int3(pixel+uint2(1,1),0)))*.25;
}
float expose(float4 p:SV_Position):SV_Target {
    float average=previousMip.Load(int3(0,0,0));
    float fraction=clamp(average,0,coefficient)/coefficient;
    return max(lerp(exposureMax,exposureMin,fraction*fraction),0);
}
)";
        Com<ID3DBlob> vs,signature,error; std::array<Com<ID3DBlob>,3> ps;
        const auto compile=[&](const char* entry,const char* profile,Com<ID3DBlob>& blob) {
            error.Reset(); const auto result=D3DCompile(shader,sizeof(shader)-1,"native-exposure",nullptr,nullptr,
                entry,profile,D3DCOMPILE_ENABLE_STRICTNESS,0,&blob,&error);
            if(FAILED(result) && diagnostics && error)
                diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return result;
        };
        hr=compile("vs","vs_5_0",vs); if(FAILED(hr)) return hr;
        const char* entries[]={"luminance","downsample","expose"};
        for(unsigned i=0;i<3;++i) { hr=compile(entries[i],"ps_5_0",ps[i]); if(FAILED(hr)) return hr; }
        D3D12_DESCRIPTOR_RANGE ranges[2]={};
        ranges[0]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,sceneDescriptors,0,0,0};
        ranges[1]={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,19,0,0};
        D3D12_ROOT_PARAMETER rootParameters[3]={};
        for(unsigned i=0;i<2;++i) {
            rootParameters[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            rootParameters[i].DescriptorTable={1,&ranges[i]};
            rootParameters[i].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        rootParameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rootParameters[2].Constants={0,0,8}; rootParameters[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={3,rootParameters,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&signature,&error); if(FAILED(hr)) return hr;
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,signature->GetBufferPointer(),signature->GetBufferSize(),IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        std::array<Com<ID3D12PipelineState>,3> pipelines;
        for(unsigned i=0;i<3;++i) {
            D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={}; desc.pRootSignature=root.Get();
            desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.PS={ps[i]->GetBufferPointer(),ps[i]->GetBufferSize()};
            desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1; desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
            desc.RasterizerState.DepthClipEnable=TRUE;
            desc.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
            desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R16_FLOAT;
            hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipelines[i])); if(FAILED(hr)) return hr;
        }
        Com<ID3D12DescriptorHeap> srvHeap,rtvHeap;
        D3D12_DESCRIPTOR_HEAP_DESC heap={}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heap.NumDescriptors=30; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&srvHeap)); if(FAILED(hr)) return hr;
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors=10; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr=device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtvHeap)); if(FAILED(hr)) return hr;
        const auto srvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        const auto rtvStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_HEAP_PROPERTIES properties={}; properties.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=256; desc.DepthOrArraySize=1; desc.MipLevels=mipCount;
        desc.Format=DXGI_FORMAT_R16_FLOAT; desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        Com<ID3D12Resource> luminance,exposure;
        hr=device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&luminance)); if(FAILED(hr)) return hr;
        desc.Width=desc.Height=desc.MipLevels=1;
        hr=device->CreateCommittedResource(&properties,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(&exposure)); if(FAILED(hr)) return hr;
        const auto viewAt=[&](unsigned index) { auto h=srvHeap->GetCPUDescriptorHandleForHeapStart(); h.ptr+=SIZE_T(index)*srvStride; return h; };
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
        view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT; device->CreateShaderResourceView(nullptr,&view,viewAt(0));
        for(unsigned i=0;i<exposureMaxLayers;++i) {
            view.Format=i<count?normals[i]->GetDesc().Format:DXGI_FORMAT_R16G16B16A16_UNORM;
            device->CreateShaderResourceView(normals[i].Get(),&view,viewAt(1+i));
            view.Format=DXGI_FORMAT_R32_FLOAT; device->CreateShaderResourceView(depths[i].Get(),&view,viewAt(10+i));
        }
        for(unsigned i=0;i<mipCount;++i) {
            view.Format=DXGI_FORMAT_R16_FLOAT; view.Texture2D.MostDetailedMip=i;
            device->CreateShaderResourceView(luminance.Get(),&view,viewAt(sceneDescriptors+i));
            D3D12_RENDER_TARGET_VIEW_DESC target={}; target.Format=DXGI_FORMAT_R16_FLOAT;
            target.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D; target.Texture2D.MipSlice=i;
            auto handle=rtvHeap->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=SIZE_T(i)*rtvStride;
            device->CreateRenderTargetView(luminance.Get(),&target,handle);
        }
        view.Texture2D.MostDetailedMip=0; device->CreateShaderResourceView(exposure.Get(),&view,viewAt(exposureDescriptor));
        device->CreateShaderResourceView(nullptr,&view,viewAt(nullMipDescriptor));
        auto outputView=rtvHeap->GetCPUDescriptorHandleForHeapStart(); outputView.ptr+=SIZE_T(9)*rtvStride;
        device->CreateRenderTargetView(exposure.Get(),nullptr,outputView);
        mDeviceIdentity=std::move(identity); mRoot=std::move(root); mPipelines=std::move(pipelines);
        mSrv=std::move(srvHeap); mRtv=std::move(rtvHeap); mNormals=std::move(normals); mDepths=std::move(depths);
        mLuminance=std::move(luminance); mExposure=std::move(exposure);
        mFrame=frame; mExtent=extent; mParameters=parameters; mLayerCount=unsigned(count);
        mSrvStride=srvStride; mRtvStride=rtvStride; return S_OK;
    }
    bool ready() const override { return mDeviceIdentity && mRoot && mSrv && mRtv && mLuminance && mExposure; }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override
    {
        Com<IUnknown> identity; return device && mDeviceIdentity &&
            SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==mDeviceIdentity.Get();
    }
    Id frame() const override { return mFrame; }
    Extent extent() const override { return mExtent; }
    ExposureParameters parameters() const { return mParameters; }
    unsigned layerCount() const { return mLayerCount; }
    ID3D12Resource* exposure() const { return mExposure.Get(); }
    ID3D12Resource* luminance() const { return mLuminance.Get(); }
    HRESULT preflight(ID3D12Resource* source,ID3D12Resource* depth,std::uint32_t width,std::uint32_t height) const
    {
        if(!ready() || mRecorded || !sameDevice(source) || !sameDevice(depth) || source==depth ||
           width!=mExtent.width || height!=mExtent.height) return E_INVALIDARG;
        const auto color=source->GetDesc(),d=depth->GetDesc();
        if(color.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || color.Width!=width || color.Height!=height ||
           color.DepthOrArraySize!=1 || color.MipLevels!=1 || color.SampleDesc.Count!=1 ||
           color.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT || !(color.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
           (color.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) ||
           d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Width!=width || d.Height!=height ||
           d.DepthOrArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1 ||
           (d.Format!=DXGI_FORMAT_R32_TYPELESS && d.Format!=DXGI_FORMAT_D32_FLOAT) ||
           !(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) ||
           source==mLuminance.Get() || source==mExposure.Get() || depth==mLuminance.Get() || depth==mExposure.Get())
            return E_INVALIDARG;
        for(unsigned i=0;i<mLayerCount;++i)
            if(source==mNormals[i].Get() || source==mDepths[i].Get() || depth==mNormals[i].Get() || depth==mDepths[i].Get())
                return E_INVALIDARG;
        return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* source,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override
    {
        const auto check=preflight(source,depth,width,height);
        if(FAILED(check) || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !sameDevice(list))
            return E_INVALIDARG;
        Com<ID3D12Device> device; HRESULT hr=source->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels=1;
        view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        device->CreateShaderResourceView(source,&view,mSrv->GetCPUDescriptorHandleForHeapStart());
        mSource=source; mDepth=depth;
        ID3D12DescriptorHeap* heaps[]={mSrv.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootSignature(mRoot.Get()); list->SetGraphicsRootDescriptorTable(0,srv(0));
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        static_assert(sizeof(Constants)==32,"Exposure settings must be eight DWORDs");
        Constants constants={width,height,mLayerCount,256,mParameters.coefficient,mParameters.exposureMin,
            mParameters.exposureMax,mParameters.diffuseLuminanceScale};
        transition(list,source,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        draw(list,0,nullMipDescriptor,0,256,constants);
        transition(list,source,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        transition(list,mLuminance.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead,0);
        for(unsigned mip=1;mip<mipCount;++mip) {
            constants.outputWidth=256u>>mip;
            draw(list,1,sceneDescriptors+mip-1,mip,constants.outputWidth,constants);
            transition(list,mLuminance.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead,mip);
        }
        draw(list,2,sceneDescriptors+8,9,1,constants);
        transition(list,mExposure.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,shaderRead);
        mRecorded=true; return S_OK;
    }
};
}
