// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded native two-projector caster -> merged geometry -> selected-slot
// visibility -> two red-kernel blur -> common lighting proof. Diagnostic GL
// images are observers only; they never feed a production native resource.
// Link unchanged stock sunLightF/shadowUtil and both complete blurLightF mains.
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <GL/wglext.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_terrain_lighting.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#include "../firedodo_gl_water_absorption_capture.h"
#include "../firedodo_gl_ambient_occlusion_capture.h"
static void require(bool value,const char* text) {
    if(!value) { std::cerr<<"FAIL: "<<text<<std::endl; std::exit(1); }
}
#include "firedodo_native_pbr_mesh_test.h"
#include "firedodo_native_pbr_lighting_test.h"
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
// Load every production/header dependency globally, then reuse the unchanged
// harness in its own namespace. Its inner linked helper defines/undefines
// main itself, so no outer main macro may span that include.
namespace projector_ao_helpers {
#include "firedodo_native_ambient_occlusion_gpu_test.cpp"
}
#include "../firedodo_native_directional_shadow_geometry.h"
#include "../firedodo_native_projector_shadow_scene.h"
#include "../firedodo_gl_projector_shadow_capture.h"
#define main projectorReusedDirectionalMain
namespace projector_caster_helpers {
#include "firedodo_native_directional_shadow_test.cpp"
}
#undef main

