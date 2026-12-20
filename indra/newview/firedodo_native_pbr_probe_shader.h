// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_alpha_probe_shader.h"

namespace firedodo_native
{
// Spatial PBR BLEND transcription of reflectionProbeF.glsl (Linden Research,
// 2022, LGPL 2.1 only). Shares ordinary selection with SIMPLE alpha, preserving
// one selection for both ambient and radiance. SSR/hero probes are separate.
inline const char* nativePbrProbeFunctions()
{
    return R"(
float3 pbrProbeTapRadiance(float3 position,float3 direction,float lod,int index,
    out float weight,out float distanceWeight) {
    float4 sphere=alphaProbeF4(16384,index);
    float4 parameters=alphaProbeF4(20480,index);
    int4 identity=alphaProbeI4(24576,index);
    float3 hit; distanceWeight=0;
    if(identity.w<0) {
        float4x4 box=alphaProbeBox(index);
        float3 local=mul(box,float4(position,1)).xyz;
        float3 localDirection=mul((float3x3)box,direction);
        float3 first=(1-local)/localDirection,second=(-1-local)/localDirection;
        float3 farPlane=max(first,second);
        float distance=min(farPlane.x,min(farPlane.y,farPlane.z));
        hit=position+direction*distance;
        weight=max(1-max(abs(local.x),max(abs(local.y),abs(local.z))),.001);
    } else {
        float radius=identity.w<1?4096:sphere.w;
        float3 centerDirection=sphere.xyz-position;
        float along=dot(centerDirection,direction);
        float perpendicular=dot(centerDirection,centerDirection)-along*along;
        hit=position+direction*(along+sqrt(radius*radius-perpendicular));
        float distance=max(length(position-sphere.xyz),.001);
        float halfRadius=sphere.w*.5;
        float attenuation=1-max(distance-halfRadius,0)/max(sphere.w-halfRadius,.001);
        weight=1/distance; weight*=parameters.z;
        distanceWeight=weight*attenuation*max(sphere.w,1)*4;
        weight*=attenuation;
    }
    float3 fromProbe=hit-sphere.xyz;
    fromProbe=float3(dot(environment0.xyz,fromProbe),dot(environment1.xyz,fromProbe),
        dot(environment2.xyz,fromProbe));
    if(identity.x==0) return radianceMap.SampleLevel(probeSampler,fromProbe,lod).rgb*parameters.y;
    return pbrProbeRadiance.SampleLevel(probeSampler,float4(fromProbe,identity.x-1),lod).rgb*parameters.y;
}
float3 pbrProbeMix(float3 automaticColor,float3 manualColor,float automaticWeight,
    float manualWeight,float manualDistanceWeight,bool sampleAutomatic) {
    if(sampleAutomatic && automaticWeight>0) {
        automaticColor/=automaticWeight;
        if(manualWeight>0) {
            manualColor/=manualWeight;
            manualColor=lerp(automaticColor,manualColor,min(manualDistanceWeight,1));
            automaticColor=0;
        }
    } else if(manualWeight>0) {
        manualColor/=manualWeight; automaticColor=0;
    }
    return automaticColor+manualColor;
}
void pbrSpatialProbes(float3 position,float3 normal,float3 reflectionDirection,float3 ambientLight,
    float lod,bool sampleAmbient,out float3 irradiance,out float3 radiance) {
    int selected[33]; bool sampleAutomatic;
    int influences=alphaProbeSelection(position,selected,sampleAutomatic);
    float weights[2]={0,0},distanceWeights[2]={0,0};
    float ambientWeights[2]={0,0},ambientDistanceWeights[2]={0,0};
    float3 colors[2]={float3(0,0,0),float3(0,0,0)};
    float3 ambientColors[2]={float3(0,0,0),float3(0,0,0)};
    [loop] for(int entry=0;entry<influences;++entry) {
        int index=selected[entry]; int priority=alphaProbeI4(24576,index).w;
        int group=min(abs(priority),1);
        if(group==0 && !sampleAutomatic) continue;
        float weight,distanceWeight;
        float3 color=pbrProbeTapRadiance(position,reflectionDirection,lod,index,weight,distanceWeight);
        colors[group]+=color*weight; weights[group]+=weight;
        distanceWeights[group]+=distanceWeight;
        if(sampleAmbient) {
            color=alphaProbeTap(position,normal,ambientLight,index,weight,distanceWeight);
            ambientColors[group]+=color*weight; ambientWeights[group]+=weight;
            ambientDistanceWeights[group]+=distanceWeight;
        }
    }
    radiance=pbrProbeMix(colors[0],colors[1],weights[0],weights[1],distanceWeights[1],sampleAutomatic);
    irradiance=sampleAmbient?pbrProbeMix(ambientColors[0],ambientColors[1],ambientWeights[0],
        ambientWeights[1],ambientDistanceWeights[1],sampleAutomatic):ambientLight;
}
)";
}
}
