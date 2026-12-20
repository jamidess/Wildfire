// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define main unusedOriginalCpuSkyBindingTest
#include "firedodo_impostor_cpu_sky_binding_test.cpp"
#undef main
#include "../firedodo_gl_impostor_class2_source_binding.h"
#include "../firedodo_impostor_source_environment_policy.h"

namespace source_class2_test
{
using namespace firedodo_native;
struct SourceApi:Api
{
    bool block=false;int legacy=29,contact=0,specular=0;
    explicit SourceApi(std::uint32_t roles=WorldCpuSkyAmbiance):Api(true) {
        fields={{"environmentMap",0x8b60},{"env_mat",0x8b5b},{"reflection_probe_ambiance",0x1406},
            {"brdfLut",0x8b5e},{"lightFunc",0x8b5e},{"use_specular_occlusion",0x1404},
            {"mirror_flag",0x1406},{"has_planar_mirror",0x1404},{"heroProbeCount",0x1404}};
        const std::array<const char*,6> names{{"environmentMap","env_mat","reflection_probe_ambiance",
            "brdfLut","lightFunc","use_specular_occlusion"}};
        for(unsigned role=0;role<names.size();++role)if(!(roles&(1u<<role)))
            fields.erase(std::remove_if(fields.begin(),fields.end(),[&](const auto& field){return field.name==names[role];}),fields.end());
    }
    unsigned glGetUniformBlockIndex(unsigned,const char*) {return block?0u:0xffffffffu;}
    void glGetIntegerv(unsigned name,int* value) {
        if(name==0x8069){*value=active==0x84c6?legacy:lut;return;}Api::glGetIntegerv(name,value);
    }
    void glGetUniformiv(unsigned,int at,int* value) {
        const auto& name=fields[static_cast<std::size_t>(at-1)].name;
        *value=name=="environmentMap"?cubeUnit:name=="brdfLut"?lutUnit:name=="lightFunc"?6:
            name=="has_planar_mirror"?planar:name=="heroProbeCount"?hero:name=="use_specular_occlusion"?specular:
            name=="rtx_contact_shadows"?contact:0;
    }
    void glGetUniformfv(unsigned,int at,float* value) {
        ++environmentReads;const auto& name=fields[static_cast<std::size_t>(at-1)].name;
        if(name=="env_mat")std::copy(matrix.begin(),matrix.end(),value);
        else *value=name=="reflection_probe_ambiance"?ambiance:static_cast<float>(mirror);
    }
};
unsigned count=0;bool success=true;
void verify(bool accepted,const char* label) {++count;if(!accepted){success=false;std::fprintf(stderr,"FAIL %s\n",label);}}
bool observe(SourceApi& api,WorldCpuSkyBinding& output,std::string& reason,bool shadows=false,bool contact=false) {
    return captureImpostorClass2AvatarBinding(api,8,19,23,29,shadows,contact,output,reason,true);
}
}

