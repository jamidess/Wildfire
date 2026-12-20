// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native whole-frame SceneResolver backed only by public D3D12 DLSS.
// Ownership of the Dlss adapter and Submission epoch remains with the caller.
#pragma once
#include "firedodo_native_dlss.h"
#include "firedodo_native_scene_resolve.h"
#include "firedodo_native_scene_preprocess.h"

namespace firedodo_native
{
class DlssSceneResolver final : public SceneResolver
{
    Dlss* mDlss=nullptr;
    Submission* mTimeline=nullptr;
    Config mConfig{};
    DlssQuality mQuality=DlssQuality::Performance;
    float mMilliseconds=0;
    SceneColorPreprocessor mPreprocessor;
    bool mPreClamp=false;
    bool mAutoExposure=true;
    bool mBegan=false;
    bool mFailed=false;
public:
    HRESULT create(Dlss& dlss,Submission& timeline,Config config,float milliseconds,
        DlssQuality quality=DlssQuality::Performance,bool preClamp=false,
        bool autoExposure=true,
        SceneColorPreparation preparation=SceneColorPreparation::Clamp,
        float skyHdrScale=1.f)
    {
        if(mDlss || mFailed) return E_UNEXPECTED;
        if(!dlss.initialized() || dlss.ownsHistory() || timeline.stopped() ||
           !config.valid() || Dlss::ngxQuality(quality)<0 ||
           (quality==DlssQuality::DLAA && (config.render.width!=config.output.width ||
            config.render.height!=config.output.height)) ||
           !std::isfinite(milliseconds) || milliseconds<=0) return E_INVALIDARG;
        if(preClamp) {
            const HRESULT prepared=mPreprocessor.create(dlss.device(),config.render,
                preparation,skyHdrScale);
            if(FAILED(prepared)) return prepared;
        }
        mDlss=&dlss; mTimeline=&timeline; mConfig=config; mQuality=quality;
        mPreClamp=preClamp; mAutoExposure=autoExposure;
        mMilliseconds=milliseconds;
        return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,Targets& targets,
        Config config,Frame frame,Id reservation) override
    {
        if(!mDlss || !mTimeline || mFailed) return E_UNEXPECTED;
        if(!list || !frame.valid() || !reservation || reservation==invalidCompletion ||
           config.render.width!=mConfig.render.width || config.render.height!=mConfig.render.height ||
           config.output.width!=mConfig.output.width || config.output.height!=mConfig.output.height)
            return E_INVALIDARG;
        HRESULT hr=S_OK;
        if(!mBegan) {
            hr=mDlss->begin(list,mConfig,*mTimeline,reservation,mQuality,mAutoExposure);
            if(SUCCEEDED(hr)) mBegan=true;
        }
        ID3D12Resource* prepared=nullptr;
        Targets proxy;
        Targets* evaluated=&targets;
        if(SUCCEEDED(hr) && mPreClamp) {
            hr=mPreprocessor.recordBefore(list,targets.color.Get(),reservation,prepared);
            if(SUCCEEDED(hr)) {
                proxy.color=prepared; proxy.depth=targets.depth; proxy.motion=targets.motion;
                proxy.resolved=targets.resolved; proxy.finalColor=targets.finalColor;
                evaluated=&proxy;
            }
        }
        if(SUCCEEDED(hr)) hr=mDlss->evaluate(list,*evaluated,reservation,
            frame.reset!=Reset::None,frame.jitterX,frame.jitterY,frame.preExposure,mMilliseconds);
        if(prepared) {
            const HRESULT restored=mPreprocessor.recordAfter(list,reservation,prepared);
            if(SUCCEEDED(hr)) hr=restored;
        }
        if(FAILED(hr)) mFailed=true;
        return hr;
    }

    bool began() const { return mBegan; }
    bool failed() const { return mFailed; }
    bool autoExposure() const { return mAutoExposure; }
};
}
