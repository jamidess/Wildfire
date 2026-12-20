// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Complete stock alphaV/avatarSkinV/alphaF terminal, including the real
// chronological transparent system-avatar passes. No opaque/material routing.
#ifndef FIREDODO_AVATAR_ALPHA_TEST_REUSE_OPAQUE
#pragma push_macro("main")
#undef main
#define main avatarAlphaUnusedOpaqueMain
#include "firedodo_native_avatar_test.cpp"
#undef main
#pragma pop_macro("main")
#endif
#include "../firedodo_gl_avatar_alpha_capture.h"

namespace avatar_alpha_test {
namespace accepted=legacy_ssr_test; namespace spatial=legacy_spatial_test;
namespace common=mesh_spatial_test; namespace gl=spatial_alpha_test::gl_oracle;
using Pixel=common::Pixel; using Image=frozen_pbr::Image; using Data=pbr_spatial_test::Data;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,pairs=0,activePalette=0,activeUv=0,activeLocal=0,activeOrder=0,cutoffPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture {
    std::vector<GrassVertex> vertices=std::vector<GrassVertex>(4); std::vector<std::uint32_t> indices{0,2,1,2,3,1};
    SkyTextureSnapshot image; AlphaBlendDrawState state; GrassDrawMatrices pose=matrices();
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    explicit Fixture(float weight=.5f) {
        const avatar_test::Fixture body(true,false); state.avatarSkin.enabled=true; state.avatarSkin.palette=body.pose.palette;
        pose.modelViewProjection=body.pose.modelViewProjection; pose.modelView[3]=.37f; pose.modelView[7]=-.24f; pose.modelView[11]=-8;
        state.minimumAlpha=.2f; state.nearClip=.125f; state.cullMode=AlphaBlendCullMode::None;
        state.depthWrite=true; state.blendEnabled=false; state.colorWriteMask=15; state.waterPlane={{0,0,1,2}};
        for(unsigned i=0;i<4;++i) { vertices[i].position=body.vertices[i].position; vertices[i].normal={{.21f,.35f,.91f}};
            vertices[i].uv=body.vertices[i].uv; vertices[i].weights={{weight,0,0,0}}; vertices[i].color={{0,0,0,0}}; }
        // Rows13/14 are deliberately distinct; the raw45 bank is already eye space.
        state.avatarSkin.palette[13]={{.93f,.04f,0,-.035f}}; state.avatarSkin.palette[28]={{-.03f,1.05f,.02f,.02f}}; state.avatarSkin.palette[43]={{.01f,0,.9f,-1.65f}};
        state.avatarSkin.palette[14]={{1.04f,-.03f,0,.025f}}; state.avatarSkin.palette[29]={{.02f,.97f,.04f,-.01f}}; state.avatarSkin.palette[44]={{0,.01f,1.05f,-1.72f}};
        image=frozen_pbr::texture(99701,{{.78f,.22f,.43f,.1f},{.19f,.68f,.31f,.2f},{.32f,.47f,.82f,.5f},{.71f,.51f,.14f,.8f}},2,2);
    }
    AlphaBlendDrawSource draw(Id resource=99710) const { AlphaBlendDrawSource result; result.state=state;
        auto& g=result.geometry; g.resource=resource; g.revision=1; g.vertices=vertices.data(); g.vertexCount=vertices.size();
        g.indices=indices.data(); g.indexCount=indices.size(); g.texture=&image; g.textureMatrix=animation; g.skinned=false; return result; }
};
static AlphaBlendSnapshot snapshot(const std::vector<Fixture>& inputs) { std::vector<AlphaBlendDrawSource> sources;
    for(std::size_t i=0;i<inputs.size();++i) sources.push_back(inputs[i].draw(99710+i)); AlphaBlendSnapshot result;
    require(result.capture({801,1,99720,1},sources.data(),sources.size())==GrassCheck::Ready,"actual system-avatar forward-alpha raw scalar/45bank and ordered physical pass sources are deep owned"); return result; }
static GrassFrameView camera(const std::vector<Fixture>& inputs) { GrassFrameView result; result.width=result.height=side;
    for(const auto& input:inputs) result.matrices.push_back(input.pose); return result; }
static TerrainLightingParameters lighting(bool classic=false) { auto result=accepted::lighting(classic); result.preExposure=1; return result; }
static void cpu() {
    Fixture input; const auto source=input.draw(); auto packet=snapshot({input}); const auto bank=packet.states()[0].avatarSkin.palette; input=Fixture{};
    check(packet.ready()&&packet.geometry().vertices()[0].weights[0]==.5f&&packet.states()[0].avatarSkin.palette==bank&&!packet.geometry().draws()[0].skinned,"avatar scalar bank does not become object110 geometry and survives source authoring destruction");
    for(float weight:{0.f,.5f,13.75f,14.f}) { Fixture valid(weight); const auto draw=valid.draw(); check(packet.capture({801,1,99720,1},&draw,1)==GrassCheck::Ready,"defined integer/fractional terminal14 source banks admitted without scalar clamp"); }
    for(float weight:{-1.f,std::nextafter(14.f,std::numeric_limits<float>::infinity()),15.f,std::numeric_limits<float>::quiet_NaN()}) { Fixture invalid(weight); const auto draw=invalid.draw();
        check(packet.capture({801,1,99720,1},&draw,1)!=GrassCheck::Ready&&!packet.ready(),"undefined avatar scalar source fails atomically without object-weight normalization"); }
    for(unsigned kind=0;kind<5;++kind) { Fixture invalid; if(kind==0) invalid.state.avatarSkin.palette[44][3]=std::numeric_limits<float>::infinity(); else if(kind==1) invalid.state.particle=true;
        else if(kind==2) invalid.state.fullbright=true; else if(kind==3) invalid.state.colorWriteMask=16; else invalid.vertices[0].normal={}; auto draw=invalid.draw();
        check(packet.capture({801,1,99720,1},&draw,1)!=GrassCheck::Ready&&!packet.ready(),"avatar bank/particle/fullbright/mask/undefined normal guards reject before ownership"); }
    auto invalid=source; invalid.geometry.skinned=true; check(packet.capture({801,1,99720,1},&invalid,1)!=GrassCheck::Ready,"object110 skinned flag cannot alias system-avatar scalar source");
    Fixture corrected; auto draw=corrected.draw(); draw.state.colorWriteMask=0; check(packet.capture({801,1,99720,1},&draw,1)==GrassCheck::Ready&&packet.states()[0].colorWriteMask==0,"real avatar depth-only physical pass mask0 remains representable");
    draw.state.colorWriteMask=7; check(packet.capture({801,1,99720,1},&draw,1)==GrassCheck::Ready&&packet.states()[0].colorWriteMask==7,"real avatar third physical RGB-only pass preserves glow alpha");
    Com<ID3DBlob> vs,ps,error; const auto shader=nativeAlphaBlendShader();
    check(SUCCEEDED(D3DCompile(shader,std::strlen(shader),"avatar-alpha-cpu",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&vs,&error))&&
        SUCCEEDED(D3DCompile(shader,std::strlen(shader),"avatar-alpha-cpu",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&ps,&error)),"real extended alpha VS/PS compile CPU-only without creating GL or GPU state");
    std::cout<<"[PASS] Avatar forward-alpha CPU="<<cpuChecks<<std::endl;
}
struct Stock:spatial::Stock {
    struct Observation:avatar_test::Api { PFNGLGETVERTEXATTRIBIVPROC glGetVertexAttribiv=gl::entry<PFNGLGETVERTEXATTRIBIVPROC>("glGetVertexAttribiv"); } observation;
    GLuint avatarProgram=0,depthImage=0;
    PFNGLBLENDFUNCSEPARATEPROC blendFunc=gl::entry<PFNGLBLENDFUNCSEPARATEPROC>("glBlendFuncSeparate");
    PFNGLBLENDEQUATIONSEPARATEPROC blendEquation=gl::entry<PFNGLBLENDEQUATIONSEPARATEPROC>("glBlendEquationSeparate");
    Stock() {
        avatarProgram=api.glCreateProgram(); const auto macros=prefix()+"#define USE_DIFFUSE_TEX 1\n#define IS_AVATAR_SKIN 1\n";
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/alphaV.glsl"));
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
            "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
            "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"})
            attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        // The stock fragment remains complete and unchanged. This sole wrapper
        // applies the native HDR preExposure contract before captured blending.
        attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n#define main avatarSourceMain\n"+
            alpha_ssr_test::sourceFile("class2/deferred/alphaF.glsl")+"\n#undef main\nuniform float oracleExposure;void main(){avatarSourceMain();frag_color.rgb*=oracleExposure;}\n");
        outputLocation(avatarProgram,0,"frag_color"); api.glLinkProgram(avatarProgram); GLint linked=0; api.glGetProgramiv(avatarProgram,GL_LINK_STATUS,&linked);
        if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(avatarProgram,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,"complete actual avatar alphaV/avatarSkinV/alphaF with unmodified legacy probe/atmosphere/fog utilities links");
        const auto block=api.glGetUniformBlockIndex(avatarProgram,"ReflectionProbes"); GLint bytes=0; api.glGetActiveUniformBlockiv(avatarProgram,block,GL_UNIFORM_BLOCK_DATA_SIZE,&bytes);
        require(block!=GL_INVALID_INDEX&&bytes==blockSize,"actual avatar alpha provider preserves previously observed source UBO layout"); api.glUniformBlockBinding(avatarProgram,block,0);
        require(attribute(avatarProgram,"weight")>=0&&attribute(avatarProgram,"weight4")<0&&attribute(avatarProgram,"diffuse_color")<0&&attribute(avatarProgram,"clothing")<0&&
            api.glGetUniformLocation(avatarProgram,"gWindDir")<0&&api.glGetUniformLocation(avatarProgram,"gGravity")<0&&api.glGetUniformLocation(avatarProgram,"modelview_matrix")<0,
            "actual avatar alpha has scalar skin, no tint/cloth and no extra model-view dependency");
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glBindTexture(GL_TEXTURE_2D,outputs[0]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        glGenTextures(1,&depthImage); glBindTexture(GL_TEXTURE_2D,depthImage); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depthImage,0); const GLenum output=GL_COLOR_ATTACHMENT0; drawBuffers(1,&output);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"actual initialized RGBA16F+D32 avatar forward terminal matches native formats");
    }
    void setup(const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const AlphaBlendAtmosphereParameters* fog,std::array<GLuint,2>& cubes) {
        program=avatarProgram; api.glUseProgram(program); api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),1); api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),light.classicMode>=.5f?1:0);
        api.glUniform1i(api.glGetUniformLocation(program,"sun_up_factor"),1); api.glUniform1i(api.glGetUniformLocation(program,"is_particle"),0); api.glUniform1i(api.glGetUniformLocation(program,"use_lit_particles"),0);
        v3("sun_dir",light.lightDirection); v3("moon_dir",light.lightDirection); v3("lightnorm",light.lightNorm); v3("sunlight_color",light.sunlight); v3("moonlight_color",light.sunlight);
        v3("ambient_color",light.ambient); v3("blue_density",light.blueDensity); f("haze_density",light.hazeDensity); f("cloud_shadow",light.cloudShadow); f("density_multiplier",light.densityMultiplier);
        f("max_y",light.maxY); f("sky_sunlight_scale",light.skySunlightScale); f("sky_ambient_scale",light.skyAmbientScale); f("mirror_flag",0); f("oracleExposure",light.preExposure);
        const auto atmosphere=fog?*fog:AlphaBlendAtmosphereParameters{}; v3("blue_horizon",atmosphere.blueHorizon); v3("glow",atmosphere.glow); f("haze_horizon",atmosphere.hazeHorizon);
        f("distance_multiplier",atmosphere.distanceMultiplier); f("sun_moon_glow_factor",atmosphere.sunMoonGlowFactor); f("sky_hdr_scale",atmosphere.skyHdrScale);
        v4("waterFogColor",atmosphere.waterFogColor); f("waterFogDensity",atmosphere.waterFogDensity); f("waterFogKS",atmosphere.waterFogKS);
        const std::array<float,2> resolution{{float(side),float(side)}}; vec2(api.glGetUniformLocation(program,"screen_res"),1,resolution.data()); bank(pbr,cubes);
    }
    GLuint bind(const Fixture& input,bool uploadPalette=true) {
        auto clip=input.pose.modelViewProjection; for(unsigned c=0;c<4;++c) clip[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,clip.data()); matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data());
        matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        if(uploadPalette) vec4(api.glGetUniformLocation(program,"matrixPalette"),45,input.state.avatarSkin.palette[0].data());
        f("near_clip",input.state.nearClip); f("minimum_alpha",input.state.minimumAlpha); v4("waterPlane",input.state.waterPlane); f("waterSign",input.state.waterSign);
        vec4(api.glGetUniformLocation(program,"light_position"),8,input.state.localLights.position[0].data()); vec4(api.glGetUniformLocation(program,"light_attenuation"),8,input.state.localLights.attenuation[0].data());
        std::array<float,24> direction{},diffuse{}; for(unsigned i=0;i<8;++i) for(unsigned c=0;c<3;++c) { direction[i*3+c]=input.state.localLights.direction[i][c]; diffuse[i*3+c]=input.state.localLights.diffuse[i][c]; }
        vec3(api.glGetUniformLocation(program,"light_direction"),8,direction.data()); vec3(api.glGetUniformLocation(program,"light_diffuse"),8,diffuse.data());
        GLuint texture=0; glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D,texture);
        const auto& image=input.image; require(image.format==SkyTextureFormat::LinearRGBA32F,"bounded avatar forward source texture keeps literal alpha cutoff precision");
        for(unsigned level=0;level<image.mips.size();++level) { const auto& mip=image.mips[level]; glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data()); }
        const auto min=image.filter==SkyTextureFilter::Point?GL_NEAREST:(image.filter==SkyTextureFilter::Linear?GL_LINEAR:(image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR));
        const auto wrap=[](SkyTextureWrap value){return value==SkyTextureWrap::Repeat?GL_REPEAT:(value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE);};
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(image.v));
        std::array<GLint,4> swizzle{}; for(unsigned c=0;c<4;++c) swizzle[c]=static_cast<GLint>(input.state.textureSwizzle[c]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data()); api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),7);
        const auto& state=input.state; if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
        if(state.blendEnabled) glEnable(GL_BLEND); else glDisable(GL_BLEND); blendFunc(state.blendSource,state.blendDestination,state.alphaBlendSource,state.alphaBlendDestination); blendEquation(state.blendEquationRgb,state.blendEquationAlpha);
        if(state.cullMode==AlphaBlendCullMode::None) glDisable(GL_CULL_FACE); else { glEnable(GL_CULL_FACE); glCullFace(state.cullMode==AlphaBlendCullMode::Back?GL_BACK:GL_FRONT); } glFrontFace(GL_CCW);
        glColorMask((state.colorWriteMask&1)!=0,(state.colorWriteMask&2)!=0,(state.colorWriteMask&4)!=0,(state.colorWriteMask&8)!=0); return texture;
    }
    void draw(const Fixture& input) {
        const auto texture=bind(input); std::vector<GrassVertex> vertices(input.indices.size()); for(std::size_t i=0;i<vertices.size();++i) vertices[i]=input.vertices[input.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(vertices.size()*sizeof(GrassVertex)),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned count,std::size_t offset){const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,count,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location);};
        field("position",3,offsetof(GrassVertex,position)); field("normal",3,offsetof(GrassVertex,normal)); field("texcoord0",2,offsetof(GrassVertex,uv)); field("weight",1,offsetof(GrassVertex,weights));
        glDrawArrays(GL_TRIANGLES,0,static_cast<GLsizei>(vertices.size())); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(1,&texture);
    }
    Fixture observed(Fixture input,const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr) {
        std::array<GLuint,2> cubes{}; setup(light,pbr,nullptr,cubes); const auto texture=bind(input);
        GLuint buffer=0;api.glGenBuffers(1,&buffer);api.glBindVertexArray(vao);api.glBindBuffer(GL_ARRAY_BUFFER,buffer);api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(input.vertices.size()*sizeof(GrassVertex)),input.vertices.data(),GL_STATIC_DRAW);
        const auto weight=static_cast<GLuint>(attribute(program,"weight"));enable(weight);pointer(weight,1,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offsetof(GrassVertex,weights)));
        AlphaBlendDrawState state;GrassDrawMatrices pose;std::array<float,16> animation{};std::vector<std::uint32_t> names,samplers;std::string diagnostic;
        api.glActiveTexture(GL_TEXTURE0+2);
        require(captureAvatarAlphaBlendDrawState(observation,program,state,pose,animation,names,samplers,diagnostic),"actual linked avatar alpha captures current program/raw45 bank/scalar array and each physical output0 state");
        GLint active=0;glGetIntegerv(GL_ACTIVE_TEXTURE,&active);require(names.size()==1&&names[0]==texture&&samplers[0]==0&&active==GL_TEXTURE0+2,"effective unit7 diffuse sampler selection and source active-unit restoration are exact");
        SkyTextureSnapshot image; std::array<GLint,4> swizzle{};
        require(captureSkyTexture2D(observation,texture,0,false,SkyTextureRole::Environment,input.image.resource,image,&diagnostic,&swizzle)==SkyTextureCheck::Ready,"actual bound diffuse image/mips/sampler/swizzle captured without synthetic source texture");
        input.state=std::move(state);input.pose=std::move(pose);input.animation=animation;input.image=std::move(image);for(unsigned c=0;c<4;++c)input.state.textureSwizzle[c]=swizzle[c];
        disable(weight);api.glDeleteBuffers(1,&buffer);glDeleteTextures(1,&texture);glDeleteTextures(2,cubes.data());return input;
    }
    Image observe(const std::vector<Fixture>& inputs,const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const AlphaBlendAtmosphereParameters* fog=nullptr,
        Pixel background={{.125f,.25f,.375f,.625f}},bool occluder=false) {
        std::array<GLuint,2> cubes{}; setup(light,pbr,fog,cubes); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glBindVertexArray(vao); glViewport(0,0,side,side); glDisable(GL_SCISSOR_TEST); glDisable(GL_POLYGON_OFFSET_FILL); glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE); glClearColor(background[0],background[1],background[2],background[3]); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        if(occluder) { glEnable(GL_SCISSOR_TEST); glScissor(0,0,side/2,side); glClearDepth(.2); glClear(GL_DEPTH_BUFFER_BIT); glDisable(GL_SCISSOR_TEST); glClearDepth(1); }
        for(const auto& input:inputs) draw(input); Image result; std::array<Pixel,side*side> bottom{}; std::array<float,side*side> depth{};
        glReadBuffer(GL_COLOR_ATTACHMENT0); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data()); glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { result.pixels[y*side+x]=bottom[(side-1-y)*side+x]; result.depth[y*side+x]=depth[(side-1-y)*side+x]; }
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_DEPTH_TEST); glDeleteTextures(2,cubes.data());
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual complete Avatar alpha V/F initialized HDR/depth multipass executes without GL errors"); return result;
    }
    ~Stock(){program=0;api.glDeleteProgram(avatarProgram);glDeleteTextures(1,&depthImage);}
};
static AlphaProbeSnapshot ambientPacket(const Data& data) { const auto packet=data.capture(); return packet.ambient(); }
static Image render(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,const TerrainLightingParameters& light,
    TerrainPbrLightingSnapshot pbr,AlphaProbeSnapshot local={},const AlphaBlendAtmosphereParameters* fogInput=nullptr,
    Pixel background={{.125f,.25f,.375f,.625f}},bool occluder=false) {
    auto packet=snapshot(inputs); auto view=camera(inputs); auto fog=fogInput?*fogInput:AlphaBlendAtmosphereParameters{}; AlphaBlendSceneRecorder recorder; std::string diagnostic;
    const auto begin=accepted::info->GetNumStoredMessages(); const auto hr=recorder.create(device,packet,view,light,&diagnostic,fogInput?&fog:nullptr,&pbr,nullptr,local.ready()?&local:nullptr);
    if(FAILED(hr)) std::cerr<<"Avatar alpha create=0x"<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&recorder.ready()&&recorder.avatarDrawCount()==inputs.size()&&recorder.riggedCount()==0,"actual scalar-avatar physical draw count is distinct from object110 rigging");
    avatar_test::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    // All CPU source inputs expire before the recorder uploads its owned bank.
    inputs.clear();inputs.shrink_to_fit();packet={};view={};pbr={};local={};fog={};fogInput=nullptr;
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"avatar forward native direct caller list");
    const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder); accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&!recorder.recorded(),"invalid empty physical range preserves owned upload generation");
    const auto count=recorder.drawCount(); for(std::size_t i=0;i<count;++i) require(SUCCEEDED(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,i,1)),"chronological captured physical ranges retain per-draw blend/cull/depth/mask");
    require(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,1)==E_UNEXPECTED,"immutable avatar physical draw cannot be replayed twice");
    // External target GPU ownership is retained until retirement. The recorder
    // also retains the target, list and all original immutable source uploads.
    return alpha_ssr_test::retiredReadback(device,queue,target,commands);
}
static void compare(const Image& actual,const Image& source,const char* label) {
    for(unsigned at=0;at<side*side;++at) { for(unsigned c=0;c<4;++c) { const auto value=actual.pixels[at][c],expected=source.pixels[at][c];
        if(!std::isfinite(value)||std::fabs(value-expected)>=.002f) std::cerr<<label<<" pixel="<<at<<" c="<<c<<" native="<<value<<" GL="<<expected<<std::endl;
        require(std::isfinite(value)&&std::fabs(value-expected)<.002f,"complete stock avatar forward terminal keeps original .002 RGBA bound"); }
        require(std::fabs(actual.depth[at]-source.depth[at])<.000001f,"complete stock avatar forward D32 keeps original .000001 bound"); }
    ++pairs; std::cout<<"[PASS] Avatar alpha "<<label<<std::endl;
}
static unsigned different(const Image& first,const Image& second) { unsigned count=0; for(unsigned at=0;at<side*side;++at) {
    for(unsigned c=0;c<4;++c) count+=std::fabs(first.pixels[at][c]-second.pixels[at][c])>=.002f; count+=std::fabs(first.depth[at]-second.depth[at])>=.000001f; } return count; }
