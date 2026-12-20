// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_native_impostor_atlas.h"
#include "../firedodo_native_impostor_billboard.h"
// Reuse authored source geometry and the complete current stock avatar shader
// linker. Neither observer's material/depth pixels become native inputs.
#pragma push_macro("main")
#undef main
#define main impostorUnusedAvatarMain
#include "firedodo_native_avatar_test.cpp"
#undef main
#pragma pop_macro("main")

namespace impostor_test {
namespace inherited=avatar_test;
namespace gl=inherited::gl;
namespace accepted=inherited::accepted;
using Fixture=inherited::Fixture;
using Pixel=inherited::Pixel;
constexpr unsigned side=inherited::side;
using Pixels=std::array<Pixel,side*side>;
struct Image { std::array<Pixels,4> planes{}; std::array<float,side*side> depth{}; };
static unsigned cpuChecks=0,atlasPairs=0,billboardPairs=0,coveredPixels=0;
static unsigned shortcutControls=0,paletteControls=0,clothControls=0,normalFlagControls=0,orientationControls=0;
static std::vector<std::pair<UINT64,UINT64>> samplerSpans,clearSpans;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&barrier);
}
static ImpostorGenerationSource source(const std::vector<Fixture>& fixtures,Id generation=1,unsigned width=side,unsigned height=side) {
    ImpostorGenerationSource result; result.identity={1701,1702,generation,1703};
    auto generationFixtures=fixtures; for(auto& fixture:generationFixtures) fixture.state.scope=AvatarDrawScope::ImpostorGeneration;
    result.avatar=inherited::snapshot(generationFixtures); result.view=inherited::view(generationFixtures); result.view.width=width; result.view.height=height;
    result.census.complete=true; for(const auto& fixture:generationFixtures) {
        result.census.transparentBodyDraws+=fixture.state.transparentBody;
        result.census.opaqueBodyDraws+=fixture.pose.body&&!fixture.state.transparentBody; result.census.rigidEyeDraws+=!fixture.pose.body;
    }
    return result;
}
static Fixture flatBody(float depth=.4f,bool cloth=false) {
    Fixture result(true,cloth); result.state.minimumAlpha=.2f;
    result.pose.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,0,depth,0,0,0,1}};
    for(unsigned i=0;i<15;++i) { result.pose.palette[i]={{1,0,0,0}}; result.pose.palette[i+15]={{0,1,0,0}}; result.pose.palette[i+30]={{0,0,1,0}}; }
    return result;
}
static void cpu() {
    auto valid=source({flatBody()}); check(valid.valid(),"complete opaque system body source is deep-owned and admissible without GL/device creation");
    for(unsigned mode=0;mode<13;++mode) { auto bad=valid;
        switch(mode) {
        case 0: bad.identity.avatar=0; break;
        case 1: bad.identity.backend=0; break;
        case 2: bad.identity.generation=0; break;
        case 3: bad.census.complete=false; break;
        case 4: bad.census.unsupportedDraws=1; break;
        case 5: bad.census.transparentDraws=1; break;
        case 6: bad.census.attachmentDraws=1; break;
        case 7: bad.census.opaqueBodyDraws=2; break;
        case 8: bad.census.rigidEyeDraws=1; break;
        case 9: bad.view.width=513; break;
        case 10: bad.view.clear[0]=.1f; break;
        case 11: bad.view.matrices[0].body=false; break;
        default: bad.view.matrices[0].palette[14][0]=std::numeric_limits<float>::quiet_NaN(); break;
        }
        check(!bad.valid()&&valid.valid(),"unsupported/incomplete cache source rejects without altering independent corrected generation");
    }
    check(!source({Fixture(false,false)}).valid(),"rigid eyes alone cannot certify whole opaque avatar generation");
    auto silhouette=valid; silhouette.census.silhouette=true; check(!silhouette.valid(),"muted/complex/RLV color-overriding silhouettes remain outside opaque foundation");
    ImpostorGenerationSequence sequence; check(sequence.accept(valid.identity),"first lineage generation publishes CPU metadata");
    check(!sequence.accept(valid.identity)&&sequence.last().generation==1,"duplicate source generation refuses atomically");
    for(unsigned field=0;field<3;++field) { auto changed=valid.identity;
        if(field==0) ++changed.avatar; else if(field==1) ++changed.resource; else ++changed.backend;
        changed.generation=2; check(!sequence.accept(changed)&&sequence.last().generation==1,"avatar/resource/backend lineage mismatch cannot replace a cache");
    }
    auto next=valid.identity; next.generation=2; check(sequence.accept(next)&&!sequence.accepts(valid.identity),"monotonic generation admits newer same-lineage cache and rejects stale retry");
    NativeImpostorAtlas fresh; check(!fresh.output(0)&&!fresh.depthOutput()&&!fresh.readbackCommands(),"uncreated native atlas exposes no speculative image or depth");
    NativeImpostorBillboardFrame consumer; check(!consumer.output(0)&&!consumer.depthOutput()&&!consumer.readbackCommands(),"uncreated native billboard exposes no speculative scene");
    ImpostorBillboardFrame frame; check(!frame.valid(),"CPU-only empty billboard frame has no native cache lease");
    ImpostorBillboardState state; check(state.valid(),"source terminal default .01 alpha/LEQUAL/color masks admits");
    state.minimumAlpha=-.01f; check(!state.valid(),"terminal invalid raw cutoff rejects before commands");
    state={}; state.depthFunction=0; check(!state.valid(),"terminal invalid depth comparison rejects before commands");
    std::array<ImpostorBillboardVertex,6> geometry{}; check(captureImpostorBillboardVertices({{0,0,2}},{{0,0,0}},{{0,.6f,.8f}},{{.5f,.75f}},geometry),"actual six billboard source vertices derive from current camera and cached half dimensions");
    check(std::fabs(geometry[0].position[0]-.3f)<.000001f&&std::fabs(geometry[0].position[1]+.45f)<.000001f&&geometry[0].uv==std::array<float,2>{{0,0}},"source cross products retain their authored length and exact six UV/order mapping");
    const auto preserved=geometry; check(!captureImpostorBillboardVertices({{0,0,0}},{{0,0,0}},{{0,1,0}},{{1,1}},geometry)&&geometry[0].position==preserved[0].position,"undefined camera direction rejects atomically without fabricated billboard");
    std::cout<<"[PASS] Impostor foundation CPU="<<cpuChecks<<" devices=0 GLContexts=0 viewerIntegrationClaim=0"<<std::endl;
}

