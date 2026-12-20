// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Real GL query coverage for the production observer; no scene draw or image.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include "../firedodo_gl_probe_environment_raster.h"

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

namespace
{
unsigned checks=0;
void require(bool result,const char* message)
{++checks;if(!result)throw std::runtime_error(message);}

template<class T>T entry(const char* name)
{
    const auto address=wglGetProcAddress(name);
    require(address && address!=reinterpret_cast<PROC>(1) && address!=reinterpret_cast<PROC>(2) &&
        address!=reinterpret_cast<PROC>(3) && address!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(address);
}

struct HiddenCoreContext
{
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND window=nullptr;
    HDC dc=nullptr;
    HGLRC bootstrap=nullptr,core=nullptr;
    GLint major=0,minor=0,profile=0;
    bool registered=false;
    static constexpr const wchar_t* className=L"FiredodoProbeEnvironmentRasterCoreTest";
    void open()
    {
        WNDCLASSW wc{};wc.style=CS_OWNDC;wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=instance;wc.lpszClassName=className;
        registered=RegisterClassW(&wc)!=0;require(registered,"register hidden test window");
        // WS_VISIBLE is deliberately absent; the test never calls ShowWindow.
        window=CreateWindowW(className,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,instance,nullptr);
        require(window!=nullptr,"create hidden test window");
        dc=GetDC(window);require(dc!=nullptr,"hidden test device context");
        PIXELFORMATDESCRIPTOR pf{};pf.nSize=static_cast<WORD>(sizeof(pf));pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL;pf.iPixelType=PFD_TYPE_RGBA;
        pf.cColorBits=32;pf.cDepthBits=24;pf.cStencilBits=8;
        const int format=ChoosePixelFormat(dc,&pf);
        require(format!=0 && SetPixelFormat(dc,format,&pf)!=FALSE,"hidden GL pixel format");
        bootstrap=wglCreateContext(dc);
        require(bootstrap && wglMakeCurrent(dc,bootstrap),"bootstrap GL context");
        const auto create=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB");
        const int attributes[]{WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
            WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,0};
        core=create(dc,nullptr,attributes);
        require(core && wglMakeCurrent(dc,core),"explicit GL4.6 core context");
        require(wglDeleteContext(bootstrap)!=FALSE,"release bootstrap GL context");bootstrap=nullptr;
        glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
        glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
        require((major>4 || (major==4 && minor>=6)) &&
            (profile&GL_CONTEXT_CORE_PROFILE_BIT)!=0 && (profile&GL_CONTEXT_COMPATIBILITY_PROFILE_BIT)==0,
            "actual current context is GL4.6 core");
        require(IsWindowVisible(window)==FALSE,"test window remains hidden");
        std::cout<<"GL vendor: "<<glGetString(GL_VENDOR)<<"\nGL renderer: "<<glGetString(GL_RENDERER)
            <<"\nGL version: "<<glGetString(GL_VERSION)<<"\nGL profile: 0x"<<std::hex<<profile<<std::dec<<'\n';
        require(glGetError()==GL_NO_ERROR,"actual context identification queries");
    }
    ~HiddenCoreContext()
    {
        wglMakeCurrent(nullptr,nullptr);
        if(core)wglDeleteContext(core);
        if(bootstrap)wglDeleteContext(bootstrap);
        if(dc && window)ReleaseDC(window,dc);
        if(window)DestroyWindow(window);
        if(registered)UnregisterClassW(className,instance);
    }
};

struct CaptureApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetBooleanv) glGetBooleanv=&::glGetBooleanv;
    decltype(&::glGetDoublev) glGetDoublev=&::glGetDoublev;
    PFNGLGETBOOLEANI_VPROC glGetBooleani_v=entry<PFNGLGETBOOLEANI_VPROC>("glGetBooleani_v");
    decltype(&::glIsEnabled) glIsEnabled=&::glIsEnabled;
    decltype(&::glGetError) glGetError=&::glGetError;
};

