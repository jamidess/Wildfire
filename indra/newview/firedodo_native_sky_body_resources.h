// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_body_pipeline.h"
#include "firedodo_native_sky_upload.h"
#include <cstring>

namespace firedodo_native
{
inline bool sameSkyBodyTexture(const SkyTextureSnapshot& a,const SkyTextureSnapshot& b)
{
    if(a.resource!=b.resource || a.revision!=b.revision || a.role!=b.role || a.format!=b.format ||
        a.u!=b.u || a.v!=b.v || a.filter!=b.filter || a.lastMip!=b.lastMip || a.mips.size()!=b.mips.size()) return false;
    for(std::size_t n=0;n<a.mips.size();++n)
        if(a.mips[n].width!=b.mips[n].width || a.mips[n].height!=b.mips[n].height ||
            a.mips[n].bytes!=b.mips[n].bytes) return false;
    return true;
}

class SkyBodyTextures
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    SkyTextureUpload mTexture[2]; SkyTextureSnapshot mSource[2];
    Com<ID3D12DescriptorHeap> mHeap; Com<IUnknown> mDevice; Com<ID3D12Fence> mFence;
    UINT64 mValue=0; bool mValid=false,mReserved=false,mRecorded=false,mUpload[2]={};
    unsigned mUploads=0,mHeapBuilds=0; SkyBodyKind mKind=SkyBodyKind::Sun; bool mAlternate=false;
    HRESULT idle() const { if(!mFence) return S_OK; const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED; return completed>=mValue?S_OK:E_PENDING; }
public:
    unsigned uploads() const { return mUploads; }
    unsigned heapBuilds() const { return mHeapBuilds; }
    bool alternate() const { return mValid && mAlternate; }
    const D3D12_SAMPLER_DESC* sampler(unsigned slot) const
        { return mValid && slot<2 ? &(mAlternate || slot==0?mTexture[slot]:mTexture[0]).sampler : nullptr; }
    HRESULT retire() { const HRESULT hr=idle(); if(FAILED(hr)) return hr;
        if(mRecorded) { for(unsigned n=0;n<2;++n) if(mUpload[n]) mTexture[n].staging.Reset();
            mUpload[0]=mUpload[1]=false; }
        mFence.Reset(); mReserved=mRecorded=mValid=false; return S_OK; }
    HRESULT prepare(ID3D12Device* device,const SkyBodyDrawInput& input)
    {
        HRESULT hr=retire(); if(FAILED(hr)) return hr;
        if(!device || !input.valid()) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const bool alternate=input.next!=nullptr; const SkyTextureSnapshot* requested[2]={input.current,alternate?input.next:input.current};
        SkyTextureUpload candidate[2]; SkyTextureSnapshot snapshot[2]; bool changed[2]={};
        for(unsigned n=0;n<(alternate?2u:1u);++n) {
            changed[n]=!mTexture[n].texture || !sameSkyBodyTexture(*requested[n],mSource[n]);
            if(changed[n]) { snapshot[n]=*requested[n]; hr=candidate[n].create(device,*requested[n]); if(FAILED(hr)) return hr; }
        }
        Com<ID3D12DescriptorHeap> heap=mHeap;
        if(!heap) { D3D12_DESCRIPTOR_HEAP_DESC desc={}; desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
            desc.NumDescriptors=2; desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
            hr=device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap)); if(FAILED(hr)) return hr; }
        for(unsigned n=0;n<(alternate?2u:1u);++n) if(changed[n]) {
            mTexture[n]=std::move(candidate[n]); mSource[n]=std::move(snapshot[n]); mUpload[n]=true; ++mUploads;
        }
        const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto handle=heap->GetCPUDescriptorHandleForHeapStart();
        device->CreateShaderResourceView(mTexture[0].texture.Get(),&mTexture[0].srv,handle); handle.ptr+=stride;
        const auto& second=alternate?mTexture[1]:mTexture[0];
        device->CreateShaderResourceView(second.texture.Get(),&second.srv,handle);
        if(!mHeap) ++mHeapBuilds; mHeap=std::move(heap); mDevice=std::move(identity);
        mKind=input.state.kind; mAlternate=alternate; mValid=true; return S_OK;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value)
    {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG;
        HRESULT hr=idle(); if(FAILED(hr)) return hr; if(mReserved) return E_UNEXPECTED;
        Com<ID3D12Device> device; Com<IUnknown> identity; hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
        hr=device.As(&identity); if(FAILED(hr)) return hr; if(identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        const auto completed=fence->GetCompletedValue(); if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
        if(completed>=value) return E_INVALIDARG; mFence=fence; mValue=value; mReserved=true; return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        if(!list) return E_INVALIDARG; if(!mValid || !mReserved || mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        if(list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        for(unsigned n=0;n<(mAlternate?2u:1u);++n) if(mUpload[n] && !mTexture[n].record(list)) return E_UNEXPECTED;
        ID3D12DescriptorHeap* heaps[]={mHeap.Get()}; list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(SkyBodyGraphicsPipeline::textureRoot,mHeap->GetGPUDescriptorHandleForHeapStart());
        mRecorded=true; return S_OK;
    }
};

inline bool sameSkyBodyGeometry(const SkyBodyGeometry& a,const SkyBodyGeometry& b)
{
    return a.kind==b.kind && !std::memcmp(a.vertices.data(),b.vertices.data(),sizeof(a.vertices)) && a.indices==b.indices;
}

class SkyBodyGeometryBuffer
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice; Com<ID3D12Resource> mVertex,mIndex; Com<ID3D12Fence> mFence;
    UINT64 mValue=0; SkyBodyGeometry mSource{}; bool mValid=false,mReserved=false,mRecorded=false; unsigned mUploads=0;
    HRESULT idle() const { if(!mFence) return S_OK; const auto completed=mFence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED; return completed>=mValue?S_OK:E_PENDING; }
public:
    unsigned uploads() const { return mUploads; }
    HRESULT retire() { const HRESULT hr=idle(); if(FAILED(hr)) return hr;
        mFence.Reset(); mReserved=mRecorded=mValid=false; return S_OK; }
    HRESULT prepare(ID3D12Device* device,const SkyBodyGeometry& geometry)
    {
        HRESULT hr=retire(); if(FAILED(hr)) return hr; if(!device || !geometry.valid()) return E_INVALIDARG;
        Com<IUnknown> identity; hr=device->QueryInterface(IID_PPV_ARGS(&identity)); if(FAILED(hr)) return hr;
        if(mDevice && identity.Get()!=mDevice.Get()) return E_INVALIDARG;
        if(!mVertex || !sameSkyBodyGeometry(geometry,mSource)) {
            auto make=[&](UINT64 bytes,Com<ID3D12Resource>& output) { D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
                D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes;
                desc.Height=desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                return device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,
                    nullptr,IID_PPV_ARGS(&output)); };
            Com<ID3D12Resource> vertex,index; hr=make(sizeof(geometry.vertices),vertex); if(FAILED(hr)) return hr;
            hr=make(sizeof(geometry.indices),index); if(FAILED(hr)) return hr;
            auto copy=[&](ID3D12Resource* resource,const void* source,std::size_t bytes) { void* mapped=nullptr; D3D12_RANGE empty={0,0};
                HRESULT result=resource->Map(0,&empty,&mapped); if(FAILED(result)) return result; std::memcpy(mapped,source,bytes);
                D3D12_RANGE written={0,bytes}; resource->Unmap(0,&written); return S_OK; };
            hr=copy(vertex.Get(),geometry.vertices.data(),sizeof(geometry.vertices)); if(FAILED(hr)) return hr;
            hr=copy(index.Get(),geometry.indices.data(),sizeof(geometry.indices)); if(FAILED(hr)) return hr;
            mVertex=std::move(vertex); mIndex=std::move(index); mSource=geometry; ++mUploads;
        }
        mDevice=std::move(identity); mValid=true; return S_OK;
    }
    HRESULT reserve(ID3D12Fence* fence,UINT64 value)
    {
        if(!mValid || !fence || !value || value==UINT64_MAX) return E_INVALIDARG; HRESULT hr=idle();
        if(FAILED(hr)) return hr; if(mReserved) return E_UNEXPECTED; Com<ID3D12Device> device; Com<IUnknown> identity;
        hr=fence->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr; hr=device.As(&identity); if(FAILED(hr)) return hr;
        if(identity.Get()!=mDevice.Get()) return E_INVALIDARG; const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED; if(completed>=value) return E_INVALIDARG;
        mFence=fence; mValue=value; mReserved=true; return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list)
    {
        if(!list) return E_INVALIDARG; if(!mValid || !mReserved || mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        D3D12_VERTEX_BUFFER_VIEW vb={mVertex->GetGPUVirtualAddress(),sizeof(mSource.vertices),sizeof(SkyVertex)};
        D3D12_INDEX_BUFFER_VIEW ib={mIndex->GetGPUVirtualAddress(),sizeof(mSource.indices),DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vb); list->IASetIndexBuffer(&ib); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        mRecorded=true; return S_OK;
    }
    HRESULT draw(ID3D12GraphicsCommandList* list) const
    {
        if(!list) return E_INVALIDARG; if(!mValid || !mReserved || !mRecorded) return E_UNEXPECTED;
        const HRESULT available=idle(); if(available!=E_PENDING) return FAILED(available)?available:E_UNEXPECTED;
        list->DrawIndexedInstanced(6,1,0,0,0); return S_OK;
    }
};
}
