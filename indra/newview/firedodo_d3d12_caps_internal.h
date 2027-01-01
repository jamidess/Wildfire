// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Unified D3D12 hardware capability snapshot (ARCH C9), queue clock calibration
// math (ARCH C10), and one-shot Auto-DRED marker persistence after device loss.
// Keep dependencies minimal (<d3d12.h> + STL) so standalone C++ unit tests can
// compile and exercise this header directly.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace firedodo_d3d12_caps
{
    struct D3D12Caps
    {
        bool valid = false;
        std::uint32_t resourceBindingTier = 0u;
        std::uint32_t tiledResourcesTier = 0u;
        std::uint32_t conservativeRasterizationTier = 0u;
        bool waveOps = false;
        std::uint32_t waveLaneCountMin = 0u;
        std::uint32_t waveLaneCountMax = 0u;
        bool copyQueueTimestampQueriesSupported = false;
        bool native16BitShaderOpsSupported = false;
        std::uint32_t raytracingTier = 0u;
        std::uint32_t variableShadingRateTier = 0u;
        std::uint32_t shadingRateImageTileSize = 0u;
        std::uint32_t meshShaderTier = 0u;
        std::uint32_t samplerFeedbackTier = 0u;
        bool enhancedBarriersSupported = false;
        bool gpuUploadHeapSupported = false;
        bool opacityMicromapsSupported = false;
        bool serActuallyReorders = false;
        std::uint32_t highestShaderModel = 0u;
        std::uint32_t linearAlgebraTier = 0u;
        bool neuralRadianceCacheSupported = false;
    };

    struct QueueClockCalibration
    {
        std::uint64_t gpuTimestamp = 0u;
        std::uint64_t cpuQpcTimestamp = 0u;
        std::uint64_t gpuFreq = 0u;
        std::uint64_t qpcFreq = 0u;
        bool valid = false;
    };

    inline D3D12Caps queryD3D12CapsUncached(ID3D12Device* dev) noexcept
    {
        D3D12Caps caps{};
        if (!dev)
        {
            return caps;
        }
        caps.valid = true;

        D3D12_FEATURE_DATA_D3D12_OPTIONS opt0{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opt0, sizeof(opt0))))
        {
            caps.resourceBindingTier = static_cast<std::uint32_t>(opt0.ResourceBindingTier);
            caps.tiledResourcesTier = static_cast<std::uint32_t>(opt0.TiledResourcesTier);
            caps.conservativeRasterizationTier = static_cast<std::uint32_t>(opt0.ConservativeRasterizationTier);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS1 opt1{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &opt1, sizeof(opt1))))
        {
            caps.waveOps = (opt1.WaveOps != FALSE);
            caps.waveLaneCountMin = static_cast<std::uint32_t>(opt1.WaveLaneCountMin);
            caps.waveLaneCountMax = static_cast<std::uint32_t>(opt1.WaveLaneCountMax);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS3 opt3{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS3, &opt3, sizeof(opt3))))
        {
            caps.copyQueueTimestampQueriesSupported = (opt3.CopyQueueTimestampQueriesSupported != FALSE);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS4 opt4{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS4, &opt4, sizeof(opt4))))
        {
            caps.native16BitShaderOpsSupported = (opt4.Native16BitShaderOpsSupported != FALSE);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &opt5, sizeof(opt5))))
        {
            caps.raytracingTier = static_cast<std::uint32_t>(opt5.RaytracingTier);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS6 opt6{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &opt6, sizeof(opt6))))
        {
            caps.variableShadingRateTier = static_cast<std::uint32_t>(opt6.VariableShadingRateTier);
            caps.shadingRateImageTileSize = static_cast<std::uint32_t>(opt6.ShadingRateImageTileSize);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS7 opt7{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &opt7, sizeof(opt7))))
        {
            caps.meshShaderTier = static_cast<std::uint32_t>(opt7.MeshShaderTier);
            caps.samplerFeedbackTier = static_cast<std::uint32_t>(opt7.SamplerFeedbackTier);
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS12 opt12{};
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &opt12, sizeof(opt12))))
        {
            caps.enhancedBarriersSupported = (opt12.EnhancedBarriersSupported != FALSE);
        }

        // D3D12_FEATURE_D3D12_OPTIONS16 (enum 42) layout: { BOOL DynamicDepthBiasSupported; BOOL GPUUploadHeapSupported; }
        struct Options16Probe
        {
            BOOL dynamicDepthBiasSupported = FALSE;
            BOOL gpuUploadHeapSupported = FALSE;
        };
        Options16Probe opt16{};
        if (SUCCEEDED(dev->CheckFeatureSupport(
                static_cast<D3D12_FEATURE>(42), &opt16, sizeof(opt16))))
        {
            caps.gpuUploadHeapSupported = (opt16.gpuUploadHeapSupported != FALSE);
        }

        // Wildfire R157 (PT Steg 3A): Probe D3D12_FEATURE_D3D12_OPTIONS22 (enum 65) safely via POD layout
        // so standalone tests work with or without Agility SDK 1.621+ headers.
        struct Options22Probe
        {
            BOOL shaderExecutionReorderingActuallyReorders = FALSE;
            BOOL createByteOffsetViewsSupported = FALSE;
            UINT max1DDispatchSize = 0u;
            UINT max1DDispatchMeshSize = 0u;
        };
        Options22Probe opt22{};
        if (SUCCEEDED(dev->CheckFeatureSupport(
                static_cast<D3D12_FEATURE>(65), &opt22, sizeof(opt22))))
        {
            caps.serActuallyReorders = (opt22.shaderExecutionReorderingActuallyReorders != FALSE);
        }

        constexpr D3D_SHADER_MODEL kProbeModels[8] = {
            static_cast<D3D_SHADER_MODEL>(0x6A),
            static_cast<D3D_SHADER_MODEL>(0x69),
            static_cast<D3D_SHADER_MODEL>(0x68),
            static_cast<D3D_SHADER_MODEL>(0x67),
            static_cast<D3D_SHADER_MODEL>(0x66),
            static_cast<D3D_SHADER_MODEL>(0x65),
            static_cast<D3D_SHADER_MODEL>(0x60),
            static_cast<D3D_SHADER_MODEL>(0x51),
        };
        for (const D3D_SHADER_MODEL probe : kProbeModels)
        {
            D3D12_FEATURE_DATA_SHADER_MODEL smData{};
            smData.HighestShaderModel = probe;
            if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &smData, sizeof(smData))))
            {
                caps.highestShaderModel = static_cast<std::uint32_t>(smData.HighestShaderModel);
                break;
            }
        }
        caps.opacityMicromapsSupported = (caps.raytracingTier >= 12u) && (caps.highestShaderModel >= 0x69u);

        // Phase 2A (NRC): Probe D3D12_FEATURE_LINEAR_ALGEBRA_SUPPORT (enum 77, Agility SDK 1.621+ / SM 6.10)
        // safely via POD layout so standalone tests work with or without Agility SDK 1.621+ headers.
        struct LinearAlgebraSupportProbe
        {
            UINT linearAlgebraTier = 0u;
        };
        LinearAlgebraSupportProbe laProbe{};
        if (SUCCEEDED(dev->CheckFeatureSupport(
                static_cast<D3D12_FEATURE>(77), &laProbe, sizeof(laProbe))))
        {
            caps.linearAlgebraTier = static_cast<std::uint32_t>(laProbe.linearAlgebraTier);
        }
        caps.neuralRadianceCacheSupported =
            (caps.highestShaderModel >= 0x6Au) && (caps.linearAlgebraTier >= 0x10u);

        return caps;
    }

    struct CachedCapsSlot
    {
        std::mutex mutex;
        ID3D12Device* device = nullptr;
        D3D12Caps caps{};
    };

    inline CachedCapsSlot& cachedCapsSlot() noexcept
    {
        static CachedCapsSlot sSlot;
        return sSlot;
    }

    inline D3D12Caps queryD3D12CapsForDevice(ID3D12Device* dev) noexcept
    {
        if (!dev)
        {
            return D3D12Caps{};
        }
        auto& slot = cachedCapsSlot();
        std::lock_guard<std::mutex> lock(slot.mutex);
        if (slot.device == dev && slot.caps.valid)
        {
            return slot.caps;
        }
        slot.caps = queryD3D12CapsUncached(dev);
        slot.device = dev;
        return slot.caps;
    }

    inline void resetCachedD3D12Caps(ID3D12Device* dev = nullptr) noexcept
    {
        auto& slot = cachedCapsSlot();
        std::lock_guard<std::mutex> lock(slot.mutex);
        if (dev == nullptr || slot.device == dev)
        {
            slot.device = nullptr;
            slot.caps = D3D12Caps{};
        }
    }

    inline std::string formatCapsLogLine(const D3D12Caps& c)
    {
        std::ostringstream oss;
        oss << "[D3D12Caps] bindTier=" << c.resourceBindingTier
            << " tiledTier=" << c.tiledResourcesTier
            << " consRastTier=" << c.conservativeRasterizationTier
            << " sm=0x" << std::hex << c.highestShaderModel << std::dec
            << " rtTier=" << c.raytracingTier
            << " vrsTier=" << c.variableShadingRateTier
            << "(tile=" << c.shadingRateImageTileSize << ")"
            << " meshTier=" << c.meshShaderTier
            << " sfsTier=" << c.samplerFeedbackTier
            << " wave=" << (c.waveOps ? 1 : 0)
            << "(" << c.waveLaneCountMin << ".." << c.waveLaneCountMax << ")"
            << " copyTs=" << (c.copyQueueTimestampQueriesSupported ? 1 : 0)
            << " fp16=" << (c.native16BitShaderOpsSupported ? 1 : 0)
            << " enhBar=" << (c.enhancedBarriersSupported ? 1 : 0)
            << " gpuUpload=" << (c.gpuUploadHeapSupported ? 1 : 0)
            << " omm=" << (c.opacityMicromapsSupported ? 1 : 0)
            << " ser=" << (c.serActuallyReorders ? 1 : 0)
            << " linalg=0x" << std::hex << c.linearAlgebraTier << std::dec
            << " nrc=" << (c.neuralRadianceCacheSupported ? 1 : 0);
        return oss.str();
    }

    inline QueueClockCalibration sampleQueueClockCalibration(
        ID3D12CommandQueue* queue,
        std::uint64_t knownGpuFreq = 0u) noexcept
    {
        QueueClockCalibration out{};
        if (!queue)
        {
            return out;
        }
        UINT64 gpuFreq = knownGpuFreq;
        if (gpuFreq == 0u)
        {
            if (FAILED(queue->GetTimestampFrequency(&gpuFreq)) || gpuFreq == 0u)
            {
                return out;
            }
        }
        LARGE_INTEGER qpcFreq{};
        if (!QueryPerformanceFrequency(&qpcFreq) || qpcFreq.QuadPart <= 0)
        {
            return out;
        }
        UINT64 gpuTs = 0u;
        UINT64 cpuTs = 0u;
        if (FAILED(queue->GetClockCalibration(&gpuTs, &cpuTs)) || gpuTs == 0u || cpuTs == 0u)
        {
            return out;
        }
        out.gpuTimestamp = gpuTs;
        out.cpuQpcTimestamp = cpuTs;
        out.gpuFreq = gpuFreq;
        out.qpcFreq = static_cast<std::uint64_t>(qpcFreq.QuadPart);
        out.valid = true;
        return out;
    }

    // Converts a GPU timestamp tick from a queue into milliseconds on the common
    // QPC CPU timeline (relative to an arbitrary epoch; differences across queues
    // using the same QPC clock represent true wall-clock alignment).
    inline bool gpuTickToCpuTimelineMs(
        std::uint64_t gpuTick,
        const QueueClockCalibration& cal,
        double& outCpuMs) noexcept
    {
        if (!cal.valid || cal.gpuFreq == 0u || cal.qpcFreq == 0u || gpuTick == 0u)
        {
            return false;
        }
        const double deltaGpuMs =
            (static_cast<double>(static_cast<std::int64_t>(gpuTick - cal.gpuTimestamp)) * 1000.0) /
            static_cast<double>(cal.gpuFreq);
        const double anchorCpuMs =
            (static_cast<double>(cal.cpuQpcTimestamp) * 1000.0) /
            static_cast<double>(cal.qpcFreq);
        outCpuMs = anchorCpuMs + deltaGpuMs;
        return std::isfinite(outCpuMs);
    }

    inline double computeTimelineOverlapMs(
        double aStartMs,
        double aEndMs,
        double bStartMs,
        double bEndMs) noexcept
    {
        if (!std::isfinite(aStartMs) || !std::isfinite(aEndMs) ||
            !std::isfinite(bStartMs) || !std::isfinite(bEndMs) ||
            aEndMs <= aStartMs || bEndMs <= bStartMs)
        {
            return 0.0;
        }
        const double lo = std::max(aStartMs, bStartMs);
        const double hi = std::min(aEndMs, bEndMs);
        return (hi > lo) ? (hi - lo) : 0.0;
    }

    // =========================================================================
    // Auto-DRED one-shot sentinel: arms lightweight DRED for the next launch
    // after an unexpected live device removal, without touching user settings
    // outside LOCALAPPDATA (or FIREDODO_D3D12_AUTO_DRED_MARKER in unit tests).
    // =========================================================================
    inline std::atomic<bool>& sessionDredConfiguredFlag() noexcept
    {
        static std::atomic<bool> sConfigured{false};
        return sConfigured;
    }

    inline bool shouldArmAutoDredOnDeviceRemoval(bool dredWasAlreadyEnabled) noexcept
    {
        return !dredWasAlreadyEnabled;
    }

    inline std::filesystem::path resolveAutoDredMarkerPath() noexcept
    {
        try
        {
            wchar_t overrideBuf[1024]{};
            const DWORD ovLen = GetEnvironmentVariableW(
                L"FIREDODO_D3D12_AUTO_DRED_MARKER",
                overrideBuf,
                static_cast<DWORD>(ARRAYSIZE(overrideBuf)));
            if (ovLen > 0u && ovLen < ARRAYSIZE(overrideBuf))
            {
                return std::filesystem::path(overrideBuf);
            }
            wchar_t localBuf[1024]{};
            const DWORD locLen = GetEnvironmentVariableW(
                L"LOCALAPPDATA",
                localBuf,
                static_cast<DWORD>(ARRAYSIZE(localBuf)));
            if (locLen > 0u && locLen < ARRAYSIZE(localBuf))
            {
                return std::filesystem::path(localBuf) / L"FiredodoD3D12" / L"auto_dred_next_launch.flag";
            }
        }
        catch (...)
        {
        }
        return std::filesystem::path{};
    }

    inline bool armAutoDredForNextLaunch(HRESULT removedReason) noexcept
    {
        try
        {
            const auto path = resolveAutoDredMarkerPath();
            if (path.empty())
            {
                return false;
            }
            std::error_code ec;
            if (path.has_parent_path())
            {
                std::filesystem::create_directories(path.parent_path(), ec);
            }
            std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open())
            {
                return false;
            }
            char line[64]{};
            std::snprintf(line, sizeof(line), "removedReason=0x%08x\n", static_cast<unsigned>(removedReason));
            ofs << line;
            ofs.flush();
            return ofs.good();
        }
        catch (...)
        {
            return false;
        }
    }

    inline bool consumeAutoDredMarkerIfPresent() noexcept
    {
        try
        {
            const auto path = resolveAutoDredMarkerPath();
            if (path.empty())
            {
                return false;
            }
            std::error_code ec;
            if (!std::filesystem::exists(path, ec) || ec)
            {
                return false;
            }
            std::filesystem::remove(path, ec);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    // Round 62 (ARCH D / Gap G12): SM 6.6 wave-intrinsic compute control & telemetry.
    // Opt-out kill-switch: FIREDODO_D3D12_WAVE_INTRINSICS=0 compiles legacy groupshared/atomic fallback.
    struct WaveIntrinsicsTelemetry
    {
        std::atomic<std::uint32_t> active{0u};
        std::atomic<std::uint32_t> laneCount{0u};
        std::atomic<std::uint32_t> wavePipelinesCompiled{0u};
    };

    inline WaveIntrinsicsTelemetry sWaveTelemetry{};

    inline bool parseWaveIntrinsicsEnvStr(const char* raw) noexcept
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

    inline bool waveIntrinsicsEnvEnabled() noexcept
    {
        static const bool sOn = []() noexcept {
#if defined(_MSC_VER)
            char* raw = nullptr;
            std::size_t len = 0u;
            bool on = true;
            if (_dupenv_s(&raw, &len, "FIREDODO_D3D12_WAVE_INTRINSICS") == 0 && raw != nullptr)
            {
                on = parseWaveIntrinsicsEnvStr(raw);
                std::free(raw);
            }
            return on;
#else
            return parseWaveIntrinsicsEnvStr(std::getenv("FIREDODO_D3D12_WAVE_INTRINSICS"));
#endif
        }();
        return sOn;
    }

    inline bool waveIntrinsicsActiveForDevice(ID3D12Device* dev) noexcept
    {
        if (!waveIntrinsicsEnvEnabled() || !dev)
        {
            return false;
        }
        const D3D12Caps caps = queryD3D12CapsForDevice(dev);
        const bool ok = caps.waveOps && caps.waveLaneCountMin >= 4u;
        if (ok)
        {
            sWaveTelemetry.active.store(1u, std::memory_order_relaxed);
            sWaveTelemetry.laneCount.store(caps.waveLaneCountMin, std::memory_order_relaxed);
        }
        return ok;
    }
} // namespace firedodo_d3d12_caps
