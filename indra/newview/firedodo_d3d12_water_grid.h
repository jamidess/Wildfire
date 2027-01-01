// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)

// The surface that the waves move, and the maps of the land that stops them. Needs neither the viewer nor the
// graphics card, so the tests build exactly the mesh that the client draws.

#ifndef FIREDODO_D3D12_WATER_GRID_H
#define FIREDODO_D3D12_WATER_GRID_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace firedodo_d3d12_cutover
{
    // Three square grids inside each other around the camera. The further out, the longer between the corners, but
    // never so long that the waves of a storm (18 to 22 m) lose their shape. Outside them the water is flat.
    // The same numbers as kFiredodoSeaGrid in the water shaders. Half of a grid is a whole number of squares of the
    // next one, so where two grids meet they have the same corners.
    struct SeaGridLevel
    {
        int stepM = 1;
        int halfM = 0;
    };
    constexpr std::array<SeaGridLevel, 3> kSeaGridLevels = {{{1, 80}, {2, 160}, {4, 512}}};
    constexpr float kSeaGridHalfM = static_cast<float>(kSeaGridLevels.back().halfM);

    // A grid follows the camera in hops of two of its squares, so its corners stay where they are on the water.
    // anchorM: the camera, rounded down to a whole metre.
    constexpr int seaGridMiddleM(int anchorM, std::size_t level) noexcept
    {
        const int hop = 2 * kSeaGridLevels[level].stepM;
        const int rest = anchorM % hop;
        return anchorM - (rest < 0 ? rest + hop : rest);
    }

    struct SeaGridCorner
    {
        std::int16_t xM = 0;    // from the middle of its grid
        std::int16_t yM = 0;
        std::uint8_t level = 0u;
    };

    struct SeaGridMesh
    {
        std::vector<SeaGridCorner> corners;
        std::vector<std::uint32_t> indices;
    };

    // Water writes no depth, so what is far away has to be drawn first, wherever the camera looks: the outer grid
    // before the inner ones, and each grid as square rings from the outside in. Every ring is walked along its sides,
    // from the corners to the middle, and neighbours share their corners.
    inline SeaGridMesh buildSeaGridMesh()
    {
        SeaGridMesh mesh;
        for (std::size_t level = kSeaGridLevels.size(); level-- > 0u;)
        {
            const int step = kSeaGridLevels[level].stepM;
            const int n = kSeaGridLevels[level].halfM / step;
            const std::size_t across = static_cast<std::size_t>(2 * n + 1);
            constexpr std::uint32_t kNone = 0xFFFFFFFFu;
            std::vector<std::uint32_t> known(across * across, kNone);
            const auto corner = [&](int x, int y) -> std::uint32_t {
                std::uint32_t& at = known[static_cast<std::size_t>(y + n) * across + static_cast<std::size_t>(x + n)];
                if (at == kNone)
                {
                    at = static_cast<std::uint32_t>(mesh.corners.size());
                    mesh.corners.push_back(
                        {static_cast<std::int16_t>(x * step), static_cast<std::int16_t>(y * step), static_cast<std::uint8_t>(level)});
                }
                return at;
            };
            using Point = std::array<int, 2>;
            const auto triangle = [&](Point a, Point b, Point c) {
                const int turn = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
                const std::uint32_t first = corner(a[0], a[1]), second = corner(b[0], b[1]), third = corner(c[0], c[1]);
                mesh.indices.insert(mesh.indices.end(), {first, turn > 0 ? second : third, turn > 0 ? third : second});
            };
            // The next finer grid hops half as far as this one, so it lies in the middle or one square beside it. The
            // squares that it covers either way are left out here, and the pixels leave out the row that is left.
            const int inner = (level > 0u) ? kSeaGridLevels[level - 1u].halfM / step : 0;
            const auto square = [&](int x, int y) {
                if (x > -inner && x < inner && y > -inner && y < inner) return;
                triangle({x, y}, {x + 1, y}, {x + 1, y + 1});
                triangle({x, y}, {x + 1, y + 1}, {x, y + 1});
            };
            int ring = n - 1;
            if (level + 1u < kSeaGridLevels.size())
            {
                // Outermost: every other corner is left out along the edge, because the next grid has none there.
                for (int side = 0; side < 4; ++side)
                {
                    const auto at = [&](int along, int inwards) -> Point {
                        const int out = (side & 1) ? inwards - n : n - inwards;
                        return (side & 2) ? Point{out, along} : Point{along, out};
                    };
                    const auto pair = [&](int along) {
                        triangle(at(along, 0), at(along + 2, 0), at(along + 1, 1));
                        if (along > -n) triangle(at(along, 0), at(along, 1), at(along + 1, 1));
                        if (along + 2 < n) triangle(at(along + 2, 0), at(along + 2, 1), at(along + 1, 1));
                    };
                    for (int along = n - 2; along >= 0; along -= 2) pair(along);
                    for (int along = -n; along < 0; along += 2) pair(along);
                }
                --ring;
            }
            for (; ring >= 0; --ring)
            {
                for (const int rim : {ring, -ring - 1})
                {
                    for (int x = ring; x >= 0; --x) square(x, rim);
                    for (int x = -ring - 1; x < 0; ++x) square(x, rim);
                }
                for (const int rim : {ring, -ring - 1})
                {
                    for (int y = ring - 1; y >= 0; --y) square(rim, y);
                    for (int y = -ring; y < 0; ++y) square(rim, y);
                }
            }
        }
        return mesh;
    }

    // How high the land is, in two maps of 256x256 around the camera: one with a height for every metre, and one that
    // reaches further than the waves. SRV 8255u, slice 0 and 1. Where things lie in the sea there are two more, how much
    // they rise to the east and to the north for each metre in the first map (CSSeaLand).
    constexpr int kSeaLandTexels = 256;
    constexpr std::uint32_t kSeaLandLayers = 4u;
    constexpr std::array<float, 2> kSeaLandSpanM = {256.0f, 1280.0f};
    constexpr std::array<float, 2> kSeaLandHopM = {16.0f, 80.0f};

    struct SeaLandMap
    {
        std::array<double, 2> cornerGlobal{};   // south west corner, counted over the whole grid of regions (m)
        std::array<float, 2> corner{};          // the same in the region of the camera
        std::shared_ptr<const std::vector<float>> heights; // never changed once it is here, none = nothing is known
        std::uint64_t version = 0u;             // counted up whenever there are new heights
        std::uint32_t madeAtFrame = 0u;
        std::uint32_t regions = 0u;             // how many regions there were then
    };

    // What belongs to one picture of the sea, handed over from the thread that gathers it to the one that draws it
    struct SeaSurfaceFrame
    {
        bool moves = false;                     // the three grids are drawn
        std::array<float, 2> anchor{};          // the camera, rounded down to whole metres
        std::array<SeaLandMap, 2> land{};
    };
} // namespace firedodo_d3d12_cutover

#endif // FIREDODO_D3D12_WATER_GRID_H
