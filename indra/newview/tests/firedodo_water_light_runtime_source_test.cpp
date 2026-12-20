// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only independent source/mapping guards. No device or GPU submission.
#define NOMINMAX
#include <windows.h>
#include <iostream>
#include "../firedodo_native_water_pipeline.h"
#include "firedodo_water_light_product_source_control.h"

int main() {
    using namespace firedodo_native;
    const std::array<unsigned,46> masks{{0,0,0,3,12,16,31,15,19,28,14,13,11,7,6,2,4,6,6,6,
        0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,0}};
    const std::array<unsigned,46> components{{0,0,0,3,0,0,3,3,3,0,3,0,3,3,3,3,0,1,2,0,
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}};
    const std::string original=nativeWaterShader();
    static_assert(waterObserverIsolationCount==46 && waterObserverExistingIsolationCount==20,"stable selector counts");
    for(unsigned factor=0;factor<46;++factor) {
        const auto mode=static_cast<WaterObserverIsolation>(factor+1);
        if(waterObserverExportMask(mode)!=masks[factor] || waterObserverWave1Components(mode)!=components[factor] ||
            waterObserverDirectProduct(mode)!=(factor==40 || factor==41) ||
            waterObserverReflectionProduct(mode)!=(factor==42 || factor==43) ||
            waterObserverLightProduct(mode)!=(factor>=40)) return 1;
        if(factor<40) continue;
        const char* policy=factor<42?"color-direct-product-grouped":factor<44?"color-reflection-product-grouped":
            factor==44?"color-direct-contribution-zero":"color-reflection-contribution-zero";
        std::string runtime,offline,rejected="stale";
        if(!waterObserverLightProductSource(original.c_str(),mode,runtime) ||
            !waterOfflineLightProductSource(original.c_str(),policy,offline) || runtime!=offline || original!=nativeWaterShader()) return 1;
        for(const std::string& invalid:{std::string("missing"),runtime,original+original,original+runtime}) {
            rejected="stale";
            if(waterObserverLightProductSource(invalid.c_str(),mode,rejected) || !rejected.empty()) return 1;
        }
        if(waterObserverLightProductSource(nullptr,mode,rejected) || !rejected.empty()) return 1;
        std::cout<<"RuntimeWaterLightSource factor="<<factor<<" exportMask="<<masks[factor]
            <<" components="<<components[factor]<<" independentWholeSource=1 atomicGuards=1 defaultImmutable=1 deviceCreated=0\n";
    }
    for(const auto mode:{WaterObserverIsolation::None,WaterObserverIsolation::PixelNoExports,
        static_cast<WaterObserverIsolation>(99)}) {
        std::string rejected="stale";
        if(waterObserverLightProductSource(original.c_str(),mode,rejected) || !rejected.empty()) return 1;
    }
    std::cout<<"RuntimeWaterLightSource complete=1 selectors=46 old40Preserved=1 policies=4 newFactors=6 deviceCreated=0 gpuSubmitted=0\n";
    return 0;
}
