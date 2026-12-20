// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Complete original stock water main + class2 reflection provider against the
// actual native world recorder. Only independently authored CPU assets enter
// either renderer; no GL scene/probe/depth pixels are inputs to native code.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_water_scene_inputs.h"
#include "../firedodo_native_water_exclusion.h"
#include "../firedodo_native_water_exclusion_scene.h"
#include "../firedodo_native_water_scene_recorder.h"

#pragma warning(push)
#pragma warning(disable:4716)
#define main class2WaterUnusedGlowMain
#include "firedodo_gl_glow_linked_test.cpp"
#undef main
#pragma warning(pop)
namespace reused_native {
#pragma warning(push)
#pragma warning(disable:4005 4716)
#define main class2WaterUnusedNativeMain
#include "firedodo_native_water_scene_inputs_test.cpp"
#undef main
#pragma warning(pop)
}

namespace class2_water_test
{
using namespace firedodo_native;
namespace old=reused_native;
namespace base=old::base;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=16,caseCount=9;
static unsigned checks=0;
static void check(bool value,const std::string& message)
{ ++checks; ::require(value,message); }
template<class T> static void arrayJson(std::ostream& out,const T& values)
{ out<<'['; bool first=true; for(const auto value:values) { if(!first) out<<','; first=false; out<<value; } out<<']'; }
static void bytes(const std::filesystem::path& file,const void* data,std::size_t count)
{ std::ofstream out(file,std::ios::binary); check(bool(out),"open original/raw artifact"); out.write(static_cast<const char*>(data),std::streamsize(count)); check(bool(out),"save complete original/raw artifact"); }
static void floats(const std::filesystem::path& file,const std::vector<float>& values)
{ bytes(file,values.data(),values.size()*sizeof(float)); }

struct Input {
    unsigned ordinal=0; std::unique_ptr<base::Fixture> fixture;
    std::vector<std::uint8_t> cubeBytes;
    std::array<SkyTextureSnapshot,2> normals;
};
static Input authored(unsigned ordinal)
{
    Input result; result.ordinal=ordinal; result.fixture=std::make_unique<base::Fixture>(); auto& f=*result.fixture;
    const float eye=ordinal==8?97.f:10.f; base::configure(f,.75f,eye);
    f.config.layout=CloudTargetLayout::ViewerHDR; f.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
    auto p=f.source.parameters(); p.productionLighting=true; p.lightDirection={{0,.8f,.6f}};
    p.eye={{0,0,eye+.9f}}; p.pbrFresnel=ordinal!=2; p.fresnelScale=0; p.fresnelOffset=.8f;
    p.waveDirection1={{.81f,.23f}}; p.waveDirection2={{-.17f,.73f}};
    p.phaseTime=ordinal==3?13.2f:0.f; p.blendFactor=ordinal==7?.65f:0.f;
    p.normalScale={{1,1,1}}; p.specular={{.43f,.31f,.19f}}; p.blurMultiplier=.34f;
    p.environmentTransform=ordinal==4?std::array<float,9>{{0,0,1,0,1,0,-1,0,0}}:
        std::array<float,9>{{1,0,0,0,1,0,0,0,1}};
    for(unsigned role=0;role<2;++role) {
        auto& image=result.normals[role]; image.resource=14001+role; image.revision=1;
        image.role=SkyTextureRole::Environment; image.format=SkyTextureFormat::LinearRGBA8;
        image.u=image.v=SkyTextureWrap::Repeat; image.filter=ordinal==6?SkyTextureFilter::Linear:SkyTextureFilter::Point; image.lastMip=0;
        SkyTextureMip mip; mip.width=mip.height=8; mip.bytes.resize(8u*8u*4u);
        for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) {
            const unsigned at=(y*8+x)*4;
            mip.bytes[at]=static_cast<std::uint8_t>((role?95:157)+(x*19+y*11)%64);
            mip.bytes[at+1]=static_cast<std::uint8_t>((role?139:69)+(x*7+y*23)%64);
            mip.bytes[at+2]=static_cast<std::uint8_t>(221+(x*3+y*5)%32); mip.bytes[at+3]=255;
        }
        image.mips.push_back(std::move(mip)); image.revision=skyTextureContentRevision(image);
    }
    const auto& original=f.source.draws()[0]; WaterDrawSource draw;
    draw.resource=original.resource; draw.revision=original.revision; draw.vertices=f.source.vertices().data();
    draw.vertexCount=f.source.vertices().size(); draw.indices=f.source.indices().data(); draw.indexCount=f.source.indices().size();
    WaterSnapshot source; check(source.capture(f.source.identity(),&draw,1,result.normals.data(),2,p)==WaterCheck::Ready,"capture actual coherent production water inputs"); f.source=std::move(source);
    TerrainLightingParameters lighting; lighting.lightDirection=p.lightDirection; lighting.lightNorm=p.lightDirection;
    lighting.sunlight={{.6f,.5f,.4f}}; lighting.ambient={{.13f,.19f,.25f}}; lighting.blueDensity={{.02f,.04f,.07f}};
    lighting.hazeDensity=.03f; lighting.densityMultiplier=.002f; lighting.maxY=250; lighting.classicMode=ordinal==1?1.f:0.f;
    lighting.skySunlightScale=.9f; lighting.skyAmbientScale=.8f; lighting.cloudShadow=.12f;
    WaterReflectionPolicy policy; policy.class2CpuSky=true; policy.radianceAvailable=true; policy.resolution=64;
    policy.configuredCapacity=1; policy.ambiance=.37f; WaterAtmosphereParameters atmosphere; atmosphere.distanceMultiplier=.3f;
    check(f.lighting.capture(703,1,lighting,policy,&p.environmentTransform,&atmosphere)==WaterLightingCheck::Ready,"capture exact original class2 water lighting without class3 probes");
    constexpr std::array<std::array<unsigned,3>,6> colors{{{{32,181,67}},{{183,37,91}},{{79,111,191}},{{187,141,29}},{{181,37,167}},{{33,157,173}}}};
    WaterProbeMip mip; mip.width=mip.height=64; result.cubeBytes.resize(6u*64u*64u*4u);
    for(unsigned face=0;face<6;++face) for(unsigned y=0;y<64;++y) for(unsigned x=0;x<64;++x) {
        const unsigned at=((face*64+y)*64+x)*4,palette=ordinal==5?(face+1)%6:face;
        result.cubeBytes[at]=static_cast<std::uint8_t>(colors[palette][0]+x/2);
        result.cubeBytes[at+1]=static_cast<std::uint8_t>(colors[palette][1]+y/2);
        result.cubeBytes[at+2]=static_cast<std::uint8_t>(colors[palette][2]+(((x/8)^(y/8))&1u)*9);
        result.cubeBytes[at+3]=255;
    }
    mip.rgba.reserve(result.cubeBytes.size()); for(auto value:result.cubeBytes) mip.rgba.push_back(float(value)/255.f);
    check(f.probe.capture(703,1,14003,1,{std::move(mip)})==WaterProbeCheck::Ready && validClass2CpuSky(f.probe,703),"own canonical six original CPU cube faces with exact byte division");
    f.local.clear(); f.volume.clear(); f.irradiance.clear(); return result;
}
static void cpu()
{
    for(unsigned at=0;at<caseCount;++at) {
        const auto input=authored(at); const auto& f=*input.fixture;
        check(f.source.ready() && f.view.valid(1) && f.lighting.ready() && f.lighting.policy().class2CpuSky,
            "all nine original class2 water cases have complete typed CPU inputs");
        check(!f.lighting.policy().enabled && !f.lighting.policy().irradianceAvailable &&
            f.lighting.policy().maxProbeLod==0 && !f.local.ready() && !f.volume.ready() && !f.irradiance.ready(),
            "actual class2 profile has no rendered or fake class3 environment inputs");
    }
    std::cout<<"PASS class2 water CPU "<<checks<<" checks devices=0 GLContexts=0"<<std::endl;
}

