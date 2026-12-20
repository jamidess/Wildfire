// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "../firedodo_water_normal_frame_control.h"

#include "../firedodo_water_normal_frame_diagnostic.h"
#include "../firedodo_water_normal_frame_measure.h"
#include "../firedodo_water_observer_value_mask_log.h"
#ifdef FIREDODO_WATER_BACKGROUND_TEST
#include "../firedodo_background_diagnostic.h"
#endif

namespace firedodo_native_test {
struct WaterNormalFrameReadback {
    std::array<firedodo_native::CloudReadback,9> copies;
    std::array<std::vector<float>,9> values;
    bool exact(const WaterNormalFrameReadback& other) const {
        for(unsigned p=0;p<9;++p) {
            bool same=false;
            require(SUCCEEDED(copies[p].comparePixelBits(other.copies[p],true,same)),"whole-image byte oracle");
            if(!same)return false;
        }
        return true;
    }
};
inline WaterNormalFrameReadback readNormalFrame(ID3D12Device* device,firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterFrameView& view) {
    WaterNormalFrameReadback result;
    for(unsigned p=0;p<9;++p) {
        auto* resource=p<3?renderer.output(p):p==3?renderer.depthOutput():renderer.termOutput(p-4);
        require(SUCCEEDED(result.copies[p].create(device,resource,view.width,view.height)) &&
            SUCCEEDED(result.copies[p].record(renderer.readbackCommands(),resource)),"nine full-image copies");
    }
    require(SUCCEEDED(renderer.submit()) && SUCCEEDED(renderer.wait(30000)),"full-frame diagnostic fence retired");
    for(unsigned p=0;p<9;++p) {
        std::uint64_t pixels=99;bool finite=true;firedodo_native::CloudReadbackStats stats;
        require(FAILED(result.copies[p].inspectFinitePixels(false,pixels,finite)) && !pixels && !finite,
            "finite-only read denies unretired caller and clears outputs");
        require(SUCCEEDED(result.copies[p].inspect(stats)) && stats.finite &&
            SUCCEEDED(result.copies[p].inspectFinitePixels(true,pixels,finite)) && finite && pixels==stats.pixels,
            "finite-only predicate matches full inspect after retirement");
    }
    for(unsigned p=0;p<9;++p)require(SUCCEEDED(p==3?result.copies[p].copyR32f(result.values[p],true):
        result.copies[p].copyRgba32f(result.values[p],true)),"full-image typed values after retirement");
    for(const auto& plane:result.values)for(float value:plane)require(std::isfinite(value),"every full-image value finite");
    return result;
}
inline void runNormalFrame(ID3D12Device* device,firedodo_native::WaterRenderer& renderer,
    const firedodo_native::WaterSnapshot& source,const firedodo_native::WaterFrameView& view,unsigned fixture) {
    using namespace firedodo_native;
    WaterNormalFrame native; native.identity=source.identity(); native.width=view.width; native.height=view.height;
    for(const auto& draw:source.draws())native.drawPrimitives.push_back({{draw.firstIndex/3,draw.indexCount/3}});
    native.pixels.resize(std::size_t(view.width)*view.height);
    for(auto& pixel:native.pixels)for(auto& wave:pixel.samples)wave[3]=1;
    auto candidate=native,finePacket=native,rowPacket=native;
    require(native.valid(),"empty frame packet finite explicit unavailable");
    require(SUCCEEDED(renderer.record(source,view)),"full baseline original"); const auto original=readNormalFrame(device,renderer,view);
    require(SUCCEEDED(renderer.record(source,view,true)),"full original wave anchor"); const auto waves=readNormalFrame(device,renderer,view);
    unsigned covered=0,changes=0,unavailable=0,fineChanges=0,rowChanges=0;
    for(unsigned wave=0;wave<3;++wave) {
        std::array<WaterNormalFrameReadback,3> observations;
        for(unsigned phase=0;phase<3;++phase) {
            WaterNormalFrameDiagnostic pass; bool retained=false;
            require(SUCCEEDED(pass.record(renderer,source,view,native,int(wave),phase==0,phase==1,true,false,retained)) && retained,
                "shared live/offline full-frame sampler record");
            observations[phase]=readNormalFrame(device,renderer,view);
            bool depthExact=false;
            require(SUCCEEDED(original.copies[3].comparePixelBits(observations[phase].copies[3],true,depthExact)) && depthExact,
                "sampling-only full-image D32 exact to original");
        }
        for(std::size_t p=0;p<native.pixels.size();++p) {
            const auto at=p*4;
            const bool occupied=observations[0].values[8][at+2]==1;
            if(!occupied) {
                require(original.values[3][p]==1,"sampling absence agrees with original uncovered depth");
                continue;
            }
            if(wave==0)++covered;
            for(unsigned phase=0;phase<3;++phase) {
                const auto& value=observations[phase].values;
                require(std::memcmp(&value[4][at],&waves.values[wave+6][at],3*sizeof(float))==0,
                    "all covered native implicit samples exact to unchanged original wave PS");
                const unsigned uvPlane=wave==2?5:4,uvOffset=wave==1?2:0;
                require(std::memcmp(&value[7][at],&waves.values[uvPlane][at+uvOffset],2*sizeof(float))==0,
                    "all covered native UV anchors exact");
                require(std::memcmp(&value[8][at],&observations[0].values[8][at],4*sizeof(float))==0 &&
                    value[4][at+3]==1 && value[5][at+3]==1 && value[6][at+3]==1 && value[7][at+3]==1,
                    "all sampler phases same owner/coverage and float32 sample witnesses");
            }
            const auto& fine=observations[0].values; const auto& invalid=observations[1].values;
            const auto& corrected=observations[2].values;
            require(fine[7][at+2]==1 && invalid[7][at+2]==0 &&
                std::memcmp(&fine[5][at],&fine[6][at],4*sizeof(float))==0 &&
                std::memcmp(&fine[5][at],&invalid[5][at],4*sizeof(float))==0 &&
                std::memcmp(&fine[5][at],&invalid[6][at],4*sizeof(float))==0,
                "full fine and invalid-W controls exact; unavailable not agreement");
            if(!(view.height&1))require(std::memcmp(&fine[5][at],&corrected[6][at],4*sizeof(float))==0,
                "every even-height transported sample exactly equals fine (not implicit)");
            auto& a=native.pixels[p]; auto& b=candidate.pixels[p];
            const auto primitive=corrected[8][at],draw=corrected[8][at+1];
            require(primitive>=1 && primitive==std::floor(primitive) && draw>=1 && draw==std::floor(draw) &&
                primitive<=float(source.indices().size()/3) && draw<=float(source.draws().size()),"bounded global primitive/draw identity");
            if(wave==0) { a.owner={{unsigned(primitive)-1,unsigned(draw)-1,1,0}}; b.owner=a.owner;
                finePacket.pixels[p].owner=rowPacket.pixels[p].owner=a.owner; }
            else require(a.owner[0]==unsigned(primitive)-1 && a.owner[1]==unsigned(draw)-1,"all waves same raster owner");
            if(corrected[7][at+2]!=1) { if(b.owner[2])++unavailable; b.owner[2]=0;b.owner[0]=b.owner[1]=0; }
            std::copy_n(&fine[4][at],4,a.samples[wave].begin());
            std::copy_n(&corrected[6][at],4,b.samples[wave].begin());
            std::copy_n(&fine[5][at],4,finePacket.pixels[p].samples[wave].begin());
            rowPacket.pixels[p].samples[wave]=a.samples[wave];
            for(unsigned c=0;c<3;++c) {
                changes+=fine[5][at+c]!=corrected[6][at+c];
                fineChanges+=fine[5][at+c]!=fine[4][at+c];
                // Independent scalar oracle, not the shared packet helper.
                if(std::memcmp(&fine[5][at+c],&corrected[6][at+c],sizeof(float))!=0) {
                    const float delta=corrected[6][at+c]-fine[5][at+c];
                    rowPacket.pixels[p].samples[wave][c]=fine[4][at+c]+delta;
                }
                rowChanges+=std::memcmp(&rowPacket.pixels[p].samples[wave][c],&a.samples[wave][c],sizeof(float))!=0;
            }
        }
    }
    require(covered>1 && native.valid() && candidate.valid(),"nonvacuous full-frame native packets");
    if(fixture==10) {
        unsigned first=0,second=0;
        for(const auto& p:native.pixels)if(p.owner[2]) { first+=p.owner[1]==0;second+=p.owner[1]==1; }
        require(first && second,"both original draw owners exercised on full image");
        std::cout<<"[INFO] Native normal frame owners fixture=10 first="<<first<<" second="<<second<<'\n';
    }
    auto replay=[&](const WaterNormalFrame& packet,bool active,bool wrong) {
        WaterNormalFrameDiagnostic pass; bool retained=false;
        require(SUCCEEDED(pass.record(renderer,source,view,packet,-1,false,false,active,wrong,retained)) && retained,
            "shared live/offline full-frame color record");
        return readNormalFrame(device,renderer,view);
    };
    const auto inactive=replay(native,false,false),nativeLiteral=replay(native,true,false),wrong=replay(candidate,true,true);
    const bool inactiveExact=original.exact(inactive),nativeExact=original.exact(nativeLiteral),wrongExact=original.exact(wrong);
    const bool admitted=inactiveExact && nativeExact && wrongExact && !unavailable;
    unsigned rgbChanges=0;
    if(admitted) {
        const auto color=replay(candidate,true,false);
        bool exact=false;
        require(SUCCEEDED(original.copies[3].comparePixelBits(color.copies[3],true,exact)) && exact,"candidate full D32 exact");
        for(std::size_t p=0;p<native.pixels.size();++p) {
            const auto at=p*4;
            require(std::memcmp(&original.values[0][at+3],&color.values[0][at+3],sizeof(float))==0 &&
                std::memcmp(&original.values[4][at+3],&color.values[4][at+3],sizeof(float))==0,
                "candidate every alpha/shoreline fade invariant exact");
            if(!candidate.pixels[p].owner[2]) for(unsigned plane=0;plane<9;++plane)
                require(plane==3 || std::memcmp(&original.values[plane][at],&color.values[plane][at],4*sizeof(float))==0,
                    "unavailable/uncovered cannot alter any original plane");
            for(unsigned c=0;c<3;++c)rgbChanges+=original.values[0][at+c]!=color.values[0][at+c];
        }
    }
    bool retained=false;
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"whole original nine-plane restoration, original PSO/root retained");
    std::cout<<"[INFO] Native normal frame fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" covered="<<covered<<" nativeImplicitUVAnchorsExact=1 fullD32Exact=1"
        <<" inactiveNineExact="<<inactiveExact<<" nativeLiteralNineExact="<<nativeExact<<" wrongOwnerNineExact="<<wrongExact
        <<" unavailable="<<unavailable<<" transportChanges="<<changes<<" candidateMeasured="<<admitted
        <<" changedRGBChannels="<<rgbChanges<<" originalRestoreNineExact=1 privateExtendedRoot=1 retainedVS=1"
        <<" failedNegativeIsNotAgreement=1 syntheticFixtureOnly=1 productionAccepted=0 parityCertified=0\n";
    require(admitted,"whole-image inactive/native-literal/wrong-owner controls required; no waiver");
    if(admitted && fixture==9)require(changes && rgbChanges,"odd full-image real transport and RGB effects");
    std::array<const CloudReadback*,9> baseline{};
    for(unsigned p=0;p<9;++p)baseline[p]=&original.copies[p];
    std::array<CloudReadback,9> copies;
    std::unique_ptr<WaterNormalFrameDiagnostic> livePass;
    bool submitted=false,uncertain=false;
    WaterNormalFrameResult measured;
    const std::vector<float> before(std::size_t(view.width)*view.height*4,0);
    const auto hr=measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,measured);
    require(SUCCEEDED(hr) && measured.invariantsAccepted() && !submitted && !uncertain && !livePass,
        "shared live measurement: whole-image negatives, anchors, alpha/fade/D32/outside coverage and final restore");
    require(measured.covered==covered && measured.transportChanges==changes,
        "independent offline harness and live measurement agree on every sampler effect");
    for(unsigned phase=0;phase<17;++phase) {
        auto rejected=measured;rejected.phases[phase].retired=false;
        require(!rejected.invariantsAccepted(),"every original/sampler/literal/candidate/restore retirement required");
        rejected=measured;rejected.phases[phase].readable=false;
        require(!rejected.invariantsAccepted(),"every original/sampler/literal/candidate/restore readback required");
    }
    for(unsigned mutation=0;mutation<9;++mutation) {
        auto rejected=measured;
        if(mutation==0)rejected.anchorsExact=false;
        if(mutation==1)rejected.unavailable=1;
        if(mutation==2)rejected.covered=0;
        if(mutation==3)rejected.alphaChanges=1;
        if(mutation==4)rejected.fadeChanges=1;
        if(mutation==5)rejected.outsidePacketChanges=1;
        if(mutation==6)rejected.trace.exactDepth=false;
        if(mutation==7)rejected.trace.coverageAdded=1;
        if(mutation==8)rejected.trace.coverageLost=1;
        require(!rejected.invariantsAccepted(),"unavailable/nonfinite/independent invariants cannot be waived");
    }
    std::cout<<"[INFO] Native normal frame shared fixture="<<fixture<<" phases=17 controlsExact=1 anchorsExact=1"
        <<" restoreExact=1 invariantsExact=1 submitted=0 uncertain=0 productionAccepted=0\n";
    require(finePacket.valid() && rowPacket.valid(),"independent fine/anchored-row packets finite and owned");
    const auto fineColor=replay(finePacket,true,false),rowColor=replay(rowPacket,true,false);
    require(original.exact(replay(rowPacket,false,false)) && original.exact(replay(rowPacket,true,true)),
        "split row inactive/wrong-owner nine-plane negatives exact");
    const bool even=!(view.height&1),evenExact=original.exact(rowColor);
    require(!even || (evenExact && rowChanges==0),"every even-height anchored-row plane exact to original, no fine substitution");
    unsigned rowRgb=0,rowPixels=0,finePixels=0;
    for(std::size_t p=0;p<native.pixels.size();++p) {
        bool rowChanged=false,fineChanged=false;
        for(unsigned c=0;c<3;++c) {
            const bool changed=rowColor.values[0][p*4+c]!=original.values[0][p*4+c];
            rowRgb+=changed;rowChanged=rowChanged || changed;
            fineChanged=fineChanged || fineColor.values[0][p*4+c]!=original.values[0][p*4+c];
        }
        rowPixels+=rowChanged;finePixels+=fineChanged;
    }
    require(fixture!=9 || (rowChanges && rowRgb),"odd anchored row correction is nonvacuous");
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"independent split original restore");
    require(SUCCEEDED(renderer.record(source,view,false,false,true)),"independent original refraction: cached root, no injected frame");
    const auto originalRefraction=readNormalFrame(device,renderer,view);
    WaterNormalFrameDiagnostic refractionPass;
    require(SUCCEEDED(refractionPass.record(renderer,source,view,rowPacket,-1,false,false,true,false,retained,true)) && retained,
        "independently assembled ROW packet refraction observation");
    const auto rowRefraction=readNormalFrame(device,renderer,view);
    for(unsigned p=0;p<4;++p) {
        bool exact=false;
        require(SUCCEEDED(original.copies[p].comparePixelBits(originalRefraction.copies[p],true,exact)) && exact,
            "original refraction observation preserves every main RT and D32 bit");
        require(SUCCEEDED(rowColor.copies[p].comparePixelBits(rowRefraction.copies[p],true,exact)) && exact,
            "ROW refraction observation preserves every retired color19 main RT and D32 bit");
    }
