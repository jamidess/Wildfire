// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Deferred PASS_BUMP: the unchanged complete bumpV/F program is an independent
// GL observer. MATERIAL containers are upload/ownership plumbing, not an oracle.
#include "../firedodo_native_bump_renderer.h"
#pragma push_macro("main")
#undef main
#define main bumpUnusedSimpleShinyMain
#include "firedodo_native_simple_shiny_test.cpp"
#undef main
#pragma pop_macro("main")

namespace bump_test {
namespace simple=simple_shiny_test;
namespace accepted=legacy_ssr_test;
namespace spatial=legacy_spatial_test;
namespace common=mesh_spatial_test;
namespace frozen=firedodo_native_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Scene=common::Scene; using Pixels=common::Image; using Pixel=common::Pixel;
using History=ssr_test::History; using Data=pbr_spatial_test::Data;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,geometryPairs=0,terminalPairs=0,basisControls=0,activeLocal=0,activeSsr=0;
static std::vector<std::pair<UINT64,UINT64>> producerSamplers;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture {
    frozen::LegacyFixture material=frozen::legacyFixture(); GrassDrawMatrices pose=frozen::legacyMatrices(); bool rigged=false;
    explicit Fixture(unsigned shine=191,bool weighted=false,unsigned phase=0,bool varying=false):rigged(weighted) {
        pose.modelView[11]=-1.7f;
        material.material.hasNormalMap=true; material.material.hasSpecularMap=false;
        material.material.alphaMode=LegacyMaterialAlphaMode::Opaque; material.material.minimumAlpha=0;
        material.material.emissiveBrightness=0; material.material.envIntensity=.91f; material.material.specularColor={{.1f,.2f,.3f,.9f}};
        for(unsigned i=0;i<4;++i) { auto& v=material.vertices[i]; v.normal={{0,0,1}}; v.tangent={{1,0,0,1}};
            v.color={{153,204,89,static_cast<std::uint8_t>(shine)}}; v.weights={{.25f,1.75f,0,0}};
            // Deliberately different MATERIAL UV1/UV2 must never affect BUMP.
            v.uv[1]={{.17f,.83f}}; v.uv[2]={{.93f,.11f}};
            if(varying) { v.normal={{.09f*static_cast<float>(i),-.14f*static_cast<float>(i),1}};
                v.tangent={{1,.12f*static_cast<float>(i),.04f*static_cast<float>(i),i&1?-1.f:1.f}}; } }
        material.animation[3]=material.animation[7]=phase?.5f:0;
        material.textures[0]=frozen_pbr::texture(95300,{{.15f,.31f,.47f,0},{.73f,.19f,.37f,.499f},{.21f,.59f,.43f,.5f},{.66f,.41f,.17f,1}},2,2);
        material.textures[1]=frozen_pbr::texture(95301,{{.62f,.27f,.93f,0},{.35f,.68f,.91f,1},{.72f,.57f,.87f,.17f},{.41f,.31f,.95f,.9f}},2,2);
        if(weighted) { const auto joints=accepted::joints(); pose.skin.joints.assign(joints.begin(),joints.end());
            pose.modelViewProjection[10]=-.5f; pose.modelViewProjection[11]=-.25f; }
    }
    LegacyMaterialDrawSource source(Id resource=95310) const { auto draw=material.source(resource,rigged); draw.textures[2]=draw.textures[0]; return draw; }
    void flatBump() { material.textures[1]=frozen_pbr::texture(95301,{{.5f,.5f,1,0}}); }
};
static LegacyMaterialSnapshot capture(const std::vector<Fixture>& inputs) {
    std::vector<LegacyMaterialDrawSource> draws; for(std::size_t i=0;i<inputs.size();++i) draws.push_back(inputs[i].source(95310+i));
    LegacyMaterialSnapshot result; require(result.capture({801,1,95320,1},draws.data(),draws.size())==GrassCheck::Ready,
        "actual BUMP source snapshot owns effective diffuse/bump images, raw vertices, U32 indices, swizzles and animated matrix"); return result;
}
static GrassFrameView view(const std::vector<Fixture>& inputs) { auto result=frozen::legacyView(inputs.size());
    for(std::size_t i=0;i<inputs.size();++i) result.matrices[i]=inputs[i].pose; return result; }
static void cpu() {
    for(unsigned shine:{0u,63u,127u,191u}) for(bool weighted:{false,true}) { Fixture f(shine,weighted,1,true); auto packet=capture({f}); f=Fixture{};
        check(validBumpSnapshot(packet)&&packet.vertices()[0].color[3]==shine&&packet.draws()[0].skinned==weighted&&
            packet.draws()[0].textureMatrix[3]==.5f&&packet.draws()[0].textureIndices[2]==packet.draws()[0].textureIndices[0],
            "captured shininess bytes/weighted geometry/animated matrix/two effective maps survive authoring destruction"); }
    Fixture f; for(unsigned kind=0;kind<6;++kind) { auto bad=f; if(kind==0) bad.material.material.hasNormalMap=false;
        else if(kind==1) bad.material.material.hasSpecularMap=true; else if(kind==2) bad.material.material.emissiveBrightness=.1f;
        else if(kind==3) bad.material.material.minimumAlpha=-.01f; else if(kind==4) bad.material.material.minimumAlpha=1.01f;
        else bad.material.material.alphaMode=LegacyMaterialAlphaMode::Emissive;
        check(!validBumpSnapshot(capture({bad})),"BUMP opt-in refuses ordinary MATERIAL/specular/emissive/invalid cutoff policies"); }
    auto draw=f.source(); LegacyMaterialSnapshot packet; GrassCaptureDiagnostic diagnostic;
    auto extra=draw; extra.textures[2]=&f.material.textures[2];
    check(packet.capture({801,1,95320,1},&extra,1)==GrassCheck::Ready&&!validBumpSnapshot(packet),
        "a distinct third map may be a valid MATERIAL container but cannot enter the dedicated two-map BUMP shader");
    for(unsigned kind=0;kind<3;++kind) { auto bad=draw; if(kind==0) bad.vertexCount=LegacyMaterialSnapshot::maxVertices+1;
        else if(kind==1) bad.indexCount=LegacyMaterialSnapshot::maxIndices+1; else bad.material.textureSwizzles[1][0]=9999;
        check(packet.capture({801,1,95320,1},&bad,1,&diagnostic)!=GrassCheck::Ready&&!packet.ready(),
            "unchanged geometry/image budgets and malformed active swizzle fail atomically before oversized payload reads"); }
    check(packet.capture({801,1,95320,1},&draw,LegacyMaterialSnapshot::maxDraws+1,&diagnostic)==GrassCheck::Limit&&!packet.ready()&&
        packet.capture({801,1,95320,1},&draw,1)==GrassCheck::Ready,"draw cap refuses before source traversal and corrected capture retries");
    check(legacyMaterialTextureBytesFit(LegacyMaterialLimits::maxTextureBytes-1,1)&&!legacyMaterialTextureBytesFit(LegacyMaterialLimits::maxTextureBytes,1)&&
        !legacyMaterialTextureBytesFit((std::numeric_limits<std::uint64_t>::max)(),1),"BUMP retains exact original image-byte cap and overflow-safe accounting");
    const std::array<std::uint16_t,6> u16{{0,2,1,2,3,1}}; std::array<std::uint32_t,6> copied{};
    std::copy(u16.begin(),u16.end(),copied.begin()); f.material.indices=copied; packet=capture({f,Fixture(63,true)});
    check(packet.draws()[1].firstIndex==6&&packet.draws()[1].firstVertex==4&&packet.indices()[6]>=4&&packet.indices()[11]>=4,
        "captured U16 corner values converted losslessly to U32 then packed with independent second-draw global vertices");
    BumpRenderer renderer; check(!renderer.output(0)&&!renderer.depthOutput()&&!renderer.readbackCommands()&&renderer.resourceBuilds()==0,
        "fresh BUMP owner exposes no successful GPU generation");
    std::cout<<"[PASS] Deferred BUMP CPU source/policy/caps checks="<<cpuChecks<<std::endl;
}
static Scene produce(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,const TerrainPbrLightingSnapshot& pbr,
    CloudTargetLayout layout=CloudTargetLayout::ViewerHDR) {
    Scene result; result.pbr=pbr; auto packet=capture(inputs); auto camera=view(inputs); BumpRenderer renderer; std::string diagnostic;
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(layout),packet,&diagnostic)),
        "dedicated native deferred BUMP pipeline compiles exact four-plane producer"); const auto clear=accepted::info->GetNumStoredMessages(); producerSamplers.emplace_back(begin,clear);
    require(SUCCEEDED(renderer.record(packet,camera)),"actual BUMP per-draw vertex/skin/basis/texture raster records");
    common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages()); accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages());
    TerrainOutputSnapshot owned; require(SUCCEEDED(renderer.snapshot(owned)),"native BUMP independent immutable material/depth copies");
    std::array<CloudReadback,4> reads; CloudReadback depth;
    for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].create(device,renderer.output(role),side,side))&&
        SUCCEEDED(reads[role].record(renderer.readbackCommands(),renderer.output(role))),"all four actual BUMP G-buffer planes observed");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),side,side))&&SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"actual BUMP D32 observed");
    auto changed=inputs[0]; changed.material.vertices[0].color[0]^=127; const auto mutation=capture({changed});
    require(renderer.record(mutation,view({changed}))==E_UNEXPECTED&&renderer.resourceBuilds()==1,"unsubmitted BUMP generation refuses source mutation");
    Com<ID3D12Fence> gate; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1))&&SUCCEEDED(renderer.submit()),
        "first fence holds immutable BUMP vertex/index/two-image/material/complete palette generation"); packet.clear(); camera={}; inputs.clear();
    require(renderer.ready()==E_PENDING&&renderer.record(mutation,view({changed}))==E_PENDING&&renderer.resourceBuilds()==1,
        "pending BUMP GPU owner refuses replacement without dropping or reallocating its immutable generation");
    require(SUCCEEDED(gate->Signal(1))&&SUCCEEDED(renderer.wait(30000)),"destroyed authoring source remains valid through first producer fence");
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto at=y*side+x;
        for(unsigned role=0;role<4;++role) require(SUCCEEDED(reads[role].copyRgbaPixel(x,y,result.planes[role][at])),"actual BUMP material pixel readback");
        require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at])),"actual BUMP source depth pixel readback"); }
    if(layout==CloudTargetLayout::ViewerHDR) { Frame frame; frame.number=801; frame.reset=Reset::FirstFrame;
        TerrainSceneFrameOwner owner; TerrainSceneInput adopted; bool masked=false; for(const auto& draw:mutation.draws()) masked|=draw.material.minimumAlpha>0;
        require(owner.adopt(std::move(owned),frame,{side,side},adopted,Opaque|(masked?Alpha:0u)),"actual BUMP typed material/depth packet owns exact scene coverage");
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(result.native.record(device,commands.list(),adopted))&&
            SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"typed BUMP scene remains independent after native producer and authoring storage expire"); }
    return result;
}
struct Stock:simple::Stock {
    std::array<GLuint,2> bumpPrograms{}; GLuint depthTexture=0;
    struct Material { std::array<Pixels,4> planes{}; std::array<float,side*side> depth{}; };
    static std::string prefixBump() { auto result=prefixSimple(); const std::string original="#define MAX_JOINTS_PER_MESH_OBJECT 2";
        const auto at=result.find(original); require(at!=std::string::npos,"BUMP GL observer preserves actual viewer110 linked joint bound");
        result.replace(at,original.size(),"#define MAX_JOINTS_PER_MESH_OBJECT 110"); return result; }
    Stock() {
        for(unsigned weighted=0;weighted<2;++weighted) { auto current=api.glCreateProgram(); bumpPrograms[weighted]=current;
            const auto vertex=prefixBump()+(weighted?"#define HAS_SKIN 1\n":"");
            if(weighted) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
            attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/deferred/bumpV.glsl"));
            const auto fragment=prefixBump()+"#define FRAGMENT_SHADER 1\n";
            attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
            attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/bumpF.glsl"));
            outputLocation(current,0,"frag_data"); link(current,"actual complete unchanged static/weighted bumpV/F links without MATERIAL replacement"); }
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(1,&depthTexture); glBindTexture(GL_TEXTURE_2D,depthTexture);
        glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depthTexture,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"four independent32F material planes plus actual stock D32 observer");
    }
    void geometryDraw(const Fixture& input,std::size_t paletteUploadCount=(std::numeric_limits<std::size_t>::max)()) {
        program=bumpPrograms[input.rigged?1:0]; api.glUseProgram(program); auto mvp=input.pose.modelViewProjection;
        for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,mvp.data());
        matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.material.animation.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(input.rigged) { const auto count=paletteUploadCount==(std::numeric_limits<std::size_t>::max)()?input.pose.skin.joints.size():paletteUploadCount;
            require(count<=input.pose.skin.joints.size(),"actual BUMP GL short palette upload within captured effective110 state");
            if(count) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(count),GL_FALSE,input.pose.skin.joints[0].data()); }
        f("minimum_alpha",input.material.material.minimumAlpha); f("mirror_flag",0);
        std::array<GLuint,2> textures{}; glGenTextures(2,textures.data());
        const auto wrap=[](SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:(value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        for(unsigned role=0;role<2;++role) { const auto& image=input.material.textures[role]; const auto& mip=image.mips[0]; api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]);
            require(image.format==SkyTextureFormat::LinearRGBA32F,"bounded BUMP raw floating source textures remain independent of native typed target conversion");
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(image.v));
            std::array<GLint,4> selectors{}; for(unsigned c=0;c<4;++c) selectors[c]=static_cast<GLint>(input.material.material.textureSwizzles[role][c]);
            glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,selectors.data()); api.glUniform1i(api.glGetUniformLocation(program,role?"bumpMap":"diffuseMap"),role); }
        std::array<LegacyMaterialVertex,6> vertices{}; for(unsigned i=0;i<6;++i) vertices[i]=input.material.vertices[input.material.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) { const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(LegacyMaterialVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        bind("position",3,GL_FLOAT,false,offsetof(LegacyMaterialVertex,position)); bind("normal",3,GL_FLOAT,false,offsetof(LegacyMaterialVertex,normal));
        bind("texcoord0",2,GL_FLOAT,false,offsetof(LegacyMaterialVertex,uv)); bind("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(LegacyMaterialVertex,color));
        bind("tangent",4,GL_FLOAT,false,offsetof(LegacyMaterialVertex,tangent)); bind("weight4",4,GL_FLOAT,false,offsetof(LegacyMaterialVertex,weights));
        glDrawArrays(GL_TRIANGLES,0,6); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer); glDeleteTextures(2,textures.data());
    }
    Material geometry(const std::vector<Fixture>& inputs,std::size_t paletteUploadCount=(std::numeric_limits<std::size_t>::max)()) {
        renderState(); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glClearDepth(1); glClear(GL_DEPTH_BUFFER_BIT);
        for(const auto& input:inputs) geometryDraw(input,paletteUploadCount); const auto observed=read(); Material result;
        result.planes={{observed.terminal.pixels,observed.environment[0],observed.environment[1],observed.environment[2]}};
        std::array<float,side*side> bottom{}; glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result.depth[y*side+x]=bottom[(side-1-y)*side+x];
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"complete unchanged BUMP material/depth GL execution clean"); glDisable(GL_DEPTH_TEST); return result;
    }
    ~Stock() { api.glUseProgram(0); for(auto current:bumpPrograms) api.glDeleteProgram(current); glDeleteTextures(1,&depthTexture); }
};
static void compareMaterial(const Scene& scene,const Stock::Material& reference,CloudTargetLayout layout,const char* label) {
    unsigned covered=0; for(unsigned at=0;at<side*side;++at) { covered+=reference.depth[at]<1;
        for(unsigned role=0;role<4;++role) for(unsigned c=0;c<4;++c) { const float bound=layout==CloudTargetLayout::ViewerHDR?(role<2?.0041f:(role==2?.00006f:.002f)):.0012f;
            const float expected=reference.planes[role][at][c],actual=scene.planes[role][at][c];
            if(!std::isfinite(actual)||std::fabs(actual-expected)>=bound) std::cerr<<label<<" pixel="<<at<<" role="<<role<<" c="<<c<<" native="<<actual<<" stock="<<expected<<std::endl;
            require(std::isfinite(actual)&&std::fabs(actual-expected)<bound,"actual BUMP four material planes match unchanged full bumpV/F at original typed material bounds"); }
        require(std::fabs(scene.depth[at]-reference.depth[at])<.00002f,"actual BUMP raw cutoff/skin/raster depth matches unchanged full GL program at original D32 bound"); }
    require(covered>0,"actual complete BUMP source geometry comparison checks covered pixels"); ++geometryPairs; std::cout<<"[PASS] BUMP "<<label<<" covered="<<covered<<std::endl;
}
static void basisControl(const Fixture& input,const Stock::Material& reference) {
    auto wrong=input.material; for(auto& v:wrong.vertices) v.uv[1]=v.uv[0];
    const auto vertex=frozen::legacyVertexOracle(wrong,input.pose,input.rigged); unsigned distinct=0;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto coordinates=frozen::legacyPixelCoordinates(vertex,x,y);
        // Exact old MATERIAL reconstruction: interpolate N/T, then cross and
        // apply the GL last provoking corner's flat sign. UV is held identical,
        // so only basis construction can discriminate this negative control.
        const auto old=frozen::legacyOracle(wrong,vertex,coordinates.first,wrong.vertices[1].tangent[3]);
        for(unsigned c=0;c<2;++c) distinct+=std::fabs(old.planes[2][c]-reference.planes[2][y*side+x][c])>=.00006f; }
    require(distinct>0,"actual per-vertex signed BUMP TBN rows reject old MATERIAL cross-after-interpolation at unchanged encoded-normal bound"); basisControls+=distinct;
}
static void geometryCases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; const auto pbr=accepted::probe(controls,false);
    for(bool weighted:{false,true}) for(unsigned shine:{0u,63u,127u,191u}) { const Fixture f(shine,weighted,weighted?1u:0u,true);
        const auto scene=produce(device,queue,{f},pbr); const auto reference=stock.geometry({f});
        compareMaterial(scene,reference,CloudTargetLayout::ViewerHDR,"actual static/weighted varying signed TBN and shiny byte"); basisControl(f,reference);
        for(unsigned at=0;at<side*side;++at) { require(scene.depth[at]<1,"vertex shiny alpha0 retains BUMP texture coverage rather than becoming opacity");
            const float shineValue=shine/255.f; for(float value:scene.planes[1][at]) require(std::fabs(value-shineValue)<.000001f,"raw vertex shiny byte populates all four spec components independent of bump alpha");
            require(std::fabs(scene.planes[2][at][2]-shineValue)<.00006f&&scene.planes[0][at][3]==0&&scene.planes[3][at]==Pixel{},
                "raw vertex shiny byte populates env; diffuse alpha/emissive and fourth plane remain exactly zero"); }
        auto changed=f; auto& mip=changed.material.textures[1].mips[0];
        for(unsigned at=0;at<mip.width*mip.height;++at) { const float alpha=at&1?.031f:.997f; std::memcpy(mip.bytes.data()+at*16+12,&alpha,4); }
        changed.material.textures[1].revision=skyTextureContentRevision(changed.material.textures[1]);
        for(auto& v:changed.material.vertices) { v.uv[1]={{.91f,.03f}}; v.uv[2]={{.22f,.98f}}; }
        const auto independent=produce(device,queue,{changed},pbr); compareMaterial(independent,stock.geometry({changed}),CloudTargetLayout::ViewerHDR,"unused bump-alpha and decoy UV1/UV2 identity");
        require(independent.planes==scene.planes&&independent.depth==scene.depth,"changing every bump-alpha sample and MATERIAL-only UV1/UV2 is byte-exact BUMP identity");
    }
    for(bool weighted:{false,true}) for(bool maskMode:{false,true}) { Fixture f(0,weighted,1,true); f.material.material.minimumAlpha=.5f;
        f.material.material.alphaMode=maskMode?LegacyMaterialAlphaMode::AlphaMask:LegacyMaterialAlphaMode::Opaque;
        const auto scene=produce(device,queue,{f},pbr); const auto reference=stock.geometry({f}); compareMaterial(scene,reference,CloudTargetLayout::ViewerHDR,"literal raw diffuse alpha cutoff including equality and vertex-alpha0");
        unsigned below=0,equal=0; const auto vertex=frozen::legacyVertexOracle(f.material,f.pose,weighted);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto uv=frozen::legacyPixelCoordinates(vertex,x,y).first;
            const auto raw=frozen::legacySample(f.material.textures[0],frozen::legacyRoleUv(f.material,0,uv)); const auto at=y*side+x;
            if(raw[3]==.499f) { ++below; require(scene.depth[at]==1&&scene.planes[0][at]==Pixel{}&&scene.planes[2][at]==Pixel{},
                "diffuse alpha below cutoff by less than1/512 still discards in BUMP, including Opaque material container mode"); }
            if(raw[3]==.5f) { ++equal; require(scene.depth[at]<1,"raw diffuse alpha exactly equal cutoff retains vertex-alpha0 BUMP surface"); } }
        require(below>0&&equal>0,"literal cutoff compares actual below/equal source samples, not vacuous all-covered alpha");
    }
    Fixture filtered(127,true,1,true); filtered.material.textures[0].filter=filtered.material.textures[1].filter=SkyTextureFilter::Linear;
    filtered.material.textures[0].u=filtered.material.textures[1].u=SkyTextureWrap::Mirror;
    filtered.material.textures[0].v=filtered.material.textures[1].v=SkyTextureWrap::Clamp;
    filtered.material.material.textureSwizzles[0]={{6405,6403,6404,6406}}; filtered.material.material.textureSwizzles[1]={{6404,6403,6405,1}};
    filtered.material.animation[3]=-.27f; filtered.material.animation[7]=.23f;
    const auto reference=stock.geometry({filtered}); compareMaterial(produce(device,queue,{filtered},pbr),reference,CloudTargetLayout::ViewerHDR,"actual linear filtering/mirror-clamp/independent swizzles and shared UV0 animation");
    compareMaterial(produce(device,queue,{filtered},pbr,CloudTargetLayout::FloatDiagnostic),reference,CloudTargetLayout::FloatDiagnostic,"actual raw FloatDiagnostic material/depth producer at original float bounds");
}
static void paletteAndBank(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; const auto pbr=accepted::probe(controls,false); Fixture complete(191,true,1,true);
    complete.pose.skin.joints.assign(110,frozen::legacyJointIdentity()); complete.pose.skin.joints[0][3]=-.25f; complete.pose.skin.joints[0][7]=-.125f;
    complete.pose.skin.joints[109][3]=.25f; complete.pose.skin.joints[109][7]=.125f;
    for(auto& v:complete.material.vertices) v.weights={{200.5f,-.5f,0,0}};
    compareMaterial(produce(device,queue,{complete},pbr),stock.geometry({complete}),CloudTargetLayout::ViewerHDR,
        "actual linked110 BUMP palette and active globally clamped109/0 retain pre-clamp fractional weights");
    auto effective=complete; effective.pose.skin.joints[0][3]=-.125f; effective.pose.skin.joints[0][7]=-.0625f;
    stock.program=stock.bumpPrograms[1]; stock.api.glUseProgram(stock.program);
    stock.palette(stock.api.glGetUniformLocation(stock.program,"matrixPalette"),1,GL_FALSE,effective.pose.skin.joints[0].data());
    for(unsigned i=0;i<110;++i) { std::array<float,12> linked{}; const auto name="matrixPalette["+std::to_string(i)+"]"; const auto location=stock.api.glGetUniformLocation(stock.program,name.c_str());
        require(location>=0,"all110 actual linked BUMP palette entries observable"); stock.uniform(stock.program,location,linked.data()); effective.pose.skin.joints[i]=skinJointFromOpenGL(linked); }
    require(effective.pose.skin.joints[109]==complete.pose.skin.joints[109]&&effective.pose.skin.joints[0]!=complete.pose.skin.joints[0],
        "actual short one-joint upload preserves previously uploaded active tail109 and captures its effective full state");
    compareMaterial(produce(device,queue,{effective},pbr),stock.geometry({effective},0),CloudTargetLayout::ViewerHDR,
        "actual linked short-upload palette tail, vertex endpoints and transformed tangent basis");
    Fixture first(63,false,0,true),second(191,true,1,true); second.material.textures[0].resource+=30; second.material.textures[1].resource+=30;
    second.material.textures[0]=frozen_pbr::texture(second.material.textures[0].resource,{{.9f,.12f,.38f,1},{.14f,.83f,.3f,1},{.41f,.19f,.91f,1},{.76f,.59f,.12f,1}},2,2);
    for(float depth:{.2f,.6f}) { auto changed=second; changed.pose.modelViewProjection[10]=0; changed.pose.modelViewProjection[11]=depth;
        const std::vector<Fixture> bank{first,changed}; compareMaterial(produce(device,queue,bank,pbr),stock.geometry(bank),CloudTargetLayout::ViewerHDR,
            "actual mixed static/weighted two-image bank firstIndex/global vertex offsets and near/far LEQUAL winner"); }
}
static void compareTerminal(const Pixels& actual,const Stock::Result& reference,const TerrainLightingParameters& light,const char* label) {
    for(unsigned at=0;at<side*side;++at) { for(unsigned c=0;c<3;++c) { const float expected=reference.terminal.pixels[at][c]*light.preExposure,bound=.002f+.001f*std::fabs(expected);
        if(!std::isfinite(actual[at][c])||std::fabs(actual[at][c]-expected)>=bound) std::cerr<<label<<" pixel="<<at<<" c="<<c<<" native="<<actual[at][c]<<" stock="<<expected<<" bound="<<bound<<std::endl;
        require(std::isfinite(actual[at][c])&&std::fabs(actual[at][c]-expected)<bound,"actual BUMP typed fields consumed by unchanged soften legacy terminal at original .002+.001abs bound"); }
        require(actual[at][3]==1,"covered native BUMP lit scene retains exact opaque composition alpha1"); }
    ++terminalPairs; std::cout<<"[PASS] BUMP "<<label<<std::endl;
}
static Pixels pointDraw(ID3D12Device* device,ID3D12CommandQueue* queue,const Scene& scene,const TerrainLightingParameters& light,const frozen::LegacyLightingFixture& controls) {
    TerrainSunShadowSnapshot shadow; shadow.extent={side,side}; shadow.texels.assign(side*side,controls.shadow);
    TerrainAmbientOcclusionSnapshot ao; ao.extent={side,side}; ao.texels.assign(side*side,controls.ao);
    TerrainPointLightSnapshot point; point.inverseProjection=scene.pbr.inverseProjection; point.lights={controls.point};
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"actual BUMP legacy point-light caller list");
    TerrainLightingDiagnosticFrame output; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(simple::record(output,device,commands.list(),scene,light,&scene.pbr,nullptr,nullptr,false,true,nullptr,&shadow,&ao,&point)),
        "actual BUMP G-buffer consumes existing legacy kind1 point specular/diffuse and shadow/AO path");
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); CloudReadback read;
    require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color()))&&
        SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"owned BUMP legacy point-light typed HDR terminal retires"); return common::readImage(read);
}
static void lighting(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    frozen::LegacyLightingFixture controls; controls.radiance={{.8f,.6f,.4f}}; auto history=accepted::history(device,queue,.345f); stock.spatial=nullptr;
    for(bool weighted:{false,true}) for(bool classic:{false,true}) { const Fixture f(191,weighted,1,true); const auto scene=produce(device,queue,{f},accepted::probe(controls,true));
        auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson; const auto light=accepted::lighting(classic);
        compareTerminal(spatial::deferredDraw(device,queue,scene,light,controls,nullptr),stock.terminal(scene,light,history,p,controls),light,
            "actual mapped signed-TBN static/weighted modern/classic default dual reflection provider and legacy terminal"); }
    Fixture flat(127,true,1); flat.flatBump(); const auto scene=produce(device,queue,{flat},accepted::probe(controls,false));
    auto p=accepted::parameters(scene.pbr); p.poisson=stock.poisson;
    for(unsigned kind=0;kind<3;++kind) { auto active=controls; auto light=accepted::lighting(kind==2); if(kind==0) { active.shadow=.37f; active.ao=.45f; active.specularOcclusion=true; }
        else if(kind==1) { active.radianceScale=.4f; active.irradianceScale=.6f; active.lutScale=.35f; light.preExposure=.125f; }
        else { active.pointLight=true; light.preExposure=2; }
        auto controlled=produce(device,queue,{flat},accepted::probe(active,false)); const auto actual=active.pointLight?pointDraw(device,queue,controlled,light,active):spatial::deferredDraw(device,queue,controlled,light,active,nullptr);
        auto scalar=flat.material; scalar.material.hasNormalMap=scalar.material.hasSpecularMap=false; const float shine=flat.material.vertices[0].color[3]/255.f;
        scalar.material.specularColor={{shine,shine,shine,shine}}; scalar.material.envIntensity=shine;
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { const auto expected=frozen::legacyLitOracle(scalar,light,active,x,y);
            for(unsigned c=0;c<3;++c) require(std::fabs(actual[y*side+x][c]-expected[c])<.002f+.001f*std::fabs(expected[c]),
                "flat effective BUMP normals independently retain unchanged scalar legacy shadow/AO/LUT/scales/exposure/local-light equations"); }
        if(!active.pointLight) compareTerminal(actual,stock.terminal(controlled,light,history,p,active),light,"actual soften BUMP shadow/AO/specular occlusion/LUT/scales/exposure");
    }
    Data data; data.directional=true; data.volume.influences.resize(2); data.volume.influences[1].index[3]=1; data.volume.influences[1].sphere={{0,0,-1,4}};
    const auto packet=data.capture(); stock.spatial=&data; auto localScene=produce(device,queue,{Fixture(191,true,1,true)},spatial::defaultProbe(data));
    p=accepted::parameters(localScene.pbr); p.poisson=stock.poisson; const auto light=accepted::lighting(); const auto local=spatial::deferredDraw(device,queue,localScene,light,controls,&packet);
    compareTerminal(local,stock.terminal(localScene,light,history,p,controls),light,"actual mapped BUMP local/default three-channel probe selection");
    activeLocal=spatial::differences(local,spatial::deferredDraw(device,queue,localScene,light,controls,nullptr)); require(activeLocal>0,"actual BUMP local probe changes native terminal beyond owned default radiance"); stock.spatial=nullptr;
    Fixture shiny(191,true,1); shiny.flatBump(); auto hdr=controls; hdr.radiance={{.2f,.3f,.4f}}; auto shinyScene=produce(device,queue,{shiny},accepted::probe(hdr,false));
    history=accepted::history(device,queue,.345f,true); SsrInput ssr; ssr.history=history.owner; ssr.parameters=accepted::parameters(shinyScene.pbr);
    ssr.parameters.poisson=stock.poisson; ssr.parameters.distanceBias=.1f;
    const auto reflected=spatial::deferredDraw(device,queue,shinyScene,light,hdr,nullptr,&ssr),plain=spatial::deferredDraw(device,queue,shinyScene,light,hdr,nullptr);
    compareTerminal(reflected,stock.terminal(shinyScene,light,history,ssr.parameters,hdr,false),light,"actual defined native BUMP SSR hit and history exposure undo before legacy glossy cap");
    activeSsr=spatial::differences(reflected,plain,.0005f); require(activeSsr>0,"actual high-shiny BUMP defined native history hits contribute beyond original default probes");
    auto twice=accepted::history(device,queue,.345f,true,2),once=accepted::history(device,queue,.345f,true,1); ssr.history=twice.owner;
    const auto exposed=spatial::deferredDraw(device,queue,shinyScene,light,hdr,nullptr,&ssr); ssr.history=once.owner;
    require(exposed==spatial::deferredDraw(device,queue,shinyScene,light,hdr,nullptr,&ssr),"actual native BUMP source-history preexposure1/2 undo is bit-exact");
    ssr.history=history.owner; std::weak_ptr<const SsrSceneHistory> weak=history.owner;
    (void)spatial::deferredDraw(device,queue,shinyScene,light,hdr,nullptr,&ssr,&history,&ssr); require(weak.expired(),
        "actual BUMP consumer retains last immutable native history and owned texture/probe/LUT constants through second fence then releases");
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Fixture f; auto packet=capture({f}); BumpRenderer renderer; const auto before=accepted::info->GetNumStoredMessages();
    auto badConfig=frozen::legacyConfig(); badConfig.emissive=false;
    require(renderer.create(device,queue,badConfig,packet)==E_INVALIDARG&&renderer.create(foreign,queue,frozen::legacyConfig(),packet)==E_INVALIDARG&&
        renderer.resourceBuilds()==0&&renderer.targetGenerations()==0&&accepted::info->GetNumStoredMessages()==before,
        "BUMP exact four-target and canonical queue/device guards reject before allocation or success metadata");
    auto invalid=f; invalid.material.material.hasSpecularMap=true;
    require(renderer.create(device,queue,frozen::legacyConfig(),capture({invalid}))==E_INVALIDARG&&renderer.resourceBuilds()==0&&accepted::info->GetNumStoredMessages()==before,
        "dedicated BUMP preflight refuses MATERIAL shader state before allocations and corrected same-owner create");
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.create(device,queue,frozen::legacyConfig(),packet)),"same BUMP owner accepts corrected exact packet");
    accepted::samplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); producerSamplers.emplace_back(begin,accepted::info->GetNumStoredMessages()); auto badView=view({f}); badView.matrices.clear(); const auto clean=accepted::info->GetNumStoredMessages();
    require(renderer.record(packet,badView)==E_INVALIDARG&&renderer.resourceBuilds()==1&&renderer.targetGenerations()==0&&!renderer.poisoned()&&accepted::info->GetNumStoredMessages()==clean,
        "malformed BUMP pose rejects atomically without targets or commands");
    auto weighted=Fixture(191,true); auto weightedPacket=capture({weighted}); auto weightedView=view({weighted}); weightedView.matrices[0].skin.joints.resize(1);
    require(renderer.record(weightedPacket,weightedView)==E_INVALIDARG&&renderer.resourceBuilds()==1&&renderer.targetGenerations()==0&&accepted::info->GetNumStoredMessages()==clean,
        "active weighted BUMP joint beyond actual captured palette rejects before source-resource replacement");
    auto staticPalette=view({f}); staticPalette.matrices[0].skin.joints={frozen::legacyJointIdentity()};
    require(renderer.record(packet,staticPalette)==E_INVALIDARG&&renderer.resourceBuilds()==1&&accepted::info->GetNumStoredMessages()==clean,
        "static BUMP draw refuses unintended rigged palette before commands");
    const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(renderer.record(packet,view({f}))),"same BUMP owner retries corrected draw after all admission failures");
    common::producerClears.emplace_back(clear,accepted::info->GetNumStoredMessages()); TerrainOutputSnapshot owned;
    require(SUCCEEDED(renderer.snapshot(owned))&&SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"corrected BUMP generation retires material/depth and independent copies");
    const auto unchanged=renderer.resourceBuilds(); const auto nextClear=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(renderer.record(packet,view({f})))&&renderer.resourceBuilds()==unchanged&&renderer.targetGenerations()==1,
        "retired same-content BUMP source reuses owned cache/targets without shader-family mutation");
    common::producerClears.emplace_back(nextClear,accepted::info->GetNumStoredMessages()); require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"same-content BUMP replay retires safely");
}
static void validateDebug() {
    unsigned knownSampler=0,knownLinear=0,knownClear=0;
    const auto inside=[](UINT64 i,const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& r){return i>=r.first&&i<r.second;}); };
    for(UINT64 i=0;i<accepted::info->GetNumStoredMessages();++i) { SIZE_T size=0; require(SUCCEEDED(accepted::info->GetMessage(i,nullptr,&size)),"BUMP diagnostic size"); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); require(SUCCEEDED(accepted::info->GetMessage(i,message,&size)),"BUMP retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"BUMP D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const bool clear=inside(i,accepted::clears)||inside(i,alpha_ssr_test::clears)||inside(i,common::producerClears);
        const bool sampler=inside(i,accepted::samplers)||inside(i,alpha_ssr_test::samplers)||inside(i,common::samplers);
        const bool point=std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")!=nullptr;
        const bool linear=std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT is not a comparison filter.")!=nullptr;
        if(clear&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++knownClear;
        else if(sampler&&point) ++knownSampler;
        // Only the unchanged material uploader's CreateSampler interval may
        // emit its inherited LINEAR comparison-field warning. New lighting
        // intervals and every other warning remain failures.
        else if(inside(i,producerSamplers)&&linear) ++knownLinear;
        else { std::cerr<<"BUMP warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified BUMP D3D12 warning"); }
    }
    require(accepted::info->GetNumMessagesDiscardedByMessageCountLimit()==0,"BUMP has no blanket filters or discarded debug diagnostics");
    std::cout<<"[PASS] BUMP debug new warnings/errors/corruption/discarded=0 inherited scoped clear="<<knownClear<<" POINTsampler="<<knownSampler<<" producerLINEARsampler="<<knownLinear<<std::endl;
}
}
int main(int argc,char** argv) {
    bump_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"BUMP suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"BUMP actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"BUMP DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 desc{};
        require(SUCCEEDED(adapter->GetDesc1(&desc)),"BUMP hardware metadata"); if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"BUMP requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered BUMP retained diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"BUMP canonical direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"BUMP foreign canonical device negative control");
    spatial_alpha_test::gl_oracle::Context context; bump_test::Stock stock;
    require(stock.poisson==ssrDefaultPoisson(),"actual linked BUMP legacy lighting retains unchanged source SSR defaults");
    bump_test::geometryCases(stock,device.Get(),queue.Get()); bump_test::paletteAndBank(stock,device.Get(),queue.Get());
    bump_test::lighting(stock,device.Get(),queue.Get()); bump_test::admission(device.Get(),foreign.Get(),queue.Get()); bump_test::validateDebug();
    std::cout<<"[PASS] Native deferred PASS_BUMP CPU="<<bump_test::cpuChecks<<" actualBumpVFPairs="<<bump_test::geometryPairs<<" actualSoftenPairs="<<bump_test::terminalPairs
        <<" wrongMaterialBasisChannels="<<bump_test::basisControls<<" activeLocalChannels="<<bump_test::activeLocal<<" activeSSRChannels="<<bump_test::activeSsr
        <<" originalDeferredBound=.002+.001abs originalD32Bound=.00002 GLsceneImageUploadsToNative=0 POST_BUMP_scope=0"<<std::endl; return 0;
}
