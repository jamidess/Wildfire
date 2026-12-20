// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the established hidden WGL context and GL entry-point loader only.
// The fixture's old main is compiled but never executed by this regression.
#pragma warning(push)
#pragma warning(disable:4716) // Only the renamed fixture main has implicit main return.
#define main firedodo_gl_water_lighting_unused_glow_fixture_main
#include "firedodo_gl_glow_linked_test.cpp"
#undef main
#pragma warning(pop)
#include "../firedodo_gl_water_lighting_capture.h"

namespace
{
using namespace firedodo_native;
void attachWaterStock(Api& api,GLuint program,GLenum type,const char* file,
    unsigned level,bool transparent)
{
    std::ifstream stream(std::string("indra/newview/app_settings/shaders/")+file);
    require(stream.good(),std::string("load unchanged water stock ")+file);
    const std::string stock((std::istreambuf_iterator<char>(stream)),{});
    const std::string prefix="#version 420 core\n"+
        std::string(type==GL_VERTEX_SHADER?"#define VERTEX_SHADER 1\n":"#define FRAGMENT_SHADER 1\n")+
        "#define MAX_JOINTS_PER_MESH_OBJECT 110\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL "+
        std::to_string(level)+"\n#define SUN_SHADOW 1\n#define HAS_SUN_SHADOW 1\n"+
        (transparent?"#define TRANSPARENT_WATER 1\n":"")+
        "#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n#define GBUFFER_FLAG_HAS_ATMOS 0.34\n"
        "#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n"
        "#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\n"
        "struct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n";
    const std::string source=prefix+stock;
    const auto shader=api.glCreateShader(type); const char* text=source.c_str();
    api.glShaderSource(shader,1,&text,nullptr); api.glCompileShader(shader);
    GLint compiled=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&compiled);
    if(!compiled)
    {
        char log[16384]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log);
        std::cerr<<file<<" level="<<level<<" transparent="<<transparent<<"\n"<<log;
    }
    require(compiled!=0,std::string("compile unchanged water/provider ")+file);
    api.glAttachShader(program,shader); api.glDeleteShader(shader);
}
GLuint waterStockProgram(Api& api,unsigned level,bool transparent)
{
    const auto program=api.glCreateProgram();
    // These are the actual providers attached by LLShaderMgr's atmospheric
    // and water features. In particular there is no replacement atmosphere,
    // reflection implementation, BRDF or simplified water main in this test.
    for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl",
        "class1/windlight/atmosphericsHelpersV.glsl","class1/environment/srgbF.glsl",
        "class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsV.glsl",
        "class1/deferred/textureUtilV.glsl","class1/environment/waterV.glsl"})
        attachWaterStock(api,program,GL_VERTEX_SHADER,file,level,transparent);
    for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl",
        "class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl",
        "class1/deferred/deferredUtil.glsl","class3/deferred/screenSpaceReflUtil.glsl",
        "class1/deferred/shadowUtil.glsl","class3/deferred/reflectionProbeF.glsl",
        "class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
        "class1/windlight/atmosphericsF.glsl","class1/deferred/tonemapUtilF.glsl",
        "class1/environment/waterFogF.glsl","class3/environment/waterF.glsl"})
        attachWaterStock(api,program,GL_FRAGMENT_SHADER,file,level,transparent);
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked)
    {
        char log[16384]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log);
        std::cerr<<"Water level="<<level<<" transparent="<<transparent<<"\n"<<log;
    }
    require(linked!=0,"link actual unchanged water main and complete stock providers");
    return program;
}
void linkedChecks(Api& api,GLuint program,unsigned level,bool transparent)
{
    api.glUseProgram(program);
    const auto location=[&](const char* name)
    {
        const auto field=api.glGetUniformLocation(program,name);
        require(glGetError()==GL_NO_ERROR,std::string("clean actual stock uniform location ")+name);
        return field;
    };
    const std::array<GLint,3> optionalFields{{location("ambient_color"),
        location("cloud_shadow"),location("sky_ambient_scale")}};
    std::uint32_t expectedOptimized=0;
    unsigned absentCount=0;
    for(unsigned field=0;field<optionalFields.size();++field)
        if(optionalFields[field]<0) { expectedOptimized|=1u<<field; ++absentCount; }
    // Level zero has a constant default-probe list. At higher levels the
    // original provider uses dynamic influence/neighbor loops and mutable
    // probe state, and the linked optimizer can retain ambient computation
    // whose result the water main does not consume. Live retained uniforms
    // still have actual values; never assume absence from the GLSL declaration.
    if(level==0) require(expectedOptimized==7,"actual linked level0 optimizes exactly all three unused ambient fields");
    for(const char* name:{"sun_up_factor","classic_mode","sunlight_color","moonlight_color",
        "blue_density","lightnorm","haze_density","density_multiplier","distance_multiplier",
        "max_y","sky_sunlight_scale"})
        require(location(name)>=0,std::string("actual linked water retains consumed color field ")+name);
    const std::array<float,3> sun{{.8f,.6f,.4f}},moon{{.11f,.23f,.37f}},
        blue{{.01f,.02f,.03f}},norm{{.3f,.4f,.5f}},ambient{{.17f,.29f,.41f}};
    api.glUniform3fv(location("sunlight_color"),1,sun.data());
    api.glUniform3fv(location("moonlight_color"),1,moon.data());
    api.glUniform3fv(location("blue_density"),1,blue.data());
    api.glUniform3fv(location("lightnorm"),1,norm.data());
    api.glUniform1f(location("haze_density"),.08f);
    api.glUniform1f(location("density_multiplier"),.001f);
    api.glUniform1f(location("distance_multiplier"),1.25f);
    api.glUniform1f(location("max_y"),800.f);
    api.glUniform1f(location("sky_sunlight_scale"),1.6f);
    if(optionalFields[0]>=0) api.glUniform3fv(optionalFields[0],1,ambient.data());
    if(optionalFields[1]>=0) api.glUniform1f(optionalFields[1],.35f);
    if(optionalFields[2]>=0) api.glUniform1f(optionalFields[2],1.8f);
    api.glActiveTexture(GL_TEXTURE7);
    for(int sunUp=0;sunUp<2;++sunUp) for(int classic=0;classic<2;++classic)
    {
        api.glUniform1i(location("sun_up_factor"),sunUp);
        api.glUniform1i(location("classic_mode"),classic);
        require(glGetError()==GL_NO_ERROR,"stock lighting value setup clean");
        TerrainLightingParameters lighting;
        lighting.lightDirection={{.6f,.8f,0}}; lighting.preExposure=7;
        lighting.ssaoEffectValue=.17f;
        lighting.ambient={{7,7,7}}; lighting.cloudShadow=.9f; lighting.skyAmbientScale=3.5f;
        WaterAtmosphereParameters atmosphere; atmosphere.distanceMultiplier=32;
        std::string diagnostic="stale"; std::uint32_t optimized=999;
        unsigned boundaries=0;
        require(captureProductionWaterLighting(api,program,lighting,atmosphere,diagnostic,&optimized,
            [&](const char*,const char*) { ++boundaries; return glGetError()==GL_NO_ERROR; }),
            "actual linked production water helper succeeds: "+diagnostic);
        require(diagnostic.empty() && optimized==expectedOptimized && boundaries==27-absentCount,
            "actual linked absent fields precisely recorded and every live retained field read");
        require(lighting.sunlight==(sunUp?sun:moon) && lighting.blueDensity==blue &&
            lighting.lightNorm==norm && lighting.hazeDensity==.08f &&
            lighting.densityMultiplier==.001f && atmosphere.distanceMultiplier==1.25f &&
            lighting.maxY==800.f && lighting.skySunlightScale==1.6f &&
            lighting.classicMode==static_cast<float>(classic) && lighting.preExposure==1,
            "actual linked sun/moon/classic and every consumed parameter owned exactly");
        require(lighting.ambient==(optionalFields[0]<0?std::array<float,3>{}:ambient) &&
            lighting.cloudShadow==(optionalFields[1]<0?0.f:.35f) &&
            lighting.skyAmbientScale==(optionalFields[2]<0?1.f:1.8f) &&
            lighting.lightDirection==std::array<float,3>{{.6f,.8f,0}} && lighting.ssaoEffectValue==.17f,
            "live optional uniforms copied exactly; only proven-unused absent fields neutralized; metadata retained");
        GLint active=0,current=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active); glGetIntegerv(GL_CURRENT_PROGRAM,&current);
        require(active==GL_TEXTURE7 && current==static_cast<GLint>(program) &&
            glGetError()==GL_NO_ERROR && debugErrors==0,"capture preserves GL bindings and error evidence");
    }
    std::cout<<"[PASS] Actual linked class3 water level="<<level<<" transparent="<<transparent<<
        " optimizedMask="<<expectedOptimized<<" requiredInputs=11 optionalLive="<<3-absentCount<<
        " captures=4 no replacement providers or shader source edits\n";
}
}
int main()
{
    Context context; Api api;
    unsigned programs=0;
    for(unsigned level=0;level<4;++level) for(bool transparent:{false,true})
    {
        const auto program=waterStockProgram(api,level,transparent);
        linkedChecks(api,program,level,transparent); api.glUseProgram(0); api.glDeleteProgram(program); ++programs;
    }
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"actual stock water linked context retirement clean");
    std::cout<<"[PASS] Production water GL linked programs="<<programs<<
        " captures=32 REFMAP_LEVEL=0..3 transparent/opaque sun/moon modern/classic; original water/atmosphere/BRDF/reflection providers, optimized ambient inventory and strict actual capture; no image parity claim\n";
    return 0;
}