#ifdef FIREDODO_WATER_BUFFERED_REFRACTION_TEST
    WaterRefractionStageRequests stageRequests;
    std::vector<std::size_t> occupied;
    for(std::size_t p=0;p<native.pixels.size();++p)if(native.pixels[p].owner[2])occupied.push_back(p);
    require(occupied.size()>7,"nonvacuous bounded observer points");
    for(unsigned n=0;n<7;++n) {
        // Include first/last, interior and duplicate physical-pixel roles.
        const auto pixel=occupied[n==6?0:std::size_t(n)*(occupied.size()-1)/5];
        const auto& owner=native.pixels[pixel].owner;
        stageRequests.push_back({{{static_cast<unsigned>(pixel%view.width),static_cast<unsigned>(pixel/view.width),owner[0],owner[1]}}});
    }
#ifdef FIREDODO_WATER_OBSERVER_LIVE_VALUE_TEST
    const std::array<const CloudReadback*,9> valueOriginal{{&original.copies[0],&original.copies[1],&original.copies[2],
        &original.copies[3],&original.copies[4],&original.copies[5],&original.copies[6],&original.copies[7],&original.copies[8]}};
    const std::array<const CloudReadback*,4> valueRow{{&rowColor.copies[0],&rowColor.copies[1],&rowColor.copies[2],&rowColor.copies[3]}};
    WaterObserverValuePrerequisites valuePrerequisites{true,true,true,true,true,true,true,false,false};
    WaterObserverValueResult valueResult;
    std::array<CloudReadback,9> valueCopies;std::unique_ptr<WaterNormalFrameDiagnostic> valuePass;
    bool valueSubmitted=false,valueUncertain=false;
    HRESULT valueHr=E_UNEXPECTED;
    auto measureValues=[&](const std::atomic_bool* cancel) {
        valueHr=measureWaterObserverValueMasks(renderer,device,source,view,native,rowPacket,stageRequests,
            valueOriginal,valueRow,before,original.values[0],valuePrerequisites,valueCopies,valuePass,valueSubmitted,valueUncertain,valueResult,cancel);
    };
