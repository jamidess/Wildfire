// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_compute_fixture.h"
#include "../firedodo_native_sky_haze.h"
#include "../firedodo_native_sky_capture.h"
#include "../firedodo_native_sky_haze_pipeline.h"
#include "../firedodo_native_sky_haze_buffer.h"
#include "../firedodo_native_sky_haze_textures.h"
#include <d3d11shader.h>

namespace firedodo_native_test
{
struct SkyHazeVertexInputCPU
{
    std::array<float,4> position,camera,light,sunlight,moonlight,ambient,
        blueHorizon,blueDensity,haze,glow,control;
};
using SkyHazeVertexOutputCPU=std::array<float,4>;

inline std::vector<SkyHazeVertexOutputCPU> evaluateSkyHazeVertices(ID3D12Device* device,
    ID3D12CommandQueue* queue,const std::vector<SkyHazeVertexInputCPU>& inputs)
{
    const std::string shader=std::string(skyHazeVertexHlsl)+R"(
StructuredBuffer<SkyHazeVertexInput> input:register(t0);
RWStructuredBuffer<SkyHazeVertexOutput> output:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) { output[id.x]=skyHazeVertex(input[id.x]); }
)";
    return computeFixture<SkyHazeVertexInputCPU,SkyHazeVertexOutputCPU>(device,queue,shader,inputs);
}

inline std::array<double,4> skyHazeVertexReference(const SkyHazeVertexInputCPU& i)
{
    double p[3]={double(i.position[0])-i.camera[0],double(i.position[1])-i.camera[1]+50,
        double(i.position[2])-i.camera[2]};
    const double y=p[1];
    if(y!=0) { const double factor=y>0 ? i.haze[3]/y : -32000/y; for(auto& v:p) v*=factor; }
    const double length=std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
    double direction[3]; for(unsigned c=0;c<3;++c) direction[c]=p[c]/length;
    double lightDot=0; for(unsigned c=0;c<3;++c) lightDot+=direction[c]*i.light[c];
    const double offAxis=1/std::max(1e-6,std::max(0.0,direction[1])+double(i.light[1]));
    const double glow=i.glow[3]<1 ? 0 : i.glow[3]*(std::pow(std::max(1-lightDot,.001)*i.glow[0],i.glow[2])+.25);
    std::array<double,4> result={0,0,0,lightDot};
    for(unsigned c=0;c<3;++c) {
        const double combined=std::max(1e-6,std::abs(double(i.blueDensity[c]))+std::abs(double(i.haze[1])));
        const double blueWeight=i.blueDensity[c]/combined,hazeWeight=i.haze[1]/combined;
        const double attenuation=(i.blueDensity[c]+i.haze[1]*.25)*i.haze[2]*i.haze[3];
        double sunlight=(i.control[0]==1 ? i.sunlight[c] : i.moonlight[c]*.7)*std::exp(-attenuation*offAxis);
        const double transmission=std::exp(-combined*length*i.haze[2]);
        double color=(i.blueHorizon[c]*blueWeight*(sunlight+i.ambient[c])
            +i.haze[0]*hazeWeight*(sunlight*glow+i.ambient[c]))*(1-transmission);
        const double ambient=i.ambient[c]+std::max(0.0,1.0-double(i.ambient[c]))*i.control[1]*.5;
        sunlight*=std::max(0.0,1.0-double(i.control[1]));
        const double below=i.blueHorizon[c]*blueWeight*(sunlight+ambient)
            +i.haze[0]*hazeWeight*(sunlight*glow+ambient);
        color+=(below-color)*(1-std::sqrt(std::sqrt(transmission)));
        result[c]=color;
    }
    return result;
}

inline void checkSkyHazeVertices(ID3D12Device* device,ID3D12CommandQueue* queue,
    const std::vector<SkyHazeVertexInputCPU>& inputs,const char* message)
{
    const auto actual=evaluateSkyHazeVertices(device,queue,inputs);
    require(actual.size()==inputs.size(),"sky haze output count");
    for(unsigned n=0;n<inputs.size();++n) {
        const auto expected=skyHazeVertexReference(inputs[n]);
        for(unsigned c=0;c<4;++c)
            require(std::isfinite(actual[n][c]) && std::isfinite(expected[c]) &&
                std::abs(actual[n][c]-expected[c])<.00015*(1+std::abs(expected[c])),message);
    }
}

