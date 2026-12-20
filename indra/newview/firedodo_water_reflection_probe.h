// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

namespace firedodo_native
{
// Aggregate inputs/weights/radiance followed by the ordered selection list.
// IDs are volume indices, not remapped native cube-array layers.
using WaterReflectionPacket=std::array<std::array<float,4>,14>;
struct WaterReflectionObservation
{
    WaterReflectionPacket packet{};
    std::array<float,4> color{};
    bool complete=false;
    bool valid() const {
        if(!complete) return false;
        for(float v:color) if(!std::isfinite(v)) return false;
        for(const auto& p:packet) for(float v:p) if(!std::isfinite(v)) return false;
        const float count=packet[1][3];
        if(count<1 || count>34 || std::floor(count)!=count || packet[3][3]!=1) return false;
        for(unsigned s=0;s<36;++s) {
            const float id=packet[5+s/4][s%4];
            if(s<unsigned(count)) { if(id<0 || id>255 || std::floor(id)!=id) return false; }
            else if(id!=-1) return false;
        }
        return true;
    }
};
struct WaterReflectionControl
{
    std::uint32_t x=0,y=0;
    int page=-1; // -1 aggregate; 0/1 ordered IDs
    bool valid(unsigned width,unsigned height) const { return x<width && y<height && page>=-1 && page<=1; }
};

// Instrument one attached provider only. Original selection, tap and return
// expressions remain literal; no second cube sample or weight reconstruction.
inline bool waterReflectionProvider(const std::string& source,std::string& result)
{
    result.clear();
    const std::string signature="vec3 sampleProbes(vec3 pos, vec3 dir, float lod)";
    const auto start=source.find(signature),end=source.find("vec3 sampleProbeAmbient",start);
    if(source.size()>2*1024*1024 || start==std::string::npos || end==std::string::npos ||
       source.find(signature,start+1)!=std::string::npos || source.find("firedodoWaterReflection")!=std::string::npos) return false;
    std::string body=source.substr(start,end-start);
    const auto replace=[&](const std::string& anchor,const std::string& replacement) {
        const auto at=body.find(anchor);
        if(at==std::string::npos || body.find(anchor,at+1)!=std::string::npos) return false;
        body.replace(at,anchor.size(),replacement); return true;
    };
    if(!replace("float wsum[2];",
        "firedodoWaterReflection[0]=vec4(pos,lod); firedodoWaterReflection[1]=vec4(dir,float(probeInfluences));\n"
        "    for(int s=0;s<36;++s) { float id=-1; if(s<probeInfluences && s<34) id=float(probeIndex[s]);"
        " firedodoWaterReflection[5+s/4][s%4]=id; }\n    float wsum[2];") ||
       !replace("// mix automatic and manual probes",
        "firedodoWaterReflection[2]=vec4(wsum[0],wsum[1],dwsum[0],dwsum[1]);\n    // mix automatic and manual probes") ||
       !replace("return col[1]+col[0];",
        "firedodoWaterReflection[3]=vec4(col[1]+col[0],float(sample_automatic));\n    return col[1]+col[0];")) return false;
    result=source.substr(0,start)+"vec4 firedodoWaterReflection[14];\n"+body+source.substr(end)+
        "\nvec4 firedodoWaterReflectionPlane(int plane) { return firedodoWaterReflection[plane]; }\n";
    return true;
}
}
