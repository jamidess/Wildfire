// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/** CPU reference for the bounded, orthographic D3D12 G-buffer diagnostic. */
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace firedodo_gbuffer
{
constexpr int size = 64;
constexpr unsigned char materialAlphaModeMask = 0x03;
constexpr unsigned char materialGlowMask = 0x7c;
constexpr unsigned char materialGlowShift = 2;
constexpr unsigned char materialGlowMax = 31;
constexpr unsigned char materialFullbrightMask = 0x80;

inline unsigned char quantizeMaterialGlow(float glow)
{
    const float clamped = std::max(0.f, std::min(1.f, glow));
    return static_cast<unsigned char>(clamped * materialGlowMax + 0.5f);
}

inline float legacyShinyResponse(unsigned char shiny)
{
    return static_cast<float>(shiny & 0x03) * 0.25f;
}

inline unsigned int packCoverageAndBump(unsigned char alphaCutoff, unsigned char bump)
{
    return (static_cast<unsigned int>(alphaCutoff) << 8) | (bump & 0x1f);
}

inline float legacyBumpMaterialAlpha(unsigned char bump)
{
    return static_cast<float>((bump & 0x1f) + 1) / 32.f;
}

inline float legacyBumpPolarity(unsigned char bump)
{
    return bump == 1 ? 1.f : (bump == 2 ? -1.f : 0.f);
}

inline unsigned char packMaterialFlags(unsigned char alphaMode, bool fullbright,
                                       unsigned char glowLevel = 0)
{
    return static_cast<unsigned char>((alphaMode & materialAlphaModeMask) |
                                      ((glowLevel & materialGlowMax) << materialGlowShift) |
                                      (fullbright ? materialFullbrightMask : 0));
}

inline std::array<unsigned char, 4> resolveHybrid(const unsigned char* albedo,
                                                   const unsigned char* normal,
                                                   const unsigned char* material,
                                                   float motionX,
                                                   float motionY,
                                                   float depth,
                                                   float rightDepth,
                                                   float downDepth)
{
    std::array<unsigned char, 4> output = {};
    if (!albedo || !normal || !material || albedo[3] == 0 || depth >= 0.999999f) return output;
    float n[3] = {};
    float normalLengthSquared = 0.f;
    for (int component = 0; component < 3; ++component)
    {
        n[component] = normal[component] / 255.f * 2.f - 1.f;
        normalLengthSquared += n[component] * n[component];
    }
    const float inverseNormalLength = normalLengthSquared > 0.f ? 1.f / std::sqrt(normalLengthSquared) : 0.f;
    for (float& component : n) component *= inverseNormalLength;
    constexpr float light[3] = { 0.42f, 0.58f, 0.70f };
    constexpr float inverseLightLength = 0.9986029f;
    const float dot = std::max(0.f,
        (n[0] * light[0] + n[1] * light[1] + n[2] * light[2]) * inverseLightLength);
    const float diffuseLight = 0.22f + 0.78f * dot;
    const float materialResponse = 0.72f + 0.28f * (1.f - material[1] / 255.f);
    const bool fullbright = (material[2] & materialFullbrightMask) != 0;
    const float glow = static_cast<float>((material[2] & materialGlowMask) >> materialGlowShift) /
                       materialGlowMax;
    const float motionResponse = std::min(1.f, std::sqrt(motionX * motionX + motionY * motionY) * 32.f);
    const float depthEdge = std::min(1.f, (std::fabs(rightDepth - depth) + std::fabs(downDepth - depth)) * 256.f);
    constexpr float specularTint[3] = { 0.10f, 0.075f, 0.035f };
    constexpr float motionTint[3] = { 0.10f, 0.65f, 1.0f };
    constexpr float edgeTint[3] = { 0.35f, 0.80f, 0.28f };
    const float coverage = albedo[3] / 255.f;
    for (int component = 0; component < 3; ++component)
    {
        const float albedoValue = std::min(1.f, albedo[component] / 255.f / coverage);
        const float shaded = albedoValue * diffuseLight * materialResponse +
                             material[0] / 255.f * specularTint[component];
        float resolved = fullbright ? albedoValue : shaded;
        resolved += albedoValue * glow;
        resolved += (motionTint[component] - resolved) * motionResponse * 0.45f;
        resolved += depthEdge * edgeTint[component];
        resolved = std::max(0.f, std::min(1.f, resolved));
        output[component] = static_cast<unsigned char>(resolved * 255.f + 0.5f);
    }
    output[3] = albedo[3];
    return output;
}

// CPU/GPU depth interpolation differs slightly on rotated world-space batches.
// Screen-composite acceptance runs observed up to 0.00159031 at a correct-owner
// interior pixel while every material, normal, motion and hybrid check matched.
// Treat cross-material owners inside the calibrated error bound as ties.
constexpr float depthTolerance = 0.0020f;
using Matrix = std::array<float, 16>;
struct Point { float x, y, z; };
struct TexCoord { float u, v; };
struct AlphaMask
{
    const unsigned char* rgba = nullptr;
    int width = 0;
    int height = 0;
    float cutoff = 0.f;
    float tintAlpha = 1.f;
    float scaleU = 1.f;
    float scaleV = 1.f;
    float offsetU = 0.f;
    float offsetV = 0.f;
    float rotationCos = 1.f;
    float rotationSin = 0.f;
};
struct Sample
{
    float depth = 1.f;
    int group = -1;
    int firstGroup = -1;
    bool interior = false;
    bool ambiguous = false;
    bool overlap = false;
};
using Reference = std::array<Sample, size * size>;

// Fixed oblique view makes three sides of a box visible. Fit all accepted
// vertices together; D3D depth increases from near (0.1) to far (0.9).
template<typename Iterator>
Matrix projection(Iterator first, Iterator last)
{
    const float axes[3][3] = {
        { 0.70710678f, 0.f, -0.70710678f },
        { -0.40824829f, 0.81649658f, -0.40824829f },
        { 0.57735027f, 0.57735027f, 0.57735027f }
    };
    float lo[3] = { INFINITY, INFINITY, INFINITY };
    float hi[3] = { -INFINITY, -INFINITY, -INFINITY };
    for (; first != last; ++first)
        for (int axis = 0; axis < 3; ++axis)
        {
            float value = 0.f;
            for (int component = 0; component < 3; ++component)
                value += first->position[component] * axes[axis][component];
            lo[axis] = std::min(lo[axis], value);
            hi[axis] = std::max(hi[axis], value);
        }
    const float extent = std::max(0.00001f, std::max(hi[0] - lo[0], hi[1] - lo[1]));
    const float scale[3] = { 1.5f / extent, 1.5f / extent, 0.8f / std::max(0.00001f, hi[2] - lo[2]) };
    Matrix matrix = {};
    for (int axis = 0; axis < 3; ++axis)
    {
        for (int component = 0; component < 3; ++component)
            matrix[component * 4 + axis] = axes[axis][component] * scale[axis];
        matrix[12 + axis] = (axis == 2 ? 0.1f : 0.f) -
                           (axis == 2 ? lo[axis] : (lo[axis] + hi[axis]) * 0.5f) * scale[axis];
    }
    matrix[15] = 1.f;
    return matrix;
}

template<typename Vertices>
Matrix projection(const Vertices& vertices)
{
    return projection(vertices.begin(), vertices.end());
}

// Raw viewer VBOs can be object-local, region-local or already agent-space.
// Only diagnostic copies are transformed: retained live vertices must still
// match the original GL draw's model matrix. Rebase before rounding to float.
inline void preflightPosition(const float* source, const float* model,
                              const float* origin, float* destination)
{
    for (int axis = 0; axis < 3; ++axis)
    {
        double value = static_cast<double>(model[12 + axis]) - origin[axis];
        for (int component = 0; component < 3; ++component)
            value += static_cast<double>(source[component]) * model[component * 4 + axis];
        destination[axis] = static_cast<float>(value);
    }
}

inline std::array<float, 12> staticPreviousProjection(const Matrix& matrix)
{
    std::array<float, 12> result = {};
    constexpr int columns[] = { 0, 1, 3 };
    for (int column = 0; column < 3; ++column)
        for (int row = 0; row < 4; ++row)
            result[column * 4 + row] = matrix[row * 4 + columns[column]];
    return result;
}

inline Point project(const float* position, const Matrix& m)
{
    Point p = {};
    float* values[] = { &p.x, &p.y, &p.z };
    for (int axis = 0; axis < 3; ++axis)
        *values[axis] = position[0] * m[axis] + position[1] * m[4 + axis] + position[2] * m[8 + axis] + m[12 + axis];
    p.x = (p.x + 1.f) * (size * 0.5f);
    p.y = (1.f - p.y) * (size * 0.5f);
    return p;
}

template<typename Coverage>
inline void triangleImpl(Reference& samples, Point a, Point b, Point c, int group, Coverage coverage)
{
    const float denominator = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (!std::isfinite(denominator) || std::abs(denominator) < 0.00001f) return;
    const int left = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    const int right = std::min(size - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    const int top = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    const int bottom = std::min(size - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x)
        {
            const float w0 = ((b.y - c.y) * (x + 0.5f - c.x) + (c.x - b.x) * (y + 0.5f - c.y)) / denominator;
            const float w1 = ((c.y - a.y) * (x + 0.5f - c.x) + (a.x - c.x) * (y + 0.5f - c.y)) / denominator;
            const float w2 = 1.f - w0 - w1;
            if (std::min({w0, w1, w2}) < -0.00001f) continue;
            if (!coverage(w0, w1, w2)) continue;
            const float depth = w0 * a.z + w1 * b.z + w2 * c.z;
            if (!std::isfinite(depth) || depth < 0.f || depth > 1.f) continue;
            Sample& sample = samples[y * size + x];
            if (sample.firstGroup < 0) sample.firstGroup = group;
            if (sample.firstGroup != group) sample.overlap = true;
            // Exclude ties between materials: LESS_EQUAL permits either owner
            // for coincident surfaces depending on submission order.
            if (sample.group >= 0 && std::abs(depth - sample.depth) <= depthTolerance)
            {
                if (sample.group != group) sample.ambiguous = true;
            }
            else if (depth < sample.depth)
            {
                sample.depth = depth;
                sample.group = group;
                sample.interior = std::min({w0, w1, w2}) > 0.02f;
                sample.ambiguous = false;
            }
        }
}

inline void triangle(Reference& samples, Point a, Point b, Point c, int group)
{
    triangleImpl(samples, a, b, c, group, [](float, float, float) { return true; });
}

inline bool alphaMaskCovered(const AlphaMask& mask, TexCoord texCoord)
{
    if (!mask.rgba || mask.width <= 0 || mask.height <= 0 || mask.cutoff <= 0.f) return true;
    const float centeredU = texCoord.u - 0.5f;
    const float centeredV = texCoord.v - 0.5f;
    float u = (centeredU * mask.rotationCos + centeredV * mask.rotationSin) * mask.scaleU + mask.offsetU + 0.5f;
    float v = (-centeredU * mask.rotationSin + centeredV * mask.rotationCos) * mask.scaleV + mask.offsetV + 0.5f;
    u -= std::floor(u);
    v -= std::floor(v);
    const int x = std::min(mask.width - 1, static_cast<int>(u * mask.width));
    const int y = std::min(mask.height - 1, static_cast<int>(v * mask.height));
    const float alpha = mask.rgba[(y * mask.width + x) * 4 + 3] / 255.f;
    return alpha * mask.tintAlpha >= mask.cutoff;
}

inline void triangleMasked(Reference& samples, Point a, Point b, Point c, int group,
                           TexCoord ta, TexCoord tb, TexCoord tc, const AlphaMask& mask)
{
    triangleImpl(samples, a, b, c, group, [&](float w0, float w1, float w2)
    {
        return alphaMaskCovered(mask, { w0 * ta.u + w1 * tb.u + w2 * tc.u,
                                        w0 * ta.v + w1 * tb.v + w2 * tc.v });
    });
}
}
