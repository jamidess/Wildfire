// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Render-owner service for two diagnostic packet families, not a world cache.
#pragma once
#include "firedodo_native_grass.h"
#include "firedodo_native_geometry_cache.h"
#include "firedodo_native_geometry_frame_budget.h"
#include <array>
#include <memory>

namespace firedodo_native
{
enum class GrassGeometryFamily { Simple, Grass };
enum class GrassGeometryProgressMode { LegacySelfPump, CallerFrameBudget };
enum class GrassGeometryCacheCheck { Ready, PendingCopy, Busy, Protected, Invalid, Stale, Closing, Poison, AllocationFailure };
struct GrassGeometryCacheTelemetry
{
    NativeGeometryCacheTelemetry cache{};
    std::uint64_t acceptedPackets=0,reusedPackets=0,updatedPackets=0;
    std::size_t activePackets=0,bindingBorrows=0;
    GrassGeometryCacheCheck lastCheck=GrassGeometryCacheCheck::Ready;
    GeometryCacheCheck lastCacheCheck=GeometryCacheCheck::Ready;
    HRESULT lastError=S_OK;
    bool created=false,closing=false,poisoned=false;
    bool frameDriven=false;
    std::uint32_t lastFrame=0;
    std::uint64_t framePumps=0,duplicateFramePolls=0,staleFramePolls=0;
    NativeGeometryCachePumpReceipt lastFrameWork{};
};
class GrassGeometryCopyPacket;
class GrassGeometryCache
{
    friend class GrassGeometryCopyPacket;
    struct Family
    {
        GeometryCacheHandle handle{};
        std::uint64_t revision=0,serial=0;
        bool active=false;
    };
    struct Ticket
    {
        std::size_t family=2;
        std::uint64_t serial=0,revision=0;
        GeometryCacheHandle handle{};
    };
    struct State
    {
        // Cache destruction is first: its existing destructor quarantines an
        // unclosed physical queue before these duplicate COM refs can drop.
        Microsoft::WRL::ComPtr<IUnknown> queueIdentity;
        Microsoft::WRL::ComPtr<ID3D12Fence> consumerFence;
        TimelineKey consumer{};
        std::array<Family,2> families{};
        GrassGeometryCacheTelemetry stats{};
        NativeGeometryCache cache;
        GeometryFrameBudget frameBudget;
        GrassGeometryProgressMode progressMode=GrassGeometryProgressMode::LegacySelfPump;
        bool created=false,closing=false;
    };
    using Context=std::shared_ptr<State>;
    Context m;
    bool mAttempted=false;

