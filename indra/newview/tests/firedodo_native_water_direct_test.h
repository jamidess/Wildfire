// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_compute_fixture.h"
#include "../firedodo_native_water_direct.h"
#include <array>
#include <cmath>

namespace firedodo_native_test
{
inline void runProductionWaterDirect(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using Vec=std::array<float,4>;
    struct Input { Vec position,wave,varyingLight,sunlight,ambient,density,scales,
        outputScales,specular,normal,view,light,up; };
    struct Output { Vec sunlit,ambient,atten,normal,punctual; };
    const auto normalized=[](Vec v) {
        float length=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        for(unsigned k=0;k<3;++k) v[k]/=length; return v; };
    std::vector<Input> inputs;
    for(unsigned index=0;index<64;++index) {
        Input i{};
        i.position={{4.f,index%3==0?-200.f:(index%3==1?200.f:20.f),-10.f-index*3.f,0}};
        i.wave={{.2f,-.4f,.7f,0}}; i.varyingLight=normalized({{.1f,.7f,.2f,0}});
        i.sunlight={{.8f,.4f,.04045f,float(index%2)}};
        i.ambient={{.2f,.3f,.5f,float(index%4)*.25f}};
        i.density={{.02f,.04f,.06f,.03f}};
        i.scales={{.003f,index%8==0?0.f:(index%8==1?2.f:.5f),80.f,
            index%16==0?0.f:(index%16==1?-.2f:.7f)}};
        i.outputScales={{1.5f,.9f,index%4==0?0.f:(index%4==1?.02f:(index%4==2?.3f:1.2f)),0}};
        i.specular={{.3f,.6f,1.7f,0}};
        i.normal=normalized({{.2f,.1f,.9f,0}});
        i.view=normalized({{.1f,.2f,-1.f,0}});
        i.light=normalized({{index%5==0?-.8f:.3f,.1f,index%5==0?-1.f:1.f,0}});
        i.up={{0,0,1,0}};
        inputs.push_back(i);
    }
    // Explicit near/shallow, polished front-facing and dark-reflectance controls.
    Input aligned=inputs[2]; aligned.position={{0,0,-2,0}};
    aligned.view={{0,0,1,0}}; aligned.light={{0,0,-1,0}};
    aligned.normal={{0,0,-1,0}}; aligned.up={{0,0,-1,0}};
    aligned.specular={{.001f,.01f,.02f,0}}; aligned.outputScales[2]=0;
    inputs.push_back(aligned);
    const std::string shader=std::string(firedodo_native::nativeWaterDirectShader())+R"(
struct Input { float4 position,wave,varyingLight,sunlight,ambient,density,scales,
    outputScales,specular,normal,view,light,up; };
struct Output { float4 sunlit,ambient,atten,normal,punctual; };
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    Input i=inputs[id.x]; Output o; float3 sunlit,ambient,atten;
    productionWaterAtmosphere(i.position.xyz,i.wave.xyz,i.varyingLight.xyz,
        i.sunlight.rgb,i.ambient.rgb,i.density.xyz,i.density.w,i.scales.x,i.scales.y,
        i.scales.z,i.scales.w,i.ambient.w,i.sunlight.w,i.outputScales.x,i.outputScales.y,
        sunlit,ambient,atten);
    float3 normal=productionWaterDirectNormal(i.normal.xyz,i.up.xyz,i.view.xyz,length(i.position.xyz));
    float3 punctual=productionWaterPunctual(productionWaterLinear(i.specular.rgb),
        i.outputScales.z,normal,-i.view.xyz,i.light.xyz)*sunlit*atten;
    o.sunlit=float4(sunlit,0); o.ambient=float4(ambient,0); o.atten=float4(atten,0);
    o.normal=float4(normal,0); o.punctual=float4(punctual,0); outputs[id.x]=o; }
)";
    const auto outputs=computeFixture<Input,Output>(device,queue,shader,inputs);
    const auto linear=[](double c) { return c<=.04045 ? c/12.92 : std::pow((c+.055)/1.055,2.4); };
    const auto dot=[](const auto& a,const auto& b) {
        double value=0; for(unsigned k=0;k<3;++k) value+=double(a[k])*b[k]; return value; };
    const auto length=[&](const auto& v) { return std::sqrt(dot(v,v)); };
    for(std::size_t index=0;index<inputs.size();++index) {
        const auto& i=inputs[index]; const auto& o=outputs[index];
        std::array<double,3> position{},directNormal{},view{},halfVector{};
        double distance=length(i.position);
        const double altitudeScale=std::abs(i.position[1])>i.scales[2] ?
            double(i.scales[2])/i.position[1] : 1;
        const double ambientDot=std::min(std::abs(dot(i.wave,i.varyingLight)),1.0)*.5;
        const double vdu=std::clamp(-dot(i.view,i.up)*2,0.0,1.0);
        for(unsigned k=0;k<3;++k) {
            position[k]=i.position[k]*altitudeScale;
            directNormal[k]=i.normal[k]+i.up[k]*std::max(distance,32.0)/32*(1-vdu);
            view[k]=-i.view[k]; halfVector[k]=i.light[k]+view[k]; }
        double nLength=length(directNormal),hLength=length(halfVector);
        for(unsigned k=0;k<3;++k) { directNormal[k]/=nLength; halfVector[k]/=hLength; }
        const double nl=std::clamp(dot(directNormal,i.light),.001,1.0);
        const double nv=std::clamp(std::abs(dot(directNormal,view)),.001,1.0);
        const double nh=std::clamp(dot(directNormal,halfVector),0.0,1.0);
        const double vh=std::clamp(dot(view,halfVector),0.0,1.0);
        const double rough=std::max(double(i.outputScales[2]),8.0/255.0);
        const double alphaSquared=std::pow(rough,4);
        const double gl=2*nl/(nl+std::sqrt(alphaSquared+(1-alphaSquared)*nl*nl));
        const double gv=2*nv/(nv+std::sqrt(alphaSquared+(1-alphaSquared)*nv*nv));
        // Preserve production float32 cancellation at nh=1 on mirror-polished
        // water. An all-double oracle models a different distribution there.
        const float roughFloat=std::max(i.outputScales[2],8.f/255.f);
        const float alphaFloat=roughFloat*roughFloat;
        const float alphaSquaredFloat=alphaFloat*alphaFloat;
        const float nhFloat=static_cast<float>(nh);
        const float distributionF=(nhFloat*alphaSquaredFloat-nhFloat)*nhFloat+1.f;
        const double distribution=alphaSquaredFloat/
            (3.141592653589793*double(distributionF)*distributionF);
        std::array<double,3> sunlit{},ambient{},atten{},specular{};
        for(unsigned k=0;k<3;++k) {
            const double lightAtten=(i.density[k]+i.density[3]*.25)*i.scales[0]*i.scales[2];
            sunlit[k]=i.sunlight[k]*std::exp(-lightAtten/std::max(1e-6,double(i.scales[3])));
            atten[k]=std::exp(-std::max(1e-6,double(i.density[k]+i.density[3]))*
                length(position)*i.scales[0]*i.scales[1]);
            const double tmp=i.ambient[k]+(1-i.ambient[k])*i.ambient[3]*.5;
            ambient[k]=std::pow(tmp,.9)*.57*(1-ambientDot*ambientDot);
            if(i.sunlight[3]<1) { sunlit[k]=linear(sunlit[k]); ambient[k]=linear(ambient[k]); }
            specular[k]=linear(i.specular[k]); }
        if(i.sunlight[3]<1) {
            double luminance=ambient[0]*.2126+ambient[1]*.7152+ambient[2]*.0722;
            ambient.fill(luminance); }
        const double reflectance90=std::clamp(*std::max_element(specular.begin(),specular.end())*25,0.0,1.0);
        for(unsigned k=0;k<3;++k) {
            sunlit[k]*=i.outputScales[0]; ambient[k]*=i.outputScales[1];
            const double fresnel=specular[k]+(reflectance90-specular[k])*std::pow(1-vh,5);
            const double brdf=fresnel*gl*gv*distribution/(4*nl*nv);
            const double punctual=std::clamp(nl*brdf,0.0,10.0)*sunlit[k]*atten[k];
            const auto close=[&](float actual,double expected,const char* term) {
                const bool passed=std::isfinite(actual) && std::abs(actual-expected)<
                    .0002*std::max(1.0,std::abs(expected));
                if(!passed) std::cerr<<"water direct case="<<index<<" channel="<<k
                    <<" term="<<term<<" actual="<<actual<<" expected="<<expected<<std::endl;
                require(passed,"production direct-light CPU/GPU oracle"); };
            close(o.sunlit[k],sunlit[k],"sunlit"); close(o.ambient[k],ambient[k],"ambient");
            close(o.atten[k],atten[k],"atten"); close(o.normal[k],directNormal[k],"normal");
            close(o.punctual[k],punctual,"punctual");
        }
    }
    require(outputs[0].atten[0]==1.f && outputs[2].atten[0]<1.f &&
        outputs[2].sunlit[0]!=outputs[3].sunlit[0] &&
        outputs[2].ambient[0]==outputs[2].ambient[1] &&
        outputs[3].ambient[0]!=outputs[3].ambient[1],
        "production atmosphere distance and classic/linear negative controls");
    std::cout<<"[PASS] Production water direct CPU/GPU oracle: 65 cases, metallic GGX/Smith/Schlick, roughness floor/no upper clamp, HDR specular, distance normal flattening, signed altitude, atmosphere, cloud ambient and classic/linear conversion"<<std::endl;
}
}
