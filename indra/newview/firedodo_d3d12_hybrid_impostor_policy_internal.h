// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_hybrid_impostor_policy_internal.h
 * @brief Round 51: Hybrid Generated-LOD (near/mid) + Distant Impostor Billboard policy.
 *
 * Pure policy header (no LL headers, compiles cleanly under /W4 /WX) that governs
 * distant impostor activation when FiredodoAvatarGeneratedLods is active:
 * - Protects all nearby avatars (rank < seatCap OR within minDistMeters with 2 m hysteresis)
 *   in full 3D with Generated LODs, as well as any distant avatar the user zooms in on.
 * - Smoothly transitions distant crowd overflow (> minDistMeters and rank >= seatCap) to
 *   1-quad impostor billboards once their GPU impostor bake is ready, preventing white
 *   loading-crystal flashes for already-visible 3D avatars and capping steady rebake cadence.
 * - Remains 100% inactive when generatedLodMode is false (preserves classic non-LOD & all W21
 *   offline regression fixtures byte-identically) or when FIREDODO_D3D12_HYBRID_DISTANT_IMPOSTORS=0.
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace firedodo_d3d12_hybrid_impostor
{
    inline constexpr std::uint32_t kDefaultHybridSeatCap = 24u;
    inline constexpr std::uint32_t kMinHybridSeatCap = 8u;
    // Round 120: In adaptive 3-zone Generated-LOD mode, do not auto-regulate below 12 seats
    // (12 Generated-LOD avatars already cost less than 8 un-LOD'd avatars, while preventing
    // nearby 9-12 m club avatars from collapsing into giant pixelated impostors). Explicit
    // user seatCap overrides or non-3-zone mode still respect kMinHybridSeatCap (8).
    inline constexpr std::uint32_t kAdaptive3ZoneMinRegulatedSeatCap = 12u;
    inline constexpr std::uint32_t kMaxHybridSeatCap = 64u;
    // Round 52: Keep dense-cluster 3D overflow tight (+2 extra seats within 12 m) so walking
    // into a 30-avatar dancefloor does not override the user's seatCap (e.g. 16) up to 28-29
    // full-3D avatars and triple rigged slices.
    inline constexpr std::uint32_t kHybridNearExtra3DSeats = 2u;
    inline constexpr std::uint32_t kHybridActivateHysteresisAvatars = 2u;
    // Round 120: Align near-3D impostor floor with R118's 12 m uniform Creator-LOD-3 zone
    // (10.5 m re-entry hysteresis) so avatars filling half a 4K screen stay in 3D/Generated-LOD.
    inline constexpr float kDefaultHybridMinDistMeters = 12.0f;
    inline constexpr float kMinHybridMinDistMeters = 6.0f;
    inline constexpr float kMaxHybridMinDistMeters = 60.0f;
    inline constexpr float kHybridDistHysteresisMeters = 1.5f;
    // Round 120: Source vertex estimates are pre-Generated-LOD (modern SL club avatars average
    // 700k-900k raw source verts before Generated LOD decimates mid-range avatars by 50-70%).
    // Raise hybrid source-vert caps so 16-22 Generated-LOD avatars can actually be admitted
    // and governed by the closed-loop GPU + 2bAv auto-regulator instead of hard-capping at ~9-11.
    inline constexpr std::uint32_t kHybridCrowd3DVertCap = 15000000u;
    inline constexpr std::uint64_t kHybridProtectedOuterNearVertBudget = 12000000ull;
    inline constexpr std::uint64_t kHybridProtectedOuterNearRetainVertBudget = 13500000ull;
    inline constexpr std::uint64_t kHybridHardProtected3DVertCeiling = 16000000ull;
    inline constexpr std::uint32_t kHybridSteadyPosePeriodFrames = 150u;
    inline constexpr std::uint32_t kClassicBodyMaxSkinCadence = 2u;
    // Round 52: Cap keep3DBaking seats & dwell so distant avatars waiting on a missing texture
    // cannot hold 6-8 extra 3D seats for minutes and trigger arena compactions.
    inline constexpr std::uint32_t kHybridMaxKeep3DBakingSeats = 2u;
    inline constexpr std::uint32_t kHybridMaxKeep3DBakingFrames = 180u;
    // Round 52: Tighter per-frame bake CPU slices in hybrid mode + defer bakes on busy upload frames
    // so aborted first-bake attempts never burn 5-7 ms/frame with bakes=0 inside dense clusters.
    inline constexpr double kHybridBakeTimeBudgetMs = 1.2;
    inline constexpr double kHybridAngleRebakeTimeBudgetMs = 7.5;
    inline constexpr double kHybridFirstAngleRebakeTotalBudgetMs = 10.0;
    inline constexpr double kHybridSuppressedBakeTimeSliceMs = 1.2;
    inline constexpr double kHybridPreparedBakeTimeSliceMs = 1.8;
    inline constexpr std::uint64_t kHybridBakeDeferUploadBytes = 1024ull * 1024ull;
    inline constexpr std::uint64_t kHybridBakeDeferUploadBytesSteady = 4ull * 1024ull * 1024ull;
    // Round 52: Smooth near-cluster synchronous rigged packing (4 MiB / 98k verts per frame vs 12 MiB)
    // when not in a camera snap-back burst, cutting 9 ms attRigPackMs spikes across 2-3 smooth frames.
    inline constexpr std::uint32_t kHybridNearRiggedUploadVertsPerFrame = 98304u;
    inline constexpr std::uint64_t kHybridNearRiggedUploadBytesPerFrame = 4ull * 1024ull * 1024ull;
    // Round 59 + Round 120: Closed-loop GPU + avatar-only (Step 2bAv) CPU auto crowd regulator
    // on top of HybridImpostorController. Default ON in generated-LOD interactive mode.
    inline constexpr double kDefaultAutoRegTargetGpuMs = 15.0;      // ~66 FPS GPU ceiling
    inline constexpr double kDefaultAutoRegTargetHarvestMs = 11.5;  // Step 2bAv avatar harvest ceiling
    inline constexpr double kMinAutoRegTargetGpuMs = 6.0;
    inline constexpr double kMaxAutoRegTargetGpuMs = 50.0;
    inline constexpr double kMinAutoRegTargetHarvestMs = 4.0;
    inline constexpr double kMaxAutoRegTargetHarvestMs = 40.0;
    inline constexpr double kAutoRegRecoverGpuRatio = 0.78;         // < 11.7 ms at default 15 ms target
    inline constexpr double kAutoRegRecoverHarvestRatio = 0.74;     // < 8.51 ms at default 11.5 ms target
    inline constexpr double kAutoRegEmaAlpha = 0.08;                // ~12-frame EMA smoothing
    inline constexpr double kAutoRegOutlierCapMs = 250.0;           // ignore compaction/startup spikes
    inline constexpr std::uint32_t kAutoRegConfirmOverFrames = 30u;
    inline constexpr std::uint32_t kAutoRegConfirmUnderFrames = 120u;
    inline constexpr std::uint32_t kAutoRegMinDwellFrames = 90u;
    inline constexpr std::uint32_t kAutoRegStepDownSeats = 2u;
    inline constexpr std::uint32_t kAutoRegStepUpSeats = 1u;
    // Round 64 (Gap Rang 1): Cost-weighted avatar crowd ranking under auto-regulator pressure.
    // Preserves pure distance order inside minDistMeters & self-proximity protection; beyond
    // minDistMeters under GPU/CPU pressure, heavy avatars (high rigged vertices / ready faces)
    // accrue a bounded effective-distance penalty so lag-heavy avatars transition to impostors first.
    inline constexpr std::uint32_t kCostRankBaseRiggedVerts = 35000u;
    inline constexpr std::uint32_t kCostRankVertStep = 35000u;
    inline constexpr float kCostRankMetersPerVertStep = 2.5f;
    inline constexpr std::uint32_t kCostRankBaseReadyFaces = 24u;
    inline constexpr std::uint32_t kCostRankFaceStep = 24u;
    inline constexpr float kCostRankMetersPerFaceStep = 1.5f;
    inline constexpr float kCostRankMaxPenaltyMeters = 25.0f;
    // Round 70 + Round 72: Classic-mode anti-crystal shield, crowd pressure policy,
    // provisional first impostor publication, and interactive white-crystal suppression.
    // All hooks are strictly inert when !interactiveClient (W21 offline fixtures remain
    // 100% byte-identical) or when overridden via env switches.
    inline constexpr std::uint32_t kClassicMaxKeep3DBakingSeats = 8u;
    inline constexpr std::uint32_t kClassicMaxKeep3DBakingFrames = 240u;
    inline constexpr std::uint32_t kClassicArrivalColdThreshold = 6u;
    inline constexpr std::uint32_t kClassicArrivalFirstBakeMaxPerFrame = 4u;
    inline constexpr std::uint32_t kClassicArrivalPreBakeWakesMaxPerFrame = 4u;
    inline constexpr std::uint32_t kClassicPressureMinCrowdCount = 12u;
    inline constexpr std::uint32_t kProvisionalMeshGraceFrames = 45u;
    inline constexpr std::uint32_t kProvisionalMeshGraceStreak = 2u;

    struct HybridImpostorConfig
    {
        bool enabled = true;
        std::uint32_t seatCapOverride = 0u; // 0 = derive from slider or default 24
        float minDistMeters = kDefaultHybridMinDistMeters;
        bool autoRegulatorEnabled = true;
        bool costWeightedRankEnabled = true;
        bool classicKeep3DWhileBakingEnabled = true;
        bool classicPressureCrowdOptEnabled = true;
        bool provisionalFirstImpostorEnabled = true;
        bool interactiveLoadingCrystalsEnabled = false;
        bool adaptive3ZoneAvatarsEnabled = true;
        bool respectLowLegacySlider = false;
        double targetGpuMs = kDefaultAutoRegTargetGpuMs;
        double targetHarvestMs = kDefaultAutoRegTargetHarvestMs;
    };

    struct HybridImpostorDecision
    {
        bool active = false;
        std::uint32_t seatCap = 0u;           // 0 when inactive
        std::uint32_t maxNearProtected3D = 0u; // upper rank cap for distance-based 3D protection
        float minDistMeters = kDefaultHybridMinDistMeters;
        std::uint32_t desiredSeatCap = 0u;
        bool autoRegChanged = false;
        bool autoRegUnderPressure = false;
        double gpuEmaMs = 0.0;
        double harvestEmaMs = 0.0;
    };

    struct HybridImpostorTelemetry
    {
        std::atomic<std::uint32_t> active{0u};
        std::atomic<std::uint32_t> seatCap{0u};
        std::atomic<std::uint32_t> impostorCount{0u};
        std::atomic<std::uint32_t> keep3DBakingCount{0u};
        std::atomic<std::uint64_t> classicBodySyncCount{0u};
        std::atomic<std::uint64_t> bakeDeferredBusyCount{0u};
        std::atomic<std::uint32_t> autoRegEnabled{0u};
        std::atomic<std::uint32_t> regulatedSeatCap{0u};
        std::atomic<std::uint64_t> regStepDowns{0u};
        std::atomic<std::uint64_t> regStepUps{0u};
        std::atomic<std::uint32_t> gpuEmaTenthsMs{0u};
        std::atomic<std::uint32_t> harvEmaTenthsMs{0u};
        std::atomic<std::uint32_t> costWeightedRankEnabled{0u};
        std::atomic<std::uint32_t> costWeightedRankActive{0u};
        std::atomic<std::uint64_t> costWeightedPenalizedAvatars{0u};
        std::atomic<std::uint64_t> costWeightedReorders{0u};
        std::atomic<std::uint32_t> autoRegUnderPressure{0u};
        std::atomic<std::uint32_t> active3DCrowdCount{0u};
        std::atomic<std::uint32_t> classicKeep3DBakingCount{0u};
        std::atomic<std::uint32_t> classicPressureActive{0u};
        std::atomic<std::uint64_t> classicArrivalBoostFrames{0u};
        std::atomic<std::uint64_t> provisionalFirstTilesPublished{0u};
        std::atomic<std::uint64_t> loadingCrystalsSuppressed{0u};
        std::atomic<std::uint32_t> adaptive3ZoneActive{0u};
        std::atomic<std::uint64_t> angleRebakesScheduled{0u};
        std::atomic<std::uint64_t> angleRebakesDeferred{0u};
        std::atomic<std::uint64_t> angleRebakesSubmitted{0u};
        std::atomic<std::uint64_t> angleRebakesPromoted{0u};
        std::atomic<std::uint64_t> angleRebakesProvPromoted{0u};
        std::atomic<std::uint64_t> angleRebakesGpuRejected{0u};
        std::atomic<std::uint64_t> angleRebakesAborted{0u};
    };

    inline HybridImpostorTelemetry sHybridTelemetry{};

    inline bool parseHybridEnabledStr(const char* raw) noexcept
    {
        // Default ON unless explicitly disabled with 0/false/off/no.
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

    inline bool parseOptInEnabledStr(const char* raw) noexcept
    {
        // Default OFF unless explicitly enabled with 1/true/on/yes.
        if (!raw || raw[0] == '\0')
        {
            return false;
        }
        const char c0 = raw[0];
        if (c0 == '1' || c0 == 't' || c0 == 'T' || c0 == 'y' || c0 == 'Y')
        {
            return true;
        }
        if ((c0 == 'o' || c0 == 'O') && (raw[1] == 'n' || raw[1] == 'N'))
        {
            return true;
        }
        return false;
    }

    inline std::uint32_t parseHybridSeatCapStr(const char* raw) noexcept
    {
        if (!raw || raw[0] == '\0')
        {
            return 0u;
        }
        char* endPtr = nullptr;
        const unsigned long v = std::strtoul(raw, &endPtr, 10);
        if (endPtr == raw || v == 0ul)
        {
            return 0u;
        }
        return static_cast<std::uint32_t>(std::clamp<unsigned long>(v, kMinHybridSeatCap, kMaxHybridSeatCap));
    }

    inline float parseHybridMinDistStr(const char* raw) noexcept
    {
        if (!raw || raw[0] == '\0')
        {
            return kDefaultHybridMinDistMeters;
        }
        char* endPtr = nullptr;
        const float v = std::strtof(raw, &endPtr);
        if (endPtr == raw || !std::isfinite(v) || v <= 0.0f)
        {
            return kDefaultHybridMinDistMeters;
        }
        return std::clamp(v, kMinHybridMinDistMeters, kMaxHybridMinDistMeters);
    }

    inline double parseHybridTargetMsStr(
        const char* raw,
        double defaultMs,
        double minMs,
        double maxMs) noexcept
    {
        if (!raw || raw[0] == '\0')
        {
            return defaultMs;
        }
        char* endPtr = nullptr;
        const double v = std::strtod(raw, &endPtr);
        if (endPtr == raw || !std::isfinite(v) || v <= 0.0)
        {
            return defaultMs;
        }
        return std::clamp(v, minMs, maxMs);
    }

    inline HybridImpostorConfig readHybridConfigFromEnv() noexcept
    {
        HybridImpostorConfig cfg{};
#if defined(_MSC_VER)
        auto readEnv = [](const char* name, auto&& applyFn) noexcept {
            char* raw = nullptr;
            std::size_t len = 0u;
            if (_dupenv_s(&raw, &len, name) == 0 && raw != nullptr)
            {
                applyFn(raw);
                std::free(raw);
            }
        };
        readEnv("FIREDODO_D3D12_HYBRID_DISTANT_IMPOSTORS", [&](const char* v) noexcept {
            cfg.enabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_HYBRID_SEAT_CAP", [&](const char* v) noexcept {
            cfg.seatCapOverride = parseHybridSeatCapStr(v);
        });
        readEnv("FIREDODO_D3D12_HYBRID_MIN_DIST_M", [&](const char* v) noexcept {
            cfg.minDistMeters = parseHybridMinDistStr(v);
        });
        readEnv("FIREDODO_D3D12_AUTO_CROWD_REGULATOR", [&](const char* v) noexcept {
            cfg.autoRegulatorEnabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_COST_WEIGHTED_CROWD_RANK", [&](const char* v) noexcept {
            cfg.costWeightedRankEnabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_CLASSIC_KEEP3D_WHILE_BAKING", [&](const char* v) noexcept {
            cfg.classicKeep3DWhileBakingEnabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_CLASSIC_PRESSURE_CROWD_OPT", [&](const char* v) noexcept {
            cfg.classicPressureCrowdOptEnabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_PROVISIONAL_FIRST_IMPOSTOR", [&](const char* v) noexcept {
            cfg.provisionalFirstImpostorEnabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_LOADING_CRYSTAL_MARKERS", [&](const char* v) noexcept {
            cfg.interactiveLoadingCrystalsEnabled = parseOptInEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_ADAPTIVE_3ZONE_AVATARS", [&](const char* v) noexcept {
            cfg.adaptive3ZoneAvatarsEnabled = parseHybridEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_HYBRID_RESPECT_LOW_SLIDER", [&](const char* v) noexcept {
            cfg.respectLowLegacySlider = parseOptInEnabledStr(v);
        });
        readEnv("FIREDODO_D3D12_CROWD_TARGET_GPU_MS", [&](const char* v) noexcept {
            cfg.targetGpuMs = parseHybridTargetMsStr(
                v, kDefaultAutoRegTargetGpuMs, kMinAutoRegTargetGpuMs, kMaxAutoRegTargetGpuMs);
        });
        readEnv("FIREDODO_D3D12_CROWD_TARGET_HARVEST_MS", [&](const char* v) noexcept {
            cfg.targetHarvestMs = parseHybridTargetMsStr(
                v, kDefaultAutoRegTargetHarvestMs, kMinAutoRegTargetHarvestMs, kMaxAutoRegTargetHarvestMs);
        });
#else
        cfg.enabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_HYBRID_DISTANT_IMPOSTORS"));
        cfg.seatCapOverride = parseHybridSeatCapStr(std::getenv("FIREDODO_D3D12_HYBRID_SEAT_CAP"));
        cfg.minDistMeters = parseHybridMinDistStr(std::getenv("FIREDODO_D3D12_HYBRID_MIN_DIST_M"));
        cfg.autoRegulatorEnabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_AUTO_CROWD_REGULATOR"));
        cfg.costWeightedRankEnabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_COST_WEIGHTED_CROWD_RANK"));
        cfg.classicKeep3DWhileBakingEnabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_CLASSIC_KEEP3D_WHILE_BAKING"));
        cfg.classicPressureCrowdOptEnabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_CLASSIC_PRESSURE_CROWD_OPT"));
        cfg.provisionalFirstImpostorEnabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_PROVISIONAL_FIRST_IMPOSTOR"));
        cfg.interactiveLoadingCrystalsEnabled = parseOptInEnabledStr(std::getenv("FIREDODO_D3D12_LOADING_CRYSTAL_MARKERS"));
        cfg.adaptive3ZoneAvatarsEnabled = parseHybridEnabledStr(std::getenv("FIREDODO_D3D12_ADAPTIVE_3ZONE_AVATARS"));
        cfg.respectLowLegacySlider = parseOptInEnabledStr(std::getenv("FIREDODO_D3D12_HYBRID_RESPECT_LOW_SLIDER"));
        cfg.targetGpuMs = parseHybridTargetMsStr(
            std::getenv("FIREDODO_D3D12_CROWD_TARGET_GPU_MS"),
            kDefaultAutoRegTargetGpuMs, kMinAutoRegTargetGpuMs, kMaxAutoRegTargetGpuMs);
        cfg.targetHarvestMs = parseHybridTargetMsStr(
            std::getenv("FIREDODO_D3D12_CROWD_TARGET_HARVEST_MS"),
            kDefaultAutoRegTargetHarvestMs, kMinAutoRegTargetHarvestMs, kMaxAutoRegTargetHarvestMs);
#endif
        return cfg;
    }

    inline const HybridImpostorConfig& cachedHybridConfig() noexcept
    {
        static const HybridImpostorConfig sCfg = readHybridConfigFromEnv();
        return sCfg;
    }

    [[nodiscard]] inline bool classicKeep3DWhileBakingEnabled() noexcept
    {
        return cachedHybridConfig().classicKeep3DWhileBakingEnabled;
    }

    [[nodiscard]] inline bool classicPressureCrowdOptEnabled() noexcept
    {
        return cachedHybridConfig().classicPressureCrowdOptEnabled;
    }

    [[nodiscard]] inline bool provisionalFirstImpostorEnabled() noexcept
    {
        return cachedHybridConfig().provisionalFirstImpostorEnabled;
    }

    [[nodiscard]] inline bool interactiveLoadingCrystalsEnabled() noexcept
    {
        return cachedHybridConfig().interactiveLoadingCrystalsEnabled;
    }

    [[nodiscard]] inline bool adaptive3ZoneAvatarsEnabled() noexcept
    {
        return cachedHybridConfig().adaptive3ZoneAvatarsEnabled;
    }

    // Round 120: Prefer avatar-only Step 2bAv harvest timing for crowd auto-regulation so
    // static club room geometry (Step 2a) cannot cause false avatar throttling or lock seatCap
    // at the floor when avatar harvest itself is fast. Falls back to total harvest only when
    // avatar-only timing has not yet been sampled.
    [[nodiscard]] inline double selectAutoRegHarvestMs(
        double avatarHarvestMs,
        double totalHarvestMs) noexcept
    {
        if (std::isfinite(avatarHarvestMs) && avatarHarvestMs > 0.0)
        {
            return avatarHarvestMs;
        }
        return totalHarvestMs;
    }

    // Round 74: 3-zone adaptive avatar policy (Zone 1: 0-10 m full 3D, Zone 2: 10-25 m Generated LOD
    // with closed-loop GPU+CPU Auto Crowd Regulator, Zone 3: distant 1-quad impostors).
    // Prevents an old low legacy Firestorm slider (e.g. 12) from starving the 3-zone adaptive budget
    // (24 default starting ceiling, auto-regulated down to 8 only if hardware exceeds target ms).
    // Explicit FIREDODO_D3D12_HYBRID_SEAT_CAP or FIREDODO_D3D12_HYBRID_RESPECT_LOW_SLIDER=1 always wins.
    [[nodiscard]] inline std::uint32_t computeAdaptive3ZoneSliderInput(
        bool adaptive3ZoneActive,
        bool respectLowLegacySlider,
        std::uint32_t rawSliderMaxNonImpostors,
        std::uint32_t sliderUnlimitedValue) noexcept
    {
        if (!adaptive3ZoneActive || respectLowLegacySlider)
        {
            return rawSliderMaxNonImpostors;
        }
        if (rawSliderMaxNonImpostors >= 1u &&
            rawSliderMaxNonImpostors < kDefaultHybridSeatCap &&
            rawSliderMaxNonImpostors < sliderUnlimitedValue)
        {
            return kDefaultHybridSeatCap;
        }
        return rawSliderMaxNonImpostors;
    }

    struct CrowdVertexAndNearCaps
    {
        std::uint32_t crowd3DVertCap = 3500000u;
        std::uint64_t protectedOuterNearVertBudget = 4000000ull;
        std::uint64_t protectedOuterNearRetainVertBudget = 4600000ull;
        std::uint64_t hardProtected3DVertCeiling = 5200000ull;
        std::uint32_t protectedCoreNearSeatCap = 0u; // 0 = legacy uncapped; >0 caps <=4.5 m core 3D seats
        std::uint32_t protectedOuterNearSeatCap = 16u;
        std::uint32_t protectedOuterNearRetainSeatCap = 18u;
    };

    // Round 74 + Animated Proxy Unified Budget:
    // - In hybrid Generated-LOD mode (non-proxy), use R120 scaled caps.
    // - In Animated 3D Proxy mode (when SplitCrowdRegulator disables HybridImpostorController),
    //   use an explicit balanced 7M-vert budget with a bounded <=4.5 m core seat cap so 10-14
    //   near avatars stay full 3D without falling back to the accidental 3.5M legacy cap OR
    //   letting 20+ dense dance-floor avatars blow past RiggedBindArena / VRAM limits.
    // - Outside both modes (including W21 offline fixtures), preserve 100% identical legacy caps.
    [[nodiscard]] inline CrowdVertexAndNearCaps computeCrowdVertexAndNearCaps(
        bool hybridDistantImpostorsActive,
        std::uint32_t envCrowd3DVertCap,
        std::uint32_t maxNonImpostors,
        bool animatedProxyModeActive = false) noexcept
    {
        CrowdVertexAndNearCaps out{};
        if (!hybridDistantImpostorsActive)
        {
            if (animatedProxyModeActive)
            {
                out.crowd3DVertCap = (envCrowd3DVertCap != 0u) ? envCrowd3DVertCap : 7000000u;
                out.protectedOuterNearVertBudget = 6500000ull;
                out.protectedOuterNearRetainVertBudget = 7500000ull;
                out.hardProtected3DVertCeiling = 8500000ull;
                // Keep BOTH <=4.5 m core and 4.5-8 m outer near protection bounded by maxNonImpostors
                // (clamped 6..14) so dense dance floors never expand full3D to 18-20 seats and bloat
                // RiggedBindArena VRAM past 1.5 GB.
                const std::uint32_t unifiedNearSeatCap = std::clamp<std::uint32_t>(maxNonImpostors, 6u, 14u);
                out.protectedCoreNearSeatCap = unifiedNearSeatCap;
                out.protectedOuterNearSeatCap = unifiedNearSeatCap;
                out.protectedOuterNearRetainSeatCap = unifiedNearSeatCap;
                return out;
            }
            out.crowd3DVertCap = (envCrowd3DVertCap != 0u) ? envCrowd3DVertCap : 3500000u;
            out.protectedOuterNearVertBudget = 4000000ull;
            out.protectedOuterNearRetainVertBudget = 4600000ull;
            out.hardProtected3DVertCeiling = 5200000ull;
            out.protectedCoreNearSeatCap = 0u;
            out.protectedOuterNearSeatCap = std::min<std::uint32_t>(std::max<std::uint32_t>(maxNonImpostors + 4u, 16u), 20u);
            out.protectedOuterNearRetainSeatCap = std::min<std::uint32_t>(out.protectedOuterNearSeatCap + 2u, 22u);
            return out;
        }
        out.crowd3DVertCap = (envCrowd3DVertCap != 0u) ? envCrowd3DVertCap : kHybridCrowd3DVertCap;
        out.protectedOuterNearVertBudget = kHybridProtectedOuterNearVertBudget;
        out.protectedOuterNearRetainVertBudget = kHybridProtectedOuterNearRetainVertBudget;
        out.hardProtected3DVertCeiling = kHybridHardProtected3DVertCeiling;
        out.protectedCoreNearSeatCap = 0u;
        out.protectedOuterNearSeatCap = std::min<std::uint32_t>(std::max<std::uint32_t>(maxNonImpostors + 4u, 20u), 26u);
        out.protectedOuterNearRetainSeatCap = std::min<std::uint32_t>(out.protectedOuterNearSeatCap + 2u, 28u);
        return out;
    }

    // Round 74: Extend R70 cold-arrival first-bake boost (4/frame) to interactive 3-zone hybrid mode
    // so distant club arrivals get their first impostors just as fast as in classic mode.
    [[nodiscard]] inline std::uint32_t applyHybridArrivalMaxBakesBoost(
        std::uint32_t baseMaxBakes,
        bool interactiveClient,
        bool hybridDistantImpostorsActive,
        std::uint32_t coldUnbakedImpostorNeededCount,
        bool enabled = true) noexcept
    {
        if (interactiveClient &&
            hybridDistantImpostorsActive &&
            enabled &&
            coldUnbakedImpostorNeededCount >= kClassicArrivalColdThreshold)
        {
            return std::max(baseMaxBakes, kClassicArrivalFirstBakeMaxPerFrame);
        }
        return baseMaxBakes;
    }

    [[nodiscard]] inline std::uint32_t applyHybridArrivalMaxPreBakeWakesBoost(
        std::uint32_t baseMaxWakes,
        bool interactiveClient,
        bool hybridDistantImpostorsActive,
        std::uint32_t coldUnbakedImpostorNeededCount,
        bool enabled = true) noexcept
    {
        if (interactiveClient &&
            hybridDistantImpostorsActive &&
            enabled &&
            coldUnbakedImpostorNeededCount >= kClassicArrivalColdThreshold)
        {
            return std::max(baseMaxWakes, kClassicArrivalPreBakeWakesMaxPerFrame);
        }
        return baseMaxWakes;
    }

    class HybridImpostorController
    {
    public:
        void reset() noexcept
        {
            mActive = false;
            mHasRegSample = false;
            mGpuEmaMs = 0.0;
            mHarvestEmaMs = 0.0;
            mRegulatedSeatCap = 0u;
            mLastDesiredSeatCap = 0u;
            mOverFrames = 0u;
            mUnderFrames = 0u;
            mFramesSinceRegChange = kAutoRegMinDwellFrames;
        }

        HybridImpostorDecision evaluate(
            bool generatedLodMode,
            bool interactiveClient,
            std::uint32_t dynamicCrowdSeatCap,
            std::uint32_t rawSliderMaxNonImpostors,
            std::uint32_t sliderUnlimitedValue,
            std::uint32_t prevActive3DCrowdCount,
            const HybridImpostorConfig& cfg,
            double lastGpuMs = 0.0,
            double lastHarvestMs = 0.0) noexcept
        {
            HybridImpostorDecision out{};
            out.minDistMeters = std::clamp(cfg.minDistMeters, kMinHybridMinDistMeters, kMaxHybridMinDistMeters);

            // Strictly inert outside generated-LOD mode, in headless fixtures, when explicitly disabled,
            // or when opt-in FIREDODO_D3D12_CROWD_BUDGET is controlling dynamicCrowdSeatCap.
            if (!generatedLodMode || !interactiveClient || !cfg.enabled || dynamicCrowdSeatCap > 0u)
            {
                reset();
                return out;
            }

            std::uint32_t desiredSeatCap = kDefaultHybridSeatCap;
            if (cfg.seatCapOverride > 0u)
            {
                desiredSeatCap = std::clamp(cfg.seatCapOverride, kMinHybridSeatCap, kMaxHybridSeatCap);
            }
            else if (rawSliderMaxNonImpostors >= kMinHybridSeatCap &&
                     rawSliderMaxNonImpostors < sliderUnlimitedValue &&
                     rawSliderMaxNonImpostors <= kMaxHybridSeatCap)
            {
                desiredSeatCap = rawSliderMaxNonImpostors;
            }
            out.desiredSeatCap = desiredSeatCap;

            const std::uint32_t regFloor =
                (cfg.adaptive3ZoneAvatarsEnabled && cfg.seatCapOverride == 0u)
                    ? std::min(desiredSeatCap, kAdaptive3ZoneMinRegulatedSeatCap)
                    : std::min(desiredSeatCap, kMinHybridSeatCap);

            if (!cfg.autoRegulatorEnabled ||
                !mHasRegSample ||
                mRegulatedSeatCap == 0u ||
                mRegulatedSeatCap > desiredSeatCap ||
                mRegulatedSeatCap < regFloor ||
                (mLastDesiredSeatCap > 0u && mRegulatedSeatCap == mLastDesiredSeatCap))
            {
                mRegulatedSeatCap = desiredSeatCap;
            }
            mLastDesiredSeatCap = desiredSeatCap;

            if (cfg.autoRegulatorEnabled)
            {
                const bool validGpu =
                    std::isfinite(lastGpuMs) && lastGpuMs > 0.0 && lastGpuMs <= kAutoRegOutlierCapMs;
                const bool validHarv =
                    std::isfinite(lastHarvestMs) && lastHarvestMs > 0.0 && lastHarvestMs <= kAutoRegOutlierCapMs;
                if (validGpu || validHarv)
                {
                    if (!mHasRegSample)
                    {
                        mGpuEmaMs = validGpu ? lastGpuMs : 0.0;
                        mHarvestEmaMs = validHarv ? lastHarvestMs : 0.0;
                        mHasRegSample = true;
                    }
                    else
                    {
                        if (validGpu)
                        {
                            mGpuEmaMs = (1.0 - kAutoRegEmaAlpha) * mGpuEmaMs + kAutoRegEmaAlpha * lastGpuMs;
                        }
                        if (validHarv)
                        {
                            mHarvestEmaMs = (1.0 - kAutoRegEmaAlpha) * mHarvestEmaMs + kAutoRegEmaAlpha * lastHarvestMs;
                        }
                    }
                }

                if (mFramesSinceRegChange < kAutoRegMinDwellFrames)
                {
                    ++mFramesSinceRegChange;
                }

                const double effTargetGpuMs =
                    std::clamp(cfg.targetGpuMs, kMinAutoRegTargetGpuMs, kMaxAutoRegTargetGpuMs);
                const double effTargetHarvMs =
                    std::clamp(cfg.targetHarvestMs, kMinAutoRegTargetHarvestMs, kMaxAutoRegTargetHarvestMs);
                const double recoverGpuMs = effTargetGpuMs * kAutoRegRecoverGpuRatio;
                const double recoverHarvMs = effTargetHarvMs * kAutoRegRecoverHarvestRatio;

                const bool overBudget =
                    mHasRegSample &&
                    (mGpuEmaMs > effTargetGpuMs || mHarvestEmaMs > effTargetHarvMs) &&
                    (prevActive3DCrowdCount > regFloor) &&
                    (mRegulatedSeatCap > regFloor);
                const bool underBudget =
                    mHasRegSample &&
                    (mGpuEmaMs < recoverGpuMs && mHarvestEmaMs < recoverHarvMs) &&
                    (mRegulatedSeatCap < desiredSeatCap);

                mOverFrames = overBudget ? (mOverFrames + 1u) : 0u;
                mUnderFrames = underBudget ? (mUnderFrames + 1u) : 0u;

                if (mFramesSinceRegChange >= kAutoRegMinDwellFrames)
                {
                    if (mOverFrames >= kAutoRegConfirmOverFrames)
                    {
                        // Round 120: Only snap startBase down to prevActive3DCrowdCount when the
                        // crowd is already mature (>= 75% of desiredSeatCap). During teleport
                        // arrival ramp-up (e.g. 9-15 avatars loaded so far), step down gently
                        // (-2) from mRegulatedSeatCap instead of cliff-dropping 24 -> floor in
                        // a single frame.
                        const bool crowdMatureForSnap =
                            (prevActive3DCrowdCount * 4u) >= (desiredSeatCap * 3u);
                        const std::uint32_t startBase = crowdMatureForSnap
                            ? std::min(mRegulatedSeatCap, std::max(regFloor, prevActive3DCrowdCount))
                            : mRegulatedSeatCap;
                        const std::uint32_t nextCap =
                            (startBase > regFloor + kAutoRegStepDownSeats)
                                ? (startBase - kAutoRegStepDownSeats)
                                : regFloor;
                        if (nextCap < mRegulatedSeatCap)
                        {
                            mRegulatedSeatCap = nextCap;
                            out.autoRegChanged = true;
                            mFramesSinceRegChange = 0u;
                            mOverFrames = 0u;
                            mUnderFrames = 0u;
                        }
                    }
                    else if (mUnderFrames >= kAutoRegConfirmUnderFrames)
                    {
                        const std::uint32_t nextCap =
                            std::min(desiredSeatCap, mRegulatedSeatCap + kAutoRegStepUpSeats);
                        if (nextCap > mRegulatedSeatCap)
                        {
                            mRegulatedSeatCap = nextCap;
                            out.autoRegChanged = true;
                            mFramesSinceRegChange = 0u;
                            mOverFrames = 0u;
                            mUnderFrames = 0u;
                        }
                    }
                }
            }
            else
            {
                mOverFrames = 0u;
                mUnderFrames = 0u;
            }

            const std::uint32_t effSeatCap = std::clamp(mRegulatedSeatCap, regFloor, desiredSeatCap);
            const bool pressureTightened = (effSeatCap < desiredSeatCap);

            const std::uint32_t enterThreshold = desiredSeatCap + kHybridActivateHysteresisAvatars;
            const std::uint32_t exitThreshold =
                (desiredSeatCap > kHybridActivateHysteresisAvatars)
                    ? (desiredSeatCap - kHybridActivateHysteresisAvatars)
                    : 0u;

            if (pressureTightened && prevActive3DCrowdCount > effSeatCap)
            {
                mActive = true;
            }
            else if (!mActive)
            {
                if (prevActive3DCrowdCount > enterThreshold)
                {
                    mActive = true;
                }
            }
            else if (!pressureTightened && prevActive3DCrowdCount <= exitThreshold)
            {
                mActive = false;
            }

            out.autoRegUnderPressure = pressureTightened;
            out.gpuEmaMs = mGpuEmaMs;
            out.harvestEmaMs = mHarvestEmaMs;
            if (mActive)
            {
                out.active = true;
                out.seatCap = effSeatCap;
                out.maxNearProtected3D = effSeatCap + (pressureTightened ? 1u : kHybridNearExtra3DSeats);
            }
            return out;
        }

        bool isActive() const noexcept { return mActive; }
        std::uint32_t regulatedSeatCap() const noexcept { return mRegulatedSeatCap; }
        double gpuEmaMs() const noexcept { return mGpuEmaMs; }
        double harvestEmaMs() const noexcept { return mHarvestEmaMs; }

    private:
        bool mActive = false;
        bool mHasRegSample = false;
        double mGpuEmaMs = 0.0;
        double mHarvestEmaMs = 0.0;
        std::uint32_t mRegulatedSeatCap = 0u;
        std::uint32_t mLastDesiredSeatCap = 0u;
        std::uint32_t mOverFrames = 0u;
        std::uint32_t mUnderFrames = 0u;
        std::uint32_t mFramesSinceRegChange = kAutoRegMinDwellFrames;
    };

    // Distance floor with 2 m hysteresis: avatars closer than minDistMeters stay in full 3D
    // (up to maxNearProtected3D so a packed dancefloor cannot overwhelm the CPU). Zooming the
    // camera onto any distant avatar pulls camDistMeters below (minDistMeters - 2 m) and promotes it.
    inline bool hybridDistanceProtects3D(
        float camOrRankDistMeters,
        bool wasImpostorMode,
        std::uint32_t crowdRank,
        std::uint32_t maxNearProtected3D,
        float minDistMeters) noexcept
    {
        if (!std::isfinite(camOrRankDistMeters))
        {
            return false;
        }
        if (crowdRank >= maxNearProtected3D)
        {
            return false;
        }
        const float threshold = wasImpostorMode
            ? std::max(4.0f, minDistMeters - kHybridDistHysteresisMeters)
            : minDistMeters;
        return camOrRankDistMeters < threshold;
    }

    // Seamless transition guard (bounded in Round 52): an avatar already drawn in 3D last frame
    // keeps rendering in 3D while its impostor bakes in the background, up to kHybridMaxKeep3DBakingSeats
    // concurrent seats and kHybridMaxKeep3DBakingFrames dwell so missing-texture avatars cannot pin 3D seats.
    inline bool hybridShouldKeep3DUntilBaked(
        bool hybridActive,
        bool overflowWithoutHeldMesh,
        bool drawn3DLastFrame,
        std::uint32_t keep3DBakingUsed = 0u,
        std::uint32_t heldFrames = 0u) noexcept
    {
        return hybridActive &&
            overflowWithoutHeldMesh &&
            drawn3DLastFrame &&
            keep3DBakingUsed < kHybridMaxKeep3DBakingSeats &&
            heldFrames < kHybridMaxKeep3DBakingFrames;
    }

    inline bool hybridShouldDeferBakeOnUploadBusy(
        bool hybridActive,
        std::uint64_t frameRiggedUploadBytes) noexcept
    {
        return hybridActive && frameRiggedUploadBytes >= kHybridBakeDeferUploadBytes;
    }

    // Round 75: Never starve camera-angle rebakes (or continuing multi-frame bake uploads) under
    // routine 1 MiB club 3D uploads; defer non-angle bakes only above the 4 MiB steady upload cap
    // or once a bake has already run this frame.
    inline bool hybridShouldDeferBakeOnUploadBusyForReason(
        bool hybridActive,
        std::uint64_t frameRiggedUploadBytes,
        bool isCameraAngleRebake,
        bool continuingUploadCap,
        std::uint32_t bakesCompletedThisFrame) noexcept
    {
        if (!hybridActive)
        {
            return false;
        }
        if ((isCameraAngleRebake || continuingUploadCap) && bakesCompletedThisFrame == 0u)
        {
            return false;
        }
        if (bakesCompletedThisFrame == 0u)
        {
            return frameRiggedUploadBytes >= kHybridBakeDeferUploadBytesSteady;
        }
        return hybridShouldDeferBakeOnUploadBusy(hybridActive, frameRiggedUploadBytes);
    }

    // Classic Linden body pose cadence clamp & per-avatar sync helper (prevents 0.55 s head/body lag).
    inline std::uint32_t effectiveClassicBodySkinCadence(std::uint32_t avatarSkinCadence) noexcept
    {
        const std::uint32_t clamped = std::max<std::uint32_t>(1u, avatarSkinCadence);
        return std::min<std::uint32_t>(clamped, kClassicBodyMaxSkinCadence);
    }

    // Round 64 (Gap Rang 1): Cost-weighted avatar crowd ranking under auto-regulator pressure.
    // Returns 0 m for all nearby/protected avatars (< minProtectedDistMeters or selfProximityFloorExempt)
    // and whenever the auto-regulator is NOT under pressure (100% inert in W21 and unloaded scenes).
    [[nodiscard]] inline float computeCostWeightedRankPenaltyMeters(
        float baseRankDistMeters,
        float minProtectedDistMeters,
        bool selfProximityFloorExempt,
        bool autoRegUnderPressure,
        bool costWeightedRankEnabled,
        std::uint32_t cachedRiggedVerts,
        std::uint32_t cachedReadyFaces) noexcept
    {
        if (!autoRegUnderPressure || !costWeightedRankEnabled || selfProximityFloorExempt)
        {
            return 0.0f;
        }
        if (!std::isfinite(baseRankDistMeters) || baseRankDistMeters < minProtectedDistMeters)
        {
            return 0.0f;
        }
        float penalty = 0.0f;
        if (cachedRiggedVerts > kCostRankBaseRiggedVerts)
        {
            const float excessVertSteps =
                static_cast<float>(cachedRiggedVerts - kCostRankBaseRiggedVerts) /
                static_cast<float>(kCostRankVertStep);
            penalty += excessVertSteps * kCostRankMetersPerVertStep;
        }
        if (cachedReadyFaces > kCostRankBaseReadyFaces)
        {
            const float excessFaceSteps =
                static_cast<float>(cachedReadyFaces - kCostRankBaseReadyFaces) /
                static_cast<float>(kCostRankFaceStep);
            penalty += excessFaceSteps * kCostRankMetersPerFaceStep;
        }
        return std::clamp(penalty, 0.0f, kCostRankMaxPenaltyMeters);
    }

    [[nodiscard]] inline float computePressureWeightedRankDistSq(
        float baseRankDistSq,
        float minProtectedDistMeters,
        bool selfProximityFloorExempt,
        bool autoRegUnderPressure,
        bool costWeightedRankEnabled,
        std::uint32_t cachedRiggedVerts,
        std::uint32_t cachedReadyFaces,
        float* outPenaltyMeters = nullptr) noexcept
    {
        const float clampedDistSq =
            (std::isfinite(baseRankDistSq) && baseRankDistSq > 0.0f) ? baseRankDistSq : 0.0f;
        const float baseDistM = std::sqrt(clampedDistSq);
        const float penaltyM = computeCostWeightedRankPenaltyMeters(
            baseDistM,
            minProtectedDistMeters,
            selfProximityFloorExempt,
            autoRegUnderPressure,
            costWeightedRankEnabled,
            cachedRiggedVerts,
            cachedReadyFaces);
        if (outPenaltyMeters)
        {
            *outPenaltyMeters = penaltyM;
        }
        if (penaltyM <= 0.0f)
        {
            return baseRankDistSq;
        }
        const float effDistM = baseDistM + penaltyM;
        return effDistM * effDistM;
    }

    // Round 70: Classic-mode anti-crystal shield — an avatar already drawn in 3D last frame that
    // overflows past main3DSeatCutoff keeps rendering in 3D while its first impostor bakes in the
    // background, preventing 3d->loading white-crystal flashes (strictly inert in headless/W21).
    [[nodiscard]] inline bool classicShouldKeep3DUntilBaked(
        bool interactiveClient,
        bool generatedLodMode,
        bool coldOverflowWithoutHeldMesh,
        bool drawn3DLastFrame,
        std::uint32_t keep3DBakingUsed,
        std::uint32_t heldFrames,
        bool enabled = true) noexcept
    {
        return interactiveClient &&
            !generatedLodMode &&
            enabled &&
            coldOverflowWithoutHeldMesh &&
            drawn3DLastFrame &&
            keep3DBakingUsed < kClassicMaxKeep3DBakingSeats &&
            heldFrames < kClassicMaxKeep3DBakingFrames;
    }

    // Round 70: Classic-mode cold-arrival first-bake throughput boost — doubles first-bake rate
    // (2 -> 4/frame) in interactive classic mode when >= 6 unbaked overflow avatars await their
    // first impostor so club arrival loading crystals drain 2x faster (inert in headless/W21).
    [[nodiscard]] inline std::uint32_t classicArrivalMaxBakesPerFrame(
        bool interactiveClient,
        bool generatedLodMode,
        std::uint32_t active3DCrowdCount,
        std::uint32_t coldUnbakedImpostorNeededCount,
        bool enabled = true) noexcept
    {
        const std::uint32_t baseMax =
            (active3DCrowdCount >= 12u)
                ? ((coldUnbakedImpostorNeededCount > 0u) ? 2u : 1u)
                : ((coldUnbakedImpostorNeededCount > 0u) ? 4u : 1u);
        if (interactiveClient &&
            !generatedLodMode &&
            enabled &&
            coldUnbakedImpostorNeededCount >= kClassicArrivalColdThreshold)
        {
            return std::max(baseMax, kClassicArrivalFirstBakeMaxPerFrame);
        }
        return baseMax;
    }

    [[nodiscard]] inline std::uint32_t classicArrivalMaxPreBakeWakes(
        bool interactiveClient,
        bool generatedLodMode,
        bool allowArrivalBakeBurst,
        std::uint32_t coldUnbakedImpostorNeededCount,
        bool enabled = true) noexcept
    {
        const std::uint32_t baseWakes =
            (allowArrivalBakeBurst || coldUnbakedImpostorNeededCount > 0u) ? 2u : 1u;
        if (interactiveClient &&
            !generatedLodMode &&
            enabled &&
            coldUnbakedImpostorNeededCount >= kClassicArrivalColdThreshold)
        {
            return std::max(baseWakes, kClassicArrivalPreBakeWakesMaxPerFrame);
        }
        return baseWakes;
    }

    struct ClassicCrowdPressureDecision
    {
        bool underPressure = false;
        bool changed = false;
        double gpuEmaMs = 0.0;
        double harvestEmaMs = 0.0;
    };

    // Round 70: Closed-loop EMA pressure detector for interactive classic impostor mode.
    // Drives R64 cost-weighted crowd ranking and R65 pressure-aware avatar shadow culling when
    // GPU or CPU harvest EMA sustains above budget in dense classic clubs (>= 12 avatars).
    class ClassicCrowdPressureTracker
    {
    public:
        void reset() noexcept
        {
            mUnderPressure = false;
            mHasSample = false;
            mGpuEmaMs = 0.0;
            mHarvestEmaMs = 0.0;
            mOverFrames = 0u;
            mUnderFrames = 0u;
            mFramesSinceChange = kAutoRegMinDwellFrames;
        }

        ClassicCrowdPressureDecision evaluate(
            bool generatedLodMode,
            bool interactiveClient,
            bool enabled,
            std::uint32_t prevActive3DCrowdCount,
            const HybridImpostorConfig& cfg,
            double lastGpuMs,
            double lastHarvestMs) noexcept
        {
            ClassicCrowdPressureDecision out{};
            if (generatedLodMode || !interactiveClient || !enabled)
            {
                reset();
                return out;
            }

            const bool validGpu =
                std::isfinite(lastGpuMs) && lastGpuMs > 0.0 && lastGpuMs <= kAutoRegOutlierCapMs;
            const bool validHarv =
                std::isfinite(lastHarvestMs) && lastHarvestMs > 0.0 && lastHarvestMs <= kAutoRegOutlierCapMs;
            if (validGpu || validHarv)
            {
                if (!mHasSample)
                {
                    mGpuEmaMs = validGpu ? lastGpuMs : 0.0;
                    mHarvestEmaMs = validHarv ? lastHarvestMs : 0.0;
                    mHasSample = true;
                }
                else
                {
                    if (validGpu)
                    {
                        mGpuEmaMs = (1.0 - kAutoRegEmaAlpha) * mGpuEmaMs + kAutoRegEmaAlpha * lastGpuMs;
                    }
                    if (validHarv)
                    {
                        mHarvestEmaMs = (1.0 - kAutoRegEmaAlpha) * mHarvestEmaMs + kAutoRegEmaAlpha * lastHarvestMs;
                    }
                }
            }

            if (mFramesSinceChange < kAutoRegMinDwellFrames)
            {
                ++mFramesSinceChange;
            }

            const double effTargetGpuMs =
                std::clamp(cfg.targetGpuMs, kMinAutoRegTargetGpuMs, kMaxAutoRegTargetGpuMs);
            const double effTargetHarvMs =
                std::clamp(cfg.targetHarvestMs, kMinAutoRegTargetHarvestMs, kMaxAutoRegTargetHarvestMs);
            const double recoverGpuMs = effTargetGpuMs * kAutoRegRecoverGpuRatio;
            const double recoverHarvMs = effTargetHarvMs * kAutoRegRecoverHarvestRatio;

            const bool overBudget =
                mHasSample &&
                (mGpuEmaMs > effTargetGpuMs || mHarvestEmaMs > effTargetHarvMs) &&
                (prevActive3DCrowdCount >= kClassicPressureMinCrowdCount);
            const bool underBudget =
                mHasSample &&
                ((mGpuEmaMs < recoverGpuMs && mHarvestEmaMs < recoverHarvMs) ||
                 prevActive3DCrowdCount < kClassicPressureMinCrowdCount);

            mOverFrames = overBudget ? (mOverFrames + 1u) : 0u;
            mUnderFrames = underBudget ? (mUnderFrames + 1u) : 0u;

            if (mFramesSinceChange >= kAutoRegMinDwellFrames)
            {
                if (!mUnderPressure && mOverFrames >= kAutoRegConfirmOverFrames)
                {
                    mUnderPressure = true;
                    out.changed = true;
                    mFramesSinceChange = 0u;
                    mOverFrames = 0u;
                    mUnderFrames = 0u;
                }
                else if (mUnderPressure && mUnderFrames >= kAutoRegConfirmUnderFrames)
                {
                    mUnderPressure = false;
                    out.changed = true;
                    mFramesSinceChange = 0u;
                    mOverFrames = 0u;
                    mUnderFrames = 0u;
                }
            }

            out.underPressure = mUnderPressure;
            out.gpuEmaMs = mGpuEmaMs;
            out.harvestEmaMs = mHarvestEmaMs;
            return out;
        }

        bool isUnderPressure() const noexcept { return mUnderPressure; }
        double gpuEmaMs() const noexcept { return mGpuEmaMs; }
        double harvestEmaMs() const noexcept { return mHarvestEmaMs; }

    private:
        bool mUnderPressure = false;
        bool mHasSample = false;
        double mGpuEmaMs = 0.0;
        double mHarvestEmaMs = 0.0;
        std::uint32_t mOverFrames = 0u;
        std::uint32_t mUnderFrames = 0u;
        std::uint32_t mFramesSinceChange = kAutoRegMinDwellFrames;
    };

    // Round 72: Suppress white procedural loading crystal billboards by default in interactive
    // mode (FIREDODO_D3D12_LOADING_CRYSTAL_MARKERS=1 re-enables them). Strictly preserves
    // loading markers in headless W21 regression fixtures (!interactiveClient).
    [[nodiscard]] inline bool shouldEmitAvatarLoadingCrystal(
        bool interactiveClient,
        bool optInLoadingCrystalsEnabled) noexcept
    {
        return !interactiveClient || optInLoadingCrystalsEnabled;
    }

    // Round 72: Provisional first-impostor publication in interactive mode.
    // Instead of throwing away a finished GPU first-bake tile for 10-18 s while 1 streaming texture
    // or minor attachment downloads, publish it immediately as a provisional impostor (releasing
    // the staging seat for other arriving avatars) and let needIncompleteTexRebake /
    // needIncompleteMeshRebake upgrade it seamlessly in the background.
    // Strictly inert in headless W21 fixtures, for JellyDolls, when an active tile already exists,
    // or for bare unattached system bodies while sim attachments have not arrived yet.
    [[nodiscard]] inline bool shouldPublishProvisionalFirstImpostor(
        bool interactiveClient,
        bool provisionalEnabled,
        bool isJellyDoll,
        std::uint32_t activeEpoch,
        std::uint32_t pendingEpoch,
        std::uint32_t desiredEpoch,
        bool pendingIncompleteTex,
        bool pendingIncompleteMesh,
        bool hasDressedOutfitOrNoSimAttachments,
        std::uint32_t waitedFrames,
        std::uint32_t incompleteMeshStreak) noexcept
    {
        if (!interactiveClient ||
            !provisionalEnabled ||
            isJellyDoll ||
            activeEpoch != 0u ||
            pendingEpoch == 0u ||
            pendingEpoch != desiredEpoch)
        {
            return false;
        }
        if (!pendingIncompleteTex && !pendingIncompleteMesh)
        {
            return false;
        }
        if (!hasDressedOutfitOrNoSimAttachments)
        {
            return false;
        }
        if (pendingIncompleteTex && !pendingIncompleteMesh)
        {
            return true;
        }
        return pendingIncompleteMesh &&
            (waitedFrames >= kProvisionalMeshGraceFrames ||
             incompleteMeshStreak >= kProvisionalMeshGraceStreak);
    }

    [[nodiscard]] inline bool allowProvisionalActiveImpostorTile(
        bool interactiveClient,
        bool provisionalEnabled,
        bool isJellyDoll,
        bool activeIncompleteTex,
        bool activeIncompleteMesh) noexcept
    {
        if (!interactiveClient || !provisionalEnabled || isJellyDoll)
        {
            return false;
        }
        return activeIncompleteTex || activeIncompleteMesh;
    }
} // namespace firedodo_d3d12_hybrid_impostor
