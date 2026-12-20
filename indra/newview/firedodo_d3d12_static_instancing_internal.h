// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Round 55 (Gap G14): Static GPU Instancing for Duplicate Meshes.
// Coalesces consecutive identical static arena draws (same indexCount, firstIndex, baseVertex,
// pipeline/state bucket, and contiguous gDrawPackets slots) into a single DrawIndexedInstanced
// command with InstanceCount > 1, indexed via (uDrawPacketIndex + SV_InstanceID) in VS and
// forwarded to PS via nointerpolation drawPktIdx.
// Works across:
//   - GPU-driven Indirect Cull (Stage 1 Prepass + Stage 2 Late Prepass/Lit, up to 16 instances/run)
//   - CPU-built Static CSM Shadow Indirect batches (up to 64 instances/run)
//   - Direct & Double-Sided Static Shadow, Prepass, and Lit draw loops (up to 64 instances/run)
// Runtime kill-switch: FIREDODO_D3D12_STATIC_INSTANCING=0 restores InstanceCount = 1 everywhere.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace firedodo_d3d12_static_instancing
{
    inline constexpr std::uint32_t kMaxStaticInstanceRunCpu = 64u;
    inline constexpr std::uint32_t kMaxStaticInstanceRunGpu = 16u;
    // Matches bit 10 (1024u) in IndirectCullCB::uCullModeFlags.
    inline constexpr std::uint32_t kIndirectCullModeStaticInstancing = (1u << 10u);

    struct StaticInstancingTelemetry
    {
        std::atomic<std::uint64_t> shadowIndirectMergedDraws{0u};
        std::atomic<std::uint64_t> shadowDirectMergedDraws{0u};
        std::atomic<std::uint64_t> prepassDirectMergedDraws{0u};
        std::atomic<std::uint64_t> litDirectMergedDraws{0u};
        std::atomic<std::uint64_t> instancedRunsEmitted{0u};
        std::atomic<std::uint64_t> gpuIndirectInstDispatches{0u};
    };

    inline StaticInstancingTelemetry sStaticInstancingTelemetry{};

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

    inline bool staticInstancingEnabled() noexcept
    {
        static const bool sEnabled = parseEnvBoolDefaultTrue("FIREDODO_D3D12_STATIC_INSTANCING");
        return sEnabled;
    }

    // Returns true iff the next static draw can be merged into prevCmd as a contiguous instance run.
    template <typename IndirectCmdT>
    inline bool canMergeIntoIndirectCmd(
        const IndirectCmdT& prevCmd,
        std::uint32_t nextPacketIndex,
        std::uint32_t nextIndexCount,
        std::uint32_t nextFirstIndex,
        std::int32_t nextBaseVertex,
        std::uint32_t maxRun = kMaxStaticInstanceRunCpu) noexcept
    {
        return prevCmd.InstanceCount > 0u &&
               prevCmd.InstanceCount < maxRun &&
               prevCmd.IndexCountPerInstance == nextIndexCount &&
               prevCmd.StartIndexLocation == nextFirstIndex &&
               prevCmd.BaseVertexLocation == nextBaseVertex &&
               prevCmd.StartInstanceLocation == 0u &&
               (prevCmd.drawPacketIndex + prevCmd.InstanceCount) == nextPacketIndex;
    }

    // Appends a new indirect command or merges into the previous command's InstanceCount.
    // Returns true when merged into the previous command (saving 1 indirect draw command).
    template <typename IndirectCmdT>
    inline bool appendOrMergeIndirectCmd(
        IndirectCmdT* cmds,
        std::uint32_t& ioCount,
        std::uint32_t packetIndex,
        std::uint32_t indexCount,
        std::uint32_t firstIndex,
        std::int32_t baseVertex,
        bool enableMerge,
        std::uint32_t maxRun = kMaxStaticInstanceRunCpu) noexcept
    {
        if (enableMerge && ioCount > 0u)
        {
            IndirectCmdT& prev = cmds[ioCount - 1u];
            if (canMergeIntoIndirectCmd(prev, packetIndex, indexCount, firstIndex, baseVertex, maxRun))
            {
                if (prev.InstanceCount == 1u)
                {
                    sStaticInstancingTelemetry.instancedRunsEmitted.fetch_add(1u, std::memory_order_relaxed);
                }
                ++prev.InstanceCount;
                return true;
            }
        }
        cmds[ioCount] = IndirectCmdT{
            packetIndex,
            indexCount,
            1u,
            firstIndex,
            baseVertex,
            0u};
        ++ioCount;
        return false;
    }

    // Checks whether a direct static draw can extend an active instance run starting at basePktIdx.
    inline bool canExtendDirectStaticRun(
        std::uint32_t basePktIdx,
        std::uint32_t curRunLen,
        std::uint32_t baseIndexCount,
        std::uint32_t baseFirstIndex,
        std::int32_t baseVertex,
        std::uint32_t nextPktIdx,
        std::uint32_t nextIndexCount,
        std::uint32_t nextFirstIndex,
        std::int32_t nextBaseVertex,
        std::uint32_t maxRun = kMaxStaticInstanceRunCpu) noexcept
    {
        return curRunLen > 0u &&
               curRunLen < maxRun &&
               baseIndexCount == nextIndexCount &&
               baseFirstIndex == nextFirstIndex &&
               baseVertex == nextBaseVertex &&
               (basePktIdx + curRunLen) == nextPktIdx;
    }

    // Coarse sort-band key for grouping unranked static opaque draws by mesh geometry while
    // preserving pipelineKind, coarse front-to-back Hi-Z order (quantDist >> 4), specKind,
    // arenaMode, and primary texture slots.
    inline std::uint64_t staticInstancingSortBandKey(std::uint64_t opaqueSortKey, bool doubleSided) noexcept
    {
        // Mask out low 4 bits of quantDist (bits 50..53) so draws in the same 16-unit depth band
        // with identical pipeline/spec/arena/texture/sidedness group by (firstIndex, indexCount, baseVertex).
        constexpr std::uint64_t kCoarseBandMask = ~((0xFull) << 50u);
        return (opaqueSortKey & kCoarseBandMask) ^ (doubleSided ? 0x9E3779B97F4A7C15ull : 0ull);
    }
}
