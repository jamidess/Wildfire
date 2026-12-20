// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#define NOMINMAX
#include "../firedodo_native_water_pipeline.h"
#include "../firedodo_water_refraction_stage_buffer.h"
#include "firedodo_water_observer_value_mask_gpu_policy.h"
#include <cstdlib>
#include <iostream>
static void require(bool ok,const char* message) {
    if(!ok){std::cerr<<"FAIL "<<message<<'\n';std::exit(1);}
}
int main() {
    using namespace firedodo_native;
    using namespace firedodo_native_test;
    unsigned variants=0,negatives=0,inactive=0;
    for(unsigned height:{16u,17u})for(bool row:{false,true})for(unsigned count:{1u,7u}) {
        std::string frame,buffered;
        require(waterNormalFrameSource(nativeWaterShader(),16,height,0,0,row,false,frame) &&
            waterBufferedRefractionObserverSource(frame.c_str(),16,height,0,0,count,buffered),"bounded source fixture");
        auto zero=buffered;
        require(waterObserverCompileControlSource(zero,WaterObserverCompileControl::ZeroExportEarly),"nonpublishing source entry");
        for(unsigned mask=0;mask<32;++mask) {
            auto expected=buffered,candidate=zero;
            require(waterObserverValueMaskSource(expected,mask) && observerValueMaskFromZeroSource(candidate,mask) &&
                candidate==expected && zero!=buffered,"test seam exact to independent compile-only mask source");
            observerValueMaskGpuEnabled=true;observerValueMaskGpu=mask;
            auto transformed=zero;
            require(observerValueMaskGpuSource(transformed,true,true) && transformed==expected,"enabled hook exact");
            observerValueMaskGpuEnabled=false;
            ++variants;
        }
        if(negatives==0) {
            const std::array<std::string,5> fields{{"reference","warp","depth","guard","dispersion"}};
            const std::array<std::string,5> values{{"refractionReference","refractionWarp","refractionDepth","refractionFadeGuard","refractionDispersion"}};
            for(unsigned i=0;i<5;++i) {
                const auto marker="waterStageRecords[stageSlot]."+fields[i]+"=float4(0,0,0,0);\n";
                for(bool duplicate:{false,true}) {
                    auto bad=zero;const auto at=bad.find(marker);
                    if(duplicate)bad.insert(at,marker);else bad.erase(at,marker.size());
                    const auto immutable=bad;
                    require(!observerValueMaskFromZeroSource(bad,1) && bad==immutable,"missing/duplicate zero store rejected atomically");++negatives;
                }
                auto bad=zero+"waterStageRecords[stageSlot]."+fields[i]+"="+values[i]+";\n";
                const auto immutable=bad;
                require(!observerValueMaskFromZeroSource(bad,1) && bad==immutable,"mixed real/zero source rejected atomically");++negatives;
            }
            const std::array<std::string,4> guards{{
                "#ifdef WATER_REFRACTION\nuint2 stagePixel=",
                "InterlockedAdd(waterStageRecords[stageSlot].metadata.x,1u,previousStageWriter);",
                "waterStageRecords[stageSlot].metadata.yzw=uint3(stageRequest.zw,0x57425246u);",
                "#ifdef WATER_REFRACTION\n[earlydepthstencil]\n#endif\n"}};
            for(const auto& marker:guards)for(bool duplicate:{false,true}) {
                auto bad=zero;const auto at=bad.find(marker);
                if(duplicate)bad.insert(at,marker);else bad.erase(at,marker.size());
                const auto immutable=bad;
                require(!observerValueMaskFromZeroSource(bad,1) && bad==immutable,"guard/ownership changes rejected atomically");++negatives;
            }
            for(unsigned mask:{32u,UINT_MAX}) {
                auto bad=zero;require(!observerValueMaskFromZeroSource(bad,mask) && bad==zero,"unknown mask rejected atomically");++negatives;
            }
            for(bool enabled:{false,true})for(bool refraction:{false,true})for(bool isBuffered:{false,true}) {
                if(enabled && refraction && isBuffered)continue;
                auto untouched=frame;observerValueMaskGpuEnabled=enabled;observerValueMaskGpu=32;
                require(observerValueMaskGpuSource(untouched,refraction,isBuffered) && untouched==frame,"outside explicitly enabled buffered observer source untouched");++inactive;
            }
            observerValueMaskGpuEnabled=false;observerValueMaskGpu=0;
        }
    }
    require(!observerValueMaskGpuEnabled,"test hook default restored");
    std::cout<<"PASS observerValueMaskSource=1 variants="<<variants<<" masks=32 families=2 heightParities=2 requestCounts=2"
        <<" atomicNegatives="<<negatives<<" inactiveSourceExact="<<inactive<<" nonpublishingEntry=zero-export-early"
        <<" deviceCreated=0 gpuSubmitted=0 runtimeSelectorAdded=0 productionAccepted=0\n";
}
