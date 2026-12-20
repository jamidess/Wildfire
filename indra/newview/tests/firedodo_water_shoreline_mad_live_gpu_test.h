// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_output_shape_gpu_test.h"

namespace firedodo_native_test
{
inline void runWaterShorelineMadLiveGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<firedodo_native::CloudReadback,9>& immutableOriginal,
    std::array<firedodo_native::CloudReadback,9>& immutableFull,bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> fieldDevice;
    require(renderer.output(0) && SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&fieldDevice))),"live shoreline-MAD retained device");
    std::array<CloudReadback,9> computedAnchor;
    std::array<std::vector<float>,9> computedValues;
    std::vector<float> originalColor,originalDepth;
    require(SUCCEEDED(immutableOriginal[0].copyRgba32f(originalColor,true)) &&
        SUCCEEDED(immutableOriginal[8].copyR32f(originalDepth,true)),"live shoreline-MAD immutable original independent");
    const std::vector<float> productionBefore(originalColor.size(),0.f);
    for(unsigned pass=0;pass<4;++pass) {
        const bool restore=pass==1 || pass==3;
        const auto mode=pass==0?WaterObserverIsolation::PixelShorelineMadComputed:
            WaterObserverIsolation::PixelShorelineMadConstantZeroLinear0;
        bool retained=false;
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordObserverIsolation(source,view,mode,retained)) && retained,
            "live shoreline-MAD normal API preserves interface and immediately restores original");
        std::array<CloudReadback,9> localReads;
        auto& reads=pass==0?computedAnchor:localReads;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(fieldDevice.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"live shoreline-MAD copies all nine planes");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"live shoreline-MAD actual queue retirement");
        const bool retired=WaterOutputShapeTestAccess::retired(renderer);
        require(retired && (restore || WaterOutputShapeTestAccess::liveFieldOrderBytecode(renderer,mode,false,false,true)),
            "live shoreline-MAD bytecode exactly matches frozen offline compile policy and retained raster/VS/root");
        std::vector<float> fieldColor,fieldDepth;
        require(SUCCEEDED(reads[0].copyRgba32f(fieldColor,retired)) && SUCCEEDED(reads[8].copyR32f(fieldDepth,retired)),
            "live shoreline-MAD decoded readbacks require actual completion");
        WaterBaselineTrace originalTrace;
        require(inspectWaterBaseline(originalColor,fieldColor,originalDepth,fieldDepth,productionBefore,originalColor,
            view.width,view.height,retired,originalTrace) && originalTrace.alphaBitPixels==0 && originalTrace.exactDepth &&
            originalTrace.coverageAdded==0 && originalTrace.coverageLost==0,
            "live shoreline-MAD candidate RGB measured against immutable original; alpha/coverage/D32 exact");
        unsigned restorePlanes=0;
        for(unsigned plane=0;plane<9;++plane) {
            if(restore) {
                bool exact=false;
                require(SUCCEEDED(immutableOriginal[plane].comparePixelBits(reads[plane],retired,exact)) && exact,
                    "live shoreline-MAD original immediate restore exact on all nine planes");
                ++restorePlanes;
            }
            if(pass==0) require(SUCCEEDED(plane==8?reads[plane].copyR32f(computedValues[plane],retired):
                reads[plane].copyRgba32f(computedValues[plane],retired)),"live shoreline-MAD independent immutable anchor");
            std::vector<float> preserved;
            require(SUCCEEDED(plane==8?computedAnchor[plane].copyR32f(preserved,retired):
                computedAnchor[plane].copyRgba32f(preserved,retired)) && waterFrameBitsEqual(preserved,computedValues[plane]),
                "live shoreline-MAD all nine anchor planes survive later export and restore");
        }
        bool exactPairColor=false,exactPairDepth=false;
        if(pass==2) {
            require(SUCCEEDED(computedAnchor[0].comparePixelBits(reads[0],retired,exactPairColor)) &&
                SUCCEEDED(computedAnchor[8].comparePixelBits(reads[8],retired,exactPairDepth)),"live shoreline-MAD independent whole pair bytes");
            WaterBaselineTrace pairTrace;
            require(inspectWaterBaseline(computedValues[0],fieldColor,computedValues[8],fieldDepth,productionBefore,originalColor,
                view.width,view.height,retired,pairTrace) && pairTrace.exactRGBA==exactPairColor && pairTrace.exactDepth==exactPairDepth &&
                exactPairDepth,"live shoreline-MAD pair byte/decoded agreement; original/full never rebased");
            std::vector<float> zeroDirect,fullDirect;
            require(SUCCEEDED(reads[4].copyRgba32f(zeroDirect,retired)) &&
                SUCCEEDED(immutableFull[4].copyRgba32f(fullDirect,retired)),"live shoreline-MAD zero semantics independently decoded");
            std::size_t fullNonzero=0;
            for(std::size_t c=0;c<zeroDirect.size();++c) {
                require(waterBaselineFloatBits(zeroDirect[c])==waterBaselineFloatBits(0.f),"live shoreline-MAD bit2 literal positive zero");
                fullNonzero+=fullDirect[c]!=0.f;
            }
            bool bit4Exact=false;
            require(fullNonzero>0 && SUCCEEDED(immutableFull[5].comparePixelBits(reads[5],retired,bit4Exact)) && bit4Exact,
                "live shoreline-MAD nonvacuous bit2 and exact retained bit4");
        }
        std::cout<<"[INFO] Live shoreline-MAD GPU clipped="<<clipped<<" schlick="<<schlick<<" pass="<<pass
            <<" factor="<<(restore?-1:pass==0?38:39)<<" restore="<<restore<<" restorePlanes="<<restorePlanes
            <<" exactPairRGBA="<<exactPairColor<<" exactPairDepth="<<exactPairDepth
            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
    }
    std::cout<<"[PASS] Live shoreline-MAD pair via normal runtime API: independent immutable anchor, whole main/D32 comparison, nonvacuous zero/bit4, exact all-nine-plane immediate original restores; controlled fixture only"<<std::endl;
}
}
