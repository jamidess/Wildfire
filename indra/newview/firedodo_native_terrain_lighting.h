// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain_deferred_scene.h"
#include "firedodo_native_sky_upload.h"
#include "firedodo_native_lighting_parameters.h"
#include "firedodo_native_pbr_lighting.h"
#include "firedodo_native_legacy_material_lighting.h"
#include "firedodo_native_water_probe_resources.h"
#include "firedodo_native_reflection_probe_cube_input.h"
#include "firedodo_native_pbr_probe_resources.h"
#include "firedodo_native_spatial_probe_resources.h"
#include "firedodo_native_directional_shadow_scene.h"
#include "firedodo_native_water_absorption.h"
#include "firedodo_native_ambient_occlusion.h"
#include "firedodo_native_projector_shadow_scene.h"
#include "firedodo_native_spot_projector_resources.h"
#include "firedodo_native_ssr_resources.h"
#include "firedodo_native_ssr_shader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <limits>
#include <string>
#include <stdexcept>
#include <vector>
#include <d3dcompiler.h>
#include <wrl/client.h>

namespace firedodo_native
{
// Deep CPU-owned screen-space sun-shadow plane for the next bounded lighting
// input. One R32 sample maps exactly to softenLight's lightMap.r.
struct TerrainSunShadowSnapshot
{
    Extent extent;
    std::vector<float> texels;
    bool validFor(Extent expected) const
    {
        if(!extent.valid() || extent.width!=expected.width || extent.height!=expected.height ||
           texels.size()!=std::size_t(extent.width)*extent.height) return false;
        for(float value:texels)
            if(!std::isfinite(value) || value<0.f || value>1.f) return false;
        return true;
    }
};

// Deep CPU-owned ambient-occlusion plane matching softenLight's lightMap.g.
// Keeping it separate from the red sun-shadow plane makes both inputs and
// their negative controls independently provable.
struct TerrainAmbientOcclusionSnapshot
{
    Extent extent;
    std::vector<float> texels;
    bool validFor(Extent expected) const
    {
        if(!extent.valid() || extent.width!=expected.width || extent.height!=expected.height ||
           texels.size()!=std::size_t(extent.width)*extent.height) return false;
        for(float value:texels)
            if(!std::isfinite(value) || value<0.f || value>1.f) return false;
        return true;
    }
};

// Deep CPU-owned screen-space projector-shadow plane. Firestorm stores the
// two selected projector shadows in lightMap.b/lightMap.a. Each immutable R32
// plane belongs to one resolved slot; batches route each light explicitly.
struct TerrainSpotShadowSnapshot
{
    Extent extent;
    std::vector<float> texels;
    bool validFor(Extent expected) const
    {
        if(!extent.valid() || extent.width!=expected.width || extent.height!=expected.height ||
           texels.size()!=std::size_t(extent.width)*extent.height) return false;
        for(float value:texels)
            if(!std::isfinite(value) || value<0.f || value>1.f) return false;
        return true;
    }
};

// Immutable eye-space point lights for the first bounded local-light
// consumer. Positions and the inverse projection use D3D clip conventions;
// colors are already linear, matching LLVOVolume::getLightLinearColor().
// Projectors, spotlights, specular response and contact shadows deliberately
// remain outside this contract.
struct TerrainPointLight
{
    std::array<float,3> positionEye{{0.f,0.f,0.f}};
    float radius=0.f;
    std::array<float,3> colorLinear{{0.f,0.f,0.f}};
    float falloff=0.f;

    bool valid() const
    {
        for(float value:positionEye) if(!std::isfinite(value)) return false;
        for(float value:colorLinear)
            if(!std::isfinite(value) || value<0.f || value>64.f) return false;
        return std::isfinite(radius) && radius>.001f && radius<=1000000.f &&
            std::isfinite(falloff) && falloff>=0.f && falloff<=64.f;
    }
};

struct TerrainPointLightSnapshot
{
    static constexpr std::size_t maxLights=256;
    // Row-major inverse D3D projection. HLSL consumes it with mul(row, matrix).
    std::array<float,16> inverseProjection{{1,0,0,0, 0,1,0,0,
                                            0,0,1,0, 0,0,0,1}};
    std::vector<TerrainPointLight> lights;

