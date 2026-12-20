// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Native underwater continuation vs unchanged underWaterF + waterFogF + srgbF.
// Known native scene pixels are test inputs; production imports no GL image.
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
#include "../firedodo_gl_glow_capture.h"
#include "../firedodo_gl_glow_depth_bias.h"
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_alpha_blend_scene.h"
#include "../firedodo_native_glow_scene.h"
#include "../firedodo_native_bloom_scene.h"
#include "../firedodo_native_grass_renderer.h"
#include "../firedodo_native_resolved_scene_queue.h"
#include "../firedodo_native_water_scene_inputs.h"
#include "../firedodo_native_water_exclusion.h"
#include "../firedodo_native_water_exclusion_scene.h"
#include "../firedodo_native_water_haze_scene.h"
#include "../firedodo_native_water_scene_recorder.h"
#include "../firedodo_native_water_opaque_haze_recording.h"
#include "../firedodo_gl_water_underwater_capture.h"

namespace haze_control {
#include "firedodo_native_water_haze_test.cpp"
}
namespace linked_control {
#define main underwaterOldLinkedHarnessMain
#pragma warning(push)
#pragma warning(disable:4716)
#include "firedodo_gl_glow_linked_test.cpp"
#pragma warning(pop)
#undef main
}
namespace haze=haze_control;
namespace old=haze_control::old;
namespace base=haze_control::base;
using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;
using V4=std::array<float,4>;
using D3=std::array<double,3>;
using D4=std::array<double,4>;
constexpr unsigned side=base::side;
using Pixels=std::array<V4,side*side>;
static void require(bool value,const char* label) { base::require(value,label); }
static std::array<float,16> glMatrix(const std::array<float,16>& row) {
    std::array<float,16> result{};
    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c) result[c*4+r]=row[r*4+c];
    return result;
}
struct UnderFixture {
    base::Fixture camera;
    WaterSnapshot source;
    std::vector<V4> normalPixels;
    unsigned normalSide=1;
    float raster=.75f,eyeDepth=13;
    explicit UnderFixture(unsigned kind=0) {
        raster=kind==4?1.f:.75f; eyeDepth=kind==6?97.f:13.f;
        base::configure(camera,raster,eyeDepth);
        if(kind==4) {
            // Exact GL and D3D far endpoint Z=W. Do not rely on independently
            // rounded orthographic products to manufacture a LEQUAL tie.
            auto& pose=camera.view.matrices[0];
            for(unsigned c=0;c<4;++c) {
                pose.glModelViewProjection[8+c]=pose.glModelViewProjection[12+c];
                pose.modelViewProjection[8+c]=pose.modelViewProjection[12+c];
            }
        }
        camera.config.layout=CloudTargetLayout::ViewerHDR;
        camera.config.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
        auto parameters=camera.source.parameters();
        parameters.underwater=true; parameters.productionLighting=false;
        parameters.productionProbeSelection=false; parameters.productionOptics=true;
        parameters.refScale=(kind==0||kind==4)?0.f:.125f;
        parameters.eye={{0,0,-1}}; parameters.phaseTime=.75f;
        parameters.waveDirection1={{.2f,-.3f}}; parameters.waveDirection2={{-.4f,.1f}};
        parameters.underwaterFog.captured=true;
        parameters.underwaterFog.waterPlane={{0,0,1,-2}};
        parameters.underwaterFog.fogColor={{.04f,.32f,.7f,.6f}};
        parameters.underwaterFog.density=kind==3?0.f:(kind==6?1.25f:2.25f);
        parameters.underwaterFog.ks=.7f;
        if(kind==5) parameters.underwaterFog.waterPlane={{0,0,-1,-2}};
        normalSide=kind==0||kind==4?1:4;
        normalPixels.resize(normalSide*normalSide);
        for(unsigned y=0;y<normalSide;++y) for(unsigned x=0;x<normalSide;++x)
            normalPixels[y*normalSide+x]={{normalSide==1?.5f:.55f+x*.1f,
                normalSide==1?.5f:.2f+y*.15f,1,1}};
        SkyTextureSnapshot texture; texture.resource=4801; texture.role=SkyTextureRole::Environment;
        texture.format=SkyTextureFormat::LinearRGBA32F; texture.filter=SkyTextureFilter::Point;
        texture.u=texture.v=SkyTextureWrap::Repeat; SkyTextureMip mip;
        mip.width=mip.height=normalSide; mip.bytes.resize(normalPixels.size()*sizeof(V4));
        std::memcpy(mip.bytes.data(),normalPixels.data(),mip.bytes.size()); texture.mips.push_back(std::move(mip));
        texture.revision=skyTextureContentRevision(texture);
        WaterDrawSource draw; draw.resource=4802; draw.revision=1;
        draw.vertices=camera.source.vertices().data(); draw.vertexCount=camera.source.vertices().size();
        draw.indices=camera.source.indices().data(); draw.indexCount=camera.source.indices().size();
        require(source.capture({703,1,4803,1},&draw,1,&texture,1,parameters)==WaterCheck::Ready,
            "own native underwater geometry, one actual normal and typed NoClip fog");
    }
};
static std::shared_ptr<WaterExclusionRenderer> exclusion(ID3D12Device* device) {
    std::vector<old::ExclusionQuad> tape{{0,0,3,side,.5f,0},{3,0,10,side,.5f,1},{10,0,side,side,.5f,0}};
    std::vector<WaterExclusionDrawSource> draws;
    for(unsigned n=0;n<tape.size();++n) draws.push_back(tape[n].source(4820+n));
    WaterExclusionSnapshot packet;
    require(packet.capture({703,1,4825,1},{side,side},draws.data(),draws.size())==GrassCheck::Ready,"own actual binary underwater exclusion bands");
    auto result=std::make_shared<WaterExclusionRenderer>(); std::string diagnostic;
    require(SUCCEEDED(result->create(device,packet,&diagnostic)),"actual native private-depth exclusion producer"); return result;
}
static std::vector<unsigned char> maskOracle() {
    std::vector<unsigned char> result(side*side);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result[y*side+x]=x<3?0:(x<10?255:0);
    return result;
}
static Pixels nativePixels() {
    Pixels result{};
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        result[y*side+x]={{.125f+x/32.f,.0625f+y/32.f,.125f+(x+2*y)/64.f,x<8?0.f:(x<12?.25f:2.f)}};
    result[(side-1)*side+side-1][0]=2; return result;
}
static std::vector<float> nativeDepth(float waterDepth) {
    std::vector<float> result(side*side);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x)
        result[y*side+x]=x<4?.5f:(x<8?waterDepth:1.f);
    return result;
}
static void clearScene(base::Target& target,ID3D12GraphicsCommandList* list,const Pixels& pixels,const std::vector<float>& depths) {
    target.clear(list); base::BaselineScope scope(false);
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned p=y*side+x; const D3D12_RECT rect{LONG(x),LONG(y),LONG(x+1),LONG(y+1)};
        list->ClearRenderTargetView(target.rtv->GetCPUDescriptorHandleForHeapStart(),pixels[p].data(),1,&rect);
        list->ClearDepthStencilView(target.dsv->GetCPUDescriptorHandleForHeapStart(),D3D12_CLEAR_FLAG_DEPTH,depths[p],0,1,&rect);
    }
}
static V4 pixel(const base::Output& image,unsigned n) {
    V4 result{}; for(unsigned c=0;c<4;++c) result[c]=image.color[0][n*4+c]; return result;
}
static std::unique_ptr<NativeWaterSceneRecorder> continuation(ID3D12Device* device,const UnderFixture& fixture,
    const NativeWaterSceneInputs& inputs,std::shared_ptr<WaterExclusionRenderer> mask,
    std::shared_ptr<WaterHazeRenderer> hazeProducer=nullptr) {
    auto result=std::make_unique<NativeWaterSceneRecorder>(); std::string diagnostic; HRESULT hr;
    { base::BaselineScope scope(true);
      hr=result->create(device,fixture.camera.config,fixture.source,fixture.camera.view,inputs,&diagnostic,
        nullptr,nullptr,nullptr,nullptr,false,nullptr,nullptr,false,nullptr,std::move(mask),false,std::move(hazeProducer)); }
    if(FAILED(hr)) std::cerr<<"underwater create="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr)&&result->ready()&&!result->recorded()&&result->sceneUploadCount()==0&&
        result->preservesSceneAlpha()&&result->outputCoverage(),"native underwater continuation needs no unused lighting/probe/shadow generation");
    return result;
}
struct FogValue { D3 scattered{}; double D=1; };
static FogValue noClipFog(const WaterUnderwaterFogParameters& parameters,const D3& pos) {
    FogValue result; double distance=0; for(double value:pos) distance+=value*value;
    distance=std::sqrt(distance); require(distance>0,"NoClip oracle finite nonzero view vector");
    D3 view{},intersection{}; double es=0;
    for(unsigned c=0;c<3;++c) { view[c]=pos[c]/distance; es-=view[c]*parameters.waterPlane[c]; }
    if(parameters.waterPlane[3]>0) for(unsigned c=0;c<3;++c) intersection[c]=view[c]*parameters.waterPlane[3]/es;
    double length=0; for(unsigned c=0;c<3;++c) length+=(pos[c]-intersection[c])*(pos[c]-intersection[c]);
    length=(std::max)(std::sqrt(length),.1);
    const double kd=parameters.density,ks=parameters.ks,e0=(std::max)(-double(parameters.waterPlane[3]),0.);
    const double t1=-kd*std::pow(.98,ks*e0),t2=kd+ks*es,t3=std::pow(.98,t2*length)-1;
    require(std::abs(t2)>1e-4,"NoClip oracle avoids singular integral");
    const double L=std::pow((std::min)(t1/t2*t3,1.),1./1.7); result.D=std::pow(.98,length*kd);
    for(unsigned c=0;c<3;++c) result.scattered[c]=haze::linear(parameters.fogColor[c])*L;
    return result;
}
static double repeat(double value) { return value-std::floor(value); }
static V4 sample(const Pixels& image,double u,double v,bool linear) {
    if(!linear) {
        const unsigned x=(std::min)(side-1,static_cast<unsigned>(std::floor(std::clamp(u,0.,1.)*side)));
        const unsigned glY=(std::min)(side-1,static_cast<unsigned>(std::floor(std::clamp(v,0.,1.)*side)));
        return image[(side-1-glY)*side+x];
    }
    const double px=u*side-.5,py=v*side-.5; const int ix=static_cast<int>(std::floor(px)),iy=static_cast<int>(std::floor(py));
    const double fx=px-ix,fy=py-iy; V4 result{};
    for(unsigned dy=0;dy<2;++dy) for(unsigned dx=0;dx<2;++dx) {
        const unsigned x=unsigned(std::clamp(ix+int(dx),0,int(side)-1)),glY=unsigned(std::clamp(iy+int(dy),0,int(side)-1));
        const double weight=(dx?fx:1-fx)*(dy?fy:1-fy);
        for(unsigned c=0;c<4;++c) result[c]+=static_cast<float>(weight*image[(side-1-glY)*side+x][c]);
    }
    return result;
}
static float sampleMask(const std::vector<unsigned char>& mask,double u,double v,bool linear) {
    Pixels image{}; for(unsigned n=0;n<side*side;++n) image[n][0]=mask[n]/255.f;
    return sample(image,u,v,linear)[0];
}
static D3 wave(const UnderFixture& fixture,unsigned x,unsigned y,bool weighted=false) {
    const double ndcX=(x+.5)*2/side-1,ndcY=1-(y+.5)*2/side;
    const double u=(ndcX+.75)/1.5,v=(ndcY+.75)/1.5;
    const std::array<D3,4> position{{{{-.75,-.75,.9}},{{-.75,.75,.9}},{{.75,-.75,.9}},{{.75,.75,.9}}}};
    const std::array<double,4> bary=u+v<=1?std::array<double,4>{{1-u-v,v,u,0}}:
        std::array<double,4>{{0,1-u,1-v,u+v-1}};
    std::array<std::array<double,2>,3> uv{}; const auto& p=fixture.source.parameters();
    for(unsigned i=0;i<4;++i) {
        const double vx=position[i][0]+(std::cos(position[i][0]*.08)+std::sin(position[i][1]*.02))*6;
        const double vy=position[i][1];
        const std::array<std::array<double,2>,3> at{{
            {{vx*.04+p.waveDirection1[0]*p.phaseTime*.055,vy*.04+p.waveDirection1[1]*p.phaseTime*.055}},
            {{vx*.45+p.waveDirection2[0]*p.phaseTime*.13,vy*.9+p.waveDirection2[1]*p.phaseTime*.13}},
            {{vx*.1+p.waveDirection1[0]*p.phaseTime*.1,vy*.2+p.waveDirection1[1]*p.phaseTime*.1}}}};
        for(unsigned n=0;n<3;++n) for(unsigned c=0;c<2;++c) uv[n][c]+=at[n][c]*bary[i];
    }
    D3 result{};
    for(unsigned n=0;n<3;++n) {
        const unsigned sx=(std::min)(fixture.normalSide-1,unsigned(std::floor(repeat(uv[n][0])*fixture.normalSide)));
        const unsigned sy=(std::min)(fixture.normalSide-1,unsigned(std::floor(repeat(uv[n][1])*fixture.normalSide)));
        const auto& texel=fixture.normalPixels[sy*fixture.normalSide+sx];
        const double weight=!weighted?1.:(n==0?1.:(n==1?.4:.6));
        for(unsigned c=0;c<3;++c) result[c]+=(texel[c]*2-1)*weight;
    }
    double length=0; for(double value:result) length+=value*value; length=std::sqrt(length);
    for(auto& value:result) value/=length; return result;
}
static D4 stockPixel(const UnderFixture& fixture,const Pixels& input,const std::vector<unsigned char>& mask,
    unsigned x,unsigned y,bool linear,bool weighted=false,bool opaqueExponent=false,bool clippedFog=false,bool fullMask=false) {
    const double nx=(x+.5)*2/side-1,ny=1-(y+.5)*2/side;
    const double denominator=2*fixture.raster-1+.2;
    const double u=.5+.5*nx/denominator,v=.5+.5*ny/denominator;
    const auto w=wave(fixture,x,y,weighted); const double m=fullMask?1.:sampleMask(mask,u,v,linear);
    const auto refracted=sample(input,u+w[0]*fixture.source.parameters().refScale*m,
        v+w[1]*fixture.source.parameters().refScale*m,linear);
    auto fog=noClipFog(fixture.source.parameters().underwaterFog,{{nx,ny,-fixture.eyeDepth}});
    if(clippedFog) { const auto& plane=fixture.source.parameters().underwaterFog.waterPlane;
        if(nx*plane[0]+ny*plane[1]-fixture.eyeDepth*plane[2]+plane[3]>0) fog={}; }
    const double D=opaqueExponent?std::pow(fog.D,1.7):fog.D; D4 result{};
    for(unsigned c=0;c<3;++c) result[c]=(std::max)(0.,refracted[c]*D+fog.scattered[c]);
    result[3]=(std::max)(0.,double(refracted[3])); return result;
}
struct FilterGradient { D4 x{},y{}; };
static FilterGradient filterGradient(const Pixels& image,double u,double v,double radiusU=0,double radiusV=0) {
    // Bilinear derivatives are convex combinations of adjacent texel deltas.
    // Include every adjacent pair reached by the bounded coordinate interval,
    // including a filter footprint crossing a texel or clamp edge.
    FilterGradient result;
    const int firstX=int(std::floor((u-radiusU)*side-.5)),lastX=int(std::floor((u+radiusU)*side-.5))+1;
    const int firstY=int(std::floor((v-radiusV)*side-.5)),lastY=int(std::floor((v+radiusV)*side-.5))+1;
    const auto texel=[&](int x,int y)->const V4& {
        return image[(side-1-unsigned(std::clamp(y,0,int(side)-1)))*side+unsigned(std::clamp(x,0,int(side)-1))];
    };
    for(int y=firstY;y<=lastY;++y) for(int x=firstX;x<=lastX;++x) for(unsigned c=0;c<4;++c) {
        if(x<lastX) result.x[c]=(std::max)(result.x[c],std::abs(double(texel(x+1,y)[c])-texel(x,y)[c]));
        if(y<lastY) result.y[c]=(std::max)(result.y[c],std::abs(double(texel(x,y+1)[c])-texel(x,y)[c]));
    }
    return result;
}
static D4 samplerPrecisionBound(const UnderFixture& fixture,const Pixels& input,const std::vector<unsigned char>& mask,unsigned x,unsigned y) {
    // D3D12 constants and the D3D11.3 functional spec section 7.18.16.1:
    // https://learn.microsoft.com/en-us/windows/win32/direct3d12/constants
    // https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm
    // The specified minimum eight fractional filter bits permit one 1/256 weight
    // step. First propagate the local R8 mask-filter error through refScale,
    // then combine the color filter's own weight error and coordinate error.
    // This bound depends on this pixel's actual source gradients, not a scene
    // percentage or an arbitrary widened comparison epsilon.
    constexpr double quantum=1./(1u<<D3D12_SUBTEXEL_FRACTIONAL_BIT_COUNT);
    const double nx=(x+.5)*2/side-1,ny=1-(y+.5)*2/side;
    const double u=.5+.5*nx/(2*fixture.raster-1+.2),v=.5+.5*ny/(2*fixture.raster-1+.2);
    Pixels maskPixels{}; for(unsigned n=0;n<side*side;++n) maskPixels[n][0]=mask[n]/255.f;
    const auto maskGradient=filterGradient(maskPixels,u,v);
    const double maskError=(maskGradient.x[0]+maskGradient.y[0])*quantum;
    const auto w=wave(fixture,x,y); const double scale=fixture.source.parameters().refScale;
    const double radiusU=std::abs(w[0]*scale)*maskError,radiusV=std::abs(w[1]*scale)*maskError;
    const double m=sampleMask(mask,u,v,true);
    const auto gradient=filterGradient(input,u+w[0]*scale*m,v+w[1]*scale*m,radiusU,radiusV);
    const auto fog=noClipFog(fixture.source.parameters().underwaterFog,{{nx,ny,-fixture.eyeDepth}});
    D4 result{}; for(unsigned c=0;c<4;++c)
        result[c]=(gradient.x[c]*(quantum+side*radiusU)+gradient.y[c]*(quantum+side*radiusV))*(c<3?fog.D:1.);
    return result;
}
struct UnderApi : linked_control::Api {
    PFNGLGETUNIFORMINDICESPROC glGetUniformIndices=linked_control::entry<PFNGLGETUNIFORMINDICESPROC>("glGetUniformIndices");
    PFNGLGETACTIVEUNIFORMSIVPROC glGetActiveUniformsiv=linked_control::entry<PFNGLGETACTIVEUNIFORMSIVPROC>("glGetActiveUniformsiv");
    decltype(&::glGetTexParameteriv) glGetTexParameteriv=&::glGetTexParameteriv;
    decltype(&::glGetTexParameterfv) glGetTexParameterfv=&::glGetTexParameterfv;
};
struct StockUnderwater {
    UnderApi& api; GLuint program=0,vao=0,vbo=0,ibo=0,fbo=0,target=0,z=0,color=0,mask=0,normal=0;
    explicit StockUnderwater(UnderApi& value):api(value) {
        program=api.glCreateProgram();
        api.attach(program,GL_VERTEX_SHADER,"class1/environment/waterV.glsl","");
        api.attach(program,GL_FRAGMENT_SHADER,"class3/environment/underWaterF.glsl","#define TRANSPARENT_WATER 1\n");
        api.attach(program,GL_FRAGMENT_SHADER,"class1/environment/waterFogF.glsl","");
        api.attach(program,GL_FRAGMENT_SHADER,"class1/environment/srgbF.glsl","");
        api.attach(program,GL_FRAGMENT_SHADER,"class1/deferred/globalF.glsl","");
        // None of underWaterF's active inputs consumes atmosphere varyings.
        // This bounded link stubs only these unused helpers, not water/fog math.
        const auto stub=[&](GLenum stage,const char* text) { const GLuint shader=api.glCreateShader(stage);
            api.glShaderSource(shader,1,&text,nullptr); api.glCompileShader(shader); GLint ok=0; api.glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
            require(ok!=0,"compile unused atmospheric linkage stub"); api.glAttachShader(program,shader); api.glDeleteShader(shader); };
        stub(GL_VERTEX_SHADER,"#version 420 core\nvoid calcAtmospherics(vec3 value){}\n");
        stub(GL_FRAGMENT_SHADER,"#version 420 core\nvec3 atmosFragLighting(vec3 light,vec3 additive,vec3 atten){return light;}\n");
        api.glLinkProgram(program); GLint linked=0; api.glGetProgramiv(program,GL_LINK_STATUS,&linked);
        if(!linked) { char log[8192]={}; api.glGetProgramInfoLog(program,sizeof(log),nullptr,log); std::cerr<<log; }
        require(linked!=0,"actual unchanged stock waterV/underWaterF/fog/srgb link");
        require(api.glGetUniformLocation(program,"normal_matrix")==-1&&api.glGetUniformLocation(program,"bumpMap2")==-1&&
            api.glGetUniformLocation(program,"depthMap")==-1,"actual underwater optimized inactive inputs are not invented capture requirements");
        api.glGenVertexArrays(1,&vao); api.glGenBuffers(1,&vbo); api.glGenBuffers(1,&ibo);
        api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        const GLint position=api.glGetAttribLocation(program,"position"); require(position>=0,"actual water position attribute");
        api.glEnableVertexAttribArray(GLuint(position)); api.glVertexAttribPointer(GLuint(position),3,GL_FLOAT,GL_FALSE,sizeof(WaterVertex),nullptr);
        api.glGenFramebuffers(1,&fbo); api.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glGenTextures(1,&target); glBindTexture(GL_TEXTURE_2D,target); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,side,side,0,GL_RGBA,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
        glGenTextures(1,&z); glBindTexture(GL_TEXTURE_2D,z); glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT24,side,side,0,GL_DEPTH_COMPONENT,GL_FLOAT,nullptr);
        api.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,z,0);
        require(api.glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"owned bounded stock underwater framebuffer");
        glGenTextures(1,&color); glGenTextures(1,&mask); glGenTextures(1,&normal);
    }
    Pixels draw(const UnderFixture& fixture,const Pixels& pixels,const std::vector<unsigned char>& excluded,bool linear) {
        api.glUseProgram(program); api.glBindVertexArray(vao); api.glBindBuffer(GL_ARRAY_BUFFER,vbo);
        api.glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(fixture.source.vertices().size()*sizeof(WaterVertex)),fixture.source.vertices().data(),GL_STATIC_DRAW);
        api.glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,ibo); api.glBufferData(GL_ELEMENT_ARRAY_BUFFER,
            GLsizeiptr(fixture.source.indices().size()*sizeof(std::uint32_t)),fixture.source.indices().data(),GL_STATIC_DRAW);
        const auto& p=fixture.source.parameters(); const auto& pose=fixture.camera.view.matrices[0];
        const auto clip=glMatrix(pose.glModelViewProjection),model=glMatrix(pose.modelView);
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"modelview_projection_matrix"),1,GL_FALSE,clip.data());
        api.glUniformMatrix4fv(api.glGetUniformLocation(program,"modelview_matrix"),1,GL_FALSE,model.data());
        api.glUniform3fv(api.glGetUniformLocation(program,"eyeVec"),1,p.eye.data());
        api.glUniform1f(api.glGetUniformLocation(program,"time"),p.phaseTime);
        auto uniform2=linked_control::entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
        uniform2(api.glGetUniformLocation(program,"waveDir1"),1,p.waveDirection1.data());
        uniform2(api.glGetUniformLocation(program,"waveDir2"),1,p.waveDirection2.data());
        api.glUniform1f(api.glGetUniformLocation(program,"waterHeight"),p.waterHeight);
        api.glUniform1f(api.glGetUniformLocation(program,"refScale"),p.refScale);
        api.glUniform1f(api.glGetUniformLocation(program,"mirror_flag"),0);
        api.glUniform4fv(api.glGetUniformLocation(program,"waterPlane"),1,p.underwaterFog.waterPlane.data());
        api.glUniform4fv(api.glGetUniformLocation(program,"waterFogColor"),1,p.underwaterFog.fogColor.data());
        api.glUniform1f(api.glGetUniformLocation(program,"waterFogDensity"),p.underwaterFog.density);
        api.glUniform1f(api.glGetUniformLocation(program,"waterFogKS"),p.underwaterFog.ks);
        Pixels bottom{}; std::vector<unsigned char> bottomMask(side*side);
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) { bottom[y*side+x]=pixels[(side-1-y)*side+x]; bottomMask[y*side+x]=excluded[(side-1-y)*side+x]; }
        const auto sceneTexture=[&](unsigned unit,GLuint texture,const char* name,GLint format,GLenum lanes,GLenum type,const void* data,unsigned size,bool repeated=false) {
            api.glActiveTexture(GL_TEXTURE0+unit); glBindTexture(GL_TEXTURE_2D,texture);
            glTexImage2D(GL_TEXTURE_2D,0,format,size,size,0,lanes,type,data);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,repeated?GL_NEAREST:(linear?GL_LINEAR:GL_NEAREST));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,repeated?GL_NEAREST:(linear?GL_LINEAR:GL_NEAREST));
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,repeated?GL_REPEAT:GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,repeated?GL_REPEAT:GL_CLAMP_TO_EDGE);
            api.glUniform1i(api.glGetUniformLocation(program,name),GLint(unit));
        };
        sceneTexture(0,color,"screenTex",GL_RGBA16F,GL_RGBA,GL_FLOAT,bottom.data(),side);
        sceneTexture(1,mask,"exclusionTex",GL_R8,GL_RED,GL_UNSIGNED_BYTE,bottomMask.data(),side);
        sceneTexture(2,normal,"bumpMap",GL_RGBA32F,GL_RGBA,GL_FLOAT,fixture.normalPixels.data(),fixture.normalSide,true);
        auto captured=p; WaterDrawMatrices capturedPose; WaterSceneSampling capturedSampling; std::string diagnostic;
        const auto beforeActive=GLint(GL_TEXTURE2); GLint afterActive=0;
        require(captureWaterUnderwaterDrawState(api,program,captured,capturedPose,diagnostic)&&
            captured.underwaterFog.waterPlane==p.underwaterFog.waterPlane&&captured.underwaterFog.fogColor==p.underwaterFog.fogColor&&
            captured.underwaterFog.density==p.underwaterFog.density&&captured.underwaterFog.ks==p.underwaterFog.ks&&
            captured.refScale==p.refScale&&capturedPose.modelView==pose.modelView&&
            capturedPose.modelViewProjection==pose.modelViewProjection,"actual linked typed underwater uniforms capture inactive-input-safe native packet");
        require(captureWaterUnderwaterSceneSampling(api,program,{{color,0,mask}},capturedSampling,diagnostic)&&
            capturedSampling.depthUnused&&capturedSampling.samplers[0].filter==(linear?WaterSceneFilter::Linear:WaterSceneFilter::Point),
            "actual linked underwater sampler packet explicitly omits inactive depth");
        glGetIntegerv(GL_ACTIVE_TEXTURE,&afterActive); require(afterActive==beforeActive,"linked capture restores caller active unit");
        api.glBindFramebuffer(GL_FRAMEBUFFER,fbo); glDrawBuffer(GL_COLOR_ATTACHMENT0); glReadBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0,0,side,side); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST);
        glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE); glClearColor(0,0,0,0); glClearDepth(1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT); glDrawElements(GL_TRIANGLES,GLsizei(fixture.source.indices().size()),GL_UNSIGNED_INT,nullptr);
        Pixels read{},result{}; glReadPixels(0,0,side,side,GL_RGBA,GL_FLOAT,read.data());
        for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) result[y*side+x]=read[(side-1-y)*side+x];
        require(glGetError()==GL_NO_ERROR&&linked_control::debugErrors==0,"unchanged stock underwater branch GL debug clean"); return result;
    }
    ~StockUnderwater() {
        api.glUseProgram(0); api.glBindVertexArray(0); api.glDeleteVertexArrays(1,&vao);
        api.glDeleteBuffers(1,&vbo); api.glDeleteBuffers(1,&ibo); api.glDeleteFramebuffers(1,&fbo);
        const GLuint textures[]={target,z,color,mask,normal}; glDeleteTextures(5,textures); api.glDeleteProgram(program);
    }
};
static void cpuCases() {
    UnderFixture fixture; const auto good=fixture.source.parameters(); auto params=good;
    const auto draw=fixture.source.draws()[0]; WaterDrawSource source;
    source.resource=draw.resource; source.revision=draw.revision; source.vertices=fixture.source.vertices().data();
    source.vertexCount=fixture.source.vertices().size(); source.indices=fixture.source.indices().data(); source.indexCount=fixture.source.indices().size();
    WaterSnapshot packet;
    const auto capture=[&] { return packet.capture(fixture.source.identity(),&source,1,fixture.source.normalTextures().data(),1,params); };
    require(capture()==WaterCheck::Ready,"valid typed underwater CPU packet");
    for(unsigned kind=0;kind<5;++kind) {
        params=good;
        if(kind==0) params.underwaterFog.captured=false;
        if(kind==1) params.underwaterFog.density=std::numeric_limits<float>::quiet_NaN();
        if(kind==2) params.underwaterFog.ks=-1;
        if(kind==3) params.underwaterFog.waterPlane={{0,0,0,-2}};
        if(kind==4) params.underwaterFog.fogColor[1]=std::numeric_limits<float>::infinity();
        require(capture()==WaterCheck::InvalidData&&!packet.ready()&&packet.vertices().empty(),"invalid fog metadata atomically rejects old underwater generation");
        params=good; require(capture()==WaterCheck::Ready,"valid underwater CPU retry");
    }
    std::cout<<"[PASS] Underwater CPU: typed finite fog/plane and atomic invalid generation with valid retry"<<std::endl;
}
static WaterSceneSampling sceneSampling(bool linear=false) {
    auto result=old::sampling(linear); result.depthUnused=true; return result;
}
struct WaterReadback {
    std::array<CloudReadback,3> color; CloudReadback depth;
    void record(ID3D12Device* device,ID3D12GraphicsCommandList* list,const NativeWaterSceneRecorder& water) {
        for(unsigned n=0;n<3;++n) require(SUCCEEDED(color[n].create(device,water.output(n),side,side))&&
            SUCCEEDED(color[n].record(list,water.output(n))),"underwater color/independent coverage MRT observers");
        require(SUCCEEDED(depth.create(device,water.outputDepth(),side,side))&&SUCCEEDED(depth.record(list,water.outputDepth())),"underwater raster D32 observer");
    }
    base::Output copy() const {
        base::Output result; for(unsigned n=0;n<3;++n) require(SUCCEEDED(color[n].copyRgba32f(result.color[n])),"decode underwater MRT");
        require(SUCCEEDED(depth.copyR32f(result.depth)),"decode underwater raster D32"); return result;
    }
};
struct NegativeCounts { unsigned weighted=0,wrongD=0,clipped=0,wrongMask=0,halfMask=0,zeroAlpha=0,positiveAlpha=0,hdr=0; };
static NegativeCounts checkSurface(const UnderFixture& fixture,const Pixels& input,const std::vector<unsigned char>& mask,
    bool linear,const base::Output& actual,const Pixels& gl) {
    NegativeCounts counts;
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x; const bool covered=x>=2&&x<14&&y>=2&&y<14;
        require(actual.color[1][n*4]==(covered?1.f:0.f),"coverage plane describes raster geometry independently of sampled alpha");
        base::close(actual.depth[n],covered?fixture.raster:1.f,"underwater raw raster depth including exact far endpoint",covered?base::arithmeticBound(fixture.raster,8):0);
        if(!covered) { for(unsigned c=0;c<4;++c) require(actual.color[0][n*4+c]==0&&gl[n][c]==0,"uncovered underwater source stays clear"); continue; }
        const auto expected=stockPixel(fixture,input,mask,x,y,linear);
        const auto weighted=stockPixel(fixture,input,mask,x,y,linear,true);
        const auto opaque=stockPixel(fixture,input,mask,x,y,linear,false,true);
        const auto clipped=stockPixel(fixture,input,mask,x,y,linear,false,false,true);
        const auto wrongMask=stockPixel(fixture,input,mask,x,y,linear,false,false,false,true);
        const D4 samplerBound=linear?samplerPrecisionBound(fixture,input,mask,x,y):D4{};
        const double nx=(x+.5)*2/side-1,ny=1-(y+.5)*2/side;
        const double m=sampleMask(mask,.5+.5*nx/(2*fixture.raster-1+.2),.5+.5*ny/(2*fixture.raster-1+.2),linear);
        counts.halfMask+=linear&&std::abs(m-.5)<=base::arithmeticBound(.5f,8);
        for(unsigned c=0;c<4;++c) {
            const float value=static_cast<float>(expected[c]);
            const double baseBound=2*haze::endpointUlp(value)+base::arithmeticBound(value,128);
            const double bound=baseBound+samplerBound[c];
            const double nativeValue=actual.color[0][n*4+c],glValue=gl[n][c];
            if(!std::isfinite(nativeValue)||!std::isfinite(glValue)||std::abs(nativeValue-expected[c])>bound||std::abs(glValue-expected[c])>bound||
                std::abs(nativeValue-glValue)>2*bound) {
                std::cerr<<"Underwater pixel x="<<x<<" y="<<y<<" c="<<c<<" linear="<<linear
                    <<" native="<<nativeValue<<" GL="<<glValue<<" scalar="<<expected[c]<<" half+arithmetic="<<baseBound
                    <<" localSampler="<<samplerBound[c]<<" bound="<<bound<<std::endl;
                require(false,"native/unchanged GL/scalar independently bounded per-pixel filter and half storage precision");
            }
            counts.weighted+=std::abs(expected[c]-weighted[c])>bound;
            counts.wrongD+=std::abs(expected[c]-opaque[c])>bound;
            counts.clipped+=std::abs(expected[c]-clipped[c])>bound;
            counts.wrongMask+=std::abs(expected[c]-wrongMask[c])>bound;
        }
        counts.zeroAlpha+=expected[3]==0; counts.positiveAlpha+=expected[3]>0; counts.hdr+=expected[3]>1;
    }
    return counts;
}
static void checkComposed(const base::Output& final,const base::Output& before,const base::Output& water,bool post,
    bool legacyAlphaCoverage=false) {
    unsigned accepted=0,rejected=0,zeroCopied=0,equal=0,postBlocked=0;
    for(unsigned n=0;n<side*side;++n) {
        V4 expected=pixel(before,n); float z=before.depth[n];
        const bool coverage=legacyAlphaCoverage?water.color[0][n*4+3]>0:water.color[1][n*4]>0;
        if(coverage&&water.depth[n]<=z) {
            expected=pixel(water,n); ++accepted; equal+=water.depth[n]==z;
            zeroCopied+=expected[3]==0; z=water.depth[n];
        } else if(coverage) ++rejected;
        if(post&&.85f<=z) expected=base::blend({{.05f,.1f,.7f,.5f}},expected); else if(post) ++postBlocked;
        for(unsigned c=0;c<4;++c) haze::closeScalar(final.color[0][n*4+c],expected[c],"same-pixel underwater LEQUAL/coverage/alpha/post-alpha composition",32);
        require(final.depth[n]==z,"underwater accepted coverage writes exact shared D32 while later alpha leaves it intact");
    }
    require(accepted&&rejected&&zeroCopied&&equal,"underwater composition has accepted/hidden/zero-alpha/equal-depth controls");
    if(post) require(postBlocked>0,"water depth actually suppresses later behind-water alpha");
}
static void directCases(StockUnderwater& stock,ID3D12Device* device,ID3D12CommandQueue* queue,ID3D12Device* foreign) {
    NegativeCounts total;
    for(unsigned kind=0;kind<7;++kind) {
        UnderFixture fixture(kind); const bool linear=kind==2;
        const auto colors=nativePixels(); const auto depths=nativeDepth(fixture.raster);
        auto mask=exclusion(device); const std::weak_ptr<WaterExclusionRenderer> maskLife=mask;
        NativeWaterSceneInputs inputs;
        require(SUCCEEDED(inputs.capture(device,703,1,{side,side},mask->texture(),sceneSampling(linear))),"native underwater inputs admit unused GL depth sampler explicitly");
        // Wrong metadata must not poison a new owner before valid retry.
        NativeWaterSceneRecorder admission; auto wrongInputs=inputs;
        require(SUCCEEDED(wrongInputs.capture(device,704,1,{side,side},mask->texture(),sceneSampling(linear))),"construct stale underwater input generation");
        require(admission.create(device,fixture.camera.config,fixture.source,fixture.camera.view,wrongInputs)==E_INVALIDARG&&!admission.ready(),"stale underwater inputs reject before owner mutation");
        auto water=continuation(device,fixture,inputs,mask); inputs={}; mask.reset();
        base::Target target,targetSmall,targetForeign; target.create(device); targetSmall.create(device,{},1,8); targetForeign.create(foreign);
        require(water->preflight(targetSmall.color.Get(),targetSmall.depth.Get())==E_INVALIDARG&&
            water->preflight(targetForeign.color.Get(),targetForeign.depth.Get())==E_INVALIDARG&&
            water->preflight(water->outputColor(),target.depth.Get())==E_INVALIDARG&&
            water->preflight(target.color.Get(),water->outputDepth())==E_INVALIDARG&&
            !water->recorded()&&!maskLife.lock()->recorded()&&SUCCEEDED(water->preflight(target.color.Get(),target.depth.Get())),
            "wrong extent/device/output aliases reject before mask or recording, valid retry survives");
        WaterSceneComposer composer;
        require(SUCCEEDED(composer.create(device)),"native depth-aware underwater composer creation");
        require(!composer.validInputs(water->outputColor(),target.color.Get(),side,side,water->outputDepth(),target.depth.Get(),
            water->outputColor()),"coverage/source-color alias rejects before command recording");
        CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue))&&SUCCEEDED(commands.begin()),"direct underwater caller list");
        clearScene(target,commands.list(),colors,depths); old::SceneReadback before,restored,final;
        before.record(device,commands.list(),target.color.Get(),target.depth.Get());
        { base::BaselineScope scope(false); require(SUCCEEDED(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual exact underwater branch same-list native continuation"); }
        require(water->recorded()&&maskLife.lock()->recorded()&&
            FAILED(water->record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"underwater source/mask recorded once only");
        restored.record(device,commands.list(),target.color.Get(),target.depth.Get()); WaterReadback waterRead;
        waterRead.record(device,commands.list(),*water);
        old::BytesReadback maskRead; base::transition(commands.list(),maskLife.lock()->texture(),D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
        maskRead.record(device,commands.list(),maskLife.lock()->texture());
        base::transition(commands.list(),maskLife.lock()->texture(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        require(SUCCEEDED(composer.record(commands.list(),water->outputColor(),target.color.Get(),side,side,true,
            water->outputDepth(),target.depth.Get(),water->outputCoverage())),"distinct coverage copies stock RGBA despite zero alpha and clearGlow request");
        base::Card after(4860,.85f,{{{.05f,.1f,.7f,.5f}}},false); AlphaBlendSceneRecorder post; base::createCard(device,after,post);
        require(SUCCEEDED(post.record(commands.list(),target.color.Get(),target.depth.Get(),side,side)),"actual post-water alpha depth test");
        final.record(device,commands.list(),target.color.Get(),target.depth.Get()); target={};
        require(SUCCEEDED(commands.submit())&&SUCCEEDED(commands.wait(30000)),"retire underwater retained source/mask/output consumers");
        const auto source=before.copy(),preserved=restored.copy(),surface=waterRead.copy();
        require(source.color[0]==preserved.color[0]&&source.depth==preserved.depth&&source.depth==depths,
            "underwater recording restores native RT/DWRITE pair without RGB/alpha/depth mutation");
        Pixels observed{}; for(unsigned n=0;n<side*side;++n) { observed[n]=pixel(source,n); require(observed[n]==colors[n],"known half-exact native input pixels survive producer"); }
        require(maskRead.copy()==maskOracle(),"actual retained binary exclusion bytes match independent stock draw tape");
        const auto gl=stock.draw(fixture,observed,maskOracle(),linear);
        const auto counts=checkSurface(fixture,observed,maskOracle(),linear,surface,gl); checkComposed(final.copy(),source,surface,true);
        total.weighted+=counts.weighted; total.wrongD+=counts.wrongD; total.clipped+=counts.clipped;
        total.wrongMask+=counts.wrongMask; total.halfMask+=counts.halfMask;
        total.zeroAlpha+=counts.zeroAlpha; total.positiveAlpha+=counts.positiveAlpha; total.hdr+=counts.hdr;
        if(kind==5) require(counts.clipped>0,"NoClip surface fog is discriminated from clipping object-above-plane fog");
        water.reset(); require(maskLife.expired(),"sole mask producer can die after consumer fence");
        std::cout<<"[PASS] Underwater kind="<<kind<<" linear="<<linear<<" far="<<(fixture.raster==1)
            <<" scalar+unchangedGL/fullRGBA/independentCoverage/depth/sourceRetention"<<std::endl;
    }
    require(total.weighted&&total.wrongD&&total.clipped&&total.wrongMask&&total.halfMask&&total.zeroAlpha&&total.positiveAlpha&&total.hdr,
        "equal wave weights, forward D, NoClip, zero/positive/HDR alpha controls are discriminating");
    std::cout<<"[PASS] Underwater negatives weighted="<<total.weighted<<" opaqueD="<<total.wrongD<<" clipped="<<total.clipped
        <<" wrongMask="<<total.wrongMask<<" halfMask="<<total.halfMask<<" zeroAlpha="<<total.zeroAlpha<<" positiveAlpha="<<total.positiveAlpha<<" HDRalpha="<<total.hdr<<std::endl;
}

struct ObservedAlpha final : AlphaSceneRecording {
    AlphaSceneRecording& source; ID3D12Device* device; bool stale=false,shortExtent=false;
    old::SceneReadback before,after;
    ObservedAlpha(AlphaSceneRecording& s,ID3D12Device* d):source(s),device(d) {}
    bool ready() const override { return source.ready(); }
    bool recorded() const override { return source.recorded(); }
    bool matchesDevice(ID3D12Device* d) const override { return source.matchesDevice(d); }
    Id frame() const override { return source.frame()+(stale?1:0); }
    Extent extent() const override { return shortExtent?Extent{8,side}:source.extent(); }
    std::size_t drawCount() const override { return source.drawCount(); }
    std::size_t fullbrightCount() const override { return source.fullbrightCount(); }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h) override {
        before.record(device,list,c,z); const HRESULT hr=source.record(list,c,z,w,h);
        if(SUCCEEDED(hr)) after.record(device,list,c,z); return hr;
    }
    HRESULT recordRange(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h,
        std::size_t first,std::size_t count) override {
        return first==0&&count==drawCount()?record(list,c,z,w,h):E_INVALIDARG;
    }
};
struct ObservedUnderwater final : WaterSceneRecording {
    NativeWaterSceneRecorder& source; ID3D12Device* device; bool stale=false;
    old::SceneReadback original,hazed,checkpoint,restored;
    ObservedUnderwater(NativeWaterSceneRecorder& s,ID3D12Device* d):source(s),device(d) {}
    bool ready() const override { return source.ready(); }
    bool recorded() const override { return source.recorded(); }
    bool matchesDevice(ID3D12Device* d) const override { return source.matchesDevice(d); }
    Id frame() const override { return source.frame()+(stale?1:0); }
    Extent extent() const override { return source.extent(); }
    HRESULT preflight(ID3D12Resource* c,ID3D12Resource* z) const override { return source.preflight(c,z); }
    HRESULT recordOpaqueHaze(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h) override {
        original.record(device,list,c,z); const HRESULT hr=source.recordOpaqueHaze(list,c,z,w,h);
        if(SUCCEEDED(hr)) hazed.record(device,list,c,z); return hr;
    }
    HRESULT record(ID3D12GraphicsCommandList* list,ID3D12Resource* c,ID3D12Resource* z,unsigned w,unsigned h) override {
        checkpoint.record(device,list,c,z); const HRESULT hr=source.record(list,c,z,w,h);
        if(SUCCEEDED(hr)) restored.record(device,list,c,z); return hr;
    }
    ID3D12Resource* outputColor() const override { return source.outputColor(); }
    ID3D12Resource* outputDepth() const override { return source.outputDepth(); }
    ID3D12Resource* outputCoverage() const override { return source.outputCoverage(); }
    bool preservesSceneAlpha() const override { return source.preservesSceneAlpha(); }
};

static void queueCase(StockUnderwater& stock,ID3D12Device* device,ID3D12CommandQueue* queue,bool noSurface) {
    base::Card black(4900,.97f,{{{0,0,0,1}}},true);
    const auto opaqueSource=black.source().geometry; GrassSnapshot packet;
    require(packet.capture({703,1,4902,1},&opaqueSource,1)==GrassCheck::Ready,"underwater queue actual opaque geometry");
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR; GrassRenderer opaque; std::string diagnostic;
    { base::BaselineScope scope(true); require(SUCCEEDED(opaque.create(device,queue,config,packet,&diagnostic,TexturedMeshMode::OpaqueSimple)),"underwater queue actual opaque MRT producer"); }
    { base::BaselineScope scope(false); require(SUCCEEDED(opaque.record(packet,black.view())),"underwater queue opaque .97 native depth"); }
    TerrainOutputSnapshot output;
    require(SUCCEEDED(opaque.snapshot(output))&&SUCCEEDED(opaque.submit())&&SUCCEEDED(opaque.wait(30000)),"retire actual opaque G-buffer producer");
    Frame frame; frame.number=703; frame.reset=Reset::FirstFrame; frame.preExposure=1;
    TerrainSceneFrameOwner owner; TerrainSceneInput input;
    require(owner.adopt(std::move(output),frame,{side,side},input,Opaque),"underwater queue owns opaque source generation");
    CloudCommandContext preparation; require(SUCCEEDED(preparation.create(device,queue))&&SUCCEEDED(preparation.begin()),"underwater queue preparation list");
    TerrainDeferredSceneFrame deferred; TerrainLightingDiagnosticFrame lit;
    { base::BaselineScope samplers(true); base::BaselineScope clears(false);
      require(SUCCEEDED(deferred.record(device,preparation.list(),input))&&
        SUCCEEDED(lit.record(device,preparation.list(),deferred,TerrainLightingParameters{},&diagnostic)),"actual underwater opaque native relighting"); }
    TerrainLitSceneInput litInput; LitSceneLayerSet geometry;
    require(litInput.bind(lit,deferred)&&geometry.add(litInput),"underwater typed native opaque layer");
    std::array<base::Target,4> skyTargets; std::array<ID3D12Resource*,4> skyPlanes{};
    for(unsigned n=0;n<4;++n) { skyTargets[n].create(device); skyTargets[n].clear(preparation.list()); skyTargets[n].readState(preparation.list()); skyPlanes[n]=skyTargets[n].color.Get(); }
    CloudOutputSnapshot sky;
    require(SUCCEEDED(sky.create(device,skyPlanes.data(),4))&&SUCCEEDED(sky.record(preparation.list(),skyPlanes.data(),4)),"underwater queue actual sky tape");
    SpecialSceneInput special(frame,{side,side}); require(special.add(SpecialSourceKind::SkyHaze,sky,703,{side,side}),"underwater typed sky metadata");
    require(SUCCEEDED(preparation.submit())&&SUCCEEDED(preparation.wait(30000)),"retire native lighting and sky inputs");

    UnderFixture fixture(1); auto params=haze::parameters(false);
    params.waterPlane=fixture.source.parameters().underwaterFog.waterPlane;
    params.fogColor=fixture.source.parameters().underwaterFog.fogColor;
    params.density=fixture.source.parameters().underwaterFog.density; params.ks=fixture.source.parameters().underwaterFog.ks;
    auto mask=exclusion(device); auto hazeProducer=haze::hazeRenderer(device,params);
    const std::weak_ptr<WaterExclusionRenderer> maskLife=mask;
    const std::weak_ptr<WaterHazeRenderer> hazeLife=hazeProducer;
    NativeWaterSceneInputs inputs; require(SUCCEEDED(inputs.capture(device,703,1,{side,side},mask->texture(),sceneSampling())),"underwater queue pending native mask inputs");
    std::unique_ptr<NativeWaterSceneRecorder> water;
    std::unique_ptr<NativeWaterOpaqueHazeRecording> standalone;
    if(noSurface) {
        standalone=std::make_unique<NativeWaterOpaqueHazeRecording>();
        require(SUCCEEDED(standalone->create(device,mask,hazeProducer)),"no-surface underwater owns independent opaque haze");
    } else water=continuation(device,fixture,inputs,mask,hazeProducer);
    inputs={}; mask.reset(); hazeProducer.reset();
    std::unique_ptr<ObservedUnderwater> observedWater;
    std::unique_ptr<ObservedAlpha> observedHaze;
    if(water) observedWater=std::make_unique<ObservedUnderwater>(*water,device);
    else observedHaze=std::make_unique<ObservedAlpha>(*standalone,device);

    base::Card emissive(4910,.97f,{{{1,1,1,1}}},false);
    for(auto& v:emissive.vertices) v.color[3]=160;
    GlowDrawSource glowSource; glowSource.geometry=emissive.source().geometry;
    glowSource.state.colorWriteMask=8; glowSource.state.raster.cullMode=AlphaBlendCullMode::None;
    GlowSnapshot glowPacket;
    require(glowPacket.capture({703,1,4912,1},&glowSource,1)==GrassCheck::Ready,"underwater actual opaque emissive alpha stream");
    GlowSceneRecorder glow; { base::BaselineScope scope(true); require(SUCCEEDED(glow.create(device,glowPacket,emissive.view(),&diagnostic)),"underwater opaque glow producer"); }

    base::Card before(4920,.5f,old::prePixels(),true),after(4930,.85f,{{{.05f,.1f,.7f,.5f}}},false);
    before.pose.modelView[10]=-16; before.pose.modelView[11]=-1;
    before.state.waterPlane=params.waterPlane; before.state.waterSign=-1;
    const auto alphaSource=before.source(); AlphaBlendSnapshot alphaPacket;
    require(alphaPacket.capture({703,1,4922,1},&alphaSource,1)==GrassCheck::Ready,"actual forward underwater pre-alpha source");
    AlphaBlendAtmosphereParameters forward; forward.waterFogColor=params.fogColor; forward.waterFogDensity=params.density; forward.waterFogKS=params.ks;
    AlphaBlendSceneRecorder pre,post;
    { base::BaselineScope scope(true); require(SUCCEEDED(pre.create(device,alphaPacket,before.view(),TerrainLightingParameters{},&diagnostic,&forward)),"stock forward D underwater pre-alpha"); }
    base::createCard(device,after,post); ObservedAlpha observedPre(pre,device);
    BloomParameters bloomParameters; bloomParameters.enabled=false; BloomSceneRecorder postprocess;
    require(SUCCEEDED(postprocess.create(device,703,{side,side},bloomParameters)),"disabled bloom retains real opaque glow admission");
    Submission timeline; CopySceneResolver resolver; ResolvedSceneQueue resolved; Config whole={{side,side},{side,side}};
    require(SUCCEEDED(timeline.create(device,queue))&&SUCCEEDED(resolved.create(device,timeline,resolver,whole,1)),"actual underwater full typed native queue");
    ResolvedSceneSubmission ticket;
    const auto begin=[&]() { return resolved.begin(special,geometry,ticket,false,nullptr,nullptr,&observedPre,&post,&postprocess,&glow,
        nullptr,observedWater.get(),nullptr,observedHaze.get()); };
    if(observedWater) observedWater->stale=true; else observedHaze->stale=true;
    require(begin()==E_INVALIDARG&&!ticket.owner&&!ticket.reservation&&!pre.recorded()&&!post.recorded()&&!glow.recorded()&&
        !maskLife.lock()->recorded()&&!hazeLife.lock()->recorded()&&!resolved.poisoned(),"stale underwater branch fails before allocator reservation or producers");
    if(observedWater) observedWater->stale=false; else { observedHaze->stale=false; observedHaze->shortExtent=true;
        require(begin()==E_INVALIDARG&&!ticket.reservation&&!maskLife.lock()->recorded(),"no-surface wrong extent fails before recording"); observedHaze->shortExtent=false; }
    { base::BaselineScope scope(false); require(SUCCEEDED(begin()),"valid retry records actual opaque glow -> underwater haze -> pre-alpha -> optional surface -> post-alpha"); }
    require(ticket.reservation==1&&pre.recorded()&&post.recorded()&&glow.recorded()&&maskLife.lock()->recorded()&&hazeLife.lock()->recorded(),
        "surface/no-surface mask, haze and forward alpha each run once in first reservation");
    ResolvedSceneRecording recording; require(SUCCEEDED(resolved.recording(ticket,recording)),"borrow underwater queue final consumer");
    require(bool(ticket.coverage&Water)==!noSurface,"No Water in View coverage excludes only absent optical surface, not opaque haze");
    WaterReadback waterRead; if(water) waterRead.record(device,recording.commands,*water);
    CloudReadback rgb,z;
    require(SUCCEEDED(rgb.create(device,recording.finalColor,side,side))&&SUCCEEDED(rgb.record(recording.commands,recording.finalColor)),"underwater terminal RGB observer");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE);
    require(SUCCEEDED(z.create(device,recording.depth,side,side))&&SUCCEEDED(z.record(recording.commands,recording.depth)),"underwater terminal D32 observer");
    base::transition(recording.commands,recording.depth,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    require(SUCCEEDED(resolved.submit(ticket))&&SUCCEEDED(resolved.wait(ticket,30000)),"retire surface/no-surface underwater queue consumers");
    const auto original=observedWater?observedWater->original.copy():observedHaze->before.copy();
    const auto hazed=observedWater?observedWater->hazed.copy():observedHaze->after.copy();
    const auto checkpoint=observedPre.after.copy();
    for(unsigned n=0;n<side*side;++n) {
        require(original.depth[n]==.97f,"opaque underwater glow preserves original depth");
        for(unsigned c=0;c<3;++c) require(original.color[0][n*4+c]==0,"opaque underwater glow preserves source RGB");
        haze::closeScalar(original.color[0][n*4+3],160./255,"real TYPE_EMISSIVE before underwater haze",8);
    }
    const auto hazeCounts=haze::checkHaze(params,original,hazed,maskOracle());
    require(hazeCounts.alpha&&hazeCounts.wrongD&&hazeCounts.twice,"underwater fullscreen CCW/BACK haze attenuates glow once by D^1.7");
    const auto preStart=observedPre.before.copy(); require(preStart.color[0]==hazed.color[0]&&preStart.depth==hazed.depth,"pre-alpha begins exactly at once-hazed native source");
    unsigned wrongOrder=0,wrongForward=0,nearer=0;
    const auto prePixels=old::prePixels();
    for(unsigned y=0;y<side;++y) for(unsigned x=0;x<side;++x) {
        const unsigned n=y*side+x,gl=(side-1-y)*side+x; const auto texel=prePixels[gl];
        if(texel[3]>.01f) {
            ++nearer; const auto fog=haze::stockFog(params,haze::eyeAt(params,x,y,.5f));
            for(unsigned c=0;c<4;++c) {
                double expected=hazed.color[0][n*4+c]*(1-texel[3]);
                if(c<3) expected+=(haze::linear(texel[c])*fog.transmitted+fog.scattered[c])*texel[3];
                haze::closeScalar(checkpoint.color[0][n*4+c],expected,"forward pre-alpha uses stock D after opaque D^1.7 once",96);
                if(c<3) {
                    const double bound=2*haze::endpointUlp(float(expected))+base::arithmeticBound(float(expected),96);
                    const double bad=hazed.color[0][n*4+c]*(1-texel[3])+(haze::linear(texel[c])*fog.opaqueAlpha+fog.scattered[c])*texel[3];
                    wrongForward+=std::abs(expected-bad)>bound;
                    wrongOrder+=std::abs(expected-(fog.scattered[c]+fog.opaqueAlpha*expected))>bound;
                }
            }
            require(checkpoint.depth[n]==.5f,"actual nearer pre-alpha card writes D32 once");
        } else {
            require(pixel(checkpoint,n)==pixel(hazed,n)&&checkpoint.depth[n]==.97f,"forward alpha holes preserve opaque haze and depth");
        }
    }
    require(nearer&&wrongOrder&&wrongForward,"underwater queue rejects wrong forward exponent and haze-after-alpha/duplicate order");
    base::Output surface;
    if(water) {
        const auto entered=observedWater->checkpoint.copy(),restored=observedWater->restored.copy();
        require(entered.color[0]==checkpoint.color[0]&&entered.depth==checkpoint.depth&&entered.color[0]==restored.color[0]&&entered.depth==restored.depth,
            "underwater optics consumes and restores the exact once-hazed, once-prealpha native checkpoint");
        surface=waterRead.copy(); Pixels inputPixels{}; for(unsigned n=0;n<side*side;++n) inputPixels[n]=pixel(checkpoint,n);
        checkSurface(fixture,inputPixels,maskOracle(),false,surface,stock.draw(fixture,inputPixels,maskOracle(),false));
    }
    base::Output final; require(SUCCEEDED(rgb.copyRgba32f(final.color[0]))&&SUCCEEDED(z.copyR32f(final.depth)),"decode actual underwater queue final scene");
    unsigned accepted=0,rejected=0,postBlocked=0;
    for(unsigned n=0;n<side*side;++n) {
        V4 expected=pixel(checkpoint,n); float depth=checkpoint.depth[n];
        if(water&&surface.color[1][n*4]>0) {
            if(surface.depth[n]<=depth) { expected=pixel(surface,n); depth=surface.depth[n]; ++accepted; } else ++rejected;
        }
        if(.85f<=depth) expected=base::blend({{.05f,.1f,.7f,.5f}},expected); else ++postBlocked;
        for(unsigned c=0;c<4;++c) haze::closeScalar(final.color[0][n*4+c],expected[c],"actual underwater full queue final RGBA and LEQUAL order",32);
        require(final.depth[n]==depth,"actual underwater queue composition preserves exact accepted/rejected D32");
    }
    require(postBlocked>0&&(!water||(accepted&&rejected)),"actual queue has nearer card occlusion and water/post-alpha depth controls");
    require(SUCCEEDED(resolved.release(ticket))&&!resolved.poisoned()&&resolved.inFlight()==0,"underwater queue fenced release");
    observedWater.reset(); observedHaze.reset(); water.reset(); standalone.reset();
    require(maskLife.expired()&&hazeLife.expired(),"sole surface/no-surface mask and haze owners survive through terminal fence then release");
    std::cout<<"[PASS] Underwater actual queue noSurface="<<noSurface<<" opaqueHazeOnce/preAlphaDOnce/coverage+RGBA/retainedOwners/validRetry negatives="<<wrongOrder<<","<<wrongForward<<std::endl;
}

int main() {
    SYSTEMTIME stamp{}; GetSystemTime(&stamp);
    std::printf("[RUN] Underwater GPU start UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    cpuCases(); linked_control::Context context; UnderApi api; StockUnderwater stock(api);
    std::cout<<"Actual GL: "<<reinterpret_cast<const char*>(glGetString(GL_VERSION))<<std::endl;
    Com<ID3D12Debug> debug; require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer"); debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT n=0;factory->EnumAdapterByGpuPreference(n,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++n) {
        DXGI_ADAPTER_DESC1 desc{}; require(SUCCEEDED(adapter->GetDesc1(&desc)),"adapter metadata");
        if(!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)&&SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<desc.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"actual hardware adapter"); Com<ID3D12InfoQueue> messages;
    require(SUCCEEDED(device.As(&messages)),"D3D12 info queue"); messages->SetMessageCountLimit(65536); base::debugMessages=messages.Get();
    D3D12_COMMAND_QUEUE_DESC desc{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue))),"native underwater direct queue");
    Com<IDXGIAdapter> warp; Com<ID3D12Device> foreign;
    require(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))&&SUCCEEDED(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&foreign))),"actual foreign WARP device");
    Com<IUnknown> a,b; require(SUCCEEDED(device.As(&a))&&SUCCEEDED(foreign.As(&b))&&a.Get()!=b.Get(),"actual canonical devices differ");
    directCases(stock,device.Get(),queue.Get(),foreign.Get());
    queueCase(stock,device.Get(),queue.Get(),false); queueCase(stock,device.Get(),queue.Get(),true);
    old::checkDebug(messages.Get());
    GetSystemTime(&stamp);
    std::printf("[RUN] Underwater GPU end UTC %04u-%02u-%02u %02u:%02u:%02u.%03u\n",unsigned(stamp.wYear),unsigned(stamp.wMonth),unsigned(stamp.wDay),unsigned(stamp.wHour),unsigned(stamp.wMinute),unsigned(stamp.wSecond),unsigned(stamp.wMilliseconds));
    return 0;
}
