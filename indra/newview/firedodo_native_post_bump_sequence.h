// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_fullbright_shiny_scene.h"
#include "firedodo_native_post_bump_scene.h"
#include "firedodo_native_fullbright_scene.h"
#include <array>

namespace firedodo_native
{
// Borrowed immutable recorders remain owned by the bridge until its scene
// fence retires. Ordinary Fullbright precedes the BUMP pool, whose static
// shiny/emboss and weighted shiny/emboss retain their original interleave.
// Fullbright alpha mask follows that pool, before glow/haze/water.
class PostDeferredBumpSequence final:public AlphaSceneRecording
{
    FullbrightShinySceneRecorder* mShiny=nullptr;
    PostBumpSceneRecorder* mBump=nullptr;
    FullbrightSceneRecorder* mBase=nullptr;
    FullbrightSceneRecorder* mMask=nullptr;
    struct Run { AlphaSceneRecording* recorder=nullptr; std::size_t first=0,count=0; };
    std::array<Run,6> mRuns{};
    Id mFrame=0;
    Extent mExtent{};
    std::size_t mDraws=0;
    bool mCreated=false,mRecorded=false,mPoisoned=false;
public:
    HRESULT create(FullbrightShinySceneRecorder* shiny,PostBumpSceneRecorder* bump,
        FullbrightSceneRecorder* base=nullptr,FullbrightSceneRecorder* mask=nullptr)
    {
        if(mCreated) return E_UNEXPECTED;
        if(!shiny && !bump && !base && !mask) return E_INVALIDARG;
        if(base && base==mask) return E_INVALIDARG;
        AlphaSceneRecording* first=base?static_cast<AlphaSceneRecording*>(base):
            shiny?static_cast<AlphaSceneRecording*>(shiny):bump?static_cast<AlphaSceneRecording*>(bump):mask;
        if(!first->ready() || first->recorded() || !first->frame() || !first->drawCount()) return E_INVALIDARG;
        const auto dimensions=first->extent();
        for(auto* child:{static_cast<AlphaSceneRecording*>(shiny),static_cast<AlphaSceneRecording*>(bump),
            static_cast<AlphaSceneRecording*>(base),static_cast<AlphaSceneRecording*>(mask)})
            if(child && (!child->ready() || child->recorded() || !child->drawCount() ||
                child->frame()!=first->frame() || child->extent().width!=dimensions.width ||
                child->extent().height!=dimensions.height)) return E_INVALIDARG;
        if((shiny && shiny->riggedCount()>shiny->drawCount()) ||
           (bump && bump->riggedCount()>bump->drawCount())) return E_INVALIDARG;
        if((base && base->maskCount()) || (mask && mask->maskCount()!=mask->drawCount())) return E_INVALIDARG;
        const auto staticShiny=shiny?shiny->drawCount()-shiny->riggedCount():0;
        const auto staticBump=bump?bump->drawCount()-bump->riggedCount():0;
        mRuns={{{base,0,base?base->drawCount():0},{shiny,0,staticShiny},{bump,0,staticBump},
            {shiny,staticShiny,shiny?shiny->riggedCount():0},
            {bump,staticBump,bump?bump->riggedCount():0},{mask,0,mask?mask->drawCount():0}}};
        mShiny=shiny; mBump=bump; mBase=base; mMask=mask; mFrame=first->frame(); mExtent=dimensions;
        mDraws=(shiny?shiny->drawCount():0)+(bump?bump->drawCount():0)+
            (base?base->drawCount():0)+(mask?mask->drawCount():0);
        mCreated=true; return S_OK;
    }
    bool ready() const override {
        return mCreated && !mPoisoned && (!mShiny || mShiny->ready()) && (!mBump || mBump->ready()) &&
            (!mBase || mBase->ready()) && (!mMask || mMask->ready());
    }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override {
        return device && mCreated && (!mShiny || mShiny->matchesDevice(device)) &&
            (!mBump || mBump->matchesDevice(device)) && (!mBase || mBase->matchesDevice(device)) &&
            (!mMask || mMask->matchesDevice(device));
    }
    Id frame() const override { return mFrame; }
    Extent extent() const override { return mExtent; }
    std::size_t drawCount() const override { return mDraws; }
    std::size_t fullbrightCount() const override {
        return (mShiny?mShiny->fullbrightCount():0)+(mBump?mBump->fullbrightCount():0)+
            (mBase?mBase->fullbrightCount():0)+(mMask?mMask->fullbrightCount():0);
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height) override
    {
        if(!ready() || mRecorded || (mShiny && mShiny->recorded()) || (mBump && mBump->recorded()) ||
           (mBase && mBase->recorded()) || (mMask && mMask->recorded()))
            return E_UNEXPECTED;
        HRESULT hr=mBase?mBase->validateRecordTargets(list,color,depth,width,height):S_OK;
        if(SUCCEEDED(hr) && mShiny) hr=mShiny->validateRecordTargets(list,color,depth,width,height);
        if(SUCCEEDED(hr) && mBump) hr=mBump->validateRecordTargets(list,color,depth,width,height);
        if(SUCCEEDED(hr) && mMask) hr=mMask->validateRecordTargets(list,color,depth,width,height);
        if(FAILED(hr)) return hr;
        mRecorded=true;
        for(const auto& run:mRuns) if(run.count) {
            hr=run.recorder->recordRange(list,color,depth,width,height,run.first,run.count);
            if(FAILED(hr)) { mPoisoned=true; return hr; }
        }
        return S_OK;
    }
    // The scene queue consumes this entire source sequence in one stage.
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,ID3D12Resource* depth,
        std::uint32_t width,std::uint32_t height,std::size_t first,std::size_t count) override
    {
        if(first || count!=mDraws || !count) return E_INVALIDARG;
        return record(list,color,depth,width,height);
    }
};
}
