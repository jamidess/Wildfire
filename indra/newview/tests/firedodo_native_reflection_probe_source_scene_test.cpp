// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Authored source geometry/assets -> actual caller-list source recorder.
// Original GLSL geometry + complete soften main are independent witnesses.
// RGB is the probe dependency domain; all source alpha is saved separately.
#ifndef FIREDODO_NATIVE_SOURCE_FILTER_FIXTURE
#error Supply the entrypoint-only renamed frozen filter fixture.
#endif
#include FIREDODO_NATIVE_SOURCE_FILTER_FIXTURE
#include "../firedodo_native_reflection_probe_source_scene.h"
#include "../firedodo_native_lighting_projection.h"
#include "../firedodo_gl_probe_uniform_buffer.h"
#include "../firedodo_gl_probe_source_format.h"
#include "../firedodo_gl_default_probe_profile_capture.h"
#include <set>

namespace probe_source_test
{
using namespace firedodo_native;
namespace pf=probe_filter_test;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned side=256;
constexpr float rgbBound=.002f,depthBound=.00002f;
enum class Profile { ModernColored, ClassicColored, HighEnergy };
static unsigned checks=0;
static unsigned probeUniformBaseCaptures=0,probeUniformRangeCaptures=0,probeUniformTruncatedRejections=0,
    probeUniformBaseZeroSizeCaptures=0;
static unsigned sourceFormatObservations=0,sourceUnsizedRgbaCanonicalized=0,sourceRgba8Effective=0;
static unsigned stockSquashedSkyProjectionsNative=0,stockSquashedSkyProjectionsGL=0;
[[maybe_unused]] static void check(bool value,const std::string& message){++checks;::require(value,message);}
static void check(bool value,const char* message){++checks;if(!value)::require(false,message);}
static ID3D12InfoQueue* debugInfo=nullptr;
static std::vector<std::pair<UINT64,UINT64>> inheritedSamplerRanges;
static unsigned inheritedSamplerNotices=0;
struct InheritedSamplerScope
{
    UINT64 begin=debugInfo?debugInfo->GetNumStoredMessages():0;
    ~InheritedSamplerScope(){if(debugInfo)inheritedSamplerRanges.emplace_back(begin,debugInfo->GetNumStoredMessages());}
};
// Metadata-only production helper adapter. No payload reads, rebinding or
// texture callbacks are available through this interface.
struct ProbeUniformMetadataApi
{
    PFNGLGETACTIVEUNIFORMBLOCKIVPROC glGetActiveUniformBlockiv=
        entry<PFNGLGETACTIVEUNIFORMBLOCKIVPROC>("glGetActiveUniformBlockiv");
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    PFNGLGETINTEGERI_VPROC glGetIntegeri_v=entry<PFNGLGETINTEGERI_VPROC>("glGetIntegeri_v");
    PFNGLGETINTEGER64I_VPROC glGetInteger64i_v=entry<PFNGLGETINTEGER64I_VPROC>("glGetInteger64i_v");
    PFNGLGETNAMEDBUFFERPARAMETERIVPROC glGetNamedBufferParameteriv=
        entry<PFNGLGETNAMEDBUFFERPARAMETERIVPROC>("glGetNamedBufferParameteriv");
    decltype(&::glGetError) glGetError=&::glGetError;
};
struct ProbeSourceFormatMetadataApi
{
    PFNGLGETTEXTURELEVELPARAMETERIVPROC glGetTextureLevelParameteriv=
        entry<PFNGLGETTEXTURELEVELPARAMETERIVPROC>("glGetTextureLevelParameteriv");
    decltype(&::glGetError) glGetError=&::glGetError;
};
static void debugCheck()
{
    check(debugInfo&&debugInfo->GetNumMessagesDiscardedByMessageCountLimit()==0,
        "complete original source debug messages: none discarded");
    const auto inside=[](UINT64 index){for(const auto& range:inheritedSamplerRanges)
        if(index>=range.first&&index<range.second)return true;return false;};
    constexpr const char* point="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    constexpr const char* linear="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    for(UINT64 n=0;n<debugInfo->GetNumStoredMessages();++n){SIZE_T bytes=0;
        check(SUCCEEDED(debugInfo->GetMessage(n,nullptr,&bytes)),"original source debug message size");
        std::vector<unsigned char> storage(bytes);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        check(SUCCEEDED(debugInfo->GetMessage(n,message,&bytes)),"original source debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::cerr<<message->pDescription<<'\n';check(false,"source GPU errors/corruption");}
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING){
            if(inside(n)&&message->ID==static_cast<D3D12_MESSAGE_ID>(1361)&&
                (!std::strcmp(message->pDescription,point)||!std::strcmp(message->pDescription,linear)))++inheritedSamplerNotices;
            else{std::cerr<<"ID="<<unsigned(message->ID)<<' '<<message->pDescription<<'\n';check(false,"unclassified source GPU warning");}}}
    check(glGetError()==GL_NO_ERROR&&debugErrors==0,"complete source GL correctness inventory is clean");
    std::cout<<"PASS source debug discarded=0 errors=0 unclassifiedWarnings=0 exactScopedInheritedSampler="<<inheritedSamplerNotices<<'\n';
}
static std::array<float,16> identity(){return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};}
static std::array<float,16> multiply(const std::array<float,16>& a,const std::array<float,16>& b)
{ std::array<float,16> out{};for(unsigned c=0;c<4;++c)for(unsigned r=0;r<4;++r)for(unsigned k=0;k<4;++k)out[c*4+r]+=a[k*4+r]*b[c*4+k];return out; }
static std::array<float,16> transpose(const std::array<float,16>& a)
{ std::array<float,16> out{};for(unsigned r=0;r<4;++r)for(unsigned c=0;c<4;++c)out[r*4+c]=a[c*4+r];return out; }
static std::array<float,3> world(const std::array<float,16>& view,float x,float y,float z)
{ return {{view[0]*x+view[1]*y+view[2]*z,view[4]*x+view[5]*y+view[6]*z,view[8]*x+view[9]*y+view[10]*z}}; }
static SkyTextureSnapshot lookup(SkyTextureRole role,Id resource,std::array<float,4> value)
{
    SkyTextureSnapshot out;out.resource=resource;out.role=role;out.format=SkyTextureFormat::LinearRGBA32F;
    out.filter=SkyTextureFilter::Point;out.u=out.v=SkyTextureWrap::Clamp;out.lastMip=0;
    std::vector<std::uint8_t> bytes(sizeof(value));std::memcpy(bytes.data(),value.data(),bytes.size());
    out.mips={{1,1,std::move(bytes)}};out.revision=skyTextureContentRevision(out);return out;
}
static TerrainTexture texture(TerrainTextureRole role,unsigned face,bool pbr,bool highEnergy=false)
{
    TerrainTexture out;out.resource=6000+unsigned(role)*7+face;out.revision=1;out.role=role;
    out.filter=TerrainTextureFilter::Point;out.format=pbr?TerrainTextureFormat::SRGBA8:TerrainTextureFormat::LinearRGBA8;
    const auto neutral=std::uint8_t(highEnergy?240:220+face*5);
    std::vector<std::uint8_t> pixel{neutral,neutral,neutral,255};
    if(role==TerrainTextureRole::AlphaRamp){pixel={0,0,0,255};out.format=TerrainTextureFormat::LinearRGBA8;}
    else if(unsigned(role)>=unsigned(TerrainTextureRole::MetalRough0)){
        pixel=highEnergy?std::vector<std::uint8_t>{255,255,0,255}:std::vector<std::uint8_t>{255,128,160,255};
        out.format=TerrainTextureFormat::LinearRGBA8;}
    out.mips={{1,1,std::move(pixel)}};return out;
}
static SkyUniformSnapshot skyUniforms(unsigned generation)
{
    return captureSkyUniforms([&](const SkyUniformDefinition& d,std::array<float,9>& v){
        const std::string name=d.name;
        if(name=="camPosLocal")v={0,0,0};
        else if(name=="lightnorm")v={0,.8f,.6f};
        else if(name=="sunlight_color"||name=="moonlight_color")v={.4f+.02f*float(generation),.36f,.32f};
        else if(name=="ambient_color")v={.15f,.18f,.22f};
        else if(name=="blue_horizon")v={.07f,.10f,.14f};
        else if(name=="blue_density")v={.01f,.015f,.025f};
        else if(name=="sun_up_factor"||name=="cube_snapshot")v[0]=1;
        else if(name=="haze_horizon")v[0]=.08f;
        else if(name=="haze_density")v[0]=.05f;
        else if(name=="density_multiplier")v[0]=.001f;
        else if(name=="distance_multiplier"||name=="sun_moon_glow_factor"||name=="sky_hdr_scale"||name=="cloud_scale")v[0]=1;
        else if(name=="max_y")v[0]=800;
        else if(name=="glow")v={.2f,.5f,-.5f};
        else if(name=="env_mat")v={1,0,0,0,1,0,0,0,1};
        return SkyUniformStatus::Captured;
    });
}
static void checkStockSquashedSkyProjection(const ReflectionProbeSourceScene& source)
{
    check(source.skyDomes.size()==1 && source.skyDomes[0].sample.parameters.pass==SkyDomePass::Haze,
        "source fixture retains its single original haze dome without claiming cloud/body coverage");
    auto expected=source.observation.projection;
    // Original LLGLSquashToFarClip, in the retained column-major GL matrix.
    // Only the sky draw changes; geometry/soften keep the observed camera.
    for(unsigned column=0;column<4;++column)expected[column*4+2]=.99999f*expected[column*4+3];
    check(source.skyDomes[0].sample.projection==expected && expected!=source.observation.projection &&
        source.skyDomes[0].sample.modelView==source.observation.view,
        "actual sky draw retains stock far-clip squash and the independent original observed camera");
}
static ReflectionProbeSourceScene scene(ReflectionProbeUpdateIdentity id,Id generation,
    const ReflectionProbeFaceObservation& observation,float radianceScale,float irradianceScale,float ambiance,
    Profile profile=Profile::ModernColored)
{
    ReflectionProbeSourceScene out;out.identity=id;out.generation=generation;out.observation=observation;
    out.features.observed=true;out.features.cubeSnapshot=1;
    out.features.gbufferFormats={{0x8058,0x8058,0x805b,0x881b,0x81a6}};out.features.sourceHdrFormat=0x881a;
    out.features.refmapLevel=out.features.heroProbeCount=out.features.hasPlanarMirror=0;
    out.baseDefaultAmbiance=ambiance;out.resetFade=1;
    const bool classic=profile==Profile::ClassicColored,highEnergy=profile==Profile::HighEnergy;
    out.skyPolicy={observation.frame,observation.extent,1.5f,classic?1:0};
    out.lighting.lightDirection={{0,.8f,.6f}};out.lighting.lightNorm={{0,.8f,.6f}};
    // Neutral materials isolate actual atmospheric modern gray/classic color.
    // The separate high-energy source remains finite before half storage, but
    // its direct diffuse light exceeds 65504 in both material terminals.
    out.lighting.sunlight=highEnergy?std::array<float,3>{{64,64,64}}:std::array<float,3>{{0,0,0}};
    out.lighting.ambient={{.8f,.3f,.1f}};out.lighting.classicMode=classic?1.f:0.f;
    out.lighting.skySunlightScale=highEnergy?64.f:1.f;
    out.lighting.blueDensity={{.01f,.015f,.025f}};out.lighting.hazeDensity=.05f;
    out.lighting.densityMultiplier=.001f;out.lighting.maxY=800;
    out.pbrLighting.frame=observation.frame;out.pbrLighting.maxProbeLod=5;
    out.pbrLighting.radianceScale=radianceScale;out.pbrLighting.irradianceScale=irradianceScale*ambiance;
    out.defaultProbeInfluence.sphere={{0,0,0,4096}};
    out.defaultProbeInfluence.parameters={{out.pbrLighting.irradianceScale,radianceScale,1,-4096}};
    out.pbrLighting.inverseProjection=terrainLightingInverseProjection(observation.projection);
    out.pbrLighting.brdf=lookup(SkyTextureRole::Environment,7001,{{.5f,.125f,0,1}});
    out.pbrLighting.legacyLightFunc=lookup(SkyTextureRole::Environment,7002,{{.25f,0,0,1}});
    ReflectionProbeSourceSkyDomeDraw dome;dome.sample.frame=observation.frame;dome.sample.geometryRevision=901;
    dome.sample.modelView=observation.view;dome.sample.projection=observation.projection;
    for(unsigned column=0;column<4;++column)
        dome.sample.projection[column*4+2]=.99999f*dome.sample.projection[column*4+3];
    dome.sample.effectiveUniforms=skyUniforms(unsigned(generation));
    dome.sample.textures[1]=lookup(SkyTextureRole::Rainbow,7011,{{.01f,.02f,.03f,1}});
    dome.sample.textures[2]=lookup(SkyTextureRole::Halo,7012,{{.02f,.01f,.01f,1}});
    SkyGeometrySource geometry;geometry.vertices.resize(4);geometry.indices={0,1,2,3};
    const float corners[4][2]={{-30,-30},{-30,30},{30,-30},{30,30}};
    for(unsigned n=0;n<4;++n){const auto position=world(observation.view,corners[n][0],corners[n][1],-30);
        std::copy(position.begin(),position.end(),geometry.vertices[n].position);}
    dome.geometry.push_back(std::move(geometry));out.skyDomes.push_back(std::move(dome));
    for(unsigned kind=0;kind<2;++kind){
        const bool pbr=kind!=0;ReflectionProbeSourceTerrainBatch batch;
        TerrainMaterialState material;material.objectPlaneS={.0625f,0,0,0};material.objectPlaneT={0,.0625f,0,0};
        material.mode=pbr?TerrainMode::PbrMaterials:TerrainMode::LegacyTextures;material.pbrDetailMode=-3;
        std::vector<TerrainTexture> assets;
        for(unsigned n=0;n<4;++n)assets.push_back(texture(static_cast<TerrainTextureRole>(unsigned(pbr?TerrainTextureRole::BaseColor0:TerrainTextureRole::LegacyDetail0)+n),observation.face,pbr,highEnergy));
        if(pbr)for(unsigned n=0;n<4;++n)assets.push_back(texture(static_cast<TerrainTextureRole>(unsigned(TerrainTextureRole::MetalRough0)+n),observation.face,true,highEnergy));
        assets.push_back(texture(TerrainTextureRole::AlphaRamp,observation.face,false));
        std::array<TerrainVertex,4> vertices;const float x0=pbr?.375f:-2.25f,x1=pbr?2.25f:-.375f;
        const float points[4][2]={{x0,-2.25f},{x1,-2.25f},{x0,-.75f},{x1,-.75f}};
        for(unsigned n=0;n<4;++n){vertices[n].position=world(observation.view,points[n][0],points[n][1],-3);
            vertices[n].normal=world(observation.view,0,0,1);vertices[n].tangent={observation.view[0],observation.view[4],observation.view[8],1};}
        const std::uint32_t indices[]={0,1,2,2,1,3};TerrainDrawSource draw;
        draw.resource=8001+kind;draw.revision=1;draw.vertices=vertices.data();draw.vertexCount=4;
        draw.indices=indices;draw.indexCount=draw.selectedIndexCount=6;
        check(batch.snapshot.capture({observation.frame,1,8101+kind,1},material,assets.data(),assets.size(),&draw,1)==TerrainCheck::Ready,"deep-own original authored terrain geometry/assets");
        batch.view.width=batch.view.height=side;TerrainDrawMatrices matrices;
        matrices.modelView=transpose(observation.view);matrices.normalTransform=matrices.modelView;
        matrices.modelViewProjection=terrainClipFromOpenGL(multiply(observation.projection,observation.view));
        batch.view.matrices={matrices};batch.lighting=out.lighting;out.terrain.push_back(std::move(batch));
    }
    check(out.exclusion.capture({observation.frame,1,9001,1},{320,180},nullptr,0)==GrassCheck::Ready,"explicit independently sized empty WHITE exclusion pass");
    out.exclusionExtent={320,180};out.census.exclusionClearWhite=true;
    for(auto& pass:out.census.passes)pass={true,true,false,0,0};
    out.census.pass(ReflectionProbeSourcePass::SkyDome)={true,true,false,1,1};
    out.census.pass(ReflectionProbeSourcePass::Terrain)={true,true,false,2,2};
    out.census.pass(ReflectionProbeSourcePass::Lighting)={true,true,false,1,1};
    if(observation.phase==ReflectionProbeSourcePhase::Direct)out.census.pass(ReflectionProbeSourcePass::Clouds)={false,true,true,0,0};
    return out;
}

