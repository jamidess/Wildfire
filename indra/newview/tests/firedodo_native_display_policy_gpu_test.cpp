// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Independent display-policy proof uses the unchanged stock GL fragment mains.
// ExposureMap is explicitly white1: automatic exposure/history is not tested.
// Both APIs consume identical half-representable 16x16 inputs at equal extent.
#define main displayPolicyStockHarnessMain
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_gl_glow_linked_test.cpp"
#pragma warning(pop)
#undef main
#define main displayPolicyNativeHarnessMain
#pragma warning(push)
// The reused GL callback named debug is unrelated to the old fixture's local.
#pragma warning(disable:4459 4716)
#include "firedodo_native_legacy_alpha_test.cpp"
#pragma warning(pop)
#undef main
#include "../firedodo_native_bloom_scene.h"
#include <cstdio>
#include <limits>

namespace display_policy_test
{
using Pixels=std::array<V4,extent*extent>;
using BytePixel=std::array<unsigned char,4>;
using Bytes=std::array<BytePixel,extent*extent>;
using D3=std::array<double,3>;
static ID3D12InfoQueue* info=nullptr;
static std::vector<std::pair<UINT64,UINT64>> oldSamplerRanges,oldClearRanges;
struct Scope {
    std::vector<std::pair<UINT64,UINT64>>& ranges; UINT64 begin;
    explicit Scope(std::vector<std::pair<UINT64,UINT64>>& r):ranges(r),begin(info->GetNumStoredMessages()) {}
    ~Scope() { ranges.emplace_back(begin,info->GetNumStoredMessages()); }
};
double clamp(double v) { return std::max(0.,std::min(1.,v)); }
double encode(double v) {
    v=clamp(v); return v<.0031308?12.92*v:1.055*std::pow(v,1./2.4)-.055;
}
D3 oldNeutralWithoutOffset(D3 value) {
    const double peak=std::max({value[0],value[1],value[2]});
    if(peak>=.76) {
        const double next=1-.24*.24/(peak+.24-.76);
        const double weight=1-1/(.15*(peak-next)+1);
        for(auto& lane:value) lane=lane*(next/peak)*(1-weight)+next*weight;
    }
    for(auto& lane:value) lane=encode(lane); return value;
}
Pixels ramp() {
    constexpr float levels[]={.0009765625f,.00390625f,.015625f,.03125f,.0625f,.125f,.25f,.5f,.75f,1,1.5f,2,4,8};
    Pixels image{};
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        image[y*extent+x]={{levels[(x+y*3)%14],levels[(x*3+y+2)%14],levels[(x+5*y+5)%14],
            ((x+y)&1)?.125f:.25f}};
    }
    return image;
}
Pixels flat(V4 value) { Pixels image{}; for(auto& pixel:image) pixel=value; return image; }
struct GlResult { Pixels values{}; Bytes bytes{}; };
enum class GlRoute { Active, HdrOff, ModernNoPost, LegacyNoPost, LegacyHdrOff };

