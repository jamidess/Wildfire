// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_cloud_scene.h"
#include <array>
#include <limits>
#include <wrl/client.h>

namespace firedodo_native
{
class CloudSceneQueue;
struct CloudSceneSubmission
{
    const CloudSceneQueue* owner=nullptr;
    Ticket scene;
    Id generation=0;
    unsigned slot=0;
    Frame frame{};
    Extent extent{};
    std::uint32_t coverage=0;
    bool typed=false;
};

struct SpecialSceneRecording
{
    CloudSceneSubmission submission{};
    ID3D12GraphicsCommandList* commands=nullptr;
    ID3D12Resource* finalColor=nullptr;
    ID3D12Resource* depth=nullptr;
    ID3D12Resource* motion=nullptr;
    bool valid() const
    {
        return submission.owner && submission.generation && submission.frame.valid() &&
            submission.extent.valid() && commands && finalColor && depth && motion;
    }
};

// Three reusable direct-command-list slots feeding one CloudSceneRing on one
// queue and one monotonic fence. Snapshot lifetime remains with the caller
// through ready()/wait(). release() only releases this admission ticket; all
// GPU resources stay owned by the queue/ring until their fence has retired.
class CloudSceneQueue
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    enum class Phase { Unused, Free, Recording, Submitted, Complete };
    struct Slot
    {
        Com<ID3D12CommandAllocator> allocator;
        Com<ID3D12GraphicsCommandList> list;
        CloudSceneSubmission ticket;
        Id signal=0;
        Phase phase=Phase::Unused;
    };
    Com<ID3D12CommandQueue> mQueue;
    Com<ID3D12Fence> mFence;
    Com<IUnknown> mDeviceIdentity;
    CloudSceneRing mScene;
    std::array<Slot,FrameRing::capacity> mSlots;
    unsigned mCount=0,mCursor=0,mInFlight=0;
    Id mGeneration=0,mNextSubmit=1,mLastAcceptedFrame=0,mLastSignal=0,mCompleted=0;
    bool mPoisoned=false;

