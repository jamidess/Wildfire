// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Narrow real-source lifecycle proofs. Baseline functions remain compiled but
// its entry is renamed; only the five lifecycle families below execute.
#define FIREDODO_PUBLISHED_COPY_ONCE_ENTRY firedodo_published_once_reference_entry
#include "firedodo_native_published_copy_once_test.cpp"
#undef FIREDODO_PUBLISHED_COPY_ONCE_ENTRY

namespace
{
constexpr unsigned lifecycleRasterRecords = 1, lifecycleClearWarnings = 3;
struct CaseOwner
{
    OnceOwner owner;
    bool prematureParentClose = false;
    OnceState& state() { return owner.get(); }
};
void parentPending(CaseOwner& run)
{
    auto& state = run.state();
    for (unsigned retry = 0; retry < 3; ++retry)
    {
        const HRESULT hr = state.actual.cache.closeNonBlocking();
        if (hr == S_OK)
        {
            // The cache deleted its producer wrapper. Never call any child or
            // cleanup method through that raw pointer after this broken gate.
            state.producer = nullptr; state.actual.cacheCreated = false;
            run.prematureParentClose = true;
        }
        need(hr == S_FALSE,"active finalized child requires parent cache close to retain wrapper/session");
        const auto cache = state.actual.cache.telemetry(); const auto source = state.actual.cache.queue().telemetry();
        const auto producer = state.producer->telemetry();
        need(cache.closing && !source.closing && !producer.closing && producer.borrowedSession &&
            state.producer->failureReason() == S_OK && state.actual.cache.failureReason() == S_OK,
            "parent revokes logical admission while source queue and active producer stay usable for child cancellation");
    }
}
void finishParent(CaseOwner& run)
{
    auto& state = run.state();
    for (const auto& job : state.jobs) need(!job->created(),"whole retained Job closes before caller may destroy cache wrapper");
    need(!state.session && state.outputs.empty(),"component session and output tokens released before final parent close");
    const auto start = GetTickCount64();
    for (;;)
    {
        const HRESULT hr = state.actual.cache.closeNonBlocking();
        if (hr == S_OK)
        {
            // Clear immediately: the persistent producer wrapper no longer exists.
            state.producer = nullptr; state.actual.cacheCreated = false; return;
        }
        need(hr == S_FALSE,"healthy source parent close is pending or complete");
        if (GetTickCount64()-start >= 5000) throw std::runtime_error("final source parent close timeout"); Sleep(1);
    }
}
void noPoison(OnceState& state)
{
    need(state.producer && state.producer->failureReason() == S_OK && state.actual.cache.failureReason() == S_OK,
        "ordinary cache-closing cancellation never poisons public source or producer");
}
std::string directReacquire(CaseOwner& run)
{
    auto& state = run.state(); (void)ViewerTextureInbox::allocateResourceToken(); const auto source = publicTexture(state); openSession(state);
    NativeCopyConsumerLease first; NativeCopyTextureView initial;
    need(state.actual.cache.acquire(source.resource,source.revision,first,initial) == S_OK && initial.ticket.resource != source.resource,
        "first DIRECT lease uses physical identity distinct from current logical source");
    state.actual.fixture.blockConsumer(2); const auto firstRead = state.actual.fixture.copyTexture(initial.texture); CompletionPoint firstPoint;
    need(state.actual.cache.seal(first,firstPoint) == S_OK,"first real gated DIRECT source read is sealed on actual registered queue"); first = {};
    const auto ticket = enqueue(state,pinSource(state,source)); const auto postBefore = state.producer->telemetry().postSubmissions;
    need(state.producer->pump(0,1) == S_OK && state.producer->telemetry().postSubmissions == postBefore,"real prior DIRECT debt defers COMPUTE execution");
    NativeCopyConsumerLease denied; NativeCopyTextureView deniedView;
    need(state.actual.cache.acquire(source.resource,source.revision,denied,deniedView) == S_FALSE && !denied.valid(),"pending exclusive intent denies new DIRECT source use");
    Com<ID3D12Fence> gate; ok(state.actual.fixture.device()->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&gate)),"fresh independent COMPUTE gate"); state.postGates.push_back(gate);
    ok(state.producer->postQueue()->Wait(gate.Get(),1),"gate actual exclusive source COMPUTE");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain(),"first actual source read and registered seal complete"); state.actual.fixture.checkPixels(firstRead,source);
    const auto start = GetTickCount64();
    while (state.producer->telemetry().postSubmissions == postBefore)
    { need(state.producer->pump(0,1) == S_OK,"promote source only after real DIRECT completion"); if (GetTickCount64()-start >= 5000) throw std::runtime_error("exclusive source promotion timeout"); Sleep(1); }
    need(state.actual.cache.queue().telemetry().exclusiveReads == 1 && state.actual.cache.acquire(source.resource,source.revision,denied,deniedView) == S_FALSE && !denied.valid(),
        "actually pending sealed COMPUTE excludes the still-current source from DIRECT acquisition");
    ok(gate->Signal(1),"release only independent source COMPUTE test gate"); const auto output = waitOutput(state,ticket); readAllMips(state,output,source);
    const auto beforeRead = state.producer->telemetry(); auto* outputResource = state.outputs[output].resource(); const auto outputRevision = state.outputs[output].info().revision;
    SkyTextureSnapshot current; NativeCopyConsumerLease resumed; NativeCopyTextureView actual;
    need(state.actual.cache.published(source.resource,current) && current.revision == source.revision &&
        skyTextureContentRevision(current) == skyTextureContentRevision(source) && state.actual.cache.acquire(source.resource,source.revision,resumed,actual) == S_OK,
        "same current logical revision really grants a fresh DIRECT lease after observed COMPUTE completion");
    need(actual.texture == initial.texture && actual.ticket.owner == initial.ticket.owner && actual.ticket.deviceEpoch == initial.ticket.deviceEpoch &&
        actual.ticket.serial == initial.ticket.serial && actual.ticket.resource == initial.ticket.resource && actual.ticket.revision == initial.ticket.revision,
        "resumed DIRECT lease uses the exact same physical source ticket and texture, without N+1 replacement");
    state.actual.fixture.blockConsumer(3); const auto secondRead = state.actual.fixture.copyTexture(actual.texture); CompletionPoint secondPoint;
    need(state.actual.cache.seal(resumed,secondPoint) == S_OK && secondPoint.timeline == firstPoint.timeline && secondPoint.value > firstPoint.value,
        "second actual source read has a new real registered DIRECT completion"); resumed = {};
    need(state.outputs[output].valid() && state.outputs[output].resource() == outputResource && state.outputs[output].info().revision == outputRevision,
        "derived output token remains owned and immutable throughout the new gated source DIRECT read");
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && state.actual.cache.queue().poll() == S_OK,"second actual source read and seal retire before mapping"); state.actual.fixture.checkPixels(secondRead,source); readAllMips(state,output,source);
    const auto afterRead = state.producer->telemetry();
    need(afterRead.sourceCopy.copySubmissions == beforeRead.sourceCopy.copySubmissions && afterRead.postSubmissions == beforeRead.postSubmissions &&
        afterRead.baseDispatches == beforeRead.baseDispatches && afterRead.mipDispatches == beforeRead.mipDispatches && afterRead.copy.copySubmissions == 0,
        "resumed DIRECT read causes no public/private reupload or repeated conversion/mip dispatch");
    endSession(state); finishParent(run);
    return "{\"name\":\"same_current_source_direct_reacquire\",\"completed\":true,\"same_logical_revision\":true,\"same_physical_ticket_and_view\":true,\"real_direct_reads\":2,\"exclusive_denial_before_completion\":true,\"fresh_direct_acquire_after_completion\":true,\"source_pixel_bits_equal\":true,\"derived_output_immutable\":true,\"all_mip_float_bits_equal\":true,\"no_extra_upload_or_dispatch\":true}";
}
std::string closeNeutral(CaseOwner& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); const auto id = key(901); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    const auto before = state.producer->telemetry(); Com<ID3D12Fence> tail = job.finalizedTextures()->directFenceForTesting();
    need(state.actual.cache.queue().telemetry().sourcePins == 1 && !job.stats().gbufferSubmitted && !job.finalizedTextures()->telemetry().tailIssued,
        "unsubmitted Once owns exact neutral source pin and unused DIRECT reservation"); parentPending(run);
    need(poll(state,job,id,42) == NativeOnceResult::Failed && job.request()->failureReason() == RetainedOnceFailure::Closing &&
        !job.stats().gbufferSubmitted && state.producer->telemetry().postSubmissions == before.postSubmissions,
        "parent logical close triggers typed Closing before any post or raster Execute");
    closeJob(job); need(waitFence(tail.Get(),1) && !job.stats().readbacksVerified && !state.producer->telemetry().borrowedSession &&
        state.actual.cache.queue().telemetry().sourcePins == 0,"unused reservation completes on real DIRECT queue and neutral source/session cancel safely"); noPoison(state); finishParent(run);
    return "{\"name\":\"cache_close_neutral_source\",\"completed\":true,\"parent_close_i32\":[1,1,1],\"typed_closing\":true,\"post_execute\":false,\"raster_recorded\":false,\"unused_tail_completed\":1,\"source_pin_released\":true,\"no_poison\":true,\"child_then_parent_closed\":true}";
}
std::string closePost(CaseOwner& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); const auto id = key(902); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    auto geometry = geometryGate(state,job); auto post = postGate(state,job); const auto firstPost = state.producer->telemetry().postSubmissions;
    std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (state.producer->telemetry().postSubmissions == firstPost)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"real borrowed Once advances toward gated COMPUTE"); if (frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("pending post preparation timeout"); Sleep(1); }
    auto* owner = job.finalizedTextures(); auto* request = job.request(); const auto bytes = state.producer->telemetry().outputBytes; Com<ID3D12Fence> tail = owner->directFenceForTesting(); parentPending(run);
    need(job.closeNonBlocking() == S_FALSE && waitFence(tail.Get(),1),"initial child cancellation issues and observes real unused DIRECT tail");
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"actual pending COMPUTE keeps child close pending after unused tail completion");
    need(job.finalizedTextures() == owner && job.request() == request && bytes > 0 && state.producer->telemetry().outputBytes == bytes &&
        state.actual.cache.queue().telemetry().exclusiveReads == 1 && owner->telemetry().tailObserved && !job.stats().gbufferSubmitted,
        "parent and child cancellation retain exclusive physical source, output allocation and live wrappers"); noPoison(state);
    ok(post->Signal(1),"release actual post gate"); ok(geometry->Signal(1),"release actual geometry gate"); closeJob(job);
    need(!state.producer->telemetry().borrowedSession && state.actual.cache.queue().telemetry().exclusiveReads == 0,"actual COMPUTE completion permits source/session retirement"); noPoison(state); finishParent(run);
    return "{\"name\":\"cache_close_post_pending\",\"completed\":true,\"parent_close_i32\":[1,1,1],\"child_close_i32\":[1,1,1],\"actual_compute_pending\":true,\"source_and_output_retained\":true,\"unused_tail_completed\":1,\"raster_recorded\":false,\"no_poison\":true,\"child_then_parent_closed\":true}";
}

