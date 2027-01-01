// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

namespace firedodo_native
{
// Transcription of Linden Research's gaussianF/reflectionmipF/radianceGenV/F
// and class2 irradianceGenV/F (LGPL 2.1 only, 2007/2011/2022/2023). The
// radiance importance sampler includes Sascha Willems' MIT-licensed algorithm
// (2018); irradiance Hammersley sampling derives from Holger Dammertz (CC BY
// 3.0) and the Khronos glTF sample viewer, as credited by the original files.
/*
Copyright (c) 2018 Sascha Willems

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
inline const char* nativeReflectionProbeFilterShader()
{
    return R"(
cbuffer FilterState:register(b0) {
    float4 rotation0,rotation1,rotation2;
    float sourceWidth,maxProbeLOD,mipLevel,resScale;
    float2 direction;uint mode;float reserved;
};
Texture2DArray<float4> source2D:register(t0);
TextureCube<float4> sourceCube:register(t1);
SamplerState mirrorLinear:register(s0);
SamplerState clampTrilinear:register(s1);
struct Varying { float4 position:SV_Position;float2 uv:TEXCOORD0;float3 dir:TEXCOORD1; };
Varying vs(uint vertex:SV_VertexID) {
    float2 corner=float2((vertex==1||vertex==3)?1:-1,vertex>=2?1:-1);
    Varying outv;outv.position=float4(corner.x,-corner.y,0,1);
    outv.uv=corner*.5+.5;
    float3 original=float3(corner,-1);
    outv.dir=float3(dot(rotation0.xyz,original),dot(rotation1.xyz,original),dot(rotation2.xyz,original));
    return outv;
}
float radicalInverse(uint bits) {
    bits=(bits<<16)|(bits>>16);
    bits=((bits&0x55555555u)<<1)|((bits&0xAAAAAAAAu)>>1);
    bits=((bits&0x33333333u)<<2)|((bits&0xCCCCCCCCu)>>2);
    bits=((bits&0x0F0F0F0Fu)<<4)|((bits&0xF0F0F0F0u)>>4);
    bits=((bits&0x00FF00FFu)<<8)|((bits&0xFF00FF00u)>>8);
    return float(bits)*2.3283064365386963e-10;
}
float2 hammersley(uint index,uint count) { return float2(float(index)/float(count),radicalInverse(index)); }
float originalRandom(float2 co) {
    float dt=dot(co,float2(12.9898,78.233));
    float sn=dt-3.14*floor(dt/3.14); // GLSL mod, including negative dt.
    return frac(sin(sn)*43758.5453);
}
float3 importanceGGX(float2 xi,float roughness,float3 normal) {
    float alpha=roughness*roughness;
    float phi=2*3.1415926536*xi.x+originalRandom(normal.xz)*.1;
    float cosTheta=sqrt((1-xi.y)/(1+(alpha*alpha-1)*xi.y));
    float sinTheta=sqrt(1-cosTheta*cosTheta);
    float3 H=float3(sinTheta*cos(phi),sinTheta*sin(phi),cosTheta);
    float3 up=abs(normal.z)<.999?float3(0,0,1):float3(1,0,0);
    float3 tangentX=normalize(cross(up,normal));
    float3 tangentY=normalize(cross(normal,tangentX));
    return normalize(tangentX*H.x+tangentY*H.y+normal*H.z);
}
float D_GGX(float dotNH,float roughness) {
    float alpha=roughness*roughness,alpha2=alpha*alpha;
    float denominator=dotNH*dotNH*(alpha2-1)+1;
    return alpha2/(3.1415926536*denominator*denominator);
}
float4 radiance(float3 R) {
    float3 N=R,V=R;float4 color=0;float totalWeight=0;
    float roughness=mipLevel/maxProbeLOD;
    uint samples=(uint)max(32*roughness,1);
    [loop] for(uint i=0;i<samples;++i) {
        float3 H=importanceGGX(hammersley(i,samples),roughness,N);
        float3 L=2*dot(V,H)*H-V;
        float dotNL=clamp(dot(N,L),0,1);
        if(dotNL>0) {
            float dotNH=clamp(dot(N,H),0,1),dotVH=clamp(dot(V,H),0,1);
            float pdf=D_GGX(dotNH,roughness)*dotNH/(4*dotVH)+.0001;
            float omegaS=1/(float(samples)*pdf);
            float omegaP=4*3.1415926536/(6*sourceWidth*sourceWidth);
            float lod=roughness==0?0:clamp(.5*log2(omegaS/omegaP)+1,0,maxProbeLOD);
            color+=sourceCube.SampleLevel(clampTrilinear,L,lod)*dotNL;
            totalWeight+=dotNL;
        }
    }
    return color/totalWeight;
}
float4 irradiance(float3 N) {
    float4 color=0;
    [loop] for(uint i=0;i<32;++i) {
        float2 xi=hammersley(i,32);
        float cosTheta=sqrt(1-xi.y),sinTheta=sqrt(xi.y);
        float phi=2*3.1415926535897932384626433832795*xi.x;
        float pdf=cosTheta/3.1415926535897932384626433832795;
        float3 local=normalize(float3(sinTheta*cos(phi),sinTheta*sin(phi),cosTheta));
        float3 tangent=normalize(cross(float3(0,1,0),N));
        float3 bitangent=cross(N,tangent);
        // N is intentionally not normalized: the original interpolated
        // irradiance varying is the input to generateTBN/filterColor.
        float3 H=tangent*local.x+bitangent*local.y+N*local.z;
        float lod=.5*log2(6*64.f*64.f/(32*pdf));
        lod=clamp(lod+2,0,maxProbeLOD);
        color+=sourceCube.SampleLevel(clampTrilinear,H,lod);
    }
    float4 irr=color/32;
    // Keep specular reflections vivid blue sky + clouds while keeping diffuse sky irradiance
    // neutral-balanced (desaturating only strong blue-over-warm sky cast, leaving indoor colored walls intact).
    float luma=dot(irr.rgb,float3(.2126,.7152,.0722));
    float blueExcess=saturate((irr.b-max(irr.r,irr.g))/max(irr.b,1e-4));
    irr.rgb=lerp(irr.rgb,luma.xxx,blueExcess*.68);
    return irr;
}
float4 ps(Varying input):SV_Target {
    if(mode<2) {
        const float weights[9]={.0002,.0060,.0606,.2417,.3829,.2417,.0606,.0060,.0002};
        float3 color=0;
        [unroll] for(int i=0;i<9;++i)
            color+=source2D.SampleLevel(mirrorLinear,float3(input.uv+(i-4)*direction*resScale,0),0).rgb*weights[i];
        // H is stored as RGB (implicit sample alpha=1). Native SDR uses an
        // RGBA8 proxy because D3D12 has no RGB8 render-target format. V alone
        // returns to the actual RGBA16F auxiliary screen, whose alpha is zero.
        return max(float4(color,mode==0?1:0),0);
    }
    if(mode==2)return float4(source2D.SampleLevel(mirrorLinear,float3(input.uv,0),0).rgb,1);
    if(mode==3)return max(radiance(normalize(input.dir)),0);
    return max(irradiance(input.dir),0);
}
)";
}
}
