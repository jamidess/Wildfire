// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent vertex-stage diagnostic. No texture/material/alpha/D24 replay.
// Stock GL vertices and the unchanged production HLSL VS feed TF/SO buffers.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define BOOST_JSON_NO_LIB
#include <boost/json/src.hpp>
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <dxgi1_6.h>
#include <d3d12sdklayers.h>
#include "../firedodo_impostor_vertex_witness.h"
#include "../firedodo_native_avatar_pipeline.h"
#include "../firedodo_native_tree.h"
#include "../firedodo_native_cloud_commands.h"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace vertex_replay
{
using namespace firedodo_native;
namespace wire=impostor_vertex_witness_detail;
namespace json=boost::json;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
static unsigned checks=0;
static void require(bool ok,const std::string& text)
{ if(!ok) throw std::runtime_error(text); }
static void check(bool ok,const char* text) { ++checks; require(ok,text); }
static void hr(HRESULT result,const char* text)
{ if(FAILED(result)) { std::ostringstream out; out<<text<<" HRESULT=0x"<<std::hex<<unsigned(result); throw std::runtime_error(out.str()); } }
static std::uint32_t bits(float value)
{ std::uint32_t result=0; std::memcpy(&result,&value,4); return result; }
static float scalar(std::uint32_t value)
{ float result=0; std::memcpy(&result,&value,4); return result; }
static std::string hex(std::uint64_t value,unsigned digits=16)
{ std::ostringstream out; out<<std::hex<<std::setfill('0')<<std::setw(digits)<<value; return out.str(); }
static std::vector<std::uint8_t> read(const std::filesystem::path& path,std::size_t maximum)
{
    std::ifstream file(path,std::ios::binary|std::ios::ate); require(file.good(),"read input file: "+path.u8string());
    const auto end=file.tellg(); require(end>=0 && static_cast<std::uint64_t>(end)<=maximum,"bounded input file size");
    std::vector<std::uint8_t> result(static_cast<std::size_t>(end)); file.seekg(0);
    if(!result.empty()) file.read(reinterpret_cast<char*>(result.data()),static_cast<std::streamsize>(result.size()));
    require(file.good(),"complete input file read"); return result;
}
static bool validInput(const ImpostorVertexWitness& input,std::string& diagnostic)
{
    std::size_t size=0; if(!wire::valid(input,size,&diagnostic)) return false;
    for(std::size_t at=0;at<input.draws.size();++at) {
        const auto expected=treeClipFromOpenGL(input.rawGLProjection[at]);
        if(std::memcmp(expected.data(),input.matrices[at].modelViewProjection.data(),sizeof(expected))) {
            diagnostic="replay-native-projection-does-not-match-verbatim-raw-gl"; return false;
        }
    }
    diagnostic.clear(); return true;
}
struct Output
{
    std::array<float,4> clip{};
    std::array<float,3> normal{};
    std::array<float,2> uv{};
};
static_assert(sizeof(Output)==9*4,"TF and SO records have nine packed binary32 fields");
struct Batch
{
    ImpostorIdentity identity;
    Id sourceFrame=0;
    std::vector<Output> outputs;
};
static bool validBatch(const ImpostorVertexWitness& input,const Batch& batch)
{
    if(!sameImpostorIdentity(input.identity,batch.identity) || batch.sourceFrame!=input.snapshotIdentity.frame ||
       batch.outputs.size()!=input.vertices.size()) return false;
    for(const auto& value:batch.outputs)
        if(!wire::finite(value.clip) || !wire::finite(value.normal) || !wire::finite(value.uv)) return false;
    return true;
}
static std::array<float,9> fields(const Output& output,bool canonicalGL)
{
    std::array<float,9> result{};
    std::copy(output.clip.begin(),output.clip.end(),result.begin());
    if(canonicalGL) result[2]=.5f*(output.clip[2]+output.clip[3]);
    std::copy(output.normal.begin(),output.normal.end(),result.begin()+4);
    std::copy(output.uv.begin(),output.uv.end(),result.begin()+7); return result;
}
static std::uint32_t ordered(float value)
{
    const auto word=bits(value);
    return word&0x80000000u?0x80000000u-(word&0x7fffffffu):0x80000000u+word;
}
static std::uint64_t ulp(float a,float b)
{
    const std::uint64_t x=ordered(a),y=ordered(b); return x>y?x-y:y-x;
}
struct Metric
{
    std::uint64_t samples=0,differentBits=0,nonzeroAbs=0,maxUlp=0;
    std::size_t maxAbsVertex=0,maxUlpVertex=0;
    double maxAbs=0,sumAbs=0;
    void add(float a,float b,std::size_t vertex) {
        ++samples; differentBits+=bits(a)!=bits(b); const double error=std::abs(double(a)-double(b));
        nonzeroAbs+=error!=0; sumAbs+=error;
        if(error>maxAbs) { maxAbs=error; maxAbsVertex=vertex; }
        const auto units=ulp(a,b); if(units>maxUlp) { maxUlp=units; maxUlpVertex=vertex; }
    }
    json::object report() const {
        return {{"samples",samples},{"differentBits",differentBits},{"nonzeroAbs",nonzeroAbs},
            {"maxAbs",maxAbs},{"sumAbs",sumAbs},{"maxUlp",maxUlp},
            {"maxAbsVertex",maxAbsVertex},{"maxUlpVertex",maxUlpVertex}};
    }
};
static constexpr std::array<const char*,9> fieldNames{{"clipX","clipY","canonicalClipZ","clipW","normalX","normalY","normalZ","uvX","uvY"}};
static json::object compare(const ImpostorVertexWitness& input,const Batch& gl,const Batch& native)
{
    std::string diagnostic; require(validInput(input,diagnostic),"comparison input: "+diagnostic);
    require(validBatch(input,gl)&&validBatch(input,native),"vertex outputs have exact identity/count and all finite values");
    std::array<Metric,9> metrics{}; json::array draws;
    std::uint64_t definedPixels=0,zeroW=0; std::array<double,2> maxPixel{}; std::array<std::size_t,2> worstPixel{};
    for(std::size_t drawIndex=0;drawIndex<input.draws.size();++drawIndex) {
        const auto& draw=input.draws[drawIndex]; std::array<Metric,9> local{};
        for(std::size_t at=draw.firstVertex;at<std::size_t(draw.firstVertex)+draw.vertexCount;++at) {
            const auto a=fields(gl.outputs[at],true),b=fields(native.outputs[at],false);
            for(unsigned field=0;field<9;++field) {
                require(std::isfinite(a[field])&&std::isfinite(b[field]),"finite canonical output fields");
                metrics[field].add(a[field],b[field],at); local[field].add(a[field],b[field],at);
            }
            if(a[3]==0 || b[3]==0) { ++zeroW; continue; }
            ++definedPixels;
            for(unsigned axis=0;axis<2;++axis) {
                const double extent=axis?input.extent.height:input.extent.width;
                const double pa=(double(a[axis])/a[3]*.5+.5)*extent;
                const double pb=(double(b[axis])/b[3]*.5+.5)*extent;
                const double error=std::abs(pa-pb);
                require(std::isfinite(error),"finite double diagnostic viewport projection");
                if(error>maxPixel[axis]) { maxPixel[axis]=error; worstPixel[axis]=at; }
            }
        }
        json::object perField; for(unsigned field=0;field<9;++field) perField[fieldNames[field]]=local[field].report();
        draws.push_back(json::object{{"drawIndex",drawIndex},{"resource",draw.resource},{"revision",draw.revision},
            {"firstVertex",draw.firstVertex},{"vertexCount",draw.vertexCount},{"firstIndex",draw.firstIndex},{"indexCount",draw.indexCount},
            {"body",draw.body},{"cloth",input.matrices[drawIndex].cloth},{"fields",std::move(perField)}});
    }
    json::object all; bool exact=true;
    for(unsigned field=0;field<9;++field) { all[fieldNames[field]]=metrics[field].report(); exact&=metrics[field].differentBits==0; }
    return {{"fields",std::move(all)},{"draws",std::move(draws)},{"canonicalOutputsBitIdentical",exact},
        {"pixelProjection",json::object{{"meaning","double viewport XY from original clip outputs; bottom-origin; no raster/subpixel or pixel-depth claim"},
            {"definedVertices",definedPixels},{"zeroWVertices",zeroW},{"maxAbsX",maxPixel[0]},{"maxAbsY",maxPixel[1]},
            {"maxAbsXVertex",worstPixel[0]},{"maxAbsYVertex",worstPixel[1]}}}};
}
static std::vector<std::uint8_t> outputBytes(const Batch& batch)
{
    wire::Writer writer; writer.bytes.reserve(batch.outputs.size()*sizeof(Output));
    for(const auto& output:batch.outputs) writer.floats(fields(output,false));
    return std::move(writer.bytes);
}
struct Artifacts
{
    std::filesystem::path directory;
    std::array<std::filesystem::path,3> created{};
    std::size_t createdCount=0;
    bool complete=false;
    explicit Artifacts(const std::filesystem::path& path):directory(path) {
        require(!path.empty()&&path.has_filename(),"output requires a new named directory");
        require(CreateDirectoryW(path.c_str(),nullptr)!=FALSE,"output directory must not already exist");
    }
    void write(const wchar_t* name,const void* data,std::size_t size) {
        require(size<=64u*1024u*1024u,"bounded output file"); const auto path=directory/name;
        require(createdCount<created.size(),"bounded artifact name count");
        created[createdCount]=path; // Allocate/copy before reserving a filesystem name.
        struct File { HANDLE value=INVALID_HANDLE_VALUE; ~File() { if(value!=INVALID_HANDLE_VALUE) CloseHandle(value); } } file;
        file.value=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        require(file.value!=INVALID_HANDLE_VALUE,"artifact CREATE_NEW failed"); ++createdCount;
        DWORD written=0; const bool ok=WriteFile(file.value,data,static_cast<DWORD>(size),&written,nullptr)&&written==size;
        const bool closed=CloseHandle(file.value)!=FALSE; file.value=INVALID_HANDLE_VALUE; require(ok&&closed,"complete artifact write/close");
    }
    ~Artifacts() {
        if(!complete) { for(std::size_t at=0;at<createdCount;++at) DeleteFileW(created[at].c_str()); RemoveDirectoryW(directory.c_str()); }
    }
};
template<class T> static T entry(const char* name)
{
    const auto value=wglGetProcAddress(name);
    require(value && value!=reinterpret_cast<PROC>(1) && value!=reinterpret_cast<PROC>(2) &&
        value!=reinterpret_cast<PROC>(3) && value!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(value);
}
struct GLContext
{
    HWND window=nullptr; HDC dc=nullptr; HGLRC context=nullptr,bootstrap=nullptr; bool registered=false;
    static constexpr const wchar_t* name=L"FiredodoImpostorVertexReplay";
    void clear() noexcept {
        wglMakeCurrent(nullptr,nullptr); if(context) wglDeleteContext(context); if(bootstrap) wglDeleteContext(bootstrap);
        if(dc&&window) ReleaseDC(window,dc); if(window) DestroyWindow(window);
        if(registered) UnregisterClassW(name,GetModuleHandleW(nullptr));
        context=bootstrap=nullptr; dc=nullptr; window=nullptr; registered=false;
    }
    GLContext() {
        try {
            WNDCLASSW wc{}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW; wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=name;
            require(RegisterClassW(&wc)!=0,"register hidden GL window"); registered=true;
            window=CreateWindowW(name,L"",WS_POPUP,0,0,16,16,nullptr,nullptr,wc.hInstance,nullptr); require(window!=nullptr,"hidden GL window");
            dc=GetDC(window); require(dc!=nullptr,"hidden GL DC"); PIXELFORMATDESCRIPTOR pf{}; pf.nSize=sizeof(pf); pf.nVersion=1;
            pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32;
            const int format=ChoosePixelFormat(dc,&pf); require(format&&SetPixelFormat(dc,format,&pf),"GL pixel format");
            bootstrap=wglCreateContext(dc); require(bootstrap&&wglMakeCurrent(dc,bootstrap),"bootstrap GL context");
            const int attributes[]={WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
                WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,0};
            context=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB")(dc,nullptr,attributes);
            require(context&&wglMakeCurrent(dc,context),"GL 4.6 core context"); wglDeleteContext(bootstrap); bootstrap=nullptr;
        } catch(...) { clear(); throw; }
    }
    ~GLContext() { clear(); }
};
struct GLApi
{
#define LOAD(type,name) type name=entry<type>(#name);
    LOAD(PFNGLCREATESHADERPROC,glCreateShader) LOAD(PFNGLSHADERSOURCEPROC,glShaderSource)
    LOAD(PFNGLCOMPILESHADERPROC,glCompileShader) LOAD(PFNGLGETSHADERIVPROC,glGetShaderiv)
    LOAD(PFNGLGETSHADERINFOLOGPROC,glGetShaderInfoLog) LOAD(PFNGLDELETESHADERPROC,glDeleteShader)
    LOAD(PFNGLCREATEPROGRAMPROC,glCreateProgram) LOAD(PFNGLATTACHSHADERPROC,glAttachShader)
    LOAD(PFNGLTRANSFORMFEEDBACKVARYINGSPROC,glTransformFeedbackVaryings) LOAD(PFNGLLINKPROGRAMPROC,glLinkProgram)
    LOAD(PFNGLGETPROGRAMIVPROC,glGetProgramiv) LOAD(PFNGLGETPROGRAMINFOLOGPROC,glGetProgramInfoLog)
    LOAD(PFNGLGETTRANSFORMFEEDBACKVARYINGPROC,glGetTransformFeedbackVarying)
    LOAD(PFNGLDELETEPROGRAMPROC,glDeleteProgram) LOAD(PFNGLUSEPROGRAMPROC,glUseProgram)
    LOAD(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation) LOAD(PFNGLGETUNIFORMFVPROC,glGetUniformfv)
    LOAD(PFNGLUNIFORMMATRIX4FVPROC,glUniformMatrix4fv) LOAD(PFNGLUNIFORMMATRIX3FVPROC,glUniformMatrix3fv)
    LOAD(PFNGLUNIFORM4FVPROC,glUniform4fv) LOAD(PFNGLGETATTRIBLOCATIONPROC,glGetAttribLocation)
    LOAD(PFNGLGENVERTEXARRAYSPROC,glGenVertexArrays) LOAD(PFNGLBINDVERTEXARRAYPROC,glBindVertexArray)
    LOAD(PFNGLDELETEVERTEXARRAYSPROC,glDeleteVertexArrays) LOAD(PFNGLGENBUFFERSPROC,glGenBuffers)
    LOAD(PFNGLBINDBUFFERPROC,glBindBuffer) LOAD(PFNGLBUFFERDATAPROC,glBufferData)
    LOAD(PFNGLDELETEBUFFERSPROC,glDeleteBuffers) LOAD(PFNGLVERTEXATTRIBPOINTERPROC,glVertexAttribPointer)
    LOAD(PFNGLENABLEVERTEXATTRIBARRAYPROC,glEnableVertexAttribArray) LOAD(PFNGLDISABLEVERTEXATTRIBARRAYPROC,glDisableVertexAttribArray)
    LOAD(PFNGLBINDBUFFERRANGEPROC,glBindBufferRange) LOAD(PFNGLBEGINTRANSFORMFEEDBACKPROC,glBeginTransformFeedback)
    LOAD(PFNGLENDTRANSFORMFEEDBACKPROC,glEndTransformFeedback) LOAD(PFNGLGETBUFFERSUBDATAPROC,glGetBufferSubData)
    LOAD(PFNGLGENQUERIESPROC,glGenQueries) LOAD(PFNGLBEGINQUERYPROC,glBeginQuery)
    LOAD(PFNGLENDQUERYPROC,glEndQuery) LOAD(PFNGLGETQUERYOBJECTUIVPROC,glGetQueryObjectuiv)
    LOAD(PFNGLDELETEQUERIESPROC,glDeleteQueries) LOAD(PFNGLGETSTRINGIPROC,glGetStringi)
#undef LOAD
};
struct GLReplay
{
    GLApi api; std::array<GLuint,3> programs{}; GLuint vao=0,input=0,output=0,query=0;
    std::string renderer,version; LUID luid{}; json::object shaderFiles;
    GLReplay() {
        renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER)); version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
        GLint count=0; glGetIntegerv(GL_NUM_EXTENSIONS,&count); bool hasLuid=false;
        for(GLint at=0;at<count;++at) {
            const auto* name=reinterpret_cast<const char*>(api.glGetStringi(GL_EXTENSIONS,static_cast<GLuint>(at)));
            hasLuid|=name&&std::string(name)=="GL_EXT_memory_object_win32";
        }
        require(hasLuid,"GL device LUID extension required to bind the same physical DXGI adapter");
        static_assert(sizeof(luid)==GL_LUID_SIZE_EXT,"LUID byte width");
        entry<PFNGLGETUNSIGNEDBYTEVEXTPROC>("glGetUnsignedBytevEXT")(GL_DEVICE_LUID_EXT,reinterpret_cast<GLubyte*>(&luid));
        require(glGetError()==GL_NO_ERROR,"GL adapter LUID observation");
    }
    GLuint program(bool body,bool cloth) {
        const unsigned kind=!body?0u:cloth?2u:1u; if(programs[kind]) return programs[kind];
        const GLuint current=api.glCreateProgram(); require(current!=0,"GL replay program"); programs[kind]=current;
        const std::string prefix="#version 420 core\n#define VERTEX_SHADER 1\n"+std::string(cloth?"#define AVATAR_CLOTH 1\n":"");
        const auto attach=[&](const char* file) {
            const auto bytes=read(std::filesystem::path("indra/newview/app_settings/shaders")/file,1024*1024);
            shaderFiles[file]=hex(wire::hash(bytes,bytes.size())); const std::string source=prefix+std::string(bytes.begin(),bytes.end());
            const auto shader=api.glCreateShader(GL_VERTEX_SHADER); require(shader!=0,"GL vertex shader");
            const char* text=source.c_str(); api.glShaderSource(shader,1,&text,nullptr); api.glCompileShader(shader);
            GLint success=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&success);
            if(!success) { char log[8192]{}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); api.glDeleteShader(shader); throw std::runtime_error(std::string(file)+": "+log); }
            api.glAttachShader(current,shader); api.glDeleteShader(shader);
        };
        if(body) attach("class1/avatar/avatarSkinV.glsl");
        attach(body?"class1/deferred/avatarV.glsl":"class1/deferred/diffuseNoColorV.glsl");
        const char* varyings[]={"gl_Position","vary_normal","vary_texcoord0"};
        api.glTransformFeedbackVaryings(current,3,varyings,GL_INTERLEAVED_ATTRIBS); api.glLinkProgram(current);
        GLint linked=0; api.glGetProgramiv(current,GL_LINK_STATUS,&linked);
        if(!linked) { char log[8192]{}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); throw std::runtime_error(std::string("GL TF link: ")+log); }
        const std::array<GLenum,3> types{{GL_FLOAT_VEC4,GL_FLOAT_VEC3,GL_FLOAT_VEC2}};
        for(GLuint at=0;at<3;++at) {
            char name[128]{}; GLsizei length=0; GLsizei size=0; GLenum type=0;
            api.glGetTransformFeedbackVarying(current,at,sizeof(name),&length,&size,&type,name);
            require(length>0&&std::string(name)==varyings[at]&&size==1&&type==types[at],"GL TF exact ordered output signature");
        }
        return current;
    }
    Batch run(const ImpostorVertexWitness& source) {
        Batch result{source.identity,source.snapshotIdentity.frame,{}}; result.outputs.resize(source.vertices.size());
        for(auto& value:result.outputs) { value.clip.fill(scalar(0x7fc00000)); value.normal.fill(scalar(0x7fc00000)); value.uv.fill(scalar(0x7fc00000)); }
        api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&input); api.glBindBuffer(GL_ARRAY_BUFFER,input);
        api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(source.vertices.size()*sizeof(AvatarVertex)),source.vertices.data(),GL_STATIC_DRAW);
        api.glGenBuffers(1,&output); api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,output);
        api.glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER,static_cast<GLsizeiptr>(result.outputs.size()*sizeof(Output)),result.outputs.data(),GL_STREAM_READ);
        api.glGenQueries(1,&query); glEnable(GL_RASTERIZER_DISCARD);
        for(std::size_t at=0;at<source.draws.size();++at) {
            const auto& draw=source.draws[at]; const auto& pose=source.matrices[at]; const auto current=program(draw.body,pose.cloth); api.glUseProgram(current);
            const auto location=[&](const char* name) { const auto value=api.glGetUniformLocation(current,name); require(value>=0,std::string("active stock uniform: ")+name); return value; };
            const auto clipLocation=location(draw.body?"projection_matrix":"modelview_projection_matrix");
            api.glUniformMatrix4fv(clipLocation,1,GL_FALSE,source.rawGLProjection[at].data());
            std::array<float,16> observed{}; api.glGetUniformfv(current,clipLocation,observed.data());
            require(!std::memcmp(observed.data(),source.rawGLProjection[at].data(),sizeof(observed)),"GL uploaded projection preserves raw column-major captured words");
            if(draw.body) {
                api.glUniform4fv(location("matrixPalette[0]"),45,pose.palette[0].data());
                if(pose.cloth) { api.glUniform4fv(location("gWindDir"),1,pose.wind.data()); api.glUniform4fv(location("gSinWaveParams"),1,pose.sine.data()); api.glUniform4fv(location("gGravity"),1,pose.gravity.data()); }
            } else {
                api.glUniformMatrix4fv(location("texture_matrix0"),1,GL_TRUE,pose.textureMatrix.data());
                std::array<float,9> normal{}; for(unsigned row=0;row<3;++row) for(unsigned lane=0;lane<3;++lane) normal[row*3+lane]=pose.normalTransform[row*4+lane];
                api.glUniformMatrix3fv(location("normal_matrix"),1,GL_TRUE,normal.data());
            }
            std::vector<GLuint> enabled;
            const auto attribute=[&](const char* name,GLint size,std::size_t offset,bool required) {
                const auto value=api.glGetAttribLocation(current,name); require(value>=0 || !required,std::string("active stock attribute: ")+name);
                if(value<0) return; const auto index=static_cast<GLuint>(value); api.glEnableVertexAttribArray(index);
                api.glVertexAttribPointer(index,size,GL_FLOAT,GL_FALSE,sizeof(AvatarVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(index);
            };
            attribute("position",3,offsetof(AvatarVertex,position),true); attribute("normal",3,offsetof(AvatarVertex,normal),true);
            attribute("texcoord0",2,offsetof(AvatarVertex,uv),true); attribute("weight",1,offsetof(AvatarVertex,weight),draw.body);
            attribute("clothing",4,offsetof(AvatarVertex,clothing),pose.cloth);
            api.glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,output,static_cast<GLintptr>(draw.firstVertex*sizeof(Output)),static_cast<GLsizeiptr>(draw.vertexCount*sizeof(Output)));
            api.glBeginQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,query); api.glBeginTransformFeedback(GL_POINTS);
            glDrawArrays(GL_POINTS,static_cast<GLint>(draw.firstVertex),static_cast<GLsizei>(draw.vertexCount));
            api.glEndTransformFeedback(); api.glEndQuery(GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN);
            GLuint written=0; api.glGetQueryObjectuiv(query,GL_QUERY_RESULT,&written); require(written==draw.vertexCount,"GL TF writes every original vertex once in draw order");
            for(const auto index:enabled) api.glDisableVertexAttribArray(index);
            require(glGetError()==GL_NO_ERROR,"GL TF complete draw without GL error");
        }
        api.glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,output);
        api.glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER,0,static_cast<GLsizeiptr>(result.outputs.size()*sizeof(Output)),result.outputs.data());
        glDisable(GL_RASTERIZER_DISCARD); require(glGetError()==GL_NO_ERROR&&validBatch(source,result),"GL TF exact complete finite output batch"); return result;
    }
    ~GLReplay() {
        api.glUseProgram(0); if(query) api.glDeleteQueries(1,&query);
        if(input) api.glDeleteBuffers(1,&input); if(output) api.glDeleteBuffers(1,&output);
        if(vao) api.glDeleteVertexArrays(1,&vao); for(const auto program:programs) if(program) api.glDeleteProgram(program);
    }
};
static Com<ID3DBlob> compile(const std::string& text,const char* entryPoint,const char* target)
{
    Com<ID3DBlob> code,error;
    const auto result=D3DCompile(text.data(),text.size(),"impostor-vertex-replay",nullptr,nullptr,entryPoint,target,D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
    if(FAILED(result)&&error) std::cerr.write(static_cast<const char*>(error->GetBufferPointer()),static_cast<std::streamsize>(error->GetBufferSize()));
    hr(result,"compile unchanged production VS or test identity GS"); return code;
}
static Com<ID3D12Resource> buffer(ID3D12Device* device,std::size_t size,D3D12_HEAP_TYPE type,D3D12_RESOURCE_STATES state)
{
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=type; D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=size; desc.Height=1; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Com<ID3D12Resource> result; hr(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&result)),"vertex replay buffer"); return result;
}
static void upload(ID3D12Resource* resource,const void* data,std::size_t size)
{
    void* mapped=nullptr; const D3D12_RANGE empty{}; hr(resource->Map(0,&empty,&mapped),"vertex replay upload map");
    std::memcpy(mapped,data,size); const D3D12_RANGE written{0,size}; resource->Unmap(0,&written);
}
static std::vector<std::uint8_t> constants(const ImpostorVertexWitness& source,bool originalGLZRow=false,bool actualSourcePolicy=true)
{
    // Same 236-word packing and 1024-byte stride as AvatarRenderer::record.
    std::vector<std::uint8_t> result(source.draws.size()*AvatarGraphicsPipeline::constantStride,0);
    for(std::size_t at=0;at<source.draws.size();++at) {
        const auto& pose=source.matrices[at]; const auto& state=source.states[at]; std::array<float,AvatarGraphicsPipeline::constantWords> data{};
        std::copy(pose.modelViewProjection.begin(),pose.modelViewProjection.end(),data.begin());
        if(originalGLZRow) for(unsigned column=0;column<4;++column) data[8+column]=source.rawGLProjection[at][column*4+2];
        std::copy(pose.normalTransform.begin(),pose.normalTransform.end(),data.begin()+16); std::copy_n(pose.textureMatrix.begin(),8,data.begin()+28);
        data[36]=pose.body?1.f:0.f; data[37]=pose.cloth?1.f:0.f; data[38]=state.minimumAlpha;
        if(actualSourcePolicy && !originalGLZRow && source.formatVersion>=2 && source.nativeRasterPolicy==1)
            applyImpostorAvatarRasterConstants(pose,static_cast<float>(source.nativeRasterViewport),data);
        else if(actualSourcePolicy && !originalGLZRow && source.formatVersion>=3 && source.nativeRasterPolicy==2)
            applyImpostorAvatarRasterConstants(pose,
                ImpostorAvatarRasterSelection{ImpostorAvatarRasterMode::DepthOnly,0},data);
        else if(actualSourcePolicy && !originalGLZRow && source.formatVersion>=4 && source.nativeRasterPolicy==3)
            applyImpostorAvatarRasterConstants(pose,
                ImpostorAvatarRasterSelection{ImpostorAvatarRasterMode::DepthOnlyMirrored,0},data);
        std::copy(pose.wind.begin(),pose.wind.end(),data.begin()+40); std::copy(pose.sine.begin(),pose.sine.end(),data.begin()+44); std::copy(pose.gravity.begin(),pose.gravity.end(),data.begin()+48);
        std::array<std::uint32_t,4> swizzle{}; for(unsigned lane=0;lane<4;++lane) { const auto value=state.textureSwizzle[lane]; swizzle[lane]=value==0?4:value==1?5:value-6403; }
        std::memcpy(data.data()+52,swizzle.data(),sizeof(swizzle)); for(unsigned row=0;row<45;++row) std::copy(pose.palette[row].begin(),pose.palette[row].end(),data.begin()+56+row*4);
        std::memcpy(result.data()+at*AvatarGraphicsPipeline::constantStride,data.data(),sizeof(data));
    }
    return result;
}
static Batch nativeRun(const ImpostorVertexWitness& source,const LUID& luid,json::object& metadata,
    const std::string& shaderOverride={},bool originalGLZRow=false,const std::string& geometryOverride={})
{
    require(!originalGLZRow||!shaderOverride.empty()||!geometryOverride.empty(),"restored GL Z row requires an explicit late-depth diagnostic stage");
    require(geometryOverride.size()<=1024u*1024u,"bounded optional diagnostic geometry shader override");
    Com<ID3D12Debug> debug; hr(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; hr(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"DXGI factory");
    Com<IDXGIAdapter1> adapter; hr(factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter)),"bind exactly the GL physical adapter LUID");
    DXGI_ADAPTER_DESC1 description{}; hr(adapter->GetDesc1(&description),"DXGI adapter description");
    require((description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)==0,"hardware GL/D3D adapter");
    Com<ID3D12Device> device; hr(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"D3D12 replay device");
    Com<ID3D12InfoQueue> info; hr(device.As(&info),"D3D12 info queue");
    D3D12_COMMAND_QUEUE_DESC queueDesc{}; queueDesc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT; Com<ID3D12CommandQueue> queue;
    hr(device->CreateCommandQueue(&queueDesc,IID_PPV_ARGS(&queue)),"D3D12 replay queue");
    require(shaderOverride.size()<=1024u*1024u,"bounded optional native vertex shader override");
    const std::string shader=shaderOverride.empty()?nativeAvatarShader():shaderOverride; const auto vs=compile(shader,"vs","vs_5_0");
    const std::string identityGeometry=R"(