    bool valid() const
    {
        if(lights.empty() || lights.size()>maxLights) return false;
        for(float value:inverseProjection) if(!std::isfinite(value)) return false;
        for(const auto& light:lights) if(!light.valid()) return false;
        return true;
    }
};

// Optional two-slot visibility boundary for explicit batches. A slot has
// exactly one native producer or one independent CPU diagnostic plane.
// Existing one-light arguments remain compatible and cannot be mixed with it.
struct TerrainSpotShadowInputs
{
    std::array<const TerrainSpotShadowSnapshot*,2> cpu{};
    std::array<const ProjectorShadowVisibilityFrame*,2> native{};
};

inline float terrainSrgbToLinear(float value)
{
    return value<=.04045f ? value/12.92f :
        std::pow((value+.055f)/1.055f,2.4f);
}

inline float terrainLinearToSrgb(float value)
{
    return value<=.0031308f ? value*12.92f :
        1.055f*std::pow(value,1.f/2.4f)-.055f;
}

// Independent scalar equivalent of the owned D3D12 SRV/sampler. SRGBA8 is
// decoded once here by the texture format; the legacy projector shader applies
// its explicit second sRGB conversion after sampling.
inline std::array<float,4> sampleTerrainProjector(const SkyTextureSnapshot& texture,
    float u,float v,float lod)
{
    const auto fetch=[&](unsigned level,int x,int y)
    {
        const auto& mip=texture.mips[level];
        const auto address=[](int coordinate,int extent,SkyTextureWrap wrap)
        {
            if(wrap==SkyTextureWrap::Mirror)
            {
                const int reflected=(coordinate%(2*extent)+2*extent)%(2*extent);
                return reflected<extent?reflected:2*extent-1-reflected;
            }
            return wrap==SkyTextureWrap::Repeat ?
                (coordinate%extent+extent)%extent :
                std::max(0,std::min(extent-1,coordinate));
        };
        x=address(x,static_cast<int>(mip.width),texture.u);
        y=address(y,static_cast<int>(mip.height),texture.v);
        std::array<float,4> value{};
        const std::size_t pixel=std::size_t(y)*mip.width+static_cast<unsigned>(x);
        for(unsigned component=0;component<4;++component)
        {
            if(texture.format==SkyTextureFormat::LinearRGBA32F)
                std::memcpy(&value[component],mip.bytes.data()+
                    (pixel*4+component)*sizeof(float),sizeof(float));
            else
            {
                value[component]=mip.bytes[pixel*4+component]/255.f;
                if(component<3 && texture.format==SkyTextureFormat::SRGBA8)
                    value[component]=terrainSrgbToLinear(value[component]);
            }
        }
        return value;
    };
    // The min/mag decision uses the footprint before accessible-LOD clamping.
    const bool mixedMinification=texture.filter==SkyTextureFilter::NearestMipLinear && lod>0;
    const auto levelSample=[&](unsigned level)
    {
        const auto& mip=texture.mips[level];
        if(texture.filter==SkyTextureFilter::Point ||
           mixedMinification)
            return fetch(level,static_cast<int>(std::floor(u*mip.width)),
                static_cast<int>(std::floor(v*mip.height)));
        const float x=u*mip.width-.5f,y=v*mip.height-.5f;
        const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
        const float fx=x-ix,fy=y-iy;
        auto a=fetch(level,ix,iy),b=fetch(level,ix+1,iy);
        auto c=fetch(level,ix,iy+1),d=fetch(level,ix+1,iy+1);
        for(unsigned component=0;component<4;++component)
            a[component]=(a[component]*(1-fx)+b[component]*fx)*(1-fy)+
                (c[component]*(1-fx)+d[component]*fx)*fy;
        return a;
    };
    lod=skyTextureUsesMips(texture.filter) ?
        std::max(0.f,std::min(static_cast<float>(texture.mips.size()-1),lod)) : 0.f;
    const unsigned low=static_cast<unsigned>(std::floor(lod));
    const unsigned high=std::min(low+1,static_cast<unsigned>(texture.mips.size()-1));
    auto result=levelSample(low); const auto next=levelSample(high);
    const float fraction=lod-low;
    for(unsigned component=0;component<4;++component)
        result[component]=result[component]*(1-fraction)+next[component]*fraction;
    return result;
}

inline std::array<float,3> reconstructTerrainEyePosition(std::uint32_t x,std::uint32_t y,
    Extent extent,float depth,const std::array<float,16>& inverseProjection)
{
    if(!extent.valid() || x>=extent.width || y>=extent.height ||
       !std::isfinite(depth) || depth<0.f || depth>1.f) return {};
    const std::array<float,4> clip{{
        2.f*(float(x)+.5f)/float(extent.width)-1.f,
        1.f-2.f*(float(y)+.5f)/float(extent.height),depth,1.f}};
    std::array<float,4> eye{};
    for(unsigned column=0;column<4;++column)
        for(unsigned row=0;row<4;++row)
            eye[column]+=clip[row]*inverseProjection[row*4+column];
    if(!std::isfinite(eye[3]) || std::abs(eye[3])<1e-8f) return {};
    return {{eye[0]/eye[3],eye[1]/eye[3],eye[2]/eye[3]}};
}

inline std::array<float,3> shadeTerrainPointLightsDiagnostic(
    const std::array<float,4>& diffuse,const std::array<float,4>& encodedNormal,
    const std::array<float,3>& eyePosition,const TerrainLightingParameters& parameters,
    const TerrainPointLightSnapshot* pointLights)
{
    std::array<float,3> result{};
    if(!pointLights) return result;
    if(!parameters.valid() || !pointLights->valid()) return result;
    const float x=encodedNormal[0]*4.f-2.f;
    const float y=encodedNormal[1]*4.f-2.f;
    const float f=x*x+y*y;
    const float g=std::sqrt(std::max(0.f,1.f-f*.25f));
    const std::array<float,3> normal{{x*g,y*g,1.f-f*.5f}};
    const float classicScale=parameters.classicMode>.5f?.9f:1.f;
    for(const auto& light:pointLights->lights)
    {
        std::array<float,3> vector{{light.positionEye[0]-eyePosition[0],
            light.positionEye[1]-eyePosition[1],light.positionEye[2]-eyePosition[2]}};
        const float distance=std::sqrt(vector[0]*vector[0]+vector[1]*vector[1]+
            vector[2]*vector[2]);
        if(distance<=1e-8f || distance>light.radius) continue;
        for(float& value:vector) value/=distance;
        const float nl=std::max(0.f,normal[0]*vector[0]+normal[1]*vector[1]+
            normal[2]*vector[2]);
        if(nl<=0.f) continue;
        const float d=std::max(0.f,std::min(1.f,distance/light.radius));
        float window=std::max(0.f,std::min(1.f,1.f-d*d*d*d));
        window*=window;
        float attenuation=1.f-std::max(0.f,std::min(1.f,
            (d+light.falloff)/(1.f+light.falloff)));
        attenuation=attenuation*attenuation*window*2.f;
        for(unsigned component=0;component<3;++component)
            result[component]+=light.colorLinear[component]*nl*attenuation*
                terrainSrgbToLinear(diffuse[component])*classicScale*parameters.preExposure;
    }
    return result;
}

inline std::array<float,3> shadeTerrainSpotLightsDiagnostic(
    const std::array<float,4>& diffuse,const std::array<float,4>& encodedNormal,
    const std::array<float,3>& eyePosition,const TerrainLightingParameters& parameters,
    const TerrainSpotLightSnapshot* spotLights,float projectorShadow=1.f,
    const std::array<float,2>* projectorShadows=nullptr)
{
    std::array<float,3> result{};
    if(!spotLights) return result;
    if(!parameters.valid() || !spotLights->valid() || !std::isfinite(projectorShadow) ||
       projectorShadow<0.f || projectorShadow>1.f ||
       (spotLights->batched() && spotLights->hasShadows() && !projectorShadows)) return result;
    if(projectorShadows) for(float value:*projectorShadows)
        if(!std::isfinite(value) || value<0.f || value>1.f) return result;
    const float x=encodedNormal[0]*4.f-2.f;
    const float y=encodedNormal[1]*4.f-2.f;
    const float f=x*x+y*y;
    const float g=std::sqrt(std::max(0.f,1.f-f*.25f));
    const std::array<float,3> normal{{x*g,y*g,1.f-f*.5f}};
    const float classicScale=parameters.classicMode>.5f?.9f:1.f;
    for(std::size_t lightIndex=0;lightIndex<spotLights->lights.size();++lightIndex)
    {
        const auto& light=spotLights->lights[lightIndex];
        const auto binding=spotLights->bindingAt(lightIndex);
        const auto& texture=spotLights->projectorAt(binding.projectorAsset);
        std::array<float,3> vector{{light.positionEye[0]-eyePosition[0],
            light.positionEye[1]-eyePosition[1],light.positionEye[2]-eyePosition[2]}};
        const float distance=std::sqrt(vector[0]*vector[0]+vector[1]*vector[1]+
            vector[2]*vector[2]);
        if(distance<=1e-8f || distance>=light.radius) continue;
        std::array<float,4> projected{};
        const std::array<float,4> position{{eyePosition[0],eyePosition[1],eyePosition[2],1.f}};
        for(unsigned column=0;column<4;++column)
            for(unsigned row=0;row<4;++row)
                projected[column]+=position[row]*light.projection[row*4+column];
        if(!std::isfinite(projected[3]) || std::abs(projected[3])<1e-8f) continue;
        for(unsigned component=0;component<3;++component) projected[component]/=projected[3];
        if(projected[2]<=0.f || projected[0]<=0.f || projected[0]>=1.f ||
           projected[1]<=0.f || projected[1]>=1.f) continue;
        std::array<float,3> direction=vector;
        for(float& value:direction) value/=distance;
        const float nl=std::max(0.f,normal[0]*direction[0]+normal[1]*direction[1]+
            normal[2]*direction[2]);
        const float d=std::max(0.f,std::min(1.f,distance/light.radius));
        float window=std::max(0.f,std::min(1.f,1.f-d*d*d*d)); window*=window;
        float attenuation=1.f-std::max(0.f,std::min(1.f,
            (d+light.falloff)/(1.f+light.falloff)));
        attenuation=attenuation*attenuation*window*2.f;
        const float lightDistance=-(vector[0]*light.projectorNormalEye[0]+
            vector[1]*light.projectorNormalEye[1]+vector[2]*light.projectorNormalEye[2]);
        const float lit=nl*attenuation;
        const float lod=std::max(0.f,std::min(1.f,
            (lightDistance-light.projectorParameters[0])/light.projectorParameters[1]))*
            light.projectorParameters[2];
        auto diffuseProjector=sampleTerrainProjector(texture,
            projected[0],projected[1],lod);
        auto ambientProjector=sampleTerrainProjector(texture,
            projected[0],projected[1],light.projectorParameters[2]);
        for(unsigned component=0;component<3;++component)
        {
            diffuseProjector[component]=terrainSrgbToLinear(diffuseProjector[component]);
            ambientProjector[component]=terrainSrgbToLinear(ambientProjector[component]);
        }
        const float edgeDistance=std::min(.5f-std::abs(projected[0]-.5f),
            .5f-std::abs(projected[1]-.5f));
        const float detail=light.projectorParameters[2]>.000001f ?
            std::min(lod/(light.projectorParameters[2]*.5f),1.f):0.f;
        const float edge=.25f*detail;
        const float edgeFactor=edge>.000001f ?
            std::max(0.f,std::min(1.f,edgeDistance/edge)):1.f;
        for(float& component:diffuseProjector) component*=edgeFactor;
        const float dx=projected[0]-.5f,dy=projected[1]-.5f;
        const float radial=std::max(0.f,std::min(1.f,(.25f-dx*dx-dy*dy)/.25f));
        for(float& component:ambientProjector) component*=radial;
        float ambientAmount=nl>0.f?(nl*.5f+.5f)*light.ambiance:0.f;
        ambientAmount+=light.ambiance+(nl*nl*.5f+.5f)*light.ambiance;
        ambientAmount=std::min(ambientAmount*attenuation,std::max(0.f,1.f-lit));
        const float backFacing=std::max(0.f,-direction[0]*normal[0]-
            direction[1]*normal[1]-direction[2]*normal[2]);
        const float visibility=projectorShadows && binding.shadowChannel>=2 ?
            (*projectorShadows)[static_cast<unsigned>(binding.shadowChannel-2)]:projectorShadow;
        const float shadow=light.projectorParameters[3]>=0.f ?
            std::max(0.f,std::min(1.f,visibility+light.projectorParameters[3])):1.f;
        for(unsigned component=0;component<3;++component)
        {
            const float albedo=terrainSrgbToLinear(diffuse[component]);
            const float directSample=diffuseProjector[component]*diffuseProjector[3];
            const float ambientSample=ambientProjector[component]*ambientProjector[3];
            const float direct=light.colorLinear[component]*directSample*lit*albedo*shadow;
            const float ambient=albedo*ambientAmount*light.colorLinear[component]*
                ambientSample*backFacing;
            result[component]+=(direct+ambient)*classicScale*parameters.preExposure;
        }
    }
    return result;
}

inline std::array<float,4> shadeTerrainLightingDiagnostic(
    const std::array<float,4>& diffuse,const std::array<float,4>& encodedNormal,
    float depth,const TerrainLightingParameters& parameters,float sunShadow=1.f,
    float ambientOcclusion=1.f,const TerrainPointLightSnapshot* pointLights=nullptr,
    std::uint32_t pixelX=0,std::uint32_t pixelY=0,Extent extent={},
    const TerrainSpotLightSnapshot* spotLights=nullptr,
    const TerrainSpotShadowSnapshot* spotShadow=nullptr,
    const WaterAbsorptionSnapshot* waterAbsorption=nullptr,
    const TerrainSpotShadowInputs* batchSpotShadows=nullptr)
{
    std::array<float,4> result{};
    std::array<float,2> projectorShadows{{1.f,1.f}};
    if(spotLights && spotLights->batched() && spotShadow) return result;
    if(batchSpotShadows)
    {
        if(!spotLights || !spotLights->batched() || !spotLights->valid() || spotShadow) return result;
        for(unsigned slot=0;slot<2;++slot)
        {
            const auto* plane=batchSpotShadows->cpu[slot];
            if(batchSpotShadows->native[slot] ||
               spotLights->usesShadowSlot(slot)!=(plane!=nullptr) ||
               (plane && (!plane->validFor(extent) || pixelX>=extent.width || pixelY>=extent.height))) return result;
            if(plane) projectorShadows[slot]=plane->texels[std::size_t(pixelY)*extent.width+pixelX];
        }
    }
    if(!parameters.valid() || !std::isfinite(depth) || depth>=1.f ||
       !std::isfinite(sunShadow) || sunShadow<0.f || sunShadow>1.f ||
       !std::isfinite(ambientOcclusion) || ambientOcclusion<0.f ||
       ambientOcclusion>1.f || (spotShadow && !spotShadow->validFor(extent)) ||
       (spotLights && spotLights->batched() ?
            (spotLights->hasShadows() && !batchSpotShadows):
            ((spotLights && spotLights->hasShadows())!=(spotShadow!=nullptr))) ||
       (waterAbsorption && (!waterAbsorption->valid() || depth<0.f ||
            waterAbsorption->extent.width!=extent.width ||
            waterAbsorption->extent.height!=extent.height ||
            pixelX>=extent.width || pixelY>=extent.height ||
            (pointLights && !waterAbsorptionProjectionMatches(
                waterAbsorption->inverseProjection,pointLights->inverseProjection)) ||
            (spotLights && !waterAbsorptionProjectionMatches(
                waterAbsorption->inverseProjection,spotLights->inverseProjection))))) return result;
    const float x=encodedNormal[0]*4.f-2.f;
    const float y=encodedNormal[1]*4.f-2.f;
    const float f=x*x+y*y;
    const float g=std::sqrt(std::max(0.f,1.f-f*.25f));
    const std::array<float,3> normal{{x*g,y*g,1.f-f*.5f}};
    float direct=std::max(0.f,std::min(1.f,
        normal[0]*parameters.lightDirection[0]+normal[1]*parameters.lightDirection[1]+
        normal[2]*parameters.lightDirection[2]));
    direct=std::min(direct,std::max(sunShadow,
        std::max(0.f,std::min(1.f,diffuse[3]))));
    if(parameters.classicMode>.5f) direct=std::pow(direct,1.2f);
    const float opposite=std::min(std::abs(
        normal[0]*parameters.lightDirection[0]+normal[1]*parameters.lightDirection[1]+
        normal[2]*parameters.lightDirection[2]),1.f);
    const float ambientLighting=1.f-.25f*opposite*opposite;
    float waterDepth=0.f;
    if(waterAbsorption) {
        const auto eye=reconstructTerrainEyePosition(pixelX,pixelY,extent,depth,
            waterAbsorption->inverseProjection);
        const auto& plane=waterAbsorption->waterPlane;
        waterDepth=std::max(0.f,-(eye[0]*plane[0]+eye[1]*plane[1]+eye[2]*plane[2]+plane[3]));
    }
    constexpr std::array<float,3> waterExtinction{{.28f,.08f,.035f}};
    for(unsigned component=0;component<3;++component)
    {
        const float lightAttenuation=(parameters.blueDensity[component]+
            parameters.hazeDensity*.25f)*(parameters.densityMultiplier*parameters.maxY);
        const float aboveHorizon=1.f/std::max(1e-6f,parameters.lightNorm[1]);
        float sunlit=parameters.sunlight[component]*std::exp(-lightAttenuation*aboveHorizon);
        const float cloudAmbient=parameters.ambient[component]+(1.f-parameters.ambient[component])*
            parameters.cloudShadow*.5f;
        float ambient=std::pow(std::max(0.f,cloudAmbient),.9f)*.57f*ambientLighting;
        if(parameters.classicMode<.5f)
        {
            sunlit=terrainSrgbToLinear(sunlit);
            ambient=terrainSrgbToLinear(ambient);
        }
        sunlit*=parameters.skySunlightScale;
        if(waterAbsorption) sunlit*=std::exp(-2.f*waterExtinction[component]*waterDepth);
        ambient*=parameters.skyAmbientScale;
        const float capped=std::min(ambient*parameters.ssaoIrradianceScale,
            parameters.ssaoIrradianceMax);
        const float diagonal=(parameters.ssaoEffectValue+
            2.f*parameters.ssaoEffectSaturation)/3.f;
        const float offDiagonal=(parameters.ssaoEffectValue-
            parameters.ssaoEffectSaturation)/3.f;
        float otherCapped=0.f;
        for(unsigned other=0;other<3;++other)
        {
            float otherAmbient=std::pow(std::max(0.f,parameters.ambient[other]+
                (1.f-parameters.ambient[other])*parameters.cloudShadow*.5f),.9f)*
                .57f*ambientLighting;
            if(parameters.classicMode<.5f) otherAmbient=terrainSrgbToLinear(otherAmbient);
            otherAmbient*=parameters.skyAmbientScale;
            if(other!=component) otherCapped+=std::min(
                otherAmbient*parameters.ssaoIrradianceScale,parameters.ssaoIrradianceMax);
        }
        const float occluded=diagonal*capped+offDiagonal*otherCapped;
        ambient=occluded*(1.f-ambientOcclusion)+ambient*ambientOcclusion;
        if(parameters.classicMode>.5f) sunlit*=1.35f;
        float lighting=ambient;
        if(parameters.classicMode>.5f)
        {
            lighting=terrainSrgbToLinear(ambient*.9f+
                terrainLinearToSrgb(direct)*sunlit*.7f);
        }
        else lighting+=direct*sunlit;
        const float classicScale=parameters.classicMode>.5f?1.1f:1.f;
        result[component]=std::max(0.f,terrainSrgbToLinear(diffuse[component])*
            lighting*classicScale*parameters.preExposure);
    }
    result[3]=1.f;
    if((pointLights || spotLights) && extent.valid())
    {
        const auto eyePosition=reconstructTerrainEyePosition(pixelX,pixelY,extent,depth,
            waterAbsorption?waterAbsorption->inverseProjection:
                (pointLights?pointLights->inverseProjection:spotLights->inverseProjection));
        const auto local=shadeTerrainPointLightsDiagnostic(diffuse,encodedNormal,eyePosition,
            parameters,pointLights);
        const float projectorShadow=spotShadow?
            spotShadow->texels[std::size_t(pixelY)*extent.width+pixelX]:1.f;
        const auto projected=shadeTerrainSpotLightsDiagnostic(diffuse,encodedNormal,eyePosition,
            parameters,spotLights,projectorShadow,batchSpotShadows?&projectorShadows:nullptr);
        for(unsigned component=0;component<3;++component)
            result[component]+=local[component]+projected[component];
    }
    return result;
}

// Compile literal texture/sampler accesses so SM5 never dynamically indexes a
// resource array. Routing data may vary per pixel without descriptor indexing.
inline std::string terrainSpotProjectorShader()
{
    std::string source="StructuredBuffer<uint2> spotBindings : register(t15);\n"
        "Texture2D<float> spotShadowMap1 : register(t16);\n";
    for(unsigned asset=1;asset<TerrainSpotLightSnapshot::maxProjectors;++asset)
    {
        source+="Texture2D<float4> spotProjectionMap"+std::to_string(asset)+
            " : register(t"+std::to_string(16+asset)+");\n";
        source+="SamplerState spotProjectionSampler"+std::to_string(asset)+
            " : register(s"+std::to_string(3+asset)+");\n";
    }
    source+="float4 sampleSpotProjector(uint lightIndex,float2 uv,float lod) {\n"
        "uint asset=spotBindings[lightIndex].x;\n";
    for(unsigned asset=1;asset<TerrainSpotLightSnapshot::maxProjectors;++asset)
        source+="if(asset=="+std::to_string(asset)+") return spotProjectionMap"+
            std::to_string(asset)+".SampleLevel(spotProjectionSampler"+
            std::to_string(asset)+",uv,lod);\n";
    source+="return projectionMap.SampleLevel(projectionSampler,uv,lod);\n}\n"
        "float spotProjectorVisibility(uint lightIndex,int2 pixel,float fade) {\n"
        "if(fade<0) return 1;\n"
        "float raw=spotBindings[lightIndex].y==3?spotShadowMap1.Load(int3(pixel,0)):"
        "spotShadowMap.Load(int3(pixel,0));\nreturn saturate(raw+fade);\n}\n";
    return source;
}

inline std::string terrainLightingDiagnosticShader()
{
    return std::string(R"(
cbuffer LightingConstants : register(b0) {
    float4 lightDirection; float4 sunlight; float4 ambient;
    float4 lightNorm; float4 blueDensity; float4 atmosphere;
    float4 shadowConfig;
    float4 ssaoConfig;
    row_major float4x4 inverseProjection;
    float4 localLightConfig;
    float4 waterPlane;
};
Texture2D<float4> diffuseMap : register(t0);
Texture2D<float4> specularMap : register(t1);
Texture2D<float4> normalMap : register(t2);
Texture2D<float> depthMap : register(t3);
Texture2D<float> sunShadowMap : register(t4);
Texture2D<float> ambientOcclusionMap : register(t5);
struct PointLight { float4 positionRadius; float4 colorFalloff; };
StructuredBuffer<PointLight> pointLights : register(t6);
struct SpotLight {
    float4 positionRadius; float4 colorFalloff;
    row_major float4x4 projection; float4 normalAmbiance; float4 projectorParameters;
    float4 projectorOrigin;
};
StructuredBuffer<SpotLight> spotLights : register(t7);
Texture2D<float4> projectionMap : register(t8);
Texture2D<float> spotShadowMap : register(t9);
SamplerState projectionSampler : register(s0);
Texture2D<float4> emissiveMap : register(t10);
Texture2D<float4> pbrBrdf : register(t11);
TextureCube<float4> pbrRadiance : register(t12);
TextureCube<float4> pbrIrradiance : register(t13);
Texture2D<float4> legacyLightFunc : register(t14);
SamplerState legacyLightSampler : register(s3);
SamplerState pbrSampler : register(s1);
SamplerState brdfSampler : register(s2);
cbuffer PbrConstants : register(b1) {
    float4 pbrEnvironment0; float4 pbrEnvironment1; float4 pbrEnvironment2; float4 pbrConfig;
    float4 pbrDefaultProbe;
    float4 pbrSpatialConfig;
    float4 pbrSpatialEnvironment0; float4 pbrSpatialEnvironment1; float4 pbrSpatialEnvironment2;
};
struct VSOut { float4 position : SV_Position; };
VSOut vs(uint id : SV_VertexID) {
    VSOut output;
    float2 position=float2((id<<1)&2,id&2);
    output.position=float4(position*float2(2,-2)+float2(-1,1),0,1);
    return output;
}
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow(max(0,(value+0.055)/1.055),2.4),step(0.04045,value));
}
float3 linearToSrgb(float3 value) {
    return lerp(value*12.92,1.055*pow(max(0,value),1.0/2.4)-0.055,step(0.0031308,value));
}
float3 decodeNormal(float4 encoded) {
    float2 fenc=encoded.xy*4-2;
    float f=dot(fenc,fenc);
    float g=sqrt(max(0,1-f/4));
    return float3(fenc*g,1-f/2);
}
float legacyDistanceAttenuation(float distance,float falloff) {
    float d=saturate(distance);
    float window=saturate(1-d*d*d*d); window*=window;
    float base=1-saturate((d+falloff)/(1+falloff)); base*=base;
    return base*window*2;
}
)" )+terrainSpotProjectorShader()+
    "TextureCubeArray<float4> pbrProbeRadiance:register(t"+
        std::to_string(16+TerrainSpotLightSnapshot::maxProjectors)+");\n"+
    "TextureCubeArray<float4> alphaProbeIrradiance:register(t"+
        std::to_string(17+TerrainSpotLightSnapshot::maxProjectors)+");\n"+
    "ByteAddressBuffer alphaProbeVolume:register(t"+
        std::to_string(18+TerrainSpotLightSnapshot::maxProjectors)+");\n"+
    "TextureCube<float4> pbrSpatialDefaultRadiance:register(t"+
        std::to_string(19+TerrainSpotLightSnapshot::maxProjectors)+");\n"+
    ssrShaderFunctions(20+TerrainSpotLightSnapshot::maxProjectors,
        21+TerrainSpotLightSnapshot::maxProjectors,3+TerrainSpotLightSnapshot::maxProjectors)+
    terrainPbrSpatialProbeFunctions()+class2CpuSkyShaderFunctions()+terrainPbrSpatialLightingFunctions()+legacyMaterialLightingFunctions()+
    legacyMaterialClass2LightingFunctions()+
    legacyMaterialSsrLightingFunctions()+nativeLegacySpatialProbeFunctions()+
    legacyMaterialSpatialLightingFunctions()+R"(
