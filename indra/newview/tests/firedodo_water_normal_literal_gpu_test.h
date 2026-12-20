// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_native_cloud_readback.h"
#include "../firedodo_native_water_renderer.h"
#include "../firedodo_water_reference_stage_probe.h"
#ifdef FIREDODO_WATER_NORMAL_FRAME_TEST
#include "firedodo_water_normal_frame_gpu_test.h"
#endif
#ifdef FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST
#include "firedodo_water_observer_color_stress_test.h"
#elif defined(FIREDODO_WATER_OBSERVER_NORMAL_STRESS_TEST)
#include "firedodo_water_observer_normal_stress_test.h"
#endif

namespace firedodo_native_test {
inline void runNormalLiteral(ID3D12Device* device,ID3D12CommandQueue* queue,
    const firedodo_native::TerrainPipelineConfig& config,const firedodo_native::WaterSnapshot& inputSource,
    const firedodo_native::WaterFrameView& view,const firedodo_native::WaterSceneInputSnapshot& scene,
    const firedodo_native::WaterLightingSnapshot& lighting,const firedodo_native::WaterProbeSnapshot& probe,
    const firedodo_native::WaterProbeArraySnapshot& local,const firedodo_native::WaterProbeVolumeSnapshot& volume,
    const firedodo_native::WaterIrradianceArraySnapshot& irradiance,const firedodo_native::WaterShadowSnapshot& shadow,
    unsigned fixture) {
    using namespace firedodo_native;
    require(inputSource.draws().size()==1,"normal literal fixture one indexed draw");
    WaterDrawSource draw; draw.resource=inputSource.draws()[0].resource; draw.revision=inputSource.draws()[0].revision;
    draw.vertices=inputSource.vertices().data(); draw.vertexCount=inputSource.vertices().size();
    draw.indices=inputSource.indices().data(); draw.indexCount=inputSource.indices().size();
    auto parameters=inputSource.parameters(); parameters.blendFactor=0;
    WaterSnapshot source;
    require(source.capture(inputSource.identity(),&draw,1,inputSource.normalTextures().data(),inputSource.normalTextures().size(),
        parameters)==WaterCheck::Ready,"normal literal zero-blend owned fixture");
#ifdef FIREDODO_WATER_OBSERVER_COLOR_STRESS_TEST
    if(fixture==4)runObserverColorStress(device,queue,config,source,view,scene,lighting,probe,local,volume,irradiance,shadow);
    return;
#elif defined(FIREDODO_WATER_OBSERVER_NORMAL_STRESS_TEST)
    if(fixture==4)runObserverNormalStress(device,queue,config,source,view,scene,lighting,probe,local,volume,irradiance,shadow);
    return;
#endif
    WaterRenderer renderer;
    require(SUCCEEDED(renderer.create(device,queue,config,source,nullptr,&scene,true,&lighting,&probe,
        &local,&volume,true,&irradiance,&shadow,false,true)),"normal literal fixture creation");
    WaterNormalLiteralControl control; control.width=view.width; control.height=view.height;
    control.x=view.width/2-2; control.y=view.height/2-1;
    // Odd-X lane with nonconstant W: fine Y derivatives differ from the
    // coarse quad anchor. Even-X/even-Y controls above intentionally agree.
    if(fixture==8 || fixture==9) ++control.x;
    for(auto& sample:control.samples) sample[3]=1;
    bool retained=false;
    WaterRenderer* current=&renderer;
    require(FAILED(renderer.recordNormalLiteralControl(source,view,control,retained)) && !retained,
        "normal control requires original owned targets");
    auto read=[&]() {
        std::array<CloudReadback,9> copies;
        for(unsigned plane=0;plane<9;++plane) {
            auto* resource=plane<3?current->output(plane):plane==3?current->depthOutput():current->termOutput(plane-4);
            require(SUCCEEDED(copies[plane].create(device,resource,view.width,view.height)) &&
                SUCCEEDED(copies[plane].record(current->readbackCommands(),resource)),"normal nine-plane copies");
        }
        require(SUCCEEDED(current->submit()) && SUCCEEDED(current->wait(30000)),"normal control retirement");
        WaterNormalLiteralPoint result{};
        for(unsigned plane=0;plane<9;++plane) require(SUCCEEDED(plane==3?
            copies[plane].copyR32fPixel(control.x,control.y,result[plane][0],true):
            copies[plane].copyRgbaPixel(control.x,control.y,result[plane],true)),"normal bounded pixel readback");
        return result;
    };
    require(SUCCEEDED(renderer.record(source,view)),"original full pixel"); const auto original=read();
    require(original[0][3]==1,"normal point covered");
    require(SUCCEEDED(renderer.record(source,view,true)),"owned wave observation"); const auto waves=read();
    for(unsigned wave=0;wave<3;++wave) for(unsigned c=0;c<3;++c) control.samples[wave][c]=waves[wave+6][c];
    // Fixture pixel (6,7) is strictly inside the first indexed triangle of the
    // unrotated quad. Live callers instead require admitted native ownership.
    control.primitive=0; control.draw=0;
    const auto nativeSamples=control.samples;
    unsigned rgbChanges=0;
    for(unsigned phase=0;phase<5;++phase) {
        control.active=phase==1 || phase==2 || phase==3;
        control.samples=nativeSamples;
        if(phase==2) for(auto& sample:control.samples) { sample[0]=.75f; sample[1]=-.5f; sample[2]=1.f; }
        if(phase==3) control.primitive=1-control.primitive; // wrong-owner negative
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "cached VS/root/raster/targets retained for one-fragment literal");
        bool overwritten=true;
        require(FAILED(renderer.recordNormalLiteralControl(source,view,control,overwritten)) && !overwritten,
            "normal control cannot replace an unsubmitted PSO");
        const auto value=read();
        if(phase!=2) require(waterNormalLiteralPointExact(original,value),
            "inactive/native-literal/wrong-owner all nine original pixel planes exact");
        else {
            require(waterNormalLiteralIndependentExact(original,value),
                "active sample counterfactual keeps coverage/alpha/fade/raster depth exact");
            for(unsigned c=0;c<3;++c) rgbChanges+=value[0][c]!=original[0][c];
        }
        if(phase==3) control.primitive=1-control.primitive;
    }
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained,"restore cached ORIGINAL full raster");
    const auto restored=read();
    require(waterNormalLiteralPointExact(original,restored),"full original pixel restore all nine exact");
    control.policy=WaterNormalSamplePolicy::NativeGradient; control.active=false;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
        "native gradient inactive record");
    require(waterNormalLiteralPointExact(original,read()),"native gradient inactive all-nine exact");
    control.active=true;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
        "native default-gradient negative record");
    const auto defaultGradient=read();
    const bool gradientNegativeExact=waterNormalLiteralPointExact(original,defaultGradient);
    unsigned fineRGBChanges=0;
    WaterNormalLiteralPoint finePoint{};
    if(gradientNegativeExact) {
        control.policy=WaterNormalSamplePolicy::NativeFineGradient;
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "native fine-gradient counterfactual record");
        const auto fine=read(); finePoint=fine;
        require(waterNormalLiteralIndependentExact(original,fine),"native fine gradient alpha/fade/D32 exact");
        for(unsigned c=0;c<3;++c) fineRGBChanges+=fine[0][c]!=original[0][c];
        control.primitive=1;
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained &&
            waterNormalLiteralPointExact(original,read()),"native fine wrong primitive all-nine original exact");
        control.primitive=0;
    }
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"native gradient restores all-nine cached original");
    std::cout<<"[INFO] Native normal gradient fixture="<<fixture<<" defaultNegativeNineExact="<<gradientNegativeExact
        <<" fineMeasured="<<gradientNegativeExact<<" fineChangedRGBChannels="<<fineRGBChanges
        <<" originalRestoreNineExact=1 failedNegativeIsNotAgreement=1 productionAccepted=0\n";
    if(fixture==8) require(gradientNegativeExact && fineRGBChanges>0,
        "perspective seven-mip odd-lane fine gradient reaches actual RGB");
    control.policy=WaterNormalSamplePolicy::QuadGradient;
    control.quadNativeFine=true; control.active=false;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"quad inactive all-nine original exact");
    control.active=true;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
        "quad matched graph without transport record");
    const auto quadNegative=read();
    const bool quadNegativeExact=gradientNegativeExact && waterNormalLiteralPointExact(finePoint,quadNegative);
    control.quadNativeFine=false; control.primitive=1;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
        "quad wrong-owner negative record");
    const auto wrongQuad=read();
    const bool quadWrongOwnerExact=waterNormalLiteralPointExact(original,wrongQuad);
    if(!quadWrongOwnerExact)for(unsigned plane=0;plane<9;++plane) {
        unsigned changed=0; float delta=0;
        for(unsigned c=0;c<4;++c) { changed+=original[plane][c]!=wrongQuad[plane][c];
            delta=std::max(delta,std::abs(original[plane][c]-wrongQuad[plane][c])); }
        if(changed)std::cout<<"[INFO] Native normal quad negative fixture="<<fixture<<" plane="<<plane
            <<" changedComponents="<<changed<<" maxDelta="<<delta<<" rejected=1\n";
    }
    control.primitive=0;
    unsigned quadRGBChanges=0; bool quadValid=false;
    if(quadNegativeExact && quadWrongOwnerExact) {
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "quad candidate original optics record");
        const auto quad=read(); quadValid=quad[8][3]==1.f;
        require(waterNormalLiteralIndependentExact(original,quad),"quad candidate alpha/fade/D32 exact");
        for(unsigned c=0;c<3;++c)quadRGBChanges+=quad[0][c]!=original[0][c];
    }
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"quad original restore all-nine exact");
    std::cout<<"[INFO] Native normal quad fixture="<<fixture<<" matchedGraphFineNineExact="<<quadNegativeExact
        <<" wrongOwnerNineExact="<<quadWrongOwnerExact
        <<" candidateMeasured="<<(quadNegativeExact && quadWrongOwnerExact)<<" gradientValid="<<quadValid
        <<" changedRGBChannels="<<quadRGBChanges
        <<" inactiveRestoreNineExact=1 failedNegativeIsNotAgreement=1 productionAccepted=0\n";
    if(fixture==9)require(quadNegativeExact && quadWrongOwnerExact && quadValid && quadRGBChanges>0,
        "odd-height full-optics control has exact negatives and a nonvacuous actual RGB effect");
