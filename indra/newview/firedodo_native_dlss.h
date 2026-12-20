// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Public NGX SuperSampling adapter, single thread / single DIRECT queue.
// Explicit close only: never implicitly release potentially in-flight history.
// The caller owns NGX initialization exclusively for this device, records valid
// barriers, and submits each reservation on the supplied Submission timeline.
#pragma once
#include "firedodo_native_submission.h"
#include <nvsdk_ngx.h>
#include <cmath>

namespace firedodo_native
{
struct DlssDispatch
{
    using Trace=void (*)(const char*);
    decltype(&NVSDK_NGX_D3D12_Init_with_ProjectID) initProject=nullptr;
    decltype(&NVSDK_NGX_D3D12_GetCapabilityParameters) getCapabilities=nullptr;
    decltype(&NVSDK_NGX_D3D12_CreateFeature) createFeature=nullptr;
    decltype(&NVSDK_NGX_D3D12_EvaluateFeature) evaluateFeature=nullptr;
    decltype(&NVSDK_NGX_D3D12_ReleaseFeature) releaseFeature=nullptr;
    decltype(&NVSDK_NGX_D3D12_DestroyParameters) destroyParameters=nullptr;
    decltype(&NVSDK_NGX_D3D12_Shutdown1) shutdown=nullptr;
    Trace trace=nullptr;

