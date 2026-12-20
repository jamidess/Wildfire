// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native static/rigged simple/fullbright forward alpha. The shader expressions below
// are derived from Linden Research's viewer LGPL 2.1 alphaV/alphaF/fullbrightF,
// atmosphericsFuncs/atmosphericsF and waterFogF GLSL sources (2007-2022).
#pragma once

#include "firedodo_native_alpha_blend.h"
#include "firedodo_native_alpha_scene_recording.h"
#include "firedodo_native_grass_resources.h"
#include "firedodo_native_pbr_lighting.h"
#include "firedodo_native_probe_ordinary_receiver.h"
#include "firedodo_native_impostor_modern_source.h"
#include "firedodo_native_impostor_completed_receiver.h"
#include "firedodo_native_water_probe_resources.h"
#include "firedodo_native_reflection_probe_cube_input.h"
#include "firedodo_native_alpha_probe_resources.h"
#include "firedodo_native_alpha_probe_shader.h"
#include "firedodo_native_directional_shadow_forward.h"
#include "firedodo_native_directional_shadow_shader.h"
#include "firedodo_native_impostor_contact.h"

#include <d3dcompiler.h>
#include <string>
#include <cstring>
#include <stdexcept>
#include <wrl/client.h>

namespace firedodo_native
{
inline const char* nativeAlphaBlendShader()
{
    static const std::string shader=std::string(R"(
cbuffer AlphaConstants:register(b0) {
    row_major float4x4 modelViewProjection;
    row_major float4x4 modelView;
    row_major float3x4 normalTransform;
    float4 textureRow0; float4 textureRow1;
    float4 waterPlane; float4 alphaData; uint4 textureSwizzle;
    float4 lightDirection; float4 sunlight; float4 ambient;
    float4 lightNorm; float4 blueDensity; float4 atmosphere;
    float4 blueHorizon; float4 glow; float4 waterFogColor; float4 fog;
    float4 skinData;
    float4 particleData;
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
#ifdef IMPOSTOR_CONTACT_SHADOWS
cbuffer ImpostorContactConstants:register(b2) {
    row_major float4x4 contactProjection;
    row_major float4x4 contactInverseProjection;
    float4 contactViewport; float4 contactControl;
};
Texture2D<float> impostorContactDepth:register(t9);
SamplerState impostorContactSampler:register(s3);
#endif
Texture2D<float4> diffuseMap:register(t0);
SamplerState diffuseSampler:register(s0);
StructuredBuffer<float4> skinRows:register(t1);
TextureCube<float4> irradianceMap:register(t2);
SamplerState probeSampler:register(s1);
Texture2D<float> shadowMap0:register(t3); Texture2D<float> shadowMap1:register(t4);
Texture2D<float> shadowMap2:register(t5); Texture2D<float> shadowMap3:register(t6);
SamplerComparisonState shadowSampler:register(s2);
TextureCubeArray<float4> alphaProbeIrradiance:register(t7);
ByteAddressBuffer alphaProbeVolume:register(t8);
)")+nativeDirectionalShadowReceiverFunctions()+nativeAlphaProbeFunctions()+R"(
struct VIn { float3 position:POSITION; float3 normal:NORMAL;
    float2 uv:TEXCOORD0; float4 color:COLOR0; float4 weights:BLENDWEIGHT0; };
struct VOut { float4 position:SV_Position; float3 eye:TEXCOORD1;
    float3 shadowFragCoord:TEXCOORD2;
    float3 normal:NORMAL; float2 uv:TEXCOORD0; float4 color:COLOR0; };
float3 srgbToLinear(float3 value) {
    return lerp(value/12.92,pow(max(0,(value+.055)/1.055),2.4),step(.04045,value));
}
float3 linearToSrgb(float3 value) {
    return lerp(value*12.92,1.055*pow(max(0,value),1.0/2.4)-.055,step(.0031308,value));
}
float swizzleValue(float4 value,uint selector) {
    if(selector<4) return value[selector]; return selector==4?0:1;
}
float4x4 objectSkin(float4 packed) {
    float4 weights=frac(packed);
    weights/=dot(weights,float4(1,1,1,1));
    // CPU validation proves all nonzero influences are in this actual palette.
    // Clamping to its end is equivalent to the GLSL global110 clamp for every
    // admitted influence, and keeps unused zero-weight lanes in bounds too.
    uint4 joints=(uint4)clamp(floor(packed),0,skinData.y-1);
    float4 row0=0,row1=0,row2=0;
    [unroll] for(uint influence=0;influence<4;++influence) {
        if(weights[influence]==0) continue;
        uint base=joints[influence]*3;
        row0+=skinRows[base]*weights[influence];
        row1+=skinRows[base+1]*weights[influence];
        row2+=skinRows[base+2]*weights[influence];
    }
    return float4x4(row0,row1,row2,float4(0,0,0,1));
}
VOut vs(VIn input) {
    VOut output; float4 position=float4(input.position,1);
    if(skinData.x>1.5) {
        int joint=(int)floor(input.weights.x); float weight=frac(input.weights.x);
        float4 row0,row1,row2;
        [branch] if(joint==14) {
            row0=skinRows[14]; row1=skinRows[29]; row2=skinRows[44];
        } else {
            row0=lerp(skinRows[joint],skinRows[joint+1],weight);
            row1=lerp(skinRows[joint+15],skinRows[joint+16],weight);
            row2=lerp(skinRows[joint+30],skinRows[joint+31],weight);
        }
        float4 eye=float4(dot(row0,position),dot(row1,position),dot(row2,position),1);
        output.eye=eye.xyz; output.position=mul(modelViewProjection,eye);
        output.normal=normalize(float3(dot(row0.xyz,input.normal),
            dot(row1.xyz,input.normal),dot(row2.xyz,input.normal)));
    } else if(skinData.x>.5) {
        float4x4 transform=mul(modelView,objectSkin(input.weights));
        float4 eye=mul(transform,position);
        output.position=mul(modelViewProjection,eye);
        output.eye=eye.xyz;
        // alphaV HAS_SKIN uses this endpoint difference, rather than the
        // static inverse-transpose normal matrix, including scaled joints.
        float3 transformed=mul(transform,float4(input.position+input.normal,1)).xyz-eye.xyz;
        output.normal=alphaData.y>.5?float3(0,0,1):
            transformed*rsqrt(max(dot(transformed,transformed),1e-20));
    } else {
        output.position=mul(modelViewProjection,position);
        output.eye=mul(modelView,position).xyz;
        float3 transformed=mul(normalTransform,float4(input.normal,0));
        output.normal=alphaData.y>.5?float3(0,0,1):
            transformed*rsqrt(max(dot(transformed,transformed),1e-20));
    }
    // alphaV preserves GL clip xyz with the actual linked near_clip added to z.
    output.shadowFragCoord=skinData.x>1.5?output.eye+float3(0,0,skinData.z):
        float3(output.position.xy,2*output.position.z-output.position.w+skinData.z);
    float4 uv=float4(input.uv,0,1);
    output.uv=float2(dot(textureRow0,uv),dot(textureRow1,uv));
    output.color=input.color; return output;
}
// Forward alpha has no ambient occlusion. Lit ordinary surfaces and particles use
// their actual seven hardware lights. Modern ordinary surfaces can sample owned
// spatial irradiance; particles retain their default-only irradiance path.
// Directional maps use the native receiver of other forward materials.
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
float3 defaultProbeDirection(float3 eye,float3 normal) {
    float3 toCenter=defaultProbe.xyz-eye;
    float along=dot(toCenter,normal);
    float distanceSquared=dot(toCenter,toCenter)-along*along;
    float distance=along+sqrt(max(0,defaultProbe.w*defaultProbe.w-distanceSquared));
    float3 direction=eye+normal*distance-defaultProbe.xyz;
    return float3(dot(environment0.xyz,direction),dot(environment1.xyz,direction),
        dot(environment2.xyz,direction));
}
float3 forwardLocalLight(float3 diffuse,float3 eye,float3 normal,uint index,bool wrapped) {
    float4 attenuation=localAttenuation[index];
    float falloffFactor=12*attenuation.y-9;
    // The stock legacy-alpha workaround reconstructs the former light radius.
    // A zero attenuation coefficient is an inactive slot, with zero diffuse.
    if(attenuation.x==0 || dot(localDiffuse[index].xyz,localDiffuse[index].xyz)==0) return 0;
    float radius=falloffFactor/attenuation.x;
    float3 lightVector=localPosition[index].xyz-eye;
    float distance=length(lightVector);
    if(distance<=0 || radius<=0 || attenuation.y==0) return 0;
    lightVector/=distance;
    distance/=radius;
    float distanceAtten=saturate(1-(distance-(1-attenuation.y))/attenuation.y);
    distanceAtten=distanceAtten*distanceAtten*2;
    if(distanceAtten<=0) return 0;
    float spot=max(dot(-localDirection[index].xyz,lightVector),attenuation.z);
    float angular=dot(normal,lightVector);
    if(wrapped) angular=(angular+.35)/1.35;
    float lit=saturate(spot*spot*max(0,angular)*distanceAtten);
    return max(0,lit*localDiffuse[index].xyz*diffuse*(sunlight.w>.5?.9:1));
}
// This explicit source-only contact receiver samples a private native D24
// snapshot produced before this eye invocation. The writable atlas DSV is never
// sampled. gl_FragCoord remains independent of the PCF linked screen_res.
#ifdef IMPOSTOR_CONTACT_SHADOWS
float impostorContactVisibility(float3 position,float3 normal,float3 direction,float2 fragment) {
    float nDotL=saturate(dot(normal,direction)); if(nDotL<=.02) return 1;
    float3 origin=position+normal*max(.008*(1-nDotL),.004)+direction*.004;
    float dither=frac(52.9829189*frac(dot(fragment,float2(.06711056,.00583715))));
    float occlusion=0;
    [loop] for(int index=0;index<10;++index) {
        float t=(index+dither)/10;
        float rayDistance=.006+pow(t,1.3)*(.4-.006);
        float3 ray=origin+direction*rayDistance;
        float4 projected=mul(contactProjection,float4(ray,1));
        if(projected.w<=.0001) break;
        float2 uv=projected.xy/projected.w*.5+.5;
        if(uv.x<.002 || uv.x>.998 || uv.y<.002 || uv.y>.998) break;
        float depth=impostorContactDepth.SampleLevel(impostorContactSampler,float2(uv.x,1-uv.y),0);
        if(depth>=.9999) continue;
        float denominator=2*depth-1+contactProjection[2][2];
        if(abs(denominator)<.00001) continue;
        float sceneZ=-contactProjection[2][3]/denominator;
        float difference=sceneZ-ray.z,thickness=.02+rayDistance*.1;
        if(difference>.003 && difference<thickness) {
            float4 geometry=mul(contactInverseProjection,float4(uv*2-1,2*depth-1,1));
            geometry.xyz/=geometry.w;
            if(dot(geometry.xyz-position,normal)>.006 && length(geometry.xyz-ray)<.4) {
                float depthFalloff=1-smoothstep(.003,thickness,difference);
                float distanceFalloff=1-smoothstep(.16,.4,rayDistance);
                float2 border=min(uv,1-uv);
                float edgeFade=smoothstep(0,.05,min(border.x,border.y));
                occlusion=max(occlusion,depthFalloff*distanceFalloff*edgeFade);
                if(occlusion>=.95) break;
            }
        }
    }
    return saturate(1-occlusion);
}
#endif
float4 ps(VOut input):SV_Target {
    float side=dot(input.eye,waterPlane.xyz)+waterPlane.w;
    // IS_AVATAR_SKIN deliberately bypasses waterClip; its fog remains active.
    if(skinData.x<1.5) clip(alphaData.z>0?side:-side);
    float4 tap=diffuseMap.Sample(diffuseSampler,input.uv);
    tap=float4(swizzleValue(tap,textureSwizzle.x),swizzleValue(tap,textureSwizzle.y),
        swizzleValue(tap,textureSwizzle.z),swizzleValue(tap,textureSwizzle.w));
    float finalAlpha=skinData.x>1.5?tap.a:tap.a*input.color.a;
    clip((alphaData.y>.5?tap.a:finalAlpha)-alphaData.x);
    float3 albedo=srgbToLinear(skinData.x>1.5?tap.rgb:tap.rgb*input.color.rgb);
    float3 sunlit,amblit,additive,atten;
    bool lit=alphaData.y<.5;
    atmosphericVars(input.eye,input.normal,lit?lightDirection.xyz:float3(0,0,0),lit,
        sunlit,amblit,additive,atten);
    float3 color=albedo;
    if(lit) {
        float2 shadowUv=input.shadowFragCoord.xy/input.shadowFragCoord.z*.5+.5;
        // Stock samples the original interpolated normal for ambient/probes
        // and the directional receiver before any particle volume normal.
        float shadow=directionalVisibility(input.eye,input.normal,shadowUv);
        #ifdef IMPOSTOR_CONTACT_SHADOWS
        if(contactControl.x>.5) {
            float3 contactDirection=normalize(shadowSun.w>.5?shadowSun.xyz:shadowMoon.xyz);
            float directional=saturate(dot(input.normal,contactDirection));
            float3 shadowPosition=input.eye+contactDirection*(1-directional)*shadowControls0.w*2;
            // Stock returns before contact beyond the actual final split.
            if(shadowPosition.z>-shadowClip.w && shadow>.05 && -input.eye.z<32 && directional>.001) {
                float2 fragment=float2(input.position.x,contactViewport.w-input.position.y);
                float contact=impostorContactVisibility(input.eye,input.normal,contactDirection,fragment);
                shadow=min(shadow,lerp(1,contact,saturate((32-(-input.eye.z))*.12)));
            }
        }
        #endif
        float3 irradiance=amblit;
        if(particleData.w>1.5 && particleData.x<.5 && sunlight.w<.5) {
            irradiance=alphaSpatialIrradiance(input.eye,input.normal,amblit);
        } else if(particleData.w>.5 && sunlight.w<.5) {
            float scale=environment2.w;
            float3 tap=max(0,irradianceMap.SampleLevel(probeSampler,
                defaultProbeDirection(input.eye,input.normal),0).rgb)*scale;
            irradiance=lerp(amblit,tap,min(scale,1));
        }
        if(particleData.x>.5) {
            float3 normal=input.normal;
            bool wrapped=particleData.y>.5;
            if(sunlight.w>.5) sunlit*=1.35;
            if(wrapped) {
                float2 uv=input.uv-.5;
                float distanceSquared=dot(uv,uv);
                if(distanceSquared<.25)
                    normal=normalize(float3(uv*2,sqrt(max(0,.25-distanceSquared))*2));
                float direct=saturate((dot(normal,lightDirection.xyz)+.35)/1.35);
                float3 view=-input.eye/max(length(input.eye),1e-20);
                float scatter=pow(saturate(dot(view,lightDirection.xyz)),3.5)*.40;
                color=(irradiance+(direct*shadow+scatter*shadow)*sunlit)*albedo;
            } else {
                float direct=saturate(dot(normal,lightDirection.xyz));
                if(sunlight.w>.5) {
                    direct=min(pow(direct,1.2),shadow);
                    color=srgbToLinear(irradiance*.9+linearToSrgb(direct.xxx)*sunlit*.7)*albedo;
                } else color=(irradiance+min(direct,shadow)*sunlit)*albedo;
            }
            if(particleData.z>.5)
                [unroll] for(uint index=1;index<8;++index)
                    color+=forwardLocalLight(albedo,input.eye,normal,index,wrapped);
        } else {
            float direct=saturate(dot(input.normal,lightDirection.xyz));
            if(sunlight.w>.5) {
                direct=min(pow(direct,1.2),shadow);
                sunlit*=1.35;
                color=srgbToLinear(irradiance*.9+linearToSrgb(direct.xxx)*sunlit*.7)*albedo;
            } else color=(irradiance+min(direct,shadow)*sunlit)*albedo;
            // Stock alphaF adds the draw's hardware point/cone lights in linear
            // color before fog; ordinary surfaces keep their interpolated normal.
            if(particleData.z>.5)
                [unroll] for(uint index=1;index<8;++index)
                    color+=forwardLocalLight(albedo,input.eye,input.normal,index,false);
        }
    }
    if(alphaData.w>.5) color=skyAndWaterFog(input.eye,color,additive,atten);
    if(lit && sunlight.w>.5) color*=1.1;
    return float4(clamp(color*lightDirection.w,0,65504),max(finalAlpha,0));
}
)";
    return shader.c_str();
}

enum class AlphaBlendTargetScope { MainScene,ImpostorAvatarAlpha };

// Appends actual ordered native mesh draws into the whole-frame scene while
// its color is RENDER_TARGET and its depth is DEPTH_WRITE. Both target states
// are preserved. This owner retains every texture staging buffer, descriptor,
// vertex/index and constant buffer until the caller's submission retires.
// It has no queue or fence. Ordered ranges may interleave shader families, but
// each draw and every upload belong to one immutable target/list generation.
inline const char* nativeAlphaBlendClass2Shader()
{
    static const std::string shader=[] {
        std::string source=nativeAlphaBlendShader();
        const auto begin=source.find("        float3 irradiance=amblit;");
        const auto end=source.find("        if(particleData.x>.5) {",begin);
        if(begin==std::string::npos || end==std::string::npos)
            throw std::logic_error("alpha-blend-class2-provider");
        source.replace(begin,end-begin,
            "        float3 irradiance=nativeClass2Ambient(amblit,environment0.w);\n");
        source.insert(source.find("float3 defaultProbeDirection("),class2CpuSkyShaderFunctions());
        return source;
    }();
    return shader.c_str();
}

// The optional explicit impostor scope admits only avatar alpha into source
// RGBA8/D24 targets. MainScene keeps its established RGBA16F/D32 contract.
class AlphaBlendSceneRecorder final:public AlphaSceneRecording
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    Com<IUnknown> mDevice;
    GrassResourceSet mResources;
    Com<ID3D12RootSignature> mRoot;
    Com<ID3D12DescriptorHeap> mRtv,mDsv;
    ReflectionProbeCubeInput mIrradiance;
    // SIMPLE/particles sample only IR, but keep the complete selected native
    // publication pair independently alive with this immutable recorder.
    ReflectionProbeGpuSourceInputs mNativeDefaults;
    ImpostorModernSourceNativeInputs mImpostorNativeInputs;
    AlphaProbeResources mSpatialProbes;
    std::shared_ptr<NativeOrdinaryProbeResources> mOrdinaryProbes;
    Com<ID3D12Resource> mConstants,mShadowConstants,mContactConstants,mContactDepth,mSkinPalette,mColor,mDepth;
    std::array<Com<ID3D12Resource>,4> mShadowMaps;
    Com<ID3D12GraphicsCommandList> mList;
    std::vector<UINT64> mSkinOffsets;
    std::vector<std::uint8_t> mRecordedDraws;
    struct Pipeline { AlphaBlendDrawState state; Com<ID3D12PipelineState> value; };
    std::vector<Pipeline> mPipelines;
    std::vector<unsigned> mDrawPipelines;
    GrassIdentity mIdentity;
    Extent mExtent;
    AlphaBlendTargetScope mTargetScope=AlphaBlendTargetScope::MainScene;
    std::size_t mFullbrightCount=0,mRiggedCount=0,mAvatarDrawCount=0;
    std::size_t mDirectionalShadowReceiverCount=0,mDirectionalShadowParticleCount=0;
    std::size_t mSimpleLocalLightDrawCount=0,mSimpleSpotLightDrawCount=0;
    std::size_t mSimpleActiveLocalLightCount=0,mSimpleRiggedLocalLightDrawCount=0;
    std::size_t mSimpleDefaultIrradianceDrawCount=0,mRiggedSimpleDefaultIrradianceDrawCount=0;
    std::size_t mSimpleSpatialIrradianceDrawCount=0,mRiggedSimpleSpatialIrradianceDrawCount=0;
    bool mAttempted=false,mCreated=false,mRecorded=false,mPoisoned=false;
    bool mHasIrradiance=false,mProbeUploaded=false,mHasSpatialProbes=false,mSpatialProbeUploaded=false;
    bool mDirectionalShadowsEnabled=false,mContactEnabled=false,mGeometryMetadata=false;
    Com<ID3D12Resource> mGeometry;
    std::shared_ptr<const DirectionalShadowRenderer::RecordingProof> mPreparedShadowProof;
    std::vector<Com<IUnknown>> mPreparedShadowDependencies;
    UINT mSrvStep=0,mTextureCount=0;
    static constexpr unsigned constantWords=256,constantStride=1024;
    static_assert(constantWords*sizeof(float)==constantStride,"Forward alpha light constants fit aligned CBVs");

    static D3D12_BLEND blendFactor(std::uint32_t value,bool alpha)
    {
        switch(value) {
        case 0:return D3D12_BLEND_ZERO;
        case 1:return D3D12_BLEND_ONE;
        case 0x0300:return alpha?D3D12_BLEND_SRC_ALPHA:D3D12_BLEND_SRC_COLOR;
        case 0x0301:return alpha?D3D12_BLEND_INV_SRC_ALPHA:D3D12_BLEND_INV_SRC_COLOR;
        case 0x0302:return D3D12_BLEND_SRC_ALPHA;
        case 0x0303:return D3D12_BLEND_INV_SRC_ALPHA;
        case 0x0304:return D3D12_BLEND_DEST_ALPHA;
        case 0x0305:return D3D12_BLEND_INV_DEST_ALPHA;
        case 0x0306:return alpha?D3D12_BLEND_DEST_ALPHA:D3D12_BLEND_DEST_COLOR;
        case 0x0307:return alpha?D3D12_BLEND_INV_DEST_ALPHA:D3D12_BLEND_INV_DEST_COLOR;
        case 0x0308:return alpha?D3D12_BLEND_ONE:D3D12_BLEND_SRC_ALPHA_SAT;
        default:return D3D12_BLEND_ZERO;
        }
    }
    static D3D12_BLEND_OP blendEquation(std::uint32_t value)
    {
        switch(value) {
        case 0x8007:return D3D12_BLEND_OP_MIN;
        case 0x8008:return D3D12_BLEND_OP_MAX;
        case 0x800A:return D3D12_BLEND_OP_SUBTRACT;
        case 0x800B:return D3D12_BLEND_OP_REV_SUBTRACT;
        default:return D3D12_BLEND_OP_ADD;
        }
    }
    static bool samePipeline(const AlphaBlendDrawState& a,const AlphaBlendDrawState& b)
    {
        return a.depthTest==b.depthTest && a.depthWrite==b.depthWrite &&
            a.depthFunction==b.depthFunction && a.cullMode==b.cullMode &&
            a.blendEnabled==b.blendEnabled && a.blendSource==b.blendSource &&
            a.blendDestination==b.blendDestination && a.alphaBlendSource==b.alphaBlendSource &&
            a.alphaBlendDestination==b.alphaBlendDestination &&
            a.blendEquationRgb==b.blendEquationRgb && a.blendEquationAlpha==b.blendEquationAlpha &&
            a.colorWriteMask==b.colorWriteMask;
    }
    bool sameDevice(ID3D12DeviceChild* value) const
    {
        Com<ID3D12Device> device; Com<IUnknown> identity;
        return value && SUCCEEDED(value->GetDevice(IID_PPV_ARGS(&device))) &&
            SUCCEEDED(device.As(&identity)) && identity.Get()==mDevice.Get();
    }
    bool shadowAliases(ID3D12Resource* resource) const {
        if(!resource) return false;
        for(const auto& map:mShadowMaps) if(map.Get()==resource) return true;
        return false;
    }
    bool probeAliases(ID3D12Resource* resource) const {
        return mIrradiance.aliases(resource) || mNativeDefaults.aliases(resource) ||
            (mOrdinaryProbes && mOrdinaryProbes->aliases(resource));
    }
public:
    AlphaBlendSceneRecorder()=default;
    AlphaBlendSceneRecorder(const AlphaBlendSceneRecorder&)=delete;
    AlphaBlendSceneRecorder& operator=(const AlphaBlendSceneRecorder&)=delete;
    static bool validTargetScope(AlphaBlendTargetScope scope,const AlphaBlendSnapshot& snapshot,
        const GrassFrameView& view,const TerrainLightingParameters& lighting)
    {
        if(!snapshot.ready() || !view.valid(snapshot.states().size()) || !lighting.valid()) return false;
        if(scope==AlphaBlendTargetScope::MainScene) return true;
        // The actual avatar alphaV/alphaF program never pre-exposes its output.
        // Quantization must happen at the RGBA8 draw, not after a float replay.
        if(scope!=AlphaBlendTargetScope::ImpostorAvatarAlpha || view.width>512 || view.height>512 ||
           lighting.preExposure!=1.f) return false;
        for(std::size_t index=0;index<snapshot.states().size();++index)
        {
            const auto& state=snapshot.states()[index];
            if(!state.valid() || !state.avatarSkin.enabled || state.fullbright || state.particle ||
               state.useLitParticles || snapshot.geometry().draws()[index].skinned ||
               !view.matrices[index].skin.joints.empty()) return false;
        }
        return true;
    }
    AlphaBlendTargetScope targetScope() const { return mTargetScope; }
    bool ready() const override { return mCreated; }
    bool recorded() const override { return mRecorded; }
    bool matchesDevice(ID3D12Device* device) const override
    {
        Com<IUnknown> identity;
        return mCreated && device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==mDevice.Get();
    }
    Id frame() const override { return mIdentity.frame; }
    Extent extent() const override { return mExtent; }
    std::size_t drawCount() const override { return mCreated?mDrawPipelines.size():0; }
    std::size_t fullbrightCount() const override { return mCreated?mFullbrightCount:0; }
    std::size_t riggedCount() const { return mCreated?mRiggedCount:0; }
    std::size_t avatarDrawCount() const { return mCreated?mAvatarDrawCount:0; }
    // Execution-path coverage: counts do not imply visibility or a nonzero
    // contribution at every pixel of a submitted transparent draw.
    std::size_t simpleLocalLightDrawCount() const { return mCreated?mSimpleLocalLightDrawCount:0; }
    std::size_t simpleSpotLightDrawCount() const { return mCreated?mSimpleSpotLightDrawCount:0; }
    std::size_t simpleActiveLocalLightCount() const { return mCreated?mSimpleActiveLocalLightCount:0; }
    std::size_t simpleRiggedLocalLightDrawCount() const { return mCreated?mSimpleRiggedLocalLightDrawCount:0; }
    std::size_t simpleDefaultIrradianceDrawCount() const { return mCreated?mSimpleDefaultIrradianceDrawCount:0; }
    std::size_t riggedSimpleDefaultIrradianceDrawCount() const { return mCreated?mRiggedSimpleDefaultIrradianceDrawCount:0; }
    std::size_t simpleSpatialIrradianceDrawCount() const { return mCreated?mSimpleSpatialIrradianceDrawCount:0; }
    std::size_t riggedSimpleSpatialIrradianceDrawCount() const { return mCreated?mRiggedSimpleSpatialIrradianceDrawCount:0; }
    bool directionalShadowsEnabled() const { return mCreated && mDirectionalShadowsEnabled; }
    bool nativeDefaultProbes() const { return mCreated && (mIrradiance.native() || mOrdinaryProbes); }
    bool completedSpatialProbes() const { return mCreated && mOrdinaryProbes && mImpostorNativeInputs.completedSpatial(); }
    unsigned defaultProbeUploadCount() const { return mCreated && mHasIrradiance && !mIrradiance.native()?1u:0u; }
    std::size_t directionalShadowReceiverCount() const {
        return directionalShadowsEnabled()?mDirectionalShadowReceiverCount:0;
    }
    std::size_t directionalShadowParticleCount() const {
        return directionalShadowsEnabled()?mDirectionalShadowParticleCount:0;
    }

    HRESULT create(ID3D12Device* device,const AlphaBlendSnapshot& snapshot,
        const GrassFrameView& view,const TerrainLightingParameters& lighting,
        std::string* diagnostics=nullptr,const AlphaBlendAtmosphereParameters* atmosphere=nullptr,
        const TerrainPbrLightingSnapshot* pbr=nullptr,
        const DirectionalShadowRenderer* directionalShadows=nullptr,
        const AlphaProbeSnapshot* spatialProbes=nullptr,
        AlphaBlendTargetScope scope=AlphaBlendTargetScope::MainScene,
        bool prepareImpostorShadows=false,
        const DirectionalShadowParameters* shadowReceiver=nullptr,
        const std::array<float,2>* shadowScreenResolution=nullptr,
        const ImpostorContactShadowParameters* contact=nullptr,
        bool geometryMetadata=false,
        const ReflectionProbeGpuSourceInputs* nativeDefaults=nullptr,
        const ImpostorModernSourceNativeInputs* impostorNativeInputs=nullptr,
        std::shared_ptr<NativeOrdinaryProbeResources> ordinaryProbes={})
    {
        if(diagnostics) diagnostics->clear();
        if(mAttempted) return E_UNEXPECTED;
        ReflectionProbeGpuSourceInputs nativeInputs;
        ReflectionProbeSourceInputs nativeMetadata;
        const ReflectionProbeSourceInputs* nativeMetadataPointer=nullptr;
        // A completed main-scene pair alone grants no source permissions. The
        // impostor route also requires its independently captured source packet
        // and sealed same-publication binding; all existing source view/skin,
        // shadow, D24 contact and geometry admission below remains unchanged.
        const bool completedSource=impostorNativeInputs && impostorNativeInputs->completedSpatial();
        if(impostorNativeInputs && (scope!=AlphaBlendTargetScope::ImpostorAvatarAlpha ||
            !pbr || lighting.classicMode!=0.f || spatialProbes ||
            (completedSource?(!ordinaryProbes || nativeDefaults || !impostorCompletedProbeResourcesMatch(
                *impostorNativeInputs,ordinaryProbes,device,snapshot.identity().frame,pbr)):
                (!nativeDefaults || ordinaryProbes)) ||
            !impostorNativeInputs->validFor(snapshot.identity().frame,*pbr) ||
            !impostorNativeInputs->gpuInputs() ||
            !impostorNativeInputs->gpuInputs()->matchesDevice(device) ||
            !impostorNativeInputs->gpuInputs()->matches(impostorNativeInputs->metadata()) ||
            (!completedSource && !nativeDefaults->matches(impostorNativeInputs->metadata())))) {
            if(diagnostics) *diagnostics="impostor-native-default-probe-source-publication-or-packet";
            return E_INVALIDARG;
        }
        if(ordinaryProbes && (nativeDefaults || spatialProbes ||
            (impostorNativeInputs && !completedSource) ||
            (scope!=AlphaBlendTargetScope::MainScene && !completedSource) ||
            !nativeOrdinaryProbeLightingValid(ordinaryProbes,device,snapshot.identity().frame,pbr)))return E_INVALIDARG;
        if(nativeDefaults || ordinaryProbes) {
            nativeInputs=ordinaryProbes?ordinaryProbes->defaultInputs():*nativeDefaults;
            const bool admittedSource=scope==AlphaBlendTargetScope::ImpostorAvatarAlpha && impostorNativeInputs;
            if((scope!=AlphaBlendTargetScope::MainScene && !admittedSource) || !pbr || spatialProbes ||
                !nativeInputs.matchesDevice(device) ||
                nativeInputs.radiance.info().kind!=ReflectionProbeArtifactKind::Radiance ||
                !nativeInputs.irradiance.valid() ||
                nativeInputs.radiance.info().generation!=nativeInputs.irradiance.info().generation) {
                if(diagnostics) *diagnostics="simple-native-default-probe-policy-device-scope";
                return E_INVALIDARG;
            }
            nativeMetadata=nativeInputs.metadata();nativeMetadataPointer=&nativeMetadata;
            if(!pbr->validFor(snapshot.identity().frame,nativeMetadataPointer)) {
                if(diagnostics) *diagnostics="simple-native-default-probe-packet-frame-or-banks";
                return E_INVALIDARG;
            }
            if(directionalShadows) for(unsigned cascade=0;cascade<4;++cascade)
                if(nativeInputs.aliases(directionalShadows->resource(cascade))) return E_INVALIDARG;
        }
        if(!device || !snapshot.ready() || !view.valid(snapshot.states().size()) ||
           (geometryMetadata && scope!=AlphaBlendTargetScope::ImpostorAvatarAlpha) ||
           (contact && (!contact->valid({view.width,view.height}) ||
                scope!=AlphaBlendTargetScope::ImpostorAvatarAlpha ||
                (contact->enabled && (!prepareImpostorShadows || !shadowReceiver || !shadowReceiver->enabled)))) ||
           !lighting.valid() || (atmosphere && !atmosphere->valid()) ||
           !directionalShadowForwardInputsValid(device,snapshot.identity().frame,directionalShadows,prepareImpostorShadows) ||
           !directionalShadowForwardReceiverValid(directionalShadows,shadowReceiver,shadowScreenResolution) ||
           !validTargetScope(scope,snapshot,view,lighting) ||
           (prepareImpostorShadows && (scope!=AlphaBlendTargetScope::ImpostorAvatarAlpha || !directionalShadows)) ||
           ((shadowReceiver || shadowScreenResolution) &&
                (scope!=AlphaBlendTargetScope::ImpostorAvatarAlpha || !prepareImpostorShadows))) return E_INVALIDARG;
        std::shared_ptr<const DirectionalShadowRenderer::RecordingProof> preparedProof;
        std::vector<Com<IUnknown>> preparedDependencies;
        if(prepareImpostorShadows) {
            preparedProof=directionalShadows->recordingProof();
            preparedDependencies=directionalShadows->retainDependencies();
            if(!preparedProof || preparedDependencies.empty()) return E_INVALIDARG;
        }
        const bool needsLitLighting=std::any_of(snapshot.states().begin(),snapshot.states().end(),
            [](const AlphaBlendDrawState& state) { return !state.fullbright; });
        const bool needsParticleLighting=std::any_of(snapshot.states().begin(),snapshot.states().end(),
            [](const AlphaBlendDrawState& state) { return state.particle && !state.fullbright; });
        const bool needsSpatialIrradiance=(spatialProbes || ordinaryProbes) && lighting.classicMode<.5f &&
            std::any_of(snapshot.states().begin(),snapshot.states().end(),
                [](const AlphaBlendDrawState& state) { return !state.particle && !state.fullbright; });
        if(spatialProbes && pbr && pbr->class2CpuSky) {
            if(diagnostics) *diagnostics="simple-class2-spatial-probes-incompatible";
            return E_INVALIDARG;
        }
        if(needsSpatialIrradiance && spatialProbes && !spatialProbes->validFor(snapshot.identity().frame))
        {
            if(diagnostics) *diagnostics="simple-spatial-irradiance-packet-frame";
            return E_INVALIDARG;
        }
        if(needsParticleLighting && (!pbr || !pbr->validFor(snapshot.identity().frame,nativeMetadataPointer)))
        {
            if(diagnostics) *diagnostics="particle-lighting-packet-frame";
            return E_INVALIDARG;
        }
        // Ordinary standalone draws may omit probes. A supplied lit packet must
        // belong to this frame, while fullbright-only frames do not consume it.
        if(needsLitLighting && pbr && !pbr->validFor(snapshot.identity().frame,nativeMetadataPointer))
        {
            if(diagnostics) *diagnostics="simple-lighting-packet-frame";
            return E_INVALIDARG;
        }
        for(const auto& state:snapshot.states())
            if(state.particle && !state.fullbright && !state.hasLocalLights)
            {
                if(diagnostics) *diagnostics="particle-hardware-lights-missing";
                return E_INVALIDARG;
            }
        // Object joint triples and avatar axis banks share the existing raw-row
        // upload. Root SRV offsets keep each immutable per-draw palette separate.
        std::vector<std::array<float,4>> skinRows{{{1,0,0,0}},{{0,1,0,0}},{{0,0,1,0}}};
        std::vector<UINT64> skinOffsets(snapshot.states().size(),0);
        std::size_t riggedCount=0,avatarCount=0;
        const auto& geometry=snapshot.geometry();
        for(std::size_t index=0;index<geometry.draws().size();++index)
        {
            const auto& draw=geometry.draws()[index];
            const auto& palette=view.matrices[index].skin.joints;
            const auto& state=snapshot.states()[index];
            if(state.avatarSkin.enabled)
            {
                if(!state.valid() || draw.skinned || !palette.empty())
                {
                    if(diagnostics) *diagnostics="avatar-alpha-object-palette draw="+std::to_string(index);
                    return E_INVALIDARG;
                }
                AvatarDrawMatrices pose; pose.body=true;
                pose.palette=state.avatarSkin.palette;
                pose.modelViewProjection=view.matrices[index].modelViewProjection;
                for(std::size_t at=draw.firstVertex;at<draw.firstVertex+draw.vertexCount;++at)
                {
                    const auto& input=geometry.vertices()[at];
                    AvatarVertex value; value.position=input.position; value.normal=input.normal;
                    value.uv=input.uv; value.weight=input.weights[0];
                    bool valid=validAvatarTransformedVertex(value,pose);
                    // alphaV applies the observed texture matrix in this branch.
                    for(unsigned row=0;row<2 && valid;++row)
                    {
                        const auto offset=row*4;
                        const float uv=draw.textureMatrix[offset]*input.uv[0]+
                            draw.textureMatrix[offset+1]*input.uv[1]+draw.textureMatrix[offset+3];
                        valid=std::isfinite(uv);
                    }
                    if(!valid)
                    {
                        if(diagnostics) *diagnostics="avatar-alpha-transformed-vertex draw="+
                            std::to_string(index)+" vertex="+std::to_string(at-draw.firstVertex);
                        return E_INVALIDARG;
                    }
                }
                skinOffsets[index]=skinRows.size()*sizeof(skinRows[0]);
                skinRows.insert(skinRows.end(),state.avatarSkin.palette.begin(),state.avatarSkin.palette.end());
                ++avatarCount; continue;
            }
            if(draw.skinned!=!palette.empty())
            {
                if(diagnostics) *diagnostics="skin-palette-draw-mismatch draw="+std::to_string(index);
                return E_INVALIDARG;
            }
            if(palette.empty()) continue;
            for(std::size_t vertex=draw.firstVertex;vertex<draw.firstVertex+draw.vertexCount;++vertex)
                if(!validSkinWeights(geometry.vertices()[vertex].weights,palette.size()))
                {
                    if(diagnostics) *diagnostics="skin-weight-palette-reference draw="+
                        std::to_string(index)+" vertex="+std::to_string(vertex-draw.firstVertex);
                    return E_INVALIDARG;
                }
            skinOffsets[index]=skinRows.size()*sizeof(skinRows[0]);
            for(const auto& joint:palette) for(unsigned row=0;row<3;++row)
            {
                std::array<float,4> values{};
                std::copy_n(joint.begin()+row*4,4,values.begin()); skinRows.push_back(values);
            }
            ++riggedCount;
        }
        mAttempted=true; mTargetScope=scope; mGeometryMetadata=geometryMetadata;
        // Only the private source variant adds a second output. Canonical eye
        // color arithmetic stays unchanged; a winning D24 write invalidates
        // attachment geometry metadata, including equal-depth LEQUAL winners.
        std::string shader;
        if(geometryMetadata) shader="#define ps impostorCanonicalAlphaPs\n";
        shader+=pbr && pbr->class2CpuSky?nativeAlphaBlendClass2Shader():nativeAlphaBlendShader();
        if(geometryMetadata) shader+=R"(
#undef ps
struct ImpostorAlphaOutput { float4 color:SV_Target0; float4 geometry:SV_Target1; };
ImpostorAlphaOutput ps(VOut input) {
    ImpostorAlphaOutput output;
    output.color=impostorCanonicalAlphaPs(input); output.geometry=0; return output;
}
)";
        const D3D_SHADER_MACRO contactMacros[]={{"IMPOSTOR_CONTACT_SHADOWS","1"},{nullptr,nullptr}};
        const auto* shaderMacros=contact && contact->enabled?contactMacros:nullptr;
        Com<ID3DBlob> vertex,pixel,error,serialized;
        const auto fail=[&](HRESULT hr) {
            if(FAILED(hr) && diagnostics && error)
                diagnostics->assign(static_cast<const char*>(error->GetBufferPointer()),error->GetBufferSize());
            return hr;
        };
        HRESULT hr=D3DCompile(shader.data(),shader.size(),"native-alpha-blend",shaderMacros,nullptr,
            "vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error);
        if(FAILED(hr)) return fail(hr);
        error.Reset();
        hr=D3DCompile(shader.data(),shader.size(),"native-alpha-blend",shaderMacros,nullptr,
            "ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error);
        if(FAILED(hr)) return fail(hr);
        D3D12_DESCRIPTOR_RANGE ranges[6]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER,1,0,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,2,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,3,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,2,7,0,0},
            {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,9,0,0}};
        D3D12_ROOT_PARAMETER parameters[10]={};
        parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[0].Descriptor={0,0}; parameters[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
        parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable={1,&ranges[0]}; parameters[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[2].DescriptorTable={1,&ranges[1]}; parameters[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[3].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
        parameters[3].Descriptor={1,0}; parameters[3].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        parameters[4].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[4].DescriptorTable={1,&ranges[2]}; parameters[4].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[5].Descriptor={1,0}; parameters[5].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[6].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[6].DescriptorTable={1,&ranges[3]}; parameters[6].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[7].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[7].DescriptorTable={1,&ranges[4]}; parameters[7].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[8].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[8].DescriptorTable={1,&ranges[5]}; parameters[8].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        parameters[9].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[9].Descriptor={2,0}; parameters[9].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC probeSampler={};
        probeSampler.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        probeSampler.AddressU=probeSampler.AddressV=probeSampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        probeSampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        probeSampler.MaxLOD=D3D12_FLOAT32_MAX; probeSampler.ShaderRegister=1;
        probeSampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC samplers[3]={probeSampler,probeSampler,probeSampler};
        samplers[1].ShaderRegister=2;
        samplers[1].Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        samplers[1].ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL;
        samplers[1].MaxLOD=0;
        samplers[2].ShaderRegister=3;
        samplers[2].Filter=D3D12_FILTER_MIN_MAG_MIP_POINT; samplers[2].MaxLOD=0;
        D3D12_ROOT_SIGNATURE_DESC root={10,parameters,3,samplers,
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        error.Reset();
        hr=D3D12SerializeRootSignature(&root,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error);
        if(FAILED(hr)) return fail(hr);
        hr=device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
            IID_PPV_ARGS(&mRoot)); if(FAILED(hr)) return hr;
        const D3D12_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,static_cast<UINT>(offsetof(GrassVertex,color)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(GrassVertex,weights)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        for(const auto& state:snapshot.states())
        {
            unsigned pipeline=0;
            for(;pipeline<mPipelines.size();++pipeline)
                if(samePipeline(state,mPipelines[pipeline].state)) break;
            if(pipeline==mPipelines.size())
            {
                D3D12_GRAPHICS_PIPELINE_STATE_DESC desc={};
                desc.pRootSignature=mRoot.Get();
                desc.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};
                desc.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
                desc.InputLayout={input,5}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
                desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
                desc.RasterizerState.CullMode=state.cullMode==AlphaBlendCullMode::None?D3D12_CULL_MODE_NONE:
                    state.cullMode==AlphaBlendCullMode::Back?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
                desc.RasterizerState.FrontCounterClockwise=TRUE; desc.RasterizerState.DepthClipEnable=TRUE;
                auto& blend=desc.BlendState.RenderTarget[0];
                blend.BlendEnable=state.blendEnabled;
                blend.SrcBlend=blendFactor(state.blendSource,false);
                blend.DestBlend=blendFactor(state.blendDestination,false);
                blend.BlendOp=blendEquation(state.blendEquationRgb);
                blend.SrcBlendAlpha=blendFactor(state.alphaBlendSource,true);
                blend.DestBlendAlpha=blendFactor(state.alphaBlendDestination,true);
                blend.BlendOpAlpha=blendEquation(state.blendEquationAlpha);
                // MIN/MAX ignore factors in both APIs. The new scope emits
                // effective ONE operands while retaining every raw source
                // field; existing MainScene PSOs are left unchanged.
                if(scope==AlphaBlendTargetScope::ImpostorAvatarAlpha) {
                    if(blend.BlendOp==D3D12_BLEND_OP_MIN || blend.BlendOp==D3D12_BLEND_OP_MAX)
                        blend.SrcBlend=blend.DestBlend=D3D12_BLEND_ONE;
                    if(blend.BlendOpAlpha==D3D12_BLEND_OP_MIN || blend.BlendOpAlpha==D3D12_BLEND_OP_MAX)
                        blend.SrcBlendAlpha=blend.DestBlendAlpha=D3D12_BLEND_ONE;
                }
                blend.RenderTargetWriteMask=state.colorWriteMask;
                desc.DepthStencilState.DepthEnable=state.depthTest;
                desc.DepthStencilState.DepthWriteMask=state.depthTest && state.depthWrite?
                    D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
                desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-0x0200+1);
                desc.NumRenderTargets=geometryMetadata?2:1;
                if(geometryMetadata) {
                    desc.BlendState.IndependentBlendEnable=TRUE;
                    auto& geometryBlend=desc.BlendState.RenderTarget[1];
                    geometryBlend.BlendEnable=FALSE;
                    geometryBlend.SrcBlend=geometryBlend.SrcBlendAlpha=D3D12_BLEND_ONE;
                    geometryBlend.DestBlend=geometryBlend.DestBlendAlpha=D3D12_BLEND_ZERO;
                    geometryBlend.BlendOp=geometryBlend.BlendOpAlpha=D3D12_BLEND_OP_ADD;
                    geometryBlend.RenderTargetWriteMask=state.depthTest && state.depthWrite?D3D12_COLOR_WRITE_ENABLE_ALL:0;
                    desc.RTVFormats[1]=DXGI_FORMAT_R32G32B32A32_FLOAT;
                }
                desc.RTVFormats[0]=scope==AlphaBlendTargetScope::ImpostorAvatarAlpha?
                    DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
                desc.DSVFormat=scope==AlphaBlendTargetScope::ImpostorAvatarAlpha?
                    DXGI_FORMAT_D24_UNORM_S8_UINT:DXGI_FORMAT_D32_FLOAT;
                Pipeline created; created.state=state;
                hr=device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&created.value));
                if(FAILED(hr)) return hr;
                mPipelines.push_back(std::move(created));
            }
            mDrawPipelines.push_back(pipeline);
            if(state.fullbright) ++mFullbrightCount;
            else {
                ++mDirectionalShadowReceiverCount;
                if(state.particle) ++mDirectionalShadowParticleCount;
            }
        }
        hr=mResources.create(device,snapshot.geometry(),8); if(FAILED(hr)) return hr;
        mOrdinaryProbes=ordinaryProbes;
        if(needsSpatialIrradiance)
        {
            if(!ordinaryProbes) {hr=mSpatialProbes.create(device,*spatialProbes); if(FAILED(hr)) return hr;}
            mHasSpatialProbes=true;
        }
        // Mixed particle runs retain their separate default-only cubemap.
        if(needsLitLighting && pbr && pbr->probesEnabled && (!mHasSpatialProbes || needsParticleLighting))
        {
            hr=(nativeDefaults || ordinaryProbes)?mIrradiance.create(device,nativeInputs.irradiance):
                mIrradiance.create(device,pbr->irradiance); if(FAILED(hr)) return hr;
            if(nativeDefaults || ordinaryProbes) mNativeDefaults=nativeInputs;
            mHasIrradiance=true;
        }
        if(impostorNativeInputs) mImpostorNativeInputs=*impostorNativeInputs;
        // The Grass image bank reserves default irradiance, four native shadow
        // maps and the two spatial-irradiance descriptors in one visible heap.
        // Material and probe images are each uploaded once per recorder.
        mTextureCount=static_cast<UINT>(snapshot.geometry().textures().size());
        mSrvStep=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto probeDescriptor=mResources.srvHeap()->GetCPUDescriptorHandleForHeapStart();
        probeDescriptor.ptr+=std::uint64_t(mTextureCount)*mSrvStep;
        D3D12_SHADER_RESOURCE_VIEW_DESC emptyCube={};
        emptyCube.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        emptyCube.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBE;
        emptyCube.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emptyCube.TextureCube.MipLevels=1;
        device->CreateShaderResourceView(mHasIrradiance?mIrradiance.texture():nullptr,
            mHasIrradiance?&mIrradiance.srv:&emptyCube,probeDescriptor);
        D3D12_SHADER_RESOURCE_VIEW_DESC shadowView={}; shadowView.Format=DXGI_FORMAT_R32_FLOAT;
        shadowView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        shadowView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        shadowView.Texture2D.MipLevels=1;
        for(unsigned cascade=0;cascade<4;++cascade)
        {
            probeDescriptor.ptr+=mSrvStep;
            mShadowMaps[cascade]=directionalShadows?directionalShadows->resource(cascade):nullptr;
            device->CreateShaderResourceView(mShadowMaps[cascade].Get(),&shadowView,probeDescriptor);
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC emptyArray={};
        emptyArray.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        emptyArray.ViewDimension=D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        emptyArray.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emptyArray.TextureCubeArray.MipLevels=1; emptyArray.TextureCubeArray.NumCubes=1;
        probeDescriptor.ptr+=mSrvStep;
        device->CreateShaderResourceView(mHasSpatialProbes?(ordinaryProbes?ordinaryProbes->irradiance():mSpatialProbes.irradiance()):nullptr,
            mHasSpatialProbes?(ordinaryProbes?&ordinaryProbes->irradianceSrv():&mSpatialProbes.irradianceSrv):&emptyArray,probeDescriptor);
        D3D12_SHADER_RESOURCE_VIEW_DESC emptyVolume={}; emptyVolume.Format=DXGI_FORMAT_R32_TYPELESS;
        emptyVolume.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        emptyVolume.ViewDimension=D3D12_SRV_DIMENSION_BUFFER; emptyVolume.Buffer.NumElements=1;
        emptyVolume.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
        probeDescriptor.ptr+=mSrvStep;
        device->CreateShaderResourceView(mHasSpatialProbes?(ordinaryProbes?ordinaryProbes->volume():mSpatialProbes.volume()):nullptr,
            mHasSpatialProbes?(ordinaryProbes?&ordinaryProbes->volumeSrv():&mSpatialProbes.volumeSrv):&emptyVolume,probeDescriptor);
        probeDescriptor.ptr+=mSrvStep;
        D3D12_SHADER_RESOURCE_VIEW_DESC contactView={}; contactView.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
        contactView.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
        contactView.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        contactView.Texture2D.MipLevels=1;
        device->CreateShaderResourceView(nullptr,&contactView,probeDescriptor);
        D3D12_HEAP_PROPERTIES heap={}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC buffer={}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        buffer.Width=skinRows.size()*sizeof(skinRows[0]);
        buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
        buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&mSkinPalette));
        if(FAILED(hr)) return hr;
        void* skinMapped=nullptr; D3D12_RANGE skinNoRead={0,0};
        hr=mSkinPalette->Map(0,&skinNoRead,&skinMapped); if(FAILED(hr)) return hr;
        std::memcpy(skinMapped,skinRows.data(),static_cast<std::size_t>(buffer.Width));
        const D3D12_RANGE skinWritten={0,static_cast<SIZE_T>(buffer.Width)};
        mSkinPalette->Unmap(0,&skinWritten);
        mSkinOffsets=std::move(skinOffsets); mRiggedCount=riggedCount; mAvatarDrawCount=avatarCount;
        const auto shadowData=directionalShadowForwardConstants(directionalShadows,{view.width,view.height},
            shadowReceiver,shadowScreenResolution);
        std::array<std::uint8_t,512> alignedShadowData{};
        std::memcpy(alignedShadowData.data(),shadowData.data(),sizeof(shadowData));
        buffer.Width=alignedShadowData.size();
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&mShadowConstants));
        if(FAILED(hr)) return hr;
        void* shadowMapped=nullptr; const D3D12_RANGE shadowNoRead={0,0};
        hr=mShadowConstants->Map(0,&shadowNoRead,&shadowMapped); if(FAILED(hr)) return hr;
        std::memcpy(shadowMapped,alignedShadowData.data(),alignedShadowData.size());
        const D3D12_RANGE shadowWritten={0,alignedShadowData.size()};
        mShadowConstants->Unmap(0,&shadowWritten);
        std::array<float,64> contactData{};
        if(contact && contact->enabled) {
            std::copy(contact->projection.begin(),contact->projection.end(),contactData.begin());
            std::copy(contact->inverseProjection.begin(),contact->inverseProjection.end(),contactData.begin()+16);
            std::copy(contact->viewport.begin(),contact->viewport.end(),contactData.begin()+32);
            contactData[36]=1;
        }
        buffer.Width=sizeof(contactData);
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&mContactConstants));
        if(FAILED(hr)) return hr;
        void* contactMapped=nullptr; const D3D12_RANGE contactNoRead={0,0};
        hr=mContactConstants->Map(0,&contactNoRead,&contactMapped); if(FAILED(hr)) return hr;
        std::memcpy(contactMapped,contactData.data(),sizeof(contactData));
        const D3D12_RANGE contactWritten={0,sizeof(contactData)};
        mContactConstants->Unmap(0,&contactWritten);
        mContactEnabled=contact && contact->enabled;
        mDirectionalShadowsEnabled=directionalShadows &&
            (shadowReceiver?shadowReceiver->enabled:directionalShadows->parameters().enabled);
        mPreparedShadowProof=std::move(preparedProof);
        mPreparedShadowDependencies=std::move(preparedDependencies);
        buffer.Width=std::uint64_t(snapshot.states().size())*constantStride;
        hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&mConstants));
        if(FAILED(hr)) return hr;
        void* mapped=nullptr; D3D12_RANGE noRead={0,0};
        hr=mConstants->Map(0,&noRead,&mapped); if(FAILED(hr)) return hr;
        std::memset(mapped,0,static_cast<std::size_t>(buffer.Width));
        for(std::size_t index=0;index<snapshot.states().size();++index)
        {
            std::array<float,constantWords> data{};
            const auto& matrices=view.matrices[index];
            const auto& draw=snapshot.geometry().draws()[index];
            const auto& state=snapshot.states()[index];
            std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
            std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
            std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
            std::copy(draw.textureMatrix.begin(),draw.textureMatrix.begin()+8,data.begin()+44);
            std::copy(state.waterPlane.begin(),state.waterPlane.end(),data.begin()+52);
            data[56]=state.minimumAlpha; data[57]=state.fullbright?1.f:0.f;
            data[58]=state.waterSign; data[59]=atmosphere?1.f:0.f;
            data[104]=state.avatarSkin.enabled?2.f:(draw.skinned?1.f:0.f);
            data[105]=state.avatarSkin.enabled?45.f:static_cast<float>(matrices.skin.joints.size());
            data[106]=state.nearClip;
            data[108]=state.particle?1.f:0.f;
            data[109]=state.useLitParticles?1.f:0.f;
            data[110]=state.hasLocalLights?1.f:0.f;
            data[111]=!state.fullbright && mHasIrradiance?1.f:0.f;
            if(!state.fullbright && pbr && pbr->class2CpuSky) {
                data[111]=3.f;
                data[115]=pbr->reflectionProbeAmbiance;
            }
            if(!state.fullbright && mHasIrradiance)
            {
                for(unsigned row=0;row<3;++row)
                    std::copy_n(pbr->environmentTransform.begin()+row*3,3,data.begin()+112+row*4);
                data[123]=pbr->irradianceScale;
                std::copy(pbr->defaultProbeCenterEye.begin(),pbr->defaultProbeCenterEye.end(),data.begin()+124);
                data[127]=pbr->defaultProbeRadius;
                if(!state.particle && lighting.classicMode<.5f && !mHasSpatialProbes)
                {
                    ++mSimpleDefaultIrradianceDrawCount;
                    if(draw.skinned) ++mRiggedSimpleDefaultIrradianceDrawCount;
                }
            }
            if(!state.fullbright && !state.particle && lighting.classicMode<.5f && mHasSpatialProbes)
            {
                data[111]=2.f;
                for(unsigned row=0;row<3;++row)
                    std::copy_n((ordinaryProbes?ordinaryProbes->snapshot().environmentTransform():
                        spatialProbes->environmentTransform()).begin()+row*3,3,data.begin()+112+row*4);
                ++mSimpleSpatialIrradianceDrawCount;
                if(draw.skinned) ++mRiggedSimpleSpatialIrradianceDrawCount;
            }
            if(!state.fullbright && state.hasLocalLights)
            {
                std::size_t activeLights=0; bool hasSpotLight=false;
                for(unsigned light=0;light<8;++light)
                {
                    std::copy(state.localLights.position[light].begin(),state.localLights.position[light].end(),data.begin()+128+light*4);
                    std::copy(state.localLights.direction[light].begin(),state.localLights.direction[light].end(),data.begin()+160+light*4);
                    std::copy(state.localLights.attenuation[light].begin(),state.localLights.attenuation[light].end(),data.begin()+192+light*4);
                    std::copy(state.localLights.diffuse[light].begin(),state.localLights.diffuse[light].end(),data.begin()+224+light*4);
                    const auto& diffuse=state.localLights.diffuse[light];
                    if(light && state.localLights.attenuation[light][0]!=0 &&
                        (diffuse[0]!=0 || diffuse[1]!=0 || diffuse[2]!=0))
                    {
                        ++activeLights;
                        hasSpotLight|=state.localLights.attenuation[light][2]<1.f;
                    }
                }
                if(!state.particle && activeLights)
                {
                    ++mSimpleLocalLightDrawCount;
                    mSimpleActiveLocalLightCount+=activeLights;
                    if(hasSpotLight) ++mSimpleSpotLightDrawCount;
                    if(draw.skinned) ++mSimpleRiggedLocalLightDrawCount;
                }
            }
            std::array<std::uint32_t,4> swizzle{};
            for(unsigned channel=0;channel<4;++channel)
                swizzle[channel]=state.textureSwizzle[channel]==0?4:
                    state.textureSwizzle[channel]==1?5:state.textureSwizzle[channel]-6403;
            std::memcpy(data.data()+60,swizzle.data(),sizeof(swizzle));
            std::copy(lighting.lightDirection.begin(),lighting.lightDirection.end(),data.begin()+64);
            data[67]=lighting.preExposure;
            std::copy(lighting.sunlight.begin(),lighting.sunlight.end(),data.begin()+68);
            data[71]=lighting.classicMode;
            std::copy(lighting.ambient.begin(),lighting.ambient.end(),data.begin()+72);
            data[75]=lighting.skyAmbientScale;
            std::copy(lighting.lightNorm.begin(),lighting.lightNorm.end(),data.begin()+76);
            data[79]=lighting.skySunlightScale;
            std::copy(lighting.blueDensity.begin(),lighting.blueDensity.end(),data.begin()+80);
            data[83]=lighting.cloudShadow;
            data[84]=lighting.hazeDensity; data[85]=lighting.densityMultiplier; data[86]=lighting.maxY;
            if(atmosphere)
            {
                data[87]=atmosphere->distanceMultiplier;
                std::copy(atmosphere->blueHorizon.begin(),atmosphere->blueHorizon.end(),data.begin()+88);
                data[91]=atmosphere->hazeHorizon;
                std::copy(atmosphere->glow.begin(),atmosphere->glow.end(),data.begin()+92);
                data[95]=atmosphere->sunMoonGlowFactor;
                std::copy(atmosphere->waterFogColor.begin(),atmosphere->waterFogColor.end(),data.begin()+96);
                data[100]=atmosphere->waterFogDensity; data[101]=atmosphere->waterFogKS;
                data[102]=atmosphere->skyHdrScale;
            }
            std::memcpy(static_cast<std::uint8_t*>(mapped)+index*constantStride,data.data(),sizeof(data));
        }
        const D3D12_RANGE written={0,static_cast<SIZE_T>(buffer.Width)};
        mConstants->Unmap(0,&written);
        D3D12_DESCRIPTOR_HEAP_DESC descriptor={}; descriptor.NumDescriptors=geometryMetadata?2:1;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mRtv)); if(FAILED(hr)) return hr;
        descriptor.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        hr=device->CreateDescriptorHeap(&descriptor,IID_PPV_ARGS(&mDsv)); if(FAILED(hr)) return hr;
        hr=device->QueryInterface(IID_PPV_ARGS(&mDevice)); if(FAILED(hr)) return hr;
        mRecordedDraws.assign(snapshot.states().size(),0);
        mIdentity=snapshot.identity(); mExtent={view.width,view.height}; mCreated=true;
        return S_OK;
    }

    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        ID3D12Resource* depth,std::uint32_t width,std::uint32_t height) override
    {
        return record(list,color,depth,width,height,nullptr);
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        ID3D12Resource* depth,std::uint32_t width,std::uint32_t height,
        ID3D12Resource* nativeContactDepth,ID3D12Resource* geometryMetadata=nullptr)
    {
        if(!mCreated || mRecorded) return E_UNEXPECTED;
        if(mGeometryMetadata) {
            if(!geometryMetadata || geometryMetadata==color || geometryMetadata==depth ||
               geometryMetadata==nativeContactDepth || !sameDevice(geometryMetadata) || shadowAliases(geometryMetadata) || probeAliases(geometryMetadata)) return E_INVALIDARG;
            const auto desc=geometryMetadata->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=mExtent.width ||
               desc.Height!=mExtent.height || desc.DepthOrArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1 ||
               desc.Format!=DXGI_FORMAT_R32G32B32A32_FLOAT || !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
               (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return E_INVALIDARG;
            mGeometry=geometryMetadata;
        } else if(geometryMetadata) return E_INVALIDARG;
        if(mContactEnabled) {
            if(mTargetScope!=AlphaBlendTargetScope::ImpostorAvatarAlpha || !nativeContactDepth ||
               nativeContactDepth==color || nativeContactDepth==depth || !sameDevice(nativeContactDepth) ||
               shadowAliases(nativeContactDepth) || probeAliases(nativeContactDepth)) return E_INVALIDARG;
            const auto desc=nativeContactDepth->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width!=mExtent.width ||
               desc.Height!=mExtent.height || width!=mExtent.width || height!=mExtent.height ||
               desc.DepthOrArraySize!=1 || desc.MipLevels!=1 || desc.SampleDesc.Count!=1 ||
               desc.Format!=DXGI_FORMAT_R24G8_TYPELESS ||
               !(desc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) ||
               (desc.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)) return E_INVALIDARG;
            Com<ID3D12Device> device; HRESULT hr=nativeContactDepth->GetDevice(IID_PPV_ARGS(&device));
            if(FAILED(hr)) return hr;
            auto handle=mResources.srvHeap()->GetCPUDescriptorHandleForHeapStart();
            handle.ptr+=std::uint64_t(mTextureCount+7)*mSrvStep;
            D3D12_SHADER_RESOURCE_VIEW_DESC view={}; view.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
            view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
            view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
            device->CreateShaderResourceView(nativeContactDepth,&view,handle);
            mContactDepth=nativeContactDepth;
        } else if(nativeContactDepth) return E_INVALIDARG;
        return recordRange(list,color,depth,width,height,0,mDrawPipelines.size());
    }

    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* color,
        ID3D12Resource* depth,std::uint32_t width,std::uint32_t height,
        std::size_t first,std::size_t count) override
    {
        if(!mCreated || mPoisoned) return E_UNEXPECTED;
        if(mContactEnabled && (!mContactDepth || mContactDepth.Get()==color || mContactDepth.Get()==depth)) return E_INVALIDARG;
        if(mGeometryMetadata && (!mGeometry || mGeometry.Get()==color || mGeometry.Get()==depth)) return E_INVALIDARG;
        // A prepared map bank gains its producer proof only when it was
        // recorded earlier on this exact direct list. A foreign list or bare
        // recorded renderer cannot certify an atlas dependency.
        if(mPreparedShadowProof && (!mPreparedShadowProof->recordedCommands() ||
           mPreparedShadowProof->recordedCommands()!=list)) return E_INVALIDARG;
        if(!count || first>mRecordedDraws.size() || count>mRecordedDraws.size()-first)
            return E_INVALIDARG;
        for(std::size_t index=first;index<first+count;++index)
            if(mRecordedDraws[index]) return E_UNEXPECTED;
        if(!list || list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT || !color || !depth ||
           color==depth || width!=mExtent.width || height!=mExtent.height ||
           !sameDevice(list) || !sameDevice(color) || !sameDevice(depth) ||
           shadowAliases(color) || shadowAliases(depth) || probeAliases(color) || probeAliases(depth) ||
           (mOrdinaryProbes && (mOrdinaryProbes->aliases(color) || mOrdinaryProbes->aliases(depth)))) return E_INVALIDARG;
        const auto colorDesc=color->GetDesc(),depthDesc=depth->GetDesc();
        const auto matches=[&](const D3D12_RESOURCE_DESC& desc) {
            return desc.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Width==width &&
                desc.Height==height && desc.DepthOrArraySize==1 && desc.MipLevels==1 && desc.SampleDesc.Count==1;
        };
        const bool atlas=mTargetScope==AlphaBlendTargetScope::ImpostorAvatarAlpha;
        const auto colorFormat=atlas?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT;
        const auto depthFormat=atlas?DXGI_FORMAT_D24_UNORM_S8_UINT:DXGI_FORMAT_D32_FLOAT;
        const auto depthTypeless=atlas?DXGI_FORMAT_R24G8_TYPELESS:DXGI_FORMAT_R32_TYPELESS;
        if(!matches(colorDesc) || !matches(depthDesc) || colorDesc.Format!=colorFormat ||
           (depthDesc.Format!=depthTypeless && depthDesc.Format!=depthFormat) ||
           !(colorDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
           !(depthDesc.Flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) return E_INVALIDARG;
        if(mRecorded && (mList.Get()!=list || mColor.Get()!=color || mDepth.Get()!=depth))
            return E_INVALIDARG;
        const auto rtv=mRtv->GetCPUDescriptorHandleForHeapStart();
        std::array<D3D12_CPU_DESCRIPTOR_HANDLE,2> renderTargets{{rtv,{}}};
        const auto dsv=mDsv->GetCPUDescriptorHandleForHeapStart();
        if(!mRecorded)
        {
            Com<ID3D12Device> device;
            HRESULT hr=color->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
            device->CreateRenderTargetView(color,nullptr,rtv);
            if(mGeometryMetadata) {
                renderTargets[1]=rtv;
                renderTargets[1].ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                device->CreateRenderTargetView(mGeometry.Get(),nullptr,renderTargets[1]);
            }
            D3D12_DEPTH_STENCIL_VIEW_DESC depthView={}; depthView.Format=depthFormat;
            depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(depth,&depthView,dsv);
            mList=list; mColor=color; mDepth=depth;
        }
        // Uploads occur once; IA bindings are restored for every family run.
        // An upload error poisons this generation, so it cannot replay a
        // partially recorded copy or draw in a later range.
        if(mOrdinaryProbes && !mOrdinaryProbes->ensureRecorded(list))return E_INVALIDARG;
        mRecorded=true;
        if(!mResources.recordUploads(list)) { mPoisoned=true; return E_UNEXPECTED; }
        if(mHasIrradiance && !mProbeUploaded)
        {
            if(!mIrradiance.record(list)) { mPoisoned=true; return E_UNEXPECTED; }
            mProbeUploaded=true;
        }
        if(mHasSpatialProbes && !mOrdinaryProbes && !mSpatialProbeUploaded)
        {
            if(!mSpatialProbes.record(list)) { mPoisoned=true; return E_UNEXPECTED; }
            mSpatialProbeUploaded=true;
        }
        std::fill(mRecordedDraws.begin()+first,mRecordedDraws.begin()+first+count,std::uint8_t{1});
        D3D12_VIEWPORT viewport={0,0,static_cast<float>(width),static_cast<float>(height),0,1};
        D3D12_RECT scissor={0,0,static_cast<LONG>(width),static_cast<LONG>(height)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        if(mGeometryMetadata && !renderTargets[1].ptr) {
            Com<ID3D12Device> device; const auto hr=color->GetDevice(IID_PPV_ARGS(&device)); if(FAILED(hr)) return hr;
            renderTargets[1]=rtv;
            renderTargets[1].ptr+=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        list->OMSetRenderTargets(mGeometryMetadata?2:1,renderTargets.data(),FALSE,&dsv);
        ID3D12DescriptorHeap* descriptors[]={mResources.srvHeap(),mResources.samplerHeap()};
        list->SetDescriptorHeaps(2,descriptors); list->SetGraphicsRootSignature(mRoot.Get());
        auto probeHandle=mResources.srvHeap()->GetGPUDescriptorHandleForHeapStart();
        probeHandle.ptr+=std::uint64_t(mTextureCount)*mSrvStep;
        list->SetGraphicsRootDescriptorTable(4,probeHandle);
        list->SetGraphicsRootConstantBufferView(5,mShadowConstants->GetGPUVirtualAddress());
        auto shadowHandle=probeHandle; shadowHandle.ptr+=mSrvStep;
        list->SetGraphicsRootDescriptorTable(6,shadowHandle);
        auto spatialHandle=probeHandle; spatialHandle.ptr+=std::uint64_t(5)*mSrvStep;
        list->SetGraphicsRootDescriptorTable(7,spatialHandle);
        auto contactHandle=probeHandle; contactHandle.ptr+=std::uint64_t(7)*mSrvStep;
        list->SetGraphicsRootDescriptorTable(8,contactHandle);
        list->SetGraphicsRootConstantBufferView(9,mContactConstants->GetGPUVirtualAddress());
        const auto& draws=mResources.draws();
        for(std::size_t index=first;index<first+count;++index)
        {
            const auto& draw=draws[index];
            list->SetPipelineState(mPipelines[mDrawPipelines[index]].value.Get());
            list->SetGraphicsRootConstantBufferView(0,mConstants->GetGPUVirtualAddress()+index*constantStride);
            list->SetGraphicsRootDescriptorTable(1,mResources.srv(draw.textureIndex));
            list->SetGraphicsRootDescriptorTable(2,mResources.sampler(draw.textureIndex));
            list->SetGraphicsRootShaderResourceView(3,
                mSkinPalette->GetGPUVirtualAddress()+mSkinOffsets[index]);
            list->DrawIndexedInstanced(draw.indexCount,1,draw.firstIndex,0,0);
        }
        return S_OK;
    }
};
}
