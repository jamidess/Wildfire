// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <string>

namespace firedodo_native {
// Private diagnostics: only Export can publish complete refraction stages.
enum class WaterObserverCompileControl {
    Export=0, DeadExportEarly=1, DeadExportNoEarly=2, ZeroExportEarly=3,
    ReferenceObservation=8, WarpObservation=9, DepthObservation=10,
    GuardObservation=11, DispersionObservation=12, FullObservation=13
};
inline bool waterObserverObservationMask(WaterObserverCompileControl mode,unsigned& mask) {
    switch(mode) {
    case WaterObserverCompileControl::ZeroExportEarly:mask=0;return true;
    case WaterObserverCompileControl::ReferenceObservation:mask=1;return true;
    case WaterObserverCompileControl::WarpObservation:mask=2;return true;
    case WaterObserverCompileControl::DepthObservation:mask=4;return true;
    case WaterObserverCompileControl::GuardObservation:mask=8;return true;
    case WaterObserverCompileControl::DispersionObservation:mask=16;return true;
    case WaterObserverCompileControl::FullObservation:mask=31;return true;
    default:return false;
    }
}
inline bool waterObserverCompileControlValid(WaterObserverCompileControl mode) {
    unsigned mask=0;
    return mode==WaterObserverCompileControl::Export || mode==WaterObserverCompileControl::DeadExportEarly ||
        mode==WaterObserverCompileControl::DeadExportNoEarly || waterObserverObservationMask(mode,mask);
}
// Fixed private observation modes only, no user-selectable arbitrary mask.
// All observation modes (including full31) must never publish stage records.
inline bool waterObserverValueMaskSource(std::string& source,unsigned mask) {
    if(mask>31u)return false;
    const std::array<std::string,5> fields{{"reference","warp","depth","guard","dispersion"}};
    const std::array<std::string,5> values{{"refractionReference","refractionWarp","refractionDepth","refractionFadeGuard","refractionDispersion"}};
    std::array<std::string,5> stores{};
    for(std::size_t i=0;i<stores.size();++i)
        stores[i]="waterStageRecords[stageSlot]."+fields[i]+"="+values[i]+";\n";
    const std::array<std::string,4> guards{{
        "#ifdef WATER_REFRACTION\nuint2 stagePixel=",
        "InterlockedAdd(waterStageRecords[stageSlot].metadata.x,1u,previousStageWriter);",
        "waterStageRecords[stageSlot].metadata.yzw=uint3(stageRequest.zw,0x57425246u);",
        "#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n"}};
    const auto unique=[&source](const std::string& marker) {
        const auto at=source.find(marker);
        return at!=std::string::npos && source.find(marker,at+marker.size())==std::string::npos;
    };
    for(const auto& marker:stores)if(!unique(marker))return false;
    for(const auto& marker:guards)if(!unique(marker))return false;
    auto candidate=source;
    for(std::size_t i=0;i<stores.size();++i)if(!(mask&(1u<<i))) {
        const auto replacement="waterStageRecords[stageSlot]."+fields[i]+"=float4(0,0,0,0);\n";
        candidate.replace(candidate.find(stores[i]),stores[i].size(),replacement);
    }
    source.swap(candidate);return true;
}
inline bool waterObserverCompileControlSource(std::string& shader,WaterObserverCompileControl mode) {
    if(!waterObserverCompileControlValid(mode))return false;
    if(mode==WaterObserverCompileControl::Export)return true;
    unsigned mask=0;
    if(waterObserverObservationMask(mode,mask))return waterObserverValueMaskSource(shader,mask);
    const std::string start="#ifdef WATER_REFRACTION\nuint2 stagePixel=";
    const std::string early="#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n";
    const auto at=shader.find(start),earlyAt=shader.find(early);
    if(at==std::string::npos || earlyAt==std::string::npos ||
        shader.find(start,at+start.size())!=std::string::npos ||
        shader.find(early,earlyAt+early.size())!=std::string::npos)return false;
    const auto end=shader.find("\n#endif\n",at);
    if(end==std::string::npos)return false;
    auto candidate=shader;
    candidate.erase(at,end+8-at); // Keep every original MRT and the moved normal.
    if(mode==WaterObserverCompileControl::DeadExportNoEarly)
        candidate.erase(candidate.find(early),early.size());
    shader.swap(candidate);return true;
}
} // namespace firedodo_native
