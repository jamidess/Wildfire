// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Idle memo ownership trim under injected policy samples; no OS exhaustion.
// The inherited reference entry is compiled only, never called by this test.
#define FIREDODO_PUBLISHED_COPY_ONCE_ENTRY firedodo_pressure_reference_entry
#include "firedodo_native_published_copy_once_test.cpp"
#undef FIREDODO_PUBLISHED_COPY_ONCE_ENTRY
#include "../firedodo_gpu_budget_pressure.h"

namespace
{
constexpr unsigned pressureRasterRecords = 2, pressureClearWarnings = 6;
constexpr std::uint64_t MiB = 1024ull*1024;
struct PressureCase { OnceOwner owner; OnceState& state() { return owner.get(); } };
NativeTextureFinalizePlan pressurePlan() { NativeTextureFinalizePlan plan; plan.mipMode = NativeTextureMipMode::FullChainAreaBox; return plan; }
void pressureCache(OnceState& state)
{
    createPublicCache(state); ensureProducer(state);
    need(!state.actual.cache.derivedMemoBudgetTracking(),"budget tracking starts only after explicit memo reuse admission");
}
std::uint64_t pressureOutputBytes(OnceState& state, const SkyTextureSnapshot& source)
{
    D3D12_RESOURCE_DESC desc{}; desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width = source.mips[0].width;
    desc.Height = source.mips[0].height; desc.DepthOrArraySize = 1; desc.MipLevels = 6; desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    desc.SampleDesc.Count = 1; desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    const auto allocation = state.actual.fixture.device()->GetResourceAllocationInfo(0,1,&desc);
    need(source.mips[0].width == 32 && source.mips[0].height == 32 && allocation.SizeInBytes == 65536,
        "bounded32x32 full-chain output has one real64KiB allocation"); return allocation.SizeInBytes;
}
void pressureSeed(OnceState& state, const SkyTextureSnapshot& source)
{
    openSession(state); std::vector<NativeFinalizedTexture> hits;
    need(state.actual.cache.prepareDerivedPacket({source},pressurePlan(),true,pressureOutputBytes(state,source),hits) == S_FALSE && hits.empty(),
        "explicit cold memo admission starts scoped policy tracking before offering a source");
    (void)waitOutput(state,enqueue(state,pinSource(state,source)));
    need(state.actual.cache.rememberDerivedPacket({source},pressurePlan(),state.outputs) == S_OK,"seed one authenticated complete memo packet"); endSession(state);
    const auto cache = state.actual.cache.telemetry(); const auto producer = state.producer->telemetry();
    need(state.actual.cache.derivedMemoBudgetTracking() && cache.derivedMemoBudgetTracking && cache.derivedMemoAvailable && cache.derivedMemoOutputs == 1 &&
        producer.memoRetainedOutputs == 1 && producer.liveOutputs == 1 && producer.outputBytes == 65536 && !producer.borrowedSession,
        "seed session fully releases while one shared memo allocation remains resident");
}
firedodo_gpu::BudgetSnapshot injected(OnceState& state, std::uint64_t serial, bool pressure = false)
{
    const auto luid = state.actual.fixture.device()->GetAdapterLuid(); firedodo_gpu::BudgetSnapshot sample;
    sample.attempted = sample.scopeValid = sample.luidKnown = true; sample.backendEpoch = epoch; sample.serial = serial;
    sample.frame = static_cast<std::uint32_t>(serial); sample.nodeIndex = 0; sample.luidLow = luid.LowPart; sample.luidHigh = luid.HighPart;
    sample.stage = "INJECTED_POLICY_SAMPLE"; sample.result = S_OK; sample.ageSeconds = 0;
    sample.local.known = true; sample.local.result = S_OK; sample.local.budgetBytes = 1024*MiB; sample.local.usageBytes = pressure ? 1025*MiB : 512*MiB;
    return sample;
}
void enterPressure(OnceState& state)
{
    need(state.actual.cache.observeDerivedMemoBudget(injected(state,100,true)) == S_OK,"fresh injected overbudget sample is accepted in actual cache/device scope");
    const auto stats = state.actual.cache.telemetry();
    need(stats.memoPressureSampleValid && stats.memoPressureActive && stats.memoPressureSerial == 100 && stats.memoPressureContextUid == state.actual.cache.queue().copyTimeline().identity && stats.memoTrimPending && !stats.memoRetentionAllowed,
        "actionable pressure requests trim and suppresses retention without inferring GPU completion");
}
void deferred(OnceState& state)
{
    const auto before = state.actual.cache.telemetry(); const auto producer = state.producer->telemetry();
    for (unsigned n = 0; n < 3; ++n) need(state.actual.cache.trimDerivedMemoNonBlocking() == S_FALSE,"active borrowed session defers each explicit nonblocking trim");
    const auto after = state.actual.cache.telemetry(); const auto held = state.producer->telemetry();
    need(after.memoTrimPending && after.memoTrimDeferred >= before.memoTrimDeferred+3 && after.memoTrimCount == before.memoTrimCount &&
        after.derivedMemoOutputs == before.derivedMemoOutputs && after.derivedMemoBytes == before.derivedMemoBytes &&
        held.outputBytes == producer.outputBytes && held.memoRetainedOutputs == producer.memoRetainedOutputs && held.borrowedSession && !held.poisoned,
        "deferral preserves memo registration, physical charges and actual producer session");
}
void trimmed(OnceState& state, std::uint64_t physicalBytes = 0)
{
    const auto before = state.actual.cache.telemetry();
    need(state.actual.cache.trimDerivedMemoNonBlocking() == S_OK,"idle explicit trim drops only completed memo ownership");
    const auto after = state.actual.cache.telemetry(); const auto producer = state.producer->telemetry();
    need(!after.memoTrimPending && after.derivedMemoOutputs == 0 && after.derivedMemoBytes == 0 && !after.derivedMemoAvailable &&
        after.memoTrimCount == before.memoTrimCount+1 && after.memoTrimLastOwnedBytesDropped == 65536 && after.memoTrimLastOutputsDropped == 1 &&
        after.memoCurrentProducerBytes == physicalBytes && producer.outputBytes == physicalBytes && producer.memoRetainedOutputs == 0 && !producer.borrowedSession,
        "ownership bytes dropped are distinguished from allocation bytes still held by other owners");
    need(state.actual.cache.trimDerivedMemoNonBlocking() == S_OK && state.actual.cache.telemetry().memoTrimCount == after.memoTrimCount,
        "repeated idle trim is idempotent without new eviction or GPU work");
}
RetainedGrassOnceJob& pressureAccept(OnceState& state, RetainedOnceKey id, const SkyTextureSnapshot& source)
{
    auto owned = std::make_unique<RetainedGrassOnceJob>(); auto& job = *owned; state.jobs.push_back(std::move(owned));
    auto config = configuration(NativeFinalizedSamplingPolicy::GeneratedTrilinear); config.reuseCompletedOutputs = true;
    const auto packet = scene(source,id.requestId); const auto view = camera();
    need(job.accept(state.actual.fixture.device(),state.actual.fixture.direct(),state.actual.cache,state.actual.inbox,id,40,41,160,1,packet,view,nullptr,nullptr,true,&config) == S_OK &&
        job.finalizedTextures() && job.finalizedTextures()->telemetry().memoHit && job.stats().textureMemoRequested,
        "actual Once imports warm opaque memo into its own fresh DIRECTfence1 before pressure"); return job;
}
Com<ID3D12Fence> pressurePrepare(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id)
{
    auto geometry = geometryGate(state,job); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.finalizedTextures()->telemetry().ready)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"geometry gate permits real memo preparation without raster"); if (frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("pressure prepared timeout"); Sleep(1); }
    need(!job.stats().gbufferSubmitted && !job.renderer() && !job.finalizedTextures()->telemetry().tailIssued,"prepared hit has not invented raster or DIRECT completion"); return geometry;
}
void finishRecorded(OnceState& state, RetainedGrassOnceJob& job, RetainedOnceKey id, std::uint64_t frame)
{
    const auto start = GetTickCount64();
    for (;;)
    {
        const auto result = poll(state,job,id,frame++);
        if (GetTickCount64()-start >= 45000 || (result != NativeOnceResult::Submitted && frame >= 160) ||
            (result != NativeOnceResult::Pending && result != NativeOnceResult::Submitted)) throw std::runtime_error("pressure recorded Once completion timeout");
        if (result == NativeOnceResult::Submitted) break; Sleep(1);
    }
    need(job.stats().passed && job.stats().readbacksVerified && job.stats().gbufferVerified && !job.stats().lightingRequested,
        "previously gated actual raster completes and verifies without optional lighting");
}
std::string actualBudgetQuery(OnceState& state)
{
    const auto luid = state.actual.fixture.device()->GetAdapterLuid(); Com<IDXGIFactory4> factory; Com<IDXGIAdapter3> adapter; DXGI_QUERY_VIDEO_MEMORY_INFO memory{};
    HRESULT factoryHr = CreateDXGIFactory1(IID_PPV_ARGS(&factory)); HRESULT adapterHr = E_PENDING, queryHr = E_PENDING;
    if (SUCCEEDED(factoryHr)) adapterHr = factory->EnumAdapterByLuid(luid,IID_PPV_ARGS(&adapter));
    if (SUCCEEDED(adapterHr)) queryHr = adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&memory);
    std::ostringstream out; out << "{\"kind\":\"ACTUAL_READ_ONLY_DXGI_QUERY\",\"device_luid_low\":" << luid.LowPart << ",\"device_luid_high\":" << luid.HighPart <<
        ",\"node\":0,\"local_segment\":true,\"factory_hr_i32\":" << static_cast<std::int32_t>(factoryHr) << ",\"adapter_hr_i32\":" << static_cast<std::int32_t>(adapterHr) <<
        ",\"query_hr_i32\":" << static_cast<std::int32_t>(queryHr) << ",\"query_calls\":" << (SUCCEEDED(adapterHr) ? 1 : 0) << ",\"known\":" << (SUCCEEDED(queryHr) ? "true" : "false") <<
        ",\"budget_bytes\":" << memory.Budget << ",\"usage_bytes\":" << memory.CurrentUsage << ",\"used_as_injected_pressure\":false,\"os_exhaustion_requested\":false}"; return out.str();
}
std::string idleTrim(PressureCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); pressureSeed(state,source);
    need(state.actual.cache.setWanted(ownerId,epoch,40,160,&source.resource,1) == TextureCopyMiss::Ready,"source remains demanded independently of derived memo retention");
    NativeCopyTextureTicket original; NativeCopyTextureView view;
    need(state.actual.cache.view(source.resource,source.revision,original,view) == S_OK,"capture actual current public source identity");
    const auto before = state.producer->telemetry();
    need(state.actual.cache.observeDerivedMemoBudget(injected(state,1)) == S_OK && state.actual.cache.trimDerivedMemoNonBlocking() == S_OK &&
        state.actual.cache.telemetry().derivedMemoOutputs == 1,"healthy sample keeps warm memo without manufactured pressure");
    for (unsigned reason = 0; reason < 3; ++reason)
    {
        auto invalid = injected(state,2,true); if (reason == 0) invalid.local.known = false; if (reason == 1) invalid.ageSeconds = 6.0001; if (reason == 2) ++invalid.backendEpoch;
        need(state.actual.cache.observeDerivedMemoBudget(invalid) == S_FALSE && state.actual.cache.trimDerivedMemoNonBlocking() == S_OK &&
            state.actual.cache.telemetry().derivedMemoOutputs == 1,"unknown stale or wrong-scope sample cannot request idle eviction");
    }
    enterPressure(state); need(state.actual.cache.pump(0,0) == S_OK && state.actual.cache.telemetry().derivedMemoOutputs == 1,"poll-only public pump does not implicitly evict pending memo"); trimmed(state);
    SkyTextureSnapshot current; NativeCopyTextureTicket afterTicket; NativeCopyTextureView afterView;
    need(state.actual.cache.lookup(source.resource,epoch,current).wanted && current.revision == source.revision && skyTextureContentRevision(current) == skyTextureContentRevision(source) &&
        state.actual.cache.view(source.resource,source.revision,afterTicket,afterView) == S_OK && afterView.texture == view.texture &&
        afterTicket.owner == original.owner && afterTicket.deviceEpoch == original.deviceEpoch && afterTicket.serial == original.serial && afterTicket.resource == original.resource && afterTicket.revision == original.revision,
        "idle derived trim leaves exact public publication CPU bytes physical source and wanted demand intact");
    const auto after = state.producer->telemetry();
    need(after.postSubmissions == before.postSubmissions && after.sourceCopy.copySubmissions == before.sourceCopy.copySubmissions && after.copy.copySubmissions == 0,
        "idle trim itself submits no public/private COPY or COMPUTE");
    openSession(state); std::vector<NativeFinalizedTexture> hits;
    need(state.actual.cache.prepareDerivedPacket({source},pressurePlan(),true,pressureOutputBytes(state,source),hits) == S_FALSE && hits.empty(),"pressure suppresses memo hit without denying normal cold generation");
    const auto output = waitOutput(state,enqueue(state,pinSource(state,source))); readAllMips(state,output,source);
    need(state.actual.cache.rememberDerivedPacket({source},pressurePlan(),state.outputs) == S_FALSE && state.actual.cache.telemetry().derivedMemoOutputs == 0,"active pressure suppresses re-retention after successful generation"); endSession(state);
    const auto rebuilt = state.producer->telemetry();
    need(rebuilt.baseDispatches == before.baseDispatches+1 && rebuilt.mipDispatches == before.mipDispatches+5 && rebuilt.sourceCopy.copySubmissions == before.sourceCopy.copySubmissions &&
        rebuilt.copy.copySubmissions == 0 && rebuilt.outputBytes == 0,"cold rebuild uses existing public source and all tracked allocation retires after real completion");
    return "{\"name\":\"idle_trim_preserves_source_and_rebuilds\",\"completed\":true,\"healthy_invalid_keep\":true,\"explicit_trim_only\":true,\"public_identity_and_demand_preserved\":true,\"trim_submits_no_gpu_work\":true,\"normal_generation_allowed\":true,\"pressure_suppresses_retention\":true,\"full_chain_texels\":1365,\"rgba_scalar_components\":5460,\"all_mip_float_bits_equal\":true,\"new_base_dispatches\":1,\"new_mip_dispatches\":5,\"private_source_copies\":0}";
}
std::string neutralDeferred(PressureCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); pressureSeed(state,source); openSession(state); std::vector<NativeFinalizedTexture> hits;
    need(state.actual.cache.prepareDerivedPacket({source},pressurePlan(),true,pressureOutputBytes(state,source),hits) == S_OK && hits.size() == 1,"capture authenticated memo in active source session");
    const auto packet = pinSource(state,source); const auto before = state.producer->telemetry(); enterPressure(state); deferred(state);
    for (unsigned reason = 0; reason < 3; ++reason)
    {
        auto invalid = injected(state,101); if (reason == 0) invalid.local.known = false; if (reason == 1) invalid.ageSeconds = 6.0001; if (reason == 2) invalid.serial = 99;
        need(state.actual.cache.observeDerivedMemoBudget(invalid) == S_FALSE && state.actual.cache.telemetry().memoPressureActive && state.actual.cache.telemetry().memoTrimPending,
            "unknown stale or regressed sample preserves prior pressure and sticky deferred trim");
    }
    for (std::uint64_t serial = 101; serial <= 103; ++serial) need(state.actual.cache.observeDerivedMemoBudget(injected(state,serial)) == S_OK,"three genuinely new healthy samples permit controller recovery");
    const auto recovered = state.actual.cache.telemetry();
    need(!recovered.memoPressureActive && recovered.memoTrimPending && recovered.memoRetentionAllowed && recovered.memoPressureSerial == 103 &&
        state.actual.cache.rememberDerivedPacket({source},pressurePlan(),hits) == S_FALSE,"healthy recovery cannot cancel sticky pending ownership trim or republish memo");
    need(state.actual.cache.queue().telemetry().sourcePins == 1 && state.producer->telemetry().postSubmissions == before.postSubmissions && state.producer->telemetry().outputBytes == before.outputBytes,
        "neutral pin session and memo allocation remain physically retained without Execute");
    hits.clear(); need(state.packets[packet].cancel() == S_OK,"cancel exact neutral source pin through live owner"); endSession(state); trimmed(state);
    need(state.actual.cache.telemetry().memoRetentionAllowed && state.actual.cache.queue().telemetry().sourcePins == 0,"idle cleanup clears sticky trim and healthy policy may retain again");
    return "{\"name\":\"neutral_pin_and_sticky_recovery_defer\",\"completed\":true,\"trim_i32\":[1,1,1],\"source_pin_retained\":true,\"invalid_samples_preserve_pending\":true,\"three_healthy_samples\":3,\"recovery_does_not_cancel_pending\":true,\"remember_suppressed_until_clear\":true,\"no_new_post\":true,\"cancel_then_trim\":true}";
}
std::string computeDeferred(PressureCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); pressureSeed(state,source); openSession(state);
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"independent COMPUTE pressure gate"); state.postGates.push_back(gate);
    ok(state.producer->postQueue()->Wait(gate.Get(),1),"hold actual COMPUTE work without signalling a completion-authority fence");
    const auto before = state.producer->telemetry(); const auto ticket = enqueue(state,pinSource(state,source)); const auto start = GetTickCount64();
    while (state.producer->telemetry().postSubmissions == before.postSubmissions)
    { need(state.producer->pump(0,1) == S_OK,"submit borrowed conversion behind real COMPUTE gate"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("pressure COMPUTE submit timeout"); Sleep(1); }
    need(state.actual.cache.queue().telemetry().exclusiveReads == 1 && state.producer->telemetry().postCompletions == before.postCompletions && state.producer->telemetry().outputBytes == 2*65536,
        "actual pending COMPUTE owns exclusive source plus new output while old memo stays resident"); enterPressure(state); deferred(state);
    for (unsigned n = 0; n < 3; ++n) need(state.producer->cancelAndObserve(state.tickets[ticket]) == S_FALSE,"pending actual COMPUTE cannot be cancelled as already retired");
    need(state.actual.cache.queue().telemetry().exclusiveReads == 1 && state.producer->telemetry().memoRetainedOutputs == 1,"cancellation retains original source protection and memo registry");
    ok(gate->Signal(1),"release only test COMPUTE gate"); const auto drainStart = GetTickCount64();
    for (;;)
    {
        need(state.producer->poll() == S_OK,"observe actual COMPUTE completion"); const auto hr = state.producer->cancelAndObserve(state.tickets[ticket]);
        if (hr == S_OK) { state.tickets[ticket] = {}; break; } need(hr == S_FALSE,"normal pending cancellation status");
        if (GetTickCount64()-drainStart >= 5000) throw std::runtime_error("pressure COMPUTE cancel timeout"); Sleep(1);
    }
    endSession(state); need(state.actual.cache.queue().telemetry().exclusiveReads == 0,"only observed COMPUTE completion releases exclusive read"); trimmed(state);
    return "{\"name\":\"actual_compute_pending_defers_trim\",\"completed\":true,\"trim_i32\":[1,1,1],\"cancel_i32\":[1,1,1],\"actual_compute_pending\":true,\"source_output_and_registry_retained\":true,\"actual_completion_before_trim\":true,\"no_completion_fence_signal\":true}";
}
std::string preparedDeferred(PressureCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); pressureSeed(state,source); const auto id = key(1103); auto& job = pressureAccept(state,id,source);
    auto geometry = pressurePrepare(state,job,id); auto* owner = job.finalizedTextures(); auto* request = job.request(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    state.actual.fixture.blockConsumer(2); enterPressure(state); deferred(state);
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"prepared hit retains unused real DIRECT reservation while its tail is gated");
    need(owner->telemetry().unusedTails == 1 && !owner->telemetry().tailObserved && tail->GetCompletedValue() == 0 && job.finalizedTextures() == owner && job.request() == request &&
        state.producer->telemetry().outputBytes == 65536 && state.producer->telemetry().borrowedSession && !job.stats().gbufferSubmitted,
        "logical pressure cannot free private typed output before actual unused tail"); deferred(state);
    state.actual.fixture.releaseConsumer(); ok(geometry->Signal(1),"release prepared geometry gate"); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"actual owned unused tail completes after real queue release"); closeJob(job); trimmed(state);
    need(!job.stats().readbacksVerified && !job.stats().gbufferSubmitted,"prepared cancellation invents neither draw nor verified completion");
    return "{\"name\":\"prepared_unused_direct_tail_defers_trim\",\"completed\":true,\"trim_i32\":[1,1,1],\"child_close_i32\":[1,1,1],\"tail_before\":0,\"tail_after\":1,\"unused_tails\":1,\"output_session_and_request_retained\":true,\"raster_recorded\":false,\"no_fake_verified_success\":true}";
}
std::string rasterDeferred(PressureCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); pressureSeed(state,source); const auto before = state.producer->telemetry(); const auto id = key(1104);
    auto& job = pressureAccept(state,id,source); state.actual.fixture.blockConsumer(2); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"hot actual Once reaches real raster submission"); if (frame >= 160 || GetTickCount64()-start >= 45000) throw std::runtime_error("pressure actual raster timeout"); Sleep(1); }
    ++state.rasterRecords; auto* owner = job.finalizedTextures(); auto* renderer = job.renderer(); Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(owner->telemetry().submittedTails == 1 && tail->GetCompletedValue() == 0 && !job.stats().readbacksVerified,"actual hot raster and its own tail1 really remain blocked"); enterPressure(state); deferred(state);
    need(job.finalizedTextures() == owner && job.renderer() == renderer && owner->telemetry().memoHit && state.producer->telemetry().outputBytes == 65536 &&
        state.producer->telemetry().postSubmissions == before.postSubmissions && state.producer->telemetry().sourceCopy.copySubmissions == before.sourceCopy.copySubmissions,
        "pressure cannot evict actual private DIRECT use or introduce hidden input GPU work");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"real output use and own DIRECTtail1 complete"); finishRecorded(state,job,id,frame);
    const auto reference = control(state,cpuReference(source),id); compare(state,job,reference);
    NativeCachedTextureLease raw; D3D12_SAMPLER_DESC sampler{};
    need(job.renderer()->finalizedTextureView(0,raw) == S_OK && job.renderer()->finalizedDrawSampler(0,sampler) == S_OK && raw.sampler.MaxLOD == 0 &&
        raw.sampler.Filter == D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT && raw.srv.Texture2D.MipLevels == 6 && sampler.MaxLOD == 5 && sampler.Filter == D3D12_FILTER_MIN_MAG_MIP_LINEAR,
        "successful raster preserves raw captured sampler and packet-local full-chain draw policy"); raw = {}; closeJob(job); trimmed(state);
    need(job.stats().readbacksVerified && job.stats().passed,"idle trim after actual retirement does not rewrite genuine successful result");
    return "{\"name\":\"actual_direct_pending_defers_then_verifies\",\"completed\":true,\"trim_i32\":[1,1,1],\"tail_before\":0,\"tail_after\":1,\"submitted_tails\":1,\"memo_hit\":true,\"no_new_input_copy_or_post\":true,\"all_pixel_bits_equal\":true,\"planes\":4,\"pixels_per_plane\":256,\"pixel_pairs\":1024,\"raw_and_draw_sampler_preserved\":true,\"actual_success_before_trim\":true}";
}
std::string externalOwnership(PressureCase& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); pressureSeed(state,source); openSession(state); std::vector<NativeFinalizedTexture> hits;
    need(state.actual.cache.prepareDerivedPacket({source},pressurePlan(),true,pressureOutputBytes(state,source),hits) == S_OK && hits.size() == 1,"export exact memo publication for independent CPU-owned lifetime observation");
    NativeFinalizedTexture observation = std::move(hits[0]); hits.clear(); endSession(state); const auto before = state.producer->telemetry();
    NativeCopyConsumerLease lease; NativeCopyTextureView view;
    need(state.actual.cache.acquire(source.resource,source.revision,lease,view) == S_OK,"acquire genuine still-current public source DIRECT permission");
    state.actual.fixture.blockConsumer(2); const auto read = state.actual.fixture.copyTexture(view.texture); CompletionPoint point;
    need(state.actual.cache.seal(lease,point) == S_OK && point.valid() && point.timeline == state.actual.cache.consumerKey(),"real public source read is sealed on the actual cache DIRECT timeline"); lease = {};
    need(state.actual.fixture.consumerFence()->GetCompletedValue() == 0,"independent downstream witness fence is initially unused");
    ok(state.actual.fixture.direct()->Signal(state.actual.fixture.consumerFence(),1),"queue an independent tail witness after the actual source copy and cache seal");
    enterPressure(state); trimmed(state,65536);
    need(observation.valid() && observation.resource() && state.actual.cache.queue().poll() == S_OK && state.actual.cache.queue().telemetry().consumerHolds == 0 &&
        state.actual.fixture.consumerFence()->GetCompletedValue() != UINT64_MAX && state.actual.fixture.consumerFence()->GetCompletedValue() < 1 &&
        state.actual.cache.queue().telemetry().residentDestinationBytes == before.sourceCopy.residentDestinationBytes,
        "derived memo ownership trim does not retire external opaque data or a blocked original-source DIRECT read");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && state.actual.cache.queue().poll() == S_OK,"observe original source actual DIRECT completion"); state.actual.fixture.checkPixels(read,source);
    NativeCopyTextureTicket current; NativeCopyTextureView currentView;
    need(state.actual.cache.view(source.resource,source.revision,current,currentView) == S_OK && currentView.texture == view.texture && current.owner == view.ticket.owner && current.deviceEpoch == view.ticket.deviceEpoch &&
        current.serial == view.ticket.serial && current.resource == view.ticket.resource && current.revision == view.ticket.revision &&
        state.actual.cache.queue().telemetry().consumerHolds == 0 && state.actual.fixture.consumerFence()->GetCompletedValue() != UINT64_MAX &&
        state.actual.fixture.consumerFence()->GetCompletedValue() >= 1 && state.producer->telemetry().outputBytes == 65536,"same source remains published after actual read while only exported opaque owner retains derived allocation");
    observation.reset(); need(state.producer->telemetry().outputBytes == 0 && state.actual.cache.telemetry().memoCurrentProducerBytes == 0 && state.producer->telemetry().liveOutputs == 0 &&
        state.producer->telemetry().postSubmissions == before.postSubmissions && state.producer->telemetry().sourceCopy.copySubmissions == before.sourceCopy.copySubmissions,
        "last opaque owner releases tracked allocation only after its actual lifetime, without asserting immediate DXGI usage reduction");
    return "{\"name\":\"external_owner_and_public_direct_survive_trim\",\"completed\":true,\"owned_bytes_dropped\":65536,\"tracked_bytes_after_trim\":65536,\"tracked_bytes_after_last_owner\":0,\"memo_outputs_after_trim\":0,\"public_direct_really_gated\":true,\"source_pixel_bits_equal\":true,\"same_public_physical_ticket\":true,\"no_extra_copy_or_post\":true,\"immediate_dxgi_usage_reduction_claimed\":false}";
}
struct PressureDiagnostics
{
    std::uint64_t errors = 0, corruptions = 0, warnings = 0, unexpected = 0, discarded = 0; std::vector<std::string> messages;
    std::string json() const
    {
        std::ostringstream out; out << "{\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings << ",\"unexpected_warnings\":" << unexpected <<
            ",\"discarded\":" << discarded << ",\"expected_id820_warnings\":" << pressureClearWarnings << ",\"messages\":[";
        for (std::size_t n = 0; n < messages.size(); ++n) { if (n) out << ','; out << messages[n]; } out << "]}"; return out.str();
    }
};
void pressureDiagnostics(ID3D12InfoQueue* info, unsigned family, unsigned expected, PressureDiagnostics& all)
{
    const auto count = info->GetNumStoredMessages(); const auto discarded = info->GetNumMessagesDiscardedByMessageCountLimit();
    need(count <= 8192 && !discarded,"bounded complete diagnostics are collected only after real family cleanup"); all.discarded += discarded; std::uint64_t warnings = 0;
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(index,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("invalid pressure diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        if (FAILED(info->GetMessage(index,message,&size))) throw std::runtime_error("pressure diagnostic read failed");
        std::ostringstream row; row << "{\"family\":" << family << ",\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) <<
            ",\"category\":" << static_cast<unsigned>(message->Category) << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}'; all.messages.push_back(row.str());
        all.errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; all.corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING)
        { ++warnings; ++all.warnings; all.unexpected += message->ID != D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE || message->Category != D3D12_MESSAGE_CATEGORY_EXECUTION; }
    }
    need(!all.errors && !all.corruptions && !all.unexpected && warnings == expected,"only declared actual raster records emit their three known clear-value warnings");
    info->ClearStoredMessages(); need(info->GetNumStoredMessages() == 0,"all messages are serialized and validated before clearing persistent native diagnostic storage");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string failure, status = "FAIL", observedBudget = "null"; int code = 1; std::vector<std::string> families, adapters; PressureDiagnostics debug; unsigned rasters = 0;
    bool cleaned = true, terminalSkipped = false;
    try
    {
        for (unsigned family = 0; family < 6; ++family)
        {
            PressureCase run; auto& state = run.state(); std::string adapter;
            if (!state.actual.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; break; }
            adapters.push_back(adapter); bool diagnosticAttempted = false;
            try
            {
                pressureCache(state); if (family == 0) observedBudget = actualBudgetQuery(state);
                const auto row = family == 0 ? idleTrim(run) : family == 1 ? neutralDeferred(run) : family == 2 ? computeDeferred(run) : family == 3 ? preparedDeferred(run) : family == 4 ? rasterDeferred(run) : externalOwnership(run);
                need(state.close(),"all actual Jobs sessions source reads and parent cache close before diagnostics");
                need(!state.terminal(),"postcleanup terminal failure is quarantined before any diagnostic query or owner destruction");
                const unsigned expected = family == 4 ? 2u : 0u;
                need(state.rasterRecords == expected,"exact two-raster pressure inventory is confined to actual DIRECT family"); rasters += state.rasterRecords;
                diagnosticAttempted = true; pressureDiagnostics(state.actual.fixture.info(),family,expected*3,debug); families.push_back(row);
            }
            catch (...)
            {
                const bool terminalBefore = state.terminal(); const bool closed = !terminalBefore && state.close(); const bool terminal = terminalBefore || !closed || state.terminal();
                cleaned = closed; terminalSkipped = terminal || !closed;
                if (terminal) run.owner.quarantine();
                else if (!diagnosticAttempted) { try { pressureDiagnostics(state.actual.fixture.info(),family,state.rasterRecords*3,debug); } catch (...) {} }
                throw;
            }
        }
        if (families.size() == 6)
        { need(rasters == pressureRasterRecords && debug.warnings == pressureClearWarnings,"six pressure families contain exactly two actual raster records and six declared warnings"); status = "PASS"; code = 0; }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    std::ostringstream names; for (std::size_t n = 0; n < adapters.size(); ++n) { if (n) names << ','; names << quote(adapters[n]); }
    const auto report = "{\"schema\":\"firedodo-native-memo-pressure-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapters.empty() ? "" : adapters.front())+
        ",\"adapters\":["+names.str()+"],\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+
        ",\"process_id\":"+std::to_string(GetCurrentProcessId())+",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"expected_cache_states\":6,\"completed_cache_states\":"+std::to_string(families.size())+
        ",\"baseline_entry_executed\":false,\"lighting_requested\":false,\"pressure_input_kind\":\"INJECTED_POLICY_SAMPLE\",\"real_os_exhaustion_requested\":false,\"actual_budget_query_attempts\":1,\"actual_budget_observation\":"+observedBudget+
        ",\"immediate_dxgi_usage_reduction_claimed\":false,\"raw_wrapper_destroyed_with_live_child\":false,\"private_source_copies\":0,\"families\":["+rows.str()+
        "],\"raster_recordings\":"+std::to_string(rasters)+",\"cleanup_complete\":"+(cleaned ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
