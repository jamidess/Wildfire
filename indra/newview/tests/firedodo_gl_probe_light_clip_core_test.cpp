// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Isolated real-GL clipping oracle for the production conservative light proof.
// It draws only its own canonical cube; no viewer scene or probe image is read.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "../firedodo_native_probe_light_clip.h"

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

namespace
{
using namespace firedodo_native;
constexpr GLsizei side=128;
unsigned checks=0;
void require(bool value,const char* message)
{++checks;if(!value)throw std::runtime_error(message);}
template<class T>T entry(const char* name)
{
    const auto value=wglGetProcAddress(name);
    require(value && value!=reinterpret_cast<PROC>(1) && value!=reinterpret_cast<PROC>(2) &&
        value!=reinterpret_cast<PROC>(3) && value!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(value);
}
struct HiddenCoreContext
{
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND window=nullptr;HDC dc=nullptr;HGLRC bootstrap=nullptr,core=nullptr;
    GLint major=0,minor=0,profile=0;bool registered=false;
    static constexpr const wchar_t* name=L"FiredodoProbeLightClipCoreTest";
    void open()
    {
        WNDCLASSW wc{};wc.style=CS_OWNDC;wc.lpfnWndProc=DefWindowProcW;wc.hInstance=instance;wc.lpszClassName=name;
        registered=RegisterClassW(&wc)!=0;require(registered,"register hidden GL window");
        window=CreateWindowW(name,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,instance,nullptr);
        require(window!=nullptr,"create hidden GL window");dc=GetDC(window);require(dc!=nullptr,"hidden GL device context");
        PIXELFORMATDESCRIPTOR pf{};pf.nSize=static_cast<WORD>(sizeof(pf));pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL;pf.iPixelType=PFD_TYPE_RGBA;pf.cColorBits=32;pf.cDepthBits=24;
        const int format=ChoosePixelFormat(dc,&pf);
        require(format!=0 && SetPixelFormat(dc,format,&pf)!=FALSE,"hidden GL pixel format");
        bootstrap=wglCreateContext(dc);require(bootstrap && wglMakeCurrent(dc,bootstrap),"bootstrap GL context");
        const auto create=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB");
        const int attributes[]{WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
            WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,0};
        core=create(dc,nullptr,attributes);require(core && wglMakeCurrent(dc,core),"actual GL4.6 core context");
        require(wglDeleteContext(bootstrap)!=FALSE,"delete temporary bootstrap context");bootstrap=nullptr;
        glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);glGetIntegerv(GL_CONTEXT_PROFILE_MASK,&profile);
        require((major>4 || (major==4 && minor>=6)) && (profile&GL_CONTEXT_CORE_PROFILE_BIT)!=0 &&
            (profile&GL_CONTEXT_COMPATIBILITY_PROFILE_BIT)==0,"actual context is requested core profile");
        require(IsWindowVisible(window)==FALSE,"test window remains invisible");
        std::cout<<"GL vendor: "<<glGetString(GL_VENDOR)<<"\nGL renderer: "<<glGetString(GL_RENDERER)
            <<"\nGL version: "<<glGetString(GL_VERSION)<<'\n';
        require(glGetError()==GL_NO_ERROR,"GL context identification is error free");
    }
    ~HiddenCoreContext()
    {
        wglMakeCurrent(nullptr,nullptr);if(core)wglDeleteContext(core);if(bootstrap)wglDeleteContext(bootstrap);
        if(dc && window)ReleaseDC(window,dc);if(window)DestroyWindow(window);if(registered)UnregisterClassW(name,instance);
    }
};

constexpr std::array<std::array<float,3>,8> vertices{{
    {{-1,-1,-1}},{{-1,-1,1}},{{-1,1,-1}},{{-1,1,1}},
    {{1,-1,-1}},{{1,-1,1}},{{1,1,-1}},{{1,1,1}}}};
// Exact llvieweroctree.cpp sOcclusionIndices / ll_create_cube_vb topology.
constexpr std::array<GLushort,64> indices{{
    7,6,2,3,1,5,4,6, 3,2,0,1,5,7,6,2,
    5,4,6,7,3,1,0,4, 1,0,4,5,7,3,2,0,
    6,0,2,3,7,5,4,0, 2,4,0,1,3,7,6,4,
    4,2,6,7,5,1,0,2, 0,6,4,5,1,3,2,6}};
constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
std::array<float,16> multiply(const std::array<float,16>& left,const std::array<float,16>& right)
{
    std::array<float,16> result{};
    for(unsigned col=0;col<4;++col)for(unsigned row=0;row<4;++row)for(unsigned at=0;at<4;++at)
        result[col*4+row]+=left[at*4+row]*right[col*4+at];
    return result;
}
std::string readShader(const char* path)
{
    std::ifstream stream(std::filesystem::u8path(path),std::ios::binary);
    require(bool(stream),"open actual stock pointLightV source");std::ostringstream data;data<<stream.rdbuf();
    const auto text=data.str();require(!text.empty() && text.size()<128u*1024u,"stock vertex shader is bounded text");
    require(text.find("vec3 p = position*size+center;")!=std::string::npos &&
        text.find("vec4 pos = modelview_projection_matrix * vec4(p.xyz, 1.0);")!=std::string::npos &&
        text.find("gl_Position = pos;")!=std::string::npos,"stock pointLightV exact transform anchors remain present");
    return "#version 460 core\n"+text;
}

struct GlObjects
{
    GLuint vertex=0,fragment=0,program=0,vao=0,vbo=0,ibo=0,fbo=0,color=0,query=0;
    GLint center=-1,size=-1,mvp=-1,view=-1;
    PFNGLDELETESHADERPROC deleteShader=entry<PFNGLDELETESHADERPROC>("glDeleteShader");
    PFNGLDELETEPROGRAMPROC deleteProgram=entry<PFNGLDELETEPROGRAMPROC>("glDeleteProgram");
    PFNGLUSEPROGRAMPROC useProgram=entry<PFNGLUSEPROGRAMPROC>("glUseProgram");
    PFNGLDELETEVERTEXARRAYSPROC deleteVertexArrays=entry<PFNGLDELETEVERTEXARRAYSPROC>("glDeleteVertexArrays");
    PFNGLDELETEBUFFERSPROC deleteBuffers=entry<PFNGLDELETEBUFFERSPROC>("glDeleteBuffers");
    PFNGLDELETEFRAMEBUFFERSPROC deleteFramebuffers=entry<PFNGLDELETEFRAMEBUFFERSPROC>("glDeleteFramebuffers");
    PFNGLDELETERENDERBUFFERSPROC deleteRenderbuffers=entry<PFNGLDELETERENDERBUFFERSPROC>("glDeleteRenderbuffers");
    PFNGLDELETEQUERIESPROC deleteQueries=entry<PFNGLDELETEQUERIESPROC>("glDeleteQueries");
    void create(const std::string& source)
    {
        const auto createShader=entry<PFNGLCREATESHADERPROC>("glCreateShader");
        const auto shaderSource=entry<PFNGLSHADERSOURCEPROC>("glShaderSource");
        const auto compileShader=entry<PFNGLCOMPILESHADERPROC>("glCompileShader");
        const auto shaderInteger=entry<PFNGLGETSHADERIVPROC>("glGetShaderiv");
        const auto shaderLog=entry<PFNGLGETSHADERINFOLOGPROC>("glGetShaderInfoLog");
        const auto compile=[&](GLenum type,const char* text,GLuint& output){
            output=createShader(type);require(output!=0,"allocate shader");shaderSource(output,1,&text,nullptr);compileShader(output);
            GLint ready=0;shaderInteger(output,GL_COMPILE_STATUS,&ready);
            if(!ready){char message[4096]{};shaderLog(output,static_cast<GLsizei>(sizeof(message)),nullptr,message);std::cerr<<message<<'\n';}
            require(ready!=0,"compile actual stock vertex or trivial fragment shader");
        };
        compile(GL_VERTEX_SHADER,source.c_str(),vertex);
        // Keep the original two varyings / modelview uniform live without
        // rejecting any of the finite authored vertices used by this oracle.
        compile(GL_FRAGMENT_SHADER,"#version 460 core\nin vec4 vary_fragcoord;in vec3 trans_center;"
            "layout(location=0)out vec4 color;void main(){if(any(isnan(vary_fragcoord))||any(isnan(trans_center)))discard;color=vec4(1.0);}\n",fragment);
        const auto createProgram=entry<PFNGLCREATEPROGRAMPROC>("glCreateProgram");
        const auto attach=entry<PFNGLATTACHSHADERPROC>("glAttachShader");
        const auto bindAttribute=entry<PFNGLBINDATTRIBLOCATIONPROC>("glBindAttribLocation");
        const auto link=entry<PFNGLLINKPROGRAMPROC>("glLinkProgram");
        const auto programInteger=entry<PFNGLGETPROGRAMIVPROC>("glGetProgramiv");
        const auto programLog=entry<PFNGLGETPROGRAMINFOLOGPROC>("glGetProgramInfoLog");
        program=createProgram();require(program!=0,"allocate linked program");attach(program,vertex);attach(program,fragment);
        bindAttribute(program,0,"position");link(program);GLint linked=0;programInteger(program,GL_LINK_STATUS,&linked);
        if(!linked){char message[4096]{};programLog(program,static_cast<GLsizei>(sizeof(message)),nullptr,message);std::cerr<<message<<'\n';}
        require(linked!=0,"link original vertex transform");useProgram(program);
        const auto location=entry<PFNGLGETUNIFORMLOCATIONPROC>("glGetUniformLocation");
        center=location(program,"center");size=location(program,"size");mvp=location(program,"modelview_projection_matrix");view=location(program,"modelview_matrix");
        require(center>=0 && size>=0 && mvp>=0 && view>=0,"all original linked transform uniforms remain live");
        entry<PFNGLGENVERTEXARRAYSPROC>("glGenVertexArrays")(1,&vao);entry<PFNGLBINDVERTEXARRAYPROC>("glBindVertexArray")(vao);
        const auto genBuffers=entry<PFNGLGENBUFFERSPROC>("glGenBuffers");const auto bindBuffer=entry<PFNGLBINDBUFFERPROC>("glBindBuffer");
        const auto bufferData=entry<PFNGLBUFFERDATAPROC>("glBufferData");genBuffers(1,&vbo);bindBuffer(GL_ARRAY_BUFFER,vbo);
        bufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(sizeof(vertices)),vertices.data(),GL_STATIC_DRAW);
        entry<PFNGLENABLEVERTEXATTRIBARRAYPROC>("glEnableVertexAttribArray")(0);
        entry<PFNGLVERTEXATTRIBPOINTERPROC>("glVertexAttribPointer")(0,3,GL_FLOAT,GL_FALSE,static_cast<GLsizei>(sizeof(vertices[0])),nullptr);
        genBuffers(1,&ibo);bindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo);
        bufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(sizeof(indices)),indices.data(),GL_STATIC_DRAW);
        entry<PFNGLGENFRAMEBUFFERSPROC>("glGenFramebuffers")(1,&fbo);entry<PFNGLBINDFRAMEBUFFERPROC>("glBindFramebuffer")(GL_FRAMEBUFFER,fbo);
        entry<PFNGLGENRENDERBUFFERSPROC>("glGenRenderbuffers")(1,&color);entry<PFNGLBINDRENDERBUFFERPROC>("glBindRenderbuffer")(GL_RENDERBUFFER,color);
        entry<PFNGLRENDERBUFFERSTORAGEPROC>("glRenderbufferStorage")(GL_RENDERBUFFER,GL_RGBA8,side,side);
        entry<PFNGLFRAMEBUFFERRENDERBUFFERPROC>("glFramebufferRenderbuffer")(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,color);
        require(entry<PFNGLCHECKFRAMEBUFFERSTATUSPROC>("glCheckFramebufferStatus")(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
            "private offscreen framebuffer is complete");
        glDrawBuffer(GL_COLOR_ATTACHMENT0);entry<PFNGLGENQUERIESPROC>("glGenQueries")(1,&query);
        require(vao && vbo && ibo && fbo && color && query,"all private raster/query resources allocated");
        glViewport(0,0,side,side);glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);glDisable(GL_BLEND);glDisable(GL_STENCIL_TEST);glDisable(GL_MULTISAMPLE);
        glDisable(GL_RASTERIZER_DISCARD);glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);glDisable(GL_SAMPLE_COVERAGE);
        glDisable(GL_SAMPLE_MASK);glDisable(GL_POLYGON_OFFSET_FILL);glDisable(GL_COLOR_LOGIC_OP);
        for(unsigned plane=0;plane<8;++plane)glDisable(GL_CLIP_DISTANCE0+plane);
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        require(glGetError()==GL_NO_ERROR,"canonical offscreen raster setup is error free");
    }
    ~GlObjects()
    {
        useProgram(0);if(query)deleteQueries(1,&query);if(fbo)deleteFramebuffers(1,&fbo);
        if(color)deleteRenderbuffers(1,&color);if(vao)deleteVertexArrays(1,&vao);
        if(vbo)deleteBuffers(1,&vbo);if(ibo)deleteBuffers(1,&ibo);
        if(program)deleteProgram(program);if(vertex)deleteShader(vertex);if(fragment)deleteShader(fragment);
    }
};

