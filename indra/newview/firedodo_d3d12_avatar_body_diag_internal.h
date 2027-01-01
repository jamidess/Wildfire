// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_body_diag_internal.h
 * @brief Round 37: the classic body of shown avatars ([D3D12AvatarBody]) and late linkset children.
 *
 * In the R35 club some avatars stayed in the classic ("Linden") body and some showed it under
 * their mesh body ("missing alpha"), and no log line could tell which. The classic body counts
 * as healthy 3D draws everywhere, so the outfit hold samples it here instead: which classic parts
 * are visible, which of them a worn bakes-on-mesh face should hide, and which bakes have no alpha.
 */

#pragma once

#include <cstddef>
#include <cstdint>

class LLUUID;
class LLViewerObject;
class LLVOAvatar;

namespace firedodo_d3d12_avatar_body_diag
{
// Classic body parts: the mesh joints that updateMeshVisibility hides for a bakes-on-mesh face.
inline constexpr std::uint32_t kBodyHead = 1u << 0; // head and eyelashes
inline constexpr std::uint32_t kBodyUpper = 1u << 1;
inline constexpr std::uint32_t kBodyLower = 1u << 2;
inline constexpr std::uint32_t kBodyEyes = 1u << 3;
inline constexpr std::uint32_t kBodyHair = 1u << 4;
inline constexpr std::uint32_t kBodySkirt = 1u << 5;
inline constexpr std::uint32_t kBodyTorso = kBodyUpper | kBodyLower;

struct BodySample
{
    std::uint32_t visible = 0u;     // parts whose classic joint is visible
    std::uint32_t bakesOnMesh = 0u; // parts whose bake a worn face shows (they should be hidden)
    std::uint32_t opaqueBake = 0u;  // visible head/upper/lower parts whose bake has no alpha channel
    std::uint32_t roots = 0u;       // world attachments
    std::uint32_t riggedRoots = 0u; // world attachments with a rigged mesh
    bool announcedMissing = false;  // an attachment in the simulator's list has not arrived
};

enum class BodyState : std::uint8_t
{
    Fine,
    BodyUnderMesh,    // torso joints visible under rigged attachments, bake with alpha (an alpha layer may hide it)
    OpaqueUnderMesh,  // the same with a bake without alpha: the classic body is drawn under the mesh
    StaleHide,        // a worn bakes-on-mesh face should hide a visible part (hide flags not refreshed)
    AnnouncedMissing, // shown while an announced attachment has not arrived (a mesh body may be one)
};
inline constexpr std::size_t kBodyStateCount = 5u;

inline const char* bodyStateName(BodyState state) noexcept
{
    switch (state)
    {
    case BodyState::BodyUnderMesh:
        return "body-under-mesh";
    case BodyState::OpaqueUnderMesh:
        return "opaque-under-mesh";
    case BodyState::StaleHide:
        return "stale-hide";
    case BodyState::AnnouncedMissing:
        return "announced-missing";
    case BodyState::Fine:
        break;
    }
    return "fine";
}

// The worst finding first.
inline BodyState classifyBody(const BodySample& b) noexcept
{
    if (b.announcedMissing)
    {
        return BodyState::AnnouncedMissing;
    }
    if ((b.visible & b.bakesOnMesh) != 0u)
    {
        return BodyState::StaleHide;
    }
    const std::uint32_t torso = b.visible & kBodyTorso;
    if (torso != 0u && b.riggedRoots != 0u)
    {
        return (b.opaqueBake & torso) != 0u ? BodyState::OpaqueUnderMesh : BodyState::BodyUnderMesh;
    }
    return BodyState::Fine;
}

// States worth a [D3D12AvatarBody] line again while they last (BodyUnderMesh is often an alpha
// layer at work and is only logged when it starts).
inline bool bodyStateRepeats(BodyState state) noexcept
{
    return state == BodyState::OpaqueUnderMesh || state == BodyState::StaleHide ||
        state == BodyState::AnnouncedMissing;
}

// Round 38: why an announced world attachment (the simulator's list, mSimAttachments) is not at
// its point. In the R37 club avatars stayed in the classic body because their announced
// attachments never arrived, and no line could tell where they were.
enum class MissingAttachment : std::uint8_t
{
    NotSent,     // no object with the id: the simulator has not sent it
    Killed,      // no object with the id, and a KillObject took an attachment with the id from the avatar
    Orphan,      // the object arrived and waits for its parent (findOrphans)
    Pending,     // attached, waits for its drawable (mPendingAttachment)
    Dead,        // the object is dead
    OtherPoint,  // attached to this avatar at another point than announced
    OtherAvatar, // attached to another avatar
    Unattached,  // alive and not attached to an avatar
};
inline constexpr std::size_t kMissingAttachmentCount = 8u;

struct MissingAttachmentFacts
{
    bool known = false;             // an object with the id (object or inventory item id) exists
    bool dead = false;
    bool orphaned = false;
    bool pending = false;           // in the avatar's mPendingAttachment
    bool attachedHere = false;      // its parent chain ends at this avatar
    bool attachedElsewhere = false; // its parent chain ends at another avatar
    bool killed = false;            // a KillObject took an attachment with the id from this avatar
};

inline MissingAttachment classifyMissingAttachment(const MissingAttachmentFacts& f) noexcept
{
    if (!f.known)
    {
        return f.killed ? MissingAttachment::Killed : MissingAttachment::NotSent;
    }
    if (f.dead)
    {
        return MissingAttachment::Dead;
    }
    if (f.pending)
    {
        return MissingAttachment::Pending;
    }
    if (f.orphaned)
    {
        return MissingAttachment::Orphan;
    }
    if (f.attachedHere)
    {
        return MissingAttachment::OtherPoint;
    }
    return f.attachedElsewhere ? MissingAttachment::OtherAvatar : MissingAttachment::Unattached;
}

inline const char* missingAttachmentName(MissingAttachment m) noexcept
{
    switch (m)
    {
    case MissingAttachment::Killed:
        return "killed";
    case MissingAttachment::Orphan:
        return "orphan";
    case MissingAttachment::Pending:
        return "pending";
    case MissingAttachment::Dead:
        return "dead";
    case MissingAttachment::OtherPoint:
        return "other-point";
    case MissingAttachment::OtherAvatar:
        return "other-avatar";
    case MissingAttachment::Unattached:
        return "unattached";
    case MissingAttachment::NotSent:
        break;
    }
    return "not-sent";
}

// Round 38: process_kill_object is about to kill object. Counts the kill of another avatar's world
// attachment (its root; child prims are not counted), per avatar with the last killed ids. Main
// thread.
void noteKillObject(LLViewerObject& object);
// Whether one of the avatar's last kills was of this attachment (object or inventory item id). Kills from before the
// avatar left and came back do not count. Main thread.
bool wasAttachmentKilled(const LLVOAvatar& avatar, const LLUUID& id);

// Round 39: attachObject attached a world attachment to another avatar, avatarAgeSec seconds after
// its LLVOAvatar was made (debugGetExistenceTimeElapsedF32). Counted per avatar with the ages at
// the first and the last ([D3D12AvatarBody] attArrived, attFirstAgeSec, attLastAgeSec); a younger
// age than the last one starts a new record (the avatar was made again). Main thread.
void noteAttachmentArrived(const LLUUID& avatarId, float avatarAgeSec);

// Round 39: a non-rigged world attachment drawn at least this far from where its joint puts it is
// loose ([D3D12AvatarLoose]). In the R38 club asoksg's non-rigged hair hung loose from the head.
// idleUpdateMisc moves attachment drawables only on a detailed update, so an update that skips
// them while the skeleton moves leaves them where they were.
inline constexpr float kLooseAttachmentMeters = 0.25f;
inline bool attachmentLoose(float offsetMeters) noexcept
{
    return offsetMeters >= kLooseAttachmentMeters;
}

// Round 41: exclude attachments whose root drawable transform SL intentionally skips moving:
// offscreen avatars (idleUpdateMisc skips small attachments when !visible), rigged-child linksets
// (unrigged root prim with LLDrawable::RIGGED | RIGGED_CHILD skips updateMove when !bbox_changed,
// which caused the R39 Right Hand false positives), and animesh (driven by LLControlAvatar).
inline bool shouldCheckLooseAttachment(
    bool avatarVisible,
    bool rootIsRiggedMesh,
    bool drawableHasRiggedState,
    bool rootIsAnimatedObject) noexcept
{
    return avatarVisible && !rootIsRiggedMesh && !drawableHasRiggedState && !rootIsAnimatedObject;
}

// Round 73: Mixed rigged+unrigged attachment linksets (LLDrawable::RIGGED_CHILD or rigged root
// with unrigged child prims) must still update the root drawable's world matrix so unrigged hair
// and head accessories follow head motion even when the avatar's overall AABB changes < 5 cm.
inline bool shouldUpdateAttachmentDrawableMove(
    bool attachmentSelected,
    bool drawableIsRiggedOrRiggedChild,
    bool bboxChanged,
    bool hasUnriggedPrimInLinkset) noexcept
{
    return attachmentSelected || !drawableIsRiggedOrRiggedChild || bboxChanged || hasUnriggedPrimInLinkset;
}

// Round 73: Detect both position offset and rotation drift (>= ~20 deg, cos(10 deg) ~= 0.9848f)
// on unrigged attachments so frozen head-hair rotation is also diagnosed cleanly.
inline constexpr float kLooseAttachmentRotDotMin = 0.9848f;
inline bool attachmentTransformLoose(float offsetMeters, float absRotDot) noexcept
{
    return attachmentLoose(offsetMeters) || (absRotDot >= 0.0f && absRotDot < kLooseAttachmentRotDotMin);
}

// True when a face of the object shows a baked avatar texture (IMG_USE_BAKED_*), as its texture or
// as the base color of its GLTF material.
bool hasBakedTextureFace(const LLViewerObject& object);
// findOrphans gave an attachment of the avatar late children with such faces. Refreshes the body
// hide flags (updateMeshVisibility), which nothing did for an adopted child: the stock code only
// refreshes them when the attachment is attached, a face texture changes or a mesh loads.
void refreshBodyAfterOrphanAdoption(LLVOAvatar& avatar);
// Classic parts whose joints are visible (the flags updateMeshVisibility sets).
std::uint32_t visibleBodyParts(const LLVOAvatar& avatar);
} // namespace firedodo_d3d12_avatar_body_diag
