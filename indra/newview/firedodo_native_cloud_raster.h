// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Native assembly of the cloudsV/cloudsF port (Linden Research,
// LGPL-2.1-or-later; see the source shaders and component headers).
#include "firedodo_native_cloud_vertex.h"
#include "firedodo_native_cloud_shaders.h"
#include "firedodo_native_cloud_constants.h"
#include <string>

namespace firedodo_native
{
// Replay-independent native shader contract: b0=row-major clip transform,
// b2=CloudConstants, t0/t1=noise, s0/s1=their samplers. Caller owns resource
// validation/lifetimes and GL-clip to D3D viewport convention. No submission.
// colorOnly is an explicit diagnostic variant; production returns deferred MRTs.
inline std::string cloudRasterShader(bool emissive=false,bool colorOnly=false)
{
    const auto field=[](const char* name,bool vector=false) {
        for(unsigned n=0;n<sizeof(cloudConstantNames)/sizeof(cloudConstantNames[0]);++n)
            if(std::strcmp(cloudConstantNames[n],name)==0)
                return "cloudFields["+std::to_string(n)+(vector?"].xyz":"].x");
        // Invalid internal field name must fail shader compilation, not bind 0.
        return std::string("INVALID_CLOUD_CONSTANT_FIELD");
    };
    std::string shader=std::string("#define CLOUD_IMPLICIT_LOD\n")+cloudVertexHlsl+cloudArithmeticHlsl+cloudSampledHlsl;
    shader+="cbuffer CloudParameters:register(b2) { float4 cloudFields["+
        std::to_string(sizeof(cloudConstantNames)/sizeof(cloudConstantNames[0]))+"]; };\n";
    shader+=R"(
cbuffer Matrices:register(b0) { row_major float4x4 transform; };
struct Input { float3 p:POSITION; float2 uv:TEXCOORD0; };
struct V { float4 p:SV_Position; float4 uv01:TEXCOORD0; float4 uv23:TEXCOORD1; float4 sunDensity:TEXCOORD2; float4 ambientAltitude:TEXCOORD3; };
V vs(Input v) {
 CloudVertexInput i=(CloudVertexInput)0; i.position=float4(v.p,0); i.uv=float4(v.uv,0,0);
)";
    const char* members[]={"camera","light","sunlight","ambient","blueHorizon","blueDensity","glow","cloud"};
    const char* names[]={"camPosLocal","lightnorm","sunlight_color","ambient_color","blue_horizon","blue_density","glow","cloud_color"};
    for(unsigned n=0;n<8;++n) shader+="i."+std::string(members[n])+".xyz="+field(names[n],true)+";\n";
    shader+="i.haze=float4("+field("haze_horizon")+","+field("haze_density")+","+field("density_multiplier")+","+field("max_y")+");\n";
    shader+="i.glow.w="+field("sun_moon_glow_factor")+"; i.cloud.w="+field("cloud_shadow")+"; i.scale.x="+field("cloud_scale")+";\n";
    shader+=R"(
 CloudVertexOutput c=cloudVertex(i); V o; o.p=mul(transform,float4(v.p,1));
 o.p.z=.5*o.p.z+.5*o.p.w;
 o.uv01=c.uv01; o.uv23=c.uv23; o.sunDensity=c.sunDensity; o.ambientAltitude=c.ambientAltitude; return o;
}
)";
    shader+=colorOnly?"float4 ps(V i):SV_Target0 {\n":"float4 cloudColor(V i) {\n";
    shader+="if(cloudFragmentDiscard("+field("cloud_scale")+")) discard;\n";
    shader+="return cloudSampledFragment(i.uv01.xy,i.uv01.zw,i.uv23.xy,i.uv23.zw,"+
        field("cloud_pos_density1",true)+","+field("cloud_pos_density2",true)+","+field("cloud_scale")+","+field("cloud_variance")+","+field("blend_factor")+
        ",i.sunDensity.w,i.ambientAltitude.w,i.sunDensity.xyz,i.ambientAltitude.xyz,0);\n}";
    if(!colorOnly) {
        shader+=cloudTargetsHlsl;
        shader+="CloudTargets ps(V i) { float4 color=cloudColor(i); return cloudTargets(color,";
        shader+=emissive?"true":"false"; shader+=");}";
    }
    return shader;
}
}
