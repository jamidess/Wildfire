// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// System-avatar scalar-adjacent skinning is distinct from volume-object skin.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <utility>
#include "../firedodo_native_avatar_renderer.h"
#include "../firedodo_gl_avatar_capture.h"
#pragma push_macro("main")
#undef main
#define main avatarUnusedBumpMain
#include "firedodo_native_bump_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_gl_sky_texture_capture.h"

namespace avatar_test {
namespace bump=bump_test; namespace accepted=legacy_ssr_test; namespace frozen=firedodo_native_test; namespace common=mesh_spatial_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Pixel=common::Pixel; using Scene=common::Scene; using Material=bump::Stock::Material;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,pairs=0,capturedDraws=0,wrongPalette=0,wrongCloth=0,wrongTexture=0,coveredPixels=0;
static unsigned endpointPairs=0,endpointClampControls=0,endpointRowIdentities=0;
static std::vector<std::pair<UINT64,UINT64>> samplerSpans;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture {
    std::array<AvatarVertex,4> vertices{}; std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot image; AvatarDrawMatrices pose; AvatarDrawState state; int clothDefine=0;
    explicit Fixture(bool body=false,bool cloth=true,unsigned phase=0) {
        const auto base=frozen::legacyFixture(); pose.body=body; pose.cloth=body&&cloth; clothDefine=body&&cloth?0:-1;
        pose.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; pose.normalTransform={{1,0,0,0,0,1,0,0,0,0,1,0}};
        pose.textureMatrix={{1,0,0,phase?.5f:0,0,1,0,phase?.5f:0,0,0,1,0,0,0,0,1}};
        for(unsigned i=0;i<4;++i) { vertices[i].position=base.vertices[i].position; vertices[i].normal={{.09f*static_cast<float>(i),-.12f*static_cast<float>(i),1}};
            vertices[i].uv=base.vertices[i].uv[0]; vertices[i].weight=.5f; vertices[i].clothing={{0,0,0,0}}; }
        for(unsigned i=0;i<15;++i) { pose.palette[i]={{1,0,0,0}}; pose.palette[i+15]={{0,1,0,0}}; pose.palette[i+30]={{0,0,1,-1.7f}}; }
        if(body) { pose.modelViewProjection[10]=-.5f; pose.modelViewProjection[11]=-.25f;
            pose.palette[0]={{.9f,.1f,0,-.1f}}; pose.palette[15]={{0,1.1f,.1f,.1f}}; pose.palette[30]={{0,0,.8f,-1.6f}};
            pose.palette[1]={{1.1f,-.1f,0,.1f}}; pose.palette[16]={{0,.9f,-.1f,-.1f}}; pose.palette[31]={{0,0,1.2f,-1.8f}}; }
        image=frozen_pbr::texture(99100,{{.15f,.31f,.47f,.1f},{.73f,.19f,.37f,.2f},{.21f,.59f,.43f,.5f},{.66f,.41f,.17f,1}},2,2);
    }
    AvatarDrawSource draw(Id resource=99110) const { AvatarDrawSource result; result.resource=resource; result.revision=1; result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data(); result.indexCount=indices.size(); result.texture=&image; result.state=state; result.body=pose.body; return result; }
    void activeCloth() { pose.wind={{.3f,.5f,-.2f,.4f}}; pose.sine={{7,5,3,.8f}}; pose.gravity={{.1f,-.2f,-.7f,0}};
        for(unsigned i=0;i<4;++i) vertices[i].clothing={{.04f+.01f*static_cast<float>(i),.02f,.03f,.75f}}; }
};
static Fixture terminalJoint(bool cloth=false,int define=-1) {
    Fixture input(true,cloth); input.clothDefine=define; input.state.minimumAlpha=0;
    input.pose.palette[13]={{.8f,-.15f,0,-.17f}}; input.pose.palette[28]={{.07f,.85f,.12f,.11f}}; input.pose.palette[43]={{0,0,.7f,-1.5f}};
    input.pose.palette[14]={{1.05f,.1f,0,.02f}}; input.pose.palette[29]={{-.03f,.98f,.08f,-.015f}}; input.pose.palette[44]={{.01f,0,1.1f,-1.75f}};
    for(auto& vertex:input.vertices) { vertex.weight=14.f; vertex.normal={{.31f,.47f,.83f}}; }
    if(cloth) input.activeCloth(); return input;
}
static AvatarSnapshot snapshot(const std::vector<Fixture>& inputs) { std::vector<AvatarDrawSource> draws; for(std::size_t i=0;i<inputs.size();++i) draws.push_back(inputs[i].draw(99110+i)); AvatarSnapshot result;
    require(result.capture({801,1,99120,1},draws.data(),draws.size())==GrassCheck::Ready,"dedicated system-avatar owns scalar weight/normal/cloth/raw texture and ordered selected indexed ranges"); return result; }
static AvatarFrameView view(const std::vector<Fixture>& inputs) { AvatarFrameView result; result.width=result.height=side; for(const auto& input:inputs) result.matrices.push_back(input.pose); return result; }
static void cpu() {
    for(bool body:{false,true}) { Fixture input(body,true,1); auto packet=snapshot({input}); const auto uv=input.vertices[0].uv; input=Fixture{};
        check(packet.ready()&&packet.vertices()[0].uv==uv&&packet.draws()[0].body==body&&packet.vertices()[0].weight==.5f,"scalar system-avatar layout and raw selected source values survive authoring destruction"); }
    Fixture input(true); AvatarSnapshot packet; const auto source=input.draw();
    for(float weight:{-1.f,std::nextafter(14.f,std::numeric_limits<float>::infinity()),15.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) { auto changed=input; changed.vertices[0].weight=weight; const auto bad=changed.draw();
        check(packet.capture({801,1,99120,1},&bad,1)!=GrassCheck::Ready&&!packet.ready(),"system-avatar scalar palette out-of-bank/nonfinite weight rejects instead of object-skin clamping"); }
    for(float weight:{0.f,.25f,13.f,std::nextafter(14.f,0.f)}) { auto changed=input; for(auto& vertex:changed.vertices) vertex.weight=weight;
        const auto good=changed.draw(); check(packet.capture({801,1,99120,1},&good,1)==GrassCheck::Ready,"defined scalar integer/fractional adjacent15-bank range is retained exactly"); }
    const auto endpoint=terminalJoint(); const auto endpointSource=endpoint.draw();
    check(packet.capture({801,1,99120,1},&endpointSource,1)==GrassCheck::Ready&&packet.vertices()[0].weight==14.f&&view({endpoint}).valid(1)&&
        std::all_of(endpoint.vertices.begin(),endpoint.vertices.end(),[&](const auto& vertex){return validAvatarTransformedVertex(vertex,endpoint.pose);}),
        "authored exact14 endpoint captures unchanged scalar weight and defined canonical rows14/29/44 pose");
    check(validAvatarWeight(14.f)&&!validAvatarWeight(std::nextafter(14.f,std::numeric_limits<float>::infinity()))&&!validAvatarWeight(15.f),
        "terminal14 admission is exact; neither fractional14-plus nor a fictitious sixteenth joint is clamped into the packet");
    for(unsigned kind=0;kind<5;++kind) { auto changed=input; if(kind==0) changed.vertices[0].normal={{0,0,0}}; else if(kind==1) changed.vertices[0].clothing[0]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==2) changed.state.minimumAlpha=-.1f; else if(kind==3) changed.state.blendEnabled=true; else changed.indices[0]=4; const auto bad=changed.draw();
        check(packet.capture({801,1,99120,1},&bad,1)!=GrassCheck::Ready&&!packet.ready(),"undefined normal/cloth/cutoff/blend/index source refuses atomically without repaired inputs"); }
    auto over=source; over.vertexCount=AvatarSnapshot::maxVertices+1; check(packet.capture({801,1,99120,1},&over,1)==GrassCheck::Limit&&!packet.ready(),"avatar preserves original forward vertex cap before oversized payload read");
    over=source; over.indexCount=AvatarSnapshot::maxIndices+3; check(packet.capture({801,1,99120,1},&over,1)==GrassCheck::Limit&&packet.capture({801,1,99120,1},&source,1)==GrassCheck::Ready,"avatar source index cap is atomic and corrected capture retries");
    AvatarRenderer fresh; check(!fresh.output(0)&&!fresh.depthOutput()&&!fresh.readbackCommands()&&fresh.resourceBuilds()==0,"new dedicated avatar producer exposes no speculative output or resource generation");
    std::cout<<"[PASS] System-avatar CPU="<<cpuChecks<<std::endl;
}
struct Api:gl::Api {
#define AVATAR_GL(type,name) type name=gl::entry<type>(#name);
    AVATAR_GL(PFNGLGETUNIFORMFVPROC,glGetUniformfv) AVATAR_GL(PFNGLGETUNIFORMIVPROC,glGetUniformiv)
    AVATAR_GL(PFNGLGETACTIVEUNIFORMPROC,glGetActiveUniform) AVATAR_GL(PFNGLGETATTRIBLOCATIONPROC,glGetAttribLocation)
    AVATAR_GL(PFNGLGETINTEGERI_VPROC,glGetIntegeri_v) AVATAR_GL(PFNGLGETBOOLEANI_VPROC,glGetBooleani_v) AVATAR_GL(PFNGLISENABLEDIPROC,glIsEnabledi)
    AVATAR_GL(PFNGLGETTEXTUREPARAMETERIVPROC,glGetTextureParameteriv) AVATAR_GL(PFNGLGETTEXTUREPARAMETERFVPROC,glGetTextureParameterfv)
    AVATAR_GL(PFNGLGETTEXTURELEVELPARAMETERIVPROC,glGetTextureLevelParameteriv) AVATAR_GL(PFNGLGETTEXTUREIMAGEPROC,glGetTextureImage)
#undef AVATAR_GL
#define AVATAR_CORE(name) decltype(&::name) name=&::name;
    AVATAR_CORE(glGetIntegerv) AVATAR_CORE(glGetBooleanv) AVATAR_CORE(glGetFloatv) AVATAR_CORE(glGetDoublev) AVATAR_CORE(glIsEnabled)
    AVATAR_CORE(glPixelStorei) AVATAR_CORE(glGetError)
#undef AVATAR_CORE
};
struct Stock:bump::Stock {
    Api observation; std::array<GLuint,4> avatarPrograms{};
    Stock() { for(unsigned kind=0;kind<4;++kind) { const bool body=kind!=0; const auto current=api.glCreateProgram(); avatarPrograms[kind]=current;
        const auto prefix=prefixSimple(); const auto vertex=prefix+(kind==2?"#define AVATAR_CLOTH 0\n":(kind==3?"#define AVATAR_CLOTH 1\n":""));
        if(body) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/avatar/avatarSkinV.glsl"));
        attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile(body?"class1/deferred/avatarV.glsl":"class1/deferred/diffuseNoColorV.glsl"));
        const auto fragment=prefix+"#define FRAGMENT_SHADER 1\n"; attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/deferredUtil.glsl"));
        attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile(body?"class1/deferred/avatarF.glsl":"class1/deferred/diffuseAlphaMaskNoColorF.glsl"));
        outputLocation(current,0,"frag_data"); link(current,"complete unchanged current system-avatar body/rigid V/F and scalar45 skin/cloth-defined0/1 variants link"); }
    }
    GLuint bind(const Fixture& input,bool uploadPalette=true) {
        const auto kind=!input.pose.body?0u:(!input.pose.cloth?1u:(input.clothDefine==1?3u:2u)); program=avatarPrograms[kind]; api.glUseProgram(program);
        auto clip=input.pose.modelViewProjection; for(unsigned c=0;c<4;++c) clip[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,input.pose.body?"projection_matrix":"modelview_projection_matrix"),1,GL_TRUE,clip.data());
        matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.pose.textureMatrix.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c]; api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(input.pose.body&&uploadPalette) vec4(api.glGetUniformLocation(program,"matrixPalette"),45,input.pose.palette[0].data());
        vec4(api.glGetUniformLocation(program,"gWindDir"),1,input.pose.wind.data()); vec4(api.glGetUniformLocation(program,"gSinWaveParams"),1,input.pose.sine.data()); vec4(api.glGetUniformLocation(program,"gGravity"),1,input.pose.gravity.data());
        f("minimum_alpha",input.state.minimumAlpha); f("mirror_flag",0);
        GLuint texture=0; glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE0+7); glBindTexture(GL_TEXTURE_2D,texture);
        const auto& image=input.image; require(image.format==SkyTextureFormat::LinearRGBA32F,"bounded avatar original raw float texture keeps cutoff equality independently observable");
        for(unsigned level=0;level<image.mips.size();++level) { const auto& mip=image.mips[level]; glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data()); }
        const auto wrap=[](SkyTextureWrap mode) { return mode==SkyTextureWrap::Repeat?GL_REPEAT:(mode==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        const auto min=image.filter==SkyTextureFilter::Point?GL_NEAREST:(image.filter==SkyTextureFilter::Linear?GL_LINEAR:(image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(image.v));
        std::array<GLint,4> selectors{}; for(unsigned c=0;c<4;++c) selectors[c]=static_cast<GLint>(input.state.textureSwizzle[c]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,selectors.data()); api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),7);
        const auto& state=input.state; if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE); glDisable(GL_BLEND); glDisable(GL_POLYGON_OFFSET_FILL);
        if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace);
        const auto colorMask=gl::entry<PFNGLCOLORMASKIPROC>("glColorMaski"); for(unsigned role=0;role<4;++role) { const auto mask=state.colorWriteMasks[role]; colorMask(role,(mask&1)!=0,(mask&2)!=0,(mask&4)!=0,(mask&8)!=0); } return texture;
    }
    void draw(const Fixture& input,bool uploadPalette=true) {
        const auto texture=bind(input,uploadPalette); std::array<AvatarVertex,6> vertices{}; for(unsigned i=0;i<6;++i) vertices[i]=input.vertices[input.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto setup=[&](const char* name,unsigned count,std::size_t offset) { const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,count,GL_FLOAT,GL_FALSE,sizeof(AvatarVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        setup("position",3,offsetof(AvatarVertex,position)); setup("normal",3,offsetof(AvatarVertex,normal)); setup("texcoord0",2,offsetof(AvatarVertex,uv));
        setup("weight",1,offsetof(AvatarVertex,weight)); setup("clothing",4,offsetof(AvatarVertex,clothing));
        // These actual shaders have no color input; setting a zero legacy
        // current color cannot create an alpha test or tint dependency.
        require(attribute(program,"diffuse_color")<0,"actual system-avatar deferred shader has no current/vertex tint or alpha input"); const auto& state=input.state; if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
        glDisable(GL_BLEND); if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace);
        const auto colorMask=gl::entry<PFNGLCOLORMASKIPROC>("glColorMaski"); for(unsigned role=0;role<4;++role) { const auto mask=state.colorWriteMasks[role]; colorMask(role,(mask&1)!=0,(mask&2)!=0,(mask&4)!=0,(mask&8)!=0); }
        glDrawArrays(GL_TRIANGLES,0,6); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(1,&texture);
    }
    Material geometry(const std::vector<Fixture>& inputs,bool uploadPalette=true) { renderState(); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glClearDepth(1); glClear(GL_DEPTH_BUFFER_BIT);
        for(const auto& input:inputs) draw(input,uploadPalette); const auto result=read(); Material observed; observed.planes={{result.terminal.pixels,result.environment[0],result.environment[1],result.environment[2]}};
        std::array<float,side*side> bottom{}; glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data()); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) observed.depth[y*side+x]=bottom[(side-1-y)*side+x];
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"complete unchanged actual system-avatar body/rigid four-MRT and D32 source execution clean"); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); return observed;
    }
    Fixture observed(Fixture input) { const auto texture=bind(input); AvatarDrawState state; AvatarDrawMatrices pose; std::uint32_t selected=0,sampler=0; std::string diagnostic;
        api.glActiveTexture(GL_TEXTURE0+3); require(captureAvatarDrawState(observation,program,state,pose,selected,sampler,diagnostic,input.pose.body,input.pose.cloth,true),"actual linked body/rigid avatar draw state, raw45 bank and active cloth uniforms observed");
        GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active); require(selected==texture&&sampler==0&&active==GL_TEXTURE0+3,"actual avatar diffuseMap uses nonzero effective unit and restores source active unit");
        SkyTextureSnapshot image; std::array<GLint,4> swizzle{}; require(captureSkyTexture2D(observation,selected,sampler,false,SkyTextureRole::Environment,99170,image,&diagnostic,&swizzle)==SkyTextureCheck::Ready,"actual baked/raw bound avatar image and filter/mips/swizzle captured independently");
        for(unsigned c=0;c<4;++c) state.textureSwizzle[c]=static_cast<std::uint32_t>(swizzle[c]); input.pose=pose; input.state=state; input.image=std::move(image); glDeleteTextures(1,&texture); ++capturedDraws; return input;
    }
    ~Stock() { api.glUseProgram(0); for(auto current:avatarPrograms) api.glDeleteProgram(current); }
};
static Scene produce(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,const TerrainPbrLightingSnapshot& pbr=accepted::probe(),CloudTargetLayout layout=CloudTargetLayout::ViewerHDR) {
    Scene result; result.pbr=pbr; auto packet=snapshot(inputs); auto camera=view(inputs); AvatarRenderer renderer; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(layout),packet,&diagnostic)),"dedicated scalar45 system-avatar producer compiles exact body/rigid four-plane pipeline"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(packet,camera)),"actual body/rigid source records raw-alpha, source UV, eye palette and exact cloth deformation"); common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    TerrainOutputSnapshot output; require(SUCCEEDED(renderer.snapshot(output)),"independent immutable avatar G-buffer and depth ownership"); std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,renderer.output(role),side,side))&&SUCCEEDED(reads[role].record(renderer.readbackCommands(),renderer.output(role))),"each actual avatar typed G-buffer plane observed");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"actual system-avatar D32 independently observed");
    auto changed=inputs[0]; changed.vertices[0].uv[0]+=.1f; const auto mutation=snapshot({changed}); require(renderer.record(mutation,view({changed}))==E_UNEXPECTED&&renderer.resourceBuilds()==1,"unsubmitted avatar generation refuses mutable source replacement");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(renderer.submit()),"first authoritative producer fence holds body/rigid source texture/UV/palette/cloth generation");
    packet.clear(); camera={}; inputs.clear(); require(renderer.ready()==E_PENDING&&renderer.record(mutation,view({changed}))==E_PENDING&&renderer.resourceBuilds()==1,"pending avatar generation cannot be replaced or rebuilt while its held fence is outstanding");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(renderer.wait(30000)),"owned avatar authoring source can expire while native generation retires safely");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x; for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result.planes[role][at])),"actual body/rigid raw material fields copied after producer retirement"); require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"actual body/rigid depth copied after producer retirement"); }
    if(layout==CloudTargetLayout::ViewerHDR) { Frame frame; frame.number=801; frame.reset=Reset::FirstFrame; TerrainSceneFrameOwner owner; TerrainSceneInput adopted;
        require(owner.adopt(std::move(output),frame,{side,side},adopted,Opaque|Alpha),"system-avatar mask typed outputs adopt original native scene ownership"); CloudCommandContext commands;
        require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result.native.record(device,commands.list(),adopted))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"actual same-generation avatar typed scene survives original producer owners expiring"); }
    return result;
}
static void compare(const Scene& native,const Material& source,CloudTargetLayout layout,const char* label) {
    unsigned covered=0; for(unsigned at=0;at<side*side;++at) { covered+=source.depth[at]<1;
        for(unsigned role=0;role<4;++role) for(unsigned c=0;c<4;++c) { const float bound=layout==CloudTargetLayout::ViewerHDR?(role<2?.0041f:(role==2?.00006f:.002f)):.0012f;
            const auto actual=native.planes[role][at][c],expected=source.planes[role][at][c]; if(!std::isfinite(actual)||std::fabs(actual-expected)>=bound) std::cerr<<label<<" pixel="<<at<<" role="<<role<<" c="<<c<<" native="<<actual<<" GL="<<expected<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual)&&std::fabs(actual-expected)<bound,"actual unchanged system-avatar shaders retain original BUMP material format/normal bounds"); }
        require(std::fabs(native.depth[at]-source.depth[at])<.00002f,"actual system-avatar GL/native depth retains original typed producer D32 bound"); }
    require(covered>0,"system-avatar four-plane/depth gate checks genuinely rasterized source pixels"); coveredPixels+=covered; ++pairs; std::cout<<"[PASS] System-avatar "<<label<<" covered="<<covered<<std::endl;
}
static unsigned different(const Material& first,const Material& second) { unsigned changed=0; for(unsigned at=0;at<side*side;++at) { changed+=std::fabs(first.depth[at]-second.depth[at])>=.00002f;
    for(unsigned role=0;role<4;++role) for(unsigned c=0;c<4;++c) { const float bound=role<2?.0041f:(role==2?.00006f:.002f); changed+=std::fabs(first.planes[role][at][c]-second.planes[role][at][c])>=bound; } } return changed; }
