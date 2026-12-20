// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_observer_value_mask_log.h"
#include <cstdlib>
#include <iostream>
static void require(bool good,const char* message) {
    if(!good){std::cerr<<"FAIL "<<message<<'\n';std::exit(1);}
}
int main() {
    using namespace firedodo_native;
    unsigned variants=0,negatives=0;
    const unsigned masks[]={0,1,2,4,8,16,31,31};
    for(unsigned height:{16u,17u})for(bool row:{false,true})for(unsigned count:{1u,7u}) {
        std::string frame,buffered;
        require(waterNormalFrameSource(nativeWaterShader(),16,height,0,0,row,false,frame) &&
            waterBufferedRefractionObserverSource(frame.c_str(),16,height,0,0,count,buffered),"independent source fixture");
        for(unsigned ordinal=0;ordinal<8;++ordinal) {
            const auto mode=waterObserverValueMode(ordinal);unsigned actual=99;
            auto expected=buffered,observed=buffered;
            require(mode!=WaterObserverCompileControl::Export && waterObserverCompileControlValid(mode) &&
                waterObserverObservationMask(mode,actual) && actual==masks[ordinal] &&
                waterObserverValueMaskSource(expected,actual) && waterObserverCompileControlSource(observed,mode) &&
                observed==expected,"fixed nonpublishing modes exact to independent mask source");++variants;
            for(const std::string marker:{std::string("waterStageRecords[stageSlot].reference=refractionReference;\n"),
                std::string("InterlockedAdd(waterStageRecords[stageSlot].metadata.x,1u,previousStageWriter);")})for(bool duplicate:{false,true}) {
                auto bad=buffered;const auto at=bad.find(marker);
                if(duplicate)bad.insert(at,marker);else bad.erase(at,marker.size());
                const auto immutable=bad;
                require(!waterObserverCompileControlSource(bad,mode) && bad==immutable,"fixed modes reject malformed source atomically");++negatives;
            }
        }
    }
    for(unsigned ordinal:{8u,UINT_MAX}) {
        require(!waterObserverCompileControlValid(waterObserverValueMode(ordinal)),"unknown ordinal rejected");++negatives;
    }
    for(int raw:{-1,4,5,6,7,14,31}) {
        unsigned mask=99;const auto mode=static_cast<WaterObserverCompileControl>(raw);std::string source="immutable";
        require(!waterObserverCompileControlValid(mode) && !waterObserverObservationMask(mode,mask) && mask==99 &&
            !waterObserverCompileControlSource(source,mode) && source=="immutable","unknown mode rejected atomically");++negatives;
    }
    WaterObserverValuePrerequisites good{true,true,true,true,true,true,true,false,false};
    require(good.eligible(),"safely retired rejected observer may open color observations only");
    bool WaterObserverValuePrerequisites::* fields[]={&WaterObserverValuePrerequisites::rowColorSafe,
        &WaterObserverValuePrerequisites::rowColorCopied,&WaterObserverValuePrerequisites::originalObserverSafe,
        &WaterObserverValuePrerequisites::refractionRestoreExact,&WaterObserverValuePrerequisites::originalControlRestoreExact,
        &WaterObserverValuePrerequisites::rowControlRestoreExact,&WaterObserverValuePrerequisites::requestsValid,
        &WaterObserverValuePrerequisites::submitted,&WaterObserverValuePrerequisites::uncertain};
    for(auto field:fields) {auto bad=good;bad.*field=!(good.*field);require(!bad.eligible(),"each prerequisite required");++negatives;}
    WaterObserverValueResult complete;complete.requested=true;complete.complete=true;complete.completed=16;complete.observations.resize(16);
    for(auto& o:complete.observations)o.restore={S_OK,"retire",true,true,true,true,511};
    require(complete.restoresExact(),"complete restoration receipt");
    for(unsigned index=0;index<16;++index)for(unsigned plane=0;plane<9;++plane) {
        auto bad=complete;bad.observations[index].restore.originalNineBits^=1u<<plane;
        require(!bad.restoresExact(),"every plane in every restore mandatory");++negatives;
    }
    auto incomplete=complete;incomplete.completed=15;require(!incomplete.restoresExact(),"missing observation never accepted");++negatives;
    std::cout<<"PASS observerLiveValuePolicy=1 sourceVariants="<<variants<<" rejectedMutations="<<negatives
        <<" modes=7 arbitraryRuntimeMask=0 stageAdmissionAdded=0 deviceCreated=0 gpuSubmitted=0 productionAccepted=0\n";
}
