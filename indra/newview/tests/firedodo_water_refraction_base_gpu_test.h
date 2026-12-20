// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_output_shape_gpu_test.h"

namespace firedodo_native_test
{
// Separate source-copy controls, never live selectors or production admission.
inline void runWaterRefractionBaseGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<std::array<firedodo_native::CloudReadback,9>,5>& immutableModes,
    bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(renderer.output(0) && WaterOutputShapeTestAccess::retired(renderer) &&
        SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&device))),"base-color retained retired device");
    const std::array<const char*,3> policies{{"color-refraction-base-mad",
        "color-refraction-base-precise","color-refraction-base-zero"}};
    const std::array<const char*,5> names{{"original","noexports","bit4","zero","full"}};
    std::array<std::array<std::vector<float>,9>,5> immutableValues;
    for(unsigned mode=0;mode<5;++mode) for(unsigned plane=0;plane<9;++plane)
        require(SUCCEEDED(plane==8?immutableModes[mode][plane].copyR32f(immutableValues[mode][plane],true):
            immutableModes[mode][plane].copyRgba32f(immutableValues[mode][plane],true)),
            "base-color independent immutable mode anchors");
    const std::vector<float> productionBefore(immutableValues[0][0].size(),0.f);
    for(const auto* policy:policies) {
        std::array<CloudReadback,2> computed;
        std::vector<float> computedColor,computedDepth;
        for(unsigned mode=0;mode<5;++mode) for(unsigned pass=0;pass<2;++pass) {
            const bool restore=pass==1,negative=std::strcmp(policy,"color-refraction-base-zero")==0;
            WaterOutputShapeTestAccess access; bool exactBytecode=false,retained=false;
            if(!restore) require(SUCCEEDED(access.install(renderer,mode,exactBytecode,false,false,policy)) &&
                !exactBytecode && access.retainedInterface(),"base-color independent source oracle/strict compile/retained state");
            require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
                recordWaterOutputShapeMode(renderer,source,view,mode)) && (!restore || retained),
                "base-color normal record and immediate original restoration");
            if(!restore) require(!access.restore() && access.retainedInterface(),"base-color no premature PSO restore");
            std::array<CloudReadback,9> reads;
            for(unsigned plane=0;plane<9;++plane) {
                auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
                require(SUCCEEDED(reads[plane].create(device.Get(),resource,view.width,view.height)) &&
                    SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"base-color nine plane copies");
            }
            require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
                WaterOutputShapeTestAccess::retired(renderer),"base-color actual queue retirement");
            if(!restore) require(access.restore(),"base-color exact saved PSO restore after retirement");
            unsigned exactPlanes=0,changedPlaneMask=0;
            const auto reference=restore?0u:mode;
            for(unsigned plane=0;plane<9;++plane) {
                bool exact=false;
                require(SUCCEEDED(immutableModes[reference][plane].comparePixelBits(reads[plane],true,exact)),
                    "base-color all-nine byte comparisons");
                exactPlanes+=exact;
                if(!exact) changedPlaneMask|=1u<<plane;
                if(restore) require(exact,"base-color immutable original restoration exact all nine");
                std::vector<float> preserved;
                require(SUCCEEDED(plane==8?immutableModes[reference][plane].copyR32f(preserved,true):
                    immutableModes[reference][plane].copyRgba32f(preserved,true)) &&
                    waterFrameBitsEqual(preserved,immutableValues[reference][plane]),"base-color baseline remains immutable");
            }
            std::vector<float> color,depth;
            require(SUCCEEDED(reads[0].copyRgba32f(color,true)) && SUCCEEDED(reads[8].copyR32f(depth,true)),
                "base-color decoded retired readbacks");
            WaterBaselineTrace trace;
            require(inspectWaterBaseline(immutableValues[reference][0],color,immutableValues[reference][8],depth,
                productionBefore,immutableValues[0][0],view.width,view.height,true,trace) &&
                trace.alphaBitPixels==0 && trace.exactDepth && trace.coverageAdded==0 && trace.coverageLost==0,
                "base-color RGB measured only; alpha/coverage/D32 must remain exact");
            if(!restore && negative) require(trace.rgbBitPixels>0,"base-color zero negative proves active first assignment");
            bool pairAvailable=false,pairExactColor=false,pairExactDepth=false;
            std::size_t pairRgb=0;
            if(!restore && mode==1) {
                computedColor=color; computedDepth=depth;
                computed[0]=std::move(reads[0]); computed[1]=std::move(reads[8]);
            }
            if(!restore && mode==3) {
                WaterBaselineTrace pair;
                require(SUCCEEDED(computed[0].comparePixelBits(reads[0],true,pairExactColor)) &&
                    SUCCEEDED(computed[1].comparePixelBits(reads[8],true,pairExactDepth)) &&
                    inspectWaterBaseline(computedColor,color,computedDepth,depth,productionBefore,immutableValues[0][0],
                        view.width,view.height,true,pair) && pair.exactRGBA==pairExactColor &&
                        pair.exactDepth==pairExactDepth && pairExactDepth,"base-color independent computed/zero pair raw/decoded");
                pairAvailable=true; pairRgb=pair.rgbBitPixels;
            }
            if(mode>=1) {
                std::vector<float> preservedColor,preservedDepth;
                require(SUCCEEDED(computed[0].copyRgba32f(preservedColor,true)) &&
                    SUCCEEDED(computed[1].copyR32f(preservedDepth,true)) &&
                    waterFrameBitsEqual(preservedColor,computedColor) && waterFrameBitsEqual(preservedDepth,computedDepth),
                    "base-color private candidate anchor survives all later passes");
            }
            std::cout<<"[INFO] Refraction base GPU clipped="<<clipped<<" schlick="<<schlick<<" mode="<<names[mode]
                <<" policy="<<policy<<" restore="<<restore<<" negative="<<negative<<" exactPlanes="<<exactPlanes
                <<" changedPlaneMask="<<changedPlaneMask<<" rgbBitPixelsMode="<<trace.rgbBitPixels
                <<" pairAvailable="<<pairAvailable<<" pairExactRGBA="<<pairExactColor<<" pairExactDepth="<<pairExactDepth
                <<" pairRGB="<<pairRgb<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
        }
    }
    std::cout<<"[PASS] Refraction base GPU: three private policies/five modes, active zero negative, independent candidate pair, "
        "actual retirement and all-nine immediate original restores; compiler precision scope not assumed local, NOT live parity"<<std::endl;
}
}
