// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_regression.h"

namespace firedodo_native
{
inline constexpr unsigned nativeRegressionRetryMaxAttempts=2;
inline constexpr std::uint64_t nativeRegressionRetryMaxFrames=1200;
inline constexpr std::uint64_t nativeRegressionRetryMaxMilliseconds=240000;

inline bool nativeRegressionRetryWithinBudget(std::uint64_t initialFrame,std::uint64_t initialTime,
    std::uint64_t currentFrame,std::uint64_t currentTime) noexcept
{
    constexpr auto maximum=(std::numeric_limits<std::uint64_t>::max)();
    return initialFrame && initialFrame!=maximum && initialTime && initialTime!=maximum &&
        currentFrame && currentFrame!=maximum && currentTime && currentTime!=maximum &&
        currentFrame>=initialFrame && currentTime>=initialTime &&
        currentFrame-initialFrame<nativeRegressionRetryMaxFrames &&
        currentTime-initialTime<nativeRegressionRetryMaxMilliseconds;
}

namespace native_regression_retry_detail
{
template<std::size_t N> inline bool diagnostic(const std::array<char,128>& actual,const char (&expected)[N]) noexcept
{
    static_assert(N<=128,"bounded exact retry diagnostic");
    for(std::size_t at=0;at<N;++at) if(actual[at]!=expected[at]) return false;
    for(std::size_t at=N;at<actual.size();++at) if(actual[at]) return false;
    return true;
}
inline bool clean(const NativeRegressionEvent& event) noexcept
{
    return !event.glAtlasUploads && !event.glDepthUploads && !event.sceneImageImports &&
        !event.atlasProducerWaits && !event.hybridBackground && !event.directAvatarDraws;
}
inline bool empty(const NativeRegressionEvent& event) noexcept
{
    return event.token.run==0 && event.token.caseNumber==0 && event.stage==NativeRegressionStage::Source &&
        !event.avatarCookie && event.identity==NativeRegressionIdentity{} && !event.sourceFrame && !event.mainFrame &&
        event.metadata==NativeRegressionMetadata{} && !event.complete && !event.nativeDepthReady &&
        !event.physical && !event.owned && !event.missing && !event.unsupported && !event.impostorDraws && !event.depthDraws &&
        !event.excludedRoots && !event.excludedDraws && !event.excludedFaces &&
        event.excludedRootFaces==std::array<std::size_t,2>{} && event.excludedRootDraws==std::array<std::size_t,2>{} &&
        !event.exclusionComplete && clean(event) && diagnostic(event.diagnostic,"");
}
inline bool sameCase(const NativeRegressionCaseSnapshot& observed,const NativeRegressionCaseSnapshot& replayed) noexcept
{
    return observed.kind==replayed.kind && observed.token==replayed.token && observed.result==replayed.result &&
        observed.visual==replayed.visual && observed.nextStage==replayed.nextStage &&
        observed.commandFrame==replayed.commandFrame && observed.sourceFrame==replayed.sourceFrame &&
        observed.mainFrame==replayed.mainFrame && observed.identity==replayed.identity && observed.metadata==replayed.metadata &&
        observed.commandsIssued==replayed.commandsIssued && observed.observedStages==replayed.observedStages &&
        observed.hasRejectedEvent==replayed.hasRejectedEvent;
}
}

// Eligibility authorizes only a fresh whole-suite attempt. It neither accepts
// the rejected event nor modifies a snapshot, source identity, camera guard or
// comparison bound. The caller must preserve the failed report, retire/cancel
// owners, retain original avatar/environment/camera/root expectations and use a
// new run/report directory. inheritStoppedRetryHistory transfers only monotonic
// run/frame/time and generation history into a fresh Idle suite, never snapshots
// or accepted/rejected evidence; the prior failed report remains immutable.
// An origin/anchor mismatch is an observation, not proof that animation caused it.
// attempt is the one-based current attempt; at most two attempts share this
// original-start budget. No allocation, renderer, settings or wire change occurs.
inline bool nativeRegressionRetryEligible(const NativeRegressionSnapshot& snapshot,bool planarSourcePassed,
    bool reportFailed,unsigned attempt,std::uint64_t initialFrame,std::uint64_t initialTime,
    std::uint64_t currentFrame,std::uint64_t currentTime) noexcept
{
    namespace detail=native_regression_retry_detail;
    if(reportFailed || !planarSourcePassed || attempt!=1 || attempt>=nativeRegressionRetryMaxAttempts ||
       !nativeRegressionRetryWithinBudget(initialFrame,initialTime,currentFrame,currentTime) ||
       snapshot.result!=NativeRegressionResult::Failed || snapshot.activeCase!=1 || !snapshot.expected.valid() ||
       snapshot.visual!=NativeRegressionVisualStatus::NotEvaluated ||
       !detail::diagnostic(snapshot.diagnostic,"regression-stage-incomplete")) return false;
    const auto& planar=snapshot.cases[0]; const auto& depth=snapshot.cases[1];
    if(planar.kind!=NativeRegressionCase::SelfPlanar || depth.kind!=NativeRegressionCase::SelfDepth ||
       planar.result!=NativeRegressionResult::Success || depth.result!=NativeRegressionResult::Failed ||
       planar.commandsIssued!=1 || depth.commandsIssued!=1 || planar.observedStages!=4 || depth.observedStages!=2 ||
       planar.hasRejectedEvent || !depth.hasRejectedEvent ||
       planar.token!=NativeRegressionToken{snapshot.run,1} || depth.token!=NativeRegressionToken{snapshot.run,2} ||
       planar.commandFrame<initialFrame || depth.mainFrame>currentFrame ||
       !detail::diagnostic(planar.diagnostic,"") || !detail::diagnostic(planar.rejectionReason,"") ||
       !detail::empty(planar.rejectedEvent) || !detail::diagnostic(depth.diagnostic,"regression-stage-incomplete") ||
       !detail::diagnostic(depth.rejectionReason,"regression-stage-incomplete") ||
       !detail::empty(depth.evidence[2]) || !detail::empty(depth.evidence[3])) return false;
    const auto& rejected=depth.rejectedEvent;
    if(rejected.token!=depth.token || rejected.stage!=NativeRegressionStage::Main || rejected.complete ||
       rejected.nativeDepthReady || rejected.physical!=1 || rejected.owned || rejected.missing || rejected.unsupported!=1 ||
       rejected.impostorDraws || rejected.depthDraws || !detail::clean(rejected) ||
       rejected.excludedRoots || rejected.excludedDraws || rejected.excludedFaces || rejected.exclusionComplete ||
       rejected.excludedRootFaces!=std::array<std::size_t,2>{} || rejected.excludedRootDraws!=std::array<std::size_t,2>{} ||
       rejected.identity!=depth.identity || rejected.metadata!=depth.metadata ||
       rejected.sourceFrame!=depth.sourceFrame || rejected.mainFrame!=depth.mainFrame ||
       rejected.avatarCookie!=snapshot.expected.avatarCookie ||
       !detail::diagnostic(rejected.diagnostic,"impostor-depth-coordinate-origin-or-anchor-changed")) return false;
    // Replay accepted evidence through the unchanged state machine, rather
    // than inventing weaker duplicate census/metadata/exclusion predicates.
    NativeRegressionSuite replay;
    if(!replay.arm(snapshot.run,planar.commandFrame,1,snapshot.expected)) return false;
    NativeRegressionCommand command;
    if(!replay.poll(planar.commandFrame,1,command) || command.token!=planar.token) return false;
    std::uint64_t clock=2;
    for(std::size_t at=0;at<4;++at) {
        const auto& event=planar.evidence[at];
        if(!detail::clean(event) || !detail::diagnostic(event.diagnostic,"")) return false;
        if(at==0) { (void)replay.poll(planar.sourceFrame,clock++,command); }
        else if(at==1) { (void)replay.poll(planar.mainFrame,clock++,command); }
        if(!replay.observe(event)) return false;
    }
    if(!replay.poll(depth.commandFrame,clock++,command) || command.token!=depth.token) return false;
    for(std::size_t at=0;at<2;++at) {
        const auto& event=depth.evidence[at];
        if(!detail::clean(event) || !detail::diagnostic(event.diagnostic,"")) return false;
        (void)replay.poll(at?depth.mainFrame:depth.sourceFrame,clock++,command);
        if(!replay.observe(event)) return false;
    }
    if(replay.observe(rejected) || replay.active()) return false;
    const auto verified=replay.snapshot();
    return verified.result==NativeRegressionResult::Failed && verified.activeCase==1 &&
        detail::sameCase(planar,verified.cases[0]) && detail::sameCase(depth,verified.cases[1]) &&
        detail::diagnostic(verified.diagnostic,"regression-stage-incomplete");
}
}
