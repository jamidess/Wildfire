// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_skin_cadence_internal.h
 * @brief Round 28c: one skin cadence per avatar and frame (pure rules). Round 29: unrigged attachments
 *        keep the pose of the avatar's last refresh.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace firedodo_d3d12_avatar_skin_cadence
{
// Avatars that are not near re-skin their rigged parts and re-resolve their joint palette every
// few frames. Until Round 28c, five places each worked out that cadence for themselves: the
// drawinfo batch and the fast replay from the distance of the drawn object, the palette prep and
// the map replay from the avatar's distance, and the classic body from the decision's throttle
// alone. Parts of one avatar could then refresh on different frames, and an attachment (hair)
// lagged behind the body by up to seven frames. Now the crowd prepass works out one cadence per
// avatar and frame from these rules, and every site reads it.

// Setting FiredodoAvatarFullRateSkinning, or FIREDODO_AVATAR_FULL_RATE_SKINNING=1 in the
// environment: every avatar re-skins every frame (a diagnostic; defined in crowd_prepass.cpp).
bool fullRateSkinningRequested() noexcept;

inline constexpr std::uint32_t kCrowdRankThrottleMinActive = 20u; // ranked 3d avatars before static rank throttle kicks in
inline constexpr std::uint32_t kCrowdRankThrottleMinRank = 16u;   // top 16 closest avatars stay unthrottled by static rank
inline constexpr std::uint32_t kCrowdRankHalfRateMaxRank = 24u;   // ranks 16..23 within 20 m: cadence 2
inline constexpr std::size_t kManyDecisions = 25u;                // decisions (index 0 + self + 24 others)
inline constexpr float kFullRateDistSq = 400.0f;                  // 20 m
inline constexpr float kFullRateDistSqManyAvatars = 144.0f;       // 12 m
inline constexpr float kHalfRateDistSq = 1296.0f;                 // 36 m
// R117 (BUG-02): Animesh (LLControlAvatar) are never impostored in Firedodo; keep visible
// standalone animesh at full frame rate up to 64 m (4096 m^2) and attached animesh locked to
// their owner avatar's cadence (1 for self).
inline constexpr float kAnimeshFullRateDistSq = 4096.0f;         // 64 m
inline constexpr float kAnimeshHalfRateDistSq = 9216.0f;         // 96 m

struct AnimeshCadenceInput
{
    bool isControlAvatar = false;
    bool isAttachedToAvatar = false;
    bool attachedOwnerIsSelf = false;
    bool suppressed3D = false;
    bool visuallyMuted = false;
    bool culledOffFrustum = false;
    float distSq = 0.0f;
    std::uint32_t ownerSkinCadence = 1u;
};

inline bool shouldForceAnimeshFullRateUpdate(const AnimeshCadenceInput& in) noexcept
{
    if (!in.isControlAvatar || in.suppressed3D || in.visuallyMuted)
    {
        return false;
    }
    if (in.isAttachedToAvatar)
    {
        return in.attachedOwnerIsSelf || (in.ownerSkinCadence <= 1u);
    }
    return !in.culledOffFrustum && (!std::isfinite(in.distSq) || in.distSq <= kAnimeshFullRateDistSq);
}

inline std::uint32_t resolveAnimeshSkinCadence(
    const AnimeshCadenceInput& in,
    std::uint32_t fallbackCadence) noexcept
{
    if (!in.isControlAvatar || in.suppressed3D || in.visuallyMuted)
    {
        return fallbackCadence;
    }
    if (in.isAttachedToAvatar)
    {
        return in.attachedOwnerIsSelf ? 1u : std::max<std::uint32_t>(1u, in.ownerSkinCadence);
    }
    if (!in.culledOffFrustum && (!std::isfinite(in.distSq) || in.distSq <= kAnimeshFullRateDistSq))
    {
        return 1u;
    }
    if (!in.culledOffFrustum && in.distSq <= kAnimeshHalfRateDistSq)
    {
        return 2u;
    }
    return std::min<std::uint32_t>(std::max<std::uint32_t>(1u, fallbackCadence), 4u);
}

struct Input
{
    bool self = false;
    bool forceFullRate = false;        // setting FiredodoAvatarFullRateSkinning
    bool near3D = false;               // LLVOAvatar::isD3D12Near3D()
    float distSq = 0.0f;               // camera to the avatar, squared meters
    std::uint32_t throttleFrames = 1u; // the decision's throttle (distance, behind the camera, rank)
    std::uint32_t crowdRank = 0u;
    std::uint32_t active3DCrowd = 0u;  // ranked 3d avatars this frame
    std::size_t decisionCount = 0u;    // avatar decisions this frame, index 0 included
};

inline bool isCrowdRankThrottled(const Input& in) noexcept
{
    return !in.self && in.active3DCrowd >= kCrowdRankThrottleMinActive && in.crowdRank >= kCrowdRankThrottleMinRank;
}

inline float fullRateDistSq(std::size_t decisionCount) noexcept
{
    return decisionCount > kManyDecisions ? kFullRateDistSqManyAvatars : kFullRateDistSq;
}

// Self, a forced full rate, and avatars that are not rank throttled and are near (or at an
// unknown distance) re-skin every frame.
inline bool isFullRate(const Input& in) noexcept
{
    if (in.self || in.forceFullRate)
    {
        return true;
    }
    if (isCrowdRankThrottled(in))
    {
        return false;
    }
    return in.near3D || !std::isfinite(in.distSq) || in.distSq <= fullRateDistSq(in.decisionCount);
}

// Frames between refreshes (1 = every frame). Never below the decision's throttle.
inline std::uint32_t cadence(const Input& in) noexcept
{
    if (isFullRate(in))
    {
        return 1u;
    }
    std::uint32_t own = 0u;
    if (isCrowdRankThrottled(in))
    {
        own = (in.distSq <= kFullRateDistSq)
            ? ((in.crowdRank < kCrowdRankHalfRateMaxRank) ? 2u : 4u)
            : ((in.distSq <= kHalfRateDistSq) ? 4u : 8u);
    }
    else
    {
        own = (in.distSq <= kHalfRateDistSq) ? 2u : 4u;
    }
    return std::max(std::max<std::uint32_t>(1u, in.throttleFrames), own);
}

// Throttle for an avatar without a decision this frame, from its distance alone.
inline std::uint32_t fallbackThrottleFrames(float distSq) noexcept
{
    if (!(distSq > kFullRateDistSq))
    {
        return 1u; // includes an unknown distance
    }
    return (distSq <= kHalfRateDistSq) ? 2u : 4u;
}

// Spreads the refresh frames of different avatars. All parts of one avatar share it.
inline std::uint32_t avatarStagger(std::uintptr_t avatarAddress, std::uint32_t localId) noexcept
{
    return static_cast<std::uint32_t>((avatarAddress >> 6u) ^ static_cast<std::uintptr_t>(localId));
}

inline bool refreshesThisFrame(std::uint32_t cadenceFrames, std::uint32_t frame, std::uint32_t stagger) noexcept
{
    return cadenceFrames <= 1u || ((frame + stagger) % cadenceFrames) == 0u;
}

// Round 29: unrigged attachments (hair, hats and other prims fixed to a joint) follow the cadence.
// Between refreshes, rigged parts keep the world-space pose of the last refresh, while unrigged
// attachments were drawn from the live world matrix of their drawable every frame. On an avatar at
// cadence 4 the hair then moved on for three frames and the body caught up on the fourth. Now an
// unrigged attachment keeps the world matrix it had on the avatar's last refresh frame, for at most
// kMaxHeldPoseFrames frames and only while the avatar stays within 4 m of where it was then (a
// teleport or a region crossing draws live).
//
// Setting FiredodoAvatarHoldAttachmentPoses (on by default), or FIREDODO_AVATAR_HOLD_ATTACHMENT_POSES=0
// in the environment to turn it off at start (defined in crowd_prepass.cpp).
bool attachmentPoseHoldRequested() noexcept;

inline constexpr std::uint32_t kMaxHeldPoseFrames = 8u;
inline constexpr float kMaxHeldPoseOwnerMoveSq = 4.0f * 4.0f;

// A snapshot stays usable while its drawable is seen on consecutive frames (or again in the same
// frame, when a frame is recorded twice).
inline bool snapshotContinues(std::uint32_t seenFrame, std::uint32_t frame) noexcept
{
    return frame - seenFrame <= 1u;
}

// True when an unrigged attachment draws from the snapshot taken on the avatar's last refresh frame
// instead of its live world matrix. A refresh frame always draws live and takes a new snapshot.
inline bool holdsAttachmentPose(std::uint32_t cadenceFrames, std::uint32_t frame, std::uint32_t stagger,
                                bool haveSnapshot, std::uint32_t snapshotFrame, float ownerMoveSq) noexcept
{
    if (!haveSnapshot || refreshesThisFrame(cadenceFrames, frame, stagger) || !(ownerMoveSq <= kMaxHeldPoseOwnerMoveSq))
    {
        return false;
    }
    return frame - snapshotFrame < kMaxHeldPoseFrames;
}

// Counts for the [D3D12SkinCadence] window.
struct Window
{
    std::uint32_t frames = 0u;
    std::uint64_t avatarFrames = 0u;
    std::uint64_t byCadence[4]{}; // 1, 2, 4, 8 or more
    std::uint64_t rankThrottled = 0u;
    std::uint64_t forcedFrames = 0u;
    // Round 29: unrigged attachment drawables (a linkset root, or a child that moves on its own).
    std::uint64_t poseHolds = 0u;        // drawn from the snapshot of the last refresh frame
    std::uint64_t poseSnapshots = 0u;    // snapshots taken on a refresh frame
    std::uint64_t poseLive = 0u;         // between refreshes but drawn live (no snapshot yet, too old, moved)
    std::uint64_t poseRestoreSkips = 0u; // the matrix changed during the record and was left as found
    std::uint64_t poseHoldOffFrames = 0u;
};

inline std::size_t cadenceBucket(std::uint32_t cadenceFrames) noexcept
{
    if (cadenceFrames <= 1u)
    {
        return 0u;
    }
    if (cadenceFrames <= 2u)
    {
        return 1u;
    }
    return cadenceFrames <= 4u ? 2u : 3u;
}
} // namespace firedodo_d3d12_avatar_skin_cadence