struct GlTargets {
    inherited::Stock& stock; GLuint fbo=0,depth=0; std::array<GLuint,4> colors{}; unsigned count=0;
    GlTargets(inherited::Stock& owner,bool atlas,GLint diffuseOverride=0):stock(owner),count(atlas?3u:4u) {
        auto& api=stock.api; api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(static_cast<GLsizei>(count),colors.data());
        for(unsigned plane=0;plane<count;++plane) { glBindTexture(GL_TEXTURE_2D,colors[plane]);
            const GLint format=plane==0?(diffuseOverride?diffuseOverride:(atlas?GL_RGBA8:GL_RGBA16F)):(plane==1?GL_RGBA8:(plane==2?GL_RGBA16:GL_RGBA16F));
            glTexImage2D(GL_TEXTURE_2D,0,format,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_MIRRORED_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_MIRRORED_REPEAT);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+plane,GL_TEXTURE_2D,colors[plane],0);
        }
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,atlas?GL_DEPTH_COMPONENT24:GL_DEPTH_COMPONENT32F,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent GL-generation atlas/D24 or terminal HDR/D32 framebuffer");
    }
    void bind(bool clear=true) {
        stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); stock.api.glBindVertexArray(stock.vao); glViewport(0,0,side,side);
        auto buffers=gl::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers"); const GLenum outputs[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3}; buffers(static_cast<GLsizei>(count),outputs);
        auto mask=gl::entry<PFNGLCOLORMASKIPROC>("glColorMaski"); for(unsigned plane=0;plane<4;++plane) mask(plane,GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
        if(clear) { glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); }
    }
    Image read() const {
        Image result; for(unsigned plane=0;plane<count;++plane) { std::vector<float> bottom(side*side*4); glReadBuffer(GL_COLOR_ATTACHMENT0+plane); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,bottom.data());
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned c=0;c<4;++c) result.planes[plane][y*side+x][c]=bottom[((side-1-y)*side+x)*4+c]; }
        std::array<float,side*side> bottom{}; glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result.depth[y*side+x]=bottom[(side-1-y)*side+x];
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"stock GL generation and terminal observe clean material/depth pixels"); return result;
    }
    ~GlTargets() { stock.api.glBindFramebuffer(GL_FRAMEBUFFER,stock.fbo); stock.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(static_cast<GLsizei>(count),colors.data()); glDeleteTextures(1,&depth); }
};
struct Oracle:inherited::Stock {
    GLuint maskProgram=0,terminalProgram=0,wrongNormalProgram=0;
    Oracle() {
        maskProgram=api.glCreateProgram(); const std::string debugPrefix="#version 420 core\n";
        attach(maskProgram,GL_VERTEX_SHADER,debugPrefix+alpha_ssr_test::sourceFile("class1/interface/debugV.glsl"));
        attach(maskProgram,GL_FRAGMENT_SHADER,debugPrefix+alpha_ssr_test::sourceFile("class1/interface/debugF.glsl"));
        outputLocation(maskProgram,0,"frag_color"); link(maskProgram,"complete unchanged viewer debugV/F for final GREATER impostor coverage mask");
        terminalProgram=api.glCreateProgram(); const auto prefix=prefixSimple();
        attach(terminalProgram,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/impostorV.glsl"));
        attach(terminalProgram,GL_FRAGMENT_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/impostorF.glsl"));
        outputLocation(terminalProgram,0,"frag_data"); link(terminalProgram,"complete unchanged main deferred impostorV/F links without replaced shader entry or scene-image input");
        // Negative control only. The positive oracle always executes the
        // unchanged file above. Copying cached normal W is a different policy.
        wrongNormalProgram=api.glCreateProgram(); attach(wrongNormalProgram,GL_VERTEX_SHADER,prefix+alpha_ssr_test::sourceFile("class1/deferred/impostorV.glsl"));
        auto wrongSource=alpha_ssr_test::sourceFile("class1/deferred/impostorF.glsl"); const std::string flag="vec4(norm.xyz, GBUFFER_FLAG_HAS_ATMOS)"; const auto at=wrongSource.find(flag);
        require(at!=std::string::npos,"explicit wrong-normal-W control locates exact current source assignment"); wrongSource.replace(at,flag.size(),"vec4(norm.xyz, norm.w)");
        attach(wrongNormalProgram,GL_FRAGMENT_SHADER,prefix+wrongSource); outputLocation(wrongNormalProgram,0,"frag_data"); link(wrongNormalProgram,"negative cached-normal-W terminal control");
    }
    // The real generation path enables inherited indexed MRT blending around
    // the same deferred/avatar program. The inherited opaque test helper
    // disables blending, so issue the actual source draw here with observed
    // per-target factors/equations, masks and scalar45 streams intact.
    void draw(const Fixture& input) {
        const auto texture=bind(input); std::array<AvatarVertex,6> inputs{};
        for(unsigned i=0;i<6;++i) inputs[i]=input.vertices[input.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer);
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(inputs),inputs.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto setup=[&](const char* name,unsigned count,std::size_t offset) {
            const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,count,GL_FLOAT,GL_FALSE,sizeof(AvatarVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location);
        };
        setup("position",3,offsetof(AvatarVertex,position)); setup("normal",3,offsetof(AvatarVertex,normal));
        setup("texcoord0",2,offsetof(AvatarVertex,uv)); setup("weight",1,offsetof(AvatarVertex,weight)); setup("clothing",4,offsetof(AvatarVertex,clothing));
        const auto enableIndexed=gl::entry<PFNGLENABLEIPROC>("glEnablei"),disableIndexed=gl::entry<PFNGLDISABLEIPROC>("glDisablei");
        const auto factors=gl::entry<PFNGLBLENDFUNCSEPARATEIPROC>("glBlendFuncSeparatei");
        const auto equations=gl::entry<PFNGLBLENDEQUATIONSEPARATEIPROC>("glBlendEquationSeparatei");
        const auto constant=gl::entry<PFNGLBLENDCOLORPROC>("glBlendColor");
        constant(input.state.blendConstant[0],input.state.blendConstant[1],input.state.blendConstant[2],input.state.blendConstant[3]);
        constexpr std::array<GLenum,6> names{{GL_BLEND_SRC_RGB,GL_BLEND_DST_RGB,GL_BLEND_SRC_ALPHA,GL_BLEND_DST_ALPHA,GL_BLEND_EQUATION_RGB,GL_BLEND_EQUATION_ALPHA}};
        for(unsigned role=0;role<4;++role) {
            const auto& blend=input.state.blends[role]; if(blend.enabled) enableIndexed(GL_BLEND,role); else disableIndexed(GL_BLEND,role);
            factors(role,blend.sourceRgb,blend.destinationRgb,blend.sourceAlpha,blend.destinationAlpha); equations(role,blend.equationRgb,blend.equationAlpha);
            const std::array<std::uint32_t,6> expected{{blend.sourceRgb,blend.destinationRgb,blend.sourceAlpha,blend.destinationAlpha,blend.equationRgb,blend.equationAlpha}};
            require((observation.glIsEnabledi(GL_BLEND,role)!=0)==blend.enabled,"source indexed MRT blend enable is observed at the physical draw");
            for(unsigned field=0;field<names.size();++field) { GLint observed=0; observation.glGetIntegeri_v(names[field],role,&observed);
                require(static_cast<std::uint32_t>(observed)==expected[field],"effective GL per-target RGB/alpha factors and equations are preserved verbatim"); }
        }
        std::array<float,4> observedConstant{}; observation.glGetFloatv(GL_BLEND_COLOR,observedConstant.data());
        require(observedConstant==input.state.blendConstant,"effective GL blend constant is captured independently from shader uniforms");
        glDrawArrays(GL_TRIANGLES,0,6);
        AvatarDrawState captured; AvatarDrawMatrices capturedPose; std::uint32_t selected=0,sampler=0; std::string diagnostic;
        require(captureAvatarDrawState(observation,program,captured,capturedPose,selected,sampler,diagnostic,
            input.pose.body,input.pose.cloth,true,AvatarDrawScope::ImpostorGeneration,input.state.transparentBody),
            "actual linked deferred avatar generation admits indexed blend state after its physical draw");
        require(captured.blendEnabled==input.state.blendEnabled&&captured.transparentBody==input.state.transparentBody&&
            captured.colorWriteMasks==input.state.colorWriteMasks&&selected==texture&&sampler==0,
            "generation capture preserves branch marker, all MRT write masks and exact effective authored image binding");
        for(unsigned role=0;role<4;++role) if(input.state.blends[role].enabled)
            require(captured.blends[role]==input.state.blends[role],"generation capture preserves active indexed RGB/alpha factors and equations");
        if(input.state.blendEnabled) require(captured.blendConstant==input.state.blendConstant,"generation capture preserves clamped raw GL constant before native translation");
        for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(1,&texture);
    }
    template<class Vertex> void vertices(const std::array<Vertex,6>& inputs,bool uv) {
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(inputs),inputs.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,std::size_t offset) { const auto location=attribute(program,name); require(location>=0,"stock impostor mask/terminal real vertex attribute"); enable(location); pointer(location,size,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        bind("position",3,offsetof(Vertex,position)); if(uv) bind("texcoord0",2,offsetof(Vertex,uv)); glDrawArrays(GL_TRIANGLES,0,6);
        for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer);
    }
    Image generate(GlTargets& atlasTarget,const std::vector<Fixture>& fixtures,bool wrongMask=false) {
        atlasTarget.bind(); for(const auto& input:fixtures) draw(input);
        program=maskProgram; api.glUseProgram(program); const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,identity.data()); const Pixel white{{1,1,1,1}}; vec4(api.glGetUniformLocation(program,"color"),1,white.data());
        glDrawBuffer(GL_COLOR_ATTACHMENT0); glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_TRUE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glEnable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); glDepthFunc(GL_GREATER);
        std::array<ImpostorBillboardVertex,6> quad{}; const std::array<std::array<float,2>,6> corners{{{{-1,-1}},{{1,-1}},{{1,1}},{{-1,-1}},{{1,1}},{{-1,1}}}};
        for(unsigned i=0;i<6;++i) quad[i].position={{corners[i][0],corners[i][1],wrongMask?1.f:impostorMaskClipZ}};
        vertices(quad,false); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE); return atlasTarget.read();
    }
    void terminalDraw(const ImpostorBillboardDraw& input,const GlTargets& atlas,bool wrongFlag=false) {
        program=wrongFlag?wrongNormalProgram:terminalProgram; api.glUseProgram(program); auto clip=input.modelViewProjection; for(unsigned c=0;c<4;++c) clip[8+c]=2*input.modelViewProjection[8+c]-input.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,clip.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.textureMatrix.data());
        f("minimum_alpha",input.state.minimumAlpha); const char* names[]={"diffuseMap","specularMap","normalMap"};
        for(unsigned plane=0;plane<3;++plane) { api.glActiveTexture(GL_TEXTURE0+plane); glBindTexture(GL_TEXTURE_2D,atlas.colors[plane]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,plane==0?GL_NEAREST:GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,plane==0?GL_NEAREST:GL_LINEAR);
            api.glUniform1i(api.glGetUniformLocation(program,names[plane]),static_cast<GLint>(plane)); }
        const auto& state=input.state; if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE); glDepthFunc(state.depthFunction);
        if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace); glDisable(GL_BLEND);
        auto mask=gl::entry<PFNGLCOLORMASKIPROC>("glColorMaski"); for(unsigned role=0;role<4;++role) { const auto value=state.colorWriteMasks[role]; mask(role,(value&1)!=0,(value&2)!=0,(value&4)!=0,(value&8)!=0); }
        vertices(input.vertices,true);
    }
    ~Oracle() { api.glUseProgram(0); api.glDeleteProgram(maskProgram); api.glDeleteProgram(terminalProgram); api.glDeleteProgram(wrongNormalProgram); }
};

