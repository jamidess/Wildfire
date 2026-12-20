// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <cstdlib>
#include <iostream>
#include "../firedodo_gl_water_term_replay.h"
#include "../firedodo_gl_shader_depth_readback.h"

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
template<class T> static T entry(const char* name)
{
    const auto address=wglGetProcAddress(name);
    require(address && address!=reinterpret_cast<PROC>(1) && address!=reinterpret_cast<PROC>(2) &&
        address!=reinterpret_cast<PROC>(3) && address!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(address);
}
struct Api
{
#define DEPTH_ENTRY(type,name) type name=entry<type>(#name);
    FIREDODO_WATER_REPLAY_GL(DEPTH_ENTRY)
    FIREDODO_SHADER_DEPTH_EXTRA_GL(DEPTH_ENTRY)
#undef DEPTH_ENTRY
};
static unsigned debugErrors=0;
static void APIENTRY debug(GLenum,GLenum type,GLuint,GLenum,GLsizei,const GLchar* text,const void*)
{
    if(type==GL_DEBUG_TYPE_ERROR) { ++debugErrors; std::cerr<<"GL DEBUG: "<<text<<std::endl; }
}
int main()
{
    WNDCLASSW wc={}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
    wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoDepthCoreTest";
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
        WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        WGL_CONTEXT_FLAGS_ARB,WGL_CONTEXT_DEBUG_BIT_ARB,0};
    const HGLRC core=create(dc,nullptr,attribs);
    require(core && wglMakeCurrent(dc,core),"explicit GL 4.6 core context"); wglDeleteContext(bootstrap);
    Api api;
    entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(debug,nullptr);
    glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    GLint profile=0,polygon[2]={-1,-2}; glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
    require((profile&GL_CONTEXT_CORE_PROFILE_BIT)!=0,"verify actual core profile");
    glGetIntegerv(GL_POLYGON_MODE,polygon);
    std::cout<<"Core polygon query: "<<polygon[0]<<','<<polygon[1]<<std::endl;
    GLuint depth=0; glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth);
    const float expected[]={0,.001f,.1f,.3f,.5f,.75f,.99f,1};
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,4,2,0,GL_DEPTH_COMPONENT,GL_FLOAT,expected);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
    glViewport(1,2,3,4); glColorMask(GL_FALSE,GL_TRUE,GL_FALSE,GL_TRUE);
    api.glActiveTexture(GL_TEXTURE3);
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"clean caller state before depth transfer");
    int width=0,height=0; std::vector<float> pixels;
    const bool result=firedodo_alpha_capture::readShaderDepth(api,width,height,depth,pixels);
    const GLenum error=glGetError();
    std::cout<<"Core depth capture: result="<<result<<" error="<<error<<" debugErrors="<<debugErrors<<std::endl;
    require(result && width==4 && height==2 && pixels==std::vector<float>(expected,expected+8),"D32F transfer exact values");
    require(error==GL_NO_ERROR && debugErrors==0,"core depth transfer including restoration generates no GL error");
    GLint mode=0,active=0,viewport[4]={}; GLboolean mask[4]={};
    glGetIntegerv(GL_POLYGON_MODE,&mode); glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glGetIntegerv(GL_VIEWPORT,viewport); glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    require(mode==GL_LINE && active==GL_TEXTURE3 && viewport[0]==1 && viewport[1]==2 &&
        viewport[2]==3 && viewport[3]==4 && !mask[0] && mask[1] && !mask[2] && mask[3],"core caller state restored");
    require(!firedodo_alpha_capture::readShaderDepth(api,width,height,0,pixels) && pixels.empty(),"missing core depth source rejected");
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"rejected core capture restoration also error-free");
    api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,depth);
    const unsigned codes[]={0,1,0x123456,0x7fffff,0x800000,0xcccccc,0xfffffe,0xffffff};
    unsigned encoded[8]={}; for(unsigned i=0;i<8;++i) encoded[i]=(codes[i]<<8)|(codes[i]>>16);
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,4,2,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,encoded);
    api.glActiveTexture(GL_TEXTURE3);
    require(firedodo_alpha_capture::readShaderDepth(api,width,height,depth,pixels) && pixels.size()==8,"raw D24 core transfer");
    for(unsigned i=0;i<8;++i) require(pixels[i]==static_cast<float>(double(codes[i])/16777215.),"controlled D24 core shader conversion");
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"D24 core capture restoration error-free");
    glDeleteTextures(1,&depth);
    require(glGetError()==GL_NO_ERROR && debugErrors==0,"clean core resource retirement");
    wglMakeCurrent(nullptr,nullptr); wglDeleteContext(core); ReleaseDC(window,dc); DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName,wc.hInstance);
    std::cout<<"[PASS] Explicit core-profile shader depth transfer and restoration"<<std::endl;
}