struct StockDisplay
{
    Api& api; std::array<GLuint,5> programs{}; GLuint extract=0,blur=0;
    GLuint source=0,exposureImage=0,output32=0,output8=0,tone16=0,fbo=0,vao=0,vbo=0;
    std::array<GLuint,3> glow{};
    explicit StockDisplay(Api& a):api(a) {
        for(unsigned route=0;route<programs.size();++route) {
            const auto kind=static_cast<GlRoute>(route);
            const bool gammaOnly=kind==GlRoute::HdrOff||kind==GlRoute::LegacyHdrOff;
            std::string permutation="#define GAMMA_CORRECT 1\n";
            if(kind==GlRoute::ModernNoPost||kind==GlRoute::LegacyNoPost) permutation+="#define NO_POST 1\n";
            if(kind==GlRoute::LegacyNoPost||kind==GlRoute::LegacyHdrOff) permutation+="#define LEGACY_GAMMA 1\n";
            programs[route]=api.glCreateProgram();
            api.attach(programs[route],GL_VERTEX_SHADER,"class1/deferred/postDeferredNoTCV.glsl",permutation);
            api.attach(programs[route],GL_FRAGMENT_SHADER,"class1/environment/srgbF.glsl",permutation);
            if(!gammaOnly) api.attach(programs[route],GL_FRAGMENT_SHADER,"class1/deferred/tonemapUtilF.glsl",permutation);
            api.attach(programs[route],GL_FRAGMENT_SHADER,gammaOnly?
                "class1/deferred/postDeferredGammaCorrect.glsl":"class1/deferred/postDeferredTonemap.glsl",permutation);
            link(programs[route],"actual stock display main/providers");
        }
        extract=api.glCreateProgram();
        api.attach(extract,GL_VERTEX_SHADER,"class1/effects/glowExtractV.glsl","");
        api.attach(extract,GL_FRAGMENT_SHADER,"class1/effects/glowExtractF.glsl","#define HAS_NOISE 0\n");
        link(extract,"actual stock no-noise glow extraction");
        blur=api.glCreateProgram();
        api.attach(blur,GL_VERTEX_SHADER,"class1/effects/glowV.glsl","");
        api.attach(blur,GL_FRAGMENT_SHADER,"class1/effects/glowF.glsl","");
        link(blur,"actual stock glow blur");
        api.glGenFramebuffers(1,&fbo); api.glGenVertexArrays(1,&vao); api.glBindVertexArray(vao);
        api.glGenBuffers(1,&vbo); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const float positions[]={-1,-1,0,3,-1,0,-1,3,0};
        api.glBufferData(GL_ARRAY_BUFFER,sizeof(positions),positions,GL_STATIC_DRAW);
        source=image(GL_RGBA16F,extent,extent); output32=image(GL_RGBA32F,extent,extent);
        output8=image(GL_RGBA8,extent,extent); tone16=image(GL_RGBA16F,extent,extent);
        exposureImage=image(GL_R32F,1,1); api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,exposureImage);
        const float white=1; glTexSubImage2D(GL_TEXTURE_2D,0,0,0,1,1,GL_RED,GL_FLOAT,&white);
        for(auto& textureName:glow) textureName=image(GL_RGBA8,512,extent);
        api.glClipControl(GL_LOWER_LEFT,GL_NEGATIVE_ONE_TO_ONE);
        glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_DITHER);
        glDisable(GL_FRAMEBUFFER_SRGB); glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE); glPixelStorei(GL_PACK_ALIGNMENT,1); glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        require(glGetError()==GL_NO_ERROR,"stock display owned context setup");
    }
    void link(GLuint program,const char* message) {
        api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,message);
    }
    GLuint image(GLint format,unsigned width,unsigned height) {
        GLuint name=0; glGenTextures(1,&name); api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,name);
        glTexImage2D(GL_TEXTURE_2D,0,format,static_cast<GLsizei>(width),static_cast<GLsizei>(height),0,GL_RGBA,GL_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        return name;
    }
    void bindTarget(GLuint target,unsigned width=extent,unsigned height=extent) {
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"owned stock display target");
        glViewport(0,0,static_cast<GLsizei>(width),static_cast<GLsizei>(height));
    }
    void position(GLuint program) {
        api.glUseProgram(program); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint attribute=api.glGetAttribLocation(program,"position"); require(attribute>=0,"stock fullscreen position");
        api.glVertexAttribPointer(static_cast<GLuint>(attribute),3,GL_FLOAT,GL_FALSE,0,nullptr);
        api.glEnableVertexAttribArray(static_cast<GLuint>(attribute));
    }
    void upload(const Pixels& pixels) {
        Pixels bottom{};
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) bottom[(extent-1-y)*extent+x]=pixels[y*extent+x];
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,source);
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,extent,extent,GL_RGBA,GL_FLOAT,bottom.data());
    }
    void toneDraw(const SdrToneMapConfig& tone,GlRoute route,GLuint target) {
        const auto program=programs[static_cast<unsigned>(route)]; position(program); bindTarget(target);
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,source);
        const auto diffuse=api.glGetUniformLocation(program,"diffuseRect"); require(diffuse>=0,"stock display source sampler");
        api.glUniform1i(diffuse,0); api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,exposureImage);
        const auto exposureMap=api.glGetUniformLocation(program,"exposureMap");
        if(route==GlRoute::Active) require(exposureMap>=0,"active stock exposure sampler");
        if(exposureMap>=0) api.glUniform1i(exposureMap,1);
        const auto setFloat=[&](const char* name,float value) { const GLint location=api.glGetUniformLocation(program,name); if(location>=0) api.glUniform1f(location,value); };
        setFloat("exposure",tone.manualExposure); setFloat("tonemap_mix",tone.tonemapMix); setFloat("gamma",tone.legacyGamma);
        const GLint type=api.glGetUniformLocation(program,"tonemap_type");
        if(type>=0) api.glUniform1i(type,tone.transfer==SdrTransfer::PbrNeutralSrgb?0:1);
        glDisable(GL_BLEND); glDrawArrays(GL_TRIANGLES,0,3);
    }
    GlResult draw(const Pixels& pixels,const SdrToneMapConfig& tone,GlRoute route) {
        upload(pixels); toneDraw(tone,route,output32);
        Pixels floatBottom{}; glReadPixels(0,0,extent,extent,GL_RGBA,GL_FLOAT,floatBottom.data());
        toneDraw(tone,route,output8); Bytes byteBottom{}; glReadPixels(0,0,extent,extent,GL_RGBA,GL_UNSIGNED_BYTE,byteBottom.data());
        GlResult result;
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            result.values[y*extent+x]=floatBottom[(extent-1-y)*extent+x];
            result.bytes[y*extent+x]=byteBottom[(extent-1-y)*extent+x];
        }
        require(glGetError()==GL_NO_ERROR&&debugErrors==0,"actual stock display draw/readback debug clean"); return result;
    }
    std::vector<BytePixel> bloom(const Pixels& pixels,const SdrToneMapConfig& tone,GlRoute route) {
        upload(pixels); toneDraw(tone,route,tone16); position(extract); bindTarget(glow[0],512,extent);
        api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,tone16);
        api.glUniform1i(api.glGetUniformLocation(extract,"diffuseMap"),0);
        api.glUniform1f(api.glGetUniformLocation(extract,"minLuminance"),9999);
        api.glUniform1f(api.glGetUniformLocation(extract,"maxExtractAlpha"),.25f);
        api.glUniform1f(api.glGetUniformLocation(extract,"warmthAmount"),0);
        const float lum[]={1,0,0},warm[]={1,.5f,.7f};
        api.glUniform3fv(api.glGetUniformLocation(extract,"lumWeights"),1,lum);
        api.glUniform3fv(api.glGetUniformLocation(extract,"warmthWeights"),1,warm);
        glEnable(GL_BLEND); api.glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE,GL_SRC_ALPHA,GL_ONE);
        glClearColor(0,0,0,0); glClear(GL_COLOR_BUFFER_BIT); glDrawArrays(GL_TRIANGLES,0,3); glDisable(GL_BLEND);
        const auto uniform2f=entry<PFNGLUNIFORM2FPROC>("glUniform2f");
        for(unsigned pass=0;pass<2;++pass) {
            position(blur); bindTarget(glow[pass+1],512,extent);
            api.glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,glow[pass]);
            api.glUniform1i(api.glGetUniformLocation(blur,"diffuseMap"),0);
            api.glUniform1f(api.glGetUniformLocation(blur,"glowStrength"),.325f);
            uniform2f(api.glGetUniformLocation(blur,"glowDelta"),0,0); glDrawArrays(GL_TRIANGLES,0,3);
        }
        std::vector<BytePixel> bottom(512*extent),top(bottom.size());
        glReadPixels(0,0,512,extent,GL_RGBA,GL_UNSIGNED_BYTE,bottom.data());
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<512;++x) top[y*512+x]=bottom[(extent-1-y)*512+x];
        require(glGetError()==GL_NO_ERROR&&debugErrors==0,"actual stock shared-policy tone/extract/blur debug clean"); return top;
    }
    ~StockDisplay() {
        api.glUseProgram(0); api.glBindFramebuffer(GL_FRAMEBUFFER,0); api.glBindVertexArray(0);
        for(auto program:programs) api.glDeleteProgram(program); api.glDeleteProgram(extract); api.glDeleteProgram(blur);
        api.glDeleteFramebuffers(1,&fbo); api.glDeleteBuffers(1,&vbo); api.glDeleteVertexArrays(1,&vao);
        const GLuint images[]={source,exposureImage,output32,output8,tone16}; glDeleteTextures(5,images); glDeleteTextures(3,glow.data());
    }
};

