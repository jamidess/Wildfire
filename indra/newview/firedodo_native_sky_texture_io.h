// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_texture.h"
#include <array>
#include <istream>
#include <ostream>
#include <string>

namespace firedodo_native
{
using SkyTextureSet=std::array<std::optional<SkyTextureSnapshot>,5>;
inline bool validSkyTextureSet(const SkyTextureSet& textures)
{
    std::uint64_t total=0;
    for(unsigned slot=0;slot<textures.size();++slot) if(textures[slot]) {
        const auto& t=*textures[slot];
        if(static_cast<unsigned>(t.role)!=slot || t.validate()!=SkyTextureCheck::Ready) return false;
        for(const auto& mip:t.mips) {
            if(mip.bytes.size()>SkyTextureSnapshot::maxBytes-total) return false;
            total+=mip.bytes.size();
        }
    }
    return true;
}
inline bool writeSkyTextures(std::ostream& out,const SkyTextureSet& textures)
{
    if(!validSkyTextureSet(textures)) return false;
    out<<"SKY_TEXTURES_1\n";
    const char* hex="0123456789abcdef";
    for(const auto& entry:textures) {
        out<<(entry?1:0)<<'\n';
        if(!entry) continue;
        const auto& t=*entry;
        out<<t.resource<<' '<<t.revision<<' '<<static_cast<unsigned>(t.role)<<' '
            <<static_cast<unsigned>(t.format)<<' '<<static_cast<unsigned>(t.u)<<' '
            <<static_cast<unsigned>(t.v)<<' '<<static_cast<unsigned>(t.filter)<<' '
            <<(t.lastMip ? static_cast<int>(*t.lastMip) : -1)<<' '<<t.mips.size()<<'\n';
        for(const auto& mip:t.mips) {
            out<<mip.width<<' '<<mip.height<<'\n';
            for(auto byte:mip.bytes) { out.put(hex[byte>>4]); out.put(hex[byte&15]); }
            out<<'\n';
        }
    }
    return static_cast<bool>(out);
}
inline bool readSkyTextures(std::istream& in,SkyTextureSet& output)
{
    output={}; SkyTextureSet candidate;
    std::string tag;
    if(!(in>>tag) || tag!="SKY_TEXTURES_1") return false;
    std::uint64_t total=0;
    auto nibble=[](char c) { return c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : -1; };
    for(unsigned slot=0;slot<candidate.size();++slot) {
        unsigned present=0;
        if(!(in>>present) || present>1) return false;
        if(!present) continue;
        SkyTextureSnapshot t; unsigned role=0,format=0,u=0,v=0,filter=0,count=0; int last=-1;
        if(!(in>>t.resource>>t.revision>>role>>format>>u>>v>>filter>>last>>count)
            || !t.resource || !t.revision || role!=slot || format>2
            || u>static_cast<unsigned>(SkyTextureWrap::Mirror) || v>static_cast<unsigned>(SkyTextureWrap::Mirror) || filter>2
            || last < -1 || last>13 || !count || count>14) return false;
        t.role=static_cast<SkyTextureRole>(role); t.format=static_cast<SkyTextureFormat>(format);
        t.u=static_cast<SkyTextureWrap>(u); t.v=static_cast<SkyTextureWrap>(v); t.filter=static_cast<SkyTextureFilter>(filter);
        if(last>=0) t.lastMip=static_cast<std::uint32_t>(last);
        std::uint32_t expectedW=0,expectedH=0;
        for(unsigned level=0;level<count;++level) {
            SkyTextureMip mip;
            if(!(in>>mip.width>>mip.height) || !mip.width || !mip.height || mip.width>8192 || mip.height>8192
                || (level && (mip.width!=expectedW || mip.height!=expectedH))) return false;
            const std::uint64_t bytes=std::uint64_t(mip.width)*mip.height*(format==2?16:4);
            if(bytes>SkyTextureSnapshot::maxBytes-total) return false;
            total+=bytes; mip.bytes.resize(static_cast<std::size_t>(bytes));
            for(auto& byte:mip.bytes) {
                char hi=0,lo=0;
                if(!(in>>hi>>lo) || nibble(hi)<0 || nibble(lo)<0) return false;
                byte=static_cast<std::uint8_t>((nibble(hi)<<4)|nibble(lo));
            }
            expectedW=mip.width>1?mip.width/2:1; expectedH=mip.height>1?mip.height/2:1;
            t.mips.push_back(std::move(mip));
        }
        if(t.validate()!=SkyTextureCheck::Ready) return false;
        candidate[slot]=std::move(t);
    }
    output=std::move(candidate); return true;
}
}
