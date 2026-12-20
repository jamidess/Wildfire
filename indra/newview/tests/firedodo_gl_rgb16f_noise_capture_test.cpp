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
    LOAD(PFNGLGETTEXTUREPARAMETERIVPROC,glGetTextureParameteriv)
    LOAD(PFNGLGETTEXTUREPARAMETERFVPROC,glGetTextureParameterfv)
    LOAD(PFNGLGETTEXTURELEVELPARAMETERIVPROC,glGetTextureLevelParameteriv)
    LOAD(PFNGLGETTEXTUREIMAGEPROC,glGetTextureImage)
    LOAD(PFNGLACTIVETEXTUREPROC,glActiveTexture)
    LOAD(PFNGLGENBUFFERSPROC,glGenBuffers)
    LOAD(PFNGLBINDBUFFERPROC,glBindBuffer)
    LOAD(PFNGLBUFFERDATAPROC,glBufferData)
    LOAD(PFNGLDELETEBUFFERSPROC,glDeleteBuffers)
#undef LOAD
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
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoRgb16fNoiseCaptureTest";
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
        UnregisterClassW(L"FiredodoRgb16fNoiseCaptureTest",GetModuleHandleW(nullptr));
    }
};

int main()
{
    using namespace firedodo_native;
    Context context; Api api;
    constexpr unsigned width=128,height=128;
    std::vector<float> rgb(std::size_t(width)*height*3);
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x)
    {
        const auto offset=(std::size_t(y)*width+x)*3;
        rgb[offset]=float(int(x%32)-16)/16;
        rgb[offset+1]=float(int(y%32)-16)/16;
        rgb[offset+2]=float(int((x+y)%32)-16)/16;
    }
    GLuint image=0,sentinel=0,packBuffer=0; glGenTextures(1,&image); glGenTextures(1,&sentinel);
    api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,image);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGB16F,width,height,0,GL_RGB,GL_FLOAT,rgb.data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    GLint actualFormat=0; api.glGetTextureLevelParameteriv(image,0,GL_TEXTURE_INTERNAL_FORMAT,&actualFormat);
    require(actualFormat==GL_RGB16F,"actual live noise format RGB16F");
    api.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,sentinel);
    api.glGenBuffers(1,&packBuffer); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,packBuffer);
    api.glBufferData(GL_PIXEL_PACK_BUFFER,1024,nullptr,GL_STREAM_READ);
    const std::array<GLenum,8> packNames{{GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,
        GL_PACK_SKIP_PIXELS,GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES}};
    const std::array<GLint,8> packValues{{8,131,3,2,1,1,139,2}};
    for(unsigned i=0;i<8;++i) glPixelStorei(packNames[i],packValues[i]);
    const auto statePreserved=[&]()
    {
        GLint active=0,binding=0,pbo=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding); glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pbo);
        require(active==GL_TEXTURE7&&binding==static_cast<GLint>(sentinel)&&pbo==static_cast<GLint>(packBuffer),
            "RGB16F DSA capture restores PBO and preserves active texture/binding");
        for(unsigned i=0;i<8;++i) { GLint value=0; glGetIntegerv(packNames[i],&value); require(value==packValues[i],"RGB16F capture restores every poisoned pack field"); }
        require(glGetError()==GL_NO_ERROR&&debugErrors==0,"signed RGB16F capture remains GL debug clean");
    };
    SkyTextureSnapshot snapshot; std::string diagnostic;
    constexpr std::uint64_t bytes=std::uint64_t(width)*height*16;
    const auto captured=captureSkyTexture2D(api,image,0,false,SkyTextureRole::Environment,24001,snapshot,&diagnostic,nullptr,bytes);
    require(captured==SkyTextureCheck::Ready,"actual 128x128 RGB16F capture: "+diagnostic);
    statePreserved();
    require(snapshot.format==SkyTextureFormat::LinearRGBA32F&&snapshot.filter==SkyTextureFilter::Point&&
        snapshot.u==SkyTextureWrap::Repeat&&snapshot.v==SkyTextureWrap::Repeat&&snapshot.mips.size()==1&&
        snapshot.mips[0].bytes.size()==bytes&&snapshot.mips[0].width==width&&snapshot.mips[0].height==height,
        "actual RGB16F signed noise captures expanded float image and effective point/repeat sampler");
    for(std::size_t pixel=0;pixel<std::size_t(width)*height;++pixel)
    {
        std::array<float,4> value{}; std::memcpy(value.data(),snapshot.mips[0].bytes.data()+pixel*16,16);
        for(unsigned c=0;c<3;++c) require(value[c]==rgb[pixel*3+c],"signed RGB16F readback preserves each negative/positive channel exactly");
        require(value[3]==1,"RGB16F GL missing alpha expansion is one at every pixel");
    }
    require(snapshot.revision==skyTextureContentRevision(snapshot),"actual signed noise revision includes owned bytes");
    const auto ownedBytes=snapshot.mips[0].bytes;
    require(captureSkyTexture2D(api,image,0,false,SkyTextureRole::Environment,24001,snapshot,&diagnostic,nullptr,bytes-1)==SkyTextureCheck::Limit&&
        snapshot.mips.empty()&&diagnostic.find("reason=aggregate-byte-limit")!=std::string::npos,
        "actual RGB16F sixteen-byte expanded budget rejects one byte below required size");
    statePreserved();
    require(captureSkyTexture2D(api,image,0,false,SkyTextureRole::Environment,24001,snapshot,&diagnostic,nullptr,bytes)==SkyTextureCheck::Ready&&
        snapshot.mips[0].bytes==ownedBytes,"failed budget admission permits exact byte-budget retry");
    statePreserved();
    api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,image);
    const std::array<float,3> changed{{.125f,-.25f,.5f}};
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RGB,GL_FLOAT,changed.data());
    api.glActiveTexture(GL_TEXTURE7);
    require(snapshot.mips[0].bytes==ownedBytes,"captured noise retains its data after original GL pixels change");
    SkyTextureSnapshot changedSnapshot;
    require(captureSkyTexture2D(api,image,0,false,SkyTextureRole::Environment,24001,changedSnapshot,&diagnostic)==SkyTextureCheck::Ready&&
        changedSnapshot.revision!=snapshot.revision,"new signed noise capture observes changed pixels and content revision");
    statePreserved();
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,0); api.glDeleteBuffers(1,&packBuffer);
    for(unsigned i=0;i<8;++i) glPixelStorei(packNames[i],i==0?4:0);
    glDeleteTextures(1,&image); glDeleteTextures(1,&sentinel);
    require(glGetError()==GL_NO_ERROR&&debugErrors==0,"clean signed-noise retirement");
    std::cout<<"[PASS] Actual RTX GL RGB16F 128x128 signed glow noise: all RGB lanes and alpha-one expansion, point/repeat state, 16-byte budget boundary/retry, caller mutation/revision, poisoned PBO/pack and texture-state preservation, debug errors="<<debugErrors<<std::endl;
}
