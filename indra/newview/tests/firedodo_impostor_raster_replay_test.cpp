// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded independent raster diagnostic. Never a source-parity acceptance gate.
// The input contains only saved VS outputs, triangle identities and observations.
#define wmain firedodo_included_vertex_replay_wmain
#include "firedodo_impostor_vertex_replay_test.cpp"
#undef wmain
#include "../firedodo_native_impostor_raster.h"
#include <cfloat>
#include <set>

namespace raster_replay
{
using namespace vertex_replay;
constexpr unsigned extent=512;
constexpr std::size_t pixelCount=std::size_t(extent)*extent;
constexpr float normalBound=.00006f,depthBound=2.f/16777215.f;
struct Probe {
    std::string id; std::array<unsigned,2> pixel{}; unsigned draw=0,triangle=0;
    std::array<unsigned,3> indices{}; AvatarDrawState state{};
    std::array<Output,3> gl{},native{};
    std::array<float,4> observedGL{},observedNative{};
    float observedGLDepth=1,observedNativeDepth=1;
};
struct Case {
    std::string name; ImpostorIdentity identity{}; std::uint64_t frame=0;
    std::vector<Probe> probes; json::object inputs;
};
static std::uint64_t integer(const json::value& value,std::uint64_t maximum=UINT64_MAX)
{
    std::uint64_t result=0;
    if(value.is_uint64()) result=value.as_uint64();
    else if(value.is_int64()&&value.as_int64()>=0) result=static_cast<std::uint64_t>(value.as_int64());
    else throw std::runtime_error("integer field must be an exact nonnegative JSON integer");
    require(result<=maximum,"bounded integer field"); return result;
}
static float number(const json::value& value)
{
    double result=0;
    if(value.is_double()) result=value.as_double();
    else if(value.is_int64()) result=static_cast<double>(value.as_int64());
    else if(value.is_uint64()) result=static_cast<double>(value.as_uint64());
    else throw std::runtime_error("numeric observation required");
    require(std::isfinite(result)&&std::abs(result)<=FLT_MAX,"finite binary32 observation");
    return static_cast<float>(result);
}
static bool flag(const json::value& value) { require(value.is_bool(),"boolean required"); return value.as_bool(); }
static std::string label(const json::value& value)
{
    require(value.is_string(),"identifier string required"); const std::string result(value.as_string());
    require(!result.empty()&&result.size()<=64,"bounded nonempty identifier");
    for(const auto ch:result) require((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9')||ch=='-'||ch=='_',"identifier has no path syntax");
    return result;
}
template<std::size_t N> static std::array<float,N> words(const json::value& value)
{
    const auto& array=value.as_array(); require(array.size()==N,"exact binary32 field width"); std::array<float,N> result{};
    for(std::size_t at=0;at<N;++at) { result[at]=scalar(static_cast<std::uint32_t>(integer(array[at],UINT32_MAX))); require(std::isfinite(result[at]),"finite saved binary32 word"); }
    return result;
}
static Output vertex(const json::value& value)
{
    const auto& obj=value.as_object(); Output result;
    result.clip=words<4>(obj.at("clipBits")); result.normal=words<3>(obj.at("normalBits")); result.uv=words<2>(obj.at("uvBits"));
    require(result.clip[3]>0,"diagnostic triangle has finite positive clip W");
    double norm=0; for(const auto lane:result.normal) norm+=double(lane)*lane;
    require(norm>0&&std::isfinite(norm),"defined saved normal"); return result;
}
static std::array<Output,3> vertices(const json::value& value)
{
    const auto& array=value.as_array(); require(array.size()==3,"exactly three saved triangle vertices");
    return {{vertex(array[0]),vertex(array[1]),vertex(array[2])}};
}
static void observation(const json::value& value,std::array<float,4>& normal,float& depth)
{
    const auto& obj=value.as_object(); const auto& array=obj.at("normal").as_array(); require(array.size()==4,"observed normal has four lanes");
    for(unsigned at=0;at<4;++at) { normal[at]=number(array[at]); require(normal[at]>=0&&normal[at]<=1,"UNORM observation range"); }
    depth=number(obj.at("depth")); require(depth>=0&&depth<=1,"normalized D24 observation range");
}
static std::vector<Case> parse(const json::value& value)
{
    const auto& root=value.as_object(); require(root.at("schema")=="firedodo-impostor-raster-probes-v1","exact raster probe schema");
    require(flag(root.at("diagnosticOnly"))&&!flag(root.at("parityAccepted")),"diagnostic scope cannot claim parity acceptance");
    const auto& cases=root.at("cases").as_array(); require(cases.size()==2,"exactly the two captured cases");
    std::vector<Case> result; std::set<std::string> identifiers;
    for(std::size_t at=0;at<cases.size();++at) {
        const auto& obj=cases[at].as_object(); Case current; current.name=label(obj.at("name"));
        require(current.name==(at==0?"self-planar":"self-depth"),"fixed unique case order");
        const auto& id=obj.at("identity").as_object();
        current.identity={integer(id.at("avatar")),integer(id.at("resource")),integer(id.at("generation")),integer(id.at("backend"))};
        require(current.identity.valid()&&current.identity.backend==1,"exact nonzero D3D12 source identity");
        current.frame=integer(obj.at("sourceFrame")); require(current.frame!=0,"nonzero original source frame");
        current.inputs=obj.at("inputs").as_object();
        const auto& size=obj.at("extent").as_object(); require(integer(size.at("width"))==extent&&integer(size.at("height"))==extent,"original 512 square viewport only");
        const auto& probes=obj.at("probes").as_array(); require(!probes.empty()&&probes.size()<=32,"one through 32 probes per case");
        for(const auto& item:probes) {
            const auto& p=item.as_object(); Probe probe; probe.id=label(p.at("id"));
            require(identifiers.insert(probe.id).second,"unique artifact/probe identifiers");
            require(!flag(p.at("ownershipProved")),"isolated alpha-free triangle cannot claim actual source ownership");
            const auto& pixel=p.at("pixelTop").as_array(); require(pixel.size()==2,"two pixel coordinates");
            for(unsigned lane=0;lane<2;++lane) probe.pixel[lane]=static_cast<unsigned>(integer(pixel[lane],extent-1));
            probe.draw=static_cast<unsigned>(integer(p.at("drawIndex"),63));
            probe.triangle=static_cast<unsigned>(integer(p.at("triangleIndexLocal"),1000000));
            const auto& indices=p.at("globalVertexIndices").as_array(); require(indices.size()==3,"three original indexed vertex identities");
            for(unsigned lane=0;lane<3;++lane) probe.indices[lane]=static_cast<unsigned>(integer(indices[lane],1000000));
            require(probe.indices[0]!=probe.indices[1]&&probe.indices[0]!=probe.indices[2]&&probe.indices[1]!=probe.indices[2],"nondegenerate indexed vertex identities");
            const auto& state=p.at("drawState").as_object(); probe.state.cullEnabled=flag(state.at("cullEnabled"));
            probe.state.cullFace=static_cast<unsigned>(integer(state.at("cullFace"),UINT32_MAX));
            probe.state.frontFace=static_cast<unsigned>(integer(state.at("frontFace"),UINT32_MAX));
            probe.state.depthTest=flag(state.at("depthTest")); probe.state.depthWrite=flag(state.at("depthWrite"));
            probe.state.depthFunction=static_cast<unsigned>(integer(state.at("depthFunction"),UINT32_MAX));
            require((probe.state.cullFace==GL_FRONT||probe.state.cullFace==GL_BACK)&&
                (probe.state.frontFace==GL_CCW||probe.state.frontFace==GL_CW)&&probe.state.depthFunction>=GL_NEVER&&probe.state.depthFunction<=GL_ALWAYS,"supported captured raster state");
            probe.gl=vertices(p.at("glVertices")); probe.native=vertices(p.at("nativeVertices"));
            observation(p.at("observedGL"),probe.observedGL,probe.observedGLDepth);
            observation(p.at("observedNative"),probe.observedNative,probe.observedNativeDepth); current.probes.push_back(std::move(probe));
        }
        result.push_back(std::move(current));
    }
    return result;
}
struct FullInput {
    ImpostorVertexWitness witness; Batch gl,native; json::object inputs;
};
static std::string checksum(const json::value& value)
{
    require(value.is_string()&&value.as_string().size()==16,"exact FNV64 declaration"); std::string result(value.as_string());
    for(auto& ch:result) { if(ch>='A'&&ch<='F') ch=char(ch-'A'+'a'); require((ch>='0'&&ch<='9')||(ch>='a'&&ch<='f'),"hex FNV64 declaration"); } return result;
}
static void boundBytes(const json::object& proof,const std::vector<std::uint8_t>& bytes,std::size_t maximum)
{
    require(!bytes.empty()&&bytes.size()<=maximum&&integer(proof.at("bytes"),maximum)==bytes.size(),"exact bounded frozen input byte count");
    require(checksum(proof.at("fnv1a64"))==hex(wire::hash(bytes,bytes.size())),"frozen input FNV64 checksum");
}
static json::object stateJSON(const AvatarDrawState& state)
{
    return {{"depthTest",state.depthTest},{"depthWrite",state.depthWrite},{"depthFunction",state.depthFunction},
        {"cullEnabled",state.cullEnabled},{"cullFace",state.cullFace},{"frontFace",state.frontFace}};
}
static FullInput decodeFull(const Case& current,const std::vector<std::uint8_t>& witnessBytes,const std::vector<std::uint8_t>& glBytes,const std::vector<std::uint8_t>& nativeBytes)
{
    FullInput result; std::string diagnostic;
    for(const auto* name:{"witness","glVertexOutput","nativeVertexOutput"}) result.inputs[name]=current.inputs.at(name);
    boundBytes(result.inputs.at("witness").as_object(),witnessBytes,ImpostorVertexWitness::maxFileBytes);
    require(decodeImpostorVertexWitness(witnessBytes,result.witness,&diagnostic),"decode frozen full-indexed witness: "+diagnostic);
    require(validInput(result.witness,diagnostic),"validate frozen full-indexed witness: "+diagnostic);
    require(sameImpostorIdentity(current.identity,result.witness.identity)&&current.frame==result.witness.snapshotIdentity.frame&&
        result.witness.extent.width==extent&&result.witness.extent.height==extent,"full-indexed witness exact identity/frame/extent binding");
    const auto outputs=[&](const std::vector<std::uint8_t>& bytes,const char* name) {
        boundBytes(result.inputs.at(name).as_object(),bytes,ImpostorVertexWitness::maxVertices*sizeof(Output));
        require(bytes.size()==result.witness.vertices.size()*sizeof(Output),"all captured vertex outputs retained once in original order");
        Batch value{current.identity,current.frame,{}}; value.outputs.resize(result.witness.vertices.size()); std::memcpy(value.outputs.data(),bytes.data(),bytes.size());
        require(validBatch(result.witness,value),"full-indexed output finite values and complete identity-bound batch"); return value;
    };
    result.gl=outputs(glBytes,"glVertexOutput"); result.native=outputs(nativeBytes,"nativeVertexOutput");
    for(const auto& probe:current.probes) {
        require(probe.draw<result.witness.draws.size(),"probe draw belongs to full original witness"); const auto& draw=result.witness.draws[probe.draw];
        require(probe.triangle<draw.indexCount/3&&stateJSON(probe.state)==stateJSON(result.witness.states[probe.draw]),"probe indexed triangle and raster state match frozen draw");
        for(unsigned lane=0;lane<3;++lane) {
            const auto index=result.witness.indices[draw.firstIndex+probe.triangle*3+lane]; require(index==probe.indices[lane],"probe original global index matches full topology");
            require(std::memcmp(&probe.gl[lane],&result.gl.outputs[index],sizeof(Output))==0&&std::memcmp(&probe.native[lane],&result.native.outputs[index],sizeof(Output))==0,"probe saved TF/SO words match full original output records");
        }
    }
    return result;
}
static FullInput loadFull(const Case& current)
{
    const auto file=[&](const char* name,std::size_t maximum) {
        const auto& proof=current.inputs.at(name).as_object(); const auto& declared=proof.at("path").as_string(); const std::string text(declared);
        require(!text.empty()&&text.find('\0')==std::string::npos,"unmodified nonempty frozen input path"); const auto path=std::filesystem::u8path(text);
        require(path.is_absolute(),"frozen input paths must be absolute and explicit"); return read(path,maximum);
    };
    const auto witness=file("witness",ImpostorVertexWitness::maxFileBytes),gl=file("glVertexOutput",ImpostorVertexWitness::maxVertices*sizeof(Output)),native=file("nativeVertexOutput",ImpostorVertexWitness::maxVertices*sizeof(Output));
    return decodeFull(current,witness,gl,native);
}
struct Image {
    std::vector<float> normal=std::vector<float>(pixelCount*4);
    std::vector<float> depth=std::vector<float>(pixelCount,1);
    std::vector<std::uint8_t> coverage=std::vector<std::uint8_t>(pixelCount);
    float lane(std::size_t pixel,unsigned index) const { return normal[pixel*4+index]; }
    void finish() {
        require(normal.size()==pixelCount*4&&depth.size()==pixelCount&&coverage.size()==pixelCount,"complete full-size raster planes");
        for(std::size_t at=0;at<pixelCount;++at) {
            require(std::isfinite(depth[at])&&depth[at]>=0&&depth[at]<=1,"finite normalized raster depth");
            for(unsigned lane=0;lane<4;++lane) require(std::isfinite(normal[at*4+lane])&&normal[at*4+lane]>=0&&normal[at*4+lane]<=1,"finite normalized raster normal");
            coverage[at]=normal[at*4+3]!=0?1u:0u;
        }
    }
};
static std::array<std::uint32_t,5> pixelWords(const Image& image,std::size_t at)
{
    return {{bits(image.normal[at*4]),bits(image.normal[at*4+1]),bits(image.normal[at*4+2]),bits(image.normal[at*4+3]),bits(image.depth[at])}};
}
static std::vector<std::uint8_t> encode(const Image& image)
{
    // Wholeframe lossless RLE: header six little-endian u32; records runLength,
    // four exact readback-normal float words, one exact readback-depth word.
    std::vector<std::uint32_t> words{0x52524446u,1,extent,extent,static_cast<std::uint32_t>(pixelCount),0};
    for(std::size_t at=0;at<pixelCount;) {
        const auto value=pixelWords(image,at); std::size_t end=at+1;
        while(end<pixelCount&&pixelWords(image,end)==value) ++end;
        words.push_back(static_cast<std::uint32_t>(end-at)); words.insert(words.end(),value.begin(),value.end()); ++words[5]; at=end;
    }
    std::vector<std::uint8_t> result(words.size()*4); std::memcpy(result.data(),words.data(),result.size()); return result;
}
static Image decode(const std::vector<std::uint8_t>& bytes)
{
    require(bytes.size()>=24&&bytes.size()<=24+pixelCount*24&&bytes.size()%4==0,"bounded RLE byte extent");
    std::vector<std::uint32_t> words(bytes.size()/4); std::memcpy(words.data(),bytes.data(),bytes.size());
    require(words[0]==0x52524446u&&words[1]==1&&words[2]==extent&&words[3]==extent&&words[4]==pixelCount&&words[5]<=pixelCount&&words.size()==6+std::size_t(words[5])*6,"exact RLE fullframe header and record count");
    Image result; std::size_t pixel=0;
    for(std::size_t at=6;at<words.size();at+=6) {
        const auto run=words[at]; require(run!=0&&run<=pixelCount-pixel,"bounded nonempty RLE run");
        for(unsigned lane=0;lane<5;++lane) require(std::isfinite(scalar(words[at+1+lane])),"finite encoded raster words");
        for(unsigned index=0;index<run;++index,++pixel) { for(unsigned lane=0;lane<4;++lane) result.normal[pixel*4+lane]=scalar(words[at+1+lane]); result.depth[pixel]=scalar(words[at+5]); }
    }
    require(pixel==pixelCount,"complete RLE fullframe without missing or truncated pixels"); result.finish(); return result;
}
static json::object compare(const Image& a,const Image& b)
{
    std::uint64_t coverage=0,normal=0,depth=0,unionCovered=0; double maximumNormal=0,maximumDepth=0;
    for(std::size_t at=0;at<pixelCount;++at) {
        coverage+=a.coverage[at]!=b.coverage[at]; unionCovered+=(a.coverage[at]!=0||b.coverage[at]!=0);
        float normalError=0; for(unsigned lane=0;lane<4;++lane) normalError=std::max(normalError,std::abs(a.lane(at,lane)-b.lane(at,lane)));
        const float depthError=std::abs(a.depth[at]-b.depth[at]); normal+=normalError>=normalBound; depth+=depthError>depthBound;
        maximumNormal=std::max(maximumNormal,double(normalError)); maximumDepth=std::max(maximumDepth,double(depthError));
    }
    return {{"samples",pixelCount},{"unionCoveredPixels",unionCovered},{"coverageXorPixels",coverage},
        {"normalMismatchPixels",normal},{"normalMaxError",maximumNormal},{"depthMismatchPixels",depth},
        {"depthMaxError",maximumDepth},{"depthMaxD24Steps",maximumDepth*16777215.},
        {"normalBound",normalBound},{"normalOperator",">="},{"depthBound",depthBound},{"depthOperator",">"},
        {"allPixelsCompared",true},{"parityAccepted",false}};
}
static json::object targeted(const Image& image,const Probe& probe,bool glObservation)
{
    const auto pixel=std::size_t(probe.pixel[1])*extent+probe.pixel[0]; const auto& observed=glObservation?probe.observedGL:probe.observedNative;
    const float depth=glObservation?probe.observedGLDepth:probe.observedNativeDepth;
    json::array normal,error; float maximum=0;
    for(unsigned lane=0;lane<4;++lane) { const float value=image.lane(pixel,lane),difference=std::abs(value-observed[lane]); normal.push_back(value); error.push_back(difference); maximum=std::max(maximum,difference); }
    const float depthError=std::abs(image.depth[pixel]-depth);
    return {{"isolatedCovered",image.coverage[pixel]!=0},{"normal",std::move(normal)},{"normalAbsError",std::move(error)},
        {"depth",image.depth[pixel]},{"depthAbsError",depthError},{"depthErrorD24Steps",double(depthError)*16777215.},
        {"normalAtOrAboveOriginalBound",maximum>=normalBound},{"depthAboveOriginalBound",depthError>depthBound},
        {"actualWinnerProved",false},{"observation",glObservation?"original-live-GL":"original-live-native"}};
}
struct Files {
    std::filesystem::path directory; std::vector<std::filesystem::path> created; std::uint64_t total=0; bool complete=false;
    explicit Files(const std::filesystem::path& path):directory(path) {
        require(!path.empty()&&path.has_filename(),"new named output directory required");
        require(CreateDirectoryW(path.c_str(),nullptr)!=FALSE,"output directory must not already exist");
    }
    void write(const std::string& name,const void* data,std::size_t bytes) {
        require(name.find('/')==std::string::npos&&name.find('\\')==std::string::npos&&name.size()<=180,"output filename cannot escape directory");
        require(created.size()<352&&bytes<=8u*1024u*1024u&&total+bytes<=64ull*1024ull*1024ull,"bounded full raster artifact set");
        const auto path=directory/std::filesystem::u8path(name); HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        require(file!=INVALID_HANDLE_VALUE,"create-only raster artifact"); created.push_back(path); DWORD written=0;
        const bool success=WriteFile(file,data,static_cast<DWORD>(bytes),&written,nullptr)!=FALSE&&written==bytes;
        const bool closed=CloseHandle(file)!=FALSE; require(success&&closed,"complete raster artifact write"); total+=bytes;
    }
    json::object image(const std::string& stem,const Image& value) {
        const auto name=stem+".f32-rle"; const auto bytes=encode(value); const auto restored=decode(bytes);
        require(std::memcmp(restored.normal.data(),value.normal.data(),value.normal.size()*4)==0&&std::memcmp(restored.depth.data(),value.depth.data(),value.depth.size()*4)==0,"fullframe RLE artifact preserves every exact readback word");
        write(name,bytes.data(),bytes.size()); return {{"planes",name},{"bytes",bytes.size()},{"fnv1a64",hex(wire::hash(bytes,bytes.size()))},{"rows","top-first"},{"width",extent},{"height",extent},
            {"storage","little-endian; header magic0x52524446/version1/width/height/pixels/runs; each record runLength/normal4 floatbits/depth floatbits; 24 bytes"},
            {"normalStorage","exact binary32 readback from RGBA16_UNORM; stock alpha .34"},{"depthStorage","exact API readback binary32 from D24; GL floats retained without requantization"},{"coverageStorage","derived exactly normalA!=0; no alpha discard replay"}};
    }
    ~Files() { if(!complete) { for(const auto& path:created) DeleteFileW(path.c_str()); RemoveDirectoryW(directory.c_str()); } }
};

struct GLRaster {
    GLApi api;
#define LOAD(type,name) type name=entry<type>(#name);
    LOAD(PFNGLGENFRAMEBUFFERSPROC,glGenFramebuffers) LOAD(PFNGLBINDFRAMEBUFFERPROC,glBindFramebuffer)
    LOAD(PFNGLFRAMEBUFFERTEXTURE2DPROC,glFramebufferTexture2D) LOAD(PFNGLCHECKFRAMEBUFFERSTATUSPROC,glCheckFramebufferStatus)
    LOAD(PFNGLDELETEFRAMEBUFFERSPROC,glDeleteFramebuffers) LOAD(PFNGLDRAWBUFFERSPROC,glDrawBuffers)
    LOAD(PFNGLFENCESYNCPROC,glFenceSync) LOAD(PFNGLCLIENTWAITSYNCPROC,glClientWaitSync) LOAD(PFNGLDELETESYNCPROC,glDeleteSync)
    LOAD(PFNGLDEBUGMESSAGECALLBACKPROC,glDebugMessageCallback) LOAD(PFNGLCLIPCONTROLPROC,glClipControl)
#undef LOAD
    GLuint program=0,vao=0,input=0,indices=0,framebuffer=0,normal=0,depth=0; std::uint64_t issues=0;
    static void APIENTRY debug(GLenum,GLenum,GLuint,GLenum severity,GLsizei,const GLchar* text,const void* user) {
        if(severity!=GL_DEBUG_SEVERITY_NOTIFICATION) { ++const_cast<GLRaster*>(static_cast<const GLRaster*>(user))->issues; std::cerr<<"GL debug: "<<text<<'\n'; }
    }
    GLRaster() {
        glDebugMessageCallback(debug,this); glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        program=api.glCreateProgram(); require(program!=0,"raster GL program");
        const auto attach=[&](GLenum type,const char* source) {
            const auto shader=api.glCreateShader(type); require(shader!=0,"raster GL shader"); api.glShaderSource(shader,1,&source,nullptr); api.glCompileShader(shader);
            GLint compiled=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&compiled);
            if(!compiled) { char text[8192]{}; api.glGetShaderInfoLog(shader,sizeof(text),nullptr,text); api.glDeleteShader(shader); throw std::runtime_error(std::string("GL raster shader: ")+text); }
            api.glAttachShader(program,shader); api.glDeleteShader(shader);
        };
        attach(GL_VERTEX_SHADER,R"(#version 420 core
layout(location=0) in vec4 clipInput; layout(location=1) in vec3 normalInput; layout(location=2) in vec2 uvInput;
out vec3 vary_normal; out vec2 vary_uv;
void main() { gl_Position=clipInput; vary_normal=normalInput; vary_uv=uvInput; }
)");
        attach(GL_FRAGMENT_SHADER,R"(#version 420 core
in vec3 vary_normal; layout(location=0) out vec4 packedNormal;
void main() { vec3 n=normalize(vary_normal); float f=sqrt(8*n.z+8); packedNormal=vec4(n.xy/f+.5,0,.34); }
)");
        api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked) { char text[8192]{}; api.glGetProgramInfoLog(program,sizeof(text),nullptr,text); throw std::runtime_error(std::string("GL raster link: ")+text); }
        api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao); api.glGenBuffers(1,&input); api.glBindBuffer(GL_ARRAY_BUFFER,input);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(Output)*3,nullptr,GL_STREAM_DRAW);
        const GLint counts[]={4,3,2}; const std::size_t offsets[]={offsetof(Output,clip),offsetof(Output,normal),offsetof(Output,uv)};
        for(GLuint at=0;at<3;++at) { api.glEnableVertexAttribArray(at); api.glVertexAttribPointer(at,counts[at],GL_FLOAT,GL_FALSE,sizeof(Output),reinterpret_cast<const void*>(offsets[at])); }
        api.glGenBuffers(1,&indices); api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indices); const std::array<GLuint,3> order{{0,1,2}};
        api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(order),order.data(),GL_STATIC_DRAW);
        glGenTextures(1,&normal); glBindTexture(GL_TEXTURE_2D,normal); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16,extent,extent,0,GL_RGBA,GL_UNSIGNED_SHORT,nullptr);
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,extent,extent,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);
        glGenFramebuffers(1,&framebuffer); glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,normal,0);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        const GLenum target=GL_COLOR_ATTACHMENT0; glDrawBuffers(1,&target); require(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"complete RGBA16/D24 GL framebuffer");
        glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE); glViewport(0,0,extent,extent); glDepthRange(0,1);
        glDisable(GL_BLEND); glDisable(GL_DITHER); glDisable(GL_MULTISAMPLE); glDisable(GL_SCISSOR_TEST); glDisable(GL_FRAMEBUFFER_SRGB);
        require(glGetError()==GL_NO_ERROR,"GL raster setup without error");
    }
    void begin(const Output* vertices,std::size_t vertexBytes,const std::uint32_t* order,std::size_t indexBytes) {
        api.glUseProgram(program); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,input);
        api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(vertexBytes),vertices,GL_STREAM_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indices); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(indexBytes),order,GL_STREAM_DRAW);
        glBindFramebuffer(GL_FRAMEBUFFER,framebuffer); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE);
        glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    }
    void draw(const AvatarDrawState& state,unsigned count,unsigned firstIndex) {
        if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        glCullFace(state.cullFace); glFrontFace(state.frontFace);
        if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
        glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
        glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(count),GL_UNSIGNED_INT,reinterpret_cast<const void*>(std::size_t(firstIndex)*4));
    }
    Image finish() {
        const auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0); require(fence!=nullptr,"GL raster retirement fence");
        const auto retired=glClientWaitSync(fence,GL_SYNC_FLUSH_COMMANDS_BIT,30000000000ull);
        if(retired!=GL_ALREADY_SIGNALED&&retired!=GL_CONDITION_SATISFIED) { std::cerr<<"FAIL: GL raster retirement uncertain; diagnostic process terminates without releasing submitted owners\n"<<std::flush; ExitProcess(2); }
        glDeleteSync(fence); Image bottom,result; glPixelStorei(GL_PACK_ALIGNMENT,1); glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(0,0,extent,extent,GL_RGBA,GL_FLOAT,bottom.normal.data()); glReadPixels(0,0,extent,extent,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.depth.data());
        for(unsigned y=0;y<extent;++y) {
            std::copy_n(bottom.normal.data()+std::size_t(extent-1-y)*extent*4,extent*4,result.normal.data()+std::size_t(y)*extent*4);
            std::copy_n(bottom.depth.data()+std::size_t(extent-1-y)*extent,extent,result.depth.data()+std::size_t(y)*extent);
        }
        result.finish(); require(glGetError()==GL_NO_ERROR&&issues==0,"zero unfiltered GL warnings/errors"); return result;
    }
    Image run(const Probe& probe) {
        const std::array<std::uint32_t,3> order{{0,1,2}}; begin(probe.gl.data(),sizeof(probe.gl),order.data(),sizeof(order)); draw(probe.state,3,0); return finish();
    }
    Image runFull(const FullInput& full) {
        begin(full.gl.outputs.data(),full.gl.outputs.size()*sizeof(Output),full.witness.indices.data(),full.witness.indices.size()*4);
        for(std::size_t at=0;at<full.witness.draws.size();++at) { const auto& current=full.witness.draws[at]; draw(full.witness.states[at],current.indexCount,current.firstIndex); }
        return finish();
    }
    ~GLRaster() {
        glDebugMessageCallback(nullptr,nullptr); api.glUseProgram(0); if(input) api.glDeleteBuffers(1,&input); if(indices) api.glDeleteBuffers(1,&indices);
        if(vao) api.glDeleteVertexArrays(1,&vao); if(framebuffer) glDeleteFramebuffers(1,&framebuffer); if(normal) glDeleteTextures(1,&normal); if(depth) glDeleteTextures(1,&depth); if(program) api.glDeleteProgram(program);
    }
};

