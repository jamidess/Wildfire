// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Single-threaded, single-DIRECT-queue D3D12 submission/retirement primitives.
// No GL, D3D11, NGX, viewer globals or test assertions. Caller must drain all
// consumers before destroying these owners; poisoning never authorizes release.
// A timed-out wait can leave its event registered: retain the owner until drain
// or device teardown. Submission must outlive all associated FrameCommands.
#pragma once
#include "firedodo_native_targets.h"

namespace firedodo_native
{
class Submission
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12CommandQueue> mQueue;
    Com<ID3D12Fence> mReady,mRetired,mDrained;
    HANDLE mEvent=nullptr;
    Id mSubmitted=0,mSignaled=0;
    bool mPoisoned=false;
    bool mStopped=false;
    Id mDrainValue=0;
    HRESULT completion(ID3D12Fence* fence,Id& value)
    {
        value=0;
        if(!mQueue || mPoisoned) return E_UNEXPECTED;
        value=fence->GetCompletedValue();
        if(value==invalidCompletion) { mPoisoned=true; return DXGI_ERROR_DEVICE_REMOVED; }
        return S_OK;
    }
    HRESULT wait(ID3D12Fence* fence,Id value,Id maximum,DWORD timeout)
    {
        if(!value || value>maximum || timeout==INFINITE) return E_INVALIDARG;
        Id completed=0; HRESULT hr=completion(fence,completed);
        if(FAILED(hr) || completed>=value) return hr;
        const ULONGLONG start=GetTickCount64();
        while(GetTickCount64()-start<timeout) {
            hr=fence->SetEventOnCompletion(value,mEvent);
            if(FAILED(hr)) { mPoisoned=true; return hr; }
            const ULONGLONG elapsed=GetTickCount64()-start;
            if(elapsed>=timeout) break;
            const DWORD remaining=timeout-static_cast<DWORD>(elapsed);
            const DWORD status=WaitForSingleObject(mEvent,remaining);
            if(status==WAIT_FAILED) { mPoisoned=true; return HRESULT_FROM_WIN32(GetLastError()); }
            hr=completion(fence,completed);
            if(FAILED(hr) || completed>=value) return hr;
            if(status==WAIT_TIMEOUT) break;
        }
        return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
    }
public:
    static bool sameD3D12Device(ID3D12Device* a,ID3D12Device* b)
    {
        if(!a || !b) return false;
        if(a==b) return true;
        Com<IUnknown> unkA,unkB;
        if(SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
           SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
           unkA.Get()==unkB.Get()) return true;
        if(FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason())) return false;
        const LUID luidA=a->GetAdapterLuid();
        const LUID luidB=b->GetAdapterLuid();
        return luidA.LowPart==luidB.LowPart && luidA.HighPart==luidB.HighPart;
    }
    Submission()=default;
    Submission(const Submission&)=delete;
    Submission& operator=(const Submission&)=delete;
    ~Submission() { if(mEvent) CloseHandle(mEvent); }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue)
    {
        if(mPoisoned) return E_UNEXPECTED;
        if(!device || !queue || mQueue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> queueDevice;
        HRESULT hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice)); if(FAILED(hr)) return hr;
        if(!sameD3D12Device(device,queueDevice.Get())) return E_INVALIDARG;
        Com<ID3D12Fence> ready,retired,drained;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&ready)); if(FAILED(hr)) return hr;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&retired)); if(FAILED(hr)) return hr;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&drained)); if(FAILED(hr)) return hr;
        mEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if(!mEvent) return HRESULT_FROM_WIN32(GetLastError());
        mReady=std::move(ready); mRetired=std::move(retired); mDrained=std::move(drained); mQueue=queue; return S_OK;
    }
    // The caller reserves the corresponding FrameRing ticket before this call.
    // All lists must be closed, valid and recorded for this queue's device.
    HRESULT submit(ID3D12GraphicsCommandList* list,Id value)
    {
        if(!mQueue || mPoisoned || mStopped) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !value || value==invalidCompletion || value<=mSubmitted) return E_INVALIDARG;
        ID3D12CommandList* lists[]={list}; mQueue->ExecuteCommandLists(1,lists);
        mSubmitted=value;
        HRESULT hr=mQueue->Signal(mReady.Get(),value);
        if(FAILED(hr)) mPoisoned=true;
        return hr;
    }
    // Append a closed consumer command list to the currently submitted
    // reservation without publishing final retirement. This is the handoff
    // used by presentation/readback owners that cannot be recorded in the
    // producer list. The list must belong to this queue's device; callers may
    // append more than one consumer before finishConsumers().
    HRESULT appendConsumer(ID3D12GraphicsCommandList* list,Id value)
    {
        if(!mQueue || mPoisoned || mStopped) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !value ||
           value!=mSubmitted || value<=mSignaled) return E_INVALIDARG;
        Com<ID3D12Device> queueDevice,listDevice;
        HRESULT hr=mQueue->GetDevice(IID_PPV_ARGS(&queueDevice));
        if(SUCCEEDED(hr)) hr=list->GetDevice(IID_PPV_ARGS(&listDevice));
        if(FAILED(hr)) return hr;
        if(!sameD3D12Device(queueDevice.Get(),listDevice.Get())) return E_INVALIDARG;
        ID3D12CommandList* lists[]={list};
        mQueue->ExecuteCommandLists(1,lists);
        return S_OK;
    }
    // Call only AFTER all consumers up through value have been submitted on
    // this same queue. Ready is NOT retirement. Batched final signals allowed.
    HRESULT finishConsumers(Id value)
    {
        if(!mQueue || mPoisoned || mStopped) return E_UNEXPECTED;
        if(!value || value>mSubmitted || value<=mSignaled) return E_INVALIDARG;
        HRESULT hr=mQueue->Signal(mRetired.Get(),value);
        if(FAILED(hr)) mPoisoned=true; else mSignaled=value;
        return hr;
    }
    HRESULT ready(Id& value) { return completion(mReady.Get(),value); }
    HRESULT retired(Id& value) { return completion(mRetired.Get(),value); }
    HRESULT waitReady(Id value,DWORD timeout=5000) { return wait(mReady.Get(),value,mSubmitted,timeout); }
    HRESULT waitRetired(Id value,DWORD timeout=5000) { return wait(mRetired.Get(),value,mSignaled,timeout); }
    void poison() { mPoisoned=true; }
    bool poisoned() const { return mPoisoned; }
    bool valid() const { return mQueue && mReady && mRetired && mDrained && mEvent; }
    Id lastSubmitted() const { return mSubmitted; }
    Id lastRetirementSignal() const { return mSignaled; }
    HRESULT validateDevice(ID3D12Device* device) const
    {
        if(!device || !valid() || mPoisoned) return E_INVALIDARG;
        Com<ID3D12Device> queueDevice;
        HRESULT hr=mQueue->GetDevice(IID_PPV_ARGS(&queueDevice));
        if(FAILED(hr)) return hr;
        return sameD3D12Device(device,queueDevice.Get())?S_OK:E_INVALIDARG;
    }
    // Terminal epoch shutdown. Caller first stops ALL external queue consumers
    // and discards unsubmitted recordings; none may subsequently be executed,
    // including through another timeline or direct ExecuteCommandLists calls.
    // This separate proof covers the queue, not any unsubmitted reservation.
    HRESULT stopAndDrain(DWORD timeout=5000)
    {
        if(!mQueue || mPoisoned) return E_UNEXPECTED;
        if(timeout==INFINITE) return E_INVALIDARG;
        mStopped=true;
        if(!mDrainValue) {
            mDrainValue=1;
            HRESULT hr=mQueue->Signal(mDrained.Get(),mDrainValue);
            if(FAILED(hr)) { mPoisoned=true; return hr; }
        }
        return wait(mDrained.Get(),mDrainValue,mDrainValue,timeout);
    }
    HRESULT stoppedAndDrained()
    {
        if(!mStopped || !mDrainValue || mPoisoned) return E_UNEXPECTED;
        Id completed=0; HRESULT hr=completion(mDrained.Get(),completed); if(FAILED(hr)) return hr;
        return completed>=mDrainValue?S_OK:DXGI_ERROR_WAS_STILL_DRAWING;
    }
    bool stopped() const { return mStopped; }
};

