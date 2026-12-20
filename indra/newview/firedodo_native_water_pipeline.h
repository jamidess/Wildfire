// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_water.h"
#include "firedodo_native_water_optics.h"
#include "firedodo_native_water_direct.h"
#include "firedodo_native_water_selection.h"
#include "firedodo_water_primitive_stage.h"
#include "firedodo_water_original_viewport_stage.h"
#include "firedodo_water_uv_stage.h"
#include "firedodo_water_warp_candidate.h"
#include "firedodo_water_normal_literal_control.h"
#include "firedodo_native_terrain_pipeline.h"
#include "firedodo_water_original_wave_uv_stage.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace firedodo_native
{
// Diagnostic output retains the original fade-valued alpha used by replay
// observers. Presentation RGB already includes that fade; its alpha describes
// surface coverage only, including zero-fade refraction at the shoreline.
enum class WaterColorOutput { DiagnosticFade, ResolvedCoverage, RasterCoverage };

inline DXGI_FORMAT waterColorFormat(WaterColorPrecision precision)
{
    switch(precision) {
    case WaterColorPrecision::UNorm8: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case WaterColorPrecision::Float16: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case WaterColorPrecision::Float32: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
inline const char* nativeWaterShader()
{
    static const std::string shader=std::string(R"(
cbuffer WaterConstants:register(b0) { row_major float4x4 modelViewProjection;
    row_major float4x4 modelView; row_major float3x4 normalTransform;
    float2 waveDirection1; float2 waveDirection2; float phaseTime; float blendFactor;
    float2 sceneExtent; float inputMode; float refScale; float fresnelScale; float fresnelOffset;
    float3 normalScale; float pbrFresnel;
#if defined(WATER_GL_REFERENCE) || defined(WATER_SHADOW_REFERENCE) || defined(WATER_REFERENCE_STAGES)
    row_major float4x4 glReferenceClip;
#endif
    };
cbuffer WaterLightingConstants:register(b1) {
    float4 lightingLightDirection; float4 lightingSunlight; float4 lightingAmbient;
    float4 lightingLightNorm; float4 lightingBlueDensity; float4 lightingAtmosphere;
    float4 lightingSpecular; float4 lightingEnvironment0; float4 lightingEnvironment1;
    float4 lightingEnvironment2;
    row_major float4x4 shadowMatrix0; row_major float4x4 shadowMatrix1;
    row_major float4x4 shadowMatrix2; row_major float4x4 shadowMatrix3;
    float4 shadowClip; float4 shadowSun; float4 shadowMoon;
    float4 shadowControls0; float4 shadowControls1;
    row_major float4x4 shadowProjection;
    row_major float4x4 shadowInverseProjection;
    float4 opticsEye; float4 opticsControls;
    float4 productionAtmosphere; float4 waterLightDirection;
    float4 shadowMapControls;
    float4 underwaterPlane; float4 underwaterFogColor; float4 underwaterFogControls; };
#ifdef WATER_REFERENCE_STAGES
// Private pixel-only ownership metadata; baseline root/VS ABI is unchanged.
cbuffer WaterPrimitiveConstants:register(b2) { uint primitiveBase; uint primitiveDraw; };
#endif
#ifdef WATER_GUARD_CONTROL
#ifdef WATER_DEPTH_UV_GUARD_CONTROL
cbuffer WaterGuardConstants:register(b2) { float2 guardUv; };
#else
cbuffer WaterGuardConstants:register(b2) { float guardWaterZ; };
#endif
#endif
Texture2D normalMap0:register(t0); Texture2D normalMap1:register(t1);
Texture2D<float4> sceneColor:register(t2); Texture2D<float> sceneDepth:register(t3);
Texture2D<float> exclusionMask:register(t4);
TextureCube<float4> defaultRadiance:register(t5);
TextureCubeArray<float4> localRadiance:register(t6);
ByteAddressBuffer probeVolume:register(t7);
TextureCubeArray<float4> irradianceProbes:register(t8);
Texture2D<float> shadowMap0:register(t9); Texture2D<float> shadowMap1:register(t10);
Texture2D<float> shadowMap2:register(t11); Texture2D<float> shadowMap3:register(t12);
SamplerState normalSampler0:register(s0); SamplerState normalSampler1:register(s1);
SamplerState sceneSampler:register(s2);
SamplerComparisonState shadowSampler:register(s3);
SamplerState sceneColorSampler:register(s4);
SamplerState sceneDepthSampler:register(s5);
SamplerState sceneExclusionSampler:register(s6);
#ifdef WATER_NATIVE_SCENE
float2 waterSceneTextureUv(float2 glUv) { return float2(glUv.x,1-glUv.y); }
float waterNativePointAddress(float coord,uint mode) {
    if(mode==1) return frac(coord);
    if(mode==2) { float t=frac(coord*.5)*2; return min(t,2-t); }
    return saturate(coord);
}
int2 waterNativePointPixel(float2 glUv,uint modeU,uint modeV,uint2 textureExtent) {
    // Cube-source render viewport and original color/depth/mask checkpoint
    // dimensions can differ. Keep sceneExtent for screen reconstruction only.
    float2 uv=float2(waterNativePointAddress(glUv.x,modeU),waterNativePointAddress(glUv.y,modeV));
    int2 maximum=int2(textureExtent)-1;
    int2 pixel=clamp(int2(floor(uv*float2(textureExtent))),int2(0,0),maximum);
    // Address a point sample in the original GL row convention first. A
    // floating 1-v before floor would select the wrong row at texel boundaries.
    pixel.y=maximum.y-pixel.y; return pixel;
}
#else
float2 waterSceneTextureUv(float2 glUv) { return glUv; }
#endif
float4 sampleWaterSceneColor(float2 glUv,float lod) {
#ifdef WATER_NATIVE_COLOR_POINT
    uint width,height;sceneColor.GetDimensions(width,height);
    return sceneColor.Load(int3(waterNativePointPixel(glUv,WATER_NATIVE_COLOR_U,WATER_NATIVE_COLOR_V,uint2(width,height)),0));
#else
    return sceneColor.SampleLevel(sceneColorSampler,waterSceneTextureUv(glUv),lod);
#endif
}
float sampleWaterSceneDepth(float2 glUv,float lod) {
#ifdef WATER_NATIVE_DEPTH_POINT
    uint width,height;sceneDepth.GetDimensions(width,height);
    return sceneDepth.Load(int3(waterNativePointPixel(glUv,WATER_NATIVE_DEPTH_U,WATER_NATIVE_DEPTH_V,uint2(width,height)),0));
#else
    return sceneDepth.SampleLevel(sceneDepthSampler,waterSceneTextureUv(glUv),lod);
#endif
}
float sampleWaterSceneExclusion(float2 glUv,float lod) {
#ifdef WATER_NATIVE_EXCLUSION_POINT
    uint width,height;exclusionMask.GetDimensions(width,height);
    return exclusionMask.Load(int3(waterNativePointPixel(glUv,WATER_NATIVE_EXCLUSION_U,WATER_NATIVE_EXCLUSION_V,uint2(width,height)),0));
#else
    return exclusionMask.SampleLevel(sceneExclusionSampler,waterSceneTextureUv(glUv),lod);
#endif
}
)")+nativeWaterOpticsShader()+nativeWaterDirectShader()+R"(
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL; float2 bigWave:TEXCOORD0;
    float4 littleWave:TEXCOORD1; float3 viewPosition:TEXCOORD2;
    float3 worldView:TEXCOORD3; float3 tangent:TEXCOORD4; float3 reference:TEXCOORD5;
    float3 varyingLight:TEXCOORD6;
#ifdef WATER_SHADOW_REFERENCE
    float3 rotationReference:TEXCOORD7;
#endif
#ifdef WATER_REFERENCE_STAGES
#ifdef WATER_WAVE_INTERPOLATION
    noperspective float4 waveLinear0:TEXCOORD7;
    noperspective float4 waveLinear1:TEXCOORD8;
#else
    float3 glStageReference:TEXCOORD7;
    float3 preciseStageReference:TEXCOORD8;
    noperspective float4 glStageLinear:TEXCOORD9;
    noperspective float4 preciseStageLinear:TEXCOORD10;
#endif
#endif
    };
VSOut vs(VSIn input) { VSOut output; float3 p=input.position;
    output.position=mul(modelViewProjection,float4(p,1));
    output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
    output.viewPosition=mul(modelView,float4(p,1)).xyz;
    output.worldView=p-opticsEye.xyz;
    output.tangent=mul(normalTransform,float4(1,0,0,0));
    output.varyingLight=mul(normalTransform,float4(waterLightDirection.xyz,0));
#ifdef WATER_GL_REFERENCE
    // Only the reference varying uses the original captured GL matrix.
    // SV_Position stays on the SAME baseline D3D depth-remapped matrix.
    output.reference=productionWaterReferenceFromGL(mul(glReferenceClip,float4(p,1)));
#else
    output.reference=productionWaterReference(output.position);
#endif
#ifdef WATER_SHADOW_REFERENCE
    output.rotationReference=productionWaterReferenceFromGL(mul(glReferenceClip,float4(p,1)));
#endif
#if defined(WATER_REFERENCE_STAGES) && !defined(WATER_WAVE_INTERPOLATION)
    float4 glClip=mul(glReferenceClip,float4(p,1));
    // Local arithmetic hypothesis, not a global shader policy or GL oracle.
    // Preserve explicit constant-z-y-x rounding in this isolated varying.
    precise float4 preciseClip=float4(glReferenceClip[0][3],glReferenceClip[1][3],glReferenceClip[2][3],glReferenceClip[3][3]);
    preciseClip=preciseClip+float4(glReferenceClip[0][2],glReferenceClip[1][2],glReferenceClip[2][2],glReferenceClip[3][2])*p.z;
    preciseClip=preciseClip+float4(glReferenceClip[0][1],glReferenceClip[1][1],glReferenceClip[2][1],glReferenceClip[3][1])*p.y;
    preciseClip=preciseClip+float4(glReferenceClip[0][0],glReferenceClip[1][0],glReferenceClip[2][0],glReferenceClip[3][0])*p.x;
    output.glStageReference=productionWaterReferenceFromGL(glClip);
    precise float3 preciseReference=preciseClip.xyz+float3(0,0,.2);
    output.preciseStageReference=preciseReference;
    // Cancels the common perspective denominator analytically. Keep original
    // GL clip z and inverse w separate so .2 is applied AFTER interpolation.
    output.glStageLinear=float4(glClip.xyz,1)/glClip.w;
    output.preciseStageLinear=float4(preciseClip.xyz,1)/preciseClip.w;
#endif
    if(opticsEye.w>.5) {
        output.normal=mul(normalTransform,float4(0,0,1,0));
        p.xy=productionWaterWavePosition(p,opticsEye.xyz); }
    output.bigWave=p.xy*.04+waveDirection1*phaseTime*.055;
    output.littleWave.xy=p.xy*float2(.45,.9)+waveDirection2*phaseTime*.13;
    output.littleWave.zw=p.xy*float2(.1,.2)+waveDirection1*phaseTime*.1;
#ifdef WATER_WAVE_INTERPOLATION
    output.waveLinear0=float4(output.bigWave,output.littleWave.xy)/output.position.w;
    output.waveLinear1=float4(output.littleWave.zw,1,0)/output.position.w;
#endif
    return output; }
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1; float4 normal:SV_Target2;
#ifdef WATER_TERMS
    float4 termRefraction:SV_Target3; float4 termDirect:SV_Target4; float4 termReflection:SV_Target5;
    float4 termDirectFactors:SV_Target6;
    float4 termHighlight:SV_Target7;
#endif
};
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow((value+0.055)/1.055,2.4),step(0.04045,value)); }
float4 probeF4(uint base,int index) { return asfloat(probeVolume.Load4(base+index*16)); }
int4 probeI4(uint base,int index) { return asint(probeVolume.Load4(base+index*16)); }
float4 probeBoxPoint(int index,float3 position) {
    uint base=index*64; float4 c0=asfloat(probeVolume.Load4(base));
    float4 c1=asfloat(probeVolume.Load4(base+16));
    float4 c2=asfloat(probeVolume.Load4(base+32));
    float4 c3=asfloat(probeVolume.Load4(base+48));
    return c0*position.x+c1*position.y+c2*position.z+c3; }
bool probeContains(int index,float3 position,inout bool sampleAutomatic) {
    int4 identity=probeI4(24576,index);
    if(identity.w<0) { float3 local=probeBoxPoint(index,position).xyz;
        if(any(abs(local)>1)) return false; sampleAutomatic=false; return true; }
    if(identity.w==0 && !sampleAutomatic) return false;
    float4 sphere=probeF4(16384,index); float3 delta=position-sphere.xyz;
    return dot(delta,delta)<=sphere.w*sphere.w; }
float probeWeight(int index,float3 position,out float distanceWeight) {
    int4 identity=probeI4(24576,index);
    if(identity.w<0) { float3 local=probeBoxPoint(index,position).xyz;
        float weight=max(1-max(abs(local.x),max(abs(local.y),abs(local.z))),.001);
        distanceWeight=weight; return weight; }
    float4 sphere=probeF4(16384,index); float4 parameters=probeF4(20480,index);
    float halfRadius=sphere.w*.5; float distance=max(length(position-sphere.xyz),.001);
    float attenuation=1-max(distance-halfRadius,0)/max(sphere.w-halfRadius,.001);
    float weight=parameters.z/distance; distanceWeight=weight*attenuation*max(sphere.w,1)*4;
    return weight*attenuation; }
float safeProbeDivide(float numerator,float denominator) {
    if(abs(denominator)>1e-6) return numerator/denominator;
    return numerator>=0 ? 1e20 : -1e20; }
float3 probeParallaxDirection(int index,float3 position,float3 direction,float boxScale) {
    int4 identity=probeI4(24576,index); float4 sphere=probeF4(16384,index);
    float3 intersection=position;
    if(identity.w<0) {
        uint base=index*64; float4 c0=asfloat(probeVolume.Load4(base));
        float4 c1=asfloat(probeVolume.Load4(base+16));
        float4 c2=asfloat(probeVolume.Load4(base+32));
        float3 localPosition=probeBoxPoint(index,position).xyz;
        float3 localDirection=c0.xyz*direction.x+c1.xyz*direction.y+c2.xyz*direction.z;
        float3 first=float3(safeProbeDivide(boxScale-localPosition.x,localDirection.x),
            safeProbeDivide(boxScale-localPosition.y,localDirection.y),
            safeProbeDivide(boxScale-localPosition.z,localDirection.z));
        float3 second=float3(safeProbeDivide(-boxScale-localPosition.x,localDirection.x),
            safeProbeDivide(-boxScale-localPosition.y,localDirection.y),
            safeProbeDivide(-boxScale-localPosition.z,localDirection.z));
        float3 furthest=max(first,second);
        float distance=min(furthest.x,min(furthest.y,furthest.z));
        intersection=position+direction*distance;
    } else {
        float3 toCenter=sphere.xyz-position; float projected=dot(toCenter,direction);
        float perpendicular2=dot(toCenter,toCenter)-projected*projected;
        float radius2=identity.w<1 ? 16777216 : sphere.w*sphere.w;
        intersection=position+direction*(projected+sqrt(max(radius2-perpendicular2,0)));
    }
    float3 centered=intersection-sphere.xyz;
    return float3(dot(lightingEnvironment0.xyz,centered),
        dot(lightingEnvironment1.xyz,centered),dot(lightingEnvironment2.xyz,centered)); }
int waterProbeNeighbor(int block,int index) {
    return asint(probeVolume.Load(28672+block*16+index*4)); }
)"+nativeWaterSelectionShader()+R"(
#ifdef WATER_REFLECTION_STAGES
cbuffer WaterReflectionConstants:register(b2) { int reflectionPage; };
static float4 waterReflection[5];
static int waterReflectionIds[36];
#endif
float3 sampleSpatialProbes(float3 position,float3 reflected,float3 environmentDirection,
    float3 irradianceDirection,float3 irradianceEnvironmentDirection,float3 ambient,
    float lod,bool parallax,bool includeIrradiance,out float3 irradianceResult) {
    int count=asint(probeVolume.Load4(46080)).x; bool sampleAutomatic=true;
    int selected[34]; int influenceCount=0;
    int bucket=clamp((int)floor(-position.z),0,255);
    int start=clamp(asint(probeVolume.Load(45056+bucket*4)),1,count+1);
    for(int i=start;i<count && influenceCount<32;++i) {
        if(probeContains(i,position,sampleAutomatic)) {
            selected[influenceCount++]=i; int4 identity=probeI4(24576,i);
            if(identity.y!=-1) { for(int n=0;n<identity.z && influenceCount<32;++n) {
                    int neighbor=asint(probeVolume.Load(28672+identity.y*16+n*4));
                    if(probeContains(neighbor,position,sampleAutomatic))
                        selected[influenceCount++]=neighbor; }
                break; }
        }
    }
    if(sampleAutomatic && influenceCount<32) selected[influenceCount++]=0;
    if(opticsControls.z>.5) {
        influenceCount=productionWaterSelectProbes(position,count,start,(int)opticsControls.w,selected);
        sampleAutomatic=true; }
#ifdef WATER_REFLECTION_STAGES
    waterReflection[0]=float4(position,lod);
    waterReflection[1]=float4(reflected,influenceCount);
    for(int slot=0;slot<36;++slot) waterReflectionIds[slot]=-1;
    for(int slot=0;slot<34;++slot) if(slot<influenceCount) waterReflectionIds[slot]=selected[slot];
#endif
    float3 colors[2]; colors[0]=0; colors[1]=0;
    float3 irradianceColors[2]; irradianceColors[0]=0; irradianceColors[1]=0;
    float weights[2]; weights[0]=0; weights[1]=0;
    float distanceWeights[2]; distanceWeights[0]=0; distanceWeights[1]=0;
    for(int s=0;s<influenceCount;++s) { int i=selected[s]; int4 identity=probeI4(24576,i);
        int priority=min(abs(identity.w),1); if(priority==0 && !sampleAutomatic) continue;
        float distanceWeight=0; float weight=probeWeight(i,position,distanceWeight);
        // Production tapRefMap leaves the caller's zero distance weight for boxes.
        if(opticsControls.z>.5 && identity.w<0) distanceWeight=0;
        float scale=probeF4(20480,i).y;
        float3 direction=parallax ? probeParallaxDirection(i,position,reflected,1) : environmentDirection;
        float3 radiance=identity.x<0 ? defaultRadiance.SampleLevel(sceneSampler,direction,lod).rgb :
            localRadiance.SampleLevel(sceneSampler,float4(direction,identity.x),lod).rgb;
        colors[priority]+=max(float3(0,0,0),radiance)*scale*weight;
        if(includeIrradiance) {
            float irradianceScale=probeF4(20480,i).x;
            float3 irradianceSampleDirection=parallax ?
                probeParallaxDirection(i,position,irradianceDirection,3) :
                irradianceEnvironmentDirection;
            int irradianceIndex=identity.x<0 ? 0 : identity.x+1;
            float3 irradiance=max(float3(0,0,0),irradianceProbes.SampleLevel(sceneSampler,
                float4(irradianceSampleDirection,irradianceIndex),0).rgb)*irradianceScale;
            irradiance=lerp(ambient,irradiance,min(irradianceScale,1));
            irradianceColors[priority]+=irradiance*weight;
        }
        weights[priority]+=weight; distanceWeights[priority]+=distanceWeight; }
#ifdef WATER_REFLECTION_STAGES
    waterReflection[2]=float4(weights[0],weights[1],distanceWeights[0],distanceWeights[1]);
#endif
    if(sampleAutomatic && weights[0]>0) { colors[0]/=weights[0];
        if(includeIrradiance) irradianceColors[0]/=weights[0];
        if(weights[1]>0) { colors[1]/=weights[1];
            if(includeIrradiance) irradianceColors[1]/=weights[1];
            float blend=min(distanceWeights[1],1);
            colors[1]=lerp(colors[0],colors[1],blend);
            irradianceColors[1]=lerp(irradianceColors[0],irradianceColors[1],blend);
            colors[0]=0; irradianceColors[0]=0; } }
    else if(weights[1]>0) { colors[1]/=weights[1];
        if(includeIrradiance) irradianceColors[1]/=weights[1];
        colors[0]=0; irradianceColors[0]=0; }
    irradianceResult=irradianceColors[0]+irradianceColors[1];
#ifdef WATER_REFLECTION_STAGES
    waterReflection[3]=float4(colors[0]+colors[1],sampleAutomatic?1:0);
#endif
    return colors[0]+colors[1]; }
)" + R"(
static const float2 shadowPoisson16[16]={
    float2(-.94201624,-.39906216),float2(.94558609,-.76890725),
    float2(-.09418410,-.92938870),float2(.34495938,.29387760),
    float2(-.91588581,.45771432),float2(-.81544232,-.87912464),
    float2(-.38277543,.27676845),float2(.97484398,.75648379),
    float2(.44323325,-.97511554),float2(.53742981,-.47373420),
    float2(-.26496911,-.41893023),float2(.79197514,.19090188),
    float2(-.24188840,.99706507),float2(-.81409955,.91437590),
    float2(.19984126,.78641367),float2(.14383161,-.14100790)};
float compareShadow(int cascade,float2 uv,float reference) {
    // Imported GL rows retain their original bottom-up orientation. Native
    // caster maps use D3D top-left raster rows; flip each fully offset tap.
    if(shadowMapControls.x>.5) { uv.y=1-uv.y; reference=saturate(reference); }
    if(cascade==0) return shadowMap0.SampleCmpLevelZero(shadowSampler,uv,reference);
    if(cascade==1) return shadowMap1.SampleCmpLevelZero(shadowSampler,uv,reference);
    if(cascade==2) return shadowMap2.SampleCmpLevelZero(shadowSampler,uv,reference);
    return shadowMap3.SampleCmpLevelZero(shadowSampler,uv,reference); }
#ifdef WATER_SHADOW_INPUTS
static float4 waterShadowInputs[5];
#endif
#ifdef WATER_SHADOW_REFERENCE
static float2 waterRotationReferenceUv;
static float waterRotationReferenceAngle;
#endif
float pcfDirectionalShadow(int cascade,float3 normal,float4 coordinate,float biasMultiplier,
    float filterScale,float2 screenUv,float3 lightDirection) {
    coordinate.xyz/=coordinate.w; coordinate.z+=shadowControls0.z*biasMultiplier;
    float2 resolution=max(shadowControls0.xy,float2(1,1));
    if(shadowControls1.z>.5) {
        float nDotL=max(dot(normal,lightDirection),.001);
        float slope=sqrt(max(1-nDotL*nDotL,0))/nDotL;
        float reference=coordinate.z-clamp(slope,0,2.5)*(1/resolution.x*.75);
        float2 inverseResolution=(1.25*clamp(shadowControls1.x,.2,2.5)*filterScale)/resolution;
#ifdef WATER_SHADOW_REFERENCE
        float2 rotationUv=waterRotationReferenceUv;
#else
        float2 rotationUv=screenUv;
#endif
        float angle=frac(52.9829189*frac(dot(rotationUv*sceneExtent,
            float2(.06711056,.00583715))))*6.2831853;
#ifdef WATER_SHADOW_REFERENCE
        if(cascade==0) waterRotationReferenceAngle=angle;
#endif
        float cosine=cos(angle),sine=sin(angle),result=0;
#ifdef WATER_SHADOW_INPUTS
        if(cascade==0) {
            waterShadowInputs[0]=float4(coordinate.xyz,nDotL);
            waterShadowInputs[1]=float4(slope,clamp(slope,0,2.5)*(1/resolution.x*.75),reference,angle);
            waterShadowInputs[2]=float4(screenUv,screenUv*sceneExtent);
            waterShadowInputs[3]=float4(cosine,sine,inverseResolution);
        }
#endif
        for(int index=0;index<16;++index) {
            float2 poissonPoint=shadowPoisson16[index];
            float2 rotated=float2(poissonPoint.x*cosine-poissonPoint.y*sine,
                poissonPoint.x*sine+poissonPoint.y*cosine);
#ifdef WATER_SHADOW_INPUTS
            float3 tap=float3(coordinate.xy+rotated*inverseResolution,reference);
            result+=compareShadow(cascade,tap.xy,tap.z);
            if(cascade==0 && index==0) waterShadowInputs[4]=float4(tap,0);
#else
            result+=compareShadow(cascade,coordinate.xy+rotated*inverseResolution,reference);
#endif
        }
        return result/16; }
    coordinate.x=floor(coordinate.x*resolution.x+frac(screenUv.y*resolution.y))/resolution.x;
    float result=compareShadow(cascade,coordinate.xy,coordinate.z)*4;
    result+=compareShadow(cascade,coordinate.xy+float2(1.5,.5)/resolution,coordinate.z);
    result+=compareShadow(cascade,coordinate.xy+float2(.5,-1.5)/resolution,coordinate.z);
    result+=compareShadow(cascade,coordinate.xy+float2(-1.5,-.5)/resolution,coordinate.z);
    result+=compareShadow(cascade,coordinate.xy+float2(-.5,1.5)/resolution,coordinate.z);
    return saturate(result*.125); }
float4 transformShadow(int cascade,float4 position) {
    if(cascade==0) return mul(shadowMatrix0,position);
    if(cascade==1) return mul(shadowMatrix1,position);
    if(cascade==2) return mul(shadowMatrix2,position);
    return mul(shadowMatrix3,position); }
float3 reconstructShadowViewPosition(float2 uv,float depth) {
    float4 position=mul(shadowInverseProjection,float4(uv*2-1,depth*2-1,1));
    return position.xyz/position.w; }
float sampleContactShadowNative(float3 position,float3 normal,float3 lightDirection,
    float2 screenUv) {
    float nDotL=saturate(dot(normal,lightDirection)); if(nDotL<=.02) return 1;
    float normalBias=max(.008*(1-nDotL),.004);
    float3 rayOrigin=position+normal*normalBias+lightDirection*.004;
    float contactOcclusion=0;
    float dither=frac(52.9829189*frac(dot(screenUv*sceneExtent,
        float2(.06711056,.00583715))));
    [loop] for(int index=0;index<10;++index) {
        float t=(index+dither)/10;
        float rayDistance=.006+pow(t,1.3)*(.4-.006);
        float3 rayPosition=rayOrigin+lightDirection*rayDistance;
        float4 clip=mul(shadowProjection,float4(rayPosition,1));
        if(clip.w<=.0001) break;
        float2 uv=(clip.xy/clip.w)*.5+.5;
        if(uv.x<.002 || uv.x>.998 || uv.y<.002 || uv.y>.998) break;
        float sceneSample=sampleWaterSceneDepth(uv,0);
        if(sceneSample>=.9999) continue;
        float denominator=2*sceneSample-1+shadowProjection[2][2];
        if(abs(denominator)<.00001) continue;
        // GLSL matrix indexing is [column][row]; its projection_matrix[3][2]
        // is the row-major HLSL element [2][3].
        float sceneZ=-shadowProjection[2][3]/denominator;
        float depthDifference=sceneZ-rayPosition.z;
        float thickness=.02+rayDistance*.1;
        if(depthDifference>.003 && depthDifference<thickness) {
            float3 sceneGeometry=reconstructShadowViewPosition(uv,sceneSample);
            if(dot(sceneGeometry-position,normal)>.006) {
                float geometryDistance=length(sceneGeometry-rayPosition);
                if(geometryDistance<.4) {
                    float depthFalloff=1-smoothstep(.003,thickness,depthDifference);
                    float distanceFalloff=1-smoothstep(.16,.4,rayDistance);
                    float2 borderDistance=min(uv,1-uv);
                    float edgeFade=smoothstep(0,.05,min(borderDistance.x,borderDistance.y));
                    contactOcclusion=max(contactOcclusion,
                        depthFalloff*distanceFalloff*edgeFade);
                    if(contactOcclusion>=.95) break;
                }
            }
        }
    }
    return saturate(1-contactOcclusion); }
#ifdef WATER_SHADOW_STAGES
static float4 waterShadowReceiver,waterShadowNormal,waterShadowWeights,waterShadowPcf,waterShadowScreen;
float waterShadowObserve(int cascade,float value,float weight) {
    waterShadowWeights[cascade]=weight; waterShadowPcf[cascade]=value; return value; }
#define WATER_SHADOW_OBSERVE(c,v,w) waterShadowObserve(c,v,w)
#else
#define WATER_SHADOW_OBSERVE(c,v,w) (v)
#endif
float sampleDirectionalShadowNative(float3 position,float3 normal,float2 screenUv,
    bool includeContact) {
#ifdef WATER_SHADOW_STAGES
    waterShadowReceiver=float4(position,0); waterShadowNormal=float4(normal,shadowControls1.z>.5?1:0);
    waterShadowWeights=0; waterShadowPcf=-1; waterShadowScreen=float4(screenUv,1,1);
#endif
#ifdef WATER_SHADOW_INPUTS
    for(int plane=0;plane<5;++plane) waterShadowInputs[plane]=0;
#endif
    if(shadowControls1.w<.5) return 1;
    float3 lightDirection=normalize(shadowSun.w>.5?shadowSun.xyz:shadowMoon.xyz);
    float directional=max(0,dot(normal,lightDirection));
#ifdef WATER_SHADOW_STAGES
    waterShadowReceiver.w=saturate(directional);
#endif
    float shadow=1;
    // Disabled native generations retain four cleared maps, but their captured
    // source allocation/clip metadata may be stale. Keep directional visibility
    // neutral without evaluating those transforms; contact remains independent.
    if(shadowMapControls.x<.5 || shadowMapControls.y>.5) {
    float3 shadowPosition=position+lightDirection*(1-directional)*shadowControls0.w*2;
    float4 position4=float4(shadowPosition,1);
    if(position4.z<=-shadowClip.w) return 1;
    float4 nearSplit=shadowClip*-.75,farSplit=shadowClip*-1.25;
    float4 transitionDomain=nearSplit-farSplit;
    shadow=0; float weight=0;
    if(position4.z<nearSplit.z) {
        float w=1-max(position4.z-farSplit.z,0)/transitionDomain.z;
        shadow+=WATER_SHADOW_OBSERVE(3,pcfDirectionalShadow(3,normal,transformShadow(3,position4),1,.45,
            screenUv,lightDirection),w)*w; weight+=w;
        shadow+=max((position.z+shadowClip.z)/(shadowClip.z-shadowClip.w)*2-1,0); }
    if(position4.z<nearSplit.y && position4.z>farSplit.z) {
        float w=1-max(position4.z-farSplit.y,0)/transitionDomain.y-
            max(nearSplit.z-position4.z,0)/transitionDomain.z;
        shadow+=WATER_SHADOW_OBSERVE(2,pcfDirectionalShadow(2,normal,transformShadow(2,position4),1,.65,
            screenUv,lightDirection),w)*w; weight+=w; }
    if(position4.z<nearSplit.x && position4.z>farSplit.y) {
        float w=1-max(position4.z-farSplit.x,0)/transitionDomain.x-
            max(nearSplit.y-position4.z,0)/transitionDomain.y;
        shadow+=WATER_SHADOW_OBSERVE(1,pcfDirectionalShadow(1,normal,transformShadow(1,position4),1,.85,
            screenUv,lightDirection),w)*w; weight+=w; }
    if(position4.z>farSplit.x) {
        float w=1-max(nearSplit.x-position4.z,0)/transitionDomain.x;
        shadow+=WATER_SHADOW_OBSERVE(0,pcfDirectionalShadow(0,normal,transformShadow(0,position4),1,1,
            screenUv,lightDirection),w)*w; weight+=w; }
    shadow/=max(weight,1e-6);
    }
#ifdef WATER_SHADOW_STAGES
    waterShadowScreen.z=shadow;
#endif
    if(includeContact && shadowControls1.y>.5 && shadow>.05 && -position.z<32 &&
       directional>.001) {
        float fade=saturate((32-(-position.z))*.12);
        float contact=sampleContactShadowNative(position,normal,lightDirection,screenUv);
        shadow=min(shadow,lerp(1,contact,fade));
    }
 #ifdef WATER_SHADOW_STAGES
    waterShadowScreen.w=shadow;
 #endif
    return shadow; }
)" + R"(
PSOut ps(VSOut input
#ifdef WATER_REFERENCE_STAGES
    ,uint primitiveId:SV_PrimitiveID
#endif
    ) { PSOut output;
#ifdef WATER_SHADOW_REFERENCE
    waterRotationReferenceUv=input.rotationReference.xy/input.rotationReference.z*.5+.5;
    waterRotationReferenceAngle=-1;
#endif
#ifdef WATER_TERMS
    output.termRefraction=0; output.termDirect=0; output.termReflection=0;
    output.termDirectFactors=0;
    output.termHighlight=0;
#endif
#ifdef WATER_REFRACTION
    float4 refractionReference=0,refractionWarp=0,refractionDepth=0,refractionFadeGuard=0,refractionDispersion=0;
#endif
#ifdef WATER_RECONSTRUCTION
    float3 referenceNdc=0,warpNdc=0; float2 referenceZW=0,warpZW=0;
#endif
#ifdef WATER_COORDINATES
    float2 coordinateQuotient=0,coordinateReference=0,coordinateNumerator=0,coordinateOffset=0,coordinateUnclamped=0;
    float coordinateDistance=0;
#endif
    float3 a0=normalMap0.Sample(normalSampler0,input.bigWave).xyz*2-1;
    float3 a1=normalMap0.Sample(normalSampler0,input.littleWave.xy).xyz*2-1;
    float3 a2=normalMap0.Sample(normalSampler0,input.littleWave.zw).xyz*2-1;
    if(underwaterFogControls.x>.5) {
        // underWaterF uses the effective single bumpMap with equal wave weights.
        float3 wave=normalize(a0+a1+a2);
        float2 screenUv=input.reference.xy/input.reference.z*.5+.5;
        float mask=sampleWaterSceneExclusion(screenUv,0);
        float2 distorted=lerp(screenUv,screenUv+wave.xy*refScale,mask);
        float4 color=sampleWaterSceneColor(distorted,0);
        // waterFogF NoClip: fog the surface ray even though the surface point
        // is on/above the water plane. Preserve sampled glow alpha verbatim.
        if(underwaterFogControls.y>0) {
            float3 view=input.viewPosition/max(length(input.viewPosition),1e-20);
            float es=-dot(view,underwaterPlane.xyz);
            float e0=max(-underwaterPlane.w,0);
            float safeEs=abs(es)>1e-20?es:(es<0?-1e-20:1e-20);
            float3 intersection=underwaterPlane.w>0?view*underwaterPlane.w/safeEs:0;
            float thickness=max(length(input.viewPosition-intersection),.1);
            float kd=underwaterFogControls.y,ks=underwaterFogControls.z;
            float t1=-kd*pow(.98,ks*e0),t2=kd+ks*es;
            float integral=abs(t2)>1e-6?t1/t2*(pow(.98,t2*thickness)-1):t1*log(.98)*thickness;
            float scattered=pow(saturate(integral),1.0/1.7);
            float transmitted=pow(.98,thickness*kd);
            float3 fog=underwaterFogColor.rgb,low=fog/12.92,high=pow((fog+.055)/1.055,2.4);
            float3 fogLinear=float3(fog.r<=.04045?low.r:high.r,
                fog.g<=.04045?low.g:high.g,fog.b<=.04045?low.b:high.b);
            color.rgb=color.rgb*transmitted+fogLinear*scattered;
        }
        output.diffuse=max(color,0);
        // This independent raster coverage must not be inferred from glow alpha.
        output.specular=float4(1,0,0,0); output.normal=0;
        return output;
    }
    float3 b0=normalMap1.Sample(normalSampler1,input.bigWave).xyz*2-1;
    float3 b1=normalMap1.Sample(normalSampler1,input.littleWave.xy).xyz*2-1;
    float3 b2=normalMap1.Sample(normalSampler1,input.littleWave.zw).xyz*2-1;
    float3 wave1=lerp(a0,b0,blendFactor); float3 wave2=lerp(a1,b1,blendFactor);
    float3 wave3=lerp(a2,b2,blendFactor);
    float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;
    float3 wave=normalize(waveRaw);
    float3 n=normalize(input.normal+float3(wave.xy*.35,wave.z*.15));
    bool productionOptics=opticsEye.w>.5;
    float3 iblNormal=n;
    if(productionOptics) {
        n=productionWaterNormal(wave,input.normal,input.tangent);
        float3 scaled=waveRaw*normalScale; scaled.z*=2;
        iblNormal=productionWaterNormal(normalize(scaled),input.normal,input.tangent); }
    float f=sqrt(max(8*n.z+8,.001));
    float4 waveDiagnostic=float4(wave*.5+.5,1);
    if(inputMode>.5) {
        int2 maximum=max(int2(sceneExtent)-1,int2(0,0));
        int2 pixel=clamp(int2(input.position.xy),0,maximum);
#ifndef WATER_NATIVE_SCENE
        pixel.y=maximum.y-pixel.y;
#endif
        float4 color=sceneColor.Load(int3(pixel,0));
        float depth=sceneDepth.Load(int3(pixel,0));
        float excluded=exclusionMask.Load(int3(pixel,0));
        if(inputMode>1.5) {
            float2 screenUv=float2(input.position.x/sceneExtent.x,1-input.position.y/sceneExtent.y);
#ifdef WATER_COORDINATES
            if(productionOptics) { coordinateQuotient=input.reference.xy/input.reference.z;
                screenUv=coordinateQuotient*.5+.5; }
            coordinateReference=screenUv;
#else
            if(productionOptics) screenUv=input.reference.xy/input.reference.z*.5+.5;
#endif
            float distanceToEye=length(input.viewPosition);
#ifdef WATER_COORDINATES
            coordinateDistance=distanceToEye;
#endif
            float2 distorted=clamp(screenUv+waveRaw.xy*3*refScale/max(sqrt(distanceToEye),1)*2,
                float2(0,0),float2(.999,.999));
#ifdef WATER_REFRACTION
            refractionReference=float4(screenUv,distorted);
#endif
            float mask=sampleWaterSceneExclusion(screenUv,0);
            float fade=mask;
            float sceneRefZ=input.viewPosition.z;
            if(productionOptics) {
                float3 refPosition=productionWaterReconstruct(screenUv,
                    sampleWaterSceneDepth(screenUv,0),shadowInverseProjection
#ifdef WATER_RECONSTRUCTION
                    ,referenceNdc,referenceZW
#endif
                    );
                sceneRefZ=refPosition.z;
                fade=productionWaterFade(input.viewPosition.z,refPosition.z,mask,opticsControls.x>.5);
#ifdef WATER_REFRACTION
                refractionDepth.xy=float2(sampleWaterSceneDepth(screenUv,0),refPosition.z);
#endif
            }
            distorted=lerp(screenUv,distorted,saturate(mask*10));
            if(productionOptics) {
#ifdef WATER_REFRACTION
                distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade,refractionReference.zw);
#else
                distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade
#ifdef WATER_COORDINATES
                    ,coordinateNumerator,coordinateOffset,coordinateUnclamped
#endif
                    );
#endif
                float3 refPosition=productionWaterReconstruct(distorted,
                    sampleWaterSceneDepth(distorted,0),shadowInverseProjection
#ifdef WATER_RECONSTRUCTION
                    ,warpNdc,warpZW
#endif
                    );
#ifdef WATER_REFRACTION
                refractionWarp.xy=distorted;
                refractionDepth.zw=float2(sampleWaterSceneDepth(distorted,0),refPosition.z);
#endif
                float decisionWaterZ=input.viewPosition.z;
                float decisionWarpZ=refPosition.z;
#ifdef WATER_GUARD_CONTROL
                // Diagnostic single-pixel control. No other water expression
                // consumes the literal: in particular shoreline fade is original.
#ifdef WATER_DEPTH_UV_GUARD_CONTROL
                // Native owned texture/sampler/projection; only guard lookup
                // uses literal UV. RGB UV, water Z, fade and .05 stay original.
                float guardDepth=sampleWaterSceneDepth(guardUv,0);
                decisionWarpZ=productionWaterReconstruct(guardUv,guardDepth,shadowInverseProjection).z;
                refractionDepth.zw=float2(guardDepth,decisionWarpZ);
#elif defined(WATER_WARP_GUARD_CONTROL)
                decisionWarpZ=guardWaterZ;
                refractionDepth.w=decisionWarpZ;
#else
                decisionWaterZ=guardWaterZ;
#endif
#endif
#ifdef WATER_REFRACTION
                refractionFadeGuard=float4(decisionWaterZ,fade,mask,
                    decisionWaterZ<decisionWarpZ-.05?2:1);
#endif
                distorted=productionWaterDepthGuard(screenUv,distorted,decisionWaterZ,decisionWarpZ); }
            float2 dispersion=distorted-screenUv;
#ifdef WATER_REFRACTION
            refractionWarp.zw=distorted;
            refractionDispersion=float4(distorted+dispersion*.08,distorted-dispersion*.08);
#endif
            float3 refracted=float3(
                sampleWaterSceneColor(distorted+dispersion*.08,0).r,
                sampleWaterSceneColor(distorted,0).g,
                sampleWaterSceneColor(distorted-dispersion*.08,0).b);
            float3 viewVector=normalize(input.viewPosition);
            float3 factors=max(float3(0,0,0),float3(dot(viewVector,wave1),
                dot(viewVector,(wave2+wave3)*.5),dot(viewVector,wave3))*fresnelScale+fresnelOffset);
            factors*=factors; float fresnel=saturate(factors.x+factors.y+factors.z);
            float radianceFactor=1;
            if(productionOptics) {
                float2 df=productionWaterFresnel(normalize(input.worldView),wave1,wave2,wave3,
                    waveRaw,fresnelScale,fresnelOffset);
                fresnel=min(1,df.x); radianceFactor=df.y; }
            if(pbrFresnel>.5) { float cosine=saturate(abs(dot(n,-viewVector)));
                fresnel=.0203+(1-.0203)*pow(1-cosine,5); }
            if(productionOptics && pbrFresnel>.5)
                fresnel=productionWaterSchlick(iblNormal,viewVector);
            output.diffuse=float4(refracted*(1-fresnel),1);
#ifdef WATER_TERMS
            output.termRefraction=float4(refracted,min(1,fade*60));
            output.termDirect.w=fresnel;
            output.termReflection.w=radianceFactor;
#endif
            output.specular=float4(sampleWaterSceneDepth(distorted,0),mask,fresnel,1);
            if(inputMode>2.5) {
                float3 light=normalize(lightingLightDirection.xyz);
                float noLight=saturate(dot(n,light));
                float aboveHorizon=1/max(1e-6,lightingLightNorm.y);
                float3 attenuation=(lightingBlueDensity.xyz+lightingAtmosphere.x*.25)*
                    (lightingAtmosphere.y*lightingAtmosphere.z);
                float3 sunlit=lightingSunlight.rgb*exp(-attenuation*aboveHorizon);
                if(lightingSunlight.w>.5) sunlit=srgbToLinear(sunlit)*1.35;
                sunlit*=lightingLightNorm.w;
                float3 viewDirection=-normalize(input.viewPosition);
                float3 halfDirection=normalize(viewDirection+light);
                float roughness=saturate(lightingAtmosphere.w);
                float exponent=lerp(128,8,roughness);
                float lobe=pow(saturate(dot(n,halfDirection)),exponent);
                float highlight=(.0203+(1-.0203)*lobe)*noLight;
                float3 punctual=max(float3(0,0,0),lightingSpecular.rgb)*sunlit*highlight*
                    lightingLightDirection.w;
                float3 productionAmbient=0;
                if(opticsControls.y>.5) {
                    float3 productionSunlit,productionAtten;
                    productionWaterAtmosphere(input.viewPosition,waveRaw,input.varyingLight,
                        lightingSunlight.rgb,lightingAmbient.rgb,lightingBlueDensity.xyz,
                        lightingAtmosphere.x,lightingAtmosphere.y,productionAtmosphere.x,
                        lightingAtmosphere.z,lightingLightNorm.y,lightingBlueDensity.w,
                        lightingSunlight.w,lightingLightNorm.w,lightingSpecular.w,
                        productionSunlit,productionAmbient,productionAtten);
                    float3 up=productionWaterNormal(float3(0,0,1),input.normal,input.tangent);
                    float3 directNormal=productionWaterDirectNormal(n,up,viewVector,distanceToEye);
                    float3 directLight=productionWaterNormal(waterLightDirection.xyz,input.normal,input.tangent);
                    punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),
                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*
                        productionSunlit*productionAtten;
#ifdef WATER_TERMS
                    output.termHighlight=float4(directNormal,
                        productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),
                            lightingAtmosphere.w,directNormal,-viewVector,directLight).r);
#endif
                }
