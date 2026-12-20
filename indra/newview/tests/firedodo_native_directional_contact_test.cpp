// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Actual main opaque SSCS: independent stock GL geometry/sunLight/shadowUtil
// versus native separate opaque producers -> nearest-depth merge -> visibility.
// No observed GL depth/normal/shadow/color pixel is a native production input.
#pragma push_macro("main")
#undef main
#define main directionalContactUnusedAvatarMain
#include "firedodo_native_avatar_test.cpp"
#undef main
#pragma pop_macro("main")
#include "../firedodo_native_directional_contact.h"
#include "../firedodo_native_opaque_geometry_frame.h"
#include <iomanip>

namespace directional_contact_test
{
using namespace firedodo_native;
namespace body=avatar_test;
namespace accepted=body::accepted;
namespace gl=body::gl;
using Matrix=std::array<float,16>;
using Pixel=std::array<float,4>;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
constexpr unsigned width=48,height=32,pixels=width*height,mapSide=16;
constexpr Id frameNumber=801;
constexpr auto readState=opaque_geometry_detail::shaderRead;
static unsigned cpuChecks=0,images=0,strictArithmeticImages=0,contactPixels=0,isolatedPixels=0,headRemovedPixels=0;
static unsigned projectionPixels=0,inversePixels=0,ignPixels=0,orientationPixels=0,tangentPixels=0,distancePixels=0,farPixels=0;
static unsigned admissionChecks=0,heldPairs=0;
static std::vector<std::pair<UINT64,UINT64>> samplerSpans,clearSpans;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static Matrix identity() { return {{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}; }
static DirectionalContactShadowParameters parameters(float distance=1.f,float center=0.f)
{
    constexpr float nearClip=.1f,farClip=128.f;
    const float a=-(farClip+nearClip)/(farClip-nearClip),b=-2*farClip*nearClip/(farClip-nearClip),f=4*distance;
    DirectionalContactShadowParameters p; p.frame=frameNumber; p.extent={width,height}; p.enabled=true;
    p.projection={{f,0,4*center,0,0,f,0,0,0,0,a,b,0,0,-1,0}};
    p.inverseProjection={{1/f,0,0,center/distance,0,1/f,0,0,0,0,0,-1,0,0,1/b,a/b}};
    p.screenResolution={{float(width),float(height)}}; p.depthWrapU=p.depthWrapV=SkyTextureWrap::Clamp;
    return p;
}
static Matrix nativeProjection(const Matrix& p)
{ auto result=p; for(unsigned c=0;c<4;++c) result[8+c]=(p[8+c]+p[12+c])*.5f; return result; }
static Matrix nativeInverse(const Matrix& glInverse)
{
    Matrix column=glInverse,result{};
    for(unsigned r=0;r<4;++r) { column[r*4+2]=2*glInverse[r*4+2]; column[r*4+3]=glInverse[r*4+3]-glInverse[r*4+2]; }
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[r*4+c]=column[c*4+r];
    return result;
}
static DirectionalShadowParameters shadowParameters(const DirectionalContactShadowParameters& contact)
{
    DirectionalShadowParameters p; p.identity={frameNumber,1,74101,1};
    p.inverseProjection=nativeInverse(contact.inverseProjection); p.clip={{16,32,64,128}};
    p.sunDirection=p.moonDirection={{0,.70710677f,.70710677f}};
    for(unsigned c=0;c<4;++c) {
        p.cascadeExtent[c]={mapSide,mapSide};
        // Empty native/GL maps are fully lit, isolating SSCS from ordinary PCF.
        p.eyeToShadow[c]={{.01f,0,0,.5f,0,.01f,0,.5f,0,0,.0001f,.05f,0,0,0,1}};
    }
    return p;
}
static DirectionalShadowSnapshot emptyBank(const DirectionalShadowParameters& p)
{
    std::array<DirectionalShadowCascadeSource,4> cascades{};
    for(auto& c:cascades) c.complete=true;
    DirectionalShadowSnapshot result;
    require(result.capture(p,cascades)==GrassCheck::Ready,"fully owned complete empty PCF bank is independently lit"); return result;
}
struct Fixture
{
    DirectionalContactShadowParameters contact;
    DirectionalShadowParameters shadow;
    std::vector<body::Fixture> owners;
};
static body::Fixture rectangle(const Matrix& p,float left,float right,float bottom,float top,float z,
    const std::array<float,3>& normal,Id texture)
{
    body::Fixture result(true,false); result.state.minimumAlpha=0; result.state.cullEnabled=false;
    result.pose.modelViewProjection=nativeProjection(p); result.pose.cloth=false;
    const std::array<std::array<float,3>,4> positions{{{{left,bottom,z}},{{left,top,z}},{{right,bottom,z}},{{right,top,z}}}};
    for(unsigned j=0;j<15;++j) {
        result.pose.palette[j]={{1,0,0,0}}; result.pose.palette[j+15]={{0,1,0,0}}; result.pose.palette[j+30]={{0,0,1,0}};
    }
    for(unsigned at=0;at<4;++at) { result.vertices[at].position=positions[at]; result.vertices[at].normal=normal; result.vertices[at].weight=0; }
    result.image=frozen_pbr::texture(texture,{{.53f,.31f,.67f,1}}); return result;
}
static Fixture fixture(float distance=.5f,bool tangent=false,bool finiteCamera=false)
{
    Fixture result; const float center=tangent?-.35f:0.f;
    result.contact=parameters(distance,center); result.shadow=shadowParameters(result.contact);
    if(!finiteCamera) {
        // Independent API rasterizers legitimately round finite-frustum GL
        // viewport Z versus preconverted D3D clip Z differently by one D32
        // ULP. Isolate strict SSCS arithmetic with an authored infinite-far
        // camera and binary-exact .5/.25m planes: depths .75/.5 exactly in
        // BOTH APIs. The ordinary finite camera remains an observer below.
        result.contact.projection[10]=-1; result.contact.projection[11]=-.25f;
        result.contact.inverseProjection[14]=-4; result.contact.inverseProjection[15]=4;
        result.shadow.inverseProjection=nativeInverse(result.contact.inverseProjection);
    }
    const std::array<float,3> normal=tangent?std::array<float,3>{{-.9899495f,0,.14142136f}}:result.shadow.sunDirection;
    if(tangent) result.shadow.sunDirection=result.shadow.moonDirection={{0,0,1}};
    const float torsoCenter=center,headDistance=distance-(finiteCamera?.2f:.25f),headCenter=center*headDistance/distance;
    result.owners.push_back(rectangle(result.contact.projection,torsoCenter-.4f,torsoCenter+.4f,-.4f,.4f,-distance,normal,74110));
    // A nearer offset head occupies its own opaque producer, rather than
    // merely changing material color in the torso producer's depth image.
    result.owners.push_back(rectangle(result.contact.projection,
        tangent?headCenter-.35f:headCenter-.22f,tangent?headCenter:headCenter+.22f,
        tangent?-.35f:.001f,.35f,-headDistance,normal,74111));
    return result;
}
static void cpu()
{
    const auto original=parameters(); check(original.validFor(frameNumber,{width,height}),"finite main raw GL P/inverse and nonsquare viewport admit exact frame");
    auto off=original; off.enabled=false; check(off.validFor(frameNumber,{width,height}),"contact off retains actual valid camera metadata rather than zero residue policy");
    for(unsigned mode=0;mode<14;++mode) {
        auto bad=original;
        if(mode==0) ++bad.frame;
        else if(mode==1) ++bad.extent.width;
        else if(mode==2) bad.projection[0]=0;
        else if(mode==3) bad.projection[14]=0;
        else if(mode==4) bad.projection[15]=1;
        else if(mode==5) bad.projection[11]=0;
        else if(mode==6) bad.projection[10]=-.5f;
        else if(mode==7) bad.inverseProjection[0]*=2;
        else if(mode==8) bad.screenResolution[0]=0;
        else if(mode==9) bad.screenResolution[1]=std::numeric_limits<float>::quiet_NaN();
        else if(mode==10) bad.depthWrapU=static_cast<SkyTextureWrap>(99);
        else if(mode==11) bad.depthWrapV=static_cast<SkyTextureWrap>(99);
        else if(mode==12) bad.projection[3]=std::numeric_limits<float>::infinity();
        else bad.inverseProjection[3]=std::numeric_limits<float>::quiet_NaN();
        check(!bad.validFor(frameNumber,{width,height})&&original.validFor(frameNumber,{width,height}),"malformed, mismatched or foreign main contact packet rejects atomically");
    }
    std::cout<<"[PASS] Main directional contact CPU="<<cpuChecks<<" nativeDevices=0 GLContexts=0"<<std::endl;
}
struct Image { std::vector<float> depth=std::vector<float>(pixels,1); std::vector<Pixel> normal=std::vector<Pixel>(pixels); };
struct GlTargets
{
    body::Stock& stock; GLuint fbo=0,depth=0; std::array<GLuint,4> colors{};
    explicit GlTargets(body::Stock& source):stock(source)
    {
        auto& api=stock.api; api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(4,colors.data());
        for(unsigned c=0;c<4;++c) {
            glBindTexture(GL_TEXTURE_2D,colors[c]); const GLint format=c<2?GL_RGBA8:(c==2?GL_RGBA16:GL_RGBA16F);
            glTexImage2D(GL_TEXTURE_2D,0,format,width,height,0,GL_RGBA,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+c,GL_TEXTURE_2D,colors[c],0);
        }
        glGenTextures(1,&depth); glBindTexture(GL_TEXTURE_2D,depth); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,width,height,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent stock GL owns actual nonsquare RGBA8/spec8/normal16/emissive16/D32 framebuffer");
    }
    void generate(const std::vector<body::Fixture>& draws)
    {
        stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); stock.api.glBindVertexArray(stock.vao); glViewport(0,0,width,height);
        const GLenum route[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3}; gl::entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers")(4,route);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glDepthMask(GL_TRUE); glClearColor(0,0,0,0); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        glDisable(GL_DITHER); for(const auto& draw:draws) stock.draw(draw);
        require(glGetError()==GL_NO_ERROR,"actual independent stock opaque shaders rasterize combined source without imported native/GL pixels");
    }
    Image read()
    {
        Image result; stock.api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); std::vector<float> bottom(pixels); std::vector<Pixel> normals(pixels);
        glReadPixels(0,0,width,height,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data()); glReadBuffer(GL_COLOR_ATTACHMENT2); glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,normals.data());
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) { const auto at=y*width+x,b=(height-1-y)*width+x; result.depth[at]=bottom[b]; result.normal[at]=normals[b]; }
        return result;
    }
    ~GlTargets() { stock.api.glDeleteFramebuffers(1,&fbo); glDeleteTextures(4,colors.data()); glDeleteTextures(1,&depth); }
};
enum class Control { None,IGN,Tangent,Distance,FarSplit,Orientation };
struct SunOracle
{
    body::Stock& stock; GLuint program=0,fbo=0,color=0,vao=0,vbo=0; std::array<GLuint,4> maps{};
    explicit SunOracle(body::Stock& source,Control control=Control::None):stock(source)
    {
        auto& api=stock.api; program=api.glCreateProgram(); const auto macros=stock.prefixSimple()+"#define SUN_SHADOW 1\n";
        stock.attach(program,GL_VERTEX_SHADER,macros+alpha_ssr_test::sourceFile("class2/deferred/sunLightV.glsl"));
        stock.attach(program,GL_FRAGMENT_SHADER,macros+alpha_ssr_test::sourceFile("class2/deferred/sunLightF.glsl"));
        for(const char* file:{"class1/deferred/globalF.glsl","class1/deferred/deferredUtil.glsl","class1/environment/srgbF.glsl"})
            stock.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+alpha_ssr_test::sourceFile(file));
        auto shadow=alpha_ssr_test::sourceFile("class1/deferred/shadowUtil.glsl");
        const auto replace=[&](const std::string& old,const std::string& changed) { const auto at=shadow.find(old); require(at!=std::string::npos,"explicit negative control locates exact stock statement"); shadow.replace(at,old.size(),changed); };
        if(control==Control::IGN) replace("gl_FragCoord.xy, vec2(0.06711056, 0.00583715)","vec2(gl_FragCoord.x, screen_res.y-gl_FragCoord.y), vec2(0.06711056, 0.00583715)");
        if(control==Control::Tangent) replace("dot(scene_geom.xyz - pos, norm) > 0.006","true");
        if(control==Control::Distance) { replace("-pos.z < 32.0","true"); replace("float fade = clamp((32.0 - (-pos.z)) * 0.12, 0.0, 1.0);","float fade = 1.0;"); }
        if(control==Control::FarSplit) replace("if (spos.z > -shadow_clip.w)","if (true)");
        if(control==Control::Orientation) replace("getDepth(uv)","getDepth(vec2(uv.x,1.0-uv.y))");
        stock.attach(program,GL_FRAGMENT_SHADER,macros+"#define FRAGMENT_SHADER 1\n"+shadow); stock.outputLocation(program,0,"frag_color"); stock.link(program,"complete stock main sunLightV/F/globalF/deferredUtil/shadowUtil SSCS oracle");
        api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glGenTextures(1,&color); glBindTexture(GL_TEXTURE_2D,color);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,width,height,0,GL_RGBA,GL_FLOAT,nullptr); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0); glDrawBuffer(GL_COLOR_ATTACHMENT0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"independent full stock sun R32 arithmetic observer target");
        api.glGenVertexArrays(1,&vao); api.glGenBuffers(1,&vbo); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const float triangle[9]={-1,-1,0,3,-1,0,-1,3,0}; api.glBufferData(GL_ARRAY_BUFFER,sizeof(triangle),triangle,GL_STATIC_DRAW);
        glGenTextures(4,maps.data()); std::array<float,mapSide*mapSide> clear{}; clear.fill(1);
        for(auto map:maps) { glBindTexture(GL_TEXTURE_2D,map); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,mapSide,mapSide,0,GL_DEPTH_COMPONENT,GL_FLOAT,clear.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL); }
    }
    std::vector<float> draw(const GlTargets& source,const DirectionalShadowParameters& shadow,const DirectionalContactShadowParameters& contact)
    {
        auto& api=stock.api; stock.program=program; api.glUseProgram(program); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glDrawBuffer(GL_COLOR_ATTACHMENT0); glViewport(0,0,width,height);
        api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo); const auto position=stock.attribute(program,"position"); require(position>=0,"stock sun fullscreen position input genuinely active");
        stock.enable(static_cast<GLuint>(position)); stock.pointer(static_cast<GLuint>(position),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
        glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        stock.matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,contact.projection.data()); stock.matrix(api.glGetUniformLocation(program,"inv_proj"),1,GL_TRUE,contact.inverseProjection.data());
        stock.vec2(api.glGetUniformLocation(program,"screen_res"),1,contact.screenResolution.data()); stock.vec4(api.glGetUniformLocation(program,"shadow_clip"),1,shadow.clip.data());
        stock.vec2(api.glGetUniformLocation(program,"shadow_res"),1,std::array<float,2>{{float(mapSide),float(mapSide)}}.data());
        stock.f("shadow_bias",shadow.bias); stock.f("shadow_offset",shadow.offset); stock.f("rtx_shadow_penumbra",shadow.penumbra);
        stock.vec3(api.glGetUniformLocation(program,"sun_dir"),1,shadow.sunDirection.data()); stock.vec3(api.glGetUniformLocation(program,"moon_dir"),1,shadow.moonDirection.data());
        api.glUniform1i(api.glGetUniformLocation(program,"sun_up_factor"),shadow.sunUp?1:0); api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),0);
        api.glUniform1i(api.glGetUniformLocation(program,"rtx_contact_shadows"),contact.enabled?1:0); api.glUniform1i(api.glGetUniformLocation(program,"rtx_replace_shadows"),shadow.replaceShadows?1:0);
        const auto bind=[&](unsigned unit,GLuint texture,const char* name) { api.glActiveTexture(GL_TEXTURE0+unit); glBindTexture(GL_TEXTURE_2D,texture); api.glUniform1i(api.glGetUniformLocation(program,name),static_cast<GLint>(unit)); };
        bind(1,source.depth,"depthMap"); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,contact.depthLinear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,contact.depthLinear?GL_LINEAR:GL_NEAREST);
        const auto wrap=[](SkyTextureWrap value) { return value==SkyTextureWrap::Repeat?GL_REPEAT:(value==SkyTextureWrap::Mirror?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE); };
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(contact.depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(contact.depthWrapV));
        bind(2,source.colors[2],"normalMap");
        for(unsigned c=0;c<4;++c) { const auto name="shadowMap"+std::to_string(c),matrix="shadow_matrix["+std::to_string(c)+"]"; bind(4+c,maps[c],name.c_str()); stock.matrix(api.glGetUniformLocation(program,matrix.c_str()),1,GL_TRUE,shadow.eyeToShadow[c].data()); }
        glDrawArrays(GL_TRIANGLES,0,3); std::vector<Pixel> rgba(pixels); glReadPixels(0,0,width,height,GL_RGBA,GL_FLOAT,rgba.data()); std::vector<float> result(pixels);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) result[y*width+x]=rgba[(height-1-y)*width+x][0];
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"unchanged full main stock sun shadow execution has no GL feedback or sampler errors"); return result;
    }
    ~SunOracle() { auto& api=stock.api; api.glUseProgram(0); api.glDeleteProgram(program); api.glDeleteFramebuffers(1,&fbo); api.glDeleteVertexArrays(1,&vao); api.glDeleteBuffers(1,&vbo); glDeleteTextures(1,&color); glDeleteTextures(4,maps.data()); }
};
struct NativeGeneration
{
    std::vector<std::unique_ptr<TerrainDeferredSceneFrame>> owners;
    std::unique_ptr<OpaqueGeometryFrame> merged;
};
static NativeGeneration generate(ID3D12Device* device,ID3D12CommandQueue* queue,const Fixture& input)
{
    NativeGeneration result;
    for(const auto& draw:input.owners) {
        auto packet=body::snapshot({draw}); auto view=body::view({draw}); view.width=width; view.height=height;
        AvatarRenderer producer; const auto before=accepted::info->GetNumStoredMessages();
        require(SUCCEEDED(producer.create(device,queue,body::frozen::legacyConfig(CloudTargetLayout::ViewerHDR),packet)),"independent native torso/head opaque owner creation");
        samplerSpans.emplace_back(before,accepted::info->GetNumStoredMessages());
        const auto clear=accepted::info->GetNumStoredMessages(); require(SUCCEEDED(producer.record(packet,view)),"independent authored native avatar geometry owner records at nonsquare main extent");
        clearSpans.emplace_back(clear,accepted::info->GetNumStoredMessages()); TerrainOutputSnapshot snapshot;
        require(SUCCEEDED(producer.snapshot(snapshot))&&SUCCEEDED(producer.submit())&&SUCCEEDED(producer.wait(30000)),"native opaque owner snapshot retires before whole geometry composition");
        TerrainSceneFrameOwner owner; TerrainSceneInput sceneInput; Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame;
        require(owner.adopt(std::move(snapshot),frame,{width,height},sceneInput,Opaque),"authored native opaque owner carries exact same-frame geometry only");
        auto scene=std::make_unique<TerrainDeferredSceneFrame>(); CloudCommandContext copy;
        require(SUCCEEDED(copy.create(device,queue))&&SUCCEEDED(copy.begin())&&SUCCEEDED(scene->record(device,copy.list(),sceneInput))&&SUCCEEDED(copy.submit())&&SUCCEEDED(copy.wait(30000)),"native owner G-buffer resources survive caller and source producer destruction");
        result.owners.push_back(std::move(scene));
    }
    std::vector<const TerrainDeferredSceneFrame*> layers; for(const auto& owner:result.owners) layers.push_back(owner.get());
    result.merged=std::make_unique<OpaqueGeometryFrame>(); CloudCommandContext merge;
    require(SUCCEEDED(merge.create(device,queue))&&SUCCEEDED(merge.begin())&&SUCCEEDED(result.merged->record(device,merge.list(),layers.data(),layers.size()))&&SUCCEEDED(merge.submit())&&SUCCEEDED(merge.wait(30000)),"real OpaqueGeometryFrame selects nearest depth and matching normal across distinct native head/torso owners");
    return result;
}
static Image readMerged(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& source)
{
    CloudCommandContext commands; CloudReadback depth,normal;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"merged native geometry observer commands");
    for(auto* resource:{source.depth(),source.normal()}) opaque_geometry_detail::transition(commands.list(),resource,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(depth.create(device,source.depth(),width,height))&&SUCCEEDED(depth.record(commands.list(),source.depth()))&&SUCCEEDED(normal.create(device,source.normal(),width,height))&&SUCCEEDED(normal.record(commands.list(),source.normal())),"native merged actual D32 and matching normal readback");
    for(auto* resource:{source.depth(),source.normal()}) opaque_geometry_detail::transition(commands.list(),resource,D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"merged observer final consumer fence");
    Image result;
    for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
        const auto at=y*width+x; require(SUCCEEDED(depth.copyR32fPixel(x,y,result.depth[at]))&&SUCCEEDED(normal.copyRgbaPixel(x,y,result.normal[at])),"merged native geometry observation after retirement");
    }
    return result;
}
struct NativeResult { std::unique_ptr<DirectionalShadowVisibilityFrame> owner; std::vector<float> values; };
static NativeResult run(ID3D12Device* device,ID3D12CommandQueue* queue,NativeGeneration& generation,
    const DirectionalShadowParameters& shadow,const DirectionalContactShadowParameters& contact,bool destroyProducers=false)
{
    auto renderer=std::make_unique<DirectionalShadowRenderer>(); auto bank=emptyBank(shadow); std::string diagnostic;
    require(SUCCEEDED(renderer->create(device,bank,&diagnostic)),"native main contact owns independent lit four-map caster bank"); bank.clear();
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin())&&SUCCEEDED(renderer->record(commands.list())),"native PCF map producer records before whole opaque visibility on same list");
    NativeResult result; result.owner=std::make_unique<DirectionalShadowVisibilityFrame>();
    const auto hr=result.owner->record(device,commands.list(),*renderer,*generation.merged,&contact,&diagnostic);
    if(FAILED(hr)) std::cerr<<"main contact native receiver hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result.owner->validFor(frameNumber,{width,height}),"actual main opaque contact overload consumes same-frame nearest whole native geometry");
    CloudReadback read; opaque_geometry_detail::transition(commands.list(),result.owner->resource(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(read.create(device,result.owner->resource(),width,height))&&SUCCEEDED(read.record(commands.list(),result.owner->resource())),"actual main visibility R32 observer has no depth-import input");
    opaque_geometry_detail::transition(commands.list(),result.owner->resource(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    Com<ID3D12Fence> gate;
    if(destroyProducers) {
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)))&&SUCCEEDED(queue->Wait(gate.Get(),1)),"true independent native queue gate holds complete producer and receiver generation");
        renderer.reset(); generation.merged.reset(); generation.owners.clear();
    }
    require(SUCCEEDED(commands.submit()),"main native visibility submits authoritative consumer list");
    if(destroyProducers) { require(commands.ready()==E_PENDING,"destroyed opaque/caster wrappers remain retained while actual receiver fence is pending"); require(SUCCEEDED(gate->Signal(1)),"release held main contact consumer gate"); ++heldPairs; }
    require(SUCCEEDED(commands.wait(30000))&&SUCCEEDED(read.copyR32f(result.values))&&result.values.size()==pixels,"main native R32 visibility retires with no missing source resources");
    return result;
}
static void compare(const std::vector<float>& actual,const std::vector<float>& expected,const char* label,float bound=.006f)
{
    require(actual.size()==pixels&&expected.size()==pixels,"full nonsquare R32 shadow image comparison");
    for(unsigned at=0;at<pixels;++at) {
        if(!std::isfinite(actual[at])||!std::isfinite(expected[at])||std::fabs(actual[at]-expected[at])>bound) {
            std::cerr<<label<<" x="<<at%width<<" y="<<at/width<<" native="<<actual[at]<<" stock="<<expected[at]<<" error="<<std::fabs(actual[at]-expected[at])<<" bound="<<bound<<std::endl;
            require(false,"complete stock main directional contact visibility preserves existing general R32 bound .006; optional tighter arithmetic gate is explicit");
        }
    }
    ++images; if(bound<.006f) ++strictArithmeticImages;
}
static unsigned differences(const std::vector<float>& first,const std::vector<float>& second)
{
    require(first.size()==pixels&&second.size()==pixels,"nonvacuous complete contact control dimensions"); unsigned result=0;
    for(unsigned at=0;at<pixels;++at) result+=std::fabs(first[at]-second[at])>.006f?1u:0u; return result;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& geometry,const Fixture& input)
{
    DirectionalShadowRenderer renderer; auto bank=emptyBank(input.shadow); std::string diagnostic;
    require(SUCCEEDED(renderer.create(device,bank)),"real contact admission owns native caster resources"); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"contact admission command context"); DirectionalShadowVisibilityFrame retry;
    const auto before=accepted::info->GetNumStoredMessages();
    require(retry.record(device,commands.list(),renderer,geometry,&input.contact)==E_INVALIDARG&&!retry.valid()&&accepted::info->GetNumStoredMessages()==before,"unrecorded caster rejection is before allocation/commands and preserves same-object retry"); ++admissionChecks;
    require(SUCCEEDED(renderer.record(commands.list())),"actual native caster map prerequisite for main contact admission");
    const auto initial=accepted::info->GetNumStoredMessages();
    const auto reject=[&](const DirectionalContactShadowParameters* bad) { require(retry.record(device,commands.list(),renderer,geometry,bad)==E_INVALIDARG&&!retry.valid()&&!retry.resource()&&accepted::info->GetNumStoredMessages()==initial,"bad frame/extent/rawcamera/sampler packet rejects before receiver allocations or commands"); ++admissionChecks; };
    reject(nullptr); auto bad=input.contact; ++bad.frame; reject(&bad); bad=input.contact; ++bad.extent.height; reject(&bad);
    bad=input.contact; bad.inverseProjection[0]*=2; reject(&bad); bad=input.contact; bad.screenResolution[0]=0; reject(&bad);
    bad=input.contact; bad.depthWrapV=static_cast<SkyTextureWrap>(99); reject(&bad);
    Com<IDXGIFactory4> factory; Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual different-device identity for main contact rejection");
    require(retry.record(foreign.Get(),commands.list(),renderer,geometry,&input.contact)==E_INVALIDARG&&!retry.valid()&&accepted::info->GetNumStoredMessages()==initial,
        "foreign native device/list/opaque-generation combination rejects before receiver allocation"); ++admissionChecks;
    require(SUCCEEDED(retry.record(device,commands.list(),renderer,geometry,&input.contact,&diagnostic))&&retry.valid(),"same main visibility object accepts corrected complete native packet after all admission failures");
    require(retry.record(device,commands.list(),renderer,geometry,&input.contact)==E_UNEXPECTED,"main contact receiver records exactly once");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"real valid retry completes native contact consumer fence");
}
static void cases(body::Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue)
{
    SunOracle oracle(stock);
    {
        const auto finite=fixture(1,false,true); GlTargets finiteGL(stock); finiteGL.generate(finite.owners); const auto glGeometry=finiteGL.read();
        auto finiteNative=generate(device,queue,finite); const auto nativeGeometry=readMerged(device,queue,*finiteNative.merged);
        float maxDepth=0,maxNormal=0;
        for(unsigned at=0;at<pixels;++at) {
            maxDepth=(std::max)(maxDepth,std::fabs(nativeGeometry.depth[at]-glGeometry.depth[at]));
            require(std::fabs(nativeGeometry.depth[at]-glGeometry.depth[at])<=1e-6f,"ordinary finite-camera authored geometry retains original D32 producer bound");
            for(unsigned c=0;c<4;++c) { maxNormal=(std::max)(maxNormal,std::fabs(nativeGeometry.normal[at][c]-glGeometry.normal[at][c]));
                require(std::fabs(nativeGeometry.normal[at][c]-glGeometry.normal[at][c])<.00006f,"ordinary finite-camera normal retains original material bound"); }
        }
        std::cout<<std::setprecision(10)<<"[OBSERVE] Ordinary finite-frustum independent raster maxDepthDelta="<<maxDepth<<" maxNormalDelta="<<maxNormal<<" producerDepthBound=1e-6 generalDirectionalVisibilityBound=.006 extraStrictNonlinearR32ParityClaim=0"<<std::endl;
        compare(run(device,queue,finiteNative,finite.shadow,finite.contact).values,oracle.draw(finiteGL,finite.shadow,finite.contact),
            "ordinary finite-camera independently rasterized full main contacts retain existing general directional visibility bound");
    }
    const auto input=fixture(); GlTargets glSource(stock); glSource.generate(input.owners);
    const auto expectedGeometry=glSource.read(); auto native=generate(device,queue,input); const auto before=readMerged(device,queue,*native.merged);
    unsigned headDepthPixels=0; float maximumDepthDifference=0,maximumNormalDifference=0;
    for(unsigned at=0;at<pixels;++at) {
        maximumDepthDifference=(std::max)(maximumDepthDifference,std::fabs(before.depth[at]-expectedGeometry.depth[at]));
        require(std::fabs(before.depth[at]-expectedGeometry.depth[at])<=1e-6f,"independent fullGL and native wholeopaque nearest D32 geometry agree at original depth bound");
        for(unsigned c=0;c<4;++c) {
            maximumNormalDifference=(std::max)(maximumNormalDifference,std::fabs(before.normal[at][c]-expectedGeometry.normal[at][c]));
            require(std::fabs(before.normal[at][c]-expectedGeometry.normal[at][c])<.00006f,"independent fullGL and native matching nearest normal agree at original material bound");
        }
        headDepthPixels+=before.depth[at]<.6f?1u:0u;
    }
    std::cout<<std::setprecision(10)<<"[Main contact independent input diagnostics] maxDepthDifference="<<maximumDepthDifference<<" maxNormalDifference="<<maximumNormalDifference<<std::endl;
    require(headDepthPixels>0,"nearest foreground head depth is present in actual combined opaque geometry"); admission(device,queue,*native.merged,input);
    const auto expected=oracle.draw(glSource,input.shadow,input.contact); const auto positive=run(device,queue,native,input.shadow,input.contact);
    for(unsigned at=0;at<pixels;++at) if(std::fabs(positive.values[at]-expected[at])>1e-6f) {
        std::uint32_t nativeBits=0,glBits=0; std::memcpy(&nativeBits,&before.depth[at],4); std::memcpy(&glBits,&expectedGeometry.depth[at],4);
        std::cerr<<"[Main contact first receiver input] x="<<at%width<<" y="<<at/width<<" nativeDepth="<<before.depth[at]<<" glDepth="<<expectedGeometry.depth[at]<<" nativeBits="<<nativeBits<<" glBits="<<glBits;
        for(unsigned c=0;c<4;++c) std::cerr<<" nativeNormal"<<c<<"="<<before.normal[at][c]<<" glNormal"<<c<<"="<<expectedGeometry.normal[at][c];
        std::cerr<<" P00="<<input.contact.projection[0]<<" P22="<<input.contact.projection[10]<<" P23="<<input.contact.projection[11]<<std::endl; break;
    }
    compare(positive.values,expected,"binary-exact source depth: additional strict main contact arithmetic gate",1e-6f);
    auto off=input.contact; off.enabled=false; const auto offGL=oracle.draw(glSource,input.shadow,off); const auto disabled=run(device,queue,native,input.shadow,off);
    compare(disabled.values,offGL,"binary-exact main contactoff additional strict PCF arithmetic gate",1e-6f); contactPixels=differences(positive.values,disabled.values); require(contactPixels>0,"near head casts decisive contact on torso beyond existing general directional R32 bound .006");
    auto onlyTorso=input; onlyTorso.owners.resize(1); GlTargets torsoGL(stock); torsoGL.generate(onlyTorso.owners); auto isolated=generate(device,queue,onlyTorso);
    const auto isolatedNative=run(device,queue,isolated,input.shadow,input.contact); const auto isolatedGL=oracle.draw(torsoGL,input.shadow,input.contact);
    compare(isolatedNative.values,isolatedGL,"actual isolated torso depth is an independent missing cross-owner occluder control");
    isolatedPixels=differences(positive.values,isolatedNative.values); headRemovedPixels=differences(expected,isolatedGL);
    require(isolatedPixels&&headRemovedPixels,"per-owner isolated depth or missing head changes actual main visibility, proving whole opaque occluder bank necessity");
    auto wrong=input.contact; wrong.inverseProjection[3]+=4.f;
    inversePixels=differences(expected,oracle.draw(glSource,input.shadow,wrong)); require(inversePixels>0,"independently linked wrong inverse is decisive with fixed actual fullGL source");
    wrong=parameters(1,-1); const auto projectionExpected=oracle.draw(glSource,input.shadow,wrong); const auto projectionNative=run(device,queue,native,input.shadow,wrong);
    compare(projectionNative.values,projectionExpected,"supplied off-center main P and paired inverse remain separate from original vertex geometry"); projectionPixels=differences(expected,projectionExpected); require(projectionPixels>0,"wrong paired projection changes actual main contact beyond bound");
    SunOracle wrongIGN(stock,Control::IGN); ignPixels=differences(expected,wrongIGN.draw(glSource,input.shadow,input.contact));
    SunOracle wrongOrientation(stock,Control::Orientation); orientationPixels=differences(expected,wrongOrientation.draw(glSource,input.shadow,input.contact));
    require(ignPixels&&orientationPixels,"wrong main IGN phase or omitted GL/native depth orientation changes actual contact pixels");
    const auto tangent=fixture(.5f,true); GlTargets tangentGL(stock); tangentGL.generate(tangent.owners); auto tangentNative=generate(device,queue,tangent);
    const auto tangentGlInput=tangentGL.read(),tangentNativeInput=readMerged(device,queue,*tangentNative.merged); float tangentDepthDelta=0,tangentNormalDelta=0;
    for(unsigned at=0;at<pixels;++at) { tangentDepthDelta=(std::max)(tangentDepthDelta,std::fabs(tangentNativeInput.depth[at]-tangentGlInput.depth[at]));
        for(unsigned c=0;c<4;++c) tangentNormalDelta=(std::max)(tangentNormalDelta,std::fabs(tangentNativeInput.normal[at][c]-tangentGlInput.normal[at][c])); }
    std::cout<<"[Main contact tangent input diagnostics] maxDepthDifference="<<tangentDepthDelta<<" maxNormalDifference="<<tangentNormalDelta<<std::endl;
    const auto tangentExpected=oracle.draw(tangentGL,tangent.shadow,tangent.contact); const auto tangentActual=run(device,queue,tangentNative,tangent.shadow,tangent.contact);
    for(unsigned at=0;at<pixels;++at) if(std::fabs(tangentActual.values[at]-tangentExpected[at])>.006f) {
        std::cerr<<"[Main contact tangent first receiver input] x="<<at%width<<" y="<<at/width<<" nativeDepth="<<tangentNativeInput.depth[at]<<" glDepth="<<tangentGlInput.depth[at];
        for(unsigned c=0;c<4;++c) std::cerr<<" nativeNormal"<<c<<"="<<tangentNativeInput.normal[at][c]<<" glNormal"<<c<<"="<<tangentGlInput.normal[at][c]; std::cerr<<std::endl; break;
    }
    compare(tangentActual.values,tangentExpected,"off-center main geometric tangent guard");
    SunOracle noTangent(stock,Control::Tangent); tangentPixels=differences(tangentExpected,noTangent.draw(tangentGL,tangent.shadow,tangent.contact)); require(tangentPixels>0,"removed actual tangent guard permits decisive false contacts");
    const auto distant=fixture(33); GlTargets distantGL(stock); distantGL.generate(distant.owners); auto distantNative=generate(device,queue,distant);
    const auto distantExpected=oracle.draw(distantGL,distant.shadow,distant.contact); compare(run(device,queue,distantNative,distant.shadow,distant.contact).values,distantExpected,"main contact distance guard beyond32m");
    auto distantOff=distant.contact; distantOff.enabled=false; require(differences(distantExpected,oracle.draw(distantGL,distant.shadow,distantOff))==0,"main depth beyond32m has no SSCS modulation");
    SunOracle noDistance(stock,Control::Distance); distancePixels=differences(distantExpected,noDistance.draw(distantGL,distant.shadow,distant.contact)); require(distancePixels>0,"distance guard fixture has potential nearby contacts when only source guard/fade removed");
    auto shortShadow=input.shadow; shortShadow.clip={{.1f,.2f,.3f,.4f}}; const auto beyondGL=oracle.draw(glSource,shortShadow,input.contact);
    compare(run(device,queue,native,shortShadow,input.contact).values,beyondGL,"main receiver beyond final PCF split bypasses contacts as complete stock shader");
    SunOracle noFar(stock,Control::FarSplit); farPixels=differences(beyondGL,noFar.draw(glSource,shortShadow,input.contact)); require(farPixels>0,"removing far split early return exposes decisive invalid contacts");
    auto sampler=input.contact; sampler.depthLinear=true; sampler.depthWrapU=SkyTextureWrap::Repeat; sampler.depthWrapV=SkyTextureWrap::Mirror;
    compare(run(device,queue,native,input.shadow,sampler).values,oracle.draw(glSource,input.shadow,sampler),"actual main Linear/Repeat/Mirror depth policy preserves nonsquare GL orientation");
    const auto after=readMerged(device,queue,*native.merged); require(after.depth==before.depth&&after.normal==before.normal,"all contact visibility passes preserve every actual native merged D32/normal byte and resource state");
    auto held=generate(device,queue,input); compare(run(device,queue,held,input.shadow,input.contact,true).values,expected,"sole receiver survives caller-destroyed opaque owners/caster wrappers through held native fence");
}
static void validateDebug()
{
    unsigned inheritedSampler=0,inheritedClear=0; auto* messages=accepted::info; const auto inside=[](UINT64 at,const auto& spans) { return std::any_of(spans.begin(),spans.end(),[&](const auto& span){return at>=span.first&&at<span.second;}); };
    for(UINT64 at=0;at<messages->GetNumStoredMessages();++at) {
        SIZE_T bytes=0; require(SUCCEEDED(messages->GetMessage(at,nullptr,&bytes)),"main contact debug message size"); std::vector<std::uint8_t> buffer(bytes); auto* message=reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
        require(SUCCEEDED(messages->GetMessage(at,message,&bytes)),"main contact unfiltered debug message read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"main contact debug has no errors or corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        if(inside(at,samplerSpans)&&std::strstr(message->pDescription,"is not a comparison filter")) ++inheritedSampler;
        else if(inside(at,clearSpans)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++inheritedClear;
        else { std::cerr<<message->pDescription<<std::endl; require(false,"main contact new or unclassified warning rejected"); }
    }
    require(messages->GetNumMessagesDiscardedByMessageCountLimit()==0,"main contact debug has no discarded diagnostics or blanket filters");
    std::cout<<"[PASS] Main contact debug newWarnings/errors/corruption/discarded=0 inheritedSampler="<<inheritedSampler<<" inheritedClear="<<inheritedClear<<std::endl;
}
}

int main(int argc,char** argv)
{
    using namespace directional_contact_test; cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0;
    require(argc==1,"standalone main contact suite accepts only CPUOnly flag");
    Microsoft::WRL::ComPtr<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"main contact actual D3D12 debug layer"); debug->EnableDebugLayer();
    Microsoft::WRL::ComPtr<IDXGIFactory6> factory; Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter; Microsoft::WRL::ComPtr<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"main contact hardware DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"main contact hardware adapter identity");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"main contact GPU execution uses real hardware"); Microsoft::WRL::ComPtr<ID3D12InfoQueue> info;
    require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"main contact bounded unfiltered D3D12 debug queue");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get();
    D3D12_COMMAND_QUEUE_DESC description{}; Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"main contact authoritative native direct queue");
    mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get(); gl::Context context; body::Stock stock;
    cases(stock,device.Get(),queue.Get()); validateDebug();
    std::cout<<"[PASS] Main directional contact CPU="<<cpuChecks<<" visibilityImages="<<images<<" extraStrictArithmeticImages="<<strictArithmeticImages<<" contactPixels="<<contactPixels<<" isolatedDepth="<<isolatedPixels<<" headRemoved="<<headRemovedPixels
        <<" wrongProjection="<<projectionPixels<<" wrongInverse="<<inversePixels<<" wrongIGN="<<ignPixels<<" wrongOrientation="<<orientationPixels<<" tangent="<<tangentPixels<<" distance="<<distancePixels<<" farSplit="<<farPixels
        <<" preallocation="<<admissionChecks<<" heldNativeConsumer="<<heldPairs<<" combinedOpaqueOwners=2 nonsquare="<<width<<"x"<<height<<" GLDepthNormalColorImports=0 existingGeneralDirectionalR32Bound=.006 extraStrictBinaryArithmeticBound=1e-6 materialNormalBound=.00006"<<std::endl;
    return 0;
}
