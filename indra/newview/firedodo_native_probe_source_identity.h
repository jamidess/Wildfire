// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Portable, value-only witnesses for actual manager source and UBO selection.
// No process address, transient influence row or cube slot is a source identity.
#pragma once

#include "firedodo_native_reflection_probe_update.h"
#include "firedodo_native_water_probe.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace firedodo_native
{
inline Id nextProbeSourceVersion()
{
    // This process-wide allocator survives manager cleanup and address reuse.
    // Exhaustion fails closed; it never wraps back to an earlier witness.
    static std::atomic<Id> version{0};
    Id current=version.load(std::memory_order_relaxed);
    while(current<invalidCompletion-1)
        if(version.compare_exchange_weak(current,current+1,std::memory_order_relaxed)) return current+1;
    return 0;
}

struct ProbeSourceProperties
{
    std::array<float,3> origin{};
    float radius=0,nearClip=0,ambiance=0;
    std::array<float,3> scale{};
    std::array<float,16> worldTransform{};
    std::array<std::uint8_t,16> objectId{};
    Id spatialGroup=0;
    std::uint32_t priority=0;
    bool manual=false,objectDead=false,box=false,drawable=false,dynamic=false;

    bool valid() const
    {
        if(!std::isfinite(radius) || radius<=0 || !std::isfinite(nearClip) || nearClip<=0 ||
            !std::isfinite(ambiance)) return false;
        for(float value:origin) if(!std::isfinite(value)) return false;
        for(float value:scale) if(!std::isfinite(value)) return false;
        for(float value:worldTransform) if(!std::isfinite(value)) return false;
        return !objectDead;
    }
    bool operator==(const ProbeSourceProperties& other) const
    {
        return origin==other.origin && radius==other.radius && nearClip==other.nearClip &&
            ambiance==other.ambiance && scale==other.scale && worldTransform==other.worldTransform &&
            objectId==other.objectId && spatialGroup==other.spatialGroup && priority==other.priority &&
            manual==other.manual && objectDead==other.objectDead && box==other.box &&
            drawable==other.drawable && dynamic==other.dynamic;
    }
};

struct ProbeSourceIdentity
{
    Id managerEpoch=0,sourceSerial=0,propertyRevision=0,slotRevision=0;
    std::int32_t cubeIndex=-1;
    bool valid() const
    {
        const Id values[]{managerEpoch,sourceSerial,propertyRevision,slotRevision};
        for(Id value:values) if(!value || value==invalidCompletion) return false;
        return cubeIndex>=0 && cubeIndex<258;
    }
    bool operator==(const ProbeSourceIdentity& other) const
    {
        return managerEpoch==other.managerEpoch && sourceSerial==other.sourceSerial &&
            propertyRevision==other.propertyRevision && slotRevision==other.slotRevision &&
            cubeIndex==other.cubeIndex;
    }
    bool operator!=(const ProbeSourceIdentity& other) const { return !(*this==other); }
};

class ProbeSourceIdentityState
{
    Id mSerial=nextProbeSourceVersion(),mPropertyRevision=0,mSlotRevision=0;
    std::int32_t mCubeIndex=-1;
    ProbeSourceProperties mProperties;
    bool mObserved=false;
public:
    ProbeSourceIdentityState()=default;
    ProbeSourceIdentityState(const ProbeSourceIdentityState&)=delete;
    ProbeSourceIdentityState& operator=(const ProbeSourceIdentityState&)=delete;
    Id sourceSerial() const { return mSerial; }
    void assignSlot(std::int32_t cubeIndex)
    {
        mCubeIndex=cubeIndex>=0 && cubeIndex<258?cubeIndex:-1;
        mSlotRevision=nextProbeSourceVersion();
    }
    void releaseSlot() { assignSlot(-1); }
    ProbeSourceIdentity observe(Id managerEpoch,const ProbeSourceProperties& properties)
    {
        if(!properties.valid()) { mObserved=false; mPropertyRevision=0; return {}; }
        if(!mObserved || !(properties==mProperties))
        {
            mProperties=properties; mPropertyRevision=nextProbeSourceVersion(); mObserved=true;
        }
        return {managerEpoch,mSerial,mPropertyRevision,mSlotRevision,mCubeIndex};
    }
};

struct ProbeSourceContext
{
    ProbeSourceIdentity identity;
    Id frame=0;
    ReflectionProbeSourcePhase phase=ReflectionProbeSourcePhase::Direct;
    std::uint32_t face=0,resolution=0;
    Extent sourceExtent;
    std::array<float,3> origin{};
    float nearClip=0,resetFade=0,baseAmbiance=0;
    bool defaultEnvironment=false;
    bool valid() const
    {
        if(!identity.valid() || !frame || frame==invalidCompletion || face>=6 ||
            (phase!=ReflectionProbeSourcePhase::Direct && phase!=ReflectionProbeSourcePhase::Bounce) ||
            resolution<64 || resolution>512 || (resolution&(resolution-1)) || !sourceExtent.valid() ||
            !std::isfinite(nearClip) || nearClip<=0 || !std::isfinite(resetFade) || resetFade<0 || resetFade>1 ||
            !std::isfinite(baseAmbiance) ||
            (defaultEnvironment?identity.cubeIndex!=0:identity.cubeIndex<=0)) return false;
        for(float value:origin) if(!std::isfinite(value)) return false;
        return true;
    }
    bool operator==(const ProbeSourceContext& other) const
    {
        return identity==other.identity && frame==other.frame && phase==other.phase && face==other.face &&
            resolution==other.resolution && sourceExtent.width==other.sourceExtent.width &&
            sourceExtent.height==other.sourceExtent.height && origin==other.origin && nearClip==other.nearClip &&
            resetFade==other.resetFade && baseAmbiance==other.baseAmbiance &&
            defaultEnvironment==other.defaultEnvironment;
    }
};

struct ProbeSourceSelectionObservation
{
    Id frame=0,revision=0,managerEpoch=0;
    ProbeSourceContext source;
    std::array<float,16> view{};
    WaterProbeVolumeSnapshot volume;
    std::vector<ProbeSourceIdentity> rows;

    bool valid() const
    {
        if(!frame || !revision || revision==invalidCompletion || !source.valid() || source.frame!=frame ||
            managerEpoch!=source.identity.managerEpoch || !volume.ready() || volume.frame()!=frame ||
            volume.revision()!=revision || rows.size()!=volume.influences().size() || rows.empty() ||
            rows[0].cubeIndex!=0) return false;
        for(float value:view) if(!std::isfinite(value)) return false;
        for(std::size_t index=0;index<rows.size();++index)
        {
            if(!rows[index].valid() || rows[index].managerEpoch!=managerEpoch ||
                rows[index].cubeIndex!=volume.influences()[index].index[0]) return false;
            if((rows[index].sourceSerial==source.identity.sourceSerial ||
                rows[index].cubeIndex==source.identity.cubeIndex) && rows[index]!=source.identity) return false;
            for(std::size_t prior=0;prior<index;++prior)
                if(rows[prior].sourceSerial==rows[index].sourceSerial ||
                    rows[prior].cubeIndex==rows[index].cubeIndex) return false;
        }
        return true;
    }
    bool matches(const ProbeSourceSelectionObservation& other) const
    {
        return valid() && other.valid() && frame==other.frame && revision==other.revision &&
            managerEpoch==other.managerEpoch && source==other.source && view==other.view &&
            rows==other.rows && volume.contentHash()==other.volume.contentHash();
    }
};
}
