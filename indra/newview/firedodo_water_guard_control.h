// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_refraction_probe.h"
#include <cstdint>
#include <algorithm>
#include <vector>
#include <cstring>

namespace firedodo_native
{
struct WaterGuardPointCandidate
{
    std::uint32_t x=0,y=0;
    float score=0;
    bool eligible=false;
};
// Distinct from the equal-depth warped-Z arithmetic control. This admits only
// a sampled-depth AND guard disagreement; the caller must still supply its
// exact color/raw-raster/water-Z admission. No CPU texel rule certifies a GPU
// selection and no change to the production epsilon is implied.
inline bool waterDepthBoundaryGuardEligible(const WaterRefractionPacket& gl,
    const WaterRefractionPacket& native)
{
    return validWaterRefractionPacket(gl) && validWaterRefractionPacket(native) &&
        gl[2][2]!=native[2][2] && gl[2][3]!=native[2][3] && gl[3][3]!=native[3][3];
}
inline bool waterDepthBoundaryGuardBaselineExact(const WaterRefractionPacket& baseline,
    const WaterRefractionPacket& negative,const std::array<float,4>& originalRGBA,
    const std::array<float,4>& negativeRGBA)
{
    if(!validWaterRefractionPacket(baseline) || !validWaterRefractionPacket(negative)) return false;
    for(unsigned c=0;c<4;++c)
        if(!std::isfinite(originalRGBA[c]) || !std::isfinite(negativeRGBA[c])) return false;
    return std::memcmp(baseline.data(),negative.data(),sizeof(baseline))==0 &&
        std::memcmp(originalRGBA.data(),negativeRGBA.data(),sizeof(originalRGBA))==0;
}
// Highest-error eligible UNIQUE pixels first; duplicate region maxima are not
// independent evidence. Ties retain input priority. The limit cannot exceed four.
inline std::vector<std::size_t> selectWaterGuardPoints(
    const std::vector<WaterGuardPointCandidate>& candidates,unsigned limit=4)
{
    std::vector<std::size_t> ordered,selected;
    for(std::size_t i=0;i<candidates.size();++i)
        if(candidates[i].eligible && std::isfinite(candidates[i].score) && candidates[i].score>=0)
            ordered.push_back(i);
    std::stable_sort(ordered.begin(),ordered.end(),[&](std::size_t a,std::size_t b) {
        return candidates[a].score>candidates[b].score; });
    limit=std::min(limit,4u);
    for(auto index:ordered) {
        if(selected.size()>=limit) break;
        const auto& point=candidates[index];
        const bool duplicate=std::any_of(selected.begin(),selected.end(),[&](std::size_t prior) {
            return candidates[prior].x==point.x && candidates[prior].y==point.y; });
        if(!duplicate) selected.push_back(index);
    }
    return selected;
}
// One bottom-left comparison pixel. Only the foreground decision consumes Z;
// shoreline fade, normals, reference/warp UVs and reconstruction arithmetic do not.
struct WaterGuardControl
{
    std::uint32_t x=0,y=0;
    float waterZ=0;
    // Separate PS variant: waterZ holds the literal warped scene Z instead.
    // Never substitute both sides of the comparison in the same control.
    bool warpedSceneZ=false;
    // Private variant: only guard depth lookup/reconstruction uses this UV.
    // No literal depth/Z; RGB keeps the original distorted UV.
    bool depthUv=false;
    std::array<float,2> guardUv{};
    bool valid(std::uint32_t width,std::uint32_t height) const {
        return width && height && x<width && y<height && std::isfinite(waterZ) &&
            !(depthUv && warpedSceneZ) && (!depthUv ||
                (std::isfinite(guardUv[0]) && std::isfinite(guardUv[1])));
    }
};
inline bool waterDepthUvGuardInputsUnchanged(const WaterRefractionPacket& baseline,
    const WaterRefractionPacket& candidate)
{
    if(!validWaterRefractionPacket(baseline) || !validWaterRefractionPacket(candidate)) return false;
    // Only warped sampled depth/Z and downstream guard/final/chromatic UVs may
    // change. Non-target input bits, epsilon and shoreline fade stay original.
    if(std::memcmp(baseline[0].data(),candidate[0].data(),sizeof(baseline[0])) ||
       std::memcmp(baseline[1].data(),candidate[1].data(),2*sizeof(float)) ||
       std::memcmp(baseline[2].data(),candidate[2].data(),2*sizeof(float)) ||
       std::memcmp(baseline[3].data(),candidate[3].data(),3*sizeof(float))) return false;
    if(candidate[3][3]!=(candidate[3][0]<candidate[2][3]-.05f?2.f:1.f)) return false;
    for(unsigned axis=0;axis<2;++axis) {
        const float expected=candidate[3][3]==2?baseline[0][axis]:baseline[1][axis];
        if(std::memcmp(&expected,&candidate[1][axis+2],sizeof(float))) return false;
    }
    return true;
}
inline bool waterGuardControlInputsUnchanged(const WaterRefractionPacket& baseline,
    const WaterRefractionPacket& candidate,float literalZ)
{
    if(!std::isfinite(literalZ) || !validWaterRefractionPacket(baseline) ||
       !validWaterRefractionPacket(candidate) || candidate[3][0]!=literalZ) return false;
    // Exact pre-guard coordinates, sampled depths/reconstruction, fade and mask.
    if(candidate[0]!=baseline[0] || candidate[2]!=baseline[2] ||
       candidate[1][0]!=baseline[1][0] || candidate[1][1]!=baseline[1][1] ||
       candidate[3][1]!=baseline[3][1] || candidate[3][2]!=baseline[3][2]) return false;
    // Float32 original scene-minus-.05 and strict less-than, not a larger epsilon.
    const float boundary=candidate[2][3]-.05f;
    const float marker=literalZ<boundary?2.f:1.f;
    return candidate[3][3]==marker;
}
inline bool waterWarpGuardControlInputsUnchanged(const WaterRefractionPacket& baseline,
    const WaterRefractionPacket& candidate,float literalZ)
{
    if(!std::isfinite(literalZ) || !validWaterRefractionPacket(baseline) ||
       !validWaterRefractionPacket(candidate) || candidate[2][3]!=literalZ) return false;
    if(candidate[0]!=baseline[0] || candidate[3][0]!=baseline[3][0] ||
       candidate[1][0]!=baseline[1][0] || candidate[1][1]!=baseline[1][1] ||
       candidate[3][1]!=baseline[3][1] || candidate[3][2]!=baseline[3][2]) return false;
    for(unsigned c=0;c<3;++c) if(candidate[2][c]!=baseline[2][c]) return false;
    const float boundary=literalZ-.05f;
    return candidate[3][3]==(baseline[3][0]<boundary?2.f:1.f);
}
inline bool waterWarpFoldedInputsUnchanged(const WaterRefractionPacket& baseline,
    const WaterRefractionPacket& candidate)
{
    // Same invariant as a warped-Z literal, but the value comes from a real
    // independently evaluated reconstruction, not from the GL oracle.
    return waterWarpGuardControlInputsUnchanged(baseline,candidate,candidate[2][3]);
}
}