struct V { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
[maxvertexcount(1)] void gs(point V input[1],inout PointStream<V> stream) { stream.Append(input[0]); }
)";
    const bool sourceRaster=((source.formatVersion>=2 && source.nativeRasterPolicy==1) ||
        (source.formatVersion>=3 && source.nativeRasterPolicy==2) ||
        (source.formatVersion>=4 && source.nativeRasterPolicy==3)) &&
        geometryOverride.empty() && shaderOverride.empty() && !originalGLZRow;
    const bool mirroredSource=sourceRaster&&source.formatVersion>=4&&source.nativeRasterPolicy==3;
    const std::string passthrough=!geometryOverride.empty()?geometryOverride:
        sourceRaster?(mirroredSource?nativeImpostorMirroredAvatarRasterGeometryShader(true):
            nativeImpostorAvatarRasterGeometryShader(true)):identityGeometry;
    const auto gs=compile(passthrough,"gs","gs_5_0");
    D3D12_ROOT_PARAMETER parameter{}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; parameter.Descriptor={0,0}; parameter.ShaderVisibility=sourceRaster?D3D12_SHADER_VISIBILITY_ALL:D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC rootDesc{1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT|D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT};
    Com<ID3DBlob> serialized,error; hr(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error),"SO root serialization");
    Com<ID3D12RootSignature> root; hr(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)),"SO root");
    const D3D12_INPUT_ELEMENT_DESC layout[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,position)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,normal)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,uv)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"BLENDWEIGHT",0,DXGI_FORMAT_R32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,weight)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,static_cast<UINT>(offsetof(AvatarVertex,clothing)),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
    const D3D12_SO_DECLARATION_ENTRY declarations[]={ {0,"SV_Position",0,0,4,0},{0,"NORMAL",0,0,3,0},{0,"TEXCOORD",0,0,2,0} };
    const UINT stride=sizeof(Output); D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root.Get();
    desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.GS={gs->GetBufferPointer(),gs->GetBufferSize()};
    desc.InputLayout={layout,5}; desc.StreamOutput={declarations,3,&stride,1,D3D12_SO_NO_RASTERIZED_STREAM}; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT; desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable=TRUE;
    for(auto& blend:desc.BlendState.RenderTarget) {
        blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.LogicOp=D3D12_LOGIC_OP_NOOP; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    desc.DepthStencilState.DepthEnable=FALSE; desc.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO; desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    desc.DepthStencilState.StencilReadMask=desc.DepthStencilState.StencilWriteMask=D3D12_DEFAULT_STENCIL_READ_MASK;
    desc.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
    desc.DepthStencilState.BackFace=desc.DepthStencilState.FrontFace;
    Com<ID3D12PipelineState> pipeline; hr(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline)),"production VS + identity GS SO pipeline");
    const auto vertexBytes=source.vertices.size()*sizeof(AvatarVertex),outputSize=source.vertices.size()*sizeof(Output);
    const auto counterOffset=(outputSize+7u)&~std::size_t(7u),totalSize=counterOffset+8;
    const auto cbBytes=constants(source,originalGLZRow,sourceRaster); auto vertices=buffer(device.Get(),vertexBytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    auto cb=buffer(device.Get(),cbBytes.size(),D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    auto initial=buffer(device.Get(),totalSize,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ);
    auto output=buffer(device.Get(),totalSize,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON);
    auto readback=buffer(device.Get(),totalSize,D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
    upload(vertices.Get(),source.vertices.data(),vertexBytes); upload(cb.Get(),cbBytes.data(),cbBytes.size());
    std::vector<std::uint8_t> initialBytes(totalSize,0); const auto sentinel=scalar(0x7fc00000u);
    for(std::size_t at=0;at<outputSize;at+=4) std::memcpy(initialBytes.data()+at,&sentinel,4); upload(initial.Get(),initialBytes.data(),initialBytes.size());
    CloudCommandContext commands; hr(commands.create(device.Get(),queue.Get()),"SO command owner"); hr(commands.begin(pipeline.Get()),"SO begin"); auto* list=commands.list();
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={output.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST}; list->ResourceBarrier(1,&barrier);
    list->CopyResource(output.Get(),initial.Get());
    barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_COPY_DEST; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_STREAM_OUT; list->ResourceBarrier(1,&barrier);
    list->SetGraphicsRootSignature(root.Get()); const D3D12_VERTEX_BUFFER_VIEW view{vertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(AvatarVertex)};
    list->IASetVertexBuffers(0,1,&view); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    const D3D12_STREAM_OUTPUT_BUFFER_VIEW so{output->GetGPUVirtualAddress(),outputSize,output->GetGPUVirtualAddress()+counterOffset}; list->SOSetTargets(0,1,&so);
    for(std::size_t at=0;at<source.draws.size();++at) { const auto& draw=source.draws[at]; list->SetGraphicsRootConstantBufferView(0,cb->GetGPUVirtualAddress()+at*AvatarGraphicsPipeline::constantStride); list->DrawInstanced(draw.vertexCount,1,draw.firstVertex,0); }
    barrier.Transition.StateBefore=D3D12_RESOURCE_STATE_STREAM_OUT; barrier.Transition.StateAfter=D3D12_RESOURCE_STATE_COPY_SOURCE; list->ResourceBarrier(1,&barrier);
    list->CopyResource(readback.Get(),output.Get());
    const auto submitted=commands.submit();
    if(FAILED(submitted)||FAILED(commands.wait(30000))) {
        // Signal/retirement uncertainty never authorizes release of submitted owners.
        // This standalone diagnostic exits its own process for device teardown.
        std::cerr<<"FAIL: SO retirement uncertain; terminating this diagnostic process without unwinding GPU owners\n"<<std::flush; ExitProcess(2);
    }
    void* mapped=nullptr; const D3D12_RANGE range{0,totalSize}; hr(readback->Map(0,&range,&mapped),"SO output readback");
    std::uint64_t filled=0; std::memcpy(&filled,static_cast<const std::uint8_t*>(mapped)+counterOffset,8);
    Batch result{source.identity,source.snapshotIdentity.frame,{}}; result.outputs.resize(source.vertices.size()); std::memcpy(result.outputs.data(),mapped,outputSize);
    const D3D12_RANGE empty{}; readback->Unmap(0,&empty); require(filled==outputSize&&validBatch(source,result),"SO exact byte count and complete finite output batch");
    const auto physicalBytes=outputBytes(result);
    if(mirroredSource) for(auto& outputVertex:result.outputs) outputVertex.clip[1]=-outputVertex.clip[1];
    std::uint64_t issues=0;
    for(UINT64 at=0;at<info->GetNumStoredMessages();++at) {
        SIZE_T size=0; hr(info->GetMessage(at,nullptr,&size),"D3D debug message size"); std::vector<std::uint8_t> storage(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); hr(info->GetMessage(at,message,&size),"D3D debug message");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING) { ++issues; std::cerr<<"D3D debug: "<<message->pDescription<<'\n'; }
    }
    require(issues==0,"zero unfiltered D3D warning/error/corruption messages");
    const int adapterBytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,description.Description,-1,nullptr,0,nullptr,nullptr);
    require(adapterBytes>0,"adapter name valid UTF-16"); std::string adapterName(static_cast<std::size_t>(adapterBytes),0);
    require(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,description.Description,-1,adapterName.data(),adapterBytes,nullptr,nullptr)==adapterBytes,"adapter name UTF-8 conversion");
    adapterName.pop_back();
    const std::vector<std::uint8_t> shaderBytes(shader.begin(),shader.end());
    metadata={{"adapter",adapterName},{"adapterLuidLow",description.AdapterLuid.LowPart},{"adapterLuidHigh",description.AdapterLuid.HighPart},
        {"samePhysicalAdapterByLuid",true},{"unfilteredDebugIssues",issues},{"streamOutputBytes",filled},
        {"hlslVS",shaderOverride.empty()?"nativeAvatarShader() unchanged; vs_5_0; D3DCOMPILE_ENABLE_STRICTNESS; flags2=0":"explicit diagnostic wrapper around nativeAvatarShader(); vs_5_0; D3DCOMPILE_ENABLE_STRICTNESS; flags2=0"},
        {"hlslSourceFNV1a64",hex(wire::hash(shaderBytes,shaderBytes.size()))},
        {"geometryStage",sourceRaster?(mirroredSource?
            "production source point-to-point late-Z mirrored-Y GS; canonical VS compiled independently":source.nativeRasterPolicy==2?
            "production source point-to-point late-Z-only GS; canonical VS compiled independently":
            "production source point-to-point late-Z viewport-snap GS; canonical VS compiled independently"):
            geometryOverride.empty()?"test identity point-to-point passthrough; no arithmetic":"separate diagnostic point-to-point late-Z viewport-snap GS; canonical VS compiled independently"}};
    const std::vector<std::uint8_t> geometryBytes(passthrough.begin(),passthrough.end());
    const auto bytecodeHash=[](ID3DBlob* code) { const auto* data=static_cast<const std::uint8_t*>(code->GetBufferPointer()); const std::vector<std::uint8_t> bytes(data,data+code->GetBufferSize()); return hex(wire::hash(bytes,bytes.size())); };
    metadata["geometryOverrideUsed"]=!geometryOverride.empty(); metadata["geometrySourceFNV1a64"]=hex(wire::hash(geometryBytes,geometryBytes.size()));
    metadata["vertexBytecodeFNV1a64"]=bytecodeHash(vs.Get()); metadata["geometryBytecodeFNV1a64"]=bytecodeHash(gs.Get());
    json::array rows;
    if(originalGLZRow || sourceRaster) for(std::size_t at=0;at<source.draws.size();++at) {
        json::array words; for(unsigned column=0;column<4;++column) words.push_back(bits(sourceRaster?source.matrices[at].sourceProjectionGLZ[column]:source.rawGLProjection[at][column*4+2]));
        rows.push_back(json::object{{"drawIndex",at},{"cbWordOffset",8},{"rawColumnMajorIndices",json::array{2,6,10,14}},{"rowBits",std::move(words)}});
    }
    metadata["originalGLZRowRestored"]=originalGLZRow || sourceRaster; metadata["restoredGLZRows"]=std::move(rows);
    metadata["restoredRowOrigin"]=sourceRaster?(source.formatVersion>=4?"version4-owned-source-row":
        source.formatVersion>=3?"version3-owned-source-row":"version2-owned-source-row"):
        originalGLZRow?"explicit-diagnostic-raw-gl-row":"none";
    metadata["shaderOverrideUsed"]=!shaderOverride.empty(); metadata["canonicalNativeVSUnchanged"]=shaderOverride.empty(); metadata["usesSavedGLTFVertexOutputs"]=false;
    metadata["constantUploadBytes"]=cbBytes.size(); metadata["constantUploadFNV1a64"]=hex(wire::hash(cbBytes,cbBytes.size()));
    metadata["witnessFormatVersion"]=source.formatVersion; metadata["nativeRasterPolicy"]=source.nativeRasterPolicy; metadata["nativeRasterViewport"]=source.nativeRasterViewport;
    metadata["productionSourceRasterApplied"]=sourceRaster;
    metadata["constantUploadPolicy"]=sourceRaster?(mirroredSource?
        "owned source GL Z-row CB8..11 and mirrored-depth flag -2 CB39; every other canonical constant unchanged":source.nativeRasterPolicy==2?
        "owned source GL Z-row CB8..11 and depth-only flag -1 CB39; every other canonical constant unchanged":
        "owned source GL Z-row CB8..11 and exact packed viewport CB39; every other canonical constant unchanged"):
        originalGLZRow?"only MVP rowZ CB8..11 replaced by exact original GL row; all other source constants unchanged":"canonical native source constants unchanged";
    if(source.formatVersion>=4) {
        metadata["sourceOutputYNormalization"]=mirroredSource?
            "negate-clip-y-after-native-SO-readback;source-raster-only":"none";
        metadata["physicalStreamOutputFNV1a64"]=hex(wire::hash(physicalBytes,physicalBytes.size()));
        metadata["physicalStreamOutputBytes"]=physicalBytes.size();
    }
    return result;
}
static json::object report(const ImpostorVertexWitness& source,const std::vector<std::uint8_t>& witness,const Batch& gl,const Batch& native)
{
    auto comparison=compare(source,gl,native); const auto glBytes=outputBytes(gl),nativeBytes=outputBytes(native);
    return {{"schema","firedodo-impostor-vertex-replay-v1"},{"technicalStatus","complete"},{"diagnosticOnly",true},{"parityAccepted",false},{"parityStatus","diagnostic-only"},
        {"sourceParityStatus","not-evaluated"},{"fullSceneParityStatus","not-measured"},
        {"scope","deferred-avatar-vertex-stage-only"},{"scopeDescription","original physical draw/vertex order; no indexed raster replay"},
        {"witnessFormatVersion",source.formatVersion},{"nativeRasterPolicy",source.nativeRasterPolicy},{"nativeRasterViewport",source.nativeRasterViewport},
        {"sourceFrame",source.snapshotIdentity.frame},{"avatar",source.identity.avatar},{"resource",source.identity.resource},
        {"generation",source.identity.generation},{"backend",source.identity.backend},{"width",source.extent.width},{"height",source.extent.height},
        {"identity",json::object{{"avatar",source.identity.avatar},{"resource",source.identity.resource},{"generation",source.identity.generation},{"backend",source.identity.backend}}},
        {"draws",source.draws.size()},{"records",source.vertices.size()},{"drawCount",source.draws.size()},{"vertexCount",source.vertices.size()},{"indexCountContext",source.indices.size()},
        {"simpleAttachmentDrawsContext",source.census.simpleAttachmentDraws},{"inputWitnessBytes",witness.size()},
        {"inputWitnessFNV1a64",hex(wire::hash(witness,witness.size()))},
        {"inputChecksumFNV64",hex(wire::hash(witness,witness.size()-wire::footerBytes))},
        {"scalar","IEEE754-binary32"},{"byteOrder","little-endian"},{"recordBytes",sizeof(Output)},
        {"rawRecord",source.formatVersion>=4&&source.nativeRasterPolicy==3?
            "clip4-normal3-uv2; native source clipY explicitly restored after physical SO; original global vertex order":
            "clip4-normal3-uv2; unmodified API clip convention; original global vertex order"},
        {"canonicalComparison",source.formatVersion>=4&&source.nativeRasterPolicy==3?
            "GL clipZ=.5f*(rawClipZ+rawClipW); native source clipY negated after physical SO; all original records compared":
            "GL clipZ=.5f*(rawClipZ+rawClipW), binary32 after addition and multiplication; raw files unchanged; XY/W/normal/UV compared directly"},
        {"ulpMeaning","ordered finite binary32 distance; signed zeros have zero ULP distance but distinct bit patterns"},
        {"toleranceAcceptance",false},{"renderedImageInputs",0},{"producerImageImports",0},{"GLImageImports",0},
        {"materialPixels",0},{"attachmentGeometry",0},{"postLighting",0},{"finalD24OrAlphaReplay",false},
        {"files",json::array{json::object{{"name","gl-vertex-output.f32"},{"bytes",glBytes.size()},{"fnv1a64",hex(wire::hash(glBytes,glBytes.size()))}},
            json::object{{"name","native-vertex-output.f32"},{"bytes",nativeBytes.size()},{"fnv1a64",hex(wire::hash(nativeBytes,nativeBytes.size()))}}}},
        {"comparison",std::move(comparison)}};
}
static ImpostorVertexWitness fixture()
{
    ImpostorVertexWitness value; value.formatVersion=1; value.identity={1,2,3,4}; value.snapshotIdentity={5,6,7,8}; value.extent={17,29};
    value.census.complete=true; value.census.rigidEyeDraws=1; value.census.opaqueBodyDraws=1;
    const std::array<float,16> unit{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    for(unsigned at=0;at<2;++at) {
        AvatarDraw draw; draw.resource=10+at; draw.revision=1; draw.firstVertex=at*3; draw.vertexCount=3; draw.firstIndex=at*3; draw.indexCount=3; draw.body=at!=0;
        value.draws.push_back(draw); AvatarDrawState state; state.scope=AvatarDrawScope::ImpostorGeneration; value.states.push_back(state);
        AvatarDrawMatrices pose; pose.body=draw.body; pose.cloth=draw.body; pose.modelViewProjection=treeClipFromOpenGL(unit); pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        for(unsigned joint=0;joint<15;++joint) { pose.palette[joint]={{1,0,0,0}}; pose.palette[joint+15]={{0,1,0,0}}; pose.palette[joint+30]={{0,0,1,0}}; }
        value.matrices.push_back(pose); value.rawGLProjection.push_back(unit);
        for(unsigned vertex=0;vertex<3;++vertex) { AvatarVertex input; input.position={{float(vertex)*.25f,float(at)*.125f,-1.f}}; input.normal={{0,0,1}}; input.uv={{float(vertex)*.5f,.25f}}; value.vertices.push_back(input); value.indices.push_back(at*3+vertex); }
    }
    return value;
}
static void cpu()
{
    auto source=fixture(); std::string diagnostic; check(validInput(source,diagnostic),"bounded original draw order and raw/native projections accepted");
    std::vector<std::uint8_t> bytes; check(encodeImpostorVertexWitness(source,bytes,&diagnostic),"CPU witness fixture encodes");
    ImpostorVertexWitness decoded; check(decodeImpostorVertexWitness(bytes,decoded,&diagnostic)&&validInput(decoded,diagnostic),"bounded decoder owns complete replay inputs");
    auto wrongBytes=bytes; wrongBytes.pop_back(); check(!decodeImpostorVertexWitness(wrongBytes,decoded,&diagnostic),"truncated witness rejected");
    wrongBytes=bytes; wrongBytes[0]^=1; check(!decodeImpostorVertexWitness(wrongBytes,decoded,&diagnostic),"corrupt witness rejected");
    auto wrong=source; std::swap(wrong.draws[0],wrong.draws[1]); check(!validInput(wrong,diagnostic),"original draw/vertex ordering cannot be swapped");
    wrong=source; wrong.vertices[0].normal={{0,0,0}}; check(!validInput(wrong,diagnostic),"undefined input normal rejected");
    wrong=source; wrong.indices[0]=99; check(!validInput(wrong,diagnostic),"unowned original index tape rejected");
    wrong=source; wrong.rawGLProjection[0][0]=2; check(!validInput(wrong,diagnostic),"unrelated raw GL/native projection pairing rejected");
    wrong=source; wrong.draws[0].vertexCount=static_cast<std::uint32_t>(ImpostorVertexWitness::maxVertices+1); check(!validInput(wrong,diagnostic),"oversized count rejected before GPU");
    const auto canonicalConstants=constants(source),lateConstants=constants(source,true);
    check(canonicalConstants==constants(source,false)&&lateConstants.size()==canonicalConstants.size(),"optional late-GL-Z constants leave default behavior and byte extent unchanged");
    for(std::size_t draw=0;draw<source.draws.size();++draw) for(unsigned word=0;word<AvatarGraphicsPipeline::constantStride/4;++word) {
        const auto offset=draw*AvatarGraphicsPipeline::constantStride+word*4; std::uint32_t observed=0; std::memcpy(&observed,lateConstants.data()+offset,4);
        if(word>=8&&word<12) check(observed==bits(source.rawGLProjection[draw][(word-8)*4+2]),"late-depth native constants preserve exact original GL Z-row words");
        else check(std::memcmp(canonicalConstants.data()+offset,lateConstants.data()+offset,4)==0,"all other source constants and padding remain byte identical");
    }
    Batch a{source.identity,source.snapshotIdentity.frame,{}},b=a; a.outputs.resize(source.vertices.size());
    for(std::size_t at=0;at<a.outputs.size();++at) { a.outputs[at].clip={{float(at)*.125f,.25f,-.5f,1}}; a.outputs[at].normal={{0,0,1}}; a.outputs[at].uv={{.5f,.75f}}; }
    b=a; for(auto& value:b.outputs) value.clip[2]=.5f*(value.clip[2]+value.clip[3]);
    check(validBatch(source,a)&&validBatch(source,b),"complete finite output identities accepted");
    const auto original=report(source,bytes,a,b); check(original.at("comparison").as_object().at("canonicalOutputsBitIdentical").as_bool(),"explicit API clipZ convention canonicalizes without rewriting raw output");
    auto bad=a; ++bad.identity.generation; check(!validBatch(source,bad),"different source generation rejected");
    bad=a; ++bad.sourceFrame; check(!validBatch(source,bad),"different source frame rejected");
    bad=a; bad.outputs.pop_back(); check(!validBatch(source,bad),"partial output rejected");
    bad=a; bad.outputs[1].normal[0]=scalar(0x7fc00000u); check(!validBatch(source,bad),"nonfinite output rejected");
    bool refused=false; try { (void)report(source,bytes,bad,b); } catch(const std::exception&) { refused=true; } check(refused,"invalid output cannot produce success report");
    b.outputs[4].normal[1]=std::nextafter(0.f,1.f); auto difference=compare(source,a,b);
    check(!difference.at("canonicalOutputsBitIdentical").as_bool()&&difference.at("fields").as_object().at("normalY").as_object().at("differentBits").as_uint64()==1,
        "single original vertex difference is retained without tolerance or sample masking");
    check(ulp(0.f,scalar(0x80000000u))==0&&ulp(1.f,std::nextafter(1.f,2.f))==1,"ULP signed-zero/adjacent-positive convention");
    check(ulp(-1.f,std::nextafter(-1.f,-2.f))==1,"ULP adjacent-negative convention");
    const auto packed=outputBytes(a); check(packed.size()==a.outputs.size()*sizeof(Output),"raw artifact retains every original output in original order");
    for(std::size_t at=0;at<a.outputs.size();++at) { const auto values=fields(a.outputs[at],false); for(unsigned lane=0;lane<9;++lane) { std::uint32_t word=0; std::memcpy(&word,packed.data()+at*36+lane*4,4); check(word==bits(values[lane]),"raw artifact preserves all exact API float bits and ordering"); } }
    const auto serialized=json::serialize(original); const auto parsed=json::parse(serialized);
    check(parsed.as_object().at("parityStatus")=="diagnostic-only"&&parsed.as_object().at("finalD24OrAlphaReplay")==false,"round-trip report cannot claim source/final-D24 parity");
    const auto directory=std::filesystem::current_path()/"build-vc170-64"/("vertex-replay-cpu-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    { Artifacts artifacts(directory); artifacts.write(L"gl-vertex-output.f32",packed.data(),packed.size()); }
    check(!std::filesystem::exists(directory),"partial owned artifact cleanup removes only files it created");
    require(CreateDirectoryW(directory.c_str(),nullptr)!=FALSE,"CPU collision directory");
    const auto sentinelPath=directory/L"sentinel"; { std::ofstream sentinel(sentinelPath,std::ios::binary); sentinel<<"keep"; }
    refused=false; try { Artifacts artifacts(directory); } catch(const std::exception&) { refused=true; }
    check(refused&&read(sentinelPath,100)==std::vector<std::uint8_t>({'k','e','e','p'}),"existing output directory and files never overwritten");
    DeleteFileW(sentinelPath.c_str()); RemoveDirectoryW(directory.c_str());
    std::cout<<"[PASS] Impostor vertex replay CPU="<<checks<<"; no GL/D3D initialization"<<std::endl;
}
static int run(int argc,wchar_t** argv)
{
    if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { cpu(); return 0; }
    require(argc==5&&std::wstring(argv[1])==L"--witness"&&std::wstring(argv[3])==L"--output",
        "usage: --cpu-only | --witness <source-vertex-inputs.bin> --output <new-directory>");
    const std::filesystem::path inputPath=std::filesystem::absolute(argv[2]),outputPath=std::filesystem::absolute(argv[4]);
    require(!std::filesystem::exists(outputPath),"output directory already exists; no GPU execution performed");
    const auto bytes=read(inputPath,ImpostorVertexWitness::maxFileBytes); ImpostorVertexWitness source; std::string diagnostic;
    if(!decodeImpostorVertexWitness(bytes,source,&diagnostic)) throw std::runtime_error("decode immutable vertex witness: "+diagnostic);
    if(!validInput(source,diagnostic)) throw std::runtime_error("validate vertex replay input: "+diagnostic);
    GLContext context; GLReplay oracle; const auto gl=oracle.run(source); json::object nativeMetadata;
    const auto native=nativeRun(source,oracle.luid,nativeMetadata); auto document=report(source,bytes,gl,native);
    document["inputWitness"]=inputPath.u8string(); document["GL"]=json::object{{"renderer",oracle.renderer},{"version",oracle.version},{"stockShaderFilesFNV1a64",oracle.shaderFiles},
        {"prefix","#version 420 core; VERTEX_SHADER=1; AVATAR_CLOTH=1 only for captured cloth-active body draws"}};
    document["native"]=std::move(nativeMetadata); const auto text=json::serialize(document); const auto glBytes=outputBytes(gl),nativeBytes=outputBytes(native);
    Artifacts artifacts(outputPath); artifacts.write(L"gl-vertex-output.f32",glBytes.data(),glBytes.size());
    artifacts.write(L"native-vertex-output.f32",nativeBytes.data(),nativeBytes.size()); artifacts.write(L"report.json",text.data(),text.size()); artifacts.complete=true;
    std::cout<<"[PASS] Vertex replay execution/artifacts: draws="<<source.draws.size()<<" vertices="<<source.vertices.size()
        <<"; parity remains diagnostic-only; report="<<outputPath.u8string()<<"/report.json"<<std::endl; return 0;
}
}
int wmain(int argc,wchar_t** argv)
{
    try { return vertex_replay::run(argc,argv); }
    catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<std::endl; return 1; }
}
