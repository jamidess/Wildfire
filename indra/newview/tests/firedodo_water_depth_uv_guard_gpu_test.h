// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_sparse_readback.h"
#include "../firedodo_water_frame_stage_probe.h"

namespace firedodo_native_test {
inline void runDepthUvGuard(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& source,
    const firedodo_native::WaterFrameView& view,const firedodo_native::WaterSceneInputSnapshot& originalScene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow) {
    using namespace firedodo_native;
    const unsigned x=6,y=5;
    // Independent uploaded oracle: immediately adjacent texels on either side
    // of U=.5 have exact different depth values. No GL texture/depth/Z input.
    std::vector<float> depth(std::size_t(view.width)*view.height);
    for(unsigned row=0;row<view.height;++row) for(unsigned col=0;col<view.width;++col)
        depth[std::size_t(row)*view.width+col]=col<view.width/2?.2f:.98f;
    WaterSceneSampling sampling=originalScene.sampling(); sampling.captured=true;
    sampling.samplers[1].filter=WaterSceneFilter::Point;
    WaterSceneInputSnapshot scene;
    require(scene.capture(source.identity().frame,source.identity().revision,view.width,view.height,
        originalScene.color(),depth,originalScene.exclusion(),sampling)==WaterSceneCheck::Ready,"UV guard owned split-depth oracle");
    WaterRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&scene,true,&lighting,&probe,
        &local,&volume,true,&irradiance,&shadow,false,true)),"UV guard native resources");
    std::array<std::vector<float>,9> original;
    WaterRefractionPacket baseline{}; std::array<float,4> originalColor{};
    std::array<float,2> markers{}; std::array<std::array<float,4>,2> branchColors{};
    for(unsigned phase=0;phase<6;++phase) {
        WaterGuardControl control{x,y,0,false,true,{}};
        if(phase==2) control.guardUv={{baseline[1][0],baseline[1][1]}};
        // Independent texel centers avoid treating an implementation's
        // subtexel sampling precision as an exact nearest-boundary oracle.
        if(phase==3) control.guardUv={{.5f-.5f/view.width,.5f}};
        if(phase==4) control.guardUv={{.5f+.5f/view.width,.5f}};
        bool retained=false;
        HRESULT hr=phase==0?renderer.record(source,view):phase==5?renderer.recordOriginalReplay(source,view,retained):
            renderer.record(source,view,false,false,true,false,false,false,false,false,false,false,false,phase>=2?&control:nullptr);
        require(SUCCEEDED(hr) && (phase!=5 || retained),"UV guard original/refraction/negative/left/right/restore schedule");
        WaterSparseReadback packetRead;
        if(phase>0 && phase<5) {
            require(SUCCEEDED(packetRead.create(device,2)),"UV guard bounded packet and outside-scissor oracle");
            for(unsigned plane=0;plane<5;++plane) for(unsigned point=0;point<2;++point)
                require(SUCCEEDED(packetRead.record(renderer.readbackCommands(),renderer.termOutput(plane),point,plane,
                    point?9:x,point?10:y)),"UV guard sparse copy");
        }
        std::array<CloudReadback,9> copies;
        const unsigned planes=phase==0 || phase==5?9u:1u;
        for(unsigned plane=0;plane<planes;++plane) {
            auto* resource=plane<3?renderer.output(plane):plane==3?renderer.depthOutput():renderer.termOutput(plane-4);
            require(SUCCEEDED(copies[plane].create(device,resource,view.width,view.height)) &&
                SUCCEEDED(copies[plane].record(renderer.readbackCommands(),resource)),"UV guard owned color/restore readback");
        }
        require(SUCCEEDED(renderer.submit()) && FAILED(renderer.record(source,view,false,false,true,false,false,false,
            false,false,false,false,false,&control)) && SUCCEEDED(renderer.wait(30000)),"UV guard forbids in-flight reuse and retires before publication");
        std::array<float,4> color{};
        require(SUCCEEDED(copies[0].copyRgbaPixel(x,y,color,true)) && color[3]==1,"UV guard nonvacuous covered original alpha");
        if(phase==0) originalColor=color;
        if(phase==0 || phase==5) for(unsigned plane=0;plane<9;++plane) {
            std::vector<float> data;
            require(SUCCEEDED(plane==3?copies[plane].copyR32f(data,true):copies[plane].copyRgba32f(data,true)),"UV guard original nine-plane data");
            if(!phase) original[plane]=std::move(data);
            else require(waterFrameBitsEqual(original[plane],data),"UV guard actual ordinary restoration nine planes bit exact");
        }
        if(phase>0 && phase<5) {
            WaterRefractionPacket packet{};
            for(unsigned plane=0;plane<5;++plane) {
                std::array<float,4> outside{};
                require(SUCCEEDED(packetRead.copy(0,plane,packet[plane])) &&
                    SUCCEEDED(packetRead.copy(1,plane,outside)),"UV guard retired packet mapping");
                if(phase>=2) require(outside==std::array<float,4>{},"UV guard one-pixel bottom-left scissor");
            }
            if(phase==1) { baseline=packet; require(color==originalColor,"UV guard reference instrumentation exact original color"); }
            if(phase==2) require(waterDepthBoundaryGuardBaselineExact(baseline,packet,originalColor,color),
                "native-UV negative control requires exact complete packet and all original RGBA bits");
            if(phase>=3) {
                require(waterDepthUvGuardInputsUnchanged(baseline,packet) && color[3]==originalColor[3],
                    "UV guard all non-target bits and alpha exact; .05 guard still original");
                require(packet[2][2]==(phase==3?.2f:.98f),"adjacent nearest texels reproduce independent uploaded depth oracle");
                markers[phase-3]=packet[3][3]; branchColors[phase-3]=color;
            }
        }
    }
    require(markers[0]!=markers[1] && branchColors[0]!=branchColors[1],"UV-only native depth lookup actually changes guard and RGB");
    WaterGuardControl invalid{x,y,0,false,true,{{.5f,.5f}}}; invalid.warpedSceneZ=true;
    require(FAILED(renderer.record(source,view,false,false,true,false,false,false,false,false,false,false,false,&invalid)),"mixed literal-Z/UV rejected before recording");
    std::cout<<"[PASS] DepthUvGuard: native-UV negative packet/RGBA exact; adjacent nearest texels .2/.98 flip guard/RGB; non-target input bits/alpha/scissor exact; actual original nine-plane restore511\n";
}
}
