// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_impostor_generation_capture.h"
#include "../firedodo_native_impostor_cache.h"
#pragma push_macro("main")
#undef main
#define main impostorPostUnusedFoundationMain
#include "firedodo_native_impostor_test.cpp"
#undef main
#define main impostorPostUnusedAlphaMain
#define FIREDODO_AVATAR_ALPHA_TEST_REUSE_OPAQUE 1
#include "firedodo_native_avatar_alpha_test.cpp"
#undef FIREDODO_AVATAR_ALPHA_TEST_REUSE_OPAQUE
#undef main
#pragma pop_macro("main")
#include "../firedodo_gl_impostor_avatar_targets.h"

namespace impostor_post_test
{
namespace base=impostor_test;
namespace alpha=avatar_alpha_test;
namespace gl=base::gl;
using Eye=alpha::Fixture;
using Pixel=base::Pixel;
static unsigned cpuChecks=0,pairs=0,paletteControls=0,weightControls=0,uvControls=0,repeatControls=0,cutoffControls=0,localControls=0,scopeRestores=0,retainedReads=0;
static unsigned fourthPairs=0,fourthPhaseChecks=0,fourthSentinelControls=0,fourthDeferredZeroPixels=0;
using Eyes=std::array<std::vector<Eye>,2>;

static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static Eyes eyes()
{
    Eye left(0.f),right(0.f);
    for(unsigned joint=0;joint<15;++joint) {
        left.state.avatarSkin.palette[joint]={{1,0,0,.03f}};
        left.state.avatarSkin.palette[joint+15]={{0,1,0,.025f}};
        left.state.avatarSkin.palette[joint+30]={{0,0,1,-1.4f}};
    }
    left.state.avatarSkin.palette[1]={{.8f,.1f,0,.36f}};
    left.state.avatarSkin.palette[16]={{-.1f,.9f,0,-.15f}};
    left.state.avatarSkin.palette[31]={{0,0,1.2f,-1.8f}};
    right.state.avatarSkin.palette=left.state.avatarSkin.palette;
    left.pose.modelViewProjection=right.pose.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,0,.4f,0,0,0,1}};
    left.state.colorWriteMask=right.state.colorWriteMask=7;
    left.state.depthWrite=right.state.depthWrite=true;
    left.state.blendEnabled=right.state.blendEnabled=false;
    left.state.alphaBlendSource=right.state.alphaBlendSource=0x0302;
    for(auto& vertex:left.vertices) vertex.position[0]=(vertex.position[0]+1)*.65f-.95f;
    for(auto& vertex:right.vertices) vertex.position[0]=(vertex.position[0]+1)*.65f-.35f;
    left.image=frozen_pbr::texture(2101,{{.83f,.21f,.31f,.15f},{.29f,.74f,.19f,.2f},{.17f,.39f,.81f,.5f},{.69f,.43f,.25f,.8f}},2,2);
    right.image=frozen_pbr::texture(2102,{{.13f,.78f,.57f,.2f},{.73f,.19f,.89f,.45f},{.42f,.51f,.16f,.65f},{.24f,.68f,.92f,1}},2,2);
    Eyes result; result[0]={left,right}; result[1]=result[0]; return result;
}
static std::vector<base::Fixture> body()
{
    auto result=impostor_blend_test::opaque(); result.pose.modelViewProjection[11]=.8f;
    return {result};
}
static ImpostorGenerationSource generation(const std::vector<base::Fixture>& deferred,const Eyes& post,bool classic=false)
{
    auto result=base::source(deferred); result.hasAvatarPost=true;
    for(unsigned invocation=0;invocation<2;++invocation) {
        auto& pass=result.avatarPost[invocation]; pass.avatar=alpha::snapshot(post[invocation]); pass.view=alpha::camera(post[invocation]);
        pass.lighting=alpha::lighting(classic); pass.hasPbr=true; pass.pbr=alpha::accepted::probe();
    }
    result.census.postDeferredEyeDraws=post[0].size(); result.census.postDeferredRepeatEyeDraws=post[1].size(); return result;
}
static void cpu()
{
    const auto original=generation(body(),eyes()); check(original.valid(),"two physical scalar-zero eye invocations own raw45 source, epoch, RGBA8/D24 view and lighting inputs");
    for(unsigned mode=0;mode<12;++mode) {
        auto bad=original;
        if(mode==0) bad.hasAvatarPost=false;
        else if(mode==1) ++bad.census.postDeferredEyeDraws;
        else if(mode==2) ++bad.census.postDeferredRepeatEyeDraws;
        else if(mode==3) bad.avatarPost[1].avatar={};
        else if(mode==4) ++bad.avatarPost[0].view.width;
        else if(mode==5) bad.avatarPost[0].lighting.preExposure=2;
        else if(mode==6) ++bad.avatarPost[0].pbr.frame;
        else if(mode==7) bad.avatarPost[1].view.matrices[0].skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
        else if(mode==8) { bad.avatarPost[0].hasAtmosphere=true; bad.avatarPost[0].atmosphere.skyHdrScale=-1; }
        else if(mode==9) bad.avatarPost[0].directionalShadowPermutation=true;
        else if(mode==10) bad.avatarPost[0].shadows=std::make_shared<DirectionalShadowRenderer>();
        else { bad.avatarPost[0].directionalShadowPermutation=true; bad.avatarPost[0].shadows=std::make_shared<DirectionalShadowRenderer>(); }
        check(!bad.valid()&&original.valid(),"missing/mismatched post source or unfenced directional shadow cannot certify a native atlas generation");
    }
    auto changed=eyes(); for(auto& row:changed[0][0].state.avatarSkin.palette) row={};
    check(!generation(body(),changed).valid(),"finite but uninitialized retained raw45 palette rejects collapsed transformed eye normals");
    auto ordinary=eyes()[0]; const auto snapshot=alpha::snapshot(ordinary); const auto view=alpha::camera(ordinary); auto light=alpha::lighting();
    check(AlphaBlendSceneRecorder::validTargetScope(AlphaBlendTargetScope::ImpostorAvatarAlpha,snapshot,view,light),"explicit source cache scope admits only bounded scalar-avatar alpha with exposure1");
    auto oversized=view; oversized.width=513;
    check(!AlphaBlendSceneRecorder::validTargetScope(AlphaBlendTargetScope::ImpostorAvatarAlpha,snapshot,oversized,light),"post target dimensions exceed source cache limit before allocation");
    light.preExposure=.5f;
    check(!AlphaBlendSceneRecorder::validTargetScope(AlphaBlendTargetScope::ImpostorAvatarAlpha,snapshot,view,light),"main-view exposure cannot change source cache quantization or forward color");
    auto simple=eyes()[0][0]; simple.state.avatarSkin.enabled=false; const auto simplePacket=alpha::snapshot({simple}); const auto simpleView=alpha::camera({simple});
    check(!AlphaBlendSceneRecorder::validTargetScope(AlphaBlendTargetScope::ImpostorAvatarAlpha,simplePacket,simpleView,alpha::lighting())&&
        AlphaBlendSceneRecorder::validTargetScope(AlphaBlendTargetScope::MainScene,simplePacket,simpleView,alpha::lighting()),
        "ordinary simple alpha remains a main-scene source and cannot impersonate scalar-avatar cache generation");
    std::cout<<"[PASS] Impostor post-eye CPU="<<cpuChecks<<" GPU=0 GLContexts=0 genericDisabledWeightSupport=0 shadowPermutationSupport=0"<<std::endl;
}

