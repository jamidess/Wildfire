// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow_mask.h"
#include "firedodo_native_sky_sampler.h"

#include <d3d12.h>
#include <wrl/client.h>

namespace firedodo_native
{
struct DirectionalShadowMaskUpload
{
    Microsoft::WRL::ComPtr<ID3D12Resource> texture,staging;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv={};
    D3D12_SAMPLER_DESC sampler={};
    HRESULT create(ID3D12Device* device,const DirectionalShadowMaskImage& source)
    {
        *this={}; if(!device || source.validate()!=SkyTextureCheck::Ready) return E_INVALIDARG;
        DirectionalShadowMaskUpload candidate;
        const auto format=source.format==DirectionalShadowMaskFormat::R8?DXGI_FORMAT_R8_UNORM:
            source.format==DirectionalShadowMaskFormat::R32Float?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=source.mips[0].width; desc.Height=source.mips[0].height;
        desc.DepthOrArraySize=1; desc.MipLevels=static_cast<UINT16>(source.mips.size());
        desc.Format=format; desc.SampleDesc.Count=1;
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,
            nullptr,IID_PPV_ARGS(&candidate.texture)); if(FAILED(hr)) return hr;
        candidate.footprints.resize(source.mips.size()); UINT64 bytes=0;
        device->GetCopyableFootprints(&desc,0,desc.MipLevels,0,candidate.footprints.data(),nullptr,nullptr,&bytes);
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=bytes; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,IID_PPV_ARGS(&candidate.staging)); if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE noRead={0,0};
        hr=candidate.staging->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        for(std::size_t level=0;level<source.mips.size();++level)
        {
            const auto& mip=source.mips[level]; const auto& footprint=candidate.footprints[level];
            const auto rowBytes=std::size_t(mip.width)*source.bytesPerPixel();
            for(unsigned row=0;row<mip.height;++row)
                std::memcpy(static_cast<std::uint8_t*>(mapped)+footprint.Offset+std::size_t(row)*footprint.Footprint.RowPitch,
                    mip.bytes.data()+std::size_t(row)*rowBytes,rowBytes);
        }
        candidate.staging->Unmap(0,nullptr);
        candidate.srv.Format=format; candidate.srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        candidate.srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        candidate.srv.Texture2D.MipLevels=desc.MipLevels;
        candidate.sampler.Filter=skyTextureNativeFilter(source.filter);
        const auto address=[](SkyTextureWrap wrap) { return wrap==SkyTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
            wrap==SkyTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP; };
        candidate.sampler.AddressU=address(source.u); candidate.sampler.AddressV=address(source.v);
        candidate.sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        candidate.sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; candidate.sampler.MaxAnisotropy=1;
        candidate.sampler.MaxLOD=skyTextureNativeMaxLOD(source.filter,source.mips.size());
        *this=std::move(candidate); return S_OK;
    }
    bool record(ID3D12GraphicsCommandList* list) const
    {
        if(!list || !texture || !staging || footprints.empty()) return false;
        for(UINT level=0;level<footprints.size();++level)
        {
            D3D12_TEXTURE_COPY_LOCATION from={},to={}; from.pResource=staging.Get();
            from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint=footprints[level];
            to.pResource=texture.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; to.SubresourceIndex=level;
            list->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        }
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={texture.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COPY_DEST,
            static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)};
        list->ResourceBarrier(1,&barrier); return true;
    }
};
}
