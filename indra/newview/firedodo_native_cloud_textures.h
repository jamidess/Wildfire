// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_upload.h"

namespace firedodo_native
{
inline bool sameCloudTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
        a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip || a.mips.size()!=b.mips.size()) return false;
    for(std::size_t n=0;n<a.mips.size();++n)
        if(a.mips[n].width!=b.mips[n].width || a.mips[n].height!=b.mips[n].height || a.mips[n].bytes!=b.mips[n].bytes) return false;
    return true;
}
// Single-threaded two-texture owner: prepare -> reserve -> record -> submit ->
// queue signal -> retire. Keep alive through retirement/device teardown, even
// on submission failure. No waits or submission here. Once recorded, commands
// must execute before the reserved signal; abandoning them requires teardown.
// Caller supplies an open direct list, compatible root table 0 (t0/t1), and a
// pipeline whose static samplers match sampler(). record replaces SRV heap state.
class CloudTexturePair
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    SkyTextureUpload mTextures[2];
    SkyTextureSnapshot mSources[2];
    Com<ID3D12DescriptorHeap> mHeap;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    bool mValid=false,mReserved=false,mRecorded=false,mUpload[2]={};
    unsigned mUploads=0,mHeaps=0;
    HRESULT idle() const {
        if(!mFence) return S_OK;
        const auto v=mFence->GetCompletedValue();
        if(v==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return v>=mValue?S_OK:E_PENDING;
    }
public:
    CloudTexturePair()=default;
    CloudTexturePair(const CloudTexturePair&)=delete;
    CloudTexturePair& operator=(const CloudTexturePair&)=delete;
    unsigned uploads() const { return mUploads; }
    unsigned heapBuilds() const { return mHeaps; }
    bool stagingHeld() const { return mTextures[0].staging || mTextures[1].staging; }
    const D3D12_SAMPLER_DESC* sampler(unsigned n) const { return mValid && n<2?&mTextures[n].sampler:nullptr; }
    HRESULT retire() {
        const HRESULT hr=idle(); if(FAILED(hr)) return hr;
        if(mRecorded) for(unsigned n=0;n<2;++n) { mTextures[n].staging.Reset(); mUpload[n]=false; }
        mFence.Reset(); mReserved=false; mRecorded=false; mValid=false;
        return S_OK;
    }
    HRESULT prepare(ID3D12Device* device,const SkyTextureSnapshot& a,const SkyTextureSnapshot& b) {
        HRESULT hr=retire(); if(FAILED(hr)) return hr;
        if(!device || a.role!=SkyTextureRole::CloudCurrent || b.role!=SkyTextureRole::CloudNext ||
            a.validate()!=SkyTextureCheck::Ready || b.validate()!=SkyTextureCheck::Ready) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const SkyTextureSnapshot* sources[]={&a,&b};
        SkyTextureUpload candidates[2]; SkyTextureSnapshot snapshots[2]; bool changed[2]={};
        for(unsigned n=0;n<2;++n) {
            changed[n]=!mTextures[n].texture || !sameCloudTexture(*sources[n],mSources[n]);
            if(changed[n]) {
                snapshots[n]=*sources[n];
                hr=candidates[n].create(device,*sources[n]); if(FAILED(hr)) return hr;
            }
        }
        Com<ID3D12DescriptorHeap> heap=mHeap;
        if(!heap) {
            D3D12_DESCRIPTOR_HEAP_DESC desc={}; desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.NumDescriptors=2; desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap)); if(FAILED(hr)) return hr;
        }
        auto handle=heap->GetCPUDescriptorHandleForHeapStart();
        for(unsigned n=0;n<2;++n) {
            if(changed[n]) {
                mTextures[n]=std::move(candidates[n]); mSources[n]=std::move(snapshots[n]); mUpload[n]=true; ++mUploads;
                device->CreateShaderResourceView(mTextures[n].texture.Get(),&mTextures[n].srv,handle);
            }
            handle.ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        if(!mHeap) ++mHeaps;
        mHeap=std::move(heap); mDevice=std::move(identity); mValid=true; return S_OK;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value) {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr;
        if(mReserved) return E_UNEXPECTED;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG;
        mFence=fence; mValue=value; mReserved=true; return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list) {
        if(!list) return E_INVALIDARG;
        if(!mValid || !mReserved || mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        for(unsigned n=0;n<2;++n) if(mUpload[n]) {
            if(!mTextures[n].record(list)) return E_UNEXPECTED;
        }
        ID3D12DescriptorHeap* heaps[]={mHeap.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(0,mHeap->GetGPUDescriptorHandleForHeapStart());
        mRecorded=true; return S_OK;
    }
};
}
