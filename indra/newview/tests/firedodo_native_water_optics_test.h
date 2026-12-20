// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_compute_fixture.h"
#include "../firedodo_native_water_optics.h"
#include "../firedodo_water_arithmetic_probe.h"
#include <array>

namespace firedodo_native_test
{
inline void runWaterOriginalClipReference(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    struct Input { std::array<float,16> glClip,nativeClip; std::array<float,4> position; };
    struct Output { std::array<float,4> original,recovered,raster; };
    std::vector<Input> inputs;
    // Large homogeneous W loses the small Z row at the host depth remap.
    // This is an independent controlled regression, not a claimed live matrix.
    inputs.push_back({{{1,0,0,0,0,1,0,0,0,0,0,.00001f,0,0,0,1000}}, {}, {{.25f,.5f,0,1}}});
    inputs.push_back({{{1,0,0,0,0,1,0,0,0,0,0,-.00001f,0,0,0,1000}}, {}, {{-.25f,-.5f,0,1}}});
    inputs.push_back({{{2,.25f,0,.125f,-.5f,3,0,-.25f,.5f,-.25f,-2,-1,0,0,-1,1}}, {}, {{.25f,.75f,-2,1}}});
    inputs.push_back({{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}}, {}, {{.25f,.5f,0,1}}});
    for(auto& input:inputs) {
        input.nativeClip=input.glClip;
        for(unsigned column=0;column<4;++column)
            input.nativeClip[8+column]=.5f*(input.glClip[8+column]+input.glClip[12+column]);
    }
    const std::string body=std::string(firedodo_native::nativeWaterOpticsShader())+R"(
struct Input { row_major float4x4 glClip; row_major float4x4 nativeClip; float4 position; };
struct Output { float4 original,recovered,raster; };
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    Input i=inputs[id.x]; Output o;
    o.raster=mul(i.nativeClip,i.position);
    o.original=float4(productionWaterReferenceFromGL(mul(i.glClip,i.position)),1);
    o.recovered=float4(productionWaterReference(o.raster),1); outputs[id.x]=o; }
)";
    const auto output=computeFixture<Input,Output>(device,queue,body,inputs);
    for(unsigned point=0;point<inputs.size();++point) for(unsigned row=0;row<4;++row) {
        double gl=0,native=0;
        for(unsigned column=0;column<4;++column) {
            gl+=double(inputs[point].glClip[row*4+column])*inputs[point].position[column];
            native+=double(inputs[point].nativeClip[row*4+column])*inputs[point].position[column];
        }
        if(row==2) gl+=double(.2f);
        if(row<3) require(std::abs(double(output[point].original[row])-gl)<2e-7*std::max(1.,std::abs(gl)),
            "original GL reference helper agrees with independent full/off-axis matrix oracle");
        require(std::abs(double(output[point].raster[row])-native)<2e-7*std::max(1.,std::abs(native)),
            "reference experiment retains independently remapped raster clip");
    }
    require(output[0].original[2]!=output[0].recovered[2] && output[1].original[2]!=output[1].recovered[2] &&
        output[3].original==output[3].recovered,"direct GL reference preserves depth-row bits lost by round-trip conversion and exact no-loss control");
    std::cout<<"[PASS] Original GL water reference GPU control: positive/negative depth-row loss, general off-axis matrix, no-loss control and unchanged native clip"<<std::endl;
}
inline void runFoldedWaterReconstruction(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    struct Input { std::array<float,4> uvDepthWater; std::array<float,16> inverse; };
    struct Output { std::array<float,4> sceneGuard; };
    const std::array<float,16> inverse={{1.12113369f,0,0,0,0,.577350259f,0,0,
        0,0,0,-1,0,0,-4.99951124f,5.0004878f}};
    // Literal, equal-depth GL/native observations from frame 27239. The first
    // GL Z may differ by one division ULP; the opposite guards must still hold.
    std::vector<Input> inputs={
        {{{.756375849f,.457073927f,.995758653f,-23.0989399f}},inverse},
        {{{.716982305f,.549057305f,.996592343f,-28.5807552f}},inverse},
        {{{.793611407f,.548378885f,.996587753f,-28.5433388f}},inverse},
        {{{.292462349f,.832144737f,.999158144f,-106.495789f}},inverse},
        {{{.525123835f,.837168396f,.999204040f,-111.966339f}},inverse},
        {{{.806245744f,.856422603f,.999378562f,-139.121124f}},inverse}};
    const std::array<float,6> observedGL={{-23.0491733551f,-28.5311279297f,-28.4931392670f,
        -106.443611145f,-111.919738770f,-139.068435669f}};
    const std::array<float,6> observedNative={{-23.0489196777f,-28.5307388306f,-28.4935264587f,
        -106.449012756f,-111.913764954f,-139.077651978f}};
    const std::array<float,6> glGuard={{1,1,2,2,1,2}};
    inputs.push_back({{{.25f,.75f,0,-2}},inverse});
    inputs.push_back({{{.75f,.25f,1,-2}},inverse});
    // General/off-axis matrix with exact binary inputs, not just perspective Z.
    inputs.push_back({{{.25f,.75f,.5f,-2}},{{2,.5f,-.25f,.125f,-.5f,3,.25f,-.125f,
        .5f,-.25f,-2,-1,.25f,.5f,-.25f,2}}});
    // New admitted live guard boundaries, with identical fetched depth.
    inputs.push_back({{{.860074759f,.455211997f,.994536579f,-18.0337524f}},inverse});
    inputs.push_back({{{.0905250013f,.250704169f,.990975022f,-11.0128498f}},inverse});
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
    // Same-point, different-depth residual from frame22264. This route must
    // not silently change the selected depth or pretend to fix its UV source.
    inputs.push_back({{{.993624568f,.245703697f,.994108915f,-16.7455196f}},inverse});
    inputs.push_back({{{.993617654f,.245701760f,.994104326f,-16.7455215f}},inverse});
    for(unsigned sample=0;sample<32;++sample) {
        auto matrix=inverse;
        matrix[8]=.03125f*float(int(sample%7)-3); matrix[9]=-.0625f*float(sample%5);
        matrix[10]=-.015625f*float(sample%3); matrix[11]=-1.113f;
        matrix[12]=.013f*float(sample%4); matrix[13]=-.027f*float(sample%6);
        matrix[14]=-.25f; matrix[15]=2.317f;
        inputs.push_back({{{float(sample+1)/34.f,float(33-sample)/34.f,float(sample)/31.f,-2.f}},matrix});
    }
#endif
    const std::string body=std::string(nativeWaterOpticsShader())+R"(
struct Input { float4 uvDepthWater; row_major float4x4 inverse; };
struct Output { float4 sceneGuard; };
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    Input i=inputs[id.x]; Output o;
    float3 scene=productionWaterReconstruct(i.uvDepthWater.xy,i.uvDepthWater.z,i.inverse);
#ifdef WATER_WARP_FOLDED_RECONSTRUCTION
    scene.z=productionWaterFoldedWarpZ(i.uvDepthWater.xy,i.uvDepthWater.z,i.inverse);
#elif defined(WATER_WARP_ROUNDED_RECONSTRUCTION)
    scene.z=productionWaterRoundedWarpZ(i.uvDepthWater.xy,i.uvDepthWater.z,i.inverse);
#endif
    float2 selected=productionWaterDepthGuard(float2(.2,.3),float2(.6,.7),i.uvDepthWater.w,scene.z);
    o.sceneGuard=float4(scene,selected.x==.2?2:1); outputs[id.x]=o; }
)";
    const auto normal=computeFixture<Input,Output>(device,queue,body,inputs);
    const auto folded=computeFixture<Input,Output>(device,queue,"#define WATER_FOLDED_RECONSTRUCTION 1\n"+body,inputs);
    const auto warpFolded=computeFixture<Input,Output>(device,queue,"#define WATER_WARP_FOLDED_RECONSTRUCTION 1\n"+body,inputs);
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
    const auto warpRounded=computeFixture<Input,Output>(device,queue,"#define WATER_WARP_ROUNDED_RECONSTRUCTION 1\n"+body,inputs);
