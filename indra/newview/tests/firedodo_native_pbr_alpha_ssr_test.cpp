// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual unchanged pbralphaV/F are linked with the unchanged stock SSR/probe
// providers. Private function-name observation leaves their equations intact.
// Frozen alpha equations independently retain the original .004 RGB/A bound.
#pragma push_macro("main")
#undef main
#define main alphaSsrUnusedOpaqueMain
#include "firedodo_native_ssr_test.cpp"
#undef main
#pragma pop_macro("main")
#include <functional>

namespace alpha_ssr_test {
namespace old=pbr_spatial_test;
namespace scalar=old::scalar;
namespace gl=spatial_alpha_test::gl_oracle;
using PFixture=scalar::PFixture;
using Image=frozen_pbr::Image;
using Data=old::Data;
using History=ssr_test::History;
constexpr unsigned side=::extent;
static ID3D12InfoQueue* info=nullptr;
static unsigned cpuChecks=0,terminalPairs=0,images=0,activePixels=0;
static std::vector<std::pair<UINT64,UINT64>> clears,samplers;
static void checkCpu(bool value,const char* message) { ++cpuChecks; require(value,message); }
static PFixture fixture(bool rigged=false,unsigned phase=0) {
    PFixture result;
    // The old alpha fixture has GL clip z=0. These new fixtures deliberately
    // use GL clip z=.5 / native D32=.75, preserving defined alpha SSR tc.
    result.pose.modelViewProjection[10]=-.25f;
    result.pose.modelViewProjection[11]=.875f;
    for(auto& vertex:result.vertices) vertex.normal={{0,1,0}};
    result.material.roughnessFactor=1;
    result.material.metallicFactor=.8f;
    result.textures[0]=frozen_pbr::texture(90101,{{.8f,.2f,.4f,.2f},{.2f,.7f,.5f,.7f},{.3f,.4f,.9f,.4f},{.9f,.2f,.6f,.9f}},2,2);
    result.textures[1]=frozen_pbr::texture(90102,{{.5f,.5f,1,1},{.57f,.46f,.99f,1},{.47f,.55f,.98f,1},{.55f,.53f,.99f,1}},2,2);
    result.textures[2]=frozen_pbr::texture(90103,{{.7f,.12f,.4f,1},{.5f,.2f,.6f,1},{.8f,.35f,.3f,1},{.6f,.5f,.8f,1}},2,2);
    result.animation[3]=phase?.5f:0;
    result.animation[7]=phase?.5f:0;
    if(rigged) {
        result.skinned=true;
        // Actual two-joint fractional weighting, with cancelling translations.
        result.pose.skin.joints={{{1,0,0,-.75f,0,1,0,-.375f,0,0,1,0}},{{1,0,0,.25f,0,1,0,.125f,0,0,1,0}}};
        result.pose.modelViewProjection[10]=-.25f;
        result.pose.modelViewProjection[11]=.5f;
    }
    return result;
}
static TerrainPbrLightingSnapshot lightingPacket() {
    auto result=scalar::pLighting();
    // Independent inverse of GL z=-.5*eye.z, native d=.5*zGL+.5.
    result.inverseProjection[10]=-4;
    result.inverseProjection[14]=2;
    return result;
}
static SsrParameters parameters(const TerrainPbrLightingSnapshot& pbr) {
    SsrParameters result; result.frame=801; result.extent={side,side};
    result.projection[10]=-.5f;
    result.inverseProjection=pbr.inverseProjection;
    result.iterationCount=64; result.rayStep=.05f; result.distanceBias=.03f;
    result.glossySampleCount=4; result.adaptiveStepMultiplier=1.6f;
    return result;
}
static void cpu() {
    const auto pbr=lightingPacket(); const auto p=parameters(pbr);
    checkCpu(pbr.validFor(801)&&p.valid(),"forward alpha owns a finite consistent current projection/history inverse");
    for(bool rigged:{false,true}) for(unsigned phase=0;phase<2;++phase) {
        const auto input=fixture(rigged,phase); const auto mesh=scalar::pSnapshot({input}); const auto camera=scalar::pView({input});
        checkCpu(mesh.ready()&&camera.valid(1)&&mesh.draws()[0].skinned==rigged,"new actual animated static/two-joint PBR alpha producer packets own all UV/material roles");
        const auto g=old::geometry(input,8,8); const auto s=old::surface(input,g);
        checkCpu(std::isfinite(g.eye[2])&&std::fabs(g.eye[2]+1)<.000001&&s.roughness>0&&s.roughness<.55,
            "defined nonzero GL clip-z receiver and sampled glossy roughness remain independent of frozen fixtures");
    }
    const char* source=nativePbrAlphaSsrShader();
    for(unsigned stage=0;stage<2;++stage) {
        Com<ID3DBlob> output,error; const auto hr=D3DCompile(source,std::strlen(source),"native-pbr-alpha-ssr-test",nullptr,nullptr,
            stage==0?"vs":"ps",stage==0?"vs_5_1":"ps_5_1",D3DCOMPILE_ENABLE_STRICTNESS,0,&output,&error);
        if(FAILED(hr)&&error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        checkCpu(SUCCEEDED(hr)&&output&&output->GetBufferSize()>0,"complete actual optional forward alpha SSR shader compiles before GPU creation");
    }
    std::cout<<"[PASS] Native forward PBR SSR CPU checks="<<cpuChecks<<std::endl;
}
static std::string sourceFile(const char* name) {
    std::ifstream file(std::string("indra/newview/app_settings/shaders/")+name);
    require(file.good(),"read exact complete unchanged stock alpha dependency");
    return std::string((std::istreambuf_iterator<char>(file)),{});
}
struct Stock:old::Stock {
    PFNGLUNIFORMMATRIX4FVPROC matrix=gl::entry<PFNGLUNIFORMMATRIX4FVPROC>("glUniformMatrix4fv");
    PFNGLUNIFORMMATRIX3X4FVPROC palette=gl::entry<PFNGLUNIFORMMATRIX3X4FVPROC>("glUniformMatrix3x4fv");
    PFNGLUNIFORM2FVPROC vec2=gl::entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
    PFNGLUNIFORM3FVPROC vec3=gl::entry<PFNGLUNIFORM3FVPROC>("glUniform3fv");
    PFNGLUNIFORM4FVPROC vec4=gl::entry<PFNGLUNIFORM4FVPROC>("glUniform4fv");
    PFNGLGETUNIFORMFVPROC uniform=gl::entry<PFNGLGETUNIFORMFVPROC>("glGetUniformfv");
    PFNGLGETATTRIBLOCATIONPROC attribute=gl::entry<PFNGLGETATTRIBLOCATIONPROC>("glGetAttribLocation");
    PFNGLVERTEXATTRIBPOINTERPROC pointer=gl::entry<PFNGLVERTEXATTRIBPOINTERPROC>("glVertexAttribPointer");
    PFNGLENABLEVERTEXATTRIBARRAYPROC enable=gl::entry<PFNGLENABLEVERTEXATTRIBARRAYPROC>("glEnableVertexAttribArray");
    PFNGLDISABLEVERTEXATTRIBARRAYPROC disable=gl::entry<PFNGLDISABLEVERTEXATTRIBARRAYPROC>("glDisableVertexAttribArray");
    PFNGLBINDFRAGDATALOCATIONPROC outputLocation=gl::entry<PFNGLBINDFRAGDATALOCATIONPROC>("glBindFragDataLocation");
    std::array<GLuint,3> programs{};
    std::array<GLuint,4> outputs{};
    std::array<std::array<float,3>,128> poisson{};
    static std::string prefix() {
        return "#version 420 core\n#define SSR 1\n#define REF_SAMPLE_COUNT 32\n#define REFMAP_LEVEL 3\n#define MAX_JOINTS_PER_MESH_OBJECT 2\n"
            "#define GBUFFER_FLAG_SKIP_ATMOS 0.0\n#define GBUFFER_FLAG_HAS_ATMOS 0.34\n#define GBUFFER_FLAG_HAS_PBR 0.67\n#define GBUFFER_FLAG_HAS_HDRI 1.0\n"
            "#define GET_GBUFFER_FLAG(data,flag) (abs(data-flag)<0.1)\n"
            "struct GBufferInfo{vec4 albedo;vec4 specular;vec3 normal;vec4 emissive;float gbufferFlag;float envIntensity;};\n";
    }
    void attach(GLuint to,GLenum type,const std::string& source) {
        const auto shader=api.glCreateShader(type); const char* bytes=source.c_str(); api.glShaderSource(shader,1,&bytes,nullptr);
        api.glCompileShader(shader); GLint compiled=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&compiled);
        if(!compiled) { char log[16384]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
        require(compiled!=0,"compile actual unchanged alphaV/F and complete stock SSR/probe/deferred/atmosphere dependencies");
        api.glAttachShader(to,shader); api.glDeleteShader(shader);
    }
    Stock() {
        api.glDeleteProgram(program); program=0;
        for(unsigned kind=0;kind<3;++kind) {
            const auto current=api.glCreateProgram(); programs[kind]=current;
            const std::string skin=kind==1?"#define HAS_SKIN 1\n":"";
            const std::string mask=kind==2?"#define HAS_ALPHA_MASK 1\n":"";
            attach(current,GL_VERTEX_SHADER,prefix()+skin+sourceFile("class1/deferred/textureUtilV.glsl"));
            if(kind==1) attach(current,GL_VERTEX_SHADER,prefix()+skin+sourceFile("class1/avatar/objectSkinV.glsl"));
            attach(current,GL_VERTEX_SHADER,prefix()+skin+sourceFile("class1/deferred/pbralphaV.glsl"));
            for(const char* name:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
                "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
                "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
                "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"})
                attach(current,GL_FRAGMENT_SHADER,prefix()+"#define FRAGMENT_SHADER 1\n"+sourceFile(name));
            // Only rename the original entry and reflection function reference.
            // The complete original alpha fragment executes, and its actual
            // varying coordinates/material normal are observed at the call.
            const auto fragment=prefix()+mask+"#define FRAGMENT_SHADER 1\n#define main alphaSourceMain\n#define sampleReflectionProbes observeAlphaReflection\n"+
                sourceFile("class2/deferred/pbralphaF.glsl")+R"(
#undef main
#undef sampleReflectionProbes
uniform int observerMode;
uniform vec2 screen_res;
void sampleReflectionProbes(inout vec3,inout vec3,vec2,vec3,vec3,float,bool,vec3);
vec3 observedIrr,observedRad;vec2 observedTc;float observedTransparent;
void observeAlphaReflection(inout vec3 irr,inout vec3 rad,vec2 tc,vec3 pos,vec3 n,float gloss,bool transparent,vec3 ambient){
observedTc=tc;observedTransparent=transparent?1:0;
if(observerMode==1)tc=gl_FragCoord.xy/screen_res;
sampleReflectionProbes(irr,rad,tc,pos,n,gloss,observerMode==2?false:transparent,ambient);
observedIrr=irr;observedRad=rad;}
out vec4 oracleIrradiance;out vec4 oracleRadiance;out vec4 oracleCoordinate;
void main(){alphaSourceMain();oracleIrradiance=vec4(observedIrr,1);oracleRadiance=vec4(observedRad,1);oracleCoordinate=vec4(observedTc,observedTransparent,1);}
)";
            attach(current,GL_FRAGMENT_SHADER,fragment);
            for(unsigned i=0;i<4;++i) outputLocation(current,i,std::array<const char*,4>{{"frag_color","oracleIrradiance","oracleRadiance","oracleCoordinate"}}[i]);
            api.glLinkProgram(current); GLint linked=0; api.glGetProgramiv(current,GL_LINK_STATUS,&linked);
            if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); std::cerr<<log; }
            require(linked!=0,"link complete actual static/weighted/masked alpha source with transparent SSR observer");
            const auto block=api.glGetUniformBlockIndex(current,"ReflectionProbes"); GLint size=0;
            require(block!=GL_INVALID_INDEX,"stock alpha retains reflection provider UBO"); api.glGetActiveUniformBlockiv(current,block,GL_UNIFORM_BLOCK_DATA_SIZE,&size);
            require(size==blockSize,"actual alpha stock provider shares exact previously queried UBO layout"); api.glUniformBlockBinding(current,block,0);
            for(unsigned i=0;i<128;++i) {
                const auto name=std::string("POISSON3D_SAMPLES[")+std::to_string(i)+"]"; const auto location=api.glGetUniformLocation(current,name.c_str());
                require(location>=0,"actual alpha stock retains source Poisson array"); std::array<float,3> value{}; uniform(current,location,value.data());
                if(kind==0) poisson[i]=value; else require(value==poisson[i],"static/rigged/masked alpha share byte-exact actual source Poisson defaults");
            }
        }
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(4,outputs.data());
        for(unsigned i=0;i<4;++i) { glBindTexture(GL_TEXTURE_2D,outputs[i]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+i,GL_TEXTURE_2D,outputs[i],0); }
        const GLenum buffers[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3}; drawBuffers(4,buffers);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"actual alpha terminal/provider/tc four-target observer");
    }
    struct Result { old::Stock::Result probes; Image terminal; std::vector<float> coordinates; };
    void f(const char* name,float value) { uniformFloat(api.glGetUniformLocation(program,name),value); }
    void v3(const char* name,const std::array<float,3>& value) { vec3(api.glGetUniformLocation(program,name),1,value.data()); }
    void v4(const char* name,const std::array<float,4>& value) { vec4(api.glGetUniformLocation(program,name),1,value.data()); }
    void bindCubeBank(const Data& data,std::array<GLuint,2>& arrays) {
        const auto packet=data.capture(); std::vector<unsigned char> bytes(static_cast<std::size_t>(blockSize),0);
        const auto put=[&](GLint at,const void* source,std::size_t size) {
            require(at>=0&&static_cast<std::size_t>(at)+size<=bytes.size(),"actual alpha original reflection UBO write bounds"); std::memcpy(bytes.data()+at,source,size);
        };
        for(std::size_t i=0;i<data.volume.influences.size();++i) {
            const auto& p=data.volume.influences[i]; const auto n=static_cast<GLint>(i);
            put(offsets[0]+n*64,p.box.data(),sizeof(p.box)); put(offsets[1]+n*16,p.sphere.data(),sizeof(p.sphere));
            put(offsets[2]+n*16,p.parameters.data(),sizeof(p.parameters)); put(offsets[3]+n*16,p.index.data(),sizeof(p.index));
            if(p.index[1]>=0&&!p.neighbors.empty()) put(offsets[4]+p.index[1]*16,p.neighbors.data(),p.neighbors.size()*sizeof(std::int32_t));
        }
        for(unsigned i=0;i<256;++i) put(offsets[5]+static_cast<GLint>(i)*4,&data.volume.buckets[i],4);
        const GLint count=static_cast<GLint>(data.volume.influences.size()); put(offsets[6],&count,4);
        api.glBindBuffer(GL_UNIFORM_BUFFER,ubo); api.glBufferData(GL_UNIFORM_BUFFER,blockSize,bytes.data(),GL_STATIC_DRAW); api.glBindBufferBase(GL_UNIFORM_BUFFER,0,ubo);
        glGenTextures(2,arrays.data()); api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[0]);
        for(unsigned level=0;level<5;++level) {
            const auto& mip=packet.defaultRadiance().mips()[level]; const auto valuesPerCube=static_cast<std::size_t>(mip.width)*mip.height*24;
            std::vector<float> values(258u*valuesPerCube,0); std::copy(mip.rgba.begin(),mip.rgba.end(),values.begin());
            for(const auto& local:packet.localRadiance().cubes()) std::copy(local.mips[level].rgba.begin(),local.mips[level].rgba.end(),values.begin()+local.cubeIndex*valuesPerCube);
            api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,static_cast<GLint>(level),GL_RGBA32F,mip.width,mip.height,258*6,0,GL_RGBA,GL_FLOAT,values.data());
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum wrap:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,wrap,GL_CLAMP_TO_EDGE);
        api.glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[1]); const auto& ambient=packet.ambient().irradiance(); const auto width=ambient.cubes()[0].mips[0].width;
        const auto valuesPerCube=static_cast<std::size_t>(width)*width*24; std::vector<float> irradiance(256u*valuesPerCube,0);
        for(const auto& local:ambient.cubes()) std::copy(local.mips[0].rgba.begin(),local.mips[0].rgba.end(),irradiance.begin()+local.cubeIndex*valuesPerCube);
        api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,0,GL_RGBA32F,width,width,256*6,0,GL_RGBA,GL_FLOAT,irradiance.data());
        glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        for(GLenum wrap:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,wrap,GL_CLAMP_TO_EDGE);
        api.glUniform1i(api.glGetUniformLocation(program,"reflectionProbes"),3); api.glUniform1i(api.glGetUniformLocation(program,"irradianceProbes"),4);
        f("max_probe_lod",data.maxLod); api.glUniformMatrix3fv(api.glGetUniformLocation(program,"env_mat"),1,GL_TRUE,data.volume.environment.data());
    }
    Result draw(const Data& data,const PFixture& input,const TerrainLightingParameters& lighting,const TerrainPbrLightingSnapshot& pbr,
        const History& source,const SsrParameters& p,const AlphaBlendAtmosphereParameters* fog=nullptr,unsigned mode=0,bool disableSsr=false) {
        program=programs[input.skinned?1:(input.material.alphaMask?2:0)]; api.glUseProgram(program);
        api.glUniform1i(api.glGetUniformLocation(program,"observerMode"),static_cast<GLint>(mode));
        api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),disableSsr?1:0);
        api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),lighting.classicMode>=.5f?1:0);
        api.glUniform1i(api.glGetUniformLocation(program,"sun_up_factor"),1);
        v3("sun_dir",lighting.lightDirection); v3("moon_dir",lighting.lightDirection); v3("lightnorm",lighting.lightNorm);
        v3("sunlight_color",lighting.sunlight); v3("moonlight_color",lighting.sunlight); v3("ambient_color",lighting.ambient); v3("blue_density",lighting.blueDensity);
        f("haze_density",lighting.hazeDensity); f("cloud_shadow",lighting.cloudShadow); f("density_multiplier",lighting.densityMultiplier); f("max_y",lighting.maxY);
        f("sky_sunlight_scale",lighting.skySunlightScale); f("sky_ambient_scale",lighting.skyAmbientScale);
        const AlphaBlendAtmosphereParameters atmospheric=fog?*fog:AlphaBlendAtmosphereParameters{};
        v3("blue_horizon",atmospheric.blueHorizon); v3("glow",atmospheric.glow); f("haze_horizon",atmospheric.hazeHorizon);
        f("distance_multiplier",atmospheric.distanceMultiplier); f("sun_moon_glow_factor",atmospheric.sunMoonGlowFactor); f("sky_hdr_scale",atmospheric.skyHdrScale);
        v4("waterPlane",input.state.waterPlane); v4("waterFogColor",atmospheric.waterFogColor);
        f("waterSign",input.state.waterSign); f("waterFogDensity",atmospheric.waterFogDensity); f("waterFogKS",atmospheric.waterFogKS);
        f("mirror_flag",0); f("metallicFactor",input.material.metallicFactor); f("roughnessFactor",input.material.roughnessFactor); v3("emissiveColor",input.material.emissiveColor); f("minimum_alpha",input.material.minimumAlpha);
        const auto lights=input.hasLights?input.lights:PbrAlphaLights{};
        vec4(api.glGetUniformLocation(program,"light_position"),8,lights.position[0].data()); vec4(api.glGetUniformLocation(program,"light_attenuation"),8,lights.attenuation[0].data());
        std::array<float,24> directions{},diffuse{}; for(unsigned i=0;i<8;++i) for(unsigned c=0;c<3;++c) { directions[i*3+c]=lights.direction[i][c]; diffuse[i*3+c]=lights.diffuse[i][c]; }
        vec3(api.glGetUniformLocation(program,"light_direction"),8,directions.data()); vec3(api.glGetUniformLocation(program,"light_diffuse"),8,diffuse.data());
        vec2(api.glGetUniformLocation(program,"light_deferred_attenuation"),8,lights.deferredAttenuation[0].data());
        for(const auto& setting:std::array<std::pair<const char*,float>,6>{{{"iterationCount",p.iterationCount},{"rayStep",p.rayStep},{"distanceBias",p.distanceBias},
            {"depthRejectBias",p.depthRejectBias},{"glossySampleCount",p.glossySampleCount},{"adaptiveStepMultiplier",p.adaptiveStepMultiplier}}}) f(setting.first,setting.second);
        const std::array<float,2> resolution{{float(side),float(side)}}; vec2(api.glGetUniformLocation(program,"screen_res"),1,resolution.data());
        matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,p.projection.data()); matrix(api.glGetUniformLocation(program,"inv_modelview_delta"),1,GL_FALSE,p.inverseModelViewDelta.data());
        auto inverse=p.inverseProjection; for(unsigned c=0;c<4;++c) { inverse[8+c]=p.inverseProjection[8+c]*.5f; inverse[12+c]=p.inverseProjection[8+c]*.5f+p.inverseProjection[12+c]; }
        matrix(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverse.data());
        auto mvp=input.pose.modelViewProjection; for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data());
        std::array<float,9> normalMatrix{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normalMatrix[r*3+c]=input.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normalMatrix.data());
        matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        for(unsigned role=0;role<4;++role) vec4(api.glGetUniformLocation(program,std::array<const char*,4>{{"texture_base_color_transform","texture_normal_transform","texture_metallic_roughness_transform","texture_emissive_transform"}}[role]),2,input.material.textureTransforms[role].data());
        if(input.skinned) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(input.pose.skin.joints.size()),GL_FALSE,input.pose.skin.joints[0].data());
        std::array<GLuint,2> cubes{}; bindCubeBank(data,cubes);
        std::array<GLuint,7> textures{}; glGenTextures(static_cast<GLsizei>(textures.size()),textures.data());
        const auto wrap=[](SsrTextureWrap v) { return v==SsrTextureWrap::Repeat?GL_REPEAT:(v==SsrTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        for(unsigned role=0;role<5;++role) {
            api.glActiveTexture(GL_TEXTURE7+role); glBindTexture(GL_TEXTURE_2D,textures[role]); const auto& image=role<4?input.textures[role]:pbr.brdf;
            const auto& mip=image.mips[0]; require(image.format==SkyTextureFormat::LinearRGBA32F,"actual alpha GL fixture retains original raw encoded float material texels");
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,role==4?GL_CLAMP_TO_EDGE:GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,role==4?GL_CLAMP_TO_EDGE:GL_REPEAT);
            api.glUniform1i(api.glGetUniformLocation(program,std::array<const char*,5>{{"diffuseMap","bumpMap","specularMap","emissiveMap","brdfLut"}}[role]),7+role);
        }
        std::vector<float> color(side*side*4),depth(side*side);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto from=y*side+x,to=(side-1-y)*side+x;
            for(unsigned c=0;c<4;++c) color[to*4+c]=source.color[from][c]/(c<3?source.owner->preExposure():1.f); depth[to]=source.depth[from]; }
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE5+role); glBindTexture(GL_TEXTURE_2D,textures[5+role]);
            glTexImage2D(GL_TEXTURE_2D,0,role==0?GL_RGBA16F:GL_R32F,side,side,0,role==0?GL_RGBA:GL_RED,GL_FLOAT,role==0?color.data():depth.data());
            const bool linear=role==0?p.colorLinear:p.depthLinear; glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(role==0?p.colorWrapU:p.depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(role==0?p.colorWrapV:p.depthWrapV)); }
        api.glUniform1i(api.glGetUniformLocation(program,"sceneMap"),5); api.glUniform1i(api.glGetUniformLocation(program,"sceneDepth"),6);
        // Six actual source vertices are expanded only to avoid an extra index
        // buffer in the independent GL observer. Attributes retain original UV,
        // color, geometry, tangent and fractional skin weights.
        struct Vertex { std::array<float,3> position,normal; std::array<float,4> tangent,color,weights; std::array<float,2> uv; };
        std::array<Vertex,6> vertices{}; for(unsigned i=0;i<6;++i) { const auto& from=input.vertices[input.indices[i]]; auto& to=vertices[i];
            to.position=from.position; to.normal=from.normal; to.tangent=from.tangent; to.weights=from.weights; to.uv=from.uv;
            for(unsigned c=0;c<4;++c) to.color[c]=from.color[c]/255.f; }
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled;
        const auto bind=[&](const char* name,unsigned count,std::size_t offset) { const auto index=attribute(program,name); if(index<0) return;
            enable(static_cast<GLuint>(index)); pointer(static_cast<GLuint>(index),count,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(static_cast<GLuint>(index)); };
        bind("position",3,offsetof(Vertex,position)); bind("normal",3,offsetof(Vertex,normal)); bind("tangent",4,offsetof(Vertex,tangent));
        bind("diffuse_color",4,offsetof(Vertex,color)); bind("weight4",4,offsetof(Vertex,weights)); bind("texcoord0",2,offsetof(Vertex,uv));
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glViewport(0,0,side,side); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES,0,6);
        Result result; result.probes.irradiance.resize(side*side*4); result.probes.radiance.resize(side*side*4); result.coordinates.resize(side*side*4);
        for(unsigned role=0;role<4;++role) { std::vector<float> bottom(side*side*4); glReadBuffer(GL_COLOR_ATTACHMENT0+role); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) { const auto value=bottom[((side-1-y)*side+x)*4+c]; const auto at=(y*side+x)*4+c;
                if(role==0) result.terminal.pixels[y*side+x][c]=value; else if(role==1) result.probes.irradiance[at]=value; else if(role==2) result.probes.radiance[at]=value; else result.coordinates[at]=value; } }
        for(auto index:enabled) disable(index); api.glDeleteBuffers(1,&buffer); glDeleteTextures(static_cast<GLsizei>(textures.size()),textures.data()); glDeleteTextures(2,cubes.data());
        glReadBuffer(GL_COLOR_ATTACHMENT0); require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual unchanged stock alpha vertex/fragment SSR execution has no GL errors");
        return result;
    }
    ~Stock() { program=0; for(auto p:programs) api.glDeleteProgram(p); glDeleteTextures(4,outputs.data()); }
};
static Image retiredReadback(ID3D12Device* device,ID3D12CommandQueue* queue,frozen_pbr::Target& target,
    CloudCommandContext& commands,const std::function<void()>& destroyCaller={}) {
    target.forReadback(commands.list()); CloudReadback color,depth;
    require(SUCCEEDED(color.create(device,target.color.Get(),side,side))&&SUCCEEDED(color.record(commands.list(),target.color.Get()))&&
        SUCCEEDED(depth.create(device,target.depth.Get(),side,side))&&SUCCEEDED(depth.record(commands.list(),target.depth.Get())),"actual forward alpha HDR/D32 readback");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&
        SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"second fence holds actual forward SSR consumer generation");
    if(destroyCaller) destroyCaller();
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"forward SSR history/constants/material/probe owners survive caller destruction through second fence");
    Image result;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) require(SUCCEEDED(color.copyRgbaPixel(x,y,result.pixels[y*side+x]))&&
        SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*side+x])),"actual forward SSR RGBA and depth decode after fence");
    ++images; return result;
}
static Image draw(ID3D12Device* device,ID3D12CommandQueue* queue,PFixture input,const TerrainLightingParameters& lighting,
    TerrainPbrLightingSnapshot pbr,const PbrProbeSnapshot* spatial,SsrInput ssr,bool enabled=true,
    const AlphaBlendAtmosphereParameters* fog=nullptr,V4 background={{0,0,0,0}},bool occluder=false,
    const DirectionalShadowRenderer* shadows=nullptr,History* retireOwner=nullptr) {
    auto mesh=scalar::pSnapshot({input}); auto camera=scalar::pView({input}); auto packet=spatial?*spatial:PbrProbeSnapshot{};
    auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{}; PbrAlphaSceneRecorder recorder; std::string diagnostic;
    const auto begin=info->GetNumStoredMessages(); const auto hr=recorder.create(device,mesh,camera,lighting,&diagnostic,fog?&atmosphere:nullptr,&pbr,
        nullptr,shadows,spatial?&packet:nullptr,enabled?&ssr:nullptr); samplers.emplace_back(begin,info->GetNumStoredMessages());
    if(FAILED(hr)) std::cerr<<"Forward PBR SSR create0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&!recorder.recorded()&&recorder.ssrEnabled()==enabled&&
        recorder.ssrHistoryFrame()==(enabled?ssr.history->frame():0)&&recorder.ssrDrawCount()==(enabled?1u:0u)&&
        recorder.riggedSsrDrawCount()==(enabled&&input.skinned?1u:0u),"success-only forward SSR telemetry represents actual static/weighted source draws");
    require(recorder.spatialReflectionDrawCount()==(spatial?1u:0u)&&recorder.directionalShadowsEnabled()==(shadows!=nullptr),"SSR keeps independent spatial/shadow consumer policy");
    mesh={}; camera={}; pbr={}; packet.clear(); atmosphere={}; input={};
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"forward PBR SSR caller list");
    const auto beforeClear=info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder); clears.emplace_back(beforeClear,info->GetNumStoredMessages());
    require(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&!recorder.recorded(),"invalid range does not consume forward SSR upload generation");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&recorder.recorded(),"actual alpha material/skin/animatedUV SSR native replay");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"immutable forward SSR refuses duplicate recorded draw");
    std::weak_ptr<const SsrSceneHistory> weak=ssr.history;
    return retiredReadback(device,queue,target,commands,[&] { if(retireOwner) retireOwner->owner.reset(); ssr={};
        if(enabled) require(!weak.expired(),"forward recorder retains last native history owner while second fence is pending"); });
}
static float fixtureDepth(const PFixture& input) {
    const auto g=old::geometry(input,8,8);
    const auto z=input.skinned?g.eye[2]:double(input.vertices[0].position[2]);
    const auto& m=input.pose.modelViewProjection;
    return static_cast<float>((m[10]*z+m[11])/(m[14]*z+m[15]));
}
static void compare(const Image& actual,const PFixture& input,const TerrainLightingParameters& lighting,const Stock::Result& stock,
    const char* label,const AlphaBlendAtmosphereParameters* fog=nullptr,V4 background={{0,0,0,0}},bool occluder=false,bool front=true) {
    unsigned covered=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto at=y*side+x; auto expected=old::expected(input,lighting,stock.probes,x,y,fog,front);
        // The original full alpha fragment has no viewer preExposure multiply.
        // Its unblended RGBA independently agrees with the frozen original
        // terminal oracle before both feed the captured native blend state.
        auto terminal=stock.terminal.pixels[at]; for(unsigned c=0;c<3;++c) terminal[c]*=lighting.preExposure;
        const auto uv=scalar::transformed({{input.vertices[0].uv[0],input.vertices[0].uv[1]}},input.material.textureTransforms[0],input.animation);
        const auto base=scalar::tap(input.textures[0],uv); const bool discard=input.material.alphaMask&&base[3]<input.material.minimumAlpha;
        if(discard) expected=background;
        else {
            for(unsigned c=0;c<4;++c) { if(!std::isfinite(terminal[c])||std::fabs(terminal[c]-expected[c])>=.004f)
                    std::cerr<<"Stock full alpha/frozen "<<label<<" pixel="<<at<<" c="<<c<<" GL="<<terminal[c]<<" frozen="<<expected[c]<<std::endl;
                frozen_pbr::close(terminal[c],expected[c],"actual unchanged alphaV/F agrees with untouched independent terminal oracle",.004f); }
            ++covered;
            // GL vertex entry's clip varying is proved, not substituted with
            // the opaque pass's SV_Position/viewport coordinates.
            const auto depth=fixtureDepth(input); const float ndcX=2*(x+.5f)/side-1,ndcY=1-2*(y+.5f)/side;
            const float glClipZ=2*depth-1;
            frozen_pbr::close(stock.coordinates[at*4],ndcX/glClipZ*.5f+.5f,"actual alphaV/F clip.x/GLclip.z SSR coordinate",.000003f);
            frozen_pbr::close(stock.coordinates[at*4+1],ndcY/glClipZ*.5f+.5f,"actual alphaV/F clip.y/GLclip.z SSR coordinate",.000003f);
            require(stock.coordinates[at*4+2]==1,"actual alpha source calls unchanged reflection provider with transparent=true");
            if(input.state.blendEnabled) expected=particle_alpha_test::blend(expected,background,input.state);
        }
        if(occluder&&x<side/2) expected=background;
        scalar::checkPixel(actual,expected,label,x,y,.004f);
        frozen_pbr::close(actual.depth[at],occluder&&x<side/2?.2f:(!discard&&input.state.depthWrite?fixtureDepth(input):1.f),"forward SSR preserves original blend depth write/occlusion",.000001f);
    }
    require(covered==side*side||input.material.alphaMask,"actual nonmasked source fixture covers every expected pixel"); ++terminalPairs;
}
static TerrainPbrLightingSnapshot defaultPacket(const Data& data) {
    auto result=lightingPacket(); const auto packet=data.capture(); result.radiance=packet.defaultRadiance();
    const auto& ambient=packet.ambient().irradiance(); require(ambient.cubes().size()==1&&ambient.cubes()[0].cubeIndex==0&&
        result.irradiance.capture(801,1,ambient.resource(),ambient.arrayCubes(),ambient.cubes()[0].mips)==WaterProbeCheck::Ready,"default-only alpha SSR owns exact actual cube0 irradiance");
    result.environmentTransform=data.volume.environment; result.maxProbeLod=data.maxLod; result.radianceScale=data.volume.influences[0].parameters[1];
    result.irradianceScale=data.volume.influences[0].parameters[0]; const auto& center=data.volume.influences[0].sphere;
    result.defaultProbeCenterEye={{center[0],center[1],center[2]}}; require(result.validFor(801),"actual default-only alpha cube scales/LOD/policy"); return result;
}
static void parity(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto source=ssr_test::history(device,queue,.85f,2,true); auto pbr=lightingPacket(); auto p=parameters(pbr); p.poisson=stock.poisson;
    for(bool rigged:{false,true}) for(bool classic:{false,true}) for(unsigned bank=0;bank<2;++bank) for(unsigned phase=0;phase<2;++phase) {
        Data data; data.directional=true; if(bank) data.volume.influences.resize(1); const auto spatial=data.capture();
        const auto input=fixture(rigged,phase); auto lighting=frozen_pbr::directLighting(); lighting.classicMode=classic?1.f:0.f; lighting.preExposure=1.4f;
        const auto reference=stock.draw(data,input,lighting,pbr,source,p); SsrInput ssr; ssr.history=source.owner; ssr.parameters=p;
        const auto actual=draw(device,queue,input,lighting,pbr,&spatial,ssr); compare(actual,input,lighting,reference,"actual animated forward PBR SSR modern/classic static/weighted local/default-empty alphaV/F and frozen terminal");
        if(!rigged&&!classic&&!bank&&phase==0) {
            const auto absent=old::draw(device,queue,input,lighting,pbr,&spatial);
            for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) activePixels+=std::fabs(actual.pixels[at][c]-absent.pixels[at][c])>.0005f;
            const auto wrongTc=stock.draw(data,input,lighting,pbr,source,p,nullptr,1),wrongOpaque=stock.draw(data,input,lighting,pbr,source,p,nullptr,2);
            unsigned coordinateDiscriminator=0,transparentDiscriminator=0;
            for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) {
                coordinateDiscriminator+=std::fabs(reference.probes.radiance[at*4+c]-wrongTc.probes.radiance[at*4+c])>.00003f;
                transparentDiscriminator+=std::fabs(reference.probes.radiance[at*4+c]-wrongOpaque.probes.radiance[at*4+c])>.00003f;
            }
            require(coordinateDiscriminator&&transparentDiscriminator,"actual alpha fixture discriminates wrong viewport tc and wrong opaque glossy trace/confidence branch");
        }
    }
    require(activePixels>0,"SSR visibly contributes beyond old alpha spatial probe-only output");
    Data only; only.directional=true; only.volume.influences.resize(1); const auto defaultOnly=defaultPacket(only); p=parameters(defaultOnly); p.poisson=stock.poisson;
    for(bool classic:{false,true}) { auto lighting=frozen_pbr::directLighting(); lighting.classicMode=classic?1.f:0.f; const auto input=fixture();
        SsrInput ssr; ssr.history=source.owner; ssr.parameters=p; const auto reference=stock.draw(only,input,lighting,defaultOnly,source,p);
        compare(draw(device,queue,input,lighting,defaultOnly,nullptr,ssr),input,lighting,reference,"actual default-only level0 alpha path preserves enabled SSR radiance provider"); }
    std::cout<<"[PASS] Actual alphaV/F transparent SSR, two animated UV/material phases, weighted skin, modern/classic, local/explicit-empty/default-only and wrong-branch discriminators"<<std::endl;
}
static void preservation(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.faceColor=true; data.volume.environment={{0,0,1,0,1,0,-1,0,0}}; const auto spatial=data.capture();
    auto pbr=lightingPacket(); auto p=parameters(pbr); p.poisson=stock.poisson; auto source=ssr_test::history(device,queue,.85f,2,true);
    SsrInput ssr; ssr.history=source.owner; ssr.parameters=p; auto lighting=frozen_pbr::directLighting(); lighting.preExposure=1.5f;
    auto input=fixture(true,1); input.material.textureTransforms[1]={{-1,1,.4f,0,.3f,.1f,0,0}};
    input.material.textureTransforms[2]={{1,-1,-.3f,0,.2f,.4f,0,0}};
    input.hasLights=true; input.lights.position[1]={{0,0,0,1}}; input.lights.direction[1]={{0,0,-1,0}};
    input.lights.attenuation[1][2]=1; input.lights.deferredAttenuation[1]={{4,.7f}}; input.lights.diffuse[1]={{.3f,.7f,.5f,0}};
    for(bool front:{false,true}) { input.indices=front?std::array<std::uint32_t,6>{{0,2,1,2,3,1}}:std::array<std::uint32_t,6>{{0,1,2,2,1,3}};
        const auto reference=stock.draw(data,input,lighting,pbr,source,p); compare(draw(device,queue,input,lighting,pbr,&spatial,ssr),input,lighting,reference,
            "transparent SSR follows signed rotated KHR/SL animated normal/ORM and actual double-sided weighted geometry",nullptr,{{0,0,0,0}},false,front); }
    input=fixture(); input.state.blendEnabled=true; input.state.depthWrite=false; const V4 background{{.1f,.2f,.3f,.8f}};
    auto reference=stock.draw(data,input,lighting,pbr,source,p); compare(draw(device,queue,input,lighting,pbr,&spatial,ssr,true,nullptr,background),input,lighting,reference,
        "transparent SSR preserves sampled base-alpha/tint, separate RGB/alpha factors and no depth write",nullptr,background);
    compare(draw(device,queue,input,lighting,pbr,&spatial,ssr,true,nullptr,background,true),input,lighting,reference,"actual opaque D32 hides blended SSR PBR",nullptr,background,true);
    input.state.blendEnabled=false; input.state.depthWrite=true; input.material.alphaMask=true; input.material.minimumAlpha=.15f;
    reference=stock.draw(data,input,lighting,pbr,source,p); compare(draw(device,queue,input,lighting,pbr,&spatial,ssr),input,lighting,reference,"actual mask-before-vertex-alpha still samples transparent SSR and writes depth");
    input.material.minimumAlpha=.25f; reference=stock.draw(data,input,lighting,pbr,source,p);
    compare(draw(device,queue,input,lighting,pbr,&spatial,ssr),input,lighting,reference,"actual alpha mask discard writes neither SSR color nor depth");
    input=fixture(); input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    reference=stock.draw(data,input,lighting,pbr,source,p,&fog); compare(draw(device,queue,input,lighting,pbr,&spatial,ssr,true,&fog),input,lighting,reference,
        "transparent SSR and all local/PBR contributions precede unchanged underwater fog and current exposure",&fog);
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1; fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    lighting.blueDensity={{.05f,.09f,.02f}}; lighting.hazeDensity=.03f; lighting.densityMultiplier=.4f;
    reference=stock.draw(data,input,lighting,pbr,source,p,&fog); compare(draw(device,queue,input,lighting,pbr,&spatial,ssr,true,&fog),input,lighting,reference,"transparent SSR before actual full-fragment atmosphere and exposure",&fog);
    const auto inactive=draw(device,queue,input,lighting,pbr,&spatial,SsrInput{},false,&fog),oldInactive=old::draw(device,queue,input,lighting,pbr,&spatial,&fog);
    require(inactive.pixels==oldInactive.pixels&&inactive.depth==oldInactive.depth,"null SSR selects byte-exact original alpha shader with animated materials/fog/spatial probes");
    input=fixture(); lighting=frozen_pbr::directLighting(); const auto one=ssr_test::history(device,queue,.85f,1,true); SsrInput single; single.history=one.owner; single.parameters=p;
    const auto image1=draw(device,queue,input,lighting,pbr,&spatial,single),image2=draw(device,queue,input,lighting,pbr,&spatial,ssr);
    require(image1.pixels==image2.pixels&&image1.depth==image2.depth,"history exposure1/2 undo yields bit-identical forward SSR radiance before current exposure");
    lighting.preExposure=.125f; reference=stock.draw(data,input,lighting,pbr,source,p); compare(draw(device,queue,input,lighting,pbr,&spatial,ssr),input,lighting,reference,"independent current low preExposure applied once after forward SSR");
    auto last=ssr_test::history(device,queue,.85f,2,true); SsrInput lastInput; lastInput.history=last.owner; lastInput.parameters=p; std::weak_ptr<const SsrSceneHistory> weak=last.owner;
    reference=stock.draw(data,input,lighting,pbr,last,p); compare(draw(device,queue,input,lighting,pbr,&spatial,std::move(lastInput),true,nullptr,{{0,0,0,0}},false,nullptr,&last),input,lighting,reference,
        "last external history/source/material owners retired through both actual native GPU fences"); require(weak.expired(),"forward history final owner releases after actual consumer fence");
    std::cout<<"[PASS] Forward SSR signed animated roles/double-side, local lights, RGB/alpha blend, mask/occlusion/depth, underwater/atmosphere/exposure, null identity and last-owner two-fence retirement"<<std::endl;
}
static Image mixed(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue,bool enabled,bool zeroAlpha=false) {
    Data data; data.directional=true; auto packet=data.capture(); auto pbr=lightingPacket(); auto p=parameters(pbr); p.poisson=stock.poisson;
    auto source=ssr_test::history(device,queue,.85f,2,true); SsrInput ssr; ssr.history=source.owner; ssr.parameters=p;
    const auto lighting=frozen_pbr::directLighting(); const V4 background{{.1f,.2f,.3f,.8f}};
    auto pre=fixture(false,0),post=fixture(true,1);
    pre.state.blendEnabled=post.state.blendEnabled=true; pre.state.depthWrite=post.state.depthWrite=false;
    pre.state.waterPlane={{0,0,1,0}}; pre.state.waterSign=-1;
    post.state.waterPlane={{0,0,1,2}}; post.state.waterSign=1;
    post.skinned=false; post.pose.skin.joints.clear(); post.pose.modelViewProjection[10]=0; post.pose.modelViewProjection[11]=.4f;
    if(zeroAlpha) for(auto* input:{&pre,&post}) for(auto& v:input->vertices) v.color[3]=0;
    const auto before=stock.draw(data,pre,lighting,pbr,source,p,nullptr,0,!enabled),after=stock.draw(data,post,lighting,pbr,source,p,nullptr,0,!enabled);
    auto pbrOwner=std::make_unique<PbrAlphaSceneRecorder>(); const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(pbrOwner->create(device,scalar::pSnapshot({pre,post}),scalar::pView({pre,post}),lighting,nullptr,nullptr,&pbr,nullptr,nullptr,&packet,enabled?&ssr:nullptr))&&
        pbrOwner->ssrDrawCount()==(enabled?2u:0u),"one ordered native PBR SSR bank spans actual pre/post-water alpha ranges"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    frozen_pbr::Fixture legacyInput; legacyInput.state.blendEnabled=true; legacyInput.state.depthWrite=false;
    legacyInput.pose.modelViewProjection[10]=0; legacyInput.pose.modelViewProjection[11]=.8f;
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>(); const auto legacyBegin=info->GetNumStoredMessages();
    require(SUCCEEDED(legacy->create(device,frozen_pbr::snapshot({legacyInput}),frozen_pbr::view({legacyInput}),lighting)),"actual unchanged legacy material bank interleaves forward SSR"); samplers.emplace_back(legacyBegin,info->GetNumStoredMessages());
    std::array<GrassVertex,4> vertices{}; for(unsigned i=0;i<4;++i) { vertices[i].position=legacyInput.vertices[i].position; vertices[i].normal={{0,0,1}};
        vertices[i].uv={{.1f,.1f}}; vertices[i].color={{255,255,255,128}}; }
    auto texture=frozen_pbr::texture(90190,{{.1f,.7f,.3f,.4f}}); std::array<AlphaBlendDrawSource,3> sources{};
    for(unsigned i=0;i<3;++i) { auto& s=sources[i]; s.geometry.resource=90191+i; s.geometry.revision=1; s.geometry.vertices=vertices.data(); s.geometry.vertexCount=4;
        s.geometry.indices=legacyInput.indices.data(); s.geometry.indexCount=6; s.geometry.texture=&texture; s.state.fullbright=true; s.state.cullMode=AlphaBlendCullMode::None;
        s.state.depthWrite=i==1; }
    AlphaBlendSnapshot simplePacket; require(simplePacket.capture({801,1,90195,1},sources.data(),sources.size())==GrassCheck::Ready,"actual Simple controlled water-depth boundary producer");
    GrassFrameView camera; camera.width=camera.height=side;
    for(float depth:{.9f,.6f,.2f}) { auto pose=frozen_pbr::matrices(); pose.modelViewProjection[10]=0; pose.modelViewProjection[11]=depth; camera.matrices.push_back(pose); }
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); const auto simpleBegin=info->GetNumStoredMessages();
    require(SUCCEEDED(simple->create(device,simplePacket,camera,lighting)),"three actual independent Simple ranges restore resources around SSR and controlled water depth"); samplers.emplace_back(simpleBegin,info->GetNumStoredMessages());
    OrderedAlphaSceneRecording sorted;
    require(sorted.append(std::move(simple),std::move(legacy),{{AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},
        {AlphaShaderFamily::PbrMaterial,0,1},{AlphaShaderFamily::Simple,1,1},{AlphaShaderFamily::PbrMaterial,1,1},{AlphaShaderFamily::Simple,2,1}},std::move(pbrOwner)),
        "actual Simple-Legacy-PBRpre-waterDepth-PBRpost-Simple stream preserves alpha order");
    simplePacket={}; camera={}; texture={}; sources={}; vertices={}; legacyInput={}; pbr={}; packet.clear(); pre={}; post={};
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"mixed native SSR family/water-depth list"); const auto clear=info->GetNumStoredMessages();
    target.clear(commands.list(),background,false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(sorted.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual family tape restores every SRV/root/skin/shadow/SSR bank across water depth");
    const auto result=retiredReadback(device,queue,target,commands,[&] { ssr={}; source.owner.reset(); });
    const auto over=[](V4 src,V4 dst) { for(unsigned c=0;c<3;++c) src[c]=src[c]*src[3]+dst[c]*(1-src[3]); src[3]=dst[3]*(1-src[3]); return src; };
    const V4 simpleColor{{frozen_pbr::linear(.1f),frozen_pbr::linear(.7f),frozen_pbr::linear(.3f),.4f*128/255.f}};
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        auto color=over(simpleColor,background); color=over({{frozen_pbr::linear(.8f),frozen_pbr::linear(.4f),frozen_pbr::linear(.2f),.5f}},color);
        color=over(before.terminal.pixels[y*side+x],color); color=over(simpleColor,color); color=over(after.terminal.pixels[y*side+x],color); color=over(simpleColor,color);
        scalar::checkPixel(result,color,"full RGBA actual ordered Simple/Legacy/SSR PBR and controlled pre/post-water depth blend",x,y,.004f);
        frozen_pbr::close(result.depth[y*side+x],.6f,"only controlled water boundary writes depth; PBR pre/post order cannot overwrite it",.000001f);
    }
    // This checks the composition boundary and depth ordering, not unchanged
    // WaterRenderer's optical equations (covered by its independent suites).
    ++terminalPairs; return result;
}
static std::unique_ptr<DirectionalShadowRenderer> shadowMaps(ID3D12Device* device,ID3D12CommandQueue* queue) {
    DirectionalShadowParameters p; p.identity={801,1,90200,1}; p.clip={4,8,16,32};
    p.inverseProjection={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    for(unsigned c=0;c<4;++c) { p.cascadeExtent[c]={32,32}; p.eyeToShadow[c]={{.5f,0,0,.5f,0,.5f,0,.5f,0,0,-.5f,0,0,0,0,1}}; }
    std::array<GrassVertex,4> vertices{}; const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    const std::array<std::array<float,3>,4> positions{{{{-1,-1,.25f}},{{-1,1,.25f}},{{0,-1,.25f}},{{0,1,.25f}}}};
    for(unsigned i=0;i<4;++i) vertices[i].position=positions[i]; DirectionalShadowCasterSource draw;
    draw.geometry.resource=90201; draw.geometry.revision=1; draw.geometry.vertices=vertices.data(); draw.geometry.vertexCount=4;
    draw.geometry.indices=indices.data(); draw.geometry.indexCount=6; draw.state.cullEnabled=false;
    draw.matrices.modelViewProjection=draw.matrices.modelView=p.inverseProjection;
    std::array<DirectionalShadowCascadeSource,4> cascades{}; for(auto& c:cascades) c={true,&draw,1}; DirectionalShadowSnapshot snapshot;
    require(snapshot.capture(p,cascades)==GrassCheck::Ready,"actual native half-covered directional shadow tapes for SSR-inactive preservation");
    auto owner=std::make_unique<DirectionalShadowRenderer>(); const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(owner->create(device,snapshot)),"actual native directional shadow resource owner"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    snapshot.clear(); vertices={}; draw={}; CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(owner->record(commands.list()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),
        "actual directional shadow maps recorded and fence-retained from native casters"); return owner;
}
static void identities(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto mixedImage=mixed(stock,device,queue,true); (void)mixedImage;
    const auto baselineMixed=mixed(stock,device,queue,false,true),active=mixed(stock,device,queue,true,true);
    require(baselineMixed.pixels==active.pixels&&baselineMixed.depth==active.depth,"actual Simple/Legacy and water-depth output remain bit-identical with zero-alpha SSR PBR interleaved");
    Data data; const auto spatial=data.capture(); auto pbr=lightingPacket(); const auto input=fixture(true,1); const auto lighting=frozen_pbr::directLighting();
    auto maps=shadowMaps(device,queue); AlphaBlendAtmosphereParameters fog; fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    const auto a=draw(device,queue,input,lighting,pbr,&spatial,SsrInput{},false,&fog,{{0,0,0,0}},false,maps.get());
    auto recorder=std::make_unique<PbrAlphaSceneRecorder>(); const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(recorder->create(device,scalar::pSnapshot({input}),scalar::pView({input}),lighting,nullptr,&fog,&pbr,nullptr,maps.get(),&spatial)),"unchanged original optional-last API reproduces null SSR shadow/fog/skin branch"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"original API identity list");
    const auto clear=info->GetNumStoredMessages(); target.clear(commands.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(recorder->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"original API actual shadow/fog/skin replay"); const auto b=retiredReadback(device,queue,target,commands);
    require(a.pixels==b.pixels&&a.depth==b.depth,"null forward SSR with real native shadows, fog and animated weighted material is bit-identical to original shader/API");
    auto disabled=pbr; disabled.probesEnabled=false;
    const auto disabledNew=draw(device,queue,input,lighting,disabled,nullptr,SsrInput{},false),disabledOld=old::draw(device,queue,input,lighting,disabled,nullptr);
    require(disabledNew.pixels==disabledOld.pixels&&disabledNew.depth==disabledOld.depth,"disabled reflection-probe policy and null history retain original PBR alpha output");
    std::cout<<"[PASS] Actual mixed family/water-depth ordering and Simple/Legacy bit identity; null/disabled SSR with native shadows/fog/animated skin unchanged"<<std::endl;
}
static void admission(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto input=fixture(); const auto mesh=scalar::pSnapshot({input}); const auto camera=scalar::pView({input}); const auto lighting=frozen_pbr::directLighting();
    auto pbr=lightingPacket(); Data data; const auto spatial=data.capture(); auto source=ssr_test::history(device,queue,.85f,2,true);
    SsrInput good; good.history=source.owner; good.parameters=parameters(pbr); good.parameters.poisson=stock.poisson;
    PbrAlphaSceneRecorder retry; std::string diagnostic;
    const auto reject=[&](const SsrInput& bad,const TerrainPbrLightingSnapshot* probe,ID3D12Device* targetDevice=nullptr) {
        const auto before=info->GetNumStoredMessages(); require(retry.create(targetDevice?targetDevice:device,mesh,camera,lighting,&diagnostic,nullptr,probe,nullptr,nullptr,&spatial,&bad)==E_INVALIDARG&&
            !retry.ready()&&!retry.recorded()&&!retry.ssrEnabled()&&retry.ssrHistoryFrame()==0&&retry.ssrDrawCount()==0&&retry.riggedSsrDrawCount()==0&&
            info->GetNumStoredMessages()==before,"malformed supplied forward SSR packet rejects atomically before allocation/commands and publishes no success telemetry");
    };
    reject(SsrInput{},&pbr);
    for(unsigned kind=0;kind<8;++kind) { auto bad=good;
        if(kind==0) bad.parameters.frame=802; else if(kind==1) bad.parameters.extent.width=side-1;
        else if(kind==2) bad.parameters.iterationCount=0; else if(kind==3) bad.parameters.inverseProjection[0]+=1;
        else if(kind==4) bad.parameters.projection[0]=std::numeric_limits<float>::quiet_NaN();
        else { bad.parameters.depthLinear=true; bad.parameters.depthWrapU=bad.parameters.colorWrapU; bad.parameters.depthWrapV=bad.parameters.colorWrapV;
            if(kind==5) bad.parameters.colorLinear=false; else if(kind==6) bad.parameters.depthWrapU=SsrTextureWrap::Repeat; else bad.parameters.depthWrapV=SsrTextureWrap::Repeat; }
        reject(bad,&pbr);
    }
    auto disabled=pbr; disabled.probesEnabled=false; reject(good,&disabled); reject(good,nullptr); reject(good,&pbr,foreign);
    auto same=ssr_test::history(device,queue,.85f,2,false,801); auto notOlder=good; notOlder.history=same.owner; reject(notOlder,&pbr);
    const auto begin=info->GetNumStoredMessages(); require(SUCCEEDED(retry.create(device,mesh,camera,lighting,&diagnostic,nullptr,&pbr,nullptr,nullptr,&spatial,&good))&&retry.ssrEnabled(),
        "same forward consumer accepts corrected packet after all failed preallocation admissions"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    require(retry.create(device,mesh,camera,lighting,nullptr,nullptr,&pbr,nullptr,nullptr,&spatial,&good)==E_UNEXPECTED,"immutable created forward SSR generation refuses duplicate create");
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"corrected actual forward admission list");
    const auto prior=info->GetNumStoredMessages();
    require(retry.recordRange(commands.list(),source.owner->color(),target.depth.Get(),side,side,0,1)==E_INVALIDARG&&!retry.recorded()&&
        retry.recordRange(commands.list(),target.color.Get(),source.owner->depth(),side,side,0,1)==E_INVALIDARG&&!retry.recorded()&&
        info->GetNumStoredMessages()==prior,"forward SSR history read/write target aliases reject before consuming uploads or recording commands");
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> otherQueue; require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&otherQueue))),"distinct foreign forward SSR queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,otherQueue.Get()))&&SUCCEEDED(other.begin()),"distinct foreign forward SSR list");
    require(retry.record(other.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!retry.recorded(),"forward SSR foreign list/device fails before upload poisoning");
    require(retry.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,2)==E_INVALIDARG&&!retry.recorded(),"out-of-bounds SSR draw range leaves corrected owner retryable");
    const auto clear=info->GetNumStoredMessages(); target.clear(commands.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(retry.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&retry.recorded(),"corrected forward SSR records on admitted canonical list and targets");
    (void)retiredReadback(device,queue,target,commands);
    PbrAlphaResourceSet resources; auto mismatch=good; mismatch.parameters.frame=802; const auto before=info->GetNumStoredMessages();
    require(resources.create(device,mesh,&pbr,nullptr,&spatial,&mismatch)==E_INVALIDARG&&!resources.ready()&&info->GetNumStoredMessages()==before,"standalone forward SSR resource bank validates source frame before allocation");
    std::cout<<"[PASS] Forward SSR strict frame/extent/history/probes/projection/filter/device/list/source/alias/range admission, corrected retries and immutable telemetry"<<std::endl;
}
static void validateDebug() {
    unsigned clearWarnings=0,samplerWarnings=0;
    const auto allClears=[&](UINT64 i) { for(const auto* ranges:{&clears,&old::clears,&mesh_spatial_test::producerClears})
        for(const auto& range:*ranges) if(i>=range.first&&i<range.second) return true; return false; };
    const auto allSamplers=[&](UINT64 i) { for(const auto* ranges:{&samplers,&old::samplers,&mesh_spatial_test::samplers})
        for(const auto& range:*ranges) if(i>=range.first&&i<range.second) return true; return false; };
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T size=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&size)),"forward SSR diagnostic size"); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); require(SUCCEEDED(info->GetMessage(i,message,&size)),"forward SSR retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"forward SSR D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        if(allClears(i)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clearWarnings;
        else if(allSamplers(i)&&std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")) ++samplerWarnings;
        else { std::cerr<<"Forward SSR new warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" "<<message->pDescription<<std::endl; require(false,"unclassified new forward SSR D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"forward SSR diagnostics use no blanket filtering/discard");
    std::cout<<"[PASS] Forward SSR debug new warnings/errors/corruption/discarded=0, inherited scoped clear="<<clearWarnings<<" point sampler="<<samplerWarnings<<std::endl;
}
}
int main(int argc,char** argv) {
    alpha_ssr_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"forward SSR accepts optional --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"actual forward SSR D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"forward SSR DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"forward SSR actual adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"forward SSR requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"forward SSR retained unfiltered diagnostic queue");
    alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"forward SSR direct native queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"forward SSR separate foreign device");
    spatial_alpha_test::gl_oracle::Context context; alpha_ssr_test::Stock stock;
    require(stock.poisson==ssrDefaultPoisson(),"actual complete alpha stock program uses byte-exact original Poisson uniform initialization");
    alpha_ssr_test::parity(stock,device.Get(),queue.Get()); alpha_ssr_test::preservation(stock,device.Get(),queue.Get());
    alpha_ssr_test::identities(stock,device.Get(),queue.Get()); alpha_ssr_test::admission(stock,device.Get(),foreign.Get(),queue.Get()); alpha_ssr_test::validateDebug();
    std::cout<<"[PASS] Native forward PBR SSR: actualAlphaVFAndFrozenTerminalPairs="<<alpha_ssr_test::terminalPairs<<" nativeImages="<<alpha_ssr_test::images
        <<" activeChannels="<<alpha_ssr_test::activePixels<<" nativeHistoryGenerations="<<ssr_test::historyGenerations
        <<" originalAlphaRGBABound=.004 originalDepthBound=.000001 GLsceneImageUploadsToNative=0 ordinaryViewerTemporalParityClaim=0"<<std::endl; return 0;
}
