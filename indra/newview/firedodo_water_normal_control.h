// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_wave_probe.h"

namespace firedodo_native
{
// Lightweight identity/interpretation of the already owned normal snapshot.
// No second texture readback, mip generation or claim of live content hashing.
struct WaterNormalControlSource
{
    std::uint64_t resource=0,revision=0;
    SkyTextureFormat format=SkyTextureFormat::LinearRGBA8;
    SkyTextureFilter filter=SkyTextureFilter::Point;
    SkyTextureWrap u=SkyTextureWrap::Clamp,v=SkyTextureWrap::Clamp;
    unsigned levels=0;
    std::array<std::array<unsigned,2>,14> extent{};
    bool valid() const {
        if(!resource || resource>UINT32_MAX || !revision || !levels || levels>extent.size() ||
           static_cast<unsigned>(format)>2 || static_cast<unsigned>(filter)>static_cast<unsigned>(SkyTextureFilter::NearestMipLinear) ||
           static_cast<unsigned>(u)>static_cast<unsigned>(SkyTextureWrap::Mirror) ||
           static_cast<unsigned>(v)>static_cast<unsigned>(SkyTextureWrap::Mirror)) return false;
        unsigned width=extent[0][0],height=extent[0][1];
        if(!width || !height || width>8192 || height>8192 ||
           (!skyTextureUsesMips(filter) && levels!=1)) return false;
        for(unsigned level=0;level<levels;++level) {
            if(extent[level]!=std::array<unsigned,2>{width,height}) return false;
            if(width==1 && height==1 && level+1<levels) return false;
            width=std::max(1u,width/2); height=std::max(1u,height/2);
        }
        return true;
    }
};
inline bool makeWaterNormalControlSource(const SkyTextureSnapshot& texture,WaterNormalControlSource& result)
{
    result={};
    if(texture.validate()!=SkyTextureCheck::Ready) return false;
    WaterNormalControlSource candidate;
    candidate.resource=texture.resource; candidate.revision=texture.revision;
    candidate.format=texture.format; candidate.filter=texture.filter;
    candidate.u=texture.u; candidate.v=texture.v; candidate.levels=static_cast<unsigned>(texture.mips.size());
    for(unsigned level=0;level<candidate.levels;++level)
        candidate.extent[level]={texture.mips[level].width,texture.mips[level].height};
    if(!candidate.valid()) return false;
    result=candidate; return true;
}
// Same requested GL query LOD in both directions isolates the exported native
// UV change. A native LOD query is logged separately, never silently substituted.
inline bool makeWaterReverseNormalInputs(const WaterWavePacket& nativeWaves,
    const WaterSamplingPacket& glSampling,WaterExplicitInputs& result)
{
    result={};
    if(!validWaterWavePacket(nativeWaves) || !validWaterSamplingPacket(glSampling)) return false;
    return makeWaterExplicitInputs(nativeWaves,glSampling,result);
}
// Independent control: same exported native UVs, but the native UNCLAMPED
// query LOD is passed literally to BOTH APIs. This does not replace the
// shared-GL-LOD control or reproduce an implicit anisotropic footprint.
inline bool makeWaterNativeLodNormalInputs(const WaterWavePacket& nativeWaves,
    const WaterSamplingPacket& nativeSampling,WaterExplicitInputs& result)
{
    result={};
    if(!validWaterWavePacket(nativeWaves) || !validWaterSamplingPacket(nativeSampling)) return false;
    return makeWaterExplicitInputs(nativeWaves,nativeSampling,result);
}
struct WaterNormalLodTrace
{
    std::array<std::array<double,3>,3> api{},lodShift{},remainingImplicitResidual{},priorImplicitResidual{};
    std::array<double,3> weightedLodShift{},weightedRemainingResidual{},weightedPriorResidual{},closureResidual{};
    bool apiExact=false,nativeLiteralMatchesImplicit=false;
};
// Caller retains original-color admission and zero normal blend. Signed double
// algebra on literal observations: prior residual = LOD shift + remaining
// residual. An exact match at a queried scalar still does not certify a full
// implicit footprint or prove the original raster's instruction lowering.
inline bool makeWaterNormalLodTrace(const WaterExplicitSamples& nativeAtGlLod,
    const WaterExplicitSamples& glAtNativeLod,const WaterExplicitSamples& nativeAtNativeLod,
    const WaterWavePacket& nativeWaves,WaterNormalLodTrace& result)
{
    result={};
    if(!validWaterExplicitPacket(nativeAtGlLod) || !validWaterExplicitPacket(glAtNativeLod) ||
       !validWaterExplicitPacket(nativeAtNativeLod) || !validWaterWavePacket(nativeWaves)) return false;
    WaterNormalLodTrace candidate;
    candidate.apiExact=glAtNativeLod==nativeAtNativeLod;
    candidate.nativeLiteralMatchesImplicit=true;
    const double weights[3]={.5,.2,.3};
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) {
        const double previous=nativeAtGlLod[wave][c],current=nativeAtNativeLod[wave][c];
        const double implicit=nativeWaves[wave+2][c];
        candidate.api[wave][c]=current-glAtNativeLod[wave][c];
        candidate.lodShift[wave][c]=current-previous;
        candidate.remainingImplicitResidual[wave][c]=implicit-current;
        candidate.priorImplicitResidual[wave][c]=implicit-previous;
        candidate.nativeLiteralMatchesImplicit=candidate.nativeLiteralMatchesImplicit && implicit==current;
        candidate.weightedLodShift[c]+=weights[wave]*candidate.lodShift[wave][c];
        candidate.weightedRemainingResidual[c]+=weights[wave]*candidate.remainingImplicitResidual[wave][c];
        candidate.weightedPriorResidual[c]+=weights[wave]*candidate.priorImplicitResidual[wave][c];
    }
    for(unsigned c=0;c<3;++c) candidate.closureResidual[c]=candidate.weightedPriorResidual[c]-
        candidate.weightedLodShift[c]-candidate.weightedRemainingResidual[c];
    result=candidate; return true;
}
}
