// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Owned immutable vertex bytes and R32 indices. No GL, device or Windows types.
// Capture borrows readable/stable source ranges only for the duration of the call.
// This contract validates payload bounds, not vertex attributes or topology.
#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace firedodo_native
{
enum class GeometrySnapshotCheck
{
    Ready, Missing, InvalidIdentity, InvalidLimits, InvalidStride,
    InvalidVertexBytes, InvalidIndexCount, IndexOutOfRange, Overflow,
    Limit, AllocationFailure
};
inline const char* geometrySnapshotCheckName(GeometrySnapshotCheck value) noexcept
{
    switch (value)
    {
#define FIREDODO_GEOMETRY_CHECK_NAME(x) case GeometrySnapshotCheck::x: return #x
        FIREDODO_GEOMETRY_CHECK_NAME(Ready); FIREDODO_GEOMETRY_CHECK_NAME(Missing);
        FIREDODO_GEOMETRY_CHECK_NAME(InvalidIdentity); FIREDODO_GEOMETRY_CHECK_NAME(InvalidLimits);
        FIREDODO_GEOMETRY_CHECK_NAME(InvalidStride); FIREDODO_GEOMETRY_CHECK_NAME(InvalidVertexBytes);
        FIREDODO_GEOMETRY_CHECK_NAME(InvalidIndexCount); FIREDODO_GEOMETRY_CHECK_NAME(IndexOutOfRange);
        FIREDODO_GEOMETRY_CHECK_NAME(Overflow); FIREDODO_GEOMETRY_CHECK_NAME(Limit);
        FIREDODO_GEOMETRY_CHECK_NAME(AllocationFailure);
#undef FIREDODO_GEOMETRY_CHECK_NAME
    }
    return "InvalidIdentity";
}

struct GeometrySnapshotLimits
{
    static constexpr std::uint64_t hardMaxPacketBytes = 64ull * 1024 * 1024;
    static constexpr std::uint32_t hardMaxVertexStride = 256;
    std::uint64_t maxVertexBytes = 8ull * 1024 * 1024;
    std::uint64_t maxIndexBytes = 4ull * 1024 * 1024;
    std::uint64_t maxPacketBytes = 12ull * 1024 * 1024;
    std::uint32_t maxVertexStride = hardMaxVertexStride;
};

struct GeometrySnapshotSource
{
    std::uint64_t resource = 0, revision = 0;
    const std::uint8_t* vertices = nullptr;
    std::uint64_t vertexBytes = 0;
    std::uint32_t vertexStride = 0;
    const std::uint32_t* indices = nullptr;
    std::uint64_t indexCount = 0;
};

class GeometrySnapshot
{
    struct Storage
    {
        std::uint64_t resource = 0, revision = 0;
        std::uint32_t stride = 0, verticesCount = 0;
        std::vector<std::uint8_t> vertices;
        std::vector<std::uint32_t> indices;
    };
    std::shared_ptr<const Storage> mStorage;

    static GeometrySnapshotCheck checkSizes(const GeometrySnapshotSource& source,
        const GeometrySnapshotLimits& limits, std::uint32_t& vertexCount,
        std::uint64_t& indexBytes) noexcept
    {
        constexpr auto invalid = (std::numeric_limits<std::uint64_t>::max)();
        if (!limits.maxVertexBytes || !limits.maxIndexBytes || !limits.maxPacketBytes ||
            limits.maxVertexBytes > GeometrySnapshotLimits::hardMaxPacketBytes ||
            limits.maxIndexBytes > GeometrySnapshotLimits::hardMaxPacketBytes ||
            limits.maxPacketBytes > GeometrySnapshotLimits::hardMaxPacketBytes ||
            limits.maxVertexStride < 4 || limits.maxVertexStride % 4 ||
            limits.maxVertexStride > GeometrySnapshotLimits::hardMaxVertexStride)
            return GeometrySnapshotCheck::InvalidLimits;
        if (!source.resource || source.resource == invalid || !source.revision || source.revision == invalid)
            return GeometrySnapshotCheck::InvalidIdentity;
        if (source.vertexStride < 4 || source.vertexStride % 4 ||
            source.vertexStride > GeometrySnapshotLimits::hardMaxVertexStride)
            return GeometrySnapshotCheck::InvalidStride;
        if (source.indexCount > invalid / sizeof(std::uint32_t)) return GeometrySnapshotCheck::Overflow;
        indexBytes = source.indexCount * sizeof(std::uint32_t);
        if (source.vertexBytes > invalid - indexBytes ||
            source.vertexBytes > (std::numeric_limits<std::size_t>::max)() ||
            indexBytes > (std::numeric_limits<std::size_t>::max)())
            return GeometrySnapshotCheck::Overflow;
        if (!source.vertices || !source.indices || !source.vertexBytes || !source.indexCount)
            return GeometrySnapshotCheck::Missing;
        if (source.vertexBytes % source.vertexStride) return GeometrySnapshotCheck::InvalidVertexBytes;
        const auto count = source.vertexBytes / source.vertexStride;
        if (count > (std::numeric_limits<std::uint32_t>::max)()) return GeometrySnapshotCheck::Overflow;
        if (source.indexCount > (std::numeric_limits<std::uint32_t>::max)())
            return GeometrySnapshotCheck::InvalidIndexCount;
        if (source.vertexBytes > limits.maxVertexBytes || indexBytes > limits.maxIndexBytes ||
            source.vertexBytes + indexBytes > limits.maxPacketBytes ||
            source.vertexStride > limits.maxVertexStride)
            return GeometrySnapshotCheck::Limit;
        vertexCount = static_cast<std::uint32_t>(count);
        return GeometrySnapshotCheck::Ready;
    }
public:
    // Failed capture leaves a prior published CPU snapshot intact. All size and
    // budget checks precede allocation/read; index range checks use owned bytes.
    static GeometrySnapshotCheck capture(const GeometrySnapshotSource& source,
        GeometrySnapshot& output, const GeometrySnapshotLimits& limits = {}) noexcept
    {
        std::uint32_t count = 0;
        std::uint64_t indexBytes = 0;
        const auto checked = checkSizes(source, limits, count, indexBytes);
        if (checked != GeometrySnapshotCheck::Ready) return checked;
        try
        {
            auto owned = std::make_shared<Storage>();
            owned->resource = source.resource; owned->revision = source.revision;
            owned->stride = source.vertexStride; owned->verticesCount = count;
            owned->vertices.assign(source.vertices, source.vertices + static_cast<std::size_t>(source.vertexBytes));
            owned->indices.assign(source.indices, source.indices + static_cast<std::size_t>(source.indexCount));
            for (const auto index : owned->indices)
                if (index >= count) return GeometrySnapshotCheck::IndexOutOfRange;
            output.mStorage = std::move(owned);
            return GeometrySnapshotCheck::Ready;
        }
        catch (...)
        {
            return GeometrySnapshotCheck::AllocationFailure;
        }
    }

    bool ready() const noexcept { return static_cast<bool>(mStorage); }
    GeometrySnapshotCheck validate(const GeometrySnapshotLimits& limits = {}) const noexcept
    {
        if (!mStorage) return GeometrySnapshotCheck::Missing;
        GeometrySnapshotSource source{resource(), revision(), vertexData(), vertexBytes(),
            vertexStride(), indexData(), indexCount()};
        std::uint32_t count = 0;
        std::uint64_t indexByteCount = 0;
        // Storage is private and immutable; capture already checked every index.
        return checkSizes(source, limits, count, indexByteCount);
    }
    std::uint64_t resource() const noexcept { return mStorage ? mStorage->resource : 0; }
    std::uint64_t revision() const noexcept { return mStorage ? mStorage->revision : 0; }
    const std::uint8_t* vertexData() const noexcept { return mStorage ? mStorage->vertices.data() : nullptr; }
    const std::uint32_t* indexData() const noexcept { return mStorage ? mStorage->indices.data() : nullptr; }
    std::uint64_t vertexBytes() const noexcept { return mStorage ? mStorage->vertices.size() : 0; }
    std::uint64_t indexBytes() const noexcept { return mStorage ? mStorage->indices.size() * sizeof(std::uint32_t) : 0; }
    std::uint64_t totalBytes() const noexcept { return vertexBytes() + indexBytes(); }
    std::uint32_t vertexStride() const noexcept { return mStorage ? mStorage->stride : 0; }
    std::uint32_t vertexCount() const noexcept { return mStorage ? mStorage->verticesCount : 0; }
    std::uint32_t indexCount() const noexcept
    { return mStorage ? static_cast<std::uint32_t>(mStorage->indices.size()) : 0; }
};
}