struct MinimalProgram
{
    GLuint vertex=0,fragment=0,program=0;
    PFNGLDELETESHADERPROC deleteShader=entry<PFNGLDELETESHADERPROC>("glDeleteShader");
    PFNGLDELETEPROGRAMPROC deleteProgram=entry<PFNGLDELETEPROGRAMPROC>("glDeleteProgram");
    PFNGLUSEPROGRAMPROC useProgram=entry<PFNGLUSEPROGRAMPROC>("glUseProgram");
    void create()
    {
        const auto createShader=entry<PFNGLCREATESHADERPROC>("glCreateShader");
        const auto shaderSource=entry<PFNGLSHADERSOURCEPROC>("glShaderSource");
        const auto compileShader=entry<PFNGLCOMPILESHADERPROC>("glCompileShader");
        const auto shaderInteger=entry<PFNGLGETSHADERIVPROC>("glGetShaderiv");
        const auto shaderLog=entry<PFNGLGETSHADERINFOLOGPROC>("glGetShaderInfoLog");
        const auto compile=[&](GLenum type,const char* source,GLuint& output) {
            output=createShader(type);require(output!=0,"allocate minimal shader");
            shaderSource(output,1,&source,nullptr);compileShader(output);
            GLint compiled=0;shaderInteger(output,GL_COMPILE_STATUS,&compiled);
            if(!compiled){char log[2048]{};shaderLog(output,static_cast<GLsizei>(sizeof(log)),nullptr,log);std::cerr<<log<<'\n';}
            require(compiled!=0,"compile minimal real linked shader");
        };
        compile(GL_VERTEX_SHADER,"#version 460 core\nvoid main(){gl_Position=vec4(0.0,0.0,0.0,1.0);}\n",vertex);
        compile(GL_FRAGMENT_SHADER,"#version 460 core\nlayout(location=0)out vec4 color;void main(){color=vec4(1.0);}\n",fragment);
        const auto createProgram=entry<PFNGLCREATEPROGRAMPROC>("glCreateProgram");
        const auto attachShader=entry<PFNGLATTACHSHADERPROC>("glAttachShader");
        const auto linkProgram=entry<PFNGLLINKPROGRAMPROC>("glLinkProgram");
        const auto programInteger=entry<PFNGLGETPROGRAMIVPROC>("glGetProgramiv");
        const auto programLog=entry<PFNGLGETPROGRAMINFOLOGPROC>("glGetProgramInfoLog");
        program=createProgram();require(program!=0,"allocate minimal program");
        attachShader(program,vertex);attachShader(program,fragment);linkProgram(program);
        GLint linked=0;programInteger(program,GL_LINK_STATUS,&linked);
        if(!linked){char log[2048]{};programLog(program,static_cast<GLsizei>(sizeof(log)),nullptr,log);std::cerr<<log<<'\n';}
        require(linked!=0,"link minimal real current program");useProgram(program);
        require(glGetError()==GL_NO_ERROR,"minimal program creates no GL errors");
    }
    ~MinimalProgram()
    {useProgram(0);if(program)deleteProgram(program);if(vertex)deleteShader(vertex);if(fragment)deleteShader(fragment);}
};

constexpr std::array<GLenum,15> trackedCapabilities{{GL_DEPTH_TEST,GL_CULL_FACE,GL_BLEND,GL_STENCIL_TEST,
    GL_POLYGON_OFFSET_FILL,GL_DEPTH_CLAMP,GL_RASTERIZER_DISCARD,
    GL_CLIP_DISTANCE0,GL_CLIP_DISTANCE1,GL_CLIP_DISTANCE2,GL_CLIP_DISTANCE3,
    GL_CLIP_DISTANCE4,GL_CLIP_DISTANCE5,GL_CLIP_DISTANCE6,GL_CLIP_DISTANCE7}};
