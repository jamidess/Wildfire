// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "../firedodo_gbuffer_reference.h"
#include <vector>

// Two neighboring cubes in a high-altitude scene. The static cube's VBO is
// region-space; the active cube's VBO is object-local with a rotated model.
// Deliberately uses the production 20-float vertex layout, including tangents.
namespace firedodo_preflight_test
{
struct Vertex
{
    float position[3];
    float uv[2];
    float normalUv[2];
    float specularUv[2];
    float normal[3];
    float color[4];
    float tangent[4];
};

inline std::vector<Vertex> cubes(bool commonSpace)
{
    const int triangles[] = {
        0,1,3, 0,3,2, 4,6,7, 4,7,5,
        0,4,5, 0,5,1, 2,3,7, 2,7,6,
        0,2,6, 0,6,4, 1,5,7, 1,7,3
    };
    const float origin[] = {128.f,128.f,4096.f};
    const float models[2][16] = {
        {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},
        {0,1,0,0, -1,0,0,0, 0,0,1,0, 130.5f,128,4096,1}
    };
    std::vector<Vertex> result;
    for (int object = 0; object < 2; ++object)
        for (int index : triangles)
        {
            Vertex vertex = {};
            for (int axis = 0; axis < 3; ++axis)
                vertex.position[axis] = ((index >> axis) & 1 ? 1.f : -1.f) +
                    (object == 0 ? origin[axis] : 0.f);
            vertex.uv[0] = vertex.uv[1] = .5f;
            vertex.normal[2] = 1.f;
            for (float& channel : vertex.color) channel = 1.f;
            vertex.tangent[0] = vertex.tangent[3] = 1.f;
            if (commonSpace)
            {
                const Vertex source = vertex;
                firedodo_gbuffer::preflightPosition(source.position, models[object], origin, vertex.position);
            }
            result.push_back(vertex);
        }
    return result;
}

inline firedodo_gbuffer::Reference reference(const std::vector<Vertex>& vertices,
                                            const firedodo_gbuffer::Matrix& projection)
{
    firedodo_gbuffer::Reference result = {};
    for (size_t i = 0; i < vertices.size(); i += 3)
        firedodo_gbuffer::triangle(result,
            firedodo_gbuffer::project(vertices[i].position, projection),
            firedodo_gbuffer::project(vertices[i + 1].position, projection),
            firedodo_gbuffer::project(vertices[i + 2].position, projection), static_cast<int>(i / 36));
    return result;
}
}
