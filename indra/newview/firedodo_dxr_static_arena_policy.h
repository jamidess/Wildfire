// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstdint>
#include <limits>

namespace firedodo_dxr_static
{
struct GeometryRange
{
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::int32_t baseVertex = 0;
    std::uint32_t vertexCount = 0;
    std::uint64_t contentRevision = 0;
};

// Indices in a source slice were range-checked and rebased to its own vertex span
// before upload. Validate both ranges against the submitted backing buffers.
constexpr bool boundedRange(
    const GeometryRange& range, std::uint64_t uploadedVertices, std::uint64_t uploadedIndices) noexcept
{
    if (range.baseVertex < 0 || range.vertexCount < 3u || range.vertexCount > 65536u ||
        range.indexCount < 3u || range.indexCount % 3u != 0u || range.indexCount > 393216u ||
        range.contentRevision == 0u || range.contentRevision == (std::numeric_limits<std::uint64_t>::max)())
        return false;
    const auto baseVertex = static_cast<std::uint64_t>(range.baseVertex);
    return baseVertex + range.vertexCount <= uploadedVertices &&
        static_cast<std::uint64_t>(range.firstIndex) + range.indexCount <= uploadedIndices;
}

constexpr bool finiteFloat(double value) noexcept
{
    constexpr double limit = static_cast<double>((std::numeric_limits<float>::max)());
    return value >= -limit && value <= limit;
}

constexpr bool worldTransform(
    const std::array<float, 16>& matrix, const std::array<float, 3>& cameraOrigin,
    std::array<float, 12>& result) noexcept
{
    if (matrix[12] != 0.0f || matrix[13] != 0.0f || matrix[14] != 0.0f || matrix[15] != 1.0f)
        return false;
    std::array<float, 12> affine{};
    for (unsigned i = 0; i < affine.size(); ++i)
    {
        const double value = static_cast<double>(matrix[i]) +
            ((i % 4 == 3) ? static_cast<double>(cameraOrigin[i / 4]) : 0.0);
        if (!finiteFloat(value)) return false;
        affine[i] = static_cast<float>(value);
    }
    const double a = affine[0], b = affine[1], c = affine[2];
    const double d = affine[4], e = affine[5], f = affine[6];
    const double g = affine[8], h = affine[9], i = affine[10];
    if (a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g) == 0.0)
        return false;
    result = affine;
    return true;
}

struct GeometryKey
{
    const void* vertices = nullptr;
    const void* indices = nullptr;
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::uint64_t contentRevision = 0;
    std::uint32_t firstIndex = 0;
    std::int32_t baseVertex = 0;

    constexpr bool valid() const noexcept
    {
        return vertices && indices && vertexCount >= 3 && indexCount >= 3 && contentRevision != 0 &&
            contentRevision != (std::numeric_limits<std::uint64_t>::max)();
    }
};

constexpr bool fenceHasRetired(std::uint64_t completedFence, std::uint64_t lastUseFence) noexcept
{
    return completedFence != (std::numeric_limits<std::uint64_t>::max)() && completedFence >= lastUseFence;
}

class BlasHistory
{
public:
    constexpr bool reusable(const GeometryKey& candidate) const noexcept
    {
        return candidate.valid() && candidate.vertices == mKey.vertices && candidate.indices == mKey.indices &&
            candidate.vertexCount == mKey.vertexCount && candidate.indexCount == mKey.indexCount &&
            candidate.contentRevision == mKey.contentRevision &&
            candidate.firstIndex == mKey.firstIndex && candidate.baseVertex == mKey.baseVertex;
    }

    constexpr bool canOverwrite(std::uint64_t completedFence) const noexcept
    {
        return fenceHasRetired(completedFence, mLastUseFence);
    }

    constexpr void invalidate() noexcept { mKey = {}; }

    constexpr void noteExecuted(
        const GeometryKey& candidate, std::uint64_t reservedFence, bool signalSucceeded) noexcept
    {
        // ExecuteCommandLists has no success result. Even a failed Signal
        // may follow queued work. Retain its reserved fence until a later
        // signal on the same queue progresses beyond it.
        mLastUseFence = reservedFence;
        mKey = signalSucceeded ? candidate : GeometryKey{};
    }

private:
    GeometryKey mKey{};
    std::uint64_t mLastUseFence = 0;
};

constexpr std::uint64_t nextContentRevision(std::uint64_t current, bool copiedGeometry) noexcept
{
    // A zero initial revision means no valid upload yet. Exhaustion is not a
    // practical frame count, but an exhausted revision must never hit a cache.
    constexpr auto exhausted = (std::numeric_limits<std::uint64_t>::max)();
    return copiedGeometry && current != exhausted ? current + 1 : current;
}
} // namespace firedodo_dxr_static
