// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// The part of a sun shadow map that is read in one frame.
//
// Everything that looks something up in the live sun maps (the sun mask of the screen, glass, particles, water, fog,
// far avatars drawn as pictures, and the picture in the flat mirror) asks for a point inside the view of the camera
// that it is drawn for. The sun maps look straight along the light, so a texel that no such point falls on along the
// light is never read in that frame, and nothing needs to be drawn there.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace firedodo_d3d12_shadow_view_part
{
    // A reader moves its point off the surface before it looks it up, sideways at most this far in each map (metres),
    // and mixes the texels round it, at most this many away.
    inline constexpr std::array<double, 4> kReaderOffsetMeters = {0.085, 0.115, 0.24, 0.40};
    inline constexpr std::int32_t kReaderFilterTexels = 16;

    // In texels; right and bottom are one past the last.
    struct MapPart
    {
        std::int32_t left = 0;
        std::int32_t top = 0;
        std::int32_t right = 0;
        std::int32_t bottom = 0;

        [[nodiscard]] bool empty() const noexcept { return right <= left || bottom <= top; }

        // Grows until it holds the other part as well.
        void include(const MapPart& other) noexcept
        {
            if (other.empty())
            {
                return;
            }
            if (empty())
            {
                *this = other;
                return;
            }
            left = std::min(left, other.left);
            top = std::min(top, other.top);
            right = std::max(right, other.right);
            bottom = std::max(bottom, other.bottom);
        }
    };

    // In the map's own coordinates, -1..1.
    struct MapBox
    {
        double minX = 1e30;
        double minY = 1e30;
        double maxX = -1e30;
        double maxY = -1e30;
    };

    // Widens the box by what one camera sees of the map; reach is how far outside the map a point may lie and still be
    // moved into it. False when that cannot be told, or when the camera looks along the light and may see all of it.
    inline bool addView(
        const std::array<float, 16>& map,
        const std::array<float, 16>& camera,
        double reachX,
        double reachY,
        MapBox& box) noexcept
    {
        struct Vec2
        {
            double x = 0.0;
            double y = 0.0;
        };
        const auto cross = [](const Vec2& a, const Vec2& b) noexcept { return a.x * b.y - a.y * b.x; };
        const auto length = [](const Vec2& a) noexcept { return std::sqrt(a.x * a.x + a.y * a.y); };

        // What the camera sees is a pyramid without a bottom, |x| <= w and |y| <= w. Its tip has x = y = w = 0, and
        // its edges leave the tip where x and y are +-w.
        const double a0 = camera[0], a1 = camera[1], a2 = camera[2], a3 = camera[3];
        const double b0 = camera[4], b1 = camera[5], b2 = camera[6], b3 = camera[7];
        const double c0 = camera[12], c1 = camera[13], c2 = camera[14], c3 = camera[15];
        const double det = a0 * (b1 * c2 - b2 * c1) - a1 * (b0 * c2 - b2 * c0) + a2 * (b0 * c1 - b1 * c0);
        const double size = std::sqrt((a0 * a0 + a1 * a1 + a2 * a2) * (b0 * b0 + b1 * b1 + b2 * b2) *
                                      (c0 * c0 + c1 * c1 + c2 * c2));
        if (!std::isfinite(det) || !std::isfinite(size) || !(std::fabs(det) > 1e-6 * size))
        {
            return false;
        }
        const double inv = 1.0 / det;
        // The map's place of the point with the given x, y and w, without what moves the whole map.
        const auto onMap = [&](double x, double y, double w) noexcept {
            const double px = ((b1 * c2 - b2 * c1) * x + (a2 * c1 - a1 * c2) * y + (a1 * b2 - a2 * b1) * w) * inv;
            const double py = ((b2 * c0 - b0 * c2) * x + (a0 * c2 - a2 * c0) * y + (a2 * b0 - a0 * b2) * w) * inv;
            const double pz = ((b0 * c1 - b1 * c0) * x + (a1 * c0 - a0 * c1) * y + (a0 * b1 - a1 * b0) * w) * inv;
            return Vec2{
                static_cast<double>(map[0]) * px + static_cast<double>(map[1]) * py + static_cast<double>(map[2]) * pz,
                static_cast<double>(map[4]) * px + static_cast<double>(map[5]) * py + static_cast<double>(map[6]) * pz};
        };
        Vec2 tip = onMap(-a3, -b3, -c3);
        tip.x += static_cast<double>(map[3]);
        tip.y += static_cast<double>(map[7]);
        const std::array<Vec2, 4> edges = {
            onMap(-1.0, -1.0, 1.0), onMap(1.0, -1.0, 1.0), onMap(1.0, 1.0, 1.0), onMap(-1.0, 1.0, 1.0)};

        // On the map the pyramid is a wedge between its two outermost edges. There are none when it goes all the way
        // round, because the camera looks along the light.
        const Vec2* first = nullptr;
        const Vec2* last = nullptr;
        for (const Vec2& edge : edges)
        {
            const double edgeLength = length(edge);
            if (!std::isfinite(edgeLength) || !(edgeLength > 0.0))
            {
                return false;
            }
            bool allAfter = true;
            bool allBefore = true;
            for (const Vec2& other : edges)
            {
                const double turn = cross(edge, other);
                const double close = 1e-9 * edgeLength * length(other);
                allAfter = allAfter && turn >= -close;
                allBefore = allBefore && turn <= close;
            }
            if (allAfter) first = &edge;
            if (allBefore) last = &edge;
        }
        if (first == nullptr || last == nullptr || !std::isfinite(tip.x) || !std::isfinite(tip.y))
        {
            return false;
        }

        // The map, cut along both sides of the wedge.
        const double halfX = 1.0 + reachX;
        const double halfY = 1.0 + reachY;
        std::array<Vec2, 8> shape = {Vec2{-halfX, -halfY}, Vec2{halfX, -halfY}, Vec2{halfX, halfY}, Vec2{-halfX, halfY}};
        std::size_t corners = 4u;
        const auto cut = [&](const Vec2& side, double sign) noexcept {
            const std::array<Vec2, 8> from = shape;
            const std::size_t fromCorners = corners;
            corners = 0u;
            for (std::size_t i = 0u; i < fromCorners; ++i)
            {
                const Vec2& p = from[i];
                const Vec2& q = from[(i + 1u) % fromCorners];
                const double dp = sign * cross(side, Vec2{p.x - tip.x, p.y - tip.y});
                const double dq = sign * cross(side, Vec2{q.x - tip.x, q.y - tip.y});
                if (dp >= 0.0 && corners < shape.size())
                {
                    shape[corners++] = p;
                }
                if ((dp >= 0.0) != (dq >= 0.0) && corners < shape.size())
                {
                    const double t = dp / (dp - dq);
                    shape[corners++] = Vec2{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
                }
            }
        };
        cut(*first, 1.0);
        cut(*last, -1.0);
        for (std::size_t i = 0u; i < corners; ++i)
        {
            box.minX = std::min(box.minX, shape[i].x);
            box.minY = std::min(box.minY, shape[i].y);
            box.maxX = std::max(box.maxX, shape[i].x);
            box.maxY = std::max(box.maxY, shape[i].y);
        }
        return true;
    }

    // The smallest upright box round everything that the given cameras can read in one map. All matrices are row-major
    // and start from the same point; the map's is the one that the readers use.
    [[nodiscard]] inline MapPart partSeenBy(
        const std::array<float, 16>& map,
        std::size_t mapIndex,
        std::uint32_t mapTexels,
        const std::array<float, 16>* const* cameras,
        std::size_t cameraCount) noexcept
    {
        const std::int32_t texels = static_cast<std::int32_t>(mapTexels);
        const MapPart whole{0, 0, texels, texels};
        const double offset = kReaderOffsetMeters[std::min<std::size_t>(mapIndex, kReaderOffsetMeters.size() - 1u)];
        const auto perMeter = [&](std::size_t row) noexcept {
            const double x = map[row], y = map[row + 1u], z = map[row + 2u];
            return std::sqrt(x * x + y * y + z * z);
        };
        const double reachX = offset * perMeter(0u);
        const double reachY = offset * perMeter(4u);
        if (!std::isfinite(reachX) || !std::isfinite(reachY))
        {
            return whole;
        }
        MapBox box{};
        for (std::size_t i = 0u; i < cameraCount; ++i)
        {
            if (cameras[i] == nullptr || !addView(map, *cameras[i], reachX, reachY, box))
            {
                return whole;
            }
        }
        if (!(box.maxX >= box.minX) || !(box.maxY >= box.minY))
        {
            return MapPart{};
        }
        const auto texel = [&](double at) noexcept { return std::clamp(at, -1.0, 2.0) * static_cast<double>(texels); };
        const auto down = [&](double at) noexcept {
            return std::clamp(static_cast<std::int32_t>(std::floor(texel(at))) - kReaderFilterTexels, 0, texels);
        };
        const auto up = [&](double at) noexcept {
            return std::clamp(static_cast<std::int32_t>(std::ceil(texel(at))) + kReaderFilterTexels, 0, texels);
        };
        return MapPart{
            down(0.5 + 0.5 * (box.minX - reachX)),
            down(0.5 - 0.5 * (box.maxY + reachY)),
            up(0.5 + 0.5 * (box.maxX + reachX)),
            up(0.5 - 0.5 * (box.minY - reachY))};
    }
}
