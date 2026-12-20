// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Focused hardware test of the presentation-only water coverage contract.
#define NOMINMAX
#include <windows.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"

using namespace firedodo_native;
template<class T> using Com=Microsoft::WRL::ComPtr<T>;

static void require(bool ok,const char* message)
{
    if(!ok) { std::cerr<<"FAIL: "<<message<<std::endl; std::exit(1); }
}

static std::array<float,16> identity()
{
    std::array<float,16> value{};
    for(unsigned diagonal=0;diagonal<4;++diagonal) value[diagonal*5]=1;
    return value;
}

static WaterProbeMip cubeMip(float r,float g,float b)
{
    WaterProbeMip mip; mip.width=mip.height=1; mip.rgba.resize(6*4);
    for(unsigned face=0;face<6;++face) {
        mip.rgba[face*4]=r; mip.rgba[face*4+1]=g;
        mip.rgba[face*4+2]=b; mip.rgba[face*4+3]=1;
    }
    return mip;
}

struct Fixture
{
    static constexpr unsigned width=16,height=16;
    WaterSnapshot source;
    WaterFrameView view;
    TerrainPipelineConfig config;
    WaterLightingSnapshot lighting;
    WaterProbeSnapshot probe;
    WaterProbeArraySnapshot local;
    WaterProbeVolumeSnapshot volume;
    WaterIrradianceArraySnapshot irradiance;
    WaterShadowSnapshot shadow;

    Fixture()
    {
        std::array<WaterVertex,4> vertices{};
        vertices[0].position={-.75f,-.75f,.9f}; vertices[0].uv={0,1};
        vertices[1].position={-.75f, .75f,.9f}; vertices[1].uv={0,0};
        vertices[2].position={ .75f,-.75f,.9f}; vertices[2].uv={1,1};
        vertices[3].position={ .75f, .75f,.9f}; vertices[3].uv={1,0};
        for(auto& vertex:vertices) vertex.normal={0,0,1};
        const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
        SkyTextureSnapshot texture; texture.resource=701; texture.revision=1;
        texture.role=SkyTextureRole::Environment; texture.format=SkyTextureFormat::LinearRGBA8;
        texture.u=texture.v=SkyTextureWrap::Repeat; texture.filter=SkyTextureFilter::Point;
        texture.mips={{1,1,{192,96,255,255}}};
        texture.revision=skyTextureContentRevision(texture);
        WaterDrawSource draw; draw.resource=702; draw.revision=1;
        draw.vertices=vertices.data(); draw.vertexCount=vertices.size();
        draw.indices=indices.data(); draw.indexCount=indices.size();
        WaterParameters parameters; parameters.productionOptics=true;
        parameters.normalScale={1,1,1}; parameters.fresnelOffset=.4f;
        parameters.refScale=.3f; parameters.specular={1,.8f,.6f};
        require(source.capture({703,1,704,1},&draw,1,&texture,1,parameters)==WaterCheck::Ready,
            "owned four-vertex production water fixture");
        config.layout=CloudTargetLayout::FloatDiagnostic;
        WaterDrawMatrices matrices; matrices.modelViewProjection=identity();
        matrices.modelView=identity(); matrices.modelView[11]=-10.9f;
        matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1;
        view.width=width; view.height=height; view.matrices.push_back(matrices);

        TerrainLightingParameters light; light.lightDirection={0,0,1};
        light.lightNorm={0,1,0}; light.sunlight={1,.8f,.6f}; light.ambient={.1f,.1f,.1f};
        WaterReflectionPolicy policy; policy.enabled=policy.radianceAvailable=policy.irradianceAvailable=true;
        policy.resolution=16; policy.configuredCapacity=2; policy.activeMaps=2;
        require(lighting.capture(703,1,light,policy)==WaterLightingCheck::Ready,"lighting fixture");
        require(probe.capture(703,1,705,1,{cubeMip(.1f,.2f,.3f)})==WaterProbeCheck::Ready,
            "default radiance fixture");
        WaterProbeCubeElement localCube; localCube.cubeIndex=1;
        localCube.mips.push_back(cubeMip(.3f,.2f,.1f));
        require(local.capture(703,1,706,2,{localCube})==WaterProbeArrayCheck::Ready,
            "local radiance fixture");
        std::vector<WaterProbeInfluence> influences(2);
        for(unsigned index=0;index<2;++index) {
            influences[index].sphere={0,0,0,1000};
            influences[index].parameters={1,1,1,-1000};
            influences[index].index={static_cast<std::int32_t>(index),-1,0,0};
        }
        std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> buckets{}; buckets.fill(1);
        require(volume.capture(703,1,707,2,std::move(influences),buckets)==WaterProbeVolumeCheck::Ready,
            "probe influence fixture");
        WaterProbeCubeElement ambient0; ambient0.cubeIndex=0;
        ambient0.mips.push_back(cubeMip(.05f,.05f,.05f));
        WaterProbeCubeElement ambient1=ambient0; ambient1.cubeIndex=1;
        require(irradiance.capture(703,1,708,2,{ambient0,ambient1})==WaterIrradianceCheck::Ready,
            "irradiance fixture");
        std::array<WaterShadowCascade,4> cascades{};
        std::array<std::array<float,16>,4> transforms{};
        for(unsigned index=0;index<4;++index) {
            cascades[index].width=cascades[index].height=2; cascades[index].depth.assign(4,0);
            transforms[index]=identity();
        }
        auto inverseProjection=identity(); inverseProjection[11]=-10.5f;
        require(shadow.capture(703,1,std::move(cascades),transforms,{8,32,96,256},
            {0,0,1},{0,0,-1},{2,2},0,0,true,false,false,1,identity(),inverseProjection)==WaterShadowCheck::Ready,
            "production depth reconstruction and shadow fixture");
    }