// Local packed depth observer: a D24 copy is never interpreted as float32.
struct Depth24Readback {
    Com<ID3D12Resource> buffer; D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* resource) {
        const auto sourceDesc=resource->GetDesc(); require(sourceDesc.Format==DXGI_FORMAT_R24G8_TYPELESS,"native atlas physically uses source-compatible D24 resource");
        device->GetCopyableFootprints(&sourceDesc,0,1,0,&footprint,nullptr,nullptr,&bytes);
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK; D3D12_RESOURCE_DESC desc{}; desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; desc.Width=bytes; desc.Height=1; desc.DepthOrArraySize=desc.MipLevels=1; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer))),"packed source-D24 independent readback allocation");
        D3D12_TEXTURE_COPY_LOCATION src{}; src.pResource=resource; src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst{}; dst.pResource=buffer.Get(); dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint=footprint; list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);
    }
    std::array<float,side*side> read() const {
        std::array<float,side*side> result{}; void* mapped=nullptr; D3D12_RANGE range{0,static_cast<SIZE_T>(bytes)}; require(SUCCEEDED(buffer->Map(0,&range,&mapped)),"retired packed D24 readback maps");
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { std::uint32_t raw=0; std::memcpy(&raw,static_cast<const unsigned char*>(mapped)+footprint.Offset+static_cast<std::size_t>(y)*footprint.Footprint.RowPitch+x*4,sizeof(raw)); result[y*side+x]=(raw&0xffffffu)/16777215.f; }
        D3D12_RANGE written{0,0}; buffer->Unmap(0,&written); return result;
    }
};
struct Produced { NativeImpostorAtlasImage image; Image pixels; };
static Produced produce(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorGenerationSource input,bool hold=false) {
    NativeImpostorAtlas owner; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(owner.create(device,queue,input,&diagnostic)),diagnostic.empty()?"owned opaque source compiles native cache generation":diagnostic.c_str()); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.record()),"native source geometry and exact GREATER alpha-only mask record"); clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    std::array<CloudReadback,3> reads; for(unsigned plane=0;plane<3;++plane) { auto* resource=owner.output(plane); require(resource!=nullptr,"recorded atlas retains each source-format native plane");
        transition(owner.readbackCommands(),resource,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[plane].create(device,resource,side,side))&&SUCCEEDED(reads[plane].record(owner.readbackCommands(),resource)),"native-generated cache color observed without importing GL pixels");
        transition(owner.readbackCommands(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE); }
    Depth24Readback depth; depth.record(device,owner.readbackCommands(),owner.depthOutput());
    Com<ID3D12Fence> gate; if(hold) { require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"hold authoritative native producer fence before cache publication"); }
    input={}; require(SUCCEEDED(owner.submit()),"source geometry/materials/pose can expire before native cache producer retires");
    if(hold) { require(owner.ready()==E_PENDING&&!owner.image().valid(),"pending producer cannot expose an admissible native atlas lease"); require(SUCCEEDED(gate->Signal(1)),"release producer fence"); }
    require(SUCCEEDED(owner.wait(30000)),"native generated cache producer retires"); Produced result; result.image=owner.image(); require(result.image.valid(),"completed generated native cache lease becomes admissible");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) for(unsigned plane=0;plane<3;++plane) require(SUCCEEDED(reads[plane].copyRgbaPixel(x,y,result.pixels.planes[plane][y*side+x])),"native cache typed pixel copy after generation fence");
    result.pixels.depth=depth.read(); return result;
}
static void compareAtlas(const Image& actual,const Image& expected,const char* label) {
    unsigned covered=0; for(unsigned at=0;at<side*side;++at) { covered+=expected.planes[0][at][3]==1;
        require(actual.planes[0][at][3]==expected.planes[0][at][3]&&(actual.planes[0][at][3]==0||actual.planes[0][at][3]==1),"native exact binary depth-derived alpha mask matches complete independent GL generation");
        for(unsigned plane=0;plane<3;++plane) for(unsigned c=0;c<4;++c) { const float bound=plane<2?.0041f:.00006f;
            const float error=std::fabs(actual.planes[plane][at][c]-expected.planes[plane][at][c]); if(error>=bound) std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" component="<<c<<" error="<<error<<std::endl;
            require(std::isfinite(actual.planes[plane][at][c])&&error<bound,"cache RGBA8/spec8/normal16unorm original individual format bounds"); }
        require(std::fabs(actual.depth[at]-expected.depth[at])<=2.f/16777215.f,"actual native/source D24 differs by at most two representable quantization steps"); }
    coveredPixels+=covered; ++atlasPairs; std::cout<<"[PASS] Native impostor cache "<<label<<" covered="<<covered<<std::endl;
}
static void generationCases(Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue) {
    for(int define:{-1,0,1}) { auto body=inherited::terminalJoint(define>=0,define); if(define>=0) body.activeCloth();
        body.state.minimumAlpha=.2f; auto eye=Fixture(false,false,1); eye.pose.modelViewProjection[10]=0; eye.pose.modelViewProjection[11]=.3f;
        // A complete screen-sized nearer eye would hide the body's palette
        // and cloth. Keep a genuine rigid-eye contribution in one corner and
        // leave independently visible body pixels for both negative controls.
        for(auto& vertex:eye.vertices) { vertex.position[0]=vertex.position[0]*.2f+.65f; vertex.position[1]=vertex.position[1]*.2f+.65f; }
        eye.image=frozen_pbr::texture(1779,{{.91f,.12f,.09f,1}});
        const std::vector<Fixture> fixtures{eye,body}; GlTargets cache(oracle,true); const auto reference=oracle.generate(cache,fixtures); const auto actual=produce(device,queue,source(fixtures),define==0);
        compareAtlas(actual.pixels,reference,define<0?"opaque body/eyes scalar14 no cloth":"opaque body/eyes scalar14 defined cloth0/1");
        unsigned sourceCovered=0,sourceEyes=0; for(const auto& pixel:reference.planes[0]) { sourceCovered+=pixel[3]==1; sourceEyes+=pixel[3]==1&&pixel[0]>.85f&&pixel[1]<.2f; }
        require(sourceEyes>0&&sourceCovered>sourceEyes,"body/eye oracle actually rasterizes distinct rigid-eye and uncovered body pixels");
        auto wrong=fixtures; wrong[1].vertices[0].weight=13.f; GlTargets wrongCache(oracle,true); const auto changed=oracle.generate(wrongCache,wrong);
        for(unsigned at=0;at<side*side;++at) paletteControls+=std::fabs(reference.planes[2][at][0]-changed.planes[2][at][0])>=.00006f||std::fabs(reference.depth[at]-changed.depth[at])>2.f/16777215.f;
        if(define>=0) { wrong=fixtures; wrong[1].pose.cloth=false; wrong[1].clothDefine=-1; const auto absent=oracle.generate(wrongCache,wrong);
            for(unsigned at=0;at<side*side;++at) clothControls+=std::fabs(reference.planes[2][at][0]-absent.planes[2][at][0])>=.00006f||std::fabs(reference.depth[at]-absent.depth[at])>2.f/16777215.f; }
    }
    const float tie=impostorMaskWindowZ; for(float depth:{std::nextafter(tie,0.f),tie,std::nextafter(tie,1.f),.999999f}) {
        auto body=flatBody(depth); body.state.minimumAlpha=0; GlTargets cache(oracle,true); const auto reference=oracle.generate(cache,{body});
        compareAtlas(produce(device,queue,source({body})).pixels,reference,"near-mask threshold and source-D24 GREATER equality");
        GlTargets wrong(oracle,true); const auto shortcut=oracle.generate(wrong,{body},true);
        for(unsigned at=0;at<side*side;++at) shortcutControls+=reference.planes[0][at][3]!=shortcut.planes[0][at][3];
    }
    std::cout<<"Impostor negative controls depthShortcut="<<shortcutControls<<" palette="<<paletteControls<<" cloth="<<clothControls<<std::endl;
    require(shortcutControls>0&&paletteControls>0&&clothControls>0,"independent GL controls detect depth<1 shortcut, wrong scalar palette and omitted defined cloth");
}

