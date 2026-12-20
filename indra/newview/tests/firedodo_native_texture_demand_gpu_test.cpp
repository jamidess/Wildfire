// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Reuse the immutable fixture owners and byte oracle, not its entry point.
// This new entry tests actual cache policy; no viewer or GL context is used.
#define main firedodo_reference_texture_fixture_main
#include "firedodo_native_viewer_texture_test.cpp"
#undef main

namespace
{
constexpr std::uint64_t demandEpoch = 73;
void createDemandCache(TestState& state, std::size_t entries, std::size_t versions)
{
    NativeCopyTextureCacheConfig config;
    config.slotCount=1;config.uploadBytes=8192;config.destinationBytes=8*65536;
    config.cpuBytes=512;config.maxEntries=entries;config.maxVersions=versions;
    need(state.cache.create(state.fixture.device(),state.fixture.direct(),demandEpoch,state.inbox,config)==S_OK,
        "create actual bounded demand COPY cache");
    state.cacheCreated=true;state.inbox.configure(true,demandEpoch);
    ok(state.cache.pump(2,2048),"consume initial reset");
}
std::uint64_t offer(TestState& state,std::uint64_t token,std::uint8_t seed,
    ViewerTextureSource source=ViewerTextureSource::GlUpload)
{
    auto raw=pixels(seed);
    auto owned=state.inbox.prepareRaw(token,raw.data(),raw.size(),2,2,4,0,source);
    need(bool(owned),"prepare explicit owned source for actual cache");
    const auto revision=owned.revision();
    std::fill(raw.begin(),raw.end(),std::uint8_t{0});
    need(state.inbox.publish(std::move(owned)),"publish copied source bytes");
    return revision;
}
void byteOracle(TestState& state,std::uint64_t token,const SkyTextureSnapshot& expected)
{
    NativeCopyConsumerLease lease;NativeCopyTextureView view;
    need(state.cache.acquire(token,expected.revision,lease,view)==S_OK,
        "acquire exact published COPY version for actual DIRECT byte oracle");
    const auto readback=state.fixture.copyTexture(view.texture);
    CompletionPoint signal;
    need(state.cache.seal(lease,signal)==S_OK,"seal after actual DIRECT Execute");
    need(state.fixture.drain(),"complete DIRECT byte oracle before resource release");
    state.fixture.checkPixels(readback,expected);
    ok(state.cache.pump(0,0),"poll completed independent COPY and DIRECT owners");
}

void wantedEvictionAndPriority(TestState& state)
{
    createDemandCache(state,2,4);
    const auto a=ViewerTextureInbox::allocateResourceToken();
    const auto b=ViewerTextureInbox::allocateResourceToken();
    const auto c=ViewerTextureInbox::allocateResourceToken();
    const auto d=ViewerTextureInbox::allocateResourceToken();
    offer(state,a,11);const auto imageA=waitPublished(state,a);
    offer(state,b,23);(void)waitPublished(state,b);
    need(state.cache.setWanted(201,demandEpoch,1,4,&a,1)==TextureCopyMiss::Ready,
        "protect older actual cache entry by bounded demand");
    offer(state,c,41);const auto imageC=waitPublished(state,c);
    SkyTextureSnapshot snapshot;
    need(state.cache.lookup(a,demandEpoch,snapshot).reason==TextureCopyMiss::Ready && snapshot.revision==imageA.revision,
        "LRU pressure never evicts wanted published texture");
    need(!state.cache.published(b,snapshot),"cache may evict newer nonwanted entry instead of protected older entry");
    byteOracle(state,a,imageA);byteOracle(state,c,imageC);
    const std::array<std::uint64_t,2> both{{a,c}};
    need(state.cache.setWanted(201,demandEpoch,2,4,both.data(),both.size())==TextureCopyMiss::Ready,
        "all physical cache entries may be wanted within exact bound");
    const auto evictions=state.cache.telemetry().evictions;
    offer(state,d,59);ok(state.cache.pump(2,2048),"whole protected cache applies admission backpressure");
    need(state.cache.telemetry().evictions==evictions && state.cache.published(a,snapshot) && state.cache.published(c,snapshot),
        "full wanted cache cannot manufacture space through protected eviction");
    need(state.cache.lookup(d,demandEpoch,snapshot).reason!=TextureCopyMiss::Ready,
        "capacity rejection is never false publication");
    state.cache.advanceWanted(4);
    need(!state.cache.lookup(a,demandEpoch,snapshot).wanted && state.cache.telemetry().wanted==0,
        "wanted TTL expires in actual cache and inbox");
    (void)state.cache.published(c,snapshot); // a is now the older eligible victim.
    offer(state,d,61);const auto imageD=waitPublished(state,d);
    need(!state.cache.published(a,snapshot) && state.cache.published(c,snapshot),
        "expired demand releases old entry to ordinary LRU eviction");
    byteOracle(state,d,imageD);
    const auto wanted=ViewerTextureInbox::allocateResourceToken();
    const auto normal=ViewerTextureInbox::allocateResourceToken();
    state.cache.clearWanted();
    need(state.cache.setWanted(202,demandEpoch,5,15,&wanted,1)==TextureCopyMiss::Ready,
        "new diagnostic owner installs bounded wanted source");
    offer(state,normal,73);offer(state,wanted,89,ViewerTextureSource::CpuReoffer);
    const auto accepted=state.cache.telemetry().acceptedUpdates;
    ok(state.cache.pump(1,2048),"one-job actual inbox/cache priority admission");
    need(state.cache.telemetry().acceptedUpdates==accepted+1,
        "one-job pump consumes only one actual source event");
    const auto selected=state.cache.lookup(wanted,demandEpoch,snapshot);
    need(selected.reason==TextureCopyMiss::Ready || selected.reason==TextureCopyMiss::PendingCopy ||
         selected.reason==TextureCopyMiss::PendingAdmission,"wanted event precedes older ordinary inbox work");
    need(selected.pendingRevision || selected.publishedRevision,
        "wanted priority has entered cache rather than remaining unknown inbox-only work");
    const auto priorityImage=waitPublished(state,wanted);
    const auto ready=state.cache.lookup(wanted,demandEpoch,snapshot);
    need(ready.reason==TextureCopyMiss::Ready && ready.source==ViewerTextureSource::CpuReoffer && ready.wanted,
        "typed ready diagnostic retains explicit CPU-reoffer source and wanted ownership");
    byteOracle(state,wanted,priorityImage);
    state.cache.clearWanted(202);
    need(!state.cache.lookup(wanted,demandEpoch,snapshot).wanted,"explicit capture end releases actual cache protection");
}

void pendingRemovalResetAndBackpressure(TestState& state)
{
    createDemandCache(state,1,2);
    const auto token=ViewerTextureInbox::allocateResourceToken();
    offer(state,token,101);const auto old=waitPublished(state,token);
    need(state.cache.setWanted(301,demandEpoch,1,100,&token,1)==TextureCopyMiss::Ready,"wanted version before DIRECT hold");
    NativeCopyConsumerLease lease;NativeCopyTextureView oldView;
    need(state.cache.acquire(token,old.revision,lease,oldView)==S_OK,"acquire N before its superseding upload");
    state.fixture.blockConsumer(1);
    const auto readOld=state.fixture.copyTexture(oldView.texture);CompletionPoint oldSignal;
    need(state.cache.seal(lease,oldSignal)==S_OK,"seal actual blocked DIRECT read of N");
    const auto nextRevision=offer(state,token,137);
    SkyTextureSnapshot snapshot;
    const auto queued=state.cache.lookup(token,demandEpoch,snapshot,nextRevision);
    need(queued.reason==TextureCopyMiss::PendingAdmission && queued.pendingRevision==nextRevision &&
        queued.publishedRevision==old.revision && !snapshot.resource,
        "exact queued N+1 is typed PendingAdmission before cache pump");
    need(state.cache.lookup(token,demandEpoch,snapshot,old.revision).reason==TextureCopyMiss::Ready &&
        snapshot.revision==old.revision,"queued N+1 preserves independently usable N");
    const auto newer=waitPublished(state,token,old.revision);
    need(newer.revision==nextRevision && state.cache.queue().telemetry().liveVersions==2,
        "N+1 publication retains N destination behind real DIRECT fence");
    const auto thirdRevision=offer(state,token,173);
    const auto evictions=state.cache.telemetry().evictions;
    ok(state.cache.pump(2,2048),"full actual version pool applies backpressure");
    const auto waiting=state.cache.lookup(token,demandEpoch,snapshot,thirdRevision);
    need(waiting.reason==TextureCopyMiss::PendingAdmission && waiting.pendingRevision==thirdRevision,
        "version pressure remains a pending source rather than fabricated CPU miss");
    need(state.cache.telemetry().evictions==evictions && state.cache.telemetry().backpressure>0 &&
        state.cache.lookup(token,demandEpoch,snapshot,newer.revision).reason==TextureCopyMiss::Ready,
        "backpressure never evicts protected entry or discards usable N+1");
    need(state.cache.lookup(token,demandEpoch+1,snapshot).reason==TextureCopyMiss::StaleEpoch,
        "wrong backend epoch cannot inspect current publication");
    state.inbox.remove(token);
    need(state.cache.lookup(token,demandEpoch,snapshot).reason==TextureCopyMiss::Removed,
        "queued explicit remove blocks publication immediately before pump");
    NativeCopyTextureTicket ticket;NativeCopyTextureView removedView;NativeCopyConsumerLease rejected;
    need(state.cache.view(token,newer.revision,ticket,removedView)==S_FALSE &&
        state.cache.acquire(token,newer.revision,rejected,removedView)==S_FALSE,
        "queued remove blocks new view and lease before event consumption");
    ok(state.cache.pump(2,2048),"consume explicit removal behind old DIRECT read");
    state.inbox.configure(false,demandEpoch);state.inbox.configure(true,demandEpoch);
    need(state.cache.lookup(token,demandEpoch,snapshot).reason==TextureCopyMiss::StaleEpoch,
        "same-epoch generation reset invalidates lookup before reset pump");
    offer(state,token,211);ok(state.cache.pump(2,2048),"reset cannot weaken retained explicit-removal tombstone");
    need(!state.cache.published(token,snapshot),"reset never resurrects old pending or explicitly removed texture");
    need(state.cache.queue().telemetry().liveVersions>=1,"old acquired N remains alive despite remove and reset");
    state.fixture.releaseConsumer();need(state.fixture.drain(),"retire real pre-remove DIRECT read");
    state.fixture.checkPixels(readOld,old);
    ok(state.cache.pump(0,0),"reclaim old versions only after actual DIRECT completion");
    need(!state.cache.published(token,snapshot) && state.cache.queue().telemetry().liveVersions==0,
        "no stale N+2 publication survives retirement and explicit removal");
    const auto missing=ViewerTextureInbox::allocateResourceToken();
    need(state.cache.lookup(missing,demandEpoch,snapshot).reason==TextureCopyMiss::NeedCpuPayload && !snapshot.resource,
        "genuine missing CPU payload stays explicit and cannot become ready by demand alone");
    need(state.cache.lookup(0,demandEpoch,snapshot).reason==TextureCopyMiss::InvalidRequest,
        "zero lifetime token has typed invalid diagnosis");
}
void boundedPoolIsNotFullScene()
{
    TextureDiagnosticPacket packet;
    for(std::size_t draw=0;draw<64;++draw)
    {
        const std::uint64_t token=9000+draw;
        (void)packet.consider(draw,&token,1,draw>=32);
    }
    need(packet.sourceDraws()==64 && packet.selectedDraws()==8 && packet.selectedIndex(0)==32 &&
        packet.skippedUnavailable()==32 && packet.skippedCapacity()==24,
        "whole pool beyond32 forms explicit partial packet never full-scene success");
}
}

