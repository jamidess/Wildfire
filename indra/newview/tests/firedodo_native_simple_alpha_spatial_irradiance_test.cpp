// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual unchanged stock reflectionProbeF is the ambient oracle. Immutable
// ordinary-alpha fixtures supply all remaining scalar equations and HDR/D32.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <fstream>
#include <iterator>
#pragma push_macro("main")
#undef main
#define main spatialUnusedDefaultFixtureMain
#include "firedodo_native_simple_alpha_default_irradiance_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_alpha_probe.h"
#include "../firedodo_native_alpha_probe_resources.h"
#include "../firedodo_alpha_probe_capture.h"

namespace spatial_alpha_test {
using namespace simple_alpha_local_test;
namespace frozen=simple_alpha_irradiance_test;
static unsigned cpuCheckCount=0,imageCount=0;
static ID3D12InfoQueue* info=nullptr;
static std::vector<std::pair<UINT64,UINT64>> clears,samplers;
static void cpuCheck(bool value,const char* label) { ++cpuCheckCount; require(value,label); }
static WaterProbeInfluence sphere(int cube,int priority,float x=0,float radius=1.35f) {
    WaterProbeInfluence result;
    result.sphere={{x,0,-1,radius}}; result.parameters={{1,1,1,-100}};
    result.index={{cube,-1,0,priority}}; return result;
}
static WaterProbeMip cube(std::uint32_t id,bool faceColor=false) {
    WaterProbeMip result; result.width=result.height=32;
    result.rgba.resize(6u*32u*32u*4u);
    const V3 color=id==0?V3{{.08,.17,.27}}:(id==3?V3{{.9,.3,.18}}:V3{{.16,.85,.42}});
    for(unsigned face=0;face<6;++face) for(unsigned p=0;p<32u*32u;++p) {
        const unsigned at=(face*32u*32u+p)*4u;
        for(unsigned c=0;c<3;++c) result.rgba[at+c]=static_cast<float>(color[c]+(faceColor?.13*face*(c+1):0));
        result.rgba[at+3]=1;
    }
    return result;
}
struct Data {
    std::vector<WaterProbeInfluence> influences;
    std::array<std::int32_t,256> buckets{};
    std::array<float,9> environment{{1,0,0,0,1,0,0,0,1}};
    bool faceColor=false;
    Data() {
        auto zero=sphere(0,0,0,4096); zero.sphere={{0,0,0,4096}};
        influences={zero,sphere(3,1,-.35f),sphere(9,0,.45f,1.8f)}; buckets.fill(1);
    }
    WaterProbeVolumeSnapshot volume(Id frame=801,Id revision=1) const {
        WaterProbeVolumeSnapshot result;
        require(result.capture(frame,revision,88001,12,influences,buckets)==WaterProbeVolumeCheck::Ready,"owned independent ordinary-alpha eye-space volume fixture"); return result;
    }
    WaterIrradianceArraySnapshot irradiance(Id frame=801,Id revision=1) const {
        const auto volumeSource=volume(); const auto indices=alphaProbeIrradianceCubeIndices(volumeSource);
        std::vector<WaterProbeCubeElement> cubes;
        for(auto id:indices) { WaterProbeCubeElement element; element.cubeIndex=id; element.mips.push_back(cube(id,faceColor)); cubes.push_back(std::move(element)); }
        WaterIrradianceArraySnapshot result;
        require(result.capture(frame,revision,88002,12,std::move(cubes))==WaterIrradianceCheck::Ready,"owned original sparse-index irradiance source"); return result;
    }
    AlphaProbeSnapshot capture() const {
        AlphaProbeSnapshot result;
        require(result.capture(801,1,3,volume(),irradiance(),environment)==AlphaProbeCheck::Ready,"complete independent owned ordinary spatial-irradiance packet"); return result;
    }
};
struct Manager {
    struct Vec { float mV[4]{}; };
    struct Mat { float mMatrix[4][4]{}; };
    Vec refSphere[256]{},refParams[256]{}; Mat refBox[256]{};
    std::int32_t refIndex[256][4]{},refNeighbor[4096]{},refBucket[256][4]{};
    std::int32_t refmapCount=0;
    explicit Manager(const Data& data) {
        refmapCount=static_cast<std::int32_t>(data.influences.size());
        for(std::size_t i=0;i<data.influences.size();++i) {
            const auto& p=data.influences[i];
            std::memcpy(refSphere[i].mV,p.sphere.data(),sizeof(p.sphere));
            std::memcpy(refParams[i].mV,p.parameters.data(),sizeof(p.parameters));
            std::memcpy(refBox[i].mMatrix,p.box.data(),sizeof(p.box));
            std::memcpy(refIndex[i],p.index.data(),sizeof(p.index));
            if(p.index[1]>=0) std::copy(p.neighbors.begin(),p.neighbors.end(),refNeighbor+p.index[1]*4);
        }
        for(unsigned i=0;i<256;++i) refBucket[i][0]=data.buckets[i];
    }
};
static void cpu() {
    Data data; auto packet=data.capture(); const auto hash=packet.irradiance().contentHash();
    cpuCheck(packet.ready()&&packet.validFor(801)&&!packet.validFor(802)&&packet.frame()==801&&packet.revision()==1&&
        packet.probeLevel()==3&&packet.irradiance().cubes()[1].cubeIndex==3&&packet.irradiance().cubes()[2].cubeIndex==9,
        "spatial packet owns exact frame/revision/level and sparse original irradiance identities");
    auto owned=packet; packet.clear(); data.influences.clear();
    cpuCheck(!packet.ready()&&owned.ready()&&owned.irradiance().contentHash()==hash&&owned.volume().influences().size()==3,
        "spatial packet deep copy survives caller geometry and cube destruction");
    Data original;
    for(unsigned kind=0;kind<9;++kind) {
        auto volume=original.volume(); auto irradiance=original.irradiance(); auto transform=original.environment;
        Id frame=801,revision=1; std::uint32_t level=3;
        if(kind==0) frame=0;
        else if(kind==1) revision=0;
        else if(kind==2) volume=original.volume(802);
        else if(kind==3) irradiance=original.irradiance(801,2);
        else if(kind==4) level=0;
        else if(kind==5) level=4;
        else if(kind==6) transform[4]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==7) { auto cubes=irradiance.cubes(); cubes.pop_back(); require(irradiance.capture(801,1,88002,12,std::move(cubes))==WaterIrradianceCheck::Ready,"missing positive irradiance remains structurally owned source"); }
        else { auto cubes=irradiance.cubes(); require(irradiance.capture(801,1,88002,11,std::move(cubes))==WaterIrradianceCheck::Ready,"mismatched source-array bounds remains individually valid"); }
        packet=owned;
        cpuCheck(packet.capture(frame,revision,level,std::move(volume),std::move(irradiance),transform)!=AlphaProbeCheck::Ready&&
            !packet.ready()&&packet.frame()==0,"invalid spatial identity/level/matrix/reference/bounds clears previously valid packet atomically");
    }
    for(std::uint32_t level:{1u,2u,3u})
        cpuCheck(packet.capture(801,1,level,original.volume(),original.irradiance())==AlphaProbeCheck::Ready,"all defined active ordinary probe levels admitted");
    WaterProbeVolumeSnapshot volumePacket; std::string diagnostic;
    const auto capture=[&](const Manager& manager) { return captureAlphaProbeVolume(manager,801,1,88001,12,volumePacket,&diagnostic); };
    Manager manager(original);
    cpuCheck(capture(manager)==WaterProbeVolumeCheck::Ready&&alphaProbeIrradianceCubeIndices(volumePacket)==std::vector<std::uint32_t>({0,3,9}),
        "manager capture preserves first-seen original sparse cube order without radiance lookup");
    manager.refIndex[1][1]=-1; manager.refIndex[1][2]=-123456;
    cpuCheck(capture(manager)==WaterProbeVolumeCheck::Ready&&volumePacket.influences()[1].index[2]==0,
        "no-neighbor sentinel normalizes only stock-unused stale count");
    manager.refIndex[1][1]=0; manager.refIndex[1][2]=0;
    cpuCheck(capture(manager)==WaterProbeVolumeCheck::Ready&&volumePacket.influences()[1].index[1]==0&&volumePacket.influences()[1].neighbors.empty(),
        "consumed nonnegative zero-count neighbor block retains outer-selection break semantics");
    manager=Manager(original); manager.refIndex[1][1]=0; manager.refIndex[1][2]=64;
    std::fill_n(manager.refNeighbor,64,2);
    cpuCheck(capture(manager)==WaterProbeVolumeCheck::Ready&&volumePacket.influences()[1].neighbors.size()==64,
        "maximum64 original ordered neighbor entries retained without metadata truncation");
    for(unsigned kind=0;kind<10;++kind) {
        manager=Manager(original);
        if(kind==0) manager.refmapCount=0;
        else if(kind==1) manager.refmapCount=257;
        else if(kind==2) manager.refIndex[1][1]=-2;
        else if(kind==3) { manager.refIndex[1][1]=0; manager.refIndex[1][2]=-1; }
        else if(kind==4) { manager.refIndex[1][1]=0; manager.refIndex[1][2]=65; }
        else if(kind==5) { manager.refIndex[1][1]=1024; manager.refIndex[1][2]=1; }
        else if(kind==6) { manager.refIndex[1][1]=0; manager.refIndex[1][2]=1; manager.refNeighbor[0]=3; }
        else if(kind==7) manager.refIndex[0][0]=3;
        else if(kind==8) manager.refIndex[0][3]=1;
        else manager.refBucket[13][0]=257;
        volumePacket=original.volume();
        cpuCheck(capture(manager)!=WaterProbeVolumeCheck::Ready&&!volumePacket.ready(),"manager invalid consumed count/range/neighbor/default identity/bucket rejects atomically");
        manager=Manager(original);
        cpuCheck(capture(manager)==WaterProbeVolumeCheck::Ready,"corrected manager packet is capturable after each invalid generation");
    }
    AlphaProbeResources resources;
    cpuCheck(resources.create(nullptr,owned)==E_INVALIDARG&&!resources.ready(),"spatial descriptor ownership never opens a GPU from a null device");
    std::cout<<"[PASS] Ordinary spatial irradiance CPU ownership/manager metadata checks="<<cpuCheckCount<<std::endl;
}

