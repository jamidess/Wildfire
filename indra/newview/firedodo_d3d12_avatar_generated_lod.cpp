// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
/**
 * @file firedodo_d3d12_avatar_generated_lod.cpp
 * @brief Round 28: generated avatar LODs: worker-thread simplification, RAM cache, per-avatar levels.
 */

#include "llviewerprecompiledheaders.h"

#include "firedodo_d3d12_avatar_generated_lod_internal.h"
#include "firedodo_d3d12_avatar_generated_lod_build_internal.h"
#include "firedodo_d3d12_hybrid_impostor_policy_internal.h"

#include "llmeshrepository.h"
#include "llviewercontrol.h"

extern bool gHeadlessClient;

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace firedodo_d3d12_avatar_generated_lod
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        constexpr std::size_t kCacheBudgetBytes = 384ull * 1024ull * 1024ull;
        constexpr std::size_t kMaxCacheEntries = 65536u;
        constexpr std::size_t kEntryOverheadBytes = 256u;
        constexpr std::uint64_t kSnapshotBytesPerFrame = 8ull * 1024ull * 1024ull;
        constexpr std::uint64_t kMaxQueuedBytes = 256ull * 1024ull * 1024ull;
        constexpr std::size_t kMaxQueuedJobs = 4096u;
        constexpr std::uint32_t kTelemetryFrames = 300u;
        constexpr std::uint32_t kAvatarForgetFrames = 600u;
        constexpr std::uint32_t kEvictMinIdleFrames = 2u;
        constexpr std::size_t kMaxHeaderCacheEntries = 65536u;
        constexpr std::uint32_t kMaxArrivalWaitFrames = 15u;
        constexpr std::uint32_t kArrivalEpisodeGapFrames = 30u;
        constexpr std::uint32_t kPinFrames = 8u;

        struct StoredLevel
        {
            std::vector<std::uint16_t> kept16;
            std::vector<std::uint32_t> kept32;
            std::vector<std::uint16_t> indices16;
            std::vector<std::uint32_t> indices32;
            std::uint32_t keptCount = 0u;
            std::uint32_t indexCount = 0u;
            float errorMeters = 0.0f;
            float areaShare = 1.0f;
        };

        struct Entry
        {
            EntryState state = EntryState::Pending;
            std::uint32_t lastUsedFrame = 0u;
            std::uint32_t sourceTriangles = 0u; // after the hidden-face filter
            std::array<std::uint8_t, kLevelCount> sameAs{kNoLevel, kNoLevel, kNoLevel, kNoLevel};
            std::array<StoredLevel, kLevelCount> levels{};
            std::array<bool, kLevelCount> areaRejected{}; // Round 28c telemetry
            std::array<bool, kLevelCount> minRedRejected{}; // Round 50 telemetry
            std::array<bool, kLevelCount> sloppyFallbackUsed{}; // Round 61 telemetry
            std::array<std::uint32_t, kLevelCount> sloppyTrisSaved{};
            std::array<std::uint8_t, kLevelCount> cachedResolved{};
            std::array<float, kLevelCount> cachedLevelTris{};
            bool cachedReady = false;
            std::size_t bytes = kEntryOverheadBytes;
        };

        struct Job
        {
            std::uint64_t key = 0u;
            std::vector<float> positions;
            std::vector<float> normals;
            std::vector<std::uint32_t> indices;
            std::uint32_t vertexCount = 0u;
            std::uint64_t bytes = 0u;
        };

        struct JobResult
        {
            std::uint64_t key = 0u;
            bool ok = false;
            double buildMs = 0.0;
            Entry entry;
        };

        struct AvatarLevels
        {
            LevelTriangles latest{}; // last complete harvest frame
            LevelTriangles latestReducible{};
            std::uint32_t latestWaiting = 0u;
            std::uint32_t latestFrame = 0u;
            LevelTriangles current{}; // harvest frame in progress
            LevelTriangles currentReducible{};
            std::uint32_t currentWaiting = 0u;
            std::uint32_t currentFrame = 0u;
            std::uint32_t lastSeenFrame = 0u;
            std::uint8_t level = kNoLevel;
            std::uint32_t waitStartFrame = 0u;
            std::uint32_t waitLastFrame = 0u;
            std::uint32_t waitHeldFrame = 0u; // last frame shouldWaitForGeneratedLevels said wait
            bool waitTimedOut = false;
        };

        struct SlicePin
        {
            std::uint8_t level = 0u;
            std::uint32_t frame = 0u;
        };

        struct Window
        {
            std::uint32_t startFrame = 0u;
            std::uint32_t selectionFrames = 0u;
            double avatars = 0.0;
            std::array<double, kLevelCount> levelAvatars{};
            double chosenTris = 0.0;
            double chosenTrisMax = 0.0;
            double chosenReducibleTris = 0.0;
            StepTriangles predictedTris{};
            std::uint32_t stepMin = kGlobalStepCount;
            std::uint32_t stepMax = 0u;
            std::uint32_t stepChanges = 0u;
            std::uint32_t nearAvatars = 0u;
            std::uint32_t drawnFrames = 0u;
            std::array<double, kLevelCount> drawnTris{};
            std::array<double, kLevelCount> drawnVerts{};
            std::array<double, kDrawnReasonCount> drawnL0TrisByReason{};
            double drawnTrisMax = 0.0;
            double drawnVertsMax = 0.0;
            std::uint32_t requests = 0u;
            std::uint32_t refusedBudget = 0u;
            std::uint32_t refusedQueue = 0u;
            std::uint32_t completed = 0u;
            std::uint32_t failed = 0u;
            std::uint32_t evicted = 0u;
            double snapshotBytes = 0.0;
            double buildMs = 0.0;
            double buildMsMax = 0.0;
            double builtSourceTris = 0.0;
            std::array<double, kLevelCount> builtLevelTris{};
            std::array<double, kLevelCount> errorSum{};
            std::array<double, kLevelCount> errorMax{};
            std::array<double, kLevelCount> areaShareSum{};          // Round 28c: stored levels
            std::array<std::uint32_t, kLevelCount> areaRejected{};   // Round 28c: builds per level
            std::array<std::uint32_t, kLevelCount> minRedRejected{}; // Round 50: builds below min reduction
            std::array<std::uint32_t, kLevelCount> sloppyUsed{};     // Round 61: builds reclaimed by sloppy fallback
            std::uint32_t coarserRefusedFrames = 0u;                 // Round 28c
            std::array<std::uint32_t, kLevelCount> errorCount{};
            std::uint32_t switches = 0u;
            std::uint32_t switchesDeferred = 0u;
            std::uint32_t switchesBudgetDeferred = 0u;
            std::uint32_t arrivalWaitSlices = 0u;
            std::uint32_t arrivalTimeouts = 0u;
            std::uint32_t pinHolds = 0u;
        };

        StoredLevel storeLevel(const BuiltLevel& built, std::uint32_t vertexCount)
        {
            StoredLevel s;
            s.keptCount = static_cast<std::uint32_t>(built.keptVertices.size());
            s.indexCount = static_cast<std::uint32_t>(built.indices.size());
            s.errorMeters = built.errorMeters;
            s.areaShare = built.areaShare;
            if (vertexCount <= 65536u)
            {
                s.kept16.reserve(built.keptVertices.size());
                for (const std::uint32_t v : built.keptVertices) s.kept16.push_back(static_cast<std::uint16_t>(v));
            }
            else
            {
                s.kept32 = built.keptVertices;
            }
            if (s.keptCount <= 65536u)
            {
                s.indices16.reserve(built.indices.size());
                for (const std::uint32_t i : built.indices) s.indices16.push_back(static_cast<std::uint16_t>(i));
            }
            else
            {
                s.indices32 = built.indices;
            }
            return s;
        }

        std::size_t storedBytes(const StoredLevel& s) noexcept
        {
            return s.kept16.size() * sizeof(std::uint16_t) + s.kept32.size() * sizeof(std::uint32_t) +
                   s.indices16.size() * sizeof(std::uint16_t) + s.indices32.size() * sizeof(std::uint32_t);
        }

        JobResult runJob(const Job& job) noexcept
        {
            JobResult r;
            r.key = job.key;
            const auto t0 = Clock::now();
            try
            {
                BuildInput in;
                in.positions = job.positions.data();
                in.normals = job.normals.empty() ? nullptr : job.normals.data();
                in.indices = job.indices.data();
                in.vertexCount = job.vertexCount;
                in.indexCount = static_cast<std::uint32_t>(job.indices.size());
                in.allowSloppyFallback = avatarLodSloppyFallbackEnabled();
                const BuildResult built = buildGeneratedLevels(in);
                if (built.ok)
                {
                    r.entry.state = EntryState::Ready;
                    r.entry.sourceTriangles = in.indexCount / 3u;
                    r.entry.areaRejected = built.areaRejected;
                    r.entry.minRedRejected = built.minRedRejected;
                    r.entry.sloppyFallbackUsed = built.sloppyFallbackUsed;
                    r.entry.sloppyTrisSaved = built.sloppyTrisSaved;
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        r.entry.sameAs[level] = built.levels[level].sameAs;
                        if (built.levels[level].sameAs == kNoLevel)
                        {
                            r.entry.levels[level] = storeLevel(built.levels[level], job.vertexCount);
                            r.entry.bytes += storedBytes(r.entry.levels[level]);
                        }
                    }
                    r.ok = true;
                }
            }
            catch (...)
            {
                r.ok = false;
            }
            if (!r.ok)
            {
                r.entry = Entry{};
                r.entry.state = EntryState::Failed;
            }
            r.buildMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            return r;
        }

