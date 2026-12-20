// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Render-thread scheduling policy for the bounded native local-source owners.
// Counts are observations of actual owners/fences supplied by the caller;
// this policy never invents GPU completion or a completed probe publication.
#pragma once
#include "firedodo_native_probe_source_identity.h"
#include <array>
#include <cmath>
#include <cstddef>

namespace firedodo_native
{
class NativeLocalProbeSchedule
{
public:
    struct RejectionState
    {
        std::size_t consecutive=0;
        Id lastFrame=0;
        double cooldownUntil=-1.;
    };
private:
    std::array<ProbeSourceIdentity,8> mSources{};
    std::array<RejectionState,8> mRejections{};
    ProbeSourceIdentity mDefault{};
    RejectionState mDefaultRejection{};
    std::size_t mCount=0,mNext=0,mTotalRejections=0;
    Id mCapturedFrame=0;
    double mLastAction=-1.;

    RejectionState* findRejection(const ProbeSourceIdentity& source) noexcept
    {
        if(mDefault.valid() && mDefault==source)return &mDefaultRejection;
        for(std::size_t index=0;index<mCount;++index)
            if(mSources[index]==source)return &mRejections[index];
        return nullptr;
    }
    const RejectionState* findRejection(const ProbeSourceIdentity& source) const noexcept
    {
        if(mDefault.valid() && mDefault==source)return &mDefaultRejection;
        for(std::size_t index=0;index<mCount;++index)
            if(mSources[index]==source)return &mRejections[index];
        return nullptr;
    }
    static double rejectionBackoffSeconds(std::size_t consecutive) noexcept
    {
        if(!consecutive)return 0.;
        if(consecutive==1)return .5;
        if(consecutive==2)return 2.;
        if(consecutive==3)return 5.;
        return 15.;
    }
public:
    static constexpr std::size_t maxSources=8,maxQueuedFaces=1,maxNativeFlights=1;
    bool retainDefault(const ProbeSourceIdentity& source)
    {
        if(!source.valid() || source.cubeIndex!=0 ||
            (mCount && source.managerEpoch!=mSources[0].managerEpoch))return false;
        if(mDefault.valid())return mDefault==source;
        for(std::size_t index=0;index<mCount;++index)
            if(mSources[index].sourceSerial==source.sourceSerial)return false;
        // Keep the currently selected local participant stable when the
        // actual default source is discovered after local registration.
        if(mCount)++mNext;
        mDefault=source;return true;
    }
    bool retain(const ProbeSourceIdentity& source)
    {
        if(!source.valid() || source.cubeIndex<=0 || (mCount && source.managerEpoch!=mSources[0].managerEpoch) ||
            (mDefault.valid() && (source.managerEpoch!=mDefault.managerEpoch || source.sourceSerial==mDefault.sourceSerial)))return false;
        for(std::size_t index=0;index<mCount;++index)
        {
            const auto& prior=mSources[index];
            if(prior.sourceSerial==source.sourceSerial || prior.cubeIndex==source.cubeIndex)
                return prior==source;
        }
        if(mCount==maxSources)return false;
        mSources[mCount++]=source;return true;
    }
    std::size_t localSize() const {return mCount;}
    std::size_t size() const {return mCount+(mDefault.valid()?1u:0u);}
    const ProbeSourceIdentity* at(std::size_t index) const
    {
        if(mDefault.valid()){if(!index)return &mDefault;--index;}
        return index<mCount?&mSources[index]:nullptr;
    }
    const ProbeSourceIdentity* next() const {return at(mNext);}
    bool selected(const ProbeSourceIdentity& source) const
    {const auto* value=next();return value && *value==source;}
    bool preferDefault() noexcept
    {
        if(!mDefault.valid())return false;
        mNext=0;return true;
    }
    template<class Pred>
    bool preferWhere(double seconds,Pred&& predicate) noexcept
    {
        const auto total=size();
        if(!total)return false;
        const auto* current=next();
        if(current && cooldownExpired(*current,seconds) && predicate(*current))return true;
        if(mDefault.valid() && cooldownExpired(mDefault,seconds) && predicate(mDefault))
        {
            mNext=0;
            return true;
        }
        for(std::size_t offset=1;offset<=total;++offset)
        {
            const auto candidate=(mNext+offset)%total;
            const auto* target=at(candidate);
            if(target && cooldownExpired(*target,seconds) && predicate(*target))
            {
                mNext=candidate;
                return true;
            }
        }
        return false;
    }
    bool cooldownExpired(const ProbeSourceIdentity& source,double seconds) const noexcept
    {
        const auto* state=findRejection(source);
        if(!state)return false;
        if(state->cooldownUntil<0.)return true;
        return std::isfinite(seconds) && seconds>=state->cooldownUntil;
    }
    const RejectionState* rejectionState(const ProbeSourceIdentity& source) const noexcept
    {return findRejection(source);}
    std::size_t rejectedCount() const noexcept {return mTotalRejections;}
    void clearRejection(const ProbeSourceIdentity& source) noexcept
    {
        if(auto* state=findRejection(source))*state={};
    }
    bool advanceFromCooledDown(double seconds) noexcept
    {
        const auto total=size();
        if(total<=1)return false;
        const auto* current=next();
        if(!current || cooldownExpired(*current,seconds))return false;
        for(std::size_t offset=1;offset<total;++offset)
        {
            const auto candidate=(mNext+offset)%total;
            const auto* target=at(candidate);
            if(target && cooldownExpired(*target,seconds))
            {
                mNext=candidate;
                return true;
            }
        }
        return false;
    }
    bool rejectedAttempt(const ProbeSourceIdentity& source,Id frame,double seconds,bool canRotate=true) noexcept
    {
        auto* state=findRejection(source);
        if(!state)return false;
        ++state->consecutive;
        ++mTotalRejections;
        if(frame && frame!=invalidCompletion)state->lastFrame=frame;
        if(std::isfinite(seconds) && seconds>=0.)
        {
            state->cooldownUntil=seconds+rejectionBackoffSeconds(state->consecutive);
            action(seconds);
        }
        const auto total=size();
        if(canRotate && selected(source) && total>1)
        {
            std::size_t fallback=(mNext+1)%total;
            for(std::size_t offset=1;offset<total;++offset)
            {
                const auto candidate=(mNext+offset)%total;
                const auto* target=at(candidate);
                if(target && cooldownExpired(*target,seconds))
                {
                    fallback=candidate;
                    break;
                }
            }
            mNext=fallback;
        }
        return true;
    }
    bool completedCycle(const ProbeSourceIdentity& source)
    {
        if(!selected(source))return false;
        clearRejection(source);
        mNext=(mNext+1)%size();return true;
    }
    static bool sourceWorkAllowed(std::size_t queuedFaces,std::size_t nativeFlights)
    {return queuedFaces<=maxQueuedFaces && nativeFlights==0;}
    bool actionAllowed(Id frame,double seconds) const
    {
        return frame && frame!=invalidCompletion && frame!=mCapturedFrame && std::isfinite(seconds) && seconds>=0 &&
            (mLastAction<0 || seconds-mLastAction>=.25);
    }
    bool captureAllowed(const ProbeSourceIdentity& source,Id frame,double seconds,
        std::size_t queuedFaces,std::size_t nativeFlights) const
    {
        const auto* state=findRejection(source);
        if(!state || (state->lastFrame && frame==state->lastFrame) || !cooldownExpired(source,seconds))
            return false;
        return selected(source) && queuedFaces==0 && sourceWorkAllowed(queuedFaces,nativeFlights) &&
            actionAllowed(frame,seconds);
    }
    void action(double seconds)
    {if(std::isfinite(seconds) && seconds>=0 && (mLastAction<0 || seconds>=mLastAction))mLastAction=seconds;}
    void captured(Id frame,double seconds) {mCapturedFrame=frame;action(seconds);}
};
}
