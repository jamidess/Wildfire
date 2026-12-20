// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Explicit single-threaded owner for a native device/queue/NGX session.
// Call close before destruction. On timeout/failure retain this entire owner;
// its destructor is not a GPU drain or a device-loss recovery mechanism.
#pragma once
#include "firedodo_native_submission.h"
#include "firedodo_ngx_ownership.h"
#include <memory>

#ifndef FIREDODO_HAS_NVIDIA_NGX_SDK
#  if defined(__has_include) && __has_include(<nvsdk_ngx.h>) && __has_include(<nvsdk_ngx_defs.h>) && __has_include(<nvsdk_ngx_params.h>)
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 1
#  else
#    define FIREDODO_HAS_NVIDIA_NGX_SDK 0
#  endif
#endif

#if FIREDODO_HAS_NVIDIA_NGX_SDK
#include "firedodo_native_dlss.h"

namespace firedodo_native
{
class Session
{
    Microsoft::WRL::ComPtr<ID3D12Device> mDevice;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> mQueue;
    std::unique_ptr<Submission> mEpoch;
    Dlss mDlss;
    NgxOwnership* mOwnership=nullptr;
    NgxLease mLease;
    bool mOpened=false,mEpochUsed=false,mClosing=false,mClosed=false;
public:
    explicit Session(DlssDispatch dispatch={},
                     decltype(&NVSDK_NGX_D3D12_EvaluateFeature) evaluate=nullptr)
        :mDlss(dispatch,evaluate) {}
    Session(const Session&)=delete;
    Session& operator=(const Session&)=delete;
    // Adopt strong references to a matching DIRECT queue/device only while the
    // caller holds the exclusive native-D3D12 NGX lease. The caller retains
    // that lease until successful close proves this session drained/cleaned.
    HRESULT open(ID3D12Device* device,ID3D12CommandQueue* queue,
                 NgxOwnership& ownership,NgxLease lease,const char* project,
                 const char* version,const wchar_t* data,const wchar_t* runtime)
    {
        if(mOpened || mClosing || mClosed) return E_UNEXPECTED;
        if(lease.owner!=NgxOwner::NativeD3D12 || !ownership.owns(lease))
            return E_ACCESSDENIED;
        auto epoch=std::make_unique<Submission>();
        HRESULT hr=epoch->create(device,queue); if(FAILED(hr)) return hr;
        mDevice=device; mQueue=queue; mEpoch=std::move(epoch);
        mOwnership=&ownership; mLease=lease; mOpened=true;
        hr=mDlss.init(device,project,version,data,runtime);
        if(FAILED(hr)) mClosing=true; // partial NGX initialization needs close.
        return hr;
    }
    // Previous epoch's slots/recordings must already be destroyed by caller.
    // Returned borrow is valid only until next beginEpoch or successful close.
    HRESULT beginEpoch(Submission*& output)
    {
        output=nullptr;
        if(!mOpened || mClosing || mClosed || !mOwnership ||
           !mOwnership->owns(mLease) || mDlss.failed() || mDlss.ownsHistory())
            return E_UNEXPECTED;
        if(mEpochUsed) {
            HRESULT hr=mEpoch->stoppedAndDrained(); if(FAILED(hr)) return hr;
            auto next=std::make_unique<Submission>();
            hr=next->create(mDevice.Get(),mQueue.Get()); if(FAILED(hr)) return hr;
            mEpoch=std::move(next);
        }
        mEpochUsed=true; output=mEpoch.get(); return S_OK;
    }
    Dlss& dlss() { return mDlss; } // Low-level recording API; use owned epoch only.
    bool opened() const { return mOpened; }
    ID3D12Device* device() const { return mDevice.Get(); }
    ID3D12CommandQueue* queue() const { return mQueue.Get(); }
    // Stop ALL external queue producers and discard unsubmitted recordings
    // before calling. Timeout keeps ownership and allows retry, not new frames.
    HRESULT close(DWORD timeout=5000)
    {
        if(mClosed) return S_OK;
        if(!mOpened) return E_UNEXPECTED;
        if(timeout==INFINITE) return E_INVALIDARG;
        if(!mOwnership || !mOwnership->owns(mLease)) return E_ACCESSDENIED;
        mClosing=true;
        HRESULT hr=mEpoch->stopAndDrain(timeout); if(FAILED(hr)) return hr;
        if(mDlss.ownsHistory()) { hr=mDlss.releaseStopped(); if(FAILED(hr)) return hr; }
        if(mDlss.initialized()) { hr=mDlss.close(); if(FAILED(hr)) return hr; }
        mEpoch.reset(); mQueue.Reset(); mDevice.Reset();
        mOwnership=nullptr; mLease={}; mClosed=true;
        return S_OK;
    }
};
}
#endif
