// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_picture_cache.h
 * @brief The one cache for pictures, as the viewer's old texture cache sees it.
 *
 * A picture is kept as it was downloaded (JPEG 2000), as it was made ready for the graphics card, or both. The second is
 * twice as large but needs no decoding. When the cache is full, the first to go is a download that is there ready-made
 * too. The files are looked after by firedodo_d3d12_bcn_disk_cache.cpp, and LLTextureCache hands everything on to it.
 */

#pragma once

#include "lluuid.h"
#include "stdtypes.h"
#include "wildfire_texture_previews.h"

namespace wildfire_picture_cache
{
    // Off, the viewer's old texture cache is used next to this one. Decided at the start, by the main thread.
    bool isTheOnlyOne() noexcept;

    // Main thread. Files may be asked for from here on. Next to another viewer it does not write to the previews.
    void open(bool nextToAnotherViewer) noexcept;
    // Main thread. Everything goes. What is asked for before the next open() is not there.
    void throwOutEverything() noexcept;

    struct Download
    {
        U8* data = nullptr; // for ll_aligned_free_16()
        S32 bytes = 0;
        S32 pictureBytes = 0; // of the whole picture. More than there is here if it has not all been downloaded
    };
    // Any thread that may wait for the disk. Up to so many bytes from the offset on, or nothing.
    Download read(const LLUUID& id, S32 offset, S32 bytes) noexcept;
    // Width and height are those that this much data gives.
    bool write(const LLUUID& id, S32 width, S32 height, const U8* data, S32 bytes, S32 pictureBytes) noexcept;
    WildfireTexturePreviews& previews() noexcept;
    // All there is of one picture.
    void forget(const LLUUID& id) noexcept;

    struct Usage
    {
        U64 bytes = 0u;
        U64 mostBytes = 0u;
        U32 files = 0u;
    };
    Usage usage() noexcept;
}