#endif
    const auto ulpClose=[](float actual,float expected) {
        const float step=std::max(std::abs(std::nextafter(expected,INFINITY)-expected),
            std::abs(std::nextafter(expected,-INFINITY)-expected));
        return std::isfinite(actual) && std::abs(actual-expected)<=step; };
    for(std::size_t point=0;point<inputs.size();++point) {
        const auto& input=inputs[point]; WaterArithmeticEvidence evidence;
        const std::array<float,3> uvDepth={{input.uvDepthWater[0],input.uvDepthWater[1],input.uvDepthWater[2]}};
        require(waterArithmeticEvidence(input.inverse,uvDepth,evidence) && evidence.models[2].valid,
            "folded candidate has valid independent CPU oracle");
        require(ulpClose(folded[point].sceneGuard[2],evidence.models[2].divide),
            "precise GPU affine-folded reconstruction agrees within one division ULP");
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
        require(warpRounded[point].sceneGuard==warpFolded[point].sceneGuard,
            "rounding-barrier GPU oracle is bit exact to precise folded XY/Z/guard on all captured/general/end-point fixtures");
#endif
        require(ulpClose(warpFolded[point].sceneGuard[2],folded[point].sceneGuard[2]) &&
            warpFolded[point].sceneGuard[3]==folded[point].sceneGuard[3] &&
            warpFolded[point].sceneGuard[0]==normal[point].sceneGuard[0] &&
            warpFolded[point].sceneGuard[1]==normal[point].sceneGuard[1],
            "warp-Z-only arithmetic matches folded Z/guard without changing baseline reconstructed XY");
        require(folded[point].sceneGuard[3]==(waterArithmeticGuard(input.uvDepthWater[3],evidence.models[2].divide)?2.f:1.f),
            "folded candidate keeps original .05 foreground guard");
        if(point<6) require(ulpClose(folded[point].sceneGuard[2],observedGL[point]) &&
            ulpClose(normal[point].sceneGuard[2],observedNative[point]) &&
            folded[point].sceneGuard[3]==glGuard[point] && normal[point].sceneGuard[3]==3-glGuard[point],
            "six recorded equal-depth foreground decisions match GL candidate and native baseline");
        if(point==8) for(unsigned row=0;row<3;++row) {
            auto matrix=input.inverse;
            std::copy_n(input.inverse.begin()+row*4,4,matrix.begin()+8);
            require(waterArithmeticEvidence(matrix,uvDepth,evidence) &&
                ulpClose(folded[point].sceneGuard[row],evidence.models[2].divide),
                "folded candidate preserves full general inverse projection XYZ");
        }
        if(point>=9 && point<11) require(ulpClose(warpFolded[point].sceneGuard[2],point==9?-17.9837074f:-10.9628639f) &&
            warpFolded[point].sceneGuard[3]==(point==9?2.f:1.f),
            "warp-Z-only arithmetic reproduces admitted frame40252/20775 GL warped Z and original guard");
    }
    std::cout<<"[PASS] Diagnostic-only folded water GPU reconstruction: six captured guard inversions, depth endpoints, general matrix, unchanged .05 guard"<<std::endl;
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
    require(warpRounded[11].sceneGuard[3]==1 && warpRounded[12].sceneGuard[3]==2,
        "rounded arithmetic preserves the different-depth residual rather than overriding sampler/UV");
    std::cout<<"[PASS] Rounded oracle: "<<inputs.size()<<" cases bit exact to precise folded output, 32 general matrices, frame22264 depth residual retained\n";
