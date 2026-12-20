// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_observer_value_mask_measure.h"
#include <iomanip>
#include <sstream>
namespace firedodo_native {
template<class Emit> inline void emitWaterObserverValueMasks(const WaterObserverValueResult& result,
    std::uint64_t frame,unsigned width,unsigned height,bool submitted,bool uncertain,Emit emit) {
    std::ostringstream summary;
    summary<<"NativeWaterObserverValueMaskSummary v1 frame="<<frame<<" extent="<<width<<"x"<<height
        <<" requested="<<result.requested<<" complete="<<result.complete<<" observations=16 completed="<<result.completed
        <<" families=2 singletons=10 restores=16 repeatPairs=2 restoreNineExact="<<result.restoresExact()
        <<" submitted="<<submitted<<" uncertain="<<uncertain
        <<" stageBufferReads=0 admissionTolerance=0 admissionUnchanged=1 productionAccepted=0 parityCertified=0";
    emit(summary.str());
    for(unsigned index=0;index<result.observations.size();++index) {
        const auto& o=result.observations[index];const unsigned ordinal=index%8;
        unsigned mask=0;waterObserverObservationMask(waterObserverValueMode(ordinal),mask);
        const char* family=index<8?"original":"row";
        const char* source=index<8?"retired-baseline":"retired-color19";
        std::ostringstream observation;
        observation<<std::setprecision(17)<<"NativeWaterObserverValueMaskObservation v1 frame="<<frame
            <<" extent="<<width<<"x"<<height<<" family="<<family<<" ordinal="<<ordinal<<" mask="<<mask
            <<" attempted="<<o.phase.attempted<<" operation="<<o.phase.operation<<" hr=0x"<<std::hex<<o.phase.hr<<std::dec
            <<" retired="<<o.phase.retired<<" retainedResources="<<o.phase.retained<<" readable="<<o.phase.readable
            <<" originalNineBits="<<o.phase.originalNineBits<<" nineComparison=retired-baseline mainComparison="<<source
            <<" mainReadBits="<<o.mainReadBits<<" mainExactBits="<<o.mainExactBits
            <<" repeatNineBits="<<o.repeatNineBits<<" repeatComparison="<<(ordinal==7?"retired-first-full":"not-applicable")
            <<" publishDeniedBefore="<<o.publicationDeniedBefore<<" publishDeniedAfter="<<o.publicationDeniedAfter
            <<" driftComplete="<<o.drift.complete<<" pixels="<<o.drift.pixels<<" rgbaChanged="<<o.drift.rgbaBitChanged
            <<" rgbChanged="<<o.drift.rgbBitChanged<<" alphaChanged="<<o.drift.alphaBitChanged
            <<" maskChanged="<<o.drift.maskChanged<<" outsideMaskChanged="<<o.drift.outsideMaskChanged
            <<" maximumRGBDelta="<<o.drift.maximumRGB<<" maximumAlphaDelta="<<o.drift.maximumAlpha
            <<" pointCount="<<o.drift.count<<" pointBound=8 source="<<source
            <<" sameCapture=1 stageBufferReads=0 admissionTolerance=0 diagnosticOnly=1 productionAccepted=0 parityCertified=0";
        emit(observation.str());
        for(unsigned point=0;point<o.drift.count;++point) {
            const auto& p=o.drift.largest[point];std::ostringstream witness;
            witness<<"NativeWaterObserverValueMaskPoint v1 frame="<<frame<<" family="<<family<<" ordinal="<<ordinal
                <<" mask="<<mask<<" point="<<point<<" pixel="<<p.x<<","<<p.y;
            for(unsigned version=0;version<2;++version) {
                witness<<(version?" observerBits=":" anchorBits=");
                for(unsigned c=0;c<4;++c) {
                    const float value=version?p.observer[c]:p.original[c];std::uint32_t bits=0;std::memcpy(&bits,&value,4);
                    if(c)witness<<",";witness<<bits;
                }
            }
            witness<<" inGLMask="<<p.inGLMask<<" source="<<source<<" sameCapture=1 stageBufferReads=0 productionAccepted=0";
            emit(witness.str());
        }
        std::ostringstream restore;
        restore<<"NativeWaterObserverValueMaskRestore v1 frame="<<frame<<" family="<<family<<" ordinal="<<ordinal
            <<" mask="<<mask<<" attempted="<<o.restore.attempted<<" operation="<<o.restore.operation
            <<" hr=0x"<<std::hex<<o.restore.hr<<std::dec<<" retired="<<o.restore.retired
            <<" retainedResources="<<o.restore.retained<<" readable="<<o.restore.readable
            <<" originalNineBits="<<o.restore.originalNineBits<<" restoreNineExact="<<o.restore.exactOriginal()
            <<" source=retired-baseline sameCapture=1 stageBufferReads=0 productionAccepted=0";
        emit(restore.str());
    }
}
} // namespace firedodo_native
