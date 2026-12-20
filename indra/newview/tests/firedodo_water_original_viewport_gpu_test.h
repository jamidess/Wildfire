// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_water_frame_stage_probe.h"

namespace firedodo_native_test {
inline void runOriginalViewport(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& source,
    const firedodo_native::WaterFrameView& view,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow,
    unsigned fixture,bool clipped=false,bool requireChange=false) {
    using namespace firedodo_native;
    WaterRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&scene,true,&lighting,&probe,
        &local,&volume,true,&irradiance,&shadow,false,true)),"original viewport owned fixture");
    bool retained=true;
    require(FAILED(renderer.recordOriginalViewport(source,view,WaterOriginalViewportStage::PassThrough,retained)) && !retained,
        "viewport cannot invent an original target baseline");
    std::array<std::vector<float>,9> baseline;
    unsigned covered=0,candidateExact=0;
    for(unsigned phase=0;phase<4;++phase) {
        retained=false;
        const HRESULT hr=phase==0?renderer.record(source,view):phase==3?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordOriginalViewport(source,view,phase==1?WaterOriginalViewportStage::PassThrough:
                WaterOriginalViewportStage::ViewportGate,retained);
        require(SUCCEEDED(hr),"original/pass-through/viewport/restore recording");
        if(phase) require(retained,"actual cached VS/PS/root/raster and target generation retained");
        bool overwrite=true;
        require(FAILED(renderer.recordOriginalViewport(source,view,WaterOriginalViewportStage::ViewportGate,overwrite)) && !overwrite,
            "viewport rejects unsubmitted overwrite");
        std::array<CloudReadback,9> copies;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane==3?renderer.depthOutput():renderer.termOutput(plane-4);
            require(SUCCEEDED(copies[plane].create(device,resource,view.width,view.height)) &&
                SUCCEEDED(copies[plane].record(renderer.readbackCommands(),resource)),"viewport nine owned copies");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"viewport retirement");
        for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> data;
            require(SUCCEEDED(plane==3?copies[plane].copyR32f(data,true):copies[plane].copyRgba32f(data,true)) &&
                !data.empty() && std::all_of(data.begin(),data.end(),[](float x){return std::isfinite(x);}),
                "finite retired viewport planes");
            if(!phase) {
                if(!plane) for(std::size_t at=3;at<data.size();at+=4) covered+=data[at]>0;
                baseline[plane]=std::move(data);
            } else {
                const bool exact=waterFrameBitsEqual(data,baseline[plane]);
                if(phase==2 && exact) candidateExact|=1u<<plane;
                if(phase!=2 || clipped) require(exact,"negative/restore/clipped pass-through requires all nine bit exact");
            }
        }
    }
    require(covered>0,"original viewport fixture nonvacuous");
    require(!requireChange || candidateExact!=511u,"fractional viewport correction reaches actual MRT/depth bits");
    auto stale=view; ++stale.width;
    for(auto stage:{WaterOriginalViewportStage::PassThrough,WaterOriginalViewportStage::ViewportGate}) {
        require(FAILED(renderer.recordOriginalViewport(source,stale,stage,retained)) && !retained,
            "viewport extent mismatch rejected");
        // Test input-combination rejection without changing resources.
        require(FAILED(renderer.record(source,view,true,false,false,false,false,false,false,false,false,false,false,
            nullptr,nullptr,false,WaterPrimitiveStage::None,WaterUvStage::None,WaterUvObservation::Interpolation,
            nullptr,nullptr,nullptr,WaterObserverIsolation::None,WaterWarpCandidate::None,nullptr,stage)),
            "viewport cannot mix with wave observer");
    }
    require(FAILED(renderer.recordOriginalViewport(source,view,WaterOriginalViewportStage::None,retained)) && !retained &&
        FAILED(renderer.recordOriginalViewport(source,view,static_cast<WaterOriginalViewportStage>(99),retained)) && !retained,
        "invalid viewport selectors rejected");
    std::cout<<"[PASS] OriginalViewport fixture="<<fixture<<" covered="<<covered<<" negativeNinePlaneBits=511"
        <<" restoreNinePlaneBits=511 candidateExactPlaneBits="<<candidateExact<<" clipped="<<clipped
        <<" cachedVSPSRootRetained=1 sceneRGBParityUnproven=1 productionAccepted=0\n";
}
}