int main(int argc,char** argv)
{
    std::filesystem::path output;bool gbv=false;
    for(int n=1;n<argc;++n)
    {
        const std::string arg=argv[n];
        if(arg=="--output" && n+1<argc)output=std::filesystem::u8path(argv[++n]);
        else if(arg=="--gpu-validation")gbv=true;
        else return 2;
    }
    if(output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path()))return 2;
    std::string adapter,failure,status="FAIL";int code=1;unsigned warnings=0;
    try
    {
        for(unsigned pass=0;pass<2;++pass)
        {
            TestOwner owner;auto& state=owner.get();std::string current;
            if(!state.fixture.initialize(gbv,current)){status="NOT_RUN";code=77;failure="Required hardware/debug/validation unavailable";break;}
            if(adapter.empty())adapter=current;
            need(adapter==current,"cache cases use the same actual hardware adapter");
            if(!pass)wantedEvictionAndPriority(state);else pendingRemovalResetAndBackpressure(state);
            need(owner.close(),"bounded final fixture cache and DIRECT retirement");
            warnings+=checkDebug(state.fixture.info());
            if(pass==1){boundedPoolIsNotFullScene();status="PASS";code=0;}
        }
    }
    catch(const std::exception& error){failure=error.what();}
    const std::string report="{\"schema\":\"firedodo-f1-texture-demand-gpu-v1\",\"status\":"+quote(status)+
        ",\"adapter\":"+quote(adapter)+",\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv?"true":"false")+
        ",\"failure\":"+quote(failure)+",\"validation_warnings\":"+std::to_string(warnings)+
        ",\"wanted_eviction_ttl_priority\":"+(code==0?"true":"false")+
        ",\"pending_preserves_published\":"+(code==0?"true":"false")+
        ",\"immediate_remove_and_reset_retention\":"+(code==0?"true":"false")+
        ",\"actual_version_backpressure\":"+(code==0?"true":"false")+
        ",\"full_scene_qualified\":false,\"viewer_executed\":false,\"scope\":\"Actual bounded COPY cache, DIRECT byte readback, demand and typed misses; no viewer, shader parity or performance certification\"}\n";
    try{writeNew(output,report);}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
    std::cout<<report;return code;
}
