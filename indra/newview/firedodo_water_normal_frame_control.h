// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_water.h"
#include "firedodo_water_normal_literal_control.h"

namespace firedodo_native {
// Private diagnostic delivery ABI. All rows are bottom-row-first. Ownership
// is zero-based GLOBAL primitive/draw, not inferred from color agreement.
struct WaterNormalFramePixel {
    WaterExplicitSamples samples{};
    std::array<std::uint32_t,4> owner{}; // primitive, draw, available, reserved
};
static_assert(sizeof(WaterNormalFramePixel)==64,"immutable float32 packet ABI");
static_assert(offsetof(WaterNormalFramePixel,owner)==48,"HLSL uint4 follows three float4 samples");
// Diagnostic counterfactual ONLY: keep original implicit sampling as the anchor,
// add only the transported-minus-fine row effect. Equal fine/transport components
// copy the original bits (including signed zero), never subtract/add zero.
inline bool waterNormalRowSample(const std::array<float,4>& implicit,const std::array<float,4>& fine,
    const std::array<float,4>& transported,std::array<float,4>& row) {
    row=implicit;
    for(const auto* value:{&implicit,&fine,&transported}) {
        if((*value)[3]!=1)return false;
        for(float v:*value)if(!std::isfinite(v))return false;
    }
    for(unsigned c=0;c<3;++c) {
        if(std::memcmp(&fine[c],&transported[c],sizeof(float))==0)continue;
        const float delta=transported[c]-fine[c];
        row[c]=implicit[c]+delta;
        if(!std::isfinite(row[c]))return false;
    }
    return true;
}
struct WaterNormalFrame {
    WaterIdentity identity{};
    unsigned width=0,height=0;
    std::vector<std::array<unsigned,2>> drawPrimitives; // global first/count, contiguous
    std::vector<WaterNormalFramePixel> pixels;
    bool valid() const {
        if(!identity.valid() || !width || !height || width>4096 || height>4096 ||
            pixels.size()!=std::size_t(width)*height || drawPrimitives.empty() ||
            drawPrimitives.size()>WaterSnapshot::maxDraws)return false;
        std::uint64_t end=0;
        for(const auto& draw:drawPrimitives) {
            if(draw[0]!=end || !draw[1])return false;
            end+=draw[1];
            if(end>WaterSnapshot::maxIndices/3)return false;
        }
        for(const auto& p:pixels) {
            if(p.owner[2]>1 || p.owner[3] || !validWaterExplicitPacket(p.samples))return false;
            if(!p.owner[2] && (p.owner[0] || p.owner[1]))return false;
            if(p.owner[2]) {
                if(p.owner[1]>=drawPrimitives.size())return false;
                const auto& draw=drawPrimitives[p.owner[1]];
                if(p.owner[0]<draw[0] || p.owner[0]-draw[0]>=draw[1])return false;
            }
        }
        return true;
    }
    bool matches(const WaterIdentity& id,unsigned w,unsigned h) const {
        return valid() && width==w && height==h && identity.frame==id.frame &&
            identity.epoch==id.epoch && identity.resource==id.resource && identity.revision==id.revision;
    }
    bool matches(const WaterSnapshot& source,unsigned w,unsigned h) const {
        if(!source.ready() || !matches(source.identity(),w,h) || drawPrimitives.size()!=source.draws().size())return false;
        for(std::size_t d=0;d<drawPrimitives.size();++d) {
            const auto& draw=source.draws()[d];
            if(drawPrimitives[d][0]!=draw.firstIndex/3 || drawPrimitives[d][1]!=draw.indexCount/3)return false;
        }
        return true;
    }
};
// Only loads immutable native samples, never GL UVs/LOD/normals. Original six
// implicit texture samples remain unconditional before the injection. This
// shader uses a PRIVATE extended SRV table; original root identity is NOT claimed.
inline bool waterNormalFrameSource(const char* original,unsigned width,unsigned height,
    unsigned globalBase,unsigned draw,bool active,bool wrongOwner,std::string& result) {
    result.clear();
    if(!original || !width || !height || width>4096 || height>4096 ||
        draw>=WaterSnapshot::maxDraws || globalBase>=WaterSnapshot::maxIndices/3)return false;
    const std::string signature="PSOut ps(VSOut input";
    const std::string marker="float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;";
    std::string source=original;
    const auto start=source.find(signature),at=source.find(marker);
    if(start==std::string::npos || at==std::string::npos || start>=at ||
        source.find(signature,start+signature.size())!=std::string::npos ||
        source.find(marker,at+marker.size())!=std::string::npos ||
        source.find("WATER_NORMAL_FRAME")!=std::string::npos)return false;
    std::string injection="\n#ifdef WATER_NORMAL_FRAME\n";
    injection+="uint2 framePixel=uint2(input.position.xy);\n";
    injection+="if(framePixel.x<"+std::to_string(width)+"u && framePixel.y<"+std::to_string(height)+"u) {\n";
    injection+="WaterNormalFramePixel packet=waterNormalFrame[framePixel.x+("+
        std::to_string(height-1)+"u-framePixel.y)*"+std::to_string(width)+"u];\n";
    injection+="[flatten] if("+std::string(active?"true":"false")+" && packet.owner.z==1u && packet.owner.w==0u && "
        "packet.owner.x==framePrimitive+"+std::to_string(globalBase)+"u && packet.owner.y=="+
        std::to_string(wrongOwner?(draw^0x80000000u):draw)+"u"+
        ") { wave1=packet.wave1.xyz; wave2=packet.wave2.xyz; wave3=packet.wave3.xyz; }\n}\n#endif\n";
    source.insert(at,injection);
    source.insert(start+signature.size(),"\n#ifdef WATER_NORMAL_FRAME\n,uint framePrimitive:SV_PrimitiveID\n#endif\n");
    source.insert(start,"#ifdef WATER_NORMAL_FRAME\nstruct WaterNormalFramePixel { float4 wave1,wave2,wave3; uint4 owner; };\n"
        "StructuredBuffer<WaterNormalFramePixel> waterNormalFrame:register(t13);\n#endif\n");
    result=std::move(source);return true;
}
} // namespace firedodo_native
