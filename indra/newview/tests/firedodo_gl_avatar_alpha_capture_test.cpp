// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Controlled CPU-only observations of the actual transparent system-avatar
// linked shader, scalar source array and independent physical raster passes.
#include "../firedodo_gl_avatar_alpha_capture.h"
#pragma push_macro("main")
#undef main
#define main avatarAlphaUnusedPostCaptureMain
#include "firedodo_gl_post_bump_capture_test.cpp"
#undef main
#pragma pop_macro("main")
#include <cstring>

namespace avatar_alpha_capture_test {
using namespace firedodo_native;
static unsigned checks=0;
static void check(bool value,const char* label) { ++checks; if(!value) throw std::runtime_error(label); }
struct Mock:post_bump_capture_test::Mock {
    struct Reflected { std::string name; int count; unsigned type; };
    std::vector<Reflected> reflected{{"matrixPalette[0]",45,0x8b52},
        {"projection_matrix",1,0x8b5c},{"texture_matrix0",1,0x8b5c},
        {"minimum_alpha",1,0x1406},{"diffuseMap",1,0x8b5e}};
    std::map<int,unsigned> sizes;
    std::map<std::string,int> attributes{{"weight",8},{"weight4",-1},{"clothing",-1},{"diffuse_color",-1}};
    std::map<unsigned,int> weightState{{0x8622,1},{0x8623,1},{0x8625,0x1406},{0x88fd,0},{0x886a,0}};
    bool linked=true; unsigned paletteReads=0,localReads=0,failedAttrib=0;
    int failedActive=-1;
    std::function<void(unsigned,unsigned,int*)> glGetProgramiv;
    std::function<void(unsigned,unsigned,int,int*,int*,unsigned*,char*)> glGetActiveUniform;
    std::function<int(unsigned,const char*)> glGetAttribLocation;
    std::function<void(unsigned,unsigned,int*)> glGetVertexAttribiv;
    Mock() {
        enabled[0x8037]=false; enabled[0xbe2]=true; enabled[0xb44]=false;
        mask={{1,1,1,0}}; depthWrite=0;
        integers[0x80c9]=0x302; integers[0x80c8]=0x303;
        integers[0x80cb]=0; integers[0x80ca]=0x303;
        integers[0x8009]=integers[0x883d]=0x8006;
        locations.erase("texture0"); locations.erase("texture1");
        locations.erase("modelview_matrix"); locations.erase("modelview_projection_matrix");
        locations.erase("normal_matrix");
        locations["diffuseMap"]=6; unitsAt[6]=3;
        locations["minimum_alpha"]=9; uniforms[9]={}; uniforms[9][0]=.2f; sizes[9]=1;
        locations["waterPlane"]=10; uniforms[10]={{0,0,1,.4f}}; sizes[10]=4;
        locations["near_clip"]=11; uniforms[11]={{.05f}}; sizes[11]=1;
        locations["projection_matrix"]=5; sizes[5]=16; sizes[3]=16; sizes[4]=1;
        for(unsigned row=0;row<45;++row) {
            const auto location=static_cast<int>(100+row); locations["matrixPalette["+std::to_string(row)+"]"]=location;
            uniforms[location]={{float(row)+1,float(row)*-.25f,float(row)*.125f,float(row)+4}}; sizes[location]=4;
        }
        for(unsigned slot=1;slot<8;++slot) {
            const auto suffix="["+std::to_string(slot)+"]";
            const std::array<std::pair<const char*,unsigned>,4> fields{{
                {"light_position",4},{"light_direction",3},{"light_attenuation",4},{"light_diffuse",3}}};
            for(unsigned field=0;field<fields.size();++field) {
                const auto location=static_cast<int>(200+slot*4+field); locations[fields[field].first+suffix]=location;
                uniforms[location]={{.1f*float(slot),.2f,.3f,1}}; sizes[location]=fields[field].second;
            }
        }
        glGetUniformfv=[this](unsigned p,int location,float* out) {
            if(p!=program||!uniforms.count(location)||!sizes.count(location)) { error=0x502; return; }
            if(location>=100&&location<145) ++paletteReads;
            if(location>=200) ++localReads;
            std::copy_n(uniforms[location].begin(),sizes[location],out);
            for(const auto& entry:locations) if(entry.second==location&&entry.first==failUniform) error=0x502;
        };
        glGetProgramiv=[this](unsigned p,unsigned key,int* out) {
            if(p!=program) { error=0x501; return; }
            if(key==0x8b82) *out=linked; else if(key==0x8b86) *out=static_cast<int>(reflected.size());
            else if(key==0x8b87) *out=64; else error=0x500;
        };
        glGetActiveUniform=[this](unsigned p,unsigned at,int capacity,int* length,int* count,unsigned* type,char* name) {
            if(p!=program||at>=reflected.size()||capacity<40||static_cast<int>(at)==failedActive) { error=0x501; return; }
            const auto& item=reflected[at]; *length=static_cast<int>(item.name.size()); *count=item.count; *type=item.type;
            std::memcpy(name,item.name.c_str(),item.name.size()+1);
        };
        glGetAttribLocation=[this](unsigned p,const char* name) {
            if(p!=program) { error=0x501; return -1; }
            const auto found=attributes.find(name); return found==attributes.end()?-1:found->second;
        };
        glGetVertexAttribiv=[this](unsigned at,unsigned key,int* out) {
            if(at!=8||!weightState.count(key)||key==failedAttrib) { error=0x501; return; } *out=weightState[key];
        };
    }
};
struct Captured {
    AlphaBlendDrawState state; GrassDrawMatrices pose; std::array<float,16> animation{};
    std::vector<unsigned> textures,samplers; std::string diagnostic;
    bool capture(Mock& api) { return captureAvatarAlphaBlendDrawState(api,Mock::program,state,pose,animation,textures,samplers,diagnostic); }
    void dirty() { textures={999}; samplers={999}; animation[0]=7; pose.modelView[0]=8; state.avatarSkin.enabled=true; }
    bool empty() const { return textures.empty()&&samplers.empty()&&animation==std::array<float,16>{}&&
        pose.modelView==std::array<float,16>{}&&!state.avatarSkin.enabled&&!state.hasLocalLights&&!diagnostic.empty(); }
};
static void reject(const std::function<void(Mock&)>& modify,const char* label) {
    Mock api; modify(api); Captured out; out.dirty(); const auto active=api.active;
    check(!out.capture(api)&&out.empty()&&api.active==active,label);
}
static void run() {
    Mock api; Captured out;
    check(out.capture(api)&&api.paletteReads==45&&api.localReads==28&&out.state.avatarSkin.enabled&&
        out.state.avatarSkin.palette[44][3]==48&&out.state.avatarSkin.palette[29][0]==30&&out.state.avatarSkin.palette[14][2]==1.75f,
        "transparent avatar owns every raw45 row separately including exact14 endpoint banks without objectSkin or normalization");
    check(out.textures==std::vector<unsigned>{301}&&out.samplers==std::vector<unsigned>{17}&&api.active==static_cast<int>(Mock::texture0+12),
        "single actual diffuseMap and nonzero sampler are observed with active-unit restoration and no binding mutation");
    check(out.state.colorWriteMask==7&&!out.state.depthWrite&&out.state.cullMode==AlphaBlendCullMode::None&&
        out.state.blendSource==0x302&&out.state.blendDestination==0x303&&out.state.alphaBlendSource==0&&out.state.alphaBlendDestination==0x303,
        "physical front/back transparency pass RGB/glow alpha masks and separate blend factors stay exact");
    const std::array<float,16> identity{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    check(out.pose.skin.joints.empty()&&out.pose.modelView==identity&&out.pose.modelViewProjection[10]==.5f&&
        out.animation[3]==.375f&&out.state.nearClip==.05f&&out.state.waterPlane[3]==.4f&&out.state.hasLocalLights,
        "avatar owns projection once, animated UV/fog plane/eye-space shadow offset and seven hardware slots without modelview or cloth");
    api.uniforms[144][3]=999; api.uniforms[228][0]=999; api.textures[3]=1;
    check(out.state.avatarSkin.palette[44][3]==48&&out.state.localLights.position[7][0]==.7f&&out.textures[0]==301,
        "source palette local-light and binding changes cannot mutate an observed packet");
    for(unsigned mask:{0u,7u,15u}) { Mock physical; for(unsigned lane=0;lane<4;++lane) physical.mask[lane]=(mask&(1u<<lane))?1:0;
        physical.depthWrite=mask==0; physical.enabled[0xb44]=mask!=7; physical.integers[0xb45]=mask==15?0x404:0x405; Captured captured;
        check(captured.capture(physical)&&captured.state.colorWriteMask==mask&&captured.state.depthWrite==(mask==0)&&
            captured.state.cullMode==(mask==7?AlphaBlendCullMode::None:mask==15?AlphaBlendCullMode::Front:AlphaBlendCullMode::Back),
            "mask0 depth pass and mask7/15 color passes preserve independently observed cull/write semantics"); }
    reject([](Mock& a){a.current=43;},"noncurrent linked source cannot be read as an actual draw");
    reject([](Mock& a){a.linked=false;},"unlinked source refuses before packet publication");
    reject([](Mock& a){a.glGetVertexAttribiv={};},"missing scalar-array observer rejects");
    reject([](Mock& a){a.glGetBooleani_v={};},"missing indexed target0 color-mask observer rejects");
    reject([](Mock& a){a.reflected[0].count=44;},"short raw palette rejects rather than guessing missing tail");
    reject([](Mock& a){a.reflected[0].count=46;},"out-of-bank raw palette rejects");
    reject([](Mock& a){a.reflected[0].type=0x8b51;},"palette vec3 cannot masquerade as vec4 rows");
    reject([](Mock& a){a.reflected[0].name="unrelated";},"missing active palette rejects");
    reject([](Mock& a){a.reflected.push_back(a.reflected[0]);},"duplicate palette reflection rejects");
    reject([](Mock& a){a.reflected[4].type=0x8dc1;},"array sampler cannot masquerade as source sampler2D");
    reject([](Mock& a){a.reflected[4].count=2;},"diffuse sampler array is outside fixed source family");
    reject([](Mock& a){a.reflected[1].type=0x8b5b;},"projection mat3 refuses an invented mat4");
    reject([](Mock& a){a.reflected[3].type=0x1404;},"integer minimum alpha cannot supply raw float cutoff");
    reject([](Mock& a){a.failedActive=4;},"late active-uniform GL error rejects atomically");
    reject([](Mock& a){a.attributes["weight"]=-1;},"inactive scalar shader weight rejects");
    reject([](Mock& a){a.attributes["clothing"]=4;},"active cloth source is a different shader family");
    reject([](Mock& a){a.attributes["diffuse_color"]=5;},"active vertex tint cannot silently enter no-tint source");
    reject([](Mock& a){a.attributes["weight4"]=6;},"four-weight objectSkin source refuses scalar-avatar reinterpretation");
    for(const auto& value:std::array<std::pair<unsigned,int>,5>{{{0x8622,0},{0x8623,4},{0x8625,0x140b},{0x88fd,1},{0x886a,1}}})
        reject([&](Mock& a){a.weightState[value.first]=value.second;},"effective weight array must be enabled one FLOAT without integer/normalized conversion");
    reject([](Mock& a){a.failedAttrib=0x8625;},"scalar source array GL error refuses publication");
    reject([](Mock& a){a.locations.erase("matrixPalette[44]");},"last raw palette row needs an actual location");
    reject([](Mock& a){a.uniforms[144][0]=std::numeric_limits<float>::quiet_NaN();},"nonfinite last raw row rejects");
    reject([](Mock& a){a.failUniform="matrixPalette[44]";},"late raw palette GL error rejects");
    reject([](Mock& a){a.locations.erase("projection_matrix");},"actual linked projection must be readable");
    reject([](Mock& a){a.locations.erase("texture_matrix0");},"avatar UV animation is required unlike opaque body");
    reject([](Mock& a){a.uniforms[9][0]=1.1f;},"raw alpha cutoff keeps existing bounds");
    reject([](Mock& a){a.unitsAt[6]=a.limit;},"out-of-range effective sampler unit rejects");
    reject([](Mock& a){a.textures[3]=0;},"unbound source diffuse image rejects");
    reject([](Mock& a){a.failBinding=true;},"late effective binding GL error restores active unit");
    reject([](Mock& a){a.failRestore=true;},"failed active-unit restoration refuses packet publication");
    reject([](Mock& a){a.failUniform="light_diffuse[7]";},"late hardware-light error clears raw palette and every output after active-unit restoration");
    Mock retry; Captured corrected; retry.reflected[0].count=44; check(!corrected.capture(retry),"bad linked palette initially rejects");
    retry.reflected[0].count=45; check(corrected.capture(retry)&&corrected.state.avatarSkin.enabled,"corrected linked source retries without stale failure metadata");
    AlphaBlendAtmosphereParameters fog; unsigned fields=0; std::string diagnostic; Mock atmosphere;
    atmosphere.locations["waterFogColor"]=400; atmosphere.uniforms[400]={{.1f,.2f,.3f,.4f}}; atmosphere.sizes[400]=4;
    check(captureAlphaBlendAtmosphere(atmosphere,Mock::program,fog,fields,diagnostic)&&fog.waterFogColor[2]==.3f,
        "existing separate atmosphere merger owns actual active fog fields without scene-image reads");
    atmosphere.uniforms[400][2]=.5f; check(!captureAlphaBlendAtmosphere(atmosphere,Mock::program,fog,fields,diagnostic)&&fog.waterFogColor[2]==.3f,
        "within-generation changed active fog refuses atomically");
    std::cout<<"[PASS] System avatar alpha GL capture CPU/mock="<<checks<<" GLcalls=mock GPU=0 sourceBindingsMutated=0"<<std::endl;
}
}
int main() { avatar_alpha_capture_test::run(); return 0; }
