// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Deliberate removal of THIS test process's owned device only. No adapter reset,
// viewer, system process lookup, or MAX-as-success tail drain.
#define FIREDODO_GEOMETRY_COPY_TEST_HOOKS
#define FIREDODO_GEOMETRY_CACHE_TEST_HOOKS
#define main firedodo_device_loss_texture_reference_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main
#include "../firedodo_native_grass_geometry_cache.h"
#include "../firedodo_native_grass_copy_geometry.h"

namespace
{
struct LossState
{
    Fixture fixture;
    GrassGeometryCache service;
    GrassGeometryCopyPacket packet;
    Com<ID3D12Device5> removalDevice;
    Com<ID3D12Fence> probe;
    Com<IDXGIAdapter1> adapter;
    Com<ID3D12Fence> gate,domainConsumer,proofFence;
    Com<ID3D12Resource> readback;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> commands;
    NativeCopyGeometryBinding binding;
    ViewerTextureInbox inbox;
    NativeCopyTextureCache textureCache;
    NativeGeometryCache domain;
    NativeGeometryCacheView domainView{};
    NativeGeometryCacheLease domainLease{};
    TimelineKey domainKey{};
    std::uint64_t textureRevision=0;
    bool issuedRemoval=false,serviceCreated=false,textureCreated=false,domainCreated=false,domainExecution=false;
};
class LossOwner
{
    std::unique_ptr<LossState> m=std::make_unique<LossState>();
public:
    LossState& get(){return *m;}
    bool close()
    {
        if(m->issuedRemoval)return false;
        if(m->gate && FAILED(m->gate->Signal(1)))return false;
        if(!m->fixture.releaseGateNoThrow() || !m->fixture.drain())return false;
        m->binding={};
        if(m->domainLease.geometry.valid())
        {
            if(m->domainExecution)return false;
            if(m->domain.cancel(m->domainLease)!=S_OK)return false;m->domainLease={};
        }
        const auto start=GetTickCount64();
        for(;;)
        {
            const auto packet=m->packet.closeNonBlocking();
            const auto service=m->serviceCreated && packet==S_OK?m->service.closeNonBlocking():S_OK;
            const auto domain=m->domainCreated?m->domain.closeNonBlocking():S_OK;
            const auto texture=m->textureCreated?m->textureCache.closeNonBlocking():S_OK;
            if(packet==S_OK && service==S_OK && domain==S_OK && texture==S_OK)return true;
            if(FAILED(packet) || FAILED(service) || FAILED(domain) || FAILED(texture) || GetTickCount64()-start>=5000)return false;
            Sleep(1);
        }
    }
    ~LossOwner(){if(!close())(void)m.release();}
};
struct DeviceLossDebug
{
    std::uint64_t errors=0,corruptions=0,warnings=0,discarded=0,unclassifiedErrors=0;
    struct Row{unsigned id=0,severity=0;bool removal=false;std::string description;};
    std::vector<Row> rows;
    std::string json() const
    {
        std::string value="{\"errors\":"+std::to_string(errors)+",\"corruptions\":"+std::to_string(corruptions)+
            ",\"warnings\":"+std::to_string(warnings)+",\"discarded\":"+std::to_string(discarded)+
            ",\"unclassified_errors\":"+std::to_string(unclassifiedErrors)+",\"messages\":[";
        bool first=true;for(const auto& row:rows)
        {
            if(!first)value+=',';first=false;
            value+="{\"id\":"+std::to_string(row.id)+",\"severity\":"+std::to_string(row.severity)+
                ",\"intentional_device_removal\":"+(row.removal?"true":"false")+",\"description\":"+quote(row.description)+"}";
        }
        return value+"]}";
    }
};
DeviceLossDebug readLossDebug(ID3D12InfoQueue* info)
{
    DeviceLossDebug out;out.discarded=info->GetNumMessagesDiscardedByMessageCountLimit();
    need(info->GetNumStoredMessages()<=256,"bounded device-loss diagnostic messages");
    for(UINT64 index=0;index<info->GetNumStoredMessages();++index)
    {
        SIZE_T size=0;need(SUCCEEDED(info->GetMessage(index,nullptr,&size)) && size>=sizeof(D3D12_MESSAGE) && size<=65536,"bounded device-loss diagnostic bytes");
        std::vector<std::uint8_t> storage(size);auto* message=reinterpret_cast<D3D12_MESSAGE*>(storage.data());
        need(SUCCEEDED(info->GetMessage(index,message,&size)),"read actual device-loss diagnostics");
        DeviceLossDebug::Row row;row.id=static_cast<unsigned>(message->ID);row.severity=static_cast<unsigned>(message->Severity);
        row.removal=message->ID==D3D12_MESSAGE_ID_DEVICE_REMOVAL_PROCESS_AT_FAULT ||
            message->ID==D3D12_MESSAGE_ID_DEVICE_REMOVAL_PROCESS_POSSIBLY_AT_FAULT ||
            message->ID==D3D12_MESSAGE_ID_DEVICE_REMOVAL_PROCESS_NOT_AT_FAULT;
        if(message->pDescription && message->DescriptionByteLength)
            row.description.assign(message->pDescription,(std::min)(message->DescriptionByteLength,SIZE_T(2048)));
        if(!row.description.empty() && row.description.back()=='\0')row.description.pop_back();
        if(message->Severity==D3D12_MESSAGE_SEVERITY_ERROR){++out.errors;if(!row.removal)++out.unclassifiedErrors;}
        if(message->Severity==D3D12_MESSAGE_SEVERITY_CORRUPTION)++out.corruptions;
        if(message->Severity==D3D12_MESSAGE_SEVERITY_WARNING)++out.warnings;
        out.rows.push_back(std::move(row));
    }
    return out;
}
struct LossEvidence
{
    std::string name="pinned-ready";
    bool removedReasonObserved=false,maxObserved=false,quarantined=false,caseCompleted=false;
    unsigned removalCalls=0;
    HRESULT reasonBefore=S_OK,reasonAfter=S_OK,pollResult=E_PENDING,viewResult=E_PENDING,closeResult=S_OK,recreateResult=S_OK;
    HRESULT healthyCreateResult=E_UNEXPECTED;bool healthySameIdentity=false;
    HRESULT componentReason=E_PENDING,closedReason=E_PENDING;
    UINT64 probeBefore=0,probeAfter=0;
    LUID adapterLuid{};
    GrassGeometryCacheTelemetry before{},after{},afterClose{};
    NativeGeometryCopyTicket oldTicket{};
    std::array<std::uint64_t,17> restartPod{};
    bool pendingBefore=false,directExecuted=false,domainRejected=false,restartBytes=false,restartHealthy=false,cleanup=false,sameNonEpoch=false;
    DeviceLossDebug diagnostics;
    std::string stats(const GrassGeometryCacheTelemetry& value) const
    {
        return "{\"copy_submissions\":"+std::to_string(value.cache.copy.copySubmissions)+",\"copy_completions\":"+std::to_string(value.cache.copy.copyCompletions)+
            ",\"live_versions\":"+std::to_string(value.cache.copy.liveVersions)+",\"resident_bytes\":"+std::to_string(value.cache.copy.residentDestinationBytes)+
            ",\"staging_bytes\":"+std::to_string(value.cache.copy.uploadBytesInUse)+",\"cpu_bytes\":"+std::to_string(value.cache.cpuBytes)+
            ",\"consumer_holds\":"+std::to_string(value.cache.copy.consumerHolds)+",\"active_packets\":"+std::to_string(value.activePackets)+
            ",\"poisoned\":"+(value.poisoned?"true":"false")+"}";
    }
    std::string json() const
    {
        std::string pod="[";for(std::size_t i=0;i<restartPod.size();++i){if(i)pod+=',';pod+=std::to_string(restartPod[i]);}pod+=']';
        return "{\"name\":"+quote(name)+",\"completed\":"+std::string(caseCompleted?"true":"false")+
            ",\"removal_calls\":"+std::to_string(removalCalls)+",\"owned_device_removed\":"+(removedReasonObserved?"true":"false")+
            ",\"probe_max_observed\":"+(maxObserved?"true":"false")+",\"owner_quarantined\":"+(quarantined?"true":"false")+
            ",\"removed_reason_before_i32\":"+std::to_string(static_cast<std::int32_t>(reasonBefore))+
            ",\"removed_reason_after_i32\":"+std::to_string(static_cast<std::int32_t>(reasonAfter))+
            ",\"probe_before\":"+std::to_string(probeBefore)+",\"probe_after\":"+std::to_string(probeAfter)+
            ",\"adapter_luid_low\":"+std::to_string(adapterLuid.LowPart)+",\"adapter_luid_high_i32\":"+std::to_string(adapterLuid.HighPart)+
            ",\"packet_poll_i32\":"+std::to_string(static_cast<std::int32_t>(pollResult))+
            ",\"packet_view_i32\":"+std::to_string(static_cast<std::int32_t>(viewResult))+
            ",\"component_failure_reason_i32\":"+std::to_string(static_cast<std::int32_t>(componentReason))+
            ",\"after_close_failure_reason_i32\":"+std::to_string(static_cast<std::int32_t>(closedReason))+
            ",\"service_close_i32\":"+std::to_string(static_cast<std::int32_t>(closeResult))+
            ",\"same_process_same_adapter_create_i32\":"+std::to_string(static_cast<std::int32_t>(recreateResult))+
            ",\"healthy_same_adapter_create_i32\":"+std::to_string(static_cast<std::int32_t>(healthyCreateResult))+
            ",\"healthy_create_same_IUnknown\":"+(healthySameIdentity?"true":"false")+
            ",\"pending_before_removal\":"+(pendingBefore?"true":"false")+",\"direct_execute_before_removal\":"+(directExecuted?"true":"false")+
            ",\"old_domain_POD_rejected\":"+(domainRejected?"true":"false")+",\"restart_default_bytes_verified\":"+(restartBytes?"true":"false")+
            ",\"restart_healthy\":"+(restartHealthy?"true":"false")+",\"cleanup_complete\":"+(cleanup?"true":"false")+
            ",\"same_non_epoch_POD_identity\":"+(sameNonEpoch?"true":"false")+",\"restart_pod\":"+pod+
            ",\"before\":"+stats(before)+",\"after_poll\":"+stats(after)+",\"after_close\":"+stats(afterClose)+
            ",\"old_ticket\":{\"owner\":"+std::to_string(oldTicket.owner)+",\"device_epoch\":"+std::to_string(oldTicket.deviceEpoch)+
            ",\"serial\":"+std::to_string(oldTicket.serial)+",\"resource\":"+std::to_string(oldTicket.resource)+",\"revision\":"+std::to_string(oldTicket.revision)+
            "},\"debug\":"+diagnostics.json()+"}";
    }
} loss;
GrassSnapshot lossMesh()
{
    SkyTextureSnapshot texture;texture.resource=41;texture.revision=1;texture.lastMip=0;
    SkyTextureMip mip;mip.width=mip.height=2;mip.bytes=pixels(81);texture.mips.push_back(std::move(mip));
    return mesh(texture);
}
void readyOwnedPacket(LossState& state,const GrassSnapshot& source,std::uint64_t epoch,bool pendingCopy=false)
{
    need(state.service.create(state.fixture.device(),state.fixture.direct(),epoch)==S_OK,"create own cache service");state.serviceCreated=true;
    need(state.packet.createCached(state.service,source,GrassGeometryFamily::Simple)==S_OK,"accept owned cached packet");
    if(pendingCopy)
    {
        need(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.gate))==S_OK,"owned separate COPY gate");
        need(state.service.copyQueueForTesting()->Wait(state.gate.Get(),1)==S_OK,"block owned COPY queue before first submission");
        need(state.packet.poll()==E_PENDING,"real gated COPY packet is pending");loss.pendingBefore=true;return;
    }
    const auto start=GetTickCount64();for(;;)
    {
        const auto hr=state.packet.poll();if(hr==S_OK)break;need(hr==E_PENDING,"owned COPY remains pending until publication");
        if(GetTickCount64()-start>=5000)throw std::runtime_error("owned COPY publication test deadline");Sleep(1);
    }
    NativeGeometryCopyView ready;need(state.packet.view(source,ready)==S_OK,"packet really reaches Ready before removal");loss.oldTicket=ready.ticket;
}
std::array<std::uint64_t,17> domainPod(const NativeGeometryCacheView& view,const NativeGeometryCacheLease& lease)
{
    const auto& t=view.geometry.ticket;const auto& h=view.handle;const auto& l=lease.geometry;
    return {t.owner,t.deviceEpoch,t.serial,t.resource,t.revision,h.owner,h.deviceEpoch,h.slot,h.generation,
        lease.logicalRevision,l.owner,l.deviceEpoch,l.versionSerial,l.serial,l.timeline.deviceEpoch,l.timeline.identity,static_cast<std::uint64_t>(l.timeline.kind)};
}
void readyDomain(LossState& state,const GrassSnapshot& source,std::uint64_t epoch)
{
    NativeGeometryCacheConfig config;config.maxEntries=config.maxPendingJobs=1;config.cpuBytes=1024*1024;
    config.copy.deviceEpoch=epoch;config.copy.slotCount=1;config.copy.uploadBytes=1024*1024;config.copy.destinationBytes=4*65536;config.copy.maxVersions=2;
    need(state.domain.create(state.fixture.device(),config)==S_OK,"own secondary domain cache for actual POD leases");state.domainCreated=true;
    need(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.domainConsumer))==S_OK,"exclusive fresh domain consumer fence");
    need(state.domain.registerConsumerTimeline(QueueKind::Direct,state.fixture.direct(),state.domainConsumer.Get(),state.domainKey)==S_OK,"register exact domain DIRECT timeline");
    GeometryCacheHandle handle;need(state.domain.registerResource(71,handle)==GeometryCacheCheck::Ready,"register domain resource");
    GeometrySnapshotSource data{71,1,reinterpret_cast<const std::uint8_t*>(source.vertices().data()),source.vertices().size()*sizeof(GrassVertex),sizeof(GrassVertex),source.indices().data(),source.indices().size()};
    need(state.domain.update(handle,data)==GeometryCacheCheck::Accepted,"capture real secondary domain geometry");
    const auto start=GetTickCount64();for(;;)
    {
        const auto check=state.domain.pump(1);need(check==GeometryCacheCheck::Ready || check==GeometryCacheCheck::Accepted || check==GeometryCacheCheck::PendingCopy,"bounded domain progress");
        if(state.domain.exact(handle,1,state.domainView)==GeometryCacheCheck::Ready)break;
        if(GetTickCount64()-start>=5000)throw std::runtime_error("domain COPY deadline");Sleep(1);
    }
    NativeGeometryCopyView view;need(state.domain.acquire(state.domainView,state.domainKey,state.domainLease,view)==S_OK,"acquire actual serializable domain lease");
}
GrassGeometryCacheTelemetry textureStats(const NativeCopyTextureCacheTelemetry& value)
{
    GrassGeometryCacheTelemetry out;out.cache.cpuBytes=value.cpuBytes;out.poisoned=value.poisoned;
    out.cache.copy.copySubmissions=value.copy.copySubmissions;out.cache.copy.copyCompletions=value.copy.copyCompletions;
    out.cache.copy.liveVersions=value.copy.liveVersions;out.cache.copy.residentDestinationBytes=value.copy.residentDestinationBytes;
    out.cache.copy.uploadBytesInUse=value.copy.uploadBytesInUse;out.cache.copy.consumerHolds=value.copy.consumerHolds;return out;
}
void ownedLoss(LossState& state,const std::string& mode)
{
    loss.name=mode;const auto source=lossMesh();const bool texture=mode=="texture-ready";
    if(texture)
    {
        NativeCopyTextureCacheConfig config;config.slotCount=1;config.uploadBytes=8192;config.destinationBytes=4*65536;config.cpuBytes=1024;config.maxEntries=1;config.maxVersions=2;
        need(state.textureCache.create(state.fixture.device(),state.fixture.direct(),101,state.inbox,config)==S_OK,"create actual texture cache");state.textureCreated=true;state.inbox.configure(true,101);
        auto data=pixels(81);auto prepared=state.inbox.prepareRaw(41,data.data(),data.size(),2,2,4,0);need(bool(prepared) && state.inbox.publish(std::move(prepared)),"publish owned synthetic CPU texture without GL");
        const auto start=GetTickCount64();SkyTextureSnapshot published;for(;;)
        {
            need(SUCCEEDED(state.textureCache.pump(1,2048)),"bounded texture COPY progress");if(state.textureCache.published(41,published))break;
            if(GetTickCount64()-start>=5000)throw std::runtime_error("texture COPY deadline");Sleep(1);
        }
        state.textureRevision=published.revision;NativeCopyTextureTicket ticket;NativeCopyTextureView view;
        need(state.textureCache.view(41,state.textureRevision,ticket,view)==S_OK && view.texture,"texture really is Ready before loss");
        loss.before=textureStats(state.textureCache.telemetry());
    }
    else
    {
        readyOwnedPacket(state,source,101,mode=="copy-pending");
        if(mode=="pinned-ready"){readyDomain(state,source,101);loss.restartPod=domainPod(state.domainView,state.domainLease);}
        if(mode=="direct-pending")
        {
            need(state.binding.create(state.packet,source)==S_OK && state.binding.acquire()==S_OK,"acquire actual DIRECT read before recording");
            need(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.gate))==S_OK &&
                state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.proofFence))==S_OK,"separate DIRECT gate and completion proof");
            need(state.fixture.direct()->Wait(state.gate.Get(),1)==S_OK,"hold only the owned DIRECT queue");
            const auto view=state.binding.view();D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
            D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;desc.Width=view.vertexView.SizeInBytes;
            desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            need(state.fixture.device()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&state.readback))==S_OK,"owned DIRECT readback destination");
            need(state.fixture.device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&state.allocator))==S_OK &&
                state.fixture.device()->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,state.allocator.Get(),nullptr,IID_PPV_ARGS(&state.commands))==S_OK,"owned DIRECT commands");
            state.commands->CopyBufferRegion(state.readback.Get(),0,view.vertexBuffer,0,desc.Width);need(state.commands->Close()==S_OK,"close actual DIRECT buffer read");
            state.binding.executionPossible();state.fixture.markExternalExecutionPossible();ID3D12CommandList* lists[]={state.commands.Get()};state.fixture.direct()->ExecuteCommandLists(1,lists);loss.directExecuted=true;
            need(state.binding.sealSubmitted()==S_OK && state.fixture.direct()->Signal(state.proofFence.Get(),1)==S_OK,"seal exact consumer after real Execute");
            loss.pendingBefore=state.proofFence->GetCompletedValue()==0;need(loss.pendingBefore,"actual DIRECT remains incomplete before removal");
        }
        loss.before=state.service.telemetry();
    }
    need(loss.before.cache.copy.copySubmissions==1 && loss.before.cache.copy.copyCompletions==(mode=="copy-pending"?0u:1u) &&
        loss.before.cache.copy.liveVersions==1,"actual protected COPY version exists before removal");
    if(!texture && mode!="copy-pending")need(loss.before.cache.copy.consumerHolds==1 && loss.before.activePackets==1,"Ready packet holds one actual idle cache pin");
    need(state.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&state.probe))==S_OK,"own unsubmitted removal probe fence");
    loss.probeBefore=state.probe->GetCompletedValue();loss.reasonBefore=state.fixture.device()->GetDeviceRemovedReason();
    need(loss.probeBefore==0 && loss.reasonBefore==S_OK,"owned device is healthy before deliberate removal");
    Com<IDXGIFactory4> factory;need(CreateDXGIFactory1(IID_PPV_ARGS(&factory))==S_OK,"own adapter-identity factory");
    loss.adapterLuid=state.fixture.device()->GetAdapterLuid();
    need(factory->EnumAdapterByLuid(loss.adapterLuid,IID_PPV_ARGS(&state.adapter))==S_OK,"same adapter LUID captured before removal");
    {
        Com<ID3D12Device> sameHealthyDevice;
        loss.healthyCreateResult=D3D12CreateDevice(state.adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&sameHealthyDevice));
        Com<IUnknown> originalIdentity,controlIdentity;
        need(SUCCEEDED(state.fixture.device()->QueryInterface(IID_PPV_ARGS(&originalIdentity))),"canonical original healthy device identity");
        if(sameHealthyDevice)need(SUCCEEDED(sameHealthyDevice.As(&controlIdentity)),"canonical healthy CreateDevice control identity");
        loss.healthySameIdentity=controlIdentity && controlIdentity.Get()==originalIdentity.Get();
        need(loss.healthyCreateResult==S_OK && loss.healthySameIdentity,"identical healthy CreateDevice arguments return the same singleton before removal");
    }
    state.issuedRemoval=true;loss.quarantined=true;++loss.removalCalls;state.removalDevice->RemoveDevice();
    const auto removedStart=GetTickCount64();
    do
    {
        loss.reasonAfter=state.fixture.device()->GetDeviceRemovedReason();loss.probeAfter=state.probe->GetCompletedValue();
        loss.removedReasonObserved=FAILED(loss.reasonAfter);loss.maxObserved=loss.probeAfter==UINT64_MAX;
        if(loss.removedReasonObserved && loss.maxObserved)break;Sleep(1);
    }while(GetTickCount64()-removedStart<5000);
    // All observations precede the correctness assertions, preserving the RED
    // witness. No GPU Execute, tail signal, resource release, or Map after loss.
    NativeGeometryCopyView unavailable;
    if(texture)
    {
        loss.pollResult=state.textureCache.pump(0,0);NativeCopyTextureTicket ticket;NativeCopyTextureView view;
        loss.viewResult=state.textureCache.view(41,state.textureRevision,ticket,view);need(!view.texture,"poisoned texture view is empty");
        loss.after=textureStats(state.textureCache.telemetry());loss.componentReason=state.textureCache.failureReason();
        loss.closeResult=state.textureCache.closeNonBlocking();loss.afterClose=textureStats(state.textureCache.telemetry());loss.closedReason=state.textureCache.failureReason();
    }
    else
    {
        loss.pollResult=state.packet.poll();loss.viewResult=state.packet.view(source,unavailable);
        loss.after=state.service.telemetry();loss.componentReason=state.service.failureReason();
        loss.closeResult=state.service.closeNonBlocking();loss.afterClose=state.service.telemetry();loss.closedReason=state.service.failureReason();
        if(state.domainCreated)
        {
            const auto polled=state.domain.pump(1);NativeGeometryCacheLease lease;NativeGeometryCopyView view;
            loss.domainRejected=polled==GeometryCacheCheck::Poison && FAILED(state.domain.acquire(state.domainView,state.domainKey,lease,view)) &&
                FAILED(state.domain.cancel(state.domainLease)) && !lease.geometry.valid() && !view.vertexBuffer;
        }
    }
    Com<ID3D12Device> notRecovery;loss.recreateResult=D3D12CreateDevice(state.adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&notRecovery));
    loss.diagnostics=readLossDebug(state.fixture.info());loss.caseCompleted=true;
    need(loss.removalCalls==1 && loss.removedReasonObserved && loss.maxObserved,"real owned-device removal requires separate HRESULT and UINT64_MAX witnesses");
    need(FAILED(loss.pollResult) && loss.after.poisoned,"pinned cached packet must not stay Ready after actual device removal");
    need(loss.pollResult==loss.reasonAfter && loss.componentReason==loss.reasonAfter && loss.closedReason==loss.reasonAfter &&
        (texture || loss.viewResult==loss.reasonAfter),"poll failureReason and geometry view preserve the actual first device-loss HRESULT");
    need(loss.viewResult!=S_OK && !unavailable.vertexBuffer && !unavailable.indexBuffer,"removed packet never exports a Ready view");
    need(loss.after.cache.copy.copyCompletions==loss.before.cache.copy.copyCompletions && loss.after.cache.copy.liveVersions==loss.before.cache.copy.liveVersions &&
        loss.after.cache.copy.residentDestinationBytes==loss.before.cache.copy.residentDestinationBytes,"MAX never becomes completion or DEFAULT reclamation");
    if(mode=="copy-pending")need(loss.before.cache.copy.uploadBytesInUse>0 &&
        loss.after.cache.copy.uploadBytesInUse==loss.before.cache.copy.uploadBytesInUse &&
        loss.afterClose.cache.copy.uploadBytesInUse==loss.before.cache.copy.uploadBytesInUse,"MAX never releases pending COPY staging");
    if(mode=="pinned-ready")need(loss.domainRejected,"poisoned old domain rejects its outstanding actual lease");
    need(loss.closeResult!=S_OK && loss.afterClose.cache.copy.liveVersions==loss.before.cache.copy.liveVersions &&
        loss.afterClose.cache.copy.residentDestinationBytes==loss.before.cache.copy.residentDestinationBytes,"close retains protected old owner after observed poison");
    need(loss.afterClose.poisoned && loss.before.cache.copy.copySubmissions==loss.after.cache.copy.copySubmissions &&
        loss.before.cache.copy.copySubmissions==loss.afterClose.cache.copy.copySubmissions &&
        loss.before.cache.copy.copyCompletions==loss.afterClose.cache.copy.copyCompletions,"close keeps poison without inventing submissions or completions");
    if(!texture)need(loss.before.cache.cpuBytes==loss.after.cache.cpuBytes && loss.before.cache.cpuBytes==loss.afterClose.cache.cpuBytes &&
        loss.before.cache.copy.consumerHolds==loss.after.cache.copy.consumerHolds && loss.before.cache.copy.consumerHolds==loss.afterClose.cache.copy.consumerHolds &&
        loss.before.activePackets==loss.after.activePackets && loss.before.activePackets==loss.afterClose.activePackets,
        "whole packet CPU payload idle pin and family ownership remain retained");
    need(FAILED(loss.recreateResult) && !notRecovery,"same-process removed adapter is not reported as a recovered device");
    need(!loss.diagnostics.corruptions && !loss.diagnostics.discarded && !loss.diagnostics.warnings && !loss.diagnostics.unclassifiedErrors,"unexpected device-loss diagnostics require review");
}
void healthyRestart(LossState& state,const std::array<std::uint64_t,17>& old,LUID expected)
{
    loss.name="restart-healthy";loss.adapterLuid=state.fixture.device()->GetAdapterLuid();
    need(loss.adapterLuid.LowPart==expected.LowPart && loss.adapterLuid.HighPart==expected.HighPart,"fresh helper uses the exact same adapter LUID");
    const auto source=lossMesh();readyOwnedPacket(state,source,102);readyDomain(state,source,102);
    const auto fresh=domainPod(state.domainView,state.domainLease);loss.restartPod=fresh;
    bool matching=true;for(std::size_t i=0;i<old.size();++i)
        if(i!=1 && i!=6 && i!=11 && i!=14 && old[i]!=fresh[i])matching=false;
    loss.sameNonEpoch=matching;
    need(matching && old[1]==101 && old[6]==101 && old[11]==101 && old[14]==101 &&
        fresh[1]==102 && fresh[6]==102 && fresh[11]==102 && fresh[14]==102,
        "actual old POD identity matches the fresh construction except epoch");
    NativeGeometryCacheView stale;
    stale.handle={old[5],old[6],static_cast<std::uint32_t>(old[7]),old[8]};stale.logicalResource=71;stale.logicalRevision=old[9];
    stale.geometry.ticket={old[0],old[1],old[2],old[3],old[4]};
    NativeGeometryCacheLease oldLease;oldLease.handle=stale.handle;oldLease.logicalRevision=old[9];
    oldLease.geometry={old[10],old[11],old[12],old[13],{old[14],old[15],static_cast<QueueKind>(old[16])}};
    NativeGeometryCacheView lookup;NativeGeometryCacheLease acquired;NativeGeometryCopyView unavailable;
    CompletionPoint signal;
    loss.domainRejected=state.domain.exact(stale.handle,stale.logicalRevision,lookup)==GeometryCacheCheck::Stale &&
        FAILED(state.domain.acquire(stale,state.domainKey,acquired,unavailable)) && !acquired.geometry.valid() && !unavailable.vertexBuffer &&
        FAILED(state.domain.cancel(oldLease)) && FAILED(state.domain.seal(oldLease,signal)) && !signal.valid();
    need(loss.domainRejected,"fresh epoch rejects actual old handle ticket and lease without aliasing");
    const auto view=state.domainView.geometry;const auto vertexBytes=source.vertices().size()*sizeof(GrassVertex),indexBytes=source.indices().size()*sizeof(std::uint32_t);
    D3D12_HEAP_PROPERTIES actualHeap{};need(view.vertexBuffer->GetHeapProperties(&actualHeap,nullptr)==S_OK && actualHeap.Type==D3D12_HEAP_TYPE_DEFAULT,"fresh epoch has real DEFAULT vertex bytes");
    need(view.indexBuffer->GetHeapProperties(&actualHeap,nullptr)==S_OK && actualHeap.Type==D3D12_HEAP_TYPE_DEFAULT,"fresh epoch has real DEFAULT index bytes");
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;D3D12_RESOURCE_DESC desc{};desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width=vertexBytes+indexBytes;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;desc.SampleDesc.Count=1;desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    need(state.fixture.device()->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&state.readback))==S_OK,"fresh epoch readback owner");
    need(state.fixture.device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&state.allocator))==S_OK &&
        state.fixture.device()->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,state.allocator.Get(),nullptr,IID_PPV_ARGS(&state.commands))==S_OK,"fresh epoch DIRECT commands");
    state.commands->CopyBufferRegion(state.readback.Get(),0,view.vertexBuffer,0,vertexBytes);
    state.commands->CopyBufferRegion(state.readback.Get(),vertexBytes,view.indexBuffer,0,indexBytes);
    need(state.commands->Close()==S_OK,"close fresh epoch byte oracle");
    state.domainExecution=true;state.fixture.markExternalExecutionPossible();ID3D12CommandList* lists[]={state.commands.Get()};state.fixture.direct()->ExecuteCommandLists(1,lists);
    need(state.domain.seal(state.domainLease,signal)==S_OK && signal.timeline.deviceEpoch==102,"fresh lease seals after actual DIRECT Execute");state.domainLease={};state.domainExecution=false;
    need(state.fixture.drain(),"fresh healthy queue retires normally without MAX");
    D3D12_RANGE range{0,static_cast<SIZE_T>(desc.Width)};void* bytes=nullptr;need(state.readback->Map(0,&range,&bytes)==S_OK,"map only the healthy fresh-process readback");
    loss.restartBytes=std::memcmp(bytes,source.vertices().data(),vertexBytes)==0 &&
        std::memcmp(static_cast<const std::uint8_t*>(bytes)+vertexBytes,source.indices().data(),indexBytes)==0;
    D3D12_RANGE empty{0,0};state.readback->Unmap(0,&empty);
    need(loss.restartBytes,"fresh epoch DEFAULT VB and R32-index byte oracle matches all bytes");
    loss.restartHealthy=state.fixture.device()->GetDeviceRemovedReason()==S_OK;need(loss.restartHealthy,"fresh helper has a healthy independent device");
    loss.caseCompleted=true;loss.diagnostics=readLossDebug(state.fixture.info());
    need(!loss.diagnostics.errors && !loss.diagnostics.corruptions && !loss.diagnostics.warnings && !loss.diagnostics.discarded,"fresh process has no device-loss debug diagnostics");
}
}
int main(int argc,char** argv)
{
    std::filesystem::path output;bool inject=false,gbv=false;std::string mode="pinned-ready",podText;LUID expected{};
    for(int n=1;n<argc;++n)
    {
        const std::string arg=argv[n];if(arg=="--output" && n+1<argc)output=std::filesystem::u8path(argv[++n]);
        else if(arg=="--inject-owned-device-removal")inject=true;else if(arg=="--gpu-validation")gbv=true;
        else if(arg=="--case" && n+1<argc)mode=argv[++n];else if(arg=="--old-pod" && n+1<argc)podText=argv[++n];
        else if(arg=="--adapter-luid-low" && n+1<argc)expected.LowPart=static_cast<DWORD>(std::stoul(argv[++n]));
        else if(arg=="--adapter-luid-high" && n+1<argc)expected.HighPart=std::stol(argv[++n]);else return 2;
    }
    if(!inject || output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path()))return 2;
    if(mode!="pinned-ready" && mode!="copy-pending" && mode!="direct-pending" && mode!="texture-ready" && mode!="restart-healthy")return 2;
    int code=1;std::string status="FAIL",adapter,failure;
    try
    {
        LossOwner owner;auto& state=owner.get();
        if(!state.fixture.initialize(gbv,adapter) || FAILED(state.fixture.device()->QueryInterface(IID_PPV_ARGS(&state.removalDevice))))
        {status="NOT_RUN";code=77;failure="Hardware/debug layer/ID3D12Device5 is unavailable";}
        else
        {
            if(mode=="restart-healthy")
            {
                std::array<std::uint64_t,17> old{};std::istringstream values(podText);std::string token;std::size_t index=0;
                while(std::getline(values,token,',')){need(index<old.size() && !token.empty(),"bounded old POD values");std::size_t used=0;const auto value=std::stoull(token,&used);need(used==token.size(),"whole numeric old POD field");old[index++]=value;}
                need(index==old.size() && old[7]<32 && old[16]==static_cast<std::uint64_t>(QueueKind::Direct),"complete typed old POD inventory");
                healthyRestart(state,old,expected);loss.cleanup=owner.close();need(loss.cleanup,"fresh process closes healthy owners explicitly");
            }
            else ownedLoss(state,mode);
            status="PASS";code=0;
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const std::string report="{\"schema\":\"firedodo-native-device-loss-gpu-v1\",\"status\":"+quote(status)+",\"checks\":"+std::to_string(checks)+
        ",\"process_id\":"+std::to_string(GetCurrentProcessId())+
        ",\"gpu_validation\":"+(gbv?"true":"false")+",\"adapter\":"+quote(adapter)+",\"failure\":"+quote(failure)+",\"case\":"+loss.json()+
        ",\"viewer_contact\":false,\"physical_adapter_reset\":false,\"in_process_recovery_qualified\":false,\"MAX_tail_drain_used\":false}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
