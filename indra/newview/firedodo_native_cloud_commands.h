// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <limits>

namespace firedodo_native
{
// Single-threaded, one direct queue, one in-flight recording. The caller retains
// this owner AND every referenced resource until completion/device teardown.
// No destructor wait. Borrowed list/fence are for recording/reservation only:
// never close/reset/execute/signal them externally. All consumers must be in this
// list; submit signals completion immediately after it. Failure after execution
// poisons the owner and never authorizes resource release.
class CloudCommandContext
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12CommandQueue> mQueue;
    Com<ID3D12CommandAllocator> mAllocator;
    Com<ID3D12GraphicsCommandList> mList;
    Com<ID3D12Fence> mFence;
    Com<ID3D12Device> mDevice;
    UINT64 mSubmitted=0;
    bool mRecording=false,mPoisoned=false;
    HRESULT fail(HRESULT hr) { if(FAILED(hr)) mPoisoned=true; return hr; }
    static bool sameD3D12Device(ID3D12Device* a,ID3D12Device* b) {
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
public:
    CloudCommandContext()=default;
    CloudCommandContext(const CloudCommandContext&)=delete;
    CloudCommandContext& operator=(const CloudCommandContext&)=delete;
    bool created() const { return mQueue!=nullptr; }
    bool poisoned() const { return mPoisoned; }
    UINT64 submitted() const { return mSubmitted; }
    UINT64 recordingValue() const { return mRecording && !mPoisoned?mSubmitted+1:0; }
    ID3D12Fence* fence() const { return mFence.Get(); }
    ID3D12GraphicsCommandList* list() const { return mRecording && !mPoisoned?mList.Get():nullptr; }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue) {
        if(created()) return E_UNEXPECTED;
        if(!device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        Com<ID3D12Device> queueDevice;
        HRESULT hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice)); if(FAILED(hr)) return hr;
        if(!sameD3D12Device(device,queueDevice.Get())) return E_INVALIDARG;
        Com<ID3D12CommandAllocator> allocator; Com<ID3D12GraphicsCommandList> list; Com<ID3D12Fence> fence;
        hr=device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)); if(FAILED(hr)) return hr;
        hr=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list)); if(FAILED(hr)) return hr;
        hr=list->Close(); if(FAILED(hr)) return hr;
        hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)); if(FAILED(hr)) return hr;
        mAllocator=std::move(allocator); mList=std::move(list); mFence=std::move(fence);
        mDevice=device; mQueue=queue; return S_OK;
    }
    HRESULT ready() {
        if(!created() || mPoisoned || mRecording) return E_UNEXPECTED;
        const auto completed=mFence->GetCompletedValue();
        if(completed==std::numeric_limits<UINT64>::max()) return fail(DXGI_ERROR_DEVICE_REMOVED);
        return completed>=mSubmitted?S_OK:E_PENDING;
    }
    HRESULT begin(ID3D12PipelineState* pipeline=nullptr) {
        HRESULT hr=ready(); if(FAILED(hr)) return hr;
        if(mSubmitted>=std::numeric_limits<UINT64>::max()-1) return E_UNEXPECTED;
        if(pipeline) {
            Com<ID3D12Device> device;
            hr=pipeline->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
            if(!sameD3D12Device(mDevice.Get(),device.Get())) return E_INVALIDARG;
        }
        hr=mAllocator->Reset(); if(FAILED(hr)) return fail(hr);
        hr=mList->Reset(mAllocator.Get(),pipeline); if(FAILED(hr)) return fail(hr);
        mRecording=true; return S_OK;
    }
    HRESULT submit() {
        if(!mRecording || mPoisoned) return E_UNEXPECTED;
        HRESULT hr=mList->Close(); if(FAILED(hr)) return fail(hr);
        mRecording=false; ++mSubmitted;
        ID3D12CommandList* lists[]={mList.Get()}; mQueue->ExecuteCommandLists(1,lists);
        return fail(mQueue->Signal(mFence.Get(),mSubmitted));
    }
    // Optional bounded CPU wait for offline consumers. Polling avoids event
    // registrations surviving timeout; native live rendering can use ready().
    HRESULT wait(DWORD timeout=5000) {
        if(timeout==INFINITE) return E_INVALIDARG;
        const auto start=GetTickCount64();
        for(;;) {
            const HRESULT hr=ready(); if(hr!=E_PENDING) return hr;
            if(GetTickCount64()-start>=timeout) return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
            Sleep(1);
        }
    }
};
}
