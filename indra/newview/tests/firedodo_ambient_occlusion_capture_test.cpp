// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_ambient_occlusion_capture.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
struct AoUniform
{
    std::string name;
    unsigned type=0;
    int size=1,location=0;
    std::vector<float> values;
    int integer=0;
};
struct AoTexture
{
    int name=0,width=64,height=32,format=0x805b;
    int minFilter=0x2600,magFilter=0x2600,s=0x812f,t=0x812f,base=0,compare=0,sampler=0;
    std::array<int,4> swizzle{{0x1903,0x1904,0x1905,0x1906}};
    float bias=0,minLod=-1000,maxLod=1000,anisotropy=1;
};
struct AoApiFixture
{
    int program=7,linked=1,active=0x84c9;
    std::array<int,4> viewport{{0,0,64,32}},scissor{{0,0,64,32}};
    std::array<int,2> polygon{{0x1b02,0x1b02}};
    std::array<double,2> range{{0,1}};
    std::array<unsigned char,4> colorMask{{1,1,1,1}};
    unsigned char depthWrite=0;
    int depthFunction=0x0207,cullFace=0x0405,frontFace=0x0901;
    int clipOrigin=0x8ca1,clipDepth=0x935e;
    unsigned error=0;
    int queries=0,floatReads=0,intReads=0,selectorWrites=0,failQuery=-1;
    std::set<unsigned> enabled{0x0b71,0x0b44};
    std::vector<AoUniform> uniforms;
    std::map<int,AoTexture> textures;
    std::map<std::string,int> nameQueries;
    void query() { if(++queries==failQuery) error=0x0502; }
};
AoApiFixture* aoFixture=nullptr;
void aoInteger(unsigned field,int* output)
{
    auto& fixture=*aoFixture; fixture.query();
    switch(field) {
    case 0x8b8d:*output=fixture.program;break;
    case 0x0ba2:std::copy(fixture.viewport.begin(),fixture.viewport.end(),output);break;
    case 0x0b40:std::copy(fixture.polygon.begin(),fixture.polygon.end(),output);break;
    case 0x0c10:std::copy(fixture.scissor.begin(),fixture.scissor.end(),output);break;
    case 0x0b74:*output=fixture.depthFunction;break;
    case 0x0b45:*output=fixture.cullFace;break;
    case 0x0b46:*output=fixture.frontFace;break;
    case 0x9126:*output=1;break;
    case 0x935c:*output=fixture.clipOrigin;break;
    case 0x935d:*output=fixture.clipDepth;break;
    case 0x84e0:*output=fixture.active;break;
    case 0x8b4d:*output=16;break;
    case 0x8069:*output=fixture.textures[fixture.active-0x84c0].name;break;
    case 0x8919:*output=fixture.textures[fixture.active-0x84c0].sampler;break;
    default:std::abort();
    }
}
void aoBoolean(unsigned field,unsigned char* output)
{
    aoFixture->query();
    if(field==0x0c23) std::copy(aoFixture->colorMask.begin(),aoFixture->colorMask.end(),output);
    else if(field==0x0b72) *output=aoFixture->depthWrite;
    else std::abort();
}
void aoDouble(unsigned field,double* output)
{
    aoFixture->query(); if(field!=0x0b70) std::abort();
    std::copy(aoFixture->range.begin(),aoFixture->range.end(),output);
}
unsigned char aoEnabled(unsigned field)
{ aoFixture->query(); return aoFixture->enabled.count(field)?1:0; }
void aoProgram(unsigned,unsigned field,int* output)
{ aoFixture->query(); if(field!=0x8b82) std::abort(); *output=aoFixture->linked; }
int aoFind(const std::string& name)
{
    for(std::size_t index=0;index<aoFixture->uniforms.size();++index)
        if(aoFixture->uniforms[index].name==name) return static_cast<int>(index);
    return -1;
}
void aoIndices(unsigned,int count,const char* const* names,unsigned* output)
{
    aoFixture->query();
    for(int index=0;index<count;++index) {
        ++aoFixture->nameQueries[names[index]];
        const int found=aoFind(names[index]);
        output[index]=found<0?0xffffffffu:static_cast<unsigned>(found);
    }
}
void aoMetadata(unsigned,int count,const unsigned* indices,unsigned field,int* output)
{
    aoFixture->query();
    for(int index=0;index<count;++index) {
        const auto& uniform=aoFixture->uniforms[indices[index]];
        if(field==0x8a37) output[index]=static_cast<int>(uniform.type);
        else if(field==0x8a38) output[index]=uniform.size;
        else std::abort();
    }
}
int aoLocation(unsigned,const char* name)
{
    aoFixture->query(); ++aoFixture->nameQueries[name]; const int found=aoFind(name);
    return found<0?-1:aoFixture->uniforms[static_cast<std::size_t>(found)].location;
}
AoUniform& aoAt(int location)
{
    for(auto& uniform:aoFixture->uniforms) if(uniform.location==location) return uniform;
    std::abort();
}
void aoFloatUniform(unsigned,int location,float* output)
{
    aoFixture->query(); ++aoFixture->floatReads;
    const auto& values=aoAt(location).values;
    std::copy(values.begin(),values.end(),output);
}
void aoIntUniform(unsigned,int location,int* output)
{ aoFixture->query(); ++aoFixture->intReads; *output=aoAt(location).integer; }
void aoActive(unsigned value)
{ aoFixture->query(); ++aoFixture->selectorWrites; aoFixture->active=static_cast<int>(value); }
void aoTextureInteger(unsigned,unsigned field,int* output)
{
    aoFixture->query(); const auto& texture=aoFixture->textures[aoFixture->active-0x84c0];
    switch(field) {
    case 0x2801:*output=texture.minFilter;break;
    case 0x2800:*output=texture.magFilter;break;
    case 0x2802:*output=texture.s;break;
    case 0x2803:*output=texture.t;break;
    case 0x813c:*output=texture.base;break;
    case 0x884c:*output=texture.compare;break;
    case 0x8e46:std::copy(texture.swizzle.begin(),texture.swizzle.end(),output);break;
    default:std::abort();
    }
}
void aoTextureFloat(unsigned,unsigned field,float* output)
{
    aoFixture->query(); const auto& texture=aoFixture->textures[aoFixture->active-0x84c0];
    switch(field) {
    case 0x8501:*output=texture.bias;break;
    case 0x813a:*output=texture.minLod;break;
    case 0x813b:*output=texture.maxLod;break;
    case 0x84fe:*output=texture.anisotropy;break;
    default:std::abort();
    }
}
void aoTextureLevel(unsigned,int,unsigned field,int* output)
{
    aoFixture->query(); const auto& texture=aoFixture->textures[aoFixture->active-0x84c0];
    if(field==0x1000) *output=texture.width;
    else if(field==0x1001) *output=texture.height;
    else if(field==0x1003) *output=texture.format;
    else std::abort();
}
unsigned aoError()
{ const unsigned error=aoFixture->error; aoFixture->error=0; return error; }
struct AoApi
{
    decltype(&aoInteger) glGetIntegerv=&aoInteger;
    decltype(&aoBoolean) glGetBooleanv=&aoBoolean;
    decltype(&aoDouble) glGetDoublev=&aoDouble;
    decltype(&aoEnabled) glIsEnabled=&aoEnabled;
    decltype(&aoProgram) glGetProgramiv=&aoProgram;
    decltype(&aoIndices) glGetUniformIndices=&aoIndices;
    decltype(&aoMetadata) glGetActiveUniformsiv=&aoMetadata;
    decltype(&aoLocation) glGetUniformLocation=&aoLocation;
    decltype(&aoFloatUniform) glGetUniformfv=&aoFloatUniform;
    decltype(&aoIntUniform) glGetUniformiv=&aoIntUniform;
    decltype(&aoActive) glActiveTexture=&aoActive;
    decltype(&aoTextureInteger) glGetTexParameteriv=&aoTextureInteger;
    decltype(&aoTextureFloat) glGetTexParameterfv=&aoTextureFloat;
    decltype(&aoTextureLevel) glGetTexLevelParameteriv=&aoTextureLevel;
    decltype(&aoError) glGetError=&aoError;
};
int aoCheckCount=0;
void aoCheck(bool result,const char* message)
{
    ++aoCheckCount;
    if(!result) { std::cerr<<"FAIL "<<message<<'\n'; std::exit(1); }
}
void aoAdd(AoApiFixture& fixture,const char* name,unsigned type,std::vector<float> values,int integer=0,int size=1)
{
    fixture.uniforms.push_back({name,type,size,static_cast<int>(fixture.uniforms.size())+10,std::move(values),integer});
}
std::vector<float> aoGlInverse()
{
    // Independent inverse of off-axis GL perspective: a=2,b=3,c=.25,d=-.2,
    // near=1,far=100. Stored as GL COLUMN-major bytes.
    return {.5f,0,0,0, 0,1.f/3.f,0,0, 0,0,0,-99.f/200.f, .125f,-.2f/3.f,-1,101.f/200.f};
}
AoApiFixture aoMake(bool gtao)
{
    AoApiFixture fixture;
    aoAdd(fixture,"use_gtao",0x1404,{},gtao?1:0);
    aoAdd(fixture,"inv_proj",0x8b5c,aoGlInverse());
    aoAdd(fixture,"screen_res",0x8b50,{64,32});
    aoAdd(fixture,"ssao_factor",0x1406,{1.75f});
    aoAdd(fixture,"depthMap",0x8b5e,{},1);
    aoAdd(fixture,"normalMap",0x8b5e,{},2);
    if(gtao) {
        aoAdd(fixture,"projection_matrix",0x8b5c,{2,0,0,0,0,3,0,0,.25f,-.2f,-101.f/99.f,-1,0,0,-200.f/99.f,0});
        aoAdd(fixture,"gtao_radius",0x1406,{2.4f});
    } else {
        aoAdd(fixture,"ssao_radius",0x1406,{2.5f});
        aoAdd(fixture,"ssao_max_radius",0x1406,{16.f});
        aoAdd(fixture,"ssao_factor_inv",0x1406,{1.f/1.75f});
        aoAdd(fixture,"noiseMap",0x8b5e,{},3);
    }
    fixture.textures[1].name=51; fixture.textures[1].format=0x81a6;
    fixture.textures[1].s=fixture.textures[1].t=0x2901; // fresh stock depth target
    fixture.textures[2].name=52;
    auto& noise=fixture.textures[3]; noise.name=55; noise.width=noise.height=128;
    noise.format=0x881b; noise.s=noise.t=0x2901;
    return fixture;
}
AoApiFixture aoBlur(unsigned phase)
{
    AoApiFixture fixture;
    aoAdd(fixture,"inv_proj",0x8b5c,aoGlInverse());
    aoAdd(fixture,"screen_res",0x8b50,{64,32});
    aoAdd(fixture,"delta",0x8b50,{phase==0?1.f:0.f,phase==0?0.f:1.f});
    aoAdd(fixture,"dist_factor",0x1406,{.01f+float(phase)*.005f});
    aoAdd(fixture,"kern_scale",0x1406,{1.5f+float(phase)});
    aoAdd(fixture,"kern[0]",0x8b51,{1,2,0},0,4);
    aoAdd(fixture,"kern[1]",0x8b51,{.8f,1.6f,1});
    aoAdd(fixture,"kern[2]",0x8b51,{.4f,.7f,2});
    aoAdd(fixture,"kern[3]",0x8b51,{.1f,.3f,3});
    aoAdd(fixture,"depthMap",0x8b5e,{},1);
    aoAdd(fixture,"normalMap",0x8b5e,{},2);
    aoAdd(fixture,"lightMap",0x8b5e,{},3);
    fixture.textures[1].name=51; fixture.textures[1].format=0x81a6;
    fixture.textures[1].s=0x2901; fixture.textures[1].t=phase==0?0x2901:0x8370;
    fixture.textures[2].name=52; fixture.textures[3].name=56; fixture.textures[3].format=0x881a;
    fixture.textures[3].s=phase==0?0x8370:0x812f; fixture.textures[3].t=0x8370;
    return fixture;
}
bool aoCapture(AoApiFixture& fixture,firedodo_native::AmbientOcclusionParameters& output,
    firedodo_native::AmbientOcclusionNoiseBinding& noise,std::string& diagnostic)
{
    aoFixture=&fixture; AoApi api;
    return firedodo_native::captureAmbientOcclusionParameters(api,7,23,{64,32},true,true,output,noise,diagnostic,true,true);
}
bool aoCaptureBlur(AoApiFixture& fixture,unsigned phase,firedodo_native::AmbientOcclusionBlurParameters& output,std::string& diagnostic)
{
    aoFixture=&fixture; AoApi api;
    return firedodo_native::captureAmbientOcclusionBlur(api,7,23,{64,32},phase,output,diagnostic,true,true);
}
AoUniform& aoNamed(AoApiFixture& fixture,const char* name)
{ for(auto& uniform:fixture.uniforms) if(uniform.name==name) return uniform; std::abort(); }
void aoPositive()
{
    using namespace firedodo_native;
    auto gtao=aoMake(true); AmbientOcclusionParameters packet; AmbientOcclusionNoiseBinding noise; std::string diagnostic;
    aoCheck(aoCapture(gtao,packet,noise,diagnostic),"GTAO actual typed packet");
    aoCheck(packet.validAo() && !packet.valid() && packet.useGtao && packet.gtaoRadius==2.4f && packet.projectionScaleX==2,
        "AO scalar readiness distinct from final two-phase readiness");
    aoCheck(packet.depthWrapU==SkyTextureWrap::Repeat && packet.depthWrapV==SkyTextureWrap::Repeat,
        "actual fresh depth target Repeat metadata retained");
    aoCheck(noise.texture==0 && gtao.nameQueries["noiseMap"]==0 && gtao.nameQueries["ssao_radius"]==0 &&
        gtao.nameQueries["ssao_factor_inv"]==0,"GTAO does not require inactive SSAO uniforms or noise");
    aoCheck(gtao.active==0x84c9 && gtao.selectorWrites==4,"GTAO active selector restored");
    // Reconstruct physical near/mid/far points from original GL projection;
    // expected positions do not use the helper's matrix conversion.
    for(float distance:{1.f,12.f,80.f}) {
        const double eye[4]={.4,-.7,-double(distance),1};
        const double clipX=2*eye[0]+.25*eye[2],clipY=3*eye[1]-.2*eye[2];
        const double clipZ=-101.0/99.0*eye[2]-200.0/99.0,clipW=-eye[2];
        const double ndc[4]={clipX/clipW,clipY/clipW,.5*(clipZ/clipW+1),1};
        double reconstructed[4]={};
        for(unsigned component=0;component<4;++component)
            for(unsigned row=0;row<4;++row) reconstructed[component]+=ndc[row]*packet.inverseProjection[row*4+component];
        bool correct=true;
        for(unsigned component=0;component<3;++component)
            correct=correct && std::abs(reconstructed[component]/reconstructed[3]-eye[component])<.002;
        aoCheck(correct,"independent perspective native-depth eye reconstruction");
    }
    auto horizontal=aoBlur(0),vertical=aoBlur(1);
    aoCheck(aoCaptureBlur(horizontal,0,packet.blur[0],diagnostic),"horizontal four-element blur capture");
    aoCheck(aoCaptureBlur(vertical,1,packet.blur[1],diagnostic),"vertical four-element blur capture");
    aoCheck(packet.valid() && packet.blur[0].kernel[3]==std::array<float,3>{{.1f,.3f,3}} &&
        packet.blur[0].distFactor!=packet.blur[1].distFactor && packet.blur[0].kernScale!=packet.blur[1].kernScale,
        "separate blur phase ownership and actual array element reads");
    aoCheck(packet.blur[0].depthWrapU==SkyTextureWrap::Repeat && packet.blur[0].depthWrapV==SkyTextureWrap::Repeat &&
        packet.blur[0].lightWrapU==SkyTextureWrap::Mirror && packet.blur[0].lightWrapV==SkyTextureWrap::Mirror &&
        packet.blur[1].depthWrapU==SkyTextureWrap::Repeat && packet.blur[1].depthWrapV==SkyTextureWrap::Mirror &&
        packet.blur[1].lightWrapU==SkyTextureWrap::Clamp && packet.blur[1].lightWrapV==SkyTextureWrap::Mirror,
        "independent per-phase and per-axis depth/light address ownership");
    aoCheck(horizontal.nameQueries["blur_size"]==0 && vertical.nameQueries["blur_size"]==0 &&
        horizontal.active==0x84c9 && vertical.active==0x84c9,"inactive blur_size untouched and selector restored");
    auto inconsistent=packet; ++inconsistent.blur[1].frame;
    aoCheck(!inconsistent.valid(),"mixed-generation final packet rejected");
    inconsistent=packet; ++inconsistent.blur[1].extent.height;
    aoCheck(!inconsistent.valid(),"mixed-extent final packet rejected");
    inconsistent=packet; std::swap(inconsistent.blur[0],inconsistent.blur[1]);
    aoCheck(!inconsistent.valid(),"swapped blur phase order rejected");
    inconsistent=packet; inconsistent.blur[1].inverseProjection[0]*=1.01f;
    aoCheck(!inconsistent.valid(),"different blur camera projection rejected");
    inconsistent=packet; inconsistent.blur[1].inverseProjection[0]=
        std::nextafter(inconsistent.blur[1].inverseProjection[0],1.f);
    aoCheck(inconsistent.valid(),"one-float-ULP inverse roundoff accepted");
    inconsistent=packet; inconsistent.blur[0].lightWrapU=static_cast<SkyTextureWrap>(99);
    aoCheck(!inconsistent.valid(),"invalid captured blur address enum rejected");
    auto neutralGtao=aoMake(true); aoNamed(neutralGtao,"ssao_factor").values[0]=0;
    AmbientOcclusionParameters neutralPacket; AmbientOcclusionNoiseBinding neutralNoise;
    aoCheck(aoCapture(neutralGtao,neutralPacket,neutralNoise,diagnostic) && neutralPacket.ssaoFactor==0 &&
        neutralPacket.validAo(),"actual GTAO factor zero admitted without unused inverse query");
    auto clampControl=aoMake(true); clampControl.textures[1].s=clampControl.textures[1].t=0x812f;
    aoCheck(aoCapture(clampControl,neutralPacket,neutralNoise,diagnostic) &&
        neutralPacket.depthWrapU==SkyTextureWrap::Clamp && neutralPacket.depthWrapV==SkyTextureWrap::Clamp,
        "actual inherited Clamp control remains supported without forcing it");
    auto ssao=aoMake(false);
    aoCheck(aoCapture(ssao,packet,noise,diagnostic),"SSAO actual typed packet");
    aoCheck(!packet.useGtao && packet.ssaoRadius==2.5f && packet.ssaoMaxRadius==16 &&
        noise.texture==55 && noise.sampler==0 && noise.extent.width==128 && noise.extent.height==128 && noise.internalFormat==0x881b,
        "authored SSAO binding metadata without scene pixels");
    aoCheck(ssao.nameQueries["projection_matrix"]==0 && ssao.nameQueries["gtao_radius"]==0 && ssao.active==0x84c9,
        "SSAO ignores inactive GTAO uniforms and restores selector");
    aoNamed(ssao,"ssao_radius").values[0]=100;
    aoCheck(packet.ssaoRadius==2.5f,"captured scalar ownership survives caller mutation");
    AoApi disabledApi; disabledApi.glGetIntegerv=nullptr; disabledApi.glGetError=nullptr;
    const int queries=ssao.queries;
    aoCheck(captureAmbientOcclusionParameters(disabledApi,0,24,{64,32},false,false,packet,noise,diagnostic) &&
        packet.valid() && !packet.enabled && !packet.lightMapHdr && noise.texture==0 && ssao.queries==queries,
        "disabled explicit no-op needs no GL entrypoints or queries");
    aoCheck(!captureAmbientOcclusionParameters(disabledApi,0,0,{64,32},false,false,packet,noise,diagnostic) &&
        packet.frame==0 && ssao.queries==queries,"disabled invalid frame rejects atomically without GL");
}
void aoDepthFormats()
{
    using namespace firedodo_native;
    // Stock viewer D24, a floating depth attachment and the diagnostic scalar
    // target all expose the same sampler2D .r input without comparison.
    const std::array<int,3> formats{{0x81a6,0x8cac,0x822e}};
    std::string diagnostic;
    AmbientOcclusionParameters reference; AmbientOcclusionNoiseBinding noise;
    auto baseline=aoMake(false);
    aoCheck(aoCapture(baseline,reference,noise,diagnostic),"viewer D24 scalar-depth baseline");
    for(int format:formats) {
        for(bool gtao:{false,true}) for(bool linear:{false,true}) {
            auto fixture=aoMake(gtao); fixture.textures[1].format=format;
            fixture.textures[1].minFilter=fixture.textures[1].magFilter=linear?0x2601:0x2600;
            AmbientOcclusionParameters output;
            aoCheck(aoCapture(fixture,output,noise,diagnostic) && output.validAo() &&
                output.inverseProjection==reference.inverseProjection && output.useGtao==gtao &&
                output.depthLinear==linear && fixture.active==0x84c9,
                "D24/D32F/R32F Point/Linear admitted in each actual AO branch without changing camera or active unit");
        }
        for(unsigned phase=0;phase<2;++phase) for(bool linear:{false,true}) {
            auto fixture=aoBlur(phase); fixture.textures[1].format=format;
            fixture.textures[1].minFilter=fixture.textures[1].magFilter=linear?0x2601:0x2600;
            AmbientOcclusionBlurParameters output;
            aoCheck(aoCaptureBlur(fixture,phase,output,diagnostic) && output.valid(phase) &&
                output.inverseProjection==reference.inverseProjection && output.depthLinear==linear &&
                fixture.active==0x84c9,
                "D24/D32F/R32F Point/Linear admitted independently in both actual blur phases");
        }
    }
    // Do not expand the supported format bank merely because another texture
    // can return a red component. These remain explicit admission failures.
    for(int format:{0x81a5,0x88f0,0x822d,0x8058}) {
        for(bool gtao:{false,true}) {
            auto fixture=aoMake(gtao); fixture.textures[1].format=format;
            AmbientOcclusionParameters output; output.frame=999; noise.texture=999;
            aoCheck(!aoCapture(fixture,output,noise,diagnostic) && output.frame==0 && noise.texture==0 &&
                fixture.active==0x84c9 && diagnostic.find("depthMap:format="+std::to_string(format)+
                    ":predicate=format")!=std::string::npos,
                "unsupported depth format rejects atomically with specific format diagnostic");
        }
        for(unsigned phase=0;phase<2;++phase) {
            auto fixture=aoBlur(phase); fixture.textures[1].format=format;
            AmbientOcclusionBlurParameters output; output.frame=999;
            aoCheck(!aoCaptureBlur(fixture,phase,output,diagnostic) && output.frame==0 &&
                fixture.active==0x84c9 && diagnostic.find(":predicate=format")!=std::string::npos,
                "unsupported depth format rejects each blur phase without hiding its failed predicate");
        }
    }
    const char* predicates[]={"filter","filter","filter","wrap","base-level","compare-mode",
        "extent","swizzle","lod-bias","lod-range","lod-range","anisotropy"};
    for(unsigned control=0;control<12;++control) {
        auto fixture=aoMake(false); auto& depth=fixture.textures[1];
        switch(control) {
        case 0:depth.minFilter=0x2601;break;
        case 1:depth.magFilter=0x2601;break;
        case 2:depth.minFilter=0x2700;break; // mip-selecting Point is not level-zero Point
        case 3:depth.s=0x812d;break;
        case 4:depth.base=1;break;
        case 5:depth.compare=0x884e;break;
        case 6:depth.width=63;break;
        case 7:depth.swizzle[0]=0x1906;break;
        case 8:depth.bias=.25f;break;
        case 9:depth.minLod=1;break;
        case 10:depth.maxLod=-1;break;
        case 11:depth.anisotropy=2;break;
        }
        AmbientOcclusionParameters output; output.frame=999; noise.texture=999;
        aoCheck(!aoCapture(fixture,output,noise,diagnostic) && output.frame==0 && noise.texture==0 &&
            fixture.active==0x84c9 && diagnostic.find("depthMap:format=33190:predicate="+
                std::string(predicates[control]))!=std::string::npos,
            "valid viewer D24 still rejects unsupported effective sampling state with specific reason");
        aoCheck(diagnostic.find(":expected=64x32")!=std::string::npos &&
            diagnostic.find(":min="+std::to_string(depth.minFilter))!=std::string::npos &&
            diagnostic.find(":compare="+std::to_string(depth.compare))!=std::string::npos,
            "sampler failure retains effective filter/compare/extent values, rather than implying wrong format");
    }
    for(int type:{0x8b62,0x8dc1}) { // sampler2DShadow / sampler2DArray
        auto fixture=aoMake(false); aoNamed(fixture,"depthMap").type=static_cast<unsigned>(type);
        AmbientOcclusionParameters output;
        aoCheck(!aoCapture(fixture,output,noise,diagnostic) && output.frame==0 && fixture.floatReads==0 &&
            diagnostic=="ambient-occlusion-uniform-type:depthMap",
            "depth sampler type/target mismatch rejects before payload reads");
    }
    auto missingTarget=aoMake(false); missingTarget.textures[1].name=0;
    AmbientOcclusionParameters output;
    aoCheck(!aoCapture(missingTarget,output,noise,diagnostic) && output.frame==0 && missingTarget.active==0x84c9 &&
        diagnostic=="unsupported-ambient-occlusion-sampler-binding:depthMap",
        "missing bound 2D depth target remains unsupported and restores caller selector");
}
void aoDepthFilters()
{
    using namespace firedodo_native;
    std::string diagnostic;
    for(unsigned mask=0;mask<8;++mask) {
        auto raw=aoMake(false),horizontal=aoBlur(0),vertical=aoBlur(1);
        const bool rawLinear=(mask&1)!=0,horizontalLinear=(mask&2)!=0,verticalLinear=(mask&4)!=0;
        raw.textures[1].minFilter=raw.textures[1].magFilter=rawLinear?0x2601:0x2600;
        horizontal.textures[1].minFilter=horizontal.textures[1].magFilter=horizontalLinear?0x2601:0x2600;
        vertical.textures[1].minFilter=vertical.textures[1].magFilter=verticalLinear?0x2601:0x2600;
        AmbientOcclusionParameters packet; AmbientOcclusionNoiseBinding noise;
        aoCheck(aoCapture(raw,packet,noise,diagnostic) &&
            aoCaptureBlur(horizontal,0,packet.blur[0],diagnostic) &&
            aoCaptureBlur(vertical,1,packet.blur[1],diagnostic) && packet.valid() &&
            packet.depthLinear==rawLinear && packet.blur[0].depthLinear==horizontalLinear &&
            packet.blur[1].depthLinear==verticalLinear,
            "all independent raw/horizontal/vertical Point/Linear combinations retain their actual filters");
        aoCheck(raw.active==0x84c9 && horizontal.active==0x84c9 && vertical.active==0x84c9,
            "all mixed filter captures restore each original active selector");
        raw.textures[1].minFilter=horizontal.textures[1].minFilter=vertical.textures[1].minFilter=0;
        aoCheck(packet.depthLinear==rawLinear && packet.blur[0].depthLinear==horizontalLinear &&
            packet.blur[1].depthLinear==verticalLinear,
            "owned per-pass depth filters survive later caller texture mutation");
    }
    const std::array<std::array<int,2>,5> unsupported{{
        {{0x2601,0x2600}},{{0x2600,0x2601}},{{0x2700,0x2600}},
        {{0x2701,0x2601}},{{0x2703,0x2601}}
    }};
    for(const auto& filters:unsupported) {
        for(bool gtao:{false,true}) {
            auto fixture=aoMake(gtao); fixture.textures[1].minFilter=filters[0];
            fixture.textures[1].magFilter=filters[1];
            AmbientOcclusionParameters packet; packet.frame=999; packet.depthLinear=true;
            AmbientOcclusionNoiseBinding noise; noise.texture=999;
            aoCheck(!aoCapture(fixture,packet,noise,diagnostic) && packet.frame==0 &&
                !packet.depthLinear && noise.texture==0 && fixture.active==0x84c9 &&
                diagnostic.find("depthMap:format=33190:predicate=filter")!=std::string::npos,
                "mixed min/mag and mip-selecting depth filters reject both AO modes atomically");
        }
        for(unsigned phase=0;phase<2;++phase) {
            auto fixture=aoBlur(phase); fixture.textures[1].minFilter=filters[0];
            fixture.textures[1].magFilter=filters[1];
            AmbientOcclusionBlurParameters output; output.frame=999; output.depthLinear=true;
            aoCheck(!aoCaptureBlur(fixture,phase,output,diagnostic) && output.frame==0 &&
                !output.depthLinear && fixture.active==0x84c9 &&
                diagnostic.find(":predicate=filter")!=std::string::npos,
                "mixed min/mag and mip-selecting depth filters reject both blur phases atomically");
        }
    }
    auto anisotropic=aoMake(true); auto& depth=anisotropic.textures[1];
    depth.minFilter=depth.magFilter=0x2601; depth.anisotropy=2;
    AmbientOcclusionParameters packet; AmbientOcclusionNoiseBinding noise;
    aoCheck(!aoCapture(anisotropic,packet,noise,diagnostic) && packet.frame==0 &&
        diagnostic.find(":predicate=anisotropy")!=std::string::npos,
        "Linear depth does not admit anisotropic filtering");
    for(unsigned unit:{2u,3u}) {
        auto fixture=aoMake(false); fixture.textures[static_cast<int>(unit)].minFilter=
            fixture.textures[static_cast<int>(unit)].magFilter=0x2601;
        aoCheck(!aoCapture(fixture,packet,noise,diagnostic) && packet.frame==0 &&
            diagnostic.find(std::string(unit==2?"normalMap":"noiseMap")+
                ":format=")!=std::string::npos && diagnostic.find(":predicate=filter")!=std::string::npos,
            "normal and authored noise remain strictly Point when both actual filters are Linear");
    }
    for(unsigned phase=0;phase<2;++phase) {
        auto fixture=aoBlur(phase); fixture.textures[3].minFilter=fixture.textures[3].magFilter=0x2601;
        AmbientOcclusionBlurParameters output;
        aoCheck(!aoCaptureBlur(fixture,phase,output,diagnostic) && output.frame==0 &&
            diagnostic.find("lightMap:")!=std::string::npos && diagnostic.find(":predicate=filter")!=std::string::npos,
            "both blur light inputs remain strictly Point even when depth supports Linear");
    }
}
void aoNegative()
{
    using namespace firedodo_native;
    for(unsigned control=0;control<25;++control) {
        auto fixture=aoMake(false); AmbientOcclusionParameters output; output.frame=999;
        AmbientOcclusionNoiseBinding noise; noise.texture=999; std::string diagnostic;
        switch(control) {
        case 0:fixture.program=8;break;
        case 1:fixture.linked=0;break;
        case 2:fixture.viewport[0]=1;break;
        case 3:fixture.viewport[3]=31;break;
        case 4:aoNamed(fixture,"use_gtao").type=0x1406;break;
        case 5:aoNamed(fixture,"ssao_factor").type=0x8b52;break;
        case 6:aoNamed(fixture,"inv_proj").size=2;break;
        case 7:aoNamed(fixture,"screen_res").values[1]=31;break;
        case 8:aoNamed(fixture,"ssao_factor").values[0]=std::numeric_limits<float>::quiet_NaN();break;
        case 9:std::fill(aoNamed(fixture,"inv_proj").values.begin(),aoNamed(fixture,"inv_proj").values.end(),0.f);break;
        case 10:fixture.enabled.insert(0x0be2);break;
        case 11:fixture.depthWrite=1;break;
        case 12:fixture.depthFunction=0x0203;break;
        case 13:fixture.colorMask[1]=0;break;
        case 14:fixture.range[1]=.5;break;
        case 15:fixture.clipOrigin=0x8ca2;break;
        case 16:fixture.enabled.insert(0x0c11);fixture.scissor[2]=63;break;
        case 17:fixture.textures[1].minFilter=0x2601;break;
        case 18:fixture.textures[2].s=0x2901;break;
        case 19:fixture.textures[3].sampler=4;break;
        case 20:fixture.textures[3].format=0x881a;break;
        case 21:fixture.textures[3].width=127;break;
        case 22:fixture.textures[2].swizzle[1]=0x1903;break;
        case 23:fixture.error=0x0500;break;
        case 24:fixture.textures[1].s=0x812d;break; // unsupported border address
        }
        aoCheck(!aoCapture(fixture,output,noise,diagnostic) && output.frame==0 && noise.texture==0 && !diagnostic.empty(),
            "bad AO metadata/state rejects atomically");
        aoCheck(fixture.active==0x84c9,"rejected AO preserves caller active unit");
        if(control==4 || control==5 || control==6) aoCheck(fixture.floatReads==0,"bad typed shape rejects before float payload");
        if(control==23) aoCheck(fixture.queries==0,"pre-existing GL error fails before queries without silent drain");
    }
    for(unsigned control=0;control<8;++control) {
        auto fixture=aoBlur(0); AmbientOcclusionBlurParameters output; output.frame=999; std::string diagnostic;
        switch(control) {
        case 0:aoNamed(fixture,"kern[0]").size=3;break;
        case 1:aoNamed(fixture,"kern[0]").type=0x8b52;break;
        case 2:aoNamed(fixture,"delta").values={0,1};break;
        case 3:aoNamed(fixture,"kern[2]").location=-1;break;
        case 4:aoNamed(fixture,"kern[3]").values[1]=std::numeric_limits<float>::infinity();break;
        case 5:aoNamed(fixture,"kern[0]").values[1]=0;break;
        case 6:fixture.textures[3].magFilter=0x2601;break;
        case 7:fixture.textures[1].compare=0x884e;break;
        }
        aoCheck(!aoCaptureBlur(fixture,0,output,diagnostic) && output.frame==0 && !diagnostic.empty() && fixture.active==0x84c9,
            "blur bad shape/pass/sample rejects atomic and restored");
        if(control<2) aoCheck(fixture.floatReads==0,"blur array metadata validated before any payload read");
    }
    auto baseline=aoMake(false); AmbientOcclusionParameters packet; AmbientOcclusionNoiseBinding noise; std::string diagnostic;
    aoCheck(aoCapture(baseline,packet,noise,diagnostic),"query failure AO baseline");
    const int count=baseline.queries;
    for(int query=1;query<=count;++query) {
        auto fixture=aoMake(false); fixture.failQuery=query;
        aoCheck(!aoCapture(fixture,packet,noise,diagnostic) && packet.frame==0 && noise.texture==0 && fixture.active==0x84c9,
            "every AO query failure is atomic and restores active selector");
    }
    auto blurBaseline=aoBlur(1); AmbientOcclusionBlurParameters phase;
    aoCheck(aoCaptureBlur(blurBaseline,1,phase,diagnostic),"query failure blur baseline");
    const int blurCount=blurBaseline.queries;
    for(int query=1;query<=blurCount;++query) {
        auto fixture=aoBlur(1); fixture.failQuery=query;
        aoCheck(!aoCaptureBlur(fixture,1,phase,diagnostic) && phase.frame==0 && fixture.active==0x84c9,
            "every blur query failure is atomic and restores active selector");
    }
    auto retry=aoMake(false);
    aoCheck(aoCapture(retry,packet,noise,diagnostic),"valid retry succeeds after rejected captures");
}
}

int main()
{
    aoPositive(); aoDepthFormats(); aoDepthFilters(); aoNegative();
    std::cout<<"PASS AmbientOcclusion linked-state CPU capture checks="<<aoCheckCount<<" (no GPU or image readback)\n";
    return 0;
}
