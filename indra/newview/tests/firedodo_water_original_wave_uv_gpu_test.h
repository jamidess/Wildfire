// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_water_frame_stage_probe.h"
#ifdef FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
#include "../firedodo_water_original_wave_uv_frame.h"
#endif
namespace firedodo_native_test {
static unsigned waveUvColorRejected=0,waveUvColorCompleted=0;
#ifdef FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
static unsigned waveUvLiveFrames=0;
#endif
#ifdef FIREDODO_WATER_WAVE_REFRACTION_STRESS_TEST
// Separate from the ten historical fixtures: rotate the water normal basis
// while retaining geometry, samplers, scene and immutable original bytecode.
// A failed observer negative is measured, never treated as lookup evidence.
inline void runWaveRefractionStress(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& source,
    const firedodo_native::WaterFrameView& inputView,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow){
    using namespace firedodo_native;WaterRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&scene,true,&lighting,&probe,&local,&volume,true,
        &irradiance,&shadow,false,true)),"refraction rotated-basis stress renderer");
    unsigned rejected=0;
    for(unsigned fixture=0;fixture<12;++fixture){
        auto view=inputView;auto& matrix=view.matrices[0];
        const float angle=.071f+float(fixture)*.137f,c=std::cos(angle),s=std::sin(angle);
        matrix.normalTransform={{c,-s*.3f,s,0,s,c,.17f*s,0,-s,.11f*s,c,0}};
        matrix.modelViewProjection[0]=.87123f;matrix.modelViewProjection[5]=1.0004884004592896f;
        matrix.modelViewProjection[3]=.0032123f;matrix.modelViewProjection[12]=.25f;matrix.modelViewProjection[15]=1.125f;
        std::array<CloudReadback,9> baseline,candidate,copies;bool retained=false;
        const auto capture=[&](std::array<CloudReadback,9>& destination){
            for(unsigned p=0;p<9;++p){auto* r=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
                require(SUCCEEDED(destination[p].create(device,r,view.width,view.height)) &&
                    SUCCEEDED(destination[p].record(renderer.readbackCommands(),r)),"stress nine-plane recording");}
            require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"stress retirement");
        };
        const auto compare=[&](const std::array<CloudReadback,9>& reference){unsigned bits=0;
            for(unsigned p=0;p<9;++p){bool same=false;CloudReadbackStats stats;
                require(SUCCEEDED(copies[p].inspect(stats)) && stats.finite && stats.pixels==UINT64(view.width)*view.height &&
                    SUCCEEDED(copies[p].comparePixelBits(reference[p],true,same)),"stress readable finite immutable comparison");
                if(same)bits|=1u<<p;}
            return bits;
        };
        // The first ordinary record allocates the targets; private replay
        // deliberately refuses to allocate/resize them.
        require(SUCCEEDED(renderer.record(source,view)),"stress original record");capture(baseline);
        require(SUCCEEDED(renderer.recordOriginalWaveUv(source,view,WaterOriginalWaveUvStage::DeltaCompiledNegative,retained)) && retained,
            "stress existing delta inactive negative");capture(copies);const auto inactive=compare(baseline);
        require(inactive==511,"rotated-basis actual delta PS negative must be exact");
        require(SUCCEEDED(renderer.recordOriginalWaveUv(source,view,WaterOriginalWaveUvStage::DeltaModel,retained)) && retained,
            "stress actual delta reference");capture(candidate);
        unsigned negative[2]{};
        for(unsigned phase=0;phase<2;++phase){const auto stage=phase?WaterOriginalWaveUvStage::RefractionDeltaNegative:
                WaterOriginalWaveUvStage::RefractionBaselineNegative;
            require(SUCCEEDED(renderer.recordOriginalWaveUv(source,view,stage,retained)) && retained,"stress observer export-off");
            capture(copies);negative[phase]=compare(phase?candidate:baseline);
        }
        require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained,"stress original restoration");
        capture(copies);require(compare(baseline)==511,"stress original nine-plane restoration");
        rejected+=negative[0]!=511 || negative[1]!=511;
        std::cout<<"OriginalWaveRefractionStress fixture="<<fixture<<" deltaInactiveExact="<<inactive
            <<" observerOriginalExact="<<negative[0]<<" observerDeltaExact="<<negative[1]
            <<" originalRestoreExact=511 variedBasis=1 fractionalPerspective=1 lookupPublished=0 productionAccepted=0\n"<<std::flush;
    }
    std::cout<<"[PASS] OriginalWaveRefractionStress fixtures=12 observerRejected="<<rejected
        <<" originalNegativesAndRestoresExact=511 lookupPublished=0 syntheticOnly=1 productionAccepted=0\n";
}
#endif
inline void runOriginalWaveUv(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& source,
    const firedodo_native::WaterFrameView& view,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow,
    unsigned fixture,bool clipped=false){
    using namespace firedodo_native;WaterRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&scene,true,&lighting,&probe,&local,&volume,true,
        &irradiance,&shadow,false,true)),"original-color wave-UV fixture");
    bool retained=true;
