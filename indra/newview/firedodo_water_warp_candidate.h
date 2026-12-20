// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
#include <utility>

namespace firedodo_native {
enum class WaterWarpCandidate : unsigned { None, Inactive, Folded, Rounded, RasterReference, ProductFirst, ProductFirstRgbOnly };
inline bool validWaterWarpCandidate(WaterWarpCandidate mode) {
    return static_cast<unsigned>(mode)<=static_cast<unsigned>(WaterWarpCandidate::ProductFirstRgbOnly);
}
inline constexpr unsigned waterWarpCandidateInvariantBits=(1u<<1)|(1u<<2)|(1u<<3)|(1u<<5)|(1u<<6)|(1u<<7)|(1u<<8);
inline bool waterWarpCandidateInvariants(unsigned exactPlanes,bool alphaExact,bool fadeExact,
    bool coverageExact) {
    return exactPlanes<=511u && (exactPlanes&waterWarpCandidateInvariantBits)==waterWarpCandidateInvariantBits &&
        alphaExact && fadeExact && coverageExact;
}
// Private PS dependency copy, not a default shader or sampler-policy change.
// The same native SampleLevel result and owned inverse projection feed only Z
// at the guard. Reference reconstruction, shoreline fade and .05 source stay
// original. Compiler dependencies can STILL perturb other arithmetic; an exact
// nine-plane negative/restore and active invariant gate remain mandatory.
inline bool waterWarpCandidateSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float decisionWarpZ=refPosition.z;";
    const auto at=candidate.find(marker);
    if(at==std::string::npos || candidate.find(marker,at+marker.size())!=std::string::npos) return false;
    candidate.replace(at,marker.size(),marker+R"(
#ifdef WATER_WARP_RASTER_REFERENCE
                // Coordinate hypothesis ONLY for the guard's depth lookup.
                // Keep original reference reconstruction, fade, refraction UV,
                // waves, lighting and raster geometry entirely on their paths.
                float2 guardReference=productionWaterRasterReference(input.position,sceneExtent,screenUv);
                float2 guardWarp=productionWaterDistort(guardReference,waveRaw,refScale,distanceToEye,fade);
                decisionWarpZ=productionWaterRoundedWarpZ(guardWarp,
                    sceneDepth.SampleLevel(sceneDepthSampler,guardWarp,0),shadowInverseProjection);
#elif defined(WATER_WARP_FOLDED_RECONSTRUCTION)
                decisionWarpZ=productionWaterFoldedWarpZ(distorted,
                    sceneDepth.SampleLevel(sceneDepthSampler,distorted,0),shadowInverseProjection);
#elif defined(WATER_WARP_PRODUCT_FIRST)
                decisionWarpZ=productionWaterProductFirstWarpZ(distorted,
                    sceneDepth.SampleLevel(sceneDepthSampler,distorted,0),shadowInverseProjection);
#elif defined(WATER_WARP_ROUNDED_RECONSTRUCTION)
                decisionWarpZ=productionWaterRoundedWarpZ(distorted,
                    sceneDepth.SampleLevel(sceneDepthSampler,distorted,0),shadowInverseProjection);
#endif
)");
    result=std::move(candidate); return true;
}
// Separate PRIVATE causal control. Preserve the ORIGINAL guard's UV for the
// diagnostic specular.R depth export; keep candidate UV ONLY for refraction
// RGB. Not a relaxed invariant mask or a production output contract. Both
// whole-frame RGB equality to ProductFirst and original-depth export equality
// must be measured. All other outputs and .05 remain under the original gates.
inline bool waterWarpRgbOnlyCandidateSource(const char* source,std::string& result) {
    result.clear();
    std::string candidate;
    if(!waterWarpCandidateSource(source,candidate)) return false;
    if(candidate.find("#ifdef WATER_WARP_RGB_ONLY")!=std::string::npos) return false;
    const std::string start="distorted=lerp(screenUv,distorted,saturate(mask*10));";
    const std::string guard="float decisionWarpZ=refPosition.z;";
    const std::string depth="output.specular=float4(sceneDepth.SampleLevel(sceneDepthSampler,distorted,0),mask,fresnel,1);";
    for(const auto& marker:{start,guard,depth}) {
        const auto at=candidate.find(marker);
        if(at==std::string::npos || candidate.find(marker,at+marker.size())!=std::string::npos) return false;
    }
    candidate.replace(candidate.find(start),start.size(),start+R"(
#ifdef WATER_WARP_RGB_ONLY
            float2 originalGuardedDistorted=distorted;
#endif
)");
    candidate.replace(candidate.find(guard),guard.size(),guard+R"(
#ifdef WATER_WARP_RGB_ONLY
                originalGuardedDistorted=productionWaterDepthGuard(screenUv,distorted,decisionWaterZ,decisionWarpZ);
#endif
)");
    candidate.replace(candidate.find(depth),depth.size(),R"(
#ifdef WATER_WARP_RGB_ONLY
            output.specular=float4(sceneDepth.SampleLevel(sceneDepthSampler,originalGuardedDistorted,0),mask,fresnel,1);
#else
)"+depth+R"(
#endif
)");
    result=std::move(candidate); return true;
}
}
