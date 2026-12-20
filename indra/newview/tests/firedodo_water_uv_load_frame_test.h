// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_uv_load_frame.h"
#include "../firedodo_water_uv_folded_compute.h"
#include "../firedodo_native_water_scene_resources.h"
#include "../firedodo_native_cloud_commands.h"
#include "../firedodo_water_arithmetic_probe.h"

static void runWaterUvLoadComputeGpu(ID3D12Device* device,ID3D12CommandQueue* queue) {
    using namespace firedodo_native;
    constexpr unsigned w=5,h=3,pixels=w*h;
    WaterSceneSampler sampler; sampler.filter=WaterSceneFilter::Point;
    require(waterUvFloorDepthSamplerAdmitted(sampler),"explicit floor candidate admits point clamp");
    sampler.filter=WaterSceneFilter::Linear;
    require(!waterUvFloorDepthSamplerAdmitted(sampler),"explicit floor never approximates linear filter");
    sampler.filter=WaterSceneFilter::Point;
    for(auto mode:{WaterSceneAddress::Repeat,WaterSceneAddress::Mirror,static_cast<WaterSceneAddress>(99)}) {
        sampler.u=mode; require(!waterUvFloorDepthSamplerAdmitted(sampler),"non-clamp U rejected");
        sampler.u=WaterSceneAddress::Clamp; sampler.v=mode;
        require(!waterUvFloorDepthSamplerAdmitted(sampler),"non-clamp V rejected"); sampler.v=WaterSceneAddress::Clamp;
    }
    std::vector<float> warp(pixels*4),depths(pixels*4),scene(pixels);
    std::array<std::vector<float>,5> inactive;
    for(auto& plane:inactive) plane.resize(pixels*4);
    // Unique, nonuniform bottom-origin ramp; floor Load is nonvacuous versus
    // deliberately different retained sample depths. Includes both clamps,
    // near-integer edges, padded rows and a clear pixel.
    for(unsigned p=0;p<pixels;++p) {
        scene[p]=float(p+1)/16;
        if(p==pixels-1) continue;
        const float u=p%5==0?-.01f:p%5==4?1.01f:(float(p%5)+.001f)/w;
        const float v=p<5?-.01f:p>=10?1.01f:(1.001f)/h;
        warp[p*4]=inactive[1][p*4]=u; warp[p*4+1]=inactive[1][p*4+1]=v;
        depths[p*4]=1; depths[p*4+2]=inactive[2][p*4+2]=.99f;
        inactive[4][p*4]=1;
    }
    // Emulate top-origin MRT storage; inactive CPU packets and scene upload
    // remain bottom-origin. The retired compute copy reverses MRT rows.
    for(unsigned x=0;x<w*4;++x) {
        std::swap(warp[x],warp[(h-1)*w*4+x]);
        std::swap(depths[x],depths[(h-1)*w*4+x]);
    }
    WaterFloatTextureUpload a,b,s;
    require(SUCCEEDED(a.create(device,w,h,warp,4)) && SUCCEEDED(b.create(device,w,h,depths,4)) &&
        SUCCEEDED(s.create(device,w,h,scene,1)),"Load ramp and retained native MRT inputs upload");
    WaterUvFoldedCompute compute;
    CloudCommandContext commands;
    require(SUCCEEDED(commands.create(device,queue)),"Load compute owned command fence");
    require(SUCCEEDED(compute.prepare(device,a.texture.Get(),b.texture.Get(),s.texture.Get())) &&
        SUCCEEDED(commands.begin(compute.pipeline())) && a.record(commands.list()) && b.record(commands.list()) &&
        s.record(commands.list()),"separate Load compute creates and uploads owned resources");
    for(auto* resource:{a.texture.Get(),b.texture.Get()}) {
        D3D12_RESOURCE_BARRIER barrier={}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_SOURCE};
        commands.list()->ResourceBarrier(1,&barrier);
    }
    require(SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"ramp upload retired");
    std::array<float,16> inverse{}; inverse[0]=inverse[5]=1; inverse[11]=-1; inverse[14]=-.9f; inverse[15]=1;
    for(unsigned repeat=0;repeat<4;++repeat) {
        const bool floorDepth=repeat%2!=0;
        require(SUCCEEDED(commands.begin(compute.pipeline())) &&
            compute.record(commands.list(),device,a.texture.Get(),b.texture.Get(),inverse,s.texture.Get(),floorDepth) &&
            SUCCEEDED(commands.submit()) && SUCCEEDED(commands.wait(30000)),"repeated sampled/Load native calculations retire");
        std::vector<std::array<float,4>> evidence; std::vector<float> calculated;
        WaterUvLoadFrameTrace trace;
        require(SUCCEEDED(compute.copyEvidence(evidence)) && SUCCEEDED(compute.copy(calculated)),"retired compute buffer copy");
        const bool accepted=inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,true,trace);
        if(!accepted) for(unsigned p=0;p<evidence.size();++p) {
            std::cout.precision(17);
            std::cout<<"[INFO] Load mode="<<floorDepth<<" p="<<p<<" uv="<<inactive[1][p*4]<<','<<inactive[1][p*4+1]
                <<" evidence="<<evidence[p][0]<<','<<evidence[p][1]<<','<<evidence[p][2]<<','<<evidence[p][3]<<std::endl;
        }
        require(accepted && trace.covered==pixels-1 &&
            trace.changedDepth==(floorDepth?pixels-1:0),"all integer Load addresses and depths equal CPU unique ramp, mode nonvacuous");
        for(unsigned p=0;p<pixels-1;++p) {
            WaterArithmeticEvidence model;
            require(waterArithmeticEvidence(inverse,{inactive[1][p*4],inactive[1][p*4+1],evidence[p][1]},model) &&
                model.models[2].valid && std::abs(model.models[2].divide-evidence[p][0])<1e-5f &&
                calculated[p]==evidence[p][0],"Load arithmetic independent native float32 oracle and root-buffer lane ABI");
        }
        const auto original=evidence;
        evidence[0][1]+=.01f; require(!inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,true,trace) && !trace.complete,"wrong consumed depth unpublishes"); evidence=original;
        evidence[0][2]=1; require(!inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,true,trace),"wrong explicit address rejected"); evidence=original;
        evidence.back()[1]=1; require(!inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,true,trace),"clear evidence cannot be invented"); evidence=original;
        require(!inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,false,trace),"unretired evidence rejected");
        evidence[0][0]=std::numeric_limits<float>::quiet_NaN(); require(!inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,true,trace),"nonfinite reconstruction rejected"); evidence=original;
        evidence.pop_back(); require(!inspectWaterUvLoadFrame(w,h,floorDepth,inactive,evidence,scene,true,trace),"short buffer rejected");
    }
    WaterFloatTextureUpload wrong;
    require(SUCCEEDED(wrong.create(device,2,2,std::vector<float>(4,.5f),1)) &&
        FAILED(compute.prepare(device,a.texture.Get(),b.texture.Get(),wrong.texture.Get())),"wrong scene extent rejected without replacing compute state");
    std::cout<<"[PASS] Native warped-depth Load compute: unique 5x3 ramp, explicit float32 floor/clamp, both origins, padded rows, clear pixels, depth changes, independent reconstruction, repeated mode fences and unpublished negatives"<<std::endl;
}
