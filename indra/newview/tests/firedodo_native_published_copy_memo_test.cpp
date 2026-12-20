// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Persistent complete-packet memo across sequential real PublishedCopy Once jobs.
// Reuse baseline helpers only; its renamed entry never executes here.
#define FIREDODO_PUBLISHED_COPY_ONCE_ENTRY firedodo_memo_reference_entry
#include "firedodo_native_published_copy_once_test.cpp"
#undef FIREDODO_PUBLISHED_COPY_ONCE_ENTRY

namespace
{
constexpr unsigned memoRasterRecords = 6, memoClearWarnings = 18;
struct MemoCase
{
    OnceOwner owner;
    bool prematureClose = false;
    OnceState& state() { return owner.get(); }
};
void createMemoCache(OnceState& state, bool tight = false)
{
    NativeCopyTextureCacheConfig config; config.slotCount = 1; config.uploadBytes = 32768;
    config.destinationBytes = 32*65536; config.cpuBytes = 131072; config.maxEntries = 16; config.maxVersions = 32;
    if (tight) { config.publishedOutputBytes = 2*65536; config.publishedOutputCount = 2; }
    need(state.actual.cache.create(state.actual.fixture.device(),state.actual.fixture.direct(),epoch,state.actual.inbox,config) == S_OK,"create isolated public cache with explicit memo producer budget");
    state.actual.cacheCreated = true; state.actual.inbox.configure(true,epoch); need(state.actual.cache.pump(1,0) == S_OK,"consume initial public reset without upload admission"); ensureProducer(state);
}
std::uint64_t outputBytes(OnceState& state, const std::vector<SkyTextureSnapshot>& sources)
{
    std::uint64_t bytes = 0;
    for (const auto& source : sources)
    {
        NativeTextureMipLayout layout; need(makeNativeTextureMipLayout(source.mips[0].width,source.mips[0].height,NativeTextureMipMode::FullChainAreaBox,layout),"derive expected full-chain output allocation layout");
        D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width = source.mips[0].width; desc.Height = source.mips[0].height;
        desc.DepthOrArraySize = 1; desc.MipLevels = static_cast<UINT16>(layout.count); desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; desc.SampleDesc.Count = 1; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        const auto allocation = state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&desc);
        need(allocation.SizeInBytes != UINT64_MAX && allocation.SizeInBytes >= layout.logicalBytes && allocation.SizeInBytes == 65536,"32x32 output uses real64KiB allocation for tight budget proof"); bytes += allocation.SizeInBytes;
    }
    return bytes;
}
NativeTextureFinalizePlan memoPlan() { NativeTextureFinalizePlan plan; plan.mipMode = NativeTextureMipMode::FullChainAreaBox; return plan; }
void seedMemo(OnceState& state, const std::vector<SkyTextureSnapshot>& sources)
{
    openSession(state); std::vector<NativeFinalizedTexture> hits;
    need(state.actual.cache.prepareDerivedPacket(sources,memoPlan(),true,outputBytes(state,sources),hits) == S_FALSE && hits.empty(),"cold complete packet misses before any source offer");
    for (const auto& source : sources) (void)waitOutput(state,enqueue(state,pinSource(state,source)));
    need(state.actual.cache.rememberDerivedPacket(sources,memoPlan(),state.outputs) == S_OK,"remember only complete authenticated producer output packet"); endSession(state);
    const auto cache = state.actual.cache.telemetry(); const auto producer = state.producer->telemetry();
    need(cache.derivedMemoAvailable && cache.derivedMemoOutputs == sources.size() && producer.memoRetainedOutputs == sources.size() &&
        producer.liveOutputs == sources.size() && !producer.borrowedSession,"memo outputs stay resident while completed component session really releases");
}
RetainedGrassOnceJob& memoAccept(OnceState& state, RetainedOnceKey id, const SkyTextureSnapshot& source,
    bool reuse = true, NativeFinalizedSamplingPolicy policy = NativeFinalizedSamplingPolicy::GeneratedTrilinear)
{
    auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
    auto config = configuration(policy); config.reuseCompletedOutputs = reuse;
    const auto sceneSource = scene(source,id.requestId); const auto view = camera(); const auto original = skyTextureContentRevision(source);
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,id,40,41,160,1,sceneSource,view,nullptr,nullptr,true,&config) == S_OK,"real Once accepts explicit memo flag with PublishedCopy and generation");
    config.reuseCompletedOutputs = !reuse;
    need(job.stats().textureMemoRequested == reuse && job.finalizedTextures() && job.finalizedTextures()->telemetry().reuseCompletedOutputs == reuse &&
        skyTextureContentRevision(job.request()->source()->textures()[0]) == original,"memo flag is latched and never rewrites captured source identity");
    return job;
}
void retained(RetainedGrassOnceJob& job, const SkyTextureSnapshot& source, NativeFinalizedTexture& output)
{
    need(job.finalizedTextures() && job.finalizedTextures()->retainCompletedOutput(source.resource,source.revision,output) == S_OK && output.valid(),"retain exact opaque completed publication for identity observation");
}
void inspectMemoDraw(OnceState& state, RetainedGrassOnceJob& job, bool hit)
{
    NativeCachedTextureLease raw; D3D12_SAMPLER_DESC draw{}; const auto textures = job.finalizedTextures()->telemetry();
    need(textures.reuseCompletedOutputs && textures.memoHit == hit && textures.memoStored && textures.tailObserved && textures.submittedTails == 1 && textures.unusedTails == 0 &&
        job.renderer() && job.renderer()->finalizedTextureView(0,raw) == S_OK && job.renderer()->finalizedDrawSampler(0,draw) == S_OK,
        "actual completed Once uses selected memo path and its own real DIRECT tail");
    need(raw.sampler.Filter == D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT && raw.sampler.MaxLOD == 0 && draw.Filter == D3D12_FILTER_MIN_MAG_MIP_LINEAR && draw.MaxLOD == 5 && raw.srv.Texture2D.MipLevels == 6,
        "memo preserves raw source sampler and complete output while derived draw stays trilinear");
    need(state.producer->telemetry().copy.copySubmissions == 0 && state.actual.cache.queue().telemetry().registeredConsumers == 2,"memo path adds no private COPY or consumer timeline");
}
Com<ID3D12Fence> prepareWithoutRaster(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id)
{
    auto gate = geometryGate(state,job); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.finalizedTextures()->telemetry().ready)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"geometry gate permits memo preparation without raster"); if (frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("memo prepared-output timeout"); Sleep(1); }
    need(!job.stats().gbufferSubmitted && !job.renderer(),"prepared memo owner records no hidden raster"); return gate;
}
void finishMemoParent(MemoCase& run)
{
    auto& state = run.state(); for (const auto& job : state.jobs) need(!job->created(),"all whole Jobs close before parent wrapper retirement");
    state.outputs.clear(); need(!state.session,"component session is released before parent close"); const auto start = GetTickCount64();
    for (;;)
    {
        const HRESULT hr = state.actual.cache.closeNonBlocking();
        if (hr == S_OK) { state.producer = nullptr; state.actual.cacheCreated = false; return; }
        need(hr == S_FALSE,"memo parent close is healthy pending or complete"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("memo parent close timeout"); Sleep(1);
    }
}
void pendingMemoParent(MemoCase& run)
{
    auto& state = run.state();
    for (unsigned n = 0; n < 3; ++n)
    {
        const HRESULT hr = state.actual.cache.closeNonBlocking();
        if (hr == S_OK) { state.producer = nullptr; state.actual.cacheCreated = false; run.prematureClose = true; }
        need(hr == S_FALSE,"active memo hit child retains parent producer/session during logical close");
        need(!state.actual.cache.queue().telemetry().closing && state.producer->telemetry().borrowedSession && !state.producer->telemetry().closing &&
            state.producer->failureReason() == S_OK && state.actual.cache.failureReason() == S_OK,"logical memo invalidation preserves actual child cancellation path");
    }
}
std::string sequentialHit(MemoCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); const auto idA = key(1001); auto& a = memoAccept(state,idA,source);
    need(!a.finalizedTextures()->telemetry().memoHit && state.actual.cache.queue().telemetry().sourcePins == 1,"cold Once uses one authenticated source pin");
    waitJob(state,a,idA); inspectMemoDraw(state,a,false); NativeFinalizedTexture opaqueA; retained(a,source,opaqueA); Com<ID3D12Fence> fenceA = a.finalizedTextures()->directFenceForTesting();
    const auto reference = control(state,cpuReference(source),idA); compare(state,a,reference); closeJob(a);
    need(fenceA->GetCompletedValue() == 1 && !state.producer->telemetry().borrowedSession && state.producer->telemetry().liveOutputs == 1 && state.actual.cache.telemetry().derivedMemoOutputs == 1,
        "first whole Job closes successfully with one authenticated memo allocation still resident");
    const auto before = state.producer->telemetry(); const auto beforeCache = state.actual.cache.telemetry(); const auto idB = key(1002); auto& b = memoAccept(state,idB,source);
    Com<ID3D12Fence> fenceB = b.finalizedTextures()->directFenceForTesting();
    need(fenceA.Get() != fenceB.Get() && fenceB->GetCompletedValue() == 0 && b.finalizedTextures()->telemetry().memoHit &&
        state.actual.cache.queue().telemetry().sourcePins == 0 && state.actual.cache.queue().telemetry().exclusiveReads == 0,
        "second Once memo hit creates distinct real DIRECT fence1 without borrowing source GPU input");
    waitJob(state,b,idB); inspectMemoDraw(state,b,true); NativeFinalizedTexture opaqueB; retained(b,source,opaqueB); compare(state,b,reference);
    const auto after = state.producer->telemetry();
    need(opaqueA.samePublication(opaqueB) && opaqueA.resource() == opaqueB.resource() && opaqueA.info().owner == opaqueB.info().owner && opaqueA.info().serial == opaqueB.info().serial &&
        opaqueA.info().revision == opaqueB.info().revision && fenceB->GetCompletedValue() == 1,
        "both actual rasters share identical opaque publication/resource while DIRECT completions are per Job");
    need(after.sourceCopy.copySubmissions == before.sourceCopy.copySubmissions && after.copy.copySubmissions == 0 && after.borrowedAdmissions == before.borrowedAdmissions &&
        after.postSubmissions == before.postSubmissions && after.baseDispatches == before.baseDispatches && after.mipDispatches == before.mipDispatches &&
        state.actual.cache.telemetry().derivedMemoHits == beforeCache.derivedMemoHits+1,"real second Once does zero input uploads, source conversions or mip dispatches");
    opaqueA.reset(); opaqueB.reset(); closeJob(b); finishMemoParent(run);
    return "{\"name\":\"sequential_exact_publication_hit\",\"completed\":true,\"actual_once_jobs\":2,\"cpu_controls\":1,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"same_publication\":true,\"same_resource_owner_serial\":true,\"distinct_direct_fences\":true,\"each_direct_tail\":1,\"first_close_with_memo_resident\":true,\"hit_source_pins\":0,\"hit_new_copy_or_dispatch\":0}";
}
std::string capturedWrapMiss(MemoCase& run)
{
    auto& state = run.state(); const auto original = publicTexture(state); seedMemo(state,{original});
    openSession(state); std::vector<NativeFinalizedTexture> hits; need(state.actual.cache.prepareDerivedPacket({original},memoPlan(),true,outputBytes(state,{original}),hits) == S_OK && hits.size() == 1,"observe seeded original publication without GPU work");
    const auto oldInfo = hits[0].info(); hits.clear(); endSession(state);
    auto changed = original; changed.u = changed.v = SkyTextureWrap::Repeat; const auto before = state.producer->telemetry(); const auto id = key(1010); auto& job = memoAccept(state,id,changed);
    need(!job.finalizedTextures()->telemetry().memoHit,"captured wrap changes complete-packet identity despite same public base image"); waitJob(state,job,id); inspectMemoDraw(state,job,false);
    NativeFinalizedTexture output; retained(job,changed,output); need(output.info().serial != oldInfo.serial && output.info().wrapU == SkyTextureWrap::Repeat &&
        state.producer->telemetry().postSubmissions == before.postSubmissions+1,"captured sampler miss builds a new publication with truthful metadata");
    const auto reference = control(state,cpuReference(changed),id); compare(state,job,reference); output.reset(); closeJob(job); finishMemoParent(run);
    return "{\"name\":\"captured_wrap_misses\",\"completed\":true,\"actual_once_jobs\":1,\"cpu_controls\":1,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"same_public_base\":true,\"new_publication\":true,\"captured_wrap_preserved\":true}";
}