float4 ps(float4 position : SV_Position) : SV_Target {
    int2 pixel=int2(position.xy);
    float depth=depthMap.Load(int3(pixel,0));
    if(depth>=1) return 0;
    float4 diffuse=diffuseMap.Load(int3(pixel,0));
    float4 encodedNormal=normalMap.Load(int3(pixel,0));
    float3 normal=decodeNormal(encodedNormal);
    float direct=saturate(dot(normal,lightDirection.xyz));
    float sunShadow=shadowConfig.x>0.5?sunShadowMap.Load(int3(pixel,0)):1;
    direct=min(direct,max(saturate(sunShadow),saturate(diffuse.a)));
    float opposite=saturate(abs(dot(normal,lightDirection.xyz)));
    float ambientLighting=1-0.25*opposite*opposite;
    float aboveHorizon=1/max(1e-6,lightNorm.y);
    float3 attenuation=(blueDensity.xyz+atmosphere.x*0.25)*(atmosphere.y*atmosphere.z);
    float3 sunlit=sunlight.xyz*exp(-attenuation*aboveHorizon);
    float3 cloudAmbient=ambient.xyz+(1-ambient.xyz)*blueDensity.w*0.5;
    float3 irradiance=pow(max(0,cloudAmbient),0.9)*0.57*ambientLighting;
    if(sunlight.w<0.5) {
        sunlit=srgbToLinear(sunlit);
        irradiance=srgbToLinear(irradiance);
    }
    sunlit*=lightNorm.w; irradiance*=ambient.w;
    if(atmosphere.w>0.5) {
        float2 absorptionNdc=float2(2*position.x/localLightConfig.z-1,
            1-2*position.y/localLightConfig.w);
        float4 absorptionEye=mul(float4(absorptionNdc,depth,1),inverseProjection);
        float signedDistance=dot(absorptionEye.xyz/absorptionEye.w,waterPlane.xyz)+waterPlane.w;
        sunlit*=exp(-2*float3(.28,.08,.035)*max(0,-signedDistance));
    }
    float ambientOcclusion=shadowConfig.y>0.5?
        saturate(ambientOcclusionMap.Load(int3(pixel,0))):1;
    if(encodedNormal.w>.5 && encodedNormal.w<.83) {
        float2 ndc=float2(2*position.x/localLightConfig.z-1,1-2*position.y/localLightConfig.w);
        float4 eye=mul(float4(ndc,depth,1),inverseProjection);
        float3 eyePosition=eye.xyz/eye.w;
        if(sunlight.w>.5) sunlit*=1.35;
        return float4(nativePbrLight(pixel,diffuse.rgb,specularMap.Load(int3(pixel,0)).rgb,
            emissiveMap.Load(int3(pixel,0)).rgb,normal,eyePosition,sunlit,irradiance,
            max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion),pbrConfig.z>2.5?0:1);
    }
    float3 legacyAmbient=irradiance,legacySun=sunlit;
    if(sunlight.w<.5) legacyAmbient=dot(legacyAmbient,float3(.2126,.7152,.0722)).xxx;
    float3 capped=min(irradiance*shadowConfig.z,shadowConfig.w.xxx);
    float diagonal=(ssaoConfig.x+2*ssaoConfig.y)/3;
    float offDiagonal=(ssaoConfig.x-ssaoConfig.y)/3;
    float3 occluded=diagonal*capped+offDiagonal*(capped.yzx+capped.zxy);
    irradiance=lerp(occluded,irradiance,ambientOcclusion);
    if(sunlight.w>0.5) {
        sunlit*=1.35;
        direct=pow(direct,1.2);
        irradiance=srgbToLinear(irradiance*0.9+linearToSrgb(direct.xxx)*sunlit*0.7);
    } else irradiance+=direct*sunlit;
    float classicScale=sunlight.w>0.5?1.1:1;
    float3 color=max(0,srgbToLinear(diffuse.rgb)*irradiance*
        classicScale*lightDirection.w);
    // Kind one is the existing legacy MATERIAL layer. Kind two admits only
    // observed shiny SIMPLE pixels; its zero-alpha pixels keep the frozen base.
    // Kind three explicitly opts ordinary SIMPLE/mask into the same accepted
    // legacy ambient terminal, including pixels without gloss/environment.
    bool legacySurface=pbrConfig.w>.5 || pbrConfig.z>2.5;
    [branch] if(pbrConfig.w>1.5 && pbrConfig.w<2.5 && pbrConfig.z<2.5)
        legacySurface=specularMap.Load(int3(pixel,0)).a>0 || encodedNormal.z>0;
    if(legacySurface) {
        float2 ndc=float2(2*position.x/localLightConfig.z-1,1-2*position.y/localLightConfig.w);
        float4 eye=mul(float4(ndc,depth,1),inverseProjection);
        [branch] if(pbrConfig.z>2.5)
            color=nativeLegacyMaterialClass2Light(diffuse,specularMap.Load(int3(pixel,0)),encodedNormal.z,
                normal,eye.xyz/eye.w,legacySun*(sunlight.w>.5?1.35:1),legacyAmbient,
                max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion);
        else if(pbrSpatialConfig.x>.5)
            color=nativeLegacyMaterialSpatialLight(float2(position.x/localLightConfig.z,
                1-position.y/localLightConfig.w),diffuse,specularMap.Load(int3(pixel,0)),encodedNormal.z,
                normal,eye.xyz/eye.w,legacySun*(sunlight.w>.5?1.35:1),legacyAmbient,
                max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion);
        else if(ssrConfig.x>.5)
            color=nativeLegacyMaterialSsrLight(float2(position.x/localLightConfig.z,
                1-position.y/localLightConfig.w),diffuse,specularMap.Load(int3(pixel,0)),encodedNormal.z,
                normal,eye.xyz/eye.w,legacySun*(sunlight.w>.5?1.35:1),legacyAmbient,
                max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion);
        else
            color=nativeLegacyMaterialLight(diffuse,specularMap.Load(int3(pixel,0)),encodedNormal.z,
                normal,eye.xyz/eye.w,legacySun*(sunlight.w>.5?1.35:1),legacyAmbient,
                max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion);
    }
    if(localLightConfig.x>0.5 || localLightConfig.y>0.5) {
        float2 ndc=float2(2*position.x/localLightConfig.z-1,
            1-2*position.y/localLightConfig.w);
        float4 eye=mul(float4(ndc,depth,1),inverseProjection);
        float3 eyePosition=eye.xyz/eye.w;
        uint lightCount=(uint)localLightConfig.x;
        [loop] for(uint index=0;index<lightCount;++index) {
            PointLight currentLight=pointLights[index];
            float3 lightVector=currentLight.positionRadius.xyz-eyePosition;
            float distance=length(lightVector);
            if(distance>1e-8 && distance<=currentLight.positionRadius.w) {
                float3 direction=lightVector/distance;
                float nl=legacySurface?clamp(dot(normal,direction),.000001,1):max(0,dot(normal,direction));
                float attenuation=legacyDistanceAttenuation(
                    distance/currentLight.positionRadius.w,currentLight.colorFalloff.w);
                float localScale=sunlight.w>0.5?0.9:1;
                color+=currentLight.colorFalloff.rgb*nl*attenuation*srgbToLinear(diffuse.rgb)*
                    localScale*lightDirection.w;
                if(legacySurface) {
                    float4 spec=specularMap.Load(int3(pixel,0));
                    if(spec.a>0) {
                        float3 v=dot(eyePosition,eyePosition)>1e-20?-normalize(eyePosition):float3(0,0,1);
                        color+=currentLight.colorFalloff.rgb*attenuation*srgbToLinear(spec.rgb)*
                            legacySpecularTerm(normal,v,direction,spec.a)*localScale*lightDirection.w;
                    }
                }
            }
        }
        uint spotCount=(uint)localLightConfig.y;
        [loop] for(uint spotIndex=0;spotIndex<spotCount;++spotIndex) {
            SpotLight currentSpot=spotLights[spotIndex];
            float3 lightVector=currentSpot.positionRadius.xyz-eyePosition;
            float distance=length(lightVector);
            if(distance>1e-8 && distance<currentSpot.positionRadius.w) {
                float4 projected=mul(float4(eyePosition,1),currentSpot.projection);
                if(abs(projected.w)>1e-8) {
                    projected.xyz/=projected.w;
                    if(projected.z>0 && all(projected.xy>0) && all(projected.xy<1)) {
                        float3 direction=lightVector/distance;
                        float nl=max(0,dot(normal,direction));
                        float attenuation=legacyDistanceAttenuation(
                            distance/currentSpot.positionRadius.w,currentSpot.colorFalloff.w);
                        float lit=nl*attenuation;
                        float2 radialDelta=projected.xy-0.5;
                        float radial=saturate((0.25-dot(radialDelta,radialDelta))/0.25);
                        float ambientAmount=nl>0?(nl*0.5+0.5)*currentSpot.normalAmbiance.w:0;
                        ambientAmount+=currentSpot.normalAmbiance.w+
                            (nl*nl*0.5+0.5)*currentSpot.normalAmbiance.w;
                        ambientAmount=min(ambientAmount*attenuation,max(0,1-lit));
                        float backFacing=max(0,dot(-direction,normal));
                        float3 albedo=srgbToLinear(diffuse.rgb);
                        float lightDistance=-dot(lightVector,currentSpot.normalAmbiance.xyz);
                        float lod=saturate((lightDistance-currentSpot.projectorParameters.x)/
                            currentSpot.projectorParameters.y)*currentSpot.projectorParameters.z;
                        float4 projector=sampleSpotProjector(spotIndex,projected.xy,lod);
                        projector.rgb=srgbToLinear(projector.rgb);
                        float2 edgeDistance=0.5-abs(projected.xy-0.5);
                        float detail=currentSpot.projectorParameters.z>0.000001?
                            min(lod/(currentSpot.projectorParameters.z*0.5),1):0;
                        float edge=0.25*detail;
                        projector*=edge>0.000001?saturate(min(edgeDistance.x,edgeDistance.y)/edge):1;
                        float3 projectedColor=currentSpot.colorFalloff.rgb*projector.rgb*
                            projector.a*lit*albedo;
                        float projectorShadow=spotProjectorVisibility(spotIndex,pixel,
                            currentSpot.projectorParameters.w);
                        projectedColor*=projectorShadow;
                        float4 ambientProjector=sampleSpotProjector(spotIndex,
                            projected.xy,currentSpot.projectorParameters.z);
                        ambientProjector.rgb=srgbToLinear(ambientProjector.rgb);
                        ambientProjector*=radial;
                        projectedColor+=albedo*ambientAmount*currentSpot.colorFalloff.rgb*
                            ambientProjector.rgb*ambientProjector.a*backFacing;
                        float localScale=sunlight.w>0.5?0.9:1;
                        color+=projectedColor*localScale*lightDirection.w;
                    }
                }
            }
        }
    }
    return float4(color,pbrConfig.z>2.5?0:1);
}
)";
}

