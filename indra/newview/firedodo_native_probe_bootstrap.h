// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// A GPU-cleared neutral start pair for source feedback, never a completed scene.
#pragma once
#include "firedodo_native_reflection_probe_producer.h"

namespace firedodo_native
{
// Keep this owner until safeToRelease(), including failed/uncertain submissions.
// Neither create nor poll waits on a GPU fence. Returned pairs independently
// retain their two native textures after this retired producer is destroyed.
class ReflectionProbeSourceBootstrapProducer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct TextureOwner
    {
        Com<ID3D12Resource> resource;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    };
    Com<ID3D12Device> mDevice;
    Com<ID3D12CommandQueue> mQueue;
    Com<ID3D12Fence> mFence;
    Com<ID3D12DescriptorHeap> mViews;
    std::unique_ptr<CloudCommandContext> mCommands;
    std::shared_ptr<TextureOwner> mRadiance,mIrradiance;
    ReflectionProbeUpdateIdentity mIdentity;
    ReflectionProbeUpdateConfig mConfig;
    ReflectionProbeNativeSourceBootstrap mBootstrap;
    Id mManagerEpoch=0,mSubmitted=0;
    bool mAttempted=false,mCreated=false,mMayHaveSubmitted=false,mPoisoned=false,mReady=false;

    static Id identity(IUnknown* value)
    {
        Com<IUnknown> canonical;
        return value && SUCCEEDED(value->QueryInterface(IID_PPV_ARGS(&canonical)))?
            static_cast<Id>(reinterpret_cast<std::uintptr_t>(canonical.Get())):0;
    }
    static bool sameD3D12Device(ID3D12Device* a,ID3D12Device* b)
    {
        if(!a || !b) return false;
        if(a==b) return true;
        Com<IUnknown> unkA,unkB;
        if(SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
           SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
           unkA.Get()==unkB.Get()) return true;
        if(FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason())) return false;
        const LUID luidA=a->GetAdapterLuid();
        const LUID luidB=b->GetAdapterLuid();
        return luidA.LowPart==luidB.LowPart && luidA.HighPart==luidB.HighPart;
    }
    HRESULT texture(std::shared_ptr<TextureOwner>& output,UINT size,UINT levels,DXGI_FORMAT format)
    {
        auto next=std::make_shared<TextureOwner>();
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=desc.Height=size;desc.DepthOrArraySize=6;desc.MipLevels=static_cast<UINT16>(levels);
        desc.Format=format;desc.SampleDesc.Count=1;desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear{};clear.Format=format;clear.Color[3]=format==DXGI_FORMAT_R8G8B8A8_UNORM?1.f:0.f;
        const HRESULT hr=mDevice->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&next->resource));
        if(FAILED(hr))return hr;
        next->srv.Format=format;next->srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        next->srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        next->srv.TextureCube.MipLevels=levels;output=std::move(next);return S_OK;
    }
    ReflectionProbeNativeCube cube(const std::shared_ptr<TextureOwner>& owner,
        ReflectionProbeArtifactKind kind,Id resource) const
    {
        ReflectionProbeNativeCube result;ReflectionProbeArtifactInfo info;
        info.identity=mIdentity;info.kind=kind;info.resource=resource;
        const UINT size=kind==ReflectionProbeArtifactKind::ClearedRadiance?mConfig.resolution:16;
        info.extent={size,size};info.mipLevels=owner->srv.TextureCube.MipLevels;
        info.phase=ReflectionProbeSourcePhase::Direct;
        result.mArtifact=ReflectionProbeNativeArtifact(info,owner);result.mOwner=owner;
        result.mResource=owner->resource;result.mSrv=owner->srv;return result;
    }