#ifdef FIREDODO_WATER_WAVE_UV_DELTA_TEST
    const auto retainedStage=WaterOriginalWaveUvStage::DeltaRetainedNegative;
    const auto inactiveStage=WaterOriginalWaveUvStage::DeltaCompiledNegative;
    const auto activeStage=WaterOriginalWaveUvStage::DeltaModel;
#elif defined(FIREDODO_WATER_WAVE_UV_IDENTITY_TEST)
    const auto retainedStage=WaterOriginalWaveUvStage::SnapIdentityRetainedNegative;
    const auto inactiveStage=WaterOriginalWaveUvStage::CompiledNegative;
    const auto activeStage=WaterOriginalWaveUvStage::SnapIdentityModel;
#else
    const auto retainedStage=WaterOriginalWaveUvStage::RetainedNegative;
    const auto inactiveStage=WaterOriginalWaveUvStage::CompiledNegative;
    const auto activeStage=WaterOriginalWaveUvStage::FloatModel;
#endif
    require(FAILED(renderer.recordOriginalWaveUv(source,view,WaterOriginalWaveUvStage::FloatModel,retained)) && !retained,
        "original wave-UV cannot invent target baseline");
    std::array<CloudReadback,9> baseline;unsigned candidateExact=0,compiledNegativeExact=0,covered=0;
    for(unsigned phase=0;phase<5;++phase){
        retained=false;const HRESULT hr=phase==0?renderer.record(source,view):phase==4?renderer.recordOriginalReplay(source,view,retained):
            renderer.recordOriginalWaveUv(source,view,phase==1?retainedStage:phase==3?activeStage:inactiveStage,retained);
        require(SUCCEEDED(hr),"original/wave-UV negative/candidate/restore recording");if(phase)require(retained,"original-color cached VS/root/targets retained");
        bool overwritten=true;
        require(FAILED(renderer.recordOriginalWaveUv(source,view,WaterOriginalWaveUvStage::FloatModel,overwritten)) && !overwritten,
            "wave-UV unsubmitted overwrite rejected");
        std::array<CloudReadback,9> copies;
        for(unsigned p=0;p<9;++p){auto* r=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
            require(SUCCEEDED(copies[p].create(device,r,view.width,view.height)) && SUCCEEDED(copies[p].record(renderer.readbackCommands(),r)),
                "wave-UV all nine complete image copies");}
        require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"wave-UV every owner retires before reading");
        unsigned exactMask=0;
        for(unsigned p=0;p<9;++p){CloudReadbackStats stats{};
            require(SUCCEEDED(copies[p].inspect(stats)) && stats.finite && stats.pixels==UINT64(view.width)*view.height,"wave-UV finite complete images");
            if(!phase){if(!p)covered=unsigned(stats.nonzeroPixels);baseline[p]=std::move(copies[p]);}
            else{bool exact=false;require(SUCCEEDED(copies[p].comparePixelBits(baseline[p],true,exact)),"wave-UV exact image-byte comparison");
                if(exact)exactMask|=1u<<p;}
        }
        if(phase==1 || phase==4)require(exactMask==511,"wave-UV retained-PS negative and original restoration require all nine exact planes");
        if(phase==2)compiledNegativeExact=exactMask;
        if(phase==3){candidateExact=exactMask;require(exactMask&8u,"wave-UV positive keeps full D32 exactly, actual original RGB shader executed");
#ifdef FIREDODO_WATER_WAVE_UV_IDENTITY_TEST
            if(fixture==7)require(exactMask==511,"snap-identity perspective fixture keeps all original nine planes exactly");
            if(fixture==9)require(exactMask!=511,"snap-identity candidate remains reachable on fractional fixture");
#endif
        }
        std::cout<<"OriginalWaveUvColor fixture="<<fixture<<" phase="<<phase<<" exactNinePlaneMask="<<exactMask
            <<" covered="<<covered<<" clipped="<<clipped<<" originalVSRootTargetsRetained="<<(phase?retained:true)
            <<" samePixelBytecodeForInactiveAndActive=1 actualOriginalRGBShader=1 literalGLUVBound=0 productionAccepted=0 parityCertified=0\n";
    }
    require(covered>0,"original-color wave-UV nonvacuous coverage");
