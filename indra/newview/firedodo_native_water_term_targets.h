// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_targets.h"
#include <array>

namespace firedodo_native
{
// Owned by WaterRenderer, prepared only after its command context is idle.
// All five extra planes share that context's submission/retirement lifetime.
class WaterTermTargets
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    std::array<Com<ID3D12Resource>,5> mPlanes;
    Com<ID3D12DescriptorHeap> mRtv;
    UINT mStride=0;
    unsigned mWidth=0,mHeight=0;
public:
    static constexpr unsigned planeCount=5,targetCount=3+planeCount;
    ID3D12Resource* resource(unsigned index) const { return index<planeCount?mPlanes[index].Get():nullptr; }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(unsigned index) const
    {
        if(!mRtv || index>=targetCount) return {};
        auto handle=mRtv->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=index*mStride; return handle;
    }
    HRESULT prepare(ID3D12Device* device,const TerrainTargetSet& main,
        unsigned width,unsigned height,bool& fresh)
    {
        fresh=false;
        if(!device || !width || !height || width>4096 || height>4096 || main.planes()!=4)
            return E_INVALIDARG;
        if(width!=mWidth || height!=mHeight)
        {
            std::array<Com<ID3D12Resource>,planeCount> planes; Com<ID3D12DescriptorHeap> rtvHeap;
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc={}; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            heapDesc.NumDescriptors=targetCount;
            HRESULT hr=device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtvHeap));
            if(FAILED(hr)) return hr;
            D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=width; desc.Height=height; desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            for(auto& plane:planes) {
                hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&plane));
                if(FAILED(hr)) return hr;
            }
            mPlanes=std::move(planes); mRtv=std::move(rtvHeap);
            mWidth=width; mHeight=height;
            mStride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            fresh=true;
        }
        for(unsigned index=0;index<3;++index) {
            device->CopyDescriptorsSimple(1,rtv(index),main.rtv(index),D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        for(unsigned index=0;index<planeCount;++index) {
            device->CreateRenderTargetView(mPlanes[index].Get(),nullptr,rtv(index+3));
        }
        return S_OK;
    }
};
}