#ifdef WATER_TERMS
                output.termDirectFactors=float4(punctual,1);
#endif
                if(inputMode>8.5 && inputMode<10.5) {
                    float directionalShadow=sampleDirectionalShadowNative(input.viewPosition,n,screenUv,
                        inputMode>9.5);
                    punctual*=directionalShadow;
#ifdef WATER_TERMS
                    output.termDirectFactors.w=directionalShadow;
#endif
                }
                output.diffuse.rgb+=punctual;
#ifdef WATER_TERMS
                output.termDirect.rgb=punctual;
#endif
                output.specular.b+=max(punctual.r,max(punctual.g,punctual.b));
                if(inputMode>3.5) {
                    float3 incident=normalize(input.viewPosition);
                    float3 reflected=reflect(incident,iblNormal);
                    float3 environmentDirection=float3(dot(lightingEnvironment0.xyz,reflected),
                        dot(lightingEnvironment1.xyz,reflected),dot(lightingEnvironment2.xyz,reflected));
                    float lod=roughness*max(0,lightingEnvironment0.w);
                    if(opticsControls.z>.5)
                        lod=lightingAtmosphere.w*lightingEnvironment0.w;
                    float3 radiance=max(float3(0,0,0),
                        defaultRadiance.SampleLevel(sceneSampler,environmentDirection,lod).rgb);
                    if(inputMode>4.5) radiance=max(float3(0,0,0),
                        localRadiance.SampleLevel(sceneSampler,float4(environmentDirection,0),lod).rgb);
                    float3 irradiance=0;
                    if(inputMode>5.5) {
                        float3 irradianceEnvironmentDirection=float3(
                            dot(lightingEnvironment0.xyz,iblNormal),dot(lightingEnvironment1.xyz,iblNormal),
                            dot(lightingEnvironment2.xyz,iblNormal));
                        float3 ambient=max(float3(0,0,0),lightingAmbient.rgb)*lightingSpecular.w;
                        if(opticsControls.y>.5) ambient=productionAmbient;
                        radiance=sampleSpatialProbes(input.viewPosition,reflected,
                            environmentDirection,iblNormal,irradianceEnvironmentDirection,ambient,lod,
                            inputMode>6.5,inputMode>7.5 &&
                                (opticsControls.z<.5 || lightingSunlight.w<.5),irradiance);
                        if(opticsControls.z>.5 && lightingSunlight.w>=.5) irradiance=ambient;
                    }
                    float probeScale=max(0,lightingEnvironment1.w);
                    float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;
                    output.diffuse.rgb+=reflectedLight;
#ifdef WATER_TERMS
                    output.termReflection.rgb=reflectedLight;
#endif
                    output.specular.b+=max(reflectedLight.r,max(reflectedLight.g,reflectedLight.b));
                    if(inputMode>7.5)
                        output.specular.b+=max(irradiance.r,max(irradiance.g,irradiance.b))*.001;
                }
            }
            if(productionOptics)
                output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));
            if(productionOptics) {
                const bool waterBehindScene=input.viewPosition.z<sceneRefZ-.005;
#ifdef WATER_RASTER_COVERAGE
                // A produced fragment carries raster coverage. The native
                // composer tests its actual depth against the shared scene;
                // the shifted optical lookup only controls RGB refraction.
                output.diffuse.a=1.f;
#elif defined(WATER_RESOLVED_COVERAGE)
                output.diffuse.a=waterBehindScene?0.f:1.f;
#else
                output.diffuse.a=waterBehindScene?0.f:min(1.f,fade*60);
#endif
            }
        } else {
            output.diffuse=float4(lerp(color.rgb,waveDiagnostic.rgb,.25*(1-saturate(excluded))),1);
            output.specular=float4(depth,excluded,0,1);
        }
    } else { output.diffuse=waveDiagnostic; output.specular=0; }
    output.normal=float4(n.xy/f+.5,0,.34);
)" + R"(
#ifdef WATER_WAVES
    // Separate diagnostic pass: overwrite only the five private extra planes.
    // The original three outputs retain their production equations.
    float3 waveUp=productionWaterNormal(float3(0,0,1),input.normal,input.tangent);
    float waveVdu=saturate(-dot(normalize(input.viewPosition),waveUp)*2);
    output.termRefraction=float4(input.bigWave,input.littleWave.xy);
    output.termDirect=float4(input.littleWave.zw,input.viewPosition.xy);
    output.termReflection=float4(wave1,input.viewPosition.z);
    output.termDirectFactors=float4(wave2,waveVdu);
    output.termHighlight=float4(wave3,max(length(input.viewPosition),5));
#endif
#ifdef WATER_SAMPLING
    // dy is flipped into the GL bottom-left coordinate convention. LOD
    // queries themselves use the native implicit raster derivatives.
    output.termRefraction=float4(ddx(input.bigWave),-ddy(input.bigWave));
    output.termDirect=float4(ddx(input.littleWave.xy),-ddy(input.littleWave.xy));
    output.termReflection=float4(ddx(input.littleWave.zw),-ddy(input.littleWave.zw));
    output.termDirectFactors=float4(
        normalMap0.CalculateLevelOfDetail(normalSampler0,input.bigWave),
        normalMap0.CalculateLevelOfDetailUnclamped(normalSampler0,input.bigWave),
        normalMap0.CalculateLevelOfDetail(normalSampler0,input.littleWave.xy),
        normalMap0.CalculateLevelOfDetailUnclamped(normalSampler0,input.littleWave.xy));
    output.termHighlight=float4(
        normalMap0.CalculateLevelOfDetail(normalSampler0,input.littleWave.zw),
        normalMap0.CalculateLevelOfDetailUnclamped(normalSampler0,input.littleWave.zw),1,0);
#endif
#ifdef WATER_REFRACTION
    output.termRefraction=refractionReference;
    output.termDirect=refractionWarp;
    output.termReflection=refractionDepth;
    output.termDirectFactors=refractionFadeGuard;
    output.termHighlight=refractionDispersion;
#endif
#ifdef WATER_RECONSTRUCTION
    output.termRefraction=float4(referenceNdc,refractionDepth.y);
    output.termDirect=float4(warpNdc,refractionDepth.w);
    output.termReflection=float4(referenceZW,warpZW);
    output.termDirectFactors=float4(input.reference,input.viewPosition.z);
    output.termHighlight=float4(input.viewPosition,1);
#endif
#ifdef WATER_COORDINATES
    output.termRefraction=float4(input.reference,coordinateDistance);
    output.termDirect=float4(coordinateQuotient,coordinateReference);
    output.termReflection=float4(waveRaw,sqrt(coordinateDistance));
    output.termDirectFactors=float4(coordinateNumerator,coordinateOffset);
    output.termHighlight=float4(coordinateUnclamped,1,0);
#endif
#ifdef WATER_SHADOW_STAGES
    output.termRefraction=waterShadowReceiver;
    output.termDirect=waterShadowNormal;
    output.termReflection=waterShadowWeights;
    output.termDirectFactors=waterShadowPcf;
    output.termHighlight=waterShadowScreen;
#endif
#ifdef WATER_SHADOW_INPUTS
    output.termRefraction=waterShadowInputs[0];
    output.termDirect=waterShadowInputs[1];
    output.termReflection=waterShadowInputs[2];
    output.termDirectFactors=waterShadowInputs[3];
    output.termHighlight=float4(waterShadowInputs[4].xyz,waterShadowScreen.w);
#endif
#ifdef WATER_SHADOW_REFERENCE
    output.termHighlight=float4(waterRotationReferenceUv,waterRotationReferenceAngle,1);
#endif
)" + R"(
#ifdef WATER_REFERENCE_STAGES
#ifdef WATER_WAVE_INTERPOLATION
#ifndef WATER_OBSERVER_EXPORT_MASK
#define WATER_OBSERVER_EXPORT_MASK 31
#endif
#if WATER_OBSERVER_EXPORT_MASK & 1
    output.termRefraction=float4(input.bigWave,input.littleWave.xy);
#endif
#if WATER_OBSERVER_EXPORT_MASK & 2
#ifndef WATER_OBSERVER_WAVE1_COMPONENTS
#define WATER_OBSERVER_WAVE1_COMPONENTS 3
#endif
    // Private split/constant controls keep the same MRT/VS interface. Zero
    // components are literal zero, not the original computed direct-light term.
#if WATER_OBSERVER_WAVE1_COMPONENTS == 0
    output.termDirect=float4(0,0,0,0);
#elif WATER_OBSERVER_WAVE1_COMPONENTS == 1
    output.termDirect=float4(input.littleWave.zw,0,0);
#elif WATER_OBSERVER_WAVE1_COMPONENTS == 2
    output.termDirect=float4(0,0,float(primitiveBase+primitiveId+1),float(primitiveDraw+1));
#else
    output.termDirect=float4(input.littleWave.zw,float(primitiveBase+primitiveId+1),float(primitiveDraw+1));
#endif
#endif
#if WATER_OBSERVER_EXPORT_MASK & 4
    output.termReflection=input.waveLinear0;
#endif
#if WATER_OBSERVER_EXPORT_MASK & 8
    // Export shader reciprocal separately from raw PS position W. It is a
    // GPU division, not a CPU conversion or an original hidden denominator.
    output.termDirectFactors=float4(input.waveLinear1.xyz,1/input.position.w);
#endif
#if WATER_OBSERVER_EXPORT_MASK & 16
    output.termHighlight=float4(input.reference,input.position.w);
#endif
#else
    float2 glUv=input.glStageReference.xy/input.glStageReference.z*.5+.5;
    float2 preciseUv=input.preciseStageReference.xy/input.preciseStageReference.z*.5+.5;
    float2 linearUv=input.glStageLinear.xy/(input.glStageLinear.z+.2*input.glStageLinear.w)*.5+.5;
    float2 preciseLinearUv=input.preciseStageLinear.xy/(input.preciseStageLinear.z+.2*input.preciseStageLinear.w)*.5+.5;
    // Exact bounded integer encodings; zero stays the uncovered clear value.
    output.termRefraction=float4(input.reference,float(primitiveBase+primitiveId+1));
    output.termDirect=float4(input.glStageReference,float(primitiveDraw+1));
    // Raw hardware PS position W (reciprocal of interpolated 1/w in D3D),
    // NOT gl_FragCoord.w. Preserve the raw value; normalize only offline.
    output.termReflection=float4(input.preciseStageReference,input.position.w);
    output.termDirectFactors=float4(glUv,preciseUv);
    output.termHighlight=float4(linearUv,preciseLinearUv);
#endif
#endif
#ifdef WATER_REFLECTION_STAGES
    waterReflection[4]=output.termReflection;
    if(reflectionPage>=0) {
        for(int plane=0;plane<5;++plane) {
            int start=reflectionPage*20+plane*4;
            waterReflection[plane]=float4(start<36?waterReflectionIds[start]:-1,
                start+1<36?waterReflectionIds[start+1]:-1,
                start+2<36?waterReflectionIds[start+2]:-1,
                start+3<36?waterReflectionIds[start+3]:-1);
        }
    }
    output.termRefraction=waterReflection[0]; output.termDirect=waterReflection[1];
    output.termReflection=waterReflection[2]; output.termDirectFactors=waterReflection[3];
    output.termHighlight=waterReflection[4];
#endif
    return output; }
)";
    return shader.c_str();
}