    static HRESULT report(State& state,GrassGeometryCacheCheck check,HRESULT hr,
        GeometryCacheCheck cacheCheck=GeometryCacheCheck::Ready) noexcept
    { state.stats.lastCheck=check;state.stats.lastError=hr;state.stats.lastCacheCheck=cacheCheck;return hr; }
    static bool valid(const Context& state,const Ticket& ticket) noexcept
    {
        if(!state || !state->created || ticket.family>=state->families.size())return false;
        const auto& family=state->families[ticket.family];
        return family.active && family.serial==ticket.serial && family.revision==ticket.revision && family.handle==ticket.handle;
    }
    static HRESULT admission(State& state) noexcept
    {
        if(!state.created)return report(state,GrassGeometryCacheCheck::Invalid,E_UNEXPECTED);
        const auto failure=state.cache.failureReason();
        if(FAILED(failure))return report(state,GrassGeometryCacheCheck::Poison,failure,GeometryCacheCheck::Poison);
        if(state.closing)return report(state,GrassGeometryCacheCheck::Closing,E_ABORT,GeometryCacheCheck::Closing);
        return S_OK;
    }
    static HRESULT cacheResult(State& state,GeometryCacheCheck check) noexcept
    {
        switch(check)
        {
        case GeometryCacheCheck::Ready:case GeometryCacheCheck::Accepted:case GeometryCacheCheck::Unchanged:
            return report(state,GrassGeometryCacheCheck::Ready,S_OK,check);
        case GeometryCacheCheck::PendingCopy:case GeometryCacheCheck::UploadFull:case GeometryCacheCheck::ResidentBudget:
        case GeometryCacheCheck::JobsFull:case GeometryCacheCheck::VersionsFull:case GeometryCacheCheck::CpuBudget:
        case GeometryCacheCheck::IdentityCapacity:case GeometryCacheCheck::Protected:case GeometryCacheCheck::FrameBudget:
            return report(state,GrassGeometryCacheCheck::Protected,E_PENDING,check);
        case GeometryCacheCheck::Closing:return report(state,GrassGeometryCacheCheck::Closing,E_ABORT,check);
        case GeometryCacheCheck::Poison:return report(state,GrassGeometryCacheCheck::Poison,state.cache.failureReason(),check);
        case GeometryCacheCheck::AllocationFailure:return report(state,GrassGeometryCacheCheck::AllocationFailure,E_OUTOFMEMORY,check);
        case GeometryCacheCheck::Stale:case GeometryCacheCheck::Removed:case GeometryCacheCheck::Evicted:
            return report(state,GrassGeometryCacheCheck::Stale,E_INVALIDARG,check);
        default:return report(state,GrassGeometryCacheCheck::Invalid,E_INVALIDARG,check);
        }
    }
    HRESULT accept(const GeometrySnapshot& geometry,GrassGeometryFamily family,Context& context,Ticket& ticket) noexcept
    {
        context.reset();ticket={};if(!m)return E_UNEXPECTED;
        auto& state=*m;auto hr=admission(state);if(hr!=S_OK)return hr;
        const auto index=static_cast<std::size_t>(family);
        if(index>=state.families.size() || !geometry.ready())return report(state,GrassGeometryCacheCheck::Invalid,E_INVALIDARG);
        auto& entry=state.families[index];
        if(entry.active)return report(state,GrassGeometryCacheCheck::Busy,HRESULT_FROM_WIN32(ERROR_BUSY));
        if(entry.serial>=geometryCacheInvalid-1)return report(state,GrassGeometryCacheCheck::Protected,E_FAIL);
        if(!entry.handle.valid())
        {
            const auto registered=state.cache.registerResource(index+1,entry.handle);
            if(registered!=GeometryCacheCheck::Ready && registered!=GeometryCacheCheck::Unchanged)return cacheResult(state,registered);
        }
        auto revision=entry.revision?entry.revision:1;
        const auto source=[&](std::uint64_t value) { return GeometrySnapshotSource{index+1,value,geometry.vertexData(),
            geometry.vertexBytes(),geometry.vertexStride(),geometry.indexData(),geometry.indexCount()}; };
        auto check=state.cache.update(entry.handle,source(revision));
        if(check==GeometryCacheCheck::RevisionConflict)
        {
            if(revision>=geometryCacheInvalid-1)return report(state,GrassGeometryCacheCheck::Protected,E_FAIL,check);
            check=state.cache.update(entry.handle,source(++revision));
        }
        if(check!=GeometryCacheCheck::Accepted && check!=GeometryCacheCheck::Unchanged)return cacheResult(state,check);
        entry.revision=revision;++entry.serial;entry.active=true;
        ++state.stats.acceptedPackets;
        if(check==GeometryCacheCheck::Unchanged)++state.stats.reusedPackets;else ++state.stats.updatedPackets;
        context=m;ticket={index,entry.serial,revision,entry.handle};return cacheResult(state,check);
    }
    static HRESULT pin(const Context& state,const Ticket& ticket,NativeGeometryCacheLease& hold,
        NativeGeometryCopyView& output) noexcept
    {
        output={};if(!valid(state,ticket))return E_INVALIDARG;
        const auto allowed=admission(*state);if(allowed!=S_OK)return allowed;
        // A held version still needs current fence-health evidence. In
        // particular, cached Ready must not hide actual device removal.
        NativeGeometryCachePumpReceipt passive;
        const auto pumped=state->progressMode==GrassGeometryProgressMode::CallerFrameBudget?
            state->cache.pumpBounded(0,0,passive):state->cache.pump(1);
        const auto progress=cacheResult(*state,pumped);
        if(FAILED(progress) && progress!=E_PENDING)return progress;
        if(hold.geometry.valid())
        {
            // The active packet excludes replacement of this family. The pin
            // also protects the exact version while renderer bindings are idle.
            NativeGeometryCacheView view;
            const auto check=state->cache.exact(ticket.handle,ticket.revision,view);
            if(check!=GeometryCacheCheck::Ready)return cacheResult(*state,check);
            output=view.geometry;return S_OK;
        }
        NativeGeometryCacheView view;
        const auto check=state->cache.exact(ticket.handle,ticket.revision,view);
        if(check!=GeometryCacheCheck::Ready)return cacheResult(*state,check);
        const auto acquired=state->cache.acquire(view,state->consumer,hold,output);
        return acquired==S_FALSE?E_PENDING:acquired;
    }
    static HRESULT acquire(const Context& state,const Ticket& ticket,NativeGeometryCopyLease& lease,
        NativeGeometryCopyView& output) noexcept
    {
        lease={};output={};if(!valid(state,ticket))return E_INVALIDARG;
        const auto allowed=admission(*state);if(allowed!=S_OK)return allowed;
        NativeGeometryCacheView view;const auto check=state->cache.exact(ticket.handle,ticket.revision,view);
        if(check!=GeometryCacheCheck::Ready)return cacheResult(*state,check);
        NativeGeometryCacheLease held;const auto hr=state->cache.acquire(view,state->consumer,held,output);
        if(hr==S_OK)lease=held.geometry;return hr==S_FALSE?E_PENDING:hr;
    }
    static HRESULT cancel(const Context& state,const Ticket& ticket,NativeGeometryCopyLease lease) noexcept
    { return valid(state,ticket)?state->cache.cancel({ticket.handle,ticket.revision,lease}):E_INVALIDARG; }
    static HRESULT seal(const Context& state,const Ticket& ticket,NativeGeometryCopyLease lease) noexcept
    {
        if(!valid(state,ticket))return E_INVALIDARG;
        CompletionPoint completion;return state->cache.seal({ticket.handle,ticket.revision,lease},completion);
    }
    static HRESULT release(const Context& state,const Ticket& ticket,NativeGeometryCacheLease& hold) noexcept
    {
        if(!valid(state,ticket))return E_INVALIDARG;
        if(hold.geometry.valid())
        { const auto hr=state->cache.cancel(hold);if(hr!=S_OK)return hr;hold={}; }
        state->families[ticket.family].active=false;return S_OK;
    }
public:
    GrassGeometryCache()=default;
    GrassGeometryCache(const GrassGeometryCache&)=delete;
    GrassGeometryCache& operator=(const GrassGeometryCache&)=delete;
    ~GrassGeometryCache() { if(m)m->closing=true; }
    static NativeGeometryCacheConfig defaultConfig() noexcept
    {
        NativeGeometryCacheConfig value;value.maxEntries=2;value.maxPendingJobs=2;value.cpuBytes=32ull*1024*1024;
        value.copy.slotCount=1;value.copy.uploadBytes=12ull*1024*1024;value.copy.destinationBytes=32ull*1024*1024;
        value.copy.maxVersions=4;return value;
    }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* direct,std::uint64_t epoch) noexcept
    { return create(device,direct,epoch,defaultConfig()); }
    HRESULT create(ID3D12Device* device,ID3D12CommandQueue* direct,std::uint64_t epoch,NativeGeometryCacheConfig config,
        GrassGeometryProgressMode mode=GrassGeometryProgressMode::LegacySelfPump) noexcept
    {
        if(mAttempted || m)return E_UNEXPECTED;
        if(!device || !direct || direct->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT ||
            !epoch || epoch==geometryCacheInvalid || config.maxEntries<2 || config.maxPendingJobs>2 ||
            (mode!=GrassGeometryProgressMode::LegacySelfPump && mode!=GrassGeometryProgressMode::CallerFrameBudget))return E_INVALIDARG;
        mAttempted=true;config.copy.deviceEpoch=epoch;
        try
        {
            auto candidate=std::make_shared<State>();
            auto hr=direct->QueryInterface(IID_PPV_ARGS(&candidate->queueIdentity));
            if(SUCCEEDED(hr))hr=candidate->cache.create(device,config);
            if(SUCCEEDED(hr))hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&candidate->consumerFence));
            if(SUCCEEDED(hr))hr=candidate->cache.registerConsumerTimeline(QueueKind::Direct,direct,
                candidate->consumerFence.Get(),candidate->consumer);
            if(SUCCEEDED(hr) && mode==GrassGeometryProgressMode::CallerFrameBudget &&
                candidate->frameBudget.configure(candidate->consumer.deviceEpoch,candidate->consumer.identity)!=GeometryFrameBudgetCheck::Ready)
                hr=E_UNEXPECTED;
            if(hr!=S_OK)
            { if(candidate->cache.closeNonBlocking()!=S_OK)m=std::move(candidate);return hr; }
            candidate->progressMode=mode;candidate->stats.frameDriven=mode==GrassGeometryProgressMode::CallerFrameBudget;
            candidate->created=true;m=std::move(candidate);return S_OK;
        }
        catch(const std::bad_alloc&){return E_OUTOFMEMORY;}catch(...){return E_FAIL;}
    }
    bool created() const noexcept { return m && m->created; }
    bool frameDriven() const noexcept
    { return m && m->progressMode==GrassGeometryProgressMode::CallerFrameBudget; }
    // Exactly one quota per unambiguously newer U32 frame, including a zero
    // quota or an ordinary failed pump. Same/stale callers may only observe.
    HRESULT advanceFrame(std::uint32_t frame,unsigned maximumJobs,std::uint64_t maximumPayloadBytes) noexcept
    {
        if(!m || !frameDriven())return E_UNEXPECTED;
        auto& state=*m;const auto allowed=admission(state);if(allowed!=S_OK)return allowed;
        const bool hadFrame=state.frameBudget.hasFrame();const auto previous=state.frameBudget.lastFrame();
        GeometryFrameBudgetPermit permit;
        const auto check=state.frameBudget.consume(state.consumer.deviceEpoch,state.consumer.identity,
            frame,maximumJobs,maximumPayloadBytes,permit);
        if(check==GeometryFrameBudgetCheck::InvalidIdentity || check==GeometryFrameBudgetCheck::NotConfigured)
            return report(state,GrassGeometryCacheCheck::Invalid,E_INVALIDARG);
        const bool fresh=!hadFrame || state.frameBudget.lastFrame()!=previous;
        if(fresh){++state.stats.framePumps;state.stats.lastFrame=frame;}
        else if(frame==previous)++state.stats.duplicateFramePolls;
        else ++state.stats.staleFramePolls;
        NativeGeometryCachePumpReceipt work;
        const auto pumped=state.cache.pumpBounded(permit.maximumJobs,permit.maximumPayloadBytes,work);
        // Passive readiness calls must never erase the charged frame receipt.
        if(fresh)state.stats.lastFrameWork=work;
        return cacheResult(state,pumped);
    }
    std::uint64_t deviceEpoch() const noexcept { return m?m->consumer.deviceEpoch:0; }
    HRESULT failureReason() const noexcept { return m?m->cache.failureReason():S_OK; }
    bool matchesConsumerQueue(ID3D12CommandQueue* queue) const noexcept
    {
        if(!created() || m->closing || m->cache.telemetry().poisoned || !queue)return false;
        Microsoft::WRL::ComPtr<IUnknown> identity;
        return SUCCEEDED(queue->QueryInterface(IID_PPV_ARGS(&identity))) && identity.Get()==m->queueIdentity.Get();
    }
    HRESULT closeNonBlocking() noexcept
    {
        mAttempted=true;if(!m)return S_OK;m->closing=true;
        for(const auto& family:m->families)if(family.active)return S_FALSE;
        if(m->stats.bindingBorrows)return S_FALSE;
        const auto hr=m->cache.closeNonBlocking();if(hr==S_OK)m.reset();return hr;
    }
    GrassGeometryCacheTelemetry telemetry() const noexcept
    {
        if(!m)return {};auto out=m->stats;out.cache=m->cache.telemetry();
        for(const auto& family:m->families)if(family.active)++out.activePackets;
        out.created=m->created;out.closing=m->closing;out.poisoned=out.cache.poisoned;return out;
    }
#if defined(FIREDODO_GEOMETRY_CACHE_TEST_HOOKS) && defined(FIREDODO_GEOMETRY_COPY_TEST_HOOKS)
    ID3D12CommandQueue* copyQueueForTesting() const noexcept { return m?m->cache.copyQueueForTesting():nullptr; }
#endif
};
}