#ifdef FIREDODO_WATER_BACKGROUND_TEST
    BackgroundDiagnostic worker;
    const DWORD viewerThread=GetCurrentThreadId();DWORD measurementThread=viewerThread;
    require(worker.start([&](const std::atomic_bool& cancel) {
        measurementThread=GetCurrentThreadId();measureValues(&cancel);
    }),"GPU measurement worker starts");
    unsigned heartbeats=0;
    while(!worker.retire()) {++heartbeats;Sleep(1);}
    require(!worker.failed() && measurementThread!=viewerThread && heartbeats>10,
        "viewer heartbeat continues while the complete GPU value-mask measurement runs elsewhere");
    std::cout<<"[INFO] Background GPU value fixture="<<fixture<<" heartbeats="<<heartbeats
        <<" separateThread=1 zeroWaitPoll=1 workerStackMiB=8\n";
#else
    measureValues(nullptr);
#endif
    require(SUCCEEDED(valueHr) &&
        valueResult.restoresExact() && !valueSubmitted && !valueUncertain && !valuePass,
        "shared live value observer executes fixed sequence and safely restores original after every mask");
    for(unsigned index=0;index<valueResult.observations.size();++index) {
        const auto& o=valueResult.observations[index];
        require(o.mainReadBits==15 && o.mainExactBits==15 && o.drift.complete && !o.drift.rgbaBitChanged &&
            o.publicationDeniedBefore && o.publicationDeniedAfter && o.restore.exactOriginal(),
            "shared live value helper exact synthetic main anchors and nonpublication before/after retirement");
        if(index%8==7)require(o.repeatNineBits==511,"shared live full repeat all nine bit exact");
    }
    emitWaterObserverValueMasks(valueResult,fixture,view.width,view.height,valueSubmitted,valueUncertain,
        [](const std::string& line){std::cout<<line<<'\n';});
#ifdef FIREDODO_WATER_BACKGROUND_TEST
    std::atomic_bool cancelled{true};WaterObserverValueResult cancelledValues;
    require(FAILED(measureWaterObserverValueMasks(renderer,device,source,view,native,rowPacket,stageRequests,
        valueOriginal,valueRow,before,original.values[0],valuePrerequisites,valueCopies,valuePass,valueSubmitted,valueUncertain,
        cancelledValues,&cancelled)) && !cancelledValues.complete && cancelledValues.completed==0 &&
        !cancelledValues.observations[0].phase.attempted && cancelledValues.observations[0].restore.exactOriginal() &&
        !valueSubmitted && !valueUncertain && !valuePass,"cancelled GPU observation still restores all ORIGINAL planes");
    WaterNormalFrameResult cancelledFrame;
    require(FAILED(measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,cancelledFrame,true,true,true,true,true,true,true,true,&cancelled)) &&
        !cancelledFrame.complete && !cancelledFrame.invariantsAccepted() && !cancelledFrame.phases[1].attempted &&
        cancelledFrame.phases[0].exact() && cancelledFrame.phases[20].exact() &&
        cancelledFrame.witnessPhases[4].exact() && cancelledFrame.refractionPhases[2].exact() &&
        !submitted && !uncertain && !livePass,"cancelled normal-frame worker retains mandatory original restores and cannot approve partial results");
    std::cout<<"[PASS] Background GPU cancellation fixture="<<fixture<<" originalsRestored=1 accepted=0\n";
