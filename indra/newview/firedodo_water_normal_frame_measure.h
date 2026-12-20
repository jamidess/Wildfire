// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <atomic>
#include "firedodo_water_normal_frame_diagnostic.h"
#include "firedodo_native_cloud_readback.h"
#include "firedodo_water_frame_stage_probe.h"
#include "firedodo_water_normal_frame_witness.h"
#include "firedodo_water_observer_drift.h"
#include "firedodo_water_observer_normal_drift.h"
#include "firedodo_water_observer_value_mask_measure.h"

namespace firedodo_native {
struct WaterNormalFramePhase {
    HRESULT hr=E_UNEXPECTED;
    const char* operation="not-attempted";
    unsigned exactPlanes=0;
    bool attempted=false,retired=false,retained=false,readable=false;
    bool exact() const { return attempted && SUCCEEDED(hr) && retired && retained && readable && exactPlanes==511; }
};
// Eligibility for color observation only, NOT for refraction-stage admission.
// A rejected but safely retired ORIGINAL observer is sufficient here; both
// intervening ORIGINAL restores and the saved COLOR19 copies remain mandatory.
inline bool waterRowObserverColorControlsEligible(const WaterNormalFramePhase& color19,bool color19Copied,
    const WaterNormalFramePhase& originalObserver,const WaterNormalFramePhase& refractionRestore,
    const WaterNormalFramePhase& originalControlRestore,bool submitted,bool uncertain) {
    const auto safe=[](const WaterNormalFramePhase& phase) {
        return phase.attempted && SUCCEEDED(phase.hr) && phase.retired && phase.retained && phase.readable;
    };
    return color19Copied && !submitted && !uncertain && safe(color19) && safe(originalObserver) &&
        refractionRestore.exact() && originalControlRestore.exact();
}
struct WaterNormalFrameResult {
    // original, wave anchor, 3*3 sampler controls, sampler restore, inactive,
    // native literal, wrong owner, candidate, final original restore.
    // Legacy17 or split21: fine color15, fine restore16, row inactive17,
    // row wrong-owner18, row color19, final original restore20.
    std::array<WaterNormalFramePhase,21> phases{};
    // Separate supplemental evidence: WAVES, three transported sampler replays,
    // final original restore. Never change the established split21 denominator.
    std::array<WaterNormalFramePhase,5> witnessPhases{};
    // Original/refraction, ROW/refraction, original restore. Core21 unchanged.
    std::array<WaterNormalFramePhase,3> refractionPhases{};
    // Supplemental immutable ORIGINAL: dead-early/dead-noearly or literal-zero/
    // dead-early, repeated complete exporter, final original restoration.
    std::array<WaterNormalFramePhase,4> observerControlPhases{};
    std::array<unsigned,3> observerControlMainReadBits{},observerControlMainExactBits{};
    std::array<WaterObserverDrift,3> observerControlDrift{};
    bool observerControlsRequested=false,observerControlsComplete=false;
    bool observerLiteralExports=false;
    // ROW controls compare main4 to saved retired COLOR19, not ORIGINAL.
    // exactPlanes remains the ordinary ORIGINAL nine-plane comparison.
    std::array<WaterNormalFramePhase,4> rowObserverControlPhases{};
    std::array<unsigned,3> rowObserverControlMainReadBits{},rowObserverControlMainExactBits{};
    std::array<WaterObserverDrift,3> rowObserverControlDrift{};
    bool rowObserverControlsRequested=false,rowObserverControlsComplete=false;
    bool valueMaskControlsRequested=false;
    WaterObserverValueResult valueMasks;
    std::array<WaterNormalPixelWitness,7> witnesses{};
    unsigned witnessCount=0;
    bool witnessesRequested=false,witnessSamplesExact=false;
    bool opticsRequested=false;
    bool refractionRequested=false,refractionMainExact=false;
    bool bufferedRefraction=false;
    unsigned refractionBufferReadPhaseBits=0;
    std::array<unsigned,2> refractionMainPlaneBits{};
    std::array<unsigned,2> refractionMainReadPlaneBits{};
    std::array<WaterObserverDrift,2> observerDrift{};
    std::array<WaterObserverNormalDrift,2> observerNormalDrift{};
    std::array<std::array<WaterObserverDriftPoint,7>,2> observerDriftWitnesses{};
    WaterFrameStageTrace trace,fineTrace;
    std::uint64_t covered=0,unavailable=0,sampleChanges=0,transportChanges=0;
    std::uint64_t alphaChanges=0,fadeChanges=0,outsidePacketChanges=0;
    std::uint64_t fineAlphaChanges=0,fineFadeChanges=0,fineOutsidePacketChanges=0;
    std::uint64_t fineChangedSamples=0,rowChangedSamples=0;
    bool split=false,evenIdentityRequired=false,evenPacketExact=false,fineMeasured=false;
    bool anchorsExact=false,candidateMeasured=false,complete=false;
    unsigned phaseCount() const { return split?21:17; }
    bool negativesAccepted() const {
        for(unsigned p=1;p<=10;++p) {
            const auto& state=phases[p];
            if(!state.attempted || FAILED(state.hr) || !state.retired || !state.retained ||
                !state.readable || !(state.exactPlanes&8u))return false;
        }
        return anchorsExact && covered && !unavailable && phases[0].exact() && phases[11].exact() &&
            phases[12].exact() && phases[13].exact() && phases[14].exact();
    }
    bool fineInvariantsAccepted() const {
        const auto& state=phases[15];
        return split && fineMeasured && negativesAccepted() && phases[16].exact() &&
            state.attempted && SUCCEEDED(state.hr) && state.retired && state.retained && state.readable && (state.exactPlanes&8u) &&
            fineTrace.complete && fineTrace.exactDepth && !fineAlphaChanges && !fineFadeChanges &&
            !fineOutsidePacketChanges && !fineTrace.coverageAdded && !fineTrace.coverageLost;
    }
    bool coreInvariantsAccepted() const {
        const auto& state=phases[split?19:15];
        return complete && candidateMeasured && negativesAccepted() && phases[split?20:16].exact() &&
            state.attempted && SUCCEEDED(state.hr) && state.retired && state.retained && state.readable && (state.exactPlanes&8u) &&
            trace.complete && trace.exactDepth && !alphaChanges && !fadeChanges && !outsidePacketChanges &&
            !trace.coverageAdded && !trace.coverageLost && (!split || (fineInvariantsAccepted() &&
                phases[17].exact() && phases[18].exact() && (!evenIdentityRequired ||
                    (evenPacketExact && !rowChangedSamples && state.exact() && trace.exactRGBA))));
    }
    bool witnessesAccepted() const {
        if(!witnessesRequested || !split || !coreInvariantsAccepted() || !witnessCount || witnessCount>7 ||
            !witnessSamplesExact || !witnessPhases[4].exact())return false;
        for(unsigned p=0;p<4;++p) {
            const auto& s=witnessPhases[p];
            if(!s.attempted || FAILED(s.hr) || !s.retired || !s.retained || !s.readable || !(s.exactPlanes&8u))return false;
        }
        for(unsigned p=0;p<witnessCount;++p)if(!witnesses[p].accepted())return false;
        return true;
    }
    bool invariantsAccepted() const {
        return coreInvariantsAccepted() && (!witnessesRequested || witnessesAccepted()) &&
            (!opticsRequested || opticsAccepted()) && (!refractionRequested || refractionAccepted()) &&
            (!observerControlsRequested || observerControlPhases[3].exact()) &&
            (!rowObserverControlsRequested || rowObserverControlPhases[3].exact()) &&
            (!valueMaskControlsRequested || valueMasks.restoresExact());
    }
    bool opticsAccepted() const {
        if(!opticsRequested || !witnessesAccepted())return false;
        for(unsigned p=0;p<witnessCount;++p)
            if(!witnesses[p].optics.accepted() || (evenIdentityRequired && !witnesses[p].optics.exact()))return false;
        return true;
    }
    bool refractionAccepted() const {
        if(!refractionRequested || !opticsAccepted() || !refractionMainExact ||
            (observerControlsRequested && !observerControlPhases[3].exact()) ||
            (rowObserverControlsRequested && !rowObserverControlPhases[3].exact()) ||
            (valueMaskControlsRequested && !valueMasks.restoresExact()) ||
            refractionMainPlaneBits[0]!=15 || refractionMainPlaneBits[1]!=15 || !refractionPhases[2].exact() ||
            (bufferedRefraction && refractionBufferReadPhaseBits!=3))return false;
        for(unsigned p=0;p<2;++p) {
            const auto& s=refractionPhases[p];
            if(!s.attempted || FAILED(s.hr) || !s.retired || !s.retained || !s.readable || !(s.exactPlanes&8u) ||
                refractionMainReadPlaneBits[p]!=15 || !observerDrift[p].complete || observerDrift[p].rgbaBitChanged ||
                !observerNormalDrift[p].image.complete || observerNormalDrift[p].image.rgbaBitChanged)return false;
        }
        for(unsigned p=0;p<witnessCount;++p)
            if(!witnesses[p].refraction.accepted() || (evenIdentityRequired && !witnesses[p].refraction.exact()))return false;
        return true;
    }
};
// External owners deliberately retain the current PSO/heap/packet and ALL
// copy destinations after any failed submission/wait. Never free in-flight data.
inline HRESULT measureWaterNormalFrame(WaterRenderer& renderer,ID3D12Device* device,
    const WaterSnapshot& source,const WaterFrameView& view,const std::array<const CloudReadback*,9>& baseline,
    const std::vector<float>& before,const std::vector<float>& after,std::array<CloudReadback,9>& copies,
    std::unique_ptr<WaterNormalFrameDiagnostic>& pass,bool& submitted,bool& uncertain,WaterNormalFrameResult& result,
    bool isolateRows=false,bool collectWitnesses=false,bool collectOptics=false,bool collectRefraction=false,
    bool bufferedRefraction=false,bool literalExportControls=false,bool rowExportControls=false,bool valueExportControls=false,
    const std::atomic_bool* cancel=nullptr) {
    result={};result.split=isolateRows;result.evenIdentityRequired=isolateRows && !(view.height&1);
    result.witnessesRequested=collectWitnesses;
    result.opticsRequested=collectOptics;
    result.refractionRequested=collectRefraction;
    result.bufferedRefraction=bufferedRefraction;
    result.observerLiteralExports=literalExportControls;
    result.valueMaskControlsRequested=valueExportControls;
    const auto pixels=std::size_t(view.width)*view.height;
    if((valueExportControls && !rowExportControls) || (rowExportControls && !literalExportControls) || (literalExportControls && !bufferedRefraction) || (bufferedRefraction && !collectRefraction) || (collectRefraction && !collectOptics) || (collectOptics && !collectWitnesses) || (collectWitnesses && !isolateRows) || !device || !source.ready() || !view.valid(source.draws().size()) || source.draws().size()>32 ||
        !pixels || pixels>4194304 || source.parameters().blendFactor!=0 || submitted || uncertain ||
        renderer.poisoned() || renderer.readbackCommands() || before.size()!=pixels*4 || after.size()!=before.size())return E_INVALIDARG;
    for(const auto* p:baseline) {
        if(!p)return E_INVALIDARG;
        for(const auto& copy:copies)if(p==&copy)return E_INVALIDARG;
    }
    WaterNormalFrame native; native.identity=source.identity();native.width=view.width;native.height=view.height;
    for(const auto& draw:source.draws())native.drawPrimitives.push_back({{draw.firstIndex/3,draw.indexCount/3}});
    std::vector<float> originalColor,originalDepth,originalFade;
    // Retired color19 main planes only. No second full-frame CPU packet retained.
    std::array<CloudReadback,4> rowMain;
    bool rowMainCopied=false;
    WaterRefractionStageRequests stageRequests;
    HRESULT hr=baseline[0]->copyRgba32f(originalColor,true);
    if(SUCCEEDED(hr))hr=baseline[3]->copyR32f(originalDepth,true);
    if(SUCCEEDED(hr))hr=baseline[4]->copyRgba32f(originalFade,true);
    if(FAILED(hr) || originalColor.size()!=pixels*4 || originalDepth.size()!=pixels || originalFade.size()!=pixels*4)return E_INVALIDARG;
    auto execute=[&](unsigned phase,const WaterNormalFrame* packet,int wave,bool fine,bool wrongW,bool active,bool wrongOwner) {
        auto& state=phase<21?result.phases[phase]:phase<26?result.witnessPhases[phase-21]:
            phase<29?result.refractionPhases[phase-26]:phase<33?result.observerControlPhases[phase-29]:result.rowObserverControlPhases[phase-33];
        const bool restore=phase==0 || phase==11 || phase==16 || phase==20 || phase==25 || phase==28 || phase==32 || phase==36;
        // Cancellation stops new observations, never the required ORIGINAL restore.
        if((cancel && cancel->load(std::memory_order_relaxed) && !restore) ||
            submitted || uncertain || renderer.poisoned() || renderer.readbackCommands())return false;
        state.attempted=true;state.operation="record"; copies={};pass.reset();
        try {
            if(phase==0 || phase==11 || phase==16 || phase==20 || phase==25 || phase==28 || phase==32 || phase==36)state.hr=renderer.recordOriginalReplay(source,view,state.retained);
            else if(phase==1 || phase==21) { state.hr=renderer.record(source,view,true);state.retained=SUCCEEDED(state.hr); }
            else {
                pass=std::make_unique<WaterNormalFrameDiagnostic>();
                const bool rowControl=phase>=33 && phase<=35;
                const bool control=(phase>=29 && phase<=31) || rowControl;
                const bool buffered=bufferedRefraction && (phase==26 || phase==27 || control);
                const auto mode=(phase==29 || phase==33)?(literalExportControls?WaterObserverCompileControl::ZeroExportEarly:WaterObserverCompileControl::DeadExportEarly):
                    (phase==30 || phase==34)?(literalExportControls?WaterObserverCompileControl::DeadExportEarly:WaterObserverCompileControl::DeadExportNoEarly):WaterObserverCompileControl::Export;
                state.hr=pass->record(renderer,source,view,*packet,wave,fine,wrongW,
                    buffered && (phase==26 || (control && !rowControl))?false:active,wrongOwner,state.retained,phase==26 || phase==27 || control,
                    buffered?&stageRequests:nullptr,mode,rowControl);
            }
            for(unsigned p=0;p<9 && SUCCEEDED(state.hr);++p) {
                state.operation="copy-nine-targets";
                auto* resource=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
                state.hr=copies[p].create(device,resource,view.width,view.height);
                if(SUCCEEDED(state.hr))state.hr=copies[p].record(renderer.readbackCommands(),resource);
            }
            if(SUCCEEDED(state.hr)) {
                state.operation="submit";state.hr=renderer.submit();
                if(SUCCEEDED(state.hr)) { submitted=true;state.operation="retire";state.hr=renderer.wait(30000);
                    if(SUCCEEDED(state.hr))submitted=false; }
            }
            uncertain=renderer.poisoned() || (FAILED(state.hr) && renderer.readbackCommands()!=nullptr);
            state.retired=SUCCEEDED(state.hr) && !submitted && !uncertain;state.readable=state.retired;
            if(state.retired)for(unsigned p=0;p<9 && state.readable;++p) {
                std::uint64_t finitePixels=0;bool finite=false,exact=false;
                state.readable=SUCCEEDED(copies[p].inspectFinitePixels(state.retired,finitePixels,finite)) && finite && finitePixels==pixels &&
                    SUCCEEDED(baseline[p]->comparePixelBits(copies[p],true,exact));
                if(state.readable && exact)state.exactPlanes|=1u<<p;
            }
        } catch(const std::exception&) {
            state.hr=E_OUTOFMEMORY;state.readable=false;
            uncertain=uncertain || submitted || renderer.poisoned() || renderer.readbackCommands()!=nullptr;
        }
        return state.retired && state.retained && state.readable;
    };
    auto rgba=[&](unsigned plane,std::vector<float>& value) {
        if(FAILED(copies[plane].copyRgba32f(value,true)) || value.size()!=pixels*4)return false;
        for(float v:value)if(!std::isfinite(v))return false;
        return true;
    };
    WaterNormalFrame candidate,finePacket;
    try {
        native.pixels.resize(pixels);
        for(auto& p:native.pixels)for(auto& s:p.samples)s[3]=1;
        candidate=native;
        if(isolateRows)finePacket=native;
        bool good=execute(0,nullptr,-1,false,false,false,false) && result.phases[0].exact();
        std::array<std::vector<float>,5> waveAnchors;
        if(good)good=execute(1,nullptr,-1,false,false,false,false) && (result.phases[1].exactPlanes&8u);
        for(unsigned p=0;p<5 && good;++p)good=rgba(p+4,waveAnchors[p]);
        for(unsigned wave=0;wave<3 && good;++wave) {
            std::array<std::vector<float>,5> fineSamples;
            for(unsigned control=0;control<3 && good;++control) {
                const unsigned phase=2+wave*3+control;
                good=execute(phase,&native,int(wave),control==0,control==1,true,false) &&
                    (result.phases[phase].exactPlanes&8u);
                std::array<std::vector<float>,5> values;
                for(unsigned p=0;p<5 && good;++p)good=rgba(p+4,values[p]);
                for(std::size_t p=0;p<pixels && good;++p) {
                    const auto at=p*4;
                    const auto owner=values[4][at],draw=values[4][at+1];
                    const bool occupied=values[4][at+2]==1;
                    if(!occupied) {
                        good=values[4][at]==0 && values[4][at+1]==0 && values[4][at+2]==0 &&
                            values[4][at+3]==0 && originalDepth[p]==1 && !native.pixels[p].owner[2];
                        continue;
                    }
                    const unsigned uvPlane=wave==2?1:0,offset=wave==1?2:0;
                    good=owner>=1 && owner==std::floor(owner) && draw>=1 && draw==std::floor(draw) &&
                        owner<=float(source.indices().size()/3) && draw<=float(source.draws().size()) &&
                        values[4][at+3]==1 && values[0][at+3]==1 && values[1][at+3]==1 &&
                        values[2][at+3]==1 && values[3][at+3]==1 &&
                        std::memcmp(&values[0][at],&waveAnchors[wave+2][at],3*sizeof(float))==0 &&
                        std::memcmp(&values[3][at],&waveAnchors[uvPlane][at+offset],2*sizeof(float))==0;
                    if(!good)break;
                    const unsigned d=unsigned(draw)-1,primitive=unsigned(owner)-1;
                    const auto& range=native.drawPrimitives[d];
                    good=primitive>=range[0] && primitive-range[0]<range[1];if(!good)break;
                    auto& a=native.pixels[p];auto& b=candidate.pixels[p];
                    if(wave==0 && control==0) { a.owner={{primitive,d,1,0}}; b.owner=a.owner;
                        if(isolateRows)finePacket.pixels[p].owner=a.owner;
                        ++result.covered; }
                    else good=a.owner==std::array<std::uint32_t,4>{{primitive,d,1,0}};
                    if(!good)break;
                    if(control==0) {
                        good=values[3][at+2]==1 && std::memcmp(&values[1][at],&values[2][at],4*sizeof(float))==0;
                        std::copy_n(&values[0][at],4,a.samples[wave].begin());
                        if(isolateRows)std::copy_n(&values[1][at],4,finePacket.pixels[p].samples[wave].begin());
                    } else {
                        good=std::memcmp(&values[4][at],&fineSamples[4][at],4*sizeof(float))==0 &&
                            std::memcmp(&values[1][at],&fineSamples[1][at],4*sizeof(float))==0;
                        if(control==1)good=good && values[3][at+2]==0 &&
                            std::memcmp(&values[2][at],&fineSamples[1][at],4*sizeof(float))==0;
                        else {
                            if(!(view.height&1))good=good && std::memcmp(&values[2][at],&fineSamples[1][at],4*sizeof(float))==0;
                            if(values[3][at+2]!=1) { if(b.owner[2])++result.unavailable; b.owner={}; }
                            std::copy_n(&values[2][at],4,b.samples[wave].begin());
                            for(unsigned c=0;c<3;++c) {
                                result.sampleChanges+=values[2][at+c]!=values[0][at+c];
                                result.transportChanges+=values[2][at+c]!=fineSamples[1][at+c];
                                if(isolateRows)result.fineChangedSamples+=fineSamples[1][at+c]!=values[0][at+c];
                            }
                            if(isolateRows) {
                                const auto transported=b.samples[wave];
                                good=good && waterNormalRowSample(a.samples[wave],finePacket.pixels[p].samples[wave],transported,b.samples[wave]);
                                for(unsigned c=0;c<3;++c)result.rowChangedSamples+=
                                    std::memcmp(&b.samples[wave][c],&a.samples[wave][c],sizeof(float))!=0;
                            }
                        }
                    }
                }
                if(control==0 && good)fineSamples=std::move(values);
                if(!good)result.phases[phase].operation="sample-anchor-rejected";
            }
        }
        if(isolateRows && !(view.height&1))result.evenPacketExact=native.pixels.size()==candidate.pixels.size() &&
            std::memcmp(native.pixels.data(),candidate.pixels.data(),pixels*sizeof(WaterNormalFramePixel))==0;
        result.anchorsExact=good && result.covered && native.valid() && candidate.valid() &&
            (!isolateRows || (finePacket.valid() && (!result.evenIdentityRequired || result.evenPacketExact)));
    } catch(const std::exception&) { result.anchorsExact=false; }
    execute(11,nullptr,-1,false,false,false,false); // restore even after rejected sampler anchors
    const auto measureColor=[&](unsigned phase,const WaterNormalFrame& packet,bool fineOnly) {
        if(!execute(phase,&packet,-1,false,false,true,false))return;
        auto& alpha=fineOnly?result.fineAlphaChanges:result.alphaChanges;
        auto& fadeChanges=fineOnly?result.fineFadeChanges:result.fadeChanges;
        auto& outside=fineOnly?result.fineOutsidePacketChanges:result.outsidePacketChanges;
        auto& trace=fineOnly?result.fineTrace:result.trace;
        auto& measured=fineOnly?result.fineMeasured:result.candidateMeasured;
        std::vector<float> color,depth,fade;
        bool good=rgba(0,color) && rgba(4,fade) && SUCCEEDED(copies[3].copyR32f(depth,true));
        for(std::size_t p=0;p<pixels && good;++p) {
            const auto at=p*4;
            alpha+=std::memcmp(&color[at+3],&originalColor[at+3],sizeof(float))!=0;
            fadeChanges+=std::memcmp(&fade[at+3],&originalFade[at+3],sizeof(float))!=0;
        }
        if(good)measured=makeWaterFramePairTrace(false,before,after,originalColor,originalDepth,
            color,depth,view.width,view.height,.002f,true,result.negativesAccepted(),trace);
        good=good && measured;
        if(collectOptics && !fineOnly && good) {
            result.witnessCount=selectWaterNormalWitnesses(trace,native,result.witnesses);
            good=result.witnessCount!=0;
            for(unsigned p=0;p<result.witnessCount && good;++p) {
                auto& w=result.witnesses[p];const auto pixel=std::size_t(w.point.y)*view.width+w.point.x;
                std::array<float,4> a{},b{};
                std::copy_n(&originalColor[pixel*4],4,a.begin());std::copy_n(&color[pixel*4],4,b.begin());
                good=waterNormalOpticsAnchor(w.optics,w.point,a,b,originalDepth[pixel],depth[pixel]);
            }
        }
        // ALL nine planes outside packet coverage. The GL mask remains fixed
        // and is deliberately NOT used to hide native changes outside that mask.
        for(unsigned plane=0;plane<9 && good;++plane) {
            if(plane==3)continue;
            std::vector<float> a,b;
            good=SUCCEEDED(baseline[plane]->copyRgba32f(a,true)) && rgba(plane,b) && a.size()==b.size();
            if(collectOptics && !fineOnly && plane>=4)for(unsigned p=0;p<result.witnessCount && good;++p) {
                auto& w=result.witnesses[p];const auto at=(std::size_t(w.point.y)*view.width+w.point.x)*4;
                std::array<float,4> original{},row{};
                std::copy_n(&a[at],4,original.begin());std::copy_n(&b[at],4,row.begin());
                good=waterNormalOpticsPlane(w.optics,plane-4,original,row);
            }
            for(std::size_t p=0;p<pixels && good;++p)if(!packet.pixels[p].owner[2])
                outside+=std::memcmp(&a[p*4],&b[p*4],4*sizeof(float))!=0;
        }
        if(!good)measured=false;
        if(collectRefraction && !fineOnly && good) {
            for(unsigned p=0;p<4;++p)rowMain[p]=std::move(copies[p]);
            rowMainCopied=true;
        }
    };
    try {
        if(result.anchorsExact && !result.unavailable && result.phases[0].exact() && result.phases[11].exact()) {
            execute(12,&native,-1,false,false,false,false);
            execute(13,&native,-1,false,false,true,false);
            execute(14,&candidate,-1,false,false,true,true);
            if(result.negativesAccepted()) {
                if(isolateRows) {
                    measureColor(15,finePacket,true);
                    execute(16,nullptr,-1,false,false,false,false);
                    if(result.fineInvariantsAccepted()) {
                        execute(17,&candidate,-1,false,false,false,false);
                        execute(18,&candidate,-1,false,false,true,true);
                        if(result.phases[17].exact() && result.phases[18].exact())measureColor(19,candidate,false);
                    }
                } else measureColor(15,candidate,false);
            }
        }
    } catch(const std::exception&) { result.candidateMeasured=false; }
    const unsigned finalPhase=isolateRows?20:16;
    execute(finalPhase,nullptr,-1,false,false,false,false);
    result.complete=!submitted && !uncertain && result.phases[finalPhase].retired && result.phases[finalPhase].readable;
    if(collectWitnesses) {
        try {
            bool good=result.coreInvariantsAccepted();
            if(good && !collectOptics)result.witnessCount=selectWaterNormalWitnesses(result.trace,native,result.witnesses);
            good=good && result.witnessCount && execute(21,nullptr,-1,false,false,false,false) &&
                (result.witnessPhases[0].exactPlanes&8u);
            // Retain only selected UVs, not another full-frame packet. Every
            // sampler is re-anchored bitwise to the already retired packets.
            for(unsigned plane=0;plane<2 && good;++plane) {
                std::vector<float> values;good=rgba(plane+4,values);
                for(unsigned p=0;p<result.witnessCount && good;++p) {
                    auto& w=result.witnesses[p];const auto at=(std::size_t(w.point.y)*view.width+w.point.x)*4;
                    if(plane==0) { std::copy_n(&values[at],2,w.waves[0].uv.begin());std::copy_n(&values[at+2],2,w.waves[1].uv.begin()); }
                    else std::copy_n(&values[at],2,w.waves[2].uv.begin());
                }
            }
            for(unsigned wave=0;wave<3 && good;++wave) {
                good=execute(22+wave,&native,int(wave),false,false,true,false) &&
                    (result.witnessPhases[1+wave].exactPlanes&8u);
                std::array<std::vector<float>,5> values;
                for(unsigned plane=0;plane<5 && good;++plane)good=rgba(plane+4,values[plane]);
                for(unsigned p=0;p<result.witnessCount && good;++p) {
                    auto& w=result.witnesses[p];const auto pixel=std::size_t(w.point.y)*view.width+w.point.x;
                    std::array<std::array<float,4>,5> sample{};
                    for(unsigned plane=0;plane<5;++plane)std::copy_n(&values[plane][pixel*4],4,sample[plane].begin());
                    good=waterNormalWitnessSample(w.waves[wave],sample[0],sample[1],sample[2],sample[3],sample[4],
                        native.pixels[pixel],finePacket.pixels[pixel],candidate.pixels[pixel],wave);
                }
                if(!good)result.witnessPhases[1+wave].operation="witness-anchor-rejected";
            }
            result.witnessSamplesExact=good;
        }catch(const std::exception&) { result.witnessSamplesExact=false; }
        execute(25,nullptr,-1,false,false,false,false); // also after rejected witnesses
        result.complete=result.complete && !submitted && !uncertain && result.witnessPhases[4].retired && result.witnessPhases[4].readable;
    }
    if(collectRefraction) {
        try {
            bool good=result.opticsAccepted();
            std::array<std::array<std::array<float,4>,5>,7> originalStages{};
            if(bufferedRefraction && good) {
                for(unsigned p=0;p<result.witnessCount;++p) {
                    const auto& w=result.witnesses[p];
                    stageRequests.push_back({{{w.point.x,w.point.y,w.owner[0],w.owner[1]}}});
                }
                good=waterRefractionStageRequestsValid(native,stageRequests) && waterRefractionStageRequestsValid(candidate,stageRequests);
            }
            for(unsigned replay=0;replay<2 && good;++replay) {
                good=execute(26+replay,replay?&candidate:&native,-1,false,false,true,false);
                // Whole-image main RT0/1/2 and D32, against ORIGINAL or retired
                // color19 respectively. Never accept a similar reconstructed RGB.
                if(!good)break;
                bool anchorsReadable=true,anchorsExact=true;
                for(unsigned p=0;p<4;++p) {
                    bool exact=false;
                    const auto* anchor=replay?&rowMain[p]:baseline[p];
                    const bool readable=SUCCEEDED(anchor->comparePixelBits(copies[p],true,exact));
                    anchorsReadable=anchorsReadable && readable;anchorsExact=anchorsExact && readable && exact;
                    if(readable)result.refractionMainReadPlaneBits[replay]|=1u<<p;
                    if(readable && exact)result.refractionMainPlaneBits[replay]|=1u<<p;
                }
                // Record rejected observer drift BEFORE restoration, without
                // extracting/admitting its refraction terms or running ROW.
                bool driftReadable=false;
                if(anchorsReadable) {
                    std::vector<float> anchorColor,observedColor;
                    const auto* anchor=replay?&rowMain[0]:baseline[0];
                    driftReadable=SUCCEEDED(anchor->copyRgba32f(anchorColor,true)) && rgba(0,observedColor) &&
                        measureWaterObserverDrift(anchorColor,observedColor,before,after,view.width,view.height,
                            .002f,result.observerDrift[replay]);
                    if(driftReadable)for(unsigned p=0;p<result.witnessCount;++p) {
                        const auto& point=result.witnesses[p].point;
                        result.observerDriftWitnesses[replay][p]=waterObserverDriftPoint(anchorColor,observedColor,before,after,
                            view.width,std::size_t(point.y)*view.width+point.x);
                    }
                }
                // Separate scope: do not retain the full color pair alongside
                // another two full-image decoded buffers. No additional GPU pass.
                bool normalDriftReadable=false;
                if(anchorsReadable) {
                    std::vector<float> anchorNormal,observedNormal;
                    const auto* anchor=replay?&rowMain[2]:baseline[2];
                    normalDriftReadable=SUCCEEDED(anchor->copyRgba32f(anchorNormal,true)) && rgba(2,observedNormal) &&
                        measureWaterObserverNormalDrift(anchorNormal,observedNormal,before,after,view.width,view.height,
                            result.observerNormalDrift[replay]);
                }
                good=anchorsReadable && anchorsExact && driftReadable && normalDriftReadable;
                if(!good) { result.refractionPhases[replay].operation="refraction-main-anchor-rejected";break; }
                WaterRefractionStageRecords bufferRecords{};
                if(bufferedRefraction) {
                    good=pass && SUCCEEDED(pass->copyRefractionStages(bufferRecords));
                    if(!good) { result.refractionPhases[replay].operation="refraction-buffer-read-rejected";break; }
                    result.refractionBufferReadPhaseBits|=1u<<replay;
                }
                for(unsigned plane=0;plane<5 && good;++plane) {
                    std::vector<float> values;if(!bufferedRefraction)good=rgba(plane+4,values);
                    for(unsigned p=0;p<result.witnessCount && good;++p) {
                        auto& w=result.witnesses[p];const auto at=(std::size_t(w.point.y)*view.width+w.point.x)*4;
                        std::array<float,4> value{};
                        if(bufferedRefraction)value=bufferRecords[p].stages[plane];
                        else std::copy_n(&values[at],4,value.begin());
                        if(!replay)originalStages[p][plane]=value;
                        else {
                            w.refraction.colorsAnchored=true;
                            good=waterNormalRefractionPlane(w.refraction,plane,originalStages[p][plane],value);
                        }
                    }
                }
            }
            result.refractionMainExact=good;
        }catch(const std::exception&) { result.refractionMainExact=false; }
        execute(28,nullptr,-1,false,false,false,false); // also after rejected stages
        result.complete=result.complete && !submitted && !uncertain && result.refractionPhases[2].retired && result.refractionPhases[2].readable;
    }
    // Run even after an ORIGINAL observer main4 rejection, but never after
    // unsafe retirement or failed original restoration. No stage extraction,
    // ROW retry, baseline replacement, or admission inferred from these controls.
    if(bufferedRefraction && result.refractionPhases[0].retired && result.refractionPhases[0].retained &&
        result.refractionPhases[0].readable && result.refractionPhases[2].exact()) {
        result.observerControlsRequested=true;
        try {
            bool good=waterRefractionStageRequestsValid(native,stageRequests);
            for(unsigned control=0;control<3 && good;++control) {
                good=execute(29+control,&native,-1,false,false,false,false);
                if(!good)break;
                for(unsigned plane=0;plane<4 && good;++plane) {
                    bool exact=false;
                    good=SUCCEEDED(baseline[plane]->comparePixelBits(copies[plane],true,exact));
                    if(good)result.observerControlMainReadBits[control]|=1u<<plane;
                    if(good && exact)result.observerControlMainExactBits[control]|=1u<<plane;
                }
                std::vector<float> observedColor;
                good=good && rgba(0,observedColor) && measureWaterObserverDrift(originalColor,observedColor,before,after,
                    view.width,view.height,.002f,result.observerControlDrift[control]);
                // Drift is recorded, not a failed execution or parity success.
            }
            result.observerControlsComplete=good;
        }catch(const std::exception&) { result.observerControlsComplete=false; }
        execute(32,nullptr,-1,false,false,false,false);
        result.complete=result.complete && !submitted && !uncertain && result.observerControlPhases[3].exact();
    }
    // No retry of stage admission. Independent ROW color observations may run
    // when regular ROW was skipped after ORIGINAL main rejection. Every mode
    // denies stage publication; observe only saved COLOR19, then restore ORIGINAL.
    if(rowExportControls && waterRowObserverColorControlsEligible(result.phases[19],rowMainCopied,
        result.refractionPhases[0],result.refractionPhases[2],result.observerControlPhases[3],submitted,uncertain)) {
        result.rowObserverControlsRequested=true;
        try {
            std::vector<float> rowColor;
            bool good=waterRefractionStageRequestsValid(candidate,stageRequests) &&
                SUCCEEDED(rowMain[0].copyRgba32f(rowColor,true)) && rowColor.size()==pixels*4;
            for(unsigned control=0;control<3 && good;++control) {
                good=execute(33+control,&candidate,-1,false,false,true,false);
                for(unsigned plane=0;plane<4 && good;++plane) {
                    bool exact=false;
                    good=SUCCEEDED(rowMain[plane].comparePixelBits(copies[plane],true,exact));
                    if(good)result.rowObserverControlMainReadBits[control]|=1u<<plane;
                    if(good && exact)result.rowObserverControlMainExactBits[control]|=1u<<plane;
                }
                std::vector<float> observedColor;
                good=good && rgba(0,observedColor) && measureWaterObserverDrift(rowColor,observedColor,before,after,
                    view.width,view.height,.002f,result.rowObserverControlDrift[control]);
            }
            result.rowObserverControlsComplete=good;
        }catch(const std::exception&) { result.rowObserverControlsComplete=false; }
        execute(36,nullptr,-1,false,false,false,false);
        result.complete=result.complete && !submitted && !uncertain && result.rowObserverControlPhases[3].exact();
    }
    if(valueExportControls) {
        const auto safe=[](const WaterNormalFramePhase& p) {
            return p.attempted && SUCCEEDED(p.hr) && p.retired && p.retained && p.readable;
        };
        WaterObserverValuePrerequisites prerequisites;
        prerequisites.rowColorSafe=safe(result.phases[19]);prerequisites.rowColorCopied=rowMainCopied;
        prerequisites.originalObserverSafe=safe(result.refractionPhases[0]);
        prerequisites.refractionRestoreExact=result.refractionPhases[2].exact();
        prerequisites.originalControlRestoreExact=result.observerControlPhases[3].exact();
        prerequisites.rowControlRestoreExact=result.rowObserverControlsComplete && result.rowObserverControlPhases[3].exact();
        prerequisites.requestsValid=waterRefractionStageRequestsValid(native,stageRequests) &&
            waterRefractionStageRequestsValid(candidate,stageRequests);
        prerequisites.submitted=submitted;prerequisites.uncertain=uncertain;
        if(prerequisites.eligible()) {
            const std::array<const CloudReadback*,4> color19{{&rowMain[0],&rowMain[1],&rowMain[2],&rowMain[3]}};
            measureWaterObserverValueMasks(renderer,device,source,view,native,candidate,stageRequests,baseline,
                color19,before,after,prerequisites,copies,pass,submitted,uncertain,result.valueMasks,cancel);
        }
        result.complete=result.complete && result.valueMasks.restoresExact();
    }
    if(!submitted && !uncertain && !renderer.readbackCommands()) { pass.reset(); copies={}; }
    if(cancel && cancel->load(std::memory_order_relaxed))result.complete=false;
    return result.complete?S_OK:E_UNEXPECTED;
}
} // namespace firedodo_native
