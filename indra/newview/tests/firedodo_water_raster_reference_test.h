// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_compute_fixture.h"
#include "../firedodo_native_water_optics.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_native_cloud_readback.h"
#include <array>
#include <cmath>

namespace firedodo_native_test {
// Real PS inputs, not synthetic compute packets. Deliberately include nonunit
// W: the old tests with W=1 cannot distinguish W from its reciprocal.
inline void runWaterRasterReferencePosition(ID3D12Device* device,ID3D12CommandQueue* queue) {
    using namespace firedodo_native;
    using Microsoft::WRL::ComPtr;
    const std::string shader=std::string("#define WATER_WARP_ROUNDED_RECONSTRUCTION 1\n")+
        "#define WATER_WARP_RASTER_REFERENCE 1\n"+nativeWaterOpticsShader()+R"(
cbuffer Fixture:register(b0) { uint fixture; }
struct Vertex { float4 position:SV_Position; float3 reference:TEXCOORD0; };
Vertex vs(uint id:SV_VertexID) {
    float2 ndc=id==0?float2(-1,-1):(id==1?float2(3,-1):float2(-1,3));
    float w=fixture==0?1:(fixture==1?4:(id==0?2:(id==1?4:8)));
    float4 clip=float4(ndc*w,.75*w,w);
    Vertex v; v.position=clip; v.reference=productionWaterReference(clip); return v;
}
struct Output { float4 position:SV_Target0; float4 reference:SV_Target1; float4 uv:SV_Target2; };
Output ps(Vertex v) {
    Output o; o.position=v.position; o.reference=float4(v.reference,1);
    float2 baseline=v.reference.xy/v.reference.z*.5+.5;
    o.uv=float4(productionWaterRasterReference(v.position,float2(8,8),baseline),baseline); return o;
}
)";
    ComPtr<ID3DBlob> vertex,pixel,error,serialized;
    for(bool vs:{true,false}) {
        const HRESULT hr=D3DCompile(shader.data(),shader.size(),"water-position-fixture",nullptr,nullptr,
            vs?"vs":"ps",vs?"vs_5_0":"ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,0,
            vs?vertex.GetAddressOf():pixel.GetAddressOf(),&error);
        if(FAILED(hr) && error) std::cerr<<static_cast<const char*>(error->GetBufferPointer());
        require(SUCCEEDED(hr),"actual raster reference shaders compile");
    }
    D3D12_ROOT_PARAMETER parameter{}; parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameter.Constants.Num32BitValues=1; parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_VERTEX;
    D3D12_ROOT_SIGNATURE_DESC description{}; description.NumParameters=1; description.pParameters=&parameter;
    require(SUCCEEDED(D3D12SerializeRootSignature(&description,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&error)),
        "actual raster reference root serialization");
    ComPtr<ID3D12RootSignature> root;
    require(SUCCEEDED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
        IID_PPV_ARGS(&root))),"actual raster reference root");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC state{}; state.pRootSignature=root.Get();
    state.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()}; state.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
    state.SampleMask=UINT_MAX; state.SampleDesc.Count=1;
    state.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    state.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID; state.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;
    state.RasterizerState.DepthClipEnable=TRUE; state.NumRenderTargets=3;
    state.BlendState.IndependentBlendEnable=TRUE;
    for(unsigned i=0;i<3;++i) {
        state.RTVFormats[i]=DXGI_FORMAT_R32G32B32A32_FLOAT;
        state.BlendState.RenderTarget[i].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    ComPtr<ID3D12PipelineState> pipeline;
    require(SUCCEEDED(device->CreateGraphicsPipelineState(&state,IID_PPV_ARGS(&pipeline))),"actual raster reference PSO");
    std::array<ComPtr<ID3D12Resource>,3> targets;
    D3D12_RESOURCE_DESC texture{}; texture.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width=texture.Height=8; texture.DepthOrArraySize=texture.MipLevels=1;
    texture.Format=DXGI_FORMAT_R32G32B32A32_FLOAT; texture.SampleDesc.Count=1;
    texture.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors=3;
    ComPtr<ID3D12DescriptorHeap> descriptors;
    require(SUCCEEDED(device->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&descriptors))),"actual raster reference RTV heap");
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> handles;
    for(unsigned i=0;i<3;++i) {
        require(SUCCEEDED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&texture,
            D3D12_RESOURCE_STATE_RENDER_TARGET,nullptr,IID_PPV_ARGS(&targets[i]))),"actual raster reference targets");
        handles[i]=descriptors->GetCPUDescriptorHandleForHeapStart();
        handles[i].ptr+=i*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        device->CreateRenderTargetView(targets[i].Get(),nullptr,handles[i]);
    }
    CloudCommandContext commands; require(SUCCEEDED(commands.create(device,queue)),"actual raster reference fenced owner");
    double maxCoordinateError=0,maxWError=0; unsigned reciprocalDiscriminating=0;
    for(unsigned fixture=0;fixture<3;++fixture) {
        std::array<CloudReadback,3> copies;
        require(SUCCEEDED(commands.begin(pipeline.Get())),"actual raster reference begin after retirement");
        auto* list=commands.list(); list->SetGraphicsRootSignature(root.Get());
        list->SetGraphicsRoot32BitConstant(0,fixture,0); list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        const D3D12_VIEWPORT viewport={0,0,8,8,0,1}; const D3D12_RECT scissor={0,0,8,8};
        list->RSSetViewports(1,&viewport); list->RSSetScissorRects(1,&scissor);
        list->OMSetRenderTargets(3,handles.data(),FALSE,nullptr);
        const float clear[4]={}; for(const auto handle:handles) list->ClearRenderTargetView(handle,clear,0,nullptr);
        list->DrawInstanced(3,1,0,0);
        for(unsigned i=0;i<3;++i) {
            D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Transition={targets[i].Get(),0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1,&barrier);
            require(SUCCEEDED(copies[i].create(device,targets[i].Get(),8,8)) &&
                SUCCEEDED(copies[i].record(list,targets[i].Get())),"actual raster reference owned readbacks");
            std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter); list->ResourceBarrier(1,&barrier);
        }
        require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"actual raster reference retired");
        std::array<std::vector<float>,3> data;
        for(unsigned i=0;i<3;++i) require(SUCCEEDED(copies[i].copyRgba32f(data[i],false)) && data[i].size()==256,
            "actual raster reference complete FP32 readback");
        double fixtureUvError=0;
        for(unsigned y=0;y<8;++y) for(unsigned x=0;x<8;++x) {
            const std::size_t at=(y*8+x)*4;
            const double nx=2*(x+.5)/8-1,ny=1-2*(y+.5)/8;
            const double b1=(nx+1)/4,b2=(ny+1)/4,b0=1-b1-b2;
            const double reciprocal=fixture==0?1:(fixture==1?.25:b0/2+b1/4+b2/8);
            const double expectedW=1/reciprocal,denominator=.5+double(.2f)*reciprocal;
            const double wError=std::abs(data[0][at+3]-expectedW);
            maxWError=std::max(maxWError,wError);
            require(data[0][at]==x+.5f && data[0][at+1]==y+.5f && data[0][at+2]==.75f &&
                wError<2e-6*expectedW,"actual SV_Position exports pixel centers, depth and W (not reciprocal W)");
            if(fixture) require(std::abs(data[0][at+3]-reciprocal)>.5,"nonunit hardware W distinguished from reciprocal");
            for(unsigned axis=0;axis<2;++axis) {
                const double ndc=axis?ny:nx,expected=.5*ndc/denominator+.5;
                const double actual=data[2][at+axis],baseline=data[2][at+axis+2];
                const double errorUv=std::abs(actual-expected);
                maxCoordinateError=std::max(maxCoordinateError,errorUv); fixtureUvError=std::max(fixtureUvError,errorUv);
                require(std::abs(baseline-expected)<2e-6,"perspective varying agrees with independent barycentric oracle");
                if(fixture && std::abs(.5*ndc/(.5+double(.2f)*expectedW)+.5-expected)>.01)
                    ++reciprocalDiscriminating;
            }
        }
        std::cout<<"WaterRasterReferencePosition fixture="<<fixture<<" covered=64 maxUvError="<<fixtureUvError
            <<" actualPSWNotReciprocal=1\n"<<std::flush;
    }
    require(reciprocalDiscriminating>100,"actual raster test nonvacuously distinguishes the rejected W convention");
    require(maxCoordinateError<2e-6,"raster-coordinate helper agrees with actual unequal-W perspective raster");
    std::cout<<"[PASS] Actual raster reference: fixtures=3 pixels=192 maxWError="<<maxWError
        <<" maxCoordinateError="<<maxCoordinateError<<" wrongConventionDiscriminating="<<reciprocalDiscriminating
        <<" originalGLVertexLoweringUnobserved=1 productionAccepted=0\n";
}
inline void runWaterRasterReference(ID3D12Device* device,ID3D12CommandQueue* queue) {
    struct Input { std::array<float,4> pixel,extentFallback; };
    struct Output { std::array<float,4> uv; };
    std::vector<Input> inputs;
    // Synthetic SV_Position packets, not reconstructed or claimed live GL data.
    // Odd dimensions, both depth endpoints, positive raw PS W spanning a
    // wide range and positive/negative reference denominators. W=.2,z=0
    // exercises exactly singular float32 reconstruction at both corners.
    for(float w:{.03125f,.2f,.5f,1.f,2.f,16.f})
        for(float z:{0.f,.125f,.5f,.875f,1.f})
            for(const auto& extent:std::array<std::array<float,2>,3>{{{{8,8}},{{3841,1978}},{{4096,4095}}}}) {
                inputs.push_back({{{.5f,.5f,z,w}},{{extent[0],extent[1],.3f,.4f}}});
                inputs.push_back({{{extent[0]-.5f,extent[1]-.5f,z,w}},{{extent[0],extent[1],.3f,.4f}}});
            }
    const auto ordinaryCount=inputs.size();
    auto invalid=inputs.front(); invalid.extentFallback[0]=0; inputs.push_back(invalid);
    invalid=inputs.front(); invalid.pixel[3]=0; inputs.push_back(invalid);
    invalid=inputs.front(); invalid.pixel[3]=-1; inputs.push_back(invalid);
    invalid=inputs.front(); invalid.pixel[0]=INFINITY; inputs.push_back(invalid);
    invalid=inputs.front(); invalid.extentFallback[1]=INFINITY; inputs.push_back(invalid);
    const std::string shader=std::string("#define WATER_WARP_ROUNDED_RECONSTRUCTION 1\n")+
        "#define WATER_WARP_RASTER_REFERENCE 1\n"+firedodo_native::nativeWaterOpticsShader()+R"(
struct Input { float4 pixel,extentFallback; }; struct Output { float4 uv; };
StructuredBuffer<Input> inputs:register(t0); RWStructuredBuffer<Output> outputs:register(u0);
[numthreads(1,1,1)] void cs(uint3 id:SV_DispatchThreadID) {
    Input i=inputs[id.x]; Output o;
    o.uv=float4(productionWaterRasterReference(i.pixel,i.extentFallback.xy,i.extentFallback.zw),0,1);
    outputs[id.x]=o; }
)";
    const auto output=computeFixture<Input,Output>(device,queue,shader,inputs);
    unsigned singular=0; double maximum=0;
    for(std::size_t i=0;i<inputs.size();++i) {
        const auto& in=inputs[i]; const auto& actual=output[i].uv;
        require(actual[2]==0 && actual[3]==1 && std::isfinite(actual[0]) && std::isfinite(actual[1]),
            "raster coordinate output bounded and finite");
        const double denominator=2*double(in.pixel[2])-1+double(.2f)/in.pixel[3];
        // Test the exactly singular FLOAT32 path, independently of the real-
        // arithmetic oracle (which retains .2f's small representation error).
        const float roundedZ=static_cast<float>(2*double(in.pixel[2])-1);
        const float roundedBias=static_cast<float>(double(.2f)/in.pixel[3]);
        const float roundedDenominator=static_cast<float>(double(roundedZ)+roundedBias);
        if(i>=ordinaryCount || roundedDenominator==0) {
            require(actual[0]==in.extentFallback[2] && actual[1]==in.extentFallback[3],
                "invalid extent/nonfinite/nonpositive raw-W/singular denominator keeps native fallback UV exactly");
            if(i<ordinaryCount) ++singular;
            continue;
        }
        for(unsigned axis=0;axis<2;++axis) {
            const double ndc=axis?1-2*double(in.pixel[1])/in.extentFallback[1]:
                2*double(in.pixel[0])/in.extentFallback[0]-1;
            // Independent derivation: interpolate homogeneous clip divided by
            // W first; then recover perspective reference with +.2 AFTER it.
            const double clip=ndc*in.pixel[3];
            const double clipZ=(2*double(in.pixel[2])-1)*in.pixel[3];
            const double expected=.5*(clip/(clipZ+double(.2f)))+.5;
            const double error=std::abs(actual[axis]-expected);
            maximum=std::max(maximum,error);
            if(!(std::abs(denominator)>.001 && error<2e-6*std::max(1.,std::abs(expected))))
                std::cerr<<"raster-reference oracle packet="<<i<<" axis="<<axis<<" z="<<in.pixel[2]
                    <<" rawW="<<in.pixel[3]<<" extent="<<in.extentFallback[0]<<","<<in.extentFallback[1]
                    <<" denominator="<<denominator<<" actual="<<actual[axis]<<" expected="<<expected
                    <<" error="<<error<<std::endl;
            require(std::abs(denominator)>.001 && error<2e-6*std::max(1.,std::abs(expected)),
                "analytical raster reference agrees with independent homogeneous-perspective oracle");
        }
    }
    require(singular==6,"both corners/all extents exercise the exact float32 singular fallback");
    std::cout<<"[PASS] Raster-reference compute hypothesis: ordinaryPackets="<<ordinaryCount
        <<" singularFallbacks="<<singular<<" invalidPackets=5 maxIndependentOracleError="<<maximum
        <<" liveGLInputsUnobserved=1 interpolationParityCertified=0 productionAccepted=0\n";
}
}