#endif
#endif
#ifdef FIREDODO_WATER_OBSERVER_VALUE_MASK_GPU_TEST
    unsigned maskObservations=0;
    for(bool row:{false,true}) {
        const auto& colorAnchor=row?rowColor:original;
        WaterNormalFrameReadback fullExport;
        const unsigned masks[]={0u,1u,2u,4u,8u,16u,31u,31u};
        for(unsigned ordinal=0;ordinal<8;++ordinal) {
            observerValueMaskGpu=masks[ordinal];observerValueMaskGpuEnabled=true;
            WaterNormalFrameDiagnostic control;bool sameRoot=false;
            WaterRefractionStageRecords stages{},emptyStages{};
            require(SUCCEEDED(control.record(renderer,source,view,row?rowPacket:native,-1,false,false,row,false,
                sameRoot,true,&stageRequests,WaterObserverCompileControl::ZeroExportEarly,row)) && sameRoot,
                "test-only mask uses nonpublishing mode and retained original VS/root/targets");
            observerValueMaskGpuEnabled=false;
            stages[0].metadata[0]=UINT_MAX;
            require(control.copyRefractionStages(stages)==E_INVALIDARG && !std::memcmp(&stages,&emptyStages,sizeof(stages)),
                "every partial/full test mask denied stage publication before retirement");
            auto observation=readNormalFrame(device,renderer,view);
            stages[0].metadata[0]=UINT_MAX;
            require(control.copyRefractionStages(stages)==E_INVALIDARG && !std::memcmp(&stages,&emptyStages,sizeof(stages)),
                "every partial/full test mask denied stage publication after retirement");
            unsigned exactBits=0;
            for(unsigned plane=0;plane<9;++plane) {
                bool exact=false;
                require(SUCCEEDED(colorAnchor.copies[plane].comparePixelBits(observation.copies[plane],true,exact)),
                    "all nine mask observation planes compared to independent immutable color anchor");
                if(exact)exactBits|=1u<<plane;
            }
            WaterObserverDrift drift;
            require(measureWaterObserverDrift(colorAnchor.values[0],observation.values[0],before,original.values[0],
                view.width,view.height,.002,drift) && drift.complete,"whole RT0 mask drift observation complete");
            if(!masks[ordinal])require(exactBits==511 && !drift.rgbaBitChanged,"zero-export nine planes remain exact");
            if(ordinal==7)require(fullExport.exact(observation),"full-value repeat exact all nine to its independent first observation");
            std::cout<<"[INFO] Native observer value mask fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
                <<" family="<<(row?"row":"original")<<" ordinal="<<ordinal<<" mask="<<masks[ordinal]
                <<" mainExactBits="<<(exactBits&15)<<" nineExactBits="<<exactBits<<" rgbaChanged="<<drift.rgbaBitChanged
                <<" rgbChanged="<<drift.rgbBitChanged<<" alphaChanged="<<drift.alphaBitChanged<<" maximumRGBDelta="<<drift.maximumRGB
                <<" maximumAlphaDelta="<<drift.maximumAlpha<<" pointCount="<<drift.count<<" pointBound=8"
                <<" retired=1 retainedResources=1 readable=1 source="<<(row?"retired-color19":"retired-original")
                <<" repeatExact="<<(ordinal==7)<<" publishDeniedBefore=1 publishDeniedAfter=1 stageBufferReads=0"
                <<" refractionAccepted=0 admissionTolerance=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0\n";
            for(unsigned point=0;point<drift.count;++point) {
                const auto& p=drift.largest[point];
                std::cout<<"[INFO] Native observer value mask point fixture="<<fixture<<" family="<<(row?"row":"original")
                    <<" ordinal="<<ordinal<<" mask="<<masks[ordinal]<<" point="<<point<<" pixel="<<p.x<<","<<p.y;
                for(unsigned version=0;version<2;++version) {
                    std::cout<<(version?" observerBits=":" anchorBits=");
                    for(unsigned c=0;c<4;++c) {
                        std::uint32_t bits=0;const auto value=version?p.observer[c]:p.original[c];std::memcpy(&bits,&value,4);
                        if(c)std::cout<<",";std::cout<<bits;
                    }
                }
                std::cout<<" stageBufferReads=0 productionAccepted=0\n";
            }
            if(ordinal==6)fullExport=std::move(observation);
            bool maskRestoreRetained=false;
            require(SUCCEEDED(renderer.recordOriginalReplay(source,view,maskRestoreRetained)) && maskRestoreRetained &&
                original.exact(readNormalFrame(device,renderer,view)),"every mask restores original nine planes exactly");
            std::cout<<"[INFO] Native observer value mask restore fixture="<<fixture<<" family="<<(row?"row":"original")
                <<" ordinal="<<ordinal<<" mask="<<masks[ordinal]<<" restoreNineExact=1 stageBufferReads=0 productionAccepted=0\n";
            ++maskObservations;
        }
    }
    require(!observerValueMaskGpuEnabled,"mask transform disabled after observations");
    std::cout<<"[INFO] Native observer value mask summary fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" observations="<<maskObservations<<" families=2 singletonFields=5 fullRepeatExact=1"
        <<" sourceAnchorsIndependent=1 restoreNineExact=1 stageBufferReads=0 refractionAccepted=0"
        <<" productionAccepted=0 parityCertified=0\n";
#endif
    for(unsigned phase=0;phase<4;++phase) {
        WaterNormalFrameDiagnostic buffered;WaterRefractionStageRecords stages{},emptyStages{};bool sameRoot=false;
        require(FAILED(buffered.copyRefractionStages(stages)) && !std::memcmp(&stages,&emptyStages,sizeof(stages)),"unrecorded buffer unpublished");
        auto badRequests=stageRequests;badRequests[0].pixelOwner[2]^=1u;
        require(FAILED(buffered.record(renderer,source,view,native,-1,false,false,true,false,sameRoot,true,&badRequests)) &&
            !renderer.readbackCommands(),"bad selected owner rejected before recording");
        require(FAILED(buffered.record(renderer,source,view,native,-1,false,false,true,false,sameRoot,false,&stageRequests)) &&
            !renderer.readbackCommands(),"buffer cannot be silently ignored outside refraction mode");
        const bool row=phase==1;
        require(SUCCEEDED(buffered.record(renderer,source,view,phase?rowPacket:native,-1,false,false,phase==1 || phase==2,phase==2,sameRoot,true,&stageRequests)) && sameRoot,
            "separate bounded observer retains original VS/root and optics MRTs");
        require(buffered.copyRefractionStages(stages)==E_PENDING && !std::memcmp(&stages,&emptyStages,sizeof(stages)),"recorded but unsubmitted fence cannot publish");
        const auto observation=readNormalFrame(device,renderer,view);
        const auto& colorAnchor=row?rowColor:original;
        unsigned observedExactBits=0;
        for(unsigned plane=0;plane<9;++plane) {
            bool exact=false;require(SUCCEEDED(colorAnchor.copies[plane].comparePixelBits(observation.copies[plane],true,exact)),"buffered whole-image comparison readable");
            if(exact)observedExactBits|=1u<<plane;
            std::uint64_t changed=0;float maximum=0;unsigned reported=0;
            for(std::size_t at=0;at<observation.values[plane].size();++at) {
                const float a=colorAnchor.values[plane][at],b=observation.values[plane][at];
                if(!std::memcmp(&a,&b,sizeof(float)))continue;
                ++changed;maximum=std::max(maximum,std::abs(b-a));
                if(reported++<3) {
                    std::uint32_t aBits=0,bBits=0;std::memcpy(&aBits,&a,4);std::memcpy(&bBits,&b,4);
                    const auto pixel=plane==3?at:at/4;
                    std::cout<<"[INFO] Buffered observer delta fixture="<<fixture<<" phase="<<phase<<" plane="<<plane
                        <<" pixel="<<pixel%view.width<<","<<pixel/view.width<<" channel="<<(plane==3?0:at%4)
                        <<" anchorBits="<<aBits<<" observerBits="<<bBits<<" admitted=0\n";
                }
            }
            std::cout<<"[INFO] Buffered observer plane fixture="<<fixture<<" phase="<<phase<<" plane="<<plane<<" exact="<<exact
                <<" changedComponents="<<changed<<" maximum="<<maximum<<" admitted=0\n";
        }
        std::cout<<"[INFO] Buffered observer gates fixture="<<fixture<<" phase="<<phase<<" mainExactBits="<<(observedExactBits&15)
            <<" ordinaryNineExactBits="<<observedExactBits<<" productionAccepted=0\n";
        // Existing observer contract: four whole-image main planes plus an
        // independent stage oracle and nine-plane ORIGINAL restoration. Extra
        // ordinary optics MRT drift is recorded above, NEVER used as a new
        // optics baseline or silently reported as nine-plane identity.
        if((observedExactBits&15)!=15) {
            bool restoreRetained=false;
            require(SUCCEEDED(renderer.recordOriginalReplay(source,view,restoreRetained)) && restoreRetained &&
                original.exact(readNormalFrame(device,renderer,view)),"failed buffered main gate still restores original nine planes");
        }
        require((observedExactBits&15)==15,"buffered observer exact every whole-image main RT0/1/2/D32 bit, no tolerance");
        require(SUCCEEDED(buffered.copyRefractionStages(stages)),"bounded stage read only after exact fence retirement and owner/count validation");
        const auto& oracle=row?rowRefraction:originalRefraction;
        for(unsigned n=0;n<stageRequests.size();++n) {
            const auto& point=stageRequests[n].pixelOwner;const auto pixel=std::size_t(point[1])*view.width+point[0];
            for(unsigned plane=0;plane<5;++plane)require(!std::memcmp(stages[n].stages[plane].data(),&oracle.values[plane+4][pixel*4],16),
                "bounded stages exact to independently cached original/ROW five-MRT oracle");
        }
        require(FAILED(buffered.record(renderer,source,view,native,-1,false,false,true,false,sameRoot,true,&stageRequests)),"one-use buffered pass cannot overwrite prior resources");
    }
    bool bufferRestoreRetained=false;
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,bufferRestoreRetained)) && bufferRestoreRetained &&
        original.exact(readNormalFrame(device,renderer,view)),"bounded observer original restoration exact on all nine planes");
    std::cout<<"[INFO] Native buffered refraction fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" capacity=7 stages=5 phases=4 duplicatePixelRoles=1 mainFourExact=1 ordinaryOpticsObservedOnly=1 independentStageOracleExact=1 wrongOwnerInactiveMainExact=1 invalidOwnerPreRecordRejected=1 pendingUnpublished=1 boundedWriteCountExact=1 restoreNineExact=1 productionAccepted=0\n";
