// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
enum class NativeRegressionCase { SelfPlanar, SelfDepth };
enum class NativeRegressionStage { Source, Ready, Main, Final };
enum class NativeRegressionResult { Pending, Success, Failed, Blocked };
enum class NativeRegressionVisualStatus { NotEvaluated };

struct NativeRegressionToken
{
    std::uint64_t run=0,caseNumber=0;
    bool valid() const noexcept { return run && caseNumber && caseNumber<=2; }
    bool operator==(const NativeRegressionToken& b) const noexcept { return run==b.run && caseNumber==b.caseNumber; }
    bool operator!=(const NativeRegressionToken& b) const noexcept { return !(*this==b); }
};
struct NativeRegressionIdentity
{
    std::uint64_t avatar=0,resource=0,generation=0,backend=0;
    bool valid() const noexcept {
        const auto valid=[](std::uint64_t value) { return value && value!=(std::numeric_limits<std::uint64_t>::max)(); };
        return valid(avatar) && valid(resource) && valid(generation) && valid(backend);
    }
    bool operator==(const NativeRegressionIdentity& b) const noexcept {
        return avatar==b.avatar && resource==b.resource && generation==b.generation && backend==b.backend;
    }
    bool operator!=(const NativeRegressionIdentity& b) const noexcept { return !(*this==b); }
};
struct NativeRegressionGeometry
{
    std::size_t draws=0,vertices=0,indices=0;
    std::size_t meshDraws=0,meshVertices=0,meshIndices=0;
    bool operator==(const NativeRegressionGeometry& b) const noexcept {
        return draws==b.draws && vertices==b.vertices && indices==b.indices && meshDraws==b.meshDraws &&
            meshVertices==b.meshVertices && meshIndices==b.meshIndices;
    }
    bool operator!=(const NativeRegressionGeometry& b) const noexcept { return !(*this==b); }
};
struct NativeRegressionMetadata
{
    std::size_t rootCount=0,meshRoots=0;
    std::array<std::size_t,2> rootFaces{};
    NativeRegressionGeometry geometry;
    std::size_t faceCount() const noexcept { return rootFaces[0]+rootFaces[1]; }
    bool validRoots() const noexcept {
        if(rootCount>rootFaces.size() || meshRoots>rootCount) return false;
        for(std::size_t at=0;at<rootFaces.size();++at)
            if(at<rootCount ? (!rootFaces[at] || rootFaces[at]>8) : rootFaces[at]!=0) return false;
        return true;
    }
    bool valid() const noexcept {
        if(!validRoots()) return false;
        const auto& g=geometry;
        if(!rootCount) return g==NativeRegressionGeometry{};
        if(g.draws<rootCount || g.draws>8 || g.vertices<3*g.draws || g.vertices>1024*1024 ||
           g.indices<3*g.draws || g.indices>3*1024*1024 || g.indices%3 ||
           g.meshDraws>g.draws || g.meshVertices>g.vertices || g.meshIndices>g.indices) return false;
        if(!meshRoots) return !g.meshDraws && !g.meshVertices && !g.meshIndices;
        return g.meshDraws>=meshRoots && g.meshVertices>=3*g.meshDraws &&
            g.meshIndices>=3*g.meshDraws && g.meshIndices%3==0;
    }
    bool operator==(const NativeRegressionMetadata& b) const noexcept {
        return rootCount==b.rootCount && meshRoots==b.meshRoots && rootFaces==b.rootFaces && geometry==b.geometry;
    }
    bool operator!=(const NativeRegressionMetadata& b) const noexcept { return !(*this==b); }
};
struct NativeRegressionExpected
{
    std::uintptr_t avatarCookie=0;
    std::uint64_t backend=0;
    std::size_t rootCount=0,meshRoots=0;
    std::array<std::size_t,2> rootFaces{};
    // A fresh successful source freezes geometry once when no exact geometry
    // was supplied. Later stages must report that same immutable census.
    bool exactGeometry=false;
    NativeRegressionGeometry geometry;
    bool valid() const noexcept {
        NativeRegressionMetadata value; value.rootCount=rootCount; value.meshRoots=meshRoots;
        value.rootFaces=rootFaces; value.geometry=geometry;
        return avatarCookie && backend && backend!=(std::numeric_limits<std::uint64_t>::max)() &&
            value.validRoots() && (exactGeometry?value.valid():geometry==NativeRegressionGeometry{});
    }
};
struct NativeRegressionCommand
{
    NativeRegressionToken token;
    NativeRegressionCase kind=NativeRegressionCase::SelfPlanar;
    std::uint64_t frame=0;
};
inline void copyNativeRegressionDiagnostic(std::array<char,128>& output,const char* value) noexcept
{
    output.fill(0);
    if(value) for(std::size_t at=0;at+1<output.size() && value[at];++at) output[at]=value[at];
}
struct NativeRegressionEvent
{
    NativeRegressionToken token;
    NativeRegressionStage stage=NativeRegressionStage::Source;
    std::uintptr_t avatarCookie=0;
    NativeRegressionIdentity identity;
    std::uint64_t sourceFrame=0,mainFrame=0;
    NativeRegressionMetadata metadata;
    bool complete=false,nativeDepthReady=false;
    std::size_t physical=0,owned=0,missing=0,unsupported=0;
    std::size_t impostorDraws=0,depthDraws=0,directAvatarDraws=0;
    std::size_t excludedRoots=0,excludedDraws=0,excludedFaces=0;
    std::array<std::size_t,2> excludedRootFaces{};
    std::array<std::size_t,2> excludedRootDraws{};
    bool exclusionComplete=false;
    std::size_t glAtlasUploads=0,glDepthUploads=0,sceneImageImports=0,atlasProducerWaits=0;
    bool hybridBackground=false;
    // Optional producer failure detail only. It cannot certify a stage or
    // change source admission and is copied without allocation or pointers.
    std::array<char,128> diagnostic{};
};
inline void setNativeRegressionEventDiagnostic(NativeRegressionEvent& event,const char* value) noexcept
{ copyNativeRegressionDiagnostic(event.diagnostic,value); }
struct NativeRegressionCaseSnapshot
{
    NativeRegressionCase kind=NativeRegressionCase::SelfPlanar;
    NativeRegressionToken token;
    NativeRegressionResult result=NativeRegressionResult::Pending;
    NativeRegressionVisualStatus visual=NativeRegressionVisualStatus::NotEvaluated;
    NativeRegressionStage nextStage=NativeRegressionStage::Source;
    std::uint64_t commandFrame=0,sourceFrame=0,mainFrame=0;
    NativeRegressionIdentity identity;
    NativeRegressionMetadata metadata;
    std::array<NativeRegressionEvent,4> evidence{};
    // At most one relevant terminal rejection; never part of accepted stages.
    bool hasRejectedEvent=false;
    NativeRegressionEvent rejectedEvent;
    std::array<char,128> rejectionReason{};
    std::size_t commandsIssued=0,observedStages=0;
    std::array<char,128> diagnostic{};
};
struct NativeRegressionSnapshot
{
    std::uint64_t run=0;
    NativeRegressionResult result=NativeRegressionResult::Pending;
    NativeRegressionVisualStatus visual=NativeRegressionVisualStatus::NotEvaluated;
    std::size_t activeCase=0;
    NativeRegressionExpected expected;
    std::array<NativeRegressionCaseSnapshot,2> cases{};
    std::array<char,128> diagnostic{};
};

