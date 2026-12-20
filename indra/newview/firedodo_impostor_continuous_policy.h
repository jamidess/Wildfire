// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_registry.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
struct ImpostorContinuousCandidate
{
    ImpostorRegistryUuid uuid{};
    std::uintptr_t lifetimeCookie=0;
    // These are observations, never instructions to classify an avatar, change
    // its stock dirty flag or widen the source whitelist. dirty means work is
    // needed: either the stock atlas is dirty or the native current image is
    // absent/not READY. The caller may perform a bounded ordinary source update
    // for that native miss while retaining natural OTHER classification.
    bool visible=true,natural=true,dirty=true,supported=true;
};

struct ImpostorContinuousConfig
{
    std::size_t maxTracked=impostorRegistryMaxEntries,maxSourcesPerFrame=1,maxPending=4;
    // Attempt spacing starts at selection, before any expensive source/shadow
    // preparation. An early exit before beginSource() must not refund it.
    std::uint64_t minFrameSpacing=2,failureCooldownFrames=30,minMillisecondsBetweenAttempts=100;
    bool valid() const {
        return maxTracked && maxTracked<=impostorRegistryMaxEntries && maxSourcesPerFrame &&
            maxSourcesPerFrame<=maxPending && maxPending<=maxTracked &&
            minFrameSpacing<=1000000 && failureCooldownFrames<=1000000 && minMillisecondsBetweenAttempts<=1000000;
    }
};

enum class ImpostorContinuousOutcome { Submitted,Rejected,Deferred };

struct ImpostorContinuousToken
{
    Id serial=0,frame=0,backend=0;
    ImpostorRegistryEntry entry;
    // Borrowed synchronous policy lifetime, not a native resource identity.
    std::uintptr_t policyCookie=0;
    bool valid() const {
        return serial && serial!=invalidCompletion && frame && frame!=invalidCompletion &&
            backend && backend!=invalidCompletion && entry.valid() && policyCookie;
    }
};

struct ImpostorContinuousStats
{
    std::size_t candidates=0,eligible=0,tracked=0,selected=0,attempted=0,submitted=0,rejected=0,deferred=0;
    std::size_t invalid=0,duplicates=0,replaced=0,capacityBlocked=0,cooldownBlocked=0;
    std::size_t pendingBlocked=0,spacingBlocked=0,timeBlocked=0,clockRegressed=0,exclusiveBlocked=0,abandoned=0,invalidated=0;
};

inline bool sameImpostorContinuousEntry(const ImpostorRegistryEntry& a,const ImpostorRegistryEntry& b)
{
    return a.uuid==b.uuid && a.lifetimeCookie==b.lifetimeCookie && a.avatar==b.avatar &&
        a.resource==b.resource && a.generation==b.generation;
}

// Admission and fairness only. The existing registry still issues identities;
// the existing native cache alone owns producers, fences, budgets and images.
// A complete candidate batch precedes the stock generation loop. Aging selected
// candidates (even if they never execute) prevents stable traversal order from
// starving later avatars. Nonempty selection charges global admission before
// source preparation; a missing callback cannot bypass the physical work cap.
// No GL source is forced and no dirty flag is changed.
class NativeImpostorContinuousPolicy
{
    struct Entry {
        ImpostorRegistryUuid uuid{};
        std::uintptr_t lifetimeCookie=0;
        Id seen=0,lastSelection=0,lastFailure=0;
        bool used=false,eligible=false,conflicted=false,selected=false,consumed=false,failed=false;
    };
    ImpostorContinuousConfig mConfig;
    std::array<Entry,impostorRegistryMaxEntries> mEntries{};
    std::size_t mCount=0;
    Id mFrame=0,mBackend=0,mNextToken=1,mSelectionSerial=0,mLastAdmission=0;
    Id mLastAdmissionMilliseconds=0,mClockHighWater=0;
    bool mEnabled=false,mHasLastAdmission=false,mHasAdmissionTime=false,mHasClock=false;
    ImpostorContinuousToken mActive;
    // Borrowed only until the synchronous source callback finishes. reset(),
    // forget(), endFrame() and the next prepareFrame() revoke this reference.
    const NativeImpostorRegistry* mActiveRegistry=nullptr;
    ImpostorContinuousStats mStats;