struct PostOracle:alpha::Stock
{
    unsigned paletteUploads=0;
    explicit PostOracle(bool sunShadow=false)
    {
        api.glDeleteProgram(avatarProgram); avatarProgram=api.glCreateProgram();
        const auto macros=prefix()+"#define USE_DIFFUSE_TEX 1\n#define IS_AVATAR_SKIN 1\n"+
            (sunShadow?"#define HAS_SUN_SHADOW 1\n#define SUN_SHADOW 1\n":"");
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/deferred/alphaV.glsl"));
        attach(avatarProgram,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl",
            "class1/windlight/atmosphericsHelpersF.glsl","class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl",
            "class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl","class1/deferred/deferredUtil.glsl",
            "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl","class2/deferred/alphaF.glsl"})
            attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        if(sunShadow) attach(avatarProgram,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+
            alpha_ssr_test::sourceFile("class1/deferred/shadowUtil.glsl"));
        outputLocation(avatarProgram,0,"frag_color"); api.glLinkProgram(avatarProgram); GLint linked=0; api.glGetProgramiv(avatarProgram,GL_LINK_STATUS,&linked);
        if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(avatarProgram,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,"complete unchanged actual post-eye alpha shader links without exposure or fragment-main replacement");
        const auto block=api.glGetUniformBlockIndex(avatarProgram,"ReflectionProbes"); GLint bytes=0;
        api.glGetActiveUniformBlockiv(avatarProgram,block,GL_UNIFORM_BLOCK_DATA_SIZE,&bytes);
        require(block!=GL_INVALID_INDEX&&bytes==blockSize,"unchanged post-eye reflection provider retains owned probe UBO layout");
        api.glUniformBlockBinding(avatarProgram,block,0);
        require(attribute(avatarProgram,"weight")>=0&&attribute(avatarProgram,"weight4")<0&&attribute(avatarProgram,"diffuse_color")<0&&
            attribute(avatarProgram,"clothing")<0&&api.glGetUniformLocation(avatarProgram,"modelview_matrix")<0,
            "actual post-eye program uses scalar raw45 with no object skin, tint, cloth or rigid joint model-view transform");
    }
    void seed(const std::array<std::array<float,4>,45>& priorRows)
    {
        api.glUseProgram(avatarProgram); vec4(api.glGetUniformLocation(avatarProgram,"matrixPalette"),45,priorRows[0].data()); ++paletteUploads;
    }
    Eye eyeDraw(Eye input)
    {
        const auto texture=bind(input,false); std::vector<GrassVertex> expanded(input.indices.size());
        for(std::size_t i=0;i<expanded.size();++i) expanded[i]=input.vertices[input.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(expanded.size()*sizeof(GrassVertex)),expanded.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto field=[&](const char* name,unsigned count,std::size_t offset) {
            const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,count,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location);
        };
        field("position",3,offsetof(GrassVertex,position)); field("normal",3,offsetof(GrassVertex,normal));
        field("texcoord0",2,offsetof(GrassVertex,uv)); field("weight",1,offsetof(GrassVertex,weights));
        glDrawArrays(GL_TRIANGLES,0,static_cast<GLsizei>(expanded.size()));
        AlphaBlendDrawState captured; GrassDrawMatrices pose; std::array<float,16> animation{};
        std::vector<std::uint32_t> selected,samplers; std::string diagnostic;
        require(captureAvatarAlphaBlendDrawState(observation,program,captured,pose,animation,selected,samplers,diagnostic),
            "physical rigid-eye scalar array and retained linked45 rows are observed under actual post-alpha shader");
        require(captured.avatarSkin.palette==input.state.avatarSkin.palette&&selected.size()==1&&selected[0]==texture&&samplers[0]==0,
            "each eye retains the prior alpha-program palette without uploading current eye-joint matrices"); ++retainedReads;
        captured.textureSwizzle=input.state.textureSwizzle;
        input.state=std::move(captured); input.pose=std::move(pose); input.animation=animation;
        for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(1,&texture); return input;
    }
    void rejectDisabled(const Eye& input,const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr)
    {
        std::array<GLuint,2> cubes{}; setup(light,pbr,nullptr,cubes); seed(input.state.avatarSkin.palette); const auto texture=bind(input,false);
        disable(static_cast<GLuint>(attribute(program,"weight")));
        AlphaBlendDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{}; std::vector<std::uint32_t> selected,samplers; std::string diagnostic;
        require(!captureAvatarAlphaBlendDrawState(observation,program,state,pose,animation,selected,samplers,diagnostic)&&!state.avatarSkin.enabled&&selected.empty(),
            "disabled generic eye weight remains unsupported by strict scalar-array observer in this stage");
        glDeleteTextures(1,&texture); glDeleteTextures(2,cubes.data());
    }
};
struct TargetApi
{
    decltype(&::glGetIntegerv) glGetIntegerv=&::glGetIntegerv;
    PFNGLDRAWBUFFERSPROC glDrawBuffers=gl::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers");
    decltype(&::glGetError) glGetError=&::glGetError;
};
// Ordinary generation can own a fourth source-only RGB16F emissive target.
// The native atlas still receives only the three consumer-sampled planes;
// these independent pixels never become native generation inputs.
struct SourceTargets:base::GlTargets
{
    SourceTargets(base::Oracle& owner,bool emissive):base::GlTargets(owner,true)
    {
        if(!emissive) return;
        count=4; glGenTextures(1,&colors[3]); glBindTexture(GL_TEXTURE_2D,colors[3]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGB16F,base::side,base::side,0,GL_RGB,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
        owner.api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT3,GL_TEXTURE_2D,colors[3],0);
        GLint format=0; glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&format);
        require(format==GL_RGB16F&&owner.api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
            "optional actual fourth RGB16F source plane shares the unchanged RGBA8/spec8/normal16/D24 atlas FBO");
    }
};
static void fourthZero(const base::Image& image)
{
    for(const auto& pixel:image.planes[3]) require(pixel==Pixel{{0,0,0,1}},
        "RGB16F source emissive is exactly zero RGB with implicit alpha1 after clear/deferred HAS_EMISSIVE output");
    ++fourthPhaseChecks;
}
static void fourthPreserved(const base::Image& before,const base::Image& after)
{
    require(before.planes[3]==after.planes[3],"source-only fourth RGB16F pixels are exactly preserved across narrowed eye/final-mask routing");
    ++fourthPhaseChecks;
}
static void mask(base::Oracle& deferred)
{
    deferred.program=deferred.maskProgram; deferred.api.glUseProgram(deferred.program);
    const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    deferred.matrix(deferred.api.glGetUniformLocation(deferred.program,"modelview_projection_matrix"),1,GL_TRUE,identity.data());
    const Pixel white{{1,1,1,1}}; deferred.vec4(deferred.api.glGetUniformLocation(deferred.program,"color"),1,white.data());
    glDrawBuffer(GL_COLOR_ATTACHMENT0); glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); glDepthFunc(GL_GREATER);
    std::array<ImpostorBillboardVertex,6> quad{}; constexpr std::array<std::array<float,2>,6> xy{{{{-1,-1}},{{1,-1}},{{1,1}},{{-1,-1}},{{1,1}},{{-1,1}}}};
    for(unsigned at=0;at<6;++at) quad[at].position={{xy[at][0],xy[at][1],impostorMaskClipZ}};
    deferred.vertices(quad,false); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE);
}
static base::Image sourceGenerate(base::Oracle& deferred,PostOracle& post,base::GlTargets& target,
    const std::vector<base::Fixture>& material,Eyes& invocations,bool classic=false,bool observe=true,bool seedFourth=false)
{
    target.bind();
    for(unsigned at=0;at<target.count;++at) { GLint selected=0; glGetIntegerv(GL_DRAW_BUFFER0+at,&selected);
        require(selected==static_cast<GLint>(GL_COLOR_ATTACHMENT0+at),"source deferred route includes each allocated RGB/spec/normal/optional emissive output exactly once"); }
    if(target.count==4) fourthZero(target.read());
    for(const auto& draw:material) deferred.draw(draw);
    base::Image fourthReference;
    if(target.count==4) {
        fourthReference=target.read(); fourthZero(fourthReference);
        if(seedFourth) {
            // Nonzero representable RGB detects an accidentally re-enabled
            // undefined alphaF output3; alpha1 is implicit in RGB16F storage.
            const Pixel sentinel{{.25f,.5f,.75f,1}};
            gl::entry<PFNGLCLEARBUFFERFVPROC>("glClearBufferfv")(GL_COLOR,3,sentinel.data());
            fourthReference=target.read();
            for(const auto& pixel:fourthReference.planes[3]) require(pixel==sentinel,"fourth-only sentinel is independently visible before both post invocations");
            ++fourthSentinelControls;
        }
    }
    const auto uploads=post.paletteUploads; post.seed(invocations[0][0].state.avatarSkin.palette);
    TargetApi api;
    for(auto& invocation:invocations) {
        std::array<GLuint,2> cubes{}; post.setup(alpha::lighting(classic),alpha::accepted::probe(),nullptr,cubes);
        GLint prior[4]={}; for(unsigned at=0;at<target.count;++at) glGetIntegerv(GL_DRAW_BUFFER0+at,&prior[at]);
        glFlush(); ImpostorAvatarDrawBufferScope scope;
        require(scope.begin(api)&&scope.readyForDraw(),"actual source post-eye scope narrows framebuffer routing to defined attachment0");
        for(unsigned at=0;at<target.count;++at) { GLint selected=0; glGetIntegerv(GL_DRAW_BUFFER0+at,&selected);
            require(selected==(at==0?GL_COLOR_ATTACHMENT0:GL_NONE),"corrected single-output eye fragment leaves specular/normal/optional emissive MRT unrouted"); }
        for(auto& input:invocation) { const auto captured=post.eyeDraw(input); if(observe) input=captured; }
        glFlush(); require(scope.end(api)&&!scope.active(),"physical post-eye scope restores exact prior source draw-buffer routing");
        for(unsigned at=0;at<target.count;++at) { GLint selected=0; glGetIntegerv(GL_DRAW_BUFFER0+at,&selected); require(selected==prior[at],"source MRT mapping restores before next generation stage"); }
        if(target.count==4) fourthPreserved(fourthReference,target.read());
        ++scopeRestores; glDeleteTextures(2,cubes.data());
    }
    require(post.paletteUploads==uploads+1,"one prior program palette seed survives both eyes and both physical invocations without per-eye uploads");
    mask(deferred); const auto result=target.read();
    if(target.count==4) {
        fourthPreserved(fourthReference,result);
        for(unsigned at=0;at<target.count;++at) { GLint selected=0; glGetIntegerv(GL_DRAW_BUFFER0+at,&selected);
            require(selected==(at==0?GL_COLOR_ATTACHMENT0:GL_NONE),"final alpha coverage mask leaves optional fourth emissive and other consumer planes unrouted"); }
    }
    return result;
}
static unsigned differences(const base::Image& first,const base::Image& second) { return impostor_blend_test::differences(first,second); }
static void pair(base::Oracle& deferred,PostOracle& post,ID3D12Device* device,ID3D12CommandQueue* queue,
    std::vector<base::Fixture> material,Eyes invocations,const char* label,bool classic=false,bool emissive=false)
{
    SourceTargets target(deferred,emissive); const auto expected=sourceGenerate(deferred,post,target,material,invocations,classic);
    const auto input=generation(material,invocations,classic); require(input.valid(),"captured physical post-alpha packets form a complete admitted native source generation");
    const auto actual=base::produce(device,queue,input,true); base::compareAtlas(actual.pixels,expected,label); ++pairs;
    if(emissive) ++fourthPairs;
    auto without=base::source(material); const auto deferredOnly=base::produce(device,queue,without);
    for(unsigned at=0;at<base::side*base::side;++at) {
        require(actual.pixels.planes[1][at]==deferredOnly.pixels.planes[1][at]&&actual.pixels.planes[2][at]==deferredOnly.pixels.planes[2][at],
            "corrected color0 eye scope preserves every native spec8/normal16 component through both post invocations");
    }
    require(differences(actual.pixels,deferredOnly.pixels)>0,"actual forward eye shader changes cache color or depth beyond deferred body generation");
    // Keep point-filter coordinates away from exact texel-boundary ties:
    // .17 at pixel(11,14) gives exactly U=.75 in the16px atlas. Legal
    // cross-API interpolation rounding can then choose adjacent texels.
    // This translation changes only the fixture, not shaders or bounds.
    auto quad=base::billboard(actual.image); quad.textureMatrix={{.79f,.13f,0,.1731f,-.07f,.83f,0,.2137f,0,0,1,0,0,0,0,1}};
    base::GlTargets terminal(deferred,false); terminal.bind(); deferred.terminalDraw(quad,target);
    base::compareTerminal(base::consume(device,queue,base::frame({quad}),true),terminal.read(),"completed body/post-eye native atlas is consumed independently by full source billboard terminal");
}
static void cases(base::Oracle& deferred,PostOracle& post,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    pair(deferred,post,device,queue,body(),eyes(),"actual enabled scalar0 eyes retain prior45 rows; corrected source MRT route and physical RGB7/7 repeat");
    pair(deferred,post,device,queue,body(),eyes(),"classic actual forward eye lighting stays within source RGBA8 cache precision",true);
    auto animated=eyes(); for(auto& invocation:animated) { invocation[0].animation[3]=.37f; invocation[1].animation[7]=-.21f; }
    pair(deferred,post,device,queue,body(),animated,"actual alpha texture matrix remains active on raw retained eye palette");
    auto local=eyes(); for(auto& invocation:local) for(auto& input:invocation) {
        input.state.hasLocalLights=true; input.state.localLights.position[1]={{.2f,.1f,-.7f,1}};
        input.state.localLights.direction[1]={{0,0,-1,0}}; input.state.localLights.attenuation[1]={{1,.9f,1,0}};
        input.state.localLights.diffuse[1]={{.3f,.5f,.2f,1}};
    }
    pair(deferred,post,device,queue,body(),local,"observed active hardware local-light slot survives RGBA8 post-eye cache generation");
    base::GlTargets correct(deferred,true),control(deferred,true); auto baseline=eyes(); const auto expected=sourceGenerate(deferred,post,correct,body(),baseline);
    auto wrong=eyes(); for(auto& invocation:wrong) for(auto& input:invocation) for(auto& vertex:input.vertices) vertex.weights[0]=.5f;
    weightControls+=differences(expected,sourceGenerate(deferred,post,control,body(),wrong));
    wrong=eyes(); for(auto& invocation:wrong) for(auto& input:invocation) { input.state.avatarSkin.palette[0][3]+=.35f; input.state.avatarSkin.palette[15][3]-=.27f; }
    paletteControls+=differences(expected,sourceGenerate(deferred,post,control,body(),wrong));
    auto shifted=animated; const auto shiftedImage=sourceGenerate(deferred,post,correct,body(),shifted);
    uvControls+=differences(expected,shiftedImage);
    localControls+=differences(expected,sourceGenerate(deferred,post,control,body(),local));
    auto boundary=eyes(); for(auto& invocation:boundary) for(auto& input:invocation) {
        input.state.minimumAlpha=.5f; input.image=frozen_pbr::texture(2110,{{.8f,.3f,.6f,std::nextafter(.5f,0.f)},{.8f,.3f,.6f,.5f},{.8f,.3f,.6f,1},{.8f,.3f,.6f,.1f}},2,2);
    }
    pair(deferred,post,device,queue,body(),boundary,"raw sampled alpha literal below/equal cutoff survives source cache blend and D24 mask");
    auto epsilon=boundary; for(auto& invocation:epsilon) for(auto& input:invocation) input.state.minimumAlpha-=1.f/512;
    const auto strict=sourceGenerate(deferred,post,correct,body(),boundary); cutoffControls+=differences(strict,sourceGenerate(deferred,post,control,body(),epsilon));
    auto blended=eyes(); for(auto& invocation:blended) for(auto& input:invocation) input.state.blendEnabled=true;
    pair(deferred,post,device,queue,body(),blended,"captured eye blend factors preserve chronological two-invocation RGBA8 rounding");
    auto rigid=base::Fixture(false,false,1); rigid.pose.modelViewProjection[10]=0; rigid.pose.modelViewProjection[11]=.3f;
    for(auto& vertex:rigid.vertices) { vertex.position[0]=vertex.position[0]*.2f+.65f; vertex.position[1]=vertex.position[1]*.2f+.65f; }
    rigid.image=frozen_pbr::texture(2111,{{.91f,.12f,.09f,1}});
    const std::vector<base::Fixture> fourMaterial{rigid,body()[0]};
    pair(deferred,post,device,queue,fourMaterial,eyes(),"actual optional RGB16F emissive source with deferred rigid eyes/body and two post-eye passes",false,true);
    pair(deferred,post,device,queue,body(),blended,"classic blended two-pass eyes preserve optional fourth RGB16F source",true,true);
    SourceTargets fourControl(deferred,true); auto fourEyes=eyes();
    // Seed before deferred as well: covered rigid/body samples must overwrite
    // emissive RGB with zero while uncovered samples retain the sentinel.
    fourControl.bind(); const Pixel emissiveSentinel{{.25f,.5f,.75f,1}};
    gl::entry<PFNGLCLEARBUFFERFVPROC>("glClearBufferfv")(GL_COLOR,3,emissiveSentinel.data());
    auto cropped=fourMaterial; for(auto& input:cropped) for(auto& vertex:input.vertices) {
        vertex.position[0]*=.75f; vertex.position[1]*=.75f;
    }
    for(const auto& input:cropped) deferred.draw(input);
    const auto overwritten=fourControl.read(); unsigned preserved=0;
    for(unsigned at=0;at<base::side*base::side;++at) {
        if(overwritten.depth[at]<1) { require(overwritten.planes[3][at]==Pixel{{0,0,0,1}},"actual deferred HAS_EMISSIVE body/rigid source overwrites nonzero RGB16F with zero only on covered samples"); ++fourthDeferredZeroPixels; }
        else { require(overwritten.planes[3][at]==emissiveSentinel,"uncovered optional fourth RGB16F sentinel survives deferred source rasterization"); ++preserved; }
    }
    require(fourthDeferredZeroPixels>0&&preserved>0,"deferred fourth-output sentinel control contains both written and untouched samples");
    const auto fourZero=sourceGenerate(deferred,post,fourControl,fourMaterial,fourEyes);
    unsigned visibleRigid=0,visibleBody=0;
    for(const auto& pixel:fourZero.planes[0]) { visibleRigid+=pixel[3]==1&&pixel[0]>.85f&&pixel[1]<.2f; visibleBody+=pixel[3]==1&&pixel[0]<.8f; }
    require(visibleRigid>0&&visibleBody>0,"fourth-output source fixture rasterizes independently visible deferred rigid-eye and body samples");
    fourEyes=eyes(); const auto fourSeeded=sourceGenerate(deferred,post,fourControl,fourMaterial,fourEyes,false,true,true);
    for(unsigned plane=0;plane<3;++plane) require(fourSeeded.planes[plane]==fourZero.planes[plane],"fourth-only post sentinel leaves all three consumer source planes exactly unchanged");
    require(fourSeeded.depth==fourZero.depth,"fourth-only post sentinel leaves original source D24 unchanged");
    const auto repeated=sourceGenerate(deferred,post,correct,body(),blended);
    // Negative execution controls intentionally have no publishable census.
    // Draw only invocation0, keeping the same source mask stage afterwards.
    control.bind(); for(const auto& input:body()) deferred.draw(input); post.seed(blended[0][0].state.avatarSkin.palette);
    std::array<GLuint,2> cubes{}; post.setup(alpha::lighting(),alpha::accepted::probe(),nullptr,cubes); TargetApi api;
    ImpostorAvatarDrawBufferScope onlyFirst; glFlush(); require(onlyFirst.begin(api),"controlled omitted-repeat source begins corrected MRT route");
    for(const auto& input:blended[0]) post.eyeDraw(input); glFlush(); require(onlyFirst.end(api),"controlled omitted-repeat source restores source MRT route");
    glDeleteTextures(2,cubes.data()); mask(deferred); repeatControls+=differences(repeated,control.read());
    require(weightControls>0&&paletteControls>0&&uvControls>0&&cutoffControls>0&&repeatControls>0&&localControls>0,
        "independent actual shader controls detect wrong scalar, refreshed palette, UV ignore, alpha epsilon, omitted repetition and omitted active local light");
    post.rejectDisabled(eyes()[0][0],alpha::lighting(),alpha::accepted::probe());
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const auto original=generation(body(),eyes()); NativeImpostorAtlas retry; const auto clean=base::accepted::info->GetNumStoredMessages();
    for(unsigned mode=0;mode<4;++mode) {
        auto bad=original;
        if(mode==0) bad.avatarPost[1].avatar={};
        else if(mode==1) bad.avatarPost[0].directionalShadowPermutation=true;
        else if(mode==2) bad.avatarPost[0].shadows=std::make_shared<DirectionalShadowRenderer>();
        else { bad.avatarPost[0].directionalShadowPermutation=true; bad.avatarPost[0].shadows=std::make_shared<DirectionalShadowRenderer>(); }
        require(retry.create(device,queue,bad)==E_INVALIDARG&&!retry.image().valid()&&!retry.readbackCommands()&&
            base::accepted::info->GetNumStoredMessages()==clean,"missing repeat or unfenced directional source fails native generation before allocation and stays retryable");
    }
    const auto begin=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(retry.create(device,queue,original)),"same atlas owner accepts corrected complete retained-eye generation");
    base::samplerSpans.emplace_back(begin,base::accepted::info->GetNumStoredMessages());
    const auto start=base::accepted::info->GetNumStoredMessages(); require(SUCCEEDED(retry.record()),"corrected atlas records deferred+both post sources on one producer list");
    base::clearSpans.emplace_back(start,base::accepted::info->GetNumStoredMessages());
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(retry.submit()),"hold shared atlas producer fence across all post eye resource owners");
    require(retry.ready()==E_PENDING&&!retry.image().valid(),"recorded post eyes do not publish atlas before authoritative producer retirement");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(retry.wait(30000))&&retry.image().valid(),"entire corrected generation retires under one real producer fence");
    const auto soleFrame=[&]() { auto isolated=base::produce(device,queue,generation(body(),eyes())); return base::frame({base::billboard(isolated.image)}); };
    auto frame=soleFrame(); (void)base::consume(device,queue,std::move(frame),true);
    // Preserve the old default recorder target contract and strict mismatch
    // preflight independently from integrated atlas publication.
    const auto& pass=original.avatarPost[0]; AlphaBlendSceneRecorder main,atlas;
    const auto created=base::accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(main.create(device,pass.avatar,pass.view,pass.lighting,nullptr,nullptr,&pass.pbr))&&
        SUCCEEDED(atlas.create(device,pass.avatar,pass.view,pass.lighting,nullptr,nullptr,&pass.pbr,nullptr,nullptr,AlphaBlendTargetScope::ImpostorAvatarAlpha)),
        "ordinary default HDR/D32 and explicit RGBA8/D24 alpha scopes create distinct exact target contracts");
    base::samplerSpans.emplace_back(created,base::accepted::info->GetNumStoredMessages());
    TerrainPipelineConfig config; TerrainTargetSet targets; require(SUCCEEDED(targets.prepare(device,config,base::side,base::side,DXGI_FORMAT_D24_UNORM_S8_UINT)),"source-format typed target preflight fixture");
    frozen_pbr::Target ordinary; ordinary.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"scope mismatch checks use one same-device direct list");
    const auto before=base::accepted::info->GetNumStoredMessages();
    require(main.record(commands.list(),targets.resource(0),targets.depth(),base::side,base::side)==E_INVALIDARG&&!main.recorded()&&
        atlas.record(commands.list(),ordinary.color.Get(),ordinary.depth.Get(),base::side,base::side)==E_INVALIDARG&&!atlas.recorded()&&
        atlas.record(commands.list(),targets.resource(0),targets.resource(0),base::side,base::side)==E_INVALIDARG&&!atlas.recorded()&&
        atlas.recordRange(commands.list(),targets.resource(0),targets.depth(),base::side,base::side,2,1)==E_INVALIDARG&&!atlas.recorded()&&
        base::accepted::info->GetNumStoredMessages()==before,"main scope rejects cache formats and cache scope rejects FP16/D32 before uploads or commands");
    const auto clears=base::accepted::info->GetNumStoredMessages(); ordinary.clear(commands.list(),{{0,0,0,0}},false);
    require(SUCCEEDED(targets.reserve(commands.fence(),commands.recordingValue())),"corrected post cache target remains reserved through real direct-list completion");
    const auto rtv=targets.rtv(0),dsv=targets.dsv(); const Pixel zero{};
    commands.list()->ClearRenderTargetView(rtv,zero.data(),0,nullptr); commands.list()->ClearDepthStencilView(dsv,D3D12_CLEAR_FLAG_DEPTH,1,0,0,nullptr);
    base::clearSpans.emplace_back(clears,base::accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(main.record(commands.list(),ordinary.color.Get(),ordinary.depth.Get(),base::side,base::side))&&
        SUCCEEDED(atlas.record(commands.list(),targets.resource(0),targets.depth(),base::side,base::side))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"default main alpha recorder retries correct HDR/D32 after incompatible cache refusal");
}
}