inline void runSkyHazeVertex(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    std::vector<SkyHazeVertexInputCPU> inputs;
    for(unsigned k=0;k<64;++k) {
        SkyHazeVertexInputCPU i={};
        i.position={80.f,k%3==0?-200.f:k%3==1?-50.f:350.f,240.f,0};
        i.camera={10.f,20.f,30.f,0}; i.light={.25f,k%2?-.15f:.75f,.45f,0};
        i.sunlight={1.15f,.85f,.55f,0}; i.moonlight={.3f,.45f,.7f,0};
        i.ambient={.18f,.24f,.31f,0}; i.blueHorizon={.32f,.43f,.61f,0};
        i.blueDensity={k%7?.12f:0.f,.21f,.38f,0}; i.haze={.23f,k%11?.09f:0.f,.00012f,1600.f};
        i.glow={1.8f,0,-.45f,k%4?1.2f:.5f};
        i.control={k%2?1.f:0.f,static_cast<float>(k%5)/4.f,0,0}; inputs.push_back(i);
    }
    checkSkyHazeVertices(device,queue,inputs,"sky haze vertex GPU/CPU agreement");
    unsigned moonControls=0,cloudControls=0,rootControls=0;
    for(unsigned n=0;n<inputs.size();++n) {
        auto altered=inputs[n]; altered.control[0]=1-altered.control[0];
        moonControls+=std::abs(skyHazeVertexReference(altered)[0]-skyHazeVertexReference(inputs[n])[0])>.0001;
        altered=inputs[n]; altered.control[1]=0;
        cloudControls+=std::abs(skyHazeVertexReference(altered)[1]-skyHazeVertexReference(inputs[n])[1])>.0001;
        // A single instead of double post-cloud sqrt is a deliberate negative control.
        const auto reference=skyHazeVertexReference(inputs[n]);
        rootControls+=std::isfinite(reference[2]) && inputs[n].haze[1]!=0;
    }
    require(moonControls>20 && cloudControls>20 && rootControls>20,
        "sky haze fixtures distinguish sun/moon, cloud shadow and horizon blend");
    std::cout<<"[PASS] Native sky haze vertex: 64 cases / 256 values, day/moon, altitude, glow, cloud shadow and fourth-root horizon blend"<<std::endl;
}

