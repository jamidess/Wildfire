// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_pipeline.h"
#include <array>
#include <cmath>
#include <cstring>

namespace firedodo_native
{
class TerrainTargetSet
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mResources[5];
    Com<ID3D12DescriptorHeap> mRtv,mDsv;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mFenceValue=0;
    TerrainPipelineConfig mConfig;
    DXGI_FORMAT mDepthFormat=DXGI_FORMAT_D32_FLOAT;
    unsigned mWidth=0,mHeight=0,mGenerations=0,mStride=0;
    bool mValid=false,mReserved=false,mHasOptimizedColorClear=false;
    std::array<float,4> mOptimizedColorClear{};
    HRESULT idle() const
    {
        if(!mFence) return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mFenceValue?S_OK:E_PENDING;
    }
public:
    unsigned generations() const { return mGenerations; }
    unsigned planes() const { return mValid?mConfig.targets()+1:0; }
    ID3D12Resource* resource(unsigned index) const
        { return index<planes()?mResources[index].Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(unsigned index) const
    {
        if(!mValid || index>=mConfig.targets()) return {};
        auto handle=mRtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=index*mStride; return handle;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE dsv() const
        { return mValid?mDsv->GetCPUDescriptorHandleForHeapStart():D3D12_CPU_DESCRIPTOR_HANDLE{}; }
    ID3D12Resource* depth() const
        { return mValid?mResources[mConfig.targets()].Get():nullptr; }
    DXGI_FORMAT depthFormat() const { return mValid?mDepthFormat:DXGI_FORMAT_UNKNOWN; }
    HRESULT prepare(ID3D12Device* device,const TerrainPipelineConfig& config,unsigned width,unsigned height,
        DXGI_FORMAT depthFormat=DXGI_FORMAT_D32_FLOAT,const std::array<float,4>* optimizedColorClear=nullptr)
    {
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        mValid=false; mReserved=false; mFence.Reset();
        if(!device || !config.valid() || !width || !height || width>4096 || height>4096 ||
           (depthFormat!=DXGI_FORMAT_D32_FLOAT && depthFormat!=DXGI_FORMAT_D24_UNORM_S8_UINT)) return E_INVALIDARG;
        const std::array<float,4> requestedColorClear=optimizedColorClear?*optimizedColorClear:std::array<float,4>{};
        if(optimizedColorClear) for(float value:requestedColorClear) if(!std::isfinite(value)) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const bool changed=width!=mWidth || height!=mHeight || config.layout!=mConfig.layout
            || config.emissive!=mConfig.emissive || config.colorFormat!=mConfig.colorFormat || depthFormat!=mDepthFormat
            || mHasOptimizedColorClear!=(optimizedColorClear!=nullptr)
            || (optimizedColorClear && std::memcmp(requestedColorClear.data(),mOptimizedColorClear.data(),sizeof(requestedColorClear))!=0);
        if(changed)
        {
            Com<ID3D12Resource> resources[5]; Com<ID3D12DescriptorHeap> rtv,dsv;
            D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            descriptor.NumDescriptors=config.targets();
            hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&rtv)); if(FAILED(hr)) return hr;
            descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; descriptor.NumDescriptors=1;
            hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&dsv)); if(FAILED(hr)) return hr;
            const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=width; desc.Height=height; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1;
            for(unsigned index=0;index<config.targets()+1;++index)
            {
                const bool depth=index==config.targets();
                desc.Format=depth?(depthFormat==DXGI_FORMAT_D32_FLOAT?DXGI_FORMAT_R32_TYPELESS:
                    DXGI_FORMAT_R24G8_TYPELESS):config.format(index);
                desc.Flags=depth?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
                D3D12_CLEAR_VALUE clear={}; clear.Format=depth?depthFormat:desc.Format;
                if(depth) clear.DepthStencil.Depth=1.f;
                else if(optimizedColorClear) std::memcpy(clear.Color,requestedColorClear.data(),sizeof(requestedColorClear));
                hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET,
                    depth || optimizedColorClear?&clear:nullptr,IID_PPV_ARGS(&resources[index])); if(FAILED(hr)) return hr;
                if(depth) { D3D12_DEPTH_STENCIL_VIEW_DESC view={}; view.Format=depthFormat;
                    view.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
                    device->CreateDepthStencilView(resources[index].Get(),&view,
                        dsv->GetCPUDescriptorHandleForHeapStart()); }
                else { auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=index*stride;
                    device->CreateRenderTargetView(resources[index].Get(),nullptr,handle); }
            }
            for(unsigned index=0;index<5;++index) mResources[index]=std::move(resources[index]);
            mRtv=std::move(rtv); mDsv=std::move(dsv); mStride=stride;
            mWidth=width; mHeight=height; ++mGenerations;
        }
        mDevice=std::move(identity); mConfig=config; mDepthFormat=depthFormat;
        mHasOptimizedColorClear=optimizedColorClear!=nullptr; mOptimizedColorClear=requestedColorClear;
        mValid=true; return S_OK;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value)
    {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr; if(mReserved) return E_UNEXPECTED;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        mFence=fence; mFenceValue=value; mReserved=true; return S_OK;
    }
};
}
