// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_registry.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
// Observations only. This policy neither owns viewer objects nor authorizes a
// new geometry/material family. Existing native collectors retain that proof.
struct ImpostorGeometryRouteCandidate
{
    ImpostorRegistryUuid uuid{};
    std::uintptr_t lifetimeCookie=0;
    bool naturalRankImpostor=true,visible=true,fullyLoaded=true,built=true,normalAppearance=true;
    bool friendsAllowed=true,self=false,dummy=false,ui=false,control=false;
    bool muted=false,rlv=false,tooComplex=false,tooSlow=false;
    bool sourceSupported=true,cacheReady=false,geometrySupported=true;
};

struct ImpostorGeometryRouteScope
{
    Id frame=0,backend=0;
    // Borrowed synchronous frame owner, never a native resource identity.
    std::uintptr_t ownerCookie=0;
    bool mainWorld=true,shadow=false,impostorSource=false,reflection=false,cube=false,hud=false;
};

enum class ImpostorGeometryRouteStatus
{
    Inactive,Ready,InvalidConfig,InvalidScope,DiagnosticOwned,StaleFrame,
    InvalidCandidate,DuplicateCandidate,CapacityExceeded,GeometryUnsupported
};

struct ImpostorGeometryRouteStats
{
    std::size_t candidates=0,eligible=0,selected=0,billboards=0,excluded=0;
    std::size_t sourceUnsupported=0,cacheMissing=0,unsupportedGeometry=0;
    std::size_t invalid=0,duplicates=0,capacity=0;
};

// One main-scene request can use existing native ordinary geometry instead of
// a missing/inadmissible native impostor. Selection precedes culling and stays
// immutable for that frame. Any malformed/over-budget batch refuses the whole
// overlay; it cannot silently promote a subset and omit the remaining avatars.
class NativeImpostorGeometryRoute
{
    struct Entry { ImpostorRegistryUuid uuid{};std::uintptr_t lifetimeCookie=0; };
    std::array<Entry,16> mEntries{};
    std::array<Entry,impostorRegistryMaxEntries> mBillboards{};
    std::size_t mLimit=16,mCount=0,mBillboardCount=0;
    Id mLastFrame=0;
    ImpostorGeometryRouteScope mScope;
    ImpostorGeometryRouteStats mStats;
    ImpostorGeometryRouteStatus mStatus=ImpostorGeometryRouteStatus::Inactive;

    static bool validId(Id value) { return value && value!=invalidCompletion; }
    static bool usableScope(const ImpostorGeometryRouteScope& scope) {
        return validId(scope.frame) && validId(scope.backend) && scope.ownerCookie &&
            (scope.mainWorld || scope.shadow) && !scope.impostorSource &&
            !scope.reflection && !scope.cube && !scope.hud;
    }
    static bool eligible(const ImpostorGeometryRouteCandidate& c) {
        return c.naturalRankImpostor && c.visible && c.fullyLoaded && c.built && c.normalAppearance &&
            c.friendsAllowed && !c.self && !c.dummy && !c.ui && !c.control &&
            !c.muted && !c.rlv && !c.tooComplex && !c.tooSlow;
    }
    bool refuse(ImpostorGeometryRouteStatus status) { mStatus=status;return false; }
    bool matchesScope(const ImpostorGeometryRouteScope& current,const ImpostorRegistryUuid& uuid,
        std::uintptr_t lifetimeCookie) const {
        return mStatus==ImpostorGeometryRouteStatus::Ready && usableScope(current) && lifetimeCookie &&
            validImpostorRegistryUuid(uuid) && current.frame==mScope.frame && current.backend==mScope.backend &&
            current.ownerCookie==mScope.ownerCookie;
    }
public:
    static constexpr std::size_t maxGeometryAvatars=16,maxBillboardAvatars=impostorRegistryMaxEntries,maxCandidates=4096;
    explicit NativeImpostorGeometryRoute(std::size_t limit=maxGeometryAvatars) :mLimit(limit) {}
    NativeImpostorGeometryRoute(const NativeImpostorGeometryRoute&)=delete;
    NativeImpostorGeometryRoute& operator=(const NativeImpostorGeometryRoute&)=delete;
    NativeImpostorGeometryRoute(NativeImpostorGeometryRoute&&)=delete;
    NativeImpostorGeometryRoute& operator=(NativeImpostorGeometryRoute&&)=delete;

