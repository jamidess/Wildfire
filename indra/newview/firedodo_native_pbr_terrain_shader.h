// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_terrain.h"
#include <algorithm>

// Portions translated from Second Life Viewer pbrterrainV/F.glsl,
// pbrterrainUtilF.glsl and textureUtilV.glsl, Copyright (C) 2023 Linden
// Research, Inc., distributed under the GNU Lesser General Public License
// version 2.1 only. See the viewer license.
//
// Triplanar mapping adapted from Inigo Quilez' example shader:
// https://www.shadertoy.com/view/MtsGWH
// Copyright (c) 2015 Inigo Quilez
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

namespace firedodo_native
{
// GLSL pbrterrainV/F, pbrterrainUtilF and terrain texture/tangent transforms
// translated to HLSL. Base/emissive assets remain raw sRGB bytes and are
// decoded explicitly; normal/ORM/paint samples retain their linear channels.
inline const char* pbrTerrainShader()
{
    return R"(
cbuffer PbrTerrainConstants : register(b0) {
    row_major float4x4 modelViewProjection;
    row_major float4x4 modelView;
    row_major float4x4 normalTransform;
    float4 terrainConfig; // detail, planar samples, blend sharpness, region scale
    float4 blendConfig; // paint mode
    float4 baseColorFactors[4];
    float4 materialFactors[4]; // metal, rough, minimum alpha, rotation
    float4 emissiveColors[4];
    float4 textureTransforms[4]; // scaled KHR scale.xy, offset.xy
};
Texture2D<float4> terrainTextures[17] : register(t0);
SamplerState terrainSamplers[17] : register(s0);
struct VSIn { float3 position:POSITION; float3 normal:NORMAL; float4 tangent:TANGENT;
    float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; };
struct VSOut { float4 position:SV_Position; float3 normal:NORMAL;
    float3 vertexNormal:TEXCOORD0; float3 tangents[4]:TEXCOORD1;
    float4 coords[12]:TEXCOORD5; float2 blendUv:TEXCOORD17;
    nointerpolation float4 signs:TEXCOORD18; };
float2 terrainTransform(float2 uv,uint material) {
    float4 transform=textureTransforms[material];
    float rotation=materialFactors[material].w;
    uv=float2(uv.x,-uv.y)*transform.xy;
    float c=cos(rotation),s=sin(rotation);
    uv=float2(c*uv.x+s*uv.y,-s*uv.x+c*uv.y)+transform.zw;
    return float2(uv.x,-uv.y);
}
float4 terrainTangent(float4 tangent,float3 normal,uint material) {
    float rotation=-materialFactors[material].w;
    float2 weights=float2(cos(rotation),-sin(rotation));
    float2 scaleSign=sign(textureTransforms[material].xy);
    weights*=scaleSign;
    weights.x+=1-abs(sign(sign(weights.x)+.5*sign(weights.y)));
    weights.y=-weights.y;
    float3 binormal=tangent.w*cross(normal,tangent.xyz);
    return float4(weights.x*tangent.xyz+weights.y*binormal,
        tangent.w*scaleSign.x*scaleSign.y);
}
VSOut vs(VSIn input) {
    VSOut output=(VSOut)0; float4 position=float4(input.position,1);
    output.position=mul(modelViewProjection,position);
    float3 n=mul((float3x3)normalTransform,input.normal);
    float3 t=mul((float3x3)normalTransform,input.tangent.xyz);
    output.normal=normalize(n); output.vertexNormal=input.normal;
    [unroll] for(uint material=0;material<4;++material) {
        float4 transformed=terrainTangent(float4(t,input.tangent.w),n,material);
        output.tangents[material]=normalize(transformed.xyz);
        output.signs[material]=transformed.w;
        output.coords[material*3]=float4(terrainTransform(input.position.xy,material),
            terrainTransform(input.position.yz,material));
        output.coords[material*3+1]=float4(
            terrainTransform(input.position.xz*float2(-1,1),material),
            terrainTransform(input.position.yz*float2(-1,1),material));
        output.coords[material*3+2]=float4(terrainTransform(input.position.xz,material),0,0);
    }
    output.blendUv=blendConfig.x>.5?input.position.xy/terrainConfig.w:input.uv1;
    return output;
}
float3 srgbToLinear(float3 value) {
    float3 low=value/12.92,high=pow((value+.055)/1.055,2.4);
    return float3(value.x<=.04045?low.x:high.x,value.y<=.04045?low.y:high.y,
        value.z<=.04045?low.z:high.z);
}
struct PBRMix { float4 color; float3 orm; float3 normal; float3 emissive; };
PBRMix addMix(PBRMix a,PBRMix b,float weight) {
    a.color+=b.color*weight; a.orm+=b.orm*weight;
    a.normal+=b.normal*weight; a.emissive+=b.emissive*weight; return a;
}
PBRMix samplePbr(float2 uv,uint material) {
    PBRMix value=(PBRMix)0;
    value.color=terrainTextures[material].Sample(terrainSamplers[material],uv);
    value.color.rgb=srgbToLinear(value.color.rgb);
    value.orm=float3(1,1,0);
    if(terrainConfig.x>=-3) {
        value.orm=terrainTextures[8+material].Sample(terrainSamplers[8+material],uv).xyz;
        if(terrainConfig.x<-1) value.orm.x=1;
    }
    if(terrainConfig.x>=-2)
        value.normal=terrainTextures[4+material].Sample(terrainSamplers[4+material],uv).xyz*2-1;
    if(terrainConfig.x>=0)
        value.emissive=srgbToLinear(terrainTextures[12+material].Sample(terrainSamplers[12+material],uv).xyz);
    return value;
}
float3 normalPost(float3 normal,float signOrZero) {
    float orientation=2*signOrZero+1; orientation/=abs(orientation);
    normal.xy=min(0,orientation)*normal.xy+min(0,-orientation)*-normal.xy;
    return normal;
}
PBRMix sampleTerrain(VSOut input,uint material,float3 weights) {
    uint coordinate=material*3;
    if(terrainConfig.y<2) return samplePbr(input.coords[coordinate].xy,material);
    PBRMix result=(PBRMix)0;
    if(weights.x>0) {
        float2 uv=lerp(input.coords[coordinate+1].zw,input.coords[coordinate].zw,
            max(0,sign(input.vertexNormal.x)));
        PBRMix value=samplePbr(uv,material);
        value.normal=normalPost(value.normal,sign(input.vertexNormal.x));
        value.normal.xy=float2(-value.normal.y,value.normal.x)*input.signs[material];
        result=addMix(result,value,weights.x);
    }
    if(weights.y>0) {
        float2 uv=lerp(input.coords[coordinate+2].xy,input.coords[coordinate+1].xy,
            max(0,sign(input.vertexNormal.y)));
        PBRMix value=samplePbr(uv,material);
        value.normal=normalPost(value.normal,sign(input.vertexNormal.y));
        value.normal.xy=-value.normal.xy;
        result=addMix(result,value,weights.y);
    }
    if(weights.z>0) {
        float2 uv=lerp(float2(0,0),input.coords[coordinate].xy,
            max(0,sign(input.vertexNormal.z)));
        PBRMix value=samplePbr(uv,material);
        value.normal=normalPost(value.normal,sign(input.vertexNormal.z));
        result=addMix(result,value,weights.z);
    }
    return result;
}
float4 materialWeights(float2 uv) {
    if(blendConfig.x>.5) {
        float3 weights=max(0,terrainTextures[16].Sample(terrainSamplers[16],uv).xyz);
        weights/=max(1,weights.x+weights.y+weights.z);
        return float4(1-(weights.x+weights.y+weights.z),weights);
    }
    float a1=terrainTextures[16].Sample(terrainSamplers[16],uv).a;
    float a2=terrainTextures[16].Sample(terrainSamplers[16],uv-float2(2,0)).a;
    float af=terrainTextures[16].Sample(terrainSamplers[16],uv-float2(1,0)).a;
    float4 weights=lerp(lerp(float4(0,0,0,1),float4(0,0,1,0),a2),
        lerp(float4(0,1,0,0),float4(1,0,0,0),a1),af)-.1;
    weights*=max(0,ceil(weights));
    return weights/(weights.x+weights.y+weights.z+weights.w);
}
struct PSOut { float4 diffuse:SV_Target0; float4 specular:SV_Target1;
    float4 normal:SV_Target2;
#ifdef FIREDODO_PBR_TERRAIN_EMISSIVE
    float4 emissive:SV_Target3;
#endif
};
PSOut ps(VSOut input,bool front:SV_IsFrontFace) {
    PSOut output=(PSOut)0;
    float4 weights=materialWeights(input.blendUv);
    float3 triplanar=pow(abs(input.vertexNormal),terrainConfig.z);
    triplanar/=triplanar.x+triplanar.y+triplanar.z;
    triplanar=max(0,triplanar-.01);
    triplanar/=triplanar.x+triplanar.y+triplanar.z;
    PBRMix result=(PBRMix)0; float minimumAlpha=0,alphaFactor=0;
    float facing=front?1:-1;
    [unroll] for(uint material=0;material<4;++material) if(weights[material]>0) {
        PBRMix value=sampleTerrain(input,material,triplanar);
        value.color*=baseColorFactors[material];
        if(terrainConfig.x>=-3)
            value.orm*=float3(1,materialFactors[material].y,materialFactors[material].x);
        value.emissive*=emissiveColors[material].xyz;
        if(terrainConfig.x>=-2) {
            float3 tangent=input.tangents[material];
            float3 binormal=input.signs[material]*cross(input.normal,tangent);
            value.normal=normalize(value.normal.x*tangent+value.normal.y*binormal+
                value.normal.z*input.normal)*facing;
        }
        result=addMix(result,value,weights[material]);
        minimumAlpha+=weights[material]*materialFactors[material].z;
        // Preserve viewer GLSL's exact packed factor (blue component).
        alphaFactor+=weights[material]*baseColorFactors[material].z;
    }
    if(result.color.a<minimumAlpha) discard;
    if(terrainConfig.x<-3) result.orm=float3(1,1,0);
    float3 normal=(terrainConfig.x>=-2?normalize(result.normal):input.normal)*facing;
    float f=sqrt(8*normal.z+8);
    output.diffuse=max(float4(result.color.rgb,0),0);
    output.specular=max(float4(result.orm,alphaFactor),0);
    output.normal=float4(normal.xy/f+.5,0,.67);
#ifdef FIREDODO_PBR_TERRAIN_EMISSIVE
    output.emissive=max(float4(result.emissive,0),0);
#endif
    return output;
}
)";
}

