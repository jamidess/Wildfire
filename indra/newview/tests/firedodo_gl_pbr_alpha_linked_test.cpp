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
#include "../firedodo_gl_pbr_alpha_capture.h"
#include "../firedodo_gl_alpha_blend_capture.h"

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
    LOAD(PFNGLUNIFORM2FVPROC,glUniform2fv)
    LOAD(PFNGLGETTEXTUREPARAMETERIVPROC,glGetTextureParameteriv)
    LOAD(PFNGLUNIFORM3FVPROC,glUniform3fv)
    LOAD(PFNGLUNIFORM4FVPROC,glUniform4fv)
    LOAD(PFNGLUNIFORMMATRIX3FVPROC,glUniformMatrix3fv)
    LOAD(PFNGLUNIFORMMATRIX4FVPROC,glUniformMatrix4fv)
    LOAD(PFNGLACTIVETEXTUREPROC,glActiveTexture)
    LOAD(PFNGLBLENDFUNCSEPARATEPROC,glBlendFuncSeparate)
#undef LOAD
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
    decltype(&::glGetError) glGetError=&::glGetError;
    void attach(GLuint program,GLenum type,const std::string& file,const std::string& permutation)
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
            permutation;
        const std::string source=prefix+stock;
        const GLuint shader=glCreateShader(type); const char* text=source.c_str();
        glShaderSource(shader,1,&text,nullptr); glCompileShader(shader);
        GLint status=0; glGetShaderiv(shader,GL_COMPILE_STATUS,&status);
        if(!status) { char log[8192]={}; glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<file<<"\n"<<log; }
        require(status!=0,"compile stock "+file); glAttachShader(program,shader); glDeleteShader(shader);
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
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoPbrAlphaLinkedTest";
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
        UnregisterClassW(L"FiredodoPbrAlphaLinkedTest",GetModuleHandleW(nullptr));
    }
};
static GLuint create(Api& api,bool skinned,bool alphaMask,bool shadows,bool probes)
{
    const GLuint program=api.glCreateProgram();
    std::string permutation="#define DIFFUSE_ALPHA_MODE 1\n#define HAS_NORMAL_MAP 1\n#define HAS_SPECULAR_MAP 1\n#define HAS_EMISSIVE_MAP 1\n#define USE_VERTEX_COLOR 1\n";
    if(skinned) permutation+="#define HAS_SKIN 1\n";
    if(alphaMask) permutation+="#define HAS_ALPHA_MASK 1\n";
    if(shadows) permutation+="#define HAS_SUN_SHADOW 1\n#define SUN_SHADOW 1\n";
    for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl",
        "class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl",
        "class1/windlight/atmosphericsV.glsl","class1/deferred/textureUtilV.glsl",
        "class1/objects/nonindexedTextureV.glsl"}) api.attach(program,GL_VERTEX_SHADER,file,permutation);
    if(skinned) api.attach(program,GL_VERTEX_SHADER,"class1/avatar/objectSkinV.glsl",permutation);
    api.attach(program,GL_VERTEX_SHADER,"class1/deferred/pbralphaV.glsl",permutation);
    for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl",
        "class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl",
        "class1/deferred/deferredUtil.glsl","class1/deferred/screenSpaceReflUtil.glsl",
        "class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
        "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl"})
        api.attach(program,GL_FRAGMENT_SHADER,file,permutation);
    if(shadows) api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/shadowUtil.glsl",permutation);
    api.attach(program,GL_FRAGMENT_SHADER,probes?"class3/deferred/reflectionProbeF.glsl":"class2/deferred/reflectionProbeF.glsl",permutation);
    api.attach(program,GL_FRAGMENT_SHADER,"class2/deferred/pbralphaF.glsl",permutation);
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
    require(linked!=0,"link unchanged stock pbralphaV/pbralphaF/provider variants"); return program;
}

