// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_d3d12_cutover_internal.h"
#include "firedodo_pipeline_progress.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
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

    // Shaders and pipelines used to be built one after another on the thread that draws, the first time
    // somebody asked for them: 43 seconds of blank window at the first start after an update, and 18 more
    // when ray tracing was asked for. The functions that build them are also the only complete list of what
    // is needed, so there is no second list to keep. They run once with a collector on their thread: what is
    // missing is written down as a job and the asker gets a stand-in. The jobs run side by side, and then the
    // same functions run again and find everything made. A job that fails costs time, never correctness: what
    // it did not make is built the old way.
    class FiredodoPipelineCollector
    {
    public:
        // What the rounds of one build have tried so far.
        struct Made
        {
            ~Made() noexcept { clear(); }
            void clear() noexcept;

            std::mutex mutex;
            std::vector<U64> shaders;
            std::unordered_map<U64, ID3D12Pageable*> pipelines; // null: it could not be made ahead
        };

        explicit FiredodoPipelineCollector(Made& made) noexcept : mMade(made) {}
        FiredodoPipelineCollector(const FiredodoPipelineCollector&) = delete;
        FiredodoPipelineCollector& operator=(const FiredodoPipelineCollector&) = delete;

        // Puts a collector on this thread, or takes it off (nullptr) for what has to exist at once.
        class OnThisThread
        {
        public:
            explicit OnThisThread(FiredodoPipelineCollector* collector) noexcept;
            ~OnThisThread() noexcept;
            OnThisThread(const OnThisThread&) = delete;
            OnThisThread& operator=(const OnThisThread&) = delete;

        private:
            FiredodoPipelineCollector* mBefore = nullptr;
        };
        static FiredodoPipelineCollector* active() noexcept;
        static bool isStandIn(const void* bytes, std::size_t size) noexcept;

        // For a shader that is not in the cache. True: written down, and outBytecode is a stand-in.
        // False: an earlier round has tried it already, so it has to be built here.
        bool takeShader(
            U64 key,
            std::function<void()> build,
            std::vector<std::uint8_t>& outBytecode) noexcept;

        // For a pipeline. True: outHr is the answer, and E_PENDING says that a later round has it.
        // False: it has to be built here.
        bool takeGraphics(
            ID3D12Device* dev, const wchar_t* name, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
            ID3D12PipelineState** outPso, HRESULT& outHr) noexcept;
        bool takeCompute(
            ID3D12Device* dev, const wchar_t* name, const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc,
            ID3D12PipelineState** outPso, HRESULT& outHr) noexcept;
        // The same for the ray tracing state object of a shader library. build() makes it, or returns null.
        bool takeStateObject(
            const std::vector<std::uint8_t>& library, std::function<ID3D12StateObject*()> build,
            ID3D12StateObject** outObject, HRESULT& outHr) noexcept;

        // True when somebody was told to come back.
        bool heldBack() const noexcept { return mHeldBack; }
        // Pipelines that could not even be written down, because their shaders are not made yet.
        std::size_t waiting() const noexcept { return mWaiting; }
        std::vector<std::function<void()>> takeJobs() noexcept;

    private:
        HRESULT waitForShaders() noexcept;
        template <class Desc>
        bool takePipeline(
            ID3D12Device* dev, const wchar_t* name, const Desc& desc, U64 key,
            ID3D12PipelineState** outPso, HRESULT& outHr) noexcept;
        // True: outFound is null and a later round has it, or it is what an earlier round made.
        bool takeObject(
            U64 key, const std::function<std::function<ID3D12Pageable*()>()>& describe,
            ID3D12Pageable*& outFound) noexcept;

        Made& mMade;
        std::vector<U64> mNewShaders;
        std::vector<U64> mNewPipelines;
        std::vector<std::function<void()>> mJobs;
        std::size_t mWaiting = 0u;
        bool mHeldBack = false;
    };

    // One build: rounds of asking, with the jobs of each round run side by side in between. One thread at a
    // time may use it.
    class FiredodoPipelineBuild
    {
    public:
        FiredodoPipelineBuild();
        ~FiredodoPipelineBuild() noexcept;
        FiredodoPipelineBuild(const FiredodoPipelineBuild&) = delete;
        FiredodoPipelineBuild& operator=(const FiredodoPipelineBuild&) = delete;

        // ask() builds everything, or as much as can be built now. True: it got everything, and outAnswer is
        // what it said. False: pieces are being made, come back later (never with mayWait, which waits).
        bool step(const std::function<bool()>& ask, bool mayWait, bool& outAnswer) noexcept;
        // Drops what has not begun and waits for what has. Has to come before the device goes away, and
        // firedodoShutdownDriverPsoLibrary sees to that for every build there is.
        void stop() noexcept;
        static void stopAll() noexcept;

    private:
        void startJobs(std::vector<std::function<void()>>&& jobs, bool behindThePicture) noexcept;
        void runJobs(bool worker) noexcept;
        bool runOneJob() noexcept;
        void finishJobs() noexcept;
        void forget() noexcept;

        FiredodoPipelineCollector::Made mMade;
        std::vector<std::function<void()>> mJobs;
        std::vector<std::thread> mWorkers;
        std::atomic<std::size_t> mNext{0u};
        std::atomic<std::size_t> mLeft{0u};
        std::atomic<bool> mStop{false};
        std::size_t mDone = 0u;  // pieces made in the rounds before this one
        std::size_t mTotal = 0u; // as counted into the progress
        unsigned mRounds = 0u;
        std::chrono::steady_clock::time_point mBegan;
    };

    // The viewer has asked for it (firedodoBuildPipelinesBehindThePicture). Everything else (tests, tools)
    // waits until the pieces are made, as before.
    bool firedodoPipelinesBuiltBehindThePicture() noexcept;

    // The pipelines of a part of the picture that is not always there: the sea, fog, clouds, rain, snow. They are made
    // behind the picture the first time somebody wants them, and it does without that part until it has them. (The
    // thread that draws made them one after another, and the first weather stood still for two seconds.)
    // ask() asks for all of them, also when the first one is not there yet, so that they are made side by side.
    // True: they are there. ioFailed: they cannot be made, and there is no use in asking again.
    template <class Ask>
    bool ensurePassPipelines(bool& ioFailed, const Ask& ask) noexcept
    {
        static FiredodoPipelineBuild* const sBuild = new FiredodoPipelineBuild(); // every Ask is a type of its own
        bool made = false;
        if (!firedodoPipelinesBuiltBehindThePicture())
        {
            made = ask();
        }
        else if (!sBuild->step(ask, false, made))
        {
            return false;
        }
        ioFailed = !made;
        return made;
    }

    // True while the viewer's picture has to do without ray tracing, because what it needs is not made yet. Any
    // thread may ask.
    bool firedodoRayTracingAwaited() noexcept;
    void firedodoSetRayTracingPipelinesMade(bool made) noexcept;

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
