// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_frame.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace firedodo_native
{
using ImpostorRegistryUuid=std::array<std::uint8_t,16>;
inline constexpr std::size_t impostorRegistryMaxEntries=256;

inline bool validImpostorRegistryUuid(const ImpostorRegistryUuid& uuid)
{
    for(auto byte:uuid) if(byte) return true;
    return false;
}

struct ImpostorRegistryEntry
{
    ImpostorRegistryUuid uuid{};
    // Observation of an object's lifetime only; never a native resource ID.
    std::uintptr_t lifetimeCookie=0;
    Id avatar=0,resource=0,generation=0;
    bool valid() const {
        return validImpostorRegistryUuid(uuid) && lifetimeCookie && avatar && resource && generation &&
            avatar!=invalidCompletion && resource!=invalidCompletion && generation!=invalidCompletion;
    }
};

enum class ImpostorRegistryStatus
{
    Invalid, Full, Exhausted, Absent, StaleLifetime,
    Observed, Inserted, Replaced, Dirtied, Erased
};

struct ImpostorRegistryResult
{
    ImpostorRegistryStatus status=ImpostorRegistryStatus::Invalid;
    ImpostorRegistryEntry current,retired;
    bool hasRetired=false;
    bool accepted() const {
        return status==ImpostorRegistryStatus::Observed || status==ImpostorRegistryStatus::Inserted ||
            status==ImpostorRegistryStatus::Replaced || status==ImpostorRegistryStatus::Dirtied ||
            status==ImpostorRegistryStatus::Erased;
    }
};

struct ImpostorRegistryReset
{
    std::array<ImpostorRegistryEntry,impostorRegistryMaxEntries> retired{};
    std::size_t count=0;
};

// One viewer-owned registry survives cache/backend resets. Its serial stream
// never rewinds; backend epochs are a separate identity dimension. No hashes,
// pointers, GL handles, GPU work, heap allocations or clock values are used.
class NativeImpostorRegistry
{
    std::array<ImpostorRegistryEntry,impostorRegistryMaxEntries> mEntries{};
    std::size_t mLimit=0,mCount=0;
    Id mNextSerial=1;

    std::size_t slot(const ImpostorRegistryUuid& uuid) const {
        for(std::size_t i=0;i<mLimit;++i)
            if(mEntries[i].valid() && mEntries[i].uuid==uuid) return i;
        return mLimit;
    }
    bool reserve(unsigned count,Id& first) {
        if(!mNextSerial || mNextSerial==invalidCompletion || !count ||
            static_cast<Id>(count)>invalidCompletion-mNextSerial) return false;
        first=mNextSerial; mNextSerial+=count; return true;
    }
    static bool validObservation(const ImpostorRegistryUuid& uuid,std::uintptr_t cookie) {
        return validImpostorRegistryUuid(uuid) && cookie;
    }
public:
    // firstSerial permits carrying an existing monotonic stream into a newly
    // established owner, and bounded overflow tests. Never seed a replacement
    // owner with an ID already issued in its native identity domain.
    explicit NativeImpostorRegistry(std::size_t limit=impostorRegistryMaxEntries,Id firstSerial=1)
        :mLimit(limit && limit<=impostorRegistryMaxEntries?limit:0),mNextSerial(firstSerial) {}
    NativeImpostorRegistry(const NativeImpostorRegistry&)=delete;
    NativeImpostorRegistry& operator=(const NativeImpostorRegistry&)=delete;
    NativeImpostorRegistry(NativeImpostorRegistry&&)=delete;
    NativeImpostorRegistry& operator=(NativeImpostorRegistry&&)=delete;
    bool valid() const { return mLimit && mNextSerial; }
    std::size_t size() const { return mCount; }
    std::size_t limit() const { return mLimit; }

    ImpostorRegistryEntry find(const ImpostorRegistryUuid& uuid,std::uintptr_t cookie) const {
        if(!valid() || !validObservation(uuid,cookie)) return {};
        const auto index=slot(uuid);
        return index<mLimit && mEntries[index].lifetimeCookie==cookie?mEntries[index]:ImpostorRegistryEntry{};
    }
    ImpostorRegistryResult observe(const ImpostorRegistryUuid& uuid,std::uintptr_t cookie) {
        ImpostorRegistryResult result;
        if(!valid() || !validObservation(uuid,cookie)) return result;
        auto index=slot(uuid);
        if(index<mLimit && mEntries[index].lifetimeCookie==cookie) {
            result.status=ImpostorRegistryStatus::Observed; result.current=mEntries[index]; return result;
        }
        const bool replacing=index<mLimit;
        if(!replacing && mCount==mLimit) { result.status=ImpostorRegistryStatus::Full; return result; }
        Id first=0;
        if(!reserve(3,first)) { result.status=ImpostorRegistryStatus::Exhausted; return result; }
        if(replacing) { result.retired=mEntries[index]; result.hasRetired=true; }
        else {
            for(index=0;index<mLimit && mEntries[index].valid();++index) {}
            ++mCount;
        }
        mEntries[index]={uuid,cookie,first,first+1,first+2};
        result.status=replacing?ImpostorRegistryStatus::Replaced:ImpostorRegistryStatus::Inserted;
        result.current=mEntries[index]; return result;
    }
    ImpostorRegistryResult dirty(const ImpostorRegistryUuid& uuid,std::uintptr_t cookie) {
        ImpostorRegistryResult result;
        if(!valid() || !validObservation(uuid,cookie)) return result;
        const auto index=slot(uuid);
        if(index==mLimit) { result.status=ImpostorRegistryStatus::Absent; return result; }
        if(mEntries[index].lifetimeCookie!=cookie) { result.status=ImpostorRegistryStatus::StaleLifetime; return result; }
        Id generation=0;
        if(!reserve(1,generation)) { result.status=ImpostorRegistryStatus::Exhausted; return result; }
        result.retired=mEntries[index]; result.hasRetired=true;
        mEntries[index].generation=generation;
        result.status=ImpostorRegistryStatus::Dirtied; result.current=mEntries[index]; return result;
    }
    ImpostorRegistryResult erase(const ImpostorRegistryUuid& uuid,std::uintptr_t cookie) {
        ImpostorRegistryResult result;
        if(!valid() || !validObservation(uuid,cookie)) return result;
        const auto index=slot(uuid);
        if(index==mLimit) { result.status=ImpostorRegistryStatus::Absent; return result; }
        if(mEntries[index].lifetimeCookie!=cookie) { result.status=ImpostorRegistryStatus::StaleLifetime; return result; }
        result.retired=mEntries[index]; result.hasRetired=true;
        mEntries[index]={}; --mCount; result.status=ImpostorRegistryStatus::Erased; return result;
    }
    ImpostorRegistryReset reset() {
        ImpostorRegistryReset result;
        for(std::size_t i=0;i<mLimit;++i) if(mEntries[i].valid()) {
            result.retired[result.count++]=mEntries[i]; mEntries[i]={};
        }
        mCount=0; return result;
    }
};
}
