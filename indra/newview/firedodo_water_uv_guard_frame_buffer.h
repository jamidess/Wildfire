// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_uv_guard_frame.h"
#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native {
class WaterUvGuardFrameBuffer {
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mBuffer;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    std::size_t mBytes=0;
    bool mValid=false;
    HRESULT idle() const {
        if(!mFence) return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mValue?S_OK:E_PENDING;
    }
public:
    HRESULT update(ID3D12Device* device,const WaterUvGuardFrame& frame) {
        if(!device) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        mValid=false;
        if(!frame.valid()) return E_INVALIDARG;
        Com<IUnknown> identity;
        hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && mDevice.Get()!=identity.Get()) return E_INVALIDARG;
        const auto bytes=frame.words.size()*sizeof(std::uint32_t);
        if(!mBuffer || bytes!=mBytes) {
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=bytes; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Com<ID3D12Resource> buffer;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffer)); if(FAILED(hr)) return hr;
            mBuffer=std::move(buffer); mDevice=std::move(identity); mBytes=bytes;
        }
        void* mapped=nullptr; D3D12_RANGE empty={};
        hr=mBuffer->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(mapped,frame.words.data(),bytes);
        const D3D12_RANGE written={0,bytes}; mBuffer->Unmap(0,&written);
        mValid=true; return S_OK;
    }
    D3D12_GPU_VIRTUAL_ADDRESS address() const { return mValid?mBuffer->GetGPUVirtualAddress():0; }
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
} // namespace firedodo_native
