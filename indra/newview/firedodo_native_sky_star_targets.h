// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_star_pipeline.h"

namespace firedodo_native
{
class SkyStarTargetSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mResources[5];
    Com<ID3D12DescriptorHeap> mRTV,mDSV;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    SkyStarPipelineConfig mConfig;
    unsigned mWidth=0,mHeight=0,mGenerations=0,mStride=0;
    bool mValid=false,mReserved=false;
    HRESULT idle() const
    {
        if(!mFence) return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mValue?S_OK:E_PENDING;
    }
public:
    unsigned generations() const { return mGenerations; }
    unsigned planes() const { return mValid?mConfig.targets()+(mConfig.depth?1u:0u):0; }
    ID3D12Resource* resource(unsigned n) const { return n<planes()?mResources[n].Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(unsigned n) const
    {
        if(!mValid || n>=mConfig.targets()) return {};
        auto handle=mRTV->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=n*mStride; return handle;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE dsv() const
    {
        return mValid && mConfig.depth?mDSV->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{};
    }
    HRESULT prepare(ID3D12Device* device,const SkyStarPipelineConfig& config,unsigned width,unsigned height)
    {
        HRESULT hr=idle(); if(FAILED(hr)) return hr; mValid=false; mReserved=false;
        if(!device || !config.valid() || !width || !height || width>4096 || height>4096) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const bool changed=width!=mWidth || height!=mHeight || config.layout!=mConfig.layout ||
            config.emissive!=mConfig.emissive || config.colorOnly!=mConfig.colorOnly || config.depth!=mConfig.depth;
        if(changed) {
            Com<ID3D12Resource> resources[5]; Com<ID3D12DescriptorHeap> rtv,dsv;
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            heapDesc.NumDescriptors=config.targets(); hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv));
            if(FAILED(hr)) return hr;
            if(config.depth) {
                heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; heapDesc.NumDescriptors=1;
                hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&dsv)); if(FAILED(hr)) return hr;
            }
            const unsigned stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=width; desc.Height=height; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
            for(unsigned n=0;n<config.targets()+(config.depth?1u:0u);++n) {
                const bool depth=n==config.targets(); desc.Format=depth?DXGI_FORMAT_D24_UNORM_S8_UINT:config.format(n);
                desc.Flags=depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
                hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,
                    IID_PPV_ARGS(&resources[n])); if(FAILED(hr)) return hr;
                if(depth) device->CreateDepthStencilView(resources[n].Get(),nullptr,dsv->GetCPUDescriptorHandleForHeapStart());
                else { auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=n*stride;
                    device->CreateRenderTargetView(resources[n].Get(),nullptr,handle); }
            }
            for(unsigned n=0;n<5;++n) mResources[n]=std::move(resources[n]);
            mRTV=std::move(rtv); mDSV=std::move(dsv); mStride=stride;
            mWidth=width; mHeight=height; ++mGenerations;
        }
        mConfig=config; mDevice=std::move(identity); mValid=true; return S_OK;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value)
    {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr; if(mReserved) return E_UNEXPECTED;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr; if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const auto completed=fence->GetCompletedValue(); if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        mFence=fence; mValue=value; mReserved=true; return S_OK;
    }
};
}
