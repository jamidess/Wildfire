// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_draw_constants.h"
#include <d3d12.h>
#include <wrl/client.h>
#include <cstring>

namespace firedodo_native
{
// Private per-draw CBV owner. Reserve on the renderer fence before submission;
// never overwrite or resize pending constants, even after submit/wait failure.
class WaterReferenceBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mBuffer;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    std::size_t mCount=0;
    bool mValid=false;
    HRESULT idle() const {
        if(!mFence) return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mValue?S_OK:E_PENDING;
    }
public:
    WaterReferenceBuffer()=default;
    WaterReferenceBuffer(const WaterReferenceBuffer&)=delete;
    WaterReferenceBuffer& operator=(const WaterReferenceBuffer&)=delete;
    static constexpr UINT64 stride=(sizeof(WaterReferenceDrawConstants)+255)&~UINT64(255);
    static_assert(stride==512,"reference constants require two aligned CBV blocks");
    HRESULT update(ID3D12Device* device,const std::vector<WaterReferenceDrawConstants>& packets) {
        if(!device) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        mValid=false;
        if(packets.empty() || packets.size()>WaterSnapshot::maxDraws) return E_INVALIDARG;
        for(const auto& packet:packets) for(float value:packet) if(!std::isfinite(value)) return E_INVALIDARG;
        Com<IUnknown> identity;
        hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && mDevice.Get()!=identity.Get()) return E_INVALIDARG;
        if(!mBuffer || mCount!=packets.size()) {
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=stride*packets.size(); desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Com<ID3D12Resource> buffer;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer)); if(FAILED(hr)) return hr;
            mBuffer=std::move(buffer); mDevice=std::move(identity); mCount=packets.size();
        }
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        hr=mBuffer->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memset(mapped,0,static_cast<std::size_t>(stride*mCount));
        for(std::size_t index=0;index<mCount;++index)
            std::memcpy(static_cast<char*>(mapped)+stride*index,packets[index].data(),sizeof(packets[index]));
        const D3D12_RANGE written={0,static_cast<SIZE_T>(stride*mCount)}; mBuffer->Unmap(0,&written);
        mValid=true; return S_OK;
    }
    D3D12_GPU_VIRTUAL_ADDRESS address(std::size_t draw) const {
        return mValid && draw<mCount?mBuffer->GetGPUVirtualAddress()+stride*draw:0;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value) {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        mFence=fence; mValue=value; return S_OK;
    }
};
}
