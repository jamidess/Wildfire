// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"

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
    LOAD(PFNGLGETTEXTUREPARAMETERIVPROC,glGetTextureParameteriv)
    LOAD(PFNGLGETATTRIBLOCATIONPROC,glGetAttribLocation)
    LOAD(PFNGLGENVERTEXARRAYSPROC,glGenVertexArrays)
    LOAD(PFNGLBINDVERTEXARRAYPROC,glBindVertexArray)
    LOAD(PFNGLDELETEVERTEXARRAYSPROC,glDeleteVertexArrays)
    LOAD(PFNGLGENBUFFERSPROC,glGenBuffers)
    LOAD(PFNGLBINDBUFFERPROC,glBindBuffer)
    LOAD(PFNGLBUFFERDATAPROC,glBufferData)
    LOAD(PFNGLDELETEBUFFERSPROC,glDeleteBuffers)
    LOAD(PFNGLVERTEXATTRIBPOINTERPROC,glVertexAttribPointer)
    LOAD(PFNGLENABLEVERTEXATTRIBARRAYPROC,glEnableVertexAttribArray)
    LOAD(PFNGLVERTEXATTRIB4FPROC,glVertexAttrib4f)
    LOAD(PFNGLVERTEXATTRIB2FPROC,glVertexAttrib2f)
    LOAD(PFNGLVERTEXATTRIBI1IPROC,glVertexAttribI1i)
    LOAD(PFNGLUNIFORMMATRIX3X4FVPROC,glUniformMatrix3x4fv)
    LOAD(PFNGLCREATETEXTURESPROC,glCreateTextures)
    LOAD(PFNGLTEXTURESTORAGE2DPROC,glTextureStorage2D)
    LOAD(PFNGLCREATEFRAMEBUFFERSPROC,glCreateFramebuffers)
    LOAD(PFNGLNAMEDFRAMEBUFFERTEXTUREPROC,glNamedFramebufferTexture)
    LOAD(PFNGLNAMEDFRAMEBUFFERDRAWBUFFERPROC,glNamedFramebufferDrawBuffer)
    LOAD(PFNGLNAMEDFRAMEBUFFERREADBUFFERPROC,glNamedFramebufferReadBuffer)
    LOAD(PFNGLCHECKNAMEDFRAMEBUFFERSTATUSPROC,glCheckNamedFramebufferStatus)
    LOAD(PFNGLCLEARNAMEDFRAMEBUFFERFVPROC,glClearNamedFramebufferfv)
    LOAD(PFNGLCREATEVERTEXARRAYSPROC,glCreateVertexArrays)
    LOAD(PFNGLGETTEXTUREIMAGEPROC,glGetTextureImage)
    LOAD(PFNGLGETQUERYIVPROC,glGetQueryiv)
    LOAD(PFNGLPOLYGONOFFSETCLAMPPROC,glPolygonOffsetClamp)
    LOAD(PFNGLGETFLOATI_VPROC,glGetFloati_v)
    LOAD(PFNGLGETDOUBLEI_VPROC,glGetDoublei_v)
    LOAD(PFNGLISENABLEDIPROC,glIsEnabledi)
    LOAD(PFNGLENABLEIPROC,glEnablei)
    LOAD(PFNGLDISABLEIPROC,glDisablei)
    LOAD(PFNGLVIEWPORTINDEXEDFPROC,glViewportIndexedf)
    LOAD(PFNGLDEPTHRANGEINDEXEDPROC,glDepthRangeIndexed)
    LOAD(PFNGLGENQUERIESPROC,glGenQueries)
    LOAD(PFNGLBEGINQUERYPROC,glBeginQuery)
    LOAD(PFNGLENDQUERYPROC,glEndQuery)
    LOAD(PFNGLDELETEQUERIESPROC,glDeleteQueries)
    LOAD(PFNGLCLIPCONTROLPROC,glClipControl)
    LOAD(PFNGLGENFRAMEBUFFERSPROC,glGenFramebuffers)
    LOAD(PFNGLBINDFRAMEBUFFERPROC,glBindFramebuffer)
    LOAD(PFNGLFRAMEBUFFERTEXTURE2DPROC,glFramebufferTexture2D)
    LOAD(PFNGLCHECKFRAMEBUFFERSTATUSPROC,glCheckFramebufferStatus)
    LOAD(PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC,glGetFramebufferAttachmentParameteriv)
    LOAD(PFNGLDELETEFRAMEBUFFERSPROC,glDeleteFramebuffers)
    LOAD(PFNGLACTIVETEXTUREPROC,glActiveTexture)
    LOAD(PFNGLBLENDFUNCSEPARATEPROC,glBlendFuncSeparate)
    LOAD(PFNGLGENSAMPLERSPROC,glGenSamplers)
    LOAD(PFNGLBINDSAMPLERPROC,glBindSampler)
    LOAD(PFNGLDELETESAMPLERSPROC,glDeleteSamplers)
