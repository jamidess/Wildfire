// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <cstdlib>
#include <iostream>
#include "../firedodo_gl_alpha_blend_capture.h"

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

static void require(bool result,const char* message)
{
    if(!result) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
template<class T> static T entry(const char* name)
{
    const auto address=wglGetProcAddress(name);
    require(address && address!=reinterpret_cast<PROC>(1) && address!=reinterpret_cast<PROC>(2) &&
        address!=reinterpret_cast<PROC>(3) && address!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(address);
}
struct CaptureApi
{
    PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation=entry<PFNGLGETUNIFORMLOCATIONPROC>("glGetUniformLocation");
    PFNGLGETUNIFORMFVPROC glGetUniformfv=entry<PFNGLGETUNIFORMFVPROC>("glGetUniformfv");
    PFNGLGETUNIFORMIVPROC glGetUniformiv=entry<PFNGLGETUNIFORMIVPROC>("glGetUniformiv");
    PFNGLACTIVETEXTUREPROC glActiveTexture=entry<PFNGLACTIVETEXTUREPROC>("glActiveTexture");
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
    decltype(&::glGetError) glGetError=&::glGetError;
};
static void captureProductionAdapter()
{
    const auto createShader=entry<PFNGLCREATESHADERPROC>("glCreateShader");
    const auto shaderSource=entry<PFNGLSHADERSOURCEPROC>("glShaderSource");
    const auto compileShader=entry<PFNGLCOMPILESHADERPROC>("glCompileShader");
    const auto shaderInteger=entry<PFNGLGETSHADERIVPROC>("glGetShaderiv");
    const auto shaderLog=entry<PFNGLGETSHADERINFOLOGPROC>("glGetShaderInfoLog");
    const auto vertexSource=R"GLSL(#version 460 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
uniform mat4 modelview_projection_matrix,modelview_matrix,texture_matrix0;
uniform mat3 normal_matrix;
out vec4 eye; out vec2 uv;
void main() {
    gl_Position=modelview_projection_matrix*vec4(position+normal_matrix*normal,1.0);
    eye=modelview_matrix*vec4(position,1.0);
    uv=(texture_matrix0*vec4(position.xy,0.0,1.0)).xy;
})GLSL";
    const auto fragmentSource=R"GLSL(#version 460 core
in vec4 eye; in vec2 uv;
uniform sampler2D diffuseMap;
uniform float minimum_alpha,waterSign;
uniform vec4 waterPlane;
out vec4 color;
void main() {
    vec4 sampleColor=texture(diffuseMap,uv);
    if(sampleColor.a<minimum_alpha || dot(eye,waterPlane)*waterSign<0.0) discard;
    color=sampleColor;
})GLSL";
    const auto compile=[&](GLenum type,const char* source)
    {
        const GLuint shader=createShader(type); shaderSource(shader,1,&source,nullptr); compileShader(shader);
        GLint success=0; shaderInteger(shader,GL_COMPILE_STATUS,&success);
        if(!success) { char text[2048]={}; shaderLog(shader,2048,nullptr,text); std::cerr<<text<<std::endl; }
        require(success!=0,"minimal linked capture shader compile"); return shader;
    };
    const GLuint vertex=compile(GL_VERTEX_SHADER,vertexSource),fragment=compile(GL_FRAGMENT_SHADER,fragmentSource);
    const auto createProgram=entry<PFNGLCREATEPROGRAMPROC>("glCreateProgram");
    const auto attachShader=entry<PFNGLATTACHSHADERPROC>("glAttachShader");
    const auto linkProgram=entry<PFNGLLINKPROGRAMPROC>("glLinkProgram");
    const auto programInteger=entry<PFNGLGETPROGRAMIVPROC>("glGetProgramiv");
    const auto useProgram=entry<PFNGLUSEPROGRAMPROC>("glUseProgram");
    const GLuint program=createProgram(); attachShader(program,vertex); attachShader(program,fragment); linkProgram(program);
    GLint linked=0; programInteger(program,GL_LINK_STATUS,&linked); require(linked!=0,"minimal capture program link");
    useProgram(program); CaptureApi api;
    const auto location=[&](const char* name)
    { const GLint value=api.glGetUniformLocation(program,name); require(value>=0,name); return value; };
    const auto uniformMatrix4=entry<PFNGLUNIFORMMATRIX4FVPROC>("glUniformMatrix4fv");
    const auto uniformMatrix3=entry<PFNGLUNIFORMMATRIX3FVPROC>("glUniformMatrix3fv");
    const auto uniform1f=entry<PFNGLUNIFORM1FPROC>("glUniform1f");
    const auto uniform1i=entry<PFNGLUNIFORM1IPROC>("glUniform1i");
    const auto uniform4f=entry<PFNGLUNIFORM4FPROC>("glUniform4f");
    const GLfloat identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    const GLfloat animation[16]={1,0,0,0,0,1,0,0,0,0,1,0,.375f,-.125f,0,1};
    const GLfloat normal[9]={1,0,0,0,1,0,0,0,1};
    uniformMatrix4(location("modelview_projection_matrix"),1,GL_FALSE,identity);
    uniformMatrix4(location("modelview_matrix"),1,GL_FALSE,identity);
    uniformMatrix4(location("texture_matrix0"),1,GL_FALSE,animation);
    uniformMatrix3(location("normal_matrix"),1,GL_FALSE,normal);
    uniform1f(location("minimum_alpha"),.004f); uniform1f(location("waterSign"),-1.f);
    uniform4f(location("waterPlane"),0,0,1,2); uniform1i(location("diffuseMap"),5);
    GLuint texture=0,sampler=0; glGenTextures(1,&texture);
    api.glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D,texture);
    entry<PFNGLGENSAMPLERSPROC>("glGenSamplers")(1,&sampler);
    entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(5,sampler);
    api.glActiveTexture(GL_TEXTURE3);
    glPolygonMode(GL_FRONT_AND_BACK,GL_FILL); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
    glEnable(GL_BLEND); glDisable(GL_STENCIL_TEST);
    entry<PFNGLBLENDFUNCSEPARATEPROC>("glBlendFuncSeparate")(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);
    entry<PFNGLBLENDEQUATIONSEPARATEPROC>("glBlendEquationSeparate")(GL_FUNC_ADD,GL_FUNC_ADD);
    require(glGetError()==GL_NO_ERROR,"production adapter input setup");
    firedodo_native::AlphaBlendDrawState state; firedodo_native::GrassDrawMatrices matrices;
    std::array<float,16> capturedAnimation{}; std::vector<std::uint32_t> textures,samplers;
    std::string diagnostic;
    const bool captured=firedodo_native::captureAlphaBlendDrawState(api,program,false,state,matrices,
        capturedAnimation,1,textures,samplers,diagnostic);
    std::cout<<"Production core capture: result="<<captured<<" diagnostic="<<diagnostic<<std::endl;
    require(captured && state.valid(),"production capture accepts actual core fill state");
    require(textures.size()==1 && textures[0]==texture && samplers.size()==1 && samplers[0]==sampler,
        "actual linked sampler on shuffled texture unit");
    require(capturedAnimation[3]==.375f && capturedAnimation[7]==-.125f && state.waterSign==-1.f &&
        state.waterPlane[3]==2.f && state.minimumAlpha==.004f,"actual linked animation and water uniforms");
    GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    require(active==GL_TEXTURE3 && glGetError()==GL_NO_ERROR,"production capture preserves active unit without GL error");
    glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
    require(!firedodo_native::captureAlphaBlendDrawState(api,program,false,state,matrices,
        capturedAnimation,1,textures,samplers,diagnostic) && diagnostic.find("unsupported-polygon-mode:")==0,
        "production capture rejects actual core line mode");
    std::cout<<"Production line-mode rejection: "<<diagnostic<<std::endl;
    require(glGetError()==GL_NO_ERROR,"production adapter negative control is GL error free");
    entry<PFNGLBINDSAMPLERPROC>("glBindSampler")(5,0);
    entry<PFNGLDELETESAMPLERSPROC>("glDeleteSamplers")(1,&sampler); glDeleteTextures(1,&texture);
    useProgram(0); entry<PFNGLDELETEPROGRAMPROC>("glDeleteProgram")(program);
    const auto deleteShader=entry<PFNGLDELETESHADERPROC>("glDeleteShader"); deleteShader(vertex); deleteShader(fragment);
    require(glGetError()==GL_NO_ERROR,"production adapter resource cleanup");
}
static void probe(const char* label)
{
    GLint profile=-1,polygon[2]={-701,-702},front=-1;
    GLboolean color[4]={};
    glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
    glGetIntegerv(GL_POLYGON_MODE,polygon);
    glGetIntegerv(GL_FRONT_FACE,&front);
    glGetBooleanv(GL_COLOR_WRITEMASK,color);
    const auto stencil=glIsEnabled(GL_STENCIL_TEST);
    const auto error=glGetError();
    std::cout<<label<<": profile=0x"<<std::hex<<profile
        <<" polygon[0]=0x"<<polygon[0]<<" polygon[1]=0x"<<polygon[1]
        <<" frontFace=0x"<<front<<" stencil="<<std::dec<<unsigned(stencil)
        <<" colorMask="<<unsigned(color[0])<<','<<unsigned(color[1])<<','
        <<unsigned(color[2])<<','<<unsigned(color[3])<<" error="<<error<<std::endl;
    require((profile&GL_CONTEXT_CORE_PROFILE_BIT)!=0,"actual core profile");
    require(error==GL_NO_ERROR,"raster state query is legal in core");
    require(polygon[0]==(label[0]=='F'?GL_FILL:GL_LINE),"first polygon mode reflects caller state");
    // OpenGL core profile has one polygon mode; deliberately initialize both
    // slots to prove whether this driver writes the former back-face slot.
    require(polygon[1]==-702,"core polygon query leaves second slot untouched");
}
int main()
{
    WNDCLASSW wc={}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
    wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoAlphaRasterCoreProbe";
    require(RegisterClassW(&wc)!=0,"register hidden window");
    const HWND window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);
    require(window!=nullptr,"create hidden window"); const HDC dc=GetDC(window);
    PIXELFORMATDESCRIPTOR pf={}; pf.nSize=sizeof(pf); pf.nVersion=1;
    pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32;
    const int format=ChoosePixelFormat(dc,&pf);
    require(format && SetPixelFormat(dc,format,&pf),"pixel format");
    const HGLRC bootstrap=wglCreateContext(dc);
    require(bootstrap && wglMakeCurrent(dc,bootstrap),"bootstrap GL context");
    const auto create=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB");
    const int attribs[]={WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
        WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,0};
    const HGLRC core=create(dc,nullptr,attribs);
    require(core && wglMakeCurrent(dc,core),"explicit GL 4.6 core context");
    wglDeleteContext(bootstrap);
    std::cout<<"GL vendor: "<<glGetString(GL_VENDOR)<<"\nGL renderer: "<<glGetString(GL_RENDERER)
        <<"\nGL version: "<<glGetString(GL_VERSION)<<std::endl;
    require(glGetError()==GL_NO_ERROR,"context strings");
    probe("Fill");
    glPolygonMode(GL_FRONT_AND_BACK,GL_LINE); probe("Line");
    captureProductionAdapter();
    wglMakeCurrent(nullptr,nullptr); wglDeleteContext(core); ReleaseDC(window,dc); DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName,wc.hInstance);
    std::cout<<"[PASS] Actual GL 4.6 core raster queries and production alpha capture"<<std::endl;
}