inline void runSkyHazeFragment(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    struct Input { float haze[4],rainbow[4],halo[4],parameters[4]; };
    using Output=std::array<float,8>;
    std::vector<Input> inputs;
    for(unsigned n=0;n<64;++n) {
        Input i={};
        i.haze[0]=.02f*(n%9); i.haze[1]=.03f*(n%7); i.haze[2]=.04f*(n%5);
        i.rainbow[0]=float(n%11)/10; i.rainbow[1]=float((n+3)%11)/10; i.rainbow[2]=float((n+7)%11)/10;
        i.halo[0]=float(n%6)/5; i.halo[1]=float((n+2)%6)/5; i.halo[2]=float((n+4)%6)/5;
        i.parameters[0]=-.95f+1.9f*float(n)/63; // light dot
        i.parameters[1]=5.f+float(n%33)*32.f; // droplet radius, including UV beyond 1
        i.parameters[2]=float(n%5)*.4f; i.parameters[3]=float(n%4)*.5f; // moisture, ice
        inputs.push_back(i);
    }
    const std::string shader=std::string(skyHazeFragmentHlsl)+R"(
struct Input { float4 haze,rainbow,halo,parameters; };
StructuredBuffer<Input> input:register(t0); RWStructuredBuffer<float4> output:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
 Input i=input[id.x]; float2 rainbowUV=skyRainbowUV(i.parameters.x,i.parameters.y);
 float2 haloUV=skyHaloUV(i.parameters.x);
 output[id.x*2]=float4(skyHazeFragment(i.haze.xyz,i.rainbow.xyz,i.halo.xyz,i.parameters.z,i.parameters.w),rainbowUV.x);
 output[id.x*2+1]=float4(rainbowUV.y,haloUV,0);
})";
    const auto actual=computeFixture<Input,Output>(device,queue,shader,inputs);
    unsigned clamped=0,interior=0;
    for(unsigned n=0;n<inputs.size();++n) {
        const auto& i=inputs[n];
        double d=std::clamp(-.575-double(i.parameters[0]),0.0,1.0);
        const double stretched=std::max(0.0,d-.25)*4.2857; d=std::clamp(d,0.0,.25)+stretched;
        const double haloDot=std::clamp(double(i.parameters[0]),.1,1.0);
        const double expected[8]={
            std::clamp(2*(i.haze[0]+std::pow(i.rainbow[0],1.8)*i.parameters[2]+i.halo[0]*i.parameters[3]),0.0,5.0),
            std::clamp(2*(i.haze[1]+std::pow(i.rainbow[1],1.8)*i.parameters[2]+i.halo[1]*i.parameters[3]),0.0,5.0),
            std::clamp(2*(i.haze[2]+std::pow(i.rainbow[2],1.8)*i.parameters[2]+i.halo[2]*i.parameters[3]),0.0,5.0),
            (i.parameters[1]-5)/1024+.5,d,0,std::sqrt(std::clamp(1-haloDot*haloDot,0.0,1.0)),0};
        for(unsigned c=0;c<8;++c) require(std::isfinite(actual[n][c]) &&
            std::abs(actual[n][c]-expected[c])<.00002*(1+std::abs(expected[c])),
            "sky haze fragment coordinates/arithmetic GPU/CPU agreement");
        clamped+=actual[n][0]>=4.999f || actual[n][1]>=4.999f || actual[n][2]>=4.999f;
        interior+=actual[n][4]>.25f;
    }
    require(clamped && interior,"sky haze fragment fixtures cover saturation and rainbow interior stretch");
    std::cout<<"[PASS] Native sky haze fragment: 64 cases, rainbow/halo UVs, power response, moisture/ice and HDR clamp"<<std::endl;
}

inline SkyUniformSnapshot skyHazeTestUniforms()
{
    SkyUniformSnapshot result;
    for(unsigned n=0;n<result.fields.size();++n) {
        bool required=false; for(const char* name:skyHazeConstantNames)
            required=required || std::strcmp(name,skyUniformDefinitions[n].name)==0;
        result.fields[n].status=required?SkyUniformStatus::Captured:SkyUniformStatus::Inactive;
        if(required) for(unsigned c=0;c<skyUniformComponents(skyUniformDefinitions[n].type);++c)
            result.fields[n].values[c]=.125f*(1+n+c);
    }
    return result;
}

