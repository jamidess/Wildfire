// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
#include "firedodo_native_legacy_probe_shader.h"
#include <stdexcept>

// Translated from softenLightF.glsl/reflectionProbeF.glsl/deferredUtil.glsl,
// Copyright Linden Research, Inc., LGPL 2.1. This bounded stage uses the
// owned default probe, lightFunc and native material G-buffer. Optional spatial
// and SSR providers follow the frozen base; SSGI, SSS and projector specular
// remain separate stages.
namespace firedodo_native
{
inline const char* legacyMaterialLightingFunctions()
{
    return R"(
float legacySpecularTerm(float3 n,float3 v,float3 lv,float gloss) {
    float3 l=normalize(lv),h=normalize(l+v);
    float nh=clamp(dot(n,h),.000001,1),nl=clamp(dot(n,l),.000001,1);
    float nv=clamp(dot(n,v),.000001,1),vh=clamp(dot(v,h),.000001,1);
    float fres=pow(1-vh,5)*.4+.5;
    float gt=max(0,min(2*nh*nv/vh,2*nh*nl/vh));
    return min(nl*6,1)*fres*legacyLightFunc.Sample(legacyLightSampler,float2(nh,gloss)).r*gt/(nh*nl);
}
float3 nativeLegacyMaterialLight(float4 diffuse,float4 spec,float env,float3 n,float3 eye,
    float3 sunlit,float3 ambientLight,float shadow,float ao) {
    float3 v=dot(eye,eye)>1e-20?-normalize(eye):float3(0,0,1);
    spec.rgb=srgbToLinear(spec.rgb);
    float3 albedo=srgbToLinear(diffuse.rgb),irradiance=ambientLight,glossenv=0,legacyenv=0;
    if(pbrConfig.z>.5) {
        float3 direction=pbrDefaultProbeDirection(eye,normalize(reflect(-v,n)));
        if(spec.a>0) glossenv=clamp(pbrRadiance.SampleLevel(pbrSampler,direction,
            (1-spec.a)*pbrEnvironment0.w).rgb*pbrEnvironment1.w,0,10);
        if(env>0) legacyenv=max(0,pbrRadiance.SampleLevel(pbrSampler,direction,0).rgb)*pbrEnvironment1.w;
        if(sunlight.w<.5) {
            float scale=pbrEnvironment2.w;
            float3 probe=max(0,pbrIrradiance.SampleLevel(pbrSampler,pbrDefaultProbeDirection(eye,n),0).rgb)*scale;
            irradiance=lerp(ambientLight,probe,min(scale,1));
        }
    }
    float3 capped=min(irradiance*shadowConfig.z,shadowConfig.w.xxx);
    float diagonal=(ssaoConfig.x+2*ssaoConfig.y)/3,offDiagonal=(ssaoConfig.x-ssaoConfig.y)/3;
    irradiance=lerp(diagonal*capped+offDiagonal*(capped.yzx+capped.zxy),irradiance,ao);
    if(shadow<.05 && ao<.85) {
        float weight=(1-shadow*20)*(1-ao),lum=dot(irradiance,float3(.2126,.7152,.0722));
        irradiance=lerp(irradiance,(lum*.75).xxx,clamp(weight*.70,0,.80));
    }
    if(pbrConfig.y>.5) {
        float nv=clamp(abs(dot(n,v)),.001,1);
        float occlusion=lerp(saturate(pow(nv+saturate(ao),2)-1+saturate(ao)),1,.25);
        glossenv*=occlusion; legacyenv*=occlusion;
    }
    float direct=saturate(dot(n,lightDirection.xyz));
    if(sunlight.w>.5) {
        direct=pow(direct,1.2);
        irradiance=srgbToLinear(irradiance*.9+linearToSrgb(min(direct,shadow).xxx)*sunlit*.7);
        sunlit=srgbToLinear(sunlit);
    } else irradiance+=min(direct,shadow)*sunlit;
    float3 color=albedo*irradiance;
    if(spec.a>0) {
        color+=shadow*legacySpecularTerm(n,v,lightDirection.xyz,spec.a)*sunlit*spec.rgb;
        float fres=clamp(1-dot(v,n),.3,1); fres=fres*fres*spec.a;
        color+=glossenv*.25*spec.rgb*fres*(1-color);
    }
    color=lerp(color,albedo,diffuse.a);
    if(env>0) {
        float fres=1-dot(v,n); fres=min(fres*fres+env,1);
        color=lerp(color,legacyenv*.5*(env*fres),env);
    }
    return max(0,color)*(sunlight.w>.5?1.1:1)*lightDirection.w;
}
)";
}

