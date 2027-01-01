// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_dxr_quality_tier.h
 * @brief Wildfire R156 (Path Tracing Steg 6): Adaptive DXR/Path Tracing quality tiers (0..3)
 *        with GPU-time + avatar-crowd hysteresis and VRAM-pressure safety override.
 */

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace firedodo_dxr_tier
{
enum class QualityTier : std::uint32_t
{
    Raster   = 0u, // DXR off or paused under VRAM pressure
    Hybrid   = 1u, // DXR sun shadows + reflections + 1-bounce GI (club-safe)
    PtDirect = 2u, // + ReSTIR DI (all 128 shadowed local lights) + 192 skinned parts
    PtFull   = 3u, // + Multi-Bounce GI & World-Space Radiance Cache + 256 skinned parts
};

enum class TransitionReason : std::uint32_t
{
    CalmScene       = 0u,
    UserLocked      = 1u,
    VramPressure    = 2u,
    GpuBudget       = 3u,
    AvatarCrowd     = 4u,
    FeatureCap      = 5u,
    TeleportWarmup  = 6u,
};

inline const char* tierName(QualityTier tier) noexcept
{
    switch (tier)
    {
    case QualityTier::Raster:   return "Raster";
    case QualityTier::Hybrid:   return "Hybrid";
    case QualityTier::PtDirect: return "PT Direct";
    case QualityTier::PtFull:   return "PT Full";
    default:                    return "Unknown";
    }
}

inline const char* reasonName(TransitionReason reason) noexcept
{
    switch (reason)
    {
    case TransitionReason::CalmScene:    return "calm-scene";
    case TransitionReason::UserLocked:   return "user-locked";
    case TransitionReason::VramPressure: return "vram-pressure";
    case TransitionReason::GpuBudget:    return "gpu-budget";
    case TransitionReason::AvatarCrowd:    return "avatar-crowd";
    case TransitionReason::FeatureCap:     return "feature-cap";
    case TransitionReason::TeleportWarmup: return "teleport-warmup";
    default:                               return "unknown";
    }
}

inline std::uint32_t skinnedPartCapForTier(QualityTier tier) noexcept
{
    switch (tier)
    {
    case QualityTier::Raster:   return 0u;
    case QualityTier::Hybrid:   return 128u;
    case QualityTier::PtDirect: return 192u;
    case QualityTier::PtFull:   return 256u;
    default:                    return 128u;
    }
}

struct QualityTierInputs
{
    std::int32_t userMode = 0;         // 0=Legacy Auto, 1=Hybrid (RT Only), 2=PT Balanced (Direct), 3=PT Full
    bool dxrEnabled = false;
    bool vramSuppressed = false;
    bool wantRestirDi = false;
    bool wantMultiBounceGi = false;
    double lastDxrTotalGpuMs = 0.0;    // AS + Trace + ReSTIR DI GPU time from previous frame
    std::uint32_t activeRiggedAvatars = 0u;
    bool ptVramSoftPressure = false;   // Wildfire R158: Shed PT -> RT-only (Hybrid) before pausing DXR completely
    bool teleportWarmupActive = false; // Wildfire R158: Hold Auto at most Hybrid (RT-only) while new region streams in
    double lastFrameTotalGpuMs = 0.0;  // I10: Full GPU frame time (ms) from previous frame (0 = unavailable/unit-test)
    bool rrActiveThisFrame = false;    // I10: True when DLSS-RR evaluated (adds incremental RR-vs-SR delta)
    bool autoReduce = false;           // True when user opts in to auto-reduce from target userMode (1..3) under heavy load
};

struct QualityTierUpdateResult
{
    QualityTier tier = QualityTier::Raster;
    QualityTier prevTier = QualityTier::Raster;
    TransitionReason reason = TransitionReason::CalmScene;
    std::uint32_t skinnedPartCap = 0u;
    double emaDxrGpuMs = 0.0;
    std::uint32_t activeRiggedAvatars = 0u;
    bool changed = false;
};

struct QualityTierController
{
    // Hysteresis windows prevent oscillation between tiers in dynamic scenes/clubs.
    static constexpr std::uint32_t kStepDownConfirmFrames = 45u;  // ~0.75s at 60 FPS
    static constexpr std::uint32_t kStepUpConfirmFrames   = 180u; // ~3.0s at 60 FPS

    // Step-down thresholds (base: AS + trace + ReSTIR; total adds denoise/RR overhead margin)
    static constexpr double kStepDown3To2GpuMs         = 11.0;
    static constexpr std::uint32_t kStepDown3To2Avatars = 28u;
    static constexpr double kStepDown2To1GpuMs         = 15.0;
    static constexpr std::uint32_t kStepDown2To1Avatars = 55u;
    static constexpr double kStepDown3To2TotalMs       = 17.0;
    static constexpr double kStepDown2To1TotalMs       = 21.0;

    // Step-up thresholds (strictly separated with ~35-50% hysteresis margin so PT Direct 5.5-6.5ms
    // scenes never ping-pong back into 12ms PT Full overload — BUG-09).
    static constexpr double kStepUp1To2GpuMs           = 9.5;
    static constexpr std::uint32_t kStepUp1To2Avatars  = 42u;
    static constexpr double kStepUp2To3GpuMs           = 5.2;
    static constexpr std::uint32_t kStepUp2To3Avatars  = 20u;
    static constexpr double kStepUp1To2TotalMs         = 15.5;
    static constexpr double kStepUp2To3TotalMs         = 11.2;
    // I10 + UX overhaul: Real-gameplay incremental RT + full-frame pacing thresholds when Auto-reduce
    // is active. Only step down when Path Tracing genuinely hurts playability (< ~30 FPS / > 33.3 ms for
    // Full -> Balanced, < ~25 FPS / > 40.0 ms for Balanced -> Hybrid), and recover cleanly once frame time
    // settles below ~26-31 ms (instead of downgrading smooth 45-55 FPS scenes into Hybrid).
    static constexpr double kStepDown3To2IncNoRrMs     = 18.0;
    static constexpr double kStepDown2To1IncNoRrMs     = 23.0;
    static constexpr double kStepUp1To2IncNoRrMs       = 15.0;
    static constexpr double kStepUp2To3IncNoRrMs       = 11.0;
    static constexpr double kStepDown3To2IncRrMs       = 20.0;
    static constexpr double kStepDown2To1IncRrMs       = 25.0;
    static constexpr double kStepUp1To2IncRrMs         = 16.5;
    static constexpr double kStepUp2To3IncRrMs         = 12.5;
    static constexpr double kFrameBudgetDown3To2Ms     = 33.3;
    static constexpr double kFrameBudgetDown2To1Ms     = 40.0;
    static constexpr double kFrameBudgetUp2To3Ms       = 26.0;
    static constexpr double kFrameBudgetUp1To2Ms       = 31.0;
    bool includesDenoiseAndRrOverhead = false;

    QualityTier activeTier = QualityTier::Raster;
    TransitionReason activeReason = TransitionReason::CalmScene;
    bool initialized = false;
    double emaDxrGpuMs = 0.0;
    bool hasEmaSample = false;
    double emaFrameTotalGpuMs = 0.0;
    bool hasFrameTotalEma = false;
    std::uint32_t overloadStreak = 0u;
    std::uint32_t calmStreak = 0u;
    // Wildfire R158 + BUG-09: True oscillation detector + per-scene PT Full GPU overhead memory.
    QualityTier lastStepUpFromTier = QualityTier::Raster;
    std::uint32_t framesSinceStepUp = 0u;
    std::uint32_t gpuOscillationLevel = 0u;
    double lastStepUpDirectEmaMs = 0.0;
    double measuredPtFullOverheadMs = 0.0;

    void reset() noexcept
    {
        activeTier = QualityTier::Raster;
        activeReason = TransitionReason::CalmScene;
        initialized = false;
        emaDxrGpuMs = 0.0;
        hasEmaSample = false;
        emaFrameTotalGpuMs = 0.0;
        hasFrameTotalEma = false;
        overloadStreak = 0u;
        calmStreak = 0u;
        lastStepUpFromTier = QualityTier::Raster;
        framesSinceStepUp = 0u;
        gpuOscillationLevel = 0u;
        lastStepUpDirectEmaMs = 0.0;
        measuredPtFullOverheadMs = 0.0;
    }

    static QualityTier maxFeatureTier(const QualityTierInputs& in) noexcept
    {
        if (!in.dxrEnabled || in.vramSuppressed)
        {
            return QualityTier::Raster;
        }
        if (in.wantMultiBounceGi)
        {
            return QualityTier::PtFull;
        }
        if (in.wantRestirDi)
        {
            return QualityTier::PtDirect;
        }
        return QualityTier::Hybrid;
    }

    QualityTierUpdateResult update(const QualityTierInputs& in) noexcept
    {
        const QualityTier prev = activeTier;
        const QualityTier capTier = maxFeatureTier(in);

        if (std::isfinite(in.lastDxrTotalGpuMs) && in.lastDxrTotalGpuMs > 0.0)
        {
            if (!hasEmaSample)
            {
                emaDxrGpuMs = in.lastDxrTotalGpuMs;
                hasEmaSample = true;
            }
            else
            {
                emaDxrGpuMs = emaDxrGpuMs * 0.88 + in.lastDxrTotalGpuMs * 0.12;
            }
        }
        if (std::isfinite(in.lastFrameTotalGpuMs) && in.lastFrameTotalGpuMs > 0.0)
        {
            if (!hasFrameTotalEma)
            {
                emaFrameTotalGpuMs = in.lastFrameTotalGpuMs;
                hasFrameTotalEma = true;
            }
            else
            {
                emaFrameTotalGpuMs = emaFrameTotalGpuMs * 0.88 + in.lastFrameTotalGpuMs * 0.12;
            }
        }

        // BUG-09: Only advance the oscillation-reset timer while actually sustaining the higher tier
        // (never wipe backoff/overhead memory just because we sat down at PtDirect for 60s in the same heavy scene!).
        const bool holdingHigherTier =
            (framesSinceStepUp > 0u) &&
            (static_cast<std::uint32_t>(activeTier) > static_cast<std::uint32_t>(lastStepUpFromTier));
        if (holdingHigherTier)
        {
            if (framesSinceStepUp < 3600u)
            {
                ++framesSinceStepUp;
            }
            else
            {
                gpuOscillationLevel = 0u;
                lastStepUpFromTier = QualityTier::Raster;
                framesSinceStepUp = 0u;
                measuredPtFullOverheadMs = 0.0;
            }
        }

        if (!in.dxrEnabled || in.vramSuppressed)
        {
            activeTier = QualityTier::Raster;
            activeReason = in.vramSuppressed ? TransitionReason::VramPressure : TransitionReason::FeatureCap;
            initialized = true;
            if (in.teleportWarmupActive)
            {
                // Entering a new region resets scene-specific GPU oscillation & overhead memory.
                gpuOscillationLevel = 0u;
                lastStepUpFromTier = QualityTier::Raster;
                framesSinceStepUp = 0u;
                lastStepUpDirectEmaMs = 0.0;
                measuredPtFullOverheadMs = 0.0;
            }
            overloadStreak = 0u;
            calmStreak = 0u;
            return makeResult(prev, in.activeRiggedAvatars);
        }

        // Explicit user-locked modes (1=Hybrid RT Only, 2=PT Balanced, 3=PT Full) respect feature toggles & VRAM guard.
        // When in.autoReduce is true, the selected userMode acts as the ceiling for adaptive scaling.
        const QualityTier targetCap = (in.userMode >= 1 && in.userMode <= 3)
            ? static_cast<QualityTier>(std::min(static_cast<std::uint32_t>(in.userMode), static_cast<std::uint32_t>(capTier)))
            : capTier;
        if (in.userMode >= 1 && in.userMode <= 3 && !in.autoReduce)
        {
            const QualityTier wanted = static_cast<QualityTier>(in.userMode);
            activeTier = targetCap;
            activeReason = (static_cast<std::uint32_t>(targetCap) < static_cast<std::uint32_t>(wanted))
                ? TransitionReason::FeatureCap
                : TransitionReason::UserLocked;
            initialized = true;
            overloadStreak = 0u;
            calmStreak = 0u;
            gpuOscillationLevel = 0u;
            lastStepUpFromTier = QualityTier::Raster;
            framesSinceStepUp = 0u;
            lastStepUpDirectEmaMs = 0.0;
            measuredPtFullOverheadMs = 0.0;
            return makeResult(prev, in.activeRiggedAvatars);
        }

        // Adaptive mode (legacy userMode == 0, or explicit userMode 1..3 with autoReduce enabled):
        // Cold-start / re-entry picks the safe tier immediately (capped at targetCap) instead of spiking
        // to Tier 3 PT Full inside a 75-avatar club.
        if (!initialized || activeTier == QualityTier::Raster)
        {
            QualityTier startTier = targetCap;
            TransitionReason startReason = TransitionReason::CalmScene;
            if (in.ptVramSoftPressure)
            {
                startTier = static_cast<QualityTier>(std::min(static_cast<std::uint32_t>(startTier), 1u));
                startReason = TransitionReason::VramPressure;
            }
            else if (in.teleportWarmupActive)
            {
                startTier = static_cast<QualityTier>(std::min(static_cast<std::uint32_t>(startTier), 1u));
                startReason = TransitionReason::TeleportWarmup;
            }
            else if (in.activeRiggedAvatars >= kStepDown2To1Avatars)
            {
                startTier = static_cast<QualityTier>(std::min(static_cast<std::uint32_t>(startTier), 1u));
                startReason = TransitionReason::AvatarCrowd;
            }
            else if (in.activeRiggedAvatars >= kStepDown3To2Avatars)
            {
                const std::uint32_t target = in.wantRestirDi ? 2u : 1u;
                startTier = static_cast<QualityTier>(std::min(static_cast<std::uint32_t>(startTier), target));
                startReason = TransitionReason::AvatarCrowd;
            }
            activeTier = startTier;
            activeReason = startReason;
            initialized = true;
            if (in.teleportWarmupActive)
            {
                // Entering a new region resets scene-specific GPU oscillation & overhead memory.
                gpuOscillationLevel = 0u;
                lastStepUpFromTier = QualityTier::Raster;
                framesSinceStepUp = 0u;
                lastStepUpDirectEmaMs = 0.0;
                measuredPtFullOverheadMs = 0.0;
            }
            overloadStreak = 0u;
            calmStreak = 0u;
            return makeResult(prev, in.activeRiggedAvatars);
        }

        if (static_cast<std::uint32_t>(activeTier) > static_cast<std::uint32_t>(targetCap))
        {
            activeTier = targetCap;
            activeReason = (static_cast<std::uint32_t>(targetCap) < static_cast<std::uint32_t>(capTier))
                ? TransitionReason::UserLocked
                : TransitionReason::FeatureCap;
            if (in.teleportWarmupActive)
            {
                // Entering a new region resets scene-specific GPU oscillation & overhead memory.
                gpuOscillationLevel = 0u;
                lastStepUpFromTier = QualityTier::Raster;
                framesSinceStepUp = 0u;
                lastStepUpDirectEmaMs = 0.0;
                measuredPtFullOverheadMs = 0.0;
            }
            overloadStreak = 0u;
            calmStreak = 0u;
            return makeResult(prev, in.activeRiggedAvatars);
        }

        // Wildfire R158: Soft VRAM pressure or active teleport warmup immediately caps Auto mode
        // at Tier 1 (Hybrid RT Only) to shed PT buffers/work while keeping Ray Tracing alive.
        if (in.ptVramSoftPressure || in.teleportWarmupActive)
        {
            if (static_cast<std::uint32_t>(activeTier) > static_cast<std::uint32_t>(QualityTier::Hybrid))
            {
                activeTier = QualityTier::Hybrid;
                activeReason = in.ptVramSoftPressure
                    ? TransitionReason::VramPressure
                    : TransitionReason::TeleportWarmup;
            }
            if (in.teleportWarmupActive)
            {
                // Entering a new region resets scene-specific GPU oscillation & overhead memory.
                gpuOscillationLevel = 0u;
                lastStepUpFromTier = QualityTier::Raster;
                framesSinceStepUp = 0u;
                lastStepUpDirectEmaMs = 0.0;
                measuredPtFullOverheadMs = 0.0;
            }
            overloadStreak = 0u;
            calmStreak = 0u;
            return makeResult(prev, in.activeRiggedAvatars);
        }

        // Check step-down triggers from activeTier (I10: split denoise-only vs RR incremental thresholds
        // AND compare total GPU frame time against real frame-time budget when available).
        const bool useSplitIncThresholds = includesDenoiseAndRrOverhead && (in.lastFrameTotalGpuMs > 0.0 || in.rrActiveThisFrame);
        const double effStepDown3To2Ms = !includesDenoiseAndRrOverhead
            ? kStepDown3To2GpuMs
            : (useSplitIncThresholds
                ? (in.rrActiveThisFrame ? kStepDown3To2IncRrMs : kStepDown3To2IncNoRrMs)
                : kStepDown3To2TotalMs);
        const double effStepDown2To1Ms = !includesDenoiseAndRrOverhead
            ? kStepDown2To1GpuMs
            : (useSplitIncThresholds
                ? (in.rrActiveThisFrame ? kStepDown2To1IncRrMs : kStepDown2To1IncNoRrMs)
                : kStepDown2To1TotalMs);
        bool overloaded = false;
        TransitionReason downReason = TransitionReason::GpuBudget;
        if (activeTier == QualityTier::PtFull)
        {
            const bool crowdOver = (in.activeRiggedAvatars >= kStepDown3To2Avatars);
            const bool rtOver = hasEmaSample && (emaDxrGpuMs > effStepDown3To2Ms);
            const bool frameOver = hasFrameTotalEma && (emaFrameTotalGpuMs > kFrameBudgetDown3To2Ms) &&
                (!hasEmaSample || emaDxrGpuMs > 5.0);
            const bool gpuOver = rtOver || frameOver;
            overloaded = crowdOver || gpuOver;
            downReason = crowdOver ? TransitionReason::AvatarCrowd : TransitionReason::GpuBudget;
        }
        else if (activeTier == QualityTier::PtDirect)
        {
            const bool crowdOver = (in.activeRiggedAvatars >= kStepDown2To1Avatars);
            const bool rtOver = hasEmaSample && (emaDxrGpuMs > effStepDown2To1Ms);
            const bool frameOver = hasFrameTotalEma && (emaFrameTotalGpuMs > kFrameBudgetDown2To1Ms) &&
                (!hasEmaSample || emaDxrGpuMs > 6.5);
            const bool gpuOver = rtOver || frameOver;
            overloaded = crowdOver || gpuOver;
            downReason = crowdOver ? TransitionReason::AvatarCrowd : TransitionReason::GpuBudget;
        }

        if (overloaded)
        {
            calmStreak = 0u;
            ++overloadStreak;
            if (overloadStreak >= kStepDownConfirmFrames)
            {
                const std::uint32_t nextRaw = (static_cast<std::uint32_t>(activeTier) > 1u)
                    ? (static_cast<std::uint32_t>(activeTier) - 1u)
                    : 1u;
                // Skip PtDirect if user disabled ReSTIR DI and we stepped down from PtFull.
                const QualityTier nextTier = (nextRaw == static_cast<std::uint32_t>(QualityTier::PtDirect) && !in.wantRestirDi)
                    ? QualityTier::Hybrid
                    : static_cast<QualityTier>(nextRaw);
                // Wildfire R159 + BUG-09 + Phase 2 (F16): Apply anti-oscillation step-up backoff (up to 32x = ~96s) AND
                // measure per-scene PT Full GPU overhead on both PtFull->PtDirect and PtFull->Hybrid step-downs.
                if ((downReason == TransitionReason::GpuBudget || downReason == TransitionReason::AvatarCrowd) &&
                    lastStepUpFromTier == nextTier &&
                    framesSinceStepUp > 0u &&
                    framesSinceStepUp < 3600u)
                {
                    gpuOscillationLevel = std::min(gpuOscillationLevel + 1u, 5u);
                    if (downReason == TransitionReason::GpuBudget &&
                        activeTier == QualityTier::PtFull &&
                        (nextTier == QualityTier::PtDirect || nextTier == QualityTier::Hybrid) &&
                        hasEmaSample &&
                        lastStepUpDirectEmaMs > 0.0)
                    {
                        const double obsOverhead = std::clamp(emaDxrGpuMs - lastStepUpDirectEmaMs, 1.0, 5.8);
                        measuredPtFullOverheadMs = std::max(measuredPtFullOverheadMs, obsOverhead);
                    }
                }
                activeTier = nextTier;
                activeReason = downReason;
                overloadStreak = 0u;
            }
            return makeResult(prev, in.activeRiggedAvatars);
        }

        overloadStreak = 0u;

        // Check step-up eligibility when below targetCap
        if (static_cast<std::uint32_t>(activeTier) < static_cast<std::uint32_t>(targetCap))
        {
            const double effBaseStepUp1To2Ms = !includesDenoiseAndRrOverhead
                ? kStepUp1To2GpuMs
                : (useSplitIncThresholds
                    ? (in.rrActiveThisFrame ? kStepUp1To2IncRrMs : kStepUp1To2IncNoRrMs)
                    : kStepUp1To2TotalMs);
            const double effBaseStepUp2To3Ms = !includesDenoiseAndRrOverhead
                ? kStepUp2To3GpuMs
                : (useSplitIncThresholds
                    ? (in.rrActiveThisFrame ? kStepUp2To3IncRrMs : kStepUp2To3IncNoRrMs)
                    : kStepUp2To3TotalMs);
            bool calmEnough = false;
            if (activeTier == QualityTier::Hybrid)
            {
                // Phase 2 (F16): When !wantRestirDi && wantMultiBounceGi, Hybrid steps directly to PtFull;
                // enforce the stricter PtFull threshold to avoid Hybrid <-> PtFull oscillation.
                const bool jumpToPtFull = (!in.wantRestirDi && in.wantMultiBounceGi &&
                    static_cast<std::uint32_t>(targetCap) >= static_cast<std::uint32_t>(QualityTier::PtFull));
                const double effStepUpMs = jumpToPtFull
                    ? ((measuredPtFullOverheadMs > 0.0)
                        ? std::min(effBaseStepUp2To3Ms, effStepDown3To2Ms - measuredPtFullOverheadMs - 0.4)
                        : effBaseStepUp2To3Ms)
                    : effBaseStepUp1To2Ms;
                const std::uint32_t effStepUpAvatars = jumpToPtFull ? kStepUp2To3Avatars : kStepUp1To2Avatars;
                const double frameUpBudgetMs = jumpToPtFull ? kFrameBudgetUp2To3Ms : kFrameBudgetUp1To2Ms;
                const bool frameCalm = !hasFrameTotalEma || (emaFrameTotalGpuMs < frameUpBudgetMs);
                const bool gpuCalm = (!hasEmaSample || (emaDxrGpuMs < effStepUpMs)) && frameCalm;
                calmEnough = gpuCalm && (in.activeRiggedAvatars <= effStepUpAvatars);
            }
            else if (activeTier == QualityTier::PtDirect)
            {
                const double effStepUp2To3Ms = (measuredPtFullOverheadMs > 0.0)
                    ? std::min(effBaseStepUp2To3Ms, effStepDown3To2Ms - measuredPtFullOverheadMs - 0.4)
                    : effBaseStepUp2To3Ms;
                const bool frameCalm = !hasFrameTotalEma || (emaFrameTotalGpuMs < kFrameBudgetUp2To3Ms);
                const bool gpuCalm = (!hasEmaSample || (emaDxrGpuMs < effStepUp2To3Ms)) && frameCalm;
                calmEnough = gpuCalm && (in.activeRiggedAvatars <= kStepUp2To3Avatars);
            }

            if (calmEnough)
            {
                ++calmStreak;
                const std::uint32_t reqCalmFrames = kStepUpConfirmFrames << gpuOscillationLevel;
                if (calmStreak >= reqCalmFrames)
                {
                    const QualityTier prevStepTier = activeTier;
                    std::uint32_t nextRaw = static_cast<std::uint32_t>(activeTier) + 1u;
                    if (nextRaw == static_cast<std::uint32_t>(QualityTier::PtDirect) && !in.wantRestirDi && in.wantMultiBounceGi)
                    {
                        nextRaw = static_cast<std::uint32_t>(QualityTier::PtFull);
                    }
                    activeTier = static_cast<QualityTier>(std::min(nextRaw, static_cast<std::uint32_t>(targetCap)));
                    activeReason = TransitionReason::CalmScene;
                    lastStepUpFromTier = prevStepTier;
                    framesSinceStepUp = 1u;
                    if (activeTier == QualityTier::PtFull && hasEmaSample)
                    {
                        lastStepUpDirectEmaMs = emaDxrGpuMs;
                    }
                    calmStreak = 0u;
                }
            }
            else
            {
                calmStreak = 0u;
            }
        }
        else
        {
            calmStreak = 0u;
        }

        return makeResult(prev, in.activeRiggedAvatars);
    }

private:
    QualityTierUpdateResult makeResult(QualityTier prev, std::uint32_t avatars) const noexcept
    {
        QualityTierUpdateResult r{};
        r.tier = activeTier;
        r.prevTier = prev;
        r.reason = activeReason;
        r.skinnedPartCap = skinnedPartCapForTier(activeTier);
        r.emaDxrGpuMs = emaDxrGpuMs;
        r.activeRiggedAvatars = avatars;
        r.changed = (activeTier != prev);
        return r;
    }
};
} // namespace firedodo_dxr_tier
