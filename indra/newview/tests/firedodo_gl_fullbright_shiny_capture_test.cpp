// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// CPU-only effective GL state observations; no GL context or GPU is created.
#include "../firedodo_gl_fullbright_shiny_capture.h"

#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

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
    bool core=true,failBinding=false,failRestore=false;
    std::string failUniform;
    std::map<std::string,int> locations;
    std::map<int,std::array<float,16>> uniforms;
    std::map<int,int> units;
    std::map<std::uint32_t,int> integers;
    std::map<std::uint32_t,bool> enabled;
    std::map<int,int> textureNames,samplerNames;
    std::array<int,4> viewport{{10,20,100,80}},scissor{{10,20,100,80}};
    std::array<unsigned char,4> mask{{1,1,1,0}};
    unsigned char depthWrite=1;
    std::vector<std::uint32_t> activations;
    std::function<int(std::uint32_t,const char*)> glGetUniformLocation;
    std::function<void(std::uint32_t,int,float*)> glGetUniformfv;
    std::function<void(std::uint32_t,int,int*)> glGetUniformiv;
    std::function<void(std::uint32_t,int*)> glGetIntegerv;
    std::function<void(std::uint32_t,unsigned char*)> glGetBooleanv;
    std::function<unsigned char(std::uint32_t)> glIsEnabled;
    std::function<void(std::uint32_t)> glActiveTexture;
    std::function<unsigned()> glGetError;
    Mock()
    {
        std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        locations={{"modelview_projection_matrix",1},{"modelview_matrix",2},{"texture_matrix0",3},
            {"normal_matrix",4},{"mirror_flag",5},{"has_planar_mirror",6},{"diffuseMap",7},{"projection_matrix",9}};
        uniforms[1]=uniforms[2]=uniforms[3]=uniforms[9]=identity;
        uniforms[2][12]=7; uniforms[3][12]=.375f;
        uniforms[4]={{1,.1f,0,0,2,0,0,0,3}};
        uniforms[5]={}; uniforms[6]={}; units[7]=7;
        textureNames={{7,700},{3,300}}; samplerNames={{7,70},{3,30}};
        integers={{0xb74,0x203},{0xb45,0x405},{0xb46,0x901},{0x80c9,0x302},{0x80c8,0x303},
            {0x80cb,0},{0x80ca,0x303},{0x8009,0x8006},{0x883d,0x8006},{0xb40,0x1b02}};
        enabled={{0xb71,true},{0xbe2,true},{0xb44,true}};
        glGetUniformLocation=[this](std::uint32_t p,const char* name) {
            if(p!=program) { error=0x501; return -1; }
            if(failUniform==name) error=0x502;
            const auto found=locations.find(name); return found==locations.end()?-1:found->second;
        };
        glGetUniformfv=[this](std::uint32_t p,int location,float* values) {
            if(p!=program || !uniforms.count(location)) { error=0x502; return; }
            // Real glGetUniformfv reads one linked matrix/scalar element.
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
                const auto at=active-static_cast<int>(texture0); *values=name==0x8069?textureNames[at]:samplerNames[at];
                if(failBinding) error=0x502;
            }
            else if(integers.count(name)) *values=integers[name];
            else { error=0x500; *values=0; }
        };
        glGetBooleanv=[this](std::uint32_t name,unsigned char* values) {
            if(name==0xb72) *values=depthWrite;
            else if(name==0xc23) std::copy(mask.begin(),mask.end(),values);
            else error=0x500;
        };
        glIsEnabled=[this](std::uint32_t name) { return static_cast<unsigned char>(enabled[name]?1:0); };
        glActiveTexture=[this](std::uint32_t value) {
            activations.push_back(value); active=static_cast<int>(value);
            if(failRestore && value==texture0+12) error=0x502;
        };
        glGetError=[this]() { const auto result=static_cast<unsigned>(error); error=0; return result; };
    }
    void indexed()
    {
        locations.erase("diffuseMap"); locations["tex0"]=10; locations["tex1"]=11;
        units[10]=7; units[11]=3;
    }
};
struct Captured
{
    FullbrightShinyDrawState state;
    GrassDrawMatrices matrices;
    std::array<float,16> animation{};
    std::vector<std::uint32_t> textures,samplers;
    std::string diagnostic;
    bool capture(Mock& api,std::size_t count=1,bool skin=false,std::uint32_t program=Mock::program) {
        return captureFullbrightShinyDrawState(api,program,state,matrices,animation,count,textures,samplers,diagnostic,skin);
    }
    void dirty() { state.colorWriteMask=15; matrices.modelView[0]=8; animation[0]=9; textures={999}; samplers={999}; }
    bool empty() const {
        return state.colorWriteMask==7 && matrices.modelView==std::array<float,16>{} &&
            animation==std::array<float,16>{} && textures.empty() && samplers.empty() && !diagnostic.empty();
    }
};
void rejection(const std::function<void(Mock&)>& configure,const char* label,std::size_t count=1,bool skin=false)
{
    Mock api; configure(api); Captured result; result.dirty();
    const auto original=api.active;
    check(!result.capture(api,count,skin) && result.empty() && api.active==original,label);
}
}
int main()
{
    Mock api; Captured captured;
    check(captured.capture(api) && captured.diagnostic.empty() && api.active==static_cast<int>(Mock::texture0+12),"static capture restores effective active texture");
    check(captured.textures==std::vector<std::uint32_t>{700} && captured.samplers==std::vector<std::uint32_t>{70},"nonindexed linked sampler uses its actual unit, not unit0");
    check(captured.matrices.modelView[3]==7 && captured.animation[3]==.375f && captured.matrices.normalTransform[4]==.1f &&
        captured.matrices.normalTransform[5]==2 && captured.matrices.normalTransform[10]==3 && captured.matrices.modelViewProjection[10]==.5f &&
        captured.matrices.modelViewProjection[11]==.5f,"static modelview, normal mat3, UV transpose and GL-to-D3D clip conversion are owned");
    api.uniforms[2][12]=100; api.textureNames[7]=1;
    check(captured.matrices.modelView[3]==7 && captured.textures[0]==700,"captured metadata is independent of mutable source arrays and unit bindings");
    check(captured.state.colorWriteMask==7 && captured.state.depthWrite && captured.state.depthTest && captured.state.blendEnabled &&
        captured.state.cullEnabled && captured.state.depthFunction==0x203 && captured.state.frontFace==0x901,"actual opaque RGB-only mask and complete raster state survive capture");
    Mock indexed; indexed.indexed(); Captured palette;
    check(palette.capture(indexed,2) && palette.textures==std::vector<std::uint32_t>({700,300}) &&
        palette.samplers==std::vector<std::uint32_t>({70,30}) && indexed.active==static_cast<int>(Mock::texture0+12),"indexed actual texture/sampler palette is restored and copied in linked order");
    indexed.textureNames[3]=0;
    check(palette.capture(indexed,2) && palette.textures[1]==0,"sparse unbound indexed slot stays explicit for later selected-triangle admission");
    Mock weighted; weighted.locations.erase("normal_matrix"); weighted.locations.erase("modelview_projection_matrix"); Captured skin;
    check(skin.capture(weighted,1,true) && skin.matrices.normalTransform[0]==1 && skin.matrices.normalTransform[5]==1 &&
        skin.matrices.normalTransform[10]==1,"weighted source needs projection/modelview, not optimized-away static normal or MVP uniforms");
    Mock optional; optional.locations.erase("mirror_flag"); optional.locations.erase("has_planar_mirror"); Captured absent;
    check(absent.capture(optional),"inactive mirror/planar optional uniforms do not invent a new shader requirement");
    Mock containing; containing.enabled[0xc11]=true; Captured full;
    check(full.capture(containing),"enabled fullviewport scissor is exactly equivalent to unclipped main view");
    containing.scissor={{0,0,200,200}};
    check(full.capture(containing),"containing scissor with nonzero viewport origin causes no clipping");
    containing.scissor={{-2147483647,-2147483647,2147483647,2147483647}};
    check(!full.capture(containing),"scissor edge sums use wide arithmetic and reject actual clipping");
    rejection([](Mock& a){a.current=43;},"different linked draw program rejects atomically");
    rejection([](Mock& a){a.glGetUniformfv={};},"missing capture API entry rejects before read");
    rejection([](Mock& a){a.locations.erase("modelview_matrix");},"static modelview is a required effective reflection input");
    rejection([](Mock& a){a.locations.erase("normal_matrix");},"static normal mat3 is required");
    rejection([](Mock& a){a.locations.erase("projection_matrix");},"weighted projection is required",1,true);
    rejection([](Mock& a){a.uniforms[4][2]=std::numeric_limits<float>::quiet_NaN();},"nonfinite normal rejects atomically");
    rejection([](Mock& a){a.uniforms[3][12]=std::numeric_limits<float>::infinity();},"nonfinite texture animation rejects atomically");
    rejection([](Mock& a){a.uniforms[5][0]=1;},"active mirror clipping stays outside ordinary main view");
    rejection([](Mock& a){a.uniforms[6][0]=1;},"active planar reflection stays outside ordinary probe stage");
    rejection([](Mock& a){a.uniforms[6][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite optional planar metadata rejects");
    rejection([](Mock& a){a.enabled[0xb90]=true;},"stencil state rejects before sampler access");
    rejection([](Mock& a){a.enabled[0x8037]=true;},"polygon offset requires a separate calibrated stage");
    rejection([](Mock& a){a.integers[0xb40]=0x1b01;},"wireframe source refuses filled native substitution");
    rejection([](Mock& a){a.enabled[0xc11]=true;a.scissor[2]=99;},"clipping scissor rejects rather than silently broadening coverage");
    rejection([](Mock& a){a.integers[0xb45]=0x408;},"unsupported cull face rejects");
    rejection([](Mock& a){a.integers[0xb46]=0;},"invalid front-face metadata rejects");
    rejection([](Mock& a){a.units[7]=-1;},"negative effective sampler unit rejects");
    rejection([](Mock& a){a.units[7]=a.limit;},"unit at implementation limit rejects");
    rejection([](Mock& a){a.textureNames[7]=-1;},"negative effective texture binding rejects and restores active unit");
    rejection([](Mock& a){a.failBinding=true;},"GL binding query error restores active unit and publishes no metadata");
    rejection([](Mock& a){a.failRestore=true;},"active-unit restoration error rejects before publication");
    rejection([](Mock& a){a.failUniform="normal_matrix";},"GL uniform-location error rejects before scalar read");
    rejection([](Mock& a){a.locations.erase("diffuseMap");},"missing indexed effective sampler rejects with restored active unit");
    rejection([](Mock&){},"nonindexed shader refuses multi-image palette",2);
    rejection([](Mock&){},"zero palette refuses metadata publication",0);
    Mock retry; Captured correction; retry.enabled[0xb90]=true;
    check(!correction.capture(retry),"failed metadata source can be corrected on same output"); retry.enabled[0xb90]=false;
    check(correction.capture(retry) && correction.textures[0]==700,"successful retry publishes only corrected owned metadata");
    std::cout<<"[PASS] Fullbright shiny GL capture CPU/mock checks="<<checks<<" GLcalls=mock GPU=0 sceneReadbacks=0 sourceBindingsMutated=0"<<std::endl;
    return 0;
}