static SkyTextureSnapshot texture(Id resource,const std::vector<Pixel>& values,unsigned width,unsigned height) { auto result=frozen_pbr::texture(resource,{{0,0,0,0}}); auto& mip=result.mips[0]; mip.width=width; mip.height=height; mip.bytes.resize(values.size()*sizeof(Pixel)); std::memcpy(mip.bytes.data(),values.data(),mip.bytes.size()); result.revision=skyTextureContentRevision(result); return result; }
static void sourceCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    for(bool body:{false,true}) for(unsigned phase:{0u,1u}) { auto input=stock.observed(Fixture(body,true,phase)); const auto source=stock.geometry({input}); compare(produce(device,queue,{input}),source,CloudTargetLayout::ViewerHDR,"actual captured body/rigid no-tint raw-alpha mask, source normal and UV");
        for(unsigned at=0;at<side*side;++at) if(source.depth[at]<1) { require(source.planes[0][at][3]==0&&source.planes[1][at]==Pixel{}&&source.planes[2][at][2]==0&&source.planes[2][at][3]==.34f&&source.planes[3][at]==Pixel{},"actual avatar outputs no spec/env/emissive/tint and exact atmosphere flag"); }
        auto changed=input; changed.pose.textureMatrix[3]=.37f; changed.pose.textureMatrix[7]=-.21f; const auto shifted=stock.geometry({changed});
        if(body) { require(different(source,shifted)==0&&produce(device,queue,{input}).planes==produce(device,queue,{changed}).planes,"body authored UV ignores otherwise finite texture matrix exactly"); }
        else { const auto count=different(source,shifted); require(count>0,"actual rigid effective UV matrix changes material and raw cutoff beyond original bounds"); wrongTexture+=count; compare(produce(device,queue,{changed}),shifted,CloudTargetLayout::ViewerHDR,"rigid effective source texture matrix remains active"); }
    }
    for(bool body:{false,true}) { Fixture boundary(body,true); boundary.state.minimumAlpha=.5f; boundary.image=frozen_pbr::texture(99200,{{.8f,.3f,.6f,std::nextafter(.5f,0.f)},{.8f,.3f,.6f,.5f},{.8f,.3f,.6f,1},{.8f,.3f,.6f,.1f}},2,2); boundary=stock.observed(boundary);
        const auto source=stock.geometry({boundary}); compare(produce(device,queue,{boundary}),source,CloudTargetLayout::ViewerHDR,"literal below/equal raw cutoff independent of absent current/vertex color");
        unsigned retained=0; for(auto depth:source.depth) retained+=depth<1; require(retained==side*side/2,"raw alpha equality retains exactly half the controlled body/rigid footprint");
        auto epsilon=boundary; epsilon.state.minimumAlpha-=1.f/512; require(different(source,stock.geometry({epsilon}))>0,"wrong object-material alpha epsilon admits below-cutoff avatar texels");
    }
    for(bool body:{false,true}) { Fixture filtered(body,true,1); filtered.state.textureSwizzle={{6405,6403,6404,6403}}; filtered.image.filter=SkyTextureFilter::Linear; filtered.image.u=SkyTextureWrap::Mirror; filtered.image.v=SkyTextureWrap::Clamp; filtered.state.minimumAlpha=.15f;
        filtered=stock.observed(filtered); const auto source=stock.geometry({filtered}); compare(produce(device,queue,{filtered}),source,CloudTargetLayout::ViewerHDR,"actual effective linear sampler/wrap/nonalpha swizzle source cutoff"); compare(produce(device,queue,{filtered},accepted::probe(),CloudTargetLayout::FloatDiagnostic),source,CloudTargetLayout::FloatDiagnostic,"raw floating avatar material observer at unchanged original bounds"); }
    // Actual mixed GL_MIN_NEAREST_MIPMAP_LINEAR / MAG_LINEAR chains are
    // observed, not approximated as trilinear or level-zero source images.
    Fixture mipped(true,true); std::vector<Pixel> values(64); for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) values[y*8+x]={{(x+y)%2?.9f:.1f,.3f,.5f,1}};
    mipped.image=texture(99210,values,8,8); mipped.image.filter=SkyTextureFilter::NearestMipLinear;
    for(unsigned level=1;level<4;++level) { const unsigned size=8u>>level; auto mip=texture(99211+level,std::vector<Pixel>(size*size,Pixel{{.2f*static_cast<float>(level),.6f,.4f,1}}),size,size); mipped.image.mips.push_back(mip.mips[0]); }
    for(auto& vertex:mipped.vertices) for(auto& coordinate:vertex.uv) coordinate*=std::sqrt(8.f); mipped=stock.observed(mipped);
    compare(produce(device,queue,{mipped}),stock.geometry({mipped}),CloudTargetLayout::ViewerHDR,"actual scalar-body authored UV derivative selects mixed fractional mip filter");
}
static void paletteAndCloth(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    for(float weight:{0.f,.25f,.5f,1.f,13.f,13.75f,std::nextafter(14.f,0.f)}) { Fixture input(true,true); input.state.minimumAlpha=0;
        input.pose.palette[13]={{.95f,.03f,0,-.025f}}; input.pose.palette[28]={{0,1.02f,.04f,.015f}}; input.pose.palette[43]={{0,0,.9f,-1.65f}};
        input.pose.palette[14]={{1.05f,-.03f,0,.025f}}; input.pose.palette[29]={{0,.98f,-.04f,-.015f}}; input.pose.palette[44]={{0,0,1.1f,-1.75f}};
        for(auto& vertex:input.vertices) { vertex.weight=weight; vertex.normal={{.31f,.47f,.83f}}; }
        input=stock.observed(input); const auto source=stock.geometry({input}); compare(produce(device,queue,{input}),source,CloudTargetLayout::ViewerHDR,"exact scalar integer/fraction adjacent palette including high bank entries43/44");
        if(weight==.25f) { auto wrong=input; for(unsigned i=0;i<15;++i) for(unsigned axis=0;axis<3;++axis) wrong.pose.palette[3*i+axis]=input.pose.palette[axis*15+i];
            const auto changed=different(source,stock.geometry({wrong})); require(changed>0,"wrong AoS bank reinterpretation changes a defined body source beyond original material/depth bounds"); wrongPalette+=changed;
            wrong=input; for(unsigned i=0;i<15;++i) wrong.pose.palette[i+30][3]-=1.7f; const auto twice=different(source,stock.geometry({wrong}));
            require(twice>0,"second model-view applied to already-eye-space avatar rows changes source geometry/depth"); wrongPalette+=twice; }
    }
    for(int define:{0,1}) { Fixture input(true,true); input.clothDefine=define; input.activeCloth(); input.state.minimumAlpha=0; input=stock.observed(input); const auto source=stock.geometry({input});
        compare(produce(device,queue,{input}),source,CloudTargetLayout::ViewerHDR,define==0?"actual AVATAR_CLOTH defined0 still deforms body wind/gravity/normal via source ifdef":"actual AVATAR_CLOTH defined1 exact active polynomial cloth branch");
        compare(produce(device,queue,{input},accepted::probe(),CloudTargetLayout::FloatDiagnostic),source,CloudTargetLayout::FloatDiagnostic,"active cloth raw floating four-plane/depth oracle at original float bounds");
        auto other=input; other.clothDefine=1-define; require(different(source,stock.geometry({other}))==0,"source AVATAR_CLOTH0 and1 are the same defined ifdef branch; no boolean-value reinterpretation");
        auto wrong=input; wrong.pose.cloth=false; wrong.clothDefine=-1; const auto absent=different(source,stock.geometry({wrong})); require(absent>0,"omitted actual active cloth changes defined displacement or normal beyond original bounds"); wrongCloth+=absent;
        wrong=input; wrong.pose.wind={}; wrong.pose.gravity={}; const auto quiet=different(source,stock.geometry({wrong})); require(quiet>0,"actual wind/gravity uniforms independently change owned source deformation"); wrongCloth+=quiet;
    }
    Fixture rigid(false,false,1); rigid.state.minimumAlpha=0; rigid.pose.normalTransform={{.9f,.1f,0,0,0,1.1f,.2f,0,.1f,0,.8f,0}};
    Fixture body(true,true); body.state.minimumAlpha=0; body.activeCloth(); body.image=frozen_pbr::texture(99301,{{.7f,.2f,.3f,1}});
    rigid=stock.observed(rigid); body=stock.observed(body); compare(produce(device,queue,{rigid,body}),stock.geometry({rigid,body}),CloudTargetLayout::ViewerHDR,"ordered rigid then body bank owns independent global indices/images/normals/cloth constants");
}
// The historical stock source fetched row45 at exact14 even with a zero mix
// fraction. That output was undefined. These endpoint gates link the narrowly
// corrected stock branch selecting ONLY14/29/44; all earlier0..13 cases above
// continue testing their original fractional equations and original bounds.
static void endpointCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    for(int define:{-1,0,1}) { auto input=stock.observed(terminalJoint(define>=0,define)); const auto source=stock.geometry({input}); const auto native=produce(device,queue,{input});
        compare(native,source,CloudTargetLayout::ViewerHDR,define<0?"explicitly defined stock exact14 endpoint without cloth, canonical rows14/29/44":(define==0?"explicitly defined stock exact14 endpoint with active cloth defined0":"explicitly defined stock exact14 endpoint with active cloth defined1")); ++endpointPairs;
        compare(produce(device,queue,{input},accepted::probe(),CloudTargetLayout::FloatDiagnostic),source,CloudTargetLayout::FloatDiagnostic,"explicitly defined endpoint raw floating material and depth retain original bounds"); ++endpointPairs;
        auto clamped=input; for(auto& vertex:clamped.vertices) vertex.weight=13.f; const auto control=different(source,stock.geometry({clamped}));
        require(control>0,"wrong endpoint clamp-to13 changes defined source geometry or normal beyond original material/depth bounds"); endpointClampControls+=control;
        auto unrelated=input; for(unsigned row=0;row<45;++row) if(row!=14&&row!=29&&row!=44) { const float value=static_cast<float>(row);
            unrelated.pose.palette[row]={{.2f+value*.01f,.3f-value*.004f,.1f+value*.02f,-.5f-value*.03f}}; }
        const auto sourceUnrelated=stock.geometry({unrelated});
        const auto nativeUnrelated=produce(device,queue,{unrelated});
        require(source.planes==sourceUnrelated.planes&&source.depth==sourceUnrelated.depth&&native.planes==nativeUnrelated.planes&&native.depth==nativeUnrelated.depth,
            "exact14 source/native pixels and depth depend only on rows14/29/44; all finite unselected row mutations remain bit-exact"); ++endpointRowIdentities;
    }
    auto mixed=terminalJoint(); mixed.vertices[0].weight=14.f; mixed.vertices[1].weight=.5f; mixed.vertices[2].weight=13.75f; mixed.vertices[3].weight=14.f;
    mixed=stock.observed(mixed); const auto source=stock.geometry({mixed});
    std::vector<AvatarVertex> larger(10); for(auto& vertex:larger) vertex.normal={{0,0,0}}; std::copy(mixed.vertices.begin(),mixed.vertices.end(),larger.begin()+3);
    std::vector<std::uint16_t> u16{65535,65535,65535}; for(auto index:mixed.indices) u16.push_back(static_cast<std::uint16_t>(index+3)); u16.push_back(65535);
    std::vector<std::uint32_t> packed; for(unsigned at=3;at<9;++at) packed.push_back(u16[at]-3u); auto ranged=mixed.draw(99410);
    ranged.vertices=larger.data()+3; ranged.vertexCount=4; ranged.indices=packed.data(); ranged.indexCount=packed.size(); AvatarSnapshot packet;
    require(packet.capture({801,1,99420,1},&ranged,1)==GrassCheck::Ready&&packet.indices()==packed&&packet.vertices()[0].weight==14.f&&packet.vertices()[1].weight==.5f&&packet.vertices()[2].weight==13.75f,
        "mixed exact14/.5/13.75 scalar selected range preserves original U16 corner order and ignores unrelated source slots");
    auto camera=view({mixed}); AvatarRenderer renderer; const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(),packet)),"owned mixed terminal/adjacent scalar range uses dedicated avatar producer"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(packet,camera)),"mixed canonical14 and original fractional branches record in their exact ordered source range"); common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages());
    std::array<CloudReadback,4> reads; CloudReadback depth; for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,renderer.output(role),side,side))&&SUCCEEDED(reads[role].record(renderer.readbackCommands(),renderer.output(role))),"mixed endpoint independent material observations");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"mixed endpoint native source depth readback");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(renderer.submit()),"mixed endpoint generation held through authoritative producer fence");
    packet.clear(); camera={}; larger.clear(); u16.clear(); packed.clear(); mixed=Fixture{}; require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(renderer.wait(30000)),"mixed endpoint source, texture and raw45 pose expire safely before producer retirement"); Scene actual;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,actual.planes[role][y*side+x])),"mixed endpoint material pixel after fence"); require(SUCCEEDED(depth.copyR32fPixel(x,y,actual.depth[y*side+x])),"mixed endpoint depth pixel after fence"); }
    compare(actual,source,CloudTargetLayout::FloatDiagnostic,"explicitly defined stock terminal14 and unchanged .5/13.75 equations coexist in an owned ordered selected range"); ++endpointPairs;
    std::cout<<"[PASS] Corrected stock exact14 endpoint pairs="<<endpointPairs<<" wrongClamp13="<<endpointClampControls<<" unselectedRowBitIdentities="<<endpointRowIdentities<<" originalBoundsUnchanged=1 historicalUndefinedEndpointParityClaim=0"<<std::endl;
}
static void selectedRanges(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    for(bool body:{false,true}) { Fixture input(body,true,1); input.state.minimumAlpha=0; const auto reference=stock.geometry({input});
        // The actual drawShape offsets describe a subrange of a larger face.
        // Keep unrelated invalid sentinels outside that selected source range.
        std::vector<AvatarVertex> larger(10); for(auto& vertex:larger) vertex.normal={{0,0,0}}; std::copy(input.vertices.begin(),input.vertices.end(),larger.begin()+3);
        std::vector<std::uint16_t> original{65535,65535,65535}; for(auto index:input.indices) original.push_back(static_cast<std::uint16_t>(index+3)); original.push_back(65535);
        std::vector<std::uint32_t> packed; for(unsigned i=3;i<9;++i) packed.push_back(original[i]-3u); const auto source=input.draw(); auto ranged=source; ranged.vertices=larger.data()+3; ranged.vertexCount=4; ranged.indices=packed.data(); ranged.indexCount=packed.size();
        AvatarSnapshot packet; require(packet.capture({801,1,99400,1},&ranged,1)==GrassCheck::Ready&&packet.vertices().size()==4&&packet.indices().size()==6,"actual selected vertex/index offsets exclude unrelated face slots and widen raw U16 corners without repairing used attributes");
        auto camera=view({input}); AvatarRenderer renderer; const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(),packet)),"native selected-avatar subrange owns exact source corners"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
        const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(packet,camera)),"native selected-avatar subrange retains exact source pose"); common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages());
        std::array<CloudReadback,4> reads; CloudReadback depth; for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,renderer.output(role),side,side))&&SUCCEEDED(reads[role].record(renderer.readbackCommands(),renderer.output(role))),"selected-avatar independent raw plane observations");
        require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput()))&&SUCCEEDED(renderer.submit()),"selected-avatar native source submission");
        packet.clear(); camera={}; larger.clear(); original.clear(); packed.clear(); input=Fixture{}; require(SUCCEEDED(renderer.wait(30000)),"selected-range geometry/images/pose may expire through native producer fence"); Scene actual;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,actual.planes[role][y*side+x])),"selected-range raw material pixel"); require(SUCCEEDED(depth.copyR32fPixel(x,y,actual.depth[y*side+x])),"selected-range source depth pixel"); }
        compare(actual,reference,CloudTargetLayout::FloatDiagnostic,"selected source ranges and original U16 ordered corners after caller storage destruction");
    }
}
static void lighting(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; controls.shadow=.47f; controls.ao=.61f; const auto history=accepted::history(device,queue,.345f); stock.spatial=nullptr;
    for(bool body:{false,true}) for(bool classic:{false,true}) { Fixture input(body,true); input.state.minimumAlpha=0; const auto scene=produce(device,queue,{input},accepted::probe(controls,false)); const auto light=accepted::lighting(classic); auto parameters=accepted::parameters(scene.pbr); parameters.poisson=stock.poisson;
        const auto actual=legacy_spatial_test::deferredDraw(device,queue,scene,light,controls,nullptr); const auto source=stock.terminal(scene,light,history,parameters,controls);
        bump::compareTerminal(actual,source,light,"actual avatar typed transfer through source-extracted shared legacy soften terminal, shadow/AO/classic exposure"); }
    std::cout<<"[PASS] System-avatar shared lighting oracle uses unchanged source-extracted legacy branch; full soften postprocess is outside this gate"<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Fixture input(true,true); const auto packet=snapshot({input}); const auto camera=view({input}); AvatarRenderer owner; const auto before=accepted::info->GetNumStoredMessages();
    auto unsupported=frozen::legacyConfig(); unsupported.colorFormat=DXGI_FORMAT_D32_FLOAT; require(owner.create(device,queue,unsupported,packet)==E_INVALIDARG&&owner.create(foreign,queue,frozen::legacyConfig(),packet)==E_INVALIDARG&&owner.resourceBuilds()==0&&owner.targetGenerations()==0&&accepted::info->GetNumStoredMessages()==before,"invalid typed color format and canonical queue/device guards reject before new avatar GPU ownership");
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.create(device,queue,frozen::legacyConfig(),packet)),"same avatar owner creates corrected bounded source after atomic admission failures"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages()); const auto clean=accepted::info->GetNumStoredMessages();
    for(unsigned kind=0;kind<6;++kind) { auto bad=camera; if(kind==0) bad.matrices.clear(); else if(kind==1) bad.matrices[0].body=false; else if(kind==2) bad.matrices[0].palette[44][3]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==3) bad.matrices[0].wind[1]=std::numeric_limits<float>::infinity(); else if(kind==4) bad.matrices[0].modelViewProjection[0]=std::numeric_limits<float>::quiet_NaN();
        else for(unsigned axis=0;axis<3;++axis) for(unsigned adjacent=0;adjacent<2;++adjacent) bad.matrices[0].palette[15*axis+adjacent]={};
        require(owner.record(packet,bad)==E_INVALIDARG&&owner.resourceBuilds()==1&&owner.targetGenerations()==0&&!owner.poisoned()&&accepted::info->GetNumStoredMessages()==clean,"bad body/frame/raw45 bank/cloth/projection view refuses before target allocation or commands and permits corrected retry"); }
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.record(packet,camera)),"corrected system-avatar record follows all failed view admissions"); common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages()); TerrainOutputSnapshot owned;
    require(SUCCEEDED(owner.snapshot(owned))&&SUCCEEDED(owner.submit())&&SUCCEEDED(owner.wait(30000)),"corrected body/rigid producer and independent typed copies retire before cache reuse"); const auto builds=owner.resourceBuilds(),targets=owner.targetGenerations(); const auto again=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(owner.record(packet,camera))&&owner.resourceBuilds()==builds&&owner.targetGenerations()==targets,"same-content retired avatar replay preserves cached resources and target generation"); common::producerClears.emplace_back(again,accepted::info->GetNumStoredMessages()); require(SUCCEEDED(owner.submit())&&SUCCEEDED(owner.wait(30000)),"same-content avatar replay retires safely");
}
static void validateDebug() {
    const auto inside=[](UINT64 index,const auto& spans) { return std::any_of(spans.begin(),spans.end(),[index](const auto& span){return index>=span.first&&index<span.second;}); };
    unsigned knownSampler=0,knownClear=0;
    for(UINT64 i=0;i<accepted::info->GetNumStoredMessages();++i) { SIZE_T size=0; require(SUCCEEDED(accepted::info->GetMessage(i,nullptr,&size)),"avatar retained diagnostic size"); std::vector<unsigned char> bytes(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        require(SUCCEEDED(accepted::info->GetMessage(i,message,&size)),"avatar retained diagnostic text"); if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"avatar D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue; const bool sampler=inside(i,samplerSpans)||inside(i,accepted::samplers)||inside(i,common::samplers); bool inherited=false;
        for(const char* filter:{"MIN_MAG_MIP_POINT","MIN_MAG_LINEAR_MIP_POINT","MIN_POINT_MAG_MIP_LINEAR"}) { const std::string exact="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_"+std::string(filter)+" is not a comparison filter."; inherited|=std::strstr(message->pDescription,exact.c_str())!=nullptr; }
        if(sampler&&inherited) ++knownSampler; else if((inside(i,common::producerClears)||inside(i,accepted::clears))&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++knownClear;
        else { std::cerr<<"Avatar warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified system-avatar warning"); }
    }
    require(accepted::info->GetNumMessagesDiscardedByMessageCountLimit()==0,"avatar diagnostics have no blanket filters or discarded messages"); std::cout<<"[PASS] System-avatar debug new warnings/errors/corruption/discarded=0 scoped inherited sampler="<<knownSampler<<" clear="<<knownClear<<std::endl;
}
}
int main(int argc,char** argv) {
    avatar_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"system-avatar suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"system-avatar actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"system-avatar DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"system-avatar hardware metadata"); if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"system-avatar requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered system-avatar diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"system-avatar actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"system-avatar independent foreign device");
    spatial_alpha_test::gl_oracle::Context context; avatar_test::Stock stock; avatar_test::sourceCases(stock,device.Get(),queue.Get()); avatar_test::paletteAndCloth(stock,device.Get(),queue.Get()); avatar_test::endpointCases(stock,device.Get(),queue.Get());
    avatar_test::selectedRanges(stock,device.Get(),queue.Get()); avatar_test::lighting(stock,device.Get(),queue.Get()); avatar_test::admission(device.Get(),foreign.Get(),queue.Get()); avatar_test::validateDebug();
    std::cout<<"[PASS] Native system-avatar CPU="<<avatar_test::cpuChecks<<" actualBodyRigidVFPairs="<<avatar_test::pairs<<" capturedDraws="<<avatar_test::capturedDraws<<" coveredPixels="<<avatar_test::coveredPixels
        <<" wrongPaletteOrDoubleMV="<<avatar_test::wrongPalette<<" wrongCloth="<<avatar_test::wrongCloth<<" wrongRigidUV="<<avatar_test::wrongTexture<<" sourceExtractedSoftenPairs="<<bump_test::terminalPairs
        <<" correctedEndpointPairs="<<avatar_test::endpointPairs<<" wrongEndpointClamp13="<<avatar_test::endpointClampControls<<" endpointUnselectedRowBitIdentities="<<avatar_test::endpointRowIdentities
        <<" originalMaterialBounds=.0041/.00006/.002 originalFloatBound=.0012 originalD32Bound=.00002 GLSceneImageUploadsToNative=0 ImpostorOrTransparentAvatarClaim=0"<<std::endl; return 0;
}
