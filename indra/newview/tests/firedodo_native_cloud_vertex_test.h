// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_compute_fixture.h"
#include "../firedodo_native_cloud_vertex.h"
#include "../firedodo_native_sky_uniforms.h"
#include "../firedodo_native_sky_source.h"
namespace firedodo_native_test
{
struct CloudVertexInputCPU
{
    std::array<float,4> position,uv,camera,light,sunlight,ambient,blueHorizon,blueDensity,haze,glow,cloud,scale;
};
using CloudVertexOutputCPU=std::array<float,16>;
inline std::vector<CloudVertexOutputCPU> evaluateCloudVertices(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<CloudVertexInputCPU>& inputs)
{
    const std::string shader=std::string(cloudVertexHlsl)+R"(
StructuredBuffer<CloudVertexInput> input:register(t0);
RWStructuredBuffer<CloudVertexOutput> output:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) { output[id.x]=cloudVertex(input[id.x]); }
)";
    return computeFixture<CloudVertexInputCPU,CloudVertexOutputCPU>(device,queue,shader,inputs);
}
inline std::array<double,16> cloudVertexReference(const CloudVertexInputCPU& i)
{
    std::array<double,16> o={};
    o[0]=(-double(i.uv[0])-.5)/i.scale[0]+.5; o[1]=(double(i.uv[1])-.5)/i.scale[0]+.5;
    o[2]=o[0]+i.light[0]*.0125; o[3]=o[1]+i.light[2]*.0125;
    for(unsigned c=0;c<4;++c) o[4+c]=o[c]*16;
    double p[3]={double(i.position[0])-i.camera[0],double(i.position[1])-i.camera[1]+50,double(i.position[2])-i.camera[2]};
    o[15]=std::clamp((p[1]+512)/i.haze[3],0.0,1.0);
    const double y=p[1];
    if(y!=0) { const double factor=y>0 ? i.haze[3]/y : -32000/y; for(auto& v:p) v*=factor; }
    if(y<0) o[15]=0;
    const double len=std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    double dot=0; for(unsigned c=0;c<3;++c) dot+=p[c]/len*i.light[c];
    const double glow=i.glow[3]<1 ? 0 : std::pow(std::max(1-dot,.001)*i.glow[0],i.glow[2])*i.glow[3]+.25;
    const double axis=1/std::max(1e-6,std::max(0.0,p[1]/len)+i.light[1]);
    for(unsigned c=0;c<3;++c) {
        const double combined=std::abs(i.blueDensity[c])+std::abs(i.haze[1]);
        const double atten=(i.blueDensity[c]+i.haze[1]*.25)*i.haze[2]*i.haze[3];
        const double sunlight=i.sunlight[c]*std::exp(-atten*axis)*(1-i.cloud[3]);
        const double ambient=i.ambient[c]+(1-i.ambient[c])*i.cloud[3]*.5;
        const double below=i.blueHorizon[c]*i.blueDensity[c]/combined*(sunlight+ambient)
            +i.haze[0]*i.haze[1]/combined*(sunlight*glow+ambient);
        const double transmission=std::exp(-.5*combined*len*i.haze[2]);
        o[8+c]=i.sunlight[c]*std::exp(-atten/std::max(1e-6,double(i.light[1])*2))*glow*i.cloud[c]*transmission;
        o[12+c]=ambient*i.cloud[c]*transmission+below*(1-transmission);
    }
    o[11]=2*(i.cloud[3]-.25); return o;
}
inline void runCloudVertex(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    std::vector<CloudVertexInputCPU> inputs;
    for(unsigned k=0;k<48;++k) {
        CloudVertexInputCPU i={};
        i.position={100.f,k%3==0 ? -100.f : k%3==1 ? -50.f : 300.f,250.f,0};
        i.uv={.125f*static_cast<float>(k%5),.25f*static_cast<float>(k%4),0,0};
        i.light={.3f,k%2 ? -.2f : .8f,.4f,0};
        i.sunlight={1.2f,.9f,.6f,0}; i.ambient={.2f,.25f,.3f,0};
        i.blueHorizon={.3f,.4f,.6f,0}; i.blueDensity={.1f,.2f,.4f,0};
        i.haze={.2f,.1f,.0001f,1600.f}; i.glow={2.f,0,-.5f,k%4 ? 1.f : .5f};
        i.cloud={.9f,.8f,.7f,static_cast<float>(k%4)/3.f}; i.scale={k%2 ? .5f : 2.f,0,0,0};
        inputs.push_back(i);
    }
    const auto result=evaluateCloudVertices(device,queue,inputs);
    unsigned wrongFlip=0,wrongMoon=0,wrongHorizon=0;
    for(unsigned n=0;n<inputs.size();++n) {
        const auto expected=cloudVertexReference(inputs[n]);
        for(unsigned c=0;c<16;++c) require(std::isfinite(result[n][c]) && std::abs(result[n][c]-expected[c])<.0001*(1+std::abs(expected[c])),"cloud vertex GPU/CPU agreement");
        auto altered=inputs[n]; altered.uv[0]*=-1;
        if(std::abs(cloudVertexReference(altered)[0]-result[n][0])>.01) ++wrongFlip;
        altered=inputs[n]; altered.glow[3]=1;
        if(std::abs(cloudVertexReference(altered)[8]-result[n][8])>.001) ++wrongMoon;
        if(inputs[n].position[1]<-50 && result[n][15]==0) ++wrongHorizon;
    }
    require(wrongFlip && wrongMoon && wrongHorizon,"cloud vertex fixtures distinguish UV flip, moon glow and below-horizon suppression");
    std::cout<<"[PASS] Native cloud vertex atmosphere: 48 cases / 768 values, UV flip/scale, positive/zero/negative altitude, day/moon glow and shadow"<<std::endl;
}
inline void testCapturedCloudVertices(ID3D12Device* device,ID3D12CommandQueue* queue,
    const SkyUniformSnapshot& uniforms,const std::vector<SkyGeometrySource>& sources)
{
    const auto field=[&](const char* name) {
        std::array<float,4> result={}; bool found=false;
        for(unsigned n=0;n<uniforms.fields.size();++n) if(std::strcmp(skyUniformDefinitions[n].name,name)==0) {
            require(uniforms.fields[n].status==SkyUniformStatus::Captured,"cloud vertex captured uniform required");
            for(unsigned c=0;c<4;++c) result[c]=uniforms.fields[n].values[c]; found=true;
        }
        require(found,"cloud vertex known uniform"); return result;
    };
    CloudVertexInputCPU base={}; base.camera=field("camPosLocal"); base.light=field("lightnorm");
    base.sunlight=field("sunlight_color"); base.ambient=field("ambient_color");
    base.blueHorizon=field("blue_horizon"); base.blueDensity=field("blue_density");
    base.haze={field("haze_horizon")[0],field("haze_density")[0],field("density_multiplier")[0],field("max_y")[0]};
    base.glow=field("glow"); base.glow[3]=field("sun_moon_glow_factor")[0];
    base.cloud=field("cloud_color"); base.cloud[3]=field("cloud_shadow")[0]; base.scale=field("cloud_scale");
    require(base.scale[0]>0 && base.haze[3]>0,"captured cloud vertex nondegenerate scale and height");
    std::vector<CloudVertexInputCPU> inputs;
    for(const auto& source:sources) for(const auto& vertex:source.vertices) {
        if(inputs.size()==4096) break;
        auto i=base; for(unsigned c=0;c<3;++c) i.position[c]=vertex.position[c];
        i.uv[0]=vertex.uv[0]; i.uv[1]=vertex.uv[1]; inputs.push_back(i);
    }
    const auto result=evaluateCloudVertices(device,queue,inputs);
    for(unsigned n=0;n<inputs.size();++n) {
        const auto expected=cloudVertexReference(inputs[n]);
        for(unsigned c=0;c<16;++c) require(std::isfinite(result[n][c]) && std::isfinite(expected[c])
            && std::abs(result[n][c]-expected[c])<.0001*(1+std::abs(expected[c])),"captured cloud vertex GPU/CPU agreement");
    }
    std::cout<<"[PASS] Captured cloud vertex atmosphere: "<<inputs.size()<<" vertices, actual uniforms and geometry"<<std::endl;
}
}