    WaterSceneInputSnapshot scene(float weight) const
    {
        std::vector<float> colors(width*height*4),depth(width*height),mask(width*height,weight/60);
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x) {
            const auto pixel=y*width+x;
            colors[pixel*4]=.15f+x*.025f; colors[pixel*4+1]=.1f+y*.02f;
            colors[pixel*4+2]=.55f; colors[pixel*4+3]=1;
            // Inverse projection produces scene Z=-11 on the left (water
            // visible) and Z=-9.5 on the right (foreground excludes water).
            depth[pixel]=x<width/2?.25f:1.f;
        }
        WaterSceneSampling sampling;
        for(auto& sampler:sampling.samplers) sampler.filter=WaterSceneFilter::Point;
        WaterSceneInputSnapshot result;
        require(result.capture(703,1,width,height,std::move(colors),std::move(depth),
            std::move(mask),sampling)==WaterSceneCheck::Ready,"scene fade and foreground fixture");
        return result;
    }

    HRESULT create(WaterRenderer& renderer,ID3D12Device* device,ID3D12CommandQueue* queue,
        const WaterSceneInputSnapshot& input,std::string& diagnostic,WaterColorOutput output,
        bool terms=false,const WaterSnapshot* alternate=nullptr) const
    {
        return renderer.create(device,queue,config,alternate?*alternate:source,&diagnostic,&input,true,
            &lighting,&probe,&local,&volume,true,&irradiance,&shadow,false,terms,output);
    }
};

struct Output { std::array<std::vector<float>,3> color; std::vector<float> depth; };