// CPU-only scheduling and evidence admission. Commands merely authorize the
// caller's existing viewer one-shot path. No renderer, settings, GPU, files or
// visual acceptance are owned here. Poll before forwarding this frame's events.
class NativeRegressionSuite
{
    enum class State { Idle, AwaitCommand, AwaitSource, AwaitReady, AwaitMain, AwaitFinal, Settling, Done };
    State mState=State::Idle;
    NativeRegressionSnapshot mSnapshot;
    std::uint64_t mLastRun=0,mLastFrame=0,mLastTime=0,mCaseFrame=0,mCaseTime=0,mFinalFrame=0,mFinalTime=0;
    NativeRegressionIdentity mLastSourceIdentity;

    static bool validFrame(std::uint64_t frame) noexcept {
        return frame && frame!=(std::numeric_limits<std::uint64_t>::max)();
    }
    static void reason(std::array<char,128>& output,const char* value) noexcept {
        copyNativeRegressionDiagnostic(output,value);
    }
    NativeRegressionCaseSnapshot& current() noexcept { return mSnapshot.cases[mSnapshot.activeCase]; }
    const NativeRegressionCaseSnapshot& current() const noexcept { return mSnapshot.cases[mSnapshot.activeCase]; }
    bool terminal(NativeRegressionResult result,const char* diagnostic) noexcept {
        current().result=result; reason(current().diagnostic,diagnostic);
        mSnapshot.result=result; reason(mSnapshot.diagnostic,diagnostic); mState=State::Done; return false;
    }
    bool observationFailure(const char* diagnostic) noexcept {
        // Preserve an already completed case when the inter-case envelope
        // fails; no command was authorized for the following failed case.
        if(mState==State::Settling) ++mSnapshot.activeCase;
        return terminal(NativeRegressionResult::Failed,diagnostic);
    }
    bool observation(std::uint64_t frame,std::uint64_t now) noexcept {
        if(!validFrame(frame) || frame<mLastFrame) return observationFailure("regression-frame-regressed-or-invalid");
        if(!now || now<mLastTime) return observationFailure("regression-clock-regressed-or-unavailable");
        mLastFrame=frame; mLastTime=now;
        if(mState==State::Settling) {
            if(frame-mFinalFrame>=maxCaseFrames || now-mFinalTime>=maxCaseMilliseconds) {
                return observationFailure("regression-settlement-budget-exhausted");
            }
            return true;
        }
        if(frame-mCaseFrame>=maxCaseFrames) return terminal(NativeRegressionResult::Failed,"regression-case-frame-budget-exhausted");
        if(now-mCaseTime>=maxCaseMilliseconds) return terminal(NativeRegressionResult::Failed,"regression-case-time-budget-exhausted");
        return true;
    }
    bool matching(const NativeRegressionToken& token) const noexcept {
        return active() && current().result==NativeRegressionResult::Pending && token==current().token;
    }
    bool rootsMatch(const NativeRegressionMetadata& metadata) const noexcept {
        const auto& expected=mSnapshot.expected;
        return metadata.rootCount==expected.rootCount && metadata.meshRoots==expected.meshRoots && metadata.rootFaces==expected.rootFaces;
    }
    bool reject(const char* diagnostic) noexcept { return terminal(NativeRegressionResult::Failed,diagnostic); }
    bool rejectEvent(const NativeRegressionEvent& event,const char* diagnostic) noexcept {
        auto& item=current();
        // Foreign tokens were already ignored. Retain only an issued expected
        // stage for the validated target/identity; a wrong stage, duplicate or
        // changed identity must not inject producer text into current evidence.
        if(item.commandsIssued && event.stage==item.nextStage &&
           event.avatarCookie==mSnapshot.expected.avatarCookie && event.identity.valid() &&
           event.identity.backend==mSnapshot.expected.backend &&
           (!item.observedStages || event.identity==item.identity)) {
            item.rejectedEvent=event; item.hasRejectedEvent=true;
            reason(item.rejectionReason,diagnostic);
        }
        return reject(diagnostic);
    }
public:
    static constexpr std::uint64_t maxCaseFrames=600,maxCaseMilliseconds=120000,settlementFrames=3;
    NativeRegressionSuite()=default;
    NativeRegressionSuite(const NativeRegressionSuite&)=delete;
    NativeRegressionSuite& operator=(const NativeRegressionSuite&)=delete;
    bool active() const noexcept { return mState!=State::Idle && mState!=State::Done; }
    const char* diagnostic() const noexcept { return mSnapshot.diagnostic.data(); }
    NativeRegressionSnapshot snapshot() const noexcept { return mSnapshot; }

