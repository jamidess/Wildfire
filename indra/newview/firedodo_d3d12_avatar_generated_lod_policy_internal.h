// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_generated_lod_policy_internal.h
 * @brief Round 28: pure rules for generated avatar LODs (levels, screen error, triangle limits, selection,
 * source LOD). Round 28b: global error steps from reducible triangles, near avatars, switch allowance.
 * Round 28c: area guard for levels, a screen error limit that rises smoothly with distance, and global
 * steps that must pay for themselves.
 */

#pragma once

#include "firedodo_d3d12_avatar_census_policy_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace firedodo_d3d12_avatar_generated_lod
{
// Round 28. Other avatars are drawn from simplified copies of their rigged meshes instead of
// impostors. Level 0 is the creator's mesh as loaded (the source). Levels 1-3 keep a subset of
// the source vertices, so skin weights and the joint palette stay unchanged. Each avatar draws
// the coarsest level whose error limit stays within a few pixels at its distance.

inline constexpr std::size_t kLevelCount = 4u;
inline constexpr std::uint8_t kMaxLevel = 3u;
inline constexpr std::uint8_t kNoLevel = 0xFFu;

// Target share of the source triangles per level, and the largest total geometric error of the
// level against the source, in meters. The builder stops at whichever comes first. Rigged vertex
// buffers hold bind-shape-transformed positions, so vertex buffer units are meters.
inline constexpr std::array<float, kLevelCount> kLevelTriangleShare{1.0f, 0.25f, 0.0625f, 0.015625f};
inline constexpr std::array<float, kLevelCount> kLevelMaxErrorMeters{0.0f, 0.005f, 0.015f, 0.04f};
// Tighter L1 mesh-builder geometric error cap (2 mm vs 5 mm screen-error selection bound) so L1
// meshes never poke tight boots/clothing through underlying body skin while keeping L1 trigger
// distance conservative.
inline constexpr std::array<float, kLevelCount> kLevelBuildMaxErrorMeters{0.0f, 0.002f, 0.015f, 0.04f};

// Weight of the vertex normal against normalized position error. Small, so the error limit stays
// close to a geometric error while shading breaks ties between collapses.
inline constexpr float kNormalAttributeWeight = 0.03f;

// A level that removes less than this share of the triangles of the level below it is not stored;
// it uses the level below.
inline constexpr float kMinUsefulReduction = 0.1f;

// Round 28c: a level must keep at least this share of the slice's surface area, or it is not stored
// and the level below stands in. The geometric error alone lets the simplifier zip up or prune thin
// open parts narrower than the error limit. In a probe with 400 hair cards 0.5-1 cm wide, level 2
// kept half of the hair's area and level 3 an eighth; a closed 10 cm part kept 67 % at level 3. The
// Round 28b club test drew 54 % of the avatars at level 3, and hair thinned out to show the head.
inline constexpr float kMinLevelAreaShare = 0.95f;

// Slices below this many triangles are drawn from the source at every level.
inline constexpr std::uint32_t kMinGeneratedSliceTriangles = 64u;

// Largest error of the drawn level on screen, in pixels: the level's error limit times the pixels
// per meter at the avatar's distance. The finest limit: near avatars and global step 0.
inline constexpr float kMaxScreenErrorPx = 2.0f;
// No other avatar draws more triangles than this, at any distance.
inline constexpr float kMaxAvatarTriangles = 500000.0f;
// Dead band around the current level: +-25%.
inline constexpr float kLevelHysteresis = 1.25f;

// Round 28b: the global limit. Round 28 scaled the screen error limit continuously (2 to 40 px)
// from all triangles of all other avatars. Most of those could not be reduced (small slices,
// failed builds, levels the error limit stopped early), so the scale sat at its floor, every
// avatar including the near ones drew level 3, and small changes swung the scale back and forth
// with waves of thousands of level switches. Now:
// - only reducible triangles count: slices the generator simplifies, at the chosen level;
// - the limit for avatars that are not near moves in fixed steps (2, 4, 8 px), chosen from the
//   reducible triangles every avatar would draw at each step, with long confirmation times;
// - near avatars (taller than a quarter of the view) always keep the 2 px limit.
inline constexpr std::size_t kGlobalStepCount = 3u;
inline constexpr std::array<float, kGlobalStepCount> kGlobalStepErrorPx{kMaxScreenErrorPx, 2.0f * kMaxScreenErrorPx,
                                                                         4.0f * kMaxScreenErrorPx};
inline constexpr double kGlobalBudgetReducibleTriangles = 3000000.0;
// Over budget this many frames in a row before the limit gets coarser, by as many steps as it
// takes to fit.
inline constexpr std::uint32_t kCoarserConfirmFrames = 30u;
// The next finer step must fit within kFinerFitShare of the budget this many frames in a row.
inline constexpr std::uint32_t kFinerConfirmFrames = 300u;
inline constexpr double kFinerFitShare = 0.8;
// No two step changes closer than this.
inline constexpr std::uint32_t kMinStepDwellFrames = 150u;
// Round 28c: a coarser step must cut the predicted triangles by at least kMinStepSaving, and a step
// that saves less than kKeepStepSaving against the next finer one is left (after
// kFinerConfirmFrames). Near avatars, which no step changes, held most triangles in the Round 28b
// club test: the step sat at its coarsest in 43 of 50 windows while saving 1-15 % against the step
// before it, and drew more than half the avatars at level 3.
inline constexpr double kMinStepSaving = 0.15;
inline constexpr double kKeepStepSaving = 0.10;
// Near: an avatar of kNearAvatarHeightMeters covers at least kNearViewShare of the view height.
inline constexpr float kNearAvatarHeightMeters = 2.0f;
inline constexpr float kNearViewShare = 0.25f;

// Round 28b/48: level switches repack slices. At most this many per frame (and vertices of the new
// levels), so a change of many levels spreads over frames instead of one wave. The first switch
// of a frame is always admitted, whatever its size.
inline constexpr std::uint32_t kMaxLevelSwitchesPerFrame = 64u;
inline constexpr std::uint32_t kMaxLevelSwitchVertsPerFrame = 65536u;

// The creator's LOD 2 is the source when it is usable and keeps at least this share of the high
// LOD. Otherwise the high LOD is the source.
inline constexpr float kMinSourceShareOfHigh = 0.125f;

using LevelTriangles = std::array<float, kLevelCount>;

inline std::uint32_t levelTargetIndexCount(std::uint32_t sourceIndexCount, std::size_t level) noexcept
{
    if (level == 0u || level >= kLevelCount)
    {
        return sourceIndexCount;
    }
    const double tris = std::floor(static_cast<double>(sourceIndexCount / 3u) *
                                   static_cast<double>(kLevelTriangleShare[level]));
    return static_cast<std::uint32_t>(std::max(1.0, tris)) * 3u;
}

// Estimate for a slice whose levels are not generated yet. Slices too small to simplify keep
// their source size at every level.
inline LevelTriangles estimatedLevelTriangles(std::uint32_t sourceTriangles) noexcept
{
    LevelTriangles out{};
    const float src = static_cast<float>(sourceTriangles);
    for (std::size_t level = 0u; level < kLevelCount; ++level)
    {
        out[level] = (sourceTriangles < kMinGeneratedSliceTriangles) ? src : src * kLevelTriangleShare[level];
    }
    return out;
}

using StepTriangles = std::array<double, kGlobalStepCount>;

// Near: the avatar covers at least kNearViewShare of the view height. An unknown projection or
// view height counts as near.
inline bool isNearAvatar(float pxPerMeter, float viewHeightPx) noexcept
{
    if (!(pxPerMeter > 0.0f) || !std::isfinite(pxPerMeter) || !(viewHeightPx > 0.0f) || !std::isfinite(viewHeightPx))
    {
        return true;
    }
    return pxPerMeter * kNearAvatarHeightMeters >= kNearViewShare * viewHeightPx;
}

// Screen error limit in pixels of an avatar at a global step. Near avatars keep the finest limit.
// Round 28c: beyond the near distance the limit grows in proportion to the distance (the finest
// limit times the near pixels per meter over the avatar's) until it reaches the step's limit, so
// both sides of the near boundary give the finest limit and levels change one at a time, at their
// own distances. Round 28b switched from 2 px to the step's 8 px at the boundary, and an avatar
// dancing across it (about 7 m at a 60 degree view) flipped between levels 1 and 3. An unknown
// projection or view height counts as near.
inline float screenErrorLimitPx(std::uint8_t globalStep, float pxPerMeter, float viewHeightPx) noexcept
{
    if (isNearAvatar(pxPerMeter, viewHeightPx))
    {
        return kMaxScreenErrorPx;
    }
    const float stepPx = kGlobalStepErrorPx[std::min<std::size_t>(globalStep, kGlobalStepCount - 1u)];
    const float nearPxPerMeter = kNearViewShare * viewHeightPx / kNearAvatarHeightMeters;
    return std::min(stepPx, kMaxScreenErrorPx * nearPxPerMeter / pxPerMeter);
}

// Coarsest level whose error limit stays within limitPx at pxPerMeter (screen pixels per meter at
// the avatar). An unknown projection (zero, negative or not finite) counts as very near: level 0.
inline std::uint8_t coarsestLevelWithinError(float pxPerMeter, float limitPx) noexcept
{
    if (!(pxPerMeter > 0.0f) || !std::isfinite(pxPerMeter) || !(limitPx > 0.0f))
    {
        return 0u;
    }
    std::uint8_t level = 0u;
    while (level < kMaxLevel && kLevelMaxErrorMeters[level + 1u] * pxPerMeter <= limitPx)
    {
        ++level;
    }
    return level;
}

// Finest level whose triangles fit the limit; the coarsest level when none does.
inline std::uint8_t finestLevelWithin(const LevelTriangles& tris, float limit) noexcept
{
    for (std::uint8_t level = 0u; level < kMaxLevel; ++level)
    {
        if (tris[level] <= limit)
        {
            return level;
        }
    }
    return kMaxLevel;
}

// Finest level within kMaxAvatarTriangles. A level finer than the current one must fit
// kMaxAvatarTriangles / kLevelHysteresis.
inline std::uint8_t triangleCapLevel(const LevelTriangles& tris, std::uint8_t current) noexcept
{
    const std::uint8_t fit = finestLevelWithin(tris, kMaxAvatarTriangles);
    if (current <= kMaxLevel && fit < current)
    {
        return std::min(finestLevelWithin(tris, kMaxAvatarTriangles / kLevelHysteresis), current);
    }
    return fit;
}

// The coarsest level whose error stays within the screen limit, never finer than the triangle
// cap allows. Dead band around the current level: the current level stays while its error is
// within the limit, and a coarser level must stay within limit / kLevelHysteresis.
inline std::uint8_t selectLevel(const LevelTriangles& tris, float pxPerMeter, float limitPx,
                                std::uint8_t current) noexcept
{
    std::uint8_t level = coarsestLevelWithinError(pxPerMeter, limitPx);
    if (current <= kMaxLevel && level > current)
    {
        level = std::max(current, coarsestLevelWithinError(pxPerMeter, limitPx / kLevelHysteresis));
    }
    return std::max(level, triangleCapLevel(tris, current));
}

// The level an avatar settles at for a limit, without the dead band. Predicts what each global
// step would cost.
inline std::uint8_t settledLevel(const LevelTriangles& tris, float pxPerMeter, float limitPx) noexcept
{
    return std::max(coarsestLevelWithinError(pxPerMeter, limitPx), triangleCapLevel(tris, kNoLevel));
}

struct GlobalStepState
{
    std::uint8_t step = 0u;
    std::uint32_t overFrames = 0u;      // frames in a row a coarser step was due
    std::uint32_t finerFitFrames = 0u;  // frames in a row the next finer step fit with margin
    std::uint32_t framesSinceChange = kMinStepDwellFrames;
    bool coarserRefused = false;        // this frame: over budget, but no coarser step saves enough
};

// One frame of the global step. predicted[s]: the reducible triangles all other avatars drawn in
// the main view would draw at step s (near avatars at their own limit at every step).
inline GlobalStepState nextGlobalStep(GlobalStepState s, const StepTriangles& predicted) noexcept
{
    constexpr std::uint8_t kMaxStep = static_cast<std::uint8_t>(kGlobalStepCount - 1u);
    s.step = std::min(s.step, kMaxStep);
    if (s.framesSinceChange < kMinStepDwellFrames)
    {
        ++s.framesSinceChange;
    }
    // Coarser: over budget, to the finest coarser step that fits (the coarsest when none does),
    // and only when that step cuts the predicted triangles by kMinStepSaving.
    std::uint8_t target = s.step;
    s.coarserRefused = false;
    if (s.step < kMaxStep && predicted[s.step] > kGlobalBudgetReducibleTriangles)
    {
        target = static_cast<std::uint8_t>(s.step + 1u);
        while (target < kMaxStep && predicted[target] > kGlobalBudgetReducibleTriangles)
        {
            ++target;
        }
        if (!(predicted[target] <= (1.0 - kMinStepSaving) * predicted[s.step]))
        {
            target = s.step;
            s.coarserRefused = true;
        }
    }
    s.overFrames = target != s.step ? s.overFrames + 1u : 0u;
    // Finer: the next finer step fits with margin, or this step no longer saves kKeepStepSaving.
    const bool finerFits = s.step > 0u &&
        (predicted[s.step - 1u] <= kFinerFitShare * kGlobalBudgetReducibleTriangles ||
         predicted[s.step] > (1.0 - kKeepStepSaving) * predicted[s.step - 1u]);
    s.finerFitFrames = finerFits ? s.finerFitFrames + 1u : 0u;
    if (s.framesSinceChange < kMinStepDwellFrames)
    {
        return s;
    }
    if (s.overFrames >= kCoarserConfirmFrames)
    {
        s.step = target;
    }
    else if (s.finerFitFrames >= kFinerConfirmFrames)
    {
        --s.step;
    }
    else
    {
        return s;
    }
    s.overFrames = 0u;
    s.finerFitFrames = 0u;
    s.framesSinceChange = 0u;
    return s;
}

// Round 65 (ARCH C4 / Gap G11-G12): GPU-pressure-coupled global step feedback.
// When R59's smoothed GPU EMA exceeds targetGpuMs, allows GeneratedLod to smoothly step coarser
// even if predicted reducible triangles sit below kGlobalBudgetReducibleTriangles (3M), using a
// gentler 3% reduction threshold while retaining full confirmation & dwell hysteresis.
inline constexpr double kGpuPressureMinStepSaving = 0.03;

inline bool parseGenLodGpuFeedbackEnvStr(const char* raw) noexcept
{
    if (!raw || raw[0] == '\0')
    {
        return true;
    }
    const char c0 = raw[0];
    if (c0 == '0' || c0 == 'f' || c0 == 'F' || c0 == 'n' || c0 == 'N')
    {
        return false;
    }
    if ((c0 == 'o' || c0 == 'O') && (raw[1] == 'f' || raw[1] == 'F'))
    {
        return false;
    }
    return true;
}

inline bool genLodGpuFeedbackEnvEnabled() noexcept
{
    static const bool sEnabled = []() noexcept -> bool {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_GENLOD_GPU_FEEDBACK") == 0 && raw != nullptr)
        {
            on = parseGenLodGpuFeedbackEnvStr(raw);
            std::free(raw);
        }
        return on;
#else
        return parseGenLodGpuFeedbackEnvStr(std::getenv("FIREDODO_D3D12_GENLOD_GPU_FEEDBACK"));
#endif
    }();
    return sEnabled;
}

inline GlobalStepState nextGlobalStepWithGpuPressure(
    GlobalStepState s,
    const StepTriangles& predicted,
    bool gpuUnderPressure,
    bool gpuRecovered,
    bool gpuFeedbackEnabled,
    bool* outGpuTriggered = nullptr) noexcept
{
    if (outGpuTriggered)
    {
        *outGpuTriggered = false;
    }
    if (!gpuFeedbackEnabled || (!gpuUnderPressure && gpuRecovered))
    {
        return nextGlobalStep(s, predicted);
    }

    constexpr std::uint8_t kMaxStep = static_cast<std::uint8_t>(kGlobalStepCount - 1u);
    s.step = std::min(s.step, kMaxStep);
    if (s.framesSinceChange < kMinStepDwellFrames)
    {
        ++s.framesSinceChange;
    }

    std::uint8_t target = s.step;
    bool gpuTriggered = false;
    s.coarserRefused = false;
    if (s.step < kMaxStep && predicted[s.step] > kGlobalBudgetReducibleTriangles)
    {
        target = static_cast<std::uint8_t>(s.step + 1u);
        while (target < kMaxStep && predicted[target] > kGlobalBudgetReducibleTriangles)
        {
            ++target;
        }
        if (!(predicted[target] <= (1.0 - kMinStepSaving) * predicted[s.step]))
        {
            target = s.step;
            s.coarserRefused = true;
        }
    }

    if (gpuUnderPressure && target == s.step && s.step < kMaxStep && predicted[s.step] > 0.0)
    {
        for (std::uint8_t cand = static_cast<std::uint8_t>(s.step + 1u); cand <= kMaxStep; ++cand)
        {
            if (predicted[cand] <= (1.0 - kGpuPressureMinStepSaving) * predicted[s.step])
            {
                target = cand;
                gpuTriggered = true;
                s.coarserRefused = false;
                break;
            }
        }
    }

    s.overFrames = (target != s.step) ? (s.overFrames + 1u) : 0u;
    // Hold finer recovery while GPU is under pressure or still inside the recover dead-band.
    s.finerFitFrames = 0u;

    if (s.framesSinceChange < kMinStepDwellFrames)
    {
        return s;
    }
    if (s.overFrames >= kCoarserConfirmFrames)
    {
        s.step = target;
        if (outGpuTriggered)
        {
            *outGpuTriggered = gpuTriggered;
        }
        s.overFrames = 0u;
        s.finerFitFrames = 0u;
        s.framesSinceChange = 0u;
    }
    return s;
}

// Per-frame allowance for level switches.
struct SwitchBudget
{
    std::uint32_t frame = 0u;
    std::uint32_t switches = 0u;
    std::uint32_t verts = 0u;
};

// True when a switch to a level of switchVerts vertices fits this frame's allowance (and takes it).
inline bool admitSwitch(SwitchBudget& b, std::uint32_t switchVerts, std::uint32_t frame) noexcept
{
    if (b.frame != frame)
    {
        b = SwitchBudget{frame, 0u, 0u};
    }
    const std::uint32_t vertsLeft = kMaxLevelSwitchVertsPerFrame - std::min(b.verts, kMaxLevelSwitchVertsPerFrame);
    if (b.switches != 0u && (b.switches >= kMaxLevelSwitchesPerFrame || switchVerts > vertsLeft))
    {
        return false;
    }
    ++b.switches;
    b.verts += switchVerts;
    return true;
}

// Round 29: near 3D has no hysteresis at its 6.5 m limit, so an avatar dancing at that distance
// flipped the creator LOD of its attachments between the high LOD and LOD 2 every few seconds, and
// every flip rebuilt its meshes and repacked their slices. The generator source now stays at the
// near LOD for kSourceLodNearDwellFrames viewer frames after the avatar was last near 3D.
inline constexpr std::uint32_t kSourceLodNearDwellFrames = 900u;

// R118 (BUG-03): Protect layered tight-fitting avatar geometry (body vs jeans/clothing with 1-3 mm
// clearance) and layered alpha-blended/alpha-masked hair cards from independent decimation or mixed
// Creator LOD 2/3 switches in close-to-mid club viewing distances.
inline constexpr float kNearNoDecimationDistMeters = 10.0f;
inline constexpr float kNearNoDecimationHysteresisMeters = 11.0f;
inline constexpr float kCloseInspectionNoDecimationDistMeters = 4.5f;
inline constexpr float kCloseInspectionNoDecimationHysteresisMeters = 5.0f;
inline constexpr float kCloseInspectionMaxAvatarTriangles = 1200000.0f;
inline constexpr float kAlphaHairNoDecimationDistMeters = 16.0f;
inline constexpr float kSourceLodNearDistMeters = 12.0f;

// Per-slice alpha/hair guard: layered alpha-blended / alpha-masked rigged slices (hair strands,
// bangs, eyelashes, lace) stay strictly L0 within 16 m and cap at topology-preserving L1 beyond.
// Opaque slices inherit the avatar-level decision already guarded with real avatarL0Tris in
// selectAvatarLevel() (so >500k / >1.2M tri avatars are not overridden back to L0 per slice).
inline std::uint8_t applyAlphaHairLodGuard(
    std::uint8_t selectedLevel,
    float avatarDistMeters,
    bool isAlphaOrMaskSlice) noexcept
{
    if (selectedLevel == 0u || !isAlphaOrMaskSlice)
    {
        return selectedLevel;
    }
    if (!(avatarDistMeters > 0.0f) || !std::isfinite(avatarDistMeters) ||
        avatarDistMeters <= kAlphaHairNoDecimationDistMeters)
    {
        return 0u;
    }
    return std::min<std::uint8_t>(selectedLevel, 1u);
}

inline std::uint8_t applyNearAvatarAndAlphaLodGuard(
    std::uint8_t selectedLevel,
    float avatarDistMeters,
    bool isAlphaOrMaskSlice,
    std::uint8_t currentLevel,
    float avatarL0Tris) noexcept
{
    if (selectedLevel == 0u)
    {
        return 0u;
    }
    if (isAlphaOrMaskSlice)
    {
        return applyAlphaHairLodGuard(selectedLevel, avatarDistMeters, true);
    }
    if (avatarDistMeters > 0.0f && std::isfinite(avatarDistMeters))
    {
        const float closeLimit = (currentLevel == 0u)
            ? kCloseInspectionNoDecimationHysteresisMeters
            : kCloseInspectionNoDecimationDistMeters;
        if (avatarDistMeters <= closeLimit && !(avatarL0Tris > kCloseInspectionMaxAvatarTriangles))
        {
            return 0u;
        }
        const float nearLimit = (currentLevel == 0u)
            ? kNearNoDecimationHysteresisMeters
            : kNearNoDecimationDistMeters;
        if (avatarDistMeters <= nearLimit)
        {
            if (!(avatarL0Tris > kMaxAvatarTriangles))
            {
                return 0u;
            }
            // Even for >500k-tri avatars up close, cap at topology-preserving L1 (2 mm error) so
            // coarse L2/L3 meshopt_simplifySloppy never crushes faces, eyes, or tight boots.
            return std::min<std::uint8_t>(selectedLevel, 1u);
        }
    }
    return selectedLevel;
}

// framesSinceNear3D: LLVOAvatar::framesSinceD3D12Near3D (0xffffffff when never near).
inline bool nearForSourceLod(std::uint32_t framesSinceNear3D) noexcept
{
    return framesSinceNear3D <= kSourceLodNearDwellFrames;
}

// Creator LOD to load for a rigged attachment of another avatar while generated levels are on.
inline std::int32_t sourceLodForGeneratedLevels(bool near3D, bool haveHeader, float estTrisLod2,
                                                float estTrisHigh) noexcept
{
    namespace census = firedodo_d3d12_avatar_census;
    if (near3D || !haveHeader)
    {
        return 3;
    }
    if (census::classifyLod(estTrisLod2, estTrisHigh) != census::LodShape::Usable)
    {
        return 3;
    }
    return (estTrisLod2 >= kMinSourceShareOfHigh * estTrisHigh) ? 2 : 3;
}
} // namespace firedodo_d3d12_avatar_generated_lod
