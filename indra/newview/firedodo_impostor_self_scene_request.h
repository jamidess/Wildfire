// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor.h"

#include <array>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
struct ImpostorSelfSceneRequestLimits
{
    Id maxFrames=120;
    std::uint64_t maxMilliseconds=10000;
    bool valid() const noexcept {
        return maxFrames && maxFrames!=invalidCompletion && maxMilliseconds;
    }
};

enum class ImpostorSelfScenePoll { Inactive, Waiting, Ready, Failed };

// CPU-only scheduling for one explicit self-avatar billboard diagnostic. The
// caller supplies exact registry tickets and a GPU-retired cache acquisition;
// this owner never generates an image, queries a GPU, or changes viewer state.
// A single source attempt precedes a possibly later main-view frame. In
// particular, polling a pending producer must not regenerate and revoke it.
class ImpostorSelfSceneRequest
{
    enum class State { Idle, AwaitSource, SourceRequested, WaitingImage, RenderFrame, Consumed, Failed };
    State mState=State::Idle;
    ImpostorSelfSceneRequestLimits mLimits;
    Id mArmFrame=0,mBackend=0,mSourceFrame=0,mReadyFrame=0,mLastFrame=0;
    std::uintptr_t mCookie=0;
    std::uint64_t mArmMilliseconds=0,mLastMilliseconds=0;
    ImpostorIdentity mIdentity;
    std::array<char,128> mDiagnostic{};

    static bool validId(Id value) noexcept { return value && value!=invalidCompletion; }
    void reason(const char* value) noexcept {
        mDiagnostic.fill(0);
        if(!value) return;
        for(std::size_t at=0;at+1<mDiagnostic.size() && value[at];++at) mDiagnostic[at]=value[at];
    }
    bool fail(const char* value) noexcept {
        mState=State::Failed; mReadyFrame=0; reason(value); return false;
    }
    bool observation(Id frame,std::uint64_t nowMilliseconds,bool requireClock) noexcept {
        if(!validId(frame) || frame<mArmFrame || frame<mLastFrame) return fail("self-scene-frame-regressed-or-invalid");
        if(frame-mArmFrame>=mLimits.maxFrames) return fail("self-scene-frame-budget-exhausted");
        if(mArmMilliseconds && requireClock) {
            if(!nowMilliseconds) return fail("self-scene-clock-unavailable");
            if(nowMilliseconds<mArmMilliseconds || nowMilliseconds<mLastMilliseconds)
                return fail("self-scene-clock-regressed");
            if(nowMilliseconds-mArmMilliseconds>=mLimits.maxMilliseconds)
                return fail("self-scene-time-budget-exhausted");
            mLastMilliseconds=nowMilliseconds;
        }
        mLastFrame=frame; return true;
    }
public:
    ImpostorSelfSceneRequest()=default;
    ImpostorSelfSceneRequest(const ImpostorSelfSceneRequest&)=delete;
    ImpostorSelfSceneRequest& operator=(const ImpostorSelfSceneRequest&)=delete;
    ImpostorSelfSceneRequest(ImpostorSelfSceneRequest&&)=delete;
    ImpostorSelfSceneRequest& operator=(ImpostorSelfSceneRequest&&)=delete;

    bool active() const noexcept {
        return mState==State::AwaitSource || mState==State::SourceRequested ||
            mState==State::WaitingImage || mState==State::RenderFrame;
    }
    bool waiting() const noexcept {
        return mState==State::AwaitSource || mState==State::SourceRequested || mState==State::WaitingImage;
    }
    bool sourceRequested() const noexcept { return mSourceFrame!=0; }
    Id sourceFrame() const noexcept { return mSourceFrame; }
    Id readyFrame() const noexcept { return mReadyFrame; }
    Id backend() const noexcept { return mBackend; }
    std::uintptr_t lifetimeCookie() const noexcept { return mCookie; }
    const ImpostorIdentity& identity() const noexcept { return mIdentity; }
    const char* diagnostic() const noexcept { return mDiagnostic.data(); }

    // A nonzero monotonic clock enables the elapsed-time budget. Zero opts out
    // for deterministic frame-only clients; every subsequent timed observation
    // must supply the same monotonic clock family.
    bool arm(Id frame,Id backend,std::uintptr_t cookie,std::uint64_t nowMilliseconds=0,
        ImpostorSelfSceneRequestLimits limits={}) noexcept {
        if(active()) { reason("self-scene-request-already-active"); return false; }
        mState=State::Idle; mArmFrame=0; mBackend=0; mSourceFrame=0; mReadyFrame=0; mLastFrame=0;
        mCookie=0; mArmMilliseconds=0; mLastMilliseconds=0; mIdentity={}; reason(nullptr);
        if(!validId(frame) || !validId(backend) || !cookie || !limits.valid())
            return fail("self-scene-invalid-arm");
        mLimits=limits; mArmFrame=frame; mLastFrame=frame; mBackend=backend; mCookie=cookie;
        mArmMilliseconds=nowMilliseconds; mLastMilliseconds=nowMilliseconds; mState=State::AwaitSource;
        return true;
    }

