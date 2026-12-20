// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_part_dropout_internal.h
 * @brief Round 29: reasons of 3D avatar part dropouts (pure rules).
 */

#pragma once

#include <array>
#include <cstdint>

namespace firedodo_d3d12_avatar_part_dropout
{
// D3D12AvatarPartDropouts (mirrors_outlines.cpp) names a reason for every dropout when it starts.
// Until Round 29 a dropout without a rigged-data event in the 30 frames before it and without a
// suppression was "other". With generated LODs on, "other" rose from about 7 to about 61 per 600
// frames in the club, so four more reasons now split it. The Round 24 reasons keep precedence, so
// their counts stay comparable with earlier logs.
enum Cause : std::uint32_t
{
    Other = 0u,
    Compaction = 1u,  // rigOwnerDropoutCause (slice_cache.cpp): 1-4
    Evicted = 2u,
    ArenaFull = 3u,
    UploadCap = 4u,
    Suppressed = 5u,  // main-scene suppression by the policy
    LevelSwitch = 6u, // a generated LOD level switch repacked a slice of the owner
    GenWait = 7u,     // a slice of the owner waited for its generated levels
    SourceLod = 8u,   // an attachment of the owner changed its creator LOD (calcLOD)
    Unbuilt = 9u,     // a visible attachment face has no vertex buffer yet, or waits for a rebuild
    CauseCount = 10u
};

inline constexpr std::array<const char*, CauseCount> kCauseNames{
    "other", "compaction", "evicted", "arena-full", "upload-cap", "suppressed",
    "level-switch", "gen-wait", "source-lod", "unbuilt"};

// A level switch or a wait for generated levels explains a dropout that starts in the same frame
// or in the next two frames.
inline constexpr std::uint32_t kLevelEventWindowFrames = 2u;
// A creator LOD change rebuilds the mesh and repacks its slices over a few frames.
inline constexpr std::uint32_t kSourceLodWindowFrames = 10u;

inline constexpr std::uint32_t kNever = 0xffffffffu;

struct Inputs
{
    std::uint32_t rigCause = 0u;          // rigOwnerDropoutCause: 0 or 1-4
    bool suppressed = false;
    std::uint32_t framesSinceLevelSwitch = kNever;
    std::uint32_t framesSinceGenWait = kNever;
    std::uint32_t framesSinceSourceLod = kNever; // viewer frames (LLVOAvatar)
    bool unbuiltFace = false;             // only looked up when nothing before it matched
};

inline std::uint32_t framesSince(std::uint32_t eventFrame, std::uint32_t frame) noexcept
{
    return (eventFrame == 0u || eventFrame > frame) ? kNever : frame - eventFrame;
}

// The reason before the face walk; Other means the walk decides.
inline Cause classifyWithoutFaces(const Inputs& in) noexcept
{
    if (in.rigCause >= Compaction && in.rigCause <= UploadCap)
    {
        return static_cast<Cause>(in.rigCause);
    }
    if (in.suppressed)
    {
        return Suppressed;
    }
    if (in.framesSinceLevelSwitch <= kLevelEventWindowFrames)
    {
        return LevelSwitch;
    }
    if (in.framesSinceGenWait <= kLevelEventWindowFrames)
    {
        return GenWait;
    }
    if (in.framesSinceSourceLod <= kSourceLodWindowFrames)
    {
        return SourceLod;
    }
    return Other;
}

inline Cause classify(const Inputs& in) noexcept
{
    const Cause cause = classifyWithoutFaces(in);
    return (cause == Other && in.unbuiltFace) ? Unbuilt : cause;
}
} // namespace firedodo_d3d12_avatar_part_dropout