    // A fresh runtime may retain only stopped monotonic/generation history.
    // Failed snapshots and evidence remain owned by the prior runtime/report;
    // this object stays Idle and a later arm must start a whole new run.
    bool inheritStoppedRetryHistory(const NativeRegressionSuite& prior) noexcept {
        if(mState!=State::Idle || mLastRun || prior.mState!=State::Done ||
           prior.mSnapshot.result!=NativeRegressionResult::Failed ||
           !validFrame(prior.mLastRun) || !validFrame(prior.mLastFrame) || !prior.mLastTime ||
           prior.mLastTime==(std::numeric_limits<std::uint64_t>::max)() ||
           !prior.mLastSourceIdentity.valid()) return false;
        mLastRun=prior.mLastRun; mLastFrame=prior.mLastFrame; mLastTime=prior.mLastTime;
        mLastSourceIdentity=prior.mLastSourceIdentity; return true;
    }

    bool arm(std::uint64_t run,std::uint64_t frame,std::uint64_t now,const NativeRegressionExpected& expected) noexcept {
        if(active()) return false;
        if(!validFrame(run) || run<=mLastRun || !validFrame(frame) || frame<mLastFrame || !now || now<mLastTime || !expected.valid()) {
            reason(mSnapshot.diagnostic,"regression-invalid-or-reused-arm"); return false;
        }
        NativeRegressionSnapshot candidate; candidate.run=run; candidate.expected=expected;
        for(std::size_t at=0;at<candidate.cases.size();++at) {
            candidate.cases[at].kind=at?NativeRegressionCase::SelfDepth:NativeRegressionCase::SelfPlanar;
            candidate.cases[at].token={run,at+1};
        }
        mSnapshot=candidate; mLastRun=run; mLastFrame=frame; mLastTime=now;
        mCaseFrame=frame; mCaseTime=now; mFinalFrame=0; mFinalTime=0; mState=State::AwaitCommand;
        return true;
    }
    bool poll(std::uint64_t frame,std::uint64_t now,NativeRegressionCommand& command) noexcept {
        command={};
        if(!active() || !observation(frame,now)) return false;
        if(mState==State::Settling) {
            if(frame-mFinalFrame<settlementFrames) return false;
            ++mSnapshot.activeCase; mCaseFrame=frame; mCaseTime=now; mState=State::AwaitCommand;
        }
        if(mState!=State::AwaitCommand) return false;
        auto& item=current(); item.commandFrame=frame; ++item.commandsIssued;
        command.token=item.token; command.kind=item.kind; command.frame=frame;
        mState=State::AwaitSource; return true;
    }
    bool block(const NativeRegressionToken& token,const char* diagnostic) noexcept {
        if(!matching(token)) return false;
        return terminal(NativeRegressionResult::Blocked,diagnostic && *diagnostic?diagnostic:"regression-prerequisite-blocked");
    }
    bool fail(const NativeRegressionToken& token,const char* diagnostic) noexcept {
        if(!matching(token)) return false;
        return reject(diagnostic && *diagnostic?diagnostic:"regression-stage-failed");
    }
    bool observe(const NativeRegressionEvent& event) noexcept {
        if(!matching(event.token)) return false;
        auto& item=current();
        if(!item.commandsIssued || event.stage!=item.nextStage) return rejectEvent(event,"regression-stage-order-or-command");
        if(event.avatarCookie!=mSnapshot.expected.avatarCookie || !event.identity.valid() || event.identity.backend!=mSnapshot.expected.backend)
            return rejectEvent(event,"regression-target-or-identity");
        if(item.observedStages && event.identity!=item.identity) return rejectEvent(event,"regression-identity-changed");
        if(event.glAtlasUploads || event.glDepthUploads || event.sceneImageImports || event.hybridBackground)
            return rejectEvent(event,"regression-rendered-input-import");
        if(event.atlasProducerWaits) return rejectEvent(event,"regression-atlas-producer-wait");
        if(!event.complete) return rejectEvent(event,"regression-stage-incomplete");
        if(!event.metadata.valid() || !rootsMatch(event.metadata)) return rejectEvent(event,"regression-source-metadata");
        if(event.stage!=NativeRegressionStage::Source && event.metadata!=item.metadata) return rejectEvent(event,"regression-stage-metadata-changed");
        if(!validFrame(event.sourceFrame) || event.sourceFrame<item.commandFrame || event.sourceFrame>mLastFrame)
            return rejectEvent(event,"regression-source-frame");
        if(event.stage!=NativeRegressionStage::Source && event.sourceFrame!=item.sourceFrame) return rejectEvent(event,"regression-source-frame-changed");
        const bool depth=item.kind==NativeRegressionCase::SelfDepth;
        if(event.stage==NativeRegressionStage::Source) {
            // Up to64 deferred avatar draws,8 SIMPLE draws and two independently
            // owned64-draw post phases. Current empty-post viewer paths use less.
            if(mState!=State::AwaitSource || event.mainFrame || !event.physical || event.physical>200 ||
               event.owned!=event.physical || event.missing || event.unsupported ||
               event.physical<event.metadata.geometry.draws || (depth && !event.nativeDepthReady))
                return rejectEvent(event,"regression-source-census-or-depth");
            if(mLastSourceIdentity.valid() && event.identity.avatar==mLastSourceIdentity.avatar &&
               event.identity.backend==mLastSourceIdentity.backend && event.identity.generation<=mLastSourceIdentity.generation)
                return rejectEvent(event,"regression-source-identity-reused");
            if(mSnapshot.activeCase && event.identity.avatar!=mSnapshot.cases[0].identity.avatar)
                return rejectEvent(event,"regression-source-avatar-changed");
            if(mSnapshot.expected.exactGeometry && event.metadata.geometry!=mSnapshot.expected.geometry)
                return rejectEvent(event,"regression-source-geometry-expectation");
            item.identity=event.identity; item.metadata=event.metadata; item.sourceFrame=event.sourceFrame;
            mLastSourceIdentity=event.identity; item.nextStage=NativeRegressionStage::Ready; mState=State::AwaitReady;
        } else {
            if(!validFrame(event.mainFrame) || event.mainFrame<=item.sourceFrame || event.mainFrame>mLastFrame)
                return rejectEvent(event,"regression-main-frame");
            if(event.stage!=NativeRegressionStage::Ready && event.mainFrame!=item.mainFrame)
                return rejectEvent(event,"regression-main-frame-changed");
            if(event.stage==NativeRegressionStage::Ready) {
                if(mState!=State::AwaitReady || event.missing || event.unsupported || (depth && !event.nativeDepthReady))
                    return rejectEvent(event,"regression-ready-or-depth");
                item.mainFrame=event.mainFrame; item.nextStage=NativeRegressionStage::Main; mState=State::AwaitMain;
            } else if(event.stage==NativeRegressionStage::Main) {
                if(mState!=State::AwaitMain || event.physical!=1 || event.owned!=1 || event.missing || event.unsupported ||
                   event.impostorDraws!=1 || event.depthDraws!=(depth?1u:0u) || event.directAvatarDraws)
                    return rejectEvent(event,"regression-main-census-or-depth");
                item.nextStage=NativeRegressionStage::Final; mState=State::AwaitFinal;
            } else {
                if(mState!=State::AwaitFinal || event.missing || event.unsupported ||
                   event.impostorDraws!=1 || event.depthDraws!=(depth?1u:0u) || event.directAvatarDraws)
                    return rejectEvent(event,"regression-final-route-or-depth");
                if(event.excludedRoots!=item.metadata.rootCount || event.excludedDraws!=item.metadata.geometry.draws ||
                   event.excludedFaces!=item.metadata.faceCount() || event.excludedRootFaces!=item.metadata.rootFaces ||
                   (item.metadata.rootCount && !event.exclusionComplete)) return rejectEvent(event,"regression-final-exclusion");
                std::size_t rootDraws=0;
                for(std::size_t at=0;at<event.excludedRootDraws.size();++at) {
                    const auto count=event.excludedRootDraws[at];
                    if(at<item.metadata.rootCount ? (!count || count>event.excludedDraws) : count!=0)
                        return rejectEvent(event,"regression-final-exclusion");
                    rootDraws+=count;
                }
                if(rootDraws!=event.excludedDraws) return rejectEvent(event,"regression-final-exclusion");
                item.result=NativeRegressionResult::Success;
                if(mSnapshot.activeCase+1==mSnapshot.cases.size()) { mSnapshot.result=NativeRegressionResult::Success; mState=State::Done; }
                else { mFinalFrame=mLastFrame; mFinalTime=mLastTime; mState=State::Settling; }
            }
        }
        item.evidence[item.observedStages]=event;
        ++item.observedStages;
        return true;
    }
};
}
