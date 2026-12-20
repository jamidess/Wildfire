// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
/**
 * @file firedodo_d3d12_render_graph_internal.h
 * @brief Wave W8: Declarative RenderGraph DAG compiler, interval-coloring placed-heap
 *        aliasing allocator, and D3D12 Enhanced Barriers (with legacy fallback).
 *
 * Internal header (excluded from FIREDODO_VIEWER_HEADER_ABI_ID per scripts/firedodo_source_id.py).
 * Include ONLY from `.cpp` translation units or standalone unit tests.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include "firedodo_d3d12_caps_internal.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <utility>
#include <vector>

namespace firedodo_d3d12_render_graph
{
    enum class RgQueueKind : std::uint8_t
    {
        Direct = 0u,
        Compute = 1u
    };

    enum class RgResourceKind : std::uint8_t
    {
        Texture = 0u,
        Buffer = 1u
    };

    enum class RgResourceAccess : std::uint8_t
    {
        Undefined = 0u,
        Common,
        RenderTarget,
        DepthWrite,
        DepthRead,
        ShaderReadPS,
        ShaderReadCS,
        ShaderReadNonPS,
        ShaderReadAll,
        UnorderedAccess,
        IndirectArg,
        CopySrc,
        CopyDst,
        Present
    };

    struct RgEnhancedState
    {
        D3D12_BARRIER_SYNC sync = D3D12_BARRIER_SYNC_NONE;
        D3D12_BARRIER_ACCESS access = D3D12_BARRIER_ACCESS_NO_ACCESS;
        D3D12_BARRIER_LAYOUT layout = D3D12_BARRIER_LAYOUT_COMMON;
    };

    inline constexpr bool isWriteAccess(RgResourceAccess access) noexcept
    {
        switch (access)
        {
        case RgResourceAccess::RenderTarget:
        case RgResourceAccess::DepthWrite:
        case RgResourceAccess::UnorderedAccess:
        case RgResourceAccess::CopyDst:
            return true;
        default:
            return false;
        }
    }

    inline constexpr bool isComputeCompatibleAccess(RgResourceAccess access) noexcept
    {
        switch (access)
        {
        case RgResourceAccess::Undefined:
        case RgResourceAccess::Common:
        case RgResourceAccess::ShaderReadCS:
        case RgResourceAccess::ShaderReadNonPS:
        case RgResourceAccess::UnorderedAccess:
        case RgResourceAccess::CopySrc:
        case RgResourceAccess::CopyDst:
            return true;
        default:
            return false;
        }
    }

    inline constexpr bool isComputeCompatibleLayout(D3D12_BARRIER_LAYOUT layout) noexcept
    {
        switch (layout)
        {
        case D3D12_BARRIER_LAYOUT_UNDEFINED:
        case D3D12_BARRIER_LAYOUT_COMMON:
        case D3D12_BARRIER_LAYOUT_GENERIC_READ:
        case D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS:
        case D3D12_BARRIER_LAYOUT_SHADER_RESOURCE:
        case D3D12_BARRIER_LAYOUT_COPY_SOURCE:
        case D3D12_BARRIER_LAYOUT_COPY_DEST:
        case D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_COMMON:
        case D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_GENERIC_READ:
        case D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_UNORDERED_ACCESS:
        case D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_SHADER_RESOURCE:
        case D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_COPY_SOURCE:
        case D3D12_BARRIER_LAYOUT_COMPUTE_QUEUE_COPY_DEST:
            return true;
        default:
            return false;
        }
    }

    inline constexpr RgEnhancedState toEnhancedState(
        RgResourceAccess access,
        RgQueueKind queueKind) noexcept
    {
        const bool isCompute = (queueKind == RgQueueKind::Compute);
        switch (access)
        {
        case RgResourceAccess::Undefined:
            return {
                D3D12_BARRIER_SYNC_NONE,
                D3D12_BARRIER_ACCESS_NO_ACCESS,
                D3D12_BARRIER_LAYOUT_UNDEFINED};
        case RgResourceAccess::Common:
            return {
                isCompute
                    ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                    : D3D12_BARRIER_SYNC_ALL,
                D3D12_BARRIER_ACCESS_COMMON,
                D3D12_BARRIER_LAYOUT_COMMON};
        case RgResourceAccess::Present:
            return {
                D3D12_BARRIER_SYNC_NONE,
                D3D12_BARRIER_ACCESS_NO_ACCESS,
                D3D12_BARRIER_LAYOUT_COMMON};
        case RgResourceAccess::RenderTarget:
            if (isCompute)
            {
                return {
                    D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                    D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,
                    D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS};
            }
            return {
                D3D12_BARRIER_SYNC_RENDER_TARGET,
                D3D12_BARRIER_ACCESS_RENDER_TARGET,
                D3D12_BARRIER_LAYOUT_RENDER_TARGET};
        case RgResourceAccess::DepthWrite:
            if (isCompute)
            {
                return {
                    D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                    D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                    D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
            }
            return {
                D3D12_BARRIER_SYNC_DEPTH_STENCIL,
                D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE,
                D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_WRITE};
        case RgResourceAccess::DepthRead:
            if (isCompute)
            {
                return {
                    D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                    D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                    D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
            }
            return {
                D3D12_BARRIER_SYNC_DEPTH_STENCIL | D3D12_BARRIER_SYNC_ALL_SHADING,
                D3D12_BARRIER_ACCESS_DEPTH_STENCIL_READ | D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                D3D12_BARRIER_LAYOUT_DEPTH_STENCIL_READ};
        case RgResourceAccess::ShaderReadPS:
            if (isCompute)
            {
                return {
                    D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                    D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                    D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
            }
            return {
                D3D12_BARRIER_SYNC_PIXEL_SHADING,
                D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
        case RgResourceAccess::ShaderReadCS:
            return {
                D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
        case RgResourceAccess::ShaderReadNonPS:
            return {
                isCompute ? D3D12_BARRIER_SYNC_COMPUTE_SHADING : D3D12_BARRIER_SYNC_NON_PIXEL_SHADING,
                D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
        case RgResourceAccess::ShaderReadAll:
            return {
                isCompute ? D3D12_BARRIER_SYNC_COMPUTE_SHADING : D3D12_BARRIER_SYNC_ALL_SHADING,
                D3D12_BARRIER_ACCESS_SHADER_RESOURCE,
                D3D12_BARRIER_LAYOUT_SHADER_RESOURCE};
        case RgResourceAccess::UnorderedAccess:
            return {
                D3D12_BARRIER_SYNC_COMPUTE_SHADING,
                D3D12_BARRIER_ACCESS_UNORDERED_ACCESS,
                D3D12_BARRIER_LAYOUT_UNORDERED_ACCESS};
        case RgResourceAccess::IndirectArg:
            return {
                isCompute ? D3D12_BARRIER_SYNC_COMPUTE_SHADING : D3D12_BARRIER_SYNC_EXECUTE_INDIRECT,
                isCompute ? D3D12_BARRIER_ACCESS_SHADER_RESOURCE : D3D12_BARRIER_ACCESS_INDIRECT_ARGUMENT,
                D3D12_BARRIER_LAYOUT_COMMON};
        case RgResourceAccess::CopySrc:
            return {
                D3D12_BARRIER_SYNC_COPY,
                D3D12_BARRIER_ACCESS_COPY_SOURCE,
                D3D12_BARRIER_LAYOUT_COPY_SOURCE};
        case RgResourceAccess::CopyDst:
            return {
                D3D12_BARRIER_SYNC_COPY,
                D3D12_BARRIER_ACCESS_COPY_DEST,
                D3D12_BARRIER_LAYOUT_COPY_DEST};
        }
        return {};
    }

    inline constexpr D3D12_RESOURCE_STATES toLegacyState(
        RgResourceAccess access,
        RgQueueKind queueKind) noexcept
    {
        const bool isCompute = (queueKind == RgQueueKind::Compute);
        switch (access)
        {
        case RgResourceAccess::Undefined:
        case RgResourceAccess::Common:
        case RgResourceAccess::Present:
            return D3D12_RESOURCE_STATE_COMMON;
        case RgResourceAccess::RenderTarget:
            return isCompute ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : D3D12_RESOURCE_STATE_RENDER_TARGET;
        case RgResourceAccess::DepthWrite:
            return isCompute ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_DEPTH_WRITE;
        case RgResourceAccess::DepthRead:
            return isCompute
                ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                : (D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        case RgResourceAccess::ShaderReadPS:
            return isCompute
                ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        case RgResourceAccess::ShaderReadCS:
        case RgResourceAccess::ShaderReadNonPS:
            return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        case RgResourceAccess::ShaderReadAll:
            return isCompute
                ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                : (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        case RgResourceAccess::UnorderedAccess:
            return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        case RgResourceAccess::IndirectArg:
            return isCompute ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
        case RgResourceAccess::CopySrc:
            return D3D12_RESOURCE_STATE_COPY_SOURCE;
        case RgResourceAccess::CopyDst:
            return D3D12_RESOURCE_STATE_COPY_DEST;
        }
        return D3D12_RESOURCE_STATE_COMMON;
    }

    inline constexpr D3D12_BARRIER_SUBRESOURCE_RANGE kAllBarrierSubresources{
        D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, 0u, 0u, 0u, 0u, 0u};

    inline constexpr std::uint64_t alignUpU64(std::uint64_t value, std::uint64_t alignment) noexcept
    {
        const std::uint64_t a = (alignment > 1u) ? alignment : 1u;
        const std::uint64_t rem = value % a;
        return (rem == 0u) ? value : (value + (a - rem));
    }

    struct RgTransientAllocRequest
    {
        std::uint32_t resourceIndex = 0u;
        std::uint64_t sizeBytes = 0u;
        std::uint64_t alignment = 65536u;
        std::uint32_t firstUsePass = 0u;
        std::uint32_t lastUsePass = 0u;
        RgQueueKind queueKind = RgQueueKind::Direct;
        bool aliasEligible = true;
    };

    struct RgTransientPlacement
    {
        std::uint32_t resourceIndex = 0u;
        std::uint64_t offsetBytes = 0u;
        std::uint64_t sizeBytes = 0u;
        std::uint32_t firstUsePass = 0u;
        std::uint32_t lastUsePass = 0u;
        RgQueueKind queueKind = RgQueueKind::Direct;
        std::uint32_t prevAliasedResourceIndex = (std::numeric_limits<std::uint32_t>::max)();
        bool placedInHeap = false;
    };

    struct RgTransientPackStats
    {
        std::uint64_t unaliasedBytes = 0u;
        std::uint64_t aliasedHeapBytes = 0u;
        std::uint64_t aliasedBytesSaved = 0u;
        std::uint32_t aliasedResourceCount = 0u;
    };

    struct RgTransientPackScratch
    {
        struct ConflictSpan
        {
            std::uint64_t begin = 0u;
            std::uint64_t end = 0u;
        };

        std::vector<std::uint32_t> order;
        std::vector<RgTransientPlacement> placed;
        std::vector<ConflictSpan> conflicts;

        void clearKeepCapacity() noexcept
        {
            order.clear();
            placed.clear();
            conflicts.clear();
        }
    };

    /**
     * Greedy first-fit interval-coloring packer on (sizeBytes, alignment).
     * Guarantees:
     *  - Zero overlapping [firstUsePass, lastUsePass] lifetimes share any byte in [offset, offset + size).
     *  - Resources on different queues (Direct vs Compute) NEVER share heap memory.
     *  - Non-alias-eligible resources (persistent history, depth, swapchain) are never aliased.
     *  - All offsets strictly satisfy (offset % alignment == 0).
     */
    inline RgTransientPackStats packTransientIntervals(
        const RgTransientAllocRequest* requests,
        std::size_t requestCount,
        bool enableAliasing,
        std::vector<RgTransientPlacement>& outPlacements,
        RgTransientPackScratch& scratch) noexcept
    {
        scratch.clearKeepCapacity();
        outPlacements.clear();

        RgTransientPackStats stats{};
        if (!requests || requestCount == 0u)
        {
            return stats;
        }

        outPlacements.resize(requestCount);
        scratch.order.reserve(requestCount);
        for (std::size_t i = 0u; i < requestCount; ++i)
        {
            const auto& req = requests[i];
            auto& dst = outPlacements[i];
            dst.resourceIndex = req.resourceIndex;
            dst.sizeBytes = req.sizeBytes;
            dst.firstUsePass = req.firstUsePass;
            dst.lastUsePass = req.lastUsePass;
            dst.queueKind = req.queueKind;
            dst.placedInHeap = (req.sizeBytes > 0u) && req.aliasEligible;
            if (req.sizeBytes > 0u && req.aliasEligible)
            {
                scratch.order.push_back(static_cast<std::uint32_t>(i));
                stats.unaliasedBytes += req.sizeBytes;
                if (enableAliasing)
                {
                    ++stats.aliasedResourceCount;
                }
            }
        }

        if (scratch.order.empty())
        {
            return stats;
        }

        std::sort(
            scratch.order.begin(),
            scratch.order.end(),
            [requests](std::uint32_t aIdx, std::uint32_t bIdx) noexcept {
                const auto& a = requests[aIdx];
                const auto& b = requests[bIdx];
                if (a.firstUsePass != b.firstUsePass)
                {
                    return a.firstUsePass < b.firstUsePass;
                }
                if (a.sizeBytes != b.sizeBytes)
                {
                    return a.sizeBytes > b.sizeBytes;
                }
                return a.resourceIndex < b.resourceIndex;
            });

        std::uint64_t linearCursor = 0u;
        for (std::uint32_t reqIdx : scratch.order)
        {
            const auto& req = requests[reqIdx];
            const std::uint64_t align = (req.alignment > 1u) ? req.alignment : 65536u;
            const std::uint32_t reqFirst = req.firstUsePass;
            const std::uint32_t reqLast = (req.lastUsePass >= req.firstUsePass) ? req.lastUsePass : req.firstUsePass;

            std::uint64_t chosenOffset = 0u;
            std::uint32_t prevAliasIdx = (std::numeric_limits<std::uint32_t>::max)();

            if (!enableAliasing)
            {
                chosenOffset = alignUpU64(linearCursor, align);
                linearCursor = chosenOffset + req.sizeBytes;
            }
            else
            {
                scratch.conflicts.clear();
                for (const auto& p : scratch.placed)
                {
                    const bool intervalsOverlap = !(p.lastUsePass < reqFirst || reqLast < p.firstUsePass);
                    // Never alias across different queues (AsyncCompute vs Direct)!
                    const bool crossQueueForbidden = (p.queueKind != req.queueKind);
                    if (intervalsOverlap || crossQueueForbidden)
                    {
                        scratch.conflicts.push_back({p.offsetBytes, p.offsetBytes + p.sizeBytes});
                    }
                }
                std::sort(
                    scratch.conflicts.begin(),
                    scratch.conflicts.end(),
                    [](const RgTransientPackScratch::ConflictSpan& a,
                       const RgTransientPackScratch::ConflictSpan& b) noexcept {
                        if (a.begin != b.begin)
                        {
                            return a.begin < b.begin;
                        }
                        return a.end < b.end;
                    });

                std::uint64_t candidate = 0u;
                for (const auto& span : scratch.conflicts)
                {
                    candidate = alignUpU64(candidate, align);
                    if (candidate + req.sizeBytes <= span.begin)
                    {
                        break;
                    }
                    if (candidate < span.end)
                    {
                        candidate = span.end;
                    }
                }
                chosenOffset = alignUpU64(candidate, align);

                // Find the most recent preceding resource on the same queue whose byte range overlaps.
                std::uint32_t bestLastPass = 0u;
                bool foundPrev = false;
                for (const auto& p : scratch.placed)
                {
                    if (p.queueKind != req.queueKind || p.lastUsePass >= reqFirst)
                    {
                        continue;
                    }
                    const bool byteOverlap =
                        (p.offsetBytes < chosenOffset + req.sizeBytes) &&
                        (chosenOffset < p.offsetBytes + p.sizeBytes);
                    if (byteOverlap && (!foundPrev || p.lastUsePass >= bestLastPass))
                    {
                        bestLastPass = p.lastUsePass;
                        prevAliasIdx = p.resourceIndex;
                        foundPrev = true;
                    }
                }
            }

            RgTransientPlacement placement{};
            placement.resourceIndex = req.resourceIndex;
            placement.offsetBytes = chosenOffset;
            placement.sizeBytes = req.sizeBytes;
            placement.firstUsePass = reqFirst;
            placement.lastUsePass = reqLast;
            placement.queueKind = req.queueKind;
            placement.prevAliasedResourceIndex = prevAliasIdx;
            placement.placedInHeap = true;
            scratch.placed.push_back(placement);
            outPlacements[reqIdx] = placement;

            if (chosenOffset + req.sizeBytes > stats.aliasedHeapBytes)
            {
                stats.aliasedHeapBytes = chosenOffset + req.sizeBytes;
            }
        }

        stats.aliasedBytesSaved = (stats.unaliasedBytes > stats.aliasedHeapBytes)
            ? (stats.unaliasedBytes - stats.aliasedHeapBytes)
            : 0u;
        return stats;
    }

    struct RgResourceDesc
    {
        const char* name = nullptr;
        RgResourceKind kind = RgResourceKind::Texture;
        ID3D12Resource* resource = nullptr;
        RgResourceAccess initialAccess = RgResourceAccess::Common;
        RgResourceAccess finalAccess = RgResourceAccess::Common;
        bool isTransient = false;
        bool isAliasEligible = false;
        bool isPersistentHistory = false;
        std::uint64_t sizeBytes = 0u;
        std::uint64_t alignment = 65536u;
        D3D12_RESOURCE_FLAGS resourceFlags = D3D12_RESOURCE_FLAG_NONE;
    };

    struct RgPassAccess
    {
        std::uint32_t resourceId = 0u;
        RgResourceAccess access = RgResourceAccess::Common;
    };

    struct RgDagEdge
    {
        std::uint32_t fromPass = 0u;
        std::uint32_t toPass = 0u;
        std::uint32_t resourceId = 0u;
    };

    class FiredodoRenderGraph
    {
    public:
        struct PassNode
        {
            const char* name = nullptr;
            RgQueueKind queueKind = RgQueueKind::Direct;
            std::uint32_t accessBegin = 0u;
            std::uint32_t accessCount = 0u;
            void (*executeFn)(void*, ID3D12GraphicsCommandList*) = nullptr;
            void* userCtx = nullptr;
            std::uint32_t userTag = 0u;
        };

        struct ResourceState
        {
            RgResourceDesc desc{};
            std::uint32_t firstUseExec = (std::numeric_limits<std::uint32_t>::max)();
            std::uint32_t lastUseExec = 0u;
            std::uint8_t usedQueueMask = 0u;
            RgResourceAccess currentAccess = RgResourceAccess::Common;
            D3D12_BARRIER_SYNC lastSync = D3D12_BARRIER_SYNC_NONE;
            D3D12_BARRIER_ACCESS lastAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            D3D12_BARRIER_SYNC lastSpecificSync = D3D12_BARRIER_SYNC_NONE;
            D3D12_BARRIER_ACCESS lastSpecificAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            D3D12_BARRIER_LAYOUT currentLayout = D3D12_BARRIER_LAYOUT_COMMON;
            D3D12_RESOURCE_STATES currentLegacyState = D3D12_RESOURCE_STATE_COMMON;
            bool touchedInGraph = false;
            bool aliasedActivated = false;
            std::uint64_t heapOffset = 0u;
            std::uint32_t prevAliasedResourceId = (std::numeric_limits<std::uint32_t>::max)();
        };

        struct ExplicitDep
        {
            std::uint32_t fromPass = 0u;
            std::uint32_t toPass = 0u;
        };

        void reset() noexcept
        {
            mResources.clear();
            mPasses.clear();
            mAccesses.clear();
            mExplicitDeps.clear();
            mDagEdges.clear();
            mCompiledOrder.clear();
            mPassExecPos.clear();
            mAllocRequests.clear();
            mPlacements.clear();
            mInDegree.clear();
            mResTracker.clear();
            mEarlyReadPasses.clear();
            mTexBarriers.clear();
            mBufBarriers.clear();
            mGlobalBarriers.clear();
            mLegacyBarriers.clear();
            mPostDiscardBarriers.clear();
            mPostDiscardLegacyBarriers.clear();
            mDiscardList.clear();
            mLastPackStats = {};
            mCompiled = false;
        }

        std::uint32_t declareResource(const RgResourceDesc& desc) noexcept
        {
            const std::uint32_t id = static_cast<std::uint32_t>(mResources.size());
            ResourceState state{};
            state.desc = desc;
            if (desc.isPersistentHistory)
            {
                state.desc.isAliasEligible = false;
            }
            state.currentAccess = desc.initialAccess;
            const RgEnhancedState initEb = toEnhancedState(desc.initialAccess, RgQueueKind::Direct);
            state.currentLayout = initEb.layout;
            if (desc.initialAccess == RgResourceAccess::Undefined)
            {
                state.lastSync = D3D12_BARRIER_SYNC_NONE;
                state.lastAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
                state.lastSpecificSync = D3D12_BARRIER_SYNC_NONE;
                state.lastSpecificAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            }
            else
            {
                state.lastSync = (initEb.sync != D3D12_BARRIER_SYNC_NONE)
                    ? initEb.sync
                    : D3D12_BARRIER_SYNC_ALL;
                state.lastAccess = (initEb.access != D3D12_BARRIER_ACCESS_NO_ACCESS)
                    ? initEb.access
                    : D3D12_BARRIER_ACCESS_COMMON;
                if (state.lastAccess != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                    state.lastAccess != D3D12_BARRIER_ACCESS_COMMON)
                {
                    state.lastSpecificSync = state.lastSync;
                    state.lastSpecificAccess = state.lastAccess;
                }
                else
                {
                    state.lastSpecificSync = D3D12_BARRIER_SYNC_NONE;
                    state.lastSpecificAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
                }
            }
            state.currentLegacyState = toLegacyState(desc.initialAccess, RgQueueKind::Direct);
            mResources.push_back(state);
            return id;
        }

        std::uint32_t addPass(
            const char* name,
            RgQueueKind queueKind,
            const RgPassAccess* accesses,
            std::uint32_t accessCount,
            void (*executeFn)(void*, ID3D12GraphicsCommandList*) = nullptr,
            void* userCtx = nullptr,
            std::uint32_t userTag = 0u) noexcept
        {
            const std::uint32_t passId = static_cast<std::uint32_t>(mPasses.size());
            PassNode node{};
            node.name = name;
            node.queueKind = queueKind;
            node.accessBegin = static_cast<std::uint32_t>(mAccesses.size());
            node.accessCount = accessCount;
            node.executeFn = executeFn;
            node.userCtx = userCtx;
            node.userTag = userTag;
            for (std::uint32_t i = 0u; i < accessCount; ++i)
            {
                mAccesses.push_back(accesses[i]);
            }
            mPasses.push_back(node);
            return passId;
        }

        void addDependency(std::uint32_t fromPass, std::uint32_t toPass) noexcept
        {
            if (fromPass != toPass && fromPass < mPasses.size() && toPass < mPasses.size())
            {
                mExplicitDeps.push_back({fromPass, toPass});
            }
        }

        bool compile(bool enableAliasing = true) noexcept
        {
            mCompiled = false;
            mDagEdges.clear();
            mCompiledOrder.clear();
            mAllocRequests.clear();
            mPlacements.clear();
            mLastPackStats = {};

            const std::uint32_t numPasses = static_cast<std::uint32_t>(mPasses.size());
            const std::uint32_t numRes = static_cast<std::uint32_t>(mResources.size());
            if (numPasses == 0u)
            {
                mCompiled = true;
                return true;
            }

            mResTracker.resize(numRes);
            for (std::uint32_t ri = 0u; ri < numRes; ++ri)
            {
                mResTracker[ri] = {};
            }

            mEarlyReadPasses.clear();
            // Build RAW / WAR / WAW hazard DAG edges.
            // If a fresh-transient resource (initialAccess == Undefined) is read before its first write
            // in registration order, link firstWriter -> earlyReader so topological sort orders producer first!
            for (std::uint32_t pi = 0u; pi < numPasses; ++pi)
            {
                const auto& pass = mPasses[pi];
                for (std::uint32_t ai = 0u; ai < pass.accessCount; ++ai)
                {
                    const auto& acc = mAccesses[pass.accessBegin + ai];
                    if (acc.resourceId >= numRes)
                    {
                        continue;
                    }
                    auto& tr = mResTracker[acc.resourceId];
                    const bool writing = isWriteAccess(acc.access);
                    if (writing)
                    {
                        const bool isFirstUndefinedWrite =
                            !tr.hasWriter &&
                            (mResources[acc.resourceId].desc.initialAccess == RgResourceAccess::Undefined);
                        if (isFirstUndefinedWrite)
                        {
                            for (const auto& er : mEarlyReadPasses)
                            {
                                if (er.resourceId == acc.resourceId && er.passId != pi)
                                {
                                    addDagEdgeUnique(pi, er.passId, acc.resourceId);
                                }
                            }
                        }
                        else if (tr.hasLastReader)
                        {
                            for (std::uint32_t rIdx = 0u; rIdx < tr.readerCount; ++rIdx)
                            {
                                const std::uint32_t readerPass = tr.recentReaders[rIdx];
                                if (readerPass != pi)
                                {
                                    addDagEdgeUnique(readerPass, pi, acc.resourceId);
                                }
                            }
                            tr.readerCount = 0u;
                            tr.hasLastReader = false;
                        }
                        else if (tr.hasWriter && tr.lastWriterPass != pi)
                        {
                            addDagEdgeUnique(tr.lastWriterPass, pi, acc.resourceId);
                        }
                        tr.lastWriterPass = pi;
                        tr.hasWriter = true;
                    }
                    else
                    {
                        if (!tr.hasWriter &&
                            mResources[acc.resourceId].desc.initialAccess == RgResourceAccess::Undefined)
                        {
                            mEarlyReadPasses.push_back({acc.resourceId, pi});
                        }
                        else if (tr.hasWriter && tr.lastWriterPass != pi)
                        {
                            addDagEdgeUnique(tr.lastWriterPass, pi, acc.resourceId);
                        }
                        if (tr.readerCount < ResourceTracker::kMaxInlineReaders)
                        {
                            tr.recentReaders[tr.readerCount++] = pi;
                        }
                        else
                        {
                            tr.recentReaders[ResourceTracker::kMaxInlineReaders - 1u] = pi;
                        }
                        tr.hasLastReader = true;
                    }
                }
            }

            for (const auto& dep : mExplicitDeps)
            {
                addDagEdgeUnique(dep.fromPass, dep.toPass, (std::numeric_limits<std::uint32_t>::max)());
            }

            // Kahn's topological sort with deterministic lowest-passId tie-breaker.
            mInDegree.assign(numPasses, 0u);
            for (const auto& e : mDagEdges)
            {
                if (e.fromPass < numPasses && e.toPass < numPasses)
                {
                    ++mInDegree[e.toPass];
                }
            }
            mReadyQueue.clear();
            for (std::uint32_t pi = 0u; pi < numPasses; ++pi)
            {
                if (mInDegree[pi] == 0u)
                {
                    mReadyQueue.push_back(pi);
                }
            }
            std::make_heap(mReadyQueue.begin(), mReadyQueue.end(), std::greater<std::uint32_t>{});

            mCompiledOrder.reserve(numPasses);
            while (!mReadyQueue.empty())
            {
                std::pop_heap(mReadyQueue.begin(), mReadyQueue.end(), std::greater<std::uint32_t>{});
                const std::uint32_t cur = mReadyQueue.back();
                mReadyQueue.pop_back();
                mCompiledOrder.push_back(cur);

                for (const auto& e : mDagEdges)
                {
                    if (e.fromPass == cur)
                    {
                        if (mInDegree[e.toPass] > 0u && --mInDegree[e.toPass] == 0u)
                        {
                            mReadyQueue.push_back(e.toPass);
                            std::push_heap(mReadyQueue.begin(), mReadyQueue.end(), std::greater<std::uint32_t>{});
                        }
                    }
                }
            }

            if (mCompiledOrder.size() != numPasses)
            {
                return false; // Cycle detected in RenderGraph DAG!
            }

            mPassExecPos.assign(numPasses, 0u);
            for (std::uint32_t execIdx = 0u; execIdx < numPasses; ++execIdx)
            {
                mPassExecPos[mCompiledOrder[execIdx]] = execIdx;
            }

            // Compute exact [firstUseExec, lastUseExec] lifetimes and queue masks.
            for (std::uint32_t execIdx = 0u; execIdx < numPasses; ++execIdx)
            {
                const auto& pass = mPasses[mCompiledOrder[execIdx]];
                const std::uint8_t qBit = static_cast<std::uint8_t>(1u << static_cast<std::uint8_t>(pass.queueKind));
                for (std::uint32_t ai = 0u; ai < pass.accessCount; ++ai)
                {
                    const auto& acc = mAccesses[pass.accessBegin + ai];
                    if (acc.resourceId >= numRes)
                    {
                        continue;
                    }
                    auto& res = mResources[acc.resourceId];
                    if (!res.touchedInGraph)
                    {
                        res.firstUseExec = execIdx;
                        res.lastUseExec = execIdx;
                        res.touchedInGraph = true;
                    }
                    else
                    {
                        res.firstUseExec = (std::min)(res.firstUseExec, execIdx);
                        res.lastUseExec = (std::max)(res.lastUseExec, execIdx);
                    }
                    res.usedQueueMask |= qBit;
                }
            }

            // Exclude persistent history or multi-queue resources from aliasing.
            for (std::uint32_t ri = 0u; ri < numRes; ++ri)
            {
                auto& res = mResources[ri];
                if (!res.touchedInGraph ||
                    res.desc.isPersistentHistory ||
                    !res.desc.isTransient ||
                    res.usedQueueMask == 0x3u ||
                    res.desc.sizeBytes == 0u)
                {
                    res.desc.isAliasEligible = false;
                }
                if (res.desc.isAliasEligible)
                {
                    RgTransientAllocRequest req{};
                    req.resourceIndex = ri;
                    req.sizeBytes = res.desc.sizeBytes;
                    req.alignment = (res.desc.alignment > 1u) ? res.desc.alignment : 65536u;
                    req.firstUsePass = res.firstUseExec;
                    req.lastUsePass = res.lastUseExec;
                    req.queueKind = (res.usedQueueMask == 0x2u) ? RgQueueKind::Compute : RgQueueKind::Direct;
                    req.aliasEligible = true;
                    mAllocRequests.push_back(req);
                }
            }

            if (!mAllocRequests.empty())
            {
                mLastPackStats = packTransientIntervals(
                    mAllocRequests.data(),
                    mAllocRequests.size(),
                    enableAliasing,
                    mPlacements,
                    mPackScratch);
                for (const auto& p : mPlacements)
                {
                    if (p.resourceIndex < numRes && p.placedInHeap)
                    {
                        mResources[p.resourceIndex].heapOffset = p.offsetBytes;
                        mResources[p.resourceIndex].prevAliasedResourceId = p.prevAliasedResourceIndex;
                    }
                }
            }

            mCompiled = true;
            return true;
        }

        void execute(
            ID3D12GraphicsCommandList* cmdList,
            bool enhancedBarriersActive,
            std::uint32_t* outBarrierCalls = nullptr,
            std::uint32_t* outTransitionsCount = nullptr) noexcept
        {
            if (!mCompiled || !cmdList)
            {
                return;
            }

            ID3D12GraphicsCommandList7* cmdList7 = nullptr;
            if (enhancedBarriersActive)
            {
                (void)cmdList->QueryInterface(__uuidof(ID3D12GraphicsCommandList7), reinterpret_cast<void**>(&cmdList7));
            }
            struct ReleaseCl7Guard
            {
                ID3D12GraphicsCommandList7* ptr = nullptr;
                ~ReleaseCl7Guard() noexcept
                {
                    if (ptr)
                    {
                        ptr->Release();
                        ptr = nullptr;
                    }
                }
            } cl7Guard{cmdList7};

            const std::uint32_t numRes = static_cast<std::uint32_t>(mResources.size());
            const std::uint32_t numPasses = static_cast<std::uint32_t>(mCompiledOrder.size());

            for (std::uint32_t execIdx = 0u; execIdx < numPasses; ++execIdx)
            {
                const auto& pass = mPasses[mCompiledOrder[execIdx]];
                mTexBarriers.clear();
                mBufBarriers.clear();
                mGlobalBarriers.clear();
                mLegacyBarriers.clear();
                mPostDiscardBarriers.clear();
                mPostDiscardLegacyBarriers.clear();
                mDiscardList.clear();

                for (std::uint32_t ai = 0u; ai < pass.accessCount; ++ai)
                {
                    const auto& acc = mAccesses[pass.accessBegin + ai];
                    if (acc.resourceId >= numRes)
                    {
                        continue;
                    }
                    auto& res = mResources[acc.resourceId];
                    ID3D12Resource* const d3dRes = res.desc.resource;
                    if (!d3dRes)
                    {
                        continue;
                    }

                    const RgEnhancedState targetEb = toEnhancedState(acc.access, pass.queueKind);
                    const D3D12_RESOURCE_STATES targetLegacy = toLegacyState(acc.access, pass.queueKind);

                    const bool isFirstActivationOfAlias =
                        res.desc.isAliasEligible && !res.aliasedActivated && isWriteAccess(acc.access);

                    if (isFirstActivationOfAlias)
                    {
                        res.aliasedActivated = true;
                        const bool hasPrevAlias =
                            res.prevAliasedResourceId < numRes &&
                            mResources[res.prevAliasedResourceId].desc.resource != nullptr;
                        ID3D12Resource* const prevD3dRes = hasPrevAlias
                            ? mResources[res.prevAliasedResourceId].desc.resource
                            : nullptr;

                        if (cmdList7 != nullptr)
                        {
                            if (hasPrevAlias)
                            {
                                const auto& prevRes = mResources[res.prevAliasedResourceId];
                                if (prevRes.lastSpecificSync != D3D12_BARRIER_SYNC_NONE &&
                                    prevRes.lastSpecificAccess != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                                    prevRes.lastSpecificAccess != D3D12_BARRIER_ACCESS_COMMON)
                                {
                                    D3D12_GLOBAL_BARRIER gb{};
                                    gb.SyncBefore = prevRes.lastSpecificSync;
                                    gb.SyncAfter = targetEb.sync;
                                    gb.AccessBefore = prevRes.lastSpecificAccess;
                                    gb.AccessAfter = targetEb.access;
                                    mGlobalBarriers.push_back(gb);
                                }
                            }

                            if (res.desc.kind == RgResourceKind::Buffer)
                            {
                                D3D12_BUFFER_BARRIER bb{};
                                bb.SyncBefore = D3D12_BARRIER_SYNC_NONE;
                                bb.SyncAfter = targetEb.sync;
                                bb.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
                                bb.AccessAfter = targetEb.access;
                                bb.pResource = d3dRes;
                                bb.Offset = 0ull;
                                bb.Size = UINT64_MAX;
                                mBufBarriers.push_back(bb);
                            }
                            else
                            {
                                const bool needDirectRtHopForDiscard =
                                    (pass.queueKind == RgQueueKind::Direct) &&
                                    (acc.access == RgResourceAccess::UnorderedAccess) &&
                                    ((res.desc.resourceFlags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0);

                                if (needDirectRtHopForDiscard)
                                {
                                    D3D12_TEXTURE_BARRIER tb{};
                                    tb.SyncBefore = D3D12_BARRIER_SYNC_NONE;
                                    tb.SyncAfter = D3D12_BARRIER_SYNC_RENDER_TARGET;
                                    tb.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
                                    tb.AccessAfter = D3D12_BARRIER_ACCESS_RENDER_TARGET;
                                    tb.LayoutBefore = D3D12_BARRIER_LAYOUT_UNDEFINED;
                                    tb.LayoutAfter = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
                                    tb.pResource = d3dRes;
                                    tb.Subresources = kAllBarrierSubresources;
                                    tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;
                                    mTexBarriers.push_back(tb);
                                    mDiscardList.push_back(d3dRes);

                                    D3D12_TEXTURE_BARRIER tbUav{};
                                    tbUav.SyncBefore = D3D12_BARRIER_SYNC_RENDER_TARGET;
                                    tbUav.SyncAfter = targetEb.sync;
                                    tbUav.AccessBefore = D3D12_BARRIER_ACCESS_RENDER_TARGET;
                                    tbUav.AccessAfter = targetEb.access;
                                    tbUav.LayoutBefore = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
                                    tbUav.LayoutAfter = targetEb.layout;
                                    tbUav.pResource = d3dRes;
                                    tbUav.Subresources = kAllBarrierSubresources;
                                    tbUav.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                                    mPostDiscardBarriers.push_back(tbUav);
                                }
                                else
                                {
                                    D3D12_TEXTURE_BARRIER tb{};
                                    tb.SyncBefore = D3D12_BARRIER_SYNC_NONE;
                                    tb.SyncAfter = targetEb.sync;
                                    tb.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
                                    tb.AccessAfter = targetEb.access;
                                    tb.LayoutBefore = D3D12_BARRIER_LAYOUT_UNDEFINED;
                                    tb.LayoutAfter = targetEb.layout;
                                    tb.pResource = d3dRes;
                                    tb.Subresources = kAllBarrierSubresources;
                                    tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;
                                    mTexBarriers.push_back(tb);
                                    if (canCallDiscardInLayout(pass.queueKind, res.desc.resourceFlags, acc.access))
                                    {
                                        mDiscardList.push_back(d3dRes);
                                    }
                                }
                            }
                        }
                        else
                        {
                            if (hasPrevAlias)
                            {
                                D3D12_RESOURCE_BARRIER ab{};
                                ab.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
                                ab.Aliasing.pResourceBefore = prevD3dRes;
                                ab.Aliasing.pResourceAfter = d3dRes;
                                mLegacyBarriers.push_back(ab);
                            }
                            else
                            {
                                D3D12_RESOURCE_BARRIER ab{};
                                ab.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
                                ab.Aliasing.pResourceBefore = nullptr;
                                ab.Aliasing.pResourceAfter = d3dRes;
                                mLegacyBarriers.push_back(ab);
                            }

                            const bool needDirectRtHopForDiscard =
                                (pass.queueKind == RgQueueKind::Direct) &&
                                (res.desc.kind == RgResourceKind::Texture) &&
                                (acc.access == RgResourceAccess::UnorderedAccess) &&
                                ((res.desc.resourceFlags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0);

                            if (needDirectRtHopForDiscard)
                            {
                                if (res.currentLegacyState != D3D12_RESOURCE_STATE_RENDER_TARGET)
                                {
                                    D3D12_RESOURCE_BARRIER tb{};
                                    tb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                                    tb.Transition = {
                                        d3dRes, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                        res.currentLegacyState, D3D12_RESOURCE_STATE_RENDER_TARGET};
                                    mLegacyBarriers.push_back(tb);
                                }
                                mDiscardList.push_back(d3dRes);
                                D3D12_RESOURCE_BARRIER tbUav{};
                                tbUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                                tbUav.Transition = {
                                    d3dRes, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                    D3D12_RESOURCE_STATE_RENDER_TARGET, targetLegacy};
                                mPostDiscardLegacyBarriers.push_back(tbUav);
                            }
                            else
                            {
                                if (res.currentLegacyState != targetLegacy)
                                {
                                    D3D12_RESOURCE_BARRIER tb{};
                                    tb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                                    tb.Transition = {
                                        d3dRes, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                        res.currentLegacyState, targetLegacy};
                                    mLegacyBarriers.push_back(tb);
                                }
                                if (canCallDiscardInLayout(pass.queueKind, res.desc.resourceFlags, acc.access))
                                {
                                    mDiscardList.push_back(d3dRes);
                                }
                            }
                        }

                        res.currentAccess = acc.access;
                        res.currentLayout = targetEb.layout;
                        res.lastSync = targetEb.sync;
                        res.lastAccess = targetEb.access;
                        if (targetEb.access != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                            targetEb.access != D3D12_BARRIER_ACCESS_COMMON)
                        {
                            res.lastSpecificSync = targetEb.sync;
                            res.lastSpecificAccess = targetEb.access;
                        }
                        res.currentLegacyState = targetLegacy;
                        continue;
                    }

                    // Normal barrier emission (skip redundant barriers when read->read in compatible layout/state).
                    const bool prevWrite = isWriteAccess(res.currentAccess);
                    const bool curWrite = isWriteAccess(acc.access);
                    if (cmdList7 != nullptr)
                    {
                        if (res.desc.kind == RgResourceKind::Texture)
                        {
                            const bool uavToUav =
                                (res.currentAccess == RgResourceAccess::UnorderedAccess &&
                                 acc.access == RgResourceAccess::UnorderedAccess);
                            const bool layoutChanged = (res.currentLayout != targetEb.layout);
                            const bool needsSync = prevWrite || curWrite || layoutChanged || uavToUav;
                            if (needsSync &&
                                (layoutChanged || uavToUav ||
                                 (res.lastSync != targetEb.sync && (prevWrite || curWrite))))
                            {
                                D3D12_BARRIER_SYNC syncBefore = res.lastSync;
                                D3D12_BARRIER_ACCESS accessBefore = res.lastAccess;
                                if (res.currentLayout != D3D12_BARRIER_LAYOUT_UNDEFINED &&
                                    syncBefore == D3D12_BARRIER_SYNC_NONE)
                                {
                                    syncBefore = (pass.queueKind == RgQueueKind::Compute)
                                        ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                                        : D3D12_BARRIER_SYNC_ALL;
                                    accessBefore = D3D12_BARRIER_ACCESS_COMMON;
                                }
                                D3D12_TEXTURE_BARRIER tb{};
                                tb.SyncBefore = syncBefore;
                                tb.SyncAfter = targetEb.sync;
                                tb.AccessBefore = accessBefore;
                                tb.AccessAfter = targetEb.access;
                                tb.LayoutBefore = res.currentLayout;
                                tb.LayoutAfter = targetEb.layout;
                                tb.pResource = d3dRes;
                                tb.Subresources = kAllBarrierSubresources;
                                tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                                mTexBarriers.push_back(tb);
                            }
                        }
                        else
                        {
                            const bool uavToUav =
                                (res.currentAccess == RgResourceAccess::UnorderedAccess &&
                                 acc.access == RgResourceAccess::UnorderedAccess);
                            const bool accessChanged = (res.lastAccess != targetEb.access);
                            if (uavToUav || (accessChanged && (prevWrite || curWrite || res.lastAccess != D3D12_BARRIER_ACCESS_NO_ACCESS)))
                            {
                                D3D12_BARRIER_SYNC syncBefore = res.lastSync;
                                D3D12_BARRIER_ACCESS accessBefore = res.lastAccess;
                                if (res.desc.initialAccess != RgResourceAccess::Undefined &&
                                    syncBefore == D3D12_BARRIER_SYNC_NONE)
                                {
                                    syncBefore = (pass.queueKind == RgQueueKind::Compute)
                                        ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                                        : D3D12_BARRIER_SYNC_ALL;
                                    accessBefore = D3D12_BARRIER_ACCESS_COMMON;
                                }
                                D3D12_BUFFER_BARRIER bb{};
                                bb.SyncBefore = syncBefore;
                                bb.SyncAfter = targetEb.sync;
                                bb.AccessBefore = accessBefore;
                                bb.AccessAfter = targetEb.access;
                                bb.pResource = d3dRes;
                                bb.Offset = 0ull;
                                bb.Size = UINT64_MAX;
                                mBufBarriers.push_back(bb);
                            }
                        }
                        res.currentAccess = acc.access;
                        res.currentLayout = targetEb.layout;
                        res.lastSync = targetEb.sync;
                        res.lastAccess = targetEb.access;
                        if (targetEb.access != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                            targetEb.access != D3D12_BARRIER_ACCESS_COMMON)
                        {
                            res.lastSpecificSync = targetEb.sync;
                            res.lastSpecificAccess = targetEb.access;
                        }
                        res.currentLegacyState = targetLegacy;
                    }
                    else
                    {
                        if (res.currentLegacyState != targetLegacy)
                        {
                            D3D12_RESOURCE_BARRIER tb{};
                            tb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                            tb.Transition = {
                                d3dRes, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                                res.currentLegacyState, targetLegacy};
                            mLegacyBarriers.push_back(tb);
                        }
                        else if (res.currentAccess == RgResourceAccess::UnorderedAccess &&
                                 acc.access == RgResourceAccess::UnorderedAccess)
                        {
                            D3D12_RESOURCE_BARRIER ub{};
                            ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                            ub.UAV.pResource = d3dRes;
                            mLegacyBarriers.push_back(ub);
                        }
                        res.currentAccess = acc.access;
                        res.currentLayout = targetEb.layout;
                        res.lastSync = targetEb.sync;
                        res.lastAccess = targetEb.access;
                        res.currentLegacyState = targetLegacy;
                    }
                }

                flushBarriers(cmdList, cmdList7, outBarrierCalls, outTransitionsCount);

                for (ID3D12Resource* discardRes : mDiscardList)
                {
                    cmdList->DiscardResource(discardRes, nullptr);
                }

                if (!mPostDiscardBarriers.empty() && cmdList7 != nullptr)
                {
                    D3D12_BARRIER_GROUP grp{};
                    grp.Type = D3D12_BARRIER_TYPE_TEXTURE;
                    grp.NumBarriers = static_cast<UINT32>(mPostDiscardBarriers.size());
                    grp.pTextureBarriers = mPostDiscardBarriers.data();
                    cmdList7->Barrier(1u, &grp);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) *outTransitionsCount += static_cast<std::uint32_t>(mPostDiscardBarriers.size());
                }
                if (!mPostDiscardLegacyBarriers.empty())
                {
                    cmdList->ResourceBarrier(
                        static_cast<UINT>(mPostDiscardLegacyBarriers.size()),
                        mPostDiscardLegacyBarriers.data());
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) *outTransitionsCount += static_cast<std::uint32_t>(mPostDiscardLegacyBarriers.size());
                }

                if (pass.executeFn)
                {
                    pass.executeFn(pass.userCtx, cmdList);
                }
            }

            // Graph-exit boundary transitions (e.g. back to D3D12_BARRIER_LAYOUT_COMMON / finalAccess).
            mTexBarriers.clear();
            mBufBarriers.clear();
            mGlobalBarriers.clear();
            mLegacyBarriers.clear();
            for (std::uint32_t ri = 0u; ri < numRes; ++ri)
            {
                auto& res = mResources[ri];
                if (!res.touchedInGraph || !res.desc.resource ||
                    res.desc.finalAccess == RgResourceAccess::Undefined)
                {
                    continue;
                }
                const RgQueueKind exitQueue = (res.usedQueueMask == 0x2u) ? RgQueueKind::Compute : RgQueueKind::Direct;
                const RgEnhancedState finEb = toEnhancedState(res.desc.finalAccess, exitQueue);
                const D3D12_RESOURCE_STATES finLegacy = toLegacyState(res.desc.finalAccess, exitQueue);

                if (cmdList7 != nullptr)
                {
                    if (res.desc.kind == RgResourceKind::Texture)
                    {
                        if (res.currentLayout != finEb.layout ||
                            (res.lastSync != D3D12_BARRIER_SYNC_NONE && finEb.layout == D3D12_BARRIER_LAYOUT_COMMON &&
                             isWriteAccess(res.currentAccess)))
                        {
                            D3D12_BARRIER_SYNC syncBefore = res.lastSync;
                            D3D12_BARRIER_ACCESS accessBefore = res.lastAccess;
                            if (res.currentLayout != D3D12_BARRIER_LAYOUT_UNDEFINED &&
                                syncBefore == D3D12_BARRIER_SYNC_NONE)
                            {
                                syncBefore = (exitQueue == RgQueueKind::Compute)
                                    ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                                    : D3D12_BARRIER_SYNC_ALL;
                                accessBefore = D3D12_BARRIER_ACCESS_COMMON;
                            }
                            D3D12_TEXTURE_BARRIER tb{};
                            tb.SyncBefore = syncBefore;
                            tb.SyncAfter = finEb.sync;
                            tb.AccessBefore = accessBefore;
                            tb.AccessAfter = finEb.access;
                            tb.LayoutBefore = res.currentLayout;
                            tb.LayoutAfter = finEb.layout;
                            tb.pResource = res.desc.resource;
                            tb.Subresources = kAllBarrierSubresources;
                            tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                            mTexBarriers.push_back(tb);
                        }
                    }
                    else
                    {
                        if (res.lastAccess != finEb.access && res.lastAccess != D3D12_BARRIER_ACCESS_NO_ACCESS)
                        {
                            D3D12_BARRIER_SYNC syncBefore = res.lastSync;
                            D3D12_BARRIER_ACCESS accessBefore = res.lastAccess;
                            if (res.desc.initialAccess != RgResourceAccess::Undefined &&
                                syncBefore == D3D12_BARRIER_SYNC_NONE)
                            {
                                syncBefore = (exitQueue == RgQueueKind::Compute)
                                    ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                                    : D3D12_BARRIER_SYNC_ALL;
                                accessBefore = D3D12_BARRIER_ACCESS_COMMON;
                            }
                            D3D12_BUFFER_BARRIER bb{};
                            bb.SyncBefore = syncBefore;
                            bb.SyncAfter = finEb.sync;
                            bb.AccessBefore = accessBefore;
                            bb.AccessAfter = finEb.access;
                            bb.pResource = res.desc.resource;
                            bb.Offset = 0ull;
                            bb.Size = UINT64_MAX;
                            mBufBarriers.push_back(bb);
                        }
                    }
                }
                else
                {
                    if (res.currentLegacyState != finLegacy)
                    {
                        D3D12_RESOURCE_BARRIER tb{};
                        tb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                        tb.Transition = {
                            res.desc.resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            res.currentLegacyState, finLegacy};
                        mLegacyBarriers.push_back(tb);
                    }
                }
                res.currentAccess = res.desc.finalAccess;
                res.currentLayout = finEb.layout;
                res.lastSync = finEb.sync;
                res.lastAccess = finEb.access;
                if (finEb.access != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                    finEb.access != D3D12_BARRIER_ACCESS_COMMON)
                {
                    res.lastSpecificSync = finEb.sync;
                    res.lastSpecificAccess = finEb.access;
                }
                res.currentLegacyState = finLegacy;
            }
            flushBarriers(cmdList, cmdList7, outBarrierCalls, outTransitionsCount);
        }

        const std::vector<std::uint32_t>& compiledOrder() const noexcept { return mCompiledOrder; }
        const std::vector<RgDagEdge>& dagEdges() const noexcept { return mDagEdges; }
        const std::vector<ResourceState>& resources() const noexcept { return mResources; }
        const std::vector<PassNode>& passes() const noexcept { return mPasses; }
        const RgTransientPackStats& lastPackStats() const noexcept { return mLastPackStats; }
        bool isCompiled() const noexcept { return mCompiled; }

    private:
        struct ResourceTracker
        {
            static constexpr std::uint32_t kMaxInlineReaders = 8u;
            std::uint32_t lastWriterPass = 0u;
            std::array<std::uint32_t, kMaxInlineReaders> recentReaders{};
            std::uint32_t readerCount = 0u;
            bool hasWriter = false;
            bool hasLastReader = false;
        };

        struct EarlyReadRef
        {
            std::uint32_t resourceId = 0u;
            std::uint32_t passId = 0u;
        };

        static bool canCallDiscardInLayout(
            RgQueueKind queueKind,
            D3D12_RESOURCE_FLAGS flags,
            RgResourceAccess access) noexcept
        {
            if (queueKind == RgQueueKind::Direct)
            {
                if (access == RgResourceAccess::RenderTarget)
                {
                    return (flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0;
                }
                if (access == RgResourceAccess::DepthWrite)
                {
                    return (flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0;
                }
            }
            return (access == RgResourceAccess::UnorderedAccess) &&
                   ((flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0);
        }

        void addDagEdgeUnique(std::uint32_t fromPass, std::uint32_t toPass, std::uint32_t resId) noexcept
        {
            if (fromPass == toPass)
            {
                return;
            }
            for (const auto& e : mDagEdges)
            {
                if (e.fromPass == fromPass && e.toPass == toPass)
                {
                    return;
                }
            }
            mDagEdges.push_back({fromPass, toPass, resId});
        }

        void flushBarriers(
            ID3D12GraphicsCommandList* cmdList,
            ID3D12GraphicsCommandList7* cmdList7,
            std::uint32_t* outBarrierCalls,
            std::uint32_t* outTransitionsCount) noexcept
        {
            if (cmdList7 != nullptr)
            {
                D3D12_BARRIER_GROUP groups[3]{};
                UINT32 groupCount = 0u;
                std::uint32_t total = 0u;
                if (!mGlobalBarriers.empty())
                {
                    groups[groupCount].Type = D3D12_BARRIER_TYPE_GLOBAL;
                    groups[groupCount].NumBarriers = static_cast<UINT32>(mGlobalBarriers.size());
                    groups[groupCount].pGlobalBarriers = mGlobalBarriers.data();
                    total += groups[groupCount].NumBarriers;
                    ++groupCount;
                }
                if (!mTexBarriers.empty())
                {
                    groups[groupCount].Type = D3D12_BARRIER_TYPE_TEXTURE;
                    groups[groupCount].NumBarriers = static_cast<UINT32>(mTexBarriers.size());
                    groups[groupCount].pTextureBarriers = mTexBarriers.data();
                    total += groups[groupCount].NumBarriers;
                    ++groupCount;
                }
                if (!mBufBarriers.empty())
                {
                    groups[groupCount].Type = D3D12_BARRIER_TYPE_BUFFER;
                    groups[groupCount].NumBarriers = static_cast<UINT32>(mBufBarriers.size());
                    groups[groupCount].pBufferBarriers = mBufBarriers.data();
                    total += groups[groupCount].NumBarriers;
                    ++groupCount;
                }
                if (groupCount > 0u)
                {
                    cmdList7->Barrier(groupCount, groups);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) *outTransitionsCount += total;
                }
            }
            else if (!mLegacyBarriers.empty())
            {
                cmdList->ResourceBarrier(
                    static_cast<UINT>(mLegacyBarriers.size()),
                    mLegacyBarriers.data());
                if (outBarrierCalls) ++(*outBarrierCalls);
                if (outTransitionsCount) *outTransitionsCount += static_cast<std::uint32_t>(mLegacyBarriers.size());
            }
        }

        std::vector<ResourceState> mResources;
        std::vector<PassNode> mPasses;
        std::vector<RgPassAccess> mAccesses;
        std::vector<ExplicitDep> mExplicitDeps;
        std::vector<RgDagEdge> mDagEdges;
        std::vector<std::uint32_t> mCompiledOrder;
        std::vector<std::uint32_t> mPassExecPos;
        std::vector<RgTransientAllocRequest> mAllocRequests;
        std::vector<RgTransientPlacement> mPlacements;
        RgTransientPackScratch mPackScratch;
        RgTransientPackStats mLastPackStats{};

        std::vector<std::uint32_t> mInDegree;
        std::vector<std::uint32_t> mReadyQueue;
        std::vector<ResourceTracker> mResTracker;
        std::vector<EarlyReadRef> mEarlyReadPasses;

        std::vector<D3D12_TEXTURE_BARRIER> mTexBarriers;
        std::vector<D3D12_BUFFER_BARRIER> mBufBarriers;
        std::vector<D3D12_GLOBAL_BARRIER> mGlobalBarriers;
        std::vector<D3D12_RESOURCE_BARRIER> mLegacyBarriers;
        std::vector<D3D12_TEXTURE_BARRIER> mPostDiscardBarriers;
        std::vector<D3D12_RESOURCE_BARRIER> mPostDiscardLegacyBarriers;
        std::vector<ID3D12Resource*> mDiscardList;
        bool mCompiled = false;
    };

    enum class RgTransientSlot : std::uint8_t
    {
        GtaoRaw = 0u,
        GtaoOcclusion = 1u,
        WaterExclusion = 2u,
        WboitAccum = 3u,
        WboitReveal = 4u,
        DlssReactiveMask = 5u,
        DxrScratchA = 6u,
        DxrScratchB = 7u,
        PostDofHdr = 8u,
        PostBloomMip0 = 9u,
        PostBloomMip1 = 10u,
        PostBloomMip2 = 11u,
        PostBloomMip3 = 12u,
        PostBloomMip4 = 13u,
        PostAaTemp = 14u,
        SsgiRaw = 15u,
        SsrHalfRes = 16u,
        VolRaysHalfRes = 17u,
        VolFogHalfRes = 18u,
        Count = 19u
    };

    inline constexpr const wchar_t* transientSlotDebugName(RgTransientSlot slot) noexcept
    {
        switch (slot)
        {
            case RgTransientSlot::GtaoRaw: return L"Firedodo_RG_GtaoRaw";
            case RgTransientSlot::GtaoOcclusion: return L"Firedodo_RG_GtaoOcclusion";
            case RgTransientSlot::WaterExclusion: return L"Firedodo_RG_WaterExclusion";
            case RgTransientSlot::WboitAccum: return L"Firedodo_RG_WboitAccum";
            case RgTransientSlot::WboitReveal: return L"Firedodo_RG_WboitReveal";
            case RgTransientSlot::DlssReactiveMask: return L"Firedodo_RG_DlssReactiveMask";
            case RgTransientSlot::DxrScratchA: return L"Firedodo_RG_DxrScratchA";
            case RgTransientSlot::DxrScratchB: return L"Firedodo_RG_DxrScratchB";
            case RgTransientSlot::PostDofHdr: return L"Firedodo_RG_PostDofHdr";
            case RgTransientSlot::PostBloomMip0: return L"Firedodo_RG_PostBloomMip0";
            case RgTransientSlot::PostBloomMip1: return L"Firedodo_RG_PostBloomMip1";
            case RgTransientSlot::PostBloomMip2: return L"Firedodo_RG_PostBloomMip2";
            case RgTransientSlot::PostBloomMip3: return L"Firedodo_RG_PostBloomMip3";
            case RgTransientSlot::PostBloomMip4: return L"Firedodo_RG_PostBloomMip4";
            case RgTransientSlot::PostAaTemp: return L"Firedodo_RG_PostAaTemp";
            case RgTransientSlot::SsgiRaw: return L"Firedodo_RG_SsgiRaw";
            case RgTransientSlot::SsrHalfRes: return L"Firedodo_RG_SsrHalfRes";
            case RgTransientSlot::VolRaysHalfRes: return L"Firedodo_RG_VolRaysHalfRes";
            case RgTransientSlot::VolFogHalfRes: return L"Firedodo_RG_VolFogHalfRes";
            default: return L"Firedodo_RG_TransientSlot";
        }
    }

    using RgDeferReleaseFn = void(*)(void* ctx, IUnknown* obj, std::uint64_t bytes) noexcept;

    /**
     * Pooled placed-heap manager for strictly within-frame transient RT/UAV textures.
     * Supports dynamic lazy resizing with fence-deferred retirement and clean fallback
     * to CreateCommittedResource when RenderD3D12TransientAliasing == 0.
     */
    class FiredodoTransientHeapPool
    {
    public:
        struct SlotRequest
        {
            RgTransientSlot slot = RgTransientSlot::GtaoRaw;
            D3D12_RESOURCE_DESC desc{};
            D3D12_CLEAR_VALUE clearValue{};
            bool hasClearValue = false;
            std::uint32_t firstUsePass = 0u;
            std::uint32_t lastUsePass = 0u;
            RgQueueKind queueKind = RgQueueKind::Direct;
        };

        struct SlotEntry
        {
            ID3D12Resource* resource = nullptr;
            ID3D12Heap* ownerHeap = nullptr;
            std::uint64_t heapOffset = 0u;
            std::uint64_t allocBytes = 0u;
            std::uint64_t allocAlignment = 65536u;
            std::uint32_t width = 0u;
            std::uint32_t height = 0u;
            DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
            D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
            D3D12_RESOURCE_STATES legacyState = D3D12_RESOURCE_STATE_COMMON;
            D3D12_BARRIER_LAYOUT barrierLayout = D3D12_BARRIER_LAYOUT_COMMON;
            D3D12_BARRIER_SYNC lastSync = D3D12_BARRIER_SYNC_NONE;
            D3D12_BARRIER_ACCESS lastAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            D3D12_BARRIER_SYNC pendingSync = D3D12_BARRIER_SYNC_NONE;
            D3D12_BARRIER_ACCESS pendingAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            RgQueueKind queueKind = RgQueueKind::Direct;
            std::uint32_t firstUsePass = 0u;
            std::uint32_t lastUsePass = 0u;
            std::uint32_t activationSeq = 0u;
            std::uint32_t prevAliasedSlot = (std::numeric_limits<std::uint32_t>::max)();
            std::uint64_t generation = 0u; // Round 42 (A1): monotonic per-allocation generation
            bool placedInHeap = false;
            bool activeThisFrame = false;
            bool activatedThisFrame = false;
        };

        void planFrame(
            ID3D12Device* dev,
            const SlotRequest* requests,
            std::size_t requestCount,
            bool enableAliasing,
            RgDeferReleaseFn deferFn,
            void* deferCtx) noexcept
        {
            for (auto& s : mSlots)
            {
                s.activeThisFrame = false;
                s.activatedThisFrame = false;
                s.firstUsePass = 0u;
                s.lastUsePass = 0u;
                s.activationSeq = 0u;
                s.lastSync = D3D12_BARRIER_SYNC_NONE;
                s.lastAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
                s.pendingSync = D3D12_BARRIER_SYNC_NONE;
                s.pendingAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
                s.prevAliasedSlot = (std::numeric_limits<std::uint32_t>::max)();
            }
            mActivationCounter = 0u;
            mLastPackStats = {};
            if (!dev || !requests || requestCount == 0u)
            {
                return;
            }
            if (mDevice && mDevice != dev)
            {
                releaseAll(nullptr, nullptr);
            }
            mDevice = dev;

            mAllocReqs.clear();
            mReqMap.clear();
            bool anyRtDs = false;
            bool anyNonRtDs = false;
            for (std::size_t i = 0u; i < requestCount; ++i)
            {
                const auto& r = requests[i];
                if (r.desc.Width == 0u || r.desc.Height == 0u || r.desc.Format == DXGI_FORMAT_UNKNOWN)
                {
                    continue;
                }
                const D3D12_RESOURCE_ALLOCATION_INFO info = dev->GetResourceAllocationInfo(0u, 1u, &r.desc);
                if (info.SizeInBytes == 0u || info.SizeInBytes == UINT64_MAX)
                {
                    continue;
                }
                const bool isRtDs =
                    ((r.desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0);
                if (isRtDs) anyRtDs = true;
                else anyNonRtDs = true;

                RgTransientAllocRequest ar{};
                ar.resourceIndex = static_cast<std::uint32_t>(r.slot);
                ar.sizeBytes = info.SizeInBytes;
                ar.alignment = (info.Alignment > 1u) ? info.Alignment : 65536u;
                ar.firstUsePass = r.firstUsePass;
                ar.lastUsePass = r.lastUsePass;
                ar.queueKind = r.queueKind;
                ar.aliasEligible = true;
                mAllocReqs.push_back(ar);
                mReqMap.push_back(static_cast<std::uint32_t>(i));
            }

            if (mAllocReqs.empty())
            {
                return;
            }

            mLastPackStats = packTransientIntervals(
                mAllocReqs.data(),
                mAllocReqs.size(),
                enableAliasing,
                mPlacements,
                mPackScratch);

            if (!enableAliasing)
            {
                if (mHeap)
                {
                    retireAllSlots(deferFn, deferCtx);
                    retireObj(mHeap, mHeapCapacityBytes, deferFn, deferCtx);
                    mHeap = nullptr;
                    mHeapCapacityBytes = 0u;
                    mHeapFlags = D3D12_HEAP_FLAG_NONE;
                }
                for (std::size_t pi = 0u; pi < mPlacements.size(); ++pi)
                {
                    const auto& req = requests[mReqMap[pi]];
                    const auto& pl = mPlacements[pi];
                    ensureCommittedSlot(dev, req, pl.sizeBytes, deferFn, deferCtx);
                }
                return;
            }

            D3D12_HEAP_FLAGS wantHeapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES;
            if (!anyRtDs)
            {
                wantHeapFlags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
            }
            else if (anyNonRtDs)
            {
                wantHeapFlags = D3D12_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES;
            }

            const std::uint64_t requiredBytes = alignUpU64(mLastPackStats.aliasedHeapBytes, 65536u);
            if (!mHeap || requiredBytes > mHeapCapacityBytes || mHeapFlags != wantHeapFlags)
            {
                retireAllSlots(deferFn, deferCtx);
                if (mHeap)
                {
                    retireObj(mHeap, mHeapCapacityBytes, deferFn, deferCtx);
                    mHeap = nullptr;
                    mHeapCapacityBytes = 0u;
                    mHeapFlags = D3D12_HEAP_FLAG_NONE;
                }
                const std::uint64_t allocHeapBytes = alignUpU64(requiredBytes + (requiredBytes >> 2u), 65536u);
                D3D12_HEAP_DESC hd{};
                hd.SizeInBytes = allocHeapBytes;
                hd.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
                hd.Properties.CreationNodeMask = 1u;
                hd.Properties.VisibleNodeMask = 1u;
                hd.Alignment = D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT;
                hd.Flags = wantHeapFlags;

                if (FAILED(dev->CreateHeap(&hd, __uuidof(ID3D12Heap), reinterpret_cast<void**>(&mHeap))) || !mHeap)
                {
                    mHeap = nullptr;
                    mHeapCapacityBytes = 0u;
                    mHeapFlags = D3D12_HEAP_FLAG_NONE;
                    for (std::size_t pi = 0u; pi < mPlacements.size(); ++pi)
                    {
                        ensureCommittedSlot(dev, requests[mReqMap[pi]], mPlacements[pi].sizeBytes, deferFn, deferCtx);
                    }
                    return;
                }
                (void)mHeap->SetName(L"Firedodo_RG_TransientAliasHeap");
                {
                    ID3D12Device1* dev1 = nullptr;
                    if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
                    {
                        const D3D12_RESIDENCY_PRIORITY prio = D3D12_RESIDENCY_PRIORITY_MAXIMUM;
                        ID3D12Pageable* objs[1] = {mHeap};
                        (void)dev1->SetResidencyPriority(1u, objs, &prio);
                        dev1->Release();
                    }
                }
                mHeapCapacityBytes = allocHeapBytes;
                mHeapFlags = wantHeapFlags;
            }

            for (std::size_t pi = 0u; pi < mPlacements.size(); ++pi)
            {
                const auto& req = requests[mReqMap[pi]];
                const auto& pl = mPlacements[pi];
                ensurePlacedSlot(
                    dev,
                    req,
                    pl.offsetBytes,
                    pl.sizeBytes,
                    mAllocReqs[pi].alignment,
                    pl.prevAliasedResourceIndex,
                    deferFn,
                    deferCtx);
            }
        }

        ID3D12Resource* ensureDynamicSlot(
            ID3D12Device* dev,
            RgTransientSlot slot,
            const D3D12_RESOURCE_DESC& desc,
            const D3D12_CLEAR_VALUE* clearVal,
            bool enableAliasing,
            RgDeferReleaseFn deferFn,
            void* deferCtx) noexcept
        {
            if (!dev || desc.Width == 0u || desc.Height == 0u || desc.Format == DXGI_FORMAT_UNKNOWN)
            {
                return nullptr;
            }
            const std::size_t idx = static_cast<std::size_t>(slot);
            if (idx >= mSlots.size())
            {
                return nullptr;
            }
            auto& entry = mSlots[idx];
            const bool canUsePlacedThisFrame =
                enableAliasing && mHeap != nullptr && entry.activeThisFrame && entry.ownerHeap == mHeap;
            if (entry.resource &&
                entry.width == static_cast<std::uint32_t>(desc.Width) &&
                entry.height == desc.Height &&
                entry.format == desc.Format &&
                entry.flags == desc.Flags &&
                entry.placedInHeap == canUsePlacedThisFrame)
            {
                return entry.resource;
            }

            const D3D12_RESOURCE_ALLOCATION_INFO info = dev->GetResourceAllocationInfo(0u, 1u, &desc);
            SlotRequest req{};
            req.slot = slot;
            req.desc = desc;
            req.queueKind = entry.queueKind;
            const bool descSupportsClear =
                ((desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0);
            if (clearVal && descSupportsClear)
            {
                req.clearValue = *clearVal;
                req.hasClearValue = true;
            }
            // Only reuse placed heap offset if planFrame reserved a lifetime interval for this slot this frame.
            if (canUsePlacedThisFrame &&
                entry.placedInHeap &&
                info.SizeInBytes <= entry.allocBytes &&
                (entry.heapOffset % ((info.Alignment > 1u) ? info.Alignment : 65536u)) == 0u)
            {
                ensurePlacedSlot(
                    dev,
                    req,
                    entry.heapOffset,
                    info.SizeInBytes,
                    (info.Alignment > 1u) ? info.Alignment : 65536u,
                    entry.prevAliasedSlot,
                    deferFn,
                    deferCtx);
                return entry.resource;
            }

            ensureCommittedSlot(dev, req, info.SizeInBytes, deferFn, deferCtx);
            return entry.resource;
        }

        ID3D12Resource* getResource(RgTransientSlot slot) const noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            return (idx < mSlots.size()) ? mSlots[idx].resource : nullptr;
        }

        // Round 42 (A1): generation-checked slot resolution prevents dangling cached raw pointers
        // (even if a subsequent allocation happens to reuse the same address).
        std::uint64_t getResourceGeneration(RgTransientSlot slot) const noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            return (idx < mSlots.size() && mSlots[idx].resource != nullptr) ? mSlots[idx].generation : 0u;
        }

        ID3D12Resource* resolveResourceIfGeneration(RgTransientSlot slot, std::uint64_t expectedGen) const noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            if (expectedGen == 0u || idx >= mSlots.size()) return nullptr;
            const auto& entry = mSlots[idx];
            return (entry.resource != nullptr && entry.generation == expectedGen) ? entry.resource : nullptr;
        }

        bool isSlotAliased(RgTransientSlot slot) const noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            return (idx < mSlots.size()) && mSlots[idx].placedInHeap;
        }

        SlotEntry& slotEntry(RgTransientSlot slot) noexcept
        {
            return mSlots[static_cast<std::size_t>(slot)];
        }

        const SlotEntry& slotEntry(RgTransientSlot slot) const noexcept
        {
            return mSlots[static_cast<std::size_t>(slot)];
        }

        /**
         * Activates a transient slot on a command list for write, handling aliasing barriers,
         * Enhanced Barrier UNDEFINED->target DISCARD, and mandatory DiscardResource() before write.
         */
        void activateForPass(
            ID3D12GraphicsCommandList* cmdList,
            RgTransientSlot slot,
            RgResourceAccess targetAccess,
            RgQueueKind queueKind,
            bool enhancedBarriersActive,
            std::uint32_t* outBarrierCalls = nullptr,
            std::uint32_t* outTransitionsCount = nullptr) noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            if (!cmdList || idx >= mSlots.size())
            {
                return;
            }
            std::lock_guard<std::mutex> poolLock(mActivateMutex);
            auto& cur = mSlots[idx];
            if (!cur.resource)
            {
                return;
            }

            ID3D12GraphicsCommandList7* cmdList7 = nullptr;
            if (enhancedBarriersActive)
            {
                (void)cmdList->QueryInterface(__uuidof(ID3D12GraphicsCommandList7), reinterpret_cast<void**>(&cmdList7));
            }
            struct Cl7Guard
            {
                ID3D12GraphicsCommandList7* p = nullptr;
                ~Cl7Guard() noexcept { if (p) { p->Release(); p = nullptr; } }
            } cl7Guard{cmdList7};

            const RgEnhancedState targetEb = toEnhancedState(targetAccess, queueKind);
            const D3D12_RESOURCE_STATES targetLegacy = toLegacyState(targetAccess, queueKind);
            const bool isFirstAliasActivation = cur.placedInHeap && !cur.activatedThisFrame;
            cur.activatedThisFrame = true;
            cur.queueKind = queueKind;
            cur.activationSeq = ++mActivationCounter;

            ID3D12Resource* prevRes = nullptr;
            D3D12_BARRIER_SYNC prevSync = D3D12_BARRIER_SYNC_NONE;
            D3D12_BARRIER_ACCESS prevAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            if (isFirstAliasActivation)
            {
                std::uint32_t bestSeq = 0u;
                const std::uint64_t curBegin = cur.heapOffset;
                const std::uint64_t curEnd = cur.heapOffset + cur.allocBytes;
                for (std::size_t si = 0u; si < mSlots.size(); ++si)
                {
                    if (si == idx)
                    {
                        continue;
                    }
                    const auto& other = mSlots[si];
                    if (!other.placedInHeap || !other.activatedThisFrame || !other.resource ||
                        other.ownerHeap != cur.ownerHeap || other.queueKind != queueKind)
                    {
                        continue;
                    }
                    if (other.lastUsePass >= cur.firstUsePass)
                    {
                        continue;
                    }
                    const std::uint64_t oBegin = other.heapOffset;
                    const std::uint64_t oEnd = other.heapOffset + other.allocBytes;
                    if (oBegin < curEnd && curBegin < oEnd && other.activationSeq > bestSeq)
                    {
                        bestSeq = other.activationSeq;
                        prevRes = other.resource;
                        const bool hasSpecificLast =
                            (other.lastSync != D3D12_BARRIER_SYNC_NONE &&
                             other.lastAccess != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                             other.lastAccess != D3D12_BARRIER_ACCESS_COMMON);
                        prevSync = hasSpecificLast ? other.lastSync : other.pendingSync;
                        prevAccess = hasSpecificLast ? other.lastAccess : other.pendingAccess;
                    }
                }
            }

            const bool needDirectRtHop =
                isFirstAliasActivation &&
                (queueKind == RgQueueKind::Direct) &&
                (targetAccess == RgResourceAccess::UnorderedAccess) &&
                ((cur.flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0);

            if (cmdList7 != nullptr)
            {
                if (isFirstAliasActivation)
                {
                    D3D12_GLOBAL_BARRIER gb{};
                    bool emitGb = false;
                    if (prevRes != nullptr &&
                        prevSync != D3D12_BARRIER_SYNC_NONE &&
                        prevAccess != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                        prevAccess != D3D12_BARRIER_ACCESS_COMMON)
                    {
                        gb.SyncBefore = prevSync;
                        gb.SyncAfter = needDirectRtHop ? D3D12_BARRIER_SYNC_RENDER_TARGET : targetEb.sync;
                        gb.AccessBefore = prevAccess;
                        gb.AccessAfter = needDirectRtHop ? D3D12_BARRIER_ACCESS_RENDER_TARGET : targetEb.access;
                        emitGb = (gb.SyncAfter != D3D12_BARRIER_SYNC_NONE &&
                                  gb.AccessAfter != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                                  gb.AccessAfter != D3D12_BARRIER_ACCESS_COMMON);
                    }
                    else if (cur.prevAliasedSlot < mSlots.size())
                    {
                        // Earlier pass sharing this placed-heap offset may still be recording on a parallel
                        // worker command list (e.g. GtaoRaw in PrepassPart1AndHiZ vs WboitAccum/WaterExclusion
                        // in WaterAndAlpha). Emit a conservative global barrier in GPU execution order with
                        // strictly compatible SyncBefore/AccessBefore bits (D3D12 Enhanced Barriers id=1331).
                        gb.SyncBefore = (queueKind == RgQueueKind::Compute)
                            ? D3D12_BARRIER_SYNC_COMPUTE_SHADING
                            : (D3D12_BARRIER_SYNC_ALL_SHADING | D3D12_BARRIER_SYNC_RENDER_TARGET);
                        gb.SyncAfter = needDirectRtHop ? D3D12_BARRIER_SYNC_RENDER_TARGET : targetEb.sync;
                        gb.AccessBefore = (queueKind == RgQueueKind::Compute)
                            ? (D3D12_BARRIER_ACCESS_UNORDERED_ACCESS | D3D12_BARRIER_ACCESS_SHADER_RESOURCE)
                            : (D3D12_BARRIER_ACCESS_RENDER_TARGET | D3D12_BARRIER_ACCESS_SHADER_RESOURCE |
                               D3D12_BARRIER_ACCESS_UNORDERED_ACCESS);
                        gb.AccessAfter = needDirectRtHop ? D3D12_BARRIER_ACCESS_RENDER_TARGET : targetEb.access;
                        emitGb = (gb.SyncAfter != D3D12_BARRIER_SYNC_NONE &&
                                  gb.AccessAfter != D3D12_BARRIER_ACCESS_NO_ACCESS &&
                                  gb.AccessAfter != D3D12_BARRIER_ACCESS_COMMON);
                    }

                    D3D12_TEXTURE_BARRIER tb{};
                    tb.SyncBefore = D3D12_BARRIER_SYNC_NONE;
                    tb.SyncAfter = needDirectRtHop ? D3D12_BARRIER_SYNC_RENDER_TARGET : targetEb.sync;
                    tb.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
                    tb.AccessAfter = needDirectRtHop ? D3D12_BARRIER_ACCESS_RENDER_TARGET : targetEb.access;
                    tb.LayoutBefore = D3D12_BARRIER_LAYOUT_UNDEFINED;
                    tb.LayoutAfter = needDirectRtHop ? D3D12_BARRIER_LAYOUT_RENDER_TARGET : targetEb.layout;
                    tb.pResource = cur.resource;
                    tb.Subresources = kAllBarrierSubresources;
                    tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;

                    D3D12_BARRIER_GROUP grps[2]{};
                    UINT32 grpN = 0u;
                    if (emitGb)
                    {
                        grps[grpN].Type = D3D12_BARRIER_TYPE_GLOBAL;
                        grps[grpN].NumBarriers = 1u;
                        grps[grpN].pGlobalBarriers = &gb;
                        ++grpN;
                    }
                    grps[grpN].Type = D3D12_BARRIER_TYPE_TEXTURE;
                    grps[grpN].NumBarriers = 1u;
                    grps[grpN].pTextureBarriers = &tb;
                    ++grpN;
                    cmdList7->Barrier(grpN, grps);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) *outTransitionsCount += grpN;

                    if (needDirectRtHop ||
                        (queueKind == RgQueueKind::Direct && targetAccess == RgResourceAccess::RenderTarget &&
                         (cur.flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0) ||
                        (!needDirectRtHop && targetAccess == RgResourceAccess::UnorderedAccess &&
                         (cur.flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0))
                    {
                        cmdList->DiscardResource(cur.resource, nullptr);
                    }

                    if (needDirectRtHop)
                    {
                        D3D12_TEXTURE_BARRIER tb2{};
                        tb2.SyncBefore = D3D12_BARRIER_SYNC_RENDER_TARGET;
                        tb2.SyncAfter = targetEb.sync;
                        tb2.AccessBefore = D3D12_BARRIER_ACCESS_RENDER_TARGET;
                        tb2.AccessAfter = targetEb.access;
                        tb2.LayoutBefore = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
                        tb2.LayoutAfter = targetEb.layout;
                        tb2.pResource = cur.resource;
                        tb2.Subresources = kAllBarrierSubresources;
                        tb2.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                        D3D12_BARRIER_GROUP grp2{};
                        grp2.Type = D3D12_BARRIER_TYPE_TEXTURE;
                        grp2.NumBarriers = 1u;
                        grp2.pTextureBarriers = &tb2;
                        cmdList7->Barrier(1u, &grp2);
                        if (outBarrierCalls) ++(*outBarrierCalls);
                        if (outTransitionsCount) ++(*outTransitionsCount);
                    }
                }
                else if (cur.barrierLayout != targetEb.layout)
                {
                    D3D12_BARRIER_SYNC syncBefore =
                        (cur.lastSync != D3D12_BARRIER_SYNC_NONE) ? cur.lastSync : cur.pendingSync;
                    D3D12_BARRIER_ACCESS accessBefore =
                        (syncBefore != D3D12_BARRIER_SYNC_NONE)
                            ? ((cur.lastAccess != D3D12_BARRIER_ACCESS_NO_ACCESS) ? cur.lastAccess : cur.pendingAccess)
                            : D3D12_BARRIER_ACCESS_NO_ACCESS;
                    if (cur.barrierLayout != D3D12_BARRIER_LAYOUT_UNDEFINED &&
                        syncBefore == D3D12_BARRIER_SYNC_NONE)
                    {
                        syncBefore = (queueKind == RgQueueKind::Compute)
                            ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                            : D3D12_BARRIER_SYNC_ALL;
                        accessBefore = D3D12_BARRIER_ACCESS_COMMON;
                    }

                    D3D12_TEXTURE_BARRIER tb{};
                    tb.SyncBefore = syncBefore;
                    tb.SyncAfter = targetEb.sync;
                    tb.AccessBefore = accessBefore;
                    tb.AccessAfter = targetEb.access;
                    tb.LayoutBefore = cur.barrierLayout;
                    tb.LayoutAfter = targetEb.layout;
                    tb.pResource = cur.resource;
                    tb.Subresources = kAllBarrierSubresources;
                    tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                    D3D12_BARRIER_GROUP grp{};
                    grp.Type = D3D12_BARRIER_TYPE_TEXTURE;
                    grp.NumBarriers = 1u;
                    grp.pTextureBarriers = &tb;
                    cmdList7->Barrier(1u, &grp);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) ++(*outTransitionsCount);
                }
                cur.lastSync = targetEb.sync;
                cur.lastAccess = targetEb.access;
                if (targetEb.sync != D3D12_BARRIER_SYNC_NONE &&
                    targetEb.access != D3D12_BARRIER_ACCESS_COMMON &&
                    targetEb.access != D3D12_BARRIER_ACCESS_NO_ACCESS)
                {
                    cur.pendingSync = targetEb.sync;
                    cur.pendingAccess = targetEb.access;
                }
            }
            else
            {
                D3D12_RESOURCE_BARRIER bars[2]{};
                UINT barN = 0u;
                if (isFirstAliasActivation)
                {
                    bars[barN].Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
                    bars[barN].Aliasing.pResourceBefore = prevRes;
                    bars[barN].Aliasing.pResourceAfter = cur.resource;
                    ++barN;
                }
                const D3D12_RESOURCE_STATES firstState = needDirectRtHop
                    ? D3D12_RESOURCE_STATE_RENDER_TARGET
                    : targetLegacy;
                if (cur.legacyState != firstState)
                {
                    bars[barN].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    bars[barN].Transition = {
                        cur.resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        cur.legacyState, firstState};
                    ++barN;
                }
                if (barN > 0u)
                {
                    cmdList->ResourceBarrier(barN, bars);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) *outTransitionsCount += barN;
                }
                if (isFirstAliasActivation &&
                    (needDirectRtHop ||
                     (queueKind == RgQueueKind::Direct && targetAccess == RgResourceAccess::RenderTarget &&
                      (cur.flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0) ||
                     (!needDirectRtHop && targetAccess == RgResourceAccess::UnorderedAccess &&
                      (cur.flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0)))
                {
                    cmdList->DiscardResource(cur.resource, nullptr);
                }
                if (needDirectRtHop && firstState != targetLegacy)
                {
                    D3D12_RESOURCE_BARRIER tb2{};
                    tb2.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                    tb2.Transition = {
                        cur.resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                        firstState, targetLegacy};
                    cmdList->ResourceBarrier(1u, &tb2);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) ++(*outTransitionsCount);
                }
            }

            cur.barrierLayout = targetEb.layout;
            cur.legacyState = targetLegacy;
        }

        void transitionSlot(
            ID3D12GraphicsCommandList* cmdList,
            RgTransientSlot slot,
            RgResourceAccess targetAccess,
            RgQueueKind queueKind,
            bool enhancedBarriersActive,
            std::uint32_t* outBarrierCalls = nullptr,
            std::uint32_t* outTransitionsCount = nullptr) noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            if (!cmdList || idx >= mSlots.size())
            {
                return;
            }
            std::lock_guard<std::mutex> poolLock(mActivateMutex);
            auto& cur = mSlots[idx];
            if (!cur.resource)
            {
                return;
            }
            const RgEnhancedState targetEb = toEnhancedState(targetAccess, queueKind);
            const D3D12_RESOURCE_STATES targetLegacy = toLegacyState(targetAccess, queueKind);

            ID3D12GraphicsCommandList7* cmdList7 = nullptr;
            if (enhancedBarriersActive)
            {
                (void)cmdList->QueryInterface(__uuidof(ID3D12GraphicsCommandList7), reinterpret_cast<void**>(&cmdList7));
            }
            struct Cl7Guard
            {
                ID3D12GraphicsCommandList7* p = nullptr;
                ~Cl7Guard() noexcept { if (p) { p->Release(); p = nullptr; } }
            } cl7Guard{cmdList7};

            if (cmdList7 != nullptr)
            {
                if (cur.barrierLayout != targetEb.layout)
                {
                    D3D12_BARRIER_SYNC syncBefore =
                        (cur.lastSync != D3D12_BARRIER_SYNC_NONE) ? cur.lastSync : cur.pendingSync;
                    D3D12_BARRIER_ACCESS accessBefore =
                        (syncBefore != D3D12_BARRIER_SYNC_NONE)
                            ? ((cur.lastAccess != D3D12_BARRIER_ACCESS_NO_ACCESS) ? cur.lastAccess : cur.pendingAccess)
                            : D3D12_BARRIER_ACCESS_NO_ACCESS;
                    if (cur.barrierLayout != D3D12_BARRIER_LAYOUT_UNDEFINED &&
                        syncBefore == D3D12_BARRIER_SYNC_NONE)
                    {
                        syncBefore = (queueKind == RgQueueKind::Compute)
                            ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                            : D3D12_BARRIER_SYNC_ALL;
                        accessBefore = D3D12_BARRIER_ACCESS_COMMON;
                    }

                    D3D12_TEXTURE_BARRIER tb{};
                    tb.SyncBefore = syncBefore;
                    tb.SyncAfter = targetEb.sync;
                    tb.AccessBefore = accessBefore;
                    tb.AccessAfter = targetEb.access;
                    tb.LayoutBefore = cur.barrierLayout;
                    tb.LayoutAfter = targetEb.layout;
                    tb.pResource = cur.resource;
                    tb.Subresources = kAllBarrierSubresources;
                    tb.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                    D3D12_BARRIER_GROUP grp{};
                    grp.Type = D3D12_BARRIER_TYPE_TEXTURE;
                    grp.NumBarriers = 1u;
                    grp.pTextureBarriers = &tb;
                    cmdList7->Barrier(1u, &grp);
                    if (outBarrierCalls) ++(*outBarrierCalls);
                    if (outTransitionsCount) ++(*outTransitionsCount);

                    if (targetAccess == RgResourceAccess::Common || targetEb.sync == D3D12_BARRIER_SYNC_NONE)
                    {
                        cur.pendingSync = (syncBefore != D3D12_BARRIER_SYNC_NONE)
                            ? syncBefore
                            : ((queueKind == RgQueueKind::Compute)
                                ? (D3D12_BARRIER_SYNC_COMPUTE_SHADING | D3D12_BARRIER_SYNC_COPY)
                                : D3D12_BARRIER_SYNC_ALL);
                        cur.pendingAccess =
                            (accessBefore == D3D12_BARRIER_ACCESS_RENDER_TARGET ||
                             accessBefore == D3D12_BARRIER_ACCESS_DEPTH_STENCIL_WRITE ||
                             accessBefore == D3D12_BARRIER_ACCESS_NO_ACCESS ||
                             accessBefore == D3D12_BARRIER_ACCESS_COMMON)
                                ? D3D12_BARRIER_ACCESS_SHADER_RESOURCE
                                : accessBefore;
                        cur.lastSync = targetEb.sync;
                        cur.lastAccess = targetEb.access;
                    }
                    else
                    {
                        cur.lastSync = targetEb.sync;
                        cur.lastAccess = targetEb.access;
                        cur.pendingSync = targetEb.sync;
                        cur.pendingAccess = targetEb.access;
                    }
                }
            }
            else if (cur.legacyState != targetLegacy)
            {
                D3D12_RESOURCE_BARRIER tb{};
                tb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                tb.Transition = {
                    cur.resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                    cur.legacyState, targetLegacy};
                cmdList->ResourceBarrier(1u, &tb);
                if (outBarrierCalls) ++(*outBarrierCalls);
                if (outTransitionsCount) ++(*outTransitionsCount);
            }

            cur.barrierLayout = targetEb.layout;
            cur.legacyState = targetLegacy;
        }

        void retireSlot(RgTransientSlot slot, RgDeferReleaseFn deferFn, void* deferCtx) noexcept
        {
            const std::size_t idx = static_cast<std::size_t>(slot);
            if (idx >= mSlots.size())
            {
                return;
            }
            auto& entry = mSlots[idx];
            if (entry.resource)
            {
                retireObj(entry.resource, entry.allocBytes, deferFn, deferCtx);
                entry = {};
            }
        }

        void releaseAll(RgDeferReleaseFn deferFn, void* deferCtx) noexcept
        {
            retireAllSlots(deferFn, deferCtx);
            if (mHeap)
            {
                retireObj(mHeap, mHeapCapacityBytes, deferFn, deferCtx);
                mHeap = nullptr;
            }
            mHeapCapacityBytes = 0u;
            mHeapFlags = D3D12_HEAP_FLAG_NONE;
            mActivationCounter = 0u;
            mLastPackStats = {};
            mDevice = nullptr;
        }

        const RgTransientPackStats& lastPackStats() const noexcept { return mLastPackStats; }

        void collectResidentPageables(std::vector<ID3D12Pageable*>& out) const noexcept
        {
            if (mHeap != nullptr)
            {
                out.push_back(mHeap);
            }
            for (const auto& entry : mSlots)
            {
                if (entry.resource != nullptr && !entry.placedInHeap)
                {
                    out.push_back(entry.resource);
                }
            }
        }
        std::uint64_t heapCapacityBytes() const noexcept { return mHeapCapacityBytes; }
        std::uint64_t totalAllocatedBytes() const noexcept
        {
            std::uint64_t total = mHeapCapacityBytes;
            for (const auto& entry : mSlots)
            {
                if (entry.resource && !entry.placedInHeap)
                {
                    total += entry.allocBytes;
                }
            }
            return total;
        }

    private:
        static void retireObj(
            IUnknown* obj,
            std::uint64_t bytes,
            RgDeferReleaseFn deferFn,
            void* deferCtx) noexcept
        {
            if (!obj)
            {
                return;
            }
            if (deferFn)
            {
                deferFn(deferCtx, obj, bytes);
            }
            else
            {
                obj->Release();
            }
        }

        void retireAllSlots(RgDeferReleaseFn deferFn, void* deferCtx) noexcept
        {
            for (auto& entry : mSlots)
            {
                if (entry.resource)
                {
                    retireObj(entry.resource, entry.allocBytes, deferFn, deferCtx);
                    entry = {};
                }
            }
        }

        void ensureCommittedSlot(
            ID3D12Device* dev,
            const SlotRequest& req,
            std::uint64_t allocBytes,
            RgDeferReleaseFn deferFn,
            void* deferCtx) noexcept
        {
            auto& entry = mSlots[static_cast<std::size_t>(req.slot)];
            if (entry.resource &&
                !entry.placedInHeap &&
                entry.width == static_cast<std::uint32_t>(req.desc.Width) &&
                entry.height == req.desc.Height &&
                entry.format == req.desc.Format &&
                entry.flags == req.desc.Flags)
            {
                entry.queueKind = req.queueKind;
                entry.firstUsePass = req.firstUsePass;
                entry.lastUsePass = req.lastUsePass;
                entry.activeThisFrame = true;
                return;
            }

            if (entry.resource)
            {
                retireObj(entry.resource, entry.allocBytes, deferFn, deferCtx);
                entry = {};
            }

            D3D12_HEAP_PROPERTIES defaultHeap{};
            defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
            defaultHeap.CreationNodeMask = 1u;
            defaultHeap.VisibleNodeMask = 1u;

            ID3D12Resource* newRes = nullptr;
            if (FAILED(dev->CreateCommittedResource(
                    &defaultHeap,
                    D3D12_HEAP_FLAG_NONE,
                    &req.desc,
                    D3D12_RESOURCE_STATE_COMMON,
                    req.hasClearValue ? &req.clearValue : nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&newRes))) ||
                !newRes)
            {
                return;
            }
            (void)newRes->SetName(transientSlotDebugName(req.slot));
            {
                ID3D12Device1* dev1 = nullptr;
                if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D12Device1), reinterpret_cast<void**>(&dev1))) && dev1)
                {
                    const D3D12_RESIDENCY_PRIORITY prio = D3D12_RESIDENCY_PRIORITY_MAXIMUM;
                    ID3D12Pageable* objs[1] = {newRes};
                    (void)dev1->SetResidencyPriority(1u, objs, &prio);
                    dev1->Release();
                }
            }

            entry.resource = newRes;
            entry.ownerHeap = nullptr;
            entry.heapOffset = 0u;
            entry.allocBytes = allocBytes;
            entry.allocAlignment = 65536u;
            entry.width = static_cast<std::uint32_t>(req.desc.Width);
            entry.height = req.desc.Height;
            entry.format = req.desc.Format;
            entry.flags = req.desc.Flags;
            entry.legacyState = D3D12_RESOURCE_STATE_COMMON;
            entry.barrierLayout = D3D12_BARRIER_LAYOUT_COMMON;
            entry.lastSync = D3D12_BARRIER_SYNC_NONE;
            entry.lastAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            entry.pendingSync = D3D12_BARRIER_SYNC_NONE;
            entry.pendingAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            entry.queueKind = req.queueKind;
            entry.firstUsePass = req.firstUsePass;
            entry.lastUsePass = req.lastUsePass;
            entry.activationSeq = 0u;
            entry.prevAliasedSlot = (std::numeric_limits<std::uint32_t>::max)();
            entry.generation = mNextGeneration++;
            entry.placedInHeap = false;
            entry.activeThisFrame = true;
        }

        void ensurePlacedSlot(
            ID3D12Device* dev,
            const SlotRequest& req,
            std::uint64_t heapOffset,
            std::uint64_t allocBytes,
            std::uint64_t align,
            std::uint32_t prevSlot,
            RgDeferReleaseFn deferFn,
            void* deferCtx) noexcept
        {
            auto& entry = mSlots[static_cast<std::size_t>(req.slot)];
            if (entry.resource &&
                entry.placedInHeap &&
                entry.ownerHeap == mHeap &&
                entry.heapOffset == heapOffset &&
                entry.width == static_cast<std::uint32_t>(req.desc.Width) &&
                entry.height == req.desc.Height &&
                entry.format == req.desc.Format &&
                entry.flags == req.desc.Flags)
            {
                entry.queueKind = req.queueKind;
                entry.firstUsePass = req.firstUsePass;
                entry.lastUsePass = req.lastUsePass;
                entry.prevAliasedSlot = prevSlot;
                entry.activeThisFrame = true;
                return;
            }

            if (entry.resource)
            {
                retireObj(entry.resource, entry.allocBytes, deferFn, deferCtx);
                entry = {};
            }

            ID3D12Resource* newRes = nullptr;
            if (FAILED(dev->CreatePlacedResource(
                    mHeap,
                    heapOffset,
                    &req.desc,
                    D3D12_RESOURCE_STATE_COMMON,
                    req.hasClearValue ? &req.clearValue : nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&newRes))) ||
                !newRes)
            {
                ensureCommittedSlot(dev, req, allocBytes, deferFn, deferCtx);
                return;
            }
            (void)newRes->SetName(transientSlotDebugName(req.slot));

            entry.resource = newRes;
            entry.ownerHeap = mHeap;
            entry.heapOffset = heapOffset;
            entry.allocBytes = allocBytes;
            entry.allocAlignment = align;
            entry.width = static_cast<std::uint32_t>(req.desc.Width);
            entry.height = req.desc.Height;
            entry.format = req.desc.Format;
            entry.flags = req.desc.Flags;
            entry.legacyState = D3D12_RESOURCE_STATE_COMMON;
            entry.barrierLayout = D3D12_BARRIER_LAYOUT_COMMON;
            entry.lastSync = D3D12_BARRIER_SYNC_NONE;
            entry.lastAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            entry.pendingSync = D3D12_BARRIER_SYNC_NONE;
            entry.pendingAccess = D3D12_BARRIER_ACCESS_NO_ACCESS;
            entry.queueKind = req.queueKind;
            entry.firstUsePass = req.firstUsePass;
            entry.lastUsePass = req.lastUsePass;
            entry.activationSeq = 0u;
            entry.prevAliasedSlot = prevSlot;
            entry.generation = mNextGeneration++;
            entry.placedInHeap = true;
            entry.activeThisFrame = true;
        }

        ID3D12Device* mDevice = nullptr;
        ID3D12Heap* mHeap = nullptr;
        std::uint64_t mHeapCapacityBytes = 0u;
        D3D12_HEAP_FLAGS mHeapFlags = D3D12_HEAP_FLAG_NONE;
        std::uint32_t mActivationCounter = 0u;
        std::uint64_t mNextGeneration = 1u;
        mutable std::mutex mActivateMutex;
        std::array<SlotEntry, static_cast<std::size_t>(RgTransientSlot::Count)> mSlots{};
        std::vector<RgTransientAllocRequest> mAllocReqs;
        std::vector<std::uint32_t> mReqMap;
        std::vector<RgTransientPlacement> mPlacements;
        RgTransientPackScratch mPackScratch;
        RgTransientPackStats mLastPackStats{};
    };

    inline bool queryEnhancedBarriersSupported(ID3D12Device* dev) noexcept
    {
        if (!dev)
        {
            return false;
        }
        // Queries cached D3D12_FEATURE_DATA_D3D12_OPTIONS12::EnhancedBarriersSupported via unified D3D12Caps.
        return firedodo_d3d12_caps::queryD3D12CapsForDevice(dev).enhancedBarriersSupported;
    }
}
