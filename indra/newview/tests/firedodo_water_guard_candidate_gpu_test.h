// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_water_frame_stage_probe.h"

namespace firedodo_native_test {
inline bool runGuardCandidate(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& source,
    const firedodo_native::WaterFrameView& view,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow,
    unsigned fixture,bool requireRgbChange=false) {
    using namespace firedodo_native;
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
    constexpr auto activeMode=WaterWarpCandidate::ProductFirstRgbOnly;
#elif defined(FIREDODO_WATER_PRODUCT_FIRST_FOCUSED_TEST)
    constexpr auto activeMode=WaterWarpCandidate::ProductFirst;
#elif defined(FIREDODO_WATER_RASTER_REFERENCE_FOCUSED_TEST)
    constexpr auto activeMode=WaterWarpCandidate::RasterReference;
#elif defined(FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST)
    constexpr auto activeMode=WaterWarpCandidate::Rounded;
#else
    constexpr auto activeMode=WaterWarpCandidate::Folded;
#endif
    WaterRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&scene,true,&lighting,&probe,
        &local,&volume,true,&irradiance,&shadow,false,true)),"guard-only fixture creation");
    bool retained=true;
    require(FAILED(renderer.recordGuardFoldedCandidate(source,view,true,retained)) && !retained,
        "candidate requires original targets before recording");
    std::array<std::vector<float>,9> baseline;
    unsigned covered=0,invariantBits=0;
    bool alphaExact=true,fadeExact=true;
    unsigned rgbChanged=0;
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
    const unsigned activePhase=3,restorePhase=4;
    std::vector<float> counterColor; bool counterColorExact=false;
#else
    const unsigned activePhase=2,restorePhase=3;
#endif
    for(unsigned phase=0;phase<=restorePhase;++phase) {
        retained=false;
        auto selectedMode=phase==activePhase?activeMode:WaterWarpCandidate::Inactive;
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
        if(phase==2) selectedMode=WaterWarpCandidate::ProductFirst;
#endif
        const HRESULT recordResult=phase==0?renderer.record(source,view):phase==restorePhase?
            renderer.recordOriginalReplay(source,view,retained):
            renderer.recordGuardCandidate(source,view,selectedMode,retained);
        require(SUCCEEDED(recordResult),"original-negative-active-restore records");
        if(phase) require(retained,"candidate retains original VS/root/raster/target generation");
        bool overwrite=true;
        require(FAILED(renderer.recordGuardFoldedCandidate(source,view,true,overwrite)) && !overwrite,
            "candidate cannot overwrite an unsubmitted recording");
        std::array<CloudReadback,9> copies;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane==3?renderer.depthOutput():renderer.termOutput(plane-4);
            require(SUCCEEDED(copies[plane].create(device,resource,view.width,view.height)) &&
                SUCCEEDED(copies[plane].record(renderer.readbackCommands(),resource)),"nine owned candidate copies");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"candidate readback retirement");
        for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> data;
            require(SUCCEEDED(plane==3?copies[plane].copyR32f(data,true):copies[plane].copyRgba32f(data,true)),
                "retired full-frame candidate data");
            require(!data.empty() && std::all_of(data.begin(),data.end(),[](float x){return std::isfinite(x);}),
                "finite candidate MRTs and D32");
            if(!phase) {
                if(!plane) for(std::size_t at=3;at<data.size();at+=4) covered+=data[at]>0;
                baseline[plane]=std::move(data);
            }
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
            else if(phase==2) {
                if(plane==0) counterColor=data;
                if(plane==3) require(waterFrameBitsEqual(data,baseline[plane]),"counterpart original raster D32 exact");
            }
#endif
            else if(phase!=activePhase || (plane!=0 && plane!=4)) {
                if(!waterFrameBitsEqual(data,baseline[plane])) {
                    unsigned changed=0; float maximum=0;
                    for(std::size_t at=0;at<data.size();++at) {
                        changed+=std::memcmp(&data[at],&baseline[plane][at],sizeof(float))!=0;
                        maximum=std::max(maximum,std::abs(data[at]-baseline[plane][at]));
                    }
                    std::cerr<<"candidate fixture="<<fixture<<" phase="<<phase<<" plane="<<plane
                        <<" changedComponents="<<changed<<" maxDelta="<<maximum<<std::endl;
                }
                if(phase==activePhase) {
                    if(waterFrameBitsEqual(data,baseline[plane])) invariantBits|=1u<<plane;
                    if(plane==3) require(waterFrameBitsEqual(data,baseline[plane]),"active raster depth must remain bit exact");
                } else require(waterFrameBitsEqual(data,baseline[plane]),"negative/restore all nine planes must remain bit exact");
            }
            else {
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
                if(plane==0) {
                    counterColorExact=waterFrameBitsEqual(data,counterColor);
                    require(counterColorExact,"RGB-only control retains whole original product-first RGBA");
                }
#endif
                if(plane==0) for(std::size_t at=0;at<data.size();at+=4) {
                    bool changed=false;
                    for(unsigned channel=0;channel<3;++channel) changed=changed || data[at+channel]!=baseline[plane][at+channel];
                    rgbChanged+=changed;
                }
                for(std::size_t at=3;at<data.size();at+=4)
                    if(std::memcmp(&data[at],&baseline[plane][at],sizeof(float))!=0) {
                        if(plane==0) alphaExact=false; else fadeExact=false;
                    }
            }
        }
    }
    require(covered>0,"candidate raster fixture is nonvacuously covered");
    require(!requireRgbChange || rgbChanged>0,"captured boundary arithmetic reaches actual raster RGB, not an unused helper");
    auto stale=view; stale.width+=1;
    require(FAILED(renderer.recordGuardFoldedCandidate(source,stale,true,retained)) && !retained,
        "candidate rejects target extent mismatch");
    const bool admitted=waterWarpCandidateInvariants(invariantBits,alphaExact,fadeExact,alphaExact);
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
    require(admitted,"rounded candidate requires exact non-refraction planes, not merely smaller collateral");
#endif
    require(admitted==((invariantBits&waterWarpCandidateInvariantBits)==waterWarpCandidateInvariantBits && alphaExact && fadeExact),
        "shared admission rejects ANY compiler collateral, no numerical epsilon waiver");
    std::cout<<"[PASS] Guard-only raster fixture="<<fixture<<" mode="<<static_cast<unsigned>(activeMode)<<" covered="<<covered
        <<" negative/restoreNinePlanesExact=1 activeInvariantBits="<<invariantBits
        <<" alphaExact="<<alphaExact<<" fadeExact="<<fadeExact<<" activeAdmitted="<<admitted
        <<" changedRGBPixels="<<rgbChanged
#ifdef FIREDODO_WATER_RGB_ONLY_FOCUSED_TEST
        <<" originalProductFirstRGBAExact="<<counterColorExact<<" unchangedInvariantMask=1"
#endif
        <<" diagnosticOnly=1 productionAccepted=0\n";
    return admitted;
}
}
