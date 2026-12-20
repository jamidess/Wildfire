// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <d3d12.h>
#include <wrl/client.h>
#include <zlib.h>

#include <cstdint>
#include <memory>
#include <new>
#include <span>

namespace firedodo_d3d12_brdf_lut
{
    inline constexpr UINT kSize = 512u;
    inline constexpr UINT kRowBytes = kSize * 2u * sizeof(std::uint16_t);

    inline void writeSrv(ID3D12Device* device, ID3D12Resource* texture,
                         D3D12_CPU_DESCRIPTOR_HANDLE handle) noexcept
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R16G16_FLOAT;
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1u;
        device->CreateShaderResourceView(texture, &srv, handle);
    }

    inline std::span<const std::uint8_t> embeddedAsset() noexcept
    {
        const HMODULE executable = GetModuleHandleW(nullptr);
        const HRSRC resource = executable ? FindResourceW(executable, L"FIREDODO_PBR_BRDF_LUT", MAKEINTRESOURCEW(10)) : nullptr;
        const HGLOBAL loaded = resource ? LoadResource(executable, resource) : nullptr;
        const auto* bytes = loaded ? static_cast<const std::uint8_t*>(LockResource(loaded)) : nullptr;
        return bytes ? std::span(bytes, SizeofResource(executable, resource)) : std::span<const std::uint8_t>{};
    }

    inline bool decode(std::span<const std::uint8_t> compressed, std::uint16_t* destination,
                       UINT pitch) noexcept
    {
        constexpr auto kPlaneWords = kSize * kSize;
        constexpr auto kRawBytes = kSize * kRowBytes;
        if (compressed.empty() || compressed.size() > kRawBytes || !destination ||
            pitch < kRowBytes || pitch % sizeof(std::uint16_t) != 0u)
            return false;

        // Planar uint16 bit patterns store the lossless left/up residual modulo 65536.
        auto planes = std::unique_ptr<std::uint16_t[]>(new (std::nothrow) std::uint16_t[2u * kPlaneWords]);
        if (!planes) return false;
        unsigned long rawSize = kRawBytes;
        auto inputSize = static_cast<unsigned long>(compressed.size());
        if (uncompress2(reinterpret_cast<unsigned char*>(planes.get()), &rawSize,
                compressed.data(), &inputSize) != Z_OK || rawSize != kRawBytes || inputSize != compressed.size())
            return false;

        for (UINT channel = 0u; channel < 2u; ++channel)
        {
            auto* plane = planes.get() + channel * kPlaneWords;
            for (UINT y = 0u; y < kSize; ++y)
            {
                auto* row = plane + y * kSize;
                auto* output = destination + y * (pitch / sizeof(std::uint16_t));
                std::uint16_t left = 0u;
                for (UINT x = 0u; x < kSize; ++x)
                {
                    if (y != 0u) row[x] = static_cast<std::uint16_t>(row[x] + (row - kSize)[x]);
                    left = static_cast<std::uint16_t>(left + row[x]);
                    output[2u * x + channel] = left;
                }
            }
        }
        return true;
    }

    // Owned by the direct-present path. Calls are serialized by its state mutex.
    class Lut
    {
    public:
        bool needsPreparation() const noexcept { return !mAttempted; }

        bool prepare(ID3D12Device* device, std::span<const std::uint8_t> compressed) noexcept
        {
            if (mAttempted) return false;
            mAttempted = true;
            if (compressed.empty()) return false;

            D3D12_FEATURE_DATA_FORMAT_SUPPORT format{DXGI_FORMAT_R16G16_FLOAT};
            if (FAILED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &format, sizeof(format))) ||
                !(format.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE))
                return false;

            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = desc.Height = kSize;
            desc.DepthOrArraySize = desc.MipLevels = 1u;
            desc.Format = DXGI_FORMAT_R16G16_FLOAT;
            desc.SampleDesc.Count = 1u;

            UINT rows = 0u;
            UINT64 rowBytes = 0u, bytes = 0u;
            device->GetCopyableFootprints(&desc, 0u, 1u, 0u, &mFootprint, &rows, &rowBytes, &bytes);
            if (rows != kSize || rowBytes != kRowBytes || mFootprint.Offset != 0u ||
                mFootprint.Footprint.RowPitch != kRowBytes || bytes != kSize * kRowBytes)
                return false;

            Microsoft::WRL::ComPtr<ID3D12Resource> texture, upload;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture))))
                return false;

            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = bytes;
            desc.Height = 1u;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                    D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload))))
                return false;

            const D3D12_RANGE empty{};
            void* mapped = nullptr;
            if (FAILED(upload->Map(0u, &empty, &mapped))) return false;
            const bool decoded = decode(compressed, static_cast<std::uint16_t*>(mapped), mFootprint.Footprint.RowPitch);
            upload->Unmap(0u, nullptr);
            if (!decoded) return false;
            mTexture.Swap(texture);
            mUpload.Swap(upload);
            return true;
        }

        bool record(ID3D12GraphicsCommandList* commands) const noexcept
        {
            if (!mUpload || mFence != 0u) return false;
            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = mTexture.Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION src{};
            src.pResource = mUpload.Get();
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = mFootprint;
            commands->CopyTextureRegion(&dst, 0u, 0u, 0u, &src, nullptr);

            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition = {mTexture.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
            commands->ResourceBarrier(1u, &barrier);
            return true;
        }

        // Commit recording once Execute owns the resources, even if the following Signal fails.
        void submitted(UINT64 fence) noexcept { mFence = fence; }

        bool retire(UINT64 completed) noexcept
        {
            if (!mUpload || mFence == 0u || completed == UINT64_MAX || completed < mFence) return false;
            mUpload.Reset();
            return true;
        }

        ID3D12Resource* resident() const noexcept { return mUpload ? nullptr : mTexture.Get(); }

    private:
        Microsoft::WRL::ComPtr<ID3D12Resource> mTexture, mUpload;
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT mFootprint{};
        UINT64 mFence = 0u;
        bool mAttempted = false;
    };
}
