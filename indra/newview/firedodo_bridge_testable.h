// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_bridge_testable.h
 * @brief Extracted testable logic for the Firedodo OpenGL<->DirectX 12 render bridge.
 *
 * Contains pure C++ functions without external dependencies (OpenGL/DirectX/Viewer).
 * Used both by the runtime bridge and standalone offline unit tests.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <vector>

namespace firedodo_bridge
{

// Stack-local proof for immediate same-owner neighbour validation only.
// Never retain across submission, presentation, frames or objects.
struct LiveAssetPreflight
{
    const void* owner=nullptr;
    std::uint64_t signature=0;
};
template<typename Read, typename Signature>
bool readLiveAssetSignature(const void* owner, bool validationOnly,
    const LiveAssetPreflight* preflight, Read read, Signature& signature)
{
    if(validationOnly && owner && preflight && preflight->owner==owner && preflight->signature)
    {
        signature=preflight->signature;
        return true;
    }
    return read(signature);
}

// A scope-local acquisition of two distinct raster generations. Independent
// returns remain mandatory, even when a draw is cancelled after acquire. Call
// released only after a checked independent signal or checked common return.
struct LivePairAcquire
{
    bool enabled = false;
    unsigned slots[2] = {};
    std::uint64_t ready[2] = {};
    unsigned pending = 0;
    bool used = false;
    bool begin(unsigned a, unsigned b, std::uint64_t av, std::uint64_t bv)
    {
        if (!enabled || used || a == b || !av || !bv) return false;
        slots[0]=a; slots[1]=b; ready[0]=av; ready[1]=bv;
        pending=3; used=true;
        return true;
    }
    bool owns(unsigned slot, std::uint64_t value) const
    {
        for (unsigned i=0; i<2; ++i)
            if ((pending & (1u<<i)) && slots[i]==slot && ready[i]==value) return true;
        return false;
    }
    void released(unsigned slot, std::uint64_t value)
    {
        for (unsigned i=0; i<2; ++i)
            if (slots[i]==slot && ready[i]==value) pending &= ~(1u<<i);
    }
    template<typename Release>
    bool finish(Release release)
    {
        bool ok=true;
        for (unsigned i=0; i<2; ++i) if (pending & (1u<<i))
        {
            if (release(slots[i],ready[i])) pending &= ~(1u<<i);
            else ok=false; // Attempt the other return too; never hide a failure.
        }
        enabled=false;
        return ok;
    }
};

inline bool runLiveHybridResolve(bool isolatedDraw, bool skipReplacementHybrid)
{
    return !isolatedDraw || !skipReplacementHybrid;
}

// Valid only for the raster generation published after all ready signals.
struct LiveHybridValidity
{
    bool valid = false;
    void invalidate() { valid = false; }
    void publish(bool computed) { valid = computed; }
    bool presentable(bool complete, bool poisoned) const { return valid && complete && !poisoned; }
};

struct LivePresentationOutcome
{
    bool succeeded = false;
    bool composited = false;
    bool consumed() const { return succeeded || composited; }
};

struct LivePairPresentationResult
{
    unsigned consumed = 0;
    bool secondAttempted = false;
    bool completedPair = false;
};

// A post-composite release failure must never replay that draw through GL.
// Only continue after a successful first presentation and a still-valid lease.
template<typename First, typename CanContinue, typename Second>
inline LivePairPresentationResult presentLivePair(First first, CanContinue canContinue, Second second)
{
    const auto a = first();
    LivePairPresentationResult result{a.consumed() ? 1u : 0u, false, false};
    if (!a.succeeded || !canContinue()) return result;
    result.secondAttempted = true;
    const auto b = second();
    if (b.consumed()) ++result.consumed;
    result.completedPair = b.succeeded;
    return result;
}

inline bool suppressLiveDiagnosticAfterDeferral(bool replacementActive, bool releasedOnly,
                                               bool deferredThisFrame)
{
    return replacementActive && releasedOnly && deferredThisFrame;
}

// A split pair has two completion values. The selected first output need not
// equal the queue's latest submission, but must belong to this successful call.
// Prefetched outputs instead arrive via consumePrefetch's validated lease.
inline bool liveRasterPresentationMatches(std::uint64_t completion, std::uint64_t ready,
    std::uint64_t previousSubmission, std::uint64_t submitted, bool prefetched,
    bool published, bool poisoned, std::size_t actualDraw, std::size_t requestedDraw)
{
    return published && !poisoned && ready != 0 && completion != 0 &&
        completion <= submitted && (prefetched || completion > previousSubmission) &&
        actualDraw == requestedDraw;
}

// Preserve per-output dependencies. Split mode signals output 0 before any
// submission of output 1. Callers publish presentation only after full success
// and keep submissions poisoned after any partially executed failure.
template<typename Wait, typename Execute, typename Complete, typename Ready>
inline bool submitLiveRasterBatch(unsigned count, bool split, Wait wait,
                                  Execute execute, Complete complete, Ready ready)
{
    if (!count || count > 2) return false;
    const unsigned groupSize = split ? 1 : count;
    for (unsigned first = 0; first < count; first += groupSize)
    {
        for (unsigned i = first; i < first + groupSize; ++i)
            if (!wait(i)) return false;
        if (!execute(first, groupSize) || !complete(first, groupSize)) return false;
        for (unsigned i = first; i < first + groupSize; ++i)
            if (!ready(i)) return false;
    }
    return true;
}

// Strict mode never clears an earlier GL error to attribute it to a later
// operation. It is fail-closed: the wait boundary must reject ANY pending
// error, even when this generation has already been waited on. The callback
// still enqueues the semaphore wait when needed and always checks GL status.
template<typename Drain, typename WaitAndCheck>
inline bool liveGLWaitBoundary(bool strict, bool needsWait, Drain drain, WaitAndCheck waitAndCheck)
{
    if (!strict) drain();
    return (!needsWait && !strict) || waitAndCheck(needsWait);
}

// Pair-reuse timing experiment: restore a checked call at the old pre-drain
// position, but never clear an error and continue. The normal status boundary
// still runs after a successful precheck. No extra wait or flush is introduced.
template<typename Precheck, typename Acquire>
inline bool liveGLCheckedPairReuse(bool reused, Precheck precheck, Acquire acquire)
{
    if (reused && !precheck()) return false;
    return acquire();
}

// Prefer an eligible slot whose consumer has already released it. If none
// exists, retain the original round-robin candidate and its GPU queue wait.
// Neither callback may wait; release readiness is only a scheduling hint.
enum class LiveRasterSlotChoice : unsigned { FirstReleased, AlternateReleased, PendingRelease, Busy, ReleaseDeferred };
struct LiveRasterSlotSelection
{
    unsigned index;
    LiveRasterSlotChoice choice;
};
template<typename Eligible, typename Released>
inline LiveRasterSlotSelection selectLiveRasterSlot(unsigned count, unsigned next,
                                                    Eligible eligible, Released released, bool releasedOnly = false)
{
    unsigned fallback = count;
    for (unsigned offset = 0; offset < count; ++offset)
    {
        const unsigned candidate = (next + offset) % count;
        if (!eligible(candidate)) continue;
        if (fallback == count) fallback = candidate;
        if (released(candidate)) return {candidate, candidate == fallback ?
            LiveRasterSlotChoice::FirstReleased : LiveRasterSlotChoice::AlternateReleased};
    }
    if (releasedOnly && fallback != count) return {count, LiveRasterSlotChoice::ReleaseDeferred};
    return {fallback, fallback == count ? LiveRasterSlotChoice::Busy : LiveRasterSlotChoice::PendingRelease};
}

// Read-only admission plan for a two-draw submission. Each draw needs its own
// raster outputs until GL has consumed them. A completed D3D fence alone does
// not make a prefetched, not-yet-presented slot reusable.
//
// No partial plan is returned: the caller can use the unchanged single-draw
// path when fewer than two slots qualify. This does NOT reserve the slots or
// replace the mandatory queue waits. The render thread must reserve both slots
// before recording, and retain their leases until presentation or cancellation.
struct LiveRasterPairPlan
{
    unsigned first;
    unsigned second;
    bool valid;
};
// Prefetched data must never be accepted through NaN-tolerant max/delta
// arithmetic. Equality includes every matrix component and finite inputs.
inline bool liveRasterPrefetchMatrixMatches(const float* prepared, const float* current,
                                            unsigned count, float tolerance = 0.0001f)
{
    for (unsigned i = 0; i < count; ++i)
        if (!std::isfinite(prepared[i]) || !std::isfinite(current[i]) ||
            std::fabs(prepared[i] - current[i]) > tolerance) return false;
    return true;
}
template<typename Eligible, typename Released, typename Leased>
inline LiveRasterPairPlan planLiveRasterPair(unsigned count, unsigned next,
    Eligible eligible, Released released, Leased leased)
{
    const LiveRasterPairPlan unavailable{count, count, false};
    if (count < 2) return unavailable;
    unsigned first = count;
    for (unsigned offset = 0; offset < count; ++offset)
    {
        const unsigned candidate = (next + offset) % count;
        // Speculative batching must not queue behind an unfinished consumer.
        // Check ownership first, without querying fences of leased slots.
        if (leased(candidate) || !eligible(candidate) || !released(candidate)) continue;
        if (first == count) first = candidate;
        else return {first, candidate, true};
    }
    return unavailable;
}

// Field-wise signature of the legacy fields emitted by LLTextureEntry::asLLSD.
// No structure padding, LLSD allocation or text formatting in the draw path.
template<typename Hash>
inline void hashLiveTextureEntry(Hash&& hash, const unsigned char* imageId,
    const float* color, const float* transform, const unsigned char* flags, float glow)
{
    hash(imageId,16);
    hash(color,4*sizeof(float));
    hash(transform,5*sizeof(float)); // scale S/T, offset S/T, rotation
    hash(flags,3); // bump/shiny, fullbright, media/texgen
    hash(&glow,sizeof(glow));
}

// Project a source-space AABB into D3D raster coordinates (top-left origin).
// Do not claim a finite envelope if it crosses the eye plane. This diagnostic
// deliberately allows alpha coverage to occupy only part of the envelope.
inline bool liveSceneRasterBounds(const float* minimum, const float* maximum,
                                  const float* clip, float width, float height,
                                  float* bounds)
{
    if (!(width > 0.f) || !(height > 0.f)) return false;
    for (unsigned corner = 0; corner < 8; ++corner)
    {
        const float point[4] = { (corner & 1) ? maximum[0] : minimum[0],
                                 (corner & 2) ? maximum[1] : minimum[1],
                                 (corner & 4) ? maximum[2] : minimum[2], 1.f };
        float projected[4] = {};
        for (unsigned column = 0; column < 4; ++column)
            for (unsigned row = 0; row < 4; ++row)
                projected[column] += point[row] * clip[row * 4 + column];
        if (!std::isfinite(projected[0]) || !std::isfinite(projected[1]) ||
            !std::isfinite(projected[3]) || projected[3] <= 0.000001f) return false;
        const float x = (projected[0] / projected[3] * 0.5f + 0.5f) * width;
        const float y = (0.5f - projected[1] / projected[3] * 0.5f) * height;
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        if (!corner) { bounds[0] = bounds[2] = x; bounds[1] = bounds[3] = y; }
        else
        {
            bounds[0] = std::min(bounds[0], x); bounds[1] = std::min(bounds[1], y);
            bounds[2] = std::max(bounds[2], x); bounds[3] = std::max(bounds[3], y);
        }
    }
    return true;
}

/**
 * Compute Halton sequence value for a given 1-based index and base.
 */
inline float halton(uint32_t index, uint32_t base)
{
    float result = 0.0f;
    float f = 1.0f / static_cast<float>(base);
    uint32_t i = index;
    while (i > 0)
    {
        result += f * static_cast<float>(i % base);
        i /= base;
        f /= static_cast<float>(base);
    }
    return result;
}

/**
 * Halton jitter in Normalized Device Coordinates (NDC) for sub-pixel camera jittering.
 * Uses a 16-phase cycle with bases 2 and 3.
 */
inline void haltonJitter(uint32_t frameIndex, uint32_t renderWidth, uint32_t renderHeight,
                         float& outX, float& outY)
{
    if (renderWidth == 0 || renderHeight == 0)
    {
        outX = 0.0f;
        outY = 0.0f;
        return;
    }

    uint32_t sampleIndex = (frameIndex % 16) + 1;
    float jitterX = halton(sampleIndex, 2) - 0.5f;
    float jitterY = halton(sampleIndex, 3) - 0.5f;

    outX = (2.0f * jitterX) / static_cast<float>(renderWidth);
    outY = (2.0f * jitterY) / static_cast<float>(renderHeight);
}

/**
 * DLSS Operating Modes
 */
enum class DLSSMode : uint32_t
{
    Disabled = 0,
    Quality = 1,
    Balanced = 2,
    Performance = 3,
    UltraPerformance = 4,
    DLAA = 5
};

/**
 * Returns the resolution scale factor for the given DLSS mode.
 */
inline float dlssResolutionScale(DLSSMode mode)
{
    switch (mode)
    {
        case DLSSMode::UltraPerformance:
            return 0.333f;
        case DLSSMode::Performance:
            return 0.500f;
        case DLSSMode::Balanced:
            return 0.580f;
        case DLSSMode::Quality:
            return 0.667f;
        case DLSSMode::DLAA:
        default:
            return 1.000f;
    }
}

/**
 * Computes internal rendering size for a given output size and DLSS mode.
 * The dimensions are rounded to even numbers (& ~1u).
 */
inline void dlssRenderSize(DLSSMode mode, uint32_t outputWidth, uint32_t outputHeight,
                           uint32_t& renderWidth, uint32_t& renderHeight)
{
    const float scale = dlssResolutionScale(mode);
    renderWidth = static_cast<uint32_t>(static_cast<float>(outputWidth) * scale);
    renderHeight = static_cast<uint32_t>(static_cast<float>(outputHeight) * scale);
    renderWidth = (renderWidth + 1) & ~1u;
    renderHeight = (renderHeight + 1) & ~1u;
}

/**
 * Normalizes NGX optimal render dimensions to even pixel dimensions (& ~1u)
 * for non-DLAA modes, even when NGX returns optimalWidth == minWidth (fixed-ratio presets).
 */
inline void normalizeDLSSOptimalRenderSize(DLSSMode mode,
                                           uint32_t& optimalWidth,
                                           uint32_t& optimalHeight)
{
    if (mode != DLSSMode::DLAA)
    {
        optimalWidth = std::max(2u, optimalWidth & ~1u);
        optimalHeight = std::max(2u, optimalHeight & ~1u);
    }
}

/**
 * Returns true if evaluateDLSS should proceed with shared resource and NGX feature
 * allocation for (srcW, srcH), or false if a screen-texture resize to the valid
 * optimal dimensions (optimalW, optimalH) is pending.
 */
inline bool shouldAllocateDLSSResources(bool optimalValid,
                                        uint32_t optimalW, uint32_t optimalH,
                                        uint32_t srcW, uint32_t srcH)
{
    return !optimalValid || (optimalW == srcW && optimalH == srcH);
}

/**
 * Returns integer value corresponding to NVSDK_NGX_PerfQuality_Value:
 * MaxPerf = 0, Balanced = 1, MaxQuality = 2, UltraPerformance = 3, UltraQuality = 4, DLAA = 5.
 */
inline int ngxPerfQualityValue(DLSSMode mode)
{
    switch (mode)
    {
        case DLSSMode::UltraPerformance: return 3; // NVSDK_NGX_PerfQuality_Value_UltraPerformance
        case DLSSMode::Performance:      return 0; // NVSDK_NGX_PerfQuality_Value_MaxPerf
        case DLSSMode::Balanced:         return 1; // NVSDK_NGX_PerfQuality_Value_Balanced
        case DLSSMode::Quality:          return 2; // NVSDK_NGX_PerfQuality_Value_MaxQuality
        case DLSSMode::DLAA:             return 5; // NVSDK_NGX_PerfQuality_Value_DLAA
        default:                         return 2; // NVSDK_NGX_PerfQuality_Value_MaxQuality
    }
}

/**
 * Computes maximum per-channel difference to the nearest color in a 32-bit RGBA palette.
 */
inline int32_t nearestGBufferPaletteDelta(const std::vector<uint32_t>& palette, const uint8_t* pixel)
{
    int32_t nearest = 256;
    for (uint32_t color : palette)
    {
        int32_t delta = 0;
        for (uint32_t component = 0; component < 4; ++component)
        {
            const int32_t difference = static_cast<int32_t>(pixel[component]) -
                                       static_cast<int32_t>((color >> (8 * component)) & 255);
            delta = std::max(delta, difference < 0 ? -difference : difference);
        }
        nearest = std::min(nearest, delta);
    }
    return nearest;
}

/**
 * Decode authored sRGB to the linear value produced by an
 * R8G8B8A8_UNORM_SRGB shader-resource view. Validation palettes must use the
 * same color space as the private linear UNORM G-buffer target.
 */
inline float decodeSrgbChannel(float encoded)
{
    encoded = std::max(0.f, std::min(1.f, encoded));
    return encoded < 0.04045f ? encoded / 12.92f
                              : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
}

inline uint8_t decodeSrgbByte(uint8_t encoded)
{
    return static_cast<uint8_t>(std::lround(
        decodeSrgbChannel(static_cast<float>(encoded) / 255.f) * 255.f));
}

constexpr uint32_t liveGBufferAutomaticFailureLimit = 3;

/**
 * A failed live generation can be transient, but unbounded one-second retries
 * cause periodic viewer stalls. Permit two automatic retries with exponential
 * spacing; the third consecutive failure opens the circuit until the source
 * control changes or the explicit one-shot rebuild is requested.
 */
inline bool liveGBufferShouldRetry(uint32_t consecutiveFailures)
{
    return consecutiveFailures < liveGBufferAutomaticFailureLimit;
}

inline uint64_t liveGBufferRetryDelayMilliseconds(uint32_t consecutiveFailures)
{
    if (consecutiveFailures == 0) return 0;
    const uint32_t exponent = std::min(consecutiveFailures - 1, 3u);
    return 1000ull << exponent;
}

/**
 * Computes live G-buffer raster width and height from aspect ratio and longest side.
 */
inline void liveGBufferRasterSize(float aspect, uint32_t longestSide, uint32_t& width, uint32_t& height)
{
    longestSide = std::max(128u, std::min(1024u, longestSide));
    aspect = std::max(0.25f, std::min(4.f, aspect));
    width = aspect >= 1.f ? longestSide
                          : std::max(64u, static_cast<uint32_t>(std::lround(longestSide * aspect)));
    height = aspect >= 1.f ? std::max(64u, static_cast<uint32_t>(std::lround(longestSide / aspect)))
                           : longestSide;
}

/**
 * Maximum absolute component delta between two matrices or transform arrays.
 * Replacement uses this to reject an asynchronous raster whose camera or
 * object transforms no longer describe the frame being presented.
 */
inline void liveGBufferViewportScale(bool isolatedReplacement, float aspect,
                                    uint32_t width, uint32_t height, float (&scale)[2])
{
    scale[0] = scale[1] = 1.f;
    // The replacement projection already belongs to the active GL target.
    // Fitting its logical window aspect again changes the pixel sample grid.
    if (isolatedReplacement || !width || !height) return;
    aspect = std::max(0.1f, std::min(10.f, aspect));
    const float targetAspect = static_cast<float>(width) / height;
    scale[0] = aspect < targetAspect ? aspect / targetAspect : 1.f;
    scale[1] = aspect > targetAspect ? targetAspect / aspect : 1.f;
}

inline bool liveSceneReplacementRasterMatches(uint32_t rasterWidth, uint32_t rasterHeight,
                                             int targetWidth, int targetHeight,
                                             const int (&viewport)[4])
{
    // While toggling modes/resizing, retain GL rather than stretch a diagnostic
    // raster. Offset/partial viewports are not supported by the full-target resolve.
    return targetWidth > 0 && targetHeight > 0 && viewport[0] == 0 && viewport[1] == 0 &&
        viewport[2] == targetWidth && viewport[3] == targetHeight &&
        rasterWidth == static_cast<uint32_t>(targetWidth) &&
        rasterHeight == static_cast<uint32_t>(targetHeight);
}

inline float matrixMaxDelta(const float* a, const float* b, std::size_t count)
{
    float maximum = 0.f;
    for (std::size_t i = 0; i < count; ++i)
    {
        maximum = std::max(maximum, std::abs(a[i] - b[i]));
    }
    return maximum;
}

constexpr float liveSceneCameraStableTolerance = 0.0000001f;
constexpr uint64_t liveSceneCameraSettleMilliseconds = 250;

/**
 * The asynchronous replacement remains OpenGL-owned while the main camera is
 * moving. A short stable interval prevents repeated camera samples from being
 * mistaken for a presentation-safe frame during continuous motion.
 */
inline bool liveSceneCameraSettled(float baselineDelta, uint64_t elapsedMilliseconds)
{
    return baselineDelta <= liveSceneCameraStableTolerance &&
           elapsedMilliseconds >= liveSceneCameraSettleMilliseconds;
}

/**
 * Priority for automatic live-scene candidates. Selected objects stay first,
 * while an alpha-blended candidate is considered before opaque context within
 * each selection class so the eight-object snapshot cannot starve its owner.
 */
inline int liveSceneCandidatePriority(bool selected, bool alphaBlended,
                                      bool replacementCompatible = false)
{
    if (replacementCompatible) return selected ? 0 : 1;
    if (selected) return alphaBlended ? 2 : 3;
    return alphaBlended ? 4 : 5;
}

/**
 * Automatic scene capture advances through compatible alpha owners in bounded
 * windows. This permits several independent owners in one retained generation
 * while preserving deterministic failover after a rejected preparation.
 */
inline bool liveSceneReplacementCandidateInWindow(std::size_t candidateIndex,
                                                   std::size_t firstIndex,
                                                   std::size_t maxOwners)
{
    return maxOwners != 0 && candidateIndex >= firstIndex &&
           candidateIndex - firstIndex < maxOwners;
}

/**
 * An explicit world selection anchors experimental replacement ownership.
 * This prevents a selected test object from accidentally causing unrelated
 * nearby alpha objects to be taken over. Without a selection the automatic
 * scene window remains available.
 */
inline bool liveSceneReplacementOwnerAdmitted(bool explicitSelectionPresent,
                                              bool candidateSelected,
                                              std::size_t admittedOwnerCount,
                                              std::size_t maxOwners)
{
    return admittedOwnerCount < maxOwners &&
           (!explicitSelectionPresent || candidateSelected);
}

/**
 * Rebuilding a complete private D3D12 generation is synchronous and therefore
 * unsuitable for an automatic same-object LOD or texture-residency update.
 * Scene mode keeps Firestorm ownership until an explicit one-shot rebuild;
 * disappearing or replaced objects still invalidate immediately. Selected-
 * object diagnostics preserve their existing automatic update behavior.
 */
inline bool liveGBufferRequiresAutomaticGenerationRebuild(bool sceneMode,
                                                           bool sameObjects)
{
    return !sceneMode || !sameObjects;
}

/**
 * Once a retained scene generation differs from the current same-object asset
 * signature, visible replacement must stay on Firestorm until an explicit
 * rebuild creates a new generation. A transient return to the old LOD must not
 * rearm stale draw identities or transforms.
 */
inline bool liveGBufferSceneSignaturePending(bool sceneMode,
                                             bool sameObjects,
                                             bool signatureChanged,
                                             bool alreadyPending)
{
    return sceneMode && sameObjects && (signatureChanged || alreadyPending);
}

constexpr uint64_t liveGBufferSceneHotRefreshStableMilliseconds = 2000;

/**
 * A retained scene generation may be refreshed only after the replacement
 * latch has kept visible alpha on OpenGL, the observed asset/LOD signature has
 * stopped changing, and every old private raster submission has completed.
 * This lets the refresh reuse the imported raster packages without waiting on
 * them or exposing a partially replaced generation.
 */
inline bool liveGBufferSceneHotRefreshReady(bool sceneMode,
                                            bool sameObjects,
                                            bool signaturePending,
                                            uint64_t now,
                                            uint64_t signatureStableSince,
                                            bool retainedGenerationReady)
{
    return sceneMode && sameObjects && signaturePending &&
           retainedGenerationReady && now >= signatureStableSince &&
           now - signatureStableSince >= liveGBufferSceneHotRefreshStableMilliseconds;
}

/**
 * A latched mismatch invalidates more than the final hash: Firestorm may have
 * rebuilt draw infos and their baked/model transform basis while cycling LOD.
 * Recapture is therefore mandatory even when the settled hash equals the
 * retained generation's hash again.
 */
inline bool liveGBufferSceneHotRefreshNeedsAssetRecapture(bool signaturePending,
                                                          uint64_t currentSignature,
                                                          uint64_t retainedSignature)
{
    (void)currentSignature;
    (void)retainedSignature;
    return signaturePending;
}

/**
 * Arming scene collection alone must not race ahead of the presentation mode
 * the user is enabling next. Initial allocation begins when a visible consumer
 * is requested, or when the one-shot rebuild explicitly asks for a diagnostic
 * generation. This lets replacement choose scene-target resolution up front.
 */
inline bool liveSceneInitialGenerationRequested(bool replacement,
                                                bool panelComposite,
                                                bool screenComposite,
                                                bool forceRebuild)
{
    return replacement || panelComposite || screenComposite || forceRebuild;
}

/**
 * A compatible alpha draw may take visible D3D12 ownership only when the
 * retained generation has a dedicated same-frame raster slot for it. The
 * compatible ordinal is stable for the generation, so excess draws remain on
 * Firestorm's ordinary renderer instead of alternating paths as slots free.
 */
inline bool liveSceneAlphaNeedsOwnGroup(bool sceneBatch, bool authoredBlend,
                                       bool authoredMask, float colorAlpha)
{
    // Scene replacement is inserted at individual sorted Firestorm face draws.
    // Equal textures/materials must not merge those identities. Keep diagnostic
    // selected-object batching and non-blended scene materials unchanged.
    return sceneBatch && (authoredBlend || (!authoredMask && colorAlpha < 1.f));
}

inline bool liveSceneLitAlphaSupported(bool fullbright, bool alphaBlended,
                                       bool hasVertexInputs, bool legacyMaterial,
                                       bool normalMapped, bool specularMapped,
                                       unsigned glow, unsigned shiny, unsigned bump)
{
    // The simple legacy alpha shader does not implement LLMaterial or PBR.
    return !fullbright && alphaBlended && hasVertexInputs && !legacyMaterial &&
        !normalMapped && !specularMapped && !glow && !shiny && !bump;
}

inline bool liveSceneNormalAlphaSupported(bool fullbright, bool alphaBlended,
                                          bool hasVertexInputs, bool hasTangentInputs,
                                          bool legacyMaterial, bool normalMapped,
                                          bool specularMapped, unsigned glow,
                                          unsigned shiny, unsigned bump)
{
    return !fullbright && alphaBlended && hasVertexInputs && hasTangentInputs &&
        legacyMaterial && normalMapped && !specularMapped && !glow && !shiny && !bump;
}

inline bool liveSceneSpecularCoverageSupported(float vertexAlpha, bool constantAlpha, bool diffuseFilteringValid)
{
    // Straight private albedo preserves RGB in alpha holes. Glare still needs
    // constant vertex alpha and a verified diffuse sampler/mip capture.
    return constantAlpha && diffuseFilteringValid && vertexAlpha >= 2.f / 255.f && vertexAlpha <= 1.f;
}

inline bool liveSceneSpecularAlphaSupported(bool fullbright, bool alphaBlended,
                                            bool hasVertexInputs, bool hasTangentInputs,
                                            bool legacyMaterial, bool normalMapped,
                                            bool specularMapped, bool constantAlpha,
                                            bool specularUVs, unsigned glow,
                                            unsigned shiny, unsigned bump)
{
    // Tangents/UV1 are needed only when an authored normal map is present.
    return !fullbright && alphaBlended && hasVertexInputs && (!normalMapped || hasTangentInputs) &&
        legacyMaterial && specularMapped && constantAlpha &&
        specularUVs && !glow && !shiny && !bump;
}

inline bool liveSceneReplacementDrawAdmitted(bool materialCompatible,
                                             std::size_t compatibleOrdinal,
                                             std::size_t rasterSlotCapacity)
{
    return materialCompatible && compatibleOrdinal < rasterSlotCapacity;
}

/**
 * Per-draw private rasters may be inserted at their individual Firestorm
 * sorted-alpha boundaries. At least one compatible draw and owner are needed;
 * every retained identity must be nonzero and unique.
 */
inline bool liveSceneReplacementSupported(std::size_t alphaOwnerCount,
                                          std::size_t alphaDrawCount,
                                          bool allAlphaDrawsPresentationCompatible,
                                          bool allAlphaDrawIdentitiesUnique = true)
{
    return alphaOwnerCount >= 1 && alphaDrawCount >= 1 &&
           allAlphaDrawsPresentationCompatible && allAlphaDrawIdentitiesUnique;
}

/**
 * Firestorm's texture-entry edit mode inserts face-selection and highlight
 * passes with their own transient camera/model state. The screen-space D3D12
 * replacement must yield to the ordinary alpha pass until that mode ends.
 */
inline bool liveSceneReplacementInteractionSupported(bool faceEditMode)
{
    return !faceEditMode;
}

/**
 * Visible replacement needs a one-to-one LLFace identity.  A material group
 * spanning several texture-entry faces cannot be checked against the single
 * sorted-alpha draw boundary that is about to be suppressed.
 */
inline bool liveSceneSingleFaceIdentity(uint64_t faceMask)
{
    return faceMask != 0 && (faceMask & (faceMask - 1)) == 0;
}

/**
 * Confirm that the retained private geometry still occupies the same world
 * position as Firestorm's current face.  This is the final safety boundary
 * before an ordinary alpha draw is suppressed.
 */
inline bool liveSceneGeometryCenterCongruent(const float* retainedCenter,
                                             const float* firestormCenter,
                                             float tolerance,
                                             float& distance)
{
    distance = -1.f;
    if (!retainedCenter || !firestormCenter || !std::isfinite(tolerance) || tolerance < 0.f)
    {
        return false;
    }

    float distanceSquared = 0.f;
    for (std::size_t axis = 0; axis < 3; ++axis)
    {
        if (!std::isfinite(retainedCenter[axis]) || !std::isfinite(firestormCenter[axis]))
        {
            return false;
        }
        const float delta = retainedCenter[axis] - firestormCenter[axis];
        distanceSquared += delta * delta;
    }
    distance = std::sqrt(distanceSquared);
    return std::isfinite(distance) && distance <= tolerance;
}

/**
 * Encode a volume texture-entry face in the identity carried between the
 * retained D3D12 material draw and Firestorm's LLDrawInfo.  A zero mask is
 * deliberately invalid so faces outside the compact representation always
 * fall back to the ordinary renderer.
 */
inline uint64_t liveSceneFaceBit(int faceIndex)
{
    return faceIndex >= 0 && faceIndex < 64 ? (uint64_t(1) << faceIndex) : uint64_t(0);
}

/**
 * Convert the absolute index stored in Firestorm's shared render VBO into the
 * face-local index used by the private D3D12 vertex slice.  Replacement must
 * copy this exact render index stream alongside the render positions; mixing
 * VBO vertices with LLVolumeFace indices can pair a rebuilt face with stale
 * topology and visibly detach alpha geometry.
 */
inline bool liveSceneLocalRenderIndex(uint32_t renderIndex,
                                      uint32_t firstRenderVertex,
                                      uint32_t renderVertexCount,
                                      uint16_t& localIndex)
{
    localIndex = 0;
    if (renderVertexCount == 0 || renderIndex < firstRenderVertex)
    {
        return false;
    }
    const uint32_t local = renderIndex - firstRenderVertex;
    if (local >= renderVertexCount || local > UINT16_MAX)
    {
        return false;
    }
    localIndex = static_cast<uint16_t>(local);
    return true;
}

/**
 * Replacement may suppress an OpenGL alpha draw only when it contains the
 * exact same set of texture-entry faces as the private material draw.
 */
inline bool liveSceneDrawIdentityMatches(uint64_t retainedFaceMask,
                                         uint64_t firestormFaceMask)
{
    return retainedFaceMask != 0 && retainedFaceMask == firestormFaceMask;
}

/**
 * A multi-alpha preflight can expose one floating-point depth interpolation
 * outlier after the CPU reference fits a larger mixed-material world batch.
 * Accept it only when every ownership-bearing target agrees, the alpha draws
 * themselves do not write depth, and the error remains tightly bounded.
 */
inline bool gbufferCompositeDepthAccepted(uint32_t depthFailures,
                                          bool hasAlphaBlendDraw,
                                          bool allOtherTargetsMatch,
                                          float maxDepthError)
{
    if (depthFailures == 0) return true;
    return hasAlphaBlendDraw && allOtherTargetsMatch && depthFailures == 1 &&
           std::isfinite(maxDepthError) && maxDepthError <= 0.01f;
}

/**
 * Decide whether a material target produced enough evidence during the fixed
 * 64x64 preflight projection.  An alpha-blended triangle can cover a CPU
 * reference pixel while the texture sample at that pixel has zero alpha, so a
 * successfully read empty target is valid for blend draws.  Opaque and masked
 * draws retain the strict geometry-coverage requirement.
 */
inline bool gbufferMaterialTargetAccepted(bool readbackSucceeded,
                                          bool foundExpectedPixel,
                                          bool geometryCovered,
                                          bool alphaBlended)
{
    return readbackSucceeded &&
           (foundExpectedPixel || !geometryCovered || alphaBlended);
}

struct GBufferDrawSortKey
{
    std::size_t index = 0;
    bool alphaBlended = false;
    float depth = 0.f;
};

/**
 * Transform a source-space group center to D3D normalized device depth.
 * The runtime uses row-vector matrices, matching HLSL mul(position, matrix).
 */
inline float gbufferGroupDepth(const float* center, const float* clipMatrix)
{
    const float clipZ = center[0] * clipMatrix[2] + center[1] * clipMatrix[6] +
                        center[2] * clipMatrix[10] + clipMatrix[14];
    const float clipW = center[0] * clipMatrix[3] + center[1] * clipMatrix[7] +
                        center[2] * clipMatrix[11] + clipMatrix[15];
    const float safeW = std::abs(clipW) < 0.000001f ? (clipW < 0.f ? -0.000001f : 0.000001f) : clipW;
    return clipZ / safeW;
}

/**
 * Preserve opaque submission order, then stably sort alpha draws from far to
 * near. Stable ties keep material extraction order deterministic.
 */
inline std::vector<std::size_t> gbufferDrawOrder(const std::vector<GBufferDrawSortKey>& keys)
{
    std::vector<std::size_t> order;
    std::vector<GBufferDrawSortKey> blended;
    order.reserve(keys.size());
    blended.reserve(keys.size());
    for (const GBufferDrawSortKey& key : keys)
    {
        if (key.alphaBlended) blended.push_back(key);
        else order.push_back(key.index);
    }
    std::stable_sort(blended.begin(), blended.end(), [](const GBufferDrawSortKey& a, const GBufferDrawSortKey& b)
    {
        return a.depth > b.depth;
    });
    for (const GBufferDrawSortKey& key : blended) order.push_back(key.index);
    return order;
}

} // namespace firedodo_bridge
