// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_cutover_internal.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace firedodo_d3d12_cutover
{
    std::wstring firedodoUtf8ToWidePath(const std::string& utf8);
    std::wstring firedodoToExtendedWin32PathW(const std::wstring& rawPath);
    bool firedodoEnsureDirectoryTreeW(const std::wstring& dirW);
    bool firedodoEnsureParentDirectoryTreeW(const std::wstring& filePathW);
    bool firedodoDeleteFileExtendedW(const std::wstring& pathW) noexcept;
    bool firedodoAtomicWriteBytesExtendedW(
        const std::wstring& finalPathW,
        const void* part1,
        std::size_t part1Bytes,
        const void* part2,
        std::size_t part2Bytes,
        std::atomic<U64>& tempSeq) noexcept;

    std::string resolveDiskPsoCacheFilePath() noexcept;
    std::string ensureDiskPsoCacheLoadedOnce() noexcept;
    void saveDiskPsoCacheIfGrown(
        const std::string& cacheFilePath,
        std::size_t entriesBefore) noexcept;
    void firedodoShutdownDriverPsoLibrary() noexcept;

    // Lightweight native Win32 startup overlay shown only on cold shader/PSO cache misses (>= 400 ms)
    // before the first swapchain Present. Zero overhead on warm cache hits.
    void firedodoNotifyShaderCompileProgress(const char* stageLabel) noexcept;
    void firedodoNotifyShaderCompileProgressW(const wchar_t* stageLabel) noexcept;
    void firedodoHideShaderCompileOverlay() noexcept;
    void firedodoShutdownShaderCompileOverlay() noexcept;

    // Round 64 + Round 66 (ARCH C10 / Gap G10): Driver PSO compilation, cache-hit & parallel batch telemetry.
    struct FiredodoDriverPsoTelemetrySnapshot
    {
        U64 cacheHits = 0u;
        U64 compilesTotal = 0u;
        U64 compileFailed = 0u;
        U64 compileTotalUs = 0u;
        U64 compileMaxUs = 0u;
        U64 parallelBatches = 0u;
        U64 parallelJobs = 0u;
        U64 parallelWallUs = 0u;
        U32 parallelMaxWorkers = 0u;
    };
    FiredodoDriverPsoTelemetrySnapshot firedodoSnapshotDriverPsoTelemetry() noexcept;

    // Round 66: Parallel cold-start PSO compilation (FIREDODO_D3D12_PARALLEL_PSO_COMPILE, default ON).
    bool firedodoParseParallelPsoEnvStr(const char* raw) noexcept;
    bool firedodoParallelPsoCompileEnabled() noexcept;
    std::size_t firedodoComputeParallelPsoWorkerCount(
        std::size_t jobCount,
        unsigned hardwareThreads,
        bool enabled) noexcept;

    class FiredodoParallelPsoBatch
    {
    public:
        explicit FiredodoParallelPsoBatch(ID3D12Device* dev) noexcept;
        ~FiredodoParallelPsoBatch() noexcept;
        FiredodoParallelPsoBatch(const FiredodoParallelPsoBatch&) = delete;
        FiredodoParallelPsoBatch& operator=(const FiredodoParallelPsoBatch&) = delete;

        void enqueueGraphics(
            const wchar_t* name,
            const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
            ID3D12PipelineState** outPso,
            bool* outOptionalFailFlag = nullptr,
            bool csmDiagCritical = false) noexcept;

        void enqueueCompute(
            const wchar_t* name,
            const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
            ID3D12PipelineState** outPso,
            bool* outOptionalFailFlag = nullptr) noexcept;

        std::size_t size() const noexcept;
        // Compiles all enqueued PSOs concurrently across bounded worker threads (or serially when
        // disabled/single job), commits outputs deterministically on the calling thread, and
        // returns true iff all required jobs (outOptionalFailFlag == nullptr) succeeded.
        bool executeAndJoin(bool* outCsmDiagFailed = nullptr) noexcept;

    private:
        struct Job
        {
            bool isCompute = false;
            bool csmDiagCritical = false;
            std::wstring name;
            D3D12_GRAPHICS_PIPELINE_STATE_DESC gDesc{};
            D3D12_COMPUTE_PIPELINE_STATE_DESC cDesc{};
            std::vector<std::uint8_t> vsBytes;
            std::vector<std::uint8_t> psBytes;
            std::vector<std::uint8_t> dsBytes;
            std::vector<std::uint8_t> hsBytes;
            std::vector<std::uint8_t> gsBytes;
            std::vector<std::uint8_t> csBytes;
            std::vector<D3D12_INPUT_ELEMENT_DESC> inputElements;
            std::vector<std::string> semanticNames;
            ID3D12RootSignature* rootSigRef = nullptr;
            ID3D12PipelineState** outPso = nullptr;
            bool* outOptionalFailFlag = nullptr;
            ID3D12PipelineState* createdPso = nullptr;
            HRESULT hr = E_FAIL;
        };

        void releaseJobRefs() noexcept;

        ID3D12Device* mDevice = nullptr;
        std::vector<Job> mJobs;
    };
} // namespace firedodo_d3d12_cutover

HRESULT firedodoLoadOrCreateGraphicsPso(
    ID3D12Device* dev,
    const wchar_t* name,
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
    ID3D12PipelineState** outPso) noexcept;

HRESULT firedodoLoadOrCreateComputePso(
    ID3D12Device* dev,
    const wchar_t* name,
    const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
    ID3D12PipelineState** outPso) noexcept;
