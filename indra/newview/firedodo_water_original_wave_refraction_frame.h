// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_original_wave_uv_frame.h"
namespace firedodo_native {
struct WaterOriginalWaveRefractionPoint {
    WaterFrameStagePixel location;
    // Reference UV/pre-fade warp; pre/post guard warp; reference/warp depth+Z;
    // water Z/fade/mask/guard decision; red/blue chromatic sample UVs.
    std::array<std::array<float,4>,5> baseline{},candidate{};
};
struct WaterOriginalWaveRefractionFrame {
    std::array<WaterOriginalWaveUvPhase,7> phases{};
    std::array<WaterOriginalWaveRefractionPoint,12> points{};
    unsigned pointCount=0;
    bool complete=false,pointsComplete=false;
    bool exact(unsigned p,unsigned bits=511)const {
        if(p>=phases.size())return false;const auto& s=phases[p];
        return s.attempted && SUCCEEDED(s.hr) && s.retired && s.retained && s.readable && (s.exactPlanes&bits)==bits;
    }
    bool negativesAccepted()const{return exact(0) && exact(1) && exact(2);}
    bool interpretable()const {
        return complete && negativesAccepted() && exact(3,15) && exact(4,15) && exact(5) && exact(6) &&
            pointsComplete && pointCount>0 && pointCount<=points.size();
    }
};
// No GL literals or observer-baseline rebasing. The candidate copies are the
// exact retired phase-3 images from the preceding original-body experiment.
// The additional external destinations survive uncertain submissions.
inline HRESULT measureWaterOriginalWaveRefractionFrame(WaterRenderer& renderer,ID3D12Device* device,
    const WaterSnapshot& source,const WaterFrameView& view,const std::array<const CloudReadback*,9>& original,
    const std::array<CloudReadback,9>& candidate,const WaterOriginalWaveUvFrame& selection,
    std::array<CloudReadback,9>& copies,bool& submitted,bool& uncertain,WaterOriginalWaveRefractionFrame& result){
    result={};
    if(!device || !source.ready() || !view.valid(source.draws().size()) || !view.width || !view.height ||
        view.width>4096 || view.height>4096 || submitted || uncertain || renderer.poisoned() || renderer.readbackCommands() ||
        &candidate==&copies || selection.model!=WaterOriginalWaveUvStage::DeltaModel || !selection.complete ||
        !selection.candidateMeasured || !selection.negativesAccepted() || !selection.exactControl(4) ||
        !selection.pointPlanesComplete || !selection.pointPlaneCount || selection.pointPlaneCount>result.points.size() ||
        selection.sourceFrame!=source.identity().frame || selection.width!=view.width || selection.height!=view.height)return E_INVALIDARG;
    for(unsigned p=0;p<9;++p){if(!original[p])return E_INVALIDARG;
        for(unsigned k=0;k<9;++k)if(original[p]==&copies[k] || original[p]==&candidate[k])return E_INVALIDARG;}
    // Validate full immutable copies and selected point identity before recording.
    for(unsigned p=0;p<9;++p){CloudReadbackStats a{},b{};
        if(FAILED(original[p]->inspect(a)) || FAILED(candidate[p].inspect(b)) || !a.finite || !b.finite ||
            a.pixels!=UINT64(view.width)*view.height || b.pixels!=a.pixels)return E_INVALIDARG;
    }
    for(unsigned n=0;n<selection.pointPlaneCount;++n){const auto& point=selection.pointPlanes[n];
        if(!point.complete || !point.location.valid || point.location.x>=view.width || point.location.y>=view.height)return E_INVALIDARG;
        for(unsigned k=0;k<n;++k)if(point.location.x==selection.pointPlanes[k].location.x &&
            point.location.y==selection.pointPlanes[k].location.y)return E_INVALIDARG;
        for(unsigned p=0;p<8;++p){std::array<float,4>a{},b{};const unsigned plane=p<3?p:p+1;
            if(FAILED(original[plane]->copyRgbaPixel(point.location.x,point.location.y,a,true)) ||
                FAILED(candidate[plane].copyRgbaPixel(point.location.x,point.location.y,b,true)) ||
                std::memcmp(a.data(),point.baseline[p].data(),sizeof(a)) ||
                std::memcmp(b.data(),point.candidate[p].data(),sizeof(b)))return E_INVALIDARG;
        }
        result.points[n].location=point.location;
    }
    result.pointCount=selection.pointPlaneCount;bool pointsReadable=true;
    const WaterOriginalWaveUvStage stages[]={WaterOriginalWaveUvStage::None,
        WaterOriginalWaveUvStage::RefractionBaselineNegative,WaterOriginalWaveUvStage::RefractionDeltaNegative,
        WaterOriginalWaveUvStage::RefractionBaseline,WaterOriginalWaveUvStage::RefractionDelta,
        WaterOriginalWaveUvStage::DeltaModel,WaterOriginalWaveUvStage::None};
    for(unsigned phase=0;phase<7 && !submitted && !uncertain;++phase){auto& state=result.phases[phase];
        if((phase==3 || phase==4) && !result.negativesAccepted()){state.operation="negative-control-rejected";continue;}
        copies={};state.attempted=true;state.operation="record";
        state.hr=phase==0 || phase==6?renderer.recordOriginalReplay(source,view,state.retained):
            renderer.recordOriginalWaveUv(source,view,stages[phase],state.retained);
        for(unsigned p=0;p<9 && SUCCEEDED(state.hr);++p){state.operation="copy-nine-targets";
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
            const bool delta=phase==2 || phase==4 || phase==5;
            for(unsigned p=0;p<9 && state.readable;++p){bool same=false;CloudReadbackStats stats{};
                state.readable=SUCCEEDED(copies[p].inspect(stats)) && stats.finite && stats.pixels==UINT64(view.width)*view.height &&
                    SUCCEEDED((delta?candidate[p]:*original[p]).comparePixelBits(copies[p],true,same));
                if(state.readable && same)state.exactPlanes|=1u<<p;
            }
            if((phase==3 || phase==4) && state.readable){
                for(unsigned n=0;n<result.pointCount;++n)for(unsigned p=0;p<5;++p){auto& point=result.points[n];
                    auto& value=phase==3?point.baseline[p]:point.candidate[p];
                    pointsReadable=pointsReadable && SUCCEEDED(copies[p+4].copyRgbaPixel(point.location.x,point.location.y,value,true));
                    for(float v:value)pointsReadable=pointsReadable && std::isfinite(v);
                }
            }
        }catch(const std::bad_alloc&){state.readable=false;pointsReadable=false;}
    }
    result.complete=!submitted && !uncertain && result.phases[6].attempted && result.phases[6].retired;
    result.pointsComplete=pointsReadable && result.complete && result.negativesAccepted() &&
        result.exact(3,15) && result.exact(4,15) && result.exact(5) && result.exact(6);
    if(!result.pointsComplete){result.points={};result.pointCount=0;}
    if(!submitted && !uncertain)copies={};
    return result.complete?S_OK:E_UNEXPECTED;
}
}
