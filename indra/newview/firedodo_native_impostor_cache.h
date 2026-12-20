// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
#pragma once

#include "firedodo_native_impostor_cache_policy.h"
#include "firedodo_native_impostor_atlas.h"
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace firedodo_native
{
enum class ImpostorCacheRequestDisposition { None, Submitted, SubmittedWithCompatibleImage };
struct ImpostorCacheRequestResult
{
    ImpostorCacheRequestDisposition disposition=ImpostorCacheRequestDisposition::None;
    Id dirtySerial=0;
};
struct ImpostorCacheStats
{
    std::size_t slots=0,residentImages=0,pendingProducers=0,uncertainProducers=0,lineages=0,avatars=0;
    std::uint64_t atlasBytes=0,pendingSourceBytes=0,ownedSourceBytes=0,pendingProbeBytes=0;
    std::size_t pendingShadowProducers=0;
    std::uint64_t pendingShadowSourceBytes=0,ownedShadowSourceBytes=0;
    std::uint64_t published=0,discarded=0,evicted=0;
    bool closed=false,poisoned=false;
};

// Single-threaded cache, permanently pinned to one native device, direct queue
// and backend epoch. Only NativeImpostorAtlas can generate a published image;
// there is no imported-image entry point. Invalidate immediately revokes stale
// acquisition and stale pending publication. A replacement can retain an old
// image for NEW acquisition only with an explicit exact compatibility stamp.
// Already copied image leases remain immutable and owned by their consumers.
//
// close() revokes new work and acquisition, polls without waiting, and retains
// every unretired producer. Its owner must survive E_PENDING or a failed submit.
// discardAfterBackendTeardown() is a caller assertion that this queue/backend
// can no longer access any resource; it is not permission inferred from timeout
// or a failed Signal. No destructor waits. Destroying an owner with pending or
// uncertain work violates that lifetime contract and deliberately safety-pins
// its entire State rather than prematurely releasing referenced resources.
class NativeImpostorCache
{
    template<class T> using Com=Microsoft::WRL::ComPtr<T>;
    struct Pending
    {
        NativeImpostorAtlas producer;
        ImpostorIdentity identity;
        ImpostorCacheReuseStamp stamp;
        Id dirtySerial=0,sourceFrame=0;
        // The full source-aware atlas charge includes retained orientation planes.
        // An uncertain submission keeps exactly this reservation until teardown.
        std::uint64_t atlasBytes=0,sourceBytes=0,shadowSourceBytes=0,probeBytes=0;
        bool uncertain=false;
    };
    struct Entry
    {
        ImpostorCacheLineage lineage;
        NativeImpostorAtlasImage image;
        ImpostorIdentity imageIdentity;
        ImpostorCacheReuseStamp imageStamp;
        std::unique_ptr<Pending> pending;
        std::uint64_t atlasBytes=0,sourceBytes=0,lastUse=0;
        bool eligible=false;
    };
    struct ResourceOwner { Id resource=0,avatar=0; };
    struct State
    {
        Com<ID3D12Device> device;
        Com<ID3D12CommandQueue> queue;
        Com<IUnknown> deviceIdentity,queueIdentity;
        Id backend=0;
        ImpostorCacheBudget budget;
        std::vector<Entry> entries;
        std::vector<ResourceOwner> resources;
        std::uint64_t tick=0,published=0,discarded=0,evicted=0;
        bool closed=false,poisoned=false;
        HRESULT failure=E_UNEXPECTED;
    };
    std::unique_ptr<State> m;
    bool mCreated=false;

    static void increment(std::uint64_t& value) {
        if(value!=(std::numeric_limits<std::uint64_t>::max)()) ++value;
    }
    Entry* find(Id avatar) {
        if(m) for(auto& entry:m->entries) if(entry.lineage.avatar()==avatar) return &entry;
        return nullptr;
    }
    const Entry* find(Id avatar) const {
        if(m) for(const auto& entry:m->entries) if(entry.lineage.avatar()==avatar) return &entry;
        return nullptr;
    }
    bool ownsResource(Id avatar,Id resource) const {
        for(const auto& owner:m->resources) if(owner.resource==resource) return owner.avatar==avatar;
        return false;
    }
    bool resourceAvailable(Id avatar,Id resource) const {
        for(const auto& owner:m->resources) if(owner.resource==resource) return owner.avatar==avatar;
        return m->resources.size()<m->budget.maxLineages;
    }
    void rememberResource(Id avatar,Id resource) {
        if(!ownsResource(avatar,resource)) m->resources.push_back({resource,avatar});
    }
    void touch(Entry& entry) {
        // Rebase on the otherwise unreachable wrap boundary while retaining
        // relative LRU order; no allocation or fence operation is involved.
        if(m->tick==(std::numeric_limits<std::uint64_t>::max)()) {
            for(auto& value:m->entries) value.lastUse>>=1;
            m->tick>>=1;
        }
        entry.lastUse=++m->tick;
    }
    static void dropImage(Entry& entry) {
        entry.image={}; entry.imageIdentity={}; entry.imageStamp={};
        entry.atlasBytes=entry.sourceBytes=0; entry.eligible=false;
    }
    bool hasPending() const {
        if(m) for(const auto& entry:m->entries) if(entry.pending) return true;
        return false;
    }
    HRESULT open() const {
        if(!m || m->closed) return E_UNEXPECTED;
        return m->poisoned?m->failure:S_OK;
    }
    static bool fits(std::uint64_t used,std::uint64_t added,std::uint64_t limit) {
        return fitsImpostorCacheBytes(used,added,limit);
    }
    bool room(const Entry& target,std::uint64_t atlasBytes,std::uint64_t sourceBytes,std::uint64_t shadowSourceBytes) const {
        const auto current=stats();
        const bool newSlot=!target.atlasBytes && !target.pending;
        return (!newSlot || current.slots<m->budget.maxEntries) &&
            current.pendingProducers<m->budget.maxPending &&
            (!shadowSourceBytes || current.pendingShadowProducers<m->budget.maxPendingShadowProducers) &&
            fits(current.pendingShadowSourceBytes,shadowSourceBytes,m->budget.maxPendingShadowSourceBytes) &&
            fits(current.atlasBytes,atlasBytes,m->budget.maxAtlasBytes) &&
            fits(current.pendingSourceBytes,sourceBytes,m->budget.maxPendingSourceBytes) &&
            fits(current.ownedSourceBytes,sourceBytes,m->budget.maxOwnedSourceBytes);
    }
    bool makeRoom(Entry& target,std::uint64_t atlasBytes,std::uint64_t sourceBytes,std::uint64_t shadowSourceBytes,bool keepCompatible) {
        auto minimum=stats();
        for(const auto& entry:m->entries) {
            if(entry.pending || !entry.atlasBytes || (&entry==&target && keepCompatible)) continue;
            --minimum.slots; minimum.atlasBytes-=entry.atlasBytes; minimum.ownedSourceBytes-=entry.sourceBytes;
        }
        const bool newSlot=!(target.atlasBytes && keepCompatible);
        if((newSlot && minimum.slots>=m->budget.maxEntries) ||
           !fits(minimum.atlasBytes,atlasBytes,m->budget.maxAtlasBytes) ||
           !fits(minimum.ownedSourceBytes,sourceBytes,m->budget.maxOwnedSourceBytes)) return false;
        while(!room(target,atlasBytes,sourceBytes,shadowSourceBytes)) {
            // Pending/uncertain owners are never evicted. Every image here is
            // already producer-retired. External leases survive this release.
            Entry* oldest=nullptr;
            for(auto& entry:m->entries) {
                if(entry.pending || !entry.atlasBytes || (&entry==&target && keepCompatible)) continue;
                if(!oldest || entry.lastUse<oldest->lastUse) oldest=&entry;
            }
            if(!oldest) return false;
            dropImage(*oldest); increment(m->evicted);
        }
        return true;
    }
    HRESULT admission(Id avatar,Id resource,const ImpostorCacheReuseStamp& stamp) const {
        if(!validImpostorCacheId(avatar) || !validImpostorCacheId(resource) || !stamp.valid()) return E_INVALIDARG;
        const auto* entry=find(avatar);
        if(entry && !entry->lineage.canInvalidate(resource,stamp)) return E_INVALIDARG;
        for(const auto& owner:m->resources)
            if(owner.resource==resource && owner.avatar!=avatar) return E_INVALIDARG;
        if(!resourceAvailable(avatar,resource)) return E_OUTOFMEMORY;
        if(!entry && m->entries.size()>=m->budget.maxLineages) return E_OUTOFMEMORY;
        return S_OK;
    }
    Entry& dirty(Id avatar,Id resource,const ImpostorCacheReuseStamp& stamp) {
        Entry* entry=find(avatar);
        if(!entry) {
            m->entries.emplace_back(); entry=&m->entries.back();
            entry->lineage.initialize(avatar,resource,m->backend,stamp);
        } else entry->lineage.invalidate(resource,stamp);
        rememberResource(avatar,resource);
        entry->eligible=false; return *entry;
    }
public:
    static bool sameD3D12Device(ID3D12Device* a,ID3D12Device* b)
    {
        if(!a || !b) return false;
        if(a==b) return true;
        Com<IUnknown> unkA,unkB;
        if(SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) &&
           SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) &&
           unkA.Get()==unkB.Get()) return true;
        if(FAILED(a->GetDeviceRemovedReason()) || FAILED(b->GetDeviceRemovedReason())) return false;
        const LUID luidA=a->GetAdapterLuid();
        const LUID luidB=b->GetAdapterLuid();
        return luidA.LowPart==luidB.LowPart && luidA.HighPart==luidB.HighPart;
    }
    NativeImpostorCache()=default;
    NativeImpostorCache(const NativeImpostorCache&)=delete;
    NativeImpostorCache& operator=(const NativeImpostorCache&)=delete;
    ~NativeImpostorCache() {
        if(hasPending()) {
            // Intentional exceptional pin. The bridge normally keeps this
            // owner until close succeeds, or invokes explicit backend teardown.
            (void)m.release();
        }
    }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* queue,Id backend,
        const ImpostorCacheBudget& budget=ImpostorCacheBudget{},std::string* diagnostic=nullptr)
    {
        if(diagnostic) diagnostic->clear();
        if(mCreated || m) return E_UNEXPECTED;
        if(!device || !queue || !validImpostorCacheId(backend) || !budget.valid() ||
           queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return E_INVALIDARG;
        try {
            auto candidate=std::make_unique<State>();
            Com<ID3D12Device> queueDevice;
            HRESULT hr=device->QueryInterface(IID_PPV_ARGS(&candidate->deviceIdentity)); if(FAILED(hr)) return hr;
            hr=queue->QueryInterface(IID_PPV_ARGS(&candidate->queueIdentity)); if(FAILED(hr)) return hr;
            hr=queue->GetDevice(IID_PPV_ARGS(&queueDevice)); if(FAILED(hr)) return hr;
            if(!sameD3D12Device(device,queueDevice.Get())) return E_INVALIDARG;
            candidate->device=device; candidate->queue=queue; candidate->backend=backend; candidate->budget=budget;
            // All bookkeeping allocation precedes any producer submission.
            // Tombstones never grow beyond this fixed configured reservation.
            candidate->entries.reserve(budget.maxLineages); candidate->resources.reserve(budget.maxLineages);
            m=std::move(candidate); mCreated=true; return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    Id backend() const { return m?m->backend:0; }
    bool matchesDevice(ID3D12Device* device) const {
        return m && device && sameD3D12Device(m->device.Get(),device);
    }
    bool matchesQueue(ID3D12CommandQueue* queue) const {
        Com<IUnknown> identity;
        return m && queue && SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&identity))) &&
            identity.Get()==m->queueIdentity.Get();
    }
    HRESULT invalidate(Id avatar,Id resource,const ImpostorCacheReuseStamp& desired)
    {
        const HRESULT hr=open(); if(FAILED(hr)) return hr;
        const HRESULT admitted=admission(avatar,resource,desired); if(FAILED(admitted)) return admitted;
        // Even an equal stamp explicitly dirties the pending revision. It must
        // not publish just because its older content happened to compare equal.
        dirty(avatar,resource,desired); return S_OK;
    }
    HRESULT request(const ImpostorGenerationSource& source,const ImpostorCacheReuseStamp& desired,
        const ImpostorCacheReuseStamp* compatibleReuse=nullptr,ImpostorCacheRequestResult* result=nullptr,
        std::string* diagnostic=nullptr)
    {
        if(result) *result={};
        if(diagnostic) diagnostic->clear();
        HRESULT hr=open(); if(FAILED(hr)) return hr;
        const auto& identity=source.identity;
        // All malformed-source, backend and lineage checks occur before GPU
        // allocation, dirty mutation or eviction of a retired cache image.
        if(!source.valid() || (source.sourceAvatar().ready() &&
            !AvatarGraphicsPipeline::validStates(source.sourceAvatar())) ||
           identity.backend!=m->backend || !desired.valid() ||
           (compatibleReuse && (!compatibleReuse->valid() || *compatibleReuse!=desired))) return E_INVALIDARG;
        hr=admission(identity.avatar,identity.resource,desired); if(FAILED(hr)) return hr;
        auto* existing=find(identity.avatar);
        if(existing && identity.generation<=existing->lineage.generation()) return E_INVALIDARG;
        const bool compatible=compatibleReuse && existing && existing->image.valid() &&
            existing->imageIdentity.resource==identity.resource && existing->imageStamp==*compatibleReuse;
        // An explicit compatibility assertion must name an actual retained
        // publication; a future stamp cannot authorize arbitrary old pixels.
        if(compatibleReuse && !compatible) return E_INVALIDARG;
        if(existing && existing->pending) {
            // A newer desired input cannot leave the busy producer eligible
            // to publish its obsolete revision. Equal desired input simply
            // reports busy; explicit invalidate can dirty even an equal stamp.
            if(existing->lineage.resource()!=identity.resource || existing->lineage.desired()!=desired)
                dirty(identity.avatar,identity.resource,desired);
            return E_PENDING;
        }
        std::uint64_t atlasBytes=0,sourceBytes=0,shadowSourceBytes=0,probeBytes=0;
        if(!impostorCacheSourceAtlasBytes(source,atlasBytes) ||
           !impostorCacheSourceBytes(source,sourceBytes) ||
           !impostorCacheShadowSourceBytes(source,shadowSourceBytes)) return E_INVALIDARG;
        if(const auto* completed=impostorCompletedSourceBinding(source))
            if(!completed->completedResolution() || !impostorCompletedProbePackedBytes(
                *completed->completedResolution(),probeBytes))return E_INVALIDARG;
        try {
            auto pending=std::make_unique<Pending>();
            pending->identity=identity; pending->stamp=desired;
            pending->sourceFrame=source.sourceFrame();
            pending->atlasBytes=atlasBytes; pending->sourceBytes=sourceBytes;
            pending->shadowSourceBytes=shadowSourceBytes;pending->probeBytes=probeBytes;
            Entry& entry=dirty(identity.avatar,identity.resource,desired);
            // Accepted desired input immediately revokes stale acquisition,
            // including on a later budget/create/record failure.
            entry.eligible=compatible;
            const auto current=stats();
            // Retired-image eviction cannot reduce these pending-only bounds
            // or fit an individually oversized packet. Refuse without losing
            // other avatars' retired publications in a futile eviction loop.
            if(current.pendingProducers>=m->budget.maxPending ||
               !fits(current.pendingProbeBytes,probeBytes,m->budget.maxPendingProbeBytes) ||
               !fits(current.pendingSourceBytes,sourceBytes,m->budget.maxPendingSourceBytes) ||
               (shadowSourceBytes && current.pendingShadowProducers>=m->budget.maxPendingShadowProducers) ||
               !fits(current.pendingShadowSourceBytes,shadowSourceBytes,m->budget.maxPendingShadowSourceBytes) ||
               atlasBytes>m->budget.maxAtlasBytes || sourceBytes>m->budget.maxOwnedSourceBytes) return E_OUTOFMEMORY;
            if(!makeRoom(entry,atlasBytes,sourceBytes,shadowSourceBytes,compatible)) return E_OUTOFMEMORY;
            hr=pending->producer.create(m->device.Get(),m->queue.Get(),source,diagnostic); if(FAILED(hr)) return hr;
            hr=pending->producer.record(); if(FAILED(hr)) return hr;
            pending->dirtySerial=entry.lineage.dirtySerial();
            // Reserve the identity before Execute/Signal. Even a failed submit
            // may have executed commands, so this generation is never reusable.
            if(!entry.lineage.acceptSubmitted(identity,desired)) return E_UNEXPECTED;
            entry.pending=std::move(pending);
            hr=entry.pending->producer.submit();
            if(FAILED(hr)) {
                entry.pending->uncertain=true; entry.eligible=false;
                m->poisoned=true; m->failure=hr; return hr;
            }
            touch(entry);
            if(result) {
                result->dirtySerial=entry.pending->dirtySerial;
                result->disposition=compatible?ImpostorCacheRequestDisposition::SubmittedWithCompatibleImage:
                    ImpostorCacheRequestDisposition::Submitted;
            }
            return S_OK;
        }
        catch(const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch(...) { return E_FAIL; }
    }
    // Inspect an accepted source without polling a fence, allocating, touching
    // LRU state or authorizing stale publication. The source frame was observed
    // from the exact immutable packet, never inferred from elapsed frames.
    bool pendingSource(const ImpostorIdentity& identity,const ImpostorCacheReuseStamp& stamp,
        Id* sourceFrame=nullptr) const
    {
        if(sourceFrame) *sourceFrame=0;
        if(!m || m->closed || m->poisoned || !identity.valid() || identity.backend!=m->backend || !stamp.valid()) return false;
        const auto* entry=find(identity.avatar);
        if(!entry || !entry->pending) return false;
        const auto& work=*entry->pending;
        if(work.uncertain || !sameImpostorIdentity(identity,work.identity) || stamp!=work.stamp ||
           !validImpostorCacheId(work.sourceFrame) ||
           !entry->lineage.publishable(work.identity,work.stamp,work.dirtySerial)) return false;
        if(sourceFrame) *sourceFrame=work.sourceFrame;
        return true;
    }
    HRESULT poll(std::size_t* published=nullptr,std::size_t* discarded=nullptr)
    {
        if(published) *published=0;
        if(discarded) *discarded=0;
        if(!m) return E_UNEXPECTED;
        bool pending=false;
        for(auto& entry:m->entries) if(entry.pending) {
            auto& work=*entry.pending;
            if(work.uncertain) continue;
            const HRESULT hr=work.producer.ready();
            if(hr==E_PENDING) { pending=true; continue; }
            if(FAILED(hr)) {
                work.uncertain=true; m->poisoned=true; m->failure=hr; entry.eligible=false; continue;
            }
            const auto image=work.producer.image();
            if(!image.valid() || !sameImpostorIdentity(image.identity(),work.identity) ||
               !image.matchesDevice(m->device.Get())) {
                work.uncertain=true; m->poisoned=true; m->failure=E_UNEXPECTED; entry.eligible=false; continue;
            }
            if(!m->closed && !m->poisoned && entry.lineage.publishable(work.identity,work.stamp,work.dirtySerial)) {
                entry.image=image; entry.imageIdentity=work.identity; entry.imageStamp=work.stamp;
                // ready() retired the authoritative atlas fence and released
                // source shadow maps/recorders/lease. Resident image ownership
                // keeps the ordinary avatar and full source-aware atlas reservations,
                // including any private orientation planes, never transient B.
                entry.atlasBytes=work.atlasBytes; entry.sourceBytes=work.sourceBytes;
                entry.eligible=true; touch(entry); increment(m->published);
                if(published) ++*published;
            } else {
                increment(m->discarded); if(discarded) ++*discarded;
            }
            // Both successful and stale producers release only after the
            // authoritative atlas fence has retired. Published leases copy it.
            entry.pending.reset();
        }
        if(m->poisoned) return m->failure;
        return pending?E_PENDING:S_OK;
    }
    HRESULT acquire(Id avatar,Id resource,const ImpostorCacheReuseStamp& stamp,NativeImpostorAtlasImage& image)
    {
        image={}; const HRESULT hr=open(); if(FAILED(hr)) return hr;
        if(!validImpostorCacheId(avatar) || !validImpostorCacheId(resource) || !stamp.valid()) return E_INVALIDARG;
        auto* entry=find(avatar);
        if(!entry || !entry->eligible || entry->lineage.resource()!=resource || entry->lineage.desired()!=stamp ||
           entry->imageStamp!=stamp || entry->imageIdentity.avatar!=avatar || entry->imageIdentity.resource!=resource ||
           entry->imageIdentity.backend!=m->backend || !entry->image.valid()) return S_FALSE;
        image=entry->image; touch(*entry); return S_OK;
    }
    ImpostorCacheStats stats() const
    {
        ImpostorCacheStats result;
        if(!m) { result.closed=mCreated; return result; }
        result.closed=m->closed; result.poisoned=m->poisoned;
        result.lineages=m->resources.size(); result.avatars=m->entries.size();
        result.published=m->published; result.discarded=m->discarded; result.evicted=m->evicted;
        for(const auto& entry:m->entries) {
            // Charges follow owned references, including an invalidated image
            // that has not yet been evicted and every unretired replacement.
            const bool resident=entry.atlasBytes!=0;
            result.residentImages+=resident;
            result.slots+=resident || bool(entry.pending);
            result.atlasBytes+=entry.atlasBytes; result.ownedSourceBytes+=entry.sourceBytes;
            if(entry.pending) {
                ++result.pendingProducers; result.uncertainProducers+=entry.pending->uncertain;
                result.atlasBytes+=entry.pending->atlasBytes;
                result.pendingSourceBytes+=entry.pending->sourceBytes;
                result.pendingProbeBytes+=entry.pending->probeBytes;
                result.ownedSourceBytes+=entry.pending->sourceBytes;
                if(entry.pending->shadowSourceBytes) ++result.pendingShadowProducers;
                result.pendingShadowSourceBytes+=entry.pending->shadowSourceBytes;
                result.ownedShadowSourceBytes+=entry.pending->shadowSourceBytes;
            }
        }
        return result;
    }
    HRESULT close()
    {
        if(!m) return E_UNEXPECTED;
        m->closed=true;
        for(auto& entry:m->entries) dropImage(entry);
        return poll();
    }
    void discardAfterBackendTeardown()
    {
        // Explicit external proof of backend destruction is mandatory. Never
        // call this merely because close returned E_PENDING or Signal failed.
        m.reset();
    }
};
}
