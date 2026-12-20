// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_EDIT_OVERLAY_H
#define FIREDODO_EDIT_OVERLAY_H

#include "llrect.h"
#include "m4math.h"
#include "v2math.h"
#include "v4color.h"
#include "v4coloru.h"
#include "v4math.h"

#include <algorithm>
#include <array>
#include <cmath>

inline bool firedodoProjectEditPoint(const LLMatrix4& transform, const LLRect& viewport,
                                   const LLVector3& point, LLVector2& screen)
{
    const LLVector4 clip = LLVector4(point) * transform;
    const F32 w = clip.mV[VW];
    if (!clip.isFinite() || w <= 0.f || std::abs(clip.mV[VZ]) > w) return false;
    screen.setVec(static_cast<F32>(viewport.mLeft) + (clip.mV[VX] / w + 1.f) * .5f * viewport.getWidth(),
                  static_cast<F32>(viewport.mBottom) + (clip.mV[VY] / w + 1.f) * .5f * viewport.getHeight());
    return screen.isFinite();
}

template<U32 MaxVertices>
struct FiredodoEditOverlayVertices
{
    std::array<F32, 4u * MaxVertices> positions{};
    std::array<U8, 4u * MaxVertices> colors{};
    U32 count = 0u;

    void triangle(const LLVector2& a, const LLVector2& b, const LLVector2& c, const LLColor4& color)
    {
        if (count + 3u > MaxVertices) return;
        const LLColor4U packed = color;
        for (const auto& point : {a, b, c})
        {
            const U32 offset = 4u * count++;
            positions[offset] = point.mV[VX];
            positions[offset + 1u] = point.mV[VY];
            positions[offset + 3u] = 1.f;
            std::copy_n(packed.mV, 4u, colors.data() + offset);
        }
    }

    void stroke(const LLVector2& a, const LLVector2& b, F32 halfWidth, const LLColor4& color)
    {
        LLVector2 direction = b - a;
        const F32 length = direction.normVec();
        if (!std::isfinite(length) || length <= .01f || count + 6u > MaxVertices) return;
        const LLVector2 side(-direction.mV[VY] * halfWidth, direction.mV[VX] * halfWidth);
        triangle(a - side, a + side, b + side, color);
        triangle(a - side, b + side, b - side, color);
    }
};

#endif // FIREDODO_EDIT_OVERLAY_H