#ifdef FIREDODO_WATER_WAVE_REFRACTION_TEST
    if(fixture==0 || fixture==7 || fixture==8 || fixture==9){
        std::array<CloudReadback,9> delta;
        const auto capture=[&](std::array<CloudReadback,9>& copies){
            for(unsigned p=0;p<9;++p){auto* r=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
                require(SUCCEEDED(copies[p].create(device,r,view.width,view.height)) &&
                    SUCCEEDED(copies[p].record(renderer.readbackCommands(),r)),"refraction complete nine-plane copies");}
            require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"refraction retirement");
        };
        require(SUCCEEDED(renderer.recordOriginalWaveUv(source,view,activeStage,retained)) && retained,"immutable diagnostic delta replay");
        capture(delta);
        for(unsigned phase=0;phase<4;++phase){
            const auto stage=static_cast<WaterOriginalWaveUvStage>(unsigned(WaterOriginalWaveUvStage::RefractionBaselineNegative)+phase);
            require(SUCCEEDED(renderer.recordOriginalWaveUv(source,view,stage,retained)) && retained,"controlled refraction PSO");
            std::array<CloudReadback,9> copies;capture(copies);unsigned exact=0;
            for(unsigned p=0;p<9;++p){bool same=false;CloudReadbackStats stats;
                require(SUCCEEDED(copies[p].inspect(stats)) && stats.finite && stats.pixels==UINT64(view.width)*view.height &&
                    SUCCEEDED(copies[p].comparePixelBits(phase%2?delta[p]:baseline[p],true,same)),"refraction readable paired targets");
                if(same)exact|=1u<<p;
            }
            std::cout<<"OriginalWaveRefraction fixture="<<fixture<<" phase="<<phase<<" exactPlanes="<<exact
                <<" exportEnabled="<<(phase>=2)<<" waveDeltaEnabled="<<(phase%2)
                <<" sameObserverPS=1 immutableOriginalBaseline=1 productionAccepted=0\n"<<std::flush;
            require(phase<2?exact==511:(exact&15)==15,"observer negatives require all nine exact, exports require unchanged first three MRTs and D32");
        }
        require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained,"refraction actual original restoration");
        std::array<CloudReadback,9> restore;capture(restore);
        for(unsigned p=0;p<9;++p){bool exact=false;require(SUCCEEDED(restore[p].comparePixelBits(baseline[p],true,exact)) && exact,
            "refraction all nine original planes restored");}
        std::cout<<"[PASS] OriginalWaveRefraction fixture="<<fixture<<" negativeOriginalExact=511 negativeDeltaExact=511"
            <<" exportMainAndDepthExact=15 restoreExact=511 syntheticOnly=1 liveLookupUnproven=1 productionAccepted=0\n";
    }
#endif
    auto stale=view;++stale.width;
    for(auto stage:{WaterOriginalWaveUvStage::RetainedNegative,WaterOriginalWaveUvStage::CompiledNegative,WaterOriginalWaveUvStage::FloatModel,
        WaterOriginalWaveUvStage::SnapIdentityRetainedNegative,WaterOriginalWaveUvStage::SnapIdentityModel,
        WaterOriginalWaveUvStage::DeltaRetainedNegative,WaterOriginalWaveUvStage::DeltaCompiledNegative,WaterOriginalWaveUvStage::DeltaModel,
        WaterOriginalWaveUvStage::RefractionBaselineNegative,WaterOriginalWaveUvStage::RefractionDeltaNegative,
        WaterOriginalWaveUvStage::RefractionBaseline,WaterOriginalWaveUvStage::RefractionDelta})
        require(FAILED(renderer.recordOriginalWaveUv(source,stale,stage,retained)) && !retained,"wave-UV stale extent fails closed");
