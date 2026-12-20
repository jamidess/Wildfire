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
#include "../firedodo_gl_directional_shadow_capture.h"
#include "../firedodo_gl_sky_texture_capture.h"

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
    LOAD(PFNGLGETACTIVEUNIFORMPROC,glGetActiveUniform)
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
    LOAD(PFNGLGETTEXTUREPARAMETERFVPROC,glGetTextureParameterfv)
    LOAD(PFNGLGETTEXTURELEVELPARAMETERIVPROC,glGetTextureLevelParameteriv)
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
    LOAD(PFNGLDISABLEVERTEXATTRIBARRAYPROC,glDisableVertexAttribArray)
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
    LOAD(PFNGLGETQUERYOBJECTUIVPROC,glGetQueryObjectuiv)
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
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoDirectionalShadowLinkedTest";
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
        UnregisterClassW(L"FiredodoDirectionalShadowLinkedTest",GetModuleHandleW(nullptr));
    }
};

enum class Kind { Opaque, Legacy, Fullbright, Tree, PbrMask, PbrBlend };
static GLuint shadowProgram(Api& api,Kind kind,bool rigged,bool indexed)
{
    const GLuint program=api.glCreateProgram();
    const std::string permutation=(rigged?"#define HAS_SKIN 1\n":"")+
        std::string(kind==Kind::Fullbright?"#define IS_FULLBRIGHT 1\n":"");
    if(rigged) api.attach(program,GL_VERTEX_SHADER,"class1/avatar/objectSkinV.glsl",permutation);
    if(kind==Kind::Opaque)
    {
        api.attach(program,GL_VERTEX_SHADER,rigged?"class1/deferred/shadowSkinnedV.glsl":"class1/deferred/shadowV.glsl",permutation);
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/shadowF.glsl",permutation);
    }
    else if(kind==Kind::Tree)
    {
        api.attach(program,GL_VERTEX_SHADER,rigged?"class1/deferred/treeShadowSkinnedV.glsl":"class1/deferred/treeShadowV.glsl",permutation);
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/treeShadowF.glsl",permutation);
    }
    else
    {
        api.attach(program,GL_VERTEX_SHADER,indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl",permutation);
        const bool pbr=kind==Kind::PbrMask || kind==Kind::PbrBlend;
        if(pbr) api.attach(program,GL_VERTEX_SHADER,"class1/deferred/textureUtilV.glsl",permutation);
        api.attach(program,GL_VERTEX_SHADER,pbr?"class1/deferred/pbrShadowAlphaMaskV.glsl":"class1/deferred/shadowAlphaMaskV.glsl",permutation);
        const std::string lookup=pbr?"":indexed?
            "flat in int vary_texture_index; uniform sampler2D tex0; uniform sampler2D tex1;\n"
            "vec4 diffuseLookup(vec2 uv){return vary_texture_index==0?texture(tex0,uv):texture(tex1,uv);}\n":
            "uniform sampler2D diffuseMap; vec4 diffuseLookup(vec2 uv){return texture(diffuseMap,uv);}\n";
        api.attach(program,GL_FRAGMENT_SHADER,pbr?
            kind==Kind::PbrMask?"class1/deferred/pbrShadowAlphaMaskF.glsl":"class1/deferred/pbrShadowAlphaBlendF.glsl":
            "class1/deferred/shadowAlphaMaskF.glsl",permutation,lookup);
    }
    api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
    require(linked!=0,"link unchanged stock directional caster shaders"); return program;
}

int main()
{
    using namespace firedodo_native;
    Context context; Api api;
    glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST); glEnable(GL_DEPTH_CLAMP); glDepthFunc(GL_LESS); glDepthMask(GL_TRUE);
    glDepthRange(0,1); glFrontFace(GL_CCW); glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
    api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE); glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glViewport(0,0,32,32);
    GLuint color=0,depth=0,fbo=0,vao=0,vbo=0,images[2]={};
    glGenTextures(1,&color); glBindTexture(GL_TEXTURE_2D,color);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,32,32,0,GL_RGBA,GL_FLOAT,nullptr);
    glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth);
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,32,32,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
    api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
    require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"owned directional caster pixel FBO");
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&vbo);
    api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
    const float positions[]={-1,-1,.2f,-1,3,.2f,3,-1,.2f};
    api.glBufferData(GL_ARRAY_BUFFER,sizeof(positions),positions,GL_STATIC_DRAW);
    glGenTextures(2,images); std::array<std::vector<float>,2> texels;
    for(unsigned role=0;role<2;++role)
    {
        texels[role].resize(8*8*4);
        for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x)
        {
            auto* pixel=texels[role].data()+(y*8+x)*4;
            pixel[0]=.2f; pixel[1]=.125f+.25f*float((x*5+y*3+role)%4); pixel[2]=.8f;
            pixel[3]=.125f+.25f*float((x*3+y*5+role)%4);
        }
        api.glActiveTexture(GL_TEXTURE0+(role?11:3)); glBindTexture(GL_TEXTURE_2D,images[role]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,8,8,0,GL_RGBA,GL_FLOAT,texels[role].data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    }
    const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    const std::array<float,16> atlas{{.6f,0,0,0,0,.7f,0,0,0,0,1,0,.1f,.05f,0,1}};
    const std::array<float,8> khr{{.9f,.8f,.4f,0,.12f,-.08f,0,0}};
    const auto sampledAlpha=[&](float u,float v,unsigned role,bool pbr,bool swizzle)
    {
        float x=.6f*u+.1f,y=.7f*v+.05f;
        if(pbr)
        {
            const float flipped=1-y,c=std::cos(.4f),s=std::sin(.4f),scaledX=.9f*x,scaledY=.8f*flipped;
            x=c*scaledX+s*scaledY+.12f; y=1-(-s*scaledX+c*scaledY-.08f);
        }
        const auto wrap=[](float t){return static_cast<unsigned>(std::floor((t-std::floor(t))*8))%8;};
        return texels[role][(wrap(y)*8+wrap(x))*4+(swizzle?1:3)];
    };
    const auto rawState=[&]()
    {
        std::vector<double> result;
        for(auto name:{GL_DRAW_FRAMEBUFFER_BINDING,GL_READ_FRAMEBUFFER_BINDING,GL_CURRENT_PROGRAM,GL_VERTEX_ARRAY_BINDING,
            GL_ARRAY_BUFFER_BINDING,GL_ELEMENT_ARRAY_BUFFER_BINDING,GL_ACTIVE_TEXTURE,GL_TEXTURE_BINDING_2D,
            GL_PIXEL_PACK_BUFFER_BINDING,GL_DEPTH_FUNC,GL_CULL_FACE_MODE,GL_FRONT_FACE,GL_CLIP_ORIGIN,GL_CLIP_DEPTH_MODE})
        { GLint value=0; glGetIntegerv(name,&value); result.push_back(value); }
        for(auto name:{GL_DEPTH_TEST,GL_DEPTH_CLAMP,GL_CULL_FACE,GL_POLYGON_OFFSET_FILL,GL_BLEND,GL_STENCIL_TEST}) result.push_back(glIsEnabled(name));
        GLboolean writes=0; glGetBooleanv(GL_DEPTH_WRITEMASK,&writes); result.push_back(writes);
        return result;
    };
    unsigned programs=0,captures=0,pixels=0,covered=0,discarded=0,tailCaptures=0,tailPixels=0;
    for(auto kind:{Kind::Opaque,Kind::Legacy,Kind::Fullbright,Kind::Tree,Kind::PbrMask,Kind::PbrBlend})
        for(bool rigged:{false,true}) for(bool indexed:{false,true})
    {
        const bool pbr=kind==Kind::PbrMask || kind==Kind::PbrBlend;
        if(indexed && kind!=Kind::Legacy && kind!=Kind::Fullbright) continue;
        const auto mask=kind==Kind::Opaque?DirectionalShadowMask::Opaque:pbr?DirectionalShadowMask::PbrMask:DirectionalShadowMask::LegacyMask;
        const GLuint program=shadowProgram(api,kind,rigged,indexed); api.glUseProgram(program);
        for(GLuint attribute=0;attribute<16;++attribute) api.glDisableVertexAttribArray(attribute);
        const auto location=[&](const char* name) { return api.glGetUniformLocation(program,name); };
        for(const char* name:{"normal_matrix","shadow_target_width","waterPlane","waterSign","mirror_flag"})
            require(location(name)<0,"unchanged stock caster links away unrelated normal/width/water/mirror uniforms");
        require((location("modelview_projection_matrix")>=0)==!rigged && (location("modelview_matrix")>=0)==rigged &&
            (location("projection_matrix")>=0)==rigged,"actual static and rigged matrix uniforms");
        require((api.glGetAttribLocation(program,"diffuse_color")>=0)==pbr,"Legacy post-cutoff vertex alpha is optimized away; PBR multiplies before cutoff");
        api.glUniformMatrix4fv(location("modelview_projection_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(location("projection_matrix"),1,GL_FALSE,identity.data());
        auto model=identity; if(rigged) model[12]=-.25f;
        api.glUniformMatrix4fv(location("modelview_matrix"),1,GL_FALSE,model.data());
        api.glUniformMatrix4fv(location("texture_matrix0"),1,GL_FALSE,atlas.data());
        if(pbr) api.glUniform4fv(location("texture_base_color_transform[0]"),2,khr.data());
        if(indexed) { api.glUniform1i(location("tex0"),3); api.glUniform1i(location("tex1"),11); }
        else api.glUniform1i(location("diffuseMap"),3);
        const auto position=api.glGetAttribLocation(program,"position"); require(position>=0,"stock position attribute active");
        api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,0,nullptr);
        api.glEnableVertexAttribArray(static_cast<GLuint>(position));
        const auto uv=api.glGetAttribLocation(program,"texcoord0"),vertexColor=api.glGetAttribLocation(program,"diffuse_color"),
            textureIndex=api.glGetAttribLocation(program,"texture_index"),weight=api.glGetAttribLocation(program,"weight4");
        if(rigged)
        {
            std::array<float,48> palette{};
            for(unsigned joint=0;joint<4;++joint)
            { palette[joint*12]=1; palette[joint*12+5]=1; palette[joint*12+10]=1; palette[joint*12+3]=.1f*float(joint+1); }
            api.glUniformMatrix3x4fv(location("matrixPalette"),4,GL_FALSE,palette.data());
            require(weight>=0,"actual object weight4 remains active");
            api.glVertexAttrib4f(static_cast<GLuint>(weight),.25f,1.25f,2.25f,3.25f);
        }
        for(bool cull:{false,true}) for(bool depthWrite:{false,true})
        {
            if(cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
            glDepthMask(depthWrite?GL_TRUE:GL_FALSE); api.glActiveTexture(GL_TEXTURE7);
            const auto before=rawState(); DirectionalShadowDrawState state; GrassDrawMatrices matrices;
            std::array<float,16> animation{}; std::vector<std::uint32_t> names,samplers; std::string diagnostic;
            api.glUniform1f(location("minimum_alpha"),.3f);
            require(captureDirectionalShadowDrawState(api,program,mask,rigged,indexed?2:1,state,matrices,animation,
                names,samplers,diagnostic,0,true,true,{32,32}),"actual linked stock shadow capture "+diagnostic);
            require(rawState()==before&&state.depthWrite==depthWrite&&state.depthClamp&&state.cullEnabled==cull,
                "actual stock helper preserves framebuffer/program/VAO/buffers/textures and depth/raster state");
            require(names==(kind==Kind::Opaque?std::vector<std::uint32_t>{}:indexed?
                std::vector<std::uint32_t>{images[0],images[1]}:std::vector<std::uint32_t>{images[0]}),"opaque no image; actual mask binding palette");
            require(matrices.modelViewProjection==treeClipFromOpenGL(identity)&&
                matrices.modelView==treeMatrixFromOpenGL(model)&&
                (kind==Kind::Opaque||animation==treeMatrixFromOpenGL(atlas)),"actual matrix and animation ownership/conventions");
            if(pbr) require(state.baseColorTransform==khr,"actual linked PBR KHR transform rows owned");
            ++captures;
        }
        glDisable(GL_CULL_FACE); glDepthMask(GL_TRUE);
        for(unsigned sample=0;sample<24;++sample)
        {
            const float u=.037f+float(sample%6)*.17f,v=.043f+float(sample/6)*.23f;
            const bool swizzle=(sample%3)==1; const unsigned role=indexed?(sample%2):0;
            const float alpha=(sample%4)==0?0.f:(sample%4)==1?.5f:1.f;
            const float cutoff=(sample%5)==0?.125f:(sample%5)==1?.625f:.3f;
            const GLint selectors[]={GL_RED,GL_GREEN,GL_BLUE,swizzle?GL_GREEN:GL_ALPHA};
            for(unsigned image=0;image<2;++image)
            { api.glActiveTexture(GL_TEXTURE0+(image?11:3)); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,selectors); }
            if(uv>=0) api.glVertexAttrib2f(static_cast<GLuint>(uv),u,v);
            if(vertexColor>=0) api.glVertexAttrib4f(static_cast<GLuint>(vertexColor),.2f,.7f,.8f,alpha);
            if(textureIndex>=0) api.glVertexAttribI1i(static_cast<GLuint>(textureIndex),static_cast<GLint>(role));
            api.glUniform1f(location("minimum_alpha"),cutoff);
            const bool expected=kind==Kind::Opaque || sampledAlpha(u,v,role,pbr,swizzle)*(pbr?alpha:1.f)>=cutoff;
            glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            glDrawArrays(GL_TRIANGLES,0,3);
            std::array<float,32*32*4> image{}; std::array<float,32*32> depths{};
            glReadPixels(0,0,32,32,GL_RGBA,GL_FLOAT,image.data()); glReadPixels(0,0,32,32,GL_DEPTH_COMPONENT,GL_FLOAT,depths.data());
            for(unsigned pixel=0;pixel<32*32;++pixel)
            {
                for(unsigned channel=0;channel<4;++channel) require(image[pixel*4+channel]==(expected?1.f:0.f),
                    "full image unchanged stock cutoff/KHR/animation/swizzle semantics sample="+std::to_string(sample)+" kind="+std::to_string(static_cast<unsigned>(kind))+
                    " rigged="+std::to_string(rigged)+" pixel="+std::to_string(pixel)+" channel="+std::to_string(channel)+
                    " actual="+std::to_string(image[pixel*4+channel])+" expected="+std::to_string(expected)+" depth="+std::to_string(depths[pixel]));
                require(std::abs(depths[pixel]-(expected?.6f:1.f))<2e-7f,"stock static/rigged owned light map depth");
                ++pixels;
            }
            if(expected) ++covered; else ++discarded;
        }
        if(rigged)
        {
            // Stock uploads only a short prefix. The linked program retains
            // its remaining 110-element uniform array, including active tail
            // influences that an avatar-prefix copy cannot reproduce.
            std::array<std::array<float,12>,110> effective{};
            for(auto& joint:effective) { joint[0]=joint[5]=joint[10]=1; }
            effective[90]={{.6f,-.1f,0,-.2f,.15f,.7f,0,.1f,0,0,.8f,-.25f}};
            effective[109]={{.8f,.2f,0,.3f,-.05f,.5f,0,-.2f,0,0,1,.15f}};
            api.glUniformMatrix3x4fv(location("matrixPalette"),110,GL_FALSE,effective[0].data());
            for(unsigned joint=0;joint<4;++joint)
            {
                effective[joint]={{1,0,0,9.f+float(joint),0,1,0,-8.f-float(joint),0,0,1,.7f}};
            }
            api.glUniformMatrix3x4fv(location("matrixPalette"),4,GL_FALSE,effective[0].data());
            api.glActiveTexture(GL_TEXTURE7); const auto beforeTail=rawState();
            SkinPalette palette; std::string diagnostic;
            require(captureDirectionalShadowSkinPalette(api,program,palette,diagnostic),
                "actual linked retained skin palette capture: "+diagnostic);
            require(palette.joints.size()==110&&rawState()==beforeTail,"all effective palette entries owned without changing GL state");
            for(unsigned joint=0;joint<110;++joint)
                require(palette.joints[joint]==skinJointFromOpenGL(effective[joint]),
                    "short upload keeps exact effective linked tail and noncommutative mat3x4 transpose");
            ++tailCaptures;
            if(kind==Kind::Opaque)
            {
                api.glUniformMatrix4fv(location("modelview_matrix"),1,GL_FALSE,identity.data());
                api.glVertexAttrib4f(static_cast<GLuint>(weight),90.625f,109.375f,0,1);
                require(validSkinWeights({{90.625f,109.375f,0,1}},palette.joints.size())&&
                    !validSkinWeights({{90.625f,109.375f,0,1}},4),
                    "effective linked tail weight is valid while old CPU prefix admission fails");
                std::array<std::array<float,3>,3> triangle{};
                for(unsigned vertex=0;vertex<3;++vertex) for(unsigned row=0;row<3;++row)
                {
                    // Independent stock GLSL column-vector affine oracle;
                    // do not derive expected coordinates from captured rows.
                    for(unsigned influence=0;influence<2;++influence)
                    {
                        const auto& matrix=effective[influence?109:90];
                        const float coefficient=influence?.375f:.625f;
                        float coordinate=matrix[row*4+3];
                        for(unsigned column=0;column<3;++column)
                            coordinate+=matrix[column*4+row]*positions[vertex*3+column];
                        triangle[vertex][row]+=coefficient*coordinate;
                    }
                }
                glDisable(GL_CULL_FACE); glDepthMask(GL_TRUE); glDepthFunc(GL_LESS);
                glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                glDrawArrays(GL_TRIANGLES,0,3);
                std::array<float,32*32*4> image{}; std::array<float,32*32> depths{};
                glReadPixels(0,0,32,32,GL_RGBA,GL_FLOAT,image.data());
                glReadPixels(0,0,32,32,GL_DEPTH_COMPONENT,GL_FLOAT,depths.data());
                const auto edge=[](const auto& a,const auto& b,float x,float y)
                    { return (b[0]-a[0])*(y-a[1])-(b[1]-a[1])*(x-a[0]); };
                unsigned inside=0,outside=0;
                for(unsigned y=0;y<32;++y) for(unsigned x=0;x<32;++x)
                {
                    const float px=(float(x)+.5f)/16-1,py=(float(y)+.5f)/16-1;
                    const float e0=edge(triangle[0],triangle[1],px,py),e1=edge(triangle[1],triangle[2],px,py),
                        e2=edge(triangle[2],triangle[0],px,py);
                    require(std::min({std::abs(e0),std::abs(e1),std::abs(e2)})>1e-4f,
                        "tail fixture avoids ambiguous raster edge ties");
                    const bool expected=(e0<0&&e1<0&&e2<0)||(e0>0&&e1>0&&e2>0);
                    const unsigned pixel=y*32+x;
                    for(unsigned channel=0;channel<4;++channel)
                        require(image[pixel*4+channel]==(expected?1.f:0.f),"retained linked tail changes the complete stock caster footprint");
                    const float expectedDepth=expected?.5f*(triangle[0][2]+1):1;
                    require(std::abs(depths[pixel]-expectedDepth)<2e-7f,"retained linked tail stock depth matches independent affine oracle");
                    expected?++inside:++outside; ++tailPixels;
                }
                require(inside>100&&outside>100,"retained tail fixture has discriminating covered and empty pixels");
                std::cout<<"[PASS] Stock linked retained-tail footprint: weights=(90.625,109.375,0,1), "
                    <<"covered="<<inside<<", empty="<<outside<<", depth="<<.5f*(triangle[0][2]+1)<<std::endl;
            }
            const auto owned=palette.joints;
            auto replacement=effective[109]; replacement.fill(37.f);
            api.glUniformMatrix3x4fv(location("matrixPalette[109]"),1,GL_FALSE,replacement.data());
            require(palette.joints==owned,"later GL palette mutation cannot change captured current prefix or retained tail");
            // Explicit program queries work even when another program is
            // current; missing uniforms leave output empty and state intact.
            api.glUseProgram(0); const auto beforeUnbound=rawState();
            require(captureDirectionalShadowSkinPalette(api,program,palette,diagnostic)&&rawState()==beforeUnbound&&
                palette.joints[109]==skinJointFromOpenGL(replacement),"effective named program queried without binding it");
            const auto originalLocation=api.glGetUniformLocation;
            api.glGetUniformLocation=nullptr;
            require(!captureDirectionalShadowSkinPalette(api,program,palette,diagnostic)&&palette.joints.empty()&&
                rawState()==beforeUnbound,"missing actual GL read entry point clears output and leaves state intact");
            api.glGetUniformLocation=originalLocation;
        }
        api.glUseProgram(0); api.glDeleteProgram(program); ++programs;
    }
    require(covered>100 && discarded>100,"real cutoff oracle covers both admitted and discarded full images");
    {
        // LLVolume's NoGeometry placeholder is one zero position and the
        // actual index triplet {0,0,0}. Prove topology pruning removes only
        // primitives which cannot contribute fragments in the stock shader.
        const GLuint program=shadowProgram(api,Kind::Opaque,true,false); api.glUseProgram(program);
        for(GLuint attribute=0;attribute<16;++attribute) api.glDisableVertexAttribArray(attribute);
        const auto position=api.glGetAttribLocation(program,"position"),weight=api.glGetAttribLocation(program,"weight4");
        require(position>=0&&weight>=0,"unchanged stock rigged placeholder inputs active");
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_FALSE,identity.data());
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,identity.data());
        std::array<std::array<float,12>,110> palette{};
        for(auto& joint:palette) joint[0]=joint[5]=joint[10]=1;
        api.glUniformMatrix3x4fv(api.glGetUniformLocation(program,"matrixPalette"),110,GL_FALSE,palette[0].data());
        struct SkinVertex { float position[3]; float weights[4]; };
        std::array<SkinVertex,4> source{{{{-.6f,-.5f,.1f},{.25f,1.25f,2.25f,3.25f}},
            {{.6f,-.5f,.1f},{.25f,1.25f,2.25f,3.25f}},{{0,.6f,.1f},{.25f,1.25f,2.25f,3.25f}},
            {{0,0,0},{0,0,0,0}}}};
        api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        api.glVertexAttribPointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,sizeof(SkinVertex),nullptr);
        api.glVertexAttribPointer(static_cast<GLuint>(weight),4,GL_FLOAT,GL_FALSE,sizeof(SkinVertex),
            reinterpret_cast<const void*>(sizeof(source[0].position)));
        api.glEnableVertexAttribArray(static_cast<GLuint>(position)); api.glEnableVertexAttribArray(static_cast<GLuint>(weight));
        GLuint indicesBuffer=0,samplesQuery=0;
        api.glGenBuffers(1,&indicesBuffer); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indicesBuffer);
        api.glGenQueries(1,&samplesQuery);
        glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glDepthFunc(GL_LESS);
        glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glDisable(GL_POLYGON_OFFSET_FILL);
        struct Pixels { std::array<float,32*32*4> color; std::array<float,32*32> depth; };
        const auto read=[&]()
        {
            Pixels result{};
            glReadPixels(0,0,32,32,GL_RGBA,GL_FLOAT,result.color.data());
            glReadPixels(0,0,32,32,GL_DEPTH_COMPONENT,GL_FLOAT,result.depth.data()); return result;
        };
        const auto clear=[]() { glClearColor(.125f,.25f,.375f,.5f); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); };
        const auto equal=[](const Pixels& a,const Pixels& b)
        {
            return std::memcmp(a.color.data(),b.color.data(),sizeof(a.color))==0&&
                std::memcmp(a.depth.data(),b.depth.data(),sizeof(a.depth))==0;
        };
        const auto draw=[&](const std::vector<GLushort>& elements)
        {
            api.glBufferData(GL_ARRAY_BUFFER,sizeof(source),source.data(),GL_STATIC_DRAW);
            api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(elements.size()*sizeof(GLushort)),elements.data(),GL_STATIC_DRAW);
            api.glBeginQuery(GL_SAMPLES_PASSED,samplesQuery);
            glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(elements.size()),GL_UNSIGNED_SHORT,nullptr);
            api.glEndQuery(GL_SAMPLES_PASSED);
            GLuint result=0; api.glGetQueryObjectuiv(samplesQuery,GL_QUERY_RESULT,&result); return result;
        };
        unsigned emptyCases=0;
        for(bool zeroWeights:{false,true})
        {
            for(unsigned vertex=0;vertex<3;++vertex) for(unsigned lane=0;lane<4;++lane)
                source[vertex].weights[lane]=zeroWeights?0.f:float(lane)+.25f;
            for(const auto& elements:std::array<std::vector<GLushort>,4>{{{0,0,0},{0,0,1},{0,1,0},{1,0,0}}})
            {
                clear(); const auto before=read();
                require(draw(elements)==0&&equal(before,read()),
                    "every repeated-index pairing emits zero stock rigged samples and preserves complete color/depth, finite and live zero weights");
                ++emptyCases;
            }
        }
        for(unsigned vertex=0;vertex<3;++vertex) for(unsigned lane=0;lane<4;++lane)
            source[vertex].weights[lane]=float(lane)+.25f;
        clear(); const auto baselineSamples=draw({0,1,2}); const auto baseline=read();
        require(baselineSamples>100,"stock valid caster control contributes actual samples");
        for(const auto& elements:std::array<std::vector<GLushort>,2>{{{0,1,2,3,3,3},{3,3,3,0,1,2}}})
        {
            clear();
            require(draw(elements)==baselineSamples&&equal(baseline,read()),
                "stock valid caster plus actual zero-weight NoGeometry placeholder is bit-identical in both primitive orders");
        }
        api.glDeleteQueries(1,&samplesQuery); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
        api.glDeleteBuffers(1,&indicesBuffer); api.glUseProgram(0); api.glDeleteProgram(program);
        std::cout<<"[PASS] Stock rigged NoGeometry: "<<emptyCases
            <<" repeated-index finite/live-zero cases emit 0 samples; valid caster + placeholder in both orders preserves "
            <<baselineSamples<<" samples and exact full color/depth bytes"<<std::endl;
    }
    SkyTextureSnapshot ownedMask; std::array<GLint,4> represented{}; std::string textureDiagnostic;
    const auto beforeRead=rawState();
    require(captureSkyTexture2D(api,images[0],0,false,SkyTextureRole::Environment,images[0],ownedMask,
        &textureDiagnostic,&represented)==SkyTextureCheck::Ready,"owned actual caster material readback "+textureDiagnostic);
    require(rawState()==beforeRead&&ownedMask.mips.size()==1&&ownedMask.mips[0].bytes.size()==8*8*16&&
        std::memcmp(ownedMask.mips[0].bytes.data(),texels[0].data(),ownedMask.mips[0].bytes.size())==0,
        "material capture owns actual texture source bytes separately from effective shader swizzle and preserves state");
    const auto maskBytes=ownedMask.mips[0].bytes;
    api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,images[0]);
    std::vector<float> replacement(8*8*4,0); glTexSubImage2D(GL_TEXTURE_2D,0,0,0,8,8,GL_RGBA,GL_FLOAT,replacement.data());
    require(ownedMask.mips[0].bytes==maskBytes,"caller texture mutation cannot affect the owned mask source");
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"unchanged stock shadow linked tests GL debug clean");
    api.glDeleteBuffers(1,&vbo); api.glDeleteVertexArrays(1,&vao); api.glDeleteFramebuffers(1,&fbo);
    glDeleteTextures(1,&color); glDeleteTextures(1,&depth); glDeleteTextures(2,images);
    std::cout<<"[PASS] Actual GL stock directional shadow: "<<programs<<" unchanged linked static/rigged opaque, Legacy indexed/fullbright/tree and PBR MASK/BLEND programs; "
        <<captures<<" effective state captures; "<<pixels<<" full image pixel/depth comparisons; "<<tailCaptures
        <<" exact 110-entry retained-tail captures and "<<tailPixels<<" tail footprint/depth comparisons; texture-only Legacy cutoff, PBR vertex alpha, equality, swizzle and SL-before-KHR animation, debug clean"<<std::endl;
}