static Output render(const Fixture& fixture,ID3D12Device* device,ID3D12CommandQueue* queue,
    float weight,bool resolved)
{
    auto input=fixture.scene(weight); WaterRenderer renderer; std::string diagnostic;
    HRESULT hr;
    if(resolved) hr=fixture.create(renderer,device,queue,input,diagnostic,WaterColorOutput::ResolvedCoverage);
    else hr=renderer.create(device,queue,fixture.config,fixture.source,&diagnostic,&input,true,
        &fixture.lighting,&fixture.probe,&fixture.local,&fixture.volume,true,&fixture.irradiance,&fixture.shadow);
    if(FAILED(hr)) std::cerr<<"create HRESULT="<<std::hex<<hr<<std::dec<<" "<<diagnostic<<std::endl;
    require(SUCCEEDED(hr) && renderer.resolvedCoverage()==resolved,"explicit coverage and default diagnostic renderer creation");
    if(resolved) {
        auto opaqueClear=fixture.view; opaqueClear.clear[3]=1;
        require(renderer.record(fixture.source,opaqueClear)==E_INVALIDARG,
            "resolved coverage rejects opaque clear before recording");
    }
    require(SUCCEEDED(renderer.record(fixture.source,fixture.view)),"water record and valid retry after rejected clear");
    std::array<CloudReadback,3> reads; CloudReadback depth;
    for(unsigned index=0;index<3;++index) require(
        SUCCEEDED(reads[index].create(device,renderer.output(index),Fixture::width,Fixture::height)) &&
        SUCCEEDED(reads[index].record(renderer.readbackCommands(),renderer.output(index))),"water MRT copy");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),Fixture::width,Fixture::height)) &&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"water depth copy");
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"water GPU retirement");
    Output result;
    for(unsigned index=0;index<3;++index) require(SUCCEEDED(reads[index].copyRgba32f(result.color[index])),"retired water color");
    require(SUCCEEDED(depth.copyR32f(result.depth)),"retired water depth");
    return result;
}

static void run(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    const Fixture fixture;
    {
        WaterGraphicsPipeline diagnosticPipeline,resolvedPipeline; std::string diagnostic;
        require(SUCCEEDED(diagnosticPipeline.create(device,fixture.config,&diagnostic)) &&
            SUCCEEDED(resolvedPipeline.createResolvedCoverage(device,fixture.config,&diagnostic)),
            "baseline and presentation PSO creation");
        const auto baselineVertex=diagnosticPipeline.vertexBytecode();
        const auto resolvedVertex=resolvedPipeline.vertexBytecode();
        require(baselineVertex.BytecodeLength==resolvedVertex.BytecodeLength &&
            std::memcmp(baselineVertex.pShaderBytecode,resolvedVertex.pShaderBytecode,
                baselineVertex.BytecodeLength)==0,"coverage PSO preserves exact baseline vertex bytecode");
        bool samePixel=true;
        require(SUCCEEDED(diagnosticPipeline.comparePixelBytecode(resolvedPipeline,samePixel)) && !samePixel,
            "presentation changes pixel bytecode only");
        std::cout<<"[PASS] Coverage PSO: baseline vertex bytecode retained, distinct presentation pixel shader"<<std::endl;
    }
    const std::array<float,4> weights{{0,.25f,.5f,1}};
    std::array<Output,4> baseline,resolved;
    for(unsigned index=0;index<weights.size();++index) {
        baseline[index]=render(fixture,device,queue,weights[index],false);
        resolved[index]=render(fixture,device,queue,weights[index],true);
        require(baseline[index].depth==resolved[index].depth &&
            baseline[index].color[1]==resolved[index].color[1] &&
            baseline[index].color[2]==resolved[index].color[2],"coverage preserves exact depth, specular and normal outputs");
        for(unsigned y=0;y<Fixture::height;++y) for(unsigned x=0;x<Fixture::width;++x) {
            const auto pixel=y*Fixture::width+x,offset=pixel*4;
            const bool covered=x>=2 && x<14 && y>=2 && y<14;
            const bool visible=covered && x<Fixture::width/2;
            for(unsigned channel=0;channel<3;++channel) require(
                std::isfinite(resolved[index].color[0][offset+channel]) &&
                baseline[index].color[0][offset+channel]==resolved[index].color[0][offset+channel],
                "presentation coverage leaves every RGB channel bit identical");
            require(std::abs(baseline[index].color[0][offset+3]-(visible?weights[index]:0))<1e-6f,
                "default diagnostics retain zero, quarter, half and full fade alpha");
            require(resolved[index].color[0][offset+3]==(visible?1.f:0.f),
                "resolved alpha is one for visible water and zero for foreground or outside geometry");
            require(baseline[index].depth[pixel]==(covered?.9f:1.f),"coverage does not change raster depth footprint");
        }
    }
    // A zero-fade surface still contains resolved refracted RGB. The shader
    // must continue fading RGB itself: removing the fade is not a valid fix.
    const auto sample=(6*Fixture::width+5)*4;
    float rgbDelta=0;
    for(unsigned channel=0;channel<3;++channel) {
        require(resolved[0].color[0][sample+channel]>0,"zero-fade water retains nonzero resolved refraction");
        rgbDelta=std::max(rgbDelta,std::abs(resolved[0].color[0][sample+channel]-resolved[3].color[0][sample+channel]));
    }
    require(rgbDelta>.01f,"RGB fade negative control distinguishes zero fade from full optics");
    std::cout<<"[PASS] Resolved water coverage: 0/.25/.5/1 fades, bit-identical RGB/MRT/depth, zero-fade refraction, foreground and outside exclusions; RGB delta="<<rgbDelta<<std::endl;

    auto input=fixture.scene(.5f); std::string diagnostic;
    WaterRenderer terms;
    require(fixture.create(terms,device,queue,input,diagnostic,WaterColorOutput::ResolvedCoverage,true)==E_INVALIDARG,
        "resolved coverage rejects diagnostic term planes");
    WaterRenderer invalidOutput;
    require(fixture.create(invalidOutput,device,queue,input,diagnostic,
        static_cast<WaterColorOutput>(255))==E_INVALIDARG,"invalid color output enum rejected");
    WaterSnapshot plain=fixture.source; plain.clear();
    WaterDrawSource draw; draw.resource=702; draw.revision=1;
    draw.vertices=fixture.source.vertices().data(); draw.vertexCount=fixture.source.vertices().size();
    draw.indices=fixture.source.indices().data(); draw.indexCount=fixture.source.indices().size();
    auto parameters=fixture.source.parameters(); parameters.productionOptics=false;
    require(plain.capture(fixture.source.identity(),&draw,1,fixture.source.normalTextures().data(),
        fixture.source.normalTextures().size(),parameters)==WaterCheck::Ready,"non-production negative source");
    WaterRenderer nonProduction;
    require(fixture.create(nonProduction,device,queue,input,diagnostic,WaterColorOutput::ResolvedCoverage,false,&plain)==E_INVALIDARG,
        "resolved coverage rejects non-production optics");
    std::cout<<"[PASS] Coverage admission: production optics required, term/invalid mode/opaque clear rejected, valid clear retry succeeds"<<std::endl;
}

