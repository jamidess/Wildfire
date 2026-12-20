// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace firedodo_d3d12_avatar_impostor
{

inline constexpr float kNonSelfRiggedMidLodFloorMaxDistMeters = 48.0f;
inline constexpr float kNonSelfUnriggedLodFloorMaxDistMeters = 48.0f;
inline constexpr float kNonSelfRiggedLod2UpperClampDistMeters = 16.0f;
inline constexpr float kNonSelfRiggedLod2UpperClampHysteresisDistMeters = 18.0f;

// RC-1 + Wave D Bug 4: Smart camera-distance non-self rigged LOD bounds.
// - Within 16m (18m hysteresis when already at LOD 3) or near-3D: never upper-clamped (full LOD 3).
// - Beyond 16m: clamp upper LOD at most to LOD 2 (NEVER LOD 0/1 where creator mesh parts vanish)
//   so distant club avatars do not explode the crowd vertex budget or RiggedArena (746 MB cap).
// - Safe lower floors (>= 2 within 48m, >= 1 beyond 48m) preserve heads/hair/clothes at distance.
inline constexpr int32_t computeNonSelfRiggedAttachmentLod(
    int32_t stockDetail,
    float avatarDistanceMeters,
    bool isNear3D,
    int32_t prevLod = -1) noexcept
{
    if (isNear3D)
    {
        return 3;
    }
    const int32_t minLod = (avatarDistanceMeters <= kNonSelfRiggedMidLodFloorMaxDistMeters) ? 2 : 1;
    const float lod2ClampDist = (prevLod >= 3)
        ? kNonSelfRiggedLod2UpperClampHysteresisDistMeters
        : kNonSelfRiggedLod2UpperClampDistMeters;
    const int32_t maxLod = (avatarDistanceMeters > lod2ClampDist) ? 2 : 3;
    return std::clamp(stockDetail, minLod, maxLod);
}

inline constexpr float kCameraDetachedFromSelfDistSq = 36.0f;          // 6m detached/behind threshold
inline constexpr float kCameraFarFollowFromSelfDistSq = 16.0f * 16.0f; // 16m hard detached threshold
inline constexpr float kSelfProximityRankPriorityDistSq = 8.0f * 8.0f; // 8m around selfAnchor always prioritized
inline constexpr float kSelfProximityFloorDistMeters = 4.5f;
inline constexpr float kSelfProximity3DFloorDistSq =
    kSelfProximityFloorDistMeters * kSelfProximityFloorDistMeters;       // 4.5m hard 3D floor around selfAnchor
inline constexpr uint32_t kSelfProximityMaxExtraSlots = 2u;
inline constexpr uint32_t kImpostorModeHysteresisRankMargin = 2u;
inline constexpr float kImpostorModeHysteresisDistMeters = 1.5f;
inline constexpr uint32_t kImpostorModeHysteresisDwellFrames = 30u;

// Wave D Bug 4 + Wave S: Rank avatars by min(camDistSq, selfDistSq) whenever within 8m of
// selfAnchor (even if cameraDetachedFromSelf / Alt-orbit / zoomed out >16m), or during normal
// 3rd-person follow. Beyond 8m from selfAnchor when camera is detached/zoomed away, rank by camDistSq.
inline constexpr float computeAvatarCrowdRankDistSq(
    float camDistSq,
    float selfDistSq,
    bool hasSelfAnchor,
    float camToSelfDistSq,
    bool cameraFocusedOnAvatar,
    bool selfBehindCamera = false) noexcept
{
    if (!hasSelfAnchor)
    {
        return camDistSq;
    }
    if (selfDistSq <= kSelfProximityRankPriorityDistSq)
    {
        return (camDistSq < selfDistSq) ? camDistSq : selfDistSq;
    }
    const bool cameraDetachedFromSelf =
        !cameraFocusedOnAvatar ||
        (camToSelfDistSq > kCameraFarFollowFromSelfDistSq) ||
        (camToSelfDistSq > kCameraDetachedFromSelfDistSq && selfBehindCamera);
    if (cameraDetachedFromSelf)
    {
        return camDistSq;
    }
    return (camDistSq < selfDistSq) ? camDistSq : selfDistSq;
}

struct CrowdImpostorHysteresisInput
{
    uint32_t crowdRank = 0u;
    uint32_t effectiveMaxNonImpostors = 16u;
    float rankDistMeters = 0.0f;
    float cutoffBoundaryDistMeters = 0.0f;
    bool hasSelfAnchor = false;
    float selfDistSq = 0.0f;
    uint32_t selfProximityExtraUsed = 0u;
    bool wasImpostorMode = false;
    bool hasModeHistory = false;
    uint32_t frameNum = 0u;
    uint32_t lastModeChangeFrame = 0u;
    bool defer3DReentryOneFrame = false;
};

struct CrowdImpostorHysteresisResult
{
    bool wantImpostor = false;
    bool usedSelfProximityExtraSlot = false;
};

// Wave S: Hard self-proximity 3D floor (<=4.5m from selfAnchor, up to +2 extra slots) plus
// rank/distance hysteresis (2 ranks OR >=1.5m distance margin + >=30-frame dwell) to prevent
// rank-boundary impostor flickering and nearby impostor popups right next to self.
inline constexpr CrowdImpostorHysteresisResult evaluateCrowdImpostorHysteresis(
    const CrowdImpostorHysteresisInput& in) noexcept
{
    if (in.defer3DReentryOneFrame)
    {
        return CrowdImpostorHysteresisResult{true, false};
    }
    const bool withinSelfFloor = in.hasSelfAnchor && (in.selfDistSq <= kSelfProximity3DFloorDistSq);
    if (withinSelfFloor)
    {
        if (in.crowdRank < in.effectiveMaxNonImpostors)
        {
            return CrowdImpostorHysteresisResult{false, false};
        }
        if (in.selfProximityExtraUsed < kSelfProximityMaxExtraSlots)
        {
            return CrowdImpostorHysteresisResult{false, true};
        }
    }
    if (!in.hasModeHistory)
    {
        return CrowdImpostorHysteresisResult{
            (in.crowdRank >= in.effectiveMaxNonImpostors),
            false};
    }
    const bool dwellElapsed =
        (in.frameNum < in.lastModeChangeFrame) ||
        ((in.frameNum - in.lastModeChangeFrame) >= kImpostorModeHysteresisDwellFrames);
    if (!dwellElapsed)
    {
        return CrowdImpostorHysteresisResult{in.wasImpostorMode, false};
    }
    if (in.wasImpostorMode)
    {
        if (in.crowdRank >= in.effectiveMaxNonImpostors)
        {
            return CrowdImpostorHysteresisResult{true, false};
        }
        const bool rankMarginMet = (in.effectiveMaxNonImpostors <= kImpostorModeHysteresisRankMargin)
            ? (in.crowdRank == 0u)
            : (in.crowdRank + kImpostorModeHysteresisRankMargin <= in.effectiveMaxNonImpostors);
        const bool distMarginMet =
            (in.rankDistMeters + kImpostorModeHysteresisDistMeters) <= in.cutoffBoundaryDistMeters;
        return CrowdImpostorHysteresisResult{!(rankMarginMet || distMarginMet), false};
    }
    if (in.crowdRank < in.effectiveMaxNonImpostors)
    {
        return CrowdImpostorHysteresisResult{false, false};
    }
    const bool rankMarginMet =
        in.crowdRank >= (in.effectiveMaxNonImpostors + kImpostorModeHysteresisRankMargin);
    const bool distMarginMet =
        in.rankDistMeters >= (in.cutoffBoundaryDistMeters + kImpostorModeHysteresisDistMeters);
    return CrowdImpostorHysteresisResult{(rankMarginMet || distMarginMet), false};
}

// R122: Avatars zoomed directly in front of the camera (<= 4.5 m) jump ahead of older
// outer-ring (4.5-8 m) or self-anchor waiters in promotion, wake, and upload order.
inline constexpr float kCameraCoreZoomPriorityDistSq = kSelfProximity3DFloorDistSq;

inline constexpr bool isCameraCoreZoom3DAvatar(
    bool culledOffFrustum,
    float camDistSq) noexcept
{
    return !culledOffFrustum && (camDistSq <= kCameraCoreZoomPriorityDistSq);
}

struct NearPromotionOrderKey
{
    bool isCameraCoreZoom = false; // waiting/promoting in-frustum & camera distSq <= 4.5m^2
    float cameraDistSq = 0.0f;
    uint32_t promotionAge = 0u;
    uint32_t crowdRank = 0u;
};

inline constexpr bool nearPromotionOrderBefore(
    const NearPromotionOrderKey& a,
    const NearPromotionOrderKey& b) noexcept
{
    if (a.isCameraCoreZoom != b.isCameraCoreZoom)
    {
        return a.isCameraCoreZoom;
    }
    if (a.isCameraCoreZoom)
    {
        if (a.cameraDistSq != b.cameraDistSq)
        {
            return a.cameraDistSq < b.cameraDistSq;
        }
        return a.crowdRank < b.crowdRank;
    }
    if (a.promotionAge != b.promotionAge)
    {
        return a.promotionAge > b.promotionAge;
    }
    return a.crowdRank < b.crowdRank;
}

// R122: Pass-3 arena emergency eviction (only invoked when Pass 1 + Pass 2 still
// cannot satisfy a visible 3D allocation): release remaining off-frustum slices
// outside the immediate 4.5 m camera core (sorted farthest from camera first),
// while never touching in-frustum avatars or staged first-bake slices.
inline constexpr bool shouldEmergencyReleaseAnyOffFrustumRigSlice(
    bool allowAnyOffFrustumFallback,
    bool keepsStagedBakeSlice,
    bool culledOffFrustum,
    float camDistSq) noexcept
{
    return allowAnyOffFrustumFallback &&
           !keepsStagedBakeSlice &&
           culledOffFrustum &&
           (camDistSq > kCameraCoreZoomPriorityDistSq);
}

// Steg 2C: Safe settled-impostor idle CPU throttle (default ON, disable via FIREDODO_D3D12_IMPOSTOR_IDLE_THROTTLE=0).
inline constexpr uint32_t kSettledImpostorIdleThrottleCadence = 8u;

inline constexpr bool parseImpostorIdleThrottleEnv(const char* envValue) noexcept
{
    if (!envValue || envValue[0] == '\0')
    {
        return true;
    }
    if (envValue[0] == '0' && envValue[1] == '\0')
    {
        return false;
    }
    return true;
}

inline constexpr bool shouldThrottleSettledImpostorIdle(
    bool zeroGlActive,
    bool isHeadlessClient,
    bool envEnabled,
    bool isSelfAvatar,
    bool isUiAvatar,
    bool isD3D12Suppressed3D,
    uint32_t frameNum,
    uint32_t avatarSalt) noexcept
{
    if (!zeroGlActive || isHeadlessClient || !envEnabled ||
        isSelfAvatar || isUiAvatar || !isD3D12Suppressed3D)
    {
        return false;
    }
    return ((frameNum + avatarSalt) % kSettledImpostorIdleThrottleCadence) != 0u;
}

inline constexpr int32_t computeNonSelfUnriggedAttachmentLod(
    int32_t stockDetail,
    float avatarDistanceMeters) noexcept
{
    const int32_t minLod = (avatarDistanceMeters <= kNonSelfUnriggedLodFloorMaxDistMeters) ? 1 : 0;
    return std::clamp(stockDetail, minLod, 3);
}

// RC-2: Cap visible incomplete-slot rebake backoff at 60 frames (4 -> 12 -> 30 -> 60)
// and immediately reset streak whenever ready faces/objects or D3D12 SRV-resident textures increase.
inline constexpr uint32_t kIncompleteBakeBackoffFrames[4] = {4u, 12u, 30u, 60u};

inline constexpr uint32_t computeIncompleteBakeBackoffFrames(uint32_t streak) noexcept
{
    return kIncompleteBakeBackoffFrames[(streak < 3u) ? streak : 3u];
}

inline constexpr bool resetIncompleteRebakeStreakOnProgress(
    uint32_t& streak,
    uint32_t currentReadyCount,
    uint32_t previousReadyCount) noexcept
{
    if (currentReadyCount > previousReadyCount)
    {
        streak = 0u;
        return true;
    }
    return false;
}

inline constexpr bool isD3D12TextureSrvResidentForBake(
    uint32_t residentSrcExtent,
    uint32_t fullExtent) noexcept
{
    const uint32_t requiredExtent = (fullExtent > 0u)
        ? std::min<uint32_t>(128u, fullExtent)
        : 1u;
    return residentSrcExtent >= requiredExtent;
}

// Per-avatar cadence cache for D3D12 SRV-resident texture readiness scans so Step-2a
// avoids full attachment/TE walks every frame while still reacting rapidly to texture commits.
inline constexpr bool isReadyTexScanDue(
    uint32_t frameNum,
    uint32_t lastScanFrame,
    uint32_t curCommitSerial,
    uint32_t lastScanCommitSerial,
    bool activeSlotIncomplete) noexcept
{
    if (lastScanFrame == 0u || frameNum < lastScanFrame)
    {
        return true;
    }
    const uint32_t age = frameNum - lastScanFrame;
    if (curCommitSerial == lastScanCommitSerial)
    {
        return age >= (activeSlotIncomplete ? 8u : 16u);
    }
    return age >= (activeSlotIncomplete ? 4u : 8u);
}

// RC-3: When scheduling an impostor bake for a previously suppressed / off-frustum
// normal avatar, unsuppress and wake it for 1 frame so updateCharacter(), updateGeom(),
// markVisible(), and stateSort() run fresh before baking on frame N+1.
enum class PreBakeWakeDecision : uint8_t
{
    BakeNow = 0u,
    UnsuppressAndDeferOneFrame = 1u
};

struct PreBakeUnsuppressState
{
    uint32_t unsuppressFrame = 0u;
};

inline constexpr PreBakeWakeDecision evaluatePreBakeUnsuppress(
    bool wasSuppressedPrevFrame,
    bool isJellyDoll,
    uint32_t frameNum,
    PreBakeUnsuppressState& state) noexcept
{
    if (isJellyDoll || !wasSuppressedPrevFrame)
    {
        state.unsuppressFrame = 0u;
        return PreBakeWakeDecision::BakeNow;
    }
    // Guard against infinite deferral if suppression stayed sticky across a frame boundary.
    if (state.unsuppressFrame != 0u &&
        frameNum > state.unsuppressFrame &&
        (frameNum - state.unsuppressFrame) <= 2u)
    {
        state.unsuppressFrame = 0u;
        return PreBakeWakeDecision::BakeNow;
    }
    state.unsuppressFrame = frameNum;
    return PreBakeWakeDecision::UnsuppressAndDeferOneFrame;
}

// Round 73: World-Z stabilized impostor camera/billboard basis so elevated views (looking down from
// balconies/stages) do not roll billboards sideways at screen edges. Uses exact world-Z up while
// |fwd.z| <= 0.85 (~58 deg elevation), then smoothsteps to camUp between 0.85 and 0.985 (~80 deg).
// Identical formula is used in HLSL buildAvatarImpostorQuadVertex so bake & quad match 1:1.
inline void computeStabilizedImpostorBasis(
    const float fwd[3],
    const float camUp[3],
    float outRight[3],
    float outUp[3]) noexcept
{
    const float fx = fwd[0];
    const float fy = fwd[1];
    const float fz = fwd[2];

    float cuX = camUp[0];
    float cuY = camUp[1];
    float cuZ = camUp[2];
    const float cuLenSq = cuX * cuX + cuY * cuY + cuZ * cuZ;
    if (std::isfinite(cuLenSq) && cuLenSq > 1e-8f)
    {
        const float invCu = 1.0f / std::sqrt(cuLenSq);
        cuX *= invCu;
        cuY *= invCu;
        cuZ *= invCu;
    }
    else
    {
        cuX = 0.0f;
        cuY = 0.0f;
        cuZ = 1.0f;
    }

    const float absFz = std::fabs(fz);
    const float u = std::clamp((absFz - 0.85f) / (0.985f - 0.85f), 0.0f, 1.0f);
    const float blendToCamUp = u * u * (3.0f - 2.0f * u);
    float upRefX = cuX * blendToCamUp;
    float upRefY = cuY * blendToCamUp;
    float upRefZ = (1.0f - blendToCamUp) + cuZ * blendToCamUp;
    const float upRefLenSq = upRefX * upRefX + upRefY * upRefY + upRefZ * upRefZ;
    if (std::isfinite(upRefLenSq) && upRefLenSq > 1e-8f)
    {
        const float invUpRef = 1.0f / std::sqrt(upRefLenSq);
        upRefX *= invUpRef;
        upRefY *= invUpRef;
        upRefZ *= invUpRef;
    }
    else
    {
        upRefX = cuX;
        upRefY = cuY;
        upRefZ = cuZ;
    }

    // right = normalize(cross(fwd, upRef)), up = normalize(cross(right, fwd))
    float rx = fy * upRefZ - fz * upRefY;
    float ry = fz * upRefX - fx * upRefZ;
    float rz = fx * upRefY - fy * upRefX;
    float rLenSq = rx * rx + ry * ry + rz * rz;
    if (!std::isfinite(rLenSq) || rLenSq < 1e-8f)
    {
        rx = fy * cuZ - fz * cuY;
        ry = fz * cuX - fx * cuZ;
        rz = fx * cuY - fy * cuX;
        rLenSq = rx * rx + ry * ry + rz * rz;
    }
    if (!std::isfinite(rLenSq) || rLenSq < 1e-8f)
    {
        const float fbUpX = (absFz < 0.999f) ? 0.0f : 1.0f;
        const float fbUpY = 0.0f;
        const float fbUpZ = (absFz < 0.999f) ? 1.0f : 0.0f;
        rx = fy * fbUpZ - fz * fbUpY;
        ry = fz * fbUpX - fx * fbUpZ;
        rz = fx * fbUpY - fy * fbUpX;
        rLenSq = rx * rx + ry * ry + rz * rz;
    }
    const float invR = (std::isfinite(rLenSq) && rLenSq > 1e-12f) ? (1.0f / std::sqrt(rLenSq)) : 1.0f;
    rx *= invR;
    ry *= invR;
    rz *= invR;

    float ux = ry * fz - rz * fy;
    float uy = rz * fx - rx * fz;
    float uz = rx * fy - ry * fx;
    const float uLenSq = ux * ux + uy * uy + uz * uz;
    if (std::isfinite(uLenSq) && uLenSq > 1e-12f)
    {
        const float invU = 1.0f / std::sqrt(uLenSq);
        ux *= invU;
        uy *= invU;
        uz *= invU;
    }
    else
    {
        ux = 0.0f;
        uy = 0.0f;
        uz = 1.0f;
    }
    outRight[0] = rx;
    outRight[1] = ry;
    outRight[2] = rz;
    outUp[0] = ux;
    outUp[1] = uy;
    outUp[2] = uz;
}

// Round 73: Project all 8 corners of the baked avatar 3D AABB onto the bake camera's (right, up)
// plane with perspective foreshortening so elevated views never clip heads/feet or skew aspect.
inline void computePerspectiveProjectedImpostorHalfExtents(
    const float minW[3],
    const float maxW[3],
    const float quadCenterW[3],
    const float fwd[3],
    const float right[3],
    const float up[3],
    float distF,
    float& outHalfW,
    float& outHalfH) noexcept
{
    const float safeDist = std::max(0.5f, std::isfinite(distF) ? distF : 2.5f);
    const float minZCam = 0.35f * safeDist;
    float maxProjW = 0.0f;
    float maxProjH = 0.0f;
    for (int ci = 0; ci < 8; ++ci)
    {
        const float cx = ((ci & 1) != 0) ? maxW[0] : minW[0];
        const float cy = ((ci & 2) != 0) ? maxW[1] : minW[1];
        const float cz = ((ci & 4) != 0) ? maxW[2] : minW[2];
        const float dx = cx - quadCenterW[0];
        const float dy = cy - quadCenterW[1];
        const float dz = cz - quadCenterW[2];
        const float xCam = dx * right[0] + dy * right[1] + dz * right[2];
        const float yCam = dx * up[0] + dy * up[1] + dz * up[2];
        const float zCam = std::max(minZCam, safeDist + dx * fwd[0] + dy * fwd[1] + dz * fwd[2]);
        const float perspScale = safeDist / zCam;
        maxProjW = std::max(maxProjW, std::fabs(xCam) * perspScale);
        maxProjH = std::max(maxProjH, std::fabs(yCam) * perspScale);
    }
    outHalfW = std::clamp(maxProjW + 0.08f, 0.35f, 4.50f);
    outHalfH = std::clamp(maxProjH + 0.08f, 0.35f, 4.50f);
}

// Round 73: Elevation-aware impostor view-angle rebake policy.
// Headless fixtures (interactiveClient == false) preserve legacy thresholds byte-identically.
struct ImpostorAngleRebakeInput
{
    bool interactiveClient = false;
    uint32_t frameNum = 0u;
    uint32_t lastBakeFrame = 0u;
    uint32_t steadyCamFrames = 0u;
    float camDirDot = 1.0f;
    float camUpDot = 1.0f;
    float elevationZDelta = 0.0f;
    float curDist = 10.0f;
    float lastBakeDist = 10.0f;
};

struct ImpostorAngleRebakeResult
{
    bool routineTrigger = false;
    bool emergencyTrigger = false;
    uint32_t priorityBonus = 0u;
};

inline ImpostorAngleRebakeResult evaluateImpostorAngleRebake(const ImpostorAngleRebakeInput& in) noexcept
{
    ImpostorAngleRebakeResult out{};
    const float refBakeDist = std::max(in.lastBakeDist, 0.5f);
    const float distDiff = std::fabs(in.curDist - in.lastBakeDist);
    const uint32_t age = (in.frameNum >= in.lastBakeFrame) ? (in.frameNum - in.lastBakeFrame) : 0u;
    if (!in.interactiveClient)
    {
        out.routineTrigger =
            (in.steadyCamFrames >= 10u) &&
            (age >= 15u) &&
            ((in.camDirDot < 0.9659f) ||
             (in.camUpDot < 0.9659f) ||
             (distDiff > (0.25f * refBakeDist)));
        out.emergencyTrigger =
            (age >= 30u) &&
            ((in.camDirDot < 0.50f) ||
             (distDiff > (1.0f * refBakeDist)));
        return out;
    }
    const float absElevDelta = std::fabs(in.elevationZDelta);
    // Round 75 + Round 77: Crisp multi-angle interactive orbiting (10 deg settled / 14 deg live drag, 4-frame cooldown).
    // Headless W21 fixtures (!interactiveClient) take the legacy branch above byte-identically.
    out.routineTrigger =
        (in.steadyCamFrames >= 2u) &&
        (age >= 4u) &&
        ((in.camDirDot < 0.9848f) ||  // > ~10.0 deg view angle change
         (absElevDelta > 0.1392f) ||  // > ~8.0 deg vertical elevation change
         (in.camUpDot < 0.9848f) ||
         (distDiff > (0.20f * refBakeDist)));
    out.emergencyTrigger =
        (age >= 4u) &&
        ((in.camDirDot < 0.9703f) ||  // > ~14.0 deg even while continuously orbiting/dragging
         (absElevDelta > 0.2079f) ||  // > ~12.0 deg rapid elevation change
         (in.camUpDot < 0.9397f) ||
         (distDiff > (0.60f * refBakeDist)));
    const float angleError = std::clamp(1.0f - in.camDirDot, 0.0f, 1.0f);
    out.priorityBonus = std::min<uint32_t>(50000u, static_cast<uint32_t>(angleError * 80000.0f));
    return out;
}

inline constexpr uint32_t computeMaxCameraAngleRebakesPerFrame(
    bool interactiveClient,
    uint32_t coldUnbakedNeededCount) noexcept
{
    return (interactiveClient && coldUnbakedNeededCount == 0u) ? 3u : 1u;
}

// Round 76: Dedicated interactive camera-angle rebake reservation so 1-7 stuck distant coldNeed
// avatars or 40+ provisional incomplete-tex rebakes can NEVER starve live camera orbiting to 0/frame.
// Strictly 0 in headless W21 fixtures (!interactiveClient).
inline constexpr uint32_t computeReservedInteractiveAngleRebakes(
    bool interactiveClient,
    uint32_t coldUnbakedNeededCount) noexcept
{
    if (!interactiveClient)
    {
        return 0u;
    }
    if (coldUnbakedNeededCount == 0u)
    {
        return 3u;
    }
    return (coldUnbakedNeededCount <= 8u) ? 2u : 1u;
}

// Round 76: Gaze / screen-center priority bonus so the exact impostor the user is looking directly
// at or Alt-click orbiting around goes #1 ahead of 60+ peripheral club impostors.
inline uint32_t computeImpostorAngleGazeBonus(
    bool interactiveClient,
    float gazeDot) noexcept
{
    if (!interactiveClient || !std::isfinite(gazeDot) || gazeDot <= 0.85f)
    {
        return 0u;
    }
    const float t = std::clamp((gazeDot - 0.85f) / (0.99f - 0.85f), 0.0f, 1.0f);
    return static_cast<uint32_t>(t * t * 80000.0f);
}

// Round 75 + Round 76: When orbiting around an existing impostor in an interactive club, VRAM
// texture budget eviction often drops 1-2 textures from inactive 2D avatars (which also flags
// hasIncompleteBake when slice-unloaded skips those 1-2 draws). Never freeze the avatar on a
// backwards angle: accept the new-angle provisional tile when geometry did not regress OR when
// only evicted textures caused <= 25% skipped draws (>= 75% of active draws present and >= 4 draws),
// then let background incomplete-tex rebake upgrade the missing 1-2 textures automatically.
inline bool shouldAcceptProvisionalAngleRebakeTile(
    bool interactiveClient,
    bool isJellyDoll,
    uint32_t activeEpoch,
    uint32_t pendingEpoch,
    uint32_t desiredEpoch,
    bool pendingWasCameraAngleOnly,
    bool pendingIncompleteTex,
    bool pendingIncompleteMesh,
    bool activeIncompleteMesh,
    bool hasActiveCameraBasis,
    float angleDot,
    float elevZDelta,
    uint32_t pendingDrawCount = 0u,
    uint32_t activeDrawCount = 0u,
    bool allowMinorMeshDrawCoverage = false) noexcept
{
    if (!interactiveClient || isJellyDoll || activeEpoch == 0u ||
        pendingEpoch == 0u || pendingEpoch != desiredEpoch ||
        !pendingWasCameraAngleOnly)
    {
        return false;
    }
    if (!pendingIncompleteTex && !pendingIncompleteMesh)
    {
        return false; // Already complete — normal promotion path handles it.
    }
    // Never replace a complete-mesh impostor with a heavily missing-mesh tile.
    // However, in Firedodo's drawinfo_batch / harvest, an evicted VRAM texture or a single
    // minor accessory missing its face VBO (tex=0 geom=1) sets hasIncompleteBake while
    // 80-99% of the outfit rendered cleanly. Allow promotion when >= 75% (tex-evict) or
    // >= 80% (minor face-vbo when allowMinorMeshDrawCoverage is enabled) of active draws
    // rendered cleanly so orbiting immediately shows the rotated view.
    if (pendingIncompleteMesh && !activeIncompleteMesh)
    {
        const bool texOnlyMinorSkip =
            pendingIncompleteTex &&
            pendingDrawCount >= 4u &&
            (activeDrawCount == 0u || (pendingDrawCount * 4u >= activeDrawCount * 3u));
        const bool minorFaceVboSkip =
            allowMinorMeshDrawCoverage &&
            pendingDrawCount >= 4u &&
            ((activeDrawCount > 0u && (pendingDrawCount * 10u >= activeDrawCount * 8u)) ||
             (activeDrawCount == 0u && pendingDrawCount >= 16u));
        if (!texOnlyMinorSkip && !minorFaceVboSkip)
        {
            return false;
        }
    }
    if (!hasActiveCameraBasis)
    {
        return true;
    }
    const bool meaningfulAngleChange =
        (std::isfinite(angleDot) && angleDot < 0.9848f) || // > ~10 deg view change
        (std::isfinite(elevZDelta) && std::fabs(elevZDelta) > 0.1392f); // > ~8 deg elevation
    return meaningfulAngleChange;
}

// Round 75: Interactive camera-angle rebakes of an already-visible impostor (including provisional
// first tiles) bypass boundedFirstBake staging so orbiting updates the displayed angle immediately
// instead of blocking on missing/evicted textures.
inline constexpr bool shouldUseDirectAngleRebakeHarvest(
    bool interactiveClient,
    bool hasValidGpuImpostor,
    bool bakeReasonCameraAngleOnly) noexcept
{
    return interactiveClient && hasValidGpuImpostor && bakeReasonCameraAngleOnly;
}

// Round 75: Skip the 1-frame pre-bake unsuppress wake ONLY when the impostor is warm and clean;
// if a previous attempt aborted or saw evicted textures/meshes, wake 1 frame so Firestorm re-streams them.
inline constexpr bool shouldSkipAngleOnlyPreBakeWake(
    bool bakeReasonCameraAngleOnly,
    bool hasActiveCompleteImpostor,
    uint32_t rejectedIncompleteEpoch,
    bool lastObservedUnreadyTextures,
    bool lastObservedIncompleteMesh,
    uint32_t uploadCapAbortStreak) noexcept
{
    return bakeReasonCameraAngleOnly &&
        hasActiveCompleteImpostor &&
        rejectedIncompleteEpoch == 0u &&
        !lastObservedUnreadyTextures &&
        !lastObservedIncompleteMesh &&
        uploadCapAbortStreak == 0u;
}

// Round 77: Interactive direct camera-angle rebakes on any already-visible impostor (complete OR
// provisional) skip the destructive 1-frame resumeD3D12Avatar3D() pre-bake wake during normal
// orbiting and multi-frame async slice packing (waking re-dirties attachment VBOs mid-pack and
// stalls dressed club avatars across frames). Only allow 1 pre-bake wake after a genuine GPU
// mesh-completeness reject when no async-pack continuation is currently in progress.
// Strictly false in headless W21 fixtures (!interactiveClient).
inline constexpr bool shouldSkipInteractiveDirectAngleWake(
    bool interactiveClient,
    bool bakeReasonCameraAngleOnly,
    bool hasValidGpuImpostor,
    uint32_t rejectedIncompleteEpoch,
    bool rejectedIncompleteMesh,
    uint32_t uploadCapAbortStreak) noexcept
{
    if (!interactiveClient || !bakeReasonCameraAngleOnly || !hasValidGpuImpostor)
    {
        return false;
    }
    if (rejectedIncompleteEpoch != 0u && rejectedIncompleteMesh && uploadCapAbortStreak == 0u)
    {
        return false;
    }
    return true;
}

// Round 119 + Round 121 (BUG-01 + Alternativ B): 13-view high-res hemisphere impostor tile
// packed inside a 2048x1024 atlas tile (2x4 = 8 avatars per 4096x4096 slice, growing dynamically):
// - Views 0..7:  Eye-level (0 deg elev, every 45 deg around baseYawRad), 4x2 grid of 384x512 px
//                in [0..1536) x [0..1024) — full 512 px height matching stock SL crispness in 4K.
// - Views 8..11: Elevated (45 deg elev, 0/90/180/270 deg), 2x2 grid of 256x340 px in [1536..2048) x [0..680).
// - View 12:     Pure top-down zenith (90 deg overhead, world-aligned to avatarYawRad), 344x344 px
//                in [1536..1880) x [680..1024) for seamless 360-degree overhead viewing.
inline constexpr bool     kImpostorEightViewAtlasEnabled     = true; // compatibility alias (multi-view active)
inline constexpr uint32_t kImpostorEightViewCount            = 8u;
inline constexpr uint32_t kImpostorHemisphereViewCount       = 13u;
inline constexpr uint32_t kImpostorTileWidthPx               = 2048u;
inline constexpr uint32_t kImpostorTileHeightPx              = 1024u;
inline constexpr uint32_t kImpostorEyeViewCols               = 4u;
inline constexpr uint32_t kImpostorEyeViewRows               = 2u;
inline constexpr uint32_t kImpostorEyeViewCellWidth          = 384u;
inline constexpr uint32_t kImpostorEyeViewCellHeight         = 512u;
inline constexpr uint32_t kImpostorElevViewOriginX           = 1536u;
inline constexpr uint32_t kImpostorElevViewOriginY           = 0u;
inline constexpr uint32_t kImpostorElevViewCellWidth         = 256u;
inline constexpr uint32_t kImpostorElevViewCellHeight        = 340u;
inline constexpr uint32_t kImpostorZenithViewOriginX         = 1536u;
inline constexpr uint32_t kImpostorZenithViewOriginY         = 680u;
inline constexpr uint32_t kImpostorZenithViewCellSize        = 344u;
inline constexpr float    kImpostorEightViewBakeDistMeters   = 16.0f;
inline constexpr float    kImpostorElevRing1SinMin           = 0.42261826f; // sin(25 deg)
inline constexpr float    kImpostorElevRing2SinMin           = 0.92387953f; // sin(67.5 deg)
inline constexpr float    kImpostorElev45CosSin              = 0.70710678f; // cos(45 deg) = sin(45 deg)

struct ImpostorHemisphereViewCell
{
    uint32_t viewIdx = 0u;
    uint32_t ring = 0u; // 0 = eye-level (0 deg), 1 = elevated (45 deg), 2 = zenith top-down (90 deg)
    uint32_t x = 0u;
    uint32_t y = 0u;
    uint32_t width = kImpostorEyeViewCellWidth;
    uint32_t height = kImpostorEyeViewCellHeight;
    float viewYawRad = 0.0f;
    float toEye[3] = {1.0f, 0.0f, 0.0f};
    float fwd[3] = {-1.0f, 0.0f, 0.0f};
    float right[3] = {0.0f, 1.0f, 0.0f};
    float up[3] = {0.0f, 0.0f, 1.0f};
};

// Exact C++ & HLSL projection half-extents per hemisphere ring so billboard quads never clip
// or jump scale when transitioning between eye-level (0 deg), elevated (45 deg), and top-down (90 deg).
inline void computeImpostorViewHalfExtents(
    uint32_t viewIdx,
    float baseHalfW,
    float baseHalfH,
    float& outProjHalfW,
    float& outProjHalfH) noexcept
{
    const float safeW = std::max(0.15f, std::isfinite(baseHalfW) ? baseHalfW : 0.65f);
    const float safeH = std::max(0.25f, std::isfinite(baseHalfH) ? baseHalfH : 1.0f);
    outProjHalfW = safeW;
    if (viewIdx >= 12u)
    {
        outProjHalfH = safeW;
    }
    else if (viewIdx >= 8u)
    {
        outProjHalfH = std::max(safeH, kImpostorElev45CosSin * (safeH + safeW));
    }
    else
    {
        outProjHalfH = safeH;
    }
}

inline ImpostorHemisphereViewCell computeImpostorHemisphereViewCell(
    uint32_t viewIdx,
    float baseYawRad) noexcept
{
    constexpr float kQuarterPi = 0.7853981633974483096f;
    constexpr float kHalfPi = 1.5707963267948966192f;
    constexpr float kWorldUp[3] = {0.0f, 0.0f, 1.0f};

    const uint32_t v = (viewIdx < kImpostorHemisphereViewCount) ? viewIdx : 12u;
    const float safeBaseYaw = std::isfinite(baseYawRad) ? baseYawRad : 0.0f;
    ImpostorHemisphereViewCell cell{};
    cell.viewIdx = v;

    if (v < 8u)
    {
        const float theta = safeBaseYaw + static_cast<float>(v) * kQuarterPi;
        const float c = std::cos(theta);
        const float s = std::sin(theta);
        cell.ring = 0u;
        cell.x = (v & 3u) * kImpostorEyeViewCellWidth;
        cell.y = ((v >> 2u) & 1u) * kImpostorEyeViewCellHeight;
        cell.width = kImpostorEyeViewCellWidth;
        cell.height = kImpostorEyeViewCellHeight;
        cell.viewYawRad = theta;
        cell.toEye[0] = c;
        cell.toEye[1] = s;
        cell.toEye[2] = 0.0f;
        cell.fwd[0] = -c;
        cell.fwd[1] = -s;
        cell.fwd[2] = 0.0f;
        computeStabilizedImpostorBasis(cell.fwd, kWorldUp, cell.right, cell.up);
    }
    else if (v < 12u)
    {
        const uint32_t ev = v - 8u;
        const float theta = safeBaseYaw + static_cast<float>(ev) * kHalfPi;
        const float c = std::cos(theta);
        const float s = std::sin(theta);
        cell.ring = 1u;
        cell.x = kImpostorElevViewOriginX + (ev & 1u) * kImpostorElevViewCellWidth;
        cell.y = kImpostorElevViewOriginY + ((ev >> 1u) & 1u) * kImpostorElevViewCellHeight;
        cell.width = kImpostorElevViewCellWidth;
        cell.height = kImpostorElevViewCellHeight;
        cell.viewYawRad = theta;
        cell.toEye[0] = c * kImpostorElev45CosSin;
        cell.toEye[1] = s * kImpostorElev45CosSin;
        cell.toEye[2] = kImpostorElev45CosSin;
        cell.fwd[0] = -cell.toEye[0];
        cell.fwd[1] = -cell.toEye[1];
        cell.fwd[2] = -cell.toEye[2];
        computeStabilizedImpostorBasis(cell.fwd, kWorldUp, cell.right, cell.up);
    }
    else
    {
        const float c = std::cos(safeBaseYaw);
        const float s = std::sin(safeBaseYaw);
        cell.ring = 2u;
        cell.x = kImpostorZenithViewOriginX;
        cell.y = kImpostorZenithViewOriginY;
        cell.width = kImpostorZenithViewCellSize;
        cell.height = kImpostorZenithViewCellSize;
        cell.viewYawRad = safeBaseYaw;
        cell.toEye[0] = 0.0f;
        cell.toEye[1] = 0.0f;
        cell.toEye[2] = 1.0f;
        cell.fwd[0] = 0.0f;
        cell.fwd[1] = 0.0f;
        cell.fwd[2] = -1.0f;
        // Avatar-local horizontal axes: up = avatar forward (+X at yaw=0), right = cross(fwd, up) = (s, -c, 0).
        cell.up[0] = c;
        cell.up[1] = s;
        cell.up[2] = 0.0f;
        cell.right[0] = s;
        cell.right[1] = -c;
        cell.right[2] = 0.0f;
    }
    return cell;
}

// Exact C++ mirror of buildAvatarImpostorQuadVertex HLSL 13-view hemisphere selector.
inline uint32_t selectImpostorHemisphereViewIndex(
    float toViewerX,
    float toViewerY,
    float toViewerZ,
    float avatarYawRad) noexcept
{
    constexpr float kInvTwoPi = 1.0f / 6.2831853071795864769f;
    const float safeYaw = std::isfinite(avatarYawRad) ? avatarYawRad : 0.0f;
    const float dist3DSq = toViewerX * toViewerX + toViewerY * toViewerY + toViewerZ * toViewerZ;
    const float sinElev = (std::isfinite(dist3DSq) && dist3DSq > 1e-8f)
        ? (toViewerZ / std::sqrt(dist3DSq))
        : 0.0f;
    if (sinElev >= kImpostorElevRing2SinMin)
    {
        return 12u;
    }
    const float lenXySq = toViewerX * toViewerX + toViewerY * toViewerY;
    const float viewerAzimuth = (std::isfinite(lenXySq) && lenXySq > 1e-8f)
        ? std::atan2(toViewerY, toViewerX)
        : safeYaw;
    if (sinElev >= kImpostorElevRing1SinMin)
    {
        const float raw4 = (viewerAzimuth - safeYaw) * kInvTwoPi + 0.125f;
        const float wrapped4 = raw4 - std::floor(raw4);
        return 8u + (static_cast<uint32_t>(std::floor(wrapped4 * 4.0f)) & 3u);
    }
    const float raw8 = (viewerAzimuth - safeYaw) * kInvTwoPi + 0.0625f;
    const float wrapped8 = raw8 - std::floor(raw8);
    return static_cast<uint32_t>(std::floor(wrapped8 * 8.0f)) & 7u;
}

// Compatibility helper for horizontal-only queries.
inline uint32_t selectImpostorEightViewIndex(
    float toViewerX,
    float toViewerY,
    float avatarYawRad) noexcept
{
    return selectImpostorHemisphereViewIndex(toViewerX, toViewerY, 0.0f, avatarYawRad);
}

} // namespace firedodo_d3d12_avatar_impostor