static const std::vector<std::string>& vertexFiles()
{ static const std::vector<std::string> value={"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsV.glsl","class1/deferred/textureUtilV.glsl","class1/environment/waterV.glsl"}; return value; }
static const std::vector<std::string>& fragmentFiles()
{ static const std::vector<std::string> value={"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl","class1/deferred/deferredUtil.glsl","class3/deferred/screenSpaceReflUtil.glsl","class1/deferred/shadowUtil.glsl","class2/deferred/reflectionProbeF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsF.glsl","class1/deferred/tonemapUtilF.glsl","class1/environment/waterFogF.glsl","class3/environment/waterF.glsl"}; return value; }
static GLuint stockProgram(Api& api)
{
    const auto program=api.glCreateProgram();
    for(bool pixel:{false,true}) for(const auto& file:pixel?fragmentFiles():vertexFiles()) {
        std::ifstream in("indra/newview/app_settings/shaders/"+file); check(bool(in),"load unchanged complete stock water shader");
        const std::string original((std::istreambuf_iterator<char>(in)),{});
        const std::string prefix=std::string("#version 420 core\n")+(pixel?"#define FRAGMENT_SHADER 1\n":"#define VERTEX_SHADER 1\n")+
            "#define MAX_JOINTS_PER_MESH_OBJECT 110\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 0\n#define TRANSPARENT_WATER 1\n#define WATER_MINIMAL 1\n"
            "#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n#define GBUFFER_FLAG_HAS_ATMOS 0.34\n#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n"
            "#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\nstruct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n";
        const auto source=prefix+original; const auto shader=api.glCreateShader(pixel?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER); const char* text=source.c_str();
        api.glShaderSource(shader,1,&text,nullptr); api.glCompileShader(shader); GLint compiled=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&compiled);
        if(!compiled) { char log[16384]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<file<<"\n"<<log; }
        check(compiled!=0,"compile unchanged actual stock water stage"); api.glAttachShader(program,shader); api.glDeleteShader(shader);
    }
    entry<PFNGLBINDFRAGDATALOCATIONPROC>("glBindFragDataLocation")(program,0,"frag_color");
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
    check(linked!=0,"link original water main with complete original atmosphere BRDF and class2 reflection providers"); return program;
}
using Tape=std::map<std::string,std::vector<float>>;
static std::vector<float> flip(std::vector<float> source,unsigned components)
{ std::vector<float> result(source.size()); for(unsigned y=0;y<side;++y) std::copy_n(source.begin()+std::size_t(y)*side*components,side*components,result.begin()+std::size_t(side-1-y)*side*components); return result; }
static GLuint texture2D(Api& api,unsigned unit,GLenum format,unsigned width,unsigned height,GLenum type,const void* data,bool linear,bool repeat=false)
{
    GLuint name=0; glGenTextures(1,&name); api.glActiveTexture(GL_TEXTURE0+unit); glBindTexture(GL_TEXTURE_2D,name); api.glBindSampler(unit,0);
    glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,format==GL_DEPTH_COMPONENT32F?GL_DEPTH_COMPONENT:format==GL_R8?GL_RED:GL_RGBA,type,data);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,repeat?GL_REPEAT:GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,repeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0); return name;
}
static base::Output stock(Api& api,GLuint program,const Input& input,Tape& tape)
{
    const auto& f=*input.fixture; const auto& p=f.source.parameters(); const auto& l=f.lighting.lighting(); const auto& pose=f.view.matrices[0];
    api.glUseProgram(program); const auto location=[&](const char* name){ return api.glGetUniformLocation(program,name); };
    const auto scalar=[&](const char* name,float value){ const auto at=location(name); if(at>=0)api.glUniform1f(at,value); };
    const auto integer=[&](const char* name,int value){ const auto at=location(name); if(at>=0)api.glUniform1i(at,value); };
    const auto vector3=[&](const char* name,const std::array<float,3>& value){ const auto at=location(name); if(at>=0)api.glUniform3fv(at,1,value.data()); };
    const auto matrix4=[&](const char* name,const std::array<float,16>& value){ const auto at=location(name); if(at>=0)api.glUniformMatrix4fv(at,1,GL_TRUE,value.data()); };
    const auto vector2=entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
    matrix4("modelview_matrix",pose.modelView); matrix4("modelview_projection_matrix",pose.glModelViewProjection); matrix4("inv_proj",f.shadow.inverseProjection());
    const std::array<float,9> normal{{pose.normalTransform[0],pose.normalTransform[1],pose.normalTransform[2],pose.normalTransform[4],pose.normalTransform[5],pose.normalTransform[6],pose.normalTransform[8],pose.normalTransform[9],pose.normalTransform[10]}};
    api.glUniformMatrix3fv(location("normal_matrix"),1,GL_TRUE,normal.data()); api.glUniformMatrix3fv(location("env_mat"),1,GL_TRUE,f.lighting.environmentTransform().data());
    vector2(location("waveDir1"),1,p.waveDirection1.data()); vector2(location("waveDir2"),1,p.waveDirection2.data());
    const std::array<float,2> extent{{float(side),float(side)}}; if(location("screen_res")>=0)vector2(location("screen_res"),1,extent.data());
    vector3("eyeVec",p.eye); vector3("lightDir",p.lightDirection); vector3("specular",p.specular); vector3("normScale",p.normalScale);
    vector3("lightnorm",l.lightNorm); vector3("sunlight_color",l.sunlight); vector3("moonlight_color",l.sunlight); vector3("ambient_color",l.ambient); vector3("blue_density",l.blueDensity);
    vector3("sun_dir",p.lightDirection); vector3("moon_dir",p.lightDirection);
    scalar("time",p.phaseTime); scalar("waterHeight",p.waterHeight); scalar("blend_factor",p.blendFactor); scalar("refScale",p.refScale);
    scalar("fresnelScale",p.fresnelScale); scalar("fresnelOffset",p.fresnelOffset); scalar("blurMultiplier",p.blurMultiplier);
    scalar("haze_density",l.hazeDensity); scalar("density_multiplier",l.densityMultiplier); scalar("max_y",l.maxY);
    scalar("distance_multiplier",f.lighting.productionAtmosphere().distanceMultiplier); scalar("cloud_shadow",l.cloudShadow);
    scalar("sky_sunlight_scale",l.skySunlightScale); scalar("sky_ambient_scale",l.skyAmbientScale); scalar("reflection_probe_ambiance",f.lighting.policy().ambiance);
    scalar("mirror_flag",0); integer("classic_mode",l.classicMode>.5f?1:0); integer("sun_up_factor",1); integer("use_pbr_water_fresnel",p.pbrFresnel?1:0);
    std::vector<GLuint> textures;
    for(unsigned role=0;role<2;++role) { const auto& image=input.normals[role]; textures.push_back(texture2D(api,role,GL_RGBA8,8,8,GL_UNSIGNED_BYTE,image.mips[0].bytes.data(),image.filter==SkyTextureFilter::Linear,true)); }
    const std::array<float,4> cpuBackground{{base::linear(.2f),base::linear(.3f),base::linear(.1f),0}};
    std::vector<float> background(side*side*4),depth(side*side,.97f); std::vector<std::uint8_t> mask(side*side,255);
    for(unsigned pixel=0;pixel<side*side;++pixel) std::copy(cpuBackground.begin(),cpuBackground.end(),background.begin()+pixel*4);
    textures.push_back(texture2D(api,2,GL_RGBA16F,side,side,GL_FLOAT,background.data(),false));
    textures.push_back(texture2D(api,3,GL_DEPTH_COMPONENT32F,side,side,GL_FLOAT,depth.data(),false));
    textures.push_back(texture2D(api,4,GL_R8,side,side,GL_UNSIGNED_BYTE,mask.data(),false));
    GLuint cube=0; glGenTextures(1,&cube); api.glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_CUBE_MAP,cube); api.glBindSampler(5,0);
    for(unsigned face=0;face<6;++face) glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,0,GL_RGBA8,64,64,0,GL_RGBA,GL_UNSIGNED_BYTE,input.cubeBytes.data()+face*64u*64u*4u);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    for(auto wrap:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})glTexParameteri(GL_TEXTURE_CUBE_MAP,wrap,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAX_LEVEL,0);
    for(const auto& field:std::array<std::pair<const char*,int>,6>{{{"bumpMap",0},{"bumpMap2",1},{"screenTex",2},{"depthMap",3},{"exclusionTex",4},{"environmentMap",5}}})integer(field.first,field.second);
    GLuint color=0,z=0,fbo=0,vao=0,vertex=0,index=0;
    api.glCreateTextures(GL_TEXTURE_2D,1,&color); api.glTextureStorage2D(color,1,GL_RGBA16F,side,side);
    api.glCreateTextures(GL_TEXTURE_2D,1,&z); api.glTextureStorage2D(z,1,GL_DEPTH_COMPONENT32F,side,side);
    api.glCreateFramebuffers(1,&fbo); api.glNamedFramebufferTexture(fbo,GL_COLOR_ATTACHMENT0,color,0); api.glNamedFramebufferTexture(fbo,GL_DEPTH_ATTACHMENT,z,0);
    api.glNamedFramebufferDrawBuffer(fbo,GL_COLOR_ATTACHMENT0); api.glNamedFramebufferReadBuffer(fbo,GL_COLOR_ATTACHMENT0);
    check(api.glCheckNamedFramebufferStatus(fbo,GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"original stock HDR/D32 raster target complete");
    const float clear[4]={}; const float one=1; api.glClearNamedFramebufferfv(fbo,GL_COLOR,0,clear); api.glClearNamedFramebufferfv(fbo,GL_DEPTH,0,&one);
    api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,side,side); api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE);
    glDepthRange(0,1); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_FRAMEBUFFER_SRGB); glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&vertex); api.glGenBuffers(1,&index);
    api.glBindBuffer(GL_ARRAY_BUFFER,vertex); api.glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(f.source.vertices().size()*sizeof(WaterVertex)),f.source.vertices().data(),GL_STATIC_DRAW);
    const GLint position=api.glGetAttribLocation(program,"position"); check(position>=0,"original water position stream active");
    api.glEnableVertexAttribArray(GLuint(position)); api.glVertexAttribPointer(GLuint(position),3,GL_FLOAT,GL_FALSE,GLsizei(sizeof(WaterVertex)),reinterpret_cast<void*>(offsetof(WaterVertex,position)));
    api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,index); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(f.source.indices().size()*sizeof(std::uint32_t)),f.source.indices().data(),GL_STATIC_DRAW);
    const std::map<std::string,unsigned> fields={{"modelview_matrix",16},{"modelview_projection_matrix",16},{"normal_matrix",9},{"inv_proj",16},{"env_mat",9},
        {"waveDir1",2},{"waveDir2",2},{"eyeVec",3},{"lightDir",3},{"specular",3},{"normScale",3},{"time",1},{"blend_factor",1},{"fresnelScale",1},{"fresnelOffset",1},{"refScale",1},{"blurMultiplier",1},
        {"classic_mode",1},{"sun_up_factor",1},{"use_pbr_water_fresnel",1},{"sunlight_color",3},{"lightnorm",3},{"blue_density",3},{"haze_density",1},{"density_multiplier",1},{"distance_multiplier",1},{"max_y",1},{"sky_sunlight_scale",1},
        {"reflection_probe_ambiance",1},{"bumpMap",1},{"bumpMap2",1},{"screenTex",1},{"depthMap",1},{"exclusionTex",1},{"environmentMap",1}};
    for(const auto& field:fields) { const auto at=location(field.first.c_str()); auto& values=tape[field.first]; if(at>=0){values.resize(field.second); api.glGetUniformfv(program,at,values.data());} }
    const auto indexedInteger=entry<PFNGLGETINTEGERI_VPROC>("glGetIntegeri_v");
    for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]); auto& values=tape[role?"normalSampler1":"normalSampler0"]; for(auto field:{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_BASE_LEVEL,GL_TEXTURE_MAX_LEVEL}) { GLint integerValue=0; glGetTexParameteriv(GL_TEXTURE_2D,field,&integerValue); values.push_back(float(integerValue)); } GLint sampler=0; indexedInteger(GL_SAMPLER_BINDING,role,&sampler); values.push_back(float(sampler)); }
    api.glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_CUBE_MAP,cube); for(auto field:{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R,GL_TEXTURE_BASE_LEVEL,GL_TEXTURE_MAX_LEVEL}){ GLint value=0; glGetTexParameteriv(GL_TEXTURE_CUBE_MAP,field,&value); tape["cubeSampler"].push_back(float(value)); }
    GLint cubeSampler=0; indexedInteger(GL_SAMPLER_BINDING,5,&cubeSampler); tape["cubeSampler"].push_back(float(cubeSampler)); tape["cubeSeamless"]={glIsEnabled(GL_TEXTURE_CUBE_MAP_SEAMLESS)?1.f:0.f};
    glDrawElements(GL_TRIANGLES,GLsizei(f.source.indices().size()),GL_UNSIGNED_INT,nullptr); glFinish();
    base::Output output; output.color[0].resize(side*side*4); output.depth.resize(side*side);
    glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,output.color[0].data()); glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,output.depth.data());
    output.color[0]=flip(std::move(output.color[0]),4); output.depth=flip(std::move(output.depth),1);
    check(glGetError()==GL_NO_ERROR && debugErrors==0,"complete original water draw and actual linked state observation clean");
    api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glBindVertexArray(0); api.glDeleteBuffers(1,&vertex); api.glDeleteBuffers(1,&index); api.glDeleteVertexArrays(1,&vao);
    api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&color); glDeleteTextures(1,&z); glDeleteTextures(1,&cube); glDeleteTextures(GLsizei(textures.size()),textures.data()); return output;
}
struct NativeResult { base::Output before,water,after; };
static NativeResult native(ID3D12Device* device,ID3D12CommandQueue* queue,const Input& input)
{
    const auto& f=*input.fixture; CloudCommandContext commands; check(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native scene caller list begins");
    auto shadows=old::neutralShadows(device,commands.list()); std::shared_ptr<WaterExclusionRenderer> exclusion=old::exclusionRenderer(device,true);
    NativeWaterSceneInputs inputs; check(SUCCEEDED(inputs.capture(device,703,1,{side,side},exclusion->texture(),old::sampling())),"own native clear-white mask generation without scene pixel copies");
    auto water=std::make_unique<NativeWaterSceneRecorder>(); const auto shadow=old::parameterOnly(f.shadow); std::string diagnostic; HRESULT hr;
    { base::BaselineScope scope(true); hr=water->create(device,f.config,f.source,f.view,inputs,&diagnostic,&f.lighting,&f.probe,nullptr,nullptr,false,nullptr,&shadow,false,shadows.get(),exclusion,false); }
    if(FAILED(hr))std::cerr<<"class2 water native create "<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    check(SUCCEEDED(hr)&&water->ready()&&water->sceneUploadCount()==0&&water->shadowDepthUploadCount()==0&&water->nativeDirectionalShadows(),"actual class2 world recorder owns zero imported scene or shadow depth uploads");
    base::Target target; target.create(device); target.clear(commands.list());
    base::Card card(14500,.97f,{{{.2f,.3f,.1f,1}}},true); AlphaBlendSceneRecorder opaque; base::createCard(device,card,opaque);
    check(SUCCEEDED(opaque.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"original CPU fullbright underlay is rasterized by native geometry");
    old::SceneReadback before,after,readWater; before.record(device,commands.list(),target.color.Get(),target.depth.Get());
    { base::BaselineScope scope(false); check(SUCCEEDED(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"class2 water consumes same-list native checkpoint"); }
    after.record(device,commands.list(),target.color.Get(),target.depth.Get());
    readWater.record(device,commands.list(),water->outputColor(),water->outputDepth(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    check(water->recorded()&&exclusion->recorded(),"actual water and native mask producers ran exactly once");
    check(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"single native scene submission retires all producer and readback owners");
    NativeResult result{before.copy(),readWater.copy(),after.copy()};
    check(result.before.color[0]==result.after.color[0]&&result.before.depth==result.after.depth,"water restores and preserves its native source generation exactly"); return result;
}
static float bound(float expected)
{ return old::halfBound(expected)+base::arithmeticBound(3.f,20); }
static void compare(const base::Output& a,const base::Output& b)
{
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const unsigned pixel=y*side+x;const bool covered=x>=2&&x<14&&y>=2&&y<14;
        base::close(a.depth[pixel],b.depth[pixel],"actual original GL/native raster D32 parity",2e-7f);
        base::close(a.depth[pixel],covered?.75f:1.f,"independent original water triangle footprint",2e-7f);
        for(unsigned channel=0;channel<3;++channel){const unsigned at=pixel*4+channel;
            if(!std::isfinite(a.color[0][at])||std::abs(a.color[0][at]-b.color[0][at])>bound(b.color[0][at])){
                std::cerr<<"water mismatch pixel="<<pixel<<" channel="<<channel<<" native="<<a.color[0][at]<<" GL="<<b.color[0][at]<<" bound="<<bound(b.color[0][at])<<std::endl;check(false,"fixed original half-endpoint/float-arithmetic RGB bound");}}
        base::close(a.color[0][pixel*4+3],covered?1.f:0.f,"native explicit raster coverage alpha",0);
        base::close(b.color[0][pixel*4+3],0,"original nonnegative punctual min(spec,0) glow alpha",0);
    }
}
static unsigned changed(const base::Output& before,const base::Output& after)
{ unsigned count=0;for(unsigned p=0;p<side*side;++p){bool difference=false;for(unsigned c=0;c<3;++c){const auto at=p*4+c;difference|=std::abs(before.color[0][at]-after.color[0][at])>bound(before.color[0][at])+bound(after.color[0][at]);}count+=difference;}return count; }
static void metadata(const std::filesystem::path& file,const Input& input,const Tape* tape=nullptr)
{
    std::ofstream out(file); check(bool(out),"open exact authored/linked state artifact");out<<std::setprecision(9)<<'{'; bool first=true;
    const auto field=[&](const std::string& name,const auto& value){if(!first)out<<',';first=false;out<<'"'<<name<<"\":";arrayJson(out,value);};
    if(tape)for(const auto& value:*tape)field(value.first,value.second);
    else {const auto& f=*input.fixture;const auto& p=f.source.parameters();const auto& l=f.lighting.lighting();const auto& pose=f.view.matrices[0];
        field("modelView",pose.modelView);field("GLMVP",pose.glModelViewProjection);field("inverseProjection",f.shadow.inverseProjection());field("environmentTransform",f.lighting.environmentTransform());field("normalTransform",pose.normalTransform);
        field("eye",p.eye);field("waveDirection1",p.waveDirection1);field("waveDirection2",p.waveDirection2);field("lightDirection",p.lightDirection);field("specular",p.specular);field("normalScale",p.normalScale);
        field("sunlight",l.sunlight);field("lightNorm",l.lightNorm);field("blueDensity",l.blueDensity);
        const std::array<float,12> scalars{{p.phaseTime,p.blendFactor,p.fresnelScale,p.fresnelOffset,p.blurMultiplier,p.refScale,l.classicMode,l.hazeDensity,l.densityMultiplier,l.maxY,l.skySunlightScale,f.lighting.productionAtmosphere().distanceMultiplier}};field("scalars",scalars);
        const std::array<float,4> flags{{p.pbrFresnel?1.f:0.f,input.normals[0].filter==SkyTextureFilter::Linear?1.f:0.f,f.lighting.policy().ambiance,float(input.ordinal)}};field("flags",flags);
    }out<<'}';check(bool(out),"save complete exact input/state metadata");
}
static void run(const std::filesystem::path& directory)
{
    Context context; Api api; const auto program=stockProgram(api);
    Com<ID3D12Debug> debug; check(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"native debug layer available");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;check(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n){DXGI_ADAPTER_DESC1 desc{};check(SUCCEEDED(adapter->GetDesc1(&desc)),"hardware adapter metadata");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))break;adapter.Reset();}
    check(device!=nullptr,"actual hardware D3D12 adapter without WARP fallback");Com<ID3D12InfoQueue> messages;check(SUCCEEDED(device.As(&messages)),"native debug queue");base::debugMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC queueDesc{};Com<ID3D12CommandQueue> queue;check(SUCCEEDED(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue))),"actual native direct queue");
    std::filesystem::create_directories(directory);std::array<base::Output,caseCount> nativeCases,glCases;std::vector<std::string> artifacts;
    for(unsigned at=0;at<caseCount;++at){auto input=authored(at);Tape tape;glCases[at]=stock(api,program,input,tape);auto result=native(device.Get(),queue.Get(),input);nativeCases[at]=result.water;
        const std::string prefix="case"+std::to_string(at)+"-";const auto path=[&](const char* suffix){const auto name=prefix+suffix;artifacts.push_back(name);return directory/name;};
        floats(path("native-color.f32"),result.water.color[0]);floats(path("native-depth.f32"),result.water.depth);floats(path("GL-color.f32"),glCases[at].color[0]);floats(path("GL-depth.f32"),glCases[at].depth);
        floats(path("native-before-color.f32"),result.before.color[0]);floats(path("native-before-depth.f32"),result.before.depth);floats(path("native-after-color.f32"),result.after.color[0]);floats(path("native-after-depth.f32"),result.after.depth);
        bytes(path("original-cube.rgba8"),input.cubeBytes.data(),input.cubeBytes.size());floats(path("owned-cube.f32"),input.fixture->probe.mips()[0].rgba);
        for(unsigned role=0;role<2;++role){const auto& image=input.normals[role].mips[0].bytes;bytes(path(role?"normal1.rgba8":"normal0.rgba8"),image.data(),image.size());}
        metadata(path("authored.json"),input);metadata(path("linked.json"),input,&tape);compare(result.water,glCases[at]);std::cout<<"PASS class2 water case="<<at<<" RGB+D32 original-stock/native alphaContracts=explicit zeroSceneUploads=1"<<std::endl;
    }
    constexpr std::array<unsigned,5> controls{{2,3,4,5,6}};std::array<std::array<unsigned,2>,5> differences{};
    for(unsigned n=0;n<controls.size();++n){differences[n]={{changed(nativeCases[0],nativeCases[controls[n]]),changed(glCases[0],glCases[controls[n]])}};check(differences[n][0]>0&&differences[n][1]>0,"Fresnel/phase/orientation/palette/sampler controls decisively change BOTH APIs beyond the fixed comparison bound");}
    old::checkDebug(messages.Get());api.glUseProgram(0);api.glDeleteProgram(program);check(glGetError()==GL_NO_ERROR&&debugErrors==0,"stock GL retirement clean");
    std::ofstream out(directory/"report.json");out<<std::setprecision(9)<<"{\"schema\":\"firedodo-native-class2-water-v1\",\"status\":\"pass\",\"cases\":9,\"width\":16,\"height\":16,\"positiveControls\":5,\"sceneUploads\":0,\"shadowDepthUploads\":0,\"actualNativeSceneRecorder\":true,\"completeOriginalStockWater\":true,\"originalCPUInputsOnly\":true,\"noGLSceneImports\":true,\"class2Provider\":true,\"explicitDistinctAlphaContracts\":true,\"pixelExclusions\":0,\"boundsRelaxed\":false,\"depthBound\":0.0000002,\"RGBBound\":\"four-half-endpoint-ULPs-plus-gamma20-at3\",\"liveVisual\":\"unmeasured\",\"performance\":\"unmeasured\",\"controlChangedPixels\":[";
    for(unsigned n=0;n<controls.size();++n){if(n)out<<',';out<<"{\"case\":"<<controls[n]<<",\"native\":"<<differences[n][0]<<",\"GL\":"<<differences[n][1]<<'}';}out<<"],\"artifacts\":[";for(std::size_t n=0;n<artifacts.size();++n){if(n)out<<',';out<<'"'<<artifacts[n]<<'"';}out<<"]}";check(bool(out),"save complete water report after all immutable bounds pass");
    std::cout<<"PASS class2 water GPU cases=9 controls=5 artifacts="<<artifacts.size()<<" actualStock=1 actualNativeScene=1 GLSceneImports=0 sceneUploads=0 shadowDepthUploads=0"<<std::endl;
}
}
int main(int argc,char** argv)
{
    bool cpu=false;std::filesystem::path directory="build-native-class2-water";
    for(int n=1;n<argc;++n){const std::string arg=argv[n];if(arg=="--cpu-only")cpu=true;else if(arg=="--output"&&n+1<argc)directory=argv[++n];else{std::cerr<<"unknown argument "<<arg<<std::endl;return 2;}}
    class2_water_test::cpu();if(!cpu)class2_water_test::run(directory);return 0;
}