    bool valid() const { return mLimit && mLimit<=maxGeometryAvatars; }
    std::size_t size() const { return mCount; }
    std::size_t billboardSize() const { return mBillboardCount; }
    ImpostorGeometryRouteStatus status() const { return mStatus; }
    const ImpostorGeometryRouteStats& stats() const { return mStats; }
    const char* reason() const {
        switch(mStatus) {
        case ImpostorGeometryRouteStatus::Inactive:return "geometry-route-inactive";
        case ImpostorGeometryRouteStatus::Ready:return "ready";
        case ImpostorGeometryRouteStatus::InvalidConfig:return "geometry-route-invalid-capacity";
        case ImpostorGeometryRouteStatus::InvalidScope:return "geometry-route-not-owned-main-world-scope";
        case ImpostorGeometryRouteStatus::DiagnosticOwned:return "geometry-route-explicit-diagnostic-owned";
        case ImpostorGeometryRouteStatus::StaleFrame:return "geometry-route-frame-not-monotonic";
        case ImpostorGeometryRouteStatus::InvalidCandidate:return "geometry-route-invalid-avatar-observation";
        case ImpostorGeometryRouteStatus::DuplicateCandidate:return "geometry-route-duplicate-avatar-lifetime";
        case ImpostorGeometryRouteStatus::CapacityExceeded:return "geometry-route-avatar-capacity-exceeded";
        case ImpostorGeometryRouteStatus::GeometryUnsupported:return "geometry-route-unsupported-geometry-family";
        }
        return "geometry-route-invalid-status";
    }
    // Reset revokes every borrowed observation but never replenishes a frame
    // already admitted/refused. A second owner cannot rearm it in that frame.
    void reset() {
        mEntries={};mBillboards={};mCount=mBillboardCount=0;mScope={};mStats={};
        mStatus=ImpostorGeometryRouteStatus::Inactive;
    }

