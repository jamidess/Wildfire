// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"
#include <array>
#include <cstdint>

namespace firedodo_native
{
enum class ImpostorWorldWarmPoll { Inactive, Waiting, Ready, Failed };

// One actual executed world impostor may prepare one cold native source and
// authorize one later full-scene retry. This CPU owner performs no rendering,
// waiting or avatar classification. A pending native producer may instead be
// adopted by exact ticket, in which case generation is never authorized.
// Depth mode always requires one fresh source and cannot adopt that producer.
class ImpostorWorldWarmRequest
{
    enum class State { Idle, AwaitSource, SourceClaimed, WaitingImage, RenderFrame, Consumed, Failed };
    State mState=State::Idle;
    Id mArmFrame=0,mLastFrame=0,mBackend=0,mSourceFrame=0,mReadyFrame=0;
    std::uintptr_t mCookie=0;
    std::uint64_t mArmTime=0,mLastTime=0;
    ImpostorIdentity mIdentity;
    bool mPreserveDepth=false;
    std::array<char,128> mDiagnostic{};

    static bool validId(Id value) noexcept { return value && value!=invalidCompletion; }
    void reason(const char* value) noexcept {
        std::array<char,128> copy{};
        if(value) for(std::size_t at=0;at+1<copy.size() && value[at];++at) copy[at]=value[at];
        mDiagnostic=copy;
    }
    bool fail(const char* value) noexcept { mState=State::Failed; mReadyFrame=0; reason(value); return false; }
    bool observation(Id frame,std::uint64_t now,bool timed) noexcept {
        if(!validId(frame) || frame<mArmFrame || frame<mLastFrame)
            return fail("world-warm-frame-regressed-or-invalid");
        if(frame-mArmFrame>=maxFrames) return fail("world-warm-frame-budget-exhausted");
        if(timed) {
            if(!now) return fail("world-warm-clock-unavailable");
            if(now<mArmTime || now<mLastTime) return fail("world-warm-clock-regressed");
            if(now-mArmTime>=maxMilliseconds) return fail("world-warm-time-budget-exhausted");
            mLastTime=now;
        }
        mLastFrame=frame; return true;
    }
public:
    static constexpr Id maxFrames=120;
    static constexpr std::uint64_t maxMilliseconds=10000;
    ImpostorWorldWarmRequest()=default;
    ImpostorWorldWarmRequest(const ImpostorWorldWarmRequest&)=delete;
    ImpostorWorldWarmRequest& operator=(const ImpostorWorldWarmRequest&)=delete;
    ImpostorWorldWarmRequest(ImpostorWorldWarmRequest&&)=delete;
    ImpostorWorldWarmRequest& operator=(ImpostorWorldWarmRequest&&)=delete;

    bool active() const noexcept {
        return mState==State::AwaitSource || mState==State::SourceClaimed ||
            mState==State::WaitingImage || mState==State::RenderFrame;
    }
    bool needsSource() const noexcept { return mState==State::AwaitSource; }
    bool preserveDepth() const noexcept { return mPreserveDepth; }
    Id sourceFrame() const noexcept { return mSourceFrame; }
    Id readyFrame() const noexcept { return mReadyFrame; }
    const ImpostorIdentity& identity() const noexcept { return mIdentity; }
    const char* diagnostic() const noexcept { return mDiagnostic.data(); }

