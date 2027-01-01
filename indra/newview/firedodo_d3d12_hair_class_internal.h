// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_hair_class_internal.h
 * @brief Client-side hair classification from standard Second Life skeleton weights, baked texture
 *        indices, and attachment points (zero in-world tags; 100% Shared Experience / TPVP compliant).
 */

#pragma once

#include "firedodo_d3d12_skin_class_internal.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace firedodo_d3d12_hair_class
{
// Identifies avatar hair surfaces without any creator-authored or in-world flag:
//  - Rigged hair is classified primarily from actual per-face vertex weights (immune to Avastar /
//    Blender exporting all 26+ skeleton joints in mJointNames): meaningful weight on head/skull,
//    predominantly in the head/neck/chest/shoulder drape region, and not weighted to legs/pelvis/
//    wings/tails/sleeves or Bento facial organs.
//  - Unrigged mesh hair attaches to the standard SL Skull point (id == 2) so it tracks head turns.
//  - HairSolid surfaces additionally pass a GPU 2D Structure Tensor strand-coherence gate so smooth
//    helmets, caps, horns, glasses, and headphones never receive hair highlights.
enum class HairClass : std::uint8_t
{
    None      = 0u, // not hair (body skin, dresses/lace, wings, world geometry)
    HairCard  = 1u, // alpha-blend / hashed / 2-pass hair cards
    HairSolid = 2u, // solid/opaque head-rigged or Skull-attached hair mesh
};

enum class JointBucket : std::uint8_t
{
    Other        = 0u,
    HeadAnchor   = 1u, // mHead, mSkull, HEAD, mFaceRoot, mFaceForehead*
    UpperFlow    = 2u, // mNeck, mChest, mCollar*, mShoulder*, mTorso & fitted upper-drape bones
    FaceOrgan    = 3u, // Bento lips/jaw/nose/cheeks/tongue/eyelids/brows
    ExcludedBody = 4u, // Pelvis, legs, feet, wings, tails, forearms, wrists, hands
    EyeBall      = 5u, // Exact eyeball bones: mEyeLeft, mEyeRight, mFaceEyeAltLeft, mFaceEyeAltRight
    Teeth        = 6u, // Exact teeth bones: mFaceTeethUpper, mFaceTeethLower
};

// Standard SL attachment point IDs (avatar_lad.xml).
inline constexpr int kAttachPointSkull        = 2;
inline constexpr int kAttachPointLeftEyeball  = 15;
inline constexpr int kAttachPointRightEyeball = 16;
inline constexpr int kAttachPointAltLeftEye   = 50;
inline constexpr int kAttachPointAltRightEye  = 51;

constexpr bool isEyeAttachPoint(int attachPointId) noexcept
{
    return attachPointId == kAttachPointLeftEyeball ||
           attachPointId == kAttachPointRightEyeball ||
           attachPointId == kAttachPointAltLeftEye ||
           attachPointId == kAttachPointAltRightEye;
}

// Standard SL BAKED_HAIR index (EBakedTextureIndex::BAKED_HAIR == 5).
inline constexpr int kBakedHairIndex = 5;
inline constexpr int kBakedEyesIndex = 3;
inline constexpr int kBakedSkirtIndex = 4;

// Pure joint-name predicates (zero allocation, constexpr-friendly).
constexpr bool startsWith(std::string_view s, std::string_view prefix) noexcept
{
    return s.size() >= prefix.size() && s.substr(0u, prefix.size()) == prefix;
}

constexpr bool isHeadHairAnchorJoint(std::string_view jointName) noexcept
{
    return jointName == "mHead" ||
           jointName == "mSkull" ||
           jointName == "HEAD" ||
           jointName == "mFaceRoot" ||
           startsWith(jointName, "mFaceForehead");
}

constexpr bool isUpperHairFlowJoint(std::string_view jointName) noexcept
{
    return jointName == "mNeck" ||
           jointName == "NECK" ||
           jointName == "mChest" ||
           jointName == "CHEST" ||
           jointName == "mTorso" ||
           jointName == "TORSO" ||
           jointName == "UPPER_BACK" ||
           jointName == "LEFT_PEC" ||
           jointName == "RIGHT_PEC" ||
           jointName == "L_CLAVICLE" ||
           jointName == "R_CLAVICLE" ||
           jointName == "L_UPPER_ARM" ||
           jointName == "R_UPPER_ARM" ||
           startsWith(jointName, "mCollar") ||
           startsWith(jointName, "mShoulder");
}

constexpr bool isExcludedBodyOrLimbJoint(std::string_view jointName) noexcept
{
    return jointName == "mPelvis" ||
           jointName == "PELVIS" ||
           jointName == "BELLY" ||
           jointName == "BUTT" ||
           jointName == "L_UPPER_LEG" ||
           jointName == "R_UPPER_LEG" ||
           jointName == "L_LOWER_LEG" ||
           jointName == "R_LOWER_LEG" ||
           jointName == "L_FOOT" ||
           jointName == "R_FOOT" ||
           jointName == "L_HAND" ||
           jointName == "R_HAND" ||
           jointName == "L_LOWER_ARM" ||
           jointName == "R_LOWER_ARM" ||
           startsWith(jointName, "mHip") ||
           startsWith(jointName, "mKnee") ||
           startsWith(jointName, "mAnkle") ||
           startsWith(jointName, "mFoot") ||
           startsWith(jointName, "mToe") ||
           startsWith(jointName, "mWing") ||
           startsWith(jointName, "mTail") ||
           startsWith(jointName, "mHindLimb") ||
           startsWith(jointName, "mWrist") ||
           startsWith(jointName, "mHand") ||
           startsWith(jointName, "mElbow") ||
           startsWith(jointName, "UPPER_LEG") ||
           startsWith(jointName, "LOWER_LEG") ||
           startsWith(jointName, "FOOT");
}

constexpr bool isEyeBallJoint(std::string_view jointName) noexcept
{
    return jointName == "mEyeLeft" ||
           jointName == "mEyeRight" ||
           jointName == "mFaceEyeAltLeft" ||
           jointName == "mFaceEyeAltRight";
}

constexpr bool isTeethJoint(std::string_view jointName) noexcept
{
    return jointName == "mFaceTeethUpper" ||
           jointName == "mFaceTeethLower";
}

constexpr bool isFaceOrganJoint(std::string_view jointName) noexcept
{
    return startsWith(jointName, "mEye") ||
           startsWith(jointName, "mFaceEye") ||
           startsWith(jointName, "mFaceTeeth") ||
           startsWith(jointName, "mFaceTongue") ||
           startsWith(jointName, "mFaceLip") ||
           jointName == "mFaceJaw" ||
           startsWith(jointName, "mFaceNose") ||
           startsWith(jointName, "mFaceCheek");
}

constexpr JointBucket classifyJointBucket(std::string_view jointName) noexcept
{
    if (jointName.empty())
    {
        return JointBucket::Other;
    }
    if (isEyeBallJoint(jointName))
    {
        return JointBucket::EyeBall;
    }
    if (isTeethJoint(jointName))
    {
        return JointBucket::Teeth;
    }
    if (isHeadHairAnchorJoint(jointName))
    {
        return JointBucket::HeadAnchor;
    }
    if (isUpperHairFlowJoint(jointName))
    {
        return JointBucket::UpperFlow;
    }
    if (isExcludedBodyOrLimbJoint(jointName))
    {
        return JointBucket::ExcludedBody;
    }
    if (isFaceOrganJoint(jointName))
    {
        return JointBucket::FaceOrgan;
    }
    return JointBucket::Other;
}

struct RiggedJointSummary
{
    bool hasHeadAnchor = false;
    bool hasExcludedJoint = false;
    bool hasNonFaceOrganJoint = false;
    std::uint32_t faceOrganJointCount = 0u;
    std::uint32_t eyeBallJointCount = 0u;
    std::uint32_t teethJointCount = 0u;
    std::uint32_t totalJoints = 0u;

    constexpr void observe(std::string_view jointName) noexcept
    {
        if (jointName.empty())
        {
            return;
        }
        ++totalJoints;
        const JointBucket b = classifyJointBucket(jointName);
        if (b == JointBucket::HeadAnchor)
        {
            hasHeadAnchor = true;
            hasNonFaceOrganJoint = true;
        }
        else if (b == JointBucket::ExcludedBody)
        {
            hasExcludedJoint = true;
            hasNonFaceOrganJoint = true;
        }
        else if (b == JointBucket::EyeBall)
        {
            ++faceOrganJointCount;
            ++eyeBallJointCount;
        }
        else if (b == JointBucket::Teeth)
        {
            ++faceOrganJointCount;
            ++teethJointCount;
        }
        else if (b == JointBucket::FaceOrgan)
        {
            ++faceOrganJointCount;
        }
        else
        {
            hasNonFaceOrganJoint = true;
        }
    }

    constexpr bool isHairRigCandidate() const noexcept
    {
        // Must anchor to head/skull, never pull lower body/wings/tails/sleeves, and not be
        // a Bento facial head/organ sub-mesh (which binds 3+ jaw/lip/cheek/eye/nose joints).
        return hasHeadAnchor && !hasExcludedJoint && hasNonFaceOrganJoint && (faceOrganJointCount < 3u);
    }

    constexpr bool isEyeBallOnlyRig() const noexcept
    {
        return totalJoints > 0u && eyeBallJointCount == totalJoints;
    }

    constexpr bool isTeethOnlyRig() const noexcept
    {
        return totalJoints > 0u && teethJointCount == totalJoints;
    }
};

struct RiggedWeightSummary
{
    float headWeight = 0.0f;
    float upperFlowWeight = 0.0f;
    float faceOrganWeight = 0.0f;
    float excludedWeight = 0.0f;
    float eyeBallWeight = 0.0f;
    float teethWeight = 0.0f;
    float totalWeight = 0.0f;

    constexpr void add(JointBucket bucket, float weight) noexcept
    {
        if (weight <= 0.0f)
        {
            return;
        }
        totalWeight += weight;
        switch (bucket)
        {
            case JointBucket::HeadAnchor:   headWeight += weight; break;
            case JointBucket::UpperFlow:    upperFlowWeight += weight; break;
            case JointBucket::FaceOrgan:    faceOrganWeight += weight; break;
            case JointBucket::ExcludedBody: excludedWeight += weight; break;
            case JointBucket::EyeBall:
                faceOrganWeight += weight;
                eyeBallWeight += weight;
                break;
            case JointBucket::Teeth:
                faceOrganWeight += weight;
                teethWeight += weight;
                break;
            default: break;
        }
    }

    constexpr bool hasWeights() const noexcept
    {
        return totalWeight > 1e-4f;
    }

    constexpr bool isEyeBallRigCandidate() const noexcept
    {
        return hasWeights() && (eyeBallWeight >= totalWeight * 0.75f);
    }

    constexpr bool isTeethRigCandidate() const noexcept
    {
        return hasWeights() && (teethWeight >= totalWeight * 0.75f);
    }

    constexpr bool isHairRigCandidate() const noexcept
    {
        if (!hasWeights())
        {
            return false;
        }
        const float inv = 1.0f / totalWeight;
        const float headFrac = headWeight * inv;
        const float hairRegionFrac = (headWeight + upperFlowWeight) * inv;
        const float faceOrganFrac = faceOrganWeight * inv;
        const float excludedFrac = excludedWeight * inv;
        // Real rigged hair (even when exported with all 26+ Avastar joints in mJointNames) puts real
        // vertex weight on mHead/mSkull (down to ~4% on long back-draping locks), drapes primarily
        // across head/neck/chest/shoulders, and does not bind predominantly to pelvis/legs/wings/sleeves
        // or Bento facial organs. Shirts/tops never bind to mHead/mSkull (headFrac == 0).
        return (headFrac >= 0.04f) &&
               (hairRegionFrac >= 0.72f) &&
               (faceOrganFrac <= 0.25f) &&
               (excludedFrac <= 0.15f);
    }

    constexpr bool isUpperHairDrapeCandidate() const noexcept
    {
        if (!hasWeights())
        {
            return false;
        }
        const float inv = 1.0f / totalWeight;
        const float hairRegionFrac = (headWeight + upperFlowWeight) * inv;
        const float faceOrganFrac = faceOrganWeight * inv;
        const float excludedFrac = excludedWeight * inv;
        // Lower back-draping hair extension sub-meshes attached to Skull may weight purely to
        // mNeck/mChest/mTorso/mCollar/mShoulder (headFrac == 0) while keeping zero pelvis/limb/organ pull.
        return (hairRegionFrac >= 0.78f) &&
               (faceOrganFrac <= 0.25f) &&
               (excludedFrac <= 0.12f);
    }
};

// Unpacks SL TYPE_WEIGHT4 (<jointIndex>.<weight>) for one vertex into a RiggedWeightSummary.
// SL encodes 100% single-bone binds (common on short/medium rigged hair) as integer joint index (frac == 0).
inline void accumulatePackedWeight4(
    const float w4[4],
    const JointBucket* jointBuckets,
    std::size_t jointCount,
    RiggedWeightSummary& out) noexcept
{
    if (!jointBuckets || jointCount == 0u)
    {
        return;
    }
    const std::size_t maxJ = jointCount - 1u;
    std::size_t fallbackIdx0 = 0u;
    float sum = 0.0f;
    for (int k = 0; k < 4; ++k)
    {
        const float raw = (w4[k] > 0.0f && w4[k] < 1024.0f) ? w4[k] : 0.0f;
        const std::uint32_t jInt = static_cast<std::uint32_t>(raw);
        const std::size_t ji = std::min<std::size_t>(static_cast<std::size_t>(jInt), maxJ);
        if (k == 0)
        {
            fallbackIdx0 = ji;
        }
        const float wf = raw - static_cast<float>(jInt);
        if (wf > 1e-4f)
        {
            out.add(jointBuckets[ji], wf);
            sum += wf;
        }
    }
    if (sum <= 1e-5f)
    {
        out.add(jointBuckets[fallbackIdx0], 1.0f);
    }
}

constexpr HairClass classifyRiggedSurface(
    const RiggedJointSummary& joints,
    firedodo_d3d12_skin_class::SkinClass skinClass,
    int bakedIndex,
    bool isAlphaCard) noexcept
{
    if (bakedIndex == kBakedHairIndex)
    {
        return isAlphaCard ? HairClass::HairCard : HairClass::HairSolid;
    }
    if (skinClass == firedodo_d3d12_skin_class::SkinClass::Skin ||
        skinClass == firedodo_d3d12_skin_class::SkinClass::Eye ||
        bakedIndex == kBakedEyesIndex ||
        bakedIndex == kBakedSkirtIndex)
    {
        return HairClass::None;
    }
    if (joints.totalJoints == 0u)
    {
        // Rigged alpha card without resolved joint names: keep conservative hair-card fallback.
        return isAlphaCard ? HairClass::HairCard : HairClass::None;
    }
    if (!joints.isHairRigCandidate())
    {
        return HairClass::None;
    }
    return isAlphaCard ? HairClass::HairCard : HairClass::HairSolid;
}

constexpr HairClass classifyRiggedSurfaceWithWeights(
    const RiggedWeightSummary& weights,
    const RiggedJointSummary& joints,
    firedodo_d3d12_skin_class::SkinClass skinClass,
    int bakedIndex,
    bool isAlphaCard,
    int attachPointId = 0) noexcept
{
    if (bakedIndex == kBakedHairIndex)
    {
        return isAlphaCard ? HairClass::HairCard : HairClass::HairSolid;
    }
    if (skinClass == firedodo_d3d12_skin_class::SkinClass::Skin ||
        skinClass == firedodo_d3d12_skin_class::SkinClass::Eye ||
        bakedIndex == kBakedEyesIndex ||
        bakedIndex == kBakedSkirtIndex)
    {
        return HairClass::None;
    }
    if (weights.hasWeights())
    {
        const bool okHairRig = weights.isHairRigCandidate() ||
            (attachPointId == kAttachPointSkull && weights.isUpperHairDrapeCandidate());
        if (!okHairRig)
        {
            return HairClass::None;
        }
        return isAlphaCard ? HairClass::HairCard : HairClass::HairSolid;
    }
    return classifyRiggedSurface(joints, skinClass, bakedIndex, isAlphaCard);
}

constexpr HairClass classifyUnriggedAttachment(
    int attachPointId,
    firedodo_d3d12_skin_class::SkinClass skinClass,
    int bakedIndex,
    bool isAlphaCard) noexcept
{
    if (bakedIndex == kBakedHairIndex)
    {
        return isAlphaCard ? HairClass::HairCard : HairClass::HairSolid;
    }
    if (skinClass == firedodo_d3d12_skin_class::SkinClass::Skin ||
        skinClass == firedodo_d3d12_skin_class::SkinClass::Eye ||
        bakedIndex == kBakedEyesIndex ||
        bakedIndex == kBakedSkirtIndex)
    {
        return HairClass::None;
    }
    if (attachPointId != kAttachPointSkull)
    {
        return HairClass::None;
    }
    return isAlphaCard ? HairClass::HairCard : HairClass::HairSolid;
}

// Travels to shaders in metaPacked.x bits 5..6 (free on rigged draws and avatar attachments,
// which have no terrain region; bits 3..4 hold SkinClass).
inline constexpr std::uint32_t kPacketShift = 5u;
inline constexpr std::uint32_t kPacketMask  = 3u << kPacketShift;

constexpr std::uint32_t packetBits(HairClass hairClass) noexcept
{
    return (static_cast<std::uint32_t>(hairClass) & 3u) << kPacketShift;
}
}
