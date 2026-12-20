// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_census_policy_internal.h
 * @brief Round 27: pure helpers of the avatar mesh LOD census (telemetry only).
 */

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace firedodo_d3d12_avatar_census
{
// Round 27 (measurement round). The census reads the mesh header of every attachment of the
// avatars in the roster and logs how large each creator LOD is, how much of an avatar would
// vanish at the lower LODs, how many meshes avatars share and how tall avatars are on screen.
// It changes no rendering. The numbers decide whether distant avatars can be drawn from the
// creators' lower LODs or need generated ones.

// LLMeshCostData estimates a LOD at max(bytes - 384, 16) / 16 triangles, so a LOD block of up
// to ~416 bytes (a placeholder triangle or nothing) gives at most 2 triangles.
inline constexpr float kEmptyLodEstTris = 2.0f;
// A LOD with less than this share of the high LOD's triangles is a stub (a blob at best).
inline constexpr float kStubLodShare = 0.01f;

enum class LodShape : std::uint8_t
{
    Unknown, // no mesh header yet
    Empty,   // the part disappears at this LOD
    Stub,    // under 1% of the high LOD
    Usable
};

inline constexpr LodShape classifyLod(float estTrisLod, float estTrisHigh) noexcept
{
    if (!(estTrisHigh > 0.0f)) return LodShape::Unknown;
    if (estTrisHigh <= kEmptyLodEstTris) return LodShape::Usable; // a tiny mesh is tiny at every LOD
    if (!(estTrisLod > kEmptyLodEstTris)) return LodShape::Empty;
    if (estTrisLod < kStubLodShare * estTrisHigh) return LodShape::Stub;
    return LodShape::Usable;
}

enum class CensusRep : std::uint8_t
{
    ThreeD,
    Impostor,
    Loading, // suppressed in the main view without a complete impostor (the crystal)
    Hidden,  // invisible or a jelly doll
    Count
};

inline constexpr CensusRep classifyRepresentation(bool hidden, bool suppressed3D, bool hasCompleteImpostor) noexcept
{
    if (hidden) return CensusRep::Hidden;
    if (!suppressed3D) return CensusRep::ThreeD;
    return hasCompleteImpostor ? CensusRep::Impostor : CensusRep::Loading;
}

// On-screen height in pixels of a billboard 2 * halfHeight metres tall at distMeters, for a
// vertical field of view fovY (radians) over viewHeightPx pixels. 0 when an input is unusable.
inline float projectedHeightPx(float halfHeight, float distMeters, float fovY, float viewHeightPx) noexcept
{
    if (!(halfHeight > 0.0f) || !(distMeters > 0.05f) || !(fovY > 0.0f) || !(fovY < 3.1f) || !(viewHeightPx > 0.0f))
    {
        return 0.0f;
    }
    return (2.0f * halfHeight / distMeters) * (viewHeightPx / (2.0f * std::tan(0.5f * fovY)));
}

inline constexpr std::size_t kHeightBucketCount = 5u; // <64, <128, <256, <512, >=512 px

inline constexpr std::uint32_t heightBucket(float px) noexcept
{
    return px < 64.0f ? 0u : px < 128.0f ? 1u : px < 256.0f ? 2u : px < 512.0f ? 3u : 4u;
}

inline constexpr std::size_t kAvatarTrisBucketCount = 6u; // <50k, <100k, <200k, <400k, <800k, >=800k

inline constexpr std::uint32_t avatarTrisBucket(float estTrisHigh) noexcept
{
    return estTrisHigh < 50000.0f    ? 0u
           : estTrisHigh < 100000.0f ? 1u
           : estTrisHigh < 200000.0f ? 2u
           : estTrisHigh < 400000.0f ? 3u
           : estTrisHigh < 800000.0f ? 4u
                                     : 5u;
}

// A census pass visits the avatars of one roster snapshot, a few per frame, and the next pass
// starts kPassIntervalFrames after the last one ended. A pass that found no other avatar (an empty
// region, or a roster still filling after arrival) is not logged and retries after
// kEmptyPassRetryFrames.
inline constexpr std::uint32_t kPassIntervalFrames = 600u;
inline constexpr std::uint32_t kEmptyPassRetryFrames = 60u;
inline constexpr std::uint32_t kMaxAvatarsPerFrame = 2u;
inline constexpr std::uint32_t kMaxObjectsPerFrame = 400u;
inline constexpr std::uint32_t kTopAvatars = 6u;

inline constexpr bool passDue(std::uint32_t frame, std::uint32_t lastPassEndFrame, bool lastPassFoundAvatars) noexcept
{
    const std::uint32_t interval = lastPassFoundAvatars ? kPassIntervalFrames : kEmptyPassRetryFrames;
    return lastPassEndFrame == 0u || frame < lastPassEndFrame || frame - lastPassEndFrame >= interval;
}

// Share in percent (rounded), 0 when the whole is 0.
inline long sharePct(double part, double whole) noexcept
{
    return whole > 0.0 ? std::lround(100.0 * part / whole) : 0L;
}
} // namespace firedodo_d3d12_avatar_census
