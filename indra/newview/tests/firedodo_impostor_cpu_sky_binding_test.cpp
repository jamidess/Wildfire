// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_impostor_cpu_sky_binding.h"
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>

namespace
{
using firedodo_native::ImpostorCpuSkyBinding;
struct Api
{
    struct Field {std::string name;unsigned type;int size=1;};
    std::vector<Field> fields;
    std::array<float,9> matrix{{1,2,3,4,5,6,7,8,9}};
    int active=0x84c7,program=8,linked=1,cube=19,lut=23,sampler=0,cubeUnit=3,lutUnit=5;
    int cubeFilter=0x2601,cubeWrap=0x812f,cubeBase=0,cubeCompare=0,badFace=-1,badExtent=0,mirror=0,planar=0,hero=0;
    std::array<int,4> swizzle{{6403,6404,6405,6406}};
    float ambiance=.37f;
    float bias=0,minLod=-1000,maxLod=1000,anisotropy=1;
    bool seamless=true,missingLocation=false;
    unsigned pixelReads=0,environmentReads=0;
    explicit Api(bool pbr) : fields{{"environmentMap",0x8b60},{"env_mat",0x8b5b},
        {"reflection_probe_ambiance",0x1406},{pbr?"brdfLut":"lightFunc",0x8b5e},
        {"mirror_flag",0x1406},{"has_planar_mirror",0x1404},{"heroProbeCount",0x1404}} {}
    void glGetIntegerv(unsigned name,int* value) {
        *value=name==0x8b8d?program:name==0x84e0?active:name==0x8b4d?16:
            name==0x8514?cube:name==0x8069?lut:name==0x8919?sampler:0;
    }
    void glGetProgramiv(unsigned,unsigned name,int* value) {
        *value=name==0x8b82?linked:name==0x8b86?static_cast<int>(fields.size()):256;
    }
    void glGetActiveUniform(unsigned,unsigned index,int,int* length,int* size,unsigned* type,char* name) {
        const auto& field=fields[index];*length=static_cast<int>(field.name.size());*size=field.size;*type=field.type;
        std::memcpy(name,field.name.c_str(),field.name.size()+1);
    }
    int glGetUniformLocation(unsigned,const char* name) {
        if(missingLocation)return -1;
        for(std::size_t at=0;at<fields.size();++at)if(fields[at].name==name)return static_cast<int>(at)+1;
        return -1;
    }
    void glGetUniformiv(unsigned,int at,int* value) {*value=at==1?cubeUnit:at==4?lutUnit:at==6?planar:at==7?hero:0;}
    void glGetUniformfv(unsigned,int at,float* value) {
        ++environmentReads;
        if(at==2)std::copy(matrix.begin(),matrix.end(),value);
        else *value=at==3?ambiance:static_cast<float>(mirror);
    }
    void glActiveTexture(unsigned unit) {active=static_cast<int>(unit);}
    bool glIsEnabled(unsigned) {return seamless;}
    void glGetTexParameteriv(unsigned,unsigned name,int* value) {
        if(name==0x8e46){std::copy(swizzle.begin(),swizzle.end(),value);return;}
        *value=name==0x2801 || name==0x2800?cubeFilter:name==0x813c?cubeBase:name==0x884c?cubeCompare:cubeWrap;
    }
    void glGetTexParameterfv(unsigned,unsigned name,float* value) {
        *value=name==0x8501?bias:name==0x813a?minLod:name==0x813b?maxLod:anisotropy;
    }
    void glGetTexLevelParameteriv(unsigned face,int,unsigned name,int* value) {
        *value=name==0x1003?0x8058:64;
        if(static_cast<int>(face-0x8515)==badFace)*value=badExtent;
    }
    unsigned glGetError() {return 0;}
};
unsigned checks=0;
bool okay=true;
void check(bool value,const char* label) {++checks;if(!value){okay=false;std::fprintf(stderr,"FAIL %s\n",label);}}
bool capture(Api& api,bool pbr,ImpostorCpuSkyBinding& output,std::string& reason) {
    return firedodo_native::captureImpostorCpuSkyBinding(api,8,pbr,19,23,output,reason,true);
}
}