void rejectLookup(OnceState& state, const SkyTextureSnapshot& source)
{
    std::vector<NativeFinalizedTexture> hits; const auto before = state.producer->telemetry();
    const auto hr = state.actual.cache.prepareDerivedPacket({source},memoPlan(),true,outputBytes(state,{source}),hits);
    need(hr != S_OK && hits.empty() && state.producer->telemetry().postSubmissions == before.postSubmissions &&
        state.producer->telemetry().borrowedAdmissions == before.borrowedAdmissions,"invalid or changed identity exposes no partial memo hit and schedules no GPU work");
}
std::string identityGuards(MemoCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); seedMemo(state,{source}); openSession(state);
    auto wrong = source; wrong.mips[0].bytes[0] ^= 255; std::vector<NativeFinalizedTexture> hits;
    const auto before = state.producer->telemetry();
    need(state.actual.cache.prepareDerivedPacket({wrong},memoPlan(),true,outputBytes(state,{wrong}),hits) == E_INVALIDARG && hits.empty() &&
        state.producer->telemetry().postSubmissions == before.postSubmissions,"same resource/revision with altered bytes is rejected before any memo hit or conversion"); endSession(state);
    for (unsigned reason = 0; reason < 3; ++reason)
    {
        auto cfg = configuration(NativeFinalizedSamplingPolicy::PreserveCaptured); cfg.reuseCompletedOutputs = true; bool generation = true;
        if (reason == 0) cfg.sourceMode = NativeFinalizedOnceTextureSource::FrozenCpu;
        if (reason == 1) generation = false;
        if (reason == 2) cfg.sourceMode = static_cast<NativeFinalizedOnceTextureSource>(2);
        auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
        const auto id = key(1020+reason); const auto packet = scene(source,id.requestId); const auto view = camera(); const auto admissions = state.producer->telemetry().borrowedAdmissions;
        need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,id,40,41,160,1,packet,view,nullptr,nullptr,generation,&cfg) == E_INVALIDARG &&
            !job.created() && !job.finalizedTextures() && state.producer->telemetry().borrowedAdmissions == admissions,
            "memo with FrozenCpu, missing generation or invalid source mode rejects before producer/Job ownership"); closeJob(job);
    }
    // A legal PublishedCopy caller with memo disabled must retain its cold path.
    const auto disabledId = key(1030); auto& disabled = memoAccept(state,disabledId,source,false,NativeFinalizedSamplingPolicy::PreserveCaptured);
    auto disabledGeometry = prepareWithoutRaster(state,disabled,disabledId);
    need(!disabled.finalizedTextures()->telemetry().memoHit && !disabled.finalizedTextures()->telemetry().memoStored && state.actual.cache.telemetry().derivedMemoOutputs == 0,
        "disabled PublishedCopy memo evicts idle retained packet and performs cold conversion without storing");
    ok(disabledGeometry->Signal(1),"release disabled-policy geometry"); closeJob(disabled);
    need(state.producer->telemetry().liveOutputs == 0 && state.producer->telemetry().memoRetainedOutputs == 0,"disabled mode preserves old no-resident-output session close behavior");
    for (unsigned field = 0; field < 3; ++field)
    {
        seedMemo(state,{source}); openSession(state); auto changed = source;
        if (field == 0) changed.filter = SkyTextureFilter::Point;
        if (field == 1) changed.role = SkyTextureRole::CloudCurrent;
        if (field == 2) changed.lastMip.reset();
        rejectLookup(state,changed); need(state.actual.cache.telemetry().derivedMemoOutputs == 0,"captured filter/role/lastMip change evicts the whole old packet before offers"); endSession(state);
    }
    seedMemo(state,{source}); const auto newer = publicTexture(state,source.resource,true); openSession(state); rejectLookup(state,newer); endSession(state);
    seedMemo(state,{newer}); openSession(state); state.actual.inbox.remove(newer.resource); rejectLookup(state,newer);
    need(state.actual.cache.pump(1,32768) == S_FALSE,"sole public cache consumes event-only Remove"); rejectLookup(state,newer); endSession(state);
    const auto resetSource = publicTexture(state); seedMemo(state,{resetSource}); openSession(state);
    state.actual.inbox.configure(false,epoch); state.actual.inbox.configure(true,epoch); rejectLookup(state,resetSource);
    need(state.actual.cache.pump(1,32768) == S_FALSE,"sole public cache consumes same-epoch generation reset"); rejectLookup(state,resetSource); endSession(state);
    const auto epochSource = publicTexture(state); seedMemo(state,{epochSource}); openSession(state); state.actual.inbox.configure(false,epoch+1); state.actual.inbox.configure(true,epoch+1); rejectLookup(state,epochSource); endSession(state);
    need(state.producer->failureReason() == S_OK && state.actual.cache.failureReason() == S_OK,"identity invalidation and rejected memo modes remain nonterminal"); finishMemoParent(run);
    return "{\"name\":\"identity_invalidation_and_optin_guards\",\"completed\":true,\"same_revision_wrong_bytes_rejected\":true,\"captured_filter_role_lastmip_miss\":true,\"new_revision_miss\":true,\"pending_and_consumed_remove_blocked\":true,\"pending_and_consumed_reset_blocked\":true,\"stale_epoch_blocked\":true,\"memo_requires_published_generation\":true,\"disabled_published_stays_cold\":true,\"rejections_schedule_no_gpu_work\":true,\"no_poison\":true}";
}
std::string wholePacketBudget(MemoCase& run)
{
    auto& state = run.state(); const auto a = publicTexture(state), b = publicTexture(state), c = publicTexture(state);
    seedMemo(state,{a,b}); const auto full = state.producer->telemetry();
    need(full.liveOutputs == 2 && full.outputBytes == 131072 && full.memoRetainedOutputs == 2 && state.actual.cache.telemetry().derivedMemoOutputs == 2,
        "two complete memo outputs exactly fill legitimate two-output128KiB producer budget");
    openSession(state); std::vector<NativeFinalizedTexture> hits;
    need(state.actual.cache.prepareDerivedPacket({b,a},memoPlan(),true,outputBytes(state,{b,a}),hits) == S_OK && hits.size() == 2 &&
        hits[0].info().sourceResource == b.resource && hits[1].info().sourceResource == a.resource,
        "complete packet lookup is order independent and returns opaque outputs in caller source order");
    need(state.actual.cache.rememberDerivedPacket({a,b},memoPlan(),hits) == E_INVALIDARG && state.actual.cache.telemetry().derivedMemoOutputs == 2,
        "authenticated producer tokens cannot be stored under the wrong logical source order"); hits.clear();
    const auto before = state.producer->telemetry();
    need(state.actual.cache.prepareDerivedPacket({a,c},memoPlan(),true,outputBytes(state,{a,c}),hits) == S_FALSE && hits.empty(),
        "overlapping packet A/C is a whole-packet miss, never a partial A hit");
    const auto evicted = state.producer->telemetry();
    need(evicted.liveOutputs == 0 && evicted.outputBytes == 0 && evicted.memoRetainedOutputs == 0 && state.actual.cache.telemetry().derivedMemoOutputs == 0 &&
        evicted.borrowedAdmissions == before.borrowedAdmissions && evicted.postSubmissions == before.postSubmissions,
        "entire prior memo and authenticated allowance evict before any new allocation/admission/dispatch");
    for (const auto& source : std::vector<SkyTextureSnapshot>{a,c}) (void)waitOutput(state,enqueue(state,pinSource(state,source)));
    need(state.actual.cache.rememberDerivedPacket({a,c},memoPlan(),state.outputs) == S_OK,"new complete packet fills cache after bounded eviction escape"); endSession(state);
    const auto after = state.producer->telemetry();
    need(after.borrowedAdmissions == before.borrowedAdmissions+2 && after.baseDispatches == before.baseDispatches+2 && after.mipDispatches == before.mipDispatches+10 &&
        after.outputPeakBytes <= 131072 && after.liveOutputs == 2 && after.memoRetainedOutputs == 2 && after.copy.copySubmissions == 0,
        "new whole packet completes under exact producer cap without partial reuse, overcommit or private COPY"); finishMemoParent(run);
    return "{\"name\":\"whole_packet_eviction_under_tight_budget\",\"completed\":true,\"producer_output_limit\":2,\"producer_byte_limit\":131072,\"old_outputs_before\":2,\"old_outputs_after_eviction\":0,\"new_outputs\":2,\"new_base_dispatches\":2,\"new_mip_dispatches\":10,\"evicted_before_admission\":true,\"partial_hit\":false,\"order_independent_full_hit\":true,\"wrong_token_source_rejected\":true,\"peak_within_cap\":true,\"private_source_copies\":0}";
}
std::string hotPreparedClose(MemoCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); seedMemo(state,{source}); const auto before = state.producer->telemetry(); const auto id = key(1040);
    auto& job = memoAccept(state,id,source,true,NativeFinalizedSamplingPolicy::PreserveCaptured); auto geometry = prepareWithoutRaster(state,job,id);
    auto* owner = job.finalizedTextures(); auto* request = job.request(); auto* bindings = owner->earlyBindingsForAdoption(); NativeCachedTextureLease raw; D3D12_SAMPLER_DESC draw{};
    need(owner->telemetry().memoHit && bindings && bindings->textureView(0,raw) == S_OK && bindings->drawSampler(0,draw) == S_OK && raw.fenceValue == 1 &&
        draw.Filter == D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT && draw.MaxLOD == 0 && raw.srv.Texture2D.MipLevels == 6,
        "draw-policy-only change hits same complete raw output but keeps PreserveCaptured effective sampler");
    NativeFinalizedTexture actual; retained(job,source,actual); std::vector<NativeFinalizedTexture> memo;
    need(state.actual.cache.prepareDerivedPacket({source},memoPlan(),true,outputBytes(state,{source}),memo) == S_OK && memo.size() == 1 && memo[0].samePublication(actual),
        "prepared hit imports identical memo publication into fresh Job cache"); actual.reset(); memo.clear();
    Com<ID3D12Fence> tail = owner->directFenceForTesting(); const auto bytes = state.producer->telemetry().outputBytes; state.actual.fixture.blockConsumer(2); pendingMemoParent(run);
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"hot prepared memo output retains actual unused DIRECT reservation");
    const auto held = owner->telemetry();
    need(held.unusedTails == 1 && held.submittedTails == 0 && !held.tailObserved && tail->GetCompletedValue() == 0 && job.finalizedTextures() == owner && job.request() == request &&
        state.producer->telemetry().outputBytes == bytes && bytes > 0 && state.producer->telemetry().postSubmissions == before.postSubmissions,
        "logical memo invalidation cannot free prepared output/session or rerun COMPUTE behind actual unused tail");
    state.actual.fixture.releaseConsumer(); ok(geometry->Signal(1),"release memo prepared geometry"); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"real unused tail completes before hot output retirement"); closeJob(job);
    need(!job.stats().gbufferSubmitted && !job.stats().readbacksVerified && !state.producer->telemetry().borrowedSession,"prepared memo cancellation invents no raster or verified completion"); finishMemoParent(run);
    return "{\"name\":\"hot_prepared_policy_and_unused_tail_close\",\"completed\":true,\"memo_hit\":true,\"same_publication\":true,\"draw_policy_independent\":true,\"draw_max_lod\":0,\"generated_levels\":6,\"parent_close_i32\":[1,1,1],\"child_close_i32\":[1,1,1],\"raster_recorded\":false,\"tail_before_release\":0,\"tail_after_release\":1,\"unused_tails\":1,\"output_and_session_retained\":true,\"no_new_compute\":true}";
}
std::string hotRasterClose(MemoCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); seedMemo(state,{source}); const auto before = state.producer->telemetry(); const auto id = key(1050);
    auto& job = memoAccept(state,id,source); need(job.finalizedTextures()->telemetry().memoHit,"dedicated pending raster starts from a warm memo hit");
    state.actual.fixture.blockConsumer(2); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"hot raster submits only through real Once stages"); if (frame >= 160 || GetTickCount64()-start >= 45000) throw std::runtime_error("hot memo raster timeout"); Sleep(1); }
    ++state.rasterRecords; auto* owner = job.finalizedTextures(); auto* renderer = job.renderer(); auto* request = job.request(); Com<ID3D12Fence> tail = owner->directFenceForTesting(); const auto bytes = state.producer->telemetry().outputBytes;
    need(tail->GetCompletedValue() == 0 && owner->telemetry().submittedTails == 1 && !job.stats().readbacksVerified,"hot actual raster and own DIRECT tail1 really remain gated"); pendingMemoParent(run);
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"hot actual DIRECT use retains output despite logical memo eviction");
    need(job.renderer() == renderer && job.request() == request && job.finalizedTextures() == owner && state.producer->telemetry().outputBytes == bytes && bytes > 0 &&
        state.producer->telemetry().postSubmissions == before.postSubmissions && state.producer->telemetry().sourceCopy.copySubmissions == before.sourceCopy.copySubmissions,
        "in-flight hit retains immutable output and has no hidden COPY or COMPUTE resubmission");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"actual memo raster and independent owned tail retire after release"); closeJob(job);
    need(job.result() == NativeOnceResult::Failed && !job.stats().readbacksVerified && !state.producer->telemetry().borrowedSession,"cancelled hot raster returns session without fake verified success"); finishMemoParent(run);
    return "{\"name\":\"hot_raster_direct_pending_close\",\"completed\":true,\"memo_hit\":true,\"raster_recorded\":true,\"parent_close_i32\":[1,1,1],\"child_close_i32\":[1,1,1],\"tail_before_release\":0,\"tail_after_release\":1,\"submitted_tails\":1,\"all_output_owners_retained\":true,\"no_new_copy_or_compute\":true,\"no_fake_verified_success\":true}";
}
struct MemoDiagnostics
{
    std::uint64_t errors = 0, corruptions = 0, warnings = 0, unexpected = 0, discarded = 0;
    std::vector<std::string> messages;
    std::string json() const
    {
        std::ostringstream out; out << "{\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings <<
            ",\"unexpected_warnings\":" << unexpected << ",\"discarded\":" << discarded << ",\"expected_id820_warnings\":" << memoClearWarnings << ",\"messages\":[";
        for (std::size_t n = 0; n < messages.size(); ++n) { if (n) out << ','; out << messages[n]; } out << "]}"; return out.str();
    }
};
void collectMemoDiagnostics(ID3D12InfoQueue* info, unsigned family, unsigned expected, MemoDiagnostics& all)
{
    const auto count = info->GetNumStoredMessages(); const auto discarded = info->GetNumMessagesDiscardedByMessageCountLimit();
    need(count <= 8192 && !discarded,"complete bounded diagnostics are collected only after actual family cleanup"); all.discarded += discarded;
    std::uint64_t warnings = 0;
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(index,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("invalid memo diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        if (FAILED(info->GetMessage(index,message,&size))) throw std::runtime_error("memo diagnostic read failed");
        std::ostringstream row; row << "{\"family\":" << family << ",\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) <<
            ",\"category\":" << static_cast<unsigned>(message->Category) << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}'; all.messages.push_back(row.str());
        all.errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; all.corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING)
        { ++warnings; ++all.warnings; all.unexpected += message->ID != D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE || message->Category != D3D12_MESSAGE_CATEGORY_EXECUTION; }
    }
    need(!all.errors && !all.corruptions && !all.unexpected && warnings == expected,"only declared raster family emits its three known clear-value warnings");
    // Native debug storage can survive a scoped device release; preserve and
    // validate every message above before resetting storage for the next case.
    info->ClearStoredMessages();
    need(info->GetNumStoredMessages() == 0,"serialized and validated diagnostics leave no messages to replay into the next family");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string failure, status = "FAIL"; int code = 1; std::vector<std::string> families, adapters; MemoDiagnostics debug; unsigned rasters = 0;
    bool cleaned = true, terminalSkipped = false;
    try
    {
        for (unsigned family = 0; family < 6; ++family)
        {
            MemoCase run; auto& state = run.state(); std::string adapter;
            if (!state.actual.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; break; }
            adapters.push_back(adapter);
            try
            {
                createMemoCache(state,family == 3);
                const auto row = family == 0 ? sequentialHit(run) : family == 1 ? capturedWrapMiss(run) : family == 2 ? identityGuards(run) : family == 3 ? wholePacketBudget(run) : family == 4 ? hotPreparedClose(run) : hotRasterClose(run);
                need(!state.actual.cacheCreated && !state.producer && state.close(),"child/session/parent lifecycle and complete test cleanup finish before diagnostics");
                const unsigned expected = family == 0 ? 3u : family == 1 ? 2u : family == 5 ? 1u : 0u;
                need(state.rasterRecords == expected,"exact per-family raster inventory"); rasters += state.rasterRecords;
                collectMemoDiagnostics(state.actual.fixture.info(),family,expected*3,debug); families.push_back(row);
            }
            catch (...)
            {
                const bool terminalBefore = run.prematureClose || state.terminal();
                const bool closed = !terminalBefore && state.close();
                const bool terminal = terminalBefore || !closed || state.terminal();
                cleaned = closed; terminalSkipped = terminal || !closed;
                if (!closed) run.owner.quarantine(); throw;
            }
        }
        if (families.size() == 6)
        {
            need(rasters == memoRasterRecords && debug.warnings == memoClearWarnings,"six actual rasters and exactly eighteen declared clear warnings in six independent states");
            status = "PASS"; code = 0;
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    std::ostringstream names; for (std::size_t n = 0; n < adapters.size(); ++n) { if (n) names << ','; names << quote(adapters[n]); }
    const auto report = "{\"schema\":\"firedodo-native-published-copy-memo-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapters.empty() ? "" : adapters.front())+
        ",\"adapters\":["+names.str()+"],\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+
        ",\"process_id\":"+std::to_string(GetCurrentProcessId())+",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"expected_cache_states\":6,\"completed_cache_states\":"+std::to_string(families.size())+",\"baseline_entry_executed\":false,\"lighting_requested\":false,\"raw_wrapper_destroyed_with_live_child\":false,\"private_source_copies\":0,\"families\":["+rows.str()+
        "],\"raster_recordings\":"+std::to_string(rasters)+",\"cleanup_complete\":"+(cleaned ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