int main()
{
    using namespace source_class2_test;
    WorldCpuSkyBinding output;std::string reason;
    for(std::uint32_t roles:{4u,7u,15u,23u,63u})for(float ambiance:{0.f,1.f,1.1f,10.f}) {
        SourceApi api(roles);api.ambiance=ambiance;
        verify(observe(api,output,reason),"optimized avatar or surviving exact source roles accepted across stock ambiance range");
        verify(output.fields==roles && output.ambiance==ambiance,"only actual active source fields retained without clamping");
        verify(api.active==0x84c7 && !api.pixelReads,"source witness restores texture unit and imports no images");
        if(roles&WorldCpuSkyMatrix)
            verify(output.environmentTransform==std::array<float,9>{{1,4,7,2,5,8,3,6,9}},"actual source-eye matrix retained independently of main-eye matrix");
        else verify(output.cube==0 && output.brdf==0 && output.lightFunc==0,"optimized-out owner bindings are never invented");
    }
    std::vector<std::function<void(SourceApi&)>> invalid{
        [](auto& a){a.program=9;},[](auto& a){a.linked=0;},[](auto& a){a.block=true;},
        [](auto& a){a.fields.push_back({"sceneMap",0x8b5e});},[](auto& a){a.fields.push_back({"normalMap",0x8b5e});},
        [](auto& a){a.fields.push_back({"depthMap",0x8b5e});},[](auto& a){a.fields.push_back({"firedodoSceneDepth",0x8b5e});},
        [](auto& a){a.fields.push_back({"shadowMap0",0x8b62});},[](auto& a){a.fields.push_back({"reflectionProbes",0x900c});},
        [](auto& a){a.fields.push_back({"irradianceProbes",0x900c});},[](auto& a){a.fields.push_back({"refParams[0]",0x8b52,256});},
        [](auto& a){a.fields[0].type=0x1404;},[](auto& a){a.fields[0].name+="[0]";},
        [](auto& a){a.fields.erase(a.fields.begin());},[](auto& a){a.ambiance=-.01f;},
        [](auto& a){a.ambiance=10.01f;},[](auto& a){a.ambiance=std::numeric_limits<float>::quiet_NaN();},
        [](auto& a){a.mirror=1;},[](auto& a){a.planar=1;},[](auto& a){a.hero=1;},
        [](auto& a){a.fields.push_back({"rtx_contact_shadows",0x1406});},
        [](auto& a){a.fields.push_back({"rtx_contact_shadows[0]",0x1404,2});}
    };
    for(const auto& mutate:invalid) {
        SourceApi api;mutate(api);output.fields=999;
        verify(!observe(api,output,reason),"foreign image dependency, stale C3 or malformed source uniform rejects atomically");
        verify(output.fields==0 && !reason.empty() && api.active==0x84c7 && !api.pixelReads,"rejection leaves no partial source or state mutation");
    }
    for(bool contact:{false,true}) {
        SourceApi api;api.contact=contact?1:0;
        api.fields.push_back({"shadowMap0",0x8b62});api.fields.push_back({"depthMap",0x8b5e});
        api.fields.push_back({"rtx_contact_shadows",0x1404});
        verify(observe(api,output,reason,true,contact),"existing native shadow/contact proof may own source-only shadow dependencies");
        if(contact)verify(!observe(api,output,reason,true,false),"enabled source contact depth requires its exact invocation proof");
        api.contact=2;verify(!observe(api,output,reason,true,true),"invalid contact mode never grants source ownership");
    }
    for(std::uint32_t roles:{7u,15u,23u,63u}) {
        SourceApi api(roles);api.cube=20;
        verify(!observe(api,output,reason),"a surviving cube role must be the actual original CPU owner");
    }
    ImpostorSourceEnvironmentLifetime lifetime;ImpostorSourceEnvironmentPolicy original;
    original.probesEnabled=original.reflectionsEnabled=true;original.programs={{10,11,12,13,14,15}};
    for(std::size_t slot=0;slot<original.legacyMaterialPrograms.size();++slot)
        original.legacyMaterialPrograms[slot]=100u+static_cast<std::uint32_t>(slot);
    verify(!lifetime.observe(original) && lifetime.matches(original),"first stable source profile establishes a lifetime without revocation");
    for(unsigned i=0;i<20;++i)verify(!lifetime.observe(original),"unchanged frame/source program families never churn the registry");
    {
        auto unsettled=original;unsettled.reflectionsEnabled=false; // Requested C2, still linked/global C3.
        verify(!lifetime.matches(unsettled),"requested provider switch immediately blocks old publications before new shaders settle");
        verify(lifetime.observe(unsettled) && !lifetime.matches(original),"unsettled transition revokes old tickets without requiring new valid source admission");
        verify(!lifetime.observe(unsettled),"unchanged unsettled state revokes only once");
        auto settled=unsettled;settled.probesEnabled=false;settled.cpuSky=true;++settled.programs[0];
        verify(lifetime.observe(settled) && !lifetime.matches(unsettled),"settled class2 publication cannot inherit the pending or previous class3 lifetime");
        verify(!lifetime.observe(settled) && lifetime.matches(settled),"new valid class2 state reuses its stable lifetime");
    }
    std::vector<std::function<void(ImpostorSourceEnvironmentPolicy&)>> changes{
        [](auto& p){p.modern=true;},[](auto& p){p.cpuSky=true;p.probesEnabled=p.reflectionsEnabled=false;},
        [](auto& p){p.probeLevel=1;},[](auto& p){p.sunShadow=true;},[](auto& p){p.contactShadows=true;},
        [](auto& p){++p.programs[0];},[](auto& p){++p.programs[3];},[](auto& p){++p.shaderCacheVersion[15];}
    };
    for(std::size_t token=0;token<original.nativeDefaultPublication.size();++token)
        changes.push_back([token](auto& p){p.nativeDefaultPublication[token]=token+1;});
    for(const auto& change:changes) {
        auto changed=original;change(changed);ImpostorSourceEnvironmentLifetime stamp;stamp.observe(original);
        verify(!stamp.matches(changed) && stamp.observe(changed),"provider, atmosphere, compiled family or source-shadow switch revokes stale tickets");
        verify(stamp.matches(changed) && !stamp.observe(changed) && !stamp.matches(original),"new profile settles exactly once and rejects old lifetime");
        verify(stamp.observe(original),"switching back still revokes the intermediate publication");
    }
    for(std::size_t slot=0;slot<original.legacyMaterialPrograms.size();++slot) {
        ImpostorSourceEnvironmentLifetime stamp;stamp.observe(original);
        verify(stamp.matches(original) && !stamp.observe(original),
            "unchanged base and rigged material IDs retain source jobs and cache lifetime");
        auto relinked=original;++relinked.legacyMaterialPrograms[slot];
        verify(relinked!=original && !stamp.matches(relinked) && stamp.observe(relinked),
            "relinking any of the 32 actual legacy material programs revokes source jobs and cache");
        verify(stamp.matches(relinked) && !stamp.matches(original) && !stamp.observe(relinked),
            "a relinked material program establishes exactly one fresh source lifetime");
        auto unloaded=relinked;unloaded.legacyMaterialPrograms[slot]=0;
        verify(!stamp.matches(unloaded) && stamp.observe(unloaded),
            "unloading any base or rigged material program also revokes its source lifetime");
        verify(stamp.matches(unloaded) && !stamp.observe(unloaded),
            "an unchanged unloaded material slot does not repeatedly invalidate source work");
        verify(stamp.observe(original) && stamp.matches(original) && !stamp.matches(relinked),
            "restoring the old material program cannot reuse an intermediate source lifetime");
    }
    {
        auto native=original;native.nativeDefaultPublication={{1,2,3,4,5,6,7,8,9}};
        ImpostorSourceEnvironmentLifetime stamp;stamp.observe(native);
        verify(!stamp.observe(native) && stamp.matches(native),"completed native publication is stable across source camera changes");
        for(std::size_t token=0;token<native.nativeDefaultPublication.size();++token) {
            auto changed=native;++changed.nativeDefaultPublication[token];
            verify(!stamp.matches(changed),"any native owner, epoch, generation or resource switch rejects cached source");
        }
        verify(stamp.observe(original) && !stamp.matches(native),"native to CPU fallback revokes old native atlases");
        verify(stamp.observe(native) && !stamp.matches(original),"CPU to native publication revokes CPU atlases");
    }
    if(success)std::printf("PASS impostor class2 source binding %u checks devices=0 GLContexts=0 imageReadbacks=0\n",count);
    return success?0:1;
}