int main()
{
    for(bool pbr:{false,true}) {
        Api api(pbr);ImpostorCpuSkyBinding output;std::string reason;
        check(capture(api,pbr,output,reason),"class2 original CPU cube and family-specific LUT accepted");
        check(output.cube==19 && output.lut==23 && output.ambiance==api.ambiance,"exact named input owners retained");
        check(output.environmentTransform==std::array<float,9>{{1,4,7,2,5,8,3,6,9}},"linked column-major matrix transposed without normalization");
        check(api.active==0x84c7 && !api.pixelReads,"active texture restored with no scene or cube readback");
        for(float ambiance:{0.f,1.f,1.1f,10.f}) {
            Api ranged(pbr);ranged.ambiance=ambiance;
            check(capture(ranged,pbr,output,reason) && output.ambiance==ambiance,
                "entire stock source ambiance range retained without clamping");
        }
        std::vector<std::function<void(Api&)>> invalid{
            [](Api& value){value.program=9;},[](Api& value){value.linked=0;},
            [](Api& value){value.fields[0].type=0x8b5e;},[](Api& value){value.fields[1].type=0x8b5c;},
            [](Api& value){value.fields[2].size=2;},[](Api& value){value.fields[2].name+="[0]";},
            [](Api& value){value.fields.erase(value.fields.begin()+1);},
            [](Api& value){value.fields.push_back({"sceneMap",0x8b5e});},
            [](Api& value){value.fields.push_back({"depthMap",0x8b5e});},
            [](Api& value){value.fields.push_back({"reflectionProbes",0x900c});},
            [](Api& value){value.fields.push_back({"refSphere[0]",0x8b52,256});},
            [](Api& value){value.fields.push_back({"shadowMap3",0x8b62});},
            [](Api& value){value.mirror=1;},[](Api& value){value.planar=1;},[](Api& value){value.hero=1;},
            [](Api& value){value.cube=20;},[](Api& value){value.lut=24;},[](Api& value){value.sampler=2;},
            [](Api& value){value.cubeUnit=16;},[](Api& value){value.lutUnit=-1;},
            [](Api& value){value.seamless=false;},[](Api& value){value.cubeFilter=0x2703;},
            [](Api& value){value.cubeWrap=0x2901;},[](Api& value){value.cubeBase=1;},
            [](Api& value){value.cubeCompare=0x884e;},[](Api& value){value.bias=1;},
            [](Api& value){value.minLod=1;},[](Api& value){value.maxLod=-1;},[](Api& value){value.anisotropy=8;},
            [](Api& value){value.swizzle[0]=6405;},
            [](Api& value){value.matrix[8]=std::numeric_limits<float>::quiet_NaN();},
            [](Api& value){value.ambiance=std::numeric_limits<float>::infinity();},
            [](Api& value){value.ambiance=10.1f;},[](Api& value){value.ambiance=-.1f;},[](Api& value){value.missingLocation=true;}
        };
        for(unsigned face=0;face<6;++face)invalid.push_back([face](Api& value){value.badFace=static_cast<int>(face);value.badExtent=32;});
        for(const auto& mutation:invalid) {
            Api changed(pbr);mutation(changed);output.cube=999;
            check(!capture(changed,pbr,output,reason),"changed producer, dependency, format or sampling policy rejected");
            check(output.cube==0 && !reason.empty() && !changed.pixelReads,"rejected observation leaves no partial owner and never reads pixels");
            check(changed.active==0x84c7,"failed binding observation restores active unit");
        }
        // Reflection rejection happens before querying a wrongly typed matrix.
        Api malformed(pbr);malformed.fields[1].type=0x8b5c;
        check(!capture(malformed,pbr,output,reason) && !malformed.environmentReads,"uniform width is certified before any read");
    }
    if(okay)std::printf("PASS impostor CPU sky binding %u checks devices=0 GLContexts=0 imageReadbacks=0\n",checks);
    return okay?0:1;
}
