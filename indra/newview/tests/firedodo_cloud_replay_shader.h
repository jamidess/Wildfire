// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_sky_replay.h"
#include "../firedodo_native_cloud_constants.h"
#include "../firedodo_native_cloud_raster.h"

namespace firedodo_native_test
{
// Offline fixture constants, not a runtime shader cache or viewer submission.
inline std::array<float,16> cloudReplayMatrix(const SkyReplay& replay)
{
    std::array<float,16> result={};
    for(unsigned c=0;c<4;++c) for(unsigned r=0;r<4;++r)
        for(unsigned k=0;k<4;++k)
            result[c*4+r]+=replay.sample.projection[k*4+r]*replay.sample.modelView[c*4+k];
    return result;
}
inline std::string cloudReplayShader(const SkyReplay& replay,bool buffered=false)
{
    require(replay.sample.parameters.pass==SkyDomePass::Clouds && replay.sample.effectiveUniforms.has_value(),"cloud raster captured uniforms");
    const auto& uniforms=*replay.sample.effectiveUniforms;
    CloudConstants constants;
    require(packCloudConstants(uniforms,constants),"valid cloud constant packet");
    if(buffered) return cloudRasterShader(false,true);
    auto number=[](float value) {
        std::ostringstream out; out.imbue(std::locale::classic());
        out<<std::scientific<<std::setprecision(9)<<value; return out.str();
    };
    auto field=[&](const char* name) {
        for(unsigned n=0;n<uniforms.fields.size();++n) if(std::strcmp(skyUniformDefinitions[n].name,name)==0) {
            const auto& value=uniforms.fields[n];
            require(value.status==SkyUniformStatus::Captured,"cloud raster requires every used uniform captured");
            const unsigned count=skyUniformComponents(skyUniformDefinitions[n].type);
            std::string result=count==3?"float3(":"";
            for(unsigned c=0;c<count;++c) { if(c) result+=","; result+=number(value.values[c]); }
            if(count==3) result+=")"; return result;
        }
        require(false,"cloud raster known uniform"); return std::string();
    };
    std::string shader=std::string("#define CLOUD_IMPLICIT_LOD\n")+cloudVertexHlsl+cloudArithmeticHlsl+cloudSampledHlsl;
    shader+=R"(
cbuffer Matrices:register(b0) { row_major float4x4 transform; };
struct Input { float3 p:POSITION; float2 uv:TEXCOORD0; };
struct V { float4 p:SV_Position; float4 uv01:TEXCOORD0; float4 uv23:TEXCOORD1; float4 sunDensity:TEXCOORD2; float4 ambientAltitude:TEXCOORD3; };
V vs(Input v) {
 CloudVertexInput i=(CloudVertexInput)0; i.position=float4(v.p,0); i.uv=float4(v.uv,0,0);
)";
    const char* members[]={"camera","light","sunlight","ambient","blueHorizon","blueDensity","glow","cloud"};
    const char* names[]={"camPosLocal","lightnorm","sunlight_color","ambient_color","blue_horizon","blue_density","glow","cloud_color"};
    for(unsigned n=0;n<8;++n) shader+="i."+std::string(members[n])+".xyz="+field(names[n])+";\n";
    shader+="i.haze=float4("+field("haze_horizon")+","+field("haze_density")+","+field("density_multiplier")+","+field("max_y")+");\n";
    shader+="i.glow.w="+field("sun_moon_glow_factor")+"; i.cloud.w="+field("cloud_shadow")+"; i.scale.x="+field("cloud_scale")+";\n";
    shader+=R"(
 CloudVertexOutput c=cloudVertex(i); V o; o.p=mul(transform,float4(v.p,1));
 o.p.z=.5*o.p.z+.5*o.p.w;
 o.uv01=c.uv01; o.uv23=c.uv23; o.sunDensity=c.sunDensity; o.ambientAltitude=c.ambientAltitude; return o;
}
float4 ps(V i):SV_Target0 {
)";
    shader+="if(cloudFragmentDiscard("+field("cloud_scale")+")) discard;\n";
    shader+="return cloudSampledFragment(i.uv01.xy,i.uv01.zw,i.uv23.xy,i.uv23.zw,"+
        field("cloud_pos_density1")+","+field("cloud_pos_density2")+","+field("cloud_scale")+","+field("cloud_variance")+","+field("blend_factor")+
        ",i.sunDensity.w,i.ambientAltitude.w,i.sunDensity.xyz,i.ambientAltitude.xyz,0);\n}";
    return shader;
}
}
