// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace firedodo_impostor_viewer_detail
{
inline bool impostorExplicitOtherPerFacePrimDepthBackendAllowed(std::uint64_t armed,
    std::uint64_t current,std::uint64_t source) noexcept
{
    return armed && armed!=(std::numeric_limits<std::uint64_t>::max)() && armed==current && current==source;
}
// A two-root ordinary SIMPLE packet belongs only to the existing explicit
// depth owner. The source mode is checked separately once actual raster words exist.
inline bool impostorExplicitOtherPerFacePrimDepthRootsAllowed(bool simpleDepth,
    bool preserveDepth,std::size_t roots) noexcept
{
    return roots==1u || (roots==2u && simpleDepth && preserveDepth);
}
inline bool impostorExplicitOtherPerFacePrimDepthRootRasterAllowed(bool simpleDepth,
    bool preserveDepth,std::size_t roots,std::uint32_t mode,std::uint32_t viewport) noexcept
{
    return roots==1u || (roots==2u && simpleDepth && preserveDepth && mode==3u && viewport==0u);
}
// This permission belongs only to a fresh explicit depth-world request. The
// avatar's natural classification and actual source selection remain required.
inline bool impostorExplicitOtherPerFacePrimDepthRasterAllowed(bool perFacePrim,bool capability,
    bool self,bool natural,bool currentClaim,bool preserveDepth,std::uint32_t sourceRasterMode) noexcept
{
    return !perFacePrim || (capability && !self && natural && currentClaim && preserveDepth &&
        (sourceRasterMode==1u || sourceRasterMode==3u));
}
// Bind the actual selector words to the complete source extent. This is a word
// check only; the producer still selects the mode from all owned vertices.
// Both independently authorized families now share these selector words.
inline bool impostorExplicitOtherPerFacePrimDepthRasterSelectionAllowed(bool /*masked*/,
    std::uint32_t mode,std::uint32_t viewport,std::uint32_t width,std::uint32_t height) noexcept
{
    if(!width || width>512u || !height || height>512u) return false;
    return (mode==3u && viewport==0u) || (mode==1u && viewport==(width|(height<<10u)));
}
// Independent MASK permission: a mirrored lease alone does not identify its
// source raster. Authorize only the actual source mode of the fresh claim.
inline bool impostorExplicitOtherPerFacePrimMaskDepthRasterAllowed(bool perFacePrim,bool capability,
    bool self,bool natural,bool currentClaim,bool preserveDepth,std::uint32_t sourceRasterMode) noexcept
{
    return !perFacePrim || (capability && !self && natural && currentClaim && preserveDepth &&
        (sourceRasterMode==1u || sourceRasterMode==3u));
}

}
