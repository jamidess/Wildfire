// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../firedodo_gl_impostor_shadow_capture.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace impostor_shadow_capture_test
{
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool condition,const char* reason) { ++checks; if(!condition) throw std::runtime_error(reason); }
static constexpr std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
static constexpr std::array<std::uint32_t,4> textures{{101,102,103,104}};
struct Uniform { std::string name; unsigned type=0; int count=1; std::vector<float> values; int integer=0; };
struct Mock {
    std::vector<Uniform> uniforms{{"shadow_matrix[0]",0x8b5c,6,{}},
        {"shadow_clip",0x8b52,1,{8,16,32,64}},{"shadow_res",0x8b50,1,{128,64}},
        {"shadow_bias",0x1406,1,{.001f}},{"shadow_offset",0x1406,1,{.25f}},
        {"sun_dir",0x8b51,1,{.1f,.2f,.9f}},{"moon_dir",0x8b51,1,{-.1f,-.2f,-.9f}},
        {"sun_up_factor",0x1404,1,{},1},{"cube_snapshot",0x1404,1,{},0},
        {"rtx_contact_shadows",0x1404,1,{},0},{"rtx_replace_shadows",0x1404,1,{},0},
        {"rtx_shadow_penumbra",0x1406,1,{1.25f}},{"screen_res",0x8b50,1,{2042,1749}},
        {"shadowMap0",0x8b62,1,{},8},{"shadowMap1",0x8b62,1,{},9},
        {"shadowMap2",0x8b62,1,{},10},{"shadowMap3",0x8b62,1,{},11}};
    std::array<std::array<float,16>,4> matrices{{identity,identity,identity,identity}};
    std::array<int,7> metadata{{0x2601,0x2601,0x812f,0x812f,0,0x884e,0x0203}};
    std::array<int,4> swizzle{{0x1903,0x1904,0x1905,0x1906}};
    std::array<int,3> level{{128,64,0x81a6}};
    std::array<float,4> floatMetadata{{0,-1000,1000,1}};
    int current=77,linked=1,capacity=128,maxUnits=16,sampler=0;
    int missingLocation=-1,wrongBindingCascade=-1,queryErrorLocation=-1,metadataError=-1;
    unsigned active=0x84c7,error=0,floatReads=0,integerReads=0,metadataReads=0,levelReads=0,restores=0;
    bool failRestore=false,throwMetadata=false;
    bool contactFixture=false;
    int contactBinding=106,contactFramebuffer=98;
    std::array<int,4> contactViewport{{0,0,32,16}};
    std::array<int,7> contactMetadata{{0x2600,0x2600,0x812f,0x812f,0,0,0}};
    std::array<int,3> contactLevel{{32,16,0x81a6}};
};
static Mock* mock=nullptr;
static void getInteger(unsigned name,int* output) {
    *output=0;
    switch(name) {
    case 0x8b8d:*output=mock->current;break;
    case 0x8ca6:*output=mock->contactFramebuffer;break;
    case 0x0ba2:std::copy(mock->contactViewport.begin(),mock->contactViewport.end(),output);break;
    case 0x84e0:*output=static_cast<int>(mock->active);break;
    case 0x8b4d:*output=mock->maxUnits;break;
    case 0x8919:*output=mock->sampler;break;
    case 0x8069:
        if(mock->contactFixture && mock->active==0x84cc) { *output=mock->contactBinding;break; }
        for(unsigned cascade=0;cascade<4;++cascade)
            if(mock->active==0x84c0+static_cast<unsigned>(mock->uniforms[13+cascade].integer))
                *output=static_cast<int>(textures[cascade])+(mock->wrongBindingCascade==static_cast<int>(cascade)?1:0);
        break;
    }
}
static void getProgram(unsigned,unsigned name,int* output) {
    *output=name==0x8b82?mock->linked:name==0x8b86?static_cast<int>(mock->uniforms.size()):mock->capacity;
}
static void activeUniform(unsigned,unsigned at,int capacity,int* length,int* count,unsigned* type,char* output) {
    const auto& field=mock->uniforms.at(at); *length=static_cast<int>(field.name.size()); *count=field.count; *type=field.type;
    if(capacity>*length) std::memcpy(output,field.name.c_str(),field.name.size()+1);
}
static int location(unsigned,const char* name) {
    for(unsigned at=0;at<mock->uniforms.size();++at)
        if(mock->uniforms[at].name==name) return mock->missingLocation==static_cast<int>(at)?-1:static_cast<int>(at);
    for(unsigned cascade=1;cascade<4;++cascade) {
        const std::string expected="shadow_matrix["+std::to_string(cascade)+"]";
        if(expected==name) return mock->missingLocation==1000+static_cast<int>(cascade)?-1:1000+static_cast<int>(cascade);
    }
    return -1;
}
static void uniformFloat(unsigned,int at,float* output) {
    ++mock->floatReads;
    if(at==mock->queryErrorLocation) mock->error=0x0502;
    if(at==0) std::copy(mock->matrices[0].begin(),mock->matrices[0].end(),output);
    else if(at>=1001 && at<=1003) {
        const auto& matrix=mock->matrices[static_cast<unsigned>(at-1000)];
        std::copy(matrix.begin(),matrix.end(),output);
    }
    else { const auto& values=mock->uniforms.at(static_cast<std::size_t>(at)).values; std::copy(values.begin(),values.end(),output); }
}
static void uniformInteger(unsigned,int at,int* output) {
    ++mock->integerReads; *output=mock->uniforms.at(static_cast<std::size_t>(at)).integer;
    if(at==mock->queryErrorLocation) mock->error=0x0502;
}
static void activeTexture(unsigned unit) {
    mock->active=unit;
    if(unit==0x84c7) { ++mock->restores; if(mock->failRestore) mock->error=0x0502; }
}
static void texInteger(unsigned,unsigned name,int* output) {
    ++mock->metadataReads;
    if(mock->throwMetadata) throw std::runtime_error("mock observation failure");
    if(mock->metadataError==static_cast<int>(name)) mock->error=0x0502;
    if(name==0x8e46) { std::copy(mock->swizzle.begin(),mock->swizzle.end(),output); return; }
    if(mock->contactFixture && mock->active==0x84cc) {
        constexpr std::array<unsigned,7> contactNames{{0x2801,0x2800,0x2802,0x2803,0x813c,0x813d,0x884c}};
        *output=0;
        for(unsigned at=0;at<contactNames.size();++at) if(name==contactNames[at]) *output=mock->contactMetadata[at];
        return;
    }
    constexpr std::array<unsigned,7> names{{0x2801,0x2800,0x2802,0x2803,0x813c,0x884c,0x884d}};
    *output=0;
    for(unsigned at=0;at<names.size();++at) if(names[at]==name) *output=mock->metadata[at];
}
static void texFloat(unsigned,unsigned name,float* output) {
    constexpr std::array<unsigned,4> names{{0x8501,0x813a,0x813b,0x84fe}};
    *output=0;
    for(unsigned at=0;at<names.size();++at) if(names[at]==name) *output=mock->floatMetadata[at];
}
static void texLevel(unsigned,int,unsigned name,int* output) {
    ++mock->levelReads;
    const auto& values=(mock->contactFixture && mock->active==0x84cc)?mock->contactLevel:mock->level;
    *output=values[name==0x1000?0:name==0x1001?1:2];
}
static unsigned getError() { const auto value=mock->error; mock->error=0; return value; }
struct Api {
    decltype(&getInteger) glGetIntegerv=&getInteger; decltype(&getProgram) glGetProgramiv=&getProgram;
    decltype(&activeUniform) glGetActiveUniform=&activeUniform; decltype(&location) glGetUniformLocation=&location;
    decltype(&uniformFloat) glGetUniformfv=&uniformFloat; decltype(&uniformInteger) glGetUniformiv=&uniformInteger;
    decltype(&activeTexture) glActiveTexture=&activeTexture; decltype(&texInteger) glGetTexParameteriv=&texInteger;
    decltype(&texFloat) glGetTexParameterfv=&texFloat; decltype(&texLevel) glGetTexLevelParameteriv=&texLevel;
    decltype(&getError) glGetError=&getError;
};
static DirectionalShadowParameters mapSource() {
    DirectionalShadowParameters source; source.identity={91,92,93,94};
    source.cascadeExtent={{{128,64},{128,64},{128,64},{128,64}}};
    source.eyeToShadow={{identity,identity,identity,identity}}; source.inverseProjection=identity;
    source.clip={{1,2,3,4}}; source.bias=.9f;source.offset=.8f;source.penumbra=.7f;source.sunUp=false;
    return source;
}
static void observer() {
    Mock state; mock=&state; Api api; const auto source=mapSource();
    DirectionalShadowParameters output; std::array<float,2> screen{}; std::string diagnostic;
    for(unsigned cascade=0;cascade<4;++cascade) {
        state.matrices[cascade][12]=.125f*static_cast<float>(cascade+1);
        state.matrices[cascade][14]=.25f*static_cast<float>(cascade+1);
    }
    check(captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic,true),"strict observed source sun-shadow receiver accepted");
    check(output.identity.frame==91 && output.identity.epoch==92 && output.identity.resource==93 && output.identity.revision==94 &&
        output.cascadeExtent[0].width==128 && output.inverseProjection==source.inverseProjection,"only native map identity extent and inverse carried from caller");
    for(unsigned cascade=0;cascade<4;++cascade) {
        std::array<float,16> transpose{};
        for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
            transpose[row*4+column]=state.matrices[cascade][column*4+row];
        check(output.eyeToShadow[cascade]==transpose,"each linked matrix transposed once without camera adaptation");
    }
    check(output.clip==std::array<float,4>{{8,16,32,64}} && output.bias==.001f && output.offset==.25f &&
        output.penumbra==1.25f && output.sunUp && !output.replaceShadows &&
        output.sunDirection==std::array<float,3>{{.1f,.2f,.9f}} &&
        output.moonDirection==std::array<float,3>{{-.1f,-.2f,-.9f}} && screen==std::array<float,2>{{2042,1749}},
        "all scalar vector screen receiver uniforms are actual linked values");
    check(state.floatReads==12 && state.integerReads==8 && state.metadataReads==32 && state.levelReads==12 &&
        state.active==0x84c7 && state.restores==1,"bounded payload and metadata-only queries restore active unit");
    const auto accepted=output; const auto acceptedScreen=screen;
    const auto unchanged=[&]() {
        check(output.eyeToShadow==accepted.eyeToShadow && output.clip==accepted.clip &&
            output.bias==accepted.bias && output.sunUp==accepted.sunUp && screen==acceptedScreen,
            "failed observation does not partially publish outputs");
    };
    for(unsigned field=0;field<17;++field) for(unsigned variant=0;variant<4;++variant) {
        state=Mock{};mock=&state;
        if(variant==0) state.uniforms[field].type++;
        if(variant==1) state.uniforms[field].count=field==0?7:2;
        if(variant==2) state.uniforms[field].name+="[0]";
        if(variant==3) state.missingLocation=static_cast<int>(field);
        check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic,true),"wrong type shape indexed name or location rejects");
        check(state.floatReads==0 && state.integerReads==0 && state.metadataReads==0 && !diagnostic.empty(),"every shape proved before any payload writes");
        unchanged();
    }
    for(unsigned variant=0;variant<3;++variant) {
        state=Mock{};mock=&state;state.missingLocation=1001+static_cast<int>(variant);
        check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic),"missing matrix element location rejects");
        check(state.floatReads==0,"all four matrix locations precede reads");unchanged();
    }
    for(unsigned variant=0;variant<34;++variant) {
        state=Mock{};mock=&state;
        switch(variant) {
        case 0:state.current=76;break;case 1:state.linked=0;break;case 2:state.capacity=4097;break;
        case 3:state.uniforms[0].count=3;break;case 4:state.uniforms.push_back(state.uniforms[4]);break;
        case 5:state.error=0x0500;break;
        case 6:state.uniforms[7].integer=2;break;case 7:state.uniforms[8].integer=1;break;
        case 8:state.uniforms[9].integer=1;break;case 9:state.uniforms[10].integer=-1;break;
        case 10:state.uniforms[1].values[2]=15;break;
        case 11:state.uniforms[2].values[0]=127;break;
        case 12:state.uniforms[3].values[0]=(std::numeric_limits<float>::quiet_NaN)();break;
        case 13:state.uniforms[4].values[0]=(std::numeric_limits<float>::infinity)();break;
        case 14:state.uniforms[5].values={0,0,0};break;
        case 15:state.uniforms[6].values[1]=(std::numeric_limits<float>::quiet_NaN)();break;
        case 16:state.uniforms[11].values[0]=-1;break;case 17:state.uniforms[11].values[0]=65537;break;
        case 18:state.uniforms[12].values[0]=0;break;
        case 19:state.uniforms[12].values[1]=(std::numeric_limits<float>::infinity)();break;
        case 20:state.matrices[3].fill(0);break;
        case 21:state.matrices[2][7]=(std::numeric_limits<float>::quiet_NaN)();break;
        case 22:state.queryErrorLocation=1;break;case 23:state.queryErrorLocation=1003;break;
        case 24:state.maxUnits=0;break;case 25:state.active=0x84c0+16;break;
        case 26:state.uniforms[13].integer=16;break;case 27:state.uniforms[16].integer=-1;break;
        case 28:state.sampler=5;break;case 29:state.wrongBindingCascade=2;break;
        case 30:state.metadataError=0x2801;break;case 31:state.failRestore=true;break;
        case 32:state.throwMetadata=true;break;case 33:state.swizzle[0]=0x1904;break;
        }
        const auto active=state.active;
        check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic,true),"invalid effective receiver binding metadata or query rejected");
        check(!diagnostic.empty(),"negative control records exact rejection category");
        check(state.active==active,"failure or exception restores original selector");unchanged();
    }
    for(unsigned field=0;field<7;++field) {
        state=Mock{};mock=&state;state.metadata[field]++;
        check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic,true) &&
            state.active==0x84c7 && state.restores==1,"each filter wrap base compare lane is required");unchanged();
    }
    for(unsigned field=0;field<3;++field) {
        state=Mock{};mock=&state;state.level[field]++;
        check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic,true) &&
            state.active==0x84c7,"metadata-only dimension or depth precision mismatch rejects");unchanged();
    }
    for(unsigned field=0;field<4;++field) {
        state=Mock{};mock=&state;state.floatMetadata[field]=field==0?.1f:field==1?1:field==2?-1:2;
        check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic,true) &&
            state.active==0x84c7,"effective bias lod range and anisotropy rejected");unchanged();
    }
    for(unsigned variant=0;variant<7;++variant) {
        state=Mock{};mock=&state;auto wrongSource=source;auto names=textures;
        if(variant==0) wrongSource.identity.frame=0;
        if(variant==1) wrongSource.identity.frame=invalidCompletion;
        if(variant==2) wrongSource.enabled=false;
        if(variant==3) wrongSource.cascadeExtent[3].width++;
        if(variant==4) for(auto& extent:wrongSource.cascadeExtent) extent.width=2049;
        if(variant==5) names[1]=0;
        if(variant==6) names[2]++;
        check(!captureImpostorSourceShadowParameters(api,77,wrongSource,names,output,screen,diagnostic,true),"invalid native correspondence input never admitted");unchanged();
    }
    for(int arrayExtent:{4,5,6}) {
        state=Mock{};mock=&state;state.uniforms[0].count=arrayExtent;
        state.uniforms[7].integer=0;state.uniforms[10].integer=1;state.uniforms[11].values[0]=10;
        state.uniforms[12].values={2042.5f,1749.25f};
        check(captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic) &&
            !output.sunUp && output.replaceShadows && output.penumbra==10 && screen==std::array<float,2>{{2042.5f,1749.25f}},
            "actual four-to-six matrix array moon replace penumbra and noninteger screen values preserved");
        check(state.floatReads==12 && state.active==0x84c7,"only selected four matrices read independent of active array extent");
    }
    state=Mock{};mock=&state;api.glGetTexLevelParameteriv=nullptr;
    check(!captureImpostorSourceShadowParameters(api,77,source,textures,output,screen,diagnostic),"missing metadata API explicitly rejects");
}
static Mock contactMock() {
    Mock result;result.contactFixture=true;result.uniforms[9].integer=1;
    std::array<float,16> p{{4,0,0,0,0,4,0,0,0,0,-1.02020202f,-.202020202f,0,0,-1,0}};
    std::array<float,16> inv{{.25f,0,0,0,0,.25f,0,0,0,0,0,-1,0,0,-4.95f,5.05f}};
    std::vector<float> glP(16),glInv(16);
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column) {
        glP[column*4+row]=p[row*4+column];glInv[column*4+row]=inv[row*4+column];
    }
    result.uniforms.push_back({"projection_matrix",0x8b5c,1,std::move(glP)});
    result.uniforms.push_back({"inv_proj",0x8b5c,1,std::move(glInv)});
    result.uniforms.push_back({"depthMap",0x8b5e,1,{},12});
    return result;
}
static void contactObserver() {
    Mock state=contactMock();mock=&state;Api api;const auto source=mapSource();
    ImpostorContactDepthProof proof{91,7,0,77,98,105,106,32,16};
    DirectionalShadowParameters shadow;std::array<float,2> screen{};std::string diagnostic;
    ImpostorContactShadowParameters contact;
    const auto observeProof=[&](const ImpostorContactDepthProof* input) {
        return captureImpostorSourceShadowParameters(api,77,source,textures,shadow,screen,diagnostic,true,&contact,input);
    };
    const auto observe=[&]() { return observeProof(&proof); };
    check(proof.valid()&&observe(),"corrected source contact observes actual separately copied D24 and linked raw GL projections");
    check(contact.enabled&&contact.valid({32,16})&&contact.viewport==std::array<float,4>{{0,0,32,16}}&&
        contact.projection[0]==4&&contact.projection[14]==-1&&contact.inverseProjection[14]==-4.95f&&
        screen==std::array<float,2>{{2042,1749}},"source contact viewport and GL matrices remain distinct from linked main PCF screen resolution");
    check(state.active==0x84c7,"contact shadow/depth metadata observation restores actual active texture unit");
    const auto accepted=contact;
    const auto unchanged=[&]() {check(contact.enabled&&contact.projection==accepted.projection&&
        contact.inverseProjection==accepted.inverseProjection&&contact.viewport==accepted.viewport,
        "failed contact observation cannot partially publish linked parameters");};
    for(unsigned variant=0;variant<10;++variant) {
        state=contactMock();mock=&state;auto wrong=proof;
        if(variant==0) wrong.frame++;
        if(variant==1) wrong.program++;
        if(variant==2) wrong.epoch=0;
        if(variant==3) wrong.snapshotDepth=wrong.sourceDepth;
        if(variant==4) wrong.width++;
        if(variant==5) wrong.pass=2;
        if(variant==6) state.contactFramebuffer++;
        if(variant==7) state.contactViewport[0]=1;
        if(variant==8) state.contactBinding=105;
        check(!observeProof(variant==9?nullptr:&wrong),"foreign missing feedback or wrong source extent/viewport copy proof rejects");unchanged();
        check(state.active==0x84c7,"failed source-depth proof preserves active texture unit");
    }
    for(unsigned field=17;field<20;++field) for(unsigned variant=0;variant<4;++variant) {
        state=contactMock();mock=&state;
        if(variant==0) state.uniforms[field].type++;
        if(variant==1) state.uniforms[field].count=2;
        if(variant==2) state.uniforms[field].name+="[0]";
        if(variant==3) state.missingLocation=static_cast<int>(field);
        check(!observe(),"contact matrix/depth sampler types array shapes and locations proved before reads");unchanged();
    }
    for(unsigned variant=0;variant<7;++variant) {
        state=contactMock();mock=&state;
        state.contactMetadata[variant]++;
        check(!observe()&&state.active==0x84c7,"non-point clamp mip or comparison contact sampler metadata rejects with restoration");unchanged();
    }
    for(unsigned field=0;field<3;++field) {
        state=contactMock();mock=&state;state.contactLevel[field]++;
        check(!observe()&&state.active==0x84c7,"wrong copied D24 extent or precision rejects");unchanged();
    }
    for(unsigned variant=0;variant<4;++variant) {
        state=contactMock();mock=&state;
        if(variant==0) state.uniforms[17].values[0]=std::numeric_limits<float>::quiet_NaN();
        if(variant==1) state.uniforms[18].values[14]+=.5f;
        if(variant==2) state.queryErrorLocation=17;
        if(variant==3) state.uniforms[19].integer=16;
        check(!observe(),"invalid or failed linked projection inverse and depth unit reject atomically");unchanged();
    }
    for(unsigned field=7;field<11;++field) {
        state=Mock{};mock=&state;state.uniforms[field].integer=2;
        check(!observe()&&diagnostic==std::string("unsupported-impostor-shadow-mode:")+state.uniforms[field].name+"=2",
            "mode diagnostic names exact actual sun cube contact or filter uniform and observed value");
    }
    state=Mock{};mock=&state;
    check(observe()&&!contact.enabled&&contact.valid(),"contact-off observation clears optional contact packet while preserving original PCF route");
}

}
int main() {
    try {
        impostor_shadow_capture_test::observer();
        impostor_shadow_capture_test::contactObserver();
        std::cout<<"PASS impostor-shadow-capture CPU checks="<<impostor_shadow_capture_test::checks
            <<" nativeDevices=0 GLContexts=0 GLShadowPixelReads=0 GPUWaits=0\n";return 0;
    }
    catch(const std::exception& error) { std::cerr<<"FAIL impostor-shadow-capture "<<error.what()<<"\n";return 1; }
}