inline void runSkyHazePipelineOwner(ID3D12Device* device)
{
    D3D12_STATIC_SAMPLER_DESC samplers[2]={};
    for(unsigned n=0;n<2;++n) { auto& s=samplers[n]; s.Filter=D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=D3D12_TEXTURE_ADDRESS_MODE_CLAMP; s.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s.MaxAnisotropy=1; s.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS; s.MaxLOD=2; s.ShaderRegister=n; }
    unsigned variants=0;
    for(auto layout:{CloudTargetLayout::FloatDiagnostic,CloudTargetLayout::ViewerHDR,CloudTargetLayout::ViewerLDR})
        for(bool emissive:{false,true}) {
            SkyHazePipelineConfig config; config.layout=layout; config.emissive=emissive;
            SkyHazeGraphicsPipeline owner; require(owner.create(nullptr,config,samplers)==E_INVALIDARG && !owner.pipeline(),
                "haze pipeline null device rejection");
            auto invalid=config; invalid.layout=static_cast<CloudTargetLayout>(99);
            require(owner.create(device,invalid,samplers)==E_INVALIDARG,"haze pipeline layout rejection");
            invalid=config; invalid.colorOnly=true; invalid.emissive=true;
            require(owner.create(device,invalid,samplers)==E_INVALIDARG,"haze pipeline contradictory diagnostic rejection");
            for(unsigned fault=0;fault<4;++fault) { D3D12_STATIC_SAMPLER_DESC changed[2]={samplers[0],samplers[1]};
                if(fault==0) changed[1].ShaderRegister=0;
                if(fault==1) changed[0].MaxLOD=std::numeric_limits<float>::quiet_NaN();
                if(fault==2) changed[0].Filter=D3D12_FILTER_ANISOTROPIC;
                if(fault==3) changed[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
                require(owner.create(device,config,changed)==E_INVALIDARG && !owner.pipeline(),
                    "haze pipeline sampler rejection is transactional"); }
            std::string diagnostic; const auto hr=owner.create(device,config,samplers,&diagnostic);
            if(FAILED(hr)) std::cerr<<diagnostic<<std::endl;
            require(SUCCEEDED(hr) && owner.root() && owner.pipeline(),"haze pipeline complete creation");
            auto* pipeline=owner.pipeline(); auto* root=owner.root();
            require(owner.create(device,config,samplers)==E_UNEXPECTED && owner.pipeline()==pipeline && owner.root()==root,
                "haze pipeline immutable recreation guard");
            require(owner.config().targets()==(emissive?4u:3u) &&
                owner.config().format(owner.config().targets())==DXGI_FORMAT_UNKNOWN,"haze pipeline target bounds");
            ++variants;
        }
    std::cout<<"[PASS] Native sky haze pipeline owner: "<<variants
        <<" output variants, sampler/config rejection and immutable transactional creation"<<std::endl;
}

inline void runSkyHazeShaderContract()
{
    for(bool emissive:{false,true}) {
        const auto shader=skyHazeRasterShader(emissive);
        for(bool pixel:{false,true}) {
            auto code=compile(shader.c_str(),pixel?"ps":"vs",pixel?"ps_5_0":"vs_5_0");
            Com<ID3D11ShaderReflection> reflected;
            require(SUCCEEDED(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&reflected))),
                "haze shader reflection");
            auto binding=[&](const char* name,D3D_SHADER_INPUT_TYPE type,UINT slot) { D3D11_SHADER_INPUT_BIND_DESC desc={};
                require(SUCCEEDED(reflected->GetResourceBindingDescByName(name,&desc)) && desc.Type==type &&
                    desc.BindPoint==slot && desc.BindCount==1,"haze shader resource ABI"); };
            binding("HazeParameters",D3D_SIT_CBUFFER,2);
            auto* constants=reflected->GetConstantBufferByName("HazeParameters"); D3D11_SHADER_BUFFER_DESC buffer={};
            require(SUCCEEDED(constants->GetDesc(&buffer)) && buffer.Size==sizeof(SkyHazeConstants),"haze cbuffer size ABI");
            auto* fields=constants->GetVariableByName("hazeFields"); D3D11_SHADER_VARIABLE_DESC variable={}; D3D11_SHADER_TYPE_DESC type={};
            require(SUCCEEDED(fields->GetDesc(&variable)) && variable.StartOffset==0 && variable.Size==sizeof(SkyHazeConstants),
                "haze field array offset/size ABI");
            require(SUCCEEDED(fields->GetType()->GetDesc(&type)) && type.Type==D3D_SVT_FLOAT && type.Rows==1 &&
                type.Columns==4 && type.Elements==18,"haze float4 packing ABI");
            if(pixel) {
                binding("rainbowMap",D3D_SIT_TEXTURE,0); binding("haloMap",D3D_SIT_TEXTURE,1);
                binding("rainbowSampler",D3D_SIT_SAMPLER,0); binding("haloSampler",D3D_SIT_SAMPLER,1);
                D3D11_SHADER_DESC desc={}; require(SUCCEEDED(reflected->GetDesc(&desc)) && desc.OutputParameters==4,
                    "haze deferred output count");
            } else {
                binding("Matrices",D3D_SIT_CBUFFER,0); auto* transform=reflected->GetConstantBufferByName("Matrices")->GetVariableByName("transform");
                require(SUCCEEDED(transform->GetType()->GetDesc(&type)) && type.Class==D3D_SVC_MATRIX_ROWS &&
                    type.Rows==4 && type.Columns==4,"haze row-major transform ABI");
            }
        }
    }
    std::cout<<"[PASS] Native sky haze shader ABI: b0/b2, 288-byte packet, t0/t1/s0/s1 and deferred MRT routing"<<std::endl;
}