#endif
}
inline void runProductionWaterOptics(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    struct Input { std::array<float,4> position,eye,clip,controls; };
    struct Output { std::array<float,4> wavePosition,reference,fresnel,normal,distorted,reconstructed; };
    std::vector<Input> inputs={
        {{{10,20,2,0}},{{1,2,3,0}},{{.2f,-.4f,.6f,2}},{{.4f,.1f,1,-1}}},
        {{{6000,-2000,2,0}},{{100,200,3,0}},{{-.6f,.8f,.8f,1}},{{.7f,.2f,0,1}}},
        {{{100,200,2,0}},{{100,200,3,0}},{{.9f,.1f,.4f,1}},{{0,.15f,.002f,-1}}},
        {{{-30,6,2,0}},{{12,-5,3,0}},{{.2f,.4f,.3f,1}},{{1.2f,0,.01f,1}}}};
    const std::string shader=std::string(firedodo_native::nativeWaterOpticsShader())+R"(
struct Input { float4 position,eye,clip,controls; };
struct Output { float4 wavePosition,reference,fresnel,normal,distorted,reconstructed; };
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    Input i=inputs[id.x]; Output o;
    float3 w1=float3(.2,-.3,.8),w2=float3(-.1,.4,.9),w3=float3(.3,.2,.7);
    float3 raw=(w1+.4*w2+.6*w3)*.5;
    float3 worldView=normalize(i.position.xyz-i.eye.xyz);
    float3 normal=productionWaterNormal(normalize(raw),float3(0,1,0),float3(1,0,0));
    float3 ibl=productionWaterNormal(normalize(raw*float3(2,3,8)),float3(0,1,0),float3(1,0,0));
    float2 df=productionWaterFresnel(worldView,w1,w2,w3,raw,i.controls.x,i.controls.y);
    o.wavePosition=float4(productionWaterWavePosition(i.position.xyz,i.eye.xyz),0,0);
    o.reference=float4(productionWaterReference(i.clip),0);
    o.fresnel=float4(df,productionWaterSchlick(ibl,float3(0,-.6,-.8)),0);
    o.normal=float4(normal,0);
    row_major float4x4 inverse=float4x4(2,0,0,0,0,3,0,0,0,0,1,0,0,0,2,1);
    float3 scene=productionWaterReconstruct(float2(.3,.4),.8,inverse);
    float fade=productionWaterFade(1,scene.z,i.controls.z,true);
    float2 distorted=productionWaterDistort(float2(.3,.4),raw,.08,10,fade);
    o.distorted=float4(productionWaterDepthGuard(float2(.3,.4),distorted,i.controls.w,scene.z),fade,0);
    o.reconstructed=float4(scene,0); outputs[id.x]=o; }
)";
    const auto output=computeFixture<Input,Output>(device,queue,shader,inputs);
    const auto normalize=[](std::array<float,3> v) {
        float d=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        for(float& x:v) x/=d; return v; };
    const auto dot=[](const auto& a,const auto& b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; };
    const std::array<float,3> w1{{.2f,-.3f,.8f}},w2{{-.1f,.4f,.9f}},w3{{.3f,.2f,.7f}};
    std::array<float,3> raw{},average{},ibl{};
    for(unsigned k=0;k<3;++k) { raw[k]=(w1[k]+.4f*w2[k]+.6f*w3[k])*.5f;
        average[k]=(w2[k]+w3[k])*.5f; }
    const auto n=normalize({{raw[0],raw[2],-raw[1]}});
    ibl=normalize({{raw[0]*2,raw[2]*8,-raw[1]*3}});
    const float cosine=std::clamp(std::abs(dot(ibl,std::array<float,3>{{0,.6f,.8f}})),0.f,1.f);
    const float schlick=.0203f+(1-.0203f)*std::pow(1-cosine,5.f);
    const float sceneZ=.6f/2.2f;
    for(std::size_t index=0;index<inputs.size();++index)
    {
        const auto& i=inputs[index]; Output expected{};
        float dx=i.position[0]-i.eye[0],dy=i.position[1]-i.eye[1];
        float d=std::sqrt(dx*dx+dy*dy),scale=d>0?std::min(d,2560.f)/d:0;
        float x=i.eye[0]+dx*scale,y=i.eye[1]+dy*scale;
        expected.wavePosition={{x+(std::cos(x*.08f)+std::sin(y*.02f))*6,y,0,0}};
        expected.reference={{i.clip[0],i.clip[1],2*i.clip[2]-i.clip[3]+.2f,0}};
        const auto worldView=normalize({{dx,dy,i.position[2]-i.eye[2]}});
        float sum=0;
        for(const auto& w:{w1,average,w3}) {
            float f=std::max(0.f,dot(worldView,w)*i.controls[0]+i.controls[1]); sum+=f*f; }
        expected.fresnel={{sum,std::max(0.f,dot(worldView,raw)*i.controls[0]+i.controls[1]),schlick,0}};
        expected.normal={{n[0],n[1],n[2],0}};
        expected.reconstructed={{-.8f/2.2f,-.6f/2.2f,sceneZ,0}};
        float fade=std::clamp((1-sceneZ)/10,0.f,1.f)*i.controls[2];
        float blend=std::min(1.f,fade*10);
        const bool foreground=i.controls[3]<sceneZ-.05f;
        expected.distorted={{.3f,.4f,fade,0}};
        if(!foreground) for(unsigned k=0;k<2;++k) {
            float base=k==0?.3f:.4f;
            float distorted=std::clamp(base+raw[k]*3*.08f/std::sqrt(10.f)*2,0.f,.999f);
            expected.distorted[k]=base+(distorted-base)*blend; }
        const auto close=[](const auto& actual,const auto& reference) {
            for(unsigned k=0;k<4;++k) require(std::isfinite(actual[k]) &&
                std::abs(actual[k]-reference[k])<.0003f*std::max(1.f,std::abs(reference[k])),
                "production water optics CPU/GPU oracle"); };
        close(output[index].wavePosition,expected.wavePosition); close(output[index].reference,expected.reference);
        close(output[index].fresnel,expected.fresnel); close(output[index].normal,expected.normal);
        close(output[index].distorted,expected.distorted); close(output[index].reconstructed,expected.reconstructed);
    }
    require(output[0].reference[2]!=inputs[0].clip[2]+.2f &&
        std::abs(output[0].distorted[0]-.3f)<1e-6f && output[3].distorted[0]>.3f,
        "production water native-depth conversion and foreground negative controls");
    std::cout<<"[PASS] Production water optics CPU/GPU oracle: horizon wave warp, GL clip recovery, basis, world Fresnel, IBL Schlick, inverse projection, shoreline and foreground guard"<<std::endl;
    runFoldedWaterReconstruction(device,queue);
    runWaterOriginalClipReference(device,queue);
}
}
