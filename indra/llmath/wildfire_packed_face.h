// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file wildfire_packed_face.h
 * @brief One face of a mesh, in as little memory as it takes.
 *
 * A mesh comes with 16 bits for each number. Opened up for drawing, a vertex takes 64 bytes, and in a full club the meshes
 * had more than 4 GB of the computer's memory that way. Half of it was faces that are hidden on purpose, and the rest is only
 * read when something has to be drawn anew. So what is kept is the numbers as they came, pressed together, and a face is
 * opened when somebody wants to read it. It comes out the same every time.
 */

#pragma once

#include <cstddef>
#include <memory>
#include <vector>

#include "stdtypes.h"

class LLVector2;
class LLVector4a;

namespace wildfire
{
class PackedFace
{
public:
    struct Vertex
    {
        U16 position[3] = {};
        U16 normal[3] = {};
        U16 texCoord[2] = {};
        U8 joint[4] = {};
        U16 weight[4] = {}; // 0: this joint has no part in it
    };
    static_assert(sizeof(Vertex) == 28u);

    // What the numbers stand for: 0 is the least and 65535 the least and the range.
    struct Scale
    {
        F32 positionMin[3] = {};
        F32 positionRange[3] = {};
        F32 texCoordMin[2] = {};
        F32 texCoordRange[2] = {};
        F32 normalSign = 1.f;
        bool hasWeights = false;
    };

    // Vertices that are the same are kept once and those that no triangle uses not at all, and the triangles are put in the
    // order that suits the graphics card best. Nothing if there is not a whole triangle, or no memory for it.
    static std::shared_ptr<const PackedFace> pack(std::vector<Vertex> vertices, std::vector<U32> triangles, const Scale& scale);

    U32 vertexCount() const { return mVertexCount; }
    U32 indexCount() const { return mIndexCount; }
    bool hasWeights() const { return mScale.hasWeights; }
    std::size_t bytes() const { return sizeof(*this) + mVertexBytes + mIndexBytes; }

    // The arrays have to be as long as the counts say, and texCoords a multiple of 16 bytes. Any thread may do this.
    // The normals are of length 1, and the weights are <joint>.<weight> as in LLVolumeFace.
    bool open(LLVector4a* positions, LLVector4a* normals, LLVector2* texCoords, LLVector4a* weights, U16* indices) const;

private:
    std::size_t vertexSize() const { return mScale.hasWeights ? sizeof(Vertex) : offsetof(Vertex, joint); }

    Scale mScale;
    U32 mVertexCount = 0u;
    U32 mIndexCount = 0u;
    U32 mVertexBytes = 0u;
    U32 mIndexBytes = 0u;
    std::unique_ptr<U8[]> mData; // the vertices, and then the triangles
};
}