struct SourceOracle
{
    pf::GlOracle& gl;GLuint haze=0,legacy=0,pbr=0,soften=0,framebuffer=0,vao=0,vbo=0,ibo=0,uniformBuffer=0;
    std::array<GLuint,5> gbuffer{};GLuint color=0;
    std::array<float,16> lastSkyProgramMvp{};
    std::vector<std::string> stockFiles;
    explicit SourceOracle(pf::GlOracle& owner):gl(owner)
    {
        auto& a=gl.api;a.glGenFramebuffers(1,&framebuffer);a.glGenVertexArrays(1,&vao);a.glGenBuffers(1,&vbo);a.glGenBuffers(1,&ibo);a.glGenBuffers(1,&uniformBuffer);
        for(unsigned n=0;n<5;++n){glGenTextures(1,&gbuffer[n]);glBindTexture(GL_TEXTURE_2D,gbuffer[n]);
            // Match LLRenderTarget's original unsized diffuse/ORM request.
            // The shared production metadata helper proves its real storage.
            const GLint formats[]={GL_RGBA,GL_RGBA,GL_RGBA16,GL_RGB16F,GL_DEPTH_COMPONENT24};
            glTexImage2D(GL_TEXTURE_2D,0,formats[n],side,side,0,n==4?GL_DEPTH_COMPONENT:GL_RGBA,
                n==4?GL_UNSIGNED_INT:GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);}
        color=gl.texture2D(side,GL_RGBA16F);compile();
    }
    static std::string prefix(GLenum stage)
    { return std::string("#version 420 core\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 0\n#define HAS_EMISSIVE 1\n#define MAX_JOINTS_PER_MESH_OBJECT 110\n")+
        (stage==GL_VERTEX_SHADER?"#define VERTEX_SHADER 1\n":"#define FRAGMENT_SHADER 1\n")+
        "#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n#define GBUFFER_FLAG_HAS_ATMOS 0.34\n#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\nstruct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n"; }
    void attach(GLuint program,GLenum stage,const char* path,const std::string& permutations="")
    {
        const auto name=gl.api.glCreateShader(stage);const auto source=prefix(stage)+permutations+pf::shader(path);
        stockFiles.push_back(path);const char* data=source.c_str();gl.api.glShaderSource(name,1,&data,nullptr);gl.api.glCompileShader(name);
        GLint ok=0;gl.api.glGetShaderiv(name,GL_COMPILE_STATUS,&ok);if(!ok){char log[16384]{};gl.api.glGetShaderInfoLog(name,sizeof(log),nullptr,log);std::cerr<<path<<'\n'<<log;}
        check(ok!=0,std::string("compile unchanged actual stock source ")+path);gl.api.glAttachShader(program,name);gl.api.glDeleteShader(name);
    }
    void link(GLuint program){gl.api.glLinkProgram(program);GLint ok=0;gl.api.glGetProgramiv(program,GL_LINK_STATUS,&ok);if(!ok){char log[16384]{};gl.api.glGetProgramInfoLog(program,sizeof(log),nullptr,log);std::cerr<<log;}check(ok!=0,"link complete unchanged actual source shader and original providers");}
    void compile()
    {
        haze=gl.api.glCreateProgram();attach(haze,GL_VERTEX_SHADER,"class1/deferred/skyV.glsl");attach(haze,GL_FRAGMENT_SHADER,"class1/deferred/skyF.glsl");attach(haze,GL_FRAGMENT_SHADER,"class1/environment/srgbF.glsl");link(haze);
        legacy=gl.api.glCreateProgram();attach(legacy,GL_VERTEX_SHADER,"class1/deferred/terrainV.glsl");attach(legacy,GL_FRAGMENT_SHADER,"class1/deferred/globalF.glsl");attach(legacy,GL_FRAGMENT_SHADER,"class1/deferred/terrainF.glsl");link(legacy);
        const std::string permutation="#define TERRAIN_PBR_DETAIL -3\n#define TERRAIN_PLANAR_TEXTURE_SAMPLE_COUNT 1\n#define TERRAIN_PAINT_TYPE 0\n";
        pbr=gl.api.glCreateProgram();attach(pbr,GL_VERTEX_SHADER,"class1/deferred/textureUtilV.glsl",permutation);attach(pbr,GL_VERTEX_SHADER,"class1/deferred/pbrterrainV.glsl",permutation);
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/deferred/pbrterrainUtilF.glsl","class1/deferred/pbrterrainF.glsl"})attach(pbr,GL_FRAGMENT_SHADER,file,permutation);link(pbr);
        soften=gl.api.glCreateProgram();const auto vs=gl.api.glCreateShader(GL_VERTEX_SHADER);
        const char* vertex="#version 420 core\nout vec2 vary_fragcoord;void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);vary_fragcoord=p;gl_Position=vec4(p*2-1,0,1);}";
        gl.api.glShaderSource(vs,1,&vertex,nullptr);gl.api.glCompileShader(vs);GLint ok=0;gl.api.glGetShaderiv(vs,GL_COMPILE_STATUS,&ok);check(ok!=0,"independent stock soften full-screen vertex");gl.api.glAttachShader(soften,vs);gl.api.glDeleteShader(vs);
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl","class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl","class1/deferred/gbufferUtil.glsl","class3/deferred/softenLightF.glsl"})attach(soften,GL_FRAGMENT_SHADER,file);link(soften);
    }
    GLint location(GLuint program,const char* name){return gl.api.glGetUniformLocation(program,name);}
    void f(GLuint p,const char* name,float value){gl.api.glUniform1f(location(p,name),value);}
    void i(GLuint p,const char* name,int value){gl.api.glUniform1i(location(p,name),value);}
    void v3(GLuint p,const char* name,const std::array<float,3>& value){gl.api.glUniform3fv(location(p,name),1,value.data());}
    void m4(GLuint p,const char* name,const std::array<float,16>& value){gl.api.glUniformMatrix4fv(location(p,name),1,GL_FALSE,value.data());}
    GLuint skyTexture(const SkyTextureSnapshot& source)
    { GLuint image=0;glGenTextures(1,&image);glBindTexture(GL_TEXTURE_2D,image);const auto& mip=source.mips[0];
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,GLsizei(mip.width),GLsizei(mip.height),0,GL_RGBA,GL_FLOAT,mip.bytes.data());
        const auto wrap=[](SkyTextureWrap value){return value==SkyTextureWrap::Clamp?GL_CLAMP_TO_EDGE:
            (value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_REPEAT);};
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(source.u));glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(source.v));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);return image; }
    void bind(GLuint p,const char* name,unsigned unit,GLuint image,GLenum target=GL_TEXTURE_2D)
    { gl.api.glActiveTexture(GL_TEXTURE0+unit);glBindTexture(target,image);i(p,name,int(unit)); }
    void attribute(GLuint p,const char* name,GLint count,GLsizei stride,std::size_t offset)
    { const auto at=gl.api.glGetAttribLocation(p,name);if(at>=0){gl.api.glVertexAttribPointer(GLuint(at),count,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset));gl.api.glEnableVertexAttribArray(GLuint(at));} }
    void geometry(const ReflectionProbeSourceScene& source)
    {
        auto& a=gl.api;a.glBindFramebuffer(GL_FRAMEBUFFER,framebuffer);const GLenum attachments[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3};
        for(unsigned n=0;n<4;++n)a.glFramebufferTexture2D(GL_FRAMEBUFFER,attachments[n],GL_TEXTURE_2D,gbuffer[n],0);
        a.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,gbuffer[4],0);
        entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers")(4,attachments);check(a.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"original exact RGBA8/RGBA16/RGB16F/D24 G-buffer");
        glViewport(0,0,side,side);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glClearColor(0,0,0,1);glClearDepth(1);glDepthMask(GL_TRUE);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
        a.glBindVertexArray(vao);a.glBindBuffer(GL_ARRAY_BUFFER,vbo);a.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo);
        checkStockSquashedSkyProjection(source);
        const auto& dome=source.skyDomes[0];a.glUseProgram(haze);m4(haze,"modelview_projection_matrix",multiply(dome.sample.projection,dome.sample.modelView));
        a.glGetUniformfv(haze,location(haze,"modelview_projection_matrix"),lastSkyProgramMvp.data());
        check(lastSkyProgramMvp==multiply(dome.sample.projection,dome.sample.modelView),
            "actual original linked haze program retains the submitted stock squashed sky matrix");
        const auto& uniforms=*dome.sample.effectiveUniforms;for(unsigned n=0;n<uniforms.fields.size();++n){const auto& d=skyUniformDefinitions[n];const auto& value=uniforms.fields[n];const auto at=location(haze,d.name);if(at<0)continue;
            if(d.type==SkyUniformType::Scalar)a.glUniform1f(at,value.values[0]);else if(d.type==SkyUniformType::Integer)a.glUniform1i(at,int(value.values[0]));else if(d.type==SkyUniformType::Vector3)a.glUniform3fv(at,1,value.values.data());else a.glUniformMatrix3fv(at,1,GL_FALSE,value.values.data());}
        std::vector<GLuint> assets;for(unsigned n=0;n<2;++n){a.glActiveTexture(GL_TEXTURE0+n);const auto image=skyTexture(*dome.sample.textures[n+1]);assets.push_back(image);bind(haze,n?"halo_map":"rainbow_map",n,image);}
        for(const auto& draw:dome.geometry){a.glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(draw.vertices.size()*sizeof(SkyVertex)),draw.vertices.data(),GL_STATIC_DRAW);a.glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(draw.indices.size()*4),draw.indices.data(),GL_STATIC_DRAW);attribute(haze,"position",3,sizeof(SkyVertex),offsetof(SkyVertex,position));glDepthMask(GL_FALSE);glDrawElements(GL_TRIANGLE_STRIP,GLsizei(draw.indices.size()),GL_UNSIGNED_INT,nullptr);}
        ++stockSquashedSkyProjectionsGL;
        glDepthMask(GL_TRUE);
        for(const auto& batch:source.terrain){const auto& snapshot=batch.snapshot;const auto& material=snapshot.material();const bool isPbr=material.mode==TerrainMode::PbrMaterials;const auto program=isPbr?pbr:legacy;a.glUseProgram(program);
            m4(program,"modelview_matrix",source.observation.view);m4(program,"modelview_projection_matrix",multiply(source.observation.projection,source.observation.view));m4(program,"texture_matrix0",identity());
            const auto row=transpose(source.observation.view);std::array<float,9> normal{};for(unsigned r=0;r<3;++r)for(unsigned c=0;c<3;++c)normal[c*3+r]=row[r*4+c];a.glUniformMatrix3fv(location(program,"normal_matrix"),1,GL_FALSE,normal.data());
            a.glUniform4fv(location(program,"object_plane_s"),1,material.objectPlaneS.data());a.glUniform4fv(location(program,"object_plane_t"),1,material.objectPlaneT.data());
            if(isPbr){std::array<float,20> transforms{};for(unsigned n=0;n<4;++n){transforms[n*5+3]=1;transforms[n*5+4]=1;}a.glUniform4fv(location(program,"terrain_texture_transforms"),5,transforms.data());
                const float factors[16]={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},ones[4]={1,1,1,1},zero[4]={0,0,0,0};a.glUniform4fv(location(program,"baseColorFactors"),4,factors);a.glUniform4fv(location(program,"metallicFactors"),1,ones);a.glUniform4fv(location(program,"roughnessFactors"),1,ones);a.glUniform4fv(location(program,"minimum_alphas"),1,zero);}
            unsigned unit=0;for(const auto& asset:snapshot.textures()){a.glActiveTexture(GL_TEXTURE0+unit);GLuint image=0;glGenTextures(1,&image);assets.push_back(image);glBindTexture(GL_TEXTURE_2D,image);const auto& mip=asset.mips[0];glTexImage2D(GL_TEXTURE_2D,0,asset.format==TerrainTextureFormat::SRGBA8?GL_SRGB8_ALPHA8:GL_RGBA8,GLsizei(mip.width),GLsizei(mip.height),0,GL_RGBA,GL_UNSIGNED_BYTE,mip.bytes.data());glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                std::string name="alpha_ramp";if(asset.role!=TerrainTextureRole::AlphaRamp){if(!isPbr)name="detail_"+std::to_string(unsigned(asset.role));else if(unsigned(asset.role)<=unsigned(TerrainTextureRole::BaseColor3))name="detail_"+std::to_string(unsigned(asset.role)-unsigned(TerrainTextureRole::BaseColor0))+"_base_color";else name="detail_"+std::to_string(unsigned(asset.role)-unsigned(TerrainTextureRole::MetalRough0))+"_metallic_roughness";}i(program,name.c_str(),int(unit++));}
            a.glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(snapshot.vertices().size()*sizeof(TerrainVertex)),snapshot.vertices().data(),GL_STATIC_DRAW);a.glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(snapshot.indices().size()*4),snapshot.indices().data(),GL_STATIC_DRAW);
            attribute(program,"position",3,sizeof(TerrainVertex),offsetof(TerrainVertex,position));attribute(program,"normal",3,sizeof(TerrainVertex),offsetof(TerrainVertex,normal));attribute(program,"tangent",4,sizeof(TerrainVertex),offsetof(TerrainVertex,tangent));attribute(program,"texcoord1",2,sizeof(TerrainVertex),offsetof(TerrainVertex,uv1));glDrawElements(GL_TRIANGLES,GLsizei(snapshot.indices().size()),GL_UNSIGNED_INT,nullptr);}
        glDeleteTextures(GLsizei(assets.size()),assets.data());check(glGetError()==GL_NO_ERROR&&debugErrors==0,"unchanged geometry shaders draw only original authored assets");
    }
    void probeUniformBindingChecks(GLuint blockIndex,GLint bytes)
    {
        check(bytes>16,"actual ReflectionProbes block has a meaningful truncated-range control");
        ProbeUniformMetadataApi metadata;ProbeUniformBufferObservation observed;std::string diagnostic;
        GLint originalGeneral=0;glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&originalGeneral);
        GLint originalIndexed=0;metadata.glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,0,&originalIndexed);
        check(originalGeneral==GLint(uniformBuffer) && originalIndexed==GLint(uniformBuffer),
            "original probe BufferBase and general binding checkpoint is actual shader input");
        const auto generalUnchanged=[&] {
            GLint general=-1;glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&general);
            check(general==0,"read-only probe UBO helper preserves an independently unbound general binding");
        };
        // General and indexed bindings are independent. A helper that queries
        // the current generic buffer instead of the named indexed object fails.
        gl.api.glBindBuffer(GL_UNIFORM_BUFFER,0);
        check(captureProbeUniformBufferBinding(metadata,soften,blockIndex,uniformBuffer,std::size_t(bytes),observed,diagnostic) &&
            observed.valid() && diagnostic.empty() && observed.buffer==uniformBuffer && observed.binding==0 &&
            observed.blockBytes==bytes && observed.allocationBytes==bytes && observed.effectiveBytes==std::uint64_t(bytes) &&
            observed.indexedStart==0 && (observed.indexedSize==0 || observed.indexedSize==bytes),
            "production helper accepts actual BufferBase full named allocation, including indexed size zero");
        generalUnchanged();const auto originalBase=observed;
        ++probeUniformBaseCaptures;probeUniformBaseZeroSizeCaptures+=observed.indexedSize==0;
        const auto bindRange=entry<PFNGLBINDBUFFERRANGEPROC>("glBindBufferRange");
        bindRange(GL_UNIFORM_BUFFER,0,uniformBuffer,0,GLsizeiptr(bytes));gl.api.glBindBuffer(GL_UNIFORM_BUFFER,0);
        check(captureProbeUniformBufferBinding(metadata,soften,blockIndex,uniformBuffer,std::size_t(bytes),observed,diagnostic) &&
            observed.valid() && diagnostic.empty() && observed.buffer==uniformBuffer && observed.blockBytes==bytes &&
            observed.indexedStart==0 && observed.indexedSize==bytes && observed.allocationBytes==bytes &&
            observed.effectiveBytes==std::uint64_t(bytes),"production helper accepts actual explicit full BufferRange");
        generalUnchanged();++probeUniformRangeCaptures;
        bindRange(GL_UNIFORM_BUFFER,0,uniformBuffer,0,GLsizeiptr(bytes-16));gl.api.glBindBuffer(GL_UNIFORM_BUFFER,0);
        check(!captureProbeUniformBufferBinding(metadata,soften,blockIndex,uniformBuffer,std::size_t(bytes),observed,diagnostic) &&
            !observed.valid() && !observed.captured && !observed.buffer && !observed.effectiveBytes &&
            diagnostic=="probe-ubo-buffer-layout-or-range", "production helper rejects actual truncated BufferRange without stale observation");
        generalUnchanged();++probeUniformTruncatedRejections;
        entry<PFNGLBINDBUFFERBASEPROC>("glBindBufferBase")(GL_UNIFORM_BUFFER,0,GLuint(originalIndexed));
        gl.api.glBindBuffer(GL_UNIFORM_BUFFER,GLuint(originalGeneral));
        GLint restoredGeneral=0,restoredIndexed=0;GLint64 restoredStart=-1,restoredSize=-1;
        glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&restoredGeneral);
        metadata.glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,0,&restoredIndexed);
        entry<PFNGLGETINTEGER64I_VPROC>("glGetInteger64i_v")(GL_UNIFORM_BUFFER_START,0,&restoredStart);
        entry<PFNGLGETINTEGER64I_VPROC>("glGetInteger64i_v")(GL_UNIFORM_BUFFER_SIZE,0,&restoredSize);
        check(restoredGeneral==originalGeneral && restoredIndexed==originalIndexed &&
            restoredStart==originalBase.indexedStart && restoredSize==originalBase.indexedSize &&
            glGetError()==GL_NO_ERROR && debugErrors==0,
            "restore original Base range and general binding exactly before unchanged soften draw");
    }
    void probes(const ReflectionProbeSourceScene& source,GLuint prior,GLuint fresh)
    {
        auto& a=gl.api;const auto index=entry<PFNGLGETUNIFORMBLOCKINDEXPROC>("glGetUniformBlockIndex")(soften,"ReflectionProbes");check(index!=GL_INVALID_INDEX,"actual original ReflectionProbes block retained");
        GLint bytes=0;entry<PFNGLGETACTIVEUNIFORMBLOCKIVPROC>("glGetActiveUniformBlockiv")(soften,index,GL_UNIFORM_BLOCK_DATA_SIZE,&bytes);check(bytes>0&&bytes<=65536,"bounded original full default-probe UBO");std::vector<std::uint8_t> data(std::size_t(bytes),0);
        const auto set=[&](const char* name,const void* values,std::size_t count){GLuint field=GL_INVALID_INDEX;entry<PFNGLGETUNIFORMINDICESPROC>("glGetUniformIndices")(soften,1,&name,&field);if(field==GL_INVALID_INDEX)return;GLint offset=0;entry<PFNGLGETACTIVEUNIFORMSIVPROC>("glGetActiveUniformsiv")(soften,1,&field,GL_UNIFORM_OFFSET,&offset);check(offset>=0&&std::size_t(offset)+count<=data.size(),"actual linked original UBO member bounds");std::memcpy(data.data()+offset,values,count);};
        const int one=1,zero=0;const auto& influence=source.defaultProbeInfluence;
        set("refSphere[0]",influence.sphere.data(),sizeof(influence.sphere));set("refParams[0]",influence.parameters.data(),sizeof(influence.parameters));set("refIndex[0]",influence.index.data(),sizeof(influence.index));set("refmapCount",&one,4);set("heroProbeCount",&zero,4);
        a.glBindBuffer(GL_UNIFORM_BUFFER,uniformBuffer);a.glBufferData(GL_UNIFORM_BUFFER,bytes,data.data(),GL_STATIC_DRAW);entry<PFNGLBINDBUFFERBASEPROC>("glBindBufferBase")(GL_UNIFORM_BUFFER,0,uniformBuffer);entry<PFNGLUNIFORMBLOCKBINDINGPROC>("glUniformBlockBinding")(soften,index,0);
        probeUniformBindingChecks(index,bytes);
        bind(soften,"reflectionProbes",5,prior,GL_TEXTURE_CUBE_MAP_ARRAY);bind(soften,"irradianceProbes",6,fresh?fresh:prior,GL_TEXTURE_CUBE_MAP_ARRAY);bind(soften,"heroProbes",5,prior,GL_TEXTURE_CUBE_MAP_ARRAY);
    }
    void sourceFormatChecks()
    {
        ProbeSourceFormatMetadataApi metadata;
        const std::array<GLuint,6> textures{{gbuffer[0],gbuffer[1],gbuffer[2],gbuffer[3],gbuffer[4],color}};
        const std::array<std::uint32_t,6> expected{{GL_RGBA8,GL_RGBA8,GL_RGBA16,GL_RGB16F,GL_DEPTH_COMPONENT24,GL_RGBA16F}};
        for(unsigned n=0;n<textures.size();++n) {
            ProbeSourceTextureFormatObservation observed;std::string diagnostic;
            check(captureProbeSourceTextureFormat(metadata,textures[n],observed,diagnostic) && diagnostic.empty() &&
                observed.effectiveFormat==expected[n],
                "production source-format helper observes all six actual soften inputs/HDR target exactly");
            if(observed.canonicalized) {
                check(n<2 && observed.reportedFormat==GL_RGBA && observed.effectiveFormat==GL_RGBA8 &&
                    observed.rgbaBits==std::array<int,4>{{8,8,8,8}} &&
                    observed.rgbaTypes==std::array<int,4>{{GL_UNSIGNED_NORMALIZED,GL_UNSIGNED_NORMALIZED,GL_UNSIGNED_NORMALIZED,GL_UNSIGNED_NORMALIZED}},
                    "only original unsized RGBA with actual 4x8 UNORM storage canonicalizes to RGBA8");
                ++sourceUnsizedRgbaCanonicalized;
            } else check(observed.reportedFormat==expected[n],"all other source internal formats retain their exact reported enum");
            ++sourceFormatObservations;sourceRgba8Effective+=observed.effectiveFormat==GL_RGBA8;
        }
        check(glGetError()==GL_NO_ERROR && debugErrors==0,"source format observations leave original GL correctness inventory clean");
    }
    std::vector<std::uint8_t> draw(const ReflectionProbeSourceScene& source,GLuint prior,GLuint fresh)
    {
        geometry(source);auto& a=gl.api;gl.target(color,side);a.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,0,0);
        glDisable(GL_DEPTH_TEST);glDepthMask(GL_FALSE);glDisable(GL_BLEND);a.glUseProgram(soften);a.glBindVertexArray(vao);
        const char* names[]={"diffuseRect","specularRect","normalMap","emissiveRect","depthMap"};for(unsigned n=0;n<5;++n)bind(soften,names[n],n,gbuffer[n]);
        const auto& l=source.lighting;v3(soften,"sun_dir",l.lightDirection);v3(soften,"moon_dir",l.lightDirection);v3(soften,"lightnorm",l.lightNorm);v3(soften,"sunlight_color",l.sunlight);v3(soften,"moonlight_color",l.sunlight);v3(soften,"ambient_color",l.ambient);v3(soften,"blue_density",l.blueDensity);v3(soften,"blue_horizon",{{.07f,.10f,.14f}});v3(soften,"glow",{{.2f,.5f,-.5f}});
        f(soften,"haze_density",l.hazeDensity);f(soften,"cloud_shadow",l.cloudShadow);f(soften,"density_multiplier",l.densityMultiplier);f(soften,"max_y",l.maxY);f(soften,"sky_sunlight_scale",l.skySunlightScale);f(soften,"sky_ambient_scale",l.skyAmbientScale);f(soften,"haze_horizon",.08f);f(soften,"distance_multiplier",1);f(soften,"sun_moon_glow_factor",1);f(soften,"sky_hdr_scale",source.skyPolicy.skyHdrScale);f(soften,"max_probe_lod",5);
        i(soften,"classic_mode",int(l.classicMode));i(soften,"sun_up_factor",1);i(soften,"cube_snapshot",1);i(soften,"camera_underwater",0);i(soften,"use_specular_occlusion",0);
        for(const char* name:{"volumetric_rays","use_ssgi","use_sss","use_water_caustics","use_cloud_shadows","use_contact_shadows"})i(soften,name,0);
        f(soften,"mirror_flag",0);const auto inverse=source.pbrLighting.inverseProjection;auto glInverse=inverse;
        for(unsigned c=0;c<4;++c){glInverse[8+c]=inverse[8+c]*.5f;glInverse[12+c]=inverse[8+c]*.5f+inverse[12+c];}m4(soften,"inv_proj",glInverse);
        const float size[2]={float(side),float(side)};entry<PFNGLUNIFORM2FVPROC>("glUniform2fv")(location(soften,"screen_res"),1,size);
        const auto env=source.pbrLighting.environmentTransform;a.glUniformMatrix3fv(location(soften,"env_mat"),1,GL_TRUE,env.data());
        std::array<GLuint,2> assets{};a.glActiveTexture(GL_TEXTURE0+7);assets[0]=skyTexture(source.pbrLighting.brdf);bind(soften,"brdfLut",7,assets[0]);a.glActiveTexture(GL_TEXTURE0+8);assets[1]=skyTexture(source.pbrLighting.legacyLightFunc);bind(soften,"lightFunc",8,assets[1]);
        probes(source,prior,fresh);sourceFormatChecks();glDrawArrays(GL_TRIANGLES,0,3);glDeleteTextures(2,assets.data());
        auto result=gl.read(color,side,true);check(glGetError()==GL_NO_ERROR&&debugErrors==0,"complete original soften source pixels without GL correctness errors");return result;
    }
    std::vector<std::uint8_t> depth()
    { std::vector<std::uint8_t> out(std::size_t(side)*side*4);entry<PFNGLGETTEXTURESUBIMAGEPROC>("glGetTextureSubImage")(gbuffer[4],0,0,0,0,side,side,1,GL_DEPTH_COMPONENT,GL_FLOAT,GLsizei(out.size()),out.data());check(glGetError()==GL_NO_ERROR,"original D24 depth observed as finite float");return out; }
};

