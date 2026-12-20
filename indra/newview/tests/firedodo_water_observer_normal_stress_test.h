// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Synthetic stress only: no captured GL data or production renderer mutation.
namespace firedodo_native_test {
inline void runObserverNormalStress(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& input,
    const firedodo_native::WaterFrameView& inputView,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow) {
    using namespace firedodo_native;
    unsigned cases=0,rejections=0;
    for(unsigned height:{256u,257u})for(unsigned seed=0;seed<3;++seed) {
        auto textures=input.normalTextures();
        for(auto& texture:textures) {
            texture.filter=SkyTextureFilter::Linear;texture.mips.clear();
            SkyTextureMip mip;mip.width=mip.height=64;mip.bytes.resize(64*64*4);
            std::uint32_t random=0x137be15u+seed;
            for(unsigned p=0;p<64*64;++p) {
                for(unsigned c=0;c<2;++c) {random=random*1664525u+1013904223u;mip.bytes[p*4+c]=std::uint8_t(random>>24);}
                mip.bytes[p*4+2]=255;mip.bytes[p*4+3]=255;
            }
            texture.mips.push_back(std::move(mip));texture.revision=skyTextureContentRevision(texture);
        }
        WaterDrawSource draw;draw.resource=input.draws()[0].resource;draw.revision=input.draws()[0].revision;
        draw.vertices=input.vertices().data();draw.vertexCount=input.vertices().size();
        draw.indices=input.indices().data();draw.indexCount=input.indices().size();
        auto parameters=input.parameters();parameters.phaseTime=17.f+float(seed)*31.17f;
        WaterSnapshot source;require(source.capture(input.identity(),&draw,1,textures.data(),textures.size(),parameters)==WaterCheck::Ready,"stress snapshot");
        auto view=inputView;view.width=256;view.height=height;const auto pixels=std::size_t(view.width)*view.height;
        std::vector<float> color(pixels*4,1.f),depth(pixels,.8f),mask(pixels,1.f);
        for(std::size_t p=0;p<pixels;++p) {
            color[p*4]=.1f+.6f*float(p%view.width)/float(view.width);
            color[p*4+1]=.2f+.2f*float(p/view.width)/float(view.height);color[p*4+2]=.4f;
        }
        WaterSceneInputSnapshot resized;
        require(resized.capture(source.identity().frame,source.identity().revision,view.width,view.height,
            std::move(color),std::move(depth),std::move(mask),scene.sampling())==WaterSceneCheck::Ready,"stress owned scene");
        WaterRenderer renderer;require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&resized,true,
            &lighting,&probe,&local,&volume,true,&irradiance,&shadow,false,true)),"stress renderer");
        require(SUCCEEDED(renderer.record(source,view)),"stress baseline");const auto baseline=readNormalFrame(device,renderer,view);
        WaterNormalFrame packet;packet.identity=source.identity();packet.width=view.width;packet.height=view.height;
        packet.drawPrimitives={{{0,unsigned(source.indices().size()/3)}}};packet.pixels.resize(pixels);
        for(auto& pixel:packet.pixels)for(auto& wave:pixel.samples)wave[3]=1;
        WaterNormalFrameDiagnostic sampler;bool retained=false;
        require(SUCCEEDED(sampler.record(renderer,source,view,packet,0,true,false,false,false,retained))&&retained,"stress independent ownership pass");
        const auto owners=readNormalFrame(device,renderer,view);
        std::size_t selected=pixels;
        for(std::size_t p=0;p<pixels;++p)if(owners.values[8][p*4+2]==1 && baseline.values[0][p*4+3]==1) {selected=p;break;}
        require(selected<pixels,"stress nonvacuous covered owner");
        const float primitive=owners.values[8][selected*4],drawId=owners.values[8][selected*4+1];
        require(primitive>=1 && primitive==std::floor(primitive) && primitive<=float(source.indices().size()/3) && drawId==1,"stress bounded independently observed owner");
        packet.pixels[selected].owner={{unsigned(primitive)-1,0,1,0}};require(packet.valid(),"stress packet owner validated");
        WaterRefractionStageRequests requests(7);
        for(auto& request:requests)request.pixelOwner={{unsigned(selected%view.width),unsigned(selected/view.width),unsigned(primitive)-1,0}};
        require(waterRefractionStageRequestsValid(packet,requests),"stress bounded duplicate role requests");
        require(SUCCEEDED(renderer.record(source,view,false,false,true)),"stress independent refraction MRT oracle");
        const auto stageOracle=readNormalFrame(device,renderer,view);
        require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained))&&retained && baseline.exact(readNormalFrame(device,renderer,view)),"stress oracle restores all original planes");
        for(unsigned policy=0;policy<4;++policy) {
        observerNormalStressPolicy=policy;
        WaterNormalFrameDiagnostic observer;
        require(SUCCEEDED(observer.record(renderer,source,view,packet,-1,false,false,false,false,retained,true,&requests))&&retained,"stress original buffered observer");
        const auto observed=readNormalFrame(device,renderer,view);
        unsigned exactBits=0;for(unsigned plane=0;plane<9;++plane) {
            bool exact=false;require(SUCCEEDED(baseline.copies[plane].comparePixelBits(observed.copies[plane],true,exact)),"stress raw plane comparison");
            if(exact)exactBits|=1u<<plane;
        }
        WaterObserverNormalDrift normal;
        require(measureWaterObserverNormalDrift(baseline.values[2],observed.values[2],baseline.values[0],baseline.values[0],view.width,view.height,normal),"stress normal independent full image");
        // Fail closed on main drift. No buffer mapping/admission on that branch.
        const bool admitted=(exactBits&15)==15;
        bool stagesExact=false;
        if(admitted) {
            WaterRefractionStageRecords records;require(SUCCEEDED(observer.copyRefractionStages(records)),"stress buffer one write per role after retirement");
            stagesExact=true;
            for(unsigned role=0;role<7;++role)for(unsigned stage=0;stage<5;++stage)
                if(std::memcmp(records[role].stages[stage].data(),&stageOracle.values[stage+4][selected*4],16))stagesExact=false;
        }
        else ++rejections;
        require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained))&&retained && baseline.exact(readNormalFrame(device,renderer,view)),"stress all-nine exact original restoration");
        std::cout<<"INFO observerNormalStress case="<<cases++<<" extent="<<view.width<<","<<view.height<<" seed="<<seed<<" policy="<<policy
            <<" mainExactBits="<<(exactBits&15)<<" ordinaryNineExactBits="<<exactBits
            <<" normalChangedPixels="<<normal.image.rgbaBitChanged<<" normalChangedComponents="
            <<normal.changedComponents[0]<<","<<normal.changedComponents[1]<<","<<normal.changedComponents[2]<<","<<normal.changedComponents[3]
            <<" bufferRead="<<admitted<<" mainGateExact="<<admitted<<" independentStageOracleExact="<<stagesExact
            <<" stageParityCertified=0 restoreNineExact=1 syntheticOnly=1 productionAccepted=0\n";
        if(policy==3)require(admitted && exactBits==511 && !normal.image.rgbaBitChanged && stagesExact,"moved normal output full-image nine and independent seven-role five-stage oracle exact");
        }
        observerNormalStressPolicy=0;
    }
    std::cout<<"PASS observerNormalStressExecution=1 cases="<<cases<<" rejectedObservers="<<rejections
        <<" heights=2 seeds=3 policies=4 wholeImageCompared=1 failedGateNotWaived=1 restoreNineExact=1 actualFrameReplay=0 productionAccepted=0\n";
}
}