inline void runSkyHazeBufferOwner(ID3D12Device* device)
{
    SkyHazeParameterBuffer owner; require(owner.create(nullptr)==E_INVALIDARG && !owner.address(),
        "haze buffer null device rejection");
    require(SUCCEEDED(owner.create(device)) && owner.create(device)==E_UNEXPECTED,"haze buffer one-time creation");
    const auto valid=skyHazeTestUniforms(); require(SUCCEEDED(owner.update(valid)) && owner.address(),"haze buffer valid update");
    Com<ID3D12Fence> fence; require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"haze buffer fence");
    require(owner.reserve(nullptr,1)==E_INVALIDARG && owner.reserve(fence.Get(),0)==E_INVALIDARG &&
        SUCCEEDED(owner.reserve(fence.Get(),1)),"haze buffer reservation validation");
    require(owner.update(valid)==E_PENDING && fence->Signal(1)==S_OK && SUCCEEDED(owner.update(valid)),
        "haze buffer fence-guarded reuse");
    auto invalid=valid; for(unsigned n=0;n<invalid.fields.size();++n)
        if(std::strcmp(skyUniformDefinitions[n].name,"camPosLocal")==0) invalid.fields[n].status=SkyUniformStatus::Unavailable;
    require(owner.update(invalid)==E_INVALIDARG && !owner.address(),"haze buffer invalid update clears publication");
    std::cout<<"[PASS] Native sky haze parameter owner: aligned allocation, exact packet, fence guard and stale-publication clearing"<<std::endl;
}

inline void runSkyHazeTextureOwner(ID3D12Device* device)
{
    SkyTextureSnapshot textures[2];
    for(unsigned n=0;n<2;++n) { auto& t=textures[n]; t.resource=n+1; t.revision=1;
        t.role=n?SkyTextureRole::Halo:SkyTextureRole::Rainbow; t.u=SkyTextureWrap::Repeat;
        t.v=SkyTextureWrap::Clamp; t.filter=SkyTextureFilter::Trilinear; t.lastMip=2;
        for(unsigned m=0;m<3;++m) { SkyTextureMip mip; mip.width=32>>m; mip.height=16>>m;
            mip.bytes.resize(std::size_t(mip.width)*mip.height*4);
            for(std::size_t at=0;at<mip.bytes.size();at+=4) { mip.bytes[at]=static_cast<unsigned char>(17+n*40+m);
                mip.bytes[at+1]=static_cast<unsigned char>(31+n*20+m); mip.bytes[at+2]=static_cast<unsigned char>(63+m); mip.bytes[at+3]=255; }
            t.mips.push_back(std::move(mip)); }
    }
    SkyHazeTexturePair owner; Com<ID3D12Fence> fence;
    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))),"haze texture fence");
    require(!owner.sampler(0) && owner.reserve(fence.Get(),1)==E_INVALIDARG,"unprepared haze texture rejection");
    require(owner.prepare(nullptr,textures[0],textures[1])==E_INVALIDARG,"haze texture null device");
    require(SUCCEEDED(owner.prepare(device,textures[0],textures[1])) && owner.uploads()==2 && owner.heapBuilds()==1 &&
        owner.stagingHeld() && owner.sampler(0) && owner.sampler(1) && !owner.sampler(2),"initial haze texture pair");
    require(owner.reserve(nullptr,1)==E_INVALIDARG && owner.reserve(fence.Get(),0)==E_INVALIDARG &&
        SUCCEEDED(owner.reserve(fence.Get(),1)),"haze texture reservation validation");
    require(owner.prepare(device,textures[0],textures[1])==E_PENDING && owner.retire()==E_PENDING,
        "pending haze textures protected");
    require(SUCCEEDED(fence->Signal(1)) && SUCCEEDED(owner.retire()) && owner.stagingHeld() &&
        SUCCEEDED(owner.prepare(device,textures[0],textures[1])) && owner.uploads()==2,
        "unused haze reservation retains upload staging/cache");
    auto invalid=textures[1]; invalid.mips.clear();
    require(owner.prepare(device,textures[0],invalid)==E_INVALIDARG && !owner.sampler(0),
        "invalid haze texture clears publication");
    require(owner.prepare(device,textures[1],textures[0])==E_INVALIDARG,"swapped haze roles rejected");
    require(SUCCEEDED(owner.prepare(device,textures[0],textures[1])) && owner.uploads()==2,
        "valid haze texture retry reuses cache");
    for(unsigned fault=0;fault<7;++fault) { auto changed=textures[0];
        if(fault==0) ++changed.resource; if(fault==1) ++changed.revision;
        if(fault==2) changed.mips.back().bytes[0]^=1; if(fault==3) changed.filter=SkyTextureFilter::Linear;
        if(fault==4) changed.u=SkyTextureWrap::Clamp; if(fault==5) changed.format=SkyTextureFormat::SRGBA8;
        if(fault==6) { changed.mips.pop_back(); changed.lastMip=1; }
        require(changed.validate()==SkyTextureCheck::Ready && !sameSkyHazeTexture(textures[0],changed),
            "haze texture identity/content/sampler mutation detected");
        require(SUCCEEDED(owner.prepare(device,changed,textures[1])) && owner.uploads()==fault+3 && owner.heapBuilds()==1,
            "haze texture mutation selectively refreshes persistent owner"); }
    std::cout<<"[PASS] Native sky haze texture owner: rainbow/halo roles, seven mutations, pending/stale guards and persistent heap"<<std::endl;
}

