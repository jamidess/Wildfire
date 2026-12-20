// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual fullbrightShinyV/F is the independent forward material oracle.
// The native fixture never imports a GL-rendered scene image.
#define NOMINMAX
// Include the unchanged Bloom owner before the inherited fixture's global
// extent, preserving its standalone source and /W4 shadowing policy.
#include "../firedodo_native_bloom_scene.h"
#include "../firedodo_native_resolved_scene_queue.h"
#pragma push_macro("main")
#undef main
#define main fullbrightShinyUnusedSimpleMain
#include "firedodo_native_simple_shiny_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_fullbright_shiny_scene.h"
#include "../firedodo_native_glow_scene.h"

namespace fullbright_shiny_test {
namespace accepted=legacy_ssr_test;
namespace spatial=legacy_spatial_test;
namespace simple=simple_shiny_test;
namespace common=mesh_spatial_test;
namespace frozen=firedodo_native_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Pixel=common::Pixel; using Pixels=common::Image; using Image=frozen_pbr::Image; using Data=pbr_spatial_test::Data;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,shaderPairs=0,images=0,activeDefault=0,activeLocal=0,wrongClamp=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture: simple::Fixture {
    FullbrightShinyDrawState state;
    explicit Fixture(unsigned shine=191,bool skin=false,unsigned phase=0):simple::Fixture(shine,skin,false,phase) { state.colorWriteMask=15; state.blendEnabled=false; }
    FullbrightShinyDrawSource draw(Id id=94101) const { FullbrightShinyDrawSource result; result.geometry=source(id); result.state=state; return result; }
};
static FullbrightShinySnapshot snapshot(const std::vector<Fixture>& inputs) {
    std::vector<FullbrightShinyDrawSource> draws; for(std::size_t i=0;i<inputs.size();++i) draws.push_back(inputs[i].draw(94101+i));
    FullbrightShinySnapshot result; require(result.capture({801,1,94120,1},draws.data(),draws.size())==GrassCheck::Ready,
        "actual fullbright shiny snapshot owns vertex bytes, independent raw texture alpha, UV animation and complete draw state"); return result;
}
static GrassFrameView view(const std::vector<Fixture>& inputs) { GrassFrameView result; result.width=result.height=side;
    for(const auto& input:inputs) result.matrices.push_back(input.pose); return result; }
static void cpu() {
    for(unsigned shine:{0u,63u,127u,191u}) for(bool weighted:{false,true}) { Fixture f(shine,weighted,1); auto owned=snapshot({f}); const auto imageHash=owned.geometry().textures()[0].revision;
        f=Fixture{}; check(owned.ready()&&owned.geometry().vertices()[0].color[3]==shine&&owned.geometry().draws()[0].skinned==weighted&&
            owned.geometry().draws()[0].textureMatrix[3]==.5f&&owned.geometry().textures()[0].revision==imageHash&&owned.states()[0].colorWriteMask==15,
            "actual shiny0/63/127/191, animation/weighted bytes/material and captured mask survive source destruction"); }
    FullbrightShinyDrawState state; check(state.valid()&&state.colorWriteMask==7,"source postdeferred RGB-only state preserves destination alpha by default");
    for(unsigned kind=0;kind<6;++kind) { state={}; if(kind==0) state.depthFunction=0xDEAD; else if(kind==1) state.cullFace=0xDEAD;
        else if(kind==2) state.frontFace=0xDEAD; else if(kind==3) state.colorWriteMask=16; else if(kind==4) state.blendSource=0xDEAD; else state.textureSwizzle[0]=0xDEAD;
        check(!state.valid(),"unsupported raw GL depth/cull/frontface/mask/blend/swizzle source state rejects before native packet construction"); }
    Fixture source; const auto draw=source.draw(); FullbrightShinySnapshot owned; require(owned.capture({801,1,94120,1},&draw,1)==GrassCheck::Ready,"owned valid packet before malformed recapture");
    auto bad=draw; bad.state.depthFunction=0xDEAD; check(owned.capture({801,1,94120,1},&bad,1)!=GrassCheck::Ready&&!owned.ready(),"malformed recapture clears old fullbright shiny generation atomically");
    FullbrightShinySceneRecorder fresh; check(!fresh.ready()&&!fresh.recorded()&&fresh.drawCount()==0&&fresh.reflectionDrawCount()==0,"fresh native fullbright shiny recorder publishes no success metadata");
    std::cout<<"[PASS] Fullbright shiny CPU source/state/ownership checks="<<cpuChecks<<std::endl;
}
struct Stock:spatial::Stock {
    std::array<GLuint,4> fullPrograms{};
    PFNGLVERTEXATTRIBIPOINTERPROC integerPointer=gl::entry<PFNGLVERTEXATTRIBIPOINTERPROC>("glVertexAttribIPointer");
    static std::string prefixFullbright() {
        auto result=alpha_ssr_test::Stock::prefix(); const std::string original="#define MAX_JOINTS_PER_MESH_OBJECT 2";
        const auto at=result.find(original); require(at!=std::string::npos,"private fullbright source uses exact actual viewer110 joint compile bound");
        result.replace(at,original.size(),"#define MAX_JOINTS_PER_MESH_OBJECT 110"); return result;
    }
    Stock() {
        // pipeline.cpp allocates the actual post-deferred screen as RGBA16F.
        // Match that destination conversion, retaining untouched RGBA32F probe
        // observations and raw material/cube inputs at the original bounds.
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glBindTexture(GL_TEXTURE_2D,outputs[0]);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
            "actual viewer RGBA16F fullbright destination plus independent raw32 probe observations");
        for(unsigned kind=0;kind<4;++kind) { const bool weighted=(kind&1)!=0,indexed=(kind&2)!=0; const auto current=api.glCreateProgram(); fullPrograms[kind]=current;
            const auto prefix=prefixFullbright(),vertex=prefix+(weighted?"#define HAS_SKIN 1\n":"");
            attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile(indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl"));
            if(weighted) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
            for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl","class1/environment/srgbF.glsl",
                "class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsV.glsl","class1/deferred/fullbrightShinyV.glsl"}) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile(file));
            const auto fragment=prefix+"#define FRAGMENT_SHADER 1\n";
            for(const char* file:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl",
                "class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsF.glsl","class1/deferred/deferredUtil.glsl",
                "class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"}) attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile(file));
            const std::string lookup=indexed?"#define HAS_DIFFUSE_LOOKUP 1\nflat in int vary_texture_index;uniform sampler2D tex0,tex1;vec4 diffuseLookup(vec2 uv){if(vary_texture_index==0)return texture(tex0,uv);else if(vary_texture_index==1)return texture(tex1,uv);return vec4(1,0,1,1);}\n":"";
            // Only an observation wrapper is injected. The positive-byte
            // source always writes legacyenv; unused gloss/ambient are never
            // observed. In particular env0 is not claimed as a defined GL F.
            const auto observer=fragment+lookup+"#define main fullbrightSourceMain\n#define sampleReflectionProbesLegacy observeFullbrightProbe\n"+
                alpha_ssr_test::sourceFile("class3/deferred/fullbrightShinyF.glsl")+R"(