    static bool validId(Id value) { return value && value!=invalidCompletion; }
    std::size_t find(const ImpostorRegistryUuid& uuid) const {
        for(std::size_t at=0;at<mConfig.maxTracked;++at)
            if(mEntries[at].used && mEntries[at].uuid==uuid) return at;
        return mConfig.maxTracked;
    }
    void revokeActive() { mActive={};mActiveRegistry=nullptr; }
    void failActive() {
        if(!mActive.valid()) return;
        const auto at=find(mActive.entry.uuid);
        if(at<mConfig.maxTracked && mEntries[at].lifetimeCookie==mActive.entry.lifetimeCookie) {
            mEntries[at].failed=true;mEntries[at].lastFailure=mActive.frame;
        }
        revokeActive();
    }
    void clearEntries() {
        mEntries={};mCount=0;revokeActive();
    }
    static bool earlier(const Entry& a,const Entry& b) {
        return a.lastSelection<b.lastSelection || (a.lastSelection==b.lastSelection && a.uuid<b.uuid);
    }
    bool sameActive(const ImpostorContinuousToken& token) const {
        return token.valid() && mActive.valid() && token.policyCookie==reinterpret_cast<std::uintptr_t>(this) &&
            token.policyCookie==mActive.policyCookie && token.serial==mActive.serial &&
            token.frame==mActive.frame && token.backend==mActive.backend &&
            sameImpostorContinuousEntry(token.entry,mActive.entry);
    }
public:
    static constexpr std::size_t maxCandidates=4096;
    explicit NativeImpostorContinuousPolicy(ImpostorContinuousConfig config={}) :mConfig(config) {}
    NativeImpostorContinuousPolicy(const NativeImpostorContinuousPolicy&)=delete;
    NativeImpostorContinuousPolicy& operator=(const NativeImpostorContinuousPolicy&)=delete;
    NativeImpostorContinuousPolicy(NativeImpostorContinuousPolicy&&)=delete;
    NativeImpostorContinuousPolicy& operator=(NativeImpostorContinuousPolicy&&)=delete;
    bool valid() const { return mConfig.valid(); }
    std::size_t size() const { return mCount; }
    const ImpostorContinuousConfig& config() const { return mConfig; }
    const ImpostorContinuousStats& stats() const { return mStats; }
    bool hasActiveSource() const { return mActive.valid(); }
    ImpostorContinuousToken activeToken() const { return mActive; }

    // Reset never rewinds frame/token streams or the global admission clock.
    // Toggling or replacing a backend cannot replenish either source budget.
    void reset() { clearEntries();mEnabled=false;mBackend=0;mStats={}; }
    void endFrame() {
        if(mActive.valid()) { failActive();++mStats.abandoned; }
        for(auto& entry:mEntries) entry.selected=false;
    }
    bool forget(const ImpostorRegistryUuid& uuid,std::uintptr_t lifetime) {
        if(!valid() || !validImpostorRegistryUuid(uuid) || !lifetime) return false;
        const auto at=find(uuid);
        if(at==mConfig.maxTracked || mEntries[at].lifetimeCookie!=lifetime) return false;
        if(mActive.valid() && mActive.entry.uuid==uuid && mActive.entry.lifetimeCookie==lifetime) revokeActive();
        mEntries[at]={};--mCount;mStats.tracked=mCount;return true;
    }

