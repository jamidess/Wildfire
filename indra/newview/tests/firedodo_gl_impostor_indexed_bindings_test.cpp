// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// This fixture executes the production indexed selector/sampler observer. It
// does not substitute for the LL-dependent ownership, matrix or raster proof.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include "../firedodo_gl_impostor_indexed_bindings.h"
#include "../firedodo_gl_sky_texture_capture.h"
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>

#pragma comment(lib,"opengl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

namespace indexed_bindings_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool value,const std::string& label)
{ ++checks; if(!value) throw std::runtime_error(label); }
static bool empty(const ImpostorIndexedBindings& value)
{ return value.images==std::array<std::uint32_t,2>{} && value.samplers==std::array<std::uint32_t,2>{} && value.units==std::array<int,2>{{-1,-1}}; }

struct Mock
{
    struct Uniform {std::string name; int size=1; std::uint32_t type=0x8b5e;};
    int active=0x84cb,current=41,linked=1,capacity=32,limit=16,selector=4;
    std::uint32_t error=0;
    bool failBinding=false,failRestore=false;
    std::vector<Uniform> uniforms{{"tex0"},{"tex1"}};
    std::array<int,2> units{{7,3}};
    std::map<int,int> images{{7,301},{3,302},{0,901},{1,902}},samplers{{7,17},{3,19}};
    std::map<std::uint32_t,int> attributes{{0x8622,1},{0x889f,101},{0x8623,1},{0x8625,0x1405},
        {0x8624,16},{0x886a,0},{0x88fd,1},{0x88fe,0}};
    std::uintptr_t pointer=12;
    unsigned changes=0;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
    std::function<void(std::uint32_t,std::uint32_t,int,int*,int*,std::uint32_t*,char*)> glGetActiveUniform;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation,glGetAttribLocation;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,std::uint32_t,int*)> glGetVertexAttribiv;
    std::function<void(std::uint32_t,std::uint32_t,void**)> glGetVertexAttribPointerv;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<std::uint32_t()> glGetError;
    Mock() {
        glGetIntegerv=[this](std::uint32_t name,int* value) {
            if(name==0x8b8d) *value=current;
            else if(name==0x84e0) *value=active;
            else if(name==0x8b4d) *value=limit;
            else if(name==0x8069 || name==0x8919) {
                *value=(name==0x8069?images:samplers)[active-0x84c0];
                if(failBinding && active==0x84c3) error=0x502;
            } else error=0x500;
        };
        glGetProgramiv=[this](std::uint32_t,std::uint32_t name,int* value) {
            *value=name==0x8b82?linked:name==0x8b86?static_cast<int>(uniforms.size()):capacity;
        };
        glGetActiveUniform=[this](std::uint32_t,std::uint32_t at,int room,int* length,int* size,std::uint32_t* type,char* name) {
            const auto& u=uniforms.at(at); *length=static_cast<int>(u.name.size()); *size=u.size; *type=u.type;
            if(*length<room) std::memcpy(name,u.name.c_str(),u.name.size()+1);
        };
        glGetUniformLocation=[](std::uint32_t,const char* name){return std::strcmp(name,"tex0")==0?6:std::strcmp(name,"tex1")==0?8:-1;};
        glGetUniformiv=[this](std::uint32_t,int location,int* value){*value=units.at(location==6?0:1);};
        glGetAttribLocation=[this](std::uint32_t,const char*){return selector;};
        glGetVertexAttribiv=[this](std::uint32_t,std::uint32_t name,int* value){*value=attributes.at(name);};
        glGetVertexAttribPointerv=[this](std::uint32_t,std::uint32_t,void** value){*value=reinterpret_cast<void*>(pointer);};
        glActiveTexture=[this](std::uint32_t unit){++changes; active=static_cast<int>(unit); if(failRestore&&unit==0x84cbu) error=0x502;};
        glGetError=[this](){const auto result=error; error=0; return result;};
    }
};
static const ImpostorIndexedSelectorLayout layout{101,16,12};
static const std::array<std::uint32_t,2> expected{{301,302}};
static void cpu()
{
    Mock api; ImpostorIndexedBindings result; std::string diagnostic;
    check(captureImpostorIndexedBindings(api,41,layout,expected,result,diagnostic),"production helper observes two linked sampler2D bindings");
    check(result.images==expected&&result.samplers==std::array<std::uint32_t,2>{{17,19}}&&
        result.units==std::array<int,2>{{7,3}}&&api.active==0x84cb&&diagnostic.empty(),
        "shuffled uniform units and distinct effective samplers are retained; active selector restored");
    check(api.images.at(0)==901&&api.images.at(1)==902&&api.changes==3,"slot numbers do not select decoy units or mutate bound images");
    api.samplers[7]=api.samplers[3]=0;
    check(captureImpostorIndexedBindings(api,41,layout,expected,result,diagnostic)&&result.samplers==std::array<std::uint32_t,2>{},
        "default sampler state remains explicitly zero");
    const auto reject=[&](const std::function<void(Mock&)>& mutation,const char* label) {
        Mock bad; mutation(bad); const int original=bad.active;
        ImpostorIndexedBindings rejected; rejected.images={{999,999}}; rejected.samplers={{999,999}}; rejected.units={{9,9}};
        check(!captureImpostorIndexedBindings(bad,41,layout,expected,rejected,diagnostic)&&empty(rejected)&&
            !diagnostic.empty()&&bad.active==original,label);
    };
    reject([](Mock& m){m.current=42;},"foreign current program cannot supply linked state");
    reject([](Mock& m){m.linked=0;},"unlinked shader fails closed");
    reject([](Mock& m){m.uniforms.pop_back();},"both active scalar sampler uniforms are mandatory");
    reject([](Mock& m){m.uniforms[1].name="diffuseMap";},"nonindexed sampler spelling cannot fill slot1");
    reject([](Mock& m){m.uniforms[0].name="tex0[0]";m.uniforms[0].size=2;},"sampler array cannot masquerade as scalar tex0");
    reject([](Mock& m){m.uniforms[1].type=0x8b60;},"cube sampler cannot substitute for sampler2D");
    reject([](Mock& m){m.uniforms[1].size=2;},"wrong scalar uniform size rejects");
    reject([](Mock& m){m.uniforms.push_back({"tex0"});},"duplicate reflection entry rejects");
    reject([](Mock& m){m.capacity=4097;},"unbounded reflection capacity rejects");
    reject([](Mock& m){m.capacity=1;},"truncated active uniform name rejects");
    reject([](Mock& m){m.selector=-1;},"optimized-away integer selector cannot use legacy exception");
    for(const auto& field:std::array<std::pair<std::uint32_t,int>,8>{{{0x8622,0},{0x889f,102},{0x8623,2},
        {0x8625,0x1406},{0x8624,4},{0x886a,1},{0x88fd,0},{0x88fe,1}}})
        reject([&](Mock& m){m.attributes[field.first]=field.second;},"integer selector array type/owner/stride/normalization/instancing must match exactly");
    reject([](Mock& m){m.pointer=16;},"selector byte offset is frozen");
    reject([](Mock& m){m.units[1]=16;},"uniform unit at maximum refuses");
    reject([](Mock& m){m.units[0]=-1;},"negative linked unit refuses");
    reject([](Mock& m){m.units[1]=7;},"sampler alias cannot hide a distinct expected image");
    reject([](Mock& m){m.images[7]=302;m.images[3]=301;},"swapped palette images reject without remapping selectors");
    reject([](Mock& m){m.images[3]=0;},"selected absent image cannot be sparse");
    reject([](Mock& m){m.samplers[3]=-1;},"invalid effective sampler name rejects");
    reject([](Mock& m){m.failBinding=true;},"second binding query error clears both slots and restores active unit");
    reject([](Mock& m){m.failRestore=true;},"restoration error prevents otherwise complete publication");
    for(unsigned entry=0;entry<10;++entry) reject([&](Mock& m) {
        switch(entry) {
        case 0:m.glGetIntegerv={};break; case 1:m.glGetProgramiv={};break; case 2:m.glGetActiveUniform={};break;
        case 3:m.glGetUniformLocation={};break; case 4:m.glGetUniformiv={};break; case 5:m.glGetAttribLocation={};break;
        case 6:m.glGetVertexAttribiv={};break; case 7:m.glGetVertexAttribPointerv={};break;
        case 8:m.glActiveTexture={};break; default:m.glGetError={};break;
        }
    },"missing required binding/reflection entry point rejects before mutation");
    for(unsigned invalid=0;invalid<6;++invalid) {
        Mock bad; auto wanted=expected; auto selected=layout; std::uint32_t program=41;
        if(invalid==0) program=0; else if(invalid==1) selected.buffer=0; else if(invalid==2) selected.stride=0;
        else if(invalid==3) wanted[0]=0; else if(invalid==4) wanted[1]=0; else wanted[1]=wanted[0];
        check(!captureImpostorIndexedBindings(bad,program,selected,wanted,result,diagnostic)&&empty(result)&&bad.changes==0,
            "malformed explicit expected palette/layout cannot query or rewrite active unit");
    }
    std::cout<<"[PASS] Indexed production binding observer CPU="<<checks<<" GLContexts=0\n";
}

