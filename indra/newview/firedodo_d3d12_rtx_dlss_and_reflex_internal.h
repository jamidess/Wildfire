// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_rtx_dlss_and_reflex_internal.h
 * @brief DLSS SR, DLSS 3.5 RR, Streamline Frame Generation, Reflex pacer, and neural material helpers (M5).
 */

#pragma once

#include "firedodo_d3d12_rtx_shared_internal.h"
#include "firedodo_streamline_framegen_delivery.h"

namespace firedodo_d3d12_rtx
{
    extern bool sPreTonemapDlssRrHandledThisFrame;
    extern bool sPreTonemapDlssRrSucceededThisFrame;
    extern bool sSlDlssGSessionFailed;
    extern bool sLiveFrameGenInitDone;
    extern firedodo_native::FrameGenPresentMeasurements sFrameGenPresentMeasurements;

enum class ReflexBackendKind : uint8_t
{
    None = 0u,
    Streamline = 1u,
    NvApi = 2u,
    D3D12WaitablePacer = 3u
};

struct BuiltInD3D12ReflexPacerState
{
    static constexpr size_t kPendingFenceSlots = 8u;
    struct PendingFenceStamp
    {
        uint64_t fenceValue = 0ull;
        int64_t  submitStartQpc = 0ll;
        bool     active = false;
    };

    ReflexBackendKind backend = ReflexBackendKind::None;
    HANDLE            hHighResTimer = nullptr;
    double            qpcToUs = 0.0;
    int64_t           simStartQpc = 0ll;
    int64_t           simEndQpc = 0ll;
    int64_t           submitStartQpc = 0ll;
    int64_t           submitEndQpc = 0ll;
    int64_t           presentStartQpc = 0ll;
    int64_t           presentEndQpc = 0ll;
    int64_t           lastCompletedGpuQpc = 0ll;
    PendingFenceStamp pendingFences[kPendingFenceSlots]{};
    size_t            nextPendingSlot = 0u;
    double            emaSimUs = 0.0;
    double            emaSubmitUs = 0.0;
    double            emaCpuSimPlusSubmitUs = 0.0;
    double            emaGpuFrameExecUs = 0.0;
    double            emaPcLatencyUs = 0.0;
    uint64_t          pacedSleepsTotal = 0ull;

    void ensureFreq() noexcept
    {
        if (qpcToUs <= 0.0)
        {
            LARGE_INTEGER freq{};
            if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0)
            {
                qpcToUs = 1000000.0 / static_cast<double>(freq.QuadPart);
            }
            else
            {
                qpcToUs = 0.1;
            }
        }
    }

    int64_t nowQpc() noexcept
    {
        ensureFreq();
        LARGE_INTEGER counter{};
        QueryPerformanceCounter(&counter);
        return counter.QuadPart;
    }

    void ensureTimer() noexcept
    {
        if (!hHighResTimer)
        {
            hHighResTimer = CreateWaitableTimerExW(
                nullptr,
                nullptr,
                CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                TIMER_ALL_ACCESS);
            if (!hHighResTimer)
            {
                hHighResTimer = CreateWaitableTimerExW(nullptr, nullptr, 0u, TIMER_ALL_ACCESS);
            }
        }
    }

    void shutdownPacer() noexcept
    {
        if (hHighResTimer)
        {
            CloseHandle(hHighResTimer);
            hHighResTimer = nullptr;
        }
        backend = ReflexBackendKind::None;
        for (auto& slot : pendingFences)
        {
            slot = PendingFenceStamp{};
        }
        nextPendingSlot = 0u;
        lastCompletedGpuQpc = 0ll;
    }

    static void blendEma64(double& accum, double sample) noexcept
    {
        constexpr double kAlpha = 2.0 / 65.0; // 64-frame EMA
        if (sample <= 0.0 || !std::isfinite(sample))
        {
            return;
        }
        accum = (accum <= 0.0) ? sample : (accum + kAlpha * (sample - accum));
    }