static Image pair(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue,const std::vector<Fixture>& inputs,const TerrainLightingParameters& light,
    const TerrainPbrLightingSnapshot& pbr,const char* label,const AlphaBlendAtmosphereParameters* fog=nullptr,bool occluder=false) {
    const auto source=stock.observe(inputs,light,pbr,fog,{{.125f,.25f,.375f,.625f}},occluder);
    const auto actual=render(device,queue,inputs,light,pbr,stock.spatial?ambientPacket(*stock.spatial):AlphaProbeSnapshot{},fog,{{.125f,.25f,.375f,.625f}},occluder);
    compare(actual,source,label); return actual;
}
static Fixture layered(bool reverseFar=false) { Fixture result; result.state.minimumAlpha=.01f;
    result.image=frozen_pbr::texture(99701,{{.85f,.18f,.23f,.45f},{.12f,.61f,.87f,.7f}},2,1);
    for(auto& vertex:result.vertices) vertex.uv={{.25f,.5f}};
    const auto first=result.vertices; for(auto vertex:first) { vertex.position[2]=.1f; vertex.uv={{.75f,.5f}}; result.vertices.push_back(vertex); }
    result.indices.insert(result.indices.end(),reverseFar?std::initializer_list<std::uint32_t>{4,5,6,6,5,7}:std::initializer_list<std::uint32_t>{4,6,5,6,7,5}); return result;
}
static void sourceCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pbr=accepted::probe(); const auto light=lighting();
    for(float weight:{0.f,.5f,13.75f,14.f}) for(bool classic:{false,true}) { auto input=stock.observed(Fixture(weight),lighting(classic),pbr);
        const auto actual=pair(stock,device,queue,{input},lighting(classic),pbr,"full actual scalar bank integer/fractional/terminal14 modern/classic");
        auto wrong=input; for(unsigned row=0;row<15;++row) std::swap(wrong.state.avatarSkin.palette[row],wrong.state.avatarSkin.palette[row+15]);
        const auto delta=different(actual,stock.observe({wrong},lighting(classic),pbr)); require(delta>0,"incorrect object/AoS interpretation of raw45 scalar banks changes genuine terminal/depth"); activePalette+=delta;
        auto ignored=input; ignored.pose.modelView[3]=7;ignored.pose.modelView[7]=-9;ignored.pose.modelView[11]=11; for(auto& vertex:ignored.vertices) vertex.color={{255,42,128,255}};
        require(different(actual,render(device,queue,{ignored},lighting(classic),pbr))==0&&different(actual,stock.observe({ignored},lighting(classic),pbr))==0,"avatar eye-space palette is applied once; current tint/opacity and modelView are irrelevant in actual source");
        auto doubleMv=input; for(unsigned row=0;row<15;++row) { doubleMv.state.avatarSkin.palette[row][3]+=.37f; doubleMv.state.avatarSkin.palette[row+15][3]-=.24f;doubleMv.state.avatarSkin.palette[row+30][3]-=1; }
        require(different(actual,stock.observe({doubleMv},lighting(classic),pbr))>0,"wrong second model-view multiplication visibly breaks actual avatar skin terminal");
    }
    Fixture boundary; boundary.state.minimumAlpha=.5f; boundary.image=frozen_pbr::texture(99701,{{.8f,.3f,.6f,std::nextafter(.5f,0.f)},{.8f,.3f,.6f,.5f},{.8f,.3f,.6f,1},{.8f,.3f,.6f,.1f}},2,2);
    boundary=stock.observed(boundary,light,pbr); const auto cutoff=pair(stock,device,queue,{boundary},light,pbr,"literal raw-alpha below/equal cutoff with zero irrelevant vertex alpha");
    unsigned covered=0; for(auto depth:cutoff.depth) covered+=depth<1; require(covered==side*side/2,"raw cutoff equality retains exact half footprint and rejected pixels leave destination/depth untouched");cutoffPixels+=covered;
    auto epsilon=boundary;epsilon.state.minimumAlpha-=1.f/512;require(different(cutoff,stock.observe({epsilon},light,pbr))>0,"wrong material alpha epsilon cannot pass actual avatar literal boundary");
    Fixture animated; animated.animation[3]=.5f; animated.animation[7]=-.5f; animated=stock.observed(animated,light,pbr);
    const auto shifted=pair(stock,device,queue,{animated},light,pbr,"avatar alpha applies effective texture matrix despite opaque body UV-ignore policy");
    auto uvIgnore=animated;uvIgnore.animation={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};const auto delta=different(shifted,stock.observe({uvIgnore},light,pbr));require(delta>0,"wrong opaque body UV-ignore branch changes actual forward terminal");activeUv+=delta;
    Fixture filtered; filtered.state.minimumAlpha=.05f;filtered.state.textureSwizzle={{6405,6403,6404,6403}};filtered.image.filter=SkyTextureFilter::NearestMipLinear;filtered.image.u=SkyTextureWrap::Mirror;filtered.image.v=SkyTextureWrap::Clamp;
    filtered=stock.observed(filtered,light,pbr);pair(stock,device,queue,{filtered},light,pbr,"actual mixed MIN_NEAREST/MAG_LINEAR singleton sampler/swizzle source");
    Fixture mipped;std::vector<Pixel> texels(64);for(unsigned y=0;y<8;++y)for(unsigned x=0;x<8;++x)texels[y*8+x]={{(x+y)%2?.9f:.1f,.3f,.6f,.75f}};
    mipped.image=avatar_test::texture(99701,texels,8,8);mipped.image.filter=SkyTextureFilter::NearestMipLinear;
    for(unsigned level=1;level<4;++level){const auto size=8u>>level;const auto mip=avatar_test::texture(99702+level,std::vector<Pixel>(size*size,Pixel{{.2f*static_cast<float>(level),.6f,.4f,.75f}}),size,size);mipped.image.mips.push_back(mip.mips[0]);}
    for(auto& vertex:mipped.vertices)for(auto& value:vertex.uv)value*=std::sqrt(8.f);mipped=stock.observed(mipped,light,pbr);
    const auto minified=pair(stock,device,queue,{mipped},light,pbr,"actual independently observed full mixed-filter mip chain and fractional MIN derivative");
    auto wrongFilter=mipped;wrongFilter.image.filter=SkyTextureFilter::Trilinear;require(different(minified,stock.observe({wrongFilter},light,pbr))>0,"incorrect trilinear sampler changes actual nearest-with-linear-mip source beyond original bound");
    for(float exposure:{.125f,2.f}) {auto exposed=light;exposed.preExposure=exposure;pair(stock,device,queue,{animated},exposed,pbr,"unchanged full GLSL source plus explicit native HDR exposure contract before actual blend");}
    Fixture water;water.state.waterPlane={{0,0,1,0}};water.state.waterSign=1;water=stock.observed(water,light,pbr);const auto bypass=pair(stock,device,queue,{water},light,pbr,"IS_AVATAR_SKIN bypasses ordinary water clip below surface");
    covered=0;for(auto depth:bypass.depth) covered+=depth<1;require(covered>0,"underwater avatar alpha still produces genuine color and depth instead of ordinary clipped blank");
    AlphaBlendAtmosphereParameters fog;fog.waterFogColor={{.08f,.29f,.53f,1}};fog.waterFogDensity=.2f;fog.waterFogKS=.5f;
    const auto underwater=pair(stock,device,queue,{water},light,pbr,"underwater full source water fog remains active despite water-clip bypass",&fog);require(different(bypass,underwater)>0,"water fog color/density measurably affects genuine avatar terminal");
    fog={};fog.blueHorizon={{.22f,.35f,.5f}};fog.hazeHorizon=.12f;fog.distanceMultiplier=3;auto haze=light;haze.densityMultiplier=.003f;pair(stock,device,queue,{animated},haze,pbr,"full actual atmospheric attenuation/additive source fog",&fog);
    Fixture localLight;localLight.state.hasLocalLights=true;localLight.state.localLights.position[1]={{.5f,.1f,.2f,1}};localLight.state.localLights.direction[1]={{0,0,-1,0}};
    localLight.state.localLights.attenuation[1]={{1,.9f,1,0}};localLight.state.localLights.diffuse[1]={{.3f,.5f,.2f,1}};pair(stock,device,queue,{localLight},light,pbr,"actual seven-light source slot inputs on transparent system-avatar");
    Data data; data.volume.influences.resize(2);data.volume.influences[1].sphere={{0,0,-1.3f,4}};data.volume.influences[1].index={{3,-1,0,1}};stock.spatial=&data;
    const auto local=pair(stock,device,queue,{animated},light,pbr,"actual modern local irradiance source captured from same owned sparse probe bank");stock.spatial=nullptr;
    const auto base=stock.observe({animated},light,pbr);const auto changed=different(local,base);require(changed>0,"local irradiance is genuinely active beyond default provider at unchanged terminal bounds");activeLocal+=changed;
    stock.spatial=&data;pair(stock,device,queue,{animated},lighting(true),pbr,"classic avatar alpha retains actual atmospheric branch with supplied local packet");stock.spatial=nullptr;
}
static void multipass(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pbr=accepted::probe();const auto light=lighting();const auto mesh=layered();
    auto first=mesh;first.state.depthWrite=false;first.state.blendEnabled=true;auto depth=mesh;depth.state.colorWriteMask=0;depth.state.blendEnabled=true;
    auto last=first;last.state.colorWriteMask=7;
    const std::vector<Fixture> three{first,depth,last};const auto actual=pair(stock,device,queue,three,light,pbr,"supported mask15 then Z-only then RGB7 single-FBO three-pass avatar chronology");
    const auto wrong=stock.observe({depth,first,last},light,pbr);const auto changed=different(actual,wrong);require(changed>0,"moving depth-only source pass first wrongly removes far-layer color");activeOrder+=changed;
    for(const auto& value:actual.pixels) require(value[3]<=.625f,"source RGB7 third pass preserves alpha accumulated by first pass");
    auto mainFirst=first;mainFirst.state.colorWriteMask=7;
    const auto mainThree=pair(stock,device,queue,{mainFirst,depth,last},light,pbr,"actual main-view RGB7 then Z-only mask0 then RGB7 three-pass avatar chronology");
    for(const auto& value:mainThree.pixels)require(value[3]==.625f,"all actual main-view 7/0/7 physical passes preserve destination glow alpha exactly");
    const auto mainWrong=different(mainThree,stock.observe({depth,mainFirst,last},light,pbr));require(mainWrong>0,"main-view 7/0/7 source depth-only ordering is genuinely discriminating");activeOrder+=mainWrong;
    const auto blocked=pair(stock,device,queue,three,light,pbr,"same physical three-pass source with independent native opaque D32 occluder",nullptr,true);
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side/2;++x)require(blocked.pixels[y*side+x]==Pixel{{.125f,.25f,.375f,.625f}}&&blocked.depth[y*side+x]==.2f,"occluded avatar leaves original HDR/glow alpha and D32 untouched");
    const auto opposite=layered(true);auto inside=opposite;inside.state.cullMode=AlphaBlendCullMode::Front;inside.state.depthWrite=false;inside.state.blendEnabled=true;inside.state.colorWriteMask=7;
    auto outside=opposite;outside.state.cullMode=AlphaBlendCullMode::Back;outside.state.depthWrite=true;outside.state.blendEnabled=true;outside.state.colorWriteMask=7;
    const auto two=pair(stock,device,queue,{inside,outside},light,pbr,"actual FRONT no-Z inside then BACK Z-write outside two-pass source");
    const auto reverse=stock.observe({outside,inside},light,pbr);const auto twoChanged=different(two,reverse);require(twoChanged>0,"reverse front/back source chronology loses genuine inside color");activeOrder+=twoChanged;
    for(const auto& value:two.pixels)require(value[3]==.625f,"both source RGB-only physical cull passes preserve destination glow alpha exactly");
}
static void mixedBanks(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pbr=accepted::probe();const auto light=lighting();Fixture left(.5f),right(13.75f);
    left.image=frozen_pbr::texture(99801,{{.83f,.21f,.34f,.65f}});right.image=frozen_pbr::texture(99802,{{.19f,.72f,.89f,.8f}});
    left.state.blendEnabled=right.state.blendEnabled=true;left.state.colorWriteMask=right.state.colorWriteMask=7;right.state.depthWrite=false;
    for(auto& vertex:left.vertices)vertex.position[0]=(vertex.position[0]+1)*.625f-1;
    for(auto& vertex:right.vertices)vertex.position[0]=(vertex.position[0]+1)*.5f-.25f;
    right.state.avatarSkin.palette[13]={{.8f,.08f,0,.14f}};right.state.avatarSkin.palette[28]={{-.04f,.9f,.02f,0}};right.state.avatarSkin.palette[43]={{0,0,.8f,-1.65f}};
    right.state.avatarSkin.palette[14]={{1.2f,-.02f,0,.10f}};right.state.avatarSkin.palette[29]={{.04f,1.3f,.08f,0}};right.state.avatarSkin.palette[44]={{0,0,1.2f,-1.65f}};
    // Both real GL uniform uploads are independently reflected before their
    // values/images are consumed by one immutable native recorder generation.
    left=stock.observed(left,light,pbr);right=stock.observed(right,light,pbr);
    require(left.state.avatarSkin.palette!=right.state.avatarSkin.palette&&left.vertices[0].weights[0]!=right.vertices[0].weights[0]&&left.image.resource!=right.image.resource,
        "actual two-draw source observes distinct raw45 banks, scalar fractions and diffuse image identities");
    const auto actual=pair(stock,device,queue,{left,right},light,pbr,"one recorder switches actual per-draw raw45 skin offset/scalar/texture constants with overlapping side coverage");
    auto aliased=right;aliased.state.avatarSkin.palette=left.state.avatarSkin.palette;
    const auto wrongBank=different(actual,stock.observe({left,aliased},light,pbr));require(wrongBank>0,"wrong reuse of first raw45 bank changes actual second-draw terminal beyond original bound");activePalette+=wrongBank;
    const auto wrongOrder=different(actual,stock.observe({right,left},light,pbr));require(wrongOrder>0,"two distinct palette/image draw sources retain chronological overlapping color composition");activeOrder+=wrongOrder;
    const auto background=stock.observe({},light,pbr);require(different(actual,background)>0,"mixed scalar bank offset proof contains genuine color/depth coverage");
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Fixture input;auto packet=snapshot({input});auto view=camera({input});const auto light=lighting();auto pbr=accepted::probe();AlphaBlendSceneRecorder owner;
    const auto before=accepted::info->GetNumStoredMessages();auto bad=view;bad.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
    require(owner.create(device,packet,bad,light,nullptr,nullptr,&pbr)==E_INVALIDARG&&!owner.ready()&&owner.avatarDrawCount()==0&&accepted::info->GetNumStoredMessages()==before,"avatar/raw45 cannot take object110 view palette; rejection is preallocation and metadata remains absent");
    auto collapse=input;for(auto& row:collapse.state.avatarSkin.palette)row={};auto collapsed=snapshot({collapse});
    require(owner.create(device,collapsed,view,light,nullptr,nullptr,&pbr)==E_INVALIDARG&&!owner.ready()&&accepted::info->GetNumStoredMessages()==before,"collapsed scalar transformed normal rejects without repair and same-owner retry remains valid");
    auto stale=pbr;++stale.frame;require(owner.create(device,packet,view,light,nullptr,nullptr,&stale)==E_INVALIDARG&&!owner.ready()&&accepted::info->GetNumStoredMessages()==before,"stale supplied probe packet refuses before attempted creation");
    const auto begin=accepted::info->GetNumStoredMessages();require(SUCCEEDED(owner.create(device,packet,view,light,nullptr,nullptr,&pbr))&&owner.avatarDrawCount()==1,"corrected avatar alpha owner admits exact original source after all atomic negatives");avatar_test::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    packet={};view={};pbr={};input=Fixture{};frozen_pbr::Target target;target.create(device);CloudCommandContext commands;require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"avatar alpha strict direct target/list generation");
    D3D12_COMMAND_QUEUE_DESC descriptor{};Com<ID3D12CommandQueue> foreignQueue;require(SUCCEEDED(foreign->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&foreignQueue))),"foreign identity queue");CloudCommandContext foreignCommands;require(SUCCEEDED(foreignCommands.create(foreign,foreignQueue.Get()))&&SUCCEEDED(foreignCommands.begin()),"foreign identity list");
    const auto clean=accepted::info->GetNumStoredMessages();require(owner.record(foreignCommands.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!owner.recorded()&&
        owner.record(commands.list(),target.color.Get(),target.color.Get(),side,side)==E_INVALIDARG&&!owner.recorded()&&
        owner.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,1,1)==E_INVALIDARG&&!owner.recorded()&&
        accepted::info->GetNumStoredMessages()==clean,"foreign list/alias/out-of-range fail before upload and preserve corrected native target retry");
    const auto clear=accepted::info->GetNumStoredMessages();target.clear(commands.list(),{{.125f,.25f,.375f,.625f}},false);accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"same owner records after corrected strict list/target/range failures");
    const auto retained=alpha_ssr_test::retiredReadback(device,queue,target,commands);require(std::any_of(retained.depth.begin(),retained.depth.end(),[](float value){return value<1;}),"destroyed CPU vertices/UV/scalarbank/texture/palette/defaults survive while external GPU target stays owned through held fence");
}
}
int main(int argc,char** argv) {
    using namespace avatar_alpha_test;cpu();if(argc==2&&!std::strcmp(argv[1],"--cpu-only"))return 0;require(argc==1,"avatar alpha suite accepts CPU-only flag only");
    Com<ID3D12Debug> debug;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"avatar alpha actual D3D12 debug layer");debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"avatar alpha hardware DXGI");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i){DXGI_ADAPTER_DESC1 description{};require(SUCCEEDED(adapter->GetDesc1(&description)),"avatar hardware metadata");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))){std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl;break;}adapter.Reset();}
    require(device!=nullptr,"actual avatar alpha hardware device");Com<ID3D12InfoQueue> info;require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"unfiltered bounded avatar alpha diagnostics");
    accepted::info=alpha_ssr_test::info=pbr_spatial_test::info=common::info=info.Get();D3D12_COMMAND_QUEUE_DESC description{};Com<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"avatar alpha caller direct queue");
    common::diagnosticDevice=device.Get();common::diagnosticQueue=queue.Get();Com<IDXGIAdapter> warp;Com<ID3D12Device> foreign;require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"strict foreign device policy fixture");
    gl::Context context;Stock stock;sourceCases(stock,device.Get(),queue.Get());multipass(stock,device.Get(),queue.Get());mixedBanks(stock,device.Get(),queue.Get());admission(device.Get(),foreign.Get(),queue.Get());avatar_test::validateDebug();
    std::cout<<"[PASS] Avatar forward alpha CPU="<<cpuChecks<<" completeVFPairs="<<pairs<<" wrongPalette="<<activePalette<<" activeUV="<<activeUv<<" localIR="<<activeLocal<<" wrongOrder="<<activeOrder<<" exactCutoffPixels="<<cutoffPixels
        <<" originalForwardBound=.002 originalD32Bound=.000001 GLSceneImageUploadsToNative=0 clothDependencies=0\n";return 0;
}
