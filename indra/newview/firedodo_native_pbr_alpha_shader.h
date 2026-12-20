// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_cpu_sky.h"
#include <stdexcept>

#include "firedodo_native_directional_shadow_shader.h"
#include "firedodo_native_pbr_probe_shader.h"
#include "firedodo_native_ssr_shader.h"

// Translated from Linden Research pbralphaV/F, textureUtilV, deferredUtil,
// reflectionProbeF and atmospheric/waterFog GLSL under LGPL 2.1 only.
// The PBR equations include the following original permission notice:
// MIT License, Copyright (c) 2018 Sascha Willems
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
// This stage owns default/spatial probes, BRDF, forward hardware lights and
// native directional maps. The opt-in SSR specialization follows below;
// mirror clipping remains separate.
namespace firedodo_native
{
inline const char* nativePbrAlphaShader()
{
    static const std::string shader=std::string(R"(
cbuffer PbrAlphaConstants:register(b0) {
    row_major float4x4 modelViewProjection; row_major float4x4 modelView;
    row_major float3x4 normalTransform; row_major float4x4 textureMatrix;
    float4 textureTransforms[8]; float4 factors; float4 emissiveFactor;
    uint4 samplerIndices; uint4 textureSwizzles[4]; float4 drawData;
    float4 waterPlane; float4 alphaData;
    float4 lightDirection; float4 sunlight; float4 ambient; float4 lightNorm;
    float4 blueDensity; float4 atmosphere; float4 blueHorizon; float4 glow;
    float4 waterFogColor; float4 fog;
    float4 environment0; float4 environment1; float4 environment2; float4 defaultProbe;
    float4 localPosition[8]; float4 localDirection[8];
    float4 localAttenuation[8]; float4 localDiffuse[8]; float4 localDeferredAttenuation[8];
};
cbuffer ReceiverConstants:register(b1) {
    row_major float4x4 inverseProjection;
    row_major float4x4 shadowMatrix0; row_major float4x4 shadowMatrix1;
    row_major float4x4 shadowMatrix2; row_major float4x4 shadowMatrix3;
    float4 shadowClip; float4 shadowSun; float4 shadowMoon;
    float4 shadowControls0; float4 shadowControls1; float4 sceneSize;
};
Texture2D<float4> baseMap:register(t0); Texture2D<float4> normalMap:register(t1);
Texture2D<float4> ormMap:register(t2); Texture2D<float4> emissiveMap:register(t3);
TextureCube<float4> radianceMap:register(t4); TextureCube<float4> irradianceMap:register(t5);
Texture2D<float4> brdfMap:register(t6); StructuredBuffer<float4> skinRows:register(t7);
SamplerState materialSamplers[512]:register(s0);
SamplerState probeSampler:register(s512); SamplerState brdfSampler:register(s513);
Texture2D<float> shadowMap0:register(t8); Texture2D<float> shadowMap1:register(t9);
Texture2D<float> shadowMap2:register(t10); Texture2D<float> shadowMap3:register(t11);
SamplerComparisonState shadowSampler:register(s514);
TextureCubeArray<float4> pbrProbeRadiance:register(t12);
TextureCubeArray<float4> alphaProbeIrradiance:register(t13);
ByteAddressBuffer alphaProbeVolume:register(t14);
)")+nativeDirectionalShadowReceiverFunctions()+nativeAlphaProbeFunctions()+nativePbrProbeFunctions()+R"(
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow(max(0,(value+.055)/1.055),2.4),step(.04045,value));
}
float3 linearToSrgb(float3 value) {
    return lerp(value*12.92,1.055*pow(max(0,value),1.0/2.4)-.055,step(.0031308,value));
}
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed); weights/=dot(weights,float4(1,1,1,1));
    uint4 joints=(uint4)clamp(floor(packed),0,109);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint i=0;i<4;++i) {
        if(weights[i]==0) continue; uint at=joints[i]*3;
        row0+=skinRows[at]*weights[i]; row1+=skinRows[at+1]*weights[i]; row2+=skinRows[at+2]*weights[i];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
float2 meshUv(float2 uv,uint role) {
    float2 animated=mul(textureMatrix,float4(uv,0,1)).xy; animated.y=1-animated.y;
    float4 transform=textureTransforms[role*2]; float2 scaled=animated*transform.xy;
    float c=cos(transform.z),s=sin(transform.z);
    float2 result=float2(c*scaled.x+s*scaled.y,-s*scaled.x+c*scaled.y)+textureTransforms[role*2+1].xy;
    result.y=1-result.y; return result;
}
float4 meshTangent(float4 tangent,float3 normal) {
    float4 transform=textureTransforms[2]; float rotation=-transform.z;
    float2 weights=float2(cos(rotation),-sin(rotation))*sign(transform.xy);
    weights=mul((float2x2)textureMatrix,weights);
    weights.x+=1-abs(sign(sign(weights.x)+.5*sign(weights.y)));
    weights=normalize(weights); weights.y=-weights.y;
    float3 binormal=tangent.w*cross(normal,tangent.xyz);
    return float4(weights.x*tangent.xyz+weights.y*binormal,tangent.w*sign(transform.x)*sign(transform.y));
}
float swizzleComponent(float4 value,uint selector) {
    if(selector<4) return value[selector]; return selector==4?0:1;
}
float4 sampledSwizzle(float4 value,uint role) {
    uint4 s=textureSwizzles[role];
    return float4(swizzleComponent(value,s.x),swizzleComponent(value,s.y),
        swizzleComponent(value,s.z),swizzleComponent(value,s.w));
}
struct VIn { float3 position:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0;
    float4 color:COLOR0; float4 tangent:TANGENT; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float3 normal:NORMAL; float3 tangent:TANGENT;
    nointerpolation float tangentSign:TEXCOORD4; float4 color:COLOR0; float3 eye:TEXCOORD5;
    float3 shadowFragCoord:TEXCOORD6;
    float2 baseUv:TEXCOORD0; float2 normalUv:TEXCOORD1; float2 ormUv:TEXCOORD2; float2 emissiveUv:TEXCOORD3; };
VOut vs(VIn input) {
    VOut output; float3 n,t;
    if(drawData.x>.5) {
        float4x4 eyeTransform=mul(modelView,objectSkin(input.weights));
        output.eye=mul(eyeTransform,float4(input.position,1)).xyz;
        output.position=mul(modelViewProjection,float4(output.eye,1));
        n=mul(eyeTransform,float4(input.position+input.normal,1)).xyz-output.eye;
        t=mul(eyeTransform,float4(input.position+input.tangent.xyz,1)).xyz-output.eye;
    } else {
        output.eye=mul(modelView,float4(input.position,1)).xyz;
        output.position=mul(modelViewProjection,float4(input.position,1));
        n=mul(normalTransform,float4(input.normal,0)); t=mul(normalTransform,float4(input.tangent.xyz,0));
    }
    // Stock pbralphaV passes GL clip xyz, and pbralphaF divides xy by clip z.
    // Undo only the captured D3D depth conversion, preserving that varying.
    output.shadowFragCoord=float3(output.position.xy,2*output.position.z-output.position.w);
    n=normalize(n); float4 tangent=meshTangent(float4(t,input.tangent.w),n);
    output.normal=n; output.tangent=normalize(tangent.xyz); output.tangentSign=tangent.w;
    output.color=input.color; output.baseUv=meshUv(input.uv,0); output.normalUv=meshUv(input.uv,1);
    output.ormUv=meshUv(input.uv,2); output.emissiveUv=meshUv(input.uv,3); return output;
}
float3 probeDirection(float3 eye,float3 direction) {
    float3 toCenter=defaultProbe.xyz-eye; float along=dot(toCenter,direction);
    float distanceSquared=dot(toCenter,toCenter)-along*along;
    float distance=along+sqrt(max(0,defaultProbe.w*defaultProbe.w-distanceSquared));
    float3 fromProbe=eye+direction*distance-defaultProbe.xyz;
    return float3(dot(environment0.xyz,fromProbe),dot(environment1.xyz,fromProbe),dot(environment2.xyz,fromProbe));
}
void pbrPunctual(float3 dc,float3 sc,float rough,float3 n,float3 v,float3 l,
    out float nl,out float3 diff,out float3 spec) {
    rough=max(rough,8.0/255.0); float a=rough*rough,a2=a*a;
    float3 hv=l+v; float3 h=dot(hv,hv)>1e-20?normalize(hv):n;
    nl=clamp(dot(n,l),.001,1); float nv=clamp(abs(dot(n,v)),.001,1);
    float nh=saturate(dot(n,h)),vh=saturate(dot(v,h));
    float r90=saturate(max(sc.r,max(sc.g,sc.b))*25);
    float3 F=sc+(r90-sc)*pow(1-vh,5);
    float G=(2*nl/(nl+sqrt(a2+(1-a2)*nl*nl)))*(2*nv/(nv+sqrt(a2+(1-a2)*nv*nv)));
    float f=(nh*a2-nh)*nh+1,D=a2/(3.141592653589793*f*f);
    diff=(1-F)*dc/3.141592653589793; spec=F*G*D/(4*nl*nv);
}
float distanceAttenuation(float distance,float falloff) {
    float d=saturate(distance),window=saturate(1-d*d*d*d); window*=window;
    float base=1-saturate((d+falloff)/(1+falloff)); return base*base*window*2;
}
float3 localLight(uint index,float3 dc,float3 sc,float rough,float3 n,float3 eye,float3 v) {
    float3 lightColor=localDiffuse[index].rgb; float size=localDeferredAttenuation[index].x;
    float3 lv=localPosition[index].xyz-eye; float distance=length(lv);
    if(all(lightColor==0) || size<=0 || distance<=1e-20 || distance>size) return 0;
    lv/=distance; float spot=max(dot(-localDirection[index].xyz,lv),localAttenuation[index].z);
    float3 intensity=spot*spot*distanceAttenuation(distance/size,localDeferredAttenuation[index].y)*lightColor*3;
    float nl; float3 diff,spec; pbrPunctual(dc,sc,rough,n,v,lv,nl,diff,spec);
    return intensity*clamp(nl*(diff+spec),0,10)*(sunlight.w>.5?.9:1);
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

float4 ps(VOut input,bool front:SV_IsFrontFace):SV_Target {
    float side=dot(input.eye,waterPlane.xyz)+waterPlane.w; clip(alphaData.x>0?side:-side);
    float4 base=sampledSwizzle(baseMap.Sample(materialSamplers[samplerIndices.x],input.baseUv),0);
    // HAS_ALPHA_MASK compares the sampled alpha before vertex-color alpha.
    if(alphaData.y>.5 && base.a<factors.z) discard;
    float3 albedo=input.color.rgb*srgbToLinear(base.rgb);
    float3 tangentNormal=sampledSwizzle(normalMap.Sample(materialSamplers[samplerIndices.y],input.normalUv),1).xyz*2-1;
    tangentNormal.xy*=emissiveFactor.w;
    float3 b=input.tangentSign*cross(input.normal,input.tangent);
    float3 n=normalize(tangentNormal.x*input.tangent+tangentNormal.y*b+tangentNormal.z*input.normal)*(front?1:-1);
    float2 shadowUv=input.shadowFragCoord.xy/input.shadowFragCoord.z*.5+.5;
    float shadow=directionalVisibility(input.eye,n,shadowUv);
    float3 orm=sampledSwizzle(ormMap.Sample(materialSamplers[samplerIndices.z],input.ormUv),2).rgb;
    float rough=orm.g*factors.y,metal=orm.b*factors.x,ao=orm.r;
    float3 emissive=emissiveFactor.rgb*srgbToLinear(sampledSwizzle(
        emissiveMap.Sample(materialSamplers[samplerIndices.w],input.emissiveUv),3).rgb);
    float3 sunlit,amblit,additive,atten;
    atmosphericVars(input.eye,n,lightDirection.xyz,true,sunlit,amblit,additive,atten);
    if(sunlight.w>.5) sunlit*=1.35;
    float3 v=dot(input.eye,input.eye)>1e-20?-normalize(input.eye):float3(0,0,1);
    float3 irradiance=amblit,radiance=0;
    if(drawData.w>1.5) {
        pbrSpatialProbes(input.eye,n,normalize(reflect(input.eye,n)),amblit,
            rough*environment0.w,sunlight.w<.5,irradiance,radiance);
    } else if(drawData.w>.5) {
        radiance=max(0,radianceMap.SampleLevel(probeSampler,probeDirection(input.eye,
            normalize(reflect(-v,n))),rough*environment0.w).rgb)*environment1.w;
        if(sunlight.w<.5) {
            float scale=environment2.w;
            float3 tap=max(0,irradianceMap.SampleLevel(probeSampler,probeDirection(input.eye,n),0).rgb)*scale;
            irradiance=lerp(amblit,tap,min(scale,1));
        }
    }
    float3 dc=albedo*.96*(1-metal),sc=lerp(.04.xxx,albedo,metal);
    float nv=clamp(abs(dot(n,v)),.001,1);
    float2 brdf=brdfMap.SampleLevel(brdfSampler,float2(nv,1-rough),0).rg;
    float3 iblSpec=radiance*(sc*brdf.x+brdf.y)*ao;
    float nl; float3 diff,spec; pbrPunctual(dc,sc,rough,n,v,lightDirection.xyz,nl,diff,spec);
    float3 color=irradiance*dc*ao;
    if(sunlight.w>.5) {
        float3 finalAmbient=srgbToLinear(irradiance*.9)*dc;
        float3 sun=srgbToLinear(linearToSrgb(min(pow(nl,1.2),shadow).xxx)*sunlit*.7)*3.141592653589793;
        float3 finalSun=clamp(sun*((diff+spec)*shadow),0,10);
        color=srgbToLinear(linearToSrgb(finalAmbient)+linearToSrgb(finalSun)*1.1);
    } else color+=clamp(nl*(diff+spec),0,10)*sunlit*3*shadow;
    color+=iblSpec+emissive;
    if(drawData.y>.5) {
        [unroll] for(uint index=1;index<8;++index) color+=localLight(index,dc,sc,rough,n,input.eye,v);
    }
    if(drawData.z>.5) color=skyAndWaterFog(input.eye,color,additive,atten);
    return float4(clamp(color*(sunlight.w>.5?1.1:1)*lightDirection.w,0,65504),max(base.a*input.color.a,0));
}
)";
    return shader.c_str();
}

