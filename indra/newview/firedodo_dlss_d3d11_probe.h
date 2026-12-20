// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <d3d11.h>

namespace firedodo_dlss
{
// Read only after WGL unlock. Both supported formats occupy four bytes/texel.
// Compare raw bits with GL readback to avoid introducing half-float conversion.
inline HRESULT readD3D11Probe(ID3D11Texture2D* source,
    std::array<std::uint32_t,15>& pixels, std::array<std::uint32_t,15>& flipped)
{
    if (!source) return E_INVALIDARG;
    D3D11_TEXTURE2D_DESC desc{}; source->GetDesc(&desc);
    if ((desc.Format!=DXGI_FORMAT_R32_FLOAT && desc.Format!=DXGI_FORMAT_R16G16_FLOAT)
        || desc.Width<6 || desc.Height<4 || desc.MipLevels!=1 || desc.ArraySize!=1
        || desc.SampleDesc.Count!=1) return E_INVALIDARG;
    struct Resources
    {
        ID3D11Device* device=nullptr;
        ID3D11DeviceContext* context=nullptr;
        ID3D11Texture2D* staging=nullptr;
        ~Resources() { if(staging) staging->Release(); if(context) context->Release(); if(device) device->Release(); }
    } r;
    source->GetDevice(&r.device); r.device->GetImmediateContext(&r.context);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.MiscFlags=0;
    HRESULT hr=r.device->CreateTexture2D(&desc,nullptr,&r.staging);
    if(FAILED(hr)) return hr;
    r.context->CopyResource(r.staging,source);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr=r.context->Map(r.staging,0,D3D11_MAP_READ,0,&mapped);
    if(FAILED(hr)) return hr;
    unsigned index=0;
    for(unsigned gy=1;gy<=3;++gy) for(unsigned gx=1;gx<=5;++gx,++index)
    {
        const unsigned x=desc.Width*gx/6,y=desc.Height*gy/4;
        const auto* base=static_cast<const unsigned char*>(mapped.pData);
        std::memcpy(&pixels[index],base+size_t(y)*mapped.RowPitch+x*4,4);
        std::memcpy(&flipped[index],base+size_t(desc.Height-1-y)*mapped.RowPitch+x*4,4);
    }
    r.context->Unmap(r.staging,0);
    return S_OK;
}
}
