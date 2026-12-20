// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d12.h>
#include <vector>
#include <cstdint>
#include <cstring>

namespace firedodo_texture
{
struct Level
{
    UINT width = 0, height = 0;
    std::vector<uint8_t> rgba;
    bool operator==(const Level& other) const
    { return width == other.width && height == other.height && rgba == other.rgba; }
};

// No mip generation here: preserve the exact resident GL images, including
// driver-generated mip filtering and decompression of compressed normal maps.
inline HRESULT uploadMipChain(ID3D12Device* device, const std::vector<Level>& levels,
    ID3D12Resource** texture, ID3D12Resource** upload,
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT>& footprints)
{
    if (levels.empty() || levels.size() > 13) return E_INVALIDARG;
    UINT w = levels[0].width, h = levels[0].height;
    if (!w || !h || w > 4096 || h > 4096) return E_INVALIDARG;
    for (const auto& level : levels)
    {
        if (level.width != w || level.height != h || level.rgba.size() != size_t(w) * h * 4)
            return E_INVALIDARG;
        w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
    }
    D3D12_RESOURCE_DESC desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = levels[0].width; desc.Height = levels[0].height;
    desc.DepthOrArraySize = 1; desc.MipLevels = static_cast<UINT16>(levels.size());
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
    D3D12_HEAP_PROPERTIES heap = {}; heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(texture));
    if (FAILED(hr)) return hr;
    footprints.resize(levels.size());
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&desc, 0, static_cast<UINT>(levels.size()), 0,
        footprints.data(), nullptr, nullptr, &bytes);
    desc = {};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width = bytes;
    desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count = 1; desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(upload));
    if (FAILED(hr)) return hr;
    void* data = nullptr;
    hr = (*upload)->Map(0, nullptr, &data);
    if (FAILED(hr)) return hr;
    for (size_t mip = 0; mip < levels.size(); ++mip)
        for (UINT y = 0; y < levels[mip].height; ++y)
            memcpy(static_cast<uint8_t*>(data) + footprints[mip].Offset + size_t(y) * footprints[mip].Footprint.RowPitch,
                levels[mip].rgba.data() + size_t(y) * levels[mip].width * 4, size_t(levels[mip].width) * 4);
    (*upload)->Unmap(0, nullptr);
    return S_OK;
}
}
