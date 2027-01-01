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

// Making room stops at 92 % of the budget (firedodo_d3d12_pass_world_tex_upload.cpp). This lies above that: below it,
// "memory is tight" stayed on for as long as the textures in sight filled the room, and halved the loading speed.
inline constexpr std::uint64_t worldTextureBudgetLowWatermark(std::uint64_t budget) noexcept
{
    return (budget * 19u) / 20u;
}

inline constexpr bool worldTextureResidencyPressure(bool current, std::uint64_t residentBytes,
    std::uint64_t budget) noexcept
{
    return current ? residentBytes > worldTextureBudgetLowWatermark(budget) : residentBytes >= budget;
}

// A ready-made texture waits in the computer's memory until the graphics card has taken it: first in a queue, which stops the
// disk readers at 96 MiB, then in the slot it has been given. The slots had no limit. In a full club, with the graphics card
// full as well, 2,400 textures (1.8 GB) stood there and the rest of the viewer was pushed out to the disk.
// Ten frames' worth of uploads is plenty. What does not fit stays in the queue, and behind the queue on the disk.
// Only the bytes count: many small first versions may stand there, and the sharp ones that come later take their place.
inline constexpr std::uint64_t kMostBytesInSlots = 160ull * 1024ull * 1024ull;

inline constexpr std::uint64_t roomInSlots(std::uint64_t waitingBytes) noexcept
{
    return waitingBytes < kMostBytesInSlots ? kMostBytesInSlots - waitingBytes : 0u;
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
// Decoded pictures that were turned down because the scene already had them that sharp or sharper. A few are normal.
// When this climbs together with newCpuReloadTotal, textures are loaded over and over for nothing.
std::uint64_t firedodoWorldRawNotNeededTotal() noexcept;

bool firedodoRememberD3D12FastCachePreview(std::uint64_t textureKey, std::uint32_t width,
    std::uint32_t height, std::uint32_t components, const std::uint8_t* pixels,
    std::size_t byteCount) noexcept;
bool firedodoStageD3D12FastCachePreview(std::uint64_t textureKey, std::uint32_t& outSlot) noexcept;
