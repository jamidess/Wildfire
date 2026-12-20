// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Opt-in render-thread CPU telemetry. Never waits for GPU completion.
#pragma once
#include "../llrender/llrendertargettelemetry.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <vector>

namespace firedodo_perf
{
using Clock = std::chrono::steady_clock;
inline double milliseconds(Clock::duration duration)
{ return std::chrono::duration<double, std::milli>(duration).count(); }
struct Samples
{
    double sum=0, maximum=0;
    unsigned count=0;
    void add(double ms) { sum+=ms; maximum=std::max(maximum,ms); ++count; }
    double mean() const { return count ? sum/count : 0; }
};
enum class HandoffStage : unsigned
{
    Selection, EntryPoints, ErrorDrain, TimerBegin, TimerEnd,
    WaitStatus, ReleaseEnqueue, ReleaseStatus, Count
};
enum class FenceState : unsigned { Pending, Ready, Unknown };
inline FenceState fenceState(bool present, std::uint64_t completed, std::uint64_t target)
{
    if (!present || completed == (std::numeric_limits<std::uint64_t>::max)()) return FenceState::Unknown;
    return completed >= target ? FenceState::Ready : FenceState::Pending;
}
using FenceSnapshot = std::array<FenceState, 3>; // producer GL release, D3D completion, D3D ready
enum class RasterJobKind : unsigned { Single, PairFirst, PairSecond, Count };
inline RasterJobKind rasterJobKind(unsigned count, unsigned index)
{ return count == 2 ? (index == 0 ? RasterJobKind::PairFirst : RasterJobKind::PairSecond) : RasterJobKind::Single; }
struct BusyRasterObservation
{
    unsigned count=0;
    std::array<unsigned,3> releaseStates{}; // Pending, Ready, Unknown
    Samples enqueueAge;
    std::uint64_t lastDraw=0, lastCompletion=0;
};
struct AcquireContext
{
    unsigned frame=0, ordinal=0, slot=0, semaphoreSlot=0;
    RasterJobKind job=RasterJobKind::Single;
    std::uint64_t draw=0;
};
struct AcquireEvent
{
    AcquireContext context;
    double startMs=0, setMs=0, waitMs=0;
};
struct State
{
    struct ProbeOcclusion
    {
        Samples cpu;
        unsigned visited=0, inside=0, profileSkipped=0, ready=0, pending=0, issued=0;
    };
    // Separate manager invocations, including repeated hero calls. CPU totals
    // include traversal and draws, not just query retrieval. No per-probe clocks.
    std::array<ProbeOcclusion,2> probeOcclusion{}; // reflection, hero
    bool enabled=false, replacement=false, batch=false, preSubmitProbe=false, releaseFlushProbe=false;
    bool glTimestamps=true;
    bool batchSpellcheck=false;
    bool collectGLTimestamps() const { return enabled && glTimestamps; }
    bool pairBatch=false;
    bool pairPresentation=false;
    bool pairAcquire=false;
    bool pairReturn=false;
    bool pairCombinedInterop=false;
    unsigned commonReturnPairs=0, commonReturnPartial=0, commonReturnFailures=0;
    Samples commonReturnCPU;
    bool boundedComposite=false;
    unsigned boundedComposites=0, fullComposites=0;
    std::uint64_t compositePixels=0, compositeFullPixels=0;
    unsigned pairAcquires=0, pairAcquireReuses=0, pairAcquireReturns=0, pairAcquireFailures=0;
    Samples pairReusePrecheck;
    bool skipReplacementHybrid=false;
    unsigned hybridDispatches=0, hybridSkips=0;
    unsigned pairPresentationAttempts=0, pairPresentationCompleted=0, pairPresentationPartial=0;
    unsigned presentationCommittedFailures=0;
    bool pairSplitReady=false;
    bool releasedOnly=false;
    unsigned diagnosticReleaseSkips=0;
    bool strictErrorBoundary=false;
    unsigned pairSubmissions=0, pairHits=0, pairCancellations=0;
    Samples releaseFlushCPU;
    // Disjoint call scopes, both nested inside release-inclusive/resolve.
    Samples releaseSetValueCPU, releaseSignalCPU;
    // Actual acquire calls only; no samples for reused/already-waited outputs.
    Samples acquireSetValueCPU, acquireWaitCPU;
    // All-call buckets plus the eight slowest setters, not an unbiased trace.
    std::array<std::array<Samples,3>,3> acquireBySlotJob{};
    std::array<Samples,2> acquireByOrdinal{}; // no earlier presentation / later
    std::array<AcquireEvent,8> slowAcquires{};
    unsigned slowAcquireCount=0;
    void recordAcquire(const AcquireContext& context, double start, double set, double wait)
    {
        const unsigned job=static_cast<unsigned>(context.job);
        if (!enabled || context.slot>=3 || context.semaphoreSlot>=3 || job>=3) return;
        acquireBySlotJob[context.slot][job].add(set);
        acquireByOrdinal[context.ordinal ? 1 : 0].add(set);
        unsigned index=slowAcquireCount;
        if (index<slowAcquires.size()) ++slowAcquireCount;
        else
        {
            index=0;
            for(unsigned i=1;i<slowAcquires.size();++i)
                if(slowAcquires[i].setMs<slowAcquires[index].setMs) index=i;
            if(set<=slowAcquires[index].setMs) return;
        }
        slowAcquires[index]={context,start,set,wait};
    }
    Samples preSubmitDrain;
    unsigned preSubmitErrors=0;
    int width=0,height=0;
    Clock::time_point previous{}, started{};
    std::vector<double> frames;
    Samples update, submit, waitEnqueue, replacementCPU, validationCPU, prepareCPU, resolveCPU;
    Samples validationGL, validationSignature;
    // CPU wall time only. WaitStatus is nested in waitEnqueue;
    // ReleaseStatus is nested in ReleaseEnqueue, both inside resolveCPU.
    std::array<Samples, static_cast<unsigned>(HandoffStage::Count)> handoffCPU{};
    unsigned interopEntryHits=0, interopEntryLoads=0, interopEntryFailures=0;
    std::array<Samples, 4> queueCPU{}; // Wait, ExecuteCommandLists, completion Signal, interop Signal
    // Disjoint CPU recording intervals, nested inside submit; not GPU timings.
    // Reset, target/setup, constants/draw, raster-end/copy, hybrid, close.
    std::array<Samples, 6> rasterRecordCPU{};
    Samples fenceProbeCPU;
    // Each fence: before*3+after in Pending/Ready/Unknown order. Samples are
    // the intervening error-drain CPU duration, NOT GPU fence wait duration.
    std::array<std::array<Samples, 9>, 3> drainFenceTransitions{};
    Samples& handoff(HandoffStage stage) { return handoffCPU[static_cast<unsigned>(stage)]; }
    Samples validationLookup, validationViewport, validationSetup, validationOwner;
    Samples viewportQuery, viewportCached, viewportCheck;
    unsigned viewportKnownCaptures=0;
    Samples samplerReadCPU, samplerCachedCPU, transformValidationCPU;
    unsigned samplerCacheHits=0, samplerCacheLoads=0, samplerCacheFailures=0;
    unsigned samplerCacheMisses=0;
    // Overlapping key differences, ordered as FiredodoAlphaSamplerCache::Miss.
    std::array<unsigned, 9> samplerMissReasons{};
    std::array<unsigned, 2> samplerMissShaders{};
    unsigned samplerReloadSame=0, samplerReloadChanged=0;
    void recordSamplerMiss(unsigned reasons, unsigned shader)
    {
        if (!enabled || !reasons) return;
        ++samplerCacheMisses;
        for (unsigned i=0; i<samplerMissReasons.size(); ++i)
            if (reasons & (1u << i)) ++samplerMissReasons[i];
        if (shader < samplerMissShaders.size()) ++samplerMissShaders[shader];
    }
    Samples d3dRasterGPU, d3dResolveGPU, glWaitResolveGPU;
    std::uint64_t epoch=0;
    unsigned attempts=0, presented=0, frameDraws=0, framesWithReplacement=0;
    // Exactly one outcome per admitted attempt, including duplicate suppression.
    std::array<unsigned, 8> outcomes{};
    unsigned busySubmissions=0, busyFenceSlots=0, busySampleSlots=0, failedSubmissions=0;
    unsigned busyGLDependencySlots=0;
    unsigned pairAdmissionAccepted=0, pairAdmissionRejected=0;
    // Failed plans only: first rejecting check per visited slot, in order
    // lease / producer / sample / consumer-return. No extra fence queries.
    std::array<unsigned,4> pairAdmissionBlocked{};
    std::array<unsigned,2> pairAdmissionAvailable{};
    void recordPairAdmission(bool accepted, const std::array<unsigned,4>& blocked, unsigned available)
    {
        if (!enabled) return;
        if (accepted) { ++pairAdmissionAccepted; return; }
        ++pairAdmissionRejected;
        for (unsigned i=0;i<blocked.size();++i) pairAdmissionBlocked[i]+=blocked[i];
        if (available<pairAdmissionAvailable.size()) ++pairAdmissionAvailable[available];
    }
    // Only observations at failed single-slot admission; not unique jobs or
    // measured GPU wait durations. Fixed [physical slot][producer job kind].
    std::array<std::array<BusyRasterObservation,3>,3> busyRasterJobs{};
    void recordBusyRaster(unsigned slot, RasterJobKind kind, FenceState release,
        double ageMs, std::uint64_t draw, std::uint64_t completion)
    {
        const unsigned job=static_cast<unsigned>(kind), state=static_cast<unsigned>(release);
        if (!enabled || slot>=busyRasterJobs.size() || job>=3 || state>=3) return;
        auto& observation=busyRasterJobs[slot][job];
        ++observation.count; ++observation.releaseStates[state];
        if (ageMs>=0) observation.enqueueAge.add(ageMs);
        observation.lastDraw=draw; observation.lastCompletion=completion;
    }
    // Disjoint selection decisions: first released, alternate released,
    // eligible but release pending, no eligible slot. Not GPU wait durations.
    std::array<unsigned, 5> rasterSelections{};
    void recordRasterSelection(unsigned choice)
    {
        if (enabled && choice < rasterSelections.size()) ++rasterSelections[choice];
    }
    void clearWindow()
    {
        llrt_telemetry::state().clear();
        probeOcclusion={};
        pairAcquires=pairAcquireReuses=pairAcquireReturns=pairAcquireFailures=0;
        pairReusePrecheck={};
        commonReturnPairs=commonReturnPartial=commonReturnFailures=0; commonReturnCPU={};
        boundedComposites=fullComposites=0;
        compositePixels=compositeFullPixels=0;
        frames.clear(); update={}; submit={}; waitEnqueue={}; replacementCPU={};
        validationCPU={}; prepareCPU={}; resolveCPU={};
        validationGL={}; validationSignature={};
        handoffCPU={};
        preSubmitDrain={}; preSubmitErrors=0;
        releaseFlushCPU={};
        releaseSetValueCPU={}; releaseSignalCPU={};
        acquireSetValueCPU={}; acquireWaitCPU={};
        acquireBySlotJob={}; acquireByOrdinal={}; slowAcquires={}; slowAcquireCount=0;
        pairSubmissions=pairHits=pairCancellations=0;
        pairPresentationAttempts=pairPresentationCompleted=pairPresentationPartial=0;
        hybridDispatches=hybridSkips=0;
        presentationCommittedFailures=0;
        interopEntryHits=interopEntryLoads=interopEntryFailures=0;
        queueCPU={}; fenceProbeCPU={}; drainFenceTransitions={};
        rasterRecordCPU={};
        validationLookup={}; validationViewport={}; validationSetup={}; validationOwner={};
        viewportQuery={}; viewportCached={}; viewportCheck={};
        viewportKnownCaptures=0;
        samplerReadCPU={}; samplerCachedCPU={}; transformValidationCPU={};
        samplerCacheHits=samplerCacheLoads=samplerCacheFailures=0;
        samplerCacheMisses=samplerReloadSame=samplerReloadChanged=0;
        samplerMissReasons={}; samplerMissShaders={};
        d3dRasterGPU={}; d3dResolveGPU={}; glWaitResolveGPU={}; ++epoch;
        attempts=presented=frameDraws=framesWithReplacement=0;
        outcomes={};
        busySubmissions=busyFenceSlots=busySampleSlots=failedSubmissions=0;
        busyGLDependencySlots=0;
        pairAdmissionAccepted=pairAdmissionRejected=0;
        pairAdmissionBlocked={}; pairAdmissionAvailable={};
        diagnosticReleaseSkips=0;
        busyRasterJobs={};
        rasterSelections={};
    }
};
inline State& state() { static State value; return value; }
enum class Outcome : unsigned { Lookup, Viewport, Shader, Asset, Prepare, Presentation, Duplicate, Presented };
class Attempt
{
    State* target;
    std::uint64_t epoch;
    Outcome outcome=Outcome::Lookup;
public:
    explicit Attempt(bool eligible=true) : target(state().enabled && eligible ? &state() : nullptr), epoch(state().epoch)
    { if (target) ++target->attempts; }
    Attempt(const Attempt&) = delete;
    Attempt& operator=(const Attempt&) = delete;
    void stage(Outcome value) { outcome=value; }
    ~Attempt()
    {
        if (target && target->epoch == epoch) ++target->outcomes[static_cast<unsigned>(outcome)];
    }
};
class Scope
{
    Samples* target;
    Clock::time_point start;
public:
    explicit Scope(Samples& samples, bool eligible=true) : target(state().enabled && eligible ? &samples : nullptr),
        start(target ? Clock::now() : Clock::time_point{}) {}
    void finish() { if(target) { target->add(milliseconds(Clock::now()-start)); target=nullptr; } }
    ~Scope() { finish(); }
};
template<typename Flush>
void measureReleaseFlush(Flush flush)
{
    auto& perf=state();
    if (!perf.enabled || !perf.releaseFlushProbe) return;
    Scope timer(perf.releaseFlushCPU);
    flush();
}
// These operations are required even when telemetry is disabled. No GL calls,
// error checks, flushes or completion waits are added by this wrapper.
template<typename SetValue, typename Signal>
void measureReleaseSignal(SetValue setValue, Signal signal)
{
    auto& perf=state();
    { Scope timer(perf.releaseSetValueCPU); setValue(); }
    { Scope timer(perf.releaseSignalCPU); signal(); }
}
template<typename SetValue, typename Wait>
void measureAcquireWait(SetValue setValue, Wait wait, const AcquireContext* context=nullptr)
{
    auto& perf=state();
    if (!perf.enabled) { setValue(); wait(); return; }
    const auto start=Clock::now(); setValue(); const auto setEnd=Clock::now();
    const double setMs=milliseconds(setEnd-start);
    perf.acquireSetValueCPU.add(setMs);
    const auto waitStart=Clock::now(); wait(); const auto waitEnd=Clock::now();
    const double waitMs=milliseconds(waitEnd-waitStart);
    perf.acquireWaitCPU.add(waitMs);
    if(context) perf.recordAcquire(*context,milliseconds(start.time_since_epoch()),setMs,waitMs);
}
template<typename Drain>
void measurePreSubmitDrain(Drain drain)
{
    auto& perf=state();
    if (!perf.enabled || !perf.preSubmitProbe) return;
    Scope timer(perf.preSubmitDrain);
    perf.preSubmitErrors += drain();
}
template<typename Read, typename Drain>
void measureFenceDrain(Read read, Drain drain)
{
    auto& perf=state();
    if (!perf.enabled) { drain(); return; } // no fence reads or clock reads
    auto start=Clock::now();
    const FenceSnapshot before=read();
    perf.fenceProbeCPU.add(milliseconds(Clock::now()-start));
    start=Clock::now();
    drain();
    const double elapsed=milliseconds(Clock::now()-start);
    perf.handoff(HandoffStage::ErrorDrain).add(elapsed);
    start=Clock::now();
    const FenceSnapshot after=read();
    perf.fenceProbeCPU.add(milliseconds(Clock::now()-start));
    for (unsigned i=0; i<before.size(); ++i)
        perf.drainFenceTransitions[i][static_cast<unsigned>(before[i])*3+static_cast<unsigned>(after[i])].add(elapsed);
}
}
