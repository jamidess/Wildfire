// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
static void require(bool ok,const std::string& message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}
#include "firedodo_native_alpha_blend_capture_test.h"
#include "../firedodo_gl_glow_capture.h"
int main()
{
    using namespace firedodo_native;
    using firedodo_alpha_capture_test::State;
    struct Api:firedodo_alpha_capture_test::Api
    {
        std::function<void(std::uint32_t,std::uint32_t,int*)> glGetTextureParameteriv;
        std::function<void(std::uint32_t,float*)> glGetFloatv;
        std::function<void(std::uint32_t,std::uint32_t,std::uint32_t,int*)> glGetFramebufferAttachmentParameteriv;
        explicit Api(State& state):firedodo_alpha_capture_test::Api(state) {}
    };
    State source; Api api(source); GlowDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{};
    const auto originalBoolean=api.glGetBooleanv;
    api.glGetBooleanv=[&](std::uint32_t name,unsigned char* output) {
        originalBoolean(name,output);
        if(name==0xc23) output[3]=source.colorMaskAlpha?1:0;
    };
    std::vector<std::uint32_t> images,samplers; std::string diagnostic,failedSwizzle;
    float offsetFactor=-1,offsetUnits=-1,calibratedUnit=0x1p-23f; bool failedOffsetQuery=false;
    std::array<std::array<int,4>,2> swizzles{{{{6406,6403,1,6404}},{{0,6405,6404,1}}}};
    const auto reset=[&](bool pbr)
    {
        source=State(); source.integers[0x80c9]=0; source.integers[0x80c8]=1;
        source.integers[0x80cb]=1; source.integers[0x80ca]=1;
        for(const char* field:{"modelview_matrix","minimum_alpha","waterPlane","waterSign","normal_matrix","mirror_flag"}) source.uniforms.erase(field);
        source.poisonCorePolygonTail=true; source.colorMask=false; source.colorMaskAlpha=true;
        source.enabled[0x8037]=false; source.integers[0xd56]=24; source.integers[0x8ca6]=0;
        offsetFactor=-1; offsetUnits=-1; calibratedUnit=0x1p-23f; failedOffsetQuery=false;
        api.glGetFloatv=[&](std::uint32_t name,float* output)
        {
            require(name==0x8038||name==0x2a00,"glow queries effective polygon-offset factor/units");
            *output=name==0x8038?offsetFactor:offsetUnits;
            if(failedOffsetQuery) source.error=0x502;
        };
        api.glGetFramebufferAttachmentParameteriv=[&](std::uint32_t target,std::uint32_t attachment,std::uint32_t name,int* output)
        {
            require(target==0x8ca9&&name==0x8216&&attachment==static_cast<std::uint32_t>(source.integers[0x8ca6]?0x8d00:0x1801),
                "glow reads actual core draw framebuffer depth attachment precision without rebinding");
            *output=source.integers[0xd56];
        };
        if(pbr)
        {
            source.add("minimum_alpha",{.417f}); source.add("emissiveColor",{.7f,1.3f,.5f});
            source.add("texture_base_color_transform[0]",{.5f,.75f,.37f,0});
            source.add("texture_base_color_transform[1]",{.125f,-.25f,0,0});
            source.add("texture_emissive_transform[0]",{-.7f,1.2f,-.45f,0});
            source.add("texture_emissive_transform[1]",{.3f,.2f,0,0});
            source.add("diffuseMap",{},3); source.add("emissiveMap",{},11);
        }
        failedSwizzle.clear();
        api.glGetTextureParameteriv=[&](std::uint32_t texture,std::uint32_t name,int* output)
        {
            require((texture==301||texture==911)&&name==0x8e46,"glow queries actual named texture swizzle");
            std::copy(swizzles[texture==301?0:1].begin(),swizzles[texture==301?0:1].end(),output);
            if((texture==301&&failedSwizzle=="base")||(texture==911&&failedSwizzle=="emission")) source.error=0x502;
        };
    };
    const auto capture=[&](bool pbr=false,bool skinned=false,std::size_t palette=2)
        { return captureGlowDrawState(api,97,pbr,state,pose,animation,palette,images,samplers,diagnostic,skinned,calibratedUnit); };
    const auto empty=[&]() { return !state.pbr&&images.empty()&&samplers.empty()&&animation==std::array<float,16>{}&&source.active==0x84c0+7; };
    reset(false);
    require(capture()&&images==std::vector<std::uint32_t>{301,911}&&samplers==std::vector<std::uint32_t>{17,29}&&
        pose.modelView==std::array<float,16>{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}&&
        source.normalQueries==0&&source.active==0x84c0+7&&state.minimumAlpha==0,
        "Simple glow captures optimized modelview identity, no normal/water/min-alpha queries, indexed sampler and alpha-only color mask");
    require(state.raster.blendSource==0&&state.raster.blendDestination==1&&state.raster.alphaBlendSource==1&&state.raster.alphaBlendDestination==1&&
        state.colorWriteMask==8&&!state.polygonOffsetFill&&state.raster.cullMode==AlphaBlendCullMode::Back&&!state.raster.depthWrite&&animation[3]==.75f&&animation[7]==-.25f,
        "Simple glow keeps effective alpha additive state and animated atlas before teardown");
    reset(false); source.integers[0x80c9]=1; source.enabled[0x8037]=true;
    require(capture()&&state.colorWriteMask==8&&state.raster.blendSource==1&&state.polygonOffsetFill&&
        state.polygonOffsetFactor==-1&&state.polygonOffsetUnits==-1&&state.polygonOffsetDepthBits==24&&state.polygonOffsetDepthUnit==calibratedUnit,
        "actual opaque Simple GL_ONE/ONE alpha-only mask and D24 polygon offset captured without normalizing state");
    reset(false); source.enabled[0x8037]=true; source.integers[0x8ca6]=77;
    require(capture()&&state.polygonOffsetDepthBits==24,"named core draw framebuffer uses depth attachment rather than default depth enum");
    reset(true); source.enabled[0xbe2]=false;
    require(capture(true)&&!state.raster.blendEnabled&&state.colorWriteMask==8,
        "actual opaque PBR inherited disabled blend remains replacement, not additive");
    reset(true); source.integers[0x80c9]=source.integers[0x80cb]=0x302;
    source.integers[0x80c8]=source.integers[0x80ca]=0x303;
    require(capture(true)&&state.raster.alphaBlendSource==0x302&&state.raster.alphaBlendDestination==0x303,
        "actual alpha-only inherited BT_ALPHA factors retained if active");
    reset(true);
    require(capture(true)&&state.pbr&&state.minimumAlpha==.417f&&state.emissiveColor==std::array<float,3>{{.7f,1.3f,.5f}}&&
        state.textureTransforms[0]==std::array<float,8>{{.5f,.75f,.37f,0,.125f,-.25f,0,0}}&&
        state.textureTransforms[1]==std::array<float,8>{{-.7f,1.2f,-.45f,0,.3f,.2f,0,0}}&&
        state.textureSwizzles[0]==std::array<std::uint32_t,4>{{6406,6403,1,6404}}&&
        state.textureSwizzles[1]==std::array<std::uint32_t,4>{{0,6405,6404,1}},
        "PBR glow owns two role transforms, factors, exact cutoff and actual swizzles");
    const auto owned=state; source.uniforms["emissiveColor"].values[0]=99;
    require(state.emissiveColor==owned.emissiveColor,"captured glow material values own caller data");
    reset(true); source.uniforms["minimum_alpha"].values[0]=-1;
    require(capture(true)&&state.minimumAlpha==-1,"actual OPAQUE/BLEND PBR negative cutoff is preserved");
    reset(true); source.add("projection_matrix",{2,0,0,0,0,3,0,0,0,0,4,0,0,0,-1,1});
    source.add("modelview_matrix",{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16}); source.depthWrite=true;
    require(capture(true,true)&&state.raster.depthWrite&&pose.modelView[3]==13&&pose.modelViewProjection[0]==2,
        "rigged PBR glow captures separate modelview/projection rather than optimized static MVP");
    reset(false); source.add("diffuseMap",{},11);
    require(capture(false,false,1)&&images==std::vector<std::uint32_t>{911},"Simple nonindexed fallback queries actual diffuseMap binding");
    reset(false); source.add("projection_matrix",{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1});
    require(!capture(false,true)&&diagnostic=="missing-uniform:modelview_matrix"&&empty(),"rigged glow requires actual modelview");
    reset(true); source.failedUniform="texture_emissive_transform[1]";
    require(!capture(true)&&diagnostic=="uniform-query:texture_emissive_transform[1]"&&empty(),"late KHR query error rejects atomically");
    reset(true); source.uniforms["emissiveColor"].values[2]=std::numeric_limits<float>::infinity();
    require(!capture(true)&&empty(),"nonfinite emission factor rejects atomically");
    reset(true); source.uniforms["emissiveMap"].unit=source.maxUnits;
    require(!capture(true)&&diagnostic=="glow-sampler-unit:emissiveMap"&&empty(),"late emission sampler failure restores active texture");
    reset(true); source.textures[11]=0;
    require(!capture(true)&&diagnostic=="effective-glow-texture-binding:emissiveMap"&&empty(),"missing actual PBR texture rejected without dummy pixels");
    reset(true); failedSwizzle="emission";
    require(!capture(true)&&diagnostic=="glow-swizzle-query:emissiveMap"&&empty(),"late swizzle read error atomic/restored");
    reset(true); swizzles[1][2]=999;
    require(!capture(true)&&diagnostic=="invalid-glow-texture-swizzle"&&empty(),"invalid effective role swizzle rejected");
    swizzles[1][2]=6404;
    reset(false); source.integers[0x80c9]=1; source.colorMask=true;
    require(!capture()&&diagnostic=="unsupported-glow-draw-state"&&empty(),"RGB-changing blend is outside alpha-only glow contract");
    reset(false); source.integers[0x883d]=999;
    require(!capture()&&empty(),"non-additive glow alpha equation rejected");
    reset(false); source.enabled[0x8037]=true; offsetUnits=-.5f;
    require(!capture()&&empty(),"fractional polygon-offset units cannot silently round to native integral packet");
    reset(false); source.enabled[0x8037]=true; offsetFactor=std::numeric_limits<float>::infinity();
    require(!capture()&&empty(),"nonfinite polygon-offset factor rejected atomically");
    reset(false); source.enabled[0x8037]=true; offsetUnits=2147483648.f;
    require(!capture()&&empty(),"polygon-offset units outside int32 reject before narrowing");
    reset(false); source.enabled[0x8037]=true; failedOffsetQuery=true;
    require(!capture()&&empty(),"GL polygon-offset query error rejected atomically");
    reset(false); source.enabled[0x8037]=true; source.integers[0xd56]=0;
    require(!capture()&&empty(),"enabled polygon offset needs actual drawable depth precision");
    reset(false); source.enabled[0x8037]=true; api.glGetFloatv={};
    require(!capture()&&empty(),"enabled polygon offset refuses missing float query entry point");
    reset(false); source.enabled[0x8037]=true; calibratedUnit=0;
    require(!capture()&&empty(),"offset capture refuses absent actual-context depth unit calibration");
    reset(false); source.enabled[0x8037]=true; calibratedUnit=std::numeric_limits<float>::infinity();
    require(!capture()&&empty(),"offset capture refuses nonfinite calibration before emitting any state");
    reset(false); source.colorMaskAlpha=false;
    require(!capture()&&diagnostic=="disabled-glow-alpha-write"&&empty(),"disabled actual alpha write rejected");
    reset(false); source.polygonFront=0x1b01;
    require(!capture()&&diagnostic=="unsupported-glow-polygon-mode"&&empty(),"effective polygon line mode rejected in core profile");
    reset(false); source.failedInteger=0x8919;
    require(!capture()&&empty(),"late indexed sampler-object failure atomic/restored");
    reset(false); source.uniforms["tex1"].unit=source.maxUnits;
    require(!capture()&&empty(),"late indexed palette slot failure atomic/restored");
    std::cout<<"[PASS] Glow capture mocks: optimized Simple/static/rigged uniforms, actual indexed/PBR sampler roles, alpha-only blend/mask/depth/cull, owned factors/transforms/swizzles, atomic errors and active-unit restoration"<<std::endl;
}