    // This is a claim, not a repeated readiness query. Only its first true
    // result authorizes the caller's ordinary whole-avatar source generation.
    bool wantsSource(Id frame,std::uint64_t nowMilliseconds=0) noexcept {
        if(mState!=State::AwaitSource) return false;
        if(!observation(frame,nowMilliseconds,true)) return false;
        mSourceFrame=frame; mState=State::SourceRequested; reason(nullptr); return true;
    }

    // The ordinary generation/capture is synchronous CPU observation. Only a
    // complete, successfully submitted native source may enter the async wait.
    bool submitted(Id frame,std::uintptr_t cookie,const ImpostorIdentity& identity,bool success) noexcept {
        if(mState==State::Failed || mState==State::Consumed || mState==State::Idle) return false;
        if(mState!=State::SourceRequested) return fail("self-scene-unexpected-source-outcome");
        if(!observation(frame,0,false)) return false;
        if(frame!=mSourceFrame || cookie!=mCookie) return fail("self-scene-source-frame-or-lifetime-changed");
        if(!success) return fail("self-scene-source-not-complete-or-submitted");
        if(!identity.valid() || identity.backend!=mBackend) return fail("self-scene-source-ticket-invalid");
        mIdentity=identity; mState=State::WaitingImage; reason(nullptr); return true;
    }

    // imageReady must come from an authoritative native cache acquisition of
    // this exact identity, never a GL completion flag, elapsed time, or guessed
    // fence value. Ready is emitted once; its route override lasts one frame.
    ImpostorSelfScenePoll poll(Id frame,Id backend,std::uintptr_t cookie,
        const ImpostorIdentity& currentTicket,bool imageReady,std::uint64_t nowMilliseconds=0) noexcept {
        if(mState==State::Idle || mState==State::Consumed) return ImpostorSelfScenePoll::Inactive;
        if(mState==State::Failed) return ImpostorSelfScenePoll::Failed;
        if(!observation(frame,nowMilliseconds,true)) return ImpostorSelfScenePoll::Failed;
        if(backend!=mBackend || !validId(backend)) {
            fail("self-scene-backend-changed"); return ImpostorSelfScenePoll::Failed;
        }
        if(!cookie || cookie!=mCookie) {
            fail("self-scene-avatar-lifetime-changed"); return ImpostorSelfScenePoll::Failed;
        }
        if(mState==State::AwaitSource) return ImpostorSelfScenePoll::Waiting;
        if(mState==State::SourceRequested) {
            if(frame!=mSourceFrame) {
                fail("self-scene-source-outcome-missing"); return ImpostorSelfScenePoll::Failed;
            }
            return ImpostorSelfScenePoll::Waiting;
        }
        if(!currentTicket.valid() || !sameImpostorIdentity(currentTicket,mIdentity)) {
            fail("self-scene-current-ticket-changed"); return ImpostorSelfScenePoll::Failed;
        }
        if(mState==State::RenderFrame) {
            if(frame!=mReadyFrame) {
                fail("self-scene-render-frame-unconsumed"); return ImpostorSelfScenePoll::Failed;
            }
            if(!imageReady) {
                fail("self-scene-ready-image-unavailable"); return ImpostorSelfScenePoll::Failed;
            }
            return ImpostorSelfScenePoll::Waiting; // do not schedule a second once command
        }
        if(!imageReady) return ImpostorSelfScenePoll::Waiting;
        mReadyFrame=frame; mState=State::RenderFrame; reason(nullptr); return ImpostorSelfScenePoll::Ready;
    }

    bool activeRenderFrame(Id frame,std::uintptr_t cookie) const noexcept {
        return mState==State::RenderFrame && frame==mReadyFrame && cookie && cookie==mCookie;
    }
    bool consumed() noexcept {
        if(mState!=State::RenderFrame) return false;
        mState=State::Consumed; mReadyFrame=0; reason(nullptr); return true;
    }
    void cancel(const char* value="self-scene-request-cancelled") noexcept {
        if(active()) fail(value?value:"self-scene-request-cancelled");
    }
};
}
