// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <atomic>
#include "firedodo_water_normal_frame_diagnostic.h"
#include "firedodo_native_cloud_readback.h"
#include "firedodo_water_observer_drift.h"

namespace firedodo_native {
// Fixed diagnostic sequence. No arbitrary runtime mask and no stage admission.
inline WaterObserverCompileControl waterObserverValueMode(unsigned ordinal) {
    const std::array<WaterObserverCompileControl,8> modes{{
        WaterObserverCompileControl::ZeroExportEarly,WaterObserverCompileControl::ReferenceObservation,
        WaterObserverCompileControl::WarpObservation,WaterObserverCompileControl::DepthObservation,
        WaterObserverCompileControl::GuardObservation,WaterObserverCompileControl::DispersionObservation,
        WaterObserverCompileControl::FullObservation,WaterObserverCompileControl::FullObservation}};
    return ordinal<modes.size()?modes[ordinal]:static_cast<WaterObserverCompileControl>(4);
}
struct WaterObserverValuePrerequisites {
    bool rowColorSafe=false,rowColorCopied=false,originalObserverSafe=false;
    bool refractionRestoreExact=false,originalControlRestoreExact=false,rowControlRestoreExact=false;
    bool requestsValid=false,submitted=false,uncertain=false;
    bool eligible() const {
        return rowColorSafe && rowColorCopied && originalObserverSafe && refractionRestoreExact &&
            originalControlRestoreExact && rowControlRestoreExact && requestsValid && !submitted && !uncertain;
    }
};
struct WaterObserverValueState {
    HRESULT hr=E_UNEXPECTED;
    const char* operation="not-attempted";
    bool attempted=false,retired=false,retained=false,readable=false;
    unsigned originalNineBits=0;
    bool exactOriginal() const {
        return attempted && SUCCEEDED(hr) && retired && retained && readable && originalNineBits==511;
    }
};
struct WaterObserverValueObservation {
    WaterObserverValueState phase,restore;
    WaterObserverDrift drift;
    unsigned mainReadBits=0,mainExactBits=0,repeatNineBits=0;
    bool publicationDeniedBefore=false,publicationDeniedAfter=false;
};
struct WaterObserverValueResult {
    // Do not enlarge the existing measure call's stack before D3DCompile. The
    // bounded point receipts are allocated only after eligibility is established.
    std::vector<WaterObserverValueObservation> observations;
    bool requested=false,complete=false;
    unsigned completed=0;
    bool restoresExact() const {
        if(!requested || !complete || completed!=16 || observations.size()!=16)return false;
        for(const auto& o:observations)if(!o.restore.exactOriginal())return false;
        return true;
    }
};
// The caller owns pass/copies/renderer until a possibly submitted command list
// retires. Only previously retired repeat copies have local ownership here.
inline HRESULT measureWaterObserverValueMasks(WaterRenderer& renderer,ID3D12Device* device,
    const WaterSnapshot& source,const WaterFrameView& view,const WaterNormalFrame& native,const WaterNormalFrame& row,
    const WaterRefractionStageRequests& requests,const std::array<const CloudReadback*,9>& original,
    const std::array<const CloudReadback*,4>& color19,const std::vector<float>& before,const std::vector<float>& after,
    const WaterObserverValuePrerequisites& prerequisites,std::array<CloudReadback,9>& copies,
    std::unique_ptr<WaterNormalFrameDiagnostic>& pass,bool& submitted,bool& uncertain,WaterObserverValueResult& result,
    const std::atomic_bool* cancel=nullptr) {
    result={};
    const auto pixels=std::uint64_t(view.width)*view.height;
    if(!prerequisites.eligible() || !device || submitted || uncertain || renderer.poisoned() || renderer.readbackCommands() ||
        !source.ready() || !view.valid(source.draws().size()) || !native.matches(source,view.width,view.height) ||
        !row.matches(source,view.width,view.height) || !waterRefractionStageRequestsValid(native,requests) ||
        !waterRefractionStageRequestsValid(row,requests) || !pixels || pixels>4194304 ||
        before.size()!=pixels*4 || after.size()!=before.size())return E_INVALIDARG;
    for(const auto* p:original) {
        if(!p)return E_INVALIDARG;
        for(const auto& copy:copies)if(p==&copy)return E_INVALIDARG;
    }
    for(const auto* p:color19) {
        if(!p)return E_INVALIDARG;
        for(const auto& copy:copies)if(p==&copy)return E_INVALIDARG;
    }
    result.requested=true;
    try {result.observations.resize(16);}catch(const std::exception&) {return E_OUTOFMEMORY;}
    auto execute=[&](WaterObserverValueState& state,bool restore,bool isRow,unsigned ordinal,WaterObserverValueObservation* observation) {
        if((cancel && cancel->load(std::memory_order_relaxed) && !restore) ||
            submitted || uncertain || renderer.poisoned() || renderer.readbackCommands())return false;
        state.attempted=true;state.operation="record";copies={};pass.reset();
        try {
            if(restore)state.hr=renderer.recordOriginalReplay(source,view,state.retained);
            else {
                pass=std::make_unique<WaterNormalFrameDiagnostic>();
                state.hr=pass->record(renderer,source,view,isRow?row:native,-1,false,false,isRow,false,state.retained,
                    true,&requests,waterObserverValueMode(ordinal),isRow);
                if(SUCCEEDED(state.hr)) {
                    WaterRefractionStageRecords records{},empty{};records[0].metadata[0]=UINT_MAX;
                    observation->publicationDeniedBefore=pass->copyRefractionStages(records)==E_INVALIDARG &&
                        !std::memcmp(&records,&empty,sizeof(records));
                    if(!observation->publicationDeniedBefore)state.hr=E_UNEXPECTED;
                }
            }
            for(unsigned p=0;p<9 && SUCCEEDED(state.hr);++p) {
                state.operation="copy-nine-targets";
                auto* resource=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
                state.hr=copies[p].create(device,resource,view.width,view.height);
                if(SUCCEEDED(state.hr))state.hr=copies[p].record(renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(state.hr)) {
                state.operation="submit";state.hr=renderer.submit();
                if(SUCCEEDED(state.hr)) {
                    submitted=true;state.operation="retire";state.hr=renderer.wait(30000);
                    if(SUCCEEDED(state.hr))submitted=false;
                }
            }
            uncertain=renderer.poisoned() || (FAILED(state.hr) && renderer.readbackCommands()!=nullptr);
            state.retired=SUCCEEDED(state.hr) && !submitted && !uncertain;state.readable=state.retired;
            for(unsigned p=0;p<9 && state.readable;++p) {
                std::uint64_t finitePixels=0;bool finite=false,exact=false;
                state.readable=SUCCEEDED(copies[p].inspectFinitePixels(state.retired,finitePixels,finite)) && finite && finitePixels==pixels &&
                    SUCCEEDED(original[p]->comparePixelBits(copies[p],true,exact));
                if(state.readable && exact)state.originalNineBits|=1u<<p;
            }
        }catch(const std::exception&) {
            state.hr=E_OUTOFMEMORY;state.readable=false;
            uncertain=uncertain || submitted || renderer.poisoned() || renderer.readbackCommands()!=nullptr;
        }
        return state.retired && state.retained && state.readable;
    };
    // A bounded typed API rejection never maps the stage buffer. Both live and
    // retired objects must deny publication and clear a nonzero sentinel.
    bool good=true;
    for(unsigned family=0;family<2 && good;++family) {
        std::array<CloudReadback,9> fullCopies;
        std::vector<float> anchorColor;
        const auto* color=family?color19[0]:original[0];
        good=SUCCEEDED(color->copyRgba32f(anchorColor,true)) && anchorColor.size()==pixels*4;
        for(unsigned ordinal=0;ordinal<8 && good;++ordinal) {
            auto& o=result.observations[family*8+ordinal];
            good=execute(o.phase,false,family!=0,ordinal,&o);
            if(good)try {
                WaterRefractionStageRecords records{},empty{};records[0].metadata[0]=UINT_MAX;
                o.publicationDeniedAfter=pass && pass->copyRefractionStages(records)==E_INVALIDARG &&
                    !std::memcmp(&records,&empty,sizeof(records));
                for(unsigned p=0;p<4 && good;++p) {
                    bool exact=false;const auto* anchor=family?color19[p]:original[p];
                    good=SUCCEEDED(anchor->comparePixelBits(copies[p],true,exact));
                    if(good)o.mainReadBits|=1u<<p;
                    if(good && exact)o.mainExactBits|=1u<<p;
                }
                std::vector<float> observedColor;
                good=good && o.publicationDeniedAfter && SUCCEEDED(copies[0].copyRgba32f(observedColor,true)) &&
                    measureWaterObserverDrift(anchorColor,observedColor,before,after,view.width,view.height,.002,o.drift);
                if(good && ordinal==7)for(unsigned p=0;p<9 && good;++p) {
                    bool exact=false;good=SUCCEEDED(fullCopies[p].comparePixelBits(copies[p],true,exact));
                    if(good && exact)o.repeatNineBits|=1u<<p;
                }
                if(ordinal==7)good=good && o.repeatNineBits==511;
                if(good && ordinal==6)fullCopies=std::move(copies);
            }catch(const std::exception&) {good=false;}
            // Restoration is attempted even after rejected readback/publication.
            const bool restored=execute(o.restore,true,false,0,nullptr) && o.restore.exactOriginal();
            good=good && restored;
            if(good)++result.completed;
        }
    }
    result.complete=good && result.completed==result.observations.size() &&
        !(cancel && cancel->load(std::memory_order_relaxed));
    if(!submitted && !uncertain && !renderer.readbackCommands()) {pass.reset();copies={};}
    return result.complete?S_OK:E_UNEXPECTED;
}
} // namespace firedodo_native
