// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_uv_optics_probe.h"
#include "../firedodo_water_uv_depth_probe.h"
#include "../firedodo_water_uv_folded_frame.h"
#include "../firedodo_water_uv_load_frame.h"

#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_water_compare.h"
#include "../firedodo_native_water_terms.h"
#include "../firedodo_water_term_replay.h"
#include "../firedodo_native_water_sparse_readback.h"
#include "../firedodo_water_arithmetic_probe.h"
#include "../firedodo_water_reference_stage_probe.h"
#include "../firedodo_water_frame_stage_probe.h"
#include "../firedodo_water_neighborhood_probe.h"
#include "../firedodo_water_baseline_probe.h"
#include "firedodo_water_explicit_fixture.h"
#include "firedodo_water_color_shape_control.h"
#include "firedodo_water_light_product_source_control.h"
#ifdef FIREDODO_WATER_FRAGMENT_UV_COLOR_TEST
#include "firedodo_water_original_wave_uv_gpu_test.h"
#endif
#ifdef FIREDODO_WATER_ORIGINAL_VIEWPORT_TEST
#include "firedodo_water_original_viewport_gpu_test.h"
#endif
#if defined(FIREDODO_WATER_ORIGINAL_VIEWPORT_TEST) || defined(FIREDODO_WATER_DEPTH_UV_ONLY_TEST)
#include "firedodo_water_depth_uv_guard_gpu_test.h"
#endif
#ifdef FIREDODO_WATER_GUARD_FOLDED_FOCUSED_TEST
#include "firedodo_water_guard_candidate_gpu_test.h"
#ifdef FIREDODO_WATER_NORMAL_LITERAL_FOCUSED_TEST
#include "firedodo_water_normal_literal_gpu_test.h"
#endif
#endif
#ifdef FIREDODO_WATER_OUTPUT_SHAPE_TEST
#include "firedodo_water_output_shape_gpu_test.h"
#include "firedodo_water_gradient_gpu_test.h"
#include "firedodo_water_normal_sample_gpu_test.h"
#include "firedodo_water_shoreline_mad_gpu_test.h"
#include "firedodo_water_light_product_gpu_test.h"
#endif

#include <array>
#include <iostream>

