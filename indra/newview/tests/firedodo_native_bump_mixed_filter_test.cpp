// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Exact live min=GL_NEAREST_MIPMAP_LINEAR, mag=GL_LINEAR capture and native
// derivative sampling. The accepted BUMP fixture/oracles remain unchanged.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <utility>
#include "../firedodo_native_sky_body_pipeline.h"
#include "../firedodo_native_sky_star_pipeline.h"
#include "../firedodo_native_sky_haze_pipeline.h"
#pragma push_macro("main")
#undef main
#define main bumpMixedFilterUnusedMain
#include "firedodo_native_bump_test.cpp"
#undef main
#pragma pop_macro("main")

namespace bump_filter_test {
namespace original=bump_test;
using Fixture=original::Fixture; using Scene=original::Scene; using Pixels=original::Pixels;
namespace gl=original::gl;
constexpr unsigned side=original::side;
static unsigned cpuChecks=0,captureCount=0,wrongTrilinear=0,wrongLevel0=0,wrongMaxLod=0,wrongMag=0,singletonPairs=0,pipelinePairs=0;
static std::vector<std::pair<UINT64,UINT64>> samplerSpans;
static void check(bool value,const char* label) { ++cpuChecks; require(value,label); }
static SkyTextureSnapshot image(unsigned levels,bool normal=false) {
    SkyTextureSnapshot result; result.resource=96100+(normal?1u:0u); result.revision=1; result.role=SkyTextureRole::Environment;
    result.format=SkyTextureFormat::LinearRGBA32F; result.filter=SkyTextureFilter::NearestMipLinear;
    result.u=result.v=SkyTextureWrap::Repeat; result.lastMip=levels-1;
    for(unsigned level=0;level<levels;++level) { SkyTextureMip mip; mip.width=mip.height=16u>>level; mip.bytes.resize(mip.width*mip.height*16);
        for(unsigned y=0;y<mip.height;++y) for(unsigned x=0;x<mip.width;++x) { const float checker=(x+y)&1?1.f:0.f;
            const std::array<float,4> value=normal?std::array<float,4>{{.46f+.013f*level+.03f*checker,.45f+.014f*level+.02f*checker,.94f-.005f*level,checker}}:
                std::array<float,4>{{.13f+.12f*level+.23f*checker,.19f+.09f*level+.17f*(1-checker),.23f+.08f*level+.19f*checker,1}};
            std::memcpy(mip.bytes.data()+(y*mip.width+x)*16,value.data(),16); }
        result.mips.push_back(std::move(mip)); }
    result.revision=skyTextureContentRevision(result); require(result.validate()==SkyTextureCheck::Ready,"bounded exact mixed-filter mip chain fixture"); return result;
}
struct Mock {
    SkyTextureSnapshot texture=image(3); GLint minFilter=GL_NEAREST_MIPMAP_LINEAR,magFilter=GL_LINEAR,last=2,buffer=23;
    std::array<GLint,8> pack{{8,19,3,2,1,1,7,5}}; unsigned reads=0;
};
static Mock* mock=nullptr;
static constexpr std::array<GLenum,8> packNames{{GL_PACK_ALIGNMENT,GL_PACK_ROW_LENGTH,GL_PACK_SKIP_ROWS,GL_PACK_SKIP_PIXELS,
    GL_PACK_SWAP_BYTES,GL_PACK_LSB_FIRST,GL_PACK_IMAGE_HEIGHT,GL_PACK_SKIP_IMAGES}};
// The production helper has non-dependent global GL pack/error calls. Relay
// only those calls: CPU mocks exercise the exact helper with no GL context;
// actual linked tests call the real driver for every query/mutation/readback.
static GLenum captureError() { return mock ? GL_NO_ERROR : ::glGetError(); }
static void captureInteger(GLenum name,GLint* output) {
    if(!mock) { ::glGetIntegerv(name,output); return; }
    if(name==GL_PIXEL_PACK_BUFFER_BINDING) { *output=mock->buffer; return; }
    for(unsigned i=0;i<packNames.size();++i) if(name==packNames[i]) { *output=mock->pack[i]; return; } require(false,"known exact capture pack query");
}
static void capturePack(GLenum name,GLint value) {
    if(!mock) { ::glPixelStorei(name,value); return; }
    for(unsigned i=0;i<packNames.size();++i) if(name==packNames[i]) { mock->pack[i]=value; return; } require(false,"known exact capture pack mutation");
}
struct MockApi {
    static void integer(GLuint texture,GLenum name,GLint* output) { require(texture==41&&mock,"active exact mixed-filter CPU DSA query");
        switch(name) { case GL_TEXTURE_MIN_FILTER:*output=mock->minFilter;break; case GL_TEXTURE_MAG_FILTER:*output=mock->magFilter;break;
        case GL_TEXTURE_WRAP_S:case GL_TEXTURE_WRAP_T:*output=GL_REPEAT;break; case GL_TEXTURE_BASE_LEVEL:*output=0;break;
        case GL_TEXTURE_MAX_LEVEL:*output=mock->last;break; case GL_TEXTURE_COMPARE_MODE:*output=GL_NONE;break;
        case GL_TEXTURE_SWIZZLE_R:*output=GL_RED;break;case GL_TEXTURE_SWIZZLE_G:*output=GL_GREEN;break;
        case GL_TEXTURE_SWIZZLE_B:*output=GL_BLUE;break;case GL_TEXTURE_SWIZZLE_A:*output=GL_ALPHA;break;default:require(false,"known mixed-filter CPU integer state"); } }
    static void real(GLuint,GLenum name,GLfloat* output) { if(name==GL_TEXTURE_LOD_BIAS) *output=0;
        else if(name==GL_TEXTURE_MIN_LOD) *output=-1000; else if(name==GL_TEXTURE_MAX_LOD) *output=1000; else { require(name==0x84FE,"known mixed-filter CPU real state"); *output=1; } }
    static void level(GLuint,GLint index,GLenum name,GLint* output) { const bool exists=index>=0&&static_cast<std::size_t>(index)<mock->texture.mips.size();
        if(name==GL_TEXTURE_WIDTH) *output=exists?static_cast<GLint>(mock->texture.mips[index].width):0;
        else if(name==GL_TEXTURE_HEIGHT) *output=exists?static_cast<GLint>(mock->texture.mips[index].height):0;
        else if(name==GL_TEXTURE_INTERNAL_FORMAT) *output=GL_RGBA32F; else { require(name==GL_TEXTURE_COMPRESSED,"known mixed-filter CPU mip state"); *output=0; } }
    static void read(GLuint,GLint index,GLenum format,GLenum type,GLsizei bytes,void* output) { const auto& mip=mock->texture.mips[index];
        require(format==GL_RGBA&&type==GL_FLOAT&&static_cast<std::size_t>(bytes)==mip.bytes.size()&&mock->buffer==0&&mock->pack[0]==1,
            "exact capture unbinds PBO and preserves every original mixed-filter float mip without synthetic levels");
        for(unsigned i=1;i<mock->pack.size();++i) require(mock->pack[i]==0,"exact capture neutralizes all pack offsets");
        std::memcpy(output,mip.bytes.data(),mip.bytes.size()); ++mock->reads; }
    static void bind(GLenum target,GLuint buffer) { require(target==GL_PIXEL_PACK_BUFFER,"exact capture only changes pixel-pack buffer"); mock->buffer=static_cast<GLint>(buffer); }
    decltype(&integer) glGetTextureParameteriv=&integer; decltype(&real) glGetTextureParameterfv=&real;
    decltype(&level) glGetTextureLevelParameteriv=&level; decltype(&read) glGetTextureImage=&read; decltype(&bind) glBindBuffer=&bind;
};
}
#define glGetError bump_filter_test::captureError
#define glGetIntegerv bump_filter_test::captureInteger
#define glPixelStorei bump_filter_test::capturePack
#include "../firedodo_gl_sky_texture_capture.h"
#undef glGetError
#undef glGetIntegerv
#undef glPixelStorei