#ifdef FIREDODO_WATER_QUAD_WITNESS_ISOLATION_TEST
    // Remove only the term validity witness for a WRONG-OWNER negative.
    // Never measure/accept a candidate lacking its required validity witness.
    control.quadOmitValidityWitness=true; control.active=true; control.primitive=1;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
        "offline witness-omission wrong-owner isolation record");
    const auto isolatedWrongOwner=read();
    const unsigned isolatedMask=waterNormalLiteralExactPlaneMask(original,isolatedWrongOwner);
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"witness isolation restores all-nine cached original");
    std::cout<<"[INFO] Quad witness isolation fixture="<<fixture
        <<" withWitnessExactMask="<<waterNormalLiteralExactPlaneMask(original,wrongQuad)
        <<" withoutWitnessExactMask="<<isolatedMask
        <<" witnessOnlySourceOmission=1 wrongOwnerOnly=1 candidateMeasured=0"
        <<" originalRestoreNineExact=1 diagnosticOnly=1 productionAccepted=0\n";
    control.quadOmitValidityWitness=false; control.primitive=0;
#endif
    control.policy=WaterNormalSamplePolicy::Literal;
#ifdef FIREDODO_WATER_QUAD_SAMPLE_EXPORT_TEST
    // A distinct two-pass counterfactual, not a waiver of the failed combined
    // QuadGradient color PS. First measure native-only samples in a private PS;
    // then deliver immutable samples through the already gated literal color PS.
    control.policy=WaterNormalSamplePolicy::QuadGradient; control.quadSamplesOnly=true;
    control.active=true;
    WaterExplicitSamples transported{}; unsigned sampleChanges=0,transportChanges=0;
    for(unsigned wave=0;wave<3;++wave) {
        control.quadSampleExportWave=wave; control.quadNativeFine=true;
        const unsigned uvPlane=wave==2?5:4,uvOffset=wave==1?2:0;
        const std::array<float,2> nativeUV{{waves[uvPlane][uvOffset],waves[uvPlane][uvOffset+1]}};
        const auto sampleAnchors=[&](const WaterNormalLiteralPoint& value) {
            return waterNormalPairedSampleAnchorsExact(original,value,nativeSamples[wave],nativeUV);
        };
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "sampling-only matched native fine PS retains VS/root/raster");
        const auto exportedFine=read();
        require(sampleAnchors(exportedFine) && waterNormalPairedFineExact(exportedFine),
            "R32F implicit anchors/D32 exact and transported fine equals independent fine sampler");
        // Fine and implicit can differ on odd-X lanes. Never assume equality.
        control.quadNativeFine=false; control.quadWrongReciprocalW=true;
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "sampling-only wrong-W invalid-gradient control");
        const auto invalidSamples=read();
        require(sampleAnchors(invalidSamples) && waterNormalPairedInvalidExact(exportedFine,invalidSamples),
            "invalid transport unavailable; original implicit and fine fallback exact");
        control.quadWrongReciprocalW=false;
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "native-only transported sample measurement");
        const auto exportedQuad=read();
        require(sampleAnchors(exportedQuad) && exportedQuad[7][2]==1 && exportedQuad[6][3]==1,
            "transported sample validity, original implicit anchors and D32 exact");
        transported[wave]=exportedQuad[6];
        for(unsigned c=0;c<3;++c) {
            sampleChanges+=transported[wave][c]!=nativeSamples[wave][c];
            transportChanges+=transported[wave][c]!=exportedFine[5][c];
        }
    }
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"sampling-only experiment restores original full color/terms/D32");
    control.quadSamplesOnly=false; control.policy=WaterNormalSamplePolicy::Literal;
    control.samples=nativeSamples; control.active=true;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"paired-pass native sample negative all-nine exact");
    control.samples=transported; control.primitive=1;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"paired-pass transported samples wrong-owner all-nine exact");
    control.primitive=0;
    require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
        "paired-pass transported immutable sample full-color counterfactual");
    const auto pairedColor=read();
    require(waterNormalLiteralIndependentExact(original,pairedColor),"paired-pass candidate alpha/fade/D32 exact");
    unsigned pairedRgbChanges=0;
    for(unsigned c=0;c<3;++c)pairedRgbChanges+=original[0][c]!=pairedColor[0][c];
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        waterNormalLiteralPointExact(original,read()),"paired-pass full original nine-plane restoration exact");
    if(fixture==9)require(transportChanges>0 && pairedRgbChanges>0,"odd-height paired-pass real sample and RGB effects");
    if(fixture==4 || fixture==8)require(!transportChanges &&
        std::memcmp(pairedColor[0].data(),finePoint[0].data(),sizeof(pairedColor[0]))==0,
        "even-height paired-pass agrees with native fine full color, not assumed implicit");
    std::cout<<"[INFO] Quad paired sample/color fixture="<<fixture<<" width="<<view.width<<" height="<<view.height
        <<" nativeImplicitAnchorsExact=1 implicitFineEqualityNotAssumed=1 wrongWUnavailable=1 invalidFineFallbackExact=1"
        <<" nativeLiteralNineExact=1 wrongOwnerNineExact=1 alphaFadeD32Exact=1 originalRestoreNineExact=1"
        <<" sampleChangedComponents="<<sampleChanges<<" transportChangedFromFine="<<transportChanges<<" changedRGBChannels="<<pairedRgbChanges
        <<" nativeUVGradientOnly=1 literalGLNormalUsed=0 combinedQuadRejectionNotWaived=1"
        <<" syntheticFixtureOnly=1 liveColorReplayed=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0\n";
    control.samples=nativeSamples;
