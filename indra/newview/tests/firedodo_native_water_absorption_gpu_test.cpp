// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Bounded opaque-water absorption proof. The linked GL program extracts the
// absorption block verbatim from softenLightF; it is not a whole-soften link.
// Actual native terrain/Simple/PBR/legacy producers supply every G-buffer.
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

static void require(bool value,const char* text) {
    if(!value) { std::cerr<<"FAIL: "<<text<<std::endl; std::exit(1); }
}
#include "firedodo_native_pbr_mesh_test.h"
#include "firedodo_native_pbr_lighting_test.h"
#include "firedodo_native_legacy_material_test.h"
#include "firedodo_native_legacy_material_lighting_test.h"
namespace stock_gl {
#define main absorptionUnusedLinkedMain
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_gl_glow_linked_test.cpp"
#pragma warning(pop)
#undef main
}

namespace absorption_test {
using namespace firedodo_native;
namespace material=firedodo_native_test;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V3=std::array<double,3>; using V4=std::array<float,4>; using M4=std::array<float,16>;
constexpr unsigned side=16; constexpr Id frameNumber=9201;
constexpr auto readState=static_cast<D3D12_RESOURCE_STATES>(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
static ID3D12InfoQueue* info=nullptr;
static std::vector<std::pair<UINT64,UINT64>> oldCalls;
struct BaselineScope {
    UINT64 first=info->GetNumStoredMessages();
    ~BaselineScope() { oldCalls.emplace_back(first,info->GetNumStoredMessages()); }
};
static M4 identity() { M4 value{}; for(unsigned n=0;n<4;++n) value[n*5]=1; return value; }
static void transition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after}; list->ResourceBarrier(1,&barrier);
}
static double clamp(double value,double low=0,double high=1) { return std::max(low,std::min(high,value)); }
static double decode(double value) { return value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4); }
static double encode(double value) { return value<=.0031308?12.92*value:1.055*std::pow(value,1./2.4)-.055; }
static double dot(const V3& a,const V3& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
static V3 unit(V3 value) { const double length=std::sqrt(dot(value,value)); for(double& lane:value) lane/=length; return value; }
static double halfUlp(double value) {
    value=std::abs(value); if(value<std::ldexp(1.,-14)) return std::ldexp(1.,-24);
    int exponent=0; std::frexp(value,&exponent); return std::ldexp(1.,exponent-11);
}
// Two endpoint half-store ULPs plus a bounded 256-operation float envelope.
// No percentage or image-wide tolerance is used; exact preservation is exact.
static double bound(double value) { return 2*halfUlp(value)+256*double(std::numeric_limits<float>::epsilon())*std::max(1.,std::abs(value)); }
static void close(double actual,double expected,const char* text,unsigned x=0,unsigned y=0,unsigned c=0) {
    if(!std::isfinite(actual)||std::abs(actual-expected)>bound(expected)) {
        std::cerr<<text<<" x="<<x<<" y="<<y<<" c="<<c<<" actual="<<actual<<" expected="<<expected<<" bound="<<bound(expected)<<std::endl; require(false,text);
    }
}
static V3 eye(const WaterAbsorptionSnapshot& packet,float depth,unsigned x,unsigned y) {
    const std::array<double,4> clip{{2*(x+.5)/side-1,1-2*(y+.5)/side,depth,1}}; std::array<double,4> pos{};
    for(unsigned c=0;c<4;++c) for(unsigned r=0;r<4;++r) pos[c]+=clip[r]*packet.inverseProjection[r*4+c];
    return {{pos[0]/pos[3],pos[1]/pos[3],pos[2]/pos[3]}};
}
static V3 spectral(const WaterAbsorptionSnapshot& packet,float depth,unsigned x,unsigned y) {
    const auto pos=eye(packet,depth,x,y); const auto& p=packet.waterPlane;
    const double distance=std::max(0.,-(pos[0]*p[0]+pos[1]*p[1]+pos[2]*p[2]+p[3]));
    return {{std::exp(-.56*distance),std::exp(-.16*distance),std::exp(-.07*distance)}};
}
// Analytic off-axis GL inverse, stored as GL columns. The projection itself is
// independently specified, not recovered with the production converter.
static M4 glInverse(bool perspective) {
    if(!perspective) { M4 m=identity(); m[10]=-1; m[14]=-1.5f; return m; }
    const float n=.25f,f=128,sx=1.2f,sy=1.6f,ox=.17f,oy=-.11f;
    const float a=-(f+n)/(f-n),b=-2*f*n/(f-n);
    return {{1/sx,0,0,0, 0,1/sy,0,0, 0,0,0,1/b, ox/sx,oy/sy,-1,a/b}};
}
static WaterAbsorptionSnapshot packet(unsigned kind) {
    WaterAbsorptionSnapshot value; value.frame=frameNumber; value.extent={side,side}; const auto inverse=glInverse(kind==3);
    for(unsigned c=0;c<4;++c) { value.inverseProjection[c]=inverse[c]; value.inverseProjection[4+c]=inverse[4+c];
        value.inverseProjection[8+c]=2*inverse[8+c]; value.inverseProjection[12+c]=inverse[12+c]-inverse[8+c]; }
    // Eye z=-1.3 at actual raster .4: dry/1m/5m; camera .w sign changes
    // independently. The fifth control has a submerged camera and dry surface.
    value.waterPlane=kind==0?V4{{0,0,1,2}}:(kind==1?V4{{0,0,1,.3f}}:
        (kind==2?V4{{0,0,1,-3.7f}}:(kind==3?V4{{.3f,.4f,.8660254f,-4.7f}}:V4{{0,0,-1,-.3f}})));
    require(value.valid(),"independently defined unit plane and invertible native inverse"); return value;
}
struct QueryApi : stock_gl::Api {
    PFNGLGETUNIFORMINDICESPROC glGetUniformIndices=stock_gl::entry<PFNGLGETUNIFORMINDICESPROC>("glGetUniformIndices");
    PFNGLGETACTIVEUNIFORMSIVPROC glGetActiveUniformsiv=stock_gl::entry<PFNGLGETACTIVEUNIFORMSIVPROC>("glGetActiveUniformsiv");
};
struct StockAbsorption {
    QueryApi& api; GLuint program=0,vao=0,fbo=0,target=0;
    explicit StockAbsorption(QueryApi& a):api(a) {
        std::ifstream file("indra/newview/app_settings/shaders/class3/deferred/softenLightF.glsl"); require(file.good(),"read actual soften source");
        const std::string source((std::istreambuf_iterator<char>(file)),{});
        const auto first=source.find("    float water_dist_eye = dot(pos.xyz, waterPlane.xyz) + waterPlane.w;");
        const auto last=source.find("    // </FS:Firedodo>",first);
        require(first!=std::string::npos&&last!=std::string::npos,"source-extract exact soften spectral absorption branch");
        const std::string fragment="#version 420 core\nuniform vec4 waterPlane; uniform mat4 inv_proj; uniform vec3 inputSun; uniform int classic_mode;\n"
            "out vec4 frag_color; void main(){vec2 tc=gl_FragCoord.xy/vec2(16);vec4 pos=inv_proj*vec4(tc*2.-1.,-.2,1);pos/=pos.w;"
            "vec3 sunlit=inputSun;if(classic_mode>0)sunlit*=1.35;vec3 sunlit_linear=sunlit;\n"+source.substr(first,last-first)+
            "frag_color=vec4(sunlit_linear,1);}\n";
        program=api.glCreateProgram();
        const auto attach=[&](GLenum type,const std::string& text) { const GLuint shader=api.glCreateShader(type); const char* bytes=text.c_str();
            api.glShaderSource(shader,1,&bytes,nullptr); api.glCompileShader(shader); GLint good=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&good);
            if(!good) { char log[4096]={}; api.glGetShaderInfoLog(shader,sizeof(log),nullptr,log); std::cerr<<log; }
            require(good!=0,"compile exact extracted stock absorption branch"); api.glAttachShader(program,shader); api.glDeleteShader(shader); };
        attach(GL_VERTEX_SHADER,"#version 420 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.-1.,0,1);}");
        attach(GL_FRAGMENT_SHADER,fragment); api.attach(program,GL_FRAGMENT_SHADER,"class1/environment/srgbF.glsl","");
        api.glLinkProgram(program); GLint good=0; api.glGetProgramiv(program,GL_LINK_STATUS,&good);
        if(!good) { char log[4096]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
        require(good!=0,"linked extracted soften branch and unchanged stock srgb provider");
        api.glGenVertexArrays(1,&vao); api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glGenTextures(1,&target); glBindTexture(GL_TEXTURE_2D,target); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA32F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"owned GL spectral oracle target");
    }
    std::vector<float> draw(unsigned kind,int classic,const TerrainLightingParameters& params,WaterAbsorptionSnapshot& captured) {
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); api.glUseProgram(program); api.glBindVertexArray(vao);
        glViewport(0,0,side,side); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        const auto inverse=glInverse(kind==3); const auto expected=packet(kind); std::array<float,3> sun{};
        for(unsigned c=0;c<3;++c) sun[c]=static_cast<float>(classic?params.sunlight[c]:decode(params.sunlight[c]));
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"inv_proj"),1,GL_FALSE,inverse.data());
        api.glUniform4fv(api.glGetUniformLocation(program,"waterPlane"),1,expected.waterPlane.data());
        api.glUniform3fv(api.glGetUniformLocation(program,"inputSun"),1,sun.data()); api.glUniform1i(api.glGetUniformLocation(program,"classic_mode"),classic);
        glDrawArrays(GL_TRIANGLES,0,3); require(glGetError()==GL_NO_ERROR,"actual extracted stock GL draw clean");
        api.glActiveTexture(GL_TEXTURE7); GLint active=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&active); std::string diagnostic;
        require(captureWaterAbsorption(api,program,frameNumber,{side,side},captured,diagnostic),"actual linked typed waterPlane/inv_proj capture");
        GLint after=0; glGetIntegerv(GL_ACTIVE_TEXTURE,&after); require(active==after&&captured.waterPlane==expected.waterPlane&&
            captured.inverseProjection==expected.inverseProjection,"query-only capture owns exact effective payload and preserves GL bindings");
        std::vector<float> pixels(side*side*4); glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,pixels.data()); return pixels;
    }
    ~StockAbsorption() { glDeleteTextures(1,&target); api.glDeleteFramebuffers(1,&fbo); api.glDeleteVertexArrays(1,&vao); api.glDeleteProgram(program); }
};
enum class Family { Terrain,Simple,PbrMesh,PbrTerrain,Legacy };
static const char* name(Family family) { const char* names[]={"terrain","Simple","PBR mesh","PBR terrain","legacy normal/spec"}; return names[static_cast<unsigned>(family)]; }
struct Producer {
    TerrainSceneFrameOwner owner; TerrainSceneInput input; Family family;
    explicit Producer(Family f):family(f) {}
    void create(ID3D12Device* device,ID3D12CommandQueue* queue) {
        BaselineScope baseline; TerrainOutputSnapshot output; TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
        if(family==Family::Terrain||family==Family::PbrTerrain) {
            auto data=family==Family::Terrain?material::terrainPoolFixture(false,.4f,1,-1,false,frameNumber):material::pbrTerrainFixture().capture(frameNumber);
            config.emissive=family==Family::PbrTerrain; TerrainRenderer renderer; TerrainFrameView view; view.width=view.height=side; view.matrices={material::terrainPoolMatrices()};
            require(SUCCEEDED(renderer.create(device,queue,config,data))&&SUCCEEDED(renderer.record(data,view))&&SUCCEEDED(renderer.snapshot(output)),"real native terrain producer");
            data.clear(); require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"terrain source ownership through producer fence");
        } else if(family==Family::PbrMesh) {
            auto fixture=material::meshFixture(); auto data=fixture.capture(frameNumber); PbrMeshRenderer renderer; config.emissive=true;
            require(SUCCEEDED(renderer.create(device,queue,config,data))&&SUCCEEDED(renderer.record(data,material::meshView()))&&SUCCEEDED(renderer.snapshot(output)),"real native PBR mesh producer");
            data.clear(); fixture={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"PBR source ownership through producer fence");
        } else if(family==Family::Legacy) {
            auto fixture=material::legacyFixture(); fixture.material.envIntensity=.19f; fixture.material.emissiveBrightness=.23f; fixture.material.minimumAlpha=0;
            // Retain real active normal/spec maps and their spatial texture data.
            auto data=fixture.capture(frameNumber); LegacyMaterialRenderer renderer; config.emissive=true;
            require(SUCCEEDED(renderer.create(device,queue,config,data))&&SUCCEEDED(renderer.record(data,material::legacyView()))&&SUCCEEDED(renderer.snapshot(output)),"real native legacy normal/spec producer");
            data.clear(); fixture={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"legacy source ownership through producer fence");
        } else {
            std::array<GrassVertex,4> vertices{}; const std::array<std::array<float,3>,4> positions{{{{-1,-1,.4f}},{{-1,1,.4f}},{{1,-1,.4f}},{{1,1,.4f}}}};
            for(unsigned n=0;n<4;++n) { vertices[n].position=positions[n]; vertices[n].normal={0,0,1}; vertices[n].uv={.2f,.3f}; vertices[n].color={255,255,255,0}; }
            const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}}; SkyTextureSnapshot image; image.resource=9401; image.revision=1;
            image.filter=SkyTextureFilter::Point; image.mips={{1,1,{170,190,210,255}}}; GrassDrawSource draw; draw.resource=9402; draw.revision=1;
            draw.vertices=vertices.data(); draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size(); draw.texture=&image;
            GrassSnapshot data; require(data.capture({frameNumber,1,9403,1},&draw,1)==GrassCheck::Ready,"owned actual Simple geometry/material"); GrassRenderer renderer;
            require(SUCCEEDED(renderer.create(device,queue,config,data,nullptr,TexturedMeshMode::OpaqueSimple))&&SUCCEEDED(renderer.record(data,material::meshView()))&&SUCCEEDED(renderer.snapshot(output)),"real native Simple producer");
            data.clear(); image={}; require(SUCCEEDED(renderer.submit())&&SUCCEEDED(renderer.wait(30000)),"Simple source ownership through producer fence");
        }
        Frame frame; frame.number=frameNumber; frame.reset=Reset::FirstFrame;
        require(owner.adopt(std::move(output),frame,{side,side},input,Opaque|((family==Family::PbrMesh||family==Family::PbrTerrain)?Pbr:0u)),"actual family MRT/depth owned after native producer destruction");
    }
};
struct Inputs { std::array<std::vector<float>,4> planes; std::vector<float> depth; };
static Inputs readInputs(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& scene) {
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native MRT observer command list");
    std::array<CloudReadback,4> reads; CloudReadback z; Inputs data;
    const unsigned count=scene.emissive()?4u:3u;
    for(unsigned n=0;n<count;++n) { auto* source=scene.resource(n==3?4:n); transition(commands.list(),source,readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
        require(SUCCEEDED(reads[n].create(device,source,side,side))&&SUCCEEDED(reads[n].record(commands.list(),source)),"read actual native family MRT");
        transition(commands.list(),source,D3D12_RESOURCE_STATE_COPY_SOURCE,readState); }
    transition(commands.list(),scene.depth(),readState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(z.create(device,scene.depth(),side,side))&&SUCCEEDED(z.record(commands.list(),scene.depth())),"read actual native family D32");
    transition(commands.list(),scene.depth(),D3D12_RESOURCE_STATE_COPY_SOURCE,readState);
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"native MRT observer fence");
    for(unsigned n=0;n<count;++n) require(SUCCEEDED(reads[n].copyRgba32f(data.planes[n])),"decode actual family material bytes");
    if(count==3) data.planes[3].assign(side*side*4,0);
    require(SUCCEEDED(z.copyR32f(data.depth)),"decode actual family depth"); return data;
}
static TerrainLightingParameters parameters(int classic) {
    TerrainLightingParameters p; p.lightDirection={.36f,.48f,.8f}; p.lightNorm={0,1,0}; p.sunlight={.8f,.9f,1};
    p.ambient={.12f,.16f,.21f}; p.densityMultiplier=0; p.classicMode=static_cast<float>(classic); p.preExposure=1.25f; return p;
}
static TerrainPbrLightingSnapshot lighting(Family family,const WaterAbsorptionSnapshot& absorption) {
    auto p=family==Family::Legacy?material::legacyLightingSnapshot(frameNumber,material::LegacyLightingFixture{}):material::pbrLightingFixture(frameNumber);
    p.inverseProjection=absorption.inverseProjection;
    if(family==Family::Legacy) { p.radianceScale=.1f; p.irradianceScale=.4f;
        // A constant real LUT removes unrelated interpolation precision while
        // retaining native active normal/spec lookup and Fresnel geometry.
        for(unsigned n=0;n<4;++n) { const V4 texel{{.3f,0,0,1}}; std::memcpy(p.legacyLightFunc.mips[0].bytes.data()+n*16,texel.data(),16); }
        p.legacyLightFunc.revision=skyTextureContentRevision(p.legacyLightFunc); }
    return p;
}
static std::vector<float> render(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& scene,
    Family family,const TerrainLightingParameters& params,const WaterAbsorptionSnapshot* absorption,
    TerrainPbrLightingSnapshot probes,const TerrainPointLightSnapshot* points=nullptr) {
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"native absorption lighting commands");
    TerrainLightingDiagnosticFrame output; std::string diagnostic; TerrainSunShadowSnapshot shadows; shadows.extent={side,side}; shadows.texels.assign(side*side,1);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side/2;++x) shadows.texels[y*side+x]=params.classicMode>0?1.f:.65f;
    const bool packetRequired=family==Family::Legacy||family==Family::PbrMesh||family==Family::PbrTerrain;
    HRESULT hr; { BaselineScope baseline; hr=output.record(device,commands.list(),scene,params,&diagnostic,&shadows,nullptr,points,nullptr,nullptr,
        packetRequired?&probes:nullptr,family==Family::Legacy,nullptr,absorption); }
    if(FAILED(hr)) std::cerr<<"family="<<name(family)<<" hr="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr),"actual common opaque lighting admits captured absorption"); CloudReadback read;
    require(SUCCEEDED(read.create(device,output.color(),side,side))&&SUCCEEDED(read.record(commands.list(),output.color())),"native absorbed HDR observer");
    probes={}; shadows={}; require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"owned lighting generation survives caller packet destruction");
    std::vector<float> result; require(SUCCEEDED(read.copyRgba32f(result)),"decode native absorbed HDR"); return result;
}
static V3 normal(const Inputs& input,unsigned pixel) {
    const double x=input.planes[2][pixel*4]*4-2,y=input.planes[2][pixel*4+1]*4-2,f=x*x+y*y,g=std::sqrt(std::max(0.,1-f/4));
    return {{x*g,y*g,1-f/2}};
}
// Independent scalar stock legacy diffuse/spec/IBL and emissive equations.
// Its inputs are observed production typed MRT bytes, never HLSL readbacks.
static V3 oracle(const Inputs& data,Family family,const TerrainLightingParameters& params,const TerrainPbrLightingSnapshot& probes,
    const WaterAbsorptionSnapshot& absorption,unsigned x,unsigned y,bool active) {
    const unsigned pixel=y*side+x; const auto n=normal(data,pixel),position=eye(absorption,data.depth[pixel],x,y);
    const V3 l{{params.lightDirection[0],params.lightDirection[1],params.lightDirection[2]}};
    const auto v=unit({{-position[0],-position[1],-position[2]}}); const auto factor=active?spectral(absorption,data.depth[pixel],x,y):V3{{1,1,1}};
    const double shadow=x<side/2&&params.classicMode==0?.65:1;
    if(family==Family::PbrMesh||family==Family::PbrTerrain) {
        // Algebraic substitution into the independently maintained stock PBR
        // scalar oracle: only the directional sun input changes. Probes and
        // emissive are untouched. No native absorption helper is called.
        auto adjusted=params;
        for(unsigned c=0;c<3;++c) adjusted.sunlight[c]=static_cast<float>(params.classicMode>0?params.sunlight[c]*factor[c]:encode(decode(params.sunlight[c])*factor[c]));
        std::array<material::PbrVec4,4> planes{}; for(unsigned p=0;p<4;++p) for(unsigned c=0;c<4;++c) planes[p][c]=data.planes[p][pixel*4+c];
        const auto result=material::pbrLightingOracle(planes,data.depth[pixel],x,y,side,side,adjusted,probes,static_cast<float>(shadow));
        return {{result[0],result[1],result[2]}};
    }
    const auto& diffuse=data.planes[0]; const auto& spec=data.planes[1]; const double nl=clamp(dot(n,l));
    const double ambientFactor=1-.25*std::pow(clamp(std::abs(dot(n,l))),2);
    V3 ambient{},sun{},result{};
    for(unsigned c=0;c<3;++c) { const double raw=std::pow(params.ambient[c],.9)*.57*ambientFactor;
        ambient[c]=params.classicMode>0?raw:decode(raw); sun[c]=(params.classicMode>0?params.sunlight[c]*1.35:decode(params.sunlight[c]))*factor[c]; }
    if(family==Family::Legacy) {
        if(params.classicMode==0) { const double lum=dot(ambient,{{.2126,.7152,.0722}}); for(auto& lane:ambient) lane=lum; }
        if(probes.probesEnabled&&params.classicMode==0) for(unsigned c=0;c<3;++c) ambient[c]=ambient[c]*(1-probes.irradianceScale)+
            probes.irradiance.mips()[0].rgba[c]*probes.irradianceScale*probes.irradianceScale;
        const auto h=unit({{l[0]+v[0],l[1]+v[1],l[2]+v[2]}});
        const double nh=clamp(dot(n,h),.000001),nv=clamp(dot(n,v),.000001),vh=clamp(dot(v,h),.000001),safeNl=clamp(nl,.000001);
        const double fres=std::pow(1-vh,5)*.4+.5,gt=std::max(0.,std::min(2*nh*nv/vh,2*nh*safeNl/vh));
        const double specularTerm=std::min(safeNl*6,1.)*fres*.3*gt/(nh*safeNl);
        const double gloss=spec[pixel*4+3],env=data.planes[2][pixel*4+2],emissive=diffuse[pixel*4+3];
        for(unsigned c=0;c<3;++c) {
            const double albedo=decode(diffuse[pixel*4+c]);
            const double incident=params.classicMode>0?decode(ambient[c]*.9+encode(std::min(std::pow(nl,1.2),shadow))*sun[c]*.7):ambient[c]+std::min(nl,shadow)*sun[c];
            double color=albedo*incident;
            if(gloss>0) { color+=shadow*specularTerm*(params.classicMode>0?decode(sun[c]):sun[c])*decode(spec[pixel*4+c]);
                const double reflection=clamp(probes.radiance.mips()[0].rgba[c]*probes.radianceScale,0,10);
                const double rf=std::pow(clamp(1-dot(v,n),.3),2)*gloss; color+=reflection*.25*decode(spec[pixel*4+c])*rf*(1-color); }
            color=color*(1-emissive)+albedo*emissive;
            if(env>0) { const double rf=std::min(std::pow(1-dot(v,n),2)+env,1.);
                color=color*(1-env)+probes.radiance.mips()[0].rgba[c]*probes.radianceScale*.5*(env*rf)*env; }
            result[c]=std::max(0.,color)*(params.classicMode>0?1.1:1)*params.preExposure;
        }
    } else for(unsigned c=0;c<3;++c) {
        const double direct=params.classicMode>0?std::pow(std::min(nl,shadow),1.2):std::min(nl,shadow);
        const double incident=params.classicMode>0?decode(ambient[c]*.9+encode(direct)*sun[c]*.7):ambient[c]+direct*sun[c];
        result[c]=decode(diffuse[pixel*4+c])*incident*(params.classicMode>0?1.1:1)*params.preExposure;
    }
    return result;
}
static void admissions(ID3D12Device* device,ID3D12CommandQueue* queue,const TerrainDeferredSceneFrame& scene) {
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"absorption admission list");
    const auto valid=packet(2); auto probes=lighting(Family::PbrMesh,valid); TerrainLightingDiagnosticFrame retry; std::string diagnostic;
    const auto reject=[&](WaterAbsorptionSnapshot bad,const TerrainPbrLightingSnapshot* pbr=nullptr) {
        const auto first=info->GetNumStoredMessages(); require(retry.record(device,commands.list(),scene,parameters(0),&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,pbr,false,nullptr,&bad)==E_INVALIDARG&&
            !retry.valid()&&retry.color()==nullptr&&info->GetNumStoredMessages()==first,"invalid absorption fails before commands/resources and preserves valid retry"); };
    auto bad=valid; bad.frame++; reject(bad); bad=valid; bad.extent.width--; reject(bad); bad=valid; bad.waterPlane={}; reject(bad);
    bad=valid; bad.inverseProjection.fill(0); reject(bad); bad=valid; bad.waterPlane[3]=std::numeric_limits<float>::quiet_NaN(); reject(bad);
    bad=valid; probes.inverseProjection[14]+=.1f; reject(bad,&probes);
    { BaselineScope baseline; require(SUCCEEDED(retry.record(device,commands.list(),scene,parameters(0),&diagnostic,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,false,nullptr,&valid)),"correct absorption packet retries the same lighting object"); }
    require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"valid retry consumer fence");
    std::cout<<"[PASS] Absorption admission: stale frame/extent, incomplete plane/singular inverse/NaN and conflicting existing inverse reject before commands; same-object valid retry"<<std::endl;
}
static void cases(ID3D12Device* device,ID3D12CommandQueue* queue,StockAbsorption& stock) {
    unsigned missing=0,wholeRgb=0,cameraDistance=0,oldInverse=0,classicPlacement=0,images=0;
    for(Family family:{Family::Terrain,Family::Simple,Family::PbrMesh,Family::PbrTerrain,Family::Legacy}) {
        Producer producer(family); producer.create(device,queue); CloudCommandContext initial;
        require(SUCCEEDED(initial.create(device,queue))&&SUCCEEDED(initial.begin()),"actual producer deferred adoption commands"); TerrainDeferredSceneFrame scene;
        { BaselineScope baseline; require(SUCCEEDED(scene.record(device,initial.list(),producer.input)),"actual family deferred native MRT copy"); }
        require(SUCCEEDED(initial.submit())&&SUCCEEDED(initial.wait(30000)),"deferred generation ready"); const auto inputs=readInputs(device,queue,scene);
        for(float z:inputs.depth) require(z==.4f,"real native opaque producer complete raster depth .4");
        if(family==Family::Simple) admissions(device,queue,scene);
        for(int classic:{0,1}) for(unsigned kind=0;kind<5;++kind) {
            const auto params=parameters(classic); WaterAbsorptionSnapshot absorbed; const auto gl=stock.draw(kind,classic,params,absorbed);
            auto probes=lighting(family,absorbed); const auto native=render(device,queue,scene,family,params,&absorbed,probes); ++images;
            const auto fixed=render(device,queue,scene,family,params,nullptr,probes);
            for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
                const unsigned pixel=y*side+x,g=((side-1-y)*side+x)*4; const auto factor=spectral(absorbed,inputs.depth[pixel],x,y);
                const auto correct=oracle(inputs,family,params,probes,absorbed,x,y,true),before=oracle(inputs,family,params,probes,absorbed,x,y,false);
                for(unsigned c=0;c<3;++c) {
                    const double sun=(classic?params.sunlight[c]*1.35:decode(params.sunlight[c]))*factor[c];
                    require(std::abs(gl[g+c]-sun)<128*std::numeric_limits<float>::epsilon()*std::max(1.,std::abs(sun)),"actual extracted stock GL spectral branch matches independent double exponential/reconstruction");
                    close(native[pixel*4+c],correct[c],"native common-family absorbed lighting vs independent stock oracle",x,y,c);
                    close(fixed[pixel*4+c],before[c],"null policy preserves previous common-family baseline",x,y,c);
                    if(std::abs(before[c]-correct[c])>bound(correct[c])*8) ++missing;
                    if(std::abs(before[c]*factor[c]-correct[c])>bound(correct[c])*8) ++wholeRgb;
                    const double wrongCamera=std::exp(-(c==0?.56:(c==1?.16:.07))*std::max(0.,-double(absorbed.waterPlane[3])));
                    if(std::abs(wrongCamera-factor[c])>.03) ++cameraDistance;
                    if(classic&&std::abs(before[c]*factor[c]-correct[c])>bound(correct[c])*8) ++classicPlacement;
                }
                require(native[pixel*4+3]==1&&fixed[pixel*4+3]==1,"absorption preserves output coverage/glow alpha contract");
                if(kind==0||kind==4) for(unsigned c=0;c<4;++c) require(native[pixel*4+c]==fixed[pixel*4+c],"dry surface unchanged regardless above/below camera sign");
                if(kind==3) { auto wrong=absorbed; wrong.inverseProjection=packet(0).inverseProjection; const auto wrongFactor=spectral(wrong,inputs.depth[pixel],x,y);
                    if(std::abs(wrongFactor[0]-factor[0])>.02) ++oldInverse; }
            }
        }
        // Sun-zero equivalence isolates every unaffected term: ambient, real
        // default-probe IBL, actual material emission/fullbright and local light.
        const auto absorbed=packet(2); auto p=parameters(0); p.sunlight={0,0,0}; auto probes=lighting(family,absorbed);
        TerrainPointLightSnapshot points; points.inverseProjection=absorbed.inverseProjection; points.lights={{{{.25f,-.15f,.4f}},4,{{1.3f,.9f,1.8f}},.3f}};
        const auto active=render(device,queue,scene,family,p,&absorbed,probes,&points),disabled=render(device,queue,scene,family,p,nullptr,probes,&points);
        require(active==disabled,"absorption affects no ambient/IBL/emissive/fullbright/local term when direct sun is zero");
        const auto after=readInputs(device,queue,scene); require(after.depth==inputs.depth&&after.planes==inputs.planes,"absorption preserves native D32 and every source material/glow-alpha byte exactly");
        std::cout<<"[PASS] Real "<<name(family)<<" producer: classic0/1 depth0/1/5, off-axis tilted reconstruction, above/below camera dry controls, full-image oracle and source preservation"<<std::endl;
    }
    require(missing>0&&wholeRgb>0&&cameraDistance>0&&oldInverse>0&&classicPlacement>0,"all independent wrong-policy negative controls are nonvacuous");
    std::cout<<"[PASS] "<<images<<" native lighting images; decisive controls missing="<<missing<<" wholeRGB="<<wholeRgb<<" cameraDistance="<<cameraDistance<<" oldInverse="<<oldInverse<<" classicPlacement="<<classicPlacement<<std::endl;
}
static void checkDebug() {
    unsigned clears=0,samplers=0; const auto inside=[](UINT64 n) { for(const auto& p:oldCalls) if(n>=p.first&&n<p.second) return true; return false; };
    constexpr const char* point="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    constexpr const char* linear="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_MIP_LINEAR is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    // The unchanged PBR-terrain AlphaRamp fixture selects Linear; the existing
    // TerrainTextureUpload maps it to MIN_MAG_LINEAR_MIP_POINT, retaining the
    // ignored ALWAYS comparison field (terrain_resources.h:74,82,253).
    // Admit only its full SDK message/ID inside the old producer call scope.
    constexpr const char* linearMipPoint="ID3D12Device::CreateSampler2: ComparisonFunc is D3D12_COMPARISON_FUNC_ALWAYS, but D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT is not a comparison filter. This is OK, as the ComparisonFunc will simply be ignored, but is was likely not the intent.";
    for(UINT64 n=0;n<info->GetNumStoredMessages();++n) {
        SIZE_T bytes=0; require(SUCCEEDED(info->GetMessage(n,nullptr,&bytes)),"debug size"); std::vector<unsigned char> data(bytes); auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        require(SUCCEEDED(info->GetMessage(n,message,&bytes)),"debug read"); if(message->Severity<=D3D12_MESSAGE_SEVERITY_ERROR) { std::cerr<<message->pDescription<<std::endl; require(false,"absorption D3D12 error/corruption"); }
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING) {
            if(inside(n)&&(message->ID==D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE||message->ID==D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE)) ++clears;
            else if(inside(n)&&message->ID==static_cast<D3D12_MESSAGE_ID>(1361)&&(!std::strcmp(message->pDescription,point)||!std::strcmp(message->pDescription,linear)||!std::strcmp(message->pDescription,linearMipPoint))) ++samplers;
            else { std::cerr<<message->pDescription<<std::endl; require(false,"new/unclassified absorption warning"); }
        }
    }
    require(info->GetNumMessagesDiscardedByMessageCountLimit()==0,"no discarded absorption diagnostics");
    std::cout<<"[PASS] D3D12 absorption: new/unclassified warnings=0 errors/corruption=0 discarded=0; scoped unchanged clear="<<clears<<" sampler="<<samplers
        <<" stored="<<info->GetNumStoredMessages()<<" boundedCapacity="<<info->GetMessageCountLimit()<<std::endl;
}
} // namespace absorption_test
int main() {
    using namespace absorption_test; stock_gl::Context context; QueryApi api; StockAbsorption stock(api);
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device; require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) { std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break; } adapter.Reset();
    }
    require(device!=nullptr,"hardware D3D12 device"); Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"debug info queue"); info=messages.Get();
    // The 110 lighting controls plus real producers intentionally retain every
    // old clear/sampler diagnostic. Increase capacity, never filter or discard.
    require(SUCCEEDED(info->SetMessageCountLimit(65536)),"bounded complete diagnostic storage for all absorption controls");
    D3D12_COMMAND_QUEUE_DESC descriptor{}; Com<ID3D12CommandQueue> queue; require(SUCCEEDED(device->CreateCommandQueue(&descriptor,IID_PPV_ARGS(&queue))),"native direct queue");
    cases(device.Get(),queue.Get(),stock); checkDebug(); require(glGetError()==GL_NO_ERROR&&stock_gl::debugErrors==0,"linked stock GL no errors/debug messages"); return 0;
}
