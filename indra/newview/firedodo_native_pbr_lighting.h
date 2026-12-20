// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_sky_texture.h"
#include "firedodo_native_water_probe.h"
#include "firedodo_native_cpu_sky.h"
#include "firedodo_native_pbr_probe_shader.h"
#include "firedodo_native_reflection_probe_update.h"
#include <string>

// Portions translated from Second Life Viewer deferredUtil.glsl,
// reflectionProbeF.glsl and softenLightF.glsl, Copyright (C) 2007-2022,
// Linden Research, Inc., under GNU Lesser General Public License 2.1 only.
// See the viewer license. The GLSL PBR utilities also contain code from:
//
// MIT License
// Copyright (c) 2018 Sascha Willems
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.

namespace firedodo_native
{
// Owned inputs for the first PBR lighting stage. Spatial/local probe selection
// is a separate extension; these cubes are the viewer's actual default probes.
struct TerrainPbrLightingSnapshot
{
    Id frame=0;
    SkyTextureSnapshot brdf;
    SkyTextureSnapshot legacyLightFunc;
    bool hasLegacyLightFunc() const { return legacyLightFunc.role==SkyTextureRole::Environment &&
        legacyLightFunc.format==SkyTextureFormat::LinearRGBA32F &&
        legacyLightFunc.u==SkyTextureWrap::Clamp && legacyLightFunc.v==SkyTextureWrap::Clamp &&
        legacyLightFunc.filter==SkyTextureFilter::Point && legacyLightFunc.lastMip==0u &&
        legacyLightFunc.validate()==SkyTextureCheck::Ready; }
    WaterProbeSnapshot radiance,irradiance;
    std::array<float,16> inverseProjection{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    std::array<float,9> environmentTransform{{1,0,0,0,1,0,0,0,1}};
    // Default/automatic probe sphere in eye space. The viewer uses an
    // effective 4096 metre radius for automatic-probe parallax correction;
    // the default probe's actual refSphere radius is also exactly 4096.
    // b1 pbrDefaultProbe packs center.xyz and this effective radius in w.
    std::array<float,3> defaultProbeCenterEye{{0,0,0}};
    float defaultProbeRadius=4096.f;
    float maxProbeLod=0, radianceScale=1, irradianceScale=1;
    bool specularOcclusion=false;
    bool probesEnabled=true;
    // Class2 uses the original CPU sky cube in radiance, in raw sRGB code
    // values. It has no irradiance cube, parallax sphere or roughness mips.
    // Explicit None (both provider flags false) retains its historical meaning.
    bool class2CpuSky=false;
    float reflectionProbeAmbiance=0;
    bool hasClass2CpuSky() const { return class2CpuSky && !probesEnabled &&
        validClass2CpuSky(radiance,frame) && !irradiance.ready() && !irradiance.valueCount() &&
        maxProbeLod==0 && radianceScale==1 && irradianceScale==1 &&
        std::isfinite(reflectionProbeAmbiance) && reflectionProbeAmbiance>=0 && reflectionProbeAmbiance<=10; }
    bool hasEnvironment() const { return probesEnabled || hasClass2CpuSky(); }
    // Native defaults are an explicit alternative to CPU image banks. The
    // portable artifacts are minted by the producer; D3D consumers separately
    // match them to retained same-device GPU leases. Old callers remain on
    // the strict CPU path and cannot accidentally admit an empty image bank.
    bool validFor(Id expected,const ReflectionProbeSourceInputs* nativeDefaults=nullptr,
        bool allowSourceBootstrap=false) const
    {
        if(!frame || frame!=expected || (class2CpuSky && !hasClass2CpuSky()) ||
           brdf.validate()!=SkyTextureCheck::Ready ||
           brdf.role!=SkyTextureRole::Environment) return false;
        if(nativeDefaults)
        {
            const auto cpuEmpty=[](const WaterProbeSnapshot& probe) {
                return !probe.frame() && !probe.revision() && !probe.resource() &&
                    !probe.arrayCubes() && probe.mips().empty();
            };
            if(!probesEnabled || class2CpuSky || !nativeDefaults->ready ||
                !cpuEmpty(radiance) || !cpuEmpty(irradiance) ||
                !nativeDefaults->radiance.valid() || radianceScale!=nativeDefaults->radianceScale ||
                irradianceScale!=nativeDefaults->irradianceScale) return false;
            const auto& rad=nativeDefaults->radiance.info();
            ReflectionProbeUpdateConfig config; config.resolution=rad.extent.width;
            if(rad.face || rad.extent.width!=rad.extent.height || !config.valid() ||
                rad.mipLevels!=config.radianceMipLevels() ||
                maxProbeLod!=static_cast<float>(rad.mipLevels-1) ||
                (rad.kind!=ReflectionProbeArtifactKind::Radiance &&
                    rad.kind!=ReflectionProbeArtifactKind::ClearedRadiance) ||
                (rad.kind==ReflectionProbeArtifactKind::Radiance &&
                    (!rad.generation || rad.phase!=ReflectionProbeSourcePhase::Bounce)) ||
                (rad.kind==ReflectionProbeArtifactKind::ClearedRadiance &&
                    (rad.generation || rad.phase!=ReflectionProbeSourcePhase::Direct))) return false;
            if(nativeDefaults->irradiance.valid())
            {
                const auto& irr=nativeDefaults->irradiance.info();
                // Only the explicit native source pass may consume the
                // producer-cleared generation-zero pair. Ordinary receivers
                // still require a completed irradiance publication.
                const bool complete=irr.kind==ReflectionProbeArtifactKind::Irradiance && irr.generation;
                const bool cleared=allowSourceBootstrap &&
                    irr.kind==ReflectionProbeArtifactKind::ClearedIrradiance && !irr.generation &&
                    rad.kind==ReflectionProbeArtifactKind::ClearedRadiance && !rad.generation;
                if((!complete && !cleared) ||
                    irr.phase!=ReflectionProbeSourcePhase::Direct || irr.face ||
                    !(irr.identity==rad.identity) || irr.resource==rad.resource ||
                    irr.extent.width!=16 || irr.extent.height!=16 || irr.mipLevels!=1) return false;
            }
            else
            {
                const auto& absent=nativeDefaults->irradiance.info();
                if(irradianceScale!=0 || nativeDefaults->irradiance.owner() ||
                    !(absent.identity==ReflectionProbeUpdateIdentity{}) || absent.generation ||
                    absent.resource || absent.extent.width || absent.extent.height || absent.mipLevels ||
                    absent.face || absent.kind!=ReflectionProbeArtifactKind::SourceHdrFace ||
                    absent.phase!=ReflectionProbeSourcePhase::Direct) return false;
            }
        }
        else if(probesEnabled && (!radiance.ready() || !irradiance.ready() ||
            radiance.frame()!=frame || irradiance.frame()!=frame)) return false;
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        for(float value:environmentTransform) if(!std::isfinite(value)) return false;
        for(float value:defaultProbeCenterEye) if(!std::isfinite(value)) return false;
        if(!std::isfinite(defaultProbeRadius) || defaultProbeRadius!=4096.f) return false;
        return std::isfinite(maxProbeLod) && maxProbeLod>=0 && maxProbeLod<=16 &&
            std::isfinite(radianceScale) && radianceScale>=0 && radianceScale<=64 &&
            std::isfinite(irradianceScale) && irradianceScale>=0 && irradianceScale<=64;
    }
};

// Preserve the existing 0=None, 1=default and 2=spatial shader constants.
// Class2 is explicit and can never select the class3 spatial code by accident.
inline float pbrLightingProviderMode(const TerrainPbrLightingSnapshot& lighting,bool spatial=false)
{ return lighting.class2CpuSky?3.f:(spatial?2.f:(lighting.probesEnabled?1.f:0.f)); }

// Transcription of deferredUtil.glsl's calcDiffuseSpecular, pbrPunctual,
// pbrIbl and pbrBaseLight. Albedo and emissive are already linear here.
inline const char* terrainPbrLightingFunctions()
{
    return R"(
void pbrPunctual(float3 dc,float3 sc,float rough,float3 n,float3 v,float3 l,
    out float nl,out float3 diff,out float3 spec) {
    rough=max(rough,8.0/255.0); float a=rough*rough, a2=a*a;
    float3 hv=l+v; float3 h=dot(hv,hv)>1e-20?normalize(hv):n;
    nl=clamp(dot(n,l),.001,1); float nv=clamp(abs(dot(n,v)),.001,1);
    float nh=saturate(dot(n,h)),vh=saturate(dot(v,h));
    float r90=saturate(max(sc.r,max(sc.g,sc.b))*25);
    float3 F=sc+(r90-sc)*pow(1-vh,5);
    float G=(2*nl/(nl+sqrt(a2+(1-a2)*nl*nl)))*
        (2*nv/(nv+sqrt(a2+(1-a2)*nv*nv)));
    float f=(nh*a2-nh)*nh+1, D=a2/(3.141592653589793*f*f);
    diff=(1-F)*dc/3.141592653589793; spec=F*G*D/(4*nl*nv);
}
float3 pbrEnvironmentDirection(float3 direction) {
    return float3(dot(pbrEnvironment0.xyz,direction),dot(pbrEnvironment1.xyz,direction),
        dot(pbrEnvironment2.xyz,direction));
}
float3 pbrDefaultProbeDirection(float3 eye,float3 direction) {
    // reflectionProbeF.glsl sphereIntersect, followed by v -= probe center.
    // Automatic/default probes deliberately use a 4096m parallax sphere.
    float3 toCenter=pbrDefaultProbe.xyz-eye;
    float along=dot(toCenter,direction);
    float distanceSquared=dot(toCenter,toCenter)-along*along;
    float distance=along+sqrt(max(0,pbrDefaultProbe.w*pbrDefaultProbe.w-distanceSquared));
    return pbrEnvironmentDirection(eye+direction*distance-pbrDefaultProbe.xyz);
}
float3 nativePbrLight(int2 pixel,float3 albedo,float3 orm,float3 emissive,float3 n,float3 eye,
    float3 sunlit,float3 ambientLight,float shadow,float ambientOcclusion) {
    float3 v=dot(eye,eye)>1e-20?-normalize(eye):float3(0,0,1);
    float rough=saturate(orm.g),metal=saturate(orm.b),ao=saturate(orm.r);
    float3 dc=albedo*.96*(1-metal),sc=lerp(.04.xxx,albedo,metal);
    float nv=clamp(abs(dot(n,v)),.001,1);
    float3 irradiance=ambientLight, radiance=0;
    if(pbrConfig.z>.5) {
        radiance=max(0,pbrRadiance.SampleLevel(pbrSampler,
            pbrDefaultProbeDirection(eye,normalize(reflect(-v,n))),rough*pbrEnvironment0.w).rgb)*pbrEnvironment1.w;
        if(sunlight.w<.5) {
            float scale=pbrEnvironment2.w;
            float3 probe=max(0,pbrIrradiance.SampleLevel(pbrSampler,pbrDefaultProbeDirection(eye,n),0).rgb)*scale;
            irradiance=lerp(ambientLight,probe,min(scale,1));
        }
    }
    float3 capped=min(irradiance*shadowConfig.z,shadowConfig.w.xxx);
    float diagonal=(ssaoConfig.x+2*ssaoConfig.y)/3,offDiagonal=(ssaoConfig.x-ssaoConfig.y)/3;
    irradiance=lerp(diagonal*capped+offDiagonal*(capped.yzx+capped.zxy),irradiance,ambientOcclusion);
    if(shadow<.05 && ambientOcclusion<.85) {
        float weight=(1-shadow*20)*(1-ambientOcclusion);
        float luminance=dot(irradiance,float3(.2126,.7152,.0722));
        irradiance=lerp(irradiance,(luminance*.75).xxx,clamp(weight*.70,0,.80));
    }
    if(pbrConfig.y>.5) {
        float safeAo=saturate(min(ao,ambientOcclusion));
        float so=saturate(pow(nv+safeAo,2)-1+safeAo);
        radiance*=lerp(so,1,clamp((1-rough)*.75,0,.85));
    }
    float2 brdf=pbrConfig.x>.5?pbrBrdf.SampleLevel(brdfSampler,float2(nv,1-rough),0).rg:float2(0,0);
    float3 iblSpec=radiance*(sc*brdf.x+brdf.y)*ao;
    float nl; float3 diff,spec;
    pbrPunctual(dc,sc,rough,n,v,lightDirection.xyz,nl,diff,spec);
    float3 color=irradiance*dc*ao;
    if(sunlight.w>.5) {
        float3 finalAmbient=srgbToLinear(irradiance*.9)*dc;
        float3 sun=srgbToLinear(linearToSrgb(min(pow(nl,1.2),shadow).xxx)*sunlit*.7)*3.141592653589793;
        float3 finalSun=clamp(sun*((diff+spec)*shadow),0,10);
        color=srgbToLinear(linearToSrgb(finalAmbient)+linearToSrgb(finalSun)*1.1);
    } else color+=clamp(nl*(diff+spec),0,10)*sunlit*3*shadow;
    color+=iblSpec+emissive;
    [loop] for(uint index=0;index<(uint)localLightConfig.x;++index) {
        PointLight light=pointLights[index]; float3 lv=light.positionRadius.xyz-eye;
        float distance=length(lv);
        if(distance>1e-8 && distance<=light.positionRadius.w) {
            pbrPunctual(dc,sc,rough,n,v,lv/distance,nl,diff,spec);
            float attenuation=legacyDistanceAttenuation(distance/light.positionRadius.w,light.colorFalloff.w);
            color+=light.colorFalloff.rgb*attenuation*3*clamp(nl*(diff+spec),0,10)*(sunlight.w>.5?.9:1);
        }
    }
    [loop] for(uint index=0;index<(uint)localLightConfig.y;++index) {
        SpotLight light=spotLights[index]; float3 lv=light.positionRadius.xyz-eye;
        float distance=length(lv); float4 projected=mul(float4(eye,1),light.projection);
        if(distance>1e-8 && distance<light.positionRadius.w && projected.z>=0 && abs(projected.w)>1e-8) {
            projected.xyz/=projected.w;
            if(all(projected.xy>0) && all(projected.xy<1)) {
                // The projection origin differs from the light-volume center.
                // GLSL uses the center for clipping/LOD and this origin for BRDF.
                float3 originVector=light.projectorOrigin.xyz-eye;
                float3 spotDirection=dot(originVector,originVector)>1e-20?normalize(originVector):n;
                float initialNl=clamp(dot(n,spotDirection),.000001,1);
                pbrPunctual(dc,sc,rough,n,v,spotDirection,nl,diff,spec);
                float lod=saturate((-dot(lv,light.normalAmbiance.xyz)-light.projectorParameters.x)/
                    light.projectorParameters.y)*light.projectorParameters.z;
                float4 projector=sampleSpotProjector(index,projected.xy,lod);
                float2 edgeDistance=.5-abs(projected.xy-.5);
                float edge=.25*(light.projectorParameters.z>0?min(lod/(light.projectorParameters.z*.5),1):0);
                float edgeAttenuation=edge>0?saturate(min(edgeDistance.x,edgeDistance.y)/edge):1;
                float shadow=spotProjectorVisibility(index,pixel,light.projectorParameters.w);
                float attenuation=legacyDistanceAttenuation(distance/light.positionRadius.w,light.colorFalloff.w);
                // GL decodes before applying the edge fade to RGB and alpha.
                float3 diffuseProjector=srgbToLinear(projector.rgb)*projector.a*
                    edgeAttenuation*edgeAttenuation;
                float4 ambientProjector=sampleSpotProjector(index,
                    projected.xy,light.projectorParameters.z);
                float2 radialOffset=projected.xy-.5;
                float radialAttenuation=saturate((.25-dot(radialOffset,radialOffset))/.25);
                float ambiance=light.normalAmbiance.w;
                float ambientAmount=((initialNl*.5+.5)+1+(nl*nl*.5+.5))*ambiance;
                ambientAmount=min(ambientAmount*attenuation,1);
                float3 ambientProjectorColor=srgbToLinear(ambientProjector.rgb)*ambientProjector.a*
                    radialAttenuation*radialAttenuation*ambientAmount;
                color+=light.colorFalloff.rgb*(diffuseProjector*attenuation*shadow+ambientProjectorColor)*3.25*
                    clamp(nl*(diff+spec),0,10)*(sunlight.w>.5?.9:1);
            }
        }
    }
    return max(0,color)*lightDirection.w;
}
)";
}

// Share the already verified ordinary selector and PBR probe tap expressions.
// Scoped aliases bind them to separate deferred spatial constants/resources;
// the original default constants and legacy consumers retain their inputs.
inline std::string terrainPbrSpatialProbeFunctions()
{
    return std::string(R"(
#define environment0 pbrSpatialEnvironment0
#define environment1 pbrSpatialEnvironment1
#define environment2 pbrSpatialEnvironment2
#define radianceMap pbrSpatialDefaultRadiance
#define probeSampler pbrSampler
)")+nativeAlphaProbeFunctions()+nativePbrProbeFunctions()+R"(
#undef environment0
#undef environment1
#undef environment2
#undef radianceMap
#undef probeSampler
)";
}

// Preserve the public default-only source used by the scalar/GPU fixtures.
// This deferred specialization changes only the PBR IBL provider; SSAO, local
// lighting, BRDF, exposure and the legacy path keep their existing equations.
inline std::string terrainPbrSpatialLightingFunctions()
{
    std::string source=terrainPbrLightingFunctions();
    const std::string marker="if(pbrConfig.z>.5) {";
    source.replace(source.find(marker),marker.size(),R"(if(pbrConfig.z>2.5) {
        irradiance=nativeClass2Ambient(ambientLight,pbrEnvironment0.w);
        float3 direction=nativeClass2Direction(normalize(reflect(eye,n)),
            pbrEnvironment0.xyz,pbrEnvironment1.xyz,pbrEnvironment2.xyz);
        radiance=srgbToLinear(pbrRadiance.SampleLevel(pbrSampler,direction,0).rgb);
    } else if(pbrSpatialConfig.x>.5) {
        pbrSpatialProbes(eye,n,normalize(reflect(eye,n)),ambientLight,
            orm.g*pbrSpatialConfig.y,sunlight.w<.5,irradiance,radiance);
    } else if(pbrConfig.z>.5) {)");
    // SSR replaces only PBR environment radiance. The public default-only
    // source above and its frozen scalar fixtures remain unchanged.
    const std::string ssrBoundary="    float3 capped=min(irradiance*shadowConfig.z,shadowConfig.w.xxx);";
    source.insert(source.find(ssrBoundary),
        "    nativePbrSsrRadiance(pixel,eye,n,orm.g,radiance);\n");
    // softenLightF applies its terminal classic scale after PBR base lighting,
    // including IBL/emissive, before the separate deferred local-light passes.
    // Retain the historical None/class3 path and the original source helper.
    const std::string localBoundary="    [loop] for(uint index=0;index<(uint)localLightConfig.x;++index) {";
    source.insert(source.find(localBoundary),
        "    if(pbrConfig.z>2.5 && sunlight.w>.5) color*=1.1;\n");
    return source;
}
}