int main()
{
    Com<ID3D12Debug> debug;
    require(SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))),"D3D12 debug layer required");
    debug->EnableDebugLayer();
    Com<IDXGIFactory6> factory; Com<IDXGIAdapter1> adapter; Com<ID3D12Device> device;
    require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))),"DXGI factory");
    for(UINT index=0;factory->EnumAdapterByGpuPreference(index,DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
        IID_PPV_ARGS(&adapter))!=DXGI_ERROR_NOT_FOUND;++index) {
        DXGI_ADAPTER_DESC1 description{}; require(SUCCEEDED(adapter->GetDesc1(&description)),"adapter description");
        if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) &&
            SUCCEEDED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device)))) {
            std::wcout<<L"Hardware adapter: "<<description.Description<<std::endl; break;
        }
        adapter.Reset();
    }
    require(device!=nullptr,"D3D12 hardware required");
    Com<ID3D12InfoQueue> messages; require(SUCCEEDED(device.As(&messages)),"debug info queue");
    D3D12_COMMAND_QUEUE_DESC description{}; Com<ID3D12CommandQueue> queue;
    require(SUCCEEDED(device->CreateCommandQueue(&description,IID_PPV_ARGS(&queue))),"direct command queue");
    run(device.Get(),queue.Get());
    for(UINT64 index=0;index<messages->GetNumStoredMessages();++index) {
        SIZE_T bytes=0; require(SUCCEEDED(messages->GetMessage(index,nullptr,&bytes)),"debug message size");
        std::vector<unsigned char> storage(bytes); auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        require(SUCCEEDED(messages->GetMessage(index,message,&bytes)),"debug message read");
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR || message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION) {
            std::cerr<<message->pDescription<<std::endl; require(false,"D3D12 debug error");
        }
    }
    std::cout<<"[PASS] D3D12 debug layer: no errors or corruption"<<std::endl;
    return 0;
}
