// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Ordinary opaque fullbright is an independently observed forward base pass.
// It does not require a shiny byte, a reflection provider or scene lighting.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <utility>
#include "../firedodo_native_fullbright_scene.h"
#include "../firedodo_gl_fullbright_capture.h"
#pragma push_macro("main")
#undef main
#define main fullbrightUnusedPostBumpMain
#include "firedodo_native_post_bump_test.cpp"
#undef main
#pragma pop_macro("main")

namespace fullbright_test {
namespace post=post_bump_test;
namespace shiny=fullbright_shiny_test;
namespace accepted=legacy_ssr_test;
namespace frozen=firedodo_native_test;
namespace gl=spatial_alpha_test::gl_oracle;
using Pixel=post::Pixel; using Image=post::Image;
constexpr unsigned side=::extent;
static unsigned cpuChecks=0,pairs=0,images=0,opaquePixels=0,maskPixels=0,sequencePixels=0,capturedDraws=0;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
struct Fixture {
    std::array<FullbrightVertex,4> vertices{}; std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    SkyTextureSnapshot image; GrassDrawMatrices pose; FullbrightDrawState state;
    std::array<float,16> animation{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    bool rigged=false; int textureIndex=1; std::array<std::int32_t,4> textureIndices{{-1,-1,-1,-1}};
    explicit Fixture(bool weighted=false,bool mask=false,unsigned phase=0):rigged(weighted) {
        const shiny::Fixture source(0,weighted,phase); pose=source.pose; animation=source.animation; image=source.image;
        state.alphaMask=mask; state.minimumAlpha=mask?.5f:0; state.colorWriteMask=7; state.blendEnabled=false;
        for(unsigned i=0;i<4;++i) { vertices[i].position=source.vertices[i].position; vertices[i].uv=source.vertices[i].uv;
            vertices[i].color={{153,204,89,128}}; vertices[i].weights=source.vertices[i].weights; }
    }
    FullbrightDrawSource draw(Id resource=98101) const { FullbrightDrawSource result; result.resource=resource; result.revision=1;
        result.vertices=vertices.data(); result.vertexCount=vertices.size(); result.indices=indices.data(); result.indexCount=indices.size();
        result.texture=&image; result.textureMatrix=animation; result.state=state; result.skinned=rigged; return result; }
};
static FullbrightSnapshot snapshot(const std::vector<Fixture>& inputs) { std::vector<FullbrightDrawSource> sources;
    for(std::size_t i=0;i<inputs.size();++i) sources.push_back(inputs[i].draw(98101+i)); FullbrightSnapshot result;
    require(result.capture({801,1,98120,1},sources.data(),sources.size())==GrassCheck::Ready,"ordinary/mask fullbright independently owns color alpha, image, UV and weighted source bytes"); return result; }
static GrassFrameView view(const std::vector<Fixture>& inputs) { auto result=frozen::legacyView(inputs.size()); for(std::size_t i=0;i<inputs.size();++i) result.matrices[i]=inputs[i].pose; return result; }
static void cpu() {
    for(bool weighted:{false,true}) for(bool mask:{false,true}) { Fixture input(weighted,mask,1); const auto imageRevision=input.image.revision; auto packet=snapshot({input}); input=Fixture{};
        check(packet.ready()&&packet.vertices()[0].color[3]==128&&packet.draws()[0].skinned==weighted&&packet.states()[0].alphaMask==mask&&packet.draws()[0].textureMatrix[3]==.5f&&packet.textures()[0].revision==imageRevision,
            "actual ordinary/mask color alpha, animated UV, effective image and weighted state survive authoring destruction"); }
    Fixture input; const auto source=input.draw(); FullbrightSnapshot packet;
    for(unsigned kind=0;kind<5;++kind) { auto changed=input; if(kind==0) changed.vertices[0].uv[0]=std::numeric_limits<float>::quiet_NaN();
        else if(kind==1) changed.state.minimumAlpha=std::numeric_limits<float>::infinity(); else if(kind==2) changed.state.textureSwizzle[3]=999;
        else if(kind==3) changed.indices[0]=4; else changed.animation[0]=std::numeric_limits<float>::quiet_NaN(); const auto bad=changed.draw();
        check(packet.capture({801,1,98120,1},&bad,1)!=GrassCheck::Ready&&!packet.ready(),"unsupported fullbright UV/cutoff/swizzle/index/matrix data rejects atomically"); }
    auto over=source; over.vertexCount=FullbrightSnapshot::maxVertices+1; check(packet.capture({801,1,98120,1},&over,1)==GrassCheck::Limit&&!packet.ready(),"original forward vertex budget refuses before oversized pointer read");
    over=source; over.indexCount=FullbrightSnapshot::maxIndices+3; check(packet.capture({801,1,98120,1},&over,1)==GrassCheck::Limit&&packet.capture({801,1,98120,1},&source,1)==GrassCheck::Ready,"original forward index budget rejects atomically and corrected capture retries");
    check(FullbrightSnapshot::maxDraws==PostBumpSnapshot::maxDraws&&FullbrightSnapshot::maxVertices==PostBumpSnapshot::maxVertices&&FullbrightSnapshot::maxIndices==PostBumpSnapshot::maxIndices&&FullbrightSnapshot::maxTextureBytes==PostBumpSnapshot::maxTextureBytes,"fullbright base keeps original forward geometry and texture caps");
    FullbrightSceneRecorder fresh; check(!fresh.ready()&&!fresh.recorded()&&fresh.drawCount()==0&&fresh.riggedCount()==0,"fresh independent fullbright owner exposes no successful state");
    std::cout<<"[PASS] Ordinary fullbright CPU="<<cpuChecks<<std::endl;
}
struct Stock:post::Stock {
    std::array<GLuint,8> basePrograms{};
    Stock() { for(unsigned kind=0;kind<8;++kind) { const bool weighted=(kind&1)!=0,masked=(kind&2)!=0,indexed=(kind&4)!=0;
        const auto current=api.glCreateProgram(); basePrograms[kind]=current; const auto prefix=prefixFullbright();
        const auto vertex=prefix+(weighted?"#define HAS_SKIN 1\n":"");
        attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile(indexed?"class1/objects/indexedTextureV.glsl":"class1/objects/nonindexedTextureV.glsl"));
        if(weighted) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile("class1/avatar/objectSkinV.glsl"));
        for(const char* file:{"class1/windlight/atmosphericsVarsV.glsl","class1/windlight/atmosphericsHelpersV.glsl","class1/environment/srgbF.glsl","class1/windlight/atmosphericsFuncs.glsl","class1/windlight/atmosphericsV.glsl","class1/deferred/fullbrightV.glsl"}) attach(current,GL_VERTEX_SHADER,vertex+alpha_ssr_test::sourceFile(file));
        const auto fragment=prefix+"#define FRAGMENT_SHADER 1\n"+(masked?"#define HAS_ALPHA_MASK 1\n":"");
        attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/deferred/globalF.glsl"));
        attach(current,GL_FRAGMENT_SHADER,fragment+alpha_ssr_test::sourceFile("class1/environment/srgbF.glsl"));
        const std::string lookup=indexed?"#define HAS_DIFFUSE_LOOKUP 1\nflat in int vary_texture_index;uniform sampler2D tex0,tex1;vec4 diffuseLookup(vec2 uv){if(vary_texture_index==0)return texture(tex0,uv);else if(vary_texture_index==1)return texture(tex1,uv);return vec4(1,0,1,0);}\n":"";
        attach(current,GL_FRAGMENT_SHADER,fragment+lookup+alpha_ssr_test::sourceFile("class1/deferred/fullbrightF.glsl")); outputLocation(current,0,"frag_color"); api.glLinkProgram(current); GLint linked=0; api.glGetProgramiv(current,GL_LINK_STATUS,&linked);
        if(!linked) { char log[16384]={}; api.glGetProgramInfoLog(current,sizeof(log),nullptr,log); std::cerr<<log; } require(linked!=0,"complete unchanged nonIS_ALPHA fullbrightV/F links ordinary/mask static/weighted110 indexed/nonindexed variants"); }
    }
    std::array<GLuint,2> bindBase(const Fixture& input,bool indexed=true,std::size_t paletteCount=(std::numeric_limits<std::size_t>::max)()) {
        program=basePrograms[(input.rigged?1u:0u)+(input.state.alphaMask?2u:0u)+(indexed?4u:0u)]; api.glUseProgram(program);
        auto mvp=input.pose.modelViewProjection; for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,mvp.data());
        matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.animation.data());
        if(input.rigged) { const auto count=paletteCount==(std::numeric_limits<std::size_t>::max)()?input.pose.skin.joints.size():paletteCount;
            if(count) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(count),GL_FALSE,input.pose.skin.joints[0].data()); }
        observation.glUniform1f(api.glGetUniformLocation(program,"mirror_flag"),0); observation.glUniform1f(api.glGetUniformLocation(program,"minimum_alpha"),input.state.minimumAlpha);
        std::array<GLuint,2> textures{}; glGenTextures(2,textures.data()); const auto wrap=[](SkyTextureWrap mode) { return mode==SkyTextureWrap::Repeat?GL_REPEAT:(mode==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+(role?11:3)); glBindTexture(GL_TEXTURE_2D,textures[role]); const auto& image=input.image;
            for(unsigned level=0;level<image.mips.size();++level) { const auto& mip=image.mips[level]; auto bytes=mip.bytes;
                if(indexed&&static_cast<int>(role)!=input.textureIndex) { const Pixel decoy{{.91f,.07f,.23f,.03f}}; for(std::size_t at=0;at<bytes.size();at+=sizeof(Pixel)) std::memcpy(bytes.data()+at,decoy.data(),sizeof(Pixel)); }
                require(image.format==SkyTextureFormat::LinearRGBA32F,"bounded original fullbright input retains raw texture-alpha precision"); glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,bytes.data()); }
            const auto min=image.filter==SkyTextureFilter::Point?GL_NEAREST:(image.filter==SkyTextureFilter::Linear?GL_LINEAR:(image.filter==SkyTextureFilter::NearestMipLinear?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR_MIPMAP_LINEAR));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,image.filter==SkyTextureFilter::Point?GL_NEAREST:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(image.mips.size()-1)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(image.u)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(image.v));
            std::array<GLint,4> selectors{}; for(unsigned c=0;c<4;++c) selectors[c]=static_cast<GLint>(input.state.textureSwizzle[c]); glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,selectors.data());
            api.glUniform1i(api.glGetUniformLocation(program,indexed?(role?"tex1":"tex0"):"diffuseMap"),indexed?(role?11:3):11); }
        const auto& state=input.state; if(state.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); glDepthFunc(state.depthFunction); glDepthMask(state.depthWrite?GL_TRUE:GL_FALSE);
        if(state.blendEnabled) glEnable(GL_BLEND); else glDisable(GL_BLEND); observation.glBlendFuncSeparate(state.blendSource,state.blendDestination,state.alphaBlendSource,state.alphaBlendDestination);
        observation.glBlendEquationSeparate(state.blendEquationRgb,state.blendEquationAlpha); if(state.cullEnabled) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glCullFace(state.cullFace); glFrontFace(state.frontFace);
        glColorMask((state.colorWriteMask&1)!=0,(state.colorWriteMask&2)!=0,(state.colorWriteMask&4)!=0,(state.colorWriteMask&8)!=0); glDisable(GL_POLYGON_OFFSET_FILL); return textures;
    }
    void drawBase(const Fixture& input,bool indexed=true) {
        struct Vertex { FullbrightVertex source; std::int32_t texture=0; }; std::array<Vertex,6> vertices{};
        for(unsigned i=0;i<6;++i) { vertices[i].source=input.vertices[input.indices[i]]; const auto selected=input.textureIndices[input.indices[i]]; vertices[i].texture=selected<0?input.textureIndex:selected; }
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto setup=[&](const char* name,unsigned count,GLenum type,bool normalized,std::size_t offset) { const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,count,type,normalized?GL_TRUE:GL_FALSE,sizeof(Vertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        setup("position",3,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(FullbrightVertex,position)); setup("texcoord0",2,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(FullbrightVertex,uv));
        setup("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(Vertex,source)+offsetof(FullbrightVertex,color)); setup("weight4",4,GL_FLOAT,false,offsetof(Vertex,source)+offsetof(FullbrightVertex,weights));
        if(indexed) { const auto location=attribute(program,"texture_index"); require(location>=0,"actual fullbright indexed texture selection is linked"); enable(location); integerPointer(location,1,GL_INT,sizeof(Vertex),reinterpret_cast<const void*>(offsetof(Vertex,texture))); enabled.push_back(location); }
        glDrawArrays(GL_TRIANGLES,0,6); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer);
    }
    Image observe(const std::vector<Fixture>& inputs,Pixel background={{.25f,.5f,.75f,.625f}},const std::array<float,side*side>& depth=post::depthPlane(),bool indexed=true,std::size_t paletteCount=(std::numeric_limits<std::size_t>::max)()) {
        reset(background,depth); for(const auto& input:inputs) { auto textures=bindBase(input,indexed,paletteCount); drawBase(input,indexed); glDeleteTextures(2,textures.data()); }
        const auto result=readImage(); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); return result;
    }
    Fixture observed(Fixture input,bool indexed=true) {
        auto textures=bindBase(input,indexed); FullbrightDrawState state; GrassDrawMatrices matrices; std::array<float,16> animation{}; std::vector<std::uint32_t> names,samplers; std::string diagnostic;
        api.glActiveTexture(GL_TEXTURE0+7); require(captureFullbrightDrawState(observation,program,state,matrices,animation,indexed?2u:1u,names,samplers,diagnostic,input.rigged,input.state.alphaMask,true),"actual linked ordinary/mask fullbright draw-state observer");
        const unsigned selected=indexed?static_cast<unsigned>(input.textureIndex):0; require(names.size()==(indexed?2u:1u)&&names[selected]==textures[indexed?selected:1]&&samplers[selected]==0,"actual selected indexed or nonindexed image observed independently of decoy bindings");
        std::array<GLint,4> swizzle{}; SkyTextureSnapshot image;
        require(captureSkyTexture2D(observation,names[selected],samplers[selected],false,SkyTextureRole::Environment,98170,image,&diagnostic,&swizzle)==SkyTextureCheck::Ready,"actual bound fullbright image/filter/mip/swizzle captured without fallback image");
        input.image=std::move(image); for(unsigned c=0;c<4;++c) state.textureSwizzle[c]=swizzle[c];
        if(input.rigged) { matrices.skin.joints.resize(input.pose.skin.joints.size()); for(unsigned i=0;i<matrices.skin.joints.size();++i) { const auto name="matrixPalette["+std::to_string(i)+"]"; const auto location=api.glGetUniformLocation(program,name.c_str()); std::array<float,12> joint{};
                require(location>=0,"actual fullbright linked effective weighted palette entry"); uniform(program,location,joint.data()); matrices.skin.joints[i]=skinJointFromOpenGL(joint); } }
        input.state=state; input.pose=matrices; input.animation=animation; glDeleteTextures(2,textures.data()); ++capturedDraws; return input;
    }
    ~Stock() { api.glUseProgram(0); for(auto current:basePrograms) api.glDeleteProgram(current); }
};
static Image render(ID3D12Device* device,ID3D12CommandQueue* queue,std::vector<Fixture> inputs,Pixel background={{.25f,.5f,.75f,.625f}},const std::array<float,side*side>& depth=post::depthPlane()) {
    auto packet=snapshot(inputs); auto camera=view(inputs); FullbrightSceneRecorder owner; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(owner.create(device,packet,camera))&&owner.ready()&&owner.drawCount()==inputs.size(),"independent native ordinary fullbright owner needs no probes/shiny/environment/scene lighting"); post::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    packet.clear(); camera={}; inputs.clear(); frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"ordinary fullbright actual canonical caller list");
    const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),background,false); post::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages()); auto upload=post::seedDepth(device,commands.list(),target.depth.Get(),depth);
    const auto before=accepted::info->GetNumStoredMessages(); require(owner.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,0,0)==E_INVALIDARG&&!owner.recorded()&&accepted::info->GetNumStoredMessages()==before,"empty ordinary fullbright range refuses before uploads or commands");
    require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&owner.recorded(),"native fullbright retains captured image/UV/color/palette after all authoring inputs expire");
    require(FAILED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"immutable fullbright generation refuses duplicate blending/depth replay"); ++images;
    return alpha_ssr_test::retiredReadback(device,queue,target,commands);
}
static void compare(const Image& actual,const Image& expected,const char* label) { post::compare(actual,expected,label); ++pairs; }
static void cases(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const Pixel background{{.25f,.5f,.75f,.625f}};
    for(bool mask:{false,true}) for(bool weighted:{false,true}) for(unsigned phase:{0u,1u}) {
        const auto input=stock.observed(Fixture(weighted,mask,phase)); const auto indexed=stock.observe({input}),nonindexed=stock.observe({input},background,post::depthPlane(),false);
        for(unsigned at=0;at<side*side;++at) for(unsigned c=0;c<4;++c) require(std::fabs(indexed.pixels[at][c]-nonindexed.pixels[at][c])<.000003f,"complete actual indexed selectedtex1+decoy0 agrees with original nonindexed fullbrightV/F");
        const auto actual=render(device,queue,{input}); compare(actual,indexed,mask?"actual mask source raw alpha cutoff/animated UV/static or weighted fullbright":"unshiny ordinary fullbright writes visible primitive RGB and source depth above background");
        for(unsigned at=0;at<side*side;++at) { const bool covered=actual.depth[at]<.9f; if(mask) maskPixels+=covered; else { opaquePixels+=covered; require(covered,"ordinary fullbright never discards zero/low texture alpha or depends on a shiny byte"); }
            require(actual.pixels[at][3]==background[3],"source RGB write mask preserves existing glow alpha exactly"); }
    }
    require(opaquePixels==4*side*side&&maskPixels>0&&maskPixels<4*side*side,"ordinary and mask source policies have independently positive and discriminating coverage");
    for(bool weighted:{false,true}) { Fixture raw(weighted); raw.state.colorWriteMask=15;
        raw.image=frozen_pbr::texture(98200,{{3,2,1.5f,1.25f},{-.2f,.7f,.4f,-.5f},{.8f,.3f,.9f,.4f},{.4f,.5f,.6f,.9f}},2,2); raw=stock.observed(raw);
        const auto reference=stock.observe({raw}),actual=render(device,queue,{raw}); compare(actual,reference,"tinted raw RGB converted to linear, raw-alpha times vertex alpha, lower clamp and uncapped HDR");
        bool hdr=false,zero=false; for(const auto& pixel:reference.pixels) { hdr|=pixel[0]>1; zero|=pixel[0]==0&&pixel[3]==0; } require(hdr&&zero,"source fullbright exercises finite HDR and lower clamp independently in RGB and alpha");
        Fixture swizzle(weighted,true,1); swizzle.image.filter=SkyTextureFilter::Linear; swizzle.image.u=SkyTextureWrap::Mirror; swizzle.image.v=SkyTextureWrap::Clamp;
        swizzle.state.textureSwizzle={{6405,6403,6404,6403}}; swizzle=stock.observed(swizzle);
        compare(render(device,queue,{swizzle}),stock.observe({swizzle}),"actual captured effective filter/wrap/RGB+alpha swizzle participates in strict raw alpha mask");
    }
    for(bool weighted:{false,true}) { Fixture boundary(weighted,true); boundary.state.colorWriteMask=15; for(auto& vertex:boundary.vertices) vertex.color[3]=0;
        boundary.image=frozen_pbr::texture(98210,{{.8f,.3f,.6f,std::nextafter(.5f,0.f)},{.8f,.3f,.6f,.5f},{.8f,.3f,.6f,1},{.8f,.3f,.6f,.1f}},2,2);
        boundary=stock.observed(boundary); const auto reference=stock.observe({boundary}),actual=render(device,queue,{boundary}); compare(actual,reference,"raw alpha just below cutoff discards, equality retains despite vertex alpha zero");
        unsigned retained=0,rejected=0; for(unsigned at=0;at<side*side;++at) { if(reference.depth[at]<.9f) { ++retained; require(reference.pixels[at][3]==0,"retained fullbright mask texel has actual raw*zero vertex alpha output"); } else ++rejected; }
        require(retained==side*side/2&&rejected==side*side/2,"exact no-epsilon mask boundary covers equal/above and discards below independent of vertex opacity");
        auto wrong=boundary; wrong.state.minimumAlpha-=1.f/512; require(post::different(reference,stock.observe({wrong}))>0,"wrong inherited alpha epsilon admits actual below-cutoff pixels beyond original forward bound");
        Fixture blended(weighted,false,1); blended.state.blendEnabled=true; blended.state.colorWriteMask=7; blended=stock.observed(blended);
        compare(render(device,queue,{blended}),stock.observe({blended}),"captured ordinary blend factors use raw texture alpha times vertex opacity while RGB-only mask retains glow alpha");
    }
}
static void palettes(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture complete(true,false,1); complete.pose.skin.joints.assign(110,frozen::legacyJointIdentity());
    complete.pose.skin.joints[0]={{.75f,0,0,-.2f,0,1.2f,0,.3f,0,0,.8f,-.1f}}; complete.pose.skin.joints[109]={{1.25f,0,0,.2f,0,.8f,0,-.3f,0,0,1.2f,.1f}};
    for(auto& vertex:complete.vertices) vertex.weights={{200.5f,-.5f,0,0}}; complete=stock.observed(complete);
    compare(render(device,queue,{complete}),stock.observe({complete}),"actual linked110 weighted fullbright palette including active clamped109/0");
    auto effective=complete; effective.pose.skin.joints[0]={{.85f,0,0,-.12f,0,1.1f,0,.18f,0,0,.9f,-.04f}};
    stock.palette(stock.api.glGetUniformLocation(stock.program,"matrixPalette"),2,GL_FALSE,effective.pose.skin.joints[0].data());
    for(unsigned i=0;i<110;++i) { const auto name="matrixPalette["+std::to_string(i)+"]"; const auto location=stock.api.glGetUniformLocation(stock.program,name.c_str()); std::array<float,12> joint{};
        require(location>=0,"actual source effective fullbright palette entry remains linked"); stock.uniform(stock.program,location,joint.data()); effective.pose.skin.joints[i]=skinJointFromOpenGL(joint); }
    require(effective.pose.skin.joints[109]==complete.pose.skin.joints[109]&&effective.pose.skin.joints[0]!=complete.pose.skin.joints[0],"short actual GL upload retains active old tail109 independent of CPU avatar cache");
    effective.pose.modelViewProjection[0]=1/1.05f; effective.pose.modelViewProjection[3]=-.04f/1.05f; effective.pose.modelViewProjection[5]=1/.95f; effective.pose.modelViewProjection[7]=.06f/.95f;
    compare(render(device,queue,{effective}),stock.observe({effective},{{.25f,.5f,.75f,.625f}},post::depthPlane(),true,0),"captured effective short-upload weighted fullbright uniform tail survives native ownership");
}
static void admission(ID3D12Device* device,ID3D12Device* foreign,ID3D12CommandQueue* queue) {
    Fixture input(true); auto packet=snapshot({input}); auto camera=view({input}); FullbrightSceneRecorder owner; auto bad=camera; bad.matrices[0].skin.joints.clear();
    const auto before=accepted::info->GetNumStoredMessages(); require(owner.create(device,packet,bad)==E_INVALIDARG&&!owner.ready()&&accepted::info->GetNumStoredMessages()==before,"ordinary weighted palette mismatch refuses before attempt/allocation");
    bad=camera; bad.matrices[0].skin.joints.resize(1); require(owner.create(device,packet,bad)==E_INVALIDARG&&!owner.ready(),"ordinary fullbright active weighted references must exist");
    const auto begin=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(owner.create(device,packet,camera))&&owner.riggedCount()==1&&owner.maskCount()==0&&owner.fullbrightCount()==1,"corrected ordinary generation publishes exact owned metadata"); post::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands,other; Com<ID3D12CommandQueue> foreignQueue; D3D12_COMMAND_QUEUE_DESC descriptor{};
    require(SUCCEEDED(foreign->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&foreignQueue)))&&SUCCEEDED(other.create(foreign,foreignQueue.Get()))&&SUCCEEDED(other.begin())&&SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"ordinary fullbright canonical and actual foreign direct lists");
    const auto preflight=accepted::info->GetNumStoredMessages(); require(owner.record(other.list(),target.color.Get(),target.depth.Get(),side,side)==E_INVALIDARG&&!owner.recorded()&&accepted::info->GetNumStoredMessages()==preflight,"foreign source/caller device refuses before commands");
    require(owner.record(commands.list(),owner.materialResourceAt(0),target.depth.Get(),side,side)==E_INVALIDARG&&!owner.recorded(),"owned fullbright sampled input cannot alias output target");
    require(owner.recordRange(commands.list(),target.color.Get(),target.depth.Get(),side,side,1,1)==E_INVALIDARG&&!owner.recorded()&&owner.record(commands.list(),target.color.Get(),target.depth.Get(),side+1,side)==E_INVALIDARG&&!owner.recorded(),"range/extent rejection preserves valid corrected generation");
    packet.clear(); camera={}; input=Fixture{}; const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{.25f,.5f,.75f,.625f}},false); post::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"corrected fullbright records after authoring UV/image/palette destruction");
    const auto result=alpha_ssr_test::retiredReadback(device,queue,target,commands); for(unsigned at=0;at<side*side;++at) require(result.depth[at]<.9f&&std::isfinite(result.pixels[at][0])&&result.pixels[at][3]==.625f,"fullbright primitive/texture/palette survive authoritative held fence with external GPU targets retained");
    std::vector<Fixture> variants(65); for(unsigned i=0;i<variants.size();++i) { variants[i].state.colorWriteMask=static_cast<std::uint8_t>(i%16); variants[i].state.depthFunction=0x0200+i/16; }
    auto many=snapshot(variants); auto manyView=view(variants); FullbrightSceneRecorder limited; const auto start=accepted::info->GetNumStoredMessages();
    require(limited.create(device,many,manyView)==E_INVALIDARG&&!limited.ready()&&accepted::info->GetNumStoredMessages()==start,"original64 PSO budget rejects65 actual state variants atomically before allocation");
    Fixture valid; auto good=snapshot({valid}); const auto goodView=view({valid}); const auto retry=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(limited.create(device,good,goodView)),"bounded fullbright state-budget failure permits corrected creation"); post::samplerSpans.emplace_back(retry,accepted::info->GetNumStoredMessages());
}
static void indexedSplit(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    for(bool weighted:{false,true}) { Fixture input(weighted,false,1); input.indices={{0,2,1,3,1,2}}; input.textureIndices={{0,1,0,1}};
        const auto reference=stock.observe({input}); auto textures=stock.bindBase(input); std::array<SkyTextureSnapshot,2> imagesOwned; std::array<std::array<GLint,4>,2> swizzles{};
        for(unsigned role=0;role<2;++role) { std::string diagnostic; require(captureSkyTexture2D(stock.observation,textures[role],0,false,SkyTextureRole::Environment,98300+role,imagesOwned[role],&diagnostic,&swizzles[role])==SkyTextureCheck::Ready,"each selected original indexed fullbright image is independently captured"); }
        glDeleteTextures(2,textures.data()); std::vector<FullbrightTextureBatch> batches; const std::vector<FullbrightVertex> vertices(input.vertices.begin(),input.vertices.end());
        const std::vector<std::uint32_t> indices(input.indices.begin(),input.indices.end()),lanes{0,1,0,1}; require(splitFullbrightTextureBatch(vertices,indices,lanes,2,batches)==GrassCheck::Ready&&batches.size()==2&&batches[0].textureIndex==1&&batches[1].textureIndex==0,
            "actual differing source corner lanes split by GL last vertex while preserving original triangle runs");
        std::vector<FullbrightDrawSource> sources; for(unsigned run=0;run<batches.size();++run) { const auto& batch=batches[run]; auto source=input.draw(98310+run);
            source.vertices=batch.vertices.data(); source.vertexCount=batch.vertices.size(); source.indices=batch.indices.data(); source.indexCount=batch.indices.size(); source.texture=&imagesOwned[batch.textureIndex];
            for(unsigned c=0;c<4;++c) source.state.textureSwizzle[c]=static_cast<std::uint32_t>(swizzles[batch.textureIndex][c]); sources.push_back(source); }
        FullbrightSnapshot packet; require(packet.capture({801,1,98320,1},sources.data(),sources.size())==GrassCheck::Ready,"actual split source owns compacted per-image triangles with all original position/UV/color/weight corners");
        auto camera=frozen::legacyView(2); camera.matrices[0]=camera.matrices[1]=input.pose; FullbrightSceneRecorder owner; const auto begin=accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(owner.create(device,packet,camera))&&owner.drawCount()==2&&owner.riggedCount()==(weighted?2u:0u),"native two-run indexed fullbright image/skin offsets preserve original source order"); post::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
        packet.clear(); camera={}; batches.clear(); sources.clear(); imagesOwned={}; input=Fixture{}; frozen_pbr::Target target; target.create(device); CloudCommandContext commands;
        require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native split indexed fullbright canonical caller"); const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{.25f,.5f,.75f,.625f}},false); post::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
        require(SUCCEEDED(owner.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"split indexed material generation survives all caller batch/image arrays expiring");
        compare(alpha_ssr_test::retiredReadback(device,queue,target,commands),reference,"one actual indexed source draw with different flat corner lanes equals ordered compacted native texture runs");
    }
}
static Image sourceSequence(Stock& stock,const std::vector<Fixture>& base,const std::vector<post::Fixture>& bump,const std::vector<Fixture>& mask,bool wrongMaskFirst=false,bool omitBase=false) {
    stock.reset({{.25f,.5f,.75f,.625f}},post::depthPlane());
    const auto drawFullbright=[&](const auto& inputs) { for(const auto& input:inputs) { auto textures=stock.bindBase(input); stock.drawBase(input); glDeleteTextures(2,textures.data()); } };
    if(!omitBase) drawFullbright(base); if(wrongMaskFirst) drawFullbright(mask);
    for(const auto& input:bump) { auto textures=stock.bind(input); stock.draw(input); glDeleteTextures(2,textures.data()); }
    if(!wrongMaskFirst) drawFullbright(mask); const auto result=stock.readImage(); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_POLYGON_OFFSET_FILL); return result;
}
static void sequence(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    Fixture staticBase,weightedBase(true,false,1),masked(false,true); weightedBase.state.colorWriteMask=2; weightedBase.state.depthWrite=false;
    staticBase.image=frozen_pbr::texture(98400,{{.8f,.3f,.6f,.2f}}); weightedBase.image=frozen_pbr::texture(98401,{{.4f,.8f,.2f,.3f}});
    masked.image=frozen_pbr::texture(98402,{{.2f,.7f,.8f,.2f},{.7f,.2f,.3f,.8f},{.3f,.6f,.1f,.2f},{.8f,.4f,.5f,.8f}},2,2); masked.state.depthWrite=false;
    staticBase=stock.observed(staticBase); weightedBase=stock.observed(weightedBase); masked=stock.observed(masked);
    post::Fixture staticBump(false,0,stock.measured),weightedBump(true,1,stock.measured);
    staticBump.textures[0]=frozen_pbr::texture(98403,{{0,0,0,.8f}}); staticBump.textures[1]=frozen_pbr::texture(98404,{{0,0,0,.4f}});
    weightedBump.textures[0]=frozen_pbr::texture(98405,{{0,0,0,.7f}}); weightedBump.textures[1]=frozen_pbr::texture(98406,{{0,0,0,.4f}});
    staticBump=static_cast<post::Stock&>(stock).observed(staticBump); weightedBump=static_cast<post::Stock&>(stock).observed(weightedBump);
    std::vector<Fixture> bases{staticBase,weightedBase},masks{masked}; std::vector<post::Fixture> bumps{staticBump,weightedBump};
    const auto expected=sourceSequence(stock,bases,bumps,masks),wrong=sourceSequence(stock,bases,bumps,masks,true),absent=sourceSequence(stock,bases,bumps,masks,false,true);
    require(post::different(expected,wrong)>0,"actual one-FBO source mask after BUMP differs from incorrectly applying emboss after mask");
    require(post::different(expected,absent)>0,"missing ordinary unshiny fullbright base changes actual primitive RGB beyond original bound before emboss");
    auto basePacket=snapshot(bases),maskPacket=snapshot(masks); auto baseView=view(bases),maskView=view(masks); auto bumpPacket=post::snapshot(bumps); auto bumpView=post::view(bumps);
    FullbrightSceneRecorder baseOwner,maskOwner; PostBumpSceneRecorder bumpOwner; PostDeferredBumpSequence ordered; const auto begin=accepted::info->GetNumStoredMessages();
    require(SUCCEEDED(baseOwner.create(device,basePacket,baseView))&&SUCCEEDED(maskOwner.create(device,maskPacket,maskView))&&SUCCEEDED(bumpOwner.create(device,bumpPacket,bumpView))&&SUCCEEDED(ordered.create(nullptr,&bumpOwner,&baseOwner,&maskOwner))&&ordered.drawCount()==5&&ordered.fullbrightCount()==3,
        "native source order owns ordinary base, static/weighted emboss and trailing fullbright mask without shininess or reflection policy"); post::samplerSpans.emplace_back(begin,accepted::info->GetNumStoredMessages());
    PostDeferredBumpSequence invalid; require(invalid.create(nullptr,nullptr,&maskOwner,&baseOwner)==E_INVALIDARG&&!invalid.ready()&&invalid.create(nullptr,nullptr,&baseOwner,&baseOwner)==E_INVALIDARG&&!invalid.ready(),"sequence rejects ordinary/mask policy swaps and repeated owner aliases before commands");
    frozen_pbr::Target target; target.create(device); CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native complete fullbright+BUMP+mask canonical list");
    const auto before=accepted::info->GetNumStoredMessages(); require(ordered.record(commands.list(),maskOwner.materialResourceAt(0),target.depth.Get(),side,side)==E_INVALIDARG&&!ordered.recorded()&&!baseOwner.recorded()&&!maskOwner.recorded()&&!bumpOwner.recorded()&&accepted::info->GetNumStoredMessages()==before,
        "whole forward source sequence preflights trailing mask input aliases before any earlier fullbright/BUMP writes");
    const auto clear=accepted::info->GetNumStoredMessages(); target.clear(commands.list(),{{.25f,.5f,.75f,.625f}},false); post::clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages());
    basePacket.clear(); maskPacket.clear(); bumpPacket.clear(); baseView={}; maskView={}; bumpView={}; bases.clear(); masks.clear(); bumps.clear(); staticBase=Fixture{}; weightedBase=Fixture{}; masked=Fixture{}; staticBump=post::Fixture{}; weightedBump=post::Fixture{};
    require(SUCCEEDED(ordered.record(commands.list(),target.color.Get(),target.depth.Get(),side,side))&&baseOwner.recorded()&&bumpOwner.recorded()&&maskOwner.recorded(),"actual ordered base and mask execute around emboss through one immutable forward composite");
    const auto actual=alpha_ssr_test::retiredReadback(device,queue,target,commands); compare(actual,expected,"actual single-FBO GL ordinaryFullbright -> static/weighted BUMP -> fullbrightMask equals native complete forward source sequence");
    for(unsigned at=0;at<side*side;++at) { sequencePixels+=actual.depth[at]<.9f; require(std::fabs(actual.depth[at]-.4f)<.000001f&&actual.pixels[at][3]==.625f,"ordinary fullbright source depth exists before emboss and RGB-only later stages preserve glow alpha"); }
    require(sequencePixels==side*side,"reported invisible unshiny primitive is present across native HDR/depth before destination emboss");
}
}
int main(int argc,char** argv) {
    fullbright_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"ordinary fullbright suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"ordinary fullbright actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"ordinary fullbright DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 description{};
        require(SUCCEEDED(adapter->GetDesc1(&description)),"ordinary fullbright hardware metadata"); if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"ordinary fullbright requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered ordinary fullbright diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"ordinary fullbright actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"ordinary fullbright independent foreign device");
    spatial_alpha_test::gl_oracle::Context context; fullbright_test::Stock stock; fullbright_test::cases(stock,device.Get(),queue.Get()); fullbright_test::palettes(stock,device.Get(),queue.Get());
    fullbright_test::indexedSplit(stock,device.Get(),queue.Get()); fullbright_test::admission(device.Get(),foreign.Get(),queue.Get()); fullbright_test::sequence(stock,device.Get(),queue.Get()); post_bump_test::validateDebug();
    std::cout<<"[PASS] Native ordinary Fullbright CPU="<<fullbright_test::cpuChecks<<" actualFullbrightVFPairs="<<fullbright_test::pairs<<" nativeImages="<<fullbright_test::images<<" actualCapturedDraws="<<fullbright_test::capturedDraws
        <<" opaquePixels="<<fullbright_test::opaquePixels<<" maskPixels="<<fullbright_test::maskPixels<<" baseBeforeEmbossPixels="<<fullbright_test::sequencePixels<<" originalForwardBound=.002 originalD32Bound=.000001 GLSceneImageUploadsToNative=0 ProbeOrShinyPolicyRequired=0"<<std::endl; return 0;
}
