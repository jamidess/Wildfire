// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_directional_shadow_shader.h"
#include "firedodo_native_ssr_shader.h"
#include "firedodo_native_legacy_probe_shader.h"
#include "firedodo_native_cpu_sky.h"
#include <stdexcept>

// Translated from Linden Research materialV/materialF, reflectionProbeF and
// atmospherics/waterFog GLSL under LGPL 2.1; see the viewer license. This
// forward stage uses owned default probes, actual hardware lights and native
// directional maps. Optional spatial-probe and native SSR permutations
// preserve the original default-only source below.
namespace firedodo_native
{
inline const char* nativeLegacyAlphaShader()
{
    static const std::string shader=std::string(R"(
cbuffer LegacyAlphaConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; row_major float4x4 textureMatrix;
    float4 specularColor; float4 factors; float4 flags;
    uint4 samplerIndices; uint4 textureSwizzles[3];
    float4 waterPlane; float4 alphaData;
    float4 lightDirection; float4 sunlight; float4 ambient; float4 lightNorm;
    float4 blueDensity; float4 atmosphere; float4 blueHorizon; float4 glow;
    float4 waterFogColor; float4 fog;
    float4 environment0; float4 environment1; float4 environment2; float4 defaultProbe;
    float4 localPosition[8]; float4 localDirection[8];
    float4 localAttenuation[8]; float4 localDiffuse[8];
};
cbuffer ReceiverConstants:register(b1) {
    row_major float4x4 inverseProjection;
    row_major float4x4 shadowMatrix0; row_major float4x4 shadowMatrix1;
    row_major float4x4 shadowMatrix2; row_major float4x4 shadowMatrix3;
    float4 shadowClip; float4 shadowSun; float4 shadowMoon;
    float4 shadowControls0; float4 shadowControls1; float4 sceneSize;
};
Texture2D<float4> diffuseMap:register(t0); Texture2D<float4> normalMap:register(t1);
Texture2D<float4> specularMap:register(t2);
TextureCube<float4> radianceMap:register(t3); TextureCube<float4> irradianceMap:register(t4);
Texture2D<float4> legacyLightFunc:register(t5);
StructuredBuffer<float4> skinRows:register(t6);
SamplerState materialSamplers[512]:register(s0);
SamplerState probeSampler:register(s512); SamplerState lightFuncSampler:register(s513);
Texture2D<float> shadowMap0:register(t7); Texture2D<float> shadowMap1:register(t8);
Texture2D<float> shadowMap2:register(t9); Texture2D<float> shadowMap3:register(t10);
SamplerComparisonState shadowSampler:register(s514);
)")+nativeDirectionalShadowReceiverFunctions()+R"(
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow(max(0,(value+.055)/1.055),2.4),step(.04045,value));
}
float3 linearToSrgb(float3 value) {
    return lerp(value*12.92,1.055*pow(max(0,value),1.0/2.4)-.055,step(.0031308,value));
}
float swizzleComponent(float4 value,uint selector) {
    if(selector<4) return value[selector]; return selector==4?0:1;
}
float4 sampledSwizzle(float4 value,uint role) {
    uint4 s=textureSwizzles[role];
    return float4(swizzleComponent(value,s.x),swizzleComponent(value,s.y),
        swizzleComponent(value,s.z),swizzleComponent(value,s.w));
}
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint i=0;i<4;++i) {
        if(weights[i]==0) continue; uint at=joints[i]*3;
        row0+=skinRows[at]*weights[i]; row1+=skinRows[at+1]*weights[i];
        row2+=skinRows[at+2]*weights[i];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
struct VIn { float3 position:POSITION; float3 normal:NORMAL;
    float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; float2 uv2:TEXCOORD2;
    float4 color:COLOR0; float4 tangent:TANGENT; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float3 eye:TEXCOORD3;
    float3 normal:NORMAL; float3 tangent:TANGENT;
    nointerpolation float tangentSign:TEXCOORD4; float4 color:COLOR0;
    float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; float2 uv2:TEXCOORD2; };
VOut vs(VIn input) {
    VOut output; output.tangent=0; output.tangentSign=1;
    if(factors.z>.5) {
        float4x4 eyeTransform=mul(modelView,objectSkin(input.weights));
        output.eye=mul(eyeTransform,float4(input.position,1)).xyz;
        output.position=mul(modelViewProjection,float4(output.eye,1));
        output.normal=normalize(mul(eyeTransform,float4(input.position+input.normal,1)).xyz-output.eye);
        if(flags.x>.5) {
            output.tangent=normalize(mul(eyeTransform,float4(input.position+input.tangent.xyz,1)).xyz-output.eye);
            output.tangentSign=input.tangent.w;
        }
    } else {
        output.position=mul(modelViewProjection,float4(input.position,1));
        output.eye=mul(modelView,float4(input.position,1)).xyz;
        output.normal=normalize(mul(normalTransform,float4(input.normal,0)));
        if(flags.x>.5) {
            output.tangent=normalize(mul(normalTransform,float4(input.tangent.xyz,0)));
            output.tangentSign=input.tangent.w;
        }
    }
    output.uv0=mul(textureMatrix,float4(input.uv0,0,1)).xy;
    output.uv1=0; output.uv2=0;
    if(flags.x>.5) output.uv1=mul(textureMatrix,float4(input.uv1,0,1)).xy;
    if(flags.y>.5) output.uv2=mul(textureMatrix,float4(input.uv2,0,1)).xy;
    output.color=input.color; return output;
}
float3 probeDirection(float3 eye,float3 direction) {
    float3 toCenter=defaultProbe.xyz-eye;
    float along=dot(toCenter,direction);
    float distanceSquared=dot(toCenter,toCenter)-along*along;
    float distance=along+sqrt(max(0,defaultProbe.w*defaultProbe.w-distanceSquared));
    float3 fromProbe=eye+direction*distance-defaultProbe.xyz;
    return float3(dot(environment0.xyz,fromProbe),dot(environment1.xyz,fromProbe),
        dot(environment2.xyz,fromProbe));
}
float legacyKernel(float nh,float gloss) {
    return alphaData.y>.5?legacyLightFunc.Sample(lightFuncSampler,float2(nh,gloss)).r:0;
}
float directSpecular(float3 n,float3 v,float3 direction,float gloss) {
    float3 l=normalize(direction),h=normalize(l+v);
    float nh=clamp(dot(n,h),.000001,1),nl=clamp(dot(n,l),.000001,1);
    float nv=clamp(dot(n,v),.000001,1),vh=clamp(dot(v,h),.000001,1);
    float fres=pow(1-vh,5)*.4+.5;
    float gt=max(0,min(2*nh*nv/vh,2*nh*nl/vh));
    return min(nl*6,1)*fres*legacyKernel(nh,gloss)*gt/(nh*nl);
}
float3 localLight(uint index,float3 eye,float3 n,float3 v,float3 albedo,
    float3 specular,float gloss,inout float glare) {
    float3 lightColor=localDiffuse[index].rgb;
    float la=localAttenuation[index].x,fa=localAttenuation[index].y;
    if(all(lightColor==0) || la==0 || fa<=0) return 0;
    float invertedRadius=(12*fa-9)/la;
    float3 lv=localPosition[index].xyz-eye; float distance=length(lv);
    if(distance<=0 || invertedRadius<=0) return 0;
    float dist=distance/invertedRadius; lv/=distance;
    float distAtten=saturate(1-(dist-(1-fa))/fa); distAtten=distAtten*distAtten*2;
    if(distAtten<=0) return 0;
    float spot=max(dot(-localDirection[index].xyz,lv),localAttenuation[index].z);
    float da=spot*spot*dot(n,lv),lit=da>=0?saturate(da*distAtten):0;
    float3 color=lit*lightColor*albedo;
    if(gloss>0) {
        float3 h=normalize(lv+v);
        float nh=dot(n,h),nv=dot(n,v),vh=dot(v,h);
        float fres=pow(1-dot(h,v),5)*.4+.5;
        float gt=max(0,min(2*nh*nv/vh,2*nh*da/vh));
        if(nh>0 && abs(da)>1e-20 && abs(vh)>1e-20) {
            float scol=fres*legacyKernel(nh,gloss)*gt/(nh*da);
            float3 speccol=saturate(lit*scol*lightColor*specular);
            color+=speccol; glare=max(glare,speccol.r);
            glare+=max(max(speccol.r,speccol.g),speccol.b);
        }
    }
    return max(0,color*(sunlight.w>.5?.9:1));
}
void atmosphericVars(float3 eye,float3 normal,float3 direction,bool lit,
    out float3 sunlit,out float3 amblit,out float3 additive,out float3 atten) {
    float3 rel=eye;
    if(abs(rel.y)>atmosphere.z) rel*=atmosphere.z/rel.y;
    float relLength=length(rel);
    float3 relNormal=rel/max(relLength,1e-20);
    float3 lightAtten=(blueDensity.xyz+atmosphere.x*.25)*(atmosphere.y*atmosphere.z);
    sunlit=sunlight.xyz*exp(-lightAtten/max(1e-6,lightNorm.y));
    float3 cloudAmbient=ambient.xyz+(1-ambient.xyz)*blueDensity.w*.5;
    amblit=pow(max(0,cloudAmbient),.9)*.57;
    float3 combined=max(blueDensity.xyz+atmosphere.x,1e-6);
    float3 blueWeight=blueDensity.xyz/combined;
    float3 hazeWeight=atmosphere.x/combined;
    atten=exp(-combined*(relLength*atmosphere.y)*atmosphere.w);
    float hazeGlow=dot(relNormal,lightNorm.xyz)*max(0,dot(direction,relNormal));
    hazeGlow=max(1-hazeGlow,.001)*glow.x;
    hazeGlow=clamp(pow(max(hazeGlow,1e-20),glow.z),-100000,100000);
    hazeGlow=(hazeGlow+.25)*glow.w;
    float3 clearSun=sunlit*(1-blueDensity.w);
    additive=blueHorizon.xyz*blueWeight*(clearSun+cloudAmbient)+
        blueHorizon.w*hazeWeight*(clearSun*hazeGlow+cloudAmbient);
    additive=min(additive*(1-atten),10);
    if(lit) {
        float opposite=min(abs(dot(normal,direction)),1);
        amblit*=1-.25*opposite*opposite;
        if(sunlight.w<.5) {
            amblit=srgbToLinear(amblit);
            amblit=dot(amblit,float3(.2126,.7152,.0722)).xxx;
            sunlit=srgbToLinear(sunlit);
        }
        sunlit*=lightNorm.w; amblit*=ambient.w;
    }
}
float3 skyAndWaterFog(float3 eye,float3 color,float3 additive,float3 atten) {
    if(dot(eye,waterPlane.xyz)+waterPlane.w>0)
        return color*atten.r+srgbToLinear(additive*2)*fog.z;
    // Zero density is the transparent-water limit. At a grazing water plane
    // use the analytic t2 -> 0 limit of the original integral to remain finite.
    if(fog.x<=0) return color;
    float3 view=eye/max(length(eye),1e-20);
    float es=-dot(view,waterPlane.xyz);
    float e0=max(-waterPlane.w,0);
    float safeEs=abs(es)>1e-20?es:(es<0?-1e-20:1e-20);
    float3 intersection=waterPlane.w>0?view*waterPlane.w/safeEs:0;
    float thickness=max(length(eye-intersection),.1);
    float t1=-fog.x*pow(.98,fog.y*e0);
    float t2=fog.x+fog.y*es;
    float integral=abs(t2)>1e-6?t1/t2*(pow(.98,t2*thickness)-1):
        t1*log(.98)*thickness;
    float scattered=pow(saturate(integral),1.0/1.7);
    float transmitted=pow(.98,thickness*fog.x);
    return color*transmitted+srgbToLinear(waterFogColor.rgb)*scattered;
}

float4 ps(VOut input):SV_Target {
    float side=dot(input.eye,waterPlane.xyz)+waterPlane.w;
    clip(alphaData.x>0?side:-side);
    float4 diffuse=sampledSwizzle(diffuseMap.Sample(materialSamplers[samplerIndices.x],input.uv0),0);
    float3 albedo=srgbToLinear(diffuse.rgb*input.color.rgb);
    float gloss=specularColor.a;
    float3 n;
    if(flags.x>.5) {
        float4 normalTap=sampledSwizzle(normalMap.Sample(materialSamplers[samplerIndices.y],input.uv1),1);
        gloss*=normalTap.a;
        float3 tangentNormal=normalTap.xyz*2-1;
        float3 b=input.tangentSign*cross(input.normal,input.tangent);
        n=normalize(tangentNormal.x*input.tangent+tangentNormal.y*b+tangentNormal.z*input.normal);
    } else n=normalize(input.normal);
    float4 specular=float4(specularColor.rgb,1);
    if(flags.y>.5) {
        specular=sampledSwizzle(specularMap.Sample(materialSamplers[samplerIndices.z],input.uv2),2);
        specular.rgb*=specularColor.rgb;
    }
    float env=factors.x*specular.a; specular.rgb=srgbToLinear(specular.rgb);
    float3 sunlit,amblit,additive,atten;
    atmosphericVars(input.eye,n,lightDirection.xyz,true,sunlit,amblit,additive,atten);
    if(sunlight.w>.5) sunlit*=1.35;
    float3 v=dot(input.eye,input.eye)>1e-20?-normalize(input.eye):float3(0,0,1);
    float3 irradiance=amblit,glossenv=0,legacyenv=0;
    if(flags.w>.5) {
        float3 reflected=normalize(reflect(-v,n));
        float3 direction=probeDirection(input.eye,reflected);
        if(gloss>0) glossenv=clamp(radianceMap.SampleLevel(probeSampler,direction,
            (1-gloss)*environment0.w).rgb*environment1.w,0,10);
        if(env>0) legacyenv=max(0,radianceMap.SampleLevel(probeSampler,direction,0).rgb)*environment1.w;
        if(sunlight.w<.5) {
            float scale=environment2.w;
            float3 tap=max(0,irradianceMap.SampleLevel(probeSampler,probeDirection(input.eye,n),0).rgb)*scale;
            irradiance=lerp(amblit,tap,min(scale,1));
        }
    }
    float direct=saturate(dot(n,lightDirection.xyz));
    // materialF uses animated diffuse UV for its shadow jitter, rather than
    // framebuffer UV. Visibility is evaluated at this forward fragment's eye
    // position, never at the opaque surface behind its translucent coverage.
    float shadow=directionalVisibility(input.eye,n,input.uv0);
    if(sunlight.w>.5) {
        direct=pow(direct,1.2);
        irradiance=srgbToLinear(irradiance*.9+linearToSrgb(min(direct,shadow).xxx)*sunlit*.7);
        sunlit=srgbToLinear(sunlit);
    } else irradiance+=min(direct,shadow)*sunlit;
    float3 color=albedo*irradiance;
    if(gloss>0) {
        color+=shadow*directSpecular(n,v,lightDirection.xyz,gloss)*sunlit*specular.rgb;
        float fres=clamp(1-dot(v,n),.3,1); fres=fres*fres*gloss;
        color+=glossenv*.25*specular.rgb*fres*(1-color);
    }
    color=lerp(color,albedo,factors.y);
    float glare=0;
    if(env>0) {
        float fres=1-dot(v,n); fres=min(fres*fres+env,1);
        color=lerp(color,legacyenv*.5*(env*fres),env);
        glare+=saturate(max(max(legacyenv.r,legacyenv.g),legacyenv.b))*env;
    }
    if(factors.w>.5) {
        [unroll] for(uint index=1;index<8;++index)
            color+=localLight(index,input.eye,n,v,albedo,specular.rgb,gloss,glare);
    }
    if(flags.z>.5) color=skyAndWaterFog(input.eye,color,additive,atten);
    glare=min(glare*(1-factors.y),1);
    float alpha=max(diffuse.a,glare)*input.color.a;
    // Stock BLEND has no minimum-alpha discard; zero coverage can write depth.
    return float4(clamp(color*(sunlight.w>.5?1.1:1)*lightDirection.w,0,65504),max(alpha,0));
}
)";
    return shader.c_str();
}

