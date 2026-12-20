// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_debug_text_atlas.h"
#include "firedodo_native_sky_upload.h"
#include <new>

namespace firedodo_d3d12_debug_text
{
    // A frame owns both the destinations and the staging buffers until retirement.
    struct AtlasUploads
    {
        std::array<firedodo_native::SkyTextureUpload, kMaxAtlasPages> pages;
        std::size_t pageCount = 0u;

        bool prepare(ID3D12Device* device, std::span<const firedodo_native::SkyTextureSnapshot> source) noexcept
        {
            if (!device || source.empty() || source.size() > pages.size()) return false;

            AtlasUploads candidate;
            try
            {
                for (const auto& page : source)
                {
                    if (page.format != firedodo_native::SkyTextureFormat::LinearRGBA8 || page.mips.size() != 1u ||
                        page.mips.front().width > kMaxAtlasDimension || page.mips.front().height > kMaxAtlasDimension)
                    {
                        return false;
                    }
                    if (FAILED(candidate.pages[candidate.pageCount].create(device, page))) return false;
                    ++candidate.pageCount;
                }
            }
            catch (const std::bad_alloc&)
            {
                return false;
            }
            *this = std::move(candidate);
            return true;
        }

        bool record(ID3D12GraphicsCommandList* list) const
        {
            if (!list || pageCount == 0u || pageCount > pages.size()) return false;
            for (std::size_t index = 0u; index < pageCount; ++index)
            {
                const auto& page = pages[index];
                if (!page.texture || !page.staging || page.footprints.empty()) return false;
            }
            for (std::size_t index = 0u; index < pageCount; ++index)
            {
                pages[index].record(list);
            }
            return true;
        }
    };
}