int main()
{
    using namespace firedodo_native;
    Context context; Api api;
    GLuint textures[4]={}; glGenTextures(4,textures);
    constexpr int units[]={3,11,1,8};
    const std::array<std::array<int,4>,4> swizzles{{{{6405,6404,6403,6406}},{{6403,6404,6405,6406}},
        {{6403,6404,6405,1}},{{1,6404,0,6406}}}};
    for(unsigned role=0;role<4;++role)
    {
        api.glActiveTexture(GL_TEXTURE0+units[role]); glBindTexture(GL_TEXTURE_2D,textures[role]);
        const unsigned char pixel[]={255,128,64,200};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzles[role].data());
    }
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glEnable(GL_BLEND);
    api.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
    glCullFace(GL_BACK); glFrontFace(GL_CCW);
    glPolygonMode(GL_FRONT_AND_BACK,GL_FILL); glDisable(GL_STENCIL_TEST); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    const float identity4[]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const float identity3[]={1,0,0,0,1,0,0,0,1};
    const float emissive[]={.17f,.23f,.31f},water[]={0,0,1,4};
    const std::array<const char*,4> transformNames{{"texture_base_color_transform","texture_normal_transform",
        "texture_metallic_roughness_transform","texture_emissive_transform"}};
    const std::array<const char*,4> samplerNames{{"diffuseMap","bumpMap","specularMap","emissiveMap"}};
    AlphaBlendAtmosphereParameters passAtmosphere; std::uint32_t activeFields=0;
    unsigned programs=0;
    for(bool probes:{false,true}) for(bool shadows:{false,true}) for(bool skinned:{false,true})
        for(bool alphaMask:{false,true}) for(bool doubleSided:{false,true})
    {
        const GLuint program=create(api,skinned,alphaMask,shadows,probes); api.glUseProgram(program);
        if(doubleSided) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE);
        const auto loc=[&](const char* name){return api.glGetUniformLocation(program,name);};
        for(const char* name:{"modelview_projection_matrix","modelview_matrix","projection_matrix","texture_matrix0"})
            api.glUniformMatrix4fv(loc(name),1,GL_FALSE,identity4);
        api.glUniformMatrix3fv(loc("normal_matrix"),1,GL_FALSE,identity3);
        api.glUniform1f(loc("metallicFactor"),.37f); api.glUniform1f(loc("roughnessFactor"),.61f);
        api.glUniform3fv(loc("emissiveColor"),1,emissive); api.glUniform4fv(loc("waterPlane"),1,water);
        api.glUniform1f(loc("waterSign"),-1); api.glUniform1f(loc("minimum_alpha"),.27f);
        require((loc("minimum_alpha")>=0)==alphaMask,"actual linked optional cutoff follows HAS_ALPHA_MASK");
        require((loc("matrixPalette[0]")>=0)==skinned,"actual linked PBR skin palette availability");
        require(loc("baseColorFactor")==-1 && loc("normalScale")==-1,"stock factors are in vertex stream; no invented uniforms");
        std::array<std::array<float,8>,4> transforms{};
        for(unsigned role=0;role<4;++role)
        {
            require(loc(samplerNames[role])>=0,"all four PBR samplers remain active");
            api.glUniform1i(loc(samplerNames[role]),units[role]);
            transforms[role]={{1.f+role*.1f,-.5f,.13f+role*.09f,.21f,.2f+role*.07f,-.3f,.32f,.43f}};
            for(unsigned element=0;element<2;++element)
                api.glUniform4fv(loc((std::string(transformNames[role])+"["+std::to_string(element)+"]").c_str()),
                    1,transforms[role].data()+element*4);
        }
        PbrAlphaLights expected;
        for(unsigned i=1;i<8;++i)
        {
            expected.position[i]={float(i),float(i)+.1f,float(i)+.2f,1};
            expected.direction[i]={float(i)*.1f,.2f,.3f,0};
            expected.attenuation[i]={float(i)+.3f,.8f,1,0};
            expected.diffuse[i]={.1f,float(i)*.03f,.4f,0};
            expected.deferredAttenuation[i]={float(i)+.5f,.73f};
            const auto field=[&](const char* name){return loc((std::string(name)+"["+std::to_string(i)+"]").c_str());};
            for(const char* name:{"light_position","light_direction","light_attenuation","light_diffuse","light_deferred_attenuation"})
                require(field(name)>=0,"all seven actual linked PBR local-light fields active");
            api.glUniform4fv(field("light_position"),1,expected.position[i].data());
            api.glUniform3fv(field("light_direction"),1,expected.direction[i].data());
            api.glUniform4fv(field("light_attenuation"),1,expected.attenuation[i].data());
            api.glUniform3fv(field("light_diffuse"),1,expected.diffuse[i].data());
            api.glUniform2fv(field("light_deferred_attenuation"),1,expected.deferredAttenuation[i].data());
        }
        api.glUniform1f(loc("sky_hdr_scale"),2); api.glUniform1f(loc("distance_multiplier"),1);
        api.glUniform1f(loc("haze_horizon"),.3f); api.glUniform1f(loc("sun_moon_glow_factor"),.5f);
        api.glUniform1f(loc("waterFogDensity"),.01f); api.glUniform1f(loc("waterFogKS"),.7f);
        const float blue[]={.1f,.2f,.3f},glow[]={.2f,.3f,-.7f},waterColor[]={.1f,.2f,.3f,.4f};
        api.glUniform3fv(loc("blue_horizon"),1,blue); api.glUniform3fv(loc("glow"),1,glow);
        api.glUniform4fv(loc("waterFogColor"),1,waterColor);
        api.glActiveTexture(GL_TEXTURE7);
        PbrAlphaMaterial material; AlphaBlendDrawState state; GrassDrawMatrices matrices;
        std::array<float,16> animation{}; std::array<std::uint32_t,4> capturedTextures{},samplers{};
        std::string diagnostic;
        const bool captured=capturePbrAlphaBlendDrawState(api,program,skinned,alphaMask,material,state,matrices,
            animation,capturedTextures,samplers,diagnostic);
        require(captured,"actual linked PBR draw capture skinned="+std::to_string(skinned)+" alphaMask="+
            std::to_string(alphaMask)+" shadows="+std::to_string(shadows)+" diagnostic="+diagnostic);
        for(unsigned role=0;role<4;++role)
        {
            require(capturedTextures[role]==textures[role] && samplers[role]==0 &&
                material.textureTransforms[role]==transforms[role],"actual shuffled texture bindings and both KHR elements owned");
            for(unsigned channel=0;channel<4;++channel)
                require(material.textureSwizzles[role][channel]==static_cast<std::uint32_t>(swizzles[role][channel]),
                    "actual role-specific GL texture swizzles owned");
        }
        require(material.emissiveColor==std::array<float,3>{emissive[0],emissive[1],emissive[2]} &&
            material.metallicFactor==.37f && material.roughnessFactor==.61f && material.normalScale==1 &&
            material.alphaMask==alphaMask && material.minimumAlpha==(alphaMask?.27f:-1.f) &&
            material.doubleSided==doubleSided && state.waterSign==-1 && state.depthWrite,
            "actual linked PBR material, optional cutoff and effective double-sided state");
        PbrAlphaLights lights;
        require(capturePbrAlphaBlendLights(api,program,lights,diagnostic) && lights.position==expected.position &&
            lights.direction==expected.direction && lights.attenuation==expected.attenuation && lights.diffuse==expected.diffuse &&
            lights.deferredAttenuation==expected.deferredAttenuation,"actual linked PBR vec3/vec4/deferred vec2 light packet");
        const bool fog=captureAlphaBlendAtmosphere(api,program,passAtmosphere,activeFields,diagnostic);
        require(fog,"actual linked PBR atmosphere capture: "+diagnostic);
        GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        require(active==GL_TEXTURE7 && glGetError()==GL_NO_ERROR && debugErrors==0,"PBR linked capture clean/restored core state");
        api.glUseProgram(0); api.glDeleteProgram(program); ++programs;
    }
    require(activeFields!=0 && passAtmosphere.skyHdrScale==2 && passAtmosphere.distanceMultiplier==1 &&
        passAtmosphere.waterFogColor==std::array<float,4>{{.1f,.2f,.3f,.4f}},
        "active PBR atmosphere fields merge identically across all program permutations");
    glDeleteTextures(4,textures); require(glGetError()==GL_NO_ERROR && debugErrors==0,"clean GL retirement");
    std::cout<<"[PASS] "<<programs<<" unchanged stock pbralphaV/pbralphaF/provider programs: actual core linked static/rigged transforms, four KHR/sampler/swizzle roles, optional cutoff, effective cull, seven lights with deferred vec2, atmosphere merge, debug errors="<<debugErrors<<std::endl;
}

