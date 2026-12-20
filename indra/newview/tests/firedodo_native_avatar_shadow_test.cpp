// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Stock system-avatar shadow vertex/fragment sources are the numerical oracle.
// Reuse only the established GL context and native receiver/PCF/HDR fixtures;
// their old entry points are never run and their tolerances are unchanged.
#define main avatarShadowUnusedLinkedMain
#pragma warning(push)
#pragma warning(disable:4716 4459)
#include "firedodo_gl_directional_shadow_linked_test.cpp"
#pragma warning(pop)
#undef main
#define main avatarShadowUnusedNativeMain
#include "firedodo_native_directional_shadow_test.cpp"
#undef main
#pragma warning(push)
// Reused fixture's global size is unrelated to uniform/extent query locals.
#pragma warning(disable:4459)
#include "../firedodo_gl_avatar_shadow_capture.h"
#include "../firedodo_native_projector_shadow_scene.h"
#pragma warning(pop)
#include <memory>

namespace avatar_shadow_test {
static unsigned cpuChecks=0,pairs=0,coveredPixels=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture: Caster {
    DirectionalShadowAvatarPose avatarPose;
    DirectionalShadowAvatarPart part=DirectionalShadowAvatarPart::Body;
    bool uploadWidth=true;
    explicit Fixture(float weight=.5f,DirectionalShadowMask mask=DirectionalShadowMask::Opaque):
        Caster(-.75f,.5f,-.5f,.75f,.25f) {
        avatarPose.enabled=true; state.mask=mask; state.minimumAlpha=.5f;
        state.shadowTargetWidth=mask==DirectionalShadowMask::Opaque?0.f:float(size);
        for(unsigned joint=0;joint<15;++joint) {
            avatarPose.palette[joint]={{1,0,0,0}};
            avatarPose.palette[joint+15]={{0,1,0,0}};
            avatarPose.palette[joint+30]={{0,0,1,0}};
        }
        const auto joint=[&](unsigned j,float x,float y,float z) {
            avatarPose.palette[j][3]=x; avatarPose.palette[j+15][3]=y; avatarPose.palette[j+30][3]=z; };
        joint(0,-.0625f,.0625f,.0625f); joint(1,.0625f,-.0625f,.1875f);
        joint(13,-.125f,.125f,.25f); joint(14,.125f,-.125f,.375f);
        const std::array<std::array<float,2>,4> uv{{{{.125f,.125f}},{{.125f,.875f}},{{.875f,.125f}},{{.875f,.875f}}}};
        for(unsigned i=0;i<4;++i) {
            vertices[i].uv=uv[i]; vertices[i].weights={{weight,0,0,0}};
            vertices[i].normal={{0,0,0}}; vertices[i].color={{0,0,0,0}};
        }
        // Scalar system-avatar input already selects a light-eye-space bank.
        // Poisoned, finite modelView proves that it is never applied again.
        matrices.modelView[3]=8; matrices.modelView[7]=-9; matrices.modelView[11]=7;
        texture=image(99801,{{.1f,.2f,.3f,std::nextafter(.05f,0.f)},
            {.2f,.3f,.4f,.05f},{.3f,.4f,.5f,.25f},{.4f,.5f,.6f,.75f}},2,2);
    }
    DirectionalShadowCasterSource source(Id id) const {
        auto result=Caster::source(id); result.avatarPose=avatarPose; result.avatarPart=part; return result;
    }
};
using Inputs=std::array<std::vector<Fixture>,4>;
static Inputs all(const std::vector<Fixture>& fixtures) { Inputs result; for(auto& cascade:result) cascade=fixtures; return result; }
static DirectionalShadowSnapshot own(const Inputs& inputs) {
    std::array<std::vector<DirectionalShadowCasterSource>,4> draws;
    std::array<DirectionalShadowCascadeSource,4> sources;
    for(unsigned c=0;c<4;++c) { for(std::size_t i=0;i<inputs[c].size();++i)
        draws[c].push_back(inputs[c][i].source(99810+c*100+i)); sources[c]={true,draws[c].data(),draws[c].size()}; }
    DirectionalShadowSnapshot result; GrassCaptureDiagnostic diagnostic;
    const auto admitted=result.capture(parameters(),sources,&diagnostic);
    if(admitted!=GrassCheck::Ready) std::cerr<<"avatar capture="<<int(admitted)<<" attribute="<<diagnostic.attribute<<std::endl;
    require(admitted==GrassCheck::Ready&&result.ready(),"complete raw45 system-avatar four-map packet is owned"); return result;
}
static void cpu() {
    DirectionalShadowSnapshot packet;
    {
        Fixture first(13.75f),second(14.f); second.avatarPose.palette[44][3]=.125f;
        second.part=DirectionalShadowAvatarPart::Hair; packet=own(all({first,second}));
        check(packet.vertices().size()==8&&packet.draws().size()==8&&packet.draws()[0].avatarPose.palette[44][3]==.375f&&
            packet.draws()[1].avatarPose.palette[44][3]==.125f,"adjacent distinct scalar draws own independent raw45 banks in each cascade");
        first.avatarPose.palette[44].fill(99); first.vertices[0].weights[0]=99; second.indices[0]=999;
    }
    check(packet.ready()&&packet.vertices()[0].weights[0]==13.75f&&packet.draws()[6].avatarPose.palette[44][3]==.375f&&
        packet.draws()[7].avatarPart==DirectionalShadowAvatarPart::Hair,"scalar vertices, category and every per-draw bank survive producer destruction");
    const auto captureOne=[&](const Fixture& input) { const auto source=input.source(99830);
        std::array<DirectionalShadowCascadeSource,4> cascades; for(auto& c:cascades)c={true,&source,1};
        return packet.capture(parameters(),cascades); };
    for(float weight:{0.f,.25f,1.f,13.75f,std::nextafter(14.f,0.f),14.f}) {
        Fixture value(weight); check(captureOne(value)==GrassCheck::Ready&&packet.vertices()[0].weights[0]==weight,
            "defined scalar weights retain exact authored integers/fractions and terminal14 without object normalization"); }
    for(auto part:{DirectionalShadowAvatarPart::Body,DirectionalShadowAvatarPart::Hair,
        DirectionalShadowAvatarPart::Lashes,DirectionalShadowAvatarPart::Skirt}) {
        Fixture value; value.part=part; check(captureOne(value)==GrassCheck::Ready&&packet.draws()[0].avatarPart==part,
            "each genuine system-avatar part remains a complete owned draw category"); }
    for(float weight:{-.01f,std::nextafter(14.f,15.f),15.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}) {
        Fixture value(weight); check(captureOne(value)==GrassCheck::InvalidData&&!packet.ready()&&packet.draws().empty(),
            "undefined scalar bank address refuses atomically without clamp or invented sixteenth joint"); }
    for(unsigned kind=0;kind<7;++kind) {
        Fixture value; if(kind==0)value.avatarPose.palette[44][3]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==1)value.part=DirectionalShadowAvatarPart::None;
        else if(kind==2)value.avatarPose.enabled=false;
        else if(kind==3)value.skinned=true;
        else if(kind==4)value.matrices.skin.joints.push_back({{1,0,0,0,0,1,0,0,0,0,1,0}});
        else if(kind==5)value.indices[5]=4;
        else value.avatarPose.palette[0][0]=(std::numeric_limits<float>::max)();
        if(kind==6)value.vertices[0].position[0]=(std::numeric_limits<float>::max)();
        check(captureOne(value)==GrassCheck::InvalidData&&!packet.ready(),
            "nonfinite raw bank/category mismatch/object110 alias/index/derived overflow rejects before packet publication");
    }
    Fixture opaque; opaque.vertices[0].normal.fill(std::numeric_limits<float>::quiet_NaN());
    opaque.vertices[0].uv.fill(std::numeric_limits<float>::quiet_NaN());
    opaque.vertices[0].weights[1]=std::numeric_limits<float>::quiet_NaN();
    check(captureOne(opaque)==GrassCheck::Ready&&packet.textures().empty(),"opaque avatar ignores inactive normal/UV/extra weight lanes and owns no fabricated image");
    Fixture alpha(14.f,DirectionalShadowMask::AvatarBlend); alpha.part=DirectionalShadowAvatarPart::Skirt;
    alpha.state.avatarAlpha=-.25f; check(captureOne(alpha)==GrassCheck::Ready&&packet.draws()[0].state.avatarAlpha==-.25f,
        "literal finite stock blend color alpha is preserved without normalization");
    for(float width:{0.f,-2.f,float(size-1),65536.f}) { auto value=alpha;value.state.shadowTargetWidth=width;
        check(captureOne(value)==GrassCheck::Ready&&packet.draws()[0].state.shadowTargetWidth==width,
            "actual finite linked width including default0 is preserved independently of map width"); }
    for(unsigned kind=0;kind<4;++kind) { auto bad=alpha;
        if(kind==0)bad.state.shadowTargetWidth=std::numeric_limits<float>::infinity();
        else if(kind==1) { bad.state.shadowTargetWidth=(std::numeric_limits<float>::max)();bad.vertices[0].position[0]=16; }
        else if(kind==2)bad.vertices[0].uv[0]=std::numeric_limits<float>::quiet_NaN();
        else bad.state.avatarAlpha=std::numeric_limits<float>::infinity();
        check(captureOne(bad)==GrassCheck::InvalidData&&!packet.ready(),"alpha avatar requires finite linked width/derived stripe, active UV and literal color alpha"); }
    alpha.state.depthWrite=false; alpha.state.depthFunction=0x203;
    check(captureOne(alpha)==GrassCheck::Ready&&!packet.draws()[0].state.depthWrite&&packet.draws()[0].state.depthFunction==0x203,
        "real independent depth-write/depth-function physical pass state survives ownership");
    Fixture corrected(14.f,DirectionalShadowMask::AvatarMask); check(captureOne(corrected)==GrassCheck::Ready,
        "corrected terminal masked draw retries after all atomic admission failures");
    Com<ID3DBlob> vertex,pixel,error; const auto source=nativeDirectionalShadowCasterShader();
    check(SUCCEEDED(D3DCompile(source,std::strlen(source),"avatar-shadow-cpu",nullptr,nullptr,"vs","vs_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&vertex,&error))&&
        SUCCEEDED(D3DCompile(source,std::strlen(source),"avatar-shadow-cpu",nullptr,nullptr,"ps","ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&pixel,&error)),
        "actual extended native shadow VS/PS compiles CPU-only without GL or GPU state");
    std::cout<<"[PASS] System-avatar shadow CPU="<<cpuChecks<<" GPU=0 GL=0 raw45/per-draw/category/scalar/alpha/atomic ownership"<<std::endl;
}
struct AvatarApi:Api { PFNGLGETVERTEXATTRIBIVPROC glGetVertexAttribiv=entry<PFNGLGETVERTEXATTRIBIVPROC>("glGetVertexAttribiv"); };
struct Stock {
    AvatarApi& api; std::array<GLuint,3> programs{}; GLuint color=0,depth=0,fbo=0,vao=0,vbo=0;
    explicit Stock(AvatarApi& observer):api(observer) {
        for(unsigned kind=0;kind<3;++kind) {
            const auto program=api.glCreateProgram(); programs[kind]=program;
            api.attach(program,GL_VERTEX_SHADER,"class1/avatar/avatarSkinV.glsl","");
            if(kind)api.attach(program,GL_VERTEX_SHADER,"class1/objects/nonindexedTextureV.glsl","");
            api.attach(program,GL_VERTEX_SHADER,kind?"class1/deferred/avatarAlphaShadowV.glsl":"class1/deferred/avatarShadowV.glsl","");
            api.attach(program,GL_FRAGMENT_SHADER,kind==0?"class1/deferred/avatarShadowF.glsl":kind==1?
                "class1/deferred/avatarAlphaShadowF.glsl":"class1/deferred/avatarAlphaMaskShadowF.glsl","");
            api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
            if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
            require(linked!=0,"complete unchanged stock avatar skin plus opaque/blend/mask shadow V/F link");
            require(api.glGetAttribLocation(program,"weight")>=0&&api.glGetAttribLocation(program,"weight4")<0&&
                api.glGetAttribLocation(program,"clothing")<0&&api.glGetAttribLocation(program,"diffuse_color")<0&&
                api.glGetUniformLocation(program,"modelview_matrix")<0,"genuine scalar system-avatar shadow family has no cloth/object110/tint/modelView input");
        }
        api.glCreateTextures(GL_TEXTURE_2D,1,&color); api.glTextureStorage2D(color,1,GL_RGBA32F,size,size);
        api.glCreateTextures(GL_TEXTURE_2D,1,&depth); api.glTextureStorage2D(depth,1,GL_DEPTH_COMPONENT32F,size,size);
        api.glCreateFramebuffers(1,&fbo); api.glNamedFramebufferTexture(fbo,GL_COLOR_ATTACHMENT0,color,0);
        api.glNamedFramebufferTexture(fbo,GL_DEPTH_ATTACHMENT,depth,0); api.glNamedFramebufferDrawBuffer(fbo,GL_COLOR_ATTACHMENT0);
        api.glNamedFramebufferReadBuffer(fbo,GL_COLOR_ATTACHMENT0);
        require(api.glCheckNamedFramebufferStatus(fbo,GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"owned source GL D32 full-map oracle framebuffer");
        api.glGenVertexArrays(1,&vao); api.glGenBuffers(1,&vbo); api.glBindVertexArray(vao);
    }
    unsigned kind(const Fixture& input) const { return input.state.mask==DirectionalShadowMask::Opaque?0u:
        input.state.mask==DirectionalShadowMask::AvatarBlend?1u:2u; }
    GLuint bind(const Fixture& input) {
        const auto program=programs[kind(input)]; api.glUseProgram(program); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(input.vertices),input.vertices.data(),GL_STATIC_DRAW);
        auto clip=input.matrices.modelViewProjection; for(unsigned c=0;c<4;++c)clip[8+c]=2*clip[8+c]-clip[12+c];
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,clip.data());
        api.glUniform4fv(api.glGetUniformLocation(program,"matrixPalette"),45,input.avatarPose.palette[0].data());
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        api.glUniform1f(api.glGetUniformLocation(program,"minimum_alpha"),input.state.minimumAlpha);
        if(input.uploadWidth)api.glUniform1f(api.glGetUniformLocation(program,"shadow_target_width"),input.state.shadowTargetWidth);
        const V4 colorValue{{.125f,.25f,.375f,input.state.avatarAlpha}};
        api.glUniform4fv(api.glGetUniformLocation(program,"color"),1,colorValue.data());
        const auto attribute=[&](const char* name,unsigned count,std::size_t offset) {
            const auto location=api.glGetAttribLocation(program,name); if(location<0)return;
            api.glEnableVertexAttribArray(static_cast<GLuint>(location));
            api.glVertexAttribPointer(static_cast<GLuint>(location),count,GL_FLOAT,GL_FALSE,sizeof(GrassVertex),reinterpret_cast<const void*>(offset)); };
        attribute("position",3,offsetof(GrassVertex,position)); attribute("weight",1,offsetof(GrassVertex,weights));
        attribute("texcoord0",2,offsetof(GrassVertex,uv)); attribute("normal",3,offsetof(GrassVertex,normal));
        glDisable(GL_BLEND); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_RASTERIZER_DISCARD);
        for(unsigned plane=0;plane<8;++plane)glDisable(GL_CLIP_DISTANCE0+plane);
        if(input.state.depthTest)glEnable(GL_DEPTH_TEST);else glDisable(GL_DEPTH_TEST);
        glDepthFunc(input.state.depthFunction); glDepthMask(input.state.depthWrite?GL_TRUE:GL_FALSE);
        if(input.state.depthClamp)glEnable(GL_DEPTH_CLAMP);else glDisable(GL_DEPTH_CLAMP);
        if(input.state.cullEnabled)glEnable(GL_CULL_FACE);else glDisable(GL_CULL_FACE);
        glCullFace(input.state.cullFace); glFrontFace(input.state.frontFace); glDepthRange(0,1);
        if(input.state.polygonOffsetFill) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(input.state.polygonOffsetFactor,input.state.polygonOffsetUnits); }
        else glDisable(GL_POLYGON_OFFSET_FILL);
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE); glViewport(0,0,size,size);
        GLuint texture=0;
        if(kind(input)) {
            glGenTextures(1,&texture); api.glActiveTexture(GL_TEXTURE0+7); glBindTexture(GL_TEXTURE_2D,texture);
            const auto& mip=input.texture.mips[0]; glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
            std::array<GLint,4> swizzle{}; for(unsigned c=0;c<4;++c)swizzle[c]=static_cast<GLint>(input.state.textureSwizzle[c]);
            glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data()); api.glBindSampler(7,0);
            api.glUniform1i(api.glGetUniformLocation(program,"diffuseMap"),7);
        }
        return texture;
    }
    Fixture observed(Fixture input) {
        const auto texture=bind(input); const auto program=programs[kind(input)]; api.glActiveTexture(GL_TEXTURE0+3);
        DirectionalShadowDrawState state; GrassDrawMatrices matrices; DirectionalShadowAvatarPose pose;
        M4 animation{}; std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
        const bool ok=captureAvatarShadowDrawState(api,program,input.state.mask,state,matrices,pose,animation,
            textures,samplers,diagnostic,input.state.polygonOffsetDepthUnit,true,true,{size,size});
        if(!ok)std::cerr<<"stock observation: "<<diagnostic<<std::endl;
        require(ok&&pose.enabled&&pose.palette==input.avatarPose.palette,"actual linked source capture owns all raw45 rows and scalar effective attribute");
        GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        require(active==GL_TEXTURE0+3&&textures.size()==(kind(input)?1u:0u),"stock avatar shadow capture restores shuffled source active texture unit");
        if(kind(input)) {
            require(textures[0]==texture&&samplers[0]==0,"actual alpha shadow diffuseMap selects effective unit7 image");
            SkyTextureSnapshot captured; std::array<GLint,4> swizzle{};
            require(captureSkyTexture2D(api,texture,0,false,SkyTextureRole::Environment,input.texture.resource,captured,&diagnostic,&swizzle)==SkyTextureCheck::Ready,
                "source diffuse image/filter/swizzle bytes are observed independently for shadow packing");
            input.texture=std::move(captured); for(unsigned c=0;c<4;++c)state.textureSwizzle[c]=swizzle[c];
        }
        input.state=state; input.matrices=std::move(matrices); input.avatarPose=pose; input.animation=animation;input.uploadWidth=true;
        glDeleteTextures(1,&texture); return input;
    }
    std::vector<float> draw(const std::vector<Fixture>& inputs) {
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glDepthMask(GL_TRUE); const float clear=1; api.glClearNamedFramebufferfv(fbo,GL_DEPTH,0,&clear);
        for(const auto& input:inputs) {
            const auto texture=bind(input); std::array<GrassVertex,6> expanded{};
            for(unsigned i=0;i<6;++i)expanded[i]=input.vertices[input.indices[i]];
            api.glBufferData(GL_ARRAY_BUFFER,sizeof(expanded),expanded.data(),GL_STATIC_DRAW);
            glDrawArrays(GL_TRIANGLES,0,6); glDeleteTextures(1,&texture);
        }
        std::vector<float> bottom(size*size),top(size*size); glPixelStorei(GL_PACK_ALIGNMENT,4);
        glReadPixels(0,0,size,size,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x)top[y*size+x]=bottom[(size-1-y)*size+x];
        require(glGetError()==GL_NO_ERROR&&debugErrors==0,"unchanged source avatar shadow V/F D32 execution and GL debug are clean"); return top;
    }
    std::array<std::vector<float>,4> draw(const Inputs& inputs) { std::array<std::vector<float>,4> result;
        for(unsigned c=0;c<4;++c)result[c]=draw(inputs[c]); return result; }
    ~Stock() { api.glUseProgram(0); for(auto program:programs)api.glDeleteProgram(program);
        api.glBindVertexArray(0);api.glDeleteBuffers(1,&vbo);api.glDeleteVertexArrays(1,&vao);
        api.glBindFramebuffer(GL_FRAMEBUFFER,0);api.glDeleteFramebuffers(1,&fbo);glDeleteTextures(1,&depth);glDeleteTextures(1,&color); }
};
// Only the caster-map oracle changes: complete stock GL replaces the old CPU
// quad rasterizer. Original independent receiving and final HDR bounds remain.
static Result renderOwned(ID3D12Device* device,ID3D12CommandQueue* queue,Inputs inputs,
    const std::array<std::vector<float>,4>& expected,bool held=false) {
    auto snapshot=own(inputs); auto shadows=std::make_unique<DirectionalShadowRenderer>(); std::string diagnostic;
    require(SUCCEEDED(shadows->create(device,snapshot,&diagnostic))&&shadows->drawCount()==snapshot.draws().size(),"native renderer owns every system-avatar draw and its raw45 bank");
    snapshot.clear(); inputs={}; // Actual CPU producers expire before recording.
    Receiver receiver; receiver.create(device,queue,.75f); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"avatar cast/receive direct command generation");
    CloudReadback originalDiffuseReadback,originalNormalReadback;
    require(SUCCEEDED(originalDiffuseReadback.create(device,receiver.input.diffuse(),size,size))&&SUCCEEDED(originalDiffuseReadback.record(commands.list(),receiver.input.diffuse()))&&
        SUCCEEDED(originalNormalReadback.create(device,receiver.input.normal(),size,size))&&SUCCEEDED(originalNormalReadback.record(commands.list(),receiver.input.normal())),"original native receiver bytes observed before avatar casts");
    require(SUCCEEDED(shadows->record(commands.list())),"actual native avatar opaque/blend/mask caster commands record");
    TerrainDeferredSceneFrame deferred; DirectionalShadowVisibilityFrame visibility;
    require(SUCCEEDED(deferred.record(device,commands.list(),receiver.input))&&SUCCEEDED(visibility.record(device,commands.list(),*shadows,deferred,nullptr,&diagnostic)),"original receiving stage consumes newly cast native maps");
    TerrainLightingDiagnosticFrame lighting; const auto lp=lightingParameters();
    { LegacyDiagnosticScope legacy(device); require(SUCCEEDED(lighting.record(device,commands.list(),deferred,lp,&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,false,&visibility)),"actual final HDR consumes native avatar shadow visibility"); }
    std::array<CloudReadback,4> mapReads; CloudReadback visRead,depthRead,diffuseRead,normalRead,litRead;
    for(unsigned c=0;c<4;++c) { auto* map=shadows->resource(c); transition(commands.list(),map,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(mapReads[c].create(device,map,size,size))&&SUCCEEDED(mapReads[c].record(commands.list(),map)),"all four actual native D32 avatar map readbacks"); }
    transition(commands.list(),visibility.resource(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.depth(),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.resource(0),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(commands.list(),deferred.resource(2),shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(visRead.create(device,visibility.resource(),size,size))&&SUCCEEDED(visRead.record(commands.list(),visibility.resource()))&&
        SUCCEEDED(depthRead.create(device,deferred.depth(),size,size))&&SUCCEEDED(depthRead.record(commands.list(),deferred.depth()))&&
        SUCCEEDED(diffuseRead.create(device,deferred.resource(0),size,size))&&SUCCEEDED(diffuseRead.record(commands.list(),deferred.resource(0)))&&
        SUCCEEDED(normalRead.create(device,deferred.resource(2),size,size))&&SUCCEEDED(normalRead.record(commands.list(),deferred.resource(2)))&&
        SUCCEEDED(litRead.create(device,lighting.color(),size,size))&&SUCCEEDED(litRead.record(commands.list(),lighting.color())),"native receiver depth/MRT/HDR readbacks");
    auto retained=shadows->retainDependencies(); require(!retained.empty(),"shadow dependencies expose explicit GPU ownership");
    shadows.reset(); // Final renderer owner expires; retained bridge owners carry generation.
    Com<ID3D12Fence> gate;
    if(held)require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"hold actual caster/receiver final GPU fence after producer destruction");
    require(SUCCEEDED(commands.submit()),"submit immutable avatar generation");
    if(held) { require(commands.ready()==E_PENDING&&commands.begin()==E_PENDING,"held avatar generation cannot reset/reuse its command owner");
        require(SUCCEEDED(gate->Signal(1)),"release authoritative held final-use fence"); }
    require(SUCCEEDED(commands.wait(30000)),"all retained raw45 palettes/images/resources retire after authoritative GPU completion");
    Result result; for(unsigned c=0;c<4;++c) { require(SUCCEEDED(mapReads[c].copyR32f(result.maps[c])),"decode native avatar D32");
        for(std::size_t i=0;i<expected[c].size();++i)close(result.maps[c][i],expected[c][i],"full unchanged stock GL avatar shadow D32 vs native D32 map",.0000002f); }
    retained.clear(); require(SUCCEEDED(visRead.copyR32f(result.visibility))&&SUCCEEDED(depthRead.copyR32f(result.depth))&&
        SUCCEEDED(diffuseRead.copyRgba32f(result.diffuse))&&SUCCEEDED(normalRead.copyRgba32f(result.normal))&&SUCCEEDED(litRead.copyRgba32f(result.lit)),"decode native avatar receiving result");
    std::vector<float> originalDiffuse,originalNormal;
    require(SUCCEEDED(originalDiffuseReadback.copyRgba32f(originalDiffuse))&&SUCCEEDED(originalNormalReadback.copyRgba32f(originalNormal))&&originalDiffuse==result.diffuse&&originalNormal==result.normal,
        "avatar casting and receiving preserve original native diffuse and encoded normal bytes exactly");
    for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x) { const auto i=y*size+x;
        close(result.depth[i],.75f,"avatar shadows preserve original receiver D32 bound",.0000001f);
        const float wantedVisibility=visibilityOracle(parameters(),expected,x,y,.75f);
        close(result.visibility[i],wantedVisibility,"avatar GL-map oracle through original native independent PCF/eye/top-left gate",.006f);
        V4 diffuse{},normal{};std::copy_n(result.diffuse.data()+i*4,4,diffuse.data());std::copy_n(result.normal.data()+i*4,4,normal.data());
        const auto wanted=shadeTerrainLightingDiagnostic(diffuse,normal,.75f,lp,wantedVisibility);
        for(unsigned c=0;c<4;++c)close(result.lit[i*4+c],wanted[c],"avatar cast through original final HDR oracle bound",.006f);
    }
    return result;
}
static unsigned difference(const std::vector<float>& a,const std::vector<float>& b) { unsigned result=0;
    for(std::size_t i=0;i<a.size();++i)if(std::fabs(a[i]-b[i])>.0000002f)++result;return result; }