// Class2 reflectionProbeF uses the original sky image without parallax or
// glossy probe addition. Keep the class3/source-impostor canonical shader
// intact; only this explicitly selected world permutation replaces providers.
inline const char* nativeLegacyAlphaClass2Shader()
{
    static const std::string shader=[] {
        std::string source=nativeLegacyAlphaShader();
        const auto replace=[&](const std::string& from,const std::string& to) {
            const auto at=source.find(from);
            if(at==std::string::npos) throw std::logic_error("legacy-alpha-class2-source");
            source.replace(at,from.size(),to);
        };
        // OpenGL 4.6 section 8.14 uses the maximum screen-column length for
        // rho. D3D's implicit footprint may be orthogonalized/approximated
        // (D3D11.3 section 7.18.11), changing this mixed min/mag LUT filter.
        // The witnessed GL lower-left quad origin makes its coarse X pair the
        // native bottom row. Adding each column's fine Y delta reconstructs
        // that row before the coarse X difference; Y retains the left column.
        // This transports the measured even-height quad layout. Its owned
        // analytic LUT exposes mip 0 only, so only the c=0 MAG/MIN decision
        // matters: explicit LOD 0/1 preserves that decision before the resource
        // mip clamp, while retaining the real MIN_POINT/MAG_LINEAR sampler.
        replace("float legacyKernel(float nh,float gloss) {\n"
            "    return alphaData.y>.5?legacyLightFunc.Sample(lightFuncSampler,float2(nh,gloss)).r:0;\n}",R"(float legacyKernel(float nh,float gloss) {
    float2 uv=float2(nh,gloss); uint width,height;
    legacyLightFunc.GetDimensions(width,height);
    float2 dimensions=float2(width,height);
    float2 dx=ddx_coarse(uv+ddy_fine(uv))*dimensions;
    float2 dy=ddy_coarse(uv)*dimensions;
    float rhoSquared=max(dot(dx,dx),dot(dy,dy));
    float lod=rhoSquared>1?1:0;
    return alphaData.y>.5?legacyLightFunc.SampleLevel(lightFuncSampler,uv,lod).r:0;
})");
        source.insert(source.find("float3 probeDirection("),class2CpuSkyShaderFunctions());
        const auto begin=source.find("    float3 irradiance=amblit,glossenv=0,legacyenv=0;");
        const auto end=source.find("    float direct=saturate",begin);
        if(begin==std::string::npos || end==std::string::npos)
            throw std::logic_error("legacy-alpha-class2-provider");
        source.replace(begin,end-begin,R"(    float3 irradiance=nativeClass2Ambient(amblit,environment0.w);
    float3 reflected=normalize(reflect(input.eye,n));
    float3 direction=nativeClass2Direction(reflected,environment0.xyz,environment1.xyz,environment2.xyz);
    float3 legacyenv=radianceMap.SampleLevel(probeSampler,direction,0).rgb;
)");
        replace("        float fres=clamp(1-dot(v,n),.3,1); fres=fres*fres*gloss;\n"
            "        color+=glossenv*.25*specular.rgb*fres*(1-color);","");
        replace("        float fres=1-dot(v,n); fres=min(fres*fres+env,1);\n"
            "        color=lerp(color,legacyenv*.5*(env*fres),env);",
            "        color=srgbToLinear(lerp(linearToSrgb(color),legacyenv*2,env));");
        return source;
    }();
    return shader.c_str();
}

