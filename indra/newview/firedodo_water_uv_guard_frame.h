// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water.h"
#include <cstring>

namespace firedodo_native {
// Immutable capture identity plus two 2-bit branch markers per pixel. Eight
// bottom-row-first pixels share a word; never derive decisions from RGB error.
struct WaterUvGuardFrame {
    WaterIdentity identity{};
    unsigned width=0,height=0;
    std::vector<std::uint32_t> words;
    bool active=false;
    unsigned marker(std::size_t pixel,bool candidate) const {
        return (words[pixel/8]>>((pixel%8)*4+(candidate?2:0)))&3u;
    }
    bool valid() const {
        if(!identity.valid() || !width || !height ||
            width>4096 || height>4096 || words.size()!=(std::size_t(width)*height+7)/8) return false;
        const auto pixels=std::size_t(width)*height;
        for(std::size_t p=0;p<words.size()*8;++p) {
            const auto a=marker(p,false),b=marker(p,true);
            if(a>2 || b>2 || ((a==0)!=(b==0)) || (p>=pixels && (a || b))) return false;
        }
        return true;
    }
    bool matches(const WaterIdentity& id,unsigned w,unsigned h) const {
        return identity.frame==id.frame && identity.epoch==id.epoch && identity.resource==id.resource &&
            identity.revision==id.revision && width==w && height==h && valid();
    }
};
inline bool makeWaterUvGuardFrame(const WaterIdentity& id,unsigned width,unsigned height,
    const std::vector<float>& original,const std::vector<float>& candidate,bool retiredControls,
    WaterUvGuardFrame& result) {
    result={};
    if(!retiredControls || !width || !height || width>4096 || height>4096) return false;
    const auto pixels=std::size_t(width)*height;
    if(original.size()!=pixels*4 || candidate.size()!=pixels*4) return false;
    WaterUvGuardFrame frame; frame.identity=id; frame.width=width; frame.height=height;
    frame.words.resize((pixels+7)/8);
    for(std::size_t p=0;p<pixels;++p) {
        for(unsigned c=0;c<4;++c) if(!std::isfinite(original[p*4+c]) || !std::isfinite(candidate[p*4+c])) return false;
        // Water Z, shoreline fade and mask cannot change in this intervention.
        if(std::memcmp(&original[p*4],&candidate[p*4],3*sizeof(float))!=0) return false;
        const float a=original[p*4+3],b=candidate[p*4+3];
        if(a<0 || a>2 || b<0 || b>2 || a!=std::floor(a) || b!=std::floor(b) || ((a==0)!=(b==0))) return false;
        frame.words[p/8]|=(unsigned(a)|(unsigned(b)<<2))<<((p%8)*4);
    }
    if(!frame.valid()) return false;
    result=std::move(frame); return true;
}
struct WaterUvGuardFrameTrace {
    std::uint64_t covered=0,flips=0,changedColor=0,changedSpecular=0;
    bool complete=false;
};
// Enumerate branch differences independently of RGB/tolerance. Fixed capacity
// and explicit total retain the distinction between bounded and full evidence.
struct WaterUvGuardFrameLocations {
    std::array<std::size_t,32> pixels{};
    std::uint64_t total=0;
    unsigned count=0;
    bool complete=false;
};
inline bool locateWaterUvGuardFrame(const WaterUvGuardFrame& frame,bool retiredControls,
    WaterUvGuardFrameLocations& result) {
    result={};
    if(!retiredControls || !frame.valid()) return false;
    WaterUvGuardFrameLocations locations;
    for(std::size_t p=0;p<std::size_t(frame.width)*frame.height;++p) {
        if(frame.marker(p,false)==frame.marker(p,true)) continue;
        ++locations.total;
        if(locations.count<locations.pixels.size()) locations.pixels[locations.count++]=p;
    }
    locations.complete=true; result=locations; return true;
}
// Full owner/marker packet plus first three decision inputs, whole D32/normals
// and all main bytes outside the flip mask. No change to actual sampled depth.
inline bool inspectWaterUvGuardFrame(const WaterUvGuardFrame& frame,const std::vector<float>& factors,
    const std::vector<float>& candidateFactors,const std::vector<float>& owners,
    const std::vector<float>& baselineOwners,const std::vector<float>& depth,
    const std::vector<float>& baselineDepth,const std::array<std::vector<float>,3>& main,
    const std::array<std::vector<float>,3>& baselineMain,bool retiredControls,WaterUvGuardFrameTrace& result) {
    result={};
    if(!retiredControls || !frame.valid()) return false;
    const auto pixels=std::size_t(frame.width)*frame.height;
    if(factors.size()!=pixels*4 || candidateFactors.size()!=pixels*4 || owners.size()!=pixels*4 ||
        baselineOwners.size()!=pixels*4 || depth.size()!=pixels || baselineDepth.size()!=pixels) return false;
    for(unsigned plane=0;plane<3;++plane) if(main[plane].size()!=pixels*4 || baselineMain[plane].size()!=pixels*4) return false;
    if(std::memcmp(depth.data(),baselineDepth.data(),pixels*sizeof(float))!=0 ||
       std::memcmp(main[2].data(),baselineMain[2].data(),pixels*4*sizeof(float))!=0) return false;
    WaterUvGuardFrameTrace trace;
    for(std::size_t p=0;p<pixels;++p) {
        if(!std::isfinite(depth[p]) || depth[p]<0 || depth[p]>1) return false;
        const bool covered=baselineOwners[p*4+2]>0;
        const unsigned a=frame.marker(p,false),b=frame.marker(p,true);
        if(std::memcmp(&factors[p*4],&candidateFactors[p*4],3*sizeof(float))!=0 ||
           factors[p*4+3]!=float(frame.active?a:b)) return false;
        for(unsigned c=0;c<4;++c) if(!std::isfinite(owners[p*4+c]) || !std::isfinite(factors[p*4+c])) return false;
        for(unsigned c=0;c<4;++c) if(!std::isfinite(baselineOwners[p*4+c])) return false;
        if(covered) {
            if(baselineOwners[p*4+2]!=std::floor(baselineOwners[p*4+2]) || baselineOwners[p*4+3]<1 ||
               baselineOwners[p*4+3]!=std::floor(baselineOwners[p*4+3])) return false;
            if(owners[p*4]!=baselineOwners[p*4+2] || owners[p*4+1]!=baselineOwners[p*4+3] ||
               owners[p*4+2]!=float(a) || owners[p*4+3]!=float(b)) return false;
            ++trace.covered;
        } else if(a || b || baselineOwners[p*4+2]!=0 || baselineOwners[p*4+3]!=0 ||
            owners[p*4]!=0 || owners[p*4+1]!=0 || owners[p*4+2]!=0 || owners[p*4+3]!=0 || depth[p]!=1) return false;
        const bool flip=a!=b; trace.flips+=flip;
        if(std::memcmp(&main[0][p*4+3],&baselineMain[0][p*4+3],sizeof(float))!=0) return false;
        for(unsigned plane=0;plane<3;++plane) {
            bool changed=false;
            for(unsigned c=0;c<4;++c) {
                if(!std::isfinite(main[plane][p*4+c]) || !std::isfinite(baselineMain[plane][p*4+c])) return false;
                changed=changed || std::memcmp(&main[plane][p*4+c],&baselineMain[plane][p*4+c],sizeof(float))!=0;
            }
            if(changed && (!frame.active || !flip || plane==2)) return false;
            if(plane==0) trace.changedColor+=changed;
            if(plane==1) trace.changedSpecular+=changed;
        }
    }
    trace.complete=true; result=trace; return true;
}
} // namespace firedodo_native
