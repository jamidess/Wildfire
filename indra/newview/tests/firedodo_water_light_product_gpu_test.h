// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_output_shape_gpu_test.h"
#include "firedodo_water_light_product_live_gpu_test.h"

namespace firedodo_native_test
{
// Separate source-copy controls, never live selectors or production admission.
inline void runWaterLightProductGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    std::array<std::array<firedodo_native::CloudReadback,9>,5>& immutableModes,
    bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(renderer.output(0) && WaterOutputShapeTestAccess::retired(renderer) &&
        SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&device))),"light-product retained retired device");
    const std::array<const char*,4> policies{{"color-direct-product-grouped",
        "color-reflection-product-grouped","color-direct-contribution-zero","color-reflection-contribution-zero"}};
    const std::array<const char*,5> names{{"original","noexports","bit4","zero","full"}};
    std::array<std::array<std::vector<float>,9>,5> immutableValues;
    for(unsigned mode=0;mode<5;++mode) for(unsigned plane=0;plane<9;++plane)
        require(SUCCEEDED(plane==8?immutableModes[mode][plane].copyR32f(immutableValues[mode][plane],true):
            immutableModes[mode][plane].copyRgba32f(immutableValues[mode][plane],true)),
            "light-product independent immutable mode anchors");
    const std::vector<float> productionBefore(immutableValues[0][0].size(),0.f);
    for(const auto* policy:policies) {
        std::array<CloudReadback,2> computed;
        std::vector<float> computedColor,computedDepth;
        for(unsigned mode=0;mode<5;++mode) for(unsigned pass=0;pass<2;++pass) {
            const bool restore=pass==1,negative=std::strcmp(policy,"color-direct-contribution-zero")==0 ||
                std::strcmp(policy,"color-reflection-contribution-zero")==0;
            WaterOutputShapeTestAccess access; bool exactBytecode=false,retained=false;
            if(!restore) require(SUCCEEDED(access.install(renderer,mode,exactBytecode,false,false,policy)) &&
                !exactBytecode && access.retainedInterface(),"light-product independent source oracle/strict compile/retained state");
            require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
                recordWaterOutputShapeMode(renderer,source,view,mode)) && (!restore || retained),
                "light-product normal record and immediate original restoration");
            if(!restore) require(!access.restore() && access.retainedInterface(),"light-product no premature PSO restore");
            std::array<CloudReadback,9> reads;
            for(unsigned plane=0;plane<9;++plane) {
                auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
                require(SUCCEEDED(reads[plane].create(device.Get(),resource,view.width,view.height)) &&
                    SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"light-product nine plane copies");
            }
            require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
                WaterOutputShapeTestAccess::retired(renderer),"light-product actual queue retirement");
            if(!restore) require(access.restore(),"light-product exact saved PSO restore after retirement");
            unsigned exactPlanes=0,changedPlaneMask=0;
            const auto reference=restore?0u:mode;
            for(unsigned plane=0;plane<9;++plane) {
                bool exact=false;
                require(SUCCEEDED(immutableModes[reference][plane].comparePixelBits(reads[plane],true,exact)),
                    "light-product all-nine byte comparisons");
                exactPlanes+=exact;
                if(!exact) changedPlaneMask|=1u<<plane;
                if(restore) require(exact,"light-product immutable original restoration exact all nine");
                std::vector<float> preserved;
                require(SUCCEEDED(plane==8?immutableModes[reference][plane].copyR32f(preserved,true):
                    immutableModes[reference][plane].copyRgba32f(preserved,true)) &&
                    waterFrameBitsEqual(preserved,immutableValues[reference][plane]),"light-product baseline remains immutable");
            }
            std::vector<float> color,depth;
            require(SUCCEEDED(reads[0].copyRgba32f(color,true)) && SUCCEEDED(reads[8].copyR32f(depth,true)),
                "light-product decoded retired readbacks");
            WaterBaselineTrace trace;
            require(inspectWaterBaseline(immutableValues[reference][0],color,immutableValues[reference][8],depth,
                productionBefore,immutableValues[0][0],view.width,view.height,true,trace) &&
                trace.alphaBitPixels==0 && trace.exactDepth && trace.coverageAdded==0 && trace.coverageLost==0,
                "light-product RGB measured only; alpha/coverage/D32 must remain exact");
            if(!restore && negative) require(trace.rgbBitPixels>0,"light-product zero negatives prove active light contributions");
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
                        pair.exactDepth==pairExactDepth && pairExactDepth,"light-product independent computed/zero pair raw/decoded");
                pairAvailable=true; pairRgb=pair.rgbBitPixels;
            }
            if(mode>=1) {
                std::vector<float> preservedColor,preservedDepth;
                require(SUCCEEDED(computed[0].copyRgba32f(preservedColor,true)) &&
                    SUCCEEDED(computed[1].copyR32f(preservedDepth,true)) &&
                    waterFrameBitsEqual(preservedColor,computedColor) && waterFrameBitsEqual(preservedDepth,computedDepth),
                    "light-product private candidate anchor survives all later passes");
            }
            std::cout<<"[INFO] Light product GPU clipped="<<clipped<<" schlick="<<schlick<<" mode="<<names[mode]
                <<" policy="<<policy<<" restore="<<restore<<" negative="<<negative<<" exactPlanes="<<exactPlanes
                <<" changedPlaneMask="<<changedPlaneMask<<" rgbBitPixelsMode="<<trace.rgbBitPixels
                <<" pairAvailable="<<pairAvailable<<" pairExactRGBA="<<pairExactColor<<" pairExactDepth="<<pairExactDepth
                <<" pairRGB="<<pairRgb<<" originalNotRebased=1 productionAccepted=0"<<std::endl;
        }
    }
    std::cout<<"[PASS] Light product GPU: four private policies/five modes, active contribution zero negatives, independent candidate pair, "
        "actual retirement and all-nine immediate original restores; product grouping not assumed bit-exact, NOT live parity"<<std::endl;
}
// Independent fully lit fixture anchors: never reuse/rebase the old shadowed
// shoreline anchors. Shadowing may suppress the old fixture's direct light.
inline void runWaterLightProductOwnedGpu(firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,
    bool clipped,unsigned schlick)
{
    using namespace firedodo_native;
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(renderer.output(0) && WaterOutputShapeTestAccess::retired(renderer) &&
        SUCCEEDED(renderer.output(0)->GetDevice(IID_PPV_ARGS(&device))),"light-product owned retired device");
    std::array<std::array<CloudReadback,9>,5> anchors;
    for(unsigned mode=0;mode<5;++mode) for(unsigned pass=0;pass<2;++pass) {
        const bool restore=pass==1; bool retained=false;
        require(SUCCEEDED(restore?renderer.recordOriginalReplay(source,view,retained):
            recordWaterOutputShapeMode(renderer,source,view,mode)) && (!restore || retained),
            "light-product own unqualified baseline and immediate original record");
        std::array<CloudReadback,9> copies;
        auto& reads=restore?copies:anchors[mode];
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane<8?renderer.termOutput(plane-3):renderer.depthOutput();
            require(SUCCEEDED(reads[plane].create(device.Get(),resource,view.width,view.height)) &&
                SUCCEEDED(reads[plane].record(renderer.readbackCommands(),resource)),"light-product own nine-plane baseline copies");
        }
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)) &&
            WaterOutputShapeTestAccess::retired(renderer),"light-product own baseline actually retired");
        for(unsigned plane=0;plane<9;++plane) {
            CloudReadbackStats stats;
            require(SUCCEEDED(reads[plane].inspect(stats)) && stats.finite,"light-product finite independent baseline");
            if(restore) {
                bool exact=false;
                require(SUCCEEDED(anchors[0][plane].comparePixelBits(reads[plane],true,exact)) && exact,
                    "light-product own original all-nine restoration before controls");
            }
        }
        std::cout<<"[INFO] Light product owned baseline clipped="<<clipped<<" schlick="<<schlick
            <<" mode="<<mode<<" restore="<<restore<<" ownedLitShadowMaps=1 independentAnchors=1"
            <<" originalNotRebased=1 productionAccepted=0"<<std::endl;
    }
    runWaterLightProductGpu(renderer,source,view,anchors,clipped,schlick);
    runWaterLightProductLiveGpu(renderer,source,view,anchors,clipped,schlick);
}
}
