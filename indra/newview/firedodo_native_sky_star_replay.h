// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_capture.h"
#include <istream>
#include <ostream>
#include <string>

namespace firedodo_native
{
inline bool writeSkyStarReplay(std::ostream& out,const SkyStarSample& sample)
{
    if(!sample.complete()) return false;
    out<<"FIREDODO_STAR_REPLAY_1\n"<<sample.frame<<' '<<sample.geometryRevision<<' '
        <<sample.blendFactor<<' '<<sample.sourceAlpha<<' '<<sample.customAlpha<<' '<<sample.time<<' '
        <<sample.mainView<<' '<<sample.hdri<<' '<<sample.reflection<<' '<<sample.shaderReady<<'\n';
    for(float value:sample.clipGL) out<<value<<' '; out<<'\n';
    for(float value:sample.textureGL) out<<value<<' '; out<<'\n';
    out<<sample.geometry.vertices.size()<<'\n';
    for(const auto& vertex:sample.geometry.vertices) {
        for(float value:vertex.position) out<<value<<' ';
        for(float value:vertex.uv) out<<value<<' ';
        for(float value:vertex.color) out<<value<<' ';
        out<<'\n';
    }
    const auto& texture=*sample.bloom;
    out<<texture.resource<<' '<<texture.revision<<' '<<static_cast<unsigned>(texture.role)<<' '
        <<static_cast<unsigned>(texture.format)<<' '<<static_cast<unsigned>(texture.u)<<' '
        <<static_cast<unsigned>(texture.v)<<' '<<static_cast<unsigned>(texture.filter)<<' '
        <<(texture.lastMip?static_cast<int>(*texture.lastMip):-1)<<' '<<texture.mips.size()<<'\n';
    constexpr char hex[]="0123456789abcdef";
    for(const auto& mip:texture.mips) {
        out<<mip.width<<' '<<mip.height<<' '<<mip.bytes.size()<<'\n';
        for(auto byte:mip.bytes) { out.put(hex[byte>>4]); out.put(hex[byte&15]); }
        out<<'\n';
    }
    out<<"END\n"; return static_cast<bool>(out);
}

inline bool readSkyStarReplay(std::istream& in,SkyStarSample& output)
{
    output={}; SkyStarSample sample; std::string tag;
    if(!(in>>tag) || tag!="FIREDODO_STAR_REPLAY_1" ||
        !(in>>sample.frame>>sample.geometryRevision>>sample.blendFactor>>sample.sourceAlpha
            >>sample.customAlpha>>sample.time>>sample.mainView>>sample.hdri>>sample.reflection>>sample.shaderReady)) return false;
    for(auto& value:sample.clipGL) if(!(in>>value)) return false;
    for(auto& value:sample.textureGL) if(!(in>>value)) return false;
    std::size_t count=0; if(!(in>>count) || !count || count>SkyGeometry::maxVertices || count%3) return false;
    sample.geometry.kind=SkyGeometryKind::Stars; sample.geometry.vertices.resize(count);
    for(auto& vertex:sample.geometry.vertices) {
        for(auto& value:vertex.position) if(!(in>>value)) return false;
        for(auto& value:vertex.uv) if(!(in>>value)) return false;
        for(auto& value:vertex.color) if(!(in>>value)) return false;
    }
    SkyTextureSnapshot texture; unsigned role=0,format=0,u=0,v=0,filter=0,mipCount=0; int last=-1;
    if(!(in>>texture.resource>>texture.revision>>role>>format>>u>>v>>filter>>last>>mipCount) ||
        role!=static_cast<unsigned>(SkyTextureRole::StarBloom) || format>2 ||
        u>static_cast<unsigned>(SkyTextureWrap::Mirror) || v>static_cast<unsigned>(SkyTextureWrap::Mirror) || filter>2 ||
        last < -1 || last>13 || !mipCount || mipCount>14) return false;
    texture.role=static_cast<SkyTextureRole>(role); texture.format=static_cast<SkyTextureFormat>(format);
    texture.u=static_cast<SkyTextureWrap>(u); texture.v=static_cast<SkyTextureWrap>(v);
    texture.filter=static_cast<SkyTextureFilter>(filter); if(last>=0) texture.lastMip=static_cast<std::uint32_t>(last);
    const auto nibble=[](char c) { return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1; };
    std::uint64_t total=0; std::uint32_t expectedW=0,expectedH=0;
    for(unsigned level=0;level<mipCount;++level) {
        SkyTextureMip mip; std::uint64_t declared=0;
        if(!(in>>mip.width>>mip.height>>declared) || !mip.width || !mip.height || mip.width>8192 || mip.height>8192 ||
            (level && (mip.width!=expectedW || mip.height!=expectedH))) return false;
        const std::uint64_t bytes=std::uint64_t(mip.width)*mip.height*(format==2?16:4);
        if(declared!=bytes || bytes>SkyTextureSnapshot::maxBytes-total) return false;
        total+=bytes; mip.bytes.resize(static_cast<std::size_t>(bytes));
        for(auto& byte:mip.bytes) { char hi=0,lo=0; if(!(in>>hi>>lo) || nibble(hi)<0 || nibble(lo)<0) return false;
            byte=static_cast<std::uint8_t>((nibble(hi)<<4)|nibble(lo)); }
        expectedW=mip.width>1?mip.width/2:1; expectedH=mip.height>1?mip.height/2:1;
        texture.mips.push_back(std::move(mip));
    }
    if(!(in>>tag) || tag!="END") return false;
    std::string trailing; if(in>>trailing) return false;
    sample.textureCheck=SkyTextureCheck::Ready; sample.bloom=std::move(texture);
    if(!sample.complete()) return false;
    output=std::move(sample); return true;
}
}