static ImpostorBillboardDraw billboard(const NativeImpostorAtlasImage& image,float depth=.5f) {
    ImpostorBillboardDraw result; result.image=image; result.identity=image.identity();
    result.modelViewProjection={{1,0,0,0,0,1,0,0,0,0,0,depth,0,0,0,1}};
    const std::array<std::array<float,2>,6> p{{{{-1,-1}},{{1,-1}},{{1,1}},{{-1,-1}},{{1,1}},{{-1,1}}}};
    for(unsigned i=0;i<6;++i) { result.vertices[i].position={{p[i][0],p[i][1],0}}; result.vertices[i].uv={{(p[i][0]+1)*.5f,(p[i][1]+1)*.5f}}; }
    return result;
}
static ImpostorBillboardFrame frame(const std::vector<ImpostorBillboardDraw>& draws) {
    ImpostorBillboardFrame result; result.frame=901; result.backend=1703; result.width=result.height=side; result.draws=draws; return result;
}
static TerrainPipelineConfig terminalConfig() {
    TerrainPipelineConfig result; result.layout=CloudTargetLayout::ViewerHDR; result.emissive=true; result.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT; return result;
}
static Image consume(ID3D12Device* device,ID3D12CommandQueue* queue,ImpostorBillboardFrame input,bool held=false) {
    NativeImpostorBillboardFrame owner; std::string diagnostic; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(owner.create(device,queue,terminalConfig(),input,&diagnostic)),diagnostic.empty()?"native-generated cache consumer owns exact source quad/material matrices":diagnostic.c_str()); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.record()),"retained native cache terminal records independently owned main G-buffer"); clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(owner.record()==E_UNEXPECTED,"one immutable main-view frame cannot replay its command generation");
    std::array<CloudReadback,4> reads; CloudReadback depth; for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(reads[plane].create(device,owner.output(plane),side,side))&&SUCCEEDED(reads[plane].record(owner.readbackCommands(),owner.output(plane))),"each native impostor HDR/spec/normal/emissive terminal plane is independently observed");
    require(owner.depthOutput()->GetDesc().Format==DXGI_FORMAT_R32_TYPELESS&&SUCCEEDED(depth.create(device,owner.depthOutput(),side,side))&&SUCCEEDED(depth.record(owner.readbackCommands(),owner.depthOutput())),"main billboard writes plane D32 depth instead of cached D24 depth");
    TerrainOutputSnapshot retained; require(SUCCEEDED(owner.snapshot(retained)),"immutable native terminal outputs retain ordinary scene adoption boundary");
    input={}; Com<ID3D12Fence> gate; if(held) require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"hold consumer fence independently from retired producer fence");
    require(SUCCEEDED(owner.submit()),"native terminal source authoring and caller cache leases can expire before consumer retires");
    if(held) { require(owner.ready()==E_PENDING,"pending native terminal waits for its consumer retirement"); require(SUCCEEDED(gate->Signal(1)),"release consumer fence"); }
    require(SUCCEEDED(owner.wait(30000)),"native impostor terminal consumer retires retained native generation"); Image result;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(reads[plane].copyRgbaPixel(x,y,result.planes[plane][y*side+x])),"retired terminal RGBA pixel copy"); require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[y*side+x])),"retired terminal D32 pixel copy"); }
    return result;
}
static void compareTerminal(const Image& actual,const Image& expected,const char* label) {
    unsigned covered=0; for(unsigned at=0;at<side*side;++at) { covered+=expected.depth[at]<1;
        for(unsigned plane=0;plane<4;++plane) for(unsigned c=0;c<4;++c) { const float bound=plane==0?.0041f:(plane==1?.0041f:(plane==2?.00006f:.002f)); const float error=std::fabs(actual.planes[plane][at][c]-expected.planes[plane][at][c]);
            if(error>=bound) std::cerr<<label<<" pixel="<<at<<" plane="<<plane<<" component="<<c<<" actual="<<actual.planes[plane][at][c]<<" stock="<<expected.planes[plane][at][c]<<" bound="<<bound<<std::endl;
            require(std::isfinite(actual.planes[plane][at][c])&&error<bound,"unchanged impostor terminal retains separate HDR/spec8/normal16/emissive bounds"); }
        require(std::fabs(actual.depth[at]-expected.depth[at])<.00002f,"main native D32 billboard raster/occlusion matches unchanged stock main terminal");
        if(expected.depth[at]<1) require(actual.planes[0][at][3]==0&&actual.planes[1][at]==Pixel{}&&std::fabs(actual.planes[2][at][3]-.34f)<.00006f&&actual.planes[3][at]==Pixel{},"terminal source-forward body policy is RGB alpha0/spec0/normalXYZ atmosphere flag/emissive0");
    }
    require(covered>0,"terminal comparison covers genuinely rendered billboard pixels"); coveredPixels+=covered; ++billboardPairs; std::cout<<"[PASS] Native impostor terminal "<<label<<" covered="<<covered<<std::endl;
}
static void terminalCases(Oracle& oracle,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto body=flatBody(.35f); for(unsigned i=0;i<4;++i) body.vertices[i].normal={{.15f+.1f*static_cast<float>(i),-.12f*static_cast<float>(i),1}};
    const std::vector<Fixture> fixtures{body}; GlTargets glCache(oracle,true); (void)oracle.generate(glCache,fixtures);
    const auto generated=produce(device,queue,source(fixtures)); auto draw=billboard(generated.image);
    GlTargets target(oracle,false); target.bind(); oracle.terminalDraw(draw,glCache); const auto baseline=target.read(); compareTerminal(consume(device,queue,frame({draw}),true),baseline,"GL-generated source cache and native-generated cache remain separate");
    // The scoped producer and every external image copy die before consume is
    // entered. Moving this sole frame transfers its lease; consume then clears
    // its input while the consumer fence is held. Only the consumer retains it.
    auto soleLeaseFrame=[&]() { const auto isolated=produce(device,queue,source(fixtures,3)); return frame({billboard(isolated.image)}); }();
    compareTerminal(consume(device,queue,std::move(soleLeaseFrame),true),baseline,"consumer solely retains generated atlas after all producer/caller leases expire");
    auto animated=draw; animated.textureMatrix={{.73f,.13f,0,.37f,-.09f,.81f,0,.17f,0,0,1,0,0,0,0,1}};
    target.bind(); oracle.terminalDraw(animated,glCache); const auto expected=target.read(); compareTerminal(consume(device,queue,frame({animated})),expected,"asymmetric UVs, source texture matrix, mixed point/bilinear mirrored samplers");
    target.bind(); oracle.terminalDraw(animated,glCache,true); const auto wrongFlag=target.read();
    auto wrongOrientation=animated; for(auto& vertex:wrongOrientation.vertices) vertex.uv[1]=1-vertex.uv[1]; target.bind(); oracle.terminalDraw(wrongOrientation,glCache); const auto wrong=target.read();
    for(unsigned at=0;at<side*side;++at) { normalFlagControls+=std::fabs(expected.planes[2][at][3]-wrongFlag.planes[2][at][3])>=.00006f; orientationControls+=std::fabs(expected.planes[0][at][0]-wrong.planes[0][at][0])>=.0041f||expected.depth[at]!=wrong.depth[at]; }
    require(normalFlagControls>0&&orientationControls>0,"independent wrong cached-normal-W and reversed-UV controls change actual terminal pixels");
    for(unsigned mode=0;mode<3;++mode) { auto state=animated; if(mode==0) state.state.frontFace=0x0900; else if(mode==1) state.state.cullEnabled=false; else { state.state.cullFace=0x0404; state.state.frontFace=0x0900; }
        target.bind(); oracle.terminalDraw(state,glCache); const auto reference=target.read(); const auto actual=consume(device,queue,frame({state}));
        if(mode==0) { for(unsigned at=0;at<side*side;++at) require(actual.depth[at]==1&&reference.depth[at]==1,"reversed source front-face actually culls complete billboard"); ++billboardPairs; }
        else compareTerminal(actual,reference,"source disabled/front-cull raster orientation");
    }
    auto nearerBody=flatBody(.25f); nearerBody.state.minimumAlpha=0; nearerBody.image=frozen_pbr::texture(1771,{{.84f,.11f,.27f,1}});
    auto nearSource=source({nearerBody},1); nearSource.identity.avatar=1704; nearSource.identity.resource=1705; const auto nearCache=produce(device,queue,nearSource);
    GlTargets glNear(oracle,true); (void)oracle.generate(glNear,{nearerBody}); auto nearDraw=billboard(nearCache.image,.2f); auto farDraw=draw; farDraw.modelViewProjection[11]=.6f;
    for(bool reverse:{false,true}) { const auto draws=reverse?std::vector<ImpostorBillboardDraw>{nearDraw,farDraw}:std::vector<ImpostorBillboardDraw>{farDraw,nearDraw};
        target.bind(); if(reverse) { oracle.terminalDraw(nearDraw,glNear); oracle.terminalDraw(farDraw,glCache); } else { oracle.terminalDraw(farDraw,glCache); oracle.terminalDraw(nearDraw,glNear); }
        const auto reference=target.read(); const auto actual=consume(device,queue,frame(draws)); compareTerminal(actual,reference,"native nearer generated geometry occludes farther billboard in either source order");
        for(unsigned at=0;at<side*side;++at) require(std::fabs(actual.depth[at]-.2f)<.00002f,"opaque nearer native cache geometry supplies foreground D32 depth");
    }
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue,ID3D12CommandQueue* foreignQueue) {
    const auto createAtlas=[&](NativeImpostorAtlas& owner,const ImpostorGenerationSource& input) { const auto start=accepted::info->GetNumStoredMessages(); const auto hr=owner.create(device,queue,input); samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages()); return hr; };
    const auto recordAtlas=[&](NativeImpostorAtlas& owner) { const auto start=accepted::info->GetNumStoredMessages(); const auto hr=owner.record(); clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages()); return hr; };
    const auto createConsumer=[&](NativeImpostorBillboardFrame& owner,const ImpostorBillboardFrame& input) { const auto start=accepted::info->GetNumStoredMessages(); const auto hr=owner.create(device,queue,terminalConfig(),input); samplerSpans.emplace_back(start,accepted::info->GetNumStoredMessages()); return hr; };
    const auto recordConsumer=[&](NativeImpostorBillboardFrame& owner) { const auto start=accepted::info->GetNumStoredMessages(); const auto hr=owner.record(); clearSpans.emplace_back(start,accepted::info->GetNumStoredMessages()); return hr; };
    const auto original=source({flatBody()}); NativeImpostorAtlas retry; const auto begin=accepted::info->GetNumStoredMessages();
    auto bad=original; bad.census.attachmentDraws=1; require(retry.create(device,queue,bad)==E_INVALIDARG&&!retry.output(0)&&accepted::info->GetNumStoredMessages()==begin,"unsupported generation fails before native allocation/commands and leaves owner retryable");
    require(SUCCEEDED(createAtlas(retry,original))&&SUCCEEDED(recordAtlas(retry))&&SUCCEEDED(retry.submit())&&SUCCEEDED(retry.wait(30000)),"same owner corrected source generation succeeds after admission failure");
    const auto image=retry.image(); require(image.valid()&&image.matchesDevice(device)&&!image.matchesDevice(foreign)&&image.completionFence()&&image.completionValue(),"published native cache owns device identity, generation and completed producer ticket");
    auto good=frame({billboard(image)}); for(unsigned mode=0;mode<8;++mode) { auto invalid=good;
        if(mode==0) ++invalid.draws[0].identity.generation; else if(mode==1) ++invalid.backend; else if(mode==2) invalid.frame=image.sourceFrame()-1;
        else if(mode==3) invalid.draws[0].vertices[0].uv[0]=std::numeric_limits<float>::quiet_NaN(); else if(mode==4) invalid.draws[0].image={}; else if(mode==5) invalid.width=4097;
        else if(mode==6) ++invalid.draws[0].identity.avatar; else ++invalid.draws[0].identity.resource;
        NativeImpostorBillboardFrame consumer; const auto clean=accepted::info->GetNumStoredMessages(); require(consumer.create(device,queue,terminalConfig(),invalid)==E_INVALIDARG&&!consumer.output(0)&&accepted::info->GetNumStoredMessages()==clean,"mismatched generation/backend/future-source/UV/lease/extent rejects before terminal allocations");
        require(SUCCEEDED(createConsumer(consumer,good))&&SUCCEEDED(recordConsumer(consumer))&&SUCCEEDED(consumer.submit())&&SUCCEEDED(consumer.wait(30000)),"corrected billboard retries after preflight failure");
    }
    NativeImpostorBillboardFrame otherDevice; require(otherDevice.create(foreign,foreignQueue,terminalConfig(),good)==E_INVALIDARG,"foreign D3D device cannot consume an otherwise retired generated atlas");
    auto resized=source({flatBody()},2,side/2,side/2); NativeImpostorAtlas newer; require(SUCCEEDED(createAtlas(newer,resized))&&SUCCEEDED(recordAtlas(newer))&&SUCCEEDED(newer.submit())&&SUCCEEDED(newer.wait(30000)),"new immutable native generation uses changed atlas extent");
    const auto resizedImage=newer.image(); require(image.extent().width==side&&resizedImage.extent().width==side/2&&image.identity().generation==1&&resizedImage.identity().generation==2&&image.color(0)!=resizedImage.color(0),"resize retains original native lease and owns fresh same-lineage resource generation");
    auto mixed=frame({billboard(image),billboard(resizedImage)}); NativeImpostorBillboardFrame mixedOwner; require(mixedOwner.create(device,queue,terminalConfig(),mixed)==E_INVALIDARG,"one avatar cannot mix two valid native cache generations in a main-view frame");
    NativeImpostorBillboardFrame resizedOwner; const auto resizedFrame=frame({billboard(resizedImage)}); require(SUCCEEDED(createConsumer(resizedOwner,resizedFrame))&&SUCCEEDED(recordConsumer(resizedOwner))&&SUCCEEDED(resizedOwner.submit())&&SUCCEEDED(resizedOwner.wait(30000)),"changed atlas extent scales through owned terminal sampler without replacing old generation");
}
static void validateDebug() {
    unsigned inheritedSampler=0,inheritedClear=0; const auto inside=[](UINT64 index,const auto& spans) { for(const auto& span:spans) if(index>=span.first&&index<span.second) return true; return false; };
    for(UINT64 index=0;index<accepted::info->GetNumStoredMessages();++index) { SIZE_T length=0; require(SUCCEEDED(accepted::info->GetMessage(index,nullptr,&length)),"impostor retained debug message size"); std::vector<unsigned char> bytes(length); auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); require(SUCCEEDED(accepted::info->GetMessage(index,message,&length)),"impostor retained debug message text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"native impostor error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        bool sampler=false; for(const char* filter:{"MIN_MAG_MIP_POINT","MIN_MAG_LINEAR_MIP_POINT","MIN_POINT_MAG_MIP_LINEAR"}) { const std::string exact="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_"+std::string(filter)+" is not a comparison filter."; sampler|=std::strstr(message->pDescription,exact.c_str())!=nullptr; }
        if(inside(index,samplerSpans)&&sampler) ++inheritedSampler;
        else if(inside(index,clearSpans)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++inheritedClear;
        else { std::cerr<<"Impostor unclassified warning index="<<index<<" ID="<<static_cast<unsigned>(message->ID)<<" "<<message->pDescription<<std::endl; require(false,"native impostor new/unclassified warning"); }
    }
    require(accepted::info->GetNumMessagesDiscardedByMessageCountLimit()==0,"impostor debug queue has no blanket filters or discarded messages");
    std::cout<<"[PASS] Impostor debug new warnings/errors/corruption/discarded=0 scopedInheritedSampler="<<inheritedSampler<<" clear="<<inheritedClear<<std::endl;
}

} // namespace impostor_test

