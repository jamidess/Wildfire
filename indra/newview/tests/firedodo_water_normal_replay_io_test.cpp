// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_water_normal_replay_io.h"
#include <iostream>
#include <sstream>
#include <cstdlib>
using namespace firedodo_native;
static unsigned checks=0;
static void require(bool ok,const char* message) {
    ++checks; if(!ok) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
static WaterNormalReplay fixture(SkyTextureFormat format) {
    WaterNormalReplay r; r.frame=34667; r.revision=17;
    r.width=64; r.height=64; r.x=32; r.y=32; r.primitive=23098; r.draw=8; r.localPrimitive=58;
    auto& t=r.texture; t.resource=1767; t.format=format;
    t.filter=SkyTextureFilter::Trilinear; t.u=t.v=SkyTextureWrap::Repeat;
    for(unsigned extent=8;extent;extent/=2) {
        SkyTextureMip mip; mip.width=mip.height=extent;
        mip.bytes.resize(std::size_t(extent)*extent*(format==SkyTextureFormat::LinearRGBA32F?16:4));
        if(format==SkyTextureFormat::LinearRGBA32F) {
            for(std::size_t i=0;i<mip.bytes.size();i+=4) {
                const float value=float(i%17)/17; std::memcpy(mip.bytes.data()+i,&value,4);
            }
        } else for(std::size_t i=0;i<mip.bytes.size();++i) mip.bytes[i]=static_cast<std::uint8_t>(i);
        t.mips.push_back(std::move(mip));
    }
    t.revision=skyTextureContentRevision(t);
    r.depthSampler.filter=WaterSceneFilter::Point; r.refScale=.15f; r.shoreline=true;
    r.inverseProjection={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(unsigned api=0;api<2;++api) {
        r.waves[api][0]={-2.184217f,20.138411f,.4f,-3};
        r.waves[api][3][3]=.5f; r.waves[api][4][3]=10;
        r.sampling[api][4][2]=1;
        r.coordinates[api][0][2]=1; r.coordinates[api][0][3]=10;
        r.coordinates[api][4][2]=1;
        auto& p=r.refraction[api];
        p[0]={.5f,.5f,.55f,.55f}; p[1]={.550001f,.550001f,.5f,.5f};
        p[2]={.99f,-30,.997f,-32}; p[3]={-32.75f,1,1,api?2.f:1.f};
        for(unsigned wave=0;wave<3;++wave) {
            r.atGL[api][wave]={-.1f,.2f,.9f,1}; r.atNative[api][wave]={-.1f,.20001f,.9f,1};
        }
    }
    r.originalGLColor={.12841796875f,.11767578125f,.1085205078125f,0};
    r.originalNativeColor={.1f,.2f,.3f,-0.f};
    std::vector<float> depth(64*64,.997f);
    require(captureWaterNormalReplayDepth(depth,r),"bounded source copy");
    return r;
}
static void resign(std::vector<std::uint8_t>& b) {
    const auto hash=water_normal_replay_io::hash(b,b.size()-8);
    for(unsigned i=0;i<8;++i) b[b.size()-8+i]=static_cast<std::uint8_t>(hash>>(8*i));
}
int main() {
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559,"float32 required");
    for(auto format:{SkyTextureFormat::LinearRGBA8,SkyTextureFormat::SRGBA8,SkyTextureFormat::LinearRGBA32F}) {
        const auto r=fixture(format); std::vector<std::uint8_t> bytes,again;
        require(validWaterNormalReplay(r),"valid owned fixture");
        require(encodeWaterNormalReplay(r,bytes),"encode");
        WaterNormalReplay copy;
        require(decodeWaterNormalReplay(bytes,copy),"decode");
        require(encodeWaterNormalReplay(copy,again) && bytes==again,"bit-exact complete roundtrip, including signed zero");
        std::ostringstream out(std::ios::binary);
        require(writeWaterNormalReplay(out,r),"stream write");
        std::istringstream in(out.str(),std::ios::binary);
        require(readWaterNormalReplay(in,copy) && encodeWaterNormalReplay(copy,again) && bytes==again,"stream roundtrip");
        auto bad=bytes; bad[bad.size()/2]^=1; copy=r;
        require(!decodeWaterNormalReplay(bad,copy) && !copy.frame && copy.depth.empty() && copy.texture.mips.empty(),"corruption clears output");
        bad=bytes; bad.push_back(0);
        require(!decodeWaterNormalReplay(bad,copy),"trailing byte");
        for(auto n:{std::size_t(0),std::size_t(100),bytes.size()-8,bytes.size()-1}) {
            bad.assign(bytes.begin(),bytes.begin()+n); require(!decodeWaterNormalReplay(bad,copy),"truncation");
        }
        bad=bytes; bad[4]=2; resign(bad);
        require(!decodeWaterNormalReplay(bad,copy),"future version with correct checksum");
        bad=bytes; bad[52]^=1; resign(bad); // texture resource, still legal identity
        require(decodeWaterNormalReplay(bad,copy),"resource identity independent of content revision");
        bad=bytes; bad[60]^=1; resign(bad);
        require(!decodeWaterNormalReplay(bad,copy),"texture content revision mismatch");
        bad=bytes; bad[96]=255; bad[97]=255; bad[98]=255; bad[99]=255; resign(bad);
        require(!decodeWaterNormalReplay(bad,copy),"hostile first mip extent");
    }
    const auto r=fixture(SkyTextureFormat::LinearRGBA8);
    auto reject=[&](WaterNormalReplay bad,const char* label) {
        std::vector<std::uint8_t> out{1}; require(!encodeWaterNormalReplay(bad,out) && out.empty(),label);
    };
    auto bad=r; bad.frame=0; reject(bad,"missing frame");
    bad=r; bad.x=bad.width; reject(bad,"pixel extent");
    bad=r; bad.localPrimitive=bad.primitive+1; reject(bad,"ownership bounds");
    bad=r; bad.depthSampler.filter=WaterSceneFilter::Linear; reject(bad,"linear depth not represented");
    bad=r; bad.depthSampler.u=static_cast<WaterSceneAddress>(3); reject(bad,"invalid depth addressing");
    bad=r; bad.inverseProjection={}; reject(bad,"zero projection");
    bad=r; bad.refScale=std::numeric_limits<float>::quiet_NaN(); reject(bad,"nonfinite scalar");
    bad=r; bad.sampling[0][4][2]=0; reject(bad,"missing sampling packet");
    bad=r; bad.coordinates[1][4][2]=0; reject(bad,"missing coordinate packet");
    bad=r; bad.refraction[0][3][3]=0; reject(bad,"missing guard packet");
    bad=r; bad.atGL[1][0][3]=0; reject(bad,"missing literal packet");
    bad=r; bad.texture.mips[0].bytes[0]^=1; reject(bad,"texture corruption");
    bad=r; bad.depth[0]=1.1f; reject(bad,"invalid depth");
    bad=r; bad.depth.pop_back(); reject(bad,"incomplete depth rectangle");
    bad=r; ++bad.depthY; reject(bad,"mislocated depth rectangle");
    std::vector<float> source(64*64,.5f); source[0]=std::numeric_limits<float>::quiet_NaN();
    bad=r; require(captureWaterNormalReplayDepth(source,bad),"outside ROI nonfinite not included");
    source[std::size_t(bad.depthY)*64+bad.depthX]=std::numeric_limits<float>::quiet_NaN();
    require(!captureWaterNormalReplayDepth(source,bad) && bad.depth.empty(),"inside ROI nonfinite clears depth");
    bad=r; bad.width=4096; bad.refraction[0][0][0]=0; bad.refraction[0][0][2]=.9f;
    unsigned x=0,y=0,w=0,h=0;
    require(!waterNormalReplayDepthBounds(bad,x,y,w,h),"wide warp rejected, not cropped");
    bad=r; bad.texture.mips[0].width=8192; bad.texture.mips[0].height=8192;
    reject(bad,"malformed oversize texture");
    std::string oversized(WaterNormalReplay::maxFileBytes+1,'x'); std::istringstream in(oversized);
    require(!readWaterNormalReplay(in,bad) && !bad.frame,"bounded hostile stream");
    for(auto u:{WaterSceneAddress::Clamp,WaterSceneAddress::Repeat,WaterSceneAddress::Mirror})
        for(auto v:{WaterSceneAddress::Clamp,WaterSceneAddress::Repeat,WaterSceneAddress::Mirror}) {
            auto addressed=r; addressed.depthSampler.u=u; addressed.depthSampler.v=v;
            std::vector<float> field(64*64);
            for(unsigned i=0;i<field.size();++i) field[i]=float(i)/4096;
            require(captureWaterNormalReplayDepth(field,addressed),"all nine captured sampler combinations");
            require(addressed.depthX==30 && addressed.depthY==30 && addressed.depthWidth==8 && addressed.depthHeight==8,
                "interior addressed ROI identical");
            std::vector<std::uint8_t> a,b; WaterNormalReplay decoded;
            require(encodeWaterNormalReplay(addressed,a) && decodeWaterNormalReplay(a,decoded) &&
                decoded.depthSampler.u==u && decoded.depthSampler.v==v && encodeWaterNormalReplay(decoded,b) && a==b,
                "wrapped sampler bits roundtrip without rewriting");
            for(unsigned row=0;row<8;++row) for(unsigned col=0;col<8;++col)
                require(addressed.depth[row*8+col]==field[(30+row)*64+30+col],"original ROI texels");
        }
    // Real failed export frame29067: production depth GL_REPEAT, nearest.
    bad=r; bad.width=3841; bad.height=1978; bad.x=3607; bad.y=746;
    bad.depthSampler.u=bad.depthSampler.v=WaterSceneAddress::Repeat;
    bad.refraction[0][0]={.939123511f,.377425253f,.940938294f,.376138031f};
    bad.refraction[0][1]={.940938294f,.376138031f,.940938294f,.376138031f};
    bad.refraction[1][0]={.939123154f,.377425402f,.940940559f,.376136571f};
    bad.refraction[1][1]={.940940559f,.376136571f,.939123154f,.377425402f};
    require(waterNormalReplayDepthBounds(bad,x,y,w,h) && x==3605 && y==741 && w==12 && h==8,
        "actual frame29067 repeat depth ROI 12x8 including rows743/744");
    auto edge=r; edge.width=edge.height=256;
    for(auto& packet:edge.refraction) { packet[0]={0,0,0,0}; packet[1]={0,0,0,0}; }
    edge.depthSampler.u=edge.depthSampler.v=WaterSceneAddress::Clamp;
    require(waterNormalReplayDepthBounds(edge,x,y,w,h) && x==0 && y==0 && w==3 && h==3,"clamp edge padding");
    edge.depthSampler.u=edge.depthSampler.v=WaterSceneAddress::Mirror;
    require(waterNormalReplayDepthBounds(edge,x,y,w,h) && x==0 && y==0 && w==3 && h==3,"mirror edge padding");
    edge.depthSampler.u=edge.depthSampler.v=WaterSceneAddress::Repeat;
    require(!waterNormalReplayDepthBounds(edge,x,y,w,h),"repeat seam too wide rejected instead of cropped/clamped");
    edge.width=edge.height=8;
    require(waterNormalReplayDepthBounds(edge,x,y,w,h) && x==0 && y==0 && w==8 && h==8,"small repeat seam includes actual far-edge neighbours");
    edge.width=edge.height=256;
    for(auto& packet:edge.refraction) { packet[0]={-.125f,1.125f,-.125f,1.125f}; packet[1]=packet[0]; }
    edge.depthSampler.u=edge.depthSampler.v=WaterSceneAddress::Repeat;
    require(waterNormalReplayDepthBounds(edge,x,y,w,h) && x==222 && y==30 && w==5 && h==5,"negative/above-one repeat coordinates");
    edge.depthSampler.u=edge.depthSampler.v=WaterSceneAddress::Mirror;
    require(waterNormalReplayDepthBounds(edge,x,y,w,h) && x==30 && y==222 && w==5 && h==5,"negative/above-one mirror coordinates");
    std::cout<<"WaterNormalReplayIO PASS checks="<<checks
        <<" floatBitsExact=1 threeFormats=1 originalMipBytesPreserved=1 depthRoiBound=64x64"
        <<" textureByteBound=8388608 clampRepeatMirror=1 nineSamplerCombinations=1 realFailedRoiReproduced=1"
        <<" failClosed=1 syntheticIOFixturesOnly=1 originalCaptureNotYetAvailable=1\n";
}