#endif
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"independent refraction restore all nine planes");
    WaterNormalFrameResult split;
    require(SUCCEEDED(measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,split,true,true,true,true)) && split.invariantsAccepted() && split.fineInvariantsAccepted() &&
        split.phaseCount()==21 && !submitted && !uncertain && !livePass,"shared split21 controls and independent invariants");
    require(split.fineChangedSamples==fineChanges && split.rowChangedSamples==rowChanges && split.transportChanges==changes,
        "independent sampler packet oracles equal shared split measurement");
    require(split.fineTrace.changedRGBPixels==finePixels && split.trace.changedRGBPixels==rowPixels,
        "independent full-color fine/row oracles equal shared split measurement");
    require(split.witnessesAccepted(),"five supplemental witness phases anchored and final original restored");
#ifdef FIREDODO_WATER_BUFFERED_REFRACTION_TEST
    WaterNormalFrameResult bufferedResult;
    require(SUCCEEDED(measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,bufferedResult,true,true,true,true,true)) && bufferedResult.invariantsAccepted() &&
        bufferedResult.bufferedRefraction && bufferedResult.refractionBufferReadPhaseBits==3 && !submitted && !uncertain && !livePass,
        "shared optional buffered measurement: all existing exact whole-main/stage/restore gates plus both bounded reads");
    require(bufferedResult.witnessCount==split.witnessCount && bufferedResult.fineTrace.changedRGBPixels==finePixels &&
        bufferedResult.trace.changedRGBPixels==rowPixels,"buffered observer does not rebase existing selected points or core traces");
    for(unsigned n=0;n<bufferedResult.witnessCount;++n) {
        const auto& w=bufferedResult.witnesses[n];const auto pixel=std::size_t(w.point.y)*view.width+w.point.x;
        require(w.point.x==split.witnesses[n].point.x && w.point.y==split.witnesses[n].point.y && w.owner==split.witnesses[n].owner,
            "buffered selections match independent legacy core selection");
        for(unsigned plane=0;plane<5;++plane)require(
            !std::memcmp(w.refraction.original[plane].data(),&originalRefraction.values[plane+4][pixel*4],16) &&
            !std::memcmp(w.refraction.candidate[plane].data(),&rowRefraction.values[plane+4][pixel*4],16) &&
            !std::memcmp(w.optics.original[plane].data(),&original.values[plane+4][pixel*4],16) &&
            !std::memcmp(w.optics.candidate[plane].data(),&rowColor.values[plane+4][pixel*4],16),
            "shared buffer stage oracle exact, optics still from immutable ORIGINAL/COLOR19 not auxiliary observer MRTs");
    }
    for(unsigned bits:{0u,1u,2u,4u,7u}) {
        auto bad=bufferedResult;bad.refractionBufferReadPhaseBits=bits;
        require(!bad.invariantsAccepted(),"bounded phase read mask cannot be waived");
    }
    for(unsigned phase=0;phase<2;++phase) {
        const auto& normal=bufferedResult.observerNormalDrift[phase];
        require(normal.image.complete && normal.image.pixels==std::uint64_t(view.width)*view.height &&
            !normal.image.rgbaBitChanged && !normal.image.count &&
            normal.changedComponents==std::array<std::uint64_t,4>{} && normal.maximumComponents==std::array<double,4>{},
            "whole RT2 observation independently agrees with retired original/COLOR19 bit oracle");
        auto bad=bufferedResult;bad.observerNormalDrift[phase].image.complete=false;
        require(!bad.invariantsAccepted(),"normal read failure never zero agreement");
        bad=bufferedResult;bad.observerNormalDrift[phase].image.rgbaBitChanged=1;
        require(!bad.invariantsAccepted(),"color-exact result cannot hide normal drift");
    }
    auto changedNormal=original.values[2];
    changedNormal[occupied.front()*4]=std::nextafter(changedNormal[occupied.front()*4],1.f);
    WaterObserverNormalDrift independentNormal;
    require(measureWaterObserverNormalDrift(original.values[2],changedNormal,before,original.values[0],view.width,view.height,independentNormal) &&
        independentNormal.image.rgbaBitChanged==1 && independentNormal.changedComponents==std::array<std::uint64_t,4>{{1,0,0,0}} &&
        independentNormal.image.count==1 && independentNormal.image.largest[0].x==occupied.front()%view.width &&
        independentNormal.image.largest[0].y==occupied.front()/view.width,"independent decoded RT2-only mutation localized; no RGB substitution");
    std::cout<<"[INFO] Native observer normal drift fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" phases=2 wholeImageExact=1 componentCountersExact=1 independentNormalOnlyMutation=1 rejectedReadsAndDrift=4"
        <<" additionalGpuPasses=0 admissionTolerance=0 restoreNineExact=1 productionAccepted=0\n";
    std::cout<<"[INFO] Native buffered refraction shared fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" witnessCount="<<bufferedResult.witnessCount<<" bufferReadPhaseBits=3 mainFourExact=1 independentStageOracleExact=1 opticsBaselineUntouched=1"
        <<" core21Unchanged=1 restoreNineExact=1 submitted=0 uncertain=0 productionAccepted=0\n";
    require(bufferedResult.observerControlsRequested && bufferedResult.observerControlsComplete &&
        bufferedResult.observerControlPhases[3].exact(),"supplemental original controls run and restore all nine");
    for(unsigned control=0;control<3;++control) {
        const auto& s=bufferedResult.observerControlPhases[control];
        require(s.attempted && s.retired && s.retained && s.readable &&
            bufferedResult.observerControlMainReadBits[control]==15 &&
            bufferedResult.observerControlMainExactBits[control]==15 &&
            bufferedResult.observerControlDrift[control].complete && !bufferedResult.observerControlDrift[control].rgbaBitChanged,
            "supplemental main4 controls independent retired baseline exact");
    }
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"independent original replay after exact supplemental restoration");
    std::cout<<"[INFO] Native observer compile controls fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" controls=3 mainFourExact=1 complete=1 stageBufferReads=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0\n";
    {
        WaterNormalFrameDiagnostic zero;WaterRefractionStageRecords stages{},emptyStages{};bool sameRoot=false;
        require(SUCCEEDED(zero.record(renderer,source,view,native,-1,false,false,false,false,sameRoot,true,&stageRequests,
            WaterObserverCompileControl::ZeroExportEarly)) && sameRoot,"literal export keeps owned private resources and original root");
        require(zero.copyRefractionStages(stages)==E_INVALIDARG && !std::memcmp(&stages,&emptyStages,sizeof(stages)),
            "literal records cannot publish before retirement");
        require(original.exact(readNormalFrame(device,renderer,view)),"synthetic zero-export entire nine-plane image exact");
        require(zero.copyRefractionStages(stages)==E_INVALIDARG && !std::memcmp(&stages,&emptyStages,sizeof(stages)),
            "literal records cannot publish even after successful exact retirement");
    }
    WaterNormalFrameResult literalResult;
    HRESULT literalHr=E_UNEXPECTED;