struct NativeResult { Pixels pixels{}; std::vector<V4> bloom; };
NativeResult nativeDraw(ID3D12Device* device,ID3D12CommandQueue* queue,const Pixels& sourcePixels,
    SdrToneMapConfig tone,bool withBloom=false) {
    Target target; target.create(device); CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native display source commands");
    { Scope scope(oldClearRanges); target.clear(commands.list(),{{0,0,0,0}},false);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
            const D3D12_RECT rect={LONG(x),LONG(y),LONG(x+1),LONG(y+1)};
            commands.list()->ClearRenderTargetView(target.rtv->GetCPUDescriptorHandleForHeapStart(),sourcePixels[y*extent+x].data(),1,&rect);
        }
    }
    BloomSceneRecorder bloomOwner; CloudReadback bloomRead; ID3D12Resource* bloomResource=nullptr;
    if(withBloom) {
        BloomParameters parameters; parameters.noise=false; parameters.resolutionPow=4;
        parameters.iterations=1; parameters.width=0; parameters.strength=.325f;
        { Scope scope(oldSamplerRanges); require(SUCCEEDED(bloomOwner.create(device,801,{extent,extent},parameters,tone)),"shared display policy native Bloom owner"); }
        { Scope scope(oldClearRanges); require(SUCCEEDED(bloomOwner.record(commands.list(),target.color.Get(),target.depth.Get(),extent,extent)),"shared display policy native Bloom recording"); }
        bloomResource=bloomOwner.finalBloom(); require(bloomResource!=nullptr,"actual native Bloom final image");
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={bloomResource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
        commands.list()->ResourceBarrier(1,&barrier);
        require(SUCCEEDED(bloomRead.create(device,bloomResource,512,extent))&&SUCCEEDED(bloomRead.record(commands.list(),bloomResource)),"native Bloom entire image readback");
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); commands.list()->ResourceBarrier(1,&barrier);
    }
    target.forReadback(commands.list()); CloudReadback sourceRead,depthRead;
    require(SUCCEEDED(sourceRead.create(device,target.color.Get(),extent,extent))&&SUCCEEDED(sourceRead.record(commands.list(),target.color.Get()))&&
        SUCCEEDED(depthRead.create(device,target.depth.Get(),extent,extent))&&SUCCEEDED(depthRead.record(commands.list(),target.depth.Get())),"display HDR/depth preservation readback");
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"source/Bloom first fence");
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
        V4 actual{}; float depth=0;
        require(SUCCEEDED(sourceRead.copyRgbaPixel(x,y,actual))&&SUCCEEDED(depthRead.copyR32fPixel(x,y,depth)),"decode preserved display inputs");
        require(actual==sourcePixels[y*extent+x]&&depth==1,"display/Bloom preserves exact source HDR RGBA and D32");
    }
    SdrPresentConsumer consumer;
    { Scope scope(oldSamplerRanges); require(SUCCEEDED(consumer.create(device,{extent,extent},tone)),"native display owner with captured policy"); }
    require(consumer.record(target.color.Get(),nullptr,target.color.Get())==E_INVALIDARG&&consumer.commands()==nullptr,"native display alias rejected before commands with valid retry");
    require(SUCCEEDED(consumer.record(target.color.Get(),nullptr,bloomResource)),"actual native shared-policy display after Bloom");
    ID3D12CommandList* lists[]={consumer.commands()}; queue->ExecuteCommandLists(1,lists);
    CloudCommandContext terminal; CloudReadback resultRead;
    require(SUCCEEDED(terminal.create(device,queue))&&SUCCEEDED(terminal.begin())&&
        SUCCEEDED(resultRead.create(device,consumer.target(),extent,extent))&&SUCCEEDED(resultRead.record(terminal.list(),consumer.target())),"native final display readback list");
    require(SUCCEEDED(terminal.submit())&&SUCCEEDED(terminal.wait(30000)),"display final consumer fence before input/owner destruction");
    NativeResult result;
    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x)
        require(SUCCEEDED(resultRead.copyRgbaPixel(x,y,result.pixels[y*extent+x])),"decode native SDR bytes");
    if(withBloom) {
        result.bloom.resize(512*extent);
        for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<512;++x)
            require(SUCCEEDED(bloomRead.copyRgbaPixel(x,y,result.bloom[y*512+x])),"decode full native Bloom bytes");
    } else {
        CloudSdrReadbackStats stats;
        require(SUCCEEDED(CloudReadback::inspectSdrToneMap(sourceRead,resultRead,stats,tone))&&stats.valid()&&stats.pixels==extent*extent,
            "corrected separate CPU display readback oracle accepts actual complete native result");
    }
    return result;
}
void compare(const Pixels& native,const GlResult& stock,const char* label) {
    // Both targets quantize to UNORM8. One code permits different final ties
    // and stock srgbF's literal .41666 versus native exact 1/2.4 exponent.
    for(std::size_t i=0;i<native.size();++i) for(unsigned c=0;c<4;++c) {
        const int actual=static_cast<int>(std::nearbyint(native[i][c]*255));
        const int expected=c==3?255:stock.bytes[i][c];
        if(std::abs(actual-expected)>1) std::cerr<<label<<" pixel="<<i%extent<<","<<i/extent<<" lane="<<c<<" actual="<<actual<<" stock="<<expected<<std::endl;
        require(std::isfinite(native[i][c])&&std::abs(actual-expected)<=1,"unchanged stock GL versus actual native full-image UNORM parity");
    }
}
unsigned differences(const GlResult& a,const GlResult& b) {
    unsigned count=0; for(std::size_t i=0;i<a.bytes.size();++i) for(unsigned c=0;c<3;++c)
        count+=std::abs(int(a.bytes[i][c])-int(b.bytes[i][c]))>2; return count;
}
void activeCases(StockDisplay& gl,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pixels=ramp(); unsigned unityWrong=0,mixWrong=0,doubleWrong=0,neutralWrong=0;
    for(auto transfer:{SdrTransfer::PbrNeutralSrgb,SdrTransfer::AcesHillSrgb})
    for(float exposure:{.5f,1.f,4.f}) for(float mixture:{0.f,.7f,1.f}) {
        SdrToneMapConfig tone; tone.transfer=transfer; tone.manualExposure=exposure; tone.tonemapMix=mixture;
        const auto stock=gl.draw(pixels,tone,GlRoute::Active); const auto actual=nativeDraw(device,queue,pixels,tone);
        compare(actual.pixels,stock,"active tone exposure/mix");
        if(exposure!=1) {
            auto old=tone; old.manualExposure=1; unityWrong+=differences(stock,gl.draw(pixels,old,GlRoute::Active));
            old=tone; old.manualExposure*=exposure; doubleWrong+=differences(stock,gl.draw(pixels,old,GlRoute::Active));
        }
        if(mixture!=1) { auto old=tone; old.tonemapMix=1; mixWrong+=differences(stock,gl.draw(pixels,old,GlRoute::Active)); }
        if(transfer==SdrTransfer::PbrNeutralSrgb&&mixture==1) for(std::size_t i=0;i<pixels.size();++i) {
            D3 exposed{}; for(unsigned c=0;c<3;++c) exposed[c]=pixels[i][c]*exposure;
            const auto old=oldNeutralWithoutOffset(exposed);
            for(unsigned c=0;c<3;++c) neutralWrong+=std::abs(std::nearbyint(old[c]*255)-stock.bytes[i][c])>2;
        }
        std::cout<<"[PASS] Stock GL active "<<(transfer==SdrTransfer::PbrNeutralSrgb?"Neutral":"ACES")
            <<" manualExposure="<<exposure<<" mix="<<mixture<<" exposureMap=white1, full 16x16 image"<<std::endl;
    }
    require(unityWrong&&mixWrong&&doubleWrong&&neutralWrong,"linked stock controls decisively reject old unity exposure/full mix/double exposure/missing Neutral black offset");
    std::cout<<"[PASS] Distinct wrong-policy channel controls: unity="<<unityWrong<<", fullMix="<<mixWrong
        <<", doubledExposure="<<doubleWrong<<", omittedNeutralOffset="<<neutralWrong<<std::endl;
}
void bypassCases(StockDisplay& gl,ID3D12Device* device,ID3D12CommandQueue* queue) {
    const auto pixels=ramp(); unsigned forcedToneWrong=0,legacyExponentWrong=0;
    for(auto route:{GlRoute::HdrOff,GlRoute::ModernNoPost,GlRoute::LegacyNoPost,GlRoute::LegacyHdrOff}) {
        const bool legacy=route==GlRoute::LegacyNoPost||route==GlRoute::LegacyHdrOff;
        SdrToneMapConfig tone; tone.transfer=legacy?SdrTransfer::ViewerLegacyNoPost:SdrTransfer::LinearSrgb;
        tone.manualExposure=4; tone.tonemapMix=.7f; tone.legacyGamma=1.7f;
        const auto stock=gl.draw(pixels,tone,route); const auto actual=nativeDraw(device,queue,pixels,tone);
        compare(actual.pixels,stock,"actual HDR-off/NO_POST main");
        auto ignored=tone; ignored.manualExposure=.5f; ignored.tonemapMix=0;
        const auto control=gl.draw(pixels,ignored,route);
        require(stock.bytes==control.bytes,"actual HDR-off and NO_POST main bypass optimized exposure/mix entirely");
        const auto ignoredNative=nativeDraw(device,queue,pixels,ignored);
        require(actual.pixels==ignoredNative.pixels,"native HDR-off/NO_POST exposure/mix controls are inactive exactly");
        auto wrong=tone; wrong.transfer=SdrTransfer::AcesHillSrgb;
        forcedToneWrong+=differences(stock,gl.draw(pixels,wrong,GlRoute::Active));
        if(legacy) {
            const auto modern=gl.draw(pixels,tone,GlRoute::ModernNoPost); legacyExponentWrong+=differences(stock,modern);
        }
        std::cout<<"[PASS] Actual stock display bypass route="<<unsigned(route)<<" legacy="<<legacy<<", exposure/mix ignored, full 16x16 image"<<std::endl;
    }
    require(forcedToneWrong&&legacyExponentWrong,"HDR-off forced tone and omitted legacy exponent negative controls are nonvacuous");
    std::cout<<"[PASS] Bypass negatives: forcedTone="<<forcedToneWrong<<", omittedLegacyGamma="<<legacyExponentWrong<<std::endl;
}
void endpointCases(StockDisplay& gl,ID3D12Device* device,ID3D12CommandQueue* queue) {
    auto pixels=ramp();
    for(std::size_t i=0;i<pixels.size();++i) {
        if(i%3==0) pixels[i]={{65504.f,.125f,16.f,.25f}};
        else if(i%3==1) pixels[i]={{2048.f,65504.f,.00390625f,.125f}};
        else pixels[i]={{32752.f,8192.f,65504.f,.25f}};
    }
    for(auto transfer:{SdrTransfer::PbrNeutralSrgb,SdrTransfer::AcesHillSrgb}) for(float mixture:{0.f,1.f}) {
        SdrToneMapConfig tone; tone.transfer=transfer; tone.manualExposure=4; tone.tonemapMix=mixture;
        const auto stock=gl.draw(pixels,tone,GlRoute::Active);
        compare(nativeDraw(device,queue,pixels,tone).pixels,stock,"maximum finite half-HDR mix endpoint");
    }
    std::cout<<"[PASS] Maximum finite half-HDR 65504 and asymmetric colors, exposure4, both curves/mix endpoints vs unchanged GL"<<std::endl;
}
void bloomCases(StockDisplay& gl,ID3D12Device* device,ID3D12CommandQueue* queue) {
    unsigned beforeToneWrong=0,unityBloomWrong=0;
    for(auto transfer:{SdrTransfer::AcesHillSrgb,SdrTransfer::PbrNeutralSrgb,SdrTransfer::LinearSrgb,SdrTransfer::ViewerLegacyNoPost}) {
        SdrToneMapConfig tone; tone.transfer=transfer; tone.manualExposure=transfer==SdrTransfer::PbrNeutralSrgb?.5f:4.f;
        tone.tonemapMix=.7f; tone.legacyGamma=1.7f;
        const auto route=transfer==SdrTransfer::LinearSrgb?GlRoute::ModernNoPost:
            transfer==SdrTransfer::ViewerLegacyNoPost?GlRoute::LegacyNoPost:GlRoute::Active;
        const auto pixels=flat({{.0625f,.1875f,.4375f,.125f}});
        const auto stock=gl.draw(pixels,tone,route); const auto stockBloom=gl.bloom(pixels,tone,route);
        const auto actual=nativeDraw(device,queue,pixels,tone,true);
        require(actual.bloom.size()==stockBloom.size(),"matching actual native/stock reduced Bloom extents");
        for(std::size_t i=0;i<actual.bloom.size();++i) for(unsigned c=0;c<4;++c) {
            const int code=static_cast<int>(std::nearbyint(actual.bloom[i][c]*255));
            require(std::isfinite(actual.bloom[i][c])&&std::abs(code-int(stockBloom[i][c]))<=1,
                "actual stock GL tone-half/extract/blur and native Bloom share exposure/mix full-image bytes");
        }
        const auto bloomPixel=actual.bloom.front();
        for(std::size_t i=0;i<actual.pixels.size();++i) for(unsigned c=0;c<4;++c) {
            const int expected=c==3?255:static_cast<int>(std::nearbyint(clamp(double(stock.values[i][c])+bloomPixel[c])*255));
            const int code=static_cast<int>(std::nearbyint(actual.pixels[i][c]*255));
            require(std::abs(code-expected)<=1,"native final presentation adds actual owned Bloom after stock tone/sRGB before UNORM");
        }
        auto before=pixels; for(auto& pixel:before) for(unsigned c=0;c<3;++c) pixel[c]+=bloomPixel[c];
        const auto wrong=gl.draw(before,tone,route);
        for(std::size_t i=0;i<actual.pixels.size();++i) for(unsigned c=0;c<3;++c)
            beforeToneWrong+=std::abs(std::nearbyint(actual.pixels[i][c]*255)-wrong.bytes[i][c])>2;
        if(route==GlRoute::Active) {
            auto unity=tone; unity.manualExposure=1; unity.tonemapMix=1;
            const auto old=gl.bloom(pixels,unity,route);
            for(std::size_t i=0;i<old.size();++i) for(unsigned c=0;c<3;++c) unityBloomWrong+=std::abs(int(old[i][c])-int(stockBloom[i][c]))>2;
        }
        std::cout<<"[PASS] Stock GL/native Bloom shared display policy transfer="<<unsigned(transfer)
            <<", final addition after transfer, all 512x16 Bloom pixels + 16x16 presentation"<<std::endl;
    }
    require(beforeToneWrong&&unityBloomWrong,"Bloom-before-tone and stale-unity Bloom packet controls decisively differ");
    std::cout<<"[PASS] Bloom wrong-order channels="<<beforeToneWrong<<", stale-unity packet channels="<<unityBloomWrong<<std::endl;
}
void admission(ID3D12Device* device) {
    static_assert(static_cast<unsigned>(SdrTransfer::AcesHillSrgb)==4&&static_cast<unsigned>(SdrTransfer::LinearSrgb)==5,"appended transfer keeps old indices");
    SdrPresentConsumer consumer; BloomSceneRecorder bloom; BloomParameters parameters; parameters.noise=false;
    SdrToneMapConfig tone;
    for(float invalid:{.49f,4.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        tone.manualExposure=invalid;
        require(!tone.valid()&&consumer.create(device,{extent,extent},tone)==E_INVALIDARG&&consumer.target()==nullptr&&
            bloom.create(device,801,{extent,extent},parameters,tone)==E_INVALIDARG&&!bloom.ready(),"invalid exposure fails both owners before allocation with retry");
    }
    tone.manualExposure=1;
    for(float invalid:{-.01f,1.01f,std::numeric_limits<float>::quiet_NaN()}) {
        tone.tonemapMix=invalid;
        require(!tone.valid()&&consumer.create(device,{extent,extent},tone)==E_INVALIDARG&&consumer.target()==nullptr&&
            bloom.create(device,801,{extent,extent},parameters,tone)==E_INVALIDARG&&!bloom.ready(),"invalid mix fails both owners before allocation with retry");
    }
    tone.tonemapMix=.7f; tone.manualExposure=4;
    { Scope scope(oldSamplerRanges); require(SUCCEEDED(consumer.create(device,{extent,extent},tone))&&
        SUCCEEDED(bloom.create(device,801,{extent,extent},parameters,tone))&&bloom.ready(),"valid display/Bloom retry after all packet admission failures"); }
    std::cout<<"[PASS] Appended display policy ABI/defaults and atomic exposure/mix admission/retry for both owners"<<std::endl;
}
void debugCheck() {
    const auto inside=[](UINT64 n,const std::vector<std::pair<UINT64,UINT64>>& ranges) {
        for(const auto& range:ranges) if(n>=range.first&&n<range.second) return true; return false;
    };
    constexpr const char* pointWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    constexpr const char* linearWarning="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    unsigned samplerCount=0,clearCount=0;
    for(UINT64 i=0;i<info->GetNumStoredMessages();++i) {
        SIZE_T size=0; require(SUCCEEDED(info->GetMessage(i,nullptr,&size)),"display diagnostic size");
        std::vector<unsigned char> data(size); auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"display diagnostic read");
        if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"display errors/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            if(inside(i,oldSamplerRanges)&&message->ID==static_cast<D3D12_MESSAGE_ID>(1361)&&
                (!std::strcmp(message->pDescription,linearWarning)||!std::strcmp(message->pDescription,pointWarning))) ++samplerCount;
            else if(inside(i,oldClearRanges)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||
                message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clearCount;
            else { std::cerr<<"ID="<<unsigned(message->ID)<<" "<<message->pDescription<<std::endl; require(false,"new/unclassified display warning"); }
        }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0&&glGetError()==GL_NO_ERROR&&debugErrors==0,"no discarded D3D12 diagnostics or GL errors");
    std::cout<<"[PASS] Display GL+D3D12 debug: new/unclassified warnings=0, errors/corruption=0, discarded=0; exact scoped old sampler="
        <<samplerCount<<", old clear="<<clearCount<<std::endl;
}
}

