// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_outfit_hold_policy_internal.h
 * @brief Round 28b: pure rule that keeps an arriving avatar hidden until its outfit has loaded.
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace firedodo_d3d12_avatar_outfit_hold
{
// Round 28b. With generated avatar LODs there are no impostors and no loading markers, so an
// arriving avatar was drawn as soon as its cloud was released, often as a bare system body or with
// part of its outfit. Now it stays hidden (main view, mirrors, alpha and shadows) until its
// attachments have arrived and its draws have been complete for a few frames in a row, at most
// kMaxHoldSeconds after the first frame it was seen. Then it is shown with what it has. Only an
// arrival is held: once shown, an avatar is never hidden again while it stays in view.
// Round 37: the kMaxHoldSeconds clock starts when the avatar leaves the cloud. A cloud is never
// drawn, and in the R35 club 51 of the 97 timeout releases came while the avatar was still a
// cloud (44 of 147 avatars took longer than 30 s to load): those were shown the moment they
// rezzed, often as a bare system body, with no time left for their outfit.

inline constexpr double kMaxHoldSeconds = 30.0;
// Frames in a row with a complete main-view sample once the outfit data is complete.
inline constexpr std::uint32_t kStableSampleFrames = 12u;
// Once the outfit data is complete the avatar is shown after this many frames in view even
// without a complete sample (draws the sample cannot identify). Frames out of view do not count:
// an avatar that arrived behind the camera stays hidden until it has been drawn complete.
inline constexpr std::uint32_t kMaxSettleFrames = 90u;
// An avatar unseen this long, in seconds and in frames, has left; its next appearance is an
// arrival again. Both must pass, so a long hitch is not mistaken for a departure.
inline constexpr double kForgetSeconds = 5.0;
inline constexpr std::uint32_t kForgetFrames = 60u;

enum class Release : std::uint8_t
{
    None,     // still hidden, or shown earlier
    Complete, // outfit data complete and the sample complete kStableSampleFrames in a row
    Settled,  // outfit data complete for kMaxSettleFrames in view without a stable sample
    Timeout   // kMaxHoldSeconds after the first frame out of the cloud (Round 37)
};

struct HoldState
{
    bool seen = false;
    bool released = false;
    double firstSeenSec = 0.0;
    double lastSeenSec = 0.0;
    double outOfCloudSec = -1.0; // Round 37: start of the timeout clock, negative while a cloud
    std::uint32_t lastFrame = 0u;
    std::uint32_t settleFrames = 0u; // frames in view with complete outfit data
    std::uint32_t stableFrames = 0u; // frames in a row with a complete sample
};

// True when the avatar has been away long enough for its next frame to start a new arrival.
inline bool hasLeft(const HoldState& s, double nowSec, std::uint32_t frame) noexcept
{
    return s.seen && nowSec - s.lastSeenSec >= kForgetSeconds && frame - s.lastFrame >= kForgetFrames;
}

// Once per main-view frame and avatar, culled ones included. outfitDataComplete: the attachments
// and their meshes have arrived and every part was handed to this frame. inView: not culled.
// completeSample: this frame's main-view draws of the avatar were all identified. cloud: its
// appearance is not released yet (Round 37; the clock waits, and restarts after a relapse). Returns
// why the hold ended this frame; None while the avatar stays hidden and for one shown earlier.
inline Release updateHold(HoldState& s, double nowSec, std::uint32_t frame, bool outfitDataComplete, bool inView,
                          bool completeSample, bool cloud = false) noexcept
{
    if (!s.seen || hasLeft(s, nowSec, frame))
    {
        s = HoldState{};
        s.seen = true;
        s.firstSeenSec = nowSec;
    }
    const bool nextFrame = s.lastFrame != 0u && frame == s.lastFrame + 1u;
    s.lastFrame = frame;
    s.lastSeenSec = nowSec;
    if (s.released)
    {
        return Release::None;
    }
    if (cloud)
    {
        s.outOfCloudSec = -1.0;
        s.settleFrames = 0u;
        s.stableFrames = 0u;
        return Release::None;
    }
    if (s.outOfCloudSec < 0.0)
    {
        s.outOfCloudSec = nowSec;
    }
    if (!outfitDataComplete)
    {
        s.settleFrames = 0u;
        s.stableFrames = 0u;
    }
    else
    {
        if (inView)
        {
            ++s.settleFrames;
        }
        s.stableFrames = !(inView && completeSample) ? 0u
                       : (nextFrame && s.stableFrames != 0u) ? s.stableFrames + 1u
                                                             : 1u;
    }
    Release release = Release::None;
    if (s.stableFrames >= kStableSampleFrames)
    {
        release = Release::Complete;
    }
    else if (s.settleFrames >= kMaxSettleFrames)
    {
        release = Release::Settled;
    }
    else if (nowSec - s.outOfCloudSec >= kMaxHoldSeconds)
    {
        release = Release::Timeout;
    }
    s.released = release != Release::None;
    return release;
}

inline bool isHidden(const HoldState& s) noexcept
{
    return s.seen && !s.released;
}

// What the attachment side of an outfit still lacks (worldOutfitData, avatar_harvest.cpp), in
// the order it is checked.
enum class OutfitData : std::uint8_t
{
    Complete,
    Announced,    // an attachment in the simulator's list has not arrived
    Unbound,      // a received attachment is not bound to its joint yet
    NoList,       // no attachment list and no world attachment yet
    PendingMeshes // an attached mesh is still loading (hasPendingAttachedMeshes)
};

// Telemetry: the first unmet condition of a held avatar, in the order the hold checks them.
enum class HeldReason : std::uint8_t
{
    Cloud,          // appearance not released
    NoRecord,       // no crowd record yet
    IncompleteMesh, // the crowd record saw an incomplete mesh
    Levels,         // waiting for its generated levels
    Announced,
    Unbound,
    NoList,
    PendingMeshes,
    Offscreen,      // outfit data complete, not in view
    NoSample,       // in view, no complete main-view sample this frame
    Settling        // complete samples, fewer than kStableSampleFrames in a row so far
};
inline constexpr std::size_t kHeldReasonCount = 11u;

// The reason once the cloud, the crowd record and the generated levels are ready.
inline HeldReason heldReason(OutfitData data, bool inView, bool completeSample) noexcept
{
    switch (data)
    {
    case OutfitData::Announced:
        return HeldReason::Announced;
    case OutfitData::Unbound:
        return HeldReason::Unbound;
    case OutfitData::NoList:
        return HeldReason::NoList;
    case OutfitData::PendingMeshes:
        return HeldReason::PendingMeshes;
    case OutfitData::Complete:
        break;
    }
    return !inView ? HeldReason::Offscreen : !completeSample ? HeldReason::NoSample : HeldReason::Settling;
}
} // namespace firedodo_d3d12_avatar_outfit_hold