// A scene slot's textures and recording objects share one ownership lifetime.
// Recycle assumes the prior command list ended with ALL five targets in
// COPY_SOURCE. Descriptors/readback buffers remain consumer-specific owners.
struct FrameCommands
{
    Targets targets;
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list;
private:
    Submission* mTimeline=nullptr;
    Id mLastUse=0;
    bool mRecording=false;
public:
    HRESULT create(ID3D12Device* device,Config config,ID3D12PipelineState* pipeline,bool withOptimizedClearValues = false)
    {
        if(allocator || list) return E_INVALIDARG;
        if(!device || !config.valid()) return E_INVALIDARG;
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> a;
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> l;
        HRESULT hr=device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)); if(FAILED(hr)) return hr;
        hr=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),pipeline,IID_PPV_ARGS(&l)); if(FAILED(hr)) return hr;
        hr=targets.create(device,config,withOptimizedClearValues); if(FAILED(hr)) return hr;
        allocator=std::move(a); list=std::move(l); mRecording=true; return S_OK;
    }
    HRESULT submit(Submission& timeline,Id value)
    {
        if(!mRecording || (mTimeline && mTimeline!=&timeline)) return E_UNEXPECTED;
        HRESULT hr=timeline.submit(list.Get(),value);
        if(SUCCEEDED(hr) || timeline.poisoned()) {
            // A failed signal may follow successful ExecuteCommandLists.
            // Never permit resubmitting that recording on another timeline.
            mTimeline=&timeline; mLastUse=value; mRecording=false;
        }
        return hr;
    }
    HRESULT recycle(ID3D12PipelineState* pipeline)
    {
        if(mRecording || !mTimeline || !mLastUse || mTimeline->stopped()) return E_UNEXPECTED;
        Id completed=0; HRESULT hr=mTimeline->retired(completed); if(FAILED(hr)) return hr;
        if(completed<mLastUse) return DXGI_ERROR_WAS_STILL_DRAWING;
        hr=allocator->Reset(); if(FAILED(hr)) { mTimeline->poison(); return hr; }
        hr=list->Reset(allocator.Get(),pipeline); if(FAILED(hr)) { mTimeline->poison(); return hr; }
        ID3D12Resource* textures[]={targets.color.Get(),targets.depth.Get(),targets.motion.Get(),targets.resolved.Get(),targets.finalColor.Get()};
        const D3D12_RESOURCE_STATES after[]={D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_RENDER_TARGET};
        D3D12_RESOURCE_BARRIER barriers[5]={};
        for(unsigned i=0;i<5;++i) {
            barriers[i].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barriers[i].Transition={textures[i],D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COPY_SOURCE,after[i]};
        }
        list->ResourceBarrier(5,barriers); mRecording=true; return S_OK;
    }
};
}
