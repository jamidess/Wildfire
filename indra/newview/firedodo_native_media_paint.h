// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "stdtypes.h"
#include <vector>

class LLImageGL;
class LLViewerMediaTexture;

namespace firedodo_native_media
{
    struct OpaqueBgra8Paint
    {
        const U8* pixels;
        S32 sourceWidth;
        S32 sourceHeight;
        S32 x;
        S32 y;
        S32 width;
        S32 height;
    };

    enum class StagedPaint
    {
        Unsupported,
        FullImage,
        SubImage
    };

    StagedPaint stagePaint(const LLImageGL& backing, const OpaqueBgra8Paint& paint) noexcept;

    struct WorldBackingRead
    {
        U32 alias = 0u;
        U32 width = 0u;
        U32 height = 0u;
        U64 revision = 0u;
    };

    struct ResidentWorldPaintRead
    {
        U32 alias = 0u;
        U64 bindingSerial = 0u;
        U64 revision = 0u;
    };

    bool copyWorldBacking(const LLImageGL& backing, WorldBackingRead& read, std::vector<U8>& rgba) noexcept;
    void bindWorldBacking(const LLImageGL& backing, const WorldBackingRead& read, U64 key, U32 srvSlot) noexcept;
    ResidentWorldPaintRead readResidentWorldPaint(const LLImageGL& backing, U64 key) noexcept;
    void queueResidentWorldPaint(const LLImageGL& backing, U64 key, const ResidentWorldPaintRead& previous) noexcept;

    struct ResidentBc1Proof
    {
        U64 key = 0u;
        U64 generation = 0u;
        U64 sourceRevision = 0u;
        U64 queuedRevision = 0u;
        U64 submittedRevision = 0u;
        U64 submittedFence = 0u;
        U64 completedFence = 0u;
        U32 slot = 0u;
    };

    bool queryResidentBc1ForTest(const LLImageGL& backing, ResidentBc1Proof& result) noexcept;

    struct PaintProbe
    {
        const LLViewerMediaTexture* target = nullptr;
        bool forceLegacy = false;
        U32 nativeFullImages = 0;
        U32 nativeSubImages = 0;
        U32 legacyInPlace = 0;
        U32 legacyCreates = 0;
        U32 rawWrappers = 0;
    };

    PaintProbe* exchangePaintProbeForTest(PaintProbe* probe) noexcept;

    struct CachedBackingProbe
    {
        U64 revision = 0;
        U64 overwriteRevision = 0;
        U32 cpuBytes = 0;
        U32 pendingRects = 0;
        S32 addressMode = 0;
        S32 filterOption = 0;
        bool dirty = false;
        bool allowCpuDrop = false;
        bool gpuResident = false;
    };

    bool queryCachedBackingForTest(const LLImageGL& backing, CachedBackingProbe& result) noexcept;
}
