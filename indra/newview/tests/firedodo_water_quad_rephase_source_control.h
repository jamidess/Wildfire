// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <array>
#include <string>
#include <utility>

// TEST ONLY. Transport a rational interpolant's finite Y difference to the
// GL-origin row pair. No viewport shift, UV replacement or captured gradients.
// Float interpolation/rounding and real water RGB still require GPU evidence.
#include "../firedodo_water_normal_quad_control.h"

inline std::string waterOfflineQuadGradientShader() {
    return firedodo_native::waterNormalQuadGradientShader();
}

// Actual native water source copy. Inactive compilation keeps all original
// implicit calls; activation changes only the six sampling calls and adds the
// three unconditional gradient evaluations. Original source is never edited.
inline bool waterOfflineQuadRephaseSource(const char* source,std::string& result) {
    result.clear(); if(!source) return false;
    std::string candidate=source;
    const std::string ps="PSOut ps(VSOut input",first="    float3 a0=normalMap0.Sample(normalSampler0,input.bigWave).xyz*2-1;";
    const auto at=candidate.find(ps),body=candidate.find(first);
    if(at==std::string::npos || candidate.find(ps,at+ps.size())!=std::string::npos ||
       body==std::string::npos || body<at || candidate.find("waterQuadGradient")!=std::string::npos) return false;
    const std::array<const char*,3> coordinates{{"input.bigWave","input.littleWave.xy","input.littleWave.zw"}};
    std::string active;
    for(unsigned w=0;w<3;++w) active+="    WaterQuadGradient waterQuad"+std::to_string(w)+
        "=waterQuadGradient("+coordinates[w]+",1/input.position.w,input.position.xy,sceneExtent.y);\n";
    std::string original;
    for(unsigned map=0;map<2;++map) for(unsigned w=0;w<3;++w) {
        const std::string name=std::string(map?"b":"a")+std::to_string(w),texture="normalMap"+std::to_string(map),sampler="normalSampler"+std::to_string(map);
        const std::string call=texture+".Sample("+sampler+","+coordinates[w]+")";
        const auto callAt=candidate.find(call);
        if(callAt==std::string::npos || candidate.find(call,callAt+call.size())!=std::string::npos) return false;
        const std::string line="    float3 "+name+"="+call+".xyz*2-1;";
        const auto position=candidate.find(line);
        if(position==std::string::npos || candidate.find(line,position+line.size())!=std::string::npos) return false;
        original+=line+'\n';
        active+="    float3 "+name+"="+texture+".SampleGrad("+sampler+","+coordinates[w]+",waterQuad"+
            std::to_string(w)+".value.xy,-waterQuad"+std::to_string(w)+".value.zw).xyz*2-1;\n";
    }
    if(candidate.compare(body,original.size(),original)!=0) return false;
    candidate.replace(body,original.size(),"#ifdef WATER_QUAD_REPHASE_ACTIVE\n"+active+"#else\n"+original+"#endif\n");
    candidate.insert(at,"#ifdef WATER_QUAD_REPHASE_ACTIVE\n"+waterOfflineQuadGradientShader()+"#endif\n");
    result=std::move(candidate); return true;
}