inline const char* nativePbrAlphaClass2Shader()
{
    static const std::string shader=[] {
        std::string source=nativePbrAlphaShader();
        source.insert(source.find("float3 probeDirection("),class2CpuSkyShaderFunctions());
        const auto begin=source.find("    float3 irradiance=amblit,radiance=0;");
        const auto end=source.find("    float3 dc=albedo",begin);
        if(begin==std::string::npos || end==std::string::npos)
            throw std::logic_error("pbr-alpha-class2-provider");
        source.replace(begin,end-begin,R"(    float3 irradiance=nativeClass2Ambient(amblit,environment0.w);
    float3 reflected=normalize(reflect(input.eye,n));
    float3 direction=nativeClass2Direction(reflected,environment0.xyz,environment1.xyz,environment2.xyz);
    float3 radiance=srgbToLinear(radianceMap.SampleLevel(probeSampler,direction,0).rgb);
)");
        return source;
    }();
    return shader.c_str();
}

// Keep the public non-SSR source and frozen forward scalar fixtures intact.
// The opt-in specialization adds only the transparent radiance provider.
inline const char* nativePbrAlphaSsrShader()
{
    static const std::string shader=[] {
        std::string source=nativePbrAlphaShader();
        const std::string boundary="    float3 dc=albedo*.96*(1-metal),sc=lerp(.04.xxx,albedo,metal);";
        source.insert(source.find(boundary),
            "    nativePbrAlphaSsrRadiance(shadowUv,input.eye,n,rough,radiance);\n");
        return ssrShaderFunctions(15,16,515,2)+source;
    }();
    return shader.c_str();
}
}
