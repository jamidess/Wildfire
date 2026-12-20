// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <utility>

namespace firedodo_native
{
// Owned copy of completed cloud color planes for a later D3D12 consumer.
// Record on the cloud renderer's command list before scheduler submission.
// Sources must already be COPY_SOURCE. Destinations end in COPY_SOURCE and may
// outlive the renderer ticket, but completion is still proved by that ticket.
// This owner deliberately excludes depth/stencil, presentation and barriers
// for any later consumer state.
class CloudOutputSnapshot
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    std::array<Com<ID3D12Resource>,4> mResources;
    std::array<D3D12_RESOURCE_DESC,4> mDescriptions{};
    std::array<ID3D12Resource*,4> mSources{}; // non-owning until immediate record()
    Com<IUnknown> mDevice;
    unsigned mCount=0;
    bool mRecorded=false;

    static bool same(const D3D12_RESOURCE_DESC& a,const D3D12_RESOURCE_DESC& b)
    {
        return a.Dimension==b.Dimension && a.Alignment==b.Alignment && a.Width==b.Width &&
            a.Height==b.Height && a.DepthOrArraySize==b.DepthOrArraySize && a.MipLevels==b.MipLevels &&
            a.Format==b.Format && a.SampleDesc.Count==b.SampleDesc.Count &&
            a.SampleDesc.Quality==b.SampleDesc.Quality && a.Layout==b.Layout && a.Flags==b.Flags;
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&barrier);
    }
public:
    CloudOutputSnapshot()=default;
    CloudOutputSnapshot(const CloudOutputSnapshot&)=delete;
    CloudOutputSnapshot& operator=(const CloudOutputSnapshot&)=delete;
    CloudOutputSnapshot(CloudOutputSnapshot&& other) noexcept
    {
        *this=std::move(other);
    }
    CloudOutputSnapshot& operator=(CloudOutputSnapshot&& other) noexcept
    {
        if(this==&other) return *this;
        mResources=std::move(other.mResources);
        mDescriptions=other.mDescriptions;
        mSources=other.mSources;
        mDevice=std::move(other.mDevice);
        mCount=other.mCount;
        mRecorded=other.mRecorded;
        other.mDescriptions={};
        other.mSources={};
        other.mCount=0;
        other.mRecorded=false;
        return *this;
    }

    HRESULT create(ID3D12Device* device,ID3D12Resource* const* sources,unsigned count)
    {
        if(mCount) return E_UNEXPECTED;
        if(!device || !sources || !count || count>mResources.size()) return E_INVALIDARG;
        CloudOutputSnapshot candidate;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate.mDevice)); if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        for(unsigned n=0;n<count;++n)
        {
            if(!sources[n]) return E_INVALIDARG;
            for(unsigned prior=0;prior<n;++prior) if(sources[prior]==sources[n]) return E_INVALIDARG;
            Com<ID3D12Device> sourceDevice; Com<IUnknown> identity;
            hr=sources[n]->GetDevice(IID_PPV_ARGS(&sourceDevice)); if(FAILED(hr)) return hr;
            hr=sourceDevice.As(&identity); if(FAILED(hr) || identity.Get()!=candidate.mDevice.Get()) return E_INVALIDARG;
            const auto desc=sources[n]->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || !desc.Width || !desc.Height ||
               desc.Width>4096 || desc.Height>4096 || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 ||
               desc.SampleDesc.Count!=1 || desc.Format==DXGI_FORMAT_UNKNOWN ||
               (desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&candidate.mResources[n]));
            if(FAILED(hr)) return hr;
            candidate.mDescriptions[n]=desc;
            candidate.mSources[n]=sources[n];
        }
        candidate.mCount=count; *this=std::move(candidate); return S_OK;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* const* sources,unsigned count)
    {
        if(!list || !sources || !mCount || count!=mCount || mRecorded) return E_INVALIDARG;
        for(unsigned n=0;n<count;++n)
            if(!sources[n] || sources[n]!=mSources[n] || !same(sources[n]->GetDesc(),mDescriptions[n])) return E_INVALIDARG;
        for(unsigned n=0;n<count;++n) {
            list->CopyResource(mResources[n].Get(),sources[n]);
            transition(list,mResources[n].Get());
        }
        mSources={};
        mRecorded=true; return S_OK;
    }
    unsigned count() const { return mCount; }
    ID3D12Resource* resource(unsigned n) const
    { return mRecorded && n<mCount?mResources[n].Get():nullptr; }
};
}
