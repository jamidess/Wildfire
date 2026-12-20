// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_scene.h"

#include <array>
#include <wrl/client.h>

namespace firedodo_native
{
// Immutable private-scene G-buffer generation seeded by one certified terrain
// frame.  It copies all deferred planes and depth into scene-owned resources,
// then exposes deferred SRVs, including optional emissive, for native lighting. It performs
// no lighting, resolve, composition, presentation or OpenGL replacement.
class TerrainDeferredSceneFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    // Preserve depth at index 3 for existing consumers; optional emissive is 4.
    std::array<Com<ID3D12Resource>,5> mResources;
    Com<ID3D12DescriptorHeap> mSrv;
    Com<IUnknown> mDevice;
    Frame mFrame;
    Extent mExtent;
    std::uint32_t mCoverage=0;
    UINT mStride=0;
    bool mRecorded=false;

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    TerrainDeferredSceneFrame()=default;
    TerrainDeferredSceneFrame(const TerrainDeferredSceneFrame&)=delete;
    TerrainDeferredSceneFrame& operator=(const TerrainDeferredSceneFrame&)=delete;
    TerrainDeferredSceneFrame(TerrainDeferredSceneFrame&&)=default;
    TerrainDeferredSceneFrame& operator=(TerrainDeferredSceneFrame&&)=default;

    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const TerrainSceneInput& input)
    {
        if(mSrv || mRecorded) return E_UNEXPECTED;
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !input.valid())
            return E_INVALIDARG;
        Com<IUnknown> identity; HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        ID3D12Resource* sources[]={input.diffuse(),input.specular(),input.normal(),input.depth(),input.emissive()};
        const unsigned count=input.emissive()?5u:4u;
        for(unsigned index=0;index<count;++index)
        {
            auto* source=sources[index];
            if(!source) return E_INVALIDARG;
            Com<ID3D12Device> sourceDevice; Com<IUnknown> sourceIdentity;
            hr=source->GetDevice(IID_PPV_ARGS(&sourceDevice)); if(FAILED(hr)) return hr;
            hr=sourceDevice.As(&sourceIdentity);
            if(FAILED(hr) || sourceIdentity.Get()!=identity.Get()) return E_INVALIDARG;
        }
        std::array<Com<ID3D12Resource>,5> resources;
        Com<ID3D12DescriptorHeap> srv;
        D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        heapDesc.NumDescriptors=5; heapDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&srv)); if(FAILED(hr)) return hr;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        for(unsigned index=0;index<count;++index)
        {
            const bool depth=index==3; const auto desc=sources[index]->GetDesc();
            D3D12_CLEAR_VALUE clear={}; clear.Format=DXGI_FORMAT_D32_FLOAT; clear.DepthStencil.Depth=1.f;
            hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                depth?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_COPY_DEST,
                depth?&clear:nullptr,IID_PPV_ARGS(&resources[index]));
            if(FAILED(hr)) return hr;
        }
        const UINT stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto handle=srv->GetCPUDescriptorHandleForHeapStart();
        for(unsigned index=0;index<5;++index)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC view={};
            view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Format=index==3?DXGI_FORMAT_R32_FLOAT:
                (sources[index]?sources[index]->GetDesc().Format:DXGI_FORMAT_R16G16B16A16_FLOAT);
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(resources[index].Get(),&view,handle); handle.ptr+=stride;
        }
        transition(list,resources[3].Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_COPY_DEST);
        constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        for(unsigned index=0;index<count;++index)
        {
            list->CopyResource(resources[index].Get(),sources[index]);
            transition(list,resources[index].Get(),D3D12_RESOURCE_STATE_COPY_DEST,shaderRead);
        }
        mResources=std::move(resources); mSrv=std::move(srv); mDevice=std::move(identity);
        mFrame=input.frame(); mExtent=input.extent(); mCoverage=input.coverage();
        mStride=stride; mRecorded=true; return S_OK;
    }

    bool valid() const { return mRecorded && mSrv && mFrame.valid() && mExtent.valid(); }
    const Frame& frame() const { return mFrame; }
    Extent extent() const { return mExtent; }
    std::uint32_t coverage() const { return valid()?mCoverage:0; }
    ID3D12DescriptorHeap* srvHeap() const { return valid()?mSrv.Get():nullptr; }
    D3D12_GPU_DESCRIPTOR_HANDLE srv(unsigned index) const
    {
        if(!valid() || index>=5) return {};
        auto handle=mSrv->GetGPUDescriptorHandleForHeapStart(); handle.ptr+=UINT64(index)*mStride;
        return handle;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE cpuSrv(unsigned index) const
    {
        if(!valid() || index>=5) return {};
        auto handle=mSrv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=SIZE_T(index)*mStride;
        return handle;
    }
    ID3D12Resource* resource(unsigned index) const
        { return valid() && index<5?mResources[index].Get():nullptr; }
    ID3D12Resource* depth() const { return resource(3); }
    ID3D12Resource* emissive() const { return resource(4); }
};
}