    bool prepareFrame(Id frame,Id backend,bool enabled,bool exclusiveBlocked,std::size_t pending,
        const ImpostorContinuousCandidate* candidates,std::size_t count,Id nowMilliseconds=0)
    {
        mStats={};mStats.candidates=count;
        if(mActive.valid()) { failActive();++mStats.abandoned; }
        for(auto& entry:mEntries) { entry.eligible=false;entry.conflicted=false;entry.selected=false;entry.consumed=false; }
        if(!valid() || !validId(frame) || frame<=mFrame || count>maxCandidates || (count&&!candidates) ||
           (mConfig.minMillisecondsBetweenAttempts && nowMilliseconds==invalidCompletion)) {
            ++mStats.invalid;mStats.tracked=mCount;return false;
        }
        mFrame=frame;
        if(!enabled) { clearEntries();mEnabled=false;mBackend=0;return true; }
        if(!validId(backend)) { clearEntries();mEnabled=false;mBackend=0;++mStats.invalid;return false; }
        if(backend!=mBackend) clearEntries();
        mBackend=backend;mEnabled=true;
        const bool clockRegressed=mConfig.minMillisecondsBetweenAttempts && mHasClock && nowMilliseconds<mClockHighWater;
        if(mConfig.minMillisecondsBetweenAttempts && !clockRegressed) {
            mClockHighWater=nowMilliseconds;mHasClock=true;
        }
        for(std::size_t candidate=0;candidate<count;++candidate) {
            const auto& observed=candidates[candidate];
            if(!validImpostorRegistryUuid(observed.uuid) || !observed.lifetimeCookie) { ++mStats.invalid;continue; }
            auto at=find(observed.uuid);
            // A full UUID cannot have two observed incarnations in one batch.
            // Reject both duplicates, rather than let traversal pick authority.
            bool duplicate=false;
            for(std::size_t prior=0;prior<candidate;++prior) if(candidates[prior].uuid==observed.uuid) { duplicate=true;break; }
            if(duplicate) {
                ++mStats.duplicates;
                if(at<mConfig.maxTracked) { mEntries[at].eligible=false;mEntries[at].conflicted=true; }
                continue;
            }
            const bool eligible=observed.visible && observed.natural && observed.dirty && observed.supported;
            if(at==mConfig.maxTracked && !eligible) continue;
            if(at==mConfig.maxTracked) {
                for(at=0;at<mConfig.maxTracked && mEntries[at].used;++at) {}
                if(at==mConfig.maxTracked) {
                    for(std::size_t old=0;old<mConfig.maxTracked;++old)
                        if(mEntries[old].seen!=frame && (at==mConfig.maxTracked || mEntries[old].seen<mEntries[at].seen)) at=old;
                    if(at==mConfig.maxTracked) { ++mStats.capacityBlocked;continue; }
                } else ++mCount;
                mEntries[at]={};mEntries[at].used=true;mEntries[at].uuid=observed.uuid;
                mEntries[at].lifetimeCookie=observed.lifetimeCookie;
            } else if(mEntries[at].lifetimeCookie!=observed.lifetimeCookie) {
                mEntries[at]={};mEntries[at].used=true;mEntries[at].uuid=observed.uuid;
                mEntries[at].lifetimeCookie=observed.lifetimeCookie;++mStats.replaced;
            }
            mEntries[at].seen=frame;mEntries[at].eligible=eligible;
        }
        for(auto& entry:mEntries) if(entry.used && entry.eligible && !entry.conflicted && entry.seen==frame) {
            ++mStats.eligible;
            if(entry.failed && frame-entry.lastFailure<mConfig.failureCooldownFrames) {
                entry.eligible=false;++mStats.cooldownBlocked;
            }
        }
        mStats.tracked=mCount;
        if(clockRegressed) { mStats.clockRegressed=1;mStats.timeBlocked=1;return true; }
        if(exclusiveBlocked) { mStats.exclusiveBlocked=1;return true; }
        if(pending>=mConfig.maxPending) { mStats.pendingBlocked=1;return true; }
        if(mHasLastAdmission && frame-mLastAdmission<mConfig.minFrameSpacing) { mStats.spacingBlocked=1;return true; }
        if(mConfig.minMillisecondsBetweenAttempts && mHasAdmissionTime &&
           nowMilliseconds-mLastAdmissionMilliseconds<mConfig.minMillisecondsBetweenAttempts) { mStats.timeBlocked=1;return true; }
        const auto available=mConfig.maxPending-pending;
        const auto maximum=mConfig.maxSourcesPerFrame<available?mConfig.maxSourcesPerFrame:available;
        for(std::size_t selection=0;selection<maximum;++selection) {
            std::size_t best=mConfig.maxTracked;
            for(std::size_t at=0;at<mConfig.maxTracked;++at) {
                const auto& entry=mEntries[at];
                if(entry.used && entry.eligible && !entry.conflicted && !entry.selected && entry.seen==frame &&
                   (best==mConfig.maxTracked || earlier(entry,mEntries[best]))) best=at;
            }
            if(best==mConfig.maxTracked) break;
            if(mSelectionSerial==invalidCompletion-1) { ++mStats.invalid;break; }
            mEntries[best].selected=true;mEntries[best].lastSelection=++mSelectionSerial;++mStats.selected;
        }
        // A selected batch can cause shadow/source preparation before its
        // actual collector callback. Charge once now, including a batch whose
        // candidates all exit early; beginSource() never refills this budget.
        if(mStats.selected) {
            mLastAdmission=mFrame;mHasLastAdmission=true;
            mLastAdmissionMilliseconds=nowMilliseconds;mHasAdmissionTime=true;
        }
        return true;
    }
    bool selected(const ImpostorRegistryUuid& uuid,std::uintptr_t lifetime) const {
        if(!valid() || !mEnabled || !lifetime || !validImpostorRegistryUuid(uuid)) return false;
        const auto at=find(uuid);
        return at<mConfig.maxTracked && mEntries[at].lifetimeCookie==lifetime && mEntries[at].seen==mFrame &&
            mEntries[at].selected && !mEntries[at].consumed && !mEntries[at].conflicted;
    }
    ImpostorContinuousToken beginSource(const NativeImpostorRegistry& registry,const ImpostorRegistryEntry& current)
    {
        if(!current.valid() || !selected(current.uuid,current.lifetimeCookie) || mActive.valid() ||
           mStats.attempted>=mConfig.maxSourcesPerFrame || mNextToken==invalidCompletion ||
           !sameImpostorContinuousEntry(current,registry.find(current.uuid,current.lifetimeCookie))) return {};
        const auto at=find(current.uuid);
        mEntries[at].consumed=true;++mStats.attempted;
        mActive={mNextToken++,mFrame,mBackend,current,reinterpret_cast<std::uintptr_t>(this)};
        mActiveRegistry=&registry;return mActive;
    }
    bool finish(const ImpostorContinuousToken& token,ImpostorContinuousOutcome outcome)
    {
        if(!sameActive(token)) return false;
        if(!mEnabled || token.frame!=mFrame || token.backend!=mBackend || !mActiveRegistry ||
           !sameImpostorContinuousEntry(token.entry,mActiveRegistry->find(token.entry.uuid,token.entry.lifetimeCookie))) {
            failActive();++mStats.invalidated;return false;
        }
        const auto at=find(token.entry.uuid);
        if(at==mConfig.maxTracked || mEntries[at].lifetimeCookie!=token.entry.lifetimeCookie) {
            failActive();++mStats.invalidated;return false;
        }
        switch(outcome) {
        case ImpostorContinuousOutcome::Submitted:
            ++mStats.submitted;mEntries[at].failed=false;revokeActive();return true;
        case ImpostorContinuousOutcome::Rejected:
            ++mStats.rejected;failActive();return true;
        case ImpostorContinuousOutcome::Deferred:
            ++mStats.deferred;revokeActive();return true;
        }
        failActive();++mStats.invalidated;return false;
    }
};
}