    bool arm(const ImpostorGeometryRouteScope& scope,bool requested,bool diagnosticOwned,
        const ImpostorGeometryRouteCandidate* candidates,std::size_t count)
    {
        reset();mStats.candidates=count;
        if(!requested) return false;
        if(!valid()) return refuse(ImpostorGeometryRouteStatus::InvalidConfig);
        if(!validId(scope.frame)) return refuse(ImpostorGeometryRouteStatus::InvalidScope);
        if(scope.frame<=mLastFrame) return refuse(ImpostorGeometryRouteStatus::StaleFrame);
        mLastFrame=scope.frame;
        if(diagnosticOwned) return refuse(ImpostorGeometryRouteStatus::DiagnosticOwned);
        if(!usableScope(scope) || !scope.mainWorld || scope.shadow)
            return refuse(ImpostorGeometryRouteStatus::InvalidScope);
        if(count>maxCandidates || (count&&!candidates)) {
            ++mStats.invalid;return refuse(ImpostorGeometryRouteStatus::InvalidCandidate);
        }
        // Allocation-free sort bounds duplicate validation to O(N log N), even
        // for many observations that require no ordinary-geometry promotion.
        std::array<ImpostorRegistryUuid,maxCandidates> keys{};
        for(std::size_t at=0;at<count;++at) {
            if(!validImpostorRegistryUuid(candidates[at].uuid) || !candidates[at].lifetimeCookie) {
                ++mStats.invalid;return refuse(ImpostorGeometryRouteStatus::InvalidCandidate);
            }
            keys[at]=candidates[at].uuid;
        }
        std::sort(keys.begin(),keys.begin()+count);
        for(std::size_t at=1;at<count;++at) if(keys[at-1]==keys[at]) {
            ++mStats.duplicates;return refuse(ImpostorGeometryRouteStatus::DuplicateCandidate);
        }
        std::array<Entry,maxGeometryAvatars> staged{};
        std::array<Entry,maxBillboardAvatars> billboards{};
        std::size_t needed=0,ready=0;
        for(std::size_t at=0;at<count;++at) {
            const auto& c=candidates[at];
            if(!eligible(c)) { ++mStats.excluded;continue; }
            ++mStats.eligible;
            if(c.sourceSupported && c.cacheReady) {
                ++mStats.billboards;
                if(ready<maxBillboardAvatars) billboards[ready]={c.uuid,c.lifetimeCookie};
                ++ready;continue;
            }
            mStats.sourceUnsupported+=!c.sourceSupported;
            mStats.cacheMissing+=!c.cacheReady;
            mStats.unsupportedGeometry+=!c.geometrySupported;
            if(needed<mLimit) staged[needed]={c.uuid,c.lifetimeCookie};
            ++needed;
        }
        if(mStats.unsupportedGeometry) return refuse(ImpostorGeometryRouteStatus::GeometryUnsupported);
        if(needed>mLimit || ready>maxBillboardAvatars) {
            mStats.capacity=(needed>mLimit?needed-mLimit:0)+(ready>maxBillboardAvatars?ready-maxBillboardAvatars:0);
            return refuse(ImpostorGeometryRouteStatus::CapacityExceeded);
        }
        mEntries=staged;mBillboards=billboards;mCount=needed;mBillboardCount=ready;mStats.selected=needed;mScope=scope;
        mStatus=ImpostorGeometryRouteStatus::Ready;return true;
    }
    bool selected(const ImpostorGeometryRouteScope& current,const ImpostorRegistryUuid& uuid,
        std::uintptr_t lifetimeCookie) const
    {
        if(!matchesScope(current,uuid,lifetimeCookie)) return false;
        for(std::size_t at=0;at<mCount;++at)
            if(mEntries[at].uuid==uuid && mEntries[at].lifetimeCookie==lifetimeCookie) return true;
        return false;
    }
    // A ready native image remains on the billboard path in this exact scene
    // frame. The caller can defer ordinary regeneration for only these entries,
    // retaining its dirty flag for the next frame. No source phase can hold it.
    bool billboard(const ImpostorGeometryRouteScope& current,const ImpostorRegistryUuid& uuid,
        std::uintptr_t lifetimeCookie) const
    {
        if(!matchesScope(current,uuid,lifetimeCookie)) return false;
        for(std::size_t at=0;at<mBillboardCount;++at)
            if(mBillboards[at].uuid==uuid && mBillboards[at].lifetimeCookie==lifetimeCookie) return true;
        return false;
    }
    bool forget(const ImpostorRegistryUuid& uuid,std::uintptr_t lifetimeCookie) {
        if(!lifetimeCookie || !validImpostorRegistryUuid(uuid)) return false;
        for(std::size_t at=0;at<mCount;++at) if(mEntries[at].uuid==uuid && mEntries[at].lifetimeCookie==lifetimeCookie) {
            for(std::size_t next=at+1;next<mCount;++next) mEntries[next-1]=mEntries[next];
            mEntries[--mCount]={};mStats.selected=mCount;return true;
        }
        for(std::size_t at=0;at<mBillboardCount;++at) if(mBillboards[at].uuid==uuid && mBillboards[at].lifetimeCookie==lifetimeCookie) {
            for(std::size_t next=at+1;next<mBillboardCount;++next) mBillboards[next-1]=mBillboards[next];
            mBillboards[--mBillboardCount]={};mStats.billboards=mBillboardCount;return true;
        }
        return false;
    }
};
}
