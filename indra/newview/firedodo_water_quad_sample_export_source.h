// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
#include <array>
#include <utility>
#include "firedodo_water_normal_quad_control.h"

// Private diagnostic sampling PS. Retains the original compiled VS/root/raster,
// but deliberately does NOT execute or certify the full-color PS. Its native
// implicit sample anchors must match the original observed normals exactly.
inline bool waterQuadSampleExportSource(const char* original,bool fine,bool wrongW,
    unsigned localPrimitive,std::string& result,unsigned wave=0) {
    result.clear(); if(!original || wave>=3)return false;
    std::string source=original;
    const std::string signature="PSOut ps(VSOut input",tail="\n    return output; }";
    const auto start=source.find(signature),end=source.find(tail,start);
    if(start==std::string::npos || end==std::string::npos ||
        source.find(signature,start+signature.size())!=std::string::npos ||
        source.find(tail,end+tail.size())!=std::string::npos)return false;
    std::string ps="#ifdef WATER_NORMAL_LITERAL\n";
    if(fine)ps+="#define WATER_QUAD_REPHASE_NATIVE_FINE 1\n";
    ps+=firedodo_native::waterNormalQuadGradientShader();
    ps+="PSOut ps(VSOut input,uint primitive:SV_PrimitiveID) { PSOut output=(PSOut)0;\n";
    const std::array<const char*,3> uv{{"input.bigWave","input.littleWave.xy","input.littleWave.zw"}};
    const std::string coordinate=uv[wave];
    ps+="WaterQuadGradient q=waterQuadGradient("+coordinate+","+
        (wrongW?std::string("0"):std::string("1/input.position.w"))+",input.position.xy,sceneExtent.y);\n";
    ps+="float2 dx=ddx_fine("+coordinate+"),dy=ddy_fine("+coordinate+");\n";
    ps+="float3 implicit=lerp(normalMap0.Sample(normalSampler0,"+coordinate+
        ").xyz*2-1,normalMap1.Sample(normalSampler1,"+coordinate+").xyz*2-1,blendFactor);\n";
    ps+="float3 nativeFine=lerp(normalMap0.SampleGrad(normalSampler0,"+coordinate+",dx,dy).xyz*2-1,"
        "normalMap1.SampleGrad(normalSampler1,"+coordinate+",dx,dy).xyz*2-1,blendFactor);\n";
    ps+="float3 corrected=lerp(normalMap0.SampleGrad(normalSampler0,"+coordinate+",q.value.xy,-q.value.zw).xyz*2-1,"
        "normalMap1.SampleGrad(normalSampler1,"+coordinate+",q.value.xy,-q.value.zw).xyz*2-1,blendFactor);\n";
    // Terms are R32F; original diffuse/specular/normal targets can be FP16.
    // Never compare a quantized sample export against an original FP32 anchor.
    ps+="output.termRefraction=float4(implicit,1); output.termDirect=float4(nativeFine,1);\n";
    ps+="output.termReflection=float4(corrected,1); output.termDirectFactors=float4("+coordinate+",q.valid,1);\n";
    ps+="output.termHighlight=float4((primitive=="+std::to_string(localPrimitive)+"u)?1:0,1,1,1);\n";
    ps+="return output; }\n#else\n";
    source.insert(end+tail.size(),"\n#endif\n");
    source.insert(start,ps);
    result=std::move(source); return true;
}