#endif
#ifdef FIREDODO_WATER_NORMAL_QUAD_SMOKE_TEST
#ifdef FIREDODO_WATER_NORMAL_FRAME_TEST
    runNormalFrame(device,renderer,source,view,fixture);
    if(fixture==9) {
        // Same scene/time, a partially overlapping second indexed draw. Both
        // draw identities must occur; ownership is not just a constant zero.
        std::array<WaterDrawSource,2> draws={{draw,draw}}; ++draws[1].resource;
        WaterSnapshot two;
        require(two.capture(source.identity(),draws.data(),draws.size(),source.normalTextures().data(),
            source.normalTextures().size(),parameters)==WaterCheck::Ready,"full-frame multi-draw snapshot");
        auto twoView=view; twoView.matrices.push_back(view.matrices[0]);
        twoView.matrices[1].modelViewProjection[3]+=.4f;
        WaterRenderer twoRenderer;
        require(SUCCEEDED(twoRenderer.create(device,queue,config,two,nullptr,&scene,true,&lighting,&probe,
            &local,&volume,true,&irradiance,&shadow,false,true)),"full-frame multi-draw renderer");
        runNormalFrame(device,twoRenderer,two,twoView,10);
    }
#endif
    return;
#endif
    require(SUCCEEDED(renderer.record(source,view,false,true)),"original derivative/query sampling reference");
    const auto samplingPoint=read();
    WaterWavePacket waveReference{}; WaterSamplingPacket samplingReference{};
    for(unsigned plane=0;plane<5;++plane) { waveReference[plane]=waves[plane+4]; samplingReference[plane]=samplingPoint[plane+4]; }
    unsigned observationDerivativeChanges=0,observationSampleChanges=0;
    for(unsigned wave=0;wave<3;++wave) {
        control.observationWave=wave; control.active=false;
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained &&
            waterNormalLiteralPointExact(original,read()),"observation inactive all-nine original exact");
        control.active=true;
        require(SUCCEEDED(renderer.recordNormalLiteralControl(source,view,control,retained)) && retained,
            "observation actual cached VS/root/raster/targets");
        const auto observed=read();
        require(validWaterNormalLiteralPoint(observed) && observed[8][3]==1,"one-wave actual finite marked observation");
        const bool colorExact=waterNormalObservationIndependentExact(original,observed);
        const bool sampleExact=waterNormalObservationDefaultExact(observed,nativeSamples[wave]);
        const bool referenceExact=waterNormalObservationReferenceExact(observed,waveReference,samplingReference,wave);
        unsigned derivatives=0,samples=0;
        for(unsigned c=0;c<4;++c) derivatives+=observed[4][c]!=observed[5][c];
        for(unsigned c=0;c<3;++c) samples+=observed[7][c]!=observed[8][c];
        observationDerivativeChanges+=derivatives; observationSampleChanges+=samples;
        require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
            waterNormalLiteralPointExact(original,read()),"observation restores cached original all-nine after each wave");
        std::cout<<"[INFO] Native normal observation fixture="<<fixture<<" wave="<<wave
            <<" originalColorSpecNormalD32FadeExact="<<colorExact<<" defaultSampleExact="<<sampleExact
            <<" originalUVGradientQueryLODExact="<<referenceExact
            <<" derivativesChanged="<<derivatives<<" samplesChanged="<<samples
            <<" nativeImplicitQueryLOD="<<observed[6][2]<<" fineCalculatedLOD="<<observed[6][3]
            <<" calculatedNotHardwareOracle=1 inactiveRestoreNineExact=1 unavailableIsNotAgreement=1 productionAccepted=0\n";
    }
    if(fixture==8) require(observationDerivativeChanges>0 && observationSampleChanges>0,
        "perspective odd-lane observation nonvacuous derivatives AND normal samples");
    control.observationWave=3;
    auto bad=control; bad.draw=1;
    require(FAILED(renderer.recordNormalLiteralControl(source,view,bad,retained)) && !retained,"out-of-range draw rejected");
    bad=control; bad.primitive=2;
    require(FAILED(renderer.recordNormalLiteralControl(source,view,bad,retained)),"primitive outside selected draw rejected");
    bad=control; ++bad.width;
    require(FAILED(renderer.recordNormalLiteralControl(source,view,bad,retained)),"stale extent rejected");
    std::cout<<"[PASS] Normal literal raster fixture="<<fixture<<" primitive="<<control.primitive
        <<" inactive/native-literal/wrong-owner/restoredNineExact=1 alphaFadeD32Exact=1 changedRGBChannels="<<rgbChanges
        <<" cachedVSRoot=1 onePixelScissor=1 diagnosticOnly=1 parityCertified=0\n";
    // Fully excluded fixture can correctly show no color effect.
    if(fixture==1) require(rgbChanges>0,"active literal reaches actual RGB, not unused sample output");
    if(fixture==1) {
        std::array<WaterDrawSource,2> draws={draw,draw}; ++draws[1].resource;
        WaterSnapshot twoSource;
        require(twoSource.capture(source.identity(),draws.data(),draws.size(),source.normalTextures().data(),
            source.normalTextures().size(),parameters)==WaterCheck::Ready,"overlapping two-draw owner fixture");
        auto twoView=view; twoView.matrices.push_back(view.matrices[0]);
        WaterRenderer twoRenderer; current=&twoRenderer;
        require(SUCCEEDED(twoRenderer.create(device,queue,config,twoSource,nullptr,&scene,true,&lighting,&probe,
            &local,&volume,true,&irradiance,&shadow,false,true)) && SUCCEEDED(twoRenderer.record(twoSource,twoView)),
            "two-draw original creation");
        const auto twoOriginal=read();
        control.active=true; control.draw=0; control.primitive=0;
        for(auto& sample:control.samples) sample={.75f,-.5f,1.f,1.f};
        require(SUCCEEDED(twoRenderer.recordNormalLiteralControl(twoSource,twoView,control,retained)) && retained,
            "first draw-only counterfactual");
        require(waterNormalLiteralPointExact(twoOriginal,read()),"later untouched draw overwrites first-draw-only change");
        control.draw=1; control.primitive=2;
        require(SUCCEEDED(twoRenderer.recordNormalLiteralControl(twoSource,twoView,control,retained)) && retained,
            "second draw/global primitive counterfactual");
        const auto twoChanged=read();
        require(twoOriginal[0]!=twoChanged[0] && waterNormalLiteralIndependentExact(twoOriginal,twoChanged),
            "only actual last-owner draw reaches RGB; global-to-local primitive conversion");
        std::cout<<"[PASS] Normal literal two overlapping draws: same local primitive IDs, first-only exact final pixel, second owner active, global primitive offset retained\n";
    }
}
}
