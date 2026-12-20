// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstdint>

namespace firedodo_impostor_viewer_detail
{
// The generic planar warm owner may adopt an exact pending producer. This
// independent per-face profile always owns one fresh claimed source instead.
inline bool impostorExplicitOtherPerFacePrimPlanarFreshRequestAllowed(bool planar,
    bool preserveDepth,bool pendingIdentityPresent,std::uint64_t pendingSourceFrame) noexcept
{
    return !planar || (!preserveDepth && !pendingIdentityPresent && !pendingSourceFrame);
}

// Source camera metadata remains enabled. The planar request and its executed
// main billboard alone omit depth reconstruction; they do not select a raster.
inline bool impostorExplicitOtherPerFacePrimPlanarRasterAllowed(bool perFacePrim,bool capability,
    bool self,bool natural,bool currentClaim,bool preserveDepth,std::uint32_t mode,
    std::uint32_t viewport,std::uint32_t width,std::uint32_t height) noexcept
{
    return !perFacePrim || (capability && !self && natural && currentClaim && !preserveDepth &&
        width && width<=512u && height && height<=512u &&
        ((mode==1u && !(height&1u) && viewport==(width|(height<<10u))) || (mode==3u && viewport==0u)));
}
// Both MASK modes are canonical and mirrored, so neither borrows SIMPLE's
// even-height Quad row restriction. Actual selector words remain independent.
inline bool impostorExplicitOtherPerFacePrimMaskPlanarRasterAllowed(bool perFacePrim,bool capability,
    bool self,bool natural,bool currentClaim,bool preserveDepth,std::uint32_t mode,
    std::uint32_t viewport,std::uint32_t width,std::uint32_t height) noexcept
{
    return !perFacePrim || (capability && !self && natural && currentClaim && !preserveDepth &&
        width && width<=512u && height && height<=512u &&
        ((mode==1u && viewport==(width|(height<<10u))) || (mode==3u && viewport==0u)));
}
}
