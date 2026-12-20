// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
// Owned synthetic scenes only. No actual-frame parity or baseline replacement.
namespace firedodo_native_test {
inline void runObserverColorStress(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& input,
    const firedodo_native::WaterFrameView& inputView,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow) {
    using namespace firedodo_native;
    unsigned cases=0,controlColorDriftScenes=0,rejections=0;
    for(unsigned height:{512u,513u,1749u})for(unsigned seed=0;seed<2;++seed)for(unsigned profile=0;profile<3;++profile) {
        std::uint32_t random=0x137be15u+seed;
        const auto next=[&]() {random=random*1664525u+1013904223u;return float(random>>8)/16777216.f;};
        auto textures=input.normalTextures();
        for(auto& texture:textures) {
            texture.filter=SkyTextureFilter::Linear;texture.mips.clear();
            SkyTextureMip mip;mip.width=mip.height=64;mip.bytes.resize(64*64*4);
            for(unsigned p=0;p<64*64;++p) {
                mip.bytes[p*4]=std::uint8_t(next()*256);mip.bytes[p*4+1]=std::uint8_t(next()*256);
                mip.bytes[p*4+2]=255;mip.bytes[p*4+3]=255;
            }
            texture.mips.push_back(std::move(mip));texture.revision=skyTextureContentRevision(texture);
        }
        WaterDrawSource draw;draw.resource=input.draws()[0].resource;draw.revision=input.draws()[0].revision;
        draw.vertices=input.vertices().data();draw.vertexCount=input.vertices().size();
        draw.indices=input.indices().data();draw.indexCount=input.indices().size();
        auto parameters=input.parameters();parameters.phaseTime=17.f+float(seed)*31.17f;
        parameters.shorelineFade=profile!=0;
        WaterSnapshot source;require(source.capture(input.identity(),&draw,1,textures.data(),textures.size(),parameters)==WaterCheck::Ready,"color stress owned snapshot");
        auto view=inputView;view.width=height==1749?2042:512;view.height=height;
        view.matrices[0].modelViewProjection[12]=.3f;view.matrices[0].modelViewProjection[13]=.1f;
        const auto pixels=std::size_t(view.width)*view.height;
        std::vector<float> color(pixels*4,1.f),depth(pixels,.8f),mask(pixels,1.f);
        for(std::size_t p=0;p<pixels;++p) {
            if(profile==0) {
                color[p*4]=.1f+.6f*float(p%view.width)/float(view.width);
                color[p*4+1]=.2f+.2f*float(p/view.width)/float(view.height);color[p*4+2]=.4f;
            }else {
                for(unsigned c=0;c<3;++c)color[p*4+c]=next()*(profile==2?2.f:1.f);
                depth[p]=.79f+next()*.19f;
                mask[p]=profile==1?.0006f+next()*.03f:1.f;
            }
        }
        WaterSceneInputSnapshot resized;
        require(resized.capture(source.identity().frame,source.identity().revision,view.width,view.height,
            std::move(color),std::move(depth),std::move(mask),scene.sampling())==WaterSceneCheck::Ready,"color stress owned scene");
        WaterRenderer renderer;require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&resized,true,
            &lighting,&probe,&local,&volume,true,&irradiance,&shadow,false,true)),"color stress renderer");
        require(SUCCEEDED(renderer.record(source,view)),"color stress baseline");const auto baseline=readNormalFrame(device,renderer,view);
        WaterNormalFrame packet;packet.identity=source.identity();packet.width=view.width;packet.height=view.height;
        packet.drawPrimitives={{{0,unsigned(source.indices().size()/3)}}};packet.pixels.resize(pixels);
        for(auto& pixel:packet.pixels)for(auto& wave:pixel.samples)wave[3]=1;
        WaterNormalFrameDiagnostic sampler;bool retained=false;
        require(SUCCEEDED(sampler.record(renderer,source,view,packet,0,true,false,false,false,retained))&&retained,"color stress independent ownership pass");
        // Four distinct physical witnesses mirror capture10923's request count,
        // unlike the older seven-duplicate-role synthetic normal stress.
        std::array<std::size_t,4> selected{};
        {const auto owners=readNormalFrame(device,renderer,view);
            std::vector<std::size_t> eligible;
            for(std::size_t p=0;p<pixels;++p)if(owners.values[8][p*4+2]==1 && baseline.values[0][p*4+3]==1)eligible.push_back(p);
            require(eligible.size()>=4,"color stress nonvacuous four-pixel coverage");
            for(unsigned role=0;role<4;++role) {
                const auto p=selected[role]=eligible[(eligible.size()-1)*role/3];
                const float primitive=owners.values[8][p*4],drawId=owners.values[8][p*4+1];
                require(primitive>=1 && primitive==std::floor(primitive) && primitive<=float(source.indices().size()/3) && drawId==1,"color stress bounded observed owner");
                packet.pixels[p].owner={{unsigned(primitive)-1,0,1,0}};
            }
        }
        require(packet.valid(),"color stress packet owner validated");
        WaterRefractionStageRequests requests(4);
        for(unsigned role=0;role<4;++role) {
            const auto p=selected[role];requests[role].pixelOwner={{unsigned(p%view.width),unsigned(p/view.width),packet.pixels[p].owner[0],0}};
        }
        require(waterRefractionStageRequestsValid(packet,requests),"color stress role requests");
        require(SUCCEEDED(renderer.record(source,view,false,false,true)),"color stress independent legacy-MRT oracle");
        const auto stageOracle=readNormalFrame(device,renderer,view);
        std::size_t covered=0,partialFade=0;
        for(std::size_t p=0;p<pixels;++p)if(baseline.values[0][p*4+3]==1) {
            ++covered;const float fade=stageOracle.values[7][p*4+1];
            if(fade>0 && fade<1.f/60)++partialFade;
        }
        require(covered>0 && (profile==0 || partialFade>0),"color stress nonvacuous coverage and fractional final fade");
        require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained))&&retained && baseline.exact(readNormalFrame(device,renderer,view)),"color stress oracle restores nine");
        for(unsigned policy=0;policy<3;++policy) {
            observerColorStressPolicy=policy;WaterNormalFrameDiagnostic observer;
            require(SUCCEEDED(observer.record(renderer,source,view,packet,-1,false,false,false,false,retained,true,&requests))&&retained,"color stress buffered observer");
            const auto observed=readNormalFrame(device,renderer,view);
            unsigned exactBits=0;for(unsigned plane=0;plane<9;++plane) {
                bool exact=false;require(SUCCEEDED(baseline.copies[plane].comparePixelBits(observed.copies[plane],true,exact)),"color stress raw plane comparison");
                if(exact)exactBits|=1u<<plane;
            }
            std::array<std::size_t,4> components{};std::size_t changed=0;float maximum=0;
            for(std::size_t p=0;p<pixels;++p) {
                bool any=false;for(unsigned c=0;c<4;++c) {
                    const auto at=p*4+c;
                    if(std::memcmp(&baseline.values[0][at],&observed.values[0][at],4)) {++components[c];any=true;}
                    maximum=std::max(maximum,std::abs(baseline.values[0][at]-observed.values[0][at]));
                }changed+=any;
            }
            if(policy==0 && changed)++controlColorDriftScenes;
            require(bool(exactBits&1)==(changed==0),"color stress raw target and independent component counters agree");
            const bool admitted=(exactBits&15)==15;bool stagesExact=false;
            if(admitted) {
                WaterRefractionStageRecords records;require(SUCCEEDED(observer.copyRefractionStages(records)),"color stress retired single-writer buffer");
                stagesExact=true;for(unsigned role=0;role<4;++role)for(unsigned stage=0;stage<5;++stage)
                    if(std::memcmp(records[role].stages[stage].data(),&stageOracle.values[stage+4][selected[role]*4],16))stagesExact=false;
            }else ++rejections;
            require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained))&&retained && baseline.exact(readNormalFrame(device,renderer,view)),"color stress exact nine restoration");
            std::cout<<"INFO observerColorStress case="<<cases++<<" extent="<<view.width<<","<<view.height<<" seed="<<seed<<" profile="<<profile<<" policy="<<policy
                <<" mainExactBits="<<(exactBits&15)<<" ordinaryNineExactBits="<<exactBits<<" colorChangedPixels="<<changed
                <<" coveredPixels="<<covered<<" partialFadePixels="<<partialFade<<" requestCount=4 distinctPhysicalPixels=4"
                <<" colorChangedComponents="<<components[0]<<","<<components[1]<<","<<components[2]<<","<<components[3]<<" maximumColorDelta="<<maximum
                <<" bufferRead="<<admitted<<" independentStageOracleExact="<<stagesExact<<" restoreNineExact=1 actualFrameReplay=0 productionAccepted=0\n";
        }
        observerColorStressPolicy=0;
    }
    std::cout<<"PASS observerColorStressExecution=1 cases="<<cases<<" controlColorDriftScenes="<<controlColorDriftScenes<<" rejectedObservers="<<rejections
        <<" heights=3 seeds=2 profiles=3 policies=3 requestCount=4 distinctPhysicalPixels=4 failedMainGateNotWaived=1 restoreNineExact=1 actualFrameReplay=0 productionAccepted=0\n";
}
}