struct TrackedState
{
    GLint program=0,profile=0,depth=0,cull=0,front=0;
    // Keep two writable slots for API safety, but core owns only slot zero.
    std::array<GLint,2> polygon{{-701,-702}};
    std::array<GLint,4> viewport{};
    std::array<GLdouble,2> range{};
    GLboolean depthWrite=GL_FALSE;
    std::array<GLboolean,15> enabled{};
    std::array<std::array<GLboolean,4>,4> masks{};
    // Extra caller bindings/conventions besides the helper's raster checks.
    std::array<GLint,6> caller{};
    bool operator==(const TrackedState& other)const
    {
        return program==other.program && profile==other.profile && depth==other.depth && cull==other.cull &&
            front==other.front && polygon==other.polygon && viewport==other.viewport && range==other.range &&
            depthWrite==other.depthWrite && enabled==other.enabled && masks==other.masks && caller==other.caller;
    }
};
TrackedState readTrackedState(CaptureApi& api)
{
    TrackedState value;
    glGetIntegerv(GL_CURRENT_PROGRAM,&value.program);glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&value.profile);
    glGetIntegerv(GL_DEPTH_FUNC,&value.depth);glGetIntegerv(GL_CULL_FACE_MODE,&value.cull);
    glGetIntegerv(GL_FRONT_FACE,&value.front);glGetIntegerv(GL_POLYGON_MODE,value.polygon.data());
    glGetIntegerv(GL_VIEWPORT,value.viewport.data());glGetDoublev(GL_DEPTH_RANGE,value.range.data());
    glGetBooleanv(GL_DEPTH_WRITEMASK,&value.depthWrite);
    for(std::size_t index=0;index<trackedCapabilities.size();++index)value.enabled[index]=glIsEnabled(trackedCapabilities[index]);
    for(GLuint target=0;target<4;++target)api.glGetBooleani_v(GL_COLOR_WRITEMASK,target,value.masks[target].data());
    constexpr std::array<GLenum,6> callerTokens{{GL_PROVOKING_VERTEX,GL_CLIP_ORIGIN,GL_CLIP_DEPTH_MODE,
        GL_ACTIVE_TEXTURE,GL_DRAW_FRAMEBUFFER_BINDING,GL_READ_FRAMEBUFFER_BINDING}};
    for(std::size_t index=0;index<callerTokens.size();++index)glGetIntegerv(callerTokens[index],&value.caller[index]);
    require(glGetError()==GL_NO_ERROR,"tracked raster and caller state queries are legal");
    return value;
}
void canonicalState()
{
    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_TRUE);glDepthRange(0.,1.);
    glEnable(GL_CULL_FACE);glCullFace(GL_BACK);glFrontFace(GL_CCW);
    glDisable(GL_BLEND);glDisable(GL_STENCIL_TEST);glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_CLAMP);glDisable(GL_RASTERIZER_DISCARD);
    for(unsigned plane=0;plane<8;++plane)glDisable(GL_CLIP_DISTANCE0+plane);
    glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glViewport(0,0,256,128);
    entry<PFNGLPROVOKINGVERTEXPROC>("glProvokingVertex")(GL_LAST_VERTEX_CONVENTION);
    entry<PFNGLCLIPCONTROLPROC>("glClipControl")(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE);
    const auto colorMask=entry<PFNGLCOLORMASKIPROC>("glColorMaski");
    for(GLuint target=0;target<4;++target)colorMask(target,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    entry<PFNGLACTIVETEXTUREPROC>("glActiveTexture")(GL_TEXTURE3);
    GLint targets=0,planes=0;glGetIntegerv(GL_MAX_DRAW_BUFFERS,&targets);glGetIntegerv(GL_MAX_CLIP_DISTANCES,&planes);
    require(targets>=4 && planes>=8,"actual context exposes every required MRT and clip state");
    require(glGetError()==GL_NO_ERROR,"canonical observer input state is error free");
}
struct Observation {firedodo_native::Id frame=91;firedodo_native::Extent extent{256,128};};
struct CaseResult
{
    const char* label="";
    GLenum requested=0;
    GLint profile=0,rawPolygon0=0,rawPolygon1=0;
    unsigned rawQueryWriteCount=0;
    bool accepted=false,statePreserved=false;
    std::string diagnostic;
};
CaseResult exercise(CaptureApi& api,GLuint program,const char* label,GLenum mode,bool expected)
{
    glPolygonMode(GL_FRONT_AND_BACK,mode);
    require(glGetError()==GL_NO_ERROR,"caller polygon mode set is legal");
    const auto before=readTrackedState(api);
    require(before.program==static_cast<GLint>(program) && (before.profile&GL_CONTEXT_CORE_PROFILE_BIT)!=0,
        "production observer sees the actual linked core program");
    require(before.polygon[0]==static_cast<GLint>(mode) && before.polygon[1]==-702,
        "real core polygon query reports one value and preserves untouched second slot");
    Observation source;std::string diagnostic="stale diagnostic must be cleared";
    const bool captured=firedodo_native::captureProbeEnvironmentRaster(api,program,&source,source.frame,&diagnostic);
    const auto after=readTrackedState(api);
    require(after==before,"production observer preserves all tracked raster state and caller bindings");
    require(captured==expected && diagnostic==(expected?std::string{}:std::string("polygon-fill")),
        "actual production observer accepts solid fill and rejects nonfill with exact diagnostic");
    std::cout<<"Observer case="<<label<<" polygon0="<<before.polygon[0]<<" polygon1="<<before.polygon[1]
        <<" result="<<captured<<" diagnostic="<<(diagnostic.empty()?"none":diagnostic)<<" trackedStatePreserved=1\n";
    return {label,mode,before.profile,before.polygon[0],before.polygon[1],
        static_cast<unsigned>(before.polygon[0]!=-701)+static_cast<unsigned>(before.polygon[1]!=-702),
        captured,after==before,diagnostic};
}
void report(const char* path,const HiddenCoreContext& context,const std::array<CaseResult,4>& cases)
{
    unsigned fill=0,line=0,point=0,preserved=0;
    for(const auto& item:cases)
    {
        if(item.requested==GL_FILL && item.accepted)++fill;
        if(item.requested==GL_LINE && !item.accepted && item.diagnostic=="polygon-fill")++line;
        if(item.requested==GL_POINT && !item.accepted && item.diagnostic=="polygon-fill")++point;
        if(item.statePreserved)++preserved;
    }
    require(fill==2 && line==1 && point==1 && preserved==4,"measured case totals match observer contract");
    std::ostringstream json;
    json<<"{\"schema\":\"firedodo-native-probe-environment-raster-core-gl-v1\",\"status\":\"pass\","
        "\"actualGLObserverExecuted\":true,\"cases\":"<<cases.size()<<",\"fillAccepted\":"<<fill
        <<",\"lineRejected\":"<<line<<",\"pointRejected\":"<<point<<",\"trackedStatePreserved\":"<<preserved
        <<",\"GLContexts\":1,\"GLDrawCalls\":0,\"imageReads\":0,\"imageUploads\":0,\"D3D12Executed\":false,"
        "\"liveViewerCaptureClaimed\":false,\"crossAPIPixelParityClaimed\":false,\"profileMask\":"<<context.profile
        <<",\"majorVersion\":"<<context.major<<",\"minorVersion\":"<<context.minor<<",\"observations\":[";
    for(std::size_t index=0;index<cases.size();++index)
    {
        const auto& item=cases[index];if(index)json<<',';
        // Labels and diagnostics are fixed test/production tokens validated above.
        json<<"{\"label\":\""<<item.label<<"\",\"requestedMode\":"<<item.requested
            <<",\"profileMask\":"<<item.profile<<",\"rawPolygon0\":"<<item.rawPolygon0
            <<",\"rawPolygon1\":"<<item.rawPolygon1<<",\"rawSecondSlotSentinel\":-702,\"rawQueryWriteCount\":"
            <<item.rawQueryWriteCount<<",\"accepted\":"<<(item.accepted?"true":"false")
            <<",\"statePreserved\":"<<(item.statePreserved?"true":"false")<<",\"diagnostic\":\""<<item.diagnostic<<"\"}";
    }
    json<<"]}\n";const auto bytes=json.str();
    require(bytes.size()<=64u*1024u,"actual observer report is bounded metadata only");
    const auto outputPath=std::filesystem::u8path(path);
    const HANDLE file=CreateFileW(outputPath.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(file!=INVALID_HANDLE_VALUE,"create new measured observer report without overwriting evidence");
    DWORD written=0;const BOOL success=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr);
    const BOOL closed=CloseHandle(file);
    require(success!=FALSE && written==bytes.size() && closed!=FALSE,"write complete measured observer report");
}
}