#undef main
#undef sampleReflectionProbesLegacy
vec3 observedLegacy;vec4 observedContract;
void sampleReflectionProbesLegacy(inout vec3,inout vec3,inout vec3,vec2,vec3,vec3,float,float,bool,vec3);
void observeFullbrightProbe(inout vec3 ambient,inout vec3 glossy,inout vec3 legacy,vec2 tc,vec3 pos,vec3 normal,float gloss,float env,bool transparent,vec3 amblit){
sampleReflectionProbesLegacy(ambient,glossy,legacy,tc,pos,normal,gloss,env,transparent,amblit);observedLegacy=legacy;observedContract=vec4(tc,gloss,env);}
out vec4 oracleLegacy,oracleContract,oraclePosition;
void main(){fullbrightSourceMain();oracleLegacy=vec4(observedLegacy,1);oracleContract=observedContract;oraclePosition=vec4(vary_position,1);}
)";
            attach(current,GL_FRAGMENT_SHADER,observer); for(unsigned role=0;role<4;++role) outputLocation(current,role,std::array<const char*,4>{{"frag_color","oracleLegacy","oracleContract","oraclePosition"}}[role]);
            api.glLinkProgram(current); GLint valid=0; api.glGetProgramiv(current,GL_LINK_STATUS,&valid); if(!valid) { char log[16384]={}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); std::cerr<<log; }
            require(valid!=0,"complete unchanged fullbrightShinyV/F indexed/static/weighted links actual original atmosphere/probe/SSR helpers");
            const auto block=api.glGetUniformBlockIndex(current,"ReflectionProbes"); api.glUniformBlockBinding(current,block,0);
        }
    }
    Result draw(const Fixture& input,const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot& pbr,const accepted::History& history,bool indexed=true,bool cubeSnapshot=false,
        std::size_t paletteUploadCount=(std::numeric_limits<std::size_t>::max)()) {
        require(input.vertices[0].color[3]>0,"full unchanged GL F oracle is limited to source-defined positive legacyenv writes");
        program=fullPrograms[(input.rigged?1u:0u)+(indexed?2u:0u)]; auto p=accepted::parameters(pbr); p.poisson=poisson;
        std::array<GLuint,2> cubes{},histories{}; configure(light,pbr,history,p,cubes,histories,cubeSnapshot);
        auto mvp=input.pose.modelViewProjection; for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,mvp.data());
        matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c]; api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(input.rigged) { const auto count=paletteUploadCount==(std::numeric_limits<std::size_t>::max)()?input.pose.skin.joints.size():paletteUploadCount;
            require(count<=input.pose.skin.joints.size(),"actual GL prefix palette upload is bounded by its complete captured effective state");
            if(count) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(count),GL_FALSE,input.pose.skin.joints[0].data()); }
        std::array<GLuint,2> textures{}; glGenTextures(2,textures.data()); for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            const auto& mip=input.image.mips[0]; std::vector<float> values(mip.width*mip.height*4); std::memcpy(values.data(),mip.bytes.data(),mip.bytes.size());
            if(role==0&&indexed) for(unsigned at=0;at<values.size();at+=4) { values[at]=.91f; values[at+1]=.07f; values[at+2]=.23f; }
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,values.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
            std::array<GLint,4> selectors{}; for(unsigned c=0;c<4;++c) selectors[c]=static_cast<GLint>(input.state.textureSwizzle[c]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,selectors.data());
            api.glUniform1i(api.glGetUniformLocation(program,indexed?(role?"tex1":"tex0"):"diffuseMap"),indexed?role:0); }
        struct Vertex { GrassVertex source; std::int32_t texture=1; }; std::array<Vertex,6> vertices;
        for(unsigned i=0;i<6;++i) vertices[i].source=input.vertices[input.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) { const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        bind("position",3,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,position)); bind("normal",3,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,normal));
        bind("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,uv)); bind("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,source)+offsetof(GrassVertex,color));
        bind("weight4",4,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,weights)); const auto texture=attribute(program,"texture_index");
        if(texture>=0) { enable(texture); integerPointer(texture,1,GL_INT,sizeof(Vertex),reinterpret_cast<const void*>(offsetof(Vertex,texture))); enabled.push_back(texture); }
        renderState(); glDrawArrays(GL_TRIANGLES,0,6); const auto result=read(); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer);
        glDeleteTextures(2,textures.data()); glDeleteTextures(2,cubes.data()); glDeleteTextures(2,histories.data()); return result;
    }
    ~Stock() { api.glUseProgram(0); program=0; for(auto p:fullPrograms) api.glDeleteProgram(p); }
};
static Image render(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,TerrainPbrLightingSnapshot pbr,
    const PbrProbeSnapshot* supplied=nullptr,Pixel background={{0,0,0,0}},bool occluder=false) {
    auto captured=snapshot(inputs); auto camera=view(inputs); auto local=supplied?*supplied:PbrProbeSnapshot{}; FullbrightShinySceneRecorder recorder; std::string diagnostic;
    const auto begin=accepted::info->GetNumStoredMessages(); const auto hr=recorder.create(device,captured,camera,&diagnostic,&pbr,supplied?&local:nullptr);
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<"Fullbright shiny create "<<diagnostic<<std::endl;
    unsigned reflected=0,weighted=0; for(const auto& input:inputs) { reflected+=input.vertices[0].color[3]>0; weighted+=input.rigged; }
    require(SUCCEEDED(hr)&&recorder.ready()&&recorder.frame()==801&&recorder.drawCount()==inputs.size()&&recorder.fullbrightCount()==inputs.size()&&
        recorder.riggedCount()==weighted&&recorder.reflectionDrawCount()==reflected&&recorder.spatialProbesEnabled()==(supplied!=nullptr),
        "successful dedicated fullbright shiny owns source generation and exact reflection/weighted/spatial telemetry");
    captured.clear(); camera={}; inputs.clear(); pbr={}; local.clear();
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"fullbright shiny native target/caller list");
    const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),background,occluder); accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    const auto before=accepted::info->GetNumStoredMessages(); require(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&
        !recorder.recorded()&&accepted::info->GetNumStoredMessages()==before,"empty fullbright shiny range rejects before uploads/commands and corrected retry");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&recorder.recorded(),"actual static/weighted fullbright shiny draw consumes owned authoring inputs after all caller sources clear");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"immutable native fullbright shiny list generation refuses duplicate replay");
    ++images; return alpha_ssr_test::retiredReadback(device,queue,target,commands);
}
static Pixel base(const Fixture& input,unsigned x,unsigned y) {
    auto raw=frozen::legacySample(input.image,{{(x+.5f)/side+input.animation[3],1-(y+.5f)/side+input.animation[7]}}); Pixel sampled{};
    for(unsigned c=0;c<4;++c) { const auto selector=input.state.textureSwizzle[c]; sampled[c]=selector==0?0:(selector==1?1:raw[selector-6403]); }
    Pixel result{{0,0,0,1}}; for(unsigned c=0;c<3;++c) result[c]=frozen_pbr::linear(sampled[c]*input.vertices[0].color[c]/255.f); return result;
}
static frozen::LegacyVertexOracle geometry(const Fixture& input) {
    auto adapter=simple::scalarFixture(input); for(unsigned i=0;i<4;++i) adapter.vertices[i].weights=input.vertices[i].weights;
    return frozen::legacyVertexOracle(adapter,input.pose,input.rigged);
}
static Pixel legacyTerminal(const Fixture& input,unsigned x,unsigned y,const Pixel& environment) {
    auto color=base(input,x,y); const auto vertex=geometry(input); const auto point=frozen::legacyPixelCoordinates(vertex,x,y);
    // This private scalar observes only the exact fullbrightF legacy blend,
    // not the opaque MATERIAL/default lighting terminal or any PBR helper.
    // For these full-screen fixtures, eye position is affine in authoring UV.
    const auto clip=frozen::legacyMultiply(input.pose.modelView,{{2*point.first[0]-1,2*point.first[1]-1,input.vertices[0].position[2],1}});
    const auto eye=frozen::legacyUnit({{clip[0],clip[1],clip[2]}}); const auto normal=vertex.normal;
    const float env=input.vertices[0].color[3]/255.f; float fresnel=1+frozen::legacyDot(eye,normal); fresnel=(std::min)(1.f,fresnel*fresnel+env);
    for(unsigned c=0;c<3;++c) color[c]=(std::max)(0.f,color[c]*(1-env)+environment[c]*.5f*(env*fresnel)*env); return color;
}
static Pixel capturedBlend(Pixel source,Pixel background,const FullbrightShinyDrawState& state) {
    if(state.blendEnabled) { AlphaBlendDrawState equivalent; equivalent.blendSource=state.blendSource; equivalent.blendDestination=state.blendDestination;
        equivalent.alphaBlendSource=state.alphaBlendSource; equivalent.alphaBlendDestination=state.alphaBlendDestination;
        equivalent.blendEquationRgb=state.blendEquationRgb; equivalent.blendEquationAlpha=state.blendEquationAlpha; source=particle_alpha_test::blend(source,background,equivalent); }
    for(unsigned c=0;c<4;++c) if(!(state.colorWriteMask&(1u<<c))) source[c]=background[c]; return source;
}
static void compare(const Image& actual,const Fixture& input,const Stock::Result& reference,const char* label,Pixel background={{0,0,0,0}},bool occluder=false) {
    const auto vertex=geometry(input);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x; auto expected=capturedBlend(reference.terminal.pixels[at],background,input.state);
        const auto point=frozen::legacyPixelCoordinates(vertex,x,y); if(occluder&&x<side/2) expected=background;
        for(unsigned c=0;c<4;++c) { if(!std::isfinite(actual.pixels[at][c])||std::fabs(actual.pixels[at][c]-expected[c])>.002f)
            std::cerr<<label<<" pixel="<<at<<" c="<<c<<" native="<<actual.pixels[at][c]<<" GL="<<expected[c]<<std::endl;
            frozen_pbr::close(actual.pixels[at][c],expected[c],"complete unchanged fullbrightShinyV/F and captured target RGB/alpha state at original forward .002 bound",.002f); }
        frozen_pbr::close(actual.depth[at],occluder&&x<side/2?.2f:(input.state.depthWrite?point.second:1.f),"actual fullbright shiny depth/captured write/opaque occlusion retains original D32 .000001 bound",.000001f);
        require(reference.terminal.pixels[at][3]==1&&reference.environment[1][at][0]==0&&reference.environment[1][at][1]==0&&reference.environment[1][at][2]==0&&
            std::fabs(reference.environment[1][at][3]-input.vertices[0].color[3]/255.f)<.000001f,"actual unchanged source passes tc0/gloss0/env-byte to legacy provider and exports fragment alpha1");
    }
    ++shaderPairs; std::cout<<"[PASS] Fullbright shiny "<<label<<std::endl;
}
static void defaults(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; auto pbr=accepted::probe(controls,true); auto history=accepted::history(device,queue,.345f,true);
    stock.spatial=nullptr;
    for(bool weighted:{false,true}) for(unsigned shiny:{63u,127u,191u}) { const Fixture input(shiny,weighted,weighted?1u:0u); const auto light=accepted::lighting();
        const auto indexed=stock.draw(input,light,pbr,history),nonindexed=stock.draw(input,light,pbr,history,false);
        for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<4;++c) require(std::fabs(indexed.terminal.pixels[at][c]-nonindexed.terminal.pixels[at][c])<.000003f,
            "complete source indexed unit1 with decoy0 agrees with actual nonindexed fullbrightShinyV/F");
        const auto actual=render(device,queue,{input},pbr); compare(actual,input,indexed,"actual low/medium/high static/weighted indexed/nonindexed source and animated raw texture alpha");
        auto dull=input; for(auto& vertex:dull.vertices) vertex.color[3]=0; const auto original=render(device,queue,{dull},pbr);
        const auto changes=spatial::differences(actual,original); require(changes>0,"each actual nonzero fullbright shiny byte and geometry adds decisive default legacy reflection"); activeDefault+=changes;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c)
            frozen_pbr::close(original.pixels[y*side+x][c],base(dull,x,y)[c],"source-defined native zero-env fullbright base has texture alpha ignored and full alpha1",.002f);
        // The actual utility cannot sample history at source tc0/gloss0. A
        // cube-snapshot toggle therefore leaves full source color unchanged.
        const auto stopped=stock.draw(input,light,pbr,history,true,true); require(stopped.terminal.pixels==indexed.terminal.pixels,
            "actual fullbright legacy provider SSR enabled/cube-snapshot disabled remain identical at gloss0/tc0");
    }
    const Fixture input(191,true,1); auto light=accepted::lighting(); const auto initial=stock.draw(input,light,pbr,history); const auto native=render(device,queue,{input},pbr);
    for(unsigned kind=0;kind<3;++kind) { auto changed=light; if(kind==0) { changed.sunlight={{12,.01f,9}}; changed.ambient={{.9f,.03f,.7f}}; changed.preExposure=8; }
        else if(kind==1) { changed.classicMode=1; changed.skySunlightScale=9; changed.skyAmbientScale=.125f; }
        else { changed.blueDensity={{.3f,.2f,.4f}}; changed.hazeDensity=.7f; changed.densityMultiplier=.02f; changed.cloudShadow=.8f; }
        const auto reference=stock.draw(input,changed,pbr,history); require(reference.terminal.pixels==initial.terminal.pixels,"complete source fullbright shiny ignores sunlight/ambient/classic/exposure/fog calculations in its final color");
        compare(native,input,reference,"actual source fullbright terminal has no scene-exposure/classic scale/sun/fog dependence"); }
    auto mipOnly=pbr; auto mips=pbr.radiance.mips(); for(float& value:mips[1].rgba) value=7;
    require(mipOnly.radiance.capture(801,1,94201,1,std::move(mips))==WaterProbeCheck::Ready,"owned differing upper glossy mip negative control");
    require(native.pixels==render(device,queue,{input},mipOnly).pixels,"fullbright shiny perfect env remains mip0 when unused glossy mip1 changes");
    controls.radiance={{30,26,20}}; auto hdr=accepted::probe(controls,false); const Fixture high(191); const auto reference=stock.draw(high,light,hdr,history); const auto actual=render(device,queue,{high},hdr);
    compare(actual,high,reference,"actual fullbright shiny HDR perfect-env stays uncapped above10");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x; auto capped=reference.environment[0][at]; for(unsigned c=0;c<3;++c) capped[c]=(std::min)(10.f,capped[c]);
        const auto wrong=legacyTerminal(high,x,y,capped); for(unsigned c=0;c<3;++c) { require(reference.environment[0][at][c]>10,"actual stock legacyenv remains raw HDR above glossy cap");
            wrongClamp+=std::fabs(wrong[c]-reference.terminal.pixels[at][c])>.002f; } }
    require(wrongClamp>0,"wrong glossy cap10 changes actual fullbright shiny terminal beyond original forward bound");
    auto swizzled=high; swizzled.state.textureSwizzle={{6405,6403,6404,0}};
    compare(render(device,queue,{swizzled},pbr),swizzled,stock.draw(swizzled,light,pbr,history),"actual captured swizzle with forced texture alpha0 still outputs full source alpha1");
    // Nonuniform two-joint normals/eye geometry are independently computed by
    // actual fullbrightShinyV's transformed endpoint, not a +Z shortcut.
    Fixture scaled(127,true,1); scaled.pose.skin.joints={{{.8f,0,0,0,0,1.1f,0,0,0,0,1.3f,0}},{{1.2f,0,0,0,0,.9f,0,0,0,0,.7f,0}}};
    scaled.pose.modelViewProjection[0]=1/1.1f; scaled.pose.modelViewProjection[5]=1/.95f; for(auto& vertex:scaled.vertices) vertex.normal={{.3f,.4f,.8660254f}};
    compare(render(device,queue,{scaled},pbr),scaled,stock.draw(scaled,light,pbr,history),"actual nonuniform weighted endpoint normal, eye position and animated texture source");
    Fixture complete(191,true,1); complete.pose.skin.joints.assign(110,frozen::legacyJointIdentity());
    complete.pose.skin.joints[0]={{.75f,0,0,-.2f,0,1.2f,0,.3f,0,0,.8f,-.1f}};
    complete.pose.skin.joints[109]={{1.25f,0,0,.2f,0,.8f,0,-.3f,0,0,1.2f,.1f}};
    for(auto& vertex:complete.vertices) vertex.weights={{200.5f,-.5f,0,0}};
    const auto full=stock.draw(complete,light,pbr,history); compare(render(device,queue,{complete},pbr),complete,full,
        "actual global110 palette, active index109 and negative-to0 clamp preserve pre-clamp fractional weights");
    // Simulate the viewer uploading a short prefix on this SAME real linked
    // program. The previous GL tail remains live; a CPU/avatar two-joint cache
    // cannot represent this shader's effective state.
    auto effective=complete; effective.pose.skin.joints[0]={{.85f,0,0,-.12f,0,1.1f,0,.18f,0,0,.9f,-.04f}};
    stock.palette(stock.api.glGetUniformLocation(stock.program,"matrixPalette"),2,GL_FALSE,effective.pose.skin.joints[0].data());
    for(unsigned i=0;i<110;++i) { std::array<float,12> linkedJoint{}; const auto name="matrixPalette["+std::to_string(i)+"]"; const auto location=stock.api.glGetUniformLocation(stock.program,name.c_str());
        require(location>=0,"actual fullbright linked global110 effective palette entry is observable"); stock.uniform(stock.program,location,linkedJoint.data()); effective.pose.skin.joints[i]=skinJointFromOpenGL(linkedJoint); }
    require(effective.pose.skin.joints[109]==complete.pose.skin.joints[109]&&effective.pose.skin.joints[0]!=complete.pose.skin.joints[0],
        "actual two-entry GL upload changes head and preserves active previously uploaded tail109 exactly");
    effective.pose.modelViewProjection[0]=1/1.05f; effective.pose.modelViewProjection[3]=-.04f/1.05f;
    effective.pose.modelViewProjection[5]=1/.95f; effective.pose.modelViewProjection[7]=.06f/.95f;
    compare(render(device,queue,{effective},pbr),effective,stock.draw(effective,light,pbr,history,true,false,0),
        "native effective110 palette after actual short GL upload preserves active uniform tail and source geometry/material");
    // Two differently authored materials and skin paths share one immutable
    // index/vertex bank. The second global index span and its own descriptor,
    // palette and constant offsets must select the nearer weighted result.
    Fixture distant(63,false,0); for(auto& vertex:distant.vertices) vertex.position[2]=.6f;
    Fixture nearer(127,true,1); nearer.image=frozen_pbr::texture(94301,{{.37f,.13f,.79f,0},{.71f,.23f,.41f,.1f},{.19f,.67f,.31f,.9f},{.53f,.29f,.61f,1}},2,2);
    const auto combined=render(device,queue,{distant,nearer},pbr),single=render(device,queue,{nearer},pbr);
    require(combined.pixels==single.pixels&&combined.depth==single.depth,"actual static plus weighted fullbright shiny packet switches nonzero global firstIndex, texture, skin and constant offsets without altering nearer result");
    compare(combined,nearer,stock.draw(nearer,light,pbr,history),"actual mixed static/weighted two-material global index bank matches whole source shader of depth winner");
    std::cout<<"[PASS] Fullbright shiny default activeChannels="<<activeDefault<<" wrong glossy cap terminalChannels="<<wrongClamp<<std::endl;
}
static void locals(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.influences.resize(2); data.volume.influences[1].index[3]=1; data.volume.influences[1].sphere={{0,0,-1,4}};
    auto packet=data.capture(); const auto pbr=spatial::defaultProbe(data); auto history=accepted::history(device,queue,.345f); const auto light=accepted::lighting(); stock.spatial=&data;
    for(bool weighted:{false,true}) for(unsigned shiny:{63u,127u,191u}) { const Fixture input(shiny,weighted,1); const auto reference=stock.draw(input,light,pbr,history);
        const auto actual=render(device,queue,{input},pbr,&packet); compare(actual,input,reference,"actual local perfect-env low/medium/high static/weighted no PBR glossy/SSR gate");
        const auto changes=spatial::differences(actual,render(device,queue,{input},pbr)); require(changes>0,"each low/medium/high static/weighted source has actual local reflection beyond default"); activeLocal+=changes;
    }
    for(unsigned kind:{3u,6u,11u}) { Data selected; selected.volume=spatial_alpha_test::scenario(kind); selected.directional=kind==11; auto owned=selected.capture(); stock.spatial=&selected;
        const Fixture input(127,true,1); const auto matching=spatial::defaultProbe(selected); compare(render(device,queue,{input},matching,&owned),input,stock.draw(input,light,matching,history),
            "actual rotated box/priority/bucket/environment-basis selection remains source fullbright legacy mip0"); }
    Data empty; empty.volume.influences.resize(1); auto owned=empty.capture(); stock.spatial=&empty; const Fixture input(191); const auto matching=spatial::defaultProbe(empty);
    compare(render(device,queue,{input},matching,&owned),input,stock.draw(input,light,matching,history),"actual explicit empty local bank uses owned default perfect env");
    stock.spatial=nullptr; compare(render(device,queue,{input},matching),input,stock.draw(input,light,matching,history),"actual probe level0 keeps class3 default reflection and needs no local packet");
    std::cout<<"[PASS] Fullbright shiny decisive local channels="<<activeLocal<<std::endl;
}
static void states(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pbr=accepted::probe(); const auto light=accepted::lighting(); auto history=accepted::history(device,queue,.345f); stock.spatial=nullptr;
    const Pixel background{{.1f,.2f,.3f,.8f}};
    // Source reflection channels may be HDR30, so use a low shiny byte for
    // arbitrary normal/state cases and keep the fixed original .002 bound.
    for(unsigned kind=0;kind<5;++kind) { Fixture input(63,true,1); input.state.blendEnabled=true;
        if(kind==0) input.state.colorWriteMask=7; else if(kind==1) input.state.colorWriteMask=5; else if(kind==2) input.state.colorWriteMask=0;
        else if(kind==3) { input.state.depthWrite=false; input.state.colorWriteMask=7; }
        else { input.state.blendSource=1; input.state.blendDestination=1; input.state.alphaBlendSource=1; input.state.alphaBlendDestination=1; input.state.blendEquationRgb=0x800B; }
        compare(render(device,queue,{input},pbr,nullptr,background),input,stock.draw(input,light,pbr,history),"actual captured RGB/partial/zero color mask, blend equations/separate alpha and depth writes",background);
    }
    Fixture occluded(127,true,1); occluded.state.colorWriteMask=7; compare(render(device,queue,{occluded},pbr,nullptr,background,true),occluded,
        stock.draw(occluded,light,pbr,history),"postdeferred fullbright shiny respects preceding actual native opaque D32 and preserves masked target alpha",background,true);
    Fixture cull(63); cull.state.cullFace=0x0404;
    const auto removed=render(device,queue,{cull},pbr,nullptr,background); for(unsigned at=0;at<side*side;++at) {
        for(unsigned c=0;c<4;++c) frozen_pbr::close(removed.pixels[at][c],background[c],"captured GL front cull removes actual source triangles",.002f);
        require(removed.depth[at]==1,"culled fullbright shiny does not write D32"); }
    cull.state.cullEnabled=false; compare(render(device,queue,{cull},pbr,nullptr,background),cull,stock.draw(cull,light,pbr,history),"captured cull disable restores exact source shader geometry",background);
    cull.state.cullEnabled=true; cull.state.cullFace=0x0405; cull.state.frontFace=0x0900;
    const auto reversed=render(device,queue,{cull},pbr,nullptr,background); require(reversed.pixels==removed.pixels&&reversed.depth==removed.depth,"captured GL CW front definition and BACK cull preserve exact winding semantics");
    std::cout<<"[PASS] Fullbright shiny source shader alpha1 is distinct from captured RGB-only framebuffer alpha preservation; blend/depth/cull/frontface state exact"<<std::endl;
}
static void admission(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    const Fixture input(191,true,1); const auto captured=snapshot({input}); const auto camera=view({input}); auto pbr=accepted::probe(); Data data; auto local=data.capture(); auto stale=local;
    require(stale.capture(data.ambient(802),data.defaultRadiance(802),data.localRadiance(802),3)==PbrProbeCheck::Ready,"valid stale fullbright shiny local packet control");
    FullbrightShinySceneRecorder recorder;
    const auto reject=[&](const TerrainPbrLightingSnapshot* cube,const PbrProbeSnapshot* probes,const GrassFrameView& used) {
        const auto before=accepted::info->GetNumStoredMessages(); require(recorder.create(device,captured,used,nullptr,cube,probes)==E_INVALIDARG&&
            !recorder.ready()&&!recorder.recorded()&&recorder.drawCount()==0&&recorder.reflectionDrawCount()==0&&recorder.riggedCount()==0&&
            !recorder.spatialProbesEnabled()&&accepted::info->GetNumStoredMessages()==before,"malformed class3 fullbright shiny probe/frame/extent/palette policy rejects before resource allocation and success telemetry"); };
    reject(nullptr,nullptr,camera); auto disabled=pbr; disabled.probesEnabled=false; reject(&disabled,nullptr,camera);
    auto old=pbr; old.frame=802; reject(&old,nullptr,camera); reject(&pbr,&stale,camera); const PbrProbeSnapshot absent; reject(&pbr,&absent,camera);
    auto bad=camera; bad.width=0; reject(&pbr,nullptr,bad); bad=camera; bad.matrices[0].skin.joints.clear(); reject(&pbr,nullptr,bad);
    bad=camera; bad.matrices[0].modelView[0]=std::numeric_limits<float>::quiet_NaN(); reject(&pbr,nullptr,bad);
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(recorder.create(device,captured,camera,nullptr,&pbr,&local))&&recorder.ready()&&recorder.spatialProbesEnabled()&&
        recorder.riggedReflectionDrawCount()==1&&recorder.spatialReflectionDrawCount()==1&&recorder.riggedSpatialReflectionDrawCount()==1,
        "same corrected fullbright shiny owner accepts complete static/weighted source default/local packet after all atomic preflight rejects"); accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages());
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"strict fullbright shiny canonical list");
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> foreignQueue; require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&foreignQueue))),"fullbright shiny foreign queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,foreignQueue.Get()))&&SUCCEEDED(other.begin()),"fullbright shiny foreign direct list");
    const auto before=accepted::info->GetNumStoredMessages();
    require(recorder.record(other.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!recorder.recorded()&&
        recorder.record(commands.list(),target.color.Get(),target.color.Get(),side,side)==E_INVALIDARG&&!recorder.recorded()&&
        recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side-1,side)==E_INVALIDARG&&!recorder.recorded()&&
        recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,1,1)==E_INVALIDARG&&!recorder.recorded()&&
        accepted::info->GetNumStoredMessages()==before,"foreign list, same color/depth target, wrong extent and out-of-range immutable draws reject before upload/commands");
    const std::array<ID3D12Resource*,5> sources{{recorder.materialResourceAt(0),recorder.defaultRadianceResource(),recorder.localRadianceResource(),recorder.irradianceResource(),recorder.probeVolumeResource()}};
    for(auto* source:sources) { require(source!=nullptr,"strict actual owned source alias candidate exists"); const auto count=accepted::info->GetNumStoredMessages();
        require(recorder.record(commands.list(),source,target.depth.Get(),side,side)==E_INVALIDARG&&!recorder.recorded()&&
            recorder.record(commands.list(),target.color.Get(),source,side,side)==E_INVALIDARG&&!recorder.recorded()&&accepted::info->GetNumStoredMessages()==count,
            "owned fullbright material/default/local/irradiance/volume cannot become writable native targets; source alias/shape policy is atomic"); }
    stock.spatial=&data; auto history=accepted::history(device,queue,.345f); const auto reference=stock.draw(input,accepted::lighting(),pbr,history);
    local.clear(); stale.clear(); pbr={}; data.volume.influences.clear(); const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{0,0,0,0}},false); accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&recorder.recorded(),"same source/alias-rejected fullbright shiny owner replays corrected owned inputs on canonical target/list");
    compare(alpha_ssr_test::retiredReadback(device,queue,target,commands),input,reference,"strict corrected fullbright shiny replay preserves actual GL result after caller probe source destruction"); stock.spatial=nullptr;
    // A missing legacy direct-light LUT is irrelevant to this exact fullbright
    // source. Its dedicated API must not inherit opaque MATERIAL LUT demand.
    pbr=accepted::probe(); pbr.legacyLightFunc={}; (void)render(device,queue,{input},pbr);
    std::cout<<"[PASS] Fullbright shiny strict source/state/palette/class3/default/local/device/list/target/range policy, corrected immutable retry and unused-LUT independence"<<std::endl;
}
static void sceneQueue(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; auto pbr=accepted::probe(controls,false); const auto light=accepted::lighting(); stock.spatial=nullptr;
    auto opaqueAuthor=simple::Fixture(0); for(auto& vertex:opaqueAuthor.vertices) vertex.position[2]=.9f; opaqueAuthor.image=frozen_pbr::texture(94501,{{0,0,0,1}});
    const auto opaque=simple::produce(device,queue,opaqueAuthor,pbr); opaqueAuthor=simple::Fixture{};
    // The first native producer fence has retired. The typed G-buffer owner
    // is a borrowed GPU input, retained with its lit layer through fence two.
    CloudCommandContext prep; require(SUCCEEDED(prep.create(device,queue))&&SUCCEEDED(prep.begin()),"whole-frame fullbright shiny native preparation list");
    TerrainLightingDiagnosticFrame opaqueLight; const auto lightingBegin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(simple::record(opaqueLight,device,prep.list(),opaque,light,&pbr,nullptr,nullptr,false)),"actual black lateSimple opaque geometry before forward fullbright shiny");
    accepted::samplers.emplace_back(lightingBegin,accepted::info->GetNumStoredMessages()); TerrainLitSceneInput lit; LitSceneLayerSet geometryLayers;
    require(lit.bind(opaqueLight,opaque.native)&&geometryLayers.add(lit),"actual borrowed native opaque depth/material/lit-color layer");
    std::array<frozen_pbr::Target,4> skies; std::array<ID3D12Resource*,4> skyPlanes{}; const auto clear=accepted::info->GetNumStoredMessages();
    for(unsigned i=0;i<4;++i) { skies[i].create(device); skies[i].clear(prep.list(),{{0,0,0,0}},false); skies[i].forReadback(prep.list()); skyPlanes[i]=skies[i].color.Get(); }
    CloudOutputSnapshot sky; require(SUCCEEDED(sky.create(device,skyPlanes.data(),4))&&SUCCEEDED(sky.record(prep.list(),skyPlanes.data(),4)),"whole-frame owned native zero sky source");
    SpecialSceneInput special(opaque.native.frame(),{side,side}); require(special.add(SpecialSourceKind::SkyHaze,sky,801,{side,side}),"exact current typed sky generation");
    frozen_pbr::Target water; water.create(device); const Pixel waterColor{{.25f,.5f,.75f,.5f}}; water.clear(prep.list(),waterColor,false);
    const D3D12_RECT hole={0,0,side/2,side}; const Pixel uncovered{{.91f,.07f,.23f,0}};
    prep.list()->ClearRenderTargetView(water.rtv->GetCPUDescriptorHandleForHeapStart(),uncovered.data(),1,&hole); water.forReadback(prep.list());
    accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages()); require(SUCCEEDED(prep.submit())&&SUCCEEDED(prep.wait(30000)),"native opaque/sky/water first-stage resources retire before actual scene consumer");
    auto history=accepted::history(device,queue,.345f); Fixture full(191,true,1); full.state.colorWriteMask=15;
    const auto reference=stock.draw(full,light,pbr,history); auto owned=snapshot({full}); auto camera=view({full}); FullbrightShinySceneRecorder shiny;
    const auto shinyBegin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(shiny.create(device,owned,camera,nullptr,&pbr)),"actual whole-frame forward fullbright shiny owner"); accepted::samplers.emplace_back(shinyBegin,accepted::info->GetNumStoredMessages());
    // Controlled alpha-write state discriminates moving the new stage after
    // the stock glow zero seed/addition. Default live capture remains mask7.
    auto glowVertices=full.vertices; for(auto& vertex:glowVertices) vertex.color[3]=128; auto glowTexture=frozen_pbr::texture(94521,{{.1f,.2f,.3f,1}});
    GlowDrawSource glowSource; glowSource.geometry.resource=94522; glowSource.geometry.revision=1; glowSource.geometry.vertices=glowVertices.data(); glowSource.geometry.vertexCount=4;
    glowSource.geometry.indices=full.indices.data(); glowSource.geometry.indexCount=6; glowSource.geometry.texture=&glowTexture; glowSource.geometry.skinned=true;
    glowSource.state.colorWriteMask=8; glowSource.state.raster.cullMode=AlphaBlendCullMode::None; glowSource.state.raster.depthWrite=false;
    GlowSnapshot glowPacket; require(glowPacket.capture({801,1,94523,1},&glowSource,1)==GrassCheck::Ready,"actual native opaque glow after fullbright shiny");
    GlowSceneRecorder glow; const auto glowBegin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(glow.create(device,glowPacket,camera)),"actual independently owned alpha-only opaque glow stage"); accepted::samplers.emplace_back(glowBegin,accepted::info->GetNumStoredMessages());
    auto postVertices=full.vertices; for(auto& vertex:postVertices) { vertex.position[2]=.2f; vertex.color={{255,255,255,255}}; }
    auto postImage=frozen_pbr::texture(94531,{{.2f,.4f,.6f,.4f}}); AlphaBlendDrawSource postSource; postSource.geometry.resource=94532; postSource.geometry.revision=1;
    postSource.geometry.vertices=postVertices.data(); postSource.geometry.vertexCount=4; postSource.geometry.indices=full.indices.data(); postSource.geometry.indexCount=6; postSource.geometry.texture=&postImage;
    postSource.state.fullbright=true; postSource.state.depthWrite=false; postSource.state.cullMode=AlphaBlendCullMode::None;
    AlphaBlendSnapshot postPacket; require(postPacket.capture({801,1,94533,1},&postSource,1)==GrassCheck::Ready,"actual post-water fullbright alpha source");
    auto postLight=light; postLight.preExposure=1;
    auto postCamera=frozen::legacyView(); postCamera.matrices[0].modelView[11]=-1.7f; AlphaBlendSceneRecorder post;
    const auto postBegin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(post.create(device,postPacket,postCamera,postLight)),"actual unchanged post-water alpha owner"); accepted::samplers.emplace_back(postBegin,accepted::info->GetNumStoredMessages());
    BloomParameters settings; settings.enabled=false; settings.noise=false; BloomSceneRecorder bloom; require(SUCCEEDED(bloom.create(device,801,{side,side},settings)),"actual disabled bloom preserves existing postprocess pipeline without invented optical formula");
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue scene; const auto queueBegin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(timeline.create(device,queue))&&SUCCEEDED(scene.create(device,timeline,resolver,{{side,side},{side,side}},1)),"actual Submission/ResolvedSceneQueue/CloudSceneRing fullbright shiny path");
    accepted::samplers.emplace_back(queueBegin,accepted::info->GetNumStoredMessages()); ResolvedSceneSubmission ticket;
    const auto begin=[&](AlphaSceneRecording* candidate) { return scene.begin(special,geometryLayers,ticket,false,water.color.Get(),nullptr,nullptr,&post,&bloom,&glow,nullptr,nullptr,nullptr,nullptr,candidate); };
    FullbrightShinySceneRecorder notReady,wrongDevice,wrongExtent,wrongFrame;
    const auto invalidBegin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(wrongDevice.create(foreign,owned,camera,nullptr,&pbr)),"independently valid foreign fullbright shiny generation");
    auto wide=camera; wide.width=side+1; require(SUCCEEDED(wrongExtent.create(device,owned,wide,nullptr,&pbr)),"independently valid wrong-extent fullbright shiny generation");
    auto later=pbr; later.frame=802; require(later.radiance.capture(802,1,94541,1,pbr.radiance.mips())==WaterProbeCheck::Ready&&later.irradiance.capture(802,1,94542,1,pbr.irradiance.mips())==WaterProbeCheck::Ready,
        "owned later-frame probe generation for valid mismatch control"); const auto authored=full.draw(); FullbrightShinySnapshot laterPacket;
    require(laterPacket.capture({802,1,94543,1},&authored,1)==GrassCheck::Ready&&SUCCEEDED(wrongFrame.create(device,laterPacket,camera,nullptr,&later)),"independently valid later-frame fullbright shiny owner");
    accepted::samplers.emplace_back(invalidBegin,accepted::info->GetNumStoredMessages());
    for(auto* invalid:std::array<AlphaSceneRecording*,6>{{&notReady,&wrongDevice,&wrongExtent,&wrongFrame,&post,&glow}}) { const auto before=accepted::info->GetNumStoredMessages();
        require(begin(invalid)==E_INVALIDARG&&!scene.poisoned()&&scene.inFlight()==0&&!shiny.recorded()&&!post.recorded()&&!glow.recorded()&&!bloom.recorded()&&
            accepted::info->GetNumStoredMessages()==before,"whole queue rejects unready/wrong device/frame/extent and aliased alpha/glow shiny stages before reservations/commands"); }
    const auto consumerBegin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(begin(&shiny))&&shiny.recorded()&&glow.recorded()&&post.recorded()&&bloom.recorded()&&
        ticket.typed&&ticket.coverage==(Sky|Opaque|Water|Alpha),"corrected full queue records geometry then shiny before glow/haze/water/post alpha/bloom with exact typed coverage");
    accepted::clears.emplace_back(consumerBegin,accepted::info->GetNumStoredMessages()); accepted::samplers.emplace_back(consumerBegin,accepted::info->GetNumStoredMessages());
    ResolvedSceneRecording recording; require(SUCCEEDED(scene.recording(ticket,recording))&&recording.valid(),"actual same-generation resolved fullbright shiny output");
    frozen::meshBarrier(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    CloudReadback color,depth; require(SUCCEEDED(color.create(device,recording.finalColor,side,side))&&SUCCEEDED(color.record(recording.commands,recording.finalColor))&&
        SUCCEEDED(depth.create(device,recording.depth,side,side))&&SUCCEEDED(depth.record(recording.commands,recording.depth)),"actual integrated resolved HDR/D32 readbacks");
    frozen::meshBarrier(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    owned.clear(); camera={}; laterPacket.clear(); later={}; pbr={}; glowPacket.clear(); postPacket.clear(); postCamera={};
    glowVertices={}; postVertices={}; glowTexture={}; postImage={}; glowSource={}; postSource={};
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(scene.submit(ticket)),
        "second whole-frame consumer fence holds native fullbright shiny and all independently owned forward inputs");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(scene.wait(ticket,30000)),"borrowed opaque/target GPU owners and all recorders remain alive while destroyed authoring inputs retire through fence two");
    const Pixel postColor{{frozen_pbr::linear(.2f),frozen_pbr::linear(.4f),frozen_pbr::linear(.6f),.4f}}; unsigned misplaced=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x;
        // postSource authoring was destroyed above; use original captured
        // default fullbright alpha factor policy, which is not shader math.
        AlphaBlendDrawState alpha; Pixel expected=x<side/2?reference.terminal.pixels[at]:waterColor; expected[3]=x<side/2?128.f/255:0; expected=particle_alpha_test::blend(postColor,expected,alpha);
        Pixel actual{}; float actualDepth=0; require(SUCCEEDED(color.copyRgbaPixel(x,y,actual))&&SUCCEEDED(depth.copyR32fPixel(x,y,actualDepth)),"integrated fullbright shiny resolved pixel/depth");
        for(unsigned c=0;c<4;++c) frozen_pbr::close(actual[c],expected[c],"actual queue order geometry/shiny/glow zero seed+addition/covered-water clear/post alpha/disabled bloom/resolve",.002f);
        frozen_pbr::close(actualDepth,.4f,"actual fullbright shiny depth survives water color/alpha-only glow/post no-write",.000001f);
        misplaced+=x>=side/2&&std::fabs(reference.terminal.pixels[at][0]-waterColor[0])>.002f;
        require(std::fabs(expected[3]-(x<side/2?.6f:0))>.002f||x>=side/2,"moving alpha-writing fullbright shiny after glow would overwrite the independently observed glow energy");
    }
    require(misplaced>0,"actual source fullbright reflection after water would change covered native RGB beyond original bound");
    require(SUCCEEDED(scene.release(ticket))&&scene.inFlight()==0,"actual whole-frame ownership release follows authoritative scene fence");
    std::cout<<"[PASS] Actual queue: geometry -> fullbright shiny -> glow alpha zero/addition -> water covered glow suppression -> post alpha -> disabled bloom -> resolve; original RGBA/D32 bounds, wrong-stage controls and two fences"<<std::endl;
}
}
int main(int argc,char** argv) {
    fullbright_shiny_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"fullbright shiny suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"fullbright shiny actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"fullbright shiny DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 desc{};
        require(SUCCEEDED(adapter->GetDesc1(&desc)),"fullbright shiny hardware metadata"); if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"fullbright shiny requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered fullbright shiny retained diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"fullbright shiny actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"fullbright shiny foreign canonical device");
    spatial_alpha_test::gl_oracle::Context context; fullbright_shiny_test::Stock stock;
    fullbright_shiny_test::defaults(stock,device.Get(),queue.Get()); fullbright_shiny_test::locals(stock,device.Get(),queue.Get()); fullbright_shiny_test::states(stock,device.Get(),queue.Get());
    fullbright_shiny_test::admission(stock,device.Get(),foreign.Get(),queue.Get()); fullbright_shiny_test::sceneQueue(stock,device.Get(),foreign.Get(),queue.Get()); legacy_ssr_test::validateDebug();
    std::cout<<"[PASS] Native fullbright shiny CPU="<<fullbright_shiny_test::cpuChecks<<" actualFullbrightVFPairs="<<fullbright_shiny_test::shaderPairs<<" nativeImages="<<fullbright_shiny_test::images
        <<" activeDefault="<<fullbright_shiny_test::activeDefault<<" activeLocal="<<fullbright_shiny_test::activeLocal<<" wrongClamp="<<fullbright_shiny_test::wrongClamp
        <<" originalForwardBound=.002 originalD32Bound=.000001 GLsceneImageUploadsToNative=0 inventedSSRHistoryBinding=0 PBRorOpaqueTerminalClaim=0"<<std::endl; return 0;
}
