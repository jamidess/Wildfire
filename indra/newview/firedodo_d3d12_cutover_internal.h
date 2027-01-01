// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_cutover_internal.h
 * @brief Internal shared types, pools, caches, and helpers for Native D3D12 Cutover
 */

#ifndef FIREDODO_D3D12_CUTOVER_INTERNAL_H
#define FIREDODO_D3D12_CUTOVER_INTERNAL_H

#include "firedodo_render_bridge.h"
#include "firedodo_d3d12_selection.h"
#include "firedodo_dxr_static_arena_policy.h"
#include "firedodo_rigged_arena_slack_policy_internal.h"
#include "firedodo_native_grass_renderer.h"
#include "firedodo_native_lighting_parameters.h"
#include "firedodo_native_world_object_registry.h"
#include "firedodo_native_continuous_world_bridge.h"
#include "firedodo_native_scene_cpu_probe_internal.h"
#include "firedodo_d3d12_job_pool_internal.h"
#include "firedodo_d3d12_caps_internal.h"
#include "firedodo_d3d12_crowd_step0_telemetry_internal.h"
#include "firedodo_d3d12_animated_avatar_proxy_internal.h"
#include "firedodo_d3d12_skin_class_internal.h"
#include "firedodo_d3d12_hair_class_internal.h"
#include "firedodo_d3d12_fur_shell_class_internal.h"
#include "firedodo_d3d12_water_grid.h"
#include "firedodo_weather_daylight.h"
#include "llhandle.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <dxgi1_6.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <cstring>
#include <fstream>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

struct FiredodoDxrPrePostDispatch;
struct LLAppliedScissor;
class LLDrawInfo;
class LLGLTexture;
class LLVertexBuffer;
class LLViewerFetchedTexture;

namespace firedodo_native { struct CutoverProbeScene; }

namespace firedodo_d3d12_cutover
{
    struct CutoverLocalProbeState;
    struct CutoverLocalProbePublication;

    extern U32 sD3D12MultiCoreWorkerCount;
    extern std::atomic<U64> sD3D12MultiCoreParallelJobsTotal;
    extern U32 sD3D12MultiCoreMemoHitsLastFrame;
    extern U32 sD3D12GpuTransformsLastFrame;
    extern U32 sD3D12GpuSkinningDrawsLastFrame;

    NativeSceneCpuProbe exchangeNativeSceneCpuProbeForTest(const NativeSceneCpuProbe& probe) noexcept;

    // Only the active sustained-slack candidate path calls this probe. The fixture
    // may supply a scoped synthetic sample without publishing it to other consumers.
    struct RiggedArenaSlackBudgetProbe
    {
        bool (*overrideSnapshot)(void*, firedodo_gpu::BudgetSnapshot&) noexcept = nullptr;
        void (*observeDecision)(void*, const firedodo_gpu::BudgetSnapshot&, bool deferred) noexcept = nullptr;
        void* context = nullptr;
    };

    inline thread_local RiggedArenaSlackBudgetProbe tRiggedArenaSlackBudgetProbeForTest;

    inline RiggedArenaSlackBudgetProbe exchangeRiggedArenaSlackBudgetProbeForTest(
        const RiggedArenaSlackBudgetProbe& probe) noexcept
    {
        const auto previous = tRiggedArenaSlackBudgetProbeForTest;
        tRiggedArenaSlackBudgetProbeForTest = probe;
        return previous;
    }

    inline bool firedodoShouldDeferRiggedArenaSlackShrink(const FiredodoRenderBridge* bridge) noexcept
    {
        const auto probe = tRiggedArenaSlackBudgetProbeForTest;
        firedodo_gpu::BudgetSnapshot snapshot;
        if ((!probe.overrideSnapshot || !probe.overrideSnapshot(probe.context, snapshot)) &&
            (!bridge || !bridge->getGpuBudgetSnapshot(snapshot)))
        {
            snapshot = {};
        }
        const bool deferred = firedodo_gpu::riggedArenaSlackMayDeferShrink(snapshot);
        if (probe.observeDecision)
        {
            probe.observeDecision(probe.context, snapshot, deferred);
        }
        return deferred;
    }

    class FiredodoD3D12MultiCorePool
    {
    public:
        static FiredodoD3D12MultiCorePool& instance() noexcept;

        U32 workerCount() const noexcept { return mPool.workerCount(); }
        U32 totalCores() const noexcept { return mPool.workerCount(); }

        void shutdown() noexcept
        {
            mPool.shutdown();
        }

        template <typename Fn>
        void parallelFor(std::size_t count, Fn&& fn, const NativeSceneCpuProbe* cpuProbe = nullptr)
        {
            if (count == 0u)
            {
                return;
            }
            const JobPoolPhaseCallback phaseCb =
                (cpuProbe && cpuProbe->phase) ? &dispatchCpuProbePhase : nullptr;
            void* const phaseCtx = phaseCb
                ? const_cast<void*>(static_cast<const void*>(cpuProbe))
                : nullptr;
            mPool.parallelFor(count, std::forward<Fn>(fn), phaseCb, phaseCtx);
            sD3D12MultiCoreParallelJobsTotal.fetch_add(count, std::memory_order_relaxed);
        }

        template <typename ChunkFn>
        void parallelRecordChunks(std::size_t chunkCount, ChunkFn&& chunkFn,
                                  const NativeSceneCpuProbe* cpuProbe = nullptr)
        {
            if (chunkCount == 0u)
            {
                return;
            }
            const U32 slots = std::max<U32>(1u, mPool.workerCount());
            parallelFor(chunkCount, [&](std::size_t chunkIdx) {
                const U32 workerSlot = static_cast<U32>(chunkIdx % slots);
                chunkFn(chunkIdx, workerSlot);
            }, cpuProbe);
            mCommandListsRecordedTotal.fetch_add(chunkCount, std::memory_order_relaxed);
        }

        U64 commandListsRecordedTotal() const noexcept
        {
            return mCommandListsRecordedTotal.load(std::memory_order_relaxed);
        }

        ~FiredodoD3D12MultiCorePool()
        {
            shutdown();
        }

        FiredodoD3D12MultiCorePool()
        {
            sD3D12MultiCoreWorkerCount = mPool.workerCount();
        }

        FiredodoD3D12MultiCorePool(const FiredodoD3D12MultiCorePool&) = delete;
        FiredodoD3D12MultiCorePool& operator=(const FiredodoD3D12MultiCorePool&) = delete;

    private:
        static void dispatchCpuProbePhase(void* ctx, JobPoolPhase phase, bool begin) noexcept
        {
            const auto* probe = static_cast<const NativeSceneCpuProbe*>(ctx);
            if (!probe || !probe->phase)
            {
                return;
            }
            NativeSceneCpuPhase mapped = NativeSceneCpuPhase::PoolCallerWork;
            switch (phase)
            {
            case JobPoolPhase::Acquire:
                mapped = NativeSceneCpuPhase::PoolAcquire;
                break;
            case JobPoolPhase::CallerWork:
                mapped = NativeSceneCpuPhase::PoolCallerWork;
                break;
            case JobPoolPhase::Exit:
                mapped = NativeSceneCpuPhase::PoolExit;
                break;
            }
            probe->phase(probe->context, mapped, begin);
        }

        FiredodoD3D12JobPool mPool;
        std::atomic<U64> mCommandListsRecordedTotal{0u};
    };

    struct CachedLocalGeometryMemo
    {
        std::uint64_t viewerMetadataCookie = 0u;
        U64 lastSeenFrame = 0u;
        std::vector<firedodo_native::GrassVertex> verts;
        std::vector<std::uint32_t> indices;
    };

    extern std::unordered_map<U64, CachedLocalGeometryMemo> sLiveGeometryMemoByKey;

    inline std::uint64_t hashUuid64(const firedodo_native::WorldObjectRegistryUuid& uuid) noexcept
    {
        std::uint64_t h = 0xCBF29CE484222325ull;
        for (std::uint8_t b : uuid)
        {
            h ^= static_cast<std::uint64_t>(b);
            h *= 0x100000001B3ull;
        }
        return h;
    }

    inline std::uint64_t sampleVertexSignature64(
        const float* firstPos,
        const float* midPos,
        const float* lastPos) noexcept
    {
        auto mixFloat = [](std::uint64_t h, float v) noexcept -> std::uint64_t {
            std::uint32_t bits = 0u;
            if (std::isfinite(v))
            {
                std::memcpy(&bits, &v, sizeof(bits));
            }
            h ^= static_cast<std::uint64_t>(bits) + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            return h;
        };
        std::uint64_t sig = 0x84222325CBF29CE4ull;
        const float* samples[3] = {firstPos, midPos, lastPos};
        for (const float* s : samples)
        {
            if (s)
            {
                sig = mixFloat(sig, s[0]);
                sig = mixFloat(sig, s[1]);
                sig = mixFloat(sig, s[2]);
            }
        }
        return sig;
    }

    inline std::uint64_t computeLocalGeometryMemoKey(
        const firedodo_native::ViewerWorldDrawIdentityDescriptor& desc) noexcept
    {
        std::uint64_t key = hashUuid64(desc.ownerUuid);
        key ^= desc.ownerLifetimeCookie + 0x9E3779B97F4A7C15ull + (key << 6u) + (key >> 2u);
        key ^= desc.bufferLifetimeCookie + 0x9E3779B97F4A7C15ull + (key << 6u) + (key >> 2u);
        key ^= (static_cast<std::uint64_t>(desc.groupOrdinal) << 32u) |
               (static_cast<std::uint64_t>(desc.bucketDrawOrdinal) << 16u) |
               static_cast<std::uint64_t>(desc.lod);
        if (key == 0u) key = 1u;
        return key;
    }

    inline std::array<float, 16> buildGpuObjectModelMatrix4x4(
        const std::array<float, 3>& pos,
        const std::array<float, 4>& quatXyzw,
        const std::array<float, 3>& scale,
        const std::array<float, 3>& referenceOrigin = {128.0f, 128.0f, 25.0f}) noexcept
    {
        float qx = std::isfinite(quatXyzw[0]) ? quatXyzw[0] : 0.0f;
        float qy = std::isfinite(quatXyzw[1]) ? quatXyzw[1] : 0.0f;
        float qz = std::isfinite(quatXyzw[2]) ? quatXyzw[2] : 0.0f;
        float qw = std::isfinite(quatXyzw[3]) ? quatXyzw[3] : 1.0f;
        const float qLenSq = qx * qx + qy * qy + qz * qz + qw * qw;
        if (qLenSq > 1e-6f && std::isfinite(qLenSq))
        {
            const float invLen = 1.0f / std::sqrt(qLenSq);
            qx *= invLen;
            qy *= invLen;
            qz *= invLen;
            qw *= invLen;
        }
        else
        {
            qx = 0.0f;
            qy = 0.0f;
            qz = 0.0f;
            qw = 1.0f;
        }

        const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
        const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
        const float wx = qw * qx, wy = qw * qy, wz = qw * qz;

        const float r00 = 1.0f - 2.0f * (yy + zz);
        const float r01 = 2.0f * (xy - wz);
        const float r02 = 2.0f * (xz + wy);
        const float r10 = 2.0f * (xy + wz);
        const float r11 = 1.0f - 2.0f * (xx + zz);
        const float r12 = 2.0f * (yz - wx);
        const float r20 = 2.0f * (xz - wy);
        const float r21 = 2.0f * (yz + wx);
        const float r22 = 1.0f - 2.0f * (xx + yy);

        const float sx = std::isfinite(scale[0]) ? std::clamp(0.75f + std::fabs(scale[0]) * 0.04f, 0.70f, 1.15f) : 0.85f;
        const float sy = std::isfinite(scale[1]) ? std::clamp(0.75f + std::fabs(scale[1]) * 0.04f, 0.70f, 1.15f) : 0.85f;
        const float sz = std::isfinite(scale[2]) ? std::clamp(0.75f + std::fabs(scale[2]) * 0.04f, 0.70f, 1.15f) : 0.85f;

        const float dx = (std::isfinite(pos[0]) && std::isfinite(referenceOrigin[0])) ? (pos[0] - referenceOrigin[0]) : 0.0f;
        const float dy = (std::isfinite(pos[1]) && std::isfinite(referenceOrigin[1])) ? (pos[1] - referenceOrigin[1]) : 0.0f;
        const float dz = (std::isfinite(pos[2]) && std::isfinite(referenceOrigin[2])) ? (pos[2] - referenceOrigin[2]) : 0.0f;

        const float tx = std::clamp(dx / 128.0f, -0.22f, 0.22f);
        const float ty = std::clamp(dz / 96.0f, -0.22f, 0.22f);
        const float tz = std::clamp(0.50f + dy / 256.0f, 0.34f, 0.70f);

        return {
            r00 * sx, r01 * sy, r02 * sz, tx,
            r10 * sx, r11 * sy, r12 * sz, ty,
            r20 * sx, r21 * sy, r22 * sz, tz,
            0.0f,     0.0f,     0.0f,     1.0f};
    }

    // Etapp 1: Full-precision Camera-Relative World Space 4x4 matrix in meters (zero [-0.22, 0.22] clamping)
    inline std::array<float, 16> buildCameraRelativeWorldMatrix4x4(
        const std::array<float, 3>& pos,
        const std::array<float, 4>& quatXyzw,
        const std::array<float, 3>& scale,
        const std::array<float, 3>& cameraOrigin) noexcept
    {
        float qx = std::isfinite(quatXyzw[0]) ? quatXyzw[0] : 0.0f;
        float qy = std::isfinite(quatXyzw[1]) ? quatXyzw[1] : 0.0f;
        float qz = std::isfinite(quatXyzw[2]) ? quatXyzw[2] : 0.0f;
        float qw = std::isfinite(quatXyzw[3]) ? quatXyzw[3] : 1.0f;
        const float qLenSq = qx * qx + qy * qy + qz * qz + qw * qw;
        if (qLenSq > 1e-6f && std::isfinite(qLenSq))
        {
            const float invLen = 1.0f / std::sqrt(qLenSq);
            qx *= invLen;
            qy *= invLen;
            qz *= invLen;
            qw *= invLen;
        }
        else
        {
            qx = 0.0f;
            qy = 0.0f;
            qz = 0.0f;
            qw = 1.0f;
        }

        const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
        const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
        const float wx = qw * qx, wy = qw * qy, wz = qw * qz;

        const float r00 = 1.0f - 2.0f * (yy + zz);
        const float r01 = 2.0f * (xy - wz);
        const float r02 = 2.0f * (xz + wy);
        const float r10 = 2.0f * (xy + wz);
        const float r11 = 1.0f - 2.0f * (xx + zz);
        const float r12 = 2.0f * (yz - wx);
        const float r20 = 2.0f * (xz - wy);
        const float r21 = 2.0f * (yz + wx);
        const float r22 = 1.0f - 2.0f * (xx + yy);

        const float sx = (std::isfinite(scale[0]) && std::fabs(scale[0]) >= 1e-4f)
            ? std::clamp(std::fabs(scale[0]), 1e-4f, 100000.0f)
            : 1.0f;
        const float sy = (std::isfinite(scale[1]) && std::fabs(scale[1]) >= 1e-4f)
            ? std::clamp(std::fabs(scale[1]), 1e-4f, 100000.0f)
            : 1.0f;
        const float sz = (std::isfinite(scale[2]) && std::fabs(scale[2]) >= 1e-4f)
            ? std::clamp(std::fabs(scale[2]), 1e-4f, 100000.0f)
            : 1.0f;

        const float tx = (std::isfinite(pos[0]) && std::isfinite(cameraOrigin[0]))
            ? (pos[0] - cameraOrigin[0])
            : 0.0f;
        const float ty = (std::isfinite(pos[1]) && std::isfinite(cameraOrigin[1]))
            ? (pos[1] - cameraOrigin[1])
            : 0.0f;
        const float tz = (std::isfinite(pos[2]) && std::isfinite(cameraOrigin[2]))
            ? (pos[2] - cameraOrigin[2])
            : 0.0f;

        return {
            r00 * sx, r01 * sy, r02 * sz, tx,
            r10 * sx, r11 * sy, r12 * sz, ty,
            r20 * sx, r21 * sy, r22 * sz, tz,
            0.0f,     0.0f,     0.0f,     1.0f};
    }

    inline std::array<float, 2> computeHalton23SubpixelJitter(U32 frameIndex) noexcept
    {
        const U32 phase = (frameIndex & 15u) + 1u;
        auto radicalInverse = [](U32 index, U32 base) noexcept -> float {
            float result = 0.0f;
            float f = 1.0f / static_cast<float>(base);
            U32 i = index;
            while (i > 0u)
            {
                result += f * static_cast<float>(i % base);
                i /= base;
                f /= static_cast<float>(base);
            }
            return result;
        };
        return {
            radicalInverse(phase, 2u) - 0.5f,
            radicalInverse(phase, 3u) - 0.5f};
    }

    inline std::array<float, 2> computeHalton23SubpixelJitterDirectPhase(U32 oneBasedPhase) noexcept
    {
        const U32 phase = std::max<U32>(1u, oneBasedPhase);
        auto radicalInverse = [](U32 index, U32 base) noexcept -> float {
            float result = 0.0f;
            float f = 1.0f / static_cast<float>(base);
            U32 i = index;
            while (i > 0u)
            {
                result += f * static_cast<float>(i % base);
                i /= base;
                f /= static_cast<float>(base);
            }
            return result;
        };
        return {
            radicalInverse(phase, 2u) - 0.5f,
            radicalInverse(phase, 3u) - 0.5f};
    }

    inline std::array<float, 16> multiplyMatrix4x4RowMajor(
        const std::array<float, 16>& a,
        const std::array<float, 16>& b) noexcept
    {
        std::array<float, 16> out{};
        for (std::size_t r = 0u; r < 4u; ++r)
        {
            for (std::size_t c = 0u; c < 4u; ++c)
            {
                out[r * 4u + c] =
                    a[r * 4u + 0u] * b[0u * 4u + c] +
                    a[r * 4u + 1u] * b[1u * 4u + c] +
                    a[r * 4u + 2u] * b[2u * 4u + c] +
                    a[r * 4u + 3u] * b[3u * 4u + c];
            }
        }
        return out;
    }

    inline std::array<float, 16> multiplyViewProjByAffineWorld4x4(
        const std::array<float, 16>& vp,
        const std::array<float, 16>& w) noexcept
    {
        if (w[0] == 1.0f && w[5] == 1.0f && w[10] == 1.0f &&
            w[1] == 0.0f && w[2] == 0.0f &&
            w[4] == 0.0f && w[6] == 0.0f &&
            w[8] == 0.0f && w[9] == 0.0f)
        {
            const double tx = static_cast<double>(w[3]);
            const double ty = static_cast<double>(w[7]);
            const double tz = static_cast<double>(w[11]);
            return {
                vp[0],  vp[1],  vp[2],  static_cast<float>(static_cast<double>(vp[0])  * tx + static_cast<double>(vp[1])  * ty + static_cast<double>(vp[2])  * tz + static_cast<double>(vp[3])),
                vp[4],  vp[5],  vp[6],  static_cast<float>(static_cast<double>(vp[4])  * tx + static_cast<double>(vp[5])  * ty + static_cast<double>(vp[6])  * tz + static_cast<double>(vp[7])),
                vp[8],  vp[9],  vp[10], static_cast<float>(static_cast<double>(vp[8])  * tx + static_cast<double>(vp[9])  * ty + static_cast<double>(vp[10]) * tz + static_cast<double>(vp[11])),
                vp[12], vp[13], vp[14], static_cast<float>(static_cast<double>(vp[12]) * tx + static_cast<double>(vp[13]) * ty + static_cast<double>(vp[14]) * tz + static_cast<double>(vp[15]))};
        }
        std::array<float, 16> out{};
        for (std::size_t r = 0u; r < 4u; ++r)
        {
            const double a0 = static_cast<double>(vp[r * 4u + 0u]);
            const double a1 = static_cast<double>(vp[r * 4u + 1u]);
            const double a2 = static_cast<double>(vp[r * 4u + 2u]);
            const double a3 = static_cast<double>(vp[r * 4u + 3u]);
            out[r * 4u + 0u] = static_cast<float>(a0 * static_cast<double>(w[0]) + a1 * static_cast<double>(w[4]) + a2 * static_cast<double>(w[8]));
            out[r * 4u + 1u] = static_cast<float>(a0 * static_cast<double>(w[1]) + a1 * static_cast<double>(w[5]) + a2 * static_cast<double>(w[9]));
            out[r * 4u + 2u] = static_cast<float>(a0 * static_cast<double>(w[2]) + a1 * static_cast<double>(w[6]) + a2 * static_cast<double>(w[10]));
            out[r * 4u + 3u] = static_cast<float>(a0 * static_cast<double>(w[3]) + a1 * static_cast<double>(w[7]) + a2 * static_cast<double>(w[11]) + a3);
        }
        return out;
    }

    inline bool invertMatrix4x4RowMajor(
        const std::array<float, 16>& m,
        std::array<float, 16>& outInv) noexcept
    {
        std::array<float, 16> inv{};
        inv[0] = m[5]  * m[10] * m[15] - m[5]  * m[11] * m[14] - m[9]  * m[6]  * m[15] +
                 m[9]  * m[7]  * m[14] + m[13] * m[6]  * m[11] - m[13] * m[7]  * m[10];
        inv[4] = -m[4]  * m[10] * m[15] + m[4]  * m[11] * m[14] + m[8]  * m[6]  * m[15] -
                  m[8]  * m[7]  * m[14] - m[12] * m[6]  * m[11] + m[12] * m[7]  * m[10];
        inv[8] = m[4]  * m[9] * m[15] - m[4]  * m[11] * m[13] - m[8]  * m[5] * m[15] +
                 m[8]  * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
        inv[12] = -m[4]  * m[9] * m[14] + m[4]  * m[10] * m[13] + m[8]  * m[5] * m[14] -
                   m[8]  * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];

        inv[1] = -m[1]  * m[10] * m[15] + m[1]  * m[11] * m[14] + m[9]  * m[2] * m[15] -
                  m[9]  * m[3]  * m[14] - m[13] * m[2]  * m[11] + m[13] * m[3] * m[10];
        inv[5] = m[0]  * m[10] * m[15] - m[0]  * m[11] * m[14] - m[8]  * m[2] * m[15] +
                 m[8]  * m[3]  * m[14] + m[12] * m[2]  * m[11] - m[12] * m[3] * m[10];
        inv[9] = -m[0]  * m[9] * m[15] + m[0]  * m[11] * m[13] + m[8]  * m[1] * m[15] -
                  m[8]  * m[3] * m[13] - m[12] * m[1]  * m[11] + m[12] * m[3] * m[9];
        inv[13] = m[0]  * m[9] * m[14] - m[0]  * m[10] * m[13] - m[8]  * m[1] * m[14] +
                  m[8]  * m[2] * m[13] + m[12] * m[1]  * m[10] - m[12] * m[2] * m[9];

        inv[2] = m[1]  * m[6] * m[15] - m[1]  * m[7] * m[14] - m[5]  * m[2] * m[15] +
                 m[5]  * m[3] * m[14] + m[13] * m[2] * m[7]  - m[13] * m[3] * m[6];
        inv[6] = -m[0]  * m[6] * m[15] + m[0]  * m[7] * m[14] + m[4]  * m[2] * m[15] -
                  m[4]  * m[3] * m[14] - m[12] * m[2] * m[7]  + m[12] * m[3] * m[6];
        inv[10] = m[0]  * m[5] * m[15] - m[0]  * m[7] * m[13] - m[4]  * m[1] * m[15] +
                  m[4]  * m[3] * m[13] + m[12] * m[1] * m[7]  - m[12] * m[3] * m[5];
        inv[14] = -m[0]  * m[5] * m[14] + m[0]  * m[6] * m[13] + m[4]  * m[1] * m[14] -
                   m[4]  * m[2] * m[13] - m[12] * m[1] * m[6]  + m[12] * m[2] * m[5];

        inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] -
                  m[5] * m[3] * m[10] - m[9] * m[2] * m[7]  + m[9] * m[3] * m[6];
        inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] +
                 m[4] * m[3] * m[10] + m[8] * m[2] * m[7]  - m[8] * m[3] * m[6];
        inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9]  + m[4] * m[1] * m[11] -
                   m[4] * m[3] * m[9]  - m[8] * m[1] * m[7]  + m[8] * m[3] * m[5];
        inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9]  - m[4] * m[1] * m[10] +
                  m[4] * m[2] * m[9]  + m[8] * m[1] * m[6]  - m[8] * m[2] * m[5];

        const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
        if (!std::isfinite(det) || std::fabs(det) <= 1e-12f)
        {
            outInv = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f};
            return false;
        }
        const float invDet = 1.0f / det;
        for (std::size_t i = 0u; i < 16u; ++i)
        {
            outInv[i] = inv[i] * invDet;
        }
        return true;
    }

    // The camera fills one part of the window, the renderer draws the whole window. Widens a row-major projection made
    // for the part (shares of the window, from its lower left corner) to the whole window: what stands in the part stays
    // exactly where the camera has it, and the strip behind the menu bar shows what lies beyond the camera's edge.
    inline void widenProjectionToWindow(
        std::array<float, 16>& projection, float left, float bottom, float wide, float high) noexcept
    {
        if (!(wide > 0.05f && wide <= 1.0f && high > 0.05f && high <= 1.0f && left >= 0.0f && bottom >= 0.0f))
        {
            return;
        }
        const float middleX = 2.0f * left + wide - 1.0f;
        const float middleY = 2.0f * bottom + high - 1.0f;
        for (std::size_t col = 0u; col < 4u; ++col)
        {
            projection[col] = wide * projection[col] + middleX * projection[12u + col];
            projection[4u + col] = high * projection[4u + col] + middleY * projection[12u + col];
        }
    }

    // Etapp 1: Real D3D12 Camera View & [0, 1] Depth Projection with 16-phase Halton Subpixel Jitter
    inline void buildD3D12CameraViewProjection(
        const std::array<float, 3>& cameraForward,
        const std::array<float, 3>& cameraUp,
        float fovYRadians,
        float aspect,
        float nearClip,
        float farClip,
        bool reverseMainDepth,
        U32 viewportWidth,
        U32 viewportHeight,
        U32 jitterPhaseIndex,
        std::array<float, 16>& outView,
        std::array<float, 16>& outProj,
        std::array<float, 16>& outViewProj,
        std::array<float, 16>& outInvViewProj,
        std::array<float, 2>& outJitterPixels) noexcept
    {
        float fx = std::isfinite(cameraForward[0]) ? cameraForward[0] : 0.0f;
        float fy = std::isfinite(cameraForward[1]) ? cameraForward[1] : 1.0f;
        float fz = std::isfinite(cameraForward[2]) ? cameraForward[2] : 0.0f;
        const float fLenSq = fx * fx + fy * fy + fz * fz;
        if (fLenSq > 1e-6f && std::isfinite(fLenSq))
        {
            const float invF = 1.0f / std::sqrt(fLenSq);
            fx *= invF;
            fy *= invF;
            fz *= invF;
        }
        else
        {
            fx = 0.0f;
            fy = 1.0f;
            fz = 0.0f;
        }

        float ux = std::isfinite(cameraUp[0]) ? cameraUp[0] : 0.0f;
        float uy = std::isfinite(cameraUp[1]) ? cameraUp[1] : 0.0f;
        float uz = std::isfinite(cameraUp[2]) ? cameraUp[2] : 1.0f;

        // Right = normalize(cross(forward, up))
        float rx = fy * uz - fz * uy;
        float ry = fz * ux - fx * uz;
        float rz = fx * uy - fy * ux;
        const float rLenSq = rx * rx + ry * ry + rz * rz;
        if (rLenSq > 1e-6f && std::isfinite(rLenSq))
        {
            const float invR = 1.0f / std::sqrt(rLenSq);
            rx *= invR;
            ry *= invR;
            rz *= invR;
        }
        else
        {
            rx = 1.0f;
            ry = 0.0f;
            rz = 0.0f;
        }

        // Re-orthogonalize Up = cross(right, forward)
        ux = ry * fz - rz * fy;
        uy = rz * fx - rx * fz;
        uz = rx * fy - ry * fx;

        // Camera-Relative World Space: camera sits at (0, 0, 0)
        outView = {
            rx,   ry,   rz,   0.0f,
            ux,   uy,   uz,   0.0f,
            fx,   fy,   fz,   0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};

        const float safeFov = (std::isfinite(fovYRadians) && fovYRadians > 0.1f && fovYRadians < 3.0f)
            ? fovYRadians
            : 1.04719755f;
        const float safeAspect = (std::isfinite(aspect) && aspect > 0.05f && aspect < 20.0f)
            ? aspect
            : 1.77777778f;
        const float zNear = (std::isfinite(nearClip) && nearClip > 0.01f) ? nearClip : 0.1f;
        const float zFar = (std::isfinite(farClip) && farClip > zNear + 1.0f) ? farClip : (zNear + 512.0f);

        const float yScale = 1.0f / std::tan(safeFov * 0.5f);
        const float xScale = yScale / safeAspect;
        const float q = zFar / (zFar - zNear);
        const float zRangeScale = reverseMainDepth ? -zNear / (zFar - zNear) : q;
        const float zRangeOffset = reverseMainDepth ? (zNear * zFar) / (zFar - zNear) : -q * zNear;

        outJitterPixels = computeHalton23SubpixelJitter(jitterPhaseIndex);
        const float wF = static_cast<float>(std::max<U32>(1u, viewportWidth));
        const float hF = static_cast<float>(std::max<U32>(1u, viewportHeight));
        const float jitterNdcX = (2.0f * outJitterPixels[0]) / wF;
        const float jitterNdcY = (-2.0f * outJitterPixels[1]) / hF;

        outProj = {
            xScale, 0.0f,   jitterNdcX,  0.0f,
            0.0f,   yScale, jitterNdcY,  0.0f,
            0.0f,   0.0f,   zRangeScale, zRangeOffset,
            0.0f,   0.0f,   1.0f,        0.0f};

        outViewProj = multiplyMatrix4x4RowMajor(outProj, outView);
        (void)invertMatrix4x4RowMajor(outViewProj, outInvViewProj);
    }

    // Etapp 2: 4-Cascade CSM Sun/Moon Orthographic Matrices in Camera-Relative World Space
    inline void buildD3D12CascadedShadowMatrices(
        const std::array<float, 3>& sunDirToLight,
        const std::array<float, 3>& cameraOrigin,
        float /*nearClip*/,
        float /*farClip*/,
        U32 shadowMapResolution,
        std::array<float, 4>& outCascadeSplits,
        std::array<std::array<float, 16>, 4>& outCascadeViewProj) noexcept
    {
        float lx = std::isfinite(sunDirToLight[0]) ? sunDirToLight[0] : 0.35f;
        float ly = std::isfinite(sunDirToLight[1]) ? sunDirToLight[1] : 0.45f;
        float lz = std::isfinite(sunDirToLight[2]) ? sunDirToLight[2] : 0.82f;
        if (lz < 0.0f)
        {
            lx = -lx;
            ly = -ly;
            lz = -lz;
        }
        lz = std::max(lz, 0.05f);
        const float lLenSq = lx * lx + ly * ly + lz * lz;
        if (lLenSq > 1e-6f && std::isfinite(lLenSq))
        {
            const float invL = 1.0f / std::sqrt(lLenSq);
            lx *= invL;
            ly *= invL;
            lz *= invL;
        }
        else
        {
            lx = 0.35f;
            ly = 0.45f;
            lz = 0.82f;
        }

        const double fx = -static_cast<double>(lx);
        const double fy = -static_cast<double>(ly);
        const double fz = -static_cast<double>(lz);
        const bool nearVertical = (std::fabs(fz) > 0.95);
        const double upRefX = 0.0;
        const double upRefY = nearVertical ? 1.0 : 0.0;
        const double upRefZ = nearVertical ? 0.0 : 1.0;

        double rx = fy * upRefZ - fz * upRefY;
        double ry = fz * upRefX - fx * upRefZ;
        double rz = fx * upRefY - fy * upRefX;
        const double rLen = std::sqrt(std::max(1e-12, rx * rx + ry * ry + rz * rz));
        rx /= rLen;
        ry /= rLen;
        rz /= rLen;

        const double ux = ry * fz - rz * fy;
        const double uy = rz * fx - rx * fz;
        const double uz = rx * fy - ry * fx;

        const double resD = static_cast<double>(std::max<U32>(64u, shadowMapResolution));
        const double camX = std::isfinite(cameraOrigin[0]) ? static_cast<double>(cameraOrigin[0]) : 0.0;
        const double camY = std::isfinite(cameraOrigin[1]) ? static_cast<double>(cameraOrigin[1]) : 0.0;
        const double camZ = std::isfinite(cameraOrigin[2]) ? static_cast<double>(cameraOrigin[2]) : 0.0;
        const double lightSpaceCamX = rx * camX + ry * camY + rz * camZ;
        const double lightSpaceCamY = ux * camX + uy * camY + uz * camZ;

        const float kFixedRadii[4] = {10.0f, 30.0f, 90.0f, 220.0f};
        for (std::size_t ci = 0u; ci < 4u; ++ci)
        {
            outCascadeSplits[ci] = kFixedRadii[ci];
            const double radius = static_cast<double>(kFixedRadii[ci]);
            const double span = std::max(4.0, radius * 2.0);
            const double texelSize = span / resD;
            const double snapOffsetX = lightSpaceCamX - std::floor(lightSpaceCamX / texelSize) * texelSize;
            const double snapOffsetY = lightSpaceCamY - std::floor(lightSpaceCamY / texelSize) * texelSize;

            const double zHalfExtent = std::max(span * 1.5, 160.0);
            const double sx = 2.0 / span;
            const double sy = 2.0 / span;
            const double sz = 1.0 / (zHalfExtent * 2.0);
            const float tx = static_cast<float>(snapOffsetX * sx);
            const float ty = static_cast<float>(snapOffsetY * sy);
            const float tz = 0.5f;

            outCascadeViewProj[ci] = {
                static_cast<float>(rx * sx), static_cast<float>(ry * sx), static_cast<float>(rz * sx), tx,
                static_cast<float>(ux * sy), static_cast<float>(uy * sy), static_cast<float>(uz * sy), ty,
                static_cast<float>(fx * sz), static_cast<float>(fy * sz), static_cast<float>(fz * sz), tz,
                0.0f,                        0.0f,                        0.0f,                        1.0f};
        }
    }

    // Etapp 1: Disk-backed PSO & DXIL/DXBC Shader Bytecode Cache
    class FiredodoD3D12DiskPsoCache
    {
    public:
        static constexpr U64 kCacheMagic = 0x3231444650534F43ull; // "FD12PSOC"
        static constexpr U32 kCacheVersion = 1u;
        static constexpr std::size_t kMaxEntries = 4096u;
        static constexpr std::size_t kMaxTotalPayloadBytes = 64u * 1024u * 1024u;
        // A full cache is as large as this in the file: the head, and key and length of every entry.
        static constexpr std::size_t kMaxFileBytes = 24u + kMaxEntries * 12u + kMaxTotalPayloadBytes;

        static FiredodoD3D12DiskPsoCache& instance() noexcept;

        static U64 computeShaderKey(
            const std::string& shaderName,
            const std::string& entryPoint,
            const std::string& targetProfile,
            U64 permutationFlags,
            const std::string& hlslSource) noexcept
        {
            U64 h = 0xCBF29CE484222325ull;
            auto mixStr = [&h](const std::string& s) noexcept {
                for (unsigned char c : s)
                {
                    h ^= static_cast<U64>(c);
                    h *= 0x100000001B3ull;
                }
                h ^= 0xFFu;
                h *= 0x100000001B3ull;
            };
            mixStr(shaderName);
            mixStr(entryPoint);
            mixStr(targetProfile);
            h ^= permutationFlags + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u);
            mixStr(hlslSource);
            return (h == 0u) ? 1u : h;
        }

        bool lookup(U64 key, std::vector<std::uint8_t>& outBytecode) const
        {
            std::lock_guard<std::mutex> lock(mMutex);
            const auto it = mEntries.find(key);
            if (it != mEntries.end() && !it->second.bytecode.empty())
            {
                mLruOrder.splice(mLruOrder.end(), mLruOrder, it->second.lruIt);
                outBytecode = it->second.bytecode;
                ++mHits;
                return true;
            }
            ++mMisses;
            return false;
        }

        void store(U64 key, const void* bytecodeData, std::size_t bytecodeSize)
        {
            if (key == 0u || !bytecodeData || bytecodeSize == 0u || bytecodeSize > 16u * 1024u * 1024u)
            {
                return;
            }
            const auto* bytes = static_cast<const std::uint8_t*>(bytecodeData);
            std::vector<std::uint8_t> copy(bytes, bytes + bytecodeSize);
            std::lock_guard<std::mutex> lock(mMutex);
            upsertEntryLocked(key, std::move(copy));
            mDirty = true;
            evictToBudgetLocked();
        }

        std::size_t entryCount() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mEntries.size();
        }

        bool isDirty() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mDirty;
        }

        U64 hits() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mHits;
        }

        U64 misses() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mMisses;
        }

        void clear() noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mEntries.clear();
            mLruOrder.clear();
            mTotalPayloadBytes = 0u;
            mHits = 0u;
            mMisses = 0u;
            mDirty = false;
        }

        std::vector<std::uint8_t> serializeToBytes() const
        {
            std::vector<std::uint8_t> buf(24u, 0u);
            U32 count = 0u;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                std::vector<std::pair<U64, const std::vector<std::uint8_t>*>> items;
                items.reserve(std::min<std::size_t>(mEntries.size(), kMaxEntries));
                std::size_t payloadBytes = 0u;
                for (const U64 key : mLruOrder)
                {
                    const auto it = mEntries.find(key);
                    if (it != mEntries.end() && !it->second.bytecode.empty())
                    {
                        items.emplace_back(key, &it->second.bytecode);
                        payloadBytes += it->second.bytecode.size();
                        if (items.size() >= kMaxEntries)
                        {
                            break;
                        }
                    }
                }

                buf.reserve(24u + items.size() * 12u + payloadBytes);
                auto appendRaw = [&buf](const void* ptr, std::size_t len) {
                    const auto* p = static_cast<const std::uint8_t*>(ptr);
                    buf.insert(buf.end(), p, p + len);
                };
                for (const auto& item : items)
                {
                    const U64 key = item.first;
                    const U32 blobLen = static_cast<U32>(item.second->size());
                    appendRaw(&key, sizeof(key));
                    appendRaw(&blobLen, sizeof(blobLen));
                    appendRaw(item.second->data(), blobLen);
                }
                count = static_cast<U32>(items.size());
            }

            // Byte by byte over up to 64 MB, so not while somebody may be waiting for a shader.
            U64 checksum = 0x84222325CBF29CE4ull;
            for (std::size_t i = 24u; i < buf.size(); ++i)
            {
                checksum ^= static_cast<U64>(buf[i]);
                checksum *= 0x100000001B3ull;
            }
            const U64 magic = kCacheMagic;
            const U32 version = kCacheVersion;
            std::memcpy(buf.data() + 0u, &magic, sizeof(magic));
            std::memcpy(buf.data() + 8u, &version, sizeof(version));
            std::memcpy(buf.data() + 12u, &count, sizeof(count));
            std::memcpy(buf.data() + 16u, &checksum, sizeof(checksum));
            return buf;
        }

        bool deserializeFromBytes(const std::uint8_t* data, std::size_t size)
        {
            if (!data || size < 24u) return false;
            U64 magic = 0u;
            U32 version = 0u;
            U32 count = 0u;
            U64 expectedChecksum = 0u;
            std::memcpy(&magic, data + 0u, sizeof(magic));
            std::memcpy(&version, data + 8u, sizeof(version));
            std::memcpy(&count, data + 12u, sizeof(count));
            std::memcpy(&expectedChecksum, data + 16u, sizeof(expectedChecksum));
            if (magic != kCacheMagic || version != kCacheVersion || count > kMaxEntries)
            {
                return false;
            }

            U64 actualChecksum = 0x84222325CBF29CE4ull;
            for (std::size_t i = 24u; i < size; ++i)
            {
                actualChecksum ^= static_cast<U64>(data[i]);
                actualChecksum *= 0x100000001B3ull;
            }
            if (actualChecksum != expectedChecksum)
            {
                return false;
            }

            std::vector<std::pair<U64, std::vector<std::uint8_t>>> parsed;
            parsed.reserve(count);
            std::size_t cursor = 24u;
            for (U32 idx = 0u; idx < count; ++idx)
            {
                if (cursor + 12u > size) return false;
                U64 key = 0u;
                U32 blobLen = 0u;
                std::memcpy(&key, data + cursor, sizeof(key));
                std::memcpy(&blobLen, data + cursor + 8u, sizeof(blobLen));
                cursor += 12u;
                if (key == 0u || blobLen == 0u || blobLen > 16u * 1024u * 1024u || cursor + blobLen > size)
                {
                    return false;
                }
                parsed.emplace_back(key, std::vector<std::uint8_t>(data + cursor, data + cursor + blobLen));
                cursor += blobLen;
            }
            if (cursor != size) return false;

            std::lock_guard<std::mutex> lock(mMutex);
            for (auto& kv : parsed)
            {
                upsertEntryLocked(kv.first, std::move(kv.second));
            }
            evictToBudgetLocked();
            return true;
        }

        bool saveToFile(const std::string& filePath) const;
        bool loadFromFile(const std::string& filePath);

    private:
        struct Entry
        {
            std::vector<std::uint8_t> bytecode;
            std::list<U64>::iterator lruIt;
        };

        void upsertEntryLocked(U64 key, std::vector<std::uint8_t>&& bytecode)
        {
            const std::size_t newSize = bytecode.size();
            const auto it = mEntries.find(key);
            if (it != mEntries.end())
            {
                mTotalPayloadBytes =
                    (mTotalPayloadBytes >= it->second.bytecode.size())
                        ? (mTotalPayloadBytes - it->second.bytecode.size())
                        : 0u;
                it->second.bytecode = std::move(bytecode);
                mTotalPayloadBytes += newSize;
                mLruOrder.splice(mLruOrder.end(), mLruOrder, it->second.lruIt);
                return;
            }
            mLruOrder.push_back(key);
            auto lruIt = std::prev(mLruOrder.end());
            Entry e{};
            e.bytecode = std::move(bytecode);
            e.lruIt = lruIt;
            mEntries.emplace(key, std::move(e));
            mTotalPayloadBytes += newSize;
        }

        void evictToBudgetLocked() noexcept
        {
            while (!mLruOrder.empty() &&
                   (mEntries.size() > kMaxEntries ||
                    (mTotalPayloadBytes > kMaxTotalPayloadBytes && mEntries.size() > 1u)))
            {
                const U64 victimKey = mLruOrder.front();
                mLruOrder.pop_front();
                const auto it = mEntries.find(victimKey);
                if (it != mEntries.end())
                {
                    mTotalPayloadBytes =
                        (mTotalPayloadBytes >= it->second.bytecode.size())
                            ? (mTotalPayloadBytes - it->second.bytecode.size())
                            : 0u;
                    mEntries.erase(it);
                    mDirty = true;
                }
            }
        }

        mutable std::mutex mMutex;
        std::unordered_map<U64, Entry> mEntries;
        mutable std::list<U64> mLruOrder;
        std::size_t mTotalPayloadBytes = 0u;
        mutable U64 mHits = 0u;
        mutable U64 mMisses = 0u;
        mutable bool mDirty = false;
    };

    // Etapp 2: Native D3D12 2D-UI Vertex Batch Recorder & Dark-Surface Readability Guard
    struct D3D12UiVertex
    {
        std::array<float, 2> position{0.0f, 0.0f};
        std::array<float, 2> uv{0.0f, 0.0f};
        std::array<std::uint8_t, 4> color{255u, 255u, 255u, 255u};
    };

    struct D3D12UiDrawBatch
    {
        U32 primitiveMode = 0u;
        U32 firstVertex = 0u;
        U32 vertexCount = 0u;
        U32 textureId = 0u;
        std::array<S32, 4> scissorRect{0, 0, 0, 0};
        bool scissorEnabled = false;
        std::array<U32, 2> scissorSourceExtent{};
        bool readabilityGuardEnabled = true;
    };

    class FiredodoD3D12UiBatchRecorder
    {
    public:
        static FiredodoD3D12UiBatchRecorder& instance() noexcept;

        void beginUiFrame(U32 viewportWidth, U32 viewportHeight) noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mViewportWidth = std::max<U32>(1u, viewportWidth);
            mViewportHeight = std::max<U32>(1u, viewportHeight);
            mVertices.clear();
            mBatches.clear();

            const float w = static_cast<float>(mViewportWidth);
            const float h = static_cast<float>(mViewportHeight);
            mOrthoMatrix = {
                2.0f / w, 0.0f,     0.0f, -1.0f,
                0.0f,     2.0f / h, 0.0f, -1.0f,
                0.0f,     0.0f,     1.0f,  0.0f,
                0.0f,     0.0f,     0.0f,  1.0f};
        }

        bool recordUiBatch(
            U32 primitiveMode,
            U32 count,
            const float* positions4f,
            const float* texcoords2f,
            const std::uint8_t* colors4u,
            U32 textureId,
            const float* uiTranslation3f,
            const float* uiScale3f,
            const S32* scissorRect4i = nullptr,
            bool applyDarkSurfaceReadabilityGuard = true,
            std::array<U32, 2> scissorSourceExtent = {})
        {
            if (count < 2u || !positions4f) return false;
            std::lock_guard<std::mutex> lock(mMutex);
            if (scissorRect4i && scissorSourceExtent[0] != 0u &&
                (scissorSourceExtent[0] != mViewportWidth || scissorSourceExtent[1] != mViewportHeight)) return false;
            const U32 estExpandedVerts = (count == 2u) ? 6u : ((count == 4u && primitiveMode != 0u) ? 6u : (count * 3u));
            if (mVertices.size() + estExpandedVerts > 524288u) return false;

            const float tx = (uiTranslation3f && std::isfinite(uiTranslation3f[0])) ? uiTranslation3f[0] : 0.0f;
            const float ty = (uiTranslation3f && std::isfinite(uiTranslation3f[1])) ? uiTranslation3f[1] : 0.0f;
            const float sx = (uiScale3f && std::isfinite(uiScale3f[0]) && std::fabs(uiScale3f[0]) > 1e-5f) ? uiScale3f[0] : 1.0f;
            const float sy = (uiScale3f && std::isfinite(uiScale3f[1]) && std::fabs(uiScale3f[1]) > 1e-5f) ? uiScale3f[1] : 1.0f;

            auto makeVertex = [&](U32 i) noexcept -> D3D12UiVertex {
                const float rawX = positions4f[i * 4u + 0u];
                const float rawY = positions4f[i * 4u + 1u];
                D3D12UiVertex v{};
                v.position[0] = (std::isfinite(rawX) ? rawX : 0.0f) * sx + tx;
                v.position[1] = (std::isfinite(rawY) ? rawY : 0.0f) * sy + ty;

                if (texcoords2f)
                {
                    const float u = texcoords2f[i * 2u + 0u];
                    const float t = texcoords2f[i * 2u + 1u];
                    v.uv[0] = std::isfinite(u) ? u : 0.0f;
                    v.uv[1] = std::isfinite(t) ? t : 0.0f;
                }

                if (colors4u)
                {
                    std::uint8_t r = colors4u[i * 4u + 0u];
                    std::uint8_t g = colors4u[i * 4u + 1u];
                    std::uint8_t b = colors4u[i * 4u + 2u];
                    const std::uint8_t a = colors4u[i * 4u + 3u];
                    const std::uint8_t maxRgb = std::max(r, std::max(g, b));
                    // Dark-Surface UI Readability Guard: prevent near-black glyph colors from vanishing on dark XUI panels
                    if (applyDarkSurfaceReadabilityGuard && textureId != 0u && a >= 64u && maxRgb > 0u && maxRgb < 28u)
                    {
                        r = 230u;
                        g = 234u;
                        b = 242u;
                    }
                    v.color = {r, g, b, a};
                }
                return v;
            };

            const U32 firstVert = static_cast<U32>(mVertices.size());
            if (primitiveMode == 0u && count >= 3u)
            {
                const U32 triVerts = (count / 3u) * 3u;
                mVertices.reserve(firstVert + triVerts);
                for (U32 vi = 0u; vi < triVerts; ++vi)
                {
                    mVertices.push_back(makeVertex(vi));
                }
            }
            else if (count == 4u)
            {
                mVertices.reserve(firstVert + 6u);
                const D3D12UiVertex v0 = makeVertex(0u);
                const D3D12UiVertex v1 = makeVertex(1u);
                const D3D12UiVertex v2 = makeVertex(2u);
                const D3D12UiVertex v3 = makeVertex(3u);
                mVertices.push_back(v0);
                mVertices.push_back(v1);
                mVertices.push_back(v2);
                if (primitiveMode == 1u)
                {
                    // TRIANGLE_STRIP quad: second triangle is (v2, v1, v3)
                    mVertices.push_back(v2);
                    mVertices.push_back(v1);
                    mVertices.push_back(v3);
                }
                else
                {
                    // TRIANGLE_FAN / QUADS: second triangle is (v0, v2, v3)
                    mVertices.push_back(v0);
                    mVertices.push_back(v2);
                    mVertices.push_back(v3);
                }
            }
            else if (count >= 3u)
            {
                mVertices.reserve(firstVert + (count - 2u) * 3u);
                const D3D12UiVertex v0 = makeVertex(0u);
                D3D12UiVertex vPrev = makeVertex(1u);
                for (U32 vi = 0u; vi + 2u < count; ++vi)
                {
                    const D3D12UiVertex vNext = makeVertex(vi + 2u);
                    mVertices.push_back((primitiveMode == 2u) ? v0 : ((vi == 0u) ? v0 : makeVertex(vi)));
                    mVertices.push_back(vPrev);
                    mVertices.push_back(vNext);
                    vPrev = vNext;
                }
            }
            else if (count == 2u)
            {
                mVertices.reserve(firstVert + 6u);
                const D3D12UiVertex a = makeVertex(0u);
                const D3D12UiVertex c = makeVertex(1u);
                const float dx = c.position[0] - a.position[0];
                const float dy = c.position[1] - a.position[1];
                const float len = std::sqrt(dx * dx + dy * dy);
                const float nx = (len > 1e-4f) ? (-dy / len) : 0.0f;
                const float ny = (len > 1e-4f) ? (dx / len) : 1.0f;
                D3D12UiVertex p0 = a, p1 = a, p2 = c, p3 = c;
                p0.position = {a.position[0] - nx, a.position[1] - ny};
                p1.position = {a.position[0] + nx, a.position[1] + ny};
                p2.position = {c.position[0] + nx, c.position[1] + ny};
                p3.position = {c.position[0] - nx, c.position[1] - ny};
                mVertices.push_back(p0);
                mVertices.push_back(p1);
                mVertices.push_back(p2);
                mVertices.push_back(p0);
                mVertices.push_back(p2);
                mVertices.push_back(p3);
            }

            const U32 outCount = static_cast<U32>(mVertices.size()) - firstVert;
            if (outCount < 3u)
            {
                mVertices.resize(firstVert);
                return false;
            }

            std::array<S32, 4> scRect{0, 0, 0, 0};
            bool scEnabled = false;
            if (scissorRect4i)
            {
                scRect = {scissorRect4i[0], scissorRect4i[1], scissorRect4i[2], scissorRect4i[3]};
                scEnabled = true;
            }

            if (!mBatches.empty())
            {
                auto& prev = mBatches.back();
                if ((prev.firstVertex + prev.vertexCount) == firstVert &&
                    prev.textureId == textureId &&
                    prev.scissorEnabled == scEnabled &&
                    prev.readabilityGuardEnabled == applyDarkSurfaceReadabilityGuard &&
                    (!scEnabled || (prev.scissorRect == scRect && prev.scissorSourceExtent == scissorSourceExtent)))
                {
                    prev.vertexCount += outCount;
                    ++mTotalBatchesRecorded;
                    mTotalVerticesRecorded += outCount;
                    return true;
                }
            }

            D3D12UiDrawBatch batch{};
            batch.primitiveMode = 0u;
            batch.firstVertex = firstVert;
            batch.vertexCount = outCount;
            batch.textureId = textureId;
            batch.scissorRect = scRect;
            batch.scissorEnabled = scEnabled;
            batch.scissorSourceExtent = scissorSourceExtent;
            batch.readabilityGuardEnabled = applyDarkSurfaceReadabilityGuard;
            mBatches.push_back(batch);
            ++mTotalBatchesRecorded;
            mTotalVerticesRecorded += outCount;
            return true;
        }

        std::size_t batchCount() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mBatches.size();
        }

        std::size_t vertexCount() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mVertices.size();
        }

        std::vector<D3D12UiVertex> snapshotVertices() const
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mVertices;
        }

        std::vector<D3D12UiDrawBatch> snapshotBatches() const
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mBatches;
        }

        void snapshotInto(
            std::vector<D3D12UiDrawBatch>& outBatches,
            std::vector<D3D12UiVertex>& outVertices) const
        {
            std::lock_guard<std::mutex> lock(mMutex);
            outBatches.assign(mBatches.begin(), mBatches.end());
            outVertices.assign(mVertices.begin(), mVertices.end());
        }

        U32 snapshotBatchesAndCopyVertices(
            std::vector<D3D12UiDrawBatch>& outBatches,
            void* dstMappedVertexBuffer,
            U32 dstCapBytes,
            std::array<float, 16>& outOrthoMatrix,
            U32 vertexLimit = UINT32_MAX) const
        {
            std::lock_guard<std::mutex> lock(mMutex);
            outOrthoMatrix = mOrthoMatrix;
            if (vertexLimit < mVertices.size())
            {
                outBatches.clear();
                for (const auto& batch : mBatches)
                {
                    if (batch.firstVertex >= vertexLimit) break;
                    auto& kept = outBatches.emplace_back(batch);
                    kept.vertexCount = std::min(kept.vertexCount, vertexLimit - kept.firstVertex);
                }
            }
            else
            {
                outBatches.assign(mBatches.begin(), mBatches.end());
            }
            const U32 reqBytes = static_cast<U32>(
                std::min<std::size_t>(mVertices.size(), vertexLimit) * sizeof(D3D12UiVertex));
            if (reqBytes > 0u && dstMappedVertexBuffer && reqBytes <= dstCapBytes)
            {
                std::memcpy(dstMappedVertexBuffer, mVertices.data(), reqBytes);
                return reqBytes;
            }
            return 0u;
        }

        std::array<float, 16> orthoMatrix() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mOrthoMatrix;
        }

        U64 totalBatchesRecorded() const noexcept
        {
            std::lock_guard<std::mutex> lock(mMutex);
            return mTotalBatchesRecorded;
        }

    private:
        mutable std::mutex mMutex;
        U32 mViewportWidth = 1920u;
        U32 mViewportHeight = 1080u;
        std::array<float, 16> mOrthoMatrix{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::vector<D3D12UiVertex> mVertices;
        std::vector<D3D12UiDrawBatch> mBatches;
        U64 mTotalBatchesRecorded = 0u;
        U64 mTotalVerticesRecorded = 0u;
    };

    // Etapp 2: Analytical Ray-Sphere / Depth Picking in Camera-Relative World Space
    inline bool firedodoRayPickCameraRelativeSphere(
        S32 screenX,
        S32 screenY,
        U32 viewportWidth,
        U32 viewportHeight,
        const std::array<float, 16>& invViewProj,
        const std::array<float, 3>& sphereCenterCamRel,
        float sphereRadius,
        float& outNormalizedDepth,
        bool reverseMainDepth) noexcept
    {
        if (viewportWidth == 0u || viewportHeight == 0u || sphereRadius <= 0.0f) return false;
        const float ndcX = (2.0f * (static_cast<float>(screenX) + 0.5f) / static_cast<float>(viewportWidth)) - 1.0f;
        const float ndcY = 1.0f - (2.0f * (static_cast<float>(screenY) + 0.5f) / static_cast<float>(viewportHeight));

        auto unproject = [&](float ndcZ, std::array<float, 3>& outPt) noexcept -> bool {
            const float x = invViewProj[0] * ndcX + invViewProj[1] * ndcY + invViewProj[2] * ndcZ + invViewProj[3];
            const float y = invViewProj[4] * ndcX + invViewProj[5] * ndcY + invViewProj[6] * ndcZ + invViewProj[7];
            const float z = invViewProj[8] * ndcX + invViewProj[9] * ndcY + invViewProj[10] * ndcZ + invViewProj[11];
            const float w = invViewProj[12] * ndcX + invViewProj[13] * ndcY + invViewProj[14] * ndcZ + invViewProj[15];
            if (!std::isfinite(w) || std::fabs(w) <= 1e-7f) return false;
            const float invW = 1.0f / w;
            outPt = {x * invW, y * invW, z * invW};
            return std::isfinite(outPt[0]) && std::isfinite(outPt[1]) && std::isfinite(outPt[2]);
        };

        std::array<float, 3> nearPt{}, farPt{};
        if (!unproject(reverseMainDepth ? 1.0f : 0.0f, nearPt) ||
            !unproject(reverseMainDepth ? 0.0f : 1.0f, farPt)) return false;

        float dx = farPt[0] - nearPt[0];
        float dy = farPt[1] - nearPt[1];
        float dz = farPt[2] - nearPt[2];
        const float raySegLen = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(raySegLen) || raySegLen <= 1e-5f) return false;
        dx /= raySegLen;
        dy /= raySegLen;
        dz /= raySegLen;

        const float ocX = nearPt[0] - sphereCenterCamRel[0];
        const float ocY = nearPt[1] - sphereCenterCamRel[1];
        const float ocZ = nearPt[2] - sphereCenterCamRel[2];
        const float b = ocX * dx + ocY * dy + ocZ * dz;
        const float c = (ocX * ocX + ocY * ocY + ocZ * ocZ) - (sphereRadius * sphereRadius);
        const float disc = b * b - c;
        if (disc < 0.0f) return false;

        const float sqrtDisc = std::sqrt(disc);
        float tHit = -b - sqrtDisc;
        if (tHit < 0.0f) tHit = -b + sqrtDisc;
        if (tHit < 0.0f || tHit > raySegLen) return false;

        outNormalizedDepth = std::clamp(tHit / raySegLen, 0.0f, 1.0f);
        return true;
    }

    // DXC / D3DCompile HLSL Shader Compiler
    typedef HRESULT (WINAPI * PFN_DxcCreateInstance)(REFCLSID rclsid, REFIID riid, LPVOID* ppv);
    typedef HRESULT (WINAPI * PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

    class FiredodoD3D12ShaderCompiler
    {
    public:
        static FiredodoD3D12ShaderCompiler& instance() noexcept;

        bool isDxcAvailable() const noexcept { return mPfnDxcCreateInstance != nullptr; }

        bool compileWithDxc(
            const std::string& relativeShaderPath,
            const std::string& entryPoint,
            const std::string& targetProfile,
            const std::string& hlslSource,
            U64 permutationFlags,
            std::vector<std::uint8_t>& outBytecode);

        bool compileOrGetCached(
            const std::string& relativeShaderPath,
            const std::string& entryPoint,
            const std::string& targetProfileSm50,
            const std::string& hlslSource,
            U64 permutationFlags,
            std::vector<std::uint8_t>& outBytecode);

        void warmUpShaderLibraryOnce();

        FiredodoD3D12ShaderCompiler();

    private:
        HMODULE mDxcModule = nullptr;
        HMODULE mD3DCompilerModule = nullptr;
        PFN_DxcCreateInstance mPfnDxcCreateInstance = nullptr;
        PFN_D3DCompile mPfnD3DCompile = nullptr;
        std::atomic<bool> mWarmedUp{false};
        std::atomic<U32> mCompiledCount{0u};
    };

    struct D3D12PickableObjectRecord
    {
        U32 drawId = 0u;
        std::array<float, 3> centerCamRel{0.0f, 0.0f, 0.0f};
        float radius = 1.0f;
        LLUUID objectUuid{};
        std::uintptr_t regionKey = 0u;
        U64 regionHandle = 0u;
        std::array<float, 3> halfExtents{0.5f, 0.5f, 0.5f};
        bool canSelect = true;
        bool isAvatar = false;
        bool isReflectionProbe = false;
    };

    struct D3D12NativeSceneVertex
    {
        float position[3]{0.0f, 0.0f, 0.0f};
        float normal[3]{0.0f, 0.0f, 1.0f};
        float uv[2]{0.0f, 0.0f};
        std::uint8_t color[4]{255u, 255u, 255u, 255u};
    };

    struct D3D12NativeSelectionFaceOverlay
    {
        U32 firstIndex = 0u;
        U32 indexCount = 0u;
        U32 textureSlot = 0u;
        U64 textureKey = 0u;
        U32 selectedFaces = 0u;
        U32 candidateIndexCount = 0u;
        S32 highlightChannel = -1;
        bool enabled = false;
    };

    struct D3D12NativeSelectionOutlineItem
    {
        bool useSkinnedArena = false;      // true => bind ng.skinnedOutputDefaultVb (36B) + ng.riggedBindIndexDefault
        bool useStaticArena = false;       // true => bind StaticArena VB + IB
        bool useOutlineMeshBuffer = false; // true => bind st.selectionOutlineMeshVertices + st.selectionOutlineMeshIndices
        bool isHudSpace = false;           // true => worldMatrixCamRel is HUD model-to-clip 4x4 (no world depth occlusion)
        S32 skinnedVertexOffset = 0;       // BaseVertexLocation in SkinnedOutputArena / StaticArena / DynamicArena
        U32 indexOffset = 0u;              // StartIndexLocation in bound index buffer
        U32 firstIndex = 0u;               // Alias fallback if caller populates firstIndex instead of indexOffset
        U32 indexCount = 0u;               // Triangle index count (multiples of 3)
        float outlineThicknessPx = 2.0f;   // Screen-space extrusion thickness in pixels
        std::array<float, 4> outlineColorRGBA{1.0f, 0.72f, 0.06f, 0.95f};
        std::array<float, 16> worldMatrixCamRel{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
    };

    // CPU draw metadata for an explicitly single-sided glTF BLEND material.
    constexpr U32 kPbrSingleSidedBlend = 1u << 14;
    constexpr U32 kPbrEmissiveRgb = 1u << 15;
    constexpr U32 kPbrAuthoredMask = 1u << 16;
    bool pbrAuthoredMaskTrialEnabled() noexcept;
    constexpr U32 kPbrRoleUv = 1u << 18;
    // Wildfire R156 (PT Steg 5): Marks static InvSrcAlpha alpha-blend glass/translucent draws
    // admitted into DXR TLAS for fractional shadow transmittance and stochastic reflection/bounce rays.
    constexpr U32 kMatFlagDxrAlphaBlend = 1u << 19;
    constexpr U32 kMatFlagUnlitFullbright = 1u << 20;
    constexpr U32 kMatFlagImpostorSolidJellyDoll = 1u << 21;
    constexpr U32 kMatFlagPlanarMirrorReceiver = 1u << 22;
    // R80 (C6): Bit 23 (8388608u) fits cleanly in IEEE-754 float32 mantissa for classic lit-particle shading.
    constexpr U32 kClassicMatFlagParticleDraw = 1u << 23;
    // Fynd 7: Marks DXR skinned Animated 3D Proxy instances whose gSkinnedVb+32 holds a 16-bit
    // per-vertex material index into the appended sub-material region of gInstanceMeta / SRV 8231u.
    constexpr U32 kMatFlagDxrProxyPerVertexMat = 1u << 24;
    // Wave C (Etapp 4.2A): CPU draw flags for Ctrl+Alt+T Highlight Transparent & World Face Highlights.
    // Core packs these into FiredodoGpuDrawPacket::metaPacked[0] bits 8..10 (kGpuMeta0DebugAlpha*).
    constexpr U32 kMatFlagDebugAlphaRed  = 1u << 25;
    constexpr U32 kMatFlagDebugAlphaBlue = 1u << 26;
    constexpr U32 kMatFlagWorldHighlight = 1u << 27;
    constexpr U32 kMatFlagParticleDraw   = 1u << 28;
    constexpr U32 kMatFlagHasTexMatrix2x3 = 1u << 29;
    // Fynd 10: DXR-only FiredodoGpuInstanceMetaV1::materialFlags bit for unrigged/flexi avatar attachments
    // (excluded from DXR weather wetness/snow and static architecture roof mask 0x08u without setting bit 128u).
    constexpr U32 kMatFlagDxrAvatarAttachment = 1u << 30;
    constexpr U32 kGpuMeta0DebugAlphaRed  = 1u << 8;
    constexpr U32 kGpuMeta0DebugAlphaBlue = 1u << 9;
    constexpr U32 kGpuMeta0WorldHighlight = 1u << 10;
    constexpr U32 kGpuMeta0ParticleDraw   = 1u << 11;
    // Bits 3..7 hold the terrain region. On rigged draws bits 3..4 hold SkinClass
    // (firedodo_d3d12_skin_class::packetBits), and on non-terrain draws:
    //   - when bit 7 == 0, bits 5..6 hold HairClass (firedodo_d3d12_hair_class::packetBits)
    //   - when bit 7 == 1, FurShell is active (trumping HairClass) and bits 5..6 hold FurShellTier (0..3).
    static_assert(
        (firedodo_d3d12_hair_class::kPacketMask & (0x7u | (3u << firedodo_d3d12_skin_class::kPacketShift))) == 0u,
        "HairClass packet bits must not overlap sampler or SkinClass bits");
    static_assert(
        (firedodo_d3d12_fur_shell_class::kPacketMask &
         (0x7u | (3u << firedodo_d3d12_skin_class::kPacketShift) |
          kGpuMeta0DebugAlphaRed | kGpuMeta0DebugAlphaBlue |
          kGpuMeta0WorldHighlight | kGpuMeta0ParticleDraw)) == 0u,
        "FurShell packet bits must not overlap sampler, SkinClass, debugAlpha, or particle bits");
    // Fas 19 (Problem C & P0.3): Per-draw float2x3 UV matrix flag + 13-bit compact index (0..8191)
    // packed into unused bit lanes of FiredodoGpuDrawPacket::metaPacked[0] without changing sizeof == 192B:
    //   bit 12      : kGpuMeta0HasTexMatrix2x3
    //   bits 13..15 : index bits [0..2]  (3 bits)
    //   bits 19..23 : index bits [3..7]  (5 bits)
    //   bits 27..31 : index bits [8..12] (5 bits)
    constexpr U32 kGpuMeta0HasTexMatrix2x3 = 1u << 12;
    constexpr U32 kFiredodoMaxDrawTexMatricesPerFrame = 8192u;
    constexpr U32 kGpuMeta0TexMatrixReservedMask =
        kGpuMeta0HasTexMatrix2x3 | (0x7u << 13u) | (0x1Fu << 19u) | (0x1Fu << 27u);
    static_assert(
        (kGpuMeta0TexMatrixReservedMask &
         (0x7u | (0x1Fu << 3u) | kGpuMeta0DebugAlphaRed | kGpuMeta0DebugAlphaBlue |
          kGpuMeta0WorldHighlight | kGpuMeta0ParticleDraw | (0x7u << 16u) | (0x7u << 24u))) == 0u,
        "metaPacked[0] texMatrix2x3 bits must not overlap sampler, terrainRegion, debugAlpha or particle bits");

    constexpr U32 firedodoPackMeta0TexMatrixIndex(U32 compactIndex) noexcept
    {
        const U32 idx = compactIndex & (kFiredodoMaxDrawTexMatricesPerFrame - 1u);
        return kGpuMeta0HasTexMatrix2x3 |
            ((idx & 0x7u) << 13u) |
            (((idx >> 3u) & 0x1Fu) << 19u) |
            (((idx >> 8u) & 0x1Fu) << 27u);
    }

    constexpr U32 firedodoUnpackMeta0TexMatrixIndex(U32 metaPacked0) noexcept
    {
        return ((metaPacked0 >> 13u) & 0x7u) |
            (((metaPacked0 >> 19u) & 0x1Fu) << 3u) |
            (((metaPacked0 >> 27u) & 0x1Fu) << 8u);
    }

    static_assert(firedodoUnpackMeta0TexMatrixIndex(firedodoPackMeta0TexMatrixIndex(0u)) == 0u);
    static_assert(firedodoUnpackMeta0TexMatrixIndex(firedodoPackMeta0TexMatrixIndex(7u)) == 7u);
    static_assert(firedodoUnpackMeta0TexMatrixIndex(firedodoPackMeta0TexMatrixIndex(255u)) == 255u);
    static_assert(firedodoUnpackMeta0TexMatrixIndex(firedodoPackMeta0TexMatrixIndex(4095u)) == 4095u);
    static_assert(firedodoUnpackMeta0TexMatrixIndex(firedodoPackMeta0TexMatrixIndex(8191u)) == 8191u);

    enum FiredodoAlphaWaterPassMask : std::uint8_t
    {
        kFiredodoAlphaWaterPassAuto      = 0u, // Classify in core from world Z bounds vs resolved region water height
        kFiredodoAlphaWaterPassPreWater  = 1u, // Emit in Pass_TransparentAlphaPreWater (behind water surface)
        kFiredodoAlphaWaterPassPostWater = 2u, // Emit in Pass_TransparentAlphaPostWater (in front of water surface)
        kFiredodoAlphaWaterPassBoth      = 3u, // Straddles water surface: emit in both passes with complementary GPU water clip
    };

    constexpr bool firedodoIsIdentityTexMatrix2x3(
        const std::array<float, 6>& m,
        float eps = 1e-5f) noexcept
    {
        const auto absDiff = [](float a, float b) constexpr noexcept -> float {
            return (a >= b) ? (a - b) : (b - a);
        };
        return absDiff(m[0], 1.0f) <= eps &&
            absDiff(m[1], 0.0f) <= eps &&
            absDiff(m[2], 0.0f) <= eps &&
            absDiff(m[3], 0.0f) <= eps &&
            absDiff(m[4], 1.0f) <= eps &&
            absDiff(m[5], 0.0f) <= eps;
    }

    constexpr U32 kFiredodoLowMatFlagsMask = 0x007FFFFFu;
    constexpr U32 kFiredodoMatDitherCoverageShift = 23u;
    constexpr U32 kFiredodoMatDitherCoverageMask = (0xFFu << 23u);
    constexpr U32 kFiredodoMatInvertBayerDitherBit = (1u << 31u);

    enum FiredodoAlphaBlendMode : std::uint8_t
    {
        kFiredodoBlendAlphaInvSrcAlpha  = 0u, // SRC_ALPHA, INV_SRC_ALPHA (standard alpha blend)
        kFiredodoBlendAdditiveSrcAlpha  = 1u, // SRC_ALPHA, ONE           (LL_PART_BF_SOURCE_ALPHA + LL_PART_BF_ONE)
        kFiredodoBlendAdditiveOneOne    = 2u, // ONE,       ONE           (LL_PART_BF_ONE + LL_PART_BF_ONE)
        kFiredodoBlendModulateDestColor = 3u, // DEST_COLOR, ZERO         (multiplicative / modulate)
    };

    constexpr bool firedodoIsBayerDitherActive(std::uint8_t ditherCoverage255) noexcept
    {
        return ditherCoverage255 >= 1u && ditherCoverage255 <= 254u;
    }

    constexpr U32 firedodoPackMetaPackedMatAndDither(
        U32 lowMatFlags,
        std::uint8_t ditherCoverage255,
        bool invertBayerDither) noexcept
    {
        const U32 base = (lowMatFlags & kFiredodoLowMatFlagsMask);
        if (!firedodoIsBayerDitherActive(ditherCoverage255))
        {
            return base;
        }
        return base |
            (static_cast<U32>(ditherCoverage255) << kFiredodoMatDitherCoverageShift) |
            (invertBayerDither ? kFiredodoMatInvertBayerDitherBit : 0u);
    }

    constexpr std::uint8_t firedodoUnpackDitherCoverage255(U32 metaPackedY) noexcept
    {
        const U32 raw = (metaPackedY >> kFiredodoMatDitherCoverageShift) & 0xFFu;
        return (raw >= 1u && raw <= 254u) ? static_cast<std::uint8_t>(raw) : 255u;
    }

    constexpr bool firedodoUnpackInvertBayerDither(U32 metaPackedY) noexcept
    {
        return (metaPackedY & kFiredodoMatInvertBayerDitherBit) != 0u;
    }

    constexpr std::size_t kMaxPbrRoleUvPairs = 20480u;
    using PbrRoleUvTransform = std::array<float, 6>;
    using PbrRoleUvPair = std::array<PbrRoleUvTransform, 2>;
    static_assert(sizeof(PbrRoleUvTransform) == 24u && sizeof(PbrRoleUvPair) == 48u);
    bool pbrRoleUvTrialEnabled() noexcept;

    bool alphaGroupOrderTrialEnabled() noexcept;
    bool pbrOpaqueMapOrderEnabled() noexcept;
    bool pbrEmissiveRgbTrialEnabled() noexcept;
    bool hdrWorldColorEnabled() noexcept;
    bool nativeMainReverseZTrialEnabled() noexcept;

    struct D3D12NativeMeshDrawItem
    {
        U32 drawId = 0u;
        U32 firstIndex = 0u;
        U32 indexCount = 0u;
        S32 baseVertex = 0;
        // Paket C (ARCH C4 + Gap G11/G13): optional position-welded static shadow IB or
        // coarser rigged shadow LOD index span (shares baseVertex, opaque shadow pass only).
        U32 shadowFirstIndex = 0u;
        U32 shadowIndexCount = 0u;
        // Paket C: true when opaque draw requires CULL_MODE_NONE under FIREDODO_D3D12_OPAQUE_BACK_CULL=1
        // (GLTF mDoubleSided, negative-determinant mirrored transform, or rigged avatar mesh).
        bool opaqueDoubleSidedOrMirrored = false;
        U32 textureSlot = 0u;
        U32 normalTextureSlot = 0u;
        U32 ormTextureSlot = 0u;
        U32 emissiveTextureSlot = 0u;
        U32 materialFlags = 0u;
        U32 pipelineKind = 0u;
        U64 dxrSliceSourceVbo = 0u;
        U64 dxrSliceRevision = 0u;
        U32 dxrSliceVertexCount = 0u;
        U32 alphaGroupOrder = 0u; // One-based PASS_ALPHA batch order in the current scene packet.
        U32 opaqueMapOrder = 0u; // One-based live PASS_GLTF_PBR order in this scene packet.
        U32 pbrRoleUvIndex = 0u; // One-based index in the same scene packet.
        U32 riggedAvatarId = 0u;
        U32 riggedSubmeshOrder = 0u;
        float riggedSortAnchorCamRel[3] = { 0.0f, 0.0f, 0.0f };
        bool hasRiggedSortAnchor = false;
        bool isWater = false;
        bool isTerrain = false;
        bool useStaticArena = false;
        bool isDynamicShadowCaster = false;
        bool isAttachment = false;
        U64 staticWorldTransformHash = 0u;
        bool usePreviousSkinnedPosition = false;
        bool hasLocalCenter = false;
        std::array<float, 3> localCenter{0.0f, 0.0f, 0.0f};
        std::array<float, 3> worldHalfExtents{0.5f, 0.5f, 0.5f};
        std::array<float, 16> worldMatrixCamRel{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 4> baseColor{0.85f, 0.85f, 0.88f, 1.0f};
        std::array<float, 4> materialParams{0.45f, 0.05f, 0.0f, 0.0f};
        std::array<float, 4> pbrEmissiveRgb{}; // RGB with a nonzero W when the draw carries an authored factor.
        std::array<float, 4> texCoordScaleBias{1.0f, 1.0f, 0.0f, 0.0f};
        std::uint8_t ditherCoverage255 = 255u; // 0 or 255 = solid/normal; 1..254 = 4x4 Bayer screen-space clip() coverage
        std::uint8_t invertBayerDither = 0u;   // 0 = 3D mesh (bayer < cov), 1 = Impostor (bayer >= 1 - cov)
        std::uint8_t blendMode = 0u;           // FiredodoAlphaBlendMode: 0=InvSrcAlpha, 1=AdditiveSrcAlphaOne, 2=AdditiveOneOne, 3=ModulateDestColor
        std::uint8_t terrainRegionIndex = 0u;  // 0..31 index into StructuredBuffer<FiredodoGpuTerrainRegionMaterial>
        bool isWaterExclusion = false;         // true if also/only a POOL_WATEREXCLUSION mask volume
        bool isPlanarMirrorReceiver = false;   // true if receiver surface for Planar Hero Mirror RT (8217u)
        std::uint8_t debugAlphaMode = 0u;      // 0=None, 1=DebugAlphaRed, 2=DebugAlphaBlue, 3=WorldHighlight
        bool isParticle = false;               // true for POOL_PARTICLE / PASS_PARTICLES draws (PART-RC1..RC3)
        bool isHudAttachment = false;          // true when draw originates from a HUD attachment (HUD-RC1)
        bool hideInMainCameraView = false;     // true for mouselook-hidden self head/attachments retained for planar mirrors & shadows
        // What the draw's texture/bones say; stays valid in cached templates of rigged draws. The wearer is
        // looked up again each time a draw is emitted.
        firedodo_d3d12_skin_class::SkinClass skinClass = firedodo_d3d12_skin_class::SkinClass::Guess;
        bool isKnownNonSkinOrgan = false;          // bone-identified teeth (kept NotSkin even on non-BoM avatars)
        bool isEyeCorneaOverlayCandidate = false;  // translucent glossy eye surface (creator-made cornea layer)
        firedodo_d3d12_hair_class::HairClass hairClass = firedodo_d3d12_hair_class::HairClass::None;
        bool isFurShell = false;
        bool furShellMultiTexSubDraw = false;
        firedodo_d3d12_fur_shell_class::FurShellTier furShellTier = firedodo_d3d12_fur_shell_class::FurShellTier::FineKnit;
        std::shared_ptr<const firedodo_d3d12_fur_shell_class::FurShellCollapseData> furShellCollapse;
        bool ownerBodyIsBaked = false;
        bool ownerHasEyeCorneaOverlay = false;
        U32 particleGroupId = 0u;              // compact 32-bit LLSpatialGroup / particle batch key (0 = ungrouped)
        std::uint64_t spatialGroupKey = 0u;    // LLSpatialGroup identity key for intra-group alphaGroupOrder tie-break
        // Fas 19 (Problem C & P0.3): Per-draw GPU float2x3 UV matrix [m00, m01, tx, m10, m11, ty]
        std::array<float, 6> texMatrix2x3{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        bool hasTexMatrix2x3 = false;
        // Fas 19 (Problem A): Pre/Post-water alpha pass classification & agent-world Z bounds
        std::uint8_t alphaWaterPassMask = 0u;  // FiredodoAlphaWaterPassMask: 0=Auto, 1=PreWater, 2=PostWater, 3=Both
        bool allowPreWaterBodyDepthWrite = true; // true => opaque-like alpha body texels (alpha >= 0.50) write Beer-Lambert depth before Pass_Water
        bool hasWorldZBounds = false;
        float worldMinZ = 0.0f;
        float worldMaxZ = 0.0f;
        // Round 127/128 (Step 2): Merged Animated 3D Avatar Proxy per-vertex material table.
        // When isProxyPerVertexMaterial is true, metaPacked[3] sets bit 31 (0x80000000u) and
        // proxyMaterialCount consecutive FiredodoGpuDrawPackets are staged starting at uDrawPacketIndex.
        bool isProxyPerVertexMaterial = false;
        U32  proxyMaterialFirstSlot = 0u;
        U32  proxyMaterialCount = 0u;
    };

    // Round 138: Compact 128-byte per-material entry for Animated Merged 3D Avatar Proxies
    // (~2.8x smaller than D3D12NativeMeshDrawItem). Cuts 2bAv emission & PacketPreparation
    // memory traffic while carrying every material/slot/alpha/texMatrix field read by PacketPreparation.
    static constexpr std::uint8_t kProxyMatFlagUsePrevSkinnedPos = 1u;
    static constexpr std::uint8_t kProxyMatFlagHasTexMatrix2x3 = 2u;
    static constexpr std::uint8_t kProxyMatSkinClassShift = 2u; // two bits: firedodo_d3d12_skin_class::SkinClass
    static constexpr std::uint8_t kProxyMatHairClassShift = 4u; // two bits: HairClass when bit 6 == 0, FurShellTier (0..3) when bit 6 == 1; bit 4 = eye has external cornea when SkinClass == Eye
    static constexpr std::uint8_t kProxyMatFlagEyeHasCornea = 16u; // bit 4 when SkinClass == Eye
    static constexpr std::uint8_t kProxyMatFlagFurShell   = 64u; // bit 6: FurShell active (trumps HairClass)

    struct FiredodoProxyMaterialDrawEntry
    {
        U32 drawId = 0u;
        S32 baseVertex = 0;
        U32 textureSlot = 2u;
        U32 normalTextureSlot = 0u;
        U32 ormTextureSlot = 0u;
        U32 emissiveTextureSlot = 0u;
        U32 materialFlags = 0u;
        U32 pipelineKind = 0u;
        U32 pbrRoleUvIndex = 0u;
        std::array<float, 4> baseColor{1.0f, 1.0f, 1.0f, 1.0f};
        std::array<float, 4> materialParams{0.55f, 0.04f, 0.0f, 0.0f};
        std::array<float, 4> pbrEmissiveRgb{};
        std::array<float, 4> texCoordScaleBias{1.0f, 1.0f, 0.0f, 0.0f};
        std::array<float, 6> texMatrix2x3{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
        std::uint8_t ditherCoverage255 = 255u;
        std::uint8_t invertBayerDither = 0u;
        std::uint8_t blendMode = 0u;
        std::uint8_t flags = 0u;
    };
    static_assert(sizeof(FiredodoProxyMaterialDrawEntry) == 128u,
        "FiredodoProxyMaterialDrawEntry should stay compact (2 cache lines)");

    inline bool firedodoIsEligibleHashedAlphaProxyMat(const FiredodoProxyMaterialDrawEntry& draw) noexcept
    {
        if (draw.pipelineKind != 2u ||
            draw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
            draw.baseColor[3] <= 1e-4f)
        {
            return false;
        }
        const U32 excludedFlags =
            kMatFlagPlanarMirrorReceiver |
            kMatFlagParticleDraw |
            kMatFlagDebugAlphaRed |
            kMatFlagDebugAlphaBlue |
            kMatFlagWorldHighlight |
            kMatFlagUnlitFullbright |
            kMatFlagImpostorSolidJellyDoll;
        if ((draw.materialFlags & excludedFlags) != 0u)
        {
            return false;
        }
        const bool isRiggedAlpha = (draw.materialFlags & 128u) != 0u;
        if (isRiggedAlpha)
        {
            // Wildfire R150: Keep translucent/glossy/reflective rigged overlays (SL eye cornea/wetness,
            // lash-shadow overlays, glasses lenses, sheer fabrics) in smooth alpha-blended sorted alpha
            // so Hashed Alpha never darkens eye sclera via opaque overwrite or XeGTAO depth spikes.
            if (draw.baseColor[3] < 0.90f ||
                draw.materialParams[0] < 0.45f ||
                draw.materialParams[1] >= 0.20f)
            {
                return false;
            }
            return true;
        }
        const bool isExplicitFoliage =
            draw.texCoordScaleBias[2] >= 0.02f && (draw.materialFlags & 32u) == 0u;
        return isExplicitFoliage;
    }

    inline float firedodoComputeProxyMatShadowMaskCutoff(const FiredodoProxyMaterialDrawEntry& draw) noexcept
    {
        if (draw.pipelineKind == 2u)
        {
            if ((draw.materialFlags & 128u) != 0u)
            {
                return std::max(draw.texCoordScaleBias[2], 0.55f);
            }
            return (draw.texCoordScaleBias[2] > 0.01f) ? draw.texCoordScaleBias[2] : 0.35f;
        }
        return draw.texCoordScaleBias[2];
    }

    // Wave W6: Stochastic/Hashed Alpha bit in metaPacked[1] (replaces CPU-only kPbrSingleSidedBlend bit 14)
    static constexpr U32 kGpuMeta1HashedAlphaBit = (1u << 14u); // 16384u
    static_assert((kGpuMeta1HashedAlphaBit & kFiredodoLowMatFlagsMask) == kGpuMeta1HashedAlphaBit,
        "kGpuMeta1HashedAlphaBit must lie inside lowMetaFlags [0..22]");
    static_assert((kGpuMeta1HashedAlphaBit & kPbrSingleSidedBlend) == kGpuMeta1HashedAlphaBit,
        "kGpuMeta1HashedAlphaBit reuses CPU-only kPbrSingleSidedBlend lane after stripping");

    // Auto-gating: Hashed Hair Alpha activates ONLY when RenderD3D12HashedHairAlpha is enabled AND
    // a temporal/DLSS AA pass is active (Native TAA, DLSS SR/DLAA, or DLSS-RR).
    constexpr bool firedodoEvaluateHashedHairAlphaActive(
        bool settingEnabled,
        bool nativeTaaActive,
        U32 dlssMode,
        bool dlssRayReconstruction) noexcept
    {
        return settingEnabled && (nativeTaaActive || (dlssMode != 0u) || dlssRayReconstruction);
    }

    inline bool firedodoIsEligibleHashedAlphaDraw(const D3D12NativeMeshDrawItem& draw) noexcept
    {
        if (draw.pipelineKind != 2u ||
            draw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
            draw.isWater ||
            draw.isWaterExclusion ||
            draw.isTerrain ||
            draw.isParticle ||
            draw.isHudAttachment ||
            draw.isPlanarMirrorReceiver ||
            draw.debugAlphaMode != 0u ||
            draw.baseColor[3] <= 1e-4f)
        {
            return false;
        }
        const U32 excludedFlags =
            kMatFlagPlanarMirrorReceiver |
            kMatFlagParticleDraw |
            kMatFlagDebugAlphaRed |
            kMatFlagDebugAlphaBlue |
            kMatFlagWorldHighlight |
            kMatFlagUnlitFullbright |
            kMatFlagImpostorSolidJellyDoll;
        if ((draw.materialFlags & excludedFlags) != 0u)
        {
            return false;
        }
        const bool isRiggedAlpha = (draw.materialFlags & 128u) != 0u;
        if (isRiggedAlpha)
        {
            // Wildfire R150: Keep translucent/glossy/reflective rigged overlays (SL eye cornea/wetness,
            // lash-shadow overlays, glasses lenses, sheer fabrics) in smooth alpha-blended sorted alpha
            // (protected by DLSS-RR reactive mask) so Hashed Alpha never darkens eye sclera via opaque
            // overwrite, XeGTAO depth spikes, or missing-TLAS uRrDiff fallback.
            if (draw.baseColor[3] < 0.90f ||
                draw.materialParams[0] < 0.45f ||
                draw.materialParams[1] >= 0.20f)
            {
                return false;
            }
            return true;
        }
        const bool isExplicitFoliage =
            draw.texCoordScaleBias[2] >= 0.02f && (draw.materialFlags & 32u) == 0u;
        return isExplicitFoliage;
    }

    inline bool firedodoIsEligibleWboitDraw(
        const D3D12NativeMeshDrawItem& draw,
        bool isMirrorGlassAlpha) noexcept
    {
        if (draw.pipelineKind != 2u ||
            draw.blendMode != kFiredodoBlendAlphaInvSrcAlpha ||
            isMirrorGlassAlpha ||
            draw.isWater ||
            draw.isWaterExclusion ||
            draw.isTerrain ||
            draw.isPlanarMirrorReceiver ||
            draw.debugAlphaMode != 0u)
        {
            return false;
        }
        const U32 excludedFlags =
            kMatFlagPlanarMirrorReceiver |
            kMatFlagDebugAlphaRed |
            kMatFlagDebugAlphaBlue |
            kMatFlagWorldHighlight;
        return (draw.materialFlags & excludedFlags) == 0u;
    }

    // Scoped per-run Avatar-Alpha OIT (PPLL / WBOIT) policy: routes close-up Full-3D rigged avatar
    // straight-alpha draws AND unrigged avatar attachment alpha (flexi skirts, flexi hair, sheer
    // ribbons) through order-independent PPLL/WBOIT gather+resolve while leaving static world
    // glass/windows on sorted SRC_ALPHA AND excluding simplified crowd Animated Avatar Proxies
    // (isProxyPerVertexMaterial) and particles so world glass and 90+ club proxies stay untouched.
    constexpr float kScopedRiggedWboitNearDistSq = 100.0f; // 10 m (self + close-up avatars)
    constexpr float kScopedRiggedWboitMidDistSq = 196.0f;  // 14 m
    constexpr U32 kScopedRiggedWboitMaxMidBatches = 2u;
    constexpr U32 kScopedRiggedWboitMaxTotalBatches = 6u;

    inline bool firedodoIsEligibleScopedRiggedWboitDraw(
        const D3D12NativeMeshDrawItem& draw,
        bool isMirrorGlassAlpha,
        float distSq,
        U32 subPassWboitBatchCount) noexcept
    {
        const bool isAvatarAlpha =
            ((draw.materialFlags & 128u) != 0u) ||
            (draw.isAttachment &&
             !draw.isParticle &&
             (draw.materialFlags & (kMatFlagParticleDraw | kClassicMatFlagParticleDraw)) == 0u);
        if (!isAvatarAlpha ||
            draw.isProxyPerVertexMaterial ||
            !firedodoIsEligibleWboitDraw(draw, isMirrorGlassAlpha))
        {
            return false;
        }
        if (distSq <= kScopedRiggedWboitNearDistSq)
        {
            return subPassWboitBatchCount < kScopedRiggedWboitMaxTotalBatches;
        }
        return (distSq <= kScopedRiggedWboitMidDistSq) &&
            (subPassWboitBatchCount < kScopedRiggedWboitMaxMidBatches);
    }

    // Projects the inflated camera-relative AABBs of a scoped WBOIT bracket into a tight clamped
    // screen-space D3D12_RECT for scissored ClearRenderTargetView + gather + resolve (cuts 4K WBOIT
    // clear/resolve fill bandwidth 5-10x). Conservatively falls back to fullScissor if any draw
    // lacks valid bounds, straddles the near plane, or contains the camera origin.
    inline D3D12_RECT firedodoComputeScopedWboitScissorRect(
        const D3D12NativeMeshDrawItem* activeDraws,
        std::size_t activeDrawCount,
        const U32* drawIndices,
        std::size_t drawIndexCount,
        const std::array<float, 16>& vp,
        const D3D12_VIEWPORT& vpDesc,
        const D3D12_RECT& fullScissor) noexcept
    {
        if (!activeDraws || !drawIndices || drawIndexCount == 0u ||
            !(vpDesc.Width > 0.0f) || !(vpDesc.Height > 0.0f) ||
            fullScissor.left >= fullScissor.right || fullScissor.top >= fullScissor.bottom)
        {
            return fullScissor;
        }
        const float wRowNormSq = vp[12] * vp[12] + vp[13] * vp[13] + vp[14] * vp[14];
        if (!std::isfinite(wRowNormSq) || wRowNormSq < 0.25f || wRowNormSq > 4.0f)
        {
            return fullScissor;
        }

        float minX = static_cast<float>(fullScissor.right);
        float minY = static_cast<float>(fullScissor.bottom);
        float maxX = static_cast<float>(fullScissor.left);
        float maxY = static_cast<float>(fullScissor.top);
        bool anyCorner = false;

        for (std::size_t k = 0u; k < drawIndexCount; ++k)
        {
            const U32 di = drawIndices[k];
            if (di >= activeDrawCount) continue;
            const auto& draw = activeDraws[di];
            if (!draw.hasLocalCenter)
            {
                return fullScissor;
            }
            const float rawHx = draw.worldHalfExtents[0];
            const float rawHy = draw.worldHalfExtents[1];
            const float rawHz = draw.worldHalfExtents[2];
            if (!std::isfinite(rawHx) || !std::isfinite(rawHy) || !std::isfinite(rawHz) ||
                (rawHx <= 0.0f && rawHy <= 0.0f && rawHz <= 0.0f))
            {
                return fullScissor;
            }
            const float hx = std::max(rawHx, 0.05f) + 0.25f;
            const float hy = std::max(rawHy, 0.05f) + 0.25f;
            const float hz = std::max(rawHz, 0.05f) + 0.25f;
            const auto& m = draw.worldMatrixCamRel;
            const float cx = m[0] * draw.localCenter[0] + m[1] * draw.localCenter[1] + m[2] * draw.localCenter[2] + m[3];
            const float cy = m[4] * draw.localCenter[0] + m[5] * draw.localCenter[1] + m[6] * draw.localCenter[2] + m[7];
            const float cz = m[8] * draw.localCenter[0] + m[9] * draw.localCenter[1] + m[10] * draw.localCenter[2] + m[11];
            if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cz))
            {
                return fullScissor;
            }
            if (std::fabs(cx) <= hx + 0.15f &&
                std::fabs(cy) <= hy + 0.15f &&
                std::fabs(cz) <= hz + 0.15f)
            {
                return fullScissor;
            }
            for (int c = 0; c < 8; ++c)
            {
                const float px = cx + ((c & 1) ? hx : -hx);
                const float py = cy + ((c & 2) ? hy : -hy);
                const float pz = cz + ((c & 4) ? hz : -hz);
                const float clipW = vp[12] * px + vp[13] * py + vp[14] * pz + vp[15];
                if (!std::isfinite(clipW) || clipW <= 0.05f)
                {
                    return fullScissor;
                }
                const float invW = 1.0f / clipW;
                const float ndcX = (vp[0] * px + vp[1] * py + vp[2] * pz + vp[3]) * invW;
                const float ndcY = (vp[4] * px + vp[5] * py + vp[6] * pz + vp[7]) * invW;
                if (!std::isfinite(ndcX) || !std::isfinite(ndcY))
                {
                    return fullScissor;
                }
                const float sx = (ndcX * 0.5f + 0.5f) * vpDesc.Width + vpDesc.TopLeftX;
                const float sy = (0.5f - ndcY * 0.5f) * vpDesc.Height + vpDesc.TopLeftY;
                if (sx < minX) minX = sx;
                if (sx > maxX) maxX = sx;
                if (sy < minY) minY = sy;
                if (sy > maxY) maxY = sy;
                anyCorner = true;
            }
        }
        if (!anyCorner)
        {
            return fullScissor;
        }
        constexpr float kPadPx = 16.0f;
        const LONG rLeft = std::clamp(
            static_cast<LONG>(std::floor(minX - kPadPx)), fullScissor.left, fullScissor.right);
        const LONG rTop = std::clamp(
            static_cast<LONG>(std::floor(minY - kPadPx)), fullScissor.top, fullScissor.bottom);
        const LONG rRight = std::clamp(
            static_cast<LONG>(std::ceil(maxX + kPadPx)), fullScissor.left, fullScissor.right);
        const LONG rBottom = std::clamp(
            static_cast<LONG>(std::ceil(maxY + kPadPx)), fullScissor.top, fullScissor.bottom);
        if (rLeft >= rRight || rTop >= rBottom)
        {
            return fullScissor;
        }
        return D3D12_RECT{rLeft, rTop, rRight, rBottom};
    }

    // Returns true ONLY for legacy .dae low-alpha dark-glass ORM mirror sheets
    // (e.g. baseColor.a <= 0.25, near-black albedo, scalar metallic == 0 with ORM map)
    // or legacy Blinn-Phong dark low-alpha reflective glass sheets.
    // Authored translucent PBR metallic glass (e.g. Alpha=0.39, Metallic=0.80, Roughness=0.00)
    // and textured PBR alpha+metallic patina mirrors return false so they preserve Stock SL
    // SRC_ALPHA / INV_SRC_ALPHA blending and are never stamped solid into ThinGBuffer/DXR.
    inline bool firedodoIsLegacySolidAlphaMirrorDraw(
        const D3D12NativeMeshDrawItem& draw,
        U32 cleanFlags) noexcept
    {
        if (draw.pipelineKind != 2u)
        {
            return false;
        }
        const bool isPbr = ((cleanFlags & 32u) != 0u);
        const float maxBaseRgb = std::max({draw.baseColor[0], draw.baseColor[1], draw.baseColor[2]});
        if (isPbr)
        {
            const bool hasOrmMap = ((cleanFlags & 2u) != 0u);
            return hasOrmMap &&
                (draw.materialParams[1] < 0.05f) &&
                (maxBaseRgb <= 0.18f) &&
                (draw.baseColor[3] <= 0.25f);
        }
        return (draw.materialParams[0] <= 0.28f) &&
            (draw.materialParams[1] >= 0.25f || (cleanFlags & 8u) != 0u) &&
            (maxBaseRgb <= 0.25f) &&
            (draw.baseColor[3] <= 0.25f);
    }

    static constexpr U32 kFiredodoMaxPunctualLights = 512u;
    static constexpr U32 kFiredodoPunctualLightMaskWords = (kFiredodoMaxPunctualLights + 31u) / 32u; // 16 words = 512 bits
    static constexpr U32 kFiredodoMaxTerrainRegions = 32u;
    static constexpr U32 kFiredodoMaxActiveMultiProbes = 16u;

    struct alignas(16) FiredodoGpuLocalProbeMeta
    {
        float posAndRadius[4]{0.0f, 0.0f, 0.0f, 0.0f};       // .xyz = cam-rel center, .w = radius
        float extentsAndAmbiance[4]{0.0f, 0.0f, 0.0f, 0.0f}; // .xyz = local half extents, .w = isBox ? (50 + amb) : amb
        float invQuat[4]{0.0f, 0.0f, 0.0f, 1.0f};            // inverse probe rotation quat for oriented-box parallax
        float mipAndFlags[4]{0.0f, 0.0f, 0.0f, 0.0f};        // .x = maxRadMip, .y = hasIrr, .z = hasRad, .w = ambiance
    };
    static_assert(sizeof(FiredodoGpuLocalProbeMeta) == 64u, "FiredodoGpuLocalProbeMeta must be 64 bytes");

    struct alignas(16) FiredodoGpuPunctualLight
    {
        // .xyz = light world pos minus cameraOrigin (camera-relative WS), .w = radius (> 0)
        float posCamRelAndRadius[4]{0.0f, 0.0f, 0.0f, 0.0f};
        // .xyz = linear HDR RGB color * intensity, .w = SL falloff exponent (>= 0)
        float colorLinearAndFalloff[4]{0.0f, 0.0f, 0.0f, 1.0f};
        // .xyz = unit direction FROM light into scene, .w = cosOuterCutoff (< -0.99f => omnidirectional point light)
        float spotDirAndCosCutoff[4]{0.0f, 0.0f, -1.0f, -1.0f};
        // .x = float(cookieBindlessSrvSlot), .y = projAmbiance (0..1), .z = projFocus, .w = isProjectorFlag (>0.5f => 2D projector cookie)
        float projParams[4]{0.0f, 0.0f, 0.0f, 0.0f};
        // Row-major 4x4 matrix: clip = mul(worldCamRelToProjUvClip, float4(posCamRel, 1.0f)); uv = clip.xy / clip.w in [0..1]^2 when clip.w > 0
        float worldCamRelToProjUvClip[16]{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
    };
    static_assert(sizeof(FiredodoGpuPunctualLight) == 128u, "FiredodoGpuPunctualLight must be 128B");

    // Per-layer bitflags in FiredodoGpuTerrainRegionMaterial::layerFlags[0..3]
    static constexpr std::uint32_t kFiredodoTerrainLayerFlagGltfPbr     = (1u << 0u);
    static constexpr std::uint32_t kFiredodoTerrainLayerFlagHasNormal   = (1u << 1u);
    static constexpr std::uint32_t kFiredodoTerrainLayerFlagHasOrm      = (1u << 2u);
    static constexpr std::uint32_t kFiredodoTerrainLayerFlagNormalIsBc5 = (1u << 3u);

    struct alignas(16) FiredodoGpuTerrainRegionMaterial
    {
        std::uint32_t albedoSrvSlots[4]{2u, 2u, 2u, 2u};
        std::uint32_t normalSrvSlots[4]{3u, 3u, 3u, 3u};
        std::uint32_t ormSrvSlots[4]{4u, 4u, 4u, 4u};
        std::uint32_t layerFlags[4]{0u, 0u, 0u, 0u};
        // Per-layer UV transform: (scaleU, scaleV, offsetU, offsetV) applied to region-local XY meters (or mesh UV)
        float uvScaleOffset[4][4]{
            {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
            {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
            {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f},
            {1.0f / 16.0f, 1.0f / 16.0f, 0.0f, 0.0f}};
        float baseColorFactor[4][4]{
            {1.0f, 1.0f, 1.0f, 1.0f},
            {1.0f, 1.0f, 1.0f, 1.0f},
            {1.0f, 1.0f, 1.0f, 1.0f},
            {1.0f, 1.0f, 1.0f, 1.0f}};
        float roughnessFactors[4]{0.88f, 0.88f, 0.88f, 0.88f};
        float metallicFactors[4]{0.0f, 0.0f, 0.0f, 0.0f};
        float normalScales[4]{1.0f, 1.0f, 1.0f, 1.0f};
        // .xy = regionWorldOriginXY, .z = validFlag (1.0f when populated; 0.0f => fallback to single-layer pkt), .w = isRegionGltfPbr
        float regionParams[4]{0.0f, 0.0f, 0.0f, 0.0f};
    };
    static_assert(sizeof(FiredodoGpuTerrainRegionMaterial) == 256u, "FiredodoGpuTerrainRegionMaterial must be 256B");

    // Fas 19 (Problem A, Problem C & P0.2): Per-Region Water LUT, Water Clip Modes & Per-Draw float2x3 UV Matrix Table.
    static constexpr U32 kFiredodoMaxWaterRegions = 32u;
    static constexpr float kFiredodoWaterClipPlaneEpsilon = 0.015f;
    static constexpr float kFiredodoPreWaterAlphaBodyDepthCutoff = 0.50f;

    enum FiredodoWaterClipMode : std::uint32_t
    {
        kFiredodoWaterClipModeNone           = 0u,
        kFiredodoWaterClipModeKeepBelowWater = 1u, // Keep fragWorldZ <= regionWaterZ + eps (discard above water)
        kFiredodoWaterClipModeKeepAboveWater = 2u, // Keep fragWorldZ >= regionWaterZ - eps (discard below water)
        kFiredodoWaterClipModeSubmergedOnly  = kFiredodoWaterClipModeKeepBelowWater,
        kFiredodoWaterClipModeAboveWaterOnly = kFiredodoWaterClipModeKeepAboveWater,
    };

    // High-bit pass flags in BindlessPushCB::uPassModeAndFlags (bits 0..11 already assigned):
    static constexpr U32 kBindlessPassWaterClipModeShift           = 12u;
    static constexpr U32 kBindlessPassWaterClipModeMask            = (3u << 12u);
    static constexpr U32 kBindlessPassFlagSuppressSubmergedFragFog = (1u << 14u); // 16384u: PSWaterMain applies Beer-Lambert over preAlphaTex
    static constexpr U32 kBindlessPassFlagPreWaterBodyDepthPass    = (1u << 15u); // 32768u: clip(outAlpha - 0.50f) when writing pre-water depth
    static constexpr U32 kBindlessPassFlagDynamicShadowCastersOnly = (1u << 16u); // 65536u: 4-cascade CSM dynamic caster overlay only
    static constexpr U32 kBindlessPassFlagStaticShadowCastersOnly  = (1u << 17u); // 131072u: 4-cascade CSM static cache bake only
    static constexpr U32 kBindlessPassFlagPlanarMirrorClip         = (1u << 18u); // 262144u: discard fragments behind uPlanarMirrorPlaneAndActive during Pass_PlanarHeroMirror
    static constexpr U32 kBindlessPassFlagDepthOnlyNoClip          = (1u << 20u); // 1048576u: depth-only stamp returning early before lighting/split UAV writes (I16)
    static constexpr U32 kBindlessPassFlagAlphaAdditiveOneOne      = (1u << 21u); // 2097152u: ONE, ONE alpha blend (soft particles attenuate RGB)
    static constexpr U32 kBindlessPassFlagAlphaModulateDest        = (1u << 22u); // 4194304u: DEST_COLOR, ZERO alpha blend (soft particles blend toward 1.0)
    static constexpr U32 kBindlessPassFlagPlanarMirrorSkinParity   = (1u << 23u); // 8388608u: enable avatar skin look/SSS parity inside planar hero mirrors

    constexpr U32 firedodoPackBindlessWaterClipMode(U32 waterClipMode) noexcept
    {
        return (waterClipMode & 3u) << kBindlessPassWaterClipModeShift;
    }

    constexpr U32 firedodoUnpackBindlessWaterClipMode(U32 passModeAndFlags) noexcept
    {
        return (passModeAndFlags >> kBindlessPassWaterClipModeShift) & 3u;
    }

    // Additional bit flags in FiredodoGpuCullBounds::cullFlags (bits 0..4 already assigned):
    static constexpr U32 kGpuCullFlagStaticShadowCaster  = (1u << 5u); // 32u: static arena caster cached in 4-cascade static shadow map
    static constexpr U32 kGpuCullFlagDynamicShadowCaster = (1u << 6u); // 64u: rigged/impostor/moving caster drawn in dynamic CSM overlay

    // Wave C: GPU-driven Pass_ShadowCSM ExecuteIndirect classification bits in FiredodoGpuCullBounds::cullFlags
    // (bits 0..6 already assigned above; bits 7..15 reserved for GPU CSM indirect classification;
    // bit 16: kCullFlagSkipMainIndirect; bits 17..20: kCullFlagShadowMapsWithoutMask).
    static constexpr U32 kCullFlagShadowEligible         = (1u << 7u);  // 128u: eligible CSM shadow caster
    static constexpr U32 kCullFlagShadowAlphaMask        = (1u << 8u);  // 256u: uses bindlessShadowAlphaMaskPso
    static constexpr U32 kCullFlagShadowEffectiveDynamic = (1u << 9u);  // 512u: dynamic/skinned/moving-static overlay caster
    static constexpr U32 kCullFlagShadowRigged           = (1u << 10u); // 1024u: rigged/avatar caster (rigged distance/cascade limits)
    static constexpr U32 kCullFlagShadowSelfOrNear3D     = (1u << 11u); // 2048u: rigged-material flag 128u (hair/near-3D alpha rules)
    static constexpr U32 kCullFlagShadowHasLocalCenter   = (1u << 12u); // 4096u: draw.hasLocalCenter (exact small-caster & dynamic cull parity)
    static constexpr U32 kCullFlagShadowHasFiniteBounds  = (1u << 13u); // 8192u: minCamRel/maxCamRel hold valid shadow bounds
    static constexpr U32 kCullFlagShadowArenaShift       = 14u;         // bits 14..15: actual shadow arena (0=Dynamic, 1=Static, 2=GpuSkinned)
    static constexpr U32 kCullFlagShadowArenaMask        = (3u << 14u); // 0x0000C000u
    static constexpr U32 kCullFlagShadowAllBitsMask      =
        kCullFlagShadowEligible |
        kCullFlagShadowAlphaMask |
        kCullFlagShadowEffectiveDynamic |
        kCullFlagShadowRigged |
        kCullFlagShadowSelfOrNear3D |
        kCullFlagShadowHasLocalCenter |
        kCullFlagShadowHasFiniteBounds |
        kCullFlagShadowArenaMask;
    static_assert((kCullFlagShadowAllBitsMask & 0x7Fu) == 0u,
        "CSM shadow cullFlags bits must not collide with bits 0..6");
    static_assert(
        (kCullFlagShadowEligible +
         kCullFlagShadowAlphaMask +
         kCullFlagShadowEffectiveDynamic +
         kCullFlagShadowRigged +
         kCullFlagShadowSelfOrNear3D +
         kCullFlagShadowHasLocalCenter +
         kCullFlagShadowHasFiniteBounds +
         kCullFlagShadowArenaMask) == kCullFlagShadowAllBitsMask,
        "CSM shadow cullFlags bits must be pairwise disjoint");

    constexpr U32 firedodoPackShadowArenaCullFlag(U32 arenaMode) noexcept
    {
        return (arenaMode & 3u) << kCullFlagShadowArenaShift;
    }

    // metaPacked[2] bit layout:
    //   bits 31..30 : arenaMode (0=dynamic, 1=static arena, 2=GPU skinned)
    //   bit 29      : kGpuMeta2DynamicShadowCasterBit (moving/attachment static-arena draw excluded from static bake)
    //   bit 28      : kGpuMeta2AvatarAttachmentBit (unrigged/flexi avatar attachment — never ground/roof for weather)
    //   bits 27..0  : kGpuMeta2SkinnedBaseVertMask
    static constexpr U32 kGpuMeta2DynamicShadowCasterBit = (1u << 29u); // 536870912u
    static constexpr U32 kGpuMeta2AvatarAttachmentBit    = (1u << 28u); // 268435456u
    static constexpr U32 kGpuMeta2SkinnedBaseVertMask    = 0x0FFFFFFFu; // 268435455u
    static_assert((kGpuMeta2DynamicShadowCasterBit & kGpuMeta2AvatarAttachmentBit) == 0u,
        "metaPacked[2] dynamic shadow bit must not overlap avatar attachment bit");
    static_assert(((kGpuMeta2DynamicShadowCasterBit | kGpuMeta2AvatarAttachmentBit) & kGpuMeta2SkinnedBaseVertMask) == 0u,
        "metaPacked[2] flag bits must not overlap skinnedBaseVert");
    static_assert(((kGpuMeta2DynamicShadowCasterBit | kGpuMeta2AvatarAttachmentBit) >> 30u) == 0u,
        "metaPacked[2] flag bits must not overlap arenaMode");
    static_assert((kGpuMeta2SkinnedBaseVertMask >> 30u) == 0u,
        "metaPacked[2] skinnedBaseVert must not overlap arenaMode");

    // Bound at SRV slot kDirectNativeRegionWaterTableSrvSlot (8228u) as StructuredBuffer<FiredodoGpuRegionWaterEntry>.
    // Coordinates are in agent-world space (matching curReg->getOriginAgent() and worldPosCamRel + cameraOrigin).
    struct alignas(16) FiredodoGpuRegionWaterEntry
    {
        // .xy = regionOriginAgentXY (meters), .z = regionWidthX (>= 256.0f), .w = regionWidthY (>= 256.0f)
        float regionOriginAndSize[4]{0.0f, 0.0f, 256.0f, 256.0f};
        // .x = waterHeightZ (agent-world meters), .y = waterHeightCamRelZ (waterHeightZ - cameraOrigin.z),
        // .z = validFlag (1.0f active, 0.0f unused), .w = cameraUnderwaterInRegion (1.0f if camZ < waterHeightZ && !camInWaterExclusion)
        float waterLevelAndFlags[4]{20.0f, 0.0f, 0.0f, 0.0f};
    };
    static_assert(sizeof(FiredodoGpuRegionWaterEntry) == 32u, "FiredodoGpuRegionWaterEntry must be 32B");
    static_assert(sizeof(FiredodoGpuRegionWaterEntry) % 16u == 0u);

    inline float firedodoResolveAgentRegionWaterHeight(
        std::span<const FiredodoGpuRegionWaterEntry> entries,
        float agentWorldX,
        float agentWorldY,
        float fallbackWaterHeightZ) noexcept
    {
        for (const auto& e : entries)
        {
            if (e.waterLevelAndFlags[2] <= 0.5f)
            {
                continue;
            }
            const float ox = e.regionOriginAndSize[0];
            const float oy = e.regionOriginAndSize[1];
            const float wx = e.regionOriginAndSize[2];
            const float wy = e.regionOriginAndSize[3];
            if (agentWorldX >= ox && agentWorldX < (ox + wx) &&
                agentWorldY >= oy && agentWorldY < (oy + wy))
            {
                return e.waterLevelAndFlags[0];
            }
        }
        return fallbackWaterHeightZ;
    }

    // Bound at SRV slot kDirectNativeDrawTexMatrixSrvSlot (8229u) as StructuredBuffer<FiredodoGpuDrawTexMatrix2x3>.
    // Transforms base mesh UV (u, v) via:
    //   u' = uv.x * rowU[0] + uv.y * rowU[1] + rowU[2];
    //   v' = uv.x * rowV[0] + uv.y * rowV[1] + rowV[2];
    struct alignas(16) FiredodoGpuDrawTexMatrix2x3
    {
        float rowU[4]{1.0f, 0.0f, 0.0f, 0.0f};
        float rowV[4]{0.0f, 1.0f, 0.0f, 0.0f};
    };
    static_assert(sizeof(FiredodoGpuDrawTexMatrix2x3) == 32u, "FiredodoGpuDrawTexMatrix2x3 must be 32B");
    static_assert(sizeof(FiredodoGpuDrawTexMatrix2x3) % 16u == 0u);

    // Round 121 (Alternativ B): 128-slot (4096x4096x16 growing dynamically 1..16 slices,
    // 2x4 = 8 high-res 2048x1024 13-view hemisphere tiles/slice) Impostor Atlas with sRGB Albedo RTV/SRV.
    static constexpr U32 kFiredodoAvatarImpostorMaxSlots = 128u;
    static constexpr U32 kFiredodoAvatarImpostorAnglesPerSlot = 13u;
    static constexpr U32 kFiredodoAvatarImpostorTileWidth = 2048u;
    static constexpr U32 kFiredodoAvatarImpostorTileHeight = 1024u;
    static constexpr U32 kFiredodoAvatarImpostorAtlasWidth = 4096u;
    static constexpr U32 kFiredodoAvatarImpostorAtlasHeight = 4096u;
    static constexpr U32 kFiredodoAvatarImpostorAtlasSlices = 16u;
    static constexpr U32 kFiredodoAvatarImpostorTilesPerRow = 2u;
    static constexpr U32 kFiredodoAvatarImpostorTilesPerCol = 4u;
    static constexpr U32 kFiredodoAvatarImpostorSlotsPerSlice = 8u;
    static constexpr U32 kFiredodoAvatarImpostorSlotMask = kFiredodoAvatarImpostorMaxSlots - 1u;
    static constexpr U32 kFiredodoAvatarImpostorSliceMask = kFiredodoAvatarImpostorAtlasSlices - 1u;
    static constexpr U32 kFiredodoAvatarImpostorMaxBakesPerFrame = 8u;
    static_assert(kFiredodoAvatarImpostorTilesPerRow * kFiredodoAvatarImpostorTileWidth == kFiredodoAvatarImpostorAtlasWidth);
    static_assert(kFiredodoAvatarImpostorTilesPerCol * kFiredodoAvatarImpostorTileHeight == kFiredodoAvatarImpostorAtlasHeight);
    static_assert(kFiredodoAvatarImpostorTilesPerRow * kFiredodoAvatarImpostorTilesPerCol == kFiredodoAvatarImpostorSlotsPerSlice);
    static_assert(kFiredodoAvatarImpostorSlotsPerSlice * kFiredodoAvatarImpostorAtlasSlices == kFiredodoAvatarImpostorMaxSlots);

    static constexpr DXGI_FORMAT kFiredodoAvatarImpostorAlbedoResourceFormat = DXGI_FORMAT_R8G8B8A8_TYPELESS;
    static constexpr DXGI_FORMAT kFiredodoAvatarImpostorAlbedoRtvFormat      = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    static constexpr DXGI_FORMAT kFiredodoAvatarImpostorAlbedoSrvFormat      = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    static constexpr DXGI_FORMAT kFiredodoAvatarImpostorNormalFormat         = DXGI_FORMAT_R8G8B8A8_UNORM;

    constexpr void firedodoDecodeAvatarImpostorAtlasSlot(
        U32 atlasSlot,
        U32& outSliceIdx,
        U32& outTilePxX,
        U32& outTilePxY) noexcept
    {
        const U32 slot = atlasSlot & kFiredodoAvatarImpostorSlotMask;
        outSliceIdx = (slot >> 3u) & kFiredodoAvatarImpostorSliceMask;
        const U32 localIdx = slot & (kFiredodoAvatarImpostorSlotsPerSlice - 1u);
        const U32 col = localIdx & (kFiredodoAvatarImpostorTilesPerRow - 1u);
        const U32 row = (localIdx >> 1u) & (kFiredodoAvatarImpostorTilesPerCol - 1u);
        outTilePxX = col * kFiredodoAvatarImpostorTileWidth;
        outTilePxY = row * kFiredodoAvatarImpostorTileHeight;
    }

    inline constexpr U32 firedodoComputeRequiredImpostorAtlasSlices(U32 maxActiveSlot) noexcept
    {
        const U32 clampedSlot = (maxActiveSlot < kFiredodoAvatarImpostorMaxSlots)
            ? maxActiveSlot
            : (kFiredodoAvatarImpostorMaxSlots - 1u);
        const U32 needed = (clampedSlot / kFiredodoAvatarImpostorSlotsPerSlice) + 1u;
        return (needed < 1u) ? 1u
            : ((needed > kFiredodoAvatarImpostorAtlasSlices) ? kFiredodoAvatarImpostorAtlasSlices : needed);
    }

    inline bool firedodoImpostorAtlasGrowingEnabled() noexcept
    {
        static const bool sEnabled = []() noexcept -> bool {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool on = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_IMPOSTOR_ATLAS_GROWING") == 0 && raw != nullptr)
            {
                on = !(raw[0] == '0' && raw[1] == '\0') &&
                     _stricmp(raw, "false") != 0 &&
                     _stricmp(raw, "off") != 0;
                std::free(raw);
            }
            return on;
#else
            const char* raw = std::getenv("FIREDODO_D3D12_IMPOSTOR_ATLAS_GROWING");
            if (!raw || raw[0] == '\0') return true;
            return !(raw[0] == '0' && raw[1] == '\0');
#endif
        }();
        return sEnabled;
    }

    static constexpr std::uint8_t kFiredodoImpostorFlagUnlitJellyDoll = (1u << 0u);
    static constexpr std::uint8_t kFiredodoImpostorFlagCastsShadow = (1u << 1u);
    static constexpr std::uint8_t kFiredodoImpostorFlagInvertBayerDither = (1u << 2u);

    static constexpr U32 kFiredodoImpostorBakePassFlagUnlitJellyDoll = 4096u;
    static constexpr U32 kFiredodoImpostorBakePassFlagSoftAlpha = 8192u;

    struct FiredodoAvatarImpostorBakeJob
    {
        std::uint32_t atlasSlot = 0u;          // 0..255 (slice = (slot >> 6) & 3, col = slot & 7, row = (slot >> 3) & 7)
        std::uint32_t bakeEpoch = 0u;          // >0 epoch marked valid once GPU bake records
        std::uint64_t avatarUuidLo = 0u;
        std::uint64_t avatarUuidHi = 0u;
        float boundsCenterWorld[3]{0.0f, 0.0f, 0.0f};
        float bakeCamOriginWorld[3]{0.0f, 0.0f, 0.0f};
        float bakeCamUpWorld[3]{0.0f, 0.0f, 1.0f};
        float halfWidth = 0.65f;
        float halfHeight = 1.15f;
        float baseYawRad = 0.0f;
        std::uint32_t firstBakeDraw = 0u;      // start index in impostorBakeDraws
        std::uint32_t bakeDrawCount = 0u;      // draw count in impostorBakeDraws
        std::uint8_t isUnlitJellyDoll = 0u;
        std::uint8_t hasUnreadyTextures = 0u;
        std::uint8_t hasIncompleteBake = 0u;   // 1u if LOD0 mesh/attachment/rigged slice or baked texture was unready
        std::uint8_t reserved = 0u;
    };

    // Shared lock-free per-slot incomplete mesh/slice flag written by core/scene when hasIncompleteBake != 0.
    inline std::array<std::atomic<std::uint8_t>, kFiredodoAvatarImpostorMaxSlots> sImpostorSlotIncompleteMeshesOrSlices{};

    struct FiredodoAvatarImpostorBillboardItem
    {
        std::uint32_t atlasSlot = 0u;          // 0..255
        std::uint32_t bakeEpoch = 0u;
        float centerWorld[3]{0.0f, 0.0f, 0.0f};
        float prevCenterWorld[3]{0.0f, 0.0f, 0.0f};
        float halfWidth = 0.65f;
        float halfHeight = 1.15f;
        float avatarYawRad = 0.0f;
        float tintRGBA[4]{1.0f, 1.0f, 1.0f, 1.0f};
        std::uint8_t ditherCoverage255 = 255u; // 0 or 255 = solid; 1..254 = 4x4 Bayer cross-fade coverage
        std::uint8_t invertBayerDither = 1u;   // 1 = complementary impostor mask (keep bayer >= 1 - cov)
        std::uint8_t flags = 0u;               // kFiredodoImpostorFlagUnlitJellyDoll | kFiredodoImpostorFlagCastsShadow
        std::uint8_t reserved = 0u;
    };

    struct alignas(16) FiredodoAvatarImpostorGpuInstance
    {
        float centerCamRelAndHalfW[4]{0.0f, 0.0f, 0.0f, 0.65f};     // xyz = centerWorld - currCamOrigin, w = halfWidth
        float prevCenterCamRelAndHalfH[4]{0.0f, 0.0f, 0.0f, 1.15f}; // xyz = prevCenterWorld - currCamOrigin, w = halfHeight
        float tintRGBA[4]{1.0f, 1.0f, 1.0f, 1.0f};
        std::uint32_t atlasSlot = 0u;
        float avatarYawRad = 0.0f;
        std::uint32_t packedFlagsAndDither = 0u; // bits 0..7 = flags, bits 23..30 = ditherCoverage255, bit 31 = invertBayerDither
        std::uint32_t pad0 = 0u;
    };
    static_assert(sizeof(FiredodoAvatarImpostorGpuInstance) == 64u, "FiredodoAvatarImpostorGpuInstance must be 64B");

    // Fas 18 (#359): Shared GPU BCn Mip Pyramid & BC1/BC3/BC5 Compute Encoder Contract (core <-> shaders <-> viewer).
    static constexpr std::uint32_t kGpuBcnModeFlagFlipY                        = 0x0001u;
    static constexpr std::uint32_t kGpuBcnModeFlagNormalMapBc5                 = 0x0002u;
    static constexpr std::uint32_t kGpuBcnModeFlagAlphaWeightedRgb             = 0x0004u;
    static constexpr std::uint32_t kGpuBcnModeFlagCutoutMaskPreserveCoverage   = 0x0008u; // isCutoutMask coverage-preserving mip + RGB preserve
    static constexpr std::uint32_t kGpuBcnModeFlagAlphaOnly1Ch                 = 0x0010u;
    static constexpr std::uint32_t kGpuBcnModeFlagKaiserSharpen                = 0x0020u;
    static constexpr std::uint32_t kGpuBcnModeFlagPreserveZeroAlphaNonBlackRgb = 0x0040u; // preserve non-zero RGB on a==0 color-key/fringe texels
    static constexpr std::uint32_t kGpuBcnModeFlagNoFaintAlphaRamp             = 0x0080u;
    static constexpr std::uint32_t kGpuBcnModeFlagSrgbGamma                    = 0x0100u;
    static constexpr std::uint32_t kGpuBcnModeFlagSwizzleAgToRg                = 0x0200u;

    struct alignas(16) FiredodoGpuBcnDispatchCB
    {
        std::uint32_t srcWidth = 1u;
        std::uint32_t srcHeight = 1u;
        std::uint32_t dstWidth = 1u;
        std::uint32_t dstHeight = 1u;
        std::uint32_t srcByteOffset = 0u;
        std::uint32_t dstByteOffset = 0u;
        std::uint32_t dstRowPitch = 0u;
        std::uint32_t modeFlags = 0u;
        std::uint32_t srcComponents = 4u;
        std::uint32_t blockBytes = 16u;
        float alphaCutoff = 0.5f;        // Cutout coverage threshold in (0..1) for isCutoutMask; 0.0f defaults to 0.5f
        std::uint32_t mipLevel = 0u;     // 1-based destination mip index for progressive coverage scaling
        std::uint32_t pad2 = 0u;
        std::uint32_t pad3 = 0u;
        std::uint32_t pad4 = 0u;
        std::uint32_t pad5 = 0u;
    };
    static_assert(sizeof(FiredodoGpuBcnDispatchCB) == 64u, "FiredodoGpuBcnDispatchCB must be 64B");
    static_assert(sizeof(FiredodoGpuBcnDispatchCB) % 16u == 0u);

    static constexpr U16 kFiredodoDiskBcnCacheEncoderRevision      = 4u;
    static constexpr U8  kFiredodoBcnMetaFlagHasAlphaMaskPixels       = 0x01u;
    static constexpr U8  kFiredodoBcnMetaFlagIsFullyTransparentTex    = 0x02u;
    static constexpr U8  kFiredodoBcnMetaFlagHasSemiTransparentPixels = 0x04u;

    // Fas 18 (#358): Shared GPU Compute Skinning & Rigged/Skinned Arena Compaction Contract (scene <-> core <-> shaders).
    static constexpr std::uint32_t kFiredodoSkinJobFlagUsePrevPalette = (1u << 0u); // job.flags bit 0: 1=blend prevBonePalette, 0=copy curr->prev
    static constexpr std::uint32_t kFiredodoSkinJobFlagSettlePrevOnly = (1u << 1u); // job.flags bit 1: fast copy resident curr pos -> prev pos
    static constexpr std::uint32_t kFiredodoSkinCsFlagNoPrevPalette   = (1u << 1u); // root const gFlags bit 1 (2u)
    static constexpr std::uint32_t kFiredodoSkinCsFlagSubJob2DGrid    = (1u << 2u); // root const gFlags bit 2 (4u)

    struct alignas(16) FiredodoGpuRiggedBindVertex64
    {
        float pos[3]{0.0f, 0.0f, 0.0f};
        std::uint32_t colorPacked = 0xFFFFFFFFu;
        float norm[3]{0.0f, 0.0f, 1.0f};
        std::uint32_t jointsPacked = 0u;
        float uv[2]{0.0f, 0.0f};
        std::uint32_t pad[2]{0u, 0u};
        float weights[4]{1.0f, 0.0f, 0.0f, 0.0f};
    };
    static_assert(sizeof(FiredodoGpuRiggedBindVertex64) == 64u, "FiredodoGpuRiggedBindVertex64 must be 64B");
    static_assert(sizeof(FiredodoGpuRiggedBindVertex64) % 16u == 0u);

    struct alignas(16) FiredodoGpuSkinJob32
    {
        std::uint32_t bindBaseVert = 0u;
        std::uint32_t vertexCount = 0u;
        std::uint32_t outSkinnedBaseVert = 0u;
        std::uint32_t currPaletteRowOffset = 0u;
        std::uint32_t prevPaletteRowOffset = 0u;
        std::uint32_t maxPaletteJoints = 0u;
        std::uint32_t flags = 0u;
        std::uint32_t pad1 = 0u;
    };
    static_assert(sizeof(FiredodoGpuSkinJob32) == 32u, "FiredodoGpuSkinJob32 must be 32B");
    static_assert(sizeof(FiredodoGpuSkinJob32) % 16u == 0u);

    inline std::atomic<bool> sRiggedArenaShrinkRequested{false};
    inline std::atomic<std::uint32_t> sRiggedArenaLiveVertsHint{0u};
    inline std::atomic<std::uint32_t> sRiggedArenaLiveIndicesHint{0u};
    inline std::atomic<std::uint32_t> sSkinnedArenaLiveVertsHint{0u};
    inline std::atomic<bool> sStaticArenaShrinkRequested{false};
    inline std::atomic<std::uint32_t> sStaticArenaLiveVertsHint{0u};
    inline std::atomic<std::uint32_t> sStaticArenaLiveIndicesHint{0u};

    // Fas 19 (P0.1): Lock-free CPU -> GPU arena shrink handshakes between cutover_scene.cpp and cutover_core.cpp.
    inline void firedodoRequestRiggedArenaGpuShrink(
        std::uint32_t liveBindVertsHint,
        std::uint32_t liveIndicesHint,
        std::uint32_t liveSkinnedVertsHint) noexcept
    {
        sRiggedArenaLiveVertsHint.store(liveBindVertsHint, std::memory_order_relaxed);
        sRiggedArenaLiveIndicesHint.store(liveIndicesHint, std::memory_order_relaxed);
        sSkinnedArenaLiveVertsHint.store(liveSkinnedVertsHint, std::memory_order_relaxed);
        sRiggedArenaShrinkRequested.store(true, std::memory_order_release);
    }

    inline bool firedodoConsumeRiggedArenaGpuShrinkRequest(
        std::uint32_t* outLiveBindVertsHint = nullptr,
        std::uint32_t* outLiveIndicesHint = nullptr,
        std::uint32_t* outLiveSkinnedVertsHint = nullptr) noexcept
    {
        if (!sRiggedArenaShrinkRequested.exchange(false, std::memory_order_acq_rel))
        {
            return false;
        }
        if (outLiveBindVertsHint)
        {
            *outLiveBindVertsHint = sRiggedArenaLiveVertsHint.load(std::memory_order_relaxed);
        }
        if (outLiveIndicesHint)
        {
            *outLiveIndicesHint = sRiggedArenaLiveIndicesHint.load(std::memory_order_relaxed);
        }
        if (outLiveSkinnedVertsHint)
        {
            *outLiveSkinnedVertsHint = sSkinnedArenaLiveVertsHint.load(std::memory_order_relaxed);
        }
        return true;
    }

    inline void firedodoRequestStaticArenaGpuShrink(
        std::uint32_t liveVertsHint,
        std::uint32_t liveIndicesHint) noexcept
    {
        sStaticArenaLiveVertsHint.store(liveVertsHint, std::memory_order_relaxed);
        sStaticArenaLiveIndicesHint.store(liveIndicesHint, std::memory_order_relaxed);
        sStaticArenaShrinkRequested.store(true, std::memory_order_release);
    }

    inline bool firedodoConsumeStaticArenaGpuShrinkRequest(
        std::uint32_t* outLiveVertsHint = nullptr,
        std::uint32_t* outLiveIndicesHint = nullptr) noexcept
    {
        if (!sStaticArenaShrinkRequested.exchange(false, std::memory_order_acq_rel))
        {
            return false;
        }
        if (outLiveVertsHint)
        {
            *outLiveVertsHint = sStaticArenaLiveVertsHint.load(std::memory_order_relaxed);
        }
        if (outLiveIndicesHint)
        {
            *outLiveIndicesHint = sStaticArenaLiveIndicesHint.load(std::memory_order_relaxed);
        }
        return true;
    }

    struct D3D12CachedWorldTexture
    {
        LLHandle<LLViewerTexture> handle;
        U64 key = 0u;
    };

    struct D3D12CachedStaticSubBatch
    {
        U32 textureListIndex = 0u;
        U32 firstIndexInSlice = 0u;
        U32 indexCount = 0u;
        D3D12CachedWorldTexture cachedTex;
        U32 cachedTexSlot = 2u;
        bool cachedIsFullyTransparent = false;
        bool cachedIsAlphaMasked = false;
        std::array<float, 3> subMinE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> subMaxE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localCenterOffset{0.0f, 0.0f, 0.0f};
        std::array<float, 3> cachedWorldHalfExtents{0.0f, 0.0f, 0.0f};
        bool hasCachedWorldBox = false;
        std::uint8_t maxGlow255 = 0u;
        bool hasVertexGlowData = false;
    };

    struct D3D12CachedStaticVboSlice
    {
        const void* mappedVertsPtr = nullptr;
        const void* mappedIdxPtr = nullptr;
        std::uint64_t contentHash = 0u;
        std::uint64_t cachedUvXformHash = 0u;
        std::array<float, 12> cachedPbrRoleUvBasis{};
        U32 uvXformChangeCount = 0u;
        std::array<float, 3> refOrigin{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localMinE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localMaxE{0.0f, 0.0f, 0.0f};
        std::array<float, 3> localCenterOffset{0.0f, 0.0f, 0.0f};
        std::array<float, 3> cachedWorldHalfExtents{0.0f, 0.0f, 0.0f};
        bool hasCachedWorldBox = false;
        bool isPbrSurface = false;
        U32 vStart = 0u;
        U32 vEnd = 0u;
        U32 vCount = 0u;
        U32 iOffset = 0u;
        U32 iCount = 0u;
        U32 emittedIndexCount = 0u;
        std::uint8_t maxVertAlpha = 255u;
        bool hasColor = false;
        D3D12CachedWorldTexture cachedPrimaryTex;
        D3D12CachedWorldTexture cachedNormalTex;
        D3D12CachedWorldTexture cachedOrmTex;
        D3D12CachedWorldTexture cachedEmissiveTex;
        U32 cachedTexSlot = 2u;
        U32 cachedNormalTexSlot = 0u;
        U32 cachedOrmTexSlot = 0u;
        U32 cachedEmissiveTexSlot = 0u;
        bool cachedIsFullyTransparent = false;
        bool cachedIsAlphaMasked = false;
        bool cachedGeomFurShell = false;
        firedodo_d3d12_fur_shell_class::FurShellTier cachedGeomFurShellTier =
            firedodo_d3d12_fur_shell_class::FurShellTier::FineKnit;
        std::shared_ptr<const firedodo_d3d12_fur_shell_class::FurShellCollapseData> cachedFurShellCollapse;
        U32 cachedMaterialFlags = 0u;
        U32 cachedPipelineKind = 0u;
        float cachedAlphaCutoff = 0.0f;
        float cachedNormScaleU = 1.0f;
        float cachedNormScaleV = 1.0f;
        std::array<float, 4> cachedBaseColor{1.0f, 1.0f, 1.0f, 1.0f};
        std::array<float, 4> cachedMaterialParams{0.65f, 0.05f, 0.0f, 0.0f};
        std::array<float, 4> cachedPbrEmissiveRgb{};
        std::array<float, 16> cachedModelMat{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        const float* lastModelMatPtr = nullptr;
        U32 lastValidatedFrame = 0u;
        bool hasCachedModelMat = false;
        std::vector<D3D12NativeSceneVertex> localVerts;
        std::vector<U32> localIndices;
        std::vector<D3D12CachedStaticSubBatch> subBatches;
        U64 arenaGeneration = 0u;
        S32 arenaBaseVert = 0;
        U32 arenaFirstIdx = 0u;
        U32 arenaShadowFirstIdx = 0u;
        U32 arenaShadowIdxCount = 0u;
        U64 lastUsedFrame = 0u;
    };

    struct D3D12DeferredReleaseEntry
    {
        IUnknown* resource = nullptr;
        U64 retireFenceValue = 0u;
        U64 estimatedBytes = 0u;
        // Nonzero only for world textures. UINT64_MAX means the allocation requirement is unknown.
        U64 worldTextureAllocationBytes = 0u;
        // Round 39: a DEFAULT-heap arena buffer only this entry references; when its fence
        // completes it becomes a buffer factory spare instead of being released.
        bool arenaBuffer = false;
    };

    // Round 39: the deferred release entry of a retired arena buffer (see arenaBuffer).
    inline D3D12DeferredReleaseEntry arenaBufferRetireEntry(
        ID3D12Resource* resource, U64 retireFenceValue, U64 estimatedBytes) noexcept
    {
        D3D12DeferredReleaseEntry entry{resource, retireFenceValue, estimatedBytes};
        entry.arenaBuffer = true;
        return entry;
    }

    struct D3D12MemoryAccountingStats
    {
        U64 processPrivateCommitBytes = 0u;
        U64 peakProcessPrivateCommitBytes = 0u;
        U64 processWorkingSetBytes = 0u;
        U64 peakProcessWorkingSetBytes = 0u;
        U64 dxgiLocalUsageBytes = 0u;
        U64 dxgiLocalBudgetBytes = 0u;
        U64 peakDxgiLocalUsageBytes = 0u;
        U64 dxgiNonLocalUsageBytes = 0u;
        U64 dxgiNonLocalBudgetBytes = 0u;
        U64 peakDxgiNonLocalUsageBytes = 0u;

        U64 texCpuStagingBytes = 0u;
        U64 peakTexCpuStagingBytes = 0u;
        U32 texCpuStagingCount = 0u;

        U64 texUploadHeapBytes = 0u;
        U64 peakTexUploadHeapBytes = 0u;
        U32 texUploadHeapCount = 0u;

        U64 texGpuDefaultBytes = 0u;
        U64 peakTexGpuDefaultBytes = 0u;
        U32 liveTexturesCount = 0u;
        U32 peakLiveTexturesCount = 0u;

        U64 meshCpuSliceCacheBytes = 0u;
        U64 peakMeshCpuSliceCacheBytes = 0u;
        U32 meshCpuSliceCount = 0u;
        U64 meshCpuRiggedCacheBytes = 0u;
        U32 meshCpuRiggedSliceCount = 0u;

        U64 meshCpuDynamicBytes = 0u;
        U64 peakMeshCpuDynamicBytes = 0u;

        U64 meshUploadHeapBytes = 0u;
        U64 peakMeshUploadHeapBytes = 0u;
        U32 meshUploadBufferCount = 0u;

        U64 meshGpuStaticArenaCapBytes = 0u;
        U64 meshGpuStaticArenaUsedBytes = 0u;
        U64 peakMeshGpuStaticArenaCapBytes = 0u;

        U64 cbvUploadHeapBytes = 0u;
        U64 renderTargetAndDepthBytes = 0u;
        U64 peakRenderTargetAndDepthBytes = 0u;
        U32 renderTargetCount = 0u;

        U32 liveD3D12ResourcesCount = 0u;
        U32 peakLiveD3D12ResourcesCount = 0u;
        U32 liveDescriptorsCount = 0u;
        U32 psoCount = 0u;
        U32 rootSigCount = 0u;

        U32 deferredReleaseCount = 0u;
        U32 peakDeferredReleaseCount = 0u;
        U64 deferredReleaseBytes = 0u;
        U64 peakDeferredReleaseBytes = 0u;
        U64 totalResourcesReleased = 0u;
        U64 totalBytesReleased = 0u;

        U64 openGlTextureBytes = 0u;
        U64 openGlRawImageBytes = 0u;
        U64 openGlVboAllocatedBytes = 0u;
    };

    struct D3D12Step2aResolutionProfile
    {
        bool enabled = false;
        U32 pendingDraws = 0u;
        U32 workerChunks = 0u;
        U32 workerHits = 0u;
        U32 sequentialDraws = 0u;
        U32 textureResolves = 0u;
        U32 rawAdmissionAttempts = 0u;
        U64 rawInputBytesOffered = 0u;
        U32 staticSlicesBuilt = 0u;
        double workerJoinMs = 0.0;
        double sequentialDrawMs = 0.0;
        double textureResolveMs = 0.0;
        double rawAdmissionMs = 0.0;
        double staticSliceBuildMs = 0.0;
    };

    struct D3D12FramePerfStats
    {
        double cpuSceneHarvestMs = 0.0;
        double cpuGeomPreHarvestMs = 0.0;
        double cpuHarvestPre2aMs = 0.0;
        double cpuHarvestPost2cMs = 0.0;
        double cpuStep2aMs = 0.0;
        double cpuStep2aCandidateCollectionMs = 0.0;
        double cpuStep2aSortMs = 0.0;
        double cpuStep2aDrawResolutionMs = 0.0;
        double cpuStep2aPickAndRetainedMs = 0.0;
        D3D12Step2aResolutionProfile step2aResolutionProfile;
        double cpuStep2bMs = 0.0;
        double cpuStep2bAvatarMs = 0.0;
        double cpuStep2bAvRiggedMapMs = 0.0;
        double cpuStep2bAvCrowdMs = 0.0;
        double cpuStep2bAvArenaMs = 0.0;
        double cpuStep2bOctreeMs = 0.0;
        double cpuStep2bOctCandMs = 0.0;
        double cpuStep2bOctParMs = 0.0;
        double cpuStep2bOctCommitMs = 0.0;
        double cpuStep2bOctCaptureMs = 0.0;
        double cpuStep2cMs = 0.0;
        double cpuVertexUploadMs = 0.0;
        double cpuTexUploadRecordMs = 0.0;
        double cpuCommandRecordMs = 0.0;
        double cpuFenceWaitMs = 0.0;
        double cpuDxrCallbackMs = 0.0;
        double cpuRrEvalMs = 0.0;
        double cpuRecordPureMs = 0.0;
        double gpuTotalFrameMs = 0.0;
        double gpuShadowPassMs = 0.0;
        double gpuPlanarMirrorMs = 0.0;
        double gpuOpaquePassMs = 0.0;
        double gpuAlphaPassMs = 0.0;
        double gpuAlphaPrepMs = 0.0;
        double gpuAlphaDrawMs = 0.0;
        double gpuAlphaPpllFirstMs = 0.0;
        double gpuCopyUploadMs = 0.0;
        double gpuPrepassMs = 0.0;
        double gpuHiZCullMs = 0.0;
        double gpuGtaoMs = 0.0;
        double gpuOpaqueLitMs = 0.0;
        double gpuOpaqueLitPureMs = 0.0;
        double gpuOpaqueLitMaskMs = 0.0;
        double gpuOpaqueLitSkyMs = 0.0;
        double gpuWaterMs = 0.0;
        double gpuEpilogueMs = 0.0;
        double gpuEpiloguePostMs = 0.0;
        double gpuSkinGfxMs = 0.0;
        double gpuImpostorBakeMs = 0.0;
        double gpuDxrAsMs = 0.0;
        double gpuDxrTraceMs = 0.0;
        double gpuDxrRestirMs = 0.0;
        double gpuDxrDenoiseMs = 0.0;
        double gpuDxrRadCacheMs = 0.0;
        double gpuDxrWaterRtMs = 0.0;
        double gpuDxrRestirGiMs = 0.0;
        double gpuDxrHandDenoiseMs = 0.0;
        double gpuDxrCompositeMs = 0.0;
        double gpuDlssRrMs = 0.0;
        double gpuDlssSrMs = 0.0;
        U32    gpuImpostorBakesSubmitted = 0u;
        double gpuAsyncComputePreGfxMs = 0.0;
        double gpuAsyncComputeEpilogueMs = 0.0;
        double gpuAsyncCopyQueueMs = 0.0;
        double gpuAsyncComputeDirectOverlapMs = 0.0;
        double gpuAsyncCopyDirectOverlapMs = 0.0;
        bool gpuClockCalibrationValid = false;
        bool gpuCopyClockCalibrationValid = false;
        U32 drawIndexedCount = 0u;
        U32 drawInstancedCount = 0u;
        U32 shadowDrawCount = 0u;
        U32 shadowCulledCount = 0u;
        U32 psoSwitchCount = 0u;
        U32 heapSwitchCount = 0u;
        U32 rootDescTableCalls = 0u;
        U32 redundantDescTableSkipped = 0u;
        U32 resourceBarrierCalls = 0u;
        U32 resourceTransitionsCount = 0u;
        U32 executeCommandListsCount = 0u;
        U32 cpuFenceWaitCount = 0u;
        U32 textureKeyRejectChecks = 0u;
        U32 staticDrawsFromArena = 0u;
        U32 dynamicDrawsUploaded = 0u;
        U32 gpuSkinSubJobsDispatched = 0u;
        U32 gpuSkinVertsDispatched = 0u;
        U32 gpuSkinPoseCacheHits = 0u;
        U64 dynamicBytesUploaded = 0u;
        U64 staticArenaBytesUploaded = 0u;
        U64 riggedArenaBytesUploaded = 0u;
        U64 textureBytesUploaded = 0u;
        U32 step2bOctBatchHit = 0u;
        U32 step2bOctMissReasonMask = 0u;
        U32 step2bOctCaptureSkipped = 0u;
        U32 step2bOctSortedCount = 0u;
        U32 step2aRetainedCaptures = 0u;
        bool   indirectActiveThisFrame = false;
        double cpuStateSortTotalMs = 0.0;
        double cpuStateSortDrawableGroupsMs = 0.0;
        double cpuStateSortBridgesMs = 0.0;
        double cpuStateSortVisibleGroupsMs = 0.0;
        double cpuStateSortVisibleDrawablesMs = 0.0;
        double cpuStateSortPostQMs = 0.0;
        double cpuStateSortPostDrawableGeomMs = 0.0;
        double cpuStateSortPostPriorityMs = 0.0;
        double cpuStateSortPostMapMs = 0.0;
        double cpuStateSortPostMeshMs = 0.0;
        double cpuEpilogueDlssMs = 0.0;
        double cpuEpiloguePostMs = 0.0;
        double cpuEpilogueUiReplayMs = 0.0;
        double cpuEpilogueUiScanMs = 0.0;
        double cpuEpilogueCompositeMs = 0.0;
        U32    riggedUploadNewCount = 0u;
        U32    riggedUploadGeomCount = 0u;
        U32    riggedUploadBakeCount = 0u;
        U32    riggedUploadAsyncCount = 0u;
        U32    avatarWakesDeferred = 0u;
        U32    ownerHierarchyMode = 0u;
        bool   clusteredLightsActive = false;
        bool   specularAaActive = false;
        double gpuClusterBuildMs = 0.0;
        U32    clusteredNonEmptyCount = 0u;
        U32    clusteredTotalLightRefs = 0u;
        U32    clusteredMaxPerCluster = 0u;
    };

    struct FramePacing300Tracker
    {
        static constexpr std::size_t kWindowSize = 300u;

        struct Summary
        {
            std::size_t n = 0u;
            double avgFps = 0.0;
            double p50 = 0.0;
            double p90 = 0.0;
            double p95 = 0.0;
            double p99 = 0.0;
            double max = 0.0;
            double low1PctFps = 0.0;
            double low01PctFps = 0.0;
            double gpuP50 = 0.0;
            double gpuP95 = 0.0;
            double gpuP99 = 0.0;
            double harvP50 = 0.0;
            double harvP95 = 0.0;
            double harvP99 = 0.0;
            double recP50 = 0.0;
            double recP95 = 0.0;
            double recP99 = 0.0;
            double waitableMs = 0.0;
            double waitableP95 = 0.0;
            double presentMs = 0.0;
            double presentP95 = 0.0;
            double reflexSleepMs = 0.0;
            double reflexSleepP95 = 0.0;
        };

        std::array<double, kWindowSize> presentIntervalMs{};
        std::array<double, kWindowSize> gpuTotalMs{};
        std::array<double, kWindowSize> cpuHarvestMs{};
        std::array<double, kWindowSize> cpuRecordMs{};
        std::array<double, kWindowSize> waitableMs{};
        std::array<double, kWindowSize> presentMs{};
        std::array<double, kWindowSize> reflexSleepMs{};
        std::size_t writeIdx = 0u;
        std::size_t sampleCount = 0u;
        bool hasPrevBoundary = false;
        std::chrono::steady_clock::time_point prevBoundary{};

        void reset() noexcept
        {
            presentIntervalMs.fill(0.0);
            gpuTotalMs.fill(0.0);
            cpuHarvestMs.fill(0.0);
            cpuRecordMs.fill(0.0);
            waitableMs.fill(0.0);
            presentMs.fill(0.0);
            reflexSleepMs.fill(0.0);
            writeIdx = 0u;
            sampleCount = 0u;
            hasPrevBoundary = false;
            prevBoundary = {};
        }

        void recordSample(
            double intervalMs,
            double gpuMs,
            double harvMs,
            double recMs,
            double waitMs,
            double presMs,
            double reflMs) noexcept
        {
            presentIntervalMs[writeIdx] = intervalMs;
            gpuTotalMs[writeIdx] = gpuMs;
            cpuHarvestMs[writeIdx] = harvMs;
            cpuRecordMs[writeIdx] = recMs;
            waitableMs[writeIdx] = waitMs;
            presentMs[writeIdx] = presMs;
            reflexSleepMs[writeIdx] = reflMs;
            writeIdx = (writeIdx + 1u) % kWindowSize;
            if (sampleCount < kWindowSize)
            {
                ++sampleCount;
            }
        }

        void recordBoundary(
            std::chrono::steady_clock::time_point now,
            double gpuMs,
            double harvMs,
            double recMs,
            double waitMs,
            double presMs,
            double reflMs) noexcept
        {
            if (hasPrevBoundary)
            {
                const double intervalMs =
                    std::chrono::duration<double, std::milli>(now - prevBoundary).count();
                recordSample(intervalMs, gpuMs, harvMs, recMs, waitMs, presMs, reflMs);
            }
            prevBoundary = now;
            hasPrevBoundary = true;
        }

        static double percentileSorted(const std::array<double, kWindowSize>& sorted, std::size_t n, double q) noexcept
        {
            if (n == 0u) return 0.0;
            const double rank = std::ceil(q * static_cast<double>(n));
            const std::size_t idx = (rank > 1.0)
                ? std::min<std::size_t>(n - 1u, static_cast<std::size_t>(rank) - 1u)
                : 0u;
            return sorted[idx];
        }

        Summary summarize() const noexcept
        {
            Summary s{};
            s.n = sampleCount;
            if (sampleCount == 0u) return s;

            auto sortLocal = [this](const std::array<double, kWindowSize>& src, std::array<double, kWindowSize>& dst) noexcept -> double {
                double sum = 0.0;
                for (std::size_t i = 0u; i < sampleCount; ++i)
                {
                    dst[i] = src[i];
                    sum += src[i];
                }
                std::sort(dst.begin(), dst.begin() + static_cast<std::ptrdiff_t>(sampleCount));
                return sum / static_cast<double>(sampleCount);
            };

            std::array<double, kWindowSize> tmp{};
            const double meanInterval = sortLocal(presentIntervalMs, tmp);
            s.avgFps = (meanInterval > 0.0) ? (1000.0 / meanInterval) : 0.0;
            s.p50 = percentileSorted(tmp, sampleCount, 0.50);
            s.p90 = percentileSorted(tmp, sampleCount, 0.90);
            s.p95 = percentileSorted(tmp, sampleCount, 0.95);
            s.p99 = percentileSorted(tmp, sampleCount, 0.99);
            s.max = tmp[sampleCount - 1u];

            const std::size_t worstK = std::max<std::size_t>(1u, (sampleCount + 99u) / 100u);
            double worstSum = 0.0;
            for (std::size_t i = sampleCount - worstK; i < sampleCount; ++i)
            {
                worstSum += tmp[i];
            }
            const double worstMean = worstSum / static_cast<double>(worstK);
            s.low1PctFps = (worstMean > 0.0) ? (1000.0 / worstMean) : 0.0;
            s.low01PctFps = (s.max > 0.0) ? (1000.0 / s.max) : 0.0;

            (void)sortLocal(gpuTotalMs, tmp);
            s.gpuP50 = percentileSorted(tmp, sampleCount, 0.50);
            s.gpuP95 = percentileSorted(tmp, sampleCount, 0.95);
            s.gpuP99 = percentileSorted(tmp, sampleCount, 0.99);

            (void)sortLocal(cpuHarvestMs, tmp);
            s.harvP50 = percentileSorted(tmp, sampleCount, 0.50);
            s.harvP95 = percentileSorted(tmp, sampleCount, 0.95);
            s.harvP99 = percentileSorted(tmp, sampleCount, 0.99);

            (void)sortLocal(cpuRecordMs, tmp);
            s.recP50 = percentileSorted(tmp, sampleCount, 0.50);
            s.recP95 = percentileSorted(tmp, sampleCount, 0.95);
            s.recP99 = percentileSorted(tmp, sampleCount, 0.99);

            s.waitableMs = sortLocal(waitableMs, tmp);
            s.waitableP95 = percentileSorted(tmp, sampleCount, 0.95);

            s.presentMs = sortLocal(presentMs, tmp);
            s.presentP95 = percentileSorted(tmp, sampleCount, 0.95);

            s.reflexSleepMs = sortLocal(reflexSleepMs, tmp);
            s.reflexSleepP95 = percentileSorted(tmp, sampleCount, 0.95);
            return s;
        }
    };

    // Fas 18 (#357): Full Stock Firestorm 7.2.5 EEP / Windlight Sky, 2-Octave Clouds, Celestial & Underwater Fog Params.
    struct alignas(16) FiredodoEepSkyParams
    {
        // Atmosphere (skyV.glsl + skyF.glsl + waterHazeF.glsl): raw unclamped EEP values
        std::array<float, 3> blueHorizon{0.25f, 0.25f, 0.32f};
        float hazeHorizon = 0.19f;
        std::array<float, 3> blueDensity{0.12f, 0.22f, 0.38f};
        float hazeDensity = 0.70f;
        std::array<float, 3> sunlightColor{0.74f, 0.65f, 0.50f}; // raw unclamped [0..3.0]
        float densityMultiplier = 0.00018f;                      // [1e-7..2.0]
        std::array<float, 3> moonlightColor{0.35f, 0.40f, 0.50f}; // raw unclamped (skyV uses moonlight * 0.7 when !isSunUp)
        float distanceMultiplier = 0.8f;                         // [1e-4..1000.0]
        std::array<float, 3> totalAmbient{0.25f, 0.25f, 0.25f};
        float maxY = 1605.0f;                                    // [0..10000.0]
        std::array<float, 4> glow{18.0f, 0.001f, -0.48f, 1.0f};  // .x=glow.r [0.2..40], .y=glow.g, .z=glow.b [-10..10], .w=sunMoonGlowFactor
        std::array<float, 3> lightNorm{0.35f, 0.45f, 0.82f};     // active celestial dir WS (Z-up)
        float sunMoonGlowFactor = 1.0f;
        // Clouds & Celestial (cloudsV.glsl + cloudsF.glsl + stars):
        std::array<float, 3> cloudColor{0.41f, 0.41f, 0.41f};    // raw unclamped [0..1]
        float cloudShadow = 0.27f;                               // raw [0..1] (0 = clear sky)
        std::array<float, 4> cloudPosDensity1{0.17f, 0.45f, 1.0f, 0.0f};   // .xy=base offset, .z=base density [0..4]
        std::array<float, 4> cloudPosDensity2{0.50f, 0.25f, 0.125f, 0.0f}; // .xy=16x detail offset, .z=16x detail density
        std::array<float, 2> cloudScrollXY{0.0f, 0.0f};          // SL-13084 (-scroll.x, scroll.y) from getCloudScrollDelta()
        float cloudScale = 0.42f;                                // [0.001..8.0]
        float cloudVariance = 0.0f;
        float starBrightness = 0.0f;                             // gated to 0.0f when isSunUp != 0, else getStarBrightness()/500.0f
        std::uint32_t isSunUp = 1u;                              // sun_up_factor (1 or 0)
        std::uint32_t isMoonUp = 0u;
        std::uint32_t hasCustomSunTex = 0u;                      // 1u ONLY when non-null custom sun UUID (0u => procedural glow)
        // Underwater & Water Fog (waterFogF.glsl + waterHazeF.glsl):
        std::array<float, 3> waterFogColorLinear{0.003f, 0.045f, 0.095f}; // linear srgb_to_linear(waterFogColor), unclamped [0..1]
        float waterFogDensity = 0.0625f;                         // >= 0.0f unmodified getModifiedWaterFogDensity(cameraUnderwater) (0.0f allowed!)
        float waterFogDensityAbove = 0.0625f;                    // >= 0.0f unmodified getModifiedWaterFogDensity(false) for surface refraction
        float underWaterFogMod = 0.25f;                          // >= 0.0f getUnderWaterFogMod()
        float waterFogKS = 1.0f;                                 // 1.0f / max(clampedLightNormZ, 0.3f)
        float waterDepthDarkeningE0 = 0.0f;                      // e0 = max(waterHeightZ - camWorldZ, 0.0f)
        std::array<float, 2> waterDepthDarkening{0.0f, 1.0f};    // .x = e0, .y = signed (camWorldZ - waterHeightZ)
        std::uint32_t hasCustomMoonTex = 1u;
        std::uint32_t cameraUnderwater = 0u;                     // 1u when camWorldZ < waterHeightZ && !cameraInsideWaterExclusion
        // R80 (A10): Full EEP LLSettingsWater wave, normal scale, Fresnel, refraction & blur parameters:
        std::array<float, 4> waterWaveDirs{1.05f, -0.42f, 1.11f, -1.16f};       // .xy = wave1Dir, .zw = wave2Dir
        std::array<float, 4> waterNormalAndFresnel{2.0f, 2.0f, 0.40f, 0.50f};   // .xy = normalScale.xy, .z = fresnelScale, .w = fresnelOffset
        std::array<float, 4> waterRefractAndBlur{2.0f, 0.03f, 0.20f, 0.04f};    // .x = normalScale.z, .y = scaleAbove, .z = scaleBelow, .w = blurMultiplier
    };
    static_assert(sizeof(FiredodoEepSkyParams) == 288u, "FiredodoEepSkyParams must be 288B");
    static_assert(sizeof(FiredodoEepSkyParams) % 16u == 0u);
    using SkyCB = FiredodoEepSkyParams;

    struct D3D12NativeFrameConstantsCPU
    {
        std::array<float, 16> shadowViewProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 4> csmSplits{16.0f, 32.0f, 64.0f, 128.0f};
        std::array<float, 4> shadowParams{1.0f, 1.0f / 1024.0f, 1.0f, 0.0f};
        std::array<std::array<float, 4>, 4> avatarSkinJoints{{
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}}};
        std::array<float, 4> localProbeCountAndParams{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<std::array<float, 4>, 8> localProbePosAndRadius{};
        std::array<std::array<float, 4>, 8> localProbeExtentsAndAmbiance{};
        std::array<float, 4> eepSunColorAndIntensity{0.52f, 0.50f, 0.46f, 1.0f};
        std::array<float, 4> eepAmbientColorAndProbeAmb{0.44f, 0.46f, 0.50f, 0.0f};
        std::array<float, 4> eepSkyZenithAndMoon{0.10f, 0.24f, 0.52f, 0.0f};
        std::array<float, 4> eepSkyHorizonAndHaze{0.46f, 0.64f, 0.84f, 1.0f};
        std::array<float, 4> eepCloudColorAndDensity{0.78f, 0.84f, 0.94f, 0.42f};
        std::array<float, 4> eepWaterFogColorAndDensity{0.04f, 0.22f, 0.34f, 0.25f};
        std::array<float, 4> reflectionProbePosRadius{};
        std::array<float, 4> reflectionProbeParams{};
        // Effective ordinary-main sky inputs, copied from the CPU author in this frame.
        // Keep the older EEP rows for the legacy, terrain, sky and water consumers.
        std::array<float, 4> pbrSelectedLightAndClassicMode{};
        std::array<float, 4> pbrAmbientAndCloudShadow{};
        std::array<float, 4> pbrBlueDensityAndHazeDensity{};
        std::array<float, 4> pbrScalesAndDensity{};
        std::array<float, 4> pbrSelectedWorldLightAndLightnormY{};
        // Wave B (Etapp 3) appended fields starting at exact byte offset 640:
        std::array<std::array<float, 16>, 4> csmViewProj{{
            {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f},
            {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f},
            {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f},
            {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}}};
        std::array<float, 16> mainViewProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 16> mainInvViewProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 16> planarMirrorViewProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        // .xyz = mirror plane unit normal WS, .w = plane offset d in camera-relative WS (dot(N, P_camRel) + d == 0)
        std::array<float, 4> planarMirrorPlaneAndActive{0.0f, 0.0f, 1.0f, 0.0f};
        // .x = planarMirrorActive (1/0), .y = float(kDirectNativePlanarMirrorSrvSlot), .z = mirrorIntensity, .w = cameraInsideWaterExclusion (1/0)
        std::array<float, 4> planarMirrorParams{0.0f, 8217.0f, 1.0f, 0.0f};
        // .x = activePunctualLightCount, .y = activeTerrainRegionCount, .z = activeMultiProbeCount (0..4), .w = waveBFeatureFlags
        std::array<std::uint32_t, 4> punctualAndWaveBCounts{0u, 0u, 0u, 0u};
        // .x = cloudNoiseTexSlot, .y = sunTexSlot, .z = moonTexSlot, .w = bloomEnabledFlag
        std::array<std::uint32_t, 4> eepSkyTexSlots{0u, 0u, 0u, 0u};
        // .xy = cloudScrollXY, .z = cloudScale, .w = cloudCoverage
        std::array<float, 4> eepCloudScrollAndScale{0.0f, 0.0f, 1.0f, 0.42f};
        // .xyz = unit direction TO moon WS, .w = moonPhase (0..1; 0=new, 0.5=full)
        std::array<float, 4> eepMoonDirAndPhase{0.0f, -0.45f, 0.89f, 0.5f};
        // .x = starBrightness, .y = sunAngularRadius, .z = moonAngularRadius, .w = moonBrightness
        std::array<float, 4> eepStarAndCelestialParams{1.0f, 0.055f, 0.048f, 1.0f};
        // .xyz = sun billboard Up axis WS, .w = sunScale
        std::array<float, 4> eepSunBasisUpAndScale{0.0f, 0.0f, 1.0f, 1.0f};
        // .xyz = moon billboard Up axis WS, .w = cloudVariance
        std::array<float, 4> eepMoonBasisUpAndScale{0.0f, 0.0f, 1.0f, 0.25f};
        // Per-slot [0..3] local probe metadata: .x = maxRadMip, .y = hasIrradiance, .z = hasRadiance, .w = probeAmbiance
        std::array<std::array<float, 4>, 4> multiProbeMipAndFlags{};
        // Wave C (Etapp 4.3A / 4.2A) appended at exact byte offset 1296:
        // .x = gtaoActive (1/0), .y = gtaoEffect [0..1], .z = invRenderWidth, .w = invRenderHeight
        std::array<float, 4> gtaoAndDebugAlphaParams{0.0f, 1.0f, 0.0f, 0.0f};
        // Fas 18 (#357) Stock Firestorm 7.2.5 EEP Sky, 2-Octave Clouds, Celestial & Underwater Fog appended at exact byte offset 1312:
        // .xyz = raw blue_horizon, .w = raw haze_horizon ([0..5], allows 0.0)
        std::array<float, 4> eepRawBlueHorizonAndHazeHorizon{0.25f, 0.25f, 0.32f, 0.19f};
        // .xyz = raw blue_density, .w = raw haze_density ([0..5], allows 0.0)
        std::array<float, 4> eepRawBlueDensityAndHazeDensity{0.12f, 0.22f, 0.38f, 0.70f};
        // .xyz = raw unclamped sunlight_color (up to 3.0), .w = density_multiplier [1e-7..2.0]
        std::array<float, 4> eepRawSunlightAndDensityMult{0.74f, 0.65f, 0.50f, 0.00018f};
        // .xyz = raw unclamped moonlight_color, .w = distance_multiplier [1e-4..1000]
        std::array<float, 4> eepRawMoonlightAndDistMult{0.35f, 0.40f, 0.50f, 0.80f};
        // .xyz = raw total_ambient, .w = max_y [0..10000]
        std::array<float, 4> eepRawAmbientAndMaxY{0.25f, 0.25f, 0.25f, 1605.0f};
        // .x = glow.x [0.2..40], .y = glow.y, .z = glow.z [-10..10], .w = sun_moon_glow_factor [0..5]
        std::array<float, 4> eepGlowAndSunMoonFactor{18.0f, 0.001f, -0.48f, 1.0f};
        // .xy = cloud_pos_density1.xy, .z = cloud_pos_density1.z (base density [0..4]), .w = raw cloud_shadow [0..1]
        std::array<float, 4> eepCloudPosDensity1{0.17f, 0.45f, 1.0f, 0.27f};
        // .xy = cloud_pos_density2.xy, .z = cloud_pos_density2.z (16x detail octave density), .w = cloud_variance
        std::array<float, 4> eepCloudPosDensity2{0.50f, 0.25f, 0.125f, 0.0f};
        // .xyz = raw unclamped cloud_color [0..1], .w = gated starBrightness (0.0 when isSunUp != 0, else starBrightness/500)
        std::array<float, 4> eepRawCloudColorAndStarGated{0.41f, 0.41f, 0.41f, 0.0f};
        // .xyz = linear waterFogColor (unclamped [0..1]), .w = unmodified waterFogDensity >= 0.0f (0.0f crystal-clear allowed!)
        std::array<float, 4> eepWaterFogColorAndDensityRaw{0.003f, 0.045f, 0.095f, 0.0625f};
        // .x = waterFogDensityAbove (>= 0.0f), .y = underWaterFogMod, .z = waterFogKS, .w = waterDepthDarkeningE0 (max(waterZ - camZ, 0))
        std::array<float, 4> eepUnderwaterFogParams{0.0625f, 0.25f, 1.0f, 0.0f};
        // .x = isSunUp (1/0), .y = hasCustomSunTex (1/0), .z = cameraUnderwater (1/0), .w = fas18SkyWaterFlags (kFas18SkyWaterFlag*)
        std::array<std::uint32_t, 4> eepCelestialAndWaterFlags{1u, 0u, 0u, 0u};
        // .x = waterCausticsIntensity [0..2.5], .y = shadowDetailMode (0,1,2), .z = activeProjectorShadowCount (0..2), .w = projectorShadowInvDim
        std::array<float, 4> waterCausticsAndShadowDetailParams{0.0f, 2.0f, 0.0f, 1.0f / 1024.0f};
        // .x = clusterNearZ (>0), .y = clusterFarZ (>clusterNearZ), .z = specularAaSigma2 (0.25), .w = specularAaKappa (0.18)
        std::array<float, 4> clusteredAndSpecularAaParams{0.1f, 512.0f, 0.25f, 0.18f};
        // .x = rtxShadowPenumbra [0.0..2.5], .y = rtxShadowClarity [0.5..4.0], .z = rtxCascade0Rad, .w = rtxReplaceShadowsActive (1/0)
        std::array<float, 4> rtxShadowParams{1.0f, 1.5f, 0.0f, 0.0f};
        // .x = cloudShadowStrength [0.0..1.0], .y = sssSkinIntensity [0.0..3.0], .z = sssFoliageIntensity [0.0..3.0], .w = reserved
        std::array<float, 4> waveDVisualParams{0.65f, 1.0f, 1.0f, 0.0f};
        // Wave W9a (Streaming v2) GPU Mip-Usage Feedback appended at exact byte offset 1568:
        // .x = uMipFeedbackUavIdx (absolute descriptor index in st.directPresentSrvHeap, or 0xFFFFFFFFu when inactive)
        // .yzw = reserved (0)
        std::array<std::uint32_t, 4> mipFeedbackParams{0xFFFFFFFFu, 0u, 0u, 0u};
        // R79 (A6): Oriented local reflection probe inverse rotation quaternions (qx, qy, qz, qw)
        // appended at exact byte offset 1584 (fits inside existing 1792-byte 256B-aligned CBV footprint).
        std::array<std::array<float, 4>, 8> localProbeInvQuat{{
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}}};
        // R80 (A10): Full EEP water surface parameters at offsets 1712..1744 (still fits inside 1792B CBV alignment!).
        // .xy = wave1Dir, .zw = wave2Dir
        std::array<float, 4> eepWaterWaveDirs{1.05f, -0.42f, 1.11f, -1.16f};
        // .xy = normalScale.xy, .z = fresnelScale, .w = fresnelOffset
        std::array<float, 4> eepWaterNormalAndFresnel{2.0f, 2.0f, 0.40f, 0.50f};
        // .x = normalScale.z, .y = scaleAbove, .z = scaleBelow, .w = blurMultiplier
        std::array<float, 4> eepWaterRefractAndBlur{2.0f, 0.03f, 0.20f, 0.04f};
        // Weather Phase 1b / 2 / 9C Step 1 at offsets 1760..1776:
        // .x = waterWaveLightStrength [0..1.5], .y = weatherCloudShadowOverride [0..1], .z = weatherRainRipples [0..1], .w = weatherTimeSec
        std::array<float, 4> weatherWaterAndWaveParams{0.0f, 0.0f, 0.0f, 0.0f};
        // .xy = smoothed windXY (m/s), .z = enhancedEepStrength [0..1.5], .w = weatherFlags (bit0=personal, bit1=enhancedEep, bit2=front)
        std::array<float, 4> weatherWindAndFrontParams{0.0f, 0.0f, 0.0f, 0.0f};
        // Weather Phase 3 (PBR Wetness, Snow Cover, Surface Rain Ripples, Shelter Map & Coastal Wake) at offsets 1792..1840:
        // .x = wetness [0..1], .y = snowCover [0..1], .z = surfaceRainRipples [0..1], .w = flags (bit0=shelterSrvValid, bit1=coastalFrontActive, bit2=avatar weather, bit3=sky openness in mip 1 of the shelter map)
        std::array<float, 4> weatherSurfaceParams{0.0f, 0.0f, 0.0f, 0.0f};
        // .x = shelterSnapX, .y = shelterSnapY, .z = shelterTopWorldZ, .w = shelterRangeZ
        std::array<float, 4> weatherShelterBounds{0.0f, 0.0f, 0.0f, 0.0f};
        // .xy = coastalFrontOriginXY, .zw = coastalFrontDirXY
        std::array<float, 4> weatherFrontGeo{0.0f, 0.0f, 1.0f, 0.0f};
        // .x = coastalFrontPosAlongDir, .y = coastalFrontHalfWidth, .z = coastalFrontWakeLenM, .w = reserved
        std::array<float, 4> weatherFrontTiming{0.0f, 45.0f, 108.0f, 0.0f};
        // Weather Phase 4 (2D World Cloud Map, Volumetric 3D Clouds, Storm Lightning) & Region Water 9C/9E at offsets 1856..1904:
        // .xy = cloudMapOriginXY, .z = invCloudMapSpanM (1/2048), .w = cloudMapShadowWeight [0..1]
        std::array<float, 4> weatherCloudMapParams{0.0f, 0.0f, 0.00048828125f, 0.0f};
        // .x = volCloudsBlend [0..1], .y = lightningFlashIntensity [0..1], .zw = lightningDirXY
        std::array<float, 4> weatherVolCloudAndLightningParams{0.0f, 0.0f, 0.7071f, 0.7071f};
        // The grids that the waves move (firedodo_d3d12_water_grid.h): .xy = the camera in whole metres, .z = half the
        // width of the outermost (m), 0 = none, .w = 0 or not: how high the waves are is in waterSeaShape.x
        std::array<float, 4> waterDenseGridParams{0.0f, 0.0f, 0.0f, 0.0f};
        // The near map of the land (SRV 8255u): .xy = corner, .z = 1 / width, 0 = none, .w = shore foam [0..1.5]
        std::array<float, 4> waterTerrainHeightParams{0.0f, 0.0f, 0.0f, 0.0f};
        // Phase 2 (F1/F7) + Skin Steg 4: .x = ptSplitIndirectActive, .y = alphaOpticalDepthActive,
        // .z = skinDirectSpecUavSlot (0 if inactive), .w = waterRtActive
        std::array<float, 4> dxrPhase2Params{0.0f, 0.0f, 0.0f, 0.0f};
        // The sea of the region water, see RegionSeaState (offsets 1936..1968):
        // .x = significant wave height (m), .y = trough scale, .z = how far the crests lean (m), .w = spread of the fold
        std::array<float, 4> waterSeaShape{0.0f, 1.0f, 0.0f, 1.0f};
        // .x = clock of the waves (s), .y = share of the surface that is white, .z = streaks [0..1], .w = spray [0..1]
        std::array<float, 4> waterSeaLook{0.0f, 0.0f, 0.0f, 0.0f};
        // AAA Ocean & Glint (offsets 1968..2000, fits inside 2048B aligned CB):
        // .x = sunGlintIntensity [0..2.5], .y = moonGlintIntensity [0..2.5], .z = fftOceanActiveWeight [0..1], .w = glintEnabledFlag (0/1)
        std::array<float, 4> waterGlintAndFftParams{0.0f, 0.0f, 0.0f, 0.0f};
        // Middle of the near (xy, 160 m) and the far foam map (zw, 640 m) in the resting water
        std::array<float, 4> waterFoamMiddle{0.0f, 0.0f, 0.0f, 0.0f};
        // Weather Phase 5 (RDR2-style Deep Snow Trails & 3-Zone Flowing Rain) at offsets 2000..2032 (fits inside 2048B aligned CB):
        // .xy = snapped Snow Trail Map world center XY, .z = invSpanM (1/32 or 1/40, 0 if disabled), .w = snowDepthMeters [0..0.10]
        std::array<float, 4> weatherSnowTrailParams{0.0f, 0.0f, 0.0f, 0.0f};
        // .x = flowRainStrength [0..1.5], .y = glassRainStrength [0..1.5], .z = snowTrailBlendWeight [0..1],
        // .w = phase5Flags (bit0=snowTrailSrvValid, bit1=snowPomEnabled, bit2=flowRainEnabled, bit3=glassRainEnabled)
        std::array<float, 4> weatherFlowRainParams{0.0f, 0.0f, 0.0f, 0.0f};
        // Global FFT ocean wave UV offsets across 256m region boundaries (offset 2032..2048):
        // .xy = frac(regionGlobalXY / 184), .z = packed (regX%47) + ((regX%11)<<6), .w = packed (regY%47) + ((regY%11)<<6)
        std::array<float, 4> waterRegionWaveUvOffset{0.0f, 0.0f, 0.0f, 0.0f};
        // Weather Phase 6 (Temperature, Hoarfrost, Window Frost, Frozen Puddles & Shore Rim Ice) at offset 2048..2080:
        // .x = temperatureC [-25..+45], .y = frostCover [0..1], .z = iceFreeze [0..1],
        // .w = thermalFlags (bit0=surfaceFrost, bit1=windowFrost, bit2=frozenPuddles, bit3=shoreIce)
        std::array<float, 4> weatherTempParams{16.0f, 0.0f, 0.0f, 0.0f};
        // .x = snowPowderFactor [0..1] (1=crisp cold powder, 0=warm wet slush), .y = heatHaze, .z = heatSteam, .w = diamondDust
        std::array<float, 4> weatherThermalExtraParams{0.5f, 0.0f, 0.0f, 0.0f};
        // Fynd 8: Global region origin XY modulo 2048m for seamless puddles & snow patches across 256m region borders (offset 2080..2096)
        std::array<float, 4> weatherRegionOriginXY{0.0f, 0.0f, 0.0f, 0.0f};
        // .x = shine and pores of bare skin (0 = off), .yzw = unused (offset 2096..2112)
        std::array<float, 4> skinLookParams{0.0f, 0.0f, 0.0f, 0.0f};
        // Traced light in the air: clip x, y and w in the view its grid was filled in, for places relative to the
        // camera of this frame (offset 2112..2160)
        std::array<std::array<float, 4>, 3> airLightRows{};
        // .x = 1 when there is a grid, .y = its slot, .z = smallest share of the sky light, .w = room light (offset 2160..2176)
        std::array<float, 4> airLightParams{};
        // .xy = where the waves go (unit vector), .zw = place in the floating foam = place in the resting water - this (offset 2176)
        std::array<float, 4> waterSeaDirAndFoamShift{1.0f, 0.0f, 0.0f, 0.0f};
        // .xy = across the white streaks (patterns per metre), .zw = place in their pattern - this (offset 2192)
        std::array<float, 4> waterStreakAxisAndShift{0.0f, 0.025f, 0.0f, 0.0f};
        // Slope variance of the waves that disappear in a pixel that covers 0.04, 0.12, 0.36 .. 87.5 m (offset 2208..2240)
        std::array<std::array<float, 4>, 2> waterHiddenSlope{};
        // The far map of the land, slice 1 of SRV 8255u: .xy = corner, .z = 1 / width, 0 = none (offset 2240)
        std::array<float, 4> waterFarLand{0.0f, 0.0f, 0.0f, 0.0f};
        // The light under the clouds of the weather, see WeatherDaylight (offsets 2256..2288):
        // .rgb = light on a white level surface (linear), .w = how closed the clouds are, 0 = the region's own light
        std::array<float, 4> weatherDaylight{0.0f, 0.0f, 0.0f, 0.0f};
        // .x = share of it that comes from the sky, .y = share of the sun's disc that is seen, .z = old skies: what is
        // still to be taken from the sun where it is linear light (linearSunLeft), .w = share that the ground throws back up
        std::array<float, 4> weatherDaylightShares{1.0f, 1.0f, 1.0f, 0.2f};
        // .x = ear/nostril/finger backlit transmission strength [0..2], .y = skin dual-normal softness strength [0..1.5],
        // .z = fur/fluff enhancement strength [0..2] (0 = off), .w = fur fiber sharpness [0..1] (offset 2288..2304)
        std::array<float, 4> skinDetailParams{0.0f, 0.0f, 0.0f, 0.0f};
        // Standing/swimming avatars whose shoreline contact foam is suppressed: xy = region XY, z = radius (m), w = 1 active (offset 2304..2560)
        std::array<std::array<float, 4>, 16> waterAvatarNoFoam{};
    };
    static_assert(sizeof(D3D12NativeFrameConstantsCPU) == 2560u, "D3D12NativeFrameConstantsCPU must be 2560B (256B-aligned)");
    using SceneGlobalsCB = D3D12NativeFrameConstantsCPU;

    inline std::array<float, 2> computeRegionModOffsetXY(U64 regionHandle, U32 periodM) noexcept
    {
        if (regionHandle == 0u || periodM == 0u)
        {
            return {0.0f, 0.0f};
        }
        const U32 regX = static_cast<U32>(regionHandle >> 32u);
        const U32 regY = static_cast<U32>(regionHandle & 0xFFFFFFFFull);
        return {
            static_cast<float>(regX % periodM),
            static_cast<float>(regY % periodM)};
    }

    inline std::array<float, 4> computeRegionWaveUvOffsets(U64 regionHandle) noexcept
    {
        if (regionHandle == 0u)
        {
            return {0.0f, 0.0f, 0.0f, 0.0f};
        }
        const U32 regX = static_cast<U32>(regionHandle >> 32u);
        const U32 regY = static_cast<U32>(regionHandle & 0xFFFFFFFFull);
        const float uvOff0X = static_cast<float>(regX % 184u) * (1.0f / 184.0f);
        const float uvOff0Y = static_cast<float>(regY % 184u) * (1.0f / 184.0f);
        const U32 packedX = (regX % 47u) + ((regX % 11u) << 6u);
        const U32 packedY = (regY % 47u) + ((regY % 11u) << 6u);
        return {uvOff0X, uvOff0Y, static_cast<float>(packedX), static_cast<float>(packedY)};
    }

    inline bool isSeamlessRegionCrossing(
        U64 prevRegion,
        U64 curRegion,
        const std::array<float, 3>& prevCam,
        const std::array<float, 3>& curCam,
        float& outShiftX,
        float& outShiftY) noexcept
    {
        outShiftX = 0.0f;
        outShiftY = 0.0f;
        if (prevRegion == 0u || curRegion == 0u || prevRegion == curRegion)
        {
            return false;
        }
        const double prevRegX = static_cast<double>(prevRegion >> 32u);
        const double prevRegY = static_cast<double>(prevRegion & 0xFFFFFFFFull);
        const double curRegX = static_cast<double>(curRegion >> 32u);
        const double curRegY = static_cast<double>(curRegion & 0xFFFFFFFFull);
        const double shiftX = curRegX - prevRegX;
        const double shiftY = curRegY - prevRegY;
        if (std::fabs(shiftX) > 8192.0 || std::fabs(shiftY) > 8192.0)
        {
            return false;
        }
        const double gDx = (curRegX + static_cast<double>(curCam[0])) - (prevRegX + static_cast<double>(prevCam[0]));
        const double gDy = (curRegY + static_cast<double>(curCam[1])) - (prevRegY + static_cast<double>(prevCam[1]));
        const double gDz = static_cast<double>(curCam[2]) - static_cast<double>(prevCam[2]);
        if (!std::isfinite(gDx) || !std::isfinite(gDy) || !std::isfinite(gDz))
        {
            return false;
        }
        const double globalJumpSq = gDx * gDx + gDy * gDy + gDz * gDz;
        if (globalJumpSq >= (48.0 * 48.0))
        {
            return false;
        }
        outShiftX = static_cast<float>(shiftX);
        outShiftY = static_cast<float>(shiftY);
        return true;
    }

    static constexpr std::uint32_t kFas18SkyWaterFlagParamsValid         = (1u << 0u);
    static constexpr std::uint32_t kFas18SkyWaterFlagIsMoonUp            = (1u << 1u);
    static constexpr std::uint32_t kFas18SkyWaterFlagHasCustomMoonTex    = (1u << 2u);
    static constexpr std::uint32_t kFas18SkyWaterFlagCamInWaterExclusion = (1u << 3u);
    // Fas 19 (Problem A) flags in eepCelestialAndWaterFlags.w (uEepCelestialAndWaterFlags.w):
    static constexpr std::uint32_t kFas19WaterFlagOpaqueShoreDepthValid  = (1u << 4u); // SRV 8227u holds pre-alpha opaque shore depth
    static constexpr std::uint32_t kFas19WaterFlagRegionWaterTableValid  = (1u << 5u); // SRV 8228u holds per-region water LUT
    static constexpr std::uint32_t kFas19WaterRegionCountShift           = 8u;         // bits 8..15 = active water region count (0..32)
    static constexpr std::uint32_t kFas19WaterRegionCountMask            = (0xFFu << 8u);

    static constexpr std::uint32_t kWaveBFlagCsmArray4Active          = (1u << 0u);
    static constexpr std::uint32_t kWaveBFlagWaterRefractionSsrActive = (1u << 1u);
    static constexpr std::uint32_t kWaveBFlagWaterExclusionActive     = (1u << 2u);
    static constexpr std::uint32_t kWaveBFlagCameraInWaterExclusion   = (1u << 3u);
    static constexpr std::uint32_t kWaveBFlagPlanarMirrorActive       = (1u << 4u);
    static constexpr std::uint32_t kWaveBFlagEepSkyTexturesActive     = (1u << 5u);
    static constexpr std::uint32_t kWaveCFlagGtaoActive               = (1u << 6u);
    static constexpr std::uint32_t kWaveCFlagDebugAlphaActive         = (1u << 7u);
    static constexpr std::uint32_t kWaveCFlagCameraUnderwater         = (1u << 8u);
    static constexpr std::uint32_t kWaveCFlagCustomSunTexActive       = (1u << 9u);
    // Fas 19 flags in punctualAndWaveBCounts.w (uPunctualAndWaveBCounts.w):
    static constexpr std::uint32_t kFas19FlagRegionWaterTableActive   = (1u << 10u); // 1024u: SRV 8228u active
    static constexpr std::uint32_t kFas19FlagOpaqueShoreDepthActive   = (1u << 11u); // 2048u: SRV 8227u active
    static constexpr std::uint32_t kFas19FlagDrawTexMatrixTableActive = (1u << 12u); // 4096u: SRV 8229u active
    static constexpr std::uint32_t kWaveBFlagWaterSchlickFresnel       = (1u << 13u);
    static constexpr std::uint32_t kWaveCFlagDisableSpecularOcclusion = (1u << 14u);
    static constexpr std::uint32_t kWaveCFlagWaterCausticsActive      = (1u << 15u); // 32768u
    static constexpr std::uint32_t kWaveCFlagProjectorShadowsActive   = (1u << 16u); // 65536u
    static constexpr std::uint32_t kWaveCFlagClusteredLightsActive    = (1u << 17u); // 131072u
    static constexpr std::uint32_t kWaveCFlagSpecularAaActive         = (1u << 18u); // 262144u
    static constexpr std::uint32_t kWaveCFlagRtxReplaceShadowsActive  = (1u << 19u); // 524288u
    static constexpr std::uint32_t kWaveCFlagCloudShadowsActive       = (1u << 20u); // 1048576u
    static constexpr std::uint32_t kWaveCFlagSssActive                = (1u << 21u); // 2097152u
    static constexpr std::uint32_t kWaveCFlagLitParticlesActive       = (1u << 22u); // 4194304u
    static constexpr std::uint32_t kWaveDFlagScreenShadowMaskActive   = (1u << 23u); // 8388608u: SRV 8230u screen-space sun shadow mask active
    static constexpr std::uint32_t kWaveDFlagVolFogFroxelActive       = (1u << 24u); // 16777216u: SRV 8225u integrated 3D froxel volumetric fog LUT active
    static constexpr std::uint32_t kWaveDFlagRestirDiOpaqueActive     = (1u << 25u); // 33554432u: Wildfire R154 ReSTIR DI shades opaque local lights with shadows
    static constexpr std::uint32_t kWaveDFlagWeatherSurfaceActive     = (1u << 26u); // 67108864u: Wildfire Weather Phase 3 PBR wetness/snow surface pass active
    static constexpr std::uint32_t kWaveDFlagWeatherCloudMapActive    = (1u << 27u); // 134217728u: Wildfire Weather Phase 4 2D world cloud map SRV 8253u active
    static constexpr std::uint32_t kWaveDFlagWeatherVolCloudsActive   = (1u << 28u); // 268435456u: Wildfire Weather Phase 4 quarter-res volumetric 3D clouds active
    static constexpr std::uint32_t kWaveDFlagWaterDenseWavesActive    = (1u << 29u); // 536870912u: Region Water 9C Step 2 dense geometric wave grid active
    static constexpr std::uint32_t kWaveDFlagDxrReflectionsActive     = (1u << 30u); // 1073741824u: Paket 5 DXR multi-mirror stability
    static constexpr std::uint32_t kWaveDFlagSoftParticlesActive      = (1u << 31u); // 2147483648u: Soft depth-faded particles against opaque scene depth (SRV 8227u)

    static_assert(offsetof(D3D12NativeFrameConstantsCPU, reflectionProbeParams) == 544u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, pbrSelectedLightAndClassicMode) == 560u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, pbrAmbientAndCloudShadow) == 576u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, pbrBlueDensityAndHazeDensity) == 592u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, pbrScalesAndDensity) == 608u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, pbrSelectedWorldLightAndLightnormY) == 624u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, csmViewProj) == 640u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, mainViewProj) == 896u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, mainInvViewProj) == 960u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, planarMirrorViewProj) == 1024u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, planarMirrorPlaneAndActive) == 1088u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, planarMirrorParams) == 1104u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, punctualAndWaveBCounts) == 1120u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepSkyTexSlots) == 1136u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepCloudScrollAndScale) == 1152u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepMoonDirAndPhase) == 1168u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepStarAndCelestialParams) == 1184u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepSunBasisUpAndScale) == 1200u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepMoonBasisUpAndScale) == 1216u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, multiProbeMipAndFlags) == 1232u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, gtaoAndDebugAlphaParams) == 1296u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepRawBlueHorizonAndHazeHorizon) == 1312u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepRawBlueDensityAndHazeDensity) == 1328u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepRawSunlightAndDensityMult) == 1344u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepRawMoonlightAndDistMult) == 1360u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepRawAmbientAndMaxY) == 1376u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepGlowAndSunMoonFactor) == 1392u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepCloudPosDensity1) == 1408u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepCloudPosDensity2) == 1424u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepRawCloudColorAndStarGated) == 1440u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepWaterFogColorAndDensityRaw) == 1456u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepUnderwaterFogParams) == 1472u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepCelestialAndWaterFlags) == 1488u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterCausticsAndShadowDetailParams) == 1504u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, clusteredAndSpecularAaParams) == 1520u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, rtxShadowParams) == 1536u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waveDVisualParams) == 1552u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, mipFeedbackParams) == 1568u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, localProbeInvQuat) == 1584u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepWaterWaveDirs) == 1712u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepWaterNormalAndFresnel) == 1728u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, eepWaterRefractAndBlur) == 1744u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherWaterAndWaveParams) == 1760u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherWindAndFrontParams) == 1776u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherSurfaceParams) == 1792u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherShelterBounds) == 1808u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherFrontGeo) == 1824u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherFrontTiming) == 1840u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherCloudMapParams) == 1856u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherVolCloudAndLightningParams) == 1872u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterDenseGridParams) == 1888u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterTerrainHeightParams) == 1904u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, dxrPhase2Params) == 1920u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterSeaShape) == 1936u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterSeaLook) == 1952u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterGlintAndFftParams) == 1968u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterFoamMiddle) == 1984u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherSnowTrailParams) == 2000u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherFlowRainParams) == 2016u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterRegionWaveUvOffset) == 2032u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherTempParams) == 2048u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherThermalExtraParams) == 2064u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherRegionOriginXY) == 2080u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, skinLookParams) == 2096u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, skinDetailParams) == 2288u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, airLightRows) == 2112u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, airLightParams) == 2160u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterSeaDirAndFoamShift) == 2176u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterStreakAxisAndShift) == 2192u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterHiddenSlope) == 2208u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterFarLand) == 2240u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherDaylight) == 2256u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, weatherDaylightShares) == 2272u);
    static_assert(offsetof(D3D12NativeFrameConstantsCPU, waterAvatarNoFoam) == 2304u);
    static_assert(sizeof(D3D12NativeFrameConstantsCPU) == 2560u);
    static_assert(sizeof(D3D12NativeFrameConstantsCPU) % 16u == 0u);
    static_assert(((sizeof(D3D12NativeFrameConstantsCPU) + 255u) & ~255u) == 2560u);

    static constexpr U32 kDirectNativeSrvHeapDescriptors = 32768u;
    static constexpr U32 kDirectNativeSrvFrameRegionCount = 3u;
    static constexpr U32 kDirectNativeWorldTexBaseSlot = 6u;
    static constexpr U32 kDirectNativeWorldTexLowSlotLimit = 8192u;
    static constexpr U32 kDirectNativeWorldTexLowPoolCount =
        kDirectNativeWorldTexLowSlotLimit - kDirectNativeWorldTexBaseSlot;
    static constexpr U32 kDirectNativeWorldTexHighBaseSlot = 8256u;
    static constexpr U32 kDirectNativeWorldTexPoolCount = 24576u;
    static constexpr U32 kDirectNativeWorldTexSlotCount = kDirectNativeWorldTexPoolCount;
    static constexpr U32 kDirectNativeWorldTexHighSlotLimit =
        kDirectNativeWorldTexHighBaseSlot + (kDirectNativeWorldTexPoolCount - kDirectNativeWorldTexLowPoolCount);
    static_assert(kDirectNativeWorldTexHighSlotLimit <= kDirectNativeSrvHeapDescriptors);

    // Unified Global Bindless Descriptor Heap layout within each frame region [0 .. 32767]:
    //   [0 .. kUnifiedWorldSyncEnd - 1]   : world/bindless descriptors synced from st.directPresentSrvMasterHeap
    //   [kUnifiedWorldSyncEnd .. 24999]   : consolidated compute/CSM/post descriptor sub-ranges (per-slot isolated)
    //   [kUnifiedUiPoolBase .. 32767]     : NativeD3D12UiEngine per-frame UI SRV pool
    static constexpr U32 kUnifiedWorldSyncEnd = kDirectNativeWorldTexHighSlotLimit; // 24646u
    static constexpr U32 kUnifiedSkinHiZBase = kUnifiedWorldSyncEnd;
    static constexpr U32 kUnifiedSkinHiZCount = 48u;
    static constexpr U32 kUnifiedIndirectBase = kUnifiedSkinHiZBase + kUnifiedSkinHiZCount;
    static constexpr U32 kUnifiedIndirectCount = 40u;
    static constexpr U32 kUnifiedBcnBase = kUnifiedIndirectBase + kUnifiedIndirectCount;
    static constexpr U32 kUnifiedBcnCount = 8u;
    static constexpr U32 kUnifiedClusterBase = kUnifiedBcnBase + kUnifiedBcnCount;
    static constexpr U32 kUnifiedClusterCount = 4u;
    static constexpr U32 kUnifiedCsmIndirectBase = kUnifiedClusterBase + kUnifiedClusterCount;
    static constexpr U32 kUnifiedCsmIndirectCount = 24u;
    static constexpr U32 kUnifiedPostEngineBase = kUnifiedCsmIndirectBase + kUnifiedCsmIndirectCount;
    static constexpr U32 kUnifiedPostEngineCount = 36u;
    static constexpr U32 kUnifiedPostPassesBase = kUnifiedPostEngineBase + kUnifiedPostEngineCount;
    static constexpr U32 kUnifiedGtaoOffset = 0u;
    static constexpr U32 kUnifiedGtaoCount = 3u;
    static constexpr U32 kUnifiedResolveDepthOffset = kUnifiedGtaoOffset + kUnifiedGtaoCount;
    static constexpr U32 kUnifiedResolveDepthCount = 1u;
    static constexpr U32 kUnifiedDxrCompositeOffset = kUnifiedResolveDepthOffset + kUnifiedResolveDepthCount;
    static constexpr U32 kUnifiedDxrCompositeCount = 11u;
    static constexpr U32 kUnifiedDlssReactiveOffset = kUnifiedDxrCompositeOffset + kUnifiedDxrCompositeCount;
    static constexpr U32 kUnifiedDlssReactiveCount = 6u;
    static constexpr U32 kUnifiedVrsOffset = kUnifiedDlssReactiveOffset + kUnifiedDlssReactiveCount;
    static constexpr U32 kUnifiedVrsCount = 8u;
    static constexpr U32 kUnifiedNativeTaaOffset = kUnifiedVrsOffset + kUnifiedVrsCount;
    static constexpr U32 kUnifiedNativeTaaCount = 7u;
    static constexpr U32 kUnifiedVolRaysOffset = kUnifiedNativeTaaOffset + kUnifiedNativeTaaCount;
    static constexpr U32 kUnifiedVolRaysCount = 8u;
    static constexpr U32 kUnifiedSsgiOffset = kUnifiedVolRaysOffset + kUnifiedVolRaysCount;
    static constexpr U32 kUnifiedSsgiCount = 32u;
    static constexpr U32 kUnifiedDxrDenoiseOffset = kUnifiedSsgiOffset + kUnifiedSsgiCount;
    static constexpr U32 kUnifiedDxrDenoiseCount = 260u; // 13 sets * 20 descriptors (13 SRVs t0..t12 + 7 UAVs u0..u6)
    static constexpr U32 kUnifiedSsrOffset = kUnifiedDxrDenoiseOffset + kUnifiedDxrDenoiseCount;
    static constexpr U32 kUnifiedSsrCount = 32u;
    static constexpr U32 kUnifiedContactShadowsOffset = kUnifiedSsrOffset + kUnifiedSsrCount;
    static constexpr U32 kUnifiedContactShadowsCount = 5u;
    static constexpr U32 kUnifiedVolFogOffset = kUnifiedContactShadowsOffset + kUnifiedContactShadowsCount;
    static constexpr U32 kUnifiedVolFogCount = 42u;
    static constexpr U32 kUnifiedPostPassesCount = kUnifiedVolFogOffset + kUnifiedVolFogCount;
    static constexpr U32 kWboitResolveSrvOffset = kUnifiedPostPassesCount;
    static constexpr U32 kWboitResolveSrvCount = 2u;
    static constexpr U32 kUnifiedMipFeedbackOffset = kWboitResolveSrvOffset + kWboitResolveSrvCount;
    static constexpr U32 kUnifiedMipFeedbackCount = 1u;
    static constexpr U32 kUnifiedScreenShadowOffset = kUnifiedMipFeedbackOffset + kUnifiedMipFeedbackCount;
    static constexpr U32 kUnifiedScreenShadowCount = 10u;
    static constexpr U32 kUnifiedWeatherPrecipOffset = kUnifiedScreenShadowOffset + kUnifiedScreenShadowCount;
    static constexpr U32 kUnifiedWeatherPrecipCount = 3u;
    static constexpr U32 kUnifiedWeatherCloudMapOffset = kUnifiedWeatherPrecipOffset + kUnifiedWeatherPrecipCount;
    static constexpr U32 kUnifiedWeatherCloudMapCount = 1u;
    static constexpr U32 kUnifiedWeatherCloudBakeOffset = kUnifiedWeatherCloudMapOffset + kUnifiedWeatherCloudMapCount;
    static constexpr U32 kUnifiedWeatherCloudBakeCount = 2u;
    static constexpr U32 kUnifiedWeatherVolCloudsOffset = kUnifiedWeatherCloudBakeOffset + kUnifiedWeatherCloudBakeCount;
    static constexpr U32 kUnifiedWeatherVolCloudsCount = 12u; // [0..5] raymarch, [6..11] composite (t5..t9, u1)
    static constexpr U32 kUnifiedWaterOceanSimOffset = kUnifiedWeatherVolCloudsOffset + kUnifiedWeatherVolCloudsCount;
    static constexpr U32 kUnifiedWaterOceanSimCount = 28u;
    static constexpr U32 kUnifiedWeatherSnowTrailOffset = kUnifiedWaterOceanSimOffset + kUnifiedWaterOceanSimCount;
    static constexpr U32 kUnifiedWeatherSnowTrailCount = 4u;
    static constexpr U32 kUnifiedPpllOitOffset = kUnifiedWeatherSnowTrailOffset + kUnifiedWeatherSnowTrailCount;
    static constexpr U32 kUnifiedPpllOitCount = 2u; // +0: RWTexture2D<uint> head, +1: RWStructuredBuffer<uint4> nodes ([0].x = atomic counter)
    static constexpr U32 kUnifiedWeatherShelterMergeOffset = kUnifiedPpllOitOffset + kUnifiedPpllOitCount;
    // +0: fresh shelter SRV, +1: prev merged SRV, +2: curr merged UAV, +3: curr merged SRV, +4: roofs further away SRV,
    // +5: mip 1 of curr merged (sky openness) UAV, +6 and +7: one square of the roofs further away SRV, +8: all of them UAV
    static constexpr U32 kUnifiedWeatherShelterMergeCount = 9u;
    static constexpr U32 kUnifiedWeatherSnowBlanketBakeOffset = kUnifiedWeatherShelterMergeOffset + kUnifiedWeatherShelterMergeCount;
    static constexpr U32 kUnifiedWeatherSnowBlanketBakeCount = 3u; // +0: active shelter SRV, +1: snow trail SRV, +2: baked blanket grid UAV
    static constexpr U32 kUnifiedDxrRestirTop4Offset = kUnifiedWeatherSnowBlanketBakeOffset + kUnifiedWeatherSnowBlanketBakeCount;
    static constexpr U32 kUnifiedDxrRestirTop4Count = 2u; // +0: Texture2D<uint4> R16G16B16A16_UINT SRV, +1: RWTexture2D<uint4> UAV
    static constexpr U32 kUnifiedDxrAirLightOffset = kUnifiedDxrRestirTop4Offset + kUnifiedDxrRestirTop4Count;
    static constexpr U32 kUnifiedDxrAirLightCount = 3u; // Texture3D<float4> R16G16B16A16_FLOAT, +0: read by see-through surfaces, +1: read by the DXR pass, +2: RWTexture3D the DXR pass fills
    static constexpr U32 kUnifiedSeaBedOffset = kUnifiedDxrAirLightOffset + kUnifiedDxrAirLightCount;
    static constexpr U32 kUnifiedSeaBedCount = 5u; // see recordDirectNativeSeaBedPassLocked
    static constexpr U32 kUnifiedDxrRestirGiOffset = kUnifiedSeaBedOffset + kUnifiedSeaBedCount;
    // +0: Texture2D<uint4> R32G32B32A32_UINT giHist SRV, +1: RWTexture2D<uint4> giHist UAV,
    // +2: Texture2D<uint4> R32G32B32A32_UINT giTemp SRV, +3: RWTexture2D<uint4> giTemp UAV,
    // +4: Texture2D<uint>  R32_UINT giPrevGeo SRV,       +5: RWTexture2D<uint>  giPrevGeo UAV
    static constexpr U32 kUnifiedDxrRestirGiCount = 6u;
    static constexpr U32 kUnifiedSkinSsssOffset = kUnifiedDxrRestirGiOffset + kUnifiedDxrRestirGiCount;
    static constexpr U32 kUnifiedSkinSsssCount = 16u; // 2 sets (H + V) * (6 SRVs t0..t5 + 2 UAVs u0..u1)
    static constexpr U32 kUnifiedDxrSkyAndDynamicOffset = kUnifiedSkinSsssOffset + kUnifiedSkinSsssCount;
    // +0: StructuredBuffer<float4> (6 float4s: sky dome + dynamic flexi counts),
    // +1: ByteAddressBuffer gDynamicVb (directPresentVertexUpload[slot]),
    // +2: ByteAddressBuffer gDynamicIb (directPresentIndexUpload[slot])
    static constexpr U32 kUnifiedDxrSkyAndDynamicCount = 3u;
    static constexpr U32 kUnifiedIndoorDustOffset = kUnifiedDxrSkyAndDynamicOffset + kUnifiedDxrSkyAndDynamicCount;
    static constexpr U32 kUnifiedIndoorDustCount = 4u; // t0=shelter2D, t1=sceneDepth2D, t2=volFogFroxel3D, t3=airLight3D
    static constexpr U32 kUnifiedFurCombOffset = kUnifiedIndoorDustOffset + kUnifiedIndoorDustCount;
    static constexpr U32 kUnifiedFurCombCount = 1u; // StructuredBuffer<float4> Fas 3 per-draw header + per-vertex combOffset
    static constexpr U32 kDirectNativeFurCombSrvSlot = kUnifiedPostPassesBase + kUnifiedFurCombOffset;
    static constexpr U32 kUnifiedSkinDirectSpecUavOffset = kUnifiedFurCombOffset + kUnifiedFurCombCount;
    static constexpr U32 kUnifiedSkinDirectSpecUavCount = 1u; // RWTexture2D<float3> R11G11B10_FLOAT direct-only skin specular+fuzz
    static constexpr U32 kDirectNativeSkinDirectSpecUavSlot = kUnifiedPostPassesBase + kUnifiedSkinDirectSpecUavOffset;
    // Dedicated pre-lit DXR sun shadow slots (disjoint from BRDF/IBL 8203..8205 and Phase 2 8201..8202 so
    // CPU writes for Phase 2 never overwrite descriptors still pending on GPU for Pre-Lit).
    static constexpr U32 kUnifiedDxrPreLitSunShadowOffset = kUnifiedSkinDirectSpecUavOffset + kUnifiedSkinDirectSpecUavCount;
    static constexpr U32 kUnifiedDxrPreLitSunShadowCount = 4u;
    static constexpr U32 kDirectNativeDxrPreLitSunUavSlot = kUnifiedPostPassesBase + kUnifiedDxrPreLitSunShadowOffset + 0u;      // 25339u
    static constexpr U32 kDirectNativeDxrPreLitSunSrvSlot = kUnifiedPostPassesBase + kUnifiedDxrPreLitSunShadowOffset + 1u;      // 25340u
    static constexpr U32 kDirectNativeDxrPreLitDepthSrvSlot = kUnifiedPostPassesBase + kUnifiedDxrPreLitSunShadowOffset + 2u;    // 25341u
    static constexpr U32 kDirectNativeDxrPreLitThinGBufSrvSlot = kUnifiedPostPassesBase + kUnifiedDxrPreLitSunShadowOffset + 3u; // 25342u
    static constexpr U32 kUnifiedUiPoolBase = 25344u;
    static constexpr U32 kUnifiedUiPoolCount = kDirectNativeSrvHeapDescriptors - kUnifiedUiPoolBase;

    static_assert(kUnifiedWorldSyncEnd == 24646u);
    static_assert(kUnifiedSkinHiZBase >= kUnifiedWorldSyncEnd);
    static_assert(kUnifiedIndirectBase >= kUnifiedSkinHiZBase + kUnifiedSkinHiZCount);
    static_assert(kUnifiedBcnBase >= kUnifiedIndirectBase + kUnifiedIndirectCount);
    static_assert(kUnifiedClusterBase >= kUnifiedBcnBase + kUnifiedBcnCount);
    static_assert(kUnifiedCsmIndirectBase >= kUnifiedClusterBase + kUnifiedClusterCount);
    static_assert(kUnifiedPostEngineBase >= kUnifiedCsmIndirectBase + kUnifiedCsmIndirectCount);
    static_assert(kUnifiedPostPassesBase >= kUnifiedPostEngineBase + kUnifiedPostEngineCount);
    static_assert(kUnifiedPostPassesBase + kUnifiedPostPassesCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kWboitResolveSrvOffset + kWboitResolveSrvCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedMipFeedbackOffset + kUnifiedMipFeedbackCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedScreenShadowOffset + kUnifiedScreenShadowCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherPrecipOffset + kUnifiedWeatherPrecipCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherCloudMapOffset + kUnifiedWeatherCloudMapCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherCloudBakeOffset + kUnifiedWeatherCloudBakeCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherVolCloudsOffset + kUnifiedWeatherVolCloudsCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWaterOceanSimOffset + kUnifiedWaterOceanSimCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherSnowTrailOffset + kUnifiedWeatherSnowTrailCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedPpllOitOffset + kUnifiedPpllOitCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherShelterMergeOffset + kUnifiedWeatherShelterMergeCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedWeatherSnowBlanketBakeOffset + kUnifiedWeatherSnowBlanketBakeCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedDxrRestirTop4Offset + kUnifiedDxrRestirTop4Count <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedDxrAirLightOffset + kUnifiedDxrAirLightCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedSeaBedOffset + kUnifiedSeaBedCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedDxrRestirGiOffset + kUnifiedDxrRestirGiCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedSkinSsssOffset + kUnifiedSkinSsssCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedDxrSkyAndDynamicOffset + kUnifiedDxrSkyAndDynamicCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedIndoorDustOffset + kUnifiedIndoorDustCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedFurCombOffset + kUnifiedFurCombCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedSkinDirectSpecUavOffset + kUnifiedSkinDirectSpecUavCount <= kUnifiedUiPoolBase);
    static_assert(kUnifiedPostPassesBase + kUnifiedDxrPreLitSunShadowOffset + kUnifiedDxrPreLitSunShadowCount <= kUnifiedUiPoolBase);
    static_assert(kDirectNativeDxrPreLitSunUavSlot == 25339u && kDirectNativeDxrPreLitSunSrvSlot == 25340u);
    static_assert(kUnifiedUiPoolBase + kUnifiedUiPoolCount == kDirectNativeSrvHeapDescriptors);

    inline constexpr U32 unifiedSvSlotIndex(U32 frameSlot, U32 subBase, U32 localOffset) noexcept
    {
        return (frameSlot % kDirectNativeSrvFrameRegionCount) * kDirectNativeSrvHeapDescriptors + subBase + localOffset;
    }
    static constexpr U32 kDirectNativeWaterFftAtlasSrvSlot          = 8192u; // Texture2DArray<float4> 256x256x6 5-mip R16G16B16A16_FLOAT (3 wave tiles: move + slope + pull)
    static constexpr U32 kDirectNativeWaterFoamSimSrvSlot           = 8193u; // Texture2DArray<float2> 512x512x2 R16G16_FLOAT foam around the camera (x = fresh, y = old), 160 m and 640 m wide
    static constexpr U32 kDirectNativeWaterRtSurfSrvSlot            = 8194u; // Texture2D<float4> R16G16B16A16_FLOAT water RT surface (DXR read)
    static constexpr U32 kDirectNativeWaterRtHalfReflUavSlot        = 8195u; // RWTexture2D<float4> R16G16B16A16_FLOAT half-res RT water reflection
    static constexpr U32 kDirectNativeWaterRtPrevReflUavSlot        = 8196u; // RWTexture2D<float4> R16G16B16A16_FLOAT PSWaterMain finalReflLin
    static constexpr U32 kDirectNativeDxrEmissiveLightsSrvSlot = 8197u;
    static constexpr U32 kDirectNativeLocalProbeSrvSlot = 8198u;
    // Weather Phase 5: Persistent world-anchored RGBA16_FLOAT ping-pong snow trail map (512x512 or 1024x1024).
    // Slots 8199u..8200u are verified unused within [8192..8255] (Root Table 7 offsets +0/+5/+6/+7 skip 8199..8200, DXR uses 8201..8202).
    static constexpr U32 kDirectNativeWeatherSnowTrailSrvSlot = 8199u;
    // Weather Phase 5++: Compute-baked 512x264 RGBA32_FLOAT 2-Ring 3D Draped Snow Blanket grid (shared by Prepass & Lit VS).
    static constexpr U32 kDirectNativeWeatherSnowBlanketBakeSrvSlot = 8200u;
    static_assert(kDirectNativeDxrEmissiveLightsSrvSlot >= kDirectNativeWorldTexLowSlotLimit &&
                  kDirectNativeDxrEmissiveLightsSrvSlot < kDirectNativeLocalProbeSrvSlot);
    static_assert(kDirectNativeLocalProbeSrvSlot >= kDirectNativeWorldTexLowSlotLimit &&
                  kDirectNativeLocalProbeSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWeatherSnowTrailSrvSlot > kDirectNativeLocalProbeSrvSlot &&
                  kDirectNativeWeatherSnowTrailSrvSlot < kDirectNativeWeatherSnowBlanketBakeSrvSlot &&
                  kDirectNativeWeatherSnowBlanketBakeSrvSlot < 8201u);
    static constexpr U32 kDirectNativeDxrReflUavSlot = 8206u;
    static constexpr U32 kDirectNativeDxrShadowUavSlot = 8207u;
    static constexpr U32 kDirectNativeRasterDiffAmbUavSlot = 8208u;
    static constexpr U32 kDirectNativeRasterSpecIblUavSlot = 8209u;
    static constexpr U32 kDirectNativeAlphaOpticalDepthUavSlot = 8223u;
    static constexpr U32 kDirectNativeWaterRtSurfUavSlot = 8224u;
    static constexpr U32 kDirectNativeWorldTexDim = 2048u;
    static constexpr std::uint8_t kWorldTexOwnerBitSelfAvatar   = (1u << 0u);
    static constexpr std::uint8_t kWorldTexOwnerBitOtherAvatar  = (1u << 1u);
    static constexpr std::uint8_t kWorldTexOwnerBitImpostorBake = (1u << 2u);
    static constexpr std::uint8_t kWorldTexOwnerBitTerrain      = (1u << 3u);
    static constexpr std::uint8_t kWorldTexOwnerBitWorld        = (1u << 4u);
    static constexpr std::uint8_t kWorldTexOwnerBitHud          = (1u << 5u);

    // R114 (Punkt 6): Size bin index: 0 = <=256, 1 = 512, 2 = 1024, 3 = >=2048.
    inline constexpr U32 firedodoWorldTexSizeBin(U32 maxExtent) noexcept
    {
        if (maxExtent <= 256u) return 0u;
        if (maxExtent <= 512u) return 1u;
        if (maxExtent <= 1024u) return 2u;
        return 3u;
    }

    // R114 (Punkt 6): Mutually exclusive owner bucket:
    // 0 = SelfAv, 1 = OtherAv, 2 = ImpOnly, 3 = World, 4 = Unseen.
    inline constexpr U32 firedodoWorldTexOwnerBucket(std::uint8_t ownerMask) noexcept
    {
        if ((ownerMask & kWorldTexOwnerBitSelfAvatar) != 0u) return 0u;
        if ((ownerMask & kWorldTexOwnerBitOtherAvatar) != 0u) return 1u;
        if ((ownerMask & kWorldTexOwnerBitImpostorBake) != 0u) return 2u;
        if ((ownerMask & (kWorldTexOwnerBitTerrain | kWorldTexOwnerBitWorld | (1u << 5u))) != 0u) return 3u;
        return 4u;
    }

    // R114 (Punkt 6): Exact bytes above target goal if a resident texture of residentExtent
    // occupying slotBytes were lowered by whole mip steps down to targetGoalDim (>= 64 px).
    inline constexpr U64 firedodoWorldTexBytesOverGoal(
        U32 residentExtent,
        U32 targetGoalDim,
        U64 slotBytes) noexcept
    {
        if (residentExtent <= 64u || targetGoalDim == 0u || slotBytes <= 4096u)
        {
            return 0u;
        }
        const U32 clampedGoal = (targetGoalDim < 64u) ? 64u : targetGoalDim;
        if (residentExtent <= clampedGoal)
        {
            return 0u;
        }
        U32 shift = 0u;
        U32 cur = residentExtent;
        while ((cur >> 1u) >= clampedGoal && cur > 64u && shift < 6u)
        {
            cur >>= 1u;
            ++shift;
        }
        if (shift == 0u)
        {
            return 0u;
        }
        const U64 areaDiv = 1ull << (shift * 2u);
        const U64 reducedBytes = (slotBytes / areaDiv > 4096ull) ? (slotBytes / areaDiv) : 4096ull;
        return (slotBytes > reducedBytes) ? (slotBytes - reducedBytes) : 0u;
    }

    // R115 (Punkt 5): Demand-driven bidirectional world texture mip policy constants & helpers.
    static constexpr U32 kImpostorBakeMaxTexDim = 512u;
    static constexpr U32 kDemandMipShrinkUnseenFloorDim = 256u;
    static constexpr U32 kDemandMipShrinkVisibleFloorDim = 256u;
    static constexpr std::uint8_t kDemandMipShrinkCooldownEpochs = 30u;     // ~60 s at 2 s/epoch
    static constexpr std::uint8_t kDemandMipShrinkImpOnlyEpochs = 3u;       // ~6 s
    static constexpr std::uint8_t kDemandMipShrinkOver2MipEpochs = 4u;      // ~8 s
    static constexpr std::uint8_t kDemandMipShrinkUnseenEpochs = 5u;        // ~10 s
    static constexpr std::uint8_t kDemandMipShrinkOver1MipSoftEpochs = 6u;  // ~12 s

    enum class WorldTexDemandShrinkKind : std::uint8_t
    {
        None = 0u,
        ImpostorOnly = 1u,
        OverGoal2Mip = 2u,
        Unseen = 3u,
        OverGoal1MipSoft = 4u
    };

    struct WorldTexDemandShrinkPlan
    {
        WorldTexDemandShrinkKind kind = WorldTexDemandShrinkKind::None;
        U32 targetDim = 0u;
        std::uint8_t requiredEpochs = 0u;
    };

    inline constexpr U32 firedodoComputeRiggedDistCapDim(float distSq) noexcept
    {
        if (!(distSq >= 0.0f)) return 1024u;
        if (distSq <= 64.0f) return kDirectNativeWorldTexDim; // <= 8 m: allow 2048 only if coverage demands it
        if (distSq < 225.0f) return 1024u;                    // 8..15 m
        if (distSq <= 784.0f) return 512u;                    // 15..28 m
        if (distSq <= 2304.0f) return 256u;                   // 28..48 m
        return 128u;                                          // > 48 m
    }

    inline constexpr U32 firedodoComputeRiggedScreenGoalDim(
        bool isSelfAvatar,
        bool isImpostorBake,
        float distSq,
        U32 screenCoverageGoalDim,
        U32 bakeMinExtent = 128u) noexcept
    {
        if (isImpostorBake)
        {
            const U32 minBake = (bakeMinExtent < 64u)
                ? 64u
                : ((bakeMinExtent > kImpostorBakeMaxTexDim) ? kImpostorBakeMaxTexDim : bakeMinExtent);
            const U32 distCap = firedodoComputeRiggedDistCapDim(distSq);
            const U32 maxBake = (distCap < kImpostorBakeMaxTexDim) ? distCap : kImpostorBakeMaxTexDim;
            const U32 upper = (maxBake < minBake) ? minBake : maxBake;
            const U32 raw = (screenCoverageGoalDim != 0u) ? screenCoverageGoalDim : upper;
            return (raw < minBake) ? minBake : ((raw > upper) ? upper : raw);
        }
        if (isSelfAvatar)
        {
            return kDirectNativeWorldTexDim;
        }
        const U32 distCap = firedodoComputeRiggedDistCapDim(distSq);
        const U32 floorDim = (distSq >= 0.0f && distSq <= 16.0f)
            ? 512u
            : ((distSq >= 0.0f && distSq < 225.0f) ? 256u
               : ((distSq >= 0.0f && distSq <= 784.0f) ? 128u : 64u));
        const U32 clampedFloor = (floorDim > distCap) ? distCap : floorDim;
        const U32 raw = (screenCoverageGoalDim != 0u) ? screenCoverageGoalDim : distCap;
        return (raw < clampedFloor) ? clampedFloor : ((raw > distCap) ? distCap : raw);
    }

    inline constexpr U32 firedodoComputeFastReplayAvatarGoalDim(
        bool isSelfAvatar,
        bool isImpostorBake,
        float distSq) noexcept
    {
        if (isImpostorBake)
        {
            const U32 cap = firedodoComputeRiggedDistCapDim(distSq);
            const U32 bounded = (cap > kImpostorBakeMaxTexDim) ? kImpostorBakeMaxTexDim : cap;
            return (bounded < 128u) ? 128u : bounded;
        }
        if (isSelfAvatar)
        {
            return kDirectNativeWorldTexDim;
        }
        if (!(distSq >= 0.0f)) return 1024u;
        if (distSq <= 16.0f) return kDirectNativeWorldTexDim; // <= 4 m
        if (distSq < 225.0f) return 1024u;                    // 4..15 m
        if (distSq <= 784.0f) return 512u;                    // 15..28 m
        if (distSq <= 2304.0f) return 256u;                   // 28..48 m
        return 128u;
    }

    inline constexpr WorldTexDemandShrinkPlan firedodoEvaluateWorldTexDemandShrinkTarget(
        U32 residentExtent,
        std::uint8_t ownerMask,
        U32 maxGoalDim,
        bool softBudgetTier) noexcept
    {
        if (residentExtent < 512u)
        {
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        if ((ownerMask & (kWorldTexOwnerBitSelfAvatar | kWorldTexOwnerBitTerrain | kWorldTexOwnerBitHud)) != 0u)
        {
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        if (ownerMask == kWorldTexOwnerBitImpostorBake)
        {
            const U32 rawGoal = (maxGoalDim != 0u) ? maxGoalDim : kImpostorBakeMaxTexDim;
            const U32 target = (rawGoal < 256u)
                ? 256u
                : ((rawGoal > kImpostorBakeMaxTexDim) ? kImpostorBakeMaxTexDim : rawGoal);
            if (residentExtent > target)
            {
                return {WorldTexDemandShrinkKind::ImpostorOnly, target, kDemandMipShrinkImpOnlyEpochs};
            }
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        if (ownerMask == 0u)
        {
            if (residentExtent > kDemandMipShrinkUnseenFloorDim)
            {
                return {WorldTexDemandShrinkKind::Unseen, kDemandMipShrinkUnseenFloorDim, kDemandMipShrinkUnseenEpochs};
            }
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        if (maxGoalDim == 0u)
        {
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        const U32 effGoal = (maxGoalDim < 64u)
            ? 64u
            : ((maxGoalDim > kDirectNativeWorldTexDim) ? kDirectNativeWorldTexDim : maxGoalDim);
        if (effGoal <= (kDirectNativeWorldTexDim >> 2u) && residentExtent >= (effGoal << 2u))
        {
            const U32 withHeadroom = effGoal << 1u;
            const U32 target = (withHeadroom < kDemandMipShrinkVisibleFloorDim)
                ? kDemandMipShrinkVisibleFloorDim
                : ((withHeadroom > kDirectNativeWorldTexDim) ? kDirectNativeWorldTexDim : withHeadroom);
            if (residentExtent > target)
            {
                return {WorldTexDemandShrinkKind::OverGoal2Mip, target, kDemandMipShrinkOver2MipEpochs};
            }
        }
        if (softBudgetTier && residentExtent >= 1024u && residentExtent >= (effGoal << 1u))
        {
            const U32 target = (effGoal < 512u)
                ? 512u
                : ((effGoal > kDirectNativeWorldTexDim) ? kDirectNativeWorldTexDim : effGoal);
            if (residentExtent > target)
            {
                return {WorldTexDemandShrinkKind::OverGoal1MipSoft, target, kDemandMipShrinkOver1MipSoftEpochs};
            }
        }
        return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
    }

    // R124 (Granskning 3.4): Refine visible demand-mip shrink plans with live GPU mip feedback.
    // - ImpostorOnly and Unseen do not depend on main-view GPU sampling feedback and pass through.
    // - OverGoal2Mip and OverGoal1MipSoft MUST have live GPU feedback (gpuMinMip < 16) proving
    //   at least 2 unused top mips (gpuMinMip >= 2) so we always retain +1 mip above what the GPU
    //   actually sampled (resident >> (gpuMinMip - 1)). Skipping visible trims without feedback or
    //   at gpuMinMip <= 1 eliminates UV-tiling and mip-0 bounce loops (67-69% re-upgrades in R121/122).
    inline constexpr WorldTexDemandShrinkPlan firedodoRefineDemandShrinkPlanWithGpuFeedback(
        WorldTexDemandShrinkPlan basePlan,
        U32 residentExtent,
        std::uint8_t gpuMinMip) noexcept
    {
        if (basePlan.kind == WorldTexDemandShrinkKind::None ||
            basePlan.kind == WorldTexDemandShrinkKind::ImpostorOnly ||
            basePlan.kind == WorldTexDemandShrinkKind::Unseen)
        {
            return basePlan;
        }
        if (gpuMinMip >= 16u || gpuMinMip <= 1u)
        {
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        const U32 shift = static_cast<U32>(gpuMinMip - 1u);
        const U32 rawFeedbackTarget = (shift < 16u) ? (residentExtent >> shift) : 64u;
        const U32 visibleFloor = (basePlan.kind == WorldTexDemandShrinkKind::OverGoal1MipSoft)
            ? 512u
            : kDemandMipShrinkVisibleFloorDim;
        const U32 feedbackTarget = (rawFeedbackTarget < visibleFloor)
            ? visibleFloor
            : ((rawFeedbackTarget > kDirectNativeWorldTexDim) ? kDirectNativeWorldTexDim : rawFeedbackTarget);
        const U32 finalTarget = (basePlan.targetDim > feedbackTarget) ? basePlan.targetDim : feedbackTarget;
        if (residentExtent <= finalTarget)
        {
            return {WorldTexDemandShrinkKind::None, residentExtent, 0u};
        }
        return {basePlan.kind, finalTarget, basePlan.requiredEpochs};
    }

    static constexpr U32 kDirectNativeImpostorAlbedoAtlasSrvSlot = 8210u;
    static constexpr U32 kDirectNativeImpostorNormalAtlasSrvSlot = 8211u;
    // Wave B (Etapp 3) reserved global SRV slots in [8212..8225] (within reserved gap [8192..8255]):
    static constexpr U32 kDirectNativePunctualLightsSrvSlot           = 8212u; // StructuredBuffer<FiredodoGpuPunctualLight> (128B stride)
    static constexpr U32 kDirectNativeTerrainRegionsSrvSlot           = 8213u; // StructuredBuffer<FiredodoGpuTerrainRegionMaterial> (256B stride)
    static constexpr U32 kDirectNativeWaterPreAlphaHdrSrvSlot         = 8214u; // Texture2D<float4> R16G16B16A16_FLOAT pre-water opaque+sky HDR
    static constexpr U32 kDirectNativeWaterSceneDepthSrvSlot          = 8215u; // Texture2D<float>  R32_FLOAT scene depth SRV during water pass
    static constexpr U32 kDirectNativeWaterExclusionMaskSrvSlot       = 8216u; // Texture2D<float>  R8_UNORM dry interior mask (>0.5 => discard water)
    static constexpr U32 kDirectNativePlanarMirrorSrvSlot             = 8217u; // Texture2D<float4> R16G16B16A16_FLOAT half-res planar mirror RT
    static constexpr U32 kDirectNativeMultiProbeRadianceBaseSrvSlot   = 8218u; // R86: 8218u = 16-probe TextureCubeArray<float4> radiance, 8219u = StructuredBuffer<FiredodoGpuLocalProbeMeta>
    static constexpr U32 kDirectNativeMultiProbeRadArraySrvSlot       = kDirectNativeMultiProbeRadianceBaseSrvSlot; // 8218u
    static constexpr U32 kDirectNativeMultiProbeMetaSrvSlot           = kDirectNativeMultiProbeRadianceBaseSrvSlot + 1u; // 8219u
    static constexpr U32 kDirectNativeMultiProbeIrradianceBaseSrvSlot = 8222u; // R86: 8222u = 16-probe TextureCubeArray<float4> irradiance
    static constexpr U32 kDirectNativeMultiProbeIrrArraySrvSlot       = kDirectNativeMultiProbeIrradianceBaseSrvSlot; // 8222u
    // Wave C (Etapp 4.3A) reserved global SRV slot in [8192..8255]:
    static constexpr U32 kDirectNativeGtaoOcclusionSrvSlot            = 8226u; // Texture2D<float4> R8G8B8A8_UNORM XeGTAO (.r=AO, .gba=world bent normal)
    // Fas 19 reserved global SRV slots in [8227..8229] (within reserved gap [8192..8255]):
    static constexpr U32 kDirectNativeWaterOpaqueShoreDepthSrvSlot    = 8227u; // Texture2D<float> R32_FLOAT opaque-only depth saved before Pass_TransparentAlphaPreWater
    static constexpr U32 kDirectNativeRegionWaterTableSrvSlot         = 8228u; // StructuredBuffer<FiredodoGpuRegionWaterEntry> (32B stride, <= 32 connected regions)
    static constexpr U32 kDirectNativeDrawTexMatrixSrvSlot            = 8229u; // StructuredBuffer<FiredodoGpuDrawTexMatrix2x3> (32B stride, <= 8192 unique matrices)
    static constexpr U32 kDirectNativeDxrReflSrvSlot                  = 8230u; // Texture2D<float> R8_UNORM unified screen-space sun shadow mask (DXR 6.2 + 16-tap PCSS)
    static constexpr U32 kDirectNativeScreenShadowMaskSrvSlot         = kDirectNativeDxrReflSrvSlot; // 8230u
    static constexpr U32 kDirectNativeDxrMetaExtrasSrvSlot            = 8231u; // StructuredBuffer<float4> (emissiveRgb.xyz, metallic.w) per DXR instance
    static constexpr U32 kDirectNativeProjectorShadowSrvSlot          = 8232u; // Texture2DArray<float> R32_FLOAT 2-slice spotlight shadow map
    static constexpr U32 kDirectNativeProjectorShadowMapDim           = 1024u;
    static constexpr U32 kDirectNativeProjectorShadowSlotCount        = 2u;
    static constexpr U32 kDirectNativeClusterCountX                   = 16u;
    static constexpr U32 kDirectNativeClusterCountY                   = 9u;
    static constexpr U32 kDirectNativeClusterCountZ                   = 24u;
    static constexpr U32 kDirectNativeClusterTotalCount               =
        kDirectNativeClusterCountX * kDirectNativeClusterCountY * kDirectNativeClusterCountZ; // 3456u
    static constexpr U32 kDirectNativeClusterMaxLightsPerCluster      = 128u;
    static constexpr U32 kDirectNativeClusterMaxLightIndices          =
        kDirectNativeClusterTotalCount * kDirectNativeClusterMaxLightsPerCluster; // 442368u (1.69 MiB for 512 global lights)
    static constexpr U32 kDirectNativeClusterLightGridSrvSlot         = 8233u; // StructuredBuffer<uint2> (offset, count)
    static constexpr U32 kDirectNativeClusterLightIndexSrvSlot        = 8234u; // StructuredBuffer<uint>
    // Dedicated Texture3D SRV slot for integrated 3D froxel volumetric fog LUT (8225u; kept strictly
    // separate from DXR DLSS-RR UAV slots 8235..8237 so enabling VolFog / Enhanced EEP with DXR+RR
    // never aliases rrDiffuseAlbedoD3D12 Texture2D UAV onto PSWaterMain's Texture3D lookup!).
    static constexpr U32 kDirectNativeVolFogFroxelSrvSlot             = 8225u; // Texture3D<float4> R16G16B16A16_FLOAT integrated 3D froxel volumetric fog LUT
    // Wildfire R153 (PT Steg 1A): Primary surface albedo + material flags G-buffer (R8G8B8A8_UNORM, sRGB albedo + packed flags).
    // Slots 8235..8237 are dedicated exclusively to DLSS-RR UAVs during DXR; 8238 is the Primary Albedo G-buffer SRV.
    static constexpr U32 kDirectNativeDxrPrimaryAlbedoSrvSlot         = 8238u;
    // Wildfire R154 (PT Steg 2 — ReSTIR DI): Dedicated reserved global SRV/UAV slots [8239..8246] (< 8256).
    static constexpr U32 kDirectNativeDxrVelocitySrvSlot              = 8239u; // Texture2D<float2> R16G16_FLOAT motion vectors
    static constexpr U32 kDirectNativeDxrRestirHistSrvSlot            = 8240u; // Texture2D<uint4>  R32G32B32A32_UINT previous reservoir history
    static constexpr U32 kDirectNativeDxrRestirHistUavSlot            = 8241u; // RWTexture2D<uint4> current post-spatial reservoir history
    static constexpr U32 kDirectNativeDxrRestirTempSrvSlot            = 8242u; // Texture2D<uint4>  intermediate temporal reservoir
    static constexpr U32 kDirectNativeDxrRestirTempUavSlot            = 8243u; // RWTexture2D<uint4> intermediate temporal reservoir
    static constexpr U32 kDirectNativeDxrRestirOutSrvSlot             = 8244u; // Texture2D<float4> R16G16B16A16_FLOAT raw ReSTIR DI radiance
    static constexpr U32 kDirectNativeDxrRestirOutUavSlot             = 8245u; // RWTexture2D<float4> raw ReSTIR DI radiance
    static constexpr U32 kDirectNativeDxrRestirDenoisedUavSlot        = 8246u; // RWTexture2D<float4> non-RR bilateral denoised ReSTIR DI radiance
    // Wildfire R155 (PT Steg 4 — Multi-Bounce GI + World-Space Radiance Cache + DLSS-RR Hit Distance):
    // Dedicated reserved global SRV/UAV slots [8247..8251] (< 8256).
    static constexpr U32 kDirectNativeDxrRrHitDistUavSlot             = 8247u; // RWTexture2D<float> R16_FLOAT DLSS-RR specular hit distance
    static constexpr U32 kDirectNativeDxrRadCacheKeysUavSlot          = 8248u; // RWStructuredBuffer<uint4> hash keys + last frame + level
    static constexpr U32 kDirectNativeDxrRadCacheAccumUavSlot         = 8249u; // RWStructuredBuffer<uint4> atomic fixed-point RGB + count
    static constexpr U32 kDirectNativeDxrRadCacheResolvedSrvSlot      = 8250u; // StructuredBuffer<float4> resolved smoothed irradiance + weight
    static constexpr U32 kDirectNativeDxrRadCacheResolvedUavSlot      = 8251u; // RWStructuredBuffer<float4> resolve pass output
    // Wildfire Weather Phase 3: 512x512 top-down orthographic roof shelter depth map (R32_FLOAT) shared by
    // ThinGBuffer prepass, forward PBR lit wetness/snow, and post-DLSS GPU precipitation.
    static constexpr U32 kDirectNativeWeatherShelterSrvSlot           = 8252u;
    // Wildfire Weather Phase 4: 256x256 world-space 2D cloud coverage map (R16_FLOAT) shared by
    // cloud shadows, VolFog sunbeams, volumetric 3D clouds, and water/sky reflections.
    static constexpr U32 kDirectNativeWeatherCloudMapSrvSlot          = 8253u;
    // Wildfire Weather Phase 4: Quarter-res temporally reprojected volumetric 3D clouds (R16G16B16A16_FLOAT).
    static constexpr U32 kDirectNativeWeatherVolCloudsSrvSlot         = 8254u;
    // The land around the camera in two maps of 256x256 R32_FLOAT heights (SeaLandMap), for what the depth does to waves.
    static constexpr U32 kDirectNativeWaterTerrainHeightSrvSlot       = 8255u;
    // Region Water AAA Foam: 512x512 mipmapped R8_UNORM tileable sea-foam texture (weather_water_foam.png).
    static constexpr U32 kDirectNativeWaterFoamSrvSlot                = 8220u;
    // Wildfire Phase 2 (ReBLUR): Dedicated demodulated Diffuse GI raw output UAV (R16G16B16A16_FLOAT).
    static constexpr U32 kDirectNativeDxrDiffGiUavSlot                = 8221u;
    static_assert(kDirectNativeDxrDiffGiUavSlot >= kDirectNativeWorldTexLowSlotLimit &&
                  kDirectNativeDxrDiffGiUavSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeVolFogFroxelSrvSlot != 8235u &&
                  kDirectNativeVolFogFroxelSrvSlot != 8236u &&
                  kDirectNativeVolFogFroxelSrvSlot != 8237u &&
                  kDirectNativeVolFogFroxelSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWeatherShelterSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWeatherCloudMapSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWeatherVolCloudsSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWaterTerrainHeightSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWaterFoamSrvSlot >= kDirectNativeWorldTexLowSlotLimit &&
                  kDirectNativeWaterFoamSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWaterFftAtlasSrvSlot >= kDirectNativeWorldTexLowSlotLimit &&
                  kDirectNativeWaterFftAtlasSrvSlot < kDirectNativeWaterRtSurfSrvSlot);
    static_assert(kDirectNativeWaterFoamSimSrvSlot >= kDirectNativeWorldTexLowSlotLimit &&
                  kDirectNativeWaterFoamSimSrvSlot < kDirectNativeWaterRtSurfSrvSlot);
    static_assert(kDirectNativeDxrRestirDenoisedUavSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeDxrRadCacheResolvedUavSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeDxrShadowUavSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeImpostorNormalAtlasSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeMultiProbeIrradianceBaseSrvSlot + 4u <= kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeGtaoOcclusionSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeWaterOpaqueShoreDepthSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeRegionWaterTableSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeDrawTexMatrixSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeDxrMetaExtrasSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeProjectorShadowSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static_assert(kDirectNativeClusterLightIndexSrvSlot < kDirectNativeWorldTexHighBaseSlot);
    static constexpr U32 kDirectNativeSamplerBankDescriptors = 16u;
    static constexpr U32 kDirectNativeSamplerBankCount = 3u;
    static constexpr U32 kDirectNativeSamplerHeapTotalDescriptors =
        kDirectNativeSamplerBankDescriptors * kDirectNativeSamplerBankCount;
    static constexpr U32 kDirectNativeSamplerSlotClampUnbiased = 8u;
    static constexpr U32 kDirectNativeWorldTexRowPitch = ((kDirectNativeWorldTexDim * 4u) + 255u) & ~255u;
    static constexpr U32 kDirectNativeShadowMapDim = 2048u;
    static constexpr U32 kDirectNativeCsmCascadeCount = 4u;
    static constexpr U32 kDirectNativeCsmStaticCacheCascadeCount = 4u;

    // Fas 19 (P0.2): Per-cascade [0..3] static CSM shadow cache metadata so each cascade slice
    // can hit/rebake independently on texel-snapped cascade movement and overlay only dynamic casters.
    struct FiredodoCsmCascadeStaticCacheSliceMeta
    {
        bool valid = false;
        bool hasWorldAnchor = false;
        double anchorLightX = 0.0;
        double anchorLightY = 0.0;
        double anchorLightZ = 0.0;
        std::array<std::int32_t, 3> quantizedSunDir{{0, 0, 0}};
        std::array<float, 16> cachedViewProj{};
        U64 staticArenaUploadedGen = 0u;
        U64 castersHash = 0u;
        U64 maskedTexReadyHash = 0u;
        U64 movedStaticCasterMask = 0u;
        U32 opaqueCasterCount = 0u;
        U32 maskedCasterCount = 0u;
        U64 lastBakeFrame = 0u;
        bool rtxReplaceShadowsActive = false;
        double orthoRadiusMeters = 0.0;
    };

    constexpr U32 firedodoWorldTexPoolIdxToSrvSlot(U32 wi) noexcept
    {
        return (wi < kDirectNativeWorldTexLowPoolCount)
            ? (kDirectNativeWorldTexBaseSlot + wi)
            : (kDirectNativeWorldTexHighBaseSlot + (wi - kDirectNativeWorldTexLowPoolCount));
    }

    constexpr U32 firedodoWorldTexSrvSlotToPoolIdx(U32 srvSlot) noexcept
    {
        if (srvSlot >= kDirectNativeWorldTexBaseSlot && srvSlot < kDirectNativeWorldTexLowSlotLimit)
        {
            return srvSlot - kDirectNativeWorldTexBaseSlot;
        }
        if (srvSlot >= kDirectNativeWorldTexHighBaseSlot && srvSlot < kDirectNativeWorldTexHighSlotLimit)
        {
            return kDirectNativeWorldTexLowPoolCount + (srvSlot - kDirectNativeWorldTexHighBaseSlot);
        }
        return kDirectNativeWorldTexPoolCount;
    }

    constexpr bool firedodoIsWorldTexSrvSlot(U32 srvSlot) noexcept
    {
        return firedodoWorldTexSrvSlotToPoolIdx(srvSlot) < kDirectNativeWorldTexPoolCount;
    }

    static_assert(firedodoWorldTexPoolIdxToSrvSlot(0u) == 6u);
    static_assert(firedodoWorldTexPoolIdxToSrvSlot(8185u) == 8191u);
    static_assert(firedodoWorldTexPoolIdxToSrvSlot(8186u) == 8256u);
    static_assert(firedodoWorldTexPoolIdxToSrvSlot(24575u) == 24645u);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(5u) == kDirectNativeWorldTexPoolCount);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(6u) == 0u);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(8191u) == 8185u);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(8192u) == kDirectNativeWorldTexPoolCount);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(8255u) == kDirectNativeWorldTexPoolCount);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(8256u) == 8186u);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(24645u) == 24575u);
    static_assert(firedodoWorldTexSrvSlotToPoolIdx(24646u) == kDirectNativeWorldTexPoolCount);

    struct D3D12SceneTextureKeyPacket
    {
        std::array<U64, kDirectNativeWorldTexSlotCount> expectedKeys{};
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> conflicts{};
        std::vector<U32> activeSlots;
        U32 expectedSlotCount = 0u;
        U32 conflictSlotCount = 0u;
        U64 digestSum = 0u;
        U64 digestXor = 0u;
        bool activeSlotsComplete = true;

        D3D12SceneTextureKeyPacket() = default;
        D3D12SceneTextureKeyPacket(const D3D12SceneTextureKeyPacket&) = default;
        D3D12SceneTextureKeyPacket(D3D12SceneTextureKeyPacket&&) noexcept = default;
        D3D12SceneTextureKeyPacket& operator=(D3D12SceneTextureKeyPacket&&) noexcept = default;

        D3D12SceneTextureKeyPacket& operator=(const D3D12SceneTextureKeyPacket& src)
        {
            if (this == &src)
            {
                return *this;
            }
            if (activeSlotsComplete && activeSlots.size() <= 8192u)
            {
                for (U32 wi : activeSlots)
                {
                    expectedKeys[wi] = 0u;
                }
            }
            else
            {
                expectedKeys.fill(0u);
            }
            if (src.activeSlotsComplete && src.activeSlots.size() <= 8192u)
            {
                for (U32 wi : src.activeSlots)
                {
                    expectedKeys[wi] = src.expectedKeys[wi];
                }
            }
            else
            {
                expectedKeys = src.expectedKeys;
            }
            if (conflictSlotCount > 0u || src.conflictSlotCount > 0u)
            {
                conflicts = src.conflicts;
            }
            activeSlots = src.activeSlots;
            expectedSlotCount = src.expectedSlotCount;
            conflictSlotCount = src.conflictSlotCount;
            digestSum = src.digestSum;
            digestXor = src.digestXor;
            activeSlotsComplete = src.activeSlotsComplete;
            return *this;
        }

        void clear() noexcept
        {
            if (activeSlotsComplete && activeSlots.size() <= 8192u)
            {
                for (U32 wi : activeSlots)
                {
                    expectedKeys[wi] = 0u;
                }
            }
            else
            {
                expectedKeys.fill(0u);
            }
            if (conflictSlotCount > 0u)
            {
                conflicts.fill(0u);
            }
            activeSlots.clear();
            expectedSlotCount = 0u;
            conflictSlotCount = 0u;
            digestSum = 0u;
            digestXor = 0u;
            activeSlotsComplete = true;
        }

        void note(U32 srvSlot, U64 expectedKey) noexcept
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount) return;
            const U64 mask = U64{1u} << (wi & 63u);
            U64& previous = expectedKeys[wi];
            if (expectedKey == 0u || (previous != 0u && previous != expectedKey))
            {
                if ((conflicts[wi >> 6u] & mask) == 0u)
                {
                    conflicts[wi >> 6u] |= mask;
                    ++conflictSlotCount;
                    U64 hc = (static_cast<U64>(wi) * 0x94D049BB133111EBull) ^ 0xA5A5F00DC0FFEE11ull;
                    hc = (hc ^ (hc >> 30u)) * 0xBF58476D1CE4E5B9ull;
                    hc ^= (hc >> 31u);
                    digestSum += hc;
                    digestXor ^= hc;
                }
                return;
            }
            if (previous == 0u)
            {
                previous = expectedKey;
                ++expectedSlotCount;
                if (activeSlotsComplete)
                {
                    try
                    {
                        activeSlots.push_back(wi);
                    }
                    catch (...)
                    {
                        activeSlotsComplete = false;
                    }
                }
                U64 h = (static_cast<U64>(wi) << 32u) ^ expectedKey;
                h += 0x9E3779B97F4A7C15ull;
                h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ull;
                h ^= (h >> 31u);
                digestSum += h;
                digestXor ^= h;
            }
        }

        bool matchesWorldSlotKey(U32 srvSlot, U64 currentKey) const noexcept
        {
            const U32 wi = firedodoWorldTexSrvSlotToPoolIdx(srvSlot);
            if (wi >= kDirectNativeWorldTexSlotCount) return false;
            return expectedKeys[wi] != 0u && expectedKeys[wi] == currentKey &&
                (conflicts[wi >> 6u] & (U64{1u} << (wi & 63u))) == 0u;
        }
    };

    struct D3D12WorldMediaLane
    {
        U64 owner = 0u;
        U64 key = 0u;
        U64 generation = 0u;
        U64 drawnFence = 0u;
        U32 epoch = 0u;
        U32 slot = kDirectNativeWorldTexSlotCount;
        U32 stagedRevision = 0u;
        U32 submittedRevision = 0u;
        U32 drawnRevision = 0u;
    };

    bool stageWorldMediaFrame(U64 owner, U32 epoch, U32 revision, U32 width, U32 height,
        std::span<const U8> bgra, U32& srvSlot, U64& bindingKey) noexcept;

    struct CutoverDisplayAndExposurePolicy
    {
        U32 transfer = 0u;        // 0=PbrNeutralSrgb, 1=ViewerLegacyNoPost, 4=AcesHillSrgb, 5=LinearSrgb
        bool hdr = true;
        bool legacy = false;      // sky->getReflectionProbeAmbiance(autoAdjust) == 0.f
        bool noPost = false;      // gSnapshotNoPost || legacy || (disablePostProcessing && floaterTools)
        float legacyGamma = 1.0f; // llclamp(sky->getGamma(), 0.01f, 8.0f) for ViewerLegacyNoPost
        float manualExposure = 1.0f;
        float tonemapMix = 1.0f;
        bool dynamicExposureEnabled = false;
        bool useSkySettings = false;
        bool cinematicEyeAdaptation = false;
        float exposureCoefficient = 0.175f;
        float exposureMin = 1.0f;
        float exposureMax = 1.0f;
        float diffuseLuminanceScale = 1.0f;
        float speedError = 0.1f;
        float speedTarget = 2.0f;
        float frameDeltaSeconds = 1.0f / 60.0f;
        U64 epoch = 1u;           // Increments on region change, camera cut (>32m), or world restart -> NoFade
        bool bloomEnabled = false;
        float bloomIntensity = 0.0f;
        float bloomThreshold = 1.0f;
        float bloomKnee = 0.5f;
        U32 bloomIterations = 5u;
        // Wave C (Etapp 4.3B / 5.1B): Physically-Based DoF & Native FSAA (FXAA/SMAA when DLSS == OFF)
        bool dofEnabled = false;
        float dofFocusDistance = 8.0f;
        float dofFNumber = 4.0f;
        float dofFocalLengthMm = 50.0f;
        float dofMaxCoCPixels = 12.0f;
        float dofFovRadians = 1.04719755f;
        U32 fsaaMode = 0u;        // 0=Off, 1=FXAA, 2=SMAA
        float casSharpness = 0.0f;
        // R152: Optional camera look grading profile + optical lens controls (0 = SL-Faithful default)
        U32 lookProfile = 0u;     // 0=SL-Faithful, 1=AgX Filmic, 2=Cinematic Club, 3=Vivid Daylight
        float lookVignette = 0.0f;
        float lookFilmGrain = 0.0f;
        U32 lookFrameIndex = 0u;
        // Weather Phase 6: Daytime sunlit thermal air shimmer (Heat Haze > 28 C)
        float weatherHeatHazeStrength = 0.0f; // [0..1.5]
        float weatherHeatHazeTimeSec = 0.0f;
        // Local exposure: dark and light places in the same picture come closer to each other. It works under every sky,
        // so noPost, which old skies set as well, does not turn it off; what turns it off leaves the strength at 0.
        float localExposure = 0.0f;   // [0..1], the slider
        float greyInTheOpen = 0.18f;  // what a grey card out in the open sends out under this sky, before the exposure
        float localExposurePart[3] = {0.0f, 0.0f, 1.0f}; // which part of the live picture this one shows: corner and size
    };

    struct FiredodoMultiProbeCaptureRequest
    {
        std::uint64_t probeKey = 0u;
        std::array<float, 3> originWorld{0.0f, 0.0f, 0.0f};
        float radius = 8.0f;
        float ambiance = 0.0f;
        std::shared_ptr<firedodo_native::CutoverProbeScene> scene;
    };

    struct FiredodoStaticArenaCopySpan
    {
        std::uint32_t dstBaseOffset = 0u;
        std::uint32_t srcDeltaOffset = 0u;
        std::uint32_t elementCount = 0u;
    };

    struct FiredodoD3D12NativeCutoverState
    {
        std::mutex mutex;
        U64 frameIndex = 0u;
        float timeSeconds = -1.0f;
        U32 viewportWidth = 1920u;
        U32 viewportHeight = 1080u;
        std::array<float, 3> cameraOrigin{128.0f, 128.0f, 25.0f};
        std::array<float, 3> sunDirection{0.35f, 0.45f, 0.82f};
        std::array<float, 16> viewMatrix{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 16> projMatrix{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 16> viewProjMatrix{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 16> invViewProjMatrix{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float, 2> jitterPixels{0.0f, 0.0f};
        std::array<float, 4> csmSplits{10.0f, 30.0f, 90.0f, 220.0f};
        std::array<std::array<float, 16>, 4> csmViewProj{};
        U32 projectorShadowCount = 0u;
        std::array<std::array<float, 16>, kDirectNativeProjectorShadowSlotCount> projectorShadowViewProj{};
        std::array<std::array<float, 4>, kDirectNativeProjectorShadowSlotCount> projectorShadowSphereCamRel{};
        std::vector<D3D12PickableObjectRecord> pickableObjects;
        std::vector<D3D12NativeSceneVertex> sceneVertices;
        std::vector<U32> sceneIndices;
        std::vector<D3D12NativeMeshDrawItem> sceneDraws;
        std::vector<PbrRoleUvPair> scenePbrRoleUvPairs;
        // Wave B (Etapp 3) scene inputs:
        std::vector<FiredodoGpuPunctualLight> punctualLights;
        std::array<U32, kFiredodoPunctualLightMaskWords> punctualLightSlotChangedMask{};
        std::vector<FiredodoGpuTerrainRegionMaterial> terrainRegions;
        std::vector<FiredodoGpuRegionWaterEntry> regionWaterEntries;
        std::vector<D3D12NativeSceneVertex> waterExclusionVertices;
        std::vector<U32> waterExclusionIndices;
        std::vector<D3D12NativeMeshDrawItem> waterExclusionDraws;
        bool cameraInsideWaterExclusion = false;
        SeaSurfaceFrame seaSurface{};
        // Weather Phase 5: CPU-harvested avatar foot capsule stamps for GPU Snow Trail Sim (SRV 8199u).
        // Each entry is 48 bytes (3x float4) matching HLSL FiredodoSnowTrailStampGpu.
        struct SnowTrailStampCpu48
        {
            std::array<float, 4> currAndPrevXY{0.0f, 0.0f, 0.0f, 0.0f};
            std::array<float, 4> geomAndStrength{0.0f, 0.11f, 0.0f, 1.0f};
            std::array<float, 4> dirAndShape{1.0f, 0.0f, 0.17f, 0.0f};
        };
        static_assert(sizeof(SnowTrailStampCpu48) == 48u, "SnowTrailStampCpu48 must be 48 bytes");
        std::vector<SnowTrailStampCpu48> weatherSnowTrailStampsCpu;
        bool bloomEnabled = false;
        float bloomIntensity = 0.0f;
        float bloomThreshold = 1.0f;
        float bloomKnee = 0.5f;
        U32 bloomIterations = 5u;
        // EEP Sky textures & parameters:
        U32 cloudNoiseTexSlot = 0u;
        U32 sunTexSlot = 0u;
        U32 moonTexSlot = 0u;
        std::array<float, 2> cloudScrollXY{0.0f, 0.0f};
        std::array<float, 4> cloudScaleCoverageDensity{1.0f, 0.42f, 0.42f, 0.25f}; // .x=scale, .y=coverage, .z=density, .w=variance
        std::array<float, 3> cloudColorRGB{0.78f, 0.84f, 0.94f};
        std::array<float, 3> moonDirection{0.0f, -0.45f, 0.89f};
        std::array<float, 2> moonPhaseAndBrightness{0.5f, 1.0f}; // .x=phase [0..1], .y=brightness
        std::array<float, 2> starBrightnessAndTime{1.0f, 0.0f};  // .x=starBrightness, .y=optional skyTime
        std::array<float, 4> sunBillboardUpAndScale{0.0f, 0.0f, 1.0f, 1.0f};  // .xyz=upAxisWS, .w=sunScale
        std::array<float, 4> moonBillboardUpAndScale{0.0f, 0.0f, 1.0f, 1.0f}; // .xyz=upAxisWS, .w=moonScale
        // Planar Hero Mirror & Multi-Probe (<= 4):
        bool planarMirrorActive = false;
        std::array<float, 4> planarMirrorPlaneWorld{0.0f, 0.0f, 1.0f, 0.0f}; // .xyz=normalWS, .w=dWorld (dot(N, P_world) + dWorld == 0)
        std::array<float, 16> planarMirrorViewProj{
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f};
        float planarMirrorIntensity = 1.0f;
        std::vector<FiredodoMultiProbeCaptureRequest> multiProbeRequests;
        std::array<ID3D12Resource*, kFiredodoMaxActiveMultiProbes> externalLocalProbeRadianceCubes{};
        std::array<ID3D12Resource*, kFiredodoMaxActiveMultiProbes> externalLocalProbeIrradianceCubes{};
        std::array<U32, kFiredodoMaxActiveMultiProbes> externalLocalProbeRadianceMips{{
            1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u}};
        std::vector<D3D12NativeSceneVertex> impostorBakeVertices;
        std::vector<U32> impostorBakeIndices;
        std::vector<D3D12NativeMeshDrawItem> impostorBakeDraws;
        std::vector<FiredodoAvatarImpostorBakeJob> impostorBakeJobs;
        std::vector<FiredodoAvatarImpostorBillboardItem> impostorBillboards;
        std::vector<FiredodoProxyMaterialDrawEntry> proxyMaterialDraws;
        bool proxyMaterialDrawsAnyTexMatrix = false;
        // Wave C (Etapp 4 & 5) scene inputs:
        bool debugAlphaActive = false;
        bool gtaoEnabled = false;
        float ssaoFactor = 1.0f;
        float ssaoEffect = 0.8f;
        float gtaoRadiusMeters = 3.2f;
        float ssaoMaxScale = 1.0f;
        bool dofEnabled = false;
        float dofFocusDistance = 8.0f;
        float dofFNumber = 4.0f;
        float dofFocalLengthMm = 50.0f;
        float dofMaxCoCPixels = 12.0f;
        float dofFovRadians = 1.04719755f;
        bool noPost = false;
        U32 fsaaMode = 0u; // 0=Off, 1=FXAA, 2=SMAA (when DLSS == OFF)
        std::vector<D3D12NativeSelectionOutlineItem> selectionOutlines;
        std::vector<D3D12NativeSceneVertex> selectionOutlineMeshVertices;
        std::vector<U32> selectionOutlineMeshIndices;
        std::vector<FiredodoD3D12SelectionVertex> selectionOutlineHudVertices;
        std::vector<FiredodoD3D12SelectionVertex> selectionOutlineVertices;
        U64 selectionOutlineSourceTriangles = 0u;
        D3D12NativeSelectionFaceOverlay selectionFaceOverlay;
        U32 selectionMoveHandleTriangles = 0u;
        U32 selectionRotateHandleTriangles = 0u;
        U32 selectionScaleHandleTriangles = 0u;
        D3D12SceneTextureKeyPacket sceneTextureKeyPacket;
        U64 localProbeSceneRegion = 0u;
        std::atomic<bool> localProbeCaptureRequested{false};
        std::shared_ptr<firedodo_native::CutoverProbeScene> localProbePendingScene;
        std::shared_ptr<CutoverLocalProbeState> directPresentLocalProbe;
        std::array<std::shared_ptr<const CutoverLocalProbePublication>, 3> directPresentLocalProbeFrames;
        U64 shadowPassesRecorded = 0u;
        U64 gbufferPassesRecorded = 0u;
        U64 deferredLightingPassesRecorded = 0u;
        ID3D12Device* directPresentDevice = nullptr;
        ID3D12CommandQueue* directPresentQueue = nullptr;
        ID3D12Resource* directPresentTargetD3D12 = nullptr;
        ID3D12Resource* directPresentWorldHdrD3D12 = nullptr;
        ID3D12Resource* directPresentWorldHdrUpscaledD3D12 = nullptr;
        ID3D12Resource* directPresentDepthD3D12 = nullptr;
        ID3D12Resource* directPresentUiDepthD3D12 = nullptr;
        ID3D12Resource* directPresentShadowDepthD3D12 = nullptr;
        U32 directPresentShadowMapDim = kDirectNativeShadowMapDim;
        U32 directPresentWorldRenderWidth = 0u;
        U32 directPresentWorldRenderHeight = 0u;
        U32 directPresentWorldHdrUpscaledWidth = 0u;
        U32 directPresentWorldHdrUpscaledHeight = 0u;
        U32 directPresentUiDepthWidth = 0u;
        U32 directPresentUiDepthHeight = 0u;
        ID3D12DescriptorHeap* directPresentRtvHeap = nullptr;
        ID3D12DescriptorHeap* directPresentDsvHeap = nullptr;
        U32 directPresentDsvDescriptorSize = 0u;
        ID3D12DescriptorHeap* directPresentSrvHeap = nullptr;
        ID3D12DescriptorHeap* directPresentSrvMasterHeap = nullptr;
        U32 directPresentSrvDescriptorSize = 0u;
        ID3D12Resource* directPresentDefaultTexD3D12[4] = {nullptr, nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentDefaultTexUpload[4] = {nullptr, nullptr, nullptr, nullptr};
        U64 directPresentDefaultTexUploadFence = 0u;
        bool directPresentDefaultTexUploaded = false;
        ID3D12Resource* directPresentWorldTexD3D12[kDirectNativeWorldTexSlotCount] = {};
        // Top mip extent of the current slot resource submitted to the direct queue. Zero means unsubmitted.
        U32 directPresentWorldTexSubmittedExtent[kDirectNativeWorldTexSlotCount] = {};
        // Source mip used as the top mip after an intentional GPU trim.
        std::uint8_t directPresentWorldTexFirstResidentMip[kDirectNativeWorldTexSlotCount] = {};
        bool directPresentWorldTexResourceInSrvState[kDirectNativeWorldTexSlotCount] = {};
        bool directPresentWorldTexDirty[kDirectNativeWorldTexSlotCount] = {};
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> dirtyWorldTexSlotBits{};
        std::array<U64, (kDirectNativeWorldTexSlotCount + 63u) / 64u> occupiedWorldTexSlotBits{};
        std::vector<U32> dirtyWorldTexSlots;
        std::vector<U32> freeWorldTexSlots;
        U32 worldTexEvictCursor = 0u;
        U64 directPresentWorldTexKey[kDirectNativeWorldTexSlotCount] = {};
        // Protected by mutex. Changes across owner reuse and device reset, including when staging survives.
        U64 directPresentWorldTexSlotGeneration[kDirectNativeWorldTexSlotCount] = {};
        U64 directPresentWorldTexLru[kDirectNativeWorldTexSlotCount] = {};
        U64 directPresentWorldTexLastUsedFrame[kDirectNativeWorldTexSlotCount] = {};
        // Accepted main-list use of the current slot key, independent of scene demand.
        std::array<U64, kDirectNativeWorldTexSlotCount> worldTexLastSubmittedFrame{};
        // Last viewer frame (+1) a HUD/UI draw used this WorldTex slot; protects HUD tabs from mip-trim/eviction.
        std::array<U64, kDirectNativeWorldTexSlotCount> worldTexLastHudSubmittedFrame{};
        std::array<U64, kDirectNativeWorldTexSlotCount> worldTexUploadedFrame{};
        D3D12WorldMediaLane worldMedia;
        std::bitset<kDirectNativeWorldTexSlotCount> worldMediaSlots;
        bool hasWorldMediaSlots = false;
        U64 worldTexFirstTrackedFrame = 0u;
        U64 worldTexTrackedSubmissions = 0u;
        // Accepted source extent is the decode acknowledgement. Width and height describe the staged payload.
        U32 directPresentWorldTexSrcExtent[kDirectNativeWorldTexSlotCount] = {};
        std::uint16_t directPresentWorldTexWidth[kDirectNativeWorldTexSlotCount] = {};
        std::uint16_t directPresentWorldTexHeight[kDirectNativeWorldTexSlotCount] = {};
        std::uint16_t directPresentWorldTexFormat[kDirectNativeWorldTexSlotCount] = {};
        std::uint8_t directPresentWorldTexMipCount[kDirectNativeWorldTexSlotCount] = {};
        U32 directPresentWorldTexGpuBytes[kDirectNativeWorldTexSlotCount] = {};
        // Adapter allocation requirement of the actual resource, independent of staged mip bytes.
        U64 directPresentWorldTexAllocationBytes[kDirectNativeWorldTexSlotCount] = {};
        bool directPresentWorldTexHasAlpha[kDirectNativeWorldTexSlotCount] = {};
        std::atomic<U64> directPresentWorldTexKeyAtomic[kDirectNativeWorldTexSlotCount] = {};
        std::atomic<U32> directPresentWorldTexSrcExtentAtomic[kDirectNativeWorldTexSlotCount] = {};
        std::atomic<bool> directPresentWorldTexHasAlphaAtomic[kDirectNativeWorldTexSlotCount] = {};
        std::atomic<bool> directPresentWorldTexIsFullyTransparentAtomic[kDirectNativeWorldTexSlotCount] = {};
        // R114 (Punkt 6): Per-10s-window owner bitmask and max requested screen-goal extent
        // for world texture VRAM breakdown (owner class, size histogram, bytes over goal).
        std::atomic<std::uint8_t> directPresentWorldTexWindowOwnerMaskAtomic[kDirectNativeWorldTexSlotCount] = {};
        std::atomic<std::uint16_t> directPresentWorldTexWindowMaxGoalDimAtomic[kDirectNativeWorldTexSlotCount] = {};
        // R115 (Punkt 5): Rolling ~2s-epoch demand-driven mip shrink state per slot.
        std::atomic<std::uint8_t> directPresentWorldTexDemandOwnerMaskAtomic[kDirectNativeWorldTexSlotCount] = {};
        // Persistent owner-class bitmask for the slot's resident lifetime (cleared only on slot
        // eviction/reuse) so brief camera zooms never strip avatar/animesh eviction grace.
        std::atomic<std::uint8_t> directPresentWorldTexPersistentOwnerMaskAtomic[kDirectNativeWorldTexSlotCount] = {};
        std::atomic<std::uint16_t> directPresentWorldTexDemandMaxGoalDimAtomic[kDirectNativeWorldTexSlotCount] = {};
        std::uint8_t directPresentWorldTexOverGoalEpochs[kDirectNativeWorldTexSlotCount] = {};
        std::uint8_t directPresentWorldTexDemandCooldownEpochs[kDirectNativeWorldTexSlotCount] = {};
        std::uint8_t directPresentWorldTexDemandShrinkKind[kDirectNativeWorldTexSlotCount] = {};
        std::uint16_t directPresentWorldTexDemandTargetDim[kDirectNativeWorldTexSlotCount] = {};
        std::uint16_t directPresentWorldTexDemandShrunkExtent[kDirectNativeWorldTexSlotCount] = {};
        std::uint8_t directPresentWorldTexDemandShrunkKind[kDirectNativeWorldTexSlotCount] = {};
        U32 directPresentWorldTexDemandShrunkSavedBytes[kDirectNativeWorldTexSlotCount] = {};
        U64 worldTexDemandEpochSerial = 0u;
        std::unordered_map<U64, U64> worldTexDemandCooldownUntilEpochByKey;
        U32 localProbeCount = 0u;
        std::array<std::array<float, 4>, kFiredodoMaxActiveMultiProbes> localProbePosAndRadius{};
        std::array<std::array<float, 4>, kFiredodoMaxActiveMultiProbes> localProbeExtentsAndAmbiance{};
        std::array<U64, kFiredodoMaxActiveMultiProbes> localProbeKeys{};
        std::array<std::array<float, 4>, kFiredodoMaxActiveMultiProbes> localProbeInvQuat{{
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f},
            {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
        std::array<float, 4> eepSunColorAndIntensity{0.52f, 0.50f, 0.46f, 1.0f};
        std::array<float, 4> eepAmbientColorAndProbeAmb{0.44f, 0.46f, 0.50f, 0.0f};
        std::array<float, 4> eepSkyZenithAndMoon{0.10f, 0.24f, 0.52f, 0.0f};
        std::array<float, 4> eepSkyHorizonAndHaze{0.46f, 0.64f, 0.84f, 1.0f};
        std::array<float, 4> eepCloudColorAndDensity{0.78f, 0.84f, 0.94f, 0.42f};
        std::array<float, 4> eepWaterFogColorAndDensity{0.04f, 0.22f, 0.34f, 0.25f};
        // By-value ordinary-main lighting. No LLRender state, uniform query or sky pointer.
        firedodo_native::TerrainLightingParameters pbrSkyLighting{};
        U64 pbrSkyLightingFrame = 0u;
        bool pbrSkyLightingReady = false;
        firedodo_weather::WeatherDaylight weatherDaylight{}; // pbrSkyLighting already has the weather's sun in it
        FiredodoEepSkyParams eepSkyParams{};
        U64 eepSkyParamsFrame = 0u;
        bool eepSkyParamsReady = false;
        CutoverDisplayAndExposurePolicy displayAndExposurePolicy{};
        U64 displayAndExposurePolicyFrame = 0u;
        bool displayAndExposurePolicyReady = false;
        U64 lastExposureEpochRegion = 0u;
        U64 lastExposureEpochSkyRev = 0u;
        U32 lastExposureEpochTransfer = 0xFFFFFFFFu;
        bool lastExposureEpochLegacy = false;
        bool lastExposureEpochNoPost = false;
        std::array<float, 3> lastExposureEpochCamOrigin{0.0f, 0.0f, 0.0f};
        bool hasLastExposureEpochCam = false;
        float waterHeight = 20.0f;
        U64 directPresentWorldTexLruClock = 0u;
        U32 nextFreeWorldTexSlotHint = 0u;
        U32 residentWorldTexGpuCount = 0u;
        U64 residentWorldTexGpuBytes = 0u;
        std::atomic<bool> worldTexResidencyPressure{false};
        // Diagnostic totals count logical replacements and queued budget retirements,
        // not physical fence-completed releases from the untyped deferred queue.
        U64 worldSlotReplacementsTotal = 0u;
        U64 worldGpuBudgetEvictionsTotal = 0u;
        std::unordered_map<std::uintptr_t, U32> directPresentWorldTexKeyToSlotIdx;
        std::unordered_map<std::uintptr_t, U64> directPresentWantedTexKeyLastFrame;
        std::atomic<std::uint64_t> staticVboSliceCacheEpoch{0u};
        std::atomic<U32> worldTexCommitSerialAtomic{1u};
        std::array<std::vector<std::uint8_t>, kDirectNativeWorldTexSlotCount> directPresentWorldTexCpuStaging{};
        std::vector<D3D12DeferredReleaseEntry> deferredReleaseQueue;
        std::vector<D3D12NativeSceneVertex> staticArenaDeltaVertices;
        std::vector<U32> staticArenaDeltaIndices;
        std::vector<FiredodoStaticArenaCopySpan> staticArenaVertCopySpans;
        std::vector<FiredodoStaticArenaCopySpan> staticArenaIdxCopySpans;
        U32 staticArenaTotalVerts = 0u;
        U32 staticArenaTotalIndices = 0u;
        U32 staticArenaDeadVerts = 0u;
        U32 staticArenaDeadIndices = 0u;
        bool staticArenaForceShrinkOrReset = false;
        U64 staticArenaGeneration = 1u;
        U64 staticArenaUploadedGen = 0u;
        U64 staticArenaContentRevision = 0u;
        std::array<float, 12> submittedDxrStaticWorldTransform{};
        firedodo_dxr_static::GeometryRange submittedDxrStaticRange{};
        U64 submittedDxrStaticSceneSerial = 0u;
        U64 submittedDxrStaticWorldFence = 0u;
        bool dxrPrePostActiveSlotValid = false;
        U32 dxrPrePostActiveSlot = 0u;
        U64 dxrPrePostTargetSerial = 0u;
        U32 staticArenaGpuUploadedVerts = 0u;
        U32 staticArenaGpuUploadedIndices = 0u;
        ID3D12Resource* directPresentStaticVertexDefault = nullptr;
        U32 directPresentStaticVertexCapBytes = 0u;
        ID3D12Resource* directPresentStaticIndexDefault = nullptr;
        U32 directPresentStaticIndexCapBytes = 0u;
        ID3D12Resource* directPresentStaticDeltaUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentStaticDeltaUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentStaticDeltaUploadMapped[3] = {nullptr, nullptr, nullptr};
        // Timestamp slots per frame:
        //   0..15 : frame/copy/shadow/opaque/alpha/prepass/hiz/gtao/lit/water/mirror/cluster
        //  16..17 : Round 126 (Step 0) graphics-queue GPU skinning dispatch start/end (when acSkin=0)
        //  18..19 : Round 126 (Step 0) avatar impostor atlas bake pass start/end
        //  20..21 : Wildfire R153 (PT Steg 0) DXR denoise + HDR composite start/end
        //  22..23 : Wildfire R153 (PT Steg 0) DLSS-RR / DLSS-SR evaluate start/end
        //  24..25 : Hand-tuned ReBLUR/A-Trous DXR denoiser pass start/end
        //  26     : HDR/water DXR composite pass start (end reuses slot 21)
        //  27     : Alpha prep end / Pass_TransparentAlpha start (ts27-ts3 = alpPrep, ts4-ts27 = alpDraw)
        //  28..29 : First scoped PPLL OIT bracket start/end inside Pass_TransparentAlpha
        //  30     : Post-DLSS VRS/TAA/Tonemap/UI epilogue start (ts5-ts30 = epPost)
        static constexpr U32 kDirectPresentTimestampSlotsPerFrame = 31u;
        ID3D12QueryHeap* directPresentTimestampQueryHeap = nullptr;
        ID3D12Resource* directPresentTimestampReadback = nullptr;
        U32 directPresentTimestampValidMask = 0u;
        std::atomic<U32> directPresentTimestampWrittenMasks[3] = {};
        U32 directPresentTimestampResolvedMasks[3] = {0u, 0u, 0u};
        U32 directPresentSlotSkinVerts[3] = {0u, 0u, 0u};
        bool directPresentSlotDlssWasRr[3] = {false, false, false};
        U64 directPresentGpuTimestampFreq = 0u;
        // Round 46 (Gap analysis Rang 2 / ARCH C10): sparse D3D12_QUERY_TYPE_PIPELINE_STATISTICS
        // (1 frame per 300: 0=ShadowCascade0, 1=Prepass, 2=Lit, 3=Alpha) with 0% overhead on 299/300 frames.
        static constexpr U32 kDirectPresentPipeStatsPerFrame = 4u;
        ID3D12QueryHeap* directPresentPipeStatsQueryHeap = nullptr;
        ID3D12Resource* directPresentPipeStatsReadback = nullptr;
        std::atomic<U32> directPresentPipeStatsWrittenMasks[3] = {};
        U32 directPresentPipeStatsResolvedMasks[3] = {0u, 0u, 0u};
        bool directPresentPipeStatsCaptureThisFrame = false;
        D3D12_QUERY_DATA_PIPELINE_STATISTICS lastPipeStats[kDirectPresentPipeStatsPerFrame]{};
        U32 lastPipeStatsMask = 0u;
        // Round 46: published frame timings for the closed-loop crowd budget regulator.
        std::atomic<U64> lastGpuTotalFrameMsBits{0u};
        // Raster-only GPU time (copyUpload + shadow + planarMirror + opaque + alpha), excluding
        // DXR/PT Full trace, denoise, and DLSS-RR so ray tracing does not pin avatar crowd caps.
        std::atomic<U64> lastGpuRasterFrameMsBits{0u};
        std::atomic<U64> lastCpuHarvestMsBits{0u};
        // Round 120: avatar-only Step 2bAv harvest timing so static room geometry (2a) does not
        // poison avatar seat regulation or permanently block seat recovery in decorated clubs.
        std::atomic<U64> lastCpuAvatarHarvestMsBits{0u};
        // Round 41: lightweight GPU timestamp ring measuring D3D12RiggedArenaCompact copy duration.
        static constexpr U32 kRiggedCompactTsSlots = 4u;
        struct RiggedCompactGpuTimestampSlot
        {
            bool pending = false;
            bool hard = false;
            U32 frameNum = 0u;
            U32 vertCopyRegions = 0u;
            U32 idxCopyRegions = 0u;
            U64 retireFence = 0u;
            U64 copiedBytes = 0u;
            U64 newCapBytes = 0u;
        };
        ID3D12QueryHeap* riggedCompactTsQueryHeap = nullptr;
        ID3D12Resource* riggedCompactTsReadback = nullptr;
        U32 riggedCompactTsNextSlot = 0u;
        RiggedCompactGpuTimestampSlot riggedCompactTsSlots[kRiggedCompactTsSlots]{};
        D3D12FramePerfStats lastFramePerfStats{};
        D3D12MemoryAccountingStats lastMemoryStats{};
        std::atomic<U64> liveSliceCacheBytesAtomic{0u};
        std::atomic<U32> liveSliceCacheCountAtomic{0u};
        std::atomic<U64> liveRiggedCacheBytesAtomic{0u};
        std::atomic<U32> liveRiggedCacheCountAtomic{0u};
        ID3D12RootSignature* directPresentRootSig = nullptr;
        ID3D12PipelineState* directPresentShadowPso = nullptr;
        ID3D12PipelineState* directPresentShadowAlphaMaskPso = nullptr;
        ID3D12PipelineState* directPresentSkyPso = nullptr;
        ID3D12PipelineState* directPresentLitMeshPso = nullptr;
        ID3D12PipelineState* directPresentSelectionOutlinePso = nullptr;
        ID3D12PipelineState* directPresentFaceSelectionPso = nullptr;
        ID3D12PipelineState* directPresentAlphaMaskPso = nullptr;
        ID3D12PipelineState* directPresentAlphaDepthPrepassPso = nullptr;
        ID3D12PipelineState* directPresentRiggedAlphaCorePso = nullptr;
        ID3D12PipelineState* directPresentRiggedAlphaFringePso = nullptr;
        ID3D12PipelineState* directPresentRiggedPbrGeometricAlphaPso = nullptr;
        ID3D12PipelineState* directPresentAlphaPso = nullptr;
        ID3D12PipelineState* directPresentPbrGeometricAlphaPso = nullptr;
        ID3D12PipelineState* directPresentPbrAlphaBackCullPso = nullptr;
        ID3D12PipelineState* directPresentWaterPso = nullptr;
        ID3D12PipelineState* directPresentUiBatchPso = nullptr;
        ID3D12Resource* directPresentFrameCbvUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentFrameCbvUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentFrameCbvMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentPbrRoleUvUpload[3] = {};
        U32 directPresentPbrRoleUvUploadCapBytes[3] = {};
        void* directPresentPbrRoleUvMapped[3] = {};
        ID3D12Resource* directPresentVertexUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentVertexUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentVertexMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentSelectionUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentSelectionUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentSelectionMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentIndexUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentIndexUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentIndexMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentUiVertexUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentUiVertexUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentUiVertexMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentTexUploadArena[3] = {nullptr, nullptr, nullptr};
        U32 directPresentTexUploadArenaCapBytes[3] = {0u, 0u, 0u};
        void* directPresentTexUploadArenaMapped[3] = {nullptr, nullptr, nullptr};
        bool directPresentWorldStarted = false;
        static constexpr U32 kMaxSceneCmdLists = 12u;
        ID3D12CommandAllocator* directPresentCmdAlloc[3] = {nullptr, nullptr, nullptr};
        ID3D12GraphicsCommandList* directPresentCmdList = nullptr;
        ID3D12CommandAllocator* directPresentWorkerCmdAlloc[3][kMaxSceneCmdLists] = {};
        ID3D12GraphicsCommandList* directPresentWorkerCmdList[3][kMaxSceneCmdLists] = {};
        U32 vertexUploadLowDemandFrames[3] = {0u, 0u, 0u};
        U32 indexUploadLowDemandFrames[3] = {0u, 0u, 0u};
        ID3D12Fence* directPresentFence = nullptr;
        HANDLE directPresentFenceEvent = nullptr;
        U64 directPresentFenceValue = 0u;
        bool directPresentSubmissionUnfenced = false;
        U64 directPresentSlotFenceValues[3] = {0u, 0u, 0u};
        U64 directPresentFrameSerial = 0u;
        U32 directPresentTargetWidth = 0u;
        U32 directPresentTargetHeight = 0u;
        U32 directPresentTargetFormat = 0u;
        U64 drawIndexedCallsRecorded = 0u;
        U64 drawInstancedCallsRecorded = 0u;
        U32 lastFrame3DDrawCalls = 0u;
        U32 lastFrameShadowDrawCalls = 0u;
        U32 lastFrameUiDrawCalls = 0u;
        U32 lastFrameMoveHandleTriangles = 0u;
        U32 lastFrameRotateHandleTriangles = 0u;
        U32 lastFrameScaleHandleTriangles = 0u;
        U32 uploadedWorldTexturesCount = 0u;
        ID3D12Resource* directPresentUiLayerD3D12 = nullptr;
        ID3D12Resource* directPresentCompositeD3D12 = nullptr;
        bool directPresentHdr10Active = false;
        float directPresentHdrPaperWhiteNits = 203.0f;
        float directPresentHdrPeakNits = 1000.0f;
        float directPresentHdrMaxFullFrameNits = 800.0f;
        // Fas 19 (Problem A, Problem C & P0.2) GPU targets, PSOs, upload rings & per-frame diagnostics:
        ID3D12Resource* waterOpaqueShoreDepthD3D12 = nullptr;
        U32 waterOpaqueShoreDepthWidth = 0u;
        U32 waterOpaqueShoreDepthHeight = 0u;
        bool waterOpaqueShoreDepthValidThisFrame = false;
        ID3D12Resource* directPresentCsmStaticShadowCacheD3D12 = nullptr;
        std::array<FiredodoCsmCascadeStaticCacheSliceMeta, kDirectNativeCsmStaticCacheCascadeCount> csmStaticCacheCascades{};
        ID3D12PipelineState* directPresentPreWaterAlphaDepthPso = nullptr;
        ID3D12PipelineState* bindlessPreWaterAlphaDepthPso = nullptr;
        ID3D12Resource* directPresentRegionWaterUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentRegionWaterUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentRegionWaterMapped[3] = {nullptr, nullptr, nullptr};
        ID3D12Resource* directPresentDrawTexMatrixUpload[3] = {nullptr, nullptr, nullptr};
        U32 directPresentDrawTexMatrixUploadCapBytes[3] = {0u, 0u, 0u};
        void* directPresentDrawTexMatrixMapped[3] = {nullptr, nullptr, nullptr};
        U32 lastPreWaterAlphaDraws = 0u;
        U32 lastPostWaterAlphaDraws = 0u;
        U32 lastPreWaterBodyDepthDraws = 0u;
        U32 lastActiveWaterRegions = 0u;
        U32 lastUniqueDrawTexMatricesUploaded = 0u;
        U32 lastCsmStaticCacheHitMask = 0u;
        bool lastShoreDepthSaved = false;
    };

    using D3D12NativeSceneInput = FiredodoD3D12NativeCutoverState;

    inline void resetDirectNativeTimestampSlotMasks(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot) noexcept
    {
        if (slot < 3u)
        {
            st.directPresentTimestampValidMask &= ~(1u << slot);
            st.directPresentTimestampResolvedMasks[slot] = 0u;
            st.directPresentTimestampWrittenMasks[slot].store(0u, std::memory_order_relaxed);
        }
    }

    inline void noteDirectNativeTimestampMask(
        FiredodoD3D12NativeCutoverState& st,
        U32 slot,
        U32 bitMask) noexcept
    {
        if (slot < 3u)
        {
            st.directPresentTimestampWrittenMasks[slot].fetch_or(bitMask, std::memory_order_relaxed);
        }
    }

    inline void noteWorldTexWindowDemand(
        FiredodoD3D12NativeCutoverState& st,
        U32 poolIdx,
        std::uint8_t ownerBit,
        U32 goalDim) noexcept
    {
        if (poolIdx >= kDirectNativeWorldTexSlotCount) return;
        if (ownerBit != 0u)
        {
            const std::uint8_t prevMask =
                st.directPresentWorldTexWindowOwnerMaskAtomic[poolIdx].load(std::memory_order_relaxed);
            if ((prevMask & ownerBit) == 0u)
            {
                st.directPresentWorldTexWindowOwnerMaskAtomic[poolIdx].fetch_or(
                    ownerBit, std::memory_order_relaxed);
            }
            const std::uint8_t prevDemandMask =
                st.directPresentWorldTexDemandOwnerMaskAtomic[poolIdx].load(std::memory_order_relaxed);
            if ((prevDemandMask & ownerBit) == 0u)
            {
                st.directPresentWorldTexDemandOwnerMaskAtomic[poolIdx].fetch_or(
                    ownerBit, std::memory_order_relaxed);
            }
            const std::uint8_t prevPersistMask =
                st.directPresentWorldTexPersistentOwnerMaskAtomic[poolIdx].load(std::memory_order_relaxed);
            if ((prevPersistMask & ownerBit) == 0u)
            {
                st.directPresentWorldTexPersistentOwnerMaskAtomic[poolIdx].fetch_or(
                    ownerBit, std::memory_order_relaxed);
            }
        }
        if (goalDim > 0u)
        {
            const std::uint16_t goal16 = static_cast<std::uint16_t>(
                (goalDim > 65535u) ? 65535u : goalDim);
            std::uint16_t cur =
                st.directPresentWorldTexWindowMaxGoalDimAtomic[poolIdx].load(std::memory_order_relaxed);
            while (goal16 > cur &&
                   !st.directPresentWorldTexWindowMaxGoalDimAtomic[poolIdx].compare_exchange_weak(
                       cur, goal16, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
            std::uint16_t curDemand =
                st.directPresentWorldTexDemandMaxGoalDimAtomic[poolIdx].load(std::memory_order_relaxed);
            while (goal16 > curDemand &&
                   !st.directPresentWorldTexDemandMaxGoalDimAtomic[poolIdx].compare_exchange_weak(
                       curDemand, goal16, std::memory_order_relaxed, std::memory_order_relaxed))
            {
            }
        }
    }

    inline void noteWorldTexSrvSlotDemand(
        FiredodoD3D12NativeCutoverState& st,
        U32 srvSlot,
        std::uint8_t ownerBit,
        U32 goalDim) noexcept
    {
        if (!firedodoIsWorldTexSrvSlot(srvSlot)) return;
        noteWorldTexWindowDemand(st, firedodoWorldTexSrvSlotToPoolIdx(srvSlot), ownerBit, goalDim);
    }

    inline bool isWorldTexSlotHudProtected(
        const FiredodoD3D12NativeCutoverState& st,
        U32 poolIdx,
        U64 curViewerFrame,
        U64 windowFrames = 7200u) noexcept
    {
        if (poolIdx >= kDirectNativeWorldTexSlotCount) return false;
        const U64 stamp = st.worldTexLastHudSubmittedFrame[poolIdx];
        if (stamp == 0u) return false;
        const U64 lastHudFrame = stamp - 1u;
        return (curViewerFrame == 0u) || (curViewerFrame <= lastHudFrame + windowFrames);
    }

    inline void clearWorldTexDemandTrackingSlot(
        FiredodoD3D12NativeCutoverState& st,
        U32 poolIdx) noexcept
    {
        if (poolIdx >= kDirectNativeWorldTexSlotCount) return;
        st.worldTexLastHudSubmittedFrame[poolIdx] = 0u;
        st.directPresentWorldTexWindowOwnerMaskAtomic[poolIdx].store(0u, std::memory_order_relaxed);
        st.directPresentWorldTexWindowMaxGoalDimAtomic[poolIdx].store(0u, std::memory_order_relaxed);
        st.directPresentWorldTexDemandOwnerMaskAtomic[poolIdx].store(0u, std::memory_order_relaxed);
        st.directPresentWorldTexPersistentOwnerMaskAtomic[poolIdx].store(0u, std::memory_order_relaxed);
        st.directPresentWorldTexDemandMaxGoalDimAtomic[poolIdx].store(0u, std::memory_order_relaxed);
        st.directPresentWorldTexOverGoalEpochs[poolIdx] = 0u;
        st.directPresentWorldTexDemandCooldownEpochs[poolIdx] = 0u;
        st.directPresentWorldTexDemandShrinkKind[poolIdx] = 0u;
        st.directPresentWorldTexDemandTargetDim[poolIdx] = 0u;
        st.directPresentWorldTexDemandShrunkExtent[poolIdx] = 0u;
        st.directPresentWorldTexDemandShrunkKind[poolIdx] = 0u;
        st.directPresentWorldTexDemandShrunkSavedBytes[poolIdx] = 0u;
    }

    FiredodoD3D12NativeCutoverState& nativeCutoverState() noexcept;

    const char* firedodoGetNativeCutover3DAndSkyHlsl() noexcept;
    const char* firedodoGetFallbackUiBatchHlsl() noexcept;

    bool firedodoUploadNativeD3D12WorldTextureRGBA8(
        U64 textureKey,
        U32 width,
        U32 height,
        const std::uint8_t* rgbaPixels,
        U32& outSrvSlot,
        bool flipY = false,
        U32 srcComponents = 4u,
        bool isAlphaOnlyFormat = false) noexcept;

    void appendProceduralBoxMeshForPickable(
        const D3D12PickableObjectRecord& obj,
        std::vector<D3D12NativeSceneVertex>& ioVerts,
        std::vector<U32>& ioIndices,
        std::vector<D3D12NativeMeshDrawItem>& ioDraws,
        const std::array<float, 16>* customWorldMatrixCamRel = nullptr);

    bool stageDirectNativeWorldTextureLocked(
        FiredodoD3D12NativeCutoverState& st,
        U64 textureKey,
        U32 srcWidth,
        U32 srcHeight,
        const std::uint8_t* srcRgbaPixels,
        U32& outSrvSlot,
        bool flipY = false,
        U32 srcComponents = 4u,
        bool isAlphaOnlyFormat = false) noexcept;

    bool isNativeD3D12DeviceRemoved(ID3D12Device* device, ID3D12Fence* fence) noexcept;
    bool drainNativeD3D12Queue(ID3D12Device* device, ID3D12CommandQueue* queue,
        ID3D12Fence* fence, HANDLE fenceEvent, U64& fenceValue,
        const char* phase, bool allowRemovedDevice) noexcept;
    bool releaseDirectNativePresentTargetLocked(FiredodoD3D12NativeCutoverState& st) noexcept;

    bool tryPickObjectRayLocked(
        const FiredodoD3D12NativeCutoverState& st,
        S32 screenX,
        S32 screenY,
        U32& outObjectDrawId,
        float& outNormalizedDepth) noexcept;

    bool tryPickObjectUuidRayLocked(
        const FiredodoD3D12NativeCutoverState& st,
        S32 screenX,
        S32 screenY,
        bool allowUnselectable,
        LLUUID& outObjectUuid,
        std::uintptr_t& outRegionKey,
        float& outNormalizedDepth,
        float* outHitDistanceMeters = nullptr) noexcept;

    bool ensureAndRenderDirectNativePresentTargetLocked(
        FiredodoD3D12NativeCutoverState& st,
        U32 width,
        U32 height,
        ID3D12Resource* swapChainBackBuffer = nullptr,
        bool allowOffscreenNativeUi = false,
        const ::FiredodoDxrPrePostDispatch* prePostDxr = nullptr,
        bool* outPrePostDispatched = nullptr) noexcept;

} // namespace firedodo_d3d12_cutover

using namespace firedodo_d3d12_cutover;

using FiredodoNativeD3D12FullCutoverCheckFn = bool (*)() noexcept;
using FiredodoNativeD3D12UiBatchRecordFn = bool (*)(
    U32 mode,
    U32 count,
    const float* vertices4f,
    const float* texcoords2f,
    const std::uint8_t* colors4u,
    U32 glTexName,
    const float* uiTranslation3f,
    const float* uiScale3f,
    const LLAppliedScissor& scissor,
    bool defaultFramebuffer) noexcept;

void firedodoRegisterNativeD3D12UiRenderHooks(
    FiredodoNativeD3D12FullCutoverCheckFn cutoverCheckFn,
    FiredodoNativeD3D12UiBatchRecordFn uiBatchRecordFn) noexcept;

bool firedodoNotifyWorldTextureRawCreated(
    U64 textureKey,
    U32 width,
    U32 height,
    const std::uint8_t* rawPixels,
    U32 srcComponents = 4u,
    bool isAlphaOnlyFormat = false,
    bool allowNewSlotAllocation = false) noexcept;

const LLUUID& firedodoWorldBc5TrialTexture() noexcept;
bool firedodoWorldBc5TrialUsesSelection() noexcept;
bool firedodoWorldBc5TrialUsesScene() noexcept;
U32 firedodoNoteWorldBc5TrialUse(U64 textureKey, bool isGltfNormal, bool sceneTrial = false) noexcept;
U32 firedodoWorldBc5TrialRawExtent(U64 textureKey) noexcept;

bool firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(const U8 assetUuidBytes[16], U64 textureKey, class LLViewerFetchedTexture* ownerTex, S32 requestedGoalDim, bool wantBc5Normal);
bool firedodoRequestD3D12WorldBcnDiskCacheWarmLoad(const U8 assetUuidBytes[16], U64 textureKey, class LLViewerFetchedTexture* ownerTex, S32 requestedGoalDim, bool wantBc5Normal, bool* outEnqueuedNewRead);
U32 firedodoGetD3D12WorldTexPressureMaxDim() noexcept;
bool firedodoMayHaveD3D12WorldBcnDiskCacheFile(const U8 assetUuidBytes[16], U64 textureKey, bool wantBc5Normal) noexcept;
bool firedodoShouldHoldD3D12WorldBcnCacheFetch(U64 textureKey, S32 desiredDiscard, S32 fullWidth, S32 fullHeight);
void firedodoTagAsyncWorldTexEncodeAssetMeta(U64 textureKey, const U8 assetUuidBytes[16], U16 fullWidth, U16 fullHeight, bool isImmutableGridAsset);
void firedodoFetchWorldTextureAnew(U64 textureKey) noexcept;

bool firedodoBindDirectNativeD3D12Context(
    void* d3d12Device,
    void* d3d12Queue,
    U32 swapChainFormat = 0u) noexcept;

void firedodoBindDirectNativeD3D12UiOverlay(
    void* uiOverlayResourceD3D12,
    bool worldStarted) noexcept;

bool firedodoReleaseDirectNativeD3D12PresentResources() noexcept;

bool firedodoIsNativeD3D12FullCutoverActive() noexcept;

struct FiredodoDxrPrePostDispatch
{
    void (*preLitCallback)(void* context, uint64_t worldSubmission, ID3D12Resource** outSunShadowTex) noexcept = nullptr;
    void (*callback)(void* context, uint64_t worldSubmission, ID3D12Resource** outReflectionTex) noexcept = nullptr;
    void* context = nullptr;
};

ID3D12Resource* firedodoAcquireDirectNativeD3D12PresentTarget(
    U32 width,
    U32 height,
    void* swapChainBackBufferD3D12 = nullptr) noexcept;
ID3D12Resource* firedodoAcquireDirectNativeD3D12PresentTarget(
    U32 width,
    U32 height,
    void* swapChainBackBufferD3D12,
    U64* outWorldSubmission) noexcept;
ID3D12Resource* firedodoAcquireDirectNativeD3D12PresentTarget(
    U32 width,
    U32 height,
    void* swapChainBackBufferD3D12,
    U64* outWorldSubmission,
    const FiredodoDxrPrePostDispatch* prePostDxr,
    bool* outPrePostDispatched = nullptr) noexcept;

bool firedodoPrepareNativeD3D12DlssFrame(
    std::uint32_t outputWidth,
    std::uint32_t outputHeight,
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    float* outSharpness,
    bool* outResetHistory) noexcept;

bool firedodoRecordNativeD3D12ShadowPass(
    const float* sunDir3f,
    const float* cameraOrigin3f,
    float nearClip,
    float farClip) noexcept;

bool firedodoRecordNativeD3D12GBufferPass(U32 width, U32 height) noexcept;

bool firedodoRecordNativeD3D12DeferredLightingAndPostPass(U32 width, U32 height) noexcept;

bool firedodoRecordNativeD3D12UiBatch(
    U32 mode,
    U32 count,
    const float* vertices4f,
    const float* texcoords2f,
    const std::uint8_t* colors4u,
    U32 glTexName,
    const float* uiTranslation3f,
    const float* uiScale3f,
    const LLAppliedScissor& scissor,
    bool defaultFramebuffer) noexcept;

bool firedodoTryNativeD3D12PickObject(
    S32 screenX,
    S32 screenY,
    U32& outObjectDrawId,
    float& outNormalizedDepth) noexcept;

bool firedodoTryNativeD3D12PickObjectUuid(
    S32 screenX,
    S32 screenY,
    LLUUID& outObjectUuid,
    float& outNormalizedDepth) noexcept;

bool firedodoTryNativeD3D12PickObjectUuid(
    S32 screenX,
    S32 screenY,
    bool allowUnselectable,
    LLUUID& outObjectUuid,
    std::uintptr_t* outRegionKey,
    float& outNormalizedDepth) noexcept;

bool firedodoIsAvatarD3D12Suppressed3D(const LLUUID& avatarId) noexcept;
bool firedodoIsAvatarD3D12SettledAnimatedProxy(const LLUUID& avatarId) noexcept;

void firedodoRegisterDrawInfoExtents(
    const LLDrawInfo* info,
    const F32* extMin,
    const F32* extMax,
    bool expandExisting = false) noexcept;

extern void firedodoSetNativeD3D12ZeroGlModeActive(bool active) noexcept;
extern bool firedodoIsNativeD3D12ZeroGlModeActive() noexcept;
extern void firedodoPushNativeD3D12UiPassScope() noexcept;
extern void firedodoPopNativeD3D12UiPassScope() noexcept;
extern bool firedodoIsNativeD3D12UiPassScopeActive() noexcept;
extern void firedodoSetNativeUiTrackedCullFace(U32 mode) noexcept;
extern U32 firedodoGetNativeUiTrackedCullFace() noexcept;
extern void firedodoSetNativeUiTrackedPolygonWireframe(bool wireframe) noexcept;
extern bool firedodoGetNativeUiTrackedPolygonWireframe() noexcept;
extern void firedodoSetNativeUiCustomViewport(bool active, S32 x, S32 y, S32 width, S32 height) noexcept;
extern bool firedodoGetNativeUiCustomViewport(S32 (&outBox)[4]) noexcept;

void firedodoBootstrapNativeD3D12UiHooks() noexcept;
void firedodoSyncNativeD3D12ZeroGlModeFromSettings() noexcept;
void firedodoBeginNativeD3D12UiFrame() noexcept;
void firedodoRecordNativeD3D12MainClear(
    bool clearColor,
    const float (&rgba)[4],
    bool clearDepth,
    float depth) noexcept;
void firedodoRecordNativeD3D12BoundTargetOrMainClear(
    bool clearColor,
    const float (&rgba)[4],
    bool clearDepth,
    float depth) noexcept;
void firedodoResetNativeD3D12UiEngineForTest() noexcept;

struct FiredodoNativeD3D12UiCounters
{
    U64 recordedUiDraws = 0u;
    U64 replayedUiDraws = 0u;
    U64 skippedPendingTextureDraws = 0u;
    U64 untexturedUiDraws = 0u;
    U64 worldFallbackTextureDraws = 0u;
    U64 uploadedUiTextures = 0u;
    U64 stagedSubImageUpdates = 0u;
    U64 copyOnNewTexNameCount = 0u;
    U64 rttClears = 0u;
    U64 rttCopies = 0u;
    U64 mainClears = 0u;
    U64 retiredResources = 0u;
    U32 activeTextureEntries = 0u;
    U32 activeRttEntries = 0u;
    U32 compiledPsoCount = 0u;
};

FiredodoNativeD3D12UiCounters firedodoQueryNativeD3D12UiCounters() noexcept;

bool firedodoReplayNativeD3D12UiForTest(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmdList,
    U32 slot,
    U32 mainWidth,
    U32 mainHeight,
    DXGI_FORMAT mainRtvFormat,
    D3D12_CPU_DESCRIPTOR_HANDLE mainRtv,
    const D3D12_CPU_DESCRIPTOR_HANDLE* mainDsv,
    bool reverseZ,
    U64 signalFenceValue) noexcept;

void firedodoRetireNativeD3D12UiForTest(U64 completedFenceValue) noexcept;

struct ScopedNativeD3D12UiPass
{
    bool mActive = false;

    explicit ScopedNativeD3D12UiPass(bool active) noexcept
        : mActive(active)
    {
        if (mActive)
        {
            gGL.flush();
            firedodoPushNativeD3D12UiPassScope();
        }
    }

    ~ScopedNativeD3D12UiPass() noexcept
    {
        if (mActive)
        {
            gGL.flush();
            firedodoPopNativeD3D12UiPassScope();
        }
    }

    ScopedNativeD3D12UiPass(const ScopedNativeD3D12UiPass&) = delete;
    ScopedNativeD3D12UiPass& operator=(const ScopedNativeD3D12UiPass&) = delete;
};

#ifndef FIREDODO_FAS11_BRIDGE_PACKETS_DEFINED
#define FIREDODO_FAS11_BRIDGE_PACKETS_DEFINED
struct FiredodoFrameGenInputsV2
{
    ID3D12Resource* hudlessColorResource = nullptr;
    ID3D12Resource* worldHdrLinearResource = nullptr;
    ID3D12Resource* uiColorAndAlphaResource = nullptr;
    ID3D12Resource* depthResource = nullptr;
    ID3D12Resource* motionVectorsResource = nullptr;
    ID3D12Resource* normalRoughnessResource = nullptr;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t renderWidth = 0u;
    uint32_t renderHeight = 0u;
    uint32_t hudlessFormat = 0u;
    uint32_t reverseZ = 0u;
    uint32_t cameraCutReset = 0u;
    uint32_t hdr10Active = 0u;
    uint32_t hudlessColorState = 0u;
    uint32_t uiColorAndAlphaState = 0u;
    uint32_t depthState = 0u;
    uint32_t motionVectorsState = 0u;
    uint32_t normalRoughnessState = 0u;
    uint32_t statePad0 = 0u;
    float motionVecScaleToUvX = 0.0f;
    float motionVecScaleToUvY = 0.0f;
    float jitterOffsetPxX = 0.0f;
    float jitterOffsetPxY = 0.0f;
    float nearZ = 0.0f;
    float farZ = 0.0f;
    float fovYRadians = 0.0f;
    float aspectRatio = 0.0f;
    float cameraPosWorld[3]{};
    float pad0 = 0.0f;
    float cameraFwd[3]{};
    float pad1 = 0.0f;
    float cameraRight[3]{};
    float pad2 = 0.0f;
    float cameraUp[3]{};
    float pad3 = 0.0f;
    float currProj[16]{};
    float clipToPrevClip[16]{};
};
struct FiredodoGpuInstanceMetaV1
{
    uint32_t vbArenaKind;
    uint32_t firstIndex;
    int32_t  baseVertex;
    uint32_t baseColorHeapIdx;
    uint32_t normalHeapIdx;
    uint32_t ormHeapIdx;
    uint32_t materialFlags;
    uint32_t samplerHeapIdx;
    float    baseColor[4];
    float    uvScaleAndCutoff[4];
};
static_assert(sizeof(FiredodoGpuInstanceMetaV1) == 64, "FiredodoGpuInstanceMetaV1 must be 64B");
struct FiredodoDxrBindlessSceneV1
{
    ID3D12DescriptorHeap* srvHeap;
    ID3D12DescriptorHeap* samplerHeap;
    uint32_t srvFrameDescriptorBase;
    uint32_t reflUavLogicalSlot;
    uint32_t shadowUavLogicalSlot;
    uint32_t instanceCount;
    ID3D12Resource* staticVbResource;
    ID3D12Resource* staticIbResource;
    uint32_t staticVertexCount;
    uint32_t staticIndexCount;
    uint64_t staticContentRevision;
    uint32_t staticFirstIndex;
    int32_t staticBaseVertex;
    uint64_t staticWorldSerial;
    uint64_t staticWorldFence;
    float staticWorldTransform[12];
    ID3D12Resource* skinnedVbResource;
    ID3D12Resource* riggedIbResource;
    uint32_t skinnedVertexCount;
    uint32_t riggedIndexCount;
    D3D12_GPU_VIRTUAL_ADDRESS instanceMetaGpuVa;
    ID3D12Resource* depthResource;
    ID3D12Resource* normalRoughnessResource;
    float invViewProj[16];
    float viewProj[16];
    float sunDirWorld[4];
    float cameraOriginWorld[4];
    ID3D12Resource* primaryAlbedoResource;
    ID3D12Resource* velocityResource;
    uint32_t punctualLightCount;
    uint32_t restirOpaqueActive;
    float camNearZ;
    float camFarZ;
    uint32_t restirLightSlotChangedMask[16];
    uint32_t restirTop4SrvLogicalSlot;
    uint32_t restirTop4UavLogicalSlot;
    uint32_t airLightSrvLogicalSlot;
    uint32_t airLightUavLogicalSlot;
    uint32_t restirGiSlotBase;
    uint32_t skyAndDynamicSlotBase;
    float frameDeltaSeconds;
    float rtxShadowPenumbra;
    bool depthIsPixelShaderResource;
    bool waterRtActive;
    ID3D12Resource* waterRtSurfResource;
    ID3D12Resource* waterRtHalfReflResource;
};
extern void firedodoQueryLastDxrGpuTimesMs(double* outAsMs, double* outTraceMs, double* outRestirMs = nullptr) noexcept;
extern void firedodoQueryLastDxrSubGpuTimesMs(double* outRadCacheMs, double* outWaterRtMs, double* outRestirGiMs = nullptr) noexcept;
#endif

struct FiredodoGpuDrawPacket
{
    float    worldRow0[4];
    float    worldRow1[4];
    float    worldRow2[4];
    float    prevWorldRow0[4];
    float    prevWorldRow1[4];
    float    prevWorldRow2[4];
    float    baseColorFactor[4];
    float    materialParams[4];
    float    texCoordScaleBias[4];
    float    pbrEmissiveRgb[4];
    uint32_t srvHeapIndices[4];
    uint32_t metaPacked[4];
};
static_assert(sizeof(FiredodoGpuDrawPacket) == 192, "FiredodoGpuDrawPacket must be 192B");

struct alignas(256) FiredodoBindlessPassFrameCB
{
    float    unjitteredViewProj[16];
    float    prevViewProjForCurrCamRel[16];
    float    activeShadowViewProj[16];
    float    frameSunDirAndIntensity[4];
    float    frameCameraOriginAndTime[4];
    float    viewportAndNearZ[4];
    uint32_t globalSrvSlots[4];
};
static_assert(sizeof(FiredodoBindlessPassFrameCB) == 256, "FiredodoBindlessPassFrameCB must be 256B");

struct alignas(16) FiredodoGpuCullBounds
{
    float    minCamRel[3];
    uint32_t indexCount;
    float    maxCamRel[3];
    uint32_t firstIndex;
    float    prevDeltaCamRel[3];
    float    prevExtentPad;
    int32_t  baseVertex;
    uint32_t drawPacketIdx;
    uint32_t packedBuckets;
    uint32_t cullFlags;
};
static_assert(sizeof(FiredodoGpuCullBounds) == 64, "FiredodoGpuCullBounds must be 64B");

struct FiredodoGpuIndirectDrawCmd
{
    uint32_t drawPacketIndex;
    uint32_t IndexCountPerInstance;
    uint32_t InstanceCount;
    uint32_t StartIndexLocation;
    int32_t  BaseVertexLocation;
    uint32_t StartInstanceLocation;
};
static_assert(sizeof(FiredodoGpuIndirectDrawCmd) == 24, "FiredodoGpuIndirectDrawCmd must be 24B");

void firedodoSetNativeD3D12UiSubpass(uint8_t subpass) noexcept;
void firedodoQueryNativeD3D12UiCacheStats(
    uint64_t* outHits,
    uint64_t* outMisses,
    uint64_t* outBypassed,
    bool* outLastFrameHit) noexcept;
void firedodoSetDirectNativeHdr10DisplayConfig(
    bool hdr10Active,
    float paperWhiteNits,
    float peakLuminanceNits,
    float maxFullFrameLuminanceNits) noexcept;
bool firedodoIsDirectNativeHdr10Active() noexcept;
bool firedodoQueryDirectNativeFrameGenInputsV2(FiredodoFrameGenInputsV2* outInputs) noexcept;
struct FiredodoDxrStaticPartV1
{
    firedodo_dxr_static::GeometryRange range{};
    float    worldTransform[12]{};
    FiredodoGpuInstanceMetaV1 instanceMeta{};
    float    hdrMaterialExtras[4]{}; // emissiveRgb[0..2], metallic[3]
    float    worldCenter[3]{};       // R78: live world-space center for camera-distance foliage LOD updates
    float    worldHalfExtents[3]{};  // Fynd 22: true world-space AABB half-extents (m) for emissive panel/floor shape
    float    skinnedAabbExtent = 0.0f; // R154c: world AABB diagonal (m) without overwriting meta.samplerHeapIdx
    bool     hasWorldCenter = false;
    bool     noShadowCaster = false; // R154c: fullbright/no-shadow prims reflect & emit GI (0x01) but never cast shadows (0x02/0x04)
    bool     noLocalLightShadowCaster = false; // R159f: compact lamp housings cast sun shadows (0x02) & reflect (0x01) without self-shadowing local lights (0x04)
    bool     isAttachment = false; // Fynd 10: unrigged/flexi avatar attachment — omit DXR static roof mask 0x08u
    bool     oneSided = false; // drawn from its front only: lamp rays ignore its back, so a lamp inside shines out
};

struct FiredodoNativeRrJitterProof
{
    bool valid = false;
    bool gateFresh = false;
    float packCameraJitterX = 0.0f;
    float packCameraJitterY = 0.0f;
    float rrPixelJitterX = 0.0f;
    float rrPixelJitterY = 0.0f;
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
};

bool firedodoQueryDirectNativeDxrBindlessSceneV1(
    ID3D12CommandQueue* consumerQueue,
    ID3D12Resource* reflUavTex,
    ID3D12Resource* shadowUavTex,
    FiredodoDxrBindlessSceneV1* outScene) noexcept;
bool firedodoQueryDirectNativeDxrClusteredReady() noexcept;
bool firedodoQueryDirectNativeDxrStaticPartsV1(
    ID3D12CommandQueue* consumerQueue,
    std::vector<FiredodoDxrStaticPartV1>* outParts,
    uint64_t* outSceneSerial,
    uint64_t* outWorldFence,
    ID3D12Resource** outStaticVbResource,
    ID3D12Resource** outStaticIbResource) noexcept;
bool firedodoQueryDirectNativeJitterPixels(float* outX, float* outY) noexcept;
FiredodoNativeRrJitterProof* firedodoExchangeRrJitterProofForTest(FiredodoNativeRrJitterProof* proof) noexcept;
uint32_t firedodoQueryDirectNativeDxrHdrCompositeCountForTest() noexcept;
void firedodoQueryDirectNativePhase11Telemetry(
    uint32_t* outBindlessActive,
    uint32_t* outIndirectActive,
    uint32_t* outIndirectBucketsDrawn,
    uint64_t* outGpuBcnEncodedTotal,
    uint64_t* outGpuBcnDiskQueuedTotal) noexcept;

void firedodoQueryDirectNativeStreamingV2Telemetry(
    uint64_t* outGpuBcnBc7EncodedTotal,
    uint64_t* outMipFeedbackHarvestCount) noexcept;
std::uint8_t firedodoQueryWorldTexPoolGpuMipFeedback(std::uint32_t poolIdx) noexcept;
std::uint8_t firedodoQueryWorldTexSrvSlotGpuMipFeedback(std::uint32_t srvSlot) noexcept;
void firedodoResetWorldTexPoolGpuMipFeedback(std::uint32_t poolIdx) noexcept;
bool firedodoIsGpuMipFeedbackEnabled() noexcept;
bool firedodoWorldTexPoolHasSemiAlpha(std::uint32_t poolIdx) noexcept;

bool firedodoGetNativeD3D12ActiveRenderSize(
    std::uint32_t* outRenderWidth,
    std::uint32_t* outRenderHeight,
    std::uint32_t* outOutputWidth,
    std::uint32_t* outOutputHeight) noexcept;

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight) noexcept;

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight) noexcept;

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight,
    std::uint8_t* outComponents) noexcept;

bool firedodoQueryD3D12DiskBcnWarmCommitInfo(
    const unsigned char assetUuid[16],
    std::uintptr_t textureKey,
    std::uint32_t* outFullWidth,
    std::uint32_t* outFullHeight,
    std::uint32_t* outLoadedWidth,
    std::uint32_t* outLoadedHeight,
    std::uint8_t* outComponents,
    bool* outIsAlphaMask) noexcept;

std::uint64_t firedodoComputeD3D12WorldTexBudgetForDiagnostics(
    std::uint64_t dxgiBudgetBytes,
    std::uint64_t dxgiUsageBytes,
    std::uint64_t worldResidentBytes,
    std::uint64_t worldBackedDxgiBytes) noexcept;

void firedodoQueryD3D12WorldTexSlabBudgetDiagnostics(
    std::uint64_t* outTotalSlabBytes,
    std::uint64_t* outUsedPlacedBytes,
    std::uint64_t* outWorldBackedDxgiBytes,
    std::uint32_t* outSlabCount) noexcept;

struct FiredodoRiggedBindCopySpan
{
    std::uint32_t dstBaseOffset = 0u;
    std::uint32_t srcDeltaOffset = 0u;
    std::uint32_t elementCount = 0u;
};

void firedodoPublishDirectNativeRiggedBindCopySpans(
    std::uint64_t arenaGeneration,
    const FiredodoRiggedBindCopySpan* vertSpans,
    std::uint32_t vertSpanCount,
    const FiredodoRiggedBindCopySpan* idxSpans,
    std::uint32_t idxSpanCount) noexcept;

struct FiredodoPhase15SkinningDiagnostics
{
    std::uint32_t lastRawJobCount = 0u;
    std::uint32_t lastSubJobCount = 0u;
    std::uint32_t lastDispatchGroupsX = 0u;
    std::uint32_t lastDispatchGroupsY = 0u;
    std::uint32_t lastDispatchedSkinVerts = 0u;
    std::uint32_t lastResidentSkinnedVerts = 0u;
    std::uint64_t skinnedCurrCapBytes = 0u;
    std::uint64_t riggedBindCapBytes = 0u;
};

void firedodoQueryPhase15SkinningDiagnostics(FiredodoPhase15SkinningDiagnostics* outDiag) noexcept;

const char* firedodoGetGpuBcnMipAndCompressComputeHlsl() noexcept;
const char* firedodoGetAvatarImpostorAtlasHlsl() noexcept;
const char* firedodoGetBindlessCsmIndirectComputeHlsl() noexcept;

bool firedodoQueryD3D12AvatarImpostorSlotValid(
    std::uint32_t atlasSlot,
    std::uint32_t expectedEpoch) noexcept;

bool firedodoQueryD3D12AvatarImpostorSlotState(
    std::uint32_t atlasSlot,
    std::uint32_t* outValidEpoch,
    bool* outBakedIsJellyDoll,
    bool* outBakedHadIncompleteTextures) noexcept;

inline bool firedodoQueryD3D12AvatarImpostorSlotState(
    std::uint32_t atlasSlot,
    std::uint32_t* outValidEpoch,
    bool* outBakedIsJellyDoll,
    bool* outBakedHadIncompleteTextures,
    bool* outBakedHadIncompleteMeshesOrSlices) noexcept
{
    if (outBakedHadIncompleteMeshesOrSlices)
    {
        *outBakedHadIncompleteMeshesOrSlices = false;
    }
    if (!firedodoQueryD3D12AvatarImpostorSlotState(
            atlasSlot, outValidEpoch, outBakedIsJellyDoll, outBakedHadIncompleteTextures))
    {
        return false;
    }
    if (outBakedHadIncompleteMeshesOrSlices && atlasSlot < kFiredodoAvatarImpostorMaxSlots)
    {
        *outBakedHadIncompleteMeshesOrSlices =
            (sImpostorSlotIncompleteMeshesOrSlices[atlasSlot].load(std::memory_order_relaxed) != 0u);
    }
    return true;
}

void firedodoInvalidateD3D12AvatarImpostorSlot(std::uint32_t atlasSlot) noexcept;

struct FiredodoWave1ACoreTelemetry
{
    float currentDlssMipBias = 0.0f;
    std::uint32_t samplerHeapTotalDescriptors = 0u;
    std::uint32_t samplerActiveBankIndex = 0u;
    std::uint64_t samplerActiveBankGpuHandlePtr = 0u;
    std::uint64_t impostorBakesCompletedTotal = 0u;
    std::uint32_t impostorValidSlotCount = 0u;
    std::uint32_t impostorBakesLastFrame = 0u;
    std::uint32_t impostorBillboardsDrawnLastFrame = 0u;
    std::uint32_t impostorShadowBillboardsDrawnLastFrame = 0u;
    std::uint64_t uiCachedLayerHits = 0u;
    std::uint64_t uiCachedLayerMisses = 0u;
    std::uint64_t uiCachedLayerBypassed = 0u;
    double worldTexRegistryMutexMaxWaitUs = 0.0;
    std::uint64_t worldTexRegistryMutexLockCount = 0u;
};

void firedodoQueryWave1ACoreTelemetry(FiredodoWave1ACoreTelemetry* outTelemetry) noexcept;

struct FiredodoWave2BCoreTelemetry
{
    std::uint32_t punctualLightsUploadedLastFrame = 0u;
    std::uint32_t additiveAlphaDrawsLastFrame = 0u;
    std::uint32_t terrainRegionsUploadedLastFrame = 0u;
    std::uint32_t waterExclusionDrawsLastFrame = 0u;
    std::uint32_t csmActiveCascadeCount = 0u;
    std::uint32_t csmShadowMapDim = 0u;
    std::uint32_t multiProbesBoundLastFrame = 0u;
    std::uint32_t bloomMipLevelsActive = 0u;
    float bloomIntensityAppliedLastFrame = 0.0f;
    bool bloomExecutedLastFrame = false;
    bool waterPreAlphaCopiedLastFrame = false;
    bool waterDepthSrvBoundLastFrame = false;
    bool planarMirrorRenderedLastFrame = false;
    std::uint64_t bloomPassesTotal = 0u;
    std::uint64_t planarMirrorPassesTotal = 0u;
    std::uint64_t waterExclusionPassesTotal = 0u;
};

void firedodoQueryWave2BCoreTelemetry(FiredodoWave2BCoreTelemetry* outTelemetry) noexcept;

#include "firedodo_viewer_d3d12_scopes_internal.h"

struct FiredodoWave3CCoreTelemetry
{
    bool gtaoExecutedLastFrame = false;
    std::uint32_t gtaoWidth = 0u;
    std::uint32_t gtaoHeight = 0u;
    float gtaoEffectAppliedLastFrame = 0.0f;
    bool dofExecutedLastFrame = false;
    float dofFocusDistanceLastFrame = 0.0f;
    float dofMaxCoCLastFrame = 0.0f;
    bool fsaaExecutedLastFrame = false;
    std::uint32_t fsaaModeAppliedLastFrame = 0u;
    bool noPostBypassedLastFrame = false;
    bool worldDepthResolvedToUiDsvLastFrame = false;
    std::uint32_t riggedSelectionOutlineItemsDrawnLastFrame = 0u;
    std::uint32_t hudSelectionOutlineItemsDrawnLastFrame = 0u;
    std::uint32_t debugAlphaDrawsLastFrame = 0u;
    std::uint64_t rtt3DPreviewDrawsTotal = 0u;
    std::uint64_t rtt3DSkinnedDrawsTotal = 0u;
    std::uint64_t rtt3DGltfPreviewDrawsTotal = 0u;
    std::uint64_t depthSnapshotsReadbackTotal = 0u;
    std::uint64_t suppressedSwapChainPresentsTotal = 0u;
    std::uint64_t swapChainPresentCallsDuringSuppressedSnapshot = 0u;
    std::uint64_t gtaoPassesTotal = 0u;
    std::uint64_t dofPassesTotal = 0u;
    std::uint64_t fsaaPassesTotal = 0u;
    bool specularAaActiveLastFrame = false;
    bool clusteredLightsActiveLastFrame = false;
    std::uint32_t clusteredNonEmptyClustersLastFrame = 0u;
    std::uint32_t clusteredTotalLightRefsLastFrame = 0u;
    std::uint32_t clusteredMaxLightsPerClusterLastFrame = 0u;
};

void firedodoQueryWave3CCoreTelemetry(FiredodoWave3CCoreTelemetry* outTelemetry) noexcept;

struct FiredodoFas17HotfixTelemetry
{
    std::uint32_t uiReversePainterDemotionsLastFrame = 0u;
    std::uint64_t uiReversePainterDemotionsTotal = 0u;
    std::uint32_t impostorTileWidth = kFiredodoAvatarImpostorTileWidth;
    std::uint32_t impostorTileHeight = kFiredodoAvatarImpostorTileHeight;
    std::uint32_t impostorAnglesPerSlot = kFiredodoAvatarImpostorAnglesPerSlot;
    std::uint32_t impostorMaxSlots = kFiredodoAvatarImpostorMaxSlots;
    std::uint32_t impostorPerspectiveBakesLastFrame = 0u;
    std::uint64_t impostorPerspectiveBakesTotal = 0u;
    std::uint32_t impostorSoftAlphaDrawsBakedLastFrame = 0u;
    std::uint64_t impostorSoftAlphaDrawsBakedTotal = 0u;
    std::uint32_t impostorValidSlotCount = 0u;
    std::uint32_t impostorJellyDollSlotCount = 0u;
    std::uint32_t impostorIncompleteTextureSlotCount = 0u;
};

void firedodoQueryFas17HotfixTelemetry(FiredodoFas17HotfixTelemetry* outTelemetry) noexcept;

struct FiredodoFas17SceneTelemetry
{
    std::uint32_t normalAvatarJellyFallbackEmitsTotal = 0u;
    std::uint32_t jellyDoll3DEmitsLastFrame = 0u;
    std::uint32_t rlvSilhouetteJellyDollsLastFrame = 0u;
    std::uint32_t activeImpostorsLastFrame = 0u;
    std::uint32_t staleModeImpostorRejectsTotal = 0u;
    std::uint32_t incompleteTexRebakeTriggersTotal = 0u;
    std::uint32_t selfRiggedSlicesProtectedCount = 0u;
    std::uint64_t riggedTexPollRetainedValidSlotTotal = 0u;
};

void firedodoQueryFas17SceneTelemetry(FiredodoFas17SceneTelemetry* outTelemetry) noexcept;

struct FiredodoFas18Telemetry
{
    std::atomic<std::uint64_t> impostorIncompleteMeshBakesTotal{0u};
    std::atomic<std::uint64_t> impostorIncompleteBakeRebakesTotal{0u};
    std::atomic<std::uint64_t> impostorSlotEvictionsWhileActiveTotal{0u};
    std::atomic<std::uint32_t> impostorIncompleteMeshSlotCountLastFrame{0u};
    std::atomic<std::uint32_t> suppressed3DAvatarsSkippedCpuUpdateLastFrame{0u};
    std::atomic<std::uint64_t> suppressed3DAvatarsSkippedCpuUpdateTotal{0u};
    std::atomic<std::uint64_t> staticArenaCompactionsTotal{0u};
    std::atomic<std::uint64_t> riggedArenaCompactionsTotal{0u};
    std::atomic<std::uint64_t> skinSettleJobsSkippedTotal{0u};
    std::atomic<std::uint64_t> uiOrphanedTexEvictionsTotal{0u};
    std::atomic<std::uint64_t> uiFontAtlasSubImageUpdatesTotal{0u};
    std::atomic<std::uint32_t> particleDrawsEmittedLastFrame{0u};
    std::atomic<std::uint32_t> particleSpatialGroupsSortedLastFrame{0u};
    std::atomic<std::uint32_t> hudAttachmentDrawsLastFrame{0u};
    std::atomic<std::uint32_t> eepUnderwaterActiveLastFrame{0u};
    std::atomic<std::uint32_t> eepCustomSunTexActiveLastFrame{0u};
    std::atomic<std::uint64_t> bcnCutoutMaskCoveragePreservedTotal{0u};
    std::atomic<std::uint64_t> pickUuidHitsTotal{0u};
    std::atomic<std::uint64_t> pickUuidCrossSimDisambiguatedTotal{0u};
};

inline FiredodoFas18Telemetry sFas18Telemetry{};

struct FiredodoFas18TelemetrySnapshot
{
    std::uint32_t impostorAtlasSlices = kFiredodoAvatarImpostorAtlasSlices;
    std::uint32_t impostorMaxSlots = kFiredodoAvatarImpostorMaxSlots;
    std::uint64_t impostorIncompleteMeshBakesTotal = 0u;
    std::uint64_t impostorIncompleteBakeRebakesTotal = 0u;
    std::uint64_t impostorSlotEvictionsWhileActiveTotal = 0u;
    std::uint32_t impostorIncompleteMeshSlotCountLastFrame = 0u;
    std::uint32_t suppressed3DAvatarsSkippedCpuUpdateLastFrame = 0u;
    std::uint64_t suppressed3DAvatarsSkippedCpuUpdateTotal = 0u;
    std::uint64_t staticArenaCompactionsTotal = 0u;
    std::uint64_t riggedArenaCompactionsTotal = 0u;
    std::uint64_t skinSettleJobsSkippedTotal = 0u;
    std::uint64_t uiOrphanedTexEvictionsTotal = 0u;
    std::uint64_t uiFontAtlasSubImageUpdatesTotal = 0u;
    std::uint32_t particleDrawsEmittedLastFrame = 0u;
    std::uint32_t particleSpatialGroupsSortedLastFrame = 0u;
    std::uint32_t hudAttachmentDrawsLastFrame = 0u;
    std::uint32_t eepUnderwaterActiveLastFrame = 0u;
    std::uint32_t eepCustomSunTexActiveLastFrame = 0u;
    std::uint64_t bcnCutoutMaskCoveragePreservedTotal = 0u;
    std::uint64_t pickUuidHitsTotal = 0u;
    std::uint64_t pickUuidCrossSimDisambiguatedTotal = 0u;
};

inline void firedodoQueryFas18Telemetry(FiredodoFas18TelemetrySnapshot* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    *outTelemetry = FiredodoFas18TelemetrySnapshot{};
    outTelemetry->impostorIncompleteMeshBakesTotal =
        sFas18Telemetry.impostorIncompleteMeshBakesTotal.load(std::memory_order_relaxed);
    outTelemetry->impostorIncompleteBakeRebakesTotal =
        sFas18Telemetry.impostorIncompleteBakeRebakesTotal.load(std::memory_order_relaxed);
    outTelemetry->impostorSlotEvictionsWhileActiveTotal =
        sFas18Telemetry.impostorSlotEvictionsWhileActiveTotal.load(std::memory_order_relaxed);
    outTelemetry->impostorIncompleteMeshSlotCountLastFrame =
        sFas18Telemetry.impostorIncompleteMeshSlotCountLastFrame.load(std::memory_order_relaxed);
    outTelemetry->suppressed3DAvatarsSkippedCpuUpdateLastFrame =
        sFas18Telemetry.suppressed3DAvatarsSkippedCpuUpdateLastFrame.load(std::memory_order_relaxed);
    outTelemetry->suppressed3DAvatarsSkippedCpuUpdateTotal =
        sFas18Telemetry.suppressed3DAvatarsSkippedCpuUpdateTotal.load(std::memory_order_relaxed);
    outTelemetry->staticArenaCompactionsTotal =
        sFas18Telemetry.staticArenaCompactionsTotal.load(std::memory_order_relaxed);
    outTelemetry->riggedArenaCompactionsTotal =
        sFas18Telemetry.riggedArenaCompactionsTotal.load(std::memory_order_relaxed);
    outTelemetry->skinSettleJobsSkippedTotal =
        sFas18Telemetry.skinSettleJobsSkippedTotal.load(std::memory_order_relaxed);
    outTelemetry->uiOrphanedTexEvictionsTotal =
        sFas18Telemetry.uiOrphanedTexEvictionsTotal.load(std::memory_order_relaxed);
    outTelemetry->uiFontAtlasSubImageUpdatesTotal =
        sFas18Telemetry.uiFontAtlasSubImageUpdatesTotal.load(std::memory_order_relaxed);
    outTelemetry->particleDrawsEmittedLastFrame =
        sFas18Telemetry.particleDrawsEmittedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->particleSpatialGroupsSortedLastFrame =
        sFas18Telemetry.particleSpatialGroupsSortedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->hudAttachmentDrawsLastFrame =
        sFas18Telemetry.hudAttachmentDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->eepUnderwaterActiveLastFrame =
        sFas18Telemetry.eepUnderwaterActiveLastFrame.load(std::memory_order_relaxed);
    outTelemetry->eepCustomSunTexActiveLastFrame =
        sFas18Telemetry.eepCustomSunTexActiveLastFrame.load(std::memory_order_relaxed);
    outTelemetry->bcnCutoutMaskCoveragePreservedTotal =
        sFas18Telemetry.bcnCutoutMaskCoveragePreservedTotal.load(std::memory_order_relaxed);
    outTelemetry->pickUuidHitsTotal =
        sFas18Telemetry.pickUuidHitsTotal.load(std::memory_order_relaxed);
    outTelemetry->pickUuidCrossSimDisambiguatedTotal =
        sFas18Telemetry.pickUuidCrossSimDisambiguatedTotal.load(std::memory_order_relaxed);
}

// =================================================================================================
// Fas 19 Contract: Telemetry, Visible Alpha/Mask Eviction Immunity, Zoom Focus & FPS-Overhaul APIs
// =================================================================================================

struct FiredodoFas19Telemetry
{
    // Problem A: Water-Alpha Pre/Post Split, Opaque Shore Depth & Per-Region Water LUT
    std::atomic<std::uint32_t> preWaterAlphaDrawsLastFrame{0u};
    std::atomic<std::uint32_t> postWaterAlphaDrawsLastFrame{0u};
    std::atomic<std::uint32_t> preWaterBodyDepthDrawsLastFrame{0u};
    std::atomic<std::uint32_t> straddlingWaterAlphaDrawsLastFrame{0u};
    std::atomic<std::uint32_t> shoreDepthSavedLastFrame{0u};
    std::atomic<std::uint64_t> shoreDepthCopiesTotal{0u};
    std::atomic<std::uint32_t> activeWaterRegionsLastFrame{0u};
    std::atomic<std::uint32_t> waterRegionDiscontinuitiesResolvedLastFrame{0u};

    // Problem B: Neighbor-Sim Alpha-Mask / Alpha-Blend / Classic Linden Trees & Eviction Immunity
    std::atomic<std::uint32_t> visibleAlphaMaskTexturesMarkedLastFrame{0u};
    std::atomic<std::uint64_t> visibleAlphaMaskTexturesMarkedTotal{0u};
    std::atomic<std::uint64_t> visibleAlphaMaskEvictionProtectedHitsTotal{0u};
    std::atomic<std::uint32_t> neighborAlphaBoostedTexturesLastFrame{0u};
    std::atomic<std::uint32_t> classicLindenTreesHarvestedLastFrame{0u};
    std::atomic<std::uint32_t> cameraZoomInspectActiveLastFrame{0u};

    // Problem C & P0.3: Per-Draw GPU float2x3 mTextureMatrix & Smooth Particle Stream
    std::atomic<std::uint32_t> gpuTexMatrixDrawsLastFrame{0u};
    std::atomic<std::uint32_t> gpuTexMatrixUniqueUploadedLastFrame{0u};
    std::atomic<std::uint64_t> gpuTexMatrixDynamicVbBytesLastFrame{0u};
    std::atomic<std::uint32_t> particleDynamicStreamDrawsLastFrame{0u};
    std::atomic<std::uint64_t> particleDynamicStreamBytesLastFrame{0u};

    // FPS-Overhaul (P0.1-P0.6): GPU Arena Shrink, Empty Slabs, 4-Cascade CSM Cache & Deferred Retire
    std::atomic<std::uint64_t> riggedArenaGpuShrinksTotal{0u};
    std::atomic<std::uint64_t> riggedArenaGpuBytesFreedTotal{0u};
    std::atomic<std::uint64_t> riggedArenaGpuCapBytesLastFrame{0u};
    std::atomic<std::uint64_t> staticArenaGpuShrinksTotal{0u};
    std::atomic<std::uint64_t> staticArenaGpuBytesFreedTotal{0u};
    std::atomic<std::uint64_t> staticArenaGpuCapBytesLastFrame{0u};
    std::atomic<std::uint64_t> emptyTexSlabsFreedTotal{0u};
    std::atomic<std::uint64_t> emptyTexSlabBytesFreedTotal{0u};
    std::atomic<std::uint64_t> uiCpuStagingBytesReclaimedTotal{0u};
    std::atomic<std::uint64_t> deferredFenceRetirementsQueuedTotal{0u};
    std::atomic<std::uint64_t> rtxSynchronousQueueWaitsTotal{0u};
    std::atomic<std::uint32_t> dlssSrActiveWithoutDxrLastFrame{0u};
    std::atomic<std::uint32_t> csmStaticCacheHitMaskLastFrame{0u};
    std::array<std::atomic<std::uint64_t>, kDirectNativeCsmStaticCacheCascadeCount> csmStaticCacheCascadeHitsTotal{};
    std::array<std::atomic<std::uint64_t>, kDirectNativeCsmStaticCacheCascadeCount> csmStaticCacheCascadeBakesTotal{};
    std::atomic<std::uint32_t> csmDynamicOverlayDrawsLastFrame{0u};
    std::atomic<std::uint32_t> parallelSceneRecordWorkersUsedLastFrame{0u};
};

inline FiredodoFas19Telemetry sFas19Telemetry{};

struct FiredodoFas19TelemetrySnapshot
{
    std::uint32_t preWaterAlphaDrawsLastFrame = 0u;
    std::uint32_t postWaterAlphaDrawsLastFrame = 0u;
    std::uint32_t preWaterBodyDepthDrawsLastFrame = 0u;
    std::uint32_t straddlingWaterAlphaDrawsLastFrame = 0u;
    std::uint32_t shoreDepthSavedLastFrame = 0u;
    std::uint64_t shoreDepthCopiesTotal = 0u;
    std::uint32_t activeWaterRegionsLastFrame = 0u;
    std::uint32_t waterRegionDiscontinuitiesResolvedLastFrame = 0u;

    std::uint32_t visibleAlphaMaskTexturesMarkedLastFrame = 0u;
    std::uint64_t visibleAlphaMaskTexturesMarkedTotal = 0u;
    std::uint64_t visibleAlphaMaskEvictionProtectedHitsTotal = 0u;
    std::uint32_t neighborAlphaBoostedTexturesLastFrame = 0u;
    std::uint32_t classicLindenTreesHarvestedLastFrame = 0u;
    std::uint32_t cameraZoomInspectActiveLastFrame = 0u;

    std::uint32_t gpuTexMatrixDrawsLastFrame = 0u;
    std::uint32_t gpuTexMatrixUniqueUploadedLastFrame = 0u;
    std::uint64_t gpuTexMatrixDynamicVbBytesLastFrame = 0u;
    std::uint32_t particleDynamicStreamDrawsLastFrame = 0u;
    std::uint64_t particleDynamicStreamBytesLastFrame = 0u;

    std::uint64_t riggedArenaGpuShrinksTotal = 0u;
    std::uint64_t riggedArenaGpuBytesFreedTotal = 0u;
    std::uint64_t riggedArenaGpuCapBytesLastFrame = 0u;
    std::uint64_t staticArenaGpuShrinksTotal = 0u;
    std::uint64_t staticArenaGpuBytesFreedTotal = 0u;
    std::uint64_t staticArenaGpuCapBytesLastFrame = 0u;
    std::uint64_t emptyTexSlabsFreedTotal = 0u;
    std::uint64_t emptyTexSlabBytesFreedTotal = 0u;
    std::uint64_t uiCpuStagingBytesReclaimedTotal = 0u;
    std::uint64_t deferredFenceRetirementsQueuedTotal = 0u;
    std::uint64_t rtxSynchronousQueueWaitsTotal = 0u;
    std::uint32_t dlssSrActiveWithoutDxrLastFrame = 0u;
    std::uint32_t csmStaticCacheHitMaskLastFrame = 0u;
    std::array<std::uint64_t, kDirectNativeCsmStaticCacheCascadeCount> csmStaticCacheCascadeHitsTotal{};
    std::array<std::uint64_t, kDirectNativeCsmStaticCacheCascadeCount> csmStaticCacheCascadeBakesTotal{};
    std::uint32_t csmDynamicOverlayDrawsLastFrame = 0u;
    std::uint32_t parallelSceneRecordWorkersUsedLastFrame = 0u;
};

inline void firedodoQueryFas19Telemetry(FiredodoFas19TelemetrySnapshot* outTelemetry) noexcept
{
    if (!outTelemetry)
    {
        return;
    }
    *outTelemetry = FiredodoFas19TelemetrySnapshot{};
    outTelemetry->preWaterAlphaDrawsLastFrame =
        sFas19Telemetry.preWaterAlphaDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->postWaterAlphaDrawsLastFrame =
        sFas19Telemetry.postWaterAlphaDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->preWaterBodyDepthDrawsLastFrame =
        sFas19Telemetry.preWaterBodyDepthDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->straddlingWaterAlphaDrawsLastFrame =
        sFas19Telemetry.straddlingWaterAlphaDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->shoreDepthSavedLastFrame =
        sFas19Telemetry.shoreDepthSavedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->shoreDepthCopiesTotal =
        sFas19Telemetry.shoreDepthCopiesTotal.load(std::memory_order_relaxed);
    outTelemetry->activeWaterRegionsLastFrame =
        sFas19Telemetry.activeWaterRegionsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->waterRegionDiscontinuitiesResolvedLastFrame =
        sFas19Telemetry.waterRegionDiscontinuitiesResolvedLastFrame.load(std::memory_order_relaxed);

    outTelemetry->visibleAlphaMaskTexturesMarkedLastFrame =
        sFas19Telemetry.visibleAlphaMaskTexturesMarkedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->visibleAlphaMaskTexturesMarkedTotal =
        sFas19Telemetry.visibleAlphaMaskTexturesMarkedTotal.load(std::memory_order_relaxed);
    outTelemetry->visibleAlphaMaskEvictionProtectedHitsTotal =
        sFas19Telemetry.visibleAlphaMaskEvictionProtectedHitsTotal.load(std::memory_order_relaxed);
    outTelemetry->neighborAlphaBoostedTexturesLastFrame =
        sFas19Telemetry.neighborAlphaBoostedTexturesLastFrame.load(std::memory_order_relaxed);
    outTelemetry->classicLindenTreesHarvestedLastFrame =
        sFas19Telemetry.classicLindenTreesHarvestedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->cameraZoomInspectActiveLastFrame =
        sFas19Telemetry.cameraZoomInspectActiveLastFrame.load(std::memory_order_relaxed);

    outTelemetry->gpuTexMatrixDrawsLastFrame =
        sFas19Telemetry.gpuTexMatrixDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->gpuTexMatrixUniqueUploadedLastFrame =
        sFas19Telemetry.gpuTexMatrixUniqueUploadedLastFrame.load(std::memory_order_relaxed);
    outTelemetry->gpuTexMatrixDynamicVbBytesLastFrame =
        sFas19Telemetry.gpuTexMatrixDynamicVbBytesLastFrame.load(std::memory_order_relaxed);
    outTelemetry->particleDynamicStreamDrawsLastFrame =
        sFas19Telemetry.particleDynamicStreamDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->particleDynamicStreamBytesLastFrame =
        sFas19Telemetry.particleDynamicStreamBytesLastFrame.load(std::memory_order_relaxed);

    outTelemetry->riggedArenaGpuShrinksTotal =
        sFas19Telemetry.riggedArenaGpuShrinksTotal.load(std::memory_order_relaxed);
    outTelemetry->riggedArenaGpuBytesFreedTotal =
        sFas19Telemetry.riggedArenaGpuBytesFreedTotal.load(std::memory_order_relaxed);
    outTelemetry->riggedArenaGpuCapBytesLastFrame =
        sFas19Telemetry.riggedArenaGpuCapBytesLastFrame.load(std::memory_order_relaxed);
    outTelemetry->staticArenaGpuShrinksTotal =
        sFas19Telemetry.staticArenaGpuShrinksTotal.load(std::memory_order_relaxed);
    outTelemetry->staticArenaGpuBytesFreedTotal =
        sFas19Telemetry.staticArenaGpuBytesFreedTotal.load(std::memory_order_relaxed);
    outTelemetry->staticArenaGpuCapBytesLastFrame =
        sFas19Telemetry.staticArenaGpuCapBytesLastFrame.load(std::memory_order_relaxed);
    outTelemetry->emptyTexSlabsFreedTotal =
        sFas19Telemetry.emptyTexSlabsFreedTotal.load(std::memory_order_relaxed);
    outTelemetry->emptyTexSlabBytesFreedTotal =
        sFas19Telemetry.emptyTexSlabBytesFreedTotal.load(std::memory_order_relaxed);
    outTelemetry->uiCpuStagingBytesReclaimedTotal =
        sFas19Telemetry.uiCpuStagingBytesReclaimedTotal.load(std::memory_order_relaxed);
    outTelemetry->deferredFenceRetirementsQueuedTotal =
        sFas19Telemetry.deferredFenceRetirementsQueuedTotal.load(std::memory_order_relaxed);
    outTelemetry->rtxSynchronousQueueWaitsTotal =
        sFas19Telemetry.rtxSynchronousQueueWaitsTotal.load(std::memory_order_relaxed);
    outTelemetry->dlssSrActiveWithoutDxrLastFrame =
        sFas19Telemetry.dlssSrActiveWithoutDxrLastFrame.load(std::memory_order_relaxed);
    outTelemetry->csmStaticCacheHitMaskLastFrame =
        sFas19Telemetry.csmStaticCacheHitMaskLastFrame.load(std::memory_order_relaxed);
    for (std::size_t ci = 0u; ci < kDirectNativeCsmStaticCacheCascadeCount; ++ci)
    {
        outTelemetry->csmStaticCacheCascadeHitsTotal[ci] =
            sFas19Telemetry.csmStaticCacheCascadeHitsTotal[ci].load(std::memory_order_relaxed);
        outTelemetry->csmStaticCacheCascadeBakesTotal[ci] =
            sFas19Telemetry.csmStaticCacheCascadeBakesTotal[ci].load(std::memory_order_relaxed);
    }
    outTelemetry->csmDynamicOverlayDrawsLastFrame =
        sFas19Telemetry.csmDynamicOverlayDrawsLastFrame.load(std::memory_order_relaxed);
    outTelemetry->parallelSceneRecordWorkersUsedLastFrame =
        sFas19Telemetry.parallelSceneRecordWorkersUsedLastFrame.load(std::memory_order_relaxed);
}

// Fas 19 (Problem B): Lock-free 4-way set-associative cache (4096 sets x 4 ways = 16,384 concurrent
// texture keys, 64B cache-line aligned) for visible alpha-mask / alpha-blend / classic Linden tree
// texture eviction immunity and fetch boost across cutover_scene.cpp and cutover_core.cpp.
static constexpr std::uint32_t kFiredodoVisibleAlphaMaskSetCount = 4096u;
static constexpr std::uint32_t kFiredodoVisibleAlphaMaskWays = 4u;
static constexpr std::uint32_t kFiredodoVisibleAlphaMaskDefaultGraceFrames = 180u;
static_assert((kFiredodoVisibleAlphaMaskSetCount & (kFiredodoVisibleAlphaMaskSetCount - 1u)) == 0u);

struct FiredodoVisibleAlphaMaskWay
{
    std::atomic<std::uint64_t> texKey{0u};
    std::atomic<std::uint32_t> lastSeenFrame{0u};
    std::uint32_t pad = 0u;
};
static_assert(sizeof(FiredodoVisibleAlphaMaskWay) == 16u);

struct alignas(64) FiredodoVisibleAlphaMaskSet
{
    std::array<FiredodoVisibleAlphaMaskWay, kFiredodoVisibleAlphaMaskWays> ways{};
};
static_assert(sizeof(FiredodoVisibleAlphaMaskSet) == 64u);

inline std::array<FiredodoVisibleAlphaMaskSet, kFiredodoVisibleAlphaMaskSetCount> sFiredodoVisibleAlphaMaskSets{};

constexpr std::uint32_t firedodoHashVisibleAlphaMaskSetIndex(std::uint64_t texKey) noexcept
{
    std::uint64_t h = texKey * 0x9E3779B97F4A7C15ULL;
    h = (h ^ (h >> 30u)) * 0xBF58476D1CE4E5B9ULL;
    h = h ^ (h >> 27u);
    return static_cast<std::uint32_t>(h) & (kFiredodoVisibleAlphaMaskSetCount - 1u);
}

inline void firedodoMarkD3D12TextureWantedByVisibleAlphaOrMask(
    std::uint64_t texKey,
    std::uint32_t frameNum) noexcept
{
    if (texKey == 0u || frameNum == 0u)
    {
        return;
    }
    auto& set = sFiredodoVisibleAlphaMaskSets[firedodoHashVisibleAlphaMaskSetIndex(texKey)];
    std::uint32_t victimWay = 0u;
    std::uint32_t oldestFrame = 0xFFFFFFFFu;
    for (std::uint32_t w = 0u; w < kFiredodoVisibleAlphaMaskWays; ++w)
    {
        const std::uint64_t existingKey = set.ways[w].texKey.load(std::memory_order_relaxed);
        if (existingKey == texKey)
        {
            const std::uint32_t prevFrame = set.ways[w].lastSeenFrame.load(std::memory_order_relaxed);
            if (prevFrame != frameNum)
            {
                set.ways[w].lastSeenFrame.store(frameNum, std::memory_order_release);
                sFas19Telemetry.visibleAlphaMaskTexturesMarkedTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            return;
        }
        if (existingKey == 0u)
        {
            victimWay = w;
            oldestFrame = 0u;
            break;
        }
        const std::uint32_t f = set.ways[w].lastSeenFrame.load(std::memory_order_relaxed);
        if (f < oldestFrame)
        {
            oldestFrame = f;
            victimWay = w;
        }
    }
    set.ways[victimWay].texKey.store(texKey, std::memory_order_relaxed);
    set.ways[victimWay].lastSeenFrame.store(frameNum, std::memory_order_release);
    sFas19Telemetry.visibleAlphaMaskTexturesMarkedTotal.fetch_add(1u, std::memory_order_relaxed);
}

inline bool firedodoIsD3D12TextureWantedByVisibleAlphaOrMask(
    std::uint64_t texKey,
    std::uint32_t currentFrame,
    std::uint32_t graceFrames = kFiredodoVisibleAlphaMaskDefaultGraceFrames) noexcept
{
    if (texKey == 0u)
    {
        return false;
    }
    const auto& set = sFiredodoVisibleAlphaMaskSets[firedodoHashVisibleAlphaMaskSetIndex(texKey)];
    for (std::uint32_t w = 0u; w < kFiredodoVisibleAlphaMaskWays; ++w)
    {
        if (set.ways[w].texKey.load(std::memory_order_relaxed) == texKey)
        {
            const std::uint32_t seenFrame = set.ways[w].lastSeenFrame.load(std::memory_order_acquire);
            if (seenFrame == 0u)
            {
                return false;
            }
            return (currentFrame >= seenFrame)
                ? ((currentFrame - seenFrame) <= graceFrames)
                : true;
        }
    }
    return false;
}

inline void firedodoResetD3D12TextureWantedByVisibleAlphaOrMask() noexcept
{
    for (auto& set : sFiredodoVisibleAlphaMaskSets)
    {
        for (auto& way : set.ways)
        {
            way.lastSeenFrame.store(0u, std::memory_order_relaxed);
            way.texKey.store(0u, std::memory_order_relaxed);
        }
    }
}

struct FiredodoCameraZoomInspectState
{
    std::atomic<bool> active{false};
    std::atomic<float> focusX{0.0f};
    std::atomic<float> focusY{0.0f};
    std::atomic<float> focusZ{0.0f};
    std::atomic<float> fovRadians{1.04719755f};
};

inline FiredodoCameraZoomInspectState sFiredodoCameraZoomInspectState{};

inline void firedodoSetD3D12CameraZoomInspectState(
    bool zoomActive,
    const float focusWorldPos[3],
    float fovRadians) noexcept
{
    if (focusWorldPos)
    {
        sFiredodoCameraZoomInspectState.focusX.store(focusWorldPos[0], std::memory_order_relaxed);
        sFiredodoCameraZoomInspectState.focusY.store(focusWorldPos[1], std::memory_order_relaxed);
        sFiredodoCameraZoomInspectState.focusZ.store(focusWorldPos[2], std::memory_order_relaxed);
    }
    sFiredodoCameraZoomInspectState.fovRadians.store(fovRadians, std::memory_order_relaxed);
    sFiredodoCameraZoomInspectState.active.store(zoomActive, std::memory_order_release);
    sFas19Telemetry.cameraZoomInspectActiveLastFrame.store(zoomActive ? 1u : 0u, std::memory_order_relaxed);
}

inline bool firedodoGetD3D12CameraZoomInspectState(
    float outFocusWorldPos[3] = nullptr,
    float* outFovRadians = nullptr) noexcept
{
    const bool active = sFiredodoCameraZoomInspectState.active.load(std::memory_order_acquire);
    if (outFocusWorldPos)
    {
        outFocusWorldPos[0] = sFiredodoCameraZoomInspectState.focusX.load(std::memory_order_relaxed);
        outFocusWorldPos[1] = sFiredodoCameraZoomInspectState.focusY.load(std::memory_order_relaxed);
        outFocusWorldPos[2] = sFiredodoCameraZoomInspectState.focusZ.load(std::memory_order_relaxed);
    }
    if (outFovRadians)
    {
        *outFovRadians = sFiredodoCameraZoomInspectState.fovRadians.load(std::memory_order_relaxed);
    }
    return active;
}

// Fas 19 (P0.1 & P0.6): Cross-TU GPU memory reclamation & fence-deferred retirement APIs.
// Sole definition owner: firedodo_d3d12_cutover_core.cpp.
std::uint64_t firedodoTrimEmptyD3D12TextureSlabs() noexcept;
std::uint64_t firedodoReclaimUploadedUiCpuStagingBytes() noexcept;
bool firedodoDeferReleaseD3D12ObjectOnNativeFence(
    IUnknown* resource,
    std::uint64_t estimatedBytes = 0u) noexcept;

// Wave D Track 3: DXR glossy PBR realtime reflections policy & cross-TU query.
inline bool firedodoEvaluateDxrReflectionsEnabledPolicy(
    bool renderReflectionsEnabled,
    bool renderRtxReflections,
    bool isHeadlessClient,
    const char* envOverride) noexcept
{
    if (!renderReflectionsEnabled)
    {
        return false;
    }
    if (envOverride && envOverride[0] != '\0')
    {
        if (_stricmp(envOverride, "enabled") == 0 ||
            _stricmp(envOverride, "1") == 0 ||
            _stricmp(envOverride, "true") == 0 ||
            _stricmp(envOverride, "on") == 0)
        {
            return true;
        }
        if (_stricmp(envOverride, "disabled") == 0 ||
            _stricmp(envOverride, "0") == 0 ||
            _stricmp(envOverride, "false") == 0 ||
            _stricmp(envOverride, "off") == 0)
        {
            return false;
        }
        if (_stricmp(envOverride, "settings") == 0)
        {
            return renderRtxReflections;
        }
    }
    if (renderRtxReflections)
    {
        return true;
    }
    return isHeadlessClient;
}

bool firedodoQueryDirectNativeDxrReflectionsEnabled() noexcept;
bool firedodoQueryDirectNativeDxrIndirectBounceEnabled() noexcept;
bool firedodoQueryDirectNativeDxrRestirDiEnabled() noexcept;
bool firedodoQueryDirectNativeDxrMultiBounceGiEnabled() noexcept;
bool firedodoQueryDirectNativeDxrOpacityMicromapsEnabled() noexcept;
bool firedodoQueryDirectNativeDxrSkipHandDenoiseForRr() noexcept; // TODO(I1-cleanup)
bool firedodoQueryDirectNativeDxrRestirTemporalDenoise() noexcept;
bool firedodoQueryDirectNativeDxrNeuralRadianceCacheEnabled() noexcept;
bool firedodoQueryDirectNativeDxrEmissiveLightsEnabled() noexcept;
float firedodoQueryDirectNativeDxrEmissiveLightStrength() noexcept;
void firedodoSetDxrOmmRuntimeTelemetry(bool sm69Active, bool ommEnabled, std::uint32_t ommBlasCount, std::uint64_t ommBytes, bool serSupported) noexcept;
void firedodoGetDxrOmmRuntimeTelemetry(bool* outSm69Active, bool* outOmmEnabled, std::uint32_t* outOmmBlasCount, std::uint64_t* outOmmBytes, bool* outSerSupported) noexcept;
void firedodoUpdateDxrQualityTierForFrame(
    std::int32_t userMode,
    bool dxrEnabled,
    bool vramSuppressed,
    bool wantRestirDi,
    bool wantMultiBounceGi,
    double lastDxrTotalGpuMs,
    std::uint32_t activeRiggedAvatars,
    bool ptVramSoftPressure = false,
    bool teleportWarmupActive = false,
    bool includesDenoiseAndRrOverhead = false,
    double lastFrameTotalGpuMs = 0.0,
    bool rrActiveThisFrame = false,
    bool autoReduce = false) noexcept;
std::uint32_t firedodoGetActiveDxrQualityTier() noexcept;
std::int32_t firedodoGetActiveDxrQualityUserMode() noexcept;
std::uint32_t firedodoGetActiveDxrSkinnedPartCap() noexcept;
void firedodoGetActiveDxrQualitySnapshot(
    std::uint32_t* outTier,
    std::uint32_t* outReason,
    std::uint32_t* outSkinnedCap,
    double* outEmaDxrMs,
    std::uint32_t* outAvatars) noexcept;

namespace firedodo_d3d12_cutover
{
    // Round 41: D3D12 GPU timestamp query ring for D3D12RiggedArenaCompact copy duration.
    inline bool ensureRiggedCompactGpuTimestampRingLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        if (!st.directPresentDevice || !st.directPresentQueue) return false;
        if (st.directPresentGpuTimestampFreq == 0u)
        {
            UINT64 freq = 0u;
            if (SUCCEEDED(st.directPresentQueue->GetTimestampFrequency(&freq)) && freq > 0u)
            {
                st.directPresentGpuTimestampFreq = freq;
            }
        }
        if (st.directPresentGpuTimestampFreq == 0u) return false;
        if (!st.riggedCompactTsQueryHeap)
        {
            D3D12_QUERY_HEAP_DESC qd = {};
            qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
            qd.Count = FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots * 2u;
            qd.NodeMask = 0u;
            if (FAILED(st.directPresentDevice->CreateQueryHeap(
                    &qd,
                    __uuidof(ID3D12QueryHeap),
                    reinterpret_cast<void**>(&st.riggedCompactTsQueryHeap))) ||
                !st.riggedCompactTsQueryHeap)
            {
                st.riggedCompactTsQueryHeap = nullptr;
                return false;
            }
            (void)st.riggedCompactTsQueryHeap->SetName(L"Firedodo_RiggedCompactTsQueryHeap");
        }
        if (!st.riggedCompactTsReadback)
        {
            D3D12_HEAP_PROPERTIES hp = {};
            hp.Type = D3D12_HEAP_TYPE_READBACK;
            hp.CreationNodeMask = 1u;
            hp.VisibleNodeMask = 1u;
            D3D12_RESOURCE_DESC rd = {};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            rd.Width = static_cast<UINT64>(FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots) * 2u * sizeof(U64);
            rd.Height = 1u;
            rd.DepthOrArraySize = 1u;
            rd.MipLevels = 1u;
            rd.Format = DXGI_FORMAT_UNKNOWN;
            rd.SampleDesc.Count = 1u;
            rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(st.directPresentDevice->CreateCommittedResource(
                    &hp,
                    D3D12_HEAP_FLAG_NONE,
                    &rd,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    nullptr,
                    __uuidof(ID3D12Resource),
                    reinterpret_cast<void**>(&st.riggedCompactTsReadback))) ||
                !st.riggedCompactTsReadback)
            {
                st.riggedCompactTsReadback = nullptr;
                return false;
            }
            (void)st.riggedCompactTsReadback->SetName(L"Firedodo_RiggedCompactTsReadback");
        }
        return true;
    }

    inline void pollRiggedCompactGpuTimestampsLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        if (!st.riggedCompactTsReadback || !st.directPresentFence || st.directPresentGpuTimestampFreq == 0u)
        {
            return;
        }
        const U64 completed = st.directPresentFence->GetCompletedValue();
        if (completed == UINT64_MAX) return;
        const double invFreqMs = 1000.0 / static_cast<double>(st.directPresentGpuTimestampFreq);
        constexpr double kBytesPerMB = 1024.0 * 1024.0;
        constexpr double kBytesPerGB = 1024.0 * 1024.0 * 1024.0;
        for (U32 si = 0u; si < FiredodoD3D12NativeCutoverState::kRiggedCompactTsSlots; ++si)
        {
            auto& item = st.riggedCompactTsSlots[si];
            if (!item.pending || completed < item.retireFence) continue;
            const SIZE_T byteOff = static_cast<SIZE_T>(si) * 2u * sizeof(U64);
            const D3D12_RANGE readRange = {byteOff, byteOff + 2u * sizeof(U64)};
            void* mapped = nullptr;
            if (SUCCEEDED(st.riggedCompactTsReadback->Map(0u, &readRange, &mapped)) && mapped)
            {
                const auto* ts = reinterpret_cast<const U64*>(static_cast<const std::uint8_t*>(mapped) + byteOff);
                const U64 t0 = ts[0];
                const U64 t1 = ts[1];
                const D3D12_RANGE emptyWrite = {0u, 0u};
                st.riggedCompactTsReadback->Unmap(0u, &emptyWrite);
                const double gpuCopyMs = (t1 >= t0 && t0 > 0u) ? (static_cast<double>(t1 - t0) * invFreqMs) : 0.0;
                const double bwGBs = (gpuCopyMs > 0.0005 && item.copiedBytes > 0u)
                    ? ((static_cast<double>(item.copiedBytes) / kBytesPerGB) / (gpuCopyMs / 1000.0))
                    : 0.0;
                LL_INFOS("Firedodo")
                    << "[D3D12RiggedArenaCompactGpu] frame=" << item.frameNum
                    << " hard=" << (item.hard ? 1 : 0)
                    << " copyMB=" << (static_cast<double>(item.copiedBytes) / kBytesPerMB)
                    << " newCapMB=" << (static_cast<double>(item.newCapBytes) / kBytesPerMB)
                    << " vCopies=" << item.vertCopyRegions
                    << " iCopies=" << item.idxCopyRegions
                    << " gpuCopyMs=" << gpuCopyMs
                    << " bwGBs=" << bwGBs
                    << LL_ENDL;
            }
            item = {};
        }
    }

    inline void releaseRiggedCompactGpuTimestampsLocked(FiredodoD3D12NativeCutoverState& st) noexcept
    {
        pollRiggedCompactGpuTimestampsLocked(st);
        if (st.riggedCompactTsQueryHeap)
        {
            st.riggedCompactTsQueryHeap->Release();
            st.riggedCompactTsQueryHeap = nullptr;
        }
        if (st.riggedCompactTsReadback)
        {
            st.riggedCompactTsReadback->Release();
            st.riggedCompactTsReadback = nullptr;
        }
        st.riggedCompactTsNextSlot = 0u;
        for (auto& item : st.riggedCompactTsSlots)
        {
            item = {};
        }
    }

    // R152: Mark PBR ORM (Occlusion/Roughness/Metallic) & legacy specular textures to stay BC7
    // so uncorrelated material channels do not cross-bleed under R111 opaque BC1 compression.
    void noteWorldTexBc7MaterialQuality(U64 key) noexcept;
    // Mark non-color data maps (normal, ORM, specular, water normal) so GPU mip downsampling stays strictly linear.
    void noteWorldTexLinearData(U64 key) noexcept;
} // namespace firedodo_d3d12_cutover

#endif // FIREDODO_D3D12_CUTOVER_INTERNAL_H

