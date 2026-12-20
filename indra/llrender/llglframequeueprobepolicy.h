// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace llgl_frame_queue
{
// Completion markers measure this context's submitted GL work, not the
// driver's global queue or whether DWM has displayed a frame.
enum class Completion { Pending, Complete, Failed };
struct PresentationMode { int width=0,height=0,hertz=0; };
struct Report
{
    const char* event="sample";
    std::uintptr_t context=0;
    std::uint64_t frame=0,inserted=0,skipped=0,completed=0,swapCalls=0;
    std::size_t pending=0,maxPending=0,awaitingSwap=0;
    std::uint64_t oldestFrameLag=0,maxCompletionFrameLag=0;
    double intervalMs=0,oldestMs=0,maxCompletionMs=0,swapTotalMs=0,swapMaxMs=0;
    int swapInterval=0;
    PresentationMode mode;
};

template<class Api>
class Probe
{
public:
    static constexpr std::size_t capacity=32,pollBudget=4;
    struct SwapTicket { bool valid=false; std::uint64_t generation=0; double started=0; };
private:
    struct Marker { std::uintptr_t sync=0; std::uint64_t frame=0,swap=0; double started=0; };
    Api& mApi;
    std::array<Marker,capacity> mMarkers{};
    std::size_t mHead=0,mCount=0;
    bool mRequested=false,mStopped=false,mCleanupReported=false;
    std::uintptr_t mContext=0;
    std::uint64_t mFrame=0,mSwap=0,mGeneration=0;
    double mStarted=0,mNow=0;
    Report mWindow;

    void emit(const char* event)
    {
        Report report=mWindow; report.event=event; report.context=mContext;
        report.frame=mFrame; report.pending=mCount;
        report.intervalMs=std::max(0.,mNow-mStarted);
        if(mCount)
        {
            const auto& oldest=mMarkers[mHead];
            report.oldestMs=std::max(0.,mNow-oldest.started);
            report.oldestFrameLag=mFrame-oldest.frame;
            for(std::size_t n=0;n<mCount;++n)
                report.awaitingSwap+=mMarkers[(mHead+n)%capacity].swap>=mSwap;
        }
        mApi.report(report);
    }
    void stop(const char* event)
    {
        if(!mStopped) { mStopped=true; emit(event); }
    }
    bool current()
    {
        if(mApi.currentContext()==mContext) return true;
        stop("unexpected-context-change"); return false;
    }
    void resetWindow()
    {
        const auto interval=mWindow.swapInterval; const auto mode=mWindow.mode;
        mWindow={}; mWindow.swapInterval=interval; mWindow.mode=mode;
        mWindow.maxPending=mCount; mStarted=mNow;
    }
    bool cleanup()
    {
        // Never delete a foreign context's handles or switch the current
        // context. The lifecycle hook can retry cleanup when its owner is current.
        if(mCount && (!mApi.available() || !mContext || mApi.currentContext()!=mContext))
        {
            mStopped=true;
            if(!mCleanupReported) { mCleanupReported=true; emit("cleanup-owner-not-current"); }
            return false;
        }
        for(std::size_t n=0;n<mCount;++n) mApi.deleteFence(mMarkers[(mHead+n)%capacity].sync);
        mMarkers={}; mHead=mCount=0; mContext=0;
        mCleanupReported=false; ++mGeneration;
        return true;
    }
public:
    explicit Probe(Api& api):mApi(api) {}
    bool active() const { return mRequested && !mStopped && mContext!=0; }
    std::size_t pending() const { return mCount; }
    void setEnabled(bool enabled)
    {
        if(!enabled)
        {
            if(!mRequested) return; // Steady off: no API calls, including clocks/context queries.
            if(active()) { mNow=mApi.nowMs(); emit("disabled"); }
            mRequested=false;
            if(cleanup()) { mStopped=false; mWindow={}; }
            return;
        }
        if(!mRequested)
        {
            mRequested=true; mStopped=false;
            if(mCount && !cleanup()) return;
        }
        if(mStopped) return;
        if(!mContext)
        {
            if(!mApi.available()) { stop("missing-sync-entry-points"); return; }
            mContext=mApi.currentContext();
            if(!mContext) { stop("missing-current-context"); return; }
            mFrame=mSwap=0; ++mGeneration;
            mNow=mStarted=mApi.nowMs(); mWindow={};
            mWindow.swapInterval=mApi.swapInterval(); mWindow.mode=mApi.presentationMode();
            emit("enabled");
        }
        if(!current()) return;
        ++mFrame; mNow=mApi.nowMs();
        for(std::size_t attempt=0;mCount && attempt<pollBudget;++attempt)
        {
            const auto marker=mMarkers[mHead];
            const auto completion=mApi.pollFence(marker.sync); // Flags zero, timeout zero in the real API.
            if(completion==Completion::Pending) break;
            if(completion==Completion::Failed) { stop("fence-poll-failed"); return; }
            mApi.deleteFence(marker.sync); mMarkers[mHead]={}; mHead=(mHead+1)%capacity; --mCount;
            ++mWindow.completed;
            mWindow.maxCompletionMs=std::max(mWindow.maxCompletionMs,std::max(0.,mNow-marker.started));
            mWindow.maxCompletionFrameLag=std::max(mWindow.maxCompletionFrameLag,mFrame-marker.frame);
        }
        if(mNow-mStarted>=10000.) { emit("sample"); resetWindow(); }
    }
    void markSubmitted()
    {
        if(!active()) return;
        if(!current()) return;
        if(mCount==capacity) { ++mWindow.skipped; return; }
        const auto sync=mApi.makeFence();
        if(!sync) { stop("fence-creation-failed"); return; }
        mNow=mApi.nowMs(); mMarkers[(mHead+mCount)%capacity]={sync,mFrame,mSwap,mNow};
        ++mCount; ++mWindow.inserted; mWindow.maxPending=std::max(mWindow.maxPending,mCount);
    }
    SwapTicket beginSwap()
    {
        if(!active() || !current()) return {};
        return {true,mGeneration,mApi.nowMs()};
    }
    void endSwap(const SwapTicket& ticket)
    {
        if(!ticket.valid || !active() || ticket.generation!=mGeneration || !current()) return;
        mNow=mApi.nowMs(); const double elapsed=std::max(0.,mNow-ticket.started);
        ++mSwap; ++mWindow.swapCalls; mWindow.swapTotalMs+=elapsed;
        mWindow.swapMaxMs=std::max(mWindow.swapMaxMs,elapsed);
    }
    void beforeContextChange()
    {
        if(!mContext && !mCount) { if(mRequested) mStopped=false; return; }
        if(active()) emit("context-reset");
        if(cleanup()) { mStopped=false; mWindow={}; }
    }
    void shutdown()
    {
        if(!mRequested && !mContext && !mCount) return;
        if(active()) { mNow=mApi.nowMs(); emit("shutdown"); }
        mRequested=false;
        if(cleanup()) { mStopped=false; mWindow={}; }
    }
};
}