template<class T> static T entry(const char* name)
{
    const auto value=wglGetProcAddress(name);
    check(value&&value!=reinterpret_cast<PROC>(1)&&value!=reinterpret_cast<PROC>(2)&&
        value!=reinterpret_cast<PROC>(3)&&value!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(value);
}
static unsigned debugErrors=0;
static void APIENTRY debug(GLenum,GLenum type,GLuint,GLenum,GLsizei,const GLchar* text,const void*)
{ if(type==GL_DEBUG_TYPE_ERROR) {++debugErrors; std::cerr<<text<<'\n';} }
struct Context
{
    HWND window=nullptr; HDC dc=nullptr; HGLRC core=nullptr;
    Context() {
        WNDCLASSW wc={}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoIndexedBindingObserverTest";
        check(RegisterClassW(&wc)!=0,"register hidden GL test");
        window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,16,16,nullptr,nullptr,wc.hInstance,nullptr);
        check(window!=nullptr,"create hidden GL test"); dc=GetDC(window);
        PIXELFORMATDESCRIPTOR pixel={}; pixel.nSize=sizeof(pixel); pixel.nVersion=1;
        pixel.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pixel.iPixelType=PFD_TYPE_RGBA; pixel.cColorBits=32;
        const int format=ChoosePixelFormat(dc,&pixel); check(format&&SetPixelFormat(dc,format,&pixel),"set GL format");
        const HGLRC bootstrap=wglCreateContext(dc); check(bootstrap&&wglMakeCurrent(dc,bootstrap),"bootstrap GL");
        const int attrs[]={WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
            WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,WGL_CONTEXT_FLAGS_ARB,WGL_CONTEXT_DEBUG_BIT_ARB,0};
        core=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB")(dc,nullptr,attrs);
        check(core&&wglMakeCurrent(dc,core),"actual GL4.6 core"); wglDeleteContext(bootstrap);
        entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(debug,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    }
    ~Context() {
        wglMakeCurrent(nullptr,nullptr); wglDeleteContext(core); ReleaseDC(window,dc); DestroyWindow(window);
        UnregisterClassW(L"FiredodoIndexedBindingObserverTest",GetModuleHandleW(nullptr));
    }
};
struct Api
{
#define LOAD(type,name) type name=entry<type>(#name);
    LOAD(PFNGLGETPROGRAMIVPROC,glGetProgramiv)
    LOAD(PFNGLGETACTIVEUNIFORMPROC,glGetActiveUniform)
    LOAD(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation)
    LOAD(PFNGLGETUNIFORMIVPROC,glGetUniformiv)
    LOAD(PFNGLGETATTRIBLOCATIONPROC,glGetAttribLocation)
    LOAD(PFNGLGETVERTEXATTRIBIVPROC,glGetVertexAttribiv)
    LOAD(PFNGLGETVERTEXATTRIBPOINTERVPROC,glGetVertexAttribPointerv)
    LOAD(PFNGLACTIVETEXTUREPROC,glActiveTexture)
    LOAD(PFNGLGENBUFFERSPROC,glGenBuffers)
    LOAD(PFNGLBINDBUFFERPROC,glBindBuffer)
    LOAD(PFNGLBUFFERDATAPROC,glBufferData)
    LOAD(PFNGLDELETEBUFFERSPROC,glDeleteBuffers)
    LOAD(PFNGLGENVERTEXARRAYSPROC,glGenVertexArrays)
    LOAD(PFNGLBINDVERTEXARRAYPROC,glBindVertexArray)
    LOAD(PFNGLDELETEVERTEXARRAYSPROC,glDeleteVertexArrays)
    LOAD(PFNGLVERTEXATTRIBIPOINTERPROC,glVertexAttribIPointer)
    LOAD(PFNGLVERTEXATTRIBPOINTERPROC,glVertexAttribPointer)
    LOAD(PFNGLENABLEVERTEXATTRIBARRAYPROC,glEnableVertexAttribArray)
    LOAD(PFNGLDISABLEVERTEXATTRIBARRAYPROC,glDisableVertexAttribArray)
    LOAD(PFNGLVERTEXATTRIBDIVISORPROC,glVertexAttribDivisor)
    LOAD(PFNGLCREATESHADERPROC,glCreateShader)
    LOAD(PFNGLSHADERSOURCEPROC,glShaderSource)
    LOAD(PFNGLCOMPILESHADERPROC,glCompileShader)
    LOAD(PFNGLGETSHADERIVPROC,glGetShaderiv)
    LOAD(PFNGLDELETESHADERPROC,glDeleteShader)
    LOAD(PFNGLCREATEPROGRAMPROC,glCreateProgram)
    LOAD(PFNGLATTACHSHADERPROC,glAttachShader)
    LOAD(PFNGLBINDATTRIBLOCATIONPROC,glBindAttribLocation)
    LOAD(PFNGLLINKPROGRAMPROC,glLinkProgram)
    LOAD(PFNGLUSEPROGRAMPROC,glUseProgram)
    LOAD(PFNGLDELETEPROGRAMPROC,glDeleteProgram)
    LOAD(PFNGLUNIFORM1IPROC,glUniform1i)
    LOAD(PFNGLGENSAMPLERSPROC,glGenSamplers)
    LOAD(PFNGLBINDSAMPLERPROC,glBindSampler)
    LOAD(PFNGLSAMPLERPARAMETERIPROC,glSamplerParameteri)
    LOAD(PFNGLDELETESAMPLERSPROC,glDeleteSamplers)
    LOAD(PFNGLGETTEXTUREIMAGEPROC,glGetTextureImage)
    LOAD(PFNGLGETTEXTUREPARAMETERIVPROC,glGetTextureParameteriv)
    LOAD(PFNGLGETTEXTUREPARAMETERFVPROC,glGetTextureParameterfv)
    LOAD(PFNGLGETTEXTURELEVELPARAMETERIVPROC,glGetTextureLevelParameteriv)
#undef LOAD
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    decltype(&::glGetError) glGetError=&::glGetError;
};
static GLuint program(Api& api,bool indexed=true)
{
    const char* vs="#version 460 core\nlayout(location=0) in vec3 position; void passTextureIndex();"
        "void main(){gl_Position=vec4(position,1);passTextureIndex();}";
    const char* fs=indexed?"#version 460 core\nflat in int vary_texture_index; uniform sampler2D tex0,tex1; out vec4 color;"
        "void main(){color=vary_texture_index==0?texture(tex0,vec2(.5)):texture(tex1,vec2(.5));}":
        "#version 460 core\nuniform sampler2D tex0; out vec4 color; void main(){color=texture(tex0,vec2(.5));}";
    const GLuint result=api.glCreateProgram();
    const auto attach=[&](GLenum type,const char* source) {
        const GLuint shader=api.glCreateShader(type); api.glShaderSource(shader,1,&source,nullptr); api.glCompileShader(shader);
        GLint okay=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&okay); check(okay!=0,"compile binding test program");
        api.glAttachShader(result,shader); api.glDeleteShader(shader);
    };
    std::ifstream input("indra/newview/app_settings/shaders/class1/objects/indexedTextureV.glsl");
    check(input.good(),"read unchanged stock indexedTextureV provider");
    const std::string provider="#version 460 core\n"+std::string((std::istreambuf_iterator<char>(input)),{});
    attach(GL_VERTEX_SHADER,provider.c_str()); attach(GL_VERTEX_SHADER,vs); attach(GL_FRAGMENT_SHADER,fs);
    api.glBindAttribLocation(result,4,"texture_index"); api.glLinkProgram(result);
    GLint okay=0; api.glGetProgramiv(result,GL_LINK_STATUS,&okay); check(okay!=0,"link binding test program"); return result;
}
static void linked()
{
    const unsigned cpuChecks=checks; Context context; Api api;
    const GLuint indexed=program(api),legacy=program(api,false); api.glUseProgram(indexed);
    GLuint vao=0,buffer=0,images[4]={},samplers[2]={};
    api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&buffer); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
    struct Vertex {float position[3]; std::uint32_t selector;};
    constexpr GLsizei stride=static_cast<GLsizei>(sizeof(Vertex));
    const Vertex vertices[]={{{-1,-1,0},0},{{1,-1,0},1},{{0,1,0},1}};
    api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STATIC_DRAW);
    api.glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,stride,nullptr); api.glEnableVertexAttribArray(0);
    const auto integer=[&](){api.glVertexAttribIPointer(4,1,GL_UNSIGNED_INT,stride,reinterpret_cast<void*>(12));};
    integer(); api.glEnableVertexAttribArray(4);
    glGenTextures(4,images);
    const int units[]={7,3,0,1};
    for(unsigned slot=0;slot<4;++slot) {
        api.glActiveTexture(GL_TEXTURE0+units[slot]); glBindTexture(GL_TEXTURE_2D,images[slot]);
        const unsigned char rgba[]={static_cast<unsigned char>(slot==0?251:17),static_cast<unsigned char>(slot==1?239:29),61,255};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    }
    api.glUniform1i(api.glGetUniformLocation(indexed,"tex0"),7); api.glUniform1i(api.glGetUniformLocation(indexed,"tex1"),3);
    const ImpostorIndexedSelectorLayout selected{buffer,stride,12};
    const std::array<std::uint32_t,2> wanted{{images[0],images[1]}};
    ImpostorIndexedBindings observed; std::string diagnostic;
    const auto capture=[&](){api.glActiveTexture(GL_TEXTURE11); return captureImpostorIndexedBindings(api,indexed,selected,wanted,observed,diagnostic);};
    const auto restored=[&](){GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active); return active==GL_TEXTURE11;};
    check(capture()&&observed.images==wanted&&observed.units==std::array<int,2>{{7,3}}&&
        observed.samplers==std::array<std::uint32_t,2>{}&&restored(),"real linked shuffled uniforms + active uint selector + default samplers observed");
    for(unsigned slot=0;slot<2;++slot) {
        SkyTextureSnapshot snapshot; std::array<GLint,4> swizzle{};
        check(captureSkyTexture2D(api,images[slot],0,false,SkyTextureRole::Environment,41+slot,snapshot,&diagnostic,&swizzle)==SkyTextureCheck::Ready&&
            snapshot.mips.size()==1&&snapshot.mips[0].bytes[slot]==(slot==0?251:239),
            "actual zero-sampler pixel reader accepts each effective source image without unit assumptions");
    }
    api.glGenSamplers(2,samplers);
    for(unsigned slot=0;slot<2;++slot) {
        api.glSamplerParameteri(samplers[slot],GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        api.glSamplerParameteri(samplers[slot],GL_TEXTURE_WRAP_S,slot?GL_CLAMP_TO_EDGE:GL_MIRRORED_REPEAT);
        api.glBindSampler(static_cast<GLuint>(units[slot]),samplers[slot]);
    }
    check(capture()&&observed.samplers==std::array<std::uint32_t,2>{{samplers[0],samplers[1]}}&&restored(),
        "real nonzero effective sampler objects are observed truthfully");
    SkyTextureSnapshot unsupported;
    check(captureSkyTexture2D(api,images[0],samplers[0],false,SkyTextureRole::Environment,51,unsupported,&diagnostic)==SkyTextureCheck::Unsupported&&
        diagnostic.find("reason=sampler-object")!=std::string::npos&&unsupported.mips.empty(),
        "binding observation does not grant unsupported sampler-object snapshot admission");
    const auto rejected=[&](const char* label){check(!capture()&&empty(observed)&&restored(),label);};
    api.glDisableVertexAttribArray(4); rejected("real inactive selector rejects"); api.glEnableVertexAttribArray(4);
    api.glVertexAttribPointer(4,1,GL_UNSIGNED_INT,GL_FALSE,stride,reinterpret_cast<void*>(12));
    rejected("real float-converting integer storage rejects"); integer();
    api.glVertexAttribDivisor(4,1); rejected("real instanced selector rejects"); api.glVertexAttribDivisor(4,0);
    api.glVertexAttribIPointer(4,1,GL_UNSIGNED_INT,stride,reinterpret_cast<void*>(8));
    rejected("real selector byte-offset mismatch rejects"); integer();
    api.glUniform1i(api.glGetUniformLocation(indexed,"tex1"),7); rejected("real sampler alias cannot pass expected palette");
    api.glUniform1i(api.glGetUniformLocation(indexed,"tex1"),3);
    api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,images[0]); rejected("real repeated image rejects");
    // rejected() restores unit11; explicitly restore the binding at unit3.
    api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,images[1]);
    api.glUseProgram(legacy); rejected("foreign real current program rejects before publication");
    api.glActiveTexture(GL_TEXTURE11);
    check(!captureImpostorIndexedBindings(api,legacy,selected,wanted,observed,diagnostic)&&empty(observed)&&restored(),
        "actual legacy single-sampler program cannot acquire explicit indexed capability");
    api.glUseProgram(indexed); check(capture()&&restored(),"corrected actual source retries without stale binding cache");
    api.glBindSampler(7,0); api.glBindSampler(3,0); api.glDeleteSamplers(2,samplers); glDeleteTextures(4,images);
    api.glUseProgram(0); api.glDeleteProgram(indexed); api.glDeleteProgram(legacy);
    api.glBindVertexArray(0); api.glDeleteVertexArrays(1,&vao); api.glDeleteBuffers(1,&buffer);
    check(glGetError()==GL_NO_ERROR&&debugErrors==0,"no GL errors or debug errors during capture/negative controls/retirement");
    std::cout<<"[PASS] Indexed production selector/binding observer realGL="<<checks-cpuChecks
        <<" samplerSnapshotPolicy=nonzero-rejected LLViewerOwnershipRasterMatricesTested=0 debugErrors="<<debugErrors<<'\n';
}
}
int main(int argc,char** argv)
{
    try {
        indexed_bindings_test::cpu();
        if(argc==2&&std::string(argv[1])=="--cpu-only") return 0;
        indexed_bindings_test::check(argc==1,"usage: [--cpu-only]"); indexed_bindings_test::linked(); return 0;
    } catch(const std::exception& error) {std::cerr<<"[FAIL] "<<error.what()<<'\n'; return 1;}
}
