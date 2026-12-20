// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// No GL context, device or source-image read is created by this executable.
// Every observer below is a controlled CPU mock of the actual linked draw.
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
static void require(bool value,const std::string& label) {
    if(!value){std::cerr<<"FAIL: "<<label<<std::endl;std::exit(1);}
}
#include "firedodo_native_alpha_blend_capture_test.h"
#include "../firedodo_gl_avatar_shadow_capture.h"

namespace avatar_shadow_capture_test {
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool value,const char* label){++checks;require(value,label);}
struct Mock:firedodo_alpha_capture_test::Api {
    struct Reflected{std::string name;int size;unsigned type;};
    std::vector<Reflected> reflection;
    std::map<std::string,int> attributes{{"weight",8},{"weight4",-1},{"clothing",-1},{"diffuse_color",-1}};
    std::map<unsigned,int> attributeState{{0x8622,1},{0x8623,1},{0x8625,0x1406},{0x88fd,0},{0x886a,0}};
    bool linked=true,failRestore=false,failBinding=false;int failedActive=-1;unsigned failedAttribute=0;
    unsigned paletteReads=0,modelViewReads=0,widthReads=0;float factor=.75f,units=-1.25f,clamp=0;
    std::array<double,2> range{{0,1}};std::array<int,4> viewport{{0,0,32,32}},scissor{{0,0,32,32}};
    std::function<void(unsigned,unsigned,int*)> glGetProgramiv;
    std::function<void(unsigned,unsigned,int,int*,int*,unsigned*,char*)> glGetActiveUniform;
    std::function<int(unsigned,const char*)> glGetAttribLocation;
    std::function<void(unsigned,unsigned,int*)> glGetVertexAttribiv;
    std::function<void(unsigned,float*)> glGetFloatv;
    std::function<void(unsigned,double*)> glGetDoublev;
    explicit Mock(firedodo_alpha_capture_test::State& source,DirectionalShadowMask mask=DirectionalShadowMask::AvatarBlend):
        firedodo_alpha_capture_test::Api(source) {
        s.uniforms.clear();s.locations.clear();s.enabled[0xbe2]=false;s.enabled[0xb44]=false;s.depthWrite=true;s.integers[0xb74]=0x201;
        s.integers[0x8b8d]=97;s.integers[0x935c]=0x8ca1;s.integers[0x935d]=0x935e;s.enabled[0x864f]=false;
        s.enabled[0x8037]=false;s.enabled[0x8c89]=false;s.enabled[0xc11]=false;
        for(unsigned plane=0;plane<8;++plane)s.enabled[0x3000+plane]=false;s.poisonCorePolygonTail=true;
        const std::vector<float> identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        s.add("projection_matrix",identity);reflection={{"matrixPalette[0]",45,0x8b52},{"projection_matrix",1,0x8b5c}};
        for(unsigned row=0;row<45;++row)s.add("matrixPalette["+std::to_string(row)+"]",{float(row)+1,float(row)*-.25f,float(row)*.125f,float(row)+4});
        if(mask!=DirectionalShadowMask::Opaque){
            s.add("texture_matrix0",{1,0,0,0,0,1,0,0,0,0,1,0,.375f,-.25f,0,1});s.add("minimum_alpha",{.5f});
            s.add("shadow_target_width",{0});s.add("diffuseMap",{},3);
            reflection.push_back({"texture_matrix0",1,0x8b5c});reflection.push_back({"minimum_alpha",1,0x1406});
            reflection.push_back({"shadow_target_width",1,0x1406});reflection.push_back({"diffuseMap",1,0x8b5e});
        }
        if(mask==DirectionalShadowMask::AvatarBlend){s.add("color",{.1f,.2f,.3f,.375f});reflection.push_back({"color",1,0x8b52});}
        const auto baseInteger=glGetIntegerv;
        glGetIntegerv=[this,baseInteger](unsigned name,int* out){
            if(name==0xba2)std::copy(viewport.begin(),viewport.end(),out);
            else if(name==0xc10)std::copy(scissor.begin(),scissor.end(),out);
            else{baseInteger(name,out);if(failBinding&&name==0x8069)s.error=0x502;}
        };
        const auto baseLocation=glGetUniformLocation;
        glGetUniformLocation=[this,baseLocation](unsigned p,const char* name){
            if(std::string(name)=="modelview_matrix"||std::string(name)=="modelview_projection_matrix"){++modelViewReads;s.error=0x502;return -1;}
            return baseLocation(p,name);
        };
        const auto baseFloat=glGetUniformfv;
        glGetUniformfv=[this,baseFloat](unsigned p,int location,float* out){
            const auto found=s.locations.find(location);if(found!=s.locations.end()){
                if(found->second.find("matrixPalette[")==0)++paletteReads;if(found->second=="shadow_target_width")++widthReads;}
            baseFloat(p,location,out);
        };
        glActiveTexture=[this](unsigned unit){s.active=static_cast<int>(unit);if(failRestore&&unit==0x84c0+7)s.error=0x502;};
        glGetFloatv=[this](unsigned name,float* out){
            if(name==0x8038)*out=factor;else if(name==0x2a00)*out=units;else if(name==0x8e1b)*out=clamp;else s.error=0x500;};
        glGetDoublev=[this](unsigned name,double* out){if(name==0xb70)std::copy(range.begin(),range.end(),out);else s.error=0x500;};
        glGetProgramiv=[this](unsigned p,unsigned name,int* out){if(p!=97){s.error=0x501;return;}
            if(name==0x8b82)*out=linked;else if(name==0x8b86)*out=static_cast<int>(reflection.size());else if(name==0x8b87)*out=64;else s.error=0x500;};
        glGetActiveUniform=[this](unsigned p,unsigned at,int capacity,int* length,int* size,unsigned* type,char* name){
            if(p!=97||at>=reflection.size()||static_cast<int>(at)==failedActive||capacity<40){s.error=0x501;return;}
            const auto& value=reflection[at];*length=static_cast<int>(value.name.size());*size=value.size;*type=value.type;
            std::memcpy(name,value.name.c_str(),value.name.size()+1);};
        glGetAttribLocation=[this](unsigned p,const char* name){if(p!=97){s.error=0x501;return -1;}const auto found=attributes.find(name);return found==attributes.end()?-1:found->second;};
        glGetVertexAttribiv=[this](unsigned at,unsigned name,int* out){if(at!=8||!attributeState.count(name)||name==failedAttribute){s.error=0x501;return;}*out=attributeState[name];};
    }
};
struct Captured {
    DirectionalShadowDrawState state;GrassDrawMatrices matrices;DirectionalShadowAvatarPose pose;
    std::array<float,16> animation{};std::vector<unsigned> textures,samplers;std::string diagnostic;
    bool capture(Mock& api,DirectionalShadowMask mask=DirectionalShadowMask::AvatarBlend){return captureAvatarShadowDrawState(api,97,mask,state,matrices,pose,animation,textures,samplers,diagnostic,0x1p-23f,true,true,{32,32});}
    void dirty(){pose.enabled=true;pose.palette[44][3]=99;matrices.modelViewProjection[0]=99;textures={99};samplers={99};animation[0]=99;}
    bool empty()const{return !pose.enabled&&pose.palette==DirectionalShadowAvatarPose{}.palette&&textures.empty()&&samplers.empty()&&
        matrices.modelViewProjection==GrassDrawMatrices{}.modelViewProjection&&animation==std::array<float,16>{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}&&!diagnostic.empty();}
};
static void reject(const std::function<void(Mock&)>& change,const char* label,DirectionalShadowMask mask=DirectionalShadowMask::AvatarBlend){
    firedodo_alpha_capture_test::State source;Mock api(source,mask);change(api);Captured result;result.dirty();const auto active=source.active;
    check(!result.capture(api,mask)&&result.empty()&&source.active==active,label);
}
static void run(){
    Captured retained;
    {
        firedodo_alpha_capture_test::State source;Mock api(source);
        check(retained.capture(api)&&api.paletteReads==45&&api.modelViewReads==0&&api.widthReads==1&&retained.pose.enabled&&
            retained.pose.palette[14][3]==18&&retained.pose.palette[29][0]==30&&retained.pose.palette[44][2]==5.5f,
            "all raw45 rows/axis-bank endpoints are observed via noncontiguous locations without object skin transpose or modelView");
        check(retained.state.shadowTargetWidth==0&&retained.state.avatarAlpha==.375f&&retained.state.minimumAlpha==.5f&&
            retained.textures==std::vector<unsigned>{301}&&retained.samplers==std::vector<unsigned>{17}&&source.active==0x84c0+7,
            "actual linked default width0/color alpha/cutoff and shuffled effective texture+sampler survive active-unit restoration");
        check(retained.animation[3]==.375f&&retained.animation[7]==-.25f&&retained.matrices.modelViewProjection[10]==.5f&&
            retained.matrices.modelViewProjection[11]==.5f&&retained.matrices.skin.joints.empty(),"source UV animation and projection transpose/depth conversion happen once");
        source.uniforms["matrixPalette[44]"].values[3]=999;source.textures[3]=999;
        check(retained.pose.palette[44][3]==48&&retained.textures[0]==301,"source linked palette/binding mutation cannot alter an owned draw");
    }
    check(retained.pose.palette[44][3]==48&&retained.textures[0]==301,"entire mocked producer destruction leaves packet raw45/image observations owned");
    for(float width:{0.f,1.f,31.f,64.f,-2.f,65536.f}){firedodo_alpha_capture_test::State source;Mock api(source);source.uniforms["shadow_target_width"].values[0]=width;
        Captured result;check(result.capture(api)&&result.state.shadowTargetWidth==width,"linked finite target width stays literal independently of cascade/map extent");}
    for(auto mask:{DirectionalShadowMask::Opaque,DirectionalShadowMask::AvatarMask}){firedodo_alpha_capture_test::State source;Mock api(source,mask);Captured result;
        check(result.capture(api,mask)&&result.state.mask==mask&&result.state.avatarAlpha==1&&api.modelViewReads==0&&
            api.widthReads==(mask==DirectionalShadowMask::Opaque?0u:1u)&&result.textures.size()==(mask==DirectionalShadowMask::Opaque?0u:1u),
            "opaque needs no diffuse/UV/cutoff/color/width and mask owns no blend color-alpha dependency");}
    for(unsigned phase=0;phase<3;++phase){firedodo_alpha_capture_test::State source;Mock api(source);source.depthWrite=phase!=1;source.integers[0xb74]=phase==2?0x207:0x201;
        source.enabled[0xb44]=phase!=0;source.integers[0xb45]=phase==2?0x404:0x405;source.enabled[0x8037]=phase==2;Captured result;
        check(result.capture(api)&&result.state.depthWrite==(phase!=1)&&result.state.depthFunction==(phase==2?0x207u:0x201u)&&
            result.state.cullEnabled==(phase!=0)&&result.state.cullFace==(phase==2?0x404u:0x405u)&&result.state.polygonOffsetFill==(phase==2)&&
            (phase!=2||(result.state.polygonOffsetFactor==.75f&&result.state.polygonOffsetUnits==-1.25f&&result.state.polygonOffsetDepthUnit==0x1p-23f)),
            "independent physical shadow passes preserve exact depth write/function, cull/front face and actual depth-unit bias");}
    reject([](Mock& a){a.s.integers[0x8b8d]=42;},"noncurrent linked avatar program fails before palette reads");
    reject([](Mock& a){a.linked=false;},"unlinked avatar program refuses");
    reject([](Mock& a){a.glGetActiveUniform={};},"missing reflection observer rejects");
    reject([](Mock& a){a.glGetVertexAttribiv={};},"missing scalar source-array observer rejects");
    reject([](Mock& a){a.reflection[0].size=44;},"short raw44 palette refuses invented bank tail");
    reject([](Mock& a){a.reflection[0].size=46;},"out-of-bank raw46 extent refuses");
    reject([](Mock& a){a.reflection[0].type=0x8b68;},"object mat3x4 palette cannot become system-avatar vec4 bank");
    reject([](Mock& a){a.reflection[0].name="unrelated";},"missing active raw palette rejects");
    reject([](Mock& a){a.reflection.push_back(a.reflection[0]);},"duplicate reflected raw bank rejects");
    reject([](Mock& a){a.reflection[1].type=0x8b5b;},"projection mat3 cannot supply actual mat4");
    reject([](Mock& a){a.reflection[2].type=0x8b5b;},"animated UV requires genuine mat4");
    reject([](Mock& a){a.reflection[3].type=0x1404;},"integer cutoff cannot supply literal float alpha threshold");
    reject([](Mock& a){a.reflection[4].type=0x1404;},"integer width cannot supply stock float stripe formula");
    reject([](Mock& a){a.reflection[5].size=2;},"sampler array refuses fixed actual diffuseMap source");
    reject([](Mock& a){a.reflection[6].type=0x8b51;},"blend color alpha requires actual vec4 uniform");
    reject([](Mock& a){a.failedActive=6;},"late active-uniform error rejects every output atomically");
    reject([](Mock& a){a.attributes["weight"]=-1;},"inactive scalar avatar weight refuses");
    for(const auto* name:{"weight4","clothing","diffuse_color"})reject([&](Mock& a){a.attributes[name]=3;},"object110/cloth/tint family cannot silently route into avatar shadows");
    for(const auto& value:std::array<std::pair<unsigned,int>,5>{{{0x8622,0},{0x8623,4},{0x8625,0x140b},{0x88fd,1},{0x886a,1}}})
        reject([&](Mock& a){a.attributeState[value.first]=value.second;},"effective avatar weight must be enabled scalar FLOAT without integer/normalized conversion");
    reject([](Mock& a){a.failedAttribute=0x8625;},"scalar array state GL error rejects");
    reject([](Mock& a){a.s.uniforms.erase("matrixPalette[44]");},"raw endpoint row44 requires an actual location");
    reject([](Mock& a){a.s.uniforms["matrixPalette[44]"].values[0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite late raw bank row refuses");
    reject([](Mock& a){a.s.failedUniform="matrixPalette[44]";},"late raw palette read error clears packet");
    reject([](Mock& a){a.s.uniforms.erase("projection_matrix");},"actual projection missing location rejects without static MVP fallback");
    reject([](Mock& a){a.s.uniforms.erase("texture_matrix0");},"alpha UV matrix missing location rejects");
    reject([](Mock& a){a.s.uniforms["minimum_alpha"].values[0]=1.1f;},"existing raw cutoff bound remains strict");
    reject([](Mock& a){a.s.uniforms["shadow_target_width"].values[0]=std::numeric_limits<float>::infinity();},"nonfinite width refuses rather than guessing map width");
    reject([](Mock& a){a.s.uniforms["color"].values[3]=std::numeric_limits<float>::quiet_NaN();},"nonfinite literal blend color alpha refuses");
    reject([](Mock& a){a.s.uniforms["diffuseMap"].unit=a.s.maxUnits;},"out-of-range effective sampler unit refuses");
    reject([](Mock& a){a.s.textures[3]=0;},"unbound actual diffuse image refuses");
    reject([](Mock& a){a.failBinding=true;},"late texture observation error restores active source unit");
    reject([](Mock& a){a.failRestore=true;},"failed source active-unit restoration refuses output publication");
    reject([](Mock& a){a.viewport[0]=1;},"cropped shadow viewport still outside admitted complete-map contract");
    reject([](Mock& a){a.range[1]=.5;},"nondefault depth range refuses instead of silent depth conversion");
    reject([](Mock& a){a.s.enabled[0x8037]=true;a.clamp=1;},"nonzero polygon clamp keeps existing strict raster policy");
    firedodo_alpha_capture_test::State source;Mock retry(source);Captured result;retry.reflection[0].size=44;
    check(!result.capture(retry)&&!result.pose.enabled,"bad linked palette initially refuses");retry.reflection[0].size=45;
    check(result.capture(retry)&&result.pose.enabled&&result.pose.palette[44][3]==48,"corrected current draw retries without stale failed output");
    std::cout<<"[PASS] System-avatar shadow GL capture CPU/mock="<<checks<<" GPU=0 GLcontext=0 sourceBindingsMutated=0 raw45/current-program/scalar/raster/sampler/default0/fail-atomic"<<std::endl;
}
}
int main(){avatar_shadow_capture_test::run();return 0;}