struct Case
{
    std::string label;
    std::array<float,3> center{};float size=.25f;
    std::array<float,16> mvp=identity,view=identity;
    std::array<float,3> camera{};
    ProbeLightClipDepth depth=ProbeLightClipDepth::NegativeOneToOne;
    bool clamp=false,empty=false;int samples=-1;unsigned plane=0;
    ProbeLightClipKind kind=ProbeLightClipKind::PointBox;
};
std::vector<Case> cases()
{
    std::vector<Case> result;
    const char* names[]{"left","right","bottom","top","near","far"};
    for(unsigned plane=0;plane<6;++plane)
    {
        Case value;value.center[plane/2]=(plane%2?1.f:-1.f)*2.f;value.empty=true;value.samples=0;value.plane=plane;
        value.label=std::string("outside-")+names[plane];value.kind=plane%2?ProbeLightClipKind::SpotBox:ProbeLightClipKind::PointBox;result.push_back(value);
    }
    for(unsigned plane=0;plane<6;++plane)
    {
        Case value;value.center[plane/2]=(plane%2?1.f:-1.f)*1.25f;
        value.label=std::string("touch-")+names[plane];result.push_back(value);
    }
    for(unsigned plane=0;plane<6;++plane)
    {
        Case value;value.center[plane/2]=(plane%2?1.f:-1.f)*1.125f;value.samples=1;
        value.label=std::string("partial-")+names[plane];result.push_back(value);
    }
    {Case value;value.label="camera-inside-control";value.size=.5f;value.samples=1;result.push_back(value);}
    for(unsigned plane=4;plane<6;++plane)
    {Case value;value.label=std::string("depth-clamp-")+names[plane];value.center[2]=(plane==4?-2.f:2.f);value.clamp=true;value.samples=1;result.push_back(value);}
    for(unsigned plane=0;plane<2;++plane)
    {Case value;value.label=std::string("depth-clamp-")+names[plane];value.center[0]=(plane?2.f:-2.f);value.clamp=true;value.empty=true;value.samples=0;value.plane=plane;result.push_back(value);}
    const auto zero=[&](const char* label,float z,float radius,bool clamp,bool empty,int samples,unsigned plane){
        Case value;value.label=label;value.center[2]=z;value.size=radius;value.depth=ProbeLightClipDepth::ZeroToOne;
        value.clamp=clamp;value.empty=empty;value.samples=samples;value.plane=plane;result.push_back(value);
    };
    zero("zero-to-one-outside-near",-.75f,.125f,false,true,0,4);
    zero("zero-to-one-outside-far",1.5f,.125f,false,true,0,5);
    // Use a real perspective near plane here: the former identity-clip cube
    // straddled the eye, whose selected stock front fan can have zero area
    // after clipping. This camera is outside the partially clipped box.
    zero("zero-to-one-partial-near",-1.125f,.25f,false,false,1,0);
    result.back().mvp={{1,0,0,0,0,1,0,0,0,0,-16.f/15.f,-1,0,0,-16.f/15.f,0}};
    zero("zero-to-one-touch-near",-.125f,.125f,false,false,-1,0);
    zero("zero-to-one-inside",.5f,.25f,false,false,1,0);
    zero("zero-to-one-depth-clamp-near",-.75f,.125f,true,false,1,0);
    const std::array<float,16> view{{0,1,0,0,-1,0,0,0,0,0,1,0,.25f,-.5f,0,1}};
    const std::array<float,16> projection{{1,0,0,0,0,1,0,0,0,0,-17.f/15.f,-1,0,0,-32.f/15.f,0}};
    const auto perspective=[&](const char* label,std::array<float,3> center,float radius,bool clamp,bool empty,int samples,unsigned plane){
        Case value;value.label=label;value.center=center;value.size=radius;value.view=view;value.mvp=multiply(projection,view);
        value.camera={{.5f,.25f,0}};value.clamp=clamp;value.empty=empty;value.samples=samples;value.plane=plane;result.push_back(value);
    };
    perspective("perspective-outside-near",{{.5f,.25f,-.25f}},.125f,false,true,0,4);
    perspective("perspective-outside-far",{{.5f,.25f,-32}},1,false,true,0,5);
    perspective("perspective-visible",{{.5f,.25f,-4}},.5f,false,false,1,0);
    perspective("perspective-partial-near",{{.5f,.25f,-1.125f}},.25f,false,false,1,0);
    perspective("perspective-depth-clamp-far",{{.5f,.25f,-32}},1,true,false,1,0);
    perspective("perspective-outside-left",{{.5f,20.25f,-4}},.25f,false,true,0,0);
    perspective("perspective-outside-right",{{.5f,-19.75f,-4}},.25f,false,true,0,1);
    perspective("perspective-outside-bottom",{{-19.5f,.25f,-4}},.25f,false,true,0,2);
    perspective("perspective-outside-top",{{20.5f,.25f,-4}},.25f,false,true,0,3);
    for(unsigned fan=0;fan<8;++fan)
    {
        Case value;value.label="visible-stock-fan-"+std::to_string(fan);value.size=.125f;value.samples=1;
        for(unsigned axis=0;axis<3;++axis)value.center[axis]=(fan&(1u<<axis))?.25f:-.25f;
        value.kind=fan%2?ProbeLightClipKind::SpotBox:ProbeLightClipKind::PointBox;result.push_back(value);
    }
    require(result.size()==46,"bounded deliberate clipping case inventory");return result;
}
struct Result
{
    Case input;bool empty=false,samples=false;unsigned plane=0,fan=0;
    bool linkedInputsMatched=false;std::string diagnostic;
};
Result exercise(GlObjects& gl,const Case& value)
{
    const auto uniform3=entry<PFNGLUNIFORM3FVPROC>("glUniform3fv");const auto uniform1=entry<PFNGLUNIFORM1FPROC>("glUniform1f");
    const auto uniformMatrix=entry<PFNGLUNIFORMMATRIX4FVPROC>("glUniformMatrix4fv");
    uniform3(gl.center,1,value.center.data());uniform1(gl.size,value.size);
    uniformMatrix(gl.mvp,1,GL_FALSE,value.mvp.data());uniformMatrix(gl.view,1,GL_FALSE,value.view.data());
    if(value.clamp)glEnable(GL_DEPTH_CLAMP);else glDisable(GL_DEPTH_CLAMP);
    entry<PFNGLCLIPCONTROLPROC>("glClipControl")(GL_LOWER_LEFT,value.depth==ProbeLightClipDepth::ZeroToOne?GL_ZERO_TO_ONE:GL_NEGATIVE_ONE_TO_ONE);
    // Build the production proof from the actual linked values and actual
    // private VB, rather than passing the authored intended values directly.
    ProbeLightClipProof proof;proof.frame=75;proof.extent={side,side};proof.kind=value.kind;
    const auto uniform=entry<PFNGLGETUNIFORMFVPROC>("glGetUniformfv");uniform(gl.program,gl.center,proof.center.data());
    uniform(gl.program,gl.size,&proof.size);uniform(gl.program,gl.mvp,proof.modelViewProjectionGL.data());
    entry<PFNGLGETBUFFERSUBDATAPROC>("glGetBufferSubData")(GL_ARRAY_BUFFER,0,static_cast<GLsizeiptr>(sizeof(proof.positions)),proof.positions.data());
    GLint depth=0;glGetIntegerv(GL_CLIP_DEPTH_MODE,&depth);proof.depthMode=depth==GL_ZERO_TO_ONE?ProbeLightClipDepth::ZeroToOne:ProbeLightClipDepth::NegativeOneToOne;
    proof.depthClamp=glIsEnabled(GL_DEPTH_CLAMP)!=GL_FALSE;
    const bool matched=proof.center==value.center && proof.size==value.size && proof.modelViewProjectionGL==value.mvp &&
        proof.positions==vertices && proof.depthMode==value.depth && proof.depthClamp==value.clamp;
    require(matched,"actual linked/VB/clip values exactly match the case being drawn");
    std::string diagnostic;unsigned plane=0;
    const bool empty=probeLightClipProvenEmpty(proof,proof.frame,proof.extent,&diagnostic,&plane);
    require(empty==value.empty,"production conservative classifier agrees with authored finite case");
    require(!empty || plane==value.plane,"empty proof names the actual separated clip plane");
    unsigned fan=0;for(unsigned axis=0;axis<3;++axis)if(proof.center[axis]>value.camera[axis])fan|=1u<<axis;
    // Same triangle-fan primitive/count and exact camera-selected index range
    // as actual outside-box point/spot draws. Inside is a conservative control;
    // the production fullscreen route is deliberately not discharged.
    entry<PFNGLBEGINQUERYPROC>("glBeginQuery")(GL_ANY_SAMPLES_PASSED,gl.query);
    glDrawElements(GL_TRIANGLE_FAN,8,GL_UNSIGNED_SHORT,reinterpret_cast<const void*>(std::uintptr_t(fan*8*sizeof(GLushort))));
    entry<PFNGLENDQUERYPROC>("glEndQuery")(GL_ANY_SAMPLES_PASSED);glFlush();
    const auto query=entry<PFNGLGETQUERYOBJECTUIVPROC>("glGetQueryObjectuiv");GLuint available=0;
    const auto started=GetTickCount64();
    while(!available && GetTickCount64()-started<10000){query(gl.query,GL_QUERY_RESULT_AVAILABLE,&available);if(!available)Sleep(1);}
    require(available!=0,"actual fragment query retires within bounded standalone timeout");
    GLuint samples=0;query(gl.query,GL_QUERY_RESULT,&samples);require(samples<=1,"boolean fragment query returns a legal value");
    require(!empty || samples==0,"every production no-fragment proof has zero actual GL fragments");
    if(value.samples>=0)require(samples==static_cast<GLuint>(value.samples),"visible and separated controls discriminate actual GPU clipping");
    require(glGetError()==GL_NO_ERROR,"case observes error-free real GL clipping/query operations");
    std::cout<<"Clip case="<<value.label<<" kind="<<static_cast<unsigned>(value.kind)<<" fan="<<fan
        <<" depthClamp="<<value.clamp<<" zeroToOne="<<(value.depth==ProbeLightClipDepth::ZeroToOne)
        <<" provenEmpty="<<empty<<" anySamples="<<samples<<" diagnostic="<<diagnostic<<'\n';
    return {value,empty,samples!=0,plane,fan,matched,diagnostic};
}
void report(const char* path,const HiddenCoreContext& context,const std::vector<Result>& results)
{
    unsigned empty=0,visible=0,touch=0,clamp=0,zero=0,perspective=0,fanMask=0;
    for(const auto& value:results)
    {
        if(value.empty)++empty;if(value.samples)++visible;if(value.input.samples<0)++touch;
        if(value.input.clamp)++clamp;if(value.input.depth==ProbeLightClipDepth::ZeroToOne)++zero;
        if(value.input.view!=identity)++perspective;if(value.input.label.rfind("visible-stock-fan-",0)==0)fanMask|=1u<<value.fan;
    }
    require(empty==16 && touch==7 && clamp==6 && zero==6 && perspective==9 && fanMask==255,
        "measured inventory proves all planes, uncertainty controls, clip conventions, perspective and eight fans");
    std::ostringstream json;json<<"{\"schema\":\"firedodo-native-probe-light-clip-core-gl-v1\",\"status\":\"pass\","
        "\"productionClassifierExecuted\":true,\"actualStockVertexShaderExecuted\":true,\"GLContexts\":1,\"GLDrawCalls\":"<<results.size()
        <<",\"occlusionQueries\":"<<results.size()<<",\"cases\":"<<results.size()<<",\"provenEmpty\":"<<empty<<",\"actualVisible\":"<<visible
        <<",\"tangentControls\":"<<touch<<",\"depthClampControls\":"<<clamp<<",\"zeroToOneControls\":"<<zero<<",\"nonidentityPerspectiveControls\":"<<perspective
        <<",\"stockFanMask\":"<<fanMask<<",\"imageReads\":0,\"sceneImageImports\":0,\"probeImageImports\":0,\"D3D12Executed\":false,"
        "\"liveViewerCaptureClaimed\":false,\"crossAPIPixelParityClaimed\":false,\"localLightShadingClaimed\":false,"
        "\"majorVersion\":"<<context.major<<",\"minorVersion\":"<<context.minor<<",\"profileMask\":"<<context.profile<<",\"observations\":[";
    for(std::size_t at=0;at<results.size();++at)
    {
        if(at)json<<',';const auto& value=results[at];
        json<<"{\"label\":\""<<value.input.label<<"\",\"kind\":"<<static_cast<unsigned>(value.input.kind)<<",\"fan\":"<<value.fan
            <<",\"provenEmpty\":"<<(value.empty?"true":"false")<<",\"anySamples\":"<<(value.samples?"true":"false")
            <<",\"linkedInputsMatched\":"<<(value.linkedInputsMatched?"true":"false")<<",\"depthClamp\":"<<(value.input.clamp?"true":"false")
            <<",\"zeroToOne\":"<<(value.input.depth==ProbeLightClipDepth::ZeroToOne?"true":"false")<<",\"diagnostic\":\""<<value.diagnostic<<"\"}";
    }
    json<<"]}\n";const auto bytes=json.str();require(bytes.size()<128u*1024u,"only bounded measured query metadata is exported");
    const auto output=std::filesystem::u8path(path);
    const HANDLE file=CreateFileW(output.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(file!=INVALID_HANDLE_VALUE,"create-only measured GL report");DWORD written=0;
    const BOOL success=WriteFile(file,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr);const BOOL closed=CloseHandle(file);
    require(success!=FALSE && written==bytes.size() && closed!=FALSE,"write complete bounded query report");
}
}
int main(int argc,char** argv)
{
    try
    {
        require(argc==5 && std::string(argv[1])=="--shader" && std::string(argv[3])=="--report",
            "usage: test.exe --shader actual-pointLightV.glsl --report new-report.json");
        HiddenCoreContext context;context.open();const auto source=readShader(argv[2]);std::vector<Result> results;
        {GlObjects objects;objects.create(source);for(const auto& value:cases())results.push_back(exercise(objects,value));}
        require(glGetError()==GL_NO_ERROR,"private GL resource cleanup is error free");report(argv[4],context,results);
        std::cout<<"PASS real GL conservative light clipping cases="<<results.size()<<" assertions="<<checks
            <<" GLContexts=1 GLDrawCalls="<<results.size()<<" imageReads=0 D3D12Executed=0 localLightShadingClaimed=0\n";return 0;
    }
    catch(const std::exception& error){std::cerr<<"FAIL real GL conservative light clipping: "<<error.what()<<'\n';return 1;}
}
