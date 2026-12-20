// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual source POST_BUMP is a forward destination-multiply pass, distinct
// from the deferred bump material producer. No rendered viewer image is used.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <utility>
#include "../firedodo_native_post_bump_scene.h"
#include "../firedodo_native_post_bump_sequence.h"
#include "../firedodo_gl_post_bump_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#pragma push_macro("main")
#undef main
#define main postBumpUnusedFullbrightMain
#include "firedodo_native_fullbright_shiny_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_gl_sky_texture_capture.h"

namespace post_bump_test {
namespace full=fullbright_shiny_test;
namespace accepted=legacy_ssr_test;
namespace frozen=firedodo_native_test;
namespace common=mesh_spatial_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Pixel=common::Pixel; using Pixels=common::Image; using Image=frozen_pbr::Image;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,shaderPairs=0,images=0,dualUvControls=0,offsetControls=0,orderControls=0,observedPairs=0;
static std::vector<std::pair<UINT64,UINT64>> samplerSpans,clearSpans;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture {
    std::array<PostBumpVertex,4> vertices{}; std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,2> textures; GrassDrawMatrices pose; PostBumpDrawState state;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; bool rigged=false;
    explicit Fixture(bool weighted=false,unsigned phase=0,float unit=0):rigged(weighted) {
        const full::Fixture source(191,weighted,phase); pose=source.pose; animation=source.animation;
        state.polygonOffsetFill=unit>0; state.polygonOffsetDepthUnit=unit;
        for(unsigned i=0;i<4;++i) { vertices[i].position=source.vertices[i].position; vertices[i].weights=source.vertices[i].weights;
            vertices[i].uv0=source.vertices[i].uv; vertices[i].uv1={{.17f+.61f*vertices[i].uv0[1],-.21f+.73f*vertices[i].uv0[0]}}; }
        textures[0]=frozen_pbr::texture(97100,{{.91f,.12f,.27f,0},{.31f,.81f,.57f,.2f},{.17f,.43f,.73f,.85f},{.66f,.21f,.49f,1.3f}},2,2);
        textures[1]=frozen_pbr::texture(97101,{{.13f,.91f,.37f,.8f},{.77f,.15f,.51f,.4f},{.39f,.65f,.11f,1.1f},{.25f,.47f,.87f,.1f}},2,2);
    }
    PostBumpDrawSource draw(Id id=97110) const { PostBumpDrawSource result; result.resource=id; result.revision=1; result.vertices=vertices.data(); result.vertexCount=vertices.size();
        result.indices=indices.data(); result.indexCount=indices.size(); result.textures={{&textures[0],&textures[1]}}; result.textureMatrix=animation; result.state=state; result.skinned=rigged; return result; }
};
static PostBumpSnapshot snapshot(const std::vector<Fixture>& inputs) { std::vector<PostBumpDrawSource> draws;
    for(std::size_t i=0;i<inputs.size();++i) draws.push_back(inputs[i].draw(97110+i)); PostBumpSnapshot result;
    require(result.capture({801,1,97120,1},draws.data(),draws.size())==GrassCheck::Ready,"actual owned POST_BUMP two-coordinate/two-image source snapshot"); return result; }
static GrassFrameView view(const std::vector<Fixture>& inputs) { auto result=frozen::legacyView(inputs.size());
    for(std::size_t i=0;i<inputs.size();++i) result.matrices[i]=inputs[i].pose; return result; }
static std::array<float,side*side> depthPlane(float value=1) { std::array<float,side*side> result{}; result.fill(value); return result; }
static SkyTextureSnapshot floatTexture(Id id,const std::vector<Pixel>& pixels,unsigned width,unsigned height) {
    auto result=frozen_pbr::texture(id,{{0,0,0,0}}); auto& mip=result.mips[0]; mip.width=width; mip.height=height; mip.bytes.resize(pixels.size()*sizeof(Pixel));
    std::memcpy(mip.bytes.data(),pixels.data(),mip.bytes.size()); result.revision=skyTextureContentRevision(result); return result;
}
static void cpu() {
    for(bool weighted:{false,true}) { Fixture source(weighted,1); auto captured=snapshot({source}); const auto uv1=source.vertices[0].uv1; source=Fixture{};
        check(captured.ready()&&captured.vertices()[0].uv1==uv1&&captured.vertices()[0].uv0!=uv1&&captured.draws()[0].skinned==weighted&&
            captured.draws()[0].textureMatrix[3]==.5f&&captured.textures().size()==2,"raw distinct dual UVs, independent images, animation and weighted identity survive source destruction"); }
    Fixture f; const auto draw=f.draw(); PostBumpSnapshot packet; GrassCaptureDiagnostic diagnostic;
    for(unsigned kind=0;kind<7;++kind) { auto changed=f; if(kind==0) changed.vertices[0].uv1[0]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==1) changed.state.textureSwizzles[1][3]=999; else if(kind==2) { changed.state.polygonOffsetFill=true; changed.state.polygonOffsetDepthUnit=0; }
        else if(kind==3) { changed.state.polygonOffsetFill=true; changed.state.polygonOffsetDepthBits=32; changed.state.polygonOffsetDepthUnit=0x1p-23f; }
        else if(kind==4) changed.animation[3]=std::numeric_limits<float>::infinity(); else if(kind==5) changed.state.blendSource=999; else changed.indices[0]=4;
        const auto bad=changed.draw(); check(packet.capture({801,1,97120,1},&bad,1,&diagnostic)!=GrassCheck::Ready&&!packet.ready(),"unsupported source frame/state/UV/image/bias data rejects atomically without fallback pixels"); }
    auto oversized=draw; oversized.vertexCount=PostBumpSnapshot::maxVertices+1;
    check(packet.capture({801,1,97120,1},&oversized,1)==GrassCheck::Limit&&!packet.ready(),"POST_BUMP original vertex cap refuses before oversized pointer access");
    oversized=draw; oversized.indexCount=PostBumpSnapshot::maxIndices+3;
    check(packet.capture({801,1,97120,1},&oversized,1)==GrassCheck::Limit&&!packet.ready()&&packet.capture({801,1,97120,1},&draw,1)==GrassCheck::Ready,"original index cap rejects atomically and corrected capture retries");
    Fixture weighted(true); std::array<PostBumpDrawSource,2> wrongOrder{{weighted.draw(),f.draw()}};
    check(packet.capture({801,1,97120,1},wrongOrder.data(),2)==GrassCheck::InvalidData&&!packet.ready(),"weighted-before-static source cannot silently be regrouped by native snapshot");
    check(PostBumpSnapshot::maxDraws==GrassSnapshot::maxDraws&&PostBumpSnapshot::maxVertices==GrassSnapshot::maxVertices&&
        PostBumpSnapshot::maxIndices==GrassSnapshot::maxIndices&&PostBumpSnapshot::maxTextures==GrassSnapshot::maxCaptureTextures&&PostBumpSnapshot::maxTextureBytes==512ull*1024*1024,
        "emboss retains original forward snapshot geometry/image caps");
    PostBumpSceneRecorder fresh; check(!fresh.ready()&&!fresh.recorded()&&fresh.drawCount()==0&&fresh.riggedCount()==0&&fresh.polygonOffsetDrawCount()==0,
        "fresh native POST_BUMP owner publishes no successful source telemetry");
    std::cout<<"[PASS] POST_BUMP CPU source/caps/ownership checks="<<cpuChecks<<std::endl;
}
struct Api:gl::Api {
#define POST_GL(type,name) type name=gl::entry<type>(#name);
    POST_GL(PFNGLGETUNIFORMFVPROC,glGetUniformfv) POST_GL(PFNGLGETUNIFORMIVPROC,glGetUniformiv)
    POST_GL(PFNGLUNIFORM1FPROC,glUniform1f) POST_GL(PFNGLGETINTEGERI_VPROC,glGetIntegeri_v)
    POST_GL(PFNGLGETBOOLEANI_VPROC,glGetBooleani_v) POST_GL(PFNGLISENABLEDIPROC,glIsEnabledi)
    POST_GL(PFNGLENABLEIPROC,glEnablei) POST_GL(PFNGLDISABLEIPROC,glDisablei)
    POST_GL(PFNGLGETFLOATI_VPROC,glGetFloati_v) POST_GL(PFNGLGETDOUBLEI_VPROC,glGetDoublei_v)
    POST_GL(PFNGLVIEWPORTINDEXEDFPROC,glViewportIndexedf) POST_GL(PFNGLDEPTHRANGEINDEXEDPROC,glDepthRangeIndexed)
    POST_GL(PFNGLCREATETEXTURESPROC,glCreateTextures) POST_GL(PFNGLTEXTURESTORAGE2DPROC,glTextureStorage2D)
    POST_GL(PFNGLCREATEFRAMEBUFFERSPROC,glCreateFramebuffers) POST_GL(PFNGLNAMEDFRAMEBUFFERTEXTUREPROC,glNamedFramebufferTexture)
    POST_GL(PFNGLNAMEDFRAMEBUFFERDRAWBUFFERPROC,glNamedFramebufferDrawBuffer) POST_GL(PFNGLNAMEDFRAMEBUFFERREADBUFFERPROC,glNamedFramebufferReadBuffer)
    POST_GL(PFNGLCHECKNAMEDFRAMEBUFFERSTATUSPROC,glCheckNamedFramebufferStatus) POST_GL(PFNGLCLEARNAMEDFRAMEBUFFERFVPROC,glClearNamedFramebufferfv)
    POST_GL(PFNGLCREATEVERTEXARRAYSPROC,glCreateVertexArrays) POST_GL(PFNGLGETTEXTUREIMAGEPROC,glGetTextureImage)
    POST_GL(PFNGLGETTEXTUREPARAMETERIVPROC,glGetTextureParameteriv) POST_GL(PFNGLGETTEXTUREPARAMETERFVPROC,glGetTextureParameterfv)
    POST_GL(PFNGLGETTEXTURELEVELPARAMETERIVPROC,glGetTextureLevelParameteriv) POST_GL(PFNGLGETQUERYIVPROC,glGetQueryiv)
    POST_GL(PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC,glGetFramebufferAttachmentParameteriv)
    POST_GL(PFNGLPOLYGONOFFSETCLAMPPROC,glPolygonOffsetClamp) POST_GL(PFNGLBLENDFUNCSEPARATEPROC,glBlendFuncSeparate)
    POST_GL(PFNGLBLENDEQUATIONSEPARATEPROC,glBlendEquationSeparate)
#undef POST_GL
#define POST_CORE(name) decltype(&::name) name=&::name;
    POST_CORE(glGetIntegerv) POST_CORE(glGetBooleanv) POST_CORE(glGetFloatv) POST_CORE(glGetDoublev) POST_CORE(glIsEnabled)
    POST_CORE(glEnable) POST_CORE(glDisable) POST_CORE(glDepthFunc) POST_CORE(glDepthMask) POST_CORE(glPolygonMode) POST_CORE(glPolygonOffset)
    POST_CORE(glPixelStorei) POST_CORE(glDrawArrays) POST_CORE(glDeleteTextures) POST_CORE(glGetError)
#undef POST_CORE
};
struct Stock:full::Stock {
    Api observation; std::array<GLuint,2> postPrograms{}; GLuint depthTexture=0; float measured=0;
    Stock() {
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(1,&depthTexture); glBindTexture(GL_TEXTURE_2D,depthTexture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depthTexture,0); require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"actual source RGBA16F/D24 POST_BUMP framebuffer");
        std::string diagnostic; require(calibrateGlowDepthBiasUnit(observation,measured,diagnostic),"actual independent source D24 polygon-offset unit calibration");
        for(unsigned weighted=0;weighted<2;++weighted) { const auto current=api.glCreateProgram(); postPrograms[weighted]=current;
            const auto prefix=prefixFullbright(),vertex=prefix+(weighted?"#define HAS_SKIN 1\n":"");
            if(weighted) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
            attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/objects/bumpV.glsl"));
            const auto fragment=prefix+"#define FRAGMENT_SHADER 1\n";
            attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
            attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/objects/bumpF.glsl"));
            outputLocation(current,0,"frag_color"); api.glLinkProgram(current); GLint linked=0; api.glGetProgramiv(current,GL_LINK_STATUS,&linked);
            if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); std::cerr<<log; }
            require(linked!=0,"complete unchanged objects/bumpV/F static/weighted110 program links independently of deferred BUMP"); }
    }
    std::array<GLuint,2> bind(const Fixture& input,std::size_t paletteCount=(std::numeric_limits<std::size_t>::max)()) {
        program=postPrograms[input.rigged?1:0]; api.glUseProgram(program); auto mvp=input.pose.modelViewProjection;
        for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,mvp.data());
        matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        if(input.rigged) { const auto count=paletteCount==(std::numeric_limits<std::size_t>::max)()?input.pose.skin.joints.size():paletteCount;
            if(count) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(count),GL_FALSE,input.pose.skin.joints[0].data()); }
        observation.glUniform1f(api.glGetUniformLocation(program,"mirror_flag"),0);
        std::array<GLuint,2> result{}; glGenTextures(2,result.data()); const auto wrap=[](SkyTextureWrap mode) { return mode==SkyTextureWrap::Repeat?GL_REPEAT:(mode==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        // Deliberately nonzero, independent linked sampler units are observed.
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+(role?11:3)); glBindTexture(GL_TEXTURE_2D,result[role]); const auto& image=input.textures[role];
            for(unsigned level=0;level<image.mips.size();++level) { const auto& mip=image.mips[level]; require(image.format==SkyTextureFormat::LinearRGBA32F,"bounded source post bump textures retain raw alpha precision");
                glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data()); }
            const auto min=image.filter==SkyTextureFilter::Point?GL_NEAREST:(image.filter==SkyTextureFilter::Linear?GL_LINEAR:
                (image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(image.v));
            std::array<GLint,4> swizzle{}; for(unsigned c=0;c<4;++c) swizzle[c]=static_cast<GLint>(input.state.textureSwizzles[role][c]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,swizzle.data());
            api.glUniform1i(api.glGetUniformLocation(program,role?"texture1":"texture0"),role?11:3); }
        const auto& state=input.state; if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
        if(state.blendEnabled) glEnable(GL_BLEND); else glDisable(GL_BLEND); observation.glBlendFuncSeparate(state.blendSource,state.blendDestination,state.alphaBlendSource,state.alphaBlendDestination);
        observation.glBlendEquationSeparate(state.blendEquationRgb,state.blendEquationAlpha); if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace);
        glColorMask((state.colorWriteMask&1)!=0,(state.colorWriteMask&2)!=0,(state.colorWriteMask&4)!=0,(state.colorWriteMask&8)!=0);
        if(state.polygonOffsetFill) glEnable(GL_POLYGON_OFFSET_FILL); else glDisable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(state.polygonOffsetFactor,static_cast<float>(state.polygonOffsetUnits)); return result;
    }
    void draw(const Fixture& input) {
        std::array<PostBumpVertex,6> vertices{}; for(unsigned i=0;i<6;++i) vertices[i]=input.vertices[input.indices[i]]; GLuint buffer=0;
        api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto setup=[&](const char* name,unsigned count,std::size_t offset) { const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,count,GL_FLOAT,GL_FALSE,sizeof(PostBumpVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        setup("position",3,offsetof(PostBumpVertex,position)); setup("texcoord0",2,offsetof(PostBumpVertex,uv0)); setup("texcoord1",2,offsetof(PostBumpVertex,uv1)); setup("weight4",4,offsetof(PostBumpVertex,weights));
        glDrawArrays(GL_TRIANGLES,0,6); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer);
    }
    void reset(Pixel background,const std::array<float,side*side>& depth) {
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glBindVertexArray(vao); glViewport(0,0,side,side); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_POLYGON_OFFSET_FILL);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glClearColor(background[0],background[1],background[2],background[3]); glClear(GL_COLOR_BUFFER_BIT);
        std::array<float,side*side> bottom{}; for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) bottom[(side-1-y)*side+x]=depth[y*side+x];
        glBindTexture(GL_TEXTURE_2D,depthTexture); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
    }
    Image readImage() { Image result; glReadBuffer(GL_COLOR_ATTACHMENT0); std::array<Pixel,side*side> pixels{}; std::array<float,side*side> depth{};
        glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,pixels.data()); glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,depth.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { result.pixels[y*side+x]=pixels[(side-1-y)*side+x]; result.depth[y*side+x]=depth[(side-1-y)*side+x]; }
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual complete POST_BUMP forward blend/depth source oracle executes cleanly"); return result;
    }
    Image observe(const std::vector<Fixture>& inputs,Pixel background,const std::array<float,side*side>& depth,
        std::size_t paletteCount=(std::numeric_limits<std::size_t>::max)()) { reset(background,depth);
        for(const auto& input:inputs) { auto textures=bind(input,paletteCount); draw(input); glDeleteTextures(2,textures.data()); }
        auto result=readImage(); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisable(GL_POLYGON_OFFSET_FILL); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); return result;
    }
    Fixture observed(Fixture input) {
        auto textures=bind(input); PostBumpDrawState state; GrassDrawMatrices matrices; std::array<float,16> animation{}; std::array<std::uint32_t,2> names{},samplers{}; std::string diagnostic;
        api.glActiveTexture(GL_TEXTURE0+7); require(capturePostBumpDrawState(observation,program,state,matrices,animation,names,samplers,diagnostic,input.rigged,measured,true,true),"actual linked post bump draw-state observer");
        GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active); require(active==GL_TEXTURE0+7&&names==textures&&samplers==std::array<std::uint32_t,2>{},"actual nonzero dual bindings and untouched sampler0 restore active texture");
        for(unsigned role=0;role<2;++role) { SkyTextureSnapshot image; std::array<GLint,4> swizzle{};
            require(captureSkyTexture2D(observation,names[role],samplers[role],false,SkyTextureRole::Environment,97170+role,image,&diagnostic,&swizzle)==SkyTextureCheck::Ready,"actual independent bound post bump image/filter/mip/swizzle capture");
            input.textures[role]=std::move(image); for(unsigned c=0;c<4;++c) state.textureSwizzles[role][c]=swizzle[c]; }
        if(input.rigged) { matrices.skin.joints.resize(input.pose.skin.joints.size());
            for(unsigned i=0;i<matrices.skin.joints.size();++i) { std::array<float,12> joint{}; const auto name="matrixPalette["+std::to_string(i)+"]";
                const auto location=api.glGetUniformLocation(program,name.c_str()); require(location>=0,"actual linked effective weighted palette entry exists");
                uniform(program,location,joint.data()); matrices.skin.joints[i]=skinJointFromOpenGL(joint); } }
        input.state=state; input.pose=matrices; input.animation=animation; glDeleteTextures(2,textures.data()); ++observedPairs; return input;
    }
    ~Stock() { api.glUseProgram(0); for(auto current:postPrograms) api.glDeleteProgram(current); glDeleteTextures(1,&depthTexture); }
};
static Com<ID3D12Resource> seedDepth(ID3D12Device* device,ID3D12GraphicsCommandList* list,ID3D12Resource* target,const std::array<float,side*side>& depth) {
    const auto description=target->GetDesc(); D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0; device->GetCopyableFootprints(&description,0,1,0,&footprint,nullptr,nullptr,&bytes);
    D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=bytes; buffer.Height=buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_UPLOAD; Com<ID3D12Resource> upload;
    require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&upload))),"owned fixture depth staging");
    void* mapped=nullptr; D3D12_RANGE empty{0,0}; require(SUCCEEDED(upload->Map(0,&empty,&mapped)),"fixture depth staging map");
    for(unsigned y=0;y<side;++y) std::memcpy(static_cast<unsigned char*>(mapped)+footprint.Offset+y*footprint.Footprint.RowPitch,depth.data()+y*side,side*sizeof(float)); upload->Unmap(0,nullptr);
    frozen::meshBarrier(list,target,D3D12_RESOURCE_STATE_DEPTH_WRITE,D3D12_RESOURCE_STATE_COPY_DEST); D3D12_TEXTURE_COPY_LOCATION from{},to{};
    from.pResource=upload.Get(); from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint=footprint; to.pResource=target; to.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list->CopyTextureRegion(&to,0,0,0,&from,nullptr); frozen::meshBarrier(list,target,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_DEPTH_WRITE); return upload;
}
static Image render(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,Pixel background={{.25f,.5f,.75f,.625f}},
    const std::array<float,side*side>& depth=depthPlane()) {
    auto captured=snapshot(inputs); auto camera=view(inputs); PostBumpSceneRecorder recorder; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(recorder.create(device,captured,camera))&&recorder.ready()&&recorder.drawCount()==inputs.size(),"actual native POST_BUMP owned forward recorder creation"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    captured.clear(); camera={}; inputs.clear(); frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"post bump actual canonical caller list"); const auto clear=accepted::info->GetNumStoredMessages();
    target.clear(commands.list(),background,false); clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages()); auto upload=seedDepth(device,commands.list(),target.depth.Get(),depth);
    const auto before=accepted::info->GetNumStoredMessages(); require(recorder.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&!recorder.recorded()&&accepted::info->GetNumStoredMessages()==before,
        "empty post bump range rejects before uploads/commands and allows corrected retry");
    require(SUCCEEDED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&recorder.recorded(),"native post bump records after all authoring image/UV/palette arrays expire");
    require(FAILED(recorder.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"post bump immutable generation refuses duplicate multiplication");
    ++images; return alpha_ssr_test::retiredReadback(device,queue,target,commands);
}
static void compare(const Image& actual,const Image& expected,const char* label) {
    for(unsigned at=0;at<side*side;++at) { for(unsigned c=0;c<4;++c) { if(std::fabs(actual.pixels[at][c]-expected.pixels[at][c])>=.002f)
        std::cerr<<label<<" pixel="<<at<<" c="<<c<<" native="<<actual.pixels[at][c]<<" stock="<<expected.pixels[at][c]<<std::endl;
        require(std::isfinite(actual.pixels[at][c])&&std::fabs(actual.pixels[at][c]-expected.pixels[at][c])<.002f,"actual full objects/bumpV/F destination blending retains original forward RGBA .002 bound"); }
        require(std::fabs(actual.depth[at]-expected.depth[at])<.000001f,"actual post bump preserves native D32 at original typed forward depth bound"); }
    ++shaderPairs; std::cout<<"[PASS] POST_BUMP "<<label<<std::endl;
}
static unsigned different(const Image& first,const Image& second) { unsigned count=0;
    for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<3;++c) count+=std::fabs(first.pixels[at][c]-second.pixels[at][c])>.002f; return count; }
