// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_output_shape_gpu_test.h"

namespace firedodo_native_test
{
// Exercise the real selector path; do not install a test-only replacement PSO.
inline void runWaterLightProductLiveGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<std::array<firedodo_native::CloudReadback,9>,5>& immutable,
    bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(WaterOutputShapeTestAccess::retired(renderer) &&
        SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&device))),"live light retired device");
    std::array<std::array<CloudReadback,9>,2> pairAnchors;
    std::array<std::array<std::vector<float>,9>,2> pairValues;
    std::array<std::array<std::vector<float>,9>,5> baselineValues;
    for(unsigned baseline=0;baseline<5;++baseline) for(unsigned plane=0;plane<9;++plane)
        require(SUCCEEDED(plane==8?immutable[baseline][plane].copyR32f(baselineValues[baseline][plane],true):
            immutable[baseline][plane].copyRgba32f(baselineValues[baseline][plane],true)),"live light independent anchors");
    const std::vector<float> before(baselineValues[0][0].size(),0.f);
    for(unsigned factor=40;factor<46;++factor) for(unsigned pass=0;pass<2;++pass) {
        const bool restore=pass==1,negative=factor>=44;
        const auto mode=static_cast<WaterObserverIsolation>(factor+1);
        bool retained=false;
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordObserverIsolation(source,view,mode,retained)) && retained,"live light normal runtime API");
        std::array<CloudReadback,9> local;
        const unsigned pair=factor<42?0u:1u;
        auto& reads=!restore && (factor==40 || factor==42)?pairAnchors[pair]:local;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(device.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"live light nine plane readbacks");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
            WaterOutputShapeTestAccess::retired(renderer) &&
            (restore || WaterOutputShapeTestAccess::liveLightProductBytecode(renderer,mode)),
            "live light actual retirement, independent strict PS blob, retained VS/root/raster state");
        for(unsigned baseline=0;baseline<5;++baseline) for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?immutable[baseline][plane].copyR32f(preserved,true):
                immutable[baseline][plane].copyRgba32f(preserved,true)) &&
                waterFrameBitsEqual(preserved,baselineValues[baseline][plane]),"live light all unqualified anchors unchanged");
            if(restore && baseline==0) {
                bool exact=false;
                require(SUCCEEDED(immutable[0][plane].comparePixelBits(reads[plane],true,exact)) && exact,
                    "live light immediate ORIGINAL restoration bit exact all nine planes");
            }
        }
        std::vector<float> color,depth;
        require(SUCCEEDED(reads[0].copyRgba32f(color,true)) && SUCCEEDED(reads[8].copyR32f(depth,true)),"live light decoded copies");
        WaterBaselineTrace original,activity;
        require(inspectWaterBaseline(baselineValues[0][0],color,baselineValues[0][8],depth,before,baselineValues[0][0],
            view.width,view.height,true,original) && original.alphaBitPixels==0 && original.exactDepth &&
            original.coverageAdded==0 && original.coverageLost==0,"live light original alpha/coverage/D32 exact");
        bool pairRGBA=false,pairDepth=false;
        if(!restore && (factor==40 || factor==42)) for(unsigned plane=0;plane<9;++plane)
            require(SUCCEEDED(plane==8?reads[plane].copyR32f(pairValues[pair][plane],true):
                reads[plane].copyRgba32f(pairValues[pair][plane],true)),"live light private grouped anchors");
        if(!restore && (factor==41 || factor==43)) {
            WaterBaselineTrace paired;
            require(SUCCEEDED(pairAnchors[pair][0].comparePixelBits(reads[0],true,pairRGBA)) &&
                SUCCEEDED(pairAnchors[pair][8].comparePixelBits(reads[8],true,pairDepth)) &&
                inspectWaterBaseline(pairValues[pair][0],color,pairValues[pair][8],depth,before,baselineValues[0][0],
                    view.width,view.height,true,paired) && paired.exactRGBA==pairRGBA && paired.exactDepth==pairDepth && pairDepth,
                "live light own grouped computed/zero main and D32 raw/decoded agreement");
            std::vector<float> zero,full;
            require(SUCCEEDED(reads[4].copyRgba32f(zero,true)) && SUCCEEDED(immutable[4][4].copyRgba32f(full,true)),"live light zero semantics");
            std::size_t nonzero=0;
            for(std::size_t c=0;c<zero.size();++c) {
                require(waterBaselineFloatBits(zero[c])==waterBaselineFloatBits(0.f),"live light bit2 literal positive zero");
                nonzero+=full[c]!=0.f;
            }
            bool bit4=false;
            require(nonzero>0 && SUCCEEDED(immutable[4][5].comparePixelBits(reads[5],true,bit4)) && bit4,
                "live light nonvacuous bit2 and retained linear0 bit4 exact");
        }
        if(!restore && negative)
            require(inspectWaterBaseline(baselineValues[1][0],color,baselineValues[1][8],depth,before,baselineValues[0][0],
                view.width,view.height,true,activity) && activity.rgbBitPixels>0 && activity.alphaBitPixels==0 &&
                activity.exactDepth && activity.coverageAdded==0 && activity.coverageLost==0,
                "live light contribution negative active vs independent unqualified NOEXPORTS, not ORIGINAL observer noise");
        for(unsigned anchored=0;anchored<2;++anchored) if(factor>=40+anchored*2) for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?pairAnchors[anchored][plane].copyR32f(preserved,true):
                pairAnchors[anchored][plane].copyRgba32f(preserved,true)) &&
                waterFrameBitsEqual(preserved,pairValues[anchored][plane]),"live light grouped anchors survive later negatives/restores");
        }
        std::cout<<"[INFO] Live light GPU clipped="<<clipped<<" schlick="<<schlick<<" factor="<<factor
            <<" restore="<<restore<<" restorePlanes="<<(restore?9:0)<<" pairRGBA="<<pairRGBA<<" pairDepth="<<pairDepth
            <<" rgbOriginal="<<original.rgbBitPixels<<" activeRgbNoExports="<<activity.rgbBitPixels
            <<" originalNotRebased=1 fullNotRebased=1 productionAccepted=0"<<std::endl;
    }
    std::cout<<"[PASS] Live light six controls via normal runtime API; own pair anchors, active negatives vs NOEXPORTS, strict independent blobs, all-nine immediate ORIGINAL restores; fixture only"<<std::endl;
}
}