#ifdef FIREDODO_WATER_BACKGROUND_TEST
    BackgroundDiagnostic completeWorker;
    require(completeWorker.start([&](const std::atomic_bool& cancel) {
        literalHr=measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
            livePass,submitted,uncertain,literalResult,true,true,true,true,true,true,true,true,&cancel);
    }),"complete normal-frame worker starts with all eight diagnostic switches");
    unsigned completeHeartbeats=0;
    while(!completeWorker.retire()) {++completeHeartbeats;Sleep(1);}
    require(!completeWorker.failed() && completeHeartbeats>10 && literalResult.valueMasks.restoresExact(),
        "complete worker keeps viewer heartbeats alive and preserves all sixteen value-mask restores");
    std::cout<<"[INFO] Background GPU complete fixture="<<fixture<<" heartbeats="<<completeHeartbeats
        <<" allDiagnosticFlags=1 valueObservations=16 originalsRestored=1\n";
#else
    literalHr=measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,literalResult,true,true,true,true,true,true,true);
#endif
    require(SUCCEEDED(literalHr) && literalResult.invariantsAccepted() &&
        literalResult.observerLiteralExports && literalResult.observerControlsComplete && literalResult.refractionBufferReadPhaseBits==3 &&
        literalResult.observerControlPhases[3].exact() && !submitted && !uncertain && !livePass,
        "literal supplement preserves original admission and exact final nine-plane restore");
    for(unsigned control=0;control<3;++control)require(literalResult.observerControlMainReadBits[control]==15 &&
        literalResult.observerControlMainExactBits[control]==15 && literalResult.observerControlDrift[control].complete &&
        !literalResult.observerControlDrift[control].rgbaBitChanged,"literal/dead/repeated exporting synthetic controls exact");
    require(literalResult.witnessCount==bufferedResult.witnessCount,"literal supplement keeps original witness selection");
    require(literalResult.rowObserverControlsRequested && literalResult.rowObserverControlsComplete &&
        literalResult.rowObserverControlPhases[3].exact(),"ROW supplemental controls retire and restore ORIGINAL");
    for(unsigned control=0;control<3;++control)require(literalResult.rowObserverControlMainReadBits[control]==15 &&
        literalResult.rowObserverControlMainExactBits[control]==15 && literalResult.rowObserverControlDrift[control].complete &&
        !literalResult.rowObserverControlDrift[control].rgbaBitChanged,"ROW controls bit-exact to retained COLOR19, not ORIGINAL");
    for(auto mode:{WaterObserverCompileControl::ZeroExportEarly,WaterObserverCompileControl::DeadExportEarly,WaterObserverCompileControl::Export}) {
        WaterNormalFrameDiagnostic control;WaterRefractionStageRecords stages{},emptyStages{};bool sameRoot=false;
        require(control.record(renderer,source,view,native,-1,false,false,false,false,sameRoot,true,&stageRequests,mode,true)==E_INVALIDARG &&
            !renderer.readbackCommands(),"ROW supplement requires explicit active scope before recording");
        require(control.record(renderer,source,view,native,0,false,false,true,false,sameRoot,true,&stageRequests,mode,true)==E_INVALIDARG &&
            !renderer.readbackCommands(),"ROW supplement rejects sampling-wave scope");
        require(SUCCEEDED(control.record(renderer,source,view,rowPacket,-1,false,false,true,false,sameRoot,true,&stageRequests,mode,true)) && sameRoot,
            "explicit ROW observer scope retains original pipeline");
        require(control.copyRefractionStages(stages)==E_INVALIDARG && !std::memcmp(&stages,&emptyStages,sizeof(stages)),
            "ROW zero/dead/full supplemental export cannot publish before retirement");
        const auto observation=readNormalFrame(device,renderer,view);
        for(unsigned plane=0;plane<4;++plane) {
            bool exact=false;
            require(SUCCEEDED(rowColor.copies[plane].comparePixelBits(observation.copies[plane],true,exact)) && exact,
                "direct ROW supplemental main4 exact to independently retained ROW color, not ORIGINAL nine");
        }
        require(control.copyRefractionStages(stages)==E_INVALIDARG && !std::memcmp(&stages,&emptyStages,sizeof(stages)),
            "ROW supplemental full exporter cannot publish after exact retirement");
    }
    std::cout<<"[INFO] Native observer row controls fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" controls=3 mainFourExact=1 complete=1 source=retired-color19 stageBufferReads=0 publishRejectedBeforeAndAfter=1"
        <<" stageOracleUnchanged=1 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0\n";
    for(unsigned n=0;n<literalResult.witnessCount;++n)for(unsigned plane=0;plane<5;++plane)require(
        literalResult.witnesses[n].refraction.original[plane]==bufferedResult.witnesses[n].refraction.original[plane] &&
        literalResult.witnesses[n].refraction.candidate[plane]==bufferedResult.witnesses[n].refraction.candidate[plane],
        "literal records never substituted for admitted five-stage values");
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"independent original replay after literal supplemental restore");
    std::cout<<"[INFO] Native observer literal controls fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" controls=3 mainFourExact=1 complete=1 stageBufferReads=0 literalPublishRejectedBeforeAndAfter=1 stageOracleUnchanged=1"
        <<" restoreNineExact=1 admissionUnchanged=1 productionAccepted=0\n";