// Original factors retain both blobs; export groups compile only a private PS,
// once per owner, always with the same retained observer VS/root.
enum class WaterObserverIsolation { None, ConstantDelivery, VertexInterface,
    PixelNoExports, PixelWaveOwnership, PixelLinear, PixelReference,
    PixelFull, PixelWaveLinear, PixelWaveReference, PixelLinearReference,
    PixelWaveLinearOmitWave0, PixelWaveLinearOmitWave1Ownership,
    PixelWaveLinearOmitLinear0, PixelWaveLinearOmitLinear1Reciprocal,
    PixelWave1OwnershipLinear0, PixelWave1Ownership, PixelLinear0,
    PixelWave1UvLinear0, PixelOwnershipLinear0, PixelConstantZeroLinear0,
    PixelPreciseComputed, PixelPreciseConstantZeroLinear0,
    PixelPreciseWaveComputed, PixelPreciseWaveConstantZeroLinear0,
    PixelPreciseNormalizedWaveComputed, PixelPreciseNormalizedWaveConstantZeroLinear0,
    PixelPreciseSurfaceNormalComputed, PixelPreciseSurfaceNormalConstantZeroLinear0,
    PixelPreciseViewVectorComputed, PixelPreciseViewVectorConstantZeroLinear0,
    PixelPreciseWorldViewComputed, PixelPreciseWorldViewConstantZeroLinear0,
    PixelOutputFieldOrderComputed, PixelOutputFieldOrderConstantZeroLinear0,
    PixelNormalGradientComputed, PixelNormalGradientConstantZeroLinear0,
    PixelNormalSamplePreciseComputed, PixelNormalSamplePreciseConstantZeroLinear0,
    PixelShorelineMadComputed, PixelShorelineMadConstantZeroLinear0,
    PixelDirectProductComputed, PixelDirectProductConstantZeroLinear0,
    PixelReflectionProductComputed, PixelReflectionProductConstantZeroLinear0,
    PixelDirectContributionZero, PixelReflectionContributionZero };
