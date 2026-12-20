// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <cstdint>

namespace firedodo_d3d12_texture_flow
{
inline constexpr std::uint32_t kMaxUploadsPerFrame = 64u;
inline constexpr std::uint64_t kMaxUploadBytesPerFrame = 64ull * 1024ull * 1024ull;
// Fetch workers can be waiting for cache or HTTP with no upload ready.
inline constexpr std::uint32_t kMaxOutstandingRequests = 96u;
inline constexpr std::uint32_t kPressureOutstandingRequests = 64u;

inline constexpr std::uint32_t requestLimit(bool priority, bool residencyPressure) noexcept
{
    const auto total = residencyPressure ? kPressureOutstandingRequests : kMaxOutstandingRequests;
    // Reserve one quarter of the request window for UI, raw consumers and avatars.
    return priority ? total : total - total / 4u;
}

inline constexpr std::uint64_t worldTextureBudgetLowWatermark(std::uint64_t budget) noexcept
{
    return (budget * 17u) / 20u;
}

inline constexpr bool worldTextureResidencyPressure(bool current, std::uint64_t residentBytes,
    std::uint64_t budget) noexcept
{
    return current ? residentBytes > worldTextureBudgetLowWatermark(budget) : residentBytes >= budget;
}

struct Backlog
{
    std::uint32_t pendingUploadCount = 0u;
    std::uint64_t pendingUploadBytes = 0u;
    std::uint32_t asyncCount = 0u;
    std::uint64_t asyncBytes = 0u;
    std::uint64_t asyncDropped = 0u;
    std::uint64_t asyncFullFallbacks = 0u;
};

inline bool canAdmitNewRequest(std::uint32_t outstandingRequests, bool priority,
    bool exemptWorldBacklog, std::uint32_t pendingCreates, const Backlog& backlog,
    bool residencyPressure, bool restoringWorldMip = false) noexcept
{
    if (outstandingRequests >= requestLimit(priority, residencyPressure)) return false;
    // One opted-in restore targets an existing slot. It still consumes staging capacity.
    return exemptWorldBacklog ||
        ((restoringWorldMip || pendingCreates < kMaxUploadsPerFrame) &&
         static_cast<std::uint64_t>(backlog.pendingUploadCount) + backlog.asyncCount < kMaxUploadsPerFrame &&
         backlog.pendingUploadBytes + backlog.asyncBytes < kMaxUploadBytesPerFrame);
}
}

firedodo_d3d12_texture_flow::Backlog firedodoGetD3D12TextureBacklog() noexcept;
bool firedodoIsD3D12WorldTextureUnderPressure() noexcept;
// These two accessors read main-thread-owned texture-create state.
std::uint32_t firedodoGetD3D12TextureCreateJobCount() noexcept;
std::uint64_t firedodoGetD3D12TextureAdmissionDeferred() noexcept;

bool firedodoRememberD3D12FastCachePreview(std::uint64_t textureKey, std::uint32_t width,
    std::uint32_t height, std::uint32_t components, const std::uint8_t* pixels,
    std::size_t byteCount) noexcept;
bool firedodoStageD3D12FastCachePreview(std::uint64_t textureKey, std::uint32_t& outSlot) noexcept;
