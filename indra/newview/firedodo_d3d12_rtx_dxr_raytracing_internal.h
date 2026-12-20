// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rtx_dxr_raytracing_internal.h
 * @brief DXR BLAS/TLAS/compaction/bindless acceleration cache interfaces and RT bridge helpers (M5).
 */

#pragma once

#include "firedodo_d3d12_rtx_shared_internal.h"

namespace firedodo_d3d12_rtx
{
    bool hasAnyDxrAccelerationCaches() noexcept;
    UINT64 estimateLiveDxrAccelerationCacheBytes() noexcept;
    UINT64 dxrQueryAdditionalBlasBytes() noexcept;

    void retireAllDxrAccelerationCachesFenceSafe(
        void* devicePtr,
        void* queuePtr,
        void* mainFencePtr,
        void* mainFenceEvent,
        U64& mainFenceValue,
        void* presentFencePtr,
        void* presentFenceEvent,
        U64& presentFenceValue,
        U64 presentCount) noexcept;

    void releaseDxrBindlessResourcesAssumedDrained(bool releasePipeline) noexcept;
} // namespace firedodo_d3d12_rtx
