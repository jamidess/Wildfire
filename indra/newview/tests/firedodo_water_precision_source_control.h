// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once
#include <string>
#include <utility>
#include <initializer_list>
#include <cstring>
#include "../firedodo_native_water_pipeline.h"

// Offline source-copy experiments only; no viewer selector/default policy.
// A missing or ambiguous declaration never publishes a partially edited source.
inline bool waterOfflinePreciseDeclaration(std::string& source,const std::string& marker) {
    const auto position=source.find(marker);
    if(position==std::string::npos || source.find(marker,position+marker.size())!=std::string::npos) return false;
    source.replace(position,marker.size(),"precise "+marker);
    return true;
}
inline bool waterOfflineNormalSamplePrecision(const char* source,std::string& result) {
    result.clear();
    if(!source) return false;
    std::string candidate=source;
    for(const char* name:{"a0","a1","a2","b0","b1","b2"}) {
        const std::string marker=std::string("float3 ")+name+"=normalMap";
        if(candidate.find("precise "+marker)!=std::string::npos ||
            !waterOfflinePreciseDeclaration(candidate,marker)) return false;
    }
    result=std::move(candidate);
    return true;
}
inline bool waterOfflineWaveSumPrecision(const char* source,std::string& result) {
    return firedodo_native::waterObserverPreciseWaveSource(source,result);
}
// Two matched offline copies: introducing a local must have its own unqualified
// control so compiler effects from source shape are not attributed to precise.
inline bool waterOfflineWorldViewSource(const char* source,bool precise,std::string& result) {
    return firedodo_native::waterObserverWorldViewSource(source,precise,result);
}
inline const char* waterOfflineDependencyMarker(const char* policy) {
    if(!policy) return nullptr;
    if(std::strcmp(policy,"world-view-shape")==0 || std::strcmp(policy,"precise-world-view")==0)
        return "float2 df=productionWaterFresnel(normalize(input.worldView),wave1,wave2,wave3,";
    if(std::strcmp(policy,"precise-wave-normalized")==0) return "float3 wave=normalize(waveRaw);";
    if(std::strcmp(policy,"precise-surface-normal")==0) return "float3 n=normalize(input.normal+float3(wave.xy*.35,wave.z*.15));";
    if(std::strcmp(policy,"precise-fresnel")==0) return "float fresnel=saturate(factors.x+factors.y+factors.z);";
    if(std::strcmp(policy,"precise-view-vector")==0) return "float3 viewVector=normalize(input.viewPosition);";
    if(std::strcmp(policy,"precise-fresnel-fallback-factors")==0) return "float3 factors=max(float3(0,0,0),float3(dot(viewVector,wave1),";
    if(std::strcmp(policy,"precise-fresnel-production-factors")==0) return "float3 factors=max(0,float3(dot(worldView,wave1),dot(worldView,(wave2+wave3)*.5),";
    if(std::strcmp(policy,"precise-fresnel-schlick-cosine")==0) return "float cosine=saturate(abs(dot(iblNormal,-eyeView)));";
    if(std::strcmp(policy,"precise-radiance-factor")==0) return "float radianceFactor=1;";
    return nullptr;
}
inline bool waterOfflineDependencyPrecision(const char* source,const char* policy,std::string& result) {
    result.clear();
    const char* marker=waterOfflineDependencyMarker(policy);
    if(!source || !marker) return false;
    if(std::strcmp(policy,"world-view-shape")==0 || std::strcmp(policy,"precise-world-view")==0)
        return waterOfflineWorldViewSource(source,std::strcmp(policy,"precise-world-view")==0,result);
    if(std::strcmp(policy,"precise-wave-normalized")==0)
        return firedodo_native::waterObserverPreciseNormalizedWaveSource(source,result);
    if(std::strcmp(policy,"precise-surface-normal")==0)
        return firedodo_native::waterObserverPreciseSurfaceNormalSource(source,result);
    if(std::strcmp(policy,"precise-view-vector")==0)
        return firedodo_native::waterObserverPreciseViewVectorSource(source,result);
    std::string candidate=source;
    // Reject reapplication rather than publish a double-qualified source copy.
    if(std::strcmp(policy,"precise-radiance-factor")==0 &&
        candidate.find("precise float radianceFactor=1;")!=std::string::npos) return false;
    if(!waterOfflinePreciseDeclaration(candidate,marker)) return false;
    result=std::move(candidate);
    return true;
}
