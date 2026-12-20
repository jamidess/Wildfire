// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Pure controlled observation of the actual post-deferred emboss draw state.
#include "../firedodo_gl_post_bump_capture.h"
#include <algorithm>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

namespace post_bump_capture_test {
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock {
    static constexpr std::uint32_t program=42,texture0=0x84c0;
    int active=texture0+12,current=program,error=0,limit=16,depthBits=24,depthType=0x8c17;
    bool core=true,failBinding=false,failRestore=false; float factor=-1,units=-1,clamp=0;
    std::string failUniform; std::map<std::string,int> locations;
    std::map<int,std::array<float,16>> uniforms; std::map<int,int> unitsAt;
    std::map<std::uint32_t,int> integers; std::map<std::uint32_t,bool> enabled;
    std::map<int,int> textures{{3,301},{11,911}},samplers{{3,17},{11,29}};
    std::array<int,4> viewport{{10,20,100,80}},scissor{{10,20,100,80}};
    std::array<unsigned char,4> mask{{1,1,1,0}}; unsigned char depthWrite=0;
    std::array<double,2> depthRange{{0,1}}; std::vector<std::uint32_t> activations;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,unsigned,int*)> glGetIntegeri_v;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<void(std::uint32_t,unsigned,unsigned char*)> glGetBooleani_v;
    std::function<void(std::uint32_t,float*)> glGetFloatv;
    std::function<void(std::uint32_t,double*)> glGetDoublev;
    std::function<void(std::uint32_t,std::uint32_t,std::uint32_t,int*)> glGetFramebufferAttachmentParameteriv;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<unsigned char(std::uint32_t,unsigned)> glIsEnabledi;
    std::function<void(std::uint32_t)> glActiveTexture; std::function<unsigned()> glGetError;
    Mock() {
        const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        locations={{"modelview_projection_matrix",1},{"modelview_matrix",2},{"texture_matrix0",3},{"mirror_flag",4},
            {"projection_matrix",5},{"texture0",6},{"texture1",7},{"has_planar_mirror",8}};
        uniforms[1]=uniforms[2]=uniforms[3]=uniforms[5]=identity; uniforms[2][12]=7; uniforms[3][12]=.375f; uniforms[4]={}; uniforms[8]={};
        unitsAt[6]=3; unitsAt[7]=11;
        integers={{0xb74,0x203},{0xb45,0x405},{0xb46,0x901},{0x80c9,0x306},{0x80c8,0x300},{0x80cb,0x306},{0x80ca,0x300},
            {0x8009,0x8006},{0x883d,0x8006},{0xb40,0x1b02},{0x8ca6,77},{0x935c,0x8ca1},{0x935d,0x935e},{0x8825,4},{0x8ce0,0x8ce0}};
        enabled={{0xb71,true},{0xbe2,true},{0xb44,true},{0x8037,true}};
        glGetUniformLocation=[this](std::uint32_t p,const char* name) { if(p!=program) { error=0x501; return -1; }
            if(failUniform==name) error=0x502; const auto found=locations.find(name); return found==locations.end()?-1:found->second; };
        glGetUniformfv=[this](std::uint32_t p,int location,float* output) { if(p!=program||!uniforms.count(location)) { error=0x502; return; }
            std::copy_n(uniforms[location].begin(),location==4||location==8?1u:16u,output); };
        glGetUniformiv=[this](std::uint32_t p,int location,int* output) { if(p!=program||!unitsAt.count(location)) { error=0x502; return; } *output=unitsAt[location]; };
        glGetIntegerv=[this](std::uint32_t name,int* output) { if(name==0x8b8d) *output=current;
            else if(name==0x84e0) *output=active; else if(name==0x8b4d) *output=limit; else if(name==0x9126) *output=core?1:2;
            else if(name==0xb40) { output[0]=integers[name]; output[1]=core?999:integers[name]; }
            else if(name==0xba2||name==0xc10) { const auto& value=name==0xba2?viewport:scissor; std::copy(value.begin(),value.end(),output); }
            else if(name==0x8069||name==0x8919) { const int at=active-static_cast<int>(texture0); *output=name==0x8069?textures[at]:samplers[at]; if(failBinding) error=0x502; }
            else if(integers.count(name)) *output=integers[name]; else { error=0x500; *output=0; } };
        glGetIntegeri_v=[this](std::uint32_t name,unsigned index,int* output) { if(index) { error=0x501; return; }
            if(name==0xc10||name==0xba2) { const auto& value=name==0xc10?scissor:viewport; std::copy(value.begin(),value.end(),output); }
            else if(integers.count(name)) *output=integers[name]; else { error=0x500; *output=0; } };
        glGetBooleanv=[this](std::uint32_t name,unsigned char* output) { if(name==0xb72) *output=depthWrite;
            else if(name==0xc23) std::copy(mask.begin(),mask.end(),output); else if(name==0x8e24) *output=0; else error=0x500; };
        glGetBooleani_v=[this](std::uint32_t name,unsigned index,unsigned char* output) { if(name!=0xc23||index) { error=0x500; return; } std::copy(mask.begin(),mask.end(),output); };
        glGetFloatv=[this](std::uint32_t name,float* output) { if(name==0x8038) *output=factor; else if(name==0x2a00) *output=units;
            else if(name==0x8e1b) *output=clamp; else error=0x500; };
        glGetDoublev=[this](std::uint32_t name,double* output) { if(name==0xb70) std::copy(depthRange.begin(),depthRange.end(),output); else error=0x500; };
        glGetFramebufferAttachmentParameteriv=[this](std::uint32_t target,std::uint32_t attachment,std::uint32_t name,int* output) {
            if(target!=0x8ca9||attachment!=(integers[0x8ca6]?0x8d00u:0x1801u)) { error=0x500; return; }
            if(name==0x8216) *output=depthBits; else if(name==0x8211) *output=depthType; else error=0x500; };
        glIsEnabled=[this](std::uint32_t name) { return static_cast<unsigned char>(enabled[name]?1:0); };
        glIsEnabledi=[this](std::uint32_t name,unsigned index) { if(index) { error=0x501; return static_cast<unsigned char>(0); } return static_cast<unsigned char>(enabled[name]?1:0); };
        glActiveTexture=[this](std::uint32_t value) { activations.push_back(value); active=static_cast<int>(value); if(failRestore&&value==texture0+12) error=0x502; };
        glGetError=[this]() { const auto result=static_cast<unsigned>(error); error=0; return result; };
    }
};
struct Captured {
    PostBumpDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{};
    std::array<std::uint32_t,2> textures{},samplers{}; std::string diagnostic;
    bool capture(Mock& api,bool skin=false,float unit=0x1p-23f) {
        return capturePostBumpDrawState(api,Mock::program,state,pose,animation,textures,samplers,diagnostic,skin,unit,true,true); }
    void dirty() { textures={{999,999}}; samplers={{999,999}}; animation[0]=9; pose.modelView[0]=8; }
    bool empty() const { return textures==std::array<std::uint32_t,2>{}&&samplers==std::array<std::uint32_t,2>{}&&animation==std::array<float,16>{}&&
        pose.modelView==std::array<float,16>{}&&!diagnostic.empty(); }
};
static void reject(const std::function<void(Mock&)>& configure,const char* label,bool skin=false,float unit=0x1p-23f) {
    Mock api; configure(api); Captured output; output.dirty(); const auto active=api.active;
    check(!output.capture(api,skin,unit)&&output.empty()&&api.active==active,label);
}
static void run() {
    Mock api; Captured output; check(output.capture(api)&&output.textures==std::array<std::uint32_t,2>{{301,911}}&&
        output.samplers==std::array<std::uint32_t,2>{{17,29}}&&api.active==static_cast<int>(Mock::texture0+12),"actual distinct texture0/texture1 linked units and sampler objects captured/restored without rebinding");
    check(output.pose.modelView[3]==7&&output.animation[3]==.375f&&output.pose.modelViewProjection[10]==.5f&&output.pose.modelViewProjection[11]==.5f,
        "static post bump owns effective eye/clip/shared texture matrices with exact GL-to-native conversion");
    check(output.state.depthTest&&!output.state.depthWrite&&output.state.depthFunction==0x203&&output.state.blendEnabled&&output.state.colorWriteMask==7&&
        output.state.blendSource==0x306&&output.state.blendDestination==0x300&&output.state.polygonOffsetFill&&output.state.polygonOffsetFactor==-1&&
        output.state.polygonOffsetUnits==-1&&output.state.polygonOffsetDepthBits==24&&output.state.polygonOffsetDepthUnit==0x1p-23f,
        "source BT_MULT_X2 RGB-only mask/depthLEQUAL/no writes/calibrated D24 polygon offset is observed exactly");
    api.uniforms[3][12]=99; api.textures[3]=1; check(output.animation[3]==.375f&&output.textures[0]==301,"owned captured dual images and animation survive source mutation");
    Mock weighted; weighted.locations.erase("modelview_projection_matrix"); Captured skin;
    check(skin.capture(weighted,true)&&skin.pose.modelView[3]==7,"weighted post bump reads separate actual projection/modelview without invented normal/color uniforms");
    Mock same; same.unitsAt[7]=3; Captured alias; check(alias.capture(same)&&alias.textures[0]==alias.textures[1],"source emboss can intentionally bind the same effective image twice with independent UV streams");
    Mock noOffset; noOffset.enabled[0x8037]=false; Captured plain; check(plain.capture(noOffset,false,0)&&!plain.state.polygonOffsetFill,"disabled source offset needs no guessed calibration");
    Mock clipping; clipping.enabled[0xc11]=true; Captured full; check(full.capture(clipping),"containing nonzero viewport scissor is admitted without changing source coverage");
    clipping.scissor={{0,0,200,200}}; check(full.capture(clipping),"wider source scissor preserves exact ordinary draw");
    reject([](Mock& a){a.current=43;},"different linked program rejects atomically");
    reject([](Mock& a){a.glGetUniformfv={};},"missing uniform observer entry rejects");
    reject([](Mock& a){a.locations.erase("texture1");},"missing second effective sampler restores active unit and publishes no pair");
    reject([](Mock& a){a.unitsAt[7]=a.limit;},"second sampler at implementation limit rejects/restores");
    reject([](Mock& a){a.textures[11]=0;},"unbound second image is explicit failure without synthetic bump map");
    reject([](Mock& a){a.failBinding=true;},"GL binding error preserves source active unit and clears outputs");
    reject([](Mock& a){a.failRestore=true;},"restoration failure prevents metadata publication");
    reject([](Mock& a){a.failUniform="texture_matrix0";},"uniform-location error fails before read");
    reject([](Mock& a){a.uniforms[3][12]=std::numeric_limits<float>::quiet_NaN();},"nonfinite shared UV animation rejects");
    reject([](Mock& a){a.locations.erase("projection_matrix");},"weighted actual projection is required",true);
    reject([](Mock& a){a.uniforms[4][0]=1;},"active mirror clipping stays outside ordinary main-view post bump");
    reject([](Mock& a){a.enabled[0xb90]=true;},"unsupported stencil cannot silently become plain draw");
    reject([](Mock& a){a.integers[0xb40]=0x1b01;},"wireframe source refuses filled native substitution");
    reject([](Mock& a){a.enabled[0xc11]=true;a.scissor[2]=99;},"actual source clipping scissor rejects");
    reject([](Mock& a){a.depthRange[1]=.75;},"non-default source depth range rejects");
    reject([](Mock& a){a.integers[0x935d]=0x935f;},"non-default clip-depth convention rejects");
    reject([](Mock& a){a.depthBits=32;a.depthType=0x1406;},"D32 offset refuses D24 calibration reuse");
    reject([](Mock&){},"enabled offset without measured source unit rejects",false,0);
    reject([](Mock& a){a.units=-1.5f;},"fractional polygon units refuse lossy integer substitution");
    reject([](Mock& a){a.clamp=.001f;},"unsupported nonzero polygon-offset clamp rejects");
    Mock rgba; rgba.mask={{1,1,1,1}}; Captured allChannels;
    check(allChannels.capture(rgba)&&allChannels.state.colorWriteMask==15,"nondefault source write mask is observed explicitly instead of silently normalized to RGB-only");
    Mock correction; correction.textures[11]=0; Captured retried; check(!retried.capture(correction),"malformed source rejected before corrected retry"); correction.textures[11]=911;
    check(retried.capture(correction)&&retried.textures[1]==911,"same output captures corrected actual source after failure");
    std::cout<<"[PASS] POST_BUMP GL capture CPU/mock checks="<<checks<<" GLcalls=mock GPU=0 sourceBindingsMutated=0"<<std::endl;
}
}
int main() { post_bump_capture_test::run(); return 0; }