// A focused real-link witness for the production observer, without native
// device creation, source rendering, readback or changes to the stock GLSL.
static void linkProfileOnly()
{
    const unsigned firstCheck=checks;
    struct MetadataApi
    {
        decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
        PFNGLGETPROGRAMIVPROC glGetProgramiv=entry<PFNGLGETPROGRAMIVPROC>("glGetProgramiv");
        PFNGLGETUNIFORMINDICESPROC glGetUniformIndices=entry<PFNGLGETUNIFORMINDICESPROC>("glGetUniformIndices");
        PFNGLGETACTIVEUNIFORMSIVPROC glGetActiveUniformsiv=entry<PFNGLGETACTIVEUNIFORMSIVPROC>("glGetActiveUniformsiv");
        PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation=entry<PFNGLGETUNIFORMLOCATIONPROC>("glGetUniformLocation");
        PFNGLGETUNIFORMIVPROC glGetUniformiv=entry<PFNGLGETUNIFORMIVPROC>("glGetUniformiv");
        decltype(&::glGetError) glGetError=&::glGetError;
    } api;
    const auto useProgram=entry<PFNGLUSEPROGRAMPROC>("glUseProgram");
    GLint priorProgram=0;glGetIntegerv(GL_CURRENT_PROGRAM,&priorProgram);
    check(glGetError()==GL_NO_ERROR,"focused link proof starts with clean current-program state");
    struct RestoreProgram
    {
        PFNGLUSEPROGRAMPROC use=nullptr;GLint prior=0;
        ~RestoreProgram(){use(static_cast<GLuint>(prior));}
    } restore{useProgram,priorProgram};
    std::size_t stockShaders=0;
    unsigned admitted=0,rejected=0;
    {
        pf::GlOracle original;
        SourceOracle oracle(original);stockShaders=oracle.stockFiles.size();
        const auto prefix=SourceOracle::prefix(GL_FRAGMENT_SHADER);
        check(prefix.find("#define REFMAP_LEVEL 0\n")!=std::string::npos &&
            prefix.find("#define REF_SAMPLE_COUNT 32\n")!=std::string::npos,
            "actual original soften program is compiled default-only with thirty-two probe samples");
        for(const char* define:{"SSR","SUN_SHADOW","SPOT_SHADOW","HAS_SUN_SHADOW"})
            check(prefix.find(std::string("#define ")+define)==std::string::npos,
                "actual original soften prefix contains no cube-snapshot consumer permutation");
        check(std::find(oracle.stockFiles.begin(),oracle.stockFiles.end(),"class3/deferred/softenLightF.glsl")!=oracle.stockFiles.end() &&
            std::find(oracle.stockFiles.begin(),oracle.stockFiles.end(),"class3/deferred/reflectionProbeF.glsl")!=oracle.stockFiles.end(),
            "focused witness links the complete original class3 soften and reflection-probe modules");
        useProgram(oracle.soften);
        check(glGetError()==GL_NO_ERROR,"bind actual original soften program for metadata observation");
        const char* name="cube_snapshot";GLuint index=0;
        api.glGetUniformIndices(oracle.soften,1,&name,&index);
        check(glGetError()==GL_NO_ERROR && index==GL_INVALID_INDEX,
            "actual no-SSR no-shadow class3 program optimizes cube_snapshot out of its active uniforms");
        const GLint location=api.glGetUniformLocation(oracle.soften,name);
        check(glGetError()==GL_NO_ERROR && location==-1,
            "actual optimized-out cube_snapshot has no linked location");
        DefaultProbeCubeSnapshotScope scope;
        scope.defaultSourceCube=true;scope.shaderLevel=3;scope.refmapLevel="0";scope.linkedDefinesObserved=true;
        DefaultProbeCubeSnapshotObservation observed;
        std::string diagnostic;
        check(captureDefaultProbeCubeSnapshot(api,oracle.soften,scope,observed,diagnostic) &&
            observed.captured && !observed.uniformActive && observed.cubeSnapshot==1 && diagnostic.empty(),
            "production helper admits the actual optimized-out no-consumer source program");
        ++admitted;
        const auto refuse=[&](const DefaultProbeCubeSnapshotScope& invalid,const char* reason) {
            observed={true,true,1};
            check(!captureDefaultProbeCubeSnapshot(api,oracle.soften,invalid,observed,diagnostic) &&
                !observed.captured && !observed.uniformActive && observed.cubeSnapshot==-1 && diagnostic==reason,
                "actual linked source counterfactual rejects with cleared output and its exact diagnostic");
            check(glGetError()==GL_NO_ERROR,"focused rejection leaves GL error state clean");
            ++rejected;
        };
        auto consumer=scope;consumer.ssrDefined=true;
        refuse(consumer,"default-probe-cube-inactive-with-compiled-consumer");
        auto wrongDomain=scope;wrongDomain.defaultSourceCube=false;
        refuse(wrongDomain,"default-probe-invalid-linked-source-scope");
        check(oracle.haze!=oracle.soften,"current-program negative uses a different real linked program");
        useProgram(oracle.haze);
        check(glGetError()==GL_NO_ERROR,"bind different original program for the current-program negative");
        refuse(scope,"default-probe-current-program-mismatch");
    }
    useProgram(static_cast<GLuint>(priorProgram));
    GLint current=0;glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    check(current==priorProgram && glGetError()==GL_NO_ERROR && debugErrors==0,
        "focused real-link proof restores current program with zero GL correctness errors");
    std::cout<<"PASS native default-probe actual class3 linked profile checks="<<(checks-firstCheck)
        <<" admitted="<<admitted<<" rejected="<<rejected<<" stockShaders="<<stockShaders
        <<" cubeUniformActive=0 cubeUniformLocation=-1 refmapLevel=0 SSR=0 sunShadows=0"
        <<" D3DDevices=0 sourceDraws=0 GLImageReadbacks=0 GLErrors=0 currentProgramRestored=1\n";
}