int main(int argc,char** argv)
{
    try
    {
        require(argc==3 && std::string(argv[1])=="--report","usage: test.exe --report new-report.json");
        HiddenCoreContext context;context.open();std::array<CaseResult,4> cases;
        {
            MinimalProgram shader;shader.create();CaptureApi api;canonicalState();
            cases[0]=exercise(api,shader.program,"fill-before",GL_FILL,true);
            cases[1]=exercise(api,shader.program,"line",GL_LINE,false);
            cases[2]=exercise(api,shader.program,"point",GL_POINT,false);
            cases[3]=exercise(api,shader.program,"fill-after",GL_FILL,true);
        }
        require(glGetError()==GL_NO_ERROR,"test shader cleanup leaves no GL errors");
        report(argv[2],context,cases);
        std::cout<<"Observer assertions="<<checks<<'\n';
        std::cout<<"PASS native probe environment raster real GL cases=4 fillAccepted=2 lineRejected=1 pointRejected=1 "
            "trackedStatePreserved=4 GLContexts=1 GLDrawCalls=0 imageReads=0 imageUploads=0 D3D12Executed=0 "
            "realGLObserverExecuted=1 liveViewerCaptureClaimed=0 crossAPIPixelParityClaimed=0\n";
        return 0;
    }
    catch(const std::exception& error)
    {std::cerr<<"FAIL native probe environment raster real GL: "<<error.what()<<'\n';return 1;}
}
