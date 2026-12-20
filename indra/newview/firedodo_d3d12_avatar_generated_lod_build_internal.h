// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_generated_lod_build_internal.h
 * @brief Round 28: builds the simplified levels of one rigged slice (pure, runs on worker threads).
 */

#pragma once

#include "firedodo_d3d12_avatar_generated_lod_policy_internal.h"

#include "meshoptimizer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace firedodo_d3d12_avatar_generated_lod
{
// Round 61 (Gap G3): Controlled meshopt_simplifySloppy fallback on distant L3 only when
// topology-preserving meshopt_simplify hits seam/non-manifold lock (<10% reduction -> NoReduction).
// Keep L1 and L2 strictly topology-preserving so mid-range/close-up faces and hair never deform.
inline constexpr std::uint32_t kMinSloppyFallbackTriangles = kMinGeneratedSliceTriangles;
inline constexpr std::uint8_t kMinSloppyFallbackLevel = 3u;
inline constexpr float kSloppyMaxRelativeError = 0.25f;
inline constexpr double kSloppyMaxAreaShare = 1.10;

inline bool parseSloppyFallbackEnvStr(const char* raw) noexcept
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

inline bool avatarLodSloppyFallbackEnabled() noexcept
{
    static const bool sEnabled = []() noexcept {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_AVATAR_LOD_SLOPPY_FALLBACK") == 0 && raw != nullptr)
        {
            on = parseSloppyFallbackEnvStr(raw);
            std::free(raw);
        }
        return on;
#else
        return parseSloppyFallbackEnvStr(std::getenv("FIREDODO_D3D12_AVATAR_LOD_SLOPPY_FALLBACK"));
#endif
    }();
    return sEnabled;
}

struct BuildInput
{
    const float* positions = nullptr;       // float3 per slice vertex, 12-byte stride
    const float* normals = nullptr;         // optional float3 per slice vertex
    const std::uint32_t* indices = nullptr; // slice-local triangle list
    std::uint32_t vertexCount = 0u;
    std::uint32_t indexCount = 0u;
    bool allowSloppyFallback = true;
};

struct BuiltLevel
{
    std::vector<std::uint32_t> keptVertices; // slice-local source vertex of each compact vertex
    std::vector<std::uint32_t> indices;      // compact triangle list
    float errorMeters = 0.0f;                // added to the source, summed over the cascade
    float areaShare = 1.0f;                  // Round 28c: surface area against the source
    // kNoLevel when the level has its own data; otherwise the lower level it equals (0 = source).
    std::uint8_t sameAs = kNoLevel;
};

struct BuildResult
{
    std::array<BuiltLevel, kLevelCount> levels{}; // [0] is the source and holds no data
    // Round 28c: levels the area guard (kMinLevelAreaShare) turned down.
    std::array<bool, kLevelCount> areaRejected{};
    // Round 50: levels turned down solely because reduction stayed below kMinUsefulReduction.
    std::array<bool, kLevelCount> minRedRejected{};
    // Round 61 (Gap G3): levels reclaimed via meshopt_simplifySloppy fallback under the 95% area guard.
    std::array<bool, kLevelCount> sloppyFallbackUsed{};
    std::array<std::uint32_t, kLevelCount> sloppyTrisSaved{};
    bool ok = false;
};

// Summed area of a triangle list over float3 positions (12-byte stride).
inline double triangleListArea(const float* positions, const unsigned int* indices, std::size_t indexCount) noexcept
{
    double area = 0.0;
    for (std::size_t i = 0u; i + 2u < indexCount; i += 3u)
    {
        const float* a = positions + 3u * static_cast<std::size_t>(indices[i]);
        const float* b = positions + 3u * static_cast<std::size_t>(indices[i + 1u]);
        const float* c = positions + 3u * static_cast<std::size_t>(indices[i + 2u]);
        const double ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
        const double vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
        const double cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
        area += 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
    }
    return area;
}

// Level k is simplified from level k-1 (a cascade), aiming at kLevelTriangleShare[k] of the
// source. Each step may use only what is left of kLevelMaxErrorMeters[k] after the steps before
// it, so the total error of level k stays within kLevelMaxErrorMeters[k]. Loose parts smaller than
// the step's limit are pruned. A level that would remove less than kMinUsefulReduction, or
// everything, reuses the level below. Round 28c: so does a level that keeps less than
// kMinLevelAreaShare of the source's area; the next level then starts again from the last kept one.
inline BuildResult buildGeneratedLevels(const BuildInput& in)
{
    BuildResult result;
    if (!in.positions || !in.indices || in.vertexCount < 3u || in.indexCount < 3u || (in.indexCount % 3u) != 0u)
    {
        return result;
    }
    for (std::uint32_t i = 0u; i < in.indexCount; ++i)
    {
        if (in.indices[i] >= in.vertexCount)
        {
            return result;
        }
    }

    std::vector<unsigned int> current(in.indices, in.indices + in.indexCount);
    std::vector<unsigned int> simplified(in.indexCount);
    std::vector<unsigned int> remap;
    const float normalWeights[3] = {kNormalAttributeWeight, kNormalAttributeWeight, kNormalAttributeWeight};
    std::uint8_t lastOwnLevel = 0u;
    float accumulatedError = 0.0f;
    const double sourceArea = triangleListArea(in.positions, current.data(), current.size());

    for (std::uint8_t level = 1u; level < kLevelCount; ++level)
    {
        BuiltLevel& out = result.levels[level];
        const std::size_t target = levelTargetIndexCount(in.indexCount, level);
        const float stepLimit = kLevelBuildMaxErrorMeters[level] - accumulatedError;
        if (current.size() <= target || !(stepLimit > 0.0f))
        {
            out.sameAs = lastOwnLevel;
            continue;
        }
        auto runSimplify = [&](float limit, unsigned int opts, float& outErr) -> std::size_t {
            outErr = 0.0f;
            simplified.resize(current.size());
            return in.normals
                ? meshopt_simplifyWithAttributes(simplified.data(), current.data(), current.size(), in.positions,
                                                 in.vertexCount, sizeof(float) * 3u, in.normals, sizeof(float) * 3u,
                                                 normalWeights, 3u, nullptr, target, limit, opts, &outErr)
                : meshopt_simplify(simplified.data(), current.data(), current.size(), in.positions, in.vertexCount,
                                   sizeof(float) * 3u, target, limit, opts, &outErr);
        };
        auto checkUseful = [&](std::size_t c) noexcept -> bool {
            return c >= 3u && (static_cast<double>(c) / static_cast<double>(current.size())) <=
                                  (1.0 - static_cast<double>(kMinUsefulReduction));
        };
        auto evalArea = [&](std::size_t c) noexcept -> double {
            return sourceArea > 0.0 ? triangleListArea(in.positions, simplified.data(), c) / sourceArea : 1.0;
        };
        unsigned int options = meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPrune;
        if (lastOwnLevel != 0u)
        {
            options |= meshopt_SimplifySparse;
        }
        float levelError = 0.0f;
        std::size_t count = runSimplify(stepLimit, options, levelError);
        bool areaRejectedInitial = false;
        double areaShare = 1.0;
        bool accepted = false;
        if (checkUseful(count))
        {
            areaShare = evalArea(count);
            if (areaShare >= static_cast<double>(kMinLevelAreaShare))
            {
                accepted = true;
            }
            else
            {
                areaRejectedInitial = true;
            }
        }
        else if (count < 3u)
        {
            areaRejectedInitial = true;
        }
        // Round 48: when SimplifyPrune drops small loose parts or open borders shrink below
        // kMinLevelAreaShare, retry without Prune and with LockBorder so open edges (hair cards,
        // clothing hems, seams) stay intact while interior triangles still simplify. If a closed
        // curved mesh still falls below 95% chord area at full stepLimit, step the error limit down
        // (0.5x, 0.25x) so we still reclaim triangles cleanly instead of sticking at L0.
        // Round 50: when LockBorder freezes every vertex on open ribbons/hems/UV-split meshes
        // (preventing >=10% reduction), follow with a no-Prune, unlocked-border retry at stepped
        // error limits while keeping the exact same kMinLevelAreaShare (95%) surface-area guard.
        if (!accepted && areaRejectedInitial)
        {
            const std::array<unsigned int, 2> retryOptionSets{
                (options & ~meshopt_SimplifyPrune) | meshopt_SimplifyLockBorder,
                (options & ~meshopt_SimplifyPrune)};
            const std::array<float, 3> retryScales{1.0f, 0.5f, 0.25f};
            for (const unsigned int retryOpts : retryOptionSets)
            {
                for (const float scale : retryScales)
                {
                    const float retryLimit = stepLimit * scale;
                    if (!(retryLimit > 0.0f))
                    {
                        break;
                    }
                    float retryErr = 0.0f;
                    const std::size_t retryCount = runSimplify(retryLimit, retryOpts, retryErr);
                    if (!checkUseful(retryCount))
                    {
                        break;
                    }
                    const double retryArea = evalArea(retryCount);
                    if (retryArea >= static_cast<double>(kMinLevelAreaShare))
                    {
                        count = retryCount;
                        levelError = retryErr;
                        areaShare = retryArea;
                        accepted = true;
                        break;
                    }
                }
                if (accepted)
                {
                    break;
                }
            }
        }
        // Round 61 (Gap G3): When topology-preserving simplification stalls below kMinUsefulReduction
        // on dense non-manifold / UV-split / unshared-vertex meshes (44% of avatar tris in R43),
        // try meshopt_simplifySloppy on coarse levels (L2/L3) while enforcing the exact same
        // meter error budget and [95%, 110%] surface-area preservation guard (zero balding/spikes).
        if (!accepted && !areaRejectedInitial &&
            in.allowSloppyFallback &&
            level >= kMinSloppyFallbackLevel &&
            current.size() >= static_cast<std::size_t>(kMinSloppyFallbackTriangles) * 3u)
        {
            const float meshExtent = meshopt_simplifyScale(in.positions, in.vertexCount, sizeof(float) * 3u);
            if (meshExtent > 1e-5f && std::isfinite(meshExtent))
            {
                const std::array<float, 2> sloppyScales{1.0f, 0.5f};
                for (const float scale : sloppyScales)
                {
                    const float meterLimit = stepLimit * scale;
                    if (!(meterLimit > 0.0f))
                    {
                        break;
                    }
                    const float relLimit = std::clamp(meterLimit / meshExtent, 1e-4f, kSloppyMaxRelativeError);
                    simplified.resize(current.size());
                    float sloppyRelErr = 0.0f;
                    const std::size_t sloppyCount = meshopt_simplifySloppy(
                        simplified.data(),
                        current.data(),
                        current.size(),
                        in.positions,
                        in.vertexCount,
                        sizeof(float) * 3u,
                        nullptr,
                        target,
                        relLimit,
                        &sloppyRelErr);
                    if (!checkUseful(sloppyCount))
                    {
                        continue;
                    }
                    const float sloppyErrMeters = sloppyRelErr * meshExtent;
                    if (!std::isfinite(sloppyErrMeters) || sloppyErrMeters > stepLimit * 1.05f)
                    {
                        continue;
                    }
                    const double sloppyArea = evalArea(sloppyCount);
                    if (sloppyArea >= static_cast<double>(kMinLevelAreaShare) && sloppyArea <= kSloppyMaxAreaShare)
                    {
                        result.sloppyFallbackUsed[level] = true;
                        result.sloppyTrisSaved[level] =
                            static_cast<std::uint32_t>((current.size() - sloppyCount) / 3u);
                        count = sloppyCount;
                        levelError = std::min(stepLimit, sloppyErrMeters);
                        areaShare = sloppyArea;
                        accepted = true;
                        break;
                    }
                }
            }
        }
        if (!accepted)
        {
            out.sameAs = lastOwnLevel;
            if (areaRejectedInitial)
            {
                result.areaRejected[level] = true;
            }
            else
            {
                result.minRedRejected[level] = true;
            }
            continue;
        }
        simplified.resize(count);
        out.areaShare = static_cast<float>(areaShare);
        accumulatedError += levelError;
        out.errorMeters = accumulatedError;

        remap.resize(in.vertexCount);
        const std::size_t unique =
            meshopt_optimizeVertexFetchRemap(remap.data(), simplified.data(), count, in.vertexCount);
        out.keptVertices.resize(unique);
        for (std::uint32_t v = 0u; v < in.vertexCount; ++v)
        {
            if (remap[v] != ~0u)
            {
                out.keptVertices[remap[v]] = v;
            }
        }
        out.indices.resize(count);
        for (std::size_t i = 0u; i < count; ++i)
        {
            out.indices[i] = remap[simplified[i]];
        }
        current.assign(simplified.begin(), simplified.end());
        lastOwnLevel = level;
    }
    result.ok = true;
    return result;
}

// Level whose data stands in for the requested level (follows sameAs; 0 = source).
inline std::uint8_t resolveBuiltLevel(const std::array<std::uint8_t, kLevelCount>& sameAs, std::uint8_t level) noexcept
{
    if (level > kMaxLevel)
    {
        level = kMaxLevel;
    }
    while (level != 0u && sameAs[level] != kNoLevel)
    {
        const std::uint8_t lower = sameAs[level];
        if (lower >= level)
        {
            return 0u;
        }
        level = lower;
    }
    return level;
}
} // namespace firedodo_d3d12_avatar_generated_lod
