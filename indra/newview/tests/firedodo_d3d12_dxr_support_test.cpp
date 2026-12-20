// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_d3d12_dxr_support_internal.h"

using firedodo_d3d12::supportsInlineDxr;

static_assert(!supportsInlineDxr(D3D12_RAYTRACING_TIER_NOT_SUPPORTED, true, true, true),
              "An adapter without ray tracing cannot run inline DXR");
static_assert(!supportsInlineDxr(D3D12_RAYTRACING_TIER_1_0, true, true, true),
              "Tier 1.0 does not support the inline RayQuery shader");
static_assert(!supportsInlineDxr(D3D12_RAYTRACING_TIER_1_1, false, true, true),
              "The inline pass requires the SM 6.6 bindless shader path");
static_assert(!supportsInlineDxr(D3D12_RAYTRACING_TIER_1_1, true, false, true),
              "The inline pass requires ID3D12Device5");
static_assert(!supportsInlineDxr(D3D12_RAYTRACING_TIER_1_1, true, true, false),
              "The inline pass requires ID3D12GraphicsCommandList4");
static_assert(supportsInlineDxr(D3D12_RAYTRACING_TIER_1_1, true, true, true),
              "Tier 1.1 with the shader path and interfaces supports inline DXR");

#include "../firedodo_dxr_static_arena_policy.h"

namespace
{
using namespace firedodo_dxr_static;

constexpr std::array<float, 16> kLocalMatrix{
    1, 0, 0, -128,
    0, 1, 0, -65,
    0, 0, 1, -26,
    0, 0, 0, 1,
};
constexpr GeometryRange kWorldQuad{504576, 6, 84677, 4, 1};
static_assert(boundedRange(kWorldQuad, 84762, 504966), "A local world quad may share a terrain and water arena");
static_assert(!boundedRange({}, 84762, 504966), "Unpublished bytes cannot enter DXR");
static_assert(!boundedRange(kWorldQuad, 84680, 504966), "The index base needs its own complete local vertex span");
static_assert(!boundedRange(kWorldQuad, 84762, 504581), "The whole index span must have been uploaded");
static_assert(!boundedRange({504576, 6, -1, 4, 1}, 84762, 504966), "A negative base is unsupported");
static_assert(!boundedRange({0xFFFFFFFEu, 6, 0, 4, 1}, 84762, 0xFFFFFFFFu), "Do not wrap index ends");
static_assert(!boundedRange({0, 393219, 0, 4, 1}, 84762, 504966), "Bound build work per BLAS");

constexpr bool transformsAreWorldSpace()
{
    constexpr std::array<float, 3> origin{128, 65, 26};
    std::array<float, 12> atStart{};
    std::array<float, 12> moved{};
    auto movedRelative = kLocalMatrix;
    movedRelative[3] = -124;
    if (!worldTransform(kLocalMatrix, origin, atStart) || !worldTransform(movedRelative, origin, moved))
        return false;
    movedRelative[0] = 0;
    return atStart[3] == 0 && atStart[7] == 0 && moved[3] == 4 &&
        !worldTransform(movedRelative, origin, atStart);
}
static_assert(transformsAreWorldSpace(), "Live instance pose, camera origin and singular transform handling");

static_assert(!fenceHasRetired(19, 20) && fenceHasRetired(20, 20),
              "A producer may not overwrite an instance slice still used by a prior submission");

constexpr bool versionsAndFences()
{
    int vertexAllocation = 0;
    int indexAllocation = 0;
    BlasHistory history;
    const GeometryKey first{&vertexAllocation, &indexAllocation, 4, 6, nextContentRevision(0, true)};
    const GeometryKey edited{&vertexAllocation, &indexAllocation, 4, 6,
        nextContentRevision(first.contentRevision, true)};
    const GeometryKey newOwner{&vertexAllocation, &indexAllocation, 4, 6,
        nextContentRevision(edited.contentRevision, true)};
    if (history.reusable(first) || !history.canOverwrite(0))
        return false;
    history.noteExecuted(first, 11, true);
    auto differentIndex = first;
    auto differentVertex = first;
    differentIndex.firstIndex = 3;
    differentVertex.baseVertex = 4;
    if (!history.reusable(first) || history.reusable(edited) || history.reusable(differentIndex) ||
        history.reusable(differentVertex) || history.canOverwrite(10))
        return false;

    // Reading the same submitted revision is legal and extends its lifetime.
    history.noteExecuted(first, 12, true);
    if (!history.reusable(first) || history.canOverwrite(11) || !history.canOverwrite(12))
        return false;

    history.noteExecuted(edited, 13, false);
    if (history.reusable(first) || history.reusable(edited) || history.canOverwrite(12))
        return false;

    // A later same-queue signal can retire even work after a failed signal.
    if (!history.canOverwrite(14) || history.canOverwrite((std::numeric_limits<std::uint64_t>::max)()))
        return false;
    history.noteExecuted(edited, 15, true);
    if (!history.reusable(edited) || history.reusable(newOwner) || history.canOverwrite(14))
        return false;
    history.invalidate();
    return !history.reusable(edited) && !history.canOverwrite(14) && history.canOverwrite(15) &&
        nextContentRevision(newOwner.contentRevision, false) == newOwner.contentRevision;
}
static_assert(versionsAndFences(), "Use the exact submitted arena revision and the last consumer's retirement");
} // namespace