namespace bump_filter_test {
static void cpu() {
    Mock controlled; mock=&controlled; MockApi api; const auto pack=controlled.pack; const auto source=controlled.texture; SkyTextureSnapshot captured; std::string diagnostic;
    check(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,96101,captured,&diagnostic)==SkyTextureCheck::Ready&&
        captured.filter==SkyTextureFilter::NearestMipLinear&&captured.lastMip==2u&&captured.mips.size()==3&&controlled.reads==3,
        "reported min9986/mag9729 exact CPU capture retains full explicitly limited three-level mip chain");
    check(controlled.pack==pack&&controlled.buffer==23&&captured.mips[0].bytes==source.mips[0].bytes&&captured.mips[2].bytes==source.mips[2].bytes,
        "CPU capture restores all pack/PBO source state and owns byte-exact original mip levels");
    check(skyTextureUsesMips(SkyTextureFilter::NearestMipLinear)&&skyTextureUsesMips(SkyTextureFilter::Trilinear)&&
        !skyTextureUsesMips(SkyTextureFilter::Point)&&!skyTextureUsesMips(SkyTextureFilter::Linear),"only captured exact two mip-filter families expose higher LOD");
    auto shortChain=image(3),longChain=image(5); check(!sameLegacyMaterialSampler(shortChain,longChain),"conservative sampler dedup retains different captured mixed-filter image-range metadata");
    auto equal=longChain; equal.resource+=1; equal.mips[0].bytes[0]^=1; check(sameLegacyMaterialSampler(equal,longChain),"same exact mixed sampler and accessible chain length still dedup independently of image bytes");
    auto incomplete=shortChain; incomplete.lastMip.reset(); check(incomplete.validate()==SkyTextureCheck::InvalidData,"implicit incomplete mixed-filter chain cannot silently clamp or synthesize missing levels");
    for(unsigned kind=0;kind<3;++kind) { controlled.minFilter=kind==0?GL_NEAREST_MIPMAP_NEAREST:(kind==1?GL_NEAREST_MIPMAP_LINEAR:GL_LINEAR);
        controlled.magFilter=kind==0?GL_LINEAR:GL_NEAREST; const auto reads=controlled.reads;
        check(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,96101,captured,&diagnostic)==SkyTextureCheck::Unsupported&&captured.mips.empty()&&controlled.reads==reads,
            "other mixed or unsupported MIN/MAG tuples remain fail closed without payload reads"); }
    controlled.minFilter=GL_NEAREST_MIPMAP_LINEAR; controlled.magFilter=GL_LINEAR; controlled.last=4;
    check(captureSkyTexture2D(api,41,0,true,SkyTextureRole::Environment,96101,captured,&diagnostic)==SkyTextureCheck::InvalidData&&captured.mips.empty()&&controlled.pack==pack&&controlled.buffer==23,
        "missing accessible mixed-filter mip rejects atomically and restores source pack/PBO"); mock=nullptr;
    for(std::size_t count:{1u,3u,5u}) check(skyTextureNativeMaxLOD(SkyTextureFilter::Point,count)==0&&skyTextureNativeMaxLOD(SkyTextureFilter::Linear,count)==0&&
        skyTextureNativeMaxLOD(SkyTextureFilter::Trilinear,count)==static_cast<float>(count-1)&&skyTextureNativeMaxLOD(SkyTextureFilter::NearestMipLinear,count)==13,
        "original three sampler ceilings are unchanged; mixed MIN/MAG decision stays independent of accessible image count");
    // Literal independently evaluated checker expectations at u=1/8,v=1/4:
    // MAG averages four equally weighted mip0 corners; MIN selects each mip's
    // nearest texel before cross-mip interpolation, including singleton images.
    const std::array<std::array<float,4>,3> expected{{{{.245f,.275f,.325f,1}},{{.54f,.325f,.54f,1}},{{.13f,.36f,.23f,1}}}};
    auto one=shortChain; one.mips.resize(1); one.lastMip=0;
    const std::array<std::array<float,4>,3> observed{{sampleTerrainProjector(shortChain,.125f,.25f,-1),
        sampleTerrainProjector(shortChain,.125f,.25f,1.5f),sampleTerrainProjector(one,.125f,.25f,1.5f)}};
    for(unsigned kind=0;kind<3;++kind) { bool close=true; for(unsigned c=0;c<4;++c) close&=std::fabs(observed[kind][c]-expected[kind][c])<.000001f;
        check(close,"independent literal checker verifies scalar mixed MAG bilinear, fractional MIN point/mip blend and singleton MIN before image-range clamp"); }
    std::cout<<"[PASS] Exact BUMP mixed-filter CPU checks="<<cpuChecks<<std::endl;
}
struct CaptureApi {
    PFNGLGETTEXTUREPARAMETERIVPROC glGetTextureParameteriv=gl::entry<PFNGLGETTEXTUREPARAMETERIVPROC>("glGetTextureParameteriv");
    PFNGLGETTEXTUREPARAMETERFVPROC glGetTextureParameterfv=gl::entry<PFNGLGETTEXTUREPARAMETERFVPROC>("glGetTextureParameterfv");
    PFNGLGETTEXTURELEVELPARAMETERIVPROC glGetTextureLevelParameteriv=gl::entry<PFNGLGETTEXTURELEVELPARAMETERIVPROC>("glGetTextureLevelParameteriv");
    PFNGLGETTEXTUREIMAGEPROC glGetTextureImage=gl::entry<PFNGLGETTEXTUREIMAGEPROC>("glGetTextureImage");
    PFNGLBINDBUFFERPROC glBindBuffer=gl::entry<PFNGLBINDBUFFERPROC>("glBindBuffer");
};
static GLuint uploadGl(const SkyTextureSnapshot& source) {
    GLuint texture=0; glGenTextures(1,&texture); glBindTexture(GL_TEXTURE_2D,texture);
    for(std::size_t level=0;level<source.mips.size();++level) { const auto& mip=source.mips[level];
        glTexImage2D(GL_TEXTURE_2D,static_cast<GLint>(level),GL_RGBA32F,mip.width,mip.height,0,GL_RGBA,GL_FLOAT,mip.bytes.data()); }
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,0); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(source.mips.size()-1));
    require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual complete mixed-filter GL mip object creation clean"); return texture;
}
static SkyTextureSnapshot captureActual(CaptureApi& api,GLuint texture,Id identity,const SkyTextureSnapshot& originalImage) {
    GLint buffer=0; std::array<GLint,8> before{}; glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer); for(unsigned i=0;i<packNames.size();++i) glGetIntegerv(packNames[i],&before[i]);
    auto gen=gl::entry<PFNGLGENBUFFERSPROC>("glGenBuffers"); auto data=gl::entry<PFNGLBUFFERDATAPROC>("glBufferData"); auto remove=gl::entry<PFNGLDELETEBUFFERSPROC>("glDeleteBuffers");
    GLuint temporary=0; gen(1,&temporary); api.glBindBuffer(GL_PIXEL_PACK_BUFFER,temporary); data(GL_PIXEL_PACK_BUFFER,8192,nullptr,GL_STREAM_READ);
    const std::array<GLint,8> unusual{{8,19,3,2,1,1,7,5}}; for(unsigned i=0;i<packNames.size();++i) glPixelStorei(packNames[i],unusual[i]);
    SkyTextureSnapshot captured; std::array<GLint,4> swizzle{}; std::string diagnostic; const auto result=captureSkyTexture2D(api,texture,0,false,SkyTextureRole::Environment,identity,captured,&diagnostic,&swizzle);
    if(result!=SkyTextureCheck::Ready) std::cerr<<"actual BUMP mixed filter "<<diagnostic<<std::endl;
    require(result==SkyTextureCheck::Ready&&captured.filter==SkyTextureFilter::NearestMipLinear&&captured.lastMip==originalImage.lastMip&&
        captured.mips.size()==originalImage.mips.size()&&swizzle==std::array<GLint,4>{{GL_RED,GL_GREEN,GL_BLUE,GL_ALPHA}},
        "actual untouched reported GL min9986/mag9729 binding captures full original float mip chain and effective sampler");
    GLint restored=0; glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&restored); require(restored==static_cast<GLint>(temporary),"actual capture restores caller pixel-pack buffer");
    for(unsigned i=0;i<packNames.size();++i) { glGetIntegerv(packNames[i],&restored); require(restored==unusual[i],"actual capture restores every pack offset/transform"); }
    for(unsigned level=0;level<captured.mips.size();++level) require(captured.mips[level].bytes==originalImage.mips[level].bytes&&captured.mips[level].width==originalImage.mips[level].width,
        "actual captured mip bytes and extents exactly equal independently authored live GL object");
    api.glBindBuffer(GL_PIXEL_PACK_BUFFER,buffer); for(unsigned i=0;i<packNames.size();++i) glPixelStorei(packNames[i],before[i]); remove(1,&temporary);
    require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual mixed-filter DSA capture/pack restoration clean"); ++captureCount; return captured;
}
struct Stock:original::Stock {
    void draw(const Fixture& input,const std::array<GLuint,2>& textures) {
        program=bumpPrograms[input.rigged?1:0]; api.glUseProgram(program); auto mvp=input.pose.modelViewProjection;
        for(unsigned c=0;c<4;++c) mvp[8+c]=2*input.pose.modelViewProjection[8+c]-input.pose.modelViewProjection[12+c];
        matrix(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_TRUE,mvp.data()); matrix(api.glGetUniformLocation(program,"projection_matrix"),1,GL_TRUE,mvp.data());
        matrix(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_TRUE,input.pose.modelView.data()); matrix(api.glGetUniformLocation(program,"texture_matrix0"),1,GL_TRUE,input.material.animation.data());
        std::array<float,9> normal{}; for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) normal[r*3+c]=input.pose.normalTransform[r*4+c];
        api.glUniformMatrix3fv(api.glGetUniformLocation(program,"normal_matrix"),1,GL_TRUE,normal.data());
        if(input.rigged) palette(api.glGetUniformLocation(program,"matrixPalette"),static_cast<GLsizei>(input.pose.skin.joints.size()),GL_FALSE,input.pose.skin.joints[0].data());
        f("minimum_alpha",0); f("mirror_flag",0);
        // Use the SAME untouched original GL objects whose bindings were just
        // captured. No re-upload or guessed sampler reconstructs the oracle.
        for(unsigned role=0;role<2;++role) { api.glActiveTexture(GL_TEXTURE0+role); glBindTexture(GL_TEXTURE_2D,textures[role]); api.glUniform1i(api.glGetUniformLocation(program,role?"bumpMap":"diffuseMap"),role); }
        std::array<LegacyMaterialVertex,6> vertices{}; for(unsigned i=0;i<6;++i) vertices[i]=input.material.vertices[input.material.indices[i]];
        GLuint buffer=0; api.glGenBuffers(1,&buffer); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,buffer); api.glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices.data(),GL_STATIC_DRAW);
        std::vector<GLuint> enabled; const auto bind=[&](const char* name,unsigned size,GLenum type,bool normalized,std::size_t offset) { const auto location=attribute(program,name); if(location<0) return;
            enable(location); pointer(location,size,type,normalized?GL_TRUE:GL_FALSE,sizeof(LegacyMaterialVertex),reinterpret_cast<const void*>(offset)); enabled.push_back(location); };
        bind("position",3,GL_FLOAT,false,offsetof(LegacyMaterialVertex,position)); bind("normal",3,GL_FLOAT,false,offsetof(LegacyMaterialVertex,normal));
        bind("texcoord0",2,GL_FLOAT,false,offsetof(LegacyMaterialVertex,uv)); bind("diffuse_color",4,GL_UNSIGNED_BYTE,true,offsetof(LegacyMaterialVertex,color));
        bind("tangent",4,GL_FLOAT,false,offsetof(LegacyMaterialVertex,tangent)); bind("weight4",4,GL_FLOAT,false,offsetof(LegacyMaterialVertex,weights));
        glDrawArrays(GL_TRIANGLES,0,6); for(auto location:enabled) disable(location); api.glDeleteBuffers(1,&buffer);
    }
    Material observe(const Fixture& input,const std::array<GLuint,2>& textures) {
        renderState(); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glClearDepth(1); glClear(GL_DEPTH_BUFFER_BIT); draw(input,textures);
        const auto result=read(); Material observed; observed.planes={{result.terminal.pixels,result.environment[0],result.environment[1],result.environment[2]}};
        std::array<float,side*side> bottom{}; glReadPixels(0,0,side,side,GL_DEPTH_COMPONENT,GL_FLOAT,bottom.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) observed.depth[y*side+x]=bottom[(side-1-y)*side+x];
        require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual unchanged BUMP mixed-filter derivative shader/material/depth observation clean"); glDisable(GL_DEPTH_TEST); return observed;
    }
};
static unsigned differences(const Stock::Material& expected,const Stock::Material& wrong) {
    unsigned count=0; for(unsigned at=0;at<side*side;++at) for(unsigned role=0;role<3;++role) for(unsigned c=0;c<3;++c) {
        const float bound=role<2?.0041f:.00006f; count+=std::fabs(expected.planes[role][at][c]-wrong.planes[role][at][c])>=bound; }
    return count;
}
static void pipelineGuards(ID3D12Device* device) {
    const auto source=image(3); D3D12_STATIC_SAMPLER_DESC pixel[2]={makeSkyBodyStaticSampler(source,0),makeSkyBodyStaticSampler(source,1)};
    auto starSampler=makeSkyStarStaticSampler(source); D3D12_STATIC_SAMPLER_DESC all[2]={pixel[0],pixel[1]};
    for(auto& sampler:all) sampler.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
    require(pixel[0].Filter==D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR&&pixel[0].MaxLOD==13&&starSampler.Filter==pixel[0].Filter&&starSampler.MaxLOD==pixel[0].MaxLOD,
        "sky/body/star sampler builders retain exact new mixed filtering without substituting image range for footprint LOD");
    SkyBodyGraphicsPipeline body; SkyStarGraphicsPipeline star; SkyHazeGraphicsPipeline haze; CloudGraphicsPipeline cloud;
    SkyBodyPipelineConfig bodyConfig; SkyStarPipelineConfig starConfig;
    SkyHazePipelineConfig hazeConfig; CloudPipelineConfig cloudConfig;
    bodyConfig.emissive=starConfig.emissive=hazeConfig.emissive=cloudConfig.emissive=true;
    auto badPixel0=pixel[0]; badPixel0.Filter=D3D12_FILTER_MIN_MAG_POINT_MIP_LINEAR;
    D3D12_STATIC_SAMPLER_DESC badPixel[2]={badPixel0,pixel[1]},badAll[2]={all[0],all[1]}; badAll[0].Filter=badPixel0.Filter;
    const auto before=original::accepted::info->GetNumStoredMessages();
    require(body.create(device,bodyConfig,badPixel)==E_INVALIDARG&&!body.pipeline()&&
        star.create(device,starConfig,badPixel0)==E_INVALIDARG&&!star.pipeline()&&
        haze.create(device,hazeConfig,badAll)==E_INVALIDARG&&!haze.pipeline()&&
        cloud.create(device,cloudConfig,badAll)==E_INVALIDARG&&!cloud.pipeline()&&original::accepted::info->GetNumStoredMessages()==before,
        "unrepresented additional filter still rejects in four native pipeline guards before allocations/diagnostics");
    require(SUCCEEDED(body.create(device,bodyConfig,pixel))&&body.pipeline()&&body.root()&&
        SUCCEEDED(star.create(device,starConfig,starSampler))&&star.pipeline()&&star.root()&&
        SUCCEEDED(haze.create(device,hazeConfig,all))&&haze.pipeline()&&haze.root()&&
        SUCCEEDED(cloud.create(device,cloudConfig,all))&&cloud.pipeline()&&cloud.root(),
        "actual SkyBody/SkyStar/SkyHaze/Cloud pipelines admit the newly represented exact mixed sampler after atomic malformed-filter retry");
    pipelinePairs=4; std::cout<<"[PASS] Exact mixed-filter actual pipeline guard/create pairs="<<pipelinePairs<<std::endl;
}
static void gpu(Stock& stock,ID3D12Device* device,ID3D12CommandQueue* queue) {
    CaptureApi api; const std::array<SkyTextureSnapshot,2> authored{{image(3),image(5,true)}}; const std::array<GLuint,2> textures{{uploadGl(authored[0]),uploadGl(authored[1])}};
    std::array<SkyTextureSnapshot,2> captured; for(unsigned role=0;role<2;++role) captured[role]=captureActual(api,textures[role],96120+role,authored[role]);
    original::frozen::LegacyLightingFixture controls; const auto pbr=original::accepted::probe(controls,false);
    Fixture f(191,true,1); f.material.textures[0]=captured[0]; f.material.textures[1]=captured[1];
    const auto packet=original::capture({f}); require(packet.textures().size()==2&&packet.samplerTextureIndices().size()==2&&
        packet.draws()[0].samplerIndices[0]!=packet.draws()[0].samplerIndices[1],"conservative BUMP sampler bank preserves distinct captured three/five-level image-range metadata");
    for(unsigned role=0;role<2;++role) { SkyTextureUpload upload; require(SUCCEEDED(upload.create(device,captured[role]))&&
        upload.sampler.Filter==D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR&&upload.sampler.MaxLOD==13&&
        upload.srv.Texture2D.MipLevels==captured[role].mips.size(),"native mixed sampler preserves footprint LOD independently while its owned SRV enforces exact original accessible image range"); }
    const std::array<float,5> scales{{.5f,2*std::sqrt(2.f),8*std::sqrt(2.f),std::pow(2.f,-.25f),std::pow(2.f,.25f)}};
    const std::array<const char*,5> labels{{"exact captured mixed MAG_LINEAR","exact captured mixed fractional minification LOD1.5",
        "exact captured mixed minification LOD3.5 and independent image ranges3/5","actual full-chain mixed transition LOD-.25","actual full-chain mixed transition LOD+.25"}};
    for(bool weighted:{false,true}) for(unsigned kind=0;kind<scales.size();++kind) { auto input=Fixture(191,weighted); input.material.textures[0]=captured[0]; input.material.textures[1]=captured[1];
        input.material.animation[0]=input.material.animation[5]=scales[kind];
        input.material.animation[3]=.073f; input.material.animation[7]=.129f;
        const auto reference=stock.observe(input,textures); const auto begin=original::accepted::info->GetNumStoredMessages();
        const auto native=original::produce(device,queue,{input},pbr); samplerSpans.emplace_back(begin,original::accepted::info->GetNumStoredMessages());
        original::compareMaterial(native,reference,CloudTargetLayout::ViewerHDR,labels[kind]);
        if(kind==1) { for(auto texture:textures) { glBindTexture(GL_TEXTURE_2D,texture); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR); }
            const auto wrong=stock.observe(input,textures); const auto changed=differences(reference,wrong); require(changed>0,"fractional MIN_POINT+MIP_LINEAR differs decisively from wrong within-mip bilinear trilinear at original material bounds"); wrongTrilinear+=changed;
            for(auto texture:textures) { glBindTexture(GL_TEXTURE_2D,texture); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0); }
            const auto level0=stock.observe(input,textures); const auto changedLevel=differences(reference,level0); require(changedLevel>0,"exact accessible mip chain differs decisively from silently collapsed level0 at original material bounds"); wrongLevel0+=changedLevel;
            for(unsigned role=0;role<2;++role) { glBindTexture(GL_TEXTURE_2D,textures[role]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,static_cast<GLint>(captured[role].mips.size()-1)); }
        } else if(kind==0) { for(auto texture:textures) { glBindTexture(GL_TEXTURE_2D,texture); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST); }
            const auto changed=differences(reference,stock.observe(input,textures)); require(changed>0,"reported mixed MAG_LINEAR cannot become point magnification at original material bounds"); wrongMag+=changed;
            for(auto texture:textures) { glBindTexture(GL_TEXTURE_2D,texture); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR); }
        } else if(kind==2) { glBindTexture(GL_TEXTURE_2D,textures[1]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,2);
            const auto changed=differences(reference,stock.observe(input,textures)); require(changed>0,"replacing five-level bump image range with three-level diffuse range changes actual encoded normals beyond unchanged bound"); wrongMaxLod+=changed;
            glBindTexture(GL_TEXTURE_2D,textures[1]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,4); }
    }
    // GL MAX_LEVEL limits the accessible image range. It does not authorize
    // replacing the source MIN/MAG decision with a scalar or a native clamp.
    // Observe both signs of the original derivative LOD on the SAME real
    // objects; positive LOD with original GL MAX_LEVEL0 remains a hard gate.
    std::array<SkyTextureSnapshot,2> singleton;
    for(unsigned role=0;role<2;++role) { glBindTexture(GL_TEXTURE_2D,textures[role]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        auto expected=authored[role]; expected.mips.resize(1); expected.lastMip=0;
        singleton[role]=captureActual(api,textures[role],96140+role,expected); SkyTextureUpload upload;
        require(SUCCEEDED(upload.create(device,singleton[role]))&&upload.srv.Texture2D.MipLevels==1&&
            upload.sampler.Filter==D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR&&upload.sampler.MaxLOD==13,
            "actual GL MAX_LEVEL0 capture limits owned SRV to image0 while retaining original mixed MIN/MAG footprint choice"); }
    const std::array<unsigned,4> singletonKinds{{0,1,3,4}};
    const std::array<const char*,4> singletonLabels{{"actual GL MAX_LEVEL0 mixed negative MAG derivative","actual GL MAX_LEVEL0 mixed positive fractional MIN derivative",
        "actual GL MAX_LEVEL0 mixed transition LOD-.25","actual GL MAX_LEVEL0 mixed transition LOD+.25"}};
    for(bool weighted:{false,true}) for(unsigned kind=0;kind<singletonKinds.size();++kind) { auto input=Fixture(191,weighted); input.material.textures[0]=singleton[0]; input.material.textures[1]=singleton[1];
        input.material.animation[0]=input.material.animation[5]=scales[singletonKinds[kind]];
        input.material.animation[3]=.073f; input.material.animation[7]=.129f;
        const auto reference=stock.observe(input,textures); const auto begin=original::accepted::info->GetNumStoredMessages();
        const auto native=original::produce(device,queue,{input},pbr); samplerSpans.emplace_back(begin,original::accepted::info->GetNumStoredMessages());
        original::compareMaterial(native,reference,CloudTargetLayout::ViewerHDR,singletonLabels[kind]); ++singletonPairs;
    }
    glDeleteTextures(2,textures.data()); captured={}; singleton={}; require(glGetError()==GL_NO_ERROR&&gl::errors==0,"actual mixed-filter source objects retire cleanly after immutable native captures");
}
static void validateDebug() {
    unsigned point=0,mixed=0,clear=0; auto* info=original::accepted::info;
    const auto inside=[](UINT64 i,const auto& ranges) { return std::any_of(ranges.begin(),ranges.end(),[i](const auto& span){return i>=span.first&&i<span.second;}); };
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) { SIZE_T size=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&size)),"mixed-filter diagnostic size"); std::vector<unsigned char> bytes(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(bytes.data()); require(SUCCEEDED(info->GetMessage(i,message,&size)),"mixed-filter retained diagnostic text");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"mixed-filter D3D12 error/corruption"); }
        if(message->Severity!=D3D12_MESSAGE_SEVERITY_WARNING) continue;
        const bool knownClear=inside(i,original::accepted::clears)||inside(i,original::common::producerClears);
        const bool knownSampler=inside(i,original::accepted::samplers)||inside(i,original::producerSamplers);
        const bool pointText=std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter.")!=nullptr;
        const bool mixedText=std::strstr(message->pDescription,"ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_POINT_MAG_MIP_LINEAR is not a comparison filter.")!=nullptr;
        if(knownClear&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clear;
        else if(knownSampler&&pointText) ++point;
        else if(inside(i,original::producerSamplers)&&inside(i,samplerSpans)&&mixedText) ++mixed;
        else { std::cerr<<"Mixed-filter warning ID="<<static_cast<unsigned>(message->ID)<<" index="<<i<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified mixed-filter D3D12 warning"); }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"mixed-filter has no filters or discarded diagnostics");
    std::cout<<"[PASS] Mixed-filter debug new warnings/errors/corruption/discarded=0 scoped producer mixed="<<mixed<<" POINT="<<point<<" clear="<<clear<<std::endl;
}
}
int main(int argc,char** argv) {
    bump_filter_test::cpu(); if(argc==2&&!std::strcmp(argv[1],"--cpu-only")) return 0; require(argc==1,"BUMP mixed-filter suite accepts --cpu-only only");
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"mixed-filter actual debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"mixed-filter DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) { DXGI_ADAPTER_DESC1 desc{};
        require(SUCCEEDED(adapter->GetDesc1(&desc)),"mixed-filter hardware metadata"); if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break; } adapter.Reset(); }
    require(device!=nullptr,"mixed-filter requires actual hardware"); Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info))&&SUCCEEDED(info->SetMessageCountLimit(100000)),"bounded unfiltered mixed-filter diagnostics");
    legacy_ssr_test::info=alpha_ssr_test::info=pbr_spatial_test::info=mesh_spatial_test::info=info.Get(); D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"mixed-filter actual direct queue"); mesh_spatial_test::diagnosticDevice=device.Get(); mesh_spatial_test::diagnosticQueue=queue.Get();
    spatial_alpha_test::gl_oracle::Context context; bump_filter_test::Stock stock;
    bump_filter_test::pipelineGuards(device.Get()); bump_filter_test::gpu(stock,device.Get(),queue.Get()); bump_filter_test::validateDebug();
    std::cout<<"[PASS] Exact reported BUMP GL9986/9729 CPU="<<bump_filter_test::cpuChecks<<" actualDSACaptures="<<bump_filter_test::captureCount
        <<" actualBumpVFPairs="<<bump_test::geometryPairs<<" wrongTrilinear="<<bump_filter_test::wrongTrilinear<<" wrongLevel0="<<bump_filter_test::wrongLevel0
        <<" wrongImageRange="<<bump_filter_test::wrongMaxLod<<" wrongMAG="<<bump_filter_test::wrongMag<<" singletonPairs="<<bump_filter_test::singletonPairs
        <<" actualPipelinePairs="<<bump_filter_test::pipelinePairs<<" originalTypedBoundsUnchanged=1 GLSceneImageUploadsToNative=0"<<std::endl; return 0;
}