// The original source remains the null-history permutation. Forward materialF
// uses eye-space XY for its SSR tc; animated diffuse UV remains shadow jitter.
inline const char* nativeLegacyAlphaSsrShader()
{
    static const std::string shader=[] {
        std::string source=nativeLegacyAlphaShader();
        const std::string clamped="if(gloss>0) glossenv=clamp(radianceMap.SampleLevel(probeSampler,direction,\n"
            "            (1-gloss)*environment0.w).rgb*environment1.w,0,10);";
        source.replace(source.find(clamped),clamped.size(),
            "if(gloss>0) glossenv=radianceMap.SampleLevel(probeSampler,direction,\n"
            "            (1-gloss)*environment0.w).rgb*environment1.w;");
        const std::string boundary="    float direct=saturate(dot(n,lightDirection.xyz));";
        source.insert(source.find(boundary),
            "    nativeLegacySsrEnvironments(input.eye.xy*.5+.5,input.eye,n,gloss,true,glossenv,legacyenv);\n");
        return ssrShaderFunctions(11,12,515,2)+source;
    }();
    return shader.c_str();
}

// Four immutable permutations retain the original default/null source bytes.
// The existing b0 environment rows bind the exact owned spatial provider.
inline const char* nativeLegacyAlphaSpatialShader(bool ssr=false)
{
    static const std::array<std::string,2> shaders=[] {
        std::array<std::string,2> result;
        for(unsigned enabled=0;enabled<2;++enabled) {
            std::string source=enabled?nativeLegacyAlphaSsrShader():nativeLegacyAlphaShader();
            const std::string declarations="TextureCubeArray<float4> pbrProbeRadiance:register(t13);\n"
                "TextureCubeArray<float4> alphaProbeIrradiance:register(t14);\n"
                "ByteAddressBuffer alphaProbeVolume:register(t15);\n";
            source.insert(source.find("float3 srgbToLinear(float3 value)"),declarations+
                nativeAlphaProbeFunctions()+nativePbrProbeFunctions()+nativeLegacySpatialProbeFunctions());
            const std::string marker="    if(flags.w>.5) {";
            std::string provider=R"(    if(flags.w>1.5) {
        nativeLegacySpatialProbes(input.eye,n,normalize(reflect(input.eye,n)),amblit,
            gloss,env,environment0.w,sunlight.w<.5,irradiance,glossenv,legacyenv);
)";
            if(!enabled) provider+="        glossenv=clamp(glossenv,0,10);\n";
            provider+="    } else if(flags.w>.5) {";
            source.replace(source.find(marker),marker.size(),provider);
            result[enabled]=std::move(source);
        }
        return result;
    }();
    return shaders[ssr?1:0].c_str();
}
}
