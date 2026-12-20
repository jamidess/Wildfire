// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water_renderer.h"
#include "firedodo_native_cloud_readback.h"
#include "firedodo_water_frame_stage_probe.h"

namespace firedodo_native {
struct WaterOriginalWaveUvPhase {
    HRESULT hr=E_UNEXPECTED;
    const char* operation="not-attempted";
    unsigned exactPlanes=0;
    bool attempted=false,retired=false,retained=false,readable=false;
};
struct WaterOriginalWaveUvPointPlanes {
    WaterFrameStagePixel location;
    // Main diffuse/specular/normal and the five ORIGINAL color-term exports.
    // No new observer shader, UV literal or counterfactual term substitution.
    std::array<std::array<float,4>,8> baseline{},candidate{};
    bool complete=false;
};
struct WaterOriginalWaveUvFrame {
    std::array<WaterOriginalWaveUvPhase,5> phases{};
    WaterFrameStageTrace trace;
    std::uint64_t alphaChanges=0,fadeChanges=0;
    bool candidateMeasured=false,complete=false;
    WaterOriginalWaveUvStage model=WaterOriginalWaveUvStage::FloatModel;
    std::array<WaterOriginalWaveUvPointPlanes,12> pointPlanes{};
    unsigned pointPlaneCount=0;
    bool pointPlanesComplete=false;
    std::uint64_t sourceFrame=0;
    unsigned width=0,height=0;
    bool exactControl(unsigned p)const {
        return p<phases.size() && phases[p].attempted && SUCCEEDED(phases[p].hr) &&
            phases[p].retired && phases[p].retained && phases[p].readable && phases[p].exactPlanes==511u;
    }
    bool negativesAccepted()const{return exactControl(0) && exactControl(1) && exactControl(2);}
    bool invariantsAccepted()const {
        const auto& p=phases[3];
        return complete && negativesAccepted() && exactControl(4) && candidateMeasured &&
            p.attempted && SUCCEEDED(p.hr) && p.retired && p.retained && p.readable && (p.exactPlanes&8u) && trace.complete && trace.exactDepth &&
            !alphaChanges && !fadeChanges && !trace.coverageAdded && !trace.coverageLost && !trace.outsideMaskChangedRGB;
    }
    bool rgbImprovementAccepted()const {
        return invariantsAccepted() && !trace.newMismatches && trace.recoveredMismatches>0 &&
            trace.candidate.raw.mismatchedPixels<trace.baseline.raw.mismatchedPixels &&
            trace.candidate.raw.maximumError<=trace.baseline.raw.maximumError;
    }
};

// Same immutable original nine-plane capture. Neither a candidate nor a fresh
// replay may replace it. External copies/submission flags MUST outlive this
// function; an uncertain fence retains every destination in the viewer owner.
inline HRESULT measureWaterOriginalWaveUvFrame(WaterRenderer& renderer,ID3D12Device* device,
    const WaterSnapshot& source,const WaterFrameView& view,const std::array<const CloudReadback*,9>& baseline,
    const std::vector<float>& before,const std::vector<float>& after,
    std::array<CloudReadback,9>& copies,bool& submitted,bool& uncertain,WaterOriginalWaveUvFrame& result,
    WaterOriginalWaveUvStage model=WaterOriginalWaveUvStage::FloatModel,
    std::array<CloudReadback,9>* retainedCandidate=nullptr){
    result={};
    if((model!=WaterOriginalWaveUvStage::FloatModel && model!=WaterOriginalWaveUvStage::SnapIdentityModel &&
        model!=WaterOriginalWaveUvStage::DeltaModel) ||
        !device || !source.ready() || !view.valid(source.draws().size()) || submitted || uncertain || renderer.poisoned() ||
        renderer.readbackCommands() || !view.width || !view.height || view.width>4096 || view.height>4096 ||
        before.size()!=std::size_t(view.width)*view.height*4 || after.size()!=before.size())return E_INVALIDARG;
    if(retainedCandidate==&copies)return E_INVALIDARG;
    for(const auto* p:baseline){if(!p)return E_INVALIDARG;
        for(unsigned k=0;k<9;++k)if(p==&copies[k] || (retainedCandidate && p==&(*retainedCandidate)[k]))return E_INVALIDARG;}
    if(retainedCandidate)*retainedCandidate={};
    result.model=model;
    result.sourceFrame=source.identity().frame;result.width=view.width;result.height=view.height;
    std::vector<float> originalColor,originalDepth,originalFade;
    HRESULT hr=baseline[0]->copyRgba32f(originalColor,true);
    if(SUCCEEDED(hr))hr=baseline[3]->copyR32f(originalDepth,true);
    if(SUCCEEDED(hr))hr=baseline[4]->copyRgba32f(originalFade,true);
    WaterColorComparison originalComparison;
    if(FAILED(hr) || originalFade.size()!=before.size() || originalDepth.size()!=std::size_t(view.width)*view.height ||
        !compareWaterColor(before,after,originalColor,view.width,view.height,.002f,originalComparison))return E_INVALIDARG;
    for(unsigned phase=0;phase<5 && !submitted && !uncertain;++phase){
        auto& state=result.phases[phase];
        if(phase==3 && !result.negativesAccepted()) { state.operation="negative-control-rejected";continue; }
        // Only clear retired destinations. The caller retains them on failure.
        copies={};state.attempted=true;state.operation="record";
        const auto retainedStage=model==WaterOriginalWaveUvStage::DeltaModel?WaterOriginalWaveUvStage::DeltaRetainedNegative:
            model==WaterOriginalWaveUvStage::SnapIdentityModel?
            WaterOriginalWaveUvStage::SnapIdentityRetainedNegative:WaterOriginalWaveUvStage::RetainedNegative;
        const auto inactiveStage=model==WaterOriginalWaveUvStage::DeltaModel?
            WaterOriginalWaveUvStage::DeltaCompiledNegative:WaterOriginalWaveUvStage::CompiledNegative;
        state.hr=phase==0 || phase==4?renderer.recordOriginalReplay(source,view,state.retained):
            renderer.recordOriginalWaveUv(source,view,phase==1?retainedStage:phase==3?model:inactiveStage,state.retained);
        for(unsigned p=0;p<9 && SUCCEEDED(state.hr);++p){
            state.operation="copy-nine-targets";
            auto* resource=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
            state.hr=copies[p].create(device,resource,view.width,view.height);
            if(SUCCEEDED(state.hr))state.hr=copies[p].record(renderer.readbackCommands(),resource);
        }
        if(SUCCEEDED(state.hr)){state.operation="submit";state.hr=renderer.submit();
            if(SUCCEEDED(state.hr)){submitted=true;state.operation="retire";state.hr=renderer.wait(30000);
                if(SUCCEEDED(state.hr))submitted=false;}}
        uncertain=renderer.poisoned() || (FAILED(state.hr) && renderer.readbackCommands()!=nullptr);
        state.retired=SUCCEEDED(state.hr) && !submitted && !uncertain;state.readable=state.retired;
        if(state.retired)try{
            for(unsigned p=0;p<9 && state.readable;++p){
                CloudReadbackStats stats{};bool exact=false;
                state.readable=SUCCEEDED(copies[p].inspect(stats)) && stats.finite && stats.pixels==UINT64(view.width)*view.height &&
                    SUCCEEDED(baseline[p]->comparePixelBits(copies[p],true,exact));
                if(state.readable && exact)state.exactPlanes|=1u<<p;
            }
            if(phase==3 && state.readable && state.retained){
                std::vector<float> color,depth,fade;
                state.readable=SUCCEEDED(copies[0].copyRgba32f(color,true)) && SUCCEEDED(copies[3].copyR32f(depth,true)) &&
                    SUCCEEDED(copies[4].copyRgba32f(fade,true)) && color.size()==originalColor.size() && fade.size()==originalFade.size();
                result.candidateMeasured=state.readable && makeWaterFramePairTrace(false,before,after,originalColor,originalDepth,
                    color,depth,view.width,view.height,.002f,result.exactControl(0),result.negativesAccepted(),result.trace);
                if(result.candidateMeasured)for(std::size_t at=3;at<color.size();at+=4){
                    result.alphaChanges+=std::memcmp(&color[at],&originalColor[at],sizeof(float))!=0;
                    result.fadeChanges+=std::memcmp(&fade[at],&originalFade[at],sizeof(float))!=0;
                }
                if(result.candidateMeasured){
                    bool readable=true;
                    const auto capturePoint=[&](const WaterFrameStagePixel& point){
                        if(!point.valid)return;
                        for(unsigned p=0;p<result.pointPlaneCount;++p)if(result.pointPlanes[p].location.x==point.x &&
                            result.pointPlanes[p].location.y==point.y)return;
                        if(result.pointPlaneCount==result.pointPlanes.size()){readable=false;return;}
                        auto& packet=result.pointPlanes[result.pointPlaneCount++];packet.location=point;packet.complete=true;
                        for(unsigned p=0;p<8;++p){const unsigned sourcePlane=p<3?p:p+1;
                            packet.complete=packet.complete && SUCCEEDED(baseline[sourcePlane]->copyRgbaPixel(point.x,point.y,packet.baseline[p],true)) &&
                                SUCCEEDED(copies[sourcePlane].copyRgbaPixel(point.x,point.y,packet.candidate[p],true));
                            for(float v:packet.baseline[p])packet.complete=packet.complete && std::isfinite(v);
                            for(float v:packet.candidate[p])packet.complete=packet.complete && std::isfinite(v);
                        }
                        packet.complete=packet.complete && packet.baseline[0]==point.baseline && packet.candidate[0]==point.candidate;
                        readable=readable && packet.complete;
                    };
                    capturePoint(result.trace.baselineWorst);capturePoint(result.trace.candidateWorst);
                    for(const auto& p:result.trace.largestRegressions)capturePoint(p);
                    capturePoint(result.trace.outsideMaskWorst);
                    result.pointPlanesComplete=readable && result.pointPlaneCount>0;
                    if(!result.pointPlanesComplete){result.pointPlanes={};result.pointPlaneCount=0;}
                }
            }
        }catch(const std::bad_alloc&){state.readable=false;if(phase==3)result.candidateMeasured=false;}
        if(phase==3 && state.retired && state.readable && result.candidateMeasured && retainedCandidate)
            *retainedCandidate=std::move(copies); // Immutable paired candidate, NOT the original baseline.
    }
    result.complete=!submitted && !uncertain && result.phases[4].attempted && result.phases[4].retired;
    if(!submitted && !uncertain)copies={};
    // Successful measurement does NOT mean candidate admission or color parity.
    return result.complete?S_OK:E_UNEXPECTED;
}
}
