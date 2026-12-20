// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define main unusedImpostorCpuSkyBindingMain
#include "firedodo_impostor_cpu_sky_binding_test.cpp"
#undef main
#include "../firedodo_gl_world_cpu_sky_binding.h"

namespace world_cpu_sky_test
{
using namespace firedodo_native;
struct WorldApi:Api
{
    bool block=false;int specular=1,legacy=29;
    explicit WorldApi(std::uint32_t roles=63):Api(true) {
        fields={{"environmentMap",0x8b60},{"env_mat",0x8b5b},{"reflection_probe_ambiance",0x1406},
            {"brdfLut",0x8b5e},{"lightFunc",0x8b5e},{"use_specular_occlusion",0x1404},
            {"mirror_flag",0x1406},{"has_planar_mirror",0x1404},{"heroProbeCount",0x1404},
            {"sceneMap",0x8b5e},{"depthMap",0x8b5e},{"normalMap",0x8b5e},{"shadowMap0",0x8b62}};
        const std::array<const char*,6> roleNames{{"environmentMap","env_mat","reflection_probe_ambiance",
            "brdfLut","lightFunc","use_specular_occlusion"}};
        for(unsigned role=0;role<roleNames.size();++role)if(!(roles&(1u<<role)))
            fields.erase(std::remove_if(fields.begin(),fields.end(),[&](const auto& value){return value.name==roleNames[role];}),fields.end());
    }
    unsigned glGetUniformBlockIndex(unsigned,const char*) {return block?0u:0xffffffffu;}
    void glGetIntegerv(unsigned name,int* value) {
        if(name==0x8069){*value=active==0x84c6?legacy:lut;return;}Api::glGetIntegerv(name,value);
    }
    void glGetUniformiv(unsigned,int at,int* value) {
        const auto& name=fields[static_cast<std::size_t>(at-1)].name;
        *value=name=="environmentMap"?cubeUnit:name=="brdfLut"?lutUnit:name=="lightFunc"?6:
            name=="has_planar_mirror"?planar:name=="heroProbeCount"?hero:name=="use_specular_occlusion"?specular:0;
    }
    void glGetUniformfv(unsigned,int at,float* value) {
        ++environmentReads;const auto& name=fields[static_cast<std::size_t>(at-1)].name;
        if(name=="env_mat")std::copy(matrix.begin(),matrix.end(),value);
        else *value=name=="reflection_probe_ambiance"?ambiance:static_cast<float>(mirror);
    }
};
static unsigned worldChecks=0;
static bool success=true;
static void verify(bool value,const char* label) {
    ++worldChecks;if(!value){success=false;std::fprintf(stderr,"FAIL %s\n",label);}
}
static bool observe(WorldApi& api,std::uint32_t required,WorldCpuSkyBinding& out,std::string& reason) {
    return captureWorldCpuSkyBinding(api,8,19,23,29,required,out,reason,true);
}
}

int main()
{
    using namespace world_cpu_sky_test;
    WorldCpuSkyBinding out;std::string reason;
    for(std::uint32_t roles:{63u,15u,23u,4u,3u,7u,0u}) {
        WorldApi api(roles);
        verify(observe(api,roles,out,reason),"actual active deferred/PBR/legacy/ordinary/avatar/particle/shiny/water roles accepted");
        verify(out.fields==roles && api.active==0x84c7 && !api.pixelReads,"only exact active provider roles retained and active unit restored without image reads");
        if(roles&WorldCpuSkyMatrix)verify(out.environmentTransform==std::array<float,9>{{1,4,7,2,5,8,3,6,9}},"actual linked environment matrix transposed exactly");
        if(roles&WorldCpuSkySpecularOcclusion)verify(out.specularOcclusion,"main soften specular occlusion retained independently of reflection implementation");
    }
    for(float ambiance:{0.f,1.f,1.1f,10.f}) {
        WorldApi api;api.ambiance=ambiance;
        verify(observe(api,63,out,reason) && out.ambiance==ambiance,"entire actual sky ambiance range preserves extrapolating GLSL mix factor");
    }
    std::vector<std::function<void(WorldApi&)>> invalid{
        [](auto& a){a.program=9;},[](auto& a){a.linked=0;},[](auto& a){a.block=true;},
        [](auto& a){a.fields[0].type=0x8b5e;},[](auto& a){a.fields[1].type=0x8b5c;},
        [](auto& a){a.fields[2].size=2;},[](auto& a){a.fields[3].name+="[0]";},
        [](auto& a){a.fields.push_back({"reflectionProbes",0x900c});},
        [](auto& a){a.fields.push_back({"irradianceProbes",0x900c});},
        [](auto& a){a.fields.push_back({"heroProbes",0x900c});},
        [](auto& a){a.fields.push_back({"refSphere[0]",0x8b52,256});},
        [](auto& a){a.fields.push_back({"refNeighbor[0]",0x8b55,256});},
        [](auto& a){a.mirror=1;},[](auto& a){a.planar=1;},[](auto& a){a.hero=1;},
        [](auto& a){a.specular=2;},[](auto& a){a.cube=20;},[](auto& a){a.lut=24;},[](auto& a){a.legacy=30;},
        [](auto& a){a.sampler=1;},[](auto& a){a.cubeUnit=-1;},[](auto& a){a.lutUnit=16;},
        [](auto& a){a.seamless=false;},[](auto& a){a.cubeFilter=0x2703;},[](auto& a){a.cubeWrap=0x2901;},
        [](auto& a){a.cubeBase=1;},[](auto& a){a.cubeCompare=0x884e;},[](auto& a){a.bias=.1f;},
        [](auto& a){a.minLod=1;},[](auto& a){a.maxLod=-1;},[](auto& a){a.anisotropy=8;},
        [](auto& a){a.swizzle[0]=6405;},[](auto& a){a.missingLocation=true;},
        [](auto& a){a.matrix[0]=std::numeric_limits<float>::infinity();},
        [](auto& a){a.ambiance=-.1f;},[](auto& a){a.ambiance=10.1f;},
        [](auto& a){a.ambiance=std::numeric_limits<float>::quiet_NaN();}
    };
    for(unsigned face=0;face<6;++face)invalid.push_back([face](auto& a){a.badFace=static_cast<int>(face);a.badExtent=32;});
    for(const auto& mutate:invalid) {
        WorldApi api;mutate(api);out.fields=999;
        verify(!observe(api,63,out,reason),"changed program/typed field/provider/owner/sampling policy rejected");
        verify(!out.fields && !reason.empty() && api.active==0x84c7 && !api.pixelReads,"rejected witness is atomic and never imports scene/probe/cube pixels");
    }
    WorldApi incomplete(1);
    verify(!observe(incomplete,0,out,reason),"cube sampler without linked matrix rejected even with optimized-role policy");
    WorldApi missing(4);
    verify(!observe(missing,7,out,reason),"optimized ordinary witness cannot impersonate complete deferred provider");
    WorldApi typed;typed.fields[1].type=0x8b5c;
    verify(!observe(typed,63,out,reason) && !typed.environmentReads,"uniform sizes proved before any narrow read");
    if(success)std::printf("PASS world CPU sky binding %u checks devices=0 GLContexts=0 imageReadbacks=0\n",worldChecks);
    return success?0:1;
}