#undef LOAD
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(&::glGetFloatv) glGetFloatv=&::glGetFloatv;
    decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
    decltype(&::glEnable) glEnable=&::glEnable;
    decltype(&::glDisable) glDisable=&::glDisable;
    decltype(&::glViewport) glViewport=&::glViewport;
    decltype(&::glDepthFunc) glDepthFunc=&::glDepthFunc;
    decltype(&::glDepthMask) glDepthMask=&::glDepthMask;
    decltype(&::glDepthRange) glDepthRange=&::glDepthRange;
    decltype(&::glPolygonMode) glPolygonMode=&::glPolygonMode;
    decltype(&::glPolygonOffset) glPolygonOffset=&::glPolygonOffset;
    decltype(&::glPixelStorei) glPixelStorei=&::glPixelStorei;
    decltype(&::glDrawArrays) glDrawArrays=&::glDrawArrays;
    decltype(&::glDeleteTextures) glDeleteTextures=&::glDeleteTextures;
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
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoGlowLinkedTest";
        require(RegisterClassW(&wc)!=0,"register hidden GL window");
        window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);
        require(window!=nullptr,"hidden GL window"); dc=GetDC(window);
        PIXELFORMATDESCRIPTOR pf={}; pf.nSize=sizeof(pf); pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32; pf.cDepthBits=24;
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
        UnregisterClassW(L"FiredodoGlowLinkedTest",GetModuleHandleW(nullptr));
    }
};
static GLuint glowProgram(Api& api,bool pbr,bool skinned,bool indexed)
{
    const auto program=api.glCreateProgram();
    std::string permutation=skinned?"#define HAS_SKIN 1\n":"";
    if(skinned) api.attach(program,GL_VERTEX_SHADER,"class1/avatar/objectSkinV.glsl",permutation);
    if(pbr)
    {
        api.attach(program,GL_VERTEX_SHADER,"class1/deferred/textureUtilV.glsl",permutation);
        api.attach(program,GL_VERTEX_SHADER,"class1/deferred/pbrglowV.glsl",permutation);
        api.attach(program,GL_FRAGMENT_SHADER,"class1/environment/srgbF.glsl",permutation);
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/pbrglowF.glsl",permutation);
    }
    else
    {
        for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl",
            "class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsV.glsl"}) api.attach(program,GL_VERTEX_SHADER,file,permutation);
        api.attach(program,GL_VERTEX_SHADER,indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl",permutation);
        api.attach(program,GL_VERTEX_SHADER,"class1/deferred/emissiveV.glsl",permutation);
        const std::string lookup=indexed?
            "flat in int vary_texture_index;\nuniform sampler2D tex0;\nuniform sampler2D tex1;\n"
            "vec4 diffuseLookup(vec2 uv){switch(vary_texture_index){case 0:return texture(tex0,uv);case 1:return texture(tex1,uv);default:return vec4(1,0,1,1);}}\n":
            "uniform sampler2D diffuseMap;\nvec4 diffuseLookup(vec2 uv){return texture(diffuseMap,uv);}\n";
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/emissiveF.glsl",permutation,lookup);
    }
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
    require(linked!=0,"link unchanged stock glow and providers"); return program;
}
static PFNGLGETTEXTUREIMAGEPROC originalTextureRead=nullptr;
static void APIENTRY zeroProbeRead(GLuint image,GLint level,GLenum format,GLenum type,GLsizei bytes,void* output)
{
    originalTextureRead(image,level,format,type,bytes,output);
    std::memset(output,0,static_cast<std::size_t>(bytes));
}
static float calibration(Api& api)
{
    GLuint fbos[2]={},vao=0,pbo=0,sentinel=0; api.glCreateFramebuffers(2,fbos);
    api.glCreateVertexArrays(1,&vao); api.glBindVertexArray(vao);
    api.glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbos[0]); api.glBindFramebuffer(GL_READ_FRAMEBUFFER,fbos[1]);
    api.glGenBuffers(1,&pbo); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo); api.glBufferData(GL_PIXEL_PACK_BUFFER,64,nullptr,GL_STATIC_READ);
    glGenTextures(1,&sentinel); api.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,sentinel);
    const auto program=glowProgram(api,false,false,true); api.glUseProgram(program);
    glViewport(3,5,11,13); glDepthFunc(GL_GREATER); glDepthMask(GL_FALSE); glDepthRange(.2,.8);
    glPolygonMode(GL_FRONT_AND_BACK,GL_LINE); api.glPolygonOffsetClamp(.375f,-7.f,.002f);
    glColorMask(GL_FALSE,GL_TRUE,GL_FALSE,GL_TRUE); glEnable(GL_BLEND);
    constexpr std::array<GLenum,19> caps{{GL_DEPTH_TEST,GL_CULL_FACE,GL_SCISSOR_TEST,GL_STENCIL_TEST,
        GL_RASTERIZER_DISCARD,GL_POLYGON_OFFSET_FILL,GL_SAMPLE_COVERAGE,GL_SAMPLE_ALPHA_TO_COVERAGE,
        GL_SAMPLE_ALPHA_TO_ONE,GL_SAMPLE_MASK,GL_DEPTH_CLAMP,GL_CLIP_DISTANCE0,GL_CLIP_DISTANCE1,GL_CLIP_DISTANCE2,
        GL_CLIP_DISTANCE3,GL_CLIP_DISTANCE4,GL_CLIP_DISTANCE5,GL_CLIP_DISTANCE6,GL_CLIP_DISTANCE7}};
    for(auto cap:caps) glEnable(cap);
    api.glViewportIndexedf(1,6.125f,7.5f,9.25f,12.875f); api.glDepthRangeIndexed(1,.3,.7); api.glDisablei(GL_SCISSOR_TEST,1);
    constexpr std::array<GLenum,8> packs{{GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
        GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST}};
    constexpr std::array<GLint,8> packValues{{8,23,3,5,37,2,1,1}};
    for(unsigned n=0;n<packs.size();++n) glPixelStorei(packs[n],packValues[n]);
    const auto snapshot=[&]()
    {
        std::vector<double> values;
        for(auto field:{GL_DRAW_FRAMEBUFFER_BINDING,GL_READ_FRAMEBUFFER_BINDING,GL_CURRENT_PROGRAM,GL_VERTEX_ARRAY_BINDING,
            GL_PIXEL_PACK_BUFFER_BINDING,GL_ACTIVE_TEXTURE,GL_TEXTURE_BINDING_2D,GL_DEPTH_FUNC,GL_CLIP_ORIGIN,GL_CLIP_DEPTH_MODE})
        { GLint value=0; glGetIntegerv(field,&value); values.push_back(value); }
        for(auto field:packs) { GLint value=0; glGetIntegerv(field,&value); values.push_back(value); }
        GLint polygon[2]={},viewport[4]={}; glGetIntegerv(GL_POLYGON_MODE,polygon); glGetIntegerv(GL_VIEWPORT,viewport);
        values.push_back(polygon[0]); for(auto value:viewport) values.push_back(value);
        for(auto field:{GL_POLYGON_OFFSET_FACTOR,GL_POLYGON_OFFSET_UNITS,GL_POLYGON_OFFSET_CLAMP})
        { GLfloat value=0; glGetFloatv(field,&value); values.push_back(value); }
        GLdouble range[2]={}; glGetDoublev(GL_DEPTH_RANGE,range); for(auto value:range) values.push_back(value);
        GLfloat viewport1[4]={}; GLdouble range1[2]={}; api.glGetFloati_v(GL_VIEWPORT,1,viewport1); api.glGetDoublei_v(GL_DEPTH_RANGE,1,range1);
        for(auto value:viewport1) values.push_back(value); for(auto value:range1) values.push_back(value);
        values.push_back(api.glIsEnabledi(GL_SCISSOR_TEST,1));
        GLboolean writes=0,mask[4]={}; glGetBooleanv(GL_DEPTH_WRITEMASK,&writes); glGetBooleanv(GL_COLOR_WRITEMASK,mask);
        values.push_back(writes); for(auto value:mask) values.push_back(value);
        for(auto cap:caps) values.push_back(glIsEnabled(cap)); values.push_back(glIsEnabled(GL_BLEND));
        require(glGetError()==GL_NO_ERROR,"depth calibration state snapshot clean"); return values;
    };
    const auto original=snapshot(); float measured=0; std::string diagnostic;
    require(firedodo_native::calibrateGlowDepthBiasUnit(api,measured,diagnostic),"actual GL D24 production calibration "+diagnostic);
    require(snapshot()==original&&std::isfinite(measured)&&measured>0,"production calibration owns temporary GL objects and restores all poisoned raw state/pack/PBO/bindings");
    float repeated=0;
    require(firedodo_native::calibrateGlowDepthBiasUnit(api,repeated,diagnostic)&&snapshot()==original&&repeated==measured,
        "same-context repeated measured calibration returns identical unit and no raw state drift");
    auto failed=api; failed.glGetFloatv=nullptr; repeated=-9;
    require(!firedodo_native::calibrateGlowDepthBiasUnit(failed,repeated,diagnostic)&&repeated==0&&snapshot()==original,
        "missing calibration entry point fails atomically before mutations");
    failed=api; originalTextureRead=api.glGetTextureImage; failed.glGetTextureImage=zeroProbeRead; repeated=-9;
    require(!firedodo_native::calibrateGlowDepthBiasUnit(failed,repeated,diagnostic)&&diagnostic=="depth-bias-probe-baseline"&&
        repeated==0&&snapshot()==original,"late invalid calibration readback restores raw state and refuses invented bias");
    GLuint query=0; api.glGenQueries(1,&query); api.glBeginQuery(GL_SAMPLES_PASSED,query); repeated=-9;
    require(!firedodo_native::calibrateGlowDepthBiasUnit(api,repeated,diagnostic)&&diagnostic=="active-depth-bias-probe-query-or-feedback"&&
        repeated==0&&snapshot()==original,"active occlusion query prevents calibration draws and preserves prior GL state");
    GLint current=0; api.glGetQueryiv(GL_SAMPLES_PASSED,GL_CURRENT_QUERY,&current);
    require(static_cast<GLuint>(current)==query,"failed calibration leaves caller query active");
    api.glEndQuery(GL_SAMPLES_PASSED); api.glDeleteQueries(1,&query);
    api.glClipControl(GL_UPPER_LEFT,GL_ZERO_TO_ONE); const auto zeroToOne=snapshot();
    require(firedodo_native::calibrateGlowDepthBiasUnit(api,repeated,diagnostic)&&snapshot()==zeroToOne&&std::abs(repeated-measured)<1e-9f,
        "actual zero-to-one clip control and upper-left origin calibration restores state and measures same driver depth unit");
    api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE);
    require(snapshot()==original,"calibration fixture restores original clip control");
    std::cout<<"[PASS] Production GL D24 unit="<<measured<<": owned calibration, same-context repeat, poisoned draw/read FBO/program/VAO/viewport/depth/raster/mask/clamp and eight pack/PBO state preservation, atomic early/late failures"<<std::endl;
    for(auto cap:caps) glDisable(cap); glDisable(GL_BLEND); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDepthFunc(GL_LEQUAL); glDepthMask(GL_FALSE); glDepthRange(0,1); glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
    api.glPolygonOffsetClamp(0,0,0); glViewport(0,0,32,32); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    for(unsigned n=0;n<packs.size();++n) glPixelStorei(packs[n],n==0?4:0);
    api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glBindVertexArray(0); api.glUseProgram(0);
    api.glDeleteFramebuffers(2,fbos); api.glDeleteVertexArrays(1,&vao); api.glDeleteBuffers(1,&pbo); glDeleteTextures(1,&sentinel);
    api.glDeleteProgram(program); return measured;
}

