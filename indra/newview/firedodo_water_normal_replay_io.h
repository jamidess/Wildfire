// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_wave_probe.h"
#include "firedodo_water_coordinate_probe.h"
#include "firedodo_water_depth_probe.h"
#include <istream>
#include <ostream>
#include <limits>

namespace firedodo_native {
static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559,"Water replay requires IEEE float32");
// Original owned texels and measured packets, NOT an original-raster replay or
// permission to replace water. One texture (blend=0), one admitted pixel, and a
// bounded depth rectangle. Rows and all UVs are bottom-left. No HDR scene dump.
struct WaterNormalReplay {
    static constexpr std::size_t maxTextureBytes=8u*1024*1024;
    static constexpr std::size_t maxFileBytes=maxTextureBytes+32768;
    std::uint64_t frame=0,revision=0;
    unsigned width=0,height=0,x=0,y=0,primitive=0,draw=0,localPrimitive=0;
    SkyTextureSnapshot texture;
    WaterSceneSampler depthSampler;
    float refScale=0;
    bool shoreline=false;
    std::array<float,16> inverseProjection{}; // row-major, signed GL NDC Z
    // API order: GL clone observations, native private observers.
    std::array<WaterWavePacket,2> waves{},sampling{},coordinates{},refraction{};
    std::array<WaterExplicitSamples,2> atGL{},atNative{};
    std::array<float,4> originalGLColor{},originalNativeColor{};
    unsigned depthX=0,depthY=0,depthWidth=0,depthHeight=0;
    std::vector<float> depth;
};
inline bool waterNormalReplayDepthBounds(const WaterNormalReplay& r,
    unsigned& x,unsigned& y,unsigned& width,unsigned& height)
{
    x=y=width=height=0;
    if(!r.width || !r.height || r.width>4096 || r.height>4096 ||
       !r.depthSampler.valid() || r.depthSampler.filter!=WaterSceneFilter::Point) return false;
    unsigned minX=r.width-1,minY=r.height-1,maxX=0,maxY=0;
    for(const auto& packet:r.refraction) {
        WaterDepthInputs inputs{};
        if(!makeWaterDepthInputs(packet,r.width,r.height,r.depthSampler,inputs)) return false;
        for(const auto& input:inputs) {
            const auto ix=unsigned(input[2]),iy=unsigned(input[3]);
            // Neighbour texels follow the ORIGINAL sampler, including wrapping
            // across texture edges. Never manufacture clamp padding for Repeat.
            const auto address=[](int i,unsigned extent,WaterSceneAddress mode) {
                if(mode==WaterSceneAddress::Clamp) return unsigned(std::clamp(i,0,int(extent)-1));
                const int period=mode==WaterSceneAddress::Repeat?int(extent):int(extent)*2;
                i=((i%period)+period)%period;
                return unsigned(i<int(extent)?i:period-1-i);
            };
            for(int offset=-2;offset<=2;++offset) {
                const auto nx=address(int(ix)+offset,r.width,r.depthSampler.u);
                const auto ny=address(int(iy)+offset,r.height,r.depthSampler.v);
                minX=std::min(minX,nx); minY=std::min(minY,ny);
                maxX=std::max(maxX,nx); maxY=std::max(maxY,ny);
            }
        }
    }
    // Include nearby point addresses, but never silently crop a wide warp.
    if(maxX-minX+1>64 || maxY-minY+1>64) return false;
    x=minX; y=minY; width=maxX-minX+1; height=maxY-minY+1; return true;
}
inline bool validWaterNormalReplay(const WaterNormalReplay& r)
{
    if(!r.frame || !r.revision || !r.width || !r.height || r.width>4096 || r.height>4096 ||
       r.x>=r.width || r.y>=r.height || r.primitive>=1048576 || r.draw>=65536 ||
       r.localPrimitive>r.primitive || r.texture.role!=SkyTextureRole::Environment ||
       r.texture.validate()!=SkyTextureCheck::Ready ||
       r.texture.revision!=skyTextureContentRevision(r.texture) || !std::isfinite(r.refScale)) return false;
    std::size_t bytes=0;
    for(const auto& mip:r.texture.mips) {
        if(mip.bytes.size()>WaterNormalReplay::maxTextureBytes-bytes) return false;
        bytes+=mip.bytes.size();
    }
    for(unsigned api=0;api<2;++api)
        if(!validWaterWavePacket(r.waves[api]) || !validWaterSamplingPacket(r.sampling[api]) ||
           !validWaterCoordinatePacket(r.coordinates[api]) || !validWaterRefractionPacket(r.refraction[api]) ||
           !validWaterExplicitPacket(r.atGL[api]) || !validWaterExplicitPacket(r.atNative[api])) return false;
    for(float v:r.inverseProjection) if(!std::isfinite(v)) return false;
    bool nonzero=false; for(float v:r.inverseProjection) nonzero=nonzero || v!=0;
    if(!nonzero) return false;
    for(float v:r.originalGLColor) if(!std::isfinite(v)) return false;
    for(float v:r.originalNativeColor) if(!std::isfinite(v)) return false;
    unsigned x=0,y=0,w=0,h=0;
    if(!waterNormalReplayDepthBounds(r,x,y,w,h) || r.depthX!=x || r.depthY!=y ||
       r.depthWidth!=w || r.depthHeight!=h || r.depth.size()!=std::size_t(w)*h) return false;
    for(float v:r.depth) if(!std::isfinite(v) || v<0 || v>1) return false;
    return true;
}
inline bool captureWaterNormalReplayDepth(const std::vector<float>& source,WaterNormalReplay& r)
{
    r.depth.clear(); r.depthX=r.depthY=r.depthWidth=r.depthHeight=0;
    unsigned x=0,y=0,w=0,h=0;
    if(source.size()!=std::size_t(r.width)*r.height || !waterNormalReplayDepthBounds(r,x,y,w,h)) return false;
    std::vector<float> values; values.reserve(std::size_t(w)*h);
    for(unsigned row=0;row<h;++row) for(unsigned column=0;column<w;++column) {
        const float v=source[std::size_t(y+row)*r.width+x+column];
        if(!std::isfinite(v) || v<0 || v>1) return false;
        values.push_back(v);
    }
    r.depthX=x; r.depthY=y; r.depthWidth=w; r.depthHeight=h; r.depth=std::move(values); return true;
}
namespace water_normal_replay_io {
inline std::uint64_t hash(const std::vector<std::uint8_t>& bytes,std::size_t count) {
    std::uint64_t value=1469598103934665603ull;
    for(std::size_t i=0;i<count;++i) { value^=bytes[i]; value*=1099511628211ull; }
    return value;
}
struct Writer {
    std::vector<std::uint8_t> bytes;
    void word(std::uint64_t v,unsigned size=4) {
        for(unsigned i=0;i<size;++i) bytes.push_back(static_cast<std::uint8_t>(v>>(8*i)));
    }
    void scalar(float v) { std::uint32_t bits=0; std::memcpy(&bits,&v,4); word(bits); }
    template<std::size_t N> void floats(const std::array<float,N>& row) { for(float v:row) scalar(v); }
    template<std::size_t N> void packet(const std::array<std::array<float,4>,N>& p) { for(const auto& row:p) floats(row); }
};
struct Reader {
    const std::vector<std::uint8_t>& bytes;
    std::size_t at=0,end=0;
    bool good=true;
    std::uint64_t word(unsigned size=4) {
        if(!good || at>end || size>end-at) { good=false; return 0; }
        std::uint64_t value=0;
        for(unsigned i=0;i<size;++i) value|=std::uint64_t(bytes[at++])<<(8*i);
        return value;
    }
    unsigned integer() { return static_cast<unsigned>(word()); }
    float scalar() { const auto bits=static_cast<std::uint32_t>(word()); float v=0; std::memcpy(&v,&bits,4); return v; }
    template<std::size_t N> void floats(std::array<float,N>& row) { for(float& v:row) v=scalar(); }
    template<std::size_t N> void packet(std::array<std::array<float,4>,N>& p) { for(auto& row:p) floats(row); }
};
}
inline bool encodeWaterNormalReplay(const WaterNormalReplay& r,std::vector<std::uint8_t>& bytes)
{
    bytes.clear(); if(!validWaterNormalReplay(r)) return false;
    water_normal_replay_io::Writer out;
    // WNRP magic, explicit little-endian words and IEEE float32 bit patterns.
    out.word(0x50524e57); out.word(1); out.word(r.frame,8); out.word(r.revision,8);
    for(unsigned v:{r.width,r.height,r.x,r.y,r.primitive,r.draw,r.localPrimitive}) out.word(v);
    const auto& t=r.texture;
    out.word(t.resource,8); out.word(t.revision,8);
    for(unsigned v:{unsigned(t.role),unsigned(t.format),unsigned(t.u),unsigned(t.v),unsigned(t.filter),
        t.lastMip?*t.lastMip:UINT32_MAX,unsigned(t.mips.size())}) out.word(v);
    for(const auto& mip:t.mips) {
        out.word(mip.width); out.word(mip.height); out.word(mip.bytes.size());
        out.bytes.insert(out.bytes.end(),mip.bytes.begin(),mip.bytes.end());
    }
    out.word(unsigned(r.depthSampler.filter)); out.word(unsigned(r.depthSampler.u)); out.word(unsigned(r.depthSampler.v));
    out.scalar(r.refScale); out.word(r.shoreline?1:0); out.floats(r.inverseProjection);
    for(unsigned api=0;api<2;++api) {
        out.packet(r.waves[api]); out.packet(r.sampling[api]); out.packet(r.coordinates[api]); out.packet(r.refraction[api]);
        out.packet(r.atGL[api]); out.packet(r.atNative[api]);
    }
    out.floats(r.originalGLColor); out.floats(r.originalNativeColor);
    for(unsigned v:{r.depthX,r.depthY,r.depthWidth,r.depthHeight}) out.word(v);
    for(float v:r.depth) out.scalar(v);
    out.word(water_normal_replay_io::hash(out.bytes,out.bytes.size()),8);
    if(out.bytes.size()>WaterNormalReplay::maxFileBytes) return false;
    bytes=std::move(out.bytes); return true;
}
inline bool decodeWaterNormalReplay(const std::vector<std::uint8_t>& bytes,WaterNormalReplay& output)
{
    output={};
    if(bytes.size()<128 || bytes.size()>WaterNormalReplay::maxFileBytes) return false;
    water_normal_replay_io::Reader footer{bytes,bytes.size()-8,bytes.size()};
    if(footer.word(8)!=water_normal_replay_io::hash(bytes,bytes.size()-8)) return false;
    water_normal_replay_io::Reader in{bytes,0,bytes.size()-8}; WaterNormalReplay r;
    if(in.word()!=0x50524e57 || in.word()!=1) return false;
    r.frame=in.word(8); r.revision=in.word(8);
    r.width=in.integer(); r.height=in.integer(); r.x=in.integer(); r.y=in.integer();
    r.primitive=in.integer(); r.draw=in.integer(); r.localPrimitive=in.integer();
    auto& t=r.texture; t.resource=in.word(8); t.revision=in.word(8);
    const auto role=in.integer(),format=in.integer(),u=in.integer(),v=in.integer(),filter=in.integer(),last=in.integer(),count=in.integer();
    if(!in.good || role!=0 || format>2 ||
       u>static_cast<unsigned>(SkyTextureWrap::Mirror) || v>static_cast<unsigned>(SkyTextureWrap::Mirror) || filter>2 ||
       (last!=UINT32_MAX && last>13) || !count || count>14) return false;
    t.role=static_cast<SkyTextureRole>(role); t.format=static_cast<SkyTextureFormat>(format);
    t.u=static_cast<SkyTextureWrap>(u); t.v=static_cast<SkyTextureWrap>(v); t.filter=static_cast<SkyTextureFilter>(filter);
    if(last!=UINT32_MAX) t.lastMip=last;
    std::size_t total=0;
    for(unsigned level=0;level<count;++level) {
        SkyTextureMip mip; mip.width=in.integer(); mip.height=in.integer(); const auto n=in.integer();
        const std::uint64_t expected=std::uint64_t(mip.width)*mip.height*(format==2?16:4);
        if(!in.good || !mip.width || !mip.height || mip.width>8192 || mip.height>8192 || n!=expected ||
           n>WaterNormalReplay::maxTextureBytes-total || n>in.end-in.at) return false;
        total+=n; mip.bytes.assign(bytes.begin()+in.at,bytes.begin()+in.at+n); in.at+=n;
        t.mips.push_back(std::move(mip));
    }
    const auto depthFilter=in.integer(),depthU=in.integer(),depthV=in.integer();
    if(depthFilter>1 || depthU>2 || depthV>2) return false;
    r.depthSampler.filter=static_cast<WaterSceneFilter>(depthFilter);
    r.depthSampler.u=static_cast<WaterSceneAddress>(depthU); r.depthSampler.v=static_cast<WaterSceneAddress>(depthV);
    r.refScale=in.scalar(); const auto shoreline=in.integer(); if(shoreline>1) return false;
    r.shoreline=shoreline!=0; in.floats(r.inverseProjection);
    for(unsigned api=0;api<2;++api) {
        in.packet(r.waves[api]); in.packet(r.sampling[api]); in.packet(r.coordinates[api]); in.packet(r.refraction[api]);
        in.packet(r.atGL[api]); in.packet(r.atNative[api]);
    }
    in.floats(r.originalGLColor); in.floats(r.originalNativeColor);
    r.depthX=in.integer(); r.depthY=in.integer(); r.depthWidth=in.integer(); r.depthHeight=in.integer();
    if(!in.good || !r.depthWidth || !r.depthHeight || r.depthWidth>64 || r.depthHeight>64) return false;
    const auto n=std::size_t(r.depthWidth)*r.depthHeight;
    if(n*4!=in.end-in.at) return false;
    r.depth.resize(n); for(float& value:r.depth) value=in.scalar();
    if(!in.good || in.at!=in.end || !validWaterNormalReplay(r)) return false;
    output=std::move(r); return true;
}
inline bool writeWaterNormalReplay(std::ostream& out,const WaterNormalReplay& r)
{
    std::vector<std::uint8_t> bytes;
    if(!encodeWaterNormalReplay(r,bytes)) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}
inline bool readWaterNormalReplay(std::istream& in,WaterNormalReplay& output)
{
    output={}; std::vector<std::uint8_t> bytes; std::array<char,4096> chunk{};
    while(in) {
        in.read(chunk.data(),chunk.size()); const auto n=in.gcount();
        if(n<0 || std::size_t(n)>WaterNormalReplay::maxFileBytes-bytes.size()) return false;
        bytes.insert(bytes.end(),chunk.begin(),chunk.begin()+n);
    }
    if(!in.eof() || in.bad()) return false;
    return decodeWaterNormalReplay(bytes,output);
}
} // namespace firedodo_native