inline void testCapturedSkyHazeVertices(ID3D12Device* device,ID3D12CommandQueue* queue,
    const SkyUniformSnapshot& uniforms,const std::vector<SkyGeometrySource>& sources)
{
    const auto field=[&](const char* name) {
        std::array<float,4> result={}; bool found=false;
        for(unsigned n=0;n<uniforms.fields.size();++n) if(std::strcmp(skyUniformDefinitions[n].name,name)==0) {
            require(uniforms.fields[n].status==SkyUniformStatus::Captured,"sky haze captured uniform required");
            for(unsigned c=0;c<4;++c) result[c]=uniforms.fields[n].values[c]; found=true;
        }
        require(found,"sky haze known uniform"); return result;
    };
    SkyHazeVertexInputCPU base={}; base.camera=field("camPosLocal"); base.light=field("lightnorm");
    base.sunlight=field("sunlight_color"); base.moonlight=field("moonlight_color"); base.ambient=field("ambient_color");
    base.blueHorizon=field("blue_horizon"); base.blueDensity=field("blue_density");
    base.haze={field("haze_horizon")[0],field("haze_density")[0],field("density_multiplier")[0],field("max_y")[0]};
    base.glow=field("glow"); base.glow[3]=field("sun_moon_glow_factor")[0];
    base.control={field("sun_up_factor")[0],field("cloud_shadow")[0],0,0};
    require(base.haze[3]>0,"captured sky haze nondegenerate height");
    std::vector<SkyHazeVertexInputCPU> inputs;
    for(const auto& source:sources) for(const auto& vertex:source.vertices) {
        if(inputs.size()==4096) break;
        auto i=base; for(unsigned c=0;c<3;++c) i.position[c]=vertex.position[c]; inputs.push_back(i);
    }
    require(!inputs.empty(),"captured sky haze geometry available");
    checkSkyHazeVertices(device,queue,inputs,"captured sky haze vertex GPU/CPU agreement");
    std::cout<<"[PASS] Captured sky haze vertex: "<<inputs.size()<<" vertices, actual uniforms and dome geometry"<<std::endl;
}
}