static const std::string hlsl=std::string(nativeImpostorRasterPositionShader())+R"(
cbuffer Mode:register(b0) { uint mode; uint packedViewport; };
struct In { float4 clip:POSITION; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
struct Out { float4 clip:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
Out vs(In input) {
    Out output; output.clip=input.clip; output.normal=input.normal; output.uv=input.uv;
    if(mode==1||mode==2) { precise float sum=input.clip.z+input.clip.w; precise float z=sum*.5; output.clip.z=z; }
    if(mode==2) {
        precise float nx=input.clip.x/input.clip.w; precise float ny=input.clip.y/input.clip.w;
        precise float x0=nx*.5; precise float x1=x0+.5; precise float x2=x1*512;
        precise float y0=ny*.5; precise float y1=y0+.5; precise float y2=y1*512;
        precise float x3=x2*256; precise float y3=y2*256;
        precise float sx=round(x3)/256; precise float sy=round(y3)/256;
        precise float x4=sx/256; precise float y4=sy/256;
        precise float x5=x4-1; precise float y5=y4-1;
        precise float cx=x5*input.clip.w; precise float cy=y5*input.clip.w;
        output.clip.x=cx; output.clip.y=cy;
    }
    if(mode==3) output.clip=firedodoImpostorRasterPosition(output.clip,packedViewport);
    return output;
}
float4 ps(Out input):SV_Target0 { float3 n=normalize(input.normal); float f=sqrt(8*n.z+8); return float4(n.xy/f+.5,0,.34); }
)";
struct NativeRaster {
    Com<ID3D12Device> device; Com<ID3D12CommandQueue> queue; Com<ID3D12InfoQueue> info; Com<ID3D12RootSignature> root;
    Com<ID3DBlob> vs,ps; json::object metadata;
    struct Pipeline { AvatarDrawState state{}; Com<ID3D12PipelineState> value; }; std::vector<Pipeline> pipelines;
    explicit NativeRaster(const LUID& luid) {
        Com<ID3D12Debug> debug; hr(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)),"D3D12 raster debug layer"); debug->EnableDebugLayer();
        Com<IDXGIFactory6> factory; hr(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)),"DXGI raster factory"); Com<IDXGIAdapter1> adapter;
        hr(factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter)),"exact GL physical adapter LUID"); DXGI_ADAPTER_DESC1 description{}; hr(adapter->GetDesc1(&description),"raster adapter description");
        require((description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)==0,"hardware raster adapter");
        hr(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)),"D3D12 raster device"); hr(device.As(&info),"raster debug queue");
        D3D12_COMMAND_QUEUE_DESC desc{}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT; hr(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue)),"raster direct queue");
        D3D12_ROOT_PARAMETER parameter{}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; parameter.Constants={0,0,2}; parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
        D3D12_ROOT_SIGNATURE_DESC rootDesc{1,&parameter,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT}; Com<ID3DBlob> serialized,error;
        hr(D3D12SerializeRootSignature(&rootDesc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error),"raster root serialization");
        hr(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root)),"raster root");
        vs=compile(hlsl,"vs","vs_5_0"); ps=compile(hlsl,"ps","ps_5_0");
        const std::string shared=nativeImpostorRasterPositionShader(); const std::vector<std::uint8_t> sharedBytes(shared.begin(),shared.end());
        metadata={{"samePhysicalAdapterByLuid",true},{"adapterLuidLow",description.AdapterLuid.LowPart},{"adapterLuidHigh",description.AdapterLuid.HighPart},
            {"compileFlags","D3DCOMPILE_ENABLE_STRICTNESS; flags2=0; candidate temporaries precise"},{"unfilteredDebugIssues",0},
            {"mode3SharedFunction","nativeImpostorRasterPositionShader()/firedodoImpostorRasterPosition"},
            {"mode3SharedHLSLFNV1a64",hex(wire::hash(sharedBytes,sharedBytes.size()))},
            {"mode3PackedViewport",static_cast<std::uint32_t>(packImpostorAvatarRasterViewport(extent,extent))}};
    }
    ID3D12PipelineState* pipeline(const AvatarDrawState& state) {
        for(const auto& entry:pipelines) if(entry.state.depthTest==state.depthTest&&entry.state.depthWrite==state.depthWrite&&entry.state.depthFunction==state.depthFunction&&entry.state.cullEnabled==state.cullEnabled&&entry.state.cullFace==state.cullFace&&entry.state.frontFace==state.frontFace) return entry.value.Get();
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root.Get(); desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        const D3D12_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,offsetof(Output,clip),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,offsetof(Output,normal),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,offsetof(Output,uv),D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA,0}};
        desc.InputLayout={layout,3}; desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; desc.NumRenderTargets=1;
        desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_UNORM; desc.DSVFormat=DXGI_FORMAT_D24_UNORM_S8_UINT; desc.SampleMask=UINT_MAX; desc.SampleDesc.Count=1;
        desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; desc.RasterizerState.CullMode=!state.cullEnabled?D3D12_CULL_MODE_NONE:state.cullFace==GL_BACK?D3D12_CULL_MODE_BACK:D3D12_CULL_MODE_FRONT;
        desc.RasterizerState.FrontCounterClockwise=state.frontFace==GL_CCW?TRUE:FALSE; desc.RasterizerState.DepthClipEnable=TRUE;
        auto& blend=desc.BlendState.RenderTarget[0]; blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE; blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
        blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD; blend.LogicOp=D3D12_LOGIC_OP_NOOP; blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
        desc.DepthStencilState.DepthEnable=state.depthTest?TRUE:FALSE; desc.DepthStencilState.DepthWriteMask=state.depthWrite?D3D12_DEPTH_WRITE_MASK_ALL:D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthStencilState.DepthFunc=static_cast<D3D12_COMPARISON_FUNC>(state.depthFunction-GL_NEVER+1);
        desc.DepthStencilState.StencilReadMask=desc.DepthStencilState.StencilWriteMask=D3D12_DEFAULT_STENCIL_READ_MASK;
        desc.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS}; desc.DepthStencilState.BackFace=desc.DepthStencilState.FrontFace;
        Pipeline result; result.state=state; hr(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&result.value)),"isolated indexed raster pipeline"); pipelines.push_back(std::move(result)); return pipelines.back().value.Get();
    }
    static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&barrier);
    }
    Image render(const std::vector<Output>& input,const std::vector<std::uint32_t>& order,const std::vector<AvatarDraw>& draws,const std::vector<AvatarDrawState>& states,unsigned mode) {
        require(mode<4&&!draws.empty()&&draws.size()==states.size(),"bounded native raster mode and complete captured draw list");
        const auto vertexBytes=input.size()*sizeof(Output),indexBytes=order.size()*4;
        auto vertices=buffer(device.Get(),vertexBytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); upload(vertices.Get(),input.data(),vertexBytes);
        auto indices=buffer(device.Get(),indexBytes,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ); upload(indices.Get(),order.data(),indexBytes);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC colorDesc{}; colorDesc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        colorDesc.Width=colorDesc.Height=extent; colorDesc.DepthOrArraySize=colorDesc.MipLevels=1; colorDesc.Format=DXGI_FORMAT_R16G16B16A16_UNORM; colorDesc.SampleDesc.Count=1; colorDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE colorClear{}; colorClear.Format=colorDesc.Format; Com<ID3D12Resource> normal,depth;
        hr(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&colorDesc,D3D12_RESOURCE_STATE_RENDER_TARGET,&colorClear,IID_PPV_ARGS(&normal)),"raster normal target");
        auto depthDesc=colorDesc; depthDesc.Format=DXGI_FORMAT_R24G8_TYPELESS; depthDesc.Flags=D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE depthClear{}; depthClear.Format=DXGI_FORMAT_D24_UNORM_S8_UINT; depthClear.DepthStencil.Depth=1;
        hr(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&depthDesc,D3D12_RESOURCE_STATE_DEPTH_WRITE,&depthClear,IID_PPV_ARGS(&depth)),"raster D24 target");
        Com<ID3D12DescriptorHeap> rtv,dsv; D3D12_DESCRIPTOR_HEAP_DESC heapDesc{}; heapDesc.NumDescriptors=1; heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hr(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&rtv)),"raster RTV heap"); heapDesc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hr(device->CreateDescriptorHeap(&heapDesc,IID_PPV_ARGS(&dsv)),"raster DSV heap");
        const auto colorHandle=rtv->GetCPUDescriptorHandleForHeapStart(),depthHandle=dsv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(normal.Get(),nullptr,colorHandle);
        D3D12_DEPTH_STENCIL_VIEW_DESC depthView{}; depthView.Format=DXGI_FORMAT_D24_UNORM_S8_UINT; depthView.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D; device->CreateDepthStencilView(depth.Get(),&depthView,depthHandle);
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT colorFoot{},depthFoot{}; UINT64 colorBytes=0,depthBytes=0;
        device->GetCopyableFootprints(&colorDesc,0,1,0,&colorFoot,nullptr,nullptr,&colorBytes); device->GetCopyableFootprints(&depthDesc,0,1,0,&depthFoot,nullptr,nullptr,&depthBytes);
        auto colorRead=buffer(device.Get(),static_cast<std::size_t>(colorBytes),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
        auto depthRead=buffer(device.Get(),static_cast<std::size_t>(depthBytes),D3D12_HEAP_TYPE_READBACK,D3D12_RESOURCE_STATE_COPY_DEST);
        CloudCommandContext commands; hr(commands.create(device.Get(),queue.Get()),"raster command owner"); hr(commands.begin(pipeline(states[0])),"begin indexed raster command"); auto* list=commands.list();
        list->SetGraphicsRootSignature(root.Get()); const std::array<std::uint32_t,2> constants{{mode,static_cast<std::uint32_t>(packImpostorAvatarRasterViewport(extent,extent))}};
        list->SetGraphicsRoot32BitConstants(0,static_cast<UINT>(constants.size()),constants.data(),0);
        const D3D12_VIEWPORT viewport{0,0,float(extent),float(extent),0,1}; const D3D12_RECT scissor{0,0,extent,extent}; list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(1,&colorHandle,TRUE,&depthHandle); list->ClearRenderTargetView(colorHandle,colorClear.Color,0,nullptr); list->ClearDepthStencilView(depthHandle,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
        const D3D12_VERTEX_BUFFER_VIEW vertexView{vertices->GetGPUVirtualAddress(),static_cast<UINT>(vertexBytes),sizeof(Output)}; const D3D12_INDEX_BUFFER_VIEW indexView{indices->GetGPUVirtualAddress(),static_cast<UINT>(indexBytes),DXGI_FORMAT_R32_UINT};
        list->IASetVertexBuffers(0,1,&vertexView); list->IASetIndexBuffer(&indexView); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for(std::size_t at=0;at<draws.size();++at) { list->SetPipelineState(pipeline(states[at])); list->DrawIndexedInstanced(draws[at].indexCount,1,draws[at].firstIndex,0,0); }
        transition(list,normal.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE); transition(list,depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION dst{},src{}; src.pResource=normal.Get(); src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; dst.pResource=colorRead.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=colorFoot; list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        src.pResource=depth.Get(); dst.pResource=depthRead.Get(); dst.PlacedFootprint=depthFoot; list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
        const auto submitted=commands.submit(); if(FAILED(submitted)||FAILED(commands.wait(30000))) { std::cerr<<"FAIL: D3D raster retirement uncertain; diagnostic process terminates without releasing submitted owners\n"<<std::flush; ExitProcess(2); }
        Image result; void* mapped=nullptr; const D3D12_RANGE empty{}; const D3D12_RANGE colorRange{0,static_cast<SIZE_T>(colorBytes)}; hr(colorRead->Map(0,&colorRange,&mapped),"raster normal readback");
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent*4;++x) { std::uint16_t word=0; std::memcpy(&word,static_cast<const std::uint8_t*>(mapped)+colorFoot.Offset+std::size_t(y)*colorFoot.Footprint.RowPitch+x*2,2); result.normal[std::size_t(y)*extent*4+x]=float(word)/65535.f; }
        colorRead->Unmap(0,&empty); const D3D12_RANGE depthRange{0,static_cast<SIZE_T>(depthBytes)}; hr(depthRead->Map(0,&depthRange,&mapped),"raster depth readback");
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) { std::uint32_t word=0; std::memcpy(&word,static_cast<const std::uint8_t*>(mapped)+depthFoot.Offset+std::size_t(y)*depthFoot.Footprint.RowPitch+x*4,4); result.depth[std::size_t(y)*extent+x]=float(word&0xffffffu)/16777215.f; }
        depthRead->Unmap(0,&empty); result.finish();
        std::uint64_t issues=0; for(UINT64 at=0;at<info->GetNumStoredMessages();++at) {
            SIZE_T bytes=0; hr(info->GetMessage(at,nullptr,&bytes),"raster debug message size"); std::vector<std::uint8_t> storage(bytes); auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data()); hr(info->GetMessage(at,message,&bytes),"raster debug message");
            if(message->Severity<=D3D12_MESSAGE_SEVERITY_WARNING) { ++issues; std::cerr<<"D3D debug: "<<message->pDescription<<'\n'; }
        }
        require(issues==0,"zero unfiltered D3D12 raster warnings/errors/corruption"); return result;
    }
    Image run(const Probe& probe,unsigned mode) {
        const auto& input=(mode==0||mode==3)?probe.native:probe.gl; AvatarDraw draw; draw.firstIndex=draw.firstVertex=0; draw.indexCount=draw.vertexCount=3;
        return render(std::vector<Output>(input.begin(),input.end()),{0,1,2},{draw},{probe.state},mode);
    }
    Image runFull(const FullInput& full,unsigned mode) {
        const auto& input=(mode==0||mode==3)?full.native.outputs:full.gl.outputs;
        return render(input,full.witness.indices,full.witness.draws,full.witness.states,mode);
    }
};

