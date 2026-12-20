// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Legacy SSR has its own dual-environment caller, not the PBR outer fade.
// Complete unchanged stock providers/materialV/F and frozen legacy equations
// observe actual native material/history resources with their original bounds.
#pragma push_macro("main")
#undef main
#define main legacySsrUnusedAlphaMain
#include "firedodo_native_pbr_alpha_ssr_test.cpp"
#undef main
#pragma pop_macro("main")
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"

namespace legacy_ssr_test {
namespace frozen=firedodo_native_test;
namespace common=mesh_spatial_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Scene=common::Scene; using Pixels=common::Image; using Pixel=common::Pixel;
using Image=frozen_pbr::Image; using Alpha=frozen_pbr::Fixture; using History=ssr_test::History;
constexpr unsigned side=::extent;
static ID3D12InfoQueue* info=nullptr;
static std::vector<std::pair<UINT64,UINT64>> samplers,clears;
struct BaselineSamplerSpan { const char* label; UINT64 begin,end; };
static std::vector<BaselineSamplerSpan> baselineSamplers;
static unsigned cpuChecks=0,deferredPairs=0,alphaPairs=0,producerPixels=0,activeDeferred=0,activeAlpha=0;
static void cpuCheck(bool value,const char* label) { ++cpuChecks; require(value,label); }
static std::array<std::array<float,12>,2> joints() {
    return {{{{1,0,0,-.75f,0,1,0,-.375f,0,0,1,0}},{{1,0,0,.25f,0,1,0,.125f,0,0,1,0}}}};
}
static frozen::LegacyFixture material(unsigned phase=0,bool masked=false,float gloss=.68f) {
    auto result=frozen::legacyFixture();
    for(auto& v:result.vertices) { v.normal={{0,0,1}}; v.tangent={{1,0,0,1}}; v.color={{255,255,255,255}}; v.weights={{.25f,1.75f,0,0}}; }
    // Flat mapped RGB retains the untouched scalar terminal's +Z normal;
    // alpha independently animates authored gloss through actual UV1.
    result.textures[1]=frozen_pbr::texture(91201,{{.5f,.5f,1,1},{.5f,.5f,1,.8f},{.5f,.5f,1,.6f},{.5f,.5f,1,.4f}},2,2);
    result.material.specularColor={{1,1,1,gloss}}; result.material.envIntensity=.21f; result.material.emissiveBrightness=.23f;
    result.material.alphaMode=masked?LegacyMaterialAlphaMode::AlphaMask:LegacyMaterialAlphaMode::Opaque;
    result.material.minimumAlpha=.43f; result.animation[3]=phase?.5f:0; result.animation[7]=phase?.5f:0;
    return result;
}
static Alpha alpha(bool rigged=false,unsigned phase=0,float gloss=.3f) {
    Alpha result; result.material.hasNormalMap=result.material.hasSpecularMap=true; result.material.specularColor={{.7f,.4f,.9f,gloss}};
    result.material.envIntensity=.4f; result.material.emissiveBrightness=.2f;
    result.textures[0]=frozen_pbr::texture(91301,{{.8f,.2f,.4f,.015f},{.2f,.7f,.5f,.08f},{.3f,.4f,.9f,.03f},{.9f,.2f,.6f,.1f}},2,2);
    result.textures[1]=frozen_pbr::texture(91302,{{.5f,.5f,1,1},{.5f,.5f,1,.8f},{.5f,.5f,1,.6f},{.5f,.5f,1,.4f}},2,2);
    result.textures[2]=frozen_pbr::texture(91303,{{.3f,.8f,.4f,.9f},{.5f,.2f,.7f,.7f},{.6f,.4f,.3f,.5f},{.8f,.6f,.2f,.3f}},2,2);
    result.pose.modelViewProjection[10]=-.5f; result.pose.modelViewProjection[11]=.5f; // native .25 / GL -.5
    result.animation[3]=phase?.5f:0; result.animation[7]=phase?.5f:0;
    for(auto& v:result.vertices) { v.weights={{.25f,1.75f,0,0}}; v.color={{255,255,255,128}}; }
    result.skinned=rigged;
    if(rigged) { const auto owned=joints(); result.pose.skin.joints.assign(owned.begin(),owned.end()); result.pose.modelViewProjection[11]=-.25f; }
    result.state.waterPlane={{0,0,1,2}}; return result;
}
static TerrainPbrLightingSnapshot probe(const frozen::LegacyLightingFixture& light=frozen::LegacyLightingFixture{},bool differentMips=true) {
    auto result=frozen::legacyLightingSnapshot(801,light); result.maxProbeLod=differentMips?1.f:0.f;
    if(differentMips) { auto mips=result.radiance.mips(); auto mip=mips[0]; mip.width=mip.height=1; mip.rgba.resize(24);
        for(unsigned face=0;face<6;++face) { mip.rgba[face*4]=.4f; mip.rgba[face*4+1]=.9f; mip.rgba[face*4+2]=.2f; mip.rgba[face*4+3]=1; }
        mips.push_back(std::move(mip)); require(result.radiance.capture(801,1,91401,1,std::move(mips))==WaterProbeCheck::Ready,"legacy default actual distinct glossy/perfect radiance mips"); }
    return result;
}
static SsrParameters parameters(const TerrainPbrLightingSnapshot& pbr) {
    SsrParameters p; p.frame=801; p.extent={side,side}; p.inverseProjection=pbr.inverseProjection;
    // Inverse pbr eye.z=-2*depth-.5 corresponds to GL z=-eye.z-1.5.
    p.projection[10]=-1; p.projection[14]=-1.5f; p.iterationCount=64; p.rayStep=.05f; p.distanceBias=.03f;
    p.glossySampleCount=4; p.adaptiveStepMultiplier=1.6f; return p;
}
static TerrainLightingParameters lighting(bool classic=false) {
    TerrainLightingParameters p; p.sunlight={{.3f,.4f,.5f}}; p.ambient={{.24f,.17f,.31f}}; p.preExposure=1.25f; p.classicMode=classic?1.f:0.f; return p;
}
static void cpu() {
    const auto pbr=probe(); const auto p=parameters(pbr); cpuCheck(pbr.validFor(801)&&pbr.hasLegacyLightFunc()&&p.valid(),"legacy default cube/LUT and shared history camera controls are valid");
    for(bool skin:{false,true}) for(bool mask:{false,true}) { const auto f=material(0,mask); const auto packet=f.capture(801,skin);
        cpuCheck(packet.ready()&&packet.draws()[0].skinned==skin,"actual legacy MATERIAL opaque/mask/skin snapshot keeps independent map and normal alpha roles"); }
    for(bool skin:{false,true}) { const auto f=alpha(skin,1); const auto packet=frozen_pbr::snapshot({f});
        cpuCheck(packet.ready()&&frozen_pbr::view({f}).valid(1),"actual legacy BLEND animated material/skin packets owned"); }
    const std::array<std::string,2> shaders{{terrainLightingDiagnosticShader(),nativeLegacyAlphaSsrShader()}};
    for(unsigned family=0;family<2;++family) for(unsigned stage=0;stage<2;++stage) { Com<ID3DBlob> code,error;
        const auto& s=shaders[family]; const auto hr=D3DCompile(s.data(),s.size(),"native-legacy-ssr-test",nullptr,nullptr,stage==0?"vs":"ps",
            family==0?(stage==0?"vs_5_0":"ps_5_0"):(stage==0?"vs_5_1":"ps_5_1"),D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&error);
        if(FAILED(hr)&&error) std::cerr<<static_cast<const char*>(error->GetBufferPointer()); cpuCheck(SUCCEEDED(hr)&&code,"complete actual deferred/BLEND legacy SSR VS/PS compile before GPU creation"); }
    std::cout<<"[PASS] Native legacy SSR CPU checks="<<cpuChecks<<std::endl;
}
// Same real native producer and deep-copy history contract as the accepted SSR
// suite; highHDR changes actual GPU-generated scene color, never a GL upload.
static History history(ID3D12Device* device,ID3D12CommandQueue* queue,float depth,bool highHdr=false,float exposure=2,Id frame=800) {
    if(!highHdr) return ssr_test::history(device,queue,depth,exposure,true,frame);
    History result; result.owner=std::make_shared<SsrSceneHistory>(); auto target=std::make_unique<frozen_pbr::Target>(); target->create(device);
    auto source=ssr_test::historyShader(); const std::string marker="float3(.375,.625,.875)"; const auto at=source.find(marker);
    require(at!=std::string::npos,"private native history producer has exact HDR fixture boundary"); source.replace(at,marker.size(),"float3(24,12,4)");
    D3D12_ROOT_PARAMETER root{}; root.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; root.Constants={0,0,4}; root.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{}; signature.NumParameters=1; signature.pParameters=&root; ssr_test::Pipeline pipeline;
    pipeline.create(device,source,signature,{DXGI_FORMAT_R16G16B16A16_FLOAT},true); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy high-HDR history native producer list"); target->clear(commands.list(),{{0,0,0,0}},false);
    ssr_test::viewport(commands.list()); const auto rtv=target->rtv->GetCPUDescriptorHandleForHeapStart(),dsv=target->dsv->GetCPUDescriptorHandleForHeapStart();
    commands.list()->OMSetRenderTargets(1,&rtv,FALSE,&dsv); commands.list()->SetGraphicsRootSignature(pipeline.root.Get()); commands.list()->SetPipelineState(pipeline.pso.Get());
    const std::array<float,4> settings{{depth,exposure,0,0}}; commands.list()->SetGraphicsRoot32BitConstants(0,4,settings.data(),0); commands.list()->DrawInstanced(3,1,0,0);
    require(SUCCEEDED(result.owner->record(device,commands.list(),target->color.Get(),target->depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,frame,{side,side},exposure)),"legacy high-HDR history owns independent native copies");
    CloudReadback color,depthRead; for(auto* resource:{result.owner->color(),result.owner->depth()}) frozen::meshBarrier(commands.list(),resource,SsrSceneHistory::readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(color.create(device,result.owner->color(),side,side))&&SUCCEEDED(color.record(commands.list(),result.owner->color()))&&
        SUCCEEDED(depthRead.create(device,result.owner->depth(),side,side))&&SUCCEEDED(depthRead.record(commands.list(),result.owner->depth())),"same native HDR history planes observed for stock GL");
    for(auto* resource:{result.owner->color(),result.owner->depth()}) frozen::meshBarrier(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,SsrSceneHistory::readState);
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"first fence holds legacy HDR source copies");
    target.reset(); require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"legacy history retains destroyed GPU producer until first fence");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) require(SUCCEEDED(color.copyRgbaPixel(x,y,result.color[y*side+x]))&&
        SUCCEEDED(depthRead.copyR32fPixel(x,y,result.depth[y*side+x]))&&result.color[y*side+x][0]==24*exposure&&result.depth[y*side+x]==depth,"actual HDR source color/preExposure and native depth exact");
    ++ssr_test::historyGenerations; return result;
}
struct Stock:alpha_ssr_test::Stock {
    Stock() {
        for(auto p:programs) api.glDeleteProgram(p); programs={};
        for(unsigned kind=0;kind<3;++kind) {
            const auto current=api.glCreateProgram(); programs[kind]=current;
            const auto macros=prefix()+"#define DIFFUSE_ALPHA_MODE 1\n#define HAS_NORMAL_MAP 1\n#define HAS_SPECULAR_MAP 1\n"+(kind==1?"#define HAS_SKIN 1\n":"");
            if(kind<2) { attach(current,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/materialV.glsl"));
                if(kind==1) attach(current,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl")); }
            else attach(current,GL_VERTEX_SHADER,"#version 420 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}");
            for(const char* name:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
                "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
                "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
                "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"}) attach(current,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(name));
            std::string fragment;
            if(kind<2) fragment=macros+"#define FRAGMENT_SHADER 1\n#define main legacySourceMain\n#define sampleReflectionProbesLegacy observeLegacyReflection\n"+
                alpha_ssr_test::sourceFile("class3/deferred/materialF.glsl")+R"(
#undef main
#undef sampleReflectionProbesLegacy
uniform int observerMode;
uniform mat4 projection_matrix;
void sampleReflectionProbesLegacy(inout vec3,inout vec3,inout vec3,vec2,vec3,vec3,float,float,bool,vec3);
vec3 observedIrr,observedGloss,observedLegacy;vec2 observedTc;float observedTransparent;
void observeLegacyReflection(inout vec3 irr,inout vec3 glossy,inout vec3 legacy,vec2 tc,vec3 pos,vec3 n,float gloss,float env,bool transparent,vec3 ambient){
observedTc=tc;observedTransparent=transparent?1:0;
if(observerMode==1){vec4 clip=projection_matrix*vec4(pos,1);tc=clip.xy/clip.z*.5+.5;}
sampleReflectionProbesLegacy(irr,glossy,legacy,tc,pos,n,gloss,env,observerMode==2?false:transparent,ambient);
observedIrr=irr;observedGloss=glossy;observedLegacy=legacy;}
out vec4 oracleIrradiance;out vec4 oracleGloss;out vec4 oracleLegacy;
void main(){legacySourceMain();oracleIrradiance=vec4(observedIrr,observedTransparent);oracleGloss=vec4(observedGloss,observedTc.y);oracleLegacy=vec4(observedLegacy,observedTc.x);}
)";
            else fragment=macros+R"(
uniform sampler2D oraclePosition,oracleNormal,oracleAmbient;uniform vec2 screen_res;
void sampleReflectionProbesLegacy(inout vec3,inout vec3,inout vec3,vec2,vec3,vec3,float,float,bool,vec3);
out vec4 frag_color;out vec4 oracleIrradiance;out vec4 oracleGloss;out vec4 oracleLegacy;
void main(){ivec2 p=ivec2(gl_FragCoord.xy);vec4 pos=texelFetch(oraclePosition,p,0);vec4 n=texelFetch(oracleNormal,p,0);vec3 ambient=texelFetch(oracleAmbient,p,0).rgb;
vec3 irr=ambient,glossy=vec3(0),legacy=vec3(0);vec2 tc=gl_FragCoord.xy/screen_res;
sampleReflectionProbesLegacy(irr,glossy,legacy,tc,pos.xyz,n.xyz,n.w,pos.w,false,ambient);
frag_color=vec4(0);oracleIrradiance=vec4(irr,0);oracleGloss=vec4(glossy,tc.y);oracleLegacy=vec4(legacy,tc.x);}
)";
            attach(current,GL_FRAGMENT_SHADER,fragment);
            for(unsigned i=0;i<4;++i) outputLocation(current,i,std::array<const char*,4>{{"frag_color","oracleIrradiance","oracleGloss","oracleLegacy"}}[i]);
            api.glLinkProgram(current); GLint valid=0; api.glGetProgramiv(current,GL_LINK_STATUS,&valid); if(!valid) { char log[16384]={}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); std::cerr<<log; }
            require(valid!=0,"complete unchanged legacy materialV/F or initialized deferred legacy provider links with original SSR utility");
            const auto block=api.glGetUniformBlockIndex(current,"ReflectionProbes"); api.glUniformBlockBinding(current,block,0);
            for(unsigned i=0;i<128;++i) { std::array<float,3> actual{}; const auto name="POISSON3D_SAMPLES["+std::to_string(i)+"]";
                const auto location=api.glGetUniformLocation(current,name.c_str()); require(location>=0,"actual legacy SSR Poisson array remains active"); uniform(current,location,actual.data()); require(actual==poisson[i],"legacy/PBR actual stock programs retain identical source Poisson defaults"); }
        }
    }
    struct Result { Image terminal; std::array<Pixels,3> environment; };
    void bank(const TerrainPbrLightingSnapshot& pbr,std::array<GLuint,2>& arrays) {
        // One actual default sphere; no spatial/local legacy provider scope.
        std::vector<unsigned char> bytes(static_cast<std::size_t>(blockSize),0);
        const auto put=[&](GLint at,const void* data,std::size_t count) { require(at>=0&&static_cast<std::size_t>(at)+count<=bytes.size(),"legacy default stock UBO write bounds"); std::memcpy(bytes.data()+at,data,count); };
        const std::array<float,4> sphere{{pbr.defaultProbeCenterEye[0],pbr.defaultProbeCenterEye[1],pbr.defaultProbeCenterEye[2],4096}};
        const std::array<float,4> settings{{pbr.irradianceScale,pbr.radianceScale,1,-100}}; const std::array<int,4> index{{0,-1,0,0}}; const int count=1;
        put(offsets[1],sphere.data(),sizeof(sphere)); put(offsets[2],settings.data(),sizeof(settings)); put(offsets[3],index.data(),sizeof(index)); put(offsets[6],&count,4);
        api.glBindBuffer(GL_UNIFORM_BUFFER,ubo); api.glBufferData(GL_UNIFORM_BUFFER,blockSize,bytes.data(),GL_STATIC_DRAW); api.glBindBufferBase(GL_UNIFORM_BUFFER,0,ubo);
        glGenTextures(2,arrays.data());
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE3+role); glBindTexture(GL_TEXTURE_CUBE_MAP_ARRAY,arrays[role]); const auto& cube=role==0?pbr.radiance:pbr.irradiance;
            for(unsigned mip=0;mip<cube.mips().size();++mip) { const auto& image=cube.mips()[mip]; api.glTexImage3D(GL_TEXTURE_CUBE_MAP_ARRAY,static_cast<GLint>(mip),GL_RGBA32F,image.width,image.height,6,0,GL_RGBA,GL_FLOAT,image.rgba.data()); }
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(cube.mips().size()-1));
            for(GLenum wrap:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP_ARRAY,wrap,GL_CLAMP_TO_EDGE); }
        api.glUniform1i(api.glGetUniformLocation(program,"reflectionProbes"),3); api.glUniform1i(api.glGetUniformLocation(program,"irradianceProbes"),4);
        f("max_probe_lod",pbr.maxProbeLod); api.glUniformMatrix3fv(api.glGetUniformLocation(program,"env_mat"),1,GL_TRUE,pbr.environmentTransform.data());
    }
    void configure(const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const History& source,const SsrParameters& p,
        std::array<GLuint,2>& cubes,std::array<GLuint,2>& textures,bool disableSsr,const AlphaBlendAtmosphereParameters* fog=nullptr) {
        api.glUseProgram(program); api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),disableSsr?1:0);
        api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),light.classicMode>=.5f?1:0); api.glUniform1i(api.glGetUniformLocation(program,"sun_up_factor"),1);
        v3("sun_dir",light.lightDirection); v3("moon_dir",light.lightDirection); v3("lightnorm",light.lightNorm); v3("sunlight_color",light.sunlight); v3("moonlight_color",light.sunlight);
        v3("ambient_color",light.ambient); v3("blue_density",light.blueDensity); f("haze_density",light.hazeDensity); f("cloud_shadow",light.cloudShadow); f("density_multiplier",light.densityMultiplier);
        f("max_y",light.maxY); f("sky_sunlight_scale",light.skySunlightScale); f("sky_ambient_scale",light.skyAmbientScale);
        const auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{}; v3("blue_horizon",atmosphere.blueHorizon); v3("glow",atmosphere.glow); f("haze_horizon",atmosphere.hazeHorizon);
        f("distance_multiplier",atmosphere.distanceMultiplier); f("sun_moon_glow_factor",atmosphere.sunMoonGlowFactor); f("sky_hdr_scale",atmosphere.skyHdrScale);
        v4("waterFogColor",atmosphere.waterFogColor); f("waterFogDensity",atmosphere.waterFogDensity); f("waterFogKS",atmosphere.waterFogKS); f("mirror_flag",0);
        for(const auto& setting:std::array<std::pair<const char*,float>,6>{{{"iterationCount",p.iterationCount},{"rayStep",p.rayStep},{"distanceBias",p.distanceBias},
            {"depthRejectBias",p.depthRejectBias},{"glossySampleCount",p.glossySampleCount},{"adaptiveStepMultiplier",p.adaptiveStepMultiplier}}}) f(setting.first,setting.second);
        const std::array<float,2> resolution{{float(side),float(side)}}; vec2(api.glGetUniformLocation(program,"screen_res"),1,resolution.data());
        matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_FALSE,p.projection.data()); matrix(api.glGetUniformLocation(program,"inv_modelview_delta"),1,GL_FALSE,p.inverseModelViewDelta.data());
        auto inverse=p.inverseProjection; for(unsigned c=0;c<4;++c) { inverse[8+c]=p.inverseProjection[8+c]*.5f; inverse[12+c]=p.inverseProjection[8+c]*.5f+p.inverseProjection[12+c]; }
        matrix(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverse.data()); bank(pbr,cubes);
        std::vector<float> color(side*side*4),depth(side*side); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto from=y*side+x,to=(side-1-y)*side+x;
            for(unsigned c=0;c<4;++c) color[to*4+c]=source.color[from][c]/(c<3?source.owner->preExposure():1.f); depth[to]=source.depth[from]; }
        glGenTextures(2,textures.data());
        const auto wrap=[](SsrTextureWrap v) { return v==SsrTextureWrap::Repeat?GL_REPEAT:(v==SsrTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE5+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            glTexImage2D(GL_TEXTURE_2D,0,role==0?GL_RGBA16F:GL_R32F,side,side,0,role==0?GL_RGBA:GL_RED,GL_FLOAT,role==0?color.data():depth.data());
            const bool linear=role==0?p.colorLinear:p.depthLinear; glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,linear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,linear?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(role==0?p.colorWrapU:p.depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(role==0?p.colorWrapV:p.depthWrapV)); }
        api.glUniform1i(api.glGetUniformLocation(program,"sceneMap"),5); api.glUniform1i(api.glGetUniformLocation(program,"sceneDepth"),6);
    }
    Result read() {
        Result result; for(unsigned role=0;role<4;++role) { std::vector<float> bottom(side*side*4); glReadBuffer(GL_COLOR_ATTACHMENT0+role); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) { const auto value=bottom[((side-1-y)*side+x)*4+c];
                if(role==0) result.terminal.pixels[y*side+x][c]=value; else result.environment[role-1][y*side+x][c]=value; } }
        glReadBuffer(GL_COLOR_ATTACHMENT0); require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual complete unchanged legacy SSR GL execution clean"); return result;
    }
    void renderState() { api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glBindVertexArray(vao); glViewport(0,0,side,side);
        glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); }
    Result deferred(const Scene& scene,const TerrainLightingParameters& light,const History& source,const SsrParameters& p,bool disabled=false) {
        program=programs[2]; std::array<GLuint,2> cubes{},historyTextures{}; configure(light,scene.pbr,source,p,cubes,historyTextures,disabled);
        std::array<std::vector<float>,3> input; for(auto& plane:input) plane.resize(side*side*4);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x,to=((side-1-y)*side+x)*4;
            const auto eye=common::decodedEye(scene,x,y),n=common::decodedNormal(scene,at); auto ambient=common::atmosphericAmbient(n,light);
            if(light.classicMode==0) { const float gray=ambient[0]*.2126f+ambient[1]*.7152f+ambient[2]*.0722f; ambient={{gray,gray,gray}}; }
            for(unsigned c=0;c<3;++c) { input[0][to+c]=eye[c]; input[1][to+c]=n[c]; input[2][to+c]=ambient[c]; }
            input[0][to+3]=scene.planes[2][at][2]; input[1][to+3]=scene.planes[1][at][3]; }
        std::array<GLuint,3> textures{}; glGenTextures(3,textures.data()); for(unsigned role=0;role<3;++role) { api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,input[role].data()); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            api.glUniform1i(api.glGetUniformLocation(program,std::array<const char*,3>{{"oraclePosition","oracleNormal","oracleAmbient"}}[role]),role); }
        renderState(); glDrawArrays(GL_TRIANGLES,0,3); const auto result=read(); glDeleteTextures(3,textures.data()); glDeleteTextures(2,cubes.data()); glDeleteTextures(2,historyTextures.data()); return result;
    }
    Result forward(const Alpha& input,const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const History& source,const SsrParameters& p,
        const AlphaBlendAtmosphereParameters* fog=nullptr,unsigned mode=0,bool disabled=false) {
        program=programs[input.skinned?1:0]; std::array<GLuint,2> cubes{},historyTextures{}; configure(light,pbr,source,p,cubes,historyTextures,disabled,fog);
        api.glUniform1i(api.glGetUniformLocation(program,"observerMode"),mode); v4("specular_color",input.material.specularColor); f("env_intensity",input.material.envIntensity); f("emissive_brightness",input.material.emissiveBrightness);
        v4("waterPlane",input.state.waterPlane); f("waterSign",input.state.waterSign); auto mvp=input.pose.modelViewProjection;
        for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        if(input.skinned) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(input.pose.skin.joints.size()),GL_FALSE,input.pose.skin.joints[0].data());
        const auto lights=input.hasLights?input.lights:LegacyAlphaLights{}; vec4(api.glGetUniformLocation(program,"light_position"),8,lights.position[0].data()); vec4(api.glGetUniformLocation(program,"light_attenuation"),8,lights.attenuation[0].data());
        std::array<float,24> direction{},diffuse{}; for(unsigned i=0;i<8;++i) for(unsigned c=0;c<3;++c) { direction[i*3+c]=lights.direction[i][c]; diffuse[i*3+c]=lights.diffuse[i][c]; }
        vec3(api.glGetUniformLocation(program,"light_direction"),8,direction.data()); vec3(api.glGetUniformLocation(program,"light_diffuse"),8,diffuse.data());
        std::array<GLuint,4> textures{}; glGenTextures(4,textures.data()); for(unsigned role=0;role<4;++role) { api.glActiveTexture(role<3?GL_TEXTURE0+role:GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,textures[role]);
            const auto& image=role<3?input.textures[role]:pbr.legacyLightFunc; const auto& mip=image.mips[0]; require(image.format==SkyTextureFormat::LinearRGBA32F,"forward legacy actual GL uses original encoded raw float material/LUT");
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,role==3?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,role==3?GL_CLAMP_TO_EDGE:GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,role==3?GL_CLAMP_TO_EDGE:GL_REPEAT);
            api.glUniform1i(api.glGetUniformLocation(program,std::array<const char*,4>{{"diffuseMap","bumpMap","specularMap","lightFunc"}}[role]),role<3?role:7); }
        struct Vertex { std::array<float,3> position,normal; std::array<float,4> tangent,color,weights; std::array<std::array<float,2>,3> uv; };
        std::array<Vertex,6> vertices{}; for(unsigned i=0;i<6;++i) { const auto& from=input.vertices[input.indices[i]]; auto& to=vertices[i]; to.position=from.position; to.normal=from.normal;
            to.tangent=from.tangent; to.weights=from.weights; to.uv=from.uv; for(unsigned c=0;c<4;++c) to.color[c]=from.color[c]/255.f; }
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,std::size_t offset) { const auto index=attribute(program,name); if(index<0) return;
            enable(index); pointer(index,size,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(index); };
        bind("position",3,offsetof(Vertex,position)); bind("normal",3,offsetof(Vertex,normal)); bind("tangent",4,offsetof(Vertex,tangent)); bind("diffuse_color",4,offsetof(Vertex,color)); bind("weight4",4,offsetof(Vertex,weights));
        for(unsigned role=0;role<3;++role) bind(std::array<const char*,3>{{"texcoord0","texcoord1","texcoord2"}}[role],2,offsetof(Vertex,uv)+role*2*sizeof(float));
        renderState(); glDrawArrays(GL_TRIANGLES,0,6); const auto result=read(); for(auto index:enabled) disable(index); api.glDeleteBuffers(1,&buffer);
        glDeleteTextures(4,textures.data()); glDeleteTextures(2,cubes.data()); glDeleteTextures(2,historyTextures.data()); return result;
    }
};
static Scene produce(ID3D12Device* device,ID3D12CommandQueue* queue,const frozen::LegacyFixture& input,bool skinned=false,
    const frozen::LegacyLightingFixture& light=frozen::LegacyLightingFixture{},bool differentMips=true) {
    Scene result; result.pbr=probe(light,differentMips); auto packet=input.capture(801,skinned); auto camera=frozen::legacyView();
    if(skinned) { const auto owned=joints(); camera.matrices[0].skin.joints.assign(owned.begin(),owned.end()); camera.matrices[0].modelView[11]=-1.7f;
        camera.matrices[0].modelViewProjection[10]=-.5f; camera.matrices[0].modelViewProjection[11]=-.25f; }
    LegacyMaterialRenderer renderer; std::string diagnostic; const auto before=info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(CloudTargetLayout::ViewerHDR),packet,&diagnostic)),"actual native legacy MATERIAL producer create");
    samplers.emplace_back(before,info->GetNumStoredMessages()); const auto clear=info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record(packet,camera)),"actual native legacy opaque/masked/weighted maps/animation producer"); clears.emplace_back(clear,info->GetNumStoredMessages());
    frozen::LegacyReads reads; reads.record(device,renderer); TerrainOutputSnapshot output;
    require(SUCCEEDED(renderer.snapshot(output))&&SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"actual legacy material G-buffer/depth generation retires");
    const auto vertex=frozen::legacyVertexOracle(input,camera.matrices[0],skinned);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const auto point=frozen::legacyPixelCoordinates(vertex,x,y); const auto expected=frozen::legacyOracle(input,vertex,point.first);
        reads.compare(expected,x,y,point.second,CloudTargetLayout::ViewerHDR,"legacy SSR actual material uses unchanged original four-plane/depth oracle and bounds");
        for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads.planes[role].copyRgbaPixel(x,y,result.planes[role][y*side+x])),"actual legacy SSR typed material planes observed");
        require(SUCCEEDED(reads.depth.copyR32fPixel(x,y,result.depth[y*side+x])),"actual legacy SSR native D32 observed"); ++producerPixels;
    }
    Frame frame; frame.number=801; frame.reset=Reset::FirstFrame; TerrainSceneFrameOwner owner; TerrainSceneInput adopted;
    require(owner.adopt(std::move(output),frame,{side,side},adopted,Opaque),"actual legacy MATERIAL typed output owner adoption");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&
        SUCCEEDED(result.native.record(device,commands.list(),adopted))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native deferred legacy source is independent of expired producer packet/resources");
    packet.clear(); camera={}; return result;
}
static Pixels deferredDraw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const TerrainLightingParameters& light,
    const frozen::LegacyLightingFixture& controls,SsrInput ssr,bool enabled=true,History* retireOwner=nullptr) {
    auto pbr=scene.pbr; TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual legacy SSR deferred caller list"); TerrainLightingDiagnosticFrame output; std::string diagnostic;
    const auto begin=info->GetNumStoredMessages(); const auto hr=ssr_test::record(output,device,commands.list(),scene,light,&pbr,nullptr,enabled?&ssr:nullptr,&diagnostic,true,&shadow,&ao);
    samplers.emplace_back(begin,info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<"Legacy deferred SSR "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid()&&output.ssrEnabled()==enabled&&output.ssrHistoryFrame()==(enabled?ssr.history->frame():0),"legacy deferred SSR owns admitted immutable history metadata");
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"actual legacy SSR terminal HDR readback");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),"second fence holds legacy deferred SSR consumer");
    std::weak_ptr<const SsrSceneHistory> weak=ssr.history; if(retireOwner) retireOwner->owner.reset(); ssr={}; pbr={}; shadow={}; ao={};
    if(enabled) require(!weak.expired(),"legacy deferred consumer holds destroyed last caller history through pending second fence");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"legacy deferred history/cube/LUT/AO ownership retires on second fence"); return common::readImage(read);
}
static frozen::LegacyV3 expectedDeferred(const frozen::LegacyFixture& input,const TerrainLightingParameters& light,
    frozen::LegacyLightingFixture controls,const Stock::Result& stock,unsigned x,unsigned y) {
    const auto at=y*side+x; controls.radiance={{0,0,0}}; controls.radianceScale=controls.irradianceScale=1;
    for(unsigned c=0;c<3;++c) controls.irradiance[c]=stock.environment[0][at][c];
    auto result=frozen::legacyLitOracle(input,light,controls,x,y);
    // The untouched old terminal is affine in its two environment colors.
    // Evaluate its original equations separately; no replacement oracle or
    // native shader helper contributes to expected terminal light.
    auto glossOnly=input; glossOnly.material.envIntensity=0;
    const auto glossZero=frozen::legacyLitOracle(glossOnly,light,controls,x,y);
    auto glossy=controls; for(unsigned c=0;c<3;++c) glossy.radiance[c]=stock.environment[1][at][c];
    const auto gloss=frozen::legacyLitOracle(glossOnly,light,glossy,x,y);
    auto envOnly=input; envOnly.material.specularColor[3]=0;
    const auto envZero=frozen::legacyLitOracle(envOnly,light,controls,x,y); auto envControls=controls;
    for(unsigned c=0;c<3;++c) envControls.radiance[c]=stock.environment[2][at][c];
    const auto env=frozen::legacyLitOracle(envOnly,light,envControls,x,y);
    const auto raw=frozen::legacyOracle(input,frozen::legacyVertexOracle(input,frozen::legacyMatrices(),false),{{(x+.5f)/side,1-(y+.5f)/side}});
    for(unsigned c=0;c<3;++c) result[c]+=(gloss[c]-glossZero[c])*(1-raw.planes[2][2])+env[c]-envZero[c]; return result;
}
static void compareDeferred(const Pixels& actual,const Scene& scene,const frozen::LegacyFixture& input,const TerrainLightingParameters& light,
    const frozen::LegacyLightingFixture& controls,const Stock::Result& stock,const char* label) {
    unsigned covered=0,holes=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x;
        if(scene.depth[at]>=1) { require(actual[at]==Pixel{{0,0,0,0}},"native legacy mask holes have no invented SSR/material HDR coverage"); ++holes; continue; }
        const auto expected=expectedDeferred(input,light,controls,stock,x,y);
        for(unsigned c=0;c<3;++c) { const float bound=.002f+.001f*std::fabs(expected[c]); if(!std::isfinite(actual[at][c])||std::fabs(actual[at][c]-expected[c])>=bound)
                std::cerr<<label<<" pixel="<<x<<","<<y<<" c="<<c<<" actual="<<actual[at][c]<<" frozen="<<expected[c]<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual[at][c])&&std::fabs(actual[at][c]-expected[c])<bound,"legacy deferred SSR matches actual stock dual provider and unchanged frozen terminal bound"); }
        require(actual[at][3]==1,"legacy deferred SSR keeps opaque alpha"); ++covered;
    }
    require(covered>0,"actual legacy SSR oracle verifies covered source pixels"); if(input.material.alphaMode==LegacyMaterialAlphaMode::AlphaMask) require(holes>0,"actual legacy mask fixture includes native holes"); ++deferredPairs;
}
static Image alphaDraw(ID3D12Device* device,ID3D12CommandQueue* queue,Alpha input,const TerrainLightingParameters& light,TerrainPbrLightingSnapshot pbr,
    SsrInput ssr,bool enabled=true,const AlphaBlendAtmosphereParameters* fog=nullptr,V4 background={{0,0,0,0}},bool occluder=false,
    const DirectionalShadowRenderer* shadows=nullptr,History* retireOwner=nullptr) {
    auto packet=frozen_pbr::snapshot({input}); auto camera=frozen_pbr::view({input}); auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{};
    LegacyAlphaSceneRecorder owner; std::string diagnostic; const auto begin=info->GetNumStoredMessages(); const auto hr=owner.create(device,packet,camera,light,&diagnostic,fog?&atmosphere:nullptr,&pbr,nullptr,shadows,enabled?&ssr:nullptr);
    samplers.emplace_back(begin,info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<"Legacy BLEND SSR "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&owner.ready()&&owner.ssrEnabled()==enabled&&owner.ssrHistoryFrame()==(enabled?ssr.history->frame():0)&&owner.ssrDrawCount()==(enabled?1u:0u)&&
        owner.riggedSsrDrawCount()==(enabled&&input.skinned?1u:0u),"actual legacy BLEND SSR static/weighted successful telemetry");
    packet.clear(); camera={}; pbr={}; input={}; atmosphere={}; frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy BLEND SSR caller list"); const auto clear=info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(owner.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&!owner.recorded(),"invalid empty forward legacy SSR range remains retryable");
    require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&owner.recorded(),"actual animated legacy BLEND SSR replay");
    require(FAILED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"immutable legacy BLEND SSR refuses replay"); std::weak_ptr<const SsrSceneHistory> weak=ssr.history;
    return alpha_ssr_test::retiredReadback(device,queue,target,commands,[&] { if(retireOwner) retireOwner->owner.reset(); ssr={}; if(enabled) require(!weak.expired(),"forward legacy SSR holds last caller history until second fence"); });
}
static void compareAlpha(const Image& actual,const Alpha& input,const TerrainLightingParameters& light,const Stock::Result& stock,const char* label,
    V4 background={{0,0,0,0}},bool occluder=false) {
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x; auto expected=stock.terminal.pixels[at]; for(unsigned c=0;c<3;++c) expected[c]*=light.preExposure;
        if(input.state.blendEnabled) expected=particle_alpha_test::blend(expected,background,input.state); if(occluder&&x<side/2) expected=background;
        for(unsigned c=0;c<4;++c) { if(!std::isfinite(actual.pixels[at][c])||std::fabs(actual.pixels[at][c]-expected[c])>.002f)
                std::cerr<<label<<" pixel="<<x<<","<<y<<" c="<<c<<" native="<<actual.pixels[at][c]<<" actualGL="<<expected[c]<<std::endl;
            frozen_pbr::close(actual.pixels[at][c],expected[c],"actual complete unchanged legacy materialV/F preserves original .002 RGBA bound",.002f); }
        frozen_pbr::close(actual.depth[at],occluder&&x<side/2?.2f:(input.state.depthWrite?.25f:1.f),"legacy BLEND SSR keeps original .002 native depth policy bound",.002f);
        frozen_pbr::close(stock.environment[2][at][3],(x+.5f)/side,"actual materialV/F eye.x SSR tc",.000003f);
        frozen_pbr::close(stock.environment[1][at][3],1-(y+.5f)/side,"actual materialV/F eye.y SSR tc",.000003f);
        require(stock.environment[0][at][3]==1,"actual materialF calls dual legacy provider transparent=true");
    }
    ++alphaPairs;
}
static Image originalAlpha(const char* label,ID3D12Device* device,ID3D12CommandQueue* queue,const Alpha& input,
    const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const AlphaBlendAtmosphereParameters* fog=nullptr) {
    // Execute the exact unchanged frozen baseline. Its own original non-SSR
    // resource create has the inherited POINT/ALWAYS sampler diagnostic.
    // Only that exact text in these explicitly named calls is classified.
    const auto begin=info->GetNumStoredMessages(); const auto result=frozen_pbr::render(device,queue,{input},light,&pbr,nullptr,fog);
    const auto end=info->GetNumStoredMessages(); baselineSamplers.push_back({label,begin,end});
    std::cout<<"[BASELINE] "<<label<<" diagnostic interval=["<<begin<<","<<end<<") unchanged frozen legacy render"<<std::endl; return result;
}
static frozen::LegacyFixture decisiveMaterial() {
    auto result=material(0,false,1); result.material.envIntensity=1;
    // This isolated positive-signal fixture keeps actual mapped geometry and
    // encoded spec RGB, but avoids the animated low-gloss taps at all corners.
    for(unsigned pixel=0;pixel<4;++pixel) { const float one=1; std::memcpy(result.textures[1].mips[0].bytes.data()+pixel*16+12,&one,4); }
    result.textures[1].revision=skyTextureContentRevision(result.textures[1]);
    for(unsigned pixel=0;pixel<16;++pixel) result.textures[2].mips[0].bytes[pixel*4+3]=255;
    result.textures[2].revision=skyTextureContentRevision(result.textures[2]); return result;
}
struct RawEnvironments { Pixels glossy{},legacy{}; };
static RawEnvironments rawEnvironments(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const SsrInput& input,bool wrongPreCap) {
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy raw dual-provider observer native list");
    Pixels eyes{},normals{}; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x;
        const auto eye=common::decodedEye(scene,x,y),n=common::decodedNormal(scene,at); eyes[at]={{eye[0],eye[1],eye[2],1}}; normals[at]={{n[0],n[1],n[2],scene.planes[1][at][3]}}; }
    std::array<ssr_test::RawPlane,2> planes; planes[0].record(device,commands.list(),eyes); planes[1].record(device,commands.list(),normals);
    const auto constants=ssrShaderConstants(&input); Com<ID3D12Resource> cbv; D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=sizeof(constants); buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1;
    buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&cbv))),"legacy observer actual shared SSR constant upload");
    void* mapped=nullptr; const D3D12_RANGE empty{0,0}; require(SUCCEEDED(cbv->Map(0,&empty,&mapped)),"legacy observer maps shared constants"); std::memcpy(mapped,constants.data(),sizeof(constants)); cbv->Unmap(0,nullptr);
    Com<ID3D12DescriptorHeap> srv,rtv; D3D12_DESCRIPTOR_HEAP_DESC bank{}; bank.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; bank.NumDescriptors=4; bank.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    require(SUCCEEDED(device->CreateDescriptorHeap(&bank,IID_PPV_ARGS(&srv))),"legacy raw observer exact native-source/history SRV bank"); const auto srvStep=device->GetDescriptorHandleIncrementSize(bank.Type); auto handle=srv->GetCPUDescriptorHandleForHeapStart();
    for(unsigned role=0;role<4;++role) { D3D12_SHADER_RESOURCE_VIEW_DESC view{}; view.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; view.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; view.Texture2D.MipLevels=1;
        view.Format=role<2?DXGI_FORMAT_R32G32B32A32_FLOAT:(role==2?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R32_FLOAT);
        device->CreateShaderResourceView(role<2?planes[role].texture.Get():(role==2?input.history->color():input.history->depth()),&view,handle); handle.ptr+=srvStep; }
    bank.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; bank.NumDescriptors=2; bank.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE; require(SUCCEEDED(device->CreateDescriptorHeap(&bank,IID_PPV_ARGS(&rtv))),"legacy observer float output RTVs");
    std::array<Com<ID3D12Resource>,2> targets; std::array<D3D12_CPU_DESCRIPTOR_HANDLE,2> rtvs{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; const auto rtvStep=device->GetDescriptorHandleIncrementSize(bank.Type);
    for(unsigned role=0;role<2;++role) { D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=desc.Height=side; desc.DepthOrArraySize=desc.MipLevels=1;
        desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&targets[role]))),"native float legacy raw provider output");
        rtvs[role]=rtv->GetCPUDescriptorHandleForHeapStart(); rtvs[role].ptr+=role*rtvStep; device->CreateRenderTargetView(targets[role].Get(),nullptr,rtvs[role]); }
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,4,0,0,0}; std::array<D3D12_ROOT_PARAMETER,3> roots{};
    roots[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; roots[0].DescriptorTable={1,&range}; roots[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    roots[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV; roots[1].Descriptor={2,0}; roots[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    roots[2].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; roots[2].Constants={0,0,8}; roots[2].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{}; sampler.Filter=D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; sampler.AddressU=sampler.AddressV=D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_NEVER; sampler.MaxLOD=0; sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{}; signature.NumParameters=static_cast<UINT>(roots.size()); signature.pParameters=roots.data(); signature.NumStaticSamplers=1; signature.pStaticSamplers=&sampler;
    const auto shader=ssrShaderFunctions(2,3,0,2)+R"(
Texture2D<float4> oracleEye:register(t0);Texture2D<float4> oracleNormal:register(t1);
cbuffer Provider:register(b0){float4 rawGloss;float4 rawLegacy;};
float4 vs(uint id:SV_VertexID):SV_Position{float2 p=float2((id<<1)&2,id&2);return float4(p*2-1,0,1);}
struct Output{float4 glossy:SV_Target0;float4 legacy:SV_Target1;};
Output ps(float4 pixel:SV_Position){int2 p=int2(pixel.xy);float4 n=oracleNormal.Load(int3(p,0));float3 glossy=rawGloss.rgb,legacy=rawLegacy.rgb;
// Deliberate test-only wrong ordering: cap raw default before replacement,
// followed by the real shared helper's stock cap after replacement.
if(rawGloss.w>.5)glossy=clamp(glossy,0,10);
nativeLegacySsrEnvironments(float2(pixel.x/ssrScreen.x,1-pixel.y/ssrScreen.y),oracleEye.Load(int3(p,0)).xyz,n.xyz,n.w,false,glossy,legacy);
Output o;o.glossy=float4(glossy,1);o.legacy=float4(legacy,1);return o;}
)";
    ssr_test::Pipeline pipeline; pipeline.create(device,shader,signature,{DXGI_FORMAT_R32G32B32A32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT},false);
    const auto& raw=scene.pbr.radiance.mips()[0].rgba; const std::array<float,8> provider{{raw[0]*scene.pbr.radianceScale,raw[1]*scene.pbr.radianceScale,raw[2]*scene.pbr.radianceScale,wrongPreCap?1.f:0.f,
        raw[0]*scene.pbr.radianceScale,raw[1]*scene.pbr.radianceScale,raw[2]*scene.pbr.radianceScale,0}};
    commands.list()->SetGraphicsRootSignature(pipeline.root.Get()); commands.list()->SetPipelineState(pipeline.pso.Get()); ID3D12DescriptorHeap* heaps[]={srv.Get()}; commands.list()->SetDescriptorHeaps(1,heaps);
    commands.list()->SetGraphicsRootDescriptorTable(0,srv->GetGPUDescriptorHandleForHeapStart()); commands.list()->SetGraphicsRootConstantBufferView(1,cbv->GetGPUVirtualAddress()); commands.list()->SetGraphicsRoot32BitConstants(2,8,provider.data(),0);
    ssr_test::viewport(commands.list()); commands.list()->OMSetRenderTargets(2,rtvs.data(),FALSE,nullptr); commands.list()->DrawInstanced(3,1,0,0);
    std::array<CloudReadback,2> reads; for(unsigned role=0;role<2;++role) { frozen::meshBarrier(commands.list(),targets[role].Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[role].create(device,targets[role].Get(),side,side))&&SUCCEEDED(reads[role].record(commands.list(),targets[role].Get())),"native correct/misordered legacy dual environment readback"); }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"legacy raw provider observer retires on native owner queue");
    return {common::readImage(reads[0]),common::readImage(reads[1])};
}
static void decisiveOpaque(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto f=decisiveMaterial(); frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}};
    // D=.345 reconstructs history eye depth1.19, outside self epsilon .1;
    // bias .1 accepts the defined first on-screen corner step, before exit.
    auto high=history(device,queue,.345f,true);
    for(bool skin:{false,true}) for(bool classic:{false,true}) {
        const auto scene=produce(device,queue,f,skin,controls); auto p=parameters(scene.pbr); p.poisson=stock.poisson; p.distanceBias=.1f;
        SsrInput ssr; ssr.history=high.owner; ssr.parameters=p; const auto light=lighting(classic); const auto reference=stock.deferred(scene,light,high,p);
        const auto actual=deferredDraw(device,queue,scene,light,controls,ssr),original=deferredDraw(device,queue,scene,light,controls,SsrInput{},false);
        compareDeferred(actual,scene,f,light,controls,reference,"decisive mapped gloss1/env1 static/weighted modern/classic finite HDR history gives defined opaque SSR hits");
        unsigned active=0; for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) active+=std::fabs(actual[at][c]-original[at][c])>.0005f;
        require(active>0,"each static/weighted modern/classic legacy opaque SSR contributes beyond original probes at unchanged activity threshold"); activeDeferred+=active;
    }
    const auto hdrScene=produce(device,queue,f); auto p=parameters(hdrScene.pbr); p.poisson=stock.poisson; p.distanceBias=.1f;
    const auto light=lighting(); auto low=history(device,queue,.345f); SsrInput ssr; ssr.history=low.owner; ssr.parameters=p;
    const auto expected=stock.deferred(hdrScene,light,low,p); compareDeferred(deferredDraw(device,queue,hdrScene,light,frozen::LegacyLightingFixture{},ssr),hdrScene,f,light,frozen::LegacyLightingFixture{},expected,
        "actual mapped HDR default/low native history cap-order case retains old frozen terminal bound");
    const auto correct=rawEnvironments(device,queue,hdrScene,ssr,false),wrong=rawEnvironments(device,queue,hdrScene,ssr,true); unsigned differences=0,hits=0;
    for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) {
        for(unsigned channel=0;channel<2;++channel) { const auto observed=channel==0?correct.glossy[at][c]:correct.legacy[at][c]; const auto value=expected.environment[channel+1][at][c];
            const float bound=.00003f*(std::max)(1.f,std::fabs(value)); if(!std::isfinite(observed)||std::fabs(observed-value)>=bound) std::cerr<<"Raw legacy cap parity pixel="<<at<<" channel="<<channel<<" c="<<c<<" native="<<observed<<" stock="<<value<<std::endl;
            require(std::isfinite(observed)&&std::fabs(observed-value)<bound,"correct native dual SSR helper matches complete unchanged stock provider at original SSR raw bound"); }
        const float bound=.00003f*(std::max)(1.f,std::fabs(expected.environment[1][at][c])); differences+=std::fabs(wrong.glossy[at][c]-expected.environment[1][at][c])>=bound;
        hits+=std::fabs(correct.legacy[at][c]-hdrScene.pbr.radiance.mips()[0].rgba[c])>bound;
        require(std::fabs(wrong.legacy[at][c]-correct.legacy[at][c])<bound,"explicit wrong gloss cap-order fixture preserves same defined-hit legacy channel");
    }
    require(hits&&differences,"actual defined hits discriminate explicit wrong pre-cap/post-cap shader beyond unchanged SSR raw bound");
    std::cout<<"[PASS] Decisive actual mapped opaque SSR channels="<<activeDeferred<<"; defined low-history/HDR30 correct-vs-wrong cap provider differences="<<differences<<" raw bound unchanged"<<std::endl;
}
static void deferredCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto source=history(device,queue,.3f); frozen::LegacyLightingFixture controls;
    for(bool skin:{false,true}) for(bool mask:{false,true}) for(bool classic:{false,true}) for(unsigned phase=0;phase<2;++phase) {
        const auto f=material(phase,mask); const auto scene=produce(device,queue,f,skin,controls); auto p=parameters(scene.pbr); p.poisson=stock.poisson;
        SsrInput ssr; ssr.history=source.owner; ssr.parameters=p; const auto light=lighting(classic); const auto reference=stock.deferred(scene,light,source,p);
        const auto actual=deferredDraw(device,queue,scene,light,controls,ssr); compareDeferred(actual,scene,f,light,controls,reference,"legacy MATERIAL actual mapped gloss/spec alpha/UV animation, opaque/mask/weighted modern/classic");
    }
    decisiveOpaque(stock,device,queue);
    for(float gloss:{0.f,.44f,.45f,.46f,1.f}) { auto f=material(0,false,gloss); f.material.hasNormalMap=false; const auto scene=produce(device,queue,f); auto p=parameters(scene.pbr); p.poisson=stock.poisson;
        SsrInput ssr; ssr.history=source.owner; ssr.parameters=p; const auto light=lighting(); const auto reference=stock.deferred(scene,light,source,p);
        const auto actual=deferredDraw(device,queue,scene,light,controls,ssr); compareDeferred(actual,scene,f,light,controls,reference,"legacy opaque utility-only gloss fade, no PBR outer fade");
        if(gloss<.45f) require(actual==deferredDraw(device,queue,scene,light,controls,SsrInput{},false),"opaque zero/low gloss native SSR leaves original default probe output bit-identical"); }
    auto f=material(); const auto scene=produce(device,queue,f); auto p=parameters(scene.pbr); p.poisson=stock.poisson; auto high=history(device,queue,.3f,true);
    SsrInput ssr; ssr.history=high.owner; ssr.parameters=p; auto light=lighting(); auto reference=stock.deferred(scene,light,high,p);
    compareDeferred(deferredDraw(device,queue,scene,light,controls,ssr),scene,f,light,controls,reference,"raw HDR default30/history24 dual blend before glossy cap; legacy perfect channel remains uncapped");
    unsigned capped=0,different=0; for(unsigned at=0;at<side*side;++at) { capped+=reference.environment[1][at][0]==10;
        different+=std::fabs(reference.environment[1][at][0]-reference.environment[2][at][0])>1; }
    require(capped&&different,"actual legacy default/HDR history fixture proves cap-after-blend and different glossy/perfect channels");
    controls.shadow=.37f; controls.ao=.45f; controls.specularOcclusion=true; const auto occluded=produce(device,queue,f,false,controls);
    light.ssaoEffectValue=.8f; light.ssaoEffectSaturation=.4f; reference=stock.deferred(occluded,light,high,p);
    compareDeferred(deferredDraw(device,queue,occluded,light,controls,ssr),occluded,f,light,controls,reference,"legacy SSR precedes original shadow/SSAO matrix/specular occlusion and terminal material equation");
    controls.specularOcclusion=false; auto one=history(device,queue,.3f,false,1); SsrInput oneInput; oneInput.history=one.owner; oneInput.parameters=p; ssr.history=source.owner;
    require(deferredDraw(device,queue,scene,light,controls,oneInput)==deferredDraw(device,queue,scene,light,controls,ssr),"legacy deferred source exposure1/2 undo retains bit-identical radiance");
    auto last=history(device,queue,.3f); ssr.history=last.owner; std::weak_ptr<const SsrSceneHistory> weak=last.owner; reference=stock.deferred(scene,light,last,p);
    compareDeferred(deferredDraw(device,queue,scene,light,controls,std::move(ssr),true,&last),scene,f,light,controls,reference,"legacy deferred last-owner copy/source/consumer retention across two GPU fences"); require(weak.expired(),"legacy deferred history retires after consumer final owner releases");
    std::cout<<"[PASS] Actual legacy MATERIAL SSR producer/terminal oracle: animated mapped gloss and spec-alpha, static/weighted opaque/mask, modern/classic, HDR dual channels, shadow/AO/specular occlusion and two fences"<<std::endl;
}
static void alphaCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; const auto pbr=probe(controls); auto p=parameters(pbr); p.poisson=stock.poisson;
    // Current eye depth1 vs prior D=.19 -> depth.88 has gap.12 > self
    // epsilon.1. First +Z ray step leaves delta≈.07-.09, inside bias.1,
    // before the positive-delta binary search could move away from the hit.
    p.distanceBias=.1f; auto source=history(device,queue,.19f); SsrInput ssr; ssr.history=source.owner; ssr.parameters=p;
    unsigned glareChanges=0;
    for(bool skin:{false,true}) for(bool classic:{false,true}) for(unsigned phase=0;phase<2;++phase) {
        const auto input=alpha(skin,phase); const auto light=lighting(classic); const auto reference=stock.forward(input,light,pbr,source,p);
        const auto actual=alphaDraw(device,queue,input,light,pbr,ssr); compareAlpha(actual,input,light,reference,"actual legacy materialV/F low authored gloss, independent animated normal/spec/base UV and skin/modern/classic");
        const auto original=alphaDraw(device,queue,input,light,pbr,SsrInput{},false);
        for(unsigned at=0;at<side*side;++at) { glareChanges+=std::fabs(actual.pixels[at][3]-original.pixels[at][3])>.0002f;
            for(unsigned c=0;c<3;++c) activeAlpha+=std::fabs(actual.pixels[at][c]-original.pixels[at][c])>.0002f; }
        if(!skin&&!classic&&!phase) { const auto wrongTc=stock.forward(input,light,pbr,source,p,nullptr,1),wrongOpaque=stock.forward(input,light,pbr,source,p,nullptr,2);
            unsigned tcChanges=0,branchChanges=0; for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) {
                tcChanges+=std::fabs(reference.environment[2][at][c]-wrongTc.environment[2][at][c])>.00003f;
                branchChanges+=std::fabs(reference.environment[2][at][c]-wrongOpaque.environment[2][at][c])>.00003f; }
            require(tcChanges&&branchChanges,"legacy BLEND eye.xy tc and sharp low-gloss branch discriminate wrong PBR clip-z coordinates/outer gate and wrong opaque trace"); }
    }
    require(activeAlpha&&glareChanges,"actual low-gloss legacy BLEND SSR changes both RGB and glare-derived alpha beyond original default probes");
    auto input=alpha(true,1); input.state.blendEnabled=true; input.state.depthWrite=false; auto light=lighting(); const V4 background{{.1f,.2f,.3f,.8f}};
    auto reference=stock.forward(input,light,pbr,source,p); compareAlpha(alphaDraw(device,queue,input,light,pbr,ssr,true,nullptr,background),input,light,reference,"legacy SSR final glare/vertex alpha uses captured separate RGB/alpha blending",background);
    compareAlpha(alphaDraw(device,queue,input,light,pbr,ssr,true,nullptr,background,true),input,light,reference,"actual shared opaque depth hides forward legacy SSR",background,true);
    input.state.blendEnabled=false; input.state.depthWrite=true; input.state.waterPlane={{0,0,1,0}}; input.state.waterSign=-1;
    AlphaBlendAtmosphereParameters fog; fog.waterFogColor={{.2f,.4f,.6f,1}}; fog.waterFogDensity=12; fog.waterFogKS=.6f;
    reference=stock.forward(input,light,pbr,source,p,&fog); compareAlpha(alphaDraw(device,queue,input,light,pbr,ssr,true,&fog),input,light,reference,"legacy dual SSR provider and glare computation precede unchanged underwater fog");
    input.state.waterPlane={{0,0,1,2}}; input.state.waterSign=1; fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3; fog.skyHdrScale=1.3f;
    light.blueDensity={{.05f,.09f,.02f}}; light.hazeDensity=.03f; light.densityMultiplier=.4f; light.preExposure=.125f;
    reference=stock.forward(input,light,pbr,source,p,&fog); compareAlpha(alphaDraw(device,queue,input,light,pbr,ssr,true,&fog),input,light,reference,"legacy SSR before atmospheric fog/classic scale and independent current exposure");
    const auto nullNew=alphaDraw(device,queue,input,light,pbr,SsrInput{},false,&fog),nullOld=originalAlpha("null-history animated fog baseline",device,queue,input,light,pbr,&fog);
    require(nullNew.pixels==nullOld.pixels&&nullNew.depth==nullOld.depth,"null history with animated legacy skin/fog uses byte-exact original forward shader/API");
    input=alpha(); light=lighting(); auto high=history(device,queue,.19f,true); const auto highProbe=probe(); SsrInput highInput; highInput.history=high.owner; highInput.parameters=parameters(highProbe); highInput.parameters.poisson=stock.poisson; highInput.parameters.distanceBias=.1f;
    reference=stock.forward(input,light,highProbe,high,highInput.parameters); compareAlpha(alphaDraw(device,queue,input,light,highProbe,highInput),input,light,reference,"legacy sharp SSR mixes actual raw HDR probe/history before only gloss clamp, preserving uncapped legacy env/glare");
    auto one=history(device,queue,.19f,false,1); SsrInput oneInput; oneInput.history=one.owner; oneInput.parameters=p;
    const auto oneImage=alphaDraw(device,queue,input,light,pbr,oneInput),twoImage=alphaDraw(device,queue,input,light,pbr,ssr);
    require(oneImage.pixels==twoImage.pixels&&oneImage.depth==twoImage.depth,"forward legacy history exposure1/2 undo is bit-identical before current final exposure");
    // Full stock materialF leaves unused channels uninitialized at zero gloss/
    // env; these are original native identity checks, not undefined GL parity.
    input.material.specularColor[3]=0; input.material.envIntensity=0;
    const auto zeroOld=alphaDraw(device,queue,input,light,pbr,SsrInput{},false),zeroNew=alphaDraw(device,queue,input,light,pbr,ssr);
    require(zeroOld.pixels==zeroNew.pixels&&zeroOld.depth==zeroNew.depth,"zero authored shine/environment legacy BLEND remains bit-identical under SSR");
    input.material.specularColor[3]=.8f; input.material.emissiveBrightness=1;
    const auto brightOld=alphaDraw(device,queue,input,light,pbr,SsrInput{},false),brightNew=alphaDraw(device,queue,input,light,pbr,ssr);
    require(brightOld.pixels==brightNew.pixels&&brightOld.depth==brightNew.depth,"fullbright with zero environment preserves original albedo/alpha under SSR");
    auto disabled=pbr; disabled.probesEnabled=false; const auto disabledNew=alphaDraw(device,queue,input,light,disabled,SsrInput{},false),disabledOld=originalAlpha("disabled-probe original baseline",device,queue,input,light,disabled);
    require(disabledNew.pixels==disabledOld.pixels&&disabledNew.depth==disabledOld.depth,"disabled-probe null-history legacy BLEND remains original byte-exact output");
    input=alpha(); auto last=history(device,queue,.19f); SsrInput lastInput; lastInput.history=last.owner; lastInput.parameters=p; std::weak_ptr<const SsrSceneHistory> weak=last.owner;
    reference=stock.forward(input,light,pbr,last,p); compareAlpha(alphaDraw(device,queue,input,light,pbr,std::move(lastInput),true,nullptr,{{0,0,0,0}},false,nullptr,&last),input,light,reference,
        "forward legacy last external source/copy/history retires through two actual native fences"); require(weak.expired(),"forward legacy final history owner releases after consumer fence");
    std::cout<<"[PASS] Actual legacy BLEND materialV/F: low gloss sharp ray, eye-based tc, no PBR outer gate, map alpha/glare/blend/depth, fog/exposure, zero/fullbright/null/disabled identities and two fences"<<std::endl;
}
static void identities(ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto f=material(); f.material.envIntensity=0; f.material.emissiveBrightness=1; const auto scene=produce(device,queue,f); frozen::LegacyLightingFixture controls;
    auto source=history(device,queue,.3f); SsrInput ssr; ssr.history=source.owner; ssr.parameters=parameters(scene.pbr);
    require(deferredDraw(device,queue,scene,lighting(),controls,ssr)==deferredDraw(device,queue,scene,lighting(),controls,SsrInput{},false),"actual fullbright zero-env legacy MATERIAL remains bit-identical with admitted SSR");
    auto pbr=probe(); auto maps=alpha_ssr_test::shadowMaps(device,queue); auto input=alpha(true,1); const auto light=lighting(); AlphaBlendAtmosphereParameters fog;
    fog.blueHorizon={{.3f,.5f,.7f}}; fog.hazeHorizon=.2f; fog.distanceMultiplier=3;
    const auto newer=alphaDraw(device,queue,input,light,pbr,SsrInput{},false,&fog,{{0,0,0,0}},false,maps.get());
    LegacyAlphaSceneRecorder original; const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(original.create(device,frozen_pbr::snapshot({input}),frozen_pbr::view({input}),light,nullptr,&fog,&pbr,nullptr,maps.get())),"original optional-last legacy API retains native shadow/fog/skin owner"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"null legacy identity list"); const auto clear=info->GetNumStoredMessages();
    target.clear(commands.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages()); require(SUCCEEDED(original.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"original native shadow/fog/skin legacy replay");
    const auto older=alpha_ssr_test::retiredReadback(device,queue,target,commands); require(newer.pixels==older.pixels&&newer.depth==older.depth,"null legacy SSR with real directional maps/fog/skin is byte-exact original shader");
    frozen::LegacyLightingFixture disabled; disabled.probes=false; auto opaque=material(); opaque.material.hasNormalMap=opaque.material.hasSpecularMap=false;
    const auto disabledScene=produce(device,queue,opaque,false,disabled,false); const auto output=deferredDraw(device,queue,disabledScene,light,disabled,SsrInput{},false);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto expected=frozen::legacyLitOracle(opaque,light,disabled,x,y);
        for(unsigned c=0;c<3;++c) require(std::fabs(output[y*side+x][c]-expected[c])<.002f+.001f*std::fabs(expected[c]),"disabled-probe null legacy MATERIAL retains untouched scalar terminal and original bound"); }
    std::cout<<"[PASS] Native legacy SSR fullbright/default/null shader identities including actual directional shadow/fog/skin"<<std::endl;
}
static void ordered(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; auto pbr=probe(controls); auto p=parameters(pbr); p.poisson=stock.poisson;
    p.distanceBias=.1f; auto source=history(device,queue,.19f); SsrInput ssr; ssr.history=source.owner; ssr.parameters=p; auto input=alpha(true,1); input.state.blendEnabled=true; input.state.depthWrite=false;
    auto light=lighting(); light.preExposure=1; const auto reference=stock.forward(input,light,pbr,source,p); const V4 background{{.1f,.2f,.3f,.8f}};
    auto legacy=std::make_unique<LegacyAlphaSceneRecorder>(); const auto begin=info->GetNumStoredMessages();
    require(SUCCEEDED(legacy->create(device,frozen_pbr::snapshot({input}),frozen_pbr::view({input}),light,nullptr,nullptr,&pbr,nullptr,nullptr,&ssr)),"sorted actual SSR legacy BLEND bank owns history/skin/animated material"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    std::array<GrassVertex,4> vertices{}; for(unsigned i=0;i<4;++i) { vertices[i].position=input.vertices[i].position; vertices[i].normal={{0,0,1}}; vertices[i].uv={{.1f,.1f}}; vertices[i].color={{255,255,255,128}}; }
    auto texture=frozen_pbr::texture(91501,{{.1f,.7f,.3f,.4f}}); std::array<AlphaBlendDrawSource,2> sources{};
    for(unsigned i=0;i<2;++i) { auto& draw=sources[i]; draw.geometry.resource=91502+i; draw.geometry.revision=1; draw.geometry.vertices=vertices.data(); draw.geometry.vertexCount=4;
        draw.geometry.indices=input.indices.data(); draw.geometry.indexCount=6; draw.geometry.texture=&texture; draw.state.fullbright=true; draw.state.cullMode=AlphaBlendCullMode::None; draw.state.depthWrite=i==1; }
    AlphaBlendSnapshot packet; require(packet.capture({801,1,91504,1},sources.data(),2)==GrassCheck::Ready,"actual unchanged Simple before/controlled water-depth after legacy SSR");
    GrassFrameView camera; camera.width=camera.height=side; for(float depth:{.5f,.2f}) { auto pose=frozen_pbr::matrices(); pose.modelViewProjection[10]=0; pose.modelViewProjection[11]=depth; camera.matrices.push_back(pose); }
    auto simple=std::make_unique<AlphaBlendSceneRecorder>(); const auto simpleBegin=info->GetNumStoredMessages(); require(SUCCEEDED(simple->create(device,packet,camera,light)),"actual independent Simple resource bank around SSR legacy"); samplers.emplace_back(simpleBegin,info->GetNumStoredMessages());
    OrderedAlphaSceneRecording tape; require(tape.append(std::move(simple),std::move(legacy),{{AlphaShaderFamily::Simple,0,1},{AlphaShaderFamily::LegacyMaterial,0,1},{AlphaShaderFamily::Simple,1,1}}),"actual sorted Simple-LegacySSR-controlledWaterDepth stream");
    packet={}; camera={}; vertices={}; texture={}; sources={}; input={}; pbr={}; ssr={}; source.owner.reset();
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual legacy SSR sorted family list");
    const auto clear=info->GetNumStoredMessages(); target.clear(commands.list(),background,false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(tape.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"sorted legacy SSR restores roots/descriptors around unchanged Simple/water-depth boundary");
    const auto result=alpha_ssr_test::retiredReadback(device,queue,target,commands); const V4 simpleColor{{frozen_pbr::linear(.1f),frozen_pbr::linear(.7f),frozen_pbr::linear(.3f),.4f*128/255.f}};
    AlphaBlendDrawState blend; unsigned discriminating=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { auto expected=particle_alpha_test::blend(simpleColor,background,blend);
        const auto wrong=particle_alpha_test::blend(simpleColor,expected,blend); expected=particle_alpha_test::blend(reference.terminal.pixels[y*side+x],expected,blend); expected=particle_alpha_test::blend(simpleColor,expected,blend);
        for(unsigned c=0;c<4;++c) { frozen_pbr::close(result.pixels[y*side+x][c],expected[c],"actual legacy SSR full RGBA sorted family and controlled water-depth blend",.002f); discriminating+=std::fabs(expected[c]-wrong[c])>.002f; }
        frozen_pbr::close(result.depth[y*side+x],.2f,"controlled water-depth after legacy SSR writes captured native D32",.002f); }
    require(discriminating>0,"wrong post-water ordering would occlude actual SSR legacy and change composite beyond old bounds");
    ++alphaPairs; std::cout<<"[PASS] Actual sorted Simple-LegacySSR-Simple controlled water-depth boundary, original RGBA/depth bound and retained source ownership; no WaterRenderer optical equation claim"<<std::endl;
}
static void admission(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const auto scene=produce(device,queue,material()); auto source=history(device,queue,.3f); SsrInput good; good.history=source.owner; good.parameters=parameters(scene.pbr); good.parameters.poisson=stock.poisson;
    const auto input=alpha(); const auto packet=frozen_pbr::snapshot({input}); const auto camera=frozen_pbr::view({input}); const auto light=lighting(); auto pbr=scene.pbr;
    LegacyAlphaSceneRecorder forward; TerrainLightingDiagnosticFrame deferred; CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"legacy SSR strict deferred preflight list");
    const auto reject=[&](const SsrInput& bad,const TerrainPbrLightingSnapshot* cube,ID3D12Device* targetDevice=nullptr) {
        const auto before=info->GetNumStoredMessages(); auto* used=targetDevice?targetDevice:device;
        require(forward.create(used,packet,camera,light,nullptr,nullptr,cube,nullptr,nullptr,&bad)==E_INVALIDARG&&!forward.ready()&&!forward.ssrEnabled()&&forward.ssrDrawCount()==0&&
            ssr_test::record(deferred,used,commands.list(),scene,light,cube,nullptr,&bad,nullptr,true)==E_INVALIDARG&&!deferred.valid()&&!deferred.ssrEnabled()&&
            info->GetNumStoredMessages()==before,"legacy material/BLEND supplied malformed history preflights atomically before any allocation/commands/telemetry");
    };
    reject(SsrInput{},&pbr); for(unsigned kind=0;kind<8;++kind) { auto bad=good;
        if(kind==0) bad.parameters.frame=802; else if(kind==1) bad.parameters.extent.width=side-1; else if(kind==2) bad.parameters.iterationCount=0;
        else if(kind==3) bad.parameters.inverseProjection[0]+=1; else if(kind==4) bad.parameters.projection[0]=std::numeric_limits<float>::quiet_NaN();
        else { bad.parameters.depthLinear=true; bad.parameters.depthWrapU=bad.parameters.colorWrapU; bad.parameters.depthWrapV=bad.parameters.colorWrapV;
            if(kind==5) bad.parameters.colorLinear=false; else if(kind==6) bad.parameters.depthWrapU=SsrTextureWrap::Repeat; else bad.parameters.depthWrapV=SsrTextureWrap::Repeat; } reject(bad,&pbr); }
    auto disabled=pbr; disabled.probesEnabled=false; reject(good,&disabled); reject(good,nullptr); reject(good,&pbr,foreign);
    auto missingLut=pbr; missingLut.legacyLightFunc={}; reject(good,&missingLut);
    auto same=history(device,queue,.3f,false,2,801); auto wrongFrame=good; wrongFrame.history=same.owner; reject(wrongFrame,&pbr);
    // Spatial legacy is now a supported optional provider; all malformed
    // history and foreign-device/list refusals above/below remain unchanged.
    pbr_spatial_test::Data policyData; const auto validSpatial=policyData.capture(); TerrainLightingDiagnosticFrame spatialOwner; const auto spatialMessages=info->GetNumStoredMessages();
    require(SUCCEEDED(ssr_test::record(spatialOwner,device,commands.list(),scene,light,&pbr,&validSpatial,&good,nullptr,true))&&
        spatialOwner.valid()&&spatialOwner.ssrEnabled()&&spatialOwner.spatialProbesEnabled()&&
        spatialOwner.spatialProbeLevel()==validSpatial.ambient().probeLevel()&&
        spatialOwner.spatialProbeInfluenceCount()==validSpatial.ambient().volume().influences().size(),
        "valid canonical legacy MATERIAL admits owned spatial provider together with native SSR");
    samplers.emplace_back(spatialMessages,info->GetNumStoredMessages()); CloudReadback spatialRead;
    require(SUCCEEDED(spatialRead.create(device,spatialOwner.color(),side,side))&&SUCCEEDED(spatialRead.record(commands.list(),spatialOwner.color())),
        "accepted legacy spatial policy owns an actual native HDR readback through retirement");
    const auto begin=info->GetNumStoredMessages(); require(SUCCEEDED(forward.create(device,packet,camera,light,nullptr,nullptr,&pbr,nullptr,nullptr,&good))&&forward.ssrEnabled()&&
        SUCCEEDED(ssr_test::record(deferred,device,commands.list(),scene,light,&pbr,nullptr,&good,nullptr,true))&&deferred.ssrEnabled(),"same native legacy forward/deferred owners accept corrected inputs after rejected preallocation"); samplers.emplace_back(begin,info->GetNumStoredMessages());
    CloudReadback read; require(SUCCEEDED(read.create(device,deferred.color(),side,side))&&SUCCEEDED(read.record(commands.list(),deferred.color()))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"corrected native legacy deferred generation retires"); (void)common::readImage(read);
    for(const auto& pixel:common::readImage(spatialRead)) for(float value:pixel)
        require(std::isfinite(value),"legacy spatial plus SSR accepted generation remains finite after actual queue retirement");
    frozen_pbr::Target target; target.create(device); CloudCommandContext replay; require(SUCCEEDED(replay.create(device,queue))&&SUCCEEDED(replay.begin()),"corrected legacy forward target/list");
    const auto before=info->GetNumStoredMessages(); require(forward.record(replay.list(),source.owner->color(),target.depth.Get(),side,side)==E_INVALIDARG&&!forward.recorded()&&
        forward.record(replay.list(),target.color.Get(),source.owner->depth(),side,side)==E_INVALIDARG&&!forward.recorded()&&info->GetNumStoredMessages()==before,"legacy SSR read/write history target aliases reject before consuming uploads");
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> otherQueue; require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&otherQueue))),"legacy SSR distinct foreign queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,otherQueue.Get()))&&SUCCEEDED(other.begin()),"legacy SSR foreign actual list");
    require(forward.record(other.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!forward.recorded(),"legacy forward foreign list rejects without upload poisoning");
    require(forward.recordRange(replay.list(),target.color.Get(),target.depth.Get(),side,side,0,2)==E_INVALIDARG&&!forward.recorded(),"legacy forward invalid range leaves successful owner retryable");
    const auto clear=info->GetNumStoredMessages(); target.clear(replay.list(),{{0,0,0,0}},false); clears.emplace_back(clear,info->GetNumStoredMessages());
    require(SUCCEEDED(forward.record(replay.list(),target.color.Get(),target.depth.Get(),side,side)),"corrected legacy forward replays on canonical targets/list"); (void)alpha_ssr_test::retiredReadback(device,queue,target,replay);
    TerrainLightingDiagnosticFrame wrong; const auto count=info->GetNumStoredMessages(); pbr_spatial_test::Data data; const auto spatial=data.capture();
    require(ssr_test::record(wrong,device,other.list(),scene,light,&pbr,nullptr,&good,nullptr,true)==E_INVALIDARG&&!wrong.valid()&&
        ssr_test::record(wrong,device,other.list(),scene,light,&pbr,&spatial,&good,nullptr,true)==E_INVALIDARG&&!wrong.valid()&&info->GetNumStoredMessages()==count,"legacy SSR foreign list remains a strict rejection with either default or spatial provider");
    LegacyAlphaResourceSet resources; auto bad=good; bad.parameters.frame=802; const auto messages=info->GetNumStoredMessages();
    require(resources.create(device,packet,&pbr,nullptr,&bad)==E_INVALIDARG&&!resources.ready()&&info->GetNumStoredMessages()==messages,"standalone legacy forward SSR resource bank rejects stale source before allocation");
    std::cout<<"[PASS] Legacy SSR strict source/LUT/policy/frame/extent/inverse/filter/device/list/alias/range admission, corrected retry and retained ownership"<<std::endl;
}
static void validateDebug() {
    unsigned knownSampler=0,knownClear=0,knownBaseline=0;
    const auto inside=[](UINT64 i,const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& r){return i>=r.first&&i<r.second;}); };
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) { SIZE_T size=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&size)),"legacy SSR diagnostic size"); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); require(SUCCEEDED(info->GetMessage(i,message,&size)),"legacy SSR retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"legacy SSR D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const bool clear=inside(i,clears)||inside(i,alpha_ssr_test::clears)||inside(i,common::producerClears);
        const bool sampler=inside(i,samplers)||inside(i,alpha_ssr_test::samplers)||inside(i,common::samplers);
        const auto baseline=std::find_if(baselineSamplers.begin(),baselineSamplers.end(),[i](const auto& span) { return i>=span.begin&&i<span.end; });
        const bool point=std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")!=nullptr;
        if(clear&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++knownClear;
        else if(sampler&&point) ++knownSampler;
        else if(baseline!=baselineSamplers.end()&&point) { ++knownBaseline;
            if(i==baseline->begin) std::cout<<"[BASELINE] inherited POINT warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" call="<<baseline->label<<std::endl; }
        else { std::cerr<<"Legacy SSR warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified legacy SSR D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"legacy SSR has no blanket filters or discarded debug diagnostics");
    std::cout<<"[PASS] Legacy SSR debug new warnings/errors/corruption/discarded=0 inherited scoped clear="<<knownClear<<" sampler="<<knownSampler<<" exact unchanged baseline samplers="<<knownBaseline<<std::endl;
}
}
int main(int argc,char** argv) {
    legacy_ssr_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"legacy SSR suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"legacy SSR actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"legacy SSR DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"legacy SSR hardware adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"legacy SSR requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"legacy SSR bounded unfiltered diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"legacy SSR actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"legacy SSR foreign canonical device");
    spatial_alpha_test::gl_oracle::Context context; legacy_ssr_test::Stock stock; require(stock.poisson==ssrDefaultPoisson(),"actual legacy stock Poisson defaults equal shared native parameters");
    legacy_ssr_test::deferredCases(stock,device.Get(),queue.Get()); legacy_ssr_test::alphaCases(stock,device.Get(),queue.Get()); legacy_ssr_test::identities(device.Get(),queue.Get());
    legacy_ssr_test::ordered(stock,device.Get(),queue.Get()); legacy_ssr_test::admission(stock,device.Get(),foreign.Get(),queue.Get()); legacy_ssr_test::validateDebug();
    std::cout<<"[PASS] Native legacy SSR materialPairs="<<legacy_ssr_test::deferredPairs<<" actualAlphaVFPairs="<<legacy_ssr_test::alphaPairs<<" actualProducerPixels="<<legacy_ssr_test::producerPixels
        <<" activeOpaqueChannels="<<legacy_ssr_test::activeDeferred<<" activeBlendChannels="<<legacy_ssr_test::activeAlpha
        <<" originalDeferredBound=.002+.001*abs originalAlphaRGBADepthBound=.002 GLsceneImageUploadsToNative=0 spatialLegacyScope=0 ordinaryViewerTemporalParityClaim=0"<<std::endl; return 0;
}