#ifdef FIREDODO_WATER_OBSERVER_COMPILE_REJECTION_TEST
    for(bool literalControls:{false,true}) {
    observerCompileControlReject=true;
    WaterNormalFrameResult rejectedObserver;
    const auto rejectedHr=measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,rejectedObserver,true,true,true,true,true,literalControls,literalControls);
    observerCompileControlReject=false;
    require(SUCCEEDED(rejectedHr) && rejectedObserver.coreInvariantsAccepted() && !rejectedObserver.invariantsAccepted() &&
        !rejectedObserver.refractionAccepted() && !submitted && !uncertain && !livePass &&
        rejectedObserver.refractionMainPlaneBits[0]==14 && rejectedObserver.refractionBufferReadPhaseBits==0 &&
        !rejectedObserver.refractionPhases[1].attempted && rejectedObserver.refractionPhases[2].exact() &&
        rejectedObserver.observerControlsRequested && rejectedObserver.observerControlsComplete &&
        rejectedObserver.observerControlPhases[3].exact() && rejectedObserver.rowObserverControlsRequested==literalControls,
        "rejected ORIGINAL still skips regular ROW stage observation; color supplement separately opt-in");
    for(unsigned control=0;control<3;++control) {
        const auto& s=rejectedObserver.observerControlPhases[control];
        require(s.retired && s.retained && s.readable && rejectedObserver.observerControlMainReadBits[control]==15 &&
            rejectedObserver.observerControlMainExactBits[control]==(control<2?15u:14u) &&
            rejectedObserver.observerControlDrift[control].complete &&
            bool(rejectedObserver.observerControlDrift[control].rgbaBitChanged)==(control==2),
            "dead controls unchanged and repeated artificial color-only drift independently observed");
    }
    if(literalControls) {
        require(rejectedObserver.rowObserverControlsComplete && rejectedObserver.rowObserverControlPhases[3].exact(),
            "independent ROW colors complete after rejected ORIGINAL and restore all nine");
        for(unsigned control=0;control<3;++control) {
            const auto& state=rejectedObserver.rowObserverControlPhases[control];
            require(state.attempted && state.retired && state.retained && state.readable &&
                rejectedObserver.rowObserverControlMainReadBits[control]==15 &&
                rejectedObserver.rowObserverControlMainExactBits[control]==(control<2?15u:14u) &&
                rejectedObserver.rowObserverControlDrift[control].complete &&
                bool(rejectedObserver.rowObserverControlDrift[control].rgbaBitChanged)==(control==2),
                "independent ROW zero/dead exact to saved COLOR19, full artificial drift observed only");
        }
        for(unsigned n=0;n<rejectedObserver.witnessCount;++n)
            require(!rejectedObserver.witnesses[n].refraction.accepted(),"independent ROW colors cannot admit skipped refraction stages");
        std::cout<<"[INFO] Native observer independent row rejection fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
            <<" originalMainBits=14 regularRowAttempted=0 regularBufferReadPhaseBits=0 supplementalRowRequested=1"
            <<" controls=3 complete=1 zeroExportMainBits=15 deadEarlyMainBits=15 repeatMainBits=14 source=retired-color19"
            <<" stageBufferReads=0 refractionAccepted=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0\n";
    }
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"independent original replay after exact rejected-control restoration");
    std::cout<<(literalControls?"[INFO] Native observer literal rejection fixture=":"[INFO] Native observer compile rejection fixture=")<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" artificialDrift=1 originalMainBits=14 control0MainBits=15 control1MainBits=15 repeatMainBits=14"
        <<(literalControls?" zeroExportMainBits=15 deadEarlyMainBits=15":" deadEarlyMainBits=15 deadNoEarlyMainBits=15")
        <<" complete=1 stageBufferReads=0 rowAttempted=0 refractionAccepted=0 restoreNineExact=1 admissionUnchanged=1 productionAccepted=0\n";
    }
    observerRowCompileControlReject=true;
    WaterNormalFrameResult rejectedRow;
    const auto rejectedRowHr=measureWaterNormalFrame(renderer,device,source,view,baseline,before,original.values[0],copies,
        livePass,submitted,uncertain,rejectedRow,true,true,true,true,true,true,true);
    observerRowCompileControlReject=false;
    require(SUCCEEDED(rejectedRowHr) && rejectedRow.coreInvariantsAccepted() && !rejectedRow.invariantsAccepted() &&
        !rejectedRow.refractionAccepted() && !submitted && !uncertain && !livePass &&
        rejectedRow.refractionMainPlaneBits[0]==15 && rejectedRow.refractionMainPlaneBits[1]==14 &&
        rejectedRow.refractionBufferReadPhaseBits==1 && rejectedRow.refractionPhases[2].exact() &&
        rejectedRow.rowObserverControlsRequested && rejectedRow.rowObserverControlsComplete &&
        rejectedRow.rowObserverControlPhases[3].exact(),"ROW color rejection admits only ORIGINAL stage read; original nine restored");
    for(unsigned control=0;control<3;++control) {
        require(rejectedRow.observerControlMainExactBits[control]==15 &&
            !rejectedRow.observerControlDrift[control].rgbaBitChanged,"ROW-only injection leaves ORIGINAL observations exact");
        const auto& s=rejectedRow.rowObserverControlPhases[control];
        require(s.retired && s.retained && s.readable && rejectedRow.rowObserverControlMainReadBits[control]==15 &&
            rejectedRow.rowObserverControlMainExactBits[control]==(control<2?15u:14u) &&
            rejectedRow.rowObserverControlDrift[control].complete &&
            bool(rejectedRow.rowObserverControlDrift[control].rgbaBitChanged)==(control==2),
            "ROW zero/dead exact to COLOR19; full repeat color drift recorded without admission");
    }
    for(unsigned n=0;n<rejectedRow.witnessCount;++n)require(!rejectedRow.witnesses[n].refraction.accepted(),"rejected ROW stages never admitted");
    require(SUCCEEDED(renderer.recordOriginalReplay(source,view,retained)) && retained &&
        original.exact(readNormalFrame(device,renderer,view)),"independent original replay after rejected ROW supplemental restoration");
    std::cout<<"[INFO] Native observer row rejection fixture="<<fixture<<" extent="<<view.width<<"x"<<view.height
        <<" artificialDrift=1 originalMainBits=15 rowMainBits=14 zeroExportMainBits=15 deadEarlyMainBits=15 repeatMainBits=14"
        <<" complete=1 source=retired-color19 stageBufferReads=0 regularBufferReadPhaseBits=1 rowAttempted=1 refractionAccepted=0"
        <<" restoreNineExact=1 admissionUnchanged=1 productionAccepted=0\n";
