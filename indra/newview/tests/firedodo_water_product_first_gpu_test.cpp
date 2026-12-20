// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12sdklayers.h>
#include <cstdlib>
#include <iostream>
#include <iomanip>
#pragma comment(lib,"d3d12.lib")
#pragma comment(lib,"dxgi.lib")
#pragma comment(lib,"d3dcompiler.lib")
static void require(bool ok,const char* message) {
    if(!ok) {std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1);}
}
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_arithmetic_probe.h"
#include "firedodo_compute_fixture.h"

// Independent CPU evaluation of the FIXED product-first schedule. These are
// captured equal-depth controls, not fitted operands or an instruction oracle.
struct Input {std::array<float,4> uvDepthWater; std::array<float,16> inverse;};
struct Output {std::array<float,4> zwGuard,inputCheck,rowCheck;};
static float row(const float* m,const std::array<float,4>& v) {
    using namespace firedodo_native;
    float sum=m[3];
    for(unsigned i=3;i>0;--i) {
        const unsigned a=i-1;
        const float product=waterArithmeticMul(m[a],v[a]);
        const float term=waterArithmeticAdd(waterArithmeticMul(product,2),-m[a]);
        sum=waterArithmeticAdd(term,sum);
    }
    return sum;
}
static bool ulpClose(float a,float b) {
    const float step=std::max(std::abs(std::nextafter(b,INFINITY)-b),
        std::abs(std::nextafter(b,-INFINITY)-b));
    return std::isfinite(a) && std::abs(a-b)<=step;
}
int main() {
    using namespace firedodo_native;
    using namespace firedodo_native_test;
    Com<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"debug available");
    debug->EnableDebugLayer();
    Com<ID3D12Device> device;
    require(SUCCEEDED(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))),"hardware device");
    D3D12_FEATURE_DATA_D3D12_OPTIONS options={};
    require(SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS,&options,sizeof(options))) &&
        options.DoublePrecisionFloatShaderOps,"float rounding barrier support");
    Com<ID3D12InfoQueue> info; require(SUCCEEDED(device.As(&info)),"debug queue");
    Com<ID3D12CommandQueue> queue; D3D12_COMMAND_QUEUE_DESC q={}; q.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    require(SUCCEEDED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))),"owned queue");
    const std::array<float,16> large={{1.12113369f,0,-0.f,0,0,.577350259f,0,-0.f,
        -0.f,0,-0.f,-1,0,-0.f,-4.99951124f,5.0004878f}};
    auto smallMatrix=large; smallMatrix[0]=.729793191f; smallMatrix[14]=-4.99951172f;
    std::vector<Input> inputs={
        {{{.930262744f,.519716144f,.996676147f,-29.2796021f}},large},
        {{{.0837578103f,.211565867f,.994050622f,-16.5885963f}},large},
        {{{.966479897f,.464057922f,.996207952f,-25.7613678f}},large},
        {{{.056855347f,.365091056f,.995357752f,-21.1493912f}},large},
        {{{.382000655f,.781300068f,.998920977f,-85.0465927f}},smallMatrix},
        {{{.871250391f,.662804663f,.997913659f,-45.8425751f}},smallMatrix},
        {{{.0101597579f,.326448619f,.995029211f,-19.7821274f}},smallMatrix},
        {{{.388846844f,.739802539f,.998565316f,-65.3168869f}},smallMatrix},
        {{{.756375849f,.457073927f,.995758653f,-23.0989399f}},large},
        {{{.716982305f,.549057305f,.996592343f,-28.5807552f}},large},
        {{{.793611407f,.548378885f,.996587753f,-28.5433388f}},large},
        {{{.292462349f,.832144737f,.999158144f,-106.495789f}},large},
        {{{.525123835f,.837168396f,.999204040f,-111.966339f}},large},
        {{{.806245744f,.856422603f,.999378562f,-139.121124f}},large},
        {{{.860074759f,.455211997f,.994536579f,-18.0337524f}},large},
        {{{.0905250013f,.250704169f,.990975022f,-11.0128498f}},large}};
    const std::array<float,16> observed={{-29.229414f,-16.5385323f,-25.7111053f,-21.0993824f,
        -84.9978485f,-45.7923431f,-19.7321453f,-65.2688065f,
        -23.0491733551f,-28.5311279297f,-28.4931392670f,-106.443611145f,
        -111.919738770f,-139.068435669f,-17.9837074f,-10.9628639f}};
    const std::array<unsigned,16> guards={{2,2,2,2,1,2,1,1,1,1,2,2,1,2,2,1}};
    for(const auto& m:{large,smallMatrix}) for(float d:{0.f,1.f})
        inputs.push_back({{{.25f,.75f,d,-2}},m});
    for(unsigned n=0;n<32;++n) {
        auto m=large;
        m[8]=.03125f*float(int(n%7)-3); m[9]=-.0625f*float(n%5);
        m[10]=-.015625f*float(n%3); m[11]=-1.113f;
        m[12]=.013f*float(n%4); m[13]=-.027f*float(n%6); m[14]=-.25f; m[15]=2.317f;
        inputs.push_back({{{float(n+1)/34.f,float(33-n)/34.f,float(n)/31.f,-2}},m});
    }
    const std::string shader=std::string("#define WATER_WARP_ROUNDED_RECONSTRUCTION 1\n#define WATER_WARP_PRODUCT_FIRST 1\n")+
        nativeWaterOpticsShader()+R"(
