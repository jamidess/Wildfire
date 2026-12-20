// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_login_media.h"
#include "firedodo_native_cloud_readback.h"
#include "firedodo_native_sky_upload.h"

namespace firedodo_d3d12_login_media
{
    // The command slot retains the upload and readback resources until its fence retires.
    struct ProbeFrame
    {
        struct Point
        {
            unsigned x, y;
            std::array<std::uint8_t, 4> rgba;
        };

        firedodo_native::SkyTextureUpload upload;
        firedodo_native::CloudReadback readback;
        std::array<Point, 4> points{};
        std::uint64_t revision = 0u;
        unsigned width = 0u, height = 0u;
        bool recorded = false;
        bool verifying = false;

        HRESULT prepare(ID3D12Device* device, const firedodo_native::SkyTextureSnapshot& source, bool verify = true)
        {
            if (upload.texture || source.format != firedodo_native::SkyTextureFormat::LinearRGBA8 ||
                source.mips.size() != 1u || source.validate() != firedodo_native::SkyTextureCheck::Ready)
                return E_INVALIDARG;

            const auto& mip = source.mips.front();
            if (mip.width > kMaxDimension || mip.height > kMaxDimension) return E_INVALIDARG;
            ProbeFrame frame;
            HRESULT hr = frame.upload.create(device, source);
            if (FAILED(hr)) return hr;
            frame.revision = source.revision;
            frame.width = mip.width;
            frame.height = mip.height;
            frame.verifying = verify;
            if (verify)
            {
                hr = frame.readback.create(device, frame.upload.texture.Get(), mip.width, mip.height, kMaxDimension);
                if (FAILED(hr)) return hr;
                const unsigned left = frame.width / 4u, right = frame.width - 1u - left;
                const unsigned top = frame.height / 4u, bottom = frame.height - 1u - top;
                frame.points = {{{left, top, {}}, {right, top, {}}, {left, bottom, {}}, {right, bottom, {}}}};
                for (auto& point : frame.points)
                    std::copy_n(mip.bytes.data() + (std::size_t(point.y) * frame.width + point.x) * 4u, 4u, point.rgba.begin());
            }
            *this = std::move(frame);
            return S_OK;
        }

        HRESULT record(ID3D12GraphicsCommandList* list)
        {
            if (recorded) return E_UNEXPECTED;
            if (!verifying)
            {
                recorded = upload.record(list);
                return recorded ? S_OK : E_INVALIDARG;
            }
            D3D12_RESOURCE_BARRIER barrier{};
            if (!upload.recordCopyOnly(list, barrier)) return E_INVALIDARG;
            const auto shaderRead = barrier.Transition.StateAfter;
            barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            list->ResourceBarrier(1u, &barrier);
            const HRESULT hr = readback.record(list, upload.texture.Get());
            barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            barrier.Transition.StateAfter = shaderRead;
            list->ResourceBarrier(1u, &barrier);
            recorded = SUCCEEDED(hr);
            return hr;
        }

        HRESULT inspect(std::size_t& mismatches, std::uint64_t& sampleSignature) const
        {
            mismatches = 0u;
            sampleSignature = 0u;
            if (!recorded || !verifying) return E_UNEXPECTED;
            std::uint64_t signature = 14695981039346656037ull;
            for (const auto& point : points)
            {
                std::array<float, 4> pixel{};
                const HRESULT hr = readback.copyRgbaPixel(point.x, point.y, pixel);
                if (FAILED(hr)) return hr;
                for (std::size_t channel = 0u; channel < pixel.size(); ++channel)
                {
                    const auto value = static_cast<std::uint8_t>(std::lround(pixel[channel] * 255.f));
                    if (value != point.rgba[channel]) ++mismatches;
                    signature = (signature ^ value) * 1099511628211ull;
                }
            }
            sampleSignature = signature;
            return S_OK;
        }
    };
}