#endif
#endif
    for(unsigned p=0;p<split.witnessCount;++p) {
        const auto& w=split.witnesses[p];const auto pixel=std::size_t(w.point.y)*view.width+w.point.x;
        require(w.owner==native.pixels[pixel].owner,"witness independent owner oracle");
        require(split.opticsAccepted() && w.optics.accepted() && (!even || w.optics.exact()),
            "bounded optics witnessed from color19, even five-term identity mandatory");
        for(unsigned plane=0;plane<5;++plane)require(
            std::memcmp(w.optics.original[plane].data(),&original.values[plane+4][pixel*4],16)==0 &&
            std::memcmp(w.optics.candidate[plane].data(),&rowColor.values[plane+4][pixel*4],16)==0,
            "five optics planes exact to independent original and row-color replay, not sampler outputs");
        require(split.refractionAccepted() && w.refraction.accepted() && (!even || w.refraction.exact()),
            "all five refraction stages anchored to whole original/ROW main planes");
        for(unsigned plane=0;plane<5;++plane)require(
            std::memcmp(w.refraction.original[plane].data(),&originalRefraction.values[plane+4][pixel*4],16)==0 &&
            std::memcmp(w.refraction.candidate[plane].data(),&rowRefraction.values[plane+4][pixel*4],16)==0,
            "independent original/ROW refraction stage readback oracle exact");
        for(const auto* stages:{&w.refraction.original,&w.refraction.candidate}) {
            const float boundary=(*stages)[2][3]-.05f;
            require((*stages)[3][3]==((*stages)[3][0]<boundary?2.f:1.f),"scalar original guard predicate, unchanged .05");
        }
        for(unsigned phase=0;phase<2;++phase) {
            const auto& drift=split.observerDrift[phase];const auto& point=split.observerDriftWitnesses[phase][p];
            require(drift.complete && drift.pixels==std::uint64_t(view.width)*view.height && !drift.rgbaBitChanged &&
                !drift.count && drift.maximumRGB==0 && drift.maximumAlpha==0 && split.refractionMainReadPlaneBits[phase]==15,
                "whole-image observer drift independently zero where main outputs bit-anchor");
            const auto& anchor=phase?rowColor:original;
            require(point.valid && point.x==w.point.x && point.y==w.point.y &&
                std::memcmp(point.original.data(),&anchor.values[0][pixel*4],16)==0 &&
                std::memcmp(point.original.data(),point.observer.data(),16)==0,
                "selected observer drift witness independently anchors to original/color19 RGBA");
        }
        const unsigned topRow=view.height-1-w.point.y;
        for(unsigned q=0;q<4;++q) {
            const unsigned x=(w.point.x/2)*2+(q%2),y=(topRow/2)*2+(q/2);
            const bool inside=x<view.width && y<view.height;
            require(bool(w.quadInBounds&(1u<<q))==inside,"independent screen-quad extent oracle");
            if(inside)require(w.quadOwners[q]==native.pixels[std::size_t(view.height-y-1)*view.width+x].owner,
                "independent screen-quad ownership oracle");
        }
        for(unsigned wave=0;wave<3;++wave) {
            require(std::memcmp(w.waves[wave].implicit.data(),native.pixels[pixel].samples[wave].data(),16)==0 &&
                std::memcmp(w.waves[wave].fine.data(),finePacket.pixels[pixel].samples[wave].data(),16)==0 &&
                std::memcmp(w.waves[wave].transport.data(),candidate.pixels[pixel].samples[wave].data(),16)==0 &&
                std::memcmp(w.waves[wave].row.data(),rowPacket.pixels[pixel].samples[wave].data(),16)==0,
                "witness four samples match independently assembled sampler packets");
        }
    }
    for(unsigned p=0;p<5;++p) {
        auto bad=split;bad.witnessPhases[p].retired=false;require(!bad.invariantsAccepted(),"witness retirement mandatory");
        bad=split;bad.witnessPhases[p].readable=false;require(!bad.invariantsAccepted(),"witness readability mandatory");
    }
    auto badWitness=split;badWitness.witnessSamplesExact=false;
    require(!badWitness.invariantsAccepted(),"failed witness anchors never agreement");
    badWitness=split;badWitness.witnesses[0].waves[0].accepted=false;
    require(!badWitness.invariantsAccepted(),"each selected wave mandatory");
    for(unsigned plane=0;plane<5;++plane) {
        auto bad=split;bad.witnesses[0].optics.readPlanes&=~(1u<<plane);
        require(!bad.invariantsAccepted(),"each of five optics planes mandatory");
    }
    badWitness=split;badWitness.witnesses[0].optics.colorsAnchored=false;
    require(!badWitness.invariantsAccepted(),"unanchored optics color never agreement");
    badWitness=split;badWitness.witnesses[0].optics.rejected=true;
    require(!badWitness.invariantsAccepted(),"rejected optics input never agreement");
    for(unsigned phase=0;phase<3;++phase) {
        auto bad=split;bad.refractionPhases[phase].retired=false;require(!bad.invariantsAccepted(),"every refraction phase retired");
        bad=split;bad.refractionPhases[phase].readable=false;require(!bad.invariantsAccepted(),"every refraction phase readable");
        bad=split;bad.refractionPhases[phase].retained=false;require(!bad.invariantsAccepted(),"every refraction phase retained");
    }
    for(unsigned plane=0;plane<5;++plane) {
        auto bad=split;bad.witnesses[0].refraction.readPlanes&=~(1u<<plane);
        require(!bad.invariantsAccepted(),"each refraction stage required");
    }
    for(unsigned anchorIndex=0;anchorIndex<2;++anchorIndex)for(unsigned plane=0;plane<4;++plane) {
        auto bad=split;bad.refractionMainPlaneBits[anchorIndex]&=~(1u<<plane);
        require(!bad.invariantsAccepted(),"every whole-image original/ROW main anchor required");
    }
    badWitness=split;badWitness.refractionMainExact=false;require(!badWitness.invariantsAccepted(),"refraction main anchor mandatory");
    badWitness=split;badWitness.witnesses[0].refraction.colorsAnchored=false;require(!badWitness.invariantsAccepted(),"refraction point unanchored rejected");
    for(unsigned phase=0;phase<2;++phase) {
        auto bad=split;bad.refractionMainReadPlaneBits[phase]=14;require(!bad.invariantsAccepted(),"all main anchor reads required");
        bad=split;bad.observerDrift[phase].complete=false;require(!bad.invariantsAccepted(),"missing drift read never agreement");
        bad=split;bad.observerDrift[phase].rgbaBitChanged=1;require(!bad.invariantsAccepted(),"observer drift cannot be admitted");
    }
    std::cout<<"[INFO] Native normal frame refraction fixture="<<fixture<<" count="<<split.witnessCount
        <<" phases=3 planes=5 originalMainPlaneBits=15 rowMainPlaneBits=15 independentStageOracleExact=1"
        <<" refractionAccepted=1 evenHeight="<<even<<" evenStageIdentity="<<even<<" restoreNineExact=1"
        <<" additionalGpuPasses=3 guardThreshold=.05 submitted=0 uncertain=0 productionAccepted=0\n";
    std::cout<<"[INFO] Native normal frame observer drift fixture="<<fixture
        <<" phases=2 wholeImageExact=1 selectedAnchorExact=1 mainReadPlaneBits=15 additionalGpuPasses=0"
        <<" admissionUnchanged=1 observerModel=detached-clamp-export restoreNineExact=1 productionAccepted=0\n";
    std::cout<<"[INFO] Native normal frame optics fixture="<<fixture<<" count="<<split.witnessCount
        <<" planes=5 sourcePhase=19 independentPlaneOracleExact=1 colorsAnchored=1 opticsAccepted=1"
        <<" evenHeight="<<even<<" evenTermIdentity="<<even<<" additionalGpuPasses=0 restoreNineExact=1"
        <<" submitted=0 uncertain=0 productionAccepted=0\n";
    std::cout<<"[INFO] Native normal frame witnesses fixture="<<fixture<<" phases=5 count="<<split.witnessCount
        <<" samplesExact=1 ownerOracleExact=1 sampleOracleExact=1 restoreNineExact=1 invariantsExact=1"
        <<" submitted=0 uncertain=0 productionAccepted=0\n";
    for(unsigned phase=0;phase<21;++phase) {
        auto rejected=split;rejected.phases[phase].retired=false;
        require(!rejected.invariantsAccepted(),"split every phase retirement required");
        rejected=split;rejected.phases[phase].readable=false;
        require(!rejected.invariantsAccepted(),"split every phase readability required");
    }
    auto rejected=split;rejected.fineOutsidePacketChanges=1;
    require(!rejected.invariantsAccepted(),"fine-only independent invariants cannot be waived");
    if(even) {
        rejected=split;rejected.evenPacketExact=false;require(!rejected.invariantsAccepted(),"even packet identity mandatory");
        rejected=split;rejected.phases[19].exactPlanes=8;require(!rejected.invariantsAccepted(),"even whole-nine identity mandatory");
    }
    std::cout<<"[INFO] Native normal frame split fixture="<<fixture<<" phases=21 controlsExact=1 anchorsExact=1"
        <<" fineInvariantsExact=1 rowInvariantsExact=1 restoreExact=1 evenHeight="<<even<<" evenNineExact="<<evenExact
        <<" fineChangedSamples="<<fineChanges<<" rowChangedSamples="<<rowChanges<<" rowRGBChannels="<<rowRgb
        <<" submitted=0 uncertain=0 productionAccepted=0\n";
}
} // namespace firedodo_native_test
