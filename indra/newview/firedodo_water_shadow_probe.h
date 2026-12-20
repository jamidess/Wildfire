// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include <array>
#include <cmath>
#include <string>

namespace firedodo_native
{
// Receiver XYZ/directional cosine, normal XYZ/Poisson flag, weights, PCF,
// reference UV/pre-contact shadow/final shadow. Uncalled cascades have PCF=-1.
using WaterShadowPacket=std::array<std::array<float,4>,5>;
// Cascade-zero Poisson: biased coordinate XYZ/nDotL; slope/slopeBias/referenceZ/angle;
// screen UV/pixel XY; cosine/sine/inverse-resolution XY; actual tap-zero XYZ/final shadow.
using WaterShadowInputPacket=WaterShadowPacket;
inline bool validWaterShadowInputPacket(const WaterShadowInputPacket& packet)
{
    for(const auto& plane:packet) for(float value:plane) if(!std::isfinite(value)) return false;
    return packet[0][3]>=.001f && packet[1][0]>=0 && packet[1][1]>=0 &&
        packet[1][3]>=0 && packet[1][3]<=6.283186f &&
        std::abs(packet[3][0]*packet[3][0]+packet[3][1]*packet[3][1]-1)<.002f &&
        packet[3][2]>0 && packet[3][3]>0 && packet[4][3]>=0;
}
using WaterShadowTapPacket=std::array<std::array<float,4>,16>; // actual UV, compare depth, compare result
using WaterShadowTapInputs=WaterShadowTapPacket; // UV, compare depth, coverage=1
using WaterShadowTapSamples=WaterShadowTapPacket; // compare result, reserved=0, reserved=0, coverage=1
inline bool validWaterShadowTapPacket(const WaterShadowTapPacket& packet)
{
    for(const auto& tap:packet) {
        for(float value:tap) if(!std::isfinite(value)) return false;
        if(tap[3]<0 || tap[3]>1) return false;
    }
    return true;
}
inline bool validWaterShadowTapInputs(const WaterShadowTapInputs& packet)
{
    if(!validWaterShadowTapPacket(packet)) return false;
    for(const auto& tap:packet) if(tap[3]!=1) return false;
    return true;
}
inline bool validWaterShadowTapSamples(const WaterShadowTapSamples& packet)
{
    for(const auto& tap:packet) {
        for(float value:tap) if(!std::isfinite(value)) return false;
        if(tap[0]<0 || tap[0]>1 || tap[1]!=0 || tap[2]!=0 || tap[3]!=1) return false;
    }
    return true;
}
// Private reconstructed-Poisson control. Only cosine/sine come from rotation;
// coordinate, comparison depth and both filter radii remain from receiver.
// CPU arithmetic is not assumed identical to either production compiler: the
// caller must gate reconstructed baselines against captured actual samples.
inline bool makeWaterShadowRotationInputs(const WaterShadowInputPacket& receiver,
    const WaterShadowInputPacket& rotation,WaterShadowTapInputs& result)
{
    result={};
    if(!validWaterShadowInputPacket(receiver) || !validWaterShadowInputPacket(rotation)) return false;
    constexpr std::array<std::array<float,2>,16> disk={{
        {{-.94201624f,-.39906216f}},{{.94558609f,-.76890725f}},
        {{-.09418410f,-.92938870f}},{{.34495938f,.29387760f}},
        {{-.91588581f,.45771432f}},{{-.81544232f,-.87912464f}},
        {{-.38277543f,.27676845f}},{{.97484398f,.75648379f}},
        {{.44323325f,-.97511554f}},{{.53742981f,-.47373420f}},
        {{-.26496911f,-.41893023f}},{{.79197514f,.19090188f}},
        {{-.24188840f,.99706507f}},{{-.81409955f,.91437590f}},
        {{.19984126f,.78641367f}},{{.14383161f,-.14100790f}}}};
    WaterShadowTapInputs candidate{};
    const float cosine=rotation[3][0],sine=rotation[3][1];
    for(unsigned tap=0;tap<16;++tap) {
        const float x=disk[tap][0]*cosine-disk[tap][1]*sine;
        const float y=disk[tap][0]*sine+disk[tap][1]*cosine;
        candidate[tap]={receiver[0][0]+x*receiver[3][2],
            receiver[0][1]+y*receiver[3][3],receiver[1][2],1};
    }
    if(!validWaterShadowTapInputs(candidate)) return false;
    result=candidate; return true;
}
inline bool validWaterShadowPacket(const WaterShadowPacket& packet)
{
    for(const auto& plane:packet) for(float value:plane) if(!std::isfinite(value)) return false;
    float length=0;
    for(unsigned c=0;c<3;++c) length+=packet[1][c]*packet[1][c];
    if(std::abs(length-1)>.002f || packet[0][3]<0 || packet[0][3]>1 ||
       (packet[1][3]!=0 && packet[1][3]!=1) || packet[4][2]<0 || packet[4][3]<0) return false;
    for(unsigned c=0;c<4;++c) {
        if(packet[2][c]<0 || packet[2][c]>1 ||
           (packet[3][c]!=-1 && (packet[3][c]<0 || packet[3][c]>1)) ||
           (packet[3][c]==-1 && packet[2][c]!=0)) return false;
    }
    return true;
}
struct WaterShadowObservation
{
    WaterShadowPacket packet{};
    std::array<float,4> color{};
    WaterShadowTapPacket taps{};
    WaterShadowInputPacket inputs{};
    bool inputsComplete=false;
    float samplerAnisotropy=0;
    bool tapsComplete=false;
    bool complete=false;
    bool valid() const {
        if(!complete || !validWaterShadowPacket(packet)) return false;
        for(float value:color) if(!std::isfinite(value)) return false;
        return true;
    }
};

// Instrument only the attached directional-shadow provider in a THIRD private
// clone. Wrap actual PCF return values, never re-evaluate a sampler expression.
inline bool waterShadowProvider(const std::string& source,std::string& result)
{
    result.clear();
    const std::string signature="float sampleDirectionalShadow(vec3 pos, vec3 norm, vec2 pos_screen)";
    const auto start=source.find(signature),end=source.find("float sampleSpotShadow",start);
    if(source.size()>2*1024*1024 || start==std::string::npos || end==std::string::npos ||
       source.find(signature,start+1)!=std::string::npos || source.find("firedodoWaterShadow")!=std::string::npos) return false;
    std::string body=source.substr(start,end-start);
    const auto replace=[&](const std::string& anchor,const std::string& replacement) {
        const auto at=body.find(anchor);
        if(at==std::string::npos || body.find(anchor,at+1)!=std::string::npos) return false;
        body.replace(at,anchor.size(),replacement); return true;
    };
    if(!replace("#if defined(SUN_SHADOW)",
        "firedodoWaterShadowReceiver=vec4(pos, 0); firedodoWaterShadowNormal=vec4(norm, float(rtx_replace_shadows == 1));\n"
        "    firedodoWaterShadowWeights=vec4(0); firedodoWaterShadowPcfValues=vec4(-1);\n"
        "    firedodoWaterShadowScreen=vec4(pos_screen, 1, 1);\n#if defined(SUN_SHADOW)")) return false;
    if(!replace("dp_directional_light = clamp(dp_directional_light, 0.0, 1.0);",
        "dp_directional_light = clamp(dp_directional_light, 0.0, 1.0);\n    firedodoWaterShadowReceiver.w=dp_directional_light;")) return false;
    const char* scales[]={"1.0","0.85","0.65","0.45"};
    for(unsigned c=0;c<4;++c) {
        const auto call="pcfShadow(shadowMap"+std::to_string(c)+", norm, lpos, 1.0, "+scales[c]+", pos_screen, light_dir)";
        if(!replace(call+"*w","firedodoWaterShadowObservePcf("+std::to_string(c)+", "+call+", w)*w")) return false;
    }
    if(!replace("//shadow = min(dp_directional_light,shadow);",
        "firedodoWaterShadowScreen.z=shadow;\n    //shadow = min(dp_directional_light,shadow);")) return false;
    if(!replace("return shadow;","firedodoWaterShadowScreen.w=shadow;\n    return shadow;")) return false;
    const std::string declarations=
        "vec4 firedodoWaterShadowReceiver, firedodoWaterShadowNormal, firedodoWaterShadowWeights, firedodoWaterShadowPcfValues, firedodoWaterShadowScreen;\n"
        "float firedodoWaterShadowObservePcf(int cascade, float value, float weight) { firedodoWaterShadowWeights[cascade]=weight; firedodoWaterShadowPcfValues[cascade]=value; return value; }\n"
        "vec4 firedodoWaterShadowPlane(int plane) { if(plane==0) return firedodoWaterShadowReceiver; if(plane==1) return firedodoWaterShadowNormal; if(plane==2) return firedodoWaterShadowWeights; if(plane==3) return firedodoWaterShadowPcfValues; return firedodoWaterShadowScreen; }\n";
    result=source.substr(0,start)+declarations+body+source.substr(end);
    // Observe only the currently investigated cascade zero, Poisson branch.
    // Legacy/far/other-cascade observations remain valid but expose no tap control.
    const std::string pcfSignature="float pcfShadow(sampler2DShadow shadowMap, vec3 norm, vec4 stc, float bias_mul, float filter_scale, vec2 pos_screen, vec3 light_dir)";
    const std::string sample="shadow += texture(shadowMap, vec3(stc.xy + disk_offset, z_biased));";
    const auto pcf=result.find(pcfSignature),tap=result.find(sample,pcf),pcfEnd=result.find("float pcfSpotShadow",pcf);
    if(pcf==std::string::npos || tap==std::string::npos || pcfEnd==std::string::npos || tap>=pcfEnd ||
       result.find(pcfSignature,pcf+1)!=std::string::npos || result.find(sample,tap+1)!=std::string::npos) { result.clear(); return false; }
    result.replace(tap,sample.size(),
        "vec3 firedodoTapCoordinate=vec3(stc.xy + disk_offset, z_biased);\n"
        "            float firedodoTapValue=texture(shadowMap, firedodoTapCoordinate);\n"
        "            shadow += firedodoTapValue;\n"
        "            if(firedodoCascade==0) firedodoWaterShadowTaps[i]=vec4(firedodoTapCoordinate, firedodoTapValue);");
    result.replace(pcf,pcfSignature.size(),pcfSignature.substr(0,pcfSignature.size()-1)+", int firedodoCascade)");
    result.insert(pcf,"vec4 firedodoWaterShadowTaps[16]; vec4 firedodoWaterShadowInputs[5];\n"
        "vec4 firedodoWaterShadowTap(int tap) { return firedodoWaterShadowTaps[tap]; }\n");
    const std::string rotation="mat2 disk_rot = mat2(cos(rot_angle), sin(rot_angle), -sin(rot_angle), cos(rot_angle));";
    const auto rotationAt=result.find(rotation);
    const auto rotationEnd=result.find("float pcfSpotShadow");
    if(rotationAt==std::string::npos || rotationAt>=rotationEnd || result.find(rotation,rotationAt+1)<rotationEnd) { result.clear(); return false; }
    result.insert(rotationAt+rotation.size(),
        "\n        if(firedodoCascade==0) { firedodoWaterShadowInputs[0]=vec4(stc.xyz,n_dot_l);"
        " firedodoWaterShadowInputs[1]=vec4(slope,slope_bias,z_biased,rot_angle);"
        " firedodoWaterShadowInputs[2]=vec4(pos_screen,pos_screen*screen_res);"
        " firedodoWaterShadowInputs[3]=vec4(disk_rot[0],inv_res); }\n");
    for(unsigned c=0;c<4;++c) {
        const auto call="pcfShadow(shadowMap"+std::to_string(c)+", norm, lpos, 1.0, "+scales[c]+", pos_screen, light_dir)";
        const auto at=result.find(call);
        result.replace(at,call.size(),call.substr(0,call.size()-1)+", "+std::to_string(c)+")");
    }
    const auto init=result.find("firedodoWaterShadowReceiver=vec4(pos, 0);");
    result.insert(init,"for(int tap=0;tap<16;++tap) firedodoWaterShadowTaps[tap]=vec4(0,0,0,-1);"
        " for(int plane=0;plane<5;++plane) firedodoWaterShadowInputs[plane]=vec4(0);\n    ");
    result+="\nvec4 firedodoWaterShadowInput(int plane) { if(plane==4) return vec4(firedodoWaterShadowTaps[0].xyz, firedodoWaterShadowScreen.w); return firedodoWaterShadowInputs[plane]; }\n";
    return true;
}
}
