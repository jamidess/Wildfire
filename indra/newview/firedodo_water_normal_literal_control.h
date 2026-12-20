// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_wave_probe.h"
#include "firedodo_water_normal_quad_control.h"
#include <cstring>
#include <string>
#include "firedodo_water_quad_sample_export_source.h"

namespace firedodo_native {
using WaterNormalLiteralPoint=std::array<std::array<float,4>,9>;
inline bool validWaterNormalLiteralPoint(const WaterNormalLiteralPoint& point) {
    for(const auto& row:point) for(float value:row) if(!std::isfinite(value)) return false;
    return true;
}
inline bool waterNormalLiteralPointExact(const WaterNormalLiteralPoint& baseline,const WaterNormalLiteralPoint& value) {
    return validWaterNormalLiteralPoint(baseline) && validWaterNormalLiteralPoint(value) &&
        std::memcmp(baseline.data(),value.data(),sizeof(baseline))==0;
}
inline unsigned waterNormalLiteralExactPlaneMask(const WaterNormalLiteralPoint& baseline,const WaterNormalLiteralPoint& value) {
    if(!validWaterNormalLiteralPoint(baseline) || !validWaterNormalLiteralPoint(value))return 0;
    unsigned mask=0;
    for(unsigned plane=0;plane<9;++plane)
        if(std::memcmp(baseline[plane].data(),value[plane].data(),sizeof(baseline[plane]))==0)mask|=1u<<plane;
    return mask;
}
inline bool waterNormalLiteralIndependentExact(const WaterNormalLiteralPoint& baseline,const WaterNormalLiteralPoint& value) {
    return validWaterNormalLiteralPoint(baseline) && validWaterNormalLiteralPoint(value) &&
        std::memcmp(&baseline[0][3],&value[0][3],sizeof(float))==0 &&
        std::memcmp(baseline[3].data(),value[3].data(),sizeof(baseline[3]))==0 &&
        std::memcmp(&baseline[4][3],&value[4][3],sizeof(float))==0;
}
// Sampling-only targets intentionally differ from original color. Their exact
// anchors certify only normals, UV, ownership and depth, NEVER full-color parity.
inline bool waterNormalPairedSampleAnchorsExact(const WaterNormalLiteralPoint& original,
    const WaterNormalLiteralPoint& value,const std::array<float,4>& implicit,
    const std::array<float,2>& uv) {
    if(!validWaterNormalLiteralPoint(original) || !validWaterNormalLiteralPoint(value) ||
        implicit[3]!=1.f || !std::isfinite(uv[0]) || !std::isfinite(uv[1]))return false;
    for(float component:implicit)if(!std::isfinite(component))return false;
    return value[8]==std::array<float,4>{{1,1,1,1}} && value[4][3]==1.f &&
        value[5][3]==1.f && value[6][3]==1.f && value[7][3]==1.f &&
        std::memcmp(value[4].data(),implicit.data(),3*sizeof(float))==0 &&
        std::memcmp(value[3].data(),original[3].data(),sizeof(original[3]))==0 &&
        std::memcmp(value[7].data(),uv.data(),sizeof(uv))==0;
}
inline bool waterNormalPairedFineExact(const WaterNormalLiteralPoint& value) {
    return validWaterNormalLiteralPoint(value) && value[7][2]==1.f &&
        std::memcmp(value[5].data(),value[6].data(),sizeof(value[5]))==0;
}
inline bool waterNormalPairedInvalidExact(const WaterNormalLiteralPoint& fine,const WaterNormalLiteralPoint& value) {
    return validWaterNormalLiteralPoint(fine) && validWaterNormalLiteralPoint(value) && value[7][2]==0.f &&
        std::memcmp(fine[5].data(),value[5].data(),sizeof(fine[5]))==0 &&
        std::memcmp(fine[5].data(),value[6].data(),sizeof(fine[5]))==0;
}
// Private, immutable one-fragment counterfactual. Bottom-left pixel and GLOBAL
// native primitive ownership; the renderer selects exactly the owning draw.
// Values are decoded, blended wave samples, not UVs or a synthetic mip bias.
enum class WaterNormalSamplePolicy : unsigned { Literal=0, NativeGradient=1, NativeFineGradient=2, QuadGradient=3 };
struct WaterNormalLiteralControl {
    unsigned x=0,y=0,width=0,height=0,draw=0,primitive=0;
    WaterExplicitSamples samples{};
    bool active=false;
    WaterNormalSamplePolicy policy=WaterNormalSamplePolicy::Literal;
    bool quadNativeFine=false; // matched candidate graph without row transport; private negative
    bool quadSamplesOnly=false,quadWrongReciprocalW=false; // private diagnostic, default disabled
    unsigned quadSampleExportWave=0;
#ifdef FIREDODO_WATER_QUAD_WITNESS_ISOLATION_TEST
    // Offline-only negative experiment. Never present in the viewer control ABI.
    bool quadOmitValidityWitness=false;
#endif
    // 3 means no observation. 0..2 export one wave WITHOUT changing color
    // equations; every exported point still requires exact original color gates.
    unsigned observationWave=3;
    bool valid() const {
        return width && height && width<=4096 && height<=4096 && x<width && y<height &&
            static_cast<unsigned>(policy)<=3 && observationWave<=3 &&
            (!quadNativeFine || policy==WaterNormalSamplePolicy::QuadGradient) &&
            quadSampleExportWave<3 && (!quadWrongReciprocalW || quadSamplesOnly) &&
            (!quadSamplesOnly || (policy==WaterNormalSamplePolicy::QuadGradient && observationWave==3)) &&
            (observationWave==3 || policy==WaterNormalSamplePolicy::Literal) && validWaterExplicitPacket(samples);
    }
};
inline std::string waterNormalLiteralFloat(float value) {
    std::uint32_t bits=0; std::memcpy(&bits,&value,sizeof(bits));
    // asfloat receives literal IEEE bits. No decimal float parser or locale.
    return "asfloat("+std::to_string(bits)+"u)";
}
inline bool waterNormalLiteralSource(const char* original,const WaterNormalLiteralControl& control,
    unsigned localPrimitive,std::string& result) {
    result.clear(); if(!original || !control.valid()) return false;
    if(control.quadSamplesOnly) {
        if(control.policy!=WaterNormalSamplePolicy::QuadGradient || control.observationWave!=3)return false;
        return waterQuadSampleExportSource(original,control.quadNativeFine,
            control.quadWrongReciprocalW,localPrimitive,result,control.quadSampleExportWave);
    }
    const std::string signature="PSOut ps(VSOut input";
    const std::string marker="float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;";
    std::string source=original;
    const auto at=source.find(marker),ps=source.find(signature);
    if(at==std::string::npos || ps==std::string::npos || ps>=at ||
        source.find(marker,at+marker.size())!=std::string::npos ||
        source.find(signature,ps+signature.size())!=std::string::npos ||
        source.find("WATER_NORMAL_LITERAL")!=std::string::npos) return false;
    std::string injection="\n#ifdef WATER_NORMAL_LITERAL\n";
    std::string observation;
    if(control.observationWave<3) {
        const std::array<const char*,3> uv{{"input.bigWave","input.littleWave.xy","input.littleWave.zw"}};
        const std::string coordinate=uv[control.observationWave];
        // All derivatives, LOD queries and four SampleGrad calls precede the
        // one-fragment selection. dy remains native top-left convention.
        injection+="float2 normalObserveUV="+coordinate+";\n"
            "float2 normalObserveDX=ddx("+coordinate+"),normalObserveDY=ddy("+coordinate+");\n"
            "float2 normalObserveFineDX=ddx_fine("+coordinate+"),normalObserveFineDY=ddy_fine("+coordinate+");\n"
            "float normalObserveLOD=normalMap0.CalculateLevelOfDetailUnclamped(normalSampler0,"+coordinate+");\n"
            "uint normalObserveWidth,normalObserveHeight; normalMap0.GetDimensions(normalObserveWidth,normalObserveHeight);\n"
            "float2 normalObserveSize=float2(normalObserveWidth,normalObserveHeight);\n"
            "float normalObserveFineLOD=log2(max(max(length(normalObserveFineDX*normalObserveSize),"
            "length(normalObserveFineDY*normalObserveSize)),1e-30));\n";
        for(unsigned fine=0;fine<2;++fine) {
            const std::string id=fine?"Fine":"Default",dx=fine?"normalObserveFineDX":"normalObserveDX",
                dy=fine?"normalObserveFineDY":"normalObserveDY";
            injection+="float3 normalObserve"+id+"=lerp(normalMap0.SampleGrad(normalSampler0,"+coordinate+","+dx+","+dy+").xyz*2-1,"
                "normalMap1.SampleGrad(normalSampler1,"+coordinate+","+dx+","+dy+").xyz*2-1,blendFactor);\n";
        }
        const std::string tail="\n    return output; }";
        const auto end=source.find(tail,ps);
        if(end==std::string::npos || source.find(tail,end+tail.size())!=std::string::npos) return false;
        observation="\n#ifdef WATER_NORMAL_LITERAL\n[flatten] if(all(uint2(input.position.xy)==uint2("+
            std::to_string(control.x)+"u,"+std::to_string(control.height-1-control.y)+"u)) && normalLiteralPrimitive=="+
            std::to_string(localPrimitive)+"u) {\n"
            "float normalObserveFade=output.termRefraction.w;\n"
            "output.termRefraction=float4(normalObserveDX,normalObserveDY);\n"
            "output.termDirect=float4(normalObserveFineDX,normalObserveFineDY);\n"
            "output.termReflection=float4(normalObserveUV,normalObserveLOD,normalObserveFineLOD);\n"
            "output.termDirectFactors=float4(normalObserveDefault,normalObserveFade);\n"
            "output.termHighlight=float4(normalObserveFine,1);\n}\n#endif\n";
        source.insert(end,observation);
    }
    if(control.policy!=WaterNormalSamplePolicy::Literal) {
        const std::array<const char*,3> uv{{"input.bigWave","input.littleWave.xy","input.littleWave.zw"}};
        const bool fine=control.policy==WaterNormalSamplePolicy::NativeFineGradient;
        const bool quad=control.policy==WaterNormalSamplePolicy::QuadGradient;
        // Uniform unconditional derivatives and all six samples, BEFORE any
        // pixel/primitive selection. No derivative inside a divergent branch.
        for(unsigned wave=0;wave<3;++wave) {
            const std::string coordinate=uv[wave];
            const std::string gradient="normalControlQuad"+std::to_string(wave);
            if(quad)injection+="WaterQuadGradient "+gradient+"=waterQuadGradient("+coordinate+",1/input.position.w,input.position.xy,sceneExtent.y);\n";
            const std::string dx=quad?gradient+".value.xy":(fine?"ddx_fine(":"ddx(")+coordinate+")";
            const std::string dy=quad?"-"+gradient+".value.zw":(fine?"ddy_fine(":"ddy(")+coordinate+")";
            const auto sample=[&](unsigned map) {
                const std::string id=std::to_string(map);
                const std::string marker="normalMap"+id+".Sample(normalSampler"+id+","+coordinate+")";
                const auto location=source.find(marker);
                if(location==std::string::npos || source.find(marker,location+marker.size())!=std::string::npos) return std::string{};
                return "normalMap"+id+".SampleGrad(normalSampler"+id+","+coordinate+","+dx+","+dy+").xyz*2-1";
            };
            const auto a=sample(0),b=sample(1); if(a.empty() || b.empty()) return false;
            injection+="float3 normalControlWave"+std::to_string(wave+1)+"=lerp("+a+","+b+",blendFactor);\n";
        }
    }
    const std::string quadValid="normalControlQuad0.valid>.5 && normalControlQuad1.valid>.5 && normalControlQuad2.valid>.5";
    injection+=(control.policy==WaterNormalSamplePolicy::QuadGradient?"[branch] if(all(uint2(input.position.xy)==uint2(":"[flatten] if(all(uint2(input.position.xy)==uint2(")+std::to_string(control.x)+"u,"+
        std::to_string(control.height-1-control.y)+"u)) && normalLiteralPrimitive=="+
        std::to_string(localPrimitive)+"u"+
        (control.policy==WaterNormalSamplePolicy::QuadGradient?" && "+quadValid:std::string{})+
        ") {\n";
    for(unsigned wave=0;wave<3;++wave) {
        if(control.observationWave<3) continue; // observation NEVER injects wave normals
        if(control.policy!=WaterNormalSamplePolicy::Literal) {
            injection+="wave"+std::to_string(wave+1)+"=normalControlWave"+std::to_string(wave+1)+";\n";
            continue;
        }
        injection+="wave"+std::to_string(wave+1)+"=float3(";
        for(unsigned c=0;c<3;++c) { if(c) injection+=","; injection+=waterNormalLiteralFloat(control.samples[wave][c]); }
        injection+=");\n";
    }
    injection+="}\n#endif\n";
    bool emitQuadWitness=control.policy==WaterNormalSamplePolicy::QuadGradient && !control.quadNativeFine;
#ifdef FIREDODO_WATER_QUAD_WITNESS_ISOLATION_TEST
    emitQuadWitness=emitQuadWitness && !control.quadOmitValidityWitness;
#endif
    if(emitQuadWitness) {
        // A diagnostic term-only validity witness. Invalid transport never
        // replaces implicit normals; a finite fallback is NOT agreement.
        const std::string tail="\n    return output; }";
        const auto end=source.find(tail,ps);
        if(end==std::string::npos || source.find(tail,end+tail.size())!=std::string::npos)return false;
        source.insert(end,"\n#ifdef WATER_NORMAL_LITERAL\n[branch] if(all(uint2(input.position.xy)==uint2("+
            std::to_string(control.x)+"u,"+std::to_string(control.height-1-control.y)+"u)) && normalLiteralPrimitive=="+
            std::to_string(localPrimitive)+"u) output.termHighlight.w=("+quadValid+")?1:0;\n#endif\n");
    }
    source.insert(at,injection);
    source.insert(ps+signature.size(),"\n#ifdef WATER_NORMAL_LITERAL\n,uint normalLiteralPrimitive:SV_PrimitiveID\n#endif\n");
    if(control.policy==WaterNormalSamplePolicy::QuadGradient){
        if(source.find("WaterQuadGradient normalControlQuad0")==std::string::npos ||
            source.find("WaterQuadGradient waterQuadGradient")!=std::string::npos)return false;
        source.insert(ps,"#ifdef WATER_NORMAL_LITERAL\n"+std::string(control.quadNativeFine?"#define WATER_QUAD_REPHASE_NATIVE_FINE 1\n":"")+
            waterNormalQuadGradientShader()+"#endif\n");
    }
    result=std::move(source); return true;
}
// Color/normal/specular/D32 and original fade must survive the exporting PS
// exactly. Exported derivative/sample terms deliberately differ, so are NOT
// compared to original terms as a whole-nine-plane negative.
inline bool waterNormalObservationIndependentExact(const WaterNormalLiteralPoint& original,
    const WaterNormalLiteralPoint& observed) {
    if(!validWaterNormalLiteralPoint(original) || !validWaterNormalLiteralPoint(observed)) return false;
    return std::memcmp(original.data(),observed.data(),4*sizeof(original[0]))==0 &&
        std::memcmp(&original[4][3],&observed[7][3],sizeof(float))==0 && observed[8][3]==1.f;
}
inline bool waterNormalObservationDefaultExact(const WaterNormalLiteralPoint& observed,
    const std::array<float,4>& implicitSample) {
    return validWaterNormalLiteralPoint(observed) && implicitSample[3]==1.f &&
        std::memcmp(observed[7].data(),implicitSample.data(),3*sizeof(float))==0;
}
inline bool waterNormalObservationReferenceExact(const WaterNormalLiteralPoint& observed,
    const WaterWavePacket& waves,const WaterSamplingPacket& sampling,unsigned wave) {
    WaterExplicitInputs inputs{};
    if(wave>=3 || !validWaterNormalLiteralPoint(observed) || !makeWaterExplicitInputs(waves,sampling,inputs)) return false;
    const std::array<float,4> derivatives{{observed[4][0],observed[4][1],-observed[4][2],-observed[4][3]}};
    return std::memcmp(derivatives.data(),sampling[wave].data(),4*sizeof(float))==0 &&
        std::memcmp(observed[6].data(),inputs[wave].data(),3*sizeof(float))==0;
}
}