#include "firedodo_native_impostor_blend_test.h"

int main(int argc,char** argv) {
    impostor_test::cpu(); impostor_blend_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"impostor foundation accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"impostor actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"impostor DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"impostor adapter metadata"); if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"impostor foundation requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"unfiltered bounded impostor diagnostic queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"impostor actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; Com<ID3D12CommandQueue> foreignQueue; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign)))&&SUCCEEDED(foreign->CreateCommandQueue(&description,IID_PPV_ARGS(&foreignQueue))),"independent foreign device and queue for generation ownership rejection");
    spatial_alpha_test::gl_oracle::Context context; impostor_test::Oracle oracle; impostor_test::generationCases(oracle,device.Get(),queue.Get()); impostor_test::terminalCases(oracle,device.Get(),queue.Get()); impostor_test::admission(device.Get(),foreign.Get(),queue.Get(),foreignQueue.Get()); impostor_blend_test::gpu(oracle,device.Get(),queue.Get()); impostor_test::validateDebug();
    std::cout<<"[PASS] Native impostor FOUNDATION CPU="<<impostor_test::cpuChecks<<" atlasPairs="<<impostor_test::atlasPairs<<" billboardPairs="<<impostor_test::billboardPairs
        <<" coveredPixels="<<impostor_test::coveredPixels<<" wrongDepthShortcut="<<impostor_test::shortcutControls<<" wrongPalette="<<impostor_test::paletteControls<<" wrongCloth="<<impostor_test::clothControls
        <<" wrongNormalW="<<impostor_test::normalFlagControls<<" wrongOrientation="<<impostor_test::orientationControls
        <<" GLAtlasUploadsToNative=0 viewerIntegrationClaim=0 completeAvatarImpostorCoverageClaim=0"<<std::endl; return 0;
}
