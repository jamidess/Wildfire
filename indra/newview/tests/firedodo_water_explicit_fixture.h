// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_wave_probe.h"
namespace firedodo_native_test
{
// Same literal UVs in both API suites. The middle wave changes only by the
// observed frame21028 query-LOD step (one 1/256); other waves are negatives.
inline firedodo_native::WaterExplicitInputs waterNativeLodFixtureInputs(bool nativeLod)
{
    return {{{{-.25f,1.125f,-3.078125f,1}},{{.375f,.625f,nativeLod?1.2890625f:1.29296875f,1}},
        {{2.f,-.375f,-.87890625f,1}}}};
}
// Constant zero/one texels per mip avoid RGBA8 spatial-filter rounding.
// Opposite adjacent mip endpoints give an independent analytic dyadic LOD oracle:
// wave1 RGB = (2*f-1, 1-2*f, 2*f-1), f = requested LOD - 1.
inline firedodo_native::SkyTextureSnapshot waterNativeLodFixture()
{
    using namespace firedodo_native;
    SkyTextureSnapshot texture; texture.resource=719; texture.revision=1;
    texture.u=texture.v=SkyTextureWrap::Repeat; texture.filter=SkyTextureFilter::Trilinear;
    for(unsigned level=0,size=64;size;size/=2,++level) {
        SkyTextureMip mip; mip.width=mip.height=size; mip.bytes.resize(std::size_t(size)*size*4);
        const std::uint8_t value=level==2?255:0;
        for(std::size_t pixel=0;pixel<std::size_t(size)*size;++pixel) {
            mip.bytes[pixel*4]=value; mip.bytes[pixel*4+1]=255-value;
            mip.bytes[pixel*4+2]=value; mip.bytes[pixel*4+3]=255;
        }
        texture.mips.push_back(std::move(mip));
    }
    texture.revision=skyTextureContentRevision(texture); return texture;
}
// Shared nonconstant byte fixture/oracle for the separate hidden GL and native
// tests. Every mip has distinct content; rows are in authored UV-v order.
inline firedodo_native::SkyTextureSnapshot waterExplicitFixture()
{
    using namespace firedodo_native;
    SkyTextureSnapshot texture; texture.resource=719; texture.revision=1;
    texture.u=texture.v=SkyTextureWrap::Repeat; texture.filter=SkyTextureFilter::Trilinear;
    for(unsigned level=0,size=64;size;size/=2,++level) {
        SkyTextureMip mip; mip.width=mip.height=size; mip.bytes.resize(std::size_t(size)*size*4);
        for(unsigned y=0;y<size;++y) for(unsigned x=0;x<size;++x) {
            const auto offset=(std::size_t(y)*size+x)*4;
            mip.bytes[offset]=static_cast<std::uint8_t>(64+(x*13+y*7+level*23)%128);
            mip.bytes[offset+1]=static_cast<std::uint8_t>(64+(x*3+y*17+level*11)%128);
            mip.bytes[offset+2]=static_cast<std::uint8_t>(192+(x+y+level)%64); mip.bytes[offset+3]=255;
        }
        texture.mips.push_back(std::move(mip));
    }
    texture.revision=skyTextureContentRevision(texture); return texture;
}
inline std::array<float,3> waterExplicitReference(const firedodo_native::SkyTextureSnapshot& texture,
    const std::array<float,4>& input)
{
    using namespace firedodo_native;
    const auto levelSample=[&](unsigned level) {
        const auto& mip=texture.mips[level];
        const float u=input[0]-std::floor(input[0]),v=input[1]-std::floor(input[1]);
        if(texture.filter==SkyTextureFilter::Point) {
            const unsigned px=static_cast<unsigned>(u*mip.width),py=static_cast<unsigned>(v*mip.height);
            std::array<float,3> result{};
            for(unsigned c=0;c<3;++c) result[c]=mip.bytes[(std::size_t(py)*mip.width+px)*4+c]/255.f;
            return result;
        }
        const float x=u*mip.width-.5f,y=v*mip.height-.5f;
        const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
        const float fx=x-ix,fy=y-iy;
        const auto fetch=[&](int a,int b,unsigned c) {
            const int w=static_cast<int>(mip.width),h=static_cast<int>(mip.height);
            a=(a%w+w)%w; b=(b%h+h)%h;
            return mip.bytes[(std::size_t(b)*mip.width+a)*4+c]/255.f;
        };
        std::array<float,3> result{};
        for(unsigned c=0;c<3;++c)
            result[c]=(fetch(ix,iy,c)*(1-fx)+fetch(ix+1,iy,c)*fx)*(1-fy)+
                (fetch(ix,iy+1,c)*(1-fx)+fetch(ix+1,iy+1,c)*fx)*fy;
        return result;
    };
    const float lod=texture.filter==SkyTextureFilter::Trilinear?
        std::max(0.f,std::min(static_cast<float>(texture.mips.size()-1),input[2])):0;
    const auto lo=static_cast<unsigned>(std::floor(lod)),hi=std::min(lo+1,static_cast<unsigned>(texture.mips.size()-1));
    auto a=levelSample(lo),b=levelSample(hi);
    for(unsigned c=0;c<3;++c) a[c]=(a[c]*(1-(lod-lo))+b[c]*(lod-lo))*2-1;
    return a;
}
}