    void pollCompletedPresentFences(ID3D12Fence* presentFence) noexcept
    {
        if (!presentFence)
        {
            return;
        }
        const uint64_t completed = presentFence->GetCompletedValue();
        if (completed == 0ull || completed == UINT64_MAX)
        {
            return;
        }
        const int64_t now = nowQpc();
        for (size_t i = 0u; i < kPendingFenceSlots; ++i)
        {
            PendingFenceStamp& st = pendingFences[i];
            if (st.active && st.fenceValue <= completed)
            {
                const int64_t gpuStart = (lastCompletedGpuQpc > st.submitStartQpc)
                    ? lastCompletedGpuQpc
                    : st.submitStartQpc;
                if (now > gpuStart && st.submitStartQpc > 0ll)
                {
                    const double gpuUs = std::clamp(
                        static_cast<double>(now - gpuStart) * qpcToUs,
                        25.0,
                        100000.0);
                    blendEma64(emaGpuFrameExecUs, gpuUs);
                }
                lastCompletedGpuQpc = now;
                st.active = false;
            }
        }
    }

    void recordPresentFenceSignal(uint64_t fenceVal, ID3D12Fence* presentFence) noexcept
    {
        pollCompletedPresentFences(presentFence);
        PendingFenceStamp& dst = pendingFences[nextPendingSlot % kPendingFenceSlots];
        ++nextPendingSlot;
        dst.fenceValue = fenceVal;
        dst.submitStartQpc = (submitStartQpc > 0ll) ? submitStartQpc : nowQpc();
        dst.active = true;
    }

    void recordMarkerQpc(int markerType) noexcept
    {
        const int64_t t = nowQpc();
        switch (markerType)
        {
            case 0: // SIMULATION_START
                simStartQpc = t;
                break;
            case 1: // SIMULATION_END
                simEndQpc = t;
                if (simStartQpc > 0ll && simEndQpc >= simStartQpc)
                {
                    blendEma64(emaSimUs, static_cast<double>(simEndQpc - simStartQpc) * qpcToUs);
                }
                break;
            case 2: // RENDERSUBMIT_START
                submitStartQpc = t;
                break;
            case 3: // RENDERSUBMIT_END
                submitEndQpc = t;
                if (submitStartQpc > 0ll && submitEndQpc >= submitStartQpc)
                {
                    blendEma64(emaSubmitUs, static_cast<double>(submitEndQpc - submitStartQpc) * qpcToUs);
                }
                if (simStartQpc > 0ll && submitEndQpc >= simStartQpc)
                {
                    const double totalCpuUs = std::clamp(
                        static_cast<double>(submitEndQpc - simStartQpc) * qpcToUs,
                        25.0,
                        100000.0);
                    blendEma64(emaCpuSimPlusSubmitUs, totalCpuUs);
                    const double estPcLatUs = totalCpuUs + ((emaGpuFrameExecUs > 0.0) ? emaGpuFrameExecUs : 0.0);
                    blendEma64(emaPcLatencyUs, estPcLatUs);
                }
                break;
            case 4: // PRESENT_START
                presentStartQpc = t;
                break;
            case 5: // PRESENT_END
                presentEndQpc = t;
                break;
            default:
                break;
        }
    }

    void updateFromStreamlineState() noexcept
    {
        firedodo_streamline::ReflexLatency latency{};
        if (!firedodo_streamline::readReflexLatency(latency))
        {
            return;
        }
        if (latency.gpuActiveRenderTimeUs > 0u)
        {
            blendEma64(emaGpuFrameExecUs, static_cast<double>(latency.gpuActiveRenderTimeUs));
        }
        if (latency.pcLatencyUs > 0u && latency.pcLatencyUs < 250000u)
        {
            blendEma64(emaPcLatencyUs, static_cast<double>(latency.pcLatencyUs));
        }
    }

    void sleepIfGpuBound(int reflexMode) noexcept
    {
        (void)reflexMode;
    }

    const char* backendName() const noexcept
    {
        switch (backend)
        {
            case ReflexBackendKind::Streamline:        return "SL-Reflex";
            case ReflexBackendKind::NvApi:             return "NvAPI-Reflex";
            case ReflexBackendKind::D3D12WaitablePacer:return "D3D12-WaitablePacer";
            default:                                   return "Inactive";
        }
    }
};

    extern BuiltInD3D12ReflexPacerState sReflexPacer;

    void disableStreamlineFrameGenMode() noexcept;
} // namespace firedodo_d3d12_rtx
