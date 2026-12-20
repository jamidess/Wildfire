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
#include "../firedodo_gl_directional_shadow_capture.h"
#include "../firedodo_native_simple.h"

static void skinPaletteCapture()
{
    using namespace firedodo_native;
    struct Api
    {
        std::function<void(std::uint32_t,std::uint32_t,int*)> glGetProgramiv;
        std::function<void(std::uint32_t,std::uint32_t,int,int*,int*,std::uint32_t*,char*)> glGetActiveUniform;
        std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
        std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
        std::function<unsigned()> glGetError;
    } api;
    std::array<std::array<float,12>,110> uploaded{};
    for(unsigned joint=0;joint<uploaded.size();++joint) for(unsigned lane=0;lane<12;++lane)
        uploaded[joint][lane]=float(joint)*.125f+float(lane)*.25f;
    int linked=1,uniformCount=2,nameCapacity=32,arraySize=110,missingElement=-1,readError=-1,metadataError=-1;
    std::uint32_t type=0x8b68,error=0;
    bool present=true,duplicate=false,invalidLength=false;
    unsigned reads=0,locations=0;
    api.glGetProgramiv=[&](std::uint32_t program,std::uint32_t name,int* value)
    {
        require(program==97,"skin palette explicit effective program");
        if(name==0x8b82) *value=linked;
        else if(name==0x8b86) *value=uniformCount;
        else { require(name==0x8b87,"bounded active-uniform name capacity"); *value=nameCapacity; }
        if(static_cast<int>(name)==metadataError) error=0x502;
    };
    api.glGetActiveUniform=[&](std::uint32_t program,std::uint32_t index,int capacity,int* length,int* size,std::uint32_t* uniformType,char* name)
    {
        require(program==97&&capacity==nameCapacity,"skin palette checked active-uniform metadata");
        const std::string text=present&&(index==1||duplicate)?"matrixPalette[0]":"unrelated_matrix";
        require(text.size()<static_cast<std::size_t>(capacity),"mock name fits actual metadata allocation");
        std::copy(text.begin(),text.end(),name); name[text.size()]=0;
        *length=invalidLength?capacity:static_cast<int>(text.size()); *size=arraySize; *uniformType=type;
    };
    api.glGetUniformLocation=[&](std::uint32_t program,const char* name)
    {
        require(program==97,"skin element program"); ++locations;
        const std::string text(name),prefix="matrixPalette[";
        require(text.substr(0,prefix.size())==prefix&&text.back()==']',"explicit array element location, no guessed location arithmetic");
        const int joint=std::stoi(text.substr(prefix.size()));
        require(joint>=0&&joint<110,"stock global joint bound");
        return joint==missingElement?-1:joint*13+7;
    };
    api.glGetUniformfv=[&](std::uint32_t program,int location,float* value)
    {
        require(program==97&&location>=7&&(location-7)%13==0,"actual noncontiguous uniform location");
        const auto joint=static_cast<unsigned>((location-7)/13); ++reads;
        require(joint<110,"twelve lanes of the proven mat3x4 element");
        std::copy(uploaded[joint].begin(),uploaded[joint].end(),value);
        if(static_cast<int>(joint)==readError) error=0x502;
    };
    api.glGetError=[&]() { const auto value=error; error=0; return value; };
    SkinPalette output; std::string diagnostic;
    const auto capture=[&]() { reads=locations=0; return captureDirectionalShadowSkinPalette(api,97,output,diagnostic); };
    require(capture()&&output.joints.size()==110&&reads==110&&locations==110,
        "every effective linked palette entry is read, including the retained tail after a short upload");
    for(unsigned joint=0;joint<110;++joint)
        require(output.joints[joint]==skinJointFromOpenGL(uploaded[joint]),"all owned mat3x4 lanes transposed once");
    const auto owned=output.joints;
    for(unsigned joint=0;joint<4;++joint) uploaded[joint].fill(-3.f);
    require(capture()&&output.joints[0]!=owned[0]&&output.joints[109]==owned[109],
        "short prefix replacement preserves exact previous program tail without identity padding");
    uploaded[109].fill(77.f);
    require(output.joints[109]==owned[109],"later source mutation cannot alter an owned palette");
    const auto failed=[&](const std::string& expected,bool noMatrixRead=false)
    {
        output.joints=owned;
        require(!capture()&&output.joints.empty()&&diagnostic==expected&&(!noMatrixRead||reads==0),
            "fail-atomic skin capture: "+expected);
    };
    linked=0; failed("shadow-skin-palette-program-metadata",true); linked=1;
    metadataError=0x8b86; failed("shadow-skin-palette-program-metadata",true); metadataError=-1;
    nameCapacity=4097; failed("shadow-skin-palette-program-metadata",true); nameCapacity=32;
    uniformCount=4097; failed("shadow-skin-palette-program-metadata",true); uniformCount=2;
    type=0x8b5c; failed("shadow-skin-palette-type-or-extent",true); type=0x8b68;
    arraySize=109; failed("shadow-skin-palette-type-or-extent",true); arraySize=110;
    present=false; failed("missing-shadow-skin-palette-uniform",true); present=true;
    duplicate=true; failed("shadow-skin-palette-type-or-extent",true); duplicate=false;
    invalidLength=true; failed("shadow-skin-palette-uniform-metadata",true); invalidLength=false;
    missingElement=109; failed("missing-shadow-skin-palette-element:109"); missingElement=-1;
    readError=108; failed("shadow-skin-palette-query:108"); readError=-1;
    uploaded[108][11]=std::numeric_limits<float>::quiet_NaN();
    failed("nonfinite-shadow-skin-palette-element:108"); uploaded[108][11]=0;
    const auto originalQuery=api.glGetActiveUniform; api.glGetActiveUniform={};
    failed("missing-shadow-skin-palette-entry-point",true); api.glGetActiveUniform=originalQuery;
    output.joints=owned;
    require(!captureDirectionalShadowSkinPalette(api,0,output,diagnostic)&&output.joints.empty()&&
        diagnostic=="missing-shadow-skin-palette-entry-point","zero program is rejected before uniform reads");
    std::cout<<"[PASS] Effective GL skin palette: exact 110 retained entries, short prefix uploads, owned tail, metadata-sized twelve-float reads, noncontiguous locations and atomic early/late failures"<<std::endl;
}