static Result pair(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue,const Inputs& inputs,const char* label,bool held=false) {
    const auto source=stock.draw(inputs); const auto result=renderOwned(device,queue,inputs,source,held); unsigned covered=0;
    for(float depth:source[0])covered+=depth<1; coveredPixels+=covered;++pairs;
    std::cout<<"[PASS] Actual stock avatar shadow "<<label<<" sourceCovered="<<covered<<" four D32/full PCF/HDR + exact receiver preservation"<<std::endl;return result;
}
static void cases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture defaultWidth(.5f,DirectionalShadowMask::AvatarMask);defaultWidth.uploadWidth=false;
    defaultWidth=stock.observed(defaultWidth);require(defaultWidth.state.shadowTargetWidth==0,
        "genuine newly linked avatar program retains actual unuploaded shadow_target_width default0");
    pair(stock,device,queue,all({defaultWidth}),"genuine unuploaded linked target width0 stripe");
    for(float weight:{0.f,.5f,13.75f,14.f}) { auto input=stock.observed(Fixture(weight)); const auto result=pair(stock,device,queue,all({input}),"raw45 axis-bank scalar integer/fraction/terminal14");
        require(*std::min_element(result.maps[0].begin(),result.maps[0].end())<1,"scalar weight fixture really casts opaque pixels"); }
    auto bank=stock.observed(Fixture(14.f)); const auto decisive=pair(stock,device,queue,all({bank}),"exact terminal rows14/29/44 retained",true);
    auto wrong=bank;wrong.avatarPose.palette[14]=bank.avatarPose.palette[13];wrong.avatarPose.palette[29]=bank.avatarPose.palette[28];wrong.avatarPose.palette[44]=bank.avatarPose.palette[43];
    const auto wrongResult=pair(stock,device,queue,all({wrong}),"wrong terminal palette negative");
    require(difference(decisive.maps[0],wrongResult.maps[0])>64&&difference(decisive.visibility,wrongResult.visibility)>24&&difference(decisive.lit,wrongResult.lit)>24,
        "wrong adjacent bank is decisively different in actual map silhouette/depth, visibility and final HDR");
    auto blend=stock.observed(Fixture(.5f,DirectionalShadowMask::AvatarBlend));blend.part=DirectionalShadowAvatarPart::Hair;
    auto mask=stock.observed(Fixture(.5f,DirectionalShadowMask::AvatarMask));mask.part=DirectionalShadowAvatarPart::Lashes;
    const auto raw=pair(stock,device,queue,all({mask}),"raw .05 equality and actual clip stripe");
    require(std::count(raw.maps[0].begin(),raw.maps[0].end(),1.f)>0&&*std::min_element(raw.maps[0].begin(),raw.maps[0].end())<1,
        "mask source includes actual totally-transparent discard, striped below cutoff and surviving equality/opaque alpha");
    blend.state.avatarAlpha=.5f;const auto colored=pair(stock,device,queue,all({blend}),"blend color alpha multiplies source texture");
    mask.state.avatarAlpha=.5f;const auto ignored=pair(stock,device,queue,all({mask}),"mask source ignores blend uniform color");
    require(ignored.maps==raw.maps&&difference(colored.maps[0],raw.maps[0])>16,"literal color alpha affects blend while mask remains exact source texture alpha");
    auto shifted=mask;shifted.animation[3]=.5f;const auto animated=pair(stock,device,queue,all({shifted}),"animated source UV texture matrix");
    require(difference(animated.maps[0],raw.maps[0])>24,"source UV animation decisively changes avatar alpha shadow footprint");
    auto equality=mask;equality.state.minimumAlpha=.75f;const auto exactCutoff=pair(stock,device,queue,all({equality}),"literal minimum_alpha equality survives");
    auto cutoff=equality;cutoff.state.minimumAlpha=std::nextafter(.75f,1.f);const auto wrongCutoff=pair(stock,device,queue,all({cutoff}),"nextafter minimum cutoff negative stripe");
    require(difference(wrongCutoff.maps[0],exactCutoff.maps[0])>24,"nextafter minimum cutoff negative changes actual equality striping instead of trivially passing");
    // Keep the target width fixed while a perspective projection changes the
    // varying numerator and denominator. Screen-x-only/floor approximations fail.
    auto perspective=mask; perspective.matrices.modelViewProjection[12]=.25f;
    pair(stock,device,queue,all({perspective}),"perspective target_pos_x/pos_w stripe semantics");
    auto selected=mask;selected.state.textureSwizzle[3]=6403;pair(stock,device,queue,all({selected}),"actual selected image alpha swizzle");
    auto first=bank,second=bank;first.avatarPose.palette[14][3]=-.375f;first.avatarPose.palette[44][3]=.0625f;
    second.avatarPose.palette[14][3]=.375f;second.avatarPose.palette[44][3]=.25f;second.part=DirectionalShadowAvatarPart::Skirt;
    first.state.depthFunction=second.state.depthFunction=0x207;
    const auto chronological=pair(stock,device,queue,all({first,second}),"adjacent same geometry distinct per-draw raw45 banks in exact order",true);
    const auto reversed=pair(stock,device,queue,all({second,first}),"reversed physical depth-always pass negative");
    require(difference(chronological.maps[0],reversed.maps[0])>48,"draw order is numerically meaningful with overlapping independent banks and depth-always passes");
    auto readonly=mask;readonly.state.depthWrite=false;const auto untouched=pair(stock,device,queue,all({readonly}),"actual read-only shadow physical pass");
    require(std::all_of(untouched.maps[0].begin(),untouched.maps[0].end(),[](float value){return value==1;}),"read-only avatar shadow pass never writes depth");
    auto cull=bank;cull.state.cullEnabled=true;cull.state.cullFace=0x404;pair(stock,device,queue,all({cull}),"actual front-cull physical pass");
    // Slope-only offset is independent of floating-depth GL implementation's
    // units scale; captured native D24 depth-unit metadata remains literal.
    auto biased=bank;for(auto& vertex:biased.vertices)vertex.position[2]=vertex.position[0]<0?.125f:.375f;
    biased.state.polygonOffsetFill=true;biased.state.polygonOffsetFactor=1;biased.state.polygonOffsetUnits=0;biased.state.polygonOffsetDepthUnit=0x1p-23f;
    biased=stock.observed(biased);pair(stock,device,queue,all({biased}),"actual sloped stock/native polygon depth bias");
}
static void projectors(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture a=stock.observed(Fixture(14.f)),b(13.75f,DirectionalShadowMask::AvatarBlend);
    b.avatarPose.palette[14][3]=.25f;b.avatarPose.palette[44][3]=.3125f;b=stock.observed(b);
    b.part=DirectionalShadowAvatarPart::Skirt;b.state.avatarAlpha=.5f;
    const std::array<std::vector<float>,2> expected{{stock.draw(std::vector<Fixture>{a}),stock.draw(std::vector<Fixture>{b})}};
    const auto directional=parameters();ProjectorShadowParameters p;p.identity={801,1,99891,1};p.extent={size,size};p.enabled=true;p.activeSlots={{true,true}};
    p.inverseProjection=directional.inverseProjection;p.clip=directional.clip;for(unsigned c=0;c<2;++c){p.cascadeExtent[c]={size,size};p.eyeToShadow[c]=directional.eyeToShadow[c];}
    std::array<DirectionalShadowCasterSource,2> draws{{a.source(99892),b.source(99893)}};
    std::array<DirectionalShadowCascadeSource,2> sources{{{true,&draws[0],1},{true,&draws[1],1}}};ProjectorShadowSnapshot packet;
    require(packet.capture(p,sources)==GrassCheck::Ready&&packet.draws()[0].avatarPose.palette!=packet.draws()[1].avatarPose.palette,
        "both genuine projector slots retain independent scalar45 avatar draw packets");
    auto renderer=std::make_unique<ProjectorShadowRenderer>();std::string diagnostic;require(SUCCEEDED(renderer->create(device,packet,&diagnostic)),"shared two-projector avatar shadow renderer creates");
    packet.clear();a=Fixture{};b=Fixture{};draws={};CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(renderer->record(commands.list())),"both projector scalar avatar caster passes record after source destruction");
    std::array<CloudReadback,2> reads;for(unsigned c=0;c<2;++c){auto* map=renderer->resource(c);transition(commands.list(),map,shaderRead,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[c].create(device,map,size,size))&&SUCCEEDED(reads[c].record(commands.list(),map)),"two projector D32 source comparison readbacks");}
    auto owners=renderer->retainDependencies();renderer.reset();Com<ID3D12Fence> gate;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(commands.submit())&&commands.ready()==E_PENDING,
        "two projector native owners expire while explicit dependencies retain a held GPU generation");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(commands.wait(30000)),"two projector held generation retires");
    for(unsigned c=0;c<2;++c){std::vector<float> result;require(SUCCEEDED(reads[c].copyR32f(result)),"projector D32 decode");
        for(std::size_t i=0;i<result.size();++i)close(result[i],expected[c][i],"actual unchanged stock scalar avatar opaque/blend shadows vs two native projector slots",.0000002f);}
    owners.clear();std::cout<<"[PASS] Both projector avatar slots: complete stock GL -> native D32, distinct raw45 banks and held-fence ownership"<<std::endl;
}
static void debugGate(ID3D12InfoQueue* messages) {
    unsigned baselineClear=0,baselineSampler=0,unexpected=0;
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"retain every avatar debug message for classification");
    for(UINT64 i=0;i<messages->GetNumStoredMessages();++i){SIZE_T bytes=0;require(SUCCEEDED(messages->GetMessage(i,nullptr,&bytes)),"avatar debug message size");
        std::vector<unsigned char> storage(bytes);auto* m=reinterpret_cast<D3D12_MESSAGE*>(storage.data());require(SUCCEEDED(messages->GetMessage(i,m,&bytes)),"avatar debug message read");
        if(m->Severity<=D3D12_MESSAGE_SEVERITY_ERROR){std::cerr<<m->pDescription<<std::endl;require(false,"new avatar shadow D3D12 error/corruption");}
        if(m->Severity==D3D12_MESSAGE_SEVERITY_WARNING){const bool baseline=std::any_of(legacyMessageRanges.begin(),legacyMessageRanges.end(),[i](const auto& range){return i>=range.first&&i<range.second;});
            if(baseline&&std::strstr(m->pDescription,"did not pass any clear value to resource creation"))++baselineClear;
            else if(baseline&&std::strstr(m->pDescription,"ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter"))++baselineSampler;
            else{++unexpected;std::cerr<<"Unclassified avatar warning ID="<<m->ID<<": "<<m->pDescription<<std::endl;}}}
    require(unexpected==0,"avatar new/unclassified D3D12 warnings");
    std::cout<<"[PASS] Avatar casting debug: errors=0 discarded=0 new/unclassified="<<unexpected<<" exact unchanged receiver/lighting call ranges optimized-clear="<<baselineClear<<" noncomparison-sampler="<<baselineSampler<<std::endl;
}
}
int main(int argc,char** argv) {
    avatar_shadow_test::cpu();if(argc==2&&std::strcmp(argv[1],"--cpu-only")==0)return 0;
    Context context;avatar_shadow_test::AvatarApi api;avatar_shadow_test::Stock stock(api);
    Com<ID3D12Debug> layer;require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&layer))),"avatar shadow D3D12 debug interface");layer->EnableDebugLayer();
    Com<IDXGIFactory6> factory;Com<IDXGIAdapter1> adapter;Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"avatar shadow native DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i){DXGI_ADAPTER_DESC1 desc={};adapter->GetDesc1(&desc);
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))))break;adapter.Reset();}
    require(device!=nullptr,"avatar shadow hardware native device");Com<ID3D12InfoQueue> messages;require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(100000)),"full avatar shadow debug queue");primaryMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={};Com<ID3D12CommandQueue> queue;require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"avatar shadow native direct queue");
    avatar_shadow_test::cases(stock,device.Get(),queue.Get());avatar_shadow_test::projectors(stock,device.Get(),queue.Get());
    require(glGetError()==GL_NO_ERROR&&debugErrors==0,"stock GL avatar caster debug errors absent");avatar_shadow_test::debugGate(messages.Get());
    std::cout<<"[PASS] Genuine avatar casting stock/native pairs="<<avatar_shadow_test::pairs<<" covered="<<avatar_shadow_test::coveredPixels<<" mapBound=2e-7 receiverD32Bound=1e-7 PCF/HDRBound=.006"<<std::endl;return 0;
}
