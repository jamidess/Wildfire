// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure effective GL observations for the ordinary fullbright base pass.
#include "../firedodo_gl_fullbright_capture.h"
#pragma push_macro("main")
#undef main
#define main fullbrightUnusedPostCaptureMain
#include "firedodo_gl_post_bump_capture_test.cpp"
#undef main
#pragma pop_macro("main")
namespace fullbright_capture_test {
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock:post_bump_capture_test::Mock {
    Mock() { enabled[0x8037]=false; enabled[0xbe2]=false; depthWrite=1; locations.erase("texture0"); locations.erase("texture1"); locations["diffuseMap"]=6; unitsAt[6]=3;
        locations["minimum_alpha"]=9; uniforms[9]={}; uniforms[9][0]=.5f; integers[0x80c9]=0x302; integers[0x80c8]=0x303; integers[0x80cb]=0; integers[0x80ca]=0x303; integers[0x8e4f]=0x8e4e; }
    void indexed() { locations.erase("diffuseMap"); locations["tex0"]=6; locations["tex1"]=7; unitsAt[6]=3; unitsAt[7]=11; }
};
struct Captured {
    FullbrightDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{}; std::vector<std::uint32_t> textures,samplers; std::string diagnostic;
    bool capture(Mock& api,std::size_t count=1,bool skin=false,bool mask=false) { return captureFullbrightDrawState(api,Mock::program,state,pose,animation,count,textures,samplers,diagnostic,skin,mask,true); }
    void dirty() { textures={999}; samplers={999}; animation[0]=9; pose.modelView[0]=8; }
    bool empty() const { return textures.empty()&&samplers.empty()&&animation==std::array<float,16>{}&&pose.modelView==std::array<float,16>{}&&!diagnostic.empty(); }
};
static void reject(const std::function<void(Mock&)>& change,const char* label,std::size_t count=1,bool skin=false,bool mask=false) {
    Mock api; change(api); Captured result; result.dirty(); const auto active=api.active; check(!result.capture(api,count,skin,mask)&&result.empty()&&api.active==active,label);
}
static void run() {
    Mock api; Captured observed; check(observed.capture(api)&&observed.textures==std::vector<std::uint32_t>{301}&&observed.samplers==std::vector<std::uint32_t>{17}&&api.active==static_cast<int>(Mock::texture0+12),"ordinary fullbright captures actual linked nonzero texture/sampler and restores active unit");
    check(observed.pose.modelView[3]==7&&observed.animation[3]==.375f&&observed.pose.modelViewProjection[10]==.5f&&observed.pose.modelViewProjection[11]==.5f,"fullbright owns eye/clip/animated UV matrices without an invented normal uniform");
    check(observed.state.depthWrite&&observed.state.depthTest&&observed.state.depthFunction==0x203&&observed.state.colorWriteMask==7&&!observed.state.blendEnabled&&!observed.state.alphaMask,"ordinary opaque fullbright preserves captured RGB/depth write and non-mask state");
    Mock mask; Captured masked; check(masked.capture(mask,1,false,true)&&masked.state.alphaMask&&masked.state.minimumAlpha==.5f,"mask source captures exact linked raw texture-alpha cutoff without epsilon");
    Mock ordinary; ordinary.locations.erase("minimum_alpha"); Captured noCutoff; check(noCutoff.capture(ordinary)&&!noCutoff.state.alphaMask,"ordinary fullbright does not invent a cutoff uniform or shininess requirement");
    Mock weighted; weighted.locations.erase("modelview_projection_matrix"); Captured skin; check(skin.capture(weighted,1,true)&&skin.pose.modelView[3]==7,"actual weighted program observes projection/modelview without static MVP/normal dependencies");
    Mock indexed; indexed.indexed(); Captured palette; check(palette.capture(indexed,2)&&palette.textures==std::vector<std::uint32_t>({301,911})&&palette.samplers==std::vector<std::uint32_t>({17,29}),"indexed effective image/sampler bank remains ordered and independent");
    indexed.textures[11]=0; check(palette.capture(indexed,2)&&palette.textures[1]==0,"sparse unselected indexed image remains explicit for selected-triangle validation");
    Mock rgba; rgba.mask={{1,1,1,1}}; Captured all; check(all.capture(rgba)&&all.state.colorWriteMask==15,"full RGBA state remains representable; observer never normalizes glow alpha mask");
    reject([](Mock& a){a.current=43;},"foreign current program rejects atomically"); reject([](Mock& a){a.glGetUniformfv={};},"missing effective source entry refuses before metadata");
    reject([](Mock& a){a.locations.erase("projection_matrix");},"weighted separate projection is required",1,true);
    reject([](Mock& a){a.locations.erase("texture_matrix0");},"missing effective animation refuses");
    reject([](Mock& a){a.uniforms[3][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite UV matrix refuses");
    reject([](Mock& a){a.locations.erase("minimum_alpha");},"masked shader needs actual cutoff",1,false,true);
    reject([](Mock& a){a.uniforms[9][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite mask cutoff rejects atomically",1,false,true);
    reject([](Mock& a){a.uniforms[9][0]=1.1f;},"unsupported raw cutoff above one rejects",1,false,true);
    reject([](Mock& a){a.enabled[0x8037]=true;},"fullbright base does not inherit emboss offset"); reject([](Mock& a){a.enabled[0xb90]=true;},"stencil state cannot silently become ordinary draw");
    reject([](Mock& a){a.enabled[0xc11]=true;a.scissor[2]=99;},"clipping scissor refuses widened coverage");
    reject([](Mock& a){a.integers[0xb40]=0x1b01;},"wireframe refuses filled substitute"); reject([](Mock& a){a.depthRange[1]=.5;},"changed source depth range refuses");
    reject([](Mock& a){a.integers[0x935d]=0x935f;},"changed clip depth convention refuses"); reject([](Mock& a){a.uniforms[4][0]=1;},"active mirror main-view clipping rejects");
    reject([](Mock& a){a.integers[0x8e4f]=0x8e4d;},"source FIRST provoking convention cannot silently use last-corner image selection");
    reject([](Mock& a){a.unitsAt[6]=a.limit;},"sampler unit at actual limit refuses and restores active unit");
    reject([](Mock& a){a.failBinding=true;},"GL binding error clears metadata and restores unit"); reject([](Mock& a){a.failRestore=true;},"active restoration error prevents publication");
    reject([](Mock&) {},"nonindexed shader cannot consume multi-image palette",2);
    Mock corrected; Captured retry; corrected.enabled[0xb90]=true; check(!retry.capture(corrected),"invalid source initially rejects"); corrected.enabled[0xb90]=false; check(retry.capture(corrected)&&retry.textures[0]==301,"corrected actual source retries on same output");
    std::vector<FullbrightVertex> vertices(4); for(unsigned i=0;i<vertices.size();++i) { vertices[i].position={{static_cast<float>(i),0,.4f}}; vertices[i].uv={{static_cast<float>(i)/4,1}}; vertices[i].color={{153,204,89,128}}; }
    const std::vector<std::uint32_t> indices{0,2,1,3,1,2},lanes{0,1,0,1}; std::vector<FullbrightTextureBatch> batches;
    check(splitFullbrightTextureBatch(vertices,indices,lanes,2,batches)==GrassCheck::Ready&&batches.size()==2&&batches[0].textureIndex==1&&batches[1].textureIndex==0,
        "actual GL last provoking corner selects distinct contiguous image runs despite different flat corner lanes");
    for(unsigned run=0;run<2;++run) for(unsigned corner=0;corner<3;++corner) { const auto& actual=batches[run].vertices[batches[run].indices[corner]]; const auto& expected=vertices[indices[run*3+corner]];
        check(actual.position==expected.position&&actual.uv==expected.uv&&actual.color==expected.color&&actual.weights==expected.weights,"split compaction preserves each raw source corner and triangle order"); }
    auto invalid=indices; invalid[2]=4; check(splitFullbrightTextureBatch(vertices,invalid,lanes,2,batches)!=GrassCheck::Ready&&batches.empty(),"invalid selected source corner clears split output atomically");
    auto outside=lanes; outside[1]=2; check(splitFullbrightTextureBatch(vertices,indices,outside,2,batches)!=GrassCheck::Ready&&batches.empty(),"last-corner selected image outside owned palette fails without dropping primitive");
    std::cout<<"[PASS] Ordinary fullbright GL capture CPU/mock="<<checks<<" GLcalls=mock GPU=0 sourceBindingsMutated=0"<<std::endl;
}
}
int main() { fullbright_capture_test::run(); return 0; }