int main() {
    SYSTEMTIME stamp={}; GetSystemTime(&stamp);
    std::printf("[RUN] Display policy GPU start UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    Context context; Api api;
    Com<ID3D12Debug> d3dDebug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d3dDebug))),"D3D12 display debug layer"); d3dDebug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"display DXGI factory");
    for(UINT i=0;factory->EnumAdapterByGpuPreference(i,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++i) {
        DXGI_ADAPTER_DESC1 description={}; require(SUCCEEDED(adapter->GetDesc1(&description)),"display GPU description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual display hardware GPU"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages))&&SUCCEEDED(messages->SetMessageCountLimit(16384)),"display D3D12 info queue retains every scoped source-clear diagnostic");
    display_policy_test::info=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc={}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"display direct queue");
    {
        display_policy_test::StockDisplay stock(api);
        display_policy_test::admission(device.Get());
        display_policy_test::activeCases(stock,device.Get(),queue.Get());
        display_policy_test::bypassCases(stock,device.Get(),queue.Get());
        display_policy_test::endpointCases(stock,device.Get(),queue.Get());
        display_policy_test::bloomCases(stock,device.Get(),queue.Get());
    }
    display_policy_test::debugCheck();
    GetSystemTime(&stamp);
    std::printf("[RUN] Display policy GPU end UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    std::cout<<"[PASS] Bounded native display policy matches unchanged stock GL mains with exposureMap=white1; no automatic exposure/history claim"<<std::endl;
    return 0;
}
