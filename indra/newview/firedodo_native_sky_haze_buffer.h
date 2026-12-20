// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_constants.h"
#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native
{
// Fence-guarded, single-threaded upload owner for one haze constant packet.
class SkyHazeParameterBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12Resource> mBuffer; Com<IUnknown> mDevice; Com<ID3D12Fence> mFence;
    UINT64 mValue=0; bool mValid=false;
    HRESULT idle() const {
        if(!mFence) return S_OK; const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mValue?S_OK:E_PENDING;
    }
public:
    static constexpr UINT64 allocationBytes=(sizeof(SkyHazeConstants)+255)&~UINT64(255);
    HRESULT create(ID3D12Device* device)
    {
        if(!device) return E_INVALIDARG; if(mBuffer) return E_UNEXPECTED;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=allocationBytes;
        desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        Com<ID3D12Resource> buffer; Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&buffer)); if(FAILED(hr)) return hr;
        mBuffer=std::move(buffer); mDevice=std::move(identity); return S_OK;
    }
    HRESULT update(const SkyUniformSnapshot& source)
    {
        if(!mBuffer) return E_UNEXPECTED; const auto available=idle(); if(FAILED(available)) return available;
        mValid=false; SkyHazeConstants packet; const bool valid=packSkyHazeConstants(source,packet);
        void* mapped=nullptr; D3D12_RANGE empty={0,0}; HRESULT hr=mBuffer->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        std::memset(mapped,0,static_cast<std::size_t>(allocationBytes)); if(valid) std::memcpy(mapped,&packet,sizeof(packet));
        const D3D12_RANGE written={0,static_cast<SIZE_T>(allocationBytes)}; mBuffer->Unmap(0,&written);
        mValid=valid; return valid?S_OK:E_INVALIDARG;
    }
    D3D12_GPU_VIRTUAL_ADDRESS address() const { return mValid?mBuffer->GetGPUVirtualAddress():0; }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value)
    {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr; Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr; hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG; const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED; if(completed>=value) return E_INVALIDARG;
        mFence=fence; mValue=value; return S_OK;
    }
};
static_assert(SkyHazeParameterBuffer::allocationBytes==512,"haze CBV allocation alignment");
}