    bool valid() const
    {
        return initProject && getCapabilities && createFeature &&
            evaluateFeature && releaseFeature && destroyParameters && shutdown;
    }
};

enum class DlssQuality
{
    Performance,
    Balanced,
    Quality,
    UltraPerformance,
    DLAA
};

class Dlss
{
    Microsoft::WRL::ComPtr<ID3D12Device> mDevice;
    NVSDK_NGX_Parameter* mParameters=nullptr;
    NVSDK_NGX_Handle* mHandle=nullptr;
    Submission* mTimeline=nullptr;
    Config mConfig{};
    DlssQuality mQuality=DlssQuality::Performance;
    Id mLastUse=0;
    bool mInitialized=false,mAvailable=false,mEvaluated=false,mFailed=false;
    bool mAutoExposure=true;
    bool mCleanupFailed=false;
    NVSDK_NGX_Result mFirstFailure=NVSDK_NGX_Result_Success;
    NVSDK_NGX_Result mResult=NVSDK_NGX_Result_Success;
    DlssDispatch mDispatch;
    decltype(&NVSDK_NGX_D3D12_EvaluateFeature) mEvaluate=nullptr;
    HRESULT result(NVSDK_NGX_Result value)
    {
        mResult=value;
        if(!NVSDK_NGX_SUCCEED(value) && NVSDK_NGX_SUCCEED(mFirstFailure)) mFirstFailure=value;
        return NVSDK_NGX_SUCCEED(value)?S_OK:E_FAIL;
    }
    bool validList(ID3D12GraphicsCommandList* list) const
    {
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        Microsoft::WRL::ComPtr<IUnknown> actual,expected;
        return SUCCEEDED(list->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&actual)) && SUCCEEDED(mDevice.As(&expected)) && actual.Get()==expected.Get();
    }
    bool texture(ID3D12Resource* resource,Extent extent,DXGI_FORMAT format) const
    {
        if(!resource) return false;
        const auto desc=resource->GetDesc();
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        Microsoft::WRL::ComPtr<IUnknown> actual,expected;
        return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==extent.width &&
            desc.Height==extent.height && desc.DepthOrArraySize==1 && desc.MipLevels==1 &&
            desc.SampleDesc.Count==1 && desc.Format==format &&
            SUCCEEDED(resource->GetDevice(IID_PPV_ARGS(&device))) && SUCCEEDED(device.As(&actual)) &&
            SUCCEEDED(mDevice.As(&expected)) && actual.Get()==expected.Get();
    }
public:
    // Optional dispatch seam for deterministic recording-failure tests. A
    // supplied function must obey the public SDK signature/lifetime contract.
    explicit Dlss(DlssDispatch dispatch={},
                  decltype(&NVSDK_NGX_D3D12_EvaluateFeature) evaluate=nullptr)
        :mDispatch(dispatch),mEvaluate(evaluate?evaluate:dispatch.evaluateFeature) {}
    Dlss(const Dlss&)=delete;
    Dlss& operator=(const Dlss&)=delete;
    NVSDK_NGX_Result lastNgxResult() const { return mResult; }
    NVSDK_NGX_Result firstNgxFailure() const { return mFirstFailure; }
    bool failed() const { return mFailed; }
    ID3D12Device* device() const { return mDevice.Get(); }
    bool hasFeature() const { return mHandle!=nullptr; }
    bool initialized() const { return mInitialized; }
    bool ownsHistory() const { return mTimeline!=nullptr; }
    DlssQuality quality() const { return mQuality; }
    bool autoExposure() const { return mAutoExposure; }
    Id lastReservation() const { return mLastUse; }
    static int ngxQuality(DlssQuality quality)
    {
        switch(quality) {
        case DlssQuality::Performance: return NVSDK_NGX_PerfQuality_Value_MaxPerf;
        case DlssQuality::Balanced: return NVSDK_NGX_PerfQuality_Value_Balanced;
        case DlssQuality::Quality: return NVSDK_NGX_PerfQuality_Value_MaxQuality;
        case DlssQuality::UltraPerformance: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
        case DlssQuality::DLAA: return NVSDK_NGX_PerfQuality_Value_DLAA;
        }
        return -1;
    }
    static int featureFlags(bool autoExposure)
    {
        int flags=NVSDK_NGX_DLSS_Feature_Flags_IsHDR|
            NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
        if(autoExposure) flags|=NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
        return flags;
    }
    HRESULT init(ID3D12Device* device,const char* project,const char* version,
                 const wchar_t* data,const wchar_t* runtime)
    {
        if(mInitialized || mFailed) return E_UNEXPECTED;
        if(!mDispatch.valid() || !mEvaluate || !device || !project || !*project || !version || !*version || !data || !*data || !runtime || !*runtime) return E_INVALIDARG;
        const wchar_t* paths[]={runtime}; NVSDK_NGX_FeatureCommonInfo info={}; info.PathListInfo={paths,1};
        if(mDispatch.trace) mDispatch.trace("NGX Init ProjectID begin");
        HRESULT hr=result(mDispatch.initProject(project,NVSDK_NGX_ENGINE_TYPE_CUSTOM,version,
            data,device,&info,NVSDK_NGX_Version_API));
        if(mDispatch.trace) mDispatch.trace("NGX Init ProjectID end");
        if(FAILED(hr)) return hr;
        mDevice=device; mInitialized=true;
        if(mDispatch.trace) mDispatch.trace("NGX GetCapabilityParameters begin");
        hr=result(mDispatch.getCapabilities(&mParameters));
        if(mDispatch.trace) mDispatch.trace("NGX GetCapabilityParameters end");
        if(FAILED(hr)) return hr; // close() remains valid after partial initialization.
        int available=0;
        if(mDispatch.trace) mDispatch.trace("NGX SuperSampling_Available begin");
        hr=result(mParameters->Get(NVSDK_NGX_Parameter_SuperSampling_Available,&available));
        if(mDispatch.trace) mDispatch.trace("NGX SuperSampling_Available end");
        if(FAILED(hr)) return hr;
        mAvailable=available!=0;
        return mAvailable?S_OK:result(NVSDK_NGX_Result_FAIL_FeatureNotSupported);
    }
    // Reservation covers CreateFeature as well as EvaluateFeature. Timeline
    // must outlive the feature. Stopped epochs cannot create new history.
    HRESULT begin(ID3D12GraphicsCommandList* list,Config config,Submission& timeline,Id reservation,
                  DlssQuality quality=DlssQuality::Performance,bool autoExposure=true)
    {
        if(!mInitialized || !mAvailable || !mParameters || mHandle || mFailed) return E_UNEXPECTED;
        if(timeline.stopped()) return E_UNEXPECTED;
        Id completed=0;
        const int ngxMode=ngxQuality(quality);
        if(!config.valid() || !validList(list) || !reservation || reservation==invalidCompletion ||
           ngxMode<0 || (quality==DlssQuality::DLAA &&
            (config.render.width!=config.output.width || config.render.height!=config.output.height)))
            return E_INVALIDARG;
        HRESULT hr=timeline.retired(completed); if(FAILED(hr)) return hr;
        if(reservation<=completed) return E_INVALIDARG;
        mConfig=config; mQuality=quality; mTimeline=&timeline; mLastUse=reservation;
        mEvaluated=false; mAutoExposure=autoExposure;
        mParameters->Set(NVSDK_NGX_Parameter_CreationNodeMask,1u);
        mParameters->Set(NVSDK_NGX_Parameter_VisibilityNodeMask,1u);
        mParameters->Set(NVSDK_NGX_Parameter_Width,config.render.width);
        mParameters->Set(NVSDK_NGX_Parameter_Height,config.render.height);
        mParameters->Set(NVSDK_NGX_Parameter_OutWidth,config.output.width);
        mParameters->Set(NVSDK_NGX_Parameter_OutHeight,config.output.height);
        mParameters->Set(NVSDK_NGX_Parameter_PerfQualityValue,ngxMode);
        mParameters->Set(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags,
            featureFlags(autoExposure));
        hr=result(mDispatch.createFeature(list,NVSDK_NGX_Feature_SuperSampling,mParameters,&mHandle));
        if(FAILED(hr) || !mHandle) { mFailed=true; return FAILED(hr)?hr:E_FAIL; }
        return S_OK;
    }
    // Motion is unjittered previous-current in render pixels; depth is forward
    // 0..1; color/output HDR. Input SRVs/output UAV states are caller-owned.
    HRESULT evaluate(ID3D12GraphicsCommandList* list,Targets& t,Id reservation,bool reset,
                     float jitterX,float jitterY,float preExposure,float milliseconds)
    {
        if(!mHandle || mFailed || !mTimeline || mTimeline->poisoned() || mTimeline->stopped()) return E_UNEXPECTED;
        if(!validList(list) || !reservation || reservation==invalidCompletion || reservation<mLastUse ||
            (mEvaluated && reservation==mLastUse) || (!mEvaluated && !reset) ||
            !std::isfinite(jitterX) || !std::isfinite(jitterY) || !std::isfinite(preExposure) || preExposure<=0 ||
            !std::isfinite(milliseconds) || milliseconds<=0 ||
            !texture(t.color.Get(),mConfig.render,DXGI_FORMAT_R16G16B16A16_FLOAT) ||
            !texture(t.depth.Get(),mConfig.render,DXGI_FORMAT_R32_TYPELESS) ||
            !texture(t.motion.Get(),mConfig.render,DXGI_FORMAT_R32G32_FLOAT) ||
            !texture(t.resolved.Get(),mConfig.output,DXGI_FORMAT_R16G16B16A16_FLOAT)) return E_INVALIDARG;
        mLastUse=reservation;
        mParameters->Set(NVSDK_NGX_Parameter_Color,t.color.Get());
        mParameters->Set(NVSDK_NGX_Parameter_Depth,t.depth.Get());
        mParameters->Set(NVSDK_NGX_Parameter_MotionVectors,t.motion.Get());
        mParameters->Set(NVSDK_NGX_Parameter_Output,t.resolved.Get());
        mParameters->Set(NVSDK_NGX_Parameter_Reset,reset?1:0);
        mParameters->Set(NVSDK_NGX_Parameter_Jitter_Offset_X,jitterX);
        mParameters->Set(NVSDK_NGX_Parameter_Jitter_Offset_Y,jitterY);
        mParameters->Set(NVSDK_NGX_Parameter_MV_Scale_X,1.f);
        mParameters->Set(NVSDK_NGX_Parameter_MV_Scale_Y,1.f);
        mParameters->Set(NVSDK_NGX_Parameter_DLSS_Pre_Exposure,preExposure);
        mParameters->Set(NVSDK_NGX_Parameter_DLSS_Exposure_Scale,1.f);
        mParameters->Set(NVSDK_NGX_Parameter_FrameTimeDeltaInMsec,milliseconds);
        mParameters->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Width,mConfig.render.width);
        mParameters->Set(NVSDK_NGX_Parameter_DLSS_Render_Subrect_Dimensions_Height,mConfig.render.height);
        HRESULT hr=result(mEvaluate(list,mHandle,mParameters,nullptr));
        if(FAILED(hr)) mFailed=true; else mEvaluated=true;
        return hr;
    }
    HRESULT releaseRetired()
    {
        // Recording failure blocks new work, NOT cleanup after proven final
        // retirement. Cleanup failure is different: do not retry an SDK release
        // with uncertain ownership. A poisoned timeline never proves retirement.
        if(!mTimeline || mCleanupFailed || mTimeline->stopped()) return E_UNEXPECTED;
        Id completed=0; HRESULT hr=mTimeline->retired(completed); if(FAILED(hr)) return hr;
        if(completed<mLastUse) return DXGI_ERROR_WAS_STILL_DRAWING;
        if(mHandle) hr=result(mDispatch.releaseFeature(mHandle));
        if(FAILED(hr)) { mFailed=true; mCleanupFailed=true; return hr; }
        mHandle=nullptr; mTimeline=nullptr; mLastUse=0; return S_OK;
    }
    // For canceled/unsubmitted reservations: caller has permanently discarded
    // every recording for this epoch and stopped external queue consumers.
    // Do not fake retirement of a reservation that was never executed.
    HRESULT releaseStopped()
    {
        if(!mTimeline || mCleanupFailed) return E_UNEXPECTED;
        HRESULT hr=mTimeline->stoppedAndDrained(); if(FAILED(hr)) return hr;
        if(mHandle) hr=result(mDispatch.releaseFeature(mHandle));
        if(FAILED(hr)) { mFailed=true; mCleanupFailed=true; return hr; }
        mHandle=nullptr; mTimeline=nullptr; mLastUse=0; return S_OK;
    }
    HRESULT close()
    {
        if(mHandle || mTimeline) return DXGI_ERROR_WAS_STILL_DRAWING;
        if(!mInitialized || mCleanupFailed) return E_UNEXPECTED;
        if(mParameters) {
            HRESULT hr=result(mDispatch.destroyParameters(mParameters));
            if(FAILED(hr)) { mFailed=true; mCleanupFailed=true; return hr; }
            mParameters=nullptr;
        }
        HRESULT hr=result(mDispatch.shutdown(mDevice.Get()));
        if(FAILED(hr)) { mFailed=true; mCleanupFailed=true; return hr; }
        mInitialized=false; mAvailable=false; mDevice.Reset(); return S_OK;
    }
};
}
