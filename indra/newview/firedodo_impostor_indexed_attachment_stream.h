// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_indexed_attachment.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace firedodo_native
{
struct ImpostorIndexedAttachmentStreamAttribute
{
    const std::uint8_t* data  = nullptr;
    std::size_t         bytes = 0, stride = 0;
};
struct ImpostorIndexedAttachmentStreamInput
{
    ImpostorIndexedAttachmentStreamAttribute positions, normals, uvs, colors;
    const std::uint8_t*                      indices    = nullptr;
    std::size_t                              indexBytes = 0;
    std::uint32_t                            first = 0, last = 0, offset = 0, count = 0;
    // Original absolute selected VBO and physical index-buffer intervals.
    const ImpostorIndexedAttachmentFace* faces     = nullptr;
    std::size_t                          faceCount = 0;
};
struct ImpostorIndexedAttachmentStream
{
    std::vector<GrassVertex>                   vertices;
    std::vector<std::uint32_t>                 indices, selectors;
    std::vector<ImpostorIndexedAttachmentFace> faces;
};

// Preserve the whole selected range, including unreferenced source padding.
// Only referenced corners select a texture. No float conversion, vertex
// compaction, normal/UV repair, texture grouping, or triangle reordering occurs.
inline bool captureImpostorIndexedAttachmentStream(const ImpostorIndexedAttachmentStreamInput& input,
                                                   ImpostorIndexedAttachmentStream&            output)
{
    const auto reject = [&]()
    {
        output = {};
        return false;
    };
    if (input.last < input.first || !input.count || input.count % 3 || !input.indices || !input.faces || !input.faceCount ||
        input.faceCount > 8)
        return reject();
    const auto selected = std::uint64_t(input.last) - input.first + 1;
    if (selected > GrassSnapshot::maxVertices || input.count > GrassSnapshot::maxIndices ||
        input.offset > input.indexBytes / sizeof(std::uint16_t) || input.count > input.indexBytes / sizeof(std::uint16_t) - input.offset)
        return reject();
    const auto span = [&](const ImpostorIndexedAttachmentStreamAttribute& field, std::size_t width)
    {
        return field.data && field.stride >= width && field.stride <= 4096 && input.first <= field.bytes / field.stride &&
               selected <= (field.bytes - std::size_t(input.first) * field.stride) / field.stride;
    };
    if (!span(input.positions, 4 * sizeof(float)) || !span(input.normals, 3 * sizeof(float)) || !span(input.uvs, 2 * sizeof(float)) ||
        !span(input.colors, 4))
        return reject();
    try
    {
        ImpostorIndexedAttachmentStream candidate;
        candidate.vertices.resize(static_cast<std::size_t>(selected));
        candidate.selectors.resize(static_cast<std::size_t>(selected));
        candidate.indices.resize(input.count);
        candidate.faces.reserve(input.faceCount);
        for (std::size_t at = 0; at < selected; ++at)
        {
            const auto original = std::size_t(input.first) + at;
            auto&      vertex   = candidate.vertices[at];
            std::memcpy(vertex.position.data(), input.positions.data + original * input.positions.stride, 3 * sizeof(float));
            std::memcpy(&candidate.selectors[at],
                        input.positions.data + original * input.positions.stride + 3 * sizeof(float),
                        sizeof(std::uint32_t));
            std::memcpy(vertex.normal.data(), input.normals.data + original * input.normals.stride, 3 * sizeof(float));
            std::memcpy(vertex.uv.data(), input.uvs.data + original * input.uvs.stride, 2 * sizeof(float));
            std::memcpy(vertex.color.data(), input.colors.data + original * input.colors.stride, 4);
        }
        for (std::size_t at = 0; at < input.count; ++at)
        {
            std::uint16_t original = 0;
            std::memcpy(&original, input.indices + (std::size_t(input.offset) + at) * sizeof(original), sizeof(original));
            if (original < input.first || original > input.last)
                return reject();
            candidate.indices[at] = std::uint32_t(original) - input.first;
        }
        std::uint64_t       next = input.offset;
        std::array<bool, 2> used{};
        for (std::size_t at = 0; at < input.faceCount; ++at)
        {
            const auto& face = input.faces[at];
            if (!face.vertexCount || !face.indexCount || face.indexCount % 3 || face.textureSlot >= 2 || face.firstVertex < input.first ||
                std::uint64_t(face.firstVertex) + face.vertexCount > std::uint64_t(input.last) + 1 || face.firstIndex != next ||
                std::uint64_t(face.firstIndex) + face.indexCount > std::uint64_t(input.offset) + input.count)
                return reject();
            const auto first = face.firstVertex - input.first, index = face.firstIndex - input.offset;
            for (std::size_t corner = index; corner < std::size_t(index) + face.indexCount; ++corner)
            {
                const auto vertex = candidate.indices[corner];
                if (vertex < first || std::uint64_t(vertex) >= std::uint64_t(first) + face.vertexCount ||
                    candidate.selectors[vertex] != face.textureSlot)
                    return reject();
            }
            candidate.faces.push_back({ first, face.vertexCount, index, face.indexCount, face.textureSlot });
            used[face.textureSlot] = true;
            next += face.indexCount;
        }
        if (next != std::uint64_t(input.offset) + input.count || !used[0] || !used[1])
            return reject();
        output = std::move(candidate);
        return true;
    }
    catch (...)
    {
        return reject();
    }
}

// Main camera/attachment transforms may change. The original physical
// topology, selected vertex count, integer selectors and face ownership may not.
inline bool impostorIndexedAttachmentStreamMatchesTopology(const ImpostorIndexedAttachmentStream& current,
                                                           const ImpostorIndexedAttachmentBatch&  retired)
{
    if (!retired.enabled() || !retired.valid() || current.vertices.size() != retired.vertices().size() ||
        current.indices != retired.indices() || current.selectors != retired.selectors() || current.faces.size() != retired.faces().size())
        return false;
    for (std::size_t at = 0; at < current.faces.size(); ++at)
    {
        const auto& a = current.faces[at];
        const auto& b = retired.faces()[at];
        if (a.firstVertex != b.firstVertex || a.vertexCount != b.vertexCount || a.firstIndex != b.firstIndex ||
            a.indexCount != b.indexCount || a.textureSlot != b.textureSlot)
            return false;
    }
    return true;
}

inline bool impostorIndexedAttachmentStreamMatchesSource(const ImpostorIndexedAttachmentStream& current,
                                                         const ImpostorIndexedAttachmentBatch&  source)
{
    if (!impostorIndexedAttachmentStreamMatchesTopology(current, source))
        return false;
    for (std::size_t at = 0; at < current.vertices.size(); ++at)
    {
        const auto& a = current.vertices[at];
        const auto& b = source.vertices()[at];
        if (std::memcmp(a.position.data(), b.position.data(), sizeof(a.position)) ||
            std::memcmp(a.normal.data(), b.normal.data(), sizeof(a.normal)) || std::memcmp(a.uv.data(), b.uv.data(), sizeof(a.uv)) ||
            a.color != b.color || std::memcmp(a.weights.data(), b.weights.data(), sizeof(a.weights)))
            return false;
    }
    return true;
}

inline constexpr Id impostorIndexedAttachmentPhysicalLimit = Id(1) << 62;
inline bool         impostorIndexedAttachmentMaterialId(Id physical, unsigned slot, Id& output)
{
    output = 0;
    if (!physical || physical >= impostorIndexedAttachmentPhysicalLimit || slot >= 2)
        return false;
    const auto result = (Id(1) << 63) | (physical << 1) | slot;
    if (result == (std::numeric_limits<Id>::max)())
        return false;
    output = result;
    return true;
}
} // namespace firedodo_native