static Probe control()
{
    Probe value; value.id="synthetic-positive-control"; value.pixel={{256,256}}; value.indices={{0,1,2}};
    value.state.cullEnabled=false; value.state.depthTest=value.state.depthWrite=true; value.state.depthFunction=GL_LEQUAL;
    value.gl[0].clip={{-.5f,-.5f,0,1}}; value.gl[1].clip={{.5f,-.5f,0,1}}; value.gl[2].clip={{0,.5f,0,1}};
    for(unsigned at=0;at<3;++at) { value.gl[at].normal={{0,0,1}}; value.native[at]=value.gl[at]; value.native[at].clip[2]=.5f; }
    value.observedGL=value.observedNative={{.5f,.5f,0,.34f}}; value.observedGLDepth=value.observedNativeDepth=.5f; return value;
}
static json::object scope()
{
    return {{"schema","firedodo-impostor-raster-replay-v1"},{"diagnosticOnly",true},{"parityAccepted",false},
        {"sourceParityStatus","not-accepted-original-fail-retained"},{"fullSceneParityStatus","not-measured"},
        {"actualOwnershipProved",false},{"textureAlphaReplay",false},{"attachmentGeometryReplay",false},{"originalViewerCompilerContext",false},
        {"normalFormat","RGBA16_UNORM"},{"depthFormat","D24_UNORM_S8_UINT"},{"sampleCount",1},
        {"pixelMath","GL lower-left viewport; D3D top-left viewport; stored planes top-first"},
        {"normalBound",normalBound},{"normalOperator",">="},{"depthBound",depthBound},{"depthOperator",">"},
        {"candidate","diagnostic only: precise binary32 lower-left XY viewport; nearest-even 1/256 snap; inverse viewport to clip XY; tf-gl-viewport-snap uses GL TF clip with late .5*(Z+W); so-gl-viewport-snap uses native SO clip and preserves native Z/W"}};
}
static bool sameTriangle(const Probe& a,const Probe& b)
{
    return a.draw==b.draw&&a.triangle==b.triangle&&a.indices==b.indices;
}
static bool sameInput(const Probe& a,const Probe& b)
{
    return std::memcmp(a.gl.data(),b.gl.data(),sizeof(a.gl))==0&&std::memcmp(a.native.data(),b.native.data(),sizeof(a.native))==0&&
        a.state.cullEnabled==b.state.cullEnabled&&a.state.cullFace==b.state.cullFace&&a.state.frontFace==b.state.frontFace&&
        a.state.depthTest==b.state.depthTest&&a.state.depthWrite==b.state.depthWrite&&a.state.depthFunction==b.state.depthFunction;
}
static std::vector<std::vector<const Probe*>> groups(const Case& current)
{
    std::vector<std::vector<const Probe*>> result;
    for(const auto& probe:current.probes) {
        bool found=false;
        for(auto& group:result) if(sameTriangle(*group[0],probe)) { require(sameInput(*group[0],probe),"duplicate triangle identity requires byte-identical saved outputs and raster state"); group.push_back(&probe); found=true; break; }
        if(!found) result.push_back({&probe});
    }
    return result;
}
static json::array targets(const Image& image,const std::vector<const Probe*>& references)
{
    json::array result; for(const auto* probe:references) result.push_back(json::object{{"probeId",probe->id},{"pixelTop",json::array{probe->pixel[0],probe->pixel[1]}},
        {"againstObservedGL",targeted(image,*probe,true)},{"againstObservedNative",targeted(image,*probe,false)}}); return result;
}
static json::object runProbe(const Case& current,const std::vector<const Probe*>& references,GLRaster& gl,NativeRaster& native,Files& files,bool synthetic)
{
    require(!references.empty(),"nonempty isolated triangle reference list"); const auto& probe=*references[0];
    const auto reference=gl.run(probe); const auto stem=current.name+"--"+probe.id;
    json::object result={{"id",probe.id},{"synthetic",synthetic},{"pixelTop",json::array{probe.pixel[0],probe.pixel[1]}},
        {"drawIndex",probe.draw},{"triangleIndexLocal",probe.triangle},{"globalVertexIndices",json::array{probe.indices[0],probe.indices[1],probe.indices[2]}},
        {"ownershipProved",false},{"pixelReferenceCount",references.size()},{"GLArtifacts",files.image(stem+"--gl",reference)},
        {"GLTargetReferences",targets(reference,references)}};
    const std::array<const char*,4> modes{{"native-so-baseline","tf-late-depth","tf-gl-viewport-snap","so-gl-viewport-snap"}}; json::array comparisons;
    for(unsigned at=0;at<modes.size();++at) {
        const auto image=native.run(probe,at); auto metric=compare(reference,image);
        if(synthetic) require(integer(metric.at("unionCoveredPixels"))>0&&integer(metric.at("coverageXorPixels"))==0&&integer(metric.at("normalMismatchPixels"))==0&&integer(metric.at("depthMismatchPixels"))==0,"stable synthetic positive control must agree at original bounds");
        comparisons.push_back(json::object{{"mode",modes[at]},{"allPixelComparisonToGL",std::move(metric)},
            {"targetReferences",targets(image,references)},
            {"artifacts",files.image(stem+"--"+modes[at],image)}});
    }
    result["nativeModes"]=std::move(comparisons); return result;
}
static std::string nativeLateDepthGeometryShader()
{
    std::string result=nativeImpostorRasterPositionShader();
    result+=R"(
struct V { float4 position:SV_Position; float3 normal:NORMAL; float2 uv:TEXCOORD0; };
[maxvertexcount(1)] void gs(point V input[1],inout PointStream<V> stream) {
    V output=input[0];
    precise float sum=output.position.z+output.position.w;
    precise float z=sum*.5;
    output.position.z=z;
    output.position=firedodoImpostorRasterPosition(output.position,)";
    result+=std::to_string(static_cast<std::uint32_t>(packImpostorAvatarRasterViewport(extent,extent)));
    result+=R"(u);
    stream.Append(output);
}
)";
    return result;
}
static json::object nativeCandidateProof(const Case& current,const FullInput& full,const Batch& candidate,
    json::object metadata,const std::string& shader,const std::string& geometry,Files& files)
{
    require(validBatch(full.witness,candidate),"actual native VS candidate has complete original identity-bound output");
    require(metadata.at("originalGLZRowRestored").as_bool()&&!metadata.at("shaderOverrideUsed").as_bool()&&metadata.at("canonicalNativeVSUnchanged").as_bool()&&
        metadata.at("geometryOverrideUsed").as_bool()&&!metadata.at("usesSavedGLTFVertexOutputs").as_bool(),"candidate provenance is canonical native VS with only GL Z-row restored and separate late-depth GS");
    const auto stem=current.name+"--native-vs-late-depth-viewport-snap"; const auto output=outputBytes(candidate);
    const std::vector<std::uint8_t> shaderBytes(shader.begin(),shader.end());
    const auto shaderFNV=hex(wire::hash(shaderBytes,shaderBytes.size())); require(std::string(metadata.at("hlslSourceFNV1a64").as_string())==shaderFNV,"candidate saved HLSL matches actually compiled source");
    const std::vector<std::uint8_t> geometryBytes(geometry.begin(),geometry.end()); const auto geometryFNV=hex(wire::hash(geometryBytes,geometryBytes.size()));
    require(std::string(metadata.at("geometrySourceFNV1a64").as_string())==geometryFNV,"candidate saved GS matches actually compiled source");
    files.write(stem+".f32",output.data(),output.size()); files.write(stem+".canonical-vs.hlsl",shader.data(),shader.size()); files.write(stem+".gs.hlsl",geometry.data(),geometry.size());
    return {{"schema","firedodo-impostor-native-vs-raster-candidate-v1"},{"diagnosticOnly",true},{"parityAccepted",false},
        {"mode","native-vs-late-depth-viewport-snap"},{"architecture","canonical-native-vs-plus-separate-point-gs"},{"sourceFrame",current.frame},
        {"identity",json::object{{"avatar",current.identity.avatar},{"resource",current.identity.resource},{"generation",current.identity.generation},{"backend",current.identity.backend}}},
        {"drawCount",full.witness.draws.size()},{"vertexCount",candidate.outputs.size()},{"indexCount",full.witness.indices.size()},
        {"inputWitness",full.inputs.at("witness")},{"nativeVerticesEvaluated",true},{"usesSavedGLTFVertexOutputs",false},{"canonicalVS","nativeAvatarShader()"},
        {"shaderSource",json::object{{"file",stem+".canonical-vs.hlsl"},{"bytes",shader.size()},{"fnv1a64",shaderFNV}}},
        {"geometrySource",json::object{{"file",stem+".gs.hlsl"},{"bytes",geometry.size()},{"fnv1a64",geometryFNV}}},
        {"output",json::object{{"file",stem+".f32"},{"bytes",output.size()},{"fnv1a64",hex(wire::hash(output,output.size()))},{"recordBytes",sizeof(Output)},
            {"layout","clip4-normal3-uv2; native final D3D clip convention; original global vertex order"}}},
        {"nativeMetadata",std::move(metadata)}};
}
static json::object runFull(const Case& current,const FullInput& full,const Batch& candidate,const json::object& candidateProof,GLRaster& gl,NativeRaster& native,Files& files)
{
    const auto reference=gl.runFull(full); json::array draws;
    for(std::size_t at=0;at<full.witness.draws.size();++at) {
        const auto& draw=full.witness.draws[at]; draws.push_back(json::object{{"firstVertex",draw.firstVertex},{"vertexCount",draw.vertexCount},
            {"firstIndex",draw.firstIndex},{"indexCount",draw.indexCount},{"body",draw.body},{"drawState",stateJSON(full.witness.states[at])}});
    }
    const auto stem=current.name+"--full-indexed";
    json::object result={{"diagnosticOnly",true},{"parityAccepted",false},{"sourceParityStatus","not-accepted-original-fail-retained"},
        {"scope","all-captured-deferred-avatar-indexed-geometry-neutral-opaque"},{"sourceFrame",current.frame},
        {"identity",json::object{{"avatar",current.identity.avatar},{"resource",current.identity.resource},{"generation",current.identity.generation},{"backend",current.identity.backend}}},
        {"drawCount",full.witness.draws.size()},{"vertexCount",full.gl.outputs.size()},{"indexCount",full.witness.indices.size()},
        {"inputs",full.inputs},{"textureAlphaReplay",false},{"attachmentGeometryReplay",false},{"actualOwnershipProved",false},
        {"omittedSimpleAttachmentDrawsContext",full.witness.census.simpleAttachmentDraws},
        {"blendReplay",false},{"materialReplay",false},{"alphaDiscardReplay",false},{"draws",std::move(draws)},
        {"GLArtifacts",files.image(stem+"--gl",reference)},{"GLCoveredPixels",static_cast<std::uint64_t>(std::count(reference.coverage.begin(),reference.coverage.end(),std::uint8_t(1)))}};
    const std::array<const char*,4> modes{{"native-so-baseline","tf-late-depth","tf-gl-viewport-snap","so-gl-viewport-snap"}}; json::array comparisons;
    for(unsigned at=0;at<modes.size();++at) {
        const auto image=native.runFull(full,at); comparisons.push_back(json::object{{"mode",modes[at]},{"allPixelComparisonToGL",compare(reference,image)},
            {"artifacts",files.image(stem+"--"+modes[at],image)}});
    }
    const auto image=native.render(candidate.outputs,full.witness.indices,full.witness.draws,full.witness.states,0);
    comparisons.push_back(json::object{{"mode","native-vs-late-depth-viewport-snap"},{"allPixelComparisonToGL",compare(reference,image)},
        {"artifacts",files.image(stem+"--native-vs-late-depth-viewport-snap",image)}});
    result["nativeVertexCandidateProof"]=candidateProof;
    result["nativeModes"]=std::move(comparisons); return result;
}
static json::value fixture()
{
    const auto p=control(); const auto encode=[](const Output& vertex) {
        json::array c,n,u; for(const auto lane:vertex.clip)c.push_back(bits(lane)); for(const auto lane:vertex.normal)n.push_back(bits(lane)); for(const auto lane:vertex.uv)u.push_back(bits(lane));
        return json::object{{"clipBits",std::move(c)},{"normalBits",std::move(n)},{"uvBits",std::move(u)}};
    };
    json::array cases;
    for(unsigned at=0;at<2;++at) {
        json::array g,n; for(unsigned lane=0;lane<3;++lane) { g.push_back(encode(p.gl[lane])); n.push_back(encode(p.native[lane])); }
        json::object probe={{"id",at==0?"planar-control":"depth-control"},{"pixelTop",json::array{256,256}},{"drawIndex",0},{"triangleIndexLocal",0},
            {"globalVertexIndices",json::array{0,1,2}},{"ownershipProved",false},
            {"drawState",json::object{{"cullEnabled",false},{"cullFace",GL_BACK},{"frontFace",GL_CCW},{"depthTest",true},{"depthWrite",true},{"depthFunction",GL_LEQUAL}}},
            {"glVertices",std::move(g)},{"nativeVertices",std::move(n)},
            {"observedGL",json::object{{"normal",json::array{.5,.5,0,.34}},{"depth",.5}}},
            {"observedNative",json::object{{"normal",json::array{.5,.5,0,.34}},{"depth",.5}}}};
        cases.push_back(json::object{{"name",at==0?"self-planar":"self-depth"},{"identity",json::object{{"avatar",37},{"resource",38},{"generation",39+at},{"backend",1}}},
            {"sourceFrame",106875+at},{"extent",json::object{{"width",extent},{"height",extent}}},{"inputs",json::object{}},{"probes",json::array{std::move(probe)}}});
    }
    return json::object{{"schema","firedodo-impostor-raster-probes-v1"},{"diagnosticOnly",true},{"parityAccepted",false},{"cases",std::move(cases)}};
}
static json::object& firstProbe(json::value& value) { return value.as_object().at("cases").as_array()[0].as_object().at("probes").as_array()[0].as_object(); }
static void fullCPU()
{
    auto current=parse(fixture())[0]; auto witness=vertex_replay::fixture(); witness.identity=current.identity;
    witness.snapshotIdentity.frame=current.frame; witness.extent={extent,extent}; current.probes[0].state=witness.states[0];
    std::vector<std::uint8_t> witnessBytes; std::string diagnostic; check(encodeImpostorVertexWitness(witness,witnessBytes,&diagnostic),"full replay fixture encodes valid original indexed witness");
    Batch gl{current.identity,current.frame,{}},native=gl;
    for(std::size_t at=0;at<witness.vertices.size();++at) { gl.outputs.push_back(current.probes[0].gl[at%3]); native.outputs.push_back(current.probes[0].native[at%3]); }
    const auto glBytes=outputBytes(gl),nativeBytes=outputBytes(native);
    const auto proof=[](const std::vector<std::uint8_t>& bytes) { return json::object{{"path","C:\\frozen-input-unused-in-cpu"},{"bytes",bytes.size()},{"fnv1a64",hex(wire::hash(bytes,bytes.size()))}}; };
    current.inputs={{"witness",proof(witnessBytes)},{"glVertexOutput",proof(glBytes)},{"nativeVertexOutput",proof(nativeBytes)}};
    const auto decoded=decodeFull(current,witnessBytes,glBytes,nativeBytes);
    check(decoded.witness.draws.size()==2&&decoded.witness.indices==witness.indices&&decoded.gl.outputs.size()==6,"full replay binds every original vertex/index/draw in original order");
    const auto rejected=[&](const Case& value,const std::vector<std::uint8_t>& w,const std::vector<std::uint8_t>& g,const std::vector<std::uint8_t>& n) {
        try { (void)decodeFull(value,w,g,n); return false; } catch(const std::exception&) { return true; }
    };
    auto bad=current; ++bad.identity.generation; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"full witness generation binding mismatch rejected");
    bad=current; ++bad.frame; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"full witness source frame binding mismatch rejected");
    bad=current; bad.inputs.at("glVertexOutput").as_object()["fnv1a64"]="0000000000000000"; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"frozen output checksum mismatch rejected");
    bad=current; bad.inputs.at("witness").as_object()["bytes"]=witnessBytes.size()+1; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"full witness declaration byte mismatch rejected");
    auto bytes=glBytes; bytes.pop_back(); bad=current; bad.inputs["glVertexOutput"]=proof(bytes); check(rejected(bad,witnessBytes,bytes,nativeBytes),"truncated full output count rejected despite matching file checksum");
    bytes=nativeBytes; const std::uint32_t nan=0x7fc00000u; std::memcpy(bytes.data()+bytes.size()-sizeof(Output)+16,&nan,4);
    bad=current; bad.inputs["nativeVertexOutput"]=proof(bytes); check(rejected(bad,witnessBytes,glBytes,bytes),"nonfinite unselected full output vertex rejected");
    bad=current; ++bad.probes[0].indices[2]; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"probe indices bound to actual full indexed range");
    bad=current; bad.probes[0].gl[0].normal[0]=.125f; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"probe TF word mutation cannot detach from full output record");
    bad=current; bad.probes[0].state.frontFace=GL_CW; check(rejected(bad,witnessBytes,glBytes,nativeBytes),"probe cull/depth state bound to original full draw");
    bytes=witnessBytes; const auto indexOffset=wire::headerSize(witness.formatVersion)+witness.draws.size()*wire::drawSize(witness.formatVersion)+witness.vertices.size()*wire::vertexBytes;
    const std::uint32_t outside=999; std::memcpy(bytes.data()+indexOffset,&outside,4); const auto footer=wire::hash(bytes,bytes.size()-8); std::memcpy(bytes.data()+bytes.size()-8,&footer,8);
    bad=current; bad.inputs["witness"]=proof(bytes); check(rejected(bad,bytes,glBytes,nativeBytes),"full original draw index range checked after both checksums are refreshed");
    witness.extent={511,extent}; bytes.clear(); check(encodeImpostorVertexWitness(witness,bytes,&diagnostic),"alternate extent remains valid wire witness");
    bad=current; bad.inputs["witness"]=proof(bytes); check(rejected(bad,bytes,glBytes,nativeBytes),"full indexed viewport must match original fixed extent");
}
static void cpu()
{
    checks=0; auto value=fixture(); check(parse(value).size()==2,"valid fixed-scope fixture");
    check(json::parse(json::serialize(value))==value,"complete JSON integer words round trip");
    bool malformed=false; try { (void)json::parse("{invalid"); } catch(const std::exception&) { malformed=true; } check(malformed,"malformed JSON rejected before GPU execution");
    const auto rejected=[](const json::value& bad) { try { (void)parse(bad); return false; } catch(const std::exception&) { return true; } };
    auto bad=value; bad.as_object()["schema"]="other"; check(rejected(bad),"wrong schema rejected");
    bad=value; bad.as_object()["diagnosticOnly"]=false; check(rejected(bad),"nondiagnostic input rejected");
    bad=value; bad.as_object()["parityAccepted"]=true; check(rejected(bad),"acceptance claim rejected");
    bad=value; bad.as_object().erase("cases"); check(rejected(bad),"missing cases rejected");
    bad=value; bad.as_object().at("cases").as_array().pop_back(); check(rejected(bad),"partial cases rejected");
    bad=value; bad.as_object().at("cases").as_array()[1].as_object()["name"]="self-planar"; check(rejected(bad),"duplicate cases rejected");
    bad=value; bad.as_object().at("cases").as_array()[0].as_object().at("extent").as_object()["width"]=513; check(rejected(bad),"extent change rejected");
    bad=value; bad.as_object().at("cases").as_array()[0].as_object()["sourceFrame"]=0; check(rejected(bad),"missing frame identity rejected");
    bad=value; bad.as_object().at("cases").as_array()[0].as_object().at("identity").as_object()["backend"]=0; check(rejected(bad),"wrong backend rejected");
    bad=value; bad.as_object().at("cases").as_array()[0].as_object().at("identity").as_object()["avatar"]=UINT64_MAX; check(rejected(bad),"reserved maximum identity rejected");
    bad=value; firstProbe(bad)["ownershipProved"]=true; check(rejected(bad),"actual winner claim rejected");
    bad=value; firstProbe(bad)["id"]="../escape"; check(rejected(bad),"path identifier rejected");
    bad=value; firstProbe(bad)["pixelTop"]=json::array{512,0}; check(rejected(bad),"out of range pixel rejected");
    bad=value; firstProbe(bad)["pixelTop"]=json::array{-1,0}; check(rejected(bad),"negative pixel rejected");
    bad=value; firstProbe(bad)["drawIndex"]=64; check(rejected(bad),"unbounded draw rejected");
    bad=value; firstProbe(bad)["globalVertexIndices"]=json::array{0,0,2}; check(rejected(bad),"repeated indexed vertex rejected");
    bad=value; firstProbe(bad)["globalVertexIndices"]=json::array{0,1}; check(rejected(bad),"partial index identity rejected");
    bad=value; firstProbe(bad)["globalVertexIndices"]=json::array{0,1,1000001}; check(rejected(bad),"oversized index rejected");
    bad=value; firstProbe(bad).at("drawState").as_object()["frontFace"]=99; check(rejected(bad),"unsupported winding rejected");
    bad=value; firstProbe(bad).at("drawState").as_object()["depthFunction"]=99; check(rejected(bad),"unsupported depth state rejected");
    bad=value; firstProbe(bad).at("drawState").as_object()["cullEnabled"]=1; check(rejected(bad),"nonboolean state rejected");
    for(const auto plane:{"glVertices","nativeVertices"}) {
        bad=value; firstProbe(bad).at(plane).as_array().pop_back(); check(rejected(bad),"partial triangle vertices rejected");
        bad=value; firstProbe(bad).at(plane).as_array()[0].as_object()["clipBits"]=json::array{0,0,0,0}; check(rejected(bad),"zero clip W rejected");
        bad=value; firstProbe(bad).at(plane).as_array()[0].as_object().at("normalBits").as_array()[0]=0x7fc00000u; check(rejected(bad),"NaN normal word rejected");
        bad=value; firstProbe(bad).at(plane).as_array()[0].as_object()["normalBits"]=json::array{0,0,0}; check(rejected(bad),"undefined normal rejected");
        bad=value; firstProbe(bad).at(plane).as_array()[0].as_object().at("uvBits").as_array()[0]=0x7f800000u; check(rejected(bad),"infinite UV rejected");
        bad=value; firstProbe(bad).at(plane).as_array()[0].as_object().at("clipBits").as_array()[0]=std::uint64_t(UINT32_MAX)+1; check(rejected(bad),"overflow binary32 word rejected");
    }
    bad=value; firstProbe(bad).at("observedGL").as_object()["depth"]=-1; check(rejected(bad),"negative observed depth rejected");
    bad=value; firstProbe(bad).at("observedNative").as_object()["normal"]=json::array{0,0,0}; check(rejected(bad),"partial original observed normal rejected");
    bad=value; auto& probes=bad.as_object().at("cases").as_array()[0].as_object().at("probes").as_array(); const auto original=probes[0];
    probes.push_back(original); check(rejected(bad),"duplicate artifact identifier rejected");
    bad=value; bad.as_object().at("cases").as_array()[0].as_object()["probes"]=json::array{}; check(rejected(bad),"empty case rejected");
    bad=value; auto& many=bad.as_object().at("cases").as_array()[0].as_object().at("probes").as_array();
    for(unsigned at=1;at<33;++at) { auto next=original; next.as_object()["id"]="probe-"+std::to_string(at); many.push_back(std::move(next)); } check(rejected(bad),"33 probe case rejected");
    Image a,b; a.finish(); b.finish(); auto exact=compare(a,b); check(integer(exact.at("samples"))==pixelCount&&integer(exact.at("normalMismatchPixels"))==0,"full clear plane comparison exact");
    b.normal[0]=5.f/65535.f; b.normal[3]=22282.f/65535.f; b.depth[0]=.5f; b.finish(); auto different=compare(a,b);
    check(integer(different.at("coverageXorPixels"))==1&&integer(different.at("normalMismatchPixels"))==1&&integer(different.at("depthMismatchPixels"))==1,"coverage normal and depth outlier retained");
    const auto packed=encode(b); const auto restored=decode(packed);
    check(std::memcmp(restored.normal.data(),b.normal.data(),b.normal.size()*4)==0&&std::memcmp(restored.depth.data(),b.depth.data(),b.depth.size()*4)==0,"lossless fullframe RLE preserves each original float word");
    check(restored.coverage==b.coverage,"lossless RLE retains all coverage");
    check(packed.size()<256,"clear frame RLE is bounded and compact without dropping outlier");
    auto broken=packed; broken.pop_back(); bool rleRejected=false; try { (void)decode(broken); } catch(const std::exception&) { rleRejected=true; } check(rleRejected,"truncated RLE rejected");
    broken=packed; std::fill_n(broken.begin()+24,4,std::uint8_t(0)); rleRejected=false; try { (void)decode(broken); } catch(const std::exception&) { rleRejected=true; } check(rleRejected,"zero RLE run rejected");
    Image signedZero; signedZero.normal[0]=-0.f; signedZero.depth[1]=std::nextafter(1.f,0.f); signedZero.finish(); const auto zeroRestored=decode(encode(signedZero));
    check(bits(zeroRestored.normal[0])==bits(-0.f)&&bits(zeroRestored.depth[1])==bits(signedZero.depth[1]),"RLE retains signed zero and one-ULP depth bits without requantization");
    auto dedup=parse(value)[0]; dedup.probes.push_back(dedup.probes[0]); dedup.probes.back().id="other-pixel"; dedup.probes.back().pixel={{250,250}};
    check(groups(dedup).size()==1&&groups(dedup)[0].size()==2,"same original triangle retains both pixel links and renders only once");
    dedup.probes.back().gl[0].clip[0]=std::nextafter(dedup.probes.back().gl[0].clip[0],0.f); bool inconsistent=false;
    try { (void)groups(dedup); } catch(const std::exception&) { inconsistent=true; } check(inconsistent,"conflicting duplicate triangle outputs rejected");
    const auto metadata=scope(); check(!metadata.at("parityAccepted").as_bool()&&metadata.at("sourceParityStatus")=="not-accepted-original-fail-retained"&&metadata.at("fullSceneParityStatus")=="not-measured","report cannot promote diagnostic to parity acceptance");
    const auto directory=std::filesystem::temp_directory_path()/(L"firedodo-raster-cpu-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    { Files files(directory); const std::string sentinel="preserve"; files.write("sentinel",sentinel.data(),sentinel.size()); bool collision=false;
        try { Files other(directory); } catch(const std::exception&) { collision=true; } check(collision,"existing artifact directory rejected");
        bool overwrite=false; try { files.write("sentinel",sentinel.data(),sentinel.size()); } catch(const std::exception&) { overwrite=true; } check(overwrite,"existing artifact cannot be overwritten");
        const auto bytes=read(directory/"sentinel",100); check(std::string(bytes.begin(),bytes.end())==sentinel,"collision preserves existing artifact");
        bool escape=false; try { files.write("../escape",sentinel.data(),sentinel.size()); } catch(const std::exception&) { escape=true; } check(escape,"artifact path escape rejected");
        bool oversize=false; try { files.write("oversize",nullptr,8u*1024u*1024u+1); } catch(const std::exception&) { oversize=true; } check(oversize,"artifact file byte bound rejected before allocation/write");
    }
    check(!std::filesystem::exists(directory),"failed/uncommitted diagnostic removes only its own created artifacts");
    fullCPU();
    std::cout<<"PASS: impostor raster replay CPU "<<checks<<" checks; diagnostic only; no GPU execution\n";
}
}
#ifndef FIREDODO_RASTER_REPLAY_NO_MAIN
int wmain(int argc,wchar_t** argv)
{
    using namespace raster_replay;
    try {
        if(argc==2&&std::wstring(argv[1])==L"--cpu-only") { raster_replay::cpu(); return 0; }
        require(argc==5&&std::wstring(argv[1])==L"--probes"&&std::wstring(argv[3])==L"--output","usage: --cpu-only | --probes <JSON> --output <new-directory>");
        const auto input=std::filesystem::absolute(argv[2]),output=std::filesystem::absolute(argv[4]); require(!std::filesystem::exists(output),"existing output directory rejected before GPU execution");
        const auto bytes=read(input,8u*1024u*1024u); const auto cases=parse(json::parse(std::string(bytes.begin(),bytes.end())));
        std::vector<std::vector<std::vector<const Probe*>>> grouped; std::vector<FullInput> full;
        for(const auto& current:cases) { grouped.push_back(groups(current)); full.push_back(loadFull(current)); } Files files(output);
        GLContext context; GLReplay identity;
        // Each nativeRun fully retires and releases its temporary SO device.
        // EnableDebugLayer is never called while NativeRaster owns a device.
        const std::string candidateShader=nativeAvatarShader(); const auto candidateGeometry=nativeLateDepthGeometryShader(); std::vector<Batch> candidates; std::vector<json::object> candidateProofs;
        for(std::size_t at=0;at<cases.size();++at) {
            json::object metadata; candidates.push_back(nativeRun(full[at].witness,identity.luid,metadata,{},true,candidateGeometry));
            candidateProofs.push_back(nativeCandidateProof(cases[at],full[at],candidates.back(),std::move(metadata),candidateShader,candidateGeometry,files));
        }
        GLRaster gl; NativeRaster native(identity.luid); auto report=scope(); report["input"]=input.u8string();
        report["inputBytes"]=bytes.size(); report["inputFNV1a64"]=hex(wire::hash(bytes,bytes.size())); report["GLRenderer"]=identity.renderer; report["GLVersion"]=identity.version;
        json::array results; for(std::size_t at=0;at<cases.size();++at) {
            const auto& current=cases[at]; const auto positive=control(); json::array probes; probes.push_back(runProbe(current,{&positive},gl,native,files,true));
            for(const auto& references:grouped[at]) probes.push_back(runProbe(current,references,gl,native,files,false));
            results.push_back(json::object{{"name",current.name},{"sourceFrame",current.frame},{"identity",json::object{{"avatar",current.identity.avatar},{"resource",current.identity.resource},{"generation",current.identity.generation},{"backend",current.identity.backend}}},
                {"inputProbeCount",current.probes.size()},{"isolatedTriangleCount",grouped[at].size()},{"syntheticControlCount",1},{"probes",std::move(probes)},
                {"fullIndexedRaster",runFull(current,full[at],candidates[at],candidateProofs[at],gl,native,files)}});
        }
        require(gl.issues==0,"all GL messages remain unfiltered"); report["cases"]=std::move(results); report["native"]=native.metadata;
        report["unfilteredGLDebugIssues"]=gl.issues; report["technicalStatus"]="complete"; report["artifactBytesBeforeReport"]=files.total;
        const auto text=json::serialize(report); files.write("report.json",text.data(),text.size()); files.complete=true;
        std::cout<<"PASS: raster diagnostic completed both cases, four isolated modes and five full-indexed modes; parity not accepted; report="<<output.u8string()<<"/report.json\n"; return 0;
    } catch(const std::exception& error) { std::cerr<<"FAIL: "<<error.what()<<'\n'; return 1; }
}

#endif // FIREDODO_RASTER_REPLAY_NO_MAIN