struct RawReadback
{
    pf::Readback half;Com<ID3D12Resource> bytes;D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};UINT64 total=0;
    void depth(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* source)
    {
        auto desc=source->GetDesc();device->GetCopyableFootprints(&desc,0,1,0,&footprint,nullptr,nullptr,&total);
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC buffer{};buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=total;buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;buffer.SampleDesc.Count=1;buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        check(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&bytes))),"native source D32 raw evidence owner");
        pf::transition(list,source,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);D3D12_TEXTURE_COPY_LOCATION src{},dst{};src.pResource=source;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;dst.pResource=bytes.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=footprint;list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);pf::transition(list,source,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_DEPTH_WRITE);
    }
    std::vector<std::uint8_t> readDepth() const
    { void* mapped=nullptr;D3D12_RANGE range{0,SIZE_T(total)};check(SUCCEEDED(bytes->Map(0,&range,&mapped)),"retired native source D32 map");std::vector<std::uint8_t> out(std::size_t(side)*side*4);for(unsigned y=0;y<side;++y)std::memcpy(out.data()+std::size_t(y)*side*4,static_cast<const std::uint8_t*>(mapped)+footprint.Offset+std::size_t(y)*footprint.Footprint.RowPitch,side*4);D3D12_RANGE none{0,0};bytes->Unmap(0,&none);return out; }
};
struct Draw final:ReflectionProbeNativeSourceDraw
{
    Com<ID3D12Device> device;ReflectionProbeUpdateIdentity identity;Id generation;float ambiance;Profile profile;
    std::unique_ptr<DefaultProbeSourceDraw> adapter;std::shared_ptr<const ReflectionProbeSourceScene> original;
    ReflectionProbeGpuSourceInputs observed;pf::Readback source,rows;RawReadback depth;
    std::array<float,16> originalGlSkyProgramMvp{};
    Draw(ID3D12Device* d,ReflectionProbeUpdateIdentity id,Id g,float a,Profile p):device(d),identity(id),generation(g),ambiance(a),profile(p){}
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,
        const ReflectionProbeFaceObservation& observation,const ReflectionProbeGpuSourceInputs& environment) override
    {
        const bool bounce=observation.phase==ReflectionProbeSourcePhase::Bounce;
        check(environment.radiance.info().generation==generation-1&&
            environment.radianceScale==(bounce?1.f:.5f)&&environment.irradianceScale==(bounce?1.f:0.f),
            "actual source samples prior radiance with exact original direct/bounce weights");
        check(bounce?(environment.irradiance.valid()&&environment.irradiance.info().generation==generation):
            (generation==1?environment.irradiance.empty():environment.irradiance.info().generation==generation-1),
            "fresh completed native irradiance belongs to bounce; prior IR is dead in direct phase");
        observed=environment;original=std::make_shared<const ReflectionProbeSourceScene>(scene(identity,generation,observation,environment.radianceScale,environment.irradianceScale,ambiance,profile));
        check(multiply(original->skyDomes[0].sample.projection,original->skyDomes[0].sample.modelView)==originalGlSkyProgramMvp,
            "native source uses exactly the sky matrix consumed by the actual original GL shader program");
        adapter=std::make_unique<DefaultProbeSourceDraw>();std::string diagnostic;HRESULT hr=E_FAIL;
        {InheritedSamplerScope scope;hr=adapter->create(device.Get(),original,&diagnostic);}
        if(FAILED(hr)){std::cerr<<"source create "<<diagnostic<<" hr="<<std::hex<<hr<<std::dec<<std::endl;return hr;}
        {InheritedSamplerScope scope;hr=adapter->record(list,target,rtv,observation,environment);}
        if(FAILED(hr)){std::cerr<<"source record "<<adapter->diagnostics()<<" hr="<<std::hex<<hr<<std::dec<<std::endl;return hr;}
        checkStockSquashedSkyProjection(*original);++stockSquashedSkyProjectionsNative;
        pf::transition(list,target,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);source.record(device.Get(),list,target);pf::transition(list,target,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        auto* native=adapter->nativeSceneColor();pf::transition(list,native,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);rows.record(device.Get(),list,native);pf::transition(list,native,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET);
        depth.depth(device.Get(),list,adapter->nativeSceneDepth());return S_OK;
    }
};
static float half(std::uint16_t word)
{ const unsigned exponent=(word>>10)&31,mantissa=word&1023;check(exponent!=31,"all original half output channels finite");const float value=exponent?std::ldexp(1.f+float(mantissa)/1024.f,int(exponent)-15):std::ldexp(float(mantissa),-24);return word&32768?-value:value; }
static float value(const std::vector<std::uint8_t>& data,std::size_t component)
{ std::uint16_t word=0;std::memcpy(&word,data.data()+component*2,2);return half(word); }
static std::vector<std::uint8_t> flipDepth(const std::vector<std::uint8_t>& data)
{ std::vector<std::uint8_t> result(data.size());for(unsigned y=0;y<side;++y)std::memcpy(result.data()+std::size_t(y)*side*4,data.data()+std::size_t(side-1-y)*side*4,side*4);return result; }
struct Evidence
{
    std::filesystem::path folder;std::vector<std::string> files,entries,originalShaders;unsigned pairs=0,rowChanges=0,ambianceNative=0,ambianceGL=0;
    std::array<unsigned,2> modernGray{},classicColored{},highEnergyClamped{};
    std::array<std::set<unsigned>,2> highEnergyHalfCodes;
    explicit Evidence(std::filesystem::path path):folder(std::move(path)){check(!std::filesystem::exists(folder)&&std::filesystem::create_directories(folder),"new source-scene evidence preserves original failed attempts");}
    void save(const std::string& name,const std::vector<std::uint8_t>& bytes){pf::writeFile(folder/name,bytes);files.push_back(name);}
    void stock(std::vector<std::string> paths)
    {
        if(!originalShaders.empty())return;std::sort(paths.begin(),paths.end());paths.erase(std::unique(paths.begin(),paths.end()),paths.end());
        for(const auto& path:paths){std::string name=path;std::replace(name.begin(),name.end(),'/','-');name="stock-"+name;
            save(name,pf::readFile(std::filesystem::path("indra/newview/app_settings/shaders")/path));
            std::ostringstream entry;entry<<"{\"path\":"<<std::quoted(path)<<",\"file\":"<<std::quoted(name)<<'}';originalShaders.push_back(entry.str());}
    }
    void pair(const std::string& name,const Draw& draw,const std::vector<std::uint8_t>& reference,const std::vector<std::uint8_t>& referenceDepth)
    {
        const auto native=draw.source.read(true),rows=draw.rows.read(true),depth=draw.depth.readDepth(),glDepth=flipDepth(referenceDepth);
        save(name+"-native.f16",native);save(name+"-gl.f16",reference);save(name+"-native-screen-rows.f16",rows);save(name+"-native-depth.f32",depth);save(name+"-gl-depth.f32",glDepth);
        float maximum=0;for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){const auto p=std::size_t(y)*side+x,flipped=std::size_t(side-1-y)*side+x;
            for(unsigned c=0;c<4;++c){const auto a=value(native,p*4+c),b=value(reference,p*4+c),r=value(rows,flipped*4+c);if(c<3){maximum=std::max(maximum,std::fabs(a-b));check(std::fabs(a-b)<rgbBound,"all original RGB source pixels retain fixed world HDR bound");check(a==r,"final native cube row copy exactly reverses complete native screen RGB rows");rowChanges+=std::fabs(a-value(rows,p*4+c))>=rgbBound;}else check(a==1&&b==0&&r==1,"original source alpha0 and native source alpha1 are saved separately; filter RGB never consumes alpha");}
            float a=0,b=0;std::memcpy(&a,depth.data()+p*4,4);std::memcpy(&b,glDepth.data()+p*4,4);check(std::isfinite(a)&&std::isfinite(b)&&std::fabs(a-b)<depthBound,"every original D24/D32 source depth pixel retains fixed bound");}
        std::ostringstream item;item<<"{\"name\":"<<std::quoted(name)<<",\"width\":"<<side<<",\"maximumRGBError\":"<<std::setprecision(9)<<maximum<<",\"radianceScale\":"<<draw.observed.radianceScale<<",\"irradianceScale\":"<<draw.observed.irradianceScale<<",\"baseDefaultAmbiance\":"<<draw.ambiance<<",\"priorGeneration\":"<<draw.observed.radiance.info().generation<<",\"irradianceGeneration\":"<<(draw.observed.irradiance.empty()?0:draw.observed.irradiance.info().generation)<<",\"generation\":"<<draw.generation<<",\"phase\":"<<unsigned(draw.original->observation.phase)<<",\"face\":"<<draw.original->observation.face
            <<",\"lightingProfile\":"<<unsigned(draw.profile)<<",\"classicMode\":"<<draw.original->lighting.classicMode
            <<",\"sunlight\":"<<draw.original->lighting.sunlight[0]<<",\"skySunlightScale\":"<<draw.original->lighting.skySunlightScale
            <<",\"stockSkyProjection\":true,\"observedCameraProjection\":[";
        for(unsigned n=0;n<16;++n){if(n)item<<',';item<<draw.original->observation.projection[n];}
        item<<"],\"squashedSkyProjection\":[";
        for(unsigned n=0;n<16;++n){if(n)item<<',';item<<draw.original->skyDomes[0].sample.projection[n];}
        item<<"]}";entries.push_back(item.str());++pairs;
    }
    void report(const char* renderer)
    {
        check(pairs==96&&rowChanges>0&&ambianceNative>0&&ambianceGL>0&&!originalShaders.empty()&&
            modernGray==std::array<unsigned,2>{{12,12}}&&classicColored==std::array<unsigned,2>{{12,12}}&&
            highEnergyClamped==std::array<unsigned,2>{{144,144}},
            "all original pixels plus modern gray/classic colored ambient and pre-half HDR clamp controls");
        check(probeUniformBaseCaptures==pairs && probeUniformRangeCaptures==pairs &&
            probeUniformTruncatedRejections==pairs && probeUniformBaseZeroSizeCaptures<=pairs,
            "actual linked probe UBO helper exercised Base/full Range/truncated Range before every original source draw");
        check(sourceFormatObservations==pairs*6 && sourceRgba8Effective==pairs*2 && sourceUnsizedRgbaCanonicalized<=pairs*2,
            "actual source-format helper exercised six textures with two effective RGBA8 targets per source pair");
        check(stockSquashedSkyProjectionsNative==pairs && stockSquashedSkyProjectionsGL==pairs,
            "all original native/GL source pairs exercised stock squashed sky projection with unchanged camera");
        files.push_back("report.json");std::sort(files.begin(),files.end());std::ofstream file(folder/"report.json");
        file<<"{\"schema\":\"firedodo-native-reflection-probe-source-scene-v1\",\"status\":\"pass\",\"hardwareGPUExecuted\":true,\"GLRenderer\":"
            <<std::quoted(renderer)<<",\"width\":"<<side<<",\"pairs\":"<<pairs<<",\"RGBBound\":"<<rgbBound<<",\"depthBound\":"<<depthBound
            <<",\"alphaParityClaimed\":false,\"alphaPreservedAndFinite\":true,\"emissiveOriginalFormat\":\"RGB16F\","
            "\"emissiveNativeFormat\":\"RGBA16F-RGB-writes-and-RGB-consumers\",\"allOriginalPixelsCompared\":true,"
            "\"croppedPixels\":0,\"excludedPixels\":0,\"GLRenderedImageUploadsToNative\":0,\"liveViewerExecuted\":false,"
            "\"waterBodyCloudParityClaimed\":false,\"filteredOutputParityClaimed\":false,\"actualProducerUpdatesPerRun\":2,"
            "\"debugMessagesDiscarded\":0,\"debugErrors\":0,\"unclassifiedWarnings\":0,\"debugMessagesStored\":"
            <<debugInfo->GetNumStoredMessages()<<",\"exactScopedInheritedSamplerNotices\":"<<inheritedSamplerNotices
            <<",\"probeUniformMetadataHelperInvocations\":"<<(probeUniformBaseCaptures+probeUniformRangeCaptures+probeUniformTruncatedRejections)
            <<",\"probeUniformBufferBaseCaptures\":"<<probeUniformBaseCaptures
            <<",\"probeUniformBufferRangeCaptures\":"<<probeUniformRangeCaptures
            <<",\"probeUniformBufferTruncatedRejections\":"<<probeUniformTruncatedRejections
            <<",\"probeUniformBufferBaseZeroSizeCaptures\":"<<probeUniformBaseZeroSizeCaptures
            <<",\"formatObservations\":"<<sourceFormatObservations
            <<",\"unsizedRgbaCanonicalized\":"<<sourceUnsizedRgbaCanonicalized
            <<",\"rgba8Effective\":"<<sourceRgba8Effective
            <<",\"stockSquashedSkyProjections\":"<<(stockSquashedSkyProjectionsNative+stockSquashedSkyProjectionsGL)
            <<",\"stockSquashedSkyProjectionsNative\":"<<stockSquashedSkyProjectionsNative
            <<",\"stockSquashedSkyProjectionsGL\":"<<stockSquashedSkyProjectionsGL
            <<",\"stockSquashedSkyPass\":\"haze\""
            <<",\"rowOrientationLossChangedComponents\":"<<rowChanges<<",\"ambianceLossNativeChangedComponents\":"<<ambianceNative
            <<",\"ambianceLossGLChangedComponents\":"<<ambianceGL
            <<",\"modernGrayWitnesses\":["<<modernGray[0]<<','<<modernGray[1]<<"],\"classicColoredWitnesses\":["<<classicColored[0]<<','<<classicColored[1]
            <<"],\"highEnergyClampedComponents\":["<<highEnergyClamped[0]<<','<<highEnergyClamped[1]<<"],\"highEnergyHalfCodes\":[";
        for(unsigned api=0;api<2;++api){if(api)file<<',';file<<'[';bool comma=false;
            for(auto code:highEnergyHalfCodes[api]){if(comma)file<<',';file<<code;comma=true;}file<<']';}
        file<<"],\"originalShaders\":[";
        for(std::size_t n=0;n<originalShaders.size();++n){if(n)file<<',';file<<originalShaders[n];}
        file<<"],\"pairsData\":[";for(std::size_t n=0;n<entries.size();++n){if(n)file<<',';file<<entries[n];}
        file<<"],\"files\":[";for(std::size_t n=0;n<files.size();++n){if(n)file<<',';file<<std::quoted(files[n]);}
        file<<"]}\n";check(bool(file),"source proof report published after complete original pixel/dependency/control/debug checks");
    }
};
struct RunResult{std::vector<std::vector<std::uint8_t>> native,gl;};
static void terminalWitnesses(Evidence& evidence,const RunResult& result,Profile profile)
{
    for(unsigned api=0;api<2;++api){const auto& images=api?result.gl:result.native;
        check(images.size()==24,"complete original source terminal witness set");
        for(unsigned image=0;image<images.size();++image){
            // The first generation's direct phase samples the original cleared
            // bootstrap. No prior colored radiance can mask atmospheric color.
            if(profile!=Profile::HighEnergy && image>=6)continue;
            for(unsigned x:{64u,192u}){const auto at=(std::size_t(64)*side+x)*4;
                const float r=value(images[image],at),g=value(images[image],at+1),b=value(images[image],at+2);
                if(profile==Profile::HighEnergy){
                    for(unsigned c=0;c<3;++c){const auto channel=value(images[image],at+c);
                        // Adjacent half codes bracketing exact11.2. The first
                        // original GPU campaign stored0x4999 (round down), not
                        // the assumed nearest0x499a. Original raw pixels remain
                        // the oracle: both APIs must store the identical code.
                        check(channel==11.1953125f||channel==11.203125f,
                            "original finite high-energy source clamps11.2 before first half storage in legacy and PBR");
                        std::uint16_t word=0,originalWord=0;std::memcpy(&word,images[image].data()+(at+c)*2,2);
                        std::memcpy(&originalWord,result.gl[image].data()+(at+c)*2,2);
                        check(word==originalWord,"exact original half code at every high-energy terminal witness");
                        evidence.highEnergyHalfCodes[api].insert(word);++evidence.highEnergyClamped[api];}}
                else if(profile==Profile::ModernColored){check(r>0&&std::fabs(r-g)<rgbBound&&std::fabs(g-b)<rgbBound,
                    "original modern source converts colored atmospheric ambient to gray for legacy and PBR");++evidence.modernGray[api];}
                else{check(r>g+rgbBound&&g>b+rgbBound,
                    "original classic source retains colored atmospheric fallback for legacy and PBR");++evidence.classicColored[api];}
            }
        }
    }
}
static RunResult run(Evidence& evidence,ID3D12Device* device,ID3D12CommandQueue* queue,float ambiance,const std::string& name,
    Profile profile=Profile::ModernColored)
{
    ReflectionProbeUpdateConfig config;config.resolution=64;ReflectionProbeUpdateIdentity requested;requested.backend=101;requested.provider=102;requested.epoch=103;requested.defaultProbe=104;
    ReflectionProbeGpuProducer producer;check(SUCCEEDED(producer.create(device,queue,requested,config)),"actual source producer and private authoritative queue fence");pf::producerUntil(producer,[&]{return producer.retired();});check(SUCCEEDED(producer.poll()),"actual cleared native bootstrap completed");
    pf::GlOracle bootstrap;bootstrap.clearRadiance();std::unique_ptr<pf::GlOracle> previous;RunResult result;
    for(unsigned generation=1;generation<=2;++generation){check(SUCCEEDED(producer.begin(generation)),"begin actual two-phase source update");auto direct=std::make_unique<pf::GlOracle>(),bounce=std::make_unique<pf::GlOracle>();SourceOracle oracle(*direct);evidence.stock(oracle.stockFiles);
        const GLuint prior=previous?previous->radiance:bootstrap.radiance;std::array<std::array<std::shared_ptr<Draw>,6>,2> draws;std::array<std::array<std::vector<std::uint8_t>,6>,2> originals,depths;
        for(unsigned phase=0;phase<2;++phase){auto& filter=phase?*bounce:*direct;
            for(unsigned face=0;face<6;++face){auto observed=pf::producerObservation(config,generation,phase,face);const auto original=scene(producer.policy().identity(),generation,observed,phase?1.f:.5f,phase?1.f:0.f,ambiance,profile);
                originals[phase][face]=oracle.draw(original,prior,phase?direct->irradiance:(previous?previous->irradiance:0));depths[phase][face]=oracle.depth();
                // Original GL pixels stay in GL; copy its GPU image into its
                // own stock filter source, never into a native upload.
                direct->target(oracle.color,side);entry<PFNGLCOPYIMAGESUBDATAPROC>("glCopyImageSubData")(oracle.color,GL_TEXTURE_2D,0,0,0,0,filter.faces[face],GL_TEXTURE_2D,0,0,0,0,side,side,1);
                draws[phase][face]=std::make_shared<Draw>(device,producer.policy().identity(),generation,ambiance,profile);
                draws[phase][face]->originalGlSkyProgramMvp=oracle.lastSkyProgramMvp;
                check(SUCCEEDED(producer.recordFace(observed,draws[phase][face])),"actual source callback records all native source geometry on producer list");filter.sourceFace(face);filter.vertical(face);filter.mips(face);}
            if(!phase){filter.convolution(true);pf::producerUntil(producer,[&]{return producer.policy().canAcceptFace(pf::producerObservation(config,generation,1,0))==ReflectionProbeUpdateCheck::Ready;});}
            else filter.convolution(false);}
        pf::producerUntil(producer,[&]{return producer.published().valid()&&producer.published().witness->generation==generation;});
        for(unsigned phase=0;phase<2;++phase)for(unsigned face=0;face<6;++face){const auto label=name+"-generation"+std::to_string(generation)+"-phase"+std::to_string(phase)+"-face"+std::to_string(face);evidence.pair(label,*draws[phase][face],originals[phase][face],depths[phase][face]);result.native.push_back(draws[phase][face]->source.read(true));result.gl.push_back(originals[phase][face]);}
        previous=std::move(bounce);}
    return result;
}
static void cpu()
{
    ReflectionProbeUpdateConfig config;config.resolution=64;const ReflectionProbeUpdateIdentity id{1,2,3,4,5,6};
    for(unsigned phase=0;phase<2;++phase)for(unsigned face=0;face<6;++face){auto original=scene(id,1,pf::producerObservation(config,1,phase,face),phase?1.f:.5f,phase?1.f:0.f,.5f);check(validateReflectionProbeSourceScene(original,config)==ReflectionProbeSourceCheck::Ready,"six authored original source eyes and phase metadata validate without API construction");}
    DefaultProbeSourceDraw draw;check(draw.create(nullptr,{})==E_INVALIDARG&&!draw.ready()&&!draw.recorded(),"source adapter rejects null state before native API construction");
    for(auto profile:{Profile::ModernColored,Profile::ClassicColored,Profile::HighEnergy}){
        const auto original=scene(id,1,pf::producerObservation(config,1,0,0),.5f,0,.5f,profile);
        check(validateReflectionProbeSourceScene(original,config)==ReflectionProbeSourceCheck::Ready,
            "original colored modern/classic and finite high-energy source packets validate");
        check(original.pbrLighting.hasLegacyLightFunc(),
            "original authored analytic light function has owned point/clamp mip0 interpretation and revision");}
    // Analytic lower bounds at the two neutral material witnesses. Both eye
    // normals are+Z, NdotL=.6, and their view/half-vector Fresnel is<.5. Use
    // the most attenuated sun channel and a full UNORM8 step of input loss;
    // discard all nonnegative ambient/specular terms. These finite values
    // exceed65504 BEFORE any half target or terminal clamp is involved.
    const auto high=scene(id,1,pf::producerObservation(config,1,0,0),.5f,0,.5f,Profile::HighEnergy);
    const auto decode=[](double value){return value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4);};
    double minimumSun=std::numeric_limits<double>::infinity();
    for(unsigned c=0;c<3;++c){const double attenuation=(high.lighting.blueDensity[c]+.25*high.lighting.hazeDensity)*
        high.lighting.densityMultiplier*high.lighting.maxY/high.lighting.lightNorm[1];
        minimumSun=std::min(minimumSun,decode(high.lighting.sunlight[c]*std::exp(-attenuation))*high.lighting.skySunlightScale);}
    const double legacyLower=decode(239.0/255)*.6*minimumSun,
        pbrLower=decode(decode(240.0/255)-1.0/255)*.96*.5/3.141592653589793*.6*3*minimumSun;
    check(std::isfinite(legacyLower)&&std::isfinite(pbrLower)&&legacyLower>65504&&pbrLower>65504,
        "actual authored high-energy source is finite beyond half range before both original clamps");
    std::cout<<"PASS analytic finite pre-half source lower bounds legacy="<<legacyLower<<" PBR="<<pbrLower<<'\n';
    const auto established=terrainLightingDiagnosticShader(),source=terrainLightingSourceCubeShader();
    check(established.find("nativeSourceClampHDR")==std::string::npos&&
        established.find("if(sunlight.w<.5) legacyAmbient=dot")!=std::string::npos,
        "established main/binding lighting shader keeps its unchanged terminal equations");
    check(source.find("irradiance=dot(irradiance,float3(.2126,.7152,.0722)).xxx;")<
        source.find("return float4(nativeSourceClampHDR(nativePbrLight")&&
        source.find("return float4(nativeSourceClampHDR(color)")!=std::string::npos&&
        source.find("ambientOcclusion)*(sunlight.w>.5?1.1:1)),pbrConfig.z")!=std::string::npos&&
        source.find("isinf(value.x)?1:value.x")!=std::string::npos&&
        source.find("isnan(value.x)?0:value.x")!=std::string::npos,
        "source-only original modern grayscale and both original pre-half HDR terminals");
    TerrainLightingDiagnosticFrame lighting;TerrainDeferredSceneFrame empty;std::string diagnostic;
    check(lighting.record(nullptr,nullptr,empty,TerrainLightingParameters{},&diagnostic,
        nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,false,nullptr,nullptr,nullptr,nullptr,nullptr,
        {},nullptr,nullptr,false,false,nullptr,true)==E_INVALIDARG&&diagnostic=="terrain-source-cube-native-probe-required",
        "source-only terminal requires typed native cube inputs before API construction");
    check(side==256&&rgbBound==.002f&&depthBound==.00002f,"fixed original world HDR/depth bounds precede hardware execution");std::cout<<"PASS native source-scene CPU checks="<<checks<<" devices=0 GLContexts=0\n";
}
}

