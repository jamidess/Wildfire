// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include "firedodo_water_guard_control.h"

namespace firedodo_native {
struct WaterNormalDiagnosticCandidate {
    std::uint32_t x=0,y=0;
    float colorError=0,sampleLodShift=0;
    bool admitted=false;
};
struct WaterNormalDiagnosticSelection {
    std::vector<std::size_t> indices;
    // Survey-only roles, one per selected index. Legacy one-point ranking is unchanged.
    std::vector<unsigned> roles; // 0 large RGB error, 1 LOD effect, 2 low-error control
    unsigned eligibleObservations=0,aboveToleranceObservations=0,unavailableObservations=0;
    bool valid=false,fallback=false;
};
inline const char* waterNormalDiagnosticRole(const WaterNormalDiagnosticSelection& selection,std::size_t index) {
    for(std::size_t i=0;i<selection.indices.size() && i<selection.roles.size();++i)
        if(selection.indices[i]==index)return selection.roles[i]==0?"large-rgb-error":
            selection.roles[i]==1?"lod-effect":"low-error-control";
    return selection.fallback?"lod-effect-fallback":"large-rgb-error";
}
// Diagnostic ranking only. Never changes the production RGB tolerance. Retain
// the previous highest-color-error priority, otherwise rank by the maximum
// individual normal-sample LOD effect (not a weighted sum that can cancel).
// At most ONE unique pixel from at most17 already admitted observations.
inline WaterNormalDiagnosticSelection selectWaterNormalDiagnosticPoint(
    const std::vector<WaterNormalDiagnosticCandidate>& points,float colorTolerance) {
    WaterNormalDiagnosticSelection result;
    if(points.size()>17 || !std::isfinite(colorTolerance) || colorTolerance<=0) return result;
    result.valid=true;
    std::vector<WaterGuardPointCandidate> highError,lodEffect;
    for(const auto& point:points) {
        const bool eligible=point.admitted && point.x<4096 && point.y<4096 &&
            std::isfinite(point.colorError) && point.colorError>=0 &&
            std::isfinite(point.sampleLodShift) && point.sampleLodShift>0;
        const bool above=eligible && point.colorError>colorTolerance;
        result.eligibleObservations+=eligible;
        result.aboveToleranceObservations+=above;
        result.unavailableObservations+=!eligible;
        highError.push_back({point.x,point.y,point.colorError,above});
        lodEffect.push_back({point.x,point.y,point.sampleLodShift,eligible});
    }
    result.indices=selectWaterGuardPoints(highError,1);
    if(result.indices.empty()) {
        result.indices=selectWaterGuardPoints(lodEffect,1);
        result.fallback=!result.indices.empty();
    }
    return result;
}
// Separate bounded survey: two high-error/LOD points plus a reserved low-error
// control. Zero LOD effect is eligible here, so already agreeing points are not
// silently excluded. No absent control or duplicate pixel certifies agreement.
inline WaterNormalDiagnosticSelection selectWaterNormalDiagnosticSurvey(
    const std::vector<WaterNormalDiagnosticCandidate>& points,float colorTolerance) {
    WaterNormalDiagnosticSelection result;
    if(points.size()>17 || !std::isfinite(colorTolerance) || colorTolerance<=0)return result;
    result.valid=true;
    std::vector<WaterGuardPointCandidate> errors,lod;
    std::vector<std::size_t> low;
    for(std::size_t i=0;i<points.size();++i) {
        const auto& p=points[i];
        const bool eligible=p.admitted && p.x<4096 && p.y<4096 && std::isfinite(p.colorError) &&
            p.colorError>=0 && std::isfinite(p.sampleLodShift) && p.sampleLodShift>=0;
        const bool above=eligible && p.colorError>colorTolerance;
        result.eligibleObservations+=eligible; result.aboveToleranceObservations+=above;
        result.unavailableObservations+=!eligible;
        errors.push_back({p.x,p.y,p.colorError,above}); lod.push_back({p.x,p.y,p.sampleLodShift,eligible});
        if(eligible && !above)low.push_back(i);
    }
    const auto append=[&](std::size_t i,unsigned role,unsigned bound) {
        if(result.indices.size()>=bound)return;
        for(auto prior:result.indices)if(points[prior].x==points[i].x && points[prior].y==points[i].y)return;
        result.indices.push_back(i); result.roles.push_back(role);
    };
    for(auto i:selectWaterGuardPoints(errors,2))append(i,0,2);
    result.fallback=result.indices.empty();
    std::stable_sort(low.begin(),low.end(),[&](std::size_t a,std::size_t b){return points[a].colorError<points[b].colorError;});
    // Reserve the lowest-error distinct pixel before filling the LOD slot.
    std::size_t control=points.size();
    for(auto i:low) {
        bool duplicate=false;
        for(auto prior:result.indices)duplicate|=points[prior].x==points[i].x && points[prior].y==points[i].y;
        if(!duplicate){control=i; break;}
    }
    for(auto i:selectWaterGuardPoints(lod,4))if(i!=control && (control==points.size() ||
        points[i].x!=points[control].x || points[i].y!=points[control].y))append(i,1,2);
    if(control<points.size())append(control,2,3);
    result.fallback=result.fallback && !result.indices.empty();
    return result;
}
}