    Slot* find(CloudSceneSubmission ticket)
    {
        if(mPoisoned || ticket.owner!=this || !ticket.generation || ticket.slot>=mCount) return nullptr;
        auto& slot=mSlots[ticket.slot];
        return slot.phase!=Phase::Free && slot.phase!=Phase::Unused &&
            slot.ticket.generation==ticket.generation &&
            slot.ticket.scene.generation==ticket.scene.generation ? &slot : nullptr;
    }
    const Slot* find(CloudSceneSubmission ticket) const
    { return const_cast<CloudSceneQueue*>(this)->find(ticket); }
    HRESULT fail(HRESULT hr)
    {
        if(FAILED(hr)) { mPoisoned=true; mScene.poison(); }
        return hr;
    }
    HRESULT update()
    {
        if(!mCount || mPoisoned) return E_UNEXPECTED;
        const Id completed=mFence->GetCompletedValue();
        if(completed==invalidCompletion) return fail(DXGI_ERROR_DEVICE_REMOVED);
        if(completed<mCompleted || completed>mLastSignal) return fail(E_UNEXPECTED);
        if(completed==mCompleted) return S_OK;
        if(FAILED(mScene.retire(reinterpret_cast<Id>(mFence.Get()),completed))) return fail(E_UNEXPECTED);
        mCompleted=completed;
        for(unsigned n=0;n<mCount;++n)
            if(mSlots[n].phase==Phase::Submitted && mSlots[n].signal<=completed)
                mSlots[n].phase=Phase::Complete;
        return S_OK;
    }
public:
    CloudSceneQueue()=default;
    CloudSceneQueue(const CloudSceneQueue&)=delete;
    CloudSceneQueue& operator=(const CloudSceneQueue&)=delete;

    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,Config config,unsigned slots)
    {
        if(mCount || mQueue) return E_UNEXPECTED;
        if(!device || !queue || !slots || slots>FrameRing::capacity ||
            queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> queueDevice; Com<IUnknown> expected,actual;
        HRESULT hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice));
        if(SUCCEEDED(hr)) hr=device->QueryInterface(IID_PPV_ARGS(&expected));
        if(SUCCEEDED(hr)) hr=queueDevice.As(&actual);
        if(FAILED(hr)) return hr;
        if(expected.Get()!=actual.Get()) return E_INVALIDARG;
        Com<ID3D12Fence> fence;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence));
        if(FAILED(hr)) return hr;
        std::array<Slot,FrameRing::capacity> candidates;
        for(unsigned n=0;n<slots;++n) {
            hr=device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&candidates[n].allocator));
            if(SUCCEEDED(hr)) hr=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,
                candidates[n].allocator.Get(),nullptr,IID_PPV_ARGS(&candidates[n].list));
            if(SUCCEEDED(hr)) hr=candidates[n].list->Close();
            if(FAILED(hr)) return hr;
            candidates[n].phase=Phase::Free;
        }
        hr=mScene.create(device,config,slots,reinterpret_cast<Id>(this),reinterpret_cast<Id>(fence.Get()));
        if(FAILED(hr)) return hr;
        mSlots=std::move(candidates); mFence=std::move(fence);
        mDeviceIdentity=std::move(expected); mQueue=queue; mCount=slots; return S_OK;
    }

    HRESULT begin(const CloudOutputSnapshot& snapshot,Frame frame,CloudSceneSubmission& ticket)
    {
        const CloudOutputSnapshot* layers[]={&snapshot};
        return begin(layers,1,frame,ticket);
    }

    HRESULT begin(const SpecialSceneInput& input,CloudSceneSubmission& ticket)
    {
        if(!input.valid()) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        const HRESULT hr=begin(input.snapshots(),input.count(),input.frame(),ticket,kinds.data());
        if(SUCCEEDED(hr))
        {
            auto* slot=find(ticket);
            if(!slot) { ticket={}; return fail(E_UNEXPECTED); }
            ticket.coverage=input.coverage(); ticket.typed=true;
            slot->ticket=ticket;
        }
        return hr;
    }

    HRESULT begin(const SpecialSceneInput& input,const TerrainLitSceneInput& terrain,
        CloudSceneSubmission& ticket)
    {
        if(!input.valid() || !terrain.valid() ||
           input.frame().number!=terrain.frame().number ||
           input.extent().width!=terrain.extent().width ||
           input.extent().height!=terrain.extent().height) { ticket={}; return E_INVALIDARG; }
        std::array<SpecialSourceKind,SpecialSceneInput::capacity> kinds{};
        for(unsigned n=0;n<input.count();++n) kinds[n]=input.layer(n).kind;
        const HRESULT hr=begin(input.snapshots(),input.count(),input.frame(),ticket,kinds.data(),
            &terrain);
        if(SUCCEEDED(hr))
        {
            auto* slot=find(ticket);
            if(!slot) { ticket={}; return fail(E_UNEXPECTED); }
            ticket.coverage=input.coverage()|terrain.coverage(); ticket.typed=true;
            slot->ticket=ticket;
        }
        return hr;
    }

    HRESULT begin(const CloudOutputSnapshot* const* layers,unsigned layerCount,Frame frame,
        CloudSceneSubmission& ticket,const SpecialSourceKind* kinds=nullptr,
        const TerrainLitSceneInput* terrain=nullptr)
    {
        ticket={};
        if(!mCount || mPoisoned) return E_UNEXPECTED;
        HRESULT hr=update(); if(FAILED(hr)) return hr;
        if(!frame.valid() || frame.number<=mLastAcceptedFrame ||
            (mLastAcceptedFrame && frame.reset==Reset::None && frame.previous!=mLastAcceptedFrame) ||
            mGeneration==invalidCompletion-1) return E_INVALIDARG;
        unsigned chosen=mCount;
        for(unsigned n=0;n<mCount;++n) {
            const unsigned index=(mCursor+n)%mCount;
            if(mSlots[index].phase==Phase::Free) { chosen=index; break; }
        }
        if(chosen==mCount) return E_PENDING;
        auto& slot=mSlots[chosen];
        hr=slot.allocator->Reset();
        if(SUCCEEDED(hr)) hr=slot.list->Reset(slot.allocator.Get(),nullptr);
        if(FAILED(hr)) return fail(hr);
        Ticket scene;
        hr=kinds?(terrain?
            mScene.recordTyped(chosen,slot.list.Get(),layers,kinds,layerCount,frame,*terrain,scene):
            mScene.recordTyped(chosen,slot.list.Get(),layers,kinds,layerCount,frame,scene)):
            mScene.record(chosen,slot.list.Get(),layers,layerCount,frame,scene);
        if(FAILED(hr)) return mScene.poisoned()?fail(hr):hr;
        slot.phase=Phase::Recording;
        const auto desc=layers[0]->resource(3)->GetDesc();
        slot.ticket={this,scene,++mGeneration,chosen,frame,
            {static_cast<unsigned>(desc.Width),desc.Height},0,false};
        mLastAcceptedFrame=frame.number; mCursor=(chosen+1)%mCount; ++mInFlight;
        ticket=slot.ticket; return S_OK;
    }
    ID3D12GraphicsCommandList* commands(CloudSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?slot->list.Get():nullptr;
    }
    ID3D12Resource* finalColor(CloudSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mScene.finalColor(ticket.scene):nullptr;
    }
    ID3D12Resource* depth(CloudSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mScene.depth(ticket.scene):nullptr;
    }
    ID3D12Resource* motion(CloudSceneSubmission ticket) const
    {
        const auto* slot=find(ticket);
        return slot && slot->phase==Phase::Recording?mScene.motion(ticket.scene):nullptr;
    }
    HRESULT recording(CloudSceneSubmission ticket,SpecialSceneRecording& output) const
    {
        output={};
        const auto* slot=find(ticket);
        if(!slot) return E_INVALIDARG;
        if(slot->phase!=Phase::Recording) return E_PENDING;
        output={slot->ticket,slot->list.Get(),mScene.finalColor(ticket.scene),
            mScene.depth(ticket.scene),mScene.motion(ticket.scene)};
        if(!output.valid()) { output={}; return E_UNEXPECTED; }
        return S_OK;
    }
    HRESULT submit(CloudSceneSubmission ticket)
    {
        auto* slot=find(ticket);
        if(!slot || slot->phase!=Phase::Recording) return E_INVALIDARG;
        if(ticket.generation!=mNextSubmit) return E_PENDING;
        HRESULT hr=slot->list->Close();
        if(FAILED(hr)) return fail(hr);
        if(mLastSignal==invalidCompletion-1) return fail(E_UNEXPECTED);
        const Id signal=mLastSignal+1;
        hr=mScene.seal(ticket.scene,signal);
        if(FAILED(hr)) return fail(hr);
        ID3D12CommandList* lists[]={slot->list.Get()};
        mQueue->ExecuteCommandLists(1,lists);
        hr=mQueue->Signal(mFence.Get(),signal);
        if(FAILED(hr)) return fail(hr);
        slot->signal=signal; slot->phase=Phase::Submitted;
        mLastSignal=signal; ++mNextSubmit; return S_OK;
    }
    HRESULT ready(CloudSceneSubmission ticket)
    {
        auto* slot=find(ticket);
        if(!slot || (slot->phase!=Phase::Submitted && slot->phase!=Phase::Complete)) return E_INVALIDARG;
        HRESULT hr=update(); if(FAILED(hr)) return hr;
        return slot->phase==Phase::Complete?S_OK:E_PENDING;
    }
    HRESULT wait(CloudSceneSubmission ticket,DWORD timeout=5000)
    {
        if(timeout==INFINITE) return E_INVALIDARG;
        const auto start=GetTickCount64();
        for(;;) {
            const HRESULT hr=ready(ticket);
            if(hr!=E_PENDING) return hr;
            if(GetTickCount64()-start>=timeout) return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
            Sleep(1);
        }
    }
    HRESULT release(CloudSceneSubmission ticket)
    {
        auto* slot=find(ticket); if(!slot) return E_INVALIDARG;
        const HRESULT hr=ready(ticket); if(FAILED(hr)) return hr;
        *slot=Slot{std::move(slot->allocator),std::move(slot->list),{},0,Phase::Free};
        --mInFlight; return S_OK;
    }
    ID3D12Fence* fence() const { return mFence.Get(); }
    void poison() { mPoisoned=true; mScene.poison(); }
    bool poisoned() const { return mPoisoned || mScene.poisoned(); }
    unsigned inFlight() const { return mInFlight; }
};
}
