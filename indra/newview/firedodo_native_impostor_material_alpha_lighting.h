// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_legacy_alpha.h"
#include "firedodo_native_pbr_alpha.h"
#include "firedodo_native_impostor_modern_source.h"
#include <tuple>

namespace firedodo_native
{
inline bool emptyImpostorMaterialAlphaImage(const SkyTextureSnapshot& image)
{ return !image.resource && !image.revision && image.mips.empty(); }
inline bool emptyImpostorMaterialAlphaProbe(const WaterProbeSnapshot& probe)
{ return !probe.frame() && !probe.revision() && !probe.resource() && !probe.arrayCubes() && probe.mips().empty(); }
inline bool sameImpostorMaterialAlphaPbrMetadata(const TerrainPbrLightingSnapshot& a,const TerrainPbrLightingSnapshot& b)
{
    const auto fields=[](const auto& value) { return std::tie(value.frame,value.inverseProjection,value.environmentTransform,
        value.defaultProbeCenterEye,value.defaultProbeRadius,value.maxProbeLod,value.radianceScale,value.irradianceScale,
        value.specularOcclusion,value.probesEnabled,value.class2CpuSky,value.reflectionProbeAmbiance); };
    const auto same=[](const auto& x,const auto& y){return x.resource==y.resource && x.revision==y.revision &&
        skyTextureContentRevision(x)==skyTextureContentRevision(y);};
    return fields(a)==fields(b) && same(a.brdf,b.brdf) && same(a.legacyLightFunc,b.legacyLightFunc) &&
        emptyImpostorMaterialAlphaProbe(a.radiance) && emptyImpostorMaterialAlphaProbe(a.irradiance) &&
        emptyImpostorMaterialAlphaProbe(b.radiance) && emptyImpostorMaterialAlphaProbe(b.irradiance);
}

// Two explicit providers: original class2 CPU sky assets, or a completed native
// default publication with the actually observed source-eye PBR metadata.
// Native input never acquires a CPU probe image or a synthetic ready cube bank.
struct ImpostorMaterialAlphaLighting
{
    bool enabled=false;
    TerrainLightingParameters lighting;
    AlphaBlendAtmosphereParameters atmosphere;
    std::array<SkyTextureSnapshot,6> skyFaces;
    std::array<float,9> environmentTransform{{1,0,0,0,1,0,0,0,1}};
    float reflectionProbeAmbiance=0;
    SkyTextureSnapshot brdf,legacyLightFunc;
    TerrainPbrLightingSnapshot modernPbr;
    ImpostorModernSourceNativeInputs nativeInputs;
    bool modern() const {return !nativeInputs.empty();}
    const SkyTextureSnapshot& brdfInput() const {return modern()?modernPbr.brdf:brdf;}
    const SkyTextureSnapshot& legacyLightFuncInput() const {return modern()?modernPbr.legacyLightFunc:legacyLightFunc;}
    std::size_t textureCount() const {return enabled?(modern()?2u:3u):0u;}
    std::uint64_t textureBytes() const {std::uint64_t bytes=0;for(const auto& face:skyFaces)for(const auto& mip:face.mips)bytes+=mip.bytes.size();
        for(const auto* texture:{&brdf,&legacyLightFunc,&modernPbr.brdf,&modernPbr.legacyLightFunc})for(const auto& mip:texture->mips)bytes+=mip.bytes.size();return bytes;}
    bool valid() const {
        if(!enabled || !lighting.valid() || lighting.preExposure!=1.f || !atmosphere.valid() ||
           !std::isfinite(reflectionProbeAmbiance) || reflectionProbeAmbiance<0 || reflectionProbeAmbiance>10)return false;
        for(float value:environmentTransform)if(!std::isfinite(value))return false;
        if(modern()) {
            if(lighting.classicMode!=0.f || reflectionProbeAmbiance!=0 ||
                environmentTransform!=std::array<float,9>{{1,0,0,0,1,0,0,0,1}} ||
                !emptyImpostorMaterialAlphaImage(brdf) || !emptyImpostorMaterialAlphaImage(legacyLightFunc) ||
                !std::all_of(skyFaces.begin(),skyFaces.end(),emptyImpostorMaterialAlphaImage) ||
                !modernPbr.hasLegacyLightFunc())return false;
            return nativeInputs.validFor(modernPbr.frame,modernPbr);
        }
        if(!sameImpostorMaterialAlphaPbrMetadata(modernPbr,TerrainPbrLightingSnapshot{}))return false;
        for(const auto& face:skyFaces) {
            if(face.validate()!=SkyTextureCheck::Ready || face.role!=SkyTextureRole::Environment ||
               face.format!=SkyTextureFormat::LinearRGBA8 || face.u!=SkyTextureWrap::Clamp || face.v!=SkyTextureWrap::Clamp ||
               face.filter!=SkyTextureFilter::Linear || face.mips.size()!=1 || face.mips[0].width!=64 || face.mips[0].height!=64 ||
               face.resource!=skyFaces[0].resource || face.revision!=skyFaces[0].revision)return false;
        }
        TerrainPbrLightingSnapshot lookup;lookup.legacyLightFunc=legacyLightFunc;
        return brdf.validate()==SkyTextureCheck::Ready && brdf.role==SkyTextureRole::Environment && lookup.hasLegacyLightFunc();
    }
    bool validFor(Id frame) const {return valid() && (!modern() || modernPbr.frame==frame);}
};
inline bool sameImpostorMaterialAlphaLighting(const ImpostorMaterialAlphaLighting& a,const ImpostorMaterialAlphaLighting& b)
{
    const auto scalars=[](const auto& value) {
        const auto& l=value.lighting;const auto& p=value.atmosphere;
        return std::tie(value.enabled,value.environmentTransform,value.reflectionProbeAmbiance,
            l.lightDirection,l.sunlight,l.ambient,l.lightNorm,l.blueDensity,l.preExposure,l.classicMode,l.skyAmbientScale,
            l.skySunlightScale,l.cloudShadow,l.hazeDensity,l.densityMultiplier,l.maxY,l.ssaoIrradianceScale,l.ssaoIrradianceMax,
            l.ssaoEffectValue,l.ssaoEffectSaturation,p.blueHorizon,p.hazeHorizon,p.distanceMultiplier,p.glow,p.sunMoonGlowFactor,
            p.skyHdrScale,p.waterFogColor,p.waterFogDensity,p.waterFogKS);
    };
    if(scalars(a)!=scalars(b) || !a.nativeInputs.samePublication(b.nativeInputs) ||
        !sameImpostorMaterialAlphaPbrMetadata(a.modernPbr,b.modernPbr))return false;
    const auto same=[](const auto& x,const auto& y){return x.resource==y.resource && x.revision==y.revision &&
        skyTextureContentRevision(x)==skyTextureContentRevision(y);};
    if(!same(a.brdf,b.brdf) || !same(a.legacyLightFunc,b.legacyLightFunc))return false;
    for(unsigned face=0;face<6;++face)if(!same(a.skyFaces[face],b.skyFaces[face]))return false;
    return true;
}
inline bool neutralImpostorMaterialAlphaLighting(const ImpostorMaterialAlphaLighting& value)
{return sameImpostorMaterialAlphaLighting(value,ImpostorMaterialAlphaLighting{});}
}