static void cases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const Pixel background{{.25f,.5f,.75f,.625f}}; const auto depth=depthPlane();
    for(bool weighted:{false,true}) for(unsigned phase:{0u,1u}) { auto input=stock.observed(Fixture(weighted,phase,stock.measured));
        const auto reference=stock.observe({input},background,depth); compare(render(device,queue,{input},background,depth),reference,"actual observed static/weighted animated dual-UV destination multiplication");
        auto wrong=input; for(auto& vertex:wrong.vertices) vertex.uv1=vertex.uv0; dualUvControls+=different(reference,stock.observe({wrong},background,depth));
        for(unsigned at=0;at<side*side;++at) require(reference.pixels[at][3]==background[3]&&std::fabs(reference.depth[at]-1)<.000001f,"RGB-only BT_MULT_X2 preserves exact glow alpha and no-write depth"); }
    require(dualUvControls>0,"replacing independent UV1 with UV0 changes actual source beyond unchanged forward bound");
    for(bool weighted:{false,true}) { Fixture input(weighted,1,stock.measured); input.textures[0].filter=SkyTextureFilter::Linear; input.textures[0].u=SkyTextureWrap::Mirror;
        input.textures[1].filter=SkyTextureFilter::Point; input.textures[1].v=SkyTextureWrap::Clamp;
        input.state.textureSwizzles[0]={{6405,6403,6404,6403}}; input.state.textureSwizzles[1]={{6404,6405,6403,6405}};
        input=stock.observed(input); compare(render(device,queue,{input},background,depth),stock.observe({input},background,depth),"independent mixed Point/Linear wrap and nonalpha source swizzles"); }
    Fixture scalar; scalar.state.blendEnabled=false; scalar.state.colorWriteMask=15;
    scalar.textures[0]=frozen_pbr::texture(97200,{{0,0,0,1.75f},{0,0,0,-.5f},{0,0,0,.9f},{0,0,0,.2f}},2,2);
    scalar.textures[1]=frozen_pbr::texture(97201,{{0,0,0,0},{0,0,0,1},{0,0,0,.2f},{0,0,0,.9f}},2,2);
    scalar=stock.observed(scalar); const auto raw=stock.observe({scalar},background,depth); compare(render(device,queue,{scalar},background,depth),raw,"actual all-four-channel scalar lower clamp without upper saturation");
    bool zero=false,hdr=false; for(const auto& pixel:raw.pixels) { zero|=pixel[0]==0; hdr|=pixel[0]>1; require(pixel[0]==pixel[1]&&pixel[1]==pixel[2]&&pixel[2]==pixel[3],"actual source bumpF broadcasts its raw scalar to every output channel"); }
    require(zero&&hdr,"actual source scalar exercises lower clamp zero and finite factor above one");
    Fixture first(false,0,stock.measured),second(true,1,stock.measured); second.textures[0]=scalar.textures[0]; second.textures[0].resource=97210;
    first=stock.observed(first); second=stock.observed(second); compare(render(device,queue,{first,second},background,depth),stock.observe({first,second},background,depth),"one immutable static+weighted multidraw bank with per-draw UV/image/skin/constant changes");
    // Mixed MIN_NEAREST/MAG_LINEAR source: each original image chain is owned,
    // uploaded and observed independently; the second image stays point.
    Fixture mipped(true,1,stock.measured); std::vector<Pixel> base(64); for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) base[y*8+x]={{.1f,.2f,.3f,(x+y)%2?.9f:.1f}};
    mipped.textures[0]=floatTexture(97220,base,8,8); mipped.textures[0].filter=SkyTextureFilter::NearestMipLinear;
    for(unsigned level=1;level<4;++level) { const unsigned size=8u>>level; const auto image=floatTexture(97221+level,std::vector<Pixel>(size*size,Pixel{{.2f,.3f,.4f,.2f+.2f*level}}),size,size);
        mipped.textures[0].mips.push_back(image.mips[0]); }
    mipped.textures[0].revision=97229; mipped.animation[0]=mipped.animation[5]=std::sqrt(8.f); mipped=stock.observed(mipped);
    compare(render(device,queue,{mipped},background,depth),stock.observe({mipped},background,depth),"actual independent mixed mip filter, fractional minification and shared animated UV matrix");
}
static void paletteCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const Pixel background{{.25f,.5f,.75f,.625f}}; const auto depth=depthPlane(); Fixture complete(true,1,stock.measured);
    complete.pose.skin.joints.assign(110,frozen::legacyJointIdentity()); complete.pose.skin.joints[0]={{.75f,0,0,-.2f,0,1.2f,0,.3f,0,0,.8f,-.1f}};
    complete.pose.skin.joints[109]={{1.25f,0,0,.2f,0,.8f,0,-.3f,0,0,1.2f,.1f}}; for(auto& vertex:complete.vertices) vertex.weights={{200.5f,-.5f,0,0}};
    complete=stock.observed(complete); compare(render(device,queue,{complete},background,depth),stock.observe({complete},background,depth),"actual linked110 palette with clamped109/0 and pre-clamp fractional weights");
    auto effective=complete; effective.pose.skin.joints[0]={{.85f,0,0,-.12f,0,1.1f,0,.18f,0,0,.9f,-.04f}};
    stock.palette(stock.api.glGetUniformLocation(stock.program,"matrixPalette"),2,GL_FALSE,effective.pose.skin.joints[0].data());
    for(unsigned i=0;i<110;++i) { std::array<float,12> joint{}; const auto name="matrixPalette["+std::to_string(i)+"]"; const auto location=stock.api.glGetUniformLocation(stock.program,name.c_str());
        require(location>=0,"actual unchanged source weighted110 global uniform remains linked"); stock.uniform(stock.program,location,joint.data()); effective.pose.skin.joints[i]=skinJointFromOpenGL(joint); }
    require(effective.pose.skin.joints[109]==complete.pose.skin.joints[109]&&effective.pose.skin.joints[0]!=complete.pose.skin.joints[0],"short actual GL palette prefix retains previously uploaded active tail109");
    effective.pose.modelViewProjection[0]=1/1.05f; effective.pose.modelViewProjection[3]=-.04f/1.05f; effective.pose.modelViewProjection[5]=1/.95f; effective.pose.modelViewProjection[7]=.06f/.95f;
    compare(render(device,queue,{effective},background,depth),stock.observe({effective},background,depth,0),"effective linked short-upload tail captured as complete native palette");
}
static void offsetCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const Pixel background{{.25f,.5f,.75f,.625f}};
    for(bool sloped:{false,true}) { Fixture input(false,0,stock.measured); const float slope=sloped?.08f:0;
        input.textures[0]=frozen_pbr::texture(97300,{{0,0,0,.8f}}); input.textures[1]=frozen_pbr::texture(97301,{{0,0,0,.1f}});
        auto authored=depthPlane(); for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) authored[y*side+x]=.4f+slope*(2*(x+.5f)/side-1);
        stock.reset(background,authored); const auto sourceDepth=stock.readImage().depth;
        // These are controlled source D24 values, observed before a draw, not
        // a rendered GL scene imported into the native scene pipeline.
        for(auto& vertex:input.vertices) vertex.position[2]=.4f+slope*vertex.position[0]+(sloped?slope/side:.75f*stock.measured);
        input=stock.observed(input); const auto reference=stock.observe({input},background,sourceDepth);
        compare(render(device,queue,{input},background,sourceDepth),reference,sloped?"calibrated D24 factor(-1) nonflat slope acceptance with preserved target depth":"calibrated D24 units(-1) near-coplanar acceptance with preserved target depth");
        auto wrong=input; wrong.state.polygonOffsetFill=false; const auto absent=stock.observe({wrong},background,sourceDepth); const auto controls=different(reference,absent); offsetControls+=controls;
        require(controls>0,"actual D24 offset enables otherwise rejected near-coplanar/slope draw beyond original color bound");
        compare(render(device,queue,{wrong},background,sourceDepth),absent,"disabled polygon offset negative control remains source exact");
        wrong=input; if(sloped) wrong.state.polygonOffsetFactor=0; else wrong.state.polygonOffsetUnits=1;
        const auto reversed=stock.observe({wrong},background,sourceDepth); require(different(reference,reversed)>0,"wrong source offset factor/units changes actual controlled visibility");
        compare(render(device,queue,{wrong},background,sourceDepth),reversed,"wrong offset factor/units is represented without silent fallback");
    }
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Fixture input(true); auto packet=snapshot({input}); auto camera=view({input}); PostBumpSceneRecorder owner;
    auto bad=camera; bad.matrices[0].skin.joints.clear(); auto before=accepted::info->GetNumStoredMessages();
    require(owner.create(device,packet,bad)==E_INVALIDARG&&!owner.ready()&&accepted::info->GetNumStoredMessages()==before,"missing effective weighted source palette rejects before allocation and permits correction");
    bad=camera; bad.matrices[0].skin.joints.resize(1); require(owner.create(device,packet,bad)==E_INVALIDARG&&!owner.ready(),"active weighted index references reject before allocation");
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.create(device,packet,camera))&&owner.riggedCount()==1&&owner.fullbrightCount()==0,"corrected source creates exact immutable weighted emboss generation"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands,other; Com<ID3D12CommandQueue> foreignQueue; D3D12_COMMAND_QUEUE_DESC descriptor{};
    require(SUCCEEDED(foreign->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&foreignQueue)))&&SUCCEEDED(other.create(foreign,foreignQueue.Get()))&&SUCCEEDED(other.begin())&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"canonical and independently valid foreign direct caller lists");
    before=accepted::info->GetNumStoredMessages(); require(owner.record(other.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!owner.recorded()&&accepted::info->GetNumStoredMessages()==before,"foreign caller device rejects before commands");
    require(owner.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,1,1)==E_INVALIDARG&&!owner.recorded(),"outside immutable draw range rejects without poisoning corrected retry");
    require(owner.record(commands.list(),owner.materialResourceAt(0),target.depth.Get(),side,side)==E_INVALIDARG&&!owner.recorded(),"owned sampled texture cannot alias a render target before any upload/commands");
    require(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side+1,side)==E_INVALIDARG&&!owner.recorded(),"actual native raster extent mismatch rejects atomically");
    packet.clear(); camera={}; input=Fixture{}; const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{.25f,.5f,.75f,.625f}},false); clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&owner.recorded(),"all authoring arrays/images/palettes destroyed before corrected consumer record");
    const auto result=alpha_ssr_test::retiredReadback(device,queue,target,commands); for(const auto& pixel:result.pixels) require(std::isfinite(pixel[0])&&pixel[3]==.625f,"owned post bump source resources survive held consumer fence; external targets remain retained");
    // Native PSO count is a bounded admission rule distinct from capture caps.
    std::vector<Fixture> variants(65); for(unsigned i=0;i<variants.size();++i) { variants[i].state.colorWriteMask=static_cast<std::uint8_t>(i%16); variants[i].state.depthFunction=0x0200+i/16; }
    auto many=snapshot(variants); auto manyView=view(variants); PostBumpSceneRecorder limited; before=accepted::info->GetNumStoredMessages();
    require(limited.create(device,many,manyView)==E_INVALIDARG&&!limited.ready()&&accepted::info->GetNumStoredMessages()==before,"65 distinct representable source PSOs refuse before allocation at unchanged64 variant cap");
    Fixture valid; auto good=snapshot({valid}); const auto goodView=view({valid}); const auto retry=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(limited.create(device,good,goodView))&&limited.drawCount()==1,"atomic state-budget refusal allows exact corrected creation"); samplerSpans.emplace_back(retry,accepted::info->GetNumStoredMessages());
    std::cout<<"[PASS] POST_BUMP strict palette/device/list/range/alias/extent/state-budget admission, corrected retries and retained consumer fence"<<std::endl;
}
static void sequence(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    full::Fixture staticShiny(63),weightedShiny(191,true,1); staticShiny.state.depthWrite=weightedShiny.state.depthWrite=false;
    staticShiny.state.colorWriteMask=7; weightedShiny.state.colorWriteMask=2;
    Fixture staticBump(false,0),weightedBump(true,1); staticBump.textures[0]=frozen_pbr::texture(97400,{{0,0,0,.8f}}); staticBump.textures[1]=frozen_pbr::texture(97401,{{0,0,0,.4f}});
    weightedBump.textures[0]=frozen_pbr::texture(97402,{{0,0,0,.7f}}); weightedBump.textures[1]=frozen_pbr::texture(97403,{{0,0,0,.4f}});
    auto light=accepted::lighting(); frozen::LegacyLightingFixture controls; auto pbr=accepted::probe(controls,false); auto history=accepted::history(device,queue,.345f);
    const auto staticReference=static_cast<full::Stock&>(stock).draw(staticShiny,light,pbr,history),weightedReference=static_cast<full::Stock&>(stock).draw(weightedShiny,light,pbr,history);
    auto shaderStatic=staticBump,shaderWeighted=weightedBump; shaderStatic.state.blendEnabled=shaderWeighted.state.blendEnabled=false; shaderStatic.state.colorWriteMask=shaderWeighted.state.colorWriteMask=15;
    const auto factorStatic=stock.observe({shaderStatic},{{0,0,0,0}},depthPlane()),factorWeighted=stock.observe({shaderWeighted},{{0,0,0,0}},depthPlane());
    auto shinyPacket=full::snapshot({staticShiny,weightedShiny}); auto shinyView=full::view({staticShiny,weightedShiny}); auto bumpPacket=snapshot({staticBump,weightedBump}); auto bumpView=view({staticBump,weightedBump});
    FullbrightShinySceneRecorder shiny; PostBumpSceneRecorder bump; PostDeferredBumpSequence combined; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(shiny.create(device,shinyPacket,shinyView,nullptr,&pbr))&&SUCCEEDED(bump.create(device,bumpPacket,bumpView))&&SUCCEEDED(combined.create(&shiny,&bump))&&combined.drawCount()==4&&combined.fullbrightCount()==2,
        "actual native four-phase source sequence owns static and weighted shiny/emboss counts"); samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual mixed source sequence canonical direct list");
    const auto before=accepted::info->GetNumStoredMessages(); require(combined.record(commands.list(),bump.materialResourceAt(0),target.depth.Get(),side,side)==E_INVALIDARG&&!combined.recorded()&&!shiny.recorded()&&!bump.recorded()&&accepted::info->GetNumStoredMessages()==before,
        "whole four-phase sequence preflights both input graphs before any child records");
    require(combined.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,1,3)==E_INVALIDARG&&!combined.recorded(),"whole source sequence rejects partial/regrouped range before any phase");
    const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{.25f,.5f,.75f,.625f}},false); clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    shinyPacket.clear(); shinyView={}; bumpPacket.clear(); bumpView={}; pbr={}; history={}; staticShiny=full::Fixture{}; weightedShiny=full::Fixture{}; staticBump=Fixture{}; weightedBump=Fixture{};
    require(SUCCEEDED(combined.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&shiny.recorded()&&bump.recorded()&&combined.recorded(),"actual source four-phase record after all authoring inputs expire");
    const auto actual=alpha_ssr_test::retiredReadback(device,queue,target,commands); Image expected; expected.depth=depthPlane();
    for(unsigned at=0;at<side*side;++at) { Pixel wrong{}; expected.pixels[at]=staticReference.terminal.pixels[at];
        for(unsigned c=0;c<3;++c) { expected.pixels[at][c]*=2*factorStatic.pixels[at][c]; wrong[c]=expected.pixels[at][c]; }
        expected.pixels[at][1]=weightedReference.terminal.pixels[at][1]; wrong[1]=weightedReference.terminal.pixels[at][1]*2*factorStatic.pixels[at][1];
        for(unsigned c=0;c<3;++c) { expected.pixels[at][c]*=2*factorWeighted.pixels[at][c]; wrong[c]*=2*factorWeighted.pixels[at][c]; }
        expected.pixels[at][3]=.625f; orderControls+=std::fabs(expected.pixels[at][1]-wrong[1])>.002f; }
    compare(actual,expected,"source order staticShiny -> staticBump -> weightedShiny -> weightedBump preserves glow alpha and depth");
    require(orderControls>0,"regrouping shiny passes ahead of bump changes actual source green channel beyond unchanged forward bound");
}
static void validateDebug() {
    const auto inside=[](UINT64 index,const auto& spans) { return std::any_of(spans.begin(),spans.end(),[index](const auto& span){return index>=span.first&&index<span.second;}); };
    unsigned knownSampler=0,knownClear=0;
    for(UINT64 i=0;i<accepted::info->GetNumStoredMessages();++i) { SIZE_T bytes=0; require(SUCCEEDED(accepted::info->GetMessage(i,nullptr,&bytes)),"post bump retained diagnostic size"); std::vector<unsigned char> data(bytes);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data()); require(SUCCEEDED(accepted::info->GetMessage(i,message,&bytes)),"post bump retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"post bump D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const bool sampler=inside(i,samplerSpans)||inside(i,accepted::samplers)||inside(i,common::samplers); bool inherited=false;
        for(const char* filter:{"MIN_MAG_MIP_POINT","MIN_MAG_LINEAR_MIP_POINT","MIN_MAG_MIP_LINEAR","MIN_POINT_MAG_MIP_LINEAR"}) {
            const std::string exact="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_"+std::string(filter)+" is not a comparison filter.";
            inherited|=std::strstr(message->pDescription,exact.c_str())!=nullptr; }
        if(sampler&&inherited) ++knownSampler;
        else if((inside(i,clearSpans)||inside(i,accepted::clears))&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++knownClear;
        else { std::cerr<<"Post bump warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified post bump D3D12 warning"); }
    }
    require(accepted::info->GetNumMessagesDiscardedByMessageCountLimit()==0,"post bump no blanket filters or discarded diagnostics");
    std::cout<<"[PASS] POST_BUMP debug new warnings/errors/corruption/discarded=0 inherited scoped clear="<<knownClear<<" sampler="<<knownSampler<<std::endl;
}
}
int main(int argc,char** argv) {
    post_bump_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"POST_BUMP suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"post bump actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"post bump DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"post bump hardware metadata"); if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"post bump requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered post bump diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"post bump actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"post bump independent foreign device");
    spatial_alpha_test::gl_oracle::Context context; post_bump_test::Stock stock;
    post_bump_test::cases(stock,device.Get(),queue.Get()); post_bump_test::paletteCases(stock,device.Get(),queue.Get()); post_bump_test::offsetCases(stock,device.Get(),queue.Get());
    post_bump_test::admission(device.Get(),foreign.Get(),queue.Get()); post_bump_test::sequence(stock,device.Get(),queue.Get()); post_bump_test::validateDebug();
    std::cout<<"[PASS] Native POST_BUMP CPU="<<post_bump_test::cpuChecks<<" actualObjectsBumpVFPairs="<<post_bump_test::shaderPairs<<" nativeImages="<<post_bump_test::images
        <<" observedDualImagePairs="<<post_bump_test::observedPairs<<" wrongDualUV="<<post_bump_test::dualUvControls<<" wrongOffset="<<post_bump_test::offsetControls<<" wrongGroupedOrder="<<post_bump_test::orderControls
        <<" originalForwardBound=.002 originalD32Bound=.000001 GLSceneImageUploadsToNative=0"<<std::endl; return 0;
}
