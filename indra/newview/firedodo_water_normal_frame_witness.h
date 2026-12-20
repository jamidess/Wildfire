// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_normal_frame_control.h"
#include "firedodo_water_frame_stage_probe.h"
#include "firedodo_native_water_terms.h"

namespace firedodo_native {
// Read-only observations of the EXISTING five optics MRTs from core color19,
// not the subsequently overwritten WAVES/sampler exports. No GPU pass added.
struct WaterNormalOpticsWitness {
    std::array<std::array<float,4>,5> original{},candidate{};
    unsigned readPlanes=0;
    bool colorsAnchored=false,rejected=false;
    bool accepted() const {
        if(rejected || !colorsAnchored || readPlanes!=31)return false;
        for(const auto* terms:{&original,&candidate}) {
            for(const auto& plane:*terms)for(float v:plane)if(!std::isfinite(v))return false;
            if(!WaterColorTerms{(*terms)[0],(*terms)[1],(*terms)[2]}.valid() ||
                (*terms)[3][3]<0 || (*terms)[3][3]>1)return false;
        }
        return std::memcmp(&original[0][3],&candidate[0][3],sizeof(float))==0; // invariant shoreline fade
    }
    bool exact() const {
        return accepted() && std::memcmp(original.data(),candidate.data(),sizeof(original))==0;
    }
};
inline bool waterNormalOpticsAnchor(WaterNormalOpticsWitness& witness,const WaterFrameStagePixel& point,
    const std::array<float,4>& original,const std::array<float,4>& candidate,float originalDepth,float candidateDepth) {
    const bool pristine=!witness.colorsAnchored && !witness.readPlanes && !witness.rejected;
    witness.colorsAnchored=false;
    bool good=pristine && point.valid && point.baselineCovered && point.candidateCovered &&
        std::isfinite(originalDepth) && originalDepth>=0 && originalDepth<=1 &&
        std::isfinite(candidateDepth) && candidateDepth>=0 && candidateDepth<=1 &&
        std::memcmp(original.data(),point.baseline.data(),sizeof(original))==0 &&
        std::memcmp(candidate.data(),point.candidate.data(),sizeof(candidate))==0 &&
        std::memcmp(&originalDepth,&point.baselineDepth,sizeof(float))==0 &&
        std::memcmp(&candidateDepth,&point.candidateDepth,sizeof(float))==0 &&
        std::memcmp(&originalDepth,&candidateDepth,sizeof(float))==0 &&
        std::memcmp(&original[3],&candidate[3],sizeof(float))==0;
    for(const auto* color:{&original,&candidate})for(float v:*color)good=good && std::isfinite(v);
    witness.colorsAnchored=good;witness.rejected=witness.rejected || !good;return good;
}
inline bool waterNormalOpticsPlane(WaterNormalOpticsWitness& witness,unsigned plane,
    const std::array<float,4>& original,const std::array<float,4>& candidate) {
    if(plane>=5){witness.rejected=true;return false;}
    if(witness.rejected || !witness.colorsAnchored || (witness.readPlanes&(1u<<plane))) {
        witness.rejected=true;return false;
    }
    for(const auto* value:{&original,&candidate})for(float v:*value)if(!std::isfinite(v)) {
        witness.rejected=true;return false;
    }
    witness.original[plane]=original;witness.candidate[plane]=candidate;witness.readPlanes|=1u<<plane;
    return true;
}
inline const char* waterNormalOpticsPlaneName(unsigned plane) {
    static constexpr const char* names[]={"refraction-fade","direct-fresnel","reflection-radiance",
        "unshadowed-direct-shadow","direct-normal-highlight"};
    return plane<5?names[plane]:"invalid";
}
// Private original/ROW refraction exports. Colors are anchored by whole-image
// comparison to the retired original and color19 main outputs, not recomposition.
struct WaterNormalRefractionWitness {
    std::array<std::array<float,4>,5> original{},candidate{};
    unsigned readPlanes=0;
    bool colorsAnchored=false,rejected=false;
    bool accepted() const {
        if(rejected || !colorsAnchored || readPlanes!=31)return false;
        for(const auto* terms:{&original,&candidate}) {
            for(const auto& plane:*terms)for(float v:plane)if(!std::isfinite(v))return false;
            const auto& depth=(*terms)[2];const auto& guard=(*terms)[3];
            if(depth[0]<0 || depth[0]>1 || depth[2]<0 || depth[2]>1 ||
                guard[1]<0 || guard[1]>1 || guard[2]<0 || guard[2]>1 ||
                (guard[3]!=1 && guard[3]!=2))return false;
            const auto* selected=guard[3]==2?(*terms)[0].data():(*terms)[1].data();
            if(std::memcmp(selected,&(*terms)[1][2],2*sizeof(float)))return false;
        }
        // Only normals vary: screen reference, waterZ, raw fade/mask stay fixed.
        return std::memcmp(original[0].data(),candidate[0].data(),2*sizeof(float))==0 &&
            std::memcmp(original[2].data(),candidate[2].data(),2*sizeof(float))==0 &&
            std::memcmp(original[3].data(),candidate[3].data(),3*sizeof(float))==0;
    }
    bool exact() const { return accepted() && std::memcmp(original.data(),candidate.data(),sizeof(original))==0; }
};
inline bool waterNormalRefractionPlane(WaterNormalRefractionWitness& witness,unsigned plane,
    const std::array<float,4>& original,const std::array<float,4>& candidate) {
    if(plane>=5){witness.rejected=true;return false;}
    if(witness.rejected || !witness.colorsAnchored || (witness.readPlanes&(1u<<plane))) {
        witness.rejected=true;return false;
    }
    for(const auto* value:{&original,&candidate})for(float v:*value)if(!std::isfinite(v)) {
        witness.rejected=true;return false;
    }
    witness.original[plane]=original;witness.candidate[plane]=candidate;witness.readPlanes|=1u<<plane;return true;
}
inline const char* waterNormalRefractionPlaneName(unsigned plane) {
    static constexpr const char* names[]={"reference-clamped-warp","pre-post-guard-uv","reference-warp-depth-z",
        "water-z-fade-mask-guard","red-blue-dispersion-uv"};
    return plane<5?names[plane]:"invalid";
}
struct WaterNormalWaveWitness {
    std::array<float,2> uv{};
    std::array<float,4> implicit{},fine{},transport{},row{};
    bool accepted=false;
};
struct WaterNormalPixelWitness {
    WaterFrameStagePixel point;
    const char* role="unset";
    unsigned rank=0;
    std::array<std::uint32_t,4> owner{};
    // D3D12 screen quad order TL,TR,BL,BR; input point remains bottom-row-first.
    std::array<std::array<std::uint32_t,4>,4> quadOwners{};
    unsigned quadInBounds=0;
    std::array<WaterNormalWaveWitness,3> waves{};
    WaterNormalOpticsWitness optics;
    WaterNormalRefractionWitness refraction;
    bool accepted() const { return owner[2]==1 && waves[0].accepted && waves[1].accepted && waves[2].accepted; }
};
inline bool waterNormalWitnessSample(WaterNormalWaveWitness& witness,
    const std::array<float,4>& implicit,const std::array<float,4>& fine,
    const std::array<float,4>& transport,const std::array<float,4>& uvValid,
    const std::array<float,4>& exportedOwner,const WaterNormalFramePixel& native,
    const WaterNormalFramePixel& finePixel,const WaterNormalFramePixel& rowPixel,unsigned wave) {
    witness.accepted=false;
    if(wave>=3 || native.owner[2]!=1 || native.owner!=finePixel.owner || native.owner!=rowPixel.owner ||
        native.owner[3]!=0 || uvValid[2]!=1 || uvValid[3]!=1)return false;
    const std::array<float,4> owner={{float(native.owner[0]+1),float(native.owner[1]+1),1,1}};
    if(std::memcmp(owner.data(),exportedOwner.data(),sizeof(owner)) ||
        std::memcmp(witness.uv.data(),uvValid.data(),sizeof(witness.uv)) ||
        std::memcmp(native.samples[wave].data(),implicit.data(),sizeof(implicit)) ||
        std::memcmp(finePixel.samples[wave].data(),fine.data(),sizeof(fine)))return false;
    for(float v:uvValid)if(!std::isfinite(v))return false;
    std::array<float,4> recomputed{};
    if(!waterNormalRowSample(implicit,fine,transport,recomputed) ||
        std::memcmp(rowPixel.samples[wave].data(),recomputed.data(),sizeof(recomputed)))return false;
    witness.implicit=implicit;witness.fine=fine;witness.transport=transport;witness.row=recomputed;
    witness.accepted=true;return true;
}
inline unsigned selectWaterNormalWitnesses(const WaterFrameStageTrace& trace,const WaterNormalFrame& native,
    std::array<WaterNormalPixelWitness,7>& witnesses) {
    witnesses={};unsigned count=0;
    if(!trace.complete || !native.valid())return 0;
    const auto add=[&](const WaterFrameStagePixel& point,const char* role,unsigned rank) {
        if(!point.valid || point.x>=native.width || point.y>=native.height || count>=witnesses.size())return;
        auto& witness=witnesses[count++];witness.point=point;witness.role=role;witness.rank=rank;
        witness.owner=native.pixels[std::size_t(point.y)*native.width+point.x].owner;
        const auto qx=point.x&~1u,qy=(native.height-1-point.y)&~1u;
        for(unsigned q=0;q<4;++q) {
            const auto x=qx+(q&1),topY=qy+(q>>1);
            if(x<native.width && topY<native.height) {
                witness.quadInBounds|=1u<<q;
                witness.quadOwners[q]=native.pixels[std::size_t(native.height-1-topY)*native.width+x].owner;
            }
        }
    };
    for(unsigned p=0;p<trace.newMismatchLocations && p<3;++p)add(trace.largestNewMismatches[p],"new-mismatch",p);
    add(trace.candidateWorst,"residual-maximum",0);add(trace.baselineWorst,"original-maximum",0);
    add(trace.largestRegressions[0],"largest-regression",0);add(trace.outsideMaskWorst,"outside-gl-mask",0);
    return count;
}
} // namespace firedodo_native