int main()
{
    skinPaletteCapture();
    using namespace firedodo_native;
    using firedodo_alpha_capture_test::State;
    struct Api:firedodo_alpha_capture_test::Api
    {
        std::function<void(std::uint32_t,float*)> glGetFloatv;
        std::function<void(std::uint32_t,double*)> glGetDoublev;
        explicit Api(State& state):firedodo_alpha_capture_test::Api(state) {}
    };
    State input; Api api(input); DirectionalShadowDrawState state; GrassDrawMatrices matrices;
    std::array<float,16> animation{}; std::vector<std::uint32_t> names,samplers; std::string diagnostic;
    float factor=.375f,units=-1.5f,clamp=0; std::array<double,2> range{{0,1}};
    std::array<int,4> viewport{{0,0,32,32}},scissor{{0,0,32,32}};
    const auto originalInteger=api.glGetIntegerv;
    api.glGetIntegerv=[&](std::uint32_t name,int* output)
    {
        if(name==0xba2) std::copy(viewport.begin(),viewport.end(),output);
        else if(name==0xc10) std::copy(scissor.begin(),scissor.end(),output);
        else originalInteger(name,output);
    };
    api.glGetFloatv=[&](std::uint32_t name,float* output)
    {
        require(name==0x8038 || name==0x2a00 || name==0x8e1b,"only effective shadow offset queries");
        *output=name==0x8038?factor:name==0x2a00?units:clamp;
    };
    api.glGetDoublev=[&](std::uint32_t name,double* output)
        { require(name==0xb70,"actual shadow depth range"); std::copy(range.begin(),range.end(),output); };
    const auto reset=[&]()
    {
        input=State(); input.poisonCorePolygonTail=true;
        input.enabled[0x864f]=true; input.enabled[0x8037]=false;
        input.enabled[0x8c89]=false; input.enabled[0xc11]=false;
        for(unsigned plane=0;plane<8;++plane) input.enabled[0x3000+plane]=false;
        input.integers[0x935c]=0x8ca1; input.integers[0x935d]=0x935e;
        input.integers[0xb74]=0x201; input.depthWrite=true;
        input.uniforms.erase("normal_matrix"); input.uniforms.erase("waterPlane"); input.uniforms.erase("waterSign");
        input.uniforms.erase("shadow_target_width"); input.uniforms.erase("diffuse_color");
        factor=.375f; units=-1.5f; clamp=0; range={{0,1}};
        viewport={{0,0,32,32}}; scissor={{0,0,32,32}};
    };
    const auto capture=[&](DirectionalShadowMask mask,bool rigged=false,std::size_t palette=2)
    {
        return captureDirectionalShadowDrawState(api,97,mask,rigged,palette,state,matrices,animation,
            names,samplers,diagnostic,0x1p-23f,true,true,{32,32});
    };
    const auto atomic=[&]() { return names.empty()&&samplers.empty()&&matrices.modelViewProjection==std::array<float,16>{}&&input.active==0x84c0+7; };
    reset(); input.uniforms.erase("modelview_matrix"); input.uniforms.erase("texture_matrix0"); input.uniforms.erase("minimum_alpha");
    require(capture(DirectionalShadowMask::Opaque)&&names.empty()&&samplers.empty()&&state.depthClamp&&state.depthTest&&state.depthWrite&&
        state.depthFunction==0x201&&input.normalQueries==0&&input.active==0x84c0+7,
        "opaque source needs no image, UV, normal, color, width or static modelview uniform");
    require(matrices.modelViewProjection[8]==3.5f&&matrices.modelViewProjection[11]==15.5f,
        "opaque caster clip is transposed and z converted once");
    reset(); require(capture(DirectionalShadowMask::LegacyMask)&&names==std::vector<std::uint32_t>{301,911}&&
        samplers==std::vector<std::uint32_t>{17,29}&&animation[3]==.75f&&animation[7]==-.25f&&
        state.minimumAlpha==.004f&&input.active==0x84c0+7,
        "Legacy captures actual linked raw mask cutoff and shuffled indexed units plus atlas animation");
    reset(); input.add("diffuseMap",{},11);
    require(capture(DirectionalShadowMask::LegacyMask,false,8)&&names==std::vector<std::uint32_t>{911},
        "actual nonindexed/tree sampler overrides unrelated texture-list metadata");
    reset(); input.textures[11]=0;
    require(capture(DirectionalShadowMask::LegacyMask)&&names==std::vector<std::uint32_t>{301,0},
        "unused sparse indexed image slot remains absent until referenced owned triangles are admitted");
    reset(); input.uniforms.erase("tex1");
    require(capture(DirectionalShadowMask::LegacyMask)&&names==std::vector<std::uint32_t>{301,0},
        "unused optimized indexed sampler slot remains absent rather than rejecting genuine drawn geometry");
    reset(); input.add("diffuseMap",{},3);
    input.add("texture_base_color_transform[0]",{.7f,1.3f,.45f,0});
    input.add("texture_base_color_transform[1]",{.2f,-.4f,0,0});
    require(capture(DirectionalShadowMask::PbrMask)&&state.baseColorTransform==std::array<float,8>{{.7f,1.3f,.45f,0,.2f,-.4f,0,0}}&&
        names==std::vector<std::uint32_t>{301},"PBR owns both actual KHR rows and diffuse sampler");
    const auto owned=state; input.uniforms["texture_base_color_transform[0]"].values[0]=99;
    require(state.baseColorTransform==owned.baseColorTransform,"captured KHR material is deep owned");
    reset(); input.add("projection_matrix",{2,0,0,0,0,3,0,0,0,0,4,0,0,0,-1,1});
    require(capture(DirectionalShadowMask::LegacyMask,true)&&matrices.modelView[3]==13&&matrices.modelViewProjection[0]==2,
        "rigged shadow captures separate uploaded modelview and projection");
    reset(); input.enabled[0x8037]=true; input.integers[0xb46]=0x900; input.enabled[0xb44]=false;
    require(capture(DirectionalShadowMask::Opaque)&&state.polygonOffsetFill&&state.polygonOffsetUnits==-1.5f&&
        state.polygonOffsetFactor==.375f&&state.polygonOffsetDepthUnit==0x1p-23f&&!state.cullEnabled&&state.frontFace==0x900,
        "effective float units, measured bias unit, CW and disabled culling are preserved");
    reset(); range={{.2,.8}};
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"nondefault depth range rejected atomically");
    reset(); input.integers[0x935d]=0x935f;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"zero-to-one GL clip source rejected before double z conversion");
    reset(); input.integers[0x935c]=0x8ca2;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"upper-left GL origin rejected rather than invent caster orientation");
    reset(); input.enabled[0x8037]=true; clamp=.001f;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"nonzero effective offset clamp rejected");
    reset(); input.uniforms["tex1"].unit=input.maxUnits;
    require(!capture(DirectionalShadowMask::LegacyMask)&&atomic(),"late sampler error restores active unit and all outputs");
    reset(); input.uniforms["texture_matrix0"].values[5]=std::numeric_limits<float>::infinity();
    require(!capture(DirectionalShadowMask::LegacyMask)&&atomic(),"nonfinite atlas transform rejected atomically");
    reset(); input.enabled[0xb90]=true;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"unrepresented stencil test rejected");
    reset(); input.polygonFront=0x1b01;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"nonfilled core polygon mode rejected");
    reset(); input.enabled[0x8c89]=true;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"unrepresented rasterizer discard rejected");
    reset(); input.enabled[0x3004]=true;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"unrepresented user clip distance rejected");
    reset(); viewport[0]=1;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic()&&diagnostic=="unsupported-shadow-cropped-viewport",
        "offset viewport cannot be replayed as full cascade extent");
    reset(); viewport[3]=31;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic(),"partial cascade viewport rejects");
    reset(); input.enabled[0xc11]=true; scissor={{-8,-7,60,60}};
    require(capture(DirectionalShadowMask::Opaque),"enabled scissor which contains full actual viewport is harmless");
    reset(); input.enabled[0xc11]=true; scissor[2]=16;
    require(!capture(DirectionalShadowMask::Opaque)&&atomic()&&diagnostic=="unsupported-shadow-cropped-scissor",
        "cropped actual scissor cannot invent full caster coverage");
    reset(); input.failedUniform="minimum_alpha";
    require(!capture(DirectionalShadowMask::LegacyMask)&&atomic(),"actual GL uniform query error leaves no partial source");
    // This is the exact production adapter compaction step: inactive range
    // slots never reach owned shadow admission, but triangle order is exact.
    std::vector<GrassVertex> vertices(6); std::vector<std::uint32_t> indices{4,1,5,5,1,4},slots(6);
    for(auto& vertex:vertices) { vertex.position={{0,0,0}}; vertex.weights={{.25f,1.25f,2.25f,3.25f}}; }
    vertices[0].position[0]=std::numeric_limits<float>::quiet_NaN();
    vertices[2].weights[1]=std::numeric_limits<float>::infinity();
    vertices[4].position[0]=4; vertices[1].position[0]=1; vertices[5].position[0]=5;
    std::vector<SimpleTextureBatch> groups;
    require(splitSimpleTextureBatch(vertices,indices,slots,1,groups)==GrassCheck::Ready&&groups.size()==1&&
        groups[0].vertices.size()==3&&groups[0].indices==std::vector<std::uint32_t>{0,1,2,2,1,0}&&
        groups[0].vertices[0].position[0]==4&&groups[0].vertices[1].position[0]==1&&groups[0].vertices[2].position[0]==5,
        "actual index compaction drops inactive NaN position/weights and preserves every triangle and first-use vertex order");
    std::cout<<"[PASS] Directional shadow GL capture: opaque inactive inputs, indexed/tree/PBR effective mask sources, owned KHR/atlas transforms, rigged matrices, measured float bias, core polygon state and atomic admission/state restoration"<<std::endl;
}
