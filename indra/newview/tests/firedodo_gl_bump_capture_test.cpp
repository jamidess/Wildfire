// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Deferred BUMP capture CPU/mock observations. No GL context or GPU is opened.
#include "../firedodo_gl_bump_capture.h"

#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <vector>

namespace
{
using namespace firedodo_native;
unsigned checks=0;
void check(bool value,const char* label)
    { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock
{
    static constexpr std::uint32_t texture0=0x84c0,program=42;
    int active=static_cast<int>(texture0+12),current=program,limit=16,error=0;
    int failBindingUnit=-1;
    bool core=true,failRestore=false;
    std::string failLocation;
    int failValue=-1;
    std::map<std::string,int> locations;
    std::map<int,std::array<float,16>> uniforms;
    std::map<int,int> units,textureNames,samplerNames;
    std::map<std::uint32_t,int> integers;
    std::map<std::uint32_t,bool> enabled;
    std::array<int,4> viewport{{10,20,100,80}},scissor{{10,20,100,80}};
    std::array<unsigned char,4> mask{{1,1,1,1}};
    std::array<std::array<unsigned char,4>,4> targetMasks{{{{1,1,1,1}},{{1,1,1,1}},{{1,1,1,1}},{{1,1,1,1}}}};
    std::array<bool,4> targetBlend{};
    unsigned char write=1;
    std::vector<std::uint32_t> activations;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<void(std::uint32_t,std::uint32_t,unsigned char*)> glGetBooleani_v;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<unsigned char(std::uint32_t,std::uint32_t)> glIsEnabledi;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<unsigned()> glGetError;
    Mock()
    {
        const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        locations={{"modelview_projection_matrix",1},{"modelview_matrix",2},{"texture_matrix0",3},
            {"normal_matrix",4},{"mirror_flag",5},{"minimum_alpha",6},{"diffuseMap",7},{"bumpMap",8},{"projection_matrix",9}};
        uniforms[1]=uniforms[2]=uniforms[3]=uniforms[9]=identity;
        uniforms[2][12]=7; uniforms[3][12]=.375f;
        uniforms[4]={{1,.1f,0,0,2,0,0,0,3}}; uniforms[5]={}; uniforms[6][0]=.375f;
        units={{7,7},{8,3}}; textureNames={{7,700},{3,300}}; samplerNames={{7,70},{3,30}};
        integers={{0xb74,0x203},{0xb45,0x405},{0xb46,0x901},{0xb40,0x1b02}};
        enabled={{0xb71,true},{0xb44,true}};
        glGetUniformLocation=[this](std::uint32_t p,const char* name) {
            if(p!=program) { error=0x501; return -1; }
            if(failLocation==name) error=0x502;
            const auto found=locations.find(name); return found==locations.end()?-1:found->second;
        };
        glGetUniformfv=[this](std::uint32_t p,int location,float* values) {
            if(p!=program || !uniforms.count(location) || location==failValue) { error=0x502; return; }
            const std::size_t count=location==4?9u:(location==5 || location==6?1u:16u);
            std::copy_n(uniforms[location].begin(),count,values);
        };
        glGetUniformiv=[this](std::uint32_t p,int location,int* value) {
            if(p!=program || !units.count(location)) { error=0x502; return; } *value=units[location];
        };
        glGetIntegerv=[this](std::uint32_t name,int* values) {
            if(name==0x8b8d) *values=current;
            else if(name==0x84e0) *values=active;
            else if(name==0x8b4d) *values=limit;
            else if(name==0x9126) *values=core?1:2;
            else if(name==0xb40) { values[0]=integers[name]; if(!core) values[1]=integers[name]; }
            else if(name==0xba2 || name==0xc10) {
                const auto& source=name==0xba2?viewport:scissor; std::copy(source.begin(),source.end(),values);
            }
            else if(name==0x8069 || name==0x8919) {
                const auto unit=active-static_cast<int>(texture0);
                *values=name==0x8069?textureNames[unit]:samplerNames[unit];
                if(unit==failBindingUnit) error=0x502;
            }
            else if(integers.count(name)) *values=integers[name];
            else { error=0x500; *values=0; }
        };
        glGetBooleanv=[this](std::uint32_t name,unsigned char* values) {
            if(name==0xb72) *values=write;
            else if(name==0xc23) std::copy(mask.begin(),mask.end(),values);
            else error=0x500;
        };
        glGetBooleani_v=[this](std::uint32_t name,std::uint32_t index,unsigned char* values) {
            if(name!=0xc23 || index>=targetMasks.size()) { error=0x500; return; }
            std::copy(targetMasks[index].begin(),targetMasks[index].end(),values);
        };
        glIsEnabled=[this](std::uint32_t name) { return static_cast<unsigned char>(enabled[name]?1:0); };
        glIsEnabledi=[this](std::uint32_t name,std::uint32_t index) {
            if(name!=0xbe2 || index>=targetBlend.size()) { error=0x500; return static_cast<unsigned char>(0); }
            return static_cast<unsigned char>(targetBlend[index]?1:0);
        };
        glActiveTexture=[this](std::uint32_t value) {
            activations.push_back(value); active=static_cast<int>(value);
            if(failRestore && value==texture0+12) error=0x502;
        };
        glGetError=[this]() { const auto result=static_cast<unsigned>(error); error=0; return result; };
    }
};
struct Captured
{
    GrassDrawMatrices matrices;
    std::array<float,16> animation{};
    float alpha=0;
    std::array<std::uint32_t,2> textures{},samplers{};
    std::string diagnostic;
    bool capture(Mock& api,bool skinned=false,std::uint32_t program=Mock::program) {
        return captureBumpDrawState(api,program,matrices,animation,alpha,textures,samplers,diagnostic,skinned);
    }
    void dirty() { matrices.modelView[0]=8; animation[0]=9; alpha=1; textures={{999,999}}; samplers={{999,999}}; }
    bool empty() const {
        return matrices.modelView==std::array<float,16>{} && animation==std::array<float,16>{} && alpha==0 &&
            textures==std::array<std::uint32_t,2>{} && samplers==std::array<std::uint32_t,2>{} && !diagnostic.empty();
    }
};
void rejection(const std::function<void(Mock&)>& configure,const char* label,bool skinned=false)
{
    Mock api; configure(api); const auto original=api.active; Captured output; output.dirty();
    check(!output.capture(api,skinned) && output.empty() && api.active==original,label);
}
}
int main()
{
    Mock api; Captured captured;
    check(captured.capture(api) && captured.diagnostic.empty() && api.active==static_cast<int>(Mock::texture0+12),"static effective BUMP source restores active unit");
    check(captured.textures==std::array<std::uint32_t,2>{{700,300}} && captured.samplers==std::array<std::uint32_t,2>{{70,30}},
        "diffuse and bump images follow actual linked units and sampler objects, not assumed units0/1");
    check(captured.alpha==.375f && captured.matrices.modelView[3]==7 && captured.animation[3]==.375f &&
        captured.matrices.normalTransform[4]==.1f && captured.matrices.normalTransform[5]==2 && captured.matrices.normalTransform[10]==3 &&
        captured.matrices.modelViewProjection[10]==.5f && captured.matrices.modelViewProjection[11]==.5f,
        "required static normal mat3, modelview, clip, animation and raw texture alpha cutoff are preserved");
    api.uniforms[6][0]=.75f; api.uniforms[2][12]=100; api.textureNames[3]=1;
    check(captured.alpha==.375f && captured.matrices.modelView[3]==7 && captured.textures[1]==300,"owned BUMP metadata does not alias mutable GL observation storage");
    Mock weighted; weighted.locations.erase("normal_matrix"); weighted.locations.erase("modelview_projection_matrix"); Captured skin;
    check(skin.capture(weighted,true) && skin.matrices.normalTransform[0]==1 && skin.matrices.normalTransform[5]==1 &&
        skin.matrices.normalTransform[10]==1,"weighted path reads projection/modelview instead of optimized static normal/MVP");
    Mock optional; optional.locations.erase("mirror_flag"); Captured absent;
    check(absent.capture(optional),"optimized-away inactive mirror uniform is optional");
    Mock same; same.units[8]=7; Captured shared;
    check(shared.capture(same) && shared.textures[0]==shared.textures[1],"same effective image for two roles is observed without inventing a distinct normal resource");
    Mock containing; containing.enabled[0xc11]=true; Captured full;
    check(full.capture(containing),"fullviewport scissor is admitted as nonclipping"); containing.scissor={{0,0,200,200}};
    check(full.capture(containing),"containing scissor respects actual nonzero viewport origin");
    for(float edge:{0.f,1.f}) { Mock bound; bound.uniforms[6][0]=edge; Captured value;
        check(value.capture(bound) && value.alpha==edge,"raw minimum alpha admits exact0/1 bounds without quantization"); }
    Mock compatibility; compatibility.core=false; Captured compatible;
    check(compatible.capture(compatibility),"compatibility profile validates both fill polygon modes");
    rejection([](Mock& a){a.current=43;},"wrong current draw program rejects atomically");
    rejection([](Mock& a){a.glGetUniformfv={};},"missing required GL entry rejects before metadata reads");
    rejection([](Mock& a){a.locations.erase("minimum_alpha");},"raw alpha cutoff must be an actual linked input");
    rejection([](Mock& a){a.uniforms[6][0]=-.01f;},"negative raw alpha cutoff refuses substitution");
    rejection([](Mock& a){a.uniforms[6][0]=1.01f;},"raw alpha cutoff above1 refuses substitution");
    rejection([](Mock& a){a.uniforms[6][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite alpha cutoff rejects before raster/samplers");
    rejection([](Mock& a){a.locations.erase("modelview_matrix");},"static source reflection position/modelview cannot be guessed");
    rejection([](Mock& a){a.locations.erase("normal_matrix");},"static TBN normal matrix is mandatory");
    rejection([](Mock& a){a.locations.erase("projection_matrix");},"weighted projection matrix is mandatory",true);
    rejection([](Mock& a){a.uniforms[4][8]=std::numeric_limits<float>::infinity();},"nonfinite static normal matrix rejects");
    rejection([](Mock& a){a.uniforms[3][12]=std::numeric_limits<float>::quiet_NaN();},"nonfinite animated texture matrix rejects");
    rejection([](Mock& a){a.uniforms[5][0]=1;},"active mirror clipping stays outside ordinary deferred BUMP");
    rejection([](Mock& a){a.uniforms[5][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite optional mirror metadata rejects");
    rejection([](Mock& a){a.enabled[0xb71]=false;},"BUMP fixed PSO requires depth enabled");
    rejection([](Mock& a){a.write=0;},"BUMP fixed PSO requires source depth writes");
    rejection([](Mock& a){a.integers[0xb74]=0x0201;},"LESS cannot be silently replayed as LEQUAL");
    rejection([](Mock& a){a.enabled[0xbe2]=true;},"source blending cannot be silently removed");
    rejection([](Mock& a){a.enabled[0xb44]=false;},"disabled source culling cannot be silently replaced");
    rejection([](Mock& a){a.integers[0xb45]=0x0404;},"FRONT culling cannot be replaced by BACK");
    rejection([](Mock& a){a.integers[0xb46]=0x0900;},"clockwise source front face cannot be replaced by counterclockwise");
    rejection([](Mock& a){a.mask[3]=0;},"source RGB-only mask cannot be relabelled as RGBA MRT writes");
    for(unsigned target=0;target<4;++target)
    {
        rejection([target](Mock& a){a.targetMasks[target][2]=0;},"each actual MRT mask must preserve all RGBA channels");
        rejection([target](Mock& a){a.targetBlend[target]=true;},"each actual MRT blend flag must match fixed disabled PSO");
    }
    rejection([](Mock& a){a.glGetBooleani_v={};},"missing indexed MRT mask query cannot assume all targets match0");
    rejection([](Mock& a){a.glIsEnabledi={};},"missing indexed blend query cannot assume all targets match0");
    rejection([](Mock& a){a.enabled[0xb90]=true;},"stencil source stays unsupported");
    rejection([](Mock& a){a.enabled[0x8037]=true;},"POST_BUMP polygon offset is outside deferred normal-map stage");
    rejection([](Mock& a){a.integers[0xb40]=0x1b01;},"wireframe source refuses filled native geometry");
    rejection([](Mock& a){a.enabled[0xc11]=true;a.scissor[2]=99;},"actually clipping scissor refuses broadened geometry");
    rejection([](Mock& a){a.enabled[0xc11]=true;a.scissor={{-2147483647,-2147483647,2147483647,2147483647}};},"scissor edge arithmetic is widened before containment check");
    rejection([](Mock& a){a.locations.erase("bumpMap");},"missing selected bump sampler rejects with active-unit restoration");
    rejection([](Mock& a){a.units[8]=-1;},"negative bump sampler unit rejects with active-unit restoration");
    rejection([](Mock& a){a.units[8]=a.limit;},"sampler unit at implementation limit rejects");
    rejection([](Mock& a){a.textureNames[3]=0;},"unbound bump image rejects rather than inventing a flat normal");
    rejection([](Mock& a){a.textureNames[7]=0;},"unbound diffuse image rejects rather than silently dropping source draw");
    rejection([](Mock& a){a.samplerNames[3]=-1;},"negative sampler object binding rejects");
    rejection([](Mock& a){a.failBindingUnit=3;},"late second-image GL binding failure is atomic and restores active unit");
    rejection([](Mock& a){a.failRestore=true;},"restoration error rejects before publication");
    rejection([](Mock& a){a.failLocation="minimum_alpha";},"uniform-location GL error is not converted into missing optional input");
    rejection([](Mock& a){a.failValue=4;},"uniform value GL error rejects");
    Mock retry; Captured corrected; retry.textureNames[3]=0;
    check(!corrected.capture(retry),"failed selected image allows same-output corrected retry"); retry.textureNames[3]=300;
    check(corrected.capture(retry) && corrected.textures[1]==300,"retry publishes only corrected owned image/state metadata");
    std::cout<<"[PASS] Deferred BUMP GL capture CPU/mock checks="<<checks<<" GLcalls=mock GPU=0 sceneReadbacks=0 sourceBindingsMutated=0"<<std::endl;
    return 0;
}