inline std::string legacyMaterialClass2LightingFunctions()
{
    static const std::string shader=[] {
        std::string source=legacyMaterialLightingFunctions();
        source.erase(0,source.find("float3 nativeLegacyMaterialLight("));
        const auto replace=[&](const std::string& from,const std::string& to) {
            const auto at=source.find(from);
            if(at==std::string::npos) throw std::logic_error("legacy-material-class2-source");
            source.replace(at,from.size(),to);
        };
        replace("float3 nativeLegacyMaterialLight(","float3 nativeLegacyMaterialClass2Light(");
        const auto begin=source.find("    if(pbrConfig.z>.5) {");
        const auto end=source.find("    float3 capped=",begin);
        if(begin==std::string::npos || end==std::string::npos)
            throw std::logic_error("legacy-material-class2-provider");
        source.replace(begin,end-begin,R"(    irradiance=nativeClass2Ambient(ambientLight,pbrEnvironment0.w);
    float3 direction=nativeClass2Direction(normalize(reflect(eye,n)),
        pbrEnvironment0.xyz,pbrEnvironment1.xyz,pbrEnvironment2.xyz);
    legacyenv=pbrRadiance.SampleLevel(pbrSampler,direction,0).rgb;
)");
        replace("        float fres=clamp(1-dot(v,n),.3,1); fres=fres*fres*spec.a;\n"
            "        color+=glossenv*.25*spec.rgb*fres*(1-color);","");
        replace("        float fres=1-dot(v,n); fres=min(fres*fres+env,1);\n"
            "        color=lerp(color,legacyenv*.5*(env*fres),env);",
            "        color=srgbToLinear(lerp(linearToSrgb(color),legacyenv*2,env));");
        return source;
    }();
    return shader;
}

// Keep the public non-SSR function bytes and all frozen scalar fixtures intact.
// This specialization shares the original terminal equations, but exposes the
// original unclamped probe provider to the legacy SSR replacement first.
inline std::string legacyMaterialSsrLightingFunctions()
{
    static const std::string shader=[] {
        std::string source=legacyMaterialLightingFunctions();
        source.erase(0,source.find("float3 nativeLegacyMaterialLight("));
        const std::string signature="float3 nativeLegacyMaterialLight(float4 diffuse,";
        source.replace(source.find(signature),signature.size(),
            "float3 nativeLegacyMaterialSsrLight(float2 tc,float4 diffuse,");
        const std::string clamped="if(spec.a>0) glossenv=clamp(pbrRadiance.SampleLevel(pbrSampler,direction,\n"
            "            (1-spec.a)*pbrEnvironment0.w).rgb*pbrEnvironment1.w,0,10);";
        source.replace(source.find(clamped),clamped.size(),
            "if(spec.a>0) glossenv=pbrRadiance.SampleLevel(pbrSampler,direction,\n"
            "            (1-spec.a)*pbrEnvironment0.w).rgb*pbrEnvironment1.w;");
        const std::string boundary="    float3 capped=min(irradiance*shadowConfig.z,shadowConfig.w.xxx);";
        source.insert(source.find(boundary),
            "    nativeLegacySsrEnvironments(tc,eye,n,spec.a,false,glossenv,legacyenv);\n");
        return source;
    }();
    return shader;
}

// Spatial provider specialization keeps both earlier default-only functions
// byte-exact. Raw ordinary probe environments precede optional SSR and the
// one glossy cap, then enter the original AO and material terminal equations.
inline std::string legacyMaterialSpatialLightingFunctions()
{
    static const std::string shader=[] {
        std::string source=legacyMaterialLightingFunctions();
        source.erase(0,source.find("float3 nativeLegacyMaterialLight("));
        const std::string signature="float3 nativeLegacyMaterialLight(float4 diffuse,";
        source.replace(source.find(signature),signature.size(),
            "float3 nativeLegacyMaterialSpatialLight(float2 tc,float4 diffuse,");
        const auto provider=source.find("    if(pbrConfig.z>.5) {");
        const auto terminal=source.find("    float3 capped=min(irradiance*shadowConfig.z,shadowConfig.w.xxx);");
        source.replace(provider,terminal-provider,R"(    nativeLegacySpatialProbes(eye,n,normalize(reflect(eye,n)),ambientLight,
        spec.a,env,pbrSpatialConfig.y,sunlight.w<.5,irradiance,glossenv,legacyenv);
    [branch] if(ssrConfig.x>.5)
        nativeLegacySsrEnvironments(tc,eye,n,spec.a,false,glossenv,legacyenv);
    else glossenv=clamp(glossenv,0,10);
)");
        return source;
    }();
    return shader;
}
}