struct PbrTerrainDrawConstants
{
    static constexpr unsigned words=120;
    static constexpr std::uint32_t stride=512;
    std::array<float,words> data{};
    PbrTerrainDrawConstants(const TerrainDrawMatrices& matrices,const TerrainMaterialState& material)
    {
        std::copy(matrices.modelViewProjection.begin(),matrices.modelViewProjection.end(),data.begin());
        std::copy(matrices.modelView.begin(),matrices.modelView.end(),data.begin()+16);
        std::copy(matrices.normalTransform.begin(),matrices.normalTransform.end(),data.begin()+32);
        data[48]=static_cast<float>(material.pbrDetailMode);
        data[49]=static_cast<float>(material.pbrPlanarSampleCount);
        data[50]=material.pbrTriplanarBlendFactor; data[51]=material.regionScale;
        data[52]=material.paint==TerrainPaintMode::PaintMap?1.f:0.f;
        for(unsigned slot=0;slot<4;++slot)
        {
            const auto& value=material.slots[slot];
            std::copy(value.baseColor.begin(),value.baseColor.end(),data.begin()+56+slot*4);
            const unsigned factor=72+slot*4;
            data[factor]=value.metallic; data[factor+1]=value.roughness;
            data[factor+2]=value.minimumAlpha; data[factor+3]=value.rotation;
            std::copy(value.emissive.begin(),value.emissive.end(),data.begin()+88+slot*4);
            const unsigned transform=104+slot*4;
            data[transform]=value.scale[0]*material.pbrDetailScale;
            data[transform+1]=value.scale[1]*material.pbrDetailScale;
            data[transform+2]=value.offset[0]; data[transform+3]=value.offset[1];
        }
    }
};
}