namespace firedodo_native_test
{
inline void runWaterLiteralShadow(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    WaterFloatTextureUpload texture;
    std::vector<float> depth(16);
    for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x) depth[y*4+x]=(x+y)%2?.75f:.25f;
    require(SUCCEEDED(texture.create(device,4,4,depth,1)),"literal shadow checkerboard upload");
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> textures,samplers;
    D3D12_DESCRIPTOR_HEAP_DESC desc={}; desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors=10; desc.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    require(SUCCEEDED(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&textures))),"literal shadow SRV slots");
    auto handle=textures->GetCPUDescriptorHandleForHeapStart();
    handle.ptr+=9*device->GetDescriptorHandleIncrementSize(desc.Type);
    device->CreateShaderResourceView(texture.texture.Get(),&texture.srv,handle);
    desc.Type=D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER; desc.NumDescriptors=4;
    require(SUCCEEDED(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&samplers))),"literal shadow sampler slots");
    handle=samplers->GetCPUDescriptorHandleForHeapStart(); handle.ptr+=3*device->GetDescriptorHandleIncrementSize(desc.Type);
    D3D12_SAMPLER_DESC sampler={}; sampler.Filter=D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_LESS_EQUAL; sampler.MaxLOD=D3D12_FLOAT32_MAX;
    device->CreateSampler(&sampler,handle);
    WaterShadowSampleProbe probe; CloudCommandContext commands;
    require(SUCCEEDED(probe.create(device)) && SUCCEEDED(commands.create(device,queue)),"private literal shadow PSO and commands");
    std::vector<WaterShadowTapInputs> inputs(17);
    for(unsigned point=0;point<17;++point) for(unsigned tap=0;tap<16;++tap)
        inputs[point][tap]={(float(point%7)-1+.25f*(tap%4))/4,
            (float(point%6)-1+.25f*(tap/4))/4,tap==0?-.1f:tap==15?1.1f:.5f,1};
    const auto oracle=[&](const std::array<float,4>& input) {
        const float x=input[0]*4-.5f,y=input[1]*4-.5f;
        const int ix=int(std::floor(x)),iy=int(std::floor(y)); const float fx=x-ix,fy=y-iy;
        const auto compare=[&](int u,int v) {return input[2]<=depth[std::clamp(v,0,3)*4+std::clamp(u,0,3)]?1.f:0.f;};
        return (1-fy)*((1-fx)*compare(ix,iy)+fx*compare(ix+1,iy))+
            fy*((1-fx)*compare(ix,iy+1)+fx*compare(ix+1,iy+1));
    };
    bool fractional=false;
    for(unsigned repeat=0;repeat<2;++repeat) {
        require(SUCCEEDED(commands.ready()) && SUCCEEDED(commands.begin(probe.pipeline())),"literal comparison reuse starts only retired");
        if(repeat==0) require(texture.record(commands.list()),"literal checkerboard records once");
        require(probe.record(commands.list(),textures.Get(),samplers.Get(),inputs) &&
            SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"bounded 272 literal comparisons retire");
        for(unsigned point=0;point<17;++point) {
            WaterShadowTapSamples samples;
            require(SUCCEEDED(probe.copy(point,samples)),"all rows including padded row seventeen publish");
            for(unsigned tap=0;tap<16;++tap) {
                const float expected=oracle(inputs[point][tap]); fractional=fractional || (expected>0 && expected<1);
                require(std::abs(samples[tap][0]-expected)<1e-6f,"actual SampleCmp agrees with independent clamp/bilinear LESS_EQUAL oracle");
            }
        }
        WaterShadowTapSamples stale; for(auto& tap:stale) tap.fill(9);
        require(FAILED(probe.copy(17,stale)) && stale==WaterShadowTapSamples{},"out-of-range literal read clears output");
    }
    require(fractional,"checkerboard control exercises fractional hardware comparisons");
    std::array<std::vector<WaterShadowTapInputs>,4> rotationInputs;
    std::array<std::vector<WaterShadowTapSamples>,4> rotationResults;
    for(unsigned point=0;point<17;++point) {
        WaterShadowInputPacket gl{},native{};
        gl[0]={.37f+point*.013f,.47f+point*.007f,.5f,1}; gl[1]={0,0,.5f,0};
        gl[3]={1,0,.125f,.21f}; gl[4]={0,0,.5f,1}; native=gl;
        native[0][0]+=.037f; native[1][3]=1.5707963f; native[3][0]=0; native[3][1]=1;
        const WaterShadowInputPacket* receivers[]={&gl,&native,&native,&gl};
        const WaterShadowInputPacket* bases[]={&gl,&native,&gl,&native};
        for(unsigned mode=0;mode<4;++mode) {
            WaterShadowTapInputs packet{};
            require(makeWaterShadowRotationInputs(*receivers[mode],*bases[mode],packet),"four directional rotation-only reconstructed batches");
            for(unsigned tap=0;tap<16;++tap) {
                // Independent analytic 90-degree counterpart of the identity
                // baseline, including distinct X/Y filter radii.
                const auto& base=mode==2?rotationInputs[0].back():packet;
                if(mode==2) require(std::abs(packet[tap][0]-(base[tap][0]+.037f))<1e-7f && packet[tap][1]==base[tap][1],
                    "native-with-GL-basis translates receiver only, not depth/radius");
                require(packet[tap][2]==.5f && packet[tap][3]==1,"all four reconstructed batches retain reference depth");
            }
            rotationInputs[mode].push_back(packet);
        }
        for(unsigned tap=0;tap<16;++tap) {
            const auto& identity=rotationInputs[0].back()[tap]; const auto& turned=rotationInputs[3].back()[tap];
            const float x=gl[0][0]-(identity[1]-gl[0][1])/.21f*.125f;
            const float y=gl[0][1]+(identity[0]-gl[0][0])/.125f*.21f;
            require(std::abs(turned[0]-x)<2e-7f && std::abs(turned[1]-y)<2e-7f,
                "every quarter-turned disk point follows independent identity-coordinate oracle");
        }
    }
    for(unsigned mode=0;mode<4;++mode) {
        require(SUCCEEDED(commands.ready()) && SUCCEEDED(commands.begin(probe.pipeline())) &&
            probe.record(commands.list(),textures.Get(),samplers.Get(),rotationInputs[mode]) &&
            SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"four rotation-only literal passes retire independently");
        rotationResults[mode].resize(17);
        for(unsigned point=0;point<17;++point) {
            require(SUCCEEDED(probe.copy(point,rotationResults[mode][point])),"rotation batch readback survives padded rows");
            for(unsigned tap=0;tap<16;++tap) {
                // Unit-range bilinear comparisons change by at most one per
                // axis weight. Allow one 1/256 subtexel step on each axis;
                // unlike the earlier dyadic grid these Poisson UVs are not
                // exact filter-weight coordinates. Live baseline gates still
                // require matching actual GPU observations within 1e-6.
                require(std::abs(rotationResults[mode][point][tap][0]-oracle(rotationInputs[mode][point][tap]))<=2.f/256+1e-6f,
                    "rotated hardware comparison agrees with independent CPU bilinear oracle within fixed-point filter precision");
            }
        }
    }
    bool rotationChangesPcf=false;
    for(unsigned point=0;point<17;++point) {
        float glMean=0,swappedMean=0;
        for(unsigned tap=0;tap<16;++tap) { glMean+=rotationResults[0][point][tap][0]/16; swappedMean+=rotationResults[3][point][tap][0]/16; }
        rotationChangesPcf=rotationChangesPcf || std::abs(glMean-swappedMean)>.002f;
    }
    require(rotationChangesPcf,"asymmetric checkerboard negative control detects rotation-only PCF change");
    std::cout<<"[PASS] Shadow rotation isolation: four 17x16 batches, basis-only quarter-turn/receiver/depth/radius oracles and fractional hardware PCF negative control"<<std::endl;
    std::cout<<"[PASS] Literal shadow sampling: 17x16 rows, checkerboard bilinear/clamp/LESS_EQUAL CPU oracle, outside UV/depth and retired reuse"<<std::endl;
}
inline void runWaterRenderer(ID3D12Device* device,ID3D12CommandQueue* queue)
{
    using namespace firedodo_native;
    runWaterLiteralShadow(device,queue);
    {
        WaterReferenceBuffer constants;
        WaterReferenceDrawConstants packet{}; packet[60]=3.f;
        std::vector<WaterReferenceDrawConstants> packets(2,packet);
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))) &&
            SUCCEEDED(constants.update(device,packets)),"private reference CBV allocation");
        const auto first=constants.address(0),second=constants.address(1);
        require(first && second-first==512 && first%256==0 && !constants.address(2),
            "private reference CBVs have bounded per-draw 512-byte aligned slots");
        require(SUCCEEDED(constants.reserve(fence.Get(),1)) &&
            constants.update(device,std::vector<WaterReferenceDrawConstants>(1,packet))==E_PENDING &&
            constants.reserve(fence.Get(),2)==E_PENDING && constants.address(0)==first &&
            constants.address(1)==second,"pending reference constants cannot be overwritten or resized");
        require(SUCCEEDED(fence->Signal(1)) &&
            SUCCEEDED(constants.update(device,std::vector<WaterReferenceDrawConstants>(1,packet))) &&
            constants.address(0) && !constants.address(1) &&
            FAILED(constants.reserve(fence.Get(),1)),"retired reference constants permit bounded resize");
        packets[0][60]=std::numeric_limits<float>::quiet_NaN();
        require(FAILED(constants.update(device,packets)) && !constants.address(0) &&
            FAILED(constants.update(device,{})) &&
            SUCCEEDED(constants.update(device,std::vector<WaterReferenceDrawConstants>(1,packet))),
            "invalid reference uploads clear publication and permit retired recovery");
        std::cout<<"[PASS] Private water GL-reference CBV: aligned per-draw slots, pending overwrite/resize rejection, retirement and invalid-input recovery"<<std::endl;
    }
    {
        WaterUvGuardFrameBuffer buffer;
        WaterUvGuardFrame frame; frame.identity={1,2,3,4}; frame.width=5; frame.height=3;
        frame.words.resize(2);
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))) &&
            SUCCEEDED(buffer.update(device,frame)) && buffer.address(),"packed frame marker upload allocation");
        const auto address=buffer.address();
        require(SUCCEEDED(buffer.reserve(fence.Get(),1)) && buffer.update(device,frame)==E_PENDING &&
            buffer.reserve(fence.Get(),2)==E_PENDING && buffer.address()==address,
            "pending packed markers cannot overwrite/re-reserve even inactive");
        require(SUCCEEDED(fence->Signal(1)) && SUCCEEDED(buffer.update(device,frame)) &&
            FAILED(buffer.reserve(fence.Get(),1)),"retired packed marker owner can update without completed fence reuse");
        frame.words[0]=3;
        require(FAILED(buffer.update(device,frame)) && !buffer.address(),"invalid packed marker clears GPU address publication");
        frame.width=1; frame.height=1; frame.words={0};
        require(SUCCEEDED(buffer.update(device,frame)) && buffer.address(),"retired marker upload resizes and recovers");
        std::cout<<"[PASS] UV guard frame buffer: packed root SRV upload, pending overwrite/re-reserve rejection, retirement, invalid publication and bounded resize"<<std::endl;
    }
    std::array<WaterVertex,4> vertices{};
    vertices[0].position={-.5f,-.5f,.5f}; vertices[0].normal={0,0,1}; vertices[0].uv={0,1};
    vertices[1].position={-.5f, .5f,.5f}; vertices[1].normal={0,0,1}; vertices[1].uv={0,0};
    vertices[2].position={ .5f,-.5f,.5f}; vertices[2].normal={0,0,1}; vertices[2].uv={1,1};
    vertices[3].position={ .5f, .5f,.5f}; vertices[3].normal={0,0,1}; vertices[3].uv={1,0};
    const std::array<std::uint32_t,6> indices{{0,2,1,2,3,1}};
    std::array<SkyTextureSnapshot,2> textures{};
    const std::array<std::array<std::uint8_t,16>,2> texels{{
        {{255,128,255,255, 64,192,255,255, 192,64,255,255, 128,255,255,255}},
        {{32,160,255,255, 224,96,255,255, 96,224,255,255, 160,32,255,255}}}};
    for(unsigned index=0;index<2;++index)
    {
        auto& texture=textures[index]; texture.resource=801+index;
        texture.role=SkyTextureRole::Environment; texture.format=SkyTextureFormat::LinearRGBA8;
        texture.u=texture.v=SkyTextureWrap::Repeat; texture.filter=SkyTextureFilter::Point;
        texture.mips={{2,2,std::vector<std::uint8_t>(texels[index].begin(),texels[index].end())}};
        texture.revision=skyTextureContentRevision(texture);
    }
    WaterDrawSource draw; draw.resource=811; draw.revision=821; draw.vertices=vertices.data();
    draw.vertexCount=vertices.size(); draw.indices=indices.data(); draw.indexCount=indices.size();
    WaterParameters parameters; parameters.blendFactor=.35f; parameters.phaseTime=17.f;
    parameters.waveDirection1={{.7f,.3f}}; parameters.waveDirection2={{.2f,.8f}};
    parameters.refScale=.08f; parameters.fresnelScale=.4f; parameters.fresnelOffset=.1f;
    parameters.normalScale={{2.f,2.f,2.f}}; parameters.specular={{1.f,.8f,.6f}};
    parameters.blurMultiplier=.2f;
    WaterSnapshot source;
    require(source.capture({823,827,829,839},&draw,1,textures.data(),textures.size(),parameters)==WaterCheck::Ready,
        "water raster complete fixture");
    WaterFrameView view; view.width=view.height=16; WaterDrawMatrices matrices;
    for(unsigned diagonal=0;diagonal<4;++diagonal)
    { matrices.modelViewProjection[diagonal*5]=1.f; matrices.modelView[diagonal*5]=1.f; }
    matrices.normalTransform[0]=matrices.normalTransform[5]=matrices.normalTransform[10]=1.f;
    view.matrices.push_back(matrices);
    TerrainPipelineConfig config; config.layout=CloudTargetLayout::ViewerHDR;
    WaterRenderer renderer; std::string diagnostics;
    const HRESULT baseCreate=renderer.create(device,queue,config,source,&diagnostics);
    if(FAILED(baseCreate)) std::cerr<<"water renderer create hr=0x"<<std::hex
        <<baseCreate<<std::dec<<" diagnostics="<<diagnostics<<std::endl;
    require(SUCCEEDED(baseCreate),"water renderer creation");
    require(SUCCEEDED(renderer.record(source,view)),"water renderer record");
    std::array<CloudReadback,3> readbacks{}; CloudReadback depth;
    for(unsigned index=0;index<readbacks.size();++index)
        require(SUCCEEDED(readbacks[index].create(device,renderer.output(index),view.width,view.height)) &&
            SUCCEEDED(readbacks[index].record(renderer.readbackCommands(),renderer.output(index))),
            "water renderer MRT readback");
    require(SUCCEEDED(depth.create(device,renderer.depthOutput(),view.width,view.height)) &&
        SUCCEEDED(depth.record(renderer.readbackCommands(),renderer.depthOutput())),"water renderer depth readback");
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"water renderer submit");
    std::array<CloudReadbackStats,3> stats{}; CloudReadbackStats depthStats;
    for(unsigned index=0;index<stats.size();++index)
        require(SUCCEEDED(readbacks[index].inspect(stats[index])) && stats[index].finite,"finite water MRT");
    require(SUCCEEDED(depth.inspect(depthStats)) && depthStats.finite &&
        stats[0].nonzeroPixels>0 && stats[1].nonzeroPixels==0 &&
        stats[2].nonzeroPixels>0 && depthStats.nonzeroPixels>0,
        "water raster owns animated blended normals, indexed geometry and depth");
    std::cout<<"[PASS] Native water raster: indexed planes, animated blended normal maps and isolated MRT/depth"<<std::endl;

    std::vector<float> bottomWater,topWater;
    require(SUCCEEDED(readbacks[0].copyRgba32f(bottomWater,true)) &&
        SUCCEEDED(readbacks[0].copyRgba32f(topWater,false)),
        "water comparison retired float readback exports");
    {
        WaterGraphicsPipeline exact;
        require(SUCCEEDED(exact.create(device,config)),"vertex-output baseline PSO");
        const auto bytecode=exact.vertexBytecode(); auto* baseline=exact.pipeline(); auto* root=exact.root();
        require(bytecode.pShaderBytecode && SUCCEEDED(exact.createVertexOutput(device)) &&
            exact.vertexBytecode().pShaderBytecode==bytecode.pShaderBytecode &&
            exact.vertexBytecode().BytecodeLength==bytecode.BytecodeLength && exact.pipeline()==baseline && exact.root()==root,
            "stream-output companion retains exact baseline VS bytecode and original PSO/root");
        auto* companion=exact.vertexOutputPipeline();
        require(SUCCEEDED(exact.createVertexOutput(device)) && exact.vertexOutputPipeline()==companion,
            "stream-output companion is created once");
        std::vector<NativeWaterVertexOutput> captured(1);
        auto* retainedColor=renderer.output(0); auto* retainedDepth=renderer.depthOutput();
        require(FAILED(renderer.copyVertexOutput(captured)) && captured.empty(),"native vertex read fails closed before recording");
        for(unsigned repeat=0;repeat<2;++repeat) {
            require(SUCCEEDED(renderer.recordVertexOutput(source,view)),"native indexed SO records same snapshot");
            captured.resize(1);
            require(FAILED(renderer.copyVertexOutput(captured)) && captured.empty() &&
                FAILED(renderer.recordVertexOutput(source,view)),"unsubmitted SO cannot publish or overwrite recording");
            require(SUCCEEDED(renderer.submit()),"native SO submits");
            require(FAILED(renderer.copyVertexOutput(captured)) && captured.empty(),"submitted SO waits for explicit retirement");
            require(SUCCEEDED(renderer.wait(30000)) && SUCCEEDED(renderer.copyVertexOutput(captured)) && captured.size()==6,
                "counter and query admit exact indexed SO output");
            for(unsigned i=0;i<6;++i) {
                const auto& p=vertices[indices[i]].position;
                require(captured[i].clip==std::array<float,4>{p[0],p[1],p[2],1} &&
                    captured[i].reference==std::array<float,3>{p[0],p[1],.2f},
                    "independent identity clip/reference oracle and duplicate indexed vertex order");
                const auto waves=nativeWaterVertexWaveCoordinates(captured[i]);
                const std::array<double,6> expected{{double(p[0])*.04+parameters.waveDirection1[0]*double(parameters.phaseTime)*.055,
                    double(p[1])*.04+parameters.waveDirection1[1]*double(parameters.phaseTime)*.055,
                    double(p[0])*.45+parameters.waveDirection2[0]*double(parameters.phaseTime)*.13,
                    double(p[1])*.9+parameters.waveDirection2[1]*double(parameters.phaseTime)*.13,
                    double(p[0])*.1+parameters.waveDirection1[0]*double(parameters.phaseTime)*.1,
                    double(p[1])*.2+parameters.waveDirection1[1]*double(parameters.phaseTime)*.1}};
                for(unsigned c=0;c<6;++c) require(std::abs(waves[c]-expected[c])<.000002,
                    "retained native VS exports all three phased wave UVs in indexed order");
            }
        }
        std::vector<float> unchanged,oldDepth,newDepth;
        CloudCommandContext verify; CloudReadback freshColor,freshDepth;
        require(SUCCEEDED(verify.create(device,queue)) && SUCCEEDED(verify.begin()) &&
            SUCCEEDED(freshColor.create(device,retainedColor,view.width,view.height)) &&
            SUCCEEDED(freshDepth.create(device,retainedDepth,view.width,view.height)) &&
            SUCCEEDED(freshColor.record(verify.list(),retainedColor)) && SUCCEEDED(freshDepth.record(verify.list(),retainedDepth)) &&
            SUCCEEDED(verify.submit()) && SUCCEEDED(verify.wait(30000)) &&
            SUCCEEDED(freshColor.copyRgba32f(unchanged,true)) && unchanged==bottomWater &&
            SUCCEEDED(depth.copyRgba32f(oldDepth,true)) && SUCCEEDED(freshDepth.copyRgba32f(newDepth,true)) && oldDepth==newDepth,
            "fresh GPU copies prove no-raster SO leaves baseline target color and depth unchanged");
        require(SUCCEEDED(renderer.record(source,view)) && FAILED(renderer.copyVertexOutput(captured)) && captured.empty() &&
            SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"normal raster reuse invalidates prior SO publication");

        // 69,123 emitted indices, two draws with different MVPs. Odd primitive
        // count also exercises padded/aligned query offsets. Outputs outside
        // frustum and behind camera must survive because SO is pre-clipping.
        auto largeVertices=vertices; largeVertices[0].position={-8,-4,-2};
        largeVertices[3].position={8,4,2};
        std::vector<std::uint32_t> largeIndices(69120);
        for(unsigned i=0;i<largeIndices.size();++i) largeIndices[i]=indices[i%6];
        std::array<WaterDrawSource,2> draws{{draw,draw}};
        draws[0].vertices=largeVertices.data(); draws[0].indices=largeIndices.data(); draws[0].indexCount=largeIndices.size();
        draws[1].resource+=1; draws[1].vertices=largeVertices.data(); draws[1].indexCount=3;
        WaterSnapshot large;
        require(large.capture({823,827,829,841},draws.data(),2,textures.data(),textures.size(),parameters)==WaterCheck::Ready,
            "large multi-draw indexed SO fixture");
        WaterFrameView largeView=view; largeView.matrices.push_back(matrices);
        largeView.matrices[0].modelViewProjection={2,0,0,.25f, 0,4,0,-.5f, 0,0,.5f,.125f, 0,0,1,1};
        largeView.matrices[1].modelViewProjection={4,0,0,-.25f, 0,2,0,.5f, 0,0,1,.25f, 0,0,.5f,1};
        WaterRenderer largeRenderer;
        require(SUCCEEDED(largeRenderer.create(device,queue,config,large)) &&
            SUCCEEDED(largeRenderer.recordVertexOutput(large,largeView)) && SUCCEEDED(largeRenderer.submit()) &&
            SUCCEEDED(largeRenderer.wait(30000)) && SUCCEEDED(largeRenderer.copyVertexOutput(captured)) && captured.size()==69123,
            "large complete SO count, aligned trailer and both draw constant packets retire");
        for(std::size_t i=0;i<captured.size();++i) {
            const bool second=i>=69120;
            const auto& p=largeVertices[indices[(second?i-69120:i)%6]].position;
            const std::array<float,4> expected=second?
                std::array<float,4>{4*p[0]-.25f,2*p[1]+.5f,p[2]+.25f,.5f*p[2]+1}:
                std::array<float,4>{2*p[0]+.25f,4*p[1]-.5f,.5f*p[2]+.125f,p[2]+1};
            require(captured[i].clip==expected && captured[i].reference[0]==expected[0] &&
                captured[i].reference[1]==expected[1] &&
                std::abs(captured[i].reference[2]-(2*expected[2]-expected[3]+.2f))<1e-6f,
                "every native SO value matches independent varying-w/multi-draw oracle, including pre-clip vertices");
        }
        const auto bytes=captured.size()*sizeof(NativeWaterVertexOutput),primitives=captured.size()/3;
        require(validNativeWaterVertexOutput(captured,captured.size(),bytes,primitives,primitives) &&
            !validNativeWaterVertexOutput(captured,captured.size(),bytes-sizeof(NativeWaterVertexOutput),primitives,primitives) &&
            !validNativeWaterVertexOutput(captured,captured.size(),bytes,primitives-1,primitives) &&
            !validNativeWaterVertexOutput(captured,captured.size(),bytes,primitives,primitives+1) &&
            !validNativeWaterVertexOutput(captured,waterVertexProbeBound+3,bytes,primitives,primitives),
            "SO short-count, overflow/storage-needed and budget controls fail closed");
        captured[0].bigWave[0]=std::numeric_limits<float>::quiet_NaN();
        require(!validNativeWaterVertexOutput(captured,captured.size(),bytes,primitives,primitives),"nonfinite native big-wave SO values fail closed");
        captured[0].bigWave[0]=0; captured[0].littleWave[3]=std::numeric_limits<float>::infinity();
        require(!validNativeWaterVertexOutput(captured,captured.size(),bytes,primitives,primitives),"nonfinite native little-wave SO values fail closed");
        captured[0].littleWave[3]=0; captured[0].clip[0]=std::numeric_limits<float>::quiet_NaN();
        require(!validNativeWaterVertexOutput(captured,captured.size(),bytes,primitives,primitives),"nonfinite SO values fail closed");
        {
            NativeWaterVertexOutputBuffer overflow; WaterResourceSet resource; CloudCommandContext commands;
            require(FAILED(overflow.create(device,0)) && FAILED(overflow.create(device,4)) &&
                FAILED(overflow.create(device,waterVertexProbeBound+3)) && SUCCEEDED(overflow.create(device,3)),
                "SO allocation rejects empty, incomplete and over-budget counts");
            require(SUCCEEDED(resource.create(device,source)) && SUCCEEDED(commands.create(device,queue)) &&
                SUCCEEDED(commands.begin(exact.vertexOutputPipeline())),"overflow negative control uses private baseline SO");
            auto* list=commands.list(); list->SetGraphicsRootSignature(exact.vertexOutputRoot());
            require(resource.recordUploads(list),"overflow negative control uploads actual geometry");
            const auto constants=waterDrawConstants(matrices,parameters,16,16,0);
            list->SetGraphicsRoot32BitConstants(WaterGraphicsPipeline::constantRoot,60,constants.data(),0);
            list->SetGraphicsRootConstantBufferView(WaterGraphicsPipeline::lightingRoot,resource.lightingAddress());
            overflow.begin(list); list->DrawIndexedInstanced(6,1,0,0,0); overflow.end(list);
            require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"actual SO overflow retires safely");
            captured.resize(1);
            require(FAILED(overflow.copy(captured)) && captured.empty(),"actual storage-needed overflow fails closed despite filled buffer");
        }
        std::cout<<"[PASS] Native water vertex SO: exact retained VS, pre-clip indexed order, 69,123 multi-draw outputs, counters/query, retirement and unchanged raster"<<std::endl;
    }
    std::vector<float> comparisonBefore(bottomWater.size(),0.f);
    WaterColorComparison comparisonStats;
    require(compareWaterColor(comparisonBefore,bottomWater,bottomWater,view.width,
        view.height,.002f,comparisonStats) && comparisonStats.raw.mismatchedPixels==0 &&
        comparisonStats.nativeMissingPixels==0 && comparisonStats.interiorPixels>0,
        "water comparison measures exact retired bottom-row-first output");
    require(comparisonStats.worst.valid && comparisonStats.worst.maximumError==0 &&
        comparisonStats.histogram[0]==comparisonStats.changedPixels &&
        comparisonStats.interiorHistogram[0]==comparisonStats.interiorPixels,
        "retired GPU output localizes exact color to the zero-error histogram");
    require(compareWaterColor(comparisonBefore,bottomWater,topWater,view.width,
        view.height,.002f,comparisonStats) && comparisonStats.raw.mismatchedPixels>0,
        "water comparison vertical-flip negative control is detected");
    require(comparisonStats.worst.maximumError>0 && comparisonStats.worst.x<view.width &&
        comparisonStats.worst.y<view.height &&
        comparisonStats.worst.native[0]==topWater[(comparisonStats.worst.y*view.width+comparisonStats.worst.x)*4] &&
        comparisonStats.worst.production[0]==bottomWater[(comparisonStats.worst.y*view.width+comparisonStats.worst.x)*4],
        "wrong-origin GPU readback localization points to the exact mismatching pixel pair");
    std::cout<<"[PASS] Native water color comparison: retired FP16 export, bottom-row ordering and wrong-origin negative control"<<std::endl;

    {
        // Controlled geometric coverage error: move the same GPU fixture one
        // pixel right. This is not a production GL parity oracle.
        WaterFrameView shiftedView=view;
        shiftedView.matrices[0].modelViewProjection[3]=2.f/float(view.width);
        WaterRenderer shiftedRenderer; CloudReadback shiftedRead;
        require(SUCCEEDED(shiftedRenderer.create(device,queue,config,source,&diagnostics)) &&
            SUCCEEDED(shiftedRenderer.record(source,shiftedView)) &&
            SUCCEEDED(shiftedRead.create(device,shiftedRenderer.output(0),view.width,view.height)) &&
            SUCCEEDED(shiftedRead.record(shiftedRenderer.readbackCommands(),shiftedRenderer.output(0))) &&
            SUCCEEDED(shiftedRenderer.submit()) && SUCCEEDED(shiftedRenderer.wait(30000)),
            "water coverage shifted GPU fixture retirement");
        std::vector<float> shiftedColor;
        require(SUCCEEDED(shiftedRead.copyRgba32f(shiftedColor,true)) &&
            compareWaterColor(comparisonBefore,bottomWater,shiftedColor,view.width,
                view.height,.002f,comparisonStats) && comparisonStats.nativeMissingPixels==8 &&
            comparisonStats.coverage.nativePixels==64 &&
            comparisonStats.coverage.nativeUnchangedPixels==8 &&
            comparisonStats.coverage.missingNeighborCounts==std::array<std::uint64_t,3>{{8,0,0}} &&
            comparisonStats.coverage.missingRows==8 && comparisonStats.coverage.maximumMissingInRow==1 &&
            comparisonStats.coverage.maximumMissingRow==4 &&
            comparisonStats.coverage.minX==4 && comparisonStats.coverage.maxX==5 &&
            comparisonStats.coverage.minY==4 && comparisonStats.coverage.maxY==12 &&
            !comparisonStats.coverage.missingInteriorPixels &&
            !comparisonStats.coverage.missingViewportBorderPixels,
            "water coverage locates actual GPU raster shift without erasing missing pixels");
        unsigned representatives=0;
        for(const auto& region:comparisonStats.regions) if(region.worstMissing.pixel.valid) {
            const auto& point=region.worstMissing;
            require(point.pixel.x==4 && point.pixel.y>=4 && point.pixel.y<12 &&
                point.nearestDistance==1 && !(point.nativeMask&(1u<<12)) &&
                (point.nativeMask&(1u<<13)) && (point.changedMask&(1u<<12)),
                "water coverage GPU neighborhood distinguishes missing center from adjacent raster");
            ++representatives;
        }
        require(representatives==2,"water coverage GPU representatives are bounded by occupied regions");
        std::cout<<"[PASS] Native water coverage GPU control: one-pixel raster translation, exact bounds/rows, neighbor masks and unchanged-RGB ambiguity"<<std::endl;
    }

    const std::size_t pixels=std::size_t(view.width)*view.height;
    {
        // Independent live-resource sampler controls. Depth and mask are also
        // exported by the existing specular diagnostic MRT, avoiding a new PSO.
        WaterParameters samplerParameters=parameters;
        samplerParameters.fresnelScale=samplerParameters.fresnelOffset=0;
        WaterSnapshot samplerSource;
        require(samplerSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
            samplerParameters)==WaterCheck::Ready,"scene sampler raster source");
        std::vector<float> checkerColor(pixels*4),checkerDepth(pixels),checkerMask(pixels);
        for(std::size_t pixel=0;pixel<pixels;++pixel) {
            const float value=float((pixel%view.width+pixel/view.width)%2);
            for(unsigned c=0;c<3;++c) checkerColor[pixel*4+c]=value;
            checkerColor[pixel*4+3]=1; checkerDepth[pixel]=value; checkerMask[pixel]=value;
        }
        std::array<std::vector<float>,4> colors,speculars;
        std::array<std::uint64_t,4> normalHashes{};
        for(unsigned variant=0;variant<4;++variant) {
            WaterSceneSampling sampling; sampling.captured=true;
            if(variant) sampling.samplers[variant-1].filter=WaterSceneFilter::Point;
            WaterSceneInputSnapshot samplerScene;
            require(samplerScene.capture(source.identity().frame,source.identity().revision,
                view.width,view.height,checkerColor,checkerDepth,checkerMask,sampling)==WaterSceneCheck::Ready,
                "independent sampler scene fixture");
            WaterRenderer samplerRenderer;
            require(SUCCEEDED(samplerRenderer.create(device,queue,config,samplerSource,&diagnostics,
                &samplerScene,true)) && SUCCEEDED(samplerRenderer.record(samplerSource,view)),
                "independent scene sampler descriptor creation and raster");
            std::array<CloudReadback,3> reads;
            for(unsigned c=0;c<3;++c)
                require(SUCCEEDED(reads[c].create(device,samplerRenderer.output(c),view.width,view.height)) &&
                    SUCCEEDED(reads[c].record(samplerRenderer.readbackCommands(),samplerRenderer.output(c))),
                    "sampler raster readback");
            require(SUCCEEDED(samplerRenderer.submit()) && SUCCEEDED(samplerRenderer.wait(30000)) &&
                SUCCEEDED(reads[0].copyRgba32f(colors[variant],true)) &&
                SUCCEEDED(reads[1].copyRgba32f(speculars[variant],true)),"sampler raster retirement");
            CloudReadbackStats normal;
            require(SUCCEEDED(reads[2].inspect(normal)) && normal.finite,"sampler normals finite");
            normalHashes[variant]=normal.hash;
        }
        unsigned covered=0,colorChanged=0,depthChanged=0,maskChanged=0;
        for(std::size_t pixel=0;pixel<pixels;++pixel) if(colors[0][pixel*4+3]>0) {
            ++covered;
            const auto offset=pixel*4;
            require((colors[1][offset]==0 || colors[1][offset]==1) &&
                (speculars[2][offset]==0 || speculars[2][offset]==1) &&
                (speculars[3][offset+1]==0 || speculars[3][offset+1]==1),
                "point samplers select exact checkerboard texels for each scene role");
            colorChanged+=colors[1][offset]!=colors[0][offset];
            depthChanged+=speculars[2][offset]!=speculars[0][offset];
            maskChanged+=speculars[3][offset+1]!=speculars[0][offset+1];
        }
        require(covered>0 && colorChanged>0 && depthChanged>0 && maskChanged==0 &&
            colors[2]==colors[0] && speculars[1]==speculars[0] &&
            normalHashes[1]==normalHashes[0] && normalHashes[2]==normalHashes[0] &&
            normalHashes[3]==normalHashes[0],
            "scene color/depth filters route independently; exclusion point/linear agree at exact texel centers and normals remain unchanged");
        std::cout<<"[PASS] Native water scene samplers: color/depth point versus linear checkerboard controls, exclusion texel-center agreement and unchanged normal maps"<<std::endl;
    }
    std::vector<float> color(pixels*4),sceneDepth(pixels),exclusion(pixels);
    for(std::size_t pixel=0;pixel<pixels;++pixel)
    {
        color[pixel*4+0]=.1f+float(pixel%view.width)/float(view.width)*.6f;
        color[pixel*4+1]=.2f; color[pixel*4+2]=.4f; color[pixel*4+3]=1.f;
        sceneDepth[pixel]=.2f+float(pixel%7)*.1f;
        exclusion[pixel]=(pixel%5)==0?1.f:0.f;
    }
    WaterSceneInputSnapshot scene;
    require(scene.capture(source.identity().frame,source.identity().revision,view.width,view.height,
        std::move(color),std::move(sceneDepth),std::move(exclusion))==WaterSceneCheck::Ready,
        "water scene upload fixture");
    WaterRenderer sceneRenderer; diagnostics.clear();
    require(SUCCEEDED(sceneRenderer.create(device,queue,config,source,&diagnostics,&scene)),
        "water scene renderer creation");
    require(SUCCEEDED(sceneRenderer.record(source,view)),"water scene renderer record");
    std::array<CloudReadback,3> sceneReadbacks{};
    for(unsigned index=0;index<sceneReadbacks.size();++index)
        require(SUCCEEDED(sceneReadbacks[index].create(device,sceneRenderer.output(index),view.width,view.height)) &&
            SUCCEEDED(sceneReadbacks[index].record(sceneRenderer.readbackCommands(),sceneRenderer.output(index))),
            "water scene MRT readback");
    require(SUCCEEDED(sceneRenderer.submit()) && SUCCEEDED(sceneRenderer.wait(30000)),
        "water scene renderer submit");
    std::array<CloudReadbackStats,3> sceneStats{};
    for(unsigned index=0;index<sceneStats.size();++index)
        require(SUCCEEDED(sceneReadbacks[index].inspect(sceneStats[index])) && sceneStats[index].finite,
            "finite water scene MRT");
    require(sceneStats[0].nonzeroPixels>0 && sceneStats[0].hash!=stats[0].hash &&
        sceneStats[1].nonzeroPixels>0 && sceneStats[2].hash==stats[2].hash,
        "water scene pass samples color, depth and exclusion without perturbing geometry normals");
    std::cout<<"[PASS] Native water scene inputs: exact float color/depth/exclusion upload and sampling"<<std::endl;

    WaterRenderer opticsRenderer; diagnostics.clear();
    require(SUCCEEDED(opticsRenderer.create(device,queue,config,source,&diagnostics,&scene,true)),
        "water optics renderer creation");
    require(SUCCEEDED(opticsRenderer.record(source,view)),"water optics renderer record");
    std::array<CloudReadback,3> opticsReadbacks{};
    for(unsigned index=0;index<opticsReadbacks.size();++index)
        require(SUCCEEDED(opticsReadbacks[index].create(device,opticsRenderer.output(index),view.width,view.height)) &&
            SUCCEEDED(opticsReadbacks[index].record(opticsRenderer.readbackCommands(),opticsRenderer.output(index))),
            "water optics MRT readback");
    require(SUCCEEDED(opticsRenderer.submit()) && SUCCEEDED(opticsRenderer.wait(30000)),
        "water optics renderer submit");
    std::array<CloudReadbackStats,3> opticsStats{};
    for(unsigned index=0;index<opticsStats.size();++index)
        require(SUCCEEDED(opticsReadbacks[index].inspect(opticsStats[index])) && opticsStats[index].finite,
            "finite water optics MRT");
    require(opticsStats[0].nonzeroPixels>0 && opticsStats[0].hash!=sceneStats[0].hash &&
        opticsStats[1].nonzeroPixels>0 && opticsStats[1].hash!=sceneStats[1].hash &&
        opticsStats[2].hash==sceneStats[2].hash,
        "water optics applies distorted chromatic refraction and Fresnel without perturbing normals");
    std::cout<<"[PASS] Native water optics: production wave distortion, chromatic refraction and Fresnel factors"<<std::endl;

    TerrainLightingParameters lightingParameters;
    lightingParameters.lightDirection={{0.f,0.f,1.f}};
    lightingParameters.sunlight={{1.f,.8f,.6f}};
    lightingParameters.ambient={{.2f,.25f,.3f}};
    lightingParameters.lightNorm={{0.f,1.f,0.f}};
    lightingParameters.blueDensity={{.05f,.1f,.15f}};
    lightingParameters.hazeDensity=.1f; lightingParameters.densityMultiplier=.01f;
    lightingParameters.maxY=100.f; lightingParameters.skySunlightScale=1.5f;
    WaterReflectionPolicy policy;
    policy.enabled=true; policy.radianceAvailable=true; policy.irradianceAvailable=true;
    policy.level=3; policy.detail=1; policy.resolution=128; policy.configuredCapacity=256;
    policy.activeMaps=4; policy.maxProbeLod=6.f; policy.maxLocalLightAmbiance=8.f;
    WaterLightingSnapshot lighting;
    require(lighting.capture(source.identity().frame,source.identity().revision,
        lightingParameters,policy)==WaterLightingCheck::Ready,"water lighting fixture");
    WaterRenderer lightingRenderer; diagnostics.clear();
    require(SUCCEEDED(lightingRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting)),"water lighting renderer creation");
    require(SUCCEEDED(lightingRenderer.record(source,view)),"water lighting renderer record");
    std::array<CloudReadback,3> lightingReadbacks{};
    for(unsigned index=0;index<lightingReadbacks.size();++index)
        require(SUCCEEDED(lightingReadbacks[index].create(device,lightingRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(lightingReadbacks[index].record(
            lightingRenderer.readbackCommands(),lightingRenderer.output(index))),
            "water lighting MRT readback");
    require(SUCCEEDED(lightingRenderer.submit()) && SUCCEEDED(lightingRenderer.wait(30000)),
        "water lighting renderer submit");
    std::array<CloudReadbackStats,3> lightingStats{};
    for(unsigned index=0;index<lightingStats.size();++index)
        require(SUCCEEDED(lightingReadbacks[index].inspect(lightingStats[index])) &&
            lightingStats[index].finite,"finite water lighting MRT");
    require(lightingStats[0].nonzeroPixels>0 && lightingStats[0].hash!=opticsStats[0].hash &&
        lightingStats[1].hash!=opticsStats[1].hash &&
        lightingStats[2].hash==opticsStats[2].hash,
        "water lighting adds atmospheric direct light without perturbing geometry normals");
    WaterLightingSnapshot staleLighting;
    WaterRenderer staleRenderer;
    require(staleLighting.capture(source.identity().frame+1,source.identity().revision,
        lightingParameters,policy)==WaterLightingCheck::Ready &&
        FAILED(staleRenderer.create(device,queue,config,source,&diagnostics,
            &scene,true,&staleLighting)),"water lighting rejects stale frame identity");
    std::cout<<"[PASS] Native water lighting: owned atmospheric direct-light CBV, optics composition and stale rejection"<<std::endl;

    std::vector<WaterProbeMip> probeMips;
    WaterProbeMip probe0; probe0.width=2; probe0.height=2;
    probe0.rgba.resize(2*2*6*4);
    for(unsigned face=0;face<6;++face)
        for(unsigned pixel=0;pixel<4;++pixel)
        {
            const auto offset=(face*4+pixel)*4;
            probe0.rgba[offset+0]=.15f+.04f*face;
            probe0.rgba[offset+1]=.25f+.03f*pixel;
            probe0.rgba[offset+2]=.35f+.02f*face;
            probe0.rgba[offset+3]=1.f;
        }
    WaterProbeMip probe1; probe1.width=probe1.height=1;
    probe1.rgba.resize(6*4);
    for(unsigned face=0;face<6;++face)
    {
        probe1.rgba[face*4+0]=.4f+.02f*face; probe1.rgba[face*4+1]=.3f;
        probe1.rgba[face*4+2]=.2f; probe1.rgba[face*4+3]=1.f;
    }
    probeMips.push_back(std::move(probe0)); probeMips.push_back(std::move(probe1));
    WaterProbeSnapshot probe;
    require(probe.capture(source.identity().frame,source.identity().revision,991,1,
        std::move(probeMips))==WaterProbeCheck::Ready,"water default probe fixture");
    WaterRenderer probeRenderer; diagnostics.clear();
    require(SUCCEEDED(probeRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe)),"water default probe renderer creation");
    require(SUCCEEDED(probeRenderer.record(source,view)),"water default probe renderer record");
    std::array<CloudReadback,3> probeReadbacks{};
    for(unsigned index=0;index<probeReadbacks.size();++index)
        require(SUCCEEDED(probeReadbacks[index].create(device,probeRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(probeReadbacks[index].record(
            probeRenderer.readbackCommands(),probeRenderer.output(index))),
            "water default probe MRT readback");
    require(SUCCEEDED(probeRenderer.submit()) && SUCCEEDED(probeRenderer.wait(30000)),
        "water default probe renderer submit");
    std::array<CloudReadbackStats,3> probeStats{};
    for(unsigned index=0;index<probeStats.size();++index)
        require(SUCCEEDED(probeReadbacks[index].inspect(probeStats[index])) &&
            probeStats[index].finite,"finite water default probe MRT");
    require(probeStats[0].nonzeroPixels>0 && probeStats[0].hash!=lightingStats[0].hash &&
        probeStats[1].hash!=lightingStats[1].hash && probeStats[2].hash==lightingStats[2].hash,
        "water default radiance changes reflection evidence without perturbing geometry normals");
    WaterProbeSnapshot staleProbe; std::vector<WaterProbeMip> staleMips(1);
    staleMips[0].width=staleMips[0].height=1; staleMips[0].rgba.assign(6*4,.5f);
    WaterRenderer staleProbeRenderer;
    require(staleProbe.capture(source.identity().frame+1,source.identity().revision,992,1,
        std::move(staleMips))==WaterProbeCheck::Ready &&
        FAILED(staleProbeRenderer.create(device,queue,config,source,&diagnostics,
            &scene,true,&lighting,&staleProbe)),"water default probe rejects stale frame identity");
    std::cout<<"[PASS] Native water default probe: owned six-face mip upload, radiance sampling and stale rejection"<<std::endl;

    WaterProbeCubeElement localCube; localCube.cubeIndex=3;
    WaterProbeMip local0; local0.width=local0.height=2; local0.rgba.resize(2*2*6*4);
    for(unsigned face=0;face<6;++face)
        for(unsigned pixel=0;pixel<4;++pixel)
        {
            const auto offset=(face*4+pixel)*4;
            local0.rgba[offset+0]=1.5f+.1f*face;
            local0.rgba[offset+1]=.08f+.01f*pixel;
            local0.rgba[offset+2]=.03f; local0.rgba[offset+3]=1.f;
        }
    WaterProbeMip local1; local1.width=local1.height=1; local1.rgba.resize(6*4);
    for(unsigned face=0;face<6;++face)
    {
        local1.rgba[face*4+0]=1.2f; local1.rgba[face*4+1]=.1f+.01f*face;
        local1.rgba[face*4+2]=.04f; local1.rgba[face*4+3]=1.f;
    }
    localCube.mips.push_back(std::move(local0)); localCube.mips.push_back(std::move(local1));
    WaterProbeCubeElement selectedCube; selectedCube.cubeIndex=4;
    WaterProbeMip selected0; selected0.width=selected0.height=2;
    selected0.rgba.resize(2*2*6*4);
    for(unsigned face=0;face<6;++face)
        for(unsigned pixel=0;pixel<4;++pixel)
        {
            const auto offset=(face*4+pixel)*4;
            selected0.rgba[offset+0]=.04f; selected0.rgba[offset+1]=.12f+.01f*pixel;
            selected0.rgba[offset+2]=1.6f+.08f*face; selected0.rgba[offset+3]=1.f;
        }
    WaterProbeMip selected1; selected1.width=selected1.height=1;
    selected1.rgba.resize(6*4);
    for(unsigned face=0;face<6;++face)
    {
        selected1.rgba[face*4+0]=.03f; selected1.rgba[face*4+1]=.1f;
        selected1.rgba[face*4+2]=1.3f+.02f*face; selected1.rgba[face*4+3]=1.f;
    }
    selectedCube.mips.push_back(std::move(selected0));
    selectedCube.mips.push_back(std::move(selected1));
    WaterProbeArraySnapshot localProbes;
    require(localProbes.capture(source.identity().frame,source.identity().revision,993,8,
        {std::move(localCube),std::move(selectedCube)})==WaterProbeArrayCheck::Ready,
        "water local probe-array fixture");
    WaterRenderer localProbeRenderer; diagnostics.clear();
    require(SUCCEEDED(localProbeRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes)),"water local probe renderer creation");
    require(SUCCEEDED(localProbeRenderer.record(source,view)),"water local probe renderer record");
    std::array<CloudReadback,3> localProbeReadbacks{};
    for(unsigned index=0;index<localProbeReadbacks.size();++index)
        require(SUCCEEDED(localProbeReadbacks[index].create(device,localProbeRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(localProbeReadbacks[index].record(
            localProbeRenderer.readbackCommands(),localProbeRenderer.output(index))),
            "water local probe MRT readback");
    require(SUCCEEDED(localProbeRenderer.submit()) && SUCCEEDED(localProbeRenderer.wait(30000)),
        "water local probe renderer submit");
    std::array<CloudReadbackStats,3> localProbeStats{};
    for(unsigned index=0;index<localProbeStats.size();++index)
        require(SUCCEEDED(localProbeReadbacks[index].inspect(localProbeStats[index])) &&
            localProbeStats[index].finite,"finite water local probe MRT");
    require(localProbeStats[0].nonzeroPixels>0 &&
        localProbeStats[0].hash!=probeStats[0].hash &&
        localProbeStats[1].hash!=probeStats[1].hash &&
        localProbeStats[2].hash==probeStats[2].hash,
        "water local cube-array changes reflection evidence without perturbing geometry normals");
    WaterProbeCubeElement staleLocalCube; staleLocalCube.cubeIndex=1;
    WaterProbeMip staleLocalMip; staleLocalMip.width=staleLocalMip.height=1;
    staleLocalMip.rgba.assign(6*4,.25f); staleLocalCube.mips.push_back(std::move(staleLocalMip));
    WaterProbeArraySnapshot staleLocalProbes; WaterRenderer staleLocalRenderer;
    require(staleLocalProbes.capture(source.identity().frame+1,source.identity().revision,994,2,
        {std::move(staleLocalCube)})==WaterProbeArrayCheck::Ready &&
        FAILED(staleLocalRenderer.create(device,queue,config,source,&diagnostics,
            &scene,true,&lighting,&probe,&staleLocalProbes)),
        "water local probe-array rejects stale frame identity");
    std::cout<<"[PASS] Native water local probe: owned cube-array upload, first-active sampling and stale rejection"<<std::endl;

    std::vector<WaterProbeInfluence> selectionInfluences(2);
    selectionInfluences[0].sphere={0.f,0.f,0.f,1000.f};
    selectionInfluences[0].parameters={1.f,1.f,1.f,-1000.f};
    selectionInfluences[0].index={0,-1,0,0};
    selectionInfluences[1].sphere={2.f,0.f,0.f,4.f};
    selectionInfluences[1].parameters={1.f,1.f,1.f,-1000.f};
    selectionInfluences[1].index={4,-1,0,1};
    std::array<std::int32_t,WaterProbeVolumeSnapshot::bucketCount> selectionBuckets{};
    selectionBuckets.fill(1);
    WaterProbeVolumeSnapshot selectionVolume;
    require(selectionVolume.capture(source.identity().frame,source.identity().revision,995,8,
        std::move(selectionInfluences),selectionBuckets)==WaterProbeVolumeCheck::Ready,
        "water probe-selection volume fixture");
    WaterRenderer selectionRenderer; diagnostics.clear();
    require(SUCCEEDED(selectionRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume)),
        "water probe-selection renderer creation");
    require(SUCCEEDED(selectionRenderer.record(source,view)),"water probe-selection renderer record");
    std::array<CloudReadback,3> selectionReadbacks{};
    for(unsigned index=0;index<selectionReadbacks.size();++index)
        require(SUCCEEDED(selectionReadbacks[index].create(device,selectionRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(selectionReadbacks[index].record(
            selectionRenderer.readbackCommands(),selectionRenderer.output(index))),
            "water probe-selection MRT readback");
    require(SUCCEEDED(selectionRenderer.submit()) && SUCCEEDED(selectionRenderer.wait(30000)),
        "water probe-selection renderer submit");
    std::array<CloudReadbackStats,3> selectionStats{};
    for(unsigned index=0;index<selectionStats.size();++index)
        require(SUCCEEDED(selectionReadbacks[index].inspect(selectionStats[index])) &&
            selectionStats[index].finite,"finite water probe-selection MRT");
    require(selectionStats[0].nonzeroPixels>0 &&
        selectionStats[0].hash!=localProbeStats[0].hash &&
        selectionStats[1].hash!=localProbeStats[1].hash &&
        selectionStats[2].hash==localProbeStats[2].hash,
        "water spatial probe selection changes only reflection evidence");
    std::cout<<"[PASS] Native water probe selection: compact remap, volume buffer and per-pixel priority selection"<<std::endl;

    WaterRenderer parallaxRenderer; diagnostics.clear();
    require(SUCCEEDED(parallaxRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume,true)),
        "water probe-parallax renderer creation");
    require(SUCCEEDED(parallaxRenderer.record(source,view)),"water probe-parallax renderer record");
    std::array<CloudReadback,3> parallaxReadbacks{};
    for(unsigned index=0;index<parallaxReadbacks.size();++index)
        require(SUCCEEDED(parallaxReadbacks[index].create(device,parallaxRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(parallaxReadbacks[index].record(
            parallaxRenderer.readbackCommands(),parallaxRenderer.output(index))),
            "water probe-parallax MRT readback");
    require(SUCCEEDED(parallaxRenderer.submit()) && SUCCEEDED(parallaxRenderer.wait(30000)),
        "water probe-parallax renderer submit");
    std::array<CloudReadbackStats,3> parallaxStats{};
    for(unsigned index=0;index<parallaxStats.size();++index)
        require(SUCCEEDED(parallaxReadbacks[index].inspect(parallaxStats[index])) &&
            parallaxStats[index].finite,"finite water probe-parallax MRT");
    require(parallaxStats[0].nonzeroPixels>0 &&
        parallaxStats[0].hash!=selectionStats[0].hash &&
        parallaxStats[1].hash!=selectionStats[1].hash &&
        parallaxStats[2].hash==selectionStats[2].hash,
        "water probe parallax changes only reflection evidence");

    std::vector<WaterProbeCubeElement> irradianceCubes(3);
    irradianceCubes[0].cubeIndex=0; irradianceCubes[1].cubeIndex=3;
    irradianceCubes[2].cubeIndex=4;
    for(std::size_t cube=0;cube<irradianceCubes.size();++cube)
    {
        WaterProbeMip mip; mip.width=mip.height=4; mip.rgba.resize(4*4*6*4);
        for(unsigned face=0;face<6;++face)
            for(unsigned pixel=0;pixel<16;++pixel)
            {
                const auto offset=(face*16+pixel)*4;
                mip.rgba[offset+0]=.08f+float(cube)*.12f+float(face)*.01f;
                mip.rgba[offset+1]=.04f+float(pixel)*.003f;
                mip.rgba[offset+2]=.02f+float(cube)*.05f;
                mip.rgba[offset+3]=1.f;
            }
        irradianceCubes[cube].mips.push_back(std::move(mip));
    }
    WaterIrradianceArraySnapshot irradiance;
    require(irradiance.capture(source.identity().frame,source.identity().revision,997,7,
        std::move(irradianceCubes))==WaterIrradianceCheck::Ready,
        "water irradiance cube-array fixture with independent array capacity");
    WaterRenderer irradianceRenderer; diagnostics.clear();
    require(SUCCEEDED(irradianceRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance)),
        "water irradiance renderer creation");
    require(SUCCEEDED(irradianceRenderer.record(source,view)),"water irradiance renderer record");
    std::array<CloudReadback,3> irradianceReadbacks{};
    for(unsigned index=0;index<irradianceReadbacks.size();++index)
        require(SUCCEEDED(irradianceReadbacks[index].create(device,
            irradianceRenderer.output(index),view.width,view.height)) &&
            SUCCEEDED(irradianceReadbacks[index].record(
                irradianceRenderer.readbackCommands(),irradianceRenderer.output(index))),
            "water irradiance MRT readback");
    require(SUCCEEDED(irradianceRenderer.submit()) &&
        SUCCEEDED(irradianceRenderer.wait(30000)),"water irradiance renderer submit");
    std::array<CloudReadbackStats,3> irradianceStats{};
    for(unsigned index=0;index<irradianceStats.size();++index)
        require(SUCCEEDED(irradianceReadbacks[index].inspect(irradianceStats[index])) &&
            irradianceStats[index].finite,"finite water irradiance MRT");
    require(irradianceStats[0].hash==parallaxStats[0].hash &&
        irradianceStats[1].hash!=parallaxStats[1].hash &&
        irradianceStats[2].hash==parallaxStats[2].hash,
        "water irradiance preserves production metallic color and records only diagnostic evidence");
    std::cout<<"[PASS] Native water irradiance: owned compact cube-array upload, LOD-zero ambient mix and sphere parallax evidence"<<std::endl;

    // Exercise the full source identity range and deliberately move the selected
    // cube to the last compact slice. Unreferenced cubes must not affect shading.
    std::vector<WaterProbeCubeElement> fullLocalCubes,fullIrradianceCubes;
    fullLocalCubes.push_back(localProbes.cubes()[0]);
    for(std::uint32_t index=1;index<258;++index)
    {
        if(index==3 || index==4) continue;
        auto cube=localProbes.cubes()[0]; cube.cubeIndex=index;
        fullLocalCubes.push_back(std::move(cube));
    }
    fullLocalCubes.push_back(localProbes.cubes()[1]);
    fullIrradianceCubes.push_back(irradiance.cubes()[0]);
    for(const auto& local:fullLocalCubes)
    {
        auto cube=irradiance.cubes()[local.cubeIndex==4?2:1];
        cube.cubeIndex=local.cubeIndex;
        fullIrradianceCubes.push_back(std::move(cube));
    }
    WaterProbeArraySnapshot fullLocal;
    WaterIrradianceArraySnapshot fullIrradiance;
    WaterProbeVolumeSnapshot fullVolume;
    require(fullLocal.capture(source.identity().frame,source.identity().revision,998,258,
        std::move(fullLocalCubes))==WaterProbeArrayCheck::Ready &&
        fullLocal.cubes().size()==257 && fullLocal.cubes().back().cubeIndex==4 &&
        fullIrradiance.capture(source.identity().frame,source.identity().revision,999,258,
        std::move(fullIrradianceCubes))==WaterIrradianceCheck::Ready &&
        fullIrradiance.cubes().size()==258 && fullVolume.capture(source.identity().frame,
        source.identity().revision,1000,258,selectionVolume.influences(),selectionBuckets)==
        WaterProbeVolumeCheck::Ready,"water full-capacity probe-array fixture");
    WaterRenderer fullProbeRenderer; diagnostics.clear();
    require(SUCCEEDED(fullProbeRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&fullLocal,&fullVolume,true,&fullIrradiance)),
        "water full-capacity probe renderer creation");
    require(SUCCEEDED(fullProbeRenderer.record(source,view)),
        "water full-capacity probe renderer record");
    std::array<CloudReadback,3> fullProbeReadbacks{};
    for(unsigned index=0;index<fullProbeReadbacks.size();++index)
        require(SUCCEEDED(fullProbeReadbacks[index].create(device,
            fullProbeRenderer.output(index),view.width,view.height)) &&
            SUCCEEDED(fullProbeReadbacks[index].record(fullProbeRenderer.readbackCommands(),
                fullProbeRenderer.output(index))),"water full-capacity probe MRT readback");
    require(SUCCEEDED(fullProbeRenderer.submit()) && SUCCEEDED(fullProbeRenderer.wait(30000)),
        "water full-capacity probe renderer submit");
    for(unsigned index=0;index<fullProbeReadbacks.size();++index)
    {
        CloudReadbackStats fullProbeStats;
        require(SUCCEEDED(fullProbeReadbacks[index].inspect(fullProbeStats)) &&
            fullProbeStats.finite && fullProbeStats.hash==irradianceStats[index].hash,
            "water full-capacity last-slice probe remap preserves every MRT bit exactly");
    }
    std::cout<<"[PASS] Native water full probe capacity: 257 local/258 irradiance cubes, last-slice selection and bit-identical MRTs"<<std::endl;

    std::array<WaterShadowCascade,4> shadowCascades{};
    for(auto& cascade:shadowCascades)
    {
        cascade.width=cascade.height=8;
        cascade.depth.assign(8*8,0.f);
    }
    std::array<std::array<float,16>,4> shadowMatrices{};
    for(auto& matrix:shadowMatrices)
        for(unsigned diagonal=0;diagonal<4;++diagonal) matrix[diagonal*5]=1.f;
    std::array<float,16> shadowProjection{};
    for(unsigned diagonal=0;diagonal<4;++diagonal) shadowProjection[diagonal*5]=1.f;
    WaterShadowSnapshot shadow;
    require(shadow.capture(source.identity().frame,source.identity().revision,
        std::move(shadowCascades),shadowMatrices,{{8.f,32.f,96.f,256.f}},
        {{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{8.f,8.f}},0.f,0.f,true,false,false,
        1.f,shadowProjection,shadowProjection)==WaterShadowCheck::Ready,
        "water directional-shadow fixture");
    WaterRenderer shadowRenderer; diagnostics.clear();
    require(SUCCEEDED(shadowRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,&shadow)),
        "water shadow renderer creation");
    require(SUCCEEDED(shadowRenderer.record(source,view)),"water shadow renderer record");
    std::array<CloudReadback,3> shadowReadbacks{};
    for(unsigned index=0;index<shadowReadbacks.size();++index)
        require(SUCCEEDED(shadowReadbacks[index].create(device,shadowRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(shadowReadbacks[index].record(
                shadowRenderer.readbackCommands(),shadowRenderer.output(index))),
            "water shadow MRT readback");
    require(SUCCEEDED(shadowRenderer.submit()) && SUCCEEDED(shadowRenderer.wait(30000)),
        "water shadow renderer submit");
    std::array<CloudReadbackStats,3> shadowStats{};
    for(unsigned index=0;index<shadowStats.size();++index)
        require(SUCCEEDED(shadowReadbacks[index].inspect(shadowStats[index])) &&
            shadowStats[index].finite,"finite water shadow MRT");
    require(shadowStats[0].hash!=irradianceStats[0].hash &&
        shadowStats[1].hash!=irradianceStats[1].hash &&
        shadowStats[2].hash==irradianceStats[2].hash,
        "water cascaded shadow attenuates only production directional-light evidence");

    std::vector<float> contactColor(pixels*4,.2f),contactDepth(pixels,.795f),
        contactExclusion(pixels,0.f);
    for(std::size_t pixel=0;pixel<pixels;++pixel) contactColor[pixel*4+3]=1.f;
    WaterSceneInputSnapshot contactScene;
    require(contactScene.capture(source.identity().frame,source.identity().revision,
        view.width,view.height,std::move(contactColor),std::move(contactDepth),
        std::move(contactExclusion))==WaterSceneCheck::Ready,
        "water contact-shadow scene-depth fixture");
    WaterFrameView contactView=view;
    contactView.matrices[0].modelView[11]=-1.f;
    std::array<float,16> contactProjection{};
    const float projectionA=-1.02020202f,projectionB=-.202020202f;
    contactProjection[0]=contactProjection[5]=1.f;
    contactProjection[10]=projectionA; contactProjection[11]=projectionB;
    contactProjection[14]=-1.f;
    std::array<float,16> contactInverseProjection{};
    contactInverseProjection[0]=contactInverseProjection[5]=1.f;
    contactInverseProjection[11]=-1.f;
    contactInverseProjection[14]=1.f/projectionB;
    contactInverseProjection[15]=projectionA/projectionB;
    shadowCascades={};
    for(auto& cascade:shadowCascades)
    {
        cascade.width=cascade.height=8; cascade.depth.assign(8*8,0.f);
    }
    WaterShadowSnapshot contactShadow;
    require(contactShadow.capture(source.identity().frame,source.identity().revision,
        std::move(shadowCascades),shadowMatrices,{{8.f,32.f,96.f,256.f}},
        {{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{8.f,8.f}},0.f,0.f,true,true,false,
        1.f,contactProjection,contactInverseProjection)==WaterShadowCheck::Ready,
        "water contact-shadow projection and inverse-projection fixture");
    const auto runContact=[&](bool enabled,std::array<CloudReadbackStats,3>& output) {
        WaterRenderer renderer; std::string contactDiagnostics;
        require(SUCCEEDED(renderer.create(device,queue,config,source,&contactDiagnostics,
            &contactScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,
            &irradiance,&contactShadow,enabled)),"water contact-shadow renderer creation");
        require(SUCCEEDED(renderer.record(source,contactView)),
            "water contact-shadow renderer record");
        std::array<CloudReadback,3> reads{};
        for(unsigned index=0;index<reads.size();++index)
            require(SUCCEEDED(reads[index].create(device,renderer.output(index),view.width,
                view.height)) && SUCCEEDED(reads[index].record(renderer.readbackCommands(),
                renderer.output(index))),"water contact-shadow MRT readback");
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),
            "water contact-shadow renderer submit");
        for(unsigned index=0;index<output.size();++index)
            require(SUCCEEDED(reads[index].inspect(output[index])) && output[index].finite,
                "finite water contact-shadow MRT");
    };
    std::array<CloudReadbackStats,3> contactControlStats{},contactStats{};
    runContact(false,contactControlStats); runContact(true,contactStats);
    require(contactStats[0].hash!=contactControlStats[0].hash &&
        contactStats[1].hash!=contactControlStats[1].hash &&
        contactStats[2].hash==contactControlStats[2].hash,
        "water contact ray march attenuates only production directional-light evidence");
    WaterRenderer disabledContactRenderer;
    require(FAILED(disabledContactRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,&shadow,
        true)),"water contact-shadow mode requires captured production enablement");
    std::cout<<"[PASS] Native water contact shadow: exact projection reconstruction, owned scene-depth ray march, dither and enablement gate"<<std::endl;

    WaterParameters productionParameters=parameters;
    productionParameters.productionOptics=true; productionParameters.pbrFresnel=true;
    productionParameters.eye={{2.f,-3.f,4.f}};
    WaterSnapshot productionSource;
    require(productionSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
        productionParameters)==WaterCheck::Ready,"production optics owned source");
    WaterRenderer missingProjection;
    require(FAILED(missingProjection.create(device,queue,config,productionSource,&diagnostics,
        &scene,true)),"production optics fails closed without owned inverse projection");
    WaterRenderer productionRenderer;
    std::vector<float> productionSceneColor(pixels*4,1.f);
    for(std::size_t pixel=0;pixel<pixels;++pixel) {
        productionSceneColor[pixel*4]=2.f; productionSceneColor[pixel*4+1]=.2f;
        productionSceneColor[pixel*4+2]=-.1f; }
    WaterSceneInputSnapshot productionScene;
    require(productionScene.capture(source.identity().frame,source.identity().revision,
        view.width,view.height,std::move(productionSceneColor),std::vector<float>(pixels,.795f),
        std::vector<float>(pixels,0.f))==WaterSceneCheck::Ready,
        "production optics HDR refraction and zero-mask fixture");
    require(SUCCEEDED(productionRenderer.create(device,queue,config,productionSource,&diagnostics,
        &productionScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,
        &contactShadow,false,false,WaterColorOutput::DiagnosticFade)),
        "production optics full renderer creation");
    require(FAILED(productionRenderer.record(source,contactView)) &&
        SUCCEEDED(productionRenderer.record(productionSource,contactView)),
        "production optics cannot record a source with a different optics gate");
    std::array<CloudReadback,3> productionReads{};
    for(unsigned index=0;index<productionReads.size();++index)
        require(SUCCEEDED(productionReads[index].create(device,productionRenderer.output(index),
            view.width,view.height)) && SUCCEEDED(productionReads[index].record(
            productionRenderer.readbackCommands(),productionRenderer.output(index))),
            "production optics raster readback");
    require(SUCCEEDED(productionRenderer.submit()) && SUCCEEDED(productionRenderer.wait(30000)),
        "production optics raster retirement");
    // Independent geometric oracle: the identity-MVP half-screen quad maps
    // [-.5,+.5]^2 to [4,12)^2 in this 16x16 fixture. Optical fade alpha is not
    // a coverage marker: zero mask deliberately makes DiagnosticFade alpha0.
    const auto productionFixtureCovered=[&](std::size_t pixel) {
        const auto x=unsigned(pixel%view.width),y=unsigned(pixel/view.width);
        return x>=view.width/4 && x<view.width*3/4 &&
            y>=view.height/4 && y<view.height*3/4;
    };
    std::vector<float> productionColor,productionNormalValues;
    require(SUCCEEDED(productionReads[0].copyRgba32f(productionColor,true)) &&
        SUCCEEDED(productionReads[2].copyRgba32f(productionNormalValues,true)),
        "production optics color and independent normal coverage export");
    const auto productionOracle=[&](const std::vector<float>& color,
        const std::vector<float>& normals) {
        if(color.size()!=pixels*4 || normals.size()!=pixels*4) return false;
        for(std::size_t pixel=0;pixel<pixels;++pixel) {
            const auto offset=pixel*4; const bool covered=productionFixtureCovered(pixel);
            for(unsigned channel=0;channel<4;++channel)
                if(!std::isfinite(color[offset+channel]) ||
                    !std::isfinite(normals[offset+channel])) return false;
            if((normals[offset+3]>0.f)!=covered || color[offset+3]!=0.f) return false;
            // The normal target is UNorm16: allow at most one target-code step.
            if(covered && std::abs(normals[offset+3]-.34f)>1.f/65535.f) return false;
            const std::array<float,3> expected=covered?
                std::array<float,3>{{1.f,.2f,0.f}}:std::array<float,3>{{0,0,0}};
            for(unsigned channel=0;channel<3;++channel)
                if(std::abs(color[offset+channel]-expected[channel])>=.0002f) return false;
        }
        return true;
    };
    require(productionOracle(productionColor,productionNormalValues),
        "zero-mask DiagnosticFade preserves zero alpha and clamped RGB over independent raster coverage");
    const std::size_t productionInterior=((view.height/2)*view.width+view.width/2)*4;
    auto wrongProductionRGB=productionColor; wrongProductionRGB[productionInterior+1]+=.01f;
    require(!productionOracle(wrongProductionRGB,productionNormalValues),
        "production RGB oracle rejects an actual-readback color mutation");
    auto wrongProductionAlpha=productionColor; wrongProductionAlpha[productionInterior+3]=1.f;
    require(!productionOracle(wrongProductionAlpha,productionNormalValues),
        "DiagnosticFade oracle rejects raster-marker alpha in the optical output");
    auto missingProductionCoverage=productionNormalValues; missingProductionCoverage[productionInterior+3]=0.f;
    require(!productionOracle(productionColor,missingProductionCoverage),
        "production raster oracle rejects a missing interior coverage marker");
    auto extraProductionCoverage=productionNormalValues; extraProductionCoverage[3]=.34f;
    require(!productionOracle(productionColor,extraProductionCoverage),
        "production raster oracle rejects unexpected coverage outside the known quad");
    std::size_t productionPixels=0;
    for(std::size_t pixel=0;pixel<pixels;++pixel)
        productionPixels+=productionNormalValues[pixel*4+3]>0.f;
    CloudReadbackStats productionNormals;
    require(productionPixels==64 && SUCCEEDED(productionReads[2].inspect(productionNormals)) &&
        productionNormals.finite && productionNormals.hash!=contactControlStats[2].hash,
        "production wave warp and normal basis reach raster output");
    std::cout<<"[PASS] Production water optics raster: full owned inputs, zero-mask refraction and HDR clamp oracle, wave/basis negative control and projection/gate rejection"<<std::endl;

    {
        WaterParameters wrapParameters=productionParameters;
        wrapParameters.refScale=wrapParameters.fresnelScale=wrapParameters.fresnelOffset=0;
        wrapParameters.pbrFresnel=false;
        WaterSnapshot wrapSource;
        require(wrapSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
            wrapParameters)==WaterCheck::Ready,"water address-mode fixture");
        std::vector<float> gradient(pixels*4,0);
        for(unsigned y=0;y<view.height;++y) for(unsigned x=0;x<view.width;++x) {
            const auto offset=(y*view.width+x)*4;
            gradient[offset]=float(x)/16; gradient[offset+1]=float(y)/16; gradient[offset+3]=1;
        }
        const WaterSceneAddress modes[]={WaterSceneAddress::Clamp,WaterSceneAddress::Repeat,WaterSceneAddress::Mirror};
        for(auto mode:modes) {
            WaterSceneSampling sampling; sampling.captured=true;
            sampling.samplers[0]={WaterSceneFilter::Point,mode,mode};
            WaterSceneInputSnapshot wrapScene;
            require(wrapScene.capture(source.identity().frame,source.identity().revision,view.width,view.height,
                gradient,std::vector<float>(pixels,.795f),std::vector<float>(pixels,0),sampling)==WaterSceneCheck::Ready,
                "water owned color address state");
            TerrainPipelineConfig wrapConfig; wrapConfig.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
            WaterRenderer wrapRenderer; CloudReadback read;
            require(SUCCEEDED(wrapRenderer.create(device,queue,wrapConfig,wrapSource,&diagnostics,
                &wrapScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,&contactShadow,
                false,false,WaterColorOutput::RasterCoverage)) &&
                SUCCEEDED(wrapRenderer.record(wrapSource,contactView)) &&
                SUCCEEDED(read.create(device,wrapRenderer.output(0),view.width,view.height)) &&
                SUCCEEDED(read.record(wrapRenderer.readbackCommands(),wrapRenderer.output(0))) &&
                SUCCEEDED(wrapRenderer.submit()) && SUCCEEDED(wrapRenderer.wait(30000)),"water address GPU retirement");
            std::vector<float> result; require(SUCCEEDED(read.copyRgba32f(result,true)),"address output export");
            unsigned checked=0;
            // Independent oracle: identity clip z=.5,w=1 yields GL ref z=.2;
            // therefore UV=5*(pixel+.5)/16-2 and floor(UV*16)=5*pixel-30.
            const auto index=[&](int pixel) {
                int sample=5*pixel-30;
                if(mode==WaterSceneAddress::Clamp) return std::clamp(sample,0,15);
                const int period=mode==WaterSceneAddress::Repeat?16:32;
                sample=(sample%period+period)%period;
                return mode==WaterSceneAddress::Mirror && sample>=16?31-sample:sample;
            };
            for(unsigned y=0;y<view.height;++y) for(unsigned x=0;x<view.width;++x) {
                const auto offset=(y*view.width+x)*4;
                const bool covered=productionFixtureCovered(std::size_t(y)*view.width+x);
                require((result[offset+3]>0.f)==covered && result[offset+3]==(covered?1.f:0.f),
                    "address RasterCoverage matches independent quad geometry and actual GPU alpha");
                if(!covered) continue;
                ++checked;
                require(result[offset]==float(index(int(x)))/16 && result[offset+1]==float(index(int(y)))/16,
                    "production refraction honors point clamp/repeat/mirror at negative and beyond-one UVs");
            }
            require(checked==64,"address controls retain exact water coverage");
        }
        std::cout<<"[PASS] Native water scene address modes: three point-sampled production refraction rasters, negative/beyond-one UVs and independent integer wrap oracles"<<std::endl;
    }

    // Same shader, scene and geometry: only target-zero precision changes.
    // Values below are independent representable-output oracles, not generated
    // by the decoder being tested. Red/blue also retain the shader's final clamp.
    WaterSceneInputSnapshot precisionScene;
    WaterSceneSampling precisionSampling; precisionSampling.captured=true;
    std::vector<float> precisionInput(pixels*4,1.f);
    for(std::size_t pixel=0;pixel<pixels;++pixel) {
        precisionInput[pixel*4]=2.f; precisionInput[pixel*4+1]=.2013f;
        precisionInput[pixel*4+2]=-.1f;
    }
    require(precisionScene.capture(source.identity().frame,source.identity().revision,
        view.width,view.height,std::move(precisionInput),std::vector<float>(pixels,.795f),
        std::vector<float>(pixels,0.f),precisionSampling)==WaterSceneCheck::Ready,"precision scene fixture");
    std::array<std::vector<float>,3> precisionOutputs;
    const WaterColorPrecision precisions[]={WaterColorPrecision::UNorm8,
        WaterColorPrecision::Float16,WaterColorPrecision::Float32};
    const float expectedGreen[]={51.f/255.f,.2012939453125f,.2013f};
    TerrainTargetSet precisionTargets;
    for(unsigned variant=0;variant<3;++variant)
    {
        TerrainPipelineConfig precisionConfig;
        precisionConfig.colorFormat=waterColorFormat(precisions[variant]);
        require(precisionConfig.valid() && precisionConfig.format(1)==DXGI_FORMAT_R8G8B8A8_UNORM &&
            precisionConfig.format(2)==DXGI_FORMAT_R16G16B16A16_UNORM,
            "comparison precision changes only target zero");
        require(SUCCEEDED(precisionTargets.prepare(device,precisionConfig,view.width,view.height)) &&
            precisionTargets.generations()==variant+1 &&
            precisionTargets.resource(0)->GetDesc().Format==precisionConfig.format(0),
            "same-extent target precision change invalidates cached allocation");
        require(SUCCEEDED(precisionTargets.prepare(device,precisionConfig,view.width,view.height)) &&
            precisionTargets.generations()==variant+1,"unchanged precision reuses allocation");
        WaterParameters precisionParameters=productionParameters;
        precisionParameters.comparisonColorPrecision=precisions[variant];
        WaterSnapshot precisionSource;
        require(precisionSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
            precisionParameters)==WaterCheck::Ready,"comparison owns target precision");
        TerrainPipelineConfig wrongConfig=precisionConfig;
        wrongConfig.colorFormat=variant==0?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
        WaterRenderer wrongPrecision;
        require(FAILED(wrongPrecision.create(device,queue,wrongConfig,precisionSource,&diagnostics,
            &precisionScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,
            &contactShadow)),"water renderer rejects mismatched output precision");
        WaterRenderer precisionRenderer;
        WaterRenderer missingSampling;
        require(FAILED(missingSampling.create(device,queue,precisionConfig,precisionSource,&diagnostics,
            &productionScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,
            &contactShadow)),"production comparison rejects unobserved scene sampling");
        require(SUCCEEDED(precisionRenderer.create(device,queue,precisionConfig,precisionSource,&diagnostics,
            &precisionScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,
            &contactShadow,false,false,WaterColorOutput::RasterCoverage)),
            "precision-matched raster-coverage water renderer create");
        require(FAILED(precisionRenderer.record(productionSource,contactView)) &&
            SUCCEEDED(precisionRenderer.record(precisionSource,contactView)),
            "captured output precision remains immutable at recording");
        CloudReadback precisionRead;
        require(precisionRenderer.output(0)->GetDesc().Format==precisionConfig.format(0) &&
            SUCCEEDED(precisionRead.create(device,precisionRenderer.output(0),view.width,view.height)) &&
            SUCCEEDED(precisionRead.record(precisionRenderer.readbackCommands(),precisionRenderer.output(0))) &&
            SUCCEEDED(precisionRenderer.submit()) && SUCCEEDED(precisionRenderer.wait(30000)) &&
            SUCCEEDED(precisionRead.copyRgba32f(precisionOutputs[variant],true)),"typed precision readback");
        std::vector<float> expected(precisionOutputs[variant].size(),0.f);
        std::size_t covered=0;
        for(std::size_t pixel=0;pixel<pixels;++pixel) {
            const auto offset=pixel*4; const bool geometricCoverage=productionFixtureCovered(pixel);
            require((precisionOutputs[variant][offset+3]>0.f)==geometricCoverage &&
                precisionOutputs[variant][offset+3]==(geometricCoverage?1.f:0.f),
                "typed RasterCoverage matches independent quad geometry and actual GPU alpha");
            if(!geometricCoverage) continue;
            ++covered; expected[offset]=expected[offset+3]=1.f;
            expected[offset+1]=expectedGreen[variant];
        }
        WaterColorComparison exact;
        require(covered==64 && compareWaterColor(std::vector<float>(expected.size(),0.f),expected,
            precisionOutputs[variant],view.width,view.height,1e-7f,exact) &&
            exact.changedPixels==64 && exact.coverage.nativePixels==64 &&
            exact.raw.mismatchedPixels==0 && exact.nativeMissingPixels==0,
            "RGBA8/FP16/FP32 raster output matches independent rounding oracle");

        // The comparator's alpha is geometric coverage. Test the distinct
        // diagnostic contract on a second actual GPU pass, without synthesizing
        // alpha on the CPU: only alpha changes, with identical typed RGB.
        WaterRenderer precisionDiagnosticRenderer; CloudReadback precisionDiagnosticRead;
        require(SUCCEEDED(precisionDiagnosticRenderer.create(device,queue,precisionConfig,precisionSource,
            &diagnostics,&precisionScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,
            &irradiance,&contactShadow,false,false,WaterColorOutput::DiagnosticFade)) &&
            SUCCEEDED(precisionDiagnosticRenderer.record(precisionSource,contactView)) &&
            SUCCEEDED(precisionDiagnosticRead.create(device,precisionDiagnosticRenderer.output(0),view.width,view.height)) &&
            SUCCEEDED(precisionDiagnosticRead.record(precisionDiagnosticRenderer.readbackCommands(),precisionDiagnosticRenderer.output(0))) &&
            SUCCEEDED(precisionDiagnosticRenderer.submit()) && SUCCEEDED(precisionDiagnosticRenderer.wait(30000)),
            "typed DiagnosticFade GPU counterpart retires independently");
        std::vector<float> precisionDiagnostic;
        require(SUCCEEDED(precisionDiagnosticRead.copyRgba32f(precisionDiagnostic,true)) &&
            precisionDiagnostic.size()==precisionOutputs[variant].size(),"typed DiagnosticFade readback export");
        for(std::size_t pixel=0;pixel<pixels;++pixel) {
            const auto offset=pixel*4;
            require(precisionDiagnostic[offset+3]==0.f,"zero-mask DiagnosticFade keeps optical alpha zero for every precision");
            for(unsigned channel=0;channel<3;++channel)
                require(precisionDiagnostic[offset+channel]==precisionOutputs[variant][offset+channel],
                    "actual coverage policy changes no typed RGB values");
        }

        auto wrongPrecisionRGB=precisionOutputs[variant];
        wrongPrecisionRGB[productionInterior+1]+=.01f;
        WaterColorComparison badRGB;
        require(compareWaterColor(std::vector<float>(expected.size(),0.f),expected,wrongPrecisionRGB,
            view.width,view.height,1e-7f,badRGB) && badRGB.raw.mismatchedPixels>0,
            "typed rounding oracle rejects an actual-readback RGB mutation");
        auto wrongPrecisionCoverage=precisionOutputs[variant]; wrongPrecisionCoverage[productionInterior+3]=0.f;
        WaterColorComparison badCoverage;
        require(compareWaterColor(std::vector<float>(expected.size(),0.f),expected,wrongPrecisionCoverage,
            view.width,view.height,1e-7f,badCoverage) && badCoverage.nativeMissingPixels>0 && badCoverage.raw.mismatchedPixels>0,
            "typed comparison retains missing-coverage failures");
    }
    WaterColorComparison unormNoise,halfNoise;
    const std::vector<float> precisionBefore(precisionOutputs[2].size(),0.f);
    require(compareWaterColor(precisionBefore,precisionOutputs[2],precisionOutputs[0],view.width,
        view.height,.0001f,unormNoise) && unormNoise.raw.mismatchedPixels>0 &&
        compareWaterColor(precisionBefore,precisionOutputs[2],precisionOutputs[1],view.width,
        view.height,.0001f,halfNoise) && halfNoise.raw.mismatchedPixels==0 &&
        halfNoise.raw.meanAbsoluteError<unormNoise.raw.meanAbsoluteError,
        "precision-matched FP16 removes the controlled 8-bit quantization floor");
    TerrainPipelineConfig unsupportedPrecision;
    unsupportedPrecision.colorFormat=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    require(!unsupportedPrecision.valid(),"precision override rejects encoded sRGB");
    std::cout<<"[PASS] Native water precision: RGBA8/FP16/FP32 rounding oracles, format-only target invalidation, immutable gate, quantization negative control"<<std::endl;

    WaterAtmosphereParameters productionAtmosphere; productionAtmosphere.distanceMultiplier=1.5f;
    WaterLightingSnapshot productionLighting;
    require(productionLighting.capture(source.identity().frame,source.identity().revision,
        lightingParameters,policy,nullptr,&productionAtmosphere)==WaterLightingCheck::Ready,
        "production direct-light owned atmosphere fixture");
    WaterParameters directParameters=productionParameters;
    directParameters.productionLighting=true; directParameters.lightDirection={{0,0,1}};
    WaterSnapshot directSource;
    require(directSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
        directParameters)==WaterCheck::Ready,"production direct-light source");
    WaterRenderer missingAtmosphere;
    require(FAILED(missingAtmosphere.create(device,queue,config,directSource,&diagnostics,
        &productionScene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,
        &contactShadow)),"production direct light rejects diagnostic-only atmosphere packet");
    WaterSceneInputSnapshot directScene;
    std::vector<float> directColor(pixels*4,.2f);
    for(std::size_t pixel=0;pixel<pixels;++pixel) directColor[pixel*4+3]=1.f;
    require(directScene.capture(source.identity().frame,source.identity().revision,
        view.width,view.height,std::move(directColor),std::vector<float>(pixels,.795f),
        std::vector<float>(pixels,1.f))==WaterSceneCheck::Ready,"full-mask production lighting scene");
    std::array<std::uint64_t,2> directHashes{};
    for(unsigned variant=0;variant<2;++variant) {
        const auto& rasterSource=variant==0?productionSource:directSource;
        WaterRenderer directRenderer;
        require(SUCCEEDED(directRenderer.create(device,queue,config,rasterSource,&diagnostics,
            &directScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
            &irradiance,&contactShadow)),"production direct renderer creation");
        if(variant==1) require(FAILED(directRenderer.record(productionSource,contactView)),
            "production lighting gate immutable after resource creation");
        require(SUCCEEDED(directRenderer.record(rasterSource,contactView)),"production direct raster record");
        std::array<CloudReadback,3> reads{};
        for(unsigned target=0;target<reads.size();++target)
            require(SUCCEEDED(reads[target].create(device,directRenderer.output(target),view.width,
                view.height)) && SUCCEEDED(reads[target].record(directRenderer.readbackCommands(),
                directRenderer.output(target))),"production direct-light MRT readback");
        require(SUCCEEDED(directRenderer.submit()) && SUCCEEDED(directRenderer.wait(30000)),
            "production direct-light retirement");
        for(unsigned target=0;target<reads.size();++target) {
            CloudReadbackStats directStats;
            require(SUCCEEDED(reads[target].inspect(directStats)) && directStats.finite && directStats.nonzeroPixels>0,
                "finite production direct-light MRTs");
            if(target==0) directHashes[variant]=directStats.hash; }
    }
    require(directHashes[0]!=directHashes[1],"production microfacet/atmosphere reaches full raster color");
    std::cout<<"[PASS] Production water direct raster: owned atmosphere ABI, full-mask color negative control, finite MRTs and missing-input/immutable-gate rejection"<<std::endl;

    // Instrumentation must preserve the original three MRTs byte-for-byte.
    // The extra float planes reconstruct the native result at the same pixel;
    // they are not a claim about unobserved production shader contributions.
    auto darkMatrices=shadowMatrices;
    for(auto& matrix:darkMatrices) { matrix[10]=0; matrix[11]=.5f; }
    std::array<WaterShadowCascade,4> darkCascades{};
    for(auto& cascade:darkCascades) {
        cascade.width=cascade.height=8; cascade.depth.assign(64,0.f);
    }
    WaterShadowSnapshot darkShadow;
    require(darkShadow.capture(source.identity().frame,source.identity().revision,
        std::move(darkCascades),darkMatrices,{{8.f,32.f,96.f,256.f}},
        {{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{8.f,8.f}},0.f,0.f,true,false,false,
        1.f,contactProjection,contactInverseProjection)==WaterShadowCheck::Ready,
        "independent fully occluded directional shadow term fixture");
    bool sawDirect=false,sawReflection=false,sawOccludedLight=false;
#ifdef FIREDODO_WATER_GUARD_FOLDED_FOCUSED_TEST
    unsigned guardCandidateCollateralRejected=0;
#endif
    std::uint64_t highlightHash=0;
    bool sawRefractionFallback=false,sawRefractionRetained=false;
    for(unsigned fadeCase=0;fadeCase<7;++fadeCase) {
#ifdef FIREDODO_WATER_NORMAL_QUAD_SMOKE_TEST
        if(fadeCase!=4)continue;
#endif
#ifdef FIREDODO_WATER_DEPTH_UV_ONLY_TEST
        if(fadeCase!=4) continue;
#endif
        const float maskValues[]={0.f,1.f,.005f,1.f,1.f,1.f,.005f};
        const float sceneDepthValue=fadeCase==5?.2f:(fadeCase==6?.98f:.795f);
        const float sceneZ=-1.f/((sceneDepthValue*2-1)/projectionB+projectionA/projectionB);
        const float rawFade=(fadeCase==6?std::clamp((-.5f-sceneZ)/10,0.f,1.f):1)*maskValues[fadeCase];
        WaterSceneInputSnapshot termScene;
        std::vector<float> termSceneColor(pixels*4,.2f);
        for(std::size_t pixel=0;pixel<pixels;++pixel) {
            termSceneColor[pixel*4]=.1f+.01f*float(pixel%view.width);
            termSceneColor[pixel*4+2]=.3f+.01f*float(pixel/view.width);
            termSceneColor[pixel*4+3]=1.f;
        }
        require(termScene.capture(source.identity().frame,source.identity().revision,view.width,view.height,
            std::move(termSceneColor),std::vector<float>(pixels,sceneDepthValue),
            std::vector<float>(pixels,maskValues[fadeCase]))==WaterSceneCheck::Ready,"term scene fixture");
        WaterParameters termParameters=directParameters;
        termParameters.shorelineFade=fadeCase==6;
        termParameters.fresnelScale=0; termParameters.fresnelOffset=.5f;
        auto termTextures=textures;
        if(fadeCase==4) for(auto& texture:termTextures) {
            const auto resource=texture.resource;
            texture=waterExplicitFixture();
            texture.resource=resource;
        }
        WaterSnapshot termSource;
        require(termSource.capture(source.identity(),&draw,1,termTextures.data(),termTextures.size(),termParameters)==
            WaterCheck::Ready,"term snapshot fixture");
        TerrainPipelineConfig termConfig; termConfig.colorFormat=DXGI_FORMAT_R16G16B16A16_FLOAT;
#ifdef FIREDODO_WATER_WAVE_REFRACTION_STRESS_TEST
        if(fadeCase==4)runWaveRefractionStress(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
            probe,localProbes,selectionVolume,irradiance,contactShadow);
#endif
#ifdef FIREDODO_WATER_FRAGMENT_UV_COLOR_TEST
        runOriginalWaveUv(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
            probe,localProbes,selectionVolume,irradiance,fadeCase==3?darkShadow:contactShadow,fadeCase);
        if(fadeCase==4){
            auto perspectiveView=contactView;perspectiveView.matrices[0].modelViewProjection[12]=.3f;
            perspectiveView.matrices[0].modelViewProjection[13]=.1f;
            runOriginalWaveUv(device,queue,termConfig,termSource,perspectiveView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,7);
            auto clippedView=contactView;clippedView.matrices[0].modelViewProjection[3]=1.f;
            runOriginalWaveUv(device,queue,termConfig,termSource,clippedView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,8,true);
            auto fractionalView=contactView;fractionalView.matrices[0].modelViewProjection[0]=.87123f;
            fractionalView.matrices[0].modelViewProjection[5]=1.0004884004592896f;
            fractionalView.matrices[0].modelViewProjection[3]=.0032123f;
            fractionalView.matrices[0].modelViewProjection[12]=.25f;fractionalView.matrices[0].modelViewProjection[15]=1.125f;
            runOriginalWaveUv(device,queue,termConfig,termSource,fractionalView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,9);
        }
        if(fadeCase==6)return; // Focused original-color controls; do not run unrelated observer matrix.
        continue;
#endif
#ifdef FIREDODO_WATER_DEPTH_UV_ONLY_TEST
        runDepthUvGuard(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
            probe,localProbes,selectionVolume,irradiance,contactShadow);
        return; // Focused entry: earlier resource/scene regressions plus UV fixture.
#endif
#ifdef FIREDODO_WATER_ORIGINAL_VIEWPORT_TEST
        runOriginalViewport(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
            probe,localProbes,selectionVolume,irradiance,fadeCase==3?darkShadow:contactShadow,fadeCase);
        if(fadeCase==4) {
            runDepthUvGuard(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow);
            auto perspectiveView=contactView;
            perspectiveView.matrices[0].modelViewProjection[12]=.3f;
            perspectiveView.matrices[0].modelViewProjection[13]=.1f;
            runOriginalViewport(device,queue,termConfig,termSource,perspectiveView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,7);
            auto clippedView=contactView;
            clippedView.matrices[0].modelViewProjection[3]=1.f;
            runOriginalViewport(device,queue,termConfig,termSource,clippedView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,8,true);
            auto fractionalView=contactView;
            fractionalView.matrices[0].modelViewProjection[0]=.87123f;
            // Top-left has W=1 and NDC Y=nextafter(.500244140625,+inf).
            // At height16 GL-origin addition rounds to a ties-even 8-bit
            // boundary, while native origin subtraction lands below it.
            // Right vertices have W=1.25, so setup can change D32/UVs.
            fractionalView.matrices[0].modelViewProjection[5]=1.0004884004592896f;
            fractionalView.matrices[0].modelViewProjection[3]=.0032123f;
            fractionalView.matrices[0].modelViewProjection[12]=.25f;
            fractionalView.matrices[0].modelViewProjection[15]=1.125f;
            runOriginalViewport(device,queue,termConfig,termSource,fractionalView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,9,false,true);
        }
#endif
#ifdef FIREDODO_WATER_GUARD_FOLDED_FOCUSED_TEST
        guardCandidateCollateralRejected+=!runGuardCandidate(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
            probe,localProbes,selectionVolume,irradiance,fadeCase==3?darkShadow:contactShadow,fadeCase);
#ifdef FIREDODO_WATER_NORMAL_LITERAL_FOCUSED_TEST
        runNormalLiteral(device,queue,termConfig,termSource,contactView,termScene,productionLighting,
            probe,localProbes,selectionVolume,irradiance,fadeCase==3?darkShadow:contactShadow,fadeCase);
        if(fadeCase==4) {
            // A nonconstant-W triangle and authored seven-mip texture exercise
            // fine/coarse derivatives rather than the unit-W fixture above.
            auto perspectiveView=contactView;
            perspectiveView.matrices[0].modelViewProjection[12]=.3f;
            perspectiveView.matrices[0].modelViewProjection[13]=.1f;
            runNormalLiteral(device,queue,termConfig,termSource,perspectiveView,termScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,8);
            // Odd render height exercises the row transport in the actual
            // one-fragment control, not just the offline full-PS transform.
            auto oddView=perspectiveView; ++oddView.height;
            auto oddColor=termScene.color(),oddDepth=termScene.depth(),oddExclusion=termScene.exclusion();
            for(unsigned x=0;x<oddView.width;++x) {
                const auto p=std::size_t(termScene.height()-1)*oddView.width+x;
                for(unsigned c=0;c<4;++c)oddColor.push_back(termScene.color()[p*4+c]);
                oddDepth.push_back(termScene.depth()[p]); oddExclusion.push_back(termScene.exclusion()[p]);
            }
            WaterSceneInputSnapshot oddScene;
            require(oddScene.capture(termScene.frame(),termScene.revision(),oddView.width,oddView.height,
                std::move(oddColor),std::move(oddDepth),std::move(oddExclusion),termScene.sampling())==WaterSceneCheck::Ready,
                "odd-height synthetic full-optics fixture");
            runNormalLiteral(device,queue,termConfig,termSource,oddView,oddScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,contactShadow,9);
        }
#ifdef FIREDODO_WATER_NORMAL_QUAD_SMOKE_TEST
        return;
#endif
#endif
        if(fadeCase==6) {
#ifdef FIREDODO_WATER_GUARD_ROUNDED_FOCUSED_TEST
            require(guardCandidateCollateralRejected==0,"rounded candidate exact invariants in all seven ordinary fixtures");
#else
            require(guardCandidateCollateralRejected>0,"nonvacuous compiler collateral is detected and rejected");
#endif
            std::cout<<"[PASS] Strict candidate admission: compiler collateral rejected in "<<guardCandidateCollateralRejected<<"/7 fixtures; no production promotion\n";
            // Captured equal-depth boundary. X/Y terms of the inverse matrix
            // do not enter Z, so all covered pixels share the guard inversion.
            auto boundaryParameters=termParameters; boundaryParameters.shorelineFade=false;
            boundaryParameters.refScale=.5f; boundaryParameters.fresnelScale=boundaryParameters.fresnelOffset=0;
            boundaryParameters.pbrFresnel=false;
            WaterSnapshot boundarySource;
            require(boundarySource.capture(source.identity(),&draw,1,termTextures.data(),termTextures.size(),boundaryParameters)==
                WaterCheck::Ready,"captured-boundary raster source");
            WaterSceneInputSnapshot boundaryScene;
            require(boundaryScene.capture(source.identity().frame,source.identity().revision,view.width,view.height,
                termScene.color(),std::vector<float>(pixels,.995758653f),std::vector<float>(pixels,1.f))==WaterSceneCheck::Ready,
                "captured-boundary same-depth scene");
            std::array<WaterShadowCascade,4> boundaryCascades;
            for(auto& cascade:boundaryCascades) { cascade.width=cascade.height=8; cascade.depth.assign(64,0.f); }
            const std::array<float,16> boundaryInverse={{1.12113369f,0,0,0,0,.577350259f,0,0,
                0,0,0,-1,0,0,-4.99951124f,5.0004878f}};
            WaterShadowSnapshot boundaryShadow;
            require(boundaryShadow.capture(source.identity().frame,source.identity().revision,std::move(boundaryCascades),
                shadowMatrices,{{8.f,32.f,96.f,256.f}},{{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{8.f,8.f}},
                0.f,0.f,true,false,false,1.f,contactProjection,boundaryInverse)==WaterShadowCheck::Ready,
                "captured-boundary owned inverse projection");
            auto boundaryView=contactView; boundaryView.matrices[0].modelView[10]=0;
            boundaryView.matrices[0].modelView[11]=-23.0989399f;
            runGuardCandidate(device,queue,termConfig,boundarySource,boundaryView,boundaryScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,boundaryShadow,7,true);
#ifdef FIREDODO_WATER_NORMAL_LITERAL_FOCUSED_TEST
            runNormalLiteral(device,queue,termConfig,boundarySource,boundaryView,boundaryScene,productionLighting,
                probe,localProbes,selectionVolume,irradiance,boundaryShadow,7);
#endif
            return;
        }
        continue;
#endif
        std::array<std::uint64_t,3> originalHashes{};
        std::uint64_t originalDepthHash=0;
        for(unsigned instrumented=0;instrumented<2;++instrumented) {
            WaterRenderer termRenderer;
            require(SUCCEEDED(termRenderer.create(device,queue,termConfig,termSource,&diagnostics,
                &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                &irradiance,fadeCase==3?&darkShadow:&contactShadow,false,instrumented!=0)),"term renderer creation");
            require(SUCCEEDED(termRenderer.record(termSource,contactView)),"term renderer recording");
            std::array<CloudReadback,3> primaryReads;
            CloudReadback primaryDepth;
            require(SUCCEEDED(primaryDepth.create(device,termRenderer.depthOutput(),view.width,view.height)) &&
                SUCCEEDED(primaryDepth.record(termRenderer.readbackCommands(),termRenderer.depthOutput())),
                "instrumentation unchanged raster depth readback");
            std::array<CloudReadback,WaterTermTargets::planeCount> termReads;
            for(unsigned index=0;index<3;++index) {
                require(SUCCEEDED(primaryReads[index].create(device,termRenderer.output(index),view.width,view.height)) &&
                    SUCCEEDED(primaryReads[index].record(termRenderer.readbackCommands(),termRenderer.output(index))),
                    "instrumentation primary readback");
            }
            for(unsigned index=0;index<WaterTermTargets::planeCount;++index) {
                if(instrumented) require(termRenderer.termOutput(index)->GetDesc().Format==DXGI_FORMAT_R32G32B32A32_FLOAT &&
                    SUCCEEDED(termReads[index].create(device,termRenderer.termOutput(index),view.width,view.height)) &&
                    SUCCEEDED(termReads[index].record(termRenderer.readbackCommands(),termRenderer.termOutput(index))),
                    "instrumentation term readback");
                else require(!termRenderer.termOutput(index),"default rendering allocates no term planes");
            }
            require(!termRenderer.termOutput(WaterTermTargets::planeCount),"term output indices bounded");
            require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"term GPU retirement");
            CloudReadbackStats primaryDepthStats;
            require(SUCCEEDED(primaryDepth.inspect(primaryDepthStats)) && primaryDepthStats.finite,
                "finite baseline raster depth");
            if(!instrumented) originalDepthHash=primaryDepthStats.hash;
            else require(primaryDepthStats.hash==originalDepthHash,"term instrumentation preserves raster depth bits");
            for(unsigned index=0;index<3;++index) {
                CloudReadbackStats primary;
                require(SUCCEEDED(primaryReads[index].inspect(primary)) && primary.finite,"finite primary output");
                if(!instrumented) originalHashes[index]=primary.hash;
                else require(primary.hash==originalHashes[index],"term instrumentation preserves original MRT bits");
            }
            if(instrumented) {
                CloudReadbackStats highlightStats;
                require(SUCCEEDED(termReads[4].inspect(highlightStats)) && highlightStats.finite,
                    "finite native direct-normal/bare-BRDF plane");
                if(fadeCase==0 || fadeCase==4 || fadeCase==5) highlightHash=highlightStats.hash;
                else require(highlightStats.hash==highlightHash,
                    "fade and directional shadow cannot change direct normal or bare BRDF bits");
                std::vector<float> primary,primaryNormalCoverage,topTerms;
                require(SUCCEEDED(primaryReads[0].copyRgba32f(primary,true)) &&
                    SUCCEEDED(primaryReads[2].copyRgba32f(primaryNormalCoverage,true)) &&
                    SUCCEEDED(termReads[0].copyRgba32f(topTerms,false)),"term full export oracle");
                std::array<float,4> invalidPixel={1,1,1,1};
                require(FAILED(termReads[0].copyRgbaPixel(view.width,0,invalidPixel,true)) &&
                    invalidPixel==std::array<float,4>{},"sparse readback rejects bounds and clears output");
                std::size_t observed=0;
                for(unsigned y=0;y<view.height;++y) for(unsigned x=0;x<view.width;++x) {
                    const auto offset=(std::size_t(y)*view.width+x)*4;
                    // Diagnostic optical alpha may be zero at a valid raster
                    // point. Keep all primary/observer values untouched and use
                    // the independent normal target plus known quad geometry.
                    const bool covered=productionFixtureCovered(std::size_t(y)*view.width+x);
                    require((primaryNormalCoverage[offset+3]>0.f)==covered,
                        "term normal-MRT coverage matches independent quad geometry");
                    if(!covered) continue;
                    ++observed;
                    WaterColorTerms terms;
                    require(SUCCEEDED(termReads[0].copyRgbaPixel(x,y,terms.refraction,true)) &&
                        SUCCEEDED(termReads[1].copyRgbaPixel(x,y,terms.direct,true)) &&
                        SUCCEEDED(termReads[2].copyRgbaPixel(x,y,terms.reflection,true)) && terms.valid(),
                        "retired finite native term point");
                    std::array<float,4> directFactors{};
                    std::array<float,4> highlight{};
                    require(SUCCEEDED(termReads[4].copyRgbaPixel(x,y,highlight,true)) &&
                        validWaterHighlight(highlight),"finite unit actual direct normal and bounded bare BRDF");
                    require(SUCCEEDED(termReads[3].copyRgbaPixel(x,y,directFactors,true)) &&
                        directFactors[3]>=0 && directFactors[3]<=1,"finite native shadow-factor point");
                    for(unsigned c=0;c<3;++c)
                        require(std::isfinite(directFactors[c]) &&
                            std::abs(directFactors[c]*directFactors[3]-terms.direct[c])<=
                                1e-5f*std::max(1.f,std::abs(terms.direct[c])),
                            "native unshadowed RGB and independent shadow reconstruct actual punctual term");
                    if(fadeCase==3) {
                        require(directFactors[3]==0 && terms.direct[0]==0 && terms.direct[1]==0 &&
                            terms.direct[2]==0,"fully occluded native shadow exports zero without erasing unshadowed evidence");
                        sawOccludedLight=sawOccludedLight || directFactors[0]>1e-5f;
                        if(directFactors[0]>1e-5f)
                            require(highlight[3]>0,"fully occluded lighting retains bare BRDF evidence");
                    }
                    const auto topOffset=(std::size_t(view.height-1-y)*view.width+x)*4;
                    for(unsigned c=0;c<4;++c)
                        require(terms.refraction[c]==topTerms[topOffset+c],"sparse term export matches full bottom-row ordering");
                    require(std::abs(terms.refraction[3]-std::min(1.f,rawFade*60))<1e-6f &&
                        std::abs(terms.reflection[3]-.5f)<1e-6f,
                        "captured fade and radiance metadata match independent fixture");
                    const auto reconstructed=terms.clamped();
                    for(unsigned c=0;c<3;++c) {
                        require(std::abs(reconstructed[c]-primary[offset+c])<=.0005f,
                            "native term composition reconstructs FP16 final color");
                        sawDirect=sawDirect || terms.direct[c]>1e-5f;
                        sawReflection=sawReflection || terms.reflection[c]>1e-5f;
                    }
                }
                require(observed==64,"term probes inspect every independently covered raster point");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,true)),
                    "separate wave diagnostic reuses retired targets and owned source/view");
                WaterSparseReadback sparse;
                require(FAILED(sparse.create(device,18)) && SUCCEEDED(sparse.create(device,2)),
                    "sparse wave copy is bounded to seventeen points");
                std::array<CloudReadback,5> fullWaves;
                std::array<CloudReadback,3> wavePrimary;
                for(unsigned plane=0;plane<5;++plane) {
                    require(SUCCEEDED(sparse.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        0,plane,6,5)) &&
                        SUCCEEDED(sparse.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        1,plane,9,10)),"two sparse wave points, independent plane slots and bottom-left coordinates");
                    require(SUCCEEDED(fullWaves[plane].create(device,termRenderer.termOutput(plane),view.width,view.height)) &&
                        SUCCEEDED(fullWaves[plane].record(termRenderer.readbackCommands(),termRenderer.termOutput(plane))),
                        "independent full-plane sparse-copy oracle");
                }
                require(FAILED(sparse.record(termRenderer.readbackCommands(),termRenderer.termOutput(0),0,0,6,5)) &&
                    FAILED(sparse.record(termRenderer.readbackCommands(),termRenderer.termOutput(0),0,5,6,5)),
                    "sparse copy rejects duplicate or invalid slots");
                for(unsigned plane=0;plane<3;++plane)
                    require(SUCCEEDED(wavePrimary[plane].create(device,termRenderer.output(plane),view.width,view.height)) &&
                        SUCCEEDED(wavePrimary[plane].record(termRenderer.readbackCommands(),termRenderer.output(plane))),
                        "wave pass primary output proof");
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "wave diagnostic and sparse readback retire before inspection");
                for(unsigned plane=0;plane<3;++plane) {
                    CloudReadbackStats waveStats;
                    require(SUCCEEDED(wavePrimary[plane].inspect(waveStats)) && waveStats.hash==originalHashes[plane],
                        "separate wave pass preserves all original MRT bits");
                }
                for(unsigned point=0;point<2;++point) {
                    WaterWavePacket packet{};
                    for(unsigned plane=0;plane<5;++plane) {
                        std::array<float,4> fullPixel{};
                        require(SUCCEEDED(sparse.copy(point,plane,packet[plane])) &&
                            SUCCEEDED(fullWaves[plane].copyRgbaPixel(point==0?6:9,point==0?5:10,fullPixel,true)) &&
                            fullPixel==packet[plane],"sparse packet equals independent full readback at correct bottom-left pixel");
                    }
                    require(validWaterWavePacket(packet),"finite native wave packet retains bounded flattening metadata");
                }
                WaterGraphicsPipeline invalidFolded;
                require(FAILED(invalidFolded.create(device,termConfig,nullptr,false,false,false,true,false,true)) &&
                    FAILED(invalidFolded.create(device,termConfig,nullptr,true,false,false,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,false,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,true,false,true,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,false,true,true,true)),
                    "folded candidate requires isolated refraction terms and rejects other export aliases");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,false,false,true,false,true)),
                    "diagnostic-only folded refraction variant records after retired wave pass");
                WaterSparseReadback foldedRead;
                require(SUCCEEDED(foldedRead.create(device,2)),"folded candidate bounded sparse readback");
                for(unsigned point=0;point<2;++point) for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(foldedRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        point,plane,point?9:6,point?10:5)),"folded candidate owns all five refraction packet planes");
                CloudReadback foldedPrimary;
                require(SUCCEEDED(foldedPrimary.create(device,termRenderer.output(0),view.width,view.height)) &&
                    SUCCEEDED(foldedPrimary.record(termRenderer.readbackCommands(),termRenderer.output(0))),
                    "candidate full color copy leaves retained baseline buffer untouched");
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "folded candidate retires before mapping sparse or full color");
                CloudReadbackStats foldedStats;
                require(SUCCEEDED(foldedPrimary.inspect(foldedStats)) && foldedStats.finite,
                    "folded candidate primary color is finite");
                for(unsigned point=0;point<2;++point) {
                    WaterRefractionPacket packet{};
                    for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(foldedRead.copy(point,plane,packet[plane])),"folded refraction packet mapping");
                    require(validWaterRefractionPacket(packet),"folded refraction packet valid over all seven fade fixtures");
                    for(unsigned sample=0;sample<2;++sample) {
                        WaterArithmeticEvidence evidence;
                        require(waterArithmeticEvidence(contactInverseProjection,
                            {{packet[sample][0],packet[sample][1],packet[2][sample*2]}},evidence) && evidence.models[2].valid &&
                            std::abs(packet[2][sample*2+1]-evidence.models[2].divide)<.0001f,
                            "folded raster reconstruction agrees with CPU oracle at actual UV and sampled depth");
                    }
                    require(packet[3][3]==(waterArithmeticGuard(packet[3][0],packet[2][3])?2.f:1.f),
                        "folded raster candidate retains unmodified foreground guard");
                }
                require(FAILED(termRenderer.record(termSource,contactView,true,false,false,false,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,false,true,false,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,false,false,true,false,false,true)),
                    "coordinate instrumentation rejects wave/refraction/reconstruction aliases");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,false,false,false,false,false,false,true)),
                    "isolated coordinate pass records only after folded candidate retirement");
                WaterSparseReadback coordinateRead;
                require(SUCCEEDED(coordinateRead.create(device,2)),"coordinate pass bounded sparse readback");
                std::array<CloudReadback,5> coordinateFull;
                for(unsigned plane=0;plane<5;++plane) {
                    for(unsigned point=0;point<2;++point)
                        require(SUCCEEDED(coordinateRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                            point,plane,point?9:6,point?10:5)),"coordinate sparse copy with bottom-left ordering");
                    require(SUCCEEDED(coordinateFull[plane].create(device,termRenderer.termOutput(plane),view.width,view.height)) &&
                        SUCCEEDED(coordinateFull[plane].record(termRenderer.readbackCommands(),termRenderer.termOutput(plane))),
                        "coordinate independent full-plane readback oracle");
                }
                std::array<CloudReadback,4> coordinatePrimary;
                for(unsigned plane=0;plane<4;++plane) {
                    auto* resource=plane==3?termRenderer.depthOutput():termRenderer.output(plane);
                    require(SUCCEEDED(coordinatePrimary[plane].create(device,resource,view.width,view.height)) &&
                        SUCCEEDED(coordinatePrimary[plane].record(termRenderer.readbackCommands(),resource)),
                        "coordinate instrumentation primary-output proof");
                }
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"coordinate pass retires before mapping");
                for(unsigned plane=0;plane<4;++plane) {
                    CloudReadbackStats measured;
                    require(SUCCEEDED(coordinatePrimary[plane].inspect(measured)) && measured.hash==(plane==3?originalDepthHash:originalHashes[plane]),
                        "coordinate pass leaves all original MRT and depth bits unchanged over seven fade/guard fixtures");
                }
                for(unsigned point=0;point<2;++point) {
                    WaterCoordinatePacket packet{}; WaterWavePacket waves{};
                    for(unsigned plane=0;plane<5;++plane) {
                        std::array<float,4> full{};
                        require(SUCCEEDED(coordinateRead.copy(point,plane,packet[plane])) &&
                            SUCCEEDED(coordinateFull[plane].copyRgbaPixel(point?9:6,point?10:5,full,true)) && full==packet[plane] &&
                            SUCCEEDED(sparse.copy(point,plane,waves[plane])),
                            "coordinate sparse planes equal independent full-plane pixels");
                    }
                    const float distance=std::sqrt(waves[1][2]*waves[1][2]+waves[1][3]*waves[1][3]+.25f);
                    require(validWaterCoordinatePacket(packet) &&
                        std::abs(packet[0][3]-distance)<.00001f && std::abs(packet[2][3]-std::sqrt(distance))<.00001f,
                        "coordinate raw distance and square root match independent view-space oracle");
                    require(packet[0][2]==.2f,"coordinate varying preserves original reference divisor");
                    for(unsigned axis=0;axis<2;++axis) {
                        const unsigned pixel=axis==0?(point?9:6):(point?10:5);
                        const float reference=(pixel+.5f)/(axis==0?view.width:view.height)*2-1;
                        require(std::abs(packet[0][axis]-reference)<.00001f,
                            "coordinate reference varying matches independent identity-clip oracle");
                        const float quotient=packet[0][axis]/packet[0][2];
                        const float raw=(waves[2][axis]+waves[3][axis]*.4f+waves[4][axis]*.6f)*.5f;
                        const float numerator=raw*3*termParameters.refScale;
                        const float offset=numerator/std::max(std::sqrt(distance),1.f)*2;
                        require(std::abs(packet[1][axis]-quotient)<.00001f &&
                            std::abs(packet[1][axis+2]-(quotient*.5f+.5f))<.00001f &&
                            std::abs(packet[2][axis]-raw)<.00001f && std::abs(packet[3][axis]-numerator)<.00001f &&
                            std::abs(packet[3][axis+2]-offset)<.00001f &&
                            std::abs(packet[4][axis]-(packet[1][axis+2]+offset))<.00001f,
                            "D3D12 staged division, scaling, weighted wave, numerator, offset and unclamped warp match oracle");
                    }
                }
                std::vector<WaterShadowTapInputs> literalInputs(17);
                for(auto& input:literalInputs) for(unsigned tap=0;tap<16;++tap)
                    input[tap]={float(tap%4)/3,float(tap/4)/3,tap%2?1.1f:-.1f,1};
                WaterShadowTapSamples literalResult{};
                require(FAILED(termRenderer.recordShadowControl({})) &&
                    FAILED(termRenderer.recordShadowControl(std::vector<WaterShadowTapInputs>(18))),"literal control rejects empty/oversized batches");
                for(unsigned repeat=0;repeat<2;++repeat) {
                    require(SUCCEEDED(termRenderer.recordShadowControl(literalInputs)) && !termRenderer.output(0) &&
                        FAILED(termRenderer.copyShadowControl(0,literalResult)),"literal control invalidates raster and forbids pre-fence map");
                    // A fast GPU can finish between submit and the rejection
                    // call. Hold this private queue behind an unsignaled fence
                    // to test actual pending ownership, not scheduler timing.
                    Microsoft::WRL::ComPtr<ID3D12Fence> pendingLiteralFence;
                    require(SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&pendingLiteralFence))) &&
                        SUCCEEDED(queue->Wait(pendingLiteralFence.Get(),1)),"literal pending test queue gate");
                    require(SUCCEEDED(termRenderer.submit()) &&
                        termRenderer.recordShadowControl(literalInputs)==E_PENDING &&
                        SUCCEEDED(pendingLiteralFence->Signal(1)) && SUCCEEDED(termRenderer.wait(30000)),
                        "pending literal inputs cannot be overwritten before wait proof");
                    for(unsigned point=0;point<17;++point) {
                        require(SUCCEEDED(termRenderer.copyShadowControl(point,literalResult)),"retired renderer literal shadow rows");
                        for(unsigned tap=0;tap<16;++tap) require(literalResult[tap][0]==(tap%2?0.f:1.f),
                            "owned zero-depth texture exact comparison oracle");
                    }
                }
                require(SUCCEEDED(termRenderer.record(termSource,contactView)) && FAILED(termRenderer.copyShadowControl(0,literalResult)) &&
                    SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "term planes reuse only after command retirement");
                WaterFrameView referenceView=contactView;
                // Independent synthetic original GL matrix whose forward D3D
                // remap is identity. No lost live GL matrix is reconstructed.
                referenceView.matrices[0].glModelViewProjection={{1,0,0,0, 0,1,0,0, 0,0,2,-1, 0,0,0,1}};
                referenceView.matrices[0].glClipCaptured=true;
                WaterGraphicsPipeline invalidReference;
                require(FAILED(invalidReference.create(device,termConfig,nullptr,false,false,false,true,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,false,true,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,referenceView,false,false,true,false,true,true)) &&
                    FAILED(termRenderer.record(termSource,referenceView,true,false,false,false,false,true)),
                    "original GL reference requires captured provenance and isolated refraction variant");
                require(SUCCEEDED(termRenderer.record(termSource,referenceView,false,false,true,false,false,true)),
                    "original GL reference PSO records private root CBV");
                WaterSparseReadback referenceRead;
                require(SUCCEEDED(referenceRead.create(device,2)),"original GL reference sparse owner");
                for(unsigned point=0;point<2;++point) for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(referenceRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        point,plane,point?9:6,point?10:5)),"original GL reference sparse packet copy");
                std::array<CloudReadback,4> referencePrimary;
                for(unsigned plane=0;plane<4;++plane) {
                    auto* resource=plane==3?termRenderer.depthOutput():termRenderer.output(plane);
                    require(SUCCEEDED(referencePrimary[plane].create(device,resource,view.width,view.height)) &&
                        SUCCEEDED(referencePrimary[plane].record(termRenderer.readbackCommands(),resource)),
                        "original GL reference independent primary/depth copy");
                }
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "original GL reference retires private constants and readbacks");
                for(unsigned plane=0;plane<4;++plane) {
                    CloudReadbackStats measured;
                    require(SUCCEEDED(referencePrimary[plane].inspect(measured)) && measured.finite &&
                        measured.hash==(plane==3?originalDepthHash:originalHashes[plane]),
                        "lossless original GL reference preserves all three MRTs and raster depth exactly");
                }
                for(unsigned point=0;point<2;++point) {
                    WaterRefractionPacket packet{};
                    for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(referenceRead.copy(point,plane,packet[plane])),"original GL reference packet map");
                    require(validWaterRefractionPacket(packet) &&
                        packet[3][3]==(waterArithmeticGuard(packet[3][0],packet[2][3])?2.f:1.f),
                        "original GL reference retains valid packet and original foreground guard over seven fades");
                }
                require(SUCCEEDED(termRenderer.record(termSource,contactView)) &&
                    SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "ordinary root constants resume after original GL reference retirement");
                require(FAILED(termRenderer.record(termSource,contactView,true,true)),
                    "wave and sampling modes are mutually exclusive");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,false,true)),
                    "sampling PSO reuses retired owned targets");
                WaterSparseReadback samplingRead;
                require(SUCCEEDED(samplingRead.create(device,2)),"bounded sampling readback");
                std::array<CloudReadback,5> fullSampling;
                std::array<CloudReadback,3> samplingPrimary;
                for(unsigned plane=0;plane<5;++plane) {
                    require(SUCCEEDED(samplingRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        0,plane,6,5)) && SUCCEEDED(samplingRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        1,plane,9,10)) &&
                        SUCCEEDED(fullSampling[plane].create(device,termRenderer.termOutput(plane),view.width,view.height)) &&
                        SUCCEEDED(fullSampling[plane].record(termRenderer.readbackCommands(),termRenderer.termOutput(plane))),
                        "sampling sparse copies retain bottom-left coordinate oracle");
                }
                for(unsigned plane=0;plane<3;++plane)
                    require(SUCCEEDED(samplingPrimary[plane].create(device,termRenderer.output(plane),view.width,view.height)) &&
                        SUCCEEDED(samplingPrimary[plane].record(termRenderer.readbackCommands(),termRenderer.output(plane))),
                        "sampling pass primary-output proof");
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "sampling query pass retires before sparse inspection");
                for(unsigned plane=0;plane<3;++plane) {
                    CloudReadbackStats samplingStats;
                    require(SUCCEEDED(samplingPrimary[plane].inspect(samplingStats)) && samplingStats.hash==originalHashes[plane],
                        "sampling PSO preserves all original primary MRT bits");
                }
                for(unsigned point=0;point<2;++point) {
                    WaterSamplingPacket packet{};
                    for(unsigned plane=0;plane<5;++plane) {
                        std::array<float,4> fullPixel{};
                        require(SUCCEEDED(samplingRead.copy(point,plane,packet[plane])) &&
                            SUCCEEDED(fullSampling[plane].copyRgbaPixel(point==0?6:9,point==0?5:10,fullPixel,true)) &&
                            packet[plane]==fullPixel,"sampling packet equals independent full readback");
                    }
                    require(validWaterSamplingPacket(packet),"native derivative/LOD query packet is finite and marked covered");
                    for(unsigned c=0;c<4;++c) {
                        const float xyScale=(c%2)?22.5f:11.25f;
                        const float zwScale=(c%2)?5.f:2.5f;
                        require(std::abs(packet[1][c]-packet[0][c]*xyScale)<.00002f &&
                            std::abs(packet[2][c]-packet[0][c]*zwScale)<.00002f,
                            "native wave derivative ratios match independent vertex UV scales");
                    }
                    for(unsigned wave=0;wave<3;++wave) {
                        const unsigned plane=3+wave/2,component=(wave%2)*2;
                        const auto& mip=termTextures[0].mips[0];
                        const auto& d=packet[wave];
                        const float dx=std::hypot(d[0]*mip.width,d[1]*mip.height);
                        const float dy=std::hypot(d[2]*mip.width,d[3]*mip.height);
                        const float rho=std::max(dx,dy);
                        require(rho>0 && packet[plane][component]>=0 &&
                            std::abs(packet[plane][component+1]-std::log2(rho))<.06f,
                            "native unclamped LOD matches independent isotropic derivative oracle within query precision");
                        if(fadeCase==4 && wave==1)
                            require(packet[plane][component]>0 &&
                                std::abs(packet[plane][component]-packet[plane][component+1])<.001f,
                                "trilinear minification reports positive fractional LOD, not forced mip zero");
                    }
                }
                std::vector<WaterExplicitInputs> explicitInputs(17);
                for(unsigned point=0;point<17;++point) for(unsigned wave=0;wave<3;++wave)
                    explicitInputs[point][wave]={-.25f+point*.03125f+wave*.0078125f,
                        1.125f+point*.015625f,point==0?-3.f:(point==16?99.f:.5f+wave*.75f),1};
                WaterExplicitSamples explicitResult{};
                require(FAILED(termRenderer.copyExplicitNormal(0,explicitResult)) &&
                    FAILED(termRenderer.recordExplicitNormal({})) &&
                    FAILED(termRenderer.recordExplicitNormal(std::vector<WaterExplicitInputs>(18))),
                    "explicit control rejects early map and invalid counts");
                auto invalidInputs=explicitInputs; invalidInputs[1][0][3]=0;
                require(FAILED(termRenderer.recordExplicitNormal(invalidInputs)),"explicit control rejects unset inputs before recording");
                for(unsigned repeat=0;repeat<2;++repeat) {
                    if(repeat) {
                        // Reverse direction reuses the retired target with
                        // fresh exported native UV bits and a shared GL LOD.
                        explicitInputs[0][2]={13.0969601f,40.3422623f,2.8359375f,1};
                        for(unsigned point=1;point<17;++point) for(unsigned wave=0;wave<3;++wave)
                            explicitInputs[point][wave][0]=std::nextafter(explicitInputs[point][wave][0],2.f);
                    }
                    require(SUCCEEDED(termRenderer.recordExplicitNormal(explicitInputs)) && !termRenderer.output(0) &&
                        FAILED(termRenderer.copyExplicitNormal(0,explicitResult)),"tiny normal control keeps primary outputs unavailable and forbids unretired map");
                    require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"explicit sampler control retires");
                    for(unsigned point=0;point<17;++point) {
                        require(SUCCEEDED(termRenderer.copyExplicitNormal(point,explicitResult)),"all seventeen explicit sample rows are finite and covered");
                        for(unsigned wave=0;wave<3;++wave) {
                            const auto expected=waterExplicitReference(termTextures[0],explicitInputs[point][wave]);
                            for(unsigned c=0;c<3;++c) require(std::abs(explicitResult[wave][c]-expected[c])<.01f,
                                "SampleLevel agrees with independent UV repeat, bilinear and fractional mip oracle");
                        }
                    }
                    require(FAILED(termRenderer.copyExplicitNormal(17,explicitResult)) && explicitResult==WaterExplicitSamples{},
                        "explicit readback rejects out-of-range rows transactionally");
                }
                if(fadeCase==4) {
                    auto lodTextures=termTextures;
                    lodTextures[0]=waterNativeLodFixture(); lodTextures[0].resource=termTextures[0].resource;
                    WaterSnapshot lodSource;
                    require(lodSource.capture(source.identity(),&draw,1,lodTextures.data(),lodTextures.size(),termParameters)==
                        WaterCheck::Ready,"independent constant-per-mip native LOD snapshot");
                    WaterRenderer lodRenderer;
                    require(SUCCEEDED(lodRenderer.create(device,queue,termConfig,lodSource,&diagnostics,
                        &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                        &irradiance,&contactShadow,false,true)),"independent native LOD fixture renderer");
                    std::array<WaterExplicitSamples,2> lodResults{};
                    for(unsigned pass=0;pass<2;++pass) {
                        const auto lodInputs=waterNativeLodFixtureInputs(pass!=0);
                        require(SUCCEEDED(lodRenderer.recordExplicitNormal({lodInputs})) && SUCCEEDED(lodRenderer.submit()),
                            "native-query LOD fixture records unchanged UVs in separate tiny passes");
                        require(FAILED(lodRenderer.recordExplicitNormal({lodInputs})) &&
                            FAILED(lodRenderer.copyExplicitNormal(0,explicitResult)),"native-query LOD cannot reuse/map an unretired owner");
                        require(SUCCEEDED(lodRenderer.wait(30000)) && SUCCEEDED(lodRenderer.copyExplicitNormal(0,lodResults[pass])),
                            "native-query LOD retires before publication and target reuse");
                        for(unsigned wave=0;wave<3;++wave) {
                            const float value=wave==1?2*(lodInputs[wave][2]-1)-1:-1;
                            const std::array<float,3> expected{{value,-value,value}};
                            // Independent analytic endpoints, no spatial byte
                            // interpolation. Allow only sampler interpolation
                            // precision, much smaller than the 1/128 RGB step.
                            for(unsigned c=0;c<3;++c) require(std::abs(lodResults[pass][wave][c]-expected[c])<.00002f,
                                "SampleLevel preserves analytic constant-per-mip one-1/256 LOD oracle");
                        }
                    }
                    require(lodResults[0][0]==lodResults[1][0] && lodResults[0][2]==lodResults[1][2] &&
                        lodResults[0][1]!=lodResults[1][1],"only changed mip fixture wave changes; unchanged inputs remain exact negatives");
                    for(unsigned c=0;c<3;++c) require(std::abs((lodResults[1][1][c]-lodResults[0][1][c])-
                        (c==1?1.f/128:-1.f/128))<.00004f,"native mip-only RGB delta follows independent analytic slope");
                    std::cout<<"[PASS] Native-query LOD literal GPU control: identical UVs, 1.29296875 -> 1.2890625, exact unchanged-wave negatives and retired target reuse"<<std::endl;
                }
                require(FAILED(termRenderer.record(termSource,contactView,true,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,true,true)),
                    "refraction pass cannot alias wave or sampling export modes");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,false,false,true)),
                    "refraction PSO records only after explicit control retirement");
                WaterSparseReadback refractionRead;
                require(SUCCEEDED(refractionRead.create(device,2)),"bounded refraction readback");
                std::array<CloudReadback,5> fullRefraction;
                std::array<CloudReadback,3> refractionPrimary;
                for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(refractionRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),0,plane,6,5)) &&
                        SUCCEEDED(refractionRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),1,plane,9,10)) &&
                        SUCCEEDED(fullRefraction[plane].create(device,termRenderer.termOutput(plane),view.width,view.height)) &&
                        SUCCEEDED(fullRefraction[plane].record(termRenderer.readbackCommands(),termRenderer.termOutput(plane))),
                        "refraction sparse/full bottom-left readback oracle");
                for(unsigned plane=0;plane<3;++plane)
                    require(SUCCEEDED(refractionPrimary[plane].create(device,termRenderer.output(plane),view.width,view.height)) &&
                        SUCCEEDED(refractionPrimary[plane].record(termRenderer.readbackCommands(),termRenderer.output(plane))),
                        "refraction primary-output proof");
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"refraction retires before inspection");
                for(unsigned plane=0;plane<3;++plane) {
                    CloudReadbackStats measured;
                    require(SUCCEEDED(refractionPrimary[plane].inspect(measured)) && measured.hash==originalHashes[plane],
                        "refraction instrumentation leaves all original primary MRT bits unchanged");
                }
                for(unsigned point=0;point<2;++point) {
                    WaterRefractionPacket packet{};
                    WaterWavePacket waves{};
                    for(unsigned plane=0;plane<5;++plane) {
                        std::array<float,4> fullPixel{};
                        require(SUCCEEDED(refractionRead.copy(point,plane,packet[plane])) &&
                            SUCCEEDED(fullRefraction[plane].copyRgbaPixel(point==0?6:9,point==0?5:10,fullPixel,true)) &&
                            fullPixel==packet[plane] && SUCCEEDED(sparse.copy(point,plane,waves[plane])),
                            "refraction packet equals independently copied full pixel");
                    }
                    const bool fallback=-.5f<sceneZ-.05f;
                    require(validWaterRefractionPacket(packet) && packet[2][0]==sceneDepthValue && packet[2][2]==sceneDepthValue &&
                        std::abs(packet[2][1]-sceneZ)<.00001f && std::abs(packet[2][3]-sceneZ)<.00001f &&
                        packet[3][0]==-.5f && std::abs(packet[3][1]-rawFade)<.000001f &&
                        packet[3][2]==maskValues[fadeCase] && packet[3][3]==(fallback?2.f:1.f),
                        "actual sampled depth, reconstruction, raw shoreline fade and guard match independent fixture");
                    sawRefractionFallback=sawRefractionFallback || fallback;
                    sawRefractionRetained=sawRefractionRetained || !fallback;
                    const unsigned x=point==0?6:9,y=point==0?5:10;
                    const float distance=std::sqrt(waves[1][2]*waves[1][2]+waves[1][3]*waves[1][3]+.25f);
                    for(unsigned axis=0;axis<2;++axis) {
                        const float reference=((axis==0?(x+.5f)/view.width:(y+.5f)/view.height)*2-1)/.2f*.5f+.5f;
                        const float raw=(waves[2][axis]+waves[3][axis]*.4f+waves[4][axis]*.6f)*.5f;
                        const float clamped=std::clamp(reference+raw*3*termParameters.refScale/std::max(std::sqrt(distance),1.f)*2,0.f,.999f);
                        const float warped=reference+(clamped-reference)*std::min(1.f,rawFade*10);
                        const float finalUv=fallback?reference:warped;
                        require(std::abs(packet[0][axis]-reference)<.00001f && std::abs(packet[0][axis+2]-clamped)<.00001f &&
                            std::abs(packet[1][axis]-warped)<.00001f && std::abs(packet[1][axis+2]-finalUv)<.00001f &&
                            std::abs(packet[4][axis]-(finalUv+(finalUv-reference)*.08f))<.00001f &&
                            std::abs(packet[4][axis+2]-(finalUv-(finalUv-reference)*.08f))<.00001f,
                            "native reference, pre-fade warp, post-fade warp, final and chromatic coordinates match CPU equations");
                    }
                }
                std::vector<WaterDepthInputs> depthInputs(17);
                for(unsigned point=0;point<17;++point) for(unsigned column=0;column<3;++column)
                    depthInputs[point][column]={float(point)/16,float(column)/2,
                        float(point%view.width),float((point+column)%view.height)};
                WaterDepthSamples depthResult{};
                require(FAILED(termRenderer.copyDepthControl(0,depthResult)) &&
                    FAILED(termRenderer.recordDepthControl({})) &&
                    FAILED(termRenderer.recordDepthControl(std::vector<WaterDepthInputs>(18))),
                    "depth control rejects wrong output kind and empty/oversized input");
                auto invalidDepth=depthInputs; invalidDepth[0][0][2]=float(view.width);
                require(FAILED(termRenderer.recordDepthControl(invalidDepth)),"depth control rejects out-of-bounds texel before recording");
                for(unsigned repeat=0;repeat<2;++repeat) {
                    require(SUCCEEDED(termRenderer.recordDepthControl(depthInputs)) && !termRenderer.output(0) &&
                        FAILED(termRenderer.copyDepthControl(0,depthResult)),"depth control forbids map before fence and primary output access");
                    WaterExplicitSamples normalResult{};
                    require(FAILED(termRenderer.copyExplicitNormal(0,normalResult)),"depth output cannot be read as a normal packet");
                    require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"depth control retires before mapping");
                    for(unsigned point=0;point<17;++point) {
                        require(SUCCEEDED(termRenderer.copyDepthControl(point,depthResult)),"all depth rows have finite covered results");
                        for(const auto& p:depthResult) require(std::abs(p[0]-sceneDepthValue)<1e-6f && p[1]==sceneDepthValue,
                            "actual owned scene depth sampler and exact Load retain CPU uploaded depth, not normal/mask data");
                    }
                    require(FAILED(termRenderer.copyDepthControl(17,depthResult)) && depthResult==WaterDepthSamples{},
                        "depth control rejects unrecorded row transactionally");
                }
                // Isolate just the foreground decision at one real raster pixel.
                // Cover the native-Z negative control and both forced branches
                // over every fade fixture, then reuse the ordinary pipeline below.
                WaterRefractionPacket guardBaseline{};
                for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(refractionRead.copy(0,plane,guardBaseline[plane])),"guard baseline packet retained");
                WaterGuardControl badGuard{view.width,5,-.5f};
                require(FAILED(termRenderer.record(termSource,referenceView,false,false,true,false,false,false,false,false,false,false,false,&badGuard)),
                    "guard raster rejects out-of-bounds before recording");
                badGuard={6,5,std::numeric_limits<float>::infinity()};
                require(FAILED(termRenderer.record(termSource,referenceView,false,false,true,false,false,false,false,false,false,false,false,&badGuard)),
                    "guard raster rejects nonfinite Z before recording");
                badGuard={6,5,-.5f};
                require(FAILED(termRenderer.record(termSource,referenceView,true,false,false,false,false,false,false,false,false,false,false,&badGuard)) &&
                    FAILED(termRenderer.record(termSource,referenceView,false,false,true,false,true,false,false,false,false,false,false,&badGuard)),
                    "literal guard cannot alias waves or folded reconstruction");
                auto nativeOnlyGuardView=referenceView;
                for(auto& guardMatrices:nativeOnlyGuardView.matrices) {
                    guardMatrices.glClipCaptured=false; guardMatrices.glModelViewProjection={}; }
                WaterProjectionInputs foldedInputs{};
                for(auto& input:foldedInputs) input={{guardBaseline[1][0],guardBaseline[1][1],guardBaseline[2][2],1}};
                WaterExplicitSampleProbe foldedOwner;
                require(FAILED(foldedOwner.create(device,false,false,true)) &&
                    SUCCEEDED(foldedOwner.create(device,false,true,true)) &&
                    FAILED(foldedOwner.create(device,false,true,false)),
                    "folded projection requires the projection ABI and cannot alias cached baseline projection");
                WaterProjectionSamples foldedSamples{};
                require(SUCCEEDED(termRenderer.recordProjectionControl({foldedInputs},true)) &&
                    FAILED(termRenderer.copyProjectionControl(0,foldedSamples)) &&
                    SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"independent native folded-Z calculation retires before literal injection");
                require(SUCCEEDED(termRenderer.copyProjectionControl(0,foldedSamples)),"native folded-Z result is finite and owned");
                WaterArithmeticEvidence foldedEvidence;
                require(waterArithmeticEvidence(contactInverseProjection,{{foldedInputs[0][0],foldedInputs[0][1],foldedInputs[0][2]}},foldedEvidence) &&
                    foldedEvidence.models[2].valid && std::abs(foldedSamples[0][3]-foldedEvidence.models[2].divide)<.0001f,
                    "independent folded raster Z matches CPU oracle without GL Z input");
                for(const bool warpControl:{false,true}) for(unsigned pass=0;pass<(warpControl?4u:3u);++pass) {
                    const WaterGuardControl guard{6,5,pass==0?(warpControl?guardBaseline[2][3]:guardBaseline[3][0]):
                        (pass==3?foldedSamples[0][3]:warpControl?(pass==1?10000.f:-10000.f):(pass==1?-10000.f:10000.f)),warpControl};
                    require(SUCCEEDED(termRenderer.record(termSource,nativeOnlyGuardView,false,false,true,false,false,false,false,false,false,false,false,&guard)),
                        "single-pixel guard uses byte-identical baseline VS and owned private root constants");
                    WaterSparseReadback guardRead;
                    require(SUCCEEDED(guardRead.create(device,2)),"guard sparse target and outside-scissor oracle");
                    for(unsigned plane=0;plane<5;++plane) for(unsigned point=0;point<2;++point)
                        require(SUCCEEDED(guardRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),point,plane,
                            point?9:6,point?10:5)),"guard bottom-left scissor and sparse copy");
                    CloudReadback guardColor;
                    require(SUCCEEDED(guardColor.create(device,termRenderer.output(0),view.width,view.height)) &&
                        SUCCEEDED(guardColor.record(termRenderer.readbackCommands(),termRenderer.output(0))) &&
                        SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                        "guard private packet/color owners retire before reuse");
                    WaterRefractionPacket packet{};
                    for(unsigned plane=0;plane<5;++plane) {
                        std::array<float,4> outside{};
                        require(SUCCEEDED(guardRead.copy(0,plane,packet[plane])) &&
                            SUCCEEDED(guardRead.copy(1,plane,outside)) && outside==std::array<float,4>{},
                            "guard scissor covers only requested bottom-left pixel");
                    }
                    require(warpControl?waterWarpGuardControlInputsUnchanged(guardBaseline,packet,guard.waterZ):
                        waterGuardControlInputsUnchanged(guardBaseline,packet,guard.waterZ),
                        "guard-only literal preserves all non-target pre-guard UV/depth/Z/fade/mask bits");
                    for(unsigned axis=0;axis<2;++axis) {
                        const float finalUv=packet[3][3]==2?packet[0][axis]:packet[1][axis];
                        require(packet[1][axis+2]==finalUv &&
                            std::abs(packet[4][axis]-(finalUv+(finalUv-packet[0][axis])*.08f))<1e-6f &&
                            std::abs(packet[4][axis+2]-(finalUv-(finalUv-packet[0][axis])*.08f))<1e-6f,
                            "literal guard actually selects final/chromatic UVs, not just exported marker");
                    }
                    if(pass==1 || pass==2) require(packet[3][3]==(pass==1?2.f:1.f),"both literal-Z variants exercise both original foreground branches");
                    if(pass==0 || (pass==3 && packet[3][3]==guardBaseline[3][3])) {
                        std::array<float,4> baselineColor{},actualColor{};
                        require((pass || packet==guardBaseline) && SUCCEEDED(refractionPrimary[0].copyRgbaPixel(6,5,baselineColor,true)) &&
                            SUCCEEDED(guardColor.copyRgbaPixel(6,5,actualColor,true)) && actualColor==baselineColor,
                            "native-Z negative control exactly reproduces baseline packet and final RGBA");
                    }
                    if(pass==3) require(waterWarpFoldedInputsUnchanged(guardBaseline,packet),
                        "computed-Z injection retains every non-target pre-guard bit over all fade fixtures");
                }
                if(fadeCase==0 || fadeCase==5) {
                    const std::array<std::array<unsigned,2>,4> guardPixels={{{6,5},{7,5},{6,6},{7,6}}};
                    WaterSparseReadback multiBaseline,multiGuard;
                    CloudReadback multiBaselineColor,multiColor;
                    require(SUCCEEDED(termRenderer.record(termSource,nativeOnlyGuardView,false,false,true)) &&
                        SUCCEEDED(multiBaseline.create(device,4)),"four unique guard baselines use original refraction raster");
                    for(unsigned point=0;point<4;++point) for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(multiBaseline.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                            point,plane,guardPixels[point][0],guardPixels[point][1])),"four original packets have independent coordinates");
                    require(SUCCEEDED(multiBaselineColor.create(device,termRenderer.output(0),view.width,view.height)) &&
                        SUCCEEDED(multiBaselineColor.record(termRenderer.readbackCommands(),termRenderer.output(0))) &&
                        SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"multi-point original packet/color owners retire");
                    std::array<WaterRefractionPacket,4> baselines{};
                    std::vector<WaterProjectionInputs> inputs(4);
                    for(unsigned point=0;point<4;++point) {
                        for(unsigned plane=0;plane<5;++plane)
                            require(SUCCEEDED(multiBaseline.copy(point,plane,baselines[point][plane])),"multi-point immutable baseline packet");
                        for(auto& input:inputs[point]) input={{baselines[point][1][0],baselines[point][1][1],baselines[point][2][2],1}};
                    }
                    require(SUCCEEDED(termRenderer.recordProjectionControl(inputs,true)) &&
                        SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                        "four native-only folded calculations retire before shared injection owner reuse");
                    std::array<float,4> computed{};
                    for(unsigned point=0;point<4;++point) {
                        WaterProjectionSamples calculated{};
                        require(SUCCEEDED(termRenderer.copyProjectionControl(point,calculated)) &&
                            calculated[0]==calculated[1] && calculated[0]==calculated[2],"three duplicate columns agree for each separate folded calculation");
                        computed[point]=calculated[0][3];
                    }
                    for(unsigned point=0;point<4;++point) for(unsigned pass=0;pass<2;++pass) {
                        const auto& baseline=baselines[point];
                        const WaterGuardControl guard{guardPixels[point][0],guardPixels[point][1],pass?computed[point]:baseline[2][3],true};
                        // Recycle the single-record sparse owner ONLY after
                        // the previous iteration's fence and all result maps.
                        multiGuard={};
                        require(SUCCEEDED(multiGuard.create(device,2)),"retired sparse owner slot can be replaced for next unique guard pixel");
                        require(SUCCEEDED(termRenderer.record(termSource,nativeOnlyGuardView,false,false,true,false,
                            false,false,false,false,false,false,false,&guard)),"shared guard pipeline records each unique pixel independently");
                        for(unsigned plane=0;plane<5;++plane) for(unsigned outside=0;outside<2;++outside)
                            require(SUCCEEDED(multiGuard.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                                outside,plane,outside?9:guardPixels[point][0],outside?10:guardPixels[point][1])),"shared sparse owner copies only current scissored pixel");
                        require(SUCCEEDED(multiColor.create(device,termRenderer.output(0),view.width,view.height)) &&
                            SUCCEEDED(multiColor.record(termRenderer.readbackCommands(),termRenderer.output(0))) &&
                            SUCCEEDED(termRenderer.submit()) && FAILED(termRenderer.recordProjectionControl(inputs,true)) &&
                            SUCCEEDED(termRenderer.wait(30000)),"pending guard work rejects owner reuse; completed work can reuse owners");
                        WaterRefractionPacket packet{};
                        for(unsigned plane=0;plane<5;++plane) {
                            std::array<float,4> outside{};
                            require(SUCCEEDED(multiGuard.copy(0,plane,packet[plane])) &&
                                SUCCEEDED(multiGuard.copy(1,plane,outside)) && outside==std::array<float,4>{},"no preceding guard pixel remains outside the new scissor");
                        }
                        require(waterWarpFoldedInputsUnchanged(baseline,packet) && packet[2][3]==guard.waterZ,
                            "each multi-point injection preserves every non-target pre-guard bit");
                        std::array<float,4> original{},actual{};
                        require(SUCCEEDED(multiBaselineColor.copyRgbaPixel(guard.x,guard.y,original,true)) &&
                            SUCCEEDED(multiColor.copyRgbaPixel(guard.x,guard.y,actual,true)),"retained baseline and shared color owners remain independently readable");
                        for(float c:actual) require(std::isfinite(c),"each unique guard color is finite");
                        if(!pass) require(packet==baseline && actual==original,"every unique native-Z negative control is exactly baseline packet and RGBA");
                    }
                }
                std::vector<WaterProjectionInputs> projectionInputs(17);
                for(unsigned point=0;point<17;++point) for(unsigned column=0;column<3;++column)
                    projectionInputs[point][column]={float(point)/16,float(column)/2,
                        column==0?0.f:(column==1?1.f:std::nextafter(1.f,0.f)),1};
                WaterProjectionSamples projectionResult{};
                require(FAILED(termRenderer.copyProjectionControl(0,projectionResult)) &&
                    FAILED(termRenderer.recordProjectionControl({})) &&
                    FAILED(termRenderer.recordProjectionControl(std::vector<WaterProjectionInputs>(18))),
                    "projection rejects wrong output kind and empty/oversized inputs");
                auto invalidProjection=projectionInputs; invalidProjection[0][0][2]=-1;
                require(FAILED(termRenderer.recordProjectionControl(invalidProjection)),"projection rejects invalid depth before recording");
                for(unsigned repeat=0;repeat<2;++repeat) {
                    require(SUCCEEDED(termRenderer.recordProjectionControl(projectionInputs)) && !termRenderer.output(0) &&
                        FAILED(termRenderer.copyProjectionControl(0,projectionResult)) &&
                        FAILED(termRenderer.copyDepthControl(0,depthResult)),"projection excludes primary/depth access and mapping before fence");
                    require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"projection retires before mapping");
                    for(unsigned point=0;point<17;++point) {
                        require(SUCCEEDED(termRenderer.copyProjectionControl(point,projectionResult)),"all projection rows are finite and signed");
                        for(unsigned column=0;column<3;++column) {
                            const auto& input=projectionInputs[point][column]; const auto& result=projectionResult[column];
                            const float ndc=input[2]*2-1;
                            const float z=contactInverseProjection[8]*(input[0]*2-1)+contactInverseProjection[9]*(input[1]*2-1)+
                                contactInverseProjection[10]*ndc+contactInverseProjection[11];
                            const float w=contactInverseProjection[12]*(input[0]*2-1)+contactInverseProjection[13]*(input[1]*2-1)+
                                contactInverseProjection[14]*ndc+contactInverseProjection[15];
                            require(result[0]==ndc && std::abs(result[1]-z)<1e-6f && std::abs(result[2]-w)<1e-6f &&
                                std::abs(result[3]-z/w)<.0001f && std::abs(result[3]-result[1]/result[2])<.0001f,
                                "native literal depth endpoints and adjacent far depth retain matrix Z/W and production divide");
                        }
                    }
                    require(FAILED(termRenderer.copyProjectionControl(17,projectionResult)) && projectionResult==WaterProjectionSamples{},
                        "projection rejects unrecorded row transactionally");
                }
                require(FAILED(termRenderer.record(termSource,contactView,true,false,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,true,false,true)) &&
                    FAILED(termRenderer.record(termSource,contactView,false,false,true,true)),
                    "reconstruction cannot alias wave, sampling or refraction export modes");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,false,false,false,true)),
                    "full-expression reconstruction records after projection control retirement");
                WaterSparseReadback reconstructionRead;
                require(SUCCEEDED(reconstructionRead.create(device,2)),"bounded reconstruction packet readback");
                for(unsigned point=0;point<2;++point) for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(reconstructionRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        point,plane,point?9:6,point?10:5)),"reconstruction sparse bottom-left readback");
                std::array<CloudReadback,3> reconstructionPrimary;
                // Reproduce the viewer integration order: the baseline color
                // readback is already recorded and retired. Recording it again
                // must fail until create replaces its old one-shot buffer.
                require(primaryReads[0].record(termRenderer.readbackCommands(),termRenderer.output(0))==E_INVALIDARG,
                    "retired baseline readback still rejects a second one-shot recording");
                CloudReadbackStats baselinePreserved;
                require(SUCCEEDED(primaryReads[0].inspect(baselinePreserved)) && baselinePreserved.hash==originalHashes[0],
                    "rejected repeat copy does not erase the retained baseline");
                require(SUCCEEDED(primaryReads[0].create(device,termRenderer.output(0),view.width,view.height)) &&
                    SUCCEEDED(primaryReads[0].record(termRenderer.readbackCommands(),termRenderer.output(0))),
                    "viewer color gate replaces the retired baseline buffer before a fresh reconstruction copy");
                for(unsigned plane=0;plane<3;++plane)
                    require(SUCCEEDED(reconstructionPrimary[plane].create(device,termRenderer.output(plane),view.width,view.height)) &&
                        SUCCEEDED(reconstructionPrimary[plane].record(termRenderer.readbackCommands(),termRenderer.output(plane))),
                        "reconstruction original MRT proof");
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"reconstruction retires before mapping");
                CloudReadbackStats freshColor;
                require(SUCCEEDED(primaryReads[0].inspect(freshColor)) && freshColor.finite && freshColor.hash==originalHashes[0],
                    "fresh color gate readback retires and preserves the baseline MRT hash");
                for(unsigned point=0;point<2;++point) {
                    std::array<float,4> freshPixel{},independentPixel{};
                    const unsigned x=point?9:6,y=point?10:5;
                    require(SUCCEEDED(primaryReads[0].copyRgbaPixel(x,y,freshPixel,true)) &&
                        SUCCEEDED(reconstructionPrimary[0].copyRgbaPixel(x,y,independentPixel,true)) &&
                        freshPixel==independentPixel,
                        "viewer fresh bottom-left color point equals independent reconstruction readback");
                }
                for(unsigned plane=0;plane<3;++plane) {
                    CloudReadbackStats measured;
                    require(SUCCEEDED(reconstructionPrimary[plane].inspect(measured)) && measured.hash==originalHashes[plane],
                        "full-expression diagnostics preserve original primary MRT bits");
                }
                for(unsigned point=0;point<2;++point) {
                    WaterReconstructionPacket packet{}; WaterRefractionPacket refraction{};
                    for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(reconstructionRead.copy(point,plane,packet[plane])) &&
                            SUCCEEDED(refractionRead.copy(point,plane,refraction[plane])),"signed reconstruction readback");
                    require(validWaterReconstructionPacket(packet) && packet[3][3]==-.5f && packet[4][2]==-.5f,
                        "actual interpolated water position exported with coverage");
                    for(unsigned sample=0;sample<2;++sample) {
                        const float ndc=sceneDepthValue*2-1;
                        const float z=contactInverseProjection[10]*ndc+contactInverseProjection[11];
                        const float w=contactInverseProjection[14]*ndc+contactInverseProjection[15];
                        require(packet[sample][2]==ndc && std::abs(packet[2][sample*2]-z)<1e-6f &&
                            std::abs(packet[2][sample*2+1]-w)<1e-6f && std::abs(packet[sample][3]-z/w)<.0001f &&
                            std::abs(packet[sample][3]-refraction[2][sample*2+1])<.0001f,
                            "full production multiply and divide agree with matrix and untouched refraction pass");
                    }
                }
                // Live order: consume retired reconstruction, run reverse
                // depth/normal controls, then replace that SAME one-shot sparse
                // owner for coordinates. A fresh local owner alone misses the
                // integration failure observed in frame 9612 (E_INVALIDARG).
                require(reconstructionRead.create(device,17)==E_INVALIDARG,
                    "retired reconstruction sparse owner still rejects duplicate creation");
                WaterReconstructionPacket retainedReconstruction{};
                for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(reconstructionRead.copy(0,plane,retainedReconstruction[plane])),
                        "rejected sparse recreation preserves already-retired reconstruction results");
                require(validWaterReconstructionPacket(retainedReconstruction),"preserved reconstruction remains valid");
                require(SUCCEEDED(termRenderer.recordDepthControl(depthInputs)) && SUCCEEDED(termRenderer.submit()) &&
                    SUCCEEDED(termRenderer.wait(30000)),"reverse depth control retires before coordinate reuse");
                require(SUCCEEDED(termRenderer.recordExplicitNormal(explicitInputs)) && SUCCEEDED(termRenderer.submit()) &&
                    SUCCEEDED(termRenderer.wait(30000)),"reverse normal control retires before coordinate reuse");
                reconstructionRead={};
                require(SUCCEEDED(reconstructionRead.create(device,17)),
                    "viewer replaces consumed retired sparse owner before coordinate creation");
                std::array<float,4> unsetCoordinate{{1,2,3,4}};
                require(reconstructionRead.copy(0,0,unsetCoordinate)==E_INVALIDARG && unsetCoordinate==std::array<float,4>{},
                    "replacement sparse owner clears all stale recorded slots and output");
                require(SUCCEEDED(termRenderer.record(termSource,contactView,false,false,false,false,false,false,true)),
                    "coordinate raster resumes after retired tiny controls without stale output state");
                for(unsigned point=0;point<17;++point) for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(reconstructionRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        point,plane,point%2?9:6,point%2?10:5)),"replacement sparse owner records all seventeen coordinate points");
                require(SUCCEEDED(primaryReads[0].create(device,termRenderer.output(0),view.width,view.height)) &&
                    SUCCEEDED(primaryReads[0].record(termRenderer.readbackCommands(),termRenderer.output(0))),
                    "fresh viewer color-gate readback after reverse-control output invalidation");
                std::array<CloudReadback,4> reusedCoordinatePrimary;
                for(unsigned plane=0;plane<4;++plane) {
                    auto* resource=plane==3?termRenderer.depthOutput():termRenderer.output(plane);
                    require(SUCCEEDED(reusedCoordinatePrimary[plane].create(device,resource,view.width,view.height)) &&
                        SUCCEEDED(reusedCoordinatePrimary[plane].record(termRenderer.readbackCommands(),resource)),
                        "reused coordinate pass independent MRT/depth oracle");
                }
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),
                    "reused coordinate sparse owner and fresh color copy retire together");
                for(unsigned point=0;point<17;++point) {
                    WaterCoordinatePacket packet{},expected{};
                    for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(reconstructionRead.copy(point,plane,packet[plane])) &&
                            SUCCEEDED(coordinateRead.copy(point%2,plane,expected[plane])),
                            "all replacement coordinate slots map after retirement");
                    require(validWaterCoordinatePacket(packet) && packet==expected,
                        "live-order replacement coordinates equal previously verified independent pass");
                }
                require(SUCCEEDED(primaryReads[0].inspect(freshColor)) && freshColor.hash==originalHashes[0],
                    "live-order fresh coordinate color gate preserves original color bits");
                for(unsigned plane=0;plane<4;++plane) {
                    CloudReadbackStats measured;
                    require(SUCCEEDED(reusedCoordinatePrimary[plane].inspect(measured)) &&
                        measured.hash==(plane==3?originalDepthHash:originalHashes[plane]),
                        "live-order sparse replacement preserves all MRT and depth hashes over seven fade fixtures");
                }

                // A second retired sparse reuse exercises the viewer's new
                // shadow pass after coordinates, including all 85 slots.
                reconstructionRead={};
                require(SUCCEEDED(reconstructionRead.create(device,17)) &&
                    SUCCEEDED(termRenderer.record(termSource,contactView,false,false,false,false,false,false,false,true)),
                    "isolated shadow stage pipeline after retired coordinate pass");
                for(unsigned point=0;point<17;++point) for(unsigned plane=0;plane<5;++plane)
                    require(SUCCEEDED(reconstructionRead.record(termRenderer.readbackCommands(),termRenderer.termOutput(plane),
                        point,plane,point%2?9:6,point%2?10:5)),"seventeen shadow stage points copied");
                std::array<CloudReadback,4> shadowPrimary;
                for(unsigned plane=0;plane<4;++plane) {
                    auto* resource=plane==3?termRenderer.depthOutput():termRenderer.output(plane);
                    require(SUCCEEDED(shadowPrimary[plane].create(device,resource,view.width,view.height)) &&
                        SUCCEEDED(shadowPrimary[plane].record(termRenderer.readbackCommands(),resource)),
                        "fresh shadow color and MRT/depth oracle");
                }
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"shadow stage copies retire");
                for(unsigned point=0;point<17;++point) {
                    WaterShadowPacket packet{};
                    for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(reconstructionRead.copy(point,plane,packet[plane])),"shadow sparse planes readable");
                    std::array<float,4> originalFactors{};
                    require(SUCCEEDED(termReads[3].copyRgbaPixel(point%2?9:6,point%2?10:5,originalFactors,true)) &&
                        validWaterShadowPacket(packet) && packet[4][3]==originalFactors[3],
                        "shadow final factor agrees with original independent term pass");
                    float weighted=0,weights=0;
                    for(unsigned cascade=0;cascade<4;++cascade) if(packet[3][cascade]>=0) {
                        weighted+=packet[2][cascade]*packet[3][cascade]; weights+=packet[2][cascade];
                    }
                    require(weights>0 && std::abs(weighted/weights-packet[4][2])<1e-6f &&
                        packet[4][2]==packet[4][3],"near fixture independently reconstructs pre-contact PCF and disabled contact");
                }
                for(unsigned plane=0;plane<4;++plane) {
                    CloudReadbackStats measured;
                    require(SUCCEEDED(shadowPrimary[plane].inspect(measured)) &&
                        measured.hash==(plane==3?originalDepthHash:originalHashes[plane]),
                        "shadow stage instrumentation preserves all MRT and depth hashes over seven fixtures");
                }
                require(SUCCEEDED(termRenderer.record(termSource,contactView)) &&
                    FAILED(termRenderer.copyDepthControl(0,depthResult)) && FAILED(termRenderer.copyProjectionControl(0,projectionResult)),
                    "normal rendering resumes after controls and invalidates stale results");
                std::array<CloudReadback,3> resumedReads;
                for(unsigned plane=0;plane<3;++plane)
                    require(SUCCEEDED(resumedReads[plane].create(device,termRenderer.output(plane),view.width,view.height)) &&
                        SUCCEEDED(resumedReads[plane].record(termRenderer.readbackCommands(),termRenderer.output(plane))),
                        "normal pass readback after explicit control");
                require(SUCCEEDED(termRenderer.submit()) && SUCCEEDED(termRenderer.wait(30000)),"resumed normal pass retires");
                for(unsigned plane=0;plane<3;++plane) {
                    CloudReadbackStats resumed;
                    require(SUCCEEDED(resumedReads[plane].inspect(resumed)) && resumed.hash==originalHashes[plane],
                        "explicit control preserves resumed primary MRT bits");
                }
                if(fadeCase==0) {
                    WaterShadowSnapshot poissonShadow;
                    require(poissonShadow.capture(source.identity().frame,source.identity().revision,
                        contactShadow.cascades(),darkMatrices,{{8.f,32.f,96.f,256.f}},
                        {{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{8.f,8.f}},0.f,0.f,true,false,true,
                        1.f,contactProjection,contactInverseProjection)==WaterShadowCheck::Ready,
                        "independent Poisson coordinate/bias/rotation fixture");
                    WaterRenderer inputRenderer;
                    WaterGraphicsPipeline invalidInput;
                    require(FAILED(invalidInput.create(device,termConfig,nullptr,false,false,false,false,false,false,false,false,false,true)) &&
                        FAILED(invalidInput.create(device,termConfig,nullptr,true,false,false,false,false,false,false,false,true,true)),
                        "Poisson input PSO requires terms and rejects aliased diagnostic selectors");
                    require(SUCCEEDED(inputRenderer.create(device,queue,termConfig,termSource,&diagnostics,
                        &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                        &irradiance,&poissonShadow,false,true)),"Poisson input renderer owns complete source");
                    require(FAILED(inputRenderer.record(termSource,contactView,false,false,false,false,false,false,false,true,true)),
                        "Poisson input renderer rejects aliased selectors without poisoning original rendering");
                    WaterFrameView rotationView=contactView;
                    rotationView.matrices[0].glModelViewProjection={{1,0,0,0, 0,1,0,0, 0,0,2,-1, 0,0,0,1}};
                    rotationView.matrices[0].glClipCaptured=true;
                    WaterGraphicsPipeline invalidRotation;
                    require(FAILED(invalidRotation.create(device,termConfig,nullptr,false,false,false,false,false,false,false,false,false,false,true)) &&
                        FAILED(invalidRotation.create(device,termConfig,nullptr,true,false,false,false,false,false,false,false,false,true,true)) &&
                        FAILED(inputRenderer.record(termSource,contactView,false,false,false,false,false,false,false,false,false,true)) &&
                        FAILED(inputRenderer.record(termSource,rotationView,false,false,true,false,false,false,false,false,false,true)),
                        "shadow-only reference requires original matrix provenance, terms and an isolated selector");
                    std::array<std::uint64_t,4> hashes{};
                    std::array<std::array<std::array<float,4>,5>,17> originalTerms{};
                    for(unsigned pass=0;pass<5;++pass) {
                        require(SUCCEEDED(inputRenderer.record(termSource,pass==3?rotationView:contactView,false,false,false,false,false,false,false,false,pass==1,pass==3)),
                            "original -> shadow inputs -> original -> shadow-only GL reference -> original retired reuse");
                        WaterSparseReadback inputRead;
                        if(pass==0 || pass==1 || pass==3) {
                            require(SUCCEEDED(inputRead.create(device,17)),"bounded Poisson inputs owner");
                            for(unsigned point=0;point<17;++point) for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(inputRead.record(inputRenderer.readbackCommands(),inputRenderer.termOutput(plane),
                                    point,plane,point%2?9:6,point%2?10:5)),"seventeen Poisson input points copy all five planes");
                        }
                        std::array<CloudReadback,4> reads;
                        for(unsigned plane=0;plane<4;++plane) {
                            auto* resource=plane==3?inputRenderer.depthOutput():inputRenderer.output(plane);
                            require(SUCCEEDED(reads[plane].create(device,resource,view.width,view.height)) &&
                                SUCCEEDED(reads[plane].record(inputRenderer.readbackCommands(),resource)),"independent Poisson MRT/depth gate");
                        }
                        require(SUCCEEDED(inputRenderer.submit()) && SUCCEEDED(inputRenderer.wait(30000)),"Poisson input pass retires");
                        for(unsigned plane=0;plane<4;++plane) {
                            CloudReadbackStats inputStats; require(SUCCEEDED(reads[plane].inspect(inputStats)),"Poisson primary oracle readable");
                            if(pass==0) hashes[plane]=inputStats.hash;
                            else require(hashes[plane]==inputStats.hash,"Poisson input diagnostics preserve MRT/depth bits and resumed production");
                        }
                        if(pass==1) for(unsigned point=0;point<17;++point) {
                            WaterShadowInputPacket packet{};
                            for(unsigned plane=0;plane<5;++plane) require(SUCCEEDED(inputRead.copy(point,plane,packet[plane])),"Poisson input sparse slots retired");
                            require(validWaterShadowInputPacket(packet) && packet[0][2]==.5f && packet[4][3]==0,
                                "constant matrix/reference and zero-depth final-shadow independent oracle");
                            const float slope=std::sqrt(std::max(1-packet[0][3]*packet[0][3],0.f))/packet[0][3];
                            const float bias=std::clamp(slope,0.f,2.5f)*(.75f/8);
                            require(std::abs(packet[1][0]-slope)<1e-5f && std::abs(packet[1][1]-bias)<1e-6f &&
                                std::abs(packet[1][2]-(.5f-bias))<1e-6f,"independent slope/bias/compare-depth oracle");
                            require(std::abs(packet[3][0]-std::cos(packet[1][3]))<1e-5f &&
                                std::abs(packet[3][1]-std::sin(packet[1][3]))<1e-5f &&
                                packet[3][2]==.15625f && packet[3][3]==.15625f,"rotation basis and filter-radius CPU oracle");
                            const float x=(-.94201624f*packet[3][0]+.39906216f*packet[3][1])*.15625f+packet[0][0];
                            const float y=(-.94201624f*packet[3][1]-.39906216f*packet[3][0])*.15625f+packet[0][1];
                            require(std::abs(packet[4][0]-x)<1e-6f && std::abs(packet[4][1]-y)<1e-6f && packet[4][2]==packet[1][2],
                                "actual first sampler coordinate follows exported matrix/bias/rotation stages");
                        }
                        if(pass==0 || pass==3) for(unsigned point=0;point<17;++point) {
                            std::array<std::array<float,4>,5> packet{};
                            for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(inputRead.copy(point,plane,packet[plane])),"shadow-reference original/candidate retired term copies");
                            if(pass==0) { originalTerms[point]=packet; continue; }
                            for(unsigned plane=0;plane<4;++plane)
                                require(packet[plane]==originalTerms[point][plane],
                                    "zero-depth fixture preserves all refraction/direct/reflection/factor terms exactly");
                            // Geometry has GL z=0, w=1: reference z=.2. UV is
                            // independent of scene depth and native z-remap.
                            const float ndcX=2*(float(point%2?9:6)+.5f)/view.width-1;
                            const float ndcY=2*(float(point%2?10:5)+.5f)/view.height-1;
                            require(std::abs(packet[4][0]-(ndcX/.2f*.5f+.5f))<=1e-6f &&
                                std::abs(packet[4][1]-(ndcY/.2f*.5f+.5f))<=1e-6f &&
                                packet[4][3]==1 && packet[4][2]>=0,"independent original GL clip UV/coverage/cascade-zero oracle");
                            auto fract=[](float value) { return value-std::floor(value); };
                            const float noise=packet[4][0]*view.width*.06711056f+packet[4][1]*view.height*.00583715f;
                            const float expectedAngle=fract(52.9829189f*fract(noise))*6.2831853f;
                            require(std::abs(packet[4][2]-expectedAngle)<=1e-4f,
                                "exported angle uses only original GL reference UV and independent IGN oracle");
                        }
                    }
                    std::cout<<"[PASS] Shadow-only GL reference: private CBV retirement/reuse, independent UV/angle, unchanged zero-depth MRT/depth/terms, missing-provenance and selector rejection"<<std::endl;
                    WaterFrameView stageView=rotationView;
                    // Nonconstant w=1+.3*x+.1*y, original GL z=2*z-1.
                    // Derive the native depth row forward, never reverse it.
                    auto& stageMatrices=stageView.matrices[0];
                    stageMatrices.glModelViewProjection[12]=.3f;
                    stageMatrices.glModelViewProjection[13]=.1f;
                    for(unsigned column=0;column<4;++column)
                        stageMatrices.modelViewProjection[8+column]=.5f*(stageMatrices.glModelViewProjection[8+column]+stageMatrices.glModelViewProjection[12+column]);
                    stageMatrices.modelViewProjection[12]=.3f; stageMatrices.modelViewProjection[13]=.1f;
                    require(stageMatrices.validReferenceClip(),"stage fixture original GL matrix and forward remap are congruent");
                    WaterGraphicsPipeline invalidStage;
                    require(FAILED(invalidStage.create(device,termConfig,nullptr,false,false,false,false,false,false,false,false,false,false,false,true)) &&
                        FAILED(invalidStage.create(device,termConfig,nullptr,true,false,false,false,false,false,false,false,false,false,true,true)) &&
                        FAILED(inputRenderer.record(termSource,contactView,false,false,false,false,false,false,false,false,false,false,true)) &&
                        FAILED(inputRenderer.record(termSource,stageView,false,false,false,false,false,false,true,false,false,false,true)),
                        "reference stages require matrix provenance, terms and isolated non-substituting mode");
                    std::array<std::uint64_t,4> stageHashes{};
                    // Two distinct indexed draws: SV_PrimitiveID restarts at
                    // zero, while global IDs follow the concatenated indices.
                    std::array<WaterDrawSource,2> stageDraws{{draw,draw}};
                    stageDraws[0].indexCount=3;
                    stageDraws[1].resource+=1; stageDraws[1].indices=indices.data()+3;
                    stageDraws[1].indexCount=3;
                    WaterSnapshot stageSource;
                    require(stageSource.capture(termSource.identity(),stageDraws.data(),stageDraws.size(),
                        termTextures.data(),termTextures.size(),termParameters)==WaterCheck::Ready,
                        "two-draw ownership fixture retains complete concatenated triangle order");
                    WaterFrameView ownershipView=stageView;
                    ownershipView.matrices.push_back(stageMatrices);
                    WaterRenderer stageRenderer;
                    require(SUCCEEDED(stageRenderer.create(device,queue,termConfig,stageSource,&diagnostics,
                        &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                        &irradiance,&poissonShadow,false,true)),"ownership renderer admits two distinct draws");
                    bool retainedOriginal=true;
                    require(FAILED(stageRenderer.recordOriginalReplay(stageSource,ownershipView,retainedOriginal)) && !retainedOriginal,
                        "original replay requires an established original target set and clears identity proof");
                    for(unsigned pass=0;pass<3;++pass) {
                        require(SUCCEEDED(stageRenderer.record(stageSource,ownershipView,false,false,false,false,false,false,false,false,false,false,pass==1)),
                            "original -> reference arithmetic stages -> original nonconstant-w retirement");
                        WaterSparseReadback stageRead;
                        if(pass==1) {
                            require(SUCCEEDED(stageRead.create(device,17)),"bounded reference stages readback");
                            for(unsigned point=0;point<17;++point) for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(stageRead.record(stageRenderer.readbackCommands(),stageRenderer.termOutput(plane),
                                    point,plane,point==16?0:point%2?9:6,point==16?15:point%2?10:5)),"reference stages five-plane sparse copy");
                        }
                        std::array<CloudReadback,4> stageReads;
                        for(unsigned plane=0;plane<4;++plane) {
                            auto* resource=plane==3?stageRenderer.depthOutput():stageRenderer.output(plane);
                            require(SUCCEEDED(stageReads[plane].create(device,resource,view.width,view.height)) &&
                                SUCCEEDED(stageReads[plane].record(stageRenderer.readbackCommands(),resource)),"reference stages primary/depth oracle");
                        }
                        require(SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)),"reference stages private constants/readbacks retire");
                        for(unsigned plane=0;plane<4;++plane) {
                            CloudReadbackStats measured;
                            require(SUCCEEDED(stageReads[plane].inspect(measured)) && measured.finite,"reference stages primary buffers readable");
                            if(pass==0) stageHashes[plane]=measured.hash;
                            else require(stageHashes[plane]==measured.hash,"reference stages preserve all three MRT and depth bits under varying-w perspective");
                        }
                        if(pass==1) for(unsigned point=0;point<17;++point) {
                            WaterReferenceStagePacket packet{};
                            for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(stageRead.copy(point,plane,packet[plane])),"reference stages mapped after retirement");
                            if(point==16) {
                                WaterFragmentOwnership uncovered;
                                require(packet==WaterReferenceStagePacket{} &&
                                    !decodeWaterFragmentOwnership(packet,stageSource.draws(),stageSource.indices().size(),uncovered) &&
                                    !uncovered.complete,"uncovered clear cannot claim primitive zero or draw zero");
                                continue;
                            }
                            require(validWaterReferenceStagePacket(packet),"reference stages finite, nonzero reference denominator and covered");
                            // Interpolation setup uses post-snap vertices, not
                            // ideal projective-plane intersections. Account for
                            // D3D's eight fractional raster bits explicitly.
                            std::array<double,4> vx{},vy{},vw{};
                            for(unsigned vertex=0;vertex<4;++vertex) {
                                const auto& p=vertices[vertex].position;
                                vw[vertex]=float(.3f*p[0]+.1f*p[1]+1);
                                vx[vertex]=std::round((double(p[0])/vw[vertex]*.5+.5)*view.width*256)/256;
                                vy[vertex]=std::round((double(p[1])/vw[vertex]*.5+.5)*view.height*256)/256;
                            }
                            const double px=double(point%2?9:6)+.5,py=double(point%2?10:5)+.5;
                            double x=0,y=0,expectedReciprocalW=0; bool covered=false; unsigned expectedPrimitive=0;
                            for(unsigned triangle=0;triangle<2 && !covered;++triangle) {
                                const unsigned a=indices[triangle*3],b=indices[triangle*3+1],c=indices[triangle*3+2];
                                const double denominator=(vy[b]-vy[c])*(vx[a]-vx[c])+(vx[c]-vx[b])*(vy[a]-vy[c]);
                                const double la=((vy[b]-vy[c])*(px-vx[c])+(vx[c]-vx[b])*(py-vy[c]))/denominator;
                                const double lb=((vy[c]-vy[a])*(px-vx[c])+(vx[a]-vx[c])*(py-vy[c]))/denominator;
                                const double lc=1-la-lb;
                                if(la<0 || lb<0 || lc<0) continue;
                                const double reciprocalW=la/vw[a]+lb/vw[b]+lc/vw[c];
                                expectedReciprocalW=reciprocalW;
                                x=(la*vertices[a].position[0]/vw[a]+lb*vertices[b].position[0]/vw[b]+lc*vertices[c].position[0]/vw[c])/reciprocalW;
                                y=(la*vertices[a].position[1]/vw[a]+lb*vertices[b].position[1]/vw[b]+lc*vertices[c].position[1]/vw[c])/reciprocalW;
                                covered=true; expectedPrimitive=triangle;
                            }
                            require(covered,"snapped CPU triangles independently cover every sparse fixture point");
                            require(std::abs(double(packet[2][3])-1./expectedReciprocalW)<1e-6 &&
                                std::abs(double(packet[2][3])-expectedReciprocalW)>.01,
                                "actual native PS position W is harmonic W, not GL reciprocal W, with varying clip W");
                            WaterFragmentOwnership ownership;
                            require(decodeWaterFragmentOwnership(packet,stageSource.draws(),stageSource.indices().size(),ownership) &&
                                ownership.primitive==expectedPrimitive && ownership.draw==expectedPrimitive &&
                                ownership.localPrimitive==0,
                                "actual SV_PrimitiveID agrees with independent interior triangle coverage");
                            for(unsigned plane=0;plane<3;++plane)
                                require(std::abs(packet[plane][0]-x)<1e-6 && std::abs(packet[plane][1]-y)<1e-6 &&
                                    std::abs(packet[plane][2]-.2f)<1e-6,"independent snapped barycentric reference oracle with nonconstant w");
                            for(unsigned plane=3;plane<5;++plane) for(unsigned mode=0;mode<2;++mode)
                                require(std::abs(packet[plane][mode*2]-(x/double(.2f)*.5+.5))<1e-5 &&
                                    std::abs(packet[plane][mode*2+1]-(y/double(.2f)*.5+.5))<1e-5,
                                    "perspective/linear homogeneous UV and both vertex paths match independent snapped barycentric oracle");
                        }
                    }
                    // Same-bytecode ORIGINAL controls: direct repeats before
                    // interpolation and restoration after its changed interface.
                    // Full bytes, not the preceding fixture's hashes, are the oracle.
                    const std::array<unsigned,46> expectedExportMasks{0,0,0,3,12,16,31,15,19,28,14,13,11,7,6,2,4,6,6,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,6,0,0};
                    const std::array<unsigned,46> expectedWave1Components{0,0,0,3,0,0,3,3,3,0,3,0,3,3,3,3,0,1,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
                    require(expectedExportMasks.size()==waterObserverIsolationCount,"all selectors have an explicit export-mask oracle");
                    for(unsigned factor=0;factor<waterObserverIsolationCount;++factor) {
                        const auto mode=static_cast<WaterObserverIsolation>(factor+1);
                        const bool positive=mode==WaterObserverIsolation::PixelFull;
                        require(waterObserverDirectProduct(mode)==(factor==40 || factor==41) &&
                            waterObserverReflectionProduct(mode)==(factor==42 || factor==43) &&
                            waterObserverLightProduct(mode)==(factor>=40),"six appended light controls only");
                        if(factor>=40) {
                            const char* lightPolicy=factor<42?"color-direct-product-grouped":factor<44?
                                "color-reflection-product-grouped":factor==44?"color-direct-contribution-zero":
                                "color-reflection-contribution-zero";
                            std::string live,offline,rejected="stale";
                            require(waterObserverLightProductSource(nativeWaterShader(),mode,live) &&
                                waterOfflineLightProductSource(nativeWaterShader(),lightPolicy,offline) && live==offline,
                                "light runtime source matches independent offline whole-source oracle");
                            require(!waterObserverLightProductSource(nullptr,mode,rejected) && rejected.empty() &&
                                !waterObserverLightProductSource("missing",mode,rejected) && rejected.empty() &&
                                !waterObserverLightProductSource(live.c_str(),mode,rejected) && rejected.empty() &&
                                !waterObserverLightProductSource((std::string(nativeWaterShader())+live).c_str(),mode,rejected) && rejected.empty() &&
                                !waterObserverLightProductSource((std::string(nativeWaterShader())+nativeWaterShader()).c_str(),mode,rejected) && rejected.empty() &&
                                !waterObserverLightProductSource(nativeWaterShader(),WaterObserverIsolation::None,rejected) && rejected.empty() &&
                                !waterObserverLightProductSource(nativeWaterShader(),static_cast<WaterObserverIsolation>(99),rejected) && rejected.empty(),
                                "light atomic source guards: null/missing/duplicate/reapplication/invalid clear output");
                        }
                        require(waterObserverPreciseDiffuse(mode)==(factor==20 || factor==21),
                            "only the two broad private precision selectors change diffuse declaration policy");
                        require(waterObserverPreciseWaveSum(mode)==(factor==22 || factor==23),
                            "only the two added wave selectors change wave-sum declaration policy");
                        require(waterObserverPreciseNormalizedWave(mode)==(factor==24 || factor==25),
                            "only the two normalization selectors change normalized-wave declaration policy");
                        require(waterObserverPreciseSurfaceNormal(mode)==(factor==26 || factor==27),
                            "only the two surface-normal selectors change surface-normal declaration policy");
                        require(waterObserverPreciseViewVector(mode)==(factor==28 || factor==29),
                            "only the two view-vector selectors change view-vector declaration policy");
                        require(waterObserverPreciseWorldView(mode)==(factor==30 || factor==31),
                            "only the two world-view selectors change production world-view normalization policy");
                        require(waterObserverOutputFieldOrder(mode)==(factor==32 || factor==33),
                            "only the two appended field-order selectors change declaration order, never precision");
                        require(waterObserverNormalGradients(mode)==(factor==34 || factor==35),
                            "only the two appended gradient selectors change the six normal-map sampling calls");
                        require(waterObserverNormalSamplePrecision(mode)==(factor==36 || factor==37),
                            "only the two appended normal-sample selectors qualify six sample-remap declarations");
                        require(waterObserverShorelineMad(mode)==(factor==38 || factor==39),
                            "only the two appended terminal MAD selectors change the last color assignment");
                        require(waterObserverConstantZeroWave1Export(mode)==(factor==19 || factor==21 || factor==23 || factor==25 || factor==27 || factor==29 || factor==31 || factor==33 || factor==35 || factor==37 || factor==39 || factor==41 || factor==43),
                            "only the ordinary/precise literal-zero selectors claim entire bit2 zero export");
                        require(waterObserverExportMask(mode)==expectedExportMasks[factor],
                            "whole and split export masks map to their exact intended MRT fields");
                        require(waterObserverWave1Components(mode)==expectedWave1Components[factor],
                            "whole/split/constant exports have independent literal component-mask oracles");
                        require(waterObserverOmittedWaveLinearExportMask(mode)==(factor>=10 && factor<14?1u<<(factor-10):0u),
                            "only the four omission selectors report one removed mask15 export; minimal/singletons report none");
                        require(waterObserverFactorAgreement(mode,true,true,true,true,true) &&
                            !waterObserverFactorAgreement(mode,false,true,true,true,true),
                            "completed agreement cannot be claimed by an unavailable factor");
                        require(waterObserverFactorAgreement(mode,true,!positive,!positive,positive,positive) &&
                            !waterObserverFactorAgreement(mode,true,positive,positive,!positive,!positive),
                            "full positive uses immutable observer; all other factors require immutable original");
                        require(!waterObserverFactorAgreement(mode,true,true,false,true,false),
                            "color alone cannot waive the expected exact depth");
                    }
                    require(!waterObserverFactorAgreement(WaterObserverIsolation::None,true,true,true,true,true) &&
                        !waterObserverFactorAgreement(static_cast<WaterObserverIsolation>(99),true,true,true,true,true),
                        "none/invalid selector cannot claim positive agreement");
                    require(waterObserverWave1Components(WaterObserverIsolation::None)==0 &&
                        waterObserverWave1Components(static_cast<WaterObserverIsolation>(99))==0,
                        "none/invalid selector cannot claim a split component export");
                    require(!waterObserverPreciseDiffuse(WaterObserverIsolation::None) &&
                        !waterObserverPreciseDiffuse(static_cast<WaterObserverIsolation>(99)) &&
                        !waterObserverPreciseWaveSum(WaterObserverIsolation::None) &&
                        !waterObserverPreciseWaveSum(static_cast<WaterObserverIsolation>(99)) &&
                        !waterObserverPreciseNormalizedWave(WaterObserverIsolation::None) &&
                        !waterObserverPreciseNormalizedWave(static_cast<WaterObserverIsolation>(99)) &&
                        !waterObserverPreciseSurfaceNormal(WaterObserverIsolation::None) &&
                        !waterObserverPreciseSurfaceNormal(static_cast<WaterObserverIsolation>(99)) &&
                        !waterObserverPreciseViewVector(WaterObserverIsolation::None) &&
                        !waterObserverPreciseViewVector(static_cast<WaterObserverIsolation>(99)) &&
                        !waterObserverPreciseWorldView(WaterObserverIsolation::None) &&
                        !waterObserverPreciseWorldView(static_cast<WaterObserverIsolation>(99)),
                        "invalid/default selectors do not activate precision policy");
                    const std::string immutableShaderSource=nativeWaterShader();
                    require(!waterObserverOutputFieldOrder(WaterObserverIsolation::None) &&
                        !waterObserverOutputFieldOrder(static_cast<WaterObserverIsolation>(99)),"invalid/default field-order policy disabled");
                    std::string fieldSource,fieldOracle=immutableShaderSource;
                    const std::string fieldMarker="float4 termDirect:SV_Target4; float4 termReflection:SV_Target5;";
                    fieldOracle.replace(fieldOracle.find(fieldMarker),fieldMarker.size(),
                        "float4 termReflection:SV_Target5; float4 termDirect:SV_Target4;");
                    require(waterObserverOutputFieldOrderSource(nativeWaterShader(),fieldSource) && fieldSource==fieldOracle &&
                        immutableShaderSource==nativeWaterShader(),"private field-order source exactly matches independent literal oracle; default unchanged");
                    const auto appliedFieldSource=fieldSource;
                    require(!waterObserverOutputFieldOrderSource(nullptr,fieldSource) && fieldSource.empty() &&
                        !waterObserverOutputFieldOrderSource("missing",fieldSource) && fieldSource.empty() &&
                        !waterObserverOutputFieldOrderSource((fieldMarker+fieldMarker).c_str(),fieldSource) && fieldSource.empty() &&
                        !waterObserverOutputFieldOrderSource(appliedFieldSource.c_str(),fieldSource) && fieldSource.empty(),
                        "field-order null/missing/duplicate/reapplication rejects atomically");
                    require(!waterObserverNormalGradients(WaterObserverIsolation::None) &&
                        !waterObserverNormalGradients(static_cast<WaterObserverIsolation>(99)),"invalid/default normal-gradient policy disabled");
                    const std::array<const char*,6> gradientOriginal{{
                        "normalMap0.Sample(normalSampler0,input.bigWave)",
                        "normalMap0.Sample(normalSampler0,input.littleWave.xy)",
                        "normalMap0.Sample(normalSampler0,input.littleWave.zw)",
                        "normalMap1.Sample(normalSampler1,input.bigWave)",
                        "normalMap1.Sample(normalSampler1,input.littleWave.xy)",
                        "normalMap1.Sample(normalSampler1,input.littleWave.zw)"}};
                    const std::array<const char*,6> gradientReplacement{{
                        "normalMap0.SampleGrad(normalSampler0,input.bigWave,ddx(input.bigWave),ddy(input.bigWave))",
                        "normalMap0.SampleGrad(normalSampler0,input.littleWave.xy,ddx(input.littleWave.xy),ddy(input.littleWave.xy))",
                        "normalMap0.SampleGrad(normalSampler0,input.littleWave.zw,ddx(input.littleWave.zw),ddy(input.littleWave.zw))",
                        "normalMap1.SampleGrad(normalSampler1,input.bigWave,ddx(input.bigWave),ddy(input.bigWave))",
                        "normalMap1.SampleGrad(normalSampler1,input.littleWave.xy,ddx(input.littleWave.xy),ddy(input.littleWave.xy))",
                        "normalMap1.SampleGrad(normalSampler1,input.littleWave.zw,ddx(input.littleWave.zw),ddy(input.littleWave.zw))"}};
                    std::string gradientPolicySource,gradientOracle=immutableShaderSource;
                    for(unsigned call=0;call<6;++call) {
                        const std::string callMarker=gradientOriginal[call];
                        const auto position=gradientOracle.find(callMarker);
                        require(position!=std::string::npos,"gradient independent literal call exists");
                        gradientOracle.replace(position,callMarker.size(),gradientReplacement[call]);
                    }
                    require(waterObserverNormalGradientSource(nativeWaterShader(),gradientPolicySource) &&
                        gradientPolicySource==gradientOracle && immutableShaderSource==nativeWaterShader(),
                        "runtime normal-gradient source exactly matches independent six-literal oracle; default unchanged");
                    const auto appliedGradientSource=gradientPolicySource;
                    require(!waterObserverNormalGradientSource(nullptr,gradientPolicySource) && gradientPolicySource.empty() &&
                        !waterObserverNormalGradientSource(appliedGradientSource.c_str(),gradientPolicySource) && gradientPolicySource.empty(),
                        "normal-gradient null/reapplication rejects atomically");
                    for(unsigned call=0;call<6;++call) {
                        const std::string callMarker=gradientOriginal[call];
                        auto missing=immutableShaderSource,duplicate=immutableShaderSource;
                        missing.erase(missing.find(callMarker),callMarker.size());
                        duplicate+=callMarker;
                        require(!waterObserverNormalGradientSource(missing.c_str(),gradientPolicySource) && gradientPolicySource.empty() &&
                            !waterObserverNormalGradientSource(duplicate.c_str(),gradientPolicySource) && gradientPolicySource.empty(),
                            "each normal-gradient missing/duplicate call rejects without partial publication");
                    }
                    const std::array<const char*,6> sampleDeclarations{{
                        "float3 a0=normalMap0.Sample(normalSampler0,input.bigWave).xyz*2-1;",
                        "float3 a1=normalMap0.Sample(normalSampler0,input.littleWave.xy).xyz*2-1;",
                        "float3 a2=normalMap0.Sample(normalSampler0,input.littleWave.zw).xyz*2-1;",
                        "float3 b0=normalMap1.Sample(normalSampler1,input.bigWave).xyz*2-1;",
                        "float3 b1=normalMap1.Sample(normalSampler1,input.littleWave.xy).xyz*2-1;",
                        "float3 b2=normalMap1.Sample(normalSampler1,input.littleWave.zw).xyz*2-1;"}};
                    std::string samplePolicySource,samplePolicyOracle=immutableShaderSource;
                    for(const auto* declaration:sampleDeclarations) {
                        const auto position=samplePolicyOracle.find(declaration);
                        require(position!=std::string::npos,"sample precision independent literal declaration exists");
                        samplePolicyOracle.insert(position,"precise ");
                    }
                    require(waterObserverNormalSamplePreciseSource(nativeWaterShader(),samplePolicySource) &&
                        samplePolicySource==samplePolicyOracle && immutableShaderSource==nativeWaterShader(),
                        "runtime sample policy equals independent six-full-declaration oracle; default immutable");
                    const auto appliedSamplePolicy=samplePolicySource;
                    require(!waterObserverNormalSamplePreciseSource(nullptr,samplePolicySource) && samplePolicySource.empty() &&
                        !waterObserverNormalSamplePreciseSource(appliedSamplePolicy.c_str(),samplePolicySource) && samplePolicySource.empty() &&
                        !waterObserverNormalSamplePrecision(WaterObserverIsolation::None) &&
                        !waterObserverNormalSamplePrecision(static_cast<WaterObserverIsolation>(99)),
                        "sample policy null/reapplication/invalid selectors rejected atomically");
                    for(const auto* declaration:sampleDeclarations) {
                        const std::string marker=declaration;
                        auto missing=immutableShaderSource,duplicate=immutableShaderSource,qualified=immutableShaderSource;
                        missing.erase(missing.find(marker),marker.size()); duplicate+=marker;
                        qualified.insert(qualified.find(marker),"precise ");
                        require(!waterObserverNormalSamplePreciseSource(missing.c_str(),samplePolicySource) && samplePolicySource.empty() &&
                            !waterObserverNormalSamplePreciseSource(duplicate.c_str(),samplePolicySource) && samplePolicySource.empty() &&
                            !waterObserverNormalSamplePreciseSource(qualified.c_str(),samplePolicySource) && samplePolicySource.empty(),
                            "each sample missing/duplicate/qualified declaration rejects without partial publication");
                    }
                    const std::string terminalMarker="output.diffuse.rgb=saturate(lerp(refracted,output.diffuse.rgb,min(1,fade*60)));";
                    const std::string terminalReplacement="output.diffuse.rgb=saturate(mad(output.diffuse.rgb-refracted,min(1,fade*60),refracted));";
                    auto terminalOracle=immutableShaderSource;
                    const auto terminalPosition=terminalOracle.find(terminalMarker);
                    require(terminalPosition!=std::string::npos,"terminal MAD independent full assignment exists");
                    terminalOracle.replace(terminalPosition,terminalMarker.size(),terminalReplacement);
                    std::string terminalSource,offlineTerminal;
                    require(waterObserverShorelineMadSource(nativeWaterShader(),terminalSource) &&
                        terminalSource==terminalOracle &&
                        waterOfflineColorShape(nativeWaterShader(),"color-shoreline-mad",offlineTerminal) &&
                        terminalSource==offlineTerminal && immutableShaderSource==nativeWaterShader(),
                        "runtime terminal source equals independent literal/offline oracle; default immutable");
                    auto missingTerminal=immutableShaderSource,duplicateTerminal=immutableShaderSource;
                    missingTerminal.erase(terminalPosition,terminalMarker.size()); duplicateTerminal+=terminalMarker;
                    auto alreadyTerminal=immutableShaderSource; alreadyTerminal+=terminalReplacement;
                    require(!waterObserverShorelineMadSource(nullptr,terminalSource) && terminalSource.empty() &&
                        !waterObserverShorelineMadSource(missingTerminal.c_str(),terminalSource) && terminalSource.empty() &&
                        !waterObserverShorelineMadSource(duplicateTerminal.c_str(),terminalSource) && terminalSource.empty() &&
                        !waterObserverShorelineMadSource(alreadyTerminal.c_str(),terminalSource) && terminalSource.empty() &&
                        !waterObserverShorelineMadSource(terminalOracle.c_str(),terminalSource) && terminalSource.empty() &&
                        !waterObserverShorelineMad(WaterObserverIsolation::None) &&
                        !waterObserverShorelineMad(static_cast<WaterObserverIsolation>(99)),
                        "terminal null/missing/duplicate/already-transformed/reapplication invalid policies rejected atomically");
                    std::string precisionSource,independentPrecisionSource=immutableShaderSource;
                    const std::string precisionMarker="struct PSOut { float4 diffuse:SV_Target0;";
                    independentPrecisionSource.replace(independentPrecisionSource.find(precisionMarker),precisionMarker.size(),
                        "struct PSOut { precise float4 diffuse:SV_Target0;");
                    require(waterObserverPreciseSource(nativeWaterShader(),precisionSource) &&
                        precisionSource==independentPrecisionSource && immutableShaderSource==nativeWaterShader(),
                        "precision source is exactly one private declaration edit; shared/default HLSL immutable");
                    require(!waterObserverPreciseSource(nullptr,precisionSource) &&
                        !waterObserverPreciseSource("missing marker",precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseSource((precisionMarker+precisionMarker).c_str(),precisionSource) && precisionSource.empty(),
                        "null/missing/ambiguous precision markers fail without a shader publication");
                    const std::string wavePrecisionMarker="float3 waveRaw=(wave1+wave2*.4+wave3*.6)*.5;";
                    std::string independentWavePrecisionSource=immutableShaderSource;
                    independentWavePrecisionSource.insert(independentWavePrecisionSource.find(wavePrecisionMarker),"precise ");
                    require(waterObserverPreciseWaveSource(nativeWaterShader(),precisionSource) &&
                        precisionSource==independentWavePrecisionSource && immutableShaderSource==nativeWaterShader(),
                        "wave-only source is one exact private declaration edit; default and broad policies unchanged");
                    require(!waterObserverPreciseWaveSource(nullptr,precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseWaveSource("missing marker",precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseWaveSource((wavePrecisionMarker+wavePrecisionMarker).c_str(),precisionSource) && precisionSource.empty(),
                        "wave precision rejects null/missing/ambiguous declarations without publishing a shader");
                    const std::string normalizedWaveMarker="float3 wave=normalize(waveRaw);";
                    std::string independentNormalizedWaveSource=immutableShaderSource;
                    independentNormalizedWaveSource.insert(independentNormalizedWaveSource.find(normalizedWaveMarker),"precise ");
                    require(waterObserverPreciseNormalizedWaveSource(nativeWaterShader(),precisionSource) &&
                        precisionSource==independentNormalizedWaveSource && immutableShaderSource==nativeWaterShader(),
                        "normalized-wave precision edits only a private copy; original/default source unchanged");
                    require(!waterObserverPreciseNormalizedWaveSource(nullptr,precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseNormalizedWaveSource("missing marker",precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseNormalizedWaveSource((normalizedWaveMarker+normalizedWaveMarker).c_str(),precisionSource) && precisionSource.empty(),
                        "normalization precision rejects absent/duplicate/null markers without publication");
                    const std::string surfaceNormalMarker="float3 n=normalize(input.normal+float3(wave.xy*.35,wave.z*.15));";
                    std::string independentSurfaceNormalSource=immutableShaderSource;
                    independentSurfaceNormalSource.insert(independentSurfaceNormalSource.find(surfaceNormalMarker),"precise ");
                    require(waterObserverPreciseSurfaceNormalSource(nativeWaterShader(),precisionSource) &&
                        precisionSource==independentSurfaceNormalSource && immutableShaderSource==nativeWaterShader(),
                        "surface-normal precision edits only an exact private source copy");
                    require(!waterObserverPreciseSurfaceNormalSource(nullptr,precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseSurfaceNormalSource("missing marker",precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseSurfaceNormalSource((surfaceNormalMarker+surfaceNormalMarker).c_str(),precisionSource) && precisionSource.empty(),
                        "surface-normal precision rejects absent/duplicate/null source without publication");
                    const std::string viewVectorMarker="float3 viewVector=normalize(input.viewPosition);";
                    std::string independentViewVectorSource=immutableShaderSource;
                    independentViewVectorSource.insert(independentViewVectorSource.find(viewVectorMarker),"precise ");
                    require(waterObserverPreciseViewVectorSource(nativeWaterShader(),precisionSource) &&
                        precisionSource==independentViewVectorSource && immutableShaderSource==nativeWaterShader(),
                        "view-vector precision edits exactly one private source declaration");
                    require(!waterObserverPreciseViewVectorSource(nullptr,precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseViewVectorSource("missing marker",precisionSource) && precisionSource.empty() &&
                        !waterObserverPreciseViewVectorSource((viewVectorMarker+viewVectorMarker).c_str(),precisionSource) && precisionSource.empty(),
                        "view-vector precision rejects null/missing/duplicate declarations without publication");
                    const std::string worldViewMarker="float2 df=productionWaterFresnel(normalize(input.worldView),wave1,wave2,wave3,";
                    const std::string worldViewReplacement="precise float3 productionWorldView=normalize(input.worldView);\n                "
                        "float2 df=productionWaterFresnel(productionWorldView,wave1,wave2,wave3,";
                    std::string independentWorldViewSource=immutableShaderSource;
                    independentWorldViewSource.replace(independentWorldViewSource.find(worldViewMarker),worldViewMarker.size(),worldViewReplacement);
                    require(waterObserverPreciseWorldViewSource(nativeWaterShader(),precisionSource) &&
                        precisionSource==independentWorldViewSource && immutableShaderSource==nativeWaterShader(),
                        "world-view copy changes only the production helper argument and its precise local; default immutable");
                    std::string missingWorldView=immutableShaderSource;
                    missingWorldView.erase(missingWorldView.find(worldViewMarker),worldViewMarker.size());
                    for(const std::string& invalid:{missingWorldView,immutableShaderSource+worldViewMarker,
                        immutableShaderSource+"productionWorldView",independentWorldViewSource}) {
                        precisionSource="must be cleared";
                        require(!waterObserverPreciseWorldViewSource(invalid.c_str(),precisionSource) && precisionSource.empty(),
                            "world-view missing/duplicate/name-collision/already-edited source rejected atomically");
                    }
                    precisionSource="must be cleared";
                    require(!waterObserverPreciseWorldViewSource(nullptr,precisionSource) && precisionSource.empty(),
                        "world-view null source cannot publish a shader");
                    const bool positiveMatchesObserver=waterObserverFactorAgreement(WaterObserverIsolation::PixelFull,
                        true,false,true,true,true);
                    const bool differentObserverExactOriginal=waterFrameBitsEqual(std::vector<float>{0.0f},std::vector<float>{1.0f});
                    require(positiveMatchesObserver && !differentObserverExactOriginal &&
                        !(differentObserverExactOriginal && positiveMatchesObserver),
                        "positive agreement with a nonoriginal observer cannot waive separate original-observer gate");
                    for(unsigned clipped=0;clipped<2;++clipped) {
                        auto replayView=ownershipView;
                        if(clipped) for(auto& matrix:replayView.matrices) for(unsigned column=0;column<4;++column) {
                            matrix.modelViewProjection[column]*=3; matrix.glModelViewProjection[column]*=3;
                            matrix.modelViewProjection[4+column]*=3; matrix.glModelViewProjection[4+column]*=3;
                        }
                        std::array<CloudReadback,9> baselineReads;
                        std::array<CloudReadback,9> observerReads;
                        std::vector<float> originalColor,originalDepth;
                        std::vector<float> observerColor,observerDepth;
                        for(unsigned pass=0;pass<5+2*waterObserverExistingIsolationCount;++pass) {
                            bool retained=false;
                            if(pass==0) require(SUCCEEDED(stageRenderer.record(stageSource,replayView)),"original fixture before replay controls");
                            else if(pass==3) require(SUCCEEDED(stageRenderer.record(stageSource,replayView,
                                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true)),
                                "interpolation interface changes only the private companion path");
                            else if(pass==5 || pass==7) require(SUCCEEDED(stageRenderer.recordObserverIsolation(stageSource,replayView,
                                pass==5?WaterObserverIsolation::ConstantDelivery:WaterObserverIsolation::VertexInterface,retained)) && retained,
                                "factor control retains exact original PS and selected original/interpolation VS with shared observer root");
                            else if(pass>=9 && pass%2==1) require(SUCCEEDED(stageRenderer.recordObserverIsolation(stageSource,replayView,
                                static_cast<WaterObserverIsolation>(3+(pass-9)/2),retained)) && retained,
                                "pixel export group retains cached observer VS/root and compiles only private PS once");
                            else require(SUCCEEDED(stageRenderer.recordOriginalReplay(stageSource,replayView,retained)) && retained,
                                "cached original VS/PS/root/PSO and original targets reused without compilation");
                            if(pass>=5 && pass%2==1) {
                                const auto mode=static_cast<WaterObserverIsolation>(1+(pass-5)/2);
                                bool exactBytecode=false;
                                require(SUCCEEDED(stageRenderer.compareObserverIsolationPixelBytecode(mode,exactBytecode)),
                                    "owned pixel bytecode comparison is available independently of GPU output agreement");
                                if(mode==WaterObserverIsolation::PixelFull)
                                    std::cout<<"[INFO] Fresh full-mask PS bytecode exact cached observer="<<exactBytecode
                                        <<" clipped="<<clipped<<std::endl;
                            }
                            bool invalidProof=true;
                            require(FAILED(stageRenderer.recordOriginalReplay(stageSource,replayView,invalidProof)) && !invalidProof &&
                                stageRenderer.readbackCommands()!=nullptr,"second record cannot overwrite active original/companion commands");
                            invalidProof=true;
                            require(FAILED(stageRenderer.recordObserverIsolation(stageSource,replayView,
                                WaterObserverIsolation::VertexInterface,invalidProof)) && !invalidProof &&
                                stageRenderer.readbackCommands()!=nullptr,"factor selector cannot overwrite active original/companion commands");
                            std::array<CloudReadback,9> copies;
                            auto& reads=pass==0?baselineReads:pass==3?observerReads:copies;
                            for(unsigned plane=0;plane<9;++plane) {
                                auto* resource=plane<3?stageRenderer.output(plane):plane<8?stageRenderer.termOutput(plane-3):stageRenderer.depthOutput();
                                require(SUCCEEDED(reads[plane].create(device,resource,replayView.width,replayView.height)) &&
                                    SUCCEEDED(reads[plane].record(stageRenderer.readbackCommands(),resource)),"original controls copy all MRTs/terms/D32");
                            }
                            require(SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)),"original control retires before reuse");
                            if(pass==0) require(SUCCEEDED(reads[0].copyRgba32f(originalColor,true)) &&
                                SUCCEEDED(reads[8].copyR32f(originalDepth,true)),"immutable original color/depth decoded once");
                            else if(pass==3) require(SUCCEEDED(reads[0].copyRgba32f(observerColor,true)) &&
                                SUCCEEDED(reads[8].copyR32f(observerDepth,true)),"retired observer baseline retained independently of original restoration");
                            else if(pass!=3) {
                                for(unsigned plane=0;plane<9;++plane) {
                                    bool exact=false;
                                    const auto exportMode=pass>=9 && pass%2==1?
                                        static_cast<WaterObserverIsolation>(3+(pass-9)/2):WaterObserverIsolation::None;
                                    const unsigned mask=waterObserverExportMask(exportMode);
                                    const unsigned wave1Components=waterObserverWave1Components(exportMode);
                                    const bool selected=plane>=3 && plane<8 && (mask & (1u<<(plane-3)))!=0;
                                    const bool constantZero=exportMode==WaterObserverIsolation::PixelConstantZeroLinear0;
                                    const bool splitWave1=plane==4 && (wave1Components==1 || wave1Components==2 || constantZero);
                                    const bool pairedDisabledTerm=(mask==15 || mask==19 || mask==28 ||
                                        mask==14 || mask==13 || mask==11 || mask==7 || mask==6 || mask==2 || mask==4) &&
                                        plane>=3 && plane<8 && !selected;
                                    const HRESULT compareHr=(mask==31 || selected?observerReads[plane]:baselineReads[plane]).
                                        comparePixelBits(reads[plane],true,exact);
                                    bool splitComponentsExact=false;
                                    if(splitWave1) {
                                        std::vector<float> fullComponentValues,splitComponentValues;
                                        require(SUCCEEDED(compareHr) &&
                                            SUCCEEDED(observerReads[plane].copyRgba32f(fullComponentValues,true)) &&
                                            SUCCEEDED(reads[plane].copyRgba32f(splitComponentValues,true)) &&
                                            fullComponentValues.size()==splitComponentValues.size(),
                                            "split components decode from independent retired full-observer and control copies");
                                        splitComponentsExact=true;
                                        std::size_t selectedNonzeroComponents=0;
                                        std::size_t fullNonzeroComponents=0;
                                        for(std::size_t c=0;c<fullComponentValues.size();++c) {
                                            const bool componentSelected=(wave1Components & (c%4<2?1u:2u))!=0;
                                            const float componentOracle=componentSelected?fullComponentValues[c]:0.0f;
                                            splitComponentsExact=splitComponentsExact &&
                                                waterBaselineFloatBits(splitComponentValues[c])==waterBaselineFloatBits(componentOracle);
                                            selectedNonzeroComponents+=componentSelected && componentOracle!=0.0f;
                                            fullNonzeroComponents+=fullComponentValues[c]!=0.0f;
                                        }
                                        require(splitComponentsExact && (constantZero?
                                            fullNonzeroComponents>0 && !exact:selectedNonzeroComponents>0),
                                            "split selected components exact observer; constant/omitted components positive zero; nonvacuous comparison");
                                        std::cout<<"[INFO] Split wave1 export componentMask="<<wave1Components
                                            <<" constantZero="<<constantZero<<" clipped="<<clipped
                                            <<" selectedNonzeroComponents="<<selectedNonzeroComponents
                                            <<" fullNonzeroComponents="<<fullNonzeroComponents
                                            <<" selectedExactObserver=1 omittedComponentsPositiveZero=1 mainDepthAdmissionUnchanged=1"<<std::endl;
                                    }
                                    // Combined/omission/minimal/singleton PS liveness may perturb a remaining computed term,
                                    // even though its original expression is unchanged. Observe
                                    // it; do NOT use a term-plane tolerance to waive main/D32.
                                    if(pairedDisabledTerm) {
                                        std::vector<float> originalTerm,freshTerm;
                                        CloudReadbackStats pairedTermStats;
                                        require(SUCCEEDED(compareHr) && SUCCEEDED(reads[plane].inspect(pairedTermStats)) && pairedTermStats.finite &&
                                            SUCCEEDED(baselineReads[plane].copyRgba32f(originalTerm,true)) &&
                                            SUCCEEDED(reads[plane].copyRgba32f(freshTerm,true)) &&
                                            originalTerm.size()==freshTerm.size() &&
                                            waterFrameBitsEqual(originalTerm,freshTerm)==exact,
                                            "combined/omission/minimal/singleton disabled term finite, retired, correctly measured; bit agreement NOT assumed");
                                        std::size_t bitComponents=0; double maximumDelta=0;
                                        for(std::size_t c=0;c<originalTerm.size();++c) {
                                            bitComponents+=waterBaselineFloatBits(originalTerm[c])!=waterBaselineFloatBits(freshTerm[c]);
                                            maximumDelta=std::max(maximumDelta,std::abs(double(originalTerm[c])-freshTerm[c]));
                                        }
                                        std::cout<<"[INFO] Combined/omission/minimal/singleton disabled-term observation mask="<<mask<<" plane="<<plane
                                            <<" wave1ComponentMask="<<wave1Components<<" constantZero="<<constantZero
                                            <<" clipped="<<clipped<<" exactOriginal="<<exact
                                            <<" bitComponents="<<bitComponents<<" maximumDelta="<<maximumDelta
                                            <<" mainDepthAdmissionUnchanged=1"<<std::endl;
                                    }
                                    if(FAILED(compareHr) || (!exact && !pairedDisabledTerm && !splitComponentsExact))
                                        std::cout<<"[INFO] Export fixture mismatch pass="<<pass<<" mask="<<mask<<" plane="<<plane
                                            <<" clipped="<<clipped<<" hr="<<compareHr<<std::endl;
                                    require(SUCCEEDED(compareHr) && (exact || pairedDisabledTerm || splitComponentsExact),
                                        "full positive ALL nine planes exact observer; whole/split selected exports exact component oracle; main/D32 exact original; disabled terms observed separately");
                                }
                                std::vector<float> replayColor,replayDepth;
                                require(SUCCEEDED(reads[0].copyRgba32f(replayColor,true)) && SUCCEEDED(reads[8].copyR32f(replayDepth,true)),
                                    "replay control arrays become available only after retirement");
                                WaterBaselineTrace trace;
                                const std::vector<float> before(replayColor.size(),0);
                                const bool fullPositive=pass>=9 && pass%2==1 &&
                                    static_cast<WaterObserverIsolation>(3+(pass-9)/2)==WaterObserverIsolation::PixelFull;
                                const auto& expectedColor=fullPositive?observerColor:originalColor;
                                const auto& expectedDepth=fullPositive?observerDepth:originalDepth;
                                require(inspectWaterBaseline(expectedColor,replayColor,expectedDepth,replayDepth,before,originalColor,
                                    replayView.width,replayView.height,true,trace) && trace.exactRGBA && trace.exactDepth && trace.rgbaBitPixels==0,
                                    "decoded localization agrees with exact whole GPU byte comparisons");
                                if(pass>=4 && pass%2==0) {
                                    std::vector<float> retainedObserverColor,retainedObserverDepth;
                                    require(SUCCEEDED(observerReads[0].copyRgba32f(retainedObserverColor,true)) &&
                                        SUCCEEDED(observerReads[8].copyR32f(retainedObserverDepth,true)) &&
                                        waterFrameBitsEqual(observerColor,retainedObserverColor) &&
                                        waterFrameBitsEqual(observerDepth,retainedObserverDepth),
                                        "restoring original targets cannot overwrite cached observer RGBA/D32 readbacks");
                                    auto nonexactObserver=retainedObserverColor;
                                    nonexactObserver[0]=std::nextafter(nonexactObserver[0],1.0f);
                                    const bool observerExact=waterFrameBitsEqual(originalColor,nonexactObserver);
                                    require(!observerExact && !(observerExact && trace.exactRGBA && trace.exactDepth),
                                        "exact original restoration cannot admit a nonexact observer or rebase its original anchor");
                                    WaterBaselineTrace unavailable;
                                    require(!inspectWaterBaseline(originalColor,replayColor,originalDepth,replayDepth,before,originalColor,
                                        replayView.width,replayView.height,false,unavailable) && !unavailable.complete,
                                        "unretired restoration is unavailable, not zero-error agreement");
                                }
                            }
                            auto invalidView=replayView; ++invalidView.width; invalidProof=true;
                            require(FAILED(stageRenderer.recordOriginalReplay(stageSource,invalidView,invalidProof)) && !invalidProof,
                                "original replay cannot resize the original target set");
                            invalidProof=true;
                            require(FAILED(stageRenderer.recordObserverIsolation(stageSource,invalidView,
                                WaterObserverIsolation::ConstantDelivery,invalidProof)) && !invalidProof,
                                "factor control cannot resize original targets");
                            for(auto invalidMode:{WaterObserverIsolation::None,static_cast<WaterObserverIsolation>(99)}) {
                                invalidProof=true;
                                require(FAILED(stageRenderer.recordObserverIsolation(stageSource,replayView,invalidMode,invalidProof)) && !invalidProof,
                                    "none and invalid isolation selectors cannot publish identity proof");
                                bool invalidBytecode=true;
                                require(FAILED(stageRenderer.compareObserverIsolationPixelBytecode(invalidMode,invalidBytecode)) && !invalidBytecode,
                                    "invalid shader comparison cannot publish stale bytecode equality");
                            }
                            auto staleIdentity=stageSource.identity(); ++staleIdentity.frame;
                            WaterSnapshot staleSource;
                            require(staleSource.capture(staleIdentity,stageDraws.data(),stageDraws.size(),termTextures.data(),
                                termTextures.size(),termParameters)==WaterCheck::Ready,"stale frame is otherwise a valid source");
                            invalidProof=true;
                            require(FAILED(stageRenderer.recordOriginalReplay(staleSource,replayView,invalidProof)) && !invalidProof,
                                "original replay cannot claim a different capture frame");
                            invalidProof=true;
                            require(FAILED(stageRenderer.recordObserverIsolation(staleSource,replayView,
                                WaterObserverIsolation::VertexInterface,invalidProof)) && !invalidProof,
                                "factor control cannot claim a different capture frame");
                        }
                        // The precise pair has a SEPARATE immutable comparison.
                        // Its arithmetic is intentionally different from ORIGINAL;
                        // never rebase original/full admission onto this pair.
                        std::array<std::array<CloudReadback,9>,6> precisionPolicyBaselineReads;
                        std::array<std::vector<float>,6> precisionPolicyColors,precisionPolicyDepths;
                        const std::array<std::array<WaterObserverIsolation,2>,6> precisionModes{{
                            {WaterObserverIsolation::PixelPreciseComputed,WaterObserverIsolation::PixelPreciseConstantZeroLinear0},
                            {WaterObserverIsolation::PixelPreciseWaveComputed,WaterObserverIsolation::PixelPreciseWaveConstantZeroLinear0},
                            {WaterObserverIsolation::PixelPreciseNormalizedWaveComputed,WaterObserverIsolation::PixelPreciseNormalizedWaveConstantZeroLinear0},
                            {WaterObserverIsolation::PixelPreciseSurfaceNormalComputed,WaterObserverIsolation::PixelPreciseSurfaceNormalConstantZeroLinear0},
                            {WaterObserverIsolation::PixelPreciseViewVectorComputed,WaterObserverIsolation::PixelPreciseViewVectorConstantZeroLinear0},
                            {WaterObserverIsolation::PixelPreciseWorldViewComputed,WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0}}};
                        for(unsigned precisionPass=0;precisionPass<24;++precisionPass) {
                            const auto precisionPolicy=precisionPass/4,pairPass=precisionPass%4;
                            auto& precisionBaselineReads=precisionPolicyBaselineReads[precisionPolicy];
                            auto& precisionBaselineColor=precisionPolicyColors[precisionPolicy];
                            auto& precisionBaselineDepth=precisionPolicyDepths[precisionPolicy];
                            const bool restore=pairPass%2==1;
                            const auto mode=precisionModes[precisionPolicy][pairPass/2];
                            bool retained=false;
                            require(SUCCEEDED(restore?stageRenderer.recordOriginalReplay(stageSource,replayView,retained):
                                stageRenderer.recordObserverIsolation(stageSource,replayView,mode,retained)) && retained,
                                "precision pair and immediate original restoration retain existing VS/root and targets");
                            bool overwriteProof=true;
                            require(FAILED(stageRenderer.recordObserverIsolation(stageSource,replayView,mode,overwriteProof)) && !overwriteProof,
                                "precision selector cannot overwrite recorded commands");
                            std::array<CloudReadback,9> precisionCopies;
                            auto& precisionReads=pairPass==0?precisionBaselineReads:precisionCopies;
                            for(unsigned plane=0;plane<9;++plane) {
                                auto* resource=plane<3?stageRenderer.output(plane):plane<8?stageRenderer.termOutput(plane-3):stageRenderer.depthOutput();
                                require(SUCCEEDED(precisionReads[plane].create(device,resource,replayView.width,replayView.height)) &&
                                    SUCCEEDED(precisionReads[plane].record(stageRenderer.readbackCommands(),resource)),
                                    "precision pair retains independent nine-plane copies");
                            }
                            require(SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)),
                                "precision pair retires before inspecting/reusing/restoring resources");
                            std::vector<float> measuredColor,measuredDepth;
                            require(SUCCEEDED(precisionReads[0].copyRgba32f(measuredColor,true)) &&
                                SUCCEEDED(precisionReads[8].copyR32f(measuredDepth,true)),"precision pair retired color/D32 readable");
                            for(unsigned plane=0;plane<9;++plane) {
                                CloudReadbackStats precisePlaneStats;
                                require(SUCCEEDED(precisionReads[plane].inspect(precisePlaneStats)) && precisePlaneStats.finite,
                                    "all precise/restore main and diagnostic planes finite");
                                bool exact=false;
                                if(restore) require(SUCCEEDED(baselineReads[plane].comparePixelBits(precisionReads[plane],true,exact)) && exact,
                                    "immediate precision restoration exact ALL original MRT/terms/D32");
                                else if(pairPass==2 && (plane<3 || plane==8))
                                    require(SUCCEEDED(precisionBaselineReads[plane].comparePixelBits(precisionReads[plane],true,exact)) && exact,
                                        "controlled precision pair agrees on all main targets and D32 without rebasing original");
                                else if(pairPass==2 && plane==5)
                                    require(SUCCEEDED(observerReads[plane].comparePixelBits(precisionReads[plane],true,exact)) && exact,
                                        "precise zero bit4 uses unmodified cached observer varying");
                                if(pairPass==2 && plane==4) {
                                    std::vector<float> zeroValues,observerValues;
                                    require(SUCCEEDED(precisionReads[plane].copyRgba32f(zeroValues,true)) &&
                                        SUCCEEDED(observerReads[plane].copyRgba32f(observerValues,true)),"precise zero export independently decoded");
                                    std::size_t observerNonzero=0;
                                    for(std::size_t c=0;c<zeroValues.size();++c) {
                                        require(waterBaselineFloatBits(zeroValues[c])==waterBaselineFloatBits(0.0f),
                                            "precise bit2 export is positive literal zero, including covered/uncovered pixels");
                                        observerNonzero+=observerValues[c]!=0.0f;
                                    }
                                    require(observerNonzero>0,"precise zero export intervention is nonvacuous");
                                }
                            }
                            WaterBaselineTrace diagnosticTrace;
                            const std::vector<float> before(measuredColor.size(),0);
                            require(inspectWaterBaseline(originalColor,measuredColor,originalDepth,measuredDepth,before,originalColor,
                                replayView.width,replayView.height,true,diagnosticTrace) && diagnosticTrace.exactDepth &&
                                diagnosticTrace.alphaBitPixels==0 && diagnosticTrace.coverageAdded==0 && diagnosticTrace.coverageLost==0,
                                "precision color differences measured without waiving original alpha/coverage/D32");
                            std::cout<<"[INFO] Private precision fixture clipped="<<clipped<<" pass="<<precisionPass
                                <<" policy="<<precisionPolicy<<" pairPass="<<pairPass
                                <<" restore="<<restore<<" rgbBitPixelsOriginal="<<diagnosticTrace.rgbBitPixels
                                <<" broadColorDependencyPolicy="<<(precisionPolicy==0)<<" waveDependencyPolicy="<<(precisionPolicy==1)
                                <<" normalizedWaveDependencyPolicy="<<(precisionPolicy==2)
                                <<" surfaceNormalDependencyPolicy="<<(precisionPolicy==3)
                                <<" viewVectorDependencyPolicy="<<(precisionPolicy==4)
                                <<" worldViewDependencyPolicy="<<(precisionPolicy==5)
                                <<" originalNotRebased=1"<<std::endl;
                            if(pairPass==0) { precisionBaselineColor=measuredColor; precisionBaselineDepth=measuredDepth; }
                            if(pairPass==2) {
                                WaterBaselineTrace pairTrace;
                                require(inspectWaterBaseline(precisionBaselineColor,measuredColor,precisionBaselineDepth,measuredDepth,
                                    before,originalColor,replayView.width,replayView.height,true,pairTrace) &&
                                    pairTrace.exactRGBA && pairTrace.exactDepth,
                                    "precision pair decoded trace agrees with actual main/depth byte comparisons");
                            }
                            if(restore) for(unsigned retainedPolicy=0;retainedPolicy<=precisionPolicy;++retainedPolicy) {
                                std::vector<float> retainedColor,retainedDepth;
                                require(SUCCEEDED(precisionPolicyBaselineReads[retainedPolicy][0].copyRgba32f(retainedColor,true)) &&
                                    SUCCEEDED(precisionPolicyBaselineReads[retainedPolicy][8].copyR32f(retainedDepth,true)) &&
                                    waterFrameBitsEqual(retainedColor,precisionPolicyColors[retainedPolicy]) &&
                                    waterFrameBitsEqual(retainedDepth,precisionPolicyDepths[retainedPolicy]),
                                    "independent policy anchors survive all following controls and original restorations");
                            }
                        }
                        // Separate active production-world-view fixtures. The legacy
                        // fixtures above retain their scale=0 input unchanged. Here
                        // radianceFactor exposes a nonzero world-view contribution
                        // even when Schlick overwrites the helper Fresnel component.
                        for(unsigned schlick=0;schlick<2;++schlick) {
                            WaterParameters activeParameters=termParameters;
                            activeParameters.productionOptics=true;
                            activeParameters.pbrFresnel=schlick!=0;
                            activeParameters.fresnelScale=.63f; activeParameters.fresnelOffset=.09f;
                            WaterSnapshot activeSource;
                            require(activeSource.capture(stageSource.identity(),stageDraws.data(),stageDraws.size(),
                                termTextures.data(),termTextures.size(),activeParameters)==WaterCheck::Ready,
                                "active world-view fixture captures positive Fresnel scale and independent branch mode");
                            WaterRenderer activeRenderer;
                            require(SUCCEEDED(activeRenderer.create(device,queue,termConfig,activeSource,&diagnostics,
                                &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                                &irradiance,&poissonShadow,false,true)),"active world-view owns isolated resource-bearing renderer");
                            std::array<CloudReadback,9> activeOriginal,activeFull,activeComputed;
                            std::vector<float> activeOriginalColor,activeOriginalDepth,activeComputedColor,activeComputedDepth;
                            for(unsigned pass=0;pass<7;++pass) {
                                const bool restore=pass==2 || pass==4 || pass==6;
                                bool retained=false;
                                const auto mode=pass==3?WaterObserverIsolation::PixelPreciseWorldViewComputed:
                                    WaterObserverIsolation::PixelPreciseWorldViewConstantZeroLinear0;
                                if(pass==0) require(SUCCEEDED(activeRenderer.record(activeSource,replayView)),
                                    "active world-view records immutable original first");
                                else if(pass==1) require(SUCCEEDED(activeRenderer.record(activeSource,replayView,
                                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true)),
                                    "active world-view establishes separate cached full observer");
                                else require(SUCCEEDED(restore?activeRenderer.recordOriginalReplay(activeSource,replayView,retained):
                                    activeRenderer.recordObserverIsolation(activeSource,replayView,mode,retained)) && retained,
                                    "active world-view retains VS/root and restores original immediately after each control");
                                std::array<CloudReadback,9> activeCopies;
                                auto& reads=pass==0?activeOriginal:pass==1?activeFull:pass==3?activeComputed:activeCopies;
                                for(unsigned plane=0;plane<9;++plane) {
                                    auto* resource=plane<3?activeRenderer.output(plane):
                                        plane<8?activeRenderer.termOutput(plane-3):activeRenderer.depthOutput();
                                    require(SUCCEEDED(reads[plane].create(device,resource,replayView.width,replayView.height)) &&
                                        SUCCEEDED(reads[plane].record(activeRenderer.readbackCommands(),resource)),
                                        "active world-view copies all nine planes before retirement");
                                }
                                require(SUCCEEDED(activeRenderer.submit()) && SUCCEEDED(activeRenderer.wait(30000)),
                                    "active world-view command/readback retirement");
                                for(unsigned plane=0;plane<9;++plane) {
                                    CloudReadbackStats activeStats; bool exact=false;
                                    require(SUCCEEDED(reads[plane].inspect(activeStats)) && activeStats.finite,
                                        "all active world-view main/term/depth planes finite");
                                    if(restore) require(SUCCEEDED(activeOriginal[plane].comparePixelBits(reads[plane],true,exact)) && exact,
                                        "active world-view restores ALL original nine-plane bytes");
                                    if(pass==5 && plane==5) require(SUCCEEDED(activeFull[plane].comparePixelBits(reads[plane],true,exact)) && exact,
                                        "active world-view zero policy retains exact cached bit4 export");
                                }
                                std::vector<float> activeColor,activeDepth,activeNormalCoverage;
                                require(SUCCEEDED(reads[0].copyRgba32f(activeColor,true)) &&
                                    SUCCEEDED(reads[2].copyRgba32f(activeNormalCoverage,true)) &&
                                    SUCCEEDED(reads[8].copyR32f(activeDepth,true)),
                                    "active world-view whole RGBA/normal-coverage/D32 decoded");
                                if(pass==0) {
                                    activeOriginalColor=activeColor; activeOriginalDepth=activeDepth;
                                    std::vector<float> reflection;
                                    require(SUCCEEDED(reads[5].copyRgba32f(reflection,true)),
                                        "active original radiance factor independently readable");
                                    std::size_t contributions=0,activeCovered=0;
                                    for(std::size_t pixel=0;pixel<activeDepth.size();++pixel) {
                                        const float coverage=activeNormalCoverage[pixel*4+3];
                                        if(coverage<=0.f) continue;
                                        ++activeCovered;
                                        require(std::abs(coverage-.34f)<=1.f/65535.f,
                                            "active world-view uses the actual normal-target raster marker");
                                        contributions+=std::abs(reflection[pixel*4+3]-activeParameters.fresnelOffset)>1e-4f;
                                    }
                                    require(activeCovered>0 && contributions>0,
                                        "nonzero world-view factor export survives either PBR branch on independently covered pixels");
                                    std::cout<<"[INFO] Active world-view clipped="<<clipped<<" schlick="<<schlick
                                        <<" nonzeroRadianceFactorPixels="<<contributions<<std::endl;
                                } else if(pass==3 || pass==5) {
                                    const std::vector<float> before(activeColor.size(),0.f);
                                    WaterBaselineTrace originalTrace;
                                    require(inspectWaterBaseline(activeOriginalColor,activeColor,activeOriginalDepth,activeDepth,before,activeOriginalColor,
                                        replayView.width,replayView.height,true,originalTrace) && originalTrace.exactDepth &&
                                        originalTrace.alphaBitPixels==0 && originalTrace.coverageAdded==0 && originalTrace.coverageLost==0,
                                        "active world-view measures original RGB without waiving alpha/coverage/D32");
                                    if(pass==3) { activeComputedColor=activeColor; activeComputedDepth=activeDepth; }
                                    if(pass==5) {
                                        bool exactColor=false,exactDepth=false;
                                        WaterBaselineTrace pairTrace;
                                        require(SUCCEEDED(activeComputed[0].comparePixelBits(reads[0],true,exactColor)) &&
                                            SUCCEEDED(activeComputed[8].comparePixelBits(reads[8],true,exactDepth)) &&
                                            inspectWaterBaseline(activeComputedColor,activeColor,activeComputedDepth,activeDepth,before,activeOriginalColor,
                                                replayView.width,replayView.height,true,pairTrace) &&
                                            pairTrace.exactRGBA==exactColor && pairTrace.exactDepth==exactDepth && exactDepth,
                                            "active pair trace agrees with whole raw RGBA/D32 comparisons; NONEXACT color is evidence not admission");
                                        std::vector<float> zero,full;
                                        require(SUCCEEDED(reads[4].copyRgba32f(zero,true)) && SUCCEEDED(activeFull[4].copyRgba32f(full,true)),
                                            "active world-view positive-zero export decoded independently");
                                        std::size_t fullNonzero=0;
                                        for(std::size_t c=0;c<zero.size();++c) {
                                            require(waterBaselineFloatBits(zero[c])==waterBaselineFloatBits(0.f),
                                                "active world-view whole bit2 export is positive literal zero");
                                            fullNonzero+=full[c]!=0.f;
                                        }
                                        require(fullNonzero>0,"active world-view zero export intervention nonvacuous");
                                        std::cout<<"[INFO] Active world-view pair clipped="<<clipped<<" schlick="<<schlick
                                            <<" rgbBitPixelsOriginal="<<originalTrace.rgbBitPixels
                                            <<" rgbBitPixelsPair="<<pairTrace.rgbBitPixels<<" exactPairRGBA="<<exactColor
                                            <<" exactPairDepth="<<exactDepth<<" originalNotRebased=1"<<std::endl;
                                    }
                                }
                                if(pass==6) {
                                    std::vector<float> retainedColor,retainedDepth;
                                    require(SUCCEEDED(activeComputed[0].copyRgba32f(retainedColor,true)) &&
                                        SUCCEEDED(activeComputed[8].copyR32f(retainedDepth,true)) &&
                                        waterFrameBitsEqual(retainedColor,activeComputedColor) && waterFrameBitsEqual(retainedDepth,activeComputedDepth),
                                        "active world-view independent computed anchor survives later zero/restore");
                                }
                            }
#ifdef FIREDODO_WATER_OUTPUT_SHAPE_TEST
                            runWaterOutputShapeGpu(activeRenderer,activeSource,replayView,activeOriginal,queue,clipped,schlick);
                            runWaterOutputFieldOrderLiveGpu(activeRenderer,activeSource,replayView,activeOriginal,activeFull,clipped,schlick);
                            // Nonconstant, level-distinct normal maps: exercise actual
                            // minification rather than another one-level exact fixture.
                            auto gradientTextures=termTextures;
                            for(unsigned map=0;map<gradientTextures.size();++map) {
                                auto& texture=gradientTextures[map]; texture.resource+=9000;
                                texture.filter=SkyTextureFilter::Trilinear; texture.lastMip.reset(); texture.mips.clear();
                                for(unsigned level=0,extent=64;extent;extent/=2,++level) {
                                    SkyTextureMip mip; mip.width=mip.height=extent; mip.bytes.resize(extent*extent*4);
                                    for(unsigned y=0;y<extent;++y) for(unsigned x=0;x<extent;++x) {
                                        const auto at=(y*extent+x)*4;
                                        mip.bytes[at]=static_cast<std::uint8_t>(32+level*24+((x+y+map)%2)*12);
                                        mip.bytes[at+1]=static_cast<std::uint8_t>(220-level*23+((x+map)%2)*8);
                                        mip.bytes[at+2]=255; mip.bytes[at+3]=255;
                                    }
                                    texture.mips.push_back(std::move(mip));
                                }
                                texture.revision=skyTextureContentRevision(texture);
                            }
                            std::vector<float> mipZeroNormal;
                            for(bool baseOnly:{true,false}) {
                                auto capturedTextures=gradientTextures;
                                if(baseOnly) for(auto& texture:capturedTextures) {
                                    texture.mips.resize(1); texture.lastMip=0;
                                    texture.revision=skyTextureContentRevision(texture);
                                }
                                WaterSnapshot gradientSource;
                                require(gradientSource.capture(stageSource.identity(),stageDraws.data(),stageDraws.size(),
                                    capturedTextures.data(),capturedTextures.size(),activeParameters)==WaterCheck::Ready,"gradient mip snapshot complete");
                                WaterRenderer gradientRenderer;
                                require(SUCCEEDED(gradientRenderer.create(device,queue,termConfig,gradientSource,&diagnostics,
                                    &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                                    &irradiance,&poissonShadow,false,true)) && SUCCEEDED(gradientRenderer.record(gradientSource,replayView)),
                                    "gradient isolated production water renderer with retained original");
                                CloudReadback gradientNormal;
                                require(SUCCEEDED(gradientNormal.create(device,gradientRenderer.output(2),replayView.width,replayView.height)) &&
                                    SUCCEEDED(gradientNormal.record(gradientRenderer.readbackCommands(),gradientRenderer.output(2))) &&
                                    SUCCEEDED(gradientRenderer.submit()) && SUCCEEDED(gradientRenderer.wait(30000)),"gradient mip baseline actually retires");
                                if(baseOnly) require(SUCCEEDED(gradientNormal.copyRgba32f(mipZeroNormal,true)),"gradient independent mip-zero normal negative readback");
                                else {
                                    runWaterGradientGpu(gradientRenderer,gradientSource,replayView,mipZeroNormal,clipped,schlick);
                                    runWaterNormalSamplePrecisionGpu(gradientRenderer,gradientSource,replayView,mipZeroNormal,clipped,schlick);
                                    // Independent partial-blend fixture: the old gradient fixture has
                                    // mask zero, so its terminal interpolation is intentionally vacuous.
                                    WaterSceneInputSnapshot shorelineScene;
                                    require(shorelineScene.capture(gradientSource.identity().frame,
                                        gradientSource.identity().revision,replayView.width,replayView.height,
                                        termScene.color(),termScene.depth(),
                                        std::vector<float>(std::size_t(replayView.width)*replayView.height,.007f),
                                        termScene.sampling())==WaterSceneCheck::Ready,"shoreline owned partial-blend scene");
                                    WaterRenderer shorelineRenderer;
                                    require(SUCCEEDED(shorelineRenderer.create(device,queue,termConfig,gradientSource,&diagnostics,
                                        &shorelineScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                                        &irradiance,&poissonShadow,false,true)) &&
                                        SUCCEEDED(shorelineRenderer.record(gradientSource,replayView)) &&
                                        SUCCEEDED(shorelineRenderer.submit()) && SUCCEEDED(shorelineRenderer.wait(30000)) &&
                                        shorelineRenderer.output(0),"shoreline isolated partial-blend renderer has a retired output before device lookup");
                                    runWaterShorelineMadGpu(shorelineRenderer,gradientSource,replayView,mipZeroNormal,clipped,schlick);
                                    // Separate light-product activity fixture. Preserve every old
                                    // shadowed fixture; here bind complete, fully lit shadow maps.
                                    // Production-optics validation still requires owned shadow inputs.
                                    std::array<WaterShadowCascade,4> litCascades{};
                                    for(auto& cascade:litCascades) {
                                        cascade.width=cascade.height=8; cascade.depth.assign(64,1.f);
                                    }
                                    WaterShadowSnapshot litShadow;
                                    require(litShadow.capture(gradientSource.identity().frame,gradientSource.identity().revision,
                                        std::move(litCascades),darkMatrices,{{8.f,32.f,96.f,256.f}},
                                        {{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{8.f,8.f}},0.f,0.f,true,false,false,
                                        1.f,contactProjection,contactInverseProjection)==WaterShadowCheck::Ready,
                                        "light-product independent fully lit owned directional shadow fixture");
                                    WaterRenderer lightProductRenderer;
                                    require(SUCCEEDED(lightProductRenderer.create(device,queue,termConfig,gradientSource,&diagnostics,
                                        &shorelineScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                                        &irradiance,&litShadow,false,true)) &&
                                        SUCCEEDED(lightProductRenderer.record(gradientSource,replayView)) &&
                                        SUCCEEDED(lightProductRenderer.submit()) && SUCCEEDED(lightProductRenderer.wait(30000)),
                                        "light-product separate fully lit partial-blend fixture is primed and retired");
                                    runWaterLightProductOwnedGpu(lightProductRenderer,gradientSource,replayView,clipped,schlick);
                                }
                            }
#endif
                        }
                    }
                    std::cout<<"[PASS] Original replay, 20 existing factors unchanged plus 2 broad, 2 wave-only, 2 normalized-wave, 2 surface-normal, 2 view-vector and 2 world-view precision factors: independent policy anchors and paired main/D32 comparison, measured original RGB differences, exact alpha/coverage/D32, zero/bit4 oracles, nonvacuous export, all-nine-plane immediate restoration, interior/clipped varying-W fixtures; original/full admission NOT rebased"<<std::endl;
                    // Independent linear UV/w companion: varying W, two draws,
                    // uncovered clear, retirement/reuse and original MRT/depth.
                    WaterGraphicsPipeline invalidInterpolation;
                    require(FAILED(invalidInterpolation.create(device,termConfig,nullptr,
                        true,false,false,false,false,false,false,false,false,false,false,false,false,false,false,true)) &&
                        FAILED(stageRenderer.record(stageSource,ownershipView,
                            false,false,false,false,false,false,false,false,false,false,false,nullptr,nullptr,true)),
                        "linear companion requires isolated reference-stage ownership mode");
                    std::array<WaterInterpolationPacket,3> retainedPackets{};
                    for(unsigned repeat=0;repeat<5;++repeat) {
                        const auto primitiveStage=repeat==1?WaterPrimitiveStage::PassThrough:WaterPrimitiveStage::None;
                        const auto uvStage=repeat>=3?WaterUvStage::PassThrough:WaterUvStage::None;
                        require(SUCCEEDED(stageRenderer.record(stageSource,ownershipView,
                            false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,primitiveStage,uvStage)),
                            "independent wave numerator/denominator companion records");
                        WaterSparseReadback linearRead;
                        require(SUCCEEDED(linearRead.create(device,3)),"linear companion bounded sparse readback");
                        for(unsigned point=0;point<3;++point) for(unsigned plane=0;plane<5;++plane)
                            require(SUCCEEDED(linearRead.record(stageRenderer.readbackCommands(),stageRenderer.termOutput(plane),
                                point,plane,point==2?0:point==1?9:6,point==2?15:point==1?10:5)),"linear five-plane copy");
                        std::array<CloudReadback,4> linearColor;
                        for(unsigned plane=0;plane<4;++plane) {
                            auto* resource=plane==3?stageRenderer.depthOutput():stageRenderer.output(plane);
                            require(SUCCEEDED(linearColor[plane].create(device,resource,view.width,view.height)) &&
                                SUCCEEDED(linearColor[plane].record(stageRenderer.readbackCommands(),resource)),"linear fresh color/depth copies");
                        }
                        require(SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)),"linear private varying and readback retirement");
                        for(unsigned plane=0;plane<4;++plane) {
                            CloudReadbackStats measured;
                            require(SUCCEEDED(linearColor[plane].inspect(measured)) && measured.finite && measured.hash==stageHashes[plane],
                                "linear companion preserves all original MRT and depth bits on controlled varying-W fixture");
                        }
                        for(unsigned point=0;point<3;++point) {
                            WaterInterpolationPacket packet{};
                            for(unsigned plane=0;plane<5;++plane) require(SUCCEEDED(linearRead.copy(point,plane,packet[plane])),"retired linear export readable");
                            if(repeat==0) retainedPackets[point]=packet;
                            else require(packet==retainedPackets[point],"renderer pass-through and restored no-GS preserve all five sparse planes exactly");
                            if(point==2) { require(packet==WaterInterpolationPacket{},"uncovered linear output is not evidence"); continue; }
                            // Same independently authored eight-bit setup as
                            // the reference fixture; ideal unsnapped plane is
                            // not the native rasterizer's small-target oracle.
                            std::array<double,4> vx{},vy{},vw{};
                            for(unsigned v=0;v<4;++v) {
                                const auto& position=vertices[v].position;
                                vw[v]=float(.3f*position[0]+.1f*position[1]+1);
                                vx[v]=std::round((double(position[0])/vw[v]*.5+.5)*view.width*256)/256;
                                vy[v]=std::round((double(position[1])/vw[v]*.5+.5)*view.height*256)/256;
                            }
                            const unsigned a=indices[point*3],b=indices[point*3+1],c=indices[point*3+2];
                            const double px=double(point==1?9:6)+.5,py=double(point==1?10:5)+.5;
                            const double denominator=(vy[b]-vy[c])*(vx[a]-vx[c])+(vx[c]-vx[b])*(vy[a]-vy[c]);
                            const double la=((vy[b]-vy[c])*(px-vx[c])+(vx[c]-vx[b])*(py-vy[c]))/denominator;
                            const double lb=((vy[c]-vy[a])*(px-vx[c])+(vx[a]-vx[c])*(py-vy[c]))/denominator;
                            const double lc=1-la-lb;
                            require(la>0 && lb>0 && lc>0,"linear oracle point independently belongs to expected triangle interior");
                            const double expectedReciprocal=la/vw[a]+lb/vw[b]+lc/vw[c];
                            std::cout<<"[INFO] linear plane point="<<point<<" expected="<<expectedReciprocal
                                <<" linear="<<packet[3][2]<<" GPU reciprocal="<<packet[3][3]<<" rawW="<<packet[4][3]<<std::endl;
                            require(std::abs(double(packet[3][2])-expectedReciprocal)<1e-5 &&
                                std::abs(double(packet[3][3])-expectedReciprocal)<1e-5 &&
                                std::abs(double(packet[4][3])-1/expectedReciprocal)<1e-5,
                                "linear denominator, GPU reciprocal of raw PS W and harmonic W follow independent plane oracle");
                            WaterReferenceStagePacket ownershipPacket{};
                            for(unsigned row=0;row<3;++row) ownershipPacket[row]={packet[4][0],packet[4][1],packet[4][2],
                                row==0?packet[1][2]:row==1?packet[1][3]:packet[4][3]};
                            WaterFragmentOwnership ownership;
                            require(decodeWaterFragmentOwnership(ownershipPacket,stageSource.draws(),stageSource.indices().size(),ownership) &&
                                ownership.primitive==point && ownership.draw==point && ownership.localPrimitive==0,
                                "linear packet preserves original indexed two-draw ownership");
                            for(unsigned component=0;component<6;++component) {
                                const double uv=component<4?packet[0][component]:packet[1][component-4];
                                const double numerator=component<4?packet[2][component]:packet[3][component-4];
                                require(std::abs(numerator-uv*expectedReciprocal)<1e-5 &&
                                    std::abs(uv-numerator/packet[3][2])<1e-5,"all six independently interpolated linear exports reconstruct controlled perspective UV");
                            }
                        }
                    }
                    std::cout<<"[PASS] Independent native water UV/w exports: varying-W plane oracle, six UVs, raw/GPU/linear denominator distinction, two-draw ownership, MRT/depth preservation and repeated retirement"<<std::endl;
                    // Enlarge both triangles past the frustum. Metadata must
                    // retain the original input triangle ID after clipping.
                    auto clippedView=ownershipView;
                    for(auto& matrix:clippedView.matrices) for(unsigned column=0;column<4;++column) {
                        matrix.modelViewProjection[column]*=3; matrix.glModelViewProjection[column]*=3;
                        matrix.modelViewProjection[4+column]*=3; matrix.glModelViewProjection[4+column]*=3;
                    }
                    // The actual resource-bearing renderer must retain every
                    // plane, depth and original draw ID for clipped fallback.
                    // Restore None after both companions and repeat retirement.
                    std::array<std::uint64_t,9> primitiveHashes{};
                    std::vector<float> frameBaselineColor,frameBaselineDepth,frameBefore,frameHelperBaseline;
                    // This is an explicitly synthetic CPU-helper representation:
                    // RGB stays from retired GPU data, while its coverage-marker
                    // alpha is projected from the independent normal MRT. Raw
                    // GPU RGBA/D32 anchors below are NEVER modified or replaced.
                    const auto projectFrameHelperCoverage=[&](const std::vector<float>& color,
                        const std::vector<float>& normals) {
                        require(color.size()==std::size_t(view.width)*view.height*4 &&
                            normals.size()==color.size(),"helper projection requires complete retired GPU planes");
                        std::vector<float> projected=color;
                        for(std::size_t pixel=0;pixel<color.size()/4;++pixel) {
                            const auto offset=pixel*4;
                            for(unsigned channel=0;channel<4;++channel)
                                require(std::isfinite(color[offset+channel]) && std::isfinite(normals[offset+channel]),
                                    "helper projection does not mask nonfinite actual GPU data");
                            const float marker=normals[offset+3];
                            require(marker==0.f || std::abs(marker-.34f)<=1.f/65535.f,
                                "helper coverage source is the actual normal-target raster marker");
                            projected[offset+3]=marker>0.f?1.f:0.f;
                        }
                        return projected;
                    };
                    std::vector<NativeWaterVertexOutput> neighborhoodSO;
                    require(SUCCEEDED(stageRenderer.recordVertexOutput(stageSource,clippedView)) &&
                        SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)) &&
                        SUCCEEDED(stageRenderer.copyVertexOutput(neighborhoodSO)),
                        "neighborhood original indexed SO retires from the same clipped fixture");
                    for(unsigned pass=0;pass<14;++pass) {
                        const auto uvStage=pass<8 || (pass-8)%3==0?WaterUvStage::None:
                            (pass-8)%3==1?WaterUvStage::PassThrough:WaterUvStage::Correction;
                        const auto stage=pass>=8?WaterPrimitiveStage::None:pass%4==1?WaterPrimitiveStage::PassThrough:
                            pass%4==2?WaterPrimitiveStage::ViewportGate:WaterPrimitiveStage::None;
                        require(SUCCEEDED(stageRenderer.record(stageSource,clippedView,
                            false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,stage,uvStage)),
                            "private companion keeps original indexed resource-bearing draws");
                        std::array<CloudReadback,9> reads;
                        WaterSparseReadback neighborhoodPackets;
                        require(SUCCEEDED(neighborhoodPackets.create(device,2)),"bounded neighborhood packet owner");
                        for(unsigned point=0;point<2;++point) for(unsigned plane=0;plane<5;++plane)
                            require(SUCCEEDED(neighborhoodPackets.record(stageRenderer.readbackCommands(),stageRenderer.termOutput(plane),
                                point,plane,point==0?3:12,point==0?3:12)),"actual five-plane native-only neighborhood sparse copies");
                        for(unsigned plane=0;plane<9;++plane) {
                            auto* resource=plane<3?stageRenderer.output(plane):plane<8?stageRenderer.termOutput(plane-3):stageRenderer.depthOutput();
                            require(SUCCEEDED(reads[plane].create(device,resource,view.width,view.height)) &&
                                SUCCEEDED(reads[plane].record(stageRenderer.readbackCommands(),resource)),"whole-subresource MRT/depth companion copies");
                        }
                        require(SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)),"private companion owner retires before reuse");
                        std::vector<float> retiredDepth;
                        require(SUCCEEDED(reads[8].copyR32f(retiredDepth,true)),"retired whole depth export for independent point oracle");
                        std::vector<float> retiredColor,retiredNormalCoverage;
                        require(SUCCEEDED(reads[0].copyRgba32f(retiredColor,true)) &&
                            SUCCEEDED(reads[2].copyRgba32f(retiredNormalCoverage,true)),
                            "retired full RGBA/normal-coverage use the same bottom-row origin as typed depth");
                        const auto helperRetiredColor=projectFrameHelperCoverage(retiredColor,retiredNormalCoverage);
                        for(unsigned point=0;point<2;++point) {
                            const unsigned xy=point==0?3:12;
                            WaterPrimitiveStageSample sample;
                            sample.complete=SUCCEEDED(reads[0].copyRgbaPixel(xy,xy,sample.color,true)) &&
                                SUCCEEDED(reads[8].copyR32fPixel(xy,xy,sample.depth,true));
                            for(unsigned plane=0;plane<5;++plane)
                                sample.complete=sample.complete && SUCCEEDED(neighborhoodPackets.copy(point,plane,sample.packet[plane]));
                            std::array<float,4> expectedColor{};
                            const auto offset=std::size_t(xy)*view.width+xy;
                            for(unsigned c=0;c<4;++c) expectedColor[c]=retiredColor[offset*4+c];
                            std::array<float,4> actualNormalPoint{};
                            require(sample.complete && SUCCEEDED(reads[2].copyRgbaPixel(xy,xy,actualNormalPoint,true)) &&
                                std::memcmp(sample.color.data(),expectedColor.data(),4*sizeof(float))==0 &&
                                std::memcmp(&sample.depth,&retiredDepth[offset],sizeof(float))==0 &&
                                std::memcmp(actualNormalPoint.data(),&retiredNormalCoverage[offset*4],4*sizeof(float))==0 &&
                                actualNormalPoint[3]>0.f,
                                "actual retired sparse/full GPU RGBA, normal coverage and D32 agree before helper projection");
                            // The neighborhood CPU helper accepts marker alpha,
                            // not DiagnosticFade optical alpha. Project ONLY
                            // test-input copies; packet/depth/retirement and all
                            // actual sparse/full GPU arrays remain unchanged.
                            auto helperSample=sample;
                            helperSample.color[3]=actualNormalPoint[3]>0.f?1.f:0.f;
                            auto helperExpectedColor=expectedColor;
                            helperExpectedColor[3]=helperRetiredColor[offset*4+3];
                            WaterNeighborhoodTrace trace;
                            require(makeWaterNeighborhoodTrace(helperSample,helperExpectedColor,retiredDepth[offset],stageSource.draws(),
                                neighborhoodSO,true,trace) && trace.covered && trace.originalSOClipped &&
                                trace.ownership.primitive==point && trace.ownership.draw==point && trace.ownership.localPrimitive==0,
                                "explicit neighborhood helper projection retains actual packet ownership and original clipped geometry");
                            require(!makeWaterNeighborhoodTrace(helperSample,helperExpectedColor,retiredDepth[offset],stageSource.draws(),
                                neighborhoodSO,false,trace) && !trace.complete,
                                "projected helper samples cannot publish without exact retired replay gate");
                            auto wrongNeighborhoodRGB=helperSample; wrongNeighborhoodRGB.color[0]+=.01f;
                            require(!makeWaterNeighborhoodTrace(wrongNeighborhoodRGB,helperExpectedColor,retiredDepth[offset],stageSource.draws(),
                                neighborhoodSO,true,trace) && !trace.complete,
                                "neighborhood helper projection rejects RGB differing from its full-plane oracle");
                            auto wrongNeighborhoodCoverage=helperSample; wrongNeighborhoodCoverage.color[3]=0.f;
                            require(!makeWaterNeighborhoodTrace(wrongNeighborhoodCoverage,helperExpectedColor,retiredDepth[offset],stageSource.draws(),
                                neighborhoodSO,true,trace) && !trace.complete,
                                "neighborhood helper projection rejects coverage differing from the independent normal marker");
                        }
                        if(pass==0) {
                            frameBaselineColor=retiredColor; frameBaselineDepth=retiredDepth;
                            // Synthetic CPU-helper mask only, with explicitly
                            // projected geometric marker alpha. This is NOT a
                            // claim about optical GPU alpha or live GL agreement.
                            frameHelperBaseline=helperRetiredColor;
                            frameBefore=frameHelperBaseline;
                            std::size_t helperCovered=0;
                            for(std::size_t p=0;p<retiredDepth.size();++p)
                                if(frameHelperBaseline[p*4+3]>0) { frameBefore[p*4]+=1; ++helperCovered; }
                            require(helperCovered>0,"synthetic helper mask includes independently rasterized GPU pixels");
                        } else if(stage!=WaterPrimitiveStage::None) {
                            WaterFrameStageTrace frameTrace;
                            require(waterFrameBitsEqual(frameBaselineColor,retiredColor) &&
                                waterFrameBitsEqual(frameBaselineDepth,retiredDepth),
                                "raw actual GPU RGBA/D32 replay gates remain separate from helper projections");
                            require(makeWaterFrameStageTrace(stage,frameBefore,frameHelperBaseline,frameHelperBaseline,
                                frameBaselineDepth,helperRetiredColor,retiredDepth,view.width,view.height,.002f,true,true,frameTrace) &&
                                frameTrace.exactRGBA && frameTrace.exactDepth && frameTrace.candidate.nativeMissingPixels==0 &&
                                frameTrace.candidate.raw.mismatchedPixels==0 && frameTrace.improvedPixels==0 && frameTrace.worsePixels==0 &&
                                frameTrace.equalPixels==frameTrace.baseline.changedPixels && frameTrace.changedDepthPixels==0 &&
                                frameTrace.coverageAdded==0 && frameTrace.coverageLost==0,
                                "whole-image helper consumes explicit geometric-coverage projections with fixed synthetic RGB mask");
                            std::size_t helperPoint=0;
                            while(helperPoint<retiredDepth.size() && frameHelperBaseline[helperPoint*4+3]<=0.f) ++helperPoint;
                            require(helperPoint<retiredDepth.size(),"negative helper controls select an independently covered point");
                            auto missingHelperCoverage=helperRetiredColor; missingHelperCoverage[helperPoint*4+3]=0.f;
                            WaterFrameStageTrace missingHelperTrace;
                            require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,frameBefore,
                                frameHelperBaseline,frameHelperBaseline,frameBaselineDepth,missingHelperCoverage,
                                retiredDepth,view.width,view.height,.002f,true,true,missingHelperTrace) &&
                                missingHelperTrace.coverageLost==1 && missingHelperTrace.candidate.nativeMissingPixels==1,
                                "synthetic helper projection reports a removed coverage marker");
                            auto wrongHelperRGB=helperRetiredColor; wrongHelperRGB[helperPoint*4]+=.01f;
                            WaterFrameStageTrace wrongHelperTrace;
                            require(makeWaterFrameStageTrace(WaterPrimitiveStage::ViewportGate,frameBefore,
                                frameHelperBaseline,frameHelperBaseline,frameBaselineDepth,wrongHelperRGB,
                                retiredDepth,view.width,view.height,.002f,true,true,wrongHelperTrace) &&
                                wrongHelperTrace.changedRGBPixels==1 && wrongHelperTrace.worsePixels==1 &&
                                wrongHelperTrace.candidate.raw.mismatchedPixels==1,
                                "synthetic helper projection reports an RGB regression without erasing coverage");
                        }
                        for(unsigned y=0;y<view.height;++y) for(unsigned x=0;x<view.width;++x) {
                            float pointDepth=-1;
                            require(SUCCEEDED(reads[8].copyR32fPixel(x,y,pointDepth,true)) &&
                                pointDepth==retiredDepth[std::size_t(y)*view.width+x],"typed R32_TYPELESS depth point equals full bottom-row-first export");
                        }
                        float invalidPointDepth=9; std::array<float,4> invalidRgba{9,9,9,9};
                        require(FAILED(reads[8].copyR32fPixel(view.width,0,invalidPointDepth,true)) && invalidPointDepth==0 &&
                            FAILED(reads[8].copyR32fPixel(0,view.height,invalidPointDepth,true)) && invalidPointDepth==0 &&
                            FAILED(reads[0].copyR32fPixel(0,0,invalidPointDepth,true)) && invalidPointDepth==0 &&
                            FAILED(reads[8].copyRgbaPixel(0,0,invalidRgba,true)) && invalidRgba==std::array<float,4>{},
                            "typed readback bounds and scalar/RGBA format contracts reject without publishing stale output");
                        for(unsigned plane=0;plane<9;++plane) {
                            CloudReadbackStats primitiveStats;
                            require(SUCCEEDED(reads[plane].inspect(primitiveStats)) && primitiveStats.finite,"private companion whole-plane finite inspection");
                            if(pass==0) primitiveHashes[plane]=primitiveStats.hash;
                            else require(primitiveStats.hash==primitiveHashes[plane],"clipped fallback and restored baseline are exact in all nine planes");
                        }
                    }
                    require(FAILED(stageRenderer.record(stageSource,clippedView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,false,WaterPrimitiveStage::ViewportGate)) &&
                        FAILED(stageRenderer.record(stageSource,clippedView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,static_cast<WaterPrimitiveStage>(99))),
                        "invalid companion selectors reject before recording and do not poison retired owner");
                    std::cout<<"[PASS] Retained renderer primitive companions: production resources, whole-depth copies, nine-plane clipped fallback, actual five-plane neighborhood/owner/SO admission, no-GS restoration, repeated fences and invalid selectors"<<std::endl;
                    require(FAILED(stageRenderer.record(stageSource,clippedView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,false,
                        WaterPrimitiveStage::None,WaterUvStage::Correction)) &&
                        FAILED(stageRenderer.record(stageSource,clippedView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::PassThrough,WaterUvStage::Correction)) &&
                        FAILED(stageRenderer.record(stageSource,clippedView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,static_cast<WaterUvStage>(99))),
                        "UV selectors reject missing interpolation, mixed position stages and invalid enum before recording");
                    std::cout<<"[PASS] Private renderer UV companions: retained resource-bearing optics, inactive interior original MRT/depth/five-packet parity, nine-plane clipped fallback, repeated no-GS/pass/correction retirement and invalid selectors; NOT live GL parity"<<std::endl;
                    // Export perturbation must be controlled on real resource-
                    // bearing optics, not just the inputMode0 UV fixture.
                    WaterSceneInputSnapshot uvGuardScene;
                    WaterSceneSampling uvDepthSampling; uvDepthSampling.captured=true;
                    uvDepthSampling.samplers[1].filter=WaterSceneFilter::Point;
                    require(uvGuardScene.capture(stageSource.identity().frame,stageSource.identity().revision,
                        view.width,view.height,termScene.color(),termScene.depth(),std::vector<float>(pixels,1.f),uvDepthSampling)==WaterSceneCheck::Ready,
                        "independent nonzero-mask UV optics scene retains real color/depth");
                    WaterRenderer uvOpticsRenderer;
                    require(SUCCEEDED(uvOpticsRenderer.create(device,queue,termConfig,stageSource,&diagnostics,
                        &uvGuardScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                        &irradiance,&poissonShadow,false,true)),"owned UV optics fixture has nonzero refraction warp");
                    auto foregroundGuardView=ownershipView;
                    for(auto& matrix:foregroundGuardView.matrices) matrix.modelView[11]-=10.f;
                    unsigned literalFrameBranchDirections=0;
                    for(unsigned clipping=0;clipping<3;++clipping) {
                        const auto& opticsView=clipping==1?clippedView:clipping==2?foregroundGuardView:ownershipView;
                        std::array<std::array<std::uint64_t,4>,2> opticsHashes{};
                        std::array<std::array<CloudReadback,4>,2> opticsBaselineReads;
                        std::array<CloudReadback,2> frameFactorsReads;
                        CloudReadback frameOwnerRead;
                        std::array<std::array<WaterInterpolationPacket,2>,2> opticsInterpolation{};
                        std::array<WaterRefractionPacket,2> uvRefraction{};
                        for(unsigned observation=0;observation<4;++observation) for(unsigned mode=0;mode<2;++mode) {
                            const auto uvStage=observation==0 && mode==0?WaterUvStage::None:
                                mode?WaterUvStage::Correction:WaterUvStage::PassThrough;
                            require(SUCCEEDED(uvOpticsRenderer.record(stageSource,opticsView,
                                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                WaterPrimitiveStage::None,uvStage,static_cast<WaterUvObservation>(observation))),
                                "retained optics observation records same original indexed VS and UV stage");
                            std::array<CloudReadback,4> reads;
                            WaterSparseReadback packets;
                            require(SUCCEEDED(packets.create(device,2)),"bounded paired optics packet owner");
                            for(unsigned p=0;p<2;++p) for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(packets.record(uvOpticsRenderer.readbackCommands(),uvOpticsRenderer.termOutput(plane),
                                    p,plane,p?9:6,p?10:5)),"paired actual optics five-plane copies");
                            for(unsigned plane=0;plane<4;++plane) {
                                auto* resource=plane<3?uvOpticsRenderer.output(plane):uvOpticsRenderer.depthOutput();
                                require(SUCCEEDED(reads[plane].create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(reads[plane].record(uvOpticsRenderer.readbackCommands(),resource)),"whole main MRT/D32 optics controls");
                            }
                            if(observation==3) {
                                auto* resource=uvOpticsRenderer.termOutput(3);
                                require(SUCCEEDED(frameFactorsReads[mode].create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(frameFactorsReads[mode].record(uvOpticsRenderer.readbackCommands(),resource)),"retired original/UV full branch inputs");
                            }
                            if(observation==0 && mode==0) {
                                auto* resource=uvOpticsRenderer.termOutput(1);
                                require(SUCCEEDED(frameOwnerRead.create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(frameOwnerRead.record(uvOpticsRenderer.readbackCommands(),resource)),"whole original actual indexed ownership");
                            }
                            require(SUCCEEDED(uvOpticsRenderer.submit()) && SUCCEEDED(uvOpticsRenderer.wait(30000)),
                                "all observation owners retire before any read and next reuse");
                            for(unsigned plane=0;plane<4;++plane) {
                                CloudReadbackStats measured;
                                require(SUCCEEDED(reads[plane].inspect(measured)) && measured.finite,"finite retained optics main controls");
                                if(observation==0) {
                                    opticsHashes[mode][plane]=measured.hash;
                                    opticsBaselineReads[mode][plane]=reads[plane];
                                } else {
                                    bool exact=false;
                                    require(measured.hash==opticsHashes[mode][plane] &&
                                        SUCCEEDED(opticsBaselineReads[mode][plane].comparePixelBits(reads[plane],true,exact)) && exact,
                                        "six exports preserve every original/UV whole resource-bearing MRT/D32 byte, not merely hashes");
                                }
                            }
                            for(unsigned p=0;p<2;++p) {
                                WaterInterpolationPacket packet{};
                                for(unsigned plane=0;plane<5;++plane)
                                    require(SUCCEEDED(packets.copy(p,plane,packet[plane])),"retired optics exports readable");
                                if(observation==0) opticsInterpolation[mode][p]=packet;
                                else if(observation==1) {
                                    require(validWaterWavePacket(packet) && packet[0]==opticsInterpolation[mode][p][0] &&
                                        packet[1][0]==opticsInterpolation[mode][p][1][0] &&
                                        packet[1][1]==opticsInterpolation[mode][p][1][1],
                                        "wave exports expose own six original/UV coordinates with valid decoded normals");
                                } else if(observation==2) require(validWaterSamplingPacket(packet),"valid implicit derivative/query exports");
                                else {
                                    require(validWaterRefractionPacket(packet),"valid actual reference/warp/depth/fade/guard/chromatic exports");
                                    if(mode) uvRefraction[p]=packet;
                                }
                            }
                        }
                        for(unsigned p=0;p<2;++p) for(unsigned phase=0;phase<3;++phase) {
                            const unsigned x=p?9:6,y=p?10:5;
                            const auto& baseline=uvRefraction[p];
                            // Force both guard directions without changing its
                            // actual warped sample/depth, fade, normal or UV.
                            const WaterUvGuardControl guard{x,y,
                                baseline[3][0]+(phase==2?1.f:-1.f),phase!=0};
                            require(SUCCEEDED(uvOpticsRenderer.record(stageSource,opticsView,
                                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::GuardRefraction,&guard)),
                                "private UV guard keeps full viewport and explicit finite target control");
                            WaterSparseReadback packets;
                            require(SUCCEEDED(packets.create(device,1)),"UV guard bounded target packet owner");
                            for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(packets.record(uvOpticsRenderer.readbackCommands(),uvOpticsRenderer.termOutput(plane),
                                    0,plane,x,y)),"UV guard actual unchanged sampled depth and pre-guard exports");
                            std::array<CloudReadback,4> reads;
                            for(unsigned plane=0;plane<4;++plane) {
                                auto* resource=plane<3?uvOpticsRenderer.output(plane):uvOpticsRenderer.depthOutput();
                                require(SUCCEEDED(reads[plane].create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(reads[plane].record(uvOpticsRenderer.readbackCommands(),resource)),"UV guard whole main/D32 copies");
                            }
                            require(SUCCEEDED(uvOpticsRenderer.submit()) && SUCCEEDED(uvOpticsRenderer.wait(30000)),
                                "UV guard fences retire before reading or next replay");
                            for(unsigned plane=0;plane<4;++plane) {
                                bool exact=false,outside=false;
                                require(SUCCEEDED(opticsBaselineReads[1][plane].comparePixelBits(reads[plane],true,exact)) &&
                                    SUCCEEDED(opticsBaselineReads[1][plane].comparePixelBitsOutsidePoint(reads[plane],true,x,y,outside)) && outside &&
                                    (phase!=0 && plane<2?true:exact),
                                    "inactive all four planes exact; active all other pixel bytes plus full normals and D32 exact");
                            }
                            WaterRefractionPacket controlled{};
                            for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(packets.copy(0,plane,controlled[plane])),"UV guard target exports after retirement");
                            require(waterUvGuardInputsExact(baseline,controlled,guard.warpedSceneZ,guard.active),
                                "UV guard retains all actual pre-guard input bits and uses only finite literal in decision");
                            if(!phase) require(controlled==baseline,"inactive UV guard entire five-plane packet exact");
                            else {
                                require(controlled[3][3]==float(phase),"active UV guard reaches both forced branches");
                                for(unsigned c=0;c<2;++c) {
                                    const float expected=phase==2?baseline[0][c]:baseline[1][c];
                                    require(controlled[1][c+2]==expected &&
                                        std::abs(controlled[4][c]-(expected+(expected-baseline[0][c])*.08f))<1e-6f &&
                                        std::abs(controlled[4][c+2]-(expected-(expected-baseline[0][c])*.08f))<1e-6f,
                                        "independent branch/chromatic oracle uses retained reference or pre-guard UV only");
                                }
                                if(controlled[3][3]!=baseline[3][3]) require(
                                    controlled[1][2]!=baseline[1][2] || controlled[1][3]!=baseline[1][3],
                                    "forced guard marker flip causes nonvacuous final-UV change on real optics");
                            }
                        }
                        // Actual captured original/UV factors first; then a
                        // deliberate original-marker counterfactual on alternating
                        // covered pixels. The latter is a literal fixture, NOT
                        // evidence of a naturally occurring UV branch flip.
                        std::vector<float> frameOriginal,frameCandidate,frameOwners,frameDepth;
                        std::array<std::vector<float>,3> frameMain;
                        require(SUCCEEDED(frameFactorsReads[0].copyRgba32f(frameOriginal,true)) &&
                            SUCCEEDED(frameFactorsReads[1].copyRgba32f(frameCandidate,true)) &&
                            SUCCEEDED(frameOwnerRead.copyRgba32f(frameOwners,true)) &&
                            SUCCEEDED(opticsBaselineReads[1][3].copyR32f(frameDepth,true)),"full retired branch/ownership/depth fixture inputs");
                        for(unsigned plane=0;plane<3;++plane) require(SUCCEEDED(opticsBaselineReads[1][plane].copyRgba32f(frameMain[plane],true)),"full candidate main baseline");
                        std::array<std::vector<float>,5> foldedBaseline;
                        std::vector<float> foldedCalculated;
                        for(unsigned repeat=0;repeat<4;++repeat) for(unsigned phase=0;phase<2;++phase) {
                            const bool floorDepth=repeat>=2;
                            const WaterUvFoldedControl control{phase!=0,floorDepth};
                            require(SUCCEEDED(uvOpticsRenderer.record(stageSource,opticsView,
                                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FoldedGuardRefraction,
                                nullptr,nullptr,&control)),"native-only folded warp with UV, inactive then active");
                            std::array<CloudReadback,9> reads;
                            for(unsigned plane=0;plane<9;++plane) {
                                auto* resource=plane<3?uvOpticsRenderer.output(plane):plane==3?uvOpticsRenderer.depthOutput():uvOpticsRenderer.termOutput(plane-4);
                                require(SUCCEEDED(reads[plane].create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(reads[plane].record(uvOpticsRenderer.readbackCommands(),resource)),"folded full main/depth/five pre-guard exports");
                            }
                            require(SUCCEEDED(uvOpticsRenderer.submit()) && SUCCEEDED(uvOpticsRenderer.wait(30000)),"folded phases retire before reuse");
                            std::array<std::vector<float>,5> terms;
                            std::array<std::vector<float>,3> main;
                            std::vector<float> d;
                            for(unsigned plane=0;plane<5;++plane) require(SUCCEEDED(reads[plane+4].copyRgba32f(terms[plane],true)),"folded full term read");
                            for(unsigned plane=0;plane<3;++plane) require(SUCCEEDED(reads[plane].copyRgba32f(main[plane],true)),"folded main read");
                            require(SUCCEEDED(reads[3].copyR32f(d,true)),"folded D32 read");
                            if(!phase) {
                                foldedBaseline=terms;
                                for(unsigned plane=0;plane<4;++plane) {
                                    bool exact=false;
                                    require(SUCCEEDED(opticsBaselineReads[1][plane].comparePixelBits(reads[plane],true,exact)) && exact,
                                        "inactive folded companion preserves every actual UV main/depth byte");
                                }
                                for(unsigned p=0;p<2;++p) {
                                    const auto at=(std::size_t(p?10:5)*view.width+(p?9:6))*4;
                                    for(unsigned row=0;row<4;++row) for(unsigned c=0;c<4;++c) {
                                        if(terms[row][at+c]!=uvRefraction[p][row][c]) {
                                            std::cout.precision(17);
                                            std::cout<<"[INFO] inactive folded export clipping="<<clipping<<" repeat="<<repeat
                                                <<" point="<<p<<" row="<<row<<" column="<<c<<" prior="<<uvRefraction[p][row][c]
                                                <<" inactive="<<terms[row][at+c]<<std::endl;
                                        }
                                        require(terms[row][at+c]==uvRefraction[p][row][c],"inactive existing sparse UV refraction packets exact");
                                    }
                                }
                            }
                            WaterUvFoldedFrameTrace trace;
                            require(inspectWaterUvFoldedFrame(view.width,view.height,phase!=0,terms,foldedBaseline,
                                frameOwners,d,frameDepth,main,frameMain,foldedCalculated,true,trace) && trace.covered>0,
                                "folded full pre-guard/owner/marker/outside-branch/main-normal/D32/coverage invariants");
                            for(std::size_t p=0;phase && p<pixels;++p) if(terms[4][p*4]>0) {
                                const auto at=p*4;
                                WaterArithmeticEvidence model;
                                require(waterArithmeticEvidence(contactInverseProjection,
                                    {terms[1][at],terms[1][at+1],terms[2][at+2]},model) && model.models[2].valid &&
                                    std::abs(model.models[2].divide-terms[4][at+3])<1e-5f,
                                    "folded calculation independent native-input float32 fixture oracle");
                            }
                            if(!phase) {
                                require(SUCCEEDED(uvOpticsRenderer.recordUvFoldedCalculation()),"separate full native UV/depth compute records after retired inactive raster");
                                require(FAILED(uvOpticsRenderer.copyUvFoldedCalculation(foldedCalculated)) && foldedCalculated.empty(),"pending folded buffer not readable");
                                const WaterUvFoldedControl active{true,floorDepth};
                                require(FAILED(uvOpticsRenderer.record(stageSource,opticsView,
                                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                    WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FoldedGuardRefraction,
                                    nullptr,nullptr,&active)),"unretired folded result cannot be consumed");
                                require(SUCCEEDED(uvOpticsRenderer.submit()) && SUCCEEDED(uvOpticsRenderer.wait(30000)) &&
                                    SUCCEEDED(uvOpticsRenderer.copyUvFoldedCalculation(foldedCalculated)) && foldedCalculated.size()==pixels,
                                    "separate native compute retires before full-frame read and consumption");
                                std::vector<std::array<float,4>> evidence;
                                WaterUvLoadFrameTrace loadTrace;
                                require(SUCCEEDED(uvOpticsRenderer.copyUvFoldedEvidence(evidence)) &&
                                    inspectWaterUvLoadFrame(view.width,view.height,floorDepth,terms,evidence,uvGuardScene.depth(),true,loadTrace) &&
                                    loadTrace.covered==trace.covered,"every retired native Load address/depth equals owned CPU upload");
                                const WaterUvFoldedControl wrongMode{true,!floorDepth};
                                require(FAILED(uvOpticsRenderer.record(stageSource,opticsView,
                                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                    WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FoldedGuardRefraction,
                                    nullptr,nullptr,&wrongMode)),"calculated guard buffer cannot be consumed in a different depth mode");
                                auto wrongView=opticsView; wrongView.matrices[0].modelView[3]+=.01f;
                                require(FAILED(uvOpticsRenderer.record(stageSource,wrongView,
                                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                    WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FoldedGuardRefraction,
                                    nullptr,nullptr,&active)),"folded buffer rejects changed view constants");
                            } else {
                                const WaterUvFoldedControl active{true,floorDepth};
                                require(FAILED(uvOpticsRenderer.record(stageSource,opticsView,
                                    false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                    WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FoldedGuardRefraction,
                                    nullptr,nullptr,&active)),"consumed folded result cannot be reused without recalculation");
                            }
                        }
                        std::cout<<"[PASS] UV folded guard GPU: interior/clipped/foreground, inactive whole-MRT/D32 and sparse packet parity, active whole pre-guard/owner/outside/normal/coverage controls, native-input arithmetic oracle and repeated fences; NOT live GL parity"<<std::endl;
                        for(unsigned repeat=0;repeat<2;++repeat) for(unsigned phase=0;phase<4;++phase) {
                            auto original=frameOriginal;
                            if(phase>=2) for(std::size_t p=0;p<pixels;++p) {
                                original[p*4+3]=frameCandidate[p*4+3];
                                if(p%2 && original[p*4+3]>0) original[p*4+3]=3-original[p*4+3];
                            }
                            WaterUvGuardFrame frame;
                            require(makeWaterUvGuardFrame(stageSource.identity(),view.width,view.height,original,frameCandidate,true,frame),"full packed guard fixture inputs");
                            frame.active=phase%2!=0;
                            require(SUCCEEDED(uvOpticsRenderer.record(stageSource,opticsView,
                                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FrameGuardRefraction,nullptr,&frame)),
                                "private full frame guard records immutable markers on retained indexed geometry");
                            std::array<CloudReadback,8> reads;
                            for(unsigned plane=0;plane<8;++plane) {
                                auto* resource=plane<3?uvOpticsRenderer.output(plane):plane==3?uvOpticsRenderer.depthOutput():uvOpticsRenderer.termOutput(plane-4);
                                require(SUCCEEDED(reads[plane].create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(reads[plane].record(uvOpticsRenderer.readbackCommands(),resource)),"all main/depth/pre-guard frame copies");
                            }
                            CloudReadback metadataRead;
                            require(SUCCEEDED(metadataRead.create(device,uvOpticsRenderer.termOutput(4),view.width,view.height)) &&
                                SUCCEEDED(metadataRead.record(uvOpticsRenderer.readbackCommands(),uvOpticsRenderer.termOutput(4))),"whole actual frame guard owner/marker metadata");
                            require(SUCCEEDED(uvOpticsRenderer.submit()) && SUCCEEDED(uvOpticsRenderer.wait(30000)),"frame guard repeated retirement before read/reuse");
                            std::array<std::vector<float>,3> main;
                            std::vector<float> actualFrameDepth,factors,metadata;
                            for(unsigned plane=0;plane<3;++plane) require(SUCCEEDED(reads[plane].copyRgba32f(main[plane],true)),"retired frame main outputs");
                            require(SUCCEEDED(reads[3].copyR32f(actualFrameDepth,true)) && SUCCEEDED(reads[7].copyRgba32f(factors,true)) &&
                                SUCCEEDED(metadataRead.copyRgba32f(metadata,true)),"retired guard factor/ownership output");
                            WaterUvGuardFrameTrace trace;
                            require(inspectWaterUvGuardFrame(frame,factors,frameCandidate,metadata,frameOwners,actualFrameDepth,frameDepth,main,frameMain,true,trace),
                                "full actual ownership/input markers, outside flip bytes, whole normals/D32 and inactive exact controls");
                            if(phase==3) {
                                require(trace.flips>0 && trace.changedColor>0,"literal frame branch intervention is nonvacuous");
                                for(std::size_t p=0;p<pixels;++p) if(frame.marker(p,false)!=frame.marker(p,true))
                                    literalFrameBranchDirections|=1u<<(frame.marker(p,false)-1);
                            }
                            for(unsigned p=0;p<2;++p) {
                                const unsigned x=p?9:6,y=p?10:5;
                                const auto& baseline=uvRefraction[p];
                                WaterRefractionPacket packet{};
                                for(unsigned plane=0;plane<4;++plane) require(SUCCEEDED(reads[plane+4].copyRgbaPixel(x,y,packet[plane],true)),"actual sparse pre-guard UV/depth fields");
                                for(unsigned row=0;row<4;++row) for(unsigned c=0;c<4;++c) {
                                    if((row==1 && c>=2) || (row==3 && c==3)) continue;
                                    require(packet[row][c]==baseline[row][c],"all sparse pre-guard bits retained by frame intervention");
                                }
                                const auto index=std::size_t(y)*view.width+x;
                                const float marker=float(frame.marker(index,frame.active?false:true));
                                if(marker>0) for(unsigned c=0;c<2;++c) require(packet[1][c+2]==(marker==2?baseline[0][c]:baseline[1][c]),
                                    "independent whole-frame guard branch selects only reference or actual pre-guard UV");
                            }
                            auto stale=frame; ++stale.identity.frame;
                            require(FAILED(uvOpticsRenderer.record(stageSource,opticsView,
                                false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                                WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FrameGuardRefraction,nullptr,&stale)),
                                "stale frame markers reject before record");
                        }
                        std::cout<<"[PASS] UV guard frame GPU: actual original/UV plus nonvacuous literal branch mask, full owner/marker/outside-main/normal/D32 controls, sparse pre-guard/branch oracle, interior/clipped and repeated fences; NOT production or natural-flip proof"<<std::endl;
                        std::array<WaterUvDepthControl,2> depthControls{};
                        std::vector<WaterDepthInputs> depthRows;
                        const auto& depthSampler=uvGuardScene.sampling().samplers[1];
                        for(unsigned p=0;p<2;++p) {
                            require(makeWaterUvDepthControl(uvRefraction[p],uvRefraction[p],view.width,view.height,
                                depthSampler,depthControls[p]),"UV depth packet requests use actual retained resource-bearing raster depth");
                            depthRows.insert(depthRows.end(),depthControls[p].inputs.begin(),depthControls[p].inputs.end());
                        }
                        for(unsigned repeat=0;repeat<2;++repeat) {
                            require(depthRows.size()==16 && SUCCEEDED(uvOpticsRenderer.recordDepthControl(depthRows)) &&
                                SUCCEEDED(uvOpticsRenderer.submit()) && SUCCEEDED(uvOpticsRenderer.wait(30000)),
                                "two eight-row depth controls fit existing 3x17 target and retire repeatedly");
                            for(unsigned p=0;p<2;++p) {
                                std::array<WaterDepthSamples,8> samples{};
                                for(unsigned row=0;row<8;++row)
                                    require(SUCCEEDED(uvOpticsRenderer.copyDepthControl(p*8+row,samples[row])),"depth neighborhood GPU reads after fence");
                                WaterUvDepthTrace trace;
                                require(inspectWaterUvDepthControl(depthControls[p],samples,uvGuardScene.depth(),true,trace) &&
                                    trace.complete && trace.floorMatches[0] && trace.floorMatches[1] &&
                                    trace.matchingLocalTexels[0]>1 && trace.matchingLocalTexels[1]>1 &&
                                    trace.uniqueLocalMatch==std::array<std::array<unsigned,2>,2>{},
                                    "actual raster samples, all24 GPU Loads/uploaded depths, centers and repeated samples exact; repeated depths NOT unique IDs");
                            }
                        }
                    }
                    require(literalFrameBranchDirections==3,"actual GPU whole-frame literal fixtures cover preservation into BOTH branch1 and branch2");
                    WaterUvGuardFrame invalidFrame;
                    WaterUvFoldedControl invalidUvFolded{true};
                    require(FAILED(uvOpticsRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FoldedGuardRefraction)) &&
                        FAILED(uvOpticsRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::PassThrough,WaterUvObservation::FoldedGuardRefraction,nullptr,nullptr,&invalidUvFolded)) &&
                        FAILED(uvOpticsRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::Refraction,nullptr,nullptr,&invalidUvFolded)),
                        "folded explicit selector rejects missing control, wrong UV stage and mixed export before recording");
                    require(FAILED(uvOpticsRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FrameGuardRefraction)) &&
                        FAILED(uvOpticsRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::FrameGuardRefraction,nullptr,&invalidFrame)) &&
                        FAILED(uvOpticsRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::Refraction,nullptr,&invalidFrame)),
                        "frame guard requires explicit valid same-frame payload and cannot alias another observation");
                    WaterUvGuardControl invalidUvGuard{view.width,0,0,true};
                    std::cout<<"[PASS] UV depth controls: actual interior/clipped retained raster-depth packets, sixteen rows on reused 3x17 GPU target, all24 Loads/CPU plus center and repeated literal sample controls, ambiguous equal depths, repeated retirement; NOT actual texel-ID or GL proof"<<std::endl;
                    require(FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::GuardRefraction,&invalidUvGuard)) &&
                        FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::GuardRefraction)),
                        "UV guard invalid target and missing explicit literal reject without poisoning owner");
                    invalidUvGuard={6,5,std::numeric_limits<float>::quiet_NaN(),false};
                    require(FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::GuardRefraction,&invalidUvGuard)),
                        "inactive UV guard also rejects nonfinite literal");
                    invalidUvGuard={6,5,0,true};
                    require(FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::PassThrough,WaterUvObservation::GuardRefraction,&invalidUvGuard)) &&
                        FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,WaterUvObservation::Refraction,&invalidUvGuard)),
                        "UV guard cannot alias uncorrected stage or ordinary observation");
                    std::cout<<"[PASS] Private UV guard intervention: inactive whole main/D32/five-packet bit parity; both forced branches at two pixels on interior and clipped resource-bearing fixtures; actual pre-guard inputs unchanged, all outside pixels and full normals/depth exact; NOT production or GL parity"<<std::endl;
                    require(FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::None,WaterUvObservation::Waves)) &&
                        FAILED(stageRenderer.record(stageSource,ownershipView,
                        false,false,false,false,false,false,false,false,false,false,true,nullptr,nullptr,true,
                        WaterPrimitiveStage::None,WaterUvStage::Correction,static_cast<WaterUvObservation>(99))),
                        "private optics selectors reject no UV stage and invalid observation before recording");
                    std::cout<<"[PASS] Six paired private UV optics exports: whole original/candidate MRT and D32 bit parity on resource-bearing interior/clipped fixtures, actual six-wave coordinates and valid sampling/refraction packets, sequential retirement and invalid selectors; live GL NOT certified"<<std::endl;
                    for(unsigned pass=0;pass<2;++pass) {
                        require(SUCCEEDED(stageRenderer.record(stageSource,clippedView,false,false,false,false,false,false,false,false,false,false,pass==1)),
                            "ownership clipping fixture records retired baseline and metadata");
                        WaterSparseReadback clippedRead;
                        if(pass==1) {
                            require(SUCCEEDED(clippedRead.create(device,2)),"clipped ownership two opposite interior samples");
                            for(unsigned point=0;point<2;++point) for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(clippedRead.record(stageRenderer.readbackCommands(),stageRenderer.termOutput(plane),
                                    point,plane,point==0?3:12,point==0?3:12)),"clipped ownership sparse copy");
                        }
                        std::array<CloudReadback,4> clippedReads;
                        for(unsigned plane=0;plane<4;++plane) {
                            auto* resource=plane==3?stageRenderer.depthOutput():stageRenderer.output(plane);
                            require(SUCCEEDED(clippedReads[plane].create(device,resource,view.width,view.height)) &&
                                SUCCEEDED(clippedReads[plane].record(stageRenderer.readbackCommands(),resource)),"clipped fresh primary/depth copies");
                        }
                        require(SUCCEEDED(stageRenderer.submit()) && SUCCEEDED(stageRenderer.wait(30000)),"clipped ownership retires");
                        for(unsigned plane=0;plane<4;++plane) {
                            CloudReadbackStats clippedStats;
                            require(SUCCEEDED(clippedReads[plane].inspect(clippedStats)) && clippedStats.finite,"clipped primary/depth inspected");
                            if(pass==0) stageHashes[plane]=clippedStats.hash;
                            else require(stageHashes[plane]==clippedStats.hash,"clipped ownership preserves all baseline MRT/depth bits");
                        }
                        if(pass==1) for(unsigned point=0;point<2;++point) {
                            WaterReferenceStagePacket packet{};
                            for(unsigned plane=0;plane<5;++plane)
                                require(SUCCEEDED(clippedRead.copy(point,plane,packet[plane])),"clipped ownership reads after fence");
                            WaterFragmentOwnership ownership;
                            // This enlarged fixture fills the viewport; check
                            // the two opposite interior triangles explicitly.
                            require(decodeWaterFragmentOwnership(packet,stageSource.draws(),stageSource.indices().size(),ownership) &&
                                ownership.primitive==point && ownership.draw==point && ownership.localPrimitive==0,
                                "clipping preserves original primitive and draw identity");
                        }
                    }
                    std::array<WaterDrawSource,2> overlapDraws{{draw,draw}};
                    overlapDraws[1].resource+=1;
                    WaterSnapshot overlapSource;
                    require(overlapSource.capture(termSource.identity(),overlapDraws.data(),overlapDraws.size(),
                        termTextures.data(),termTextures.size(),termParameters)==WaterCheck::Ready,
                        "overlapping two-quad fixture includes all four original primitives");
                    WaterRenderer overlapRenderer;
                    require(SUCCEEDED(overlapRenderer.create(device,queue,termConfig,overlapSource,&diagnostics,
                        &termScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                        &irradiance,&poissonShadow,false,true)),"overlap ownership renderer has independent targets/resources");
                    for(unsigned nearDraw=0;nearDraw<2;++nearDraw) {
                        auto overlapView=ownershipView;
                        for(unsigned drawIndex=0;drawIndex<2;++drawIndex) {
                            auto& matrix=overlapView.matrices[drawIndex];
                            const float offset=drawIndex==nearDraw?-.25f:.25f;
                            matrix.glModelViewProjection[11]+=offset;
                            matrix.modelViewProjection[11]+=.5f*offset;
                        }
                        for(unsigned pass=0;pass<2;++pass) {
                            require(SUCCEEDED(overlapRenderer.record(overlapSource,overlapView,false,false,false,false,false,false,false,false,false,false,pass==1)),
                                "depth-winning ownership baseline and diagnostic record");
                            WaterSparseReadback overlapRead;
                            if(pass==1) {
                                require(SUCCEEDED(overlapRead.create(device,2)),"two overlap samples");
                                for(unsigned point=0;point<2;++point) for(unsigned plane=0;plane<5;++plane)
                                    require(SUCCEEDED(overlapRead.record(overlapRenderer.readbackCommands(),overlapRenderer.termOutput(plane),
                                        point,plane,point?9:6,point?10:5)),"depth-winning metadata sparse copies");
                            }
                            std::array<CloudReadback,4> overlapReads;
                            for(unsigned plane=0;plane<4;++plane) {
                                auto* resource=plane==3?overlapRenderer.depthOutput():overlapRenderer.output(plane);
                                require(SUCCEEDED(overlapReads[plane].create(device,resource,view.width,view.height)) &&
                                    SUCCEEDED(overlapReads[plane].record(overlapRenderer.readbackCommands(),resource)),"overlap fresh color/depth copies");
                            }
                            require(SUCCEEDED(overlapRenderer.submit()) && SUCCEEDED(overlapRenderer.wait(30000)),"overlap passes retire");
                            for(unsigned plane=0;plane<4;++plane) {
                                CloudReadbackStats overlapStats;
                                require(SUCCEEDED(overlapReads[plane].inspect(overlapStats)) && overlapStats.finite,"overlap primary/depth oracle");
                                if(pass==0) stageHashes[plane]=overlapStats.hash;
                                else require(stageHashes[plane]==overlapStats.hash,"metadata preserves depth-tested winning color/depth bits");
                            }
                            if(pass==1) for(unsigned point=0;point<2;++point) {
                                WaterReferenceStagePacket packet{};
                                for(unsigned plane=0;plane<5;++plane)
                                    require(SUCCEEDED(overlapRead.copy(point,plane,packet[plane])),"overlap metadata after retirement");
                                WaterFragmentOwnership ownership;
                                require(decodeWaterFragmentOwnership(packet,overlapSource.draws(),overlapSource.indices().size(),ownership) &&
                                    ownership.draw==nearDraw && ownership.localPrimitive==point && ownership.primitive==nearDraw*2+point,
                                    "actual depth winner, not last submitted draw, owns fragment primitive identity");
                            }
                        }
                    }
                    std::cout<<"[PASS] Water reference stages: nonconstant-w interpolation/UV, two-draw primitive ownership, clipping, both depth winners, exact unchanged MRT/depth, retired reuse and selector/provenance rejection"<<std::endl;
                }
                if(fadeCase==0) for(auto address:{WaterSceneAddress::Clamp,WaterSceneAddress::Repeat,WaterSceneAddress::Mirror}) {
                    std::vector<float> gradient(pixels);
                    for(std::size_t pixel=0;pixel<pixels;++pixel)
                        gradient[pixel]=static_cast<float>(double((std::uint32_t(pixel)*1664525u+1013904223u)&0xffffffu)/16777215.);
                    gradient.front()=0; gradient.back()=1;
                    WaterSceneSampling depthSampling; depthSampling.captured=true;
                    depthSampling.samplers[1]={WaterSceneFilter::Point,address,address};
                    WaterSceneInputSnapshot gradientScene;
                    require(gradientScene.capture(source.identity().frame,source.identity().revision,view.width,view.height,
                        std::vector<float>(pixels*4,.3f),gradient,std::vector<float>(pixels,.83f),depthSampling)==WaterSceneCheck::Ready,
                        "asymmetric depth gradient with distinct color/mask and captured point sampler");
                    WaterRenderer gradientRenderer;
                    require(SUCCEEDED(gradientRenderer.create(device,queue,termConfig,termSource,&diagnostics,
                        &gradientScene,true,&productionLighting,&probe,&localProbes,&selectionVolume,true,
                        &irradiance,&contactShadow,false,true)),"depth gradient renderer owns actual uploaded inputs");
                    std::vector<WaterDepthInputs> controls(17);
                    for(unsigned point=0;point<17;++point) {
                        WaterRefractionPacket stages{}; stages[3]={-2,1,1,1};
                        const float u=(float(point%view.width)+.5f)/view.width;
                        const float v=(float((point*3)%view.height)+.5f)/view.height;
                        stages[0]={u,v,u-1,v+1}; stages[1]={u+1,v-1,0,0};
                        require(makeWaterDepthInputs(stages,view.width,view.height,depthSampling.samplers[1],controls[point]),
                            "shared gradient UVs and canonical texels including negative/outside coordinates");
                    }
                    controls[0][0]={.5f/view.width,.5f/view.height,0,0};
                    controls[0][1]={(view.width-.5f)/view.width,(view.height-.5f)/view.height,
                        float(view.width-1),float(view.height-1)};
                    for(unsigned repeat=0;repeat<2;++repeat) {
                        require(SUCCEEDED(gradientRenderer.recordDepthControl(controls)) &&
                            SUCCEEDED(gradientRenderer.submit()) && SUCCEEDED(gradientRenderer.wait(30000)),
                            "gradient depth-only upload, sampling and repeated reuse retire");
                        for(unsigned point=0;point<17;++point) {
                            WaterDepthSamples results{};
                            require(SUCCEEDED(gradientRenderer.copyDepthControl(point,results)),"gradient depth readback covered");
                            for(unsigned column=0;column<3;++column) {
                                const auto& control=controls[point][column];
                                const float expected=gradient[std::size_t(control[3])*view.width+unsigned(control[2])];
                                require(results[column][0]==expected && results[column][1]==expected,
                                    "literal point sample and exact Load equal asymmetric CPU texel across all address modes");
                            }
                        }
                    }
                    // New UV pair helper on the asymmetric uploaded depth.
                    // Pair0 is independently expected well inside two cells;
                    // pair1 is nextafter-close to a boundary, NOT assumed to
                    // select mathematical floor. Its depth payload here is a
                    // literal-probe observation, not a separate main-raster oracle.
                    std::array<WaterUvDepthControl,2> pairRequests{};
                    std::vector<WaterDepthInputs> pairRows;
                    for(unsigned pair=0;pair<2;++pair) {
                        WaterRefractionPacket original{},candidate{};
                        original[3][3]=candidate[3][3]=1;
                        const float edge=7.f/view.height;
                        original[1]={pair?5.5f/view.width:4.75f/view.width,pair?std::nextafter(edge,0.f):7.5f/view.height,0,0};
                        candidate[1]={pair?5.5f/view.width:5.25f/view.width,pair?std::nextafter(edge,1.f):7.5f/view.height,0,0};
                        require(makeWaterUvDepthControl(original,candidate,view.width,view.height,
                            depthSampling.samplers[1],pairRequests[pair]),"asymmetric near-boundary and independent interior pair controls");
                        pairRows.insert(pairRows.end(),pairRequests[pair].inputs.begin(),pairRequests[pair].inputs.end());
                    }
                    for(unsigned repeat=0;repeat<2;++repeat) {
                        require(SUCCEEDED(gradientRenderer.recordDepthControl(pairRows)) &&
                            SUCCEEDED(gradientRenderer.submit()) && SUCCEEDED(gradientRenderer.wait(30000)),
                            "asymmetric UV pair sixteen-row batch repeatedly retires before reuse");
                        for(unsigned pair=0;pair<2;++pair) {
                            std::array<WaterDepthSamples,8> samples{};
                            for(unsigned row=0;row<8;++row)
                                require(SUCCEEDED(gradientRenderer.copyDepthControl(pair*8+row,samples[row])),"asymmetric UV neighborhood GPU copies");
                            pairRequests[pair].rasterDepth={samples[0][0][0],samples[0][1][0]};
                            WaterUvDepthTrace trace;
                            require(inspectWaterUvDepthControl(pairRequests[pair],samples,gradient,true,trace) &&
                                trace.complete && trace.matchingLocalTexels==std::array<unsigned,2>{1,1},
                                "all asymmetric GPU Loads equal CPU upload; center/cross/repeated controls exact and unique LOCAL value evidence only");
                            if(pair==0) require(trace.floorMatches[0] && trace.floorMatches[1] &&
                                samples[0][0][0]!=samples[0][1][0] && samples[0][2][1]==samples[0][0][1] &&
                                samples[1][2][1]==samples[0][1][1],"interior pair samples differ nonvacuously and cross Loads retain opposite CPU texels");
                        }
                    }
                    std::cout<<"[PASS] UV depth asymmetric GPU control: two interior/nextafter-boundary pairs, sixteen rows, unique local values, all24 Load/CPU, center/cross/repeated samples, three address modes and repeated fences; near-boundary floor NOT assumed, literal fixture NOT main raster proof"<<std::endl;
                    // Reverse-control batch changes every UV/texel after the
                    // previous readback retires. Exercise both sides of a texel
                    // boundary without treating CPU floor as a hardware oracle.
                    for(unsigned point=0;point<17;++point) {
                        WaterRefractionPacket stages{}; stages[3]={-2,1,1,1};
                        const float edge=5.f/view.width;
                        stages[0]={std::nextafter(edge,0.f),.35f,std::nextafter(edge,1.f),.65f};
                        stages[1]={.8f,.75f,0,0};
                        require(makeWaterDepthInputs(stages,view.width,view.height,depthSampling.samplers[1],controls[point]),
                            "reverse native batch preserves literal UV bits and addressed explicit fetch controls");
                    }
                    require(SUCCEEDED(gradientRenderer.recordDepthControl(controls)) &&
                        SUCCEEDED(gradientRenderer.submit()) && SUCCEEDED(gradientRenderer.wait(30000)),
                        "reverse depth-only batch reuses retired control target with fresh input rows");
                    for(unsigned point=0;point<17;++point) {
                        WaterDepthSamples results{};
                        require(SUCCEEDED(gradientRenderer.copyDepthControl(point,results)) && validWaterDepthSamples(results),
                            "reverse depth batch is finite and covered after retirement");
                        for(unsigned column=0;column<3;++column) {
                            const auto& control=controls[point][column];
                            require(results[column][1]==gradient[std::size_t(control[3])*view.width+unsigned(control[2])],
                                "reverse native exact Load remains shader-transfer CPU texel; boundary SampleLevel unclassified");
                        }
                    }
                }
            }
        }
    }
    require(sawRefractionFallback && sawRefractionRetained,"refraction fixtures cover both actual foreground guard decisions");
    require(sawDirect && sawReflection && sawOccludedLight,
        "term fixtures exercise punctual/reflected contributions and nonzero light behind zero shadow");
    WaterRenderer unsupportedTerms;
    require(FAILED(unsupportedTerms.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,&contactShadow,
        false,true)),"term instrumentation rejects non-production optics");
    TerrainTargetSet termResizeMain; WaterTermTargets termResizeTargets; bool termFresh=false;
    for(unsigned size:{8u,17u}) {
        require(SUCCEEDED(termResizeMain.prepare(device,config,size,9)) &&
            SUCCEEDED(termResizeTargets.prepare(device,termResizeMain,size,9,termFresh)) && termFresh &&
            termResizeTargets.resource(0)->GetDesc().Width==size &&
            termResizeTargets.resource(0)->GetDesc().Height==9,"term allocation resizes transactionally");
    }
    auto* priorTermPlane=termResizeTargets.resource(0);
    require(FAILED(termResizeTargets.prepare(device,termResizeMain,4097,9,termFresh)) &&
        !termFresh && termResizeTargets.resource(0)==priorTermPlane,
        "invalid term allocation preserves old owned planes without partial publication");
    std::cout<<"[PASS] Native water term/wave/sampling/refraction instrumentation: unchanged three-MRT hashes, point/trilinear LOD derivative oracles, real mip minification, zero/full/partial shoreline fade, both depth guards, chromatic UV oracles, sparse/full readback equality, reuse/resize and gate rejection"<<std::endl;

    // Water must ignore automatic room probes when an influencing manual probe
    // exists. Use two differently colored cubes and the same full-mask scene.
    std::vector<WaterProbeInfluence> waterInfluences(3);
    waterInfluences[0].sphere={0,0,0,1000}; waterInfluences[0].parameters={1,1,1,-1000};
    waterInfluences[0].index={0,-1,0,0};
    waterInfluences[1].sphere={0,0,0,1000}; waterInfluences[1].parameters={1,1,1,-1000};
    waterInfluences[1].index={3,-1,0,0};
    waterInfluences[2].sphere={2,0,0,16}; waterInfluences[2].parameters={1,1,.02f,-1000};
    waterInfluences[2].index={4,-1,0,1};
    WaterProbeVolumeSnapshot waterSelectionVolume;
    require(waterSelectionVolume.capture(source.identity().frame,source.identity().revision,
        997,8,std::move(waterInfluences),selectionBuckets)==WaterProbeVolumeCheck::Ready,
        "production water mixed automatic/manual probe fixture");
    TerrainLightingParameters probeOnlyLightingParameters=lightingParameters;
    probeOnlyLightingParameters.sunlight={{0,0,0}};
    WaterLightingSnapshot probeOnlyLighting;
    require(probeOnlyLighting.capture(source.identity().frame,source.identity().revision,
        probeOnlyLightingParameters,policy,nullptr,&productionAtmosphere)==WaterLightingCheck::Ready,
        "probe color controls disable punctual light to avoid masking differences with final clamp");
    std::vector<WaterProbeInfluence> waterBoxInfluences(2);
    waterBoxInfluences[0].sphere={0,0,0,1000}; waterBoxInfluences[0].parameters={1,1,1,-1000};
    waterBoxInfluences[0].index={0,-1,0,0};
    waterBoxInfluences[1].sphere={0,0,-5.5f,16}; waterBoxInfluences[1].parameters={1,1,1,-1000};
    waterBoxInfluences[1].index={4,-1,0,-1};
    waterBoxInfluences[1].box={.1f,0,0,0,0,.1f,0,0,0,0,.1f,0,0,0,0,1};
    WaterProbeVolumeSnapshot waterBoxVolume;
    require(waterBoxVolume.capture(source.identity().frame,source.identity().revision,
        998,8,std::move(waterBoxInfluences),selectionBuckets)==WaterProbeVolumeCheck::Ready,
        "production box weight retains zero distance weight plus forced void probe fixture");
    std::array<std::uint64_t,4> waterSelectionHashes{},waterNormalHashes{};
    for(unsigned variant=0;variant<4;++variant) {
        WaterParameters waterParameters=directParameters;
        // Keep reflected radiance nonzero in this synthetic above-water view:
        // its original positive Fresnel slope suppresses df2.y completely.
        waterParameters.fresnelScale=0.f; waterParameters.fresnelOffset=.5f;
        waterParameters.productionProbeSelection=variant!=0;
        waterParameters.productionProbeLevel=variant==2?0:3;
        const auto& waterVolume=variant==3?waterBoxVolume:waterSelectionVolume;
        WaterSnapshot waterSource;
        require(waterSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
            waterParameters)==WaterCheck::Ready,"production water probe source");
        WaterRenderer waterRenderer;
        require(SUCCEEDED(waterRenderer.create(device,queue,config,waterSource,&diagnostics,
            &directScene,true,&probeOnlyLighting,&probe,&localProbes,&waterVolume,
            true,&irradiance,&contactShadow,false,true)),"production water probe renderer creation");
        if(variant==1) {
            require(FAILED(waterRenderer.record(directSource,contactView)),
                "production water probe gate immutable");
            WaterParameters changed=waterParameters; changed.productionProbeLevel=0;
            WaterSnapshot changedSource;
            require(changedSource.capture(source.identity(),&draw,1,textures.data(),textures.size(),
                changed)==WaterCheck::Ready && FAILED(waterRenderer.record(changedSource,contactView)),
                "production water probe shader level immutable");
            WaterRenderer missingVolume;
            require(FAILED(missingVolume.create(device,queue,config,waterSource,&diagnostics,
                &directScene,true,&productionLighting,&probe,&localProbes)),
                "production water probe mode requires owned spatial volume and parallax");
        }
        require(SUCCEEDED(waterRenderer.record(waterSource,contactView)),"production water probe raster record");
        WaterSparseReadback baselineReflection;
        require(SUCCEEDED(baselineReflection.create(device,1)),"reflection baseline term readback");
        require(SUCCEEDED(baselineReflection.record(waterRenderer.readbackCommands(),waterRenderer.termOutput(2),0,0,6,5)),
            "reflection baseline term copy");
        std::array<CloudReadback,3> reads{};
        for(unsigned target=0;target<reads.size();++target)
            require(SUCCEEDED(reads[target].create(device,waterRenderer.output(target),view.width,
                view.height)) && SUCCEEDED(reads[target].record(waterRenderer.readbackCommands(),
                waterRenderer.output(target))),"production water probe raster readback");
        require(SUCCEEDED(waterRenderer.submit()) && SUCCEEDED(waterRenderer.wait(30000)),
            "production water probe raster retirement");
        if(variant) {
            WaterReflectionObservation observed;
            std::array<float,4> originalColor{},originalTerm{};
            require(SUCCEEDED(reads[0].copyRgbaPixel(6,5,originalColor,true)) &&
                SUCCEEDED(baselineReflection.copy(0,0,originalTerm)),"reflection baseline mapped after fence");
            const WaterReflectionControl bad{contactView.width,5,-1};
            require(FAILED(waterRenderer.record(waterSource,contactView,false,false,false,false,false,false,false,false,false,false,false,nullptr,&bad)),
                "reflection rejects out of range pixel");
            std::array<WaterSparseReadback,3> reflectionPackets;
            std::array<CloudReadback,3> reflectionColors;
            for(unsigned attempt=0;attempt<2;++attempt) {
                observed={};
                for(unsigned pass=0;pass<3;++pass) {
                    WaterReflectionControl control{6,5,int(pass)-1};
                    require(SUCCEEDED(waterRenderer.record(waterSource,contactView,false,false,false,false,false,false,false,false,false,false,false,nullptr,&control)),
                        "reflection private baseline-VS pipeline record");
                    auto& packet=reflectionPackets[pass]; auto& reflectionColor=reflectionColors[pass];
                    if(attempt) {
                        require(FAILED(packet.create(device,2)),"allocated sparse owner cannot silently be reused");
                        packet={}; // only after the preceding fenced pass retired
                    }
                    require(SUCCEEDED(packet.create(device,2)),"reflection sparse packet owner");
                    for(unsigned plane=0;plane<5;++plane)
                        require(SUCCEEDED(packet.record(waterRenderer.readbackCommands(),waterRenderer.termOutput(plane),0,plane,6,5)) &&
                            SUCCEEDED(packet.record(waterRenderer.readbackCommands(),waterRenderer.termOutput(plane),1,plane,7,5)),"reflection packet plus uncovered neighbor");
                    require(SUCCEEDED(reflectionColor.create(device,waterRenderer.output(0),view.width,view.height)) &&
                        SUCCEEDED(reflectionColor.record(waterRenderer.readbackCommands(),waterRenderer.output(0))) &&
                        SUCCEEDED(waterRenderer.submit()) && SUCCEEDED(waterRenderer.wait(30000)),"reflection readbacks retire before mapping");
                    require(SUCCEEDED(reflectionColor.copyRgbaPixel(6,5,observed.color,true)) && observed.color==originalColor,
                        "reflection private aggregate and ID passes keep exact baseline RGBA");
                    for(unsigned plane=0;plane<5;++plane) {
                        std::array<float,4> value{},outside{};
                        require(SUCCEEDED(packet.copy(0,plane,value)) && SUCCEEDED(packet.copy(1,plane,outside)) && outside==std::array<float,4>{},
                            "reflection scissor is restricted to one bottom-left pixel");
                        const unsigned target=pass?5+(pass-1)*5+plane:plane;
                        if(target<observed.packet.size()) observed.packet[target]=value;
                        else require(value==std::array<float,4>{-1,-1,-1,-1},"reflection trailing ID lanes padded");
                    }
                }
                observed.complete=true;
                require(observed.valid() && observed.packet[4]==originalTerm,"reflection packet valid and exactly matches original reflection term");
                if(variant==2) require(observed.packet[1][3]==2 && observed.packet[5][0]==0 && observed.packet[5][1]==0,
                    "level zero preserves both void probe selections in their original order");
                if(variant==3) require(observed.packet[2][3]==0,"box keeps original zero manual distance weight");
            }
            std::cout<<"[PASS] ReflectionReadbackReuse variant="<<variant
                <<" attempts=2 completedPasses=6 exactOriginalColorAndTerm=1 allocatedOwnerRecreateRejected=3"
                <<" resetOnlyAfterRetirement=1 fixtureLocationRepeated=1 noLiveSelectionClaim=1\n";
            require(SUCCEEDED(waterRenderer.record(waterSource,contactView)),"ordinary raster still reusable after reflection diagnostics");
            CloudReadback repeated;
            require(SUCCEEDED(repeated.create(device,waterRenderer.output(0),view.width,view.height)) &&
                SUCCEEDED(repeated.record(waterRenderer.readbackCommands(),waterRenderer.output(0))) &&
                SUCCEEDED(waterRenderer.submit()) && SUCCEEDED(waterRenderer.wait(30000)),"ordinary raster after reflection retires");
            CloudReadbackStats repeatedStats,baselineStats;
            require(SUCCEEDED(repeated.inspect(repeatedStats)) && SUCCEEDED(reads[0].inspect(baselineStats)) &&
                repeatedStats.hash==baselineStats.hash,"reflection diagnostics do not change ordinary color hash");
        }
        for(unsigned target=0;target<reads.size();++target) {
            CloudReadbackStats waterStats;
            require(SUCCEEDED(reads[target].inspect(waterStats)) && waterStats.finite &&
                waterStats.nonzeroPixels>0,"finite production water selection MRTs");
            if(target==0) waterSelectionHashes[variant]=waterStats.hash;
            if(target==2) waterNormalHashes[variant]=waterStats.hash;
        }
    }
    require(waterSelectionHashes[0]!=waterSelectionHashes[1] &&
        waterSelectionHashes[1]!=waterSelectionHashes[2] &&
        waterSelectionHashes[3]==waterSelectionHashes[2] &&
        waterNormalHashes[0]==waterNormalHashes[1] && waterNormalHashes[1]==waterNormalHashes[2],
        "water selection changes color, box zero distance weight matches void, and normal geometry is unchanged");
    require(waterNormalHashes[3]==waterNormalHashes[2],"water box selection preserves normal geometry");
    std::cout<<"[PASS] Production water probe raster: manual/automatic color negative controls, level-zero void, exact box/void weight control, finite MRTs and immutable gate/level/missing-volume rejection"<<std::endl;

    WaterShadowSnapshot staleShadow; shadowCascades={};
    for(auto& cascade:shadowCascades)
    {
        cascade.width=cascade.height=1; cascade.depth={1.f};
    }
    require(staleShadow.capture(source.identity().frame+1,source.identity().revision,
        std::move(shadowCascades),shadowMatrices,{{8.f,32.f,96.f,256.f}},
        {{0.f,0.f,1.f}},{{0.f,0.f,-1.f}},{{1.f,1.f}},0.f,0.f,true,false,true,
        1.f,shadowProjection,shadowProjection)==WaterShadowCheck::Ready,
        "stale water shadow fixture");
    WaterRenderer staleShadowRenderer;
    require(FAILED(staleShadowRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&selectionVolume,true,&irradiance,
        &staleShadow)),"water shadow rejects stale frame identity");
    std::cout<<"[PASS] Native water directional shadow: four owned R32 cascades, production split selection, comparison PCF and stale rejection"<<std::endl;

    std::vector<WaterProbeInfluence> boxInfluences(2);
    boxInfluences[0].sphere={0.f,0.f,0.f,1000.f};
    boxInfluences[0].parameters={1.f,1.f,1.f,-1000.f};
    boxInfluences[0].index={0,-1,0,0};
    boxInfluences[1].box={1.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,
        0.f,0.f,1.f,0.f,0.f,0.f,0.f,1.f};
    boxInfluences[1].sphere={2.f,0.f,0.f,4.f};
    boxInfluences[1].parameters={1.f,1.f,1.f,-1000.f};
    boxInfluences[1].index={4,-1,0,-1};
    WaterProbeVolumeSnapshot boxVolume;
    require(boxVolume.capture(source.identity().frame,source.identity().revision,996,8,
        std::move(boxInfluences),selectionBuckets)==WaterProbeVolumeCheck::Ready,
        "water probe-parallax box-volume fixture");
    WaterRenderer boxParallaxRenderer; diagnostics.clear();
    require(SUCCEEDED(boxParallaxRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&boxVolume,true)),
        "water box-probe-parallax renderer creation");
    require(SUCCEEDED(boxParallaxRenderer.record(source,view)),
        "water box-probe-parallax renderer record");
    std::array<CloudReadback,3> boxParallaxReadbacks{};
    for(unsigned index=0;index<boxParallaxReadbacks.size();++index)
        require(SUCCEEDED(boxParallaxReadbacks[index].create(device,
            boxParallaxRenderer.output(index),view.width,view.height)) &&
            SUCCEEDED(boxParallaxReadbacks[index].record(
            boxParallaxRenderer.readbackCommands(),boxParallaxRenderer.output(index))),
            "water box-probe-parallax MRT readback");
    require(SUCCEEDED(boxParallaxRenderer.submit()) &&
        SUCCEEDED(boxParallaxRenderer.wait(30000)),"water box-probe-parallax renderer submit");
    std::array<CloudReadbackStats,3> boxParallaxStats{};
    for(unsigned index=0;index<boxParallaxStats.size();++index)
        require(SUCCEEDED(boxParallaxReadbacks[index].inspect(boxParallaxStats[index])) &&
            boxParallaxStats[index].finite,"finite water box-probe-parallax MRT");
    require(boxParallaxStats[0].nonzeroPixels>0 &&
        boxParallaxStats[0].hash!=parallaxStats[0].hash &&
        boxParallaxStats[1].hash!=parallaxStats[1].hash &&
        boxParallaxStats[2].hash==parallaxStats[2].hash,
        "water box probe parallax changes only reflection evidence");
    WaterRenderer boxIrradianceRenderer; diagnostics.clear();
    require(SUCCEEDED(boxIrradianceRenderer.create(device,queue,config,source,&diagnostics,
        &scene,true,&lighting,&probe,&localProbes,&boxVolume,true,&irradiance)),
        "water box-irradiance renderer creation");
    require(SUCCEEDED(boxIrradianceRenderer.record(source,view)),
        "water box-irradiance renderer record");
    std::array<CloudReadback,3> boxIrradianceReadbacks{};
    for(unsigned index=0;index<boxIrradianceReadbacks.size();++index)
        require(SUCCEEDED(boxIrradianceReadbacks[index].create(device,
            boxIrradianceRenderer.output(index),view.width,view.height)) &&
            SUCCEEDED(boxIrradianceReadbacks[index].record(
                boxIrradianceRenderer.readbackCommands(),boxIrradianceRenderer.output(index))),
            "water box-irradiance MRT readback");
    require(SUCCEEDED(boxIrradianceRenderer.submit()) &&
        SUCCEEDED(boxIrradianceRenderer.wait(30000)),"water box-irradiance renderer submit");
    std::array<CloudReadbackStats,3> boxIrradianceStats{};
    for(unsigned index=0;index<boxIrradianceStats.size();++index)
        require(SUCCEEDED(boxIrradianceReadbacks[index].inspect(boxIrradianceStats[index])) &&
            boxIrradianceStats[index].finite,"finite water box-irradiance MRT");
    require(boxIrradianceStats[0].hash==boxParallaxStats[0].hash &&
        boxIrradianceStats[1].hash!=boxParallaxStats[1].hash &&
        boxIrradianceStats[2].hash==boxParallaxStats[2].hash,
        "water box irradiance preserves color and records parallax evidence");
    std::cout<<"[PASS] Native water probe parallax: sphere and oriented-box intersection, recentering and post-parallax environment rotation"<<std::endl;
}
}
