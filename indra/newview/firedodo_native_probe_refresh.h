// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Request a genuine stock source-cycle revisit; never select an individual
// GL face, change the stock cursor, or infer native fence completion.
#pragma once
#include "firedodo_native_probe_source_identity.h"

namespace firedodo_native
{
struct NativeProbeSourceRefreshRequest
{
    ProbeSourceIdentity source;
    std::uint32_t resolution=0,probeLevel=0;
    Extent sourceExtent;
    ReflectionProbeSourcePhase phase=ReflectionProbeSourcePhase::Direct;
    std::uint32_t face=0;
    bool valid() const
    {
        ReflectionProbeUpdateConfig config;config.resolution=resolution;config.probeLevel=probeLevel;config.shadows=false;
        return source.valid() && probeLevel>=1 && probeLevel<=3 && config.valid() && sourceExtent.valid() &&
            sourceExtent.width==config.sourceExtent().width && sourceExtent.height==config.sourceExtent().height &&
            (phase==ReflectionProbeSourcePhase::Direct || phase==ReflectionProbeSourcePhase::Bounce) && face<6;
    }
};
enum class NativeProbeSourceRefreshCheck
{
    Ready,NoRequest,ActiveStockCycle,DefaultPriority,StaleSource,InactiveSource,
    Paused,Irrelevant,NonCanonicalExtent,ProfileMismatch
};
inline bool nativeProbeSourceRefreshPrefer(bool previousNativeOverride,bool normalCandidatePresent,
    bool normalCandidateIsRequested)
{return !normalCandidatePresent || normalCandidateIsRequested || !previousNativeOverride;}
inline NativeProbeSourceRefreshCheck nativeProbeSourceRefreshPriority(const NativeProbeSourceRefreshRequest& request,
    const ProbeSourceIdentity& actual,bool stockCycleActive,bool defaultDue,bool activeCube,bool paused,bool relevant,
    std::uint32_t resolution,Extent actualExtent,std::uint32_t actualProbeLevel)
{
    using Check=NativeProbeSourceRefreshCheck;
    if(!request.valid())return Check::NoRequest;
    if(stockCycleActive)return Check::ActiveStockCycle;
    if(defaultDue)return Check::DefaultPriority;
    if(!actual.valid() || actual!=request.source)return Check::StaleSource;
    if(!activeCube)return Check::InactiveSource;
    if(request.source.cubeIndex!=0 && paused)return Check::Paused;
    if(request.source.cubeIndex!=0 && !relevant)return Check::Irrelevant;
    if(actualProbeLevel<1 || actualProbeLevel>3 || actualProbeLevel!=request.probeLevel)return Check::ProfileMismatch;
    if(resolution!=request.resolution || !actualExtent.valid() ||
        actualExtent.width!=request.sourceExtent.width || actualExtent.height!=request.sourceExtent.height)
        return Check::NonCanonicalExtent;
    return Check::Ready;
}
inline const char* nativeProbeSourceRefreshReason(NativeProbeSourceRefreshCheck check)
{
    using Check=NativeProbeSourceRefreshCheck;
    switch(check)
    {
    case Check::Ready:return "ready";case Check::NoRequest:return "no-request";
    case Check::ActiveStockCycle:return "active-stock-cycle";case Check::DefaultPriority:return "default-priority";
    case Check::StaleSource:return "stale-source";case Check::InactiveSource:return "inactive-source";
    case Check::Paused:return "paused";case Check::Irrelevant:return "irrelevant";
    case Check::NonCanonicalExtent:return "noncanonical-extent";case Check::ProfileMismatch:return "profile-mismatch";
    }
    return "invalid-refresh-check";
}
}
