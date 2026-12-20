// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_normal_frame_control.h"
#include "../firedodo_water_refraction_observer_source.h"
#include <cstdlib>
#include <iostream>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool value,const char* message) {
    if(!value){std::cerr<<"FAIL: "<<message<<'\n';std::exit(1);}
}
static Microsoft::WRL::ComPtr<ID3DBlob> compile(const std::string& source,const D3D_SHADER_MACRO* macros,bool vertex) {
    Microsoft::WRL::ComPtr<ID3DBlob> result,error;
    const auto hr=D3DCompile(source.data(),source.size(),"water-observer-source",macros,nullptr,
        vertex?"vs":"ps",vertex?"vs_5_0":"ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,&result,&error);
    if(FAILED(hr) && error)std::cerr<<static_cast<const char*>(error->GetBufferPointer());
    require(SUCCEEDED(hr),"source compiles");return result;
}
static void same(const std::string& a,const std::string& b,const D3D_SHADER_MACRO* macros,bool vertex) {
    const auto before=compile(a,macros,vertex),after=compile(b,macros,vertex);
    require(before->GetBufferSize()==after->GetBufferSize() &&
        std::memcmp(before->GetBufferPointer(),after->GetBufferPointer(),before->GetBufferSize())==0,
        "non-refraction color/VS bytecode untouched");
}
int main() {
    using namespace firedodo_native;
    const std::string original=nativeWaterShader();std::string detached="dirty";
    require(waterDetachedRefractionObserverSource(original.c_str(),detached),"bounded private observer rewrite");
    require(original==nativeWaterShader(),"shared production source unmodified");
    require(detached.find("observedClampedWarp")==std::string::npos &&
        detached.find("refractionReference.zw=clamp(screenUv+waveRaw.xy*3*refScale/max(sqrt(distanceToEye),1)*2,0,.999);")!=std::string::npos &&
        detached.find("distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade);")!=std::string::npos,
        "separate unchanged clamp expression, original five-argument color helper");
    const D3D_SHADER_MACRO terms[]={{"WATER_TERMS","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO frame[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{nullptr,nullptr}};
    const D3D_SHADER_MACRO observer[]={{"WATER_TERMS","1"},{"WATER_NORMAL_FRAME","1"},{"WATER_REFRACTION","1"},{nullptr,nullptr}};
    unsigned identities=0;
    for(bool vertex:{false,true})for(bool term:{false,true}) {same(original,detached,term?terms:nullptr,vertex);++identities;}
    for(unsigned mode=0;mode<3;++mode) {
        std::string prior,changed;
        require(waterNormalFrameSource(original.c_str(),28,29,0,0,mode!=0,mode==2,prior) &&
            waterDetachedRefractionObserverSource(prior.c_str(),changed),"inactive/active/wrong-owner private frame source");
        for(bool vertex:{false,true}) {same(prior,changed,frame,vertex);++identities;}
        const auto code=compile(changed,observer,false);
        require(code->GetBufferSize()>0,"detached observer is compiled, not silently disabled");
    }
    const std::array<std::string,3> markers={{
        "#ifdef WATER_REFRACTION\n    ,out float2 observedClampedWarp\n#endif\n",
        "#ifdef WATER_REFRACTION\n    observedClampedWarp=distorted;\n#endif\n",
        "distorted=productionWaterDistort(screenUv,waveRaw,refScale,distanceToEye,fade,refractionReference.zw);"
    }};
    unsigned negatives=0;std::string result;
    require(!waterDetachedRefractionObserverSource(nullptr,result) && result.empty(),"null rejected");++negatives;
    require(!waterDetachedRefractionObserverSource("missing",result) && result.empty(),"missing rejected");++negatives;
    require(!waterDetachedRefractionObserverSource(detached.c_str(),result) && result.empty(),"repeated transform rejected");++negatives;
    for(const auto& marker:markers) {
        auto missing=original;missing.erase(missing.find(marker),marker.size());
        require(!waterDetachedRefractionObserverSource(missing.c_str(),result) && result.empty(),"each missing marker rejected atomically");++negatives;
        auto duplicate=original+marker;
        require(!waterDetachedRefractionObserverSource(duplicate.c_str(),result) && result.empty(),"each duplicate marker rejected atomically");++negatives;
    }
    require(identities==10 && negatives==9,"all source controls executed");
    std::cout<<"PASS detachedObserverSource=1 byteExactColorVSControls="<<identities
        <<" observerVariants=3 negativeControls="<<negatives<<" exactAdmissionUnchanged=1 productionSourceUntouched=1\n";
}
