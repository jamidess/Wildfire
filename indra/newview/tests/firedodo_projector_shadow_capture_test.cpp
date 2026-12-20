// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include "../firedodo_gl_projector_shadow_capture.h"
// Reuse the existing fake GL entrypoints, not its AO assertions or main.
// No window, GL context, GPU resource or image readback is created here.
#define main firedodo_existing_ao_capture_fixture_main
#include "firedodo_ambient_occlusion_capture_test.cpp"
#undef main

namespace
{
struct ProjectorFixture
{
    AoApiFixture state;
    std::map<int,int> compareFunctions{{4,0x0203},{5,0x0203}};
};
ProjectorFixture* projectorFixture=nullptr;

void projectorTextureInteger(unsigned target,unsigned field,int* output)
{
    if(field==0x884d) {
        aoFixture->query();
        *output=projectorFixture->compareFunctions[aoFixture->active-0x84c0];
    } else aoTextureInteger(target,field,output);
}

ProjectorFixture projectorMake()
{
    ProjectorFixture result; auto& fixture=result.state;
    // The real linked shadowUtil array has six matrices. Querying [4] must
    // return one MAT4, not the complete array and not a CPU palette guess.
    aoAdd(fixture,"shadow_matrix[0]",0x8b5c,{},0,6);
    aoAdd(fixture,"shadow_matrix[4]",0x8b5c,
        {.5f,0,0,0, 0,.25f,0,0, .1f,.2f,-.03f,0, .6f,.4f,.2f,1});
    aoAdd(fixture,"shadow_matrix[5]",0x8b5c,
        {.2f,0,0,0, .05f,.4f,0,0, -.2f,.1f,-.02f,0, .3f,.7f,.1f,1});
    aoAdd(fixture,"shadow_clip",0x8b52,{8,16,32,64});
    aoAdd(fixture,"spot_shadow_bias",0x1406,{-.0003f});
    aoAdd(fixture,"spot_shadow_offset",0x1406,{.015f});
    aoAdd(fixture,"proj_shadow_res",0x8b50,{128,64});
    aoAdd(fixture,"screen_res",0x8b50,{64,32});
    aoAdd(fixture,"inv_proj",0x8b5c,aoGlInverse());
    aoAdd(fixture,"cube_snapshot",0x1404,{},0);
    aoAdd(fixture,"rtx_replace_shadows",0x1404,{},1);
    aoAdd(fixture,"rtx_shadow_penumbra",0x1406,{1.7f});
    aoAdd(fixture,"depthMap",0x8b5e,{},1);
    aoAdd(fixture,"normalMap",0x8b5e,{},2);
    aoAdd(fixture,"shadowMap4",0x8b62,{},4);
    aoAdd(fixture,"shadowMap5",0x8b62,{},5);
    auto& depth=fixture.textures[1]; depth.name=51; depth.format=0x81a6;
    depth.minFilter=depth.magFilter=0x2601; depth.s=0x2901; depth.t=0x8370;
    fixture.textures[2].name=52;
    for(int unit:{4,5}) {
        auto& texture=fixture.textures[unit]; texture.name=70+unit;
        texture.width=128; texture.height=64; texture.format=0x81a6;
        texture.minFilter=texture.magFilter=0x2601; texture.compare=0x884e;
    }
    return result;
}

bool projectorCapture(ProjectorFixture& fixture,firedodo_native::ProjectorShadowParameters& packet,
    std::string& diagnostic,const std::array<bool,2>& active={{true,true}},
    firedodo_native::GrassIdentity identity={23,23,901,4},firedodo_native::Extent extent={64,32},
    bool hdr=true)
{
    projectorFixture=&fixture; aoFixture=&fixture.state; AoApi api;
    api.glGetTexParameteriv=&projectorTextureInteger;
    return firedodo_native::captureProjectorShadowParameters(api,7,identity,extent,active,
        hdr,packet,diagnostic,true,true);
}

void projectorPositive()
{
    using namespace firedodo_native;
    ProjectorShadowParameters packet; std::string diagnostic;
    auto fixture=projectorMake();
    aoCheck(projectorCapture(fixture,packet,diagnostic),"actual two-slot projector packet");
    aoCheck(packet.validReceiver() && packet.enabled && !packet.blurEnabled &&
        packet.activeSlots==std::array<bool,2>{{true,true}} && packet.identity.frame==23 &&
        packet.extent.width==64 && packet.extent.height==32,"raw receiver ready without invented blur metadata");
    aoCheck(packet.cascadeExtent[0].width==128 && packet.cascadeExtent[0].height==64 &&
        packet.cascadeExtent[1].width==128 && packet.cascadeExtent[1].height==64,
        "both slots use linked proj_shadow_res and actual sampler extents");
    aoCheck(packet.bias==-.0003f && packet.offset==.015f && packet.penumbra==1.7f &&
        packet.replaceShadows && packet.lightMapHdr,"actual signed bias offset penumbra and target precision");
    aoCheck(packet.depthLinear && packet.depthWrapU==SkyTextureWrap::Repeat &&
        packet.depthWrapV==SkyTextureWrap::Mirror && fixture.state.active==0x84c9,
        "actual inherited depth sampling retained and active selector restored");
    aoCheck(fixture.state.nameQueries["use_gtao"]==0 && fixture.state.nameQueries["noiseMap"]==0 &&
        fixture.state.nameQueries["ssao_factor"]==0,
        "projector observation does not require unrelated optional AO uniforms or authored noise");
    const std::array<float,4> eye{{2,-3,-20,1}};
    for(unsigned slot=0;slot<2;++slot) {
        const auto& gl=aoNamed(fixture.state,slot?"shadow_matrix[5]":"shadow_matrix[4]").values;
        for(unsigned row=0;row<4;++row) {
            float expected=0,actual=0;
            for(unsigned column=0;column<4;++column) {
                expected+=gl[column*4+row]*eye[column];
                actual+=packet.eyeToShadow[slot][row*4+column]*eye[column];
            }
            aoCheck(actual==expected,"eye-to-shadow COLUMN matrix preserves non-axis-aligned affine mapping");
        }
    }
    // A physical eye-space point projected independently through the fixture's
    // off-axis perspective reconstructs from native depth 0..1, not GL -1..1.
    const std::array<float,4> physical{{.7f,-.4f,-7,1}};
    const std::array<float,4> glClip{{2*physical[0]+.25f*physical[2],
        3*physical[1]-.2f*physical[2],-101.f/99.f*physical[2]-200.f/99.f,-physical[2]}};
    const std::array<float,4> nativeNdc{{glClip[0]/glClip[3],glClip[1]/glClip[3],
        .5f*(glClip[2]/glClip[3]+1),1}};
    std::array<float,4> reconstructed{};
    for(unsigned column=0;column<4;++column) for(unsigned row=0;row<4;++row)
        reconstructed[column]+=nativeNdc[row]*packet.inverseProjection[row*4+column];
    for(unsigned component=0;component<3;++component)
        aoCheck(std::abs(reconstructed[component]/reconstructed[3]-physical[component])<.00002f,
            "inverse ROW native depth convention reconstructs physical camera point");

    for(unsigned selected=0;selected<2;++selected) {
        auto one=projectorMake(); std::array<bool,2> active{}; active[selected]=true;
        const unsigned unused=1-selected;
        const std::string map=unused?"shadowMap5":"shadowMap4";
        const std::string matrix=unused?"shadow_matrix[5]":"shadow_matrix[4]";
        one.state.uniforms.erase(std::remove_if(one.state.uniforms.begin(),one.state.uniforms.end(),
            [&](const AoUniform& uniform) { return uniform.name==map || uniform.name==matrix; }),one.state.uniforms.end());
        one.state.textures[unused?5:4].name=0;
        aoNamed(one.state,"rtx_replace_shadows").integer=0;
        one.state.textures[1].minFilter=one.state.textures[1].magFilter=0x2600;
        aoCheck(projectorCapture(one,packet,diagnostic,active,{23,23,901,4},{64,32},false) &&
            !packet.replaceShadows && !packet.lightMapHdr && !packet.depthLinear &&
            one.state.nameQueries[map]==0 && one.state.nameQueries[matrix]==0,
            "single selected slot does not query inactive slot and captures Point plus legacy PCF mode");
    }
    for(int format:{0x81a6,0x8cac,0x822e}) for(bool linear:{false,true}) {
        auto depth=projectorMake(); depth.state.textures[1].format=format;
        depth.state.textures[1].minFilter=depth.state.textures[1].magFilter=linear?0x2601:0x2600;
        depth.state.textures[1].s=depth.state.textures[1].t=0x812f;
        aoCheck(projectorCapture(depth,packet,diagnostic) && packet.depthLinear==linear &&
            packet.depthWrapU==SkyTextureWrap::Clamp && depth.state.active==0x84c9,
            "raw normalized D24 and floating D32F/R32F receiver depth supports captured Point or Linear");
    }
    auto disabled=projectorMake(); disabled.state.error=0x0502;
    projectorFixture=&disabled; aoFixture=&disabled.state; AoApi missing;
    missing.glGetIntegerv=nullptr;
    aoCheck(captureProjectorShadowParameters(missing,0,{23,23,901,4},{64,32},{{false,false}},true,
        packet,diagnostic,true,true) && !packet.enabled && packet.validReceiver() && disabled.state.queries==0 &&
        disabled.state.selectorWrites==0 && disabled.state.error==0x0502,
        "no selected projector is valid neutral metadata with zero GL queries or writes");
}

void projectorNegative()
{
    using namespace firedodo_native;
    ProjectorShadowParameters packet; std::string diagnostic;
    const auto rejected=[&](ProjectorFixture fixture,const char* message) {
        packet.identity={23,23,901,4};
        aoCheck(!projectorCapture(fixture,packet,diagnostic) && packet.identity.frame==0 &&
            !packet.enabled && !packet.blurEnabled && fixture.state.active==0x84c9 && !diagnostic.empty(),message);
    };
    for(int kind=0;kind<4;++kind) {
        auto fixture=projectorMake(); auto& array=aoNamed(fixture.state,"shadow_matrix[0]");
        if(kind==0) array.type=0x8b5b;
        else if(kind==1) array.size=5;
        else if(kind==2) array.size=7;
        else array.name="inactive-array";
        aoCheck(!projectorCapture(fixture,packet,diagnostic) && packet.identity.frame==0 &&
            fixture.state.floatReads==0,"array MAT4[6] shape rejected before any uniform payload");
    }
    for(const char* name:{"shadow_clip","inv_proj","proj_shadow_res","screen_res",
        "spot_shadow_bias","spot_shadow_offset","cube_snapshot","rtx_replace_shadows",
        "rtx_shadow_penumbra","depthMap","normalMap","shadowMap4","shadowMap5"}) {
        auto wrongType=projectorMake(); aoNamed(wrongType.state,name).type=0x8b51;
        rejected(wrongType,"every linked projector uniform's exact type is mandatory");
        auto wrongSize=projectorMake(); aoNamed(wrongSize.state,name).size=2;
        rejected(wrongSize,"every scalar/vector/matrix/sampler has size one");
    }
    for(int kind=0;kind<12;++kind) {
        auto fixture=projectorMake();
        if(kind==0) fixture.state.program=8;
        else if(kind==1) fixture.state.linked=0;
        else if(kind==2) fixture.state.viewport[2]=63;
        else if(kind==3) aoNamed(fixture.state,"screen_res").values[1]=31;
        else if(kind==4) aoNamed(fixture.state,"cube_snapshot").integer=1;
        else if(kind==5) aoNamed(fixture.state,"rtx_replace_shadows").integer=2;
        else if(kind==6) aoNamed(fixture.state,"proj_shadow_res").values[0]=127.5f;
        else if(kind==7) aoNamed(fixture.state,"proj_shadow_res").values[0]=0;
        else if(kind==8) std::fill(aoNamed(fixture.state,"inv_proj").values.begin(),
            aoNamed(fixture.state,"inv_proj").values.end(),0.f);
        else if(kind==9) std::fill(aoNamed(fixture.state,"shadow_matrix[5]").values.begin(),
            aoNamed(fixture.state,"shadow_matrix[5]").values.end(),0.f);
        else if(kind==10) aoNamed(fixture.state,"spot_shadow_offset").values[0]=std::numeric_limits<float>::infinity();
        else aoNamed(fixture.state,"rtx_shadow_penumbra").values[0]=std::numeric_limits<float>::quiet_NaN();
        rejected(fixture,"bound program/frame resolution modes and finite nonsingular parameters required");
    }
    for(unsigned slot=0;slot<2;++slot) for(int kind=0;kind<15;++kind) {
        auto fixture=projectorMake(); const int unit=slot?5:4; auto& texture=fixture.state.textures[unit];
        if(kind==0) texture.minFilter=0x2600;
        else if(kind==1) texture.magFilter=0x2600;
        else if(kind==2) texture.minFilter=0x2703;
        else if(kind==3) texture.s=0x2901;
        else if(kind==4) texture.t=0x8370;
        else if(kind==5) texture.base=1;
        else if(kind==6) texture.compare=0;
        else if(kind==7) fixture.compareFunctions[unit]=0x0201;
        else if(kind==8) texture.format=0x8cac;
        else if(kind==9) texture.width=64;
        else if(kind==10) texture.sampler=9;
        else if(kind==11) texture.name=0;
        else if(kind==12) texture.swizzle[0]=0x1906;
        else if(kind==13) texture.bias=.1f;
        else texture.anisotropy=2;
        rejected(fixture,"selected D24 slot requires exact 2D linear LEQUAL clamp comparison policy");
    }
    for(int kind=0;kind<6;++kind) {
        auto fixture=projectorMake(); auto& texture=fixture.state.textures[4];
        if(kind==0) texture.minLod=.1f;
        else if(kind==1) texture.maxLod=-.1f;
        else if(kind==2) texture.minLod=std::numeric_limits<float>::quiet_NaN();
        else if(kind==3) aoNamed(fixture.state,"shadowMap4").integer=16;
        else if(kind==4) fixture.state.error=0x0502;
        else fixture.state.depthFunction=0x0203;
        rejected(fixture,"LOD/unit/preexisting errors and raw fullscreen state reject atomically");
    }
    for(int kind=0;kind<5;++kind) {
        auto fixture=projectorMake();
        if(kind==0) fixture.state.enabled.insert(0x0be2);
        else if(kind==1) fixture.state.enabled.erase(0x0b71);
        else if(kind==2) fixture.state.depthWrite=1;
        else if(kind==3) fixture.state.colorMask[3]=0;
        else fixture.state.cullFace=0x0404;
        rejected(fixture,"actual fullscreen blend depth output mask and cull admission retained");
    }
    for(bool normal:{false,true}) {
        auto fixture=projectorMake(); auto& texture=fixture.state.textures[normal?2:1];
        if(normal) texture.minFilter=texture.magFilter=0x2601;
        else texture.minFilter=0x2600;
        rejected(fixture,"normal remains PointClamp and depth never admits mixed filters");
    }
    for(unsigned invalid=0;invalid<3;++invalid) {
        auto fixture=projectorMake(); GrassIdentity identity{23,23,901,4}; Extent extent{64,32};
        if(invalid==0) identity.frame=0;
        else if(invalid==1) identity.frame=invalidCompletion;
        else extent.width=0;
        aoCheck(!projectorCapture(fixture,packet,diagnostic,{{false,false}},identity,extent) &&
            packet.identity.frame==0 && fixture.state.queries==0,"invalid neutral frame metadata rejects without GL work");
    }
    auto missing=projectorMake(); projectorFixture=&missing; aoFixture=&missing.state;
    AoApi incomplete; incomplete.glGetUniformIndices=nullptr;
    aoCheck(!captureProjectorShadowParameters(incomplete,7,{23,23,901,4},{64,32},{{true,false}},true,
        packet,diagnostic,true,true) && packet.identity.frame==0 && missing.state.queries==0,
        "missing required typed metadata entrypoint rejects active capture before queries");
    auto baseline=projectorMake();
    aoCheck(projectorCapture(baseline,packet,diagnostic),"query-failure baseline");
    const int queries=baseline.state.queries;
    for(int query=1;query<=queries;++query) {
        auto fixture=projectorMake(); fixture.state.failQuery=query;
        rejected(fixture,"every injected query failure clears output and restores selector");
    }
    auto retry=projectorMake();
    aoCheck(projectorCapture(retry,packet,diagnostic) && packet.validReceiver(),"good retry succeeds after all failures");
}
}

int main()
{
    projectorPositive(); projectorNegative();
    std::cout<<"PASS ProjectorShadow typed-state CPU capture checks="<<aoCheckCount
        <<" (no GPU, GL context or image readback)\n";
    return 0;
}
