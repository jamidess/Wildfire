// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_frame_stage_probe.h"

namespace firedodo_native {
// A PRIVATE admitted candidate supplies only the remaining-error LOCATION.
// Every downstream RGB/term admission still uses the immutable ORIGINAL.
// This does not waive the observer gate, inject candidate color, change the
// comparison mask, enlarge the sparse point bound or infer a depth/LOD cause.
inline bool waterGuardResidualProbe(const WaterFrameStageTrace& trace,bool controlsAccepted,
    const std::vector<float>& original,std::uint32_t width,std::uint32_t height,
    float tolerance,WaterColorErrorPixel& result) {
    result={};
    const auto& point=trace.candidateWorst;
    if(!controlsAccepted || !trace.complete || !trace.exactDepth ||
       trace.coverageAdded || trace.coverageLost || !point.valid ||
       !point.baselineCovered || !point.candidateCovered ||
       !std::isfinite(tolerance) || tolerance<0 || !std::isfinite(point.candidateError) ||
       point.candidateError<=tolerance || !width || !height || width>4096 || height>4096 ||
       point.x>=width || point.y>=height || original.size()!=std::size_t(width)*height*4) return false;
    const auto at=(std::size_t(point.y)*width+point.x)*4;
    if(std::memcmp(original.data()+at,point.baseline.data(),sizeof(point.baseline))!=0) return false;
    WaterColorErrorPixel location; location.valid=true; location.interior=point.interior;
    location.x=point.x; location.y=point.y;
    for(unsigned c=0;c<3;++c) { location.before[c]=point.before[c]; location.production[c]=point.production[c]; }
    WaterColorErrorPixel rebound;
    if(!rebaseWaterProbePoint(location,original,width,height,rebound) || rebound.nativeMissing ||
       !std::isfinite(point.baselineError) || rebound.maximumError!=point.baselineError) return false;
    result=rebound; return true;
}
}
