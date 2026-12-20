// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef FIREDODO_GRASS_ONCE_DIAGNOSTICS_H
#define FIREDODO_GRASS_ONCE_DIAGNOSTICS_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace firedodo_native
{
enum class GrassOnceDiagnosticKind : std::uint8_t
{ None, Intent, Entry, Arm, Gate, EmptyMap, CaptureEntry, Terminal };
enum class GrassOnceDiagnosticReason : std::uint8_t
{
    None, MainViewExcluded, CopyDisabled, PresentationScope, AlreadyObserving,
    NoPoolEntry, AuxiliaryOnly, ArmRejected, EmptyMap, CaptureNotReached,
    ClockReversed, ClockOverflow, IdentityExhausted
};

struct GrassOnceDiagnosticContext
{
    std::uint64_t frame=0, epoch=0;
    std::uint32_t scopeMask=0;
    std::uint8_t intentFlags=0; // Native=1, lighting=2, capture-only=4.
    bool mainView=false, copyRequested=false, presentationRequested=false;
    bool poolEnabled=false, passEmpty=true;
};

struct GrassOnceDiagnosticEvent
{
    GrassOnceDiagnosticKind kind=GrassOnceDiagnosticKind::None;
    GrassOnceDiagnosticReason reason=GrassOnceDiagnosticReason::None;
    std::uint64_t intent=0, intentEpoch=0, epoch=0, frame=0, start=0, deadline=0;
    std::uint64_t request=0, requestDeadline=0, sourceDraws=0;
    std::uint32_t scopeMask=0;
    std::uint8_t requestedFlags=0, observedFlags=0, emission=0;
    bool mainView=false, globalMainSeen=false, poolMainSeen=false;
    bool copyRequested=false, presentationRequested=false, poolEnabled=false, passEmpty=true;
    bool armAccepted=false, terminal=false;
    explicit operator bool() const noexcept { return kind!=GrassOnceDiagnosticKind::None; }
};

struct GrassOnceDiagnosticEvents
{
    std::array<GrassOnceDiagnosticEvent,2> events{};
    std::size_t count=0;
};

// Main-thread metadata only. It never consumes control flags or owns a native
// request, texture, queue, GL state or GPU object. The caller supplies one frame
// clock; auxiliary and main-view entry are tracked separately within a frame.
class GrassOnceDiagnostics
{
    std::uint64_t mNext=1, mIntent=0, mEpoch=0, mStart=0, mDeadline=0;
    std::uint64_t mRequest=0, mRequestDeadline=0, mLastFrame=0;
    std::uint32_t mGates=0;
    std::uint8_t mFlags=0, mPreviousFlags=0, mEmitted=0;
    bool mActive=false, mHaveFrame=false, mGlobalMain=false;
    bool mAuxEntry=false, mMainEntry=false, mArmAccepted=false, mArmRejected=false, mEmpty=false;

    GrassOnceDiagnosticEvent event(const GrassOnceDiagnosticContext& context,
        GrassOnceDiagnosticKind kind, GrassOnceDiagnosticReason reason=GrassOnceDiagnosticReason::None,
        bool terminal=false) noexcept
    {
        // Reserve the eighth slot for an observed terminal/deadline outcome.
        if(mEmitted >= (terminal?maxEmissions:maxEmissions-1))return {};
        GrassOnceDiagnosticEvent out;
        out.kind=kind;out.reason=reason;out.intent=mIntent;out.intentEpoch=mEpoch;
        out.epoch=context.epoch;out.frame=context.frame;out.start=mStart;out.deadline=mDeadline;
        out.request=mRequest;out.requestDeadline=mRequestDeadline;out.scopeMask=context.scopeMask;
        out.requestedFlags=mFlags;out.observedFlags=context.intentFlags;out.emission=++mEmitted;
        out.mainView=context.mainView;out.globalMainSeen=mGlobalMain;out.poolMainSeen=mMainEntry;
        out.copyRequested=context.copyRequested;out.presentationRequested=context.presentationRequested;
        out.poolEnabled=context.poolEnabled;out.passEmpty=context.passEmpty;out.armAccepted=mArmAccepted;
        out.terminal=terminal;return out;
    }

    GrassOnceDiagnosticEvent finish(const GrassOnceDiagnosticContext& context,
        GrassOnceDiagnosticReason reason) noexcept
    {
        auto out=event(context,GrassOnceDiagnosticKind::Terminal,reason,true);
        mActive=false;return out;
    }

public:
    static constexpr std::uint64_t maxFrames=120;
    static constexpr std::uint8_t maxEmissions=8;
    explicit GrassOnceDiagnostics(std::uint64_t firstIdentity=1) noexcept : mNext(firstIdentity) {}
    bool active() const noexcept {return mActive;}
    std::uint64_t intent() const noexcept {return mIntent;}
    std::uint64_t deadline() const noexcept {return mDeadline;}
    std::uint8_t emissions() const noexcept {return mEmitted;}

    GrassOnceDiagnosticEvents poll(const GrassOnceDiagnosticContext& context) noexcept
    {
        GrassOnceDiagnosticEvents out;
        const auto rising=static_cast<std::uint8_t>(context.intentFlags & ~mPreviousFlags);
        mPreviousFlags=context.intentFlags;
        if(mActive)mGlobalMain=mGlobalMain || context.mainView;
        if(mHaveFrame && context.frame<mLastFrame)
        {
            if(mActive)out.events[out.count++]=finish(context,GrassOnceDiagnosticReason::ClockReversed);
            return out;
        }
        mLastFrame=context.frame;mHaveFrame=true;
        if(mActive && context.frame>=mDeadline)
        {
            const auto reason=!mAuxEntry && !mMainEntry?GrassOnceDiagnosticReason::NoPoolEntry:
                !mMainEntry?GrassOnceDiagnosticReason::AuxiliaryOnly:
                !mArmAccepted && mArmRejected?GrassOnceDiagnosticReason::ArmRejected:
                mEmpty?GrassOnceDiagnosticReason::EmptyMap:GrassOnceDiagnosticReason::CaptureNotReached;
            out.events[out.count++]=finish(context,reason);
        }
        if(!rising)return out;
        if(mActive)
        {
            const auto extra=gate(context,GrassOnceDiagnosticReason::AlreadyObserving);
            if(extra)out.events[out.count++]=extra;
            return out;
        }
        mIntent=0;mEpoch=context.epoch;mStart=context.frame;mDeadline=0;mFlags=context.intentFlags;
        mRequest=mRequestDeadline=0;mGates=0;mEmitted=0;mAuxEntry=mMainEntry=false;
        mArmAccepted=mArmRejected=mEmpty=false;mGlobalMain=context.mainView;
        if(!mNext || mNext==std::numeric_limits<std::uint64_t>::max())
        {out.events[out.count++]=event(context,GrassOnceDiagnosticKind::Terminal,GrassOnceDiagnosticReason::IdentityExhausted,true);return out;}
        if(context.frame>std::numeric_limits<std::uint64_t>::max()-maxFrames)
        {out.events[out.count++]=event(context,GrassOnceDiagnosticKind::Terminal,GrassOnceDiagnosticReason::ClockOverflow,true);return out;}
        mIntent=mNext++;mDeadline=context.frame+maxFrames;mActive=true;
        out.events[out.count++]=event(context,GrassOnceDiagnosticKind::Intent);
        return out;
    }

    GrassOnceDiagnosticEvent entry(const GrassOnceDiagnosticContext& context) noexcept
    {
        if(!mActive)return {};
        mGlobalMain=mGlobalMain || context.mainView;
        if(context.mainView){if(mMainEntry)return {};mMainEntry=true;}
        else {if(mAuxEntry)return {};mAuxEntry=true;}
        return event(context,GrassOnceDiagnosticKind::Entry);
    }
    GrassOnceDiagnosticEvent arm(const GrassOnceDiagnosticContext& context,bool accepted,
        std::uint64_t request,std::uint64_t requestDeadline) noexcept
    {
        if(!mActive)return {};
        mRequest=request;mRequestDeadline=requestDeadline;
        if(accepted){if(mArmAccepted)return {};mArmAccepted=true;}
        else {if(mArmRejected)return {};mArmRejected=true;}
        auto out=event(context,GrassOnceDiagnosticKind::Arm,
            accepted?GrassOnceDiagnosticReason::None:GrassOnceDiagnosticReason::ArmRejected);
        out.armAccepted=accepted;return out;
    }
    GrassOnceDiagnosticEvent gate(const GrassOnceDiagnosticContext& context,GrassOnceDiagnosticReason reason) noexcept
    {
        if(!mActive || reason==GrassOnceDiagnosticReason::None ||
            static_cast<unsigned>(reason)>static_cast<unsigned>(GrassOnceDiagnosticReason::IdentityExhausted))return {};
        const auto bit=std::uint32_t(1)<<static_cast<unsigned>(reason);
        if(mGates&bit)return {};
        mGates|=bit;return event(context,GrassOnceDiagnosticKind::Gate,reason);
    }
    GrassOnceDiagnosticEvent emptyMap(const GrassOnceDiagnosticContext& context) noexcept
    {
        if(!mActive || mEmpty)return {};
        mEmpty=true;return event(context,GrassOnceDiagnosticKind::EmptyMap,GrassOnceDiagnosticReason::EmptyMap);
    }
    GrassOnceDiagnosticEvent captureEntry(const GrassOnceDiagnosticContext& context,std::uint64_t draws) noexcept
    {
        if(!mActive)return {};
        auto out=event(context,GrassOnceDiagnosticKind::CaptureEntry,GrassOnceDiagnosticReason::None,true);
        out.sourceDraws=draws;mActive=false;return out;
    }
};

inline const char* grassOnceDiagnosticKindName(GrassOnceDiagnosticKind kind) noexcept
{
    switch(kind)
    {
    case GrassOnceDiagnosticKind::Intent:return "INTENT";
    case GrassOnceDiagnosticKind::Entry:return "ENTRY";
    case GrassOnceDiagnosticKind::Arm:return "ARM";
    case GrassOnceDiagnosticKind::Gate:return "GATE";
    case GrassOnceDiagnosticKind::EmptyMap:return "EMPTY_MAP";
    case GrassOnceDiagnosticKind::CaptureEntry:return "CAPTURE_ENTRY";
    case GrassOnceDiagnosticKind::Terminal:return "TERMINAL";
    default:return "NONE";
    }
}
inline const char* grassOnceDiagnosticReasonName(GrassOnceDiagnosticReason reason) noexcept
{
    switch(reason)
    {
    case GrassOnceDiagnosticReason::None:return "none";
    case GrassOnceDiagnosticReason::MainViewExcluded:return "main-view-excluded";
    case GrassOnceDiagnosticReason::CopyDisabled:return "copy-disabled-observed";
    case GrassOnceDiagnosticReason::PresentationScope:return "presentation-scope-observed";
    case GrassOnceDiagnosticReason::AlreadyObserving:return "intent-already-observed";
    case GrassOnceDiagnosticReason::NoPoolEntry:return "no-pool-entry-observed";
    case GrassOnceDiagnosticReason::AuxiliaryOnly:return "no-main-pool-entry-observed";
    case GrassOnceDiagnosticReason::ArmRejected:return "arm-rejected-observed";
    case GrassOnceDiagnosticReason::EmptyMap:return "empty-map-observed";
    case GrassOnceDiagnosticReason::CaptureNotReached:return "capture-entry-not-observed";
    case GrassOnceDiagnosticReason::ClockReversed:return "frame-reversed";
    case GrassOnceDiagnosticReason::ClockOverflow:return "frame-overflow";
    case GrassOnceDiagnosticReason::IdentityExhausted:return "intent-counter-exhausted";
    default:return "invalid";
    }
}
}
#endif
