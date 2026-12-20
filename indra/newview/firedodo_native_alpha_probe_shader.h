// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native
{
// Derived from class3/deferred/reflectionProbeF.glsl (Linden Research, 2022,
// LGPL 2.1 only). This is the ordinary forward-alpha selector, not the water
// specialization. The stock 32-entry GLSL array can overflow before its default
// append. Defined selections retain their order; undefined dense selections
// saturate to 32 local entries plus an independently bounded default append.
inline const char* nativeAlphaProbeFunctions()
{
    return R"(
float4 alphaProbeF4(uint offset,int index) {
    return asfloat(alphaProbeVolume.Load4(offset+(uint)index*16));
}
int4 alphaProbeI4(uint offset,int index) {
    return asint(alphaProbeVolume.Load4(offset+(uint)index*16));
}
float4x4 alphaProbeBox(int index) {
    uint offset=(uint)index*64;
    // refBox is the captured column-major GLSL matrix.
    return transpose(float4x4(asfloat(alphaProbeVolume.Load4(offset)),
        asfloat(alphaProbeVolume.Load4(offset+16)),asfloat(alphaProbeVolume.Load4(offset+32)),
        asfloat(alphaProbeVolume.Load4(offset+48))));
}
bool alphaProbeContains(int index,float3 position,inout bool sampleAutomatic) {
    int4 identity=alphaProbeI4(24576,index);
    if(identity.w<0) {
        float3 local=mul(alphaProbeBox(index),float4(position,1)).xyz;
        if(any(abs(local)>1)) return false;
        sampleAutomatic=false;
    } else {
        if(identity.w==0 && !sampleAutomatic) return false;
        float4 sphere=alphaProbeF4(16384,index);
        float3 delta=position-sphere.xyz;
        if(dot(delta,delta)>sphere.w*sphere.w) return false;
    }
    return true;
}
int alphaProbeSelection(float3 position,out int selected[33],out bool sampleAutomatic) {
    int count=(int)alphaProbeVolume.Load(46080);
    int bucket=clamp((int)floor(-position.z),0,255);
    int start=clamp((int)alphaProbeVolume.Load(45056+(uint)bucket*4),1,count+1);
    int influences=0; sampleAutomatic=true;
    [loop] for(int index=start;index<count && influences<32;++index) {
        if(!alphaProbeContains(index,position,sampleAutomatic)) continue;
        selected[influences++]=index;
        int4 identity=alphaProbeI4(24576,index);
        if(identity.y!=-1) {
            [loop] for(int neighbor=0;neighbor<identity.z && influences<32;++neighbor) {
                int candidate=(int)alphaProbeVolume.Load(28672+(uint)(identity.y*4+neighbor)*4);
                if(alphaProbeContains(candidate,position,sampleAutomatic))
                    selected[influences++]=candidate;
            }
            break;
        }
    }
    if(sampleAutomatic) selected[influences++]=0;
    return influences;
}
float3 alphaProbeTap(float3 position,float3 normal,float3 ambientLight,int index,
    out float weight,out float distanceWeight) {
    float4 sphere=alphaProbeF4(16384,index);
    float4 parameters=alphaProbeF4(20480,index);
    int4 identity=alphaProbeI4(24576,index);
    float3 hit; distanceWeight=0;
    if(identity.w<0) {
        float4x4 box=alphaProbeBox(index);
        float3 local=mul(box,float4(position,1)).xyz;
        float3 direction=mul((float3x3)box,normal);
        float3 first=(3-local)/direction,second=(-3-local)/direction;
        float3 farPlane=max(first,second);
        float distance=min(farPlane.x,min(farPlane.y,farPlane.z));
        hit=position+normal*distance;
        weight=max(1-max(abs(local.x),max(abs(local.y),abs(local.z))),.001);
    } else {
        float radius=identity.w<1?4096:sphere.w;
        float3 centerDirection=sphere.xyz-position;
        float along=dot(centerDirection,normal);
        float perpendicular=dot(centerDirection,centerDirection)-along*along;
        hit=position+normal*(along+sqrt(radius*radius-perpendicular));
        float distance=max(length(position-sphere.xyz),.001);
        float halfRadius=sphere.w*.5;
        float attenuation=1-max(distance-halfRadius,0)/max(sphere.w-halfRadius,.001);
        weight=1/distance; weight*=parameters.z;
        distanceWeight=weight*attenuation*max(sphere.w,1)*4;
        weight*=attenuation;
    }
    float3 direction=hit-sphere.xyz;
    direction=float3(dot(environment0.xyz,direction),dot(environment1.xyz,direction),
        dot(environment2.xyz,direction));
    float3 color=alphaProbeIrradiance.SampleLevel(probeSampler,float4(direction,identity.x),0).rgb*parameters.x;
    return lerp(ambientLight,color,min(parameters.x,1));
}
float3 alphaSpatialIrradiance(float3 position,float3 normal,float3 ambientLight) {
    int selected[33]; bool sampleAutomatic;
    int influences=alphaProbeSelection(position,selected,sampleAutomatic);
    float weights[2]={0,0}; float distanceWeights[2]={0,0};
    float3 colors[2]={float3(0,0,0),float3(0,0,0)};
    [loop] for(int entry=0;entry<influences;++entry) {
        int index=selected[entry]; int priority=alphaProbeI4(24576,index).w;
        int group=min(abs(priority),1);
        if(group==0 && !sampleAutomatic) continue;
        float weight,distanceWeight;
        float3 color=alphaProbeTap(position,normal,ambientLight,index,weight,distanceWeight);
        colors[group]+=color*weight; weights[group]+=weight;
        distanceWeights[group]+=distanceWeight;
    }
    if(sampleAutomatic && weights[0]>0) {
        colors[0]/=weights[0];
        if(weights[1]>0) {
            colors[1]/=weights[1];
            colors[1]=lerp(colors[0],colors[1],min(distanceWeights[1],1));
            colors[0]=0;
        }
    } else if(weights[1]>0) {
        colors[1]/=weights[1]; colors[0]=0;
    }
    return colors[0]+colors[1];
}
)";
}
}
