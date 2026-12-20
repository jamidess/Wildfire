// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"

#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstring>

namespace firedodo_native
{
// Exact single-mip float upload used by the bounded water scene-input gate.
// The caller owns submission and retains staging until its fence retires.
struct WaterFloatTextureUpload
{
    Microsoft::WRL::ComPtr<ID3D12Resource> texture,staging;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};

    HRESULT create(ID3D12Device* device,std::uint32_t width,std::uint32_t height,
        const std::vector<float>& values,std::uint32_t components)
    {
        *this={};
        if(!device || !width || !height || (components!=1 && components!=4) ||
           values.size()!=std::size_t(width)*height*components) return E_INVALIDARG;
        WaterFloatTextureUpload candidate;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=width; desc.Height=height; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.Format=components==4?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R32_FLOAT;
        desc.SampleDesc.Count=1;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&candidate.texture));
        if(FAILED(hr)) return hr;
        UINT64 bytes=0;
        device->GetCopyableFootprints(&desc,0,1,0,&candidate.footprint,nullptr,nullptr,&bytes);
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=bytes; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&candidate.staging));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE empty={0,0};
        hr=candidate.staging->Map(0,&empty,&mapped); if(FAILED(hr)) return hr;
        const std::size_t row=std::size_t(width)*components*sizeof(float);
        const auto* source=reinterpret_cast<const std::uint8_t*>(values.data());
        auto* destination=static_cast<std::uint8_t*>(mapped)+candidate.footprint.Offset;
        for(std::uint32_t y=0;y<height;++y)
            std::memcpy(destination+std::size_t(y)*candidate.footprint.Footprint.RowPitch,
                source+std::size_t(y)*row,row);
        candidate.staging->Unmap(0,nullptr);
        candidate.srv.Format=desc.Format;
        candidate.srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        candidate.srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        candidate.srv.Texture2D.MipLevels=1;
        *this=std::move(candidate); return S_OK;
    }

    bool ready() const { return texture && staging && footprint.Footprint.Width; }
    bool record(ID3D12GraphicsCommandList* list) const
    {
        if(!list || !ready()) return false;
        D3D12_TEXTURE_COPY_LOCATION source={},destination={};
        source.pResource=staging.Get(); source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint=footprint;
        destination.pResource=texture.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        list->CopyTextureRegion(&destination,0,0,0,&source,nullptr);
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={texture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
        list->ResourceBarrier(1,&barrier); return true;
    }
};
}