    bool arm(Id frame,Id backend,std::uintptr_t cookie,std::uint64_t now,
        const ImpostorIdentity& pendingIdentity={},Id pendingSourceFrame=0,bool preserveDepth=false) noexcept {
        if(active()) { reason("world-warm-request-already-active"); return false; }
        mState=State::Idle; mArmFrame=mLastFrame=mBackend=mSourceFrame=mReadyFrame=0;
        mCookie=0; mArmTime=mLastTime=0; mIdentity={}; mPreserveDepth=false; reason(nullptr);
        if(!validId(frame) || !validId(backend) || !cookie || !now) return fail("world-warm-invalid-arm");
        const bool pending=pendingIdentity.avatar || pendingIdentity.resource || pendingIdentity.generation ||
            pendingIdentity.backend || pendingSourceFrame;
        if(preserveDepth && pending) return fail("world-depth-requires-fresh-source");
        if(pending && (!pendingIdentity.valid() || pendingIdentity.backend!=backend ||
            !validId(pendingSourceFrame) || pendingSourceFrame>frame)) return fail("world-warm-invalid-pending-source");
        mArmFrame=mLastFrame=frame; mBackend=backend; mCookie=cookie; mArmTime=mLastTime=now;
        mPreserveDepth=preserveDepth;
        if(pending) { mIdentity=pendingIdentity; mSourceFrame=pendingSourceFrame; mState=State::WaitingImage; }
        else mState=State::AwaitSource;
        return true;
    }
    bool claimSource(Id frame,std::uint64_t now) noexcept {
        if(mState!=State::AwaitSource) return false;
        if(!observation(frame,now,true)) return false;
        mSourceFrame=frame; mState=State::SourceClaimed; reason(nullptr); return true;
    }
    bool submitted(Id frame,std::uintptr_t cookie,const ImpostorIdentity& identity,bool success) noexcept {
        if(mState==State::Idle || mState==State::Consumed || mState==State::Failed) return false;
        if(mState!=State::SourceClaimed) return fail("world-warm-unexpected-source-outcome");
        if(!observation(frame,0,false)) return false;
        if(frame!=mSourceFrame || cookie!=mCookie) return fail("world-warm-source-frame-or-lifetime-changed");
        if(!success) return fail("world-warm-source-not-complete-or-submitted");
        if(!identity.valid() || identity.backend!=mBackend) return fail("world-warm-source-ticket-invalid");
        mIdentity=identity; mState=State::WaitingImage; reason(nullptr); return true;
    }
    ImpostorWorldWarmPoll poll(Id frame,Id backend,std::uintptr_t cookie,
        const ImpostorIdentity& currentTicket,bool imageReady,std::uint64_t now) noexcept {
        if(mState==State::Idle || mState==State::Consumed) return ImpostorWorldWarmPoll::Inactive;
        if(mState==State::Failed) return ImpostorWorldWarmPoll::Failed;
        if(!observation(frame,now,true)) return ImpostorWorldWarmPoll::Failed;
        if(!validId(backend) || backend!=mBackend) { fail("world-warm-backend-changed"); return ImpostorWorldWarmPoll::Failed; }
        if(!cookie || cookie!=mCookie) { fail("world-warm-avatar-lifetime-changed"); return ImpostorWorldWarmPoll::Failed; }
        if(mState==State::AwaitSource) return ImpostorWorldWarmPoll::Waiting;
        if(mState==State::SourceClaimed) {
            if(frame!=mSourceFrame) { fail("world-warm-source-outcome-missing"); return ImpostorWorldWarmPoll::Failed; }
            return ImpostorWorldWarmPoll::Waiting;
        }
        if(!currentTicket.valid() || !sameImpostorIdentity(currentTicket,mIdentity)) {
            fail("world-warm-current-ticket-changed"); return ImpostorWorldWarmPoll::Failed;
        }
        if(mState==State::RenderFrame) {
            if(frame!=mReadyFrame) { fail("world-warm-render-frame-unconsumed"); return ImpostorWorldWarmPoll::Failed; }
            if(!imageReady) { fail("world-warm-ready-image-unavailable"); return ImpostorWorldWarmPoll::Failed; }
            return ImpostorWorldWarmPoll::Waiting;
        }
        if(!imageReady) return ImpostorWorldWarmPoll::Waiting;
        mReadyFrame=frame; mState=State::RenderFrame; reason(nullptr); return ImpostorWorldWarmPoll::Ready;
    }
    bool activeRenderFrame(Id frame,std::uintptr_t cookie) const noexcept {
        return mState==State::RenderFrame && frame==mReadyFrame && cookie && cookie==mCookie;
    }
    bool depthRenderFrame(Id frame,std::uintptr_t cookie,const ImpostorIdentity& identity) const noexcept {
        return mPreserveDepth && activeRenderFrame(frame,cookie) && sameImpostorIdentity(identity,mIdentity);
    }
    bool consumed() noexcept {
        if(mState!=State::RenderFrame) return false;
        mState=State::Consumed; mReadyFrame=0; reason(nullptr); return true;
    }
    void cancel(const char* value="world-warm-cancelled") noexcept {
        if(active()) fail(value?value:"world-warm-cancelled");
    }
};
}
