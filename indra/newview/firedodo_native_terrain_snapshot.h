// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_pipeline.h"

#include <array>
#include <utility>
#include <wrl/client.h>

namespace firedodo_native
{
// Deep-owned copy of one completed terrain G-buffer generation.  The first
// config.targets() planes are diffuse/specular/normal/(optional emissive); the
// final plane is the exact R32_TYPELESS/D32 depth texture.  Sources must be in
// COPY_SOURCE when record() is called.  Every owned plane ends in COPY_SOURCE.
// Recording does not prove GPU completion: the producer's submission ticket or
// fence remains authoritative and this owner must not be consumed before it
// retires.
class TerrainOutputSnapshot
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    static constexpr unsigned capacity=5;
    std::array<Com<ID3D12Resource>,capacity> mResources;
    std::array<D3D12_RESOURCE_DESC,capacity> mDescriptions{};
    std::array<ID3D12Resource*,capacity> mSources{};
    Com<IUnknown> mDevice;
    TerrainPipelineConfig mConfig;
    unsigned mWidth=0,mHeight=0,mCount=0;
    bool mRecorded=false;

    static bool same(const D3D12_RESOURCE_DESC& a,const D3D12_RESOURCE_DESC& b)
    {
        return a.Dimension==b.Dimension && a.Alignment==b.Alignment && a.Width==b.Width
            && a.Height==b.Height && a.DepthOrArraySize==b.DepthOrArraySize
            && a.MipLevels==b.MipLevels && a.Format==b.Format
            && a.SampleDesc.Count==b.SampleDesc.Count
            && a.SampleDesc.Quality==b.SampleDesc.Quality && a.Layout==b.Layout
            && a.Flags==b.Flags;
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    TerrainOutputSnapshot()=default;
    TerrainOutputSnapshot(const TerrainOutputSnapshot&)=delete;
    TerrainOutputSnapshot& operator=(const TerrainOutputSnapshot&)=delete;
    TerrainOutputSnapshot(TerrainOutputSnapshot&& other) noexcept { *this=std::move(other); }
    TerrainOutputSnapshot& operator=(TerrainOutputSnapshot&& other) noexcept
    {
        if(this==&other) return *this;
        mResources=std::move(other.mResources); mDescriptions=other.mDescriptions;
        mSources=other.mSources; mDevice=std::move(other.mDevice); mConfig=other.mConfig;
        mWidth=other.mWidth; mHeight=other.mHeight; mCount=other.mCount;
        mRecorded=other.mRecorded;
        other.mDescriptions={}; other.mSources={}; other.mConfig={};
        other.mWidth=other.mHeight=other.mCount=0; other.mRecorded=false;
        return *this;
    }

    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        ID3D12Resource* const* sources,unsigned count)
    {
        if(mCount) return E_UNEXPECTED;
        if(!device || !config.valid() || !sources || count!=config.targets()+1
            || count>capacity) return E_INVALIDARG;
        TerrainOutputSnapshot candidate; candidate.mConfig=config;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate.mDevice));
        if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        for(unsigned index=0;index<count;++index)
        {
            if(!sources[index]) return E_INVALIDARG;
            for(unsigned prior=0;prior<index;++prior)
                if(sources[prior]==sources[index]) return E_INVALIDARG;
            Com<ID3D12Device> sourceDevice; Com<IUnknown> identity;
            hr=sources[index]->GetDevice(IID_PPV_ARGS(&sourceDevice)); if(FAILED(hr)) return hr;
            hr=sourceDevice.As(&identity);
            if(FAILED(hr) || identity.Get()!=candidate.mDevice.Get()) return E_INVALIDARG;
            const auto desc=sources[index]->GetDesc(); const bool depth=index==config.targets();
            const auto expected=depth?DXGI_FORMAT_R32_TYPELESS:config.format(index);
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || !desc.Width || !desc.Height
                || desc.Width>4096 || desc.Height>4096 || desc.DepthOrArraySize!=1
                || desc.MipLevels!=1 || desc.SampleDesc.Count!=1 || desc.Format!=expected
                || (depth?!(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL):
                    !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))) return E_INVALIDARG;
            if(!index) { candidate.mWidth=static_cast<unsigned>(desc.Width); candidate.mHeight=desc.Height; }
            else if(desc.Width!=candidate.mWidth || desc.Height!=candidate.mHeight) return E_INVALIDARG;
            D3D12_CLEAR_VALUE clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1.f;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_COPY_DEST,
                depth?&clear:nullptr,IID_PPV_ARGS(&candidate.mResources[index]));
            if(FAILED(hr)) return hr;
            candidate.mDescriptions[index]=desc; candidate.mSources[index]=sources[index];
        }
        candidate.mCount=count; *this=std::move(candidate); return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* const* sources,unsigned count)
    {
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !sources || !mCount
            || count!=mCount || mRecorded) return E_INVALIDARG;
        for(unsigned index=0;index<count;++index)
            if(!sources[index] || sources[index]!=mSources[index]
                || !same(sources[index]->GetDesc(),mDescriptions[index])) return E_INVALIDARG;
        const unsigned depth=mConfig.targets();
        transition(list,mResources[depth].Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_COPY_DEST);
        for(unsigned index=0;index<count;++index)
        {
            list->CopyResource(mResources[index].Get(),sources[index]);
            transition(list,mResources[index].Get(),D3D12_RESOURCE_STATE_COPY_DEST,
                D3D12_RESOURCE_STATE_COPY_SOURCE);
        }
        mSources={}; mRecorded=true; return S_OK;
    }

    bool ready() const { return mRecorded; }
    unsigned count() const { return mCount; }
    unsigned width() const { return mWidth; }
    unsigned height() const { return mHeight; }
    const TerrainPipelineConfig& config() const { return mConfig; }
    ID3D12Resource* resource(unsigned index) const
        { return mRecorded && index<mCount?mResources[index].Get():nullptr; }
    ID3D12Resource* depth() const { return resource(mConfig.targets()); }
};
}