std::string closePrepared(CaseOwner& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); const auto id = key(903); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    auto geometry = geometryGate(state,job); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.finalizedTextures()->telemetry().ready)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"geometry gate lets textures prepare without recording raster"); if (frame >= 160 || GetTickCount64()-start >= 5000) throw std::runtime_error("prepared texture timeout"); Sleep(1); }
    auto* owner = job.finalizedTextures(); auto* request = job.request(); NativeCachedTextureLease lease; auto* bindings = owner->earlyBindingsForAdoption();
    const auto before = owner->telemetry(); const auto bytes = state.producer->telemetry().outputBytes; Com<ID3D12Fence> tail = owner->directFenceForTesting();
    need(bindings && bindings->textureView(0,lease) == S_OK && lease.valid() && lease.fenceValue == 1 && before.ready && !before.tailIssued &&
        !job.stats().gbufferSubmitted && !job.renderer() && state.actual.cache.queue().telemetry().exclusiveReads == 0,
        "prepared exact derived descriptor reserves DIRECT1 before raster or any tail is issued"); parentPending(run);
    state.actual.fixture.blockConsumer(2);
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"prepared unused output cannot retire before its real queued DIRECT tail");
    const auto held = owner->telemetry();
    need(held.tailIssued && !held.tailObserved && held.unusedTails == 1 && held.submittedTails == 0 && tail->GetCompletedValue() == 0 &&
        job.finalizedTextures() == owner && job.request() == request && state.producer->telemetry().outputBytes == bytes && bytes > 0 && state.producer->telemetry().borrowedSession,
        "prepared output, request and active source session remain owned behind real unused DIRECT reservation"); noPoison(state);
    state.actual.fixture.releaseConsumer(); ok(geometry->Signal(1),"release prepared request geometry gate");
    need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"unused tail really completes before output/cache retirement"); closeJob(job);
    need(!job.stats().gbufferSubmitted && !job.stats().readbacksVerified && !state.producer->telemetry().borrowedSession,"prepared cancellation records no raster or fabricated success"); noPoison(state); finishParent(run);
    return "{\"name\":\"cache_close_prepared_unused_tail\",\"completed\":true,\"parent_close_i32\":[1,1,1],\"child_close_i32\":[1,1,1],\"derived_reservation\":1,\"raster_recorded\":false,\"tail_before_release\":0,\"tail_after_release\":1,\"unused_tails\":1,\"prepared_output_and_session_retained\":true,\"no_poison\":true,\"child_then_parent_closed\":true}";
}
std::string closeRaster(CaseOwner& run)
{
    auto& state = run.state(); const auto source = publicTexture(state); const auto id = key(904); auto& job = accept(state,id,source,NativeFinalizedSamplingPolicy::GeneratedTrilinear);
    state.actual.fixture.blockConsumer(2); std::uint64_t frame = 42; const auto start = GetTickCount64();
    while (!job.stats().gbufferSubmitted)
    { need(poll(state,job,id,frame++) == NativeOnceResult::Pending,"actual raster submission remains pending behind DIRECT gate"); if (frame >= 160 || GetTickCount64()-start >= 45000) throw std::runtime_error("raster submission timeout"); Sleep(1); }
    ++state.rasterRecords; auto* owner = job.finalizedTextures(); auto* renderer = job.renderer(); auto* request = job.request();
    const auto bytes = state.producer->telemetry().outputBytes; Com<ID3D12Fence> tail = owner->directFenceForTesting(); const auto before = owner->telemetry();
    need(before.tailIssued && !before.tailObserved && before.submittedTails == 1 && before.unusedTails == 0 && tail->GetCompletedValue() == 0 && !job.stats().readbacksVerified,
        "one actual raster and submitted tail1 are genuinely pending"); parentPending(run);
    for (unsigned n = 0; n < 3; ++n) need(job.closeNonBlocking() == S_FALSE,"active derived DIRECT raster retains child while parent is logically closing");
    need(job.renderer() == renderer && job.request() == request && job.finalizedTextures() == owner && state.producer->telemetry().outputBytes == bytes && bytes > 0,
        "all renderer/request/output wrappers survive repeated parent and child close"); noPoison(state);
    state.actual.fixture.releaseConsumer(); need(state.actual.fixture.drain() && waitFence(tail.Get(),1),"actual raster, readbacks and owned tail complete after DIRECT release"); closeJob(job);
    need(job.result() == NativeOnceResult::Failed && !job.stats().readbacksVerified && !state.producer->telemetry().borrowedSession,
        "cancelled raster does not manufacture verified success and returns source session"); noPoison(state); finishParent(run);
    return "{\"name\":\"cache_close_raster_direct_pending\",\"completed\":true,\"parent_close_i32\":[1,1,1],\"child_close_i32\":[1,1,1],\"raster_recorded\":true,\"tail_before_release\":0,\"tail_after_release\":1,\"submitted_tails\":1,\"all_output_owners_retained\":true,\"no_fake_verified_success\":true,\"no_poison\":true,\"child_then_parent_closed\":true}";
}
struct LifecycleDiagnostics
{
    std::uint64_t errors = 0, corruptions = 0, warnings = 0, unexpected = 0, discarded = 0;
    std::vector<std::string> messages;
    std::string json() const
    {
        std::ostringstream out; out << "{\"errors\":" << errors << ",\"corruptions\":" << corruptions << ",\"warnings\":" << warnings <<
            ",\"unexpected_warnings\":" << unexpected << ",\"discarded\":" << discarded << ",\"expected_id820_warnings\":" << lifecycleClearWarnings << ",\"messages\":[";
        for (std::size_t n = 0; n < messages.size(); ++n) { if (n) out << ','; out << messages[n]; } out << "]}"; return out.str();
    }
};
void collectLifecycleDiagnostics(ID3D12InfoQueue* info, unsigned family, unsigned expected, LifecycleDiagnostics& all)
{
    const auto count = info->GetNumStoredMessages(); const auto discarded = info->GetNumMessagesDiscardedByMessageCountLimit();
    need(count <= 8192 && !discarded,"complete bounded diagnostics are collected only after actual family cleanup"); all.discarded += discarded;
    std::uint64_t warnings = 0;
    for (UINT64 index = 0; index < count; ++index)
    {
        SIZE_T size = 0; if (FAILED(info->GetMessage(index,nullptr,&size)) || size < sizeof(D3D12_MESSAGE) || size > 65536) throw std::runtime_error("invalid lifecycle diagnostic size");
        std::vector<std::uint8_t> bytes(size); auto* message = reinterpret_cast<D3D12_MESSAGE*>(bytes.data());
        if (FAILED(info->GetMessage(index,message,&size))) throw std::runtime_error("lifecycle diagnostic read failed");
        std::ostringstream row; row << "{\"family\":" << family << ",\"id\":" << static_cast<unsigned>(message->ID) << ",\"severity\":" << static_cast<unsigned>(message->Severity) <<
            ",\"category\":" << static_cast<unsigned>(message->Category) << ",\"description\":" << quote(message->pDescription ? message->pDescription : "") << '}'; all.messages.push_back(row.str());
        all.errors += message->Severity == D3D12_MESSAGE_SEVERITY_ERROR; all.corruptions += message->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION;
        if (message->Severity == D3D12_MESSAGE_SEVERITY_WARNING)
        { ++warnings; ++all.warnings; all.unexpected += message->ID != D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE || message->Category != D3D12_MESSAGE_CATEGORY_EXECUTION; }
    }
    need(!all.errors && !all.corruptions && !all.unexpected && warnings == expected,"only declared raster family emits its three known clear-value warnings");
}
}
int main(int argc, char** argv)
{
    std::filesystem::path output; bool gbv = false;
    for (int n = 1; n < argc; ++n) { const std::string arg = argv[n]; if (arg == "--output" && n+1 < argc) output = std::filesystem::u8path(argv[++n]); else if (arg == "--gpu-validation") gbv = true; else return 2; }
    if (output.empty() || std::filesystem::exists(output) || !std::filesystem::is_directory(output.parent_path())) return 2;
    std::string failure, status = "FAIL"; int code = 1; std::vector<std::string> families, adapters; LifecycleDiagnostics debug; unsigned rasters = 0;
    bool cleaned = true, terminalSkipped = false;
    try
    {
        for (unsigned family = 0; family < 5; ++family)
        {
            CaseOwner run; auto& state = run.state(); std::string adapter;
            if (!state.actual.fixture.initialize(gbv,adapter)) { status = "NOT_RUN"; code = 77; failure = "Hardware/debug/validation unavailable"; break; }
            adapters.push_back(adapter);
            try
            {
                createPublicCache(state); ensureProducer(state);
                const auto row = family == 0 ? directReacquire(run) : family == 1 ? closeNeutral(run) : family == 2 ? closePost(run) : family == 3 ? closePrepared(run) : closeRaster(run);
                need(!state.actual.cacheCreated && !state.producer && state.close(),"child/session/parent lifecycle and complete test cleanup finish before diagnostics");
                const unsigned expected = family == 4 ? 1u : 0u;
                need(state.rasterRecords == expected,"exact per-family raster inventory"); rasters += state.rasterRecords;
                collectLifecycleDiagnostics(state.actual.fixture.info(),family,expected*3,debug); families.push_back(row);
            }
            catch (...)
            {
                const bool terminalBefore = run.prematureParentClose || state.terminal();
                const bool closed = !terminalBefore && state.close();
                const bool terminal = terminalBefore || !closed || state.terminal();
                cleaned = closed; terminalSkipped = terminal || !closed;
                if (!closed) run.owner.quarantine(); throw;
            }
        }
        if (families.size() == 5)
        {
            need(rasters == lifecycleRasterRecords && debug.warnings == lifecycleClearWarnings,"one actual raster and exactly three declared clear warnings in five independent states");
            status = "PASS"; code = 0;
        }
    }
    catch (const std::exception& error) { failure = error.what(); }
    std::ostringstream rows; for (std::size_t n = 0; n < families.size(); ++n) { if (n) rows << ','; rows << families[n]; }
    std::ostringstream names; for (std::size_t n = 0; n < adapters.size(); ++n) { if (n) names << ','; names << quote(adapters[n]); }
    const auto report = "{\"schema\":\"firedodo-native-published-copy-lifecycle-gpu-v1\",\"status\":"+quote(status)+",\"adapter\":"+quote(adapters.empty() ? "" : adapters.front())+
        ",\"adapters\":["+names.str()+"],\"checks\":"+std::to_string(checks)+",\"gpu_validation\":"+(gbv ? "true" : "false")+",\"failure\":"+quote(failure)+
        ",\"process_id\":"+std::to_string(GetCurrentProcessId())+",\"viewer_contact\":false,\"normal_viewer_activation\":false,\"expected_cache_states\":5,\"completed_cache_states\":"+std::to_string(families.size())+",\"baseline_entry_executed\":false,\"lighting_requested\":false,\"raw_wrapper_destroyed_with_live_child\":false,\"private_source_copies\":0,\"families\":["+rows.str()+
        "],\"raster_recordings\":"+std::to_string(rasters)+",\"cleanup_complete\":"+(cleaned ? "true" : "false")+",\"terminal_failure_diagnostics_skipped\":"+(terminalSkipped ? "true" : "false")+",\"debug\":"+debug.json()+"}\n";
    try { writeNew(output,report); } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } std::cout << report; return code;
}
