// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <array>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#include "../firedodo_gl_particle_alpha_capture.h"

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

static void require(bool ok,const std::string& message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
template<class T> static T entry(const char* name)
{
    const auto value=wglGetProcAddress(name);
    require(value && value!=reinterpret_cast<PROC>(1) && value!=reinterpret_cast<PROC>(2) &&
        value!=reinterpret_cast<PROC>(3) && value!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(value);
}
struct Api
{
#define LOAD(type,name) type name=entry<type>(#name);
    LOAD(PFNGLCREATESHADERPROC,glCreateShader)
    LOAD(PFNGLSHADERSOURCEPROC,glShaderSource)
    LOAD(PFNGLCOMPILESHADERPROC,glCompileShader)
    LOAD(PFNGLGETSHADERIVPROC,glGetShaderiv)
    LOAD(PFNGLGETSHADERINFOLOGPROC,glGetShaderInfoLog)
    LOAD(PFNGLCREATEPROGRAMPROC,glCreateProgram)
    LOAD(PFNGLATTACHSHADERPROC,glAttachShader)
    LOAD(PFNGLDELETESHADERPROC,glDeleteShader)
    LOAD(PFNGLLINKPROGRAMPROC,glLinkProgram)
    LOAD(PFNGLGETPROGRAMIVPROC,glGetProgramiv)
    LOAD(PFNGLGETPROGRAMINFOLOGPROC,glGetProgramInfoLog)
    LOAD(PFNGLDELETEPROGRAMPROC,glDeleteProgram)
    LOAD(PFNGLUSEPROGRAMPROC,glUseProgram)
    LOAD(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation)
    LOAD(PFNGLGETUNIFORMFVPROC,glGetUniformfv)
    LOAD(PFNGLGETUNIFORMIVPROC,glGetUniformiv)
    LOAD(PFNGLUNIFORM1IPROC,glUniform1i)
    LOAD(PFNGLUNIFORM1FPROC,glUniform1f)
    LOAD(PFNGLUNIFORM3FVPROC,glUniform3fv)
    LOAD(PFNGLUNIFORM4FVPROC,glUniform4fv)
    LOAD(PFNGLUNIFORMMATRIX3FVPROC,glUniformMatrix3fv)
    LOAD(PFNGLUNIFORMMATRIX4FVPROC,glUniformMatrix4fv)
    LOAD(PFNGLACTIVETEXTUREPROC,glActiveTexture)
    LOAD(PFNGLBLENDFUNCSEPARATEPROC,glBlendFuncSeparate)
    LOAD(PFNGLGENSAMPLERSPROC,glGenSamplers)
    LOAD(PFNGLBINDSAMPLERPROC,glBindSampler)
    LOAD(PFNGLDELETESAMPLERSPROC,glDeleteSamplers)
#undef LOAD
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
    decltype(&::glGetError) glGetError=&::glGetError;
    void attach(GLuint program,GLenum type,const std::string& file,const std::string& permutation,
        const std::string& lookup="")
    {
        std::ifstream sourceFile("indra/newview/app_settings/shaders/"+file);
        require(sourceFile.good(),"load stock "+file);
        const std::string stock((std::istreambuf_iterator<char>(sourceFile)),{});
        const std::string prefix="#version 420 core\n"+
            std::string(type==GL_VERTEX_SHADER?"#define VERTEX_SHADER 1\n":"#define FRAGMENT_SHADER 1\n")+
            "#define MAX_JOINTS_PER_MESH_OBJECT 110\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 3\n"
            "#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n#define GBUFFER_FLAG_HAS_ATMOS 0.34\n"
            "#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n"
            "#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\n"
            "struct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n"+
            permutation+lookup;
        const std::string source=prefix+stock;
        const GLuint shader=glCreateShader(type); const char* text=source.c_str();
        glShaderSource(shader,1,&text,nullptr); glCompileShader(shader);
        GLint status=0; glGetShaderiv(shader,GL_COMPILE_STATUS,&status);
        if(!status) { char log[8192]={}; glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<file<<"\n"<<log; }
        require(status!=0,"compile unchanged stock "+file); glAttachShader(program,shader); glDeleteShader(shader);
    }
};
static unsigned debugErrors=0;
static void APIENTRY debug(GLenum,GLenum type,GLuint,GLenum,GLsizei,const GLchar* message,const void*)
{
    if(type==GL_DEBUG_TYPE_ERROR) { ++debugErrors; std::cerr<<"GL DEBUG: "<<message<<std::endl; }
}
struct Context
{
    HWND window=nullptr; HDC dc=nullptr; HGLRC core=nullptr;
    Context()
    {
        WNDCLASSW wc={}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoParticleAlphaLinkedTest";
        require(RegisterClassW(&wc)!=0,"register hidden GL window");
        window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);
        require(window!=nullptr,"hidden GL window"); dc=GetDC(window);
        PIXELFORMATDESCRIPTOR pf={}; pf.nSize=sizeof(pf); pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32;
        const int format=ChoosePixelFormat(dc,&pf); require(format && SetPixelFormat(dc,format,&pf),"GL pixel format");
        const HGLRC bootstrap=wglCreateContext(dc);
        require(bootstrap && wglMakeCurrent(dc,bootstrap),"bootstrap GL");
        const int attribs[]={WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
            WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
            WGL_CONTEXT_FLAGS_ARB,WGL_CONTEXT_DEBUG_BIT_ARB,0};
        core=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB")(dc,nullptr,attribs);
        require(core && wglMakeCurrent(dc,core),"actual GL 4.6 core context"); wglDeleteContext(bootstrap);
        GLint profile=0; glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
        require((profile&GL_CONTEXT_CORE_PROFILE_BIT)!=0,"verify actual core profile");
        entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(debug,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        std::cout<<"GL renderer: "<<glGetString(GL_RENDERER)<<"; version: "<<glGetString(GL_VERSION)<<std::endl;
    }
    ~Context()
    {
        wglMakeCurrent(nullptr,nullptr); wglDeleteContext(core); ReleaseDC(window,dc); DestroyWindow(window);
        UnregisterClassW(L"FiredodoParticleAlphaLinkedTest",GetModuleHandleW(nullptr));
    }
};
static GLuint create(Api& api,bool fullbright,bool indexed,bool shadows,bool probes)
{
    const GLuint program=api.glCreateProgram();
    std::string permutation="#define USE_VERTEX_COLOR 1\n#define HAS_ALPHA_MASK 1\n";
    if(fullbright) permutation+="#define IS_ALPHA 1\n";
    if(indexed) permutation+="#define USE_INDEXED_TEX 1\n";
    else permutation+="#define USE_DIFFUSE_TEX 1\n";
    if(shadows) permutation+="#define HAS_SUN_SHADOW 1\n#define SUN_SHADOW 1\n";
    for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl",
        "class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl",
        "class1/windlight/atmosphericsV.glsl"}) api.attach(program,GL_VERTEX_SHADER,file,permutation);
    api.attach(program,GL_VERTEX_SHADER,indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl",permutation);
    api.attach(program,GL_VERTEX_SHADER,fullbright?"class1/deferred/fullbrightV.glsl":"class1/deferred/alphaV.glsl",permutation);
    for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl",
        "class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl",
        "class1/deferred/deferredUtil.glsl","class1/deferred/screenSpaceReflUtil.glsl",
        "class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
        "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl"})
        api.attach(program,GL_FRAGMENT_SHADER,file,permutation);
    if(shadows) api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/shadowUtil.glsl",permutation);
    if(!fullbright) api.attach(program,GL_FRAGMENT_SHADER,probes?"class3/deferred/reflectionProbeF.glsl":"class2/deferred/reflectionProbeF.glsl",permutation);
    // LLShaderMgr injects the indexed diffuseLookup into only the main fragment
    // object. Keep the providers unchanged and exercise dynamic palette access.
    const std::string lookup=indexed?
        "#define HAS_DIFFUSE_LOOKUP 1\nflat in int vary_texture_index;\n"
        "uniform sampler2D tex0;\nuniform sampler2D tex1;\n"
        "vec4 diffuseLookup(vec2 uv){switch(vary_texture_index){case 0:return texture(tex0,uv);case 1:return texture(tex1,uv);default:return vec4(1,0,1,1);}}\n":"";
    api.attach(program,GL_FRAGMENT_SHADER,fullbright?"class1/deferred/fullbrightF.glsl":"class2/deferred/alphaF.glsl",permutation,lookup);
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
    require(linked!=0,"link unchanged stock particle alpha/fullbright and providers"); return program;
}

