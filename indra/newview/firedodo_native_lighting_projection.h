// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstring>

namespace firedodo_native
{
// Geometry multiplies a column by the D3D projection. Lighting reconstructs
// an eye position with mul(clipRow, inverseProjection), so its inverse must
// be transposed before storing it in the row-major HLSL constant buffer.
inline std::array<float,16> terrainLightingInverseProjection(
    const std::array<float,16>& glColumnMajorProjection)
{
    const auto d3d=terrainClipFromOpenGL(glColumnMajorProjection);
    const auto rowInverse=glm::transpose(glm::inverse(glm::make_mat4(d3d.data())));
    std::array<float,16> result{};
    std::memcpy(result.data(),glm::value_ptr(rowInverse),sizeof(result));
    return result;
}
}