#ifndef FIREDODO_WATER_FRAGMENT_UV_COMPACT_TEST
    require(FAILED(renderer.recordOriginalWaveUv(source,view,WaterOriginalWaveUvStage::DeltaModel,retained)) && !retained &&
        !renderer.readbackCommands(),"large payload cannot silently select an unavailable compact delta model");
#endif
    require(FAILED(renderer.recordOriginalWaveUv(source,view,WaterOriginalWaveUvStage::None,retained)) && !retained &&
        FAILED(renderer.recordOriginalWaveUv(source,view,static_cast<WaterOriginalWaveUvStage>(99),retained)) && !retained,"wave-UV invalid selectors fail closed");
    const bool admitted=compiledNegativeExact==511 && (!clipped || candidateExact==511);
    waveUvColorRejected+=!admitted;++waveUvColorCompleted;
    std::cout<<"[PASS] OriginalWaveUvAdmission fixture="<<fixture<<" retainedNegativeAndRestoreMask=511 compiledInactiveMask="<<compiledNegativeExact
        <<" candidateExactMask="<<candidateExact<<" originalColorBaselineAdmitted="<<admitted
        <<" covered="<<covered<<" clipped="<<clipped<<" syntheticOnly=1 sceneRGBParityUnproven=1 productionAccepted=0\n";
