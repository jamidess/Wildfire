// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_impostor_simple_attachment_proof.h"
#include "firedodo_impostor_indexed_attachment_stream.h"

namespace firedodo_impostor_viewer_detail
{
inline bool captureSimpleIndexedAttachmentStream(const SimpleAttachmentProof::Draw&                draw,
                                                 firedodo_native::ImpostorIndexedAttachmentStream& output)
{
    using namespace firedodo_native;
    auto*      buffer = draw.buffer;
    const auto reject = [&]()
    {
        output = {};
        return false;
    };
    if (!draw.indexed || draw.faces.empty() || draw.faces.size() > 8 || !buffer || buffer->getIndicesType() != GL_UNSIGNED_SHORT ||
        buffer->getIndicesStride() != sizeof(U16) || !buffer->getMappedData() || !buffer->getMappedIndices() || draw.last < draw.first ||
        draw.first >= buffer->getNumVerts() || draw.last >= buffer->getNumVerts() || draw.offset > buffer->getNumIndices() ||
        draw.count > buffer->getNumIndices() - draw.offset || !buffer->hasDataType(LLVertexBuffer::TYPE_TEXTURE_INDEX) ||
        LLVertexBuffer::sTypeSize[LLVertexBuffer::TYPE_VERTEX] != 4 * sizeof(float) ||
        buffer->getOffset(LLVertexBuffer::TYPE_TEXTURE_INDEX) != buffer->getOffset(LLVertexBuffer::TYPE_VERTEX) + 3 * sizeof(float))
        return reject();
    ImpostorIndexedAttachmentStreamInput input;
    const auto                           field = [&](LLVertexBuffer::AttributeType type) -> ImpostorIndexedAttachmentStreamAttribute
    {
        if (!buffer->hasDataType(type))
            return {};
        const auto offset = std::uint64_t(buffer->getOffset(type));
        if (offset > buffer->getSize())
            return {};
        return { buffer->getMappedData() + static_cast<std::size_t>(offset), static_cast<std::size_t>(buffer->getSize() - offset),
                 LLVertexBuffer::sTypeSize[type] };
    };
    input.positions  = field(LLVertexBuffer::TYPE_VERTEX);
    input.normals    = field(LLVertexBuffer::TYPE_NORMAL);
    input.uvs        = field(LLVertexBuffer::TYPE_TEXCOORD0);
    input.colors     = field(LLVertexBuffer::TYPE_COLOR);
    input.indices    = buffer->getMappedIndices();
    input.indexBytes = buffer->getIndicesSize();
    input.first      = draw.first;
    input.last       = draw.last;
    input.offset     = draw.offset;
    input.count      = draw.count;
    std::vector<ImpostorIndexedAttachmentFace> faces;
    faces.reserve(draw.faces.size());
    for (const auto& face : draw.faces)
        faces.push_back({ face.first, face.vertices, face.offset, face.indices, face.selector });
    input.faces     = faces.data();
    input.faceCount = faces.size();
    return captureImpostorIndexedAttachmentStream(input, output);
}
} // namespace firedodo_impostor_viewer_detail