inline constexpr unsigned waterObserverExistingIsolationCount=20;
inline constexpr unsigned waterObserverIsolationCount=46;
inline bool waterObserverDirectProduct(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelDirectProductComputed ||
        mode==WaterObserverIsolation::PixelDirectProductConstantZeroLinear0;
}
inline bool waterObserverReflectionProduct(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelReflectionProductComputed ||
        mode==WaterObserverIsolation::PixelReflectionProductConstantZeroLinear0;
}
inline bool waterObserverLightProduct(WaterObserverIsolation mode) {
    return waterObserverDirectProduct(mode) || waterObserverReflectionProduct(mode) ||
        mode==WaterObserverIsolation::PixelDirectContributionZero ||
        mode==WaterObserverIsolation::PixelReflectionContributionZero;
}
// Private, atomic one-assignment policies. Product grouping is measured rather
// than assumed FP32-equivalent. Contribution negatives are not render settings.
inline bool waterObserverLightProductSource(const char* source,WaterObserverIsolation mode,std::string& result) {
    result.clear();
    if(!source || !waterObserverLightProduct(mode)) return false;
    const bool directGroup=waterObserverDirectProduct(mode);
    const bool directZero=mode==WaterObserverIsolation::PixelDirectContributionZero;
    const std::string marker=directGroup?
        "punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
        "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
        "                        productionSunlit*productionAtten;":directZero?
        "output.diffuse.rgb+=punctual;":
        "float3 reflectedLight=radiance*fresnel*probeScale*radianceFactor;";
    const std::string replacement=directGroup?
        "punctual=productionWaterPunctual(productionWaterLinear(lightingSpecular.rgb),\n"
        "                        lightingAtmosphere.w,directNormal,-viewVector,directLight)*\n"
        "                        (productionSunlit*productionAtten);":directZero?
        "punctual=0; output.diffuse.rgb+=punctual;":waterObserverReflectionProduct(mode)?
        "float3 reflectedLight=(radiance*probeScale)*(fresnel*radianceFactor);":
        "float3 reflectedLight=float3(0,0,0);";
    std::string candidate=source;
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
        candidate.find(replacement)!=std::string::npos) return false;
    candidate.replace(position,marker.size(),replacement);
    result=std::move(candidate);
    return true;
}
inline bool waterObserverShorelineMad(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelShorelineMadComputed ||
        mode==WaterObserverIsolation::PixelShorelineMadConstantZeroLinear0;
}
// Private one-assignment source policy only. Defaults remain byte-for-byte
// untouched; DXBC/GPU equivalence and live color differences are measured.
inline bool waterObserverShorelineMadSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));";
    const std::string replacement="output.diffuse.rgb=saturate(mad(output.diffuse.rgb-refracted,min(1,fade*60),refracted));";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
        candidate.find(replacement)!=std::string::npos) return false;
    candidate.replace(position,marker.size(),replacement);
    result=std::move(candidate);
    return true;
}
inline bool waterObserverOutputFieldOrder(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelOutputFieldOrderComputed ||
        mode==WaterObserverIsolation::PixelOutputFieldOrderConstantZeroLinear0;
}
inline bool waterObserverNormalSamplePrecision(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelNormalSamplePreciseComputed ||
        mode==WaterObserverIsolation::PixelNormalSamplePreciseConstantZeroLinear0;
}
// Private six-declaration policy, published only after every unique marker is
// validated. Never qualify the default shader or admit a partial intervention.
inline bool waterObserverNormalSamplePreciseSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::array<const char*,6> names{{"a0","a1","a2","b0","b1","b2"}};
    for(const auto* name:names) {
        const std::string marker=std::string("float3 ")+name+"=normalMap";
        const auto position=candidate.find(marker);
        if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
            candidate.find("precise "+marker)!=std::string::npos) return false;
        candidate.insert(position,"precise ");
    }
    result=std::move(candidate);
    return true;
}
inline bool waterObserverNormalGradients(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelNormalGradientComputed ||
        mode==WaterObserverIsolation::PixelNormalGradientConstantZeroLinear0;
}
// Private sampling-policy copy only. Publish atomically after all six unique
// normal-map calls are replaced; the default shader and export semantics stay
// untouched. Compiler equivalence and live GPU equivalence are separate checks.
inline bool waterObserverNormalGradientSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::array<const char*,3> coordinates{{"input.bigWave","input.littleWave.xy","input.littleWave.zw"}};
    for(unsigned map=0;map<2;++map) for(const auto* coordinate:coordinates) {
        const std::string texture="normalMap"+std::to_string(map);
        const std::string sampler="normalSampler"+std::to_string(map);
        const std::string marker=texture+".Sample("+sampler+","+coordinate+")";
        const auto position=candidate.find(marker);
        if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos) return false;
        const std::string replacement=texture+".SampleGrad("+sampler+","+coordinate+",ddx("+coordinate+"),ddy("+coordinate+"))";
        candidate.replace(position,marker.size(),replacement);
    }
    result=std::move(candidate);
    return true;
}
// Private declaration-order copy; target indices and arithmetic stay unchanged.
// Offline evidence bounds this compiler's delta to late MOV order, not GPU ISA.
inline bool waterObserverOutputFieldOrderSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float4 termDirect:SV_Target4; float4 termReflection:SV_Target5;";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos) return false;
    candidate.replace(position,marker.size(),"float4 termReflection:SV_Target5; float4 termDirect:SV_Target4;");
    result=std::move(candidate);
    return true;
}
inline bool waterObserverPreciseDiffuse(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelPreciseComputed || mode==WaterObserverIsolation::PixelPreciseConstantZeroLinear0;
}
inline bool waterObserverPreciseWaveSum(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelPreciseWaveComputed || mode==WaterObserverIsolation::PixelPreciseWaveConstantZeroLinear0;
}
inline bool waterObserverPreciseNormalizedWave(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelPreciseNormalizedWaveComputed ||
        mode==WaterObserverIsolation::PixelPreciseNormalizedWaveConstantZeroLinear0;
}
inline bool waterObserverPreciseSurfaceNormal(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelPreciseSurfaceNormalComputed ||
        mode==WaterObserverIsolation::PixelPreciseSurfaceNormalConstantZeroLinear0;
}
inline bool waterObserverPreciseViewVector(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelPreciseViewVectorComputed ||
        mode==WaterObserverIsolation::PixelPreciseViewVectorConstantZeroLinear0;
}
inline bool waterObserverPreciseWorldView(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelPreciseWorldViewComputed ||
        mode==WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0;
}
// Private source copies only. The unqualified local has an independent offline
// shape control. Precise adds five annotations but also changes downstream DXBC;
// it is not a one-instruction intervention or a production precision policy.
inline bool waterObserverWorldViewSource(const char* source,bool precise,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float2 df=productionWaterFresnel(normalize(input.worldView),wave1,wave2,wave3,";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos ||
        candidate.find("productionWorldView")!=std::string::npos) return false;
    const std::string replacement=std::string(precise?"precise ":"")+
        "float3 productionWorldView=normalize(input.worldView);\n                "
        "float2 df=productionWaterFresnel(productionWorldView,wave1,wave2,wave3,";
    candidate.replace(position,marker.size(),replacement);
    result=std::move(candidate);
    return true;
}
inline bool waterObserverPreciseWorldViewSource(const char* source,std::string& result) {
    return waterObserverWorldViewSource(source,true,result);
}
// Private view-vector source copy only. Seven precise instructions include
// control comparisons as well as dp3/rsq/mul. Other operand/register changes
// are frozen by the offline full-stream snapshot; not a local cause proof.
inline bool waterObserverPreciseViewVectorSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float3 viewVector=normalize(input.viewPosition);";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos) return false;
    candidate.replace(position,marker.size(),"precise "+marker);
    result=std::move(candidate);
    return true;
}
// Private dependency copy only. Current DXBC has53 precise prefix instructions,
// including BOTH assignments to n. Register allocation also changes downstream;
// the offline literal delta snapshot records those changes without normalizing
// them away. This is not an isolated-instruction experiment or production fix.
inline bool waterObserverPreciseSurfaceNormalSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float3 n=normalize(input.normal+float3(wave.xy*.35,wave.z*.15));";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos) return false;
    candidate.replace(position,marker.size(),"precise "+marker);
    result=std::move(candidate);
    return true;
}
// Private normalization-dependency copy. Offline DXBC differs from wave-sum
// policy ONLY by precise annotations on dp3/rsq/mul at indices32..34 in the
// current compiler. This does not prove native GPU equivalence or a cause.
inline bool waterObserverPreciseNormalizedWaveSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float3 wave=normalize(waveRaw);";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos) return false;
    candidate.replace(position,marker.size(),"precise "+marker);
    result=std::move(candidate);
    return true;
}
// Private wave-dependency policy only, not a default rendering change. Offline
// inspection bounds precise propagation to32 prefix instructions in this compiler,
// but also records six collateral changes; not a single-instruction cause proof.
inline bool waterObserverPreciseWaveSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    const std::string marker="float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;";
    const auto position=candidate.find(marker);
    if(position==std::string::npos || candidate.find(marker,position+marker.size())!=std::string::npos) return false;
    candidate.replace(position,marker.size(),"precise "+marker);
    result=std::move(candidate);
    return true;
}
// Private source copy only. This is a transitive color-dependency experiment,
// not a one-instruction control or a precision policy for default rendering.
inline bool waterObserverPreciseSource(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    result=source;
    const std::string marker="struct PSOut { float4 diffuse:SV_Target0;";
    const auto position=result.find(marker);
    if(position==std::string::npos || result.find(marker,position+marker.size())!=std::string::npos) {
        result.clear(); return false;
    }
    result.replace(position,marker.size(),"struct PSOut { precise float4 diffuse:SV_Target0;");
    return true;
}
inline bool validWaterObserverIsolation(WaterObserverIsolation mode) {
    return static_cast<unsigned>(mode)<=waterObserverIsolationCount;
}
inline bool waterObserverPixelGroup(WaterObserverIsolation mode) {
    return validWaterObserverIsolation(mode) && mode>=WaterObserverIsolation::PixelNoExports;
}
inline unsigned waterObserverExportMask(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelWaveOwnership?3u:
        mode==WaterObserverIsolation::PixelLinear?12u:mode==WaterObserverIsolation::PixelReference?16u:
        mode==WaterObserverIsolation::PixelFull?31u:mode==WaterObserverIsolation::PixelWaveLinear?15u:
        mode==WaterObserverIsolation::PixelWaveReference?19u:mode==WaterObserverIsolation::PixelLinearReference?28u:
        mode==WaterObserverIsolation::PixelWaveLinearOmitWave0?14u:
        mode==WaterObserverIsolation::PixelWaveLinearOmitWave1Ownership?13u:
        mode==WaterObserverIsolation::PixelWaveLinearOmitLinear0?11u:
        mode==WaterObserverIsolation::PixelWaveLinearOmitLinear1Reciprocal?7u:
        mode==WaterObserverIsolation::PixelWave1OwnershipLinear0?6u:
        mode==WaterObserverIsolation::PixelWave1Ownership?2u:
        mode==WaterObserverIsolation::PixelLinear0?4u:
        mode==WaterObserverIsolation::PixelWave1UvLinear0?6u:
        mode==WaterObserverIsolation::PixelOwnershipLinear0?6u:
        mode==WaterObserverIsolation::PixelConstantZeroLinear0 || mode==WaterObserverIsolation::PixelPreciseConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseWaveConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseNormalizedWaveConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseSurfaceNormalConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseViewVectorConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelOutputFieldOrderConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelNormalGradientConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelNormalSamplePreciseConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelShorelineMadConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelDirectProductConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelReflectionProductConstantZeroLinear0?6u:0u;
}
// Within bit2's float4 export, bit1 means littleWave.zw; bit2 means the
// primitive/draw ID pair. Existing whole-export modes retain both halves;
// the explicit constant-zero mode still writes bit2 but uses neither input.
inline unsigned waterObserverWave1Components(WaterObserverIsolation mode) {
    return (waterObserverExportMask(mode) & 2u)==0 || mode==WaterObserverIsolation::PixelConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseConstantZeroLinear0 || mode==WaterObserverIsolation::PixelPreciseWaveConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseNormalizedWaveConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseSurfaceNormalConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseViewVectorConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelOutputFieldOrderConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelNormalGradientConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelNormalSamplePreciseConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelShorelineMadConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelDirectProductConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelReflectionProductConstantZeroLinear0?0u:
        mode==WaterObserverIsolation::PixelWave1UvLinear0?1u:
        mode==WaterObserverIsolation::PixelOwnershipLinear0?2u:3u;
}
inline bool waterObserverConstantZeroWave1Export(WaterObserverIsolation mode) {
    return mode==WaterObserverIsolation::PixelConstantZeroLinear0 || mode==WaterObserverIsolation::PixelPreciseConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseWaveConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseNormalizedWaveConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseSurfaceNormalConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseViewVectorConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelOutputFieldOrderConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelNormalGradientConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelNormalSamplePreciseConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelShorelineMadConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelDirectProductConstantZeroLinear0 ||
        mode==WaterObserverIsolation::PixelReflectionProductConstantZeroLinear0;
}
// Remove exactly one of mask15's four MRT exports: wave0, wave1/ownership,
// linear0 or linear1/reciprocal. Reference/raw-W (bit16) stays disabled.
inline unsigned waterObserverOmittedWaveLinearExportMask(WaterObserverIsolation mode) {
    return mode>=WaterObserverIsolation::PixelWaveLinearOmitWave0 &&
        mode<=WaterObserverIsolation::PixelWaveLinearOmitLinear1Reciprocal &&
        validWaterObserverIsolation(mode)?15u & ~waterObserverExportMask(mode):0u;
}
// Positive full-mask control compares to the immutable FULL observer, not the
// original. This does not replace the separate original/full-observer gate.
inline bool waterObserverFactorAgreement(WaterObserverIsolation mode,bool completed,
    bool originalRGBA,bool originalDepth,bool observerRGBA,bool observerDepth) {
    return mode!=WaterObserverIsolation::None && validWaterObserverIsolation(mode) && completed &&
        (mode==WaterObserverIsolation::PixelFull?observerRGBA && observerDepth:originalRGBA && originalDepth);
}
// Specialize only the new provider's pixel program. Existing class3 source,
// root signature, vertex bytecode and its sensitive raster observers retain
// their original program text and compilation path.
inline std::string waterClass2CpuSkyPixelSource()
{
    std::string source=nativeWaterShader();
    const std::pair<const char*,const char*> changes[]={
        {"defaultRadiance.SampleLevel(sceneSampler,environmentDirection,lod).rgb);",
         "defaultRadiance.SampleLevel(sceneSampler,environmentDirection,lod).rgb);\n"
         "                    radiance=srgbToLinear(radiance);"},
        {"if(inputMode>4.5) radiance=", "if(false) radiance="},
        {"if(inputMode>5.5) {", "if(false) {"}
    };
    for(const auto& change:changes) {
        const auto at=source.find(change.first);
        if(at==std::string::npos || source.find(change.first,at+1)!=std::string::npos) return {};
        source.replace(at,std::strlen(change.first),change.second);
    }
    return source;
}

