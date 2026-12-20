// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

class LLDrawable;
class LLUUID;
class LLVertexBuffer;

namespace firedodo_attachment_owner
{
// Read and updated on the viewer thread, alongside the object child lists.
std::uint64_t objectChildrenRevision() noexcept;

struct Owners
{
    std::uint32_t objectLocalId;
    std::uint32_t uuidOwnerLocalId;
    std::uint32_t drawableOwnerLocalId;
    std::uint32_t vboOwnerLocalId;
};

Owners queryLastFrameForTest(std::uint32_t objectLocalId, const LLUUID& objectId,
    const LLDrawable* drawable, const LLVertexBuffer* vertexBuffer) noexcept;

struct FaceBindingProbe
{
    const LLDrawable* target = nullptr;
    std::uint32_t viewerFrame = 0;
    std::uint32_t checkedFaces = 0;
    std::uint32_t skippedFaces = 0;
    bool useStamp = false;
    bool reusedTable = false;
    bool stampMiss = false;
    bool faceMismatch = false;
};

FaceBindingProbe* exchangeFaceBindingProbeForTest(FaceBindingProbe* probe) noexcept;
}
