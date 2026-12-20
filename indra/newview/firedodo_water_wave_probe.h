// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_texture.h"
#include <array>
#include <algorithm>

namespace firedodo_native
{
// UVs, view position, three decoded/blended waves, view/up factor and distance.
// Five float4 packets fit the existing diagnostic planes, in a separate pass.
using WaterWavePacket=std::array<std::array<float,4>,5>;
// Three UV derivatives (dx.xy, bottom-left dy.xy), then API query pairs
// for waves 0/1 and wave 2. GL exports textureQueryLod(x,y); D3D exports
// CalculateLevelOfDetail / Unclamped. These are query results, not exact
// anisotropic footprints or guaranteed physical mip selections.
using WaterSamplingPacket=std::array<std::array<float,4>,5>;
// Literal float inputs shared by textureLod and SampleLevel. No interpolation
// or implicit derivatives are used by this control; texture zero only.
using WaterExplicitInputs=std::array<std::array<float,4>,3>; // UV, requested LOD, marker
using WaterExplicitSamples=std::array<std::array<float,4>,3>; // decoded RGB, marker
inline bool validWaterExplicitPacket(const WaterExplicitInputs& packet)
{
    for(const auto& wave:packet) {
        for(float value:wave) if(!std::isfinite(value)) return false;
        if(wave[3]!=1) return false;
    }
    return true;
}
inline bool makeWaterExplicitInputs(const WaterWavePacket& waves,const WaterSamplingPacket& sampling,
    WaterExplicitInputs& result)
{
    result={}; WaterExplicitInputs candidate{};
    for(const auto& plane:waves) for(float value:plane) if(!std::isfinite(value)) return false;
    for(const auto& plane:sampling) for(float value:plane) if(!std::isfinite(value)) return false;
    for(unsigned wave=0;wave<3;++wave) {
        const unsigned uvPlane=wave==2?1:0,uvOffset=wave==1?2:0;
        candidate[wave]={waves[uvPlane][uvOffset],waves[uvPlane][uvOffset+1],
            sampling[3+wave/2][(wave%2)*2+1],1};
    }
    if(!validWaterExplicitPacket(candidate) || sampling[4][2]!=1 || sampling[4][3]!=0) return false;
    result=candidate; return true;
}
inline bool compareWaterExplicitSamples(const WaterExplicitSamples& gl,const WaterExplicitSamples& native,
    std::array<std::array<float,3>,3>& result)
{
    result={};
    if(!validWaterExplicitPacket(gl) || !validWaterExplicitPacket(native)) return false;
    auto candidate=result;
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) {
        candidate[wave][c]=native[wave][c]-gl[wave][c];
        if(!std::isfinite(candidate[wave][c])) return false;
    }
    result=candidate; return true;
}
inline bool validWaterSamplingPacket(const WaterSamplingPacket& packet)
{
    for(const auto& plane:packet) for(float value:plane)
        if(!std::isfinite(value)) return false;
    return packet[4][2]==1 && packet[4][3]==0;
}
struct WaterSamplingError
{
    std::array<float,12> derivatives{};
    std::array<float,6> queries{};
};
inline bool compareWaterSampling(const WaterSamplingPacket& gl,const WaterSamplingPacket& native,
    WaterSamplingError& result)
{
    result={};
    if(!validWaterSamplingPacket(gl) || !validWaterSamplingPacket(native)) return false;
    WaterSamplingError candidate;
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<4;++c) {
        const float delta=native[wave][c]-gl[wave][c];
        if(!std::isfinite(delta)) return false;
        candidate.derivatives[wave*4+c]=delta;
    }
    for(unsigned i=0;i<6;++i) {
        const float delta=native[3+i/4][i%4]-gl[3+i/4][i%4];
        if(!std::isfinite(delta)) return false;
        candidate.queries[i]=delta;
    }
    result=candidate; return true;
}
inline bool validWaterWavePacket(const WaterWavePacket& packet)
{
    for(const auto& plane:packet) for(float value:plane)
        if(!std::isfinite(value)) return false;
    return packet[3][3]>=0 && packet[3][3]<=1 && packet[4][3]>=5;
}
struct WaterWaveError
{
    std::array<float,6> uv{};
    std::array<float,3> view{};
    std::array<float,9> waves{};
    float vdu=0,distance=0;
};
inline bool compareWaterWaves(const WaterWavePacket& gl,const WaterWavePacket& native,
    WaterWaveError& result)
{
    result={};
    if(!validWaterWavePacket(gl) || !validWaterWavePacket(native)) return false;
    WaterWaveError candidate;
    for(unsigned i=0;i<6;++i)
        candidate.uv[i]=native[i<4?0:1][i<4?i:i-4]-gl[i<4?0:1][i<4?i:i-4];
    candidate.view={native[1][2]-gl[1][2],native[1][3]-gl[1][3],native[2][3]-gl[2][3]};
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c)
        candidate.waves[wave*3+c]=native[wave+2][c]-gl[wave+2][c];
    candidate.vdu=native[3][3]-gl[3][3]; candidate.distance=native[4][3]-gl[4][3];
    for(float value:candidate.uv) if(!std::isfinite(value)) return false;
    for(float value:candidate.view) if(!std::isfinite(value)) return false;
    for(float value:candidate.waves) if(!std::isfinite(value)) return false;
    if(!std::isfinite(candidate.vdu) || !std::isfinite(candidate.distance)) return false;
    result=candidate; return true;
}
struct WaterPointSample
{
    std::array<float,3> wave{};
    std::array<unsigned,2> texel{};
    float boundaryDistance=0; // distance to a texel edge, in texels, not proof of GPU precision
};
// Independent CPU point/base-mip control at the exported UV. No mip/filter
// approximation is admitted. Edge-near controls remain ambiguous across APIs.
inline bool sampleWaterPoint(const SkyTextureSnapshot& texture,const std::array<float,2>& uv,
    WaterPointSample& result)
{
    result={};
    if(texture.validate()!=SkyTextureCheck::Ready || texture.filter!=SkyTextureFilter::Point ||
       texture.mips.size()!=1 || texture.format==SkyTextureFormat::SRGBA8 ||
       !std::isfinite(uv[0]) || !std::isfinite(uv[1])) return false;
    const auto& mip=texture.mips[0]; WaterPointSample candidate;
    candidate.boundaryDistance=.5f;
    const unsigned extents[2]={mip.width,mip.height};
    const SkyTextureWrap wraps[2]={texture.u,texture.v};
    for(unsigned axis=0;axis<2;++axis) {
        double coordinate=uv[axis];
        bool mirrorDescending=false;
        if(wraps[axis]==SkyTextureWrap::Repeat) coordinate-=std::floor(coordinate);
        else if(wraps[axis]==SkyTextureWrap::Mirror) {
            coordinate-=2.*std::floor(coordinate/2.);
            mirrorDescending=coordinate>=1.;
            if(coordinate>1.) coordinate=2.-coordinate;
        }
        else coordinate=std::max(0.,std::min(1.,coordinate));
        const double scaled=coordinate*extents[axis];
        // Reversed intervals preserve the original sampler's half-open texel
        // boundaries: an exact internal edge chooses the preceding texel.
        const double base=mirrorDescending?std::ceil(scaled)-1.:std::floor(scaled);
        candidate.texel[axis]=std::min(extents[axis]-1,static_cast<unsigned>(base));
        const double fraction=scaled-base;
        candidate.boundaryDistance=std::min(candidate.boundaryDistance,
            static_cast<float>(std::min(fraction,1-fraction)));
    }
    const std::size_t pixel=std::size_t(candidate.texel[1])*mip.width+candidate.texel[0];
    for(unsigned c=0;c<3;++c) {
        float value=0;
        if(texture.format==SkyTextureFormat::LinearRGBA32F)
            std::memcpy(&value,mip.bytes.data()+(pixel*4+c)*4,4);
        else value=mip.bytes[pixel*4+c]/255.f;
        candidate.wave[c]=value*2-1;
        if(!std::isfinite(candidate.wave[c])) return false;
    }
    result=candidate; return true;
}
}
