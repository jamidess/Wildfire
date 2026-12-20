// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Ordinary opaque SIMPLE shiny: actual diffuseV/F and the source-extracted
// soften legacy branch observe independently owned native typed producers.
#pragma push_macro("main")
#undef main
#define main simpleShinyUnusedSpatialMain
#include "firedodo_native_legacy_spatial_probe_test.cpp"
#undef main
#pragma pop_macro("main")

namespace simple_shiny_test {
namespace accepted=legacy_ssr_test;
namespace spatial=legacy_spatial_test;
namespace common=mesh_spatial_test;
namespace frozen=firedodo_native_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Scene=common::Scene; using Pixels=common::Image; using Pixel=common::Pixel; using History=ssr_test::History; using Data=pbr_spatial_test::Data;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,geometryPairs=0,terminalPairs=0,scalarPairs=0,activeProbe=0,activeSsr=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture {
    std::array<GrassVertex,4> vertices{}; std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot image; GrassDrawMatrices pose; std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    bool rigged=false,masked=false;
    explicit Fixture(unsigned shine=191,bool skin=false,bool mask=false,unsigned phase=0):rigged(skin),masked(mask) {
        const auto authored=frozen::legacyFixture(); pose=frozen::legacyMatrices(); pose.modelView[11]=-1.7f;
        for(unsigned i=0;i<4;++i) { vertices[i].position=authored.vertices[i].position; vertices[i].normal={{0,0,1}}; vertices[i].uv=authored.vertices[i].uv[0];
            vertices[i].color={{153,204,89,static_cast<std::uint8_t>(shine)}}; vertices[i].weights={{.25f,1.75f,0,0}}; }
        if(skin) { const auto joints=accepted::joints(); pose.skin.joints.assign(joints.begin(),joints.end()); pose.modelViewProjection[10]=-.5f; pose.modelViewProjection[11]=-.25f; }
        animation[3]=phase?.5f:0; animation[7]=phase?.5f:0;
        image=frozen_pbr::texture(93100,{{.15f,.31f,.47f,0},{.73f,.19f,.37f,.1f},{.21f,.59f,.43f,.9f},{.66f,.41f,.17f,1}},2,2);
    }
    GrassDrawSource source(Id resource=93101) const {
        GrassDrawSource result; result.resource=resource; result.revision=1; result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size(); result.texture=&image; result.textureMatrix=animation; result.skinned=rigged; result.alphaCutoff=.25f; return result;
    }
    GrassSnapshot capture() const { const auto draw=source(); GrassSnapshot result;
        require(result.capture({801,1,93102,1},&draw,1)==GrassCheck::Ready,"actual complete opaque SIMPLE source owns image/UV/vertex shiny bytes and weighted geometry"); return result; }
};
static void cpu() {
    for(unsigned shine:{0u,63u,127u,191u}) for(bool skin:{false,true}) { Fixture f(shine,skin,false,1); auto packet=f.capture(); auto pose=f.pose; f=Fixture{};
        check(packet.ready()&&packet.vertices()[0].color[3]==shine&&packet.draws()[0].skinned==skin&&packet.draws()[0].textureMatrix[3]==.5f&&
            (!skin||pose.skin.joints.size()==2),"actual llface shiny quantization0/63/127/191, animation and weighted palette survive producer destruction"); }
    TerrainLightingDiagnosticFrame fresh; check(!fresh.simpleLegacyShinyEnabled()&&!fresh.valid(),"fresh Simple shiny consumer exposes no successful telemetry");
    std::cout<<"[PASS] Simple shiny CPU source/quantization/ownership checks="<<cpuChecks<<std::endl;
}
static Scene produce(ID3D12Device* device,ID3D12CommandQueue* queue,const Fixture& f,const TerrainPbrLightingSnapshot& pbr) {
    Scene result; result.pbr=pbr; result.simple=true; auto source=f.capture(); auto camera=frozen::legacyView(); camera.matrices[0]=f.pose;
    auto config=frozen::legacyConfig(CloudTargetLayout::ViewerHDR); GrassRenderer renderer; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,f.masked?TexturedMeshMode::AlphaMask:TexturedMeshMode::OpaqueSimple)),"actual static/weighted SIMPLE geometry producer");
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(source,camera)),"actual SIMPLE material/depth raster preserves captured shader source");
    common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages()); TerrainOutputSnapshot output; require(SUCCEEDED(renderer.snapshot(output)),"actual typed SIMPLE MRT ownership");
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,renderer.output(role),side,side))&&SUCCEEDED(reads[role].record(renderer.readbackCommands(),renderer.output(role))),"actual SIMPLE four material planes readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"actual SIMPLE D32 readback");
    source.clear(); camera={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"first SIMPLE producer fence retains texture/UV/weighted source after caller destruction");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x;
        for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result.planes[role][at])),"all actual Simple G-buffer fields observed independently");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"all actual Simple source depth observed"); }
    Frame frame; frame.number=801; frame.reset=Reset::FirstFrame; TerrainSceneFrameOwner owner; TerrainSceneInput adopted;
    require(owner.adopt(std::move(output),frame,{side,side},adopted,Opaque|(f.masked?Alpha:0u)),"actual SIMPLE coverage/depth and typed output ownership");
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result.native.record(device,commands.list(),adopted))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual Simple deferred copies remain independent of expired geometry/frame producers"); return result;
}
static std::string extract(const std::string& source,const char* first,const char* after) {
    const auto begin=source.find(first),end=source.find(after,begin); require(begin!=std::string::npos&&end!=std::string::npos&&end>begin,"exact unchanged soften source extraction delimiters"); return source.substr(begin,end-begin);
}
struct Stock:spatial::Stock {
    std::array<GLuint,4> geometryPrograms{}; GLuint softenProgram=0;
    PFNGLVERTEXATTRIBIPOINTERPROC integerPointer=gl::entry<PFNGLVERTEXATTRIBIPOINTERPROC>("glVertexAttribIPointer");
    static std::string prefixSimple() { return alpha_ssr_test::Stock::prefix()+"#define HAS_EMISSIVE 1\n#define HAS_SSAO 1\n"; }
    void link(GLuint current,const char* label) { api.glLinkProgram(current); GLint valid=0; api.glGetProgramiv(current,GL_LINK_STATUS,&valid);
        if(!valid) { char log[16384]={}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); std::cerr<<log; } require(valid!=0,label); }
    Stock() {
        for(unsigned kind=0;kind<4;++kind) { const bool skin=(kind&1)!=0,indexed=(kind&2)!=0; const auto current=api.glCreateProgram(); geometryPrograms[kind]=current;
            const auto prefix=prefixSimple()+(skin?"#define HAS_SKIN 1\n":"");
            attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile(indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl"));
            if(skin) attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
            attach(current,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/diffuseV.glsl"));
            attach(current,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/deferredUtil.glsl"));
            attach(current,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
            const std::string lookup=indexed?"flat in int vary_texture_index;uniform sampler2D tex0,tex1;vec4 diffuseLookup(vec2 uv){if(vary_texture_index==0)return texture(tex0,uv);else if(vary_texture_index==1)return texture(tex1,uv);return vec4(1,0,1,1);}\n":"";
            attach(current,GL_FRAGMENT_SHADER,prefix+lookup+alpha_ssr_test::sourceFile(indexed?"class1/deferred/diffuseIndexedF.glsl":"class1/deferred/diffuseF.glsl"));
            outputLocation(current,0,"frag_data"); link(current,"actual complete unchanged diffuseV/F indexed/nonindexed/static/weighted geometry shader links"); }
        softenProgram=api.glCreateProgram(); const auto prefix=prefixSimple(); attach(softenProgram,GL_VERTEX_SHADER,"#version 420 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}");
        for(const char* name:{"class1/deferred/globalF.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsVarsF.glsl","class1/windlight/atmosphericsHelpersF.glsl",
            "class1/windlight/gammaF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsF.glsl","class1/environment/waterFogF.glsl",
            "class1/deferred/deferredUtil.glsl","class3/deferred/screenSpaceReflUtil.glsl","class3/deferred/reflectionProbeF.glsl"})
            attach(softenProgram,GL_FRAGMENT_SHADER,prefix+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(name));
        const auto soften=alpha_ssr_test::sourceFile("class3/deferred/softenLightF.glsl");
        const auto adjustment=extract(soften,"void adjustIrradiance(","// <FS:Firedodo> Volumetric Light Shafts");
        const auto legacy=extract(soften,"        // legacy shaders are still writng sRGB to gbuffer","        // <FS:Firedodo> Subsurface Scattering (SSS) for Legacy");
        const auto scale=extract(soften,"    float final_scale = 1;","    // <FS:Firedodo> Volumetric Light Shafts");
        const auto fragment=prefix+R"(
uniform sampler2D oracleDiffuse,oracleSpecular,oracleNormal,oraclePosition,lightFunc;uniform vec2 screen_res;
uniform vec3 sun_dir;uniform mat3 ssao_effect_mat;uniform float ssao_irradiance_scale,ssao_irradiance_max;
uniform float sourceShadow,sourceAo;uniform int classic_mode,use_specular_occlusion;
void calcAtmosphericVarsLinear(vec3,vec3,vec3,out vec3,out vec3,out vec3,out vec3);
void sampleReflectionProbesLegacy(inout vec3,inout vec3,inout vec3,vec2,vec3,vec3,float,float,bool,vec3);
vec3 srgb_to_linear(vec3);vec3 linear_to_srgb(vec3);
void calcHalfVectors(vec3,vec3,vec3,out vec3,out vec3,out float,out float,out float,out float,out float);
void applyGlossEnv(inout vec3,vec3,vec4,vec3,vec3);void applyLegacyEnv(inout vec3,vec3,vec4,vec3,vec3,float);
vec3 observedIrr,observedGloss,observedLegacy;
void observeLegacyReflection(inout vec3 irr,inout vec3 glossy,inout vec3 legacy,vec2 tc,vec3 pos,vec3 n,float gloss,float env,bool transparent,vec3 ambient){
sampleReflectionProbesLegacy(irr,glossy,legacy,tc,pos,n,gloss,env,transparent,ambient);observedIrr=irr;observedGloss=glossy;observedLegacy=legacy;}
out vec4 frag_color,oracleIrradiance,oracleGloss,oracleLegacy;
)"+adjustment+R"(
void main(){ivec2 pixel=ivec2(gl_FragCoord.xy);vec2 tc=gl_FragCoord.xy/screen_res;vec4 baseColor=texelFetch(oracleDiffuse,pixel,0),spec=texelFetch(oracleSpecular,pixel,0);
GBufferInfo gb;vec4 n=texelFetch(oracleNormal,pixel,0);gb.normal=n.xyz;float envIntensity=n.w;vec4 pos=texelFetch(oraclePosition,pixel,0);vec3 light_dir=sun_dir;
vec3 sunlit,amblit,additive,atten;calcAtmosphericVarsLinear(pos.xyz,gb.normal,light_dir,sunlit,amblit,additive,atten);
if(classic_mode>0)sunlit*=1.35;vec3 sunlit_linear=sunlit,amblit_linear=amblit;float scol=sourceShadow,ambocc=sourceAo;vec3 ssgi_bounce=vec3(0),color=vec3(0);
#define sampleReflectionProbesLegacy observeLegacyReflection
)"+legacy+R"(
#undef sampleReflectionProbesLegacy
)"+scale+R"(
frag_color=vec4(clamp(color*final_scale,vec3(0),vec3(65504)),0);oracleIrradiance=vec4(observedIrr,0);oracleGloss=vec4(observedGloss,0);oracleLegacy=vec4(observedLegacy,0);}
)";
        attach(softenProgram,GL_FRAGMENT_SHADER,fragment); for(unsigned role=0;role<4;++role) outputLocation(softenProgram,role,std::array<const char*,4>{{"frag_color","oracleIrradiance","oracleGloss","oracleLegacy"}}[role]);
        link(softenProgram,"actual source-extracted soften legacy terminal links unchanged atmosphere/sRGB/deferred/probe/SSR helpers");
        const auto block=api.glGetUniformBlockIndex(softenProgram,"ReflectionProbes"); api.glUniformBlockBinding(softenProgram,block,0);
    }
    std::array<Pixels,4> geometry(const Fixture& input,bool indexed) {
        program=geometryPrograms[(input.rigged?1u:0u)+(indexed?2u:0u)]; api.glUseProgram(program);
        auto mvp=input.pose.modelViewProjection; for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,mvp.data());
        matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(input.rigged) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(input.pose.skin.joints.size()),GL_FALSE,input.pose.skin.joints[0].data());
        std::array<GLuint,2> textures{}; glGenTextures(2,textures.data()); for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            const auto& mip=input.image.mips[0]; std::vector<float> pixels(mip.width*mip.height*4); std::memcpy(pixels.data(),mip.bytes.data(),mip.bytes.size());
            if(role==0&&indexed) for(unsigned at=0;at<pixels.size();at+=4) { pixels[at]=.91f; pixels[at+1]=.07f; pixels[at+2]=.23f; }
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,pixels.data()); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
            api.glUniform1i(api.glGetUniformLocation(program,indexed?(role?"tex1":"tex0"):"diffuseMap"),indexed?role:0); }
        // Nonindexed uses its actual diffuseMap at unit0. Indexed selects unit1
        // through the unchanged indexedTextureV and injected driver lookup.
        struct Vertex { GrassVertex source; std::int32_t texture=1; }; std::array<Vertex,6> vertices;
        for(unsigned i=0;i<6;++i) vertices[i].source=input.vertices[input.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) {
            const auto location=attribute(program,name); if(location<0) return; enable(location); pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        bind("position",3,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,position)); bind("normal",3,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,normal));
        bind("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,uv)); bind("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,source)+offsetof(GrassVertex,color));
        bind("weight4",4,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(GrassVertex,weights)); const auto texture=attribute(program,"texture_index");
        if(texture>=0) { enable(texture); integerPointer(texture,1,GL_INT,sizeof(Vertex),reinterpret_cast<const void*>(offsetof(Vertex,texture))); enabled.push_back(texture); }
        renderState(); glDrawArrays(GL_TRIANGLES,0,6); const auto result=read(); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(2,textures.data());
        return {{result.terminal.pixels,result.environment[0],result.environment[1],result.environment[2]}};
    }
    Result terminal(const Scene& scene,const TerrainLightingParameters& light,const History& history,const SsrParameters& p,const frozen::LegacyLightingFixture& controls,
        bool disableSsr=true) {
        program=softenProgram; std::array<GLuint,2> cubes{},historyTextures{}; configure(light,scene.pbr,history,p,cubes,historyTextures,disableSsr);
        f("sourceShadow",controls.shadow); f("sourceAo",controls.ao); f("ssao_irradiance_scale",light.ssaoIrradianceScale); f("ssao_irradiance_max",light.ssaoIrradianceMax);
        api.glUniform1i(api.glGetUniformLocation(program,"use_specular_occlusion"),controls.specularOcclusion?1:0);
        const float diagonal=(light.ssaoEffectValue+2*light.ssaoEffectSaturation)/3,off=(light.ssaoEffectValue-light.ssaoEffectSaturation)/3;
        const std::array<float,9> matrixValue{{diagonal,off,off,off,diagonal,off,off,off,diagonal}}; api.glUniformMatrix3fv(api.glGetUniformLocation(program,"ssao_effect_mat"),1,GL_TRUE,matrixValue.data());
        std::array<Pixels,4> input{}; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x,to=(side-1-y)*side+x;
            const auto n=common::decodedNormal(scene,at),eye=common::decodedEye(scene,x,y); input[0][to]=scene.planes[0][at]; input[1][to]=scene.planes[1][at];
            input[2][to]={{n[0],n[1],n[2],scene.planes[2][at][2]}}; input[3][to]={{eye[0],eye[1],eye[2],1}}; }
        std::array<GLuint,5> textures{}; glGenTextures(5,textures.data()); const std::array<GLenum,5> units{{GL_TEXTURE0,GL_TEXTURE1,GL_TEXTURE2,GL_TEXTURE8,GL_TEXTURE7}};
        for(unsigned role=0;role<5;++role) { api.glActiveTexture(units[role]); glBindTexture(GL_TEXTURE_2D,textures[role]);
            if(role<4) glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,input[role].data());
            else { const auto& mip=scene.pbr.legacyLightFunc.mips[0]; glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data()); }
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,role==4?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            api.glUniform1i(api.glGetUniformLocation(program,std::array<const char*,5>{{"oracleDiffuse","oracleSpecular","oracleNormal","oraclePosition","lightFunc"}}[role]),role<3?role:(role==3?8:7)); }
        renderState(); glDrawArrays(GL_TRIANGLES,0,3); const auto result=read(); glDeleteTextures(5,textures.data()); glDeleteTextures(2,cubes.data()); glDeleteTextures(2,historyTextures.data()); return result;
    }
    ~Stock() { api.glUseProgram(0); for(auto current:geometryPrograms) api.glDeleteProgram(current); api.glDeleteProgram(softenProgram); }
};
static HRESULT record(TerrainLightingDiagnosticFrame& output,ID3D12Device* device,ID3D12GraphicsCommandList* list,const Scene& scene,
    const TerrainLightingParameters& light,const TerrainPbrLightingSnapshot* pbr,const PbrProbeSnapshot* local,const SsrInput* ssr,
    bool enabled=true,bool legacy=false,std::string* diagnostic=nullptr,const TerrainSunShadowSnapshot* shadow=nullptr,
    const TerrainAmbientOcclusionSnapshot* ao=nullptr,const TerrainPointLightSnapshot* points=nullptr) {
    return output.record(device,list,scene.native,light,diagnostic,shadow,ao,points,nullptr,nullptr,pbr,legacy,
        nullptr,nullptr,nullptr,nullptr,nullptr,{},local,ssr,enabled);
}
static Pixels draw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const TerrainLightingParameters& light,
    const frozen::LegacyLightingFixture& controls,const PbrProbeSnapshot* supplied=nullptr,const SsrInput* historyInput=nullptr,bool enabled=true,
    History* retireOwner=nullptr,SsrInput* retireInput=nullptr) {
    auto pbr=scene.pbr; auto local=supplied?*supplied:PbrProbeSnapshot{}; auto ssr=historyInput?*historyInput:SsrInput{};
    TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    TerrainPointLightSnapshot points; points.inverseProjection=pbr.inverseProjection; if(controls.pointLight) points.lights={controls.point};
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"Simple shiny actual lighting caller list");
    TerrainLightingDiagnosticFrame output; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    const auto hr=record(output,device,commands.list(),scene,light,&pbr,supplied?&local:nullptr,historyInput?&ssr:nullptr,enabled,false,&diagnostic,&shadow,&ao,controls.pointLight?&points:nullptr);
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); if(FAILED(hr)) std::cerr<<"Simple shiny record "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&output.valid()&&output.simpleLegacyShinyEnabled()==enabled&&output.coverage()==scene.native.coverage()&&
        output.spatialProbesEnabled()==(supplied!=nullptr)&&output.ssrEnabled()==(historyInput!=nullptr)&&output.ssrHistoryFrame()==(historyInput?ssr.history->frame():0),
        "successful Simple shiny/default/local/history generation publishes exact opt-in/coverage/source telemetry");
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"actual Simple shiny typed HDR terminal readback");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit()),
        "second fence holds native Simple shiny material/probe/LUT/SSR consumer generation");
    std::weak_ptr<const SsrSceneHistory> weak=ssr.history; if(retireOwner) retireOwner->owner.reset(); if(retireInput) *retireInput={};
    ssr={}; pbr={}; local.clear(); shadow={}; ao={}; points={};
    if(historyInput) require(!weak.expired(),"actual Simple shiny consumer retains last caller history owner through pending second fence");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"Simple shiny copied resources/constants retain destroyed caller inputs through consumer fence");
    const auto result=common::readImage(read); output=TerrainLightingDiagnosticFrame{};
    if(retireOwner&&retireInput) require(weak.expired(),"retired Simple shiny consumer releases the final immutable history owner"); return result;
}
static frozen::LegacyFixture scalarFixture(const Fixture& input) {
    // This is only an adapter for the unchanged old scalar equations. The
    // observed native geometry above is always GrassRenderer, never MATERIAL.
    auto result=frozen::legacyFixture(); result.textures[0]=input.image; result.animation=input.animation;
    const float shiny=input.vertices[0].color[3]/255.f; result.material.hasNormalMap=result.material.hasSpecularMap=false;
    result.material.specularColor={{shiny,shiny,shiny,shiny}}; result.material.envIntensity=shiny; result.material.emissiveBrightness=0;
    for(unsigned i=0;i<4;++i) { auto& v=result.vertices[i]; v.position=input.vertices[i].position; v.normal=input.vertices[i].normal;
        v.tangent={{1,0,0,1}}; v.uv[0]=input.vertices[i].uv; v.color=input.vertices[i].color; } return result;
}
static void material(Stock& stock,const Scene& scene,const Fixture& input) {
    const auto nonindexed=stock.geometry(input,false),indexed=stock.geometry(input,true); unsigned transparentCovered=0;
    for(unsigned at=0;at<side*side;++at) {
        require(std::fabs(scene.depth[at]-.4f)<.00002f,"opaque static/weighted SIMPLE covers every texture alpha value with original D32 producer bound");
        for(unsigned role=0;role<4;++role) for(unsigned c=0;c<4;++c) {
            require(std::fabs(indexed[role][at][c]-nonindexed[role][at][c])<.000003f,"actual unchanged indexed unit1 selection and nonindexed diffuseV/F agree independently of deliberately wrong unit0");
            const float bound=role<2?.0041f:(role==2?.00006f:.002f);
            if(!std::isfinite(scene.planes[role][at][c])||std::fabs(scene.planes[role][at][c]-indexed[role][at][c])>=bound)
                std::cerr<<"Simple material pixel="<<at<<" role="<<role<<" c="<<c<<" native="<<scene.planes[role][at][c]<<" stock="<<indexed[role][at][c]<<std::endl;
            require(std::isfinite(scene.planes[role][at][c])&&std::fabs(scene.planes[role][at][c]-indexed[role][at][c])<bound,
                "actual SIMPLE static/weighted animated producer matches complete unchanged diffuseV/F indexed/nonindexed at original typed material bounds"); }
        const float shiny=input.vertices[0].color[3]/255.f; for(float value:scene.planes[1][at]) require(std::fabs(value-shiny)<.000001f,"SIMPLE exports exact observed shiny byte into all four specular components");
        require(scene.planes[0][at][3]==0&&std::fabs(scene.planes[2][at][2]-shiny)<.00006f,"SIMPLE env intensity carries shiny byte; texture alpha is neither emissive nor opacity");
        const auto raw=frozen::legacySample(input.image,{{(at%side+.5f)/side+input.animation[3],1-(at/side+.5f)/side+input.animation[7]}});
        transparentCovered+=raw[3]==0;
    }
    require(transparentCovered>0,"actual zero-alpha texture region still covers native SIMPLE depth/spec/env"); geometryPairs+=2;
}
static void compare(const Pixels& actual,const Stock::Result& reference,const TerrainLightingParameters& light,const char* label) {
    for(unsigned at=0;at<side*side;++at) { for(unsigned c=0;c<3;++c) {
        const float expected=reference.terminal.pixels[at][c]*light.preExposure,bound=.002f+.001f*std::fabs(expected);
        if(!std::isfinite(actual[at][c])||std::fabs(actual[at][c]-expected)>=bound)
            std::cerr<<label<<" pixel="<<at<<" c="<<c<<" native="<<actual[at][c]<<" stock="<<expected<<" bound="<<bound<<std::endl;
        require(std::isfinite(actual[at][c])&&std::fabs(actual[at][c]-expected)<bound,"actual source-extracted soften legacy SIMPLE branch retains original .002+.001abs terminal bound"); }
        require(actual[at][3]==1,"opaque SIMPLE lit composition ABI retains exact coverage alpha1"); }
    ++terminalPairs; std::cout<<"[PASS] Simple shiny "<<label<<std::endl;
}
static void scalar(const Pixels& actual,const Fixture& input,const TerrainLightingParameters& light,const frozen::LegacyLightingFixture& controls,const char* label) {
    const auto f=scalarFixture(input);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto expected=frozen::legacyLitOracle(f,light,controls,x,y);
        for(unsigned c=0;c<3;++c) { const float bound=.002f+.001f*std::fabs(expected[c]);
            if(!std::isfinite(actual[y*side+x][c])||std::fabs(actual[y*side+x][c]-expected[c])>=bound)
                std::cerr<<label<<" x="<<x<<" y="<<y<<" c="<<c<<" native="<<actual[y*side+x][c]<<" frozen="<<expected[c]<<std::endl;
            require(std::isfinite(actual[y*side+x][c])&&std::fabs(actual[y*side+x][c]-expected[c])<bound,"unchanged frozen legacy terminal independently verifies actual SIMPLE fields, LUT/spec/local light/exposure"); } }
    ++scalarPairs;
}
static void defaultCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; auto source=accepted::history(device,queue,.345f); stock.spatial=nullptr;
    for(bool skin:{false,true}) for(unsigned shine:{0u,63u,127u,191u}) {
        const Fixture f(shine,skin,false,skin?1u:0u); auto scene=produce(device,queue,f,accepted::probe(controls,false)); material(stock,scene,f);
        auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
        for(bool classic:{false,true}) { const auto light=accepted::lighting(classic); const auto actual=draw(device,queue,scene,light,controls);
            if(shine) { compare(actual,stock.terminal(scene,light,source,p,controls),light,"actual quantized low/medium/high shiny static/weighted modern/classic default level0");
                scalar(actual,f,light,controls,"frozen default SIMPLE shiny");
                const auto original=draw(device,queue,scene,light,controls,nullptr,nullptr,false);
                require(spatial::differences(actual,original)>0,"every nonzero static/weighted modern/classic shiny level adds reflections/direct specular beyond original lateSimple path"); }
            else require(actual==draw(device,queue,scene,light,controls,nullptr,nullptr,false),"zero-alpha SIMPLE remains byte-exact old base branch in modern and classic modes"); }
    }
    const Fixture f(127); auto scene=produce(device,queue,f,accepted::probe(controls,false)); auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
    for(unsigned kind=0;kind<4;++kind) { auto active=controls; auto light=accepted::lighting(kind==3);
        if(kind==0) { active.shadow=.37f; active.ao=.45f; active.specularOcclusion=true; light.ssaoEffectSaturation=.4f; }
        else if(kind==1) { active.lutScale=.35f; active.radianceScale=.4f; active.irradianceScale=.6f; light.preExposure=.125f; }
        else { active.pointLight=true; light.preExposure=2; }
        scene.pbr=accepted::probe(active,false); const auto actual=draw(device,queue,scene,light,active); scalar(actual,f,light,active,"frozen SIMPLE shadow/SSAO/LUT/scales/local direct specular");
        if(!active.pointLight) compare(actual,stock.terminal(scene,light,source,p,active),light,"actual soften shadow/SSAO/specular occlusion/LUT/scales/exposure");
        else { auto without=active; without.pointLight=false;
            require(spatial::differences(actual,draw(device,queue,scene,light,without))>0,"actual SIMPLE point-light specular/diffuse contributes beyond unchanged base sun/probes"); }
    }
    const Fixture dull(0,true); const auto zero=produce(device,queue,dull,scene.pbr); auto point=controls; point.pointLight=true; point.shadow=.37f; point.ao=.45f;
    require(draw(device,queue,zero,accepted::lighting(),point)==draw(device,queue,zero,accepted::lighting(),point,nullptr,nullptr,false),
        "zero-alpha weighted SIMPLE keeps old local light and shadow/SSAO branch byte-exactly");
}
static void localCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Data data; data.directional=true; data.volume.influences.resize(2); data.volume.influences[1].index[3]=1; data.volume.influences[1].sphere={{0,0,-1,4}};
    auto packet=data.capture(); auto pbr=spatial::defaultProbe(data); auto source=accepted::history(device,queue,.345f); auto p=accepted::parameters(pbr); p.poisson=stock.poisson;
    frozen::LegacyLightingFixture controls; stock.spatial=&data;
    for(bool skin:{false,true}) for(bool classic:{false,true}) {
        const auto scene=produce(device,queue,Fixture(191,skin,false,1),pbr); const auto light=accepted::lighting(classic);
        const auto actual=draw(device,queue,scene,light,controls,&packet); compare(actual,stock.terminal(scene,light,source,p,controls),light,"actual strong local sphere shiny weighted/static modern/classic");
        const auto changes=spatial::differences(actual,draw(device,queue,scene,light,controls)); require(changes>0,"actual SIMPLE local probe changes native terminal beyond owned default cube"); activeProbe+=changes;
        if(classic) { const auto expected=stock.terminal(scene,light,source,p,controls); for(unsigned at=0;at<side*side;++at) { const auto ambient=common::atmosphericAmbient(common::decodedNormal(scene,at),light);
            for(unsigned c=0;c<3;++c) require(std::fabs(expected.environment[0][at][c]-ambient[c])<.000003f,"classic shiny retains source atmosphere ambient while using local legacy radiance"); } }
    }
    for(unsigned kind:{3u,7u,11u}) { Data selected; selected.volume=spatial_alpha_test::scenario(kind); selected.directional=kind==11; auto selectedPacket=selected.capture();
        stock.spatial=&selected; const auto scene=produce(device,queue,Fixture(127,true,false,1),spatial::defaultProbe(selected)); const auto light=accepted::lighting();
        compare(draw(device,queue,scene,light,controls,&selectedPacket),stock.terminal(scene,light,source,p,controls),light,"actual box/priority/environment selector and independent glossy/perfect mips"); }
    // Shine byte controls gloss and perfect-env intensity together, so keep
    // a terminal negative control at each actual byte instead of inventing a
    // material-only gloss value that the SIMPLE producer cannot represent.
    Data lodData=data; for(auto& influence:lodData.volume.influences) influence.parameters[1]=8;
    const auto lodPacket=lodData.capture(); stock.spatial=&lodData; const auto lodPbr=spatial::defaultProbe(lodData);
    std::array<Stock::Result,3> mips; unsigned distinct=0,wrongGloss=0;
    for(unsigned i=0;i<3;++i) { const Fixture f(std::array<unsigned,3>{{63,127,191}}[i]); const auto scene=produce(device,queue,f,lodPbr); const auto light=accepted::lighting();
        const auto actual=draw(device,queue,scene,light,controls,&lodPacket); mips[i]=stock.terminal(scene,light,source,p,controls); compare(actual,mips[i],light,"actual shiny bytes independently choose gloss LOD while perfect env remains mip0");
        auto mistaken=mips[i]; mistaken.environment[1]=mips[i].environment[2];
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto correct=accepted::expectedDeferred(scalarFixture(f),light,controls,mips[i],x,y);
            const auto wrong=accepted::expectedDeferred(scalarFixture(f),light,controls,mistaken,x,y);
            for(unsigned c=0;c<3;++c) wrongGloss+=std::fabs(correct[c]-wrong[c])>.002f+.001f*std::fabs(correct[c]); }
    }
    for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) { distinct+=std::fabs(mips[0].environment[1][at][c]-mips[2].environment[1][at][c])>.01f;
        require(std::fabs(mips[0].environment[2][at][c]-mips[2].environment[2][at][c])<.000003f&&mips[1].environment[2][at][c]>.01f,
            "actual positive perfect env stays at mip0 independently of low/high shiny glossy LOD"); }
    require(distinct>0&&wrongGloss>0,"wrong perfect-mip glossy input changes frozen SIMPLE terminal beyond original bound");
    Data empty; empty.volume.influences.resize(1); const auto emptyPacket=empty.capture(); stock.spatial=&empty; const auto scene=produce(device,queue,Fixture(127),spatial::defaultProbe(empty));
    const auto light=accepted::lighting(); compare(draw(device,queue,scene,light,controls,&emptyPacket),stock.terminal(scene,light,source,p,controls),light,"actual explicit empty local bank samples owned default/irradiance");
    stock.spatial=nullptr; compare(draw(device,queue,scene,light,controls),stock.terminal(scene,light,source,p,controls),light,"native level0 keeps enabled default probes with no spatial packet");
    std::cout<<"[PASS] Simple shiny local activeChannels="<<activeProbe<<" wrong glossy LOD terminalChannels="<<wrongGloss<<std::endl;
}
static void historyCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; stock.spatial=nullptr; auto source=accepted::history(device,queue,.345f,true);
    for(bool skin:{false,true}) for(bool classic:{false,true}) { const auto scene=produce(device,queue,Fixture(191,skin,false,1),accepted::probe(controls,false));
        auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson; p.distanceBias=.1f; SsrInput ssr; ssr.history=source.owner; ssr.parameters=p;
        const auto light=accepted::lighting(classic); const auto actual=draw(device,queue,scene,light,controls,nullptr,&ssr);
        compare(actual,stock.terminal(scene,light,source,p,controls,false),light,"actual high-shiny defined native SSR hit static/weighted modern/classic");
        const auto changes=spatial::differences(actual,draw(device,queue,scene,light,controls),.0005f); require(changes>0,"every actual high-shiny geometry/mode has decisive source-defined SSR beyond probes"); activeSsr+=changes;
    }
    auto hdrControls=controls; hdrControls.radiance={{30,.2f,.3f}}; const auto hdrScene=produce(device,queue,Fixture(191),accepted::probe(hdrControls,false));
    auto low=accepted::history(device,queue,.345f); auto p=accepted::parameters(hdrScene.pbr); p.poisson=stock.poisson; p.distanceBias=.1f; SsrInput ssr; ssr.history=low.owner; ssr.parameters=p;
    const auto light=accepted::lighting(); const auto reference=stock.terminal(hdrScene,light,low,p,hdrControls,false);
    compare(draw(device,queue,hdrScene,light,hdrControls,nullptr,&ssr),reference,light,"actual shiny HDR glossy cap after native SSR and uncapped perfect env");
    const auto correct=accepted::rawEnvironments(device,queue,hdrScene,ssr,false),wrong=accepted::rawEnvironments(device,queue,hdrScene,ssr,true); unsigned cap=0,hits=0;
    for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) { for(unsigned role=0;role<2;++role) { const float value=reference.environment[role+1][at][c],bound=.00003f*(std::max)(1.f,std::fabs(value));
        require(std::fabs((role?correct.legacy[at][c]:correct.glossy[at][c])-value)<bound,"actual SIMPLE raw dual HDR provider matches unchanged stock GL at original SSR raw bound"); }
        const float bound=.00003f*(std::max)(1.f,std::fabs(reference.environment[1][at][c])); cap+=std::fabs(wrong.glossy[at][c]-reference.environment[1][at][c])>=bound;
        hits+=std::fabs(correct.legacy[at][c]-hdrControls.radiance[c])>bound;
        require(std::fabs(wrong.legacy[at][c]-correct.legacy[at][c])<bound,"wrong pre-cap control keeps same actual uncapped perfect-env SSR channel"); }
    require(cap>0&&hits>0,"actual high-shiny defined hits reject wrong cap-before-SSR order beyond original raw bound");
    const auto lowShine=produce(device,queue,Fixture(63,true),accepted::probe(controls,false));
    require(draw(device,queue,lowShine,light,controls,nullptr,&ssr)==draw(device,queue,lowShine,light,controls),"source opaque low-gloss fade suppresses SSR byte-exactly at actual low-shiny byte");
    Data data; data.directional=true; const auto packet=data.capture(); stock.spatial=&data; const auto scene=produce(device,queue,Fixture(191,true,false,1),spatial::defaultProbe(data));
    p=accepted::parameters(scene.pbr); p.poisson=stock.poisson; p.distanceBias=.1f; ssr.parameters=p; ssr.history=source.owner;
    compare(draw(device,queue,scene,light,controls,&packet,&ssr),stock.terminal(scene,light,source,p,controls,false),light,"actual local dual glossy/perfect selection precedes same native shiny SSR replacement");
    stock.spatial=nullptr; auto exposed=accepted::history(device,queue,.345f,true,1),twice=accepted::history(device,queue,.345f,true,2); ssr.parameters=accepted::parameters(hdrScene.pbr); ssr.parameters.poisson=stock.poisson; ssr.parameters.distanceBias=.1f;
    ssr.history=exposed.owner; const auto first=draw(device,queue,hdrScene,light,hdrControls,nullptr,&ssr); ssr.history=twice.owner;
    require(first==draw(device,queue,hdrScene,light,hdrControls,nullptr,&ssr),"native source-history exposure undo retains byte-exact shiny RGB across preexposure1/2");
    auto retained=accepted::history(device,queue,.345f,true); ssr.history=retained.owner; std::weak_ptr<const SsrSceneHistory> weak=retained.owner;
    (void)draw(device,queue,hdrScene,light,hdrControls,nullptr,&ssr,true,&retained,&ssr); require(weak.expired(),"last external caller history is retained through second fence then released");
    std::cout<<"[PASS] Simple shiny defined native SSR channels="<<activeSsr<<" cap-order raw differences="<<cap<<" two-fence ownership/exposure identities"<<std::endl;
}
static void admission(Stock& stock,ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; const auto light=accepted::lighting(); auto pbr=accepted::probe(controls,false);
    auto scene=produce(device,queue,Fixture(191,true,false,1),pbr); Data data; auto packet=data.capture(); auto stale=packet;
    require(stale.capture(data.ambient(802),data.defaultRadiance(802),data.localRadiance(802),3)==PbrProbeCheck::Ready,"independently valid stale probe generation negative");
    auto source=accepted::history(device,queue,.345f); SsrInput ssr; ssr.history=source.owner; ssr.parameters=accepted::parameters(pbr); ssr.parameters.poisson=stock.poisson; ssr.parameters.distanceBias=.1f;
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"strict Simple shiny canonical direct list"); TerrainLightingDiagnosticFrame output;
    const auto reject=[&](const TerrainPbrLightingSnapshot* cube,const PbrProbeSnapshot* local,const SsrInput* reflection,bool legacy=false,ID3D12Device* used=nullptr) {
        const auto before=accepted::info->GetNumStoredMessages(); std::string diagnostic;
        require(simple_shiny_test::record(output,used?used:device,commands.list(),scene,light,cube,local,reflection,true,legacy,&diagnostic)==E_INVALIDARG&&
            !output.valid()&&!output.color()&&!output.simpleLegacyShinyEnabled()&&!output.ssrEnabled()&&!output.spatialProbesEnabled()&&
            output.spatialProbeInfluenceCount()==0&&accepted::info->GetNumStoredMessages()==before,
            "new opaque SIMPLE shiny guard rejects before allocation/commands/success telemetry and allows same-owner retry"); };
    reject(nullptr,nullptr,nullptr); auto disabled=pbr; disabled.probesEnabled=false; reject(&disabled,nullptr,nullptr);
    auto missing=pbr; missing.legacyLightFunc={}; reject(&missing,nullptr,nullptr); auto old=pbr; old.frame=802; reject(&old,nullptr,nullptr);
    reject(&pbr,nullptr,nullptr,true); reject(&pbr,&stale,nullptr); const PbrProbeSnapshot absent; reject(&pbr,&absent,nullptr);
    auto bad=ssr; bad.parameters.frame=802; reject(&pbr,&packet,&bad); bad=ssr; bad.parameters.extent.width=side-1; reject(&pbr,&packet,&bad);
    bad=ssr; bad.parameters.inverseProjection[0]+=1; reject(&pbr,&packet,&bad); bad=ssr; bad.history.reset(); reject(&pbr,&packet,&bad); reject(&pbr,&packet,&ssr,false,foreign);
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> otherQueue; require(SUCCEEDED(foreign->CreateCommandQueue(&desc,IID_PPV_ARGS(&otherQueue))),"strict Simple shiny foreign queue");
    CloudCommandContext other; require(SUCCEEDED(other.create(foreign,otherQueue.Get()))&&SUCCEEDED(other.begin()),"strict Simple shiny foreign direct list");
    const auto before=accepted::info->GetNumStoredMessages(); require(simple_shiny_test::record(output,device,other.list(),scene,light,&pbr,&packet,&ssr)==E_INVALIDARG&&
        !output.valid()&&!output.color()&&!output.simpleLegacyShinyEnabled()&&accepted::info->GetNumStoredMessages()==before,"Simple shiny canonical list identity independent of scene/source validity");
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(simple_shiny_test::record(output,device,commands.list(),scene,light,&pbr,&packet,&ssr))&&
        output.valid()&&output.simpleLegacyShinyEnabled()&&output.spatialProbesEnabled()&&output.spatialProbeInfluenceCount()==3&&output.ssrEnabled()&&output.ssrHistoryFrame()==800,
        "same actual shiny owner accepts corrected ordinary local/history inputs after every atomic rejection"); accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages());
    CloudReadback read; require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"corrected Simple shiny consumer readback");
    // The existing deferred pass borrows its input G-buffer resources. Keep
    // that external typed GPU owner until retirement, as the viewer bridge
    // does, while destroying the independently owned authoring/probe/history
    // inputs. Original material/texture/UV/palette producers already expired
    // inside produce(), before this deferred consumer was created.
    pbr={}; packet.clear(); stale.clear(); ssr={}; source.owner.reset(); data.volume.influences.clear();
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"corrected shiny consumer retains destroyed authoring/default/local/history inputs while borrowed typed G-buffer owner survives through fence");
    const auto corrected=common::readImage(read); for(const auto& pixel:corrected) for(float value:pixel) require(std::isfinite(value),"retired corrected Simple shiny result remains finite");
    require(simple_shiny_test::record(output,device,commands.list(),scene,light,nullptr,nullptr,nullptr)==E_UNEXPECTED,"immutable recorded Simple shiny generation refuses a second record");
    // Original mask pool exports zero gloss/environment and has alpha coverage;
    // it cannot be relabelled as opaque shiny. Its old fallback remains exact.
    pbr=accepted::probe(); const auto mask=produce(device,queue,Fixture(191,true,true,1),pbr); TerrainLightingDiagnosticFrame masked;
    CloudCommandContext maskCommands; require(SUCCEEDED(maskCommands.create(device,queue))&&SUCCEEDED(maskCommands.begin()),"actual masked pool policy list");
    const auto maskBefore=accepted::info->GetNumStoredMessages(); require(simple_shiny_test::record(masked,device,maskCommands.list(),mask,light,&pbr,nullptr,nullptr)==E_INVALIDARG&&
        !masked.valid()&&!masked.simpleLegacyShinyEnabled()&&accepted::info->GetNumStoredMessages()==maskBefore,"exact opaque-only opt-in refuses true opaque-plus-alpha mask coverage before allocation");
    unsigned holes=0,covered=0; for(unsigned at=0;at<side*side;++at) { if(mask.depth[at]>=1) ++holes; else { ++covered;
        for(float value:mask.planes[1][at]) require(value==0,"actual mask pool specular stays exactly zero"); require(mask.planes[2][at][2]==0,"actual mask pool env stays exactly zero"); } }
    require(holes&&covered,"actual mask source has both authored alpha holes and covered vertices");
    require(draw(device,queue,mask,light,controls,nullptr,nullptr,false)==common::draw(device,queue,mask,light,nullptr),"unselected original alpha-mask lateSimple path is bit-identical to unchanged old helper");
    // Native history explicitly distinguishes an alias refusal from later
    // format validation and permits corrected record on the same owner.
    frozen_pbr::Target target; target.create(device); CloudCommandContext historyCommands; require(SUCCEEDED(historyCommands.create(device,queue))&&SUCCEEDED(historyCommands.begin()),"Simple shiny history source alias list");
    SsrSceneHistory retained; std::string diagnostic; const auto historyBefore=accepted::info->GetNumStoredMessages();
    require(retained.record(device,historyCommands.list(),target.color.Get(),target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_RENDER_TARGET,800,{side,side},1,&diagnostic)==E_INVALIDARG&&
        diagnostic=="ssr-history-source-identity"&&!retained.valid()&&accepted::info->GetNumStoredMessages()==historyBefore,"explicit native history color-depth alias rejects atomically before copied resources");
    const auto clear=accepted::info->GetNumStoredMessages(); target.clear(historyCommands.list(),{{.1f,.2f,.3f,1}},false); accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(retained.record(device,historyCommands.list(),target.color.Get(),target.depth.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_DEPTH_WRITE,800,{side,side},1))&&
        SUCCEEDED(historyCommands.submit())&&SUCCEEDED(historyCommands.wait(30000)),"same alias-rejected history owner admits corrected independent typed native color/depth");
    std::cout<<"[PASS] Simple shiny strict coverage/policy/LUT/frame/projection/extent/history/device/list/alias and corrected immutable ownership"<<std::endl;
}
static void ordered(ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; const auto pbr=accepted::probe(controls,false); const auto light=accepted::lighting();
    const auto shiny=produce(device,queue,Fixture(191),pbr);
    for(float otherDepth:{.2f,.6f}) { Fixture dull(0); for(auto& vertex:dull.vertices) vertex.position[2]=otherDepth;
        dull.image=frozen_pbr::texture(93120,{{.07f,.53f,.19f,0}}); const auto other=produce(device,queue,dull,pbr);
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native ordered Simple shiny and unchanged nonshiny list");
        TerrainLightingDiagnosticFrame shinyLight,dullLight; const auto begin=accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(simple_shiny_test::record(shinyLight,device,commands.list(),shiny,light,&pbr,nullptr,nullptr))&&
            SUCCEEDED(simple_shiny_test::record(dullLight,device,commands.list(),other,light,&pbr,nullptr,nullptr,false)),"independent shiny and original nonshiny native descriptor roots");
        accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); TerrainLitSceneInput shinyLayer,dullLayer;
        require(shinyLayer.bind(shinyLight,shiny.native)&&dullLayer.bind(dullLight,other.native),"actual typed shiny/nonshiny source depth accompanies independently lit layers");
        frozen_pbr::Target target; target.create(device); const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{0,0,0,0}},false); accepted::clears.emplace_back(clear,accepted::info->GetNumStoredMessages());
        std::array<TerrainLitSceneComposer,2> composers; for(auto& composer:composers) require(SUCCEEDED(composer.create(device)),"actual Simple shiny layer composer");
        require(SUCCEEDED(composers[0].record(commands.list(),shinyLayer,target.color.Get(),target.depth.Get(),side,side))&&
            SUCCEEDED(composers[1].record(commands.list(),dullLayer,target.color.Get(),target.depth.Get(),side,side)),"later dull layer preserves nearer shiny D32 or replaces farther shiny according to actual depth");
        frozen::meshBarrier(commands.list(),target.color.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE);
        frozen::meshBarrier(commands.list(),target.depth.Get(),D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        CloudReadback result,depth,expected; require(SUCCEEDED(result.create(device,target.color.Get(),side,side))&&SUCCEEDED(result.record(commands.list(),target.color.Get()))&&
            SUCCEEDED(depth.create(device,target.depth.Get(),side,side))&&SUCCEEDED(depth.record(commands.list(),target.depth.Get()))&&
            SUCCEEDED(expected.create(device,otherDepth<.4f?dullLight.color():shinyLight.color(),side,side))&&SUCCEEDED(expected.record(commands.list(),otherDepth<.4f?dullLight.color():shinyLight.color()))&&
            SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual shiny/nonshiny color and exact D32 ordering readbacks retire");
        const auto color=common::readImage(result),reference=common::readImage(expected); require(color==reference,"actual full native shiny/nonshiny composition is bit-exact lit winner and preserves alpha1");
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { float value=0; require(SUCCEEDED(depth.copyR32fPixel(x,y,value))&&
            value==(otherDepth<.4f?other.depth[y*side+x]:shiny.depth[y*side+x]),"actual shared D32 winner remains exact under later nonshiny ordering"); }
    }
    std::cout<<"[PASS] Simple shiny actual typed depth/ordered composition retains exact near/far winner without shader-family widening"<<std::endl;
}
}
int main(int argc,char** argv) {
    simple_shiny_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"Simple shiny suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"Simple shiny actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"Simple shiny DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 desc{};
        require(SUCCEEDED(adapter->GetDesc1(&desc)),"Simple shiny hardware metadata"); if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"Simple shiny requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered Simple shiny retained diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"Simple shiny actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"Simple shiny foreign canonical device");
    spatial_alpha_test::gl_oracle::Context context; simple_shiny_test::Stock stock;
    require(stock.poisson==ssrDefaultPoisson(),"actual linked stock Simple shiny helper uses unchanged original SSR defaults");
    simple_shiny_test::defaultCases(stock,device.Get(),queue.Get()); simple_shiny_test::localCases(stock,device.Get(),queue.Get());
    simple_shiny_test::historyCases(stock,device.Get(),queue.Get()); simple_shiny_test::admission(stock,device.Get(),foreign.Get(),queue.Get());
    simple_shiny_test::ordered(device.Get(),queue.Get()); legacy_ssr_test::validateDebug();
    std::cout<<"[PASS] Native ordinary opaque SIMPLE shiny CPU="<<simple_shiny_test::cpuChecks<<" actualDiffuseVFPairs="<<simple_shiny_test::geometryPairs
        <<" actualSoftenPairs="<<simple_shiny_test::terminalPairs<<" originalScalarPairs="<<simple_shiny_test::scalarPairs<<" activeLocalChannels="<<simple_shiny_test::activeProbe
        <<" activeSSRChannels="<<simple_shiny_test::activeSsr<<" originalDeferredBound=.002+.001abs originalRawSSRBound=.00003relative GLsceneImageUploadsToNative=0 fullbrightShinyScope=0 bumpOrAlphaScope=0"<<std::endl; return 0;
}
