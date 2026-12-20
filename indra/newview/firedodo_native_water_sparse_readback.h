// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstring>

namespace firedodo_native
{
// Caller retains this owner until its renderer fence retires. Sources must be
// in COPY_SOURCE. Five planes * at most seventeen points, 512 bytes per slot.
class WaterSparseReadback
{
    Microsoft::WRL::ComPtr<ID3D12Resource> mBuffer;
    unsigned mCount=0;
    std::array<bool,85> mRecorded{};
public:
    HRESULT create(ID3D12Device* device,unsigned points)
    {
        if(mBuffer || !device || !points || points>17) return E_INVALIDARG;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=UINT64(points)*5*512; desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        const HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&mBuffer));
        if(SUCCEEDED(hr)) mCount=points;
        return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* source,
        unsigned point,unsigned plane,unsigned x,unsigned y)
    {
        if(!mBuffer || !list || !source || point>=mCount || plane>=5) return E_INVALIDARG;
        const auto desc=source->GetDesc();
        if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.DepthOrArraySize!=1 ||
           desc.SampleDesc.Count!=1 || desc.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT ||
           x>=desc.Width || y>=desc.Height) return E_INVALIDARG;
        const unsigned slot=point*5+plane;
        if(mRecorded[slot]) return E_UNEXPECTED;
        D3D12_TEXTURE_COPY_LOCATION from={}; from.pResource=source;
        from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION to={}; to.pResource=mBuffer.Get();
        to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint.Offset=UINT64(slot)*512;
        to.PlacedFootprint.Footprint={DXGI_FORMAT_R32G32B32A32_FLOAT,1,1,1,256};
        // Exported comparison points use GL bottom-left, texture rows use top-left.
        const unsigned row=desc.Height-1-y;
        const D3D12_BOX box={x,row,0,x+1,row+1,1};
        list->CopyTextureRegion(&to,0,0,0,&from,&box); mRecorded[slot]=true; return S_OK;
    }
    HRESULT copy(unsigned point,unsigned plane,std::array<float,4>& result) const
    {
        result={};
        if(!mBuffer || point>=mCount || plane>=5 || !mRecorded[point*5+plane]) return E_INVALIDARG;
        const SIZE_T offset=SIZE_T(point*5+plane)*512;
        const D3D12_RANGE range={offset,offset+16}; void* mapped=nullptr;
        const HRESULT hr=mBuffer->Map(0,&range,&mapped); if(FAILED(hr)) return hr;
        std::memcpy(result.data(),static_cast<const unsigned char*>(mapped)+offset,16);
        const D3D12_RANGE empty={0,0}; mBuffer->Unmap(0,&empty); return S_OK;
    }
};
}