public:
    ReflectionProbeSourceBootstrapProducer()=default;
    ReflectionProbeSourceBootstrapProducer(const ReflectionProbeSourceBootstrapProducer&)=delete;
    ReflectionProbeSourceBootstrapProducer& operator=(const ReflectionProbeSourceBootstrapProducer&)=delete;
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,
        ReflectionProbeUpdateIdentity requested,Id managerEpoch,const ReflectionProbeUpdateConfig& config,bool hdr=true)
    {
        const Id ids[]{requested.backend,requested.provider,requested.epoch,requested.defaultProbe,managerEpoch};
        if(mAttempted || !device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !config.valid() || !config.probeLevel ||
            config.sourceDomain!=ReflectionProbeSourceDomain::BoundedEnvironmentGeometry)return E_INVALIDARG;
        for(Id id:ids)if(!id || id==invalidCompletion)return E_INVALIDARG;
        Com<ID3D12Device> queueDevice;
        HRESULT hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice));if(FAILED(hr))return hr;
        if(!sameD3D12Device(device,queueDevice.Get()))return E_INVALIDARG;
        mAttempted=true;mDevice=device;mQueue=queue;mConfig=config;mManagerEpoch=managerEpoch;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&mFence));if(FAILED(hr))return hr;
        requested.queue=identity(queue);requested.fence=identity(mFence.Get());mIdentity=requested;
        const auto format=hdr?DXGI_FORMAT_R11G11B10_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
        hr=texture(mRadiance,config.resolution,config.radianceMipLevels(),format);if(FAILED(hr))return hr;
        hr=texture(mIrradiance,16,1,format);if(FAILED(hr))return hr;
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hd.NumDescriptors=6*(config.radianceMipLevels()+1);
        hr=device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&mViews));if(FAILED(hr))return hr;
        mCommands=std::make_unique<CloudCommandContext>();hr=mCommands->create(device,queue);if(FAILED(hr))return hr;
        hr=mCommands->begin();if(FAILED(hr))return hr;
        auto target=mViews->GetCPUDescriptorHandleForHeapStart();
        const UINT stride=device->GetDescriptorHandleIncrementSize(hd.Type);
        const float zero[4]{0,0,0,hdr?0.f:1.f};
        for(const auto& owner:{mRadiance,mIrradiance})
        {
            for(UINT face=0;face<6;++face)for(UINT mip=0;mip<owner->srv.TextureCube.MipLevels;++mip)
            {
                D3D12_RENDER_TARGET_VIEW_DESC view{};view.Format=format;
                view.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2DARRAY;view.Texture2DArray.MipSlice=mip;
                view.Texture2DArray.FirstArraySlice=face;view.Texture2DArray.ArraySize=1;
                device->CreateRenderTargetView(owner->resource.Get(),&view,target);
                mCommands->list()->ClearRenderTargetView(target,zero,0,nullptr);target.ptr+=stride;
            }
            D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={owner->resource.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
            mCommands->list()->ResourceBarrier(1,&barrier);
        }
        // Ownership is already installed before execution. A failed submit or
        // Signal cannot establish retirement and must retain this whole owner.
        mMayHaveSubmitted=true;mSubmitted=1;
        hr=mCommands->submit();if(FAILED(hr)){mPoisoned=true;return hr;}
        hr=queue->Signal(mFence.Get(),mSubmitted);if(FAILED(hr)){mPoisoned=true;return hr;}
        mCreated=true;return S_OK;
    }
    HRESULT poll()
    {
        if(!mCreated || mPoisoned)return E_UNEXPECTED;
        if(mReady)return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX){mPoisoned=true;return DXGI_ERROR_DEVICE_REMOVED;}
        if(completed<mSubmitted)return E_PENDING;
        ReflectionProbeNativeSourceBootstrap next;
        next.mIdentity=mIdentity;next.mConfig=mConfig;next.mManagerEpoch=mManagerEpoch;
        next.mSubmittedFence=mSubmitted;next.mCompletedFence=completed;
        next.mRadiance=cube(mRadiance,ReflectionProbeArtifactKind::ClearedRadiance,1);
        next.mIrradiance=cube(mIrradiance,ReflectionProbeArtifactKind::ClearedIrradiance,2);
        if(!next.valid()){mPoisoned=true;return E_UNEXPECTED;}
        mBootstrap=std::move(next);mCommands.reset();mViews.Reset();mReady=true;return S_OK;
    }
    ReflectionProbeNativeSourceBootstrap bootstrap() const {return mReady?mBootstrap:ReflectionProbeNativeSourceBootstrap{};}
    const ReflectionProbeUpdateIdentity& identity() const {return mIdentity;}
    Id submitted() const {return mSubmitted;}
    bool poisoned() const {return mPoisoned;}
    bool safeToRelease() const {return !mMayHaveSubmitted || (mReady && !mPoisoned);}
};
}