// Probe source captures use the unchanged softenLightF cube terminal. Keep
// the established main-view shader byte-for-byte unchanged: this opt-in copy
// applies calcAtmosphericVarsLinear's modern grayscale before BOTH material
// branches, and clampHDRRange before their first half-float storage. In classic
// mode the original colored atmospheric fallback remains colored.
inline std::string terrainLightingSourceCubeShader()
{
    auto source=terrainLightingDiagnosticShader();
    const auto replace=[&](const std::string& before,const std::string& after)
    {
        const auto at=source.find(before);
        if(at==std::string::npos || source.find(before,at+before.size())!=std::string::npos)
            throw std::logic_error("terrain source cube shader anchor changed");
        source.replace(at,before.size(),after);
    };
    replace("float4 ps(float4 position : SV_Position) : SV_Target {",R"(
float3 nativeSourceClampHDR(float3 value) {
    // Original deferredUtil clampHDRRange: replace infinity first, NaN next.
    value=float3(isinf(value.x)?1:value.x,isinf(value.y)?1:value.y,isinf(value.z)?1:value.z);
    value=float3(isnan(value.x)?0:value.x,isnan(value.y)?0:value.y,isnan(value.z)?0:value.z);
    return clamp(value,0,11.2);
}
float4 ps(float4 position : SV_Position) : SV_Target {)");
    replace("        irradiance=srgbToLinear(irradiance);",
        "        irradiance=srgbToLinear(irradiance);\n"
        "        irradiance=dot(irradiance,float3(.2126,.7152,.0722)).xxx;");
    replace("    if(sunlight.w<.5) legacyAmbient=dot(legacyAmbient,float3(.2126,.7152,.0722)).xxx;",
        "    // Source atmospheric irradiance was converted once before either terminal.");
    // softenLightF's final_scale is outside pbrBaseLight. The established
    // legacy helper already embeds it; only the PBR early terminal needs it.
    replace("        return float4(nativePbrLight(pixel,diffuse.rgb,specularMap.Load(int3(pixel,0)).rgb,\n"
        "            emissiveMap.Load(int3(pixel,0)).rgb,normal,eyePosition,sunlit,irradiance,\n"
        "            max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion),pbrConfig.z>2.5?0:1);",
        "        return float4(nativeSourceClampHDR(nativePbrLight(pixel,diffuse.rgb,specularMap.Load(int3(pixel,0)).rgb,\n"
        "            emissiveMap.Load(int3(pixel,0)).rgb,normal,eyePosition,sunlit,irradiance,\n"
        "            max(saturate(sunShadow),saturate(diffuse.a)),ambientOcclusion)*(sunlight.w>.5?1.1:1)),pbrConfig.z>2.5?0:1);");
    replace("    return float4(color,pbrConfig.z>2.5?0:1);",
        "    return float4(nativeSourceClampHDR(color),pbrConfig.z>2.5?0:1);");
    return source;
}

// Immutable, one-record private terrain lighting output.  The source remains
// shader-readable and the RGBA16F output ends in COPY_SOURCE for bounded
// diagnostics.  No resolve, sky composition, DLSS, presentation or GL
// replacement authority is implied.
class TerrainLightingDiagnosticFrame
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3D12Resource> mColor;
    Com<ID3D12Resource> mSunShadow;
    Com<ID3D12Resource> mSunShadowUpload;
    Com<ID3D12Resource> mAmbientOcclusion;
    Com<ID3D12Resource> mAmbientOcclusionUpload;
    Com<ID3D12Resource> mPointLights;
    Com<ID3D12Resource> mSpotLights;
    std::array<SkyTextureUpload,TerrainSpotLightSnapshot::maxProjectors> mSpotProjectors;
    std::shared_ptr<const TerrainSpotProjectorResources> mSharedProjectors;
    std::size_t mProjectorAssetCount=0,mProjectorMipCopies=0;
    std::uint64_t mProjectorUploadBytes=0,mProjectorDefaultBytes=0;
    Com<ID3D12Resource> mSpotBindings;
    std::array<Com<ID3D12Resource>,2> mSpotShadows;
    std::array<Com<ID3D12Resource>,2> mSpotShadowUploads;
    SkyTextureUpload mPbrBrdf,mLegacyLightFunc;
    ReflectionProbeCubeInput mPbrRadiance,mPbrIrradiance;
    std::unique_ptr<PbrProbeResources> mSpatialProbes;
    std::shared_ptr<const NativeSpatialProbeBinding> mNativeSpatialProbes;
    std::uint32_t mSpatialProbeLevel=0;
    std::size_t mSpatialProbeInfluenceCount=0,mSpatialIrradianceCubeCount=0,mSpatialLocalRadianceCubeCount=0;
    Com<ID3D12Resource> mPbrConstants,mSsrConstants;
    std::shared_ptr<const SsrSceneHistory> mSsrHistory;
    Com<ID3D12DescriptorHeap> mSrv;
    Com<ID3D12DescriptorHeap> mRtv;
    Frame mFrame;
    Extent mExtent;
    std::uint32_t mCoverage=0;
    bool mRecorded=false,mSimpleLegacyShiny=false,mSimpleLegacyDiffuse=false;
    std::array<Com<IUnknown>,46> mNativeAmbientOcclusionOwners{};
    std::vector<Com<IUnknown>> mNativeProjectorShadowOwners;

    // Every material layer uses the same complete generated source. Cache
    // only an immutable successful VS/PS DXBC pair; no device, PSO, root,
    // descriptor, resource, packet or recording state enters this cache.
    // Exact source/stage/flags keys prevent a stale specialization from being
    // reused. Failed compilation leaves the previous successful entry intact
    // and is retried on the next request, with its original diagnostic blob.
    static HRESULT shaderBytecode(const std::string& source,Com<ID3DBlob>& vertex,
        Com<ID3DBlob>& pixel,Com<ID3DBlob>& diagnostic)
    {
        constexpr UINT flags1=D3DCOMPILE_ENABLE_STRICTNESS,flags2=0;
        struct Cache
        {
            std::mutex gateMutex;
            std::string keySource;
            std::array<std::string,5> keyStages;
            UINT compileFlags1=0,compileFlags2=0;
            Com<ID3DBlob> compiledVertex,compiledPixel,compileDiagnostic;
        };
        static Cache cache;
        vertex.Reset(); pixel.Reset(); diagnostic.Reset();
        try
        {
            const std::array<std::string,5> stages{{"native-terrain-lighting","vs","vs_5_0","ps","ps_5_0"}};
            std::lock_guard<std::mutex> lock(cache.gateMutex);
            if(cache.compiledVertex && cache.compiledPixel && cache.keySource==source && cache.keyStages==stages &&
               cache.compileFlags1==flags1 && cache.compileFlags2==flags2)
            {
                vertex=cache.compiledVertex; pixel=cache.compiledPixel; diagnostic=cache.compileDiagnostic;
                return S_OK;
            }
            // Own all fallible cache-key allocations before publishing either
            // shader. A failed PS compile never exposes its successful VS.
            std::string ownedSource=source;
            auto ownedStages=stages;
            Com<ID3DBlob> candidateVertex,candidatePixel,candidateDiagnostic;
            HRESULT hr=D3DCompile(source.data(),source.size(),stages[0].c_str(),nullptr,nullptr,
                stages[1].c_str(),stages[2].c_str(),flags1,flags2,&candidateVertex,&candidateDiagnostic);
            if(FAILED(hr)) { diagnostic=std::move(candidateDiagnostic); return hr; }
            candidateDiagnostic.Reset();
            hr=D3DCompile(source.data(),source.size(),stages[0].c_str(),nullptr,nullptr,
                stages[3].c_str(),stages[4].c_str(),flags1,flags2,&candidatePixel,&candidateDiagnostic);
            if(FAILED(hr)) { diagnostic=std::move(candidateDiagnostic); return hr; }
            if(!candidateVertex || !candidatePixel) return E_FAIL;
            cache.keySource.swap(ownedSource); cache.keyStages.swap(ownedStages);
            cache.compileFlags1=flags1; cache.compileFlags2=flags2;
            cache.compiledVertex=std::move(candidateVertex); cache.compiledPixel=std::move(candidatePixel);
            cache.compileDiagnostic=std::move(candidateDiagnostic);
            vertex=cache.compiledVertex; pixel=cache.compiledPixel; diagnostic=cache.compileDiagnostic;
            return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
    }

    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
        D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier={};
        barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
        list->ResourceBarrier(1,&barrier);
    }
public:
    HRESULT record(ID3D12Device* device,ID3D12GraphicsCommandList* list,
        const TerrainDeferredSceneFrame& input,const TerrainLightingParameters& parameters,
        std::string* diagnostics=nullptr,const TerrainSunShadowSnapshot* sunShadow=nullptr,
        const TerrainAmbientOcclusionSnapshot* ambientOcclusion=nullptr,
        const TerrainPointLightSnapshot* pointLights=nullptr,
        const TerrainSpotLightSnapshot* spotLights=nullptr,
        const TerrainSpotShadowSnapshot* spotShadow=nullptr,
        const TerrainPbrLightingSnapshot* pbr=nullptr,bool legacyMaterial=false,
        const DirectionalShadowVisibilityFrame* nativeSunShadow=nullptr,
        const WaterAbsorptionSnapshot* waterAbsorption=nullptr,
        const AmbientOcclusionFrame* nativeAmbientOcclusion=nullptr,
        const ProjectorShadowVisibilityFrame* nativeSpotShadow=nullptr,
        const TerrainSpotShadowInputs* batchSpotShadows=nullptr,
        std::shared_ptr<const TerrainSpotProjectorResources> sharedProjectors={},
        const PbrProbeSnapshot* spatialProbes=nullptr,const SsrInput* ssr=nullptr,
        bool simpleLegacyShiny=false,bool simpleLegacyDiffuse=false,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,bool sourceCube=false,
        std::shared_ptr<const NativeSpatialProbeBinding> nativeSpatial={},bool sourceOpaqueScene=false)
    {
        if(diagnostics) diagnostics->clear();
        if(mRecorded || mColor) return E_UNEXPECTED;
        if(sourceCube && !nativeDefaults && !nativeSpatial)
        {
            if(diagnostics) *diagnostics="terrain-source-cube-native-probe-required";
            return E_INVALIDARG;
        }
        // A local source scene may contain PBR and SIMPLE opaque/mask pixels
        // in the same native G-buffer. This explicit source-only policy owns
        // the analytic legacy lookup and retains the native spatial provider;
        // ordinary material receiver flags keep their existing admission.
        if(sourceOpaqueScene && (!sourceCube || !nativeSpatial || !pbr ||
            !pbr->hasLegacyLightFunc() || legacyMaterial || simpleLegacyShiny || simpleLegacyDiffuse ||
            !(input.coverage()&Coverage::Opaque) ||
            (input.coverage()&~(Coverage::Opaque|Coverage::Alpha|Coverage::Pbr))))
        {
            if(diagnostics) *diagnostics="terrain-source-opaque-scene-policy";
            return E_INVALIDARG;
        }
        mSimpleLegacyDiffuse=false;
        // Retain native leases before recording anything. CPU banks and spatial
        // overrides remain separate providers; old callers keep their exact
        // upload path. Artifacts may originate in an earlier frame/generation.
        ReflectionProbeGpuSourceInputs nativeInputs;
        ReflectionProbeSourceInputs nativeMetadata;
        const ReflectionProbeSourceInputs* nativeMetadataPointer=nullptr;
        const bool hasNativeDefaults=nativeDefaults || nativeSpatial;
        if(nativeSpatial)
        {
            // The bank owns the exact camera-space selector and its native
            // image leases. Copies must already precede this receiver on the
            // same caller list; a receiver never replays bank construction.
            if(!pbr || !pbr->probesEnabled || spatialProbes ||
                (sourceCube?!nativeSpatial->sourceFeedback():!nativeSpatial->ordinary()) ||
                !nativeSpatial->validFor(device,list,input.frame().number))
            {
                if(diagnostics) *diagnostics="opaque-native-spatial-probe-scope";
                return E_INVALIDARG;
            }
            nativeInputs=nativeSpatial->defaultInputs();
            if(nativeDefaults && !nativeDefaults->matches(nativeInputs.metadata()))
            {
                if(diagnostics) *diagnostics="opaque-native-spatial-default-mismatch";
                return E_INVALIDARG;
            }
            const auto& volume=nativeSpatial->snapshot();
            const auto& defaultInfluence=volume.volume().influences()[0];
            if(pbr->environmentTransform!=volume.environmentTransform() ||
                pbr->maxProbeLod!=nativeSpatial->maxProbeLod() ||
                pbr->radianceScale!=defaultInfluence.parameters[1] ||
                pbr->irradianceScale!=defaultInfluence.parameters[0] ||
                pbr->defaultProbeRadius!=defaultInfluence.sphere[3] ||
                !std::equal(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),
                    defaultInfluence.sphere.begin()))
            {
                if(diagnostics) *diagnostics="opaque-native-spatial-lighting-metadata";
                return E_INVALIDARG;
            }
        }
        if(hasNativeDefaults)
        {
            if(nativeDefaults) nativeInputs=*nativeDefaults;
            if(!pbr || spatialProbes || !nativeInputs.matchesDevice(device))
            {
                if(diagnostics) *diagnostics="opaque-native-default-probe-policy-device";
                return E_INVALIDARG;
            }
            nativeMetadata=nativeInputs.metadata(); nativeMetadataPointer=&nativeMetadata;
        }
        // Explicit opaque SIMPLE opt-in. Its producer already owns observed
        // vertex-alpha gloss/specular/environment; other pool modes stay out.
        // Class2 has an explicit owned sky provider; None stays outside this gate.
        if(simpleLegacyShiny && (legacyMaterial || simpleLegacyDiffuse || input.coverage()!=Opaque ||
            !pbr || !pbr->validFor(input.frame().number,nativeMetadataPointer,sourceCube) || !pbr->hasEnvironment() ||
            !pbr->hasLegacyLightFunc()))
        {
            if(diagnostics) *diagnostics="opaque-simple-legacy-shiny-policy";
            return E_INVALIDARG;
        }
        // Ordinary SIMPLE and its mask producer declare these exact typed
        // coverages. PBR/terrain/combined families stay
        // outside this explicit receiver policy. No shader helper is replaced.
        if(simpleLegacyDiffuse && (legacyMaterial || simpleLegacyShiny ||
            (input.coverage()!=Opaque && input.coverage()!=(Opaque|Alpha)) ||
            !pbr || !pbr->validFor(input.frame().number,nativeMetadataPointer,sourceCube) || !pbr->hasEnvironment() ||
            !pbr->hasLegacyLightFunc()))
        {
            if(diagnostics) *diagnostics="opaque-simple-legacy-diffuse-policy";
            return E_INVALIDARG;
        }
        const bool usesLegacyLighting=sourceOpaqueScene || legacyMaterial || simpleLegacyShiny || simpleLegacyDiffuse ||
            (pbr && pbr->class2CpuSky);
        if(ssr)
        {
            if(!pbr || !pbr->probesEnabled || (legacyMaterial && !pbr->hasLegacyLightFunc()))
            {
                if(diagnostics) *diagnostics="opaque-material-ssr-policy";
                return E_INVALIDARG;
            }
            if(!ssr->validFor(input.frame().number,input.extent()) ||
               ssr->parameters.inverseProjection!=pbr->inverseProjection)
            {
                if(diagnostics) *diagnostics="opaque-pbr-ssr-history-frame-projection";
                return E_INVALIDARG;
            }
            if(!ssr->history->matchesDevice(device))
            {
                if(diagnostics) *diagnostics="opaque-pbr-ssr-history-device";
                return E_INVALIDARG;
            }
        }
        if(spatialProbes)
        {
            if(!pbr || !pbr->probesEnabled || (legacyMaterial && !pbr->hasLegacyLightFunc()))
            {
                if(diagnostics) *diagnostics=legacyMaterial?"opaque-legacy-spatial-probe-policy":
                    "opaque-pbr-spatial-probe-policy";
                return E_INVALIDARG;
            }
            if(!spatialProbes->validFor(input.frame().number))
            {
                if(diagnostics) *diagnostics="opaque-pbr-spatial-probe-packet-frame";
                return E_INVALIDARG;
            }
        }
        if(sharedProjectors)
        {
            // The bank admits exact immutable content before this layer records
            // work. Its canonical snapshot makes this normal path an O(1) match.
            if(!spotLights || !input.valid() || !sharedProjectors->matchesDevice(device) ||
               sharedProjectors->frame().number!=input.frame().number ||
               !sharedProjectors->matchesPacket(*spotLights)) return E_INVALIDARG;
            const HRESULT ready=sharedProjectors->ready();
            if(ready!=S_OK) return ready;
        }
        std::array<const TerrainSpotShadowSnapshot*,2> spotCpu{};
        std::array<const ProjectorShadowVisibilityFrame*,2> spotNative{};
        if(batchSpotShadows)
        {
            if(!spotLights || !spotLights->batched() || spotShadow || nativeSpotShadow) return E_INVALIDARG;
            spotCpu=batchSpotShadows->cpu; spotNative=batchSpotShadows->native;
        }
        else if(spotShadow || nativeSpotShadow)
        {
            if(!spotLights || spotLights->batched() || spotLights->shadowChannel<2 ||
               spotLights->shadowChannel>3) return E_INVALIDARG;
            const auto slot=static_cast<unsigned>(spotLights->shadowChannel-2);
            spotCpu[slot]=spotShadow; spotNative[slot]=nativeSpotShadow;
        }
        if(spotLights && spotLights->batched() && spotLights->hasShadows() && !batchSpotShadows)
            return E_INVALIDARG;
        for(unsigned slot=0;slot<2;++slot)
        {
            if((spotCpu[slot] && spotNative[slot]) ||
               ((spotLights && spotLights->usesShadowSlot(slot))!=
                    (spotCpu[slot]!=nullptr || spotNative[slot]!=nullptr)) ||
               (spotCpu[slot] && !spotCpu[slot]->validFor(input.extent())) ||
               (spotNative[slot] && (!spotLights ||
                    !spotNative[slot]->validFor(input.frame().number,input.extent()) ||
                    !spotNative[slot]->matchesDevice(device) || spotNative[slot]->slot()!=slot ||
                    !waterAbsorptionProjectionMatches(spotNative[slot]->parameters().inverseProjection,
                        spotLights->inverseProjection)))) return E_INVALIDARG;
        }
        if(!device || !list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
           !input.valid() || !parameters.valid() ||
           (nativeSunShadow && (sunShadow ||
                !nativeSunShadow->validFor(input.frame().number,input.extent()) ||
                !nativeSunShadow->matchesDevice(device))) ||
           (sunShadow && !sunShadow->validFor(input.extent())) ||
           (ambientOcclusion && !ambientOcclusion->validFor(input.extent())) ||
           (nativeAmbientOcclusion && (ambientOcclusion ||
                !nativeAmbientOcclusion->validFor(input.frame().number,input.extent()) ||
                !nativeAmbientOcclusion->matchesDevice(device))) ||
           (pointLights && !pointLights->valid()) ||
           (spotLights && !sharedProjectors && !spotLights->valid()) ||
           (pbr && !pbr->validFor(input.frame().number,nativeMetadataPointer,sourceCube)) ||
           (usesLegacyLighting && (!pbr || !pbr->hasLegacyLightFunc())) ||
           (waterAbsorption && (!waterAbsorption->valid() ||
                waterAbsorption->frame!=input.frame().number ||
                waterAbsorption->extent.width!=input.extent().width ||
                waterAbsorption->extent.height!=input.extent().height ||
                (pbr && !waterAbsorptionProjectionMatches(
                    waterAbsorption->inverseProjection,pbr->inverseProjection)) ||
                (pointLights && !waterAbsorptionProjectionMatches(
                    waterAbsorption->inverseProjection,pointLights->inverseProjection)) ||
                (spotLights && !waterAbsorptionProjectionMatches(
                    waterAbsorption->inverseProjection,spotLights->inverseProjection)))))
            return E_INVALIDARG;
        if((pointLights && spotLights &&
            pointLights->inverseProjection!=spotLights->inverseProjection) ||
           (pbr && pointLights && pbr->inverseProjection!=pointLights->inverseProjection) ||
           (pbr && spotLights && pbr->inverseProjection!=spotLights->inverseProjection)) return E_INVALIDARG;
        if(nativeAmbientOcclusion && nativeAmbientOcclusion->parameters().enabled)
        {
            const auto& inverse=nativeAmbientOcclusion->parameters().inverseProjection;
            if((pbr && !waterAbsorptionProjectionMatches(inverse,pbr->inverseProjection)) ||
               (pointLights && !waterAbsorptionProjectionMatches(inverse,pointLights->inverseProjection)) ||
               (spotLights && !waterAbsorptionProjectionMatches(inverse,spotLights->inverseProjection)) ||
               (waterAbsorption && !waterAbsorptionProjectionMatches(inverse,waterAbsorption->inverseProjection)))
                return E_INVALIDARG;
        }
        // Retain pending producer commands before this list records any work.
        // Publishing the owners after DrawInstanced must not allocate or throw.
        std::array<Com<IUnknown>,46> nativeAmbientOcclusionOwners{};
        if(nativeAmbientOcclusion) nativeAmbientOcclusionOwners=nativeAmbientOcclusion->retainDependencies();
        std::vector<Com<IUnknown>> nativeProjectorOwners;
        try
        {
            for(const auto* producer:spotNative) if(producer)
            {
                auto owners=producer->retainDependencies();
                nativeProjectorOwners.insert(nativeProjectorOwners.end(),owners.begin(),owners.end());
            }
        }
        catch(...) { return E_OUTOFMEMORY; }
        Com<IUnknown> identity;
        HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&identity));
        if(FAILED(hr)) return hr;
        Com<ID3D12Device> listDevice; Com<IUnknown> listIdentity;
        hr=list->GetDevice(IID_PPV_ARGS(&listDevice)); if(FAILED(hr)) return hr;
        hr=listDevice.As(&listIdentity);
        if(FAILED(hr) || listIdentity.Get()!=identity.Get()) return E_INVALIDARG;
        for(unsigned index=0;index<(input.emissive()?5u:4u);++index)
        {
            if(hasNativeDefaults && nativeInputs.aliases(input.resource(index))) return E_INVALIDARG;
            if(nativeSpatial && nativeSpatial->aliases(input.resource(index))) return E_INVALIDARG;
            if(ssr && (ssr->history->color()==input.resource(index) ||
                ssr->history->depth()==input.resource(index))) return E_INVALIDARG;
            if(nativeSunShadow && nativeSunShadow->resource()==input.resource(index)) return E_INVALIDARG;
            if(nativeAmbientOcclusion && nativeAmbientOcclusion->resource()==input.resource(index)) return E_INVALIDARG;
            for(const auto* producer:spotNative)
                if(producer && producer->resource()==input.resource(index)) return E_INVALIDARG;
            Com<ID3D12Device> sourceDevice; Com<IUnknown> sourceIdentity;
            hr=input.resource(index)->GetDevice(IID_PPV_ARGS(&sourceDevice));
            if(FAILED(hr)) return hr;
            hr=sourceDevice.As(&sourceIdentity);
            if(FAILED(hr) || sourceIdentity.Get()!=identity.Get()) return E_INVALIDARG;
        }
        std::array<SkyTextureUpload,TerrainSpotLightSnapshot::maxProjectors> projectorUploads;
        std::size_t projectorMipCopies=0;
        std::uint64_t projectorUploadBytes=0,projectorDefaultBytes=0;
        if(spotLights && !sharedProjectors)
            for(std::size_t asset=0;asset<spotLights->projectorCount();++asset)
            {
                auto& upload=projectorUploads[asset];
                hr=upload.create(device,spotLights->projectorAt(asset));
                if(FAILED(hr)) return hr;
                const auto desc=upload.texture->GetDesc();
                const auto allocation=device->GetResourceAllocationInfo(0,1,&desc);
                if(allocation.SizeInBytes==std::numeric_limits<UINT64>::max()) return E_FAIL;
                projectorMipCopies+=upload.footprints.size();
                projectorUploadBytes+=upload.staging->GetDesc().Width;
                projectorDefaultBytes+=allocation.SizeInBytes;
            }
        const auto projectorSamplerAt=[&](std::size_t asset)->const D3D12_SAMPLER_DESC&
        { return sharedProjectors?*sharedProjectors->samplerAt(asset):projectorUploads[asset].sampler; };
        const auto projectorResourceAt=[&](std::size_t asset)->ID3D12Resource*
        { return sharedProjectors?sharedProjectors->resourceAt(asset):projectorUploads[asset].texture.Get(); };
        const auto projectorSrvAt=[&](std::size_t asset)->const D3D12_SHADER_RESOURCE_VIEW_DESC*
        { return sharedProjectors?sharedProjectors->srvAt(asset):&projectorUploads[asset].srv; };
        Com<ID3D12Resource> bindingBuffer;
        D3D12_SHADER_RESOURCE_VIEW_DESC bindingView={};
        bindingView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        bindingView.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        bindingView.Format=DXGI_FORMAT_UNKNOWN;
        bindingView.Buffer.NumElements=spotLights?static_cast<UINT>(spotLights->lights.size()):1;
        bindingView.Buffer.StructureByteStride=sizeof(TerrainSpotLightBinding);
        if(spotLights)
        {
            D3D12_HEAP_PROPERTIES uploadProperties={}; uploadProperties.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            buffer.Width=spotLights->lights.size()*sizeof(TerrainSpotLightBinding); buffer.Height=1;
            buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1;
            buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr=device->CreateCommittedResource(&uploadProperties,D3D12_HEAP_FLAG_NONE,&buffer,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&bindingBuffer));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
            hr=bindingBuffer->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
            auto* routes=static_cast<TerrainSpotLightBinding*>(mapped);
            for(std::size_t index=0;index<spotLights->lights.size();++index)
                routes[index]=spotLights->bindingAt(index);
            bindingBuffer->Unmap(0,nullptr);
        }
        SkyTextureUpload brdfUpload,legacyLightUpload;
        ReflectionProbeCubeInput radianceUpload,irradianceUpload;
        if(pbr)
        {
            hr=brdfUpload.create(device,pbr->brdf); if(FAILED(hr)) return hr;
            if(usesLegacyLighting) { hr=legacyLightUpload.create(device,pbr->legacyLightFunc); if(FAILED(hr)) return hr; }
            if(pbr->hasEnvironment())
            {
                hr=hasNativeDefaults?radianceUpload.create(device,nativeInputs.radiance):
                    radianceUpload.create(device,pbr->radiance); if(FAILED(hr)) return hr;
                if(pbr->probesEnabled) {
                    // The first direct pass has no irradiance yet and its
                    // scale is exactly zero. The shader reads a typed null cube.
                    if(!hasNativeDefaults || nativeInputs.irradiance.valid())
                    {
                        hr=hasNativeDefaults?irradianceUpload.create(device,nativeInputs.irradiance):
                            irradianceUpload.create(device,pbr->irradiance); if(FAILED(hr)) return hr;
                    }
                }
            }
        }

        std::unique_ptr<PbrProbeResources> spatialProbeResources;
        if(spatialProbes)
        {
            spatialProbeResources=std::make_unique<PbrProbeResources>();
            hr=spatialProbeResources->create(device,*spatialProbes); if(FAILED(hr)) return hr;
        }
        const auto shaderSource=sourceCube?terrainLightingSourceCubeShader():terrainLightingDiagnosticShader();
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto report=[&](HRESULT value) {
            if(FAILED(value) && diagnostics && error)
                diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),
                    error->GetBufferSize());
            return value;
        };
        hr=shaderBytecode(shaderSource,vertex,pixel,error);
        if(FAILED(hr)) return report(hr);

        constexpr UINT srvCount=22+static_cast<UINT>(TerrainSpotLightSnapshot::maxProjectors);
        D3D12_DESCRIPTOR_RANGE range={D3D12_DESCRIPTOR_RANGE_TYPE_SRV,srvCount,0,0,0};
        D3D12_ROOT_PARAMETER roots[4]={};
        roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        // 56 constants + one SRV table DWORD + two CBVs (4 DWORDs) = 61, below 64.
        roots[0].Constants={0,0,56}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[1].DescriptorTable={1,&range}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        roots[2].Descriptor={1,0}; roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        roots[3].Descriptor={2,0}; roots[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC projectorSampler={};
        projectorSampler.Filter=spotLights?projectorSamplerAt(0).Filter:
            D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        projectorSampler.AddressU=spotLights?projectorSamplerAt(0).AddressU:
            D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        projectorSampler.AddressV=spotLights?projectorSamplerAt(0).AddressV:
            D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        projectorSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        projectorSampler.MipLODBias=0.f; projectorSampler.MaxAnisotropy=1;
        projectorSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        projectorSampler.BorderColor=D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
        projectorSampler.MinLOD=0.f;
        projectorSampler.MaxLOD=spotLights?projectorSamplerAt(0).MaxLOD:0.f;
        projectorSampler.ShaderRegister=0;
        projectorSampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        std::array<D3D12_STATIC_SAMPLER_DESC,4+TerrainSpotLightSnapshot::maxProjectors> samplers{};
        std::fill(samplers.begin(),samplers.end(),projectorSampler);
        samplers[1].Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[1].AddressU=samplers[1].AddressV=samplers[1].AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[1].ShaderRegister=1; samplers[1].MaxLOD=D3D12_FLOAT32_MAX;
        samplers[2]=samplers[1]; samplers[2].ShaderRegister=2;
        if(pbr)
        {
            samplers[2].Filter=brdfUpload.sampler.Filter;
            samplers[2].AddressU=brdfUpload.sampler.AddressU;
            samplers[2].AddressV=brdfUpload.sampler.AddressV;
        }
        samplers[3]=samplers[1]; samplers[3].ShaderRegister=3;
        samplers[3].Filter=D3D12_FILTER_MIN_POINT_MAG_LINEAR_MIP_POINT;
        // Resource mip0 remains fixed. Sampler LOD must stay unclamped so
        // positive footprints select GL MIN_NEAREST rather than MAG_LINEAR.
        samplers[3].MaxLOD=D3D12_FLOAT32_MAX;
        for(unsigned asset=1;asset<TerrainSpotLightSnapshot::maxProjectors;++asset)
        {
            auto& sampler=samplers[3+asset];
            sampler.ShaderRegister=3+asset;
            if(spotLights && asset<spotLights->projectorCount())
            {
                const auto& captured=projectorSamplerAt(asset);
                sampler.Filter=captured.Filter; sampler.AddressU=captured.AddressU;
                sampler.AddressV=captured.AddressV; sampler.MaxLOD=captured.MaxLOD;
            }
        }
        auto& ssrSampler=samplers.back();
        ssrSampler=samplers[1]; ssrSampler.ShaderRegister=3+TerrainSpotLightSnapshot::maxProjectors;
        ssrSampler.MinLOD=ssrSampler.MaxLOD=0; ssrSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER;
        const auto ssrAddress=[](SsrTextureWrap value)
        {
            return value==SsrTextureWrap::Repeat?D3D12_TEXTURE_ADDRESS_MODE_WRAP:
                (value==SsrTextureWrap::Mirror?D3D12_TEXTURE_ADDRESS_MODE_MIRROR:D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
        };
        ssrSampler.Filter=ssr && !ssr->parameters.colorLinear?
            D3D12_FILTER_MIN_MAG_MIP_POINT:D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        ssrSampler.AddressU=ssr?ssrAddress(ssr->parameters.colorWrapU):D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        ssrSampler.AddressV=ssr?ssrAddress(ssr->parameters.colorWrapV):D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        ssrSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        D3D12_ROOT_SIGNATURE_DESC rootDesc={4,roots,static_cast<UINT>(samplers.size()),samplers.data(),
            D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS|
            D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS|
            D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS};
        hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={};
        state.pRootSignature=root.Get();
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable=TRUE;
        state.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        state.NumRenderTargets=1; state.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));
        if(FAILED(hr)) return hr;

        const auto extent=input.extent();
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc={}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width=extent.width; desc.Height=extent.height; desc.DepthOrArraySize=1;
        desc.MipLevels=1; desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE clear={}; clear.Format=desc.Format;
        Com<ID3D12Resource> color;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&color));
        if(FAILED(hr)) return hr;
        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc={}; rtvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors=1;
        Com<ID3D12DescriptorHeap> rtv;
        hr=device->CreateDescriptorHeap(&rtvDesc,IID_PPV_ARGS(&rtv));
        if(FAILED(hr)) return hr;
        const auto handle=rtv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(color.Get(),nullptr,handle);

        D3D12_DESCRIPTOR_HEAP_DESC srvDesc={}; srvDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvDesc.NumDescriptors=srvCount; srvDesc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        Com<ID3D12DescriptorHeap> srv;
        hr=device->CreateDescriptorHeap(&srvDesc,IID_PPV_ARGS(&srv));
        if(FAILED(hr)) return hr;
        const UINT srvStride=device->GetDescriptorHandleIncrementSize(
            D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto srvHandle=srv->GetCPUDescriptorHandleForHeapStart();
        // A shader-visible heap cannot be a CopyDescriptors source. Recreate
        // the exact deferred views in this pass's independently owned heap.
        for(unsigned index=0;index<4;++index)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC view={};
            view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.Format=index==3?DXGI_FORMAT_R32_FLOAT:input.resource(index)->GetDesc().Format;
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(input.resource(index),&view,srvHandle);
            srvHandle.ptr+=srvStride;
        }
        Com<ID3D12Resource> shadowTexture,shadowUpload,aoTexture,aoUpload;
        D3D12_SHADER_RESOURCE_VIEW_DESC scalarView={};
        scalarView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        scalarView.Format=DXGI_FORMAT_R32_FLOAT;
        scalarView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        scalarView.Texture2D.MipLevels=1;
        struct ScalarUploadWork
        {
            ID3D12Resource* texture=nullptr;
            ID3D12Resource* upload=nullptr;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint={};
        };
        std::array<ScalarUploadWork,4> scalarUploads{};
        unsigned scalarUploadCount=0;
        const auto createScalar=[&](const std::vector<float>* texels,
            Com<ID3D12Resource>& texture,Com<ID3D12Resource>& upload,
            D3D12_CPU_DESCRIPTOR_HANDLE destinationHandle)->HRESULT
        {
            if(!texels)
            {
                device->CreateShaderResourceView(nullptr,&scalarView,destinationHandle);
                return S_OK;
            }
            D3D12_RESOURCE_DESC textureDesc={};
            textureDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            textureDesc.Width=extent.width; textureDesc.Height=extent.height;
            textureDesc.DepthOrArraySize=1; textureDesc.MipLevels=1;
            textureDesc.Format=DXGI_FORMAT_R32_FLOAT; textureDesc.SampleDesc.Count=1;
            HRESULT value=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,
                &textureDesc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&texture));
            if(FAILED(value)) return value;
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint={};
            UINT rows=0; UINT64 rowBytes=0,totalBytes=0;
            device->GetCopyableFootprints(&textureDesc,0,1,0,&footprint,&rows,&rowBytes,&totalBytes);
            D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC uploadDesc={}; uploadDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            uploadDesc.Width=totalBytes; uploadDesc.Height=1; uploadDesc.DepthOrArraySize=1;
            uploadDesc.MipLevels=1; uploadDesc.SampleDesc.Count=1;
            uploadDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            value=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&uploadDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload));
            if(FAILED(value)) return value;
            void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
            value=upload->Map(0,&noRead,&mapped); if(FAILED(value)) return value;
            auto* destination=static_cast<std::uint8_t*>(mapped)+footprint.Offset;
            for(UINT row=0;row<rows;++row)
                std::memcpy(destination+std::size_t(row)*footprint.Footprint.RowPitch,
                    texels->data()+std::size_t(row)*extent.width,
                    std::size_t(extent.width)*sizeof(float));
            upload->Unmap(0,nullptr);
            scalarUploads[scalarUploadCount++]={texture.Get(),upload.Get(),footprint};
            device->CreateShaderResourceView(texture.Get(),&scalarView,destinationHandle);
            return S_OK;
        };
        if(nativeSunShadow)
        {
            shadowTexture=nativeSunShadow->resource();
            device->CopyDescriptorsSimple(1,srvHandle,nativeSunShadow->cpuSrv(),
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            hr=S_OK;
        }
        else hr=createScalar(sunShadow?&sunShadow->texels:nullptr,shadowTexture,shadowUpload,srvHandle);
        if(FAILED(hr)) return hr;
        srvHandle.ptr+=srvStride;
        if(nativeAmbientOcclusion) {
            aoTexture=nativeAmbientOcclusion->resource();
            device->CopyDescriptorsSimple(1,srvHandle,nativeAmbientOcclusion->cpuSrv(),
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            hr=S_OK;
        }
        else hr=createScalar(ambientOcclusion?&ambientOcclusion->texels:nullptr,aoTexture,aoUpload,srvHandle);
        if(FAILED(hr)) return hr;
        srvHandle.ptr+=srvStride;
        Com<ID3D12Resource> pointLightBuffer;
        D3D12_SHADER_RESOURCE_VIEW_DESC pointLightView={};
        pointLightView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        pointLightView.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        pointLightView.Format=DXGI_FORMAT_UNKNOWN;
        pointLightView.Buffer.NumElements=pointLights?
            static_cast<UINT>(pointLights->lights.size()):1;
        pointLightView.Buffer.StructureByteStride=sizeof(TerrainPointLight);
        if(pointLights)
        {
            D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC bufferDesc={}; bufferDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            bufferDesc.Width=pointLights->lights.size()*sizeof(TerrainPointLight);
            bufferDesc.Height=1; bufferDesc.DepthOrArraySize=1; bufferDesc.MipLevels=1;
            bufferDesc.SampleDesc.Count=1; bufferDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&bufferDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&pointLightBuffer));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
            hr=pointLightBuffer->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,pointLights->lights.data(),
                pointLights->lights.size()*sizeof(TerrainPointLight));
            pointLightBuffer->Unmap(0,nullptr);
            device->CreateShaderResourceView(pointLightBuffer.Get(),&pointLightView,srvHandle);
        }
        else device->CreateShaderResourceView(nullptr,&pointLightView,srvHandle);
        srvHandle.ptr+=srvStride;
        Com<ID3D12Resource> spotLightBuffer;
        D3D12_SHADER_RESOURCE_VIEW_DESC spotLightView={};
        spotLightView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        spotLightView.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
        spotLightView.Format=DXGI_FORMAT_UNKNOWN;
        spotLightView.Buffer.NumElements=spotLights?
            static_cast<UINT>(spotLights->lights.size()):1;
        spotLightView.Buffer.StructureByteStride=sizeof(TerrainSpotLight);
        if(spotLights)
        {
            D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC bufferDesc={}; bufferDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            bufferDesc.Width=spotLights->lights.size()*sizeof(TerrainSpotLight);
            bufferDesc.Height=1; bufferDesc.DepthOrArraySize=1; bufferDesc.MipLevels=1;
            bufferDesc.SampleDesc.Count=1; bufferDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&bufferDesc,
                D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&spotLightBuffer));
            if(FAILED(hr)) return hr;
            void* mapped=nullptr; const D3D12_RANGE noRead={0,0};
            hr=spotLightBuffer->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
            std::memcpy(mapped,spotLights->lights.data(),
                spotLights->lights.size()*sizeof(TerrainSpotLight));
            spotLightBuffer->Unmap(0,nullptr);
            device->CreateShaderResourceView(spotLightBuffer.Get(),&spotLightView,srvHandle);
        }
        else device->CreateShaderResourceView(nullptr,&spotLightView,srvHandle);
        srvHandle.ptr+=srvStride;
        if(spotLights)
        {
            device->CreateShaderResourceView(projectorResourceAt(0),projectorSrvAt(0),srvHandle);
        }
        else
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC projectorView={};
            projectorView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            projectorView.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            projectorView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            projectorView.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(nullptr,&projectorView,srvHandle);
        }
        srvHandle.ptr+=srvStride;
        std::array<Com<ID3D12Resource>,2> spotShadowTextures,spotShadowUploads;
        const auto recordSpotShadow=[&](unsigned slot,D3D12_CPU_DESCRIPTOR_HANDLE destination)->HRESULT
        {
            if(spotNative[slot])
            {
                spotShadowTextures[slot]=spotNative[slot]->resource();
                device->CopyDescriptorsSimple(1,destination,spotNative[slot]->cpuSrv(),
                    D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                return S_OK;
            }
            return createScalar(spotCpu[slot]?&spotCpu[slot]->texels:nullptr,
                spotShadowTextures[slot],spotShadowUploads[slot],destination);
        };
        hr=recordSpotShadow(0,srvHandle);
        if(FAILED(hr)) return hr;
        srvHandle.ptr+=srvStride;
        D3D12_SHADER_RESOURCE_VIEW_DESC emissiveView={};
        emissiveView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emissiveView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        emissiveView.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        emissiveView.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(input.emissive(),&emissiveView,srvHandle);
        srvHandle.ptr+=srvStride;
        if(pbr)
        {
            device->CreateShaderResourceView(brdfUpload.texture.Get(),&brdfUpload.srv,srvHandle);
            srvHandle.ptr+=srvStride;
            if(pbr->hasEnvironment())
            {
                device->CreateShaderResourceView(radianceUpload.texture(),&radianceUpload.srv,srvHandle);
                srvHandle.ptr+=srvStride;
                if(pbr->probesEnabled && irradianceUpload.ready())
                    device->CreateShaderResourceView(irradianceUpload.texture(),&irradianceUpload.srv,srvHandle);
                else {
                    auto empty=emissiveView; empty.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
                    empty.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE; empty.TextureCube.MipLevels=1;
                    device->CreateShaderResourceView(nullptr,&empty,srvHandle);
                }
            }
            else
            {
                auto empty=emissiveView; empty.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
                empty.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE; empty.TextureCube.MipLevels=1;
                device->CreateShaderResourceView(nullptr,&empty,srvHandle); srvHandle.ptr+=srvStride;
                device->CreateShaderResourceView(nullptr,&empty,srvHandle);
            }
        }
        else
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC empty=emissiveView;
            empty.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            device->CreateShaderResourceView(nullptr,&empty,srvHandle); srvHandle.ptr+=srvStride;
            empty.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE; empty.TextureCube.MipLevels=1;
            device->CreateShaderResourceView(nullptr,&empty,srvHandle); srvHandle.ptr+=srvStride;
            device->CreateShaderResourceView(nullptr,&empty,srvHandle);
        }
        srvHandle.ptr+=srvStride;
        if(usesLegacyLighting) {
            device->CreateShaderResourceView(legacyLightUpload.texture.Get(),&legacyLightUpload.srv,srvHandle);
        } else {
            auto empty=emissiveView; empty.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
            device->CreateShaderResourceView(nullptr,&empty,srvHandle);
        }
        srvHandle.ptr+=srvStride;
        device->CreateShaderResourceView(bindingBuffer.Get(),&bindingView,srvHandle);
        srvHandle.ptr+=srvStride;
        hr=recordSpotShadow(1,srvHandle); if(FAILED(hr)) return hr;
        srvHandle.ptr+=srvStride;
        for(unsigned asset=1;asset<TerrainSpotLightSnapshot::maxProjectors;++asset)
        {
            if(spotLights && asset<spotLights->projectorCount())
            {
                device->CreateShaderResourceView(projectorResourceAt(asset),projectorSrvAt(asset),srvHandle);
            }
            else
            {
                auto empty=emissiveView; empty.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
                device->CreateShaderResourceView(nullptr,&empty,srvHandle);
            }
            srvHandle.ptr+=srvStride;
        }
        // Extra spatial views follow the whole fixed projector bank. Existing
        // default t12/t13 views remain independent for compatibility consumers.
        D3D12_SHADER_RESOURCE_VIEW_DESC emptySpatial={};
        emptySpatial.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        emptySpatial.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        emptySpatial.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emptySpatial.TextureCubeArray.MipLevels=1; emptySpatial.TextureCubeArray.NumCubes=1;
        device->CreateShaderResourceView(nativeSpatial?nativeSpatial->localRadiance():
                (spatialProbeResources?spatialProbeResources->localRadiance():nullptr),
            nativeSpatial?&nativeSpatial->localRadianceSrv():
                (spatialProbeResources?&spatialProbeResources->localRadianceSrv():&emptySpatial),srvHandle);
        srvHandle.ptr+=srvStride;
        device->CreateShaderResourceView(nativeSpatial?nativeSpatial->irradiance():
                (spatialProbeResources?spatialProbeResources->irradiance():nullptr),
            nativeSpatial?&nativeSpatial->irradianceSrv():
                (spatialProbeResources?&spatialProbeResources->irradianceSrv():&emptySpatial),srvHandle);
        srvHandle.ptr+=srvStride;
        auto emptyVolume=emptySpatial; emptyVolume.Format=DXGI_FORMAT_R32_TYPELESS;
        emptyVolume.ViewDimension=D3D12_SRV_DIMENSION_BUFFER; emptyVolume.Buffer={};
        emptyVolume.Buffer.NumElements=1; emptyVolume.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        device->CreateShaderResourceView(nativeSpatial?nativeSpatial->volume():
                (spatialProbeResources?spatialProbeResources->volume():nullptr),
            nativeSpatial?&nativeSpatial->volumeSrv():
                (spatialProbeResources?&spatialProbeResources->volumeSrv():&emptyVolume),srvHandle);
        srvHandle.ptr+=srvStride;
        auto emptyDefault=emptySpatial; emptyDefault.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        emptyDefault.TextureCube={}; emptyDefault.TextureCube.MipLevels=1;
        device->CreateShaderResourceView(nativeSpatial?nativeSpatial->defaultRadiance():
                (spatialProbeResources?spatialProbeResources->defaultRadiance():nullptr),
            nativeSpatial?&nativeSpatial->defaultRadianceSrv():
                (spatialProbeResources?&spatialProbeResources->defaultRadianceSrv():&emptyDefault),srvHandle);
        srvHandle.ptr+=srvStride;
        D3D12_SHADER_RESOURCE_VIEW_DESC ssrView={};
        ssrView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        ssrView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        ssrView.Texture2D.MipLevels=1; ssrView.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        device->CreateShaderResourceView(ssr?ssr->history->color():nullptr,&ssrView,srvHandle);
        srvHandle.ptr+=srvStride; ssrView.Format=DXGI_FORMAT_R32_FLOAT;
        device->CreateShaderResourceView(ssr?ssr->history->depth():nullptr,&ssrView,srvHandle);
        std::array<float,64> pbrConstants{};
        if(pbr)
        {
            for(unsigned row=0;row<3;++row)
                std::copy_n(pbr->environmentTransform.begin()+row*3,3,pbrConstants.begin()+row*4);
            pbrConstants[3]=pbr->class2CpuSky?pbr->reflectionProbeAmbiance:pbr->maxProbeLod;
            pbrConstants[7]=pbr->radianceScale;
            pbrConstants[11]=pbr->irradianceScale; pbrConstants[12]=1;
            pbrConstants[13]=pbr->specularOcclusion?1.f:0.f;
            pbrConstants[14]=pbrLightingProviderMode(*pbr);
            pbrConstants[15]=simpleLegacyDiffuse?3.f:(simpleLegacyShiny?2.f:((legacyMaterial || sourceOpaqueScene)?1.f:0.f));
            std::copy(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),
                pbrConstants.begin()+16);
            pbrConstants[19]=pbr->defaultProbeRadius;
        }
        if(spatialProbes)
        {
            pbrConstants[20]=1; pbrConstants[21]=spatialProbes->maxProbeLod();
            for(unsigned row=0;row<3;++row)
                std::copy_n(spatialProbes->ambient().environmentTransform().begin()+row*3,3,
                    pbrConstants.begin()+24+row*4);
        }
        if(nativeSpatial)
        {
            pbrConstants[20]=1; pbrConstants[21]=nativeSpatial->maxProbeLod();
            for(unsigned row=0;row<3;++row)
                std::copy_n(nativeSpatial->snapshot().environmentTransform().begin()+row*3,3,
                    pbrConstants.begin()+24+row*4);
        }
        Com<ID3D12Resource> pbrConstantBuffer;
        D3D12_HEAP_PROPERTIES uploadHeap={}; uploadHeap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC constantDesc={}; constantDesc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        constantDesc.Width=sizeof(pbrConstants); constantDesc.Height=1;
        constantDesc.DepthOrArraySize=constantDesc.MipLevels=1; constantDesc.SampleDesc.Count=1;
        constantDesc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&constantDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&pbrConstantBuffer));
        if(FAILED(hr)) return hr;
        void* constantMapped=nullptr; const D3D12_RANGE constantNoRead={0,0};
        hr=pbrConstantBuffer->Map(0,&constantNoRead,&constantMapped); if(FAILED(hr)) return hr;
        std::memcpy(constantMapped,pbrConstants.data(),sizeof(pbrConstants));
        pbrConstantBuffer->Unmap(0,nullptr);
        const auto ssrConstants=ssrShaderConstants(ssr);
        Com<ID3D12Resource> ssrConstantBuffer;
        constantDesc.Width=sizeof(ssrConstants);
        hr=device->CreateCommittedResource(&uploadHeap,D3D12_HEAP_FLAG_NONE,&constantDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&ssrConstantBuffer));
        if(FAILED(hr)) return hr;
        constantMapped=nullptr;
        hr=ssrConstantBuffer->Map(0,&constantNoRead,&constantMapped); if(FAILED(hr)) return hr;
        std::memcpy(constantMapped,ssrConstants.data(),sizeof(ssrConstants));
        ssrConstantBuffer->Unmap(0,nullptr);
        // Shared ownership is collected before the first recorded work.
        const auto ssrHistory=ssr?ssr->history:std::shared_ptr<const SsrSceneHistory>{};

        // All validation, upload allocations and dependency collection precede
        // the first recorded copy; publishing owners afterwards cannot allocate.
        for(unsigned upload=0;upload<scalarUploadCount;++upload)
        {
            const auto& work=scalarUploads[upload];
            D3D12_TEXTURE_COPY_LOCATION destinationLocation={};
            destinationLocation.pResource=work.texture;
            destinationLocation.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION sourceLocation={}; sourceLocation.pResource=work.upload;
            sourceLocation.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            sourceLocation.PlacedFootprint=work.footprint;
            list->CopyTextureRegion(&destinationLocation,0,0,0,&sourceLocation,nullptr);
            constexpr auto shaderRead=static_cast<D3D12_RESOURCE_STATES>(
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            transition(list,work.texture,D3D12_RESOURCE_STATE_COPY_DEST,shaderRead);
        }
        if(spotLights && !sharedProjectors)
            for(std::size_t asset=0;asset<spotLights->projectorCount();++asset)
                if(!projectorUploads[asset].record(list)) return E_FAIL;
        if(pbr && (!brdfUpload.record(list) || (pbr->hasEnvironment() && !radianceUpload.record(list)) ||
           (pbr->probesEnabled && irradianceUpload.ready() && !irradianceUpload.record(list)) ||
           (usesLegacyLighting && !legacyLightUpload.record(list)))) return E_FAIL;
        if(spatialProbeResources && !spatialProbeResources->record(list)) return E_FAIL;

        const float zero[4]={0,0,0,0};
        list->ClearRenderTargetView(handle,zero,0,nullptr);
        list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        list->SetPipelineState(pipeline.Get());
        list->SetGraphicsRootSignature(root.Get());
        ID3D12DescriptorHeap* heaps[]={srv.Get()};
        list->SetDescriptorHeaps(1,heaps);
        list->SetGraphicsRootDescriptorTable(1,srv->GetGPUDescriptorHandleForHeapStart());
        list->SetGraphicsRootConstantBufferView(2,pbrConstantBuffer->GetGPUVirtualAddress());
        list->SetGraphicsRootConstantBufferView(3,ssrConstantBuffer->GetGPUVirtualAddress());
        std::array<float,56> constants{};
        std::copy(parameters.lightDirection.begin(),parameters.lightDirection.end(),constants.begin());
        constants[3]=parameters.preExposure;
        std::copy(parameters.sunlight.begin(),parameters.sunlight.end(),constants.begin()+4);
        constants[7]=parameters.classicMode;
        std::copy(parameters.ambient.begin(),parameters.ambient.end(),constants.begin()+8);
        constants[11]=parameters.skyAmbientScale;
        std::copy(parameters.lightNorm.begin(),parameters.lightNorm.end(),constants.begin()+12);
        constants[15]=parameters.skySunlightScale;
        std::copy(parameters.blueDensity.begin(),parameters.blueDensity.end(),constants.begin()+16);
        constants[19]=parameters.cloudShadow;
        constants[20]=parameters.hazeDensity; constants[21]=parameters.densityMultiplier;
        constants[22]=parameters.maxY;
        constants[23]=waterAbsorption?1.f:0.f;
        constants[24]=(sunShadow || nativeSunShadow)?1.f:0.f;
        constants[25]=(ambientOcclusion || nativeAmbientOcclusion)?1.f:0.f;
        constants[26]=parameters.ssaoIrradianceScale;
        constants[27]=parameters.ssaoIrradianceMax;
        constants[28]=parameters.ssaoEffectValue;
        constants[29]=parameters.ssaoEffectSaturation;
        const std::array<float,16> identityProjection{{1,0,0,0, 0,1,0,0,
                                                       0,0,1,0, 0,0,0,1}};
        const auto& inverseProjection=waterAbsorption?waterAbsorption->inverseProjection:
            (pbr?pbr->inverseProjection:(pointLights?pointLights->inverseProjection:
                (spotLights?spotLights->inverseProjection:identityProjection)));
        std::copy(inverseProjection.begin(),inverseProjection.end(),constants.begin()+32);
        constants[48]=pointLights?static_cast<float>(pointLights->lights.size()):0.f;
        constants[49]=spotLights?static_cast<float>(spotLights->lights.size()):0.f;
        constants[50]=static_cast<float>(extent.width);
        constants[51]=static_cast<float>(extent.height);
        if(waterAbsorption)
            std::copy(waterAbsorption->waterPlane.begin(),waterAbsorption->waterPlane.end(),constants.begin()+52);
        list->SetGraphicsRoot32BitConstants(0,56,constants.data(),0);
        const D3D12_VIEWPORT viewport={0,0,static_cast<float>(extent.width),
            static_cast<float>(extent.height),0,1};
        const D3D12_RECT scissor={0,0,static_cast<LONG>(extent.width),
            static_cast<LONG>(extent.height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3,1,0,0);
        transition(list,color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,
            D3D12_RESOURCE_STATE_COPY_SOURCE);
        mRoot=std::move(root); mPipeline=std::move(pipeline); mColor=std::move(color);
        mSunShadow=std::move(shadowTexture); mSunShadowUpload=std::move(shadowUpload);
        mAmbientOcclusion=std::move(aoTexture);
        mAmbientOcclusionUpload=std::move(aoUpload);
        mNativeAmbientOcclusionOwners=std::move(nativeAmbientOcclusionOwners);
        mPointLights=std::move(pointLightBuffer);
        mSpotLights=std::move(spotLightBuffer);
        mSpotProjectors=std::move(projectorUploads);
        mSharedProjectors=std::move(sharedProjectors);
        mProjectorAssetCount=spotLights?spotLights->projectorCount():0;
        mProjectorMipCopies=projectorMipCopies;
        mProjectorUploadBytes=projectorUploadBytes; mProjectorDefaultBytes=projectorDefaultBytes;
        mSpotBindings=std::move(bindingBuffer);
        mSpotShadows=std::move(spotShadowTextures);
        mSpotShadowUploads=std::move(spotShadowUploads);
        mNativeProjectorShadowOwners=std::move(nativeProjectorOwners);
        mLegacyLightFunc=std::move(legacyLightUpload);
        mPbrBrdf=std::move(brdfUpload); mPbrRadiance=std::move(radianceUpload);
        mPbrIrradiance=std::move(irradianceUpload); mPbrConstants=std::move(pbrConstantBuffer);
        mSpatialProbes=std::move(spatialProbeResources);
        mNativeSpatialProbes=std::move(nativeSpatial);
        mSsrConstants=std::move(ssrConstantBuffer); mSsrHistory=ssrHistory;
        mSpatialProbeLevel=spatialProbes?spatialProbes->ambient().probeLevel():0;
        mSpatialProbeInfluenceCount=spatialProbes?spatialProbes->ambient().volume().influences().size():0;
        mSpatialIrradianceCubeCount=spatialProbes?spatialProbes->ambient().irradiance().cubes().size():0;
        mSpatialLocalRadianceCubeCount=spatialProbes?spatialProbes->localRadiance().cubes().size():0;
        if(mNativeSpatialProbes)
        {
            const auto& snapshot=mNativeSpatialProbes->snapshot();
            mSpatialProbeLevel=snapshot.probeLevel();
            mSpatialProbeInfluenceCount=snapshot.volume().influences().size();
            mSpatialIrradianceCubeCount=snapshot.cubeIndices().size();
            mSpatialLocalRadianceCubeCount=snapshot.cubeIndices().size()-1;
        }
        mSrv=std::move(srv); mRtv=std::move(rtv); mFrame=input.frame(); mExtent=extent;
        mCoverage=input.coverage(); mSimpleLegacyShiny=simpleLegacyShiny;
        mSimpleLegacyDiffuse=simpleLegacyDiffuse; mRecorded=true;
        return S_OK;
    }

    bool valid() const { return mRecorded && mColor && mFrame.valid() && mExtent.valid(); }
    const Frame& frame() const { return mFrame; }
    Extent extent() const { return mExtent; }
    std::uint32_t coverage() const { return valid()?mCoverage:0; }
    ID3D12Resource* color() const { return valid()?mColor.Get():nullptr; }
    bool nativeDefaultProbes() const { return valid() && mPbrRadiance.native(); }
    unsigned defaultProbeUploadCount() const
    {
        return valid()?static_cast<unsigned>(mPbrRadiance.texture() && !mPbrRadiance.native())+
            static_cast<unsigned>(mPbrIrradiance.texture() && !mPbrIrradiance.native()):0u;
    }
    // Successful resource/branch admission, not proof that a probe contributed
    // to a particular pixel. Metadata is published only with the finished pass.
    bool simpleLegacyShinyEnabled() const { return valid() && mSimpleLegacyShiny; }
    bool simpleLegacyDiffuseEnabled() const { return valid() && mSimpleLegacyDiffuse; }
    bool ssrEnabled() const { return valid() && mSsrHistory!=nullptr; }
    Id ssrHistoryFrame() const { return ssrEnabled()?mSsrHistory->frame():0; }
    bool spatialProbesEnabled() const { return valid() && (mSpatialProbes || mNativeSpatialProbes); }
    std::uint32_t spatialProbeLevel() const { return spatialProbesEnabled()?mSpatialProbeLevel:0; }
    std::size_t spatialProbeInfluenceCount() const { return spatialProbesEnabled()?mSpatialProbeInfluenceCount:0; }
    std::size_t spatialIrradianceCubeCount() const { return spatialProbesEnabled()?mSpatialIrradianceCubeCount:0; }
    std::size_t spatialLocalRadianceCubeCount() const { return spatialProbesEnabled()?mSpatialLocalRadianceCubeCount:0; }
    // These counts describe this layer's own projector allocations/copies.
    // Shared consumers report zero; the bank reports the single producer cost.
    bool projectorsShared() const { return valid() && mSharedProjectors!=nullptr; }
    std::size_t projectorAssetCount() const { return valid()?mProjectorAssetCount:0; }
    std::size_t projectorMipCopyCount() const { return valid()?mProjectorMipCopies:0; }
    std::uint64_t projectorUploadBytes() const { return valid()?mProjectorUploadBytes:0; }
    std::uint64_t projectorDefaultAllocationBytes() const { return valid()?mProjectorDefaultBytes:0; }
    ID3D12Resource* projectorResourceAt(std::size_t asset) const
    {
        if(!valid() || asset>=mProjectorAssetCount) return nullptr;
        return mSharedProjectors?mSharedProjectors->resourceAt(asset):mSpotProjectors[asset].texture.Get();
    }
};
}
