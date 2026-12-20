// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// TEST-ONLY rejection control. Complete-domain input is a caller assertion,
// not evidence of complete scene topology. Never used by the live renderer.
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace water_component_control {
using Clip=std::array<float,4>;
static_assert(sizeof(float)==sizeof(std::uint32_t),"exact 32-bit clip key");
using Triangle=std::array<Clip,3>;
constexpr std::size_t maxTriangles=4096;
struct Plan {
    bool available=false;
    std::vector<unsigned> component;
    std::vector<unsigned> admitted;
};
inline bool inside(const Clip& p) {
    for(float value:p) if(!std::isfinite(value)) return false;
    return p[3]>0 && std::abs(p[0])<p[3] && std::abs(p[1])<p[3] && p[2]>0 && p[2]<p[3];
}
inline Plan makePlan(const std::vector<Triangle>& triangles,bool completeDomain) {
    Plan result;
    if(!completeDomain || triangles.empty() || triangles.size()>maxTriangles) return result;
    // Exact clip equality only (signed zero canonicalized). NO fuzzy welding
    // or projective-position inference. Connectivity may span different draws
    // only if their post-VS triangles are included in this supplied domain.
    using Key=std::array<std::uint32_t,4>;
    std::map<Key,unsigned> first;
    std::vector<unsigned> parent(triangles.size());
    for(unsigned t=0;t<parent.size();++t) parent[t]=t;
    const auto root=[&](unsigned t) { while(parent[t]!=t) t=parent[t]; return t; };
    for(unsigned t=0;t<triangles.size();++t) for(const auto& clip:triangles[t]) {
        Key key{};
        for(unsigned c=0;c<4;++c) {
            if(!std::isfinite(clip[c])) return {};
            if(clip[c]!=0) std::memcpy(&key[c],&clip[c],sizeof(float));
        }
        const auto found=first.emplace(key,t);
        if(!found.second) {
            const auto a=root(t),b=root(found.first->second);
            // Stable canonical root; vertex-only contact is conservatively
            // coupled too. Rejection propagates transitively, not one ring.
            if(a!=b) parent[a>b?a:b]=a<b?a:b;
        }
    }
    result.component.resize(triangles.size());
    std::vector<unsigned> rejected(triangles.size(),0);
    for(unsigned t=0;t<triangles.size();++t) {
        result.component[t]=root(t);
        for(const auto& clip:triangles[t]) if(!inside(clip)) rejected[root(t)]=1;
    }
    result.admitted.resize(triangles.size());
    for(unsigned t=0;t<triangles.size();++t) result.admitted[t]=!rejected[result.component[t]];
    result.available=true;
    return result;
}
} // namespace water_component_control
