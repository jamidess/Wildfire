// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_observer_compile_control.h"
namespace firedodo_native_test {
// Test binary only. Enter through ZeroExportEarly so the record class denies
// stage publication regardless of the selected value mask, including mask31.
inline bool observerValueMaskGpuEnabled=false;
inline unsigned observerValueMaskGpu=0;
inline bool observerValueMaskFromZeroSource(std::string& source,unsigned mask) {
    if(mask>31)return false;
    const std::array<std::string,5> fields{{"reference","warp","depth","guard","dispersion"}};
    const std::array<std::string,5> values{{"refractionReference","refractionWarp","refractionDepth","refractionFadeGuard","refractionDispersion"}};
    auto candidate=source;
    for(std::size_t i=0;i<fields.size();++i) {
        const auto zero="waterStageRecords[stageSlot]."+fields[i]+"=float4(0,0,0,0);\n";
        const auto original="waterStageRecords[stageSlot]."+fields[i]+"="+values[i]+";\n";
        const auto at=candidate.find(zero);
        if(at==std::string::npos || candidate.find(zero,at+zero.size())!=std::string::npos ||
            candidate.find(original)!=std::string::npos)return false;
        candidate.replace(at,zero.size(),original);
    }
    if(!firedodo_native::waterObserverValueMaskSource(candidate,mask))return false;
    source.swap(candidate);return true;
}
inline bool observerValueMaskGpuSource(std::string& source,bool refraction,bool buffered) {
    if(!observerValueMaskGpuEnabled || !refraction || !buffered)return true;
    return observerValueMaskFromZeroSource(source,observerValueMaskGpu);
}
}
#define FIREDODO_WATER_FRAME_TEST_SOURCE_TRANSFORM firedodo_native_test::observerValueMaskGpuSource