int main(int argc,char** argv)
{
    namespace t=probe_source_test;t::cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;
    if(argc==2&&!std::strcmp(argv[1],"--link-profile-only")){Context context;t::linkProfileOnly();return 0;}
    ::require(argc==3&&!std::strcmp(argv[1],"--output"),"usage --cpu-only | --link-profile-only | --output <new-directory>");
    using Microsoft::WRL::ComPtr;ComPtr<ID3D12Debug> debug;::require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"source-scene native debug layer");debug->EnableDebugLayer();
    ComPtr<IDXGIFactory6> factory;ComPtr<IDXGIAdapter1> adapter;ComPtr<ID3D12Device> device;::require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"source-scene DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n){DXGI_ADAPTER_DESC1 desc{};::require(SUCCEEDED(adapter->GetDesc1(&desc)),"source-scene adapter identity");if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))break;adapter.Reset();}
    ::require(device!=nullptr,"source-scene proof refuses software/WARP");ComPtr<ID3D12InfoQueue> info;::require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(1000000)),"complete source-scene D3D debug queue");t::debugInfo=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{};ComPtr<ID3D12CommandQueue> queue;::require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"source-scene actual direct queue");Context context;
    t::Evidence evidence(std::filesystem::absolute(std::filesystem::u8path(argv[2])));
    const auto baseline=t::run(evidence,device.Get(),queue.Get(),.5f,"baseline"),
        loss=t::run(evidence,device.Get(),queue.Get(),0,"control-ambiance-loss"),
        classic=t::run(evidence,device.Get(),queue.Get(),.5f,"classic-colored",t::Profile::ClassicColored),
        high=t::run(evidence,device.Get(),queue.Get(),.5f,"high-energy",t::Profile::HighEnergy);
    t::terminalWitnesses(evidence,baseline,t::Profile::ModernColored);
    t::terminalWitnesses(evidence,classic,t::Profile::ClassicColored);
    t::terminalWitnesses(evidence,high,t::Profile::HighEnergy);
    for(std::size_t image=0;image<baseline.native.size();++image)for(std::size_t c=0;c<std::size_t(t::side)*t::side*4;++c)if(c%4!=3){evidence.ambianceNative+=std::fabs(t::value(baseline.native[image],c)-t::value(loss.native[image],c))>=t::rgbBound;evidence.ambianceGL+=std::fabs(t::value(baseline.gl[image],c)-t::value(loss.gl[image],c))>=t::rgbBound;}
    t::debugCheck();
    evidence.report(reinterpret_cast<const char*>(glGetString(GL_RENDERER)));std::cout<<"PASS native source-scene original RGB/depth pixels, actual direct/bounce callbacks, row flip and ambiance controls\n";return 0;
}