int main()
{
    using namespace firedodo_native;
    Context context; Api api;
    GLuint textureNames[2]={},samplerNames[2]={}; glGenTextures(2,textureNames); api.glGenSamplers(2,samplerNames);
    constexpr int units[]={3,11};
    for(unsigned role=0;role<2;++role)
    {
        api.glActiveTexture(GL_TEXTURE0+units[role]); glBindTexture(GL_TEXTURE_2D,textureNames[role]);
        const unsigned char pixel[]={255,128,64,200};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        api.glBindSampler(units[role],samplerNames[role]);
    }
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_BLEND); glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW); glPolygonMode(GL_FRONT_AND_BACK,GL_FILL); glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    const float identity4[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float normal[]={1,0,0,0,.8f,.6f,0,-.6f,.8f};
    const float animationSource[]={.5f,0,0,0,0,.75f,0,0,0,0,1,0,.125f,-.25f,0,1};
    const float water[]={0,0,1,4};
    AlphaBlendAtmosphereParameters passAtmosphere; std::uint32_t activeFields=0;
    unsigned programs=0,captures=0;
    for(bool fullbright:{false,true}) for(bool indexed:{false,true})
        for(bool shadows:{false,true}) for(bool probes:{false,true})
    {
        if(fullbright && (shadows || probes)) continue; // Its stock program has neither feature.
        const GLuint program=create(api,fullbright,indexed,shadows,probes); api.glUseProgram(program);
        const auto loc=[&](const char* name){return api.glGetUniformLocation(program,name);};
        api.glUniformMatrix4fv(loc("modelview_projection_matrix"),1,GL_FALSE,identity4);
        api.glUniformMatrix4fv(loc("modelview_matrix"),1,GL_FALSE,identity4);
        api.glUniformMatrix4fv(loc("texture_matrix0"),1,GL_FALSE,animationSource);
        api.glUniformMatrix3fv(loc("normal_matrix"),1,GL_FALSE,normal);
        require((loc("normal_matrix")>=0)==!fullbright && (loc("is_particle")>=0)==!fullbright &&
            (loc("use_lit_particles")>=0)==!fullbright,
            "stock SIMPLE particle flags/normal active; stock fullbright optimizes all three away");
        if(indexed)
        {
            require(loc("diffuseMap")==-1 && loc("tex0")>=0 && loc("tex1")>=0,"actual indexed sampler optimization");
            api.glUniform1i(loc("tex0"),units[0]); api.glUniform1i(loc("tex1"),units[1]);
        }
        else
        {
            require(loc("diffuseMap")>=0 && loc("tex0")==-1,"actual nonindexed sampler optimization");
            api.glUniform1i(loc("diffuseMap"),units[1]);
        }
        AlphaBlendLights expected;
        for(unsigned i=1;i<8;++i)
        {
            const auto field=[&](const char* name){return loc((std::string(name)+"["+std::to_string(i)+"]").c_str());};
            for(const char* name:{"light_position","light_direction","light_attenuation","light_diffuse"})
                require((field(name)>=0)==!fullbright,"actual stock SIMPLE seven-light activity and fullbright optimization");
            if(fullbright) continue;
            expected.position[i]={float(i),float(i)+.1f,float(i)+.2f,1};
            expected.direction[i]={.1f,float(i)*.02f,-.3f,0};
            expected.attenuation[i]={float(i)+.3f,.8f,1,0};
            expected.diffuse[i]={.2f,float(i)*.03f,.4f,0};
            api.glUniform4fv(field("light_position"),1,expected.position[i].data());
            api.glUniform3fv(field("light_direction"),1,expected.direction[i].data());
            api.glUniform4fv(field("light_attenuation"),1,expected.attenuation[i].data());
            api.glUniform3fv(field("light_diffuse"),1,expected.diffuse[i].data());
        }
        require(loc("light_deferred_attenuation[1]")==-1,"SIMPLE alpha has no invented PBR attenuation uniform");
        api.glUniform4fv(loc("waterPlane"),1,water);
        api.glUniform1f(loc("sky_hdr_scale"),2); api.glUniform1f(loc("distance_multiplier"),1);
        api.glUniform1f(loc("haze_horizon"),.3f); api.glUniform1f(loc("sun_moon_glow_factor"),.5f);
        api.glUniform1f(loc("waterFogDensity"),.01f); api.glUniform1f(loc("waterFogKS"),.7f);
        const float blue[]={.1f,.2f,.3f},glow[]={.2f,.3f,-.7f},waterColor[]={.1f,.2f,.3f,.4f};
        api.glUniform3fv(loc("blue_horizon"),1,blue); api.glUniform3fv(loc("glow"),1,glow);
        api.glUniform4fv(loc("waterFogColor"),1,waterColor);
        for(bool lit:{false,true}) for(bool custom:{false,true})
        {
            api.glUniform1i(loc("is_particle"),-3); api.glUniform1i(loc("use_lit_particles"),lit?-5:0);
            api.glUniform1f(loc("minimum_alpha"),custom?0.f:.004f);
            api.glUniform1f(loc("waterSign"),custom?1.f:-1.f); glDepthMask(custom?GL_TRUE:GL_FALSE);
            api.glBlendFuncSeparate(custom?GL_ONE:GL_SRC_ALPHA,custom?GL_ONE:GL_ONE_MINUS_SRC_ALPHA,
                GL_ZERO,custom?GL_ONE:GL_ONE_MINUS_SRC_ALPHA);
            api.glActiveTexture(GL_TEXTURE7);
            AlphaBlendDrawState state; GrassDrawMatrices matrices; std::array<float,16> animation{};
            std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
            const bool captured=captureParticleAlphaBlendDrawState(api,program,fullbright,state,matrices,
                animation,indexed?2:1,textures,samplers,diagnostic);
            require(captured,"actual linked particle capture fullbright="+std::to_string(fullbright)+" indexed="+
                std::to_string(indexed)+" shadows="+std::to_string(shadows)+" diagnostic="+diagnostic);
            require(state.particle && state.fullbright==fullbright && state.useLitParticles==(lit&&!fullbright) &&
                state.hasLocalLights==!fullbright && state.localLights.position==expected.position &&
                state.localLights.direction==expected.direction && state.localLights.attenuation==expected.attenuation &&
                state.localLights.diffuse==expected.diffuse && state.cullMode==AlphaBlendCullMode::None,
                "actual particle/fullbright flags and per-draw owned seven-light packet");
            require(state.minimumAlpha==(custom?0.f:.004f) && state.depthWrite==custom &&
                state.waterSign==(custom?1.f:-1.f) && state.blendSource==static_cast<std::uint32_t>(custom?GL_ONE:GL_SRC_ALPHA) &&
                state.blendDestination==static_cast<std::uint32_t>(custom?GL_ONE:GL_ONE_MINUS_SRC_ALPHA) && state.alphaBlendSource==GL_ZERO &&
                state.alphaBlendDestination==static_cast<std::uint32_t>(custom?GL_ONE:GL_ONE_MINUS_SRC_ALPHA),
                "effective particle custom blend, cutoff-zero, separate alpha and pre/post-water depth state");
            require(animation==treeMatrixFromOpenGL(std::array<float,16>{{.5f,0,0,0,0,.75f,0,0,0,0,1,0,.125f,-.25f,0,1}}),
                "actual linked particle animated UV matrix captured before teardown");
            require(textures==(indexed?std::vector<std::uint32_t>{textureNames[0],textureNames[1]}:
                std::vector<std::uint32_t>{textureNames[1]}) && samplers==(indexed?
                std::vector<std::uint32_t>{samplerNames[0],samplerNames[1]}:std::vector<std::uint32_t>{samplerNames[1]}),
                "actual core shuffled indexed/nonindexed texture and sampler object bindings");
            const bool fog=captureAlphaBlendAtmosphere(api,program,passAtmosphere,activeFields,diagnostic);
            require(fog,"actual linked particle atmosphere capture: "+diagnostic);
            GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
            require(active==GL_TEXTURE7 && glGetError()==GL_NO_ERROR && debugErrors==0,
                "particle linked capture clean/restored core state"); ++captures;
        }
        api.glUseProgram(0); api.glDeleteProgram(program); ++programs;
    }
    require(activeFields!=0 && passAtmosphere.skyHdrScale==2 && passAtmosphere.distanceMultiplier==1 &&
        passAtmosphere.waterFogColor==std::array<float,4>{{.1f,.2f,.3f,.4f}},
        "active SIMPLE/fullbright atmospheric fields merge across actual stock variants");
    glDeleteTextures(2,textureNames); api.glDeleteSamplers(2,samplerNames);
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"clean particle GL retirement");
    std::cout<<"[PASS] "<<programs<<" unchanged stock alphaV/alphaF/fullbrightV/fullbrightF/provider programs, "<<captures
        <<" actual core linked particle captures: optimized flag/normal/light activity, indexed/nonindexed shuffled samplers, animated UVs, lit/unlit local packets, custom blend/cutoff, pre/post-water depth, atmosphere merge, debug errors="<<debugErrors<<std::endl;
}