#ifdef FIREDODO_WATER_WAVE_UV_LIVE_FRAME_TEST
    if(fixture==0 || fixture==7 || fixture==8 || fixture==9){
        std::array<const CloudReadback*,9> originals{};for(unsigned p=0;p<9;++p)originals[p]=&baseline[p];
        std::vector<float> before,after;
        require(SUCCEEDED(baseline[0].copyRgba32f(after,true)),"live-frame synthetic original readback");before=after;
        for(std::size_t p=0;p<after.size();p+=4)if(after[p+3]>0)before[p]-=.125f;
        std::array<CloudReadback,9> copies;bool submitted=false,uncertain=false;WaterOriginalWaveUvFrame result;
#ifdef FIREDODO_WATER_WAVE_REFRACTION_TEST
        std::array<CloudReadback,9> retainedCandidate;
        auto* candidateOwner=&retainedCandidate;
#else
        std::array<CloudReadback,9>* candidateOwner=nullptr;
#endif
        require(FAILED(measureWaterOriginalWaveUvFrame(renderer,device,source,view,originals,before,after,copies,submitted,uncertain,result,
            WaterOriginalWaveUvStage::RetainedNegative)) && !submitted && !uncertain && !result.complete,
            "measurement rejects non-model selectors without touching owners");
        auto missing=originals;missing[8]=nullptr;
        require(FAILED(measureWaterOriginalWaveUvFrame(renderer,device,source,view,missing,before,after,copies,submitted,uncertain,result)) &&
            !result.complete && !result.candidateMeasured && !submitted && !uncertain,"live-frame incomplete original rejected");
        submitted=true;
        require(FAILED(measureWaterOriginalWaveUvFrame(renderer,device,source,view,originals,before,after,copies,submitted,uncertain,result)) &&
            submitted && !result.complete,"live-frame pending owner not touched");submitted=false;
        uncertain=true;
        require(FAILED(measureWaterOriginalWaveUvFrame(renderer,device,source,view,originals,before,after,copies,submitted,uncertain,result)) &&
            uncertain && !result.complete,"live-frame uncertain owner not touched");uncertain=false;
        require(SUCCEEDED(measureWaterOriginalWaveUvFrame(renderer,device,source,view,originals,before,after,copies,submitted,uncertain,result,activeStage,candidateOwner)) &&
            result.complete && result.negativesAccepted() && result.exactControl(4) && result.candidateMeasured && result.pointPlanesComplete &&
            result.trace.complete && result.trace.exactDepth && !submitted && !uncertain,"actual live-frame runner controls restore and full D32");
        require(result.model==activeStage,"actual runner records the selected model, not a mislabeled old candidate");
        if(clipped)require(result.phases[3].exactPlanes==511,"live-frame clipped fallback exact");
#ifdef FIREDODO_WATER_WAVE_UV_IDENTITY_TEST
        if(fixture==7)require(result.phases[3].exactPlanes==511,"actual identity runner preserves perspective no-op exactly");
#endif
        for(unsigned p=0;p<result.pointPlaneCount;++p){const auto& point=result.pointPlanes[p];
            require(point.complete && point.baseline[0]==point.location.baseline && point.candidate[0]==point.location.candidate,
                "actual eight-plane point readbacks match the immutable paired colors");
            for(unsigned q=0;q<p;++q)require(point.location.x!=result.pointPlanes[q].location.x || point.location.y!=result.pointPlanes[q].location.y,
                "point planes deduplicate extrema and regression locations");
        }
        for(unsigned p=0;p<5;++p)std::cout<<"OriginalWaveUvLiveFixture fixture="<<fixture<<" phase="<<p
            <<" exactPlanes="<<result.phases[p].exactPlanes<<" retired="<<result.phases[p].retired
            <<" retained="<<result.phases[p].retained<<" readable="<<result.phases[p].readable
            <<" syntheticBeforeAfter=1 productionAccepted=0\n";
        std::cout<<"[PASS] OriginalWaveUvLiveFixture fixture="<<fixture<<" negativesExact=1 restoreExact=1 exactD32=1"
            <<" measured="<<result.candidateMeasured<<" invariants="<<result.invariantsAccepted()
            <<" pointPlanes="<<result.pointPlaneCount<<" pointPlanesComplete="<<result.pointPlanesComplete
            <<" syntheticBeforeAfter=1 liveGLRGBUnproven=1 productionAccepted=0\n";++waveUvLiveFrames;
#ifdef FIREDODO_WATER_WAVE_REFRACTION_TEST
        WaterOriginalWaveRefractionFrame observed;
        const auto check=[&](const WaterFrameView& usedView,const WaterOriginalWaveUvFrame& selection){
            return measureWaterOriginalWaveRefractionFrame(renderer,device,source,usedView,originals,retainedCandidate,selection,
                copies,submitted,uncertain,observed);
        };
        auto bad=result;bad.sourceFrame++;require(FAILED(check(view,bad)) && !renderer.readbackCommands(),"refraction stale selection frame rejected");
        bad=result;bad.model=WaterOriginalWaveUvStage::FloatModel;require(FAILED(check(view,bad)),"refraction wrong model rejected");
        bad=result;bad.phases[2].exactPlanes=510;require(FAILED(check(view,bad)),"refraction failed parent negative rejected");
        bad=result;bad.pointPlanes[0].candidate[3][0]+=.25f;require(FAILED(check(view,bad)),"refraction swapped point packet rejected");
        bad=result;bad.pointPlanes[0].location.x=view.width;require(FAILED(check(view,bad)),"refraction out-of-bounds point rejected");
        bad=result;bad.pointPlaneCount=13;require(FAILED(check(view,bad)),"refraction excessive count rejected");
        auto changed=view;changed.width++;require(FAILED(check(changed,result)),"refraction stale extent rejected");
        submitted=true;require(FAILED(check(view,result)) && submitted,"refraction pending owner retained");submitted=false;
        uncertain=true;require(FAILED(check(view,result)) && uncertain,"refraction uncertain owner retained");uncertain=false;
        require(FAILED(measureWaterOriginalWaveRefractionFrame(renderer,device,source,view,originals,retainedCandidate,result,
            retainedCandidate,submitted,uncertain,observed)),"refraction destination cannot overwrite immutable candidate");
        require(SUCCEEDED(check(view,result)) && observed.interpretable() && observed.pointCount==result.pointPlaneCount &&
            !submitted && !uncertain,"actual controlled refraction frame restores both nine-plane references and preserves outputs");
        for(unsigned phase=0;phase<7;++phase)std::cout<<"OriginalWaveRefractionLiveFixture fixture="<<fixture<<" phase="<<phase
            <<" exactPlanes="<<observed.phases[phase].exactPlanes<<" retired="<<observed.phases[phase].retired
            <<" retained="<<observed.phases[phase].retained<<" readable="<<observed.phases[phase].readable
            <<" syntheticOnly=1 productionAccepted=0\n";
        std::cout<<"[PASS] OriginalWaveRefractionLiveFixture fixture="<<fixture<<" points="<<observed.pointCount
            <<" interpretable=1 sameCandidateCopies=1 liveLookupUnproven=1 productionAccepted=0\n";
#endif
    }
#endif
}
}
