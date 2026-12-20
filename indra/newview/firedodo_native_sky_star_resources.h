// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_star_pipeline.h"
#include "firedodo_native_sky_upload.h"
#include <cstring>

namespace firedodo_native
{
inline bool sameSkyStarTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
        a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip || a.mips.size()!=b.mips.size()) return false;
    for(std::size_t n=0;n<a.mips.size();++n)
        if(a.mips[n].width!=b.mips[n].width || a.mips[n].height!=b.mips[n].height ||
            a.mips[n].bytes!=b.mips[n].bytes) return false;
    return true;
}

// Persistent one-SRV StarBloom owner.  prepare/reserve/record are explicit;
// caller submits and signals the reserved fence after the last consumer.
class SkyStarTexture
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    SkyTextureUpload mTexture;
    SkyTextureSnapshot mSource;
    Com<ID3D12DescriptorHeap> mHeap;
    Com<IUnknown> mDevice;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    bool mValid=false,mReserved=false,mRecorded=false,mUpload=false;
    unsigned mUploads=0,mHeapBuilds=0;
    HRESULT idle() const
    {
        if(!mFence) return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mValue?S_OK:E_PENDING;
    }
public:
    SkyStarTexture()=default;
    SkyStarTexture(const SkyStarTexture&)=delete;
    SkyStarTexture& operator=(const SkyStarTexture&)=delete;
    unsigned uploads() const { return mUploads; }
    unsigned heapBuilds() const { return mHeapBuilds; }
    bool stagingHeld() const { return mTexture.staging!=nullptr; }
    const D3D12_SAMPLER_DESC* sampler() const { return mValid?&mTexture.sampler:nullptr; }
    HRESULT retire()
    {
        const HRESULT hr=idle(); if(FAILED(hr)) return hr;
        if(mRecorded) { mTexture.staging.Reset(); mUpload=false; }
        mFence.Reset(); mReserved=false; mRecorded=false; mValid=false; return S_OK;
    }
    HRESULT prepare(ID3D12Device* device,const SkyTextureSnapshot& bloom)
    {
        HRESULT hr=retire(); if(FAILED(hr)) return hr;
        if(!device || bloom.role!=SkyTextureRole::StarBloom || bloom.validate()!=SkyTextureCheck::Ready) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const bool changed=!mTexture.texture || !sameSkyStarTexture(bloom,mSource);
        SkyTextureUpload candidate; SkyTextureSnapshot snapshot;
        if(changed) { snapshot=bloom; hr=candidate.create(device,bloom); if(FAILED(hr)) return hr; }
        Com<ID3D12DescriptorHeap> heap=mHeap;
        if(!heap) {
            D3D12_DESCRIPTOR_HEAP_DESC desc={}; desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.NumDescriptors=1; desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap)); if(FAILED(hr)) return hr;
        }
        if(changed) {
            mTexture=std::move(candidate); mSource=std::move(snapshot); mUpload=true; ++mUploads;
            device->CreateShaderResourceView(mTexture.texture.Get(),&mTexture.srv,heap->GetCPUDescriptorHandleForHeapStart());
        }
        if(!mHeap) ++mHeapBuilds;
        mHeap=std::move(heap); mDevice=std::move(identity); mValid=true; return S_OK;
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
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        if(!list) return E_INVALIDARG;
        if(!mValid || !mReserved || mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr; if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        if(mUpload && !mTexture.record(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={mHeap.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(SkyStarGraphicsPipeline::textureRoot,mHeap->GetGPUDescriptorHandleForHeapStart());
        mRecorded=true; return S_OK;
    }
};

inline bool sameSkyStarGeometry(const std::vector<SkyVertex>& a,const std::vector<SkyVertex>& b)
{
    if(a.size()!=b.size()) return false;
    for(std::size_t n=0;n<a.size();++n)
        if(std::memcmp(&a[n],&b[n],sizeof(SkyVertex))) return false;
    return true;
}

// Persistent triangle-list vertex buffer.  Upload-heap storage avoids a hidden
// copy submission; the fence still protects every recorded GPU consumer.
class SkyStarGeometryBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    Com<ID3D12Resource> mBuffer;
    Com<ID3D12Fence> mFence;
    UINT64 mValue=0;
    std::vector<SkyVertex> mSource;
    bool mValid=false,mReserved=false,mRecorded=false;
    unsigned mUploads=0;
    HRESULT idle() const
    {
        if(!mFence) return S_OK;
        const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        return completed>=mValue?S_OK:E_PENDING;
    }
public:
    SkyStarGeometryBuffer()=default;
    SkyStarGeometryBuffer(const SkyStarGeometryBuffer&)=delete;
    SkyStarGeometryBuffer& operator=(const SkyStarGeometryBuffer&)=delete;
    unsigned uploads() const { return mUploads; }
    unsigned vertices() const { return static_cast<unsigned>(mSource.size()); }
    HRESULT retire()
    {
        const HRESULT hr=idle(); if(FAILED(hr)) return hr;
        mFence.Reset(); mReserved=false; mRecorded=false; mValid=false; return S_OK;
    }
    HRESULT prepare(ID3D12Device* device,const SkyGeometry& geometry)
    {
        HRESULT hr=retire(); if(FAILED(hr)) return hr;
        const auto& source=geometry.vertices();
        if(!device || geometry.kind()!=SkyGeometryKind::Stars ||
            SkyGeometry::validate(SkyGeometryKind::Stars,source,{})!=SkyGeometryResult::Ready) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        if(!mBuffer || !sameSkyStarGeometry(source,mSource)) {
            auto snapshot=source;
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=source.size()*sizeof(SkyVertex); desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            Com<ID3D12Resource> candidate;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr,IID_PPV_ARGS(&candidate)); if(FAILED(hr)) return hr;
            void* mapped=nullptr; D3D12_RANGE empty={0,0}; hr=candidate->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,source.data(),static_cast<std::size_t>(desc.Width));
            const D3D12_RANGE written={0,static_cast<SIZE_T>(desc.Width)}; candidate->Unmap(0,&written);
            mSource=std::move(snapshot); mBuffer=std::move(candidate); ++mUploads;
        }
        mDevice=std::move(identity); mValid=true; return S_OK;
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
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        if(!list) return E_INVALIDARG;
        if(!mValid || !mReserved || mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> device; Com<IUnknown> identity;
        HRESULT hr=list->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr; if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        D3D12_VERTEX_BUFFER_VIEW view={mBuffer->GetGPUVirtualAddress(),
            static_cast<UINT>(mSource.size()*sizeof(SkyVertex)),sizeof(SkyVertex)};
        list->IASetVertexBuffers(0,1,&view); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        mRecorded=true; return S_OK;
    }
    HRESULT draw(ID3D12GraphicsCommandList* list) const
    {
        if(!list) return E_INVALIDARG;
        if(!mValid || !mReserved || !mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        list->DrawInstanced(static_cast<UINT>(mSource.size()),1,0,0); return S_OK;
    }
};
}
