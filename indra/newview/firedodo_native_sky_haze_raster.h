// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_native_sky_haze.h"
#include "firedodo_native_sky_constants.h"
#include "firedodo_native_cloud_shaders.h"
#include <string>

namespace firedodo_native
{
// Replay-independent non-HDRI haze shader contract. b0 is the row-major clip
// transform, b2 is SkyHazeConstants, and t0/t1 + s0/s1 are rainbow/halo.
// colorOnly is a bounded diagnostic; production permutations write deferred
// MRTs in the same routing used by skyF.glsl.
inline std::string skyHazeRasterShader(bool emissive=false,bool colorOnly=false)
{
    const auto field=[](const char* name,bool vector=false) {
        for(unsigned n=0;n<sizeof(skyHazeConstantNames)/sizeof(skyHazeConstantNames[0]);++n)
            if(std::strcmp(skyHazeConstantNames[n],name)==0)
                return "hazeFields["+std::to_string(n)+(vector?"].xyz":"].x");
        return std::string("INVALID_SKY_HAZE_CONSTANT_FIELD");
    };
    std::string shader=std::string(skyHazeVertexHlsl)+skyHazeFragmentHlsl;
    shader+="cbuffer HazeParameters:register(b2) { float4 hazeFields["+
        std::to_string(sizeof(skyHazeConstantNames)/sizeof(skyHazeConstantNames[0]))+"]; };\n";
    shader+=R"(
cbuffer Matrices:register(b0) { row_major float4x4 transform; };
Texture2D rainbowMap:register(t0); Texture2D haloMap:register(t1);
SamplerState rainbowSampler:register(s0); SamplerState haloSampler:register(s1);
struct Input { float3 p:POSITION; };
struct V { float4 p:SV_Position; float3 haze:TEXCOORD0; float lightDot:TEXCOORD1; };
V vs(Input v) {
 SkyHazeVertexInput i=(SkyHazeVertexInput)0; i.position=float4(v.p,0);
)";
    shader+="i.camera.xyz="+field("camPosLocal",true)+"; i.light.xyz="+field("lightnorm",true)+";\n";
    shader+="i.sunlight.xyz="+field("sunlight_color",true)+"; i.moonlight.xyz="+field("moonlight_color",true)+";\n";
    shader+="i.control=float4("+field("sun_up_factor")+","+field("cloud_shadow")+",0,0);\n";
    shader+="i.ambient.xyz="+field("ambient_color",true)+"; i.blueHorizon.xyz="+field("blue_horizon",true)+";\n";
    shader+="i.blueDensity.xyz="+field("blue_density",true)+"; i.haze=float4("+field("haze_horizon")+","+
        field("haze_density")+","+field("density_multiplier")+","+field("max_y")+");\n";
    shader+="i.glow=float4("+field("glow",true)+","+field("sun_moon_glow_factor")+");\n";
    shader+=R"(
 SkyHazeVertexOutput h=skyHazeVertex(i); V o;
 o.p=mul(transform,float4(v.p,1)); o.p.z=.5*o.p.z+.5*o.p.w;
 o.haze=h.hazeAndLightDot.xyz; o.lightDot=h.hazeAndLightDot.w; return o;
}
float4 hazeColor(V i) {
)";
    shader+="float3 rainbow=rainbowMap.Sample(rainbowSampler,skyRainbowUV(i.lightDot,"+field("droplet_radius")+")).rgb;\n";
    shader+="float3 halo=haloMap.Sample(haloSampler,skyHaloUV(i.lightDot)).rgb;\n";
    shader+="return float4(skyHazeFragment(i.haze,rainbow,halo,"+field("moisture_level")+","+field("ice_level")+"),1);\n}\n";
    if(colorOnly) shader+="float4 ps(V i):SV_Target0 { return hazeColor(i); }\n";
    else {
        shader+=cloudTargetsHlsl;
        shader+="CloudTargets ps(V i) { return cloudTargets(hazeColor(i),";
        shader+=emissive?"true":"false"; shader+="); }\n";
    }
    return shader;
}
}