class WaterGraphicsPipeline
{
    friend class WaterNormalFrameDiagnostic; // private diagnostic, never a production replacement
#ifdef FIREDODO_WATER_OUTPUT_SHAPE_TEST
    // Test-executable access only; no production method, member or selector.
    friend class WaterOutputShapeTestAccess;
#endif
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12PipelineState> mPipeline;
    Com<ID3DBlob> mVertexBytecode,mPixelBytecode,mSerializedRoot;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC mRasterState{};
    WaterPrimitiveStages mPrimitiveStages;
    WaterOriginalViewportStages mOriginalViewportStages;
    WaterOriginalWaveUvStages mOriginalWaveUvStages;
    bool mOriginalViewportEligible=false;
    WaterUvStages mUvStages;
    bool mInterpolation=false;
    WaterObserverIsolation mIsolation=WaterObserverIsolation::None;
    WaterWarpCandidate mWarpCandidate=WaterWarpCandidate::None;
    bool mNormalLiteral=false;
    Com<ID3D12RootSignature> mVertexOutputRoot;
    Com<ID3D12PipelineState> mVertexOutputPipeline;
public:
    static constexpr unsigned constantRoot=0,textureRoot=1,samplerRoot=2,lightingRoot=3,
        constantWords=60,primitiveRoot=4;
    ID3D12RootSignature* root() const { return mRoot.Get(); }
    ID3D12PipelineState* pipeline() const { return mPipeline.Get(); }
    ID3D12RootSignature* vertexOutputRoot() const { return mVertexOutputRoot.Get(); }
    ID3D12PipelineState* vertexOutputPipeline() const { return mVertexOutputPipeline.Get(); }
    D3D12_SHADER_BYTECODE vertexBytecode() const { return mVertexBytecode?
        D3D12_SHADER_BYTECODE{mVertexBytecode->GetBufferPointer(),mVertexBytecode->GetBufferSize()}:D3D12_SHADER_BYTECODE{}; }
    D3D12_SHADER_BYTECODE pixelBytecode() const { return mPixelBytecode?
        D3D12_SHADER_BYTECODE{mPixelBytecode->GetBufferPointer(),mPixelBytecode->GetBufferSize()}:D3D12_SHADER_BYTECODE{}; }
    HRESULT comparePixelBytecode(const WaterGraphicsPipeline& other,bool& exact) const {
        exact=false;
        if(!mPixelBytecode || !other.mPixelBytecode) return E_UNEXPECTED;
        exact=mPixelBytecode->GetBufferSize()==other.mPixelBytecode->GetBufferSize() &&
            std::memcmp(mPixelBytecode->GetBufferPointer(),other.mPixelBytecode->GetBufferPointer(),
                mPixelBytecode->GetBufferSize())==0;
        return S_OK;
    }
    bool warpCandidateIdentity(const WaterGraphicsPipeline& original,WaterWarpCandidate mode) const {
        return mode!=WaterWarpCandidate::None && validWaterWarpCandidate(mode) && mWarpCandidate==mode &&
            mPipeline && mPixelBytecode && mRoot.Get()==original.mRoot.Get() &&
            mSerializedRoot.Get()==original.mSerializedRoot.Get() &&
            mVertexBytecode.Get()==original.mVertexBytecode.Get();
    }
    HRESULT createWarpCandidate(ID3D12Device* device,const WaterGraphicsPipeline& original,WaterWarpCandidate mode) {
        if(!device || mPipeline || !validWaterWarpCandidate(mode) || mode==WaterWarpCandidate::None ||
            !original.mPipeline || !original.mRoot || !original.mSerializedRoot || !original.mVertexBytecode ||
            !original.mPixelBytecode || original.mInterpolation || original.mRasterState.NumRenderTargets!=8)
            return E_INVALIDARG;
        std::string source;
        if(!(mode==WaterWarpCandidate::ProductFirstRgbOnly?
            waterWarpRgbOnlyCandidateSource(nativeWaterShader(),source):
            waterWarpCandidateSource(nativeWaterShader(),source))) return E_UNEXPECTED;
        const D3D_SHADER_MACRO inactive[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO active[]={{"WATER_TERMS","1"},{"WATER_WARP_FOLDED_RECONSTRUCTION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO rounded[]={{"WATER_TERMS","1"},{"WATER_WARP_ROUNDED_RECONSTRUCTION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO rasterReference[]={{"WATER_TERMS","1"},{"WATER_WARP_ROUNDED_RECONSTRUCTION","1"},
            {"WATER_WARP_RASTER_REFERENCE","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO productFirst[]={{"WATER_TERMS","1"},{"WATER_WARP_ROUNDED_RECONSTRUCTION","1"},
            {"WATER_WARP_PRODUCT_FIRST","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO rgbOnly[]={{"WATER_TERMS","1"},{"WATER_WARP_ROUNDED_RECONSTRUCTION","1"},
            {"WATER_WARP_PRODUCT_FIRST","1"},{"WATER_WARP_RGB_ONLY","1"},{nullptr,nullptr}};
        if(mode==WaterWarpCandidate::Rounded || mode==WaterWarpCandidate::RasterReference ||
           mode==WaterWarpCandidate::ProductFirst || mode==WaterWarpCandidate::ProductFirstRgbOnly) {
            D3D12_FEATURE_DATA_D3D12_OPTIONS options={};
            if(FAILED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,&options,sizeof(options))) ||
                !options.DoublePrecisionFloatShaderOps) return DXGI_ERROR_UNSUPPORTED;
        }
        Com<ID3DBlob> pixel,error;
        HRESULT hr=D3DCompile(source.data(),source.size(),"native-water-guard-only-candidate",
            mode==WaterWarpCandidate::ProductFirstRgbOnly?rgbOnly:
            mode==WaterWarpCandidate::ProductFirst?productFirst:
            mode==WaterWarpCandidate::RasterReference?rasterReference:
            mode==WaterWarpCandidate::Rounded?rounded:mode==WaterWarpCandidate::Folded?active:inactive,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        if(mode==WaterWarpCandidate::Inactive && (pixel->GetBufferSize()!=original.mPixelBytecode->GetBufferSize() ||
            std::memcmp(pixel->GetBufferPointer(),original.mPixelBytecode->GetBufferPointer(),pixel->GetBufferSize())!=0))
            return E_UNEXPECTED;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=original.mRasterState; state.InputLayout={input,3};
        state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mRoot=original.mRoot; mSerializedRoot=original.mSerializedRoot; mVertexBytecode=original.mVertexBytecode;
        mPixelBytecode=std::move(pixel); mPipeline=std::move(pipeline); mRasterState=state; mRasterState.InputLayout={};
        mWarpCandidate=mode; return S_OK;
    }
    bool normalLiteralIdentity(const WaterGraphicsPipeline& original) const {
        return mNormalLiteral && mPipeline && mPixelBytecode && mRoot.Get()==original.mRoot.Get() &&
            mSerializedRoot.Get()==original.mSerializedRoot.Get() && mVertexBytecode.Get()==original.mVertexBytecode.Get();
    }
    HRESULT createNormalLiteralControl(ID3D12Device* device,const WaterGraphicsPipeline& original,
        const WaterNormalLiteralControl& control,unsigned localPrimitive) {
        if(!device || mPipeline || !control.valid() || !original.mPipeline || !original.mRoot ||
            !original.mSerializedRoot || !original.mVertexBytecode || !original.mPixelBytecode ||
            original.mInterpolation || original.mRasterState.NumRenderTargets!=8) return E_INVALIDARG;
        std::string source;
        if(!waterNormalLiteralSource(nativeWaterShader(),control,localPrimitive,source)) return E_UNEXPECTED;
        const D3D_SHADER_MACRO inactive[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO active[]={{"WATER_TERMS","1"},{"WATER_NORMAL_LITERAL","1"},{nullptr,nullptr}};
        Com<ID3DBlob> pixel,error;
        HRESULT hr=D3DCompile(source.data(),source.size(),"native-water-normal-literal",control.active?active:inactive,
            nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return hr;
        if(!control.active && (pixel->GetBufferSize()!=original.mPixelBytecode->GetBufferSize() ||
            std::memcmp(pixel->GetBufferPointer(),original.mPixelBytecode->GetBufferPointer(),pixel->GetBufferSize())!=0)) return E_UNEXPECTED;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=original.mRasterState; state.InputLayout={input,3}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mRoot=original.mRoot; mSerializedRoot=original.mSerializedRoot; mVertexBytecode=original.mVertexBytecode;
        mPixelBytecode=std::move(pixel); mPipeline=std::move(pipeline); mRasterState=state; mRasterState.InputLayout={};
        mNormalLiteral=true; return S_OK;
    }
    bool isolationIdentity(const WaterGraphicsPipeline& original,const WaterGraphicsPipeline& observer,
        WaterObserverIsolation mode) const {
        if(mode==WaterObserverIsolation::None || !validWaterObserverIsolation(mode) || !mPipeline || mode!=mIsolation) return false;
        return mRoot.Get()==observer.mRoot.Get() && mSerializedRoot.Get()==observer.mSerializedRoot.Get() &&
            (waterObserverPixelGroup(mode)?mPixelBytecode!=nullptr:mPixelBytecode.Get()==original.mPixelBytecode.Get()) &&
            mVertexBytecode.Get()==(mode==WaterObserverIsolation::ConstantDelivery?
                original.mVertexBytecode.Get():observer.mVertexBytecode.Get());
    }
    HRESULT createObserverIsolation(ID3D12Device* device,const WaterGraphicsPipeline& original,
        const WaterGraphicsPipeline& observer,WaterObserverIsolation mode) {
        if(!device || mPipeline || mode==WaterObserverIsolation::None || !validWaterObserverIsolation(mode) ||
            !original.mPipeline || original.mInterpolation || !observer.mInterpolation || !observer.mRoot ||
            !original.mVertexBytecode || !original.mPixelBytecode || !observer.mVertexBytecode ||
            original.mRasterState.NumRenderTargets!=8 || observer.mRasterState.NumRenderTargets!=8) return E_INVALIDARG;
        auto vertex=mode==WaterObserverIsolation::ConstantDelivery?original.mVertexBytecode:observer.mVertexBytecode;
        auto pixel=original.mPixelBytecode;
        if(waterObserverPixelGroup(mode)) {
            const auto mask=std::to_string(waterObserverExportMask(mode));
            const auto components=std::to_string(waterObserverWave1Components(mode));
            const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},
                {"WATER_WAVE_INTERPOLATION","1"},{"WATER_OBSERVER_EXPORT_MASK",mask.c_str()},
                {"WATER_OBSERVER_WAVE1_COMPONENTS",components.c_str()},{nullptr,nullptr}};
            Com<ID3DBlob> error;
            std::string preciseSource;
            if(waterObserverPreciseDiffuse(mode) && !waterObserverPreciseSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverPreciseWaveSum(mode) && !waterObserverPreciseWaveSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverPreciseNormalizedWave(mode) && !waterObserverPreciseNormalizedWaveSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverPreciseSurfaceNormal(mode) && !waterObserverPreciseSurfaceNormalSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverPreciseViewVector(mode) && !waterObserverPreciseViewVectorSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverPreciseWorldView(mode) && !waterObserverPreciseWorldViewSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverOutputFieldOrder(mode) && !waterObserverOutputFieldOrderSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverNormalGradients(mode) && !waterObserverNormalGradientSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverNormalSamplePrecision(mode) && !waterObserverNormalSamplePreciseSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverShorelineMad(mode) && !waterObserverShorelineMadSource(nativeWaterShader(),preciseSource)) return E_UNEXPECTED;
            if(waterObserverLightProduct(mode) && !waterObserverLightProductSource(nativeWaterShader(),mode,preciseSource)) return E_UNEXPECTED;
            const char* shader=waterObserverPreciseDiffuse(mode) || waterObserverPreciseWaveSum(mode) ||
                waterObserverPreciseNormalizedWave(mode) || waterObserverPreciseSurfaceNormal(mode) ||
                waterObserverPreciseViewVector(mode) || waterObserverPreciseWorldView(mode) ||
                waterObserverOutputFieldOrder(mode) || waterObserverNormalGradients(mode) ||
                waterObserverNormalSamplePrecision(mode) || waterObserverShorelineMad(mode) ||
                waterObserverLightProduct(mode)?preciseSource.c_str():nativeWaterShader(); pixel.Reset();
            const HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-water-export-group",macros,nullptr,"ps","ps_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
            if(FAILED(hr)) return hr;
        }
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=original.mRasterState;
        state.pRootSignature=observer.mRoot.Get(); state.InputLayout={input,3};
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
        state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Com<ID3D12PipelineState> pipeline;
        const HRESULT hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mRoot=observer.mRoot; mSerializedRoot=observer.mSerializedRoot; mPipeline=std::move(pipeline);
        mVertexBytecode=std::move(vertex); mPixelBytecode=std::move(pixel);
        mRasterState=state; mRasterState.InputLayout={};
        mIsolation=mode;
        return S_OK;
    }
    ID3D12RootSignature* primitiveStageRoot() const { return mPrimitiveStages.root(); }
    ID3D12PipelineState* originalViewportPipeline(WaterOriginalViewportStage stage) const {
        return mOriginalViewportStages.pipeline(stage);
    }
    HRESULT createOriginalWaveUvStages(ID3D12Device* device,std::string* diagnostics=nullptr){
        if(!mOriginalViewportEligible || mInterpolation || mIsolation!=WaterObserverIsolation::None || mWarpCandidate!=WaterWarpCandidate::None ||
            mNormalLiteral || !mPipeline || !mRoot)return E_INVALIDARG;
        return mOriginalWaveUvStages.create(device,mVertexBytecode.Get(),mPixelBytecode.Get(),mRasterState,nativeWaterShader(),diagnostics);
    }
    ID3D12PipelineState* originalWaveUvPipeline(WaterOriginalWaveUvStage s)const{return mOriginalWaveUvStages.pipeline(s);}
    HRESULT createOriginalWaveRefractionStages(ID3D12Device* device,std::string* diagnostics=nullptr){
        HRESULT hr=createOriginalWaveUvStages(device,diagnostics);if(FAILED(hr))return hr;
        return mOriginalWaveUvStages.createRefraction(device,mRasterState,nativeWaterShader(),diagnostics);
    }
    bool originalWaveUvIdentity()const{return mOriginalWaveUvStages.identity(mRoot.Get(),mVertexBytecode.Get(),mPixelBytecode.Get());}
    bool originalViewportIdentity() const {
        return mOriginalViewportStages.identity(mRoot.Get(),mVertexBytecode.Get(),mPixelBytecode.Get());
    }
    HRESULT createOriginalViewportStages(ID3D12Device* device,std::string* diagnostics=nullptr) {
        if(!mOriginalViewportEligible || mInterpolation || mIsolation!=WaterObserverIsolation::None || mWarpCandidate!=WaterWarpCandidate::None ||
            mNormalLiteral || !mPipeline || !mRoot) return E_INVALIDARG;
        return mOriginalViewportStages.create(device,mVertexBytecode.Get(),mPixelBytecode.Get(),mRasterState,
            nativeWaterShader(),diagnostics);
    }
    ID3D12PipelineState* primitiveStagePipeline(WaterPrimitiveStage stage) const { return mPrimitiveStages.pipeline(stage); }
    HRESULT createPrimitiveStages(ID3D12Device* device,std::string* diagnostics=nullptr) {
        if(!mInterpolation || !mPipeline || !mPixelBytecode || !mSerializedRoot) return E_INVALIDARG;
        return mPrimitiveStages.create(device,mSerializedRoot.Get(),mRasterState,nativeWaterShader(),diagnostics);
    }
    ID3D12RootSignature* uvStageRoot() const { return mUvStages.root(); }
    ID3D12PipelineState* uvStagePipeline(WaterUvStage stage,
        WaterUvObservation observation=WaterUvObservation::Interpolation) const { return mUvStages.pipeline(stage,observation); }
    HRESULT createUvStages(ID3D12Device* device,std::string* diagnostics=nullptr,
        WaterUvObservation observation=WaterUvObservation::Interpolation) {
        if(!mInterpolation || !mPipeline || !mVertexBytecode || !mPixelBytecode || !mSerializedRoot)
            return E_UNEXPECTED;
        return mUvStages.create(device,mSerializedRoot.Get(),mRasterState,nativeWaterShader(),diagnostics,observation);
    }
    // Private companion PSO, exact retained baseline VS bytecode, no HLSL
    // recompile or replacement of the raster PSO. Driver SO specialization
    // remains possible; this is not an observation of the original PSO.
    HRESULT createVertexOutput(ID3D12Device* device)
    {
        if(!device || !mPipeline || !mVertexBytecode || !mSerializedRoot) return E_INVALIDARG;
        if(mVertexOutputPipeline) return S_OK;
        Com<ID3D12RootSignatureDeserializer> deserializer;
        HRESULT hr=D3D12CreateRootSignatureDeserializer(mSerializedRoot->GetBufferPointer(),
            mSerializedRoot->GetBufferSize(),IID_PPV_ARGS(&deserializer)); if(FAILED(hr)) return hr;
        auto desc=*deserializer->GetRootSignatureDesc();
        desc.Flags=static_cast<D3D12_ROOT_SIGNATURE_FLAGS>(desc.Flags|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT);
        Com<ID3DBlob> serialized,error; Com<ID3D12RootSignature> root;
        hr=D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error); if(FAILED(hr)) return hr;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root));
        if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        const D3D12_SO_DECLARATION_ENTRY entries[]={
            {0,"SV_Position",0,0,4,0},{0,"TEXCOORD",5,0,3,0},
            {0,"TEXCOORD",0,0,2,0},{0,"TEXCOORD",1,0,4,0}};
        const UINT stride=13*sizeof(float);
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get(); state.VS=vertexBytecode();
        state.StreamOutput={entries,4,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM};
        state.InputLayout={input,3}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable=TRUE;
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mVertexOutputRoot=std::move(root); mVertexOutputPipeline=std::move(pipeline); return S_OK;
    }
    // Presentation uses the baseline root, vertex bytecode and raster state.
    // Only the private coverage channel changes; RGB optics and observer
    // pipelines keep their original equations and diagnostic alpha.
    HRESULT createResolvedCoverage(ID3D12Device* device,const TerrainPipelineConfig& config,
        std::string* diagnostics=nullptr,bool rasterCoverage=false,
        const WaterSceneSampling* nativeSampling=nullptr,bool terms=false,bool class2CpuSky=false)
    {
        if(nativeSampling && !nativeSampling->valid()) return E_INVALIDARG;
        HRESULT hr=create(device,config,diagnostics,terms);
        if(FAILED(hr)) return hr;
        std::vector<D3D_SHADER_MACRO> defines{{rasterCoverage?"WATER_RASTER_COVERAGE":"WATER_RESOLVED_COVERAGE","1"}};
        if(terms) defines.push_back({"WATER_TERMS","1"});
        if(nativeSampling) {
            defines.push_back({"WATER_NATIVE_SCENE","1"});
            const char* pointNames[]={"WATER_NATIVE_COLOR_POINT","WATER_NATIVE_DEPTH_POINT","WATER_NATIVE_EXCLUSION_POINT"};
            const char* uNames[]={"WATER_NATIVE_COLOR_U","WATER_NATIVE_DEPTH_U","WATER_NATIVE_EXCLUSION_U"};
            const char* vNames[]={"WATER_NATIVE_COLOR_V","WATER_NATIVE_DEPTH_V","WATER_NATIVE_EXCLUSION_V"};
            const char* addressValues[]={"0","1","2"};
            for(unsigned i=0;i<3;++i) if(nativeSampling->samplers[i].filter==WaterSceneFilter::Point) {
                defines.push_back({pointNames[i],"1"});
                defines.push_back({uNames[i],addressValues[static_cast<unsigned>(nativeSampling->samplers[i].u)]});
                defines.push_back({vNames[i],addressValues[static_cast<unsigned>(nativeSampling->samplers[i].v)]});
            }
        }
        defines.push_back({nullptr,nullptr});
        Com<ID3DBlob> pixel,error;
        const auto class2Source=class2CpuSky?waterClass2CpuSkyPixelSource():std::string{};
        if(class2CpuSky && class2Source.empty()) return E_UNEXPECTED;
        const char* shader=class2CpuSky?class2Source.c_str():nativeWaterShader();
        hr=D3DCompile(shader,std::strlen(shader),"native-water-resolved-coverage",defines.data(),
            nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr))
        {
            if(diagnostics && error) diagnostics->assign(
                static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        }
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=mRasterState;
        state.InputLayout={input,3}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline));
        if(FAILED(hr)) return hr;
        mPipeline=std::move(pipeline); mPixelBytecode=std::move(pixel);
        mRasterState=state; mRasterState.InputLayout={};
        return S_OK;
    }

    HRESULT createClass2CpuSky(ID3D12Device* device,const TerrainPipelineConfig& config,
        std::string* diagnostics=nullptr,bool terms=false)
    {
        HRESULT hr=create(device,config,diagnostics,terms); if(FAILED(hr)) return hr;
        const auto source=waterClass2CpuSkyPixelSource(); if(source.empty()) return E_UNEXPECTED;
        const D3D_SHADER_MACRO definitions[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
        Com<ID3DBlob> pixel,error;
        hr=D3DCompile(source.data(),source.size(),"native-water-class2-cpu-sky",terms?definitions:nullptr,
            nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) {
            if(diagnostics && error) diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        }
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        auto state=mRasterState; state.InputLayout={input,3}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mPipeline=std::move(pipeline); mPixelBytecode=std::move(pixel);
        mRasterState=state; mRasterState.InputLayout={}; mOriginalViewportEligible=false;
        return S_OK;
    }

    HRESULT create(ID3D12Device* device,const TerrainPipelineConfig& config,
        std::string* diagnostics=nullptr,bool terms=false,bool waves=false,bool sampling=false,bool refraction=false,bool reconstruction=false,bool folded=false,bool glReference=false,bool coordinates=false,bool shadowStages=false,bool shadowInputs=false,bool shadowReference=false,bool referenceStages=false,bool guardControl=false,bool reflectionStages=false,bool warpGuardControl=false,bool interpolation=false,bool depthUvGuardControl=false)
    {
        if(diagnostics) diagnostics->clear();
        if(mPipeline) return E_UNEXPECTED;
        if(warpGuardControl && !guardControl) return E_INVALIDARG;
        if(depthUvGuardControl && (!guardControl || warpGuardControl || interpolation)) return E_INVALIDARG;
        if(interpolation && (!referenceStages || guardControl || reflectionStages || warpGuardControl)) return E_INVALIDARG;
        if(reflectionStages && (!terms || waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference || referenceStages || guardControl)) return E_INVALIDARG;
        if(!device || !config.valid() || config.targets()!=3 || ((waves || sampling || refraction || reconstruction || coordinates || shadowStages || shadowInputs) && !terms) ||
           (guardControl && (!terms || !refraction || waves || sampling || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference || referenceStages)) ||
           unsigned(waves)+unsigned(sampling)+unsigned(refraction)+unsigned(reconstruction)+unsigned(coordinates)+unsigned(shadowStages)+unsigned(shadowInputs)>1 ||
           ((coordinates || shadowStages || shadowInputs) && (folded || glReference)) ||
           (shadowReference && (!terms || waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || referenceStages)) ||
           (referenceStages && (!terms || waves || sampling || refraction || reconstruction || folded || glReference || coordinates || shadowStages || shadowInputs || shadowReference)) ||
           (folded && (!terms || !refraction || waves || sampling || reconstruction)) ||
           (glReference && (!terms || !refraction || waves || sampling || reconstruction || folded))) return E_INVALIDARG;
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const D3D_SHADER_MACRO macros[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO waveMacros[]={{"WATER_TERMS","1"},{"WATER_WAVES","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO samplingMacros[]={{"WATER_TERMS","1"},{"WATER_SAMPLING","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO refractionMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO reconstructionMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_RECONSTRUCTION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO foldedMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_FOLDED_RECONSTRUCTION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO glReferenceMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GL_REFERENCE","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO coordinateMacros[]={{"WATER_TERMS","1"},{"WATER_COORDINATES","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO shadowStageMacros[]={{"WATER_TERMS","1"},{"WATER_SHADOW_STAGES","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO shadowInputMacros[]={{"WATER_TERMS","1"},{"WATER_SHADOW_STAGES","1"},{"WATER_SHADOW_INPUTS","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO shadowReferenceMacros[]={{"WATER_TERMS","1"},{"WATER_SHADOW_REFERENCE","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO referenceStageMacros[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO interpolationMacros[]={{"WATER_TERMS","1"},{"WATER_REFERENCE_STAGES","1"},{"WATER_WAVE_INTERPOLATION","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO guardMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GUARD_CONTROL","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO warpGuardMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GUARD_CONTROL","1"},{"WATER_WARP_GUARD_CONTROL","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO depthUvGuardMacros[]={{"WATER_TERMS","1"},{"WATER_REFRACTION","1"},{"WATER_GUARD_CONTROL","1"},{"WATER_DEPTH_UV_GUARD_CONTROL","1"},{nullptr,nullptr}};
        const D3D_SHADER_MACRO reflectionMacros[]={{"WATER_TERMS","1"},{"WATER_REFLECTION_STAGES","1"},{nullptr,nullptr}};
        const auto* defines=depthUvGuardControl?depthUvGuardMacros:interpolation?interpolationMacros:reflectionStages?reflectionMacros:warpGuardControl?warpGuardMacros:guardControl?guardMacros:referenceStages?referenceStageMacros:shadowReference?shadowReferenceMacros:shadowInputs?shadowInputMacros:shadowStages?shadowStageMacros:(coordinates?coordinateMacros:(glReference?glReferenceMacros:(folded?foldedMacros:(reconstruction?reconstructionMacros:(refraction?refractionMacros:(sampling?samplingMacros:(waves?waveMacros:(terms?macros:nullptr))))))));
        const char* shader=nativeWaterShader();
        const auto report=[&](HRESULT hr) { if(FAILED(hr) && diagnostics && error)
            diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),
                error->GetBufferSize()); return hr; };
        HRESULT hr=D3DCompile(shader,std::strlen(shader),"native-water",guardControl || reflectionStages?macros:defines,nullptr,"vs","vs_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error); if(FAILED(hr)) return report(hr);
        error.Reset(); hr=D3DCompile(shader,std::strlen(shader),"native-water",defines,nullptr,"ps","ps_5_0",
            D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error); if(FAILED(hr)) return report(hr);
        D3D12_DESCRIPTOR_RANGE ranges[2]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,13,0,0,0},
                                         {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,7,0,0,0}};
        D3D12_ROOT_PARAMETER roots[5]={};
        roots[constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        roots[constantRoot].Constants={0,0,constantWords}; roots[constantRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        // Baseline root constants already consume the 64-DWORD signature budget.
        // Private observers use a per-draw owned CBV (76 floats); guard and
        // reflection use only its unchanged 60-float prefix plus pixel-only b2.
        if(glReference || shadowReference || referenceStages || guardControl || reflectionStages) { roots[constantRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
            roots[constantRoot].Descriptor={0,0}; }
        roots[textureRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[textureRoot].DescriptorTable={1,&ranges[0]}; roots[textureRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[samplerRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        roots[samplerRoot].DescriptorTable={1,&ranges[1]}; roots[samplerRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        roots[lightingRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        roots[lightingRoot].Descriptor={1,0}; roots[lightingRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        if(referenceStages || guardControl || reflectionStages) {
            roots[primitiveRoot].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            roots[primitiveRoot].Constants={2,0,depthUvGuardControl?2u:guardControl || reflectionStages?1u:2u};
            roots[primitiveRoot].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC rootDesc={referenceStages || guardControl || reflectionStages?5u:4u,roots,0,nullptr,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset(); hr=D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return report(hr);
        Com<ID3D12RootSignature> root;
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&root)); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(WaterVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        D3D12_GRAPHICS_PIPELINE_STATE_DESC state={}; state.pRootSignature=root.Get();
        state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
        state.InputLayout={input,3}; state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
        state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
        state.RasterizerState.DepthClipEnable=TRUE; state.NumRenderTargets=terms?8:3;
        for(unsigned index=0;index<state.NumRenderTargets;++index) {
            state.RTVFormats[index]=index<3?config.format(index):DXGI_FORMAT_R32G32B32A32_FLOAT;
            state.BlendState.RenderTarget[index].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL; }
        state.DSVFormat=DXGI_FORMAT_D32_FLOAT; state.DepthStencilState.DepthEnable=TRUE;
        state.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ALL;
        state.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        Com<ID3D12PipelineState> pipeline;
        hr=device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline)); if(FAILED(hr)) return hr;
        mRoot=std::move(root); mPipeline=std::move(pipeline);
        mVertexBytecode=std::move(vertex); mPixelBytecode=std::move(pixel); mSerializedRoot=std::move(serialized);
        mRasterState=state; mRasterState.InputLayout={}; // Never retain the local layout pointer.
        mOriginalViewportEligible=terms && !waves && !sampling && !refraction && !reconstruction && !folded &&
            !glReference && !coordinates && !shadowStages && !shadowInputs && !shadowReference && !referenceStages &&
            !guardControl && !reflectionStages && !warpGuardControl && !interpolation;
        mInterpolation=interpolation; return S_OK;
    }
};
}