struct Input {float4 uvDepthWater; row_major float4x4 inverse;};
struct Output {float4 zwGuard,inputCheck,rowCheck;};
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    Input i=inputs[id.x]; Output o;
    float z=productionWaterProductFirstRow(i.inverse[2],i.uvDepthWater.xy,i.uvDepthWater.z);
    float w=productionWaterProductFirstRow(i.inverse[3],i.uvDepthWater.xy,i.uvDepthWater.z);
    float scene=productionWaterProductFirstWarpZ(i.uvDepthWater.xy,i.uvDepthWater.z,i.inverse);
    float2 uv=productionWaterDepthGuard(float2(.2,.3),float2(.6,.7),i.uvDepthWater.w,scene);
    o.zwGuard=float4(z,w,scene,uv.x==.2?2:1);
    o.inputCheck=i.uvDepthWater; o.rowCheck=i.inverse[3]; outputs[id.x]=o; }
)";
    if(GetEnvironmentVariableA("FIREDODO_PRODUCT_FIRST_DISASSEMBLE",nullptr,0)) {
        auto code=compile(shader.c_str(),"cs","cs_5_0"); Com<ID3DBlob> assembly;
        require(SUCCEEDED(D3DDisassemble(code->GetBufferPointer(),code->GetBufferSize(),0,nullptr,&assembly)),"private disassembly");
        std::cout<<static_cast<const char*>(assembly->GetBufferPointer()); return 0;
    }
    const auto output=computeFixture<Input,Output>(device.Get(),queue.Get(),shader,inputs);
    unsigned exactGL=0,guardGL=0;
    std::cout<<std::setprecision(17);
    for(std::size_t i=0;i<inputs.size();++i) {
        require(std::memcmp(output[i].inputCheck.data(),inputs[i].uvDepthWater.data(),16)==0 &&
            std::memcmp(output[i].rowCheck.data(),inputs[i].inverse.data()+12,16)==0,"literal input and original matrix bits retained");
        const float z=row(inputs[i].inverse.data()+8,inputs[i].uvDepthWater);
        const float w=row(inputs[i].inverse.data()+12,inputs[i].uvDepthWater);
        const float divided=waterArithmeticRound(double(z)/double(w));
        const unsigned guard=waterArithmeticGuard(inputs[i].uvDepthWater[3],output[i].zwGuard[2])?2:1;
        if(output[i].zwGuard[0]!=z || output[i].zwGuard[1]!=w)
            std::cerr<<std::setprecision(17)<<"rowMismatch point="<<i<<" CPU="<<z<<','<<w
                <<" GPU="<<output[i].zwGuard[0]<<','<<output[i].zwGuard[1]
                <<" input="<<output[i].inputCheck[0]<<','<<output[i].inputCheck[1]<<','<<output[i].inputCheck[2]
                <<" row="<<output[i].rowCheck[0]<<','<<output[i].rowCheck[1]<<','<<output[i].rowCheck[2]<<','<<output[i].rowCheck[3]<<'\n';
        require(output[i].zwGuard[0]==z && output[i].zwGuard[1]==w,"exact CPU/GPU rounded row values");
        require(ulpClose(output[i].zwGuard[2],divided) && output[i].zwGuard[3]==float(guard),"native divide <=1ULP and original guard");
        if(i<observed.size()) {
            const bool exact=output[i].zwGuard[2]==observed[i]; exactGL+=exact;
            guardGL+=guard==guards[i];
            require(ulpClose(output[i].zwGuard[2],observed[i]) && guard==guards[i],"fixed schedule retains all observed opposite GL guards");
            std::cout<<"point="<<i<<" matrix="<<(i>=4 && i<8?"small":"large")
                <<" uvDepth="<<inputs[i].uvDepthWater[0]<<','<<inputs[i].uvDepthWater[1]<<','<<inputs[i].uvDepthWater[2]
                <<" nativeWaterZ="<<inputs[i].uvDepthWater[3]<<" roundedZW="<<z<<','<<w
                <<" gpuZ="<<output[i].zwGuard[2]<<" observedGLZ="<<observed[i]<<" exactGL="<<exact
                <<" guard="<<guard<<" observedGLGuard="<<guards[i]<<'\n';
        }
    }
    require(guardGL==16,"both viewport and historical guard controls recovered without selection");
    for(UINT64 i=0;i<info->GetNumStoredMessagesAllowedByRetrievalFilter();++i) {
        SIZE_T size=0; info->GetMessage(i,nullptr,&size); std::vector<unsigned char> data(size);
        auto* message=reinterpret_cast<D3D12_MESSAGE*>(data.data());
        require(SUCCEEDED(info->GetMessage(i,message,&size)),"debug read");
        require(message->Severity!=D3D12_MESSAGE_SEVERITY_ERROR && message->Severity!=D3D12_MESSAGE_SEVERITY_CORRUPTION,"no GPU errors");
    }
    std::cout<<"PASS fixedProductFirst=1 capturedGuards="<<guardGL<<" exactGLZ="<<exactGL
        <<" fixtures="<<inputs.size()<<" cpuGpuRowsExact=1 divideWithinOneULP=1 debugErrors=0"
        <<" observedDriverInstructions=0 wholeFrameMeasured=0 productionAccepted=0 parityCertified=0\n";
}