namespace projector_test {
using namespace firedodo_native;
namespace base=projector_ao_helpers::ao_test;
namespace infra=base::infra;
namespace gl=base::gl;
namespace caster=projector_caster_helpers;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V2=base::V2; using V3=base::V3; using M4=base::M4;
constexpr unsigned side=base::side,pixels=base::pixels,mapSide=32;
constexpr Id frameNumber=base::frameNumber;
constexpr auto readState=base::readState;
using Tape=std::array<std::vector<caster::Caster>,2>;
using Maps=std::array<std::vector<float>,2>;
static double fract(double value) { return value-std::floor(value); }
static double clamp(double value) { return infra::clamp(value); }
static ProjectorShadowParameters parameters(unsigned kind) {
    ProjectorShadowParameters p; p.identity={frameNumber,1,88201+kind,1}; p.extent={side,side};
    p.enabled=kind!=7; p.activeSlots={{p.enabled,p.enabled&&kind!=6}};
    p.cascadeExtent={{{mapSide,mapSide},{mapSide,mapSide}}}; p.inverseProjection=base::inverse();
    p.clip={{2,4,32,64}}; p.bias=kind==8?-.04f:0; p.offset=kind==8?1.f:.07f;
    p.replaceShadows=kind==1||kind==3||kind==5; p.penumbra=kind==5?1.8f:.9f;
    // Eye -> shadow texture coordinates have a genuinely noncommutative
    // X/Z shear and off-axis Y origin. Both selected maps are distinct.
    for(unsigned slot=0;slot<2;++slot) p.eyeToShadow[slot]={{.047f,0,.002f,.5f,0,.065f,0,.47f,0,0,-.008f,.35f,0,0,0,1}};
    p.eyeToShadow[1][3]=.58f; p.eyeToShadow[1][7]=.54f;
    // A separate long-range frustum keeps the authored 61m receiver inside
    // the actual caster footprint, so clip-distance fade cannot be hidden by
    // an already-lit map border. Its controlled bias straddles the .34375
    // caster at 4.1m with/without the real normal offset.
    if(kind==8) for(auto& matrix:p.eyeToShadow) { matrix[0]=matrix[5]=.004f; matrix[2]=0; }
    p.lightMapHdr=kind!=4&&kind!=5; p.blurEnabled=kind>=2&&kind<=5;
    p.depthWrapU=p.depthWrapV=SkyTextureWrap::Repeat; p.depthLinear=kind==3||kind==5;
    const auto b=base::parameters(kind==3||kind==5?9:10);
    p.blur=b.blur; for(auto& phase:p.blur) { phase.inverseProjection=p.inverseProjection; phase.kernScale=1.25f; }
    if(!p.depthLinear) { p.blur[0].depthLinear=true; p.blur[1].depthLinear=false; }
    else { p.blur[0].depthLinear=false; p.blur[1].depthLinear=true; }
    require(p.valid(),"independently authored projector packet"); return p;
}
static Tape tape() {
    Tape result;
    for(unsigned slot=0;slot<2;++slot) {
        const float sign=slot?1.f:-1.f;
        // The dominant caster ends at GL v=.5; its native-top counterpart
        // occupies the opposite half. Existing receivers straddle that edge,
        // making omitted/double shadow-map Y conversion visibly different.
        result[slot].emplace_back(sign<0?-.8125f:-.125f,sign<0?.125f:.8125f,-.625f,0.f,.34375f);
        auto& legacy=result[slot].emplace_back(-.4375f,.4375f,-.9375f,-.6875f,.21875f);
        legacy.state.mask=DirectionalShadowMask::LegacyMask; legacy.state.minimumAlpha=.45f;
        legacy.texture=caster::image(88250+slot,{{.7f,.3f,.2f,.125f},{.7f,.3f,.2f,.875f}},2,1);
        legacy.animation[3]=.5f; // actual animation selects the alpha-surviving half
        auto& pbr=result[slot].emplace_back(-.8125f,-.5625f,.6875f,.9375f,.15625f);
        pbr.state.mask=DirectionalShadowMask::PbrMask; pbr.state.minimumAlpha=.45f;
        pbr.texture=caster::image(88260+slot,{{.2f,.3f,.7f,.875f},{.2f,.3f,.7f,.125f}},2,1);
        pbr.state.baseColorTransform[4]=.1f; pbr.vertices[0].color[3]=255;
        for(auto& v:pbr.vertices) v.color[3]=255;
        auto& rigged=result[slot].emplace_back(.375f,.625f,.5625f,.875f,.28125f);
        rigged.skinned=true; rigged.matrices.skin.joints.resize(2);
        for(auto& joint:rigged.matrices.skin.joints) joint={{1,0,0,0,0,1,0,0,0,0,1,0}};
        rigged.matrices.skin.joints[0][3]=-.25f; rigged.matrices.skin.joints[1][7]=-.25f;
        auto& hidden=result[slot].emplace_back(-1.f,1.f,-1.f,1.f,.09375f);
        hidden.state.depthTest=false; // disabled depth must not write despite depthMask
        auto& rejected=result[slot].emplace_back(-1.f,1.f,-1.f,1.f,.0625f);
        rejected.state.mask=DirectionalShadowMask::PbrMask; rejected.state.minimumAlpha=.6f;
        rejected.texture=caster::image(88270+slot,{{.5f,.4f,.3f,.875f}});
        for(auto& v:rejected.vertices) v.color[3]=64;
    }
    return result;
}
static ProjectorShadowSnapshot capture(const ProjectorShadowParameters& p,const Tape& t) {
    std::array<std::vector<DirectionalShadowCasterSource>,2> draws;
    std::array<DirectionalShadowCascadeSource,2> sources{};
    for(unsigned slot=0;slot<2;++slot) {
        if(p.mapActive(slot)) for(unsigned i=0;i<t[slot].size();++i) draws[slot].push_back(t[slot][i].source(88400+slot*100+i));
        sources[slot]={true,draws[slot].data(),draws[slot].size()};
    }
    ProjectorShadowSnapshot snapshot; GrassCaptureDiagnostic diagnostic;
    const auto check=snapshot.capture(p,sources,&diagnostic);
    if(check!=GrassCheck::Ready) std::cerr<<"projector capture "<<int(check)<<" "<<diagnostic.attribute<<std::endl;
    require(check==GrassCheck::Ready&&snapshot.ready(),"deep owned complete two-slot caster snapshot"); return snapshot;
}
static Maps maps(const ProjectorShadowParameters& p,const Tape& t) {
    Maps result; for(unsigned slot=0;slot<2;++slot)
        result[slot]=p.mapActive(slot)?caster::expectedMap(t[slot],p.cascadeExtent[slot]):
            std::vector<float>(std::size_t(p.cascadeExtent[slot].width)*p.cascadeExtent[slot].height,1);
    return result;
}
// Hardware bilinear depth comparison is bounded from the four independently
// rasterized depth values. Its local 1/256 fractional-coordinate interval is
// the D3D minimum subtexel precision contract and a separately measured GL
// fixture envelope, not a universal OpenGL precision guarantee.
static base::Range comparison(const std::vector<float>& map,Extent extent,V2 uv,double reference,bool filteredInterval,bool wrongShadowY=false) {
    // The negative control omits the GL-bottom/native-top row conversion in
    // the shadow map itself. Receiver-depth wrap order is a separate policy.
    reference=clamp(reference); const double sx=uv[0]*extent.width-.5,sy=(wrongShadowY?uv[1]:1-uv[1])*extent.height-.5;
    const auto at=[&](int a,int b) { return reference<=map[std::size_t(std::clamp(b,0,int(extent.height)-1))*extent.width+std::clamp(a,0,int(extent.width)-1)]?1.:0.; };
    const auto evaluate=[&](double px,double py) { const int x=static_cast<int>(std::floor(px)),y=static_cast<int>(std::floor(py));
        const double u=px-x,v=py-y; return (at(x,y)*(1-u)+at(x+1,y)*u)*(1-v)+(at(x,y+1)*(1-u)+at(x+1,y+1)*u)*v; };
    if(!filteredInterval) return base::range(evaluate(sx,sy));
    constexpr double step=1./256.; base::Range result{1,0};
    const auto choices=[&](double coordinate) { std::vector<double> values{coordinate-step,coordinate+step}; const double edge=std::ceil(coordinate-step); if(edge<=coordinate+step) values.push_back(edge); return values; };
    for(double u:choices(sx)) for(double v:choices(sy)) {
        const double value=evaluate(u,v); result.lo=std::min(result.lo,value); result.hi=std::max(result.hi,value); }
    return result;
}
static const std::array<V2,16> poisson{{{{-.94201624,-.39906216}},{{.94558609,-.76890725}},{{-.094184101,-.92938870}},{{.34495938,.29387760}},
    {{-.91588581,.45771432}},{{-.81544232,-.87912464}},{{-.38277543,.27676845}},{{.97484398,.75648379}},
    {{.44323325,-.97511554}},{{.53742981,-.47373420}},{{-.26496911,-.41893023}},{{.79197514,.19090188}},
    {{-.24188840,.99706507}},{{-.81409955,.91437590}},{{.19984126,.78641367}},{{.14383161,-.14100790}}}};
static base::Range visibility(const ProjectorShadowParameters& p,const Maps& maps,const base::Image& image,unsigned pixel,unsigned slot,
    bool interval=false,bool noOffset=false,bool noFade=false,bool wrongShadowY=false,bool wrongJitter=false) {
    if(!p.mapActive(slot)) return base::range(1);
    const auto uv=base::centre(pixel); auto eye=base::position(image,uv,p.inverseProjection,p.depthWrapU,p.depthWrapV,false,p.depthLinear);
    const auto normal=base::norm(image,uv);
    if(!noOffset) for(unsigned c=0;c<3;++c) eye[c]+=normal[c]*p.offset;
    if(!(eye[2]>-p.clip[3])) return base::range(1);
    std::array<double,4> stc{}; const auto& matrix=p.eyeToShadow[slot];
    for(unsigned row=0;row<4;++row) for(unsigned c=0;c<4;++c) stc[row]+=matrix[row*4+c]*(c==3?1:eye[c]);
    for(unsigned c=0;c<3;++c) stc[c]/=stc[3]; stc[2]+=p.bias*.8;
    const auto size=p.cascadeExtent[slot]; base::Range sum; unsigned count=0;
    const auto add=[&](V2 query) { sum=base::add(sum,comparison(maps[slot],size,query,stc[2],interval,wrongShadowY)); ++count; };
    if(p.replaceShadows) {
        const V2 jitter=wrongJitter?uv:V2{{eye[0],eye[1]}};
        // GLSL angle constants are authored float values; use their exact
        // float spellings before the independent double arithmetic.
        const double a=fract(double(52.9829189f)*fract(jitter[0]*side*double(.06711056f)+jitter[1]*side*double(.00583715f)))*double(6.2831853f);
        const double radius=1.25*std::clamp(double(p.penumbra),.2,2.);
        for(const auto& disk:poisson) { const double x=std::cos(a)*disk[0]-std::sin(a)*disk[1],y=std::sin(a)*disk[0]+std::cos(a)*disk[1];
            add({{stc[0]+x*radius/size.width,stc[1]+y*radius/size.height}}); }
    } else {
        stc[0]=std::floor(size.width*stc[0]+fract(eye[1]*double(.666666666f)))/size.width;
        add({{stc[0],stc[1]}});
        for(const V2 t:std::array<V2,4>{{{{2,1.5}},{{1,-1.5}},{{-1,1.5}},{{-2,-1.5}}}})
            add({{stc[0]+t[0]/size.width,stc[1]+t[1]/size.height}});
    }
    sum=base::multiply(sum,base::range(1./count));
    const double weight=1-std::max(eye[2]+p.clip[2]*1.25,0.)/(p.clip[2]*.5);
    const double fade=noFade?0:std::max((eye[2]+p.clip[2])/(p.clip[2]-p.clip[3])*2-1,0.);
    return base::saturate(base::add(sum,base::range(fade/weight)));
}

struct Stock {
    base::Api& api; base::Stock shared; GLuint program=0; std::array<GLuint,2> shadowTextures{};
    std::array<std::array<std::vector<float>,3>,2> before,stored;
    explicit Stock(base::Api& a):api(a),shared(a) {
        program=api.glCreateProgram(); api.attach(program,GL_VERTEX_SHADER,"class2/deferred/sunLightV.glsl","");
        api.attach(program,GL_FRAGMENT_SHADER,"class2/deferred/sunLightF.glsl","#define SPOT_SHADOW 1\n");
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/shadowUtil.glsl","#define SPOT_SHADOW 1\n");
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/globalF.glsl","");
        const std::string fetch="#version 420 core\nuniform sampler2D normalMap;uniform sampler2D depthMap;uniform mat4 inv_proj;\n"
            "vec4 decodeNormal(vec4 e);float getDepth(vec2 uv){return texture(depthMap,uv).r;}\n"
            "vec4 getPositionWithDepth(vec2 uv,float d){vec4 p=inv_proj*vec4(uv*2.-1.,2.*d-1.,1);return p/p.w;}\n"
            "vec4 getPosition(vec2 uv){return getPositionWithDepth(uv,getDepth(uv));}vec4 getNorm(vec2 uv){return decodeNormal(texture(normalMap,uv));}\n";
        const GLuint f=api.glCreateShader(GL_FRAGMENT_SHADER); const char* bytes=fetch.c_str(); api.glShaderSource(f,1,&bytes,nullptr); api.glCompileShader(f);
        GLint good=0; api.glGetShaderiv(f,GL_COMPILE_STATUS,&good); require(good!=0,"stock projector exact fetch-provider compile"); api.glAttachShader(program,f); api.glDeleteShader(f);
        api.glLinkProgram(program); api.glGetProgramiv(program,GL_LINK_STATUS,&good);
        if(!good) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
        require(good!=0,"link unchanged full stock sunLightF + shadowUtil SPOT_SHADOW"); glGenTextures(2,shadowTextures.data());
    }
    static std::vector<float> channel(const std::vector<float>& rgba,unsigned slot) {
        std::vector<float> result(pixels); for(unsigned pixel=0;pixel<pixels;++pixel) result[pixel]=rgba[pixel*4+2+slot]; return result;
    }
    void draw(const ProjectorShadowParameters& p,const Maps& maps,const base::Image& image) {
        auto setup=base::parameters(0); setup.inverseProjection=p.inverseProjection; setup.depthLinear=p.depthLinear;
        setup.depthWrapU=p.depthWrapU; setup.depthWrapV=p.depthWrapV;
        shared.bind(program,image,setup,base::noise());
        for(unsigned slot=0;slot<2;++slot) {
            const auto size=p.cascadeExtent[slot]; std::vector<float> glDepth(std::size_t(size.width)*size.height,1);
            if(p.mapActive(slot)) for(unsigned y=0;y<size.height;++y) for(unsigned x=0;x<size.width;++x) glDepth[y*size.width+x]=maps[slot][(size.height-1-y)*size.width+x];
            api.glActiveTexture(GL_TEXTURE4+slot); api.glBindSampler(4+slot,0); glBindTexture(GL_TEXTURE_2D,shadowTextures[slot]);
            glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,size.width,size.height,0,GL_DEPTH_COMPONENT,GL_FLOAT,glDepth.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_COMPARE_REF_TO_TEXTURE); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_FUNC,GL_LEQUAL);
            api.glUniform1i(api.glGetUniformLocation(program,slot?"shadowMap5":"shadowMap4"),static_cast<GLint>(4+slot));
            std::array<float,16> matrix{}; for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) matrix[c*4+r]=p.eyeToShadow[slot][r*4+c];
            api.glUniformMatrix4fv(api.glGetUniformLocation(program,slot?"shadow_matrix[5]":"shadow_matrix[4]"),1,GL_FALSE,matrix.data());
        }
        api.glUniform4fv(api.glGetUniformLocation(program,"shadow_clip"),1,p.clip.data());
        const std::array<float,2> resolution{{float(p.cascadeExtent[0].width),float(p.cascadeExtent[0].height)}};
        api.glUniform2fv(api.glGetUniformLocation(program,"proj_shadow_res"),1,resolution.data());
        api.glUniform1f(api.glGetUniformLocation(program,"spot_shadow_bias"),p.bias); api.glUniform1f(api.glGetUniformLocation(program,"spot_shadow_offset"),p.offset);
        api.glUniform1f(api.glGetUniformLocation(program,"rtx_shadow_penumbra"),p.penumbra);
        api.glUniform1i(api.glGetUniformLocation(program,"rtx_replace_shadows"),p.replaceShadows?1:0); api.glUniform1i(api.glGetUniformLocation(program,"cube_snapshot"),p.enabled?0:1);
        const bool dither=glIsEnabled(GL_DITHER)!=0; glDisable(GL_DITHER);
        shared.target(3,p.lightMapHdr); glDrawArrays(GL_TRIANGLES,0,3); const auto raw=shared.readRgba();
        shared.floatTarget(); glDrawArrays(GL_TRIANGLES,0,3); const auto rawFloat=shared.readRgba();
        for(unsigned slot=0;slot<2;++slot) { stored[slot][0]=channel(raw,slot); before[slot][0]=channel(rawFloat,slot); }
        if(p.enabled) {
            ProjectorShadowParameters observed; std::string diagnostic; GLint active=0,after=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
            require(captureProjectorShadowParameters(api,program,p.identity,p.extent,p.activeSlots,p.lightMapHdr,observed,diagnostic),diagnostic.c_str()); glGetIntegerv(GL_ACTIVE_TEXTURE,&after);
            require(active==after&&observed.inverseProjection==p.inverseProjection&&observed.depthLinear==p.depthLinear&&observed.depthWrapU==p.depthWrapU&&observed.replaceShadows==p.replaceShadows,"actual linked projector typed capture preserves raw active unit/filter/inverse");
            for(unsigned slot=0;slot<2;++slot) if(p.activeSlots[slot]) require(observed.eyeToShadow[slot]==p.eyeToShadow[slot],"actual linked selected-slot shadow matrix capture");
        }
        for(unsigned phase=0;phase<2;++phase) {
            if(!p.blurEnabled) { for(unsigned slot=0;slot<2;++slot) { stored[slot][phase+1]=stored[slot][0]; before[slot][phase+1]=before[slot][0]; } continue; }
            const auto& b=p.blur[phase]; api.glUseProgram(shared.blurProgram);
            const GLint attr=api.glGetAttribLocation(shared.blurProgram,"position"); api.glEnableVertexAttribArray(static_cast<GLuint>(attr)); api.glVertexAttribPointer(static_cast<GLuint>(attr),3,GL_FLOAT,GL_FALSE,3*sizeof(float),nullptr);
            const auto inv=base::glInverseFor(b.inverseProjection); api.glUniformMatrix4fv(api.glGetUniformLocation(shared.blurProgram,"inv_proj"),1,GL_FALSE,inv.data());
            const std::array<float,2> screen{{float(side),float(side)}}; api.glUniform2fv(api.glGetUniformLocation(shared.blurProgram,"screen_res"),1,screen.data());
            api.glUniform1i(api.glGetUniformLocation(shared.blurProgram,"normalMap"),0); api.glUniform1i(api.glGetUniformLocation(shared.blurProgram,"depthMap"),1);
            api.glUniform2fv(api.glGetUniformLocation(shared.blurProgram,"delta"),1,b.delta.data()); api.glUniform1f(api.glGetUniformLocation(shared.blurProgram,"dist_factor"),b.distFactor); api.glUniform1f(api.glGetUniformLocation(shared.blurProgram,"kern_scale"),b.kernScale);
            for(unsigned k=0;k<4;++k) { const auto name="kern["+std::to_string(k)+"]"; api.glUniform3fv(api.glGetUniformLocation(shared.blurProgram,name.c_str()),1,b.kernel[k].data()); }
            api.glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D,shared.textures[1]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,b.depthLinear?GL_LINEAR:GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,b.depthLinear?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,base::glWrap(b.depthWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,base::glWrap(b.depthWrapV));
            api.glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D,shared.textures[3+phase]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,base::glWrap(b.lightWrapU)); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,base::glWrap(b.lightWrapV)); api.glUniform1i(api.glGetUniformLocation(shared.blurProgram,"lightMap"),3);
            shared.target(4+phase,phase==0||p.lightMapHdr); glDrawArrays(GL_TRIANGLES,0,3); const auto imageStored=shared.readRgba();
            shared.floatTarget(); glDrawArrays(GL_TRIANGLES,0,3); const auto imageFloat=shared.readRgba();
            for(unsigned slot=0;slot<2;++slot) { stored[slot][phase+1]=channel(imageStored,slot); before[slot][phase+1]=channel(imageFloat,slot); }
            AmbientOcclusionBlurParameters captured; std::string diagnostic;
            require(captureAmbientOcclusionBlur(api,shared.blurProgram,frameNumber,{side,side},phase,captured,diagnostic),diagnostic.c_str());
            require(captured.depthLinear==b.depthLinear&&captured.depthWrapU==b.depthWrapU&&captured.lightWrapV==b.lightWrapV&&captured.kernel==b.kernel,"actual linked both projector blur filter/wrap/kernel capture");
        }
        if(dither) glEnable(GL_DITHER); require(glIsEnabled(GL_DITHER)==(dither?GL_TRUE:GL_FALSE),"projector numeric test restores prior dither state");
        require(glGetError()==GL_NO_ERROR,"unchanged full stock projector and both blur GL clean");
    }
    ~Stock() { glDeleteTextures(2,shadowTextures.data()); api.glDeleteProgram(program); }
};
struct NativeObserver {
    std::vector<Com<IUnknown>> owners;
    Com<ID3D12RootSignature> root; Com<ID3D12DescriptorHeap> sources,rtv;
    Com<ID3D12Resource> constants,target; Com<ID3D12PipelineState> pipeline; base::ScalarRead read;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const ProjectorShadowVisibilityFrame& visibility,unsigned phase=0,bool depthProbe=false) {
        require(visibility.valid()&&phase<3&&(!phase||visibility.parameters().blurEnabled),"native projector observer binds a real retained phase");
        owners=visibility.retainDependencies(); require(owners.size()>=17,"immutable complete projector dependency generation");
        require(SUCCEEDED(owners[1].As(&root))&&SUCCEEDED(owners[5].As(&sources))&&SUCCEEDED(owners[11].As(&constants)),"actual projector root/SRV/phase-CB provenance");
        std::string source=nativeProjectorShadowVisibilityShader();
        if(depthProbe) {
            source+="\nfloat probePs(float4 pixel:SV_Position):SV_Target { static const float2 queries[16]={";
            for(unsigned i=0;i<base::depthQueries.size();++i) { if(i) source+=","; source+="float2("+std::to_string(base::depthQueries[i][0])+","+std::to_string(base::depthQueries[i][1])+")"; }
            source+="};return getDepth(queries[(uint)pixel.x]);}\n";
        }
        Com<ID3DBlob> vs,ps; std::string diagnostic;
        require(SUCCEEDED(directional_shadow_detail::compile(source.c_str(),"vs","vs_5_0",vs,&diagnostic))&&
            SUCCEEDED(directional_shadow_detail::compile(source.c_str(),depthProbe?"probePs":"rawPs","ps_5_0",ps,&diagnostic)),diagnostic.c_str());
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{}; desc.pRootSignature=root.Get(); desc.VS={vs->GetBufferPointer(),vs->GetBufferSize()}; desc.PS={ps->GetBufferPointer(),ps->GetBufferSize()};
        desc.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_RED; desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE; desc.RasterizerState.DepthClipEnable=TRUE; desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
        desc.SampleMask=UINT_MAX; desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE; desc.NumRenderTargets=1; desc.RTVFormats[0]=DXGI_FORMAT_R32_FLOAT; desc.SampleDesc.Count=1;
        require(SUCCEEDED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pipeline))),"same native projector raw shader R32 arithmetic observer");
        D3D12_RESOURCE_DESC texture{}; texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; texture.Width=texture.Height=side;
        texture.DepthOrArraySize=texture.MipLevels=1; texture.SampleDesc.Count=1; texture.Format=DXGI_FORMAT_R32_FLOAT; texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT; D3D12_CLEAR_VALUE clear{}; clear.Format=texture.Format;
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&texture,D3D12_RESOURCE_STATE_RENDER_TARGET,&clear,IID_PPV_ARGS(&target))),"owned native projector arithmetic target");
        D3D12_DESCRIPTOR_HEAP_DESC view{}; view.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; view.NumDescriptors=1;
        require(SUCCEEDED(device->CreateDescriptorHeap(&view,IID_PPV_ARGS(&rtv))),"native projector observer RTV"); const auto handle=rtv->GetCPUDescriptorHandleForHeapStart(); device->CreateRenderTargetView(target.Get(),nullptr,handle);
        ID3D12DescriptorHeap* heaps[]={sources.Get()}; list->SetDescriptorHeaps(1,heaps); list->SetGraphicsRootSignature(root.Get()); list->SetPipelineState(pipeline.Get());
        list->SetGraphicsRootConstantBufferView(0,constants->GetGPUVirtualAddress()+phase*ProjectorShadowVisibilityFrame::constantStride);
        auto table=sources->GetGPUDescriptorHandleForHeapStart(); table.ptr+=UINT64(phase*ProjectorShadowVisibilityFrame::descriptorStride)*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        list->SetGraphicsRootDescriptorTable(1,table); const D3D12_VIEWPORT viewport={0,0,float(side),float(side),0,1}; const D3D12_RECT scissor={0,0,LONG(side),LONG(side)};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor); list->OMSetRenderTargets(1,&handle,FALSE,nullptr);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST); list->DrawInstanced(3,1,0,0); infra::transition(list,target.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,readState); read.record(device,list,target.Get());
    }
};
struct Result {
    std::array<std::unique_ptr<ProjectorShadowVisibilityFrame>,2> owner;
    std::array<std::array<std::vector<float>,3>,2> planes;
    std::array<std::vector<float>,2> rawFloat;
    std::array<std::vector<float>,3> probes;
};
static void intervalClose(double actual,base::Range expected,const char* label,unsigned pixel,unsigned phase) {
    const double tolerance=base::arithmeticEnvelope(std::max(std::abs(expected.lo),std::abs(expected.hi)));
    if(!std::isfinite(actual)||actual<expected.lo-tolerance||actual>expected.hi+tolerance) {
        std::cerr<<label<<" phase="<<phase<<" x="<<pixel%side<<" y="<<pixel/side<<" actual="<<actual<<" independent=["<<expected.lo<<","<<expected.hi<<"] float="<<tolerance<<std::endl; require(false,label); }
}
static Result run(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& geometry,const ProjectorShadowParameters& p,
    std::unique_ptr<OpaqueGeometryFrame>* destroyMerged=nullptr) {
    auto authored=tape(); auto snapshot=capture(p,authored); auto expected=maps(p,authored);
    auto renderer=std::make_unique<ProjectorShadowRenderer>(); std::string diagnostic;
    require(SUCCEEDED(renderer->create(device,snapshot,&diagnostic)),diagnostic.c_str());
    require(renderer->drawCount()==snapshot.draws().size()&&renderer->frame()==frameNumber,"complete owned projector caster tape and actual frame");
    authored={}; snapshot.clear(); // CPU images, animations, skin palettes and vertices gone before recording/submission
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"native caster/selected slots/blur same-list command context");
    require(renderer->record(nullptr)==E_INVALIDARG&&!renderer->recorded(),"missing caster list leaves retry intact");
    require(SUCCEEDED(renderer->record(c.list()))&&renderer->recorded(),"actual owned two-map caster rendering");
    std::array<CloudReadback,2> mapReads;
    for(unsigned slot=0;slot<2&&!destroyMerged;++slot) { auto* map=renderer->resource(slot); const auto desc=map->GetDesc(); infra::transition(c.list(),map,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(mapReads[slot].create(device,map,static_cast<unsigned>(desc.Width),desc.Height))&&SUCCEEDED(mapReads[slot].record(c.list(),map)),"actual native projector map proof");
        infra::transition(c.list(),map,D3D12_RESOURCE_STATE_COPY_SOURCE,readState); }
    Result result; std::array<std::array<base::ScalarRead,3>,2> reads; std::array<NativeObserver,2> floats; std::array<NativeObserver,3> probes;
    for(unsigned slot=0;slot<2;++slot) {
        result.owner[slot]=std::make_unique<ProjectorShadowVisibilityFrame>();
        require(SUCCEEDED(result.owner[slot]->record(device,c.list(),*renderer,geometry,p,slot,&diagnostic)),diagnostic.c_str());
        require(result.owner[slot]->slot()==slot&&result.owner[slot]->validFor(frameNumber,{side,side}),"selected projector slot belongs to same opaque generation");
        reads[slot][0].record(device,c.list(),result.owner[slot]->raw());
        if(result.owner[slot]->firstBlur()) reads[slot][1].record(device,c.list(),result.owner[slot]->firstBlur());
        reads[slot][2].record(device,c.list(),result.owner[slot]->resource()); if(!destroyMerged) floats[slot].record(device,c.list(),*result.owner[slot]);
    }
    if(p.blurEnabled&&p.mapActive(0)&&!destroyMerged) for(unsigned phase=0;phase<3;++phase) probes[phase].record(device,c.list(),*result.owner[0],phase,true);
    // The dedicated destroyMerged case creates NO map/phase observers with
    // strong source references. Only the production visibility generation
    // retains source PSOs/buffers/descriptors/uploads/skin/maps before submit.
    renderer.reset(); if(destroyMerged) destroyMerged->reset();
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"native projector owners survive caller destruction before submit and consumer fence");
    for(unsigned slot=0;slot<2;++slot) {
        if(!destroyMerged) { std::vector<float> observed; require(SUCCEEDED(mapReads[slot].copyR32f(observed)),"decode actual owned native projector D32 map");
            require(observed.size()==expected[slot].size(),"enabled/inactive map dimensions exact");
            for(unsigned i=0;i<observed.size();++i) require(std::abs(observed[i]-expected[slot][i])<=2*std::numeric_limits<float>::epsilon(),"full actual native caster map equals independent static/rigged/masked/animated raster tape"); }
        result.planes[slot][0]=reads[slot][0].values(); result.planes[slot][2]=reads[slot][2].values();
        result.planes[slot][1]=result.owner[slot]->firstBlur()?reads[slot][1].values():result.planes[slot][0]; if(!destroyMerged) result.rawFloat[slot]=floats[slot].read.values();
    }
    if(p.blurEnabled&&p.mapActive(0)&&!destroyMerged) for(unsigned phase=0;phase<3;++phase) result.probes[phase]=probes[phase].read.values();
    return result;
}
static void cpuCases() {
    const auto p=parameters(0); auto t=tape(); auto snapshot=capture(p,t); const auto expected=maps(p,t);
    require(expected[0]!=expected[1]&&std::count_if(expected[0].begin(),expected[0].end(),[](float x){return x<1;})>0,"two real caster maps are spatially distinct and nonempty");
    auto wrong=t; wrong[0][1].animation=caster::identity(); require(caster::expectedMap(wrong[0],p.cascadeExtent[0])!=expected[0],"legacy texture animation materially changes alpha-surviving caster silhouette");
    wrong=t; wrong[0][3].skinned=false; require(caster::expectedMap(wrong[0],p.cascadeExtent[0])!=expected[0],"rigged actual palette changes caster silhouette");
    wrong=t; wrong[0][5].state.mask=DirectionalShadowMask::LegacyMask; require(caster::expectedMap(wrong[0],p.cascadeExtent[0])!=expected[0],"PBR vertex alpha differs from Legacy texture-only alpha");
    wrong=t; wrong[0][4].state.depthTest=true; require(caster::expectedMap(wrong[0],p.cascadeExtent[0])!=expected[0],"disabled depth test cannot write even when depth mask is true");
    auto source=t[0][0].source(88400); std::array<DirectionalShadowCascadeSource,2> sources{{{true,&source,1},{false,nullptr,0}}}; ProjectorShadowSnapshot retry;
    require(retry.capture(p,sources)==GrassCheck::Missing&&!retry.ready(),"missing selected caster pass rejects atomically"); sources[1].complete=true;
    auto bad=p; bad.activeSlots={{true,false}}; bad.enabled=false; require(retry.capture(bad,sources)==GrassCheck::InvalidData&&!retry.ready(),"disabled map cannot advertise selected caster slot");
    bad=p; bad.inverseProjection.fill(0); require(retry.capture(bad,sources)==GrassCheck::InvalidData&&!retry.ready(),"invalid projector camera fails atomically");
    require(retry.capture(p,sources)==GrassCheck::Ready,"same CPU snapshot valid retry after incomplete/invalid inputs");
    t={}; require(snapshot.draws().size()==12&&snapshot.textures().size()>=2,"owned deep caster/material/palette tape survives producer destruction");
    std::cout<<"[PASS] Projector snapshot and independent caster controls: two slots, static/masked/animated/rigged, PBR vertex alpha, effective depth state, atomic admission/retry"<<std::endl;
}
static void admission(ID3D12Device* device,ID3D12CommandQueue* queue,const OpaqueGeometryFrame& geometry) {
    auto p=parameters(2); auto snapshot=capture(p,tape()); ProjectorShadowRenderer renderer; std::string diagnostic;
    require(SUCCEEDED(renderer.create(device,snapshot,&diagnostic)),diagnostic.c_str()); CloudCommandContext c;
    require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"projector admission context"); ProjectorShadowVisibilityFrame retry;
    const auto initial=infra::info->GetNumStoredMessages();
    require(retry.record(device,c.list(),renderer,geometry,p,0,&diagnostic)==E_INVALIDARG&&!retry.valid()&&infra::info->GetNumStoredMessages()==initial,"unrecorded caster producer rejects before receiver commands/resources");
    require(SUCCEEDED(renderer.record(c.list())),"real projector caster source records for valid retry");
    const auto first=infra::info->GetNumStoredMessages();
    const auto reject=[&](const ProjectorShadowParameters& bad,unsigned slot) { require(retry.record(device,c.list(),renderer,geometry,bad,slot,&diagnostic)==E_INVALIDARG&&!retry.valid()&&retry.resource()==nullptr&&infra::info->GetNumStoredMessages()==first,"invalid projector receiver admission leaves no commands/resources and preserves retry"); };
    auto bad=p; ++bad.identity.frame; reject(bad,0); bad=p; ++bad.identity.epoch; reject(bad,0); bad=p; ++bad.identity.resource; reject(bad,0); bad=p; ++bad.identity.revision; reject(bad,0);
    bad=p; --bad.extent.width; reject(bad,0); bad=p; bad.eyeToShadow[0][0]+=.1f; reject(bad,0); bad=p; bad.bias=std::numeric_limits<float>::quiet_NaN(); reject(bad,0);
    bad=p; bad.activeSlots[1]=false; reject(bad,0); bad=p; bad.blur[0].kernel[0][0]=0; reject(bad,0); bad=p; bad.blur[1].frame++; reject(bad,0); reject(p,2);
    Com<IDXGIFactory4> factory; Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign; Com<IUnknown> firstDevice,otherDevice;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))&&SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&
        SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual foreign WARP identity fixture");
    require(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&firstDevice)))&&SUCCEEDED(foreign.As(&otherDevice))&&firstDevice.Get()!=otherDevice.Get(),"foreign device is not a repeated same-adapter COM singleton");
    require(retry.record(foreign.Get(),c.list(),renderer,geometry,p,0,&diagnostic)==E_INVALIDARG&&!retry.valid()&&infra::info->GetNumStoredMessages()==first,
        "foreign canonical device and list rejects before projector receiver commands/resources");
    require(SUCCEEDED(retry.record(device,c.list(),renderer,geometry,p,0,&diagnostic)),diagnostic.c_str()); require(retry.record(device,c.list(),renderer,geometry,p,0)==E_UNEXPECTED,"native receiver record once");
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"actual projector same-object valid retry fence");
    std::cout<<"[PASS] Projector receiver pre-command admission: unrecorded/frame/extent/matrix/active-slot/blur-generation/kernel/slot, valid retry and record-once"<<std::endl;
}
static Result cases(ID3D12Device* device,ID3D12CommandQueue* queue,Stock& stock) {
    auto merge=base::generation(device,queue); admission(device,queue,*merge.geometry); Result retained;
    unsigned wrongSlot=0,noFade=0,noOffset=0,wrongJitter=0,greenWeight=0,wrongOrientation=0,images=0;
    std::array<unsigned,3> filterControls{}; double maximumComparisonInterval=0,maximumBlurInterval=0;
    for(unsigned kind=0;kind<9;++kind) {
        const auto p=parameters(kind); const auto expectedMaps=maps(p,tape()); auto actual=run(device,queue,*merge.geometry,p);
        stock.draw(p,expectedMaps,merge.expected);
        if(p.blurEnabled&&p.mapActive(0)) {
            auto depthPacket=base::parameters(0); depthPacket.inverseProjection=p.inverseProjection; depthPacket.depthLinear=p.depthLinear; depthPacket.depthWrapU=p.depthWrapU; depthPacket.depthWrapV=p.depthWrapV; depthPacket.blur=p.blur;
            const auto glDepth=stock.shared.depthProbe(depthPacket);
            for(unsigned phase=0;phase<3;++phase) for(unsigned q=0;q<base::depthQueries.size();++q) {
                const bool linear=phase?p.blur[phase-1].depthLinear:p.depthLinear; const auto u=phase?p.blur[phase-1].depthWrapU:p.depthWrapU,v=phase?p.blur[phase-1].depthWrapV:p.depthWrapV;
                const auto uv=base::depthQueries[q]; const double exact=linear?base::linearDepth(merge.expected,uv,u,v):merge.expected.depth[base::point(uv,u,v)];
                base::closeArithmetic(actual.probes[phase][q],exact,"native retained per-phase projector depth Point/Linear arithmetic and integer wrapping",q,phase);
                intervalClose(glDepth[phase][q],linear?base::linearDepthRange(merge.expected,uv,u,v):base::range(exact),"actual linked GL per-phase depth sampling",q,phase);
                const double ignored=linear?merge.expected.depth[base::point(uv,u,v)]:base::linearDepth(merge.expected,uv,u,v); filterControls[phase]+=std::abs(ignored-exact)>base::arithmeticEnvelope(exact)?1u:0u;
            }
        }
        for(unsigned slot=0;slot<2;++slot) for(unsigned pixel=0;pixel<pixels;++pixel) {
            const auto ideal=visibility(p,expectedMaps,merge.expected,pixel,slot),sampleRange=visibility(p,expectedMaps,merge.expected,pixel,slot,true);
            maximumComparisonInterval=std::max(maximumComparisonInterval,sampleRange.hi-sampleRange.lo);
            intervalClose(actual.rawFloat[slot][pixel],sampleRange,"same-production-shader native R32 projector arithmetic versus independent PCF",pixel,0);
            intervalClose(stock.before[slot][0][pixel],sampleRange,"unchanged stock sunLightF/shadowUtil projector float arithmetic",pixel,0);
            if(p.lightMapHdr) base::close(actual.planes[slot][0][pixel],actual.rawFloat[slot][pixel],true,"actual native projector raw half storage",pixel);
            else base::closeNativeRawUnorm(actual.planes[slot][0][pixel],actual.rawFloat[slot][pixel],pixel);
            if(p.lightMapHdr) base::close(stock.stored[slot][0][pixel],stock.before[slot][0][pixel],true,"actual stock raw half storage",pixel);
            else require(base::glUnormAccepted(stock.stored[slot][0][pixel],stock.before[slot][0][pixel]),"actual GL projector raw permitted adjacent UNORM conversion");
            for(unsigned phase=1;phase<3;++phase) {
                if(!p.blurEnabled||!p.mapActive(slot)) { require(actual.planes[slot][phase][pixel]==actual.planes[slot][0][pixel],"no-blur/disabled/inactive native exact raw copy"); continue; }
                const auto& blur=p.blur[phase-1]; const double nativeReference=base::blur(merge.expected,blur,actual.planes[slot][phase-1],pixel,true);
                base::close(actual.planes[slot][phase][pixel],nativeReference,phase==1||p.lightMapHdr,"native independent normalized RED kernel and depth-aware blur",pixel);
                auto redPacket=blur; for(auto& k:redPacket.kernel) k[1]=k[0]; // generic interval evaluator's green slot now stores the SAME authored red weights
                const auto glRange=base::blurGlRange(merge.expected,redPacket,stock.stored[slot][phase-1],pixel); maximumBlurInterval=std::max(maximumBlurInterval,glRange.hi-glRange.lo);
                intervalClose(stock.before[slot][phase][pixel],glRange,"unchanged full blurLightF B/A red-channel arithmetic with local Linear depth interval",pixel,phase);
                if(phase==1||p.lightMapHdr) base::close(stock.stored[slot][phase][pixel],stock.before[slot][phase][pixel],true,"stock projector blur half storage",pixel);
                else require(base::glUnormAccepted(stock.stored[slot][phase][pixel],stock.before[slot][phase][pixel]),"stock final projector permitted adjacent UNORM store");
                const double green=base::blur(merge.expected,blur,actual.planes[slot][phase-1],pixel,false); greenWeight+=std::abs(green-nativeReference)>4*base::storageBound(nativeReference,phase==1||p.lightMapHdr)?1u:0u;
            }
            wrongSlot+=std::abs(visibility(p,expectedMaps,merge.expected,pixel,1-slot).lo-ideal.lo)>.02?1u:0u;
            noFade+=std::abs(visibility(p,expectedMaps,merge.expected,pixel,slot,false,false,true).lo-ideal.lo)>.02?1u:0u;
            noOffset+=std::abs(visibility(p,expectedMaps,merge.expected,pixel,slot,false,true).lo-ideal.lo)>.01?1u:0u;
            wrongOrientation+=std::abs(visibility(p,expectedMaps,merge.expected,pixel,slot,false,false,false,true).lo-ideal.lo)>.02?1u:0u;
            if(p.replaceShadows) wrongJitter+=std::abs(visibility(p,expectedMaps,merge.expected,pixel,slot,false,false,false,false,true).lo-ideal.lo)>.01?1u:0u;
            if(!p.mapActive(slot)) require(actual.planes[slot][2][pixel]==1,"disabled or unselected slot complete neutral image");
        }
        const auto preserved=base::readMerged(device,queue,*merge.geometry); require(preserved.depth==merge.expected.depth&&preserved.normal==merge.expected.normal,"native projector PCF and both blurs preserve all merged D32/encoded normal bytes and states");
        if(kind==1) retained=std::move(actual); images+=2;
        std::cout<<"[PASS] Projector image kind="<<kind<<" replace="<<p.replaceShadows<<" HDR="<<p.lightMapHdr<<" blur="<<p.blurEnabled<<": both selected slots, 256 raw/float and complete final comparisons"<<std::endl;
    }
    std::cout<<"[Projector control diagnostics] "<<images<<" slot images; counts slot="<<wrongSlot<<" clipfade="<<noFade<<" offset="<<noOffset<<" jitter="<<wrongJitter<<" greenWeights="<<greenWeight<<" Y="<<wrongOrientation<<" filters="<<filterControls[0]<<","<<filterControls[1]<<","<<filterControls[2]
        <<"; max local comparison interval="<<maximumComparisonInterval<<" max blur interval="<<maximumBlurInterval<<std::endl;
    require(wrongSlot&&noFade&&noOffset&&wrongJitter&&greenWeight&&wrongOrientation&&filterControls[0]&&filterControls[1]&&filterControls[2],"projector wrong-slot/fade/offset/screen-jitter/green-kernel/Y/each-depth-filter controls nonvacuous");
    std::cout<<"[PASS] All projector slot images and wrong slot/clip fade/offset/screen-jitter/green-kernel/Y/independent filter controls are nonvacuous"<<std::endl;
    // Sole pending producer lifetime proof, separate from map-byte observers.
    // Both renderer and merged wrapper are destroyed before this list submits.
    auto pending=base::generation(device,queue); auto p=parameters(0);
    auto owned=run(device,queue,*pending.geometry,p,&pending.geometry); require(!pending.geometry,"merged producer wrapper destruction precedes visibility submit");
    require(base::readScalar(device,queue,owned.owner[0]->resource())==owned.planes[0][2],"caller-destroyed projector and merged generation retained through subsequent consumer fence");
    const auto pendingMaps=maps(p,tape());
    for(unsigned slot=0;slot<2;++slot) for(unsigned pixel=0;pixel<pixels;++pixel) {
        auto expected=visibility(p,pendingMaps,pending.expected,pixel,slot,true);
        expected.lo-=infra::halfUlp(expected.lo); expected.hi+=infra::halfUlp(expected.hi);
        intervalClose(owned.planes[slot][2][pixel],expected,"sole production retained pending generation remains equal to independent projector reference",pixel,2);
    }
    return retained;
}