int main()
{
    using namespace firedodo_native;
    Context context; Api api;
    GLint clipDepthMode=0; glGetIntegerv(GL_CLIP_DEPTH_MODE,&clipDepthMode);
    require(clipDepthMode==GL_NEGATIVE_ONE_TO_ONE,"stock linked GL oracle uses verified negative-one-to-one clip depth");
    glDepthRange(0,1);
    const float measuredUnit=calibration(api);
    GLuint images[2]={},samplerObjects[2]={}; glGenTextures(2,images); api.glGenSamplers(2,samplerObjects);
    constexpr GLint units[]={3,11};
    for(unsigned role=0;role<2;++role)
    {
        api.glActiveTexture(GL_TEXTURE0+units[role]); glBindTexture(GL_TEXTURE_2D,images[role]);
        const unsigned char pixel[]={40,180,90,120};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        api.glBindSampler(units[role],samplerObjects[role]);
    }
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_BLEND);
    api.glBlendFuncSeparate(GL_ZERO,GL_ONE,GL_ONE,GL_ONE);
    glFrontFace(GL_CCW); glPolygonMode(GL_FRONT_AND_BACK,GL_FILL); glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    const std::array<float,16> animation{{.5f,0,0,0,0,.75f,0,0,0,0,1,0,.125f,-.25f,0,1}};
    const std::array<float,8> baseTransform{{.5f,.75f,.37f,0,.125f,-.25f,0,0}},emissiveTransform{{-.7f,1.2f,-.45f,0,.3f,.2f,0,0}};
    const std::array<float,3> color{{.7f,1.3f,.5f}};
    unsigned programs=0,captures=0;
    for(bool pbr:{false,true}) for(bool skinned:{false,true}) for(bool indexed:{false,true})
    {
        if(pbr&&indexed) continue;
        const auto program=glowProgram(api,pbr,skinned,indexed); api.glUseProgram(program);
        const auto loc=[&](const char* field){return api.glGetUniformLocation(program,field);};
        // The optimized stock programs do not contain these unrelated alpha
        // uniforms; requiring them makes a live capture fail before any draw.
        for(const char* name:{"waterPlane","waterSign","normal_matrix","minimum_alpha"})
            require((loc(name)>=0)==(pbr&&std::string(name)=="minimum_alpha"),"stock glow optimized inactive uniform contract");
        require((loc("modelview_matrix")>=0)==(!pbr||skinned) &&
            (loc("projection_matrix")>=0)==skinned && (loc("modelview_projection_matrix")>=0)==!skinned,
            "stock Simple atmosphere retains view; PBR static view optimized; rigged separate view/projection active");
        api.glUniformMatrix4fv(loc("modelview_projection_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(loc("projection_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(loc("modelview_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(loc("texture_matrix0"),1,GL_FALSE,animation.data());
        if(pbr)
        {
            const GLint baseSwizzle[]={GL_RED,GL_GREEN,GL_BLUE,GL_GREEN};
            const GLint emissiveSwizzle[]={GL_BLUE,GL_RED,GL_ONE,GL_ZERO};
            api.glActiveTexture(GL_TEXTURE0+units[0]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,baseSwizzle);
            api.glActiveTexture(GL_TEXTURE0+units[1]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,emissiveSwizzle);
            api.glUniform1i(loc("diffuseMap"),units[0]); api.glUniform1i(loc("emissiveMap"),units[1]);
            api.glUniform1f(loc("minimum_alpha"),skinned?-1.f:.417f); api.glUniform3fv(loc("emissiveColor"),1,color.data());
            api.glUniform4fv(loc("texture_base_color_transform[0]"),2,baseTransform.data());
            api.glUniform4fv(loc("texture_emissive_transform[0]"),2,emissiveTransform.data());
        }
        else if(indexed) { api.glUniform1i(loc("tex0"),units[0]); api.glUniform1i(loc("tex1"),units[1]); }
        else api.glUniform1i(loc("diffuseMap"),units[1]);
        for(bool cull:{false,true}) for(bool writesDepth:{false,true}) for(bool opaque:{false,true})
        {
            if(cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
            glColorMask(opaque?GL_FALSE:GL_TRUE,opaque?GL_FALSE:GL_TRUE,opaque?GL_FALSE:GL_TRUE,GL_TRUE);
            if(opaque&&pbr) glDisable(GL_BLEND); else glEnable(GL_BLEND);
            api.glBlendFuncSeparate(opaque?GL_ONE:GL_ZERO,GL_ONE,GL_ONE,GL_ONE);
            if(opaque&&!pbr) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-1,-1); }
            else glDisable(GL_POLYGON_OFFSET_FILL);
            glDepthMask(writesDepth?GL_TRUE:GL_FALSE); api.glActiveTexture(GL_TEXTURE7);
            GlowDrawState state; GrassDrawMatrices pose; std::array<float,16> actualAnimation{};
            std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
            const auto palette=pbr||indexed?2u:1u;
            const bool captured=captureGlowDrawState(api,program,pbr,state,pose,actualAnimation,
                palette,textures,samplers,diagnostic,skinned,measuredUnit);
            require(captured,"actual linked glow capture: pbr="+std::to_string(pbr)+" rigged="+std::to_string(skinned)+" "+diagnostic);
            require(state.pbr==pbr && state.raster.depthWrite==writesDepth && state.raster.depthTest &&
                state.raster.cullMode==(cull?AlphaBlendCullMode::Back:AlphaBlendCullMode::None) &&
                state.colorWriteMask==(opaque?8:15) && state.raster.blendEnabled==!(opaque&&pbr) &&
                state.polygonOffsetFill==(opaque&&!pbr) &&
                (!state.polygonOffsetFill||(state.polygonOffsetFactor==-1&&state.polygonOffsetUnits==-1&&state.polygonOffsetDepthBits==24&&state.polygonOffsetDepthUnit==measuredUnit)) &&
                state.raster.blendSource==static_cast<std::uint32_t>(opaque?GL_ONE:GL_ZERO) && state.raster.blendDestination==GL_ONE &&
                state.raster.alphaBlendSource==GL_ONE && state.raster.alphaBlendDestination==GL_ONE,
                "actual static/rigged glow records depth/cull and alpha-only blend independently");
            require(actualAnimation==treeMatrixFromOpenGL(animation),"glow animation matrix survives optimized atmosphere teardown");
            require(textures==(pbr||indexed?std::vector<std::uint32_t>{images[0],images[1]}:std::vector<std::uint32_t>{images[1]})&&
                samplers==(pbr||indexed?std::vector<std::uint32_t>{samplerObjects[0],samplerObjects[1]}:std::vector<std::uint32_t>{samplerObjects[1]}),
                "glow material captures shuffled indexed or PBR role texture/sampler objects");
            if(pbr) require(state.minimumAlpha==(skinned?-1.f:.417f) && state.emissiveColor==color &&
                state.textureTransforms[0]==baseTransform && state.textureTransforms[1]==emissiveTransform &&
                state.textureSwizzles[0]==std::array<std::uint32_t,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_GREEN}} &&
                state.textureSwizzles[1]==std::array<std::uint32_t,4>{{GL_BLUE,GL_RED,GL_ONE,GL_ZERO}},
                "PBR glow owns actual MASK/minus-one BLEND cutoff, emissive factor, KHR transforms and effective role swizzles");
            GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
            require(active==GL_TEXTURE7 && glGetError()==GL_NO_ERROR && debugErrors==0,"linked glow capture clean and active texture restored");
            ++captures;
        }
        api.glUseProgram(0); api.glDeleteProgram(program); ++programs;
    }
    glEnable(GL_BLEND); api.glBlendFuncSeparate(GL_ZERO,GL_ONE,GL_ONE,GL_ONE);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisable(GL_POLYGON_OFFSET_FILL); glDepthMask(GL_FALSE);
    // Real stock pixels disambiguate an sRGB *format* from a shader's manual
    // sRGB conversion. GL_SRGB8_ALPHA8 sampling converts before the shader,
    // which still applies srgb_to_linear. Swizzles also occur after sampling.
    const auto pixelProgram=glowProgram(api,true,false,false); api.glUseProgram(pixelProgram);
    const auto pixelLoc=[&](const char* name){return api.glGetUniformLocation(pixelProgram,name);};
    const std::array<float,8> identityKHR{{1,1,0,0,0,0,0,0}};
    api.glUniformMatrix4fv(pixelLoc("modelview_projection_matrix"),1,GL_FALSE,identity.data());
    api.glUniformMatrix4fv(pixelLoc("texture_matrix0"),1,GL_FALSE,identity.data());
    api.glUniform4fv(pixelLoc("texture_base_color_transform[0]"),2,identityKHR.data());
    api.glUniform4fv(pixelLoc("texture_emissive_transform[0]"),2,identityKHR.data());
    api.glUniform1f(pixelLoc("minimum_alpha"),-1); api.glUniform3fv(pixelLoc("emissiveColor"),1,color.data());
    api.glUniform1i(pixelLoc("diffuseMap"),units[0]); api.glUniform1i(pixelLoc("emissiveMap"),units[1]);
    const GLint rgbaSwizzle[]={GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA};
    api.glActiveTexture(GL_TEXTURE0+units[0]); glBindTexture(GL_TEXTURE_2D,images[0]);
    glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,rgbaSwizzle);
    api.glActiveTexture(GL_TEXTURE0+units[1]); glBindTexture(GL_TEXTURE_2D,images[1]);
    const unsigned char emissionPixels[]={204,77,51,8};
    glTexImage2D(GL_TEXTURE_2D,0,GL_SRGB8_ALPHA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,emissionPixels);
    glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,rgbaSwizzle);
    GLuint output=0,fbo=0,vao=0,vbo=0; glGenTextures(1,&output); glBindTexture(GL_TEXTURE_2D,output);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,32,32,0,GL_RGBA,GL_FLOAT,nullptr);
    glBindTexture(GL_TEXTURE_2D,images[1]); api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,output,0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"float stock glow pixel FBO");
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&vbo); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
    const float positions[]={-1,-1,0,-1,3,0,3,-1,0}; api.glBufferData(GL_ARRAY_BUFFER,sizeof(positions),positions,GL_STATIC_DRAW);
    const auto position=api.glGetAttribLocation(pixelProgram,"position"),emissive=api.glGetAttribLocation(pixelProgram,"emissive"),uv=api.glGetAttribLocation(pixelProgram,"texcoord0");
    require(position>=0&&emissive>=0&&uv>=0,"actual stock glow pixel attributes");
    api.glVertexAttribPointer(position,3,GL_FLOAT,GL_FALSE,0,nullptr); api.glEnableVertexAttribArray(position);
    api.glVertexAttrib4f(emissive,0,0,0,128.f/255); api.glVertexAttrib2f(uv,.5f,.5f);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glViewport(0,0,32,32);
    glClearColor(0,0,0,.15f); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES,0,3);
    std::array<float,4> pixel{}; glReadPixels(16,16,1,1,GL_RGBA,GL_FLOAT,pixel.data());
    const auto decode=[](float value){return value<=.04045f?value/12.92f:std::pow((value+.055f)/1.055f,2.4f);};
    const float expected=.15f+std::max({decode(decode(204.f/255))*.7f,decode(decode(77.f/255))*1.3f,decode(decode(51.f/255))*.5f})*(128.f/255);
    require(std::abs(pixel[3]-expected)<.001f,"actual stock PBR GL sRGB-format sampler conversion then explicit shader conversion");
    const unsigned char basePixels[]={128,33,245,0}; const GLint alphaFromRed[]={GL_RED,GL_GREEN,GL_BLUE,GL_RED};
    api.glActiveTexture(GL_TEXTURE0+units[0]); glBindTexture(GL_TEXTURE_2D,images[0]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_SRGB8_ALPHA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,basePixels);
    glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,alphaFromRed);
    const GLint greenOne[]={GL_ZERO,GL_ONE,GL_ZERO,GL_ALPHA};
    api.glActiveTexture(GL_TEXTURE0+units[1]); glBindTexture(GL_TEXTURE_2D,images[1]);
    glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,greenOne);
    for(float cutoff:{.21f,.22f})
    {
        api.glUniform1f(pixelLoc("minimum_alpha"),cutoff); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES,0,3);
        glReadPixels(16,16,1,1,GL_RGBA,GL_FLOAT,pixel.data());
        require(std::abs(pixel[3]-(cutoff<decode(128.f/255)?.15f+1.3f*(128.f/255):.15f))<.001f,
            "actual stock GL sRGB-format decoded red -> base alpha swizzle before cutoff and emissive constant-one swizzle before explicit conversion");
    }
    // The opaque PBR pool inherits LLGLDisable(GL_BLEND). Its stock shader
    // replaces alpha rather than adding, while the explicit alpha mask keeps
    // already lit RGB. This oracle is independent of the capture packet.
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glClearColor(.3f,.6f,1.2f,.15f); glClear(GL_COLOR_BUFFER_BIT);
    glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_TRUE); glDisable(GL_BLEND);
    api.glUniform1f(pixelLoc("minimum_alpha"),-1); glDrawArrays(GL_TRIANGLES,0,3);
    glReadPixels(16,16,1,1,GL_RGBA,GL_FLOAT,pixel.data());
    require(std::abs(pixel[0]-.3f)<.00001f&&std::abs(pixel[1]-.6f)<.00001f&&std::abs(pixel[2]-1.2f)<.00001f&&
        std::abs(pixel[3]-1.3f*(128.f/255))<.001f,"actual stock opaque PBR disabled blending replaces glow alpha while preserving lit RGB");

    GLuint depthImage=0; glGenTextures(1,&depthImage); glBindTexture(GL_TEXTURE_2D,depthImage);
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,32,32,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,nullptr);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depthImage,0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"stock opaque glow actual D24 FBO");
    api.glActiveTexture(GL_TEXTURE0+units[1]); glBindTexture(GL_TEXTURE_2D,images[1]);
    const float alphaPixel[]={.9f,.2f,.7f,.4f};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,1,1,0,GL_RGBA,GL_FLOAT,alphaPixel);
    glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,rgbaSwizzle);
    api.glUniform1f(pixelLoc("minimum_alpha"),-1);
    for(bool skinned:{false,true})
    {
        const auto opaqueProgram=glowProgram(api,false,skinned,true); api.glUseProgram(opaqueProgram);
        const auto loc=[&](const char* name){return api.glGetUniformLocation(opaqueProgram,name);};
        api.glUniformMatrix4fv(loc("modelview_projection_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(loc("modelview_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(loc("projection_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(loc("texture_matrix0"),1,GL_FALSE,identity.data());
        api.glUniform1i(loc("tex0"),units[0]); api.glUniform1i(loc("tex1"),units[1]);
        if(skinned)
        {
            const float joint[]={1,0,0,0,0,1,0,0,0,0,1,0};
            api.glUniformMatrix3x4fv(loc("matrixPalette[0]"),1,GL_FALSE,joint);
        }
        GLuint opaqueVao=0; api.glGenVertexArrays(1,&opaqueVao); api.glBindVertexArray(opaqueVao);
        api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const auto pos=api.glGetAttribLocation(opaqueProgram,"position"),emit=api.glGetAttribLocation(opaqueProgram,"emissive");
        const auto tex=api.glGetAttribLocation(opaqueProgram,"texcoord0"),index=api.glGetAttribLocation(opaqueProgram,"texture_index");
        require(pos>=0&&emit>=0&&tex>=0&&index>=0,"actual stock indexed opaque glow attributes");
        api.glVertexAttribPointer(pos,3,GL_FLOAT,GL_FALSE,0,nullptr); api.glEnableVertexAttribArray(pos);
        api.glVertexAttrib4f(emit,.99f,.37f,.83f,128.f/255); api.glVertexAttrib2f(tex,.5f,.5f);
        api.glVertexAttribI1i(index,1);
        if(skinned) api.glVertexAttrib4f(api.glGetAttribLocation(opaqueProgram,"weight4"),.5f,0,0,0);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glEnable(GL_BLEND);
        api.glBlendFuncSeparate(GL_ONE,GL_ONE,GL_ONE,GL_ONE); glViewport(0,0,16,16);
        for(float plane:{.125f,.5f,.875f}) for(bool slope:{false,true}) for(bool bias:{false,true})
        {
            if(slope&&plane!=.5f) continue;
            const float left=slope?-.4f:2*plane-1,right=slope?.4f:2*plane-1;
            const float quad[]={-1,-1,left,-1,1,left,1,-1,right,1,-1,right,-1,1,left,1,1,right};
            api.glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
            glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE);
            glClearColor(.3f,.6f,1.2f,.15f); glClearDepth(slope?.49:plane-1.0/16777215.0);
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_TRUE); glDepthMask(GL_FALSE);
            if(bias) glEnable(GL_POLYGON_OFFSET_FILL); else glDisable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(slope?-1.f:0.f,slope?0.f:-1.f);
            GlowDrawState captured; GrassDrawMatrices matrices; std::array<float,16> uvMatrix{};
            std::vector<std::uint32_t> capturedImages,capturedSamplers; std::string diagnostic;
            require(captureGlowDrawState(api,opaqueProgram,false,captured,matrices,uvMatrix,2,capturedImages,capturedSamplers,diagnostic,skinned,measuredUnit),
                "actual stock opaque D24 linked capture "+diagnostic);
            require(captured.colorWriteMask==8&&captured.polygonOffsetFill==bias&&(!bias||captured.polygonOffsetDepthBits==24),
                "actual D24 offset precision and alpha mask captured");
            glDrawArrays(GL_TRIANGLES,0,6);
            for(unsigned x=0;x<16;++x)
            {
                float depthBefore=0; glReadPixels(x,8,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depthBefore);
                glReadPixels(x,8,1,1,GL_RGBA,GL_FLOAT,pixel.data());
                const bool covered=slope?(x<(bias?9u:8u)):bias;
                require(std::abs(pixel[3]-(.15f+(covered?.4f*(128.f/255):0)))<.0001f,
                    "stock static/rigged indexed Simple D24 constant/slope offset independent pixel coverage");
                require(std::abs(pixel[0]-.3f)<.00001f&&std::abs(pixel[1]-.6f)<.00001f&&std::abs(pixel[2]-1.2f)<.00001f&&
                    std::abs(depthBefore-(slope?.49f:static_cast<float>(plane-1.0/16777215.0)))<.0000001f,
                    "stock opaque GL glow keeps RGB and actual D24 native depth");
            }
        }
        if(!skinned) for(float plane:{.125f,.5f,.875f})
        {
            const float z=2*plane-1;
            const float quad[]={-1,-1,z,-1,1,z,1,-1,z,1,-1,z,-1,1,z,1,1,z};
            api.glBufferData(GL_ARRAY_BUFFER,sizeof(quad),quad,GL_STATIC_DRAW);
            glDepthFunc(GL_ALWAYS); glDepthMask(GL_TRUE); glDisable(GL_POLYGON_OFFSET_FILL);
            glDrawArrays(GL_TRIANGLES,0,6); float baseline=0,offset=0; std::uint32_t baselineRaw=0,offsetRaw=0;
            glReadPixels(8,8,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&baseline);
            glReadPixels(8,8,1,1,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,&baselineRaw);
            std::uint32_t minus16=0,plus16=0;
            for(float offsetUnits:{-16.f,-4.f,-1.f,1.f,4.f,16.f})
            {
                glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(0,offsetUnits); glDrawArrays(GL_TRIANGLES,0,6);
                glReadPixels(8,8,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&offset);
                glReadPixels(8,8,1,1,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,&offsetRaw);
                const float steps=(offset-baseline)*16777215.f;
                const double rawSteps=(static_cast<double>(offsetRaw)-baselineRaw)*(16777215.0/4294967295.0);
                std::cout<<"GL D24 measured polygon units="<<offsetUnits<<" at depth "<<plane<<": "<<steps
                    <<" float steps, "<<rawSteps<<" raw fixed-depth steps"<<std::endl;
                if(offsetUnits==-16) minus16=offsetRaw;
                if(offsetUnits==16) plus16=offsetRaw;
            }
            const double calibratedSteps=(static_cast<double>(plus16)-minus16)*(16777215.0/4294967295.0)/32;
            require(std::abs(calibratedSteps-measuredUnit*16777215.0)<.05,
                "actual stock D24 rasterized +/-16 scalar agrees with production measured unit within endpoint quantization");
            glDepthFunc(GL_LEQUAL); glDepthMask(GL_FALSE);
        }
        api.glBindVertexArray(0); api.glDeleteVertexArrays(1,&opaqueVao); api.glUseProgram(0); api.glDeleteProgram(opaqueProgram);
    }
    glDisable(GL_POLYGON_OFFSET_FILL); glDeleteTextures(1,&depthImage);
    api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&output);
    api.glBindVertexArray(0); api.glDeleteVertexArrays(1,&vao); api.glDeleteBuffers(1,&vbo); api.glUseProgram(0); api.glDeleteProgram(pixelProgram);
    glDeleteTextures(2,images); api.glDeleteSamplers(2,samplerObjects);
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"clean stock glow context retirement");
    std::cout<<"[PASS] "<<programs<<" unchanged stock emissive/PBR glow static/rigged indexed/nonindexed programs, "<<captures
        <<" effective captures: optimized uniform contract, sampler roles, animation/KHR transforms, exact cutoff, alpha-only blend/depth/cull, actual stock sRGB-format pixels, debug errors="<<debugErrors<<std::endl;
}