namespace gl_oracle {
template<class T> static T entry(const char* name) {
    const auto result=wglGetProcAddress(name);
    require(result&&result!=reinterpret_cast<PROC>(1)&&result!=reinterpret_cast<PROC>(2)&&
        result!=reinterpret_cast<PROC>(3)&&result!=reinterpret_cast<PROC>(-1),name);
    return reinterpret_cast<T>(result);
}
static unsigned errors=0;
static void APIENTRY debug(GLenum,GLenum type,GLuint,GLenum,GLsizei,const GLchar* text,const void*) {
    if(type==GL_DEBUG_TYPE_ERROR) { ++errors; std::cerr<<text<<std::endl; }
}
struct Context {
    HWND window=nullptr; HDC dc=nullptr; HGLRC context=nullptr;
    Context() {
        WNDCLASSW wc{}; wc.style=CS_OWNDC; wc.lpfnWndProc=DefWindowProcW;
        wc.hInstance=GetModuleHandleW(nullptr); wc.lpszClassName=L"FiredodoAlphaSpatialOracle";
        require(RegisterClassW(&wc)!=0,"register hidden stock spatial oracle window");
        window=CreateWindowW(wc.lpszClassName,L"",WS_POPUP,0,0,32,32,nullptr,nullptr,wc.hInstance,nullptr);
        require(window!=nullptr,"create hidden stock spatial oracle window"); dc=GetDC(window);
        PIXELFORMATDESCRIPTOR pf{}; pf.nSize=sizeof(pf); pf.nVersion=1;
        pf.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL; pf.iPixelType=PFD_TYPE_RGBA; pf.cColorBits=32;
        const int format=ChoosePixelFormat(dc,&pf);
        require(format&&SetPixelFormat(dc,format,&pf),"hidden stock GL pixel format");
        const auto bootstrap=wglCreateContext(dc);
        require(bootstrap&&wglMakeCurrent(dc,bootstrap),"stock oracle bootstrap context");
        const int options[]={WGL_CONTEXT_MAJOR_VERSION_ARB,4,WGL_CONTEXT_MINOR_VERSION_ARB,6,
            WGL_CONTEXT_PROFILE_MASK_ARB,WGL_CONTEXT_CORE_PROFILE_BIT_ARB,WGL_CONTEXT_FLAGS_ARB,WGL_CONTEXT_DEBUG_BIT_ARB,0};
        context=entry<PFNWGLCREATECONTEXTATTRIBSARBPROC>("wglCreateContextAttribsARB")(dc,nullptr,options);
        require(context&&wglMakeCurrent(dc,context),"actual stock GL4.6 core oracle context"); wglDeleteContext(bootstrap);
        entry<PFNGLDEBUGMESSAGECALLBACKPROC>("glDebugMessageCallback")(debug,nullptr);
        glEnable(GL_DEBUG_OUTPUT); glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        std::cout<<"Stock GL oracle renderer: "<<glGetString(GL_RENDERER)<<std::endl;
    }
    ~Context() {
        wglMakeCurrent(nullptr,nullptr); wglDeleteContext(context); ReleaseDC(window,dc); DestroyWindow(window);
        UnregisterClassW(L"FiredodoAlphaSpatialOracle",GetModuleHandleW(nullptr));
    }
};
struct Api {
#define ALPHA_GL(type,name) type name=entry<type>(#name);
    ALPHA_GL(PFNGLCREATESHADERPROC,glCreateShader)
    ALPHA_GL(PFNGLSHADERSOURCEPROC,glShaderSource)
    ALPHA_GL(PFNGLCOMPILESHADERPROC,glCompileShader)
    ALPHA_GL(PFNGLGETSHADERIVPROC,glGetShaderiv)
    ALPHA_GL(PFNGLGETSHADERINFOLOGPROC,glGetShaderInfoLog)
    ALPHA_GL(PFNGLCREATEPROGRAMPROC,glCreateProgram)
    ALPHA_GL(PFNGLATTACHSHADERPROC,glAttachShader)
    ALPHA_GL(PFNGLDELETESHADERPROC,glDeleteShader)
    ALPHA_GL(PFNGLLINKPROGRAMPROC,glLinkProgram)
    ALPHA_GL(PFNGLGETPROGRAMIVPROC,glGetProgramiv)
    ALPHA_GL(PFNGLGETPROGRAMINFOLOGPROC,glGetProgramInfoLog)
    ALPHA_GL(PFNGLUSEPROGRAMPROC,glUseProgram)
    ALPHA_GL(PFNGLDELETEPROGRAMPROC,glDeleteProgram)
    ALPHA_GL(PFNGLGETUNIFORMLOCATIONPROC,glGetUniformLocation)
    ALPHA_GL(PFNGLUNIFORM1IPROC,glUniform1i)
    ALPHA_GL(PFNGLUNIFORMMATRIX3FVPROC,glUniformMatrix3fv)
    ALPHA_GL(PFNGLGETUNIFORMBLOCKINDEXPROC,glGetUniformBlockIndex)
    ALPHA_GL(PFNGLGETACTIVEUNIFORMBLOCKIVPROC,glGetActiveUniformBlockiv)
    ALPHA_GL(PFNGLGETUNIFORMINDICESPROC,glGetUniformIndices)
    ALPHA_GL(PFNGLGETACTIVEUNIFORMSIVPROC,glGetActiveUniformsiv)
    ALPHA_GL(PFNGLUNIFORMBLOCKBINDINGPROC,glUniformBlockBinding)
    ALPHA_GL(PFNGLGENBUFFERSPROC,glGenBuffers)
    ALPHA_GL(PFNGLBINDBUFFERPROC,glBindBuffer)
    ALPHA_GL(PFNGLBUFFERDATAPROC,glBufferData)
    ALPHA_GL(PFNGLBINDBUFFERBASEPROC,glBindBufferBase)
    ALPHA_GL(PFNGLDELETEBUFFERSPROC,glDeleteBuffers)
    ALPHA_GL(PFNGLGENVERTEXARRAYSPROC,glGenVertexArrays)
    ALPHA_GL(PFNGLBINDVERTEXARRAYPROC,glBindVertexArray)
    ALPHA_GL(PFNGLDELETEVERTEXARRAYSPROC,glDeleteVertexArrays)
    ALPHA_GL(PFNGLGENFRAMEBUFFERSPROC,glGenFramebuffers)
    ALPHA_GL(PFNGLBINDFRAMEBUFFERPROC,glBindFramebuffer)
    ALPHA_GL(PFNGLFRAMEBUFFERTEXTURE2DPROC,glFramebufferTexture2D)
    ALPHA_GL(PFNGLCHECKFRAMEBUFFERSTATUSPROC,glCheckFramebufferStatus)
    ALPHA_GL(PFNGLDELETEFRAMEBUFFERSPROC,glDeleteFramebuffers)
    ALPHA_GL(PFNGLACTIVETEXTUREPROC,glActiveTexture)
    ALPHA_GL(PFNGLTEXIMAGE3DPROC,glTexImage3D)
#undef ALPHA_GL
};
struct Stock {
    Api api;
    GLuint program=0,vao=0,fbo=0,target=0,ubo=0;
    GLint blockSize=0;
    std::array<GLint,7> offsets{};
    Stock() {
        std::ifstream file("indra/newview/app_settings/shaders/class3/deferred/reflectionProbeF.glsl");
        require(file.good(),"read actual unchanged stock reflectionProbeF.glsl");
        const std::string source((std::istreambuf_iterator<char>(file)),{});
        require(source.find("void preProbeSample(vec3 pos)")!=std::string::npos&&
            source.find("vec3 sampleProbeAmbient(vec3 pos, vec3 dir, vec3 amblit)")!=std::string::npos,
            "complete actual source includes ordinary selection and irradiance weighting");
        const std::string vertex="#version 420 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}";
        const std::string fragment="#version 420 core\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 3\n"+source+
            "\nuniform sampler2D oraclePosition,oracleNormal,oracleAmbient; layout(location=0) out vec4 frag_color;\n"
            "void main(){ivec2 p=ivec2(gl_FragCoord.xy);vec3 pos=texelFetch(oraclePosition,p,0).xyz;"
            "vec3 normal=texelFetch(oracleNormal,p,0).xyz;vec3 ambient=texelFetch(oracleAmbient,p,0).xyz;"
            "preProbeSample(pos);frag_color=vec4(sampleProbeAmbient(pos,normal,ambient),float(probeInfluences));}\n";
        program=api.glCreateProgram();
        for(const auto& stage:std::array<std::pair<GLenum,std::string>,2>{{{GL_VERTEX_SHADER,vertex},{GL_FRAGMENT_SHADER,fragment}}}) {
            const auto shader=api.glCreateShader(stage.first); const char* text=stage.second.c_str();
            api.glShaderSource(shader,1,&text,nullptr); api.glCompileShader(shader); GLint status=0;
            api.glGetShaderiv(shader,GL_COMPILE_STATUS,&status);
            if(!status) { char log[8192]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
            require(status!=0,"compile complete unchanged stock reflection provider plus private observer main");
            api.glAttachShader(program,shader); api.glDeleteShader(shader);
        }
        api.glLinkProgram(program); GLint status=0; api.glGetProgramiv(program,GL_LINK_STATUS,&status);
        if(!status) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
        require(status!=0,"link actual complete stock spatial ambient program");
        const GLuint block=api.glGetUniformBlockIndex(program,"ReflectionProbes");
        require(block!=GL_INVALID_INDEX,"actual linked stock reflection UBO");
        api.glGetActiveUniformBlockiv(program,block,GL_UNIFORM_BLOCK_DATA_SIZE,&blockSize);
        require(blockSize>46000&&blockSize<65536,"bounded actual linked stock UBO layout");
        const char* fields[]={"refBox[0]","refSphere[0]","refParams[0]","refIndex[0]","refNeighbor[0]","refBucket[0]","refmapCount"};
        for(unsigned i=0;i<7;++i) {
            GLuint field=GL_INVALID_INDEX; api.glGetUniformIndices(program,1,&fields[i],&field);
            require(field!=GL_INVALID_INDEX,"actual linked stock active UBO member");
            api.glGetActiveUniformsiv(program,1,&field,GL_UNIFORM_OFFSET,&offsets[i]);
            require(offsets[i]>=0&&offsets[i]<blockSize,"actual stock member offset within owned block");
        }
        api.glUniformBlockBinding(program,block,0); api.glGenBuffers(1,&ubo);
        api.glGenVertexArrays(1,&vao); api.glGenFramebuffers(1,&fbo);
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glGenTextures(1,&target); glBindTexture(GL_TEXTURE_2D,target);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,extent,extent,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"actual bounded stock oracle float target");
        require(glGetError()==GL_NO_ERROR&&errors==0,"actual unchanged provider link/metadata/context clean");
    }
    std::vector<float> draw(const Data& data,const Simple& input,const TerrainLightingParameters& lighting,
        const AlphaBlendAtmosphereParameters* fog=nullptr,bool gradient=false) {
        const auto packet=data.capture(); std::vector<unsigned char> bytes(static_cast<std::size_t>(blockSize),0);
        const auto put=[&](GLint offset,const void* value,std::size_t size) {
            require(offset>=0&&static_cast<std::size_t>(offset)+size<=bytes.size(),"owned original std140 source write bounds");
            std::memcpy(bytes.data()+offset,value,size);
        };
        for(std::size_t i=0;i<data.influences.size();++i) {
            const auto& p=data.influences[i]; const GLint n=static_cast<GLint>(i);
            put(offsets[0]+n*64,p.box.data(),sizeof(p.box)); put(offsets[1]+n*16,p.sphere.data(),sizeof(p.sphere));
            put(offsets[2]+n*16,p.parameters.data(),sizeof(p.parameters)); put(offsets[3]+n*16,p.index.data(),sizeof(p.index));
            if(p.index[1]>=0&&!p.neighbors.empty()) put(offsets[4]+p.index[1]*16,p.neighbors.data(),p.neighbors.size()*sizeof(std::int32_t));
        }
        for(unsigned i=0;i<256;++i) put(offsets[5]+static_cast<GLint>(i)*16,&data.buckets[i],sizeof(std::int32_t));
        const GLint count=static_cast<GLint>(data.influences.size()); put(offsets[6],&count,sizeof(count));
        api.glBindBuffer(GL_UNIFORM_BUFFER,ubo); api.glBufferData(GL_UNIFORM_BUFFER,blockSize,bytes.data(),GL_STATIC_DRAW);
        api.glBindBufferBase(GL_UNIFORM_BUFFER,0,ubo);
        constexpr unsigned cubeSide=32;
        std::vector<float> originalCubeArray(12u*6u*cubeSide*cubeSide*4u,0);
        for(const auto& c:packet.irradiance().cubes()) std::copy(c.mips[0].rgba.begin(),c.mips[0].rgba.end(),
            originalCubeArray.begin()+static_cast<std::size_t>(c.cubeIndex)*6u*cubeSide*cubeSide*4u);
        GLuint array=0; glGenTextures(1,&array); api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,array);
        api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,0,GL_RGBA32F,cubeSide,cubeSide,12*6,0,GL_RGBA,GL_FLOAT,originalCubeArray.data());
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum name:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,name,GL_CLAMP_TO_EDGE);
        std::array<std::vector<float>,3> planes; for(auto& p:planes) p.resize(extent*extent*4);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            const auto eyePosition=eyeSimple(input,x,y);
            const V3 normal=gradient?V3{{.8*(1-2.*(x+.5)/extent),0,.6}}:normalSimple(input);
            const V3 light{{lighting.lightDirection[0],lighting.lightDirection[1],lighting.lightDirection[2]}};
            const auto atmosphere=atmos(eyePosition,normal,light,true,lighting,fog);
            const unsigned index=((extent-1-y)*extent+x)*4;
            for(unsigned c=0;c<3;++c) {
                planes[0][index+c]=static_cast<float>(eyePosition[c]); planes[1][index+c]=static_cast<float>(normal[c]);
                planes[2][index+c]=static_cast<float>(atmosphere.ambient[c]);
            }
        }
        std::array<GLuint,3> textures{}; glGenTextures(3,textures.data());
        for(unsigned i=0;i<3;++i) {
            api.glActiveTexture(GL_TEXTURE0+i); glBindTexture(GL_TEXTURE_2D,textures[i]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,extent,extent,0,GL_RGBA,GL_FLOAT,planes[i].data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        }
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glBindVertexArray(vao); api.glUseProgram(program);
        api.glUniform1i(api.glGetUniformLocation(program,"oraclePosition"),0);
        api.glUniform1i(api.glGetUniformLocation(program,"oracleNormal"),1);
        api.glUniform1i(api.glGetUniformLocation(program,"oracleAmbient"),2);
        api.glUniform1i(api.glGetUniformLocation(program,"irradianceProbes"),3);
        // Owned transforms are row-major camera data; transpose=true is the
        // actual setEnvMat convention, after stock parallax/center subtraction.
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"env_mat"),1,GL_TRUE,data.environment.data());
        glViewport(0,0,extent,extent); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); glDrawArrays(GL_TRIANGLES,0,3);
        std::vector<float> bottom(extent*extent*4),result(bottom.size());
        glReadPixels(0,0,extent,extent,GL_RGBA,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<extent;++y) std::copy_n(bottom.begin()+(extent-1-y)*extent*4,extent*4,result.begin()+y*extent*4);
        glDeleteTextures(3,textures.data()); glDeleteTextures(1,&array);
        require(glGetError()==GL_NO_ERROR&&errors==0,"actual unchanged stock ordinary probe selection/irradiance draw clean");
        for(float value:result) require(std::isfinite(value),"defined stock spatial oracle produces finite output");
        return result;
    }
    ~Stock() {
        glDeleteTextures(1,&target); api.glDeleteFramebuffers(1,&fbo); api.glDeleteVertexArrays(1,&vao);
        api.glDeleteBuffers(1,&ubo); api.glDeleteProgram(program);
    }
};
}
static Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,Simple input,const TerrainLightingParameters& lighting,
    const AlphaProbeSnapshot* spatial,const TerrainPbrLightingSnapshot* defaultProbe,
    const AlphaBlendAtmosphereParameters* fog=nullptr,V4 background={{0,0,0,0}},
    std::unique_ptr<DirectionalShadowRenderer> shadow={},bool occluder=false) {
    auto mesh=captureSimple({input}); auto camera=cameraSimple({input});
    auto owned=spatial?*spatial:AlphaProbeSnapshot{};
    auto pbr=defaultProbe?*defaultProbe:TerrainPbrLightingSnapshot{};
    auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{};
    AlphaBlendSceneRecorder scene; std::string diagnostic;
    const auto start=info->GetNumStoredMessages();
    const auto hr=scene.create(device,mesh,camera,lighting,&diagnostic,fog?&atmosphere:nullptr,
        defaultProbe?&pbr:nullptr,shadow.get(),spatial?&owned:nullptr);
    samplers.emplace_back(start,info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<"spatial alpha create=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&scene.ready()&&!scene.recorded(),"actual owned spatial-alpha native recorder creation");
    const std::size_t count=spatial&&!input.state.fullbright&&!input.state.particle&&lighting.classicMode<.5f?1:0;
    require(scene.simpleSpatialIrradianceDrawCount()==count&&scene.riggedSimpleSpatialIrradianceDrawCount()==(input.rigged?count:0),
        "ordinary modern spatial telemetry excludes particle/fullbright/classic/null paths");
    input={}; mesh={}; camera={}; owned.clear(); pbr={}; atmosphere={}; shadow.reset();
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"owned spatial ordinary alpha command generation");
    const auto beforeClear=info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder);
    clears.emplace_back(beforeClear,info->GetNumStoredMessages());
    require(FAILED(scene.recordRange(commands.list(),target.color.Get(),target.depth.Get(),extent,extent,0,0))&&!scene.recorded(),
        "invalid empty range cannot consume spatial upload generation");
    require(SUCCEEDED(scene.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent))&&scene.recorded(),
        "actual spatial replay after all producer cube/volume/skin/geometry owners retire");
    require(FAILED(scene.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"immutable ordinary spatial consumer refuses duplicate invocation");
    ++imageCount; return readback(device,target,commands);
}
static V4 expected(const Simple& input,V3 position,V3 normal,const TerrainLightingParameters& lighting,
    const float* actualStockAmbient,const AlphaBlendAtmosphereParameters* fog=nullptr,double shadow=1) {
    // Feed the independently linked stock ambient into the existing immutable
    // ordinary scalar oracle via a constant scale-one default cube. All sun,
    // hardware-local, fog, exposure and blend expressions remain untouched.
    auto ambient=probeLighting(); ambient.irradianceScale=1;
    WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.resize(24);
    for(unsigned face=0;face<6;++face) {
        for(unsigned c=0;c<3;++c) mip.rgba[face*4+c]=actualStockAmbient[c];
        mip.rgba[face*4+3]=1;
    }
    require(ambient.irradiance.capture(801,1,88003,1,{mip})==WaterProbeCheck::Ready,"actual stock oracle ambient as strict constant scalar-oracle input");
    return frozen::oracle(input,position,normal,lighting,&ambient,fog,shadow);
}
static void check(const Image& image,const Simple& input,const TerrainLightingParameters& lighting,
    const std::vector<float>& stock,const char* label,const AlphaBlendAtmosphereParameters* fog=nullptr,
    V4 background={{0,0,0,0}},bool gradient=false,double shadow=1,bool occluder=false) {
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        const unsigned pixel=y*extent+x;
        const V3 normal=gradient?V3{{.8*(1-2.*(x+.5)/extent),0,.6}}:normalSimple(input);
        auto value=blend(expected(input,eyeSimple(input,x,y),normal,lighting,stock.data()+pixel*4,fog,shadow),background,input.state);
        if(occluder&&x<extent/2) value=background;
        // The immutable default-alpha suite uses this same bounded HDR/half
        // comparison; do not loosen it for new selection or texture cases.
        for(unsigned c=0;c<4;++c) close(image.pixel(x,y)[c],value[c],label,.003f+std::abs(value[c])*.0015f);
        const float depth=occluder&&x<extent/2?.2f:(input.state.depthWrite?.5f:1.f);
        close(image.depth[pixel],depth,"spatial lighting preserves authored native D32 writes/occlusion",.000001f);
    }
}
static Data scenario(unsigned kind) {
    Data data;
    if(kind==1) { data.influences[1].sphere[0]=data.influences[2].sphere[0]=30; }
    else if(kind==2||kind==3) {
        auto& box=data.influences[kind==2?1:2]; box.index[3]=-1; box.sphere={{0,0,-1,2}};
        const float a=.70710678118f;
        box.box={{a,-a,0,0, a,a,0,0, 0,0,.5f,0, 0,0,.5f,1}};
        if(kind==3) data.influences[1].index[3]=0;
    } else if(kind==4) {
        data.influences[1].index[1]=0; data.influences[1].index[2]=3;
        data.influences[1].neighbors={2,1,2};
    } else if(kind==5) { data.influences[1].index[1]=0; data.influences[1].index[2]=0; }
    else if(kind==6) data.buckets.fill(2);
    else if(kind>=7&&kind<=10) for(auto& p:data.influences) {
        if(kind==7) p.parameters[0]=0;
        else if(kind==8) p.parameters[0]=.4f;
        else if(kind==9) p.parameters[0]=2;
        else p.parameters[2]=0;
    } else if(kind==11) { data.faceColor=true; data.environment={{0,0,1,0,1,0,-1,0,0}}; }
    return data;
}
static void parity(gl_oracle::Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto lighting=directLighting(); lighting.sunlight={{.4f,.6f,.8f}}; lighting.ambient={{.2f,.3f,.4f}}; lighting.preExposure=1.6f;
    auto fallback=frozen::coloredProbe(true); unsigned pairs=0,decisive=0;
    for(bool rigged:{false,true}) for(unsigned kind=0;kind<12;++kind) {
        const auto data=scenario(kind); const auto packet=data.capture();
        Simple input=rigged?riggedSimple():Simple{}; if(!rigged) input.normal({{.3,.4,.8660254038}});
        const auto ambient=stock.draw(data,input,lighting);
        const auto image=draw(device,queue,input,lighting,&packet,&fallback);
        check(image,input,lighting,ambient,"actual complete unchanged stock spatial ambient plus frozen ordinary scalar oracle"); ++pairs;
        const auto absent=draw(device,queue,input,lighting,nullptr,&fallback);
        for(std::size_t i=0;i<image.pixels.size();++i) for(unsigned c=0;c<4;++c)
            decisive+=std::abs(image.pixels[i][c]-absent.pixels[i][c])>.008f;
        if(kind==10) {
            for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
                for(unsigned c=0;c<3;++c) require(ambient[(y*extent+x)*4+c]==0,"zero weights return zero ambient rather than atmosphere/default fallback");
        }
    }
    require(decisive>0,"spatial ambient fixtures visibly differ from default-only fallback");
    const Data ordinary; auto stopped=scenario(5);
    Simple input; const auto selected=stock.draw(ordinary,input,lighting),early=stock.draw(stopped,input,lighting);
    require(selected[(8*extent+8)*4+3]==3&&early[(8*extent+8)*4+3]==2,
        "actual stock nonnegative zero-count neighbor block stops outer scan while no-neighbor sentinel continues");
    auto duplicate=scenario(4); const auto order=stock.draw(duplicate,input,lighting);
    require(order[(8*extent+8)*4+3]==5,"actual stock neighbor order preserves self/duplicate accepted entries and one conditional default");
    std::cout<<"[PASS] Actual unchanged reflectionProbeF ordinary selection/ambient parity pairs="<<pairs
        <<": static/weighted skin, sphere/fallback/rotated box, box suppresses preceding automatic, ordered duplicates/zero neighbor break/bucket, raw scales0/.4/2, fade0, environment rotation; decisive fallback component differences="<<decisive<<std::endl;
}
static void preservation(gl_oracle::Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; const auto packet=data.capture(); auto pbr=frozen::coloredProbe(true);
    auto lighting=directLighting(); lighting.preExposure=1.4f; Simple input;
    for(unsigned i=0;i<4;++i) input.vertices[i].normal={{i<2?.8f:-.8f,0,.6f}};
    const auto gradient=stock.draw(data,input,lighting,nullptr,true);
    check(draw(device,queue,input,lighting,&packet,&pbr),input,lighting,gradient,
        "original interpolated ordinary normal remains unnormalized at fragment probe and sunlight evaluation",nullptr,{{0,0,0,0}},true);
    input=Simple{}; addLight(input.state.localLights,7,{{0,0,0}},{{0,0,-1}},4,.9f,false,{{.8,.3,.6}});
    input.image=texture(88100,{{.8f,.6f,.4f,.2f},{.2f,.7f,.5f,.7f},{.3f,.4f,.9f,.4f},{.9f,.2f,.6f,.9f}},2,2);
    input.uv(.1f,.1f); input.animation[3]=input.animation[7]=.5f;
    input.state.textureSwizzle={{6405,6404,6403,6406}}; input.state.depthWrite=true; input.state.blendEnabled=true;
    input.state.alphaBlendSource=1; input.state.alphaBlendDestination=0;
    const V4 background{{.08f,.12f,.16f,.6f}};
    auto oracle=stock.draw(data,input,lighting);
    check(draw(device,queue,input,lighting,&packet,&pbr,nullptr,background),input,lighting,oracle,
        "spatial ambient precedes seven-slot local cone and preserves animation/swizzle/alpha/D32",nullptr,background);
    input.state.blendEnabled=false; input.state.depthWrite=false; input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    oracle=stock.draw(data,input,lighting,&fog);
    check(draw(device,queue,input,lighting,&packet,&pbr,&fog),input,lighting,oracle,"spatial and hardware-local sum precedes stock underwater fog",&fog);
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1;
    lighting.blueDensity={{.05f,.09f,.02f}}; lighting.hazeDensity=.03f; lighting.densityMultiplier=.4f;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    oracle=stock.draw(data,input,lighting,&fog);
    check(draw(device,queue,input,lighting,&packet,&pbr,&fog),input,lighting,oracle,"spatial and hardware-local sum precedes stock atmospheric fog",&fog);
    lighting=directLighting(); input=Simple{}; input.state.depthWrite=true; oracle=stock.draw(data,input,lighting);
    const auto beforeMaps=info->GetNumStoredMessages(); auto maps=solidMaps(device,queue);
    // Existing native four-map producer warnings are classified only in its
    // own bounded call range, as in the immutable ordinary default suite.
    clears.emplace_back(beforeMaps,info->GetNumStoredMessages());
    check(draw(device,queue,input,lighting,&packet,&pbr,nullptr,{{0,0,0,0}},std::move(maps)),input,lighting,oracle,
        "spatial ambient remains independent of native directional sunlight occlusion",nullptr,{{0,0,0,0}},false,0);
    check(draw(device,queue,input,lighting,&packet,&pbr,nullptr,{{0,0,0,0}},{},true),input,lighting,oracle,
        "opaque native D32 still hides spatial alpha",nullptr,{{0,0,0,0}},false,1,true);
    std::cout<<"[PASS] Spatial-alpha unchanged original varying normal, animation/swizzle/alpha/depth, local cone, fog order and directional/opaque occlusion"<<std::endl;
}
static void compatibility(ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto packet=Data{}.capture(); auto pbr=frozen::coloredProbe(true); auto lighting=directLighting(); Simple input;
    AlphaProbeSnapshot invalid;
    for(unsigned kind=0;kind<4;++kind) {
        input=Simple{}; lighting.classicMode=0;
        if(kind==0) lighting.classicMode=1;
        else if(kind==1) input.state.fullbright=true;
        else { input.state.particle=true; input.state.useLitParticles=kind==2; }
        const auto present=draw(device,queue,input,lighting,&packet,&pbr);
        const auto absent=draw(device,queue,input,lighting,nullptr,&pbr);
        const auto bad=draw(device,queue,input,lighting,&invalid,&pbr);
        require(present.pixels==absent.pixels&&present.depth==absent.depth&&bad.pixels==absent.pixels&&bad.depth==absent.depth,
            "classic/fullbright/lit and unlit particle paths ignore spatial packet and stay bit-identical to existing default route");
    }
    std::cout<<"[PASS] Spatial-alpha compatibility: classic/fullbright/lit and unlit particles valid/invalid/null supplied spatial packets bit-identical"<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Data data; const auto packet=data.capture(); Simple input; auto mesh=captureSimple({input}); auto camera=cameraSimple({input});
    auto lighting=directLighting(); auto pbr=frozen::coloredProbe(true);
    AlphaProbeSnapshot stale;
    require(stale.capture(802,1,3,data.volume(802),data.irradiance(802))==AlphaProbeCheck::Ready,"owned valid wrong-frame spatial generation");
    AlphaBlendSceneRecorder retry; std::string diagnostic; const auto first=info->GetNumStoredMessages();
    require(FAILED(retry.create(device,mesh,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,&stale))&&!retry.ready()&&
        info->GetNumStoredMessages()==first,"present stale ordinary spatial packet fails before any GPU resource attempt");
    const auto before=info->GetNumStoredMessages();
    require(SUCCEEDED(retry.create(device,mesh,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,&packet))&&retry.ready(),
        "same ordinary recorder admits corrected spatial generation after atomic rejection");
    samplers.emplace_back(before,info->GetNumStoredMessages());
    Target wrong,local; wrong.create(foreign); local.create(device);
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"spatial admission local command list");
    const auto clear=info->GetNumStoredMessages(); local.clear(commands.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(FAILED(retry.record(commands.list(),wrong.color.Get(),local.depth.Get(),extent,extent))&&!retry.recorded()&&
        FAILED(retry.record(commands.list(),local.color.Get(),wrong.depth.Get(),extent,extent))&&!retry.recorded(),
        "foreign color/depth device cannot consume or mutate pending spatial generation");
    require(SUCCEEDED(retry.record(commands.list(),local.color.Get(),local.depth.Get(),extent,extent))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"valid same-device retry retires original spatial generation");
    AlphaProbeResources resources; require(SUCCEEDED(resources.create(device,packet))&&resources.ready(),"actual compact spatial irradiance and raw volume ownership");
    require(resources.irradiance()->GetDesc().DepthOrArraySize==18,"three sparse original cubes compact to exactly18 face layers without radiance resources");
    void* mapped=nullptr; const D3D12_RANGE read{0,AlphaProbeResources::byteSize};
    require(SUCCEEDED(resources.volume()->Map(0,&read,&mapped)),"observe owned compact original-index remap buffer");
    std::array<std::int32_t,4> zero{},three{},nine{};
    std::memcpy(zero.data(),static_cast<unsigned char*>(mapped)+AlphaProbeResources::indexOffset,sizeof(zero));
    std::memcpy(three.data(),static_cast<unsigned char*>(mapped)+AlphaProbeResources::indexOffset+16,sizeof(three));
    std::memcpy(nine.data(),static_cast<unsigned char*>(mapped)+AlphaProbeResources::indexOffset+32,sizeof(nine));
    const D3D12_RANGE written{0,0}; resources.volume()->Unmap(0,&written);
    require(zero[0]==0&&three[0]==1&&nine[0]==2,"actual raw compact remap retains original sparse order0/3/9 as0/1/2");
    std::cout<<"[PASS] Spatial-alpha GPU strict stale pre-resource admission, same-owner retry, foreign-device record refusal and exact sparse-cube compact ownership"<<std::endl;
}
static void denseSafety(gl_oracle::Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data defined; defined.influences.resize(2); defined.influences[1]=sphere(3,1,0,100);
    Simple input; auto lighting=directLighting(); auto pbr=frozen::coloredProbe(true);
    const auto ambient=stock.draw(defined,input,lighting); const auto referencePacket=defined.capture();
    const auto reference=draw(device,queue,input,lighting,&referencePacket,&pbr);
    check(reference,input,lighting,ambient,"defined one-manual reference to homogeneous bounded-extension control");
    for(bool neighbor:{false,true}) {
        Data dense=defined;
        if(neighbor) {
            dense.influences[1].index[1]=0; dense.influences[1].index[2]=64;
            dense.influences[1].neighbors.assign(64,1);
        } else for(unsigned i=0;i<39;++i) dense.influences.push_back(sphere(3,1,0,100));
        const auto packet=dense.capture();
        const auto first=draw(device,queue,input,lighting,&packet,&pbr);
        const auto second=draw(device,queue,input,lighting,&packet,&pbr);
        require(first.pixels==second.pixels&&first.depth==second.depth,"stock-undefined dense selections have deterministic bounded native behavior");
        check(first,input,lighting,ambient,"homogeneous bounded32locals+default extension retains finite expected ambient");
    }
    std::cout<<"[PASS] Native structural dense bounds: accepted32 neighbors plus default33 and >32 no-neighbor scan deterministic/finite; no GLSL parity claim at stock array-overflow boundary"<<std::endl;
}
static void validateDebug() {
    unsigned knownClear=0,knownSampler=0;
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T count=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&count)),"spatial debug message length");
        std::vector<unsigned char> bytes(count); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(info->GetMessage(i,message,&count)),"spatial debug message retained");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"spatial D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const auto inside=[&](const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& r){return i>=r.first&&i<r.second;}); };
        if(inside(clears)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
            message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++knownClear;
        else if(inside(samplers)&&std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++knownSampler;
        else { std::cerr<<message->pDescription<<std::endl; require(false,"new/unclassified spatial D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"spatial D3D12 diagnostic evidence is never filtered/discarded");
    std::cout<<"[PASS] Spatial D3D12 debug: nativeHDR/D32 images="<<imageCount<<" new warnings/errors/corruption/discarded=0; bounded inherited clear="
        <<knownClear<<" image-sampler="<<knownSampler<<std::endl;
}
}
int main(int argc,char** argv) {
    spatial_alpha_test::cpu();
    if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"ordinary spatial suite accepts only optional --cpu-only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"actual spatial D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"spatial DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"actual spatial adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual spatial hardware D3D12 required"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(100000)),"bounded unfiltered spatial GPU info queue");
    spatial_alpha_test::info=messages.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"bounded spatial direct queue");
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual distinct foreign device for spatial admission");
    spatial_alpha_test::gl_oracle::Context context;
    spatial_alpha_test::gl_oracle::Stock stock;
    spatial_alpha_test::admission(device.Get(),foreign.Get(),queue.Get());
    spatial_alpha_test::parity(stock,device.Get(),queue.Get());
    spatial_alpha_test::preservation(stock,device.Get(),queue.Get());
    spatial_alpha_test::compatibility(device.Get(),queue.Get());
    spatial_alpha_test::denseSafety(stock,device.Get(),queue.Get());
    spatial_alpha_test::validateDebug(); return 0;
}
