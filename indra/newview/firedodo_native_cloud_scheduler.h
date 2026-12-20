// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_frame.h"
#include "firedodo_native_cloud_ring.h"

namespace firedodo_native
{
class CloudFrameScheduler;
struct CloudFrameTicket
{
    const CloudFrameScheduler* owner=nullptr;
    std::uint64_t generation=0;
    unsigned slot=0;
    Id frame=0;
};

// Ordered admission for owned cloud snapshots. The scheduler chooses a free
// renderer slot, but does not present, compose or own whole-frame history.
// Successful begin has no cancellation path: append consumers, submit in
// admission order, wait/poll, then release.
class CloudFrameScheduler
{
    enum class Phase { Free, Recording, Submitted, Complete };
    struct Slot
    {
        CloudRenderTicket render;
        Phase phase=Phase::Free;
        std::uint64_t generation=0,order=0;
        Id frame=0;
    };
    CloudRendererRing mRing;
    std::array<Slot,CloudRendererRing::capacity> mSlots{};
    unsigned mCount=0,mCursor=0,mInFlight=0;
    std::uint64_t mGeneration=0,mAcceptedOrder=0,mNextSubmitOrder=1;
    Id mLastAcceptedFrame=0,mLastSubmittedFrame=0;
    bool mPoisoned=false;

    Slot* find(CloudFrameTicket ticket)
    {
        if(mPoisoned || ticket.owner!=this || !ticket.generation || ticket.slot>=mCount) return nullptr;
        auto& slot=mSlots[ticket.slot];
        return slot.phase!=Phase::Free && slot.generation==ticket.generation &&
            slot.frame==ticket.frame?&slot:nullptr;
    }
    const Slot* find(CloudFrameTicket ticket) const
    { return const_cast<CloudFrameScheduler*>(this)->find(ticket); }
public:
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,unsigned slots,
        const CloudPipelineConfig& config,const SkyTextureSnapshot& current,const SkyTextureSnapshot& next)
    {
        if(mCount || mPoisoned) return E_UNEXPECTED;
        const HRESULT hr=mRing.create(device,queue,slots,config,current,next);
        if(FAILED(hr)) return hr;
        mCount=slots; return S_OK;
    }
    HRESULT begin(const CloudFrameSnapshot& frame,CloudFrameTicket& ticket)
    {
        ticket={};
        if(!mCount || mPoisoned) return E_UNEXPECTED;
        if(!frame.frame || !frame.geometryRevision || frame.frame<=mLastAcceptedFrame ||
            mGeneration==std::numeric_limits<std::uint64_t>::max()-1 ||
            mAcceptedOrder==std::numeric_limits<std::uint64_t>::max()-1) return E_INVALIDARG;
        unsigned chosen=mCount;
        for(unsigned n=0;n<mCount;++n) {
            const unsigned index=(mCursor+n)%mCount;
            if(mSlots[index].phase==Phase::Free) { chosen=index; break; }
        }
        if(chosen==mCount) return E_PENDING;
        CloudRenderTicket render;
        const HRESULT hr=mRing.begin(chosen,frame.view,frame.current,frame.next,frame.dome,frame.uniforms,render);
        if(FAILED(hr)) {
            // Invalid input is retryable and the renderer validates it before
            // recording. Any other disagreement makes ownership uncertain.
            if(hr!=E_INVALIDARG) mPoisoned=true;
            return hr;
        }
        auto& slot=mSlots[chosen];
        slot.render=render; slot.phase=Phase::Recording;
        slot.generation=++mGeneration; slot.order=++mAcceptedOrder; slot.frame=frame.frame;
        mLastAcceptedFrame=frame.frame; mCursor=(chosen+1)%mCount; ++mInFlight;
        ticket={this,slot.generation,chosen,slot.frame}; return S_OK;
    }
    ID3D12GraphicsCommandList* consumerCommands(CloudFrameTicket ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mRing.consumerCommands(slot->render):nullptr;
    }
    ID3D12Resource* output(CloudFrameTicket ticket,unsigned plane) const
    {
        const auto* slot=find(ticket);
        return slot?mRing.output(slot->render,plane):nullptr;
    }
    HRESULT submit(CloudFrameTicket ticket)
    {
        auto* slot=find(ticket);
        if(!slot || slot->phase!=Phase::Recording) return E_INVALIDARG;
        if(slot->order!=mNextSubmitOrder) return E_PENDING;
        const HRESULT hr=mRing.submit(slot->render);
        if(FAILED(hr)) { mPoisoned=true; return hr; }
        slot->phase=Phase::Submitted; ++mNextSubmitOrder; mLastSubmittedFrame=slot->frame;
        return S_OK;
    }
    HRESULT ready(CloudFrameTicket ticket)
    {
        auto* slot=find(ticket);
        if(!slot || (slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)) return E_INVALIDARG;
        if(slot->phase==Phase::Complete) return S_OK;
        const HRESULT hr=mRing.ready(slot->render);
        if(SUCCEEDED(hr)) slot->phase=Phase::Complete;
        else if(hr!=E_PENDING) mPoisoned=true;
        return hr;
    }
    HRESULT wait(CloudFrameTicket ticket,DWORD timeout=5000)
    {
        auto* slot=find(ticket);
        if(!slot || (slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)) return E_INVALIDARG;
        if(slot->phase==Phase::Complete) return S_OK;
        const HRESULT hr=mRing.wait(slot->render,timeout);
        if(SUCCEEDED(hr)) slot->phase=Phase::Complete;
        else if(hr!=HRESULT_FROM_WIN32(WAIT_TIMEOUT)) mPoisoned=true;
        return hr;
    }
    HRESULT release(CloudFrameTicket ticket)
    {
        auto* slot=find(ticket); if(!slot) return E_INVALIDARG;
        const HRESULT completed=ready(ticket); if(FAILED(completed)) return completed;
        const HRESULT hr=mRing.release(slot->render);
        if(FAILED(hr)) { mPoisoned=true; return hr; }
        *slot={}; --mInFlight; return S_OK;
    }
    bool poisoned() const { return mPoisoned; }
    unsigned inFlight() const { return mInFlight; }
    Id lastAcceptedFrame() const { return mLastAcceptedFrame; }
    Id lastSubmittedFrame() const { return mLastSubmittedFrame; }
};
}
