#pragma once
// Paket C (ARCH C4 + Gap G11/G13):
// 1. Position-only shadow index buffer welding via meshopt_generateShadowIndexBuffer
//    (eliminates UV/normal seam vertex splits for opaque static shadow casters).
// 2. Separate skinned avatar Shadow LOD index remapping: remaps a coarser Generated LOD
//    level (L2 or L1) directly into L0's skinned vertex space (ZERO extra skinning, ZERO
//    extra bind vertex memory, 50-70% fewer shadow triangles on nearby L0 avatars).
// 3. Opaque back-face culling double-sided / mirrored LL parity policy.

#include "meshoptimizer.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace firedodo_d3d12_shadow_opt
{
    inline constexpr std::uint32_t kMinStaticShadowIbVertices = 24u;
    inline constexpr std::uint32_t kMinStaticShadowIbIndices = 48u;
    // Round 53: cap synchronous Forsyth vertex-cache optimization inside ensureSliceInStaticArena
    // to <= 12288 indices (4096 tris); larger meshes keep full position welding without stalling
    // Step2a arenaMs for 11-16 ms on static burst frames.
    inline constexpr std::uint32_t kMaxStaticShadowIbVcacheOptIndices = 12288u;
    // Require >= 15% unique vertex reduction from position welding before allocating an extra shadow IB span.
    inline constexpr std::uint32_t kStaticShadowIbMaxUniqueRatioPct = 85u;
    // Require coarser rigged shadow LOD to cut at least 20% of triangles vs main L0 draw.
    inline constexpr std::uint32_t kRiggedShadowLodMaxIndexRatioPct = 80u;

    struct ShadowOptTelemetry
    {
        std::atomic<std::uint64_t> staticShadowIbSlicesBuilt{0u};
        std::atomic<std::uint64_t> staticShadowIbVertsBefore{0u};
        std::atomic<std::uint64_t> staticShadowIbVertsAfter{0u};
        std::atomic<std::uint64_t> staticShadowIbBudgetDeferred{0u};
        std::atomic<std::uint64_t> staticShadowIbVcacheSkippedLarge{0u};
        std::atomic<std::uint64_t> riggedShadowLodSlicesBuilt{0u};
        std::atomic<std::uint64_t> riggedShadowLodMainTris{0u};
        std::atomic<std::uint64_t> riggedShadowLodShadowTris{0u};
        std::atomic<std::uint64_t> pressureAvatarShadowCulledDraws{0u};
        std::atomic<std::uint64_t> pressureDenseClubShadowFrames{0u};
    };

    inline ShadowOptTelemetry sShadowOptTelemetry{};

    inline bool parseEnvBoolDefaultTrue(const char* envName) noexcept
    {
#if defined(_MSC_VER)
        char* raw = nullptr;
        std::size_t len = 0u;
        bool on = true;
        if (_dupenv_s(&raw, &len, envName) == 0 && raw != nullptr)
        {
            on = !(raw[0] == '0' && raw[1] == '\0') &&
                 _stricmp(raw, "false") != 0 &&
                 _stricmp(raw, "off") != 0;
            std::free(raw);
        }
        return on;
#else
        const char* raw = std::getenv(envName);
        if (!raw || raw[0] == '\0') return true;
        return !(raw[0] == '0' && raw[1] == '\0');
#endif
    }

    inline bool staticShadowIndexBufferEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_SHADOW_INDEX_BUFFER");
        return sEnabled;
    }

    inline bool skinnedShadowLodEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_SKINNED_SHADOW_LOD");
        return sEnabled;
    }

    // Round 65 (ARCH C4 / Gap G11-G12): GPU-pressure-aware avatar shadow caster rank culling
    // and dense-club cascade tightening. Completely inert when !autoRegUnderPressure (preserves
    // 100% classic behavior and W21 pixel parity).
    inline bool pressureAvatarShadowCullEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_PRESSURE_AVATAR_SHADOW_CULL");
        return sEnabled;
    }

    inline constexpr std::uint32_t kDefaultRiggedShadowCrowdThreshold = 8u;
    inline constexpr std::uint32_t kDefaultRiggedShadowRankCap = 6u;
    inline constexpr std::uint32_t kPressureRiggedShadowCrowdThreshold = 6u;
    inline constexpr std::uint32_t kPressureRiggedShadowRankCap = 4u;
    inline constexpr std::uint32_t kDefaultDenseClubShadowDraws = 1200u;

    [[nodiscard]] inline bool shouldSuppressRiggedAvatarShadow(
        std::uint32_t active3DCrowd,
        std::uint32_t crowdRank,
        bool isSelf,
        bool autoRegUnderPressure,
        bool pressureCullEnabled,
        bool* outPressureCulled = nullptr) noexcept
    {
        if (outPressureCulled)
        {
            *outPressureCulled = false;
        }
        if (isSelf)
        {
            return false;
        }
        const bool baseSuppress =
            (active3DCrowd >= kDefaultRiggedShadowCrowdThreshold) &&
            (crowdRank >= kDefaultRiggedShadowRankCap);
        if (baseSuppress)
        {
            return true;
        }
        if (pressureCullEnabled && autoRegUnderPressure &&
            active3DCrowd >= kPressureRiggedShadowCrowdThreshold &&
            crowdRank >= kPressureRiggedShadowRankCap)
        {
            if (outPressureCulled)
            {
                *outPressureCulled = true;
            }
            return true;
        }
        return false;
    }

    [[nodiscard]] inline bool shouldEnableDenseClubShadowMode(
        std::uint32_t activeDrawsTotal,
        std::uint32_t active3DCrowd,
        bool autoRegUnderPressure,
        bool pressureCullEnabled,
        bool* outPressureTriggered = nullptr) noexcept
    {
        if (outPressureTriggered)
        {
            *outPressureTriggered = false;
        }
        if (activeDrawsTotal >= kDefaultDenseClubShadowDraws)
        {
            return true;
        }
        if (pressureCullEnabled && autoRegUnderPressure &&
            active3DCrowd >= kPressureRiggedShadowCrowdThreshold)
        {
            if (outPressureTriggered)
            {
                *outPressureTriggered = true;
            }
            return true;
        }
        return false;
    }

    struct StaticShadowIbResult
    {
        bool beneficial = false;
        std::uint32_t uniqueMainVerts = 0u;
        std::uint32_t uniqueShadowVerts = 0u;
    };

    // Builds a position-only shadow index buffer via meshopt_generateShadowIndexBuffer.
    // Returns beneficial=true only when welding eliminates >= 15% of unique shaded vertices.
    inline StaticShadowIbResult buildPositionOnlyShadowIndexBuffer(
        const void* vertices,
        std::size_t vertexCount,
        std::size_t vertexStrideBytes,
        const std::uint32_t* srcIndices,
        std::size_t indexCount,
        std::vector<std::uint32_t>& outShadowIndices)
    {
        StaticShadowIbResult res{};
        outShadowIndices.clear();
        if (!vertices || !srcIndices ||
            vertexCount < kMinStaticShadowIbVertices ||
            indexCount < kMinStaticShadowIbIndices ||
            (indexCount % 3u) != 0u ||
            vertexStrideBytes < 12u)
        {
            return res;
        }
        for (std::size_t i = 0u; i < indexCount; ++i)
        {
            if (srcIndices[i] >= vertexCount)
            {
                return res;
            }
        }

        outShadowIndices.resize(indexCount);
        meshopt_generateShadowIndexBuffer(
            outShadowIndices.data(),
            srcIndices,
            indexCount,
            vertices,
            vertexCount,
            12u, // float3 position at offset 0
            vertexStrideBytes);

        // Count distinct referenced vertices before vs after welding (reuse thread_local scratch).
        static thread_local std::vector<std::uint8_t> sSeenMain;
        static thread_local std::vector<std::uint8_t> sSeenShadow;
        sSeenMain.assign(vertexCount, 0u);
        sSeenShadow.assign(vertexCount, 0u);
        std::uint32_t uMain = 0u;
        std::uint32_t uShadow = 0u;
        for (std::size_t i = 0u; i < indexCount; ++i)
        {
            const std::uint32_t mv = srcIndices[i];
            if (!sSeenMain[mv])
            {
                sSeenMain[mv] = 1u;
                ++uMain;
            }
            const std::uint32_t sv = outShadowIndices[i];
            if (sv < vertexCount && !sSeenShadow[sv])
            {
                sSeenShadow[sv] = 1u;
                ++uShadow;
            }
        }
        res.uniqueMainVerts = uMain;
        res.uniqueShadowVerts = uShadow;
        if (uMain > 0u && (static_cast<std::uint64_t>(uShadow) * 100ull) <=
                          (static_cast<std::uint64_t>(uMain) * kStaticShadowIbMaxUniqueRatioPct))
        {
            if (indexCount <= kMaxStaticShadowIbVcacheOptIndices)
            {
                meshopt_optimizeVertexCache(
                    outShadowIndices.data(), outShadowIndices.data(), indexCount, vertexCount);
            }
            else
            {
                sShadowOptTelemetry.staticShadowIbVcacheSkippedLarge.fetch_add(1u, std::memory_order_relaxed);
            }
            res.beneficial = true;
        }
        else
        {
            outShadowIndices.clear();
        }
        return res;
    }

    // Chooses the target coarser shadow LOD level given main-view LOD level and ready flags.
    inline std::uint8_t chooseRiggedShadowLodLevel(
        std::uint8_t mainLodLevel,
        bool hasLevel1,
        bool hasLevel2,
        bool hasLevel3) noexcept
    {
        if (mainLodLevel == 0u)
        {
            if (hasLevel2) return 2u;
            if (hasLevel1) return 1u;
            if (hasLevel3) return 3u;
            return 0u;
        }
        if (mainLodLevel == 1u)
        {
            if (hasLevel2) return 2u;
            if (hasLevel3) return 3u;
            return 1u;
        }
        return mainLodLevel;
    }

    // Remaps a coarser Generated LOD level's compact index buffer back into the source L0
    // slice's vertex space so the shadow pass can reuse L0's already-skinned output vertices
    // with ZERO extra compute skinning and ZERO extra vertex memory.
    inline bool remapCoarserRiggedLodIndicesToSourceSpace(
        std::uint32_t mainVertCount,
        std::uint32_t mainIndexCount,
        std::uint32_t keptCount,
        const std::uint16_t* kept16,
        const std::uint32_t* kept32,
        std::uint32_t coarserIndexCount,
        const std::uint16_t* indices16,
        const std::uint32_t* indices32,
        std::vector<std::uint32_t>& outShadowIndices)
    {
        outShadowIndices.clear();
        if (mainVertCount < 3u || mainIndexCount < 3u ||
            keptCount == 0u || coarserIndexCount < 3u || (coarserIndexCount % 3u) != 0u ||
            (!kept16 && !kept32) || (!indices16 && !indices32))
        {
            return false;
        }
        if (static_cast<std::uint64_t>(coarserIndexCount) * 100ull >
            static_cast<std::uint64_t>(mainIndexCount) * kRiggedShadowLodMaxIndexRatioPct)
        {
            return false;
        }
        outShadowIndices.resize(coarserIndexCount);
        for (std::size_t i = 0u; i < coarserIndexCount; ++i)
        {
            const std::uint32_t compactIdx = indices16
                ? static_cast<std::uint32_t>(indices16[i])
                : indices32[i];
            if (compactIdx >= keptCount)
            {
                outShadowIndices.clear();
                return false;
            }
            const std::uint32_t srcVert = kept16
                ? static_cast<std::uint32_t>(kept16[compactIdx])
                : kept32[compactIdx];
            if (srcVert >= mainVertCount)
            {
                outShadowIndices.clear();
                return false;
            }
            outShadowIndices[i] = srcVert;
        }
        return true;
    }

    // LL parity rule for opaque back-face culling (Gap Analysis Rang 4 / ARCH C4):
    // Double-sided GLTF materials, negative-determinant mirrored transforms, and rigged
    // avatar meshes must stay CULL_MODE_NONE when FIREDODO_D3D12_OPAQUE_BACK_CULL=1.
    inline bool isOpaqueDrawDoubleSidedOrMirrored(
        bool gltfDoubleSided,
        bool hasPositiveModelScale,
        bool isRigged) noexcept
    {
        return gltfDoubleSided || !hasPositiveModelScale || isRigged;
    }
} // namespace firedodo_d3d12_shadow_opt