#include "firedodo_native_impostor_post_shadow_test.h"
#include "firedodo_native_impostor_shadow_budget_test.h"
#include "firedodo_native_impostor_post_contact_test.h"
#include "firedodo_impostor_post_ghost_regression_test.h"

int main(int argc,char** argv)
{
    using namespace impostor_post_test; cpu(); shadow_budget_fixture::cpu(); contact_fixture::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"isolated post-eye suite accepts CPU-only flag only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"post-eye actual native debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"post-eye hardware DXGI");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"post-eye adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"post-eye producer uses actual hardware"); Com<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"unfiltered bounded post-eye diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"post-eye shared direct producer queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; base::Oracle deferred; PostOracle post;
    redundantRigidPostGhost(deferred,post,device.Get(),queue.Get());
    cases(deferred,post,device.Get(),queue.Get()); admission(device.Get(),queue.Get());
    shadow_fixture::cases(deferred,device.Get(),queue.Get()); shadow_budget_fixture::gpu(deferred,device.Get(),queue.Get()); contact_fixture::cases(deferred,device.Get(),queue.Get()); base::validateDebug();
    std::cout<<"[PASS] Native impostor POST EYES CPU="<<cpuChecks<<" completeAtlasPairs="<<pairs<<" retainedRaw45Reads="<<retainedReads
        <<" scopeRestores="<<scopeRestores<<" wrongScalar="<<weightControls<<" refreshedPalette="<<paletteControls<<" activeUV="<<uvControls
        <<" fourthRGB16FPairs="<<fourthPairs<<" fourthPhaseChecks="<<fourthPhaseChecks<<" fourthSentinelControls="<<fourthSentinelControls<<" fourthDeferredZeroPixels="<<fourthDeferredZeroPixels
        <<" alphaEpsilon="<<cutoffControls<<" omittedRepeat="<<repeatControls<<" activeLocalLight="<<localControls
        <<" originalMaterialBounds=.0041/.00006 originalD24Steps=2 GLAtlasUploadsToNative=0 genericDisabledWeightSupport=0 shadowPermutationSupport=classic-owned-same-list attachmentCoverageClaim=0 liveCollectorClaim=0"<<std::endl;
    return 0;
}