#ifdef _WIN32
        void configureWorkerThread() noexcept
        {
            const HANDLE thread = GetCurrentThread();
            SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
            using PfnSetThreadDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
            if (HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll"))
            {
                const auto setDesc =
                    reinterpret_cast<PfnSetThreadDescription>(GetProcAddress(kernel32, "SetThreadDescription"));
                if (setDesc)
                {
                    (void)setDesc(thread, L"FiredodoGeneratedLod");
                }
            }
        }
#endif

        std::uint64_t mix64(std::uint64_t h, std::uint64_t v) noexcept
        {
            h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6u) + (h >> 2u);
            return h;
        }

        std::uint64_t finalize64(std::uint64_t h) noexcept
        {
            h ^= h >> 30u;
            h *= 0xBF58476D1CE4E5B9ULL;
            h ^= h >> 27u;
            h *= 0x94D049BB133111EBULL;
            h ^= h >> 31u;
            return h;
        }

        bool isHidden(const SliceSource& src, std::uint32_t raw) noexcept
        {
            for (std::size_t i = 0u; i < src.hiddenCount; ++i)
            {
                if (raw >= src.hidden[i].vStart && raw <= src.hidden[i].vEnd)
                {
                    return true;
                }
            }
            return false;
        }

        // Render-thread state, plus the worker queue (queueMutex) and finished results (doneMutex).
        class GeneratedLods
        {
        public:
            static GeneratedLods& instance() noexcept
            {
                // Immortal, with an explicit shutdown and an atexit hook, so CRT teardown never
                // destroys a mutex while a worker still holds it.
                static GeneratedLods* const sInstance = []() {
                    auto* inst = new GeneratedLods();
                    std::atexit(&shutdownGeneratedLods);
                    return inst;
                }();
                return *sInstance;
            }

            std::atomic<bool> active{false};
            // Round 29: counted by calcLOD, taken by the [D3D12GeneratedLod] line.
            std::atomic<std::uint32_t> sourceLodSwitches{0u};
            std::atomic<std::uint32_t> sourceLodFirst{0u}; // Round 37
            std::atomic<std::uint32_t> sourceNearDwellHolds{0u};

            // Render thread.
            struct LookupCacheSlot
            {
                std::uint64_t key = 0u;
                std::uint64_t rev = 0u;
                Entry* entry = nullptr;
            };
            static constexpr std::size_t kLookupCacheSlots = 16384u;
            std::unordered_map<std::uint64_t, Entry> entries;
            std::uint64_t entriesRevision = 1u;
            std::array<LookupCacheSlot, kLookupCacheSlots> lookupCache{};
            std::size_t cacheBytes = 0u;
            std::uint32_t pending = 0u;
            std::uint32_t frame = 0u;
            std::uint64_t frameSnapshotBytes = 0u;
            std::unordered_map<std::uint32_t, AvatarLevels> avatars;
            // Round 32: the avatar of the last noteAvatarSlice, so the slices of an avatar look it up
            // once. Reset wherever avatars loses entries (map nodes keep their address otherwise).
            std::uint32_t notedAvatarId = 0u;
            AvatarLevels* notedAvatar = nullptr;
            FrameKeySet notedSlices;
            std::uint32_t notedFrame = 0u;
            FrameKeySet drawnSlices;
            std::unordered_map<std::uint64_t, SlicePin> pins;
            std::uint32_t drawnFrame = 0u;
            std::array<double, kLevelCount> frameDrawnTris{};
            std::array<double, kLevelCount> frameDrawnVerts{};
            std::array<double, kDrawnReasonCount> frameDrawnL0TrisByReason{};
            std::uint32_t frameSelectedAvatars = 0u;
            std::uint32_t frameNearAvatars = 0u;
            std::array<std::uint32_t, kLevelCount> frameLevelAvatars{};
            double frameChosenTris = 0.0;
            double frameChosenReducibleTris = 0.0;
            StepTriangles framePredictedTris{};
            GlobalStepState globalStep{};
            SwitchBudget switchBudget{};
            Window window;
            std::uint32_t lastLogFrame = 0u;
            bool everActive = false;
            bool frameGpuUnderPressure = false;
            bool frameGpuRecovered = true;
            std::atomic<std::uint64_t> sloppyFallbackBuildsTotal{0u};
            std::atomic<std::uint64_t> sloppyFallbackTrisSavedTotal{0u};
            std::atomic<std::uint64_t> gpuFeedbackStepsTotal{0u};

            // Header estimates for the source LOD choice (calcLOD, main thread; guarded anyway).
            std::mutex headerMutex;
            std::unordered_map<LLUUID, std::array<float, 2>> headerTris; // LOD 2, high LOD

            // Workers.
            std::mutex queueMutex;
            std::condition_variable queueCv;
            std::deque<std::unique_ptr<Job>> queue;
            std::uint64_t queuedBytes = 0u;
            std::vector<std::thread> workers;
            bool stopping = false;
            std::mutex doneMutex;
            std::vector<JobResult> done;

            void ensureWorkers() noexcept
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                if (!workers.empty() || stopping)
                {
                    return;
                }
                const unsigned hw = std::thread::hardware_concurrency();
                const unsigned count = std::clamp((hw != 0u) ? hw / 6u : 2u, 1u, 3u);
                try
                {
                    for (unsigned i = 0u; i < count; ++i)
                    {
                        workers.emplace_back([this]() { workerLoop(); });
                    }
                }
                catch (...)
                {
                }
            }

            void workerLoop() noexcept
            {
#ifdef _WIN32
                configureWorkerThread();
#endif
                try
                {
                    while (true)
                    {
                        std::unique_ptr<Job> job;
                        {
                            std::unique_lock<std::mutex> lock(queueMutex);
                            queueCv.wait(lock, [this]() { return stopping || !queue.empty(); });
                            if (stopping)
                            {
                                return;
                            }
                            job = std::move(queue.front());
                            queue.pop_front();
                            queuedBytes -= std::min(queuedBytes, job->bytes);
                        }
                        JobResult result = runJob(*job);
                        job.reset();
                        std::lock_guard<std::mutex> lock(doneMutex);
                        done.push_back(std::move(result));
                    }
                }
                catch (...)
                {
                }
            }

            void shutdown() noexcept
            {
                std::vector<std::thread> toJoin;
                {
                    std::lock_guard<std::mutex> lock(queueMutex);
                    stopping = true;
                    queue.clear();
                    queuedBytes = 0u;
                    toJoin.swap(workers);
                }
                queueCv.notify_all();
                for (auto& t : toJoin)
                {
                    if (t.joinable() && t.get_id() != std::this_thread::get_id())
                    {
                        t.join();
                    }
                }
            }

            void clearCache() noexcept
            {
                {
                    std::lock_guard<std::mutex> lock(queueMutex);
                    queue.clear();
                    queuedBytes = 0u;
                }
                entries.clear();
                ++entriesRevision;
                if (entriesRevision == 0u) entriesRevision = 1u;
                cacheBytes = 0u;
                pending = 0u;
                avatars.clear();
                notedAvatar = nullptr;
                notedAvatarId = 0u;
                pins.clear();
                globalStep = GlobalStepState{};
                switchBudget = SwitchBudget{};
            }

            void takeResults(std::uint32_t frameNum) noexcept
            {
                std::vector<JobResult> results;
                {
                    std::lock_guard<std::mutex> lock(doneMutex);
                    results.swap(done);
                }
                for (JobResult& r : results)
                {
                    pending -= std::min<std::uint32_t>(pending, 1u);
                    auto it = entries.find(r.key);
                    if (it == entries.end() || it->second.state != EntryState::Pending)
                    {
                        continue; // dropped while the job ran
                    }
                    const std::uint32_t lastUsed = it->second.lastUsedFrame;
                    window.buildMs += r.buildMs;
                    window.buildMsMax = std::max(window.buildMsMax, r.buildMs);
                    if (r.ok)
                    {
                        ++window.completed;
                        Entry& e = r.entry;
                        e.cachedReady = (e.state == EntryState::Ready);
                        if (e.cachedReady)
                        {
                            for (std::uint8_t level = 0u; level < kLevelCount; ++level)
                            {
                                const std::uint8_t resolved = resolveBuiltLevel(e.sameAs, level);
                                e.cachedResolved[level] = resolved;
                                e.cachedLevelTris[level] = static_cast<float>(
                                    resolved == 0u ? e.sourceTriangles : e.levels[resolved].indexCount / 3u);
                            }
                        }
                        window.builtSourceTris += e.sourceTriangles;
                        for (std::uint8_t level = 1u; level < kLevelCount; ++level)
                        {
                            window.builtLevelTris[level] += e.cachedReady
                                ? static_cast<double>(e.cachedLevelTris[level])
                                : static_cast<double>(
                                      resolveBuiltLevel(e.sameAs, level) == 0u
                                          ? e.sourceTriangles
                                          : e.levels[resolveBuiltLevel(e.sameAs, level)].indexCount / 3u);
                            if (e.sameAs[level] == kNoLevel)
                            {
                                const double errMm = 1000.0 * e.levels[level].errorMeters;
                                window.errorSum[level] += errMm;
                                window.errorMax[level] = std::max(window.errorMax[level], errMm);
                                window.areaShareSum[level] += e.levels[level].areaShare;
                                ++window.errorCount[level];
                            }
                            if (e.areaRejected[level])
                            {
                                ++window.areaRejected[level];
                            }
                            if (e.minRedRejected[level])
                            {
                                ++window.minRedRejected[level];
                            }
                            if (e.sloppyFallbackUsed[level])
                            {
                                ++window.sloppyUsed[level];
                                sloppyFallbackBuildsTotal.fetch_add(1u, std::memory_order_relaxed);
                                sloppyFallbackTrisSavedTotal.fetch_add(e.sloppyTrisSaved[level], std::memory_order_relaxed);
                            }
                        }
                    }
                    else
                    {
                        ++window.failed;
                    }
                    it->second = std::move(r.entry);
                    it->second.lastUsedFrame = std::max(lastUsed, frameNum);
                    cacheBytes += it->second.bytes;
                }
            }

            void evict(std::uint32_t frameNum) noexcept
            {
                if (cacheBytes <= kCacheBudgetBytes && entries.size() <= kMaxCacheEntries)
                {
                    return;
                }
                std::vector<std::pair<std::uint32_t, std::uint64_t>> candidates;
                candidates.reserve(entries.size());
                for (const auto& kv : entries)
                {
                    if (kv.second.state != EntryState::Pending &&
                        kv.second.lastUsedFrame + kEvictMinIdleFrames <= frameNum)
                    {
                        candidates.emplace_back(kv.second.lastUsedFrame, kv.first);
                    }
                }
                std::sort(candidates.begin(), candidates.end());
                const std::size_t byteGoal = kCacheBudgetBytes / 10u * 9u;
                const std::size_t entryGoal = kMaxCacheEntries / 10u * 9u;
                for (const auto& c : candidates)
                {
                    if (cacheBytes <= byteGoal && entries.size() <= entryGoal)
                    {
                        break;
                    }
                    auto it = entries.find(c.second);
                    if (it == entries.end()) continue;
                    cacheBytes -= std::min(cacheBytes, it->second.bytes);
                    entries.erase(it);
                    ++entriesRevision;
                    if (entriesRevision == 0u) entriesRevision = 1u;
                    ++window.evicted;
                }
            }

            void finishDrawnFrame() noexcept
            {
                if (drawnFrame == 0u)
                {
                    return;
                }
                double tris = 0.0;
                double verts = 0.0;
                for (std::size_t level = 0u; level < kLevelCount; ++level)
                {
                    window.drawnTris[level] += frameDrawnTris[level];
                    window.drawnVerts[level] += frameDrawnVerts[level];
                    tris += frameDrawnTris[level];
                    verts += frameDrawnVerts[level];
                }
                for (std::size_t r = 0u; r < kDrawnReasonCount; ++r)
                {
                    window.drawnL0TrisByReason[r] += frameDrawnL0TrisByReason[r];
                }
                window.drawnTrisMax = std::max(window.drawnTrisMax, tris);
                window.drawnVertsMax = std::max(window.drawnVertsMax, verts);
                ++window.drawnFrames;
                frameDrawnTris = {};
                frameDrawnVerts = {};
                frameDrawnL0TrisByReason = {};
                drawnFrame = 0u;
            }

            void logWindow(std::uint32_t frameNum) noexcept
            {
                try
                {
                    const auto perFrame = [](double v, std::uint32_t frames) {
                        return frames ? v / static_cast<double>(frames) : 0.0;
                    };
                    const auto joined = [](const auto& v, double scale) {
                        std::ostringstream os;
                        for (std::size_t i = 0u; i < v.size(); ++i)
                        {
                            os << (i ? "/" : "") << std::llround(v[i] * scale);
                        }
                        return os.str();
                    };
                    const double selFrames = std::max<std::uint32_t>(1u, window.selectionFrames);
                    const double drawFrames = std::max<std::uint32_t>(1u, window.drawnFrames);
                    std::ostringstream os;
                    os << std::fixed << std::setprecision(2);
                    os << "[D3D12GeneratedLod] frame=" << frameNum << " active=" << (active.load() ? 1 : 0)
                       << " frames=" << (frameNum - window.startFrame)
                       << " avatarsAvg=" << perFrame(window.avatars, window.selectionFrames)
                       << " levelAvatarsAvg=" << joined(window.levelAvatars, 1.0 / selFrames)
                       << " chosenTrisAvg=" << std::llround(perFrame(window.chosenTris, window.selectionFrames))
                       << " chosenTrisMax=" << std::llround(window.chosenTrisMax)
                       << " reducibleTrisAvg=" << std::llround(perFrame(window.chosenReducibleTris, window.selectionFrames))
                       << " predictedTrisAvgByStep=" << joined(window.predictedTris, 1.0 / selFrames)
                       << " globalStep=" << static_cast<unsigned>(globalStep.step)
                       << " globalStepMin=" << std::min<std::uint32_t>(window.stepMin, globalStep.step)
                       << " globalStepMax=" << std::max<std::uint32_t>(window.stepMax, globalStep.step)
                       << " stepChanges=" << window.stepChanges
                       << " nearAvatarsAvg=" << perFrame(window.nearAvatars, window.selectionFrames)
                       << " drawnTrisAvgByLevel=" << joined(window.drawnTris, 1.0 / drawFrames)
                       << " drawnVertsAvgByLevel=" << joined(window.drawnVerts, 1.0 / drawFrames)
                       // Level-0 triangles by DrawnReason, without Generated:
                       // chosen0/small/noKey/waiting/failed/noReduction/deferred/classic.
                       << " l0TrisAvgByReason="
                       << joined(std::array<double, kDrawnReasonCount - 1u>{
                                     window.drawnL0TrisByReason[1], window.drawnL0TrisByReason[2],
                                     window.drawnL0TrisByReason[3], window.drawnL0TrisByReason[4],
                                     window.drawnL0TrisByReason[5], window.drawnL0TrisByReason[6],
                                     window.drawnL0TrisByReason[7], window.drawnL0TrisByReason[8]},
                                 1.0 / drawFrames)
                       << " drawnTrisMax=" << std::llround(window.drawnTrisMax)
                       << " drawnVertsMax=" << std::llround(window.drawnVertsMax)
                       << " requests=" << window.requests << " refusedBudget=" << window.refusedBudget
                       << " refusedQueue=" << window.refusedQueue << " completed=" << window.completed
                       << " failed=" << window.failed << " pending=" << pending;
                    std::size_t queueDepth = 0u;
                    {
                        std::lock_guard<std::mutex> lock(queueMutex);
                        queueDepth = queue.size();
                    }
                    const double builds = std::max<std::uint32_t>(1u, window.completed + window.failed);
                    const double buildSec = window.buildMs / 1000.0;
                    os << " queued=" << queueDepth << " snapshotMB=" << window.snapshotBytes / (1024.0 * 1024.0)
                       << " buildMsAvg=" << window.buildMs / builds << " buildMsMax=" << window.buildMsMax
                       << " buildMTrisPerSec="
                       << (buildSec > 0.0 ? window.builtSourceTris / buildSec / 1.0e6 : 0.0);
                    os << " shareByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "")
                           << (window.builtSourceTris > 0.0 ? window.builtLevelTris[level] / window.builtSourceTris : 0.0);
                    }
                    os << " errMmAvgByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "")
                           << (window.errorCount[level] ? window.errorSum[level] / window.errorCount[level] : 0.0);
                    }
                    os << " errMmMaxByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "") << window.errorMax[level];
                    }
                    // Round 28c: builds whose level the area guard turned down, the average area
                    // share of stored levels, and frames a coarser step was refused as not worth it.
                    os << " areaRejectedByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "") << window.areaRejected[level];
                    }
                    os << " minRedRejectedByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "") << window.minRedRejected[level];
                    }
                    os << " sloppyUsedByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "") << window.sloppyUsed[level];
                    }
                    os << " areaShareAvgByLevel=";
                    for (std::size_t level = 1u; level < kLevelCount; ++level)
                    {
                        os << (level > 1u ? "/" : "")
                           << (window.errorCount[level] ? window.areaShareSum[level] / window.errorCount[level] : 0.0);
                    }
                    os << " coarserRefusedFrames=" << window.coarserRefusedFrames;
                    // Round 29: creator LOD changes of generator sources, and calcLOD calls that kept
                    // the near LOD only because the avatar was near 3D within the dwell.
                    // Round 37: sourceLodSwitches drop loaded mesh data; sourceLodFirst is the first
                    // creator LOD of a generator source, set before any of its mesh data came.
                    os << " sourceLodSwitches=" << sourceLodSwitches.exchange(0u)
                       << " sourceLodFirst=" << sourceLodFirst.exchange(0u)
                       << " sourceNearDwellHolds=" << sourceNearDwellHolds.exchange(0u);
                    os << " cacheMB=" << static_cast<double>(cacheBytes) / (1024.0 * 1024.0)
                       << " entries=" << entries.size() << " evicted=" << window.evicted
                       << " switches=" << window.switches << " switchesDeferred=" << window.switchesDeferred
                       << " switchesBudgetDeferred=" << window.switchesBudgetDeferred
                       << " arrivalWaitSlices=" << window.arrivalWaitSlices
                       << " arrivalTimeouts=" << window.arrivalTimeouts << " pinHolds=" << window.pinHolds
                       << " pins=" << pins.size();
                    LL_INFOS("Firedodo") << os.str() << LL_ENDL;
                }
                catch (...)
                {
                }
            }
        };
    } // namespace

    bool generatedLodsRequested() noexcept
    {
        static const int sEnvOverride = []() {
            const char* value = std::getenv("FIREDODO_AVATAR_GENERATED_LODS");
            if (!value || value[0] == '\0')
            {
                return -1;
            }
            const char c0 = value[0];
            if (c0 == '0' || c0 == 'f' || c0 == 'F' || c0 == 'n' || c0 == 'N' ||
                ((c0 == 'o' || c0 == 'O') && (value[1] == 'f' || value[1] == 'F')))
            {
                return 0;
            }
            return 1;
        }();
        if (sEnvOverride >= 0)
        {
            return sEnvOverride == 1;
        }
        // Round 74: Interactive live viewer enables unified 3-zone Generated LOD + adaptive
        // distant impostors by default (!gHeadlessClient); headless W21 fixtures remain OFF
        // unless explicitly opted in. Kill-switch: FIREDODO_AVATAR_GENERATED_LODS=0 or
        // FIREDODO_D3D12_ADAPTIVE_3ZONE_AVATARS=0.
        if (!gHeadlessClient &&
            firedodo_d3d12_hybrid_impostor::adaptive3ZoneAvatarsEnabled())
        {
            return true;
        }
        try
        {
            static LLCachedControl<bool> sSetting(gSavedSettings, "FiredodoAvatarGeneratedLods", false);
            return sSetting();
        }
        catch (...)
        {
            return false;
        }
    }

    bool activeThisFrame() noexcept
    {
        return GeneratedLods::instance().active.load(std::memory_order_relaxed);
    }

    bool sloppyFallbackEnabled() noexcept
    {
        return avatarLodSloppyFallbackEnabled();
    }

    void querySloppyFallbackTelemetry(std::uint64_t& outBuilds, std::uint64_t& outTrisSaved) noexcept
    {
        const GeneratedLods& g = GeneratedLods::instance();
        outBuilds = g.sloppyFallbackBuildsTotal.load(std::memory_order_relaxed);
        outTrisSaved = g.sloppyFallbackTrisSavedTotal.load(std::memory_order_relaxed);
    }

    bool gpuFeedbackEnabled() noexcept
    {
        return genLodGpuFeedbackEnvEnabled();
    }

    void setFrameGpuPressureSignal(bool gpuUnderPressure, bool gpuRecovered) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        g.frameGpuUnderPressure = gpuUnderPressure;
        g.frameGpuRecovered = gpuRecovered;
    }

    void queryGpuFeedbackTelemetry(std::uint64_t& outGpuSteps) noexcept
    {
        outGpuSteps = GeneratedLods::instance().gpuFeedbackStepsTotal.load(std::memory_order_relaxed);
    }

    void beginFrame(std::uint32_t frameNum) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        const bool wasActive = g.active.load(std::memory_order_relaxed);
        const bool nowActive = generatedLodsRequested();
        g.active.store(nowActive, std::memory_order_relaxed);
        if (!nowActive && !g.everActive)
        {
            return;
        }
        if (wasActive && !nowActive)
        {
            g.clearCache();
        }
        if (nowActive && !g.everActive)
        {
            g.everActive = true;
            g.window = Window{};
            g.window.startFrame = frameNum;
            g.lastLogFrame = frameNum;
        }
        g.frame = frameNum;
        g.frameSnapshotBytes = 0u;
        g.finishDrawnFrame();
        g.takeResults(frameNum);
        g.evict(frameNum);
        if (frameNum - g.lastLogFrame >= kTelemetryFrames)
        {
            if (nowActive || wasActive)
            {
                g.logWindow(frameNum);
            }
            g.window = Window{};
            g.window.startFrame = frameNum;
            g.lastLogFrame = frameNum;
        }
    }

    std::uint64_t sliceContentKey(const LLUUID& meshId, const SliceSource& src) noexcept
    {
        if (!src.pos4 || (!src.indices16 && !src.indices32) || src.vCount < 3u || src.iCount < 3u)
        {
            return 0u;
        }
        std::uint64_t h = 0x6A09E667F3BCC909ULL;
        std::uint64_t idWords[2] = {};
        std::memcpy(idWords, meshId.mData, sizeof(idWords));
        h = mix64(h, idWords[0]);
        h = mix64(h, idWords[1]);
        h = mix64(h, (static_cast<std::uint64_t>(src.vCount) << 32u) | src.iCount);
        constexpr std::uint32_t kSamples = 8u;
        for (std::uint32_t s = 0u; s < kSamples; ++s)
        {
            const std::uint32_t v = static_cast<std::uint32_t>(
                (static_cast<std::uint64_t>(src.vCount - 1u) * s) / (kSamples - 1u));
            std::uint32_t bits[3] = {};
            std::memcpy(bits, src.pos4 + static_cast<std::size_t>(v) * 4u, sizeof(bits));
            h = mix64(h, (static_cast<std::uint64_t>(bits[0]) << 32u) | bits[1]);
            h = mix64(h, bits[2]);
            const std::uint32_t i = static_cast<std::uint32_t>(
                (static_cast<std::uint64_t>(src.iCount - 1u) * s) / (kSamples - 1u));
            const std::uint32_t raw = src.indices16 ? static_cast<std::uint32_t>(src.indices16[i]) : src.indices32[i];
            h = mix64(h, static_cast<std::uint64_t>(raw - src.vStart));
        }
        for (std::size_t r = 0u; r < src.hiddenCount; ++r)
        {
            h = mix64(h, (static_cast<std::uint64_t>(src.hidden[r].vStart - src.vStart) << 32u) |
                             static_cast<std::uint32_t>(src.hidden[r].vEnd - src.vStart));
        }
        h = finalize64(h);
        return h != 0u ? h : 1u;
    }

    SliceLookup lookupSlice(std::uint64_t key, std::uint8_t desiredLevel, std::uint32_t sourceTriangles,
                            std::uint32_t frameNum) noexcept
    {
        SliceLookup out;
        if (key == 0u)
        {
            out.levelTriangles = estimatedLevelTriangles(sourceTriangles);
            return out;
        }
        GeneratedLods& g = GeneratedLods::instance();
        GeneratedLods::LookupCacheSlot& slot = g.lookupCache[key & (GeneratedLods::kLookupCacheSlots - 1u)];
        Entry* entryPtr = nullptr;
        if (slot.rev == g.entriesRevision && slot.key == key)
        {
            entryPtr = slot.entry;
        }
        else
        {
            const auto it = g.entries.find(key);
            entryPtr = (it == g.entries.end()) ? nullptr : &it->second;
            slot = GeneratedLods::LookupCacheSlot{key, g.entriesRevision, entryPtr};
        }
        if (!entryPtr)
        {
            out.levelTriangles = estimatedLevelTriangles(sourceTriangles);
            return out;
        }
        Entry& e = *entryPtr;
        e.lastUsedFrame = frameNum;
        out.state = e.state;
        if (e.state == EntryState::Failed)
        {
            out.levelTriangles.fill(static_cast<float>(sourceTriangles));
            return out;
        }
        if (e.state != EntryState::Ready)
        {
            out.levelTriangles = estimatedLevelTriangles(sourceTriangles);
            return out;
        }
        const std::uint8_t clampedDesired =
            std::min<std::uint8_t>(desiredLevel, static_cast<std::uint8_t>(kLevelCount - 1u));
        std::uint8_t resolved = 0u;
        if (e.cachedReady)
        {
            out.levelTriangles = e.cachedLevelTris;
            resolved = e.cachedResolved[clampedDesired];
        }
        else
        {
            for (std::uint8_t level = 0u; level < kLevelCount; ++level)
            {
                const std::uint8_t r = resolveBuiltLevel(e.sameAs, level);
                out.levelTriangles[level] = static_cast<float>(
                    r == 0u ? e.sourceTriangles : e.levels[r].indexCount / 3u);
            }
            resolved = resolveBuiltLevel(e.sameAs, desiredLevel);
        }
        out.view.level = resolved;
        if (resolved != 0u)
        {
            const StoredLevel& s = e.levels[resolved];
            out.view.keptCount = s.keptCount;
            out.view.indexCount = s.indexCount;
            out.view.kept16 = s.kept16.empty() ? nullptr : s.kept16.data();
            out.view.kept32 = s.kept32.empty() ? nullptr : s.kept32.data();
            out.view.indices16 = s.indices16.empty() ? nullptr : s.indices16.data();
            out.view.indices32 = s.indices32.empty() ? nullptr : s.indices32.data();
        }
        return out;
    }

    bool requestSlice(std::uint64_t key, const SliceSource& src, std::uint32_t frameNum) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        if (!g.active.load(std::memory_order_relaxed) || key == 0u || !src.pos4 ||
            (!src.indices16 && !src.indices32) || src.vCount < 3u || src.iCount < 3u)
        {
            return false;
        }
        if (g.entries.find(key) != g.entries.end())
        {
            return false;
        }
        const std::uint64_t bytes = static_cast<std::uint64_t>(src.vCount) * sizeof(float) * 3u * (src.norm4 ? 2u : 1u) +
                                    static_cast<std::uint64_t>(src.iCount) * sizeof(std::uint32_t);
        if (g.frameSnapshotBytes != 0u && g.frameSnapshotBytes + bytes > kSnapshotBytesPerFrame)
        {
            ++g.window.refusedBudget;
            return false;
        }
        {
            std::lock_guard<std::mutex> lock(g.queueMutex);
            if (g.stopping || g.queue.size() >= kMaxQueuedJobs ||
                (g.queuedBytes != 0u && g.queuedBytes + bytes > kMaxQueuedBytes))
            {
                ++g.window.refusedQueue;
                return false;
            }
        }
        try
        {
            auto job = std::make_unique<Job>();
            job->key = key;
            job->vertexCount = src.vCount;
            job->bytes = bytes;
            job->positions.resize(static_cast<std::size_t>(src.vCount) * 3u);
            for (std::uint32_t v = 0u; v < src.vCount; ++v)
            {
                std::memcpy(&job->positions[static_cast<std::size_t>(v) * 3u],
                            src.pos4 + static_cast<std::size_t>(v) * 4u, sizeof(float) * 3u);
            }
            if (src.norm4)
            {
                job->normals.resize(static_cast<std::size_t>(src.vCount) * 3u);
                for (std::uint32_t v = 0u; v < src.vCount; ++v)
                {
                    std::memcpy(&job->normals[static_cast<std::size_t>(v) * 3u],
                                src.norm4 + static_cast<std::size_t>(v) * 4u, sizeof(float) * 3u);
                }
            }
            job->indices.reserve(src.iCount);
            const std::uint32_t triIndexCount = (src.iCount / 3u) * 3u;
            for (std::uint32_t i = 0u; i < triIndexCount; i += 3u)
            {
                std::uint32_t raw[3];
                for (std::uint32_t k = 0u; k < 3u; ++k)
                {
                    raw[k] = src.indices16 ? static_cast<std::uint32_t>(src.indices16[i + k]) : src.indices32[i + k];
                }
                bool keep = true;
                for (std::uint32_t k = 0u; k < 3u && keep; ++k)
                {
                    keep = raw[k] >= src.vStart && raw[k] - src.vStart < src.vCount && !isHidden(src, raw[k]);
                }
                if (keep)
                {
                    job->indices.push_back(raw[0] - src.vStart);
                    job->indices.push_back(raw[1] - src.vStart);
                    job->indices.push_back(raw[2] - src.vStart);
                }
            }
            Entry& entry = g.entries[key];
            ++g.entriesRevision;
            if (g.entriesRevision == 0u) g.entriesRevision = 1u;
            entry = Entry{};
            entry.lastUsedFrame = frameNum;
            g.frameSnapshotBytes += bytes;
            g.window.snapshotBytes += static_cast<double>(bytes);
            ++g.window.requests;
            if (job->indices.size() < 3u)
            {
                entry.state = EntryState::Failed;
                g.cacheBytes += entry.bytes;
                ++g.window.failed;
                return true;
            }
            entry.state = EntryState::Pending;
            ++g.pending;
            g.ensureWorkers();
            {
                std::lock_guard<std::mutex> lock(g.queueMutex);
                g.queuedBytes += bytes;
                g.queue.push_back(std::move(job));
            }
            g.queueCv.notify_one();
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    void noteAvatarSlice(std::uint32_t avatarId, std::uint64_t sliceKey, const LevelTriangles& tris, bool reducible,
                         bool waitingOnGenerator, std::uint32_t frameNum) noexcept
    {
        try
        {
            GeneratedLods& g = GeneratedLods::instance();
            if (avatarId == 0u)
            {
                return;
            }
            if (g.notedFrame != frameNum)
            {
                g.notedSlices.clear();
                g.notedFrame = frameNum;
            }
            if (!g.notedSlices.insert(sliceKey))
            {
                return;
            }
            if (g.notedAvatar == nullptr || g.notedAvatarId != avatarId)
            {
                g.notedAvatar = &g.avatars[avatarId];
                g.notedAvatarId = avatarId;
            }
            AvatarLevels& a = *g.notedAvatar;
            if (a.currentFrame != frameNum)
            {
                if (a.currentFrame != 0u)
                {
                    a.latest = a.current;
                    a.latestReducible = a.currentReducible;
                    a.latestWaiting = a.currentWaiting;
                    a.latestFrame = a.currentFrame;
                }
                a.current = {};
                a.currentReducible = {};
                a.currentWaiting = 0u;
                a.currentFrame = frameNum;
            }
            for (std::size_t level = 0u; level < kLevelCount; ++level)
            {
                a.current[level] += tris[level];
                if (reducible)
                {
                    a.currentReducible[level] += tris[level];
                }
            }
            if (waitingOnGenerator)
            {
                ++a.currentWaiting;
            }
            a.lastSeenFrame = frameNum;
        }
        catch (...)
        {
        }
    }

    void noteDrawnSlice(std::uint64_t sliceKey, std::uint8_t level, std::uint32_t verts, std::uint32_t tris,
                        DrawnReason reason, std::uint32_t frameNum) noexcept
    {
        try
        {
            GeneratedLods& g = GeneratedLods::instance();
            if (g.drawnFrame != frameNum)
            {
                g.finishDrawnFrame();
                g.drawnSlices.clear();
                g.drawnFrame = frameNum;
            }
            if (!g.drawnSlices.insert(sliceKey))
            {
                return;
            }
            const std::size_t l = std::min<std::size_t>(level, kLevelCount - 1u);
            g.frameDrawnTris[l] += tris;
            g.frameDrawnVerts[l] += verts;
            if (l == 0u)
            {
                g.frameDrawnL0TrisByReason[std::min<std::size_t>(static_cast<std::size_t>(reason), kDrawnReasonCount - 1u)] +=
                    tris;
            }
        }
        catch (...)
        {
        }
    }

    bool shouldWaitForGeneratedLevels(std::uint32_t avatarId, std::uint32_t frameNum) noexcept
    {
        try
        {
            GeneratedLods& g = GeneratedLods::instance();
            AvatarLevels& a = g.avatars[avatarId];
            if (a.waitLastFrame == 0u || frameNum - a.waitLastFrame > kArrivalEpisodeGapFrames)
            {
                a.waitStartFrame = frameNum;
                a.waitTimedOut = false;
            }
            a.waitLastFrame = frameNum;
            if (frameNum - a.waitStartFrame >= kMaxArrivalWaitFrames)
            {
                if (!a.waitTimedOut)
                {
                    a.waitTimedOut = true;
                    ++g.window.arrivalTimeouts;
                }
                return false;
            }
            // Before the first complete harvest frame nothing is known yet; the slices are being
            // requested. Afterwards wait only while slices of an avatar drawn below the source wait.
            const bool wait = a.latestFrame == 0u || a.level == kNoLevel || (a.latestWaiting != 0u && a.level != 0u);
            if (wait)
            {
                ++g.window.arrivalWaitSlices;
                a.waitHeldFrame = frameNum;
            }
            return wait;
        }
        catch (...)
        {
            return false;
        }
    }

    bool isAwaitingGeneratedLevels(std::uint32_t avatarId, std::uint32_t frameNum) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        const auto it = g.avatars.find(avatarId);
        return it != g.avatars.end() && it->second.waitHeldFrame == frameNum && frameNum != 0u;
    }

    void pinSliceLevel(std::uint64_t sliceKey, std::uint8_t level, std::uint32_t frameNum) noexcept
    {
        try
        {
            GeneratedLods& g = GeneratedLods::instance();
            auto it = g.pins.find(sliceKey);
            if (it == g.pins.end() || frameNum - it->second.frame > kPinFrames)
            {
                g.pins[sliceKey] = SlicePin{level, frameNum};
            }
            else
            {
                it->second.frame = frameNum;
            }
        }
        catch (...)
        {
        }
    }

    bool pinnedSliceLevel(std::uint64_t sliceKey, std::uint32_t frameNum, std::uint8_t& level) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        const auto it = g.pins.find(sliceKey);
        if (it == g.pins.end() || frameNum - it->second.frame > kPinFrames)
        {
            return false;
        }
        level = it->second.level;
        ++g.window.pinHolds;
        return true;
    }

    void noteLevelSwitch(bool deferred) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        if (deferred)
        {
            ++g.window.switchesDeferred;
        }
        else
        {
            ++g.window.switches;
        }
    }

    bool admitLevelSwitch(std::uint32_t switchVerts, std::uint32_t frameNum) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        if (admitSwitch(g.switchBudget, switchVerts, frameNum))
        {
            return true;
        }
        ++g.window.switchesBudgetDeferred;
        return false;
    }

    std::uint8_t selectAvatarLevel(std::uint32_t avatarId, float pxPerMeter, float viewHeightPx,
                                   std::uint32_t frameNum, bool drawnInMainView,
                                   float avatarDistMeters) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        const auto it = g.avatars.find(avatarId);
        if (it == g.avatars.end())
        {
            return 0u;
        }
        AvatarLevels& a = it->second;
        if (!drawnInMainView)
        {
            return a.level <= kMaxLevel ? a.level : 0u;
        }
        // The prepass runs before this frame's harvest, so the current totals are complete unless
        // they were started this frame.
        const bool currentComplete = a.currentFrame != 0u && a.currentFrame < frameNum;
        const LevelTriangles& tris = currentComplete ? a.current : a.latest;
        const LevelTriangles& reducible = currentComplete ? a.currentReducible : a.latestReducible;
        if (!(tris[0] > 0.0f))
        {
            return a.level <= kMaxLevel ? a.level : 0u;
        }
        const bool nearAvatar = isNearAvatar(pxPerMeter, viewHeightPx);
        const std::uint8_t prevLevel = a.level;
        a.level = selectLevel(tris, pxPerMeter, screenErrorLimitPx(g.globalStep.step, pxPerMeter, viewHeightPx),
                              a.level);
        a.level = applyNearAvatarAndAlphaLodGuard(a.level, avatarDistMeters, false, prevLevel, tris[0]);
        // What every global step would cost: the reducible triangles at the level the avatar
        // settles at for that step's limit.
        for (std::uint8_t step = 0u; step < kGlobalStepCount; ++step)
        {
            const std::uint8_t rawSettled =
                settledLevel(tris, pxPerMeter, screenErrorLimitPx(step, pxPerMeter, viewHeightPx));
            const std::uint8_t settled =
                applyNearAvatarAndAlphaLodGuard(rawSettled, avatarDistMeters, false, kNoLevel, tris[0]);
            g.framePredictedTris[step] += reducible[settled];
        }
        ++g.frameSelectedAvatars;
        if (nearAvatar)
        {
            ++g.frameNearAvatars;
        }
        ++g.frameLevelAvatars[a.level];
        g.frameChosenTris += tris[a.level];
        g.frameChosenReducibleTris += reducible[a.level];
        return a.level;
    }

    float queryAvatarDrawnRatio(std::uint32_t avatarId) noexcept
    {
        if (!activeThisFrame() || avatarId == 0u)
        {
            return 1.0f;
        }
        const GeneratedLods& g = GeneratedLods::instance();
        const auto it = g.avatars.find(avatarId);
        if (it == g.avatars.end())
        {
            return 1.0f;
        }
        const AvatarLevels& a = it->second;
        if (a.level == 0u || a.level > kMaxLevel)
        {
            return 1.0f;
        }
        const LevelTriangles& tris = (a.currentFrame != 0u && a.current[0] > 0.0f) ? a.current : a.latest;
        if (tris[0] > 0.0f && tris[a.level] > 0.0f)
        {
            return std::clamp(tris[a.level] / tris[0], 0.05f, 1.0f);
        }
        return std::clamp(kLevelTriangleShare[a.level], 0.05f, 1.0f);
    }

    void endAvatarSelection(std::uint32_t frameNum) noexcept
    {
        GeneratedLods& g = GeneratedLods::instance();
        const std::uint8_t previousStep = g.globalStep.step;
        bool gpuDriven = false;
        if (!gpuFeedbackEnabled() || (!g.frameGpuUnderPressure && g.frameGpuRecovered))
        {
            g.globalStep = nextGlobalStep(g.globalStep, g.framePredictedTris);
        }
        else
        {
            g.globalStep = nextGlobalStepWithGpuPressure(
                g.globalStep,
                g.framePredictedTris,
                g.frameGpuUnderPressure,
                g.frameGpuRecovered,
                true,
                &gpuDriven);
        }
        g.frameGpuUnderPressure = false;
        g.frameGpuRecovered = true;
        if (g.globalStep.coarserRefused)
        {
            ++g.window.coarserRefusedFrames;
        }
        if (g.globalStep.step != previousStep)
        {
            ++g.window.stepChanges;
            if (gpuDriven && g.globalStep.step > previousStep)
            {
                g.gpuFeedbackStepsTotal.fetch_add(1u, std::memory_order_relaxed);
            }
            try
            {
                LL_INFOS("Firedodo") << "[D3D12GeneratedLodStep] frame=" << frameNum << " from="
                                     << static_cast<unsigned>(previousStep)
                                     << " to=" << static_cast<unsigned>(g.globalStep.step)
                                     << " gpuDriven=" << (gpuDriven ? 1 : 0)
                                     << " predictedTris=" << std::llround(g.framePredictedTris[0]) << "/"
                                     << std::llround(g.framePredictedTris[1]) << "/"
                                     << std::llround(g.framePredictedTris[2]) << LL_ENDL;
            }
            catch (...)
            {
            }
        }
        ++g.window.selectionFrames;
        g.window.avatars += g.frameSelectedAvatars;
        g.window.nearAvatars += g.frameNearAvatars;
        for (std::size_t level = 0u; level < kLevelCount; ++level)
        {
            g.window.levelAvatars[level] += g.frameLevelAvatars[level];
        }
        for (std::size_t step = 0u; step < kGlobalStepCount; ++step)
        {
            g.window.predictedTris[step] += g.framePredictedTris[step];
        }
        g.window.chosenTris += g.frameChosenTris;
        g.window.chosenTrisMax = std::max(g.window.chosenTrisMax, g.frameChosenTris);
        g.window.chosenReducibleTris += g.frameChosenReducibleTris;
        g.window.stepMin = std::min<std::uint32_t>(g.window.stepMin, g.globalStep.step);
        g.window.stepMax = std::max<std::uint32_t>(g.window.stepMax, g.globalStep.step);
        g.frameSelectedAvatars = 0u;
        g.frameNearAvatars = 0u;
        g.frameLevelAvatars = {};
        g.frameChosenTris = 0.0;
        g.frameChosenReducibleTris = 0.0;
        g.framePredictedTris = {};
        if ((frameNum % kTelemetryFrames) == 0u)
        {
            for (auto it = g.pins.begin(); it != g.pins.end();)
            {
                if (frameNum - it->second.frame > kPinFrames)
                {
                    it = g.pins.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            g.notedAvatar = nullptr;
            g.notedAvatarId = 0u;
            for (auto it = g.avatars.begin(); it != g.avatars.end();)
            {
                if (frameNum - it->second.lastSeenFrame > kAvatarForgetFrames)
                {
                    it = g.avatars.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }
    }

    std::int32_t sourceLodForRiggedAttachment(const LLUUID& meshId, std::uint32_t framesSinceNear3D) noexcept
    {
        if (meshId.isNull())
        {
            return 3;
        }
        if (nearForSourceLod(framesSinceNear3D))
        {
            if (framesSinceNear3D > 1u)
            {
                GeneratedLods::instance().sourceNearDwellHolds.fetch_add(1u, std::memory_order_relaxed);
            }
            return 3;
        }
        try
        {
            GeneratedLods& g = GeneratedLods::instance();
            std::array<float, 2> tris{};
            bool known = false;
            {
                std::lock_guard<std::mutex> lock(g.headerMutex);
                const auto it = g.headerTris.find(meshId);
                if (it != g.headerTris.end())
                {
                    tris = it->second;
                    known = true;
                }
            }
            if (!known)
            {
                LLMeshCostData data;
                if (!gMeshRepo.getCostData(meshId, data) || data.getSizeTotal() <= 0)
                {
                    return 3;
                }
                tris = {data.getEstTrisByLOD(2), data.getEstTrisByLOD(3)};
                std::lock_guard<std::mutex> lock(g.headerMutex);
                if (g.headerTris.size() >= kMaxHeaderCacheEntries)
                {
                    g.headerTris.clear();
                }
                g.headerTris.emplace(meshId, tris);
            }
            return sourceLodForGeneratedLevels(false, true, tris[0], tris[1]);
        }
        catch (...)
        {
            return 3;
        }
    }

    void noteSourceLodSwitch() noexcept
    {
        GeneratedLods::instance().sourceLodSwitches.fetch_add(1u, std::memory_order_relaxed);
    }

    void noteSourceLodFirst() noexcept
    {
        GeneratedLods::instance().sourceLodFirst.fetch_add(1u, std::memory_order_relaxed);
    }

    void shutdownGeneratedLods() noexcept
    {
        GeneratedLods::instance().shutdown();
    }
} // namespace firedodo_d3d12_avatar_generated_lod