static TerrainSpotLightSnapshot spots(unsigned slot,const M4& inverse,float fade=.12f) {
    TerrainSpotLightSnapshot result; result.inverseProjection=inverse; result.shadowChannel=static_cast<int>(2+slot);
    TerrainSpotLight light; light.positionEye={{.1f,.15f,2.f}}; light.projectorOriginEye={{-.35f,.15f,.65f}};
    light.radius=128; light.falloff=.15f; light.colorLinear={{8,6,4}}; light.ambiance=0;
    light.projectorParameters={{.3f,128,0,fade}}; light.projection={}; light.projection[0]=light.projection[5]=.005f;
    light.projection[12]=light.projection[13]=light.projection[14]=.5f; light.projection[15]=1;
    result.lights={light}; result.projector=caster::image(88900,{{.8f,.7f,.6f,1}}); require(result.valid(),"actual bounded texture-bearing projector light"); return result;
}
static std::vector<float> light(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& scene,infra::Family family,int classic,Result& generation,unsigned slot,bool scalar,bool fixedOne,bool wrongSlot=false,bool removeFade=false,bool destroy=false) {
    CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"real common-family native projector consumer list");
    TerrainLightingDiagnosticFrame output; auto p=infra::parameters(classic); auto probe=infra::lighting(family,infra::packet(0));
    probe.inverseProjection=generation.owner[slot]->parameters().inverseProjection; auto spot=spots(slot,probe.inverseProjection,removeFade?0.f:.12f);
    TerrainSpotShadowSnapshot cpu; cpu.extent={side,side}; cpu.texels=fixedOne?std::vector<float>(pixels,1):generation.planes[wrongSlot?1-slot:slot][2];
    const bool pbr=family==infra::Family::PbrMesh||family==infra::Family::PbrTerrain||family==infra::Family::Legacy; std::string diagnostic;
    HRESULT hr; { infra::BaselineScope baseline; hr=output.record(device,c.list(),scene,p,&diagnostic,nullptr,nullptr,nullptr,&spot,
        scalar||fixedOne?&cpu:nullptr,pbr?&probe:nullptr,family==infra::Family::Legacy,nullptr,nullptr,nullptr,scalar||fixedOne?nullptr:generation.owner[slot].get()); }
    if(FAILED(hr)) std::cerr<<"projector common lighting hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"actual common-family native projector SRV lighting"); CloudReadback observer;
    require(SUCCEEDED(observer.create(device,output.color(),side,side))&&SUCCEEDED(observer.record(c.list(),output.color())),"actual native projector-lit HDR observer");
    cpu={}; spot={}; probe={}; if(destroy) generation.owner[slot].reset();
    require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"common lighting retains caller-destroyed selected native projector dependencies until consumer fence");
    std::vector<float> result; require(SUCCEEDED(observer.copyRgba32f(result)),"decode common native projector HDR"); return result;
}
static void lightingCases(ID3D12Device* device,ID3D12CommandQueue* queue,Result& generation) {
    unsigned images=0,contrast=0,slotChanges=0,fadeChanges=0;
    for(auto family:{infra::Family::Terrain,infra::Family::Simple,infra::Family::PbrMesh,infra::Family::PbrTerrain,infra::Family::Legacy}) {
        infra::Producer producer(family); { infra::BaselineScope baseline; producer.create(device,queue); }
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"real native material typed scene"); TerrainDeferredSceneFrame scene;
        require(SUCCEEDED(scene.record(device,commands.list(),producer.input))&&SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"real common material producer fence"); const auto before=infra::readInputs(device,queue,scene);
        if(family==infra::Family::Terrain) {
            CloudCommandContext c; require(SUCCEEDED(c.create(device,queue))&&SUCCEEDED(c.begin()),"projector lighting admission context"); TerrainLightingDiagnosticFrame retry; auto spot=spots(0,generation.owner[0]->parameters().inverseProjection);
            TerrainSpotShadowSnapshot duplicate; duplicate.extent={side,side}; duplicate.texels=generation.planes[0][2]; const auto first=infra::info->GetNumStoredMessages();
            require(retry.record(device,c.list(),scene,infra::parameters(0),nullptr,nullptr,nullptr,nullptr,&spot,&duplicate,nullptr,false,nullptr,nullptr,nullptr,generation.owner[0].get())==E_INVALIDARG&&!retry.valid(),"CPU and native projector map are exclusive before commands");
            require(retry.record(device,c.list(),scene,infra::parameters(0),nullptr,nullptr,nullptr,nullptr,&spot,nullptr,nullptr,false,nullptr,nullptr,nullptr,generation.owner[1].get())==E_INVALIDARG&&!retry.valid(),"wrong selected slot rejects before commands");
            auto wrong=spot; wrong.inverseProjection[0]+=.25f;
            require(retry.record(device,c.list(),scene,infra::parameters(0),nullptr,nullptr,nullptr,nullptr,&wrong,nullptr,nullptr,false,nullptr,nullptr,nullptr,generation.owner[0].get())==E_INVALIDARG&&!retry.valid()&&infra::info->GetNumStoredMessages()==first,"conflicting native projector camera rejects and allows same-object retry");
            { infra::BaselineScope baseline; require(SUCCEEDED(retry.record(device,c.list(),scene,infra::parameters(0),nullptr,nullptr,nullptr,nullptr,&spot,nullptr,nullptr,false,nullptr,nullptr,nullptr,generation.owner[0].get())),"same-object native projector lighting valid retry"); }
            require(SUCCEEDED(c.submit())&&SUCCEEDED(c.wait(30000)),"native projector lighting retry fence");
        }
        unsigned familyContrast=0;
        for(int classic=0;classic<2;++classic) for(unsigned slot=0;slot<2;++slot) {
            const auto cpu=light(device,queue,scene,family,classic,generation,slot,true,false),native=light(device,queue,scene,family,classic,generation,slot,false,false);
            const auto one=light(device,queue,scene,family,classic,generation,slot,true,true); images+=3;
            require(cpu==native,"complete actual common-family native selected-slot SRV equals exact same owned scalar-control image");
            for(unsigned pixel=0;pixel<pixels;++pixel) { require(cpu[pixel*4+3]==one[pixel*4+3],"projector shadow preserves material glow alpha"); for(unsigned c=0;c<3;++c)
                if(std::abs(cpu[pixel*4+c]-one[pixel*4+c])>infra::bound(cpu[pixel*4+c])*4) { ++contrast; ++familyContrast; } }
        }
        const auto normal=light(device,queue,scene,family,0,generation,0,true,false),swapped=light(device,queue,scene,family,0,generation,0,true,false,true),noFade=light(device,queue,scene,family,0,generation,0,true,false,false,true); images+=3;
        for(unsigned pixel=0;pixel<pixels;++pixel) for(unsigned c=0;c<3;++c) { slotChanges+=std::abs(normal[pixel*4+c]-swapped[pixel*4+c])>infra::bound(normal[pixel*4+c])*4?1u:0u; fadeChanges+=std::abs(normal[pixel*4+c]-noFade[pixel*4+c])>infra::bound(normal[pixel*4+c])*4?1u:0u; }
        require(familyContrast>0,"each real common opaque material receives decisive actual native projector shadows");
        const auto after=infra::readInputs(device,queue,scene); require(before.depth==after.depth&&before.planes==after.planes,"all material MRT/depth/glow bytes and states preserved by native projector lighting");
        if(family==infra::Family::Legacy) { const auto observed=light(device,queue,scene,family,0,generation,0,false,false,false,false,true); require(observed==normal,"last common lighting consumer owns visibility after wrapper destruction before submit"); ++images; }
        std::cout<<"[PASS] common projector family="<<infra::name(family)<<" decisive shadow channels="<<familyContrast<<std::endl;
    }
    require(contrast&&slotChanges&&fadeChanges,"actual common-lighting projector no-shadow/wrong-slot/late-light-shadowFade controls nonvacuous");
    std::cout<<"[PASS] "<<images<<" actual common-family classic0/1 projector lighting images; zero imported GL light map images; fixedOne="<<contrast<<" wrongSlot="<<slotChanges<<" lateFade="<<fadeChanges<<std::endl;
}
} // namespace projector_test

int main() {
    using namespace projector_test; gl::Context context; base::Api api; Stock stock(api); cpuCases(); stock.shared.pointProbe(); stock.shared.linearProbe();
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"hardware adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"hardware native D3D12 device"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"D3D12 complete diagnostics"); infra::info=messages.Get();
    require(SUCCEEDED(messages->SetMessageCountLimit(65536)),"bounded diagnostics without filters/drop"); Com<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC desc{};
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native direct queue"); auto result=cases(device.Get(),queue.Get(),stock); lightingCases(device.Get(),queue.Get(),result); infra::checkDebug();
    require(glGetError()==GL_NO_ERROR&&gl::debugErrors==0,"actual linked stock projector/blur GL error and debug clean"); return 0;
}
